#!/usr/bin/env python3
"""Host model of a sound's first seconds: gaps and overwrites in the speaker's ring (package/tests/audio_start_host.c). Model test only."""
import subprocess
import tempfile
from pathlib import Path

PACKAGE = Path(__file__).resolve().parents[1] / 'package'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'start'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fsanitize=address,undefined', '-I', str(PACKAGE),
                    str(PACKAGE / 'tests/audio_start_host.c'), str(PACKAGE / 'NativeIOA2Audio/NativeIOA2Core.c'),
                    '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
