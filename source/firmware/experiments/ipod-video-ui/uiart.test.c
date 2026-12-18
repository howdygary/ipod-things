/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of uiart.c (the albums and their covers) against stand-ins for Apple's calls: a database of
 * tracks with string pools (whose views, as Apple's, want the pool locked), files in memory (a read past the
 * end gives what there is and -39, as Apple's does), and ArtworkDBs as GaryOS's sync writes them (one slot
 * per album in F1029_50.ithmb / F1028_50.ithmb) and as iTunes does (one image per track, F1029_1.ithmb), the
 * image list behind other sets and more than one read window of other images. Generic names only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fw13.h"
#include "fw13ui.h"
#include "uiart.h"

/* ---------- memory ---------- */
static int live;
void *ui_alloc(uint32_t n) { live++; return malloc(n ? n : 1); }
void ui_free(void *p) { if (p) { live--; free(p); } }
void *fw_lib_resolve(void *ref) { (void)ref; return NULL; }

/* ---------- files ---------- */
#define FILES 8
static struct { char name[64]; uint8_t *data; uint32_t size; } files[FILES];
static int opens, open_now, max_open;

static void put_file(const char *name, uint8_t *data, uint32_t size)
{
    for (int i = 0; i < FILES; i++)
        if (!files[i].data || !strcmp(files[i].name, name)) {
            free(files[i].data);
            snprintf(files[i].name, sizeof files[i].name, "%s", name);
            files[i].data = data;
            files[i].size = size;
            return;
        }
    assert(0);
}

static void drop_files(void)
{
    for (int i = 0; i < FILES; i++) {
        free(files[i].data);
        files[i].data = NULL;
        files[i].name[0] = 0;
    }
}

int fw_file_open(void *rec, void *fh, uint32_t block, uint32_t type)
{
    const char *path = (const char *)rec + 4;
    uint32_t *h = fh;
    assert(type == FW_TYPE_DATA && block == 0 && !((uint32_t *)rec)[0]);
    for (int i = 0; i < FILES; i++)
        if (files[i].data && !strcmp(files[i].name, path)) {
            h[0] = (uint32_t)i + 1;
            h[1] = 0;
            opens++;
            if (++open_now > max_open)
                max_open = open_now;
            return 0;
        }
    return -43;
}

int fw_file_read(void *fh, uint32_t *len, void *buf)
{
    uint32_t *h = fh, i = h[0] - 1, want = *len, have;
    assert(h[0] >= 1 && h[0] <= FILES);
    have = h[1] < files[i].size ? files[i].size - h[1] : 0;
    *len = want < have ? want : have;
    memcpy(buf, files[i].data + h[1], *len);
    h[1] += *len;
    return *len < want ? -39 : 0;
}

int fw_file_seek(void *fh, int unused, uint64_t pos)
{
    uint32_t *h = fh;
    (void)unused;
    if (pos > files[h[0] - 1].size)
        return -40;
    h[1] = (uint32_t)pos;
    return 0;
}

int fw_file_close(void *fh)
{
    uint32_t *h = fh;
    assert(h[0] >= 1 && open_now > 0);
    open_now--;
    h[0] = 0;
    return 0;
}

/* ---------- the database: tracks and two string pools ---------- */
#define TRACKS 16
/* tracks 4 bytes into 8-aligned cells, so that the host's 8-byte pointers at Apple's +4 are aligned */
static uint8_t db[0x200] __attribute__((aligned(8)));
static uint8_t cells[TRACKS][0x118] __attribute__((aligned(8)));
static uint8_t *track[TRACKS];
static const char *album_name[TRACKS], *artist_name[TRACKS];
static uint16_t text16[2][TRACKS + 1][64];
static int locks[2];

static int pool_of(void *pool)
{
    if (pool == db + FW_DB_ALBUM_POOL)
        return 0;
    assert(pool == db + FW_DB_ARTIST_POOL);
    return 1;
}
int fw_pool_lock(void *pool) { locks[pool_of(pool)]++; return 0; }
int fw_pool_unlock(void *pool) { assert(locks[pool_of(pool)] > 0); locks[pool_of(pool)]--; return 0; }

/* UTF-8 of one or two bytes a character to UTF-16 (enough for the tests) */
static int utf16(const char *s, uint16_t *out)
{
    int n = 0;
    for (const uint8_t *p = (const uint8_t *)s; *p; p++) {
        if (*p < 0x80)
            out[n++] = *p;
        else {
            out[n++] = (uint16_t)(((p[0] & 0x1f) << 6) | (p[1] & 0x3f));
            p++;
        }
    }
    return n;
}

int fw_pool_text(void *pool, int index, const uint16_t **text, int *bytes)
{
    int p = pool_of(pool);
    const char *s;
    if (!locks[p] || index < 1 || index > TRACKS)
        return -50;                        /* Apple's view of an unlocked pool fails */
    s = p ? artist_name[index - 1] : album_name[index - 1];
    *bytes = 2 * utf16(s ? s : "", text16[p][index]);
    *text = text16[p][index];
    return 0;
}

static void make_db(int n, const char *const albums[], const char *const artists[])
{
    memset(db, 0, sizeof db);
    memset(cells, 0, sizeof cells);
    for (int i = 0; i < TRACKS; i++)
        track[i] = cells[i] + 4;
    *(uint32_t *)(db + FW_DB_TRACK_COUNT) = (uint32_t)n;
    *(void **)(db + FW_DB_TRACKS) = track[0];
    for (int i = 0; i < n; i++) {
        album_name[i] = albums[i];
        artist_name[i] = artists[i];
        *(void **)(track[i] + FW_TRACK_NEXT) = i + 1 < n ? track[i + 1] : NULL;
        *(int *)(track[i] + FW_TRACK_ALBUM) = i + 1;      /* one string per track, as Apple's pools */
        *(int *)(track[i] + FW_TRACK_ARTIST) = i + 1;
        *(uint32_t *)(track[i] + FW_TRACK_DBID_UI) = 0x1000u + (uint32_t)i * 7u;
        *(uint32_t *)(track[i] + FW_TRACK_DBID_UI + 4) = 0xabcd0000u + (uint32_t)(i % 3);
    }
}

static uint32_t dbid_lo(int i) { return 0x1000u + (uint32_t)i * 7u; }
static uint32_t dbid_hi(int i) { return 0xabcd0000u + (uint32_t)(i % 3); }

/* ---------- ArtworkDB writer ---------- */
static uint8_t *art;
static uint32_t art_len, art_cap;

static uint32_t put(const void *p, uint32_t n)
{
    uint32_t at = art_len;
    if (art_len + n > art_cap) {
        art_cap = (art_len + n) * 2 + 4096;
        art = realloc(art, art_cap);
    }
    if (p)
        memcpy(art + art_len, p, n);
    else
        memset(art + art_len, 0, n);
    art_len += n;
    return at;
}
static void p32(uint32_t at, uint32_t v) { memcpy(art + at, &v, 4); }
static void p16(uint32_t at, uint16_t v) { memcpy(art + at, &v, 2); }

/* an image of a track (dbid), with thumbnails {format, offset, file} (fmt 0 ends the list) */
static void image(uint32_t lo, uint32_t hi, uint32_t header, const uint32_t thumbs[][3])
{
    uint32_t ii = put(NULL, header), k;
    memcpy(art + ii, "mhii", 4);
    p32(ii + 4, header);
    p32(ii + 0x14, lo);
    p32(ii + 0x18, hi);
    for (k = 0; thumbs[k][0]; k++) {
        char name[32];
        uint32_t m = put(NULL, 0x18), n = put(NULL, 0x4c), s = put(NULL, 0x24), side = thumbs[k][0] == 1029 ? 200 : 100;
        int len = snprintf(name, sizeof name, ":F%u_%u.ithmb", thumbs[k][0], thumbs[k][2]);
        for (int c = 0; c < len; c++) {
            put(NULL, 2);
            p16(art_len - 2, (uint16_t)name[c]);
        }
        memcpy(art + m, "mhod", 4);
        p32(m + 4, 0x18);
        p32(m + 8, art_len - m);
        p16(m + 12, 2);
        memcpy(art + n, "mhni", 4);
        p32(n + 4, 0x4c);
        p32(n + 8, art_len - n);
        p32(n + 0x10, thumbs[k][0]);
        p32(n + 0x14, thumbs[k][1]);
        p32(n + 0x18, side * side * 2);
        memcpy(art + s, "mhod", 4);
        p32(s + 4, 0x18);
        p32(s + 8, art_len - s);
        p16(s + 12, 3);
        p32(s + 0x18, (uint32_t)(2 * len));
        p32(ii + 12, k + 1);
    }
    p32(ii + 8, art_len - ii);
}

static uint32_t begin_db(void)
{
    uint32_t fd;
    art_len = 0;
    fd = put(NULL, 0x84);
    memcpy(art + fd, "mhfd", 4);
    p32(fd + 4, 0x84);
    return fd;
}

static uint32_t begin_set(int type)
{
    uint32_t sd = put(NULL, 0x60);
    memcpy(art + sd, "mhsd", 4);
    p32(sd + 4, 0x60);
    p16(sd + 12, (uint16_t)type);
    return sd;
}

static void end_set(uint32_t sd) { p32(sd + 8, art_len - sd); }

/* a cover file: slot s of `side` filled with 0x1000 * file + s + the pixel's row */
static uint8_t *ithmb(int slots, int side, int file, uint32_t *size)
{
    uint16_t *px = malloc((size_t)slots * side * side * 2);
    for (int s = 0; s < slots; s++)
        for (int i = 0; i < side * side; i++)
            px[s * side * side + i] = (uint16_t)(0x1000 * file + s * 0x40 + (i / side) % 0x40);
    *size = (uint32_t)(slots * side * side * 2);
    return (uint8_t *)px;
}

static const char *const albums[] = { "Second Canvas", "First Canvas", "Tiles", "tiles", "Blank Wall", "Spectrum",
    "\303\211chos", "", "  Outline", "Zebra", "First Canvas" };
static const char *const artists[] = { "Sample Painter", "Sample Painter", "Example Mosaic", "Example Mosaic",
    "Mock Gallery", "Demo Prism", "\303\211cho Band", "Nobody", "Test Sketch", "", "Sample Painter" };
#define N_TRACKS 11

/* the albums in Cover Flow's order, and the tracks of each */
static const char *const order[] = { "Spectrum", "\303\211chos", "Tiles", "Blank Wall", "First Canvas",
    "Second Canvas", "  Outline", "Zebra" };

static int album_named(const char *name)
{
    char text[64];
    for (unsigned a = 0; a < uiart_count(); a++) {
        uiart_text(a, 0, text, sizeof text);
        if (!strcmp(text, name))
            return (int)a;
    }
    return -1;
}

static void test_table(void)
{
    char text[64];
    uint16_t a16[32], b16[32];
    make_db(N_TRACKS, albums, artists);
    drop_files();                          /* no ArtworkDB: albums without covers */
    assert(uiart_build(db, (void *)1) == 8);
    assert(locks[0] == 0 && locks[1] == 0);
    for (unsigned a = 0; a < uiart_count(); a++) {
        uiart_text(a, 0, text, sizeof text);
        assert(!strcmp(text, order[a]));
        assert(uiart_album_at(a)->art_offset == UIART_NONE);
    }
    assert(!uiart_album_at(8));
    uiart_text(1, 1, text, sizeof text);
    assert(!strcmp(text, "\303\211cho Band"));
    uiart_text(7, 1, text, sizeof text);
    assert(!strcmp(text, ""));
    /* "Tiles" and "tiles" are one album (as the Albums list shows them), its first track in the database's
     * order; "First Canvas" has its two tracks, the second at the end of the database */
    {
        const uiart_album *t = uiart_album_at(2), *f = uiart_album_at(4);
        void *const *tracks = uiart_tracks();
        assert(t->tracks == 2 && t->track == track[2] && tracks[t->first] == track[2] && tracks[t->first + 1] == track[3]);
        assert(f->tracks == 2 && f->track == track[1] && tracks[f->first + 1] == track[10]);
    }
    /* lookups: a track, its dbid, a name's hash */
    assert(uiart_find_track(track[3]) == 2 && uiart_find_track(track[10]) == 4 && uiart_find_track(track[7]) == -1);
    assert(uiart_find_dbid(dbid_lo(8), dbid_hi(8)) == 6 && uiart_find_dbid(1, 2) == -1);
    assert(uiart_find_hash(uiart_hash(a16, utf16("BLANK WALL", a16))) == 3);
    assert(uiart_hash(a16, utf16("  Outline", a16)) == uiart_hash(b16, utf16("outline", b16)));
    assert(uiart_hash(a16, utf16("\303\211chos", a16)) == uiart_hash(b16, utf16("echos", b16)));
    assert(uiart_hash(a16, utf16("   ", a16)) == 0 && uiart_hash(a16, 0) == 0);
    /* the order: punctuation, digits, letters; case and accents ignored; empty last */
    {
        static const char *const sorted[] = { "(III)", "<I>", "1:15", "10,000", "2019", "a Brief", "After", "Zed", "" };
        for (int i = 0; i + 1 < 9; i++) {
            int na = utf16(sorted[i], a16), nb = utf16(sorted[i + 1], b16);
            assert(uiart_compare(a16, na, b16, nb) < 0 && uiart_compare(b16, nb, a16, na) > 0);
        }
        assert(uiart_compare(a16, utf16("Abc", a16), b16, utf16("abc", b16)) == 0);
    }
    uiart_free();
    assert(live == 0 && uiart_count() == 0);
}

/* GaryOS: one slot per album in F1029_50 and F1028_50, every song's image pointing at it; the image list
 * behind an album list set (type 2), more than 32 KB of other images before ours */
static void test_garyos_art(void)
{
    static const int slot_of[N_TRACKS] = { 0, 1, 2, 2, -1, 3, 4, -1, 5, -1, 1 };
    uint32_t fd = begin_db(), sd, li, size, k;
    uint16_t buf[UIART_SOURCE_BYTES / 2];
    make_db(N_TRACKS, albums, artists);
    sd = begin_set(2);
    put(NULL, 0x40);
    end_set(sd);
    sd = begin_set(1);
    li = put(NULL, 0x5c);
    memcpy(art + li, "mhli", 4);
    p32(li + 4, 0x5c);
    for (k = 0; k < 120; k++) {                                /* other tracks' images: 120 x 512 bytes */
        const uint32_t other[][3] = { { 1029, k * 80000u, 1 }, { 0, 0, 0 } };
        image(0x9000 + k, 7, 0x1d8, other);
    }
    for (int i = 0; i < N_TRACKS; i++)
        if (slot_of[i] >= 0) {
            const uint32_t thumbs[][3] = { { 1028, (uint32_t)slot_of[i] * 20000u, 50 },
                                           { 1029, (uint32_t)slot_of[i] * 80000u, 50 }, { 0, 0, 0 } };
            image(dbid_lo(i), dbid_hi(i), 0xb0, thumbs);
        }
    p32(li + 8, 120 + 8);
    end_set(sd);
    p32(fd + 8, art_len);
    assert(art_len > 2 * 32768);
    drop_files();
    put_file("iPod_Control\\Artwork\\ArtworkDB", art, art_len);
    art = NULL;
    art_cap = 0;
    put_file("iPod_Control\\Artwork\\F1029_50.ithmb", ithmb(6, 200, 5, &size), size);
    put_file("iPod_Control\\Artwork\\F1028_50.ithmb", ithmb(6, 100, 6, &size), size);
    opens = open_now = max_open = 0;
    assert(uiart_build(db, (void *)2) == 8);
    assert(open_now == 0 && opens == 1);                      /* ArtworkDB, read and closed */
    {
        int spectrum = album_named("Spectrum"), blank = album_named("Blank Wall"), tiles = album_named("Tiles");
        const uiart_album *s = uiart_album_at((unsigned)spectrum);
        assert(s->art_file == (50 | UIART_LARGE) && s->art_offset == 3 * 80000u);
        assert(uiart_album_at((unsigned)blank)->art_offset == UIART_NONE);
        assert(uiart_album_at((unsigned)tiles)->art_offset == 2 * 80000u);
        /* the cover: read whole from its slot; the file stays open for the next */
        assert(uiart_load((unsigned)spectrum, buf) == 200);
        assert(buf[0] == 0x5000 + 3 * 0x40 && buf[199 * 200 + 5] == 0x5000 + 3 * 0x40 + 199 % 0x40);
        assert(uiart_load((unsigned)tiles, buf) == 200 && buf[0] == 0x5000 + 2 * 0x40);
        assert(opens == 2 && open_now == 1);
        assert(uiart_load((unsigned)blank, buf) == 0);
        uiart_close_file();
        assert(open_now == 0);
        /* a cover that cannot be read: -1, the file closed (the next load opens it again) */
        files[1].size = 3 * 80000 + 100;
        assert(uiart_load((unsigned)spectrum, buf) == -1 && open_now == 0);
        assert(uiart_load((unsigned)tiles, buf) == 200 && open_now == 1);
        /* random covers: only albums with one, never those to avoid */
        {
            uint32_t seed = 7;
            int seen[8] = { 0 }, avoid[2] = { spectrum, tiles };
            for (int i = 0; i < 200; i++) {
                int a = uiart_random(&seed, avoid, 2);
                assert(a >= 0 && uiart_album_at((unsigned)a)->art_offset != UIART_NONE && a != spectrum && a != tiles);
                seen[a]++;
            }
            assert(seen[album_named("Second Canvas")] && seen[album_named("First Canvas")] && !seen[blank]);
        }
    }
    uiart_free();
    assert(live == 0 && open_now == 0);
}

/* iTunes: one image per track in F1029_1 (one track's only in F1028_2); a small ArtworkDB (a short read) */
static void test_itunes_art(void)
{
    uint32_t fd = begin_db(), sd, li, size;
    uint16_t buf[UIART_SOURCE_BYTES / 2];
    int n = 0;
    make_db(N_TRACKS, albums, artists);
    sd = begin_set(1);
    li = put(NULL, 0x5c);
    memcpy(art + li, "mhli", 4);
    p32(li + 4, 0x5c);
    for (int i = 0; i < N_TRACKS; i++) {
        uint32_t thumbs[3][3] = { { 1029, (uint32_t)i * 80000u, 1 }, { 0, 0, 0 }, { 0, 0, 0 } };
        if (i == 4)
            continue;                                          /* Blank Wall: no image */
        if (i == 5) {
            thumbs[0][0] = 1028;                               /* Spectrum: 100 x 100 only */
            thumbs[0][1] = 3 * 20000u;
            thumbs[0][2] = 2;
        }
        image(dbid_lo(i), dbid_hi(i), 0x98, (const uint32_t (*)[3])thumbs);
        n++;
    }
    p32(li + 8, (uint32_t)n);
    end_set(sd);
    p32(fd + 8, art_len);
    assert(art_len < 32768);
    drop_files();
    put_file("iPod_Control\\Artwork\\ArtworkDB", art, art_len);
    art = NULL;
    art_cap = 0;
    put_file("iPod_Control\\Artwork\\F1029_1.ithmb", ithmb(N_TRACKS, 200, 1, &size), size);
    put_file("iPod_Control\\Artwork\\F1028_2.ithmb", ithmb(4, 100, 2, &size), size);
    assert(uiart_build(db, (void *)3) == 8);
    {
        int spectrum = album_named("Spectrum"), first = album_named("First Canvas");
        assert(uiart_album_at((unsigned)spectrum)->art_file == 2 && uiart_album_at((unsigned)spectrum)->art_offset == 60000);
        assert(uiart_load((unsigned)spectrum, buf) == 100 && buf[0] == 0x2000 + 3 * 0x40);
        assert(uiart_album_at((unsigned)first)->art_file == (1 | UIART_LARGE));
        assert(uiart_load((unsigned)first, buf) == 200 && buf[0] == 0x1000 + 1 * 0x40);   /* its first track's */
    }
    uiart_free();
    assert(live == 0 && open_now == 0);
    drop_files();
}

static void test_pixels(void)
{
    static uint16_t src[200 * 200], tex[UIART_TEX * 192], out[64 * 64];
    /* flat stays flat; a column stride leaves the rows after each column alone */
    for (int i = 0; i < 200 * 200; i++)
        src[i] = 0x7bef;
    for (int i = 0; i < UIART_TEX * 192; i++)
        tex[i] = 0x1234;
    uiart_texture(src, 200, tex, 192);
    for (int u = 0; u < UIART_TEX; u++)
        for (int v = 0; v < 192; v++)
            assert(tex[u * 192 + v] == (v < UIART_TEX ? 0x7bef : 0x1234));
    /* a horizontal ramp of red: columns of the texture grow, rows do not change it */
    for (int y = 0; y < 100; y++)
        for (int x = 0; x < 100; x++)
            src[y * 100 + x] = (uint16_t)((x * 31 / 99) << 11);
    uiart_texture(src, 100, tex, UIART_TEX);
    for (int u = 1; u < UIART_TEX; u++)
        assert((tex[u * UIART_TEX + 7] >> 11) >= (tex[(u - 1) * UIART_TEX + 7] >> 11) && tex[u * UIART_TEX + 7] == tex[u * UIART_TEX + 99]);
    /* a window of a cover: the whole one to 64 x 64, then its right half doubled */
    uiart_scale(src, 100, out, 64, 64, 64, 0, 0, uiart_step(100, 64));
    assert((out[0] >> 11) == 0 && (out[63] >> 11) >= 30 && out[5 * 64 + 10] == out[60 * 64 + 10]);
    uiart_scale(src, 100, out, 64, 64, 64, 50 << 16, 0, uiart_step(50, 64));
    assert((out[0] >> 11) >= 15 && (out[0] >> 11) <= 16);
    assert(uiart_blend(0x1234, 0xabcd, 0) == 0x1234 && uiart_blend(0x1234, 0xabcd, 256) == 0xabcd);
    assert(uiart_blend(0x0000, 0xffff, 128) == 0x7bef || uiart_blend(0x0000, 0xffff, 128) == 0x8410);
}

int main(void)
{
    test_table();
    test_garyos_art();
    test_itunes_art();
    test_pixels();
    free(art);
    puts("uiart: all tests passed");
    return 0;
}
