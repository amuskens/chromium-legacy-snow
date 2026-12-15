# Roadmap

## Done
- Gap measured against real 10.6.8 binaries
- libsnow + binary patcher; Chromium 124 starts and browses on 10.6.8 (single process)

## Next
1. **Multi-process.** Cross-process fileports: a per-process service thread that hands file
   descriptors over a Unix socket (SCM_RIGHTS) on request through the Mach port. Then drop
   `--single-process`, which also brings back the V8 proxy resolver and per-tab crash isolation.
2. **Sandbox.** Check which of Chromium's seatbelt profiles 10.6's `libsandbox` accepts, then
   adapt them.
3. **GPU.** Try ANGLE's OpenGL backend on 10.6's GL 2.1 (Radeon 6490M/6750M in the 2011 MBP).
4. **Saved passwords.** "Encryption is not available": look at the keychain path.
5. **Drag and drop** with the 10.6 `dragImage:` API; **full screen** via 10.6 presentation options.
6. **Newer Chromium Legacy builds**: re-run `gap.py` and `objcsel.py` and extend libsnow.
