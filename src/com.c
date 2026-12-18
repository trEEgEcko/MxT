/* com.c - fake DirectDraw / DirectInput / DirectSound COM objects.
 * Each object lives in guest memory: [vtable][refcount][kind][id].
 * Vtable slots point at fake addresses that land in mxt_com_call(). */
#include "hle.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <math.h>
#include <pthread.h>

uint32_t mxt_frames;
uint32_t mxt_st_blt, mxt_st_lock, mxt_st_flip;   /* per-5s call counters, printed by the host fps line */
uint32_t mxt_disp_bpp_now(void);
uint8_t mxt_keys[256];
/* virtual mouse: the host pushes relative moves (one is handed out per poll), buttons are plain flags */
uint8_t mxt_mouse_btn[4];
volatile int mxt_fps_cap;
static int mq_dx[64], mq_dy[64]; static unsigned mq_w, mq_r;
void mxt_mouse_push(int dx, int dy) {
    unsigned w = mq_w; if (w - __atomic_load_n(&mq_r, __ATOMIC_ACQUIRE) >= 64) return;
    mq_dx[w & 63] = dx; mq_dy[w & 63] = dy; __atomic_store_n(&mq_w, w + 1, __ATOMIC_RELEASE);
}
static int mouse_pop(int *dx, int *dy) {
    unsigned r = mq_r; if (r == __atomic_load_n(&mq_w, __ATOMIC_ACQUIRE)) return 0;
    *dx = mq_dx[r & 63]; *dy = mq_dy[r & 63]; __atomic_store_n(&mq_r, r + 1, __ATOMIC_RELEASE); return 1;
}

static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr32(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static uint32_t arg(x86_cpu *c, int i) { return rd32(c->r[ESP] + 4 + 4 * i); }
static void ret(x86_cpu *c, int nargs, uint32_t v) { c->eip = rd32(c->r[ESP]); c->r[ESP] += 4 + 4 * nargs; c->r[EAX] = v; }

enum { K_DD, K_SURF, K_PAL, K_DI, K_DIDEV, K_DS, K_DSBUF, K_CLIP };
typedef struct { const char *n; int a; } msig;
#define N(a) (int)(sizeof(a) / sizeof(a[0]))

static const msig DD1[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"Compact",0},{"CreateClipper",3},{"CreatePalette",4},{"CreateSurface",3},
 {"DuplicateSurface",2},{"EnumDisplayModes",4},{"EnumSurfaces",4},{"FlipToGDISurface",0},{"GetCaps",2},{"GetDisplayMode",1},{"GetFourCCCodes",2},
 {"GetGDISurface",1},{"GetMonitorFrequency",1},{"GetScanLine",1},{"GetVerticalBlankStatus",1},{"Initialize",1},{"RestoreDisplayMode",0},
 {"SetCooperativeLevel",2},{"SetDisplayMode",3},{"WaitForVerticalBlank",2}};
static const msig DD2[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"Compact",0},{"CreateClipper",3},{"CreatePalette",4},{"CreateSurface",3},
 {"DuplicateSurface",2},{"EnumDisplayModes",4},{"EnumSurfaces",4},{"FlipToGDISurface",0},{"GetCaps",2},{"GetDisplayMode",1},{"GetFourCCCodes",2},
 {"GetGDISurface",1},{"GetMonitorFrequency",1},{"GetScanLine",1},{"GetVerticalBlankStatus",1},{"Initialize",1},{"RestoreDisplayMode",0},
 {"SetCooperativeLevel",2},{"SetDisplayMode",5},{"WaitForVerticalBlank",2},{"GetAvailableVidMem",3}};
static const msig SURF[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"AddAttachedSurface",1},{"AddOverlayDirtyRect",1},{"Blt",5},{"BltBatch",3},
 {"BltFast",5},{"DeleteAttachedSurface",2},{"EnumAttachedSurfaces",2},{"EnumOverlayZOrders",3},{"Flip",2},{"GetAttachedSurface",2},{"GetBltStatus",1},
 {"GetCaps",1},{"GetClipper",1},{"GetColorKey",2},{"GetDC",1},{"GetFlipStatus",1},{"GetOverlayPosition",2},{"GetPalette",1},{"GetPixelFormat",1},
 {"GetSurfaceDesc",1},{"Initialize",2},{"IsLost",0},{"Lock",4},{"ReleaseDC",1},{"Restore",0},{"SetClipper",1},{"SetColorKey",2},{"SetOverlayPosition",2},
 {"SetPalette",1},{"Unlock",1},{"UpdateOverlay",5},{"UpdateOverlayDisplay",1},{"UpdateOverlayZOrder",2},{"GetDDInterface",1},{"PageLock",1},
 {"PageUnlock",1},{"SetSurfaceDesc",2}};
static const msig PAL[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"GetCaps",1},{"GetEntries",4},{"Initialize",3},{"SetEntries",4}};
static const msig CLIP[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"GetClipList",3},{"GetHWnd",1},{"Initialize",2},{"IsClipListChanged",1},{"SetClipList",2},{"SetHWnd",2}};
static const msig DI[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"CreateDevice",3},{"EnumDevices",4},{"GetDeviceStatus",1},{"RunControlPanel",2},{"Initialize",2}};
static const msig DIDEV[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"GetCapabilities",1},{"EnumObjects",3},{"GetProperty",2},{"SetProperty",2},{"Acquire",0},
 {"Unacquire",0},{"GetDeviceState",2},{"GetDeviceData",4},{"SetDataFormat",1},{"SetEventNotification",1},{"SetCooperativeLevel",2},{"GetObjectInfo",3},
 {"GetDeviceInfo",1},{"RunControlPanel",2},{"Initialize",3}};
static const msig DS[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"CreateSoundBuffer",3},{"GetCaps",1},{"DuplicateSoundBuffer",2},{"SetCooperativeLevel",2},
 {"Compact",0},{"GetSpeakerConfig",1},{"SetSpeakerConfig",1},{"Initialize",1}};
