#define _POSIX_C_SOURCE 200809L
#include <time.h>
#include "x86.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

x86_hle_fn x86_hle;

static inline uint32_t rd(uint32_t a, int sz) { uint32_t v = 0; memcpy(&v, (void *)(uintptr_t)a, sz); return v; }

/* v53: write journal.  While jn_on is set every guest memory write made through wr() is recorded (address, size, old value, new value), which
 * lets the region hooks be verified against the reference interpreter on real game data: run the hook with the journal on, roll the memory back,
 * run the reference, compare CPU state and the two write sequences. */
typedef struct { uint32_t a, oldv, newv, sz; } jn_ent;
static int jn_on;
static jn_ent *jn_buf; static uint32_t jn_n, jn_cap; static int jn_over;
static void jn_log(uint32_t a, int sz, uint32_t v) {
    if (jn_n >= jn_cap) { jn_over = 1; return; }
    jn_ent *e = &jn_buf[jn_n++]; e->a = a; e->sz = (uint32_t)sz; e->newv = v; e->oldv = 0; memcpy(&e->oldv, (void *)(uintptr_t)a, sz);
}
static inline void wr(uint32_t a, int sz, uint32_t v) { if (__builtin_expect(jn_on, 0)) jn_log(a, sz, v); memcpy((void *)(uintptr_t)a, &v, sz); }

void x86_stop(x86_cpu *c, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(c->stop_reason, sizeof c->stop_reason, fmt, ap);
    va_end(ap);
    c->stopped = 1;
}
void x86_push32(x86_cpu *c, uint32_t v) { c->r[ESP] -= 4; wr(c->r[ESP], 4, v); }
uint32_t x86_pop32(x86_cpu *c) { uint32_t v = rd(c->r[ESP], 4); c->r[ESP] += 4; return v; }

static uint8_t f8(x86_cpu *c) { return (uint8_t)rd(c->eip++, 1); }
static uint32_t f16(x86_cpu *c) { uint32_t v = rd(c->eip, 2); c->eip += 2; return v; }
static uint32_t f32(x86_cpu *c) { uint32_t v = rd(c->eip, 4); c->eip += 4; return v; }

typedef struct { int isreg, reg; uint32_t addr; } op_t;

static uint32_t rg(x86_cpu *c, int r, int sz) {
    if (sz == 4) return c->r[r];
    if (sz == 2) return c->r[r] & 0xffff;
    return r < 4 ? (c->r[r] & 0xff) : ((c->r[r - 4] >> 8) & 0xff);
}
static void sg(x86_cpu *c, int r, int sz, uint32_t v) {
    if (sz == 4) c->r[r] = v;
    else if (sz == 2) c->r[r] = (c->r[r] & 0xffff0000u) | (v & 0xffff);
    else if (r < 4) c->r[r] = (c->r[r] & ~0xffu) | (v & 0xff);
    else c->r[r - 4] = (c->r[r - 4] & ~0xff00u) | ((v & 0xff) << 8);
}
static uint32_t ld(x86_cpu *c, op_t *o, int sz) { return o->isreg ? rg(c, o->reg, sz) : rd(o->addr, sz); }
static void st(x86_cpu *c, op_t *o, int sz, uint32_t v) { if (o->isreg) sg(c, o->reg, sz, v); else wr(o->addr, sz, v); }

static void modrm(x86_cpu *c, op_t *o, int *regf) {
    uint8_t m = f8(c);
    int mod = m >> 6, rm = m & 7;
    *regf = (m >> 3) & 7;
    if (mod == 3) { o->isreg = 1; o->reg = rm; return; }
    o->isreg = 0;
    uint32_t a = 0;
    if (rm == 4) {
        uint8_t sib = f8(c);
        int sc = sib >> 6, idx = (sib >> 3) & 7, base = sib & 7;
        if (idx != 4) a += c->r[idx] << sc;
        if (base == 5 && mod == 0) a += f32(c); else a += c->r[base];
    } else if (rm == 5 && mod == 0) a = f32(c);
    else a = c->r[rm];
    if (mod == 1) a += (uint32_t)(int32_t)(int8_t)f8(c);
    else if (mod == 2) a += f32(c);
    if (c->seg_fs) a += c->fs_base;
    o->addr = a;
}

/* ---- flags ---- */
static void setf(x86_cpu *c, uint32_t m, int on) { if (on) c->eflags |= m; else c->eflags &= ~m; }
static uint32_t szmask(int sz) { return sz == 1 ? 0xffu : sz == 2 ? 0xffffu : 0xffffffffu; }
static void szp(x86_cpu *c, uint32_t res, int sz) {
    uint32_t m = szmask(sz); res &= m;
    setf(c, F_ZF, res == 0);
    setf(c, F_SF, res >> (sz * 8 - 1));
    setf(c, F_PF, !__builtin_parity(res & 0xff));
}
static uint32_t alu(x86_cpu *c, int op, uint32_t a, uint32_t b, int sz) {
    uint32_t m = szmask(sz), msb = 1u << (sz * 8 - 1), cf = c->eflags & F_CF, res;
    a &= m; b &= m;
    switch (op) {
    case 0: case 2: { /* add, adc */
        uint64_t t = (uint64_t)a + b + (op == 2 ? cf : 0);
        res = (uint32_t)t & m;
        setf(c, F_CF, t > m);
        setf(c, F_OF, (a ^ res) & (b ^ res) & msb);
        setf(c, F_AF, (a ^ b ^ res) & 0x10);
        break; }
    case 5: case 3: case 7: { /* sub, sbb, cmp */
        uint32_t bc = b + (op == 3 ? cf : 0);
        uint64_t sub = (uint64_t)b + (op == 3 ? cf : 0);
        res = (a - bc) & m;
        setf(c, F_CF, (uint64_t)a < sub);
        setf(c, F_OF, (a ^ b) & (a ^ res) & msb);
        setf(c, F_AF, (a ^ b ^ res) & 0x10);
        break; }
    case 1: res = a | b; setf(c, F_CF, 0); setf(c, F_OF, 0); setf(c, F_AF, 0); break;
    case 4: res = a & b; setf(c, F_CF, 0); setf(c, F_OF, 0); setf(c, F_AF, 0); break;
    default: res = a ^ b; setf(c, F_CF, 0); setf(c, F_OF, 0); setf(c, F_AF, 0); break; /* 6 xor */
    }
    szp(c, res, sz);
    return res;
}
static int cond(x86_cpu *c, int cc) {
    uint32_t f = c->eflags;
    int cf = !!(f & F_CF), zf = !!(f & F_ZF), sf = !!(f & F_SF), of = !!(f & F_OF), pf = !!(f & F_PF);
    int r;
    switch (cc >> 1) {
    case 0: r = of; break; case 1: r = cf; break; case 2: r = zf; break;
    case 3: r = cf || zf; break; case 4: r = sf; break; case 5: r = pf; break;
    case 6: r = sf != of; break; default: r = zf || (sf != of); break;
    }
    return (cc & 1) ? !r : r;
}

