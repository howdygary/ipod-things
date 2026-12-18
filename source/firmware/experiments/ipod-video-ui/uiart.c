/* SPDX-License-Identifier: GPL-3.0-only */
/* uiart (uiart.h): the albums of the library in RAM and their covers.
 *
 * Adapted from iPod5.5Firm patches/cover-flow/cover_flow.c 0.6.8 (TheFauxDreamer, GPL-2.0-or-later), as
 * GPL-3.0-only: the ArtworkDB walk with its read window, the .ithmb reads and the cover scaling. The table,
 * its order and its lookups are new. Firmware facts: iPod5.5Firm re/cover-flow.md (the library, the string
 * pools, the album list) and this experiment's disassembly of the pool's lock (0xa71d8), unlock (0xb9ef4) and
 * string view (0x9efe0, which wants the pool locked). */
#include <stddef.h>
#include "fw13.h"
#include "fw13ui.h"
#include "uiart.h"

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

#define COLD        __attribute__((minsize))
#define ART_DB      "iPod_Control\\Artwork\\ArtworkDB"
#define ART_SMALL   "iPod_Control\\Artwork\\F1028_"     /* + N + ".ithmb" */
#define ART_BIG     "iPod_Control\\Artwork\\F1029_"
#define FMT_SMALL   1028u
#define FMT_BIG     1029u
#define WINDOW      32768u
#define MAX_ALBUMS  65535u
#define TAG(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)

typedef struct { uint32_t hash, index; } name_key;         /* a track's album name, its place in the database */
typedef struct { uint32_t lo, hi, album; } dbid_key;
typedef struct { const uint16_t *album, *artist; uint16_t album_units, artist_units; } names;

static struct {
    uiart_album *albums;
    void **tracks;
    uint16_t *by_hash;           /* album indexes in the order of their hashes */
    unsigned count;
    uint32_t generation;
    int built;                   /* a table (perhaps of no album) is of the library below */
    char *db;                    /* the library it is of */
    uint32_t db_tracks;
    void *db_first;
    const void *key;
    uint32_t fh[0x30 / 4];       /* the open .ithmb */
    int file;                    /* its art_file; -1: none */
} ua = { .file = -1 };

/* ---------- names ---------- */

/* Latin-1 letters 0xc0-0xff without accents ('*': not a letter, kept) */
static const char latin1[65] = "aaaaaaaceeeeiiiidnooooo*ouuuuyts" "aaaaaaaceeeeiiiidnooooo*ouuuuyty";

static uint32_t fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    if (c >= 0xc0 && c <= 0xff && latin1[c - 0xc0] != '*')
        return (uint8_t)latin1[c - 0xc0];
    return c;
}

/* punctuation and spaces, then digits, then letters, then other scripts */
static uint32_t rank(uint32_t c)
{
    c = fold(c);
    if (c >= 'a' && c <= 'z')
        return 2u << 16 | c;
    if (c >= '0' && c <= '9')
        return 1u << 16 | c;
    return (c < 0x80 ? 0u : 3u) << 16 | c;
}

uint32_t uiart_hash(const uint16_t *text, int units)
{
    uint32_t h = 2166136261u;
    int i = 0;
    if (!text)
        return 0;
    while (i < units && text[i] <= 0x20)
        i++;
    if (i >= units)
        return 0;
    for (; i < units; i++) {
        uint32_t c = fold(text[i]);
        h = (h ^ (c & 0xff)) * 16777619u;
        h = (h ^ (c >> 8)) * 16777619u;
    }
    return h ? h : 1;
}

