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
static void fill_hook(uint32_t eip, dins *d) {
    if (eip == 0x46b85e && d->fn == h_mov8_mr) d->fn = h_fill8;
    else if (eip == 0x46b847 && d->fn == h_mov_mr) d->fn = h_fill32;
    else if (eip == 0x45ab3c) { orig_zf = d->fn; d->fn = h_zfill; }
    else if (eip == 0x45294d) { orig_bset = d->fn; d->fn = h_bset; }
    else if (eip == 0x452903) { orig_bcpy = d->fn; d->fn = h_bcpy; }
}
