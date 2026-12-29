#!/usr/bin/env python3
"""Host test of the vibration motor's driver and of iOS's pulses turned into taps (package/tests/fuxi_haptics_host.c). No hardware."""
import subprocess
import tempfile
from pathlib import Path

PACKAGE = Path(__file__).resolve().parents[1] / 'package'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'haptics'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fsanitize=address,undefined', '-I', str(PACKAGE),
                    str(PACKAGE / 'tests/fuxi_haptics_host.c'), '-o', str(exe)], check=True)
    # The kernel compiles the header as C++20, which refuses more than C does.
    subprocess.run(['c++', '-std=c++20', '-Wall', '-Werror', '-Wno-unused-function', '-fsyntax-only', '-x', 'c++', '-include', 'stddef.h',
                    str(PACKAGE / 'QcomPmicHapticsActuator.h')], check=True)
    subprocess.run([str(exe)], check=True)