int uiart_compare(const uint16_t *a, int na, const uint16_t *b, int nb)
{
    int i = 0, j = 0;
    while (i < na && a[i] <= 0x20)
        i++;
    while (j < nb && b[j] <= 0x20)
        j++;
    if (i >= na || j >= nb)
        return (i >= na) - (j >= nb);      /* empty names last */
    for (; i < na && j < nb; i++, j++) {
        uint32_t x = rank(a[i]), y = rank(b[j]);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return (na - i) - (nb - j) < 0 ? -1 : (na - i) - (nb - j) > 0;
}

/* A pool's string (the pool locked); its UTF-16 units, 0 for none. */
static int text_of(char *pool, int index, const uint16_t **t)
{
    int bytes = 0;
    *t = 0;
    if (index <= 0 || fw_pool_text(pool, index, t, &bytes) != 0 || !*t || bytes <= 0)
        return 0;
    return bytes / 2;
}

static int utf8(const uint16_t *in, int units, char *out, int max)
{
    int i, o = 0;
    for (i = 0; i < units; i++) {
        uint32_t c = in[i];
        if (c < 0x80 && o + 1 < max)
            out[o++] = (char)c;
        else if (c >= 0x80 && c < 0x800 && o + 2 < max) {
            out[o++] = (char)(0xc0 | c >> 6);
            out[o++] = (char)(0x80 | (c & 0x3f));
        } else if (c >= 0x800 && o + 3 < max) {
            out[o++] = (char)(0xe0 | c >> 12);
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3f));
            out[o++] = (char)(0x80 | (c & 0x3f));
        } else
            break;
    }
    if (max > 0)
        out[o] = 0;
    return o;
}

/* ---------- files ---------- */

COLD static int open_file(uint32_t *fh, const char *path, int number)
{
    uint32_t rec[0x108 / 4];
    char *p = (char *)rec + 4;
    memset(rec, 0, sizeof rec);
    memset(fh, 0, 0x30);
    while (*path)
        *p++ = *path++;
    if (number) {                          /* N and ".ithmb" */
        const char *ext = ".ithmb";
        if (number >= 100)
            *p++ = (char)('0' + number / 100);
        if (number >= 10)
            *p++ = (char)('0' + (number / 10) % 10);
        *p++ = (char)('0' + number % 10);
        while (*ext)
            *p++ = *ext++;
    }
    return fw_file_open(rec, fh, 0, FW_TYPE_DATA);
}

static int read_at(uint32_t *fh, uint32_t offset, void *buf, uint32_t len)
{
    uint32_t got = len;
    if (fw_file_seek(fh, 0, offset) != 0 || fw_file_read(fh, &got, buf) != 0)
        return -1;
    return got == len ? 0 : -1;
}

void uiart_close_file(void)
{
    if (ua.file >= 0)
        fw_file_close(ua.fh);
    ua.file = -1;
}

/* ---------- sorting (no recursion, no division) ---------- */

COLD static void sort_names(name_key *k, uint32_t n)      /* heapsort by (hash, index) */
{
    uint32_t start = n / 2, end = n;
    while (end > 1) {
        uint32_t root, child;
        name_key v;
        if (start > 0)
            v = k[--start];
        else {
            v = k[--end];
            k[end] = k[0];
        }
        for (root = start; (child = 2 * root + 1) < end; root = child) {
            if (child + 1 < end && (k[child + 1].hash > k[child].hash ||
                                    (k[child + 1].hash == k[child].hash && k[child + 1].index > k[child].index)))
                child++;
            if (k[child].hash < v.hash || (k[child].hash == v.hash && k[child].index < v.index))
                break;
            k[root] = k[child];
        }
        k[root] = v;
    }
}

COLD static void sort_dbids(dbid_key *k, uint32_t n)      /* heapsort by (hi, lo) */
{
    uint32_t start = n / 2, end = n;
    while (end > 1) {
        uint32_t root, child;
        dbid_key v;
        if (start > 0)
            v = k[--start];
        else {
            v = k[--end];
            k[end] = k[0];
        }
        for (root = start; (child = 2 * root + 1) < end; root = child) {
            if (child + 1 < end && (k[child + 1].hi > k[child].hi ||
                                    (k[child + 1].hi == k[child].hi && k[child + 1].lo > k[child].lo)))
                child++;
            if (k[child].hi < v.hi || (k[child].hi == v.hi && k[child].lo < v.lo))
                break;
            k[root] = k[child];
        }
        k[root] = v;
    }
}

/* Cover Flow's order: artist, album, then the hash (a stable, total order) */
static int album_order(const names *t, const uiart_album *al, uint16_t a, uint16_t b)
{
    int c = uiart_compare(t[a].artist, t[a].artist_units, t[b].artist, t[b].artist_units);
    if (!c)
        c = uiart_compare(t[a].album, t[a].album_units, t[b].album, t[b].album_units);
    if (!c)
        c = al[a].hash < al[b].hash ? -1 : al[a].hash > al[b].hash;
    return c;
}

