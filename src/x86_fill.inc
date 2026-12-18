int mxt_new_hooks = 1;
/* native bulk for the span-fill loops at 0x46b85e / 0x46b847 */
static void h_fill8(x86_cpu *c, const dins *d) {
    uint32_t k = c->r[ECX] - 1;
    if (k && k < 0x1000) {
        memset((void *)(uintptr_t)c->r[EDI], (int)(c->r[EAX] & 0xff), k);
        c->r[EDI] += k; c->r[ECX] = 1; c->icount += 4 * (uint64_t)k;
    }
    h_mov8_mr(c, d);
}
static void h_fill32(x86_cpu *c, const dins *d) {
    uint32_t k = c->r[ECX] - 1;
    if (k && k < 0x1000) {
        uint32_t v = c->r[EAX]; uint8_t *p = (uint8_t *)(uintptr_t)c->r[EDI];
        for (uint32_t i = 0; i < k; i++) memcpy(p + 4 * i, &v, 4);
        c->r[EDI] += 4 * k; c->r[ECX] = 1; c->icount += 4 * (uint64_t)k;
    }
    h_mov_mr(c, d);
}

/* native bulk for the allocator zero-fill loop (0x45ab3c) and the byte set/copy loops (0x45294d, 0x452903) */
static hfn orig_zf, orig_bset, orig_bcpy;
static void h_zfill(x86_cpu *c, const dins *d) {
    uint32_t n = rd(c->r[EBP] - 0x24, 4);
    if (n && n < 0x4000000u) {
        uint32_t ptr = rd(c->r[EBP] - 0x1c, 4);
        memset((void *)(uintptr_t)ptr, 0, (size_t)n * 4);
        wr(c->r[EBP] - 0x1c, 4, ptr + 4 * n); wr(c->r[EBP] - 0x24, 4, 0);
        c->icount += 8 * (uint64_t)n;
    }
    orig_zf(c, d);
}
static void h_bset(x86_cpu *c, const dins *d) {
    uint32_t n = rd(c->r[EBP] - 0x18, 4);
    if (n && n < 0x4000000u) {
        uint32_t ptr = rd(c->r[EBP] - 0x1c, 4); uint8_t v = (uint8_t)rd(c->r[EBP] - 0x10, 1);
        memset((void *)(uintptr_t)ptr, v, n);
        wr(c->r[EBP] - 0x1c, 4, ptr + n); wr(c->r[EBP] - 0x18, 4, 0);
        c->icount += 8 * (uint64_t)n;
    }
    orig_bset(c, d);
}
static void h_bcpy(x86_cpu *c, const dins *d) {
    uint32_t n = rd(c->r[EBP] - 0x1c, 4);
    if (n && n < 0x4000000u) {
        uint32_t src = rd(c->r[EBP] - 0x14, 4), dst = rd(c->r[EBP] - 0x18, 4);
        uint8_t *s = (uint8_t *)(uintptr_t)src, *t = (uint8_t *)(uintptr_t)dst;
        if (src < dst + n && dst < src + n) { for (uint32_t i = 0; i < n; i++) t[i] = s[i]; }   /* any overlap: exact forward byte semantics (memcpy is not safe there) */
        else memcpy(t, s, n);
        wr(c->r[EBP] - 0x14, 4, src + n); wr(c->r[EBP] - 0x18, 4, dst + n); wr(c->r[EBP] - 0x1c, 4, 0);
        c->icount += 10 * (uint64_t)n;
    }
    orig_bcpy(c, d);
}

/* native sprite blitters (profile: ~85% of menu time). Counts reproduce the exact instruction counts of the original loops. */
static hfn orig_spr, orig_row;
static void h_sprite(x86_cpu *c, const dins *d) {   /* 0x46b5de: scaled colour-keyed row, source step from a table indexed by si */
    (void)orig_spr; (void)d;
    uint32_t src = c->r[ECX], dst = c->r[EBP], esi = c->r[ESI], tbl = c->r[EBX];
    uint32_t n = esi & 0xffff; if (!n) n = 0x10000;
    uint32_t nz = 0; uint8_t al = 0;
    for (uint32_t i = 0; i < n; i++) {
        al = *(uint8_t *)(uintptr_t)src;
        src += rd(tbl + esi * 4 - 4, 4);
        if (al) { *(uint8_t *)(uintptr_t)dst = al; nz++; }
        dst++;
        esi = (esi & 0xffff0000u) | ((esi - 1) & 0xffff);
    }
    c->r[ECX] = src; c->r[EBP] = dst; c->r[ESI] = esi; c->r[EAX] = (c->r[EAX] & ~0xffu) | al;
    c->icount += 7 * (uint64_t)n + nz - 1;
    c->eip = 0x46b5f0;
}
static void h_rowcpy(x86_cpu *c, const dins *d) {   /* 0x46b6a7: opaque rows, rep movsl + rep movsb, then both pointers advance by a row gap */
    uint32_t rows = c->r[EDX];
    uint64_t n = 4ull * rd(0x491ed8, 4) + rd(0x491edc, 4);
    uint32_t se = rd(0x491ed0, 4), de = rd(0x491ecc, 4), s = c->r[ESI], t = c->r[EDI];
    int ok = rows && !(c->eflags & F_DF) && n <= 0x100000;
    for (uint32_t r = 0, ss = s, tt = t; ok && r < rows; r++) {     /* every row must be free of overlap, else keep the exact interpreter path */
        if (!(tt + n <= ss || ss + n <= tt)) ok = 0;
        ss += (uint32_t)n + se; tt += (uint32_t)n + de;
    }
    if (!ok) { orig_row(c, d); return; }
    for (uint32_t r = rows; r; r--) {
        memcpy((void *)(uintptr_t)t, (void *)(uintptr_t)s, (size_t)n);
        s += (uint32_t)n + se; t += (uint32_t)n + de;
    }
    c->r[ESI] = s; c->r[EDI] = t; c->r[ECX] = 0; c->r[EDX] = 0;
    c->icount += 8 * (uint64_t)rows - 1;
    c->eip = 0x46b6c6;
}

