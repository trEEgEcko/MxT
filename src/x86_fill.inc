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
static void fill_hook(uint32_t eip, dins *d) {
    if (eip == 0x46b85e && d->fn == h_mov8_mr) d->fn = h_fill8;
    else if (eip == 0x46b847 && d->fn == h_mov_mr) d->fn = h_fill32;
}
