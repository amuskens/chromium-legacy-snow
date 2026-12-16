# Security

## The short version

This is **Chromium 124 (or 127) from May 2024, on an operating system Apple stopped patching in
2013.** Neither will get security fixes again. Chromium has had many serious bugs fixed since
these versions, some exploited in the wild, and every one of them is still in this browser.
Mac OS X 10.6's own libraries (fonts, images, audio drivers, the kernel) have years of unfixed
bugs too. Use it to keep an old Mac useful, not for banking, work accounts or anything you
couldn't stand to lose, and keep it off sites you don't trust.

What this project does is make the browser *run* on 10.6 without weakening it further than that.
This page says what it changes, what was checked, and what is weaker than on a supported Mac.

## What we change

No Chromium source is built. The Chromium Legacy release is patched:

- `libsnow.dylib` supplies 10.7+ functions that 10.6 lacks and wraps a few 10.6 ones
  (`docs/HOW-IT-WORKS.md`, section 2).
- Bind tables are rewritten so those symbols resolve in libsnow.
- A few instructions are patched (`fix_*.py`). Each site is found by function symbol and an
  instruction pattern inside it; `make_app.py` stops if a required site is missing.
- Code signatures are removed (see *Signing* below).
- The app gets a launcher script and a small YouTube extension.

## Security-relevant pieces, and how they were checked

Checked on the 2011 MacBook Pro (10.6.8) with 124 and 127, by loading a probe library into every
Chromium process (`DYLD_INSERT_LIBRARIES`) that lists its open descriptors and, once the sandbox
is on, tries to read a file in the home folder, write in `/tmp`, open a TCP connection and look up
Mach services.

**Sandbox.** Renderers, GPU, network, storage, audio and other utility processes run under
Chromium's own Seatbelt profiles, compiled by 10.6's `libsandbox` (`shim/src/sandbox.c`).
Measured: renderers can't read the home folder, write `/tmp`, open network connections or reach
the window server, pasteboard or securityd. The GPU process is sandboxed once GPU initialisation
is done (on the throttled test machine that took longer than 12 s after launch). Where 10.6
differs from current macOS:

- A filter 10.6 doesn't know becomes one that matches nothing. An operation it doesn't know
  is taken out of the allow rules that name it (a rule left with no operation goes), so
  nothing is allowed in its place; an allow rule 10.6 rejects is dropped. These only make a
  profile stricter. The operations concerned are `iokit-open`, `iokit-set-properties`,
  `device-microphone` and `file-issue-extension`: 10.6's sandbox doesn't mediate IOKit at
  all, so any sandboxed process can open any IOKit user client the user may open.
- 10.6 can't filter POSIX shared memory by name (it is one operation without a name filter).
  Rules that name segments are dropped, so renderers and the network and storage services
  can't open any POSIX shared memory (measured: `shm_open` is refused there). The audio
  service keeps an unfiltered rule, for CoreAudio's `AudioIO` segments, so it may open any
  segment of the user; the GPU profile allows all shared memory itself, as upstream. Chromium
  passes its own shared memory as Mach ports, not by name.
- 10.6 can't filter sockets by domain: the network service may create any system socket
  (Chromium: routing and kernel-control sockets).