/* ---- lazy flags: the fast path only records the last result; flags are built when somebody reads them ---- */
enum { L_FLAGS = 0, L_ADD, L_ADC, L_SUB, L_SBB, L_LOGIC, L_INC, L_DEC };
static inline uint32_t f_cf(const x86_cpu *c) {
    switch (c->lop) {
    case L_FLAGS: return c->eflags & F_CF;
    case L_ADD: return c->lres < c->la;
    case L_ADC: return c->lcf ? c->lres <= c->la : c->lres < c->la;
    case L_SUB: return c->la < c->lb;
    case L_SBB: return c->lcf ? c->la <= c->lb : c->la < c->lb;
    case L_INC: case L_DEC: return c->lcf;
    default: return 0;
    }
}
static inline uint32_t f_of(const x86_cpu *c) {
    switch (c->lop) {
    case L_FLAGS: return !!(c->eflags & F_OF);
    case L_ADD: case L_ADC: return ((c->la ^ c->lres) & (c->lb ^ c->lres)) >> 31;
    case L_SUB: case L_SBB: return ((c->la ^ c->lb) & (c->la ^ c->lres)) >> 31;
    case L_INC: return c->lres == 0x80000000u;
    case L_DEC: return c->lres == 0x7fffffffu;
    default: return 0;
    }
}
static void fl_flush(x86_cpu *c) {
    if (!c->lop) return;
    uint32_t f = c->eflags & ~(F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF), r = c->lres;
    if (f_cf(c)) f |= F_CF;
    if (f_of(c)) f |= F_OF;
    if (c->lop != L_LOGIC && (((c->la ^ c->lb ^ r) >> 4) & 1)) f |= F_AF;
    if (!r) f |= F_ZF;
    if (r >> 31) f |= F_SF;
    if (!__builtin_parity(r & 0xff)) f |= F_PF;
    c->eflags = f; c->lop = L_FLAGS;
}
void x86_flush_flags(x86_cpu *c) { fl_flush(c); }

static uint32_t sext(uint32_t v, int sz) { return sz == 1 ? (uint32_t)(int32_t)(int8_t)v : sz == 2 ? (uint32_t)(int32_t)(int16_t)v : v; }

static uint32_t shiftop(x86_cpu *c, int op, uint32_t v, uint32_t cnt, int sz) {
    uint32_t m = szmask(sz), bits = sz * 8, res;
    v &= m; cnt &= 31;
    if (!cnt) return v;
    switch (op) {
    case 0: { uint32_t k = cnt % bits; res = k ? ((v << k) | (v >> (bits - k))) & m : v; setf(c, F_CF, res & 1); return res; }
    case 1: { uint32_t k = cnt % bits; res = k ? ((v >> k) | (v << (bits - k))) & m : v; setf(c, F_CF, res >> (bits - 1)); return res; }
    case 2: case 3: {                                   /* rcl / rcr through carry */
        uint32_t k = cnt % (bits + 1), cf = !!(c->eflags & F_CF); res = v;
        for (uint32_t i = 0; i < k; i++) {
            if (op == 2) { uint32_t nc = (res >> (bits - 1)) & 1; res = ((res << 1) | cf) & m; cf = nc; }
            else { uint32_t nc = res & 1; res = ((res >> 1) | (cf << (bits - 1))) & m; cf = nc; }
        }
        setf(c, F_CF, cf); return res; }
    case 4: case 6:
        res = (cnt >= bits ? 0 : (v << cnt)) & m;
        setf(c, F_CF, cnt <= bits ? (v >> (bits - cnt)) & 1 : 0);
        setf(c, F_OF, ((res >> (bits - 1)) & 1) != (uint32_t)!!(c->eflags & F_CF));
        szp(c, res, sz); return res;
    case 5:
        res = cnt >= bits ? 0 : v >> cnt;
        setf(c, F_CF, cnt <= bits ? (v >> (cnt - 1)) & 1 : 0);
        setf(c, F_OF, (v >> (bits - 1)) & 1);
        szp(c, res, sz); return res;
    case 7: {
        int32_t sv = (int32_t)sext(v, sz);
        res = (uint32_t)(cnt >= 32 ? (sv >> 31) : (sv >> cnt)) & m;
        setf(c, F_CF, (sv >> (cnt > 31 ? 31 : cnt - 1)) & 1);
        setf(c, F_OF, 0); szp(c, res, sz); return res; }
    }
    x86_stop(c, "unimplemented shift/rotate /%d (rcl/rcr) at %08x", op, c->eip);
    return v;
}

