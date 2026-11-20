"""Measure the ink of the dialogue font's full-width glyphs from screenshots.

The innkeeper test shows lines that each start with a full-cell block (■)
followed by one glyph per 36 px cell (build/measure_lines.txt, made by the
measure step in NOTES.md). For every glyph this finds the first and last
ink column inside its cell and writes text/glyph_ink.tsv: char, left, right.

usage: thirdparty/.venv/bin/python tools/measure_glyphs.py LINES.txt SHOT.png...
"""
import sys

from PIL import Image

CELL = 36
DARK = 110  # text is dark brown on parchment


def dark(px):
    r, g, b = px[:3]
    return (r + g + b) / 3 < DARK


def blocks(img):
    """[(x0, y0, x1, y1)] of the ■ markers, top to bottom."""
    px = img.load()
    found = []
    # The dialogue box text starts near x=230, rows between y=500 and 700.
    for y in range(500, 700):
        for x in range(190, 300):
            if not dark(px[x, y]) or dark(px[x - 1, y]):
                continue
            # a ■ is a solid dark square about 20 px wide, parchment around it
            run = 0
            while dark(px[x + run, y]):
                run += 1
            if 16 <= run <= 30 and not dark(px[x + run + 1, y]):
                yy = y
                while dark(px[x + run // 2, yy]):
                    yy += 1
                if 16 <= yy - y <= 30 and not any(abs(y - b[1]) < 30 for b in found):
                    found.append((x, y, x + run, yy))
            break
    return found


def measure(img, lines):
    px = img.load()
    out = {}
    for (bx0, by0, bx1, by1), line in zip(blocks(img), lines):
        center = (bx0 + bx1) / 2
        origin = center - CELL / 2  # ■ sits centred in its cell
        top, bottom = by0 - 8, by1 + 8
        for k, ch in enumerate(line[1:], 1):
            left = int(round(origin + k * CELL))
            cols = [x - left for x in range(left, left + CELL)
                    if any(dark(px[x, y]) for y in range(top, bottom))]
            if cols:
                out[ch] = (cols[0], cols[-1])
    return out


def main():
    lines = open(sys.argv[1], encoding='utf-8').read().split('\n')
    ink = {}
    shots = sys.argv[2:]
    for i, shot in enumerate(shots):
        img = Image.open(shot).convert('RGB')
        ink.update(measure(img, lines[i * 3:i * 3 + 3]))
    out = 'text/glyph_ink.tsv'
    table = {}  # earlier measurements stay; new ones replace or append
    try:
        for row in open(out, encoding='utf-8'):
            if not row.startswith('#'):
                ch, left, right = row.rstrip('\n').split('\t')
                table[ch] = (int(left), int(right))
    except FileNotFoundError:
        pass
    table.update(ink)
    with open(out, 'w', encoding='utf-8') as f:
        f.write('# char\tleft\tright  (ink columns inside the 36 px cell)\n')
        for ch, (left, right) in table.items():
            f.write('%s\t%d\t%d\n' % (ch, left, right))
    missing = [ch for line in lines for ch in line[1:] if ch not in ink]
    print(len(ink), 'glyphs measured; missing:', ''.join(missing))


if __name__ == '__main__':
    main()
