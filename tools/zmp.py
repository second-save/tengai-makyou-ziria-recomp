"""Map archives: Data_2/NNN.zmp, indexed by Data_2/map.hed (little-endian).

map.hed: u32 0x10, u32 group count (130), then groups of 0x34 bytes
(u32 0, u32 ?, u32 zmp number, u32 entry count, name[36]), then entries of
0x128 bytes. Groups own consecutive entries in order. An entry ends with four
offsets (+0x100) and four sizes (+0x110), with the map name at +0x0c, into its .zmp: a.cns, b.cns, .cla,
.asm, each aligned to 0x800; an absent file has offset and size 0. Four
trailing entries belong to no group.

usage: zmp.py list GAME_DIR
       zmp.py extract GAME_DIR OUT_DIR   (writes NNN_OFFSET.asm, one per distinct .asm)
"""
import os
import struct
import sys

ALIGN = 0x800
GROUP = 0x34
ENTRY = 0x128


def entries(game):
    """[(zmp_name, offsets[4], sizes[4], map name)] for every entry with an .asm."""
    hed = os.path.join(game, 'Data_2', 'map.hed')
    d = open(hed, 'rb').read()
    ngroups = struct.unpack_from('<I', d, 4)[0]
    pos = 8 + ngroups * GROUP
    out = []
    for g in range(ngroups):
        _, _, num, count = struct.unpack_from('<4I', d, 8 + g * GROUP)
        zmp = '%03d.zmp' % num
        path = os.path.join(game, 'Data_2', zmp)
        for _ in range(count):
            o = struct.unpack_from('<4I', d, pos + 0x100)
            s = struct.unpack_from('<4I', d, pos + 0x110)
            name = d[pos + 0x0c:pos + 0x34].split(b'\0')[0].decode('cp932', 'replace')
            pos += ENTRY
            if not s[3]:
                continue
            with open(path, 'rb') as f:
                for i, magic in ((0, b'@CNS'), (2, b'@CNScls')):
                    if s[i]:
                        f.seek(o[i])
                        assert f.read(len(magic)) == magic, (zmp, i, hex(o[i]))
                f.seek(o[3])
                code, table = struct.unpack('<2I', f.read(8))  # script header
                assert table <= code < s[3], (zmp, hex(o[3]))
            out.append((zmp, o, s, name))
    return out


def scripts(game):
    """{(zmp_name, asm_offset): size}, one per distinct .asm."""
    res = {}
    for z, o, s, _ in entries(game):
        assert res.get((z, o[3]), s[3]) == s[3]
        res[(z, o[3])] = s[3]
    return res


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    cmd, game = sys.argv[1], sys.argv[2]
    if cmd == 'list':
        for z, o, s, name in entries(game):
            print('%s asm@%08x %6d %s' % (z, o[3], s[3], name))
    elif cmd == 'extract':
        out = sys.argv[3]
        os.makedirs(out, exist_ok=True)
        sc = scripts(game)
        for (z, off), n in sorted(sc.items()):
            with open(os.path.join(game, 'Data_2', z), 'rb') as f:
                f.seek(off)
                data = f.read(n)
            open(os.path.join(out, '%s_%08x.asm' % (z[:3], off)), 'wb').write(data)
        print(len(sc), 'scripts')
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
