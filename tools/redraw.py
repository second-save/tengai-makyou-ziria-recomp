"""Redraw Japanese words in a decoded texture with English (tools/xtex.py png).

    thirdparty/.venv/bin/python tools/redraw.py ORIG.png TABLE.tsv OUT.png

TABLE rows: x0 y0 x1 y1 kind JP EN [max font px] (text/gfx/*.tsv). Each box is cleared
and the English drawn inside it, sized to fit, in the colours sampled from
the Japanese it replaces:
  word    small mincho label: dark fill, light halo
  banner  brush title: large, heavy, light halo
  badge   round icon: the disc stays, its glyph is painted over with the
          disc colour and the letters drawn in the glyph colour
  light   light or coloured letters with a dark outline
  vword   vertical label: the English drawn rotated, reading top to bottom
  tileN   glyph on a coloured tile (compass): painted over, letter turned N
          degrees counter-clockwise
  mapplate  a map's vertical name plate (opaque): the black ink painted out
          from the plate around it, the English drawn turned, top to bottom
  maplabel  a label on a map (opaque): the ink painted out, the English drawn
          across, centred, up to twice the label's width
  sign    a town's arrival sign (tools/kplate.py): ink of any colour (dark on
          parchment, light on the blue signs) painted out, the English
          drawn turned, top to bottom, in the ink's colour
Font: EB Garamond (tools/fonts, OFL; docs/fonts.md).
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

# EB Garamond, SIL OFL 1.1 (tools/fonts/OFL-EBGaramond.txt): a variable font,
# weight 500 for labels, 700 for titles and badges.
FONT = os.path.join(os.path.dirname(__file__), 'fonts', 'EBGaramond-wght.ttf')
_cache = {}


def font(size, bold):
    key = (size, bold)
    if key not in _cache:
        f = ImageFont.truetype(FONT, size)
        f.set_variation_by_axes([700 if bold else 500])
        _cache[key] = f
    return _cache[key]


# A long word is drawn narrower (down to this width ratio) before it is drawn
# smaller: the boxes are sized for two or three kanji, and shrinking a word
# like "Settings" to fit one made the labels hard to read (user, 2026-11-24).
SQUEEZE = 0.65


def fit(text, w, h, bold, max_size):
    """(font, bbox, x scale): the largest size whose height fits h and whose
    width fits w when squeezed by at most SQUEEZE."""
    for size in range(max_size, 6, -1):
        f = font(size, bold)
        x0, y0, x1, y1 = f.getbbox(text)
        if y1 - y0 <= h and (x1 - x0) * SQUEEZE <= w:
            return f, (x0, y0, x1, y1), min(1.0, w / max(1, x1 - x0))
    f = font(7, bold)
    return f, f.getbbox(text), 1.0


def sample(px, mask):
    sel = px[mask]
    return tuple(int(v) for v in np.median(sel, 0)) if len(sel) else (60, 40, 20, 255)


def draw_text(img, box, text, fill, halo, halo_px, bold, max_size, outline=None, rotate=False):
    if rotate:  # draw into a turned box, then turn it back into place
        x0, y0, x1, y1 = box
        tile = Image.new('RGBA', (y1 - y0, x1 - x0), (0, 0, 0, 0))
        draw_text(tile, (0, 0, y1 - y0, x1 - x0), text, fill, halo, halo_px, bold, max_size, outline)
        img.alpha_composite(tile.rotate(-90, expand=True), (x0, y0))
        return
    x0, y0, x1, y1 = box
    w, h = x1 - x0, y1 - y0
    f, (bx0, by0, bx1, by1), sx = fit(text, w - 2 * halo_px, h - 2 * halo_px, bold, max_size)
    # Draw into a tile around the text (room for halo and outline), squeeze
    # it to sx of its width, then centre it in the box.
    pad = halo_px * 2 + 3
    tw, th = bx1 - bx0 + 2 * pad, by1 - by0 + 2 * pad
    tile = Image.new('RGBA', (tw, th), (0, 0, 0, 0))
    org = (pad - bx0, pad - by0)
    if halo_px:
        glow = Image.new('RGBA', (tw, th), (0, 0, 0, 0))
        ImageDraw.Draw(glow).text(org, text, font=f, fill=halo,
                                  stroke_width=halo_px, stroke_fill=halo)
        tile = Image.alpha_composite(tile, glow.filter(ImageFilter.GaussianBlur(halo_px / 2)))
    d = ImageDraw.Draw(tile)
    if outline:
        d.text(org, text, font=f, fill=fill, stroke_width=2, stroke_fill=outline)
    else:
        d.text(org, text, font=f, fill=fill)
    if sx < 1:
        tile = tile.resize((max(1, round(tw * sx)), th), Image.LANCZOS)
    layer = Image.new('RGBA', img.size, (0, 0, 0, 0))
    layer.alpha_composite(tile, (x0 + (w - tile.width) // 2, y0 + (h - th) // 2))
    img.alpha_composite(layer)


def paint_out(rgb, mask):
    """rgb with the mask's pixels filled in from around them (spread inwards
    by repeated blurring), plus grain like the rest's so a patterned plate
    does not get a flat patch."""
    work = rgb.astype(float)
    known = ~mask
    work[mask] = np.median(work[known], 0) if known.any() else 128
    for _ in range(60):
        blur = np.array(Image.fromarray(work.astype(np.uint8)).filter(ImageFilter.BoxBlur(2))).astype(float)
        work[mask] = blur[mask]
    smooth = np.array(Image.fromarray(rgb.astype(np.uint8)).filter(ImageFilter.BoxBlur(2))).astype(float)
    grain = (rgb.astype(float) - smooth)[known].std(0) if known.any() else 0
    noise = np.random.default_rng(1).normal(0, 1, work.shape) * grain
    work[mask] += noise[mask]
    return np.clip(work, 0, 255).astype(np.uint8)


def map_ink(rgb):
    """The black (near-grey) strokes of a map's kanji, grown 2 px to take their
    soft edges; the plates' dark olive frame lines stay."""
    ink = (rgb.max(2) < 80) & (rgb.max(2) - rgb.min(2) < 40)
    grown = Image.fromarray((ink * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))
    return ink, np.array(grown) > 0


