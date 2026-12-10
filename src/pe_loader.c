#define _GNU_SOURCE
#include "pe_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

enum { E_OK = 0, E_OPEN = -1, E_READ = -2, E_NOT_PE = -3, E_NOT_PE32 = -4,
       E_MMAP = -5, E_BOUNDS = -6 };

static uint16_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t rd32(const uint8_t *p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

const char *mxt_pe_strerror(int e) {
    switch (e) {
    case E_OK: return "ok";
    case E_OPEN: return "cannot open file";
    case E_READ: return "cannot read file";
    case E_NOT_PE: return "not a PE file";
    case E_NOT_PE32: return "not a 32-bit PE (PE32)";
    case E_MMAP: return "cannot map memory at the image base";
    case E_BOUNDS: return "section is outside the file";
    }
    return "unknown error";
}

int mxt_pe_load(const char *path, mxt_pe_info *info) {
    FILE *f = fopen(path, "rb");
    if (!f) return E_OPEN;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc(fsz);
    if (!file || fread(file, 1, fsz, f) != (size_t)fsz) { fclose(f); free(file); return E_READ; }
    fclose(f);

    int rc = E_NOT_PE;
    if (fsz < 0x40 || file[0] != 'M' || file[1] != 'Z') goto out;
    uint32_t pe = rd32(file + 0x3C);
    if (pe + 24 > (uint32_t)fsz || memcmp(file + pe, "PE\0\0", 4) != 0) goto out;
    rc = E_NOT_PE32;
    uint16_t nsec = rd16(file + pe + 6), optsz = rd16(file + pe + 20);
    const uint8_t *opt = file + pe + 24;
    if (rd16(opt) != 0x10B) goto out;

    uint32_t base = rd32(opt + 28);
    uint32_t size_of_image = rd32(opt + 56);
    info->image_base = base;
    info->entry_va = base + rd32(opt + 16);
    info->import_dir_va = rd32(opt + 104) ? base + rd32(opt + 104) : 0;
    info->rsrc_va = rd32(opt + 112) ? base + rd32(opt + 112) : 0;
    info->nsections = nsec;

    /* reserve the whole image, zero-filled (this also gives us .bss for free) */
    size_t map_sz = (size_of_image + 0xFFF) & ~0xFFFu;
    void *m = mmap((void *)(uintptr_t)base, map_sz, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (m == MAP_FAILED || (uintptr_t)m != base) { rc = E_MMAP; goto out; }
    info->image_size = (uint32_t)map_sz;

    /* headers, then each section's raw bytes */
    memcpy(m, file, 0x400 < fsz ? 0x400 : fsz);
    const uint8_t *sh = opt + optsz;
    for (int i = 0; i < nsec; i++, sh += 40) {
        uint32_t va = rd32(sh + 12), rsz = rd32(sh + 16), rptr = rd32(sh + 20);
        uint32_t chars = rd32(sh + 36);
        if (chars & 0x80) continue;          /* uninitialised data: stays zero */
        if (rptr == 0 || rsz == 0) continue;
        if ((uint64_t)rptr + rsz > (uint64_t)fsz || va + rsz > map_sz) { rc = E_BOUNDS; goto out; }
        memcpy((uint8_t *)m + va, file + rptr, rsz);
    }
    rc = E_OK;
out:
    free(file);
    return rc;
}
