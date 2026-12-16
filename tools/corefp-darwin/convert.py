#!/usr/bin/env python3
"""Wrap the supported CoreFP ELF layout in a native, linkable Mach-O object."""
import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import struct
import subprocess
import sys

PAGE = 0x4000
MAX_IMAGE = 64 * 1024 * 1024
ELF_HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
PROGRAM_HEADER = struct.Struct("<IIQQQQQQ")
SYMBOL = struct.Struct("<IBBHQQ")
RELA = struct.Struct("<QQq")
DYNAMIC = struct.Struct("<qQ")

PT_LOAD, PT_DYNAMIC, PT_TLS = 1, 2, 7
PF_R, PF_W, PF_X = 4, 2, 1
DT_NULL, DT_PLTRELSZ, DT_HASH, DT_STRTAB, DT_SYMTAB = 0, 2, 4, 5, 6
DT_RELA, DT_RELASZ, DT_RELAENT, DT_STRSZ, DT_SYMENT = 7, 8, 9, 10, 11
DT_INIT, DT_REL, DT_PLTREL, DT_TEXTREL, DT_JMPREL, DT_INIT_ARRAY = 12, 17, 20, 22, 23, 25
UNSUPPORTED_TAGS = {DT_INIT, DT_REL, DT_TEXTREL, DT_INIT_ARRAY, 32, 36, 0x6000000F, 0x60000011}
R_GLOB_DAT, R_JUMP_SLOT, R_RELATIVE = 1025, 1026, 1027

