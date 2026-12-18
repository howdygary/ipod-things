/* SPDX-License-Identifier: GPL-3.0-only */
/* Album art for the iPod Video music folder sync.
 *
 * What Apple's firmware 1.3 needs (README.md, "Album art"): iPod_Control\Artwork\ArtworkDB with
 * an image (mhii) whose song id is the track's dbid, holding a thumbnail (an mhod of type 2 with
 * an mhni) for each of the two cover formats, 1028 (100 x 100, Now Playing) and 1029 (200 x 200,
 * the full-size view): the mhni names an .ithmb file in that folder and the offset of the pixels
 * in it (RGB565, little-endian, rows of the width). And the track's has-artwork byte (mhit + 0xa4)
 * set to 1, which Apple's parser turns into bit 6 of the track's flags (+0x1c), all its
 * HasArtwork() reads. There is one image per track on this iPod (the parser ignores mhit + 0x160,
 * the image link of later iPods); images may share thumbnails.
 *
 * After the music sync, art_sync():
 *  - takes an album to be a folder with songs, and its cover to be the first of: an image named
 *    cover, folder, front, albumart or album (.jpg, .jpeg) in the folder; the picture in the tags
 *    of the folder's first song (ID3 APIC, MP4 covr); another .jpg in the folder (not one named
 *    back, cd, disc, inlay ...);
 *  - decodes the covers of new and changed albums only (foldersync's rbjpeg: baseline JPEG) to
 *    200 x 200, averages that to 100 x 100 and writes both in a slot of the sync's own files,
 *    F1028_50.ithmb and F1029_50.ithmb, never over a slot the ArtworkDB in place uses (the slots
 *    it stops using are free the next time);
 *  - writes ArtworkDB.new with the images of other tracks (iTunes's) copied as they were and one
 *    image per song from Music, checks it, and renames it into place (ArtworkDB -> .old,
 *    .new -> ArtworkDB, .old removed); art_recover() finishes a replace cut short;
 *  - leaves the iTunesDB alone: MusicFolderSync.art keeps the dbids of the songs with art, and
 *    vsync.c sets their has-artwork bit while Apple parses (vs_loc_db_hook).
 * Each image of ours carries its album's key and cover signature in 24 bytes after Apple's
 * 0x98-byte header (Apple's parser skips header bytes it does not use), so the ArtworkDB on the
 * drive says which slot holds which album's cover and nothing is decoded twice. */
#include <stddef.h>
#include <stdint.h>

#include "vart.h"
#include "../../extensions/foldersync/rbjpeg.h"

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);

#define ART_FMT_S     1028u
#define ART_FMT_L     1029u
#define ART_SIDE_S    100u
#define ART_SIDE_L    200u
#define ART_SZ_S      (ART_SIDE_S * ART_SIDE_S * 2u)     /* 20,000 bytes */
#define ART_SZ_L      (ART_SIDE_L * ART_SIDE_L * 2u)     /* 80,000 bytes */
#define ART_MAGIC     0x52415356u                       /* 'VSAR', after an image header of ours */
#define ART_II_HL     0xb0u                             /* Apple's 0x98 bytes and ours */
#define ART_NAME_MHOD 0x44u                             /* 0x18 + 0x0c + ":F1028_50.ithmb" (30) + 2 */
#define ART_MHNI      (0x4cu + ART_NAME_MHOD)
#define ART_THUMB     (0x18u + ART_MHNI)
#define ART_II        (ART_II_HL + 2u * ART_THUMB)        /* an image of ours: 512 bytes */
#define ART_RD        (64u * 1024u)                     /* read and write windows */
#define ART_JPEG_MAX  (8u << 20)
#define ART_MAX_SLOTS 26000u                            /* 26,000 x 80,000 bytes stays under 2 GB */
#define ART_NOSLOT    0xffffffffu
#define ART_CHUNK     16384u
#define ART_FNV0      0xcbf29ce484222325ull
#define ART_FNVP      0x100000001b3ull
#define ART_CACHE_MAGIC 0x43415356u                     /* 'VSAC' */
#define ART_CACHE_VER   1u
enum { ART_ST_OK = 1, ART_ST_NONE = 2, ART_ST_FAILED = 3 };

#define ART_ITHMB_S ART_ART_DIR "/F1028_" ART_FILE_NO ".ithmb"
#define ART_ITHMB_L ART_ART_DIR "/F1029_" ART_FILE_NO ".ithmb"
static const char art_name_s[] = ":F1028_" ART_FILE_NO ".ithmb";
static const char art_name_l[] = ":F1029_" ART_FILE_NO ".ithmb";

static uint32_t art_g32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t art_g16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static uint64_t art_g64(const uint8_t *p) { return art_g32(p) | (uint64_t)art_g32(p + 4) << 32; }
static uint32_t art_be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void art_p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void art_p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void art_p64(uint8_t *p, uint64_t v) { art_p32(p, (uint32_t)v); art_p32(p + 4, (uint32_t)(v >> 32)); }
static int art_tag(const uint8_t *p, const char *t) { return p[0] == (uint8_t)t[0] && p[1] == (uint8_t)t[1] && p[2] == (uint8_t)t[2] && p[3] == (uint8_t)t[3]; }

static uint64_t art_fnv(uint64_t h, const void *s, uint32_t n)
{
    const uint8_t *p = s;
    while (n--) { h ^= *p++; h *= ART_FNVP; }
    return h;
}
static uint64_t art_fnv32(uint64_t h, uint32_t v)
{
    uint8_t b[4];
    art_p32(b, v);
    return art_fnv(h, b, 4);
}

static int art_lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int art_alpha(int c) { c = art_lc(c); return c >= 'a' && c <= 'z'; }
static int art_streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int art_eq_ci(const char *a, const char *b) { while (*a && art_lc(*a) == art_lc(*b)) { a++; b++; } return !*a && !*b; }
static int art_ends_ci(const char *s, const char *e)
{
    size_t n = strlen(s), k = strlen(e);
    return n > k && art_eq_ci(s + n - k, e);
}
static int art_has_ci(const char *s, const char *w)
{
    size_t i, k;
    for (i = 0; s[i]; i++) {
        for (k = 0; w[k] && art_lc(s[i + k]) == w[k]; k++) {}
        if (!w[k]) return 1;
    }
    return 0;
}
/* w (lower case) as a word of s: not inside a longer run of letters */
static int art_word_ci(const char *s, const char *w)
{
    size_t i, k;
    for (i = 0; s[i]; i++) {
        if (i && art_alpha(s[i - 1])) continue;
        for (k = 0; w[k] && art_lc(s[i + k]) == w[k]; k++) {}
        if (!w[k] && !art_alpha(s[i + k])) return 1;
    }
    return 0;
}

/* d = a b c, 0 if it does not fit */
static int art_cat(char *d, size_t cap, const char *a, const char *b, const char *c)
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

/* ---- album keys and cover signatures ----
 * An album's key is FNV-1a over the code points of its folder ("/Music/A/B"), separators as '/'
 * and ASCII letters in lower case: the same from the listing (UTF-8) and from a song's location
 * in the iTunesDB (":Music:A:B:song.mp3", UTF-16; libsync converts without normalizing). */
static uint64_t art_key_cp(uint64_t h, uint32_t c)
{
    if (c == ':' || c == '\\') c = '/';
    if (c >= 'A' && c <= 'Z') c += 32;
    return art_fnv32(h, c);
}
static uint64_t art_key_utf8(const char *s, uint32_t n)
{
    uint64_t h = ART_FNV0;
    uint32_t i = 0;
    while (i < n) {
        uint32_t c = (uint8_t)s[i++], need = 0, k;
        if (c >= 0xf0 && c < 0xf8) { c &= 7u; need = 3; }
        else if (c >= 0xe0 && c < 0xf0) { c &= 15u; need = 2; }
        else if (c >= 0xc0 && c < 0xe0) { c &= 31u; need = 1; }
        for (k = 0; k < need && i < n && ((uint8_t)s[i] & 0xc0u) == 0x80u; k++, i++)
            c = c << 6 | ((uint8_t)s[i] & 0x3fu);
        h = art_key_cp(h, c);
    }
    return h;
}
static uint64_t art_key_utf16(const uint8_t *u, uint32_t units)
{
    uint64_t h = ART_FNV0;
    uint32_t i;
    for (i = 0; i < units; i++) {
        uint32_t c = art_g16(u + 2 * i), d;
        if (c >= 0xd800u && c < 0xdc00u && i + 1 < units && (d = art_g16(u + 2 * i + 2)) >= 0xdc00u && d < 0xe000u) {
            c = 0x10000u + ((c - 0xd800u) << 10) + (d - 0xdc00u);
            i++;
        }
        h = art_key_cp(h, c);
    }
    return h;
}
static uint64_t art_sig(uint64_t h, char kind, const char *name, uint32_t size, uint32_t mtime)
{
    h = art_fnv(h, &kind, 1);
    h = art_fnv(h, name, (uint32_t)strlen(name) + 1);
    h = art_fnv32(h, size);
    return art_fnv32(h, mtime);
}

