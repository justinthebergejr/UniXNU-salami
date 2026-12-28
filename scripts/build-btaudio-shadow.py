#!/usr/bin/env python3
"""Stage the audio server plug-ins of the Data addon: a union shadow that disables the stock BTAudioHALPlugin, and ShengAudio.

The kernel unions /private/var/ngpu/audio over /System/Library/Audio/Plug-Ins/HAL (MNT_UNION, kern_exec.c), so a file we place
here shadows the sealed system's file of the same path. audiomxd otherwise loads /System/Library/Audio/Plug-Ins/HAL/
BTAudioHALPlugin.driver and spins forever re-activating its Bluetooth-accessory XPC listener ("listener failed to activate:
Operation already in progress"), ~5000 log lines a second (36% of all system log traffic on a normal boot, 2026-12-15 capture).

We ship an upper-layer BTAudioHALPlugin.driver/Info.plist that declares an ordinary bundle with no AudioServerPlugIn factory, so
the HAL enumerates it and skips it: the plugin never loads and the loop never starts. The shadow has no boot switch (the mount is
unconditional): only a build without audio_tool brings the stock plug-in back.

With an arm64e-apple-ios target, ShengAudio.driver is the real plug-in (scripts/build-sheng-audio-hal.py). It withdraws unless the
sheng-audio-hal boot argument is 1 or 2, so it can stay in every image. With any other target it is a no-op Info.plist, there only
because the audio mount checks for it.
"""
import argparse
import json
from pathlib import Path
import plistlib
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('target')  # the clang target of the real ShengAudio plug-in, or any other word for the no-op bundle
args = parser.parse_args()
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)


def stage_disabled_bundle(name, identifier):
    """A driver bundle the audio HAL enumerates and skips: valid plist, no AudioServerPlugIn factory, no executable."""
    bundle = out / name
    bundle.mkdir(parents=True, exist_ok=True)
    info = {
        'CFBundleDevelopmentRegion': 'en',
        'CFBundleIdentifier': identifier,
        'CFBundleInfoDictionaryVersion': '6.0',
        'CFBundleName': name.rsplit('.', 1)[0],
        'CFBundlePackageType': 'BNDL',
        'CFBundleShortVersionString': '1.0',
        'CFBundleVersion': '1',
        # No CFPlugInFactories / CFPlugInTypes: the audio server finds no AudioServerPlugIn factory and does not load the bundle.
    }
    (bundle / 'Info.plist').write_bytes(plistlib.dumps(info, fmt=plistlib.FMT_XML))
    return bundle


# Shadow the stock Bluetooth-audio HAL plug-in so audiomxd never loads it.
stage_disabled_bundle('BTAudioHALPlugin.driver', 'com.apple.audio.BTAudioHALPlugin')
if args.target.startswith('arm64e-apple-ios'):
    subprocess.run([sys.executable, str(Path(__file__).resolve().parent / 'build-sheng-audio-hal.py'), str(out), args.target], check=True)
else:
    # Satisfy the audio mount's own-entry self-check (kern_exec.c looks for ShengAudio.driver/Info.plist); this bundle does nothing.
    stage_disabled_bundle('ShengAudio.driver', 'org.unixnu.salami.ShengAudioStub')

report = {
    'built': True,
    'target': args.target,
    'directories': {name: name for name in sorted(p.name for p in out.glob('*.driver'))},
    'purpose': 'union shadow that disables the stock BTAudioHALPlugin, and the ShengAudio plug-in (board.toml audio)',
}
(out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
print('Staged the audio plug-ins: ' + str(out))
