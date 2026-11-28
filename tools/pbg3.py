#!/usr/bin/env python3
"""PBG3 archive reader/writer for the Touhou 6 Nspire port.

The on-disk format is the same one the game uses: a bit-packed header followed
by LZSS streams.  The reader mirrors pbg3/Pbg3Archive.cpp exactly, including the
checksum (a plain sum of every byte the decoder pulls out of the stream, which
is what the game verifies), so archives we write are accepted unchanged.
"""

import struct
import sys

LZSS_DICTSIZE = 0x2000
LZSS_DICTSIZE_MASK = 0x1FFF


class BitReader:
    def __init__(self, data):
        self.data = data
        self.pos = 0
        self.bit = 0x80
        self.cur = 0

    def read_bit(self):
        if self.bit == 0x80:
            self.cur = self.data[self.pos]
            self.pos += 1
        v = 1 if (self.cur & self.bit) else 0
        self.bit >>= 1
        if self.bit == 0:
            self.bit = 0x80
        return v

    def read_int(self, bits):
        res = 0
        remaining = 1 << (bits - 1)
        while remaining:
            if self.read_bit():
                res |= remaining
            remaining >>= 1
        return res

    def read_varint(self):
        hdr = 0
        if self.read_bit():
            hdr = 2
        if self.read_bit():
            hdr |= 1
        ml = {0: 0x80, 1: 0x8000, 2: 0x800000, 3: 0x80000000}[hdr]
        res = 0
        while ml:
            if self.read_bit():
                res |= ml
            ml >>= 1
        return res

    def align(self):
        if self.bit != 0x80:
            self.bit = 0x80

    def read_string(self):
        out = bytearray()
        while True:
            c = self.read_int(8)
            if c == 0:
                break
            out.append(c)
        return out.decode('latin-1')


class BitWriter:
    def __init__(self):
        self.buf = bytearray()
        self.bit = 0x80
        self.cur = 0

    def write_bit(self, v):
        if v:
            self.cur |= self.bit
        self.bit >>= 1
        if self.bit == 0:
            self.buf.append(self.cur)
            self.cur = 0
            self.bit = 0x80

    def write_int(self, value, bits):
        remaining = 1 << (bits - 1)
        while remaining:
            self.write_bit(1 if (value & remaining) else 0)
            remaining >>= 1

    def write_varint(self, value):
        if value <= 0xFF:
            hdr, ml = 0, 0x80
        elif value <= 0xFFFF:
            hdr, ml = 1, 0x8000
        elif value <= 0xFFFFFF:
            hdr, ml = 2, 0x800000
        else:
            hdr, ml = 3, 0x80000000
        self.write_bit(1 if (hdr & 2) else 0)
        self.write_bit(1 if (hdr & 1) else 0)
        while ml:
            self.write_bit(1 if (value & ml) else 0)
            ml >>= 1

    def write_string(self, s):
        for ch in s.encode('latin-1'):
            self.write_int(ch, 8)
        self.write_int(0, 8)

    def align(self):
        if self.bit != 0x80:
            self.buf.append(self.cur)
            self.cur = 0
            self.bit = 0x80

    def tell(self):
        return len(self.buf) + (0 if self.bit == 0x80 else 1)


def lzss_decompress(raw, out_size):
    """Mirror of Pbg3Archive::ReadDecompressEntry, checksum included."""
    out = bytearray()
    dict_ = bytearray(LZSS_DICTSIZE)
    dict_head = 1
    pos = 0
    bitmask = 0x80
    cur = 0
    checksum = 0
    size = len(raw)

    def fetch():
        nonlocal cur, checksum, pos
        if bitmask == 0x80:
            if pos < size:
                cur = raw[pos]
                pos += 1
            else:
                cur = 0
            checksum = (checksum + cur) & 0xFFFFFFFF

    def read_flag():
        nonlocal bitmask
        fetch()
        op = cur & bitmask
        bitmask >>= 1
        if bitmask == 0:
            bitmask = 0x80
        return op

    def read_bits(n):
        nonlocal bitmask
        res = 0
        out_mask = 1 << (n - 1)
        while out_mask:
            fetch()
            if cur & bitmask:
                res |= out_mask
            out_mask >>= 1
            bitmask >>= 1
            if bitmask == 0:
                bitmask = 0x80
        return res

    while True:
        opcode = read_flag()
        if opcode:
            c = read_bits(8)
            out.append(c)
            dict_[dict_head] = c & 0xFF
            dict_head = (dict_head + 1) & LZSS_DICTSIZE_MASK
        else:
            off = read_bits(13)
            if off == 0:
                break
            n = read_bits(4) + 3
            for i in range(n):
                c = dict_[(off + i) & LZSS_DICTSIZE_MASK]
                out.append(c)
                dict_[dict_head] = c
                dict_head = (dict_head + 1) & LZSS_DICTSIZE_MASK
        if len(out) > out_size + 4096:
            raise ValueError('overrun')

    while bitmask != 0x80:
        read_flag()
    return bytes(out), checksum