COLD static void sort_albums(uint16_t *p, uint16_t *tmp, uint32_t n, const names *t, const uiart_album *al)
{
    uint32_t width, i;
    for (width = 1; width < n; width *= 2) {                 /* bottom-up merge sort */
        for (i = 0; i < n; i += 2 * width) {
            uint32_t a = i, mid = i + width < n ? i + width : n, end = i + 2 * width < n ? i + 2 * width : n;
            uint32_t b = mid, o = i;
            while (a < mid && b < end)
                tmp[o++] = album_order(t, al, p[a], p[b]) <= 0 ? p[a++] : p[b++];
            while (a < mid)
                tmp[o++] = p[a++];
            while (b < end)
                tmp[o++] = p[b++];
        }
        for (i = 0; i < n; i++)
            p[i] = tmp[i];
    }
}

/* ---------- ArtworkDB ---------- */

/* A read window over ArtworkDB: the walk makes many small reads, the window a few large ones. */
static uint8_t *window;
static uint32_t window_pos, window_len;

COLD static int db_read(uint32_t *fh, uint32_t pos, void *dst, uint32_t len)
{
    uint32_t k;
    if (pos < window_pos || pos + len > window_pos + window_len) {
        uint32_t got = WINDOW;
        int rc;
        window_pos = pos;
        window_len = 0;
        if (fw_file_seek(fh, 0, pos) != 0)
            return -1;
        rc = fw_file_read(fh, &got, window);
        if ((rc != 0 && !got) || got > WINDOW)
            return -1;                     /* a short read at the end gives an error and what there is (vsync.c) */
        window_len = got;
        if (len > window_len)
            return -1;
    }
    for (k = 0; k < len; k++)
        ((uint8_t *)dst)[k] = window[pos - window_pos + k];
    return 0;
}

static uint32_t get32(const uint8_t *b)
{
    return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
}

static int album_of_dbid(const dbid_key *k, uint32_t n, uint32_t lo, uint32_t hi)
{
    uint32_t a = 0, b = n;
    while (a < b) {
        uint32_t m = (a + b) >> 1;
        if (k[m].hi < hi || (k[m].hi == hi && k[m].lo < lo))
            a = m + 1;
        else
            b = m;
    }
    return (a < n && k[a].lo == lo && k[a].hi == hi) ? (int)k[a].album : -1;
}

/* The file of an mhni: the digits after '_' in its name (an mhod of type 3: ":F1029_50.ithmb", UTF-16). */
COLD static int file_number(uint32_t *fh, uint32_t name)
{
    uint8_t h[0x24 + 2 * 12];
    int x, d = 0, seen = 0;
    if (db_read(fh, name, h, sizeof h) != 0 || get32(h) != TAG('m', 'h', 'o', 'd'))
        return 1;
    for (x = 0x24; x < (int)sizeof h; x += 2) {
        if (h[x] == '_')
            seen = 1;
        else if (seen && h[x] >= '0' && h[x] <= '9')
            d = d * 10 + h[x] - '0';
        else if (seen)
            break;
    }
    return d > 0 && d < 128 ? d : 1;
}

/* mhfd { mhsd (type 1) { mhli { mhii { mhod (type 2) { mhni { mhod (type 3: the file) } } } } } }: each album
 * gets a 200 x 200 image of one of its tracks, else a 100 x 100 one. */
