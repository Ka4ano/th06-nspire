#!/usr/bin/env python3
"""Pure-Python port of Ndless' genzehn (v1.5.2) - ELF32/ARM -> Zehn container.

Why: the workspace only ships macOS host tools (genzehn is a Mach-O arm64 blob)
and this box has no host C++ compiler / boost, so the tool is reimplemented here
from ndless-sdk/tools/genzehn/genzehn.cpp.  Only the code paths the project's
Makefile uses are implemented (no zlib compression, no --include-bss).

Usage:
    python zehn.py build --input ntouhou.elf --output ntouhou.tns.zehn \
        --name ntouhou --240x320-support true --ndless-rev-min 2004 [--verbose]
    python zehn.py info --input ntouhou.tns
"""
import struct
import sys

ZEHN_SIGNATURE = 0x6E68655A  # "Zehn"
ZEHN_VERSION = 1

# section types / flags
SHT_SYMTAB = 2
SHT_RELA = 4
SHT_NOBITS = 8
SHT_REL = 9
SHF_ALLOC = 0x2
SHN_UNDEF = 0
STB_WEAK = 2
STT_NOTYPE = 0

# zehn reloc types
ADD_BASE = 0
ADD_BASE_GOT = 1
SET_ZERO = 2
FILE_COMPRESSED = 3
UNALIGNED_RELOC = 4

# zehn flag types
(F_VERSION_MIN, F_VERSION_MAX, F_REVISION_MIN, F_REVISION_MAX, F_RUNS_COLOR,
 F_RUNS_CLICKPAD, F_RUNS_TOUCHPAD, F_RUNS_32MB, F_NAME, F_AUTHOR, F_EXE_VERSION,
 F_NOTICE, F_RUNS_HWW, F_USES_LCD_BLIT) = range(14)

R_ARM_ABS32 = 2
R_ARM_GOT_BREL = 26
R_ARM_TARGET1 = 38


class Section(object):
    __slots__ = ("index", "name", "type", "flags", "addr", "offset", "size", "data")

    def __init__(self, index, name, type_, flags, addr, offset, size, data):
        self.index = index
        self.name = name
        self.type = type_
        self.flags = flags
        self.addr = addr
        self.offset = offset
        self.size = size
        self.data = data


