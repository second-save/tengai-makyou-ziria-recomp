#!/bin/sh
# Boot, load save slot 02 (the Tsuchiura inn), warp to the Tsukuba field on
# leaving the inn (ZIRIA_WARP) and walk at random until a battle's layout shows
# in the draw log. Leaves the game running in the battle (tools/drive.sh stop).
repo=$(cd "$(dirname "$0")/.." && pwd)
cd "$repo" || exit 1
ZIRIA_WARP=0,0,21,0 ZIRIA_DRAW_LOG=1 ZIRIA_TEX_DUMP=${ZIRIA_TEX_DUMP:-} tools/drive.sh start || exit 1
sleep 25
tools/to_title_menu.sh || exit 1
# The list opens on the newest save and doesn't wrap: UP to 01, then DOWN to 02.
tools/drive.sh cmd 'WAIT 1500' 'A' 'WAIT 6000' \
  $(for i in 1 2 3 4 5 6 7 8 9; do echo UP; echo 'WAIT 300'; done) 'DOWN' 'WAIT 500' \
  'A' 'WAIT 2500' 'A' 'WAIT 22000' \
  'LS 0 -100 2500' 'LS 0 -100 2500' 'WAIT 10000'
for round in 1 2 3 4 5 6; do
  python3 - "$round" <<'EOF'
import random, subprocess, sys
random.seed(int(sys.argv[1]))
dirs = [(0, 100), (0, -100), (100, 0), (-100, 0)]
cmds = []
for _ in range(40):
    x, y = random.choice(dirs)
    cmds.append('LS %d %d %d' % (x, y, random.randint(2000, 4000)))
subprocess.run(['tools/drive.sh', 'cmd', *cmds])
EOF
  for i in $(seq 1 15); do
    sleep 10
    # the battle's command help window (44 x 1) or its tutorial (50 x 10)
    grep -q "^recomp: draw 1FA0@821D6168\|82cc1bb0 50 10" build/drive/x.out && exit 0
  done
done
echo "no battle" >&2
exit 1
