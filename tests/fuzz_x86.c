/* fuzz_x86: run random instruction sequences on the reference interpreter (x86_step) and on the
 * pre-decoded fast path (x86_run) and compare registers, flags and memory.
 * build: cc -O2 -Isrc -o fuzz_x86 tests/fuzz_x86.c src/x86.c -lm      run: ./fuzz_x86 [programs] [seed] */
#define _GNU_SOURCE
#include "x86.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CODE 0x411000u
#define DATA 0x3100000u
#define STK_LO 0x2ffe00u
#define STK_TOP 0x2fff00u

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }
static uint32_t pick(uint32_t n) { return rnd() % n; }
static uint32_t rval(void) {
    static const uint32_t sp[] = {0, 1, 0xffffffffu, 0x80000000u, 0x7fffffffu, 0x80u, 0xffu, 0x8000u, 0xffffu, 0x7fffu, 0x100u, 2, 31, 32};
    return pick(3) == 0 ? sp[pick(14)] : rnd() ^ (rnd() << 16);
}
static const int DST[] = {0, 1, 2, 5, 7};          /* eax ecx edx ebp edi (never ebx/esi/esp) */
static const int DST8[] = {0, 1, 2, 4, 5, 6};      /* al cl dl ah ch dh */
static int dst(void) { return DST[pick(5)]; }
static int dst8(void) { return DST8[pick(6)]; }
static int anyreg(void) { return pick(8); }