static const msig DSB[] = {{"QueryInterface",2},{"AddRef",0},{"Release",0},{"GetCaps",1},{"GetCurrentPosition",2},{"GetFormat",3},{"GetVolume",1},{"GetPan",1},
 {"GetFrequency",1},{"GetStatus",1},{"Initialize",2},{"Lock",7},{"Play",3},{"SetCurrentPosition",1},{"SetFormat",1},{"SetVolume",1},{"SetPan",1},
 {"SetFrequency",1},{"Stop",0},{"Unlock",4},{"Restore",0}};

static uint32_t vt_dd1, vt_dd2, vt_surf, vt_pal, vt_clip, vt_di, vt_didev, vt_ds, vt_dsb;

static uint32_t mkvtbl(const char *iface, const msig *m, int n) {
    uint32_t v = mxt_galloc(4 * n);
    for (int i = 0; i < n; i++) {
        char nm[96]; snprintf(nm, sizeof nm, "%s::%s", iface, m[i].n);
        wr32(v + 4 * i, HLE_BASE + 4 * mxt_hle_register("COM", nm, m[i].a + 1));
    }
    return v;
}
static int reclaim_surfs(void);
static int reclaim_dsbs(void);
static void com_pressure(void) { reclaim_surfs(); reclaim_dsbs(); }
static void com_init(void) {
    if (vt_dd1) return;
    mxt_heap_pressure_hook(com_pressure);
    vt_dd1 = mkvtbl("IDirectDraw", DD1, N(DD1));
    vt_dd2 = mkvtbl("IDirectDraw", DD2, N(DD2));
    vt_surf = mkvtbl("IDirectDrawSurface", SURF, N(SURF));
    vt_pal = mkvtbl("IDirectDrawPalette", PAL, N(PAL));
    vt_clip = mkvtbl("IDirectDrawClipper", CLIP, N(CLIP));
    vt_di = mkvtbl("IDirectInput", DI, N(DI));
    vt_didev = mkvtbl("IDirectInputDevice", DIDEV, N(DIDEV));
    vt_ds = mkvtbl("IDirectSound", DS, N(DS));
    vt_dsb = mkvtbl("IDirectSoundBuffer", DSB, N(DSB));
}
static uint32_t mkobj(uint32_t vt, int kind, int id) {
    uint32_t o = mxt_galloc(16);
    if (!o) return 0;
    wr32(o, vt); wr32(o + 4, 1); wr32(o + 8, kind); wr32(o + 12, id);
    return o;
}
uint32_t mxt_com_new_dd(void) { com_init(); return mkobj(vt_dd1, K_DD, 0); }
uint32_t mxt_com_new_di(void) { com_init(); return mkobj(vt_di, K_DI, 0); }
uint32_t mxt_com_new_ds(void) { com_init(); return mkobj(vt_ds, K_DS, 0); }

/* ---- state ---- */
typedef struct { uint32_t w, h, pitch, bpp, buf, caps, obj; int back, pal; uint32_t key; int used, primary; } surf_t;
static surf_t surfs[128]; static int nsurf = 1;           /* id 0 unused */
typedef struct { uint8_t e[256][4]; } pal_t;
static pal_t pals[16]; static int npal = 1;
static uint32_t disp_w = 640, disp_h = 480, disp_bpp = 8;
static int primary_id;
/* v52: DirectSound state.  Format and play state live here; the data stays in guest memory (guest addresses are host addresses).  The mixer
 * (mxt_audio_mix, called from the Android audio thread) reads this under au_mu; every game-thread call that changes playback takes the same lock. */
typedef struct { uint32_t buf, bytes, obj; int used;
    uint32_t freq, orig_freq, blk; uint16_t ch, bits; int primary;
    int playing, looping; double pos;            /* pos = play cursor in source frames */
    int32_t vol, pan; } dsb_t;
static pthread_mutex_t au_mu = PTHREAD_MUTEX_INITIALIZER;
int mxt_audio_off;                               /* 1 = mixer outputs silence (file mxt_sound_off in the game folder) */
static uint32_t au_plays;
static dsb_t dsbs[64]; static int ndsb = 1;

/* ---- slot reclaim ----
 * Surfaces and sound buffers used to be created and never given back: every menu->race->menu cycle burned ~8 surface slots (of 128),
 * a few MB of guest heap, and the game eventually ran out. Now, ONLY when a slot or the heap would otherwise run out, objects the game
 * has released completely (COM refcount 0) are recycled. Refcounts are kept honest by AddRef in QueryInterface/GetAttachedSurface. */
