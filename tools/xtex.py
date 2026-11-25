"""Xbox 360 texture dumps (ZIRIA_TEX_DUMP) <-> PNG.

    thirdparty/.venv/bin/python tools/xtex.py png DUMP.bin [OUT.png]
    thirdparty/.venv/bin/python tools/xtex.py pngs DIR          every .bin in DIR
    thirdparty/.venv/bin/python tools/xtex.py encode DUMP.bin EDITED.png OUT.bin

Dump names: ADDR_WxH_fFORMAT_tTILED_eENDIAN_pPITCH.bin (texture cache key).
Formats: 6 = 8_8_8_8 (BGRA), 18 = DXT1, 19 = DXT2/3, 20 = DXT4/5. Endian
1 = 8in16, 2 = 8in32. Tiling: Xenos 2D tiling (XGAddress2DTiledOffset) in
blocks, the row length aligned to the pitch (in 32-texel units).
encode re-encodes an edited PNG into the dump's format (DXT by a simple
range fit), for writing back into guest memory.
"""
import os
import re
import sys

import numpy as np
from PIL import Image

NAME = re.compile(r'([0-9a-f]{8})_(\d+)x(\d+)_f(\d+)_t(\d)_e(\d)_p(\d+)(?:_[0-9a-f]{16})?\.bin$')
BLOCK = {6: (1, 4), 18: (4, 8), 19: (4, 16), 20: (4, 16)}  # texels, bytes


def parse(path):
    m = NAME.search(os.path.basename(path))
    a, w, h, f, t, e, p = m.groups()
    return dict(addr=int(a, 16), w=int(w), h=int(h), fmt=int(f), tiled=int(t),
                endian=int(e), pitch=int(p))


