#!/bin/sh
# Build the beta release: rebuild the patch files from source, run the checks,
# then pack the release archives into release/:
#   ziria-en-VERSION-macos.zip   Ziria EN.app (launcher: asks for the player's game folder;
#                                the patch files inside it) + README. No game files.
#   ziria-en-VERSION-patch.zip   patch files + README only (bring your own build)
#   ziria-en-VERSION-xbox360-preview.zip   script patcher for the unmodified game
#   ziria-en-VERSION-linux-x86_64.tar.gz   Linux launcher (experimental), when
#                                build/linux has one (recomp/linux/build.sh)
# usage: tools/release.sh [VERSION]   (default: beta1)
# Build the app first (NOTES.md); this script refuses an app older than the glue.
set -eu
repo=$(cd "$(dirname "$0")/.." && pwd)
cd "$repo"
version=${1:-beta1}
py=thirdparty/.venv/bin/python
game="Tengai Makyou Ziria - Haruka naru Jipang"
app=thirdparty/XeniOS/build/bin/macOS/Release/Xenia-edge.app
xex_sha1=8ec0390edd8111a597f1a010eaff44b2517a5fb6  # default.xex the code was recompiled from

[ "$(shasum "$game/default.xex" | cut -d' ' -f1)" = "$xex_sha1" ] || { echo "default.xex is not the known dump"; exit 1; }
[ -x "$app/Contents/MacOS/Xenia-edge" ] || { echo "no app at $app: build XeniOS first"; exit 1; }
for src in recomp/src/*.cpp recomp/src/*.h; do
  [ "$app/Contents/MacOS/Xenia-edge" -nt "$src" ] || { echo "app is older than $src: rebuild XeniOS"; exit 1; }
done

echo "== checks"
python3 -X utf8 tools/batches.py check
$py tools/test_script_text.py build/asm
(cd tools && ../$py test_movie_subs.py && python3 -X utf8 test_x360_script.py)

echo "== patch files"
python3 -X utf8 tools/script_text.py build text/en.tsv "$game/ziria_en.bin"
$py tools/movie_subs.py text/movies.tsv "$game/ziria_subs.tsv"
tools/build_gfx.sh

out=release/ziria-en-$version
rm -rf "$out" "$out-macos.zip" "$out-patch.zip" "$out-xbox360-preview.zip"
mkdir -p "$out/patch"
for f in ziria_en.bin ziria_tex.bin ziria_subs.tsv; do cp "$game/$f" "$out/patch/"; done
commit=$(git rev-parse --short HEAD)
git diff --quiet HEAD -- text recomp tools || commit="$commit+local"
sed -e "s/@VERSION@/$version/g" -e "s/@COMMIT@/$commit/g" -e "s/@XEX_SHA1@/$xex_sha1/g" \
  docs/release-readme.txt > "$out/README.txt"
(cd "$out/patch" && shasum ziria_* > SHA1SUMS)

echo "== zips"
# The app, without the screenshots and log XeniOS writes next to its binary.
mac="$out/ziria-en-$version-macos"; mkdir -p "$mac"
rsync -a --exclude 'MacOS/screenshots' --exclude 'MacOS/*.log' "$app/" "$mac/Ziria EN.app/"
cp "$out"/patch/ziria_* "$mac/Ziria EN.app/Contents/Resources/"
codesign --force --deep --sign - "$mac/Ziria EN.app" 2>/dev/null
cp "$out/README.txt" "$mac/"
ditto -c -k --norsrc --keepParent "$mac" "$out-macos.zip"
(cd "$out" && mkdir -p p && cp -R patch README.txt p/ && cd p && zip -qr "../../ziria-en-$version-patch.zip" . && cd .. && rm -rf p)
# Xbox 360: the patcher and the English, run by the player on their own dump.
x=$out/ziria-en-$version-xbox360-preview
mkdir -p "$x/apply"
cp tools/x360_script.py tools/script_text.py tools/zmp.py text/en.tsv "$x/apply/"
sed -e "s/@VERSION@/$version/g" -e "s/@COMMIT@/$commit/g" docs/release-readme-xbox360.txt > "$x/README.txt"
ditto -c -k --norsrc --keepParent "$x" "$out-xbox360-preview.zip"
# Linux (experimental): the Docker build with the patch files next to the binary,
# where OpenPatchFile looks first. ziria.sh comes from the repo, not the build.
lin=build/linux/Ziria-linux-x86_64.tar.gz
rm -f "$out-linux-x86_64.tar.gz"
if [ -f "$lin" ]; then
  for src in recomp/src/*.cpp recomp/src/*.h; do
    [ "$lin" -nt "$src" ] || { echo "$lin is older than $src: run recomp/linux/build.sh"; exit 1; }
  done
  l=$out/linux; rm -rf "$l"; mkdir -p "$l"
  tar xzf "$lin" -C "$l"
  cp "$out"/patch/ziria_* "$l/Ziria/usr/bin/"
  cp recomp/linux/ziria.sh "$l/Ziria/" && chmod +x "$l/Ziria/ziria.sh"
  sed -e "s/@VERSION@/$version/g" -e "s/@COMMIT@/$commit/g" -e "s/@XEX_SHA1@/$xex_sha1/g" \
    docs/release-readme-linux.txt > "$l/Ziria/README.txt"
  COPYFILE_DISABLE=1 tar czf "$out-linux-x86_64.tar.gz" -C "$l" Ziria
else
  echo "no Linux build ($lin): skipping the Linux archive"
fi
ls -l release/*"$version"*.zip release/*"$version"*.tar.gz 2>/dev/null
shasum release/*"$version"*.zip release/*"$version"*.tar.gz 2>/dev/null
