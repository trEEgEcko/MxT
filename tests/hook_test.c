/* hook_test: compares the native loop hooks with the reference interpreter (x86_step) on random states, using the real
 * game code. build: cc -O2 -Isrc -o hook_test tests/hook_test.c src/x86.c src/pe_loader.c -lm   run: ./hook_test MANXTT.EXE [n] */
#define _GNU_SOURCE
#include "x86.h"
#include "pe_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }
static uint32_t rd4(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr4(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static void *map(uint32_t a, size_t n) {
    void *p = mmap((void *)(uintptr_t)a, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) { perror("mmap"); exit(2); }
    return p;
}
static int same(const char *what, const x86_cpu *a, const x86_cpu *b, int it) {
    int ok = 1;
    for (int r = 0; r < 8; r++) if (a->r[r] != b->r[r]) { printf("%s #%d: reg %d hook %08x ref %08x\n", what, it, r, a->r[r], b->r[r]); ok = 0; }
    if (a->eip != b->eip) { printf("%s #%d: eip hook %08x ref %08x\n", what, it, a->eip, b->eip); ok = 0; }
    if (a->icount != b->icount) { printf("%s #%d: icount hook %llu ref %llu\n", what, it, (unsigned long long)a->icount, (unsigned long long)b->icount); ok = 0; }
    return ok;
}
#define TEX 0x20000000u
#define DST 0x30000000u
#define FRM 0x30100000u
#define OBJ 0x30200000u
#define TBL 0x30300000u

static int test_span(int n) {
    int bad = 0;
    for (int it = 0; it < n; it++) {
        x86_cpu a, b; memset(&a, 0, sizeof a); a.eflags = 0x202;
        a.r[EAX] = rnd() ^ (rnd() << 16); a.r[EBX] = TEX + 0x400000 + rnd() % 0x100000;
        a.r[ESI] = (uint32_t)((int32_t)(rnd() % 600) - 300); a.r[EBP] = rnd() ^ (rnd() << 16);
        a.r[ESP] = (uint32_t)((int32_t)(rnd() % 8192) - 4096); a.r[EDI] = DST + 0x1000 + rnd() % 0x1000;
        a.r[ECX] = rnd(); a.r[EDX] = rnd();
        for (uint32_t i = 0; i < 0x400000; i += 4) wr4(TEX + 0x300000 + i, rnd());     /* texture around the start */
        static uint8_t dst0[0x2100];
        a.eip = 0x473cc2; b = a;
        memcpy(dst0, (void *)(uintptr_t)(DST), sizeof dst0);
        x86_run(&a, 1);
        static uint8_t dstA[0x2100], dstB[0x2100];
        memcpy(dstA, (void *)(uintptr_t)DST, sizeof dstA);
        memcpy((void *)(uintptr_t)DST, dst0, sizeof dst0);
        int steps = 0; while (b.eip != 0x473e1a && steps++ < 600) x86_step(&b);
        memcpy(dstB, (void *)(uintptr_t)DST, sizeof dstB);
        int ok = same("span16", &a, &b, it);
        if (memcmp(dstA, dstB, sizeof dstA)) { printf("span16 #%d: memory differs\n", it); ok = 0; }
        if (!ok) { if (++bad > 5) return bad; }
    }
    return bad;
}
static int test_scan(int n) {
    int bad = 0, used = 0;
    for (int it = 0; it < n; it++) {
        x86_cpu a, b; memset(&a, 0, sizeof a); a.eflags = 0x202;
        uint32_t ebp = FRM + 0x200; a.r[EBP] = ebp; a.r[EDI] = OBJ;
        wr4(OBJ + 0x70, TBL);
        uint32_t cnt = rnd() % 2000, off = 4 * (rnd() % 2000);
        int dens = 1 + rnd() % 30;                 /* 1 in dens entries is non-null */
        for (uint32_t i = 0; i < 2100; i++) wr4(TBL + 4 * i, (rnd() % dens == 0) ? 0x1000 + 4 * i : 0);
        wr4(ebp - 0x20, off); wr4(ebp - 0x24, cnt);
        a.r[EAX] = rnd(); a.r[EBX] = rnd(); a.r[ECX] = rnd(); a.r[EDX] = rnd(); a.r[ESI] = rnd(); a.eip = 0x457f31; b = a;
        uint32_t m20 = rd4(ebp - 0x20), m24 = rd4(ebp - 0x24);
        x86_run(&a, 1);
        uint32_t a20 = rd4(ebp - 0x20), a24 = rd4(ebp - 0x24);
        wr4(ebp - 0x20, m20); wr4(ebp - 0x24, m24);
        int steps = 0, moved = 0;
        while (steps++ < 100000) {
            if (b.eip == 0x4586cb) break;
            if (b.eip == 0x457f31 && rd4(TBL + rd4(ebp - 0x20)) != 0) break;
            x86_step(&b); moved = 1;
        }
        if (!moved) continue;                      /* first slot already used: hook just runs the original mov */
        used++;
        int ok = same("scan", &a, &b, it);
        if (a20 != rd4(ebp - 0x20) || a24 != rd4(ebp - 0x24)) { printf("scan #%d: frame vars hook %08x/%08x ref %08x/%08x\n", it, a20, a24, rd4(ebp - 0x20), rd4(ebp - 0x24)); ok = 0; }
        if (!ok) { if (++bad > 5) return bad; }
    }
    printf("scan: %d cases with skipped slots\n", used);
    return bad;
}

/* v48: native texture blocks (generated hooks): hook vs reference on random registers, carry flag, frame variables, texture and x87 state */
static int test_block(const char *nm, uint32_t first, uint32_t end, int n) {
    int bad = 0;
    static uint8_t m0[0x3100 + 0x900 + 0x110], mA[sizeof m0], mB[sizeof m0];
    for (int it = 0; it < n; it++) {
        x86_cpu a; memset(&a, 0, sizeof a); a.eflags = 0x202 | (rnd() & 0x8d5); a.fcw = 0x37f; a.fp_top = (int)(rnd() % 8);
        for (int k = 0; k < 8; k++) a.st[k] = ((double)(int32_t)rnd()) / (double)(1u << (rnd() % 24));
        uint32_t ebp = FRM + 0x400; a.r[EBP] = ebp;
        for (uint32_t i = 0; i < 0x800; i += 4) wr4(FRM + i, rnd());
        wr4(ebp - 0xa0, rnd()); wr4(ebp - 0x9c, rnd());
        uint32_t dest = DST + 0x1000 + ((rnd() % 0x2000) & ~3u); wr4(ebp - 0x48, dest);
        float f = (rnd() & 1) ? 65536.0f : (float)(int32_t)rnd() / 4096.0f; memcpy((void *)(uintptr_t)0x493650, &f, 4);
        a.r[EAX] = rnd(); a.r[ECX] = rnd(); a.r[EDX] = rnd(); a.r[ESI] = rnd() ^ (rnd() << 16); a.r[EDI] = rnd(); a.r[ESP] = rnd();
        a.r[EBX] = ((0x2000u + rnd() % 0x20u) << 16) | (rnd() & 0xffff);
        if (first == 0x46cddc || first == 0x46cec0) { a.r[ESP] = dest; a.r[EBP] = rnd(); }          /* second mapper: esp is the destination, ebp is the v step */
        if (first == 0x46e514 || first == 0x46ef42) {  /* whole perspective loop (opaque 46e514 / transparent 46ef42): frame variables as the game sets them up */
            a.r[EAX] = 1 + rnd() % 4; wr4(ebp - 0x84, a.r[EAX]);
            wr4(ebp - 0x78, rnd() & 0x7fffff); wr4(ebp - 0x74, rnd() & 0x7fffff); wr4(0x49365c, rnd() & 0x7fffff); wr4(0x493658, rnd() & 0x7fffff);
            static const float fv[] = { 0.0f, 1.0f, -1.0f, 3.5f, 65536.0f, -4096.5f, 1e-3f, 1e9f, 16.0f, 0.5f };
            for (uint32_t o = 0x34; o <= 0x5c; o += 4) { float f2 = (rnd() % 3) ? fv[rnd() % 10] : (float)(int32_t)rnd() / 256.0f; memcpy((void *)(uintptr_t)(ebp - o), &f2, 4); }
            { float f3 = (rnd() & 1) ? 1.0f : fv[rnd() % 10]; memcpy((void *)(uintptr_t)0x493694, &f3, 4); memcpy((void *)(uintptr_t)0x493748, &f3, 4); }
            for (uint32_t g = 0x493700; g < 0x493760; g += 4) if (g != 0x493748) { float f4 = fv[rnd() % 10]; memcpy((void *)(uintptr_t)g, &f4, 4); }
            wr4(0x49370c, rnd() & 0x7fffff); wr4(0x493710, rnd() & 0x7fffff);
            a.r[ESP] = DST + 0x3800; dest = DST + 0x1000 + ((rnd() % 0x800) & ~3u); wr4(ebp - 0x48, dest); wr4(ebp - 0x4c, 0x20000000u | ((rnd() % 0x20u) << 16));
        }
        if (rnd() % 4 == 0) a.r[ESI] &= 0x0000ffffu;
        if (rnd() % 4 == 0) { a.r[ECX] |= 0xff; a.r[EDX] |= 0xff; }       /* provoke carries */
        if (rnd() % 8 == 0) { a.r[ECX] = 0xffffffffu; if (first == 0x46cddc || first == 0x46cec0) a.r[EBP] = rnd() | 0x80000000u; }
        a.eip = first;
        x86_cpu b = a;
        memcpy(m0, (void *)(uintptr_t)(DST + 0x1000 - 0x40), 0x3100); memcpy(m0 + 0x3100, (void *)(uintptr_t)FRM, 0x800); memcpy(m0 + 0x3900, (void *)(uintptr_t)0x493650, 0x110);
        x86_run(&a, 1);
        memcpy(mA, (void *)(uintptr_t)(DST + 0x1000 - 0x40), 0x3100); memcpy(mA + 0x3100, (void *)(uintptr_t)FRM, 0x800); memcpy(mA + 0x3900, (void *)(uintptr_t)0x493650, 0x110);
        memcpy((void *)(uintptr_t)(DST + 0x1000 - 0x40), m0, 0x3100); memcpy((void *)(uintptr_t)FRM, m0 + 0x3100, 0x800); memcpy((void *)(uintptr_t)0x493650, m0 + 0x3900, 0x110);
        int steps = 0; while (b.eip != end && steps++ < 4000) x86_step(&b);
        memcpy(mB, (void *)(uintptr_t)(DST + 0x1000 - 0x40), 0x3100); memcpy(mB + 0x3100, (void *)(uintptr_t)FRM, 0x800); memcpy(mB + 0x3900, (void *)(uintptr_t)0x493650, 0x110);
        int ok = same(nm, &a, &b, it);
        if (memcmp(mA, mB, sizeof mA)) { printf("%s #%d: memory differs\n", nm, it); ok = 0; }
        if (memcmp(a.st, b.st, sizeof a.st) || a.fp_top != b.fp_top || a.fsw != b.fsw) { printf("%s #%d: x87 state differs\n", nm, it); ok = 0; }
        x86_flush_flags(&a); x86_flush_flags(&b);
        if ((a.eflags & 0x8d5) != (b.eflags & 0x8d5)) { printf("%s #%d: eflags hook %03x ref %03x\n", nm, it, a.eflags & 0x8d5, b.eflags & 0x8d5); ok = 0; }
        if (!ok) { if (++bad > 5) return bad; }
    }
    printf("%s: %d random blocks compared\n", nm, n);
    return bad;
}
static int test_persp(int n) {
    for (uint32_t i = 0; i < 0x200000; i += 4) { uint32_t w = rnd(), m = rnd(); for (int k = 0; k < 4; k++) if (((m >> (k * 2)) & 3) == 0) w &= ~(0xffu << (k * 8)); wr4(0x20000000u + i, w); }   /* texture (about 1/4 zero bytes = transparent): every 64K page a random base can point at */
    return test_block("persp_a(46e5b5)", 0x46e5b5, 0x46e6c3, n) + test_block("loop_a(46e514)", 0x46e514, 0x46e6e6, n) + test_block("loop_t(46ef42)", 0x46ef42, 0x46f1e0, n) + test_block("map2_b(46cddc)", 0x46cddc, 0x46ceaf, n) + test_block("map2_c(46cec0)", 0x46cec0, 0x46cf93, n);
}
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s MANXTT.EXE [n]\n", argv[0]); return 2; }
    mxt_pe_info in; int rc = mxt_pe_load(argv[1], &in); if (rc) { fprintf(stderr, "load failed %d\n", rc); return 2; }
    int n = argc > 2 ? atoi(argv[2]) : 2000;
    map(TEX, 0x1000000); map(DST, 0x400000);
    int bad = test_span(n) + test_scan(n) + test_persp(n);
    printf(bad ? "FAIL\n" : "ALL OK\n");
    return bad != 0;
}
