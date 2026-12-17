/* SPDX-License-Identifier: GPL-3.0-only */
/* Music folder sync for Apple's iPod Video firmware 1.3. Copy album folders into Music on the
 * iPod's drive with File Explorer or Finder, eject, and the tracks show in the stock Music
 * menus: before Apple's loader parses iTunesDB, foldersync's libsync (unchanged, included
 * below) adds the new MP3, AAC and Apple Lossless files under Music, updates changed ones and
 * drops deleted ones. Tracks iTunes put in iPod_Control\Music stay as they are.
 *
 * Three words of Apple's code change (build.mjs checks each one first):
 *   0x0b4bd4  bl 0xaf930 (parse iTunesDB) -> vs_parse_hook: sync, then the parse
 *   0x117aa0  bl 0x119fbc (track location) -> vs_loc_db_hook: keep long locations whole
 *   0x0b78b8  first word of the path builder -> b vs_loc_path_hook (its full replacement)
 * No RevisionOS core, extension or folder is needed. */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "fw13.h"
#include "vsync_seed.h"
#include "vsync_util.h"

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int vs_snprintf(char *buf, size_t size, const char *fmt, ...);

#define LS_MEMCPY   memcpy
#define LS_MEMSET   memset
#define LS_MEMCMP   memcmp
#define LS_STRLEN   strlen
#define LS_SNPRINTF vs_snprintf
#include "../../extensions/foldersync/libsync.c"

/* What the last runs did, for the emulator tests (build.mjs reports the address). */
struct vs_diag {
    uint32_t magic;            /* 'VSDG' */
    uint32_t runs;             /* library loads seen */
    int32_t rc;                /* 0 synced, 1 no Music folder, 2 no memory, 3 no database, -1 libsync error */
    uint32_t usec;             /* the last run */
    uint32_t memsz, heap_free;
    int32_t seed_rc;           /* the database (vs_database): 1 there, 0 seeded, 2 replace finished,
                                  3 backup put back, 4 none, < 0 failed */
    uint32_t records, record_fail, path_calls, path_marked;
    int32_t err[8];            /* last error of: open, open_rw, create, write, delete, rename, find, mkdir */
    uint32_t opens, files_listed;
    char status[48];
    struct ls_result r;
};
struct vs_diag vs_diag = { 0x47445356u, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, { 0 }, 0, 0, { 0 }, { 0 } };
enum { E_OPEN, E_OPEN_RW, E_CREATE, E_WRITE, E_DELETE, E_RENAME, E_FIND, E_MKDIR };

static char *vs_strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++)) {}
    return r;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* ---- volume calls ---- */
typedef int (*vol1_fn)(void *, void *);
typedef int (*vol2_fn)(void *, void *, void *);

static int vol_call(uint32_t slot, const char *path, const char *name2)
{
    uint32_t lk[8], s[2], s2[2];
    void **vol;
    int rc;
    fw_str_init(s, path);
    if (name2) fw_str_init(s2, name2);
    fw_vol_lock(lk, 0);
    vol = fw_vol_get(lk, 1);
    if (name2) rc = ((vol2_fn)((void **)*vol)[slot / 4u])(vol, s, s2);
    else rc = ((vol1_fn)((void **)*vol)[slot / 4u])(vol, s);
    fw_vol_unlock(lk);
    if (name2) fw_str_destroy(s2);
    fw_str_destroy(s);
    return rc;
}

/* ---- FAT find ---- */
struct vs_find {
    uint8_t *rec;
    uint32_t lk[8], s[2];
    int found;
};

/* Starts a find on a volume path or pattern; 1: an entry, 0: none, -1: no memory. */
static int find_begin(struct vs_find *f, const char *pattern)
{
    void **vol;
    f->found = 0;
    if (!(f->rec = fw_malloc(FW_FIND_BYTES))) return -1;
    memset(f->rec, 0, FW_FIND_BYTES);
    memset(f->rec + FW_FIND_HANDLE, 0xff, 4);
    fw_vol_lock(f->lk, 0);
    vol = fw_vol_get(f->lk, 1);
    fw_str_init(f->s, pattern);
    fw_vol_fatpath(vol, f->s);
    f->found = fw_find_first(f->rec, fw_str_utf8(f->s)) != 0;
    return f->found;
}

