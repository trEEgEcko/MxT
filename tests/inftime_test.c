/* inftime_test: runs the real race-clock code (0x435ac3..0x435aea) in the reference interpreter with a stub for the delta function, stock vs NOP-patched.  build: gcc -O2 -Isrc -o inftime_test tests/inftime_test.c src/pe_loader.c src/x86.c -lm   run: ./inftime_test MANXTT.EXE */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include "x86.h"
#include "pe_loader.h"
static uint32_t rd(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static uint32_t run_once(int patched) {
    static const uint8_t sub_ins[6] = { 0x29, 0x05, 0x50, 0x85, 0x4a, 0x00 }, nops[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
    memcpy((void *)0x435ad1, patched ? nops : sub_ins, 6); x86_icache_invalidate(0x435ad1, 6);
    static x86_cpu c; memset(&c, 0, sizeof c);
    wr(0x4a1658, 0); wr(0x4a8550, 60000);
    c.r[ESP] = 0x7f000000u + 0x8000; c.eip = 0x435ac3;
    for (int i = 0; i < 200 && c.eip != 0x435aea && !c.stopped; i++) x86_run(&c, 1);
    printf("%s: eip=%08x time_ms=%u\n", patched ? "NOP  " : "stock", c.eip, rd(0x4a8550));
    return rd(0x4a8550);
}
int main(int argc, char **argv) {
    mxt_pe_info in; if (mxt_pe_load(argv[1], &in)) { puts("load fail"); return 2; }
    mmap((void *)0x7f000000u, 0x10000, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    const uint8_t stub[6] = { 0xb8, 0x10, 0, 0, 0, 0xc3 };               /* the delta function 0x453770 -> returns 16 ms */
    memcpy((void *)0x453770, stub, 6); x86_icache_invalidate(0x453770, 6);
    uint32_t a = run_once(0), b = run_once(1), c2 = run_once(0);
    int ok = a == 59984 && b == 60000 && c2 == 59984;
    printf("%s\n", ok ? "INF TIME TEST OK (stock decrements by 16, patched keeps 60000, restore works)" : "INF TIME TEST FAIL");
    return ok ? 0 : 1;
}
