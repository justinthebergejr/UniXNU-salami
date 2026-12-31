#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Main memory votes (package/MemoryVote.h): the numbers sent, the record read, and when the speed changes. Runs on the Mac."""
import pathlib, subprocess, tempfile
root = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as d:
    out = pathlib.Path(d) / 'memory-vote'
    subprocess.run(['xcrun', 'clang', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-I', root / 'package',
                    root / 'package/tests/memory_vote_host.c', root / 'package/QcomRpmh.c', '-o', out], check=True)
    raise SystemExit(subprocess.run([out]).returncode)
