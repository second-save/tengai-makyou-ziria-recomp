"""Event-script text: tokenizer, extractor and translation table builder.

Text in the map scripts (.asm, see zmp.py) follows opcode 0x108 inline, or sits
at the address given by opcode 0x109. It is Shift-JIS plus 2-byte control codes
[class < 0x80][sub] with a fixed number of argument bytes, ending with 00 00.
The runtime (recomp/src/xenia_glue.cpp) measures a message with the same rules
and swaps in the translation whose key matches. Keep ARG_BYTES and the C++
copy in step: the key of a message is FNV-1a 64 of its bytes, terminator
included.

Text form: Shift-JIS and ASCII as is; {n} newline, {w} wait for button,
{p} end of page; any other control code as {hex}, e.g. {0501010045010701}.

usage: script_text.py extract ASM_DIR OUT.tsv      key, count, first place, text
       script_text.py build IN.tsv OUT.bin [--fullwidth]   IN.tsv rows: key<TAB>text
--fullwidth turns ASCII into full-width letters: the stock font draws no
single-byte glyphs, so plain English shows as blanks until the font work.
shortcut: drop --fullwidth once the game draws ASCII (font/VWF step).
"""
import os
import re
import struct
import sys

SPECIAL = {(0x01, 0x00): 'n', (0x01, 0x01): 'w', (0x01, 0x02): 'p'}
ARG_BYTES = {
    (0x01, 0x00): 0, (0x01, 0x01): 0, (0x01, 0x02): 0,
    (0x02, 0x35): 2, (0x02, 0x36): 2,  # item names
    (0x05, 0x01): 4, (0x05, 0x03): 4, (0x05, 0x04): 4, (0x05, 0x05): 4,
    (0x05, 0x10): 4,
    (0x06, 0x00): 2, (0x06, 0x30): 2,
    (0x07, 0x0b): 2, (0x07, 0x0c): 4, (0x07, 0x10): 2,
    (0x08, 0x48): 2, (0x08, 0x50): 2, (0x08, 0x60): 2, (0x08, 0x63): 6,
    (0x08, 0x64): 6, (0x08, 0x65): 8, (0x08, 0x66): 8, (0x08, 0x70): 2,
}
ZERO_ARG_CLASSES = (0x02, 0x03, 0x07, 0x08)  # variables, colour, timing, voice


def _is_lead(c):
    return 0x81 <= c <= 0x9f or 0xe0 <= c <= 0xfc


def _arg_bytes(c, s):
    if (c, s) in ARG_BYTES:
        return ARG_BYTES[(c, s)]
    if c in ZERO_ARG_CLASSES:
        return 0
    return None


def measure(b, limit=4096):
    """Length of the message at b[0:], terminator included; None if not text."""
    i = 0
    n = min(len(b), limit)
    while i + 1 < n:
        c, s = b[i], b[i + 1]
        if c == 0:
            return i + 2 if s == 0 else None
        if _is_lead(c):
            i += 2
        elif 0x20 <= c < 0x7f or 0xa1 <= c <= 0xdf:
            i += 1
        else:
            a = _arg_bytes(c, s)
            if a is None:
                return None
            i += 2 + a
    return None


def fnv64(b):
    h = 0xcbf29ce484222325
    for x in b:
        h = ((h ^ x) * 0x100000001b3) & 0xffffffffffffffff
    return h


def render(b):
    """Message bytes (terminator included) -> text form."""
    out = []
    i = 0
    while i < len(b) - 2:
        c = b[i]
        if _is_lead(c):
            out.append(b[i:i + 2].decode('cp932'))
            i += 2
        elif 0x20 <= c < 0x7f and c not in b'{}':
            out.append(chr(c))
            i += 1
        elif 0x20 <= c < 0x7f or 0xa1 <= c <= 0xdf:
            out.append('{%02x}' % c)
            i += 1
        else:
            s = b[i + 1]
            if (c, s) in SPECIAL:
                out.append('{%s}' % SPECIAL[(c, s)])
                i += 2
            else:
                n = 2 + _arg_bytes(c, s)
                out.append('{%s}' % b[i:i + n].hex())
                i += n
    assert b[i:] == b'\0\0', b[i:]
    return ''.join(out)