#define OBJ_DEAD 0xDEAD0000u
static int reclaim_surfs(void) {
    int n = 0, back_of_primary = primary_id ? surfs[primary_id].back : 0;
    for (int i = 1; i < nsurf; i++) {
        surf_t *t = &surfs[i];
        if (!t->used || i == primary_id || i == back_of_primary) continue;
        if (!t->obj || rd32(t->obj + 4) != 0) continue;               /* still referenced by the game */
        if (t->back && surfs[t->back].used && t->back != primary_id) {  /* a released flipping chain takes its back buffer with it */
            surf_t *b = &surfs[t->back];
            mxt_gfree_block(b->buf, b->pitch * b->h); if (b->obj) wr32(b->obj + 8, OBJ_DEAD); b->used = 0; b->buf = 0; n++;
        }
        mxt_gfree_block(t->buf, t->pitch * t->h); wr32(t->obj + 8, OBJ_DEAD); t->used = 0; t->buf = 0; n++;
    }
    { static int logged; if (n && logged++ < 12) fprintf(stderr, "[com] reclaimed %d dead surface(s)\n", n); }
    return n;
}
static int new_surf(uint32_t w, uint32_t h, uint32_t bpp, uint32_t caps) {
    int id = 0;
    for (int tries = 0; tries < 2 && !id; tries++) {
        for (int i = 1; i < nsurf; i++) if (!surfs[i].used) { id = i; break; }
        if (!id && nsurf < 128) id = nsurf++;
        if (!id && tries == 0) reclaim_surfs();
    }
    if (!id) { fprintf(stderr, "[com] OUT OF SURFACE SLOTS (128 in use)\n"); return 0; }
    surf_t *s = &surfs[id];
    uint32_t pitch = (w * (bpp / 8) + 3) & ~3u, buf = mxt_galloc(pitch * h);   /* the heap asks us to reclaim dead objects before it gives up */
    if (!buf) { s->used = 0; return 0; }
    s->w = w; s->h = h; s->bpp = bpp; s->caps = caps; s->back = 0; s->pal = 0; s->key = 0xFFFFFFFFu;
    s->pitch = pitch; s->buf = buf;
    s->obj = mkobj(vt_surf, K_SURF, id);
    if (!s->obj) { s->used = 0; return 0; }
    s->used = 1; s->primary = !!(caps & 0x200);
    return id;
}
/* a surface from a guest COM pointer; 0 if the pointer is not a live surface object (stale, released, garbage) */
static surf_t *surf_from_obj(uint32_t o) {
    if (!o) return 0;
    uint32_t id = rd32(o + 12);
    if (rd32(o + 8) != K_SURF || id == 0 || id >= (uint32_t)nsurf || !surfs[id].used) return 0;
    return &surfs[id];
}
void mxt_com_counts(int *surfaces, int *soundbufs) {
    int a = 0, b = 0;
    for (int i = 1; i < nsurf; i++) if (surfs[i].used) a++;
    for (int i = 1; i < ndsb; i++) if (dsbs[i].used) b++;
    if (surfaces) *surfaces = a; if (soundbufs) *soundbufs = b;
}
static int reclaim_dsbs(void) {
    int n = 0;
    for (int i = 1; i < ndsb; i++) {
        dsb_t *d = &dsbs[i];
        if (!d->used || !d->obj || rd32(d->obj + 4) != 0) continue;
        int shared = 0;                                                  /* duplicates share the original's memory */
        for (int j = 1; j < ndsb; j++) if (j != i && dsbs[j].used && d->buf && dsbs[j].buf == d->buf) shared = 1;
        if (!shared && d->buf) mxt_gfree_block(d->buf, d->bytes);
        pthread_mutex_lock(&au_mu); d->playing = 0; d->used = 0; d->buf = 0; pthread_mutex_unlock(&au_mu);
        wr32(d->obj + 8, OBJ_DEAD); n++;
    }
    { static int logged; if (n && logged++ < 12) fprintf(stderr, "[com] reclaimed %d dead sound buffer(s)\n", n); }
    return n;
}
static int dsb_new(uint32_t bytes, uint32_t buf, int dup) {
    int id = 0;
    for (int tries = 0; tries < 2 && !id; tries++) {
        for (int i = 1; i < ndsb; i++) if (!dsbs[i].used) { id = i; break; }
        if (!id && ndsb < 64) id = ndsb++;
        if (!id && tries == 0) reclaim_dsbs();
    }
    if (!id) { fprintf(stderr, "[com] OUT OF SOUND BUFFER SLOTS (64 in use)\n"); return 0; }
    if (!dup && bytes) { buf = mxt_galloc(bytes); if (!buf) return 0; }
    pthread_mutex_lock(&au_mu);
    { dsb_t *q = &dsbs[id]; q->bytes = bytes; q->buf = buf; q->used = 1;
      q->freq = q->orig_freq = 22050; q->ch = 1; q->bits = 16; q->blk = 2; q->primary = 0; q->playing = q->looping = 0; q->pos = 0; q->vol = 0; q->pan = 0; }
    pthread_mutex_unlock(&au_mu);
    dsbs[id].obj = mkobj(vt_dsb, K_DSBUF, id);
    if (!dsbs[id].obj) { dsbs[id].used = 0; return 0; }
    return id;
}
static void fill_pixfmt(uint32_t p, uint32_t bpp) {
    memset((void *)(uintptr_t)p, 0, 32); wr32(p, 32);
    if (bpp == 8) { wr32(p + 4, 0x60); wr32(p + 12, 8); }
    else if (bpp == 16) { wr32(p + 4, 0x40); wr32(p + 12, 16); wr32(p + 16, 0xF800); wr32(p + 20, 0x7E0); wr32(p + 24, 0x1F); }
    else { wr32(p + 4, 0x40); wr32(p + 12, bpp); wr32(p + 16, 0xFF0000); wr32(p + 20, 0xFF00); wr32(p + 24, 0xFF); }
}
static void fill_desc(uint32_t d, surf_t *s) {
    uint32_t sz = rd32(d); if (!sz) sz = 108;
    memset((void *)(uintptr_t)d, 0, sz > 108 ? 108 : sz); wr32(d, sz);
    wr32(d + 4, 0x1 | 0x2 | 0x4 | 0x8 | 0x800 | 0x1000);
    wr32(d + 8, s->h); wr32(d + 12, s->w); wr32(d + 16, s->pitch); wr32(d + 36, s->buf);
    fill_pixfmt(d + 72, s->bpp); wr32(d + 104, s->caps);
}
static int rect_get(uint32_t r, surf_t *s, int32_t *x0, int32_t *y0, int32_t *x1, int32_t *y1) {
    if (r) { *x0 = (int32_t)rd32(r); *y0 = (int32_t)rd32(r + 4); *x1 = (int32_t)rd32(r + 8); *y1 = (int32_t)rd32(r + 12); }
    else { *x0 = 0; *y0 = 0; *x1 = (int32_t)s->w; *y1 = (int32_t)s->h; }
    if (*x0 < 0) *x0 = 0; if (*y0 < 0) *y0 = 0;
    if (*x1 > (int32_t)s->w) *x1 = (int32_t)s->w; if (*y1 > (int32_t)s->h) *y1 = (int32_t)s->h;
    return *x1 > *x0 && *y1 > *y0;
}
static uint32_t getpx(surf_t *s, int x, int y) { uint32_t bp = s->bpp / 8; uint32_t v = 0; memcpy(&v, (void *)(uintptr_t)(s->buf + y * s->pitch + x * bp), bp); return v; }
static void putpx(surf_t *s, int x, int y, uint32_t v) { uint32_t bp = s->bpp / 8; memcpy((void *)(uintptr_t)(s->buf + y * s->pitch + x * bp), &v, bp); }
static void blit(surf_t *d, int32_t dx0, int32_t dy0, int32_t dx1, int32_t dy1, surf_t *s, int32_t sx0, int32_t sy0, int32_t sx1, int32_t sy1, int key) {
    int dw = dx1 - dx0, dh = dy1 - dy0, sw = sx1 - sx0, sh = sy1 - sy0;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || d->bpp != s->bpp) return;
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {
        uint32_t v = getpx(s, sx0 + x * sw / dw, sy0 + y * sh / dh);
        if (key && v == (s->key & ((s->bpp == 8) ? 0xff : 0xffffffffu))) continue;
        putpx(d, dx0 + x, dy0 + y, v);
    }
}