static void find_end(struct vs_find *f)
{
    if (!f->rec) return;
    if (f->found) fw_find_close(f->rec);
    fw_str_destroy(f->s);
    fw_vol_unlock(f->lk);
    fw_free(f->rec);
    f->rec = NULL;
}

#define VS_ABSENT 1

/* Size, time and kind of one volume path: 0 there, VS_ABSENT not there, -1 unknown (no memory
 * for the find). */
static int vs_stat(const char *path, uint32_t *size, uint32_t *mtime, int *is_dir)
{
    struct vs_find f;
    int k = find_begin(&f, path), rc = k < 0 ? -1 : VS_ABSENT;
    if (k > 0) {
        if (size) *size = rd32(f.rec + FW_FIND_SIZE);
        if (mtime) *mtime = vs_dos_time(rd16(f.rec + FW_FIND_DATE), rd16(f.rec + FW_FIND_TIME));
        if (is_dir) *is_dir = (f.rec[FW_FIND_ATTR] & 0x10u) != 0;
        rc = 0;
    }
    find_end(&f);
    return rc;
}

/* 1 if the volume folder is there (a folder lists at least "." and ".."); its time from the
 * first entry in *mtime. */
static int vs_dir_exists(const char *path, uint32_t *mtime)
{
    char pat[0x110];
    struct vs_find f;
    size_t k = strlen(path);
    int rc;
    if (k > 0x100) return 0;
    memcpy(pat, path, k);
    vs_strcpy(pat + k, "\\*.*");
    rc = find_begin(&f, pat) > 0;
    if (rc && mtime) *mtime = vs_dos_time(rd16(f.rec + FW_FIND_DATE), rd16(f.rec + FW_FIND_TIME));
    find_end(&f);
    return rc;
}

/* ---- libsync port layer ---- */
#define VS_NFD 6
struct vs_file {
    uint32_t rec[0x108 / 4];   /* the path record stays with the open file */
    uint32_t fh[0x30 / 4];
    long size, pos;
    int used, write;
};
static struct vs_file fds[VS_NFD];

static int fd_take(const char *path)
{
    int i;
    for (i = 0; i < VS_NFD && fds[i].used; i++) {}
    if (i == VS_NFD) return -1;
    memset(&fds[i], 0, sizeof fds[i]);
    if (!vs_ospath((char *)fds[i].rec + 4, path, 0x104)) return -1;
    return i;
}

int ls_open_r(const char *path)
{
    uint32_t size;
    int i = fd_take(path), dir = 0, rc;
    struct vs_file *f;
    if (i < 0) return -1;
    f = &fds[i];
    if (vs_stat((const char *)f->rec + 4, &size, NULL, &dir) != 0 || dir) return -1;
    rc = fw_file_open(f->rec, f->fh, 0, FW_TYPE_DATA);
    if (rc) { vs_diag.err[E_OPEN] = rc; return -1; }
    vs_diag.opens++;
    f->used = 1;
    f->size = (long)size;
    return i;
}

/* Create or truncate: delete, create empty (as Apple's 0xe468c), then open for writing. */
int ls_open_w(const char *path)
{
    int i = fd_take(path), ref = -1, rc;
    struct vs_file *f;
    if (i < 0) return -1;
    f = &fds[i];
    fw_file_delete(f->rec);
    rc = fw_file_create(f->rec, FW_TYPE_DATA, 2, &ref);
    if (rc) { vs_diag.err[E_CREATE] = rc; return -1; }
    fw_ref_close(ref);
    rc = fw_file_open_rw(f->rec, f->fh, 0x8000, FW_TYPE_DATA);
    if (rc) { vs_diag.err[E_OPEN_RW] = rc; return -1; }
    f->used = f->write = 1;
    return i;
}