COLD static void find_artwork(const dbid_key *dk, uint32_t nk)
{
    uint32_t fh[0x30 / 4], pos, end;
    uint8_t h[0x40];
    if (!nk || !(window = ui_alloc(WINDOW)))
        return;
    window_len = 0;
    window_pos = 0;
    if (open_file(fh, ART_DB, 0) != 0) {
        ui_free(window);
        window = 0;
        return;
    }
    if (db_read(fh, 0, h, 12) != 0 || get32(h) != TAG('m', 'h', 'f', 'd'))
        goto done;
    pos = get32(h + 4);
    end = get32(h + 8);
    while (pos + 16 <= end) {                                   /* the mhsd sections */
        uint32_t slen, p, items, k;
        if (db_read(fh, pos, h, 16) != 0 || get32(h) != TAG('m', 'h', 's', 'd'))
            break;
        slen = get32(h + 8);
        if (slen == 0)
            break;
        if ((get32(h + 12) & 0xffff) == 1) {                    /* the image list */
            p = pos + get32(h + 4);
            if (db_read(fh, p, h, 12) != 0 || get32(h) != TAG('m', 'h', 'l', 'i'))
                break;
            items = get32(h + 8);
            p += get32(h + 4);
            for (k = 0; k < items; k++) {
                uint32_t ilen, children, q, c;
                int album;
                if (db_read(fh, p, h, 0x1c) != 0 || get32(h) != TAG('m', 'h', 'i', 'i'))
                    break;
                ilen = get32(h + 8);
                children = get32(h + 12);
                album = album_of_dbid(dk, nk, get32(h + 0x14), get32(h + 0x18));
                if (album >= 0 && (ua.albums[album].art_file & UIART_LARGE))
                    album = -1;                                 /* it has a 200 x 200 cover already */
                q = p + get32(h + 4);
                for (c = 0; album >= 0 && c < children; c++) {
                    uint32_t mlen, ni, fmt, size;
                    if (db_read(fh, q, h, 0x18) != 0 || get32(h) != TAG('m', 'h', 'o', 'd'))
                        break;
                    mlen = get32(h + 8);
                    ni = q + get32(h + 4);
                    if ((get32(h + 12) & 0xffff) == 2 && db_read(fh, ni, h, 0x24) == 0 &&
                        get32(h) == TAG('m', 'h', 'n', 'i')) {
                        fmt = get32(h + 0x10);
                        size = get32(h + 0x18);
                        if ((fmt == FMT_BIG && size == UIART_SIDE_LARGE * UIART_SIDE_LARGE * 2) ||
                            (fmt == FMT_SMALL && size == UIART_SIDE_SMALL * UIART_SIDE_SMALL * 2 &&
                             ua.albums[album].art_offset == UIART_NONE)) {
                            uint32_t offset = get32(h + 0x14);
                            int number = file_number(fh, ni + get32(h + 4));
                            ua.albums[album].art_offset = offset;
                            ua.albums[album].art_file = (uint8_t)(number | (fmt == FMT_BIG ? UIART_LARGE : 0));
                            if (fmt == FMT_BIG)
                                break;                          /* the best there is */
                        }
                    }
                    if (mlen == 0)
                        break;
                    q += mlen;
                }
                if (ilen == 0)
                    break;
                p += ilen;
            }
        }
        pos += slen;
    }
done:
    fw_file_close(fh);
    ui_free(window);
    window = 0;
}

/* ---------- the table ---------- */

static void release(void *p)
{
    if (p)
        ui_free(p);
}

static void free_table(void)
{
    release(ua.albums);
    release(ua.tracks);
    release(ua.by_hash);
    ua.albums = 0;
    ua.tracks = 0;
    ua.by_hash = 0;
    ua.count = 0;
    ua.built = 0;
}

void uiart_free(void)
{
    uiart_close_file();
    free_table();
}

