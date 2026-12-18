/* x86_fast.inc - predecoded fast path, included at the end of x86.c.
 * Each instruction in the game's code section is decoded once into a small record
 * (handler + operands). Anything not handled here falls back to x86_step(), which
 * stays the reference implementation. */

#define CODE_BASE 0x410000u
#define CODE_SIZE 0x70000u

typedef struct dins dins;
typedef void (*hfn)(x86_cpu *, const dins *);
struct dins { hfn fn; uint32_t next, imm, disp; uint8_t a, b, base, idx, sc, cc; };

uint64_t x86_slow_hist[768];
static dins *icache[CODE_SIZE];
static dins *pool; static int pool_left;
static dins *newd(void) {
    if (!pool_left) { pool = calloc(4096, sizeof(dins)); pool_left = 4096; }
    pool_left--; return pool++;
}

#define EA(d) ((d)->disp + c->r[(d)->base] + (c->r[(d)->idx] << (d)->sc))

/* ---- 32-bit ALU with lazy flags (op is a compile-time constant in every handler) ---- */
static inline __attribute__((always_inline)) uint32_t alu32(x86_cpu *c, int op, uint32_t a, uint32_t b) {
    uint32_t r, cf;
    switch (op) {
    case 0: r = a + b; c->lop = L_ADD; break;
    case 1: r = a | b; c->lop = L_LOGIC; break;
    case 2: cf = f_cf(c); r = a + b + cf; c->lcf = cf; c->lop = L_ADC; break;
    case 3: cf = f_cf(c); r = a - b - cf; c->lcf = cf; c->lop = L_SBB; break;
    case 4: r = a & b; c->lop = L_LOGIC; break;
    case 5: case 7: r = a - b; c->lop = L_SUB; break;
    default: r = a ^ b; c->lop = L_LOGIC; break;
    }
    c->la = a; c->lb = b; c->lres = r;
    return r;
}
static inline int cond_l(x86_cpu *c, int cc) {
    uint32_t r = c->lres;
    if (c->lop == L_SUB) {
        uint32_t a = c->la, b = c->lb;
        switch (cc) {
        case 2: return a < b;   case 3: return a >= b;
        case 4: return r == 0;  case 5: return r != 0;
        case 6: return a <= b;  case 7: return a > b;
        case 12: return (int32_t)a < (int32_t)b;  case 13: return (int32_t)a >= (int32_t)b;
        case 14: return (int32_t)a <= (int32_t)b; case 15: return (int32_t)a > (int32_t)b;
        default: break;
        }
    } else if (c->lop == L_LOGIC) {
        switch (cc) {
        case 2: return 0;  case 3: return 1;
        case 4: return r == 0;  case 5: return r != 0;
        case 6: return r == 0;  case 7: return r != 0;
        case 8: return r >> 31; case 9: return !(r >> 31);
        case 12: return r >> 31; case 13: return !(r >> 31);
        case 14: return r == 0 || (r >> 31); case 15: return r != 0 && !(r >> 31);
        default: break;
        }
    }
    fl_flush(c);
    return cond(c, cc);
}

static void h_slow(x86_cpu *c, const dins *d) { c->eip = d->imm; c->icount--; x86_step(c); }
static void h_fpu(x86_cpu *c, const dins *d) { if (c->lop) fl_flush(c); c->eip = d->imm; fpu(c, d->cc, d->imm - 1); c->eip = d->next; }
static void h_fwait(x86_cpu *c, const dins *d) { (void)c; (void)d; }
static void h_sahf(x86_cpu *c, const dins *d) { (void)d; if (c->lop) fl_flush(c); uint32_t ah = (c->r[EAX] >> 8) & 0xd5; c->eflags = (c->eflags & ~0xd5u) | ah | 2; }
static void h_incdec16(x86_cpu *c, const dins *d) { if (c->lop) fl_flush(c); uint32_t cf = c->eflags & F_CF; sg(c, d->a, 2, alu(c, d->cc ? 5 : 0, rg(c, d->a, 2), 1, 2)); setf(c, F_CF, cf); }
static void h_movs(x86_cpu *c, const dins *d) { __typeof__(c->rep) r = c->rep; __typeof__(c->osz) o = c->osz; c->rep = d->a; c->osz = d->b; strop(c, d->cc); c->rep = r; c->osz = o; }

