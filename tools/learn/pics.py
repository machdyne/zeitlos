#!/usr/bin/env python3
"""
pics.py -- a course's pictures, made as learn draws them (docs/learn_format.md,
"Pictures").

    python3 tools/learn/pics.py COURSE [--width 480] [--lines FILE...] [--force]

Every `![words](FILE)` in the course's lessons (and lectures) is a
picture: FILE is the original (PNG, JPEG, ...), and learn draws FILE's
.lpi beside it -- one bit a pixel, dithered here once, each row
run-length coded (sw/apps/learn/lpic.h) -- the same on Zeitlos, Linux
and the web, and quick to draw on the slowest board.

- At most --width pixels wide (default 480: a figure pane's width on a
  640x480 screen, twice the pane's 320x240 units would waste the card).
- Photographs: grey, contrast stretched, Floyd-Steinberg dithered.
- Line art (engravings, plates, maps: --lines FILE, or a name ending
  -lines.png): a threshold instead of dither -- crisper and smaller.

Also checks media.cfg: every picture needs a line there with its
source and licence (learncheck checks it too).
"""

import argparse
import os
import re
import sys

try:
    from PIL import Image, ImageOps
except ImportError:
    sys.exit('pics.py needs Pillow: pip install pillow')

PIC = re.compile(r'!\[([^\]]*)\]\(([^)\s]+)\)')


def lessons(course):
    for root, dirs, files in os.walk(course):
        dirs[:] = sorted(d for d in dirs if not d.startswith('.') and d != 'lib')
        for f in sorted(files):
            if f.endswith('.md') and f not in ('README.md', 'OUTLINE.md'):
                yield os.path.join(root, f)


def packbits(row):
    out, i, n = bytearray(), 0, len(row)
    while i < n:
        j = i
        while j + 1 < n and row[j + 1] == row[i] and j - i < 127:
            j += 1
        if j > i:
            out += bytes([257 - (j - i + 1), row[i]])
            i = j + 1
            continue
        j = i
        while j < n and j - i < 128 and not (j + 2 < n and row[j] == row[j + 1] == row[j + 2]):
            j += 1
        out += bytes([j - i - 1]) + row[i:j]
        i = j
    return bytes(out)


def lpi(img):
    """'1'-mode image (0 = dark in PIL) -> LPI1 bytes, 1 = dark"""
    w, h = img.size
    inv = ImageOps.invert(img.convert('L')).convert('1', dither=Image.Dither.NONE)
    raw = inv.tobytes()			# rows of (w+7)//8 bytes, MSB first; 1 = was dark
    rb = (w + 7) // 8
    body = b''.join(packbits(raw[y * rb:(y + 1) * rb]) for y in range(h))
    return b'LPI1' + bytes([w & 255, w >> 8, h & 255, h >> 8]) + body


def make(src, dst, width, lines):
    im = Image.open(src)
    im = ImageOps.exif_transpose(im).convert('L')
    if im.width > width:
        im = im.resize((width, max(1, round(im.height * width / im.width))), Image.LANCZOS)
    im = ImageOps.autocontrast(im, cutoff=1)
    if lines:
        bw = im.point(lambda v: 255 if v > 150 else 0).convert('1', dither=Image.Dither.NONE)
    else:
        bw = im.convert('1', dither=Image.Dither.FLOYDSTEINBERG)
    data = lpi(bw)
    with open(dst + '.new', 'wb') as fh:
        fh.write(data)
    os.replace(dst + '.new', dst)
    return bw.size, len(data)


def main():
    ap = argparse.ArgumentParser(description="make a course's pictures as learn draws them")
    ap.add_argument('course')
    ap.add_argument('--width', type=int, default=480)
    ap.add_argument('--lines', nargs='*', default=[], help='pictures that are line art')
    ap.add_argument('--force', action='store_true')
    a = ap.parse_args()
    media = ''
    mp = os.path.join(a.course, 'media.cfg')
    if os.path.exists(mp):
        with open(mp, encoding='utf-8') as fh:
            media = fh.read()
    seen, total_src, total_lpi, problems = set(), 0, 0, 0
    for les in lessons(a.course):
        with open(les, encoding='utf-8') as fh:
            for m in PIC.finditer(fh.read()):
                src = m.group(2)
                if src in seen:
                    continue
                seen.add(src)
                full = os.path.join(a.course, src)
                if '..' in src or src.startswith('/') or not os.path.exists(full):
                    print('pics.py: %s: %s is not in the course' % (les, src))
                    problems += 1
                    continue
                dst = os.path.splitext(full)[0] + '.lpi'
                if not re.search(r'(?m)^%s\s*=' % re.escape(src), media):
                    print('pics.py: %s has no line in media.cfg (its source and licence)' % src)
                    problems += 1
                if os.path.exists(dst) and not a.force and os.path.getmtime(dst) >= os.path.getmtime(full):
                    total_lpi += os.path.getsize(dst)
                    total_src += os.path.getsize(full)
                    continue
                lines = src in a.lines or os.path.splitext(src)[0].endswith('-lines')
                size, n = make(full, dst, a.width, lines)
                total_src += os.path.getsize(full)
                total_lpi += n
                print('%-40s %4dx%-4d %7d bytes (original %d)%s' % (src, size[0], size[1], n, os.path.getsize(full),
                      ', line art' if lines else ''))
    print('pics.py: %d pictures, %d KB as learn draws them (%d KB originals)%s' % (
        len(seen), total_lpi // 1024, total_src // 1024, ', %d problems' % problems if problems else ''))
    sys.exit(1 if problems else 0)


if __name__ == '__main__':
    main()
