/* manxtt_host - placeholder entry point.
 * Real work (loader, runtime, shims) is added step by step; see docs/ARCHITECTURE.md.
 * This file contains no original game code or data. */
#include <stdio.h>
#include <string.h>

#define SUPPORTED_SIZE_MANXTT 590336L

int main(int argc, char **argv) {
    const char *exe = NULL;
    for (int i = 1; i < argc - 1; i++)
        if (strcmp(argv[i], "--exe") == 0) exe = argv[i + 1];

    printf("manxtt_host (early skeleton)\n");
    if (!exe) {
        printf("usage: manxtt_host --exe /path/to/your/MANXTT.EXE\n");
        return 2;
    }
    FILE *f = fopen(exe, "rb");
    if (!f) { printf("cannot open %s\n", exe); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    printf("size: %ld bytes (%s)\n", size,
           size == SUPPORTED_SIZE_MANXTT ? "matches supported MANXTT.EXE" : "NOT a supported size");
    printf("full SHA-256 check: run tools/verify_exe.py (native check is a TODO)\n");
    return size == SUPPORTED_SIZE_MANXTT ? 0 : 1;
}
