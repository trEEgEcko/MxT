/* host.c - game thread for a window host. Same setup as run_main.c, but no command line. */
#define _GNU_SOURCE
#include "host.h"
#include "pe_loader.h"
#include "x86.h"
#include "hle.h"
#include <pthread.h>
#include <signal.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

#define STACK_BASE 0x00200000u
#define STACK_SIZE 0x00100000u

static pthread_t th;
static volatile int running, want_stop, started;
static char stop_text[200];
static char exe[1024];
static volatile int racing;                      /* 1 while the 3D race is on screen (wide builds: the race fills columns right of 640; else a guess from the texture-mapper load) */
static int strip_hold;
static int race_hits, race_score;
static pthread_mutex_t fmu = PTHREAD_MUTEX_INITIALIZER;
#define MAXPIX (1024 * 768)
static uint32_t shot[MAXPIX], shot_n, shot_w = 640, shot_h = 480;


/* In-memory patches: a stock MANXTT.EXE is turned into the 1024x480 Hor+ build (and the lap panel is moved up under POSITION)
 * right after loading, so nobody needs a modified exe. Every site is checked against the original bytes first; a group whose
 * bytes do not match (already patched or another exe version) is skipped. */
typedef struct { uint32_t va; uint8_t n, old[4], neu[4]; } mxt_patch;
static int apply_group(const char *name, const mxt_patch *p, int count) {
    for (int i = 0; i < count; i++)
        if (memcmp((void *)(uintptr_t)p[i].va, p[i].old, p[i].n)) { fprintf(stderr, "[patch] %s skipped (bytes differ at %08x)\n", name, p[i].va); return 0; }
    for (int i = 0; i < count; i++) memcpy((void *)(uintptr_t)p[i].va, p[i].neu, p[i].n);
    fprintf(stderr, "[patch] %s applied (%d sites)\n", name, count);
    return 1;
}
static volatile int want_inf_time, inf_time_on;   /* Infinite Time switch (UI -> game thread) */
/* Infinite Time: the race clock [0x4a8550] (milliseconds left, shown as TIME) is reduced by two instructions of the per-frame update (fn 0x435a20):
 *   0x435a96 and 0x435ad1: sub [0x4a8550], eax  (29 05 50 85 4a 00).  Switching them to NOPs freezes the clock; time EXTENSION (an add elsewhere) still works,
 *   lap times use a different counter (0x4a854c). Applied on the game thread between instructions, only on the stock bytes, never while eip is inside a site. */