- Every profile may connect to libsnow's fileport sockets (`/private/tmp/libsnow-fp-*`).
- The audio service may also look up `com.apple.SecurityServer` and
  `com.apple.CoreServices.coreservicesd`, for audio drivers' HAL plug-ins that check in with
  LaunchServices (Chromium's GPU profile allows both already). `SNOW_SANDBOX_AUDIO=0` runs the
  audio service without a sandbox, for a driver that needs more.
- `--no-sandbox` is never passed by the launcher. Only the user's own environment
  (`CHROMIUM_SNOW_FLAGS`, `SNOW_*`) can change any of this; a web page can't.

**Descriptors passed to child processes.** Chromium starts its children with
`POSIX_SPAWN_CLOEXEC_DEFAULT`, so a child gets only the descriptors Chromium names. Chromium
Legacy asks for that flag only on 10.8 and later, 10.6's kernel rejects it, and 10.6 ignores
`O_CLOEXEC`. Before this was fixed every renderer inherited about 80 of the browser's
descriptors, among them the profile's `Login Data`, `History`, `Web Data` (autofill), `Top Sites`,
`Favicons`, `Sessions` and sync databases, which a compromised renderer could have read and
written whatever its sandbox said. Now `fix_availability.py` lets `base::LaunchProcess` ask for the flag and
libsnow emulates it: every descriptor of the parent above 2 is marked close-on-exec when the flag
is set and again just before `posix_spawn`. Measured with 124: renderers went from 76-108 open
descriptors (profile databases included) to 18-19 (standard streams, the resource and ICU files
Chromium hands them, their own pipes and `/dev/urandom`); 127 likewise has no profile file open in
its renderers. A descriptor another browser thread
opens between that sweep and the `posix_spawn` system call can still slip through; 10.6 has no
atomic way to prevent it.

**Randomness.** `getentropy` and `arc4random_buf` (BoringSSL, `base::RandBytes`,
PartitionAlloc, V8 in 127) read `/dev/urandom` (10.6: Yarrow). The descriptor is opened before
any sandbox; it is checked to still be the random device before every read and reopened if not.
There is no fallback to the time, the pid or 10.6's RC4 `arc4random`: `getentropy` fails with
`EIO` (its callers then abort) and `arc4random_buf` aborts. The fileport tokens use the same
source.

**Fileports** (`shim/src/fileport.c`). 10.6's kernel has no fileports, so a descriptor is
passed over a Unix socket `/tmp/libsnow-fp-<uid>-<pid>` after a Mach request returns a one-time
64-bit random token. Both ends check that the peer belongs to the same user (another local user
could otherwise squat the predictable path and hand Chromium descriptors), both ends have time
limits, and the server destroys any message on a fileport that isn't a bare request, so rights
or memory a compromised renderer sends there don't pile up. The browser asks a fileport's owner
from the thread that received it (the IO thread), so a compromised child that sends a port and
never answers stalls that thread: for at most 500 ms, and 50 ms for ten seconds after any such
timeout (measured: 500, then 54-60 ms per fake descriptor; it was 5 s, plus 5 s more on the
socket). The real owner answers at once from a dedicated thread.

**Mach messages** (`shim/src/machmsg.c`). Chromium's own sends of large out-of-line data go
through libsnow, which copies the data into fresh pages before the send. It only reads the
sender's own message; the receiving side is unchanged, so messages from a compromised process
are parsed by Chromium as usual.

**TLS.** Certificates are verified by Chromium's own verifier and the Chrome Root Store
built into the release, not by 10.6's keychain roots (Let's Encrypt sites work although 10.6
has no ISRG root). libsnow replaces no `SecTrust*` function. Measured: expired, wrong-host,
self-signed and untrusted-root badssl.com sites are refused; badssl.com, letsencrypt.org and
Wikipedia load (124; 127 checked with expired, untrusted-root and letsencrypt.org). Safe Browsing
blocks its test page (testsafebrowsing.appspot.com). Site isolation is "Site Per Process", as
upstream; the launcher passes no V8 or site-isolation switches. `SecPolicyCopyProperties` (10.7), which Chromium uses to read user and admin
trust settings, is implemented from 10.6's `SecPolicyGetOID` (it returned NULL before).

**Updater.** There is no updater (after test runs there was no `ChromiumUpdater` folder, launch
agent or privileged helper on the Mac). The release's `UpdaterPrivilegedHelper` (a root helper
Chromium installs through `SMJobBless` for system-wide updates) is not shipped. You update by
downloading a new build.

**Bundled extension** (`extensions/youtube-h264`). No permissions, no background page, no
messaging and no remote code: a content script on YouTube pages that answers "no" to VP9/AV1
and > 30 fps format queries.

**Emoji font.** libsnow registers the bundled emoji font (`Resources/snow-emoji`, made by
`tools/color_emoji.py` from Noto Color Emoji and Noto Emoji, each from a pinned commit and
SHA-256 checked by `build.sh`) for each process except the GPU process, before any sandbox, and
maps its bitmap file read-only. Both are files of the app bundle: the font is parsed by 10.6's
font code like the system fonts are, and the PNGs are decoded with 10.6's ImageIO in the
process that draws them (sandboxed renderers too). Web content only picks which of these
bitmaps is drawn; every glyph id and offset is checked against the file. Which font gets
bitmaps is decided by its file URL, or, for the print compositor's copy made from serialized
data, by its `head` table and glyph count matching the bundled file; a web font's data is never
read by libsnow beyond that comparison, and a font that matched by copying ours would only get
our bitmaps. `SNOW_COLOR_EMOJI=0` leaves out the bitmaps and ImageIO.

