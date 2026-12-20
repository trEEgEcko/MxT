# Handoff (for a fresh working session)

Give the new session: this file, the newest source tarball (or the repo), `MANXTT.EXE`, and the latest `mxt_log_*.txt` **as a file** (pasted logs are cut). Read [DEVELOPMENT.md](DEVELOPMENT.md) first for the architecture and tests.

## State (build v67, "core v67")

* Everything in the README works on the test phone (moto g stylus 5G 2023, Android 14): widescreen, sound, 13 verified native regions, settings card, analog stick + sensitivity, gamepad, music player, Infinite Time, icon, name "MXT Superbike".
* Last device log: race 48-77 fps (60.0 with the 60 fps limit), `[verify]` shows no mismatch, `[patch] infinite time ON` confirmed.
* Speed is at the game's own ceiling (~75-77 fps, same as in the menu), so further optimisation has little value.

## Open items

1. **Licence**: MIT (from the first skeleton). The copyright line still says `<your name or handle>` and must be filled in. The Issues tab is disabled on purpose; support goes through Discussions (enable it in the repo settings).
2. **Signed release**: workflow `.github/workflows/release.yml` and Gradle signing are in place (v67). Remaining: the owner creates / checks the four secrets, does a dry run, then tags (see [RELEASING.md](RELEASING.md)). Nothing in the Gradle signing or the real GitHub run has been tested yet; only the shell steps were run against stubs.
3. Decide about the generated `.inc` files and the icon artwork (see RELEASING.md "Before the first public release").
4. Optional: red "Exit game" button in the settings card; GLMANXTT.EXE / Glide support (separate project, see DEVELOPMENT.md).

## Facts worth remembering

* Game folder: `/storage/emulated/0/Download/Manx_TT_Super_Bike/`; log `mxt_log.txt` there.
* Race clock: `[0x4a8550]` in milliseconds; HUD draws it in fn 0x4394f0; decremented at 0x435a96 and 0x435ad1.
* The activity must not be re-created (config changes are declared in the manifest); the game loader is one-per-process, so leaving the app kills the process on purpose.
* `GLMANXTT.EXE` imports `glide2x.dll` (39 functions); the `Glide2x.dll` seen was dgVoodoo 1.40 (a Windows Direct3D wrapper, not usable here).

## Working style that worked

Taglish, warm but honest, short answers, shell commands one per line, tarball plus a plain statement of what was verified off-device and what was not; ask for logs as files.