static void apply_inf_time(uint32_t eip) {
    static const uint8_t sub_ins[6] = { 0x29, 0x05, 0x50, 0x85, 0x4a, 0x00 }, nops[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
    static const uint32_t sites[2] = { 0x435a96u, 0x435ad1u };
    int want = want_inf_time;
    if (want == inf_time_on) return;
    for (int i = 0; i < 2; i++) {
        if (eip > sites[i] && eip < sites[i] + 6) return;                              /* mid-site: try again next frame */
        if (memcmp((void *)(uintptr_t)sites[i], want ? sub_ins : nops, 6)) { fprintf(stderr, "[patch] infinite time: unexpected bytes at %08x, not changed\n", sites[i]); inf_time_on = want; return; }
    }
    for (int i = 0; i < 2; i++) { memcpy((void *)(uintptr_t)sites[i], want ? nops : sub_ins, 6); x86_icache_invalidate(sites[i], 6); }
    inf_time_on = want;
    fprintf(stderr, "[patch] infinite time %s\n", want ? "ON" : "OFF");
}
void mxt_host_infinite_time(int on) { want_inf_time = on ? 1 : 0; }
static void apply_inmem_patches(const char *exe) {
    static const mxt_patch wide[] = {   /* mode request width 640 -> 1024 */
        {0x411ebb, 2, {0x80,0x02}, {0x00,0x04}}, {0x411ed8, 2, {0x80,0x02}, {0x00,0x04}}, {0x412b59, 2, {0x80,0x02}, {0x00,0x04}},
        {0x412dc0, 2, {0x80,0x02}, {0x00,0x04}}, {0x412ddd, 2, {0x80,0x02}, {0x00,0x04}},
        /* Hor+: focal X from the height */
        {0x44b8a6, 1, {0xb4}, {0xa0}}, {0x484988, 4, {0x08,0x21,0x04,0x3b}, {0xec,0x1f,0x30,0x3b}} };
    static const mxt_patch hud[] = {    /* lap panel: base y 360 -> 120, rows y 328 -> 88 */
        {0x4387d6, 2, {0x68,0x01}, {0x78,0x00}},
        {0x438f49, 2, {0x48,0x01}, {0x58,0x00}}, {0x439039, 2, {0x48,0x01}, {0x58,0x00}}, {0x439080, 2, {0x48,0x01}, {0x58,0x00}},
        {0x4390b0, 2, {0x48,0x01}, {0x58,0x00}}, {0x4390fb, 2, {0x48,0x01}, {0x58,0x00}}, {0x439142, 2, {0x48,0x01}, {0x58,0x00}},
        {0x439172, 2, {0x48,0x01}, {0x58,0x00}}, {0x4391bd, 2, {0x48,0x01}, {0x58,0x00}} };
    apply_group("wide 1024x480 + Hor+", wide, (int)(sizeof wide / sizeof wide[0]));
    apply_group("lap panel move", hud, (int)(sizeof hud / sizeof hud[0]));
    /* Dialog centring. The game centres dialogs for a 640x480 screen; the wide patch made the screen 1024 wide, so they ended up off-centre:
     *  - frontend message window (main-menu EXIT dialog): each line is centred on the screen width W=[0x48e960] (1024 now) at 0x411044, but the frontend
     *    is laid out in the left 640 columns (shown centred by the app) -> centre on 640 instead.   mov eax,[0x48e960] -> mov eax,640
     *  - in-race pause / quit menu (function 0x42e440): seven sprite draws use the centre x=320 (mov ebx,0x140) -> 512 = centre of the 1024 picture. */
    static const mxt_patch dlg_menu[] = { {0x411044, 1, {0xa1}, {0xb8}}, {0x411045, 4, {0x60,0xe9,0x48,0x00}, {0x80,0x02,0x00,0x00}} };
    static const mxt_patch dlg_race[] = {
        {0x42e4d6, 2, {0x40,0x01}, {0x00,0x02}}, {0x42e507, 2, {0x40,0x01}, {0x00,0x02}}, {0x42e578, 2, {0x40,0x01}, {0x00,0x02}},
        {0x42e5a9, 2, {0x40,0x01}, {0x00,0x02}}, {0x42e5e9, 2, {0x40,0x01}, {0x00,0x02}}, {0x42e635, 2, {0x40,0x01}, {0x00,0x02}},
        {0x42e667, 2, {0x40,0x01}, {0x00,0x02}} };
    /* End-of-race centre messages (TIME IS UP, 3 LAPS RACE, rank, TIME EXTENSION ...): five sprite draws at x=320,y=240 (mov ebx,0x140 at 0x436fe7 0x4370aa 0x437116
     * 0x4376c9 0x4377ed) and two position calls to 0x45bd10 that push the float 320.0 (at 0x43706f / 0x437785; 280.0 and 2.0 are the other arguments) -> centre of 1024.
     * NOT patched on purpose: 0x4393ef (x=320,y=64) and 0x43967f (x=320,y=32) - they are single members of the TIME HUD rows (x=288..344), moving one would split the group. */
    static const mxt_patch dlg_msg[] = {
        {0x436fe8, 4, {0x40,0x01,0x00,0x00}, {0x00,0x02,0x00,0x00}}, {0x4370ab, 4, {0x40,0x01,0x00,0x00}, {0x00,0x02,0x00,0x00}},
        {0x437117, 4, {0x40,0x01,0x00,0x00}, {0x00,0x02,0x00,0x00}}, {0x4376ca, 4, {0x40,0x01,0x00,0x00}, {0x00,0x02,0x00,0x00}},
        {0x4377ee, 4, {0x40,0x01,0x00,0x00}, {0x00,0x02,0x00,0x00}},
        {0x437070, 4, {0x00,0x00,0xa0,0x43}, {0x00,0x00,0x00,0x44}}, {0x437786, 4, {0x00,0x00,0xa0,0x43}, {0x00,0x00,0x00,0x44}} };
    /* TIME EXTENSION box: tiny function 0x438750 draws one sprite at (x=200,y=144) (box ~240 wide -> centre 320); +192 -> centred on the 1024 picture. mov ebx,0xc8 at 0x43877d */
    static const mxt_patch dlg_ext[] = { {0x43877e, 2, {0xc8,0x00}, {0x88,0x01}} };
    /* v46: countdown 3-2-1-GO (fn 0x4396b0: mov ebx,0x100 at 0x4396dd, sprite 128 wide -> centre 320) and "3 LAPS RACE" (fn 0x439710: three sprites at x=224/240/272, y=216,
       drawn as one line) -> all +192. The three lap-line sites move together so the line is not torn apart. */
    static const mxt_patch dlg_cnt[] = { {0x4396de, 2, {0x00,0x01}, {0xc0,0x01}} };
    static const mxt_patch dlg_laps[] = { {0x439744, 2, {0xe0,0x00}, {0xa0,0x01}}, {0x439777, 2, {0xf0,0x00}, {0xb0,0x01}}, {0x4397bf, 2, {0x10,0x01}, {0xd0,0x01}} };
    /* v47: finish screen CONGRATULATIONS (80,96) + YOUR RANK IS (80,176) [two code paths: fn 0x4376xx and fn 0x436fa0], FINAL LAP box (fn 0x4386e8, x=240 y=280),
       and the two blinking time readouts under TIME EXTENSION (fn 0x438230 takes x/8 in ebx: 36 -> 60). All +192. */
    static const mxt_patch dlg_fin[] = { {0x43702d, 2, {0x50,0x00}, {0x10,0x01}}, {0x437702, 2, {0x50,0x00}, {0x10,0x01}}, {0x437735, 2, {0x50,0x00}, {0x10,0x01}} };
    static const mxt_patch dlg_flap[] = { {0x43871e, 2, {0xf0,0x00}, {0xb0,0x01}} };
    static const mxt_patch dlg_xtime[] = { {0x435417, 1, {0x24}, {0x3c}}, {0x4354c5, 1, {0x24}, {0x3c}} };
    char off[1100]; snprintf(off, sizeof off, "%s", exe); { char *sl = strrchr(off, '/'); if (sl) strcpy(sl, "/mxt_dlg_off"); else strcpy(off, "mxt_dlg_off"); }
    if (access(off, F_OK) == 0) { fprintf(stderr, "[patch] dialog centring OFF (mxt_dlg_off exists)\n"); return; }
    apply_group("dialog centre (menu)", dlg_menu, (int)(sizeof dlg_menu / sizeof dlg_menu[0]));
    apply_group("dialog centre (race pause/quit)", dlg_race, (int)(sizeof dlg_race / sizeof dlg_race[0]));
    { char mo[1100]; snprintf(mo, sizeof mo, "%s", exe); char *sl = strrchr(mo, '/'); if (sl) strcpy(sl, "/mxt_msg_off"); else strcpy(mo, "mxt_msg_off");
      if (access(mo, F_OK) == 0) fprintf(stderr, "[patch] race message centring OFF (mxt_msg_off exists)\n");
      else { apply_group("race messages centre", dlg_msg, (int)(sizeof dlg_msg / sizeof dlg_msg[0])); apply_group("time extension box", dlg_ext, 1); apply_group("countdown centre", dlg_cnt, 1); apply_group("3 laps race centre", dlg_laps, 3); apply_group("finish screen centre", dlg_fin, 3); apply_group("final lap box centre", dlg_flap, 1); apply_group("extension time centre", dlg_xtime, 2); } }
}


/* ---- crash catcher ----
 * Guest addresses are host addresses, so a bad pointer in the game (or a bug in an API handler) is a real SIGSEGV that used to kill the
 * whole app silently. Now a fault on the game thread is written to the log (exact guest instruction, registers, recent API calls, heap
 * use) and the game is stopped cleanly with that text as the reason. Faults on any other thread go to the previous handler untouched. */
static sigjmp_buf crash_jb;
static volatile sig_atomic_t crash_armed;
static pthread_t game_tid;
static x86_cpu *crash_cpu;
static char crash_text[200];
static struct sigaction old_sa[4];
static const int crash_sigs[4] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE };
static void crash_write(const char *s) { size_t n = strlen(s); while (n) { ssize_t w = write(2, s, n); if (w <= 0) break; s += w; n -= (size_t)w; } }
static void crash_handler(int sig, siginfo_t *si, void *uc) {
    if (!crash_armed || !crash_cpu || !pthread_equal(pthread_self(), game_tid)) {    /* not ours: hand it on */
        for (int i = 0; i < 4; i++) if (crash_sigs[i] == sig) {
            struct sigaction *o = &old_sa[i];
            if (o->sa_flags & SA_SIGINFO) { if (o->sa_sigaction) { o->sa_sigaction(sig, si, uc); return; } }
            else if (o->sa_handler != SIG_DFL && o->sa_handler != SIG_IGN) { o->sa_handler(sig); return; }
            signal(sig, SIG_DFL); return;                                        /* default action: re-fault and die as before */
        }
        signal(sig, SIG_DFL); return;
    }
    crash_armed = 0;                                                             /* a second fault in here must not loop */
    const x86_cpu *c = crash_cpu; char b[512], api[300]; uint32_t used = 0, fr = 0, tot = 0; int ns = 0, nd = 0;
    mxt_heap_stats(&used, &fr, &tot); mxt_com_counts(&ns, &nd); mxt_hle_recent(api, sizeof api);
    uintptr_t fa = (uintptr_t)si->si_addr;
    snprintf(crash_text, sizeof crash_text, "CRASH sig=%d addr=%08lx at guest eip=%08x", sig, (unsigned long)fa, c->last_eip);
    snprintf(b, sizeof b, "\n[crash] signal %d (%s) fault address %08lx%s\n[crash] guest instruction at %08x, next eip %08x, icount %llu, frame %u\n",
             sig, sig == SIGSEGV ? "SEGV" : sig == SIGBUS ? "BUS" : sig == SIGILL ? "ILL" : "FPE", (unsigned long)fa,
             fa < 0x10000 ? " (NULL-ish pointer)" : "", c->last_eip, c->eip, (unsigned long long)c->icount, mxt_frames);
    crash_write(b);
    snprintf(b, sizeof b, "[crash] eax=%08x ecx=%08x edx=%08x ebx=%08x esp=%08x ebp=%08x esi=%08x edi=%08x eflags=%08x\n",
             c->r[EAX], c->r[ECX], c->r[EDX], c->r[EBX], c->r[ESP], c->r[EBP], c->r[ESI], c->r[EDI], c->eflags);
    crash_write(b);
    if (c->last_eip >= 0x410000 && c->last_eip < 0x480000) {                     /* the code bytes, so the faulting instruction can be decoded */
        const uint8_t *p = (const uint8_t *)(uintptr_t)c->last_eip;
        snprintf(b, sizeof b, "[crash] code @%08x: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n", c->last_eip, p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9]);
        crash_write(b);
    }
    if (c->r[ESP] >= STACK_BASE && (uint64_t)c->r[ESP] + 32 <= (uint64_t)STACK_BASE + STACK_SIZE) {  /* top of the guest stack: return addresses show who called */
        const uint32_t *sp = (const uint32_t *)(uintptr_t)c->r[ESP];
        snprintf(b, sizeof b, "[crash] stack: %08x %08x %08x %08x %08x %08x %08x %08x\n", sp[0], sp[1], sp[2], sp[3], sp[4], sp[5], sp[6], sp[7]);
        crash_write(b);
    }
    snprintf(b, sizeof b, "[crash] guest heap used %u KB, free-listed %u KB, of %u KB; live surfaces %d, sound buffers %d\n[crash] last API/COM calls (newest first): %s\n", used, fr, tot, ns, nd, api);
    crash_write(b);
    siglongjmp(crash_jb, 1);
}
static void crash_install(void) {
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash_handler; sa.sa_flags = SA_SIGINFO | SA_NODEFER; sigemptyset(&sa.sa_mask);
    for (int i = 0; i < 4; i++) sigaction(crash_sigs[i], &sa, &old_sa[i]);
}

