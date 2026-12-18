/* SPDX-License-Identifier: GPL-3.0-only */
/* Music folder sync for Apple's iPod Video firmware 1.3. Copy album folders into Music on the
 * iPod's drive with File Explorer or Finder, eject, and the tracks show in the stock Music
 * menus: before Apple's loader parses iTunesDB, foldersync's libsync (unchanged, included
 * below) adds the new MP3, AAC and Apple Lossless files under Music, updates changed ones and
 * drops deleted ones. Tracks iTunes put in iPod_Control\Music stay as they are.
 *
 * Six words of Apple's code change (build.mjs checks each one first):
 *   0x0b4bd4  bl 0xaf930 (parse iTunesDB) -> vs_parse_hook: sync, then the parse
 *   0x117aa0  bl 0x119fbc (track location) -> vs_loc_db_hook: keep long locations whole
 *   0x0b78b8  first word of the path builder -> b vs_loc_path_hook (its full replacement)
 *   0x27a2b0  first word of the FAT path resolver -> b vs_resolve_hook
 *   0x1ed2d0  blne 0xb4a64 (reload after disk mode) -> vs_usb_hook: noted, then the loader
 *   0x1e8a94  bl 0x9ee70 (About version text) -> vs_version_hook: "1.3 GaryOS"
 * After the songs, vart.c brings the album art up to date (ArtworkDB and thumbnails), and the
 * location hook marks the songs it gave art as having art while Apple parses. Then vphoto.c
 * turns the JPEGs in Photos into Apple's Photo Database, which Apple loaded before the hook ran:
 * after a change the hook has it loaded again (0xa2458), as it does for the ArtworkDB.
 * No RevisionOS core, extension or folder is needed. */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "fw13.h"
#include "vart.h"
#include "vsync_report.h"
#include "vsync_screen.h"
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
#include "foldersync/libsync.c"
#include "vstream.c"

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
    /* the folder cache (vs_dc) of the last run */
    uint32_t dc_dirs, dc_by_cluster, dc_by_path, dc_starts, dc_misses, dc_fallbacks;
    char dc_path[48];          /* a path Apple's resolver got, as it got it */
    /* when it ran (VS_T_*), after disk mode or not, the volume and listing it saw */
    uint32_t trigger, usb, fs_free, fp_lo, fp_entries, check_saved;
    uint32_t fs_start[3], fs_saved[3];   /* the volume's free count and hints: at the start, as saved */
    uint32_t lp_bytes;                   /* pools of long locations of the library in use */
    uint32_t disp_server, disp_bound, disp_valid, disp_fb[3];   /* the display at the start of a run */
    uint32_t screens;                    /* progress frames shown by the last run */
    uint32_t mem_base;                   /* the last run's scratch memory (memsz bytes) */
    /* the album art (vart.c) of the last run */
    int32_t art_rc;                      /* 0 ran, 1 not run (no listing), 2 no memory, -1 failed */
    uint32_t art_usec, art_memsz;
    int32_t art_load;                    /* art_load(): 1 current, 0 none or stale (a listing is due) */
    int32_t art_recover;                 /* art_recover() at this load */
    uint32_t art_flags;                  /* songs with art in the list loaded for Apple's parse */
    uint32_t art_marked;                 /* tracks the location hook marked while Apple parsed */
    uint32_t art_reloads;                /* ArtworkDB loads asked of Apple after a change */
    uint32_t art_heap_before, art_heap_after;   /* Apple's free heap around the last of them */
    uint32_t art_reload_usec;            /* and its time: what Apple's load of this ArtworkDB costs at every start */
    struct art_result art;
    /* the sync report (vsync_report.h) of the last run */
    int32_t report_rc;                   /* 0 rewritten in place, 1 created, 2 unchanged, 3 none this run,
                                            -1 write failed, -2 no memory */
    uint32_t report_len;
    uint32_t flacs_left, others_left;    /* audio files in Music the iPod cannot play, left out */
    uint32_t notices;                    /* notices shown, all runs */
    /* the photos (vphoto.c) of the last run */
    int32_t photo_rc;                    /* 0 ran, 1 not run (no Photos folder, or nothing moved), 2 no memory, -1 failed */
    uint32_t photo_trigger;              /* VS_T_* */
    int32_t photo_recover;               /* vp_recover() at this load */
    uint32_t photo_memsz, photo_usec;
    uint32_t photo_reloads;              /* Photo Database loads asked of Apple after a change */
    uint32_t photo_heap_before, photo_heap_after, photo_reload_usec;   /* around the last of them */
    uint32_t photo_hold;                 /* the Hold switch at the end of the last run */
    struct vp_result photo;
    struct vp_check photo_check;
};
enum { VS_T_SYNC = 0, VS_T_VOLUME = 1, VS_T_LISTING = 2 };
struct vs_diag vs_diag = { 0x47445356u, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, { 0 }, 0, 0, { 0 }, { 0 },
                           0, 0, 0, 0, 0, 0, { 0 }, 0, 0, 0, 0, 0, 0, { 0 }, { 0 }, 0, 0, 0, 0, { 0 }, 0, 0,
                           1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, { 0 }, 3, 0, 0, 0, 0,
                           1, 0, 0, 0, 0, 0, 0, 0, 0, 0, { 0 }, { 0 } };
enum { E_OPEN, E_OPEN_RW, E_CREATE, E_WRITE, E_DELETE, E_RENAME, E_FIND, E_MKDIR };

static char *vs_strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++)) {}
    return r;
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
    int found, has_s;
};

/* the folder cache (see below) */
struct vs_dce { uint32_t hash, cluster; const char *key; uint32_t len; };
struct vs_kchunk { struct vs_kchunk *next; uint32_t used, cap; char b[]; };
static struct {
    struct vs_dce *tab;
    uint32_t cap, n, volidx;
    struct vs_kchunk *keys;
    int have_vol;
    volatile int on;
} vs_dc;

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
    f->has_s = 1;
    fw_vol_fatpath(vol, f->s);
    f->found = fw_find_first(f->rec, fw_str_utf8(f->s)) != 0;
    if (f->found && !vs_dc.have_vol) {
        vs_dc.volidx = rd32(f->rec + FW_FIND_VOL);
        vs_dc.have_vol = 1;
    }
    return f->found;
}

static int vs_first_at(uint8_t *rec, uint32_t cluster, const char *dir, uint32_t dlen);

/* find_begin for a folder the cache knows: from its cluster. -1: not possible, f unused. */
static int find_begin_at(struct vs_find *f, uint32_t cluster, const char *dir, uint32_t dlen)
{
    int k;
    f->found = f->has_s = 0;
    if (!(f->rec = fw_malloc(FW_FIND_BYTES))) return -1;
    fw_vol_lock(f->lk, 0);
    fw_vol_get(f->lk, 1);
    if ((k = vs_first_at(f->rec, cluster, dir, dlen)) < 0) {
        fw_vol_unlock(f->lk);
        fw_free(f->rec);
        f->rec = NULL;
        return -1;
    }
    f->found = k > 0;
    return f->found;
}

