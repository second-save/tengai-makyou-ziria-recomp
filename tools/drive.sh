#!/bin/sh
# Drive the recompiled game from a command file, step by step.
#   tools/drive.sh start   launch with an empty command file (log: build/drive/x.log)
#   tools/drive.sh cmd 'A' 'WAIT 2000' 'SCREENSHOT' ...   append commands
#   tools/drive.sh shot    print the newest screenshot path
#   tools/drive.sh stop    kill it and restore the user's XeniOS config
# Commands are XeniOS input_script lines (A, B, START, UP, LS X Y MS, WAIT MS,
# SCREENSHOT...). Runs muted (--volume=0). XeniOS writes command-line cvars
# into its config, so start
# backs the config up and stop puts it back. Env passes through (ZIRIA_TEXT_LOG=1).
# Extra emulator options: ZIRIA_XENIA_ARGS='--gpu=vulkan'.
repo=$(cd "$(dirname "$0")/.." && pwd)
app="$repo/thirdparty/XeniOS/build/bin/macOS/Release/Xenia-edge.app/Contents/MacOS"
cfg="$HOME/.local/share/Xenia/xenia-edge.config.toml"
out="$repo/build/drive"
case "$1" in
start)
  [ -f "$out/config.bak" ] && { echo "already running? run stop first"; exit 1; }
  mkdir -p "$out" && rm -f "$out"/x.* "$out/cmds"
  cp "$cfg" "$out/config.bak"
  : > "$out/cmds"
  "$app/Xenia-edge" "$repo/Tengai Makyou Ziria - Haruka naru Jipang/default.xex" \
    --log_file="$out/x.log" --input_script="$out/cmds" --volume=0 $ZIRIA_XENIA_ARGS > "$out/x.out" 2>&1 &
  echo $! > "$out/pid"; echo "started pid $(cat "$out/pid")" ;;
cmd)
  shift; for c in "$@"; do printf '%s\n' "$c" >> "$out/cmds"; done ;;
shot)
  ls -t "$app/screenshots"/*/*.png 2>/dev/null | head -1 ;;
stop)
  kill -9 "$(cat "$out/pid")" 2>/dev/null
  [ -f "$out/config.bak" ] && cp "$out/config.bak" "$cfg" && rm "$out/config.bak"
  echo stopped ;;
*) sed -n 2,9p "$0" ;;
esac