/* ---- ALU handlers: rr (reg,reg) rm (reg,mem) mr (mem,reg) ri (reg,imm) mi (mem,imm) ---- */
#define DEF_ALU(NAME, OP, STORE) \
static void h_##NAME##_rr(x86_cpu *c, const dins *d) { uint32_t r = alu32(c, OP, c->r[d->a], c->r[d->b]); if (STORE) c->r[d->a] = r; } \
static void h_##NAME##_rm(x86_cpu *c, const dins *d) { uint32_t r = alu32(c, OP, c->r[d->a], rd(EA(d), 4)); if (STORE) c->r[d->a] = r; } \
static void h_##NAME##_mr(x86_cpu *c, const dins *d) { uint32_t ad = EA(d); uint32_t r = alu32(c, OP, rd(ad, 4), c->r[d->b]); if (STORE) wr(ad, 4, r); } \
static void h_##NAME##_ri(x86_cpu *c, const dins *d) { uint32_t r = alu32(c, OP, c->r[d->a], d->imm); if (STORE) c->r[d->a] = r; } \
static void h_##NAME##_mi(x86_cpu *c, const dins *d) { uint32_t ad = EA(d); uint32_t r = alu32(c, OP, rd(ad, 4), d->imm); if (STORE) wr(ad, 4, r); }
DEF_ALU(add, 0, 1) DEF_ALU(or, 1, 1) DEF_ALU(adc, 2, 1) DEF_ALU(sbb, 3, 1) DEF_ALU(and, 4, 1)
DEF_ALU(sub, 5, 1) DEF_ALU(xor, 6, 1) DEF_ALU(cmp, 7, 0) DEF_ALU(test, 4, 0)
static const hfn T_rr[9] = {h_add_rr, h_or_rr, h_adc_rr, h_sbb_rr, h_and_rr, h_sub_rr, h_xor_rr, h_cmp_rr, h_test_rr};
static const hfn T_rm[9] = {h_add_rm, h_or_rm, h_adc_rm, h_sbb_rm, h_and_rm, h_sub_rm, h_xor_rm, h_cmp_rm, h_test_rm};
static const hfn T_mr[9] = {h_add_mr, h_or_mr, h_adc_mr, h_sbb_mr, h_and_mr, h_sub_mr, h_xor_mr, h_cmp_mr, h_test_mr};
static const hfn T_ri[9] = {h_add_ri, h_or_ri, h_adc_ri, h_sbb_ri, h_and_ri, h_sub_ri, h_xor_ri, h_cmp_ri, h_test_ri};
static const hfn T_mi[9] = {h_add_mi, h_or_mi, h_adc_mi, h_sbb_mi, h_and_mi, h_sub_mi, h_xor_mi, h_cmp_mi, h_test_mi};

/* ---- moves ---- */
static void h_mov_rr(x86_cpu *c, const dins *d) { c->r[d->a] = c->r[d->b]; }
static void h_mov_rm(x86_cpu *c, const dins *d) { c->r[d->a] = rd(EA(d), 4); }
static void h_mov_mr(x86_cpu *c, const dins *d) { wr(EA(d), 4, c->r[d->b]); }
static void h_mov_ri(x86_cpu *c, const dins *d) { c->r[d->a] = d->imm; }
static void h_mov_mi(x86_cpu *c, const dins *d) { wr(EA(d), 4, d->imm); }
static void h_mov8_rr(x86_cpu *c, const dins *d) { sg(c, d->a, 1, rg(c, d->b, 1)); }
static void h_mov8_rm(x86_cpu *c, const dins *d) { sg(c, d->a, 1, rd(EA(d), 1)); }
static void h_mov8_mr(x86_cpu *c, const dins *d) { wr(EA(d), 1, rg(c, d->b, 1)); }
static void h_mov8_ri(x86_cpu *c, const dins *d) { sg(c, d->a, 1, d->imm); }
static void h_mov8_mi(x86_cpu *c, const dins *d) { wr(EA(d), 1, d->imm); }
static void h_lea(x86_cpu *c, const dins *d) { c->r[d->a] = EA(d); }
static void h_mov_eax_m(x86_cpu *c, const dins *d) { c->r[EAX] = rd(d->imm, 4); }
static void h_mov_m_eax(x86_cpu *c, const dins *d) { wr(d->imm, 4, c->r[EAX]); }
static void h_movzx8_r(x86_cpu *c, const dins *d) { c->r[d->a] = rg(c, d->b, 1); }
static void h_movzx8_m(x86_cpu *c, const dins *d) { c->r[d->a] = rd(EA(d), 1); }
static void h_movzx16_r(x86_cpu *c, const dins *d) { c->r[d->a] = c->r[d->b] & 0xffff; }
static void h_movzx16_m(x86_cpu *c, const dins *d) { c->r[d->a] = rd(EA(d), 2); }
static void h_movsx8_r(x86_cpu *c, const dins *d) { c->r[d->a] = (uint32_t)(int32_t)(int8_t)rg(c, d->b, 1); }
static void h_movsx8_m(x86_cpu *c, const dins *d) { c->r[d->a] = (uint32_t)(int32_t)(int8_t)rd(EA(d), 1); }
static void h_movsx16_r(x86_cpu *c, const dins *d) { c->r[d->a] = (uint32_t)(int32_t)(int16_t)c->r[d->b]; }
static void h_movsx16_m(x86_cpu *c, const dins *d) { c->r[d->a] = (uint32_t)(int32_t)(int16_t)rd(EA(d), 2); }
static void h_cdq(x86_cpu *c, const dins *d) { (void)d; c->r[EDX] = (int32_t)c->r[EAX] < 0 ? 0xffffffffu : 0; }
static void h_nop(x86_cpu *c, const dins *d) { (void)c; (void)d; }

