/* SPDX-License-Identifier: GPL-3.0-only */
/* Photos for the iPod Video music folder sync.
 *
 * What Apple's firmware 1.3 needs (README.md, "Photos"): Photos/Photo Database at the top of the
 * drive, which the library loader 0xb4a64 loads with 0xa2458 (the ArtworkDB's parser, 0xafd5c), as
 * iTunes writes it: images (mhii), each with a thumbnail per photo format (an mhod of type 2 holding
 * an mhni: the format, the offset of its pixels in an .ithmb file in Photos/Thumbs, the padding and
 * size), and albums (mhba): the Photo Library (type 1) with every image, then albums (type 2) with
 * their names. The iPod Video's photo formats: 1036 (50 x 41, the grid), 1015 (130 x 88) and 1024
 * (320 x 240, full screen and the slideshow), RGB565 little-endian, each the whole format with the
 * picture fitted and centred on black (libgpod's layout). 1019 (720 x 480, TV out) is not written.
 *
 * vp_sync():
 *  - lists Photos: every .jpg or .jpeg below it is a photo; each top-level folder an album (its
 *    subfolders' photos in it), photos at the top in the Photo Library only. Apple's own entries
 *    there (Photo Database, Thumbs, iTunes's Full Resolution) and names starting with '.' are left
 *    alone. Other images (HEIC, PNG, progressive JPEG...) are counted for the report;
 *  - when the listing and the database are those of the last run, stops there;
 *  - reads the Photo Database in place: images and albums of other programs (iTunes) are copied as
 *    they were; each image of ours carries its photo's key (path) and signature (name, size, time)
 *    and its slot in 0x20 bytes after Apple's 0x98-byte header, so nothing is decoded twice and a
 *    photo moved to another folder keeps its thumbnails;
 *  - decodes new and changed photos (foldersync's rbjpeg: baseline JPEG) once, fitted to 320 x 240
 *    and turned by their EXIF orientation, and makes the smaller formats from that; writes them
 *    into a slot of the sync's own files (F1036_50.ithmb...), never into one the database in place
 *    uses;
 *  - writes Photo Database.new, checks it as Apple's parser reads it and renames it into place
 *    (Photo Database -> .old, .new -> Photo Database, .old removed), every VP_COMMIT_N photos or
 *    VP_COMMIT_USEC and at the end, so a run cut short keeps what it did; stops early (keeping what
 *    it did) when Hold is switched on. */
#include <stddef.h>
#include <stdint.h>

#include "vphoto.h"
#include "foldersync/rbjpeg.h"

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);

#define VP_NFMT        3
#define VP_FULL        2                                /* 320 x 240, decoded first */
static const struct { uint32_t fmt, w, h; } vp_fmt[VP_NFMT] = { { 1036, 50, 41 }, { 1015, 130, 88 }, { 1024, 320, 240 } };
#define VP_BLOCK(k)    (vp_fmt[k].w * vp_fmt[k].h * 2u)
#define VP_ITHMB_MAX   256000000u                       /* libgpod's limit for one .ithmb file */
#define VP_PERFILE(k)  (VP_ITHMB_MAX / VP_BLOCK(k))
#define VP_MAGIC       0x48505356u                      /* 'VSPH', after an image header of ours */
#define VP_ALB_MAGIC   0x41505356u                      /* 'VSPA', after an album header of ours */
#define VP_II_HL       0xb8u                            /* Apple's 0x98 bytes and ours */
#define VP_NAME_MHOD   0x50u                            /* 0x24 + ":Thumbs:F1036_50.ithmb" (22 units) */
#define VP_THUMB       (0x18u + 0x4cu + VP_NAME_MHOD)
#define VP_II          (VP_II_HL + VP_NFMT * VP_THUMB)  /* an image of ours: 724 bytes */
#define VP_BA_HL       0x9cu                            /* Apple's 0x94 bytes and ours */
#define VP_IA          0x28u
#define VP_RD          (64u * 1024u)                    /* read and write windows */
#define VP_MAX_HDR     0x200u
#define VP_MAX_SLOTS   (2u * VP_MAX_PHOTOS)
#define VP_NONE        0xffffffffu
#define VP_DEPTH       16
#define VP_COMMIT_N    25u
#define VP_COMMIT_USEC 60000000u
#define VP_MAC_EPOCH   2082844800u                      /* 1904 to 1970 */
#define VP_FNV0        0xcbf29ce484222325ull
#define VP_FNVP        0x100000001b3ull
#define VP_WORK        RBJPEG_WORK_SIZE_FOR(320, VP_MAX_SIDE)

static uint32_t vp_g16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static uint32_t vp_g32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t vp_g64(const uint8_t *p) { return vp_g32(p) | (uint64_t)vp_g32(p + 4) << 32; }
static void vp_p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void vp_p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void vp_p64(uint8_t *p, uint64_t v) { vp_p32(p, (uint32_t)v); vp_p32(p + 4, (uint32_t)(v >> 32)); }
static int vp_tag(const uint8_t *p, const char *t) { return p[0] == (uint8_t)t[0] && p[1] == (uint8_t)t[1] && p[2] == (uint8_t)t[2] && p[3] == (uint8_t)t[3]; }
static int vp_lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int vp_digit(int c) { return c >= '0' && c <= '9'; }

static uint64_t vp_fnv(uint64_t h, const void *s, uint32_t n)
{
    const uint8_t *p = s;
    while (n--) { h ^= *p++; h *= VP_FNVP; }
    return h;
}
static uint64_t vp_fnv32(uint64_t h, uint32_t v)
{
    uint8_t b[4];
    vp_p32(b, v);
    return vp_fnv(h, b, 4);
}
/* FNV-1a of s with ASCII letters in lower case and '\' as '/' */
static uint64_t vp_fnv_lc(uint64_t h, const char *s)
{
    for (; *s; s++) {
        int c = *s == '\\' ? '/' : vp_lc((uint8_t)*s);
        h ^= (uint8_t)c;
        h *= VP_FNVP;
    }
    return h;
}

static int vp_eq_ci(const char *a, const char *b) { while (*a && vp_lc((uint8_t)*a) == vp_lc((uint8_t)*b)) { a++; b++; } return !*a && !*b; }
static int vp_ends_ci(const char *s, const char *e)
{
    size_t n = strlen(s), k = strlen(e);
    return n > k && vp_eq_ci(s + n - k, e);
}
static int vp_starts_ci(const char *s, const char *p) { while (*p && vp_lc((uint8_t)*s) == vp_lc((uint8_t)*p)) { s++; p++; } return !*p; }

/* d = a b c, 0 if it does not fit */
static int vp_cat(char *d, size_t cap, const char *a, const char *b, const char *c)
{
    const char *part[3];
    size_t n = 0, i;
    part[0] = a; part[1] = b; part[2] = c;
    for (i = 0; i < 3; i++) {
        const char *s = part[i];
        if (!s) continue;
        while (*s) {
            if (n + 1 >= cap) { d[n] = 0; return 0; }
            d[n++] = *s++;
        }
    }
    d[n] = 0;
    return 1;
}

static char *vp_utoa(char *d, uint32_t v)
{
    char t[12];
    int i = 0;
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (i) *d++ = t[--i];
    *d = 0;
    return d;
}

/* The next code point of UTF-8 text (a stray byte as itself), *s moved past it. */
static uint32_t vp_cp(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++, need = 0, k;
    if (c >= 0xf0 && c < 0xf8) { c &= 7u; need = 3; }
    else if (c >= 0xe0 && c < 0xf0) { c &= 15u; need = 2; }
    else if (c >= 0xc0 && c < 0xe0) { c &= 31u; need = 1; }
    for (k = 0; k < need && (*p & 0xc0u) == 0x80u; k++) c = c << 6 | (*p++ & 0x3fu);
    if (k < need) c = *(const uint8_t *)*s, p = (const uint8_t *)*s + 1;
    *s = (const char *)p;
    return c;
}

/* A code point to sort by: ASCII and Latin-1 letters in lower case without accents. */
static uint32_t vp_fold(uint32_t c)
{
    static const char latin1[] = "aaaaaaaceeeeiiiidnooooo\327ouuuuytsaaaaaaaceeeeiiiidnooooo\367ouuuuyty";
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xc0 && c <= 0xff && c != 0xd7 && c != 0xf7) return (uint8_t)latin1[c - 0xc0];
    return c;
}

/* Names in the order a person expects: letters without case or accents (Latin-1), runs of digits
 * as numbers, other letters by code point. */
static int vp_natcmp(const char *a, const char *b)
{
    const char *a0 = a, *b0 = b;
    while (*a && *b) {
        uint32_t x, y;
        if (vp_digit((uint8_t)*a) && vp_digit((uint8_t)*b)) {
            const char *p = a, *q = b;
            size_t nx, ny;
            while (*p == '0') p++;
            while (*q == '0') q++;
            for (nx = 0; vp_digit((uint8_t)p[nx]); nx++) {}
            for (ny = 0; vp_digit((uint8_t)q[ny]); ny++) {}
            if (nx != ny) return nx < ny ? -1 : 1;
            for (; nx; nx--, p++, q++) if (*p != *q) return *p < *q ? -1 : 1;
            a = p; b = q;
            continue;
        }
        x = vp_fold(vp_cp(&a));
        y = vp_fold(vp_cp(&b));
        if (x != y) return x < y ? -1 : 1;
    }
    if (*a || *b) return *a ? 1 : -1;
    while (*a0 && *a0 == *b0) { a0++; b0++; }      /* the same but for case, accents or zeros: bytes decide */
    return (uint8_t)*a0 < (uint8_t)*b0 ? -1 : (uint8_t)*a0 > (uint8_t)*b0;
}