static void find_end(struct vs_find *f)
{
    if (!f->rec) return;
    if (f->found) fw_find_close(f->rec);
    if (f->has_s) fw_str_destroy(f->s);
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

/* ---- the folder cache ----
 * Apple's resolver (0x27a2b0) finds each component of a path by reading its parent folder from
 * the start, and its buffer cache is a list it searches for every sector, so opening a file under
 * Music costs O(folders in Music) and listing a large library O(folders x folders). While a sync
 * runs, the listing below remembers the first cluster of each folder it meets, and:
 *  - a remembered folder is listed from its cluster, through a cursor opened the way Apple opens
 *    "..": fw_fat_open_dir on a stand-in for the entry;
 *  - the resolver, hooked, starts at the deepest remembered folder above a path's last component
 *    and runs Apple's own loop from there, so it returns the cursor Apple's code would.
 * The cache only holds folders under Music, nothing in them changes during the run, and it is
 * gone when the run ends. All changes to it happen under the volume lock its readers hold. */
#define VS_KCHUNK 16384u

/* The resolver takes '\' and '/' alike (the file layer hands it "B:\iPod_Control/iTunes"); the
 * cache keys use '\'. */
static int vs_sep(char c) { return c == '\\' || c == '/'; }

static uint32_t vs_hash(const char *s, uint32_t n)
{
    uint32_t h = 2166136261u;
    while (n--) { char c = *s++; h ^= (uint8_t)(c == '/' ? '\\' : c); h *= 16777619u; }
    return h ? h : 1u;                       /* 0 marks a free slot */
}

static int vs_keyeq(const char *key, const char *s, uint32_t n)
{
    while (n--) {
        char c = *s++;
        if (*key++ != (c == '/' ? '\\' : c)) return 0;
    }
    return 1;
}

static struct vs_dce *vs_dc_find(const char *k, uint32_t n)
{
    uint32_t h, i;
    if (!vs_dc.tab || !n) return NULL;
    h = vs_hash(k, n);
    for (i = h & (vs_dc.cap - 1); vs_dc.tab[i].hash; i = (i + 1) & (vs_dc.cap - 1))
        if (vs_dc.tab[i].hash == h && vs_dc.tab[i].len == n && vs_keyeq(vs_dc.tab[i].key, k, n))
            return &vs_dc.tab[i];
    return NULL;
}

static void vs_dc_insert(struct vs_dce *tab, uint32_t cap, const struct vs_dce *e)
{
    uint32_t i;
    for (i = e->hash & (cap - 1); tab[i].hash; i = (i + 1) & (cap - 1)) {}
    tab[i] = *e;
}

/* Room for one more folder of up to `len` bytes; called without the volume lock (it allocates). */
static int vs_dc_reserve(uint32_t len)
{
    if (!vs_dc.keys || vs_dc.keys->cap - vs_dc.keys->used < len) {
        struct vs_kchunk *c = fw_malloc((uint32_t)sizeof *c + VS_KCHUNK);
        if (!c) return -1;
        c->next = vs_dc.keys;
        c->used = 0;
        c->cap = VS_KCHUNK;
        vs_dc.keys = c;
    }
    if ((vs_dc.n + 1) * 4 > vs_dc.cap * 3) {
        uint32_t cap = vs_dc.cap ? vs_dc.cap * 2 : 1024, i;
        struct vs_dce *tab = fw_malloc(cap * (uint32_t)sizeof *tab), *old = vs_dc.tab;
        if (!tab) return -1;
        memset(tab, 0, cap * sizeof *tab);
        fw_fat_lock(vs_dc.volidx);
        for (i = 0; i < vs_dc.cap; i++)
            if (old[i].hash) vs_dc_insert(tab, cap, &old[i]);
        vs_dc.tab = tab;
        vs_dc.cap = cap;
        fw_fat_unlock(vs_dc.volidx);
        if (old) fw_free(old);
    }
    return 0;
}

/* Under the volume lock, after vs_dc_reserve(dlen + 1 + name length). */
static void vs_dc_put(const char *dir, uint32_t dlen, const char *name, uint32_t cluster)
{
    struct vs_dce e, *had;
    uint32_t nl = (uint32_t)strlen(name), len = dlen + 1 + nl;
    char *k;
    if (!cluster || !vs_dc.keys || vs_dc.keys->cap - vs_dc.keys->used < len) return;
    k = vs_dc.keys->b + vs_dc.keys->used;
    memcpy(k, dir, dlen);
    k[dlen] = '\\';
    memcpy(k + dlen + 1, name, nl);
    if ((had = vs_dc_find(k, len))) { had->cluster = cluster; return; }
    if ((vs_dc.n + 1) * 4 > vs_dc.cap * 3) return;
    vs_dc.keys->used += len;
    e.hash = vs_hash(k, len);
    e.cluster = cluster;
    e.key = k;
    e.len = len;
    vs_dc_insert(vs_dc.tab, vs_dc.cap, &e);
    vs_dc.n++;
    vs_diag.dc_dirs = vs_dc.n;
}

static void vs_dc_end(void)
{
    struct vs_kchunk *c, *n;
    if (vs_dc.have_vol) fw_fat_lock(vs_dc.volidx);
    vs_dc.on = 0;
    if (vs_dc.have_vol) fw_fat_unlock(vs_dc.volidx);
    if (vs_dc.tab) fw_free(vs_dc.tab);
    for (c = vs_dc.keys; c; c = n) {
        n = c->next;
        fw_free(c);
    }
    vs_dc.tab = NULL;
    vs_dc.keys = NULL;
    vs_dc.cap = vs_dc.n = 0;
}

/* A cursor at "." of the folder whose first cluster is `cluster`, or NULL. Volume lock held. */
static void *vs_open_cluster(void *vol, uint32_t cluster)
{
    uint8_t ent[32];
    void *stand[8], *d;
    const uint8_t *dot;
    memset(ent, 0, sizeof ent);
    memset(stand, 0, sizeof stand);
    ent[11] = 0x10;
    ent[20] = (uint8_t)(cluster >> 16); ent[21] = (uint8_t)(cluster >> 24);
    ent[26] = (uint8_t)cluster; ent[27] = (uint8_t)(cluster >> 8);
    stand[0] = vol;
    stand[1] = ent;
    if (!(d = fw_fat_open_dir(stand))) return NULL;
    /* Apple's ".." path lands on the folder's first entry: it must be the folder's "." */
    dot = ((uint8_t **)d)[1];
    if (!dot || memcmp(dot, ".          ", 11) || !(dot[11] & 0x10u) || fw_fat_cluster(vol, dot) != cluster) {
        fw_fat_release(d);
        return NULL;
    }
    return d;
}

/* Apple's resolver after its first word, run with the same registers and stack. */
__attribute__((naked)) void *vs_resolve_orig(const char *path __attribute__((unused)))
{
    __asm__ volatile("push {r4, r5, r6, r7, lr}\n"
                     "b fw_fat_resolve_rest\n");
}

/* Where a path's walk can start: the deepest cached folder strictly above its last component.
 * Only "X:\..." paths on the cached volume; *cluster gets the folder, the result the rest. */
static const char *vs_dc_start(const char *path, uint32_t *cluster)
{
    const char *p;
    uint32_t n, s;
    char c = path[0];
    struct vs_dce *e;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (!c || path[1] != ':' || (uint32_t)(c - 'A') != vs_dc.volidx || !vs_sep(path[2])) return NULL;
    p = path + 3;
    for (n = 0; p[n] && n < 0x200; n++) {}
    for (s = n; s > 0; s--) {
        if (!vs_sep(p[s - 1]) || !p[s]) continue;
        if ((e = vs_dc_find(p, s - 1))) {
            *cluster = e->cluster;
            return p + s;
        }
    }
    return NULL;
}

/* Apple's resolver loop (0x27a334..0x27a3f4) from a cached folder instead of the root. */
__attribute__((noinline)) static void *vs_resolve_at(const char *path, const char *rest, uint32_t cluster)
{
    char name[264];
    uint32_t scratch = 0;
    void *vol = fw_fat_vol(vs_dc.volidx), *cur, *ent, *up;
    if (!vol || !(cur = vs_open_cluster(vol, cluster))) {
        vs_diag.dc_fallbacks++;
        return vs_resolve_orig(path);
    }
    vs_diag.dc_starts++;
    while (*rest) {
        rest = fw_fat_component(name, &scratch, rest);
        if (!rest) { fw_fat_release(cur); return NULL; }
        if (fw_fat_is_dot(name, &scratch)) continue;
        if (!(ent = fw_fat_iter(NULL, cur, name, &scratch, 0))) { fw_fat_release(cur); return NULL; }
        if (fw_fat_is_dotdot(name, &scratch)) {
            up = fw_fat_open_dir(ent);
            fw_fat_release(cur);
            if (!up) { fw_fat_release(ent); return NULL; }
            cur = up;
            fw_fat_release(ent);
        } else {
            fw_fat_release(cur);
            cur = ent;
        }
    }
    return cur;
}

/* 0x27a2b0 comes here (its first word is a branch). The caller holds the volume lock. */
void *vs_resolve_hook(const char *path)
{
    const char *rest;
    uint32_t cl;
    if (vs_dc.on && path) {
        if (!vs_diag.dc_path[0]) {
            uint32_t i;
            for (i = 0; path[i] && i < sizeof vs_diag.dc_path - 1; i++) vs_diag.dc_path[i] = path[i];
        }
        if ((rest = vs_dc_start(path, &cl))) return vs_resolve_at(path, rest, cl);
        vs_diag.dc_misses++;
    }
    return vs_resolve_orig(path);
}

/* ---- listing a folder ---- */
/* After fw_fat_fill: a folder's first cluster goes into the cache under dir\name, read from the
 * entry object before the entry lets it go. Volume lock held. */
static void vs_note(const uint8_t *rec, void **ent, const char *dir, uint32_t dlen)
{
    const char *nm = (const char *)rec + FW_FIND_NAME;
    if (!vs_dc.on || !dir || !(rec[FW_FIND_ATTR] & 0x10u) || (rec[FW_FIND_ATTR] & 0x08u) ||
        (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2]))))
        return;
    vs_dc_put(dir, dlen, nm, fw_fat_cluster(ent[0], ent[1]));
}

