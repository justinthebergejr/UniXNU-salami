#!/usr/bin/env python3
"""Host tests of the microphone's stream checks, drift and ring (package/tests/fuxi_audio_capture_host.c). Model tests only."""
import subprocess
import tempfile
from pathlib import Path

PACKAGE = Path(__file__).resolve().parents[1] / 'package'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'capture'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fsanitize=address,undefined', '-I', str(PACKAGE),
                    str(PACKAGE / 'tests/fuxi_audio_capture_host.c'), str(PACKAGE / 'ShengGpr.c'), str(PACKAGE / 'ShengAudioReach.c'),
                    '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
