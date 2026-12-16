# Chromium for Mac OS X 10.6 Snow Leopard

A modern web browser for Intel Macs running **Mac OS X 10.6.8**: Chromium 124 (May 2024),
patched to run on Snow Leopard, with graphics-card acceleration, the sandbox, video, colour
emoji and trackpad gestures.

## Download

**[⬇ Download Chromium Snow 124 (.dmg, 185 MB)](https://github.com/amuskens/chromium-legacy-snow/releases/latest/download/Chromium-Snow-124.0.6367.207.1-snow2.dmg)** — recommended

- [Chromium Snow 127 (experimental)](https://github.com/amuskens/chromium-legacy-snow/releases/download/v127.0.6494.0-snow2/Chromium-Snow-127.0.6494.0-snow2.dmg): a newer 2024 trunk snapshot; installed web apps don't open in it.
- [All releases](https://github.com/amuskens/chromium-legacy-snow/releases), with release notes,
  `.tar.gz` versions and `.sha256` checksums.

**Needs:** an Intel Mac with a 64-bit processor (Core 2 Duo or later) and Mac OS X 10.6.8.
Safari on 10.6 can no longer open most HTTPS sites, GitHub included: download the image on
another computer and copy it over, or use any browser on the Mac that still can.

## Install

1. Open the `.dmg`.
2. Drag **Chromium** onto the **Applications** folder in the window.
3. Open Chromium from Applications. If 10.6 asks whether to open an application downloaded
   from the Internet, choose Open.
4. The first time, 10.6 may ask whether Chromium may use "Chromium Safe Storage" in your
   keychain (where it keeps the key for saved passwords): choose **Always Allow**.

To check the download: `shasum -a 256 -c Chromium-Snow-124.0.6367.207.1-snow2.dmg.sha256` in
Terminal, with the `.sha256` file from the release page next to the image. To update, drag the
new Chromium over the old one; your profile, bookmarks and passwords stay.

## What works

Tested on a 2011 MacBook Pro (Radeon HD 6750M) with 10.6.8:

- Modern HTTPS sites, with Chromium's own certificate checks and its HSTS list
- Multi-process browsing with Chromium's sandbox
- Pages and WebGL 1 drawn on the graphics card
- Video and audio (H.264; YouTube is asked for H.264 at up to 30 frames a second)
- Video calls with the FaceTime camera and microphone, and screen sharing
- Colour emoji in pages, tabs, the address bar and PDFs
- Trackpad: scrolling with inertia, pinch to zoom, two- and three-finger swipe back and forward
- Tabs in the title bar as on current macOS, full screen, drag and drop
- Web notifications (Chromium's own pop-ups), print preview and Save as PDF

Not possible on 10.6: WebGL 2, hardware video decoding, colour emoji in menus. See
[Known issues](#known-issues).

## Security

**This is Chromium from May 2024 on an operating system Apple stopped patching in 2013.**
Neither gets security fixes any more, and every Chromium bug fixed since then (some exploited
in the wild) is still in it. Use it to keep an old Mac useful, not for banking, work accounts or
anything you couldn't stand to lose. [docs/SECURITY.md](docs/SECURITY.md) says what this project
changes and what is weaker than on a supported Mac. Do turn on Settings > Privacy and security >
Security > *Always use secure connections*.

## Versions

Versions are `<Chromium Legacy version>-snow<N>` (`docs/RELEASING.md`); the Finder's Get Info,
chrome://version (`--snow-version=` in the command line) and the log show which one you have.
Each release has a `.dmg` and a `.tar.gz` (the same app, for unpacking with `tar`), each with
a `.sha256`. Releases up to snow1 were `.tar.gz` only, named without the `-snow<N>`.

## Settings

The launcher starts
Chromium with the switches 10.6 needs and logs to `~/Library/Logs/ChromiumSnow.log`.

| Setting | Effect |
|---------|--------|
| `CHROMIUM_SNOW_FLAGS="--no-sandbox"` | run without the sandbox |
| `CHROMIUM_SNOW_FLAGS="--single-process"` | everything in one process |
| `SNOW_SANDBOX_AUDIO=0` | run the audio service unsandboxed (see below) |
| `SNOW_CLASSIC_TITLEBAR=1` | keep the 10.6 title bar above the tab strip |
| `CHROMIUM_SNOW_GPU=0`, or `defaults write org.chromium.Chromium SnowGPU -bool NO` | composite in software (see GPU below) |
| `CHROMIUM_SNOW_YT_VP9=1` | leave YouTube's format choice alone (by default a bundled extension asks for H.264 at 30 frames a second at most) |
| `SNOW_COLOR_EMOJI=0` | emoji in black and white (the bundled font's outlines, not its colour bitmaps) |
| `SNOW_EMOJI_FONT=0` | don't register the bundled emoji font at all (emoji show as boxes) |
| `SNOW_GL_READBACK_FIX=0` | turn off the GPU readback workaround (diagnosis only: printed canvases then show stale memory) |

**GPU.** Pages are rasterized and composited on the graphics card through ANGLE's OpenGL
backend, on 10.6's OpenGL 2.1. Measured on a 2011 MacBook Pro (Radeon HD 6750M): the WebGL
Aquarium demo with 500 fish at about 22 frames a second, 720p H.264 video with about 1% of
frames dropped (decoded in software, handed to the card in IOSurfaces), GPU process sandboxed. It is the
only graphics card tried so far. What
OpenGL 2.1 can't do: **WebGL 2** (pages that need it, such as current three.js, show
nothing) and hardware video decoding. Software mode (`CHROMIUM_SNOW_GPU=0`, or the
`defaults` line above when you start the app from the Finder) composites on the CPU and
runs WebGL 1 and 2 in SwiftShader, slowly. If the GPU process keeps crashing, Chromium
falls back to software by itself. GPU mode means web pages reach 10.6's 2011 OpenGL drivers
through WebGL (with Chromium's GPU blocklist turned off, since it knows nothing this old); the
GPU process is sandboxed. If you'd rather not take that risk, use software mode.

**Sandbox on 10.6.** Renderers, GPU, network and utility processes run under Chromium's own
profiles, compiled by 10.6's `libsandbox`. Where 10.6 lacks a filter or operation, libsnow
leaves out what it would allow (stricter); where 10.6 can't filter POSIX shared memory by name,
the rule is dropped (only the audio service keeps it, unfiltered), and the network service's
socket-domain filter goes (any system socket).
Every substitution is logged (`libsnow: sandbox: ...`). The audio service is sandboxed too.
On 10.6 CoreAudio loads audio drivers' HAL plug-ins into that process, and some check in with
LaunchServices there (Digidesign's driver aborts the process if it can't), so its profile
also lets it reach securityd and coreservicesd; window server access stays denied. If another
driver needs more, `SNOW_SANDBOX_AUDIO=0` runs the audio service unsandboxed. Child processes
get only the descriptors Chromium hands them (10.6 has no `POSIX_SPAWN_CLOEXEC_DEFAULT`; libsnow
emulates it). Still experimental: don't rely on it for banking or anything sensitive.

**Turn on HTTPS-only.** Chromium's built-in list of sites that must always use HTTPS (HSTS
preload) is applied, but it is from May 2024, and other sites' first visit can still be kept
on plain HTTP by a network attacker. Turn on Settings > Privacy and security > Security > *Always use secure connections*. See
`docs/SECURITY.md`.

**Saved passwords.** Passwords and cookies are encrypted with a key Chromium keeps in your
login keychain as "Chromium Safe Storage". Because the app is unsigned, 10.6 may ask once
after an update whether Chromium may use that key: choose Always Allow.

## How it works

No source build. The project takes the [Chromium Legacy](https://github.com/blueboxd/chromium-legacy)
release for 10.7 Lion and makes its binaries load on 10.6:

1. **`libsnow.dylib`** (`shim/`) supplies what 10.6 lacks: Mach-O thread-local variables,
   the ARC runtime (including zeroing `__weak`), libc calls such as `strnlen` and
   `arc4random_buf`, CoreText `CTFontDrawGlyphs`, Security and LaunchServices calls, stand-ins
   for CoreMedia/AVFoundation, Lion-era Objective-C methods (backing scale,
   window/screen conversion…), 10.7 scroll phases and trackpad gestures, `syscall()` emulation for per-thread `chdir`, cross-process
   fileports, camera capture on QTKit, a CoreAudio fix, the 10.10-style integrated title bar,
   10.7 drag sessions on 10.6's `dragImage:`, Chromium's Seatbelt sandbox on 10.6's `libsandbox`,
   and colour emoji: an emoji font registered in every process (10.6 has none), whose colour
   bitmaps libsnow draws itself (10.6's CoreText draws no colour glyphs).
2. **`tools/patch_macho.py`** rewrites each binary's bind tables so the missing symbols resolve
   in `libsnow`, points the CoreMedia/AVFoundation links at it, and lowers version
   requirements 10.6 can't meet.
3. **`tools/fix_gs_tsd.py`** fixes Chromium's inlined thread-specific-data reads
   (`%gs:0x0` on 10.7+ is `%gs:0x60` on 10.6).
4. **`tools/fix_availability.py`** changes five checks in the framework: the tab strip leaves
   room for the traffic lights, Chromium Legacy no longer forces software rendering on old
   systems, child processes get only the file descriptors meant for them, and frames reach the
   window as IOSurfaces (see GPU below).
5. **`tools/fix_angle_cgl.py`** lets ANGLE's OpenGL backend start on 10.6's OpenGL 2.1 and
   fixes a limit it computes wrongly there.
6. **`tools/fix_dragdrop.py`** fixes a crash in Chromium Legacy's drag code (a link dragged over the
   tab strip or toolbar).
7. **`tools/fix_hsts.py`** turns Chromium's HSTS preload list back on (Chromium ignores it once a
   build is 70 days old): `http://` to a preloaded site such as github.com goes to `https://`.
8. **`tools/fix_features.py`** turns off one Chromium feature by default: `SystemNotifications`
   (10.6 has no notification center, so notifications were reported shown and never appeared;
   Chromium's own pop-ups are used instead).
9. **`tools/strip_signature.py`** removes the (now broken) code signature from every patched
   binary, so the keychain accepts Chromium as an unsigned app and saved passwords work.
10. **`tools/make_app.py`** assembles the app, adds the emoji font and its bitmaps (made from
   Noto Color Emoji and Noto Emoji by `tools/color_emoji.py`), sets `LSMinimumSystemVersion` to 10.6 and adds a
   launcher with the flags 10.6 needs.

See `docs/HOW-IT-WORKS.md` for detail and `docs/gap-report.txt` for the measured gap.

## Building

Any machine with Python 3 and an LLVM release (clang + ld64.lld). No macOS SDK.

```sh
./build.sh /path/to/llvm/bin /path/to/sl-libs [124|127]
```

`sl-libs` holds copies of the 10.6.8 binaries in `tools/sl-libs.txt` (Apple's, so they are not
in this repo). The script downloads the Chromium Legacy release (refused unless its SHA-256 is the
one in `tools/builds.py`), builds `libsnow`, patches the app, checks every import resolves on
10.6 (and that none of Apple's libraries ended up in the app), and writes
`out/Chromium-Snow-<version>.tar.gz` and, on a Mac, `out/Chromium-Snow-<version>.dmg` (made with
`hdiutil` by `tools/make_dmg.py`), each with a `.sha256`. `<version>` comes from
`tools/builds.py` and the `VERSION` file. `docs/RELEASING.md` is the release checklist.
`VENDOR=<dir>` keeps the downloaded releases elsewhere than `./vendor`.

The third argument picks the Chromium Legacy build (`tools/builds.py`):

| Build | Chromium | |
|-------|----------|-|
| `124` (default) | 124.0.6367.207, the last stable release for 10.7 | everything above |
| `127` | 127.0.6494.0, build 1303823 of 2024-05-29: the newest Chromium Legacy build (a trunk snapshot of the `master.lion` branch, not a stable branch) | tested on the same MacBook Pro: browsing, multi-process + sandbox, GPU compositing and WebGL 1, H.264 (YouTube too), title bar and dragging, full screen, saved passwords |

Every patch site is found in the binaries by symbol and instruction pattern, so a new build
usually needs only an entry in `tools/builds.py`; `make_app.py` stops if a required site is
missing and warns when one differs from what was recorded for that build.

## Known issues

- Emoji in native menus (History, Bookmarks, the Window and Dock menus) are black and white:
  AppKit draws those with the emoji font's outlines and never reaches libsnow's colour drawing
  (see `docs/ROADMAP.md`). Characters that are text by default (❤ U+2764, ☺ U+263A) are black
  and white unless followed by U+FE0F, as in Chrome on current macOS. The emoji picker is
  10.6's Character Viewer, Edit ▸ Special Characters… (Option-Command-T, not
  Control-Command-Space); its Emoji category only came with 10.7.
- Web notifications are Chromium's own pop-ups in the top-right corner of the screen (10.6 has
  no notification center); they are not kept anywhere after they close. Growl is not used.
- No printers were configured on the test machine: printing to a real printer has not been
  tried (print preview, the system dialog and Save as PDF have).
- GPU mode has WebGL 1 only, and has been tried on one graphics card (Radeon HD 6750M).
- No hardware video decoding: 10.6's decoder API refuses the Radeon HD 6750M and the Intel HD
  3000 (it is only known to work on some NVIDIA cards). Video is decoded in software.
- In full screen the View menu's "Enter Full Screen" item stays disabled (seen with 127);
  leave full screen with Control-Command-F, or Esc for a page's full screen.
- Drag and drop (pages, bookmarks, tabs, two windows, downloads to the Finder) has been tried
  with synthetic mouse drags on one machine, in 124 and 127 (see `docs/HOW-IT-WORKS.md`), not by
  hand.
- Trackpad gestures: scrolling has been checked by hand on a real trackpad; pinch, swipes and
  the other gestures with synthetic events. 10.6 has no smart zoom (two-finger double tap) and
  no "natural" scroll direction. `defaults write org.chromium.Chromium SnowSwipeNavigation
  -bool NO` turns the two-finger swipe off.

`docs/ROADMAP.md` has the next steps.

## License

BSD 3-Clause (see `LICENSE`), like Chromium. Chromium Legacy and Chromium are their
authors' work under their own licenses; this repository contains none of their code or
binaries, and none of Apple's.

The built app contains Chromium (BSD 3-Clause, third-party notices at chrome://credits),
Chromium Legacy's binaries (by blueboxd, published under Chromium's licence), this project's
code, and an emoji font made from Noto Color Emoji and Noto Emoji (SIL Open Font License 1.1).
`CREDITS.txt` has the credits and licence texts; it ships in the app
(`Contents/Resources/CREDITS.txt`) and next to it in the download.
