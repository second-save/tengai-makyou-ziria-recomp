"""Decode ZIRIA_DRAW_LOG lines: python3 -X utf8 tools/drawlog.py build/drive/x.out

Prints fn, window, grid cols x rows @ cell px, text address, text (codes as {hex})."""
import os, struct, sys

sys.path.insert(0, os.path.dirname(__file__))
from script_text import render

for line in open(sys.argv[1], encoding='utf-8', errors='replace'):
    if not line.startswith('recomp: draw '):
        continue
    f = line.split()
    fn, w, cols, rows, cell, addr, hx = f[2:9]
    at = ' at %s,%s' % (f[9], f[10]) if len(f) > 10 else ''
    cell = struct.unpack('>f', struct.pack('>I', int(cell)))[0]
    try:
        text = render(bytes.fromhex(hx) + b'\0\0')
    except Exception:
        text = '?' + bytes.fromhex(hx).decode('cp932', 'backslashreplace')
    print(f'{fn} {w} {cols}x{rows}@{cell:g}{at} {addr} {text}')