**GPU readbacks** (`glreadback.c`). 10.6's OpenGL silently drops a `glReadPixels` of an
IOSurface texture in a context that hasn't used the surface's current contents, with no GL
error, so Chromium reported success and used whatever its buffer held. Printing a `<canvas>`
in GPU mode put that memory in the PDF (stale glyphs and vertex data from the renderer's
transfer buffer). The same read can serve `toDataURL` of an accelerated canvas, which returns
the pixels to the page's script: in the test it returned a near-empty image before the fix
(946 bytes of data URL, 3078 after). The memory is the same renderer's, so no cross-site leak
was shown, but uninitialised memory must not reach a page or a printout. libsnow's `glReadPixels` for ANGLE now makes the read work (a one-pixel read and
a flush first) and zero-fills the destination beforehand when its size is certain, so a read
that is still dropped yields transparent pixels. Upstream Chromium also ignores readback
*failures* (`kDisableErrorHandlingForReadback`, on by default; crbug.com/40058879): when the GPU
process dies during a readback, `getImageData` can return uninitialised memory (seen once on the
test Mac, after a debugging build crashed the GPU process). That is unchanged here, as upstream.

**Trackpad swipes** (`gestures.m`). The 10.7 swipe tracker is emulated with a short nested
event loop that only takes scroll and gesture events. Chromium's tasks run during it, so the
handler block is copied for the duration (as AppKit does), keeping what it captured alive if
the page closes its tab meanwhile.

**Component updates.** The component updater works here: on a fresh profile CRLSet,
PKI Metadata (Certificate Transparency log list), Safety Tips, Subresource Filter rules and
others are fetched from Google's update service within minutes (CRLSet 10995 on 2026-12-16).

**Signing.** Chromium Legacy releases are ad-hoc signed (no publisher identity), and our patches
break those signatures anyway, so `strip_signature.py` removes them; an unsigned app is what 10.6
lets add its "Chromium Safe Storage" keychain item. The keychain then recognises Chromium by its
path and executable, so it may ask once after an update ("Always Allow").

**Build inputs.** `build.sh` downloads the Chromium Legacy release over HTTPS and refuses it
unless its SHA-256 matches `tools/builds.py`, and the emoji fonts and their licences likewise.
`package.py` and `make_dmg.py` write a `.sha256` next to the archive and the disk image; with
`SOURCE_DATE_EPOCH` set, packaging the same app twice gives the same archive (the disk image's
contents are the same too, but hdiutil writes its own dates and UUIDs into it). The 10.6
libraries in `sl-libs` are only linked against, never shipped: `verify_app.py` fails the build
if the app contains a copy of one.

**Logging.** The launcher logs to `~/Library/Logs/ChromiumSnow.log`, readable by you only.

## Weaker than Chromium on a supported Mac

- **Unpatched Chromium and 10.6** (see the top).
- **An old HSTS preload list.** Chromium ignores its built-in list once the build is 70 days
  old (`IsBuildTimely`). `fix_hsts.py` removes that check from the HSTS lookup only, so the
  May 2024 list is used: on a fresh profile `http://github.com/` gets an internal 307 to https
  before any request, and net-internals shows `github.com`, `paypal.com` and the `.app` TLD as
  preloaded. Sites preloaded since then aren't on it. Static key pins stay off (their own
  check is untouched; unbranded Chromium doesn't enable them anyway). Still turn on
  Settings > Privacy and security > Security > *Always use secure connections*.
- **Certificate Transparency** is not enforced: unbranded Chromium doesn't enforce it, although
  the log list arrives through the component updater.
- **Revocation**: Chromium's CRLSet is fetched and used as upstream, with no online
  OCSP/CRL checks (as upstream). revoked.badssl.com still loads with the current CRLSet
  (CRLSets only cover a selection of revocations).
- **GPU mode** (the default) gives web pages WebGL on 10.6's OpenGL 2.1 drivers, with Chromium's
  GPU blocklist turned off (`--ignore-gpu-blocklist`): it knows nothing this old. The drivers are
  2011 code reachable from any page; the GPU process is sandboxed. It stays the default because
  without it video and scrolling are too slow to use on these Macs. `CHROMIUM_SNOW_GPU=0` uses
  SwiftShader instead.
- **Web fonts** are parsed by 10.6's font code (after Chromium's OpenType sanitizer, in the
  sandboxed renderer).
- **Sandbox details** listed above (shared memory and socket filters, audio lookups).
- **Weak references** (`objc_arc.c`) are cleared when `dealloc` starts, as in the real runtime,
  for the first 256 classes that get weak references; for later classes, and CF-bridged ones,
  at the end of `dealloc`. Between an object's last `release` and the start of its `dealloc`
  another thread can still load it.

## Reporting

This is a hobby project; there is no security team. Please report problems privately to the
repository owner rather than in a public issue.