static uint8_t *w;
static void b1(uint32_t v) { *w++ = (uint8_t)v; }
static void b4(uint32_t v) { memcpy(w, &v, 4); w += 4; }
/* memory operand [ebx + disp] or [ebx + esi*scale + disp]; reg field = r */
static void mem(int r) {
    int sib = pick(2), big = pick(2);
    if (sib) { b1((big ? 0x84 : 0x44) | (r << 3)); b1((pick(4) << 6) | (6 << 3) | 3); }
    else b1((big ? 0x83 : 0x43) | (r << 3));
    if (big) b4(pick(0xe00)); else b1(pick(0x70));
}
static void gen_one(void) {
    uint32_t k = pick(78), op = pick(8), r;
    switch (k) {
    case 0: case 1: case 2: b1((op << 3) | 1); b1(0xC0 | (anyreg() << 3) | dst()); break;                 /* alu r/m32(reg), r32 */
    case 3: case 4: case 5: b1((op << 3) | 3); b1(0xC0 | (dst() << 3) | anyreg()); break;                 /* alu r32, r/m32(reg) */
    case 6: case 7: b1((op << 3) | 3); mem(dst()); break;                                                /* alu r32, [m] */
    case 8: case 9: b1((op << 3) | 1); mem(anyreg()); break;                                             /* alu [m], r32 */
    case 10: case 11: b1(0x83); b1(0xC0 | (op << 3) | dst()); b1(rnd()); break;                          /* alu r32, imm8 */
    case 12: b1(0x81); b1(0xC0 | (op << 3) | dst()); b4(rval()); break;                                  /* alu r32, imm32 */
    case 13: b1(0x83); mem(op); b1(rnd()); break;                                                        /* alu [m], imm8 */
    case 14: b1(0x81); mem(op); b4(rval()); break;                                                       /* alu [m], imm32 */
    case 15: b1(0x05 + (op << 3)); b4(rval()); break;                                                    /* alu eax, imm32 */
    case 16: b1(0x85); b1(0xC0 | (anyreg() << 3) | anyreg()); break;                                    /* test r,r */
    case 17: b1(0xa9); b4(rval()); break;                                                                /* test eax, imm32 */
    case 18: b1(0xf7); b1(0xC0 | dst()); b4(rval()); break;                                              /* test r, imm32 */
    case 19: b1(0x89); b1(0xC0 | (anyreg() << 3) | dst()); break;                                        /* mov r, r */
    case 20: b1(0x8b); mem(dst()); break;                                                                /* mov r, [m] */
    case 21: b1(0x89); mem(anyreg()); break;                                                             /* mov [m], r */
    case 22: b1(0xb8 + dst()); b4(rval()); break;                                                        /* mov r, imm */
    case 23: b1(0xc7); mem(0); b4(rval()); break;                                                        /* mov [m], imm */
    case 24: b1(0x88); b1(0xC0 | (anyreg() << 3) | dst8()); break;                                       /* mov r8, r8 */
    case 25: b1(0x8a); mem(dst8()); break;                                                               /* mov r8, [m] */
    case 26: b1(0x88); mem(anyreg()); break;                                                             /* mov [m], r8 */
    case 27: b1(0xb0 + dst8()); b1(rnd()); break;                                                        /* mov r8, imm8 */
    case 28: b1(0xc6); mem(0); b1(rnd()); break;                                                         /* mov [m8], imm8 */
    case 29: b1(0x8d); mem(dst()); break;                                                                /* lea */
    case 30: case 31: b1(0x40 + dst()); break;                                                           /* inc */
    case 32: case 33: b1(0x48 + dst()); break;                                                           /* dec */
    case 34: b1(0xf7); b1(0xC0 | (3 << 3) | dst()); break;                                               /* neg */
    case 35: b1(0xf7); b1(0xC0 | (2 << 3) | dst()); break;                                               /* not */
    case 36: case 37: b1(0xc1); b1(0xC0 | (op << 3) | dst()); b1(pick(40)); break;                        /* shift imm8 */
    case 38: b1(0xd1); b1(0xC0 | (op << 3) | dst()); break;                                              /* shift 1 */
    case 39: b1(0xd3); b1(0xC0 | (op << 3) | dst()); break;                                              /* shift cl */
    case 40: b1(0xc1); mem(op); b1(pick(40)); break;                                                     /* shift [m], imm */
    case 41: b1(0x0f); b1(0xb6); b1(0xC0 | (dst() << 3) | anyreg()); break;                              /* movzx r, r8 */
    case 42: b1(0x0f); b1(0xb6); mem(dst()); break;                                                      /* movzx r, [m8] */
    case 43: b1(0x0f); b1(0xb7); b1(0xC0 | (dst() << 3) | anyreg()); break;                              /* movzx r, r16 */
    case 44: b1(0x0f); b1(0xbe); b1(0xC0 | (dst() << 3) | anyreg()); break;                              /* movsx r, r8 */
    case 45: b1(0x0f); b1(0xbf); mem(dst()); break;                                                      /* movsx r, [m16] */
    case 46: b1(0x0f); b1(0x90 + pick(16)); b1(0xC0 | dst8()); break;                                    /* setcc r8 */
    case 47: b1(0x0f); b1(0x90 + pick(16)); mem(0); break;                                               /* setcc [m8] */
    case 48: b1(0x0f); b1(0x40 + pick(16)); b1(0xC0 | (dst() << 3) | anyreg()); break;                   /* cmovcc */
    case 49: b1(0x0f); b1(0xaf); b1(0xC0 | (dst() << 3) | anyreg()); break;                              /* imul r, r */
    case 50: b1(0x6b); b1(0xC0 | (dst() << 3) | anyreg()); b1(rnd()); break;                             /* imul r, r, imm8 */
    case 51: b1(0x69); mem(dst()); b4(rval()); break;                                                    /* imul r, [m], imm32 */
    case 52: b1(0x70 + pick(16)); b1(1); b1(0x40 + dst()); break;                                        /* jcc +1 ; inc r */
    case 53: b1(0x0f); b1(0x80 + pick(16)); b4(1); b1(0x48 + dst()); break;                              /* jcc rel32 +1 ; dec r */
    case 54: b1(0x50 + anyreg()); b1(0x58 + dst()); break;                                               /* push r ; pop r */
    case 55: b1(0x68); b4(rval()); b1(0x58 + dst()); break;                                              /* push imm ; pop */
    case 56: b1(0xe8); b4(0); b1(0x58 + dst()); break;                                                   /* call +0 ; pop */
    case 57: b1(0x9c); b1(0x58 + dst()); break;                                                          /* pushfd ; pop r */
    case 58: b1(pick(2) ? 0x9e : 0x9f); break;                                                           /* sahf / lahf */
    case 59: { static const uint8_t fl[3] = {0xf5, 0xf8, 0xf9}; b1(fl[pick(3)]); break; }                    /* cmc, clc, stc */
    case 60: b1(0x66); b1((op << 3) | 1); b1(0xC0 | (anyreg() << 3) | dst()); break;                    /* 16-bit alu (slow path) */
    case 61: b1((op << 3) | 0); b1(0xC0 | (anyreg() << 3) | dst8()); break;                              /* 8-bit alu (slow path) */
    case 62: b1(0x80); b1(0xC0 | (op << 3) | dst8()); b1(rnd()); break;                                  /* 8-bit alu imm */
    case 63: b1(0x0f); b1(0xc8 + dst()); break;                                                          /* bswap (slow path) */
    case 64: case 65: b1((op << 3) | 0); mem(anyreg()); break;                                           /* alu [m8], r8 */
    case 66: case 67: b1((op << 3) | 2); mem(dst8()); break;                                             /* alu r8, [m8] */
    case 68: case 69: b1((op << 3) | 4); b1(rnd()); break;                                               /* alu al, imm8 */
    case 70: b1(0x80); mem(op); b1(rnd()); break;                                                        /* alu [m8], imm8 */
    case 71: b1(0x84); b1(0xC0 | (anyreg() << 3) | dst8()); break;                                       /* test r8, r8 */
    case 72: b1(0x84); mem(anyreg()); break;                                                             /* test [m8], r8 */
    case 73: b1(0xa8); b1(rnd()); break;                                                                 /* test al, imm8 */
    case 74: b1(0xfe); b1(0xC0 | (pick(2) << 3) | dst8()); break;                                        /* inc/dec r8 */
    case 75: b1(0xfe); mem(pick(2)); break;                                                              /* inc/dec [m8] */
    case 76: b1(0xff); mem(pick(2)); break;                                                              /* inc/dec [m32] */
    default: b1(0xff); b1(0xC0 | (pick(2) << 3) | dst()); break;                                         /* inc/dec r32 (ff form) */
    }
    (void)r;
}

