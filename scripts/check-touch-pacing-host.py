#!/usr/bin/env python3
"""Host test of the touch loop's pacing (package/TouchPacing.h). No hardware."""
import subprocess
import tempfile
from pathlib import Path

PACKAGE = Path(__file__).resolve().parents[1] / 'package'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'pacing'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fsanitize=address,undefined', '-I', str(PACKAGE),
                    str(PACKAGE / 'tests/touch_pacing_host.c'), '-o', str(exe)], check=True)
    # The kernel compiles the header as C++20, which refuses more than C does.
    subprocess.run(['c++', '-std=c++20', '-Wall', '-Werror', '-Wno-unused-function', '-fsyntax-only', '-x', 'c++',
                    str(PACKAGE / 'TouchPacing.h')], check=True)
    subprocess.run([str(exe)], check=True)
