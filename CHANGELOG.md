# Changelog

User-visible changes. Technical notes for every numbered build are in [docs/history/](docs/history/).

## 1.0.0 (first release; built from development build v67)

* Runs the original Windows executable on Android through an x86 interpreter and a re-implementation of the Win32 / DirectX calls it uses.
* Widescreen 1024×480 with the HUD, dialogs and messages centred.
* Race speed from about 14 fps (first version) to 55-75 fps on the test phone, using native versions of the game's hot loops that are verified against the interpreter while you play.
* Sound mixed in software and played through AAudio.
* Settings card: frame limit, texture filter (Nearest / Sharp / Bilinear / Trilinear), resolution, control opacity.
* Touch controls from custom artwork: D-pad or analog stick (with sensitivity), pedals, gear up / down, camera, Esc / Enter.
* USB / Bluetooth gamepad support with a menu cursor.
* Background music from your own folder, only during races.
* Infinite Time (practice) switch.
* Share-log button for bug reports.
* The game now stops and the process ends cleanly when you leave the app; re-creating the activity (for example plugging in a pad) no longer shows "start failed".
* App name and icon: **MXT Superbike**.
* Signed release APK with published SHA-256; the settings card shows the real version and the official source.
