#!/usr/bin/env python3
"""salami-menu.py payload.img [--variant 'ID|TITLE|EDITS' ...]: adds boot menu entries to a `unixnu build payload` volume that boot
the same kernel and Data with changed arguments, so one image can switch a feature off on the device (salami's version of
scripts/aston-payload-menu.py, without the Ace 3's slot switch: iOS stays the default).

EDITS are space separated: KEY=VALUE sets (or replaces) KEY, !KEY drops it. A KEY=0 on the command line turns off a switch the
board's built-in arguments set (package/BootWatchdogPolicy.c). Variant ids start with "v-"; running the script again replaces them.
"""
import argparse
import hashlib
import json
import os
import subprocess
import tempfile
import tomllib
from pathlib import Path

CONFIG = '::/EFI/UniXNU/unixnu.toml'
KEEP_TYPES = ('xnu',)


def value(v):
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, int):
        return str(v)
    if isinstance(v, str):
        return json.dumps(v, ensure_ascii=False)
    if isinstance(v, list) and all(isinstance(x, str) for x in v):
        return '[' + ', '.join(json.dumps(x, ensure_ascii=False) for x in v) + ']'
    raise SystemExit(f'unsupported value in the generated menu: {v!r}')


def table(name, items):
    lines = [f'[{name}]']
    for key, v in items.items():
        if isinstance(v, dict):
            raise SystemExit(f'nested table {name}.{key} in the generated menu')
        lines.append(f'{key} = {value(v)}')
    return '\n'.join(lines) + '\n'


def edit_args(line, edits):
    words = line.split()
    for edit in edits.split():
        if edit.startswith('!'):
            key = edit[1:]
            if not any(w.split('=', 1)[0] == key for w in words):
                raise SystemExit(f'a variant drops {key}, which the generated arguments do not have')
            words = [w for w in words if w.split('=', 1)[0] != key]
        else:
            key = edit.split('=', 1)[0]
            if any(w.split('=', 1)[0] == key for w in words):
                words = [edit if w.split('=', 1)[0] == key else w for w in words]
            else:
                words.append(edit)
    line = ' '.join(words)
    if len(line) > 1000:
        raise SystemExit(f'the boot line with {edits!r} has {len(line)} bytes; at most 1000 boot')
    return line


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('image', type=Path)
    parser.add_argument('--timeout', type=int, default=10)
    parser.add_argument('--default', default='xnu')
    parser.add_argument('--variant', action='append', default=[], metavar="'ID|TITLE|EDITS'")
    args = parser.parse_args()
    env = dict(os.environ, MTOOLS_SKIP_CHECK='1', TZ='UTC')
    text = subprocess.run(['mtype', '-i', str(args.image), CONFIG], env=env, check=True, capture_output=True).stdout
    generated = tomllib.loads(text.decode())
    entries = [e for e in generated.get('entry', []) if e.get('type') in KEEP_TYPES and not str(e.get('id', '')).startswith('v-')]
    if not entries or not any(e.get('id') == 'xnu' for e in entries):
        raise SystemExit('the generated menu has no xnu entry: not a `unixnu build payload` volume')
    for key in generated:
        if key not in ('version', 'boot', 'kits', 'entry', 'ui'):
            raise SystemExit(f'unexpected section [{key}] in the generated menu: review this script first')
    boot = dict(generated.get('boot', {}))
    boot.update(timeout=args.timeout, default=args.default, rotate=0)
    out = f'version = {value(generated.get("version", 1))}\n\n'
    out += '# Rewritten by UniXNU-salami tools/salami-menu.py: iOS is the default; the v- entries switch features off.\n'
    out += table('boot', boot) + '\n'
    if 'ui' in generated:
        out += table('ui', generated['ui']) + '\n'
    out += table('kits', generated.get('kits', {'autoload': False})) + '\n'
    for entry in entries:
        out += table('[entry]', entry) + '\n'
        if entry.get('id') == 'xnu':
            for spec in args.variant:
                vid, title, edits = spec.split('|', 2)
                if not vid.startswith('v-'):
                    raise SystemExit(f'variant ids start with v-: {vid}')
                out += table('[entry]', dict(entry, id=vid, title=title, args=edit_args(entry['args'], edits))) + '\n'
    out += table('[entry]', {'id': 'restart', 'title': 'Restart', 'type': 'action', 'action': 'reset'}) + '\n'
    out += table('[entry]', {'id': 'shutdown', 'title': 'Power off', 'type': 'action', 'action': 'shutdown'})
    check = tomllib.loads(out)
    ids = [e['id'] for e in check['entry']]
    assert check['boot']['default'] in ids and len(set(ids)) == len(ids)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'unixnu.toml'
        path.write_text(out, encoding='utf-8', newline='\n')
        subprocess.run(['mcopy', '-o', '-m', '-i', str(args.image), str(path), CONFIG], env=env, check=True, capture_output=True)
    back = subprocess.run(['mtype', '-i', str(args.image), CONFIG], env=env, check=True, capture_output=True).stdout.decode()
    assert back == out, 'readback of the rewritten menu differs'
    digest = hashlib.sha256(args.image.read_bytes()).hexdigest()
    report = {'image': args.image.name, 'sha256': digest, 'bytes': args.image.stat().st_size, 'entries': ids,
              'default': args.default, 'timeout': args.timeout, 'generated_entries': [e.get('id') for e in generated.get('entry', [])]}
    Path(str(args.image) + '.menu.json').write_text(json.dumps(report, indent=2) + '\n')
    print(out)
    print('boot line bytes (at most 1000): ' + ', '.join(f"{e['id']} {len(e['args'])}" for e in check['entry'] if e.get('args')))
    print(f'menu rewritten: {ids}, default {args.default}; payload sha256 {digest}')


if __name__ == '__main__':
    main()
