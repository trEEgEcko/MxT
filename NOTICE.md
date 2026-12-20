# Notice

**Independent project.** MXT Superbike is not affiliated with, authorised or endorsed by the owners of *Manx TT Super Bike*. Game and company names are trademarks of their respective owners and are used only to say what the software is compatible with.

**No game content is distributed.** The APK and this repository contain no executable, art, sound or data from the original game. You must supply `MANXTT.EXE` and the game data from a copy you own. Likewise no music is included; the music player plays files you provide.

**How it works.** The app interprets the game's x86 code and re-implements the operating-system and DirectX calls it makes, so that software you already own can run on another platform. Widescreen and layout changes are applied to the game *in memory* at run time; the file on disk is never changed.

**Generated source files.** `src/x86_regions.inc` and `src/x86_persp.inc` are produced by `tools/gen_regions.py` and `tools/gen_span_hooks.py` from the author's own copy of `MANXTT.EXE`. They are mechanical native-code versions of a few inner loops of the game and are guarded by a checksum of the original code, so they only run on the supported executable. If you are a rights holder and have a concern about these files, please contact the maintainer (GitHub: @trEEgEcko, for example through a private report on the Security tab) and they will be reviewed promptly.

**Name and artwork.** The MIT licence covers the source code. Please do not present a modified or re-packaged build under the name "MXT Superbike" or with its icon; choose your own name and icon for forks, and keep the copyright and licence notice.

**Artwork.** The app icon and the on-screen control graphics were supplied by the project owner. Contributors must not add third-party artwork or logos without permission.

**No warranty.** The software is provided "as is", without warranty of any kind. See the [LICENSE](LICENSE) for the terms that apply to the source code.