COLD int uiart_build(void *database, const void *key)
{
    char *db = database, *track, *album_pool = db + FW_DB_ALBUM_POOL, *artist_pool = db + FW_DB_ARTIST_POOL;
    uint32_t n = *(uint32_t *)(db + FW_DB_TRACK_COUNT), m = 0, i, a, count = 0;
    name_key *keys = 0;
    void **in_order = 0;
    uiart_album *by_name = 0;
    names *text = 0;
    uint16_t *perm = 0, *tmp = 0;
    dbid_key *dk = 0;

    uiart_free();
    ua.generation++;
    ua.db = db;
    ua.db_tracks = n;
    ua.db_first = *(void **)(db + FW_DB_TRACKS);
    ua.key = key;
    ua.built = 1;                          /* this library (also with no album): not again until it changes */
    if (!n)
        goto out;
    if (!(keys = ui_alloc(n * sizeof *keys)) || !(in_order = ui_alloc(n * sizeof *in_order))) {
        ua.built = 0;                      /* no memory now: again at the next refresh */
        goto out;
    }
    fw_pool_lock(album_pool);
    fw_pool_lock(artist_pool);
    track = ua.db_first;
    for (i = 0; i < n && track; i++, track = *(char **)(track + FW_TRACK_NEXT)) {
        const uint16_t *t;
        int units = text_of(album_pool, *(int *)(track + FW_TRACK_ALBUM), &t);
        uint32_t h = uiart_hash(t, units);
        in_order[i] = track;
        if (h) {
            keys[m].hash = h;
            keys[m].index = i;
            m++;
        }
    }
    if (!m)
        goto unlock;
    sort_names(keys, m);
    for (i = 0; i < m; i++)
        count += !i || keys[i].hash != keys[i - 1].hash;
    if (count > MAX_ALBUMS || !(by_name = ui_alloc(count * sizeof *by_name)) ||
        !(ua.albums = ui_alloc(count * sizeof *ua.albums)) || !(ua.tracks = ui_alloc(m * sizeof *ua.tracks)) ||
        !(ua.by_hash = ui_alloc(count * sizeof *ua.by_hash)) || !(text = ui_alloc(count * sizeof *text)) ||
        !(perm = ui_alloc(count * sizeof *perm)) || !(tmp = ui_alloc(count * sizeof *tmp))) {
        free_table();                      /* no memory now: again at the next refresh */
        count = 0;
        goto unlock;
    }
    for (i = 0, a = 0; i < m; i++) {      /* the albums in the order of their hashes, then by artist */
        ua.tracks[i] = in_order[keys[i].index];
        if (!i || keys[i].hash != keys[i - 1].hash) {
            char *first = ua.tracks[i];
            int units;
            by_name[a].track = first;
            by_name[a].hash = keys[i].hash;
            by_name[a].art_offset = UIART_NONE;
            by_name[a].art_file = 0;
            by_name[a].spare = 0;
            by_name[a].tracks = 0;
            by_name[a].first = i;
            units = text_of(album_pool, *(int *)(first + FW_TRACK_ALBUM), &text[a].album);
            text[a].album_units = (uint16_t)units;
            units = text_of(artist_pool, *(int *)(first + FW_TRACK_ARTIST), &text[a].artist);
            text[a].artist_units = (uint16_t)units;
            perm[a] = (uint16_t)a;
            a++;
        }
        if (by_name[a - 1].tracks < 0xffff)
            by_name[a - 1].tracks++;
    }
    sort_albums(perm, tmp, count, text, by_name);
    for (a = 0; a < count; a++) {
        ua.albums[a] = by_name[perm[a]];
        ua.by_hash[perm[a]] = (uint16_t)a;
    }
    ua.count = count;
unlock:
    fw_pool_unlock(artist_pool);
    fw_pool_unlock(album_pool);
    if (ua.count && (dk = ui_alloc(m * sizeof *dk))) {
        uint32_t k = 0;
        for (a = 0; a < ua.count; a++)
            for (i = 0; i < ua.albums[a].tracks; i++) {
                char *t = ua.tracks[ua.albums[a].first + i];
                dk[k].lo = *(uint32_t *)(t + FW_TRACK_DBID_UI);
                dk[k].hi = *(uint32_t *)(t + FW_TRACK_DBID_UI + 4);
                dk[k].album = a;
                k++;
            }
        release(keys);
        release(in_order);
        keys = 0;
        in_order = 0;
        sort_dbids(dk, k);
        find_artwork(dk, k);
    }
out:
    release(dk);
    release(keys);
    release(in_order);
    release(by_name);
    release(text);
    release(perm);
    release(tmp);
    return (int)ua.count;
}

int uiart_refresh(void)
{
    char *provider = FW_PROVIDER, *library, *db;
    const void *key;
    if (!provider)
        return 0;
    library = fw_lib_resolve(*(void **)(provider + FW_PROVIDER_LIBRARY));
    if (!library || !(db = *(char **)(library + FW_LIBRARY_DB)))
        return 0;
    key = *(void **)(library + FW_LIB_ART);
    if (ua.built && ua.db == db && ua.key == key && ua.db_tracks == *(uint32_t *)(db + FW_DB_TRACK_COUNT) &&
        ua.db_first == *(void **)(db + FW_DB_TRACKS))
        return (int)ua.count;
    return uiart_build(db, key);
}

unsigned uiart_count(void)
{
    return ua.count;
}

uint32_t uiart_generation(void)
{
    return ua.generation;
}