static struct vs_file *fd_get(int fd)
{
    return (fd >= 0 && fd < VS_NFD && fds[fd].used) ? &fds[fd] : NULL;
}

long ls_read(int fd, void *buf, long n)
{
    struct vs_file *f = fd_get(fd);
    uint32_t len;
    if (!f || n < 0) return -1;
    if (n > f->size - f->pos) n = f->size - f->pos;
    if (n <= 0) return 0;
    len = (uint32_t)n;
    if (fw_file_read(f->fh, &len, buf) && !len) return -1;
    f->pos += (long)len;
    return (long)len;
}

long ls_write(int fd, const void *buf, long n)
{
    struct vs_file *f = fd_get(fd);
    uint32_t len = (uint32_t)n;
    int rc;
    if (!f || !f->write || n < 0) return -1;
    if ((rc = fw_file_write(f->fh, &len, buf)) || len != (uint32_t)n) {
        vs_diag.err[E_WRITE] = rc ? rc : -1;
        return -1;
    }
    f->pos += n;
    if (f->pos > f->size) f->size = f->pos;
    return n;
}

long ls_seek(int fd, long off)
{
    struct vs_file *f = fd_get(fd);
    if (!f || off < 0 || off > f->size || fw_file_seek(f->fh, 0, (uint64_t)off)) return -1;
    f->pos = off;
    return off;
}

long ls_fsize(int fd)
{
    struct vs_file *f = fd_get(fd);
    return f ? f->size : -1;
}

int ls_close(int fd)
{
    struct vs_file *f = fd_get(fd);
    int rc;
    if (!f) return -1;
    rc = fw_file_close(f->fh);
    f->used = 0;
    return rc ? -1 : 0;
}

int ls_remove(const char *path)
{
    uint32_t rec[0x108 / 4];
    memset(rec, 0, sizeof rec);
    if (!vs_ospath((char *)rec + 4, path, 0x104)) return -1;
    /* libsync also removes files that may not be there; the firmware reports -36 for both */
    return fw_file_delete(rec) ? -1 : 0;
}

/* The volume renames within the folder: the new name has no folder. */
int ls_rename(const char *from, const char *to)
{
    char p[0x104];
    const char *nm = to, *s;
    int rc;
    for (s = to; *s; s++)
        if (*s == '/' || *s == '\\') nm = s + 1;
    if (!vs_ospath(p, from, sizeof p)) return -1;
    rc = vol_call(FW_VOL_RENAME, p, nm);
    if (rc) vs_diag.err[E_RENAME] = rc;
    return rc ? -1 : 0;
}

struct vs_dent { char *name; uint32_t size, mtime; int dir; };
struct vs_dir { struct vs_dent *e; int n, cap, i; };

void ls_closedir(void *v)
{
    struct vs_dir *d = v;
    int i;
    for (i = 0; i < d->n; i++) fw_free(d->e[i].name);
    if (d->e) fw_free(d->e);
    fw_free(d);
}

