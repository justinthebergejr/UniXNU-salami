#!/usr/bin/env python3
"""The one-instruction change of UniXNU-ci's NativeAdrenoMetalPlugin.mm (unixnu-patches/AdrenoMetal/0005): run the production
patchInstruction on this Mac's own code. The expected branch is replaced and then taken, and any other instruction is left alone."""
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = (Path(sys.argv[1]) if len(sys.argv) > 1 else root.parent / 'UniXNU-ci') / 'drivers/AdrenoMetal/NativeAdrenoMetalPlugin.mm'
text = source.read_text()
read = text[text.index('static bool readTask('):text.index('[[maybe_unused]] static bool writeTask(')]
patch = text[text.index('[[maybe_unused]] static unsigned patchInstruction('):text.index('[[maybe_unused]] static unsigned patchFramebufferBranch(')]
calls = [l for l in text.splitlines() if 'static unsigned patchProtectedUpdate(' in l or 'static unsigned patchFramebufferBranch(' in l]
assert len(calls) == 2
# The branch is `b.eq +0x1c`, and its replacement `b +0x1c`: the same target, seven instructions on.
assert 0x540000e0 == 0x54000000 | 7 << 5 and 0x14000007 == 0x14000000 | 7
assert '0x540000e0, 0x14000007, 0x6E60' in calls[1]
main = r'''
#include <mach/mach.h>
#include <libkern/OSCacheControl.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
''' + read + patch + '\n'.join(calls) + r'''
// 1 when the update is marked protected: the shape of add_context (ands, b.eq over seven instructions).
__asm__(".text\n.p2align 14\n_marked:\n ands x8, x0, #0x3800000000000\n mov x0, #0\n_site:\n b.eq 1f\n mov x0, #1\n nop\n nop\n nop\n nop\n nop\n1: ret\n.p2align 14\n");
extern "C" int marked(uint64_t flags);
extern "C" char site[];
int main() {
    const uintptr_t at = (uintptr_t)site;
    assert(*(uint32_t *)at == 0x540000e0);
    assert(marked(0) == 0 && marked(0x800000000000) == 1);
    assert(patchProtectedUpdate(at + 4) == 0x6E61 && marked(0x800000000000) == 1);
    assert(patchProtectedUpdate(8) == 0x6E60);
    const unsigned result = patchProtectedUpdate(at);
    if (result != 0x6E62) { printf("not patched here: 0x%x\n", result); return 2; }
    assert(patchProtectedUpdate(at) == 0x6E62);
    assert(marked(0) == 0 && marked(0x800000000000) == 0);
    puts("PASS protected update branch");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'test.cpp'
    path.write_text(main)
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-arch', 'arm64', str(path), '-o', tmp + '/test'], check=True)
    sys.exit(subprocess.run([tmp + '/test']).returncode)
