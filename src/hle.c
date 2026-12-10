#define _GNU_SOURCE
#include "hle.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

int mxt_hle_trace;

#define MAX_IMPORTS 512
static struct { char dll[32]; char name[64]; } imps[MAX_IMPORTS];
static int nimps;

/* ---- tiny guest heap (guest addresses must fit in 32 bits) ---- */
#define GHEAP_BASE 0x10000000u
#define GHEAP_SIZE (64u << 20)
static uint32_t gheap_top = GHEAP_BASE;
static uint32_t galloc(uint32_t n) {
    uint32_t p = gheap_top;
    gheap_top += (n + 15) & ~15u;
    return p;
}
static uint32_t gstr(const char *s) { uint32_t p = galloc(strlen(s) + 1); strcpy((char *)(uintptr_t)p, s); return p; }

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr32(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }

int mxt_hle_init(const mxt_pe_info *info) {
    void *h = mmap((void *)(uintptr_t)GHEAP_BASE, GHEAP_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
    if (h == MAP_FAILED || (uintptr_t)h != GHEAP_BASE) return -1;
    if (!info->import_dir_va) return 0;
    for (uint32_t d = info->import_dir_va; rd32(d + 12); d += 20) {
        uint32_t oft = rd32(d), ft = rd32(d + 16), name = rd32(d + 12);
        char dll[32]; snprintf(dll, sizeof dll, "%s", (char *)(uintptr_t)(info->image_base + name));
        uint32_t lk = info->image_base + (oft ? oft : ft), slot = info->image_base + ft;
        for (; rd32(lk); lk += 4, slot += 4) {
            if (nimps >= MAX_IMPORTS) return -2;
            uint32_t e = rd32(lk);
            if (e & 0x80000000u) snprintf(imps[nimps].name, 64, "#%u", e & 0xffff);
            else snprintf(imps[nimps].name, 64, "%s", (char *)(uintptr_t)(info->image_base + (e & 0x7fffffff) + 2));
            snprintf(imps[nimps].dll, 32, "%s", dll);
            wr32(slot, HLE_BASE + nimps * 4);
            nimps++;
        }
    }
    return 0;
}
const char *mxt_hle_name(uint32_t i) { return i < (uint32_t)nimps ? imps[i].name : "?"; }

/* ---- stdcall helpers ---- */
static uint32_t arg(x86_cpu *c, int i) { return rd32(c->r[ESP] + 4 + 4 * i); }
static void ret(x86_cpu *c, int nargs, uint32_t v) {
    c->eip = rd32(c->r[ESP]);
    c->r[ESP] += 4 + 4 * nargs;
    c->r[EAX] = v;
}

static uint32_t tls[64]; static int ntls;

typedef struct { const char *name; int nargs; } api_t;

int mxt_hle_call(x86_cpu *c, uint32_t idx) {
    if (idx >= (uint32_t)nimps) { x86_stop(c, "bad API index %u", idx); return 1; }
    const char *n = imps[idx].name;
    if (mxt_hle_trace) fprintf(stderr, "[api] %s!%s ret=%08x\n", imps[idx].dll, n, rd32(c->r[ESP]));
#define IS(x) (strcmp(n, x) == 0)
    if (IS("GetVersion")) { ret(c, 0, 0xC0000A04u); return 0; }
    if (IS("GetCommandLineA")) { ret(c, 0, gstr("MANXTT.EXE")); return 0; }
    if (IS("GetModuleHandleA")) { ret(c, 1, 0x400000); return 0; }
    if (IS("GetEnvironmentStrings")) { uint32_t p = galloc(4); ret(c, 0, p); return 0; }
    if (IS("GetStartupInfoA")) { uint32_t p = arg(c, 0); memset((void *)(uintptr_t)p, 0, 68); wr32(p, 68); ret(c, 1, 0); return 0; }
    if (IS("GetStdHandle")) { ret(c, 1, 0x10 + arg(c, 0)); return 0; }
    if (IS("SetStdHandle")) { ret(c, 2, 1); return 0; }
    if (IS("GetFileType")) { ret(c, 1, 2); return 0; }
    if (IS("GetModuleFileNameA")) {
        const char *s = "C:\\MANXTT\\MANXTT.EXE"; uint32_t buf = arg(c, 1);
        strcpy((char *)(uintptr_t)buf, s); ret(c, 3, (uint32_t)strlen(s)); return 0; }
    if (IS("GetCurrentProcessId") || IS("GetCurrentThreadId")) { ret(c, 0, 1234); return 0; }
    if (IS("GetCurrentThread")) { ret(c, 0, 0xFFFFFFFEu); return 0; }
    if (IS("GetLastError")) { ret(c, 0, 0); return 0; }
    if (IS("TlsAlloc")) { ret(c, 0, ntls++); return 0; }
    if (IS("TlsSetValue")) { uint32_t i = arg(c, 0); if (i < 64) tls[i] = arg(c, 1); ret(c, 2, 1); return 0; }
    if (IS("TlsGetValue")) { uint32_t i = arg(c, 0); ret(c, 1, i < 64 ? tls[i] : 0); return 0; }
    if (IS("TlsFree")) { ret(c, 1, 1); return 0; }
    if (IS("VirtualAlloc")) { uint32_t sz = arg(c, 1); ret(c, 4, galloc(sz ? sz : 16)); return 0; }
    if (IS("VirtualFree")) { ret(c, 3, 1); return 0; }
    if (IS("CreateMutexA")) { ret(c, 3, 0x2001); return 0; }
    if (IS("ReleaseMutex")) { ret(c, 1, 1); return 0; }
    if (IS("WaitForSingleObject")) { ret(c, 2, 0); return 0; }
    if (IS("SetConsoleCtrlHandler")) { ret(c, 2, 1); return 0; }
    if (IS("ExitProcess")) { x86_stop(c, "ExitProcess(%u)", arg(c, 0)); return 1; }
    x86_stop(c, "unimplemented API %s!%s (called from %08x)", imps[idx].dll, n, rd32(c->r[ESP]));
    return 1;
}