/* ---- the albums the listing found (libsync's album_cb, during the music sync) ---- */
struct art_chunk { struct art_chunk *next; uint32_t used, pad; uint8_t b[ART_CHUNK]; };
/* the folder, the named cover, the first song and another image: strings one after the other */
struct art_rec { uint64_t key, sig; uint16_t n[4]; char s[]; };
static struct { struct art_chunk *head; uint32_t n; int bad; } art_col;

void art_end(void)
{
    struct art_chunk *c = art_col.head, *x;
    for (; c; c = x) {
        x = c->next;
        art_free(c);
    }
    art_col.head = NULL;
    art_col.n = 0;
    art_col.bad = 0;
}

void art_begin(void) { art_end(); }

static uint32_t art_rec_size(const struct art_rec *r)
{
    return ((uint32_t)sizeof *r + r->n[0] + r->n[1] + r->n[2] + r->n[3] + 4u + 7u) & ~7u;
}
static const char *art_rec_str(const struct art_rec *r, int i)
{
    const char *s = r->s;
    int k;
    for (k = 0; k < i; k++) s += r->n[k] + 1;
    return s;
}

/* A named cover's rank (cover.jpg first), -1 if it is not one. */
static int art_named(const char *nm)
{
    static const char *const stem[5] = { "cover", "folder", "front", "albumart", "album" };
    int i, k;
    for (i = 0; i < 5; i++) {
        for (k = 0; stem[i][k] && art_lc(nm[k]) == stem[i][k]; k++) {}
        if (stem[i][k]) continue;
        if (art_eq_ci(nm + k, ".jpg")) return 2 * i;
        if (art_eq_ci(nm + k, ".jpeg")) return 2 * i + 1;
    }
    return -1;
}

/* Another image of the folder: 2 likely the front, 1 a small copy, 0 not a cover. Names
 * starting with '.' are left out: macOS writes "._name" companions on FAT drives. */
static int art_other(const char *nm)
{
    static const char *const skip[] = { "back", "rear", "cd", "disc", "disk", "inlay", "inside", "tray",
                                        "booklet", "label", "scan" };
    unsigned i;
    if (nm[0] == '.' || (!art_ends_ci(nm, ".jpg") && !art_ends_ci(nm, ".jpeg"))) return 0;
    for (i = 0; i < sizeof skip / sizeof skip[0]; i++)
        if (art_word_ci(nm, skip[i])) return 0;
    return art_has_ci(nm, "small") || art_has_ci(nm, "thumb") ? 1 : 2;
}

void art_album(void *ctx, const char *dir, const char *first, const struct ls_dirent *ents, int n)
{
    const char *cov = NULL, *oth = NULL, *fn, *p, *str[4];
    uint32_t cs = 0, cm = 0, os = 0, om = 0, fs = 0, fm = 0, len[4], total = 0;
    int cr = 1000, orank = 0, i, k;
    struct art_chunk *c;
    struct art_rec *rec;
    char *d;
    uint64_t sig = ART_FNV0;
    (void)ctx;
    if (art_col.bad || !dir || !first) return;
    for (fn = p = first; *p; p++) if (*p == '/') fn = p + 1;
    for (i = 0; i < n; i++) {
        const struct ls_dirent *e = &ents[i];
        if (e->is_dir) continue;
        if (art_streq(e->name, fn)) { fs = e->size; fm = e->mtime; continue; }
        if ((k = art_named(e->name)) >= 0) {
            if (k < cr) { cr = k; cov = e->name; cs = e->size; cm = e->mtime; }
            continue;
        }
        if ((k = art_other(e->name)) > orank) { orank = k; oth = e->name; os = e->size; om = e->mtime; }
    }
    if (cov) sig = art_sig(sig, 'c', cov, cs, cm);
    sig = art_sig(sig, 'f', fn, fs, fm);
    if (oth) sig = art_sig(sig, 'o', oth, os, om);
    str[0] = dir; str[1] = cov ? cov : ""; str[2] = fn; str[3] = oth ? oth : "";
    for (i = 0; i < 4; i++) {
        len[i] = (uint32_t)strlen(str[i]);
        if (len[i] > 0x3ff) { art_col.bad = 1; return; }
        total += len[i] + 1;
    }
    total = ((uint32_t)sizeof *rec + total + 7u) & ~7u;
    c = art_col.head;
    if (!c || ART_CHUNK - c->used < total) {
        if (!(c = art_malloc((uint32_t)sizeof *c))) { art_col.bad = 1; return; }
        c->next = art_col.head;
        c->used = 0;
        art_col.head = c;
    }
    rec = (struct art_rec *)(void *)(c->b + c->used);
    c->used += total;
    rec->key = art_key_utf8(dir, len[0]);
    rec->sig = sig;
    for (d = rec->s, i = 0; i < 4; i++) {
        rec->n[i] = (uint16_t)len[i];
        memcpy(d, str[i], len[i] + 1);
        d += len[i] + 1;
    }
    art_col.n++;
}

/* ---- scratch memory ---- */
static struct { uint8_t *base; size_t used, size, peak; } art_a;
static void *art_take(size_t n)
{
    void *p;
    n = (n + 7u) & ~(size_t)7u;
    if (n > art_a.size - art_a.used) return NULL;
    p = art_a.base + art_a.used;
    art_a.used += n;
    if (art_a.used > art_a.peak) art_a.peak = art_a.used;
    return p;
}

/* ---- reading through a window ---- */
struct art_rd { int fd; uint32_t size, pos, len; uint8_t *buf; };

static int art_rd_open(struct art_rd *r, const char *path)
{
    long n;
    r->pos = r->len = r->size = 0;
    r->buf = NULL;
    if ((r->fd = ls_open_r(path)) < 0) return -1;
    if ((n = ls_fsize(r->fd)) < 0 || !(r->buf = art_take(ART_RD))) {
        ls_close(r->fd);
        r->fd = -1;
        return -1;
    }
    r->size = (uint32_t)n;
    return 0;
}

static void art_rd_close(struct art_rd *r)
{
    if (r->fd >= 0) ls_close(r->fd);
    r->fd = -1;
}

/* Bytes [off, off + n) of the file, n <= ART_RD; NULL on a read error or past the end. */
static const uint8_t *art_at(struct art_rd *r, uint32_t off, uint32_t n)
{
    uint32_t want;
    long got;
    if (off >= r->pos && n <= r->len && off - r->pos <= r->len - n) return r->buf + (off - r->pos);
    if (n > ART_RD || off > r->size || n > r->size - off) return NULL;
    if (ls_seek(r->fd, (long)off) != (long)off) return NULL;
    want = r->size - off < ART_RD ? r->size - off : ART_RD;
    got = ls_read(r->fd, r->buf, (long)want);
    if (got < (long)n) { r->len = 0; return NULL; }
    r->pos = off;
    r->len = (uint32_t)got;
    return r->buf;
}

/* n bytes at off of a file opened with ls_open_r, into buf; the bytes read. */
static long art_pread(int fd, uint32_t off, void *buf, uint32_t n)
{
    if (ls_seek(fd, (long)off) != (long)off) return -1;
    return ls_read(fd, buf, (long)n);
}

/* ---- writing through a window ---- */
struct art_wr { int fd, err; uint32_t used, total; uint8_t *buf; };

static void art_put(struct art_wr *w, const void *p, uint32_t n)
{
    const uint8_t *s = p;
    while (n && !w->err) {
        uint32_t k = ART_RD - w->used < n ? ART_RD - w->used : n;
        memcpy(w->buf + w->used, s, k);
        w->used += k; w->total += k; s += k; n -= k;
        if (w->used == ART_RD) {
            if (ls_write(w->fd, w->buf, (long)ART_RD) != (long)ART_RD) w->err = 1;
            w->used = 0;
        }
    }
}

static int art_flush(struct art_wr *w)
{
    if (!w->err && w->used && ls_write(w->fd, w->buf, (long)w->used) != (long)w->used) w->err = 1;
    w->used = 0;
    return w->err ? -1 : 0;
}

static void art_copy(struct art_wr *w, struct art_rd *r, uint32_t off, uint32_t n)
{
    while (n && !w->err) {
        uint32_t k = n < ART_RD ? n : ART_RD;
        const uint8_t *p = art_at(r, off, k);
        if (!p) { w->err = 1; return; }
        art_put(w, p, k);
        off += k;
        n -= k;
    }
}

/* ---- the songs from Music in the iTunesDB: dbid and album ---- */
struct art_trk { uint64_t key; uint8_t dbid[8]; };

static int art_trk_cmp(const void *a, const void *b)
{
    uint64_t x = ((const struct art_trk *)a)->key, y = ((const struct art_trk *)b)->key;
    return (x > y) - (x < y);
}