/* ---- on-demand sampling profiler: `touch mxt_prof_now` in the game folder starts a 12 s window; report goes to the log ---- */
static char trig_path[1100];
static int prof_auto;                       /* file mxt_prof_auto in the game folder: profile 45 s into every race (off for normal users: it slows the game for 12 s) */
static volatile int prof_req;                 /* set by the PROF button */
void mxt_host_prof(void) { prof_req = 1; }
static uint32_t pf_addr[65536], pf_cnt[65536], pf_bucket[4096], pf_api, pf_total;
static uint64_t pf_slow0[768];
static uint32_t pr_addr[32768], pr_cnt[32768], pr2_addr[32768], pr2_cnt[32768];
static void pf_hist(uint32_t *ad, uint32_t *ct, uint32_t mask, uint32_t a) {
    uint32_t h = (a * 2654435761u) >> 16; h &= mask;
    for (uint32_t tries = 0; tries <= mask; tries++, h = (h + 1) & mask)   /* bounded probe: a full table drops the sample instead of spinning forever */
        if (!ct[h] || ad[h] == a) { ad[h] = a; ct[h]++; return; }
}
static int pf_incode(uint32_t a) { return a >= 0x410000 && a < 0x480000; }
static void prof_add(const x86_cpu *c) {
    uint32_t a = c->eip; pf_total++;
    if (a >= HLE_BASE) { pf_api++; return; }
    if (pf_incode(a)) pf_bucket[(a - 0x410000) >> 8]++;
    pf_hist(pf_addr, pf_cnt, 0xffff, a);
    uint32_t bp = c->r[EBP];                       /* caller chain through the frame pointer chain */
    if (bp >= STACK_BASE && (uint64_t)bp + 8 < (uint64_t)STACK_BASE + STACK_SIZE) {      /* 64-bit: ebp can be 0xfffffffe, bp+8 must not wrap */
        uint32_t r1 = *(uint32_t *)(uintptr_t)(bp + 4), nb = *(uint32_t *)(uintptr_t)bp;
        if (pf_incode(r1)) pf_hist(pr_addr, pr_cnt, 0x7fff, r1);
        if (nb > bp && nb >= STACK_BASE && (uint64_t)nb + 8 < (uint64_t)STACK_BASE + STACK_SIZE) {
            uint32_t r2 = *(uint32_t *)(uintptr_t)(nb + 4); if (pf_incode(r2)) pf_hist(pr2_addr, pr2_cnt, 0x7fff, r2);
        }
    }
}
static int pf_cmp(const void *x, const void *y) { uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y; return a < b ? 1 : a > b ? -1 : 0; }
static void pf_top(const char *title, uint32_t *ad, uint32_t *ct, int size, int lim) {
    static uint64_t v[65536]; int n = 0;
    for (int i = 0; i < size; i++) if (ct[i]) v[n++] = ((uint64_t)ct[i] << 32) | ad[i];
    qsort(v, n, sizeof v[0], pf_cmp);
    fprintf(stderr, "[prof] %s\n", title);
    for (int i = 0; i < n && i < lim; i++) fprintf(stderr, "[prof]   %08x  %5.1f%%\n", (uint32_t)v[i], 100.0 * (v[i] >> 32) / (pf_total ? pf_total : 1));
}
static void tp_report(void);
static void prof_report(void) {
    mxt_trace_draw = 0; mxt_draw_report();
    fprintf(stderr, "[prof] === %u samples (%u in API/HLE) ===\n", pf_total, pf_api);
    static uint64_t b[4096]; int nb = 0;
    for (int i = 0; i < 4096; i++) if (pf_bucket[i]) b[nb++] = ((uint64_t)pf_bucket[i] << 32) | (0x410000u + i * 256);
    qsort(b, nb, sizeof b[0], pf_cmp);
    fprintf(stderr, "[prof] hottest 256-byte blocks\n");
    for (int i = 0; i < nb && i < 16; i++) fprintf(stderr, "[prof]   %08x  %5.1f%%\n", (uint32_t)b[i], 100.0 * (b[i] >> 32) / (pf_total ? pf_total : 1));
    for (int i = 0; i < nb && i < 8; i++) {          /* raw code of the hottest blocks: lets a native hook be written without the exe */
        uint32_t a = (uint32_t)b[i]; const uint8_t *p = (const uint8_t *)(uintptr_t)a;
        for (int r = 0; r < 256; r += 32) {
            char ln[160]; int k = snprintf(ln, sizeof ln, "[prof] code %08x:", a + r);
            for (int x = 0; x < 32; x++) k += snprintf(ln + k, sizeof ln - (size_t)k, " %02x", p[r + x]);
            fprintf(stderr, "%s\n", ln);
        }
    }
    {   /* opcodes that fell back to the slow reference interpreter during the window */
        static uint64_t sv[768]; int ns = 0; uint64_t tot = 0;
        for (int i = 0; i < 768; i++) { uint64_t d = x86_slow_hist[i] - pf_slow0[i]; tot += d; if (d) sv[ns++] = (d << 10) | (uint64_t)i; }
        qsort(sv, ns, sizeof sv[0], pf_cmp);
        fprintf(stderr, "[prof] slow-path instructions: %llu (%.1f%% of ~%llu sampled-window instructions)\n", (unsigned long long)tot,
                100.0 * tot / (pf_total ? (double)pf_total * 211 : 1), (unsigned long long)pf_total * 211);
        for (int i = 0; i < ns && i < 16; i++) { int k = (int)(sv[i] & 1023); uint64_t cnt = sv[i] >> 10;
            fprintf(stderr, "[prof]   slow %s%02x  %llu\n", k >= 512 ? "66 " : k >= 256 ? "0f " : "", k & 255, (unsigned long long)cnt); }
    }
    pf_top("hottest single addresses", pf_addr, pf_cnt, 65536, 24);
    pf_top("callers (return address, 1 level)", pr_addr, pr_cnt, 32768, 16);
    pf_top("callers (2 levels up)", pr2_addr, pr2_cnt, 32768, 16);
    tp_report();
}


