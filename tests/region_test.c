/* region_test: runs the generated region hooks (src/x86_regions.inc) in VERIFY mode on randomised "arena" states and reports coverage.
 * Every 32-bit value in registers / frame / globals is a small integer, a pointer into a mapped random arena, a float-ish value or (rarely) wild;
 * cases that fault or run away are discarded.  A MISMATCH line from the verify driver is a failure.
 * build: cc -O2 -Isrc '-DRGCOV(a)=rgcov(a)' -o region_test tests/region_test.c src/x86.c src/pe_loader.c -lm       run: ./region_test MANXTT.EXE [cases] [region]  */
#define _GNU_SOURCE
#include "x86.h"
#include "pe_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <time.h>
#include <sys/time.h>
#define ARENA 0x20000000u
#define ASIZE 0x1000000u
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static void wr4(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static uint32_t rd4(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static uint8_t seen[0x40000];
void rgcov(uint32_t a) { seen[(a - 0x46c000) & 0x3ffff] = 1; }
extern void x86_test_patches(void);
static void x86_test_patches_hook(void) { x86_test_patches(); }
static sigjmp_buf jb;
static void onsegv(int s) { (void)s; siglongjmp(jb, 1); }
static void arm(int ms) { struct itimerval t = { {0, 0}, {0, ms * 1000} }; setitimer(ITIMER_REAL, &t, 0); }
/* a "plausible" word */
static uint32_t val(void) {
    switch (rnd() % 8) {
    case 0: case 1: return rnd() % 8;                                       /* tiny count / flag */
    case 2: return rnd() % 600;                                             /* coordinate */
    case 3: { float f = (float)(int32_t)(rnd() % 4000) - 2000.0f; uint32_t b; memcpy(&b, &f, 4); return b; }
    case 4: { float f = (float)(rnd() % 100000) / 100.0f; uint32_t b; memcpy(&b, &f, 4); return b; }
    case 5: case 6: return ARENA + 0x100000 + ((rnd() % (ASIZE - 0x300000)) & ~3u);   /* pointer */
    default: return rnd();                                                  /* rarely wild */
    }
}
static void wrf(uint32_t a, float f) { memcpy((void *)(uintptr_t)a, &f, 4); }
static float rf(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() % 100000) / 100000.0f; }
static void setup_new(x86_cpu *c, const char *name, uint32_t ebp) {
    uint32_t P = ARENA + 0x300000;
    for (uint32_t o = 0; o < 0x4000; o += 4) wrf(P + o, rf(-300.0f, 300.0f));
    if (!strcmp(name, "vtx_xf")) {
        c->r[ESP] = ebp - 0x80;
        wr4(ebp + 8, P); wr4(ebp + 0xc, P + 0x100); wr4(ebp + 0x10, P + 0x800); wr4(ebp + 0x14, P + 0x400); wr4(ebp + 0x18, 1 + rnd() % 5); wr4(ebp + 0x20, P + 0x600);
        for (int k = 0; k < 12; k++) wrf(P + 4 * k, rf(-2.0f, 2.0f));
        for (int k = 0; k < 12; k++) wrf(P + 0x400 + 0x20 + 4 * (k & 1), rf(100.0f, 400.0f));
        wr4(P + 0x600, rnd() % 300); wr4(P + 0x604, rnd() % 200); wr4(P + 0x608, 300 + rnd() % 340); wr4(P + 0x60c, 200 + rnd() % 280);
        wr4(ebp - 0x10, rnd() % 3); wr4(c->r[ESP], rnd());
        c->r[EBX] = P; c->r[ECX] = P + 0x100; c->r[EDX] = P + 0x800; c->r[EDI] = P + 0x400; c->r[ESI] = P + 0x600;
    } else if (!strcmp(name, "span_af")) {
        c->r[ESP] = ebp - 0x80;
        for (int k = 0; k < 8; k++) wrf(ebp + 8 + 4 * k, rf(-40.0f, 40.0f));
        wrf(ebp + 0x28, rf(0.5f, 4.0f)); wrf(ebp + 0x2c, rf(0.5f, 4.0f));
        wr4(ebp + 0x30, P + 0x1000); wr4(ebp + 0x34, P + 0x2000); wr4(ebp + 0x38, 1 + rnd() % 64);
        wrf(0x493b44, 65536.0f);
        wr4(0x555390, 1 + rnd() % 3); wr4(0x555394, 16 * (1 + rnd() % 3)); wr4(0x4912d8, rnd() % 1024);
        c->r[ESP] = ebp - 0x100;
    } else if (!strcmp(name, "cull")) {
        c->r[EAX] = P; c->r[EDX] = P + 0x40; c->r[EBX] = P + 0x80; c->r[ECX] = P + 0xc0; c->r[ESP] = ebp - 0x80;
        for (int k = 0; k < 24; k++) wrf(P + 4 * k, rf(-50.0f, 50.0f));
    } else {                                                   /* edge_a / edge_b */
        wr4(0x493594, P); wr4(0x49358c, 10 + rnd() % 30); wr4(0x493588, 20 + rnd() % 30);
        wrf(0x4935ac, rf(0.5f, 70000.0f)); wrf(0x4935a8, 65536.0f);
        for (uint32_t o = 0x4c; o < 0x400; o += 4) wr4(P + o, (rnd() & 3) ? (rnd() % 60) : rnd());
        for (uint32_t o = 0x4c; o < 0x400; o += 4) if (rnd() & 1) wrf(P + o, rf(-50.0f, 300.0f));
        c->r[ESI] = P + 0x2000; wr4(P + 0x2000, 1 + rnd() % 6); c->r[EBX] = rnd() % 12; c->r[ESP] = ebp - 0x80;
    }
}
static void setup_state(x86_cpu *c, const char *name) {
    memset(c, 0, sizeof *c); c->eflags = 0x202 | (rnd() & 0x8d5); c->fcw = 0x37f; c->fp_top = (int)(rnd() % 8);
    for (int k = 0; k < 8; k++) c->st[k] = (double)((int32_t)(rnd() % 2000) - 1000) / (double)(1 + rnd() % 8);
    uint32_t ebp = ARENA + 0x800000 + 0x400; c->r[EBP] = ebp; c->r[ESP] = ARENA + 0x900000;
    for (int k = 0; k < 8; k++) if (k != EBP && k != ESP) c->r[k] = val();
    for (uint32_t o = 0; o < 0x120; o += 4) wr4(ebp - 0x100 + o, val());
    for (uint32_t g = 0x493580; g < 0x493800; g += 4) wr4(g, val());
    wr4(0x4935a8, 0x47800000u /* 65536.0f */); wr4(0x4912d8, rnd() % 600 * 1024); wr4(0x490c38, rnd() % 8);
    wr4(0x493590, ARENA + 0x300000 + ((rnd() % 0x400000) & ~3u)); wr4(0x4935b0, ARENA + 0x80000 + ((rnd() & 0x3f) << 16));
    wr4(0x4935e4, rnd() % 5); wr4(0x4935e8, rnd() % 6); wr4(0x4935d8, rnd() % 4); wr4(0x4935d0, ARENA + 0x900000); wr4(0x4935d4, ebp);
    if (!strcmp(name, "scan_o2") || !strcmp(name, "scan_t2")) { wr4(ebp - 0x44, rnd() % 4); wr4(ebp - 0x90, rnd() % 4); wr4(ebp - 0x48, rnd() % 4); wr4(ebp - 0x94, rnd() % 4); }
    else {                                                  /* perspective: structures at 0x4936cc / 0x493698, loop counters small, big arrays tame */
        static const uint32_t cnt[] = { 0x4936cc + 0x30, 0x493698 + 0x30 };
        for (int k = 0; k < 2; k++) wr4(cnt[k], rnd() % 4);
        wr4(ebp - 0x84, 1 + rnd() % 4); wr4(ebp - 0x4c, ARENA + ((rnd() % 0x20) << 16)); wr4(ebp - 0x48, ARENA + 0x600000 + ((rnd() % 0x100000) & ~3u));
        wr4(0x493708, ARENA + 0x6000); wr4(0x4936a8, rnd() % 6);
    }
    if (!strcmp(name, "vtx_xf") || !strcmp(name, "span_af") || !strcmp(name, "edge_a") || !strcmp(name, "edge_b") || !strcmp(name, "cull")) setup_new(c, name, ebp);
    if (!strcmp(name, "scan_op") || !strcmp(name, "scan_tp")) c->r[ESI] = rnd() & 1 ? 0x4936cc : 0x493698;
}
static int run_region(const char *name, int cases) {
    uint32_t entries[16]; int ne = x86_region_entries(name, entries, 16);
    if (!ne) { printf("region %s not installed\n", name); return 1; }
    int skipped = 0, ran = 0;
    memset(seen, 0, sizeof seen);
    for (int it = 0; it < cases; it++) {
        x86_cpu c; setup_state(&c, name);
        c.eip = entries[rnd() % ne];
        if (sigsetjmp(jb, 1)) { arm(0); x86_region_reset(); skipped++; continue; }
        arm(150); x86_run(&c, 1); arm(0); ran++;
    }
    uint32_t calls, ok, mism, sk; x86_region_stats(name, &calls, &ok, &mism, &sk);
    int total = 0, hit = 0; FILE *f = fopen("src/x86_regions.inc", "r"); int inreg = 0;
    if (f) { char ln[4096]; char key[64]; snprintf(key, sizeof key, "rg_%s_run", name);
        while (fgets(ln, sizeof ln, f)) {
            if (strstr(ln, "static int rg_") && strstr(ln, "_run(")) inreg = strstr(ln, key) != 0;
            char *p = inreg ? strstr(ln, "RGCOV(0x") : 0; if (p) { total++; if (seen[(strtoul(p + 6, 0, 16) - 0x46c000) & 0x3ffff]) hit++; } }
        fclose(f); }
    printf("region %-8s: %d runs, %d discarded; verify: calls=%u ok=%u mismatch=%u skipped=%u; block coverage %d/%d\n", name, ran, skipped, calls, ok, mism, sk, hit, total);
    return mism ? 1 : 0;
}
int main(int argc, char **argv) {
    mxt_pe_info in; if (argc < 2 || mxt_pe_load(argv[1], &in)) { puts("usage: region_test MANXTT.EXE [cases] [region]"); return 2; }
    int cases = argc > 2 ? atoi(argv[2]) : 2000;
    if (mmap((void *)(uintptr_t)ARENA, ASIZE, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("mmap"); return 2; }
    for (uint32_t i = 0; i < ASIZE; i += 4) wr4(ARENA + i, rnd());
    signal(SIGSEGV, onsegv); signal(SIGBUS, onsegv); signal(SIGALRM, onsegv);
    x86_test_patches_hook();
    x86_hooks_verify = 1;
    static const char *names[] = { "scan_o2", "scan_t2", "scan_op", "scan_tp", "edge_a", "edge_b", "vtx_xf", "span_af", "edge_c", "edge_d", "vtx_a", "vtx_b", "cull", "dlist", "objloop", "sprobj" };
    int bad = 0;
    for (int i = 0; i < 16; i++) if (argc <= 3 || !strcmp(argv[3], names[i])) bad += run_region(names[i], cases);
    printf("region_test: %s\n", bad ? "FAIL" : "ALL OK");
    return bad ? 1 : 0;
}
