"""Which recompiled functions call a function: python3 tools/callers.py sub_822BE040 [...]

Reads recomp/ppc/ppc_recomp.*.cpp (one PPC_FUNC_IMPL per function)."""
import glob, os, re, sys

ROOT = os.path.join(os.path.dirname(__file__), '..', 'recomp', 'ppc')
targets = sys.argv[1:]
for path in sorted(glob.glob(os.path.join(ROOT, 'ppc_recomp.*.cpp'))):
    cur = None
    for line in open(path, encoding='utf-8', errors='replace'):
        m = re.match(r'PPC_FUNC_IMPL\(__imp__(sub_[0-9A-F]+)\)', line)
        if m:
            cur = m.group(1)
            continue
        for t in targets:
            if t + '(ctx' in line and cur:
                print(f'{t} <- {cur}')
