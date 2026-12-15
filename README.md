# chromium-legacy-snow

Chromium 124 on **Mac OS X 10.6.8 Snow Leopard** (Intel, 64-bit).

It runs. On a 2011 MacBook Pro with 10.6.8 it starts, browses HTTPS sites (Wikipedia,
Hacker News, andersmuskens.art) and renders modern pages, fonts and images. It runs
multi-process with Chromium's sandbox, pages are drawn and composited on the graphics card
(WebGL included), the tab strip sits in the title bar with the traffic lights as on current
macOS, and the FaceTime camera and the microphone work in web pages.

## How

No source build. The project takes the [Chromium Legacy](https://github.com/blueboxd/chromium-legacy)
release for 10.7 Lion and makes its binaries load on 10.6:

1. **`libsnow.dylib`** (`shim/`) supplies what 10.6 lacks: Mach-O thread-local variables,
   the ARC runtime (including zeroing `__weak`), libc calls such as `strnlen` and
   `arc4random_buf`, CoreText `CTFontDrawGlyphs`, Security and LaunchServices calls, stand-ins
   for CoreMedia/AVFoundation, Lion-era Objective-C methods (backing scale, scroll phases,
   window/screen conversion…), `syscall()` emulation for per-thread `chdir`, cross-process
   fileports, camera capture on QTKit, a CoreAudio fix, the 10.10-style integrated title bar,
   10.7 drag sessions on 10.6's `dragImage:`, and Chromium's Seatbelt sandbox on 10.6's `libsandbox`.
2. **`tools/patch_macho.py`** rewrites each binary's bind tables so the missing symbols resolve
   in `libsnow`, points the CoreMedia/AVFoundation links at it, and lowers version
   requirements 10.6 can't meet.
3. **`tools/fix_gs_tsd.py`** fixes Chromium's inlined thread-specific-data reads
   (`%gs:0x0` on 10.7+ is `%gs:0x60` on 10.6).
4. **`tools/fix_availability.py`** changes four checks in the framework: the tab strip leaves
   room for the traffic lights, Chromium Legacy no longer forces software rendering on old
   systems, and frames reach the window as IOSurfaces (see GPU below).
5. **`tools/fix_angle_cgl.py`** lets ANGLE's OpenGL backend start on 10.6's OpenGL 2.1 and
   fixes a limit it computes wrongly there.
6. **`tools/fix_dragdrop.py`** fixes a crash in Chromium Legacy's drag code (a link dragged over the
   tab strip or toolbar).
7. **`tools/strip_signature.py`** removes the (now broken) code signature from every patched
   binary, so the keychain accepts Chromium as an unsigned app and saved passwords work.
8. **`tools/make_app.py`** assembles the app, sets `LSMinimumSystemVersion` to 10.6 and adds a
   launcher with the flags 10.6 needs.

See `docs/HOW-IT-WORKS.md` for detail and `docs/gap-report.txt` for the measured gap.

## Running

Unpack `Chromium-Snow-124.0.6367.207.1.tar.gz` and open `Chromium.app`. The launcher starts
Chromium with the switches 10.6 needs and logs to `~/Library/Logs/ChromiumSnow.log`.

| Setting | Effect |
|---------|--------|
| `CHROMIUM_SNOW_FLAGS="--no-sandbox"` | run without the sandbox |
| `CHROMIUM_SNOW_FLAGS="--single-process"` | everything in one process |
| `SNOW_SANDBOX_AUDIO=1` | sandbox the audio service as well (see below) |
| `SNOW_CLASSIC_TITLEBAR=1` | keep the 10.6 title bar above the tab strip |
| `CHROMIUM_SNOW_GPU=0`, or `defaults write org.chromium.Chromium SnowGPU -bool NO` | composite in software (see GPU below) |
| `CHROMIUM_SNOW_YT_VP9=1` | don't ask YouTube for H.264 |

**GPU.** Pages are rasterized and composited on the graphics card through ANGLE's OpenGL
backend, on 10.6's OpenGL 2.1. Measured on a 2011 MacBook Pro (Radeon HD 6750M): the WebGL
Aquarium demo with 500 fish at about 22 frames a second, 720p H.264 video with about 1% of
frames dropped (decoded in software, drawn by the card), GPU process sandboxed. It is the
only graphics card tried so far. What
OpenGL 2.1 can't do: **WebGL 2** (pages that need it, such as current three.js, show
nothing) and hardware video decoding. Software mode (`CHROMIUM_SNOW_GPU=0`, or the
`defaults` line above when you start the app from the Finder) composites on the CPU and
runs WebGL 1 and 2 in SwiftShader, slowly. If the GPU process keeps crashing, Chromium
falls back to software by itself.

**Sandbox on 10.6.** Renderers, GPU, network and utility processes run under Chromium's own
profiles, compiled by 10.6's `libsandbox`. Where 10.6 lacks a filter or operation, libsnow
substitutes one that matches nothing (stricter); where 10.6 can't filter POSIX shared memory
by name or sockets by domain, the rule is allowed unfiltered, as Apple's 10.6 profiles do.
Every substitution is logged (`libsnow: sandbox: ...`). The audio service runs unsandboxed:
on 10.6 CoreAudio loads audio drivers' HAL plug-ins into that process and some (e.g.
Digidesign's) need LaunchServices and the window server. Still experimental: don't rely on it
for banking or anything sensitive.

**Saved passwords.** Passwords and cookies are encrypted with a key Chromium keeps in your
login keychain as "Chromium Safe Storage". Because the app is unsigned, 10.6 may ask once
after an update whether Chromium may use that key: choose Always Allow.

## Building

Any machine with Python 3 and an LLVM release (clang + ld64.lld). No macOS SDK.

```sh
./build.sh /path/to/llvm/bin /path/to/sl-libs
```

`sl-libs` holds copies of the 10.6.8 binaries in `tools/sl-libs.txt` (Apple's, so they are not
in this repo). The script downloads the Chromium Legacy release, builds `libsnow`, patches the
app, checks every import resolves on 10.6, and writes `out/Chromium-Snow-<version>.tar.gz`.

## Known issues

- GPU mode has WebGL 1 only, and has been tried on one graphics card (Radeon HD 6750M).
- No hardware video decoding.
- The audio service is not sandboxed (see above).
- Drag and drop has been tried with synthetic mouse drags on one machine (see `docs/HOW-IT-WORKS.md`);
  dragging bookmarks has not been tried.
- Full-screen mode (10.7) does nothing.

`docs/ROADMAP.md` has the next steps.

## License

BSD 3-Clause (see `LICENSE`), like Chromium. Chromium Legacy and Chromium are their
authors' work under their own licenses; this repository contains none of their code or
binaries, and none of Apple's.