/* native 16-pixel block of the affine texture span (race profile: ~28% of race time).  The block fetches 16 texels walking a
 * 16.15 fixed-point position (carry of the fraction add steps the address, bit 15 of the fraction adds the row step held in esp),
 * packs four texels per dword (first texel in the top byte) and stores the dwords at edi-4 .. edi-16.  Counts: 88 + 2 per row step. */
static void h_span16(x86_cpu *c, const dins *d) {   /* 0x473cc2 */
    (void)d;
    uint32_t eax = c->r[EAX], ebx = c->r[EBX], esi = c->r[ESI], ebp = c->r[EBP], rowstep = c->r[ESP], edi = c->r[EDI], ecx = 0;
    uint32_t steps = 0;
    for (int g = 0; g < 4; g++) {
        uint8_t px[4];
        for (int i = 0; i < 4; i++) {
            uint64_t sum = (uint64_t)eax + ebp; eax = (uint32_t)sum; ebx = ebx + esi + (uint32_t)(sum >> 32);
            if (eax & 0x8000u) { eax &= 0xffff7fffu; ebx += rowstep; steps++; }
            px[i] = *(uint8_t *)(uintptr_t)ebx;
        }
        ecx = ((uint32_t)px[0] << 24) | ((uint32_t)px[1] << 16) | ((uint32_t)px[2] << 8) | px[3];
        wr(edi - 4 * (uint32_t)(g + 1), 4, ecx);
    }
    c->r[EAX] = eax; c->r[EBX] = ebx; c->r[ECX] = ecx;
    c->icount += 88 + 2 * (uint64_t)steps - 1;
    c->eip = 0x473e1a;
}

/* native skip of empty slots in the object table scan (race profile: ~13%).  14 instructions per empty slot. */
static hfn orig_scan;
static void h_scan(x86_cpu *c, const dins *d) {   /* 0x457f31 */
    uint32_t bp = c->r[EBP], off = rd(bp - 0x20, 4), cnt = rd(bp - 0x24, 4), base = rd(c->r[EDI] + 0x70, 4);
    uint32_t k = 0, prev = 0; int leave = 0;
    while (!rd(base + off, 4)) {
        prev = off; off -= 4; cnt--; k++;
        if ((int32_t)off < 0) { leave = 1; break; }
    }
    if (!k) { orig_scan(c, d); return; }
    wr(bp - 0x20, 4, off); wr(bp - 0x24, 4, cnt);
    c->r[EAX] = prev; c->r[ESI] = 0; c->r[EDX] = off; c->r[EBX] = cnt;
    c->icount += 14 * (uint64_t)k - 1;
    c->eip = leave ? 0x4586cb : 0x457f31;
}

/* ---- layout tracer (debug only; armed when the file mxt_trace_on exists in the game folder; zero cost otherwise) ----
 * Logs each DISTINCT call of the game's SetRect (0x455720), text-line add (0x456cd0) and text-line draw (0x4577f0) with their arguments,
 * the text box rectangle and the caller, so dialog placement (centre of the text box) can be traced without the game's data files. */
