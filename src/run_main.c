/* mxt_run: load the game exe and run it in the interpreter.
 * usage: mxt_run GAME.EXE [max_instr] [-t] [-f frames] [-d out.bmp] [-e N] [-k frame:scan_hex:hold]...
 *   -t   print every API call        -f N  stop after N frames
 *   -d   save the last frame (BMP)   -e N  also save a BMP every N frames into generated/f_NNNN.bmp
 *   -k   hold a DirectInput key (scancode in hex, e.g. 1c = Enter) for `hold` frames starting at `frame` */
#define _GNU_SOURCE
#include "pe_loader.h"
#include "x86.h"
#include "hle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define STACK_BASE 0x00200000u
#define STACK_SIZE 0x00100000u

static int itrace;
typedef struct { uint32_t frame, scan, hold; } keyev_t;

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s GAME.EXE [max_instr] [-t] [-f frames] [-d out.bmp] [-e N] [-k frame:scan:hold]\n", argv[0]); return 2; }
    uint64_t maxi = 50000000ull; uint32_t maxframes = 0, every = 0; const char *dump = 0;
    keyev_t keys[64]; int nkeys = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "-f") && i + 1 < argc) maxframes = (uint32_t)strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) dump = argv[++i];
        else if (!strcmp(argv[i], "-e") && i + 1 < argc) every = (uint32_t)strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "-k") && i + 1 < argc && nkeys < 64) {
            unsigned f, s, h = 3;
            if (sscanf(argv[++i], "%u:%x:%u", &f, &s, &h) >= 2 && s < 256) { keys[nkeys].frame = f; keys[nkeys].scan = s; keys[nkeys].hold = h; nkeys++; }
            else fprintf(stderr, "bad -k spec: %s\n", argv[i]);
        }
        else if (!strcmp(argv[i], "-t")) mxt_hle_trace = 1;
        else if (!strcmp(argv[i], "-i")) itrace = 1;
        else maxi = strtoull(argv[i], 0, 0);
    }
    mxt_pe_info in;
    int rc = mxt_pe_load(argv[1], &in);
    if (rc) { fprintf(stderr, "load failed: %s\n", mxt_pe_strerror(rc)); return 1; }
    { char dir[512]; snprintf(dir, sizeof dir, "%s", argv[1]);
      char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else strcpy(dir, ".");
      mxt_set_game_dir(dir); }
    if (mxt_hle_init(&in)) { fprintf(stderr, "hle init failed\n"); return 1; }
    void *s = mmap((void *)(uintptr_t)STACK_BASE, STACK_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (s == MAP_FAILED || (uintptr_t)s != STACK_BASE) { fprintf(stderr, "stack map failed\n"); return 1; }

    /* a tiny fake TEB so fs:[0] (SEH chain) and friends work */
    void *t = mmap((void *)(uintptr_t)0x001F0000u, 0x1000, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (t == MAP_FAILED || (uintptr_t)t != 0x001F0000u) { fprintf(stderr, "teb map failed\n"); return 1; }
    uint32_t *teb = (uint32_t *)t;
    teb[0] = 0xFFFFFFFFu; teb[1] = STACK_BASE + STACK_SIZE; teb[2] = STACK_BASE; teb[6] = 0x001F0000u;

    x86_cpu c; memset(&c, 0, sizeof c);
    c.fs_base = 0x001F0000u; c.fcw = 0x37f;
    x86_hle = mxt_hle_call;
    c.eip = in.entry_va;
    c.r[ESP] = STACK_BASE + STACK_SIZE - 16;
    c.eflags = 2;
    uint32_t last_frames = 0xFFFFFFFFu; int dumped = 0;
    while (!c.stopped && c.icount < maxi && !(maxframes && mxt_frames >= maxframes)) {
        if (itrace && c.eip < HLE_BASE) { const uint8_t *p = (const uint8_t *)(uintptr_t)c.eip;
            fprintf(stderr, "%08x: %02x %02x %02x %02x %02x %02x  eax=%08x esp=%08x\n", c.eip, p[0],p[1],p[2],p[3],p[4],p[5], c.r[EAX], c.r[ESP]); }
        x86_step(&c);
        if (mxt_frames != last_frames) {          /* a new frame was presented: update scripted keys, maybe save a picture */
            last_frames = mxt_frames;
            memset(mxt_keys, 0, 256);
            for (int k = 0; k < nkeys; k++)
                if (mxt_frames >= keys[k].frame && mxt_frames < keys[k].frame + keys[k].hold) mxt_keys[keys[k].scan] = 0x80;
            if (every && mxt_frames % every == 0 && dumped < 40) {
                char p[128]; snprintf(p, sizeof p, "generated/f_%04u.bmp", mxt_frames);
                if (mxt_dump_primary(p) == 0) { dumped++; fprintf(stderr, "[run] saved %s\n", p); }
            }
        }
    }
    printf("stopped after %llu instructions, %u frames presented\n", (unsigned long long)c.icount, mxt_frames);
    if (dump) printf("frame dump to %s: %s\n", dump, mxt_dump_primary(dump) == 0 ? "ok" : "failed (no primary surface yet?)");
    printf("reason: %s\n", c.stopped ? c.stop_reason : "instruction limit reached");
    printf("eip=%08x eax=%08x ecx=%08x edx=%08x ebx=%08x\n", c.eip, c.r[EAX], c.r[ECX], c.r[EDX], c.r[EBX]);
    printf("esp=%08x ebp=%08x esi=%08x edi=%08x\n", c.r[ESP], c.r[EBP], c.r[ESI], c.r[EDI]);
    return 0;
}