def encode(text):
    """Text form -> message bytes, terminator included."""
    names = {v: k for k, v in SPECIAL.items()}
    out = bytearray()
    i = 0
    while i < len(text):
        ch = text[i]
        if ch == '{':
            j = text.index('}', i)
            tag = text[i + 1:j]
            out += bytes(names[tag]) if tag in names else bytes.fromhex(tag)
            i = j + 1
        else:
            out += ch.encode('cp932')
            i += 1
    out += b'\0\0'
    return bytes(out)


def _japanese(b, in_header):
    """True if b renders back to itself and reads as Japanese text."""
    try:
        t = render(b)
        if encode(t) != b:
            return False
    except (UnicodeDecodeError, UnicodeEncodeError, AssertionError, TypeError, ValueError):
        return False
    # The game's own text has no single-byte characters but a rare space; data
    # that happens to measure as text nearly always has some.
    plain = re.sub(r'\{[^}]*\}', '', t)
    if any(ch != ' ' and ch < '\x7f' for ch in plain) or re.search(r'\{([a-d][0-9a-f]|7[bd])\}', t):
        return False
    if any('぀' <= ch <= 'ヿ' for ch in plain):
        return True
    # Kanji only: names in the header tables, or a message with codes in it.
    # Elsewhere a lone rare kanji or two is data that happens to measure.
    kanji = sum('一' <= ch <= '鿿' for ch in plain)
    return kanji >= 1 if in_header else ('{' in t and kanji >= 2)


def messages(d):
    """[(offset, bytes)] for every message in a script.

    Text sits after op 0x108, at op 0x109's address, and in header tables
    (speaker names, shop lines) reached in other ways, always 4-aligned. So
    every aligned spot that measures as a message with Japanese in it counts,
    except spots inside a message already taken."""
    found = []
    end = 0
    code = struct.unpack_from('<I', d, 0)[0]
    for p in range(0, len(d) - 2, 4):
        if p < end:
            continue
        n = measure(d[p:])
        if n and _japanese(d[p:p + n], p < code):
            found.append((p, d[p:p + n]))
            end = p + n
    return found


def extract(asm_dir, out_tsv):
    seen = {}
    for fn in sorted(os.listdir(asm_dir)):
        d = open(os.path.join(asm_dir, fn), 'rb').read()
        for off, b in messages(d):
            k = fnv64(b)
            if k in seen:
                seen[k][1] += 1
            else:
                seen[k] = [b, 1, '%s:%x' % (fn, off)]
    with open(out_tsv, 'w', encoding='utf-8') as f:
        for k, (b, count, where) in seen.items():
            f.write('%016x\t%d\t%s\t%s\n' % (k, count, where, render(b)))
    return len(seen)


def fullwidth(text):
    """ASCII outside {tags} -> full-width forms, which the stock font draws."""
    out = []
    tag = False
    for ch in text:
        tag = tag or ch == '{'
        if not tag and ch == ' ':
            out.append('　')
        elif not tag and '!' <= ch <= '~':
            out.append(chr(ord(ch) + 0xfee0))
        else:
            out.append(ch)
        tag = tag and ch != '}'
    return ''.join(out)


def build(in_tsv, out_bin, wide=False):
    """Table: 'ZEN1', u32 count, count x (u64 key, u32 offset, u32 length), blob."""
    rows = []
    for line in open(in_tsv, encoding='utf-8'):
        line = line.rstrip('\n')
        if not line or line.startswith('#'):
            continue
        key, text = line.split('\t')[0], line.split('\t')[-1]
        b = encode(fullwidth(text) if wide else text)
        assert measure(b) == len(b), 'not a well-formed message: %r' % text
        rows.append((int(key, 16), b))
    blob = bytearray()
    index = bytearray()
    for key, b in rows:
        index += struct.pack('<QII', key, len(blob), len(b))
        blob += b
    open(out_bin, 'wb').write(b'ZEN1' + struct.pack('<I', len(rows)) + index + blob)
    return len(rows)


def main():
    args = [a for a in sys.argv[1:] if a != '--fullwidth']
    if len(args) != 3:
        raise SystemExit(__doc__)
    cmd, a, b = args
    if cmd == 'extract':
        print(extract(a, b), 'distinct messages')
    elif cmd == 'build':
        print(build(a, b, '--fullwidth' in sys.argv), 'messages in table')
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
