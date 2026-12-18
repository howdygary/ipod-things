/* SPDX-License-Identifier: GPL-3.0-only */
/* libsync's port layer on a host folder laid out like the iPod's drive, for host_sync.c and
 * host_stream.c. File names are passed to the C library unchanged. */
#ifndef HOST_PORT_H
#define HOST_PORT_H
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

#include "../foldersync/libsync.h"
#include "../vsync_seed.h"
#include "../vsync_util.h"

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
#ifdef VS_HOST_VIDEO_FILTER
        if (vs_hidden_file(de->d_name)) continue;
#endif
        snprintf(full, sizeof full, "%s/%s", h->base, de->d_name);
        if (stat(full, &st)) continue;
        e->name = de->d_name;
        e->is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        e->size = (uint32_t)st.st_size;
        e->mtime = (uint32_t)st.st_mtime;
#ifndef _WIN32
        if (getenv("HOST_FAT_TIMES")) {          /* a mounted FAT drive's times as the iPod reads them: local, even */
            struct tm lt;
            time_t t = st.st_mtime;
            localtime_r(&t, &lt);
            e->mtime = (uint32_t)(st.st_mtime + lt.tm_gmtoff) & ~1u;
        }
#endif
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
/* the device's sort (vsync_util.h), so the host runs sort as the iPod does */
void ls_qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    void *t;
    if (n < 2) return;
    if (!(t = malloc(n * size))) { qsort(base, n, size, cmp); return; }
    if (vs_msort(base, t, n, size, cmp) != base) memcpy(base, t, n * size);
    free(t);
}
void ls_status(const char *msg)
{
    static int on = -1;
    if (on < 0) on = getenv("HOST_STATUS") != NULL;
    if (on) fprintf(stderr, "%8.3f s  %s\n", (double)clock() / CLOCKS_PER_SEC, msg);
}

/* An empty database when ROOT has none (as the device build seeds a drive iTunes never synced). */
static int host_seed(const char *root)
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
    return 0;
}
#endif