def sign_ink(rgb):
    """Strokes far from the panel's median brightness, grown 2 px."""
    lum = rgb.astype(int).sum(2) / 3
    ink = np.abs(lum - np.median(lum)) > 70
    grown = Image.fromarray((ink * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))
    return ink, np.array(grown) > 0


def redraw_map(img, box, kind, en, px):
    rgb = px[:, :, :3]
    core, mask = sign_ink(rgb) if kind == 'sign' else map_ink(rgb)
    back = sample(px, ~mask)
    region = px.copy()
    region[:, :, :3] = paint_out(rgb, mask)
    img.paste(Image.fromarray(region), box[:2])
    # The maps' kanji are black; labels over trees need a light halo to read.
    fill = (20, 16, 12, 255)
    halo = (back[0], back[1], back[2], 220) if kind == 'mapplate' else (238, 228, 200, 230)
    x0, y0, x1, y1 = box
    if kind == 'mapplate':
        draw_text(img, (x0 + 12, y0 + 6, x1 - 12, y1 - 6), en, fill, halo, 1, True, 32, rotate=True)
    elif kind == 'sign':
        fill = sample(px, core)
        draw_text(img, (x0 + 4, y0, x1 - 4, y1), en, fill, (back[0], back[1], back[2], 160), 1,
                  True, 60, rotate=True)
    else:
        w = max(int((x1 - x0) * 2), 110)
        cx = (x0 + x1) // 2
        draw_text(img, (cx - w // 2, y0 - 2, cx + w // 2, y1 + 2), en, fill, halo, 2, True,
                  max(14, min(24, y1 - y0 - 8)))


def redraw(src, table, out):
    img = Image.open(src).convert('RGBA')
    for line in open(table, encoding='utf-8'):
        if not line.strip() or line.startswith('#'):
            continue
        cols = line.rstrip('\n').split('\t')
        x0, y0, x1, y1, kind, jp, en = cols[:7]
        size = int(cols[7]) if len(cols) > 7 else 36  # optional: largest font px
        box = tuple(int(v) for v in (x0, y0, x1, y1))
        px = np.array(img.crop(box))
        a = px[:, :, 3]
        lum = px[:, :, :3].astype(int).sum(2)
        if kind in ('mapplate', 'maplabel', 'sign'):
            redraw_map(img, box, kind, en, px)
            continue
        if kind == 'badge':
            h, w = a.shape
            yy, xx = np.mgrid[0:h, 0:w]
            r = min(w, h) / 2
            inner = (xx - w / 2 + .5) ** 2 + (yy - h / 2 + .5) ** 2 < (r * 0.8) ** 2
            ring = inner & ((xx - w / 2 + .5) ** 2 + (yy - h / 2 + .5) ** 2 > (r * 0.6) ** 2)
            disc = sample(px, ring & (a > 200))
            dist = np.abs(px[:, :, :3].astype(int) - np.array(disc[:3])).sum(2)
            far = inner & (a > 200)
            glyph = sample(px, far & (dist >= np.percentile(dist[far], 80))) if far.any() else (255, 255, 255, 255)
            region = px.copy()
            region[inner] = disc
            img.paste(Image.fromarray(region), box[:2])
            ib = (box[0] + int(w * 0.15), box[1] + int(h * 0.18), box[2] - int(w * 0.15), box[3] - int(h * 0.18))
            # one size per badge size: fitted to "HP" (the widest label, a
            # little squeezed), so every label matches and fills the disc
            size = fit('HP', ib[2] - ib[0], ib[3] - ib[1], True, 40)[0].size
            draw_text(img, ib, en, glyph, None, 0, True, size)
            continue
        if kind.startswith('tile'):
            # tileN: a glyph on a coloured tile (the compass), turned N degrees
            # counter-clockwise. The glyph's pixels are painted over with the
            # tile colour (a blurred copy of the rest, so the bevel stays) and
            # the letter drawn in the glyph colour, turned the same way.
            angle = int(kind[4:] or 0)
            h, w = a.shape
            yy, xx = np.mgrid[0:h, 0:w]
            edge = np.minimum(np.minimum(xx, w - 1 - xx), np.minimum(yy, h - 1 - yy))
            band = (edge >= 2) & (edge <= 4) & (a > 200)  # the tile face, not the glyph
            tile = np.array(sample(px, band))
            inside = edge >= 3
            rgb = px[:, :, :3].astype(int)
            # The glyph: a core colour (red, black) in a gold outline.
            gold_mask = inside & (rgb[..., 0] > 170) & (rgb[..., 1] > 130) & (rgb[..., 2] < 110)
            gold = np.array(sample(px, gold_mask)) if gold_mask.sum() > 5 else np.array((230, 190, 60, 255))
            d_tile = np.abs(rgb - tile[:3]).sum(2)
            d_gold = np.abs(rgb - gold[:3]).sum(2)
            score = np.minimum(d_tile, d_gold)
            far = inside & (a > 200)
            glyph = sample(px, far & (score >= np.percentile(score[far], 90)))
            # Repaint the whole inside from the border inwards (the glyph's
            # soft edges and glow went past any mask at this size).
            work = px[:, :, :3].astype(float)
            work[inside] = tile[:3]
            for _ in range(40):
                blur = np.array(Image.fromarray(work.astype(np.uint8)).filter(ImageFilter.BoxBlur(1))).astype(float)
                work[inside] = blur[inside]
            region = px.copy()
            region[inside, :3] = work[inside].astype(np.uint8)
            img.paste(Image.fromarray(region), box[:2])
            ib = (int(w * 0.1), int(h * 0.1), w - int(w * 0.1), h - int(h * 0.1))
            letter = Image.new('RGBA', (w, h), (0, 0, 0, 0))
            draw_text(letter, ib, en, glyph, None, 0, True, size,
                      outline=tuple(int(v) for v in gold))
            img.alpha_composite(letter.rotate(angle), box[:2])
            continue
        if kind == 'light':
            opaque = a > 200
            cut = np.percentile(lum[opaque], 60) if opaque.any() else 400
            fill = sample(px, opaque & (lum >= cut))
            outline = sample(px, opaque & (lum < np.percentile(lum[opaque], 20))) if opaque.any() else (0, 0, 0, 255)
            img.paste(Image.new('RGBA', (box[2] - box[0], box[3] - box[1]), (0, 0, 0, 0)), box[:2])
            draw_text(img, box, en, fill, None, 0, True, 60, outline=outline)
            continue
        dark = (a > 200) & (lum < 300)
        fill = sample(px, dark)
        halo = sample(px, (a > 40) & (a < 200))
        halo = (halo[0], halo[1], halo[2], 200)
        img.paste(Image.new('RGBA', (box[2] - box[0], box[3] - box[1]), (0, 0, 0, 0)), box[:2])
        if kind == 'vword':
            fill = sample(px, (a > 200) & (lum < 450))
            draw_text(img, box, en, fill, halo, 1, True, 40, rotate=True)
        elif kind == 'banner':
            draw_text(img, box, en, fill, (240, 230, 200, 230), 3, True, size if len(cols) > 7 else 80)
        else:
            draw_text(img, box, en, fill, halo, 1, False, size)
    img.save(out)


if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    redraw(*sys.argv[1:])