static void setup_cpu(x86_cpu *c) {
    memset(c, 0, sizeof *c);
    c->eip = CODE; c->fcw = 0x37f;
    for (int i = 0; i < 8; i++) c->r[i] = rval();
    c->r[EBX] = DATA; c->r[ESI] = 4; c->r[ESP] = STK_TOP;
    c->eflags = 2 | (rnd() & (F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF));
}
static const uint32_t FMASK = F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF | F_DF;   /* every flag we model */

int main(int argc, char **argv) {
    long n = argc > 1 ? atol(argv[1]) : 200000; if (argc > 2) rs ^= strtoull(argv[2], 0, 0) * 0x9E3779B97F4A7C15ull;
    uint8_t *code = mmap((void *)(uintptr_t)(CODE & ~0xfffu), 0x2000, 7, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    uint8_t *data = mmap((void *)DATA, 0x2000, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    uint8_t *stk = mmap((void *)0x2f0000, 0x20000, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (code == MAP_FAILED || data == MAP_FAILED || stk == MAP_FAILED) { perror("mmap"); return 2; }
    static uint8_t data0[0x2000], stk0[0x200], dataR[0x2000], stkR[0x200];
    long bad = 0;
    for (long it = 0; it < n; it++) {
        w = (uint8_t *)(uintptr_t)CODE; int cnt = 8 + pick(40);
        for (int i = 0; i < cnt; i++) gen_one();
        b1(0xcc);
        uint32_t len = (uint32_t)(w - (uint8_t *)(uintptr_t)CODE);
        x86_icache_invalidate(CODE, len + 16);
        for (int i = 0; i < 0x2000; i++) data0[i] = (uint8_t)rnd();
        for (int i = 0; i < 0x200; i++) stk0[i] = (uint8_t)rnd();
        x86_cpu base; setup_cpu(&base);
        memcpy(data, data0, 0x2000); memcpy((void *)STK_LO, stk0, 0x200);
        x86_cpu a = base; for (int s = 0; s < 4000 && !a.stopped; s++) x86_step(&a);
        x86_flush_flags(&a);
        memcpy(dataR, data, 0x2000); memcpy(stkR, (void *)STK_LO, 0x200);
        memcpy(data, data0, 0x2000); memcpy((void *)STK_LO, stk0, 0x200);
        x86_cpu b = base; x86_run(&b, 4000);
        x86_flush_flags(&b);
        int diff = 0;
        for (int i = 0; i < 8; i++) if (a.r[i] != b.r[i]) { diff = 1; printf("reg %d: ref %08x fast %08x\n", i, a.r[i], b.r[i]); }
        if (a.eip != b.eip) { diff = 1; printf("eip: ref %08x fast %08x\n", a.eip, b.eip); }
        if ((a.eflags & FMASK) != (b.eflags & FMASK)) { diff = 1; printf("eflags: ref %08x fast %08x\n", a.eflags & FMASK, b.eflags & FMASK); }
        if (memcmp(dataR, data, 0x2000)) { diff = 1; printf("data memory differs\n"); }
        if (memcmp(stkR, (void *)STK_LO, 0x200)) { diff = 1; printf("stack memory differs\n"); }
        if (a.stopped != b.stopped || a.icount != b.icount) { diff = 1; printf("stopped/icount: ref %d/%llu fast %d/%llu (%s | %s)\n", a.stopped, (unsigned long long)a.icount, b.stopped, (unsigned long long)b.icount, a.stop_reason, b.stop_reason); }
        if (diff) {
            printf("MISMATCH in program %ld, code:", it);
            for (uint32_t i = 0; i < len; i++) printf(" %02x", ((uint8_t *)(uintptr_t)CODE)[i]);
            printf("\ninitial regs:"); for (int i = 0; i < 8; i++) printf(" %08x", base.r[i]); printf(" eflags %08x\n", base.eflags);
            if (++bad >= 3) break;
        }
    }
    printf("%ld programs, %ld mismatches\n", n, bad);
    return bad != 0;
}