def lzss_compress(data):
    """Greedy LZSS matching the game's decoder (8 KiB ring, len 3..18).

    A match is (13-bit ring offset, 4-bit length-3); a zero offset is the
    end-of-stream marker, so ring offset 0 is reserved and skipped.
    """
    n = len(data)
    w = BitWriter()
    head = {}                      # 3-byte key -> list of output positions
    pos = 0
    while pos < n:
        best_len = 0
        best_off = 0
        if pos + 3 <= n:
            key = data[pos:pos + 3]
            cand = head.get(key)
            if cand is None:
                cand = head[key] = []
            else:
                for p in reversed(cand):
                    if pos - p > LZSS_DICTSIZE:
                        break
                    off = (p + 1) & LZSS_DICTSIZE_MASK
                    if off == 0:
                        continue
                    length = 3
                    limit = min(18, n - pos)
                    while length < limit and data[p + length] == data[pos + length]:
                        length += 1
                    if length > best_len:
                        best_len = length
                        best_off = off
                        if length == 18:
                            break
            cand.append(pos)
            if len(cand) > 64:
                del cand[0]
        if best_len >= 3:
            w.write_bit(0)
            w.write_int(best_off, 13)
            w.write_int(best_len - 3, 4)
            for k in range(1, best_len):
                if pos + k + 3 <= n:
                    kk = data[pos + k:pos + k + 3]
                    lst = head.get(kk)
                    if lst is None:
                        head[kk] = [pos + k]
                    else:
                        lst.append(pos + k)
            pos += best_len
        else:
            w.write_bit(1)
            w.write_int(data[pos], 8)
            pos += 1
    w.write_bit(0)
    w.write_int(0, 13)
    w.align()
    return bytes(w.buf)


def compute_checksum(raw):
    """Checksum the decoder will compute for `raw`, i.e. sum of fetched bytes."""
    pos = 0
    bitmask = 0x80
    checksum = 0
    # A fetch happens every time the bit mask wraps to 0x80.
    # Walk the stream the same way the decoder does; the pattern is irregular,
    # so just replay the decompressor and keep its checksum.
    _, ck = lzss_decompress(raw, 1 << 28)
    return ck


class Entry:
    __slots__ = ('unk1', 'unk2', 'checksum', 'offset', 'size', 'name')

    def __init__(self):
        self.unk1 = self.unk2 = self.checksum = self.offset = self.size = 0
        self.name = ''


class Archive:
    def __init__(self):
        self.entries = []
        self.table_offset = 0
        self.data = b''

    @classmethod
    def load(cls, path):
        a = cls()
        a.data = open(path, 'rb').read()
        br = BitReader(a.data)
        magic = 0
        for i in range(4):
            magic |= br.read_int(8) << (8 * i)
        if magic != 0x33474250:
            raise ValueError('not a PBG3 archive: %s' % path)
        n = br.read_varint()
        a.table_offset = br.read_varint()
        br = BitReader(a.data)
        br.pos = a.table_offset
        br.bit = 0x80
        for _ in range(n):
            e = Entry()
            e.unk2 = br.read_varint()
            e.unk1 = br.read_varint()
            e.checksum = br.read_varint()
            e.offset = br.read_varint()
            e.size = br.read_varint()
            e.name = br.read_string()
            a.entries.append(e)
        return a

    def raw(self, idx):
        e = self.entries[idx]
        end = self.table_offset if idx == len(self.entries) - 1 else self.entries[idx + 1].offset
        return self.data[e.offset:end]

    def read(self, idx):
        data, ck = lzss_decompress(self.raw(idx), self.entries[idx].size)
        return data

    def write(self, path, payloads):
        """payloads: list of bytes, one per entry (in archive order)."""
        assert len(payloads) == len(self.entries)
        streams = [lzss_compress(p) for p in payloads]
        checks = [compute_checksum(s) for s in streams]

        def header(table_off):
            h = BitWriter()
            for ch in b'PBG3':
                h.write_int(ch, 8)
            h.write_varint(len(self.entries))
            h.write_varint(table_off)
            h.align()
            return bytes(h.buf)

        data_len = sum(len(s) for s in streams)

        # Layout matches the retail archives: header, then the entry payloads,
        # then the file table at the very end.  The reader sizes the last entry
        # as (tableOffset - dataOffset), so the table must trail the data.
        table_off = 0
        for _ in range(16):
            h = header(table_off)
            new_off = len(h) + data_len
            if new_off == table_off:
                break
            table_off = new_off
        h = header(table_off)
        assert len(h) + data_len == table_off, (len(h), data_len, table_off)

        t = BitWriter()
        off = len(h)
        for i, e in enumerate(self.entries):
            t.write_varint(e.unk2)
            t.write_varint(e.unk1)
            t.write_varint(checks[i])
            t.write_varint(off)
            t.write_varint(len(payloads[i]))
            t.write_string(e.name)
            off += len(streams[i])
        t.align()

        out = bytearray(h)
        for s in streams:
            out += s
        out += t.buf
        open(path, 'wb').write(bytes(out))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    for path in sys.argv[1:]:
        a = Archive.load(path)
        print('%s: %d entries, table@%d, %d bytes' % (path, len(a.entries), a.table_offset, len(a.data)))
        for i, e in enumerate(a.entries):
            raw = a.raw(i)
            head = raw[:8]
            print('  %2d %-40s size=%-8d raw=%-7d unk=%d/%d head=%s' %
                  (i, e.name, e.size, len(raw), e.unk1, e.unk2, head.hex()))


if __name__ == '__main__':
    main()
