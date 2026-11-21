#!/bin/sh
# After tools/drive.sh start (with ZIRIA_DRAW_LOG=1): press START until the
# title menu (New Game / Continue, a 12 x 2 grid) has been laid out.
repo=$(cd "$(dirname "$0")/.." && pwd)
for i in $(seq 1 30); do
  grep -q "^recomp: draw 1FA0[@0-9A-F]* [0-9a-f]* [0-9]* 2 1108344832 " "$repo/build/drive/x.out" && exit 0
  "$repo/tools/drive.sh" cmd START
  sleep 4
done
echo "title menu not reached" >&2
exit 1
