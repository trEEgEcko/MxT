#define _GNU_SOURCE
#include "hle.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <fnmatch.h>
#include <strings.h>
#include <stdlib.h>
#include <time.h>

int mxt_hle_trace;
static int clock_streak;
static int ncont, magic_idx = -1;
static char game_dir[512] = ".";
void mxt_set_game_dir(const char *d) { snprintf(game_dir, sizeof game_dir, "%s", d); }

#define MAX_IMPORTS 1024
static struct { char dll[32]; char name[96]; int nargs; } imps[MAX_IMPORTS];
static int nimps;

/* ---- tiny guest heap (guest addresses must fit in 32 bits) ----
 * Bump allocator with a bounds check and a small free list. Blocks given out by VirtualAlloc/GlobalAlloc are tracked so
 * VirtualFree(MEM_RELEASE)/GlobalFree can hand them back; mxt_gfree_block() lets com.c return dead surface buffers.
 * Running out now fails the allocation (returns 0) and says so in the log, instead of writing past the mapping. */
#define GHEAP_BASE 0x10000000u
#define GHEAP_SIZE (128u << 20)
static uint32_t gheap_base = GHEAP_BASE, gheap_top = GHEAP_BASE, gheap_end = GHEAP_BASE + GHEAP_SIZE;
typedef struct { uint32_t addr, size; int live; } blk_t;     /* size 0 = empty table entry */
#define MAXBLK 4096
static blk_t blks[MAXBLK]; static int nblk;
static uint32_t free_bytes_total, heap_fail_count, gheap_hwm = GHEAP_BASE;   /* hwm: everything below has been handed out once (may be dirty) */
static void (*pressure_cb)(void); static int in_pressure;
void mxt_heap_pressure_hook(void (*fn)(void)) { pressure_cb = fn; }
static uint32_t round16(uint32_t n) { return (n + 15) & ~15u; }
static int blk_slot(void) { for (int i = 0; i < nblk; i++) if (!blks[i].size) return i; return nblk < MAXBLK ? nblk++ : -1; }
/* merge address-adjacent free blocks, and give free blocks at the very top back to the bump pointer */
static void coalesce(void) {
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < nblk; i++) {
            if (blks[i].live || !blks[i].size) continue;
            if (blks[i].addr + blks[i].size == gheap_top) { gheap_top = blks[i].addr; free_bytes_total -= blks[i].size; blks[i].size = 0; changed = 1; continue; }
            for (int j = 0; j < nblk; j++)
                if (j != i && !blks[j].live && blks[j].size && blks[i].addr + blks[i].size == blks[j].addr) { blks[i].size += blks[j].size; blks[j].size = 0; changed = 1; }
        }
    }
    while (nblk && !blks[nblk - 1].size) nblk--;
}
/* best-fit from the free list (split if much larger); returned memory is zeroed like fresh memory */
static uint32_t reuse_block(uint32_t n) {
    int best = -1;
    for (int i = 0; i < nblk; i++)
        if (!blks[i].live && blks[i].size >= n && (best < 0 || blks[i].size < blks[best].size)) best = i;
    if (best < 0) return 0;
    uint32_t rest = blks[best].size - n; int ri;
    if (rest >= 256 && (ri = blk_slot()) >= 0) {
        blks[ri].addr = blks[best].addr + n; blks[ri].size = rest; blks[ri].live = 0; blks[best].size = n;
        free_bytes_total -= n;
    } else free_bytes_total -= blks[best].size;
    blks[best].live = 1;
    memset((void *)(uintptr_t)blks[best].addr, 0, blks[best].size);
    return blks[best].addr;
}
static uint32_t bump(uint32_t n) {
    uint32_t r = round16(n);
    if (r < n || (uint64_t)gheap_top + r > gheap_end) return 0;
    uint32_t p = gheap_top; gheap_top += r;
    if (p < gheap_hwm) { uint32_t dirty = gheap_hwm - p; memset((void *)(uintptr_t)p, 0, dirty < r ? dirty : r); }   /* handed out before (heap was trimmed) */
    if (gheap_top > gheap_hwm) gheap_hwm = gheap_top;
    return p;
}
static void heap_fail(uint32_t n) {
    if (heap_fail_count++ < 5)
        fprintf(stderr, "[heap] OUT OF GUEST HEAP: %u bytes requested, used %u KB of %u KB (free-listed %u KB)\n", n, (gheap_top - gheap_base) >> 10, (gheap_end - gheap_base) >> 10, free_bytes_total >> 10);
}
static uint32_t alloc_core(uint32_t n, int track, int use_hook) {   /* free list / bump, then coalesce, then (optionally) ask COM to release dead objects */
    uint32_t r = round16(n), p = track ? reuse_block(r) : 0;
    if (!p) p = bump(r);
    if (!p) { coalesce(); p = reuse_block(r); if (!p) p = bump(r); }
    if (!p && use_hook && pressure_cb && !in_pressure) {
        in_pressure = 1; pressure_cb(); in_pressure = 0;
        coalesce(); p = reuse_block(r); if (!p) p = bump(r);
    }
    if (p && track) {                                  /* make sure the block is in the table so it can be freed later */
        int found = 0; for (int i = 0; i < nblk; i++) if (blks[i].live && blks[i].addr == p) { found = 1; break; }
        if (!found) { int k = blk_slot(); if (k >= 0) { blks[k].addr = p; blks[k].size = r; blks[k].live = 1; } }
    }
    return p;
}
static uint32_t galloc_try(uint32_t n) { return alloc_core(n, 0, 0); }                              /* silent on failure */
static uint32_t galloc(uint32_t n) { uint32_t p = alloc_core(n, 0, 1); if (!p) heap_fail(n); return p; }
static uint32_t galloc_user(uint32_t n) { uint32_t p = alloc_core(n, 1, 1); if (!p) heap_fail(n); return p; }   /* game allocations: tracked so VirtualFree/GlobalFree work */
static int user_free(uint32_t addr) {
    for (int i = 0; i < nblk; i++) if (blks[i].live && blks[i].size && blks[i].addr == addr) { blks[i].live = 0; free_bytes_total += blks[i].size; return 1; }
    return 0;
}
uint32_t mxt_galloc(uint32_t n) { return galloc(n); }
uint32_t mxt_galloc_try(uint32_t n) { return galloc_try(n); }
void mxt_gfree_block(uint32_t addr, uint32_t n) {   /* give back a block that came from mxt_galloc */
    uint32_t r = round16(n); if (!addr || !r) return;
    for (int i = 0; i < nblk; i++) if (blks[i].size && blks[i].addr == addr) { if (!blks[i].live) return; blks[i].live = 0; free_bytes_total += blks[i].size; return; }
    int k = blk_slot(); if (k >= 0) { blks[k].addr = addr; blks[k].size = r; blks[k].live = 0; free_bytes_total += r; }
}
void mxt_heap_stats(uint32_t *used_kb, uint32_t *free_kb, uint32_t *total_kb) {
    if (used_kb) *used_kb = (gheap_top - gheap_base) >> 10;
    if (free_kb) *free_kb = free_bytes_total >> 10;
    if (total_kb) *total_kb = (gheap_end - gheap_base) >> 10;
}
static uint32_t gstr(const char *s) { uint32_t p = galloc(strlen(s) + 1); if (p) strcpy((char *)(uintptr_t)p, s); return p; }

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr32(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }

static mxt_pe_info g_info;
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, (void *)(uintptr_t)a, 2); return v; }

int mxt_hle_init(const mxt_pe_info *info) {
    g_info = *info;
    /* 0x10000000 first (same as always); Android's runtime may already use it, so try other 64 MB slots below 4 GB */
    int ok = 0;
    for (uint32_t base = GHEAP_BASE, tries = 0; tries < 60 && !ok; tries++, base += GHEAP_SIZE) {
        if (base < GHEAP_BASE || base > 0xE0000000u) base = 0x20000000u;
        void *h = mmap((void *)(uintptr_t)base, GHEAP_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
        if (h != MAP_FAILED && (uintptr_t)h == base) { gheap_base = gheap_top = base; gheap_end = base + GHEAP_SIZE; ok = 1; }
        else if (h != MAP_FAILED) munmap(h, GHEAP_SIZE);
    }
    if (!ok) return -1;
    if (!info->import_dir_va) { magic_idx = mxt_hle_register("HLE", "guest-return", -2); return 0; }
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
            imps[nimps].nargs = -1;
            wr32(slot, HLE_BASE + nimps * 4);
            nimps++;
        }
    }
    magic_idx = mxt_hle_register("HLE", "guest-return", -2);
    return 0;
}
int mxt_hle_register(const char *dll, const char *name, int nargs) {
    if (nimps >= MAX_IMPORTS) return 0;
    snprintf(imps[nimps].dll, 32, "%s", dll); snprintf(imps[nimps].name, 96, "%s", name);
    imps[nimps].nargs = nargs;
    return nimps++;
}
const char *mxt_hle_name(uint32_t i) { return i < (uint32_t)nimps ? imps[i].name : "?"; }

/* ---- stdcall helpers ---- */
static uint32_t arg(x86_cpu *c, int i) { return rd32(c->r[ESP] + 4 + 4 * i); }
static void ret(x86_cpu *c, int nargs, uint32_t v) {
    c->eip = rd32(c->r[ESP]);
    c->r[ESP] += 4 + 4 * nargs;
    c->r[EAX] = v;
}


