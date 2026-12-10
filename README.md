# Manx TT Super Bike - native port (work in progress)

A community effort to run the Windows PC version of **Manx TT Super Bike** natively
(starting with Android), with correct aspect ratio, fullscreen and, later, widescreen.

**This repository contains no game code, data or executables.** You must supply your own
legally obtained copy of the game. On first launch the runtime reads *your* `MANXTT.EXE`,
checks it against the supported SHA-256 in `tools/known_hashes.json`, and builds everything
locally. Nothing derived from the original files is ever committed or distributed.

## Status
- [x] Recon of the original executables
- [x] Repo hygiene tools (hash check, leak check, pre-commit guard)
- [ ] Loader + x86 runtime
- [ ] Win32 / DirectDraw / DirectSound / DirectInput shims
- [ ] Boot to menu, then race
- [ ] Android host, fullscreen + aspect ratio
- [ ] Widescreen (stretch goal)

## Target
`MANXTT.EXE` (software renderer). The Glide build (`GLMANXTT.EXE`) is a possible later addition.

## Quick start (developers)
```
python3 tools/test_tools.py                       # self-tests, no game files needed
python3 tools/verify_exe.py /path/to/MANXTT.EXE   # is your exe supported?
python3 tools/pe_imports.py /path/to/MANXTT.EXE   # list what it imports
```
See `SETUP_GITHUB.md` to publish and maintain this repo, and `docs/ARCHITECTURE.md` for the plan.
