# v55 - fix for v54 CI link error
v54 failed to link on CI: `undefined symbol mxt_joy_axis / mxt_joy_buttons / mxt_joy_on`. The three globals had been inserted next to `#define IS(x)` which sits INSIDE a function in src/hle.c, so they were function-locals. Moved to file scope (before rd32). Verified this time with a full shared-library link (`gcc -shared ... -Wl,--no-undefined`), not only per-file compiles. Everything else = v54 (see NOTES_v54.md).
LESSON: always link-test the library objects (host, hle, com, x86, pe_loader) before delivering.
