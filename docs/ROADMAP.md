# Roadmap

## Done
- Gap measured against real 10.6.8 binaries
- libsnow + binary patcher; Chromium 124 starts and browses on 10.6.8
- Multi-process: cross-process fileports (Mach port + Unix socket, SCM_RIGHTS)
- Camera (AVFoundation capture on QTKit) and microphone (CoreAudio global-scope stream fix)
- Integrated title bar: tab strip with the traffic lights, window dragging from the tab strip
- Sandbox: Chromium's Seatbelt profiles on 10.6's libsandbox (audio service excepted)
- GPU: raster, compositing and WebGL 1 on the graphics card (ANGLE on OpenGL 2.1), on by default

## Next
1. **GPU on other cards.** Only the Radeon HD 6750M has been tried: Intel HD 3000 (the same
   MacBook Pro on its integrated card), GeForce 9400M/320M, GMA X3100. Video frames in
   IOSurfaces (`--disable-gpu-memory-buffer-video-frames` avoids them) come out black:
   find out why, it would save a copy per frame.
2. **Audio service sandbox.** A 10.6 profile that tolerates in-process HAL plug-ins, or run
   CoreAudio device I/O in the browser process.
3. **Saved passwords.** "Encryption is not available": look at the keychain path.
4. **Drag and drop** with the 10.6 `dragImage:` API; **full screen** via 10.6 presentation options.
5. **Newer Chromium Legacy builds**: re-run `gap.py` and `objcsel.py` and extend libsnow; the
   offsets in `titlebar.c` (window host vtable) and `fix_availability.py` are per build.
