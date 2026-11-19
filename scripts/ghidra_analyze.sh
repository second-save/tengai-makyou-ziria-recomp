#!/bin/bash
# Run Ghidra headless analysis on Tengai Makyou Ziria default.exe
set -euo pipefail

GHIDRA="${GHIDRA_HOME:?set GHIDRA_HOME to your Ghidra install (11.3.1 used)}"
ANALYZE="$GHIDRA/support/analyzeHeadless"
PROJECT_DIR="$(cd "$(dirname "$0")" && pwd)/ghidra_work"
BINARY="$(cd "Tengai Makyou Ziria - Haruka naru Jipang" && pwd)/default.exe"
SCRIPT="$(cd "$(dirname "$0")" && pwd)/scripts/dump_functions.py"

rm -rf "$PROJECT_DIR/ziria_project"
mkdir -p "$PROJECT_DIR"

echo "=== Ghidra Headless Analysis ==="
echo "Binary: $BINARY"
echo "Project dir: $PROJECT_DIR"
echo ""

"$ANALYZE" \
    "$PROJECT_DIR" \
    ziria_project \
    -import "$BINARY" \
    -language "PowerPC:IBM PowerPC Big-Endian (LE Fix)(603e):v2" \
    -processor "ppc" \
    -script "$SCRIPT" \
    -overwrite \
    2>&1 | tee "$PROJECT_DIR/ghidra_output.log"

echo ""
echo "=== Done ==="