/* ---- case-insensitive Windows-path -> host path ---- */
static int resolve_path(const char *win, char *out, size_t n) {
    char tmp[512]; size_t k = 0;
    if (win[0] && win[1] == ':') win += 2;
    for (; *win && k < sizeof tmp - 1; win++) tmp[k++] = (*win == '\\') ? '/' : *win;
    tmp[k] = 0;
    char cur[1024]; snprintf(cur, sizeof cur, "%s", game_dir);
    char *save = 0, *comp = strtok_r(tmp, "/", &save);
    int exists = 1;
    while (comp) {
        if (!strcmp(comp, ".") || !*comp) { comp = strtok_r(0, "/", &save); continue; }
        char cand[1024]; snprintf(cand, sizeof cand, "%s/%s", cur, comp);
        struct stat sb;
        if (stat(cand, &sb) != 0) {
            int found = 0; DIR *d = opendir(cur);
            if (d) { struct dirent *e;
                while ((e = readdir(d))) if (!strcasecmp(e->d_name, comp)) { snprintf(cand, sizeof cand, "%s/%s", cur, e->d_name); found = 1; break; }
                closedir(d); }
            if (!found) exists = 0;
        }
        snprintf(cur, sizeof cur, "%s", cand);
        comp = strtok_r(0, "/", &save);
    }
    snprintf(out, n, "%s", cur);
    return exists;
}
typedef struct { DIR *d; char dir[512]; char pat[128]; } find_t;
static find_t finds[16];
static void fill_find(uint32_t out, const char *dir, const char *name) {
    char p[1024]; struct stat sb; snprintf(p, sizeof p, "%s/%s", dir, name);
    memset((void *)(uintptr_t)out, 0, 318);
    if (stat(p, &sb) == 0) { wr32(out, S_ISDIR(sb.st_mode) ? 0x10 : 0x80); wr32(out + 32, (uint32_t)sb.st_size); }
    snprintf((char *)(uintptr_t)(out + 44), 260, "%s", name);
}
static int find_next(int h, uint32_t out) {
    struct dirent *e;
    while ((e = readdir(finds[h].d)))
        if (!fnmatch(finds[h].pat, e->d_name, FNM_CASEFOLD)) { fill_find(out, finds[h].dir, e->d_name); return 1; }
    return 0;
}
const uint64_t *mxt_vclock_icount;
static uint32_t now_ms(void) {
    if (mxt_vclock_icount) return (uint32_t)(*mxt_vclock_icount / 50000u);   /* 50M emulated instructions = 1 second */
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u); }

static uint32_t do_wsprintf(uint32_t bufg, uint32_t fmtg, uint32_t argp) {
    char *out = (char *)(uintptr_t)bufg; const char *f = (const char *)(uintptr_t)fmtg; char *o0 = out;
    while (*f) {
        if (*f != '%') { *out++ = *f++; continue; }
        f++;
        if (*f == '%') { *out++ = '%'; f++; continue; }
        char spec[24]; int k = 0; spec[k++] = '%';
        while (*f && strchr("-+ #0123456789.lh", *f)) { if (*f != 'l' && *f != 'h' && k < 20) spec[k++] = *f; f++; }
        char conv = *f ? *f++ : 0; uint32_t v = rd32(argp); argp += 4; char t[512];
        if (conv == 's') { spec[k++] = 's'; spec[k] = 0; snprintf(t, sizeof t, spec, v ? (const char *)(uintptr_t)v : "(null)"); }
        else if (conv == 'c') { spec[k++] = 'c'; spec[k] = 0; snprintf(t, sizeof t, spec, (int)v); }
        else { spec[k++] = conv == 'i' ? 'd' : conv; spec[k] = 0; snprintf(t, sizeof t, spec, v); }
        size_t l = strlen(t); memcpy(out, t, l); out += l;
    }
    *out = 0; return (uint32_t)(out - o0);
}

#define MAXFD 64
static int fds[MAXFD];
static uint32_t newfd(int fd) { for (int i = 0; i < MAXFD; i++) if (!fds[i]) { fds[i] = fd + 1; return 0x100 + i; } close(fd); return 0xFFFFFFFFu; }
static int getfd(uint32_t h) { return (h >= 0x100 && h < 0x100 + MAXFD && fds[h - 0x100]) ? fds[h - 0x100] - 1 : -1; }