/* ---- stack and control flow ---- */
static void h_push_r(x86_cpu *c, const dins *d) { uint32_t v = c->r[d->a]; c->r[ESP] -= 4; wr(c->r[ESP], 4, v); }
static void h_push_i(x86_cpu *c, const dins *d) { c->r[ESP] -= 4; wr(c->r[ESP], 4, d->imm); }
static void h_push_m(x86_cpu *c, const dins *d) { uint32_t v = rd(EA(d), 4); c->r[ESP] -= 4; wr(c->r[ESP], 4, v); }
static void h_pop_r(x86_cpu *c, const dins *d) { uint32_t v = rd(c->r[ESP], 4); c->r[ESP] += 4; c->r[d->a] = v; }
static void h_leave(x86_cpu *c, const dins *d) { (void)d; c->r[ESP] = c->r[EBP]; c->r[EBP] = rd(c->r[ESP], 4); c->r[ESP] += 4; }
static void h_inc_r(x86_cpu *c, const dins *d) { uint32_t a = c->r[d->a], cf = f_cf(c); c->r[d->a] = a + 1; c->la = a; c->lb = 1; c->lres = a + 1; c->lcf = cf; c->lop = L_INC; }
static void h_dec_r(x86_cpu *c, const dins *d) { uint32_t a = c->r[d->a], cf = f_cf(c); c->r[d->a] = a - 1; c->la = a; c->lb = 1; c->lres = a - 1; c->lcf = cf; c->lop = L_DEC; }
static void h_neg_r(x86_cpu *c, const dins *d) { uint32_t a = c->r[d->a], r = 0u - a; c->la = 0; c->lb = a; c->lres = r; c->lop = L_SUB; c->r[d->a] = r; }
static void h_not_r(x86_cpu *c, const dins *d) { c->r[d->a] = ~c->r[d->a]; }
static void h_jcc(x86_cpu *c, const dins *d) { if (cond_l(c, d->cc)) c->eip = d->imm; }
static void h_jmp(x86_cpu *c, const dins *d) { c->eip = d->imm; }
static void h_call(x86_cpu *c, const dins *d) { c->r[ESP] -= 4; wr(c->r[ESP], 4, c->eip); c->eip = d->imm; }
static void h_call_r(x86_cpu *c, const dins *d) { uint32_t t = c->r[d->a]; c->r[ESP] -= 4; wr(c->r[ESP], 4, c->eip); c->eip = t; }
static void h_call_m(x86_cpu *c, const dins *d) { uint32_t t = rd(EA(d), 4); c->r[ESP] -= 4; wr(c->r[ESP], 4, c->eip); c->eip = t; }
static void h_jmp_r(x86_cpu *c, const dins *d) { c->eip = c->r[d->a]; }
static void h_jmp_m(x86_cpu *c, const dins *d) { c->eip = rd(EA(d), 4); }
static void h_ret(x86_cpu *c, const dins *d) { (void)d; c->eip = rd(c->r[ESP], 4); c->r[ESP] += 4; }
static void h_ret_n(x86_cpu *c, const dins *d) { c->eip = rd(c->r[ESP], 4); c->r[ESP] += 4 + d->imm; }

/* ---- shifts and rotates (flags handled by the reference helper) ---- */
static void h_sh_ri(x86_cpu *c, const dins *d) { fl_flush(c); c->r[d->a] = shiftop(c, d->cc, c->r[d->a], d->imm, 4); }
static void h_sh_rcl(x86_cpu *c, const dins *d) { fl_flush(c); c->r[d->a] = shiftop(c, d->cc, c->r[d->a], c->r[ECX] & 0xff, 4); }
static void h_sh_mi(x86_cpu *c, const dins *d) { fl_flush(c); uint32_t ad = EA(d); wr(ad, 4, shiftop(c, d->cc, rd(ad, 4), d->imm, 4)); }
static void h_sh_mcl(x86_cpu *c, const dins *d) { fl_flush(c); uint32_t ad = EA(d); wr(ad, 4, shiftop(c, d->cc, rd(ad, 4), c->r[ECX] & 0xff, 4)); }