/* 1 if the UTF-16 location starts ":Music:" */
static int art_music_loc(const uint8_t *s, uint32_t bytes)
{
    static const char m[] = ":music:";
    uint32_t i;
    if (bytes < 14) return 0;
    for (i = 0; i < 7; i++) {
        uint32_t c = art_g16(s + 2 * i);
        if (c > 0x7f || art_lc((int)c) != m[i]) return 0;
    }
    return 1;
}

static int art_tracks(const char *root, struct art_trk **out, uint32_t *nout)
{
    char path[512];
    struct art_rd r;
    const uint8_t *h;
    uint32_t off, hl, rc = 0;
    *out = NULL;
    *nout = 0;
    if (!art_cat(path, sizeof path, root, "/iPod_Control/iTunes/iTunesDB", NULL) || art_rd_open(&r, path) < 0) return -1;
    if (!(h = art_at(&r, 0, 12)) || !art_tag(h, "mhbd") || (hl = art_g32(h + 4)) < 12 || hl > r.size) { art_rd_close(&r); return -1; }
    for (off = hl; off + 16 <= r.size;) {
        uint32_t shl, stl, lhl, count, p, k;
        const uint8_t *s = art_at(&r, off, 16), *l;
        if (!s || !art_tag(s, "mhsd") || (shl = art_g32(s + 4)) < 16 || (stl = art_g32(s + 8)) < shl || stl > r.size - off) { rc = 1; break; }
        if (art_g32(s + 12) != 1) { off += stl; continue; }
        if (!(l = art_at(&r, off + shl, 12)) || !art_tag(l, "mhlt") || (lhl = art_g32(l + 4)) < 12) { rc = 1; break; }
        count = art_g32(l + 8);
        if (count > stl / 0x9cu || !(*out = art_take((size_t)count * sizeof **out + 8))) { rc = 1; break; }
        for (p = off + shl + lhl, k = 0; k < count; k++) {
            uint32_t thl, ttl, nm, q, j;
            const uint8_t *t = art_at(&r, p, 16), *e;
            if (!t || !art_tag(t, "mhit") || (thl = art_g32(t + 4)) < 0x78 || (ttl = art_g32(t + 8)) < thl ||
                ttl > off + stl - p) { rc = 1; break; }
            nm = art_g32(t + 12);
            if (ttl > ART_RD) { p += ttl; continue; }        /* not one of ours: they are about 1.5 KB */
            if (!(e = art_at(&r, p, ttl))) { rc = 1; break; }
            for (q = thl, j = 0; j < nm && q + 40 <= ttl; j++) {
                uint32_t mtl = art_g32(e + q + 8), sl;
                if (!art_tag(e + q, "mhod") || mtl < 24 || mtl > ttl - q) break;
                if (art_g32(e + q + 12) == 2 && (sl = art_g32(e + q + 28)) <= mtl - 40 && art_music_loc(e + q + 40, sl)) {
                    const uint8_t *str = e + q + 40;
                    uint32_t units = sl / 2, cut = 0, u;
                    for (u = 0; u < units; u++) if (art_g16(str + 2 * u) == ':') cut = u;
                    (*out)[*nout].key = art_key_utf16(str, cut);
                    memcpy((*out)[*nout].dbid, e + 0x70, 8);
                    (*nout)++;
                    break;
                }
                q += mtl;
            }
            p += ttl;
        }
        break;
    }
    art_rd_close(&r);
    return rc ? -1 : 0;
}

/* ---- the ArtworkDB in place ---- */
struct art_span { uint32_t off, len; };
struct art_item { uint64_t key, sig; uint8_t dbid[8]; uint32_t slot, pad; };

static int art_item_dbid_cmp(const void *a, const void *b)
{
    uint64_t x = art_g64(((const struct art_item *)a)->dbid), y = art_g64(((const struct art_item *)b)->dbid);
    return (x > y) - (x < y);
}
static int art_item_key_cmp(const void *a, const void *b)
{
    uint64_t x = ((const struct art_item *)a)->key, y = ((const struct art_item *)b)->key;
    return (x > y) - (x < y);
}

#define ART_MAX_HDR  0x200u
#define ART_MAX_SETS 16u
static struct {
    int present, ok;
    uint32_t size, hl, nsets, nmhif, max_id;
    uint8_t hdr[ART_MAX_HDR];
    struct art_span set2, sets[ART_MAX_SETS], mhif[ART_MAX_SETS];
    uint32_t mhif_fmt[ART_MAX_SETS];
    struct art_span *foreign;
    uint32_t nforeign, foreign_bytes, foreign_items;
    struct art_item *ours;
    uint32_t nours, dropped;
} art_old;

/* Is the UTF-16 name of an mhod 3 at m (within end) the given one? */
static int art_name_is(const uint8_t *m, const uint8_t *end, const char *name)
{
    uint32_t n = (uint32_t)strlen(name), i, tl;
    if (end - m < 0x24 || !art_tag(m, "mhod") || art_g16(m + 12) != 3 || (tl = art_g32(m + 8)) > (uint32_t)(end - m) ||
        art_g32(m + 0x18) != 2 * n || m[0x1c] != 2 || 0x24 + 2 * n > tl)
        return 0;
    for (i = 0; i < n; i++)
        if (art_g16(m + 0x24 + 2 * i) != (uint8_t)name[i]) return 0;
    return 1;
}

/* An image (whole, len bytes): 1 one of ours (*it filled), 0 another program's, -1 ours but not
 * usable (dropped). */
static int art_ours(const uint8_t *b, uint32_t len, struct art_item *it)
{
    uint32_t ihl = art_g32(b + 4), nch = art_g32(b + 12), q, c, slot[2] = { ART_NOSLOT, ART_NOSLOT };
    if (ihl < ART_II_HL || ihl > len || art_g32(b + 0x98) != ART_MAGIC) return 0;
    it->key = art_g64(b + 0x9c);
    it->sig = art_g64(b + 0xa4);
    memcpy(it->dbid, b + 0x14, 8);
    it->pad = 0;
    for (q = ihl, c = 0; c < nch; c++) {
        uint32_t mhl, mtl, nhl, ntl, fmt, off;
        const uint8_t *m = b + q, *n;
        if (len - q < 0x18 || !art_tag(m, "mhod") || (mhl = art_g32(m + 4)) < 0x18 || (mtl = art_g32(m + 8)) < mhl || mtl > len - q)
            return -1;
        if (art_g16(m + 12) == 2) {
            n = m + mhl;
            if (mtl - mhl < 0x4c || !art_tag(n, "mhni") || (nhl = art_g32(n + 4)) < 0x4c || (ntl = art_g32(n + 8)) < nhl ||
                ntl > mtl - mhl)
                return -1;
            fmt = art_g32(n + 0x10);
            off = art_g32(n + 0x14);
            if (fmt == ART_FMT_S && art_g32(n + 0x18) == ART_SZ_S && off % ART_SZ_S == 0 && art_name_is(n + nhl, n + ntl, art_name_s))
                slot[0] = off / ART_SZ_S;
            else if (fmt == ART_FMT_L && art_g32(n + 0x18) == ART_SZ_L && off % ART_SZ_L == 0 && art_name_is(n + nhl, n + ntl, art_name_l))
                slot[1] = off / ART_SZ_L;
            else
                return -1;
        }
        q += mtl;
    }
    if (slot[0] == ART_NOSLOT || slot[0] != slot[1]) return -1;
    it->slot = slot[0];
    return 1;
}

static int art_old_images(struct art_rd *r, uint32_t p, uint32_t end)
{
    const uint8_t *l = art_at(r, p, 12);
    uint32_t lhl, count, q, k;
    if (!l || !art_tag(l, "mhli") || (lhl = art_g32(l + 4)) < 12 || lhl > end - p) return -1;
    count = art_g32(l + 8);
    if (count > (end - p) / 0x98u + 1) return -1;
    if (!(art_old.foreign = art_take(sizeof *art_old.foreign * (count + 1))) || !(art_old.ours = art_take(sizeof *art_old.ours * (count + 1))))
        return -1;
    for (q = p + lhl, k = 0; k < count; k++) {
        const uint8_t *ii = art_at(r, q, 0x98), *b;
        uint32_t itl, id;
        int o = 0;
        if (!ii || !art_tag(ii, "mhii") || art_g32(ii + 4) < 0x98 || (itl = art_g32(ii + 8)) < art_g32(ii + 4) || itl > end - q)
            return -1;
        id = art_g32(ii + 0x10);
        if (itl <= ART_RD && (b = art_at(r, q, itl)) && (o = art_ours(b, itl, &art_old.ours[art_old.nours])) != 0) {
            if (o > 0) art_old.nours++;
            else art_old.dropped++;
        } else {
            struct art_span *last = art_old.nforeign ? &art_old.foreign[art_old.nforeign - 1] : NULL;
            if (last && last->off + last->len == q) last->len += itl;
            else { art_old.foreign[art_old.nforeign].off = q; art_old.foreign[art_old.nforeign].len = itl; art_old.nforeign++; }
            art_old.foreign_bytes += itl;
            art_old.foreign_items++;
            if (id > art_old.max_id) art_old.max_id = id;
        }
        q += itl;
    }
    return 0;
}

