# MXT Superbike

Play your own copy of the 1995 PC racing game **Manx TT Super Bike** on an Android phone, in widescreen, with touch controls, gamepad support and a settings card.

MXT Superbike is an *open source runner*: it does **not** contain the game. You bring `MANXTT.EXE` and the game data from a copy you own.

> **Official downloads only:** [GitHub Releases](https://github.com/trEEgEcko/MxT/releases). Re-packaged copies on third-party APK sites are not ours and may contain ads or malware. See [SECURITY.md](SECURITY.md) to verify a download.

## What you need

* An Android 8.0+ phone with a 64-bit ARM processor (arm64-v8a). Developed and tested on a Motorola moto g stylus 5G (2023), Android 14.
* **Your own copy of the game**: the original Windows `MANXTT.EXE` plus its data files, copied into
  `Download/Manx_TT_Super_Bike/` (internal storage).
* The supported executable is the software-rendered `MANXTT.EXE`, 590,336 bytes, SHA-256
  `6d87e268e3dde026fdc7f6467abef27929774d1c1e89ee7b891ea426b5cffe56`. Other builds may start, but the speed-ups only switch on for this one. The 3dfx Glide build (`GLMANXTT.EXE`) is not supported.

## Features

* Runs the original executable through our own x86 interpreter and a re-implementation of the Win32 / DirectDraw / DirectInput / DirectSound calls the game uses. The file on disk is never modified.
* **Widescreen 1024×480** with the HUD, dialogs and messages re-centred (patched in memory at run time).
* **Speed**: hot loops run as native code that is checked against the interpreter while you play. On the test phone a race went from about 14 fps (first version) to 55-75 fps.
* **Sound**: the game's DirectSound buffers are mixed in software and played through AAudio.
* **Display options**: texture filter (Nearest / Sharp / Bilinear / Trilinear), resolution (Native / 720p / 480p), frame limit (Off / 60 / 45 / 30), control opacity.
* **Controls**: on-screen D-pad *or* analog stick (with a sensitivity slider), brake and gas pedals, gear up / down, camera, Esc / Enter; USB or Bluetooth gamepads.
* **Background music** from your own folder of audio files, played only during races.
* **Infinite Time** switch (practice / cheat) in the Tools tab.

## Quick start

1. Install the APK from Releases (allow installs from your browser or file manager when Android asks).
2. Copy the game folder to `Download/Manx_TT_Super_Bike/`.
3. Open **MXT Superbike**. When asked, allow **All files access** (needed to read the game folder and your music), then come back to the app.
4. Tap the round menu icon (top right) for the settings card.

More detail: [docs/USER_GUIDE.md](docs/USER_GUIDE.md).

## Help and feedback

Questions and bug reports: use the repository's **Discussions** tab. Please attach the log from *Settings > Tools > Share log* (see [CONTRIBUTING.md](CONTRIBUTING.md)).

## Known limitations

* Only the supported executable above is accelerated; only tested on one phone model.
* Not supported: the Glide build, network / link play, playing CD-audio from a disc (use the Music tab with your own files).
* Some rarely used game paths are not covered by the speed-ups and run slower.

## Building

Debug APKs are built by GitHub Actions (`.github/workflows`) without any game files. Details, tests and the source map are in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Legal

MXT Superbike is an independent project, not affiliated with or endorsed by the owners of Manx TT Super Bike. Game names and trademarks belong to their owners. No game code or assets are shipped in the APK. See [NOTICE.md](NOTICE.md), [PRIVACY.md](PRIVACY.md) and the [LICENSE](LICENSE).
