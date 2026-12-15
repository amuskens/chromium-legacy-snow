# chromium-legacy-snow

Chromium 124 on **Mac OS X 10.6.8 Snow Leopard** (Intel, 64-bit).

It runs. On a 2011 MacBook Pro with 10.6.8 it starts, browses HTTPS sites (Wikipedia,
Hacker News, andersmuskens.art) and renders modern pages, fonts and images.

## How

No source build. The project takes the [Chromium Legacy](https://github.com/blueboxd/chromium-legacy)
release for 10.7 Lion and makes its binaries load on 10.6:

1. **`libsnow.dylib`** (`shim/`) supplies what 10.6 lacks: Mach-O thread-local variables,
   the ARC runtime (including zeroing `__weak`), libc calls such as `strnlen` and
   `arc4random_buf`, CoreText `CTFontDrawGlyphs`, Security and LaunchServices calls, stand-ins
   for CoreMedia/AVFoundation, Lion-era Objective-C methods (backing scale, scroll phases,
   window/screen conversion…), `syscall()` emulation for per-thread `chdir`, and in-process
   fileports.
2. **`tools/patch_macho.py`** rewrites each binary's bind tables so the missing symbols resolve
   in `libsnow`, points the CoreMedia/AVFoundation links at it, and lowers version
   requirements 10.6 can't meet.
3. **`tools/fix_gs_tsd.py`** fixes Chromium's inlined thread-specific-data reads
   (`%gs:0x0` on 10.7+ is `%gs:0x60` on 10.6).
4. **`tools/make_app.py`** assembles the app, sets `LSMinimumSystemVersion` to 10.6 and adds a
   launcher with the flags 10.6 needs.

See `docs/HOW-IT-WORKS.md` for detail and `docs/gap-report.txt` for the measured gap.

## Running

Unpack `Chromium-Snow-124.0.6367.207.1.tar.gz` and open `Chromium.app`. The launcher starts
Chromium with:

| Flag | Why |
|------|-----|
| `--single-process` | 10.6's kernel has no fileports, which Mojo uses to pass files between processes. `libsnow` emulates them within one process. |
| `--no-sandbox` | 10.6 can't load Chromium's sandbox profiles. |
| `--disable-gpu` | 10.6 only has OpenGL 2.1; pages are composited in software. |

Logs go to `~/Library/Logs/ChromiumSnow.log`. Extra flags: set `CHROMIUM_SNOW_FLAGS`.

**This is an experimental build: no sandbox, no site isolation, everything in one process.
Don't use it for banking or anything sensitive.**

## Building

Any machine with Python 3 and an LLVM release (clang + ld64.lld). No macOS SDK.

```sh
./build.sh /path/to/llvm/bin /path/to/sl-libs
```

`sl-libs` holds copies of the 10.6.8 binaries in `tools/sl-libs.txt` (Apple's, so they are not
in this repo). The script downloads the Chromium Legacy release, builds `libsnow`, patches the
app, checks every import resolves on 10.6, and writes `out/Chromium-Snow-<version>.tar.gz`.

## Known issues

- Single process only (see above). A crash in any tab takes the browser down.
- No sandbox; no GPU acceleration; no camera/microphone capture; no hardware video decoding.
- Drag-and-drop of tabs/links (`NSDraggingSession` is 10.7) does nothing.
- Full-screen mode (10.7) does nothing.
- "Encryption is not available" for saved passwords (keychain access to investigate).

`docs/ROADMAP.md` has the next steps.