static int art_old_files(struct art_rd *r, uint32_t p, uint32_t end)
{
    const uint8_t *l = art_at(r, p, 12);
    uint32_t lhl, count, q, k;
    if (!l || !art_tag(l, "mhlf") || (lhl = art_g32(l + 4)) < 12 || lhl > end - p) return -1;
    count = art_g32(l + 8);
    for (q = p + lhl, k = 0; k < count; k++) {
        const uint8_t *f = art_at(r, q, 0x18);
        uint32_t ftl;
        if (!f || !art_tag(f, "mhif") || (ftl = art_g32(f + 8)) < 0x18 || ftl > end - q || art_old.nmhif == ART_MAX_SETS) return -1;
        art_old.mhif[art_old.nmhif].off = q;
        art_old.mhif[art_old.nmhif].len = ftl;
        art_old.mhif_fmt[art_old.nmhif++] = art_g32(f + 0x10);
        q += ftl;
    }
    return 0;
}

/* Reads the ArtworkDB in place, as Apple's parser does (0xafd5c): 0 read (art_old.ok), 1 none
 * there, -1 there but not readable (it is replaced as if there were none). */
static int art_old_read(const char *path)
{
    struct art_rd r;
    const uint8_t *h;
    uint32_t off, nch, i;
    size_t mark = art_a.used;
    int rc = -1;
    memset(&art_old, 0, sizeof art_old);
    if (art_rd_open(&r, path) < 0) return 1;
    art_old.present = 1;
    art_old.size = r.size;
    if (!(h = art_at(&r, 0, 0x84)) || !art_tag(h, "mhfd") || (art_old.hl = art_g32(h + 4)) < 0x84 || art_old.hl > ART_MAX_HDR ||
        art_old.hl > r.size || art_g32(h + 8) != r.size || art_g32(h + 12) != 0 || !(h = art_at(&r, 0, art_old.hl)))
        goto out;
    memcpy(art_old.hdr, h, art_old.hl);
    nch = art_g32(h + 0x14);
    for (off = art_old.hl, i = 0; i < nch; i++) {
        const uint8_t *s = art_at(&r, off, 16);
        uint32_t shl, stl, type;
        if (!s || !art_tag(s, "mhsd") || (shl = art_g32(s + 4)) < 16 || (stl = art_g32(s + 8)) < shl || stl > r.size - off) goto out;
        type = art_g16(s + 12);
        if (type == 1) { if (art_old_images(&r, off + shl, off + stl) < 0) goto out; }
        else if (type == 3) { if (art_old_files(&r, off + shl, off + stl) < 0) goto out; }
        else if (type == 2 && !art_old.set2.len) { art_old.set2.off = off; art_old.set2.len = stl; }
        else if (art_old.nsets < ART_MAX_SETS) { art_old.sets[art_old.nsets].off = off; art_old.sets[art_old.nsets++].len = stl; }
        else goto out;
        off += stl;
    }
    art_old.ok = 1;
    rc = 0;
out:
    art_rd_close(&r);
    if (rc) {
        int present = art_old.present;
        uint32_t size = art_old.size;
        art_a.used = mark;
        memset(&art_old, 0, sizeof art_old);
        art_old.present = present;
        art_old.size = size;
    }
    return rc;
}

/* ---- finding and decoding a cover ---- */
static uint32_t art_syncsafe(const uint8_t *p)
{
    return (uint32_t)(p[0] & 0x7fu) << 21 | (uint32_t)(p[1] & 0x7fu) << 14 | (uint32_t)(p[2] & 0x7fu) << 7 | (p[3] & 0x7fu);
}

/* The picture of an MP3's ID3v2 tag (APIC, PIC in v2.2): the front cover, else the first JPEG. */
static int art_mp3_pic(int fd, uint32_t size, uint32_t *off, uint32_t *len)
{
    uint8_t h[10], tmp[256];
    uint32_t pos = 10, end, ver, frames = 0;
    int ok = 0;
    if (art_pread(fd, 0, h, 10) != 10 || memcmp(h, "ID3", 3) || h[3] < 2 || h[3] > 4 || (h[5] & 0x80u)) return 0;
    ver = h[3];
    end = 10u + art_syncsafe(h + 6);
    if (end > size) end = size;
    if ((h[5] & 0x40u) && ver >= 3) {
        uint8_t eb[4];
        if (art_pread(fd, pos, eb, 4) != 4) return 0;
        pos += ver == 4 ? art_syncsafe(eb) : 4u + art_be32(eb);
    }
    while (pos + (ver == 2 ? 6u : 10u) <= end && frames++ < 512) {
        uint8_t fh[10];
        uint32_t hsz = ver == 2 ? 6u : 10u, fsz, fstart, rn, p, ptype;
        uint8_t enc;
        if (art_pread(fd, pos, fh, hsz) != (long)hsz || !fh[0]) break;
        if (ver == 2) fsz = (uint32_t)fh[3] << 16 | (uint32_t)fh[4] << 8 | fh[5];
        else if (ver == 4) { fsz = art_syncsafe(fh + 4); if (pos + 10u + fsz > end) fsz = art_be32(fh + 4); }
        else fsz = art_be32(fh + 4);
        fstart = pos + hsz;
        if (!fsz || fsz > end - fstart) break;
        pos = fstart + fsz;
        if (ver == 2 ? memcmp(fh, "PIC", 3) != 0 : memcmp(fh, "APIC", 4) != 0) continue;
        if (ver == 4 && (fh[9] & 0x02u)) continue;            /* unsynchronised frame */
        if (ver == 4 && (fh[9] & 0x01u)) { if (fsz <= 4) continue; fstart += 4; fsz -= 4; }
        rn = fsz < sizeof tmp ? fsz : (uint32_t)sizeof tmp;
        if (art_pread(fd, fstart, tmp, rn) != (long)rn) continue;
        p = 0;
        enc = tmp[p++];
        if (ver == 2) p += 3;
        else { while (p < rn && tmp[p]) p++; p++; }
        if (p >= rn) continue;
        ptype = tmp[p++];
        if (enc == 1 || enc == 2) { while (p + 1 < rn && (tmp[p] || tmp[p + 1])) p += 2; p += 2; }
        else { while (p < rn && tmp[p]) p++; p++; }
        if (p + 2 > rn || tmp[p] != 0xffu || tmp[p + 1] != 0xd8u) continue;
        if (!ok || ptype == 3) {
            *off = fstart + p;
            *len = fsz - p;
            ok = 1;
            if (ptype == 3) break;
        }
    }
    return ok;
}

/* The child atom `type` of [*from, *to) of an MP4 file: its body in *from, *to. */
static int art_atom(int fd, uint32_t *from, uint32_t *to, const char *type)
{
    uint32_t cur = *from, end = *to, n = 0;
    while (cur < end && end - cur >= 8 && n++ < 4096) {
        uint8_t h[16];
        uint32_t size, hl = 8;
        if (art_pread(fd, cur, h, 8) != 8) return 0;
        size = art_be32(h);
        if (size == 1) {
            if (end - cur < 16 || art_pread(fd, cur + 8, h + 8, 8) != 8 || art_be32(h + 8)) return 0;
            size = art_be32(h + 12);
            hl = 16;
        } else if (size == 0) {
            size = end - cur;
        }
        if (size < hl || size > end - cur) return 0;
        if (!memcmp(h + 4, type, 4)) {
            *from = cur + hl;
            *to = cur + size;
            return 1;
        }
        cur += size;
    }
    return 0;
}

/* The cover of an MP4 (moov/udta/meta/ilst/covr/data, a JPEG). */
static int art_mp4_pic(int fd, uint32_t size, uint32_t *off, uint32_t *len)
{
    uint32_t a = 0, b = size, ua, ub;
    uint8_t probe[16];
    if (!art_atom(fd, &a, &b, "moov")) return 0;
    ua = a; ub = b;
    if (!art_atom(fd, &ua, &ub, "udta")) { ua = a; ub = b; }   /* some writers keep meta in moov */
    if (!art_atom(fd, &ua, &ub, "meta")) return 0;
    /* meta is a full box in iTunes's files (4 bytes of version and flags) and a plain one in some */
    if (ub - ua >= 12 && art_pread(fd, ua, probe, 12) == 12 && memcmp(probe + 4, "hdlr", 4) && memcmp(probe + 4, "ilst", 4))
        ua += 4;
    if (!art_atom(fd, &ua, &ub, "ilst") || !art_atom(fd, &ua, &ub, "covr")) return 0;
    for (;;) {                                   /* covr may hold several pictures: the first JPEG */
        uint32_t s = ua, e = ub;
        if (!art_atom(fd, &s, &e, "data")) return 0;
        if (e - s > 10 && art_pread(fd, s, probe, 10) == 10 && (art_be32(probe) == 13 || art_be32(probe) == 0) &&
            probe[8] == 0xffu && probe[9] == 0xd8u) {
            *off = s + 8;
            *len = e - s - 8;
            return 1;
        }
        ua = e;
    }
}