static void group3(x86_cpu *c, int sz, uint32_t start) {
    op_t o; int sub; modrm(c, &o, &sub);
    uint32_t v = ld(c, &o, sz), m = szmask(sz);
    switch (sub) {
    case 0: case 1: { uint32_t imm = sz == 1 ? f8(c) : sz == 2 ? f16(c) : f32(c); alu(c, 4, v, imm, sz); break; }
    case 2: st(c, &o, sz, ~v & m); break;
    case 3: { uint32_t r = alu(c, 5, 0, v, sz); st(c, &o, sz, r); setf(c, F_CF, (v & m) != 0); break; }
    case 4: case 5: { /* mul / imul */
        int sgn = sub == 5;
        if (sz == 4) {
            uint64_t p = sgn ? (uint64_t)((int64_t)(int32_t)c->r[EAX] * (int32_t)v) : (uint64_t)c->r[EAX] * v;
            c->r[EAX] = (uint32_t)p; c->r[EDX] = (uint32_t)(p >> 32);
            int ov = sgn ? ((int64_t)p != (int64_t)(int32_t)p) : (c->r[EDX] != 0);
            setf(c, F_CF, ov); setf(c, F_OF, ov);
        } else if (sz == 1) {
            uint32_t p = sgn ? (uint32_t)((int32_t)(int8_t)c->r[EAX] * (int32_t)(int8_t)v) : (c->r[EAX] & 0xff) * (v & 0xff);
            sg(c, EAX, 2, p);
            int ov = sgn ? ((int16_t)p != (int8_t)p) : ((p >> 8) != 0);
            setf(c, F_CF, ov); setf(c, F_OF, ov);
        } else {
            uint32_t p = sgn ? (uint32_t)((int32_t)(int16_t)c->r[EAX] * (int32_t)(int16_t)v) : (c->r[EAX] & 0xffff) * (v & 0xffff);
            sg(c, EAX, 2, p); sg(c, EDX, 2, p >> 16);
            int ov = sgn ? ((int32_t)p != (int16_t)p) : ((p >> 16) != 0);
            setf(c, F_CF, ov); setf(c, F_OF, ov);
        }
        break; }
    case 6: case 7: { /* div / idiv */
        int sgn = sub == 7;
        if ((v & m) == 0) { x86_stop(c, "divide by zero at %08x", start); break; }
        if (sz == 4) {
            if (sgn) {
                int64_t n = (int64_t)(((uint64_t)c->r[EDX] << 32) | c->r[EAX]), d = (int32_t)v;
                int64_t q = n / d, r = n % d;
                if (q != (int32_t)q) { x86_stop(c, "idiv overflow at %08x", start); break; }
                c->r[EAX] = (uint32_t)q; c->r[EDX] = (uint32_t)r;
            } else {
                uint64_t n = ((uint64_t)c->r[EDX] << 32) | c->r[EAX];
                uint64_t q = n / v, r = n % v;
                if (q > 0xffffffffull) { x86_stop(c, "div overflow at %08x", start); break; }
                c->r[EAX] = (uint32_t)q; c->r[EDX] = (uint32_t)r;
            }
        } else if (sz == 2) {
            uint32_t n = ((c->r[EDX] & 0xffff) << 16) | (c->r[EAX] & 0xffff);
            if (sgn) { int32_t q = (int32_t)n / (int16_t)v, r = (int32_t)n % (int16_t)v; sg(c, EAX, 2, q); sg(c, EDX, 2, r); }
            else { uint32_t q = n / (v & 0xffff), r = n % (v & 0xffff); sg(c, EAX, 2, q); sg(c, EDX, 2, r); }
        } else {
            uint32_t n = c->r[EAX] & 0xffff;
            if (sgn) { int32_t q = (int16_t)n / (int8_t)v, r = (int16_t)n % (int8_t)v; sg(c, EAX, 1, q); sg(c, 4, 1, r); }
            else { uint32_t q = n / (v & 0xff), r = n % (v & 0xff); sg(c, EAX, 1, q); sg(c, 4, 1, r); }
        }
        break; }
    }
}

static void strop(x86_cpu *c, uint8_t opc) {
    int sz = (opc & 1) ? c->osz : 1;
    int32_t d = (c->eflags & F_DF) ? -sz : sz;
    uint32_t n = c->rep ? c->r[ECX] : 1;
    uint32_t kind = opc & 0xfe;
    while (n) {
        switch (kind) {
        case 0xa4: wr(c->r[EDI], sz, rd(c->r[ESI], sz)); c->r[ESI] += d; c->r[EDI] += d; break;
        case 0xaa: wr(c->r[EDI], sz, c->r[EAX]); c->r[EDI] += d; break;
        case 0xac: sg(c, EAX, sz, rd(c->r[ESI], sz)); c->r[ESI] += d; break;
        case 0xae: alu(c, 7, rg(c, EAX, sz), rd(c->r[EDI], sz), sz); c->r[EDI] += d; break;
        case 0xa6: alu(c, 7, rd(c->r[ESI], sz), rd(c->r[EDI], sz), sz); c->r[ESI] += d; c->r[EDI] += d; break;
        }
        n--;
        if (c->rep) {
            c->r[ECX] = n;
            if (kind == 0xae || kind == 0xa6) {
                int zf = !!(c->eflags & F_ZF);
                if ((c->rep == 0xf3 && !zf) || (c->rep == 0xf2 && zf)) break;
            }
        }
    }
}


