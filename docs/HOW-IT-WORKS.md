# How it works

## 1. Measuring the gap

`tools/gap.py` reads every Mach-O in the Chromium Legacy app (`tools/macho.py` parses load
commands, dyld bind/lazy-bind opcodes and export tries) and checks each import against the
real 10.6.8 binaries, following re-exports through the umbrella frameworks. Result for
124.0.6367.207.1 (`docs/gap-report.txt`):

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
| `objc_arc.c` | `objc_retain`/`release`/`autorelease`/pool push-pop etc. Zeroing weak references use an associated "sentinel" object that clears the `__weak` slots when the target is deallocated. |
| `libc.c` | `strnlen`, `wcsdup`, `arc4random_buf`, `getsectiondata`, `abort_report_np`, sandbox stubs, `posix_spawn` helpers, `syscall()` (emulates `__pthread_chdir`/`__pthread_fchdir`), SIGSYS → ignored, `mach_error_string` that never returns NULL. |
| `fileport.c` | Fileports across processes. `fileport_makeport` keeps a dup of the fd under a new Mach receive right in a port set served by a thread. `fileport_makefd` in another process sends a request to that port, gets the owner's pid and a one-time token, connects to the owner's `/tmp/libsnow-fp-<uid>-<pid>` socket and receives the fd with SCM_RIGHTS. The owner keeps the fd open until the receiver acknowledges, so 10.6's unix-socket garbage collector can't discard an in-flight socket (the audio sync socket). |
| `avcapture.m` | The AVFoundation capture classes Chromium uses, on QTKit: devices, formats, session, input, video data output. Frames arrive as stand-in sample buffers that libsnow's CoreMedia functions read. |
| `coreaudio.c` | 10.6 answers `'who?'` for a device's stream list in the global scope; the wrapper combines the input- and output-scope answers. |
| `titlebar.c` | The 10.10 full-size content view on 10.6's `NSThemeFrame` for Chromium's `BrowserWindowFrame`: content rect = frame, no title string, traffic lights centred in the tab strip and kept above the layer-backed content (the frame view becomes layer-backed), `-[NSWindow performWindowDragWithEvent:]`, and dragging from the tab strip by asking Chromium's window host `GetIsDraggableBackgroundAt` (vtable slot `0xa8`). Also adds `_resizeDirectionForMouseLocation:` (10.7), which Chromium's frame view calls on every click. |
| `sandbox.c` | `sandbox_init_with_parameters` (10.7) from 10.6's libsandbox; a correct `sandbox_set_param` (10.6's grows its array in bytes, not pointers, and corrupts the heap); a 4-field profile for `sandbox_apply`; and a compile wrapper that adapts profiles to 10.6: unbound filters → match-nothing, unbound operations → harmless operation with match-nothing filters, `subpath` without trailing slash, shm-name/socket-domain filters removed, allow rules 10.6 rejects dropped, libsnow's fileport sockets allowed. The audio profile is replaced by `(allow default)` unless `SNOW_SANDBOX_AUDIO=1`. |
| `frameworks.c` | `CTFontDrawGlyphs` via `CGContextShowGlyphsAtPositions`, web-font descriptors from data, Security and LaunchServices fallbacks, CoreMedia stubs. |
| `compat.m` | Stub classes (NSPopover, NSDraggingItem, CIDetector, AVCapture*), string constants, 10.7 methods added at load (only where 10.6 doesn't respond), NSColorSpaceColor component accessors, private AppKit hooks Chromium swizzles, child-window ordering fix. |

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
`mov $1,%eax`), so the tab strip leaves room for the traffic lights.

`tools/verify_app.py` re-checks that every non-weak import resolves on 10.6 + libsnow.

## 4. Testing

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
11. Sandboxed helpers: heap corruption → 10.6 `sandbox_set_param` bug; profile errors → the compile wrapper above; audio service aborting in the Digidesign HAL plug-in → audio service unsandboxed
