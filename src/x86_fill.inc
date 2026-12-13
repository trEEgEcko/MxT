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
static void fill_hook(uint32_t eip, dins *d) {
    if (eip == 0x46b85e && d->fn == h_mov8_mr) d->fn = h_fill8;
    else if (eip == 0x46b847 && d->fn == h_mov_mr) d->fn = h_fill32;
    else if (eip == 0x45ab3c) { orig_zf = d->fn; d->fn = h_zfill; }
    else if (eip == 0x45294d) { orig_bset = d->fn; d->fn = h_bset; }
    else if (eip == 0x452903) { orig_bcpy = d->fn; d->fn = h_bcpy; }
    else if (eip == 0x46b5de) { orig_spr = d->fn; d->fn = h_sprite; }
    else if (eip == 0x46b6a7) { orig_row = d->fn; d->fn = h_rowcpy; }
    else if (eip == 0x473cc2) { if (mxt_new_hooks) d->fn = h_span16; }
    else if (eip == 0x457f31) { if (mxt_new_hooks) { orig_scan = d->fn; d->fn = h_scan; } }
}
