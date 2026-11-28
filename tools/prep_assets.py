#!/usr/bin/env python3
"""Pre-process the TH06 .DAT archives for the Nspire port.

Everything the device can do faster offline is done here, so the runtime only
has to memcpy:

  * the five full-screen paintings (th06logo/music/result/select00/title00) are
    640x480 JPEG, which the port cannot decode at all and which the engine would
    otherwise have to downscale at load time.  They are decoded, box-filtered to
    exactly 320x240 (the same 2x2 average NspireShrinkSurface performs) and
    stored as raw RGB565.
  * every other entry is copied through byte for byte, so .anm/.ecl/.std/.wav
    and the 256x256 sprite sheets keep their exact sizes -- the .anm files store
    sprite rectangles in texture pixel coordinates, so resizing a sheet would
    silently mis-align every sprite.

Raw payloads are wrapped in a tiny header the loader recognises:

    'N','S','R','X'   u16 width   u16 height   u8 format   u8 pad[3]

with format 0 = RGB565 little-endian and 1 = ARGB4444 little-endian, followed
by width*height pixels, row major.
"""

import io
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from pbg3 import Archive  # noqa: E402

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    Image = None

MAGIC = b'NSRX'
FMT_RGB565 = 0
FMT_ARGB4444 = 1

ARCHIVES = ['th06c_CM', 'th06c_IN', 'th06c_TL', 'th06c_ST', 'th06c_ED']


def pack_rgb565(im, width, height):
    im = im.convert('RGB')
    if im.size != (width, height):
        im = im.resize((width, height), Image.BOX)
    out = bytearray(width * height * 2)
    i = 0
    for (r, g, b) in im.getdata():
        v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        out[i] = v & 0xFF
        out[i + 1] = v >> 8
        i += 2
    return bytes(out)


def wrap(width, height, fmt, pixels):
    return MAGIC + struct.pack('<HHB', width, height, fmt) + b'\0\0\0' + pixels


def find_src(src_dir, name):
    """Original game archives are `name.DAT`; a previous prep pass leaves
    `name.DAT.tns`. Accept either so the tool can be rerun on its own output."""
    for cand in (name + '.DAT', name + '.DAT.tns'):
        path = os.path.join(src_dir, cand)
        if os.path.exists(path):
            return path
    raise SystemExit('missing archive: %s (looked for %s.DAT and %s.DAT.tns in %s)'
                     % (name, name, name, src_dir))


def prep(src_dir, dst_dir):
    os.makedirs(dst_dir, exist_ok=True)
    for name in ARCHIVES:
        src = find_src(src_dir, name)
        dst = os.path.join(dst_dir, name + '.DAT.tns')
        a = Archive.load(src)
        payloads = []
        kept = 0
        for i, e in enumerate(a.entries):
            data = a.read(i)
            if e.name.lower().endswith('.jpg'):
                im = Image.open(io.BytesIO(data))
                w, h = im.size
                # Exactly the condition NspireShrinkSurface applies at load
                # time: art that is at least twice the panel gets halved.
                if w >= 640 and h >= 480:
                    tw, th = w // 2, h // 2
                    pixels = pack_rgb565(im, tw, th)
                    data = wrap(tw, th, FMT_RGB565, pixels)
                    print('  %-16s %4dx%-4d -> %dx%d raw565 (%d B)' % (e.name, w, h, tw, th, len(data)))
                else:
                    print('  %-16s %4dx%-4d kept as jpeg (%d B)' % (e.name, w, h, len(data)))
            kept += 1
            payloads.append(data)
        a.write(dst, payloads)
        print('%s: %d entries, %d -> %d bytes' % (name, kept, os.path.getsize(src), os.path.getsize(dst)))


def main():
    if Image is None:
        raise SystemExit('Pillow is required to decode the JPEG paintings')
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    src = os.path.join(root, 'game', 'original')
    dst = os.path.join(root, 'game', 'prepped')
    if len(sys.argv) > 2:
        src, dst = sys.argv[1], sys.argv[2]
    prep(src, dst)


if __name__ == '__main__':
    main()
