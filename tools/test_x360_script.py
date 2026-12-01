#!/usr/bin/env python3
import re
import struct

import script_text as st
import x360_script as x

# Rewrap: no line over 22 cells, at most 3 lines a page, codes kept in order.
src = ("{0860f30e}{0846}Gomon, of the Daimon Cult's{n}Thirteen, who got away{n}in Tsukuba, "
       "is back. Ziria, I want your help.{w}{p}")
out = x.wrap(src)
assert re.findall(r'\{0[0-9a-f]+\}', out) == ['{0860f30e}', '{0846}']
for page in st.pages(out, glyphs=False):
    assert len(page) <= 3 and all(x.cols(l) <= 22 for l in page), page
assert out.count('{p}') == 2 and out.count('{w}') == 2  # split page waits for a button
assert re.sub(r'\{[^}]*\}', ' ', out).split() == re.sub(r'\{[^}]*\}', ' ', src).split()

# A 0x108 and its text become a 0x109 of the same length pointing at the English;
# the op after it stays where it was.
msg = st.encode('あいうえお{w}{p}')
body = struct.pack('<II', 0x108, 8) + msg + bytes(-len(msg) % 4)
script = struct.pack('<II', 16, 8) + bytes(8) + body + struct.pack('<II', 0x101, 8)
new, n108, n109 = x.patch(script, {st.fnv64(msg): 'Hello.{w}{p}'})
assert (n108, n109) == (1, 0)
op, ln, at = struct.unpack_from('<III', new, 16)
assert (op, ln) == (0x109, len(body)) and new[16 + ln:16 + ln + 8] == script[16 + len(body):]
assert st.render(new[at:at + st.measure(new[at:])]) == st.fullwidth('Hello.{w}{p}')
print('ok')
