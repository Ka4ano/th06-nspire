#!/usr/bin/env python3
"""Generate the 12x12 overlay-UI font blob (`tns/v24_font/font_data.h`).

The device UI (pause dialog and friends) draws text with a tiny bitmap font that
is compiled into the binary as an `NFNT` container:

    0   'NFNT'
    4   u16 version  (=1)
    6   u16 glyph width  (=12)
    8   u16 glyph height (=12)
    10  u16 glyph count
    12  u16 code[count]        ascending Unicode codepoints
    12+2*count  count * 18 bytes, 12x12 = 144 bits, row major, MSB first
    (total = 12 + 20 * count bytes)

**No font is shipped in this repository.** Fonts are copyrighted by their
authors, and a 12x12 bitmap derived from one is a derivative work, so the blob
is generated locally from a font *you* are allowed to use. Point `--font` at a
TTF/OTF/TTC and rerun:

    python tns/tools/genfont.py --font C:/Windows/Fonts/simhei.ttf
    python tns/tools/genfont.py --font /path/to/zpix.ttf --out tns/v24_font/font_data.h

Requirements: Pillow (FreeType). The glyphs are rasterised at the requested
pixel size and thresholded, so a *pixel* font designed at 12px (Zpix, Fusion
Pixel, Unifont) gives much crisper results than an outline font.

Character set: ASCII 0x20..0x7E, every codepoint reachable through GB2312
(the Chinese patch's text), plus every non-ASCII codepoint that appears in the
sources (so UI strings can never silently go missing).
"""

import argparse
import pathlib
import re
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:  # pragma: no cover
    sys.exit("Pillow is required: python -m pip install pillow")

W = H = 12
BYTES_PER_GLYPH = W * H // 8  # 18


def gb2312_codepoints():
    """Every Unicode codepoint reachable by decoding a GB2312 byte pair."""
    out = set()
    for lead in range(0xA1, 0xF8):
        for trail in range(0xA1, 0xFF):
            try:
                ch = bytes((lead, trail)).decode("gb2312")
            except UnicodeDecodeError:
                continue
            if len(ch) == 1:
                out.add(ord(ch))
    return out


def source_codepoints(root):
    """Non-ASCII codepoints that literally appear in the sources."""
    out = set()
    for path in root.rglob("*"):
        if path.suffix not in (".cpp", ".hpp", ".h", ".c"):
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except (UnicodeDecodeError, OSError):
            continue
        for ch in text:
            if ord(ch) > 0x7F:
                out.add(ord(ch))
    return out


def render_glyph(font, ch):
    """Rasterise one character into a 12x12 bit matrix, MSB first per row.

    The glyph is drawn straight at the target size, with no supersampling: the
    device draws these bitmaps 1:1 into a 320x240 framebuffer, so what matters
    is that the hinted stem grid lands on whole pixels. Rendering large and
    box-filtering down (the obvious first idea) averages the stems away and the
    dialog comes out as dust.
    """
    img = Image.new("L", (W, H), 0)
    draw = ImageDraw.Draw(img)
    draw.text((0, 0), ch, fill=255, font=font)
    px = img.load()

    rows = []
    for y in range(H):
        bits = 0
        for x in range(W):
            if px[x, y] >= 100:
                bits |= 1 << (W - 1 - x)
        rows.extend(((bits >> (W - 1 - i)) & 1) for i in range(W))
    return rows


def pack(rows):
    """144 bits, row major, MSB first -> 18 bytes."""
    out = bytearray(BYTES_PER_GLYPH)
    for i, bit in enumerate(rows):
        if bit:
            out[i >> 3] |= 1 << (7 - (i & 7))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--font", required=True, help="TTF/OTF/TTC to rasterise")
    ap.add_argument("--size", type=int, default=W, help=f"pixel size (default {W})")
    ap.add_argument("--out", default=None, help="output header (default tns/v24_font/font_data.h)")
    ap.add_argument("--src", default=None, help="source root to scan for extra characters")
    ap.add_argument("--index", type=int, default=0, help="face index inside a .ttc")
    args = ap.parse_args()

    here = pathlib.Path(__file__).resolve()
    repo = here.parent.parent.parent  # tns/tools/genfont.py -> repo root
    out = pathlib.Path(args.out) if args.out else repo / "tns/v24_font/font_data.h"
    src = pathlib.Path(args.src) if args.src else repo / "src"

    if args.size != W:
        sys.exit(f"the device blitter is fixed at {W}x{W} (18 bytes per glyph), "
                 f"so --size must be {W}; {args.size} would be ignored")

    font_path = pathlib.Path(args.font)
    if not font_path.exists():
        sys.exit(f"font not found: {font_path}")
    try:
        font = ImageFont.truetype(str(font_path), args.size, index=args.index)
    except OSError as exc:
        sys.exit(f"cannot open font: {exc}")

    codes = set(range(0x20, 0x7F))
    codes |= gb2312_codepoints()
    codes |= source_codepoints(src)
    codes.discard(0)
    codes = sorted(codes)

    blob = bytearray()
    blob += b"NFNT"
    blob += (1).to_bytes(2, "little")
    blob += W.to_bytes(2, "little")
    blob += H.to_bytes(2, "little")
    blob += len(codes).to_bytes(2, "little")
    if len(codes) > 0xFFFF:
        sys.exit(f"too many glyphs ({len(codes)}) for a u16 count")

    cache = {}
    code_table = bytearray()
    glyph_data = bytearray()
    for code in codes:
        ch = chr(code)
        if ch not in cache:
            cache[ch] = bytes(pack(render_glyph(font, ch)))
        code_table += code.to_bytes(2, "little")
        glyph_data += cache[ch]
    # The container is header, then the whole code table, then the whole glyph
    # data: 12 + 2*count + 18*count bytes.
    blob += code_table
    blob += glyph_data

    out.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "/* Generated by tns/tools/genfont.py -- do not edit.",
        f" * source font: {font_path.name} (size {args.size}px, face {args.index})",
        f" * {len(codes)} glyphs, {W}x{H}, 18 bytes each, NFNT container.",
        " *",
        " * This file is NOT part of the repository: fonts are copyrighted, and the",
        " * bitmap is a derivative. Regenerate it from a font you may use; see",
        " * docs/building.md. */",
        "",
        f"#define FONT_BYTES {len(blob)}u",
        f"static const unsigned char g_font_blob[FONT_BYTES] = {{",
    ]
    for i in range(0, len(blob), 16):
        lines.append("    " + ",".join(f"0x{b:02X}" for b in blob[i : i + 16]) + ",")
    lines.append("};")
    lines.append("")
    out.write_text("\n".join(lines), encoding="utf-8")

    print(f"font      {font_path.name} @{args.size}px")
    print(f"glyphs    {len(codes)} ({codes[0]:04X}..{codes[-1]:04X})")
    print(f"blob      {len(blob)} bytes")
    print(f"written   {out}")


if __name__ == "__main__":
    main()
