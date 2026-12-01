"""Town arrival signs (data0.afs kNNN.igb, NNN = map number, as maptex).

Each file is an IGB holding one 160 px wide DXT1 image (320 px for three
kanji, +80 a kanji), the last 80 * h bytes, linear, stored like the maps
(little-endian BGR565 endpoints); loaded the same way (format 18, tiled,
8in16, pitch 5).

    thirdparty/.venv/bin/python tools/kplate.py extract GAME_DIR OUT_DIR
        writes OUT_DIR/kNNN_<dump name>.bin (the guest texture) and kNNN.png
    thirdparty/.venv/bin/python tools/kplate.py build PLATES_DIR TABLE OUT_DIR
        redraws every sign TABLE names (key<TAB>redraw.py row), encodes it and
        prints ORIG.bin=NEW.bin pairs for tools/texpack.py
"""
import os
import struct
import sys
import tempfile

from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
from maptex import convert_block  # noqa: E402
from redraw import redraw  # noqa: E402
from xtex import encode, swap, tiled_offset, to_rgba  # noqa: E402

W = 160
HEADERS = (3755, 3757)  # the IGB before the image ("k120-1.dds" is 2 bytes longer)


def height(size):
    for head in HEADERS:
        if (size - head) % (W // 2) == 0 and (size - head) // (W // 2) % 80 == 0:
            return (size - head) // (W // 2)
    raise ValueError('unknown sign size %d' % size)


def name(h):
    return '1e000000_%dx%d_f18_t1_e1_p5.bin' % (W, h)


def guest(igb):
    h = height(len(igb))
    bw, bh = W // 4, h // 4
    img = igb[-W * h // 2:]
    aw, ah = (bw + 31) & ~31, (bh + 31) & ~31
    out = bytearray(aw * ah * 8)
    for y in range(bh):
        for x in range(bw):
            i = y * bw + x
            o = tiled_offset(x, y, bw, 8) * 8
            out[o:o + 8] = convert_block(img[i * 8:i * 8 + 8])
    return swap(bytes(out), 1), h


def files(game):
    data = os.path.join(game, 'Data')
    sfh = open(os.path.join(data, 'data0.sfh'), 'rb').read()
    n = struct.unpack_from('>I', sfh, 8)[0]
    first = sfh.index(b'btlai.bin')
    out = {}
    with open(os.path.join(data, 'data0.afs'), 'rb') as f:
        head = f.read(8 + n * 8)
        for i in range(n):
            fn = sfh[first + i * 68:first + i * 68 + 48].split(b'\0')[0].decode('cp932')
            if fn[:1] == 'k' and fn[1:2].isdigit() and fn.endswith('.igb'):
                off, size = struct.unpack_from('<II', head, 8 + i * 8)
                f.seek(off)
                out[fn[:-4]] = f.read(size)
    return out


def extract(game, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    signs = files(game)
    for key, igb in sorted(signs.items()):
        g, h = guest(igb)
        open(os.path.join(out_dir, key + '_' + name(h)), 'wb').write(g)
        info = dict(addr=0, w=W, h=h, fmt=18, tiled=1, endian=1, pitch=5)
        to_rgba(g, info).transpose(1).save(os.path.join(out_dir, key + '.png'))
    return len(signs)


def build(plates, table, out_dir):
    rows = {}
    for line in open(table, encoding='utf-8'):
        if line.strip() and not line.startswith('#'):
            key, row = line.split('\t', 1)
            rows.setdefault(key, []).append(row)
    os.makedirs(out_dir, exist_ok=True)
    pairs = []
    for key, lines in sorted(rows.items()):
        h = Image.open(os.path.join(plates, key + '.png')).size[1]
        orig = os.path.join(plates, key + '_' + name(h))
        png = os.path.join(out_dir, key + '.png')
        with tempfile.NamedTemporaryFile('w', suffix='.tsv', encoding='utf-8', delete=False) as t:
            t.writelines(lines)
        redraw(os.path.join(plates, key + '.png'), t.name, png)
        os.unlink(t.name)
        flipped = os.path.join(out_dir, key + '_guest.png')
        Image.open(png).transpose(1).save(flipped)  # back upside down, as stored
        new = os.path.join(out_dir, key + '_' + name(h))
        encode(orig, flipped, new)
        pairs.append((orig, new))
    return pairs


if __name__ == '__main__':
    if sys.argv[1:2] == ['extract']:
        print(extract(sys.argv[2], sys.argv[3]), 'signs')
    elif sys.argv[1:2] == ['build']:
        for orig, new in build(*sys.argv[2:5]):
            print('%s=%s' % (orig, new))
    else:
        sys.exit(__doc__)