/* ---- EnumDisplayModes: report a handful of ordinary modes to the game's callback ---- */
static const uint32_t modes[][3] = {{1056,480,8},{1056,480,16},{1024,480,8},{1024,480,16},{960,432,8},{960,432,16},{640,480,8},{640,480,16},{640,480,32},{800,600,8},{800,600,16},{800,600,32},{1024,768,8},{1024,768,16}};
static uint32_t enum_desc;
static int enum_next(x86_cpu *c, uint32_t state, uint32_t result) {
    uint32_t th = arg(c, 0), cb = arg(c, 4), ctx = arg(c, 3); (void)th;
    if (state > 0 && result == 0) { ret(c, 5, 0); return 0; }        /* callback asked to stop */
    if (state >= sizeof modes / sizeof modes[0]) { ret(c, 5, 0); return 0; }
    if (!enum_desc) enum_desc = mxt_galloc(128);
    surf_t t = {0}; t.w = modes[state][0]; t.h = modes[state][1]; t.bpp = modes[state][2]; t.pitch = t.w * t.bpp / 8;
    memset((void *)(uintptr_t)enum_desc, 0, 128); wr32(enum_desc, 108);
    fill_desc(enum_desc, &t);
    wr32(enum_desc + 4, 0x2 | 0x4 | 0x8 | 0x1000 | 0x40000); wr32(enum_desc + 24, 60);
    uint32_t args[2] = { enum_desc, ctx };
    return mxt_call_guest(c, cb, 2, args, enum_next, state + 1);
}

static const char *after(const char *n) { const char *p = strstr(n, "::"); return p ? p + 2 : n; }