/* ---- v49: TIME-based profile.  The [prof] block list above counts dispatches (a native hook counts as one), so it cannot say where the time goes.
 * This sampler thread wakes every ~0.5 ms during the PROF window and records what the game thread is doing right now: guest code (256-byte block /
 * single address of the instruction that started last, a hook is charged to its first address), an API/HLE call (by name), or the host's own per-frame
 * snapshot work (8-bit -> ARGB copy for the UI). */
static volatile int tp_run, tp_host;
static pthread_t tp_th; static int tp_th_ok;
static uint32_t tp_n, tp_nhost, tp_napi, tp_ncode, tp_nother, tp_bucket[4096], tp_apic[2048], tp_addr[16384], tp_cnt[16384];
static void *tp_thread(void *arg) {
    (void)arg;
    while (tp_run) {
        struct timespec ts = { 0, 500000 }; nanosleep(&ts, 0);
        const x86_cpu *cc = crash_cpu; if (!cc || !tp_run) continue;
        tp_n++;
        if (tp_host) { tp_nhost++; continue; }
        uint32_t e = cc->last_eip;
        if (e >= HLE_BASE) { tp_napi++; uint32_t i = (e - HLE_BASE) / 4; if (i < 2048) tp_apic[i]++; }
        else if (pf_incode(e)) { tp_ncode++; tp_bucket[(e - 0x410000) >> 8]++; pf_hist(tp_addr, tp_cnt, 0x3fff, e); }
        else tp_nother++;
    }
    return 0;
}
static void tp_start(void) {
    memset(tp_bucket, 0, sizeof tp_bucket); memset(tp_apic, 0, sizeof tp_apic); memset(tp_addr, 0, sizeof tp_addr); memset(tp_cnt, 0, sizeof tp_cnt);
    tp_n = tp_nhost = tp_napi = tp_ncode = tp_nother = 0; tp_host = 0; tp_run = 1;
    tp_th_ok = pthread_create(&tp_th, 0, tp_thread, 0) == 0; if (!tp_th_ok) tp_run = 0;
}
static void tp_report(void) {
    if (!tp_th_ok) return;
    tp_run = 0; pthread_join(tp_th, 0); tp_th_ok = 0;
    double n = tp_n ? (double)tp_n : 1;
    fprintf(stderr, "[tprof] === %u time samples (0.5 ms): guest code %.1f%%, API/HLE %.1f%%, host frame snapshot %.1f%%, other %.1f%% ===\n", tp_n,
            100.0 * tp_ncode / n, 100.0 * tp_napi / n, 100.0 * tp_nhost / n, 100.0 * tp_nother / n);
    static uint64_t v[16384]; int k = 0;
    for (int i = 0; i < 4096; i++) if (tp_bucket[i]) v[k++] = ((uint64_t)tp_bucket[i] << 32) | (0x410000u + (uint32_t)i * 256);
    qsort(v, k, sizeof v[0], pf_cmp);
    fprintf(stderr, "[tprof] hottest 256-byte blocks (time)\n");
    for (int i = 0; i < k && i < 20; i++) fprintf(stderr, "[tprof]   %08x  %5.1f%%\n", (uint32_t)v[i], 100.0 * (v[i] >> 32) / n);
    k = 0; for (int i = 0; i < 2048; i++) if (tp_apic[i]) v[k++] = ((uint64_t)tp_apic[i] << 32) | (uint32_t)i;
    qsort(v, k, sizeof v[0], pf_cmp);
    fprintf(stderr, "[tprof] API/HLE time by call\n");
    for (int i = 0; i < k && i < 12; i++) fprintf(stderr, "[tprof]   %-32s %5.1f%%\n", mxt_hle_name((uint32_t)v[i]), 100.0 * (v[i] >> 32) / n);
    k = 0; for (int i = 0; i < 16384; i++) if (tp_cnt[i]) v[k++] = ((uint64_t)tp_cnt[i] << 32) | tp_addr[i];
    qsort(v, k, sizeof v[0], pf_cmp);
    fprintf(stderr, "[tprof] hottest single addresses (time)\n");
    for (int i = 0; i < k && i < 16; i++) fprintf(stderr, "[tprof]   %08x  %5.1f%%\n", (uint32_t)v[i], 100.0 * (v[i] >> 32) / n);
}

