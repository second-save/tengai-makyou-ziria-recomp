#!/bin/sh
# Starts the recompiled game. Usage: ziria.sh [path/to/default.xex]
# Default game folder: game/ next to this script (holding default.xex,
# Data*, ziria_en.bin, ziria_tex.bin, ziria_subs.tsv).
DIR=$(dirname "$(readlink -f "$0")")
XEX=${1:-$DIR/game/default.xex}
cd "$DIR"
# No early precompile: game code is already compiled, and on x86 the JIT can't
# emit a direct call to it (rel32 out of range).
exec "$DIR/usr/bin/xenia_edge" "$XEX" --fullscreen=true --enable_early_precompilation=false > "$DIR/ziria.log" 2>&1