DIRECT = {"malloc", "free", "arc4random", "sleep"}
SHIMMED = {
    "__cxa_atexit", "__cxa_finalize", "__errno", "__system_property_get",
    "clock_gettime", "gettimeofday", "pthread_once", "pthread_self",
    "pthread_create", "pthread_rwlock_init", "pthread_rwlock_destroy",
    "pthread_rwlock_rdlock", "pthread_rwlock_wrlock", "pthread_rwlock_unlock",
    "socket", "ioctl", "umask", "open", "flock", "write", "fstat", "close",
    "lstat", "unlink", "read", "dlopen", "dlsym",
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def aligned(value):
    return (value + PAGE - 1) & ~(PAGE - 1)


@dataclass(frozen=True)
class Segment:
    kind: int
    flags: int
    offset: int
    address: int
    filesz: int
    memsz: int


class Elf:
    def __init__(self, blob):
        require(len(blob) <= MAX_IMAGE, "ELF input exceeds the image limit")
        self.blob = blob
        ident, kind, machine, version, _, phoff, _, _, _, phsize, phcount, *_ = ELF_HEADER.unpack_from(blob)
        require(ident[:7] == b"\x7fELF\x02\x01\x01" and (kind, machine, version) == (3, 183, 1),
                "expected an AArch64 little-endian ELF shared object")
        require(phsize == PROGRAM_HEADER.size and 0 < phcount <= 128, "unsupported program header table")
        segments = []
        for table_offset in range(phoff, phoff + phsize * phcount, phsize):
            ptype, flags, offset, address, _, filesz, memsz, _ = PROGRAM_HEADER.unpack_from(blob, table_offset)
            require(ptype != PT_TLS, "ELF thread-local storage is unsupported")
            if ptype in (PT_LOAD, PT_DYNAMIC):
                require(filesz <= memsz and offset + filesz <= len(blob), "segment exceeds ELF file")
                segments.append(Segment(ptype, flags, offset, address, filesz, memsz))
        self.load = sorted((s for s in segments if s.kind == PT_LOAD), key=lambda s: s.address)
        dynamic = [s for s in segments if s.kind == PT_DYNAMIC]
        require(len(self.load) >= 2 and len(dynamic) == 1, "expected code, data and one dynamic segment")
        self.text, *self.data = self.load
        require(self.text.address == 0 and self.text.flags == PF_R | PF_X
                and self.text.filesz == self.text.memsz and self.text.memsz > 0, "unsupported executable layout")
        self.data_base = aligned(self.text.memsz)
        last_end = self.data_base
        for seg in self.data:
            require(seg.flags in (PF_R, PF_R | PF_W) and last_end <= seg.address
                    and seg.memsz > 0 and seg.address + seg.memsz <= MAX_IMAGE,
                    "overlapping, executable or oversized data segment")
            last_end = seg.address + seg.memsz
        self.data_end = last_end
        self.tags = {}
        for tag, value in DYNAMIC.iter_unpack(self.at(dynamic[0].address, dynamic[0].filesz)):
            if tag == DT_NULL:
                break
            require(tag not in UNSUPPORTED_TAGS, f"unsupported dynamic tag {tag:#x}")
            self.tags[tag] = value
        else:
            raise ValueError("unterminated dynamic table")
        require(self.tags.get(DT_SYMENT) == SYMBOL.size, "unsupported ELF symbol format")
        strings = self.at(self.tags[DT_STRTAB], self.tags[DT_STRSZ])
        _, count = struct.unpack("<II", self.at(self.tags[DT_HASH], 8))
        require(0 < count <= 4096, "unsupported ELF symbol count")
        self.symbols = []
        for nameoff, info, _, index, value, _ in SYMBOL.iter_unpack(self.at(self.tags[DT_SYMTAB], count * SYMBOL.size)):
            end = strings.find(b"\0", nameoff)
            require(end >= 0, "unterminated ELF symbol name")
            self.symbols.append((strings[nameoff:end].decode("ascii"), info, index, value))

    def at(self, address, size):
        for seg in self.load:
            relative = address - seg.address
            if 0 <= relative <= seg.filesz and size <= seg.filesz - relative:
                start = seg.offset + relative
                return self.blob[start:start + size]
        raise ValueError(f"ELF address {address:#x} is outside file-backed segments")

    def relocations(self):
        tags = self.tags
        if DT_RELA in tags:
            require(tags.get(DT_RELAENT) == RELA.size, "unsupported dynamic RELA format")
            yield from RELA.iter_unpack(self.at(tags[DT_RELA], tags[DT_RELASZ]))
        if DT_JMPREL in tags:
            require(tags.get(DT_PLTREL) == DT_RELA, "unsupported PLT relocation format")
            yield from RELA.iter_unpack(self.at(tags[DT_JMPREL], tags[DT_PLTRELSZ]))

    def data_fixups(self):
        result = {}
        for address, info, addend in self.relocations():
            kind = info & 0xffffffff
            sym = info >> 32
            require(address % 8 == 0 and address not in result and any(
                s.flags & PF_W and s.address <= address <= s.address + s.memsz - 8 for s in self.data),
                f"invalid relocation destination {address:#x}")
            if kind == R_RELATIVE:
                require(sym == 0 and any(s.address <= addend < s.address + s.memsz for s in self.load),
                        f"unsupported RELATIVE addend {addend:#x}")
                target = f"Lelf_text+{addend}" if addend < self.data_base else f"Lelf_data+{addend - self.data_base}"
            elif kind in (R_GLOB_DAT, R_JUMP_SLOT):
                require(sym < len(self.symbols) and not addend, "unsupported imported relocation")
                name, _, index, _ = self.symbols[sym]
                require(index == 0 and name in DIRECT | SHIMMED, f"unsupported imported symbol {name!r}")
                target = "_" + name if name in DIRECT else "_corefp_android_" + name
            else:
                raise ValueError(f"unsupported AArch64 relocation {kind} at {address:#x}")
            result[address] = target
        return result


def emit(elf, output, exports):
    text = elf.at(0, elf.text.filesz)
    writable = bytearray(elf.data_end - elf.data_base)
    for seg in elf.data:
        start = seg.address - elf.data_base
        writable[start:start + seg.filesz] = elf.at(seg.address, seg.filesz)
    text_file = output.with_name("elf-text.bin").resolve()
    data_file = output.with_name("elf-data.bin").resolve()
    text_file.write_bytes(text)
    data_file.write_bytes(writable)
    labels = [(0, "_corefp_elf_text:\nLelf_text:")]
    symbols = {name: (info, index, value) for name, info, index, value in elf.symbols}
    for name in sorted(set(exports)):
        require(re.fullmatch(r"[A-Za-z_]\w*", name, re.ASCII) and name in symbols,
                f"requested export {name!r} was not found")
        info, index, value = symbols[name]
        require(info & 15 == 2 and index and 0 < value < len(text) and value % 4 == 0,
                f"requested export {name!r} is not an aligned ELF text function")
        labels.append((value, f".globl _{name}\n_{name}:"))

    def copy_bytes(lines, path, start, end):
        if start < end:
            lines.append(f'.incbin "{path}", {start}, {end - start}')

    lines = [".section __TEXT,__elf_text,regular,pure_instructions", ".p2align 14", ".globl _corefp_elf_text"]
    start = 0
    for address, label in sorted(labels):
        copy_bytes(lines, text_file, start, address)
        lines.append(label)
        start = address
    copy_bytes(lines, text_file, start, len(text))
    lines.extend((".section __DATA,__elf_data,regular", ".p2align 14", ".globl _corefp_elf_data",
                  "_corefp_elf_data:", "Lelf_data:"))
    fixups = elf.data_fixups()
    start = 0
    for address, target in sorted(fixups.items()):
        offset = address - elf.data_base
        copy_bytes(lines, data_file, start, offset)
        lines.append(f".quad {target}")
        start = offset + 8
    copy_bytes(lines, data_file, start, len(writable))
    output.write_text("\n".join(lines) + "\n")
    imports = {target.removeprefix("_corefp_android_") for target in fixups.values()
               if target.startswith("_corefp_android_")}
    print(f"{len(fixups)} relocations, {len(imports)} Android ABI imports")


def verify_layout(path, data_base):
    output = subprocess.check_output(["xcrun", "nm", "-p", str(path)], text=True)
    symbols = {row[-1]: int(row[0], 16) for line in output.splitlines()
               if len(row := line.split()) == 3 and row[-1] in ("_corefp_elf_text", "_corefp_elf_data")}
    text = symbols.get("_corefp_elf_text")
    data = symbols.get("_corefp_elf_data")
    require(text is not None and data is not None and text % PAGE == 0 and data - text == data_base,
            "Mach-O linker moved the embedded regions relative to the ELF virtual addresses")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--export", action="append", default=[])
    parser.add_argument("--verify", type=Path, help="check an already linked dylib instead of emitting assembly")
    args = parser.parse_args()
    try:
        elf = Elf(args.elf.read_bytes())
        if args.verify:
            verify_layout(args.verify, elf.data_base)
        else:
            emit(elf, args.output, args.export)
    except (OSError, ValueError, KeyError, struct.error, subprocess.CalledProcessError) as error:
        sys.exit(f"corefp-darwin: {error}")


if __name__ == "__main__":
    main()
