# v36 - crash catcher, leak fixes, better profiler  (from v35)

Why: the v35 log ends right after "racing 0 -> 1" of the SECOND race with no "game stopped" line = hard native crash (SIGSEGV).
Guest pointers are host pointers and nothing caught a fault. The guest heap was a 64 MB bump allocator with no bounds check
and no free; surface slots (128) and sound-buffer slots (64) were never reclaimed (~8 surface slots + a few MB burnt per
menu->race cycle).

## Changes
* host.c   crash catcher: SIGSEGV/BUS/ILL/FPE on the game thread -> log (exact guest instruction + code bytes, regs, stack top,
           last 8 API/COM calls, heap + slot use) and a clean stop; the UI shows "Stopped: CRASH ...". Other threads chain to the old handler.
           fps line + racing transitions now print heap and live surface/sound-buffer counts.
           profiler: also prints the slow-path opcode histogram and a hex dump of the 8 hottest 256-byte code blocks.
* hle.c    heap: 128 MB, bounds-checked (fails with a log line instead of overrunning), best-fit free list with splitting, coalescing and
           top trimming; VirtualFree(MEM_RELEASE)/GlobalFree really free; reused memory is zeroed. A pressure hook lets COM release dead objects.
* com.c    surfaces / sound buffers are recycled ONLY when a slot or heap would otherwise run out, and only if the game released them
           completely (refcount 0). QueryInterface / GetAttachedSurface / GetGDISurface now AddRef like real COM so that is sound.
           Guest-supplied surface/sound-buffer pointers are validated (stale/garbage -> ignored instead of indexing out of range).
* x86      x86_cpu.last_eip (exact faulting instruction). One store per instruction.
* tests    mkpe.py + crash_test.c (synthetic PE through the real host thread: null / churn / leak / frag / spin),
           com_test.c (1500 surface create/release cycles, QI survivor, shared sound buffers). fuzz_x86 unchanged: 0 mismatches.

## NOT done (needs data from a real run)
Race speed: ~3.3 fps vs ~75 in menus. Profile says ~44% of race time is in 0x46e500-0x46e700 and ~16% in 0x46d900-0x46dd00,
neither hooked (the old hooks 0x473cc2 / 0x457f31 are now cold). The next [prof] report prints the code bytes of those blocks
and the slow-path opcode histogram, which is what is needed to write the next native hook.

## v37 (merge)
v36 as above + race-hook switch: create an empty file mxt_hooks_off in the game folder to leave the texture-block and slot-scan hooks (0x473cc2, 0x457f31) off, for diagnosing crashes.

## v38
Fix: the profiler (and the crash report) range-checked guest ebp/esp with 32-bit arithmetic; ebp=0xfffffffe wrapped (bp+8 -> 6), passed the check, and the frame-pointer walk read address 2 on the HOST thread = the v35/v37 crash during the first profile window. Now 64-bit.