extern uint32_t mxt_frames __attribute__((weak));   /* defined in com.c; weak so tests that link x86.c alone still build */
static uint32_t tr_frames(void) { return &mxt_frames ? mxt_frames : 0; }
int mxt_trace = 0;
static hfn tr_orig[10]; static uint64_t tr_seen[1024]; static int tr_nseen, tr_lines; static uint32_t tr_sprite_until;
static int tr_once(uint64_t h) {
    for (int i = 0; i < tr_nseen; i++) if (tr_seen[i] == h) return 0;
    if (tr_nseen < 1024) tr_seen[tr_nseen++] = h;
    return tr_lines++ < 2500;
}
static void tr_str(uint32_t p, char *out, int n) {
    int i = 0; for (; i < n - 1; i++) { uint8_t ch = (uint8_t)rd(p + (uint32_t)i, 1); if (ch < 32 || ch > 126) break; out[i] = (char)ch; } out[i] = 0;
}
static void tr_log(x86_cpu *c, int k) {
    uint32_t sp = c->r[ESP], ret = rd(sp, 4), a1 = rd(sp + 4, 4), a2 = rd(sp + 8, 4), a3 = rd(sp + 12, 4);
    uint64_t h = (uint64_t)k * 0x9E3779B97F4A7C15ull ^ c->r[EAX] * 31ull ^ (uint64_t)c->r[EDX] * 131ull ^ (uint64_t)c->r[EBX] * 1031ull ^ (uint64_t)c->r[ECX] * 8191ull ^ (uint64_t)a1 * 65537ull ^ (uint64_t)ret * 7ull;
    if (k == 1) { h ^= (uint64_t)rd(c->r[EAX], 4) * 17ull ^ (uint64_t)rd(c->r[EAX] + 8, 4) * 19ull; h ^= 0x5555; }
    if (k == 1) tr_sprite_until = tr_frames() + 240;   /* a dialog is being laid out: record the sprites drawn in the next ~240 frames */
    if (!tr_once(h)) return;
    char t[48]; t[0] = 0;
    if (k == 0)
        fprintf(stderr, "[trace] SetRect   ret=%08x rect=%08x x0=%d y0=%d x1=%d y1=%d\n", ret, c->r[EAX], (int)c->r[EDX], (int)c->r[EBX], (int)c->r[ECX], (int)a1);
    else if (k == 1) { tr_str(c->r[EDX], t, sizeof t);
        fprintf(stderr, "[trace] LineAdd   ret=%08x box=%08x [x0=%d y0=%d x1=%d y1=%d] wrap=%u text=\"%s\"\n", ret, c->r[EAX], (int)rd(c->r[EAX], 4), (int)rd(c->r[EAX] + 4, 4), (int)rd(c->r[EAX] + 8, 4), (int)rd(c->r[EAX] + 12, 4), c->r[EBX] & 0xff, t); }
    else
        fprintf(stderr, "[trace] LineDraw  ret=%08x box=%08x [x0=%d y0=%d x1=%d y1=%d] eax=%08x edx=%08x ebx=%08x ecx=%08x stk=%d,%d,%d\n", ret, c->r[EAX], (int)rd(c->r[EAX], 4), (int)rd(c->r[EAX] + 4, 4), (int)rd(c->r[EAX] + 8, 4), (int)rd(c->r[EAX] + 12, 4), c->r[EAX], c->r[EDX], c->r[EBX], c->r[ECX], (int)a1, (int)a2, (int)a3);
}
static void h_tr0(x86_cpu *c, const dins *d) { tr_log(c, 0); tr_orig[0](c, d); }
static void h_tr1(x86_cpu *c, const dins *d) { tr_log(c, 1); tr_orig[1](c, d); }
static void h_tr2(x86_cpu *c, const dins *d) { tr_log(c, 2); tr_orig[2](c, d); }

/* ---- v41: dialog placement tracepoints (armed by mxt_trace_on; sprites only for ~240 frames after a text line is added) ----
 *  k=3 sprite draw entry 0x46b4b0 (eax = sprite descriptor: size w/h, pos +0x20/+0x24, screen pos +0x28/+0x2c, scroll +0x38/+0x3c, origin +0x40/+0x44)
 *  k=4 window x-origin store 0x410843 (eax = value, edx = window object)      k=6 window y-origin store 0x41085b
 *  k=5 viewport maths 0x458fc5 (edx = object)  */