/* Where an album's cover is: the whole file, or the picture inside a song. */
static int art_source(const char *path, int embedded, uint32_t *off, uint32_t *len)
{
    int fd = ls_open_r(path), ok = 0;
    long size;
    if (fd < 0) return 0;
    if ((size = ls_fsize(fd)) > 0) {
        if (!embedded) { *off = 0; *len = (uint32_t)size; ok = 1; }
        else if (art_ends_ci(path, ".mp3")) ok = art_mp3_pic(fd, (uint32_t)size, off, len);
        else if (art_ends_ci(path, ".m4a") || art_ends_ci(path, ".m4b") || art_ends_ci(path, ".mp4"))
            ok = art_mp4_pic(fd, (uint32_t)size, off, len);
    }
    ls_close(fd);
    return ok;
}

#define ART_WORK RBJPEG_WORK_SIZE_FOR(ART_SIDE_L, 8192)

/* A JPEG ([off, off + len) of path) as 200 x 200 RGB565. 0 decoded, < 0 not. */
static int art_decode(const char *path, uint32_t off, uint32_t len, uint8_t *px)
{
    size_t mark = art_a.used;
    uint8_t *jpg, *work;
    int fd, rc = -100;
    if (!len || len > ART_JPEG_MAX) return -101;
    if (!(jpg = art_take(len)) || !(work = art_take(ART_WORK))) { art_a.used = mark; return -102; }
    if ((fd = ls_open_r(path)) >= 0) {
        if (art_pread(fd, off, jpg, len) == (long)len) rc = 0;
        ls_close(fd);
    }
    if (!rc) rc = rbjpeg_decode(jpg, len, ART_SIDE_L, ART_SIDE_L, (int)ART_SIDE_L * 2, px, work, ART_WORK);
    art_a.used = mark;
    return rc;
}

/* 200 x 200 to 100 x 100: each pixel the mean of four. */
static void art_half(const uint8_t *src, uint8_t *dst)
{
    uint32_t x, y;
    for (y = 0; y < ART_SIDE_S; y++) {
        for (x = 0; x < ART_SIDE_S; x++) {
            const uint8_t *a = src + (2 * y * ART_SIDE_L + 2 * x) * 2;
            uint32_t p[4], r = 2, g = 2, b = 2, k;
            p[0] = art_g16(a); p[1] = art_g16(a + 2);
            p[2] = art_g16(a + ART_SIDE_L * 2); p[3] = art_g16(a + ART_SIDE_L * 2 + 2);
            for (k = 0; k < 4; k++) { r += p[k] >> 11; g += (p[k] >> 5) & 63u; b += p[k] & 31u; }
            art_p16(dst + (y * ART_SIDE_S + x) * 2, (r >> 2) << 11 | (g >> 2) << 5 | (b >> 2));
        }
    }
}

/* ---- the albums of this run ---- */
struct art_alb {
    uint64_t key, sig;
    const struct art_rec *rec;
    uint32_t ntrk, slot;
    uint8_t st, todo, pad[6];
};

static int art_alb_cmp(const void *a, const void *b)
{
    uint64_t x = ((const struct art_alb *)a)->key, y = ((const struct art_alb *)b)->key;
    return (x > y) - (x < y);
}

static struct art_alb *art_find_alb(struct art_alb *al, uint32_t n, uint64_t key)
{
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t m = lo + (hi - lo) / 2;
        if (al[m].key < key) lo = m + 1;
        else hi = m;
    }
    return lo < n && al[lo].key == key ? &al[lo] : NULL;
}

static const struct art_item *art_find_item(const struct art_item *it, uint32_t n, uint64_t key)
{
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t m = lo + (hi - lo) / 2;
        if (it[m].key < key) lo = m + 1;
        else hi = m;
    }
    return lo < n && it[lo].key == key ? &it[lo] : NULL;
}

/* ---- MusicFolderSync.art: what the last run left, for the next one and for every load ---- */
struct art_chdr {
    uint32_t magic, version, nalb, nflag;
    uint32_t db_size, db_mtime, it_size, it_mtime;
    uint32_t incomplete, sum_alb, sum_flag, sum;
    uint32_t foreign, pad[3];
};
struct art_calb { uint64_t key, sig; uint32_t st, slot; };

static uint32_t art_sum(const void *p, uint32_t n)
{
    return (uint32_t)art_fnv(ART_FNV0, p, n);
}

static int art_chdr_ok(const struct art_chdr *h)
{
    return h->magic == ART_CACHE_MAGIC && h->version == ART_CACHE_VER &&
           h->sum == art_sum(h, (uint32_t)offsetof(struct art_chdr, sum)) && h->nalb < (1u << 22) && h->nflag < (1u << 22);
}

/* The header and album table of the cache (scratch memory), or 0. */
static int art_cache_read(const char *root, struct art_chdr *h, struct art_calb **al)
{
    char path[512];
    int fd, ok = 0;
    long need;
    *al = NULL;
    if (!art_cat(path, sizeof path, root, ART_CACHE, NULL) || (fd = ls_open_r(path)) < 0) return 0;
    if (ls_read(fd, h, (long)sizeof *h) == (long)sizeof *h && art_chdr_ok(h)) {
        need = (long)(h->nalb * sizeof **al);
        if ((*al = art_take((size_t)need + 8)) && ls_read(fd, *al, need) == need && art_sum(*al, (uint32_t)need) == h->sum_alb)
            ok = 1;
    }
    ls_close(fd);
    return ok;
}

static int art_cache_write(const char *root, struct art_chdr *h, const struct art_calb *al, const uint8_t *flags)
{
    static char path[512], tmp[520];
    int fd, ok;
    long na = (long)(h->nalb * sizeof *al), nf = (long)h->nflag * 8;
    h->magic = ART_CACHE_MAGIC;
    h->version = ART_CACHE_VER;
    h->sum_alb = art_sum(al, (uint32_t)na);
    h->sum_flag = art_sum(flags, (uint32_t)nf);
    h->sum = art_sum(h, (uint32_t)offsetof(struct art_chdr, sum));
    if (!art_cat(path, sizeof path, root, ART_CACHE, NULL) || !art_cat(tmp, sizeof tmp, path, ".new", NULL)) return -1;
    if ((fd = ls_open_w(tmp)) < 0) return -1;
    ok = ls_write(fd, h, (long)sizeof *h) == (long)sizeof *h && (!na || ls_write(fd, al, na) == na) &&
         (!nf || ls_write(fd, flags, nf) == nf);
    if (ls_close(fd) < 0 || !ok) { ls_remove(tmp); return -1; }
    ls_remove(path);
    if (ls_rename(tmp, path) < 0) { ls_remove(tmp); return -1; }
    return 0;
}

/* ---- the songs with art, for Apple's parse (art_load, art_flagged) ---- */
static uint8_t *art_flags;
static uint32_t art_nflags;

void art_unload(void)
{
    if (art_flags) art_free(art_flags);
    art_flags = NULL;
    art_nflags = 0;
}

int art_flag_count(void) { return (int)art_nflags; }

int art_flagged(const uint8_t *dbid)
{
    uint32_t lo = 0, hi = art_nflags;
    uint64_t k;
    if (!art_flags || !dbid) return 0;
    k = art_g64(dbid);
    while (lo < hi) {
        uint32_t m = lo + (hi - lo) / 2;
        uint64_t v = art_g64(art_flags + 8 * m);
        if (v == k) return 1;
        if (v < k) lo = m + 1;
        else hi = m;
    }
    return 0;
}

static int art_ident(const char *root, const char *rel, uint32_t *size, uint32_t *mtime)
{
    char path[512];
    *size = *mtime = 0;
    if (!art_cat(path, sizeof path, root, rel, NULL) || art_stat(path, size, mtime) != 0) {
        *size = *mtime = 0;
        return 0;
    }
    return 1;
}

int art_load(const char *root)
{
    char path[512];
    struct art_chdr h;
    uint32_t ds, dm, is, im;
    int fd, current = 0;
    long nf;
    art_unload();
    if (!art_cat(path, sizeof path, root, ART_CACHE, NULL) || (fd = ls_open_r(path)) < 0) return 0;
    if (ls_read(fd, &h, (long)sizeof h) == (long)sizeof h && art_chdr_ok(&h)) {
        nf = (long)h.nflag * 8;
        if (!nf) {
            current = 1;
        } else if (ls_seek(fd, (long)(sizeof h + h.nalb * sizeof(struct art_calb))) >= 0 && (art_flags = art_malloc((uint32_t)nf))) {
            if (ls_read(fd, art_flags, nf) == nf && art_sum(art_flags, (uint32_t)nf) == h.sum_flag) {
                art_nflags = h.nflag;
                current = 1;
            } else {
                art_unload();
            }
        }
    }
    ls_close(fd);
    if (!current) return 0;
    art_ident(root, ART_DB, &ds, &dm);
    art_ident(root, "/iPod_Control/iTunes/iTunesDB", &is, &im);
    return ds == h.db_size && dm == h.db_mtime && is == h.it_size && im == h.it_mtime;
}

