"""English map scripts for the unmodified game (Xbox 360 / stock Xenia), no runtime.

The interpreter (sub_821AC608) sets pc += the op's length field before it runs
an op. Op 0x108 (length 8) has its message inline and skips it itself
(sub_821A8CF0: to the first non-zero halfword after the 00 00 terminator); op
0x109 reads the message at the file offset in its argument. So each 0x108 and
its text becomes, in the same bytes, a 0x109 whose length covers the old text
and whose argument points at the English, appended to the end of the script.
Nothing else in the file moves. 0x109s that point at a translated message are
pointed at its English too. Header-table text (speaker names, shop lines) is
left as it is.

English is drawn monospaced on stock code (one full-width glyph a cell), so it
is rewrapped to the dialogue box: 22 cells, 3 lines a page.

The new script goes at the end of its .zmp (aligned 0x800) and map.hed points
every entry that used the old one at it; the old bytes stay, unused.

usage: x360_script.py build GAME_DIR EN.tsv OUT_DIR   writes OUT_DIR/Data_2/{map.hed,NNN.zmp}
       x360_script.py wrap "English{n}text"           the monospace pages
"""
import hashlib
import os
import re
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import script_text as st  # noqa: E402
from zmp import ALIGN, ENTRY, GROUP  # noqa: E402

MAP_HED_SHA1 = 'f189dbcaf276617681ef88905c38865d8c062893'  # the retail disc's Data_2/map.hed
COLS, ROWS = 22, 3
VAR_COLS = 6  # a {02xx} name or number: width unknown until the game fills it in


def cols(word):
    n = 0
    for part in re.split(r'(\{[^}]*\})', word):
        if part.startswith('{'):
            n += VAR_COLS if part[1:3] == '02' else 0
        else:
            n += len(part)
    return n


def wrap(text):
    """Rewrap each page to COLS cells and ROWS lines; an overfull page is
    split with a wait and a page break."""
    out = []
    for page in text.split('{p}'):
        words = page.replace('{n}', ' ').split(' ')
        lines = [[]]
        for w in words:
            if not w:
                continue
            cur = lines[-1]
            if cur and cols(' '.join(cur + [w])) > COLS:
                lines.append([w])
            else:
                cur.append(w)
        lines = [' '.join(l) for l in lines]
        chunks = ['{n}'.join(lines[i:i + ROWS]) for i in range(0, len(lines), ROWS)]
        # A split mid-page waits for a button, as the game's own pages do.
        out.append('{p}'.join(c if c.endswith('{w}') or i == len(chunks) - 1 else c + '{w}'
                                 for i, c in enumerate(chunks)))
    return '{p}'.join(out)


def load_en(path):
    en = {}
    for line in open(path, encoding='utf-8'):
        line = line.rstrip('\n')
        if line and not line.startswith('#'):
            f = line.split('\t')
            en[int(f[0], 16)] = f[-1]
    return en


def patch(d, en):
    """English version of one script, and (rewritten 0x108, retargeted 0x109)."""
    d = bytearray(d)
    tail = bytearray()
    placed = {}  # original offset -> offset of its English

    def place(p, b):
        if p not in placed:
            new = st.encode(st.fullwidth(wrap(en[st.fnv64(b)])))
            assert st.measure(new) == len(new), en[st.fnv64(b)]
            placed[p] = len(d) + len(tail)
            tail.extend(new + b'\0' * (-len(new) % 4))
        return placed[p]

    msgs = [(p, b) for p, b in st.messages(bytes(d)) if st.fnv64(b) in en]
    n108 = n109 = 0
    for p, b in msgs:
        if p >= 8 and struct.unpack_from('<II', d, p - 8) == (0x108, 8):
            q = p + len(b)
            while q + 1 < len(d) and d[q] == 0 and d[q + 1] == 0:
                q += 2
            assert q - (p - 8) >= 12
            d[p - 8:q] = struct.pack('<III', 0x109, q - (p - 8), place(p, b)) + bytes(q - p - 4)
            n108 += 1
    known = {p: b for p, b in msgs}
    for q in range(0, len(d) - 12, 4):
        if struct.unpack_from('<II', d, q) == (0x109, 12):
            target = struct.unpack_from('<I', d, q + 8)[0]
            if target in known:
                struct.pack_into('<I', d, q + 8, place(target, known[target]))
                n109 += 1
    return bytes(d + tail), n108, n109


def build(game, en_tsv, out):
    en = load_en(en_tsv)
    os.makedirs(os.path.join(out, 'Data_2'), exist_ok=True)
    hed = bytearray(open(os.path.join(game, 'Data_2', 'map.hed'), 'rb').read())
    if hashlib.sha1(hed).hexdigest() != MAP_HED_SHA1:
        sys.exit('Data_2/map.hed is not the original (already patched, or another dump)')
    ngroups = struct.unpack_from('<I', hed, 4)[0]
    pos = 8 + ngroups * GROUP
    moved = {}  # (zmp, old asm offset) -> (new offset, new size)
    total = [0, 0, 0]
    for g in range(ngroups):
        num, count = struct.unpack_from('<2I', hed, 8 + g * GROUP + 8)
        zmp = '%03d.zmp' % num
        dst = os.path.join(out, 'Data_2', zmp)
        if not os.path.exists(dst):
            shutil.copyfile(os.path.join(game, 'Data_2', zmp), dst)
        for _ in range(count):
            off, size = (struct.unpack_from('<I', hed, pos + k)[0] for k in (0x10c, 0x11c))
            if size:
                key = (zmp, off)
                if key not in moved:
                    with open(dst, 'r+b') as f:
                        f.seek(off)
                        new, n108, n109 = patch(f.read(size), en)
                        f.seek(0, 2)
                        at = f.tell() + (-f.tell() % ALIGN)
                        f.write(bytes(at - f.tell()) + new + bytes(-len(new) % ALIGN))
                    moved[key] = (at, len(new))
                    total[0] += 1
                    total[1] += n108
                    total[2] += n109
                struct.pack_into('<I', hed, pos + 0x10c, moved[key][0])
                struct.pack_into('<I', hed, pos + 0x11c, moved[key][1])
            pos += ENTRY
    open(os.path.join(out, 'Data_2', 'map.hed'), 'wb').write(hed)
    return total


if __name__ == '__main__':
    if sys.argv[1:2] == ['build']:
        n, a, b = build(*sys.argv[2:5])
        print('%d scripts, %d inline messages and %d references to English' % (n, a, b))
    elif sys.argv[1:2] == ['wrap']:
        for page in wrap(sys.argv[2]).split('{p}'):
            print(page.replace('{n}', '\n'), end='\n--\n')
    else:
        sys.exit(__doc__)
