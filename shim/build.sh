#!/bin/sh
# Build libsnow.dylib (x86_64, Mac OS X 10.6) with clang + ld64.lld, no macOS SDK needed.
# usage: shim/build.sh <llvm bin dir> <dir with 10.6 system binaries>
set -e
LLVM="$1"; SL="$2"
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$HERE/build"; mkdir -p "$OUT/tbd"
python3 "$HERE/../tools/gen_tbd.py" "$SL" "$OUT/tbd" > "$OUT/tbd.log"
CFLAGS="-target x86_64-apple-macosx10.6 -O2 -fvisibility=hidden -fno-stack-protector -fno-common -Wall -Wno-unused-function"
for f in libc.c tlv.c objc_arc.c frameworks.c fileport.c coreaudio.c titlebar.c sandbox.c; do
  "$LLVM/clang" $CFLAGS -c "$HERE/src/$f" -o "$OUT/${f%.c}.o"
done
"$LLVM/clang" $CFLAGS -x objective-c -fobjc-runtime=macosx-10.6 -fno-objc-arc -fconstant-cfstrings \
  -Wno-objc-root-class -c "$HERE/src/compat.m" -o "$OUT/compat.o"
"$LLVM/clang" $CFLAGS -x objective-c -fobjc-runtime=macosx-10.6 -fno-objc-arc -fconstant-cfstrings \
  -Wno-objc-root-class -Wno-objc-method-access -c "$HERE/src/avcapture.m" -o "$OUT/avcapture.o"
"$LLVM/clang" -target x86_64-apple-macosx10.6 -c "$HERE/src/tlv_x86_64.s" -o "$OUT/tlv_x86_64.o"
"$LLVM/ld64.lld" -arch x86_64 -platform_version macos 10.6 10.6 -dylib \
  -install_name @rpath/libsnow.dylib -current_version 1.0 -compatibility_version 1.0 \
  -o "$OUT/libsnow.dylib" "$OUT"/*.o "$OUT"/tbd/*.tbd
echo "built $OUT/libsnow.dylib"
