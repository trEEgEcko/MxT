# Architecture and plan

## Ground rules
1. The repo is **code only**. No exe, dll, data, disassembly or lifted output is committed.
2. The user supplies their own `MANXTT.EXE`. It is verified by SHA-256 (`tools/known_hashes.json`).
3. Anything generated from the exe lives in `generated/` or `cache/` (git-ignored) on the user's machine.
4. `tools/leak_check.py` must pass on every build output before a release.

## Layers
| Layer | What it does |
|---|---|
| Loader | Reads the user's exe, maps its sections at the original addresses (relocation table is present), verifies the hash. |
| Runtime | Guest CPU state (registers, flags, x87 stack) and memory image. x87 must be exact enough that physics and ghost laps stay in sync. |
| Code | Translated (later: hand-decompiled) game functions. Roughly 800-1000 functions; Watcom switch tables are `jmp cs:[eax+table]`. |
| Win32 shims | kernel32, user32, gdi32, advapi32 (registry -> config file), winmm (timers, joystick, CD volume), ole32 (CoCreateInstance). See `docs/IMPORTS_MANXTT.md`. |
| DDraw shim | One `DirectDrawCreate` entry, then COM vtables. Game renders into an 8-bit palettized surface; shim converts palette -> RGBA and presents. |
| DSound / DInput shims | COM vtables, backed by SDL audio / input (Android touch + gamepad). |
| Frontend | SDL3 or Android activity. Fullscreen, integer or aspect-correct scaling, sharp or smooth filter. |

## The CD check
The original asks for its CD at startup. In this port the runtime points the game at the user's data folder instead of a drive letter.

## Milestones
1. Boot past init with stubbed APIs.
2. Stable main loop, window shows the frame.
3. Menu, then a race. Input, audio.
4. Compare frames against the game's own `MANX####.bmp` screenshots.
5. Android build, fullscreen, aspect ratio.
6. Widescreen (projection, clipping, HUD anchoring) - stretch goal.
7. Optional: Glide build with our own shim (39 calls) for hi-res.

## Testing idea
Same course, same weather, same start position: capture frames from the original (in Winlator) and from this port, then diff them.