static uint32_t tls[64]; static int ntls;
/* find a child entry (by numeric id) in a resource directory; returns offset of the child or 0 */
static uint32_t res_child(uint32_t dir, uint32_t id, int want_dir_any) {
    uint16_t nn = rd16(dir + 12), ni = rd16(dir + 14);
    uint32_t e = dir + 16 + nn * 8;
    for (int k = 0; k < ni; k++, e += 8) {
        if (rd32(e) == id || want_dir_any) return rd32(e + 4);
    }
    return 0;
}
/* RT_STRING lookup: returns length copied (0 if not found) */
static int load_string(uint32_t id, char *buf, int max) {
    uint32_t root = g_info.rsrc_va;
    if (!root || max <= 0) return 0;
    uint32_t t = res_child(root, 6, 0);                       /* RT_STRING */
    if (!t || !(t & 0x80000000u)) return 0;
    uint32_t d1 = root + (t & 0x7fffffff);
    uint32_t n = res_child(d1, (id >> 4) + 1, 0);
    if (!n || !(n & 0x80000000u)) return 0;
    uint32_t d2 = root + (n & 0x7fffffff);
    uint32_t l = res_child(d2, 0, 1);                         /* any language */
    if (!l || (l & 0x80000000u)) return 0;
    uint32_t data = rd32(root + l);                           /* RVA of data */
    uint32_t p = g_info.image_base + data;
    for (uint32_t k = 0; k < (id & 15); k++) p += 2 + 2 * rd16(p);
    uint32_t len = rd16(p); p += 2;
    int i = 0;
    for (; i < (int)len && i < max - 1; i++) buf[i] = (char)rd16(p + 2 * i);
    buf[i] = 0;
    return i;
}
static uint32_t next_handle = 0x3000;
static uint32_t H(void) { return next_handle += 4; }


typedef struct { const char *name; int nargs; } api_t;

/* ring of the last API / COM calls, for the crash report */
static uint16_t api_ring[16]; static unsigned api_n;
void mxt_hle_recent(char *out, int n) {
    int k = 0; out[0] = 0;
    for (unsigned i = 1; i <= 8 && k < n - 1; i++) {
        if (api_n < i) break;
        uint16_t idx = api_ring[(api_n - i) & 15];
        k += snprintf(out + k, (size_t)(n - k), "%s%s", i > 1 ? " <- " : "", idx < (uint16_t)nimps ? imps[idx].name : "?");
    }
}

/* ---- calling back into game code ---- */
#define MAX_CONT 16
static struct { mxt_cont_fn fn; uint32_t state; } conts[MAX_CONT];
int mxt_call_guest(x86_cpu *c, uint32_t fn, int nargs, const uint32_t *args, mxt_cont_fn k, uint32_t state) {
    if (ncont >= MAX_CONT) { x86_stop(c, "guest callback nesting too deep"); return 1; }
    conts[ncont].fn = k; conts[ncont].state = state; ncont++;
    for (int i = nargs - 1; i >= 0; i--) { c->r[ESP] -= 4; memcpy((void *)(uintptr_t)c->r[ESP], &args[i], 4); }
    c->r[ESP] -= 4; wr32(c->r[ESP], HLE_BASE + 4 * (uint32_t)magic_idx);
    c->eip = fn;
    return 0;
}

