"""Build game:\\ziria_tex.bin from redrawn textures.

    thirdparty/.venv/bin/python tools/texpack.py OUT.bin ORIG.bin=NEW.bin ...

ORIG.bin is a texture dump (ZIRIA_TEX_DUMP, the game's own data), NEW.bin the
same texture redrawn in guest format (tools/xtex.py encode). The glue swaps
NEW in when the game loads a texture whose visible blocks match ORIG's: the
padding around the image (tiling pitch and height alignment) holds leftover
memory that differs from run to run, so only visible blocks are compared.

Format "ZTX2": u32 count, count x (u64 XXH64 of the visible blocks in memory
order, u32 size, u32 data offset, u32 mask offset, u32 bytes per block), then
masks (1 bit per block, LSB first) and data.
"""
import os
import struct
import sys

import xxhash

sys.path.insert(0, os.path.dirname(__file__))
from xtex import layout, parse, tiled_offset  # noqa: E402


def visible_mask(info, size):
    texels, bpb, bw, bh, pb = layout(info)
    mask = bytearray((size // bpb + 7) // 8)
    for y in range(bh):
        for x in range(bw):
            i = tiled_offset(x, y, pb, bpb) if info['tiled'] else y * pb + x
            if i * bpb < size:
                mask[i >> 3] |= 1 << (i & 7)
    return bytes(mask), bpb


def masked_hash(data, mask, bpb):
    h = xxhash.xxh64()
    for i in range(len(data) // bpb):
        if mask[i >> 3] >> (i & 7) & 1:
            h.update(data[i * bpb:(i + 1) * bpb])
    return h.intdigest()


def build(out, pairs):
    head, masks, blobs = [], [], []
    for orig, new in pairs:
        o, n = open(orig, 'rb').read(), open(new, 'rb').read()
        if len(o) != len(n):
            sys.exit('%s: size %d, %s: %d' % (orig, len(o), new, len(n)))
        mask, bpb = visible_mask(parse(orig), len(o))
        head.append((masked_hash(o, mask, bpb), len(n), bpb))
        masks.append(mask)
        blobs.append(n)
    offset = 8 + 24 * len(pairs)
    # Identical masks (every map has the same layout) are stored once, so the
    # glue hashes a texture once per mask.
    unique, mask_offs = {}, []
    for m in masks:
        if m not in unique:
            unique[m] = offset
            offset += len(m)
        mask_offs.append(unique[m])
    data_offs = []
    for b in blobs:
        data_offs.append(offset)
        offset += len(b)
    with open(out, 'wb') as f:
        f.write(b'ZTX2' + struct.pack('<I', len(pairs)))
        for (h, size, bpb), mo, do in zip(head, mask_offs, data_offs):
            f.write(struct.pack('<QIIII', h, size, do, mo, bpb))
        f.write(b''.join(unique) + b''.join(blobs))
    print('%d textures, %d bytes in %s' % (len(pairs), offset, out))


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    build(sys.argv[1], [a.split('=', 1) for a in sys.argv[2:]])
