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

- A filter 10.6 doesn't know becomes one that matches nothing; an operation it doesn't know
  becomes `file-read-metadata`, which every profile already allows everywhere (`common.sb`:
  `(allow file-read-metadata (subpath "/"))`). An allow rule 10.6 rejects is dropped. These only
  make a profile stricter.
- 10.6 can't filter POSIX shared memory by name or sockets by domain, so those filters are
  removed and the rule stays: the network service may open any POSIX shared memory segment of
  the user (Chromium allows two by name), the audio service any segment (Chromium: `AudioIO*`),
  the network service any system socket. This is how Apple's own 10.6 profiles are written.
  Chromium itself passes shared memory as Mach ports, not by name.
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
or memory a compromised renderer sends there don't pile up. A compromised renderer can still make
the browser wait up to 5 s per descriptor it pretends to send, by not answering.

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

**Signing.** Chromium Legacy releases are ad-hoc signed (no publisher identity), and our patches
break those signatures anyway, so `strip_signature.py` removes them; an unsigned app is what 10.6
lets add its "Chromium Safe Storage" keychain item. The keychain then recognises Chromium by its
path and executable, so it may ask once after an update ("Always Allow").

**Build inputs.** `build.sh` downloads the Chromium Legacy release over HTTPS and refuses it
unless its SHA-256 matches `tools/builds.py`. `package.py` writes a `.sha256` next to the
release archive; with `SOURCE_DATE_EPOCH` set, packaging the same app twice gives the same
archive.
The 10.6 libraries in `sl-libs` are only linked against, never shipped.

**Logging.** The launcher logs to `~/Library/Logs/ChromiumSnow.log`, readable by you only.

## Weaker than Chromium on a supported Mac

- **Unpatched Chromium and 10.6** (see the top).
- **No HSTS preload list in effect.** chrome://net-internals shows no preloaded entries
  (`.app`, `github.com`, `paypal.com`...) in 124 or 127, most likely because Chromium stops using its
  built-in security data once a build is old; we don't touch that code. Sites that send HSTS
  themselves are still remembered. Turn on Settings > Privacy and security > Security >
  *Always use secure connections*.
- **Certificate Transparency**: assume it is not enforced. Chromium enforces CT only while its
  log list is recent, and badssl.com's no-SCT test certificate has expired, so it couldn't be
  checked here.
- **No online revocation checks**: revoked.badssl.com loads (as in upstream Chromium without a
  current CRLSet).
- **GPU mode** (the default) gives web pages WebGL on 10.6's OpenGL 2.1 drivers, with Chromium's
  GPU blocklist turned off (`--ignore-gpu-blocklist`): it knows nothing this old. The drivers are
  2011 code reachable from any page; the GPU process is sandboxed. It stays the default because
  without it video and scrolling are too slow to use on these Macs. `CHROMIUM_SNOW_GPU=0` uses
  SwiftShader instead.
- **Web fonts** are parsed by 10.6's font code (after Chromium's OpenType sanitizer, in the
  sandboxed renderer).
- **Sandbox details** listed above (shared memory and socket filters, audio lookups).
- **Weak references** (`objc_arc.c`) are cleared at the end of an object's `dealloc`, not the
  start, so another thread could still load one while it is being deallocated.

## Reporting

This is a hobby project; there is no security team. Please report problems privately to the
repository owner rather than in a public issue.