void *ls_opendir(const char *path)
{
    char pat[0x110];
    struct vs_find f;
    struct vs_dir *d;
    int k, bad = 0;
    if (vs_hidden_folder(path) || !vs_ospath(pat, path, 0x104)) return NULL;
    k = (int)strlen(pat);
    vs_strcpy(pat + k, k ? "\\*.*" : "*.*");
    if (!(d = fw_malloc(sizeof *d))) return NULL;
    memset(d, 0, sizeof *d);
    k = find_begin(&f, pat);
    if (k < 0) { fw_free(d); return NULL; }
    if (!k) {
        /* a folder always lists "." and "..", so nothing found means no folder */
        vs_diag.err[E_FIND] = -43;
        find_end(&f);
        fw_free(d);
        return NULL;
    }
    do {
        const char *nm = (const char *)f.rec + FW_FIND_NAME;
        uint8_t attr = f.rec[FW_FIND_ATTR];
        size_t len = strlen(nm);
        char *copy;
        if ((attr & 0x08u) || (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2]))) ||
            (!(attr & 0x10u) && vs_hidden_file(nm)))
            continue;
        if (d->n == d->cap) {
            int ncap = d->cap * 2 + 32;
            struct vs_dent *ne = fw_malloc((uint32_t)(sizeof *ne * (size_t)ncap));
            if (!ne) { bad = 1; break; }
            if (d->e) { memcpy(ne, d->e, sizeof *ne * (size_t)d->n); fw_free(d->e); }
            d->e = ne;
            d->cap = ncap;
        }
        if (!(copy = fw_malloc((uint32_t)len + 1))) { bad = 1; break; }
        memcpy(copy, nm, len + 1);
        d->e[d->n].name = copy;
        d->e[d->n].size = rd32(f.rec + FW_FIND_SIZE);
        d->e[d->n].mtime = vs_dos_time(rd16(f.rec + FW_FIND_DATE), rd16(f.rec + FW_FIND_TIME));
        d->e[d->n].dir = (attr & 0x10u) != 0;
        d->n++;
        vs_diag.files_listed++;
    } while (fw_find_next(f.rec));
    find_end(&f);
    if (bad) { ls_closedir(d); return NULL; }
    return d;
}

int ls_readdir(void *v, struct ls_dirent *e)
{
    struct vs_dir *d = v;
    if (d->i >= d->n) return 0;
    e->name = d->e[d->i].name;
    e->is_dir = d->e[d->i].dir;
    e->size = d->e[d->i].size;
    e->mtime = d->e[d->i].mtime;
    d->i++;
    return 1;
}

void ls_qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    uint8_t *b = base, tmp[64];
    size_t start, end, root, child;
    if (n < 2 || size > sizeof tmp) return;
#define SWAP(x, y) do { memcpy(tmp, b + (x) * size, size); memcpy(b + (x) * size, b + (y) * size, size); \
                        memcpy(b + (y) * size, tmp, size); } while (0)
#define SIFT(lim) for (;;) { child = 2 * root + 1; if (child >= (lim)) break; \
        if (child + 1 < (lim) && cmp(b + child * size, b + (child + 1) * size) < 0) child++; \
        if (cmp(b + root * size, b + child * size) >= 0) break; SWAP(root, child); root = child; }
    for (start = n / 2; start > 0;) {
        root = --start;
        SIFT(n)
    }
    for (end = n - 1; end > 0; end--) {
        SWAP(0, end);
        root = 0;
        SIFT(end)
    }
#undef SIFT
#undef SWAP
}

void ls_status(const char *msg)
{
    size_t i;
    for (i = 0; msg[i] && i < sizeof vs_diag.status - 1; i++) vs_diag.status[i] = msg[i];
    vs_diag.status[i] = 0;
}

/* ---- the sync run ---- */
static uint8_t seed_buf[VSYNC_SEED_MAX];

#define VS_DB    "/iPod_Control/iTunes/iTunesDB"
#define VS_DB_OS "iPod_Control\\iTunes\\iTunesDB"

/* A drive iTunes never synced has no database: write an empty one for libsync to fill. It is
 * written under another name and renamed, so a failed write never leaves a broken iTunesDB. */
static int vs_seed(uint32_t salt)
{
    uint8_t id[8];
    uint32_t n;
    int fd, k;
    for (k = 0; k < 8; k++) id[k] = (uint8_t)(salt >> (8 * (k & 3))) ^ (uint8_t)(0x5b * (k + 1));
    memset(seed_buf, 0, sizeof seed_buf);
    n = vsync_seed_db(seed_buf, id);
    k = vol_call(FW_VOL_MKDIR, "iPod_Control\\iTunes", NULL);
    if (k) vs_diag.err[E_MKDIR] = k;
    if ((fd = ls_open_w(VS_DB ".seed")) < 0) return -1;
    k = ls_write(fd, seed_buf, (long)n) == (long)n;
    if (ls_close(fd) < 0 || !k || ls_rename(VS_DB ".seed", VS_DB) < 0) {
        ls_remove(VS_DB ".seed");
        return -2;
    }
    return 0;
}