/* Apple's find_next (0x27b07c), noting folders on the way. 1: an entry, 0: no more. */
static int vs_next(uint8_t *rec, const char *dir, uint32_t dlen)
{
    void **ent, *vol, **d = *(void ***)(rec + FW_FIND_DIR);
    uint32_t vi;
    if (!d || !(vol = fw_fat_vol(rd32(rec + FW_FIND_VOL)))) return 0;
    if (dir && vs_dc.on && vs_dc_reserve(dlen + 1 + 0x104) < 0) dir = NULL;
    vi = rd16((const uint8_t *)d[0] + FW_VOL_INDEX);
    fw_fat_lock(vi);
    ent = fw_fat_iter(*(void **)(rec + FW_FIND_ENTRY), d, (const char *)rec + FW_FIND_PAT, rec + 309, 1);
    if (!ent) {
        fw_fat_unlock(vi);
        return 0;
    }
    *(void ***)(rec + FW_FIND_ENTRY) = ent;
    fw_fat_fill(rec);
    vs_note(rec, ent, dir, dlen);
    fw_fat_unref(ent[1]);
    ent[1] = fw_fat_entry_new();
    fw_fat_unlock(vi);
    return 1;
}

/* Apple's find_first on a cached folder: the cursor comes from the cluster, not the path.
 * 1: an entry, 0: none, -1: not possible (rec untouched by Apple's code, nothing to close). */
static int vs_first_at(uint8_t *rec, uint32_t cluster, const char *dir, uint32_t dlen)
{
    void *vol, *d, **ent;
    uint32_t vi = vs_dc.volidx;
    if (!(vol = fw_fat_vol(vi)) || vs_dc_reserve(dlen + 1 + 0x104) < 0) return -1;
    memset(rec, 0, FW_FIND_BYTES);
    memset(rec + FW_FIND_HANDLE, 0xff, 4);
    memcpy(rec + FW_FIND_PAT, "*.*", 4);
    fw_fat_lock(vi);
    if (!(d = vs_open_cluster(vol, cluster))) {
        fw_fat_unlock(vi);
        return -1;
    }
    if (!(ent = fw_fat_iter(NULL, d, (const char *)rec + FW_FIND_PAT, rec + 309, 1))) {
        fw_fat_release(d);
        fw_fat_unlock(vi);
        return -1;
    }
    *(void **)(rec + FW_FIND_DIR) = d;
    *(void ***)(rec + FW_FIND_ENTRY) = ent;
    memcpy(rec + FW_FIND_VOL, &vi, 4);
    fw_fat_fill(rec);
    vs_note(rec, ent, dir, dlen);
    fw_fat_unref(ent[1]);
    ent[1] = fw_fat_entry_new();
    fw_fat_unlock(vi);
    return 1;
}

/* ---- libsync port layer ---- */
#define VS_NFD 6
struct vs_file {
    uint32_t rec[0x108 / 4];   /* the path record stays with the open file */
    uint32_t fh[0x30 / 4];
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    uint32_t size, pos;
#else
    long size, pos;
#endif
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
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    if ((uint32_t)n > f->size - f->pos) n = (long)(f->size - f->pos);
#else
    if (n > f->size - f->pos) n = f->size - f->pos;
#endif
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
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    if (!f || off < 0 || (uint32_t)off > f->size || fw_file_seek(f->fh, 0, (uint64_t)off)) return -1;
#else
    if (!f || off < 0 || off > f->size || fw_file_seek(f->fh, 0, (uint64_t)off)) return -1;
#endif
    f->pos = off;
    return off;
}

