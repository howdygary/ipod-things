/* SPDX-License-Identifier: GPL-3.0-only */
/* uiart: the albums of the music library and their covers, for GaryOS's UI (Cover Flow, and the split main
 * menu's pane: the Now Playing cover, the Music slideshow).
 *
 * The albums. uiart_refresh() builds a table from the library Apple keeps in RAM (the track list of the
 * database, the album and artist string pools), again only when the library changed (a sync, a reload) or
 * memory was short the last time: one
 * album per album name (compared without case, accents or leading spaces, as the Albums list groups them),
 * with its tracks in the database's order. The table is in the iPod classic's Cover Flow order: by the
 * artist of the album's first track, then by the album's name (empty names last; punctuation, then digits,
 * then letters; case and Latin-1 accents ignored). An album's index stays valid until the next refresh that
 * rebuilds the table; uiart_generation() changes then.
 *
 * The covers. The table holds where each album's cover is: Apple's iPod_Control\Artwork\ArtworkDB links an
 * image to a track's dbid; the album gets the 200 x 200 image (format 1029, F1029_N.ithmb) of one of its
 * tracks, else the 100 x 100 one (format 1028, F1028_N.ithmb). GaryOS's sync keeps one slot per album in
 * F1029_50.ithmb / F1028_50.ithmb shared by its songs; iTunes keeps one image per track in F1029_1.ithmb and
 * on: both are read the same way. ArtworkDB is read once per table, through a 32 KB window. uiart_load()
 * reads a cover (RGB565, little-endian, rows of `side` pixels) into the caller's buffer; the .ithmb file
 * stays open between loads (opening a large file is slow on the iPod) until uiart_close_file().
 *
 * Memory comes from Apple's general heap (ui_alloc): the table is about 20 bytes an album and 4 a track
 * (500 albums and 5,000 tracks: 30 KB), kept until uiart_free(); building it borrows about 24 bytes a track
 * and 32 KB more for a moment. Everything runs in Apple's UI task (no locks).
 *
 * Use by a pane, for example:
 *     if (uiart_refresh() > 0) {
 *         int a = uiart_find_dbid(lo, hi);            // the playing track's album (or uiart_find_track)
 *         int side = a >= 0 ? uiart_load(a, buf) : 0; // buf: UIART_SOURCE_BYTES
 *         if (side > 0) uiart_scale(buf, side, pane, 160, 160, 160, 0, 0, uiart_step(side, 160));
 *         ...
 *         uiart_close_file();                         // when the pane stops loading covers
 *     }
 * and for a slideshow, uiart_random(&seed, recent, n) gives albums with art that are not in `recent`.
 *
 * Adapted from iPod5.5Firm patches/cover-flow/cover_flow.c 0.6.8 (TheFauxDreamer, GPL-2.0-or-later), as
 * GPL-3.0-only: the ArtworkDB walk and its read window, the .ithmb reads, the cover scaling. */
#ifndef UIART_H
#define UIART_H
#include <stdint.h>

#define UIART_NONE          0xffffffffu     /* art_offset of an album without a cover */
#define UIART_LARGE         0x80u           /* art_file: format 1029 (200 x 200); else 1028 (100 x 100) */
#define UIART_SIDE_LARGE    200
#define UIART_SIDE_SMALL    100
#define UIART_SOURCE_BYTES  (UIART_SIDE_LARGE * UIART_SIDE_LARGE * 2)
#define UIART_TEX           128             /* uiart_texture(): Cover Flow's textures */

typedef struct {
    void    *track;         /* its first track in the database's order */
    uint32_t hash;          /* uiart_hash() of its name */
    uint32_t art_offset;    /* the cover in its .ithmb; UIART_NONE: no cover */
    uint8_t  art_file;      /* N of F1029_N / F1028_N, | UIART_LARGE for 1029 */
    uint8_t  spare;
    uint16_t tracks;        /* its tracks */
    uint32_t first;         /* its first track in uiart_tracks() */
} uiart_album;

