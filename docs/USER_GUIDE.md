# User guide

## 1. Set up the game folder

1. On a PC (or from your own backup) take the installed game folder. It must contain `MANXTT.EXE` and the data files that sit next to it.
2. Copy the whole folder content to **`Download/Manx_TT_Super_Bike/`** on the phone's internal storage.
3. Start MXT Superbike. The first time, Android asks for **All files access**: allow it and return to the app. The app only reads your game folder and music folder and writes its own settings and log there.

If something is missing, the app says what it could not find (for example `Not found: .../MANXTT.EXE`).

## 2. Controls

| Control | What it does |
|---|---|
| Hexagon D-pad (left / right) **or** analog stick | steer (choose in Settings > Controls) |
| Pedals, right side | brake and gas |
| Up / Down arrows | gear up / gear down (manual transmission); they send the Up / Down arrow keys |
| Camera icon | change view |
| Menu icon, Esc, Enter (top right) | settings card, Escape, Enter |
| Tap on screen in menus | acts as a mouse click |

**Gamepad** (USB / Bluetooth): A or R2 = gas, B or L2 = brake, X = view, R1 or D-pad up = gear up, L1 or D-pad down = gear down, Start or Y = Enter, Select = Esc, left stick or D-pad left / right = steer. In menus the stick or D-pad moves a cursor and A clicks. With a pad connected the touch race controls hide (change with *Touch controls with a pad*).

## 3. Settings card (menu icon, top right)

**Video**
* *Frame limit*: Off, 60, 45 or 30 fps. A limit saves battery and heat.
* *Texture filter*: Nearest (blocky), **Sharp** (default; crisp but smooth edges), Bilinear, Trilinear.
* *Resolution*: Native, 720p, 480p (not used by Sharp, which picks its own size).
* *Control opacity*: Low, Medium, High.

**Controls**
* *Steering (touch)*: D-pad or Analog.
* *Touch controls with a pad*: Auto (hide while a pad is connected) or Always.
* *Analog sensitivity*: drag the slider; 1.0x is the default. Higher means less thumb movement for full lock.

**Music**
* *Background music*: On or Off. Plays only while a race is running.
* *Music volume*, *Music folder* (**Choose folder**), **Next track**.
* Supported files: mp3, m4a, ogg, wav, flac, aac. If no folder is chosen the app looks in `Download/Manx_TT_Super_Bike/music/`. Use your own music files.

**Tools**
* *Infinite time*: stops the race clock (practice mode). Time extensions still work.
* *Share log*: sends the last part of the log as text, for bug reports.

## 4. Troubleshooting

* **Black screen / "Allow 'All files access'"**: grant the permission in Android settings, then reopen the app.
* **"Not found: ...MANXTT.EXE"**: check the folder name and spelling (`Download/Manx_TT_Super_Bike/`).
* **"App not installed" / conflicts with an existing package**: an older test build with a different signature is installed. Uninstall it first (your game folder and music are not touched), then install the release.
* **Slow or hot phone**: set *Frame limit* to 60 or 45 and *Resolution* to 720p; avoid Trilinear at Native.
* **No music**: choose the folder again and check the track count shown under *Music folder*.
* **Something else**: start a thread in Discussions and attach the log from *Share log* (see [CONTRIBUTING.md](../CONTRIBUTING.md)).

## 5. Advanced: switch files

Create an empty file with one of these names in the game folder to change behaviour (delete it to undo):

| File | Effect |
|---|---|
| `mxt_hooks_off` | no native speed-ups at all (very slow, for diagnosis) |
| `mxt_regions_off` | only the four basic texture-mapper loops are accelerated |
| `mxt_hooks_verify` | check **every** native call against the interpreter (slow; for testing) |
| `mxt_sound_off` | silence |
| `mxt_dlg_off`, `mxt_msg_off` | switch off dialog / message re-centring |
| `mxt_trace_on` | extra layout trace lines in the log (developers) |
| `mxt_prof_auto`, `mxt_prof_now` | start a 12 s profile (45 s into each race / immediately) |

The log is `mxt_log.txt` in the game folder (the previous run is kept as `mxt_log_prev.txt`).
