/* pe_loader.h - map a 32-bit PE image at its preferred base address.
 * Code only. Game files are supplied by the user at run time. */
#ifndef MXT_PE_LOADER_H
#define MXT_PE_LOADER_H
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t image_base;   /* preferred base, e.g. 0x400000 */
    uint32_t entry_va;     /* entry point as a virtual address */
    uint32_t image_size;   /* bytes mapped, from base */
    uint32_t import_dir_va;/* VA of import directory (0 if none) */
    uint32_t rsrc_va;      /* VA of resource directory (0 if none) */
    int      nsections;
} mxt_pe_info;

/* Returns 0 on success, negative on error (see pe_loader.c).
 * Maps at info->image_base exactly (MAP_FIXED_NOREPLACE). */
int mxt_pe_load(const char *path, mxt_pe_info *info);
const char *mxt_pe_strerror(int err);
#endif