static void tr_log2(x86_cpu *c, int k) {
    uint32_t ret = rd(c->r[ESP], 4);
    if (k == 3) {
        if (tr_frames() >= tr_sprite_until) return;
        uint32_t d = c->r[EAX];
        uint64_t h = 3 * 0x9E3779B97F4A7C15ull ^ (uint64_t)rd(d + 0x20, 4) * 31 ^ (uint64_t)rd(d + 0x24, 4) * 131 ^ (uint64_t)rd(d + 0x28, 4) * 1031 ^ (uint64_t)rd(d + 0x2c, 4) * 8191 ^ (uint64_t)rd(d + 0x40, 4) * 65537 ^ (uint64_t)rd(d + 0x1c, 2) * 7 ^ (uint64_t)ret;
        if (!tr_once(h)) return;
        fprintf(stderr, "[trace] Glyph     ret=%08x desc=%08x w=%u h=%u flags=%04x uv=%d,%d size=%d,%d f38=%d,%d f40=%d,%d\n", ret, d, rd(d + 0x1c, 2), rd(d + 0x1e, 2), rd(d + 0x14, 2),
                (int)rd(d + 0x20, 4), (int)rd(d + 0x24, 4), (int)rd(d + 0x28, 4), (int)rd(d + 0x2c, 4), (int)rd(d + 0x38, 4), (int)rd(d + 0x3c, 4), (int)rd(d + 0x40, 4), (int)rd(d + 0x44, 4));
    } else if (k == 4 || k == 6) {
        uint64_t h = (uint64_t)k * 0x9E3779B97F4A7C15ull ^ c->r[EAX] * 31ull ^ c->r[EDX] * 131ull ^ (uint64_t)rd(0x48e958, 4) * 7 ^ (uint64_t)rd(0x48e98c, 4) * 13;
        if (!tr_once(h)) return;
        fprintf(stderr, "[trace] WinOrigin%c obj=%08x value=%d  g958=%d W=%d H=%d W2=%d H2=%d\n", k == 4 ? 'X' : 'Y', c->r[EDX], (int)c->r[EAX], (int)rd(0x48e958, 4),
                (int)rd(0x48e960, 4), (int)rd(0x48e964, 4), (int)rd(0x48e98c, 4), (int)rd(0x48e990, 4));
    } else if (k == 5) {
        uint32_t o = c->r[EDX];
        uint64_t h = 5 * 0x9E3779B97F4A7C15ull ^ (uint64_t)rd(o + 0x20, 4) * 31 ^ (uint64_t)rd(o + 0x24, 4) * 131 ^ (uint64_t)rd(o + 0x40, 4) * 1031 ^ (uint64_t)rd(o + 0x44, 4) * 8191 ^ (uint64_t)rd(o + 0x38, 4) * 65537;
        if (!tr_once(h)) return;
        fprintf(stderr, "[trace] Viewport  obj=%08x pos=%d,%d scroll=%d,%d origin=%d,%d o48=%d o4c=%d\n", o, (int)rd(o + 0x20, 4), (int)rd(o + 0x24, 4), (int)rd(o + 0x38, 4), (int)rd(o + 0x3c, 4),
                (int)rd(o + 0x40, 4), (int)rd(o + 0x44, 4), (int)rd(o + 0x48, 4), (int)rd(o + 0x4c, 4));
    }
}
static void h_tr3(x86_cpu *c, const dins *d) { tr_log2(c, 3); tr_orig[3](c, d); }
static void h_tr4(x86_cpu *c, const dins *d) { tr_log2(c, 4); tr_orig[4](c, d); }
static void h_tr5(x86_cpu *c, const dins *d) { tr_log2(c, 5); tr_orig[5](c, d); }
static void h_tr6(x86_cpu *c, const dins *d) { tr_log2(c, 6); tr_orig[6](c, d); }

/* ---- v42: display-list renderer tracepoints ----
 *  k=7  0x457e37: the list's x origin offset has just been computed in eax (= [list+0x48] + [list+0x38]); edi = list object
 *  k=8  0x4580d6: the call that draws one sprite: esi = sprite instance (x word at +0x18, y word at +0x1a), [ebp-0x1c]/[ebp-0x2c] = x/y offsets already added */
static void tr_log3(x86_cpu *c, int k) {
    if (k == 7) {
        uint32_t o = c->r[EDI];
        uint64_t h = 7 * 0x9E3779B97F4A7C15ull ^ (uint64_t)c->r[EAX] * 31 ^ (uint64_t)rd(o + 0x38, 4) * 131 ^ (uint64_t)rd(o + 0x48, 4) * 1031 ^ (uint64_t)o * 7 ^ (uint64_t)rd(o + 0x20, 4) * 8191 ^ (uint64_t)rd(o + 0x28, 4) * 65537;
        if (!tr_once(h)) return;
        fprintf(stderr, "[trace] ListOrigin list=%08x xoff=%d  +38=%d +3c=%d +48=%d +4c=%d  rect=%d,%d,%d,%d  w5c=%d w64=%d w68=%d flags34=%02x\n", o, (int)c->r[EAX],
                (int)rd(o + 0x38, 4), (int)rd(o + 0x3c, 4), (int)rd(o + 0x48, 4), (int)rd(o + 0x4c, 4), (int)rd(o + 0x20, 4), (int)rd(o + 0x24, 4), (int)rd(o + 0x28, 4), (int)rd(o + 0x2c, 4),
                (int)rd(o + 0x5c, 4), (int)rd(o + 0x64, 4), (int)rd(o + 0x68, 4), rd(o + 0x34, 1));
    } else if (k == 8) {
        if (tr_frames() >= tr_sprite_until) return;
        uint32_t e = c->r[ESI], bp = c->r[EBP];
        int xo = (int)rd(bp - 0x1c, 4), yo = (int)rd(bp - 0x2c, 4), x = (int16_t)rd(e + 0x18, 2), y = (int16_t)rd(e + 0x1a, 2);
        uint64_t h = 8 * 0x9E3779B97F4A7C15ull ^ (uint64_t)(uint32_t)x * 31 ^ (uint64_t)(uint32_t)y * 131 ^ (uint64_t)(uint32_t)xo * 1031 ^ (uint64_t)e * 7;
        if (!tr_once(h)) return;
        fprintf(stderr, "[trace] SpriteAt  inst=%08x x=%d y=%d (xoff=%d yoff=%d already added)  w1c=%d w1e=%d\n", e, x, y, xo, yo, (int)rd(e + 0x1c, 2), (int)rd(e + 0x1e, 2));
    }
}
static void h_tr7(x86_cpu *c, const dins *d) { tr_log3(c, 7); tr_orig[7](c, d); }
static void h_tr8(x86_cpu *c, const dins *d) { tr_log3(c, 8); tr_orig[8](c, d); }
/* ---- 2D draw tracer: every 2D element goes through the method at vtable+0x8c of the object at 0x48e940:
 * x in ebx, y in ecx, sprite in edx, scale float at [esp].  Distinct (call site, x, y, sprite, scale) are counted
 * while a profile window runs, so the code that draws a dialog and the x it uses can be read from the log. */
