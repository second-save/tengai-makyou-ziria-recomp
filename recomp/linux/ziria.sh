#!/bin/sh
# Starts the recompiled game. Usage: ziria.sh [path/to/default.xex or .iso] [emulator options]
# Default (no path, or ""): game/default.xex next to this script, if there is one;
# otherwise the launcher asks for the game (file picker) and remembers it.
DIR=$(dirname "$(readlink -f "$0")")
XEX=${1:-$DIR/game/default.xex}
[ $# -gt 0 ] && shift
[ -f "$XEX" ] || XEX=
cd "$DIR"
# No early precompile: game code is already compiled, and on x86 the JIT can't
# emit a direct call to it (rel32 out of range).
exec "$DIR/usr/bin/xenia_edge" ${XEX:+"$XEX"} --fullscreen=true --enable_early_precompilation=false "$@" > "$DIR/ziria.log" 2>&1