const uiart_album *uiart_album_at(unsigned i)
{
    return i < ua.count ? &ua.albums[i] : 0;
}

void *const *uiart_tracks(void)
{
    return ua.tracks;
}

int uiart_find_hash(uint32_t hash)
{
    uint32_t a = 0, b = ua.count;
    while (a < b) {
        uint32_t m = (a + b) >> 1;
        if (ua.albums[ua.by_hash[m]].hash < hash)
            a = m + 1;
        else
            b = m;
    }
    return (hash && a < ua.count && ua.albums[ua.by_hash[a]].hash == hash) ? ua.by_hash[a] : -1;
}

uint32_t uiart_pool_hash(void *pool, int index)
{
    const uint16_t *t;
    uint32_t h;
    int units;
    fw_pool_lock(pool);
    units = text_of(pool, index, &t);
    h = uiart_hash(t, units);
    fw_pool_unlock(pool);
    return h;
}

int uiart_find_track(const void *track)
{
    const uint16_t *t;
    int units, found;
    char *pool;
    if (!ua.count || !track)
        return -1;
    pool = ua.db + FW_DB_ALBUM_POOL;
    fw_pool_lock(pool);
    units = text_of(pool, *(const int *)((const char *)track + FW_TRACK_ALBUM), &t);
    found = uiart_find_hash(uiart_hash(t, units));
    fw_pool_unlock(pool);
    return found;
}

int uiart_find_dbid(uint32_t lo, uint32_t hi)
{
    char *track;
    uint32_t i;
    if (!ua.count)
        return -1;
    track = ua.db_first;
    for (i = 0; i < ua.db_tracks && track; i++, track = *(char **)(track + FW_TRACK_NEXT))
        if (*(uint32_t *)(track + FW_TRACK_DBID_UI) == lo && *(uint32_t *)(track + FW_TRACK_DBID_UI + 4) == hi)
            return uiart_find_track(track);
    return -1;
}

int uiart_text(unsigned i, int artist, char *out, int max)
{
    const uiart_album *al = uiart_album_at(i);
    const uint16_t *t;
    char *pool;
    int units, n;
    if (max > 0)
        out[0] = 0;
    if (!al)
        return 0;
    pool = ua.db + (artist ? FW_DB_ARTIST_POOL : FW_DB_ALBUM_POOL);
    fw_pool_lock(pool);
    units = text_of(pool, *(int *)((char *)al->track + (artist ? FW_TRACK_ARTIST : FW_TRACK_ALBUM)), &t);
    n = utf8(t, units, out, max);
    fw_pool_unlock(pool);
    return n;
}

int uiart_random(uint32_t *seed, const int *avoid, int n)
{
    uint32_t s = *seed ? *seed : 0x9e3779b9u, tries, i;
    int k;
    if (!ua.count)
        return -1;
    s ^= s << 13;                          /* xorshift32 */
    s ^= s >> 17;
    s ^= s << 5;
    *seed = s;
    i = (uint32_t)(((uint64_t)s * ua.count) >> 32);
    for (tries = 0; tries < ua.count; tries++, i = i + 1 < ua.count ? i + 1 : 0) {
        if (ua.albums[i].art_offset == UIART_NONE)
            continue;
        for (k = 0; k < n && avoid[k] != (int)i; k++)
            ;
        if (k == n)
            return (int)i;
    }
    return -1;
}

/* ---------- covers ---------- */

int uiart_load(unsigned i, uint16_t *src)
{
    const uiart_album *al = uiart_album_at(i);
    int file, side;
    if (!al || al->art_offset == UIART_NONE)
        return 0;
    file = al->art_file;
    side = (file & UIART_LARGE) ? UIART_SIDE_LARGE : UIART_SIDE_SMALL;
    if (ua.file != file) {
        uiart_close_file();
        if (open_file(ua.fh, (file & UIART_LARGE) ? ART_BIG : ART_SMALL, file & ~UIART_LARGE) != 0)
            return -1;
        ua.file = file;
    }
    if (read_at(ua.fh, al->art_offset, src, (uint32_t)(side * side * 2)) != 0) {
        uiart_close_file();                /* the next load opens it again */
        return -1;
    }
    return side;
}

