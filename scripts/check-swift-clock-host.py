#!/usr/bin/env python3
"""Runs text-fixup1 (BootWatchdogPolicy.c), Swift's nanoseconds to clock ticks, as machine code on this Mac: the old words must give 24 MHz
ticks and the new ones 19.2 MHz, exactly, and the last new word must branch where the code after the old ones did. Needs an Apple silicon Mac."""
import re
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
offset, old, new = re.search(r'text-fixup1=dyld_shared_cache_arm64e\.01,(\w+),(\w{32}),(\w{32})', (ROOT / 'package/BootWatchdogPolicy.c').read_text()).groups()
old, new = (struct.unpack('<4I', bytes.fromhex(w)) for w in (old, new))
branch = new[3]
assert branch >> 26 == 5, 'the last word is not a branch'
target = int(offset, 16) + 12 + ((branch & 0x3ffffff ^ 0x2000000) - 0x2000000) * 4
assert target == 0x181fbb0, hex(target)   # the end of the conversion in the original
words = lambda w: ','.join(map(hex, w))
source = f'''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define RUN(name, code, from) static uint64_t name(uint64_t ns) {{uint64_t r; __asm__("mov x8,%1\\n add x8,x8,x8,lsl #1\\n" code "mov %0," from "\\n" \\
    : "=r"(r) : "r"(ns) : "x8", "x9", "x21", "cc"); return r;}}
RUN(before, ".inst {words(old)}\\n umulh x9,x8,x9\\n sub x8,x8,x9\\n add x8,x9,x8,lsr #1\\n lsr x8,x8,#6\\n", "x8")
RUN(after, ".inst {words(new[:3])}\\n", "x21")
int main(void) {{
    srandom(1);
    for (int i = 0; i < 3000000; i++) {{
        const uint64_t ns = i < 60 ? 1ull << i : ((uint64_t)random() << 28 ^ random()) & ((1ull << 60) - 1);
        if (before(ns) != (uint64_t)((unsigned __int128)ns * 3 / 125) || after(ns) != (uint64_t)((unsigned __int128)ns * 12 / 625)) {{
            printf("FAIL %llu ns\\n", ns); return 1;
        }}
    }}
    puts("PASS swift clock: 3000000 times, 24 MHz before, 19.2 MHz after");
    return 0;
}}
'''
with tempfile.TemporaryDirectory() as tmp:
    (Path(tmp) / 't.c').write_text(source)
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-Wno-format', str(Path(tmp) / 't.c'), '-o', tmp + '/t'], check=True)
    subprocess.run([tmp + '/t'], check=True)