/* ===================== x87 FPU ===================== */
static double *ST(x86_cpu *c, int i) { return &c->st[(c->fp_top + i) & 7]; }
static void fpush(x86_cpu *c, double v) { c->fp_top = (c->fp_top - 1) & 7; c->st[c->fp_top] = v; }
static void fpop(x86_cpu *c) { c->fp_top = (c->fp_top + 1) & 7; }
static double frnd(x86_cpu *c, double v) {
    switch ((c->fcw >> 10) & 3) { case 0: return nearbyint(v); case 1: return floor(v); case 2: return ceil(v); default: return trunc(v); }
}
static void fcmp(x86_cpu *c, double a, double b) {
    c->fsw &= ~0x4500;
    if (isnan(a) || isnan(b)) c->fsw |= 0x4500;
    else if (a < b) c->fsw |= 0x0100;
    else if (a == b) c->fsw |= 0x4000;
}
static void fcomi(x86_cpu *c, double a, double b) {
    c->eflags &= ~(F_ZF | F_PF | F_CF);
    if (isnan(a) || isnan(b)) c->eflags |= F_ZF | F_PF | F_CF;
    else if (a < b) c->eflags |= F_CF;
    else if (a == b) c->eflags |= F_ZF;
}
static double farith(int op, double a, double b) {
    switch (op) { case 0: return a + b; case 1: return a * b; case 4: return a - b; case 5: return b - a; case 6: return a / b; default: return b / a; }
}
static uint32_t sw_top(x86_cpu *c) { return (c->fsw & ~0x3800u) | ((uint32_t)c->fp_top << 11); }
static void fstore_int(x86_cpu *c, uint32_t addr, int sz, double v, int trunc_mode) {
    double r = trunc_mode ? trunc(v) : frnd(c, v);
    if (sz == 2) { int16_t x = (isnan(r) || r > 32767.0 || r < -32768.0) ? (int16_t)0x8000 : (int16_t)r; wr(addr, 2, (uint16_t)x); }
    else if (sz == 4) { int32_t x = (isnan(r) || r > 2147483647.0 || r < -2147483648.0) ? (int32_t)0x80000000 : (int32_t)r; wr(addr, 4, (uint32_t)x); }
    else { int64_t x = (isnan(r) || r >= 9223372036854775808.0 || r < -9223372036854775808.0) ? INT64_MIN : (int64_t)r; uint32_t xb[2]; memcpy(xb, &x, 8); wr(addr, 4, xb[0]); wr(addr + 4, 4, xb[1]); }
}
static double fload_int(uint32_t addr, int sz) {
    if (sz == 2) return (double)(int16_t)rd(addr, 2);
    if (sz == 4) return (double)(int32_t)rd(addr, 4);
    int64_t x; memcpy(&x, (void *)(uintptr_t)addr, 8); return (double)x;
}
static double fload_f32(uint32_t a) { float f; memcpy(&f, (void *)(uintptr_t)a, 4); return f; }
static double fload_f64(uint32_t a) { double d; memcpy(&d, (void *)(uintptr_t)a, 8); return d; }
static double ext2dbl(uint32_t a) {
    uint64_t m; uint16_t se; memcpy(&m, (void *)(uintptr_t)a, 8); memcpy(&se, (void *)(uintptr_t)(a + 8), 2);
    int e = se & 0x7fff, sgn = se >> 15; double v;
    if (e == 0 && m == 0) v = 0.0;
    else if (e == 0x7fff) v = (m << 1) ? NAN : INFINITY;
    else v = ldexp((double)m, e - 16383 - 63);
    return sgn ? -v : v;
}
static void dbl2ext(uint32_t a, double d) {
    uint64_t m = 0; uint16_t se = 0;
    if (signbit(d)) se = 0x8000;
    if (d == 0.0) { /* zero */ }
    else if (isinf(d)) { se |= 0x7fff; m = 0x8000000000000000ull; }
    else if (isnan(d)) { se |= 0x7fff; m = 0xC000000000000000ull; }
    else { int e; double f = frexp(fabs(d), &e); m = (uint64_t)ldexp(f, 64); se |= (uint16_t)(e - 1 + 16383); }
    memcpy((void *)(uintptr_t)a, &m, 8); memcpy((void *)(uintptr_t)(a + 8), &se, 2);
}