/* Makes sure there is a database to update; its size and time in *size, *mtime. libsync replaces
 * the database with two renames (iTunesDB -> .old, then .new -> iTunesDB). A load between them
 * finds .new and .old and no iTunesDB: the replace is finished here, before anything else, and an
 * .old alone is put back, so neither is ever taken for a drive without a database (an empty one
 * written then would lose the library: libsync deletes .new and later .old). Only a drive with
 * none of the three gets an empty database, and only when it has a Music folder.
 * Returns 1 there, 2 replace finished, 3 backup put back, 0 seeded, 4 none (no Music folder),
 * < 0 failed or unknown: no sync on this load. */
static int vs_database(int music, uint32_t salt, uint32_t *size, uint32_t *mtime)
{
    int k = vs_stat(VS_DB_OS, size, mtime, NULL);
    if (k != VS_ABSENT) return k == 0 ? 1 : -1;
    if ((k = vs_stat(VS_DB_OS ".new", NULL, NULL, NULL)) != VS_ABSENT) {
        if (k || ls_rename(VS_DB ".new", VS_DB) < 0) return -3;
        return vs_stat(VS_DB_OS, size, mtime, NULL) ? -3 : 2;
    }
    if ((k = vs_stat(VS_DB_OS ".old", NULL, NULL, NULL)) != VS_ABSENT) {
        if (k || ls_rename(VS_DB ".old", VS_DB) < 0) return -4;
        return vs_stat(VS_DB_OS, size, mtime, NULL) ? -4 : 3;
    }
    if (!music) return 4;
    if ((k = vs_seed(salt)) < 0) return k;
    return vs_stat(VS_DB_OS, size, mtime, NULL) ? -5 : 0;
}

static void *vs_scratch(uint32_t *size)
{
    uint32_t want = fw_heap_free();
    void *p;
    vs_diag.heap_free = want;
    want = want > (3u << 20) ? want - (2u << 20) : want / 3;   /* the firmware keeps 2 MB */
    if (want > (16u << 20)) want = 16u << 20;                  /* and 5 MB at the emulator's 21 MB */
    for (want &= ~4095u; want >= (256u << 10); want = (want - want / 4) & ~4095u) {
        if ((p = fw_malloc(want))) { *size = want; return p; }
    }
    return NULL;
}

static int vs_has(const char *s, const char *w)
{
    size_t i, k;
    for (i = 0; s[i]; i++) {
        for (k = 0; w[k] && s[i + k] == w[k]; k++) {}
        if (!w[k]) return 1;
    }
    return 0;
}

static void vs_sync_run(void)
{
    static struct ls_opts o;
    static struct ls_result r;
    uint32_t t0 = FW_USEC, memsz = 0, mtime = 0, size = 0, salt;
    void *mem;
    int rc = -1, i, k, music;

    vs_diag.runs++;
    vs_diag.status[0] = 0;
    music = vs_dir_exists("Music", &mtime);
    vs_diag.seed_rc = k = vs_database(music, t0 ^ mtime, &size, &mtime);
    if (!music || k < 0) {
        vs_diag.rc = !music ? 1 : 3;
        return;
    }
    if (!(mem = vs_scratch(&memsz))) {
        vs_diag.rc = 2;
        return;
    }
    memset(&o, 0, sizeof o);
    o.root = "";
    o.now = mtime;             /* no clock here: the drive's newest database time */
    /* New dbids are SHA-1(seed, counter) with the counter restarting at the highest track id, so
     * a seed must not repeat between syncs: boot timing alone can. The database's size and time
     * change with each write; a duplicate the check still finds gets another seed. */
    salt = t0 ^ mtime ^ size * 2654435761u ^ memsz;
    for (k = 0; k < 3; k++) {
        for (i = 0; i < 8; i++)
            o.seed[i] = (uint8_t)((salt + (uint32_t)k * 0x9e3779b9u) >> (8 * (i & 3))) ^ (uint8_t)(i * 0x3d + 0x11);
        rc = ls_sync(&o, mem, memsz, &r);
        for (i = 0; i < VS_NFD; i++)
            if (fds[i].used) ls_close(i);
        if (rc >= 0 || !vs_has(r.msg, "duplicate dbid")) break;
    }
    fw_free(mem);
    vs_diag.rc = rc < 0 ? -1 : 0;
    vs_diag.r = r;
    vs_diag.memsz = memsz;
    vs_diag.usec = FW_USEC - t0;
}

