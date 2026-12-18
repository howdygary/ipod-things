/* SPDX-License-Identifier: GPL-3.0-only */
/* Host build of the iPod Video music sync: runs foldersync's unchanged libsync on a folder laid
 * out like the iPod's drive (ROOT/Music/..., ROOT/iPod_Control/iTunes/iTunesDB). It produces the
 * reference databases the emulator tests boot, and the device build is checked against it.
 *   host-sync ROOT [--seed] [--mem BYTES]
 * --seed writes an empty database first when ROOT has none; --mem limits libsync's scratch memory
 * as the iPod's free heap does (default 64 MiB).
 * File names are passed to the C library unchanged: keep test libraries to ASCII names. */
#include <time.h>
#include "host_port.h"

int main(int argc, char **argv)
{
    struct ls_opts o;
    struct ls_result r;
    size_t memsz = 64u << 20;
    void *mem;
    clock_t t0;
    int rc, i;
    if (argc < 2) { fprintf(stderr, "usage: host-sync ROOT [--seed] [--mem BYTES]\n"); return 2; }
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--seed") && host_seed(argv[1])) return 1;
        if (!strcmp(argv[i], "--mem") && i + 1 < argc) memsz = (size_t)strtoul(argv[++i], NULL, 0);
    }
    memset(&o, 0, sizeof o);
    o.root = argv[1];
    o.now = (uint32_t)time(NULL);
    /* a seed per run: libsync derives new dbids from it, and a repeated seed repeats them */
    for (i = 0; i < 8; i++) o.seed[i] = (uint8_t)((o.now ^ (uint32_t)clock() * 2654435761u) >> (8 * (i & 3))) ^ (uint8_t)(0x5b * (i + 1));
    if (!(mem = malloc(memsz))) return 1;
    t0 = clock();
    rc = ls_sync(&o, mem, memsz, &r);
    printf("rc=%d tracks=%d audio=%d kept=%d updated=%d added=%d removed=%d skipped=%d wrote=%d verified=%d ms=%ld msg=%s\n",
           rc, r.tracks, r.flacs, r.kept, r.updated, r.added, r.removed, r.skipped, r.wrote, r.verified,
           (long)((clock() - t0) * 1000 / CLOCKS_PER_SEC), r.msg);
    free(mem);
    return rc ? 1 : 0;
}
