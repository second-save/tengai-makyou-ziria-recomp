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
       script_text.py build IN.tsv OUT.bin          IN.tsv rows: key<TAB>text
       script_text.py check IN.tsv                  lines too wide, pages too long
       script_text.py sync-ink GLUE.cpp             copy text/glyph_ink.tsv into kInk
       script_text.py fit "English{n}text"          width of each line (box: 792 px, 3 lines)
English goes in as plain ASCII. build turns it into the font's full-width
glyphs (fullwidth()), and the runtime spaces those proportionally using
text/glyph_ink.tsv; line_width() gives the same widths for checking.
"""
import os
import re
import struct
import sys

SPECIAL = {(0x01, 0x00): 'n', (0x01, 0x01): 'w', (0x01, 0x02): 'p'}
ARG_BYTES = {
    (0x01, 0x00): 0, (0x01, 0x01): 0, (0x01, 0x02): 0,
    (0x01, 0x10): 0,  # centre the line (save list header: {0110}未使用{0110})
    (0x01, 0x03): 0, (0x01, 0x20): 0,  # in item-use messages (menu): {0120}{0851}..., ...{0103}{n}
    # numbers (u16 variable index), item names (u16 id); the expander's switch
    (0x02, 0x00): 2, (0x02, 0x01): 2, (0x02, 0x02): 2, (0x02, 0x03): 2,
    (0x02, 0x04): 2, (0x02, 0x21): 2,
    (0x02, 0x22): 2, (0x02, 0x23): 2, (0x02, 0x35): 2, (0x02, 0x36): 2,
    (0x05, 0x01): 4, (0x05, 0x03): 4, (0x05, 0x04): 4, (0x05, 0x05): 4,
    (0x05, 0x10): 4,
    (0x06, 0x00): 2, (0x06, 0x30): 2,
    (0x07, 0x0b): 2, (0x07, 0x0c): 4, (0x07, 0x10): 2,
    (0x08, 0x48): 2, (0x08, 0x50): 2, (0x08, 0x60): 2, (0x08, 0x63): 6,
    (0x08, 0x64): 6, (0x08, 0x65): 8, (0x08, 0x66): 8, (0x08, 0x70): 2,
}
ZERO_ARG_CLASSES = (0x02, 0x03, 0x04, 0x07, 0x08)  # variables, colour, button icons, timing, voice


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


# The game's own ASCII -> Shift-JIS table (0x8271E0A0, 0x20-0x7e), used by its
# layout for single-byte text; every entry has a glyph in the font.
WIDE = ('\u3000！”＃＄％＆’（）＊＋，－．／０１２３４５６７８９：；＜＝＞？'
        '＠ＡＢＣＤＥＦＧＨＩＪＫＬＭＮＯＰＱＲＳＴＵＶＷＸＹＺ［￥］＾＿'
        '｀ａｂｃｄｅｆｇｈｉｊｋｌｍｎｏｐｑｒｓｔｕｖｗｘｙｚ｛｜｝～')
OPENERS = ' ([{\u3000'  # a quote after these (or at a line start) opens
# Every glyph fullwidth() can produce: only these are spaced proportionally,
# so leftover Japanese keeps its full-width marks (ー, ・, 「」).
ENGLISH_GLYPHS = set(WIDE) | set('“”‘’‐')


def fullwidth(text):
    """English (ASCII outside {tags}) -> the font's glyphs: curly quotes
    chosen by position, a short hyphen, full-width forms for the rest."""
    out = []
    tag = False
    prev = None  # last ASCII character outside tags; None at a line start
    for ch in text:
        if tag or ch == '{':
            tag = ch != '}'
            out.append(ch)
            if ch == '}' and out[-3:] in (['{', 'n', '}'], ['{', 'p', '}']):
                prev = None
            elif ch == '}' and ''.join(out[-6:-2]) == '{021':
                prev = 'x'  # a name: "{0211}'s" takes an apostrophe
            continue
        if ch == '"':
            out.append('“' if prev is None or prev in OPENERS else '”')
        elif ch == "'":
            out.append('‘' if prev is None or prev in OPENERS else '’')
        elif ch == '-':
            out.append('‐')
        else:
            out.append(WIDE[ord(ch) - 0x20] if ' ' <= ch <= '~' else ch)
        prev = ch
    return ''.join(out)


# Must match the runtime (recomp/src/xenia_glue.cpp: kCell, kGap, kSpace).
CELL, GAP, SPACE = 36, 3, 11
BOX_WIDTH, BOX_LINES = 22 * CELL, 3  # the dialogue box


def load_ink(path=os.path.join(os.path.dirname(__file__), '..', 'text', 'glyph_ink.tsv')):
    ink = {}
    for row in open(path, encoding='utf-8'):
        if not row.startswith('#'):
            ch, left, right = row.rstrip('\n').split('\t')
            ink[ch] = (int(left), int(right))
    return ink


def line_width(glyphs, ink):
    """Pixel width of one line of glyph text (after fullwidth, no tags)."""
    w = 0
    for ch in glyphs:
        if ch in ink and ch in ENGLISH_GLYPHS:
            w += ink[ch][1] - ink[ch][0] + 1 + GAP
        elif ch == '\u3000':
            w += SPACE
        else:
            w += CELL
    return w


def pages(text, glyphs=True):
    """[[line, ...], ...] of glyph text (or the text as written), tags dropped,
    split at {n} and {p}."""
    out = [[]]
    for part in re.split(r'(\{[^}]*\})', fullwidth(text) if glyphs else text):
        if part == '{n}':
            out[-1].append('')
        elif part == '{p}':
            out.append([])
        elif not part.startswith('{'):
            if not out[-1]:
                out[-1].append('')
            out[-1][-1] += part
    return [p for p in out if p]


def check_text(text, ink=None):
    """Problems with one message: lines wider than the box, too many lines."""
    ink = ink or load_ink()
    problems = []
    for page in pages(text):
        if len(page) > BOX_LINES:
            problems.append('%d lines on a page' % len(page))
        for glyphs in page:
            w = line_width(glyphs, ink)
            if w > BOX_WIDTH:
                problems.append('%d px > %d' % (w, BOX_WIDTH))
    return problems


# Letters (the 11 read from Items, laid vertically by the game and horizontally
# by the glue): the letter's script fades in one line per Japanese line and
# hides the Japanese blank lines, and a line holds 40 cells.
LETTERS = set("""7aa92e4a6cfb6b71 8d79b76d38a7d2dd 5319a4e1a812ce8f 914f351694386026
    e59de774f7bb5410 a4d6389f4e38f7cf e271d2fb73ac590d 51e61d8bfcb69cb8
    b7f71749a958c101 750cab76e7aa2ee9 75672d211c21f701""".split())
LETTER_CHARS = 40


def check_letter(text, japanese):
    """Problems with a letter: its lines must follow the Japanese ones (same
    count, blank where the Japanese is blank) and fit 40 cells."""
    ja = japanese.split('{n}')
    en = text.split('{n}')
    problems = []
    if len(en) != len(ja):
        problems.append('letter: %d lines, the Japanese has %d' % (len(en), len(ja)))
    for i, (j, e) in enumerate(zip(ja, en)):
        if (not j.strip('　')) != (not e.strip()):
            problems.append('letter line %d: blank in one language only' % i)
    problems += ['letter line %d: %d characters > %d' % (i, len(e), LETTER_CHARS)
                 for i, e in enumerate(en) if len(e) > LETTER_CHARS]
    return problems


def check(in_tsv, ja_tsv=os.path.join(os.path.dirname(__file__), '..', 'build', 'exe_ja.tsv')):
    """Problems in a translation TSV, one line each."""
    ink = load_ink()
    problems = []
    japanese = {}
    if os.path.exists(ja_tsv):
        for line in open(ja_tsv, encoding='utf-8'):
            f = line.rstrip('\n').split('\t')
            if f[0] in LETTERS:
                japanese[f[0]] = f[-1]
    if len(japanese) != len(LETTERS):
        problems.append('%s: letters missing, their lines are not checked' % ja_tsv)
    for n, line in enumerate(open(in_tsv, encoding='utf-8'), 1):
        line = line.rstrip('\n')
        if not line or line.startswith('#'):
            continue
        key, text = line.split('\t')[0], line.split('\t')[-1]
        found = (check_letter(text, japanese[key]) if key in japanese
                 else [] if key in LETTERS else check_text(text, ink))
        problems += ['%s:%d %s: %s' % (in_tsv, n, key, p) for p in found]
    return problems


def ink_cpp(ink):
    """The kInk initializer lines for recomp/src/xenia_glue.cpp."""
    items = ['{0x%04x, %d, %d},' % (int.from_bytes(ch.encode('cp932'), 'big'), a, b)
             for ch, (a, b) in ink.items() if ch in ENGLISH_GLYPHS]
    lines, cur = [], '   '
    for it in items:
        if len(cur) + 1 + len(it) > 79:
            lines.append(cur)
            cur = '   '
        cur += ' ' + it
    return '\n'.join(lines + [cur]) + '\n'


def sync_ink(glue, write=True):
    """Rewrite kInk in glue from text/glyph_ink.tsv; True if it was in step."""
    s = open(glue).read()
    a = s.index('constexpr Ink kInk[] = {\n') + len('constexpr Ink kInk[] = {\n')
    b = s.index('};', a)
    body = ink_cpp(load_ink())
    if write and s[a:b] != body:
        open(glue, 'w').write(s[:a] + body + s[b:])
    return s[a:b] == body


def build(in_tsv, out_bin):
    """Table: 'ZEN1', u32 count, count x (u64 key, u32 offset, u32 length), blob."""
    rows = []
    for line in open(in_tsv, encoding='utf-8'):
        line = line.rstrip('\n')
        if not line or line.startswith('#'):
            continue
        key, text = line.split('\t')[0], line.split('\t')[-1]
        b = encode(fullwidth(text))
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
    args = sys.argv[1:]
    if args[:1] == ['check'] and len(args) == 2:
        problems = check(args[1])
        print('\n'.join(problems) or 'ok')
        sys.exit(1 if problems else 0)
    if args[:1] == ['fit'] and len(args) == 2:
        ink = load_ink()
        for i, (page, raw) in enumerate(zip(pages(args[1]), pages(args[1], False)), 1):
            for glyphs, line in zip(page, raw):
                w = line_width(glyphs, ink)
                print('page %d  %4d px %s  %s' % (i, w, 'OVER' if w > BOX_WIDTH else 'ok  ', line))
        problems = check_text(args[1])
        print('\n'.join(problems) or 'fits')
        sys.exit(1 if problems else 0)
    if args[:1] == ['sync-ink'] and len(args) == 2:
        print('in step' if sync_ink(args[1]) else 'updated ' + args[1])
        return
    if len(args) != 3:
        raise SystemExit(__doc__)
    cmd, a, b = args
    if cmd == 'extract':
        print(extract(a, b), 'distinct messages')
    elif cmd == 'build':
        print(build(a, b), 'messages in table')
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
