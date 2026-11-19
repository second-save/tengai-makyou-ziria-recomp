#!/usr/bin/env python3
"""Emit manual function boundaries for functions that have no .pdata entry and
contain a jump table (XenonRecomp guesses their size too short).

Usage: fix_switch_functions.py <default.exe (decrypted basefile)> <recomp.log> <ppc_func_mapping.cpp>
Prints a `functions = [...]` TOML line to paste into the recompiler config.
"""
import bisect, collections, re, struct, sys

exe, log, mapping = sys.argv[1:4]
d = open(exe, 'rb').read()
BASE = 0x82000000
pe = struct.unpack('<I', d[0x3c:0x40])[0]
nsec = struct.unpack('<H', d[pe + 6:pe + 8])[0]
opt = struct.unpack('<H', d[pe + 20:pe + 22])[0]
sec = {}
for i in range(nsec):
    o = pe + 24 + opt + i * 40
    vs, va, rs, ro = struct.unpack('<IIII', d[o + 8:o + 24])
    # The basefile is a flat memory image: file offset = RVA, not the PE raw pointer.
    sec[d[o:o + 8].rstrip(b'\0').decode()] = (BASE + va, vs, va, vs)

tva, tvs, tro, trs = sec['.text']
starts = set()
# 1. .pdata function starts
pva, pvs, pro, prs = sec['.pdata']
for k in range(0, pvs, 8):
    b = struct.unpack('>I', d[pro + k:pro + k + 4])[0]
    if b: starts.add(b)
# 2. bl targets
for off in range(0, min(tvs, trs), 4):
    w = struct.unpack('>I', d[tro + off:tro + off + 4])[0]
    if w >> 26 == 18 and (w & 3) == 1:
        disp = w & 0x03FFFFFC
        if disp & 0x02000000: disp -= 0x04000000
        starts.add(tva + off + disp)
# 3. code pointers stored in data sections (vtables, callbacks)
for name in ('.rdata', '.data'):
    va, vs, ro, rs = sec[name]
    for off in range(0, min(vs, rs) - 3, 4):
        w = struct.unpack('>I', d[ro + off:ro + off + 4])[0]
        if tva <= w < tva + tvs and w % 4 == 0: starts.add(w)
starts = sorted(starts)

recomp_starts = sorted(int(x, 16) for x in re.findall(r'\{ 0x([0-9A-F]+), sub_', open(mapping).read()))
labels = collections.defaultdict(list)
for a, t in re.findall(r'Switch case at ([0-9A-F]+) is trying to jump outside function: ([0-9A-F]+)', open(log).read()):
    labels[int(a, 16)].append(int(t, 16))

fixes = {}
for sw, ts in labels.items():
    begin = recomp_starts[bisect.bisect_right(recomp_starts, sw) - 1]
    end = starts[bisect.bisect_right(starts, max(ts))]
    fixes[begin] = max(fixes.get(begin, 0), end - begin)
assert fixes, "no switch errors in log"
# One function can hold several jump tables: merge overlapping ranges (overlaps hang XenonRecomp).
merged = []
for b, s in sorted(fixes.items()):
    if merged and b < merged[-1][0] + merged[-1][1]:
        merged[-1][1] = max(merged[-1][1], b + s - merged[-1][0])
    else:
        merged.append([b, s])
print('functions = [')
for b, s in merged:
    print(f'    {{ address = 0x{b:08X}, size = 0x{s:X} }},')
print(']')
