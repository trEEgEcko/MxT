# MxT - Manx TT Super Bike (PC) native runner

An experimental runner for the Windows PC version of **Manx TT Super Bike** (software-renderer
build, `MANXTT.EXE`), aimed at Android. **Code only - bring your own game files.**

## Status (honest version)

This is **not** a recompilation or decompilation (yet). What exists today:

- a **PE loader** that maps the original 32-bit `MANXTT.EXE` at its preferred base address,
- an **x86 interpreter** (integer instructions + x87 FPU) that executes the original game code as-is,
- **HLE** (high-level emulation) of the Win32 / DirectDraw / DirectInput / DirectSound calls the game makes,
- a command-line test harness, `mxt_run`.

With a legitimate copy of the game, the scripted run reaches the title screen, main menu, course select,
transmission select and the start of a race (HUD, course map, speedometer), on a Moto G Stylus 5G (2023) under Termux.

Not done yet:

- no window or live display: frames are written to `.bmp` files for inspection,
- no sound (DirectSound is stubbed), no joystick, no multiplayer (DirectPlay is refused),
- no real touch input yet (keys are injected by script with `-k`),
- speed: a 450-frame scripted run took roughly 30+ seconds on the phone (about 1.86 billion emulated
  instructions, user-timed estimate), which is below real time; the interpreter is not optimised,
- only the software build (`MANXTT.EXE`) is targeted; the Glide build (`GLMANXTT.EXE`) is not supported.

Static recompilation of hot functions is a possible later step for speed; it has not been started.

## What is in this repo

- `src/pe_loader.*` - maps the PE image at 0x400000.
- `src/x86.*` - the interpreter (flat 32-bit model, segment registers ignored, double-precision x87).
- `src/hle.*` - Win32 API replacements (files with case-insensitive paths, timers, registry stubs, ...).
- `src/com.*` - fake DirectDraw / DirectInput / DirectSound objects (8-bit palettized surfaces).
- `src/run_main.c` - `mxt_run` harness. `src/main.c` - build stub.
- `tools/` - hash check, leak check, import listing, `map_iat_calls.py`.

## What is NOT in this repo (on purpose)

No game executables, DLLs, data files, screenshots, frame dumps, disassembly or generated output.
`generated/` and `cache/` are git-ignored. Run `tools/leak_check.py` before sharing any build.
Frame dumps contain the game's artwork - never commit them.

## Build and run (Termux or Linux)

```
clang -O1 -Wall -o generated/mxt_run src/run_main.c src/x86.c src/hle.c src/pe_loader.c src/com.c -lm
./generated/mxt_run /path/to/MANXTT.EXE 3000000000 -f 450 -k 20:1c:4 -k 120:1c:4 -e 30 -d generated/last.bmp
```

Options: `-t` trace API calls, `-f N` stop after N frames, `-d file.bmp` save the last frame,
`-e N` save a frame every N frames to `generated/f_NNNN.bmp`, `-k frame:scancode_hex:hold` hold a
DirectInput key (`1c` = Enter). `mxt_run` is not wired into CMake/CI yet.

Your game folder must contain `MANXTT.EXE` and the `DATA`, `ENGLISH`, `PICS` folders next to it.

## Credits and disclosure

Project owner, testing on real hardware and direction: **trEEgEcko**.
The code in this repo was written with AI assistance (Claude, by Anthropic), step by step, and tested on
the owner's device. Manx TT Super Bike belongs to its respective rights holders; this project is not
affiliated with or endorsed by them.

License: MIT (see `LICENSE`).