def tiled_offset(x, y, width, bpb):
    """Block index of block (x, y) in a tiled surface width blocks wide."""
    aligned = (width + 31) & ~31
    log_bpp = (bpb >> 2) + ((bpb >> 1) >> (bpb >> 2))
    macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7)
    micro = ((x & 7) + ((y & 6) << 2)) << log_bpp
    off = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4)
    return (((off & ~511) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7)
            + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log_bpp


def swap(data, endian):
    a = np.frombuffer(data, np.uint8).copy()
    if endian == 1:
        a = a.reshape(-1, 2)[:, ::-1].reshape(-1)
    elif endian == 2:
        a = a.reshape(-1, 4)[:, ::-1].reshape(-1)
    return a.tobytes()


def layout(info):
    texels, bpb = BLOCK[info['fmt']]
    bw = (info['w'] + texels - 1) // texels
    bh = (info['h'] + texels - 1) // texels
    pitch_blocks = max(bw, info['pitch'] * 32 // texels)
    return texels, bpb, bw, bh, pitch_blocks


def linear_blocks(data, info):
    """Blocks in row order: [(bh, bw) x bpb bytes]."""
    texels, bpb, bw, bh, pb = layout(info)
    data = swap(data, info['endian'])
    out = bytearray(bw * bh * bpb)
    for y in range(bh):
        for x in range(bw):
            i = tiled_offset(x, y, pb, bpb) if info['tiled'] else y * pb + x
            src = data[i * bpb:(i + 1) * bpb]
            if len(src) == bpb:
                o = (y * bw + x) * bpb
                out[o:o + bpb] = src
    return bytes(out)


def rgb565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1)


def dxt_colors(blk, dxt1):
    c0 = blk[:, 0].astype(np.uint32) | (blk[:, 1].astype(np.uint32) << 8)
    c1 = blk[:, 2].astype(np.uint32) | (blk[:, 3].astype(np.uint32) << 8)
    p0, p1 = rgb565(c0).astype(np.int32), rgb565(c1).astype(np.int32)
    four = (c0 > c1) | (not dxt1)
    p2 = np.where(four[:, None], (2 * p0 + p1) // 3, (p0 + p1) // 2)
    p3 = np.where(four[:, None], (p0 + 2 * p1) // 3, 0)
    pal = np.stack([p0, p1, p2, p3], 1)  # n x 4 x 3
    a = np.full((len(blk), 4), 255)
    if dxt1:
        a[:, 3] = np.where(four, 255, 0)
    bits = blk[:, 4:8].astype(np.uint32)
    idx = bits[:, 0] | (bits[:, 1] << 8) | (bits[:, 2] << 16) | (bits[:, 3] << 24)
    sel = np.stack([(idx >> (2 * k)) & 3 for k in range(16)], 1)  # n x 16
    rgb = np.take_along_axis(pal, sel[:, :, None].repeat(3, 2), 1)
    alpha = np.take_along_axis(a, sel, 1)
    return rgb, alpha


def to_rgba(data, info):
    texels, bpb, bw, bh, _ = layout(info)
    lin = np.frombuffer(linear_blocks(data, info), np.uint8).reshape(-1, bpb)
    f = info['fmt']
    if f == 6:  # stored B G R A after the swap (the compass: alpha 0 outside the dial)
        px = lin.reshape(bh, bw, 4)[:, :, [2, 1, 0, 3]]
        return Image.fromarray(px[:info['h'], :info['w']].copy(), 'RGBA')
    if f == 18:
        rgb, alpha = dxt_colors(lin, True)
    else:
        rgb, _ = dxt_colors(lin[:, 8:], False)
        if f == 20:
            a0, a1 = lin[:, 0].astype(np.int32), lin[:, 1].astype(np.int32)
            pal = [a0, a1]
            for k in range(1, 7):
                pal.append(np.where(a0 > a1, ((7 - k) * a0 + k * a1) // 7,
                                    np.where(k < 5, ((5 - k) * a0 + k * a1) // 5, 0 if k == 5 else 255)))
            pal = np.stack(pal[:2] + pal[2:8], 1)
            bits = np.zeros(len(lin), np.uint64)
            for k in range(6):
                bits |= lin[:, 2 + k].astype(np.uint64) << np.uint64(8 * k)
            sel = np.stack([(bits >> np.uint64(3 * k)) & np.uint64(7) for k in range(16)], 1).astype(np.int64)
            alpha = np.take_along_axis(pal, sel, 1)
        else:  # DXT3: explicit 4-bit alpha
            nib = np.stack([(lin[:, k // 2] >> (4 * (k & 1))) & 15 for k in range(16)], 1)
            alpha = nib.astype(np.int32) * 17
    px = np.concatenate([rgb, alpha[:, :, None]], 2).astype(np.uint8)  # n x 16 x 4
    px = px.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)
    return Image.fromarray(px[:info['h'], :info['w']].copy(), 'RGBA')


def to565(c):
    c = c.astype(np.int32)
    return ((c[..., 0] * 31 + 127) // 255 << 11) | ((c[..., 1] * 63 + 127) // 255 << 5) | ((c[..., 2] * 31 + 127) // 255)


def encode_color(px):
    """px: n x 16 x 3 -> n x 8 bytes, 4-colour DXT block (c0 > c1)."""
    lum = px.astype(np.int32) @ np.array([3, 6, 1])
    hi = np.take_along_axis(px, lum.argmax(1)[:, None, None].repeat(3, 2), 1)[:, 0]
    lo = np.take_along_axis(px, lum.argmin(1)[:, None, None].repeat(3, 2), 1)[:, 0]
    c0, c1 = to565(hi), to565(lo)
    swap_ = c0 < c1
    c0, c1 = np.where(swap_, c1, c0), np.where(swap_, c0, c1)
    same = c0 == c1
    c0 = np.where(same & (c0 < 0xffff), c0 + 1, c0)
    c1 = np.where(same & (c0 == 0xffff), c1 - 1, c1)
    p0, p1 = rgb565(c0).astype(np.int32), rgb565(c1).astype(np.int32)
    pal = np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], 1)
    d = ((px[:, :, None, :].astype(np.int32) - pal[:, None, :, :]) ** 2).sum(3)
    sel = d.argmin(2).astype(np.uint32)
    idx = np.zeros(len(px), np.uint32)
    for k in range(16):
        idx |= sel[:, k] << (2 * k)
    out = np.zeros((len(px), 8), np.uint8)
    out[:, 0], out[:, 1] = c0 & 255, c0 >> 8
    out[:, 2], out[:, 3] = c1 & 255, c1 >> 8
    for k in range(4):
        out[:, 4 + k] = (idx >> (8 * k)) & 255
    return out


def encode_alpha(al):
    """al: n x 16 -> n x 8 bytes, 8-level DXT5 alpha (a0 > a1)."""
    a0 = al.max(1).astype(np.int32)
    a1 = al.min(1).astype(np.int32)
    a1 = np.where(a0 == a1, np.maximum(a0 - 1, 0), a1)
    a0 = np.where(a0 == a1, a1 + 1, a0)
    pal = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) // 7 for k in range(1, 7)], 1)
    sel = np.abs(al[:, :, None].astype(np.int32) - pal[:, None, :]).argmin(2).astype(np.uint64)
    bits = np.zeros(len(al), np.uint64)
    for k in range(16):
        bits |= sel[:, k] << np.uint64(3 * k)
    out = np.zeros((len(al), 8), np.uint8)
    out[:, 0], out[:, 1] = a0, a1
    for k in range(6):
        out[:, 2 + k] = ((bits >> np.uint64(8 * k)) & np.uint64(255)).astype(np.uint8)
    return out


def encode(dump, edited, out):
    """Re-encode the blocks of EDITED (PNG) that differ from DUMP's image and
    write a dump-format file (same tiling, endianness, size) to OUT."""
    info = parse(dump)
    if info['fmt'] not in (6, 18, 20):
        sys.exit('encode: only 8888 (format 6), DXT1 (18) and DXT5 (20) so far')
    data = open(dump, 'rb').read()
    texels, bpb, bw, bh, pb = layout(info)
    if info['fmt'] == 6:
        return encode_8888(data, info, np.array(Image.open(edited).convert('RGBA')), out)
    old = np.array(to_rgba(data, info))
    new = np.array(Image.open(edited).convert('RGBA'))
    H, W = bh * 4, bw * 4
    def blocks(img):
        pad = np.zeros((H, W, 4), np.uint8)
        pad[:img.shape[0], :img.shape[1]] = img
        return pad.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * bw, 16, 4)
    ob, nb = blocks(old), blocks(new)
    changed = np.nonzero((ob != nb).any((1, 2)))[0]
    if info['fmt'] == 18:  # opaque DXT1: encode_color always gives c0 > c1 (4 colours)
        enc = encode_color(nb[changed, :, :3])
    else:
        enc = np.concatenate([encode_alpha(nb[changed, :, 3]), encode_color(nb[changed, :, :3])], 1)
    swapped = bytearray(swap(data, info['endian']))
    for i, blk in zip(changed, enc):
        y, x = divmod(int(i), bw)
        o = (tiled_offset(x, y, pb, bpb) if info['tiled'] else y * pb + x) * bpb
        swapped[o:o + bpb] = blk.tobytes()
    open(out, 'wb').write(swap(bytes(swapped), info['endian']))
    return len(changed)


def encode_8888(data, info, new, out):
    """Write every texel of new (RGBA) back as B G R A (format 6)."""
    texels, bpb, bw, bh, pb = layout(info)
    swapped = bytearray(swap(data, info['endian']))
    h, w = min(bh, new.shape[0]), min(bw, new.shape[1])
    for y in range(h):
        for x in range(w):
            o = (tiled_offset(x, y, pb, bpb) if info['tiled'] else y * pb + x) * bpb
            r, g, b, a = new[y, x]
            swapped[o:o + 4] = bytes((b, g, r, a))
    open(out, 'wb').write(swap(bytes(swapped), info['endian']))
    return w * h


def png(path, out=None):
    info = parse(path)
    if info['fmt'] not in BLOCK:
        return None
    img = to_rgba(open(path, 'rb').read(), info)
    out = out or path[:-4] + '.png'
    img.save(out)
    return out


if __name__ == '__main__':
    cmd = sys.argv[1:2]
    if cmd == ['png']:
        print(png(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None))
    elif cmd == ['pngs']:
        for fn in sorted(os.listdir(sys.argv[2])):
            if fn.endswith('.bin'):
                print(png(os.path.join(sys.argv[2], fn)) or 'skipped ' + fn)
    elif cmd == ['encode']:
        print(encode(*sys.argv[2:5]), 'blocks re-encoded')
    else:
        print(__doc__)
