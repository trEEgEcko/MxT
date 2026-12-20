# Development guide

## How it works

The game (`MANXTT.EXE`, a 32-bit Windows program) is mapped into memory at its preferred address by our PE loader and executed by our own **x86 interpreter**. The Win32, DirectDraw, DirectInput, DirectSound and WinMM functions it imports are re-implemented ("HLE") in C. About 95 % of the run time is guest code, so speed comes from replacing hot guest loops by native code (see below). The Android app is a thin Java UI around the native library `libmxt.so`.

## Source map

| Path | Content |
|---|---|
| `src/host.c` | game thread, in-memory patches (widescreen, layout, Infinite Time), frame snapshot, crash catcher, profilers, switch files |
| `src/x86.c`, `x86_fast.inc` | interpreter (decoded-instruction cache, lazy flags, x87) |
| `src/x86_fill.inc` | hook installation and the verification driver for native hooks |
| `src/x86_persp.inc`, `src/x86_regions.inc` | **generated** native hooks (see below), do not edit |
| `src/com.c` | DirectDraw / DirectInput / DirectSound objects, software mixer, frame limiter |
| `src/hle.c` | Win32 API, WinMM joystick emulation |
| `src/pe_loader.c` | PE loader |
| `android/app/src/main/java/.../MainActivity.java` | UI: canvas drawing, touch, gamepad, settings card, music player |
| `android/app/src/main/cpp/jni_bridge.c` | JNI, AAudio output |
| `tools/` | generators for the native hooks |
| `tests/` | host tests (see below) |

## Native speed-ups and their safety net

* **Regions** (`tools/gen_regions.py`): whole functions / scanline loops of the game are translated to C. Instructions the generator cannot translate are executed by the reference interpreter inside the region, so any function can be covered.
* Every hook is guarded by a **CRC32 of the original code**; a different executable simply gets no hooks.
* While playing, hooks are **verified against the reference interpreter**: the pixel loops by sampling, the other regions by *novelty* (each basic block is checked on its first three executions, using a write journal and rollback). A mismatch switches that region off and logs `[verify] MISMATCH`. `mxt_hooks_verify` checks every call.
* Calls longer than 150 000 guest instructions are not verified (they cost ~80 ms in the reference run) except the first 12 of a region.

## In-memory patches

`apply_inmem_patches()` in `host.c` patches the loaded image: 1024×480 Hor+ mode, lap-panel move and dialog / message centring. Region code is generated from the *patched* bytes (the generator reads the patch tables from `host.c`) so that the run-time CRC matches. *Infinite Time* NOPs the two `sub [0x4a8550], eax` race-clock decrements (0x435a96, 0x435ad1) at a frame boundary.

## Build

* CI: GitHub Actions builds a debug APK without any game files (Gradle + NDK 26.1.10909125 + CMake 3.22.1, `arm64-v8a`, minSdk 26).
* Local: `gradle -p android assembleDebug`.
* Before delivering anything native, **link-test the whole library**: compile `host hle com x86 pe_loader` with `-fPIC` and link with `-shared -Wl,--no-undefined`. (Per-file compiles miss undefined symbols.)

## Tests (host, need only `MANXTT.EXE` as an argument)

```
gcc -O2 -Isrc -o hook_test tests/hook_test.c src/x86.c src/pe_loader.c -lm && ./hook_test MANXTT.EXE 3000
gcc -O2 -Isrc '-DRGCOV(a)=rgcov(a)' -o region_test tests/region_test.c src/x86.c src/pe_loader.c -lm && ./region_test MANXTT.EXE 400 scan_o2
gcc -O2 -Isrc -o fuzz_x86 tests/fuzz_x86.c src/x86.c src/pe_loader.c -lm && ./fuzz_x86 20000
gcc -O2 -Isrc -o inftime_test tests/inftime_test.c src/pe_loader.c src/x86.c -lm && ./inftime_test MANXTT.EXE
gcc -O2 -Isrc -o audio_test tests/audio_test.c src/com.c src/hle.c src/x86.c src/pe_loader.c -lm -lpthread && ./audio_test
```

`region_test` runs one region at a time (random states; some regions are hard to reach, so the on-device novelty verify is the real check). `tests/LayoutProbe.java` prints the real settings-card layout against hand-written Android stubs (not in the repo).

## Regenerating the generated files

```
python3 tools/gen_span_hooks.py MANXTT.EXE > src/x86_persp.inc
python3 tools/gen_regions.py MANXTT.EXE > src/x86_regions.inc
```
(needs `objdump`; see [NOTICE.md](../NOTICE.md) about these files).

## Working notes

* The project grew in numbered builds; per-build notes are in [`docs/history/`](history/). The current status and next steps are in [HANDOFF.md](HANDOFF.md).
* Lessons that cost time: profile by *time* not by dispatch count; compare builds on the same part of the track; check your test before blaming the hook; never claim a speed-up before a device log shows it; always bump the version for every delivered build; draw UI previews from the real layout code, not from the intended layout.
* Idea, not started: the Glide build (`GLMANXTT.EXE`, 39 imports from `glide2x.dll`) could be run by implementing those calls on OpenGL ES. It would move the pixel work to the GPU; `grLfbLock` (direct frame-buffer access) is the awkward part. It is a separate project.