/* From cover_flow.c's scale_cover: 2 x 2 averages in packed RGB565 from 200 (no multiplication), bilinear
 * in each channel from 100. The step is side / 128, Q16. */
__attribute__((noinline)) void uiart_texture(const uint16_t *src, int side, uint16_t *tex, int column)
{
    int16_t x0[UIART_TEX], fx[UIART_TEX];
    int step = side << 9, x, y, last = side - 1;
    for (x = 0; x < UIART_TEX; x++) {
        int sx = x * step + (step >> 1) - 0x8000;
        if (sx < 0)
            sx = 0;
        x0[x] = (int16_t)(sx >> 16);
        fx[x] = (int16_t)((sx >> 8) & 255);
    }
    if (side > UIART_TEX) {
        for (y = 0; y < UIART_TEX; y++) {
            int sy = (y * step) >> 16;
            const uint16_t *r0 = src + sy * side, *r1 = sy < last ? r0 + side : r0;
            for (x = 0; x < UIART_TEX; x++) {
                int a = (x * step) >> 16, b = a < last ? a + 1 : a;
                uint32_t top = (((r0[a] ^ r0[b]) & 0xf7deu) >> 1) + (r0[a] & r0[b]);
                uint32_t bottom = (((r1[a] ^ r1[b]) & 0xf7deu) >> 1) + (r1[a] & r1[b]);
                tex[x * column + y] = (uint16_t)((((top ^ bottom) & 0xf7deu) >> 1) + (top & bottom));
            }
        }
        return;
    }
    for (y = 0; y < UIART_TEX; y++) {
        int sy = y * step + (step >> 1) - 0x8000, fy, y0;
        const uint16_t *r0, *r1;
        if (sy < 0)
            sy = 0;
        y0 = sy >> 16;
        fy = (sy >> 8) & 255;
        r0 = src + y0 * side;
        r1 = y0 < last ? r0 + side : r0;
        for (x = 0; x < UIART_TEX; x++) {
            int a = x0[x], b = a < last ? a + 1 : a, wx = fx[x];
            uint32_t p = r0[a], q = r0[b], u = r1[a], v = r1[b];
            uint32_t w00 = (256 - wx) * (256 - fy), w01 = wx * (256 - fy), w10 = (256 - wx) * fy, w11 = wx * fy;
            uint32_t rr = ((p >> 11) * w00 + (q >> 11) * w01 + (u >> 11) * w10 + (v >> 11) * w11) >> 16;
            uint32_t gg = (((p >> 5) & 63) * w00 + ((q >> 5) & 63) * w01 + ((u >> 5) & 63) * w10 + ((v >> 5) & 63) * w11) >> 16;
            uint32_t bb = ((p & 31) * w00 + (q & 31) * w01 + (u & 31) * w10 + (v & 31) * w11) >> 16;
            tex[x * column + y] = (uint16_t)(rr << 11 | gg << 5 | bb);
        }
    }
}

void uiart_scale(const uint16_t *src, int side, uint16_t *dst, int w, int h, int stride,
                 int32_t x0, int32_t y0, int32_t step)
{
    int x, y, last = side - 1;
    for (y = 0; y < h; y++) {
        int32_t sy = y0 + y * step + (step >> 1) - 0x8000;
        int r, fy;
        const uint16_t *r0, *r1;
        uint16_t *out = dst + y * stride;
        if (sy < 0)
            sy = 0;
        r = sy >> 16;
        if (r > last)
            r = last;
        fy = (sy >> 8) & 255;
        r0 = src + r * side;
        r1 = r < last ? r0 + side : r0;
        for (x = 0; x < w; x++) {
            int32_t sx = x0 + x * step + (step >> 1) - 0x8000;
            int c, d, fx;
            if (sx < 0)
                sx = 0;
            c = sx >> 16;
            if (c > last)
                c = last;
            d = c < last ? c + 1 : c;
            fx = (sx >> 8) & 255;
            out[x] = uiart_blend(uiart_blend(r0[c], r0[d], (uint32_t)fx), uiart_blend(r1[c], r1[d], (uint32_t)fx),
                                 (uint32_t)fy);
        }
    }
}

void uiart_blend_row(uint16_t *dst, const uint16_t *a, const uint16_t *b, int n, uint32_t alpha)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] = uiart_blend(a[i], b[i], alpha);
}
