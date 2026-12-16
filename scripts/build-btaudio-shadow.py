#!/usr/bin/env python3
"""Stage a union shadow that disables the stock BTAudioHALPlugin for the Data addon.

The kernel unions /private/var/ngpu/audio over /System/Library/Audio/Plug-Ins/HAL (MNT_UNION, kern_exec.c), so a file we place
here shadows the sealed system's file of the same path. audiomxd otherwise loads /System/Library/Audio/Plug-Ins/HAL/
BTAudioHALPlugin.driver and spins forever re-activating its Bluetooth-accessory XPC listener ("listener failed to activate:
Operation already in progress"), ~5000 log lines a second (36% of all system log traffic on a normal boot, 2026-12-15 capture).

We ship an upper-layer BTAudioHALPlugin.driver/Info.plist that declares an ordinary bundle with no AudioServerPlugIn factory, so
the HAL enumerates it and skips it: the plugin never loads and the loop never starts. A no-op ShengAudio.driver/Info.plist is also
staged only to satisfy the audio mount's own-entry self-check (its 'own' sentinel is ShengAudio.driver/Info.plist). Neither bundle
carries an executable, so neither adds a CDHash to the owner trust cache. No VirtualAudio / real HAL plug-in is involved.

The whole overlay is gated at mount time by the sheng-no-btaudio boot argument (default 1); the v-btaudio menu entry sets it to 0
to skip the mount and fall back to the stock plugin.
"""
import argparse
import json
from pathlib import Path
import plistlib

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('target')  # accepted for the *_tool calling convention; nothing is compiled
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
# Satisfy the audio mount's own-entry self-check (kern_exec.c looks for ShengAudio.driver/Info.plist); this bundle does nothing.
stage_disabled_bundle('ShengAudio.driver', 'org.unixnu.salami.ShengAudioStub')

report = {
    'built': True,
    'target': args.target,
    'directories': {name: name for name in sorted(p.name for p in out.glob('*.driver'))},
    'purpose': 'union shadow that disables the stock BTAudioHALPlugin (docs/appstore-port.md is unrelated; see board.toml audio)',
}
(out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
print('Staged BTAudioHALPlugin union shadow: ' + str(out))