/* ---- the replace ---- */
int art_recover(const char *root)
{
    static char db[512], nw[520], old[520];
    uint32_t s, m;
    if (!art_cat(db, sizeof db, root, ART_DB, NULL) || !art_cat(nw, sizeof nw, db, ".new", NULL) ||
        !art_cat(old, sizeof old, db, ".old", NULL))
        return -1;
    if (art_stat(db, &s, &m) == 0) return 0;
    if (art_stat(nw, &s, &m) == 0) {
        if (ls_rename(nw, db) < 0) return -1;
        ls_remove(old);                             /* as the replace itself would have */
        return 2;
    }
    if (art_stat(old, &s, &m) == 0) return ls_rename(old, db) < 0 ? -1 : 3;
    return 0;
}

static void art_image(uint8_t *b, uint32_t id, const struct art_item *it)
{
    static const struct { uint32_t fmt, side, size; const char *name; } th[2] = {
        { ART_FMT_S, ART_SIDE_S, ART_SZ_S, art_name_s }, { ART_FMT_L, ART_SIDE_L, ART_SZ_L, art_name_l } };
    uint32_t k, i;
    memset(b, 0, ART_II);
    memcpy(b, "mhii", 4);
    art_p32(b + 4, ART_II_HL);
    art_p32(b + 8, ART_II);
    art_p32(b + 12, 2);
    art_p32(b + 0x10, id);
    memcpy(b + 0x14, it->dbid, 8);
    art_p32(b + 0x98, ART_MAGIC);
    art_p64(b + 0x9c, it->key);
    art_p64(b + 0xa4, it->sig);
    for (k = 0; k < 2; k++) {
        uint8_t *m = b + ART_II_HL + k * ART_THUMB, *n = m + 0x18, *s = n + 0x4c;
        memcpy(m, "mhod", 4);
        art_p32(m + 4, 0x18);
        art_p32(m + 8, ART_THUMB);
        art_p16(m + 12, 2);
        memcpy(n, "mhni", 4);
        art_p32(n + 4, 0x4c);
        art_p32(n + 8, ART_MHNI);
        art_p32(n + 12, 1);
        art_p32(n + 0x10, th[k].fmt);
        art_p32(n + 0x14, it->slot * th[k].size);
        art_p32(n + 0x18, th[k].size);
        art_p16(n + 0x20, th[k].side);
        art_p16(n + 0x22, th[k].side);
        art_p32(n + 0x28, th[k].size);
        memcpy(s, "mhod", 4);
        art_p32(s + 4, 0x18);
        art_p32(s + 8, ART_NAME_MHOD);
        art_p16(s + 12, 3);
        s[15] = 2;                                   /* padding after the name */
        art_p32(s + 0x18, 2 * (uint32_t)strlen(th[k].name));
        s[0x1c] = 2;                                 /* UTF-16 */
        for (i = 0; th[k].name[i]; i++) art_p16(s + 0x24 + 2 * i, (uint8_t)th[k].name[i]);
    }
}

static void art_list_hdr(uint8_t *b, const char *tag, uint32_t count)
{
    memset(b, 0, 0x5c);
    memcpy(b, tag, 4);
    art_p32(b + 4, 0x5c);
    art_p32(b + 8, count);
}

static void art_set_hdr(uint8_t *b, uint32_t total, uint32_t type)
{
    memset(b, 0, 0x60);
    memcpy(b, "mhsd", 4);
    art_p32(b + 4, 0x60);
    art_p32(b + 8, total);
    art_p16(b + 12, type);
}

/* Writes the new ArtworkDB to path: the old header and other sets, iTunes's images, then ours. */
static int art_write_db(const char *path, const char *oldpath, const struct art_item *it, uint32_t nit, uint32_t *total_out)
{
    struct art_wr w;
    struct art_rd r;
    uint8_t hdr[ART_MAX_HDR], b[0x80];
    uint32_t hl = art_old.ok ? art_old.hl : 0x84, set1, set2, set3, others = 0, total, i, nmhif, base, have_s = 0, have_l = 0;
    size_t mark = art_a.used;
    int ok;
    r.fd = -1;
    if (art_old.ok && (art_old.foreign_bytes || art_old.set2.len || art_old.nsets || art_old.nmhif) && art_rd_open(&r, oldpath) < 0)
        return -1;
    set1 = 0x60 + 0x5c + art_old.foreign_bytes + nit * ART_II;
    set2 = art_old.set2.len ? art_old.set2.len : 0x60 + 0x5c;
    set3 = 0x60 + 0x5c;
    for (i = 0; i < art_old.nmhif; i++) {
        set3 += art_old.mhif[i].len;
        if (art_old.mhif_fmt[i] == ART_FMT_S) have_s = 1;
        if (art_old.mhif_fmt[i] == ART_FMT_L) have_l = 1;
    }
    nmhif = art_old.nmhif + !have_s + !have_l;
    set3 += (!have_s + !have_l) * 0x7cu;
    for (i = 0; i < art_old.nsets; i++) others += art_old.sets[i].len;
    total = hl + set1 + set2 + set3 + others;
    base = art_old.max_id + 1 > 100 ? art_old.max_id + 1 : 100;

    memset(hdr, 0, sizeof hdr);
    if (art_old.ok) memcpy(hdr, art_old.hdr, hl);
    else { art_p32(hdr + 0x10, 2); hdr[0x30] = 2; }
    memcpy(hdr, "mhfd", 4);
    art_p32(hdr + 4, hl);
    art_p32(hdr + 8, total);
    art_p32(hdr + 12, 0);
    art_p32(hdr + 0x14, 3 + art_old.nsets);
    art_p32(hdr + 0x1c, base + nit);

    memset(&w, 0, sizeof w);
    if (!(w.buf = art_take(ART_RD))) { art_rd_close(&r); art_a.used = mark; return -1; }
    if ((w.fd = ls_open_w(path)) < 0) { art_rd_close(&r); art_a.used = mark; return -1; }
    art_put(&w, hdr, hl);
    art_set_hdr(b, set1, 1); art_put(&w, b, 0x60);
    art_list_hdr(b, "mhli", art_old.foreign_items + nit); art_put(&w, b, 0x5c);
    for (i = 0; i < art_old.nforeign; i++) art_copy(&w, &r, art_old.foreign[i].off, art_old.foreign[i].len);
    for (i = 0; i < nit && !w.err; i++) {
        uint8_t im[ART_II];
        art_image(im, base + i, &it[i]);
        art_put(&w, im, ART_II);
    }
    if (art_old.set2.len) art_copy(&w, &r, art_old.set2.off, art_old.set2.len);
    else { art_set_hdr(b, set2, 2); art_put(&w, b, 0x60); art_list_hdr(b, "mhla", 0); art_put(&w, b, 0x5c); }
    art_set_hdr(b, set3, 3); art_put(&w, b, 0x60);
    art_list_hdr(b, "mhlf", nmhif); art_put(&w, b, 0x5c);
    for (i = 0; i < art_old.nmhif; i++) art_copy(&w, &r, art_old.mhif[i].off, art_old.mhif[i].len);
    for (i = 0; i < 2; i++) {
        if (i ? have_l : have_s) continue;
        memset(b, 0, 0x7c);
        memcpy(b, "mhif", 4);
        art_p32(b + 4, 0x7c);
        art_p32(b + 8, 0x7c);
        art_p32(b + 0x10, i ? ART_FMT_L : ART_FMT_S);
        art_p32(b + 0x14, i ? ART_SZ_L : ART_SZ_S);
        art_put(&w, b, 0x7c);
    }
    for (i = 0; i < art_old.nsets; i++) art_copy(&w, &r, art_old.sets[i].off, art_old.sets[i].len);
    ok = art_flush(&w) == 0 && w.total == total;
    if (ls_close(w.fd) < 0) ok = 0;
    art_rd_close(&r);
    art_a.used = mark;
    *total_out = total;
    return ok ? 0 : -1;
}

/* Reads a written ArtworkDB back as Apple's parser will: the header and its lengths, every set,
 * image and thumbnail inside its parent, and the counts expected. */