long ls_fsize(int fd)
{
    struct vs_file *f = fd_get(fd);
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    /* libsync's signed-length tag reader only needs the metadata prefix. Keep
     * large FAT file sizes unsigned internally, but don't overflow its limit. */
    return f ? (long)(f->size > 0x7fffffffu ? 0x7fffffffu : f->size) : -1;
#else
    return f ? f->size : -1;
#endif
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

/* ---- vart.c's port ---- */
void *art_malloc(uint32_t n) { return fw_malloc(n); }
void art_free(void *p) { fw_free(p); }

/* An existing file opened to write in place (the thumbnails' slots), its size known for seeks. */
int art_open_rw(const char *path)
{
    uint32_t size;
    int i = fd_take(path), dir = 0, rc;
    struct vs_file *f;
    if (i < 0) return -1;
    f = &fds[i];
    if (vs_stat((const char *)f->rec + 4, &size, NULL, &dir) != 0 || dir) return -1;
    if ((rc = fw_file_open_rw(f->rec, f->fh, 0x8000, FW_TYPE_DATA))) { vs_diag.err[E_OPEN_RW] = rc; return -1; }
    f->used = f->write = 1;
    f->size = (long)size;
    return i;
}

int art_stat(const char *path, uint32_t *size, uint32_t *mtime)
{
    char p[0x104];
    int dir = 0;
    return vs_ospath(p, path, sizeof p) && vs_stat(p, size, mtime, &dir) == 0 && !dir ? 0 : -1;
}

int art_mkdir(const char *path)
{
    char p[0x104];
    if (!vs_ospath(p, path, sizeof p)) return -1;
    return vol_call(FW_VOL_MKDIR, p, NULL) ? -1 : 0;
}

/* ---- vphoto.c's port ---- */
int vp_open_rw(const char *path) { return art_open_rw(path); }

/* The folder cache (vs_dc) for the listing only: Photos is written once the listing is done, and the
 * cache may hold no folder that changes while it is on. */
void vp_listing(int on)
{
    if (on) vs_dc.on = vs_dc.have_vol;
    else vs_dc_end();
}
int vp_mkdir(const char *path) { return art_mkdir(path); }
uint32_t vp_usec(void) { return FW_USEC; }
int vp_hold(void) { return !(FW_GPIOA_IN & FW_HOLD_BIT); }

int vp_stat(const char *path, uint32_t *size, uint32_t *mtime)
{
    char p[0x104];
    int dir = 0;
    if (!vs_ospath(p, path, sizeof p) || vs_stat(p, size, mtime, &dir) != 0) return -1;
    return dir ? 1 : 0;
}

static void vs_folder_listed(void);
struct vs_dent { char *name; uint32_t size, mtime; int dir; };
struct vs_dir {
    struct vs_dent *e;
    int n, cap, i;
    uint32_t flacs, others;    /* audio files the iPod cannot play: left out, passed over */
    int music, read;           /* a Music folder; listed by a reader (not just opened to test) */
};

/* For the run's report (vsync_report.h): what the Music listing left out, counted once per folder
 * read, and the first files the update could not read. */
static struct {
    uint32_t flacs, others;
    int names;
    char name[VS_REPORT_NAMES][VS_REPORT_NAME];
} vs_left;

static void vs_skipped(const char *path)
{
    char *d;
    size_t n = strlen(path);
    if (vs_left.names >= VS_REPORT_NAMES) return;
    d = vs_left.name[vs_left.names++];
    if (n > VS_REPORT_NAME - 1) {               /* the end of the path says the most */
        memcpy(d, "...", 3);
        d += 3;
        path += n - (VS_REPORT_NAME - 4);
        n = VS_REPORT_NAME - 4;
    }
    memcpy(d, path, n);
    d[n] = 0;
}

/* The listing's fingerprint (FNV-1a, 64 bits): every folder libsync lists and every entry in it
 * (the FLAC files it leaves out too), in the order the drive gives them. A file added, removed,
 * renamed, moved, rewritten or touched changes it. */
static struct { uint64_t h; uint32_t n; } vs_fp;
static void vs_fp_add(const char *s, uint32_t len, uint32_t size, uint32_t mtime, int kind)
{
    uint64_t h = vs_fp.h;
    uint8_t tail[9];
    uint32_t i;
    for (i = 0; i < len; i++) { h ^= (uint8_t)s[i]; h *= 0x100000001b3ull; }
    for (i = 0; i < 4; i++) { tail[i] = (uint8_t)(size >> (8 * i)); tail[4 + i] = (uint8_t)(mtime >> (8 * i)); }
    tail[8] = (uint8_t)kind;
    for (i = 0; i < 9; i++) { h ^= tail[i]; h *= 0x100000001b3ull; }
    vs_fp.h = h;
    vs_fp.n++;
}

void ls_closedir(void *v)
{
    struct vs_dir *d = v;
    int i;
    if (d->music && d->read) {
        vs_left.flacs += d->flacs;
        vs_left.others += d->others;
    }
    for (i = 0; i < d->n; i++) fw_free(d->e[i].name);
    if (d->e) fw_free(d->e);
    fw_free(d);
}

void *ls_opendir(const char *path)
{
    char pat[0x110];
    struct vs_find f;
    struct vs_dir *d;
    struct vs_dce *c;
    int k = -1, n, bad = 0;
    if (vs_hidden_folder(path) || !vs_ospath(pat, path, 0x104)) return NULL;
    n = (int)strlen(pat);
    if (!(d = fw_malloc(sizeof *d))) return NULL;
    memset(d, 0, sizeof *d);
    d->music = vs_in_music(path);
    if (vs_dc.on && (c = vs_dc_find(pat, (uint32_t)n)) && (k = find_begin_at(&f, c->cluster, pat, (uint32_t)n)) >= 0)
        vs_diag.dc_by_cluster++;
    if (k < 0) {
        vs_strcpy(pat + n, n ? "\\*.*" : "*.*");
        k = find_begin(&f, pat);
        pat[n] = 0;
        vs_diag.dc_by_path++;
    }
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
        if ((attr & 0x08u) || (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2]))))
            continue;
        if (!(attr & 0x10u) && vs_hidden_file(nm)) {
            /* left out, but in the fingerprint: FLAC files copied alone still make a run (and a report) */
            d->flacs++;
            vs_fp_add(nm, (uint32_t)len, rd32(f.rec + FW_FIND_SIZE),
                      vs_dos_time(rd16(f.rec + FW_FIND_DATE), rd16(f.rec + FW_FIND_TIME)), 3);
            continue;
        }
        if (!(attr & 0x10u) && vs_unplayable_audio(nm)) d->others++;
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
    } while (vs_next(f.rec, pat, (uint32_t)n));
    find_end(&f);
    if (bad) { ls_closedir(d); return NULL; }
    vs_fp_add(pat, (uint32_t)n, 0, 0, 2);
    vs_folder_listed();
    for (k = 0; k < d->n; k++)
        vs_fp_add(d->e[k].name, (uint32_t)strlen(d->e[k].name), d->e[k].size, d->e[k].mtime, d->e[k].dir);
    return d;
}

int ls_readdir(void *v, struct ls_dirent *e)
{
    struct vs_dir *d = v;
    d->read = 1;
    if (d->i >= d->n) return 0;
    e->name = d->e[d->i].name;
    e->is_dir = d->e[d->i].dir;
    e->size = d->e[d->i].size;
    e->mtime = d->e[d->i].mtime;
    d->i++;
    return 1;
}

/* Merge sort (vs_msort) with a buffer from the heap, heapsort when there is no memory for it.
 * Every comparator libsync and vstream.c sort with is a total order, so both give the same result. */
void ls_qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    uint8_t *b = base, tmp[64], *t;
    size_t start, end, root, child;
    if (n < 2) return;
    if (n * size <= 0x400000u && (t = fw_malloc((uint32_t)(n * size)))) {
        if (vs_msort(b, t, n, size, cmp) != b) memcpy(b, t, n * size);
        fw_free(t);
        return;
    }
    if (size > sizeof tmp) return;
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

/* ---- the progress screen ----
 * A run longer than 1.5 s shows "Updating Library" with what it is doing (vsync_screen.h), at
 * most four frames a second, over the display's layer 0, and puts the screen it found back at
 * the end. Nothing is drawn while the display is presenting another frame (no waiting on it), or
 * before the firmware has built its display. */
static struct {
    uint32_t t0, last;
    uint16_t *saved;
    int shown;
    uint32_t folders;
} vs_ui;

static int vs_screen(uint8_t **srv, uint16_t **fb, int *layer)
{
    uint8_t *l;
    if (!(FW_DISP_GUARD & 1u) || (*layer = (int)FW_DISP_LAYER) < 0 || *layer >= 11) return 0;
    *srv = FW_DISP_SERVER;
    l = *srv + 0x110 + 0x90 * *layer;
    if (!l[0]) return 0;                             /* the layer is not set up */
    *fb = *(uint16_t **)(void *)(l + 4);
    return *fb && !rd32(*srv + FW_DISP_BOUND);
}

static void vs_present(uint8_t *srv, int layer)
{
    static const int32_t all[4] = { 0, 0, VS_H, VS_W };   /* top, left, bottom, right */
    fw_disp_bind(srv, layer);
    fw_disp_dirty(srv, layer, all);
    fw_disp_flush(srv, layer);
}

static void vs_progress(const char *doing, uint32_t num, uint32_t den, int now_or_never)
{
    uint8_t *srv;
    uint16_t *fb;
    int layer;
    uint32_t t = FW_USEC;
    if (t - vs_ui.t0 < 1500000u) return;             /* quick runs leave the screen alone */
    if (!now_or_never && vs_ui.shown && t - vs_ui.last < 250000u) return;
    if (!vs_screen(&srv, &fb, &layer)) return;
    if (!vs_ui.shown) {
        vs_ui.shown = 1;
        if ((vs_ui.saved = fw_malloc(VS_W * VS_H * 2u))) memcpy(vs_ui.saved, fb, VS_W * VS_H * 2u);
    }
    vs_draw_progress(fb, doing, num, den);
    vs_present(srv, layer);
    vs_ui.last = t;
    vs_diag.screens++;
}

static void vs_progress_begin(void)
{
    memset(&vs_ui, 0, sizeof vs_ui);
    vs_ui.t0 = FW_USEC;
}

static void vs_progress_end(void)
{
    uint8_t *srv;
    uint16_t *fb;
    int layer;
    if (vs_ui.shown && vs_ui.saved && vs_screen(&srv, &fb, &layer)) {
        memcpy(fb, vs_ui.saved, VS_W * VS_H * 2u);
        vs_present(srv, layer);
    }
    if (vs_ui.saved) fw_free(vs_ui.saved);
    vs_ui.saved = NULL;
    vs_ui.shown = 0;
}

static void vs_folder_listed(void)
{
    vs_ui.folders++;
    vs_progress("Checking for new music", vs_ui.folders, 0, 0);
}

/* vstream.c's write pass, every 256 tracks. */
static void vs_write_tick(uint32_t done, uint32_t total)
{
    vs_progress("Saving library", done, total, 0);
}

/* vart.c, before each cover it reads. */
void art_progress(uint32_t done, uint32_t total)
{
    vs_progress("Adding artwork", done, total, 0);
}