/* ---- setcc / cmovcc / imul ---- */
static void h_setcc_r(x86_cpu *c, const dins *d) { sg(c, d->a, 1, cond_l(c, d->cc)); }
static void h_setcc_m(x86_cpu *c, const dins *d) { wr(EA(d), 1, cond_l(c, d->cc)); }
static void h_cmov_r(x86_cpu *c, const dins *d) { if (cond_l(c, d->cc)) c->r[d->a] = c->r[d->b]; }
static void h_cmov_m(x86_cpu *c, const dins *d) { uint32_t v = rd(EA(d), 4); if (cond_l(c, d->cc)) c->r[d->a] = v; }
static void imul_set(x86_cpu *c, int dst, int32_t x, int32_t y) {
    int64_t p = (int64_t)x * y; fl_flush(c); c->r[dst] = (uint32_t)p;
    int ov = p != (int32_t)p; setf(c, F_CF, ov); setf(c, F_OF, ov);
}
static void h_imul_r(x86_cpu *c, const dins *d) { imul_set(c, d->a, (int32_t)c->r[d->a], (int32_t)c->r[d->b]); }
static void h_imul_m(x86_cpu *c, const dins *d) { imul_set(c, d->a, (int32_t)c->r[d->a], (int32_t)rd(EA(d), 4)); }
static void h_imul3_r(x86_cpu *c, const dins *d) { imul_set(c, d->a, (int32_t)c->r[d->b], (int32_t)d->imm); }
static void h_imul3_m(x86_cpu *c, const dins *d) { imul_set(c, d->a, (int32_t)rd(EA(d), 4), (int32_t)d->imm); }

/* ---- rep movs / stos ---- */
static void h_rep_movsd(x86_cpu *c, const dins *d) { (void)d;
    int32_t st = (c->eflags & F_DF) ? -4 : 4; uint32_t n = c->r[ECX], s = c->r[ESI], t = c->r[EDI];
    while (n) { wr(t, 4, rd(s, 4)); s += st; t += st; n--; }
    c->r[ECX] = 0; c->r[ESI] = s; c->r[EDI] = t; }
static void h_rep_movsb(x86_cpu *c, const dins *d) { (void)d;
    int32_t st = (c->eflags & F_DF) ? -1 : 1; uint32_t n = c->r[ECX], s = c->r[ESI], t = c->r[EDI];
    while (n) { wr(t, 1, rd(s, 1)); s += st; t += st; n--; }
    c->r[ECX] = 0; c->r[ESI] = s; c->r[EDI] = t; }
static void h_rep_stosd(x86_cpu *c, const dins *d) { (void)d;
    int32_t st = (c->eflags & F_DF) ? -4 : 4; uint32_t n = c->r[ECX], t = c->r[EDI], v = c->r[EAX];
    while (n) { wr(t, 4, v); t += st; n--; }
    c->r[ECX] = 0; c->r[EDI] = t; }
static void h_rep_stosb(x86_cpu *c, const dins *d) { (void)d;
    int32_t st = (c->eflags & F_DF) ? -1 : 1; uint32_t n = c->r[ECX], t = c->r[EDI], v = c->r[EAX] & 0xff;
    while (n) { wr(t, 1, v); t += st; n--; }
    c->r[ECX] = 0; c->r[EDI] = t; }


