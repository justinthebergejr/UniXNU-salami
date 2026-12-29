#!/usr/bin/env python3
"""Copies one directory out of an Android EROFS image (LZ4 with 4 KiB clusters, or uncompressed): erofs-extract.py IMAGE etc/sensors OUT"""
import mmap
import stat
import struct
import sys
from pathlib import Path

BLOCK = 4096


def lz4(src, size):
    """One raw LZ4 block, cut at size bytes."""
    out, i = bytearray(), 0
    while i < len(src) and len(out) < size:
        token = src[i]
        i += 1
        n = token >> 4
        if n == 15:
            while True:
                n += src[i]
                i += 1
                if src[i - 1] != 255:
                    break
        out += src[i:i + n]
        i += n
        if len(out) >= size or i >= len(src):
            break
        back = src[i] | src[i + 1] << 8
        i += 2
        assert 0 < back <= len(out), 'bad LZ4 distance'
        n = token & 15
        if n == 15:
            while True:
                n += src[i]
                i += 1
                if src[i - 1] != 255:
                    break
        for _ in range(n + 4):
            out.append(out[-back])
    assert len(out) >= size, 'short LZ4 block'
    return bytes(out[:size])


class Image:
    def __init__(self, path):
        with open(path, 'rb') as file:
            self.d = mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ)
        assert self.u32(1024) == 0xE0F5E1E2 and self.d[1036] == 12, 'not a 4 KiB EROFS image'
        assert self.u32(1024 + 0x50) & ~1 == 0, 'an EROFS feature this reader does not know'
        self.root = self.u16(1024 + 14)
        self.meta = self.u32(1024 + 0x28) * BLOCK

    def u16(self, o): return struct.unpack_from('<H', self.d, o)[0]
    def u32(self, o): return struct.unpack_from('<I', self.d, o)[0]

    def inode(self, nid):
        o = self.meta + nid * 32
        form, xattrs, mode = struct.unpack_from('<HHH', self.d, o)
        size = struct.unpack_from('<Q', self.d, o + 8)[0] if form & 1 else self.u32(o + 8)
        end = o + (64 if form & 1 else 32) + (12 + 4 * (xattrs - 1) if xattrs else 0)
        return mode, size, form >> 1 & 7, self.u32(o + 16), end

    def read(self, nid):
        _, size, layout, start, end = self.inode(nid)
        if layout == 0:
            return self.d[start * BLOCK:start * BLOCK + size]
        if layout == 2:
            whole = size // BLOCK * BLOCK
            return self.d[start * BLOCK:start * BLOCK + whole] + self.d[end:end + size - whole]
        assert layout in (1, 3), f'layout {layout}'
        return self.compressed(size, layout, (end + 7) & ~7)

    def compressed(self, size, layout, head):
        advise, algorithm, bits = struct.unpack_from('<HBB', self.d, head + 4)
        assert algorithm & 15 == 0 and bits & 7 == 0 and not advise & 6, 'not plain LZ4 with 4 KiB clusters'
        total = (size + BLOCK - 1) // BLOCK
        extents = []
        for n in range(total):
            kind, offset, block = self.full(head, n) if layout == 1 else self.compact(head, n, total, advise & 1)
            if kind != 2:
                extents.append((n * BLOCK + offset, kind, block))
        assert extents and extents[0][0] == 0
        out = bytearray()
        for (at, kind, block), after in zip(extents, [e[0] for e in extents[1:]] + [size]):
            length = min(after, size) - at
            if length <= 0:
                continue
            raw = self.d[block * BLOCK:(block + 1) * BLOCK]
            out += raw[:length] if kind == 0 else lz4(raw.lstrip(b'\0'), length)
        assert len(out) == size
        return bytes(out)

    def full(self, head, n):
        advise, offset, block = struct.unpack_from('<HHI', self.d, head + 16 + 8 * n)
        return advise & 3, offset, block

    def compact(self, head, n, total, two):
        base = head + 8
        first = (32 - base % 32) // 4 % 8
        short = (total - first) // 16 * 16 if two and first < total else 0
        if n < first:
            at, count, width = base + 4 * n, 2, 4
        elif n < first + short:
            at, count, width = base + 4 * first + 2 * (n - first), 16, 2
        else:
            at, count, width = base + 4 * first + 2 * short + 4 * (n - first - short), 2, 4
        pack = at - at % (count * width)
        i, step = (at - pack) // width, (count * width - 4) * 8 // count
        word = int.from_bytes(self.d[pack:pack + count * width - 4], 'little')

        def entry(k):
            v = word >> step * k
            return v & 4095, v >> 12 & 3
        low, kind = entry(i)
        blocks = 1
        while i > 0:
            i -= 1
            back, other = entry(i)
            if other == 2:
                i -= back
            if i >= 0:
                blocks += 1
        return kind, low, self.u32(pack + count * width - 4) + blocks

    def entries(self, nid):
        data = self.read(nid)
        for o in range(0, len(data), BLOCK):
            block = data[o:o + BLOCK]
            count = struct.unpack_from('<H', block, 8)[0] // 12
            names = [struct.unpack_from('<QH', block, 12 * k) for k in range(count)]
            for k, (child, start) in enumerate(names):
                stop = names[k + 1][1] if k + 1 < count else len(block)
                name = block[start:stop].split(b'\0')[0].decode()
                if name not in ('.', '..'):
                    yield name, child

    def copy(self, nid, out):
        out.mkdir(parents=True, exist_ok=True)
        files = 0
        for name, child in self.entries(nid):
            assert '/' not in name
            mode = self.inode(child)[0]
            if stat.S_ISDIR(mode):
                files += self.copy(child, out / name)
            elif stat.S_ISREG(mode):
                (out / name).write_bytes(self.read(child))
                files += 1
        return files


if __name__ == '__main__':
    image, nid = Image(sys.argv[1]), None
    nid = image.root
    for part in sys.argv[2].split('/'):
        nid = dict(image.entries(nid))[part]
    print(image.copy(nid, Path(sys.argv[3])), 'files')
