"""Japanese text in the executable (menus, items, skills, places, system lines).

  python3 -X utf8 tools/exe_text.py extract GAME/default.exe build/exe_ja.tsv

Scans .rdata and .data (default.exe = the decrypted image) at every 4-aligned
spot for a message: the script format, ended by a 00 where a token starts
(strings here often have no second 00). The key is FNV-1a 64 of the message
bytes plus 00 00, the same key the runtime computes, so script and exe text
share one table. Rows: key, guest address, text.

Hiragana-only strings are readings (sort keys, furigana) and are skipped.
"""
import os, re, struct, sys

sys.path.insert(0, os.path.dirname(__file__))
from script_text import _arg_bytes, _is_lead, _japanese, fnv64, render

# default.exe is the flat memory image (guest address = 0x82000000 + file
# offset); (file offset, size, guest address) of .rdata and .data.
SECTIONS = ((0x400, 0x12e9d4, 0x82000400), (0x6c0000, 0x844178, 0x826c0000))


def measure(b, i):
    """End of the message starting at b[i] (its 00 terminator), or None."""
    start = i
    while i < len(b) and i - start < 4096:
        c = b[i]
        if c == 0:
            return i if i > start else None
        if _is_lead(c):
            i += 2
        elif 0x20 <= c < 0x7f or 0xa1 <= c <= 0xdf:
            i += 1
        else:
            a = _arg_bytes(c, b[i + 1])
            if a is None:
                return None
            i += 2 + a
    return None


def references(d):
    """Guest addresses built in code (lis + addi/ori) or stored in data."""
    refs = set()
    lis = {}
    for o in range(0x150000, 0x6aca00, 4):  # .text
        ins = struct.unpack_from('>I', d, o)[0]
        op, rd, ra, imm = ins >> 26, (ins >> 21) & 31, (ins >> 16) & 31, ins & 0xffff
        if op == 15 and ra == 0:
            lis[rd] = imm << 16
        elif op in (14, 24) and ra in lis:
            refs.add((lis[ra] + (imm - 0x10000 if op == 14 and imm & 0x8000 else imm)) & 0xffffffff)
        elif op == 18 or (op == 19 and ((ins >> 1) & 0x3ff) in (16, 528)):
            lis.clear()  # branch: the tracked registers no longer hold
    for off, size, _ in SECTIONS:
        for o in range(off, off + size - 3, 4):
            refs.add(struct.unpack_from('>I', d, o)[0])
    return refs


# Data that measures as text: a letter, digit or kana before each rare kanji
# (Ｏ險, ろ流ろ鱗), or no kana or kanji at all.
JUNK = re.compile(r'(?:[Ａ-Ｚ０-９ぁ-ん][一-鿿] ?)+|[^ぁ-ヿ一-鿿]*')


def strings(exe):
    """[(guest address, message bytes with 00 00)].

    Unreferenced strings are kept (some are reached by offset, e.g. the
    continuation of a format string) unless they look like JUNK or are a
    lone kanji or two."""
    d = open(exe, 'rb').read()
    refs = references(d)
    out = []
    for off, size, addr in SECTIONS:
        end = 0
        for p in range(off, off + size, 4):
            if p < end:
                continue
            e = measure(d, p)
            if e is None:
                continue
            b = d[p:e] + b'\0\0'
            if not _japanese(b, True):
                continue
            t = render(b)
            if re.fullmatch(r'[ぁ-ゟ]+', t):
                continue
            a = p - off + addr
            plain = re.sub(r'\{[^}]*\}', '', t).strip()
            if a not in refs and (JUNK.fullmatch(plain) or
                                  (len(plain) <= 2 and not re.search('[ぁ-ヿ]', plain))):
                continue
            out.append((a, b))
            end = e + 1
    return out


def descriptions(exe):
    """Addresses of item/skill descriptions: tables in .data hold (name,
    reading, description) pointer triples, the reading hiragana with a sort
    prefix ("M492ふつうのけん")."""
    d = open(exe, 'rb').read()
    def text(a):
        o = a - 0x82000000
        if not 0x400 <= o < 0x12ee00:
            return None
        e = d.find(b'\0', o)
        try:
            return d[o:e].decode('cp932')
        except UnicodeDecodeError:
            return None
    out = set()
    lo, size = 0x6c0000, 0x844178
    for o in range(lo, lo + size - 12, 4):
        a, r, desc = struct.unpack_from('>III', d, o)
        t = text(r)
        if t and re.fullmatch(r'[-0-9A-Za-z]*[ぁ-ゟー・]+', t) and text(a) and text(desc):
            out.add(desc)
    return out


def extract(exe, out_tsv):
    seen = set()
    with open(out_tsv, 'w', encoding='utf-8') as f:
        for a, b in strings(exe):
            k = fnv64(b)
            if k not in seen:
                seen.add(k)
                f.write('%016x\t%08x\t%s\n' % (k, a, render(b)))
    return len(seen)


if __name__ == '__main__':
    if sys.argv[1:2] == ['extract']:
        print(extract(sys.argv[2], sys.argv[3]), 'distinct strings')
    else:
        print(__doc__)
