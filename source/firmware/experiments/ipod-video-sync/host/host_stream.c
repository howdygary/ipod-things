/* SPDX-License-Identifier: GPL-3.0-only */
/* Host build of the iPod Video music sync: libsync's ls_sync and the Video's streaming update
 * (vstream.c) on a folder laid out like the iPod's drive (ROOT/Music/...,
 * ROOT/iPod_Control/iTunes/iTunesDB), built as one unit so both share libsync's code.
 *   host-stream ROOT [--engine ls|stream] [--seed] [--rng HEX16] [--now SECONDS] [--mem BYTES]
 *                    [--db-out PATH]
 * --rng and --now fix the inputs that make new dbids and dates, so the two engines can be
 * compared byte for byte (stream.test.mjs). --seed writes an empty database when ROOT has none. */
#include <time.h>
#include "../foldersync/libsync.c"
#include "../vstream.c"
#include "host_port.h"

static int hexval(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

int main(int argc, char **argv)
{
    struct ls_opts o;
    struct ls_result r;
    size_t memsz = 64u << 20, peak;
    uint8_t *mem;
    int rc, i, stream = 1;
    if (argc < 2) {
        fprintf(stderr, "usage: host-stream ROOT [--engine ls|stream] [--seed] [--rng HEX16] [--now S] [--mem BYTES] [--db-out PATH]\n");
        return 2;
    }
    memset(&o, 0, sizeof o);
    o.root = argv[1];
    o.now = (uint32_t)time(NULL);
    for (i = 0; i < 8; i++) o.seed[i] = (uint8_t)(o.now >> (8 * (i & 3))) ^ (uint8_t)(0x5b * (i + 1));
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--seed") && host_seed(argv[1])) return 1;
        else if (!strcmp(argv[i], "--engine") && i + 1 < argc) stream = strcmp(argv[++i], "ls") != 0;
        else if (!strcmp(argv[i], "--now") && i + 1 < argc) o.now = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--mem") && i + 1 < argc) memsz = (size_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--db-out") && i + 1 < argc) o.db_out = argv[++i];
        else if (!strcmp(argv[i], "--rng") && i + 1 < argc && strlen(argv[i + 1]) == 16) {
            const char *h = argv[++i];
            for (int k = 0; k < 8; k++) o.seed[k] = (uint8_t)(hexval(h[2 * k]) << 4 | hexval(h[2 * k + 1]));
        }
    }
    if (!(mem = malloc(memsz))) return 1;
    memset(mem, 0xa5, memsz);
    rc = stream ? ls_sync_stream(&o, mem, memsz, &r) : ls_sync(&o, mem, memsz, &r);
    {
        /* the scratch memory touched: everything but the longest untouched run (between the
           bottom, amem, and the top, tmem, regions) */
        size_t run = 0, best = 0;
        for (size_t k = 0; k < memsz; k++) {
            run = mem[k] == 0xa5 ? run + 1 : 0;
            if (run > best) best = run;
        }
        peak = memsz - best;
    }
    printf("rc=%d engine=%s tracks=%d audio=%d kept=%d updated=%d added=%d removed=%d skipped=%d renamed=%d "
           "migrated=%d musicapp=%d noalbum=%d verified=%d reordered=%d wrote=%d playcounts=%d playlists=%d touched=%lu msg=%s\n",
           rc, stream ? "stream" : "ls", r.tracks, r.flacs, r.kept, r.updated, r.added, r.removed, r.skipped, r.renamed,
           r.migrated, r.musicapp, r.noalbum, r.verified, r.reordered, r.wrote, r.playcounts, r.playlists, (unsigned long)peak, r.msg);
    free(mem);
    return rc ? 1 : 0;
}