/* ---- the table ---- */
int  uiart_refresh(void);                         /* albums now (0: no library or no memory); builds if needed */
unsigned uiart_count(void);
uint32_t uiart_generation(void);                  /* changes with every new table */
const uiart_album *uiart_album_at(unsigned i);    /* in Cover Flow's order; 0 past the end */
void *const *uiart_tracks(void);                  /* every album's tracks, album after album (uiart_album.first) */
int  uiart_find_hash(uint32_t hash);              /* the album of a name's hash, or -1 */
int  uiart_find_track(const void *track);         /* the album of a track of the library, or -1 */
int  uiart_find_dbid(uint32_t lo, uint32_t hi);   /* the album of a track's dbid (track + 0x108), or -1 */
int  uiart_random(uint32_t *seed, const int *avoid, int n);  /* an album with a cover not among avoid[n], or -1 */
void uiart_free(void);                            /* the table and the open file */

/* The album's name (artist = 0) or its first track's artist (artist = 1) as UTF-8 with a 0 at its end;
 * returns its length (0: none). */
int  uiart_text(unsigned i, int artist, char *out, int max);
/* FNV-1a of a UTF-16 text without case, Latin-1 accents and leading spaces: equal for the names the Albums
 * list shows as one row; 0 for an empty text. */
uint32_t uiart_hash(const uint16_t *text, int units);
/* uiart_hash() of string `index` of a string pool of the database (albums db + 0x138, artists db + 0xe0) */
uint32_t uiart_pool_hash(void *pool, int index);
/* The order of two names (<0, 0, >0) as uiart sorts them. */
int  uiart_compare(const uint16_t *a, int a_units, const uint16_t *b, int b_units);

/* ---- covers ---- */
/* Album i's cover into src (UIART_SOURCE_BYTES): its side (200 or 100), 0 if it has none, -1 if it could not
 * be read (the file is closed then; the next load opens it again). */
int  uiart_load(unsigned i, uint16_t *src);
void uiart_close_file(void);
/* A cover of `side` (200 or 100) to UIART_TEX x UIART_TEX, column after column: texel (u, v) at
 * u * column + v (column >= UIART_TEX texels; Cover Flow keeps its reflection after each column). 2 x 2
 * averages from 200, bilinear from 100. */
void uiart_texture(const uint16_t *src, int side, uint16_t *tex, int column);
/* A window of a cover into w x h pixels of dst (rows of `stride`), bilinear: dst (x, y) shows the cover at
 * (x0 + (x + 0.5) step, y0 + (y + 0.5) step) - 0.5, in pixels of the cover (Q16). A whole cover in n pixels:
 * x0 = y0 = 0, step = uiart_step(side, n). About 40 instructions a pixel. */
void uiart_scale(const uint16_t *src, int side, uint16_t *dst, int w, int h, int stride,
                 int32_t x0, int32_t y0, int32_t step);
static inline int32_t uiart_step(int side, int n) { return (int32_t)(((uint32_t)side << 16) / (uint32_t)n); }
/* a to b by alpha (0: a, 256: b), RGB565 */
static inline uint16_t uiart_blend(uint16_t a, uint16_t b, uint32_t alpha)
{
    uint32_t p = a, q = b, r;
    alpha = (alpha + 2) & 0x1fcu;   /* a multiple of 4: red's product stays clear of blue's field */
    r = 256 - alpha;
    return (uint16_t)(((((p & 0xf81fu) * r + (q & 0xf81fu) * alpha) & 0xf81f00u) |
                       (((p & 0x07e0u) * r + (q & 0x07e0u) * alpha) & 0x07e000u)) >> 8);
}
void uiart_blend_row(uint16_t *dst, const uint16_t *a, const uint16_t *b, int n, uint32_t alpha);

/* ---- the table from a database (uiart_refresh() and the host tests) ---- */
int  uiart_build(void *db, const void *key);      /* key: what changes with the library; albums (0: none) */

#endif
