"""Town and area maps (data0.afs maptex_NNN.igb, shown with X in the field).

Each file is an IGB holding one 1280x720 DXT1 image ("NNN.dds", NNN = the
map number in Data_2/map.hed), the last 460800 bytes, linear, blocks with
little-endian BGR565 endpoints. The game loads it as an RGB565 texture: it
swaps red and blue in both endpoints and, when that reverses their order
(DXT1's mode bit), swaps them back and remaps the indices. The result, tiled
and 8in16-swapped, is the texture the cache sees (format 18, pitch 40).

    thirdparty/.venv/bin/python tools/maptex.py extract GAME_DIR OUT_DIR
        writes OUT_DIR/NNN_<dump name>.bin (the guest texture, as
        ZIRIA_TEX_DUMP would) and OUT_DIR/NNN.png (upright)
    thirdparty/.venv/bin/python tools/maptex.py build MAPS_DIR TABLE OUT_DIR
        redraws every map TABLE (text/gfx/maps.tsv) names, encodes it and
        prints ORIG.bin=NEW.bin pairs for tools/texpack.py
"""
import os
import struct
import sys
import tempfile

from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
from xtex import encode, swap, tiled_offset, to_rgba  # noqa: E402
from redraw import redraw  # noqa: E402

W, H = 1280, 720
IMAGE = W * H // 2
BW, BH = W // 4, H // 4
PITCH_BLOCKS = 320          # pitch 40 x 32 texels / 4
GUEST_BH = 192              # height aligned to 768 texels
NAME = '1e003000_1280x720_f18_t1_e1_p40.bin'  # dump-style name xtex parses


def rb(c):
    return ((c & 0x1f) << 11) | (c & 0x7e0) | (c >> 11)


def remap(idx, table):
    v = int.from_bytes(idx, 'little')
    out = 0
    for k in range(16):
        out |= table[(v >> 2 * k) & 3] << 2 * k
    return out.to_bytes(4, 'little')


def convert_block(b):
    """File block -> the block the game loads."""
    c0, c1 = struct.unpack('<HH', b[:4])
    n0, n1 = rb(c0), rb(c1)
    idx = b[4:]
    if (c0 > c1) != (n0 > n1) and n0 != n1:
        n0, n1 = n1, n0
        idx = remap(idx, (1, 0, 3, 2) if c0 > c1 else (1, 0, 2, 3))
    return struct.pack('<HH', n0, n1) + idx


def guest(igb):
    """The guest texture (tiled, 8in16) for a maptex file's bytes."""
    img = igb[-IMAGE:]
    out = bytearray(PITCH_BLOCKS * GUEST_BH * 8)
    for y in range(BH):
        for x in range(BW):
            i = y * BW + x
            o = tiled_offset(x, y, PITCH_BLOCKS, 8) * 8
            out[o:o + 8] = convert_block(img[i * 8:i * 8 + 8])
    return swap(bytes(out), 1)


def files(game):
    """{name: bytes} of every maptex_*.igb in data0.afs."""
    data = os.path.join(game, 'Data')
    sfh = open(os.path.join(data, 'data0.sfh'), 'rb').read()
    n = struct.unpack_from('>I', sfh, 8)[0]
    first = sfh.index(b'btlai.bin')
    out = {}
    with open(os.path.join(data, 'data0.afs'), 'rb') as f:
        head = f.read(8 + n * 8)
        for i in range(n):
            name = sfh[first + i * 68:first + i * 68 + 48].split(b'\0')[0].decode('cp932')
            if name.startswith('maptex_'):
                off, size = struct.unpack_from('<II', head, 8 + i * 8)
                f.seek(off)
                out[name] = f.read(size)
    return out


def extract(game, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    info = dict(addr=0, w=W, h=H, fmt=18, tiled=1, endian=1, pitch=40)
    for name, igb in sorted(files(game).items()):
        key = name[len('maptex_'):-len('.igb')]
        g = guest(igb)
        open(os.path.join(out_dir, key + '_' + NAME), 'wb').write(g)
        to_rgba(g, info).transpose(1).save(os.path.join(out_dir, key + '.png'))  # stored upside down
    return len(files(game))


def build(maps, table, out_dir):
    """[(orig, new)] for every map with rows in TABLE (map<TAB>redraw.py row)."""
    rows = {}
    for line in open(table, encoding='utf-8'):
        if line.strip() and not line.startswith('#'):
            key, row = line.split('\t', 1)
            rows.setdefault(key, []).append(row)
    os.makedirs(out_dir, exist_ok=True)
    pairs = []
    for key, lines in sorted(rows.items()):
        orig = os.path.join(maps, key + '_' + NAME)
        png = os.path.join(out_dir, key + '.png')
        with tempfile.NamedTemporaryFile('w', suffix='.tsv', encoding='utf-8', delete=False) as t:
            t.writelines(lines)
        redraw(os.path.join(maps, key + '.png'), t.name, png)
        os.unlink(t.name)
        flipped = os.path.join(out_dir, key + '_guest.png')
        Image.open(png).transpose(1).save(flipped)  # back upside down, as stored
        new = os.path.join(out_dir, key + '_' + NAME)
        encode(orig, flipped, new)
        pairs.append((orig, new))
    return pairs


if __name__ == '__main__':
    if sys.argv[1:2] == ['extract']:
        print(extract(sys.argv[2], sys.argv[3]), 'maps')
    elif sys.argv[1:2] == ['build']:
        for orig, new in build(*sys.argv[2:5]):
            print('%s=%s' % (orig, new))
    else:
        sys.exit(__doc__)
