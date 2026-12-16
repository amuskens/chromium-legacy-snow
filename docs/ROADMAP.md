# Roadmap

## Done
- Gap measured against real 10.6.8 binaries
- libsnow + binary patcher; Chromium 124 starts and browses on 10.6.8
- Multi-process: cross-process fileports (Mach port + Unix socket, SCM_RIGHTS)
- Camera (AVFoundation capture on QTKit) and microphone (CoreAudio global-scope stream fix)
- Integrated title bar: tab strip with the traffic lights, window dragging from the tab strip
- Sandbox: Chromium's Seatbelt profiles on 10.6's libsandbox, audio service included (with the
  LaunchServices lookups in-process HAL plug-ins need)
- GPU: raster, compositing and WebGL 1 on the graphics card (ANGLE on OpenGL 2.1), on by default
- Full screen (windows and HTML5 video) with 10.6 presentation options
- Saved passwords: binaries left unsigned so the keychain accepts Chromium's Safe Storage key
- Chromium 127 (Chromium Legacy build 1303823, the newest): `./build.sh ... 127`; every patch
  site found by symbol + pattern, per-build data in `tools/builds.py`
- Video frames in IOSurfaces (no extra upload): ANGLE exposes GL_EXT_texture_rg on OpenGL 2.1
- Drag and drop: the browser UI's 10.7 drag sessions on 10.6's `dragImage:`, a crash fix for
  links dragged over the tab strip; drags in and out of pages, files from other apps, tab tear-off
- Trackpad: 10.7 scroll phases (inertia, end of scroll), pinch to zoom, two-finger history swipe;
  checked with synthetic events on 124 and 127

## Next
1. **GPU on other cards.** Only the Radeon HD 6750M has been tried. On a two-GPU MacBook Pro
   10.6 always switches to the discrete card for Chromium (HOW-IT-WORKS, GPU 7), so the Intel
   HD 3000 can only be tried with the switch forced (gfxCardStatus); GeForce 9400M/320M and
   GMA X3100 Macs are untried. On a 9400M/320M Mac, hardware H.264 decoding through 10.6's
   VideoDecodeAcceleration may be possible (GPU 8): it would mean VideoToolbox's decompression
   session on top of VDADecoder in libsnow. Video frames in
   IOSurfaces need `GL_ARB_texture_rg` (see HOW-IT-WORKS, GPU 6): check each driver has it,
   or pass `--disable-gpu-memory-buffer-video-frames` where it doesn't.
2. **Audio drivers.** The audio sandbox was tested with the Digidesign driver installed but no
   Digidesign hardware attached; check with an Mbox connected and with other drivers' HAL
   plug-ins (`SNOW_SANDBOX_AUDIO=0` is the fallback).
3. **Drag and drop leftovers**: try bookmark drags, reordering tabs and drags between two browser
   windows by hand; dragging from an `<img>` to the Finder uses Chromium Legacy's file promise and worked,
   but the Pasteboard Manager promise path in libsnow (used by views drags carrying a file) has
   not been exercised.
4. **Newer Chromium Legacy builds.** 1303823 (127.0.6494.0, May 2024) is the newest there is.
   For a new one: add it to `tools/builds.py`, build, read `out/gap-<version>.txt` and
   `objcsel.py`'s output for new imports and selectors, extend libsnow, and record the
   values `make_app.py` reports (`fix_dragdrop.py` prints no "drag and drop" line when its
   pattern is gone). 127 is a trunk snapshot: 124 stays the default build.
5. **127: GPU process restarts.** In one session the GPU process was replaced twice in the first
   two minutes (no crash report, no log line); a second session with the same steps kept one
   GPU process. Find out what ends it.
6. **Trackpad by hand.** Check the gestures on a real trackpad (the synthetic tests can't send
   touches): the two-finger swipe's touch path and overlay arrow, the rubber band at page edges,
   that Exposé/Spaces gestures still work, and a Magic Mouse if one is around.
