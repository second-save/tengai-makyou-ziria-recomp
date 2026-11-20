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
print('ok', total, 'messages roundtrip')
