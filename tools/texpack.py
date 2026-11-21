"""Build game:\\ziria_tex.bin from redrawn textures.

    thirdparty/.venv/bin/python tools/texpack.py OUT.bin ORIG.bin=NEW.bin ...

ORIG.bin is a texture dump (ZIRIA_TEX_DUMP, the game's own data), NEW.bin the
same texture redrawn in guest format (tools/xtex.py encode). The pack maps
XXH64 of ORIG to NEW; the glue swaps it in when the game loads ORIG.
Format: "ZTX1", u32 count, count x (u64 hash, u32 size, u32 offset), data.
"""
import struct
import sys

import xxhash


def build(out, pairs):
    entries, blobs = [], []
    offset = 8 + 16 * len(pairs)
    for orig, new in pairs:
        o, n = open(orig, 'rb').read(), open(new, 'rb').read()
        if len(o) != len(n):
            sys.exit('%s: size %d, %s: %d' % (orig, len(o), new, len(n)))
        entries.append(struct.pack('<QII', xxhash.xxh64(o).intdigest(), len(n), offset))
        blobs.append(n)
        offset += len(n)
    with open(out, 'wb') as f:
        f.write(b'ZTX1' + struct.pack('<I', len(pairs)) + b''.join(entries) + b''.join(blobs))
    print('%d textures, %d bytes in %s' % (len(pairs), offset, out))


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    build(sys.argv[1], [a.split('=', 1) for a in sys.argv[2:]])
