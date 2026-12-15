#!/bin/sh
# Build Chromium for Mac OS X 10.6 from a Chromium Legacy release.
#
#   ./build.sh <llvm bin dir> <sl-libs dir>
#
# <llvm bin dir>  clang + ld64.lld (any LLVM >= 15 release; no macOS SDK needed)
# <sl-libs dir>   copies of the 10.6.8 binaries listed in tools/sl-libs.txt
#
# Output: out/Chromium-Snow-<version>/Chromium.app and out/Chromium-Snow-<version>.tar.gz
set -e
LLVM="$1"; SL="$2"
[ -x "$LLVM/clang" ] && [ -d "$SL" ] || { sed -n '2,10p' "$0"; exit 1; }
HERE="$(cd "$(dirname "$0")" && pwd)"
VER=124.0.6367.207.1
URL="https://github.com/blueboxd/chromium-legacy/releases/download/stable/$VER.tar.xz"

if [ ! -d "$HERE/vendor/$VER/Chromium.app" ]; then
  mkdir -p "$HERE/vendor"
  curl -L "$URL" -o "$HERE/vendor/$VER.tar.xz"
  tar -xJf "$HERE/vendor/$VER.tar.xz" -C "$HERE/vendor" --exclude='._*'
fi

sh "$HERE/shim/build.sh" "$LLVM" "$SL"
mkdir -p "$HERE/out"

cd "$HERE/tools"
python3 gap.py "$HERE/vendor/$VER/Chromium.app/Contents" "$SL" --json "$HERE/out/gap.json" > "$HERE/out/gap.txt"
OUT="$HERE/out/Chromium-Snow-$VER"
python3 make_app.py "$HERE/vendor/$VER/Chromium.app" "$OUT" "$HERE/shim/build/libsnow.dylib" "$SL" "$HERE/out/gap.json"
python3 verify_app.py "$OUT/Chromium.app" "$SL"
python3 package.py "$OUT" "$HERE/out/Chromium-Snow-$VER.tar.gz"
