/* SPDX-License-Identifier: GPL-3.0-only */
/* Host build of the iPod Video music sync: runs foldersync's unchanged libsync on a folder laid
 * out like the iPod's drive (ROOT/Music/..., ROOT/iPod_Control/iTunes/iTunesDB). It produces the
 * reference databases the emulator tests boot, and the device build is checked against it.
 *   host-sync ROOT [--seed] [--mem BYTES]
 * --seed writes an empty database first when ROOT has none; --mem limits libsync's scratch memory
 * as the iPod's free heap does (default 64 MiB).
 * File names are passed to the C library unchanged: keep test libraries to ASCII names. */
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define MKDIR(p) _mkdir(p)
#else
#include <unistd.h>
#define MKDIR(p) mkdir(p, 0755)
#define O_BINARY 0
#endif

#include "../../../extensions/foldersync/libsync.h"
#include "../vsync_seed.h"

int ls_open_r(const char *path) { return open(path, O_RDONLY | O_BINARY); }
int ls_open_w(const char *path) { return open(path, O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0644); }
long ls_read(int fd, void *buf, long n) { return (long)read(fd, buf, (unsigned)n); }
long ls_write(int fd, const void *buf, long n) { return (long)write(fd, buf, (unsigned)n); }
long ls_seek(int fd, long off) { return (long)lseek(fd, off, SEEK_SET); }
long ls_fsize(int fd)
{
    struct stat st;
    return fstat(fd, &st) ? -1 : (long)st.st_size;
}
int ls_close(int fd) { return close(fd); }
int ls_remove(const char *path) { return remove(path); }
int ls_rename(const char *from, const char *to) { return rename(from, to); }

struct hdir { DIR *d; char base[1024]; };
void *ls_opendir(const char *path)
{
    struct hdir *h;
    DIR *d = opendir(path);
    if (!d) return NULL;
    if (!(h = calloc(1, sizeof *h))) { closedir(d); return NULL; }
    h->d = d;
    snprintf(h->base, sizeof h->base, "%s", path);
    return h;
}
int ls_readdir(void *dir, struct ls_dirent *e)
{
    struct hdir *h = dir;
    struct dirent *de;
    char full[1400];
    struct stat st;
    while ((de = readdir(h->d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        snprintf(full, sizeof full, "%s/%s", h->base, de->d_name);
        if (stat(full, &st)) continue;
        e->name = de->d_name;
        e->is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        e->size = (uint32_t)st.st_size;
        e->mtime = (uint32_t)st.st_mtime;
        return 1;
    }
    return 0;
}
void ls_closedir(void *dir)
{
    struct hdir *h = dir;
    closedir(h->d);
    free(h);
}
void ls_qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *)) { qsort(base, n, size, cmp); }
void ls_status(const char *msg) { fprintf(stderr, "  %s\n", msg); }

static int seed(const char *root)
{
    static const uint8_t id[8] = { 0x56, 0x53, 0x59, 0x4e, 0x43, 0x01, 0x02, 0x03 };
    uint8_t db[VSYNC_SEED_MAX] = { 0 };
    char p[1200];
    uint32_t n = vsync_seed_db(db, id);
    FILE *f;
    snprintf(p, sizeof p, "%s/iPod_Control/iTunes/iTunesDB", root);
    if ((f = fopen(p, "rb"))) { fclose(f); return 0; }
    snprintf(p, sizeof p, "%s/iPod_Control", root); MKDIR(p);
    snprintf(p, sizeof p, "%s/iPod_Control/iTunes", root); MKDIR(p);
    snprintf(p, sizeof p, "%s/iPod_Control/iTunes/iTunesDB", root);
    if (!(f = fopen(p, "wb")) || fwrite(db, 1, n, f) != n) { perror(p); return -1; }
    fclose(f);
    fprintf(stderr, "  seeded an empty iTunesDB (%u bytes)\n", (unsigned)n);
    return 0;
}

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
        if (!strcmp(argv[i], "--seed") && seed(argv[1])) return 1;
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