static void *game_thread(void *arg) {
    (void)arg;
    mxt_pe_info in;
    int rc = mxt_pe_load(exe, &in);
    if (rc) { snprintf(stop_text, sizeof stop_text, "load failed: %s", mxt_pe_strerror(rc)); goto done; }
    apply_inmem_patches(exe);
    { char dir[1024]; snprintf(dir, sizeof dir, "%s", exe);
      char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else strcpy(dir, ".");
      mxt_set_game_dir(dir); snprintf(trig_path, sizeof trig_path, "%s/mxt_prof_now", dir); { char ap[1100]; snprintf(ap, sizeof ap, "%s/mxt_prof_auto", dir); prof_auto = access(ap, F_OK) == 0; }
      { char sp[1100]; snprintf(sp, sizeof sp, "%s/mxt_sound_off", dir);
        if (access(sp, F_OK) == 0) { mxt_audio_off = 1; fprintf(stderr, "[audio] sound OFF (mxt_sound_off exists)\n"); } }
      { char vp[1100]; snprintf(vp, sizeof vp, "%s/mxt_hooks_verify", dir);
        if (access(vp, F_OK) == 0) { x86_hooks_verify = 1; fprintf(stderr, "[verify] ALL region hooks run in VERIFY mode (mxt_hooks_verify exists): slower, but every call is checked against the reference\n"); } }
      { char rp[1100]; snprintf(rp, sizeof rp, "%s/mxt_regions_off", dir);
        if (access(rp, F_OK) == 0) { mxt_new_regions = 0; fprintf(stderr, "[hooks] v54 regions OFF (mxt_regions_off exists): only the four v53 mapper regions\n"); } }
      { char hp[1100]; snprintf(hp, sizeof hp, "%s/mxt_hooks_off", dir);
        if (access(hp, F_OK) == 0) { mxt_new_hooks = 0; fprintf(stderr, "[hooks] race hooks OFF (mxt_hooks_off exists)\n"); }
        snprintf(hp, sizeof hp, "%s/mxt_trace_on", dir);
        if (access(hp, F_OK) == 0) { mxt_trace = 1; fprintf(stderr, "[trace] layout tracer ON (mxt_trace_on exists)\n"); } } }
    if (mxt_hle_init(&in)) { snprintf(stop_text, sizeof stop_text, "hle init failed"); goto done; }
    void *s = mmap((void *)(uintptr_t)STACK_BASE, STACK_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (s == MAP_FAILED || (uintptr_t)s != STACK_BASE) { snprintf(stop_text, sizeof stop_text, "stack map failed"); goto done; }
    void *t = mmap((void *)(uintptr_t)0x001F0000u, 0x1000, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (t == MAP_FAILED || (uintptr_t)t != 0x001F0000u) { snprintf(stop_text, sizeof stop_text, "teb map failed"); goto done; }
    uint32_t *teb = (uint32_t *)t;
    teb[0] = 0xFFFFFFFFu; teb[1] = STACK_BASE + STACK_SIZE; teb[2] = STACK_BASE; teb[6] = 0x001F0000u;

    static x86_cpu c; memset(&c, 0, sizeof c);
    c.fs_base = 0x001F0000u; c.fcw = 0x37f;
    x86_hle = mxt_hle_call;
    c.eip = in.entry_va;
    c.r[ESP] = STACK_BASE + STACK_SIZE - 16;
    c.eflags = 2;
    uint32_t last = 0xFFFFFFFFu;
    game_tid = pthread_self(); crash_cpu = &c; crash_install();
    if (sigsetjmp(crash_jb, 1)) {                 /* landed here from crash_handler(): report it as the stop reason */
        c.stopped = 1; snprintf(c.stop_reason, sizeof c.stop_reason, "%s", crash_text);
    } else {
    crash_armed = 1;
    while (!c.stopped && !want_stop) {
        static int pf_on, pf_chk; static double pf_end;
        static double race_since; static int race_done;
        if (!pf_on && (++pf_chk & 255) == 0) {      /* every ~100 ms: auto profile 45 s into each race, or when the trigger file exists */
            struct timespec tq; clock_gettime(CLOCK_MONOTONIC, &tq); double nowq = tq.tv_sec + tq.tv_nsec / 1e9;
            if (racing && prof_auto) { if (!race_since) race_since = nowq; else if (!race_done && nowq - race_since > 45.0) { race_done = 1; prof_req = 1; fprintf(stderr, "[prof] auto: 45 s into the race\n"); } }
            else { race_since = 0; race_done = 0; }
            if (access(trig_path, F_OK) == 0) { unlink(trig_path); prof_req = 1; }
        }
        if (!pf_on && prof_req) {
            prof_req = 0; memset(pf_addr, 0, sizeof pf_addr); memset(pf_cnt, 0, sizeof pf_cnt); memset(pf_bucket, 0, sizeof pf_bucket);
            memset(pr_addr, 0, sizeof pr_addr); memset(pr_cnt, 0, sizeof pr_cnt); memset(pr2_addr, 0, sizeof pr2_addr); memset(pr2_cnt, 0, sizeof pr2_cnt);
            memcpy(pf_slow0, x86_slow_hist, sizeof pf_slow0); mxt_draw_clear(); mxt_trace_draw = 1; pf_total = pf_api = 0; struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0); pf_end = t0.tv_sec + t0.tv_nsec / 1e9 + 12.0; pf_on = 1; tp_start();
            fprintf(stderr, "[prof] sampling for 12 s (racing=%d)\n", racing);
        }
        x86_run(&c, pf_on ? 211 : 4096);
        if (pf_on) { prof_add(&c); struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
            if (t1.tv_sec + t1.tv_nsec / 1e9 >= pf_end) { prof_report(); pf_on = 0; } }
        { uint32_t e = c.eip; if (e >= 0x46c8acu && e < 0x46d000u) race_hits++; }   /* texture mapper: only the race uses it */
        if (mxt_frames != last) {                 /* a new frame: take a snapshot for the UI thread */
            last = mxt_frames; tp_host = 1;
            apply_inf_time(c.eip);
            if (race_hits > 20) { if (race_score < 20) race_score++; } else if (race_score > 0) race_score--;
            int old_racing = racing, strip_nb = -1;
            race_hits = 0; int rc = race_score >= 3;   /* local: the UI thread must never see this intermediate guess */
            static uint32_t tmp[MAXPIX]; uint32_t w, h;
            if (mxt_get_frame_argb(tmp, &w, &h) == 0 && w > 0 && h > 0 && w * h <= MAXPIX) {
                pthread_mutex_lock(&fmu); memcpy(shot, tmp, (size_t)w * h * 4); shot_w = w; shot_h = h; shot_n = mxt_frames; pthread_mutex_unlock(&fmu);
                if (w >= 800) {   /* wide build: menus only use the left 640 columns, the race fills the whole width.
                                   * Probe those right-hand columns, then clear them: the race redraws them every frame, stale pixels never come back. */
                    strip_nb = mxt_strip_probe(640, 1);
                    {   /* entering the race needs a SUSTAINED full strip (>=3 frames and >=120 ms): one-frame spikes in menus must not flip the layout */
                        struct timespec tn; clock_gettime(CLOCK_MONOTONIC, &tn); double now = tn.tv_sec + tn.tv_nsec / 1e9;
                        static int run, peak, spikes; static double run_t0;
                        if (strip_nb >= 1500) {
                            if (!run) { run_t0 = now; peak = 0; }
                            run++; if (strip_nb > peak) peak = strip_nb;
                            if (strip_hold > 0 || (run >= 3 && now - run_t0 >= 0.12)) strip_hold = 20;
                        } else {
                            if (run && strip_hold == 0 && spikes < 40) { spikes++; fprintf(stderr, "[host] frame %u: strip spike ignored (%d frames, peak %d)\n", mxt_frames, run, peak); }
                            run = 0;
                            if (strip_hold > 0) strip_hold -= (strip_nb == 0 ? 5 : 1);
                            if (strip_hold < 0) strip_hold = 0;
                        }
                    }   /* a race fills (nearly) all ~2900 sampled points; stray pixels do not */
                    rc = strip_hold > 0;
                }
            }
            racing = rc;
            if (racing != old_racing) { uint32_t hu, hf, ht; int ns, nd; mxt_heap_stats(&hu, &hf, &ht); mxt_com_counts(&ns, &nd);
                fprintf(stderr, "[host] frame %u: racing %d -> %d (strip=%d, mapper score=%d) heap %uK/%uK surf=%d dsb=%d\n", mxt_frames, old_racing, racing, strip_nb, race_score, hu, ht, ns, nd); }
            { static struct timespec t0; static uint32_t f0; struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
              if (!t0.tv_sec) { t0 = t1; f0 = mxt_frames; }
              double dt = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
              if (dt >= 5.0) { { uint32_t hu, hf, ht; int ns, nd; mxt_heap_stats(&hu, &hf, &ht); mxt_com_counts(&ns, &nd);
                fprintf(stderr, "[host] %.1f fps (game frames), picture %ux%u, racing=%d, strip=%d, bpp=%u, blt=%u lock=%u flip=%u | heap %uK/%uK (free %uK) surf=%d dsb=%d snd=%u/%d\n", (mxt_frames - f0) / dt, shot_w, shot_h, racing, strip_nb, mxt_disp_bpp_now(), mxt_st_blt, mxt_st_lock, mxt_st_flip, hu, ht, hf, ns, nd, mxt_audio_plays(), mxt_audio_active()); } mxt_st_blt = mxt_st_lock = mxt_st_flip = 0; t0 = t1; f0 = mxt_frames; } }
        tp_host = 0; }
    }
    crash_armed = 0;
                if (x86_hooks_verify) x86_regions_report();
    }
    snprintf(stop_text, sizeof stop_text, "%s", c.stopped ? c.stop_reason : "stopped by host");
    fprintf(stderr, "[host] game stopped: %s (eip=%08x)\n", stop_text, c.eip);
done:
    running = 0;
    return 0;
}

int mxt_host_start(const char *exe_path) {
    if (started) return -1;                       /* the loader maps at fixed addresses: one game per process */
    snprintf(exe, sizeof exe, "%s", exe_path);
    {   /* everything the game/loader prints to stderr goes to mxt_log.txt next to the exe (the old one is kept as mxt_log_prev.txt) */
        char dir[1024], lp[1100], pp[1100]; snprintf(dir, sizeof dir, "%s", exe_path);
        char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else strcpy(dir, ".");
        snprintf(lp, sizeof lp, "%s/mxt_log.txt", dir); snprintf(pp, sizeof pp, "%s/mxt_log_prev.txt", dir);
        rename(lp, pp);
        int fd = open(lp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 2); close(fd); }
        fprintf(stderr, "[host] start %s (core v64)\n", exe_path);
    }
    stop_text[0] = 0; want_stop = 0; running = 1; started = 1;
    if (pthread_create(&th, 0, game_thread, 0)) { running = 0; started = 0; return -2; }
    return 0;
}
extern volatile int mxt_joy_on; extern volatile int mxt_joy_axis[3]; extern volatile uint32_t mxt_joy_buttons;
void mxt_host_joy(int on, int x, int y, int z, uint32_t buttons) { mxt_joy_axis[0] = x; mxt_joy_axis[1] = y; mxt_joy_axis[2] = z; mxt_joy_buttons = buttons; mxt_joy_on = on; }
extern volatile int mxt_fps_cap;
void mxt_host_fps_cap(int fps) { mxt_fps_cap = fps < 0 ? 0 : fps; }
void mxt_host_stop(void) { want_stop = 1; }
int mxt_host_running(char *reason, int n) { if (reason && n > 0) snprintf(reason, n, "%s", stop_text); return running; }
uint32_t mxt_host_frame(uint32_t *out) {
    uint32_t n;
    pthread_mutex_lock(&fmu); n = shot_n; if (n) { out[0] = shot_w; out[1] = shot_h; memcpy(out + 2, shot, (size_t)shot_w * shot_h * 4); } pthread_mutex_unlock(&fmu);
    return n;
}
void mxt_host_key(int scan, int down) { if (scan >= 0 && scan < 256) mxt_keys[scan] = down ? 0x80 : 0; }
void mxt_host_mouse_move(int x, int y) { mxt_mouse_push(-2000, -2000); mxt_mouse_push(x, y); }
void mxt_host_mouse_button(int b, int down) { if (b >= 0 && b < 4) mxt_mouse_btn[b] = down ? 1 : 0; }
int mxt_host_racing(void) { return racing; }
