#!/bin/sh
# Build libsnow.dylib (x86_64, Mac OS X 10.6) with clang + ld64.lld, no macOS SDK needed.
# usage: shim/build.sh <llvm bin dir> <dir with 10.6 system binaries>
set -e
LLVM="$1"; SL="$2"
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$HERE/build"; mkdir -p "$OUT/tbd"
python3 "$HERE/../tools/gen_tbd.py" "$SL" "$OUT/tbd" > "$OUT/tbd.log"
CFLAGS="-target x86_64-apple-macosx10.6 -O2 -fvisibility=hidden -fno-stack-protector -fno-common -Wall -Wno-unused-function"
for f in libc.c tlv.c objc_arc.c frameworks.c emoji.c fileport.c machmsg.c coreaudio.c titlebar.c sandbox.c glreadback.c; do
  "$LLVM/clang" $CFLAGS -c "$HERE/src/$f" -o "$OUT/${f%.c}.o"
done
"$LLVM/clang" $CFLAGS -x objective-c -fobjc-runtime=macosx-10.6 -fno-objc-arc -fconstant-cfstrings \
  -Wno-objc-root-class -c "$HERE/src/compat.m" -o "$OUT/compat.o"
"$LLVM/clang" $CFLAGS -x objective-c -fobjc-runtime=macosx-10.6 -fno-objc-arc -fconstant-cfstrings \
  -Wno-objc-root-class -Wno-objc-method-access -c "$HERE/src/avcapture.m" -o "$OUT/avcapture.o"
"$LLVM/clang" $CFLAGS -x objective-c -fobjc-runtime=macosx-10.6 -fno-objc-arc -fconstant-cfstrings \
  -Wno-objc-root-class -Wno-objc-method-access -c "$HERE/src/dragging.m" -o "$OUT/dragging.o"
"$LLVM/clang" $CFLAGS -x objective-c -fobjc-runtime=macosx-10.6 -fno-objc-arc -fconstant-cfstrings \
  -Wno-objc-root-class -Wno-objc-method-access -c "$HERE/src/gestures.m" -o "$OUT/gestures.o"
"$LLVM/clang" -target x86_64-apple-macosx10.6 -c "$HERE/src/tlv_x86_64.s" -o "$OUT/tlv_x86_64.o"
# lld writes its output through mmap; on an exFAT volume the file can read back as zeros.
# Link in the system temp dir and copy the result.
TMP="$(mktemp -d)"
"$LLVM/ld64.lld" -arch x86_64 -platform_version macos 10.6 10.6 -dylib \
  -install_name @rpath/libsnow.dylib -current_version 1.0 -compatibility_version 1.0 \
  -o "$TMP/libsnow.dylib" "$OUT"/*.o "$OUT"/tbd/*.tbd
cp "$TMP/libsnow.dylib" "$OUT/libsnow.dylib"
cmp -s "$TMP/libsnow.dylib" "$OUT/libsnow.dylib" || { echo "libsnow.dylib did not copy intact" >&2; exit 1; }
rm -rf "$TMP"
echo "built $OUT/libsnow.dylib"
