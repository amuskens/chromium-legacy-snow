# Roadmap

## Done
- Gap measured against real 10.6.8 binaries
- libsnow + binary patcher; Chromium 124 starts and browses on 10.6.8
- Multi-process: cross-process fileports (Mach port + Unix socket, SCM_RIGHTS)
- Camera (AVFoundation capture on QTKit) and microphone (CoreAudio global-scope stream fix)
- Integrated title bar: tab strip with the traffic lights, window dragging from the tab strip
- Sandbox: Chromium's Seatbelt profiles on 10.6's libsandbox (audio service excepted)
- GPU: raster, compositing and WebGL 1 on the graphics card (ANGLE on OpenGL 2.1), on by default
- Full screen (windows and HTML5 video) with 10.6 presentation options
- Saved passwords: binaries left unsigned so the keychain accepts Chromium's Safe Storage key
- Drag and drop: the browser UI's 10.7 drag sessions on 10.6's `dragImage:`, a crash fix for
  links dragged over the tab strip; drags in and out of pages, files from other apps, tab tear-off

## Next
1. **GPU on other cards.** Only the Radeon HD 6750M has been tried: Intel HD 3000 (the same
   MacBook Pro on its integrated card), GeForce 9400M/320M, GMA X3100. Video frames in
   IOSurfaces (`--disable-gpu-memory-buffer-video-frames` avoids them) come out black:
   find out why, it would save a copy per frame.
2. **Audio service sandbox.** A 10.6 profile that tolerates in-process HAL plug-ins, or run
   CoreAudio device I/O in the browser process.
3. **Drag and drop leftovers**: try bookmark drags, reordering tabs and drags between two browser
   windows by hand; dragging from an `<img>` to the Finder uses Chromium Legacy's file promise and worked,
   but the Pasteboard Manager promise path in libsnow (used by views drags carrying a file) has
   not been exercised.
4. **Newer Chromium Legacy builds**: re-run `gap.py` and `objcsel.py` and extend libsnow; the
   offsets in `titlebar.c` (window host vtable) and `fix_availability.py` are per build;
   `fix_dragdrop.py` patches nothing (and `make_app.py` prints no "drag and drop" line) when its
   instruction pattern is gone.
