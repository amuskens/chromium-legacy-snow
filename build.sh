#!/bin/sh
# Build Chromium for Mac OS X 10.6 from a Chromium Legacy release.
#
#   ./build.sh <llvm bin dir> <sl-libs dir> [build]
#
# <llvm bin dir>  clang + ld64.lld (any LLVM >= 15 release; no macOS SDK needed)
# <sl-libs dir>   copies of the 10.6.8 binaries listed in tools/sl-libs.txt
# [build]         a Chromium Legacy release from tools/builds.py: 124 (default,
#                 124.0.6367.207.1) or 127 (build 1303823, Chromium 127.0.6494.0)
# VENDOR=<dir>    where releases are downloaded/unpacked (default: ./vendor)
#
# Output: out/Chromium-Snow-<release>/Chromium.app, out/Chromium-Snow-<release>.tar.gz and
#         out/Chromium-Snow-<release>.dmg (on a Mac: needs hdiutil), each with a .sha256.
#         <release> is the Chromium Legacy version plus the VERSION file: 124.0.6367.207.1-snow2.
set -e
LLVM="$1"; SL="$2"
[ -x "$LLVM/clang" ] && [ -d "$SL" ] || { sed -n '2,14p' "$0"; exit 1; }
HERE="$(cd "$(dirname "$0")" && pwd)"
B="$(python3 "$HERE/tools/builds.py" "${3:-124}" name)"      # release name = vendor folder
URL="$(python3 "$HERE/tools/builds.py" "$B" url)"
SHA="$(python3 "$HERE/tools/builds.py" "$B" sha256)"   # pinned: assets can be replaced
VER="$(python3 "$HERE/tools/builds.py" "$B" out)"           # Chromium version (gap reports)
REL="$(python3 "$HERE/tools/builds.py" "$B" release)"       # release version: file names
VENDOR="${VENDOR:-$HERE/vendor}"

if [ ! -d "$VENDOR/$B/Chromium.app" ]; then
  mkdir -p "$VENDOR"
  curl -fL --proto '=https' --tlsv1.2 "$URL" -o "$VENDOR/$B.tar.xz"
  GOT="$(python3 -c 'import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$VENDOR/$B.tar.xz")"
  if [ "$GOT" != "$SHA" ]; then
    echo "$B.tar.xz: SHA-256 $GOT, expected $SHA (tools/builds.py): not using it" >&2
    rm -f "$VENDOR/$B.tar.xz"; exit 1
  fi
  # (xattr warnings on non-Apple file systems are harmless; the file list is checked below)
  tar -xJf "$VENDOR/$B.tar.xz" -C "$VENDOR" --exclude='._*' || true
  [ -f "$VENDOR/$B/Chromium.app/Contents/Info.plist" ] || { echo "unpacking $B failed" >&2; exit 1; }
  rm -f "$VENDOR/$B.tar.xz"
fi

# Emoji fonts (SIL OFL 1.1): 10.6 has none. Noto Color Emoji (CBDT bitmaps) is drawn by libsnow;
# Noto Emoji (black and white) gives it outlines (tools/color_emoji.py). Each is pinned to a
# commit and checked by SHA-256.
EMOJI="$VENDOR/noto-emoji"
FONTS=https://raw.githubusercontent.com/google/fonts/b979dba422e445492b0eb9951ac52ee0b4d648c3/ofl/notoemoji
COLOR=https://raw.githubusercontent.com/googlefonts/noto-emoji/8998f5dd683424a73e2314a8c1f1e359c19e8742/fonts
fetch() {  # url file sha256
  [ -f "$2" ] && return 0
  mkdir -p "$(dirname "$2")"
  curl -fL --proto '=https' --tlsv1.2 "$1" -o "$2.part"
  echo "$3  $2.part" | shasum -a 256 -c - >/dev/null || { echo "$1 does not match its checksum" >&2; rm -f "$2.part"; exit 1; }
  mv "$2.part" "$2"
}
fetch "$FONTS/NotoEmoji%5Bwght%5D.ttf" "$EMOJI/NotoEmoji.ttf" de6c18832938afc99caf132b39d6a30a19bac7f2e812e28db2535b4608d27551
fetch "$FONTS/OFL.txt" "$EMOJI/OFL.txt" 500bb1ccf43df7bbb522112f9133a52b16e1c35e809632f5d8609b179152de5b
fetch "$COLOR/NotoColorEmoji.ttf" "$EMOJI/NotoColorEmoji.ttf" 72a635cb3d2f3524c51620cdde406b217204e8a6a06c6a096ff8ed4b5fd6e27b
fetch "$COLOR/LICENSE" "$EMOJI/OFL-NotoColorEmoji.txt" 6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2

sh "$HERE/shim/build.sh" "$LLVM" "$SL"
mkdir -p "$HERE/out"

cd "$HERE/tools"
python3 gap.py "$VENDOR/$B/Chromium.app/Contents" "$SL" --json "$HERE/out/gap-$VER.json" > "$HERE/out/gap-$VER.txt"
OUT="$HERE/out/Chromium-Snow-$REL"
python3 make_app.py "$VENDOR/$B/Chromium.app" "$OUT" "$HERE/shim/build/libsnow.dylib" "$SL" "$HERE/out/gap-$VER.json" "$B" "$EMOJI"
python3 verify_app.py "$OUT/Chromium.app" "$SL"
python3 package.py "$OUT" "$HERE/out/Chromium-Snow-$REL.tar.gz"
if command -v hdiutil >/dev/null; then
  python3 make_dmg.py "$OUT" "$HERE/out/Chromium-Snow-$REL.dmg" "$B"
else
  echo "no hdiutil (not a Mac): no disk image made" >&2
fi
