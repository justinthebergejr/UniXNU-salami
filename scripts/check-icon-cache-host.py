#!/usr/bin/env python3
"""Host test: IconCacheReset.c resolves the icon renderer as the kernel does. Model test only."""
import subprocess
import tempfile
from pathlib import Path

PACKAGE = Path(__file__).resolve().parents[1] / 'package'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'icon-cache'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    str(PACKAGE / 'tests/icon_cache_host.c'), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
