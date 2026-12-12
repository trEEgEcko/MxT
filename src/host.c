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

#define STACK_BASE 0x00200000u
#define STACK_SIZE 0x00100000u

static pthread_t th;
static volatile int running, want_stop, started;
static char stop_text[200];
static char exe[1024];
static volatile int racing;                      /* 1 while the 3D race is on screen (guess from the texture-mapper load) */
static int race_hits, race_score;
static pthread_mutex_t fmu = PTHREAD_MUTEX_INITIALIZER;
#define MAXPIX (1024 * 768)
static uint32_t shot[MAXPIX], shot_n, shot_w = 640, shot_h = 480;

static void *game_thread(void *arg) {
    (void)arg;
    mxt_pe_info in;
    int rc = mxt_pe_load(exe, &in);
    if (rc) { snprintf(stop_text, sizeof stop_text, "load failed: %s", mxt_pe_strerror(rc)); goto done; }
    { char dir[1024]; snprintf(dir, sizeof dir, "%s", exe);
      char *sl = strrchr(dir, '/'); if (sl) *sl = 0; else strcpy(dir, ".");
      mxt_set_game_dir(dir); }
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
        x86_run(&c, 4096);
        { uint32_t e = c.eip; if (e >= 0x46c8acu && e < 0x46d000u) race_hits++; }   /* texture mapper: only the race uses it */
        if (mxt_frames != last) {                 /* a new frame: take a snapshot for the UI thread */
            last = mxt_frames;
            if (race_hits > 20) { if (race_score < 20) race_score++; } else if (race_score > 0) race_score--;
            race_hits = 0; racing = race_score >= 3;
            static uint32_t tmp[MAXPIX]; uint32_t w, h;
            if (mxt_get_frame_argb(tmp, &w, &h) == 0 && w > 0 && h > 0 && w * h <= MAXPIX) {
                pthread_mutex_lock(&fmu); memcpy(shot, tmp, (size_t)w * h * 4); shot_w = w; shot_h = h; shot_n = mxt_frames; pthread_mutex_unlock(&fmu);
                if (w >= 800) {   /* wide build: menus only use the left 640 columns, the race fills the whole width */
                    int nb = 0;
                    for (uint32_t y = 0; y < h; y += 8) for (uint32_t x = 680; x < w; x += 8) if (tmp[y * w + x] & 0xFFFFFFu) nb++;
                    racing = nb >= 40;
                }
            }
        }
    }
    snprintf(stop_text, sizeof stop_text, "%s", c.stopped ? c.stop_reason : "stopped by host");
done:
    running = 0;
    return 0;
}

int mxt_host_start(const char *exe_path) {
    if (started) return -1;                       /* the loader maps at fixed addresses: one game per process */
    snprintf(exe, sizeof exe, "%s", exe_path);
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