/* vphoto.c, before each photo it decodes: "Adding Photos", n of m and the time left. */
void vp_progress(uint32_t done, uint32_t total, uint32_t secs_left)
{
    uint8_t *srv;
    uint16_t *fb;
    int layer;
    uint32_t t = FW_USEC;
    if (t - vs_ui.t0 < 1500000u) return;
    if (vs_ui.shown && t - vs_ui.last < 250000u && done < total) return;
    if (!vs_screen(&srv, &fb, &layer)) return;
    if (!vs_ui.shown) {
        vs_ui.shown = 1;
        if ((vs_ui.saved = fw_malloc(VS_W * VS_H * 2u))) memcpy(vs_ui.saved, fb, VS_W * VS_H * 2u);
    }
    vs_draw_photos(fb, done, total, secs_left);
    vs_present(srv, layer);
    vs_ui.last = t;
    vs_diag.screens++;
}

void ls_status(const char *msg)
{
    size_t i;
    uint32_t a = 0, b = 0;
    for (i = 0; msg[i] && i < sizeof vs_diag.status - 1; i++) vs_diag.status[i] = msg[i];
    vs_diag.status[i] = 0;
    if (vs_has(msg, "Reading tags ")) {              /* "Reading tags DONE/TODO" */
        for (i = 13; msg[i] >= '0' && msg[i] <= '9'; i++) a = a * 10 + (uint32_t)(msg[i] - '0');
        if (msg[i] == '/') for (i++; msg[i] >= '0' && msg[i] <= '9'; i++) b = b * 10 + (uint32_t)(msg[i] - '0');
        vs_progress("Adding songs", a, b, 0);
    } else if (vs_has(msg, "Writing")) {
        vs_progress("Saving library", 0, 0, 1);
    }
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

/* ---- when the sync runs ----
 * After the iPod leaves disk mode (the loader's reload at 0x1ed2d0 comes through vs_usb_hook):
 * always. At boot: only if the volume's free-cluster count or next-free hint, or the database's
 * size or time, moved since the last run; any write by the iPod, a computer or a card reader
 * moves them, a rename alone does not (see README). When it runs, the Music listing comes first:
 * if its fingerprint and the database are those of the last run, nothing more is read. What the
 * last run saw is kept in iPod_Control\iTunes\MusicFolderSync.check, rewritten in place so that
 * keeping it moves nothing. */
struct vs_check {
    uint32_t magic, version;
    uint32_t fp_lo, fp_hi, entries;
    uint32_t db_size, db_mtime;
    uint32_t fs_free, fs_hint0, fs_hint1;
    uint32_t boots;            /* boots skipped since the last listing */
    uint32_t sum;
};
#define VS_CHECK       "/iPod_Control/iTunes/MusicFolderSync.check"
#define VS_CHECK_MAGIC 0x4b435356u          /* 'VSCK' */
#define VS_CHECK_VER   2u
#define VS_LIST_EVERY  8u                   /* a boot lists Music at least this often */

static struct vs_check vs_last;             /* the check file as this run found it */
static int vs_have_last;
static int vs_check_current;                /* the check file holds what this run left: refresh its hints */
static uint32_t vs_db_size, vs_db_mtime;    /* the database before this run */

static uint32_t vs_check_sum(const struct vs_check *c)
{
    const uint32_t *w = (const uint32_t *)c;
    uint32_t s = 0x5a17c0deu, i;
    for (i = 0; i < offsetof(struct vs_check, sum) / 4; i++) s = (s ^ w[i]) * 16777619u;
    return s;
}

static int vs_check_read(struct vs_check *c)
{
    int fd = ls_open_r(VS_CHECK), ok;
    if (fd < 0) return 0;
    ok = ls_fsize(fd) == (long)sizeof *c && ls_read(fd, c, (long)sizeof *c) == (long)sizeof *c;
    ls_close(fd);
    return ok && c->magic == VS_CHECK_MAGIC && c->version == VS_CHECK_VER && c->sum == vs_check_sum(c);
}

/* Overwrites the file in place when it has this size; else creates it. 0 in place, 1 created. */
static int vs_write_inplace(const char *path, const void *data, long n)
{
    uint32_t size;
    int i = fd_take(path), dir = 0, ok, rc;
    struct vs_file *f;
    if (i < 0) return -1;
    f = &fds[i];
    if (vs_stat((const char *)f->rec + 4, &size, NULL, &dir) == 0 && !dir && size == (uint32_t)n) {
        if ((rc = fw_file_open_rw(f->rec, f->fh, 0x8000, FW_TYPE_DATA))) { vs_diag.err[E_OPEN_RW] = rc; return -1; }
        f->used = f->write = 1;
        f->size = n;
        ok = ls_write(i, data, n) == n;
        return ls_close(i) == 0 && ok ? 0 : -1;
    }
    if ((i = ls_open_w(path)) < 0) return -1;
    ok = ls_write(i, data, n) == n;
    return ls_close(i) == 0 && ok ? 1 : -1;
}

/* The FAT volume's free clusters and next-free hints (0x1f4, 0x1ec, 0x1f0 of the volume, set from
 * FSInfo at mount and kept by every allocation). */
static void vs_fs_stats(struct vs_check *c)
{
    const uint8_t *vol;
    c->fs_free = c->fs_hint0 = c->fs_hint1 = 0;
    if (!vs_dc.have_vol || !(vol = fw_fat_vol(vs_dc.volidx))) return;
    fw_fat_lock(vs_dc.volidx);
    c->fs_free = rd32(vol + 0x1f4);
    c->fs_hint0 = rd32(vol + 0x1ec);
    c->fs_hint1 = rd32(vol + 0x1f0);
    fw_fat_unlock(vs_dc.volidx);
}

/* vstream.c's st_unchanged: the listing just made against the last run's. */
static int vs_listing_unchanged(void)
{
    vs_diag.fp_lo = (uint32_t)vs_fp.h;
    vs_diag.fp_entries = vs_fp.n;
    if (!vs_have_last || vs_last.fp_lo != (uint32_t)vs_fp.h || vs_last.fp_hi != (uint32_t)(vs_fp.h >> 32) ||
        vs_last.entries != vs_fp.n || vs_last.db_size != vs_db_size || vs_last.db_mtime != vs_db_mtime)
        return 0;
    vs_diag.trigger = VS_T_LISTING;
    return 1;
}

/* After a run that ended well: what it saw, for the next one. */
static void vs_check_save(void)
{
    struct vs_check c;
    uint32_t size = 0, mtime = 0;
    int k;
    if (vs_stat(VS_DB_OS, &size, &mtime, NULL)) return;
    memset(&c, 0, sizeof c);
    c.magic = VS_CHECK_MAGIC;
    c.version = VS_CHECK_VER;
    c.fp_lo = (uint32_t)vs_fp.h;
    c.fp_hi = (uint32_t)(vs_fp.h >> 32);
    c.entries = vs_fp.n;
    c.db_size = size;
    c.db_mtime = mtime;
    for (k = 0; k < 2; k++) {
        vs_fs_stats(&c);
        c.sum = vs_check_sum(&c);
        vs_diag.fs_saved[0] = c.fs_free; vs_diag.fs_saved[1] = c.fs_hint0; vs_diag.fs_saved[2] = c.fs_hint1;
        if (vs_have_last && !memcmp(&c, &vs_last, sizeof c)) return;
        /* a new file takes a cluster: write it again with the volume as it is now */
        if (vs_write_inplace(VS_CHECK, &c, (long)sizeof c) != 1) break;
    }
    vs_diag.check_saved++;
}

/* The album art step, after the songs: its own scratch (the music sync's is free again), while
 * the folder cache still makes opening files in album folders cheap. */
static void vs_art_run(int db_changed)
{
    uint32_t t0 = FW_USEC, memsz = 0, heap = vs_diag.heap_free;
    void *mem = vs_scratch(&memsz);
    int i;
    vs_diag.heap_free = heap;                       /* the music sync's figure stays */
    if (!mem) {
        vs_diag.art_rc = 2;
        return;
    }
    vs_diag.art_rc = art_sync("", db_changed, mem, memsz, &vs_diag.art) < 0 ? -1 : 0;
    for (i = 0; i < VS_NFD; i++)
        if (fds[i].used) ls_close(i);
    fw_free(mem);
    vs_diag.art_memsz = memsz;
    vs_diag.art_usec = FW_USEC - t0;
}

/* ---- the report and the notice ----
 * A run that reached the Music folder and found changes or a problem leaves "GaryOS Sync
 * Report.txt" at the top of the drive (vsync_report.h). It is written before the check file is
 * saved, so writing it never counts as a change, and the same text is not written again. When
 * songs were left out or the library could not be updated, the screen says so for 4 s. */
#define VS_NOTICE_USEC 4000000u

static void vs_report_write(const struct vs_report *rep)
{
    char *buf = fw_malloc(2u * VS_REPORT_MAX), *old;
    uint32_t n;
    int fd, same = 0;
    if (!buf) {
        vs_diag.report_rc = -2;
        return;
    }
    old = buf + VS_REPORT_MAX;
    n = vs_report_text(buf, VS_REPORT_MAX, rep);
    if ((fd = ls_open_r(VS_REPORT_FILE)) >= 0) {
        same = ls_fsize(fd) == (long)n && ls_read(fd, old, (long)n) == (long)n && !memcmp(old, buf, n);
        ls_close(fd);
    }
    vs_diag.report_len = n;
    vs_diag.report_rc = same ? 2 : vs_write_inplace(VS_REPORT_FILE, buf, (long)n);
    fw_free(buf);
}

static void vs_notice(const struct vs_report *rep)
{
    char lines[3][VS_NOTICE_LINE];
    const char *const l[3] = { lines[0], lines[1], lines[2] };
    uint8_t *srv;
    uint16_t *fb;
    int layer;
    uint32_t t0 = FW_USEC;
    if (!vs_report_notice(rep, lines)) return;
    while (!vs_screen(&srv, &fb, &layer))            /* the display may be presenting a frame */
        if (FW_USEC - t0 > 500000u) return;
    if (!vs_ui.shown) {
        vs_ui.shown = 1;
        if ((vs_ui.saved = fw_malloc(VS_W * VS_H * 2u))) memcpy(vs_ui.saved, fb, VS_W * VS_H * 2u);
    }
    vs_draw_notice(fb, vs_report_title(rep, lines), l, VS_NOTICE_HINT);
    vs_present(srv, layer);
    vs_diag.notices++;
    for (t0 = FW_USEC; FW_USEC - t0 < VS_NOTICE_USEC;) {}
}

/* The music sync's report is written with the photo step's, once both have run (vs_report_flush). */
static struct { int want, outcome, db_code; const struct ls_result *r; } vs_rq;

static void vs_report_run(int outcome, int db_code, const struct ls_result *r)
{
    vs_rq.want = 1;
    vs_rq.outcome = outcome;
    vs_rq.db_code = db_code;
    vs_rq.r = r;
}

/* photo: the photo step's part is due (changes or a problem); music: a Music folder is there. */
static void vs_report_flush(int photo, int music)
{
    struct vs_report rep;
    int i;
    if (!vs_rq.want && !photo) return;
    memset(&rep, 0, sizeof rep);
    if (vs_rq.want) {
        rep.outcome = vs_rq.outcome;
        rep.db_code = vs_rq.db_code;
        rep.r = vs_rq.r;
        rep.art_rc = vs_diag.art_rc;
        rep.art = &vs_diag.art;
        rep.flacs = vs_diag.flacs_left = vs_left.flacs;
        rep.others = vs_diag.others_left = vs_left.others;
        rep.names = vs_left.names;
        for (i = 0; i < vs_left.names; i++) rep.name[i] = vs_left.name[i];
        rep.music = VS_MUSIC_REPORTED;
    } else {
        rep.music = music ? VS_MUSIC_SAME : VS_MUSIC_NONE;
    }
    if (photo) {
        rep.photo = &vs_diag.photo;
        rep.photo_rc = vs_diag.photo_rc;
    }
    vs_progress_begin();
    vs_report_write(&rep);
    vs_notice(&rep);
    vs_progress_end();
    vs_rq.want = 0;
}

static void vs_sync_run(int usb, int art_current)
{
    static struct ls_opts o;
    static struct ls_result r;
    uint32_t t0 = FW_USEC, memsz = 0, mtime = 0, size = 0, salt;
    void *mem;
    int rc = -1, i, k, music;

    vs_diag.runs++;
    vs_diag.status[0] = 0;
    vs_diag.dc_dirs = vs_diag.dc_by_cluster = vs_diag.dc_by_path = 0;
    vs_diag.dc_starts = vs_diag.dc_misses = vs_diag.dc_fallbacks = 0;
    vs_diag.dc_path[0] = 0;
    vs_diag.trigger = VS_T_SYNC;
    vs_diag.usb = (uint32_t)usb;
    vs_diag.report_rc = 3;
    memset(&vs_left, 0, sizeof vs_left);
    {
        uint8_t *srv = (FW_DISP_GUARD & 1u) ? FW_DISP_SERVER : NULL;
        vs_diag.disp_server = (uint32_t)(uintptr_t)srv;
        if (srv) {
            vs_diag.disp_bound = rd32(srv + 0x6c4) | FW_DISP_LAYER << 24;
            vs_diag.disp_valid = 0;
            for (i = 0; i < 11; i++) if (srv[0x110 + 0x90 * i]) vs_diag.disp_valid |= 1u << i;
            for (i = 0; i < 3; i++) vs_diag.disp_fb[i] = rd32(srv + 0x110 + 0x90 * i + 4);
        }
    }
    memset(&vs_diag.r, 0, sizeof vs_diag.r);
    music = vs_dir_exists("Music", &mtime);
    vs_diag.seed_rc = k = vs_database(music, t0 ^ mtime, &size, &mtime);
    if (!music || k < 0) {
        vs_diag.rc = !music ? 1 : 3;
        if (music) vs_report_run(VS_OUT_DATABASE, k, NULL);
        return;
    }
    vs_db_size = size;
    vs_db_mtime = mtime;
    vs_have_last = vs_check_read(&vs_last);
    {
        struct vs_check now;
        vs_fs_stats(&now);
        vs_diag.fs_start[0] = now.fs_free; vs_diag.fs_start[1] = now.fs_hint0; vs_diag.fs_start[2] = now.fs_hint1;
    }
    if (!usb && vs_have_last) {
        struct vs_check now = vs_last;
        vs_fs_stats(&now);
        vs_diag.fs_free = now.fs_free;
        if (now.fs_free == vs_last.fs_free && now.fs_hint0 == vs_last.fs_hint0 && now.fs_hint1 == vs_last.fs_hint1 &&
            size == vs_last.db_size && mtime == vs_last.db_mtime && vs_last.boots + 1 < VS_LIST_EVERY && art_current) {
            /* nothing allocated since: count the boot (in place, so the volume stays as it is) */
            now.boots = vs_last.boots + 1;
            now.sum = vs_check_sum(&now);
            vs_diag.check_saved += vs_write_inplace(VS_CHECK, &now, (long)sizeof now) == 0;
            vs_check_current = 1;
            vs_diag.trigger = VS_T_VOLUME;
            vs_diag.rc = 0;
            vs_diag.usec = FW_USEC - t0;
            return;
        }
    }
    if (!(mem = vs_scratch(&memsz))) {
        vs_diag.rc = 2;
        vs_report_run(VS_OUT_NO_MEMORY, 0, NULL);
        return;
    }
    vs_diag.mem_base = (uint32_t)(uintptr_t)mem;
    vs_dc.on = vs_dc.have_vol;
    st_unchanged = vs_listing_unchanged;
    st_tick = vs_write_tick;
    st_skip = vs_skipped;
    vs_progress_begin();
    vs_ui.t0 = t0;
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
        vs_fp.h = 0xcbf29ce484222325ull;
        vs_fp.n = 0;
        memset(&vs_left, 0, sizeof vs_left);
        art_begin();                                /* the album folders, as the listing meets them */
        o.album_cb = art_album;
        rc = ls_sync_stream(&o, mem, memsz, &r);
        for (i = 0; i < VS_NFD; i++)
            if (fds[i].used) ls_close(i);
        if (rc >= 0 || !vs_has(r.msg, "duplicate dbid")) break;
    }
    fw_free(mem);
    if (rc >= 0) vs_art_run(r.wrote);
    art_end();
    vs_dc_end();
    if (rc < 0 || vs_diag.trigger != VS_T_LISTING)   /* an unchanged listing: the last report stands */
        vs_report_run(rc < 0 ? VS_OUT_FAILED : VS_OUT_SYNCED, 0, &r);
    if (rc >= 0) { vs_check_save(); vs_check_current = 1; }
    vs_progress_end();
    vs_diag.rc = rc < 0 ? -1 : 0;
    vs_diag.r = r;
    vs_diag.memsz = memsz;
    vs_diag.usec = FW_USEC - t0;
}