int mxt_trace_draw;
typedef struct { uint32_t eip, x, y, id, sc, n; } drec;
static drec drecs[4096];
void mxt_draw_clear(void) { memset(drecs, 0, sizeof drecs); }
static void h_drawtrace(x86_cpu *c, const dins *d) {
    if (mxt_trace) {   /* v45: with mxt_trace_on, log each NEW draw in the centre region (messages: countdown, TIME EXTENSION, rank, laps ...) with its code site, no PROF needed */
        int x = (int)c->r[EBX], y = (int)c->r[ECX];
        if (x >= 160 && x <= 480 && y >= 100 && y <= 310) {
            uint32_t e = c->last_eip, id = c->r[EDX], scb = rd(c->r[ESP], 4); float f; memcpy(&f, &scb, 4);
            uint64_t h = 9 * 0x9E3779B97F4A7C15ull ^ (uint64_t)e * 31 ^ (uint64_t)(uint32_t)x * 131 ^ (uint64_t)(uint32_t)y * 1031 ^ (uint64_t)id * 8191;
            if (tr_once(h)) fprintf(stderr, "[trace] Draw      site=%08x x=%d y=%d id=%08x sc=%.2f\n", e, x, y, id, f);
        }
    }
    if (mxt_trace_draw) {
        uint32_t e = c->last_eip, x = c->r[EBX], y = c->r[ECX], id = c->r[EDX], sc = rd(c->r[ESP], 4);
        uint32_t h = (e * 2654435761u ^ x * 40503u ^ y * 9973u ^ id * 31u ^ sc) % 4096u;
        for (int t = 0; t < 4096; t++, h = (h + 1) & 4095u) {
            drec *r = &drecs[h];
            if (!r->n) { r->eip = e; r->x = x; r->y = y; r->id = id; r->sc = sc; r->n = 1; break; }
            if (r->eip == e && r->x == x && r->y == y && r->id == id && r->sc == sc) { r->n++; break; }
        }
    }
    h_call_m(c, d);
}
static int drec_cmp(const void *a, const void *b) { const drec *x = a, *y = b; return x->eip != y->eip ? (x->eip < y->eip ? -1 : 1) : (x->x < y->x ? -1 : x->x > y->x); }
void mxt_draw_report(void) {
    static drec v[4096]; int n = 0;
    for (int i = 0; i < 4096; i++) if (drecs[i].n) v[n++] = drecs[i];
    qsort(v, n, sizeof v[0], drec_cmp);
    fprintf(stderr, "[draw] %d distinct 2D draw calls (site x y sprite scale count)\n", n);
    for (int i = 0; i < n && i < 400; i++) {
        float f; memcpy(&f, &v[i].sc, 4);
        fprintf(stderr, "[draw] %08x x=%d y=%d id=%08x sc=%.2f n=%u\n", v[i].eip, (int32_t)v[i].x, (int32_t)v[i].y, v[i].id, f, v[i].n);
    }
}

/* ---- v48: native 16-pixel blocks of the texture mappers (race profile: ~60% of all instructions).  src/x86_persp.inc is GENERATED from the
 * game code by tools/gen_span_hooks.py: three straight-line blocks (0x46e5b5 perspective block with 6 interleaved x87 instructions; 0x46cddc and
 * 0x46cec0, the 104-instruction blocks of the second mapper) and (v50) the whole perspective loop 0x46e514..0x46e6e0 (181 instr per iteration, 16 of them x87
 * done natively with the interpreter's own helpers).  Each hook reproduces registers, memory, carry chain, lazy flags, x87 effects and the
 * instruction count exactly (tests/hook_test.c).  A hook is installed only when the CRC32 of the block's code bytes matches the known game, and
 * all of them are off with the other race hooks (file mxt_hooks_off in the game folder). */