/* ---- inc/dec on memory, and 8-bit ALU (flags via the reference helper: eager but still pre-decoded) ---- */
static void h_inc_m(x86_cpu *c, const dins *d) { uint32_t ad = EA(d), a = rd(ad, 4), cf = f_cf(c); wr(ad, 4, a + 1); c->la = a; c->lb = 1; c->lres = a + 1; c->lcf = cf; c->lop = L_INC; }
static void h_dec_m(x86_cpu *c, const dins *d) { uint32_t ad = EA(d), a = rd(ad, 4), cf = f_cf(c); wr(ad, 4, a - 1); c->la = a; c->lb = 1; c->lres = a - 1; c->lcf = cf; c->lop = L_DEC; }
static inline uint32_t alu8(x86_cpu *c, int cc, uint32_t a, uint32_t b) { fl_flush(c); return alu(c, cc == 8 ? 4 : cc, a, b, 1); }
#define STORE8(cc) ((cc) != 7 && (cc) != 8)
static void h8_rr(x86_cpu *c, const dins *d) { uint32_t r = alu8(c, d->cc, rg(c, d->a, 1), rg(c, d->b, 1)); if (STORE8(d->cc)) sg(c, d->a, 1, r); }
static void h8_rm(x86_cpu *c, const dins *d) { uint32_t r = alu8(c, d->cc, rg(c, d->a, 1), rd(EA(d), 1)); if (STORE8(d->cc)) sg(c, d->a, 1, r); }
static void h8_mr(x86_cpu *c, const dins *d) { uint32_t ad = EA(d); uint32_t r = alu8(c, d->cc, rd(ad, 1), rg(c, d->b, 1)); if (STORE8(d->cc)) wr(ad, 1, r); }
static void h8_ri(x86_cpu *c, const dins *d) { uint32_t r = alu8(c, d->cc, rg(c, d->a, 1), d->imm); if (STORE8(d->cc)) sg(c, d->a, 1, r); }
static void h8_mi(x86_cpu *c, const dins *d) { uint32_t ad = EA(d); uint32_t r = alu8(c, d->cc, rd(ad, 1), d->imm); if (STORE8(d->cc)) wr(ad, 1, r); }
static void h8_incdec_r(x86_cpu *c, const dins *d) { fl_flush(c); uint32_t cf = c->eflags & F_CF; sg(c, d->a, 1, alu(c, d->cc ? 5 : 0, rg(c, d->a, 1), 1, 1)); setf(c, F_CF, cf); }
static void h8_incdec_m(x86_cpu *c, const dins *d) { fl_flush(c); uint32_t cf = c->eflags & F_CF, ad = EA(d); wr(ad, 1, alu(c, d->cc ? 5 : 0, rd(ad, 1), 1, 1)); setf(c, F_CF, cf); }