class Elf32(object):
    def __init__(self, path):
        with open(path, "rb") as f:
            self.raw = f.read()
        if self.raw[:4] != b"\x7fELF" or self.raw[4] != 1:
            raise SystemExit("not an ELF32 file: %s" % path)
        (self.machine,) = struct.unpack_from("<H", self.raw, 18)
        if self.machine != 40:
            raise SystemExit("input not for ARM (e_machine=%d)" % self.machine)
        (self.entry,) = struct.unpack_from("<I", self.raw, 24)
        (e_shoff,) = struct.unpack_from("<I", self.raw, 32)
        (e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from("<HHH", self.raw, 46)
        self.sections = []
        for i in range(e_shnum):
            base = e_shoff + i * e_shentsize
            (name_off, sh_type, sh_flags, sh_addr, sh_offset, sh_size) = struct.unpack_from(
                "<IIIIII", self.raw, base)
            data = b"" if sh_type == SHT_NOBITS else self.raw[sh_offset:sh_offset + sh_size]
            self.sections.append(Section(i, name_off, sh_type, sh_flags, sh_addr,
                                         sh_offset, sh_size, data))
        strtab = self.sections[e_shstrndx]
        for s in self.sections:
            s.name = self._cstr(strtab.data, s.name)

    @staticmethod
    def _cstr(buf, off):
        end = buf.find(b"\x00", off)
        return buf[off:end].decode("utf-8", "replace")

    def symbols(self):
        """(index, name, bind, type, shndx) for every symbol in every SYMTAB."""
        for s in self.sections:
            if s.type != SHT_SYMTAB:
                continue
            # the symbol string table is the section referenced by sh_link
            (sh_link,) = struct.unpack_from("<I", self.raw, self._shoff(s.index) + 24)
            strtab = self.sections[sh_link].data
            count = s.size // 16
            for i in range(count):
                base = s.offset + i * 16
                (st_name, st_value, st_size, st_info, st_other, st_shndx) = struct.unpack_from(
                    "<IIIBBH", self.raw, base)
                yield (i, self._cstr(strtab, st_name), st_info >> 4, st_info & 0xF, st_shndx)

    def _shoff(self, index):
        (e_shoff,) = struct.unpack_from("<I", self.raw, 32)
        (e_shentsize,) = struct.unpack_from("<H", self.raw, 46)
        return e_shoff + index * e_shentsize


def zehn_extra_string(extra, s):
    pos = len(extra)
    extra.extend(s.encode("ascii", "replace"))
    extra.append(0)
    return pos


def build(elf_path, out_path, name=None, author=None, version=1, notice=None,
          ndless_min=None, ndless_rev_min=None, ndless_max=None, ndless_rev_max=None,
          hww_support=None, verbose=False):
    elf = Elf32(elf_path)
    log = (lambda *a: print(*a)) if verbose else (lambda *a: None)

    exec_data = bytearray()
    skipped_nobits = 0
    relocs = []          # list of (type, offset)
    flags = []           # list of (type, data)
    extra = bytearray()

    if name is not None:
        flags.append((F_NAME, zehn_extra_string(extra, name)))
    if author is not None:
        flags.append((F_AUTHOR, zehn_extra_string(extra, author)))
    if version is not None:
        flags.append((F_EXE_VERSION, version))
    if notice is not None:
        flags.append((F_NOTICE, zehn_extra_string(extra, notice)))
    if ndless_min is not None:
        flags.append((F_VERSION_MIN, ndless_min))
    if ndless_rev_min is not None:
        flags.append((F_REVISION_MIN, ndless_rev_min))
    if ndless_max is not None:
        flags.append((F_VERSION_MAX, ndless_max))
    if ndless_rev_max is not None:
        flags.append((F_REVISION_MAX, ndless_rev_max))
    flags.append((F_RUNS_COLOR, 1))
    flags.append((F_RUNS_CLICKPAD, 1))
    flags.append((F_RUNS_TOUCHPAD, 1))
    flags.append((F_RUNS_32MB, 1))

    # ---- pass 1: undefined symbols + lcd API markers, lay out exec_data ----
    undefined = set()
    using_old_lcd = False
    using_new_lcd = False
    got_address = 0

    for _, sym_name, bind, stype, shndx in elf.symbols():
        if sym_name == "_genzehn_new_lcd_api":
            using_new_lcd = True
        elif sym_name == "_genzehn_old_lcd_api":
            using_old_lcd = True

    for i, sym_name, bind, stype, shndx in elf.symbols():
        if shndx == SHN_UNDEF:
            if bind != STB_WEAK and stype != STT_NOTYPE:
                raise SystemExit("symbol '%s' isn't defined anywhere and not weak!" % sym_name)
            undefined.add(i)
            log("\tsymbol '%s' is undefined, but weak" % sym_name)

    for s in elf.sections:
        if s.type == SHT_SYMTAB:
            continue
        if not (s.flags & SHF_ALLOC):
            continue
        if s.name == ".got":
            got_address = s.addr
        if s.addr < len(exec_data):
            raise SystemExit("section '%s' is overlapping!" % s.name)
        if s.addr > len(exec_data):
            exec_data.extend(b"\x00" * (s.addr - len(exec_data)))
        if s.type == SHT_NOBITS:
            skipped_nobits = s.size
            log("\tNOBITS section '%s' at 0x%x" % (s.name, s.addr))
            continue
        if skipped_nobits:
            exec_data.extend(b"\x00" * skipped_nobits)
            skipped_nobits = 0
        exec_data.extend(b"\x00" * s.size)
        exec_data[s.addr:s.addr + len(s.data)] = s.data

    uses_lcd_blit = None
    if uses_lcd_blit is None:
        if using_old_lcd and using_new_lcd:
            sys.stderr.write("Warning: using both the old and new lcd API!\n")
        elif not using_old_lcd and not using_new_lcd:
            sys.stderr.write("Warning: using neither old nor new lcd API!\n")
        uses_lcd_blit = using_new_lcd
    flags.append((F_USES_LCD_BLIT, 1 if uses_lcd_blit else 0))

    hww = uses_lcd_blit if hww_support is None else hww_support
    flags.append((F_RUNS_HWW, 1 if hww else 0))

    # ---- pass 2: relocations ----
    unaligned_found = False
    undo_relocs = set()

    for s in elf.sections:
        if s.name == ".got":
            tail = s.data[s.size - 4:s.size]
            if struct.unpack("<I", tail)[0] != 0xFFFFFFFF:
                raise SystemExit(".got section doesn't end with 0xFFFFFFFF!")
            if s.addr & 3:
                raise SystemExit(".got section not aligned!")
            relocs.append((ADD_BASE_GOT, s.addr))
            continue

        if s.type == SHT_RELA:
            raise SystemExit("RELA type relocation is not supported!")
        if s.type != SHT_REL:
            continue

        target_name = s.name[4:] if s.name.startswith(".rel") else s.name
        need = False
        for t in elf.sections:
            if t.name == target_name:
                need = bool(t.flags & SHF_ALLOC)
                break
        if not need:
            log("skipping relocation section '%s'" % s.name)
            continue

        count = s.size // 8
        log("relocation section '%s' (%d entries)" % (s.name, count))
        for k in range(count):
            r_offset, r_info = struct.unpack_from("<II", s.data, k * 8)
            sym = r_info >> 8
            rtype = r_info & 0xFF
            if sym in undefined:
                if rtype == R_ARM_GOT_BREL:
                    got_entry = struct.unpack_from("<I", exec_data, r_offset)[0]
                    addr = got_address + got_entry
                    if addr not in undo_relocs:
                        undo_relocs.add(addr)
                        log("\tundo-reloc for 0x%x" % addr)
                continue
            if rtype in (R_ARM_ABS32, R_ARM_TARGET1):
                if r_offset & 3 and not unaligned_found:
                    unaligned_found = True
                    relocs.append((UNALIGNED_RELOC, 0))
                relocs.append((ADD_BASE, r_offset))

    for off in sorted(undo_relocs):
        relocs.append((SET_ZERO, off))

    while len(extra) % 4:
        extra.append(0)

    header_size = 32
    file_size = (header_size + len(relocs) * 4 + len(flags) * 4 + len(extra) + len(exec_data))
    alloc_size = file_size + skipped_nobits

    out = bytearray()
    out += struct.pack("<IIIIIIII", ZEHN_SIGNATURE, ZEHN_VERSION, file_size, len(relocs),
                       len(flags), len(extra), alloc_size, elf.entry)
    for rtype, roff in relocs:
        out += struct.pack("<I", (rtype & 0xFF) | ((roff & 0xFFFFFF) << 8))
    for ftype, fdata in flags:
        out += struct.pack("<I", (ftype & 0xFF) | ((fdata & 0xFFFFFF) << 8))
    out += extra
    out += exec_data

    with open(out_path, "wb") as f:
        f.write(bytes(out))

    log("zehn: %d relocs, %d flags, %d extra, %d exec, %d alloc, entry 0x%x" %
        (len(relocs), len(flags), len(extra), len(exec_data), alloc_size, elf.entry))
    return {"relocs": len(relocs), "flags": len(flags), "extra": len(extra),
            "exec": len(exec_data), "file_size": file_size, "alloc": alloc_size,
            "entry": elf.entry, "size": len(out)}


def info(path):
    with open(path, "rb") as f:
        buf = f.read(5120 * 4)
    words = struct.unpack("<%dI" % (len(buf) // 4), buf[:len(buf) // 4 * 4])
    start = -1
    for i in range(len(words) - 1):
        if words[i] == ZEHN_SIGNATURE and words[i + 1] == ZEHN_VERSION:
            start = i * 4
            break
    if start < 0:
        raise SystemExit("input is not a supported Zehn file")
    with open(path, "rb") as f:
        f.seek(start)
        head = f.read(32)
    (sig, ver, file_size, reloc_count, flag_count, extra_size, alloc_size,
     entry) = struct.unpack("<IIIIIIII", head)
    print("zehn header at 0x%x" % start)
    print("  file_size=%d relocs=%d flags=%d extra=%d alloc=%d entry=0x%x" %
          (file_size, reloc_count, flag_count, extra_size, alloc_size, entry))
    return {"start": start, "header": dict(file_size=file_size, reloc_count=reloc_count,
                                           flag_count=flag_count, extra_size=extra_size,
                                           alloc_size=alloc_size, entry=entry)}


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    cmd = argv[1]
    opts = {}
    i = 2
    while i < len(argv):
        a = argv[i]
        if not a.startswith("--"):
            raise SystemExit("unexpected argument: %s" % a)
        key = a[2:]
        if key in ("verbose", "info", "help"):
            opts[key] = True
            i += 1
            continue
        val = argv[i + 1]
        opts[key] = val
        i += 2

    def as_bool(v):
        return str(v).lower() in ("1", "true", "yes", "on")

    def as_int(v):
        return int(str(v), 0)

    if cmd == "info":
        info(opts["input"])
        return 0
    if cmd != "build":
        raise SystemExit("unknown command: %s" % cmd)

    build(opts["input"], opts["output"],
          name=opts.get("name"),
          author=opts.get("author"),
          version=as_int(opts.get("version", 1)),
          notice=opts.get("notice"),
          ndless_min=as_int(opts["ndless-min"]) if "ndless-min" in opts else None,
          ndless_rev_min=as_int(opts["ndless-rev-min"]) if "ndless-rev-min" in opts else None,
          ndless_max=as_int(opts["ndless-max"]) if "ndless-max" in opts else None,
          ndless_rev_max=as_int(opts["ndless-rev-max"]) if "ndless-rev-max" in opts else None,
          hww_support=as_bool(opts["240x320-support"]) if "240x320-support" in opts else None,
          verbose=bool(opts.get("verbose")))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
