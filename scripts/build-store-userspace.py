#!/usr/bin/env python3
"""Stage the App Store shim daemon(s) for the existing Data addon (docs/appstore-port.md, milestone 1).

Milestone 1 stages only a placeholder daemon (package/SalamiStoreStub.c -> wifi-bin/salami-store-stub) plus its owner launchd job
(daemons/org.unixnu.salami.store-stub.plist), to prove the store_tool pipeline. The binary runs from /usr/libexec (the
addon's wifi-bin, mounted there by sheng-wifi-launchd-cache.patch); its CDHash is collected into the owner trust cache with the rest of the addon. The job self-gates on sheng-store. Milestone 2
replaces the stub with the real sapd/Mescal shim here. The keyboard fix (package/SalamiKeyboardFix.c) is staged the same way.

report.json: {"directories": {addon-prefix: relative-dir}, "daemons_prefix": "daemons", ...}. The boot runtime adds each directory
to the addon and folds daemons/*.plist into the merged launchd cache.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('target', choices=('arm64e-apple-ios27.0',))
args = parser.parse_args()
out = args.output.resolve()
(out / 'wifi-bin').mkdir(parents=True, exist_ok=True)
(out / 'daemons').mkdir(parents=True, exist_ok=True)
(out / 'report.json').unlink(missing_ok=True)

sdk = subprocess.run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'],
                     check=True, capture_output=True, text=True).stdout.strip()
# Ad-hoc signature (the owner trust cache is built from the CDHashes of the addon's executables), carrying the one grant the platform
# sandbox needs to exec an owner daemon: without com.apple.private.security.no-container the daemon is given a container profile the
# original System Policy refuses, logged as "deny(1) process-exec*". adrenoprobed and wpa_supplicant carry the same grant.
entitlements = out / 'store-entitlements.plist'
entitlements.write_bytes(plistlib.dumps({'com.apple.private.security.no-container': True}))


def stage(name, source, job, *flags):
    """Builds package/<source> as wifi-bin/<name> (/usr/libexec/<name> on the phone; the system policy refuses to start a job from /private/var) with its launchd job org.unixnu.salami.<label>."""
    binary = out / 'wifi-bin' / name
    subprocess.run(['xcrun', '--sdk', 'iphoneos', 'clang', '-target', args.target, '-isysroot', sdk,
                    '-std=c11', '-D_DARWIN_C_SOURCE', '-Wall', '-Wextra', '-Werror', '-O2',
                    str(root / 'package' / source), '-o', str(binary), *flags], check=True)
    label = 'org.unixnu.' + name.replace('-', '.', 1)
    subprocess.run(['codesign', '--force', '--sign', '-', '--pagesize', '4096', '--identifier', label,
                    '--entitlements', str(entitlements), str(binary)], check=True)
    subprocess.run(['codesign', '--verify', '--strict', str(binary)], check=True)
    job = {'Label': label, 'ProgramArguments': ['/usr/libexec/' + name], 'RunAtLoad': True, **job}
    (out / 'daemons' / (label + '.plist')).write_bytes(plistlib.dumps(job, fmt=plistlib.FMT_XML, sort_keys=False))
    return binary, job


binary, job = stage('salami-store-stub', 'SalamiStoreStub.c', {
    'KeepAlive': {'SuccessfulExit': False},  # a clean exit when sheng-store is off is not respawned
    'UserName': 'root',
    'EnablePressuredExit': False,
    'StandardErrorPath': '/var/log/salami-store-stub.log',
})
# Not part of the store, but it needs the same staging: a one-shot job that stops the offline keyboard loop.
stage('salami-keyboard-fix', 'SalamiKeyboardFix.c', {'UserName': 'mobile', 'EnablePressuredExit': False},
      '-framework', 'CoreFoundation')

report = {
    'native_input_sha256': hashlib.sha256((root / 'package/SalamiStoreStub.c').read_bytes()).hexdigest(),
    'directories': {'wifi-bin': 'wifi-bin'},
    'daemons_prefix': 'daemons',
    'binary_sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
    'job_label': job['Label'],
}
(out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
print('Staged store runtime: ' + str(out))
