"""Translation batches (docs/translator-brief.md): split, check, merge.

    python3 -X utf8 tools/batches.py split [--size 3500] [--exe]   work/tl/bNNN.tsv (eNNN: exe strings) + build/terms_*.txt
    python3 -X utf8 tools/batches.py check bNNN ...         a batch's work/tl/bNNN.out.tsv
    python3 -X utf8 tools/batches.py check                  every line of text/en.tsv
    python3 -X utf8 tools/batches.py merge bNNN ... [--overwrite] [--force]   check, then add to text/en.tsv (--force: even with problems)
    python3 -X utf8 tools/batches.py status                 translated / total
    python3 -X utf8 tools/batches.py terms                  rewrite build/terms_bNNN.txt from glossary.md
    python3 -X utf8 tools/batches.py pairs OUT.txt bNNN ... JP/EN pairs of merged English, for a reviewer

Adapted from the skill's assets/batches.py. Source: the map scripts (build/asm,
tools/zmp.py) in archive order, one entry per distinct message (its key), with
the map name and, when the script names one, the speaker. English lives in
text/en.tsv (key<TAB>English, plain ASCII in the script_text form); batches
(Japanese) live in work/, which git ignores.
Batch TSV: id, context (map | speaker), form, limit, JP. Output: id<TAB>English.
"""
import os
import re
import struct
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, os.path.dirname(__file__))
import script_text as st  # noqa: E402
import zmp  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / 'Tengai Makyou Ziria - Haruka naru Jipang'
ASM = ROOT / 'build/asm'
TL = ROOT / 'work/tl'
EN = ROOT / 'text/en.tsv'
GLOSSARY = ROOT / 'glossary.md'
MAX_ENTRIES = 150

TAG = re.compile(r'\{[^}]*\}')
FREE = {'{n}'}  # the English places line breaks itself


def kind(ch):
    if '぀' <= ch <= 'ゟ':
        return 'hiragana'
    if '゠' <= ch <= 'ヿ':
        return 'katakana'
    if '一' <= ch <= '鿿' or ch == '々':
        return 'kanji'
    return 'other'


def has_term(jp, term):
    """term occurs as a whole kana or kanji run: ミン isn't in タイミング."""
    for m in re.finditer(re.escape(term), jp):
        a, b = m.start(), m.end()
        if (a == 0 or kind(jp[a - 1]) != kind(term[0])) and (b == len(jp) or kind(jp[b]) != kind(term[-1])):
            return True
    return False


def glossary():
    """[(JP forms, EN forms, avoid forms)] from glossary.md tables."""
    rows = []
    for line in GLOSSARY.read_text(encoding='utf-8').splitlines():
        cells = [c.strip() for c in line.strip().strip('|').split('|')]
        if line.startswith('|') and len(cells) >= 2 and cells[0] not in ('JP', '') and not set(cells[0]) <= set('-: '):
            avoid = [x.strip() for x in cells[4].split(',') if x.strip()] if len(cells) > 4 else []
            jps = [x.strip() for x in cells[0].split('/') if x.strip()]
            ens = [x.strip() for x in cells[1].split('/') if x.strip()]
            # "the Toad Sage" is matched as "Toad Sage"
            ens = [re.sub(r'^the ', '', e) for e in ens]
            rows.append((jps, ens, avoid))
    return rows


def script_entries():
    """[{id, jp, map, speaker, form}] in archive order, first place of each message."""
    names = {}
    for z, o, s, name in zmp.entries(str(GAME)):
        names.setdefault('%s_%08x.asm' % (z[:3], o[3]), name)
    seen, out = set(), []
    for fn in sorted(os.listdir(ASM)):
        d = (ASM / fn).read_bytes()
        code = struct.unpack_from('<I', d, 0)[0]
        msgs = st.messages(d)
        speakers = [b for off, b in msgs if off < code and b'\x01' not in b and len(b) <= 26]
        for off, b in msgs:
            key = '%016x' % st.fnv64(b)
            if key in seen:
                continue
            seen.add(key)
            text = st.render(b)
            m = re.match(r'\{0501([0-9a-f]{2})', text)
            who = ''
            if m and int(m.group(1), 16) < len(speakers):
                who = st.render(speakers[int(m.group(1), 16)])
            form = 'name' if off < code and b in speakers else 'dlg'
            out.append({'id': key, 'jp': text, 'map': names.get(fn, fn), 'speaker': who, 'form': form})
    return out