int mxt_com_call(x86_cpu *c, const char *name, int na) {
    const char *m = after(name);
    uint32_t th = arg(c, 0);
    int kind = (int)rd32(th + 8), id = (int)rd32(th + 12);
#define IS(x) (strcmp(m, x) == 0)
#define RET(v) do { ret(c, na, (v)); return 0; } while (0)
    if (IS("AddRef")) { wr32(th + 4, rd32(th + 4) + 1); RET(rd32(th + 4)); }
    if (IS("Release")) { uint32_t r = rd32(th + 4); if (r) r--; wr32(th + 4, r);
        if (r == 0 && kind == K_DSBUF && id > 0 && id < 64) { pthread_mutex_lock(&au_mu); dsbs[id].playing = 0; pthread_mutex_unlock(&au_mu); }
        RET(r); }
    if (IS("QueryInterface")) {
        uint32_t g = rd32(arg(c, 1)), out = arg(c, 2);
        if (kind == K_DD && g == 0x6C14DB80u) { wr32(out, th); RET(0); }
        if (kind == K_DD && g == 0xB3A6F3E0u) { wr32(out, mkobj(vt_dd2, K_DD, 0)); RET(0); }
        if (kind == K_SURF && (g == 0x6C14DB81u || g == 0x57805885u || g == 0xDA044E00u)) { wr32(th + 4, rd32(th + 4) + 1); wr32(out, th); RET(0); }
        if (g == 0x00000000u) { if (kind == K_SURF) wr32(th + 4, rd32(th + 4) + 1); wr32(out, th); RET(0); }
        fprintf(stderr, "[com] QueryInterface(%s) refused, iid %08x\n", name, g);
        wr32(out, 0); RET(0x80004002u);
    }
    if (kind == K_DD) {
        if (IS("SetDisplayMode")) { disp_w = arg(c, 1); disp_h = arg(c, 2); disp_bpp = arg(c, 3); fprintf(stderr, "[com] display mode %ux%ux%u\n", disp_w, disp_h, disp_bpp); RET(0); }
        if (IS("GetDisplayMode")) { surf_t t = {0}; t.w = disp_w; t.h = disp_h; t.bpp = disp_bpp; t.pitch = disp_w * disp_bpp / 8; fill_desc(arg(c, 1), &t); RET(0); }
        if (IS("CreateSurface")) {
            uint32_t d = arg(c, 1), flags = rd32(d + 4), caps = (flags & 1) ? rd32(d + 104) : 0;
            int s;
            if (caps & 0x200) {
                s = new_surf(disp_w, disp_h, disp_bpp, caps); primary_id = s;
                if (s && (flags & 0x20) && rd32(d + 20) >= 1) { int b = new_surf(disp_w, disp_h, disp_bpp, 4 | 0x40); surfs[s].back = b; }
            } else {
                uint32_t w = (flags & 4) ? rd32(d + 12) : disp_w, h = (flags & 2) ? rd32(d + 8) : disp_h, bpp = disp_bpp;
                if ((flags & 0x1000) && rd32(d + 84)) bpp = rd32(d + 84);
                if (!w || !h) RET(0x80070057u);
                s = new_surf(w, h, bpp, caps);
            }
            if (!s) RET(0x8007000Eu);   /* DDERR_OUTOFMEMORY */
            fprintf(stderr, "[com] CreateSurface -> #%d %ux%ux%u caps=%x\n", s, surfs[s].w, surfs[s].h, surfs[s].bpp, caps);
            wr32(arg(c, 2), surfs[s].obj); RET(0);
        }
        if (IS("CreatePalette")) {
            uint32_t flags = arg(c, 1), ent = arg(c, 2); if (npal >= 16) RET(0x8876017Cu);
            if (ent) memcpy(pals[npal].e, (void *)(uintptr_t)ent, (flags & 0x04) ? 1024 : 4 * 16);
            wr32(arg(c, 3), mkobj(vt_pal, K_PAL, npal)); npal++; RET(0);
        }
        if (IS("CreateClipper")) { wr32(arg(c, 2), mkobj(vt_clip, K_CLIP, 0)); RET(0); }
        if (IS("GetCaps")) {
            uint32_t p = arg(c, 1); if (p) { uint32_t sz = rd32(p); if (!sz || sz > 512) sz = 380; memset((void *)(uintptr_t)p, 0, sz); wr32(p, sz);
                wr32(p + 4, 0x40 | 0x400000 | 0x40000000); wr32(p + 60, 0x400000); wr32(p + 64, 0x3f0000); }
            if (arg(c, 2)) { uint32_t q = arg(c, 2); uint32_t sz = rd32(q); if (!sz || sz > 512) sz = 380; memset((void *)(uintptr_t)q, 0, sz); wr32(q, sz); }
            RET(0);
        }
        if (IS("GetVerticalBlankStatus")) { wr32(arg(c, 1), 1); RET(0); }
        if (IS("GetAvailableVidMem")) { if (arg(c, 2)) wr32(arg(c, 2), 0x400000); if (arg(c, 3)) wr32(arg(c, 3), 0x3f0000); RET(0); }
        if (IS("GetMonitorFrequency")) { wr32(arg(c, 1), 60); RET(0); }
        if (IS("GetGDISurface")) { if (primary_id) wr32(surfs[primary_id].obj + 4, rd32(surfs[primary_id].obj + 4) + 1); wr32(arg(c, 1), primary_id ? surfs[primary_id].obj : 0); RET(0); }
        if (IS("EnumDisplayModes")) { if (!arg(c, 4)) RET(0); return enum_next(c, 0, 1); }
        RET(0);
    }
    if (kind == K_SURF) {
        if (id <= 0 || id >= 128 || !surfs[id].used) RET(0);   /* released / garbage surface object: do nothing instead of touching a recycled slot */
        surf_t *s = &surfs[id];
        if (IS("Lock")) {
            mxt_st_lock++;
            int32_t x0, y0, x1, y1; rect_get(arg(c, 1), s, &x0, &y0, &x1, &y1);
            fill_desc(arg(c, 2), s);
            wr32(arg(c, 2) + 36, s->buf + y0 * s->pitch + x0 * (s->bpp / 8)); RET(0);
        }
        if (IS("Unlock")) { if (s->primary) mxt_frames++; c->yield = 1; RET(0); }
        if (IS("GetSurfaceDesc")) { fill_desc(arg(c, 1), s); RET(0); }
        if (IS("GetPixelFormat")) { fill_pixfmt(arg(c, 1), s->bpp); RET(0); }
        if (IS("GetCaps")) { wr32(arg(c, 1), s->caps); RET(0); }
        if (IS("GetAttachedSurface")) { if (s->back && surfs[s->back].used) { uint32_t bo = surfs[s->back].obj; wr32(bo + 4, rd32(bo + 4) + 1); wr32(arg(c, 2), bo); RET(0); } RET(0x8876021Au); }
        if (IS("Flip")) {
            mxt_st_flip++;
            if (mxt_fps_cap > 0) {                      /* optional frame limiter (UI: FPS LIMIT) - saves battery and heat; the game clock is real time */
                static uint64_t next_ns; struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
                uint64_t now = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec, iv = 1000000000ull / (uint64_t)mxt_fps_cap;
                if (next_ns == 0 || now > next_ns + 4 * iv) next_ns = now;
                if (now < next_ns) { struct timespec sl = { 0, (long)(next_ns - now) }; nanosleep(&sl, 0); }
                next_ns += iv;
            }
            if (s->back) { surf_t *b = &surfs[s->back]; memcpy((void *)(uintptr_t)s->buf, (void *)(uintptr_t)b->buf, s->pitch * s->h); }
            mxt_frames++; c->yield = 1; RET(0);
        }
        if (IS("Blt")) {
            mxt_st_blt++;
            surf_t *src = surf_from_obj(arg(c, 2)); uint32_t flags = arg(c, 4), fx = arg(c, 5);
            int32_t dx0, dy0, dx1, dy1, sx0, sy0, sx1, sy1;
            if (!rect_get(arg(c, 1), s, &dx0, &dy0, &dx1, &dy1)) RET(0);
            if ((flags & 0x400) && fx) { uint32_t col = rd32(fx + 80); for (int y = dy0; y < dy1; y++) for (int x = dx0; x < dx1; x++) putpx(s, x, y, col); RET(0); }
            if (!src) RET(0);
            if (!rect_get(arg(c, 3), src, &sx0, &sy0, &sx1, &sy1)) RET(0);
            blit(s, dx0, dy0, dx1, dy1, src, sx0, sy0, sx1, sy1, (flags & (0x8000 | 0x2000)) != 0); RET(0);
        }
        if (IS("BltFast")) {
            surf_t *src = surf_from_obj(arg(c, 3)); int32_t sx0, sy0, sx1, sy1; if (!src) RET(0);
            if (!rect_get(arg(c, 4), src, &sx0, &sy0, &sx1, &sy1)) RET(0);
            int32_t x = (int32_t)arg(c, 1), y = (int32_t)arg(c, 2);
            blit(s, x, y, x + (sx1 - sx0), y + (sy1 - sy0), src, sx0, sy0, sx1, sy1, (arg(c, 5) & 1) != 0); RET(0);
        }
        if (IS("SetColorKey")) { if (arg(c, 2)) s->key = rd32(arg(c, 2)); RET(0); }
        if (IS("SetPalette")) { s->pal = arg(c, 1) ? (int)rd32(arg(c, 1) + 12) : 0; RET(0); }
        if (IS("GetPalette")) { if (s->pal) { wr32(arg(c, 1), mkobj(vt_pal, K_PAL, s->pal)); RET(0); } RET(0x88760B8Au); }
        if (IS("GetDC")) { wr32(arg(c, 1), 0x6002); RET(0); }
        if (IS("GetDDInterface")) { wr32(arg(c, 1), mxt_com_new_dd()); RET(0); }
        RET(0);   /* IsLost, Restore, ReleaseDC, ...: all fine */
    }
    if (kind == K_PAL) {
        pal_t *p = &pals[id];
        if (IS("SetEntries")) { uint32_t st = arg(c, 2), cnt = arg(c, 3); if (st + cnt <= 256) memcpy(&p->e[st], (void *)(uintptr_t)arg(c, 4), cnt * 4); RET(0); }
        if (IS("GetEntries")) { uint32_t st = arg(c, 2), cnt = arg(c, 3); if (st + cnt <= 256) memcpy((void *)(uintptr_t)arg(c, 4), &p->e[st], cnt * 4); RET(0); }
        if (IS("GetCaps")) { wr32(arg(c, 1), 0x4); RET(0); }
        RET(0);
    }
    if (kind == K_DI) {
        if (IS("CreateDevice")) {
            uint32_t g = rd32(arg(c, 1)); int type = g == 0x6F1D2B61u ? 1 : g == 0x6F1D2B60u ? 2 : 0;   /* keyboard / mouse / other */
            fprintf(stderr, "[com] DirectInput CreateDevice guid=%08x (%s)\n", g, type == 1 ? "keyboard" : type == 2 ? "mouse" : "other");
            wr32(arg(c, 2), mkobj(vt_didev, K_DIDEV, type)); RET(0); }
        if (IS("EnumDevices")) { fprintf(stderr, "[com] DirectInput EnumDevices: callback not run yet (no devices)\n"); RET(0); }
        RET(0);
    }
    if (kind == K_DIDEV) {
        if (IS("GetDeviceState")) {
            uint32_t n = arg(c, 1); memset((void *)(uintptr_t)arg(c, 2), 0, n);
            if (id == 1 && n == 256) memcpy((void *)(uintptr_t)arg(c, 2), mxt_keys, 256);
            if (id == 2 && n >= 12) { uint32_t p = arg(c, 2); int dx = 0, dy = 0; mouse_pop(&dx, &dy); wr32(p, (uint32_t)dx); wr32(p + 4, (uint32_t)dy);
                for (uint32_t i = 0; i < 4 && 12 + i < n; i++) ((uint8_t *)(uintptr_t)p)[12 + i] = mxt_mouse_btn[i] ? 0x80 : 0; }
            RET(0); }
        if (IS("GetDeviceData")) { if (arg(c, 2)) wr32(arg(c, 2), 0); RET(0); }
        if (IS("GetCapabilities")) { uint32_t p = arg(c, 1); uint32_t sz = rd32(p); if (sz && sz <= 128) { memset((void *)(uintptr_t)p, 0, sz); wr32(p, sz); wr32(p + 4, 1); } RET(0); }
        RET(0);
    }
    if (kind == K_DS) {
        if (IS("CreateSoundBuffer")) {
            uint32_t d = arg(c, 1), bytes = rd32(d + 8), dflags = rd32(d + 4), wfx = rd32(d + 16);
            int nb = dsb_new(bytes, 0, 0); if (!nb) RET(0x8878000Au);
            pthread_mutex_lock(&au_mu);
            dsbs[nb].primary = (dflags & 1) != 0;
            if (wfx && !dsbs[nb].primary) {                       /* WAVEFORMATEX: tag, channels, samples/s, bytes/s, block align, bits */
                uint32_t sr = rd32(wfx + 4), w0 = rd32(wfx), w3 = rd32(wfx + 12);
                uint16_t chn = (uint16_t)(w0 >> 16), bits = (uint16_t)(w3 >> 16);
                if (chn >= 1 && chn <= 2 && (bits == 8 || bits == 16) && sr >= 1000 && sr <= 192000) {
                    dsbs[nb].ch = chn; dsbs[nb].bits = bits; dsbs[nb].freq = dsbs[nb].orig_freq = sr; dsbs[nb].blk = chn * bits / 8;
                } else dsbs[nb].blk = 0;                            /* unsupported format: stays silent */
            }
            pthread_mutex_unlock(&au_mu);
            { static int logged; if (logged++ < 12) fprintf(stderr, "[audio] CreateSoundBuffer #%d: %u bytes, %s, %u Hz %u ch %u bit, flags %08x\n", nb, bytes, dsbs[nb].primary ? "primary" : "secondary", dsbs[nb].freq, dsbs[nb].ch, dsbs[nb].bits, dflags); }
            wr32(arg(c, 2), dsbs[nb].obj); RET(0);
        }
        if (IS("DuplicateSoundBuffer")) { uint32_t oid = rd32(arg(c, 1) + 12); if (oid == 0 || oid >= 64) RET(0x80070057u);
            dsb_t o = dsbs[oid]; int nb = dsb_new(o.bytes, o.buf, 1); if (!nb) RET(0x8878000Au);
            pthread_mutex_lock(&au_mu);
            dsbs[nb].freq = o.freq; dsbs[nb].orig_freq = o.orig_freq; dsbs[nb].ch = o.ch; dsbs[nb].bits = o.bits; dsbs[nb].blk = o.blk; dsbs[nb].vol = o.vol; dsbs[nb].pan = o.pan;
            pthread_mutex_unlock(&au_mu);
            wr32(arg(c, 2), dsbs[nb].obj); RET(0); }
        if (IS("GetCaps")) { uint32_t p = arg(c, 1); uint32_t sz = rd32(p); if (sz && sz <= 128) { memset((void *)(uintptr_t)p, 0, sz); wr32(p, sz); } RET(0); }
        RET(0);
    }
    if (kind == K_DSBUF) {
        if (id <= 0 || id >= 64) RET(0);
        dsb_t *b = &dsbs[id];
        if (IS("Lock")) {
            uint32_t off = arg(c, 1), n = arg(c, 2), p1 = arg(c, 3), l1 = arg(c, 4), p2 = arg(c, 5), l2 = arg(c, 6);
            if (b->bytes == 0) RET(0x88780032u);
            if (off + n <= b->bytes) { wr32(p1, b->buf + off); wr32(l1, n); if (p2) wr32(p2, 0); if (l2) wr32(l2, 0); }
            else { uint32_t first = b->bytes - off; wr32(p1, b->buf + off); wr32(l1, first); if (p2) wr32(p2, b->buf); if (l2) wr32(l2, n - first); }
            RET(0);
        }
        if (IS("GetCurrentPosition")) {
            pthread_mutex_lock(&au_mu);
            uint32_t pc = 0, wc = 0;
            if (b->blk && b->bytes) { pc = (uint32_t)b->pos * b->blk; if (pc >= b->bytes) pc = 0; wc = (pc + b->freq / 20 * b->blk) % b->bytes; }
            pthread_mutex_unlock(&au_mu);
            if (arg(c, 1)) wr32(arg(c, 1), pc); if (arg(c, 2)) wr32(arg(c, 2), wc); RET(0); }
        if (IS("GetStatus")) { pthread_mutex_lock(&au_mu); uint32_t st = b->playing ? (1u | (b->looping ? 4u : 0u)) : 0u; pthread_mutex_unlock(&au_mu); wr32(arg(c, 1), st); RET(0); }
        if (IS("GetVolume")) { wr32(arg(c, 1), (uint32_t)b->vol); RET(0); }
        if (IS("GetPan")) { wr32(arg(c, 1), (uint32_t)b->pan); RET(0); }
        if (IS("GetFrequency")) { wr32(arg(c, 1), b->freq); RET(0); }
        if (IS("GetFormat")) {
            uint32_t p = arg(c, 1), sz = arg(c, 2);
            if (p && sz >= 16) { wr32(p, 1u | ((uint32_t)b->ch << 16)); wr32(p + 4, b->orig_freq); wr32(p + 8, b->orig_freq * b->blk); wr32(p + 12, b->blk | ((uint32_t)b->bits << 16)); if (sz >= 18) { uint32_t q = rd32(p + 16); wr32(p + 16, q & 0xffff0000u); } if (arg(c, 3)) wr32(arg(c, 3), sz >= 18 ? 18 : 16); }
            RET(0); }
        if (IS("Play")) {
            uint32_t fl = arg(c, 3);
            pthread_mutex_lock(&au_mu);
            if (b->blk && b->bytes >= b->blk) { b->playing = 1; b->looping = (fl & 1) != 0; au_plays++; }
            pthread_mutex_unlock(&au_mu);
            RET(0); }
        if (IS("Stop")) { pthread_mutex_lock(&au_mu); b->playing = 0; pthread_mutex_unlock(&au_mu); RET(0); }
        if (IS("SetCurrentPosition")) { pthread_mutex_lock(&au_mu); b->pos = b->blk ? (double)(arg(c, 1) / b->blk) : 0; pthread_mutex_unlock(&au_mu); RET(0); }
        if (IS("SetVolume")) { int32_t v = (int32_t)arg(c, 1); if (v > 0) v = 0; if (v < -10000) v = -10000; pthread_mutex_lock(&au_mu); b->vol = v; pthread_mutex_unlock(&au_mu); RET(0); }
        if (IS("SetPan")) { int32_t v = (int32_t)arg(c, 1); if (v > 10000) v = 10000; if (v < -10000) v = -10000; pthread_mutex_lock(&au_mu); b->pan = v; pthread_mutex_unlock(&au_mu); RET(0); }
        if (IS("SetFrequency")) { uint32_t f = arg(c, 1); pthread_mutex_lock(&au_mu); b->freq = (f == 0) ? b->orig_freq : (f < 100 ? 100 : f > 200000 ? 200000 : f); pthread_mutex_unlock(&au_mu); RET(0); }
        RET(0);
    }
    RET(0);
}


/* ---- software mixer: called by the platform audio callback (AAudio on Android) for `frames` stereo S16 frames at 44100 Hz ---- */
static inline int dsb_sample(const dsb_t *d, uint32_t frame, int chan) {
    const uint8_t *p = (const uint8_t *)(uintptr_t)d->buf + (size_t)frame * d->blk + (size_t)(d->ch == 2 ? chan : 0) * (d->bits / 8);
    return d->bits == 8 ? ((int)p[0] - 128) * 256 : (int)(int16_t)(p[0] | (p[1] << 8));
}
uint32_t mxt_audio_plays(void) { return au_plays; }
int mxt_audio_active(void) { int n = 0; pthread_mutex_lock(&au_mu); for (int i = 1; i < ndsb; i++) if (dsbs[i].used && dsbs[i].playing) n++; pthread_mutex_unlock(&au_mu); return n; }
void mxt_audio_mix(int16_t *out, uint32_t frames) {
    static int32_t acc[2 * 4096];
    while (frames) {
        uint32_t n = frames > 4096 ? 4096 : frames;
        memset(acc, 0, sizeof(int32_t) * 2 * n);
        if (!mxt_audio_off) {
            pthread_mutex_lock(&au_mu);
            for (int i = 1; i < ndsb; i++) {
                dsb_t *d = &dsbs[i];
                if (!d->used || !d->playing || !d->blk || d->primary) continue;
                uint32_t nf = d->bytes / d->blk; if (nf < 1) { d->playing = 0; continue; }
                double step = (double)d->freq / 44100.0, pos = d->pos;
                float gl = powf(10.0f, (float)d->vol / 2000.0f), gr = gl;
                if (d->pan > 0) gl *= powf(10.0f, -(float)d->pan / 2000.0f); else if (d->pan < 0) gr *= powf(10.0f, (float)d->pan / 2000.0f);
                for (uint32_t k = 0; k < n; k++) {
                    uint32_t i0 = (uint32_t)pos; if (i0 >= nf) { if (d->looping) { pos -= nf; i0 = (uint32_t)pos; } else { d->playing = 0; pos = 0; break; } }
                    uint32_t i1 = i0 + 1; if (i1 >= nf) i1 = d->looping ? 0 : i0;
                    float fr = (float)(pos - (double)i0);
                    float l = dsb_sample(d, i0, 0) * (1.0f - fr) + dsb_sample(d, i1, 0) * fr;
                    float r = d->ch == 2 ? dsb_sample(d, i0, 1) * (1.0f - fr) + dsb_sample(d, i1, 1) * fr : l;
                    acc[2 * k] += (int32_t)(l * gl); acc[2 * k + 1] += (int32_t)(r * gr);
                    pos += step;
                }
                d->pos = pos;
            }
            pthread_mutex_unlock(&au_mu);
        }
        for (uint32_t k = 0; k < 2 * n; k++) { int32_t v = acc[k]; out[k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
        out += 2 * n; frames -= n;
    }
}

/* ---- save the primary surface as a 24-bit BMP so we can look at what the game drew ---- */
int mxt_dump_primary(const char *path) {
    if (!primary_id) return -1;
    surf_t *s = &surfs[primary_id];
    uint32_t w = s->w, h = s->h, rowb = (w * 3 + 3) & ~3u, size = rowb * h;
    FILE *f = fopen(path, "wb"); if (!f) return -2;
    uint8_t hd[54] = {'B', 'M'}; uint32_t v;
    v = 54 + size; memcpy(hd + 2, &v, 4); v = 54; memcpy(hd + 10, &v, 4); v = 40; memcpy(hd + 14, &v, 4);
    memcpy(hd + 18, &w, 4); memcpy(hd + 22, &h, 4); hd[26] = 1; hd[28] = 24; memcpy(hd + 34, &size, 4);
    fwrite(hd, 1, 54, f);
    uint8_t *row = malloc(rowb); pal_t *p = &pals[s->pal];
    for (int y = (int)h - 1; y >= 0; y--) {
        memset(row, 0, rowb);
        for (uint32_t x = 0; x < w; x++) {
            uint32_t px = getpx(s, (int)x, y), r, g, b;
            if (s->bpp == 8) { if (s->pal) { r = p->e[px][0]; g = p->e[px][1]; b = p->e[px][2]; } else { r = g = b = px; } }
            else if (s->bpp == 16) { r = ((px >> 11) & 31) * 255 / 31; g = ((px >> 5) & 63) * 255 / 63; b = (px & 31) * 255 / 31; }
            else { r = (px >> 16) & 255; g = (px >> 8) & 255; b = px & 255; }
            row[x * 3] = (uint8_t)b; row[x * 3 + 1] = (uint8_t)g; row[x * 3 + 2] = (uint8_t)r;
        }
        fwrite(row, 1, rowb, f);
    }
    free(row); fclose(f);
    return 0;
}

uint32_t mxt_primary_hash(void) {
    if (!primary_id) return 0;
    surf_t *s = &surfs[primary_id]; uint32_t h = 2166136261u;
    for (uint32_t y = 0; y < s->h; y++) {
        const uint8_t *row = (const uint8_t *)(uintptr_t)(s->buf + y * s->pitch);
        for (uint32_t x = 0; x < s->w * (s->bpp / 8); x++) { h ^= row[x]; h *= 16777619u; }
    }
    if (s->bpp == 8 && s->pal) for (int i = 0; i < 256; i++) for (int k = 0; k < 3; k++) { h ^= pals[s->pal].e[i][k]; h *= 16777619u; }
    return h;
}

/* ---- wide builds: the 640x480 menus never touch the columns right of x0, only the race does.
 * Count (sampled, palette index != 0) pixels there, then optionally clear them so stale race pixels cannot be mistaken for a race. ---- */
int mxt_strip_probe(uint32_t x0, int clear) {
    if (!primary_id) return 0;
    surf_t *s = &surfs[primary_id];
    if (s->bpp != 8 || s->w <= x0) return 0;
    int nb = 0;
    for (uint32_t y = 0; y < s->h; y += 8) {
        const uint8_t *row = (const uint8_t *)(uintptr_t)(s->buf + y * s->pitch);
        for (uint32_t x = x0; x < s->w; x += 8) if (row[x]) nb++;
    }
    if (clear)   /* the primary AND every other screen-sized surface (the back buffer keeps the old race pixels and copies them over again) */
        for (int i = 1; i < nsurf; i++) {
            surf_t *t = &surfs[i];
            if (!t->used || t->bpp != 8 || t->w != s->w || t->h != s->h) continue;
            for (uint32_t y = 0; y < t->h; y++) memset((uint8_t *)(uintptr_t)(t->buf + y * t->pitch) + x0, 0, t->w - x0);
        }
    return nb;
}

/* ---- for a host window: convert the primary surface to 32-bit pixels (0xAARRGGBB, A = 255) ----
 * out must hold w*h uint32_t (the game is 640x480). Returns 0 = ok, -1 = no picture yet. */
uint32_t mxt_disp_bpp_now(void) { return disp_bpp; }
int mxt_get_frame_argb(uint32_t *out, uint32_t *w_out, uint32_t *h_out) {
    if (!primary_id) return -1;
    surf_t *s = &surfs[primary_id]; pal_t *p = &pals[s->pal];
    *w_out = s->w; *h_out = s->h;
    for (uint32_t y = 0; y < s->h; y++) {
        const uint8_t *row = (const uint8_t *)(uintptr_t)(s->buf + y * s->pitch);
        for (uint32_t x = 0; x < s->w; x++) {
            uint32_t r, g, b;
            if (s->bpp == 8) { uint8_t px = row[x]; if (s->pal) { r = p->e[px][0]; g = p->e[px][1]; b = p->e[px][2]; } else r = g = b = px; }
            else if (s->bpp == 16) { uint16_t px; memcpy(&px, row + x * 2, 2); r = ((px >> 11) & 31) * 255 / 31; g = ((px >> 5) & 63) * 255 / 63; b = (px & 31) * 255 / 31; }
            else { uint32_t px; memcpy(&px, row + x * 4, 4); r = (px >> 16) & 255; g = (px >> 8) & 255; b = px & 255; }
            out[y * s->w + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    return 0;
}