/* ---- photos ----
 * After the music sync, with its scratch free and the folder cache gone (the photo step writes in
 * the Photos folder it lists, which the cache must not hold). When it runs is decided as for the
 * music, with a check file of its own: after disk mode always; at a start only when the volume's
 * hints or the Photo Database moved, photos were left for later, or every eighth start. vp_sync()
 * then compares the Photos listing with the last run's and reads nothing more when they match. */
struct vs_pcheck {
    uint32_t magic, version;
    struct vp_check vp;
    uint32_t fs_free, fs_hint0, fs_hint1, boots, sum;
};
#define VS_PCHECK       "/iPod_Control/iTunes/PhotoFolderSync.check"
#define VS_PCHECK_MAGIC 0x4b435056u         /* 'VPCK' */
#define VS_PCHECK_VER   1u

static struct vs_pcheck vs_plast;
static int vs_pcheck_current, vs_photo_report;

static uint32_t vs_pcheck_sum(const struct vs_pcheck *c)
{
    const uint32_t *w = (const uint32_t *)c;
    uint32_t s = 0x9e3779b9u, i;
    for (i = 0; i < offsetof(struct vs_pcheck, sum) / 4; i++) s = (s ^ w[i]) * 16777619u;
    return s;
}

static int vs_pcheck_read(struct vs_pcheck *c)
{
    int fd = ls_open_r(VS_PCHECK), ok;
    if (fd < 0) return 0;
    ok = ls_fsize(fd) == (long)sizeof *c && ls_read(fd, c, (long)sizeof *c) == (long)sizeof *c;
    ls_close(fd);
    return ok && c->magic == VS_PCHECK_MAGIC && c->version == VS_PCHECK_VER && c->sum == vs_pcheck_sum(c);
}