EXE = ROOT / 'build/exe_ja.tsv'  # tools/exe_text.py extract
# Executable text by address: (start, end, context, kind); kind None = out of
# scope (developer lists of sounds, voices, BGM, movies; .data junk).
REGIONS = [
    (0x82000000, 0x82006000, 'names: enemies, characters (battle; also debug lists)', 'any'),
    (0x82006000, 0x82064000, 'developer lists (sound, voice, BGM, movie names)', None),
    (0x82047000, 0x82048000, 'title menu', 'any'),
    (0x82064000, 0x8206f000, 'items, scrolls, arts: names and descriptions', 'any'),
    (0x8206f000, 0x82072000, 'menu and battle system lines', 'any'),
    (0x82072000, 0x82073000, 'letters from Orochimaru etc. (long, paged)', 'any'),
    (0x82073000, 0x82075000, 'staff credits: romanize names, given name first', 'any'),
    (0x82075000, 0x82077000, 'tutorial and command help', 'any'),
    (0x82077000, 0x82086000, 'misc', 'any'),
    (0x82086000, 0x8208b000, 'menus, save screens, place names, Xbox Live, rankings', 'any'),
    (0x8208b000, 0x8212f000, 'weapon types, places, names', 'any'),
    (0x826c0000, 0x8274b000, 'system lines (.data)', 'any'),
    (0x8274b000, 0x83000000, 'junk', None),
]
NAME_GLYPHS, NAME_PX = 16, 288  # the item list: a 16-cell grid, ~290 px visible
PLACE_GLYPHS, PLACE_PX = 20, 360  # place/name tables (not the item list): check in game


def region(addr):
    hit = None
    for lo, hi, label, kind in REGIONS:
        if lo <= addr < hi:
            hit = (label, kind)  # later rows are more specific
    return hit


def exe_entries():
    """[{id, jp, map, speaker, form}] for the executable's strings in scope."""
    if not EXE.exists():
        return []
    import exe_text
    descs = exe_text.descriptions(str(GAME / 'default.exe'))
    out = []
    for line in EXE.read_text(encoding='utf-8').splitlines():
        key, addr, jp = line.split('\t')
        r = region(int(addr, 16))
        if int(addr, 16) == 0x8205c550:  # in the voice list, but the battle menu draws it
            r = ('formation name', 'any')
        if not r or r[1] is None or jp == '　！”＄％＆’（）－＝＾～￥｜＠‘「｛；＋：＊」｝、＜。＞・？＿★…':
            continue
        plain = TAG.sub('', jp)
        codes = [t for t in TAG.findall(jp) if not t.startswith('{03')]  # colour is fine in a name
        name = (not codes and len(plain) <= 10 and not re.search('[。、！？]', plain)
                and int(addr, 16) not in descs)
        form = 'xtext' if not name else 'xplace' if r[0].startswith(('weapon types, places', 'names: enemies')) else 'xname'
        out.append({'id': key, 'jp': jp, 'map': '%s @%s' % (r[0], addr), 'speaker': '', 'form': form})
    return out


def all_entries():
    return script_entries() + exe_entries()


def read_en():
    if not EN.exists():
        return {}
    rows = [line.rstrip('\n').split('\t') for line in EN.read_text(encoding='utf-8').splitlines()
            if line and not line.startswith('#')]
    return {r[0]: r[1] for r in rows}


def write_en(en):
    lines = ['# key\tEnglish (script_text form, plain ASCII); tools/batches.py merge adds to this\n']
    lines += ['%s\t%s\n' % kv for kv in en.items()]
    EN.write_text(''.join(lines), encoding='utf-8', newline='\n')