/* ---- scratch memory ---- */
static struct { uint8_t *base; size_t used, size, peak; } vp_a;
static void *vp_take(size_t n)
{
    void *p;
    n = (n + 7u) & ~(size_t)7u;
    if (n > vp_a.size - vp_a.used) return NULL;
    p = vp_a.base + vp_a.used;
    vp_a.used += n;
    if (vp_a.used > vp_a.peak) vp_a.peak = vp_a.used;
    return p;
}
static char *vp_strdup(const char *s, size_t n)
{
    char *d = vp_take(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}

/* ---- reading through a window ---- */
struct vp_rd { int fd; uint32_t size, pos, len; uint8_t *buf; };
static uint8_t *vp_rdbuf;                               /* one window for every reader */

static int vp_rd_open(struct vp_rd *r, const char *path)
{
    long n;
    r->pos = r->len = r->size = 0;
    r->buf = vp_rdbuf;
    if ((r->fd = ls_open_r(path)) < 0) return -1;
    if ((n = ls_fsize(r->fd)) < 0) { ls_close(r->fd); r->fd = -1; return -1; }
    r->size = (uint32_t)n;
    return 0;
}
static void vp_rd_close(struct vp_rd *r)
{
    if (r->fd >= 0) ls_close(r->fd);
    r->fd = -1;
}
/* Bytes [off, off + n) of the file, n <= VP_RD; NULL on a read error or past the end. */
static const uint8_t *vp_at(struct vp_rd *r, uint32_t off, uint32_t n)
{
    uint32_t want;
    long got;
    if (off >= r->pos && n <= r->len && off - r->pos <= r->len - n) return r->buf + (off - r->pos);
    if (n > VP_RD || off > r->size || n > r->size - off) return NULL;
    if (ls_seek(r->fd, (long)off) != (long)off) return NULL;
    want = r->size - off < VP_RD ? r->size - off : VP_RD;
    got = ls_read(r->fd, r->buf, (long)want);
    if (got < (long)n) { r->len = 0; return NULL; }
    r->pos = off;
    r->len = (uint32_t)got;
    return r->buf;
}

/* ---- writing through a window (or only counting) ---- */
struct vp_wr { int fd, err; uint32_t used, total; uint8_t *buf; };

static void vp_put(struct vp_wr *w, const void *p, uint32_t n)
{
    const uint8_t *s = p;
    while (n && !w->err) {
        uint32_t k = VP_RD - w->used < n ? VP_RD - w->used : n;
        memcpy(w->buf + w->used, s, k);
        w->used += k; w->total += k; s += k; n -= k;
        if (w->used == VP_RD) {
            if (ls_write(w->fd, w->buf, (long)VP_RD) != (long)VP_RD) w->err = 1;
            w->used = 0;
        }
    }
}
static int vp_flush(struct vp_wr *w)
{
    if (!w->err && w->used && ls_write(w->fd, w->buf, (long)w->used) != (long)w->used) w->err = 1;
    w->used = 0;
    return w->err ? -1 : 0;
}
static void vp_copy(struct vp_wr *w, struct vp_rd *r, uint32_t off, uint32_t n)
{
    while (n && !w->err) {
        uint32_t k = n < VP_RD ? n : VP_RD;
        const uint8_t *p = vp_at(r, off, k);
        if (!p) { w->err = 1; return; }
        vp_put(w, p, k);
        off += k;
        n -= k;
    }
}

/* ---- the photos in Photos ---- */
struct vp_geo { int16_t hpad, vpad, w, h; };            /* mhni: padding, and the size with the padding before */
struct vp_ent {
    const char *path;                                   /* below Photos: "Trips/IMG_0001.JPG" */
    uint64_t key, sig;
    uint32_t size, mtime, date, slot, id, album, old;
    struct vp_geo geo[VP_NFMT];
    uint8_t st, why, orient, pad;
};
enum { VP_ST_NEW, VP_ST_KEEP, VP_ST_MOVED, VP_ST_TODO, VP_ST_DONE, VP_ST_FAILED, VP_ST_LATER };
enum { VP_WHY_NEW, VP_WHY_CHANGED, VP_WHY_REPAIR };
struct vp_alb { const char *name; uint32_t id, n; };

static struct {
    struct vp_ent *e;
    uint32_t n, cap;
    struct vp_alb *al;
    uint32_t nal, capal;
    uint64_t fp;
    uint32_t fpn;
    int bad;
} vp_ls;

/* The listing's fingerprint (FNV-1a, 64 bits): every folder listed and every entry in it but
 * Apple's own, in the order the drive gives them. */
static void vp_fp_add(const char *s, uint32_t size, uint32_t mtime, int kind)
{
    vp_ls.fp = vp_fnv(vp_ls.fp, s, (uint32_t)strlen(s) + 1);
    vp_ls.fp = vp_fnv32(vp_ls.fp, size);
    vp_ls.fp = vp_fnv32(vp_ls.fp, mtime);
    vp_ls.fp = vp_fnv32(vp_ls.fp, (uint32_t)kind);
    vp_ls.fpn++;
}

/* What a file in Photos is: -1 a photo, a VP_SKIP_* reason for an image the iPod cannot show, -2
 * anything else (left alone, not counted). */
static int vp_kind(const char *nm)
{
    static const char *const heic[] = { ".heic", ".heif", ".hif", ".avif" };
    static const char *const other[] = { ".gif", ".tif", ".tiff", ".bmp", ".webp", ".dng", ".cr2", ".cr3", ".nef",
                                         ".arw", ".orf", ".rw2", ".raf", ".srw", ".pef", ".psd", ".jp2", ".jxl" };
    unsigned k;
    if (vp_ends_ci(nm, ".jpg") || vp_ends_ci(nm, ".jpeg") || vp_ends_ci(nm, ".jpe")) return -1;
    for (k = 0; k < sizeof heic / sizeof heic[0]; k++) if (vp_ends_ci(nm, heic[k])) return VP_SKIP_HEIC;
    if (vp_ends_ci(nm, ".png")) return VP_SKIP_PNG;
    for (k = 0; k < sizeof other / sizeof other[0]; k++) if (vp_ends_ci(nm, other[k])) return VP_SKIP_OTHER;
    return -2;
}

/* Apple's own entries at the top of Photos, which the sync leaves alone. */
static int vp_reserved(const char *nm)
{
    return vp_starts_ci(nm, "Photo Database") || vp_eq_ci(nm, "Thumbs") || vp_eq_ci(nm, "Full Resolution");
}

static void vp_note(struct vp_result *r, const char *path, int reason)
{
    char *d;
    size_t n = strlen(path);
    r->skipped[reason]++;
    if (r->names >= VP_NAMES) return;
    r->reason[r->names] = (uint8_t)reason;
    d = r->name[r->names++];
    if (n > VP_NAME - 1) {                              /* the end of the path says the most */
        memcpy(d, "...", 3);
        d += 3;
        path += n - (VP_NAME - 4);
        n = VP_NAME - 4;
    }
    memcpy(d, path, n);
    d[n] = 0;
}

static struct vp_ent *vp_ent_new(void)
{
    if (vp_ls.n == vp_ls.cap) {
        uint32_t cap = vp_ls.cap ? vp_ls.cap * 2 : 256;
        struct vp_ent *e = vp_take(sizeof *e * cap);
        if (!e) return NULL;
        if (vp_ls.n) memcpy(e, vp_ls.e, sizeof *e * vp_ls.n);   /* the old array stays behind in the arena */
        vp_ls.e = e;
        vp_ls.cap = cap;
    }
    memset(&vp_ls.e[vp_ls.n], 0, sizeof *vp_ls.e);
    return &vp_ls.e[vp_ls.n++];
}

static uint32_t vp_album(const char *name)
{
    uint32_t i;
    for (i = 0; i < vp_ls.nal; i++) if (vp_ls.al[i].name == name) return i;
    if (vp_ls.nal == vp_ls.capal) {
        uint32_t cap = vp_ls.capal ? vp_ls.capal * 2 : 32;
        struct vp_alb *a = vp_take(sizeof *a * cap);
        if (!a) return VP_NONE;
        if (vp_ls.nal) memcpy(a, vp_ls.al, sizeof *a * vp_ls.nal);
        vp_ls.al = a;
        vp_ls.capal = cap;
    }
    vp_ls.al[vp_ls.nal].name = name;
    vp_ls.al[vp_ls.nal].id = 0;
    vp_ls.al[vp_ls.nal].n = 0;
    return vp_ls.nal++;
}

/* Lists Photos (depth first, with a stack of folders in the arena): the photos, their albums and
 * the listing's fingerprint. 0, or -1 when memory ran out. */
static int vp_list(const char *root, struct vp_result *r)
{
    struct frame { const char *rel; const char *album; int depth; };
    static char path[600];
    struct frame *stack;
    uint32_t sp = 0, cap = 64;
    memset(&vp_ls, 0, sizeof vp_ls);
    vp_ls.fp = VP_FNV0;
    if (!(stack = vp_take(sizeof *stack * cap))) return -1;
    stack[sp].rel = ""; stack[sp].album = NULL; stack[sp].depth = 0; sp++;
    vp_listing(1);
    while (sp) {
        struct frame f = stack[--sp];
        struct ls_dirent de;
        void *d;
        if (!vp_cat(path, sizeof path, root, VP_DIR, *f.rel ? "/" : NULL) ||
            (*f.rel && !vp_cat(path + strlen(path), sizeof path - strlen(path), f.rel, NULL, NULL)))
            continue;
        if (!(d = ls_opendir(path))) continue;
        vp_fp_add(f.rel, 0, 0, 2);
        while (ls_readdir(d, &de)) {
            const char *nm = de.name;
            size_t nl = strlen(nm), rl = strlen(f.rel);
            char *rel;
            int k;
            if (nm[0] == '.' || (!f.depth && vp_reserved(nm))) continue;
            vp_fp_add(nm, de.size, de.mtime, de.is_dir);
            if (de.is_dir) {
                if (f.depth + 1 >= VP_DEPTH) continue;
                if (!(rel = vp_take(rl + nl + 2))) { vp_ls.bad = 1; break; }
                memcpy(rel, f.rel, rl);
                if (rl) rel[rl++] = '/';
                memcpy(rel + rl, nm, nl + 1);
                if (sp == cap) {
                    struct frame *s = vp_take(sizeof *s * cap * 2);
                    if (!s) { vp_ls.bad = 1; break; }
                    memcpy(s, stack, sizeof *s * cap);
                    stack = s;
                    cap *= 2;
                }
                stack[sp].rel = rel;
                stack[sp].album = f.depth ? f.album : rel;
                stack[sp].depth = f.depth + 1;
                sp++;
                continue;
            }
            if ((k = vp_kind(nm)) == -2) continue;
            if (!(rel = vp_take(rl + nl + 2))) { vp_ls.bad = 1; break; }
            memcpy(rel, f.rel, rl);
            if (rl) rel[rl++] = '/';
            memcpy(rel + rl, nm, nl + 1);
            if (k >= 0) { vp_note(r, rel, k); continue; }
            {
                struct vp_ent *e = vp_ent_new();
                if (!e) { vp_ls.bad = 1; break; }
                e->path = rel;
                e->key = vp_fnv_lc(VP_FNV0, rel);
                e->sig = vp_fnv32(vp_fnv32(vp_fnv_lc(VP_FNV0, nm), de.size), de.mtime);
                e->size = de.size;
                e->mtime = de.mtime;
                e->album = f.album ? vp_album(f.album) : VP_NONE;
                e->slot = e->old = e->id = VP_NONE;
                e->orient = 1;
                if (f.album && e->album == VP_NONE) { vp_ls.bad = 1; break; }
            }
        }
        ls_closedir(d);
        if (vp_ls.bad) break;
    }
    vp_listing(0);
    return vp_ls.bad ? -1 : 0;
}

/* ---- the JPEG: what it is, its orientation and date ---- */
struct vp_jpeg { uint32_t w, h, orient, date; };

static uint32_t vp_days(uint32_t y, uint32_t m, uint32_t d)     /* days from 1970-01-01 */
{
    static const uint16_t cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    uint32_t days = (y - 1970u) * 365u + (y - 1969u) / 4u - (y - 1901u) / 100u + (y - 1601u) / 400u + cum[m - 1u] + d - 1u;
    if (m > 2u && ((y % 4u == 0u && y % 100u != 0u) || y % 400u == 0u)) days++;
    return days;
}

/* "YYYY:MM:DD HH:MM:SS" (EXIF's DateTimeOriginal) as seconds since 1970, 0 if it is not one. */
static uint32_t vp_exif_date(const uint8_t *s)
{
    uint32_t v[6], i, k, p = 0;
    static const uint8_t len[6] = { 4, 2, 2, 2, 2, 2 };
    for (i = 0; i < 6; i++) {
        v[i] = 0;
        for (k = 0; k < len[i]; k++, p++) {
            if (!vp_digit(s[p])) return 0;
            v[i] = v[i] * 10u + (uint32_t)(s[p] - '0');
        }
        p++;                                            /* ':' or ' ' */
    }
    if (v[0] < 1970u || v[0] > 2105u || v[1] < 1u || v[1] > 12u || v[2] < 1u || v[2] > 31u || v[3] > 23u || v[4] > 59u || v[5] > 60u)
        return 0;
    return vp_days(v[0], v[1], v[2]) * 86400u + v[3] * 3600u + v[4] * 60u + v[5];
}

/* An Exif segment's TIFF data: the orientation (IFD0) and DateTimeOriginal (Exif IFD). */
static void vp_exif(const uint8_t *t, uint32_t n, struct vp_jpeg *j)
{
    int le, pass;
    uint32_t ifd, exif = 0;
    if (n < 8) return;
    if (t[0] == 'I' && t[1] == 'I') le = 1;
    else if (t[0] == 'M' && t[1] == 'M') le = 0;
    else return;
#define G16(p) (le ? vp_g16(p) : (uint32_t)((p)[0] << 8 | (p)[1]))
#define G32(p) (le ? vp_g32(p) : ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3]))
    ifd = G32(t + 4);
    for (pass = 0; pass < 2; pass++) {
        uint32_t cnt, i;
        if (ifd < 8 || ifd > n - 2) return;
        cnt = G16(t + ifd);
        if (cnt > (n - ifd - 2) / 12) return;
        for (i = 0; i < cnt; i++) {
            const uint8_t *e = t + ifd + 2 + 12 * i;
            uint32_t tag = G16(e), type = G16(e + 2), count = G32(e + 4), off = G32(e + 8);
            if (!pass && tag == 0x0112 && type == 3 && count == 1) {
                uint32_t o = G16(e + 8);
                if (o >= 1 && o <= 8) j->orient = o;
            } else if (!pass && tag == 0x8769 && type == 4) {
                exif = off;
            } else if (pass && tag == 0x9003 && type == 2 && count >= 19 && off <= n - 19) {
                j->date = vp_exif_date(t + off);
            }
        }
        if (!exif) return;
        ifd = exif;
    }
#undef G16
#undef G32
}

/* -1 a JPEG rbjpeg can decode (*j filled), else the VP_SKIP_* reason. The checks are rbjpeg's own
 * (README "Album art", copy-music.mjs jpegProblem), made before reading anything else. */
static int vp_probe(const uint8_t *b, uint32_t n, struct vp_jpeg *j)
{
    uint32_t p = 2, comps = 0;
    j->w = j->h = j->date = 0;
    j->orient = 1;
    if (n < 4 || b[0] != 0xffu || b[1] != 0xd8u) return VP_SKIP_DAMAGED;
    while (p + 4 <= n) {
        uint32_t m, len, s;
        if (b[p] != 0xffu) return VP_SKIP_DAMAGED;
        m = b[p + 1];
        if (m == 0xffu) { p++; continue; }
        if (m == 0x01u || (m >= 0xd0u && m <= 0xd7u)) { p += 2; continue; }
        if (m == 0xd8u || m == 0xd9u) return VP_SKIP_DAMAGED;
        len = (uint32_t)b[p + 2] << 8 | b[p + 3];
        s = p + 4;
        if (len < 2 || len > n - p - 2) return VP_SKIP_DAMAGED;
        if (m == 0xe1u && len >= 16 && !memcmp(b + s, "Exif\0\0", 6)) {
            vp_exif(b + s + 6, len - 8, j);
        } else if (m == 0xc0u || m == 0xc1u) {
            uint32_t i;
            if (len < 8 || (comps = b[s + 5]) == 0 || len < 8 + 3 * comps) return VP_SKIP_DAMAGED;
            j->h = (uint32_t)b[s + 1] << 8 | b[s + 2];
            j->w = (uint32_t)b[s + 3] << 8 | b[s + 4];
            if (!j->w || !j->h) return VP_SKIP_DAMAGED;
            if (b[s] != 8 || (comps != 1 && comps != 3) || j->w > VP_MAX_SIDE || j->h > VP_MAX_SIDE) return VP_SKIP_OTHER;
            if (comps == 3) {
                uint32_t luma = b[s + 7];
                if ((luma >> 4) < 1u || (luma >> 4) > 2u || (luma & 15u) < 1u || (luma & 15u) > 2u) return VP_SKIP_OTHER;
                for (i = 1; i < 3; i++) if (b[s + 7 + 3 * i] != 0x11u) return VP_SKIP_OTHER;
            }
        } else if (m == 0xc2u || m == 0xc6u || m == 0xcau || m == 0xceu) {
            return VP_SKIP_PROGRESSIVE;
        } else if (m == 0xc3u || m == 0xc5u || m == 0xc7u || m == 0xc9u || m == 0xcbu || m == 0xcdu || m == 0xcfu) {
            return VP_SKIP_OTHER;                       /* lossless, hierarchical or arithmetic coding */
        } else if (m == 0xdau) {
            uint32_t e;
            if (!comps) return VP_SKIP_DAMAGED;
            if (b[s] != comps) return VP_SKIP_OTHER;    /* a scan per colour: rbjpeg takes one interleaved scan */
            /* a copy cut short has no end of image (rbjpeg would show it with grey below) */
            for (e = n; e >= p + 4 + len; e--) if (b[e - 2] == 0xffu && b[e - 1] == 0xd9u) return -1;
            return VP_SKIP_DAMAGED;
        }
        p += 2 + len;
    }
    return VP_SKIP_DAMAGED;
}

/* ---- thumbnails ---- */
/* libgpod's fit (ithumb-writer.c): iw x ih scaled to fit W x H, never cropped. */
static void vp_fit(uint32_t iw, uint32_t ih, uint32_t W, uint32_t H, uint32_t *w, uint32_t *h)
{
    uint64_t a = (uint64_t)W * ih, b = (uint64_t)H * iw;
    *w = W;
    *h = H;
    if (a < b) *h = (uint32_t)(((uint64_t)ih * W + iw - 1) / iw);
    else if (a > b) *w = (uint32_t)(((uint64_t)iw * H + ih - 1) / ih);
    if (*h > H) *h = H;
    if (*w > W) *w = W;
    if (!*w) *w = 1;
    if (!*h) *h = 1;
}

/* Where the upright pixel (X, Y) of a W x H picture lies in a picture stored with EXIF orientation
 * o (the stored size is H x W for 5 to 8). */
static void vp_stored_at(uint32_t o, uint32_t X, uint32_t Y, uint32_t W, uint32_t H, uint32_t *x, uint32_t *y)
{
    switch (o) {
    case 2: *x = W - 1 - X; *y = Y; break;
    case 3: *x = W - 1 - X; *y = H - 1 - Y; break;
    case 4: *x = X; *y = H - 1 - Y; break;
    case 5: *x = Y; *y = X; break;
    case 6: *x = Y; *y = W - 1 - X; break;
    case 7: *x = H - 1 - Y; *y = W - 1 - X; break;
    case 8: *x = H - 1 - Y; *y = X; break;
    default: *x = X; *y = Y; break;
    }
}

/* The smaller formats from the 320 x 240 block's picture (pw x ph at px, py): each pixel the mean
 * of the source pixels it covers. */
static void vp_shrink(const uint8_t *full, uint32_t px, uint32_t py, uint32_t pw, uint32_t ph, uint8_t *dst,
                      uint32_t W, uint32_t ox, uint32_t oy, uint32_t w, uint32_t h)
{
    uint32_t dx, dy;
    for (dy = 0; dy < h; dy++) {
        uint32_t y0 = dy * ph / h, y1 = (dy + 1) * ph / h;
        if (y1 <= y0) y1 = y0 + 1;
        for (dx = 0; dx < w; dx++) {
            uint32_t x0 = dx * pw / w, x1 = (dx + 1) * pw / w, r = 0, g = 0, b = 0, n, sx, sy;
            if (x1 <= x0) x1 = x0 + 1;
            n = (x1 - x0) * (y1 - y0);
            for (sy = y0; sy < y1; sy++)
                for (sx = x0; sx < x1; sx++) {
                    uint32_t v = vp_g16(full + (((py + sy) * vp_fmt[VP_FULL].w + px + sx) * 2u));
                    r += v >> 11; g += (v >> 5) & 63u; b += v & 31u;
                }
            vp_p16(dst + ((oy + dy) * W + ox + dx) * 2u, (r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n);
        }
    }
}

/* The three blocks of a photo from its JPEG: 0, or the VP_SKIP_* reason. */
static int vp_render(const uint8_t *jpg, uint32_t len, const struct vp_jpeg *j, uint8_t *blk[VP_NFMT], struct vp_geo geo[VP_NFMT])
{
    size_t mark = vp_a.used;
    uint32_t dw = j->orient >= 5 ? j->h : j->w, dh = j->orient >= 5 ? j->w : j->h, fw, fh, tw, th, X, Y, k;
    uint8_t *dec, *work;
    int rc;
    vp_fit(dw, dh, vp_fmt[VP_FULL].w, vp_fmt[VP_FULL].h, &fw, &fh);
    tw = j->orient >= 5 ? fh : fw;
    th = j->orient >= 5 ? fw : fh;
    if (!(dec = vp_take((size_t)tw * th * 2u)) || !(work = vp_take(VP_WORK))) { vp_a.used = mark; return VP_SKIP_LARGE; }
    rc = rbjpeg_decode(jpg, len, (int)tw, (int)th, (int)tw * 2, dec, work, VP_WORK);
    if (rc) { vp_a.used = mark; return VP_SKIP_DAMAGED; }
    for (k = 0; k < VP_NFMT; k++) memset(blk[k], 0, VP_BLOCK(k));
    geo[VP_FULL].hpad = (int16_t)((vp_fmt[VP_FULL].w - fw) / 2);
    geo[VP_FULL].vpad = (int16_t)((vp_fmt[VP_FULL].h - fh) / 2);
    for (Y = 0; Y < fh; Y++)
        for (X = 0; X < fw; X++) {
            uint32_t x, y;
            vp_stored_at(j->orient, X, Y, fw, fh, &x, &y);
            memcpy(blk[VP_FULL] + (((Y + (uint32_t)geo[VP_FULL].vpad) * vp_fmt[VP_FULL].w + X + (uint32_t)geo[VP_FULL].hpad) * 2u),
                   dec + (y * tw + x) * 2u, 2);
        }
    geo[VP_FULL].w = (int16_t)(geo[VP_FULL].hpad + (int)fw);
    geo[VP_FULL].h = (int16_t)(geo[VP_FULL].vpad + (int)fh);
    for (k = 0; k < VP_NFMT; k++) {
        uint32_t w, h, ox, oy;
        if (k == VP_FULL) continue;
        vp_fit(dw, dh, vp_fmt[k].w, vp_fmt[k].h, &w, &h);
        ox = (vp_fmt[k].w - w) / 2;
        oy = (vp_fmt[k].h - h) / 2;
        vp_shrink(blk[VP_FULL], (uint32_t)geo[VP_FULL].hpad, (uint32_t)geo[VP_FULL].vpad, fw, fh, blk[k], vp_fmt[k].w, ox, oy, w, h);
        geo[k].hpad = (int16_t)ox;
        geo[k].vpad = (int16_t)oy;
        geo[k].w = (int16_t)(ox + w);
        geo[k].h = (int16_t)(oy + h);
    }
    vp_a.used = mark;
    return 0;
}

/* ---- the .ithmb files ---- */
static uint32_t vp_fileno(uint32_t k, uint32_t slot) { return VP_FILE_NO + slot / VP_PERFILE(k); }
static uint32_t vp_offset(uint32_t k, uint32_t slot) { return slot % VP_PERFILE(k) * VP_BLOCK(k); }

/* "F1036_50.ithmb" */
static void vp_thumb_file(char *d, uint32_t k, uint32_t no)
{
    *d++ = 'F';
    d = vp_utoa(d, vp_fmt[k].fmt);
    *d++ = '_';
    d = vp_utoa(d, no);
    memcpy(d, ".ithmb", 7);
}

static int vp_thumb_path(char *d, size_t cap, const char *root, uint32_t k, uint32_t no)
{
    char f[24];
    vp_thumb_file(f, k, no);
    return vp_cat(d, cap, root, VP_THUMBS "/", f);
}

/* How many slots the files of every format hold, whole, from slot 0 on; and their sizes summed. */
static uint32_t vp_slots(const char *root, uint32_t *sizes)
{
    static char path[512];                              /* not on the loader's stack */
    uint32_t k, n = VP_NONE;
    *sizes = 0;
    for (k = 0; k < VP_NFMT; k++) {
        uint32_t no, have = 0, size, mtime;
        for (no = VP_FILE_NO; no < 100u; no++) {
            if (!vp_thumb_path(path, sizeof path, root, k, no) || vp_stat(path, &size, &mtime) != 0) break;
            *sizes += size ^ (no << 24);
            if (size / VP_BLOCK(k) < VP_PERFILE(k)) { have += size / VP_BLOCK(k); break; }
            have += VP_PERFILE(k);
        }
        if (have < n) n = have;
    }
    return n;
}

struct vp_thumbs { int fd[VP_NFMT]; uint32_t no[VP_NFMT]; };

static void vp_thumbs_close(struct vp_thumbs *t, int *err)
{
    uint32_t k;
    for (k = 0; k < VP_NFMT; k++) {
        if (t->fd[k] >= 0 && ls_close(t->fd[k]) < 0) *err = 1;
        t->fd[k] = -1;
    }
}

/* Writes a photo's blocks into slot (within or right at the end of the files). */
static int vp_thumbs_write(struct vp_thumbs *t, const char *root, uint32_t slot, uint8_t *blk[VP_NFMT])
{
    static char path[512];
    uint32_t k;
    for (k = 0; k < VP_NFMT; k++) {
        uint32_t no = vp_fileno(k, slot), off = vp_offset(k, slot), size, mtime;
        if (t->fd[k] >= 0 && t->no[k] != no) { if (ls_close(t->fd[k]) < 0) return -1; t->fd[k] = -1; }
        if (t->fd[k] < 0) {
            if (!vp_thumb_path(path, sizeof path, root, k, no)) return -1;
            t->fd[k] = vp_stat(path, &size, &mtime) == 0 ? vp_open_rw(path) : ls_open_w(path);
            if (t->fd[k] < 0) return -1;
            t->no[k] = no;
        }
        if (ls_seek(t->fd[k], (long)off) != (long)off || ls_write(t->fd[k], blk[k], (long)VP_BLOCK(k)) != (long)VP_BLOCK(k))
            return -1;
    }
    return 0;
}

/* ---- the Photo Database in place ---- */
struct vp_span { uint32_t off, len; };
struct vp_old { uint64_t key, sig; uint32_t slot, date, size, id; struct vp_geo geo[VP_NFMT]; uint8_t orient, taken, pad[2]; };

#define VP_MAX_SPANS 64u
static struct {
    int present, ok;
    uint32_t size, mtime, hl, max_id;
    uint8_t hdr[VP_MAX_HDR];
    struct vp_span *img;                                /* iTunes's images */
    uint32_t nimg, img_bytes, img_items, *img_ids;
    struct vp_old *ours;
    uint32_t nours, dropped;
    uint8_t mhdr[VP_MAX_HDR];                           /* the Photo Library's header and its mhods */
    uint32_t mhl, have_master, master_id;
    struct vp_span mmhod;
    uint32_t *mids, nmids;                              /* its images that are not ours, in order */
    struct vp_span alb[VP_MAX_SPANS];                   /* iTunes's other albums */
    uint32_t nalb, alb_bytes, alb_items;
    struct vp_span mhif[VP_MAX_SPANS];
    uint32_t nmhif, mhif_bytes, have_fmt;               /* have_fmt: bit k when format k has an mhif */
    struct vp_span sets[VP_MAX_SPANS];                  /* sets other than 1, 2 and 3 */
    uint32_t nsets, sets_bytes;
} vp_db;

/* Is the UTF-16 name of an mhod 3 at m (within end) the given one? */
static int vp_name_is(const uint8_t *m, const uint8_t *end, const char *name)
{
    uint32_t n = (uint32_t)strlen(name), i, tl;
    if (end - m < 0x24 || !vp_tag(m, "mhod") || vp_g16(m + 12) != 3 || (tl = vp_g32(m + 8)) > (uint32_t)(end - m) ||
        vp_g32(m + 0x18) != 2 * n || m[0x1c] != 2 || 0x24 + 2 * n > tl)
        return 0;
    for (i = 0; i < n; i++)
        if (vp_g16(m + 0x24 + 2 * i) != (uint8_t)name[i]) return 0;
    return 1;
}

/* An image (whole, len bytes): 1 one of ours (*o filled), 0 another program's, -1 ours but not
 * usable (dropped: its photo is decoded again). */
static int vp_ours(const uint8_t *b, uint32_t len, struct vp_old *o)
{
    uint32_t ihl = vp_g32(b + 4), nch = vp_g32(b + 12), q, c, seen = 0;
    char name[32];
    if (ihl < VP_II_HL || ihl > len || vp_g32(b + 0x98) != VP_MAGIC) return 0;
    memset(o, 0, sizeof *o);
    o->id = vp_g32(b + 0x10);
    o->date = vp_g32(b + 0x28) - VP_MAC_EPOCH;
    o->size = vp_g32(b + 0x30);
    o->key = vp_g64(b + 0x9c);
    o->sig = vp_g64(b + 0xa4);
    o->slot = vp_g32(b + 0xac);
    o->orient = b[0xb0];
    if (o->slot >= VP_MAX_SLOTS) return -1;
    for (q = ihl, c = 0; c < nch; c++) {
        uint32_t mhl, mtl, nhl, ntl, fmt, k;
        const uint8_t *m = b + q, *n;
        if (len - q < 0x18 || !vp_tag(m, "mhod") || (mhl = vp_g32(m + 4)) < 0x18 || (mtl = vp_g32(m + 8)) < mhl || mtl > len - q)
            return -1;
        if (vp_g16(m + 12) == 2) {
            n = m + mhl;
            if (mtl - mhl < 0x4c || !vp_tag(n, "mhni") || (nhl = vp_g32(n + 4)) < 0x4c || (ntl = vp_g32(n + 8)) < nhl ||
                ntl > mtl - mhl)
                return -1;
            fmt = vp_g32(n + 0x10);
            for (k = 0; k < VP_NFMT && vp_fmt[k].fmt != fmt; k++) {}
            if (k == VP_NFMT || (seen & (1u << k)) || vp_g32(n + 0x18) != VP_BLOCK(k) || vp_g32(n + 0x14) != vp_offset(k, o->slot))
                return -1;
            memcpy(name, ":Thumbs:", 8);
            vp_thumb_file(name + 8, k, vp_fileno(k, o->slot));
            if (!vp_name_is(n + nhl, n + ntl, name)) return -1;
            o->geo[k].vpad = (int16_t)vp_g16(n + 0x1c);
            o->geo[k].hpad = (int16_t)vp_g16(n + 0x1e);
            o->geo[k].h = (int16_t)vp_g16(n + 0x20);
            o->geo[k].w = (int16_t)vp_g16(n + 0x22);
            seen |= 1u << k;
        }
        q += mtl;
    }
    return seen == (1u << VP_NFMT) - 1 ? 1 : -1;
}

static void vp_span_add(struct vp_span *s, uint32_t *n, uint32_t cap, uint32_t off, uint32_t len, int *full)
{
    if (*n && s[*n - 1].off + s[*n - 1].len == off) { s[*n - 1].len += len; return; }
    if (*n == cap) { *full = 1; return; }
    s[*n].off = off;
    s[*n].len = len;
    (*n)++;
}

static int vp_db_images(struct vp_rd *r, uint32_t p, uint32_t end, int verify, uint32_t *mine)
{
    const uint8_t *l = vp_at(r, p, 12);
    uint32_t lhl, count, q, k, nimg_cap;
    int full = 0;
    if (!l || !vp_tag(l, "mhli") || (lhl = vp_g32(l + 4)) < 12 || lhl > end - p) return -1;
    count = vp_g32(l + 8);
    if (count > (end - p) / 0x98u + 1) return -1;
    nimg_cap = count + 1;
    if (!verify && (!(vp_db.img = vp_take(sizeof *vp_db.img * nimg_cap)) || !(vp_db.ours = vp_take(sizeof *vp_db.ours * nimg_cap)) ||
                    !(vp_db.img_ids = vp_take(sizeof *vp_db.img_ids * nimg_cap))))
        return -1;
    for (q = p + lhl, k = 0; k < count; k++) {
        const uint8_t *ii = vp_at(r, q, 0x98), *b;
        uint32_t itl, ihl, id;
        int o = 0;
        struct vp_old tmp;
        if (!ii || !vp_tag(ii, "mhii") || (ihl = vp_g32(ii + 4)) < 0x98 || (itl = vp_g32(ii + 8)) < ihl || itl > end - q)
            return -1;
        id = vp_g32(ii + 0x10);
        if (itl <= VP_RD && (b = vp_at(r, q, itl))) {
            uint32_t c, m = ihl;
            for (c = 0; c < vp_g32(b + 12); c++) {             /* every child inside its image, as Apple reads them */
                uint32_t mtl;
                if (itl - m < 0x18 || !vp_tag(b + m, "mhod") || (mtl = vp_g32(b + m + 8)) < vp_g32(b + m + 4) || mtl > itl - m)
                    return -1;
                if (vp_g16(b + m + 12) == 2 && (mtl - 0x18 < 0x4c || !vp_tag(b + m + vp_g32(b + m + 4), "mhni") ||
                                                vp_g32(b + m + vp_g32(b + m + 4) + 8) > mtl - vp_g32(b + m + 4)))
                    return -1;
                m += mtl;
            }
            o = vp_ours(b, itl, verify ? &tmp : &vp_db.ours[vp_db.nours]);
        }
        if (o > 0) {
            if (verify) (*mine)++;
            else vp_db.nours++;
        } else if (o < 0) {
            if (!verify) vp_db.dropped++;
        } else if (!verify) {
            vp_span_add(vp_db.img, &vp_db.nimg, nimg_cap, q, itl, &full);
            vp_db.img_bytes += itl;
            vp_db.img_ids[vp_db.img_items++] = id;
            if (id > vp_db.max_id) vp_db.max_id = id;
        }
        q += itl;
    }
    return q == end ? 0 : -1;
}

static int vp_db_albums(struct vp_rd *r, uint32_t p, uint32_t end, int verify, uint32_t *n_out)
{
    const uint8_t *l = vp_at(r, p, 12);
    uint32_t lhl, count, q, k;
    int full = 0;
    if (!l || !vp_tag(l, "mhla") || (lhl = vp_g32(l + 4)) < 12 || lhl > end - p) return -1;
    count = vp_g32(l + 8);
    for (q = p + lhl, k = 0; k < count; k++) {
        const uint8_t *a = vp_at(r, q, 0x40);
        uint32_t ahl, atl, nm, ni, id, c, m;
        int ours, master;
        if (!a || !vp_tag(a, "mhba") || (ahl = vp_g32(a + 4)) < 0x40 || (atl = vp_g32(a + 8)) < ahl || atl > end - q ||
            ahl > VP_MAX_HDR)
            return -1;
        nm = vp_g32(a + 0x0c);
        ni = vp_g32(a + 0x10);
        id = vp_g32(a + 0x14);
        master = a[0x1e] == 1;
        if (!(a = vp_at(r, q, ahl))) return -1;
        ours = ahl >= VP_BA_HL && vp_g32(a + 0x94) == VP_ALB_MAGIC;
        if (master && !verify && !vp_db.have_master) {
            memcpy(vp_db.mhdr, a, ahl);
            vp_db.mhl = ahl;
        }
        for (m = q + ahl, c = 0; c < nm; c++) {             /* its strings */
            const uint8_t *s = vp_at(r, m, 12);
            uint32_t stl;
            if (!s || !vp_tag(s, "mhod") || (stl = vp_g32(s + 8)) < 0x18 || stl > q + atl - m) return -1;
            m += stl;
        }
        if (master && !verify && !vp_db.have_master) {
            vp_db.mmhod.off = q + ahl;
            vp_db.mmhod.len = m - (q + ahl);
            if (!(vp_db.mids = vp_take(sizeof *vp_db.mids * (ni + 1)))) return -1;
        }
        for (c = 0; c < ni; c++) {
            const uint8_t *s = vp_at(r, m, 0x14);
            uint32_t stl;
            if (!s || !vp_tag(s, "mhia") || (stl = vp_g32(s + 8)) < 0x14 || stl > q + atl - m) return -1;
            if (master && !verify && !vp_db.have_master) vp_db.mids[vp_db.nmids++] = vp_g32(s + 0x10);
            m += stl;
        }
        if (m != q + atl) return -1;
        if (master && !verify) {
            vp_db.have_master = 1;
            vp_db.master_id = id;
        } else if (!ours && !master && !verify) {
            vp_span_add(vp_db.alb, &vp_db.nalb, VP_MAX_SPANS, q, atl, &full);
            vp_db.alb_bytes += atl;
            vp_db.alb_items++;
            if (id > vp_db.max_id) vp_db.max_id = id;
        }
        if (full) return -1;
        q += atl;
    }
    if (n_out) *n_out = count;
    return q == end ? 0 : -1;
}

static int vp_db_files(struct vp_rd *r, uint32_t p, uint32_t end, int verify)
{
    const uint8_t *l = vp_at(r, p, 12);
    uint32_t lhl, count, q, k, i;
    int full = 0;
    if (!l || !vp_tag(l, "mhlf") || (lhl = vp_g32(l + 4)) < 12 || lhl > end - p) return -1;
    count = vp_g32(l + 8);
    for (q = p + lhl, k = 0; k < count; k++) {
        const uint8_t *f = vp_at(r, q, 0x18);
        uint32_t ftl;
        if (!f || !vp_tag(f, "mhif") || (ftl = vp_g32(f + 8)) < 0x18 || ftl > end - q) return -1;
        if (!verify) {
            for (i = 0; i < VP_NFMT; i++) if (vp_g32(f + 0x10) == vp_fmt[i].fmt) vp_db.have_fmt |= 1u << i;
            vp_span_add(vp_db.mhif, &vp_db.nmhif, VP_MAX_SPANS, q, ftl, &full);
            vp_db.mhif_bytes += ftl;
        }
        if (full) return -1;
        q += ftl;
    }
    return q == end ? 0 : -1;
}

static int vp_u32_cmp(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* Reads the Photo Database at path as Apple's parser does (0xafd5c). verify 0: into vp_db (0 read,
 * 1 none there, -1 there but not readable: replaced as if there were none). verify 1: only checks
 * it and counts its images, ours and albums. */
static int vp_db_read(const char *path, int verify, uint32_t *images, uint32_t *mine, uint32_t *albums)
{
    struct vp_rd r;
    const uint8_t *h;
    uint32_t off, nch, i, hl, size, seen1 = 0;
    size_t mark = vp_a.used;
    int rc = -1, full = 0;
    if (!verify) memset(&vp_db, 0, sizeof vp_db);
    if (vp_rd_open(&r, path) < 0) return 1;
    size = r.size;
    if (!verify) { vp_db.present = 1; vp_db.size = size; }
    if (!(h = vp_at(&r, 0, 0x84)) || !vp_tag(h, "mhfd") || (hl = vp_g32(h + 4)) < 0x84 || hl > VP_MAX_HDR || hl > size ||
        vp_g32(h + 8) != size || vp_g32(h + 12) != 0 || !(h = vp_at(&r, 0, hl)))
        goto out;
    if (!verify) { memcpy(vp_db.hdr, h, hl); vp_db.hl = hl; }
    nch = vp_g32(h + 0x14);
    for (off = hl, i = 0; i < nch; i++) {
        const uint8_t *s = vp_at(&r, off, 16);
        uint32_t shl, stl, type;
        if (!s || !vp_tag(s, "mhsd") || (shl = vp_g32(s + 4)) < 16 || (stl = vp_g32(s + 8)) < shl || stl > size - off) goto out;
        type = vp_g16(s + 12);
        if (type == 1) {
            uint32_t before = vp_db.img_items + vp_db.nours + vp_db.dropped;
            if (vp_db_images(&r, off + shl, off + stl, verify, mine) < 0) goto out;
            if (verify) { const uint8_t *l = vp_at(&r, off + shl, 12); if (!l) goto out; *images += vp_g32(l + 8); }
            seen1 += vp_db.img_items + vp_db.nours + vp_db.dropped - before;
        } else if (type == 2) {
            if (vp_db_albums(&r, off + shl, off + stl, verify, verify ? albums : NULL) < 0) goto out;
        } else if (type == 3) {
            if (vp_db_files(&r, off + shl, off + stl, verify) < 0) goto out;
        } else if (!verify) {
            vp_span_add(vp_db.sets, &vp_db.nsets, VP_MAX_SPANS, off, stl, &full);
            vp_db.sets_bytes += stl;
            if (full) goto out;
        }
        off += stl;
    }
    if (off != size) goto out;
    (void)seen1;
    if (!verify) {
        /* the Photo Library keeps iTunes's images only: ours are written after them anew */
        uint32_t k, m;
        ls_qsort(vp_db.img_ids, vp_db.img_items, sizeof *vp_db.img_ids, vp_u32_cmp);
        for (k = m = 0; k < vp_db.nmids; k++) {
            uint32_t lo = 0, hi = vp_db.img_items;
            while (lo < hi) { uint32_t mid = lo + (hi - lo) / 2; if (vp_db.img_ids[mid] < vp_db.mids[k]) lo = mid + 1; else hi = mid; }
            if (lo < vp_db.img_items && vp_db.img_ids[lo] == vp_db.mids[k]) vp_db.mids[m++] = vp_db.mids[k];
        }
        vp_db.nmids = m;
        vp_db.ok = 1;
    }
    rc = 0;
out:
    vp_rd_close(&r);
    if (rc && !verify) {
        uint32_t keep = vp_db.size;
        vp_a.used = mark;
        memset(&vp_db, 0, sizeof vp_db);
        vp_db.present = 1;
        vp_db.size = keep;
    }
    return rc;
}

/* ---- writing the Photo Database ---- */
static uint32_t vp_str_mhod_len(uint32_t n) { return (0x24u + n + 3u) & ~3u; }

static void vp_put_name(struct vp_wr *w, const char *s)
{
    uint8_t b[0x24];
    uint32_t n = (uint32_t)strlen(s), tl = vp_str_mhod_len(n);
    static const uint8_t zero[4];
    memset(b, 0, sizeof b);
    memcpy(b, "mhod", 4);
    vp_p32(b + 4, 0x18);
    vp_p32(b + 8, tl);
    vp_p16(b + 12, 1);
    b[15] = (uint8_t)(tl - 0x24 - n);
    vp_p32(b + 0x18, n);
    b[0x1c] = 1;                                        /* UTF-8, as libgpod writes album names */
    vp_put(w, b, 0x24);
    vp_put(w, s, n);
    vp_put(w, zero, tl - 0x24 - n);
}

static void vp_put_image(struct vp_wr *w, const struct vp_ent *e)
{
    static uint8_t b[VP_II];
    uint32_t k, i;
    char name[32];
    memset(b, 0, sizeof b);
    memcpy(b, "mhii", 4);
    vp_p32(b + 4, VP_II_HL);
    vp_p32(b + 8, VP_II);
    vp_p32(b + 12, VP_NFMT);
    vp_p32(b + 0x10, e->id);
    vp_p64(b + 0x14, (uint64_t)e->id + 2u);             /* libgpod's song id for a photo */
    vp_p32(b + 0x28, e->date + VP_MAC_EPOCH);
    vp_p32(b + 0x2c, e->date + VP_MAC_EPOCH);
    vp_p32(b + 0x30, e->size);
    vp_p32(b + 0x98, VP_MAGIC);
    vp_p64(b + 0x9c, e->key);
    vp_p64(b + 0xa4, e->sig);
    vp_p32(b + 0xac, e->slot);
    b[0xb0] = e->orient;
    b[0xb1] = 1;                                        /* the trailer's version */
    for (k = 0; k < VP_NFMT; k++) {
        uint8_t *m = b + VP_II_HL + k * VP_THUMB, *n = m + 0x18, *s = n + 0x4c;
        memcpy(m, "mhod", 4);
        vp_p32(m + 4, 0x18);
        vp_p32(m + 8, VP_THUMB);
        vp_p16(m + 12, 2);
        memcpy(n, "mhni", 4);
        vp_p32(n + 4, 0x4c);
        vp_p32(n + 8, 0x4c + VP_NAME_MHOD);
        vp_p32(n + 12, 1);
        vp_p32(n + 0x10, vp_fmt[k].fmt);
        vp_p32(n + 0x14, vp_offset(k, e->slot));
        vp_p32(n + 0x18, VP_BLOCK(k));
        vp_p16(n + 0x1c, (uint32_t)(uint16_t)e->geo[k].vpad);
        vp_p16(n + 0x1e, (uint32_t)(uint16_t)e->geo[k].hpad);
        vp_p16(n + 0x20, (uint32_t)(uint16_t)e->geo[k].h);
        vp_p16(n + 0x22, (uint32_t)(uint16_t)e->geo[k].w);
        vp_p32(n + 0x28, VP_BLOCK(k));
        memcpy(name, ":Thumbs:", 8);
        vp_thumb_file(name + 8, k, vp_fileno(k, e->slot));
        memcpy(s, "mhod", 4);
        vp_p32(s + 4, 0x18);
        vp_p32(s + 8, VP_NAME_MHOD);
        vp_p16(s + 12, 3);
        vp_p32(s + 0x18, 2 * (uint32_t)strlen(name));
        s[0x1c] = 2;                                    /* UTF-16 */
        for (i = 0; name[i]; i++) vp_p16(s + 0x24 + 2 * i, (uint8_t)name[i]);
    }
    vp_put(w, b, VP_II);
}

static void vp_list_hdr(uint8_t *b, const char *tag, uint32_t count)
{
    memset(b, 0, 0x5c);
    memcpy(b, tag, 4);
    vp_p32(b + 4, 0x5c);
    vp_p32(b + 8, count);
}

static void vp_set_hdr(uint8_t *b, uint32_t total, uint32_t type)
{
    memset(b, 0, 0x60);
    memcpy(b, "mhsd", 4);
    vp_p32(b + 4, 0x60);
    vp_p32(b + 8, total);
    vp_p16(b + 12, type);
}

static void vp_album_hdr(uint8_t *b, uint32_t hl, uint32_t total, uint32_t nmhod, uint32_t nimg, uint32_t id, uint32_t type, uint32_t prev)
{
    vp_p32(b + 4, hl);
    vp_p32(b + 8, total);
    vp_p32(b + 0x0c, nmhod);
    vp_p32(b + 0x10, nimg);
    vp_p32(b + 0x14, id);
    b[0x1e] = (uint8_t)type;
    vp_p32(b + 0x3c, prev);
}

static void vp_put_ia(struct vp_wr *w, uint32_t id)
{
    uint8_t b[VP_IA];
    memset(b, 0, sizeof b);
    memcpy(b, "mhia", 4);
    vp_p32(b + 4, VP_IA);
    vp_p32(b + 8, VP_IA);
    vp_p32(b + 0x10, id);
    vp_put(w, b, VP_IA);
}

/* What the new database holds: the entries to write (in order), the master's images that are
 * not ours, and the new place of everything copied (for the next commit). */
struct vp_plan { struct vp_ent **e; const uint32_t *ord; uint32_t n, nal, base, master_id, next_id; };

static int vp_in_db(const struct vp_ent *e) { return e->st == VP_ST_KEEP || e->st == VP_ST_MOVED || e->st == VP_ST_DONE; }

/* Writes the new database to path from the one in place (oldpath) and the plan. The total in *total. */
static int vp_write_db(const char *path, const char *oldpath, const struct vp_plan *p, uint32_t *total_out)
{
    static uint8_t hdr[VP_MAX_HDR], mh[VP_MAX_HDR], b[0x80];   /* not on the loader's stack */
    struct vp_wr w;
    struct vp_rd r;
    uint32_t hl = vp_db.ok ? vp_db.hl : 0x84, set1, set2, set3, master, i, a, total, prev, nn = 0, fmt_missing = 0, n_mhif = 0;
    uint32_t master_hl = vp_db.have_master ? vp_db.mhl : 0x94u;
    uint32_t master_mhod = vp_db.have_master ? vp_db.mmhod.len : vp_str_mhod_len(13);
    uint32_t albums = 0, nalb = 0;
    struct vp_span nimg, nalbs, nmhod, nmhifs, nsets;
    int ok;

    r.fd = -1;
    if (vp_db.ok && (vp_db.img_bytes || vp_db.alb_bytes || vp_db.mhif_bytes || vp_db.sets_bytes || vp_db.have_master) &&
        vp_rd_open(&r, oldpath) < 0)
        return -1;
    for (i = 0; i < p->n; i++) if (vp_in_db(p->e[i])) nn++;
    for (a = 0; a < p->nal; a++)
        if (vp_ls.al[a].n) { albums += VP_BA_HL + vp_str_mhod_len((uint32_t)strlen(vp_ls.al[a].name)) + vp_ls.al[a].n * VP_IA; nalb++; }
    for (i = 0; i < VP_NFMT; i++) if (!(vp_db.have_fmt & (1u << i))) fmt_missing++;
    set1 = 0x60 + 0x5c + vp_db.img_bytes + nn * VP_II;
    master = master_hl + master_mhod + (vp_db.nmids + nn) * VP_IA;
    set2 = 0x60 + 0x5c + master + vp_db.alb_bytes + albums;
    set3 = 0x60 + 0x5c + vp_db.mhif_bytes + fmt_missing * 0x7cu;
    total = hl + set1 + set2 + set3 + vp_db.sets_bytes;
    for (i = 0; i < vp_db.nmhif; i++) {                 /* a span may hold several mhif: count them as Apple will */
        uint32_t q = vp_db.mhif[i].off, end = q + vp_db.mhif[i].len;
        while (q < end) {
            const uint8_t *f = vp_at(&r, q, 12);
            if (!f || vp_g32(f + 8) < 12) { vp_rd_close(&r); return -1; }
            q += vp_g32(f + 8);
            n_mhif++;
        }
    }

    memset(hdr, 0, sizeof hdr);
    if (vp_db.ok) memcpy(hdr, vp_db.hdr, hl);
    else { vp_p32(hdr + 0x10, 2); hdr[0x30] = 2; }
    memcpy(hdr, "mhfd", 4);
    vp_p32(hdr + 4, hl);
    vp_p32(hdr + 8, total);
    vp_p32(hdr + 12, 0);
    vp_p32(hdr + 0x14, 3 + vp_db.nsets);
    vp_p32(hdr + 0x1c, p->next_id);

    memset(&w, 0, sizeof w);
    if (!(w.buf = vp_take(VP_RD))) { vp_rd_close(&r); return -1; }
    if ((w.fd = ls_open_w(path)) < 0) { vp_rd_close(&r); return -1; }
    vp_put(&w, hdr, hl);
    vp_set_hdr(b, set1, 1); vp_put(&w, b, 0x60);
    vp_list_hdr(b, "mhli", vp_db.img_items + nn); vp_put(&w, b, 0x5c);
    nimg.off = w.total;
    for (i = 0; i < vp_db.nimg; i++) vp_copy(&w, &r, vp_db.img[i].off, vp_db.img[i].len);
    nimg.len = w.total - nimg.off;
    for (i = 0; i < p->n; i++) if (vp_in_db(p->e[i])) vp_put_image(&w, p->e[i]);

    vp_set_hdr(b, set2, 2); vp_put(&w, b, 0x60);
    vp_list_hdr(b, "mhla", 1 + vp_db.alb_items + nalb); vp_put(&w, b, 0x5c);
    {                                                   /* the Photo Library: iTunes's images, then ours */
        memset(mh, 0, sizeof mh);
        if (vp_db.have_master) memcpy(mh, vp_db.mhdr, master_hl);
        memcpy(mh, "mhba", 4);
        vp_album_hdr(mh, master_hl, master, vp_db.have_master ? vp_g32(mh + 0x0c) : 1, vp_db.nmids + nn, p->master_id, 1,
                     vp_db.have_master ? vp_g32(mh + 0x3c) : 0x64u);
        vp_put(&w, mh, master_hl);
        nmhod.off = w.total;
        if (vp_db.have_master) vp_copy(&w, &r, vp_db.mmhod.off, vp_db.mmhod.len);
        else vp_put_name(&w, "Photo Library");
        nmhod.len = w.total - nmhod.off;
        for (i = 0; i < vp_db.nmids; i++) vp_put_ia(&w, vp_db.mids[i]);
        for (i = 0; i < p->n; i++) if (vp_in_db(p->e[i])) vp_put_ia(&w, p->e[i]->id);
    }
    nalbs.off = w.total;
    for (i = 0; i < vp_db.nalb; i++) vp_copy(&w, &r, vp_db.alb[i].off, vp_db.alb[i].len);
    nalbs.len = w.total - nalbs.off;
    prev = p->master_id;
    for (i = 0; i < p->nal; i++) {                      /* ours, by name */
        uint8_t ah[VP_BA_HL];
        const struct vp_alb *al = &vp_ls.al[a = p->ord[i]];
        uint32_t j;
        if (!al->n) continue;
        memset(ah, 0, sizeof ah);
        memcpy(ah, "mhba", 4);
        vp_album_hdr(ah, VP_BA_HL, VP_BA_HL + vp_str_mhod_len((uint32_t)strlen(al->name)) + al->n * VP_IA, 1, al->n, al->id, 2, prev);
        vp_p32(ah + 0x94, VP_ALB_MAGIC);
        vp_put(&w, ah, VP_BA_HL);
        vp_put_name(&w, al->name);
        for (j = 0; j < p->n; j++)
            if (vp_in_db(p->e[j]) && p->e[j]->album == a) vp_put_ia(&w, p->e[j]->id);
        prev = al->id;
    }

    vp_set_hdr(b, set3, 3); vp_put(&w, b, 0x60);
    vp_list_hdr(b, "mhlf", n_mhif + fmt_missing); vp_put(&w, b, 0x5c);
    nmhifs.off = w.total;
    for (i = 0; i < vp_db.nmhif; i++) vp_copy(&w, &r, vp_db.mhif[i].off, vp_db.mhif[i].len);
    for (i = 0; i < VP_NFMT; i++) {
        if (vp_db.have_fmt & (1u << i)) continue;
        memset(b, 0, 0x7c);
        memcpy(b, "mhif", 4);
        vp_p32(b + 4, 0x7c);
        vp_p32(b + 8, 0x7c);
        vp_p32(b + 0x10, vp_fmt[i].fmt);
        vp_p32(b + 0x14, VP_BLOCK(i));
        vp_put(&w, b, 0x7c);
    }
    nmhifs.len = w.total - nmhifs.off;
    nsets.off = w.total;
    for (i = 0; i < vp_db.nsets; i++) vp_copy(&w, &r, vp_db.sets[i].off, vp_db.sets[i].len);
    nsets.len = w.total - nsets.off;
    ok = vp_flush(&w) == 0 && w.total == total;
    if (ls_close(w.fd) < 0) ok = 0;
    vp_rd_close(&r);
    *total_out = total;
    if (!ok) return -1;

    /* what the database in place will hold once this one replaces it, for the next commit */
    vp_db.nimg = nimg.len ? 1 : 0;
    if (nimg.len) vp_db.img[0] = nimg;
    vp_db.nalb = nalbs.len ? 1 : 0; vp_db.alb[0] = nalbs;
    vp_db.mmhod = nmhod;
    vp_db.mhl = master_hl;
    vp_db.nmhif = nmhifs.len ? 1 : 0; vp_db.mhif[0] = nmhifs;
    vp_db.mhif_bytes = nmhifs.len;
    vp_db.have_fmt = (1u << VP_NFMT) - 1;
    vp_db.nsets = nsets.len ? 1 : 0; vp_db.sets[0] = nsets;
    memcpy(vp_db.hdr, hdr, hl);
    vp_db.hl = hl;
    memcpy(vp_db.mhdr, mh, master_hl);                  /* the Photo Library's header as written */
    vp_db.have_master = 1;
    vp_db.master_id = p->master_id;
    return 0;
}

/* ---- the replace ---- */
static int vp_paths(const char *root, char *db, char *nw, char *old)
{
    return vp_cat(db, 512, root, VP_DB, NULL) && vp_cat(nw, 520, db, ".new", NULL) && vp_cat(old, 520, db, ".old", NULL);
}

int vp_recover(const char *root)
{
    static char db[512], nw[520], old[520];
    uint32_t s, m;
    if (!vp_paths(root, db, nw, old)) return -1;
    if (vp_stat(db, &s, &m) == 0) return 0;
    if (vp_stat(nw, &s, &m) == 0) {
        if (ls_rename(nw, db) < 0) return -1;
        ls_remove(old);                                 /* as the replace itself would have */
        return 2;
    }
    if (vp_stat(old, &s, &m) == 0) return ls_rename(old, db) < 0 ? -1 : 3;
    return 0;
}

static int vp_fail(struct vp_result *r, const char *msg)
{
    size_t i;
    for (i = 0; msg[i] && i < sizeof r->msg - 1; i++) r->msg[i] = msg[i];
    r->msg[i] = 0;
    r->peak = (uint32_t)vp_a.peak;
    return -1;
}

/* Puts a database for the plan in place: .new written and checked, then renamed. */
static int vp_commit(const char *db, const char *nw, const char *old, const struct vp_plan *p, struct vp_result *r,
                     const char **msg)
{
    uint32_t total = 0, images = 0, mine = 0, albums = 0, a, i, nal = 0, nours = 0, nlib;
    size_t mark = vp_a.used;
    for (a = 0; a < p->nal; a++) vp_ls.al[a].n = 0;      /* what this database holds */
    for (i = 0; i < p->n; i++) {
        if (!vp_in_db(p->e[i])) continue;
        nours++;
        if (p->e[i]->album != VP_NONE) vp_ls.al[p->e[i]->album].n++;
    }
    nlib = vp_db.img_items + nours;
    for (a = 0; a < p->nal; a++) if (vp_ls.al[a].n) nal++;
    if (vp_write_db(nw, db, p, &total) < 0) { vp_a.used = mark; ls_remove(nw); *msg = "can't write Photo Database.new"; return -1; }
    vp_a.used = mark;
    if (vp_db_read(nw, 1, &images, &mine, &albums) < 0 || images != nlib || mine != nours ||
        albums != 1 + vp_db.alb_items + nal) {
        vp_a.used = mark;
        ls_remove(nw);
        *msg = "Photo Database.new did not check out";
        return -1;
    }
    vp_a.used = mark;
    ls_remove(old);
    if (vp_db.present && ls_rename(db, old) < 0) { ls_remove(nw); *msg = "can't move the old Photo Database"; return -1; }
    if (ls_rename(nw, db) < 0) {
        if (vp_db.present) ls_rename(old, db);
        *msg = "can't put the new Photo Database in place";
        return -1;
    }
    ls_remove(old);
    vp_db.present = vp_db.ok = 1;
    vp_db.size = total;
    r->wrote = 1;
    r->commits++;
    r->db_bytes = total;
    return 0;
}

/* ---- the run ---- */
static int vp_ent_key_cmp(const void *a, const void *b)
{
    uint64_t x = (*(const struct vp_ent *const *)a)->key, y = (*(const struct vp_ent *const *)b)->key;
    return (x > y) - (x < y);
}
static int vp_old_key_cmp(const void *a, const void *b)
{
    uint64_t x = ((const struct vp_old *)a)->key, y = ((const struct vp_old *)b)->key;
    return (x > y) - (x < y);
}
static int vp_old_sig_cmp(const void *a, const void *b)
{
    const struct vp_old *const *x = a, *const *y = b;
    if ((*x)->sig != (*y)->sig) return (*x)->sig > (*y)->sig ? 1 : -1;
    return (*x)->key > (*y)->key ? 1 : (*x)->key < (*y)->key ? -1 : 0;
}
static uint32_t *vp_rank;                               /* album index -> its place in name order */
static int vp_ent_show_cmp(const void *a, const void *b)
{
    const struct vp_ent *x = *(const struct vp_ent *const *)a, *y = *(const struct vp_ent *const *)b;
    uint32_t ra = x->album == VP_NONE ? 0 : vp_rank[x->album] + 1, rb = y->album == VP_NONE ? 0 : vp_rank[y->album] + 1;
    if (ra != rb) return ra < rb ? -1 : 1;
    return vp_natcmp(x->path, y->path);
}
static const struct vp_alb *vp_sort_al;
static int vp_alb_cmp(const void *a, const void *b)
{
    return vp_natcmp(vp_sort_al[*(const uint32_t *)a].name, vp_sort_al[*(const uint32_t *)b].name);
}

/* Removes our .ithmb files past the last one the database uses (all of them when it uses none). */
static void vp_trim(const char *root, uint32_t slots_used)
{
    static char path[512];
    uint32_t k, no, s, m;
    for (k = 0; k < VP_NFMT; k++) {
        uint32_t keep = slots_used ? vp_fileno(k, slots_used - 1) : VP_FILE_NO - 1;
        for (no = keep + 1; no < 100u; no++) {
            if (!vp_thumb_path(path, sizeof path, root, k, no) || vp_stat(path, &s, &m) != 0) break;
            ls_remove(path);
        }
    }
}

static void vp_check_fill(const char *root, const char *db, struct vp_check *now, uint32_t ours, uint32_t lib, uint32_t pending)
{
    uint32_t s = 0, m = 0;
    now->fp_lo = (uint32_t)vp_ls.fp;
    now->fp_hi = (uint32_t)(vp_ls.fp >> 32);
    now->entries = vp_ls.fpn;
    if (vp_stat(db, &s, &m) != 0) s = m = 0;
    now->db_size = s;
    now->db_mtime = m;
    vp_slots(root, &now->thumbs);
    now->pending = pending;
    now->ours = ours;
    now->library = lib;
}

int vp_sync(const char *root, void *mem, size_t memsz, const struct vp_check *last, struct vp_check *now, struct vp_result *r)
{
    static char db[512], nw[520], old[520], tpath[600];      /* not on the loader's stack */
    struct vp_ent **byk, **show;
    struct vp_old **bysig = NULL;
    struct vp_plan plan;
    struct vp_thumbs th;
    uint8_t *used = NULL, *blk[VP_NFMT];
    const char *msg = "out of memory";
    uint32_t i, j, k, n, nslots, thumbs, ntodo = 0, done = 0, since = 0, tcommit, ours_n, lib_n, slots_used = 0, next_slot = 0;
    uint32_t t0 = vp_usec(), tdec = 0, ds = 0, dm = 0;
    int changed = 0, err = 0, held = 0;

    memset(r, 0, sizeof *r);
    memset(now, 0, sizeof *now);
    vp_a.base = mem;
    vp_a.size = memsz & ~(size_t)7u;
    vp_a.used = vp_a.peak = 0;
    for (k = 0; k < VP_NFMT; k++) th.fd[k] = -1;
    if (!vp_paths(root, db, nw, old)) return vp_fail(r, "path too long");
    if ((r->recovered = vp_recover(root)) < 0) return vp_fail(r, "can't finish a Photo Database replace");
    if (!(vp_rdbuf = vp_take(VP_RD))) return vp_fail(r, msg);

    /* the listing */
    if (vp_list(root, r) < 0) return vp_fail(r, "no memory for the listing");
    r->list_usec = vp_usec() - t0;
    r->photos = (int)vp_ls.n;
    for (i = 0; i < vp_ls.nal; i++) vp_ls.al[i].n = 0;
    for (i = 0; i < vp_ls.n; i++) if (vp_ls.e[i].album != VP_NONE) vp_ls.al[vp_ls.e[i].album].n++;
    for (i = 0; i < vp_ls.nal; i++) if (vp_ls.al[i].n) r->albums++;

    /* nothing more to do when the listing and the database are those of the last run */
    if (vp_stat(db, &ds, &dm) != 0) ds = dm = 0;
    vp_slots(root, &thumbs);
    if (last && !r->recovered && !last->pending && last->fp_lo == (uint32_t)vp_ls.fp && last->fp_hi == (uint32_t)(vp_ls.fp >> 32) &&
        last->entries == vp_ls.fpn && last->db_size == ds && last->db_mtime == dm && last->thumbs == thumbs) {
        *now = *last;
        r->listed = 1;
        r->ours = (int)last->ours;
        r->library = (int)last->library;
        r->kept = r->ours;
        r->foreign = (int)(last->library - last->ours);
        r->usec = vp_usec() - t0;
        r->peak = (uint32_t)vp_a.peak;
        return 0;
    }

    /* the database and the thumbnails in place */
    vp_db_read(db, 0, NULL, NULL, NULL);
    if (!vp_db.img && !(vp_db.img = vp_take(sizeof *vp_db.img))) return vp_fail(r, msg);
    r->foreign = (int)vp_db.img_items;
    nslots = vp_slots(root, &thumbs);
    if (nslots > VP_MAX_SLOTS) nslots = VP_MAX_SLOTS;
    if (!(used = vp_take(VP_MAX_SLOTS / 8 + 8))) return vp_fail(r, msg);
    memset(used, 0, VP_MAX_SLOTS / 8 + 8);
    for (i = 0; i < vp_db.nours; i++) used[vp_db.ours[i].slot / 8] |= (uint8_t)(1u << (vp_db.ours[i].slot % 8));
    ls_qsort(vp_db.ours, vp_db.nours, sizeof *vp_db.ours, vp_old_key_cmp);

    /* each photo: kept, moved (same name, size and time elsewhere) or to decode */
    if (!(byk = vp_take(sizeof *byk * (vp_ls.n + 1))) || !(show = vp_take(sizeof *show * (vp_ls.n + 1)))) return vp_fail(r, msg);
    for (i = 0; i < vp_ls.n; i++) byk[i] = show[i] = &vp_ls.e[i];
    ls_qsort(byk, vp_ls.n, sizeof *byk, vp_ent_key_cmp);
    for (i = j = 0; i < vp_ls.n; i++) {
        struct vp_ent *e = byk[i];
        while (j < vp_db.nours && vp_db.ours[j].key < e->key) j++;
        e->st = VP_ST_NEW;
        if (j < vp_db.nours && vp_db.ours[j].key == e->key && !vp_db.ours[j].taken) {
            struct vp_old *o = &vp_db.ours[j];
            o->taken = 1;
            if (o->sig == e->sig && o->slot < nslots) {
                e->st = VP_ST_KEEP;
                e->slot = o->slot;
                e->date = o->date;
                e->orient = o->orient;
                memcpy(e->geo, o->geo, sizeof e->geo);
            } else {
                e->st = VP_ST_TODO;
                e->why = o->sig == e->sig ? VP_WHY_REPAIR : VP_WHY_CHANGED;
            }
        }
    }
    n = 0;
    if (vp_db.nours && !(bysig = vp_take(sizeof *bysig * vp_db.nours))) return vp_fail(r, msg);
    for (i = 0; i < vp_db.nours; i++) if (!vp_db.ours[i].taken && vp_db.ours[i].slot < nslots) bysig[n++] = &vp_db.ours[i];
    ls_qsort(bysig, n, sizeof *bysig, vp_old_sig_cmp);
    for (i = 0; i < vp_ls.n; i++) {
        struct vp_ent *e = byk[i];
        uint32_t lo = 0, hi = n;
        if (e->st != VP_ST_NEW) continue;
        while (lo < hi) {                               /* the first old photo with this signature */
            uint32_t m = lo + (hi - lo) / 2;
            if (bysig[m]->sig < e->sig) lo = m + 1;
            else hi = m;
        }
        while (lo < n && bysig[lo]->sig == e->sig && bysig[lo]->taken) lo++;
        if (lo < n && bysig[lo]->sig == e->sig) {
            struct vp_old *o = bysig[lo];
            o->taken = 1;
            e->st = VP_ST_MOVED;
            e->slot = o->slot;
            e->date = o->date;
            e->orient = o->orient;
            memcpy(e->geo, o->geo, sizeof e->geo);
            r->moved++;
            continue;
        }
        e->st = VP_ST_TODO;
        e->why = VP_WHY_NEW;
    }
    for (i = 0; i < vp_db.nours; i++) if (!vp_db.ours[i].taken) r->removed++;
    if (vp_db.dropped) changed = 1;

    /* the order they show in: the Photo Library's photos first, then the albums by name */
    if (!(vp_rank = vp_take(sizeof *vp_rank * (vp_ls.nal + 1)))) return vp_fail(r, msg);
    {
        uint32_t *ord = vp_take(sizeof *ord * (vp_ls.nal + 1));
        if (!ord) return vp_fail(r, msg);
        for (i = 0; i < vp_ls.nal; i++) ord[i] = i;
        vp_sort_al = vp_ls.al;
        ls_qsort(ord, vp_ls.nal, sizeof *ord, vp_alb_cmp);
        for (i = 0; i < vp_ls.nal; i++) vp_rank[ord[i]] = i;
        plan.ord = ord;
    }
    ls_qsort(show, vp_ls.n, sizeof *show, vp_ent_show_cmp);

    /* the photo limit: the first VP_MAX_PHOTOS in that order */
    for (i = n = 0; i < vp_ls.n; i++) {
        struct vp_ent *e = show[i];
        if (e->st == VP_ST_KEEP || e->st == VP_ST_MOVED || e->st == VP_ST_TODO) {
            if (n++ < VP_MAX_PHOTOS) continue;
            if (e->st != VP_ST_TODO) r->removed++;
            e->st = VP_ST_FAILED;
            vp_note(r, e->path, VP_SKIP_LIMIT);
        }
    }
    for (i = 0; i < vp_ls.n; i++) if (show[i]->st == VP_ST_TODO) ntodo++;

    /* ids: iTunes's stay; ours after them, then our albums and the Photo Library */
    plan.e = show;
    plan.n = vp_ls.n;
    plan.nal = vp_ls.nal;
    if (vp_db.img_items || vp_db.alb_items) {           /* iTunes's library: its Photo Library keeps its id */
        if (vp_db.master_id > vp_db.max_id) vp_db.max_id = vp_db.master_id;
    } else {
        vp_db.have_master = 0;
    }
    plan.base = vp_db.max_id + 1 > 0x40u ? vp_db.max_id + 1 : 0x40u;
    for (i = 0; i < vp_ls.n; i++) show[i]->id = plan.base + i;
    for (i = 0; i < vp_ls.nal; i++) vp_ls.al[i].id = plan.base + vp_ls.n + vp_rank[i];
    plan.master_id = vp_db.have_master ? vp_db.master_id : plan.base + vp_ls.n + vp_ls.nal;
    plan.next_id = plan.base + vp_ls.n + vp_ls.nal + 1;
    if (plan.master_id >= plan.next_id) plan.next_id = plan.master_id + 1;

    /* decode the new and changed photos, each into a slot the database in place does not use */
    if (ntodo) {
        uint8_t *jpg = NULL;
        if (vp_hold()) { held = 2; }
        for (k = 0; k < VP_NFMT; k++) if (!(blk[k] = vp_take(VP_BLOCK(k)))) return vp_fail(r, msg);
        if (!held) {
            if (!vp_cat(tpath, sizeof tpath, root, VP_THUMBS, NULL)) return vp_fail(r, "path too long");
            vp_mkdir(tpath);
        }
        tcommit = vp_usec();
        for (i = 0; i < vp_ls.n && !err; i++) {
            struct vp_ent *e = show[i];
            struct vp_jpeg jp;
            size_t mark;
            uint32_t td, slot;
            int fd, rc;
            long got;
            if (e->st != VP_ST_TODO) continue;
            if (held || (done && vp_hold())) { if (!held) held = 1; e->st = VP_ST_LATER; r->postponed++; continue; }
            {                                           /* the time left, once two photos tell it (0: not yet) */
                uint32_t left = done >= 2 ? (uint32_t)((uint64_t)tdec / done * (ntodo - done) / 1000000u) : 0;
                vp_progress(done, ntodo, done >= 2 && !left ? 1u : left);
            }
            td = vp_usec();
            mark = vp_a.used;
            rc = VP_SKIP_DAMAGED;
            if (!vp_cat(tpath, sizeof tpath, root, VP_DIR "/", e->path)) rc = VP_SKIP_DAMAGED;
            else if (e->size > VP_JPEG_MAX) rc = VP_SKIP_LARGE;
            else if ((fd = ls_open_r(tpath)) >= 0) {
                if (!(jpg = vp_take(e->size + 1))) rc = VP_SKIP_LARGE;
                else if ((got = ls_read(fd, jpg, (long)e->size)) == (long)e->size && (rc = vp_probe(jpg, e->size, &jp)) < 0)
                    rc = vp_render(jpg, e->size, &jp, blk, e->geo);
                ls_close(fd);
            }
            vp_a.used = mark;
            if (rc) { e->st = VP_ST_FAILED; vp_note(r, e->path, rc); done++; continue; }
            e->orient = (uint8_t)jp.orient;
            e->date = jp.date ? jp.date : e->mtime;
            while (next_slot < nslots && (used[next_slot / 8] & (1u << (next_slot % 8)))) next_slot++;
            slot = next_slot < nslots ? next_slot++ : nslots;
            if (slot >= VP_MAX_SLOTS) { e->st = VP_ST_FAILED; vp_note(r, e->path, VP_SKIP_LIMIT); done++; continue; }
            if (vp_thumbs_write(&th, root, slot, blk) < 0) { err = 1; msg = "can't write the thumbnails"; break; }
            if (slot == nslots) next_slot = ++nslots;
            used[slot / 8] |= (uint8_t)(1u << (slot % 8));
            e->slot = slot;
            e->st = VP_ST_DONE;
            if (e->why == VP_WHY_NEW) r->added++;
            else if (e->why == VP_WHY_CHANGED) r->updated++;
            else r->repaired++;
            done++;
            since++;
            td = vp_usec() - td;
            tdec += td;
            r->decoded++;
            if (td > r->max_decode_usec) r->max_decode_usec = td;
            if (since >= VP_COMMIT_N || (since && vp_usec() - tcommit >= VP_COMMIT_USEC)) {
                vp_thumbs_close(&th, &err);
                if (err) { msg = "can't write the thumbnails"; break; }
                if (vp_commit(db, nw, old, &plan, r, &msg) < 0) { err = 1; break; }
                since = 0;
                tcommit = vp_usec();
            }
        }
        vp_thumbs_close(&th, &err);
        if (err) return vp_fail(r, msg);
        vp_progress(done, ntodo, 0);
        (void)jpg;
    }
    r->decode_usec = tdec;
    r->held = held;

    /* the album sizes and the counts */
    for (i = 0; i < vp_ls.nal; i++) vp_ls.al[i].n = 0;
    ours_n = 0;
    for (i = 0; i < vp_ls.n; i++) {
        if (!vp_in_db(show[i])) continue;
        ours_n++;
        if (show[i]->st == VP_ST_KEEP) r->kept++;
        if (show[i]->album != VP_NONE) vp_ls.al[show[i]->album].n++;
        if (show[i]->slot + 1 > slots_used) slots_used = show[i]->slot + 1;
    }
    lib_n = vp_db.img_items + ours_n;
    r->ours = (int)ours_n;
    r->library = (int)lib_n;
    r->albums = 0;
    for (i = 0; i < vp_ls.nal; i++) if (vp_ls.al[i].n) r->albums++;
    r->slots = nslots;
    if (r->added || r->updated || r->repaired || r->moved || r->removed) changed = 1;
    if (!vp_db.ok && ours_n) changed = 1;

    /* the database, when what it should say has changed since the last one put in place (a commit
       during the run already holds the moves and removals) */
    if (r->commits ? since > 0 : changed) {
        if (lib_n) {
            if (vp_commit(db, nw, old, &plan, r, &msg) < 0) return vp_fail(r, msg);
        } else if (vp_db.present && vp_db.ok) {
            /* nothing of ours and nothing of iTunes's: no database, as on an iPod without photos */
            if (ls_remove(db) < 0) return vp_fail(r, "can't remove the Photo Database");
            vp_db.present = 0;
            r->wrote = 1;
        }
    }
    if (r->wrote || !ours_n) vp_trim(root, ours_n ? slots_used : 0);

    vp_check_fill(root, db, now, ours_n, lib_n, (uint32_t)r->postponed);
    r->usec = vp_usec() - t0;
    r->peak = (uint32_t)vp_a.peak;
    return 0;
}