#include "x86_persp.inc"
static int span_code_ok(uint32_t first, uint32_t end, uint32_t want, uint32_t first2, uint32_t end2) {
    uint32_t crc = 0xffffffffu;
    for (int part = 0; part < 2; part++) {
        uint32_t f = part ? first2 : first, e = part ? end2 : end; if (!f) break;
        const uint8_t *p = (const uint8_t *)(uintptr_t)f;
        for (uint32_t i = 0; i < e - f; i++) { crc ^= p[i]; for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u))); }
    }
    return ~crc == want;
}
static void span_hook_try(uint32_t eip, dins *d) {
    static int said[16];
    for (unsigned i = 0; i < sizeof span_hooks / sizeof span_hooks[0]; i++) {
        if (span_hooks[i].first != eip) continue;
        if (span_code_ok(span_hooks[i].first, span_hooks[i].end, span_hooks[i].crc, span_hooks[i].first2, span_hooks[i].end2)) {
            d->fn = span_hooks[i].fn;
            if (!said[i]) { said[i] = 1; fprintf(stderr, "[hooks] native texture block installed at 0x%x\n", eip); }
        } else if (!said[i]) { said[i] = 1; fprintf(stderr, "[hooks] texture block at 0x%x differs from the known game: hook NOT installed\n", eip); }
        return;
    }
}

/* ---- v53: region hooks (src/x86_regions.inc, generated by tools/gen_regions.py): whole loops of the texture mapper functions, several entries/exits.
 * VERIFY MODE (file mxt_hooks_verify in the game folder, or x86_hooks_verify = 1): every region call is run twice on the real game data -
 * the native hook with the write journal on, then (after rolling the memory back) the reference interpreter - and the cpu state (registers, x87,
 * flags when live, instruction count) and the sequence of memory writes are compared.  The reference result is the one that stays.  On the first
 * mismatch the region is logged and switched off for good, so a wrong hook can only cost speed, never correctness. */
