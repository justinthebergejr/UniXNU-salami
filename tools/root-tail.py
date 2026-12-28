#!/usr/bin/env python3
"""root-tail.py WRITTEN OUT NAME=FILE [NAME=FILE ...]: the parts of the root image that change between builds, without the OS images.

`unixnu build userdata` writes the whole 15 GiB image (OS and SystemOS windows, then the data objects) every time, but a normal
deploy sends only the manifest and the objects. WRITTEN is the record of the windows on the phone (tools/deploy.sh:
"name:offset:size:sha256 ..."). OUT gets the same bytes as that image in two files, manifest.bin (the first MiB) and tail.bin
(everything from the first object), and layout.json. Format: UniXNU scripts/unixnu/userdata.py (SHNGROOT, version 2).
"""
import hashlib
import json
import struct
import sys
from pathlib import Path

MIB = 1 << 20


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    windows = []
    for word in Path(sys.argv[1]).read_text().split():
        name, offset, size, digest = word.split(':')
        windows.append((name, int(offset), int(size), bytes.fromhex(digest)))
    out = Path(sys.argv[2])
    cursor = MIB
    for name, offset, size, digest in windows:
        assert offset == cursor and size > 0 and len(digest) == 32, f'window {name}: not the layout unixnu writes'
        cursor += (size + MIB - 1) // MIB * MIB
    first = cursor
    out.mkdir(parents=True, exist_ok=True)
    objects = []
    with (out / 'tail.bin').open('wb') as tail:
        for spec in sys.argv[3:]:
            name, _, file = spec.partition('=')
            data = Path(file).read_bytes()
            assert name and len(name.encode()) < 32 and data, spec
            tail.seek(cursor - first)
            tail.write(data)
            objects.append((name, cursor, len(data), hashlib.sha256(data).digest()))
            cursor += (len(data) + MIB - 1) // MIB * MIB
        tail.truncate(cursor - first)
    assert 0 < len(windows) <= 4 and len(objects) <= 4, 'the manifest holds at most 4 windows and 4 objects'
    header = bytearray(4096)
    struct.pack_into('<8sIIQ', header, 0, b'SHNGROOT', 2, len(windows) + len(objects), cursor)
    rows = [(w, 512, 1) for w in windows] + [(o, 4096, 3) for o in objects]
    for i, ((name, offset, size, digest), block, flags) in enumerate(rows):
        struct.pack_into('<32sQQII32s40s', header, 24 + 128 * i, name.encode(), offset, size, block, flags, digest, bytes(40))
    header[4064:] = hashlib.sha256(bytes(header[:4064])).digest()
    (out / 'manifest.bin').write_bytes(bytes(header) + bytes(MIB - 4096))
    layout = {'first_mib': first // MIB, 'image_mib': cursor // MIB, 'manifest_sha256': hashlib.sha256(bytes(header)).hexdigest(),
              'objects': [{'name': n, 'offset': o, 'size': s, 'sha256': d.hex()} for n, o, s, d in objects]}
    (out / 'layout.json').write_text(json.dumps(layout, indent=2) + '\n')
    print(first // MIB, cursor // MIB)


if __name__ == '__main__':
    main()
