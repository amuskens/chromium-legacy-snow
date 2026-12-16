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
# Output: out/Chromium-Snow-<version>/Chromium.app and out/Chromium-Snow-<version>.tar.gz
set -e
LLVM="$1"; SL="$2"
[ -x "$LLVM/clang" ] && [ -d "$SL" ] || { sed -n '2,12p' "$0"; exit 1; }
HERE="$(cd "$(dirname "$0")" && pwd)"
B="$(python3 "$HERE/tools/builds.py" "${3:-124}" name)"      # release name = vendor folder
URL="$(python3 "$HERE/tools/builds.py" "$B" url)"
SHA="$(python3 "$HERE/tools/builds.py" "$B" sha256)"   # pinned: assets can be replaced
VER="$(python3 "$HERE/tools/builds.py" "$B" out)"           # name of the output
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

# Noto Emoji (monochrome, SIL OFL 1.1): 10.6 has no emoji font. Pinned to a google/fonts commit.
EMOJI="$VENDOR/noto-emoji"
FONTS=https://raw.githubusercontent.com/google/fonts/b979dba422e445492b0eb9951ac52ee0b4d648c3/ofl/notoemoji
if [ ! -f "$EMOJI/NotoEmoji.ttf" ]; then
  mkdir -p "$EMOJI"
  curl -fL --proto '=https' --tlsv1.2 "$FONTS/NotoEmoji%5Bwght%5D.ttf" -o "$EMOJI/NotoEmoji.ttf.part"
  curl -fL --proto '=https' --tlsv1.2 "$FONTS/OFL.txt" -o "$EMOJI/OFL.txt"
  echo "de6c18832938afc99caf132b39d6a30a19bac7f2e812e28db2535b4608d27551  $EMOJI/NotoEmoji.ttf.part" \
    | shasum -a 256 -c - >/dev/null || { echo "Noto Emoji download does not match its checksum" >&2; exit 1; }
  mv "$EMOJI/NotoEmoji.ttf.part" "$EMOJI/NotoEmoji.ttf"
fi

sh "$HERE/shim/build.sh" "$LLVM" "$SL"
mkdir -p "$HERE/out"

cd "$HERE/tools"
python3 gap.py "$VENDOR/$B/Chromium.app/Contents" "$SL" --json "$HERE/out/gap-$VER.json" > "$HERE/out/gap-$VER.txt"
OUT="$HERE/out/Chromium-Snow-$VER"
python3 make_app.py "$VENDOR/$B/Chromium.app" "$OUT" "$HERE/shim/build/libsnow.dylib" "$SL" "$HERE/out/gap-$VER.json" "$B" "$EMOJI"
python3 verify_app.py "$OUT/Chromium.app" "$SL"
python3 package.py "$OUT" "$HERE/out/Chromium-Snow-$VER.tar.gz"
