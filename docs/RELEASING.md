# Releasing

## Versions

A release is `<Chromium Legacy version>-snow<N>`, e.g. `124.0.6367.207.1-snow2` and
`127.0.6494.0-snow2`. The `snow<N>` part is in one place, the `VERSION` file at the top of the
repository, and is shared by both builds: raise it once per release (snow1 was the first,
2026-12-16). `tools/builds.py <build> release` prints the full version; `build.sh` uses it for
the file names, `make_app.py` writes it into the app, and the GitHub tag is `v<version>`.

Where a user sees it:
- the Finder's Get Info on Chromium.app (`CFBundleGetInfoString`; the plist also has
  `SnowVersion`). `CFBundleShortVersionString` stays Chromium's own version.
- chrome://version, in the Command Line row: `--snow-version=<version>` (a switch the launcher
  passes and Chromium ignores);
- the first line the launcher writes for each start in `~/Library/Logs/ChromiumSnow.log`;
- `Read Me.txt` next to the app, and the file names.

## What a release is

For each build, from `./build.sh <llvm> <sl-libs> 124` (and `127`):

| File | |
|------|-|
| `Chromium-Snow-<version>.dmg` | disk image: HFS+ volume "Chromium Snow 124" (or 127), UDZO (zlib), opens on 10.6.8. Chromium.app, an Applications link, `Read Me.txt`, `Credits and Licences.txt` |
| `Chromium-Snow-<version>.tar.gz` | the same folder as a tarball (symlinks and modes kept) |
| `.sha256` of each | |

The `.bin` files next to them are MacBinary copies for pushing to a test Mac with cdb; they are
not uploaded.

## Checklist

1. **Versions.** Raise `VERSION` (`snow<N+1>`), commit. If a Chromium Legacy build was added or
   changed, `tools/builds.py` has its pinned SHA-256 and expected patch sites.
2. **Build both** from a clean checkout of the commit to release, into a fresh `out/`:
   ```sh
   export SOURCE_DATE_EPOCH=$(git log -1 --format=%ct)
   ./build.sh <llvm bin> <sl-libs> 124
   ./build.sh <llvm bin> <sl-libs> 127
   ```
   Both must exit 0 with `problems: 0`, `no 10.6 library from ... in the app`, no `ERROR:` and no
   unexpected `WARNING:` lines from `make_app.py`, and the disk image check
   (`image format UDZO`, `file system HFS+`, `contents check: ... as staged`).
3. **Checksums.** `shasum -a 256 -c Chromium-Snow-<version>.tar.gz.sha256` (and `.dmg.sha256`) in
   `out/`. The build folder may be on exFAT, where a new file can read back as zeros: the check
   must pass on the files that will be uploaded. With `SOURCE_DATE_EPOCH` the `.tar.gz` is
   reproducible (same app, same bytes); the `.dmg` is not (hdiutil writes dates and UUIDs), so
   compare its contents, not its checksum, between builds.
4. **Test on a 10.6.8 Mac**, from the disk image, for each build. Mount it
   (`hdiutil attach -nobrowse -readonly <dmg>`, or double-click), check the volume shows the app,
   the Applications link, Read Me and Credits, copy the app out and start it with a new profile
   (`--user-data-dir=/tmp/<new folder>`). Smoke checks:
   - **GPU**: chrome://gpu shows hardware compositing and WebGL (WebGL 2 off); a WebGL page draws.
   - **Browse**: Wikipedia, a news site, a page with web fonts; scroll, open and close tabs.
   - **HSTS**: `http://github.com/` goes to `https://` (net-internals: an internal 307).
   - **Emoji**: colour emoji in a page, the tab title and the omnibox.
   - **Video**: a YouTube video plays (H.264, `SOCS=CAI` cookie in a test profile), with sound.
   - **Bad certificates**: expired.badssl.com, wrong.host.badssl.com, self-signed.badssl.com and
     untrusted-root.badssl.com are refused; badssl.com and letsencrypt.org load.
   - **Renderer descriptors**: a renderer has no profile file open (`lsof -p <renderer pid>`:
     no `History`, `Login Data`, `Cookies`...; about 20 descriptors).
   - **Sandbox**: the log has `libsandbox`/`sandbox:` lines and no `sandbox_init failed`.
   - **Crash reports**: no new `Chromium*` reports in `~/Library/Logs/DiagnosticReports` and
     nothing new in the profile's `Crashpad/completed` after the session.
   - **Version and credits**: chrome://version shows `--snow-version=<version>`; chrome://credits
     lists the third-party notices; Get Info on the app shows the release.
   Quit the test instance and remove the test profile.
5. **Owner's hand checks** (things synthetic events can't cover), at least on 124: drag
   Chromium.app from the image to Applications and open it from the Finder (the first start, the
   keychain prompt for "Chromium Safe Storage": Always Allow); trackpad scrolling, pinch, swipe
   back; drag a link and a tab; play a video full screen; print a page; save and fill a password.
6. **Release notes.** Start from the previous release's notes: what changed (from `git log` since
   the last tag), the known issues that matter (README), how to install (open the disk image,
   drag to Applications), and the security paragraph below, unchanged. 127 says it is
   experimental and that 124 is recommended.
7. **Upload** (the owner; agents don't publish):
   ```sh
   V=124.0.6367.207.1-snow2
   gh release create v$V --title "Chromium Snow $V" --notes-file notes-124.md \
     out/Chromium-Snow-$V.dmg out/Chromium-Snow-$V.dmg.sha256 \
     out/Chromium-Snow-$V.tar.gz out/Chromium-Snow-$V.tar.gz.sha256
   V=127.0.6494.0-snow2
   gh release create v$V --prerelease --title "Chromium Snow $V (experimental)" --notes-file notes-127.md \
     out/Chromium-Snow-$V.dmg out/Chromium-Snow-$V.dmg.sha256 \
     out/Chromium-Snow-$V.tar.gz out/Chromium-Snow-$V.tar.gz.sha256
   ```
   124 is the latest release; 127 always `--prerelease`. Download the uploaded assets again and
   check them against the `.sha256` files.
8. **After.** Update the README's *Download* section: the file names in its two links (124
   through `releases/latest/download/`, 127 through its tag) and the image size. Tag message and
   other README mentions point at the new version; note anything learnt in
   `docs/ROADMAP.md`.

## Security wording

Every release note, and the Read Me in the image, carries this (adapt the versions only):

> **Read this first:** this is Chromium from May 2024 on an operating system Apple stopped
> patching in 2013. Neither gets security fixes any more, and every Chromium bug fixed since
> then (some exploited in the wild) is still in it. Use it to keep an old Mac useful, not for
> banking, work accounts or anything you couldn't stand to lose. Turn on *Always use secure
> connections*. `docs/SECURITY.md` says what this build does and doesn't protect against.

Don't call a release secure, safe or hardened; say what was checked (`docs/SECURITY.md`).

## Licences

`CREDITS.txt` (shipped as `Contents/Resources/CREDITS.txt` and as `Credits and Licences.txt` next
to the app) holds Chromium's licence, the credit to Chromium Legacy, this project's licence and
the emoji fonts' OFL. Chromium's third-party notices are chrome://credits (inside the release's
`resources.pak`). Update `CREDITS.txt` when something new is bundled. Nothing from `sl-libs`
(Apple's 10.6 binaries) may ship: `verify_app.py` fails the build if a copy of one is in the app.
