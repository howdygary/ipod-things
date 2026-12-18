/* SPDX-License-Identifier: GPL-3.0-only */
/* Host build of the iPod Video music sync with album art: the streaming update (vstream.c, or
 * libsync's ls_sync) with vart.c collecting the album folders as it lists them, then vart.c's
 * art step, on a folder laid out like the iPod's drive (ROOT/Music/...,
 * ROOT/iPod_Control/iTunes/iTunesDB, ROOT/iPod_Control/Artwork/...).
 *   host-art ROOT [--seed] [--engine ls|stream] [--rng HEX16] [--now SECONDS] [--mem BYTES]
 *                 [--art-mem BYTES] [--load]
 * --art-mem limits the art step's scratch as the iPod's heap does (default 16 MiB); --load reads
 * back the list of songs with art as every library load does. Prints the music sync's counts and
 * then the art step's. Build: clang host_art.c ../vart.c foldersync's rbjpeg.c and dither565.c. */
#include <time.h>
#include "../../../extensions/foldersync/libsync.c"
#include "../vstream.c"
#include "host_port.h"
#include "../vart.h"

static size_t host_live, host_peak;
void *art_malloc(uint32_t n)
{
    size_t *p = malloc(n + sizeof *p);
    if (!p) return NULL;
    *p = n;
    host_live += n;
    if (host_live > host_peak) host_peak = host_live;
    return p + 1;
}
void art_free(void *v)
{
    size_t *p = v;
    if (!p) return;
    host_live -= p[-1];
    free(p - 1);
}
int art_open_rw(const char *path) { return open(path, O_RDWR | O_BINARY); }
int art_stat(const char *path, uint32_t *size, uint32_t *mtime)
{
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return -1;
    if (size) *size = (uint32_t)st.st_size;
    if (mtime) *mtime = (uint32_t)st.st_mtime;
    return 0;
}
int art_mkdir(const char *path) { return MKDIR(path); }
void art_progress(uint32_t done, uint32_t total)
{
    static int on = -1;
    if (on < 0) on = getenv("HOST_STATUS") != NULL;
    if (on) fprintf(stderr, "%8.3f s  Adding artwork %u/%u\n", (double)clock() / CLOCKS_PER_SEC, done, total);
}

static int hexval(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

int main(int argc, char **argv)
{
    struct ls_opts o;
    struct ls_result r;
    struct art_result ar;
    size_t memsz = 64u << 20, artsz = 16u << 20, peak = 0;
    uint8_t *mem, *art;
    clock_t t0, t1;
    int rc, arc = -2, i, stream = 1, load = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: host-art ROOT [--seed] [--engine ls|stream] [--rng HEX16] [--now S] [--mem BYTES] [--art-mem BYTES] [--load]\n");
        return 2;
    }
    memset(&o, 0, sizeof o);
    o.root = argv[1];
    o.now = (uint32_t)time(NULL);
    for (i = 0; i < 8; i++) o.seed[i] = (uint8_t)((o.now ^ (uint32_t)clock() * 2654435761u) >> (8 * (i & 3))) ^ (uint8_t)(0x5b * (i + 1));
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--seed") && host_seed(argv[1])) return 1;
        else if (!strcmp(argv[i], "--engine") && i + 1 < argc) stream = strcmp(argv[++i], "ls") != 0;
        else if (!strcmp(argv[i], "--now") && i + 1 < argc) o.now = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--mem") && i + 1 < argc) memsz = (size_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--art-mem") && i + 1 < argc) artsz = (size_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--load")) load = 1;
        else if (!strcmp(argv[i], "--rng") && i + 1 < argc && strlen(argv[i + 1]) == 16) {
            const char *h = argv[++i];
            for (int k = 0; k < 8; k++) o.seed[k] = (uint8_t)(hexval(h[2 * k]) << 4 | hexval(h[2 * k + 1]));
        }
    }
    if (!(mem = malloc(memsz))) return 1;
    art_begin();
    o.album_cb = art_album;
    t0 = clock();
    rc = stream ? ls_sync_stream(&o, mem, memsz, &r) : ls_sync(&o, mem, memsz, &r);
    free(mem);
    printf("rc=%d tracks=%d audio=%d kept=%d updated=%d added=%d removed=%d skipped=%d wrote=%d msg=%s\n",
           rc, r.tracks, r.flacs, r.kept, r.updated, r.added, r.removed, r.skipped, r.wrote, r.msg);
    memset(&ar, 0, sizeof ar);
    t1 = clock();
    if (!rc) {
        if (!(art = malloc(artsz))) return 1;
        memset(art, 0xa5, artsz);
        arc = art_sync(argv[1], r.wrote, art, artsz, &ar);
        free(art);
    }
    peak = host_peak;
    art_end();
    printf("art rc=%d albums=%d art=%d made=%d failed=%d none=%d tracks=%d foreign=%d wrote=%d recovered=%d "
           "bytes=%u slots=%u peak=%u collect=%lu ms=%ld msg=%s\n",
           arc, ar.albums, ar.art, ar.made, ar.failed, ar.none, ar.tracks, ar.foreign, ar.wrote, ar.recovered,
           ar.db_bytes, ar.slots, ar.peak, (unsigned long)peak, (long)((clock() - t1) * 1000 / CLOCKS_PER_SEC), ar.msg);
    if (load) {
        int cur = art_load(argv[1]);
        printf("load current=%d flagged=%d\n", cur, art_flag_count());
        art_unload();
    }
    (void)t0;
    return rc || arc ? 1 : 0;
}