static void vs_pcheck_write(struct vs_pcheck *c)
{
    struct vs_check v;
    c->magic = VS_PCHECK_MAGIC;
    c->version = VS_PCHECK_VER;
    vs_fs_stats(&v);
    c->fs_free = v.fs_free;
    c->fs_hint0 = v.fs_hint0;
    c->fs_hint1 = v.fs_hint1;
    c->sum = vs_pcheck_sum(c);
    if (vs_write_inplace(VS_PCHECK, c, (long)sizeof *c) >= 0) vs_pcheck_current = 1;
}

static void vs_photo_run(int usb)
{
    struct vs_pcheck now;
    struct vp_check out;
    uint32_t t0 = FW_USEC, memsz = 0, ds = 0, dm = 0;
    int have_last, rc, i;
    void *mem;
    vs_diag.photo_rc = 1;
    vs_diag.photo_trigger = VS_T_SYNC;
    vs_pcheck_current = vs_photo_report = 0;
    memset(&vs_diag.photo, 0, sizeof vs_diag.photo);
    if (!vs_dir_exists("Photos", NULL)) return;      /* no Photos folder: no Photo Database of ours either */
    have_last = vs_pcheck_read(&vs_plast);
    if (!usb && have_last) {
        struct vs_check v;
        vs_fs_stats(&v);
        if (vp_stat(VP_DB, &ds, &dm) != 0) ds = dm = 0;
        if (v.fs_free == vs_plast.fs_free && v.fs_hint0 == vs_plast.fs_hint0 && v.fs_hint1 == vs_plast.fs_hint1 &&
            ds == vs_plast.vp.db_size && dm == vs_plast.vp.db_mtime && !vs_plast.vp.pending && vs_plast.boots + 1 < VS_LIST_EVERY) {
            now = vs_plast;
            now.boots++;
            vs_pcheck_write(&now);
            vs_diag.photo_trigger = VS_T_VOLUME;
            vs_diag.photo_usec = FW_USEC - t0;
            return;
        }
    }
    if (!(mem = vs_scratch(&memsz))) {
        vs_diag.photo_rc = 2;
        vs_photo_report = 1;
        return;
    }
    vs_progress_begin();
    rc = vp_sync("", mem, memsz, have_last ? &vs_plast.vp : NULL, &out, &vs_diag.photo);
    for (i = 0; i < VS_NFD; i++)
        if (fds[i].used) ls_close(i);
    fw_free(mem);
    vs_progress_end();
    vs_diag.photo_rc = rc < 0 ? -1 : 0;
    vs_diag.photo_memsz = memsz;
    vs_diag.photo_hold = (uint32_t)vp_hold();
    if (vs_diag.photo.listed) vs_diag.photo_trigger = VS_T_LISTING;
    if (rc >= 0) {
        memset(&now, 0, sizeof now);
        now.vp = vs_diag.photo_check = out;
        vs_pcheck_write(&now);
    }
    {
        int left = 0;
        for (i = 0; i < VP_SKIP_N; i++) left += vs_diag.photo.skipped[i];
        vs_photo_report = rc < 0 || (!vs_diag.photo.listed && (vs_diag.photo.wrote || left || vs_diag.photo.postponed));
    }
    vs_diag.photo_usec = FW_USEC - t0;
}

/* The check files this run left hold the volume's hints as they were when each was written; the
 * runs after them (photos, the report) may have moved them since. Rewritten in place (which moves
 * nothing), they say what the volume is now, so this run's own writes never make the next start
 * list again. */
static void vs_checks_refresh(void)
{
    struct vs_check c, v;
    vs_fs_stats(&v);
    if (vs_check_current && vs_check_read(&c) &&
        (c.fs_free != v.fs_free || c.fs_hint0 != v.fs_hint0 || c.fs_hint1 != v.fs_hint1)) {
        c.fs_free = v.fs_free;
        c.fs_hint0 = v.fs_hint0;
        c.fs_hint1 = v.fs_hint1;
        c.sum = vs_check_sum(&c);
        vs_diag.check_saved += vs_write_inplace(VS_CHECK, &c, (long)sizeof c) == 0;
    }
    if (vs_pcheck_current) {
        struct vs_pcheck p;
        if (vs_pcheck_read(&p) && (p.fs_free != v.fs_free || p.fs_hint0 != v.fs_hint0 || p.fs_hint1 != v.fs_hint1)) {
            p.fs_free = v.fs_free;
            p.fs_hint0 = v.fs_hint0;
            p.fs_hint1 = v.fs_hint1;
            p.sum = vs_pcheck_sum(&p);
            vs_write_inplace(VS_PCHECK, &p, (long)sizeof p);
        }
    }
}

/* ---- long track locations ----
 * A record per track Apple's field cannot hold, for as long as the library it was made for is
 * in use: they live in 16 KB pools, one list per library, and the folder part of the path is
 * kept once for each run of tracks in the same folder (an album), so a track costs about its
 * file name plus 8 bytes instead of a heap block with the whole path. */
#define VS_POOL 16384u
struct vs_pool { struct vs_pool *next; uint32_t used; uint8_t b[VS_POOL]; };
struct vs_gen { struct vs_pool *pools; const char *dir; uint32_t dlen, bytes; };
static struct vs_gen gen_cur, gen_prev;
struct vs_lp { uint32_t magic; const char *dir; char name[]; };

/* A new library: the records of the one before the last are no longer used. */
static void vs_path_new_library(void)
{
    struct vs_pool *p = gen_prev.pools, *n;
    for (; p; p = n) {
        n = p->next;
        fw_free(p);
    }
    gen_prev = gen_cur;
    memset(&gen_cur, 0, sizeof gen_cur);
}

