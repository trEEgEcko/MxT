/* crash_test: run a synthetic PE through the real host thread and report why it stopped.
 * build: cc -O2 -Isrc -o crash_test tests/crash_test.c src/host.c src/x86.c src/hle.c src/com.c src/pe_loader.c -lpthread -lm
 * run:   python3 tests/mkpe.py leak /tmp/t/leak.exe && ./crash_test /tmp/t/leak.exe */
#include "host.h"
#include <stdio.h>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (mxt_host_start(argv[1])) { printf("start failed\n"); return 1; }
    char why[256] = ""; for (int i = 0; i < 400 && mxt_host_running(why, sizeof why); i++) usleep(50000);
    if (mxt_host_running(why, sizeof why)) { printf("TIMEOUT (still running)\n"); return 3; }
    printf("stopped: %s\n", why); return 0;
}
