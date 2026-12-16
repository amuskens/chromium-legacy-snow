# How it works

## 1. Measuring the gap

`tools/gap.py` reads every Mach-O in the Chromium Legacy app (`tools/macho.py` parses load
commands, dyld bind/lazy-bind opcodes and export tries) and checks each import against the
real 10.6.8 binaries, following re-exports through the umbrella frameworks. Result for
124.0.6367.207.1 (`docs/gap-report.txt`; for 127 see section 4):

- 2 hard-linked frameworks that 10.6 doesn't have: CoreMedia, AVFoundation
- 67 non-weak symbols 10.6 doesn't export
- 184 weak symbols that are simply NULL on 10.6 (fine)

`tools/objcsel.py` lists the Objective-C selectors Chromium sends that no 10.6 binary mentions
(`docs/selectors-unknown-on-10.6.txt`, 641). Most are 10.8+ APIs that Chromium Legacy already
guards. The 10.7 ones it can't guard (Lion was its floor) are implemented in `shim/src/compat.m`.

## 2. libsnow

| File | What |
|------|------|
| `tlv.c`, `tlv_x86_64.s` | Thread-local variables. 10.6's dyld leaves every TLV descriptor bound to `_tlv_bootstrap`; libsnow's version sets up the image (pthread key, template from `__thread_data`/`__thread_bss`), rewrites its descriptors to a fast thunk, and implements `_tlv_atexit`. The thunks preserve all registers, as the compiler expects. |
| `objc_arc.c` | `objc_retain`/`release`/`autorelease`/pool push-pop etc. Zeroing weak references use an associated "sentinel" object listing the `__weak` slots; the target's class gets its `-dealloc` wrapped (256 static wrappers) so the slots are cleared when deallocation starts, as in the real runtime; past that, the sentinel clears them at the end. |
| `libc.c` | `strnlen`, `wcsdup`, `arc4random_buf` and `getentropy` (from `/dev/urandom`, never a weaker fallback), `aligned_alloc`, `getsectiondata`, `abort_report_np`, sandbox stubs, `posix_spawn` helpers including a `POSIX_SPAWN_CLOEXEC_DEFAULT` emulation (see `docs/SECURITY.md`), `syscall()` (emulates `__pthread_chdir`/`__pthread_fchdir`), SIGSYS → ignored, `mach_error_string` that never returns NULL. |
| `fileport.c` | Fileports across processes. `fileport_makeport` keeps a dup of the fd under a new Mach receive right in a port set served by a thread. `fileport_makefd` in another process sends a request to that port, gets the owner's pid and a one-time token, connects to the owner's `/tmp/libsnow-fp-<uid>-<pid>` socket and receives the fd with SCM_RIGHTS. The owner keeps the fd open until the receiver acknowledges, so 10.6's unix-socket garbage collector can't discard an in-flight socket (the audio sync socket). The server is started (socket bound) before a sandbox is applied, since a sandboxed process can't create the socket file. Socket files are cleaned up: the owner unlinks its own at exit, every process removes those of dead pids when it starts its server, and the browser also removes its children's at exit (most children end with `_exit` or a signal). |
| `machmsg.c` | `mach_msg` for Chromium's own calls: a send whose out-of-line data would be shared copy-on-write (Mojo's large messages) gets the data in fresh pages of its own, handed over with `deallocate = true`. See *Mojo out-of-line messages* below. |
| `avcapture.m` | The AVFoundation capture classes Chromium uses, on QTKit: devices, formats, session, input, video data output. Frames arrive as stand-in sample buffers that libsnow's CoreMedia functions read. |
| `coreaudio.c` | 10.6 answers `'who?'` for a device's stream list in the global scope; the wrapper combines the input- and output-scope answers. |
| `titlebar.c` | The 10.10 full-size content view on 10.6's `NSThemeFrame` for Chromium's `BrowserWindowFrame`: content rect = frame, no title string, traffic lights centred in the tab strip and kept above the layer-backed content (the frame view becomes layer-backed), `-[NSWindow performWindowDragWithEvent:]`, and dragging from the tab strip by asking Chromium's window host `GetIsDraggableBackgroundAt` (host and vtable slot read from Info.plist, see 3.). Also adds `_resizeDirectionForMouseLocation:` (10.7), which Chromium's frame view calls on every click. |
| `sandbox.c` | `sandbox_init_with_parameters` (10.7) from 10.6's libsandbox; a correct `sandbox_set_param` (10.6's grows its array in bytes, not pointers, and corrupts the heap); a 4-field profile for `sandbox_apply`; and a compile wrapper that adapts profiles to 10.6: unbound filters → match-nothing, unbound operations → harmless operation with match-nothing filters, `subpath` without trailing slash, shm-name/socket-domain filters removed, allow rules 10.6 rejects dropped, libsnow's fileport sockets allowed. The audio profile also allows `mach-lookup` of `com.apple.SecurityServer` and `com.apple.CoreServices.coreservicesd`, for HAL plug-ins that check in with LaunchServices; `SNOW_SANDBOX_AUDIO=0` replaces it with `(allow default)`. |
| `frameworks.c` | `CTFontCopyVariationAxesInternal`, web-font descriptors from data, Security and LaunchServices fallbacks, CoreMedia stubs. |
| `emoji.c` | The bundled emoji font, registered for the process at load, and its colour bitmaps: `CTFontDrawGlyphs` (via `CGContextShowGlyphsAtPositions` for outlines), `CTFontGetSymbolicTraits` and `CTFontGetBoundingRectsForGlyphs` for it (see *Emoji* below). |
| `glreadback.c` | ANGLE's `glReadPixels` on 10.6's OpenGL: a read of an IOSurface texture another context drew is dropped by the driver, so libsnow first reads one pixel and flushes, and zeroes the destination when its extent is certain. Reached through a `dlsym` that only libGLESv2 binds to (see GPU 9). |
| `dragging.m` | Drags started by Chromium's views (location icon, bookmarks, links and files dragged from the browser UI): `NSDraggingItem` and `-[NSView beginDraggingSessionWithItems:event:source:]` (10.7) on 10.6's `-dragImage:at:offset:event:pasteboard:source:slideBack:`. A session object is the 10.6 drag source and forwards to Chromium's 10.7 `NSDraggingSource` methods. See *Drag and drop* below. |
| `gestures.m` | Trackpad scrolling and gestures: 10.7 scroll phases for web content, `scrollingDeltaX/Y` and `hasPreciseScrollingDeltas`, pinch start/end for `RenderWidgetHostViewCocoa`, `trackSwipeEventWithOptions:...` for the two-finger history swipe. See *Trackpad* below. |
| `compat.m` | Stub classes (NSPopover, CIDetector, AVCapture*), string constants, 10.7 methods added at load (only where 10.6 doesn't respond), NSColorSpaceColor component accessors, private AppKit hooks Chromium swizzles, child-window ordering fix, "Apple Color Emoji" → the bundled emoji font in `NSFontManager` (see *Emoji*). |

It builds with clang + ld64.lld against `.tbd` stubs generated from the 10.6 binaries
(`tools/gen_tbd.py`), so it links two-level against the real system libraries.

## 3. Patching the binaries

`tools/patch_macho.py`:
- points CoreMedia/AVFoundation load commands at `libsnow`, or adds an `LC_LOAD_DYLIB`
  (or reuses a weak link to a 10.7+ framework when there's no header room);
- decodes the regular bind stream, retargets chosen symbols to `libsnow`, re-encodes it and
  appends it to `__LINKEDIT`;
- retargets lazy binds in place (same byte length), so stub-helper offsets stay valid;
- lowers compatibility versions 10.6 can't satisfy.

`tools/fix_gs_tsd.py` patches `movq %gs:(,%reg,8),%reg` (inlined `pthread_getspecific`) to
`%gs:0x60(,%reg,8)`, the TSD base on 10.6. 30 sites in the framework.

`tools/fix_availability.py` turns the `@available(macOS 10.10)` check in
`BrowserNonClientFrameViewMac::GetBoundsForTabStripRegion` into "true" (the call becomes
`mov $1,%eax`), so the tab strip leaves room for the traffic lights. The same is done to the
`@available(macOS 10.8)` check with which Chromium Legacy's `base::LaunchProcess` decides whether
to ask for `POSIX_SPAWN_CLOEXEC_DEFAULT`; libsnow emulates the flag, so a child process no longer
inherits every descriptor of the browser.

`tools/find_offsets.py` finds the two C++ layout values `titlebar.c` needs (see 2.) and
`make_app.py` writes them to the app's Info.plist (`SnowWindowHostOffset`, `SnowDraggableSlot`).

`tools/fix_dragdrop.py` fixes a null-pointer write in Chromium Legacy:
`OSExchangeDataProviderMac::GetURLs` passes `titles = nil` to `URLsAndTitlesFromPasteboard`,
which stores the titles unconditionally. Any drag carrying a URL over the tab strip or toolbar
(`BrowserRootView::OnDragEntered`) crashed the browser. `xor %edx,%edx` becomes
`push %rsp; pop %rdx`, so the titles land in a stack slot of GetURLs that it zeroes before use.

`tools/fix_hsts.py` turns the HSTS preload list back on. `TransportSecurityState::GetStaticSTSState`
starts with an inlined `IsBuildTimely()` (build older than 70 days: return false), so a 2024
build never consulted the list. The `jg` after `cmp $0x45,%edx` becomes a NOP of the same length
(2 bytes in 124, 6 in 127), its target checked to be the function's `return false`. Static pins
(`GetStaticPKPState`) and CT keep their checks.

`tools/fix_features.py` changes the default state of `base::Feature`s that can't work on 10.6.
A feature is `{ const char* name; FeatureState default_state; }` in `__DATA`; it is found by its
symbol (`features::kSystemNotifications`, in the symbol table though not exported), the name
pointer is checked against the expected string, and the state word is set. Being a default,
`--enable-features` and chrome://flags still override it. One feature so far, see
*Notifications* below.

`tools/color_emoji.py` makes the emoji font: Noto Color Emoji's tables with Noto Emoji's
outlines, without variation tables (the list is `tools/static_font.py`'s), and its bitmaps in a
separate file (see *Emoji*).

`tools/verify_app.py` re-checks that every non-weak import resolves on 10.6 + libsnow.

`tools/strip_signature.py` removes `LC_CODE_SIGNATURE` from every patched binary. The patches
break Chromium Legacy's signatures ("code or signature modified"), and on 10.6 a process
whose signature fails to verify can't add keychain items: `SecKeychainAddGenericPassword`
for "Chromium Safe Storage" failed silently (its log line is debug-only), OSCrypt had no key,
and the password manager reported "Encryption is not available". Unsigned, Chromium is
identified by its path like any old app; the key is created and cookies and passwords are
stored encrypted (`v10`).

### GPU

Six things stood between Chromium and the graphics card on 10.6. All were found on the
MacBook Pro by starting a second instance with `--remote-debugging-port` and reading
`SystemInfo.getInfo` (the data behind chrome://gpu) over the DevTools protocol.

1. **Chromium Legacy forces software.** Its `ChromeMain` appends `--disable-gpu-compositing`
   below 10.10 and `--use-gl=angle --use-angle=swiftshader-webgl` below 10.8, after the user's
   switches, so they always won. `fix_availability.py` makes both version checks pass; the
   launcher now makes the choice.
2. **ANGLE asks for an OpenGL 3.2 Core profile**, which 10.6's CGL doesn't know.
   `fix_angle_cgl.py` asks for an accelerated legacy (2.1) context instead.
3. **ANGLE reports zero fragment uniforms.** Below OpenGL 4.1 without
   `GL_ARB_ES2_compatibility`, `GenerateCaps` derives `maxFragmentUniformVectors` from a
   value it has not queried yet, so Skia's shaders were all rejected. `fix_angle_cgl.py`
   rewrites the final clamp to use the driver's number.
4. **Weak imports used without a null check** in the GPU process: `kCGColorSpaceExtendedSRGB`
   and its relatives (a null dereference in `CARendererLayerTree`) and `IOSurfaceSetPurgeable`
   (dyld abort on first call). libsnow supplies them.
5. **No picture.** Chromium normally puts the GPU process's layer tree in a `CAContext` and
   shows it in the browser with a `CALayerHost`. 10.6 has both classes, but its window server
   doesn't host one process's context in another's window (a two-process PyObjC test showed
   the same empty layer). An IOSurface as a `CALayer`'s contents does display on 10.6, and
   Chromium has that path for when the remote API is missing: `ui::RemoteLayerAPISupported()`
   is patched to return false, so each frame arrives as one IOSurface.

6. **Black video.** Chromium on the Mac hands each decoded frame to the GPU process as an NV12
   IOSurface (`'420v'`, a Y plane and an interleaved UV plane), which Skia samples as an R8 and
   an RG8 texture. 10.6's IOSurface and CGL are not the problem: a PyObjC test binds both planes
   of a `'420v'` surface with `CGLTexImageIOSurface2D` on `GL_TEXTURE_RECTANGLE` as GL_RED and
   GL_RG without error, and the Radeon's driver has `GL_ARB_texture_rg`. But ANGLE did not
   expose `GL_EXT_texture_rg`: its desktop-GL format table requires
   `"GL_ARB_texture_rg ARB_texture_float"` for R16F/RG16F below OpenGL 3.0 (the second name
   lacks `GL_`, so it never matches), and `DetermineRGTextureSupport` insists on R16F/RG16F
   once half-float textures are exposed. Without the extension Chromium's `GLFormatCaps` has
   no format for the UV plane (`GL_ZERO`), `SkImages::PromiseTextureFromYUVA` returns null
   ("Failed to create the yuv promise sk image") and the video quad is black.
   `fix_angle_cgl.py` rewrites the requirement as `"GL_ARB_texture_rg GL_ARB_texture_rg"`
   (the string is inlined: two 16-byte loads plus a 4-byte immediate, at two sites). With
   that the launcher no longer passes `--disable-gpu-memory-buffer-video-frames`. A driver
   without `GL_ARB_texture_rg` would still need that flag (none tried).
   Measured on the MacBook Pro over 60 s (CPU seconds; other programs were running, so
   expect noise): a local 720p30 H.264 file, GPU process 12.5 and 12.7 with IOSurface frames
   against 14.6 and 14.6 with the flag, renderer 29–31 against 28, dropped frames 2–7 of
   about 1810 either way; YouTube 720p24 H.264, GPU process 11.3 against 14.2 and 17.4,
   2 dropped of 1550 against 1 and 23. So the GPU process does about 15–20% less work per
   frame (no upload); the renderer, which now writes into the IOSurface, does a little more.

7. **Which graphics card.** On a MacBook Pro with two GPUs, 10.6 moves the display to the
   discrete one as soon as any process makes an accelerated OpenGL context, *with or without*
   `kCGLPFAAllowOfflineRenderers`, or a Core Animation layer (checked with a PyObjC window,
   layer-backed view and bare CGL context on the 2011 MacBook Pro, Radeon HD 6750M + Intel HD
   3000, automatic switching). `NSSupportsAutomaticGraphicsSwitching` only exists from 10.7.
   Chromium's windows are built from layers even in software mode, so on such a Mac it always
   runs on the discrete card; the display goes back to the integrated one within seconds of
   quitting. (Screen Sharing / Remote Management and the CDB test agent's screen capture hold
   the discrete card too.)

8. **Hardware video decoding.** 10.6.3+ has one H.264 decoder API, VideoDecodeAcceleration
   (`VDADecoderCreate`); Chromium uses VideoToolbox (10.8). On the MacBook Pro VDA answers
   -12470 (`kVDADecoderHardwareNotSupportedErr`) on both the Radeon HD 6750M and the Intel HD
   3000, for a 720p High-profile stream, with any output format; on 10.6 it is only known to
   work on NVIDIA GeForce 9400M/320M/GT 330M. So video is decoded by FFmpeg. What helps
   instead: the bundled YouTube extension asks for H.264 at no more than 30 frames a second
   (1080p60 dropped 44% of its frames, 720p24 drops about 2%). Profiling the renderer during
   playback found H.264 decoding a small part of its time (2–13%); more goes to malloc/free
   (Chromium Legacy does not use PartitionAlloc as malloc, so every allocation goes through
   10.6's szone), IPC and the media pipeline.

   *Malloc, looked into (2026-12-16).* PartitionAlloc-Everywhere can't be switched on: both
   builds have Chromium's allocator shim compiled to dispatch to the system zones
   (`InitializeDefaultDispatchToMacAllocator`, `MallocZoneFunctionsToReplaceDefault`) and no
   PartitionAlloc malloc zone at all. 10.6's default zone is magazine malloc (one magazine per
   CPU through the commpage's `cpu_number`, each behind an `OSSpinLock`). A per-thread cache of
   freed blocks (≤ 32 KB) in front of it, installed in libsnow by replacing the zone's
   malloc/calloc/free/free_definite_size/batch_free before Chromium's shim copies them, was
   tried (commit 0c8ef90, reverted). It made malloc itself about twice as fast (microbenchmark,
   1–8 threads) and cut malloc/free in a video renderer's profile from 18% to 12% of busy
   samples (`__spin_lock` leaf 1430 → 638), yet playback got worse: local 720p30 H.264, renderer
   27.0 → 32.6 ms CPU per frame and 1174 → 1060 frames shown in 40 s (4 and 2 runs, interleaved
   with the other build); YouTube 720p30 34 → 42 ms per frame. One run with the cache aborted in
   the szone ("incorrect checksum for freed object", a GL driver `calloc` on the CVDisplayLink
   thread); no run without it did. So it was not shipped. The cost the profile shows is not
   simply lock time; what made whole-pipeline CPU go up was not found.
9. **Readbacks of IOSurfaces (printing canvases).** A `<canvas>` printed in GPU mode came out
   empty (a new buffer) or as stripes of whatever memory held before, often emoji glyphs and
   vertex data; print preview showed grey boxes. It printed correctly with
   `--disable-accelerated-2d-canvas`. Printing snapshots the accelerated canvas and reads it back
   (`MakeUnaccelerated` → `MailboxTextureBacking::GetSkImageViaReadback` → Skia's `readPixels` in
   the renderer → `glReadPixels` in the GPU process, into the command buffer's transfer buffer).
   A debug libsnow that logged ANGLE's and OpenGL's `glReadPixels` showed the call reaching the
   driver with a complete framebuffer, BGRA/`GL_UNSIGNED_BYTE`, no pack buffer and no GL error,
   and nothing written. A PyObjC test with plain CGL contexts found the driver bug: a
   `glReadPixels` or `glGetTexImage` of a texture bound to an IOSurface
   (`CGLTexImageIOSurface2D`) in a context that hasn't used the surface's current contents
   returns at once and writes nothing; the next read works once a read has been issued and the
   context flushed (a flush or `glFinish` alone, before any read, doesn't help); a new write to
   the surface from another context starts it over. Blits, copies and sampling always see the
   right pixels, which is why the canvas showed on screen and `getImageData` (which copies the
   region first) worked. Nothing failed, so Chromium reported success and used the stale memory.

   `glreadback.c` fixes it under ANGLE: ANGLE loads OpenGL's functions with `dlsym`, and
   `make_app.py` binds libGLESv2's `dlsym` (one lazy bind) to libsnow's, which returns the real
   symbol for everything except OpenGL.framework's `glReadPixels`. For a read into client memory
   the wrapper reads one pixel into a scratch buffer and flushes before the real read, and
   zeroes the destination first when its size is certain (RGBA/BGRA bytes, no row length or
   skips), so a read that is still dropped gives transparent pixels rather than old memory.
   `make_app.py` stops if the bind is missing. `SNOW_GL_READBACK_FIX=0` turns the wrapper off.
   Measured on the MacBook Pro (124, the same app with and without the wrapper): canvas 2D
   drawing and WebGL frames unchanged (60 frames: 994–1267 against 1024–1255 ms, 975–993
   against 975–992 ms), `toDataURL` unchanged, WebGL `readPixels` about 0.5 ms slower per call
   (100 one-pixel reads 333 against 286 ms).

### Drag and drop

Drags *out of web pages* (links, images, selected text) don't use the 10.7 API in Chromium
Legacy: its `WebDragSource` is the older one built on `-[NSWindow dragImage:...]`, and its
`WebContentsViewCocoa` is a 10.6-style `NSDraggingDestination`, so dropping text, links and
files *into* pages works with 10.6's AppKit as it is. Dragging a tab out of the strip and
back moves windows itself and doesn't use drag and drop.

What needed libsnow is the browser UI's own drags (`views::DragDropClientMac`), which call
`-[NSView beginDraggingSessionWithItems:event:source:]`:

- The pasteboard writers are written to the drag pasteboard before the drag, with their data.
  Types that were only promised through an `NSPasteboardItem` data provider were invisible to
  10.6 drag destinations (none of Chromium's windows reacted). The Pasteboard Manager's file
  promises are still left to the provider, because asking for them writes the file.
- 10.6's `dragImage:` is synchronous. `DragDropClientMac` starts a nested `base::RunLoop`
  after `beginDraggingSession...` returns and quits it in `draggingSession:endedAtPoint:...`,
  so libsnow delivers that callback from the run loop after the drag. Starting the drag itself
  from a timer instead did not work: the drag ended at once without reaching any window.
- File promises (`com.apple.pasteboard.promised-file-*` types) stay with the provider, since
  asking for them writes the file. Neither build produces them in a views drag, though:
  `OSExchangeDataProviderMac::SetFileContents` is an empty stub in both, and a download dragged
  out of the downloads bubble carries its path (`public.file-url`, `NSFilenamesPboardType`), so
  that path in `dragging.m` has not run.
- `draggingSourceOperationMaskForLocal:` asks the 10.7 source, but takes Move and Delete out of
  the mask for other applications: views answers `NSDragOperationEvery`, and the 10.6 Finder
  *moved* a file when a `file://` page's location icon was dropped on a folder.

Checked on the MacBook Pro with synthetic mouse drags (`CGEventPost`), a test page logging the
DOM drag events, and small PyObjC windows as an outside drag source and destination: a link,
an image, selected text and the location icon dropped into a page, a text field, the address
bar and the tab strip (opens a tab); files dropped into a page and on `<input type=file>`
(`DataTransfer.files`, `change` event); links, images, text and the location icon dragged to
another application and to the Finder (a `.webloc`, the image file, a text clipping, a copy of
the page's file); a tab torn off into its own window and dropped back.

Then, in both 124 and 127 (a helper extension read the results through `chrome.bookmarks`,
`chrome.tabs` and `chrome.downloads`):

- bookmarks: reordered on the bar; dropped on a folder button; dropped into a folder's menu that
  opened while hovering over it; dragged out of a folder's menu back to the bar; dropped on a
  page (`text/uri-list`); dragged to another application (URL, title and Chromium's bookmark
  types) and to the Finder (a `.webloc`; the bookmark stays, the operation is Copy/Generic);
- a link dragged from a page onto the bookmarks bar adds a bookmark;
- tabs: reordered within the strip; dragged out of one window into another window's strip;
- a link dragged from one window's page onto the other window's tab strip (new tab or, on a
  tab, that tab navigates) and onto its page (opens in a new tab there; tried in 124);
- 127: a link dragged over and dropped on the tab strip (the `GetURLs` fix) opens a tab, no crash;
- a download dragged out of the downloads bubble to another application (`public.file-url`,
  `NSFilenamesPboardType`) and to the Finder, which copies the file (the original stays).

Two things that looked like failures are Chromium's own behaviour: a folder menu opened by
hovering during a drag closes after 1.2 s unless the drag enters it (`kCloseOnExitTime`), which
on the throttled test machine took a short, quick path into the menu; and a tab dragged
sideways past the last tab and the new tab button leaves the `TabStrip` view's bounds and tears
off into a new window (same in 124 and 127).

`SNOW_DND_LOG=1` logs the drags libsnow runs, what the browser's drag destinations answer,
which views register as destinations, and once a second during a views drag the app's visible
windows (level, ignoresMouseEvents, child or not, registered types).

### Mojo out-of-line messages

Under load (1080p YouTube on the throttled MacBook Pro, other browsers running) the GPU process
was sometimes replaced every 10–20 seconds. There was no crash report and nothing in the log.
chrome://gpu said "The GPU process exited normally", and `GPU.GPUProcessExitCode` was 0. The
renderers logged `Failed to send GpuControl.CreateCommandBuffer`, and video stalled. This
happened in 124 and 127.

How it was traced: a `DYLD_INSERT_LIBRARIES` diagnostic library interposed `exit`/`_exit`/`abort`
and printed backtraces. A second step wrapped the call to `Channel::TryDispatchMessage` in
`ChannelMac::OnMachMessageReceived`. `--gpu-watchdog-timeout-seconds=1` makes the bug show up
in most runs. The chain it found:

1. The GPU process's IO thread receives a Mojo message from the browser (`'MOJ+'`, one
   out-of-line descriptor, 5920 or 6896 bytes).
2. Its channel header doesn't parse. The bytes are Mojo struct data from some other message,
   not an ipcz header. `TryDispatchMessage` returns an error.
3. `ChannelMac` calls `OnError(kReceivedMalformedData)`, which logs nothing in release builds.
   The ipcz transport to the browser fails, and so does the browser IPC channel.
4. `content::SuicideOnChannelErrorFilter` calls `TerminateCurrentProcessImmediately(0)`.
5. The browser sees a normal exit, so it logs nothing, and it starts a new GPU process.

The GPU watchdog was not involved. It only makes the GPU process slower to read its messages.

Why the data was wrong: `ChannelMac::SendMessageLocked` sends a message bigger than its 4 KB
send buffer as out-of-line memory, pointing at the message's own heap buffer, with
`MACH_MSG_VIRTUAL_COPY` and `deallocate = false`. It frees the message as soon as `mach_msg`
returns, and the allocator reuses that block for the next message.

10.6's kernel copies data under 4 KB at send time. Larger data it shares copy-on-write, and the
receiver here was reading the sender's later writes. The data the GPU process got was what the
browser put in that heap block after the send. The kernel mechanism (a missed write-protect or
TLB shootdown?) was not pinned down.

`machmsg.c` removes the sharing. For a plain send of a complex message, each out-of-line
descriptor of 4 KB or more with virtual copy and no deallocate is changed: its data is copied
into fresh `vm_allocate`d pages, and those pages are sent with `deallocate = true`. The pages
leave the sender's address space during the send, so nothing can write to them afterwards.

After the call the descriptor is restored. If the send was refused before the body was copied
in, the pages are freed. If it timed out (`MACH_SEND_TIMED_OUT`, the message pseudo-received
back), the returned copy is freed. `make_app.py` rebinds `_mach_msg` to libsnow (one lazy-bind
ordinal byte in the framework), so only Chromium's own calls go through it.

### Emoji

10.6 has no emoji font (Apple Color Emoji came with 10.7): CoreText's fallback for 😀 is
`LastResort`, and pages, tab titles and the omnibox showed empty boxes. Its CoreText also draws
no colour glyph format (`sbix` is 10.7, `CBDT` and `COLR` later). Emoji are in colour anyway,
drawn by libsnow (`emoji.c`) from Noto Color Emoji's bitmaps.

**The font.** `build.sh` downloads Noto Color Emoji (the `CBDT` version: a 136×128 PNG per
glyph at 109 ppem, no outlines) and Noto Emoji (black and white outlines), both SIL Open Font
License, each pinned to a commit and checked by SHA-256. `tools/color_emoji.py` (pure Python,
like the rest of the build) splits the colour font in two, in the framework's
`Resources/snow-emoji`:
- `NotoColorEmoji.ttf` (1.7 MB): the colour font's `cmap`, `GSUB` (ZWJ sequences, skin tones,
  flags, keycaps), metrics and names, without `CBDT`/`CBLC`, plus TrueType outlines from Noto
  Emoji for the same character sequence (found through both fonts' `cmap` and ligatures):
  1803 glyphs have their own black-and-white outline, 2209 skin-tone and ZWJ variants get their
  base emoji's. It is an ordinary static TrueType font for 10.6, so fallback, shaping and metrics
  work as for any font, and whatever draws it without libsnow (native menus such as History and
  Bookmarks, `SNOW_COLOR_EMOJI=0`) shows black-and-white emoji.
- `NotoColorEmoji.bitmaps` (10.6 MB): the PNGs, indexed by glyph id (layout in the script).

**Registration.** libsnow registers the font with `CTFontManagerRegisterFontsForURL(...,
kCTFontManagerScopeProcess)` from a constructor, so before any sandbox is applied, in every
process but the GPU process, and maps the bitmap file read-only. Fonts registered for a process
take part in 10.6's fallback: `CTFontCreateForString` and AppKit's `+[NSFont
findFontLike:forString:...]` (what Blink uses in 124/127) return `NotoColorEmoji` for emoji.
Two lookups by family name needed more, both in `compat.m`:
- The browser's views ask for the family "Apple Color Emoji" whenever the text has emoji
  (`gfx::GetFallbackFont`, through `-[NSFontManager fontWithFamily:traits:weight:size:]`).
  libsnow wraps that method: when it returns nil for "Apple Color Emoji" it asks again for "Noto
  Color Emoji" (or "Noto Emoji" in an older build). Tab titles and the omnibox show emoji.
- Blink asks for "Apple Color Emoji" by name for emoji-presentation text (U+2728 ✨, U+2764 U+FE0F
  ❤️, keycaps #️⃣) before per-character fallback, and so does CSS `font-family: "Apple Color
  Emoji"`. On 10.6 it matches families with NSFontManager (`MatchNSFontFamily`: the CoreText
  matcher needs a newer macOS), and only calls `fontWithFamily:` for a family that
  `-availableMembersOfFontFamily:` knows; libsnow answers that one with Noto Color Emoji's
  members too. Before, ✨ came out of Helvetica (an empty box), ❤️ out of Zapf Dingbats (text
  style) and #️⃣ as a # with Lucida Grande's enclosing keycap.

**Drawing.** Skia's Mac backend (`SkScalerContext_Mac`) rasterizes every glyph by drawing it
with `CTFontDrawGlyphs` into a bitmap context, and treats a typeface as colour when
`CTFontGetSymbolicTraits` has `kCTFontColorGlyphsTrait`: then its glyphs are 32-bit colour images
(not masks tinted with the text colour, no LCD smoothing) and their outlines are never asked
for. Its glyph bounds come from `CTFontGetBoundingRectsForGlyphs`. `CTFontDrawGlyphs` is 10.7,
so libsnow's own; `make_app.py` binds Chromium's calls of the other two (10.5) to libsnow as
well. For the bundled font, and only for it:
- `CTFontGetSymbolicTraits` adds `kCTFontColorGlyphsTrait`;
- `CTFontGetBoundingRectsForGlyphs` returns the bitmap's box at the font's size (the outlines
  are smaller), so Skia's glyph images, Blink's ink overflow and clipping match what is drawn;
- `CTFontDrawGlyphs` draws the glyph's bitmap instead of its outline: in text space at the
  glyph's position, through the context's text matrix, the font's matrix and the CTM (Skia puts
  the part of its transform it doesn't pass as the font size on the text matrix, and maps the
  position through its inverse), with high-quality interpolation. Glyphs without a bitmap (space,
  joiners) are drawn as outlines. The PNG is decoded with ImageIO
  (`CGImageSourceCreateImageAtIndex`) into a premultiplied device-RGB image. Skia keeps few
  32-bit glyphs and asks again for the same glyph whenever it has dropped it, so libsnow keeps
  each glyph scaled to the pixel size it was drawn at (8 MB, least recently used first; about
  2 KB for a 24 px emoji), and the last decoded PNGs to scale from (2 MB, 70 KB each). Only
  drawing into pixels (a bitmap context, no rotation) uses the scaled copies; anything else
  draws the full image through the transform.
- "The bundled font" is decided by the font's file URL (`kCTFontURLAttribute`), so a web font
  can't take its place. The print compositor gets every typeface serialized from the renderer and
  makes it again from data, without a URL; there the font counts as ours when its `head` table
  (which carries the whole file's checksum and dates) and glyph count are those of the bundled
  file. Either way libsnow only compares; it never parses a font's data, and a match only means
  drawing its own bitmaps, with every glyph id and offset checked against its file.

Outlines (every other font, and emoji in black and white) now keep the context's text matrix
after the font's own, as `CTFontDrawGlyphs` does; it used to be replaced by the font's matrix.
Text in pages measured the same either way (13 to 27.7 px, fractional sizes included).

**Text-style characters.** Characters that are emoji but text by default, such as ❤ U+2764 and
☺ U+263A, are drawn as text unless followed by U+FE0F, as upstream: Blink only asks for the
emoji font for emoji presentation, and otherwise takes the system's fallback for the text's font.
Compared with Chrome 159 on macOS 27 (`CSS.getPlatformFontsForNode`, same test page): ❤ comes
from Zapf Dingbats in both; ☺ from Helvetica for Helvetica in both, and for Times from Times
New Roman there and STSong on 10.6, whose Times New Roman lacks it (Heiti SC for Lucida Grande):
black and white either way. With U+FE0F both are colour (Apple Color Emoji there, Noto Color Emoji
here); with U+FE0E text. Nothing to change.

**Native menus** (History, Bookmarks, Window, Dock) stay black and white: AppKit draws their
titles without `CTFontDrawGlyphs` (ROADMAP, *Next*).

`SNOW_COLOR_EMOJI=0` registers the same font without the bitmaps (black and white);
`SNOW_EMOJI_FONT=0` registers none.

**Checked** on the MacBook Pro in 124 and 127: page text at 13–64 px (ZWJ families, skin tones,
flags, keycaps, rotated and translucent text), form controls, canvas `fillText` (130 px and
rotated; colour emoji ignore the fill colour, as on current macOS), tab titles and the omnibox,
and printing (`Page.printToPDF`, which goes through the print compositor like print preview):
emoji are colour images in the PDF. A `<canvas>` printed as stale memory in GPU mode, emoji
or not, until the readback fix (GPU 9).

**Cost**, measured in 124 on the throttled MacBook Pro with 1162 different emoji (one run each,
fresh profile; before = the black-and-white build, mono = this build with `SNOW_COLOR_EMOJI=0`):

| | before | mono | colour |
|---|---|---|---|
| canvas, 24 px, first time | 10.8 s | 8.6 s | 5.9 s |
| canvas, 24 px, again | 2.2 s | 0.38 s | 0.67 s |
| canvas, 48 px, first time | 8.0 s | 5.2 s | 2.3 s |
| page: layout and two frames | 5.0 s | 4.1 s | 0.09 s |
| renderer / GPU process RSS | 169 / 144 MB | 173 / 151 MB | 177 / 173 MB |

Colour is faster on first use: decoding a PNG (about 2.4 ms) costs less than CoreText making a
glyph's outline, which Skia asks for black-and-white glyphs and never for colour ones. A page
of colour emoji costs a few MB more in the renderer (libsnow's caches, at most 10 MB) and more
in the GPU process (32-bit glyph atlases instead of 8-bit). The release grows by 11.4 MB, 9.9 MB
in the `.tar.gz` (the bitmaps are 10.6 MB, the font 1.7 MB instead of 0.9 MB).

**Variable fonts.** Noto Emoji is a variable font. 10.6's FontParser crashes when a CGFont with
variations is copied (`CFRetain` of NULL in `TFPFont::TFPFont`, from `CGFontCreateWithVariations`),
which Skia does in `SkCTFontCreateExactCopy` for PDF metrics: printing a page with emoji crashed
the print compositor and print preview never finished. The shipped font has no variation
tables (`color_emoji.py` leaves them out, see `static_font.py`). The same crash would hit a
*variable web font* in a printed page; not tried.

### Notifications

Chromium on the Mac sends web notifications to the OS (`UNUserNotificationCenter` from 10.14,
an `NSUserNotificationCenter` helper from 10.8). On 10.6 neither exists: `new Notification()`
fired `show` and nothing appeared. With the `SystemNotifications` feature off
(`fix_features.py`), `NotificationDisplayServiceImpl` uses Chromium's message center instead,
which on the Mac draws its pop-ups as views windows in the top-right corner of the screen. Seen
on the MacBook Pro in 124 and 127: the pop-up (site, title, body, settings and close buttons)
appears, and a click on it reaches the page (`click` event); it times out and is not kept
anywhere, as there is no notification tray. Permission comes from Chromium's own prompt (the
tests granted it in the profile; answering the prompt by hand has not been tried). Growl is not
involved (nor installed on the test machine).

### Printing

Works without changes, apart from the emoji font above (emoji are colour images in the PDF) and, in GPU mode, canvases (GPU 9). Command-P opens print preview (its
PDF is made by the sandboxed print compositor); with no printer set up its destination is
Save as PDF, and printing writes the PDF (tried with `--kiosk-printing`, which saves to the
download folder without asking). "Print using system dialog…" (Option-Command-P) opens 10.6's
print panel (`NSPrintPanel`), whose PDF menu has Save as PDF. The test machine has no printer,
so a real one has not been tried; the CUPS backend runs and logs "No destinations added".

### Screen sharing, camera and microphone

`getDisplayMedia` works without changes: the picker offers a Chromium tab, a window or the
entire screen, and a screen shared into a WebRTC loopback call (VP8, libvpx) arrived at
1440×900 and 20–28 frames a second in 124 and 127; a window (a Finder window) came at about 14
frames a second, a tab too. (`CGDisplayStreamCreate`, 10.8, is a weak import that is NULL on
10.6, so Chromium Legacy evidently captures another way; not looked into.) Camera (QTKit
through `avcapture.m`) and microphone work as described above: the FaceTime HD camera at
640×480, about 10 frames a second on the throttled test machine. The source picker was only
seen, not used: the tests chose the source with `--auto-select-desktop-capture-source`.

### Trackpad

10.6 sends the same trackpad events as 10.7 except for the scroll *phases*. Two-finger
scrolling is "continuous" scroll events with pixel deltas (CGEvent fields 88, 96, 97), which
Chromium already reads, so pages always scrolled by the right amount. What was missing
(`shim/src/gestures.m`):

- **Phases.** 10.7's `-[NSEvent phase]` (the fingers: Began, Changed, Ended) doesn't exist on
  10.6, and `-momentumPhase` (the inertia) exists only as private `-_scrollPhase` (0 for the
  fingers, 1/2/3 for inertia begin/continue/end, at a CGS record offset no CGEventField
  reaches). Without them Chromium ended each scroll on a 500 ms timer and took the inertia
  for more finger scrolling: in the test, a flick with 94 px of inertia moved the page 12 px.
  libsnow watches `-[NSApplication sendEvent:]`: finger events going to web content get
  Began, then Changed; when the fingers lift (a touch event with none left touching, an
  end-gesture event, inertia starting, another view under the pointer, or 250 ms without an
  event) the view gets a no-delta event with phase Ended, as on 10.7; inertia events get
  momentumPhase Began/Changed/Ended. Scroll events for the browser UI keep no phase.
  `SNOW_GESTURE_PHASES=0` turns this off.
- **Pinch.** 10.6 sends begin-gesture, magnify…, end-gesture. Chromium Legacy starts a pinch
  only from a magnify event with phase Began (10.11) or from `beginGestureWithEvent:`, which
  `RenderWidgetHostViewCocoa` no longer implements, so every magnify update was dropped and
  pages never zoomed. libsnow wraps `-magnifyWithEvent:` to call
  `handleBeginGestureWithEvent:isSyntheticallyInjected:` on the first magnify of a pinch and
  `handleEndGestureWithEvent:` at the end-gesture event.
- **Three-finger swipe** worked already: `swipeWithEvent:` goes up the responder chain to
  `BridgedContentView`, which turns it into Back/Forward.
- **Two-finger swipe** (history swiping with the overlay arrow): `HistorySwiper` needs the
  phases and `+[NSEvent isSwipeTrackingFromScrollEventsEnabled]` (YES unless
  `SnowSwipeNavigation` is set to NO). With touch events (10.6 delivers them to the web view)
  it follows the fingers itself; without them it calls 10.7's `-[NSEvent
  trackSwipeEventWithOptions:dampenAmountThresholdMin:max:usingHandler:]`, which crashed the
  browser (unrecognized selector) until libsnow supplied it: a small event loop that takes
  the scroll events until the fingers lift and reports amount = distance / 300 px to the
  handler; 0.3 (about 90 px) navigates, less cancels, and the inertia after it is swallowed.
- Rotation reaches the view and does nothing. Smart zoom (two-finger double tap) and the
  "natural" scroll direction don't exist on 10.6. Exposé and Spaces gestures are handled by
  the Dock and never reach the browser.

`SNOW_GESTURE_LOG=1` logs every trackpad event and the phase libsnow gives it.

Checked on the MacBook Pro, 124 and 127, with `tools/gesture-test/`: `gt.py` posts scroll and
gesture events to the browser process only (`CGEventPostToPSN`), built the way 10.6's window
server describes them, and reads a test page's state over DevTools; a test-only library
(`spinject.c`, `DYLD_INSERT_LIBRARIES`) gives them their window, position and `_scrollPhase`,
so AppKit routes them as it routes real ones. Results, original libsnow → new: two-finger
scroll 200 px → 200 px; flick with inertia 112 → 194 px (100 fingers + 94 inertia); pinch out
scale 1.00 → 1.08 and back to 1.00, with `ctrlKey` wheel events reaching the page (none
before); two-finger swipe nothing → back and forward (a short nudge does not navigate);
three-finger swipe back/forward, horizontal scrolling in a box, mouse wheel (3 notches =
120 px), scrolling past the top and rotation unchanged. Real touches can't be synthesized, so
the touch path of the two-finger swipe and the elastic overscroll's look need a real trackpad.

## 4. Builds

`tools/builds.py` lists the Chromium Legacy releases the project knows (download URL, output
name, and what was found in each when it was last verified); `./build.sh ... 127` builds the
other one. Nothing in the patching is an absolute address:

| Patch | Found by |
|-------|----------|
| bind redirections | `gap.py` on the build: every non-weak import 10.6 lacks, every weak one libsnow exports, plus the 10.6 functions libsnow wraps |
| `%gs` TSD reads | instruction pattern over `__text` (30 sites in 124, 59 in 127) |
| availability checks, `RemoteLayerAPISupported` | function symbol, then the `__isPlatformVersionAtLeast` call / prologue inside it |
| ANGLE CGL attributes | `DisplayCGL::initialize` symbol, then every `movl $0x63/$0x3200, <mem>` it contains, decoded (124 stores through the vector's end pointer, 127 through a stack temporary) |
| ANGLE fragment uniform clamp | `GenerateCaps` symbol, then a pattern with the caps register as a wildcard (`%r12` in 124, `%rbx` in 127) |
| window host offset, `GetIsDraggableBackgroundAt` slot | `NativeWidgetNSWindowBridge`'s constructor (where it stores its 3rd argument) and the mojom interface's vtable (where the method's default implementation sits): 0x40 and 0xa8 in both builds |

`make_app.py` fails if a required site is not found and warns when a value differs from
`builds.py`.

**127.0.6494.0** (build 1303823, 2024-05-29, the newest Chromium Legacy build; still
`LSMinimumSystemVersion` 10.7). Against 124 its gap (`docs/gap-report-127.0.6494.0.txt`) has two
new hard imports, both in libsnow now: `getentropy` (10.12; 124 checked for it, 127 calls it from
`base::RandBytes`, PartitionAlloc and BoringSSL, so libsnow reads a `/dev/urandom` descriptor it
opens before any sandbox) and the private `CTFontCopyVariationAxesInternal` (blink, for variable
fonts; the public `CTFontCopyVariationAxes` returns the same). New weak imports used without a
check: `aligned_alloc` (Dawn) and `kSecAttrAccessible`/`kSecAttrAccessibleWhenUnlocked`
(passkey enclave code), also supplied. Five more selectors unknown on 10.6
(`docs/selectors-unknown-on-10.6-127.0.6494.0.txt`: ScreenCaptureKit, CoreML, NSWorkspace and
notification APIs of macOS 11+); none was reached in the tests, so libsnow adds none.
Everything else (patch sites, sandbox profiles, the window host layout) carried over.

## 5. Testing

Tested by pushing builds to a 2011 MacBook Pro (10.6.8) with the Wrightly bridge, launching,
reading `~/Library/Logs/ChromiumSnow.log` and `~/Library/Logs/DiagnosticReports`, and fixing
crashes one at a time:

1. `base::ThreadLocalStorage` returned NULL → inlined `%gs` TSD reads (fix_gs_tsd)
2. NOTREACHED in services-menu swizzle → `_NSServiceEntry -bundleIdentifier`
3. `-[NSColor redComponent]` on an sRGB colour → NSColorSpaceColor accessors
4. SIGSYS from `__pthread_chdir` → `syscall()` emulation
5. `fileport_makeport` → ENOSYS on 10.6 → in-process fileports + `--single-process`
6. Browser window hidden when the omnibox popup closed → detach child windows before ordering out
7. Camera in single-process mode: QTKit needs a CFRunLoop thread Chromium's capture thread isn't → multi-process (capture runs in its own service)
8. No microphone → CoreAudio global-scope `'stm#'` returns `'who?'` on 10.6
9. Microphone silent → the audio sync socket died in flight (10.6 unix-socket GC) → keep the fileport transfer open until acknowledged
10. Integrated title bar crashed in `_initContent` → CGRect returns need `objc_msgSend_stret`; `addSubview:positioned:` on an existing subview mis-indexes on 10.6
11. Sandboxed helpers: heap corruption → 10.6 `sandbox_set_param` bug; profile errors → the compile wrapper above; audio service aborting in the Digidesign HAL plug-in → audio service unsandboxed (until 12)
12. Sandboxed audio service: no sound, renderer logged `fileport_makefd failed` → the sandbox denied creating the fileport socket (`deny file-write* /private/tmp/libsnow-fp-…`), so the audio sync sockets never reached the renderer; the server is now started before the sandbox. Then the Digidesign plug-in's `GetCurrentProcess()` aborted in `GetOurLSSessionIDInit()` (`deny mach-lookup com.apple.SecurityServer`, then `com.apple.CoreServices.coreservicesd`) → those two lookups allowed. Checked on the MacBook Pro with the Digidesign driver loaded in the sandboxed process: WebAudio and `<audio>` playback (the output device runs exactly while the page plays), microphone capture, no crash; the remaining denials (window server lookups, a preferences write, `sysctl-write` from `sysctlbyname`) are harmless
13. `/tmp/libsnow-fp-*` sockets piled up (never unlinked) → cleanup at exit and at start
14. Link dragged over the tab strip crashed in `URLsAndTitlesFromPasteboard` → `fix_dragdrop.py`; drags from the location icon reached no window → pasteboard data written eagerly
15. GPU process replaced silently under load, exit code 0, no crash report → its IO thread
    got a Mojo message that didn't parse, and the browser channel error ended the process.
    Large Mojo messages are sent as copy-on-write out-of-line memory, and on 10.6 the GPU
    process could see the browser's later writes to that memory → `machmsg.c` (see *Mojo
    out-of-line messages*).
    Checked on the MacBook Pro (127, 1080p YouTube with `--gpu-watchdog-timeout-seconds=1`):
    - before: the GPU process was replaced in 4 of 7 runs, with 1 or 2 replacements each;
    - after: 0 of 8 runs, one GPU process each time.
16. Security review (`docs/SECURITY.md`): a probe library loaded into every process found that
    sandboxed renderers had inherited 76-108 of the browser's descriptors, the profile's
    `Login Data`, `History` and `Web Data` databases among them → `POSIX_SPAWN_CLOEXEC_DEFAULT`
    (Chromium Legacy only asks for it from 10.8) emulated; 18-19 descriptors afterwards.
17. Emoji showed as boxes → Noto Emoji registered per process; tab titles still boxes → the
    `NSFontManager` "Apple Color Emoji" wrapper; printing a page with emoji crashed the print
    compositor (variable font) → static font
18. Web notifications reported shown, never visible → `SystemNotifications` off (message center)
19. Pinch never zoomed, inertia was lost → 10.7 scroll phases and pinch begin/end in `gestures.m`; the two-finger history swipe then crashed on `trackSwipeEventWithOptions:...` → supplied by libsnow
20. On a real trackpad (the owner's test) sideways swipes in a scrolling box moved the page: the first finger event is often 0,1, and Chromium latches the gesture to a scroller that can move in the Began event's direction → `gestures.m` holds finger events back until they have moved 4 px on one axis, then sends one Began event with the sum
21. Colour emoji: Noto Color Emoji's bitmaps drawn by `CTFontDrawGlyphs` for a font that reports
    `kCTFontColorGlyphsTrait`; in PDFs they were black and white (the print compositor's copy of
    the font has no URL) → also recognized by its `head` table; ✨ ❤️ #️⃣ still came from
    Helvetica, Zapf Dingbats and Lucida Grande → `availableMembersOfFontFamily:` alias
22. A `<canvas>` printed in GPU mode came out empty or as stale memory (print preview: grey
    boxes) → 10.6's OpenGL drops the first `glReadPixels` of an IOSurface another context drew;
    `glreadback.c` (GPU 9). Checked in 124 and 127 with `Page.printToPDF` and print preview's
    Save as PDF (`window.print()` with `--kiosk-printing`), with and without emoji drawn first
    and after `getImageData`