static void *vs_pool_take(uint32_t n)
{
    struct vs_pool *p = gen_cur.pools;
    n = (n + 3u) & ~3u;
    if (n > VS_POOL) return NULL;
    if (!p || VS_POOL - p->used < n) {
        if (!(p = fw_malloc((uint32_t)sizeof *p))) return NULL;
        p->next = gen_cur.pools;
        p->used = 0;
        gen_cur.pools = p;
        gen_cur.bytes += (uint32_t)sizeof *p;
        vs_diag.lp_bytes = gen_cur.bytes;
    }
    p->used += n;
    return p->b + p->used - n;
}

static const struct vs_lp *vs_record(const uint8_t *loc)
{
    uint32_t a = vs_loc_marked(loc);
    if (!a || (a & 3u) || !(a < 0x04000000u || (a >= 0x10000000u && a < 0x14000000u)) ||
        *(const uint32_t *)(uintptr_t)a != VS_LPMAGIC)
        return NULL;
    return (const struct vs_lp *)(uintptr_t)a;
}

int vs_loc_db_hook(uint8_t *track, const char *s, int n)
{
    static char path[VS_PATH_MAX + 1];      /* the parser's task stack is not ours */
    int m = vs_loc_len(s, n), rc = fw_track_set_location(track, s, m), k, slash;
    uint8_t *loc;
    struct vs_lp *p;
    /* a song the art step gave a cover: what Apple's parser makes of has-artwork (mhit + 0xa4);
     * the list is needed only until every song on it has been seen */
    if (track && art_flagged(track + FW_TRACK_DBID)) {
        *(uint32_t *)(void *)(track + FW_TRACK_FLAGS) |= FW_TRACK_HAS_ART;
        if (++vs_diag.art_marked == vs_diag.art_flags) art_unload();
    }
    if (rc || !track || !s || track[FW_TRACK_FLAG] != 1 || !vs_loc_needs_record(s, m)) return rc;
    loc = track + FW_TRACK_LOC;
    if (vs_record(loc)) return rc;
    if ((k = vs_loc_convert(path, (int)sizeof path, s, m)) < 0) {
        vs_diag.record_fail++;
        return rc;
    }
    for (slash = k; slash > 0 && path[slash - 1] != '\\'; slash--) {}
    if (!gen_cur.dir || gen_cur.dlen != (uint32_t)slash || memcmp(gen_cur.dir, path, (size_t)slash)) {
        char *d = vs_pool_take((uint32_t)slash + 1);
        if (!d) { vs_diag.record_fail++; return rc; }
        memcpy(d, path, (size_t)slash);
        d[slash] = 0;
        gen_cur.dir = d;
        gen_cur.dlen = (uint32_t)slash;
    }
    if (!(p = vs_pool_take((uint32_t)(sizeof *p + (size_t)(k - slash) + 1)))) {
        vs_diag.record_fail++;
        return rc;
    }
    p->magic = VS_LPMAGIC;
    p->dir = gen_cur.dir;
    memcpy(p->name, path + slash, (size_t)(k - slash) + 1);
    vs_loc_mark(loc, (uint32_t)(uintptr_t)&p->magic);
    vs_diag.records++;
    return rc;
}

/* Apple's path builder 0xb78b8, with the long locations: (location field, path record). The
 * player opens the path it gets here as UTF-8, names beyond ASCII included. */
int vs_loc_path_hook(const uint8_t *loc, uint32_t *rec)
{
    const struct vs_lp *p;
    char *d;
    if (!rec || !loc) return -50;
    d = (char *)rec + 4;
    vs_diag.path_calls++;
    if ((p = vs_record(loc))) {
        vs_strcpy(d, p->dir);
        vs_strcpy(d + strlen(p->dir), p->name);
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

/* Set by vs_usb_hook when the loader reloads the library after disk mode; taken by the next run. */
volatile uint32_t vs_after_usb;

/* Apple loaded the ArtworkDB before the sync ran (0xa1ff0 from 0xb4b70): after a change, it loads
 * the new one. The one in use is cleared first, so a load that fails leaves none in use (the
 * state without an ArtworkDB) rather than the one 0xa1ff0 deletes. */
static void vs_art_reload(uint8_t *lib)
{
    uint32_t t0;
    if (!lib) return;
    vs_diag.art_heap_before = fw_heap_free();
    *(uint32_t *)(void *)(lib + FW_LIB_ART) = 0;
    t0 = FW_USEC;
    fw_art_load(lib);
    vs_diag.art_reload_usec = FW_USEC - t0;
    vs_diag.art_heap_after = fw_heap_free();
    vs_diag.art_reloads++;
}

/* Apple loaded the Photo Database before the sync ran (0xa2458 from 0xb4b38): after a change, it
 * loads the new one (0xa2458 unloads the one in use first; none in use when the file is gone). */
static void vs_photo_reload(uint8_t *lib)
{
    uint32_t t0;
    if (!lib) return;
    vs_diag.photo_heap_before = fw_heap_free();
    t0 = FW_USEC;
    fw_photo_load(lib, 0, "Photos\\Photo Database");
    vs_diag.photo_reload_usec = FW_USEC - t0;
    vs_diag.photo_heap_after = fw_heap_free();
    vs_diag.photo_reloads++;
}

/* lib: the music library object (the loader's r4). */
void vs_before_parse(uint8_t *lib)
{
    int usb = vs_after_usb != 0, current, music;
    vs_after_usb = 0;
    vs_path_new_library();
    vs_diag.art_rc = 1;
    vs_diag.art_marked = 0;
    memset(&vs_diag.art, 0, sizeof vs_diag.art);
    vs_rq.want = 0;
    vs_check_current = 0;
    vs_diag.art_recover = art_recover("");      /* an ArtworkDB replace cut short, before all else */
    vs_diag.photo_recover = vp_recover("");     /* and a Photo Database replace */
    current = art_load("");                     /* the songs with art, and whether that is current */
    vs_sync_run(usb, current);
    if (vs_diag.art_rc == 0) current = art_load("");
    vs_diag.art_load = current;
    vs_diag.art_flags = (uint32_t)art_flag_count();
    vs_photo_run(usb);
    music = vs_dir_exists("Music", NULL);
    vs_report_flush(vs_photo_report, music);
    vs_checks_refresh();
    if (vs_diag.art_recover > 0 || (vs_diag.art_rc == 0 && (vs_diag.art.wrote || vs_diag.art.recovered > 0)))
        vs_art_reload(lib);
    if (vs_diag.photo_recover > 0 || (vs_diag.photo_rc == 0 && (vs_diag.photo.wrote || vs_diag.photo.recovered > 0)))
        vs_photo_reload(lib);
}

/* The loader's bl to the iTunesDB parse comes here: run the sync, then the parse with the
 * loader's registers and stack arguments unchanged. r4 is the loader's music library object. */
__attribute__((naked)) void vs_parse_hook(void)
{
    __asm__ volatile(
        "push {r0, r1, r2, r3, r4, lr}\n"
        "mov r0, r4\n"
        "bl vs_before_parse\n"
        "pop {r0, r1, r2, r3, r4, lr}\n"
        "b fw_parse_music_db\n");
}

/* The reload after disk mode (blne 0xb4a64 at 0x1ed2d0) comes here: note it, then the loader
 * with its registers unchanged. */
__attribute__((naked)) void vs_usb_hook(void)
{
    __asm__ volatile(
        "push {r0, r1, r2, lr}\n"
        "ldr r1, =vs_after_usb\n"
        "mov r2, #1\n"
        "str r2, [r1]\n"
        "pop {r0, r1, r2, lr}\n"
        "b fw_load_music_db\n"
        ".ltorg\n");
}

/* Settings > About shows "1.3 GaryOS", so an installed build is recognisable at a glance; a
 * restored iPod shows "1.3" again. */
void vs_version_hook(uint16_t *text)
{
    fw_version_format(text);
    vs_mark_version(text, "1.3 GaryOS");
}