static void fpu(x86_cpu *c, uint8_t opc, uint32_t start) {
    op_t o; int sub; modrm(c, &o, &sub);
    int mem = !o.isreg, i = o.reg;
    double b;
    switch (opc) {
    case 0xd8: case 0xdc: case 0xda: case 0xde:
        if (mem) {
            b = opc == 0xd8 ? fload_f32(o.addr) : opc == 0xdc ? fload_f64(o.addr) : fload_int(o.addr, opc == 0xda ? 4 : 2);
            if (sub == 2 || sub == 3) { fcmp(c, *ST(c, 0), b); if (sub == 3) fpop(c); }
            else *ST(c, 0) = farith(sub, *ST(c, 0), b);
            return;
        }
        if (opc == 0xd8) {
            b = *ST(c, i);
            if (sub == 2 || sub == 3) { fcmp(c, *ST(c, 0), b); if (sub == 3) fpop(c); }
            else *ST(c, 0) = farith(sub, *ST(c, 0), b);
            return;
        }
        if (opc == 0xdc || opc == 0xde) {
            if (opc == 0xde && sub == 3 && i == 1) { fcmp(c, *ST(c, 0), *ST(c, 1)); fpop(c); fpop(c); return; }
            if (sub == 2 || sub == 3) { fcmp(c, *ST(c, 0), *ST(c, i)); if (sub == 3 || opc == 0xde) fpop(c); return; }
            static const int map[8] = {0, 1, 0, 0, 5, 4, 7, 6};
            *ST(c, i) = farith(map[sub], *ST(c, i), *ST(c, 0));
            if (opc == 0xde) fpop(c);
            return;
        }
        /* da register forms */
        if (sub <= 3) {
            int cf = !!(c->eflags & F_CF), zf = !!(c->eflags & F_ZF), pf = !!(c->eflags & F_PF);
            int t = sub == 0 ? cf : sub == 1 ? zf : sub == 2 ? (cf || zf) : pf;
            if (t) *ST(c, 0) = *ST(c, i);
            return;
        }
        if (sub == 5 && i == 1) { fcmp(c, *ST(c, 0), *ST(c, 1)); fpop(c); fpop(c); return; }
        break;
    case 0xd9:
        if (mem) {
            switch (sub) {
            case 0: fpush(c, fload_f32(o.addr)); return;
            case 2: case 3: { float f = (float)*ST(c, 0); uint32_t fb; memcpy(&fb, &f, 4); wr(o.addr, 4, fb); if (sub == 3) fpop(c); return; }
            case 4: c->fcw = (uint16_t)rd(o.addr, 2); c->fsw = (uint16_t)rd(o.addr + 4, 2); c->fp_top = (c->fsw >> 11) & 7; return; /* fldenv */
            case 5: c->fcw = (uint16_t)rd(o.addr, 2); return;                    /* fldcw */
            case 6: { wr(o.addr, 4, c->fcw); wr(o.addr + 4, 4, sw_top(c)); wr(o.addr + 8, 4, 0xffff); return; } /* fnstenv */
            case 7: wr(o.addr, 2, c->fcw); return;                               /* fnstcw */
            }
            break;
        }
        switch (sub) {
        case 0: fpush(c, *ST(c, i)); return;                                    /* fld st(i) */
        case 1: { double t = *ST(c, 0); *ST(c, 0) = *ST(c, i); *ST(c, i) = t; return; } /* fxch */
        case 2: return;                                                         /* fnop */
        case 4:
            switch (i) {
            case 0: *ST(c, 0) = -*ST(c, 0); return;
            case 1: *ST(c, 0) = fabs(*ST(c, 0)); return;
            case 4: fcmp(c, *ST(c, 0), 0.0); return;
            case 5: { double v = *ST(c, 0); c->fsw &= ~0x4700;
                if (isnan(v)) c->fsw |= 0x0100; else if (isinf(v)) c->fsw |= 0x0500; else if (v == 0) c->fsw |= 0x4000; else c->fsw |= 0x0400;
                if (signbit(v)) c->fsw |= 0x0200;
                return; }
            }
            break;
        case 5:
            switch (i) {
            case 0: fpush(c, 1.0); return;
            case 1: fpush(c, 3.321928094887362347870319429489390175864); return;
            case 2: fpush(c, 1.442695040888963407359924681001892137); return;
            case 3: fpush(c, 3.141592653589793238462643383279502884); return;
            case 4: fpush(c, 0.301029995663981195213738894724493027); return;
            case 5: fpush(c, 0.693147180559945309417232121458176568); return;
            case 6: fpush(c, 0.0); return;
            }
            break;
        case 6:
            switch (i) {
            case 0: *ST(c, 0) = exp2(*ST(c, 0)) - 1.0; return;                  /* f2xm1 */
            case 1: { double r = *ST(c, 1) * log2(*ST(c, 0)); fpop(c); *ST(c, 0) = r; return; } /* fyl2x */
            case 2: *ST(c, 0) = tan(*ST(c, 0)); fpush(c, 1.0); c->fsw &= ~0x0400; return; /* fptan */
            case 3: { double r = atan2(*ST(c, 1), *ST(c, 0)); fpop(c); *ST(c, 0) = r; return; } /* fpatan */
            case 4: { int e; double m = frexp(*ST(c, 0), &e); *ST(c, 0) = (double)(e - 1); fpush(c, m * 2.0); return; } /* fxtract */
            case 5: break;
            case 6: c->fp_top = (c->fp_top - 1) & 7; return;                    /* fdecstp */
            case 7: c->fp_top = (c->fp_top + 1) & 7; return;                    /* fincstp */
            }
            if (i == 5) { /* fprem1 */
                double a = *ST(c, 0), d = *ST(c, 1); double q = nearbyint(a / d); *ST(c, 0) = a - q * d;
                c->fsw &= ~0x4700; return; }
            break;
        case 7:
            switch (i) {
            case 0: { double a = *ST(c, 0), d = *ST(c, 1); double q = trunc(a / d); *ST(c, 0) = fmod(a, d);   /* fprem */
                uint32_t qi = (uint32_t)fabs(q); c->fsw &= ~0x4700;
                if (qi & 4) c->fsw |= 0x0100;
                if (qi & 2) c->fsw |= 0x4000;
                if (qi & 1) c->fsw |= 0x0200;
                return; }
            case 1: { double r = *ST(c, 1) * log2(*ST(c, 0) + 1.0); fpop(c); *ST(c, 0) = r; return; } /* fyl2xp1 */
            case 2: *ST(c, 0) = sqrt(*ST(c, 0)); return;
            case 3: { double v = *ST(c, 0); *ST(c, 0) = sin(v); fpush(c, cos(v)); c->fsw &= ~0x0400; return; } /* fsincos */
            case 4: *ST(c, 0) = frnd(c, *ST(c, 0)); return;
            case 5: *ST(c, 0) = ldexp(*ST(c, 0), (int)trunc(*ST(c, 1))); return; /* fscale */
            case 6: *ST(c, 0) = sin(*ST(c, 0)); c->fsw &= ~0x0400; return;
            case 7: *ST(c, 0) = cos(*ST(c, 0)); c->fsw &= ~0x0400; return;
            }
            break;
        }
        break;
    case 0xdb:
        if (mem) {
            switch (sub) {
            case 0: fpush(c, fload_int(o.addr, 4)); return;
            case 1: fstore_int(c, o.addr, 4, *ST(c, 0), 1); fpop(c); return;
            case 2: case 3: fstore_int(c, o.addr, 4, *ST(c, 0), 0); if (sub == 3) fpop(c); return;
            case 5: fpush(c, ext2dbl(o.addr)); return;
            case 7: dbl2ext(o.addr, *ST(c, 0)); fpop(c); return;
            }
            break;
        }
        if (sub <= 3) {
            int cf = !!(c->eflags & F_CF), zf = !!(c->eflags & F_ZF), pf = !!(c->eflags & F_PF);
            int t = sub == 0 ? !cf : sub == 1 ? !zf : sub == 2 ? !(cf || zf) : !pf;
            if (t) *ST(c, 0) = *ST(c, i);
            return;
        }
        if (sub == 4 && i == 2) { c->fsw &= 0x7f00; return; }                     /* fnclex */
        if (sub == 4 && i == 3) { c->fcw = 0x37f; c->fsw = 0; c->fp_top = 0; return; } /* fninit */
        if (sub == 5 || sub == 6) { fcomi(c, *ST(c, 0), *ST(c, i)); return; }
        break;
    case 0xdd:
        if (mem) {
            switch (sub) {
            case 0: fpush(c, fload_f64(o.addr)); return;
            case 1: fstore_int(c, o.addr, 8, *ST(c, 0), 1); fpop(c); return;
            case 2: case 3: { double d = *ST(c, 0); uint32_t db[2]; memcpy(db, &d, 8); wr(o.addr, 4, db[0]); wr(o.addr + 4, 4, db[1]); if (sub == 3) fpop(c); return; }
            case 7: wr(o.addr, 2, sw_top(c)); return;
            }
            break;
        }
        switch (sub) {
        case 0: return;                                                         /* ffree */
        case 2: *ST(c, i) = *ST(c, 0); return;
        case 3: *ST(c, i) = *ST(c, 0); fpop(c); return;
        case 4: case 5: fcmp(c, *ST(c, 0), *ST(c, i)); if (sub == 5) fpop(c); return;
        }
        break;
    case 0xdf:
        if (mem) {
            switch (sub) {
            case 0: fpush(c, fload_int(o.addr, 2)); return;
            case 1: fstore_int(c, o.addr, 2, *ST(c, 0), 1); fpop(c); return;
            case 2: case 3: fstore_int(c, o.addr, 2, *ST(c, 0), 0); if (sub == 3) fpop(c); return;
            case 5: fpush(c, fload_int(o.addr, 8)); return;
            case 7: fstore_int(c, o.addr, 8, *ST(c, 0), 0); fpop(c); return;
            }
            break;
        }
        if (sub == 4 && i == 0) { sg(c, EAX, 2, sw_top(c)); return; }             /* fnstsw ax */
        if (sub == 5 || sub == 6) { fcomi(c, *ST(c, 0), *ST(c, i)); fpop(c); return; }
        break;
    }
    x86_stop(c, "unimplemented x87 %02x /%d %s at %08x", opc, sub, mem ? "mem" : "reg", start);
}

