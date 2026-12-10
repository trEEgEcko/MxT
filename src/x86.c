#include "x86.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

x86_hle_fn x86_hle;

static inline uint32_t rd(uint32_t a, int sz) { uint32_t v = 0; memcpy(&v, (void *)(uintptr_t)a, sz); return v; }
static inline void wr(uint32_t a, int sz, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, sz); }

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
    case 1: res = a | b; setf(c, F_CF, 0); setf(c, F_OF, 0); break;
    case 4: res = a & b; setf(c, F_CF, 0); setf(c, F_OF, 0); break;
    default: res = a ^ b; setf(c, F_CF, 0); setf(c, F_OF, 0); break; /* 6 xor */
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
static uint32_t sext(uint32_t v, int sz) { return sz == 1 ? (uint32_t)(int32_t)(int8_t)v : sz == 2 ? (uint32_t)(int32_t)(int16_t)v : v; }

static uint32_t shiftop(x86_cpu *c, int op, uint32_t v, uint32_t cnt, int sz) {
    uint32_t m = szmask(sz), bits = sz * 8, res;
    v &= m; cnt &= 31;
    if (!cnt) return v;
    switch (op) {
    case 0: { uint32_t k = cnt % bits; res = k ? ((v << k) | (v >> (bits - k))) & m : v; setf(c, F_CF, res & 1); return res; }
    case 1: { uint32_t k = cnt % bits; res = k ? ((v >> k) | (v << (bits - k))) & m : v; setf(c, F_CF, res >> (bits - 1)); return res; }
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

int x86_step(x86_cpu *c) {
    if (c->stopped) return 1;
    if (c->eip >= HLE_BASE) {
        if (!x86_hle) { x86_stop(c, "jump into API space %08x but no handler", c->eip); return 1; }
        int rc = x86_hle(c, (c->eip - HLE_BASE) / 4);
        c->icount++;
        return rc || c->stopped;
    }
    uint32_t start = c->eip;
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