/* ---- long track locations ---- */
struct vs_lp {
    struct vs_lp *next;
    uint32_t magic;
    char s[];
};
static struct vs_lp *gen_cur, *gen_prev;

/* A new library: the records of the one before the last are no longer used. */
static void vs_path_new_library(void)
{
    struct vs_lp *p = gen_prev, *n;
    for (; p; p = n) {
        n = p->next;
        fw_free(p);
    }
    gen_prev = gen_cur;
    gen_cur = NULL;
}

static const char *vs_record(const uint8_t *loc)
{
    uint32_t a = vs_loc_marked(loc);
    if (!a || (a & 3u) || !(a < 0x04000000u || (a >= 0x10000000u && a < 0x14000000u)) ||
        *(const uint32_t *)(uintptr_t)a != VS_LPMAGIC)
        return NULL;
    return (const char *)(uintptr_t)a + 4;
}

int vs_loc_db_hook(uint8_t *track, const char *s, int n)
{
    int m = vs_loc_len(s, n), rc = fw_track_set_location(track, s, m), k;
    uint8_t *loc;
    struct vs_lp *p;
    if (rc || !track || !s || track[FW_TRACK_FLAG] != 1 || !vs_loc_needs_record(s, m)) return rc;
    loc = track + FW_TRACK_LOC;
    if (vs_record(loc)) return rc;
    p = fw_malloc((uint32_t)(sizeof *p + (m < VS_PATH_MAX ? m : VS_PATH_MAX) + 1));
    if (!p || (k = vs_loc_convert(p->s, (m < VS_PATH_MAX ? m : VS_PATH_MAX) + 1, s, m)) < 0) {
        if (p) fw_free(p);
        vs_diag.record_fail++;
        return rc;
    }
    p->magic = VS_LPMAGIC;
    p->next = gen_cur;
    gen_cur = p;
    vs_loc_mark(loc, (uint32_t)(uintptr_t)&p->magic);
    vs_diag.records++;
    return rc;
}

/* Apple's path builder 0xb78b8, with the long locations: (location field, path record). */
int vs_loc_path_hook(const uint8_t *loc, uint32_t *rec)
{
    const char *s;
    char *d;
    if (!rec || !loc) return -50;
    d = (char *)rec + 4;
    vs_diag.path_calls++;
    if ((s = vs_record(loc))) {
        vs_strcpy(d, s);
        vs_diag.path_marked++;
    } else if (!loc[FW_LOC_FLAG]) {
        vs_strcpy(d, (const char *)loc);
    } else {
        vs_strcpy(d, "iPod_Control\\Music\\");
        vs_strcpy(d + 19, (const char *)loc);
    }
    rec[0] = 0;
    return 0;
}

void vs_before_parse(void)
{
    vs_path_new_library();
    vs_sync_run();
}

/* The loader's bl to the iTunesDB parse comes here: run the sync, then the parse with the
 * loader's registers and stack arguments unchanged. */
__attribute__((naked)) void vs_parse_hook(void)
{
    __asm__ volatile(
        "push {r0, r1, r2, r3, r4, lr}\n"
        "bl vs_before_parse\n"
        "pop {r0, r1, r2, r3, r4, lr}\n"
        "b fw_parse_music_db\n");
}