static int art_check_db(const char *path, uint32_t total, uint32_t images, uint32_t ours)
{
    struct art_rd r;
    const uint8_t *h;
    uint32_t off, nch, i, seen = 0, mine = 0;
    size_t mark = art_a.used;
    int rc = -1;
    if (art_rd_open(&r, path) < 0) return -1;
    if (r.size != total || !(h = art_at(&r, 0, 0x84)) || !art_tag(h, "mhfd") || art_g32(h + 8) != r.size || art_g32(h + 12) ||
        (off = art_g32(h + 4)) < 0x84)
        goto out;
    nch = art_g32(h + 0x14);
    for (i = 0; i < nch; i++) {
        const uint8_t *s = art_at(&r, off, 0x60);
        uint32_t shl, stl;
        if (!s || !art_tag(s, "mhsd") || (shl = art_g32(s + 4)) < 0x60 || (stl = art_g32(s + 8)) < shl || stl > r.size - off) goto out;
        if (art_g16(s + 12) == 1) {
            const uint8_t *l = art_at(&r, off + shl, 0x5c);
            uint32_t q, k, n, end = off + stl;
            if (!l || !art_tag(l, "mhli") || art_g32(l + 4) < 0x5c) goto out;
            n = art_g32(l + 8);
            for (q = off + shl + art_g32(l + 4), k = 0; k < n; k++) {
                const uint8_t *ii = art_at(&r, q, 0x98), *b;
                uint32_t ihl, itl, c, p;
                if (!ii || !art_tag(ii, "mhii") || (ihl = art_g32(ii + 4)) < 0x98 || (itl = art_g32(ii + 8)) < ihl || itl > end - q)
                    goto out;
                if (itl <= ART_RD && (b = art_at(&r, q, itl))) {
                    for (p = ihl, c = 0; c < art_g32(b + 12); c++) {
                        uint32_t mtl;
                        if (itl - p < 0x18 || !art_tag(b + p, "mhod") || (mtl = art_g32(b + p + 8)) < art_g32(b + p + 4) || mtl > itl - p)
                            goto out;
                        if (art_g16(b + p + 12) == 2 && (mtl - 0x18 < 0x4c || !art_tag(b + p + art_g32(b + p + 4), "mhni") ||
                                                        art_g32(b + p + art_g32(b + p + 4) + 8) > mtl - art_g32(b + p + 4)))
                            goto out;
                        p += mtl;
                    }
                    if (ihl >= ART_II_HL && art_g32(b + 0x98) == ART_MAGIC) mine++;
                }
                seen++;
                q += itl;
            }
        }
        off += stl;
    }
    if (off == r.size && seen == images && mine == ours) rc = 0;
out:
    art_rd_close(&r);
    art_a.used = mark;
    return rc;
}

/* ---- the run ---- */
static int art_fail(struct art_result *r, const char *msg)
{
    size_t i;
    for (i = 0; msg[i] && i < sizeof r->msg - 1; i++) r->msg[i] = msg[i];
    r->msg[i] = 0;
    r->peak = (uint32_t)art_a.peak;
    return -1;
}

static int art_open_thumbs(const char *root, int fd[2])
{
    static const char *const rel[2] = { ART_ITHMB_S, ART_ITHMB_L };
    char path[512];
    int k;
    fd[0] = fd[1] = -1;
    for (k = 0; k < 2; k++) {
        if (!art_cat(path, sizeof path, root, rel[k], NULL)) return -1;
        if ((fd[k] = art_open_rw(path)) < 0 && (fd[k] = ls_open_w(path)) < 0) return -1;
    }
    return 0;
}

static int art_write_slot(int fd[2], uint32_t slot, const uint8_t *s, const uint8_t *l)
{
    return ls_seek(fd[0], (long)(slot * ART_SZ_S)) == (long)(slot * ART_SZ_S) &&
           ls_write(fd[0], s, (long)ART_SZ_S) == (long)ART_SZ_S &&
           ls_seek(fd[1], (long)(slot * ART_SZ_L)) == (long)(slot * ART_SZ_L) &&
           ls_write(fd[1], l, (long)ART_SZ_L) == (long)ART_SZ_L ? 0 : -1;
}

/* Decodes an album's cover into px (200 x 200): 0 done, ART_ST_NONE or ART_ST_FAILED. */
static int art_cover(const char *root, const struct art_rec *rec, uint8_t *px)
{
    static char path[1400];
    const char *dir = art_rec_str(rec, 0);
    int k, tried = 0;
    for (k = 1; k <= 3; k++) {
        const char *name = art_rec_str(rec, k);
        uint32_t off = 0, len = 0;
        if (!*name || !art_cat(path, sizeof path, root, dir, "/") || !art_cat(path + strlen(path), sizeof path - strlen(path), name, NULL, NULL))
            continue;
        if (!art_source(path, k == 2, &off, &len)) continue;
        tried = 1;
        if (art_decode(path, off, len, px) == 0) return 0;
    }
    return tried ? ART_ST_FAILED : ART_ST_NONE;
}

/* After a run that failed before changing anything: the cache describes what is in place (the
 * songs the ArtworkDB on the drive gives art), marked incomplete, so loads keep flagging them,
 * starts do not list Music for it, and the next listing tries again. Left alone when the art in
 * place could not be read (the old cache is stale then: the next start lists Music). */
static void art_keep(const char *root, const char *db, int read_old, uint32_t is, uint32_t im)
{
    struct art_chdr h;
    char dir[512];
    uint8_t *flags;
    uint32_t i, n = 0;
    if (!read_old && art_old_read(db) < 0) return;
    if (art_old.present && !art_old.ok) return;
    if (!(flags = art_take((size_t)art_old.nours * 8 + 8))) return;
    ls_qsort(art_old.ours, art_old.nours, sizeof *art_old.ours, art_item_dbid_cmp);
    for (i = 0; i < art_old.nours; i++)
        if (!n || memcmp(flags + 8 * (n - 1), art_old.ours[i].dbid, 8)) memcpy(flags + 8 * n++, art_old.ours[i].dbid, 8);
    memset(&h, 0, sizeof h);
    h.incomplete = 1;
    h.nflag = n;
    art_ident(root, ART_DB, &h.db_size, &h.db_mtime);
    h.it_size = is;
    h.it_mtime = im;
    h.foreign = art_old.foreign_items;
    if (art_cat(dir, sizeof dir, root, ART_ART_DIR, NULL)) art_mkdir(dir);
    art_cache_write(root, &h, NULL, flags);
}