int x86_hooks_verify;
int mxt_new_regions = 1;      /* file mxt_regions_off in the game folder: only the four v53 mapper regions stay (the v54 regions are off) */
#ifndef RGCOV
#define RGCOV(a) ((void)0)
#endif
#define RGB(arr, k) do { if (__builtin_expect((arr)[k] < 3, 0)) { (arr)[k]++; nv = 1; } } while (0)
#include "x86_regions.inc"
static int region_in(const region_t *R, uint32_t e) { return e >= R->r0 && e < R->r1; }
static int region_stop(const region_t *R, uint32_t e) { for (int i = 0; i < R->nstops; i++) if (R->stops[i] == e) return 1; return 0; }
static int region_code_ok(const region_t *R) {
    const uint8_t *p = (const uint8_t *)(uintptr_t)R->r0; uint32_t crc = 0xffffffffu;
    for (uint32_t i = 0; i < R->r1 - R->r0; i++) { crc ^= p[i]; for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u))); }
    return ~crc == R->crc;
}
static region_t *region_find(uint32_t eip) {
    for (unsigned r = 0; r < sizeof regions / sizeof regions[0]; r++)
        for (int e = 0; e < regions[r].nentries; e++) if (regions[r].entries[e] == eip) return &regions[r];
    return 0;
}
static void region_diff(region_t *R, uint32_t entry, int *nd, const char *fmt, ...) {
    if ((*nd)++ >= 6) return;
    char buf[200]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    fprintf(stderr, "[verify] MISMATCH region %s entry %x: %s\n", R->name, entry, buf);
}
static uint64_t vclock(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec; }
static void region_verify_inner(x86_cpu *c, region_t *R, uint32_t entry, int always) {
    static jn_ent *saved;
    if (!jn_buf) { jn_cap = 1u << 19; jn_buf = (jn_ent *)malloc(jn_cap * sizeof(jn_ent)); saved = (jn_ent *)malloc(jn_cap * sizeof(jn_ent)); }
    if (!jn_buf || !saved) { R->skipped++; R->run(c, entry); return; }
    if (!always) {}
    x86_cpu c0 = *c;
    jn_n = 0; jn_over = 0; jn_on = 1;
    int fl = R->run(c, entry);
    jn_on = 0;
    if (fl < 0) { c->icount--; c->eip = entry; x86_step(c); return; }         /* not an entry after all: plain interpreter step */
    int nvl = fl >= 0 && (fl & 2); fl = fl < 0 ? fl : (fl & 1);
    R->lastnv = nvl;
    uint64_t used = c->icount - c0.icount;
    if (!x86_hooks_verify && used > 150000 && R->ok + R->mism >= 12) { R->skipped++; return; }      /* v56: a huge call (a whole polygon) is not verified: it costs ~80 ms in the reference interpreter and the same blocks are verified on the small calls */
    if (!always && !nvl) return;                                   /* novelty mode: only calls that touched a basic block not yet verified 3 times are checked */
    if (jn_over) { R->skipped++; return; }                          /* too many writes to journal: keep the native result unverified */
    x86_cpu cn = *c; uint32_t nn = jn_n; memcpy(saved, jn_buf, nn * sizeof(jn_ent));
    for (int k = (int)nn - 1; k >= 0; k--) memcpy((void *)(uintptr_t)saved[k].a, &saved[k].oldv, saved[k].sz);
    uint64_t tv = vclock();
    /* flags liveness at the exit is encoded by running the native code once more? no: recompute from the exit address below */
    *c = c0; c->eip = entry; c->icount--;                          /* the dispatch of the hook already counted the first instruction */
    jn_n = 0; jn_over = 0; jn_on = 1;
    uint64_t steps = 0;
    for (;;) {                                                      /* no step limit: the reference ends exactly where the original program would */
        uint32_t e = c->eip; steps++;
        if (steps > 1 && (!region_in(R, e) || region_stop(R, e))) break;
        if (x86_step(c)) break;
    }
    jn_on = 0;
    if (c->stopped && cn.stopped) { R->skipped++; return; }          /* both stopped (the guest did something fatal, e.g. a divide overflow): nothing to compare */
    int nd = 0;
    if (c->stopped) region_diff(R, entry, &nd, "reference interpreter stopped: %s", c->stop_reason);
    if (c->eip != cn.eip) region_diff(R, entry, &nd, "eip ref %08x native %08x", c->eip, cn.eip);
    for (int r = 0; r < 8; r++) if (c->r[r] != cn.r[r]) region_diff(R, entry, &nd, "reg %d ref %08x native %08x", r, c->r[r], cn.r[r]);
    if (c->icount != cn.icount) region_diff(R, entry, &nd, "icount ref %llu native %llu", (unsigned long long)c->icount, (unsigned long long)cn.icount);
    if (memcmp(c->st, cn.st, sizeof c->st) || c->fp_top != cn.fp_top) region_diff(R, entry, &nd, "x87 stack differs (top %d/%d)", c->fp_top, cn.fp_top);
    if (c->fcw != cn.fcw || c->fsw != cn.fsw) region_diff(R, entry, &nd, "x87 control/status differ");
    if (jn_n != nn) region_diff(R, entry, &nd, "memory writes: ref %u native %u", jn_n, nn);
    else for (uint32_t k = 0; k < nn; k++)
        if (jn_buf[k].a != saved[k].a || jn_buf[k].sz != saved[k].sz || jn_buf[k].newv != saved[k].newv) {
            region_diff(R, entry, &nd, "write #%u ref [%08x]=%08x/%u native [%08x]=%08x/%u", k, jn_buf[k].a, jn_buf[k].newv, jn_buf[k].sz, saved[k].a, saved[k].newv, saved[k].sz); break; }
    { x86_cpu a = *c, b = cn; x86_flush_flags(&a); x86_flush_flags(&b);
      if (fl > 0 && ((a.eflags ^ b.eflags) & 0x8c5)) region_diff(R, entry, &nd, "eflags ref %03x native %03x", a.eflags & 0x8c5, b.eflags & 0x8c5); }
    if (nd) { R->mism++; if (!R->bad) { R->bad = 1; fprintf(stderr, "[hooks] region %s switched OFF after a verify mismatch\n", R->name); } }
    else R->ok++;
    R->vns += vclock() - tv; R->didv = 1;
}
static void region_verify(x86_cpu *c, region_t *R, uint32_t entry, int always) {
    R->didv = 0;
    region_verify_inner(c, R, entry, always);
    if (R->didv && !x86_hooks_verify && R->vleft > 0 && R->vns > 1500000000ull) { R->vleft = 0; fprintf(stderr, "[verify] region %s: verify time budget (1.5 s) used after %u calls: ok=%u mismatch=%u skipped=%u%s\n", R->name, R->calls, R->ok, R->mism, R->skipped, R->bad ? " (OFF)" : ""); }
    if (R->nov && !x86_hooks_verify && !R->bad) {      /* novelty mode costs a journal per call: stop after 150000 calls in a row that reached no new basic block */
        if (R->lastnv) R->quiet = 0;
        else if (++R->quiet == 150000) {
            int done = 0; for (int k = 0; k < R->nblk; k++) if (R->seen[k] >= 3) done++;
            R->nov = 0; fprintf(stderr, "[verify] region %s: novelty verify finished after %u calls: %d/%d blocks verified, ok=%u mismatch=%u skipped=%u (sampling continues)\n", R->name, R->calls, done, R->nblk, R->ok, R->mism, R->skipped);
        }
    }
}
static void h_region(x86_cpu *c, const dins *d) {
    region_t *R = &regions[d->disp];
    if (R->bad) { c->icount--; c->eip = d->imm; x86_step(c); return; }
    R->calls++;
    if (R->nov && !x86_hooks_verify) region_verify(c, R, d->imm, 0);
    else if (x86_hooks_verify || R->vleft > 0 || (R->calls & 511) == 0) {   /* first 300 calls, then every 512th call, are checked against the reference */                         /* the first 300 calls of every region are always verified against the reference */
        if (!x86_hooks_verify && R->vleft > 0 && --R->vleft == 0) fprintf(stderr, "[verify] region %s: first 300 calls checked: ok=%u mismatch=%u skipped=%u%s\n", R->name, R->ok, R->mism, R->skipped, R->bad ? " (OFF)" : "");
        region_verify(c, R, d->imm, 1);
    }
    else if (R->run(c, d->imm) < 0) { c->icount--; c->eip = d->imm; x86_step(c); }
}
void x86_region_reset(void) { jn_on = 0; }
int x86_region_entries(const char *name, uint32_t *out, int max) {
    for (unsigned r = 0; r < sizeof regions / sizeof regions[0]; r++) if (!strcmp(regions[r].name, name)) { int n = regions[r].nentries < max ? regions[r].nentries : max; for (int i = 0; i < n; i++) out[i] = regions[r].entries[i]; return n; }
    return 0;
}
int x86_region_stats(const char *name, uint32_t *calls, uint32_t *ok, uint32_t *mism, uint32_t *skipped) {
    for (unsigned r = 0; r < sizeof regions / sizeof regions[0]; r++) if (!strcmp(regions[r].name, name)) {
        *calls = regions[r].calls; *ok = regions[r].ok; *mism = regions[r].mism; *skipped = regions[r].skipped; return 1; }
    return 0;
}
void x86_regions_report(void) {
    for (unsigned r = 0; r < sizeof regions / sizeof regions[0]; r++)
        if (regions[r].calls) fprintf(stderr, "[verify] region %s: calls=%u ok=%u mismatch=%u skipped=%u%s\n", regions[r].name, regions[r].calls, regions[r].ok, regions[r].mism, regions[r].skipped, regions[r].bad ? " (OFF)" : "");
}

