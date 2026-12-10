/* Tiny test: load a PE and print where things landed. No game data is stored in the repo. */
#include "pe_loader.h"
#include <stdio.h>
#include <stdint.h>
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s GAME.EXE\n", argv[0]); return 2; }
    mxt_pe_info in;
    int rc = mxt_pe_load(argv[1], &in);
    if (rc) { fprintf(stderr, "load failed: %s\n", mxt_pe_strerror(rc)); return 1; }
    printf("loaded at 0x%08x, size 0x%x, %d sections\n", in.image_base, in.image_size, in.nsections);
    printf("entry 0x%08x\n", in.entry_va);
    const uint8_t *e = (const uint8_t *)(uintptr_t)in.entry_va;
    printf("bytes at entry: %02x %02x %02x %02x %02x %02x %02x\n", e[0],e[1],e[2],e[3],e[4],e[5],e[6]);
    const uint8_t *w = (const uint8_t *)(uintptr_t)0x452400;
    printf("bytes at WinMain 0x452400: %02x %02x %02x (expect 55 89 e5)\n", w[0], w[1], w[2]);
    return 0;
}
