/* host.c - game thread for a window host. Same setup as run_main.c, but no command line. */
#define _GNU_SOURCE
#include "host.h"
#include "pe_loader.h"
#include "x86.h"
#include "hle.h"
#include <pthread.h>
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
static void apply_inmem_patches(void) {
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
}

/* ---- on-demand sampling profiler: `touch mxt_prof_now` in the game folder starts a 12 s window; report goes to the log ---- */
static char trig_path[1100];
static volatile int prof_req;                 /* set by the PROF button */
void mxt_host_prof(void) { prof_req = 1; }
static uint32_t pf_addr[65536], pf_cnt[65536], pf_bucket[4096], pf_api, pf_total;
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
    if (bp >= STACK_BASE && bp + 8 < STACK_BASE + STACK_SIZE) {
        uint32_t r1 = *(uint32_t *)(uintptr_t)(bp + 4), nb = *(uint32_t *)(uintptr_t)bp;
        if (pf_incode(r1)) pf_hist(pr_addr, pr_cnt, 0x7fff, r1);
        if (nb > bp && nb >= STACK_BASE && nb + 8 < STACK_BASE + STACK_SIZE) {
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
static void prof_report(void) {
    fprintf(stderr, "[prof] === %u samples (%u in API/HLE) ===\n", pf_total, pf_api);
    static uint64_t b[4096]; int nb = 0;
    for (int i = 0; i < 4096; i++) if (pf_bucket[i]) b[nb++] = ((uint64_t)pf_bucket[i] << 32) | (0x410000u + i * 256);
    qsort(b, nb, sizeof b[0], pf_cmp);
    fprintf(stderr, "[prof] hottest 256-byte blocks\n");
    for (int i = 0; i < nb && i < 16; i++) fprintf(stderr, "[prof]   %08x  %5.1f%%\n", (uint32_t)b[i], 100.0 * (b[i] >> 32) / (pf_total ? pf_total : 1));
    pf_top("hottest single addresses", pf_addr, pf_cnt, 65536, 24);
    pf_top("callers (return address, 1 level)", pr_addr, pr_cnt, 32768, 16);
    pf_top("callers (2 levels up)", pr2_addr, pr2_cnt, 32768, 16);
}

static void *game_thread(void *arg) {
    (void)arg;
    mxt_pe_info in;
    int rc = mxt_pe_load(exe, &in);
    if (rc) { snprintf(stop_text, sizeof stop_text, "load failed: %s", mxt_pe_strerror(rc)); goto done; }
    apply_inmem_patches();
    { char dir[1024]; snprintf(dir, sizeof dir, "%s", exe);
      char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else strcpy(dir, ".");
      mxt_set_game_dir(dir); snprintf(trig_path, sizeof trig_path, "%s/mxt_prof_now", dir); }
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
    while (!c.stopped && !want_stop) {
        static int pf_on, pf_chk; static double pf_end;
        static double race_since; static int race_done;
        if (!pf_on && (++pf_chk & 255) == 0) {      /* every ~100 ms: auto profile 20 s into each race, or when the trigger file exists */
            struct timespec tq; clock_gettime(CLOCK_MONOTONIC, &tq); double nowq = tq.tv_sec + tq.tv_nsec / 1e9;
            if (racing) { if (!race_since) race_since = nowq; else if (!race_done && nowq - race_since > 20.0) { race_done = 1; prof_req = 1; fprintf(stderr, "[prof] auto: 20 s into the race\n"); } }
            else { race_since = 0; race_done = 0; }
            if (access(trig_path, F_OK) == 0) { unlink(trig_path); prof_req = 1; }
        }
        if (!pf_on && prof_req) {
            prof_req = 0; memset(pf_addr, 0, sizeof pf_addr); memset(pf_cnt, 0, sizeof pf_cnt); memset(pf_bucket, 0, sizeof pf_bucket);
            memset(pr_addr, 0, sizeof pr_addr); memset(pr_cnt, 0, sizeof pr_cnt); memset(pr2_addr, 0, sizeof pr2_addr); memset(pr2_cnt, 0, sizeof pr2_cnt);
            pf_total = pf_api = 0; struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0); pf_end = t0.tv_sec + t0.tv_nsec / 1e9 + 12.0; pf_on = 1;
            fprintf(stderr, "[prof] sampling for 12 s (racing=%d)\n", racing);
        }
        x86_run(&c, pf_on ? 211 : 4096);
        if (pf_on) { prof_add(&c); struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
            if (t1.tv_sec + t1.tv_nsec / 1e9 >= pf_end) { prof_report(); pf_on = 0; } }
        { uint32_t e = c.eip; if (e >= 0x46c8acu && e < 0x46d000u) race_hits++; }   /* texture mapper: only the race uses it */
        if (mxt_frames != last) {                 /* a new frame: take a snapshot for the UI thread */
            last = mxt_frames;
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
            if (racing != old_racing) fprintf(stderr, "[host] frame %u: racing %d -> %d (strip=%d, mapper score=%d)\n", mxt_frames, old_racing, racing, strip_nb, race_score);
            { static struct timespec t0; static uint32_t f0; struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
              if (!t0.tv_sec) { t0 = t1; f0 = mxt_frames; }
              double dt = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
              if (dt >= 5.0) { fprintf(stderr, "[host] %.1f fps (game frames), picture %ux%u, racing=%d, strip=%d, bpp=%u, blt=%u lock=%u flip=%u\n", (mxt_frames - f0) / dt, shot_w, shot_h, racing, strip_nb, mxt_disp_bpp_now(), mxt_st_blt, mxt_st_lock, mxt_st_flip); mxt_st_blt = mxt_st_lock = mxt_st_flip = 0; t0 = t1; f0 = mxt_frames; } }
        }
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
        fprintf(stderr, "[host] start %s\n", exe_path);
    }
    stop_text[0] = 0; want_stop = 0; running = 1; started = 1;
    if (pthread_create(&th, 0, game_thread, 0)) { running = 0; started = 0; return -2; }
    return 0;
}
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