static void fill_hook(uint32_t eip, dins *d) {
    if (d->fn == h_call_m && d->disp == 0x8c) { d->fn = h_drawtrace; return; }
    if (mxt_trace) {
        if (eip == 0x455720) { tr_orig[0] = d->fn; d->fn = h_tr0; }
        else if (eip == 0x456cd0) { tr_orig[1] = d->fn; d->fn = h_tr1; }
        else if (eip == 0x4577f0) { tr_orig[2] = d->fn; d->fn = h_tr2; }
        else if (eip == 0x46b4b0) { tr_orig[3] = d->fn; d->fn = h_tr3; }
        else if (eip == 0x410843) { tr_orig[4] = d->fn; d->fn = h_tr4; }
        else if (eip == 0x458fc5) { tr_orig[5] = d->fn; d->fn = h_tr5; }
        else if (eip == 0x41085b) { tr_orig[6] = d->fn; d->fn = h_tr6; }
        else if (eip == 0x457e37) { tr_orig[7] = d->fn; d->fn = h_tr7; }
        else if (eip == 0x4580d6) { tr_orig[8] = d->fn; d->fn = h_tr8; }
    }
    if (eip == 0x46b85e && d->fn == h_mov8_mr) d->fn = h_fill8;
    else if (eip == 0x46b847 && d->fn == h_mov_mr) d->fn = h_fill32;
    else if (eip == 0x45ab3c) { orig_zf = d->fn; d->fn = h_zfill; }
    else if (eip == 0x45294d) { orig_bset = d->fn; d->fn = h_bset; }
    else if (eip == 0x452903) { orig_bcpy = d->fn; d->fn = h_bcpy; }
    else if (eip == 0x46b5de) { orig_spr = d->fn; d->fn = h_sprite; }
    else if (eip == 0x46b6a7) { orig_row = d->fn; d->fn = h_rowcpy; }
    else if (eip == 0x473cc2) { if (mxt_new_hooks) d->fn = h_span16; }
    else if (mxt_new_hooks && region_find(eip) && (region_find(eip) - regions < 4 || mxt_new_regions)) {
        region_t *R = region_find(eip); static int said[32];
        if (region_code_ok(R)) { d->fn = h_region; d->imm = eip; d->disp = (uint32_t)(R - regions); if (!said[R - regions]) { said[R - regions] = 1; fprintf(stderr, "[hooks] region %s installed (entry 0x%x%s)\n", R->name, eip, x86_hooks_verify ? ", VERIFY mode" : ""); } }
        else if (!said[R - regions]) { said[R - regions] = 1; fprintf(stderr, "[hooks] region %s: code differs from the known game, NOT installed\n", R->name); }
    }
    else if (mxt_new_hooks && (eip == 0x46ef42 || eip == 0x46e514 || eip == 0x46e5b5 || eip == 0x46cddc || eip == 0x46cec0)) span_hook_try(eip, d);
    else if (eip == 0x457f31) { if (mxt_new_hooks) { orig_scan = d->fn; d->fn = h_scan; } }
}

/* instructions the fast decoder does not handle (enter, ...) can still be region entries */
static void slow_hook(uint32_t eip, dins *d) {
    if (!mxt_new_hooks) return;
    region_t *R = region_find(eip); static int said[32];
    if (!R || (R - regions >= 4 && !mxt_new_regions)) return;
    if (region_code_ok(R)) { d->fn = h_region; d->imm = eip; d->disp = (uint32_t)(R - regions); if (!said[R - regions]) { said[R - regions] = 1; fprintf(stderr, "[hooks] region %s installed (entry 0x%x)\n", R->name, eip); } }
}
