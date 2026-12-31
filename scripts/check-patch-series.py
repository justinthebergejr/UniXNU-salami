#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Every salami kernel patch is in the series file the build reads (one that isn't listed is ignored without a word)."""
from pathlib import Path
folder = Path(__file__).resolve().parents[1] / 'patches/xnu-12377'
listed = {Path(line.strip()).name for f in folder.glob('*series*') for line in f.read_text().splitlines() if line.strip() and not line.startswith('#')}
missing = [p.name for p in sorted(folder.glob('salami-*.patch')) if p.name not in listed]
for name in missing:
    print('not in the series:', name)
print('FAIL' if missing or not listed else f'PASS every salami patch is listed ({len(listed)} in the series)')
raise SystemExit(bool(missing or not listed))
