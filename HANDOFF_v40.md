# HANDOFF (state at v40) - read this first

Project: Manx TT Super Bike running on Android through a custom x86 + Win32/DirectDraw layer (`src/`).
Repo rules: NO game files, NO disassembly listings, NO profiler logs with code bytes (`mxt_log.txt`, `draw.txt`) in git.
The user is quota-limited and works from a phone (Termux). Keep every reply short, give Termux commands ONE LINE PER COMMAND.
Language: Taglish, friendly ("kapatid").

## Where things stand
| Ver | What |
|-----|------|
| v36 | crash catcher (SIGSEGV on game thread -> `[crash]` log + clean stop), heap bounds/free list/coalescing, surface + sound-buffer recycling under pressure, profiler prints slow-opcode histogram + hex of hot blocks |
| v38 | v36 + `mxt_hooks_off` toggle + 64-bit overflow fixes. Race speed ~10-14 fps (was ~3) |
| v39-trace | opt-in layout tracer (file `mxt_trace_on` in game folder): logs distinct SetRect (0x455720), LineAdd (0x456cd0), LineDraw (0x4577f0) |
| v40 | 2D draw tracer: every call of the draw method (vtable+0x8c of object at 0x48e940; x=ebx, y=ecx, sprite=edx, scale float at [esp]) is counted while a PROF window runs; printed as `[draw]` lines at the end of the window |

Verified for v40 (off-device): builds with the chk.sh compile line, fuzz 300k programs 0 mismatches, tests/com_test, tests/crash_test (null/churn/leak/frag/spin) all OK.
NOT verifiable off-device: the golden test `bash chk.sh` (needs the user's game data) - the user runs it in Termux, must print PASS.

## The open bug: dialogs are not centred
* Main menu EXIT dialog ("ARE YOU SURE YOU WANT TO EXIT?", YES, NO): text is ~192 px too far RIGHT (clipped at the right edge of the 640 area).
* In race PAUSED menu and "ARE YOU SURE YOU WANT TO QUIT?": text is ~192 px too far LEFT (centre ~320 instead of 512 of the 1024 picture).
* 192 = (1024 - 640) / 2. The menus only draw in the left 640 columns of the 1024-wide surface; the Java side shows them centred.
* Text centring formula in the game: x = box.x0 + ((box.x1 - box.x0) - linewidth) / 2 (code around 0x4575e4..0x457612).
* Trace result (v39, main-menu dialog): text box = x0=18 y0=0 x1=622 y1=480  -> centre 320. So the BOX IS CORRECT. The wrong +192 is
  added later, at draw time. LineDraw (0x4577f0) never fired, so text is not drawn through it. All 2D goes through the vtable+0x8c method (v40 tracer).
* Earlier hypothesis "box uses screen width 1024" is REFUTED.
* Facts: screen size words live at 0x48e960 (W) / 0x48e964 (H) and 0x48e98c / 0x48e990; most menu SetRects are hardcoded 0,0,640,480;
  string ids are language-selected (0x1f40+lang); the quit/exit text objects use the same text-box library (0x456xxx-0x457xxx).

## Next experiment (needs the user)
v40 in `~/MxT` (check: `grep -o "core v[0-9a-z-]*" ~/MxT/src/host.c` -> core v40). Build the APK the usual way (CI or user's own steps - unknown, ask once).
In game, keep `mxt_trace_on` present, then for each dialog press PROF and wait ~15 s:
1. Main Menu -> EXIT dialog open -> PROF -> wait -> NO
2. Race -> ESC (PAUSED) -> PROF -> wait
3. EXIT (quit confirm) -> PROF -> wait
Then, BEFORE restarting the game, in Termux (one line each):
```
cd ~/storage/downloads/Manx_TT_Super_Bike
grep '\[draw\]' mxt_log.txt > ~/draw.txt
grep '\[trace\] LineAdd' mxt_log.txt > ~/lineadd.txt
wc -l ~/draw.txt ~/lineadd.txt
cp ~/draw.txt ~/lineadd.txt ~/storage/downloads/
```
The user uploads draw.txt and lineadd.txt.

## How to read the result
* Compare the x passed to the draw method for the dialog glyphs with the box centre (320 menu / what the race box is).
  - If x is already ~ +192 off in the `[draw]` lines -> the code that computes the line x is wrong: find the caller (the `site` column is the call-site address) and patch the constant/offset there.
  - If x is right but the picture is shifted -> something inside the draw method (object at 0x48e940) adds an origin/viewport x offset. Look for that field and decide per mode (menu: 0, race: +192).
* Implement the fix as a byte-checked patch group in `src/host.c` `apply_inmem_patches()` (same style as the existing `wide` / `hud` groups: address, length, expected bytes, new bytes; skipped if bytes differ), or as a native hook in `src/x86_fill.inc`.
* Test: `bash chk.sh` must still PASS (golden hash) unless the fix intentionally changes rendering - then say so and explain which hashes change.
* Also run off-device: `tests/fuzz_x86.c`, `tests/com_test.c`, `tests/crash_test.c` with `tests/mkpe.py` (modes null churn leak frag spin).

## Termux basics for this user
```
cd ~/MxT
export EXE=~/storage/downloads/Manx_TT_Super_Bike/MANXTT.EXE
export K="-k 20:1c:4 -k 120:1c:4 -k 170:1c:4 -k 220:1c:4 -k 270:1c:4"
bash chk.sh
```
chk.sh builds `generated/mxt_run` from src/run_main.c x86.c hle.c pe_loader.c com.c with clang, runs the EXE, diffs hashes against tests/golden_manxtt_v1.txt, prints PASS.
Variables are lost when Termux restarts - export them again. Always `cp -r ~/MxT ~/MxT_backup` before extracting a new tarball over it.

## Other known facts
* Race speed: remaining time is in the texture mapper (~0x46cb00-0x46f100); slow-path opcodes are only ~0.3%. Hot loop at 0x46e500-0x46e700 not yet hooked natively.
* A caught crash at guest eip 0046de88 (fault addr 2, i.e. a bad texel pointer in the rasterizer) was seen once at 247 km/h in v38; its `[crash]` register block was never captured. If it recurs, ask for the `[crash]` lines.
* Unknowns: how the APK is built (SETUP_GITHUB.md mentions CI, tools/ has no build script); ask the user once and record the answer here.
