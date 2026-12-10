/* hle.h - host replacements for the Win32 / DirectX APIs the game imports. */
#ifndef MXT_HLE_H
#define MXT_HLE_H
#include "x86.h"
#include "pe_loader.h"
int  mxt_hle_init(const mxt_pe_info *info);   /* patches the IAT with fake addresses */
int  mxt_hle_call(x86_cpu *c, uint32_t index);
const char *mxt_hle_name(uint32_t index);
extern int mxt_hle_trace;
void mxt_set_game_dir(const char *dir);   /* folder holding the user's game files */
#endif
