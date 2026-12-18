/* x86.h - small 32-bit x86 interpreter. Guest addresses == host addresses
 * (the PE image is mapped at its preferred base, see pe_loader.c). */
#ifndef MXT_X86_H
#define MXT_X86_H
#include <stdint.h>

#define HLE_BASE 0xF0000000u  /* fake addresses that stand in for imported APIs */

enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
enum { F_CF = 0x1, F_PF = 0x4, F_AF = 0x10, F_ZF = 0x40, F_SF = 0x80,
       F_DF = 0x400, F_OF = 0x800 };

typedef struct x86_cpu {
    uint32_t r[10];            /* r[8] stays 0 ("no register" in addressing), r[9] scratch */
    uint32_t eip, eflags, fs_base;
    /* x87 FPU (stack registers kept as double) */
    double st[8];
    int fp_top;
    uint16_t fcw, fsw;
    uint64_t icount;
    /* lazy flags (fast path): lop==0 means eflags is up to date */
    uint32_t lop, la, lb, lres, lcf;
    int yield;                 /* set by an API handler to make x86_run() return */
    int stopped;               /* nonzero = stop requested */
    char stop_reason[160];
    /* decode state for the instruction being run */
    int osz, seg_fs, rep;
    uint32_t last_eip;         /* address of the instruction that started last (exact fault site for the crash report) */
} x86_cpu;

typedef int (*x86_hle_fn)(x86_cpu *c, uint32_t index); /* return 0 = continue */
extern x86_hle_fn x86_hle;

void x86_stop(x86_cpu *c, const char *fmt, ...);
int  x86_step(x86_cpu *c);
void x86_run(x86_cpu *c, uint64_t budget);   /* fast path: runs up to `budget` instructions */
void x86_flush_flags(x86_cpu *c);
extern int mxt_new_regions;        /* 0 = file mxt_regions_off: the v54 regions (everything after the four mapper loops) are not installed */
extern int x86_hooks_verify;       /* 1 = verify every region hook against the reference interpreter (file mxt_hooks_verify) */
void x86_regions_report(void);
void x86_region_reset(void);
int x86_region_entries(const char *name, uint32_t *out, int max);
int x86_region_stats(const char *name, uint32_t *calls, uint32_t *ok, uint32_t *mism, uint32_t *skipped);
extern int mxt_trace_draw;   /* 1 while a profile window runs: log every distinct 2D draw call */
void mxt_draw_clear(void);
void mxt_draw_report(void);
extern int mxt_trace;       /* 1 = log text-layout calls (mxt_trace_on exists in the game folder) */
extern int mxt_new_hooks;   /* 0 = leave the race hooks (texture block, slot scan) off: create mxt_hooks_off in the game folder */
extern uint64_t x86_slow_hist[768];   /* how often each opcode took the slow (reference) path: [op], [256+op] = 0f op, [512+op] = 66-prefixed op */
void x86_icache_invalidate(uint32_t addr, uint32_t len);   /* call if game code was modified */                    /* 0 = ok, nonzero = stopped */
uint32_t x86_pop32(x86_cpu *c);
void x86_push32(x86_cpu *c, uint32_t v);
#endif
