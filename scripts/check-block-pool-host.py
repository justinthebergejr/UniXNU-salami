#!/usr/bin/env python3
"""Runs the driver's heap block cache (AdrenoMetal BlockPool.h, unixnu-patches/AdrenoMetal/0009) on this Mac: every size class, eight threads
that mix it with malloc and free, the bounds for an app and for the render server, and the same under the thread and memory checkers."""
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ci = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT.parent / 'UniXNU-ci'
runs = [('app', 'pooltest', []), ('render server', 'backboardd', []), ('threads', 'pooltest', ['-fsanitize=thread']),
        ('memory', 'pooltest', ['-fsanitize=address,undefined'])]


def run(n):
    label, name, flags = runs[n]
    exe = Path(tmp) / str(n) / name
    exe.parent.mkdir()
    subprocess.run(['cc', '-O2', '-Wall', '-Wextra', '-Werror', *flags, '-I', ci / 'drivers/AdrenoMetal',
                    ROOT / 'package/tests/block_pool_host.c', '-o', exe], check=True)
    done = subprocess.run([exe], capture_output=True, text=True, timeout=110)
    return done.returncode, label + ': ' + (done.stdout + done.stderr).strip().replace('\n', '\n    ')


with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(2) as pool:
    results = list(pool.map(run, range(len(runs))))
for _, text in results:
    print(text[:1500])
sys.exit(any(code for code, _ in results))
