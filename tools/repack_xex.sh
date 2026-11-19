#!/usr/bin/env bash
# Repack the VWF patch into a runnable XEX.
#
# Flow:
#   1. XexTool -c b -e u  -> unencrypted "binary" XEX (full basefile at 0x3000)
#   2. Splice the patched basefile into the XEX at offset 0x3000
#      (xex_offset = 0x3000 + basefile_offset)
#   3. XexTool -e e -c c  -> re-encrypt (retail format, matching the original)
#
# Prereqs:
#   - XexTool (native arm64) in the game dir
#   - build/default_vwf.exe from tools/apply_vwf_patch.py
#
# NOTE: the output is re-encrypted but NOT retail-signed (we don't have MS's key).
# It runs on Xenia / RGH-JTAG devkit, not on an unmodded retail console.

set -euo pipefail
cd "$(dirname "$0")/.."

GAMEDIR="Tengai Makyou Ziria - Haruka naru Jipang"
XEXTOOL="$GAMEDIR/XexTool"
SRC="$GAMEDIR/default.xex"
PATCHED_BASEFILE="build/default_vwf.exe"
OUT="build/default_vwf.xex"
TMP="build/.repack_tmp.xex"
PY="$(dirname "$(command -v python3)")/python3"
# Use the DSH runtime python (has no deps needed, any python3 works).
PYTHON="$(command -v python3)"

echo "==> Step 1: decrypt to unencrypted binary XEX"
"$XEXTOOL" -c b -e u -o "$TMP" "$SRC" >/dev/null 2>&1

echo "==> Step 2: splice patched basefile into XEX at offset 0x3000"
"$PYTHON" - "$TMP" "$PATCHED_BASEFILE" "$OUT" <<'PYEOF'
import sys
tmp, basefile, out = sys.argv[1], sys.argv[2], sys.argv[3]
HDR = 0x3000
xex = bytearray(open(tmp, 'rb').read())
bf = open(basefile, 'rb').read()
if len(xex) != HDR + len(bf):
    raise SystemExit(f"size mismatch: xex={len(xex)} header+basefile={HDR + len(bf)}")
xex[HDR:] = bf
open(out, 'wb').write(xex)
print(f"    spliced {len(bf)} bytes at 0x{HDR:x} -> {out}")
PYEOF

echo "==> Step 3: re-encrypt (uncompressed, matching original retail layout)"
"$XEXTOOL" -e e -c u -o "$OUT" "$OUT" 2>&1 | tail -3

echo "==> Done: $OUT"