int mxt_hle_call(x86_cpu *c, uint32_t idx) {
    api_ring[api_n++ & 15] = (uint16_t)idx;
    if ((int)idx == magic_idx) {
        if (ncont <= 0) { x86_stop(c, "guest return with no continuation"); return 1; }
        ncont--;
        return conts[ncont].fn(c, conts[ncont].state, c->r[EAX]);
    }
    if (idx >= (uint32_t)nimps) { x86_stop(c, "bad API index %u", idx); return 1; }
    const char *n = imps[idx].name;
    if (strcmp(n, "timeGetTime") != 0 && strcmp(n, "GetTickCount") != 0) clock_streak = 0;
    if (imps[idx].nargs >= 0) {
        if (mxt_hle_trace) fprintf(stderr, "[com] %s\n", n);
        return mxt_com_call(c, n, imps[idx].nargs);
    }
    if (mxt_hle_trace) fprintf(stderr, "[api] %s!%s ret=%08x\n", imps[idx].dll, n, rd32(c->r[ESP]));
volatile int mxt_joy_on; volatile int mxt_joy_axis[3] = {32767, 32767, 0}; volatile uint32_t mxt_joy_buttons;   /* set by the UI (mxt_host_joy); read by joyGetPosEx */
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
    if (IS("VirtualAlloc")) { uint32_t sz = arg(c, 1); ret(c, 4, galloc_user(sz ? sz : 16)); return 0; }
    if (IS("VirtualFree")) { if (arg(c, 2) & 0x8000u) user_free(arg(c, 0)); ret(c, 3, 1); return 0; }   /* MEM_RELEASE hands the block back; MEM_DECOMMIT keeps it */
    if (IS("CreateMutexA")) { ret(c, 3, 0x2001); return 0; }
    if (IS("ReleaseMutex")) { ret(c, 1, 1); return 0; }
    if (IS("WaitForSingleObject")) { ret(c, 2, 0); return 0; }
    if (IS("SetConsoleCtrlHandler")) { ret(c, 2, 1); return 0; }
    if (IS("LoadStringA")) { uint32_t buf = arg(c, 2); int len = load_string(arg(c, 1), (char *)(uintptr_t)buf, (int)arg(c, 3));
        if (!len) *(char *)(uintptr_t)buf = 0;
        ret(c, 4, (uint32_t)len); return 0; }
    if (IS("FindWindowA")) { ret(c, 2, 0); return 0; }              /* no other instance running */
    if (IS("LoadIconA") || IS("LoadCursorA") || IS("GetStockObject") || IS("CreateSolidBrush")) { ret(c, IS("LoadIconA") || IS("LoadCursorA") ? 2 : 1, H()); return 0; }
    if (IS("RegisterClassA")) { ret(c, 1, 0xC001); return 0; }
    if (IS("CreateWindowExA")) { ret(c, 12, 0x5001); return 0; }
    if (IS("ShowWindow") || IS("UpdateWindow") || IS("SetForegroundWindow") || IS("SetFocus")) { ret(c, IS("ShowWindow") ? 2 : 1, 1); return 0; }

    /* ---- registry: pretend nothing is configured ---- */
    if (IS("RegOpenKeyExA")) { ret(c, 5, 2); return 0; }
    if (IS("RegQueryValueExA")) { ret(c, 6, 2); return 0; }
    /* ---- memory ---- */
    if (IS("GlobalAlloc")) { ret(c, 2, galloc_user(arg(c, 1) ? arg(c, 1) : 16)); return 0; }
    if (IS("GlobalLock") || IS("GlobalHandle")) { ret(c, 1, arg(c, 0)); return 0; }
    if (IS("GlobalUnlock")) { ret(c, 1, 0); return 0; }
    if (IS("GlobalFree")) { user_free(arg(c, 0)); ret(c, 1, 0); return 0; }
    /* ---- time / sleep / handles ---- */
    if (IS("GetTickCount") || IS("timeGetTime")) {
        if (++clock_streak > 200 && !mxt_vclock_icount) { usleep(300); }          /* game is busy-waiting on the clock: be kind to the battery */
        ret(c, 0, now_ms()); return 0; }
    if (IS("Sleep")) { ret(c, 1, 0); return 0; }
    if (IS("timeBeginPeriod") || IS("timeEndPeriod")) { ret(c, 1, 0); return 0; }
    if (IS("timeGetDevCaps")) { uint32_t p = arg(c, 0); wr32(p, 1); wr32(p + 4, 1000000); ret(c, 2, 0); return 0; }
    if (IS("timeSetEvent")) { fprintf(stderr, "[hle] timeSetEvent delay=%u cb=%08x (not run yet)\n", arg(c, 0), arg(c, 2)); ret(c, 5, 1); return 0; }
    if (IS("timeKillEvent")) { ret(c, 1, 0); return 0; }
    if (IS("CloseHandle")) { int fd = getfd(arg(c, 0)); if (fd >= 0) { close(fd); fds[arg(c, 0) - 0x100] = 0; } ret(c, 1, 1); return 0; }
    if (IS("CreateEventA")) { ret(c, 4, H()); return 0; }
    if (IS("SetEvent") || IS("ResetEvent")) { ret(c, 1, 1); return 0; }
    if (IS("CreateThread")) { fprintf(stderr, "[hle] CreateThread start=%08x param=%08x (not run yet)\n", arg(c, 2), arg(c, 3)); if (arg(c, 5)) wr32(arg(c, 5), 77); ret(c, 6, H()); return 0; }
    if (IS("SetThreadPriority") || IS("TerminateThread")) { ret(c, 2, 1); return 0; }
    if (IS("ExitThread")) { x86_stop(c, "ExitThread(%u) on main thread", arg(c, 0)); return 1; }
    if (IS("LoadLibraryA")) { fprintf(stderr, "[hle] LoadLibraryA(%s) -> fail\n", (char *)(uintptr_t)arg(c, 0)); ret(c, 1, 0); return 0; }
    if (IS("GetProcAddress")) { ret(c, 2, 0); return 0; }
    if (IS("CreateProcessA")) { ret(c, 10, 0); return 0; }
    if (IS("RtlUnwind")) { ret(c, 4, 0); return 0; }
    if (IS("LocalFileTimeToFileTime") || IS("FileTimeToLocalFileTime")) { ret(c, 2, 1); return 0; }
    if (IS("DosDateTimeToFileTime") || IS("FileTimeToDosDateTime")) { ret(c, 3, 1); return 0; }
    /* ---- console (Watcom runtime) ---- */
    if (IS("WriteConsoleA")) { fwrite((void *)(uintptr_t)arg(c, 1), 1, arg(c, 2), stderr); if (arg(c, 3)) wr32(arg(c, 3), arg(c, 2)); ret(c, 5, 1); return 0; }
    if (IS("SetConsoleMode")) { ret(c, 2, 1); return 0; }
    if (IS("GetConsoleMode")) { if (arg(c, 1)) wr32(arg(c, 1), 3); ret(c, 2, 1); return 0; }
    if (IS("ReadConsoleInputA")) { ret(c, 4, 0); return 0; }
    /* ---- files ---- */
    if (IS("GetDriveTypeA")) { ret(c, 1, 5); return 0; }                    /* pretend: a CD-ROM drive */
    if (IS("CreateFileA")) {
        char p[1024]; const char *wp = (const char *)(uintptr_t)arg(c, 0); uint32_t acc = arg(c, 1), disp = arg(c, 4);
        int ex = resolve_path(wp, p, sizeof p);
        int flags = (acc & 0x40000000u) ? ((acc & 0x80000000u) ? O_RDWR : O_WRONLY) : O_RDONLY;
        if (disp == 1) flags |= O_CREAT | O_EXCL; else if (disp == 2) flags |= O_CREAT | O_TRUNC; else if (disp == 4) flags |= O_CREAT;
        else if (disp == 5) flags |= O_TRUNC;
        int fd = open(p, flags, 0644);
        if (mxt_hle_trace) fprintf(stderr, "[file] open %s -> %s (%s)\n", wp, p, fd >= 0 ? "ok" : (ex ? "fail" : "missing"));
        ret(c, 7, fd < 0 ? 0xFFFFFFFFu : newfd(fd)); return 0; }
    if (IS("ReadFile")) { int fd = getfd(arg(c, 0)); ssize_t n = fd >= 0 ? read(fd, (void *)(uintptr_t)arg(c, 1), arg(c, 2)) : -1;
        if (arg(c, 3)) { wr32(arg(c, 3), n < 0 ? 0 : (uint32_t)n); }
        ret(c, 5, n >= 0); return 0; }
    if (IS("WriteFile")) { int fd = getfd(arg(c, 0)); ssize_t n;
        if (fd >= 0) n = write(fd, (void *)(uintptr_t)arg(c, 1), arg(c, 2));
        else { n = (ssize_t)fwrite((void *)(uintptr_t)arg(c, 1), 1, arg(c, 2), stderr); }
        if (arg(c, 3)) { wr32(arg(c, 3), n < 0 ? 0 : (uint32_t)n); }
        ret(c, 5, n >= 0); return 0; }
    if (IS("SetFilePointer")) { int fd = getfd(arg(c, 0)); off_t r = fd >= 0 ? lseek(fd, (int32_t)arg(c, 1), arg(c, 3) == 0 ? SEEK_SET : arg(c, 3) == 1 ? SEEK_CUR : SEEK_END) : -1;
        ret(c, 4, r < 0 ? 0xFFFFFFFFu : (uint32_t)r); return 0; }
    if (IS("GetFileSize")) { int fd = getfd(arg(c, 0)); struct stat sb; uint32_t r = (fd >= 0 && fstat(fd, &sb) == 0) ? (uint32_t)sb.st_size : 0xFFFFFFFFu;
        if (arg(c, 1)) { wr32(arg(c, 1), 0); }
        ret(c, 2, r); return 0; }
    if (IS("GetFileAttributesA")) { char p[1024]; struct stat sb; resolve_path((char *)(uintptr_t)arg(c, 0), p, sizeof p);
        ret(c, 1, stat(p, &sb) ? 0xFFFFFFFFu : (S_ISDIR(sb.st_mode) ? 0x10 : 0x80)); return 0; }
    if (IS("DeleteFileA")) { char p[1024]; resolve_path((char *)(uintptr_t)arg(c, 0), p, sizeof p); ret(c, 1, unlink(p) == 0); return 0; }
    if (IS("FindFirstFileA")) {
        char full[1024], dirpart[512] = "", pat[128]; const char *wp = (const char *)(uintptr_t)arg(c, 0);
        const char *sl = strrchr(wp, '\\'); if (!sl) sl = strrchr(wp, '/');
        snprintf(pat, sizeof pat, "%s", sl ? sl + 1 : wp);
        if (sl) { size_t l = (size_t)(sl - wp); if (l >= sizeof dirpart) l = sizeof dirpart - 1; memcpy(dirpart, wp, l); dirpart[l] = 0; }
        resolve_path(dirpart, full, sizeof full);
        int h = -1; for (int i = 0; i < 16; i++) if (!finds[i].d) { h = i; break; }
        DIR *d = h >= 0 ? opendir(full) : 0;
        if (!d) { ret(c, 2, 0xFFFFFFFFu); return 0; }
        finds[h].d = d; snprintf(finds[h].dir, 512, "%s", full); snprintf(finds[h].pat, 128, "%s", pat);
        if (!find_next(h, arg(c, 1))) { closedir(d); finds[h].d = 0; ret(c, 2, 0xFFFFFFFFu); return 0; }
        ret(c, 2, 0x200 + h); return 0; }
    if (IS("FindNextFileA")) { int h = (int)arg(c, 0) - 0x200; ret(c, 2, (h >= 0 && h < 16 && finds[h].d) ? find_next(h, arg(c, 1)) : 0); return 0; }
    if (IS("FindClose")) { int h = (int)arg(c, 0) - 0x200; if (h >= 0 && h < 16 && finds[h].d) { closedir(finds[h].d); finds[h].d = 0; } ret(c, 1, 1); return 0; }
    /* ---- COM / DirectX ---- */
    if (IS("CoInitialize")) { ret(c, 1, 0); return 0; }
    if (IS("CoUninitialize")) { ret(c, 0, 0); return 0; }
    if (IS("CoCreateInstance")) { ret(c, 5, 0x80040154u); return 0; }        /* REGDB_E_CLASSNOTREG: no DirectPlay */
    /* ---- windowing ---- */
    if (IS("PeekMessageA")) { ret(c, 5, 0); return 0; }
    if (IS("GetSystemMetrics")) { uint32_t m = arg(c, 0); ret(c, 1, m == 0 ? 1280 : m == 1 ? 720 : 0); return 0; }
    if (IS("AdjustWindowRect") || IS("ClientToScreen") || IS("ClipCursor") || IS("SetMenu")) { ret(c, IS("AdjustWindowRect") ? 3 : IS("ClipCursor") ? 1 : 2, 1); return 0; }
    if (IS("GetWindowRect") || IS("GetClientRect")) { uint32_t p = arg(c, 1); wr32(p, 0); wr32(p + 4, 0); wr32(p + 8, 640); wr32(p + 12, 480); ret(c, 2, 1); return 0; }
    if (IS("MoveWindow")) { ret(c, 6, 1); return 0; }
    if (IS("SetWindowLongA")) { ret(c, 3, 0); return 0; }
    if (IS("GetWindowLongA")) { ret(c, 2, 0); return 0; }
    if (IS("GetActiveWindow")) { ret(c, 0, 0x5001); return 0; }
    if (IS("DefWindowProcA")) { ret(c, 4, 0); return 0; }
    if (IS("SetCursor")) { ret(c, 1, 0); return 0; }
    if (IS("PtInRect")) { uint32_t r = arg(c, 0); int32_t x = (int32_t)arg(c, 1), y = (int32_t)arg(c, 2);
        ret(c, 3, x >= (int32_t)rd32(r) && x < (int32_t)rd32(r + 8) && y >= (int32_t)rd32(r + 4) && y < (int32_t)rd32(r + 12)); return 0; }
    if (IS("GetDC")) { ret(c, 1, 0x6001); return 0; }
    if (IS("ReleaseDC")) { ret(c, 2, 1); return 0; }
    if (IS("GetDeviceCaps")) { uint32_t i = arg(c, 1); ret(c, 2, i == 12 ? 32 : i == 14 ? 1 : i == 8 ? 1280 : i == 10 ? 720 : 0); return 0; }
    if (IS("GetSystemPaletteEntries")) { ret(c, 4, 0); return 0; }
    if (IS("SendMessageA") || IS("CheckMenuItem")) { ret(c, IS("SendMessageA") ? 4 : 3, 0); return 0; }
    if (IS("GetMenu") || IS("IsMenu")) { ret(c, 1, 0); return 0; }
    if (IS("LoadMenuA")) { ret(c, 2, H()); return 0; }
    if (IS("PostQuitMessage")) { ret(c, 1, 0); return 0; }
    if (IS("WaitMessage")) {          /* the game idles here when it considers itself inactive, e.g. after EXIT: don't block; if it keeps idling it is quitting */
        static int waits; ret(c, 0, 1);
        if (++waits == 1) fprintf(stderr, "[hle] WaitMessage (game is idling)\n");
        if (waits >= 50) { fprintf(stderr, "[hle] WaitMessage x%d: treating as quit\n", waits); x86_stop(c, "ExitProcess(0) (idle after quit)"); return 1; }
        return 0; }
    if (IS("DestroyWindow")) { ret(c, 1, 1); return 0; }
    if (IS("MessageBoxA")) { fprintf(stderr, "[MessageBox] %s | %s\n", (char *)(uintptr_t)arg(c, 2), (char *)(uintptr_t)arg(c, 1));
        static const uint32_t answer[6] = {1, 1, 3, 2, 7, 2};     /* OK, OKCANCEL, ABORT, CANCEL, NO, CANCEL: never "retry" */
        ret(c, 4, answer[(arg(c, 3) & 0xF) % 6]); return 0; }
    if (IS("wsprintfA")) { uint32_t n2 = do_wsprintf(arg(c, 0), arg(c, 1), c->r[ESP] + 12); ret(c, 0, n2); return 0; }
    /* ---- multimedia stubs: no CD audio, joystick or aux mixer ---- */
    if (IS("mciSendStringA")) { ret(c, 4, 1); return 0; }
    if (IS("mmioOpenA")) { ret(c, 3, 0); return 0; }
    if (IS("mmioClose") || IS("mmioSetBuffer")) { ret(c, IS("mmioClose") ? 2 : 4, 0); return 0; }
    if (IS("mmioRead") || IS("mmioSeek")) { ret(c, 3, 0xFFFFFFFFu); return 0; }
    if (IS("auxGetNumDevs")) { ret(c, 0, 0); return 0; }
    if (IS("auxGetDevCapsA")) { ret(c, 3, 2); return 0; }
    if (IS("auxGetVolume") || IS("auxSetVolume")) { ret(c, 2, 2); return 0; }
    if (IS("joyGetDevCapsA")) {          /* JOYCAPSA (404 bytes).  Only reported when the UI switched the joystick API on (STEER: tilt joystick), else "unplugged" */
        uint32_t id = arg(c, 0), p = arg(c, 1), sz = arg(c, 2);
        static int logged; if (logged++ < 3) fprintf(stderr, "[joy] joyGetDevCapsA id=%u size=%u on=%d\n", id, sz, mxt_joy_on);
        if (!mxt_joy_on || id != 0 || !p || sz < 404) { ret(c, 3, 167); return 0; }
        memset((void *)(uintptr_t)p, 0, 404); memcpy((char *)(uintptr_t)p + 4, "Android Pad", 12);
        wr32(p + 36, 0); wr32(p + 40, 65535); wr32(p + 44, 0); wr32(p + 48, 65535); wr32(p + 52, 0); wr32(p + 56, 65535);
        wr32(p + 60, 8); wr32(p + 64, 10); wr32(p + 68, 1000); wr32(p + 72, 0); wr32(p + 76, 65535); wr32(p + 80, 0); wr32(p + 84, 65535); wr32(p + 88, 0); wr32(p + 92, 65535);
        wr32(p + 96, 1); wr32(p + 100, 6); wr32(p + 104, 3); wr32(p + 108, 32);        /* HASZ; 6 axes max, 3 used; 32 buttons max */
        ret(c, 3, 0); return 0; }
    if (IS("joyGetPosEx")) {             /* JOYINFOEX (52 bytes): dwSize, dwFlags, X, Y, Z, R, U, V, buttons, button number, POV */
        uint32_t id = arg(c, 0), p = arg(c, 1);
        if (!mxt_joy_on || id != 0 || !p) { ret(c, 2, 167); return 0; }
        static unsigned polls; static uint32_t lastflags;
        uint32_t fl = rd32(p + 4);
        if (polls++ < 3 || fl != lastflags) { fprintf(stderr, "[joy] joyGetPosEx poll #%u size=%u flags=%08x (X=%d Y=%d Z=%d buttons=%08x)\n", polls, rd32(p), fl, mxt_joy_axis[0], mxt_joy_axis[1], mxt_joy_axis[2], (unsigned)mxt_joy_buttons); lastflags = fl; }
        wr32(p + 8, (uint32_t)mxt_joy_axis[0]); wr32(p + 12, (uint32_t)mxt_joy_axis[1]); wr32(p + 16, (uint32_t)mxt_joy_axis[2]);
        wr32(p + 20, 32767); wr32(p + 24, 32767); wr32(p + 28, 32767);
        wr32(p + 32, mxt_joy_buttons); wr32(p + 36, 0); wr32(p + 40, 0xFFFF);
        ret(c, 2, 0); return 0; }
    if (IS("DirectDrawCreate")) { wr32(arg(c, 1), mxt_com_new_dd()); ret(c, 3, 0); return 0; }
    if (IS("DirectInputCreateA")) { wr32(arg(c, 2), mxt_com_new_di()); ret(c, 4, 0); return 0; }
    if (IS("DirectSoundCreate")) { wr32(arg(c, 1), mxt_com_new_ds()); ret(c, 3, 0); return 0; }
    if (IS("ExitProcess")) { x86_stop(c, "ExitProcess(%u)", arg(c, 0)); return 1; }
    x86_stop(c, "unimplemented API %s!%s (called from %08x)", imps[idx].dll, n, rd32(c->r[ESP]));
    return 1;
}