def problems(jp, en, form, terms):
    """Every rule, on one translated message."""
    if not en.strip():
        return ['empty English']
    out = []
    plain = TAG.sub('', en)
    if bad := sorted({c for c in plain if not (' ' <= c <= '~') or c in '{}'}):
        out.append('characters other than plain ASCII: %s' % bad)
    if '\t' in en or re.search(r'\\u[0-9a-fA-F]{4}', en):
        out.append('tab or escape in the English')
    # A number's field width ({0203 fw 00}: low nibble w) may change to fit.
    width = lambda t: re.sub(r'^(\{020[34].).', r'\1?', t)
    want = [width(t) for t in TAG.findall(jp) if t not in FREE]
    have = [width(t) for t in TAG.findall(en) if t not in FREE]
    if want != have:
        out.append('codes differ (keep every {...} except {n}, same order): JP %s EN %s' % (want, have))
    if form == 'name' and '{n}' in en:
        out.append('a name takes no line break')
    jp_plain = TAG.sub('', jp)
    for jps, ens, avoid in terms:
        if not any(has_term(jp_plain, j) for j in jps):
            continue  # Avoid forms are only wrong as translations of this term
        if not any(e.lower() in TAG.sub('', en).lower() for e in ens):  # codes may split a name
            out.append('glossary: %s -> %s' % (jps[0], ' / '.join(ens)))
        out += ['glossary Avoid: %s' % a for a in avoid if re.search(r'\b%s\b' % re.escape(a), en)]
    try:
        if form in ('xname', 'xplace', 'xtext'):
            out += exe_fit(jp, en, form)
        else:
            out += st.check_text(en)
    except (KeyError, ValueError) as e:
        out.append('bad tag: %s' % e)
    return out


def exe_fit(jp, en, form):
    """Menu strings: a name fits the item list; other text keeps the
    Japanese line count on each page and the 792 px box width."""
    ink = st.load_ink()
    out = []
    if form in ('xname', 'xplace'):
        most, px = (NAME_GLYPHS, NAME_PX) if form == 'xname' else (PLACE_GLYPHS, PLACE_PX)
        lines = [g for page in st.pages(en) for g in page]
        if len(lines) > 1:
            out.append('a name takes one line')
        for g in lines:
            if len(g) > most:
                out.append('%d glyphs > %d (use a short form)' % (len(g), most))
            if st.line_width(g, ink) > px:
                out.append('%d px > %d (use a short form)' % (st.line_width(g, ink), px))
        return out
    jp_pages, en_pages = st.pages(jp, glyphs=False), st.pages(en)
    for i, page in enumerate(en_pages):
        want = len(jp_pages[i]) if i < len(jp_pages) else 0
        if len(page) > max(want, 1):
            out.append('page %d: %d lines, the Japanese has %d' % (i + 1, len(page), want))
        for g in page:
            if st.line_width(g, ink) > st.BOX_WIDTH:
                out.append('%d px > %d' % (st.line_width(g, ink), st.BOX_WIDTH))
    return out


WAIVERS = ROOT / 'text/waivers.tsv'  # key<TAB>reason: accepted glossary/width exceptions
WAIVABLE = re.compile(r'^glossary|px >|glyphs >')


def waivers():
    if not WAIVERS.exists():
        return {}
    return dict(l.split('\t', 1) for l in WAIVERS.read_text(encoding='utf-8').splitlines() if l and not l.startswith('#'))


def read_tsv(path):
    return [line.split('\t') for line in path.read_text(encoding='utf-8').splitlines() if line.strip()]


def existing():
    return sorted(TL.glob('[be][0-9][0-9][0-9].tsv'))


def write_terms(name, batch_rows, terms):
    jps = ' '.join(TAG.sub('', r[4]) for r in batch_rows)
    used = ['%s\t%s\n' % (j, ' / '.join(ens)) for jpl, ens, _ in terms for j in jpl if has_term(jps, j)]
    (ROOT / 'build' / ('terms_%s.txt' % name)).write_text(
        ''.join(used) or '(no glossary terms in this batch)\n', encoding='utf-8', newline='\n')


def split(size, exe=False):
    """Numbers on from the last batch; leaves out ids already batched or translated."""
    prefix = 'e' if exe else 'b'
    TL.mkdir(parents=True, exist_ok=True)
    taken = {r[0] for p in existing() for r in read_tsv(p)} | set(read_en())
    n = max((int(p.stem[1:]) for p in existing() if p.stem[0] == prefix), default=0)
    batches, cur, chars = [], [], 0
    for e in (exe_entries() if exe else script_entries()):
        if e['id'] in taken:
            continue
        c = len(TAG.sub('', e['jp']))
        if cur and (chars + c > size or len(cur) >= MAX_ENTRIES):
            batches.append(cur)
            cur, chars = [], 0
        cur.append(e)
        chars += c
    if cur:
        batches.append(cur)
    terms = glossary()
    for batch in batches:
        n += 1
        name = '%s%03d' % (prefix, n)
        path = TL / ('%s.tsv' % name)
        if path.exists():
            sys.exit('%s already exists' % path)
        rows = ['%s\t%s%s\t%s\t%s\t%s' % (e['id'], e['map'], (' | ' + e['speaker']) if e['speaker'] else '',
                                          e['form'], {'name': 'plate', 'xname': '%d glyphs, %d px' % (NAME_GLYPHS, NAME_PX),
                                                      'xtext': 'JP line count, 792 px'}.get(e['form'], '3x792px'),
                                          e['jp']) for e in batch]
        path.write_text('\n'.join(rows) + '\n', encoding='utf-8', newline='\n')
        write_terms(name, read_tsv(path), terms)
    print('%d new batches in %s, %d ids already batched or translated' % (len(batches), TL, len(taken)))