int x86_step(x86_cpu *c) {
    if (c->stopped) return 1;
    if (c->lop) fl_flush(c);
    if (c->eip >= HLE_BASE) {
        c->last_eip = c->eip;
        if (!x86_hle) { x86_stop(c, "jump into API space %08x but no handler", c->eip); return 1; }
        int rc = x86_hle(c, (c->eip - HLE_BASE) / 4);
        c->icount++;
        return rc || c->stopped;
    }
    uint32_t start = c->eip;
    c->last_eip = start;
    c->osz = 4; c->seg_fs = 0; c->rep = 0;
    uint8_t opc;
    for (;;) {
        opc = f8(c);
        if (opc == 0x66) c->osz = 2;
        else if (opc == 0x64) c->seg_fs = 1;
        else if (opc == 0xf3 || opc == 0xf2) c->rep = opc;
        else if (opc == 0x2e || opc == 0x3e || opc == 0x26 || opc == 0x36 || opc == 0xf0) ;
        else break;
    }
    c->icount++;
    int sz = c->osz;
    op_t o; int rf;

    if (opc < 0x40 && (opc & 7) < 6 && opc != 0x0f) {
        int op = (opc >> 3) & 7, form = opc & 7;
        switch (form) {
        case 0: case 1: { int s = form ? sz : 1; modrm(c, &o, &rf);
            uint32_t r = alu(c, op, ld(c, &o, s), rg(c, rf, s), s); if (op != 7) st(c, &o, s, r); break; }
        case 2: case 3: { int s = form == 3 ? sz : 1; modrm(c, &o, &rf);
            uint32_t r = alu(c, op, rg(c, rf, s), ld(c, &o, s), s); if (op != 7) sg(c, rf, s, r); break; }
        case 4: { uint32_t r = alu(c, op, c->r[EAX] & 0xff, f8(c), 1); if (op != 7) sg(c, EAX, 1, r); break; }
        case 5: { uint32_t imm = sz == 2 ? f16(c) : f32(c); uint32_t r = alu(c, op, rg(c, EAX, sz), imm, sz); if (op != 7) sg(c, EAX, sz, r); break; }
        }
        return c->stopped;
    }
    switch (opc) {
    case 0x40 ... 0x47: case 0x48 ... 0x4f: { /* inc/dec r */
        int r = opc & 7, dec = opc >= 0x48; uint32_t cf = c->eflags & F_CF;
        sg(c, r, sz, alu(c, dec ? 5 : 0, rg(c, r, sz), 1, sz));
        setf(c, F_CF, cf); break; }
    case 0x50 ... 0x57: x86_push32(c, c->r[opc & 7]); break;
    case 0x58 ... 0x5f: c->r[opc & 7] = x86_pop32(c); break;
    /* segment registers: flat model, so pushes/pops/moves have no effect that matters */
    case 0x06: case 0x0e: case 0x16: case 0x1e: x86_push32(c, 0x23); break;
    case 0x07: case 0x17: case 0x1f: (void)x86_pop32(c); break;
    case 0x8c: { modrm(c, &o, &rf); st(c, &o, o.isreg ? sz : 2, 0x23); break; }
    case 0x8e: { modrm(c, &o, &rf); break; }
    case 0x68: x86_push32(c, f32(c)); break;
    case 0x6a: x86_push32(c, (uint32_t)(int32_t)(int8_t)f8(c)); break;
    case 0x69: case 0x6b: { modrm(c, &o, &rf);
        uint32_t imm = opc == 0x6b ? (uint32_t)(int32_t)(int8_t)f8(c) : f32(c);
        int64_t p = (int64_t)(int32_t)ld(c, &o, 4) * (int32_t)imm;
        sg(c, rf, 4, (uint32_t)p); int ov = p != (int32_t)p; setf(c, F_CF, ov); setf(c, F_OF, ov); break; }
    case 0x70 ... 0x7f: { int8_t d = (int8_t)f8(c); if (cond(c, opc & 15)) c->eip += d; break; }
    case 0x80: case 0x81: case 0x83: { int s = opc == 0x80 ? 1 : sz; int op; modrm(c, &o, &op);
        uint32_t imm = opc == 0x81 ? (s == 2 ? f16(c) : f32(c)) : (uint32_t)(int32_t)(int8_t)f8(c);
        uint32_t r = alu(c, op, ld(c, &o, s), imm, s); if (op != 7) st(c, &o, s, r); break; }
    case 0x84: case 0x85: { int s = opc == 0x84 ? 1 : sz; modrm(c, &o, &rf); alu(c, 4, ld(c, &o, s), rg(c, rf, s), s); break; }
    case 0x86: case 0x87: { int s = opc == 0x86 ? 1 : sz; modrm(c, &o, &rf);
        uint32_t a = ld(c, &o, s), b = rg(c, rf, s); st(c, &o, s, b); sg(c, rf, s, a); break; }
    case 0x88: case 0x89: { int s = opc == 0x88 ? 1 : sz; modrm(c, &o, &rf); st(c, &o, s, rg(c, rf, s)); break; }
    case 0x8a: case 0x8b: { int s = opc == 0x8a ? 1 : sz; modrm(c, &o, &rf); sg(c, rf, s, ld(c, &o, s)); break; }
    case 0x8d: { int seg = c->seg_fs; c->seg_fs = 0; modrm(c, &o, &rf); c->seg_fs = seg; sg(c, rf, sz, o.addr); break; }
    case 0x8f: { modrm(c, &o, &rf); st(c, &o, 4, x86_pop32(c)); break; }
    case 0x90: break;
    case 0x91 ... 0x97: { uint32_t t = c->r[EAX]; c->r[EAX] = c->r[opc & 7]; c->r[opc & 7] = t; break; }
    case 0x98: if (sz == 4) c->r[EAX] = (uint32_t)(int32_t)(int16_t)c->r[EAX]; else sg(c, EAX, 2, (uint32_t)(int32_t)(int8_t)c->r[EAX]); break;
    case 0x99: if (sz == 4) c->r[EDX] = (int32_t)c->r[EAX] < 0 ? 0xffffffffu : 0; else sg(c, EDX, 2, (c->r[EAX] & 0x8000) ? 0xffff : 0); break;
    case 0x9e: { uint32_t ah = (c->r[EAX] >> 8) & 0xd5; c->eflags = (c->eflags & ~0xd5u) | ah | 2; break; } /* sahf */
    case 0x9f: sg(c, 4, 1, (c->eflags & 0xd5) | 2); break; /* lahf */
    case 0x9c: x86_push32(c, c->eflags | 2); break;
    case 0x9d: c->eflags = x86_pop32(c) & 0x8d5; break;
    case 0xa0: case 0xa1: { int s = opc == 0xa0 ? 1 : sz; uint32_t a = f32(c) + (c->seg_fs ? c->fs_base : 0); sg(c, EAX, s, rd(a, s)); break; }
    case 0xa2: case 0xa3: { int s = opc == 0xa2 ? 1 : sz; uint32_t a = f32(c) + (c->seg_fs ? c->fs_base : 0); wr(a, s, rg(c, EAX, s)); break; }
    case 0xa4: case 0xa5: case 0xa6: case 0xa7: case 0xaa: case 0xab: case 0xac: case 0xad: case 0xae: case 0xaf: strop(c, opc); break;
    case 0xa8: alu(c, 4, c->r[EAX] & 0xff, f8(c), 1); break;
    case 0xa9: { uint32_t imm = sz == 2 ? f16(c) : f32(c); alu(c, 4, rg(c, EAX, sz), imm, sz); break; }
    case 0xb0 ... 0xb7: sg(c, opc & 7, 1, f8(c)); break;
    case 0xb8 ... 0xbf: sg(c, opc & 7, sz, sz == 2 ? f16(c) : f32(c)); break;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3: {
        int s = (opc & 1) ? sz : 1; int op; modrm(c, &o, &op);
        uint32_t cnt = opc < 0xd0 ? f8(c) : opc < 0xd2 ? 1 : (c->r[ECX] & 0xff);
        st(c, &o, s, shiftop(c, op, ld(c, &o, s), cnt, s)); break; }
    case 0xc2: { uint32_t n = f16(c); c->eip = x86_pop32(c); c->r[ESP] += n; break; }
    case 0xc3: c->eip = x86_pop32(c); break;
    case 0xc6: case 0xc7: { int s = opc == 0xc6 ? 1 : sz; modrm(c, &o, &rf);
        uint32_t imm = s == 1 ? f8(c) : s == 2 ? f16(c) : f32(c); st(c, &o, s, imm); break; }
    case 0xd8 ... 0xdf: fpu(c, opc, start); break;
    case 0x9b: break; /* fwait */
    case 0x60: { uint32_t t = c->r[ESP]; x86_push32(c, c->r[EAX]); x86_push32(c, c->r[ECX]); x86_push32(c, c->r[EDX]); x86_push32(c, c->r[EBX]);
        x86_push32(c, t); x86_push32(c, c->r[EBP]); x86_push32(c, c->r[ESI]); x86_push32(c, c->r[EDI]); break; }       /* pusha */
    case 0x61: { c->r[EDI] = x86_pop32(c); c->r[ESI] = x86_pop32(c); c->r[EBP] = x86_pop32(c); (void)x86_pop32(c);
        c->r[EBX] = x86_pop32(c); c->r[EDX] = x86_pop32(c); c->r[ECX] = x86_pop32(c); c->r[EAX] = x86_pop32(c); break; } /* popa */
    case 0xc8: { uint32_t size = f16(c); uint32_t level = f8(c) & 31;                                              /* enter */
        x86_push32(c, c->r[EBP]); uint32_t fp = c->r[ESP];
        if (level > 0) { for (uint32_t i = 1; i < level; i++) { c->r[EBP] -= 4; x86_push32(c, rd(c->r[EBP], 4)); } x86_push32(c, fp); }
        c->r[EBP] = fp; c->r[ESP] -= size; break; }
    case 0xe0: case 0xe1: case 0xe2: { int8_t d = (int8_t)f8(c); c->r[ECX]--; int zf = !!(c->eflags & F_ZF);
        int take = c->r[ECX] != 0 && (opc == 0xe2 || (opc == 0xe1 && zf) || (opc == 0xe0 && !zf)); if (take) c->eip += d; break; }
    case 0xe3: { int8_t d = (int8_t)f8(c); if (c->r[ECX] == 0) c->eip += d; break; }
    case 0xd7: sg(c, EAX, 1, rd(c->r[EBX] + (c->r[EAX] & 0xff), 1)); break;                                        /* xlat */
    case 0xc9: c->r[ESP] = c->r[EBP]; c->r[EBP] = x86_pop32(c); break;
    case 0xcc: x86_stop(c, "int3 at %08x", start); break;
    case 0xe8: { uint32_t d = f32(c); x86_push32(c, c->eip); c->eip += d; break; }
    case 0xe9: { uint32_t d = f32(c); c->eip += d; break; }
    case 0xeb: { int8_t d = (int8_t)f8(c); c->eip += d; break; }
    case 0xf5: c->eflags ^= F_CF; break;
    case 0xf8: c->eflags &= ~F_CF; break;
    case 0xf9: c->eflags |= F_CF; break;
    case 0xfc: c->eflags &= ~F_DF; break;
    case 0xfd: c->eflags |= F_DF; break;
    case 0xf6: group3(c, 1, start); break;
    case 0xf7: group3(c, sz, start); break;
    case 0xfe: { int sub; modrm(c, &o, &sub); uint32_t cf = c->eflags & F_CF;
        if (sub > 1) { x86_stop(c, "bad opcode fe /%d at %08x", sub, start); break; }
        st(c, &o, 1, alu(c, sub ? 5 : 0, ld(c, &o, 1), 1, 1)); setf(c, F_CF, cf); break; }
    case 0xff: { int sub; modrm(c, &o, &sub);
        switch (sub) {
        case 0: case 1: { uint32_t cf = c->eflags & F_CF; st(c, &o, sz, alu(c, sub ? 5 : 0, ld(c, &o, sz), 1, sz)); setf(c, F_CF, cf); break; }
        case 2: { uint32_t t = ld(c, &o, 4); x86_push32(c, c->eip); c->eip = t; break; }
        case 4: c->eip = ld(c, &o, 4); break;
        case 6: x86_push32(c, ld(c, &o, 4)); break;
        default: x86_stop(c, "unimplemented ff /%d at %08x", sub, start); }
        break; }
    case 0x0f: {
        uint8_t o2 = f8(c);
        if (o2 >= 0x80 && o2 <= 0x8f) { uint32_t d = f32(c); if (cond(c, o2 & 15)) c->eip += d; }
        else if (o2 >= 0x90 && o2 <= 0x9f) { modrm(c, &o, &rf); st(c, &o, 1, cond(c, o2 & 15)); }
        else if (o2 >= 0x40 && o2 <= 0x4f) { modrm(c, &o, &rf); uint32_t v = ld(c, &o, sz); if (cond(c, o2 & 15)) sg(c, rf, sz, v); }
        else if (o2 == 0xaf) { modrm(c, &o, &rf); int64_t p = (int64_t)(int32_t)sext(rg(c, rf, sz), sz) * (int32_t)sext(ld(c, &o, sz), sz);
            sg(c, rf, sz, (uint32_t)p); int ov = sz == 4 ? p != (int32_t)p : p != (int16_t)p; setf(c, F_CF, ov); setf(c, F_OF, ov); }
        else if (o2 == 0xb6 || o2 == 0xb7) { modrm(c, &o, &rf); sg(c, rf, sz, ld(c, &o, o2 == 0xb6 ? 1 : 2)); }
        else if (o2 == 0xbe || o2 == 0xbf) { int s = o2 == 0xbe ? 1 : 2; modrm(c, &o, &rf); sg(c, rf, sz, sext(ld(c, &o, s), s)); }
        else if (o2 >= 0xc8 && o2 <= 0xcf) { uint32_t v = c->r[o2 & 7]; c->r[o2 & 7] = __builtin_bswap32(v); }          /* bswap */
        else if (o2 == 0xa3 || o2 == 0xab || o2 == 0xb3 || o2 == 0xbb || o2 == 0xba) {                               /* bt / bts / btr / btc */
            int kind, regf2; uint32_t bit;
            modrm(c, &o, &regf2);
            if (o2 == 0xba) { kind = regf2 & 3; bit = f8(c); }
            else { kind = o2 == 0xa3 ? 0 : o2 == 0xab ? 1 : o2 == 0xb3 ? 2 : 3; bit = rg(c, regf2, sz);
                   if (!o.isreg) o.addr += (uint32_t)((int32_t)bit >> 5) * 4; }
            if (o2 == 0xba && (regf2 < 4)) { x86_stop(c, "bad 0f ba /%d at %08x", regf2, start); return 1; }
            uint32_t bits = sz * 8; bit &= bits - 1;
            uint32_t v = ld(c, &o, sz); setf(c, F_CF, (v >> bit) & 1);
            if (kind == 1) st(c, &o, sz, v | (1u << bit)); else if (kind == 2) st(c, &o, sz, v & ~(1u << bit)); else if (kind == 3) st(c, &o, sz, v ^ (1u << bit)); }
        else if (o2 == 0xbc || o2 == 0xbd) { modrm(c, &o, &rf); uint32_t v = ld(c, &o, sz) & szmask(sz);
            if (!v) setf(c, F_ZF, 1); else { setf(c, F_ZF, 0); sg(c, rf, sz, o2 == 0xbc ? (uint32_t)__builtin_ctz(v) : (uint32_t)(31 - __builtin_clz(v))); } }
        else if (o2 == 0xa4 || o2 == 0xa5 || o2 == 0xac || o2 == 0xad) {                                             /* shld / shrd */
            modrm(c, &o, &rf); uint32_t cnt = (o2 == 0xa4 || o2 == 0xac) ? f8(c) : (c->r[ECX] & 0xff); cnt &= 31;
            if (sz != 4) { x86_stop(c, "16-bit shld/shrd at %08x", start); return 1; }
            if (cnt) { uint32_t d = ld(c, &o, 4), sr = c->r[rf], r;
                if (o2 == 0xa4 || o2 == 0xa5) { r = (d << cnt) | (sr >> (32 - cnt)); setf(c, F_CF, (d >> (32 - cnt)) & 1); }
                else { r = (d >> cnt) | (sr << (32 - cnt)); setf(c, F_CF, (d >> (cnt - 1)) & 1); }
                st(c, &o, 4, r); szp(c, r, 4); } }
        else if (o2 == 0xc0 || o2 == 0xc1) { int s2 = o2 == 0xc0 ? 1 : sz; modrm(c, &o, &rf);                           /* xadd */
            uint32_t d = ld(c, &o, s2), sr = rg(c, rf, s2); uint32_t r = alu(c, 0, d, sr, s2); sg(c, rf, s2, d); st(c, &o, s2, r); }
        else if (o2 == 0xb0 || o2 == 0xb1) { int s2 = o2 == 0xb0 ? 1 : sz; modrm(c, &o, &rf);                           /* cmpxchg */
            uint32_t d = ld(c, &o, s2); alu(c, 7, rg(c, EAX, s2), d, s2);
            if (c->eflags & F_ZF) st(c, &o, s2, rg(c, rf, s2)); else sg(c, EAX, s2, d); }
        else if (o2 == 0x31) { uint64_t t = c->icount * 5; c->r[EAX] = (uint32_t)t; c->r[EDX] = (uint32_t)(t >> 32); }  /* rdtsc */
        else if (o2 == 0xa2) {                                                                                       /* cpuid: a plain Pentium, no MMX */
            if (c->r[EAX] == 0) { c->r[EAX] = 1; c->r[EBX] = 0x756e6547; c->r[EDX] = 0x49656e69; c->r[ECX] = 0x6c65746e; }
            else { c->r[EAX] = 0x0521; c->r[EBX] = 0; c->r[ECX] = 0; c->r[EDX] = 0x1; } }
        else if (o2 == 0x1f) { modrm(c, &o, &rf); }
        else if (o2 == 0xa0 || o2 == 0xa8) x86_push32(c, 0x3b);       /* push fs / gs */
        else if (o2 == 0xa1 || o2 == 0xa9) (void)x86_pop32(c);        /* pop fs / gs */
        else x86_stop(c, "unimplemented opcode 0f %02x at %08x", o2, start);
        break; }
    default:
        x86_stop(c, "unimplemented opcode %02x at %08x", opc, start);
    }
    return c->stopped;
}

#include "x86_fast.inc"