/* ---- decoder ---- */
static uint32_t rd32p(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
/* returns bytes used; *isreg: register form (rm in *rm) or memory form (fields filled in d) */
static int pm(const uint8_t *p, dins *d, int *regf, int *isreg, int *rm) {
    uint8_t m = p[0]; int mod = m >> 6, n = 1; *regf = (m >> 3) & 7; *rm = m & 7;
    d->base = 8; d->idx = 8; d->sc = 0; d->disp = 0;
    if (mod == 3) { *isreg = 1; return 1; }
    *isreg = 0;
    if (*rm == 4) {
        uint8_t sib = p[n++]; int idx = (sib >> 3) & 7, base = sib & 7;
        if (idx != 4) { d->idx = (uint8_t)idx; d->sc = sib >> 6; }
        if (base == 5 && mod == 0) { d->disp = rd32p(p + n); n += 4; } else d->base = (uint8_t)base;
    } else if (*rm == 5 && mod == 0) { d->disp = rd32p(p + n); n += 4; }
    else d->base = (uint8_t)*rm;
    if (mod == 1) { d->disp += (uint32_t)(int32_t)(int8_t)p[n]; n += 1; }
    else if (mod == 2) { d->disp += rd32p(p + n); n += 4; }
    return n;
}

#include "x86_fill.inc"
static dins *decode(uint32_t eip) {
    const uint8_t *p = (const uint8_t *)(uintptr_t)eip;
    dins *d = newd();
    d->fn = h_slow; d->imm = eip;               /* default: let the reference interpreter do it */
    int skipped = 0;
    while (*p == 0x2e || *p == 0x3e || *p == 0x26 || *p == 0x36) { p++; skipped++; }   /* flat model: segment overrides do nothing */
    uint8_t opc = *p++;
    int regf, isreg, rm, n;
    d->next = 0;
    if (opc < 0x40 && (opc & 7) < 6 && opc != 0x0f) {
        int op = (opc >> 3) & 7, form = opc & 7;
        if (form == 1) { n = pm(p, d, &regf, &isreg, &rm); p += n;
            if (isreg) { d->a = (uint8_t)rm; d->b = (uint8_t)regf; d->fn = T_rr[op]; } else { d->b = (uint8_t)regf; d->fn = T_mr[op]; } }
        else if (form == 3) { n = pm(p, d, &regf, &isreg, &rm); p += n; d->a = (uint8_t)regf;
            if (isreg) { d->b = (uint8_t)rm; d->fn = T_rr[op]; } else d->fn = T_rm[op]; }
        else if (form == 5) { d->a = EAX; d->imm = rd32p(p); p += 4; d->fn = T_ri[op]; }
        else if (form == 0) { n = pm(p, d, &regf, &isreg, &rm); p += n; d->cc = (uint8_t)op;
            if (isreg) { d->a = (uint8_t)rm; d->b = (uint8_t)regf; d->fn = h8_rr; } else { d->b = (uint8_t)regf; d->fn = h8_mr; } }
        else if (form == 2) { n = pm(p, d, &regf, &isreg, &rm); p += n; d->cc = (uint8_t)op; d->a = (uint8_t)regf;
            if (isreg) { d->b = (uint8_t)rm; d->fn = h8_rr; } else d->fn = h8_rm; }
        else if (form == 4) { d->cc = (uint8_t)op; d->a = EAX; d->imm = *p++; d->fn = h8_ri; }
        goto done;
    }
    switch (opc) {
    case 0x81: case 0x83: { int op; n = pm(p, d, &op, &isreg, &rm); p += n;
        if (opc == 0x81) { d->imm = rd32p(p); p += 4; } else { d->imm = (uint32_t)(int32_t)(int8_t)*p; p += 1; }
        if (isreg) { d->a = (uint8_t)rm; d->fn = T_ri[op]; } else d->fn = T_mi[op];
        break; }
    case 0x80: { int op; n = pm(p, d, &op, &isreg, &rm); p += n; d->cc = (uint8_t)op; d->imm = *p++;
        if (isreg) { d->a = (uint8_t)rm; d->fn = h8_ri; } else d->fn = h8_mi; break; }
    case 0x84: n = pm(p, d, &regf, &isreg, &rm); p += n; d->cc = 8;
        if (isreg) { d->a = (uint8_t)rm; d->b = (uint8_t)regf; d->fn = h8_rr; } else { d->b = (uint8_t)regf; d->fn = h8_mr; }
        break;
    case 0xa8: d->cc = 8; d->a = EAX; d->imm = *p++; d->fn = h8_ri; break;
    case 0xfe: { int sub; n = pm(p, d, &sub, &isreg, &rm);
        if (sub <= 1) { p += n; d->cc = (uint8_t)sub; if (isreg) { d->a = (uint8_t)rm; d->fn = h8_incdec_r; } else d->fn = h8_incdec_m; }
        break; }
    case 0x85: n = pm(p, d, &regf, &isreg, &rm); p += n;
        if (isreg) { d->a = (uint8_t)rm; d->b = (uint8_t)regf; d->fn = T_rr[8]; } else { d->b = (uint8_t)regf; d->fn = T_mr[8]; }
        break;
    case 0xa9: d->a = EAX; d->imm = rd32p(p); p += 4; d->fn = T_ri[8]; break;
    case 0x89: n = pm(p, d, &regf, &isreg, &rm); p += n;
        if (isreg) { d->a = (uint8_t)rm; d->b = (uint8_t)regf; d->fn = h_mov_rr; } else { d->b = (uint8_t)regf; d->fn = h_mov_mr; }
        break;
    case 0x8b: n = pm(p, d, &regf, &isreg, &rm); p += n; d->a = (uint8_t)regf;
        if (isreg) { d->b = (uint8_t)rm; d->fn = h_mov_rr; } else d->fn = h_mov_rm;
        break;
    case 0x88: n = pm(p, d, &regf, &isreg, &rm); p += n;
        if (isreg) { d->a = (uint8_t)rm; d->b = (uint8_t)regf; d->fn = h_mov8_rr; } else { d->b = (uint8_t)regf; d->fn = h_mov8_mr; }
        break;
    case 0x8a: n = pm(p, d, &regf, &isreg, &rm); p += n; d->a = (uint8_t)regf;
        if (isreg) { d->b = (uint8_t)rm; d->fn = h_mov8_rr; } else d->fn = h_mov8_rm;
        break;
    case 0x8d: n = pm(p, d, &regf, &isreg, &rm); if (isreg) goto done; p += n; d->a = (uint8_t)regf; d->fn = h_lea; break;
    case 0xb8 ... 0xbf: d->a = opc & 7; d->imm = rd32p(p); p += 4; d->fn = h_mov_ri; break;
    case 0xb0 ... 0xb7: d->a = opc & 7; d->imm = *p++; d->fn = h_mov8_ri; break;
    case 0xc7: { int sub; n = pm(p, d, &sub, &isreg, &rm); if (sub != 0) goto done; p += n; d->imm = rd32p(p); p += 4;
        if (isreg) { d->a = (uint8_t)rm; d->fn = h_mov_ri; } else d->fn = h_mov_mi; break; }
    case 0xc6: { int sub; n = pm(p, d, &sub, &isreg, &rm); if (sub != 0) goto done; p += n; d->imm = *p++;
        if (isreg) { d->a = (uint8_t)rm; d->fn = h_mov8_ri; } else d->fn = h_mov8_mi; break; }
    case 0xa1: d->imm = rd32p(p); p += 4; d->fn = h_mov_eax_m; break;
    case 0xa3: d->imm = rd32p(p); p += 4; d->fn = h_mov_m_eax; break;
    case 0x40 ... 0x47: d->a = opc & 7; d->fn = h_inc_r; break;
    case 0x48 ... 0x4f: d->a = opc & 7; d->fn = h_dec_r; break;
    case 0x50 ... 0x57: d->a = opc & 7; d->fn = h_push_r; break;
    case 0x58 ... 0x5f: d->a = opc & 7; d->fn = h_pop_r; break;
    case 0x68: d->imm = rd32p(p); p += 4; d->fn = h_push_i; break;
    case 0x6a: d->imm = (uint32_t)(int32_t)(int8_t)*p++; d->fn = h_push_i; break;
    case 0x69: case 0x6b: n = pm(p, d, &regf, &isreg, &rm); p += n; d->a = (uint8_t)regf;
        if (opc == 0x69) { d->imm = rd32p(p); p += 4; } else { d->imm = (uint32_t)(int32_t)(int8_t)*p; p += 1; }
        if (isreg) { d->b = (uint8_t)rm; d->fn = h_imul3_r; } else d->fn = h_imul3_m;
        break;
    case 0x70 ... 0x7f: { int8_t r = (int8_t)*p++; d->cc = opc & 15; d->next = 1; d->imm = (uint32_t)(int32_t)r; d->fn = h_jcc; break; }  /* target patched below */
    case 0x90: d->fn = h_nop; break;
    case 0x99: d->fn = h_cdq; break;
    case 0xc3: d->fn = h_ret; break;
    case 0xc2: d->imm = (uint32_t)(p[0] | (p[1] << 8)); p += 2; d->fn = h_ret_n; break;
    case 0xc9: d->fn = h_leave; break;
    case 0xe8: { int32_t r = (int32_t)rd32p(p); p += 4; d->next = 2; d->imm = (uint32_t)r; d->fn = h_call; break; }
    case 0xe9: { int32_t r = (int32_t)rd32p(p); p += 4; d->next = 2; d->imm = (uint32_t)r; d->fn = h_jmp; break; }
    case 0xeb: { int8_t r = (int8_t)*p++; d->next = 1; d->imm = (uint32_t)(int32_t)r; d->fn = h_jmp; break; }
    case 0xc1: case 0xd1: case 0xd3: { int sub; n = pm(p, d, &sub, &isreg, &rm); p += n; d->cc = (uint8_t)sub;
        if (opc == 0xc1) d->imm = *p++; else d->imm = 1;
        if (isreg) { d->a = (uint8_t)rm; d->fn = opc == 0xd3 ? h_sh_rcl : h_sh_ri; } else d->fn = opc == 0xd3 ? h_sh_mcl : h_sh_mi;
        break; }
    case 0xf7: { int sub; n = pm(p, d, &sub, &isreg, &rm);
        if (sub == 0) { p += n; d->imm = rd32p(p); p += 4; if (isreg) { d->a = (uint8_t)rm; d->fn = T_ri[8]; } else d->fn = T_mi[8]; }
        else if (isreg && (sub == 2 || sub == 3)) { p += n; d->a = (uint8_t)rm; d->fn = sub == 2 ? h_not_r : h_neg_r; }
        break; }
    case 0xff: { int sub; n = pm(p, d, &sub, &isreg, &rm);
        if (sub == 0 || sub == 1) { p += n; if (isreg) { d->a = (uint8_t)rm; d->fn = sub ? h_dec_r : h_inc_r; } else d->fn = sub ? h_dec_m : h_inc_m; }
        else if (sub == 2) { p += n; if (isreg) { d->a = (uint8_t)rm; d->fn = h_call_r; } else d->fn = h_call_m; }
        else if (sub == 4) { p += n; if (isreg) { d->a = (uint8_t)rm; d->fn = h_jmp_r; } else d->fn = h_jmp_m; }
        else if (sub == 6) { p += n; if (isreg) { d->a = (uint8_t)rm; d->fn = h_push_r; } else d->fn = h_push_m; }
        break; }
    case 0xf3: {
        uint8_t o2 = *p;
        if (o2 == 0xa5) { p++; d->fn = h_rep_movsd; } else if (o2 == 0xa4) { p++; d->fn = h_rep_movsb; }
        else if (o2 == 0xab) { p++; d->fn = h_rep_stosd; } else if (o2 == 0xaa) { p++; d->fn = h_rep_stosb; }
        break; }
    case 0x0f: {
        uint8_t o2 = *p++;
        if (o2 >= 0x80 && o2 <= 0x8f) { int32_t r = (int32_t)rd32p(p); p += 4; d->cc = o2 & 15; d->next = 2; d->imm = (uint32_t)r; d->fn = h_jcc; }
        else if (o2 >= 0x90 && o2 <= 0x9f) { n = pm(p, d, &regf, &isreg, &rm); p += n; d->cc = o2 & 15;
            if (isreg) { d->a = (uint8_t)rm; d->fn = h_setcc_r; } else d->fn = h_setcc_m; }
        else if (o2 >= 0x40 && o2 <= 0x4f) { n = pm(p, d, &regf, &isreg, &rm); p += n; d->cc = o2 & 15; d->a = (uint8_t)regf;
            if (isreg) { d->b = (uint8_t)rm; d->fn = h_cmov_r; } else d->fn = h_cmov_m; }
        else if (o2 == 0xaf) { n = pm(p, d, &regf, &isreg, &rm); p += n; d->a = (uint8_t)regf;
            if (isreg) { d->b = (uint8_t)rm; d->fn = h_imul_r; } else d->fn = h_imul_m; }
        else if (o2 == 0xb6 || o2 == 0xb7 || o2 == 0xbe || o2 == 0xbf) {
            n = pm(p, d, &regf, &isreg, &rm); p += n; d->a = (uint8_t)regf;
            if (isreg) d->b = (uint8_t)rm;
            if (o2 == 0xb6) d->fn = isreg ? h_movzx8_r : h_movzx8_m;
            else if (o2 == 0xb7) d->fn = isreg ? h_movzx16_r : h_movzx16_m;
            else if (o2 == 0xbe) d->fn = isreg ? h_movsx8_r : h_movsx8_m;
            else d->fn = isreg ? h_movsx16_r : h_movsx16_m;
        }
        break; }
case 0xd8: case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0xdd: case 0xde: case 0xdf: { n = pm(p, d, &regf, &isreg, &rm); d->imm = (uint32_t)(uintptr_t)p; d->cc = opc; p += n; d->fn = h_fpu; break; }
case 0x9b: d->fn = h_fwait; break;
case 0x9e: d->fn = h_sahf; break;
case 0xa4: case 0xa5: d->a = 0; d->b = 4; d->cc = opc; d->fn = h_movs; break;
case 0x66: if (*p >= 0x40 && *p <= 0x4f) { d->a = *p & 7; d->cc = *p >= 0x48; p++; d->fn = h_incdec16; } break;
    default: break;
    }
done:
    if (d->fn == h_slow) { d->next = eip; d->imm = eip; slow_hook(eip, d); return d; }       /* next is set by caller path below */
    uint32_t len = (uint32_t)(p - (const uint8_t *)(uintptr_t)eip);
    (void)skipped;
    /* for relative jumps/calls, convert the stored displacement into an absolute target */
    if (d->fn == h_jcc || d->fn == h_jmp || d->fn == h_call) d->imm = eip + len + d->imm;
    d->next = eip + len;
    fill_hook(eip, d);
    return d;
}

void x86_run(x86_cpu *c, uint64_t budget) {
    c->yield = 0;
    while (budget && !c->stopped && !c->yield) {
        uint32_t idx = c->eip - CODE_BASE;
        if (idx < CODE_SIZE) {
            dins *d = icache[idx];
            if (!d) {
                d = decode(c->eip); icache[idx] = d;
                if (d->fn == h_slow) { d->imm = c->eip; }
            }
            uint32_t at = c->eip;
            c->last_eip = at;
            c->eip = d->next;
            c->icount++;
            if (d->fn == h_slow) {
                const uint8_t *q = (const uint8_t *)(uintptr_t)at; int p66 = 0;
                while (*q == 0x66 || *q == 0x64 || *q == 0x65 || *q == 0x2e || *q == 0x3e || *q == 0x26 || *q == 0x36 || *q == 0xf0 || *q == 0xf2 || *q == 0xf3) { if (*q == 0x66) p66 = 1; q++; }
                x86_slow_hist[*q == 0x0f ? 256 + q[1] : p66 ? 512 + *q : *q]++;
                c->eip = at; c->icount--; x86_step(c); }
            else d->fn(c, d);
        } else {
            x86_step(c);
        }
        budget--;
    }
}

void x86_icache_invalidate(uint32_t addr, uint32_t len) {
    for (uint32_t a = addr; a < addr + len; a++) if (a - CODE_BASE < CODE_SIZE) icache[a - CODE_BASE] = 0;
    /* an instruction starting up to 15 bytes earlier may overlap the changed bytes */
    for (uint32_t a = addr - 15; a != addr; a++) if (a - CODE_BASE < CODE_SIZE) icache[a - CODE_BASE] = 0;
}