def check_batch(batch, terms):
    src = {r[0]: r for r in read_tsv(TL / ('%s.tsv' % batch))}
    want = list(src)
    out_path = TL / ('%s.out.tsv' % batch)
    if not out_path.exists():
        return ['%s missing' % out_path.name], {}
    rows = [(r[0], '\t'.join(r[1:])) for r in read_tsv(out_path)]
    bad = []
    got = [r[0] for r in rows]
    if got != want:
        dup = sorted(i for i, c in Counter(got).items() if c > 1)
        bad.append('ids differ: missing %s extra %s duplicate %s (order must match too)'
                   % (sorted(set(want) - set(got))[:8], sorted(set(got) - set(want))[:8], dup[:8]))
    for eid, en in rows:
        if eid in src:
            bad += ['%s: %s: %r' % (eid, p, en) for p in problems(src[eid][4], en, src[eid][2], terms)]
    return bad, dict(rows)


def main(argv):
    if not argv:
        sys.exit(__doc__)
    cmd, args = argv[0], argv[1:]
    if cmd == 'split':
        return split(int(args[args.index('--size') + 1]) if '--size' in args else 3500, '--exe' in args)
    if cmd == 'terms':
        terms = glossary()
        for p in existing():
            write_terms(p.stem, read_tsv(p), terms)
        print('term lists rewritten for %d batches' % len(existing()))
        return 0
    if cmd == 'pairs' and len(args) >= 2:
        en = read_en()
        out = []
        for batch in args[1:]:
            for r in read_tsv(TL / ('%s.tsv' % batch)):
                if r[0] in en:
                    out.append('>> %s | %s | %s\n%s\n' % (r[0], r[1], r[4], en[r[0]]))
        Path(args[0]).write_text('\n'.join(out), encoding='utf-8')
        print('%d pairs in %s' % (len(out), args[0]))
        return 0
    if cmd == 'status':
        total = len(all_entries())
        print('%d / %d messages translated' % (len(read_en()), total))
        return 0
    terms = glossary()
    names = [a for a in args if a not in ('--overwrite', '--force')]
    if cmd == 'check' and not names:
        jp = {e['id']: e for e in all_entries()}
        waived = waivers()
        bad = ['%s: %s' % (k, p) for k, v in read_en().items()
               for p in problems(jp[k]['jp'], v, jp[k]['form'], terms)
               if not (k in waived and WAIVABLE.search(p))] if jp else []
        print('%d lines, %d problems' % (len(read_en()), len(bad)))
        print('\n'.join(bad[:200]))
        return 1 if bad else 0
    if cmd not in ('check', 'merge') or not names:
        sys.exit(__doc__)
    new, failed = {}, 0
    for batch in names:
        bad, rows = check_batch(batch, terms)
        new.update(rows)
        failed += bool(bad)
        print('%s: %s' % (batch, 'OK' if not bad else '%d problems' % len(bad)))
        for line in bad:
            print('  ' + line)
    if failed and not (cmd == 'merge' and '--force' in args):
        return 1
    if failed:  # --force: merged anyway; the problems wait for review
        print('merged with problems (--force): review them')
    if cmd == 'merge':
        en = read_en()
        clash = [k for k in new if k in en and en[k] != new[k]]
        if clash and '--overwrite' not in args:
            sys.exit('%d ids would lose their English (e.g. %s): pass --overwrite if that is meant' % (len(clash), clash[0]))
        en.update(new)
        write_en(en)
        print('merged %d; text/en.tsv has %d' % (len(new), len(en)))
    return 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    sys.exit(main(sys.argv[1:]))
