#!/usr/bin/env python3
"""salami-mem.py payload.img GIB: sets the RAM window iOS gets (6 to 14 GiB) in the payload's device tree, without a rebuild.

DarwinBoot reads /chosen "darwinboot-memory-size" from kernel.macho.adt; board.toml's owned_memory_size is what the build puts there.
More than 6 GiB needs a kernel with patches/xnu-12377/salami-bootstrap-tables.patch. The setting is for the whole payload, not one
menu entry: every entry loads the same device tree. An entry can ask for less with darwinboot-mem=N on its line, and above
8 GiB the loader steps down 1 GiB at a time when there is no such block: both need the boot image of tools/loader.
The phone's 16 GiB are two banks, 2 GiB at 0x80000000 and the rest above 0x880000000; the window is one block, so 14 is the most to ask for.
"""
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ADT = '::/EFI/UniXNU/Payloads/kernel.macho.adt'
NAME = b'darwinboot-memory-size'


def main():
    if len(sys.argv) != 3 or sys.argv[2] not in ('6', '7', '8', '9', '10', '11', '12', '13', '14'):
        sys.exit(__doc__)
    image, size = sys.argv[1], int(sys.argv[2]) << 30
    env = dict(os.environ, MTOOLS_SKIP_CHECK='1', TZ='UTC')
    read = lambda: subprocess.run(['mtype', '-i', image, ADT], env=env, check=True, capture_output=True).stdout
    tree = bytearray(read())
    at = tree.find(NAME.ljust(32, b'\0'))
    if at < 0 or tree.find(NAME, at + 1) >= 0 or struct.unpack_from('<I', tree, at + 32)[0] & 0x7fffffff != 8:
        sys.exit('the device tree has no single 8-byte ' + NAME.decode())
    old = struct.unpack_from('<Q', tree, at + 36)[0]
    if old != size:
        struct.pack_into('<Q', tree, at + 36, size)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'kernel.macho.adt'
            path.write_bytes(tree)
            subprocess.run(['mcopy', '-o', '-m', '-i', image, str(path), ADT], env=env, check=True, capture_output=True)
        if read() != bytes(tree):
            sys.exit('readback of the device tree differs')
    print(f'iOS RAM window: {size >> 30} GiB (was {old / (1 << 30):g})')


if __name__ == '__main__':
    main()
