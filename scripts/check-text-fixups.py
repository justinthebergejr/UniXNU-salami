#!/usr/bin/env python3
"""Every code fixup (board.toml text_fixups, and text-fixup0 of BootWatchdogPolicy.c) finds its original bytes in the iOS files.

usage: check-text-fixups.py FOLDER...   (a mounted SystemOS image for the shared cache, and folders that hold VirtualAudio and BTAudioHALPlugin)"""
import re
import sys
import tomllib
from pathlib import Path

here = Path(__file__).resolve().parent.parent
folders = [Path(a) for a in sys.argv[1:]]
found = re.search(r'text-fixup0=(dyld\S+)', (here / 'package/BootWatchdogPolicy.c').read_text())
fixups = tomllib.loads((here / 'board.toml').read_text())['payload']['text_fixups'] + ([found[1]] if found else [])
bad = missing = 0
for fixup in fixups:
    name, offset, old, new = fixup.split(',')
    path = next((p for d in folders for p in (d / 'System/Library/Caches/com.apple.dyld' / name, d / name) if p.is_file()), None)
    if not path:
        missing += 1
        print('not in these folders:', name)
        continue
    with open(path, 'rb') as f:
        f.seek(int(offset, 16))
        got = f.read(len(old) // 2).hex()
    if got != old or len(old) != len(new):
        bad += 1
        print('mismatch:', fixup, 'has', got)
print(f"{'FAIL' if bad or missing or len(fixups) > 32 else 'PASS'} {len(fixups)} fixups, {bad} wrong, {missing} files missing")
sys.exit(bool(bad or missing or len(fixups) > 32))
