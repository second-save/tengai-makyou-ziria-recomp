"""Roundtrip check: every extracted message renders to text and encodes back to
the same bytes. Needs build/asm (tools/zmp.py extract GAME build/asm).

usage: python3 tools/test_script_text.py [ASM_DIR]
"""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
import script_text as st  # noqa: E402

asm = sys.argv[1] if len(sys.argv) > 1 else 'build/asm'
assert os.path.isdir(asm), 'run tools/zmp.py extract first'
total = 0
for fn in sorted(os.listdir(asm)):
    d = open(os.path.join(asm, fn), 'rb').read()
    for off, b in st.messages(d):
        t = st.render(b)
        assert st.encode(t) == b, (fn, hex(off), t)
        total += 1
assert total > 10000, total
assert st.encode('Hello{n}there{w}{p}') == b'Hello\x01\x00there\x01\x01\x01\x02\x00\x00'
assert st.fullwidth('Hi, 30 ryo!{n}') == 'Ｈｉ，　３０　ｒｙｏ！{n}'
# Quotes open at a line start or after a space, close otherwise.
assert st.fullwidth('"It\'s {0701}\'well-known\'."{n}"A') == '“Ｉｔ’ｓ　{0701}‘ｗｅｌｌ‐ｋｎｏｗｎ’．”{n}“Ａ'
ink = st.load_ink()
assert st.line_width(st.fullwidth('Hi'), ink) == (29 - 5 + 1 + 3) + (22 - 14 + 1 + 3)
assert not st.check_text('Welcome!{n}This is the Tsuchiura inn.')
assert st.check_text('W' * 30)  # 30 W's are wider than the box
assert st.check_text('a{n}b{n}c{n}d')  # four lines on one page
assert not st.check_letter('Dear Ziria,{n}{n}Hi', '拝啓{n}{n}よ')
assert st.check_letter('Dear Ziria,{n}Hi{n}', '拝啓{n}{n}よ')  # blank moved
assert st.check_letter('a' * 41, 'よ')  # past 40 cells
here = os.path.dirname(__file__)
assert st.sync_ink(os.path.join(here, '..', 'recomp', 'src', 'xenia_glue.cpp'), write=False), \
    'kInk differs from text/glyph_ink.tsv: run script_text.py sync-ink'
print('ok', total, 'messages roundtrip')
