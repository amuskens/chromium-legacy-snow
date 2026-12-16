#!/bin/sh
# gt.sh start <124|127> <new|orig> | stop: a test browser on DevTools port 9332, on the 10.6 Mac.
# Trackpad tests (docs/HOW-IT-WORKS.md, Trackpad). Layout on the test Mac:
#   $K/<124|127>/Chromium.app   builds with the libsnow under test; $K/gestures.html the test page
#   $W/gt.py, gt.sh, cdp_lib.py (a Python 2.6 DevTools client), spinject.dylib
#   $W/libsnow-orig.dylib       the libsnow to compare with ("orig": a hard-link copy of the app)
# Then: sh gt.sh start 124 new; python gt.py 9332 $(cat $W/pid) scroll momentum pinch ...; sh gt.sh stop
# spinject.dylib (test only), built like libsnow, with L = the LLVM bin dir and SH = shim/ after ./build.sh:
#   $L/clang -target x86_64-apple-macosx10.6 -O2 -fno-stack-protector -I"$SH/src" -c spinject.c -o spinject.o
#   $L/ld64.lld -arch x86_64 -platform_version macos 10.6 10.6 -dylib -install_name /tmp/spinject.dylib \
#     -o spinject.dylib spinject.o "$SH"/build/tbd/{libobjc,AppKit,libSystem,Foundation,CoreFoundation}.tbd
# Events go to the test browser only, but it must be the frontmost application while gt.py runs.
K=~/Desktop/CDB/agent-gestures; W=/tmp/snow-gestures-work
case $1 in
start)
  V=$2; VAR=$3
  if [ "$VAR" = orig ]; then
    APP=/tmp/snow-gestures-orig-$V/Chromium.app
    if [ ! -d $APP ]; then
      mkdir -p /tmp/snow-gestures-orig-$V && (cd $K/$V && pax -rwl Chromium.app /tmp/snow-gestures-orig-$V/)
      L=$(echo $APP/Contents/Frameworks/Chromium\ Framework.framework/Versions/1*/Libraries)
      rm "$L/libsnow.dylib" && cp $W/libsnow-orig.dylib "$L/libsnow.dylib"
    fi
  else
    APP=$K/$V/Chromium.app
  fi
  X=""; [ $V = 127 ] && X=--use-mock-keychain
  rm -rf /tmp/snow-gestures-prof-$V-$VAR
  SNOW_GESTURE_LOG=1 DYLD_INSERT_LIBRARIES=$W/spinject.dylib \
  "$APP/Contents/MacOS/Chromium" --use-gl=angle --use-angle=gl --ignore-gpu-blocklist \
     --load-extension="$APP/Contents/Resources/snow-youtube-h264" --enable-logging=stderr --v=0 \
     --user-data-dir=/tmp/snow-gestures-prof-$V-$VAR --remote-debugging-port=9332 --no-first-run \
     --no-default-browser-check $X "file://$K/gestures.html" > $W/chromium-$V-$VAR.log 2>&1 &
  echo $! > $W/pid; echo "started pid $(cat $W/pid) ($APP)";;
stop)
  PID=$(cat $W/pid); kill $PID
  for i in 1 2 3 4 5 6 7 8 9 10; do ps -p $PID > /dev/null || break; python -c 'import time; time.sleep(1)'; done
  ps -p $PID > /dev/null && { echo "still running, killing"; kill -9 $PID; }
  echo stopped;;
esac
