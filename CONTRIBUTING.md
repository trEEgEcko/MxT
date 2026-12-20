# Contributing

Thanks for helping. Please read this first.

1. **Never commit game files** (`MANXTT.EXE`, data, music, screenshots that show the game's copyrighted art in bulk) or any binary taken from the game.
2. Build and test as described in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md). Tests that need the game take its path as an argument; CI runs without it.
3. Keep changes small and say what you verified and what you could **not** verify (for example "type-checked only, not run on a device").
4. If you change anything that touches game memory or speed-ups, run the region, hook and fuzz tests and attach the result.
5. Follow the existing style (C99 for the native side, plain Java for the UI).

## Reporting a bug

The Issues tab is switched off on purpose; start a thread in **Discussions** instead, with: phone model, Android version, app version (Settings card header), what you did, and the log from **Settings > Tools > Share log** (it is plain text).
