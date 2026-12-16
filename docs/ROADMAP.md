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
- Silent GPU process restarts under load (124 and 127): Mojo's large messages reached the GPU
  process corrupted (10.6 copy-on-write of out-of-line message data), its browser channel
  closed and it exited with code 0; libsnow's `mach_msg` now sends that data in private pages
- Emoji (black and white): Noto Emoji bundled and registered per process, "Apple Color Emoji"
  mapped to it for the browser UI, made static so printing works
- Colour emoji: Noto Color Emoji's bitmaps drawn by libsnow's `CTFontDrawGlyphs` for a font that
  reports `kCTFontColorGlyphsTrait`, with Noto Emoji's outlines for everything else that draws
  it; in pages, canvas, tab titles, the omnibox and PDFs, in 124 and 127
- Printing canvases in GPU mode (124 and 127): 10.6's OpenGL dropped the readback of an
  IOSurface another context drew, and the printout showed stale memory; libsnow's
  `glReadPixels` for ANGLE primes the read and zero-fills the destination (`glreadback.c`)
- Web notifications: Chromium's message-center pop-ups (`SystemNotifications` off)
- Checked as working without changes: screen sharing (`getDisplayMedia`: screen, window, tab) in
  a WebRTC call, print preview, Save as PDF and the system print dialog
- Trackpad: 10.7 scroll phases (inertia, end of scroll), pinch to zoom, two-finger history swipe;
  checked with synthetic events on 124 and 127
- Release packaging: a disk image for 10.6 (HFS+, UDZO) next to the `.tar.gz`, credits and
  licences in the app and the download (`CREDITS.txt`), versions `<build>-snow<N>` from the
  `VERSION` file, a release checklist (`docs/RELEASING.md`)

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
3. **Drag and drop by hand.** Every case in HOW-IT-WORKS (*Drag and drop*) passed with synthetic
   drags in 124 and 127; try them with a real mouse and trackpad, on a machine that isn't
   throttled. libsnow's lazy path for Pasteboard Manager file promises is not reached by either
   build (see there): exercise it if a newer build's views drags ever carry file contents.
4. **Newer Chromium Legacy builds.** 1303823 (127.0.6494.0, May 2024) is the newest there is.
   For a new one: add it to `tools/builds.py`, build, read `out/gap-<version>.txt` and
   `objcsel.py`'s output for new imports and selectors, extend libsnow, and record the
   values `make_app.py` reports (`fix_dragdrop.py` prints no "drag and drop" line when its
   pattern is gone). 127 is a trunk snapshot: 124 stays the default build.
5. **Colour emoji in native menus.** History, Bookmarks, Window and Dock menu items are drawn
   by AppKit (Carbon menus on 10.6), whose text drawing never calls `CTFontDrawGlyphs`, so their
   emoji are the font's black-and-white outlines. What does work on 10.6 (PyObjC test): an
   `attributedTitle` with an `NSTextAttachment` image draws the image in colour, and the text
   still turns white when the item is highlighted. Doing that for Chromium means replacing emoji
   in titles with images: segmenting emoji sequences (ZWJ, skin tones, flags) without HarfBuzz,
   rendering each with libsnow's bitmaps at the menu font's size, and hooking where titles are set
   (`HistoryMenuBridge`, `BookmarkMenuBridge`; AppKit itself for the Window and Dock menus). The
   title AppKit then reports contains U+FFFC for each image, which VoiceOver reads as
   "attachment" and type-to-select can't match. Not done: the risk to every menu's accessibility
   outweighs colour in a few titles.
6. **By hand**: answer a notification permission prompt and use a pop-up's settings button;
   pick a source in the screen-sharing picker; insert a character from the Character Viewer
   into a page; print to a real printer; colour emoji in print preview's own preview pane, in a
   printed page with emoji, and in text typed into the omnibox and pages (the checks set text
   through DevTools and URLs).
7. **Faster malloc.** Chromium Legacy can't use PartitionAlloc as malloc (not compiled in), and
   a per-thread cache in front of 10.6's szone made malloc faster but video slower, with one
   heap abort (HOW-IT-WORKS, GPU 8). Before trying again: find why renderer CPU per frame rose
   (e.g. `sample` both builds at equal frame rates, check cache-line and page locality, thread
   exits), and reproduce or rule out the szone checksum abort with `MallocCheckHeap*`-style
   checks; a replacement zone with its own regions (fast ownership checks in `free`) is the other
   design.
8. **Trackpad by hand.** Check the gestures on a real trackpad (the synthetic tests can't send
   touches): the two-finger swipe's touch path and overlay arrow, the rubber band at page edges,
   that Exposé/Spaces gestures still work, and a Magic Mouse if one is around.
