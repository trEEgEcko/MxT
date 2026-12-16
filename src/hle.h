/* hle.h - host replacements for the Win32 / DirectX APIs the game imports. */
#ifndef MXT_HLE_H
#define MXT_HLE_H
#include "x86.h"
#include "pe_loader.h"
int  mxt_hle_init(const mxt_pe_info *info);   /* patches the IAT with fake addresses */
int  mxt_hle_call(x86_cpu *c, uint32_t index);
const char *mxt_hle_name(uint32_t index);
extern int mxt_hle_trace;
/* helpers shared with com.c */
uint32_t mxt_galloc(uint32_t n);                 /* 0 = guest heap exhausted (logged) */
uint32_t mxt_galloc_try(uint32_t n);              /* like mxt_galloc but silent when it fails (caller will retry / report) */
void mxt_heap_pressure_hook(void (*fn)(void));    /* fn() is called when an allocation would fail: release dead objects there */
void mxt_gfree_block(uint32_t addr, uint32_t n);  /* return a block from mxt_galloc to the free list */
void mxt_heap_stats(uint32_t *used_kb, uint32_t *free_kb, uint32_t *total_kb);
void mxt_hle_recent(char *out, int n);             /* names of the last few API/COM calls, newest first */
void mxt_com_counts(int *surfaces, int *soundbufs); /* live COM surface / sound buffer slots (diagnostics) */
int  mxt_hle_register(const char *dll, const char *name, int nargs_incl_this);
int  mxt_com_call(x86_cpu *c, const char *name, int nargs);
uint32_t mxt_com_new_dd(void);
uint32_t mxt_com_new_di(void);
uint32_t mxt_com_new_ds(void);
typedef int (*mxt_cont_fn)(x86_cpu *c, uint32_t state, uint32_t result);
/* Call a guest (game) function from inside an API handler. When it returns, k(c, state, eax) runs. */
int mxt_call_guest(x86_cpu *c, uint32_t fn, int nargs, const uint32_t *args, mxt_cont_fn k, uint32_t state);
extern uint32_t mxt_frames;
extern uint32_t mxt_st_blt, mxt_st_lock, mxt_st_flip;
extern int mxt_audio_off;                 /* 1 = silence (file mxt_sound_off) */
uint32_t mxt_disp_bpp_now(void);
extern const uint64_t *mxt_vclock_icount;   /* if set, the game clock is derived from this instruction counter (deterministic runs) */
uint32_t mxt_primary_hash(void);          /* FNV-1a hash of the visible picture (pixels + palette) */
extern uint8_t mxt_mouse_btn[4];   /* DirectInput mouse buttons (index 0 = left) */
void mxt_mouse_push(int dx, int dy);  /* queue one relative mouse move (handed to the game on its next poll) */
extern uint8_t mxt_keys[256];   /* DirectInput keyboard state: 0x80 = key down (index = DIK scancode) */
int mxt_dump_primary(const char *path);   /* write the current screen as a .bmp; 0 = ok */   /* number of frames the game has presented */
int mxt_strip_probe(uint32_t x0, int clear);   /* wide builds: sampled count of non-zero pixels right of x0 (optionally clears them) */
int mxt_get_frame_argb(uint32_t *out, uint32_t *w, uint32_t *h);   /* current screen as 0xAARRGGBB pixels (for a host window); 0 = ok */
void mxt_set_game_dir(const char *dir);   /* folder holding the user's game files */
#endif