int art_sync(const char *root, int db_changed, void *mem, size_t memsz, struct art_result *r)
{
    static char db[512], dbnew[520], dbold[520], tpath[512];   /* not on the loader's stack */
    struct art_chdr ch, nh;
    struct art_calb *ca = NULL, *nca;
    struct art_alb *al;
    struct art_trk *tr = NULL;
    struct art_item *it, *byk = NULL;
    uint8_t *used, *px, *ps, *flags;
    const struct art_chunk *c;
    const char *msg = "out of memory";
    uint32_t nal = 0, ntr = 0, nit = 0, i, j, ds, dm, is, im, nslots, ss, sm, ls, lm, ntodo = 0, done = 0, total = 0;
    int have_cache, read_old = 0, keep = 1, thumbs[2] = { -1, -1 }, same, k;

    memset(r, 0, sizeof *r);
    art_a.base = mem;
    art_a.size = memsz & ~(size_t)7u;
    art_a.used = art_a.peak = 0;
    memset(&art_old, 0, sizeof art_old);
    if (art_col.bad) return art_fail(r, "no memory for the album list");
    if (!art_cat(db, sizeof db, root, ART_DB, NULL) || !art_cat(dbnew, sizeof dbnew, db, ".new", NULL) ||
        !art_cat(dbold, sizeof dbold, db, ".old", NULL))
        return art_fail(r, "path too long");
    if ((k = art_recover(root)) < 0) return art_fail(r, "can't finish an ArtworkDB replace");
    r->recovered = k;
    art_ident(root, "/iPod_Control/iTunes/iTunesDB", &is, &im);

    /* the albums, by key */
    if (!(al = art_take(sizeof *al * (art_col.n + 1)))) goto fail;
    for (c = art_col.head; c; c = c->next) {
        uint32_t p = 0;
        while (p < c->used) {
            const struct art_rec *rec = (const struct art_rec *)(const void *)(c->b + p);
            memset(&al[nal], 0, sizeof al[nal]);
            al[nal].key = rec->key;
            al[nal].sig = rec->sig;
            al[nal].rec = rec;
            al[nal].slot = ART_NOSLOT;
            nal++;
            p += art_rec_size(rec);
        }
    }
    ls_qsort(al, nal, sizeof *al, art_alb_cmp);
    for (i = j = 0; i < nal; i++)                    /* one key per folder (an FNV-64 collision drops one) */
        if (!j || al[j - 1].key != al[i].key) al[j++] = al[i];
    nal = j;
    r->albums = (int)nal;

    /* nothing to do when the listing, the iTunesDB and the ArtworkDB are those of the last run */
    art_ident(root, ART_DB, &ds, &dm);
    have_cache = art_cache_read(root, &ch, &ca);
    if (have_cache && !db_changed && !r->recovered && !ch.incomplete && ch.db_size == ds && ch.db_mtime == dm &&
        ch.it_size == is && ch.it_mtime == im && ch.nalb == nal) {
        for (i = 0; i < nal && ca[i].key == al[i].key && ca[i].sig == al[i].sig; i++) {}
        if (i == nal) {
            for (i = 0; i < nal; i++) {
                if (ca[i].st == ART_ST_OK) r->art++;
                else if (ca[i].st == ART_ST_FAILED) r->failed++;
                else if (ca[i].st == ART_ST_NONE) r->none++;
            }
            r->tracks = (int)ch.nflag;
            r->foreign = (int)ch.foreign;
            r->peak = (uint32_t)art_a.peak;
            return 0;
        }
    }

    /* the songs, and how many each album has */
    if (art_tracks(root, &tr, &ntr) < 0) { msg = "can't read iTunesDB"; goto fail; }
    ls_qsort(tr, ntr, sizeof *tr, art_trk_cmp);
    for (i = j = 0; i < ntr; i++) {
        while (j < nal && al[j].key < tr[i].key) j++;
        if (j < nal && al[j].key == tr[i].key) al[j].ntrk++;
    }

    /* the ArtworkDB and the thumbnails in place (a damaged ArtworkDB is replaced as if there were
       none: Apple cannot read it either) */
    art_old_read(db);
    read_old = 1;
    r->foreign = (int)art_old.foreign_items;
    art_ident(root, ART_ITHMB_S, &ss, &sm);
    art_ident(root, ART_ITHMB_L, &ls, &lm);
    nslots = ss / ART_SZ_S < ls / ART_SZ_L ? ss / ART_SZ_S : ls / ART_SZ_L;
    if (!(used = art_take(nslots / 8 + 8))) goto fail;
    memset(used, 0, nslots / 8 + 8);
    for (i = j = 0; i < art_old.nours; i++)
        if (art_old.ours[i].slot < nslots) {
            used[art_old.ours[i].slot / 8] |= (uint8_t)(1u << (art_old.ours[i].slot % 8));
            art_old.ours[j++] = art_old.ours[i];
        } else {
            art_old.dropped++;                        /* its thumbnails are not all there */
        }
    art_old.nours = j;
    if (art_old.nours) {
        if (!(byk = art_take(sizeof *byk * art_old.nours))) goto fail;
        memcpy(byk, art_old.ours, sizeof *byk * art_old.nours);
        ls_qsort(byk, art_old.nours, sizeof *byk, art_item_key_cmp);
    }

    /* what each album needs: its thumbnails are there, it has no cover we can read, or a decode */
    for (i = 0; i < nal; i++) {
        const struct art_item *o;
        const struct art_calb *cc = NULL;
        if (!al[i].ntrk) continue;
        if ((o = art_find_item(byk, art_old.nours, al[i].key)) && o->sig == al[i].sig) {
            al[i].st = ART_ST_OK;
            al[i].slot = o->slot;
            continue;
        }
        if (have_cache) {
            uint32_t lo = 0, hi = ch.nalb;
            while (lo < hi) {
                uint32_t m = lo + (hi - lo) / 2;
                if (ca[m].key < al[i].key) lo = m + 1;
                else hi = m;
            }
            if (lo < ch.nalb && ca[lo].key == al[i].key) cc = &ca[lo];
        }
        if (cc && cc->sig == al[i].sig && (cc->st == ART_ST_NONE || cc->st == ART_ST_FAILED)) {
            al[i].st = (uint8_t)cc->st;
            continue;
        }
        al[i].todo = 1;
        ntodo++;
    }

    /* the covers to read, each into a slot the ArtworkDB in place does not use */
    if (ntodo) {
        uint32_t next = 0;
        int err = 0;
        if (!(px = art_take(ART_SZ_L)) || !(ps = art_take(ART_SZ_S))) goto fail;
        if (!art_cat(tpath, sizeof tpath, root, ART_ART_DIR, NULL)) { msg = "path too long"; goto fail; }
        art_mkdir(tpath);
        if (art_open_thumbs(root, thumbs) < 0) {
            for (k = 0; k < 2; k++) if (thumbs[k] >= 0) ls_close(thumbs[k]);
            msg = "can't open the thumbnail files";
            goto fail;
        }
        for (i = 0; i < nal && !err; i++) {
            uint32_t slot;
            int st;
            if (!al[i].todo) continue;
            art_progress(done++, ntodo);
            if ((st = art_cover(root, al[i].rec, px)) != 0) { al[i].st = (uint8_t)st; continue; }
            while (next < nslots && (used[next / 8] & (1u << (next % 8)))) next++;
            slot = next < nslots ? next++ : nslots;
            if (slot >= ART_MAX_SLOTS) { al[i].st = ART_ST_FAILED; continue; }
            art_half(px, ps);
            if (art_write_slot(thumbs, slot, ps, px) < 0) { err = 1; break; }
            if (slot == nslots) next = ++nslots;
            al[i].st = ART_ST_OK;
            al[i].slot = slot;
            r->made++;
        }
        art_progress(done, ntodo);
        for (k = 0; k < 2; k++) if (thumbs[k] >= 0 && ls_close(thumbs[k]) < 0) err = 1;
        if (err) { msg = "can't write the thumbnails"; goto fail; }
    }
    r->slots = nslots;

    /* one image per song with a cover */
    if (!(it = art_take(sizeof *it * (ntr + 1)))) goto fail;
    for (i = 0; i < ntr; i++) {
        const struct art_alb *a = art_find_alb(al, nal, tr[i].key);
        if (!a || a->st != ART_ST_OK) continue;
        it[nit].key = a->key;
        it[nit].sig = a->sig;
        memcpy(it[nit].dbid, tr[i].dbid, 8);
        it[nit].slot = a->slot;
        it[nit].pad = 0;
        nit++;
    }
    ls_qsort(it, nit, sizeof *it, art_item_dbid_cmp);
    for (i = j = 0; i < nit; i++)                   /* a dbid twice: the first */
        if (!j || memcmp(it[j - 1].dbid, it[i].dbid, 8)) it[j++] = it[i];
    nit = j;
    r->tracks = (int)nit;
    for (i = 0; i < nal; i++) {
        if (al[i].st == ART_ST_OK) r->art++;
        else if (al[i].st == ART_ST_FAILED) r->failed++;
        else if (al[i].st == ART_ST_NONE) r->none++;
    }

    /* the ArtworkDB, when what it should say has changed */
    ls_qsort(art_old.ours, art_old.nours, sizeof *art_old.ours, art_item_dbid_cmp);
    same = art_old.ok && !art_old.dropped && art_old.nours == nit;
    for (i = 0; same && i < nit; i++)
        if (memcmp(art_old.ours[i].dbid, it[i].dbid, 8) || art_old.ours[i].slot != it[i].slot ||
            art_old.ours[i].key != it[i].key || art_old.ours[i].sig != it[i].sig)
            same = 0;
    if (!art_old.present && !nit) same = 1;          /* nothing to show and nothing there */
    if (!same) {
        if (!art_cat(tpath, sizeof tpath, root, ART_ART_DIR, NULL)) { msg = "path too long"; goto fail; }
        art_mkdir(tpath);
        if (art_write_db(dbnew, db, it, nit, &total) < 0) { ls_remove(dbnew); msg = "can't write ArtworkDB.new"; goto fail; }
        if (art_check_db(dbnew, total, art_old.foreign_items + nit, nit) < 0) {
            ls_remove(dbnew);
            msg = "ArtworkDB.new did not check out";
            goto fail;
        }
        /* from here on the files change: a failure leaves the cache stale, and the next start
           lists Music and tries again (art_recover() first finishes a replace cut short) */
        keep = 0;
        ls_remove(dbold);
        if (art_old.present && ls_rename(db, dbold) < 0) { ls_remove(dbnew); msg = "can't move the old ArtworkDB"; goto fail; }
        if (ls_rename(dbnew, db) < 0) {
            if (art_old.present) ls_rename(dbold, db);
            msg = "can't put the new ArtworkDB in place";
            goto fail;
        }
        ls_remove(dbold);
        r->wrote = 1;
        r->db_bytes = total;
        art_ident(root, ART_DB, &ds, &dm);
    }

    /* what this run leaves for the next one, and the songs to flag at every load */
    memset(&nh, 0, sizeof nh);
    nh.nalb = nal;
    nh.nflag = nit;
    nh.db_size = ds; nh.db_mtime = dm;
    nh.it_size = is; nh.it_mtime = im;
    nh.foreign = art_old.foreign_items;
    if (!(nca = art_take(sizeof *nca * (nal + 1))) || !(flags = art_take((size_t)nit * 8 + 8))) { keep = 0; goto fail; }
    for (i = 0; i < nal; i++) {
        nca[i].key = al[i].key;
        nca[i].sig = al[i].sig;
        nca[i].st = al[i].st;
        nca[i].slot = al[i].slot;
    }
    for (i = 0; i < nit; i++) memcpy(flags + 8 * i, it[i].dbid, 8);
    if (!art_cat(tpath, sizeof tpath, root, ART_ART_DIR, NULL)) { msg = "path too long"; keep = 0; goto fail; }
    art_mkdir(tpath);                               /* a library without covers has no Artwork folder yet */
    if (art_cache_write(root, &nh, nca, flags) < 0) { msg = "can't write MusicFolderSync.art"; keep = 0; goto fail; }
    r->peak = (uint32_t)art_a.peak;
    return 0;

fail:
    if (keep) art_keep(root, db, read_old, is, im);
    return art_fail(r, msg);
}