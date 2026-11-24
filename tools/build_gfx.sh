#!/bin/sh
# Redraw every translated texture and pack them into the game's ziria_tex.bin.
# Originals are texture dumps (ZIRIA_TEX_DUMP) kept in build/tex*/; each line:
# dump name prefix, redraw table.
repo=$(cd "$(dirname "$0")/.." && pwd)
cd "$repo" || exit 1
py=thirdparty/.venv/bin/python
mkdir -p build/tex_en
pairs=""
while read -r prefix table; do
  orig=$(ls build/tex*/"$prefix"*.bin 2>/dev/null | head -1)
  [ -n "$orig" ] || { echo "no dump for $prefix (run with ZIRIA_TEX_DUMP)"; exit 1; }
  png="${orig%.bin}.png"
  [ -f "$png" ] || $py tools/xtex.py png "$orig" > /dev/null || exit 1
  $py tools/redraw.py "$png" "$table" "build/tex_en/$prefix.png" || exit 1
  $py tools/xtex.py encode "$orig" "build/tex_en/$prefix.png" "build/tex_en/$prefix.bin" > /dev/null || exit 1
  pairs="$pairs $orig=build/tex_en/$prefix.bin"
done <<'EOF'
1d039000_1024x648 text/gfx/ui_atlas.tsv
1d1f1000_1064x600 text/gfx/ui_plates.tsv
1c2cc000_2048x1024 text/gfx/battle_atlas.tsv
1dc27000_1080x584 text/gfx/menu_frames.tsv
1cb30000_180x152 text/gfx/compass.tsv
1bbc5000_1288x512 text/gfx/shop_ui.tsv
EOF
# shellcheck disable=SC2086
$py tools/texpack.py "Tengai Makyou Ziria - Haruka naru Jipang/ziria_tex.bin" $pairs
