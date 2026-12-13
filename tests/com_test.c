/* com_test: drives the fake DirectDraw / DirectSound objects directly (no game needed) through many create/release cycles,
 * like the game does on every menu -> race -> menu switch, and checks that slots and heap are recycled, that objects still
 * referenced (via QueryInterface) are never recycled, and that duplicated sound buffers keep their shared memory.
 * build: cc -O2 -Isrc -o com_test tests/com_test.c src/com.c src/hle.c src/x86.c src/pe_loader.c -lm   run: ./com_test */
#define _GNU_SOURCE
#include "hle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/mman.h>
#define STK 0x2f0000u
static uint32_t rd(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static uint32_t call(const char *name, int na, ...) {      /* na includes `this`; stdcall, args pushed right to left */
    x86_cpu c; memset(&c, 0, sizeof c); va_list ap; va_start(ap, na);
    uint32_t esp = STK + 0x1f000 - 4 * (uint32_t)na;
    for (int i = 0; i < na; i++) wr(esp + 4 * (uint32_t)i, va_arg(ap, uint32_t));
    va_end(ap);
    esp -= 4; wr(esp, 0x12345678u);                     /* return address */
    c.r[ESP] = esp; (void)esp;
    uint32_t base = esp + 4; (void)base;
    /* mxt_com_call reads args at esp+4+4*i, i.e. this at esp+4: lay out as [ret][this][a1]... */
    memmove((void *)(uintptr_t)(esp + 4), (void *)(uintptr_t)(esp + 4), 4 * (size_t)na);
    mxt_com_call(&c, name, na);
    return c.r[EAX];
}
static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t DESC = STK + 0x100, OUT = STK + 0x300, SCRATCH = STK + 0x400;
static uint32_t mk_surface(uint32_t dd, int primary_with_back, uint32_t w, uint32_t h, uint32_t caps) {
    memset((void *)(uintptr_t)DESC, 0, 128); wr(DESC, 108);
    if (primary_with_back) { wr(DESC + 4, 1 | 0x20); wr(DESC + 20, 1); wr(DESC + 104, 0x200 | 0x8 | 0x20); }
    else { wr(DESC + 4, 1 | 2 | 4); wr(DESC + 8, h); wr(DESC + 12, w); wr(DESC + 104, caps); }
    wr(OUT, 0);
    uint32_t r = call("IDirectDraw::CreateSurface", 4, dd, DESC, OUT, 0);
    return r == 0 ? rd(OUT) : 0;
}
int main(void) {
    mmap((void *)STK, 0x20000, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    mxt_pe_info in; memset(&in, 0, sizeof in); if (mxt_hle_init(&in)) { printf("heap init failed\n"); return 2; }
    uint32_t dd = mxt_com_new_dd(); CHECK(dd, "no DD object");
    uint32_t survivor = 0; int created = 0, create_fail = 0;
    uint32_t maxheap = 0, hu, hf, ht;
    for (int cycle = 0; cycle < 300; cycle++) {
        call("IDirectDraw::SetDisplayMode", 4, dd, 1024, 480, 16);
        uint32_t prim = mk_surface(dd, 1, 0, 0, 0), s[4];
        for (int k = 0; k < 4; k++) s[k] = mk_surface(dd, 0, 1024, 480, 0x840);
        created += 5; if (!prim) create_fail++; for (int k = 0; k < 4; k++) if (!s[k]) create_fail++;
        CHECK(prim && s[0] && s[1] && s[2] && s[3], "cycle %d: CreateSurface failed (prim %x)", cycle, prim);
        if (!prim || !s[0] || !s[1]) break;
        /* the previous cycle's survivor must still be a live surface even though we are under slot/heap pressure */
        if (survivor) { CHECK(rd(survivor + 8) == 1, "cycle %d: a surface that was still referenced got recycled (kind %x)", cycle, rd(survivor + 8));
                        call("IDirectDrawSurface::Release", 1, survivor); survivor = 0; }
        /* back buffer via GetAttachedSurface (AddRef'd like real COM), then use a surface */
        wr(OUT, 0); CHECK(call("IDirectDrawSurface::GetAttachedSurface", 3, prim, 0, OUT) == 0, "no attached surface");
        uint32_t back = rd(OUT); CHECK(back && rd(back + 4) == 2, "attached surface refcount %u (want 2)", back ? rd(back + 4) : 0);
        call("IDirectDrawSurface::Blt", 6, s[1], 0, s[0], 0, 0, 0);
        /* QueryInterface for IDirectDrawSurface2 on s[0], then release the ORIGINAL pointer: object must stay alive */
        wr(SCRATCH, 0x57805885u); wr(SCRATCH + 16, 0);
        CHECK(call("IDirectDrawSurface::QueryInterface", 3, s[0], SCRATCH, SCRATCH + 16) == 0, "QI failed");
        CHECK(rd(s[0] + 4) == 2, "QI did not AddRef (refcount %u)", rd(s[0] + 4));
        survivor = rd(SCRATCH + 16);
        /* teardown like the game: release everything it created, the QI'd extra reference stays for one more cycle */
        call("IDirectDrawSurface::Release", 1, back);
        for (int k = 0; k < 4; k++) call("IDirectDrawSurface::Release", 1, s[k]);
        call("IDirectDrawSurface::Release", 1, prim);
        mxt_heap_stats(&hu, &hf, &ht); if (hu > maxheap) maxheap = hu;
    }
    int ns, nd; mxt_com_counts(&ns, &nd);
    printf("surfaces: %d created, %d failed, %d live slots at the end, peak guest heap %u KB of %u KB\n", created, create_fail, ns, maxheap, ht);
    CHECK(create_fail == 0, "%d surface creations failed", create_fail);
    CHECK(ns <= 128, "too many live slots");

    /* ---- sound buffers: 64 slots, shared memory for duplicates ---- */
    uint32_t ds = mxt_com_new_ds(), dup_keep = 0; int sfail = 0;
    for (int i = 0; i < 400; i++) {
        memset((void *)(uintptr_t)DESC, 0, 32); wr(DESC, 20); wr(DESC + 8, 65536);
        wr(OUT, 0); uint32_t r = call("IDirectSound::CreateSoundBuffer", 4, ds, DESC, OUT, 0);
        if (r) { sfail++; continue; }
        uint32_t b = rd(OUT);
        if (i == 100) {      /* duplicate, drop the original, write a pattern through the duplicate and keep it for the rest of the test */
            wr(OUT, 0); CHECK(call("IDirectSound::DuplicateSoundBuffer", 3, ds, b, OUT) == 0, "dup failed");
            dup_keep = rd(OUT);
            call("IDirectSoundBuffer::Release", 1, b);
            wr(SCRATCH, 0); wr(SCRATCH + 8, 0);
            CHECK(call("IDirectSoundBuffer::Lock", 8, dup_keep, 0, 65536, SCRATCH, SCRATCH + 4, SCRATCH + 8, SCRATCH + 12, 0) == 0, "lock");
            memset((void *)(uintptr_t)rd(SCRATCH), 0xA7, 65536);
            continue;
        }
        call("IDirectSoundBuffer::Release", 1, b);
    }
    CHECK(sfail == 0, "%d sound buffer creations failed", sfail);
    wr(SCRATCH, 0);
    call("IDirectSoundBuffer::Lock", 8, dup_keep, 0, 65536, SCRATCH, SCRATCH + 4, SCRATCH + 8, SCRATCH + 12, 0);
    const uint8_t *pb = (const uint8_t *)(uintptr_t)rd(SCRATCH); int intact = 1; for (int i = 0; i < 65536; i++) if (pb[i] != 0xA7) { intact = 0; break; }
    CHECK(intact, "a duplicated sound buffer's memory was recycled/overwritten while it was still in use");
    mxt_com_counts(&ns, &nd); printf("sound buffers: 400 created, %d failed, %d live at the end\n", sfail, nd);
    printf(fails ? "%d FAILURES\n" : "all ok\n", fails);
    return fails != 0;
}
