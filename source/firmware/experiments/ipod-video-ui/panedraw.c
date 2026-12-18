/* SPDX-License-Identifier: GPL-3.0-only */
/* The split main menu's pixel work: anti-aliased shapes (from signed distances, 1/16 pixel units), dithered
 * gradients, the pane's composition under the list's shadow, the slide-in, coloured text from a black mask,
 * the previews' pictures (after the owner's approved mock-up) and the row-to-preview map. No firmware calls. */
#include <stddef.h>
#include "panedraw.h"

void *memcpy(void *d, const void *s, size_t n);

/* The previews' layout code: small. Pixel loops keep the file's -O2. */
#define COLD __attribute__((minsize, noinline))

/* Main menu rows by label (Menu 24094) and their previews. */
static const struct { int16_t label; uint8_t kind; } kinds[] = {
    { 0x5f87, PV_PHOTOS }, { 0x5f88, PV_PHOTOS },                        /* Photos, Photo Import */
    { 0x5f99, PV_VIDEOS },                                                /* Videos */
    { 0x5f95, PV_EXTRAS }, { 0x5f84, PV_EXTRAS }, { 0x5f85, PV_EXTRAS },  /* Extras, Clock, Stopwatch */
    { 0x5f86, PV_EXTRAS }, { 0x6d03, PV_EXTRAS }, { 0x5f91, PV_EXTRAS },  /* Screen Lock, Contacts, Notes */
    { 0x5f89, PV_EXTRAS }, { 0x5f8a, PV_EXTRAS }, { 0x5f8e, PV_EXTRAS },  /* Voice Memos, Games, Calendar */
    { 0x5f8f, PV_EXTRAS },                                                /* Calendars */
    { -124, PV_SETTINGS }, { 0x5f93, PV_SETTINGS }, { 0x5f94, PV_SETTINGS }, /* Settings, Backlight, Sleep */
    { 0x5f9e, PV_SHUFFLE },                                               /* Shuffle Songs */
    { 0x5f7b, PV_NOW_PLAYING },                                           /* Now Playing */
};

COLD int pane_preview_of(int16_t label)
{
    unsigned k;
    for (k = 0; k < sizeof kinds / sizeof kinds[0]; k++)
        if (kinds[k].label == label)
            return kinds[k].kind;
    return PV_MUSIC;            /* Music, Playlists, Artists, Albums, Songs, … and rows of other modules */
}

/* sin of 0..90 degrees, x 16384 */
static const uint16_t sines[91] = {
    0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563, 2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790,
    5063, 5334, 5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943, 8192, 8438, 8682, 8923, 9162,
    9397, 9630, 9860, 10087, 10311, 10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365,
    12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044, 14189, 14330, 14466, 14598, 14726,
    14849, 14968, 15082, 15191, 15296, 15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083,
    16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382, 16384,
};

COLD static int sin16k(int degrees)
{
    degrees %= 360;
    if (degrees < 0)
        degrees += 360;
    if (degrees < 90)
        return sines[degrees];
    if (degrees < 180)
        return sines[180 - degrees];
    if (degrees < 270)
        return -sines[degrees - 180];
    return -sines[360 - degrees];
}

static unsigned isqrt(unsigned v)
{
    unsigned r = 0, bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

/* ---------------------------------------------------------------- pixels */

uint16_t pane_rgb565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f));
}

/* RGB565 with a gap after each channel (green in the high half), so that a weighted sum stays apart. */
static inline uint32_t spread(uint32_t c)
{
    return (c | c << 16) & 0x07e0f81fu;
}

static inline uint16_t unspread(uint32_t v)
{
    v &= 0x07e0f81fu;
    return (uint16_t)(v | v >> 16);
}

/* `fg` (spread) over b, a of 32. */
static inline uint16_t blend(uint16_t b, uint32_t fg, unsigned a)
{
    return unspread((spread(b) * (32 - a) + fg * a) >> 5);
}

/* Coverage of 32 from a signed distance in 1/16 pixel: 0 half a pixel out, 32 half a pixel in. */
static inline unsigned coverage(int d)
{
    d = 8 - d;
    return d <= 0 ? 0 : d >= 16 ? 32 : (unsigned)d << 1;
}

static inline uint16_t *row(const pane_image *im, int y)
{
    return im->px + y * im->stride;
}

static void clip_box(const pane_image *im, int *x0, int *y0, int *x1, int *y1)
{
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > im->w) *x1 = im->w;
    if (*y1 > im->h) *y1 = im->h;
}

/* Ordered dither (4 x 4 Bayer) of 8-bit channels to RGB565. */
static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

static uint16_t dither(unsigned r, unsigned g, unsigned b, unsigned d)
{
    r = (r + (d >> 1)) >> 3;
    g = (g + (d >> 2)) >> 2;
    b = (b + (d >> 1)) >> 3;
    return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
}

void pane_gradient(pane_image *im, int y0, int y1, uint32_t top, uint32_t bottom)
{
    int y, x, first = y0, span = y1 - y0;
    if (y0 < 0) y0 = 0;
    if (y1 > im->h) y1 = im->h;
    for (y = y0; y < y1; y++) {
        int t = span > 1 ? ((y - first) << 8) / (span - 1) : 0;
        unsigned c[3], k, quad[4];
        uint16_t *p = row(im, y);
        for (k = 0; k < 3; k++) {
            int a = (int)(top >> (16 - 8 * k) & 0xff), b = (int)(bottom >> (16 - 8 * k) & 0xff);
            c[k] = (unsigned)(a + (((b - a) * t) >> 8));
        }
        for (k = 0; k < 4; k++)
            quad[k] = dither(c[0], c[1], c[2], bayer[(y & 3) << 2 | k]);
        for (x = 0; x < im->w; x++)
            p[x] = (uint16_t)quad[x & 3];
    }
}

/* ---------------------------------------------------------------- shapes */

void pane_circle(pane_image *im, int cx, int cy, int r, uint32_t rgb)
{
    uint32_t fg = spread(pane_rgb565(rgb));
    uint16_t solid = pane_rgb565(rgb);
    int x0 = (cx - r - 8) >> 4, x1 = ((cx + r + 8) >> 4) + 1, y0 = (cy - r - 8) >> 4, y1 = ((cy + r + 8) >> 4) + 1, x, y;
    int ro = r + 8, ri = r - 8;
    clip_box(im, &x0, &y0, &x1, &y1);
    for (y = y0; y < y1; y++) {
        int dy = y * 16 + 8 - cy, inner = ri > 0 && dy * dy < ri * ri ? (int)isqrt((unsigned)(ri * ri - dy * dy)) : -1;
        int outer, xa, xb;
        uint16_t *p = row(im, y);
        if (dy * dy >= ro * ro)
            continue;
        outer = (int)isqrt((unsigned)(ro * ro - dy * dy));
        xa = (cx - outer - 8) >> 4;
        xb = ((cx + outer + 8) >> 4) + 1;
        if (xa < x0)
            xa = x0;
        if (xb > x1)
            xb = x1;
        for (x = xa; x < xb; x++) {
            int dx = x * 16 + 8 - cx;
            if ((dx < 0 ? -dx : dx) <= inner) {
                p[x] = solid;
            } else {
                unsigned a = coverage((int)isqrt((unsigned)(dx * dx + dy * dy)) - r);
                if (a)
                    p[x] = blend(p[x], fg, a);
            }
        }
    }
}

void pane_round_rect(pane_image *im, int x0, int y0, int x1, int y1, int rad, uint32_t rgb)
{
    uint32_t fg = spread(pane_rgb565(rgb));
    uint16_t solid = pane_rgb565(rgb);
    int ax = x0, ay = y0, bx = x1, by = y1, x, y, r16 = rad << 4;
    clip_box(im, &ax, &ay, &bx, &by);
    for (y = ay; y < by; y++) {
        int dy = y < y0 + rad ? (y0 + rad) * 16 - (y * 16 + 8) : y >= y1 - rad ? y * 16 + 8 - (y1 - rad) * 16 : 0;
        uint16_t *p = row(im, y);
        for (x = ax; x < bx; x++) {
            int dx = x < x0 + rad ? (x0 + rad) * 16 - (x * 16 + 8) : x >= x1 - rad ? x * 16 + 8 - (x1 - rad) * 16 : 0;
            if (dx <= 0 || dy <= 0) {
                p[x] = solid;
            } else {
                unsigned a = coverage((int)isqrt((unsigned)(dx * dx + dy * dy)) - r16);
                if (a)
                    p[x] = blend(p[x], fg, a);
            }
        }
    }
}

/* The squared distance from p to the segment a-b with unit direction (ux, uy) / 16384 and length len. */
static int segment_distance2(int px, int py, int ax, int ay, int ux, int uy, int len)
{
    int dx = px - ax, dy = py - ay, along = (dx * ux + dy * uy) >> 14;
    if (along >= len) {
        dx -= (ux * len) >> 14;
        dy -= (uy * len) >> 14;
    }
    if (along <= 0 || along >= len)
        return dx * dx + dy * dy;
    along = (dx * uy - dy * ux) >> 14;
    return along * along;
}

void pane_polyline(pane_image *im, const int *pts, int n, int half, uint32_t rgb)
{
    uint32_t fg = spread(pane_rgb565(rgb));
    int ux[8], uy[8], len[8], box[8][4], x0 = 1 << 20, y0 = 1 << 20, x1 = -(1 << 20), y1 = -(1 << 20), i, x, y;
    if (n > 9)
        n = 9;
    for (i = 0; i < n; i++) {
        if (pts[2 * i] < x0) x0 = pts[2 * i];
        if (pts[2 * i] > x1) x1 = pts[2 * i];
        if (pts[2 * i + 1] < y0) y0 = pts[2 * i + 1];
        if (pts[2 * i + 1] > y1) y1 = pts[2 * i + 1];
        if (i + 1 < n) {
            int dx = pts[2 * i + 2] - pts[2 * i], dy = pts[2 * i + 3] - pts[2 * i + 1], k;
            len[i] = (int)isqrt((unsigned)(dx * dx + dy * dy));
            ux[i] = len[i] ? (dx << 14) / len[i] : 0;
            uy[i] = len[i] ? (dy << 14) / len[i] : 0;
            for (k = 0; k < 2; k++) {           /* the segment's box, where it can cover a pixel */
                int a = pts[2 * i + k], b = pts[2 * i + 2 + k];
                box[i][k] = (a < b ? a : b) - half - 8;
                box[i][2 + k] = (a > b ? a : b) + half + 8;
            }
        }
    }
    x0 = (x0 - half - 8) >> 4;
    y0 = (y0 - half - 8) >> 4;
    x1 = ((x1 + half + 8) >> 4) + 1;
    y1 = ((y1 + half + 8) >> 4) + 1;
    clip_box(im, &x0, &y0, &x1, &y1);
    for (y = y0; y < y1; y++) {
        uint16_t *p = row(im, y);
        for (x = x0; x < x1; x++) {
            int best = 1 << 30;
            unsigned a;
            for (i = 0; i + 1 < n; i++) {
                int px = x * 16 + 8, py = y * 16 + 8, d;
                if (px < box[i][0] || py < box[i][1] || px > box[i][2] || py > box[i][3])
                    continue;
                d = segment_distance2(px, py, pts[2 * i], pts[2 * i + 1], ux[i], uy[i], len[i]);
                if (d < best)
                    best = d;
            }
            if (best == 1 << 30)
                continue;
            a = coverage((int)isqrt((unsigned)best) - half);
            if (a)
                p[x] = blend(p[x], fg, a);
        }
    }
}

COLD void pane_ray(pane_image *im, int cx, int cy, int degrees, int from, int to, int half, uint32_t rgb)
{
    int s = sin16k(degrees), c = sin16k(degrees + 90), pts[4];
    pts[0] = cx + ((from * s) >> 14);
    pts[1] = cy - ((from * c) >> 14);
    pts[2] = cx + ((to * s) >> 14);
    pts[3] = cy - ((to * c) >> 14);
    pane_polyline(im, pts, 2, half, rgb);
}

void pane_polygons(pane_image *im, const int *pts, const uint8_t *sizes, uint32_t rgb)
{
    uint32_t fg = spread(pane_rgb565(rgb));
    int nx[12], ny[12], off[12], edges = 0, x0 = 1 << 20, y0 = 1 << 20, x1 = -(1 << 20), y1 = -(1 << 20);
    int poly, first = 0, x, y, e;
    for (poly = 0; sizes[poly]; poly++) {
        int n = sizes[poly], i;
        for (i = 0; i < n && edges < 12; i++, edges++) {
            const int *a = pts + 2 * (first + i), *b = pts + 2 * (first + (i + 1) % n);
            int dx = b[0] - a[0], dy = b[1] - a[1], len = (int)isqrt((unsigned)(dx * dx + dy * dy));
            nx[edges] = len ? (dy << 14) / len : 0;     /* outward for clockwise points (y down) */
            ny[edges] = len ? (-dx << 14) / len : 0;
            off[edges] = (a[0] * nx[edges] + a[1] * ny[edges]) >> 14;
            if (a[0] < x0) x0 = a[0];
            if (a[0] > x1) x1 = a[0];
            if (a[1] < y0) y0 = a[1];
            if (a[1] > y1) y1 = a[1];
        }
        first += n;
    }
    x0 = (x0 - 8) >> 4;
    y0 = (y0 - 8) >> 4;
    x1 = ((x1 + 8) >> 4) + 1;
    y1 = ((y1 + 8) >> 4) + 1;
    clip_box(im, &x0, &y0, &x1, &y1);
    for (y = y0; y < y1; y++) {
        uint16_t *p = row(im, y);
        for (x = x0; x < x1; x++) {
            int px = x * 16 + 8, py = y * 16 + 8, best = 1 << 20, start = 0;
            unsigned a;
            for (poly = 0; sizes[poly]; poly++) {
                int far = -(1 << 20), stop = start + sizes[poly];
                for (e = start; e < stop && e < edges; e++) {
                    int d = ((px * nx[e] + py * ny[e]) >> 14) - off[e];
                    if (d > far)
                        far = d;
                }
                if (far < best)
                    best = far;
                start = stop;
            }
            a = coverage(best);
            if (a)
                p[x] = blend(p[x], fg, a);
        }
    }
}

/* ---------------------------------------------------------------- the previews' pictures */

COLD void pane_empty_icon(pane_image *im, int cx, int cy, int photo)
{
    static const uint8_t two_quads[] = { 4, 4, 0 };
    if (photo) {
        int m[16] = { cx - 32, cy + 22, cx - 8, cy - 6, cx + 6, cy + 8, cx + 6, cy + 22,
                      cx + 6, cy + 22, cx + 6, cy + 8, cx + 16, cy - 2, cx + 32, cy + 22 }, i;
        pane_round_rect(im, cx - 40, cy - 30, cx + 40, cy + 30, 6, 0x8a8f99);
        pane_round_rect(im, cx - 38, cy - 28, cx + 38, cy + 28, 4, 0xffffff);
        for (i = 0; i < 16; i++)
            m[i] *= 16;
        pane_polygons(im, m, two_quads, 0x7aa86a);
        pane_circle(im, (cx + 18) * 16, (cy - 14) * 16, 7 * 16, 0xf2c14e);
    } else {
        int k;
        pane_round_rect(im, cx - 42, cy - 28, cx + 42, cy + 28, 5, 0x2a2a2e);
        for (k = 0; k < 6; k++) {
            int x = cx - 36 + 14 * k;
            pane_round_rect(im, x, cy - 24, x + 8, cy - 17, 2, 0xffffff);
            pane_round_rect(im, x, cy + 17, x + 8, cy + 24, 2, 0xffffff);
        }
        pane_round_rect(im, cx - 30, cy - 12, cx + 30, cy + 12, 3, 0x6f9fe0);
    }
}

COLD void pane_clock_face(pane_image *im, int cx, int cy, int radius)
{
    int k;
    pane_circle(im, cx * 16, (cy + 2) * 16, (radius + 3) * 16, 0x0a1422);
    pane_circle(im, cx * 16, cy * 16, (radius + 3) * 16, 0xc9ced6);
    pane_circle(im, cx * 16, cy * 16, radius * 16, 0xffffff);
    for (k = 0; k < 12; k++)
        pane_ray(im, cx * 16, cy * 16, k * 30, (radius - 4) * 16, (radius - 4 - (k % 3 ? 5 : 9)) * 16,
                 k % 3 ? 12 : 20, 0x000000);
}

COLD void pane_clock_hands(pane_image *im, int cx, int cy, int seconds)
{
    int h = seconds / 3600 % 12, m = seconds / 60 % 60, s = seconds % 60;
    cx *= 16;
    cy *= 16;
    pane_ray(im, cx, cy, h * 30 + m / 2, 0, 27 * 16, 32, 0x000000);
    pane_ray(im, cx, cy, m * 6 + s / 10, 0, 40 * 16, 24, 0x000000);
    pane_ray(im, cx, cy, s * 6, -8 * 16, 43 * 16, 12, 0xd63a2f);
    pane_circle(im, cx, cy, 3 * 16, 0xd63a2f);
}

COLD void pane_ipod_icon(pane_image *im, int cx, int top)
{
    pane_round_rect(im, cx - 22, top, cx + 22, top + 72, 7, 0x9aa0a8);
    pane_round_rect(im, cx - 21, top + 1, cx + 21, top + 71, 6, 0xf9f9f9);
    pane_round_rect(im, cx - 16, top + 6, cx + 16, top + 30, 2, 0x6f9fe0);
    pane_circle(im, cx * 16, (top + 52) * 16, 13 * 16, 0xa9aeb5);
    pane_circle(im, cx * 16, (top + 52) * 16, 12 * 16, 0xe6e7ea);
    pane_circle(im, cx * 16, (top + 52) * 16, 88, 0xa9aeb5);
    pane_circle(im, cx * 16, (top + 52) * 16, 72, 0xf9f9f9);
}

COLD void pane_storage_bar(pane_image *im, int cx, int top, int used)
{
    pane_round_rect(im, cx - 62, top, cx + 62, top + 12, 6, 0x9aa0a8);
    pane_round_rect(im, cx - 61, top + 1, cx + 61, top + 11, 5, 0xffffff);
    if (used > 124)
        used = 124;
    if (used > 0)
        pane_round_rect(im, cx - 62, top, cx - 62 + (used < 12 ? 12 : used), top + 12, 6, 0x4a8ee7);
}

/* A point of the cubic p0..p3 at t of 16. */
COLD static void bezier(const int *p, int t, int *xy)
{
    int u = 16 - t, k;
    for (k = 0; k < 2; k++)
        xy[k] = (p[k] * u * u * u + 3 * p[2 + k] * u * u * t + 3 * p[4 + k] * u * t * t + p[6 + k] * t * t * t) >> 12;
}

COLD void pane_shuffle_sign(pane_image *im, int cx, int cy)
{
    static const uint8_t triangle[] = { 3, 0 };
    int curve, k, dy;
    for (curve = 0; curve < 2; curve++) {
        int s = curve ? -1 : 1, p[8] = { (cx - 34) * 16, (cy + 14 * s) * 16, (cx - 6) * 16, (cy + 14 * s) * 16,
                                         (cx - 6) * 16, (cy - 14 * s) * 16, (cx + 22) * 16, (cy - 14 * s) * 16 };
        int pts[2 * 9];
        for (k = 0; k <= 8; k++)
            bezier(p, k * 2, pts + 2 * k);
        pane_polyline(im, pts, 9, 48, 0x3a78d8);
    }
    for (dy = -14; dy <= 14; dy += 28) {
        int t[6] = { (cx + 36) * 16, (cy + dy) * 16, (cx + 20) * 16, (cy + dy + 10) * 16, (cx + 20) * 16, (cy + dy - 10) * 16 };
        pane_polygons(im, t, triangle, 0x3a78d8);
    }
}

COLD void pane_note_tile(pane_image *im, int x, int y, int side)
{
    static const uint8_t quad[] = { 4, 0 };
    int k, s16 = side * 16, beam[8];
    pane_image tile = *im;
    if (x < 0 || y < 0 || x + side > im->w || y + side > im->h)
        return;
    tile.px = im->px + y * im->stride + x;
    tile.w = tile.h = side;
    pane_gradient(&tile, 0, side, 0x6c9be6, 0x2f5fae);
    pane_circle(&tile, s16 * 36 / 100, s16 * 70 / 100, s16 * 9 / 100, 0xffffff);
    pane_circle(&tile, s16 * 68 / 100, s16 * 63 / 100, s16 * 9 / 100, 0xffffff);
    for (k = 0; k < 2; k++) {
        int sx = (k ? s16 * 68 / 100 : s16 * 36 / 100) + s16 * 9 / 100 - 24, top = k ? s16 * 24 / 100 : s16 * 31 / 100;
        int bottom = k ? s16 * 63 / 100 : s16 * 70 / 100, stem[8] = { sx, top, sx + 40, top, sx + 40, bottom, sx, bottom };
        pane_polygons(&tile, stem, quad, 0xffffff);
    }
    beam[0] = s16 * 45 / 100 - 24;
    beam[1] = s16 * 31 / 100;
    beam[2] = s16 * 77 / 100 + 16;
    beam[3] = s16 * 24 / 100;
    beam[4] = beam[2];
    beam[5] = beam[3] + s16 * 9 / 100;
    beam[6] = beam[0];
    beam[7] = beam[1] + s16 * 9 / 100;
    pane_polygons(&tile, beam, quad, 0xffffff);
}

void pane_put_scaled(pane_image *im, int x, int y, int side, const uint16_t *src, int sw, int sh, int sstride)
{
    int i, j, sx, sy;
    if (x < 0 || y < 0 || side < 1 || x + side > im->w || y + side > im->h || sw < 1 || sh < 1)
        return;
    sx = (sw << 16) / side;
    sy = (sh << 16) / side;
    for (j = 0; j < side; j++) {
        int fy = j * sy + (sy >> 1) - 0x8000, y0, y1, wy;
        uint16_t *d = row(im, y + j) + x;
        if (fy < 0)
            fy = 0;
        y0 = fy >> 16;
        y1 = y0 + 1 < sh ? y0 + 1 : y0;
        wy = (fy >> 11) & 31;
        for (i = 0; i < side; i++) {
            int fx = i * sx + (sx >> 1) - 0x8000, x0, x1, wx;
            uint32_t top, bottom;
            if (fx < 0)
                fx = 0;
            x0 = fx >> 16;
            x1 = x0 + 1 < sw ? x0 + 1 : x0;
            wx = (fx >> 11) & 31;
            top = (spread(src[y0 * sstride + x0]) * (32 - wx) + spread(src[y0 * sstride + x1]) * wx) >> 5;
            bottom = (spread(src[y1 * sstride + x0]) * (32 - wx) + spread(src[y1 * sstride + x1]) * wx) >> 5;
            d[i] = unspread(((top & 0x07e0f81fu) * (32 - wy) + (bottom & 0x07e0f81fu) * wy) >> 5);
        }
    }
}

/* ---------------------------------------------------------------- the pane */

COLD void pane_shade(uint8_t shade[PANE_SHADOW])
{
    int x;
    for (x = 0; x < PANE_SHADOW; x++)
        shade[x] = (uint8_t)(32 - (9 * (PANE_SHADOW - x) * (PANE_SHADOW - x) + (PANE_SHADOW * PANE_SHADOW >> 1))
                                  / (PANE_SHADOW * PANE_SHADOW));
}

/* n pixels with 32-bit loads and stores (the rows are 4-byte aligned; a source 2 bytes off is joined from
 * halves). */
void pane_copy16(uint16_t *d, const uint16_t *s, int n)
{
    if (n > 0 && ((uintptr_t)d & 2)) {
        *d++ = *s++;
        n--;
    }
    if (!((uintptr_t)s & 2)) {
        uint32_t *dw = (uint32_t *)d;
        const uint32_t *sw = (const uint32_t *)s;
        for (; n >= 8; n -= 8, dw += 4, sw += 4) {
            dw[0] = sw[0];
            dw[1] = sw[1];
            dw[2] = sw[2];
            dw[3] = sw[3];
        }
        for (; n >= 2; n -= 2)
            *dw++ = *sw++;
        d = (uint16_t *)dw;
        s = (const uint16_t *)sw;
    } else if (n >= 2) {
        uint32_t *dw = (uint32_t *)d;
        const uint32_t *sw = (const uint32_t *)(s - 1);
        uint32_t last = *sw++;
        for (; n >= 2; n -= 2) {
            uint32_t next = *sw++;
            *dw++ = last >> 16 | next << 16;
            last = next;
        }
        d = (uint16_t *)dw;
        s = (const uint16_t *)sw - 1;
    }
    if (n)
        *d = *s;
}

void pane_compose(pane_image *out, const pane_image *img, const uint8_t *shade, int off, int x0, int y0, int x1, int y1)
{
    int y, x;
    if (x0 < off)
        x0 = off;
    if (x1 > out->w)
        x1 = out->w;
    if (y0 < 0)
        y0 = 0;
    if (y1 > out->h)
        y1 = out->h;
    for (y = y0; y < y1; y++) {
        uint16_t *d = row(out, y);
        const uint16_t *s = row(img, y) - off;
        int start = x0 < PANE_SHADOW ? PANE_SHADOW : x0;
        for (x = x0; x < PANE_SHADOW && x < x1; x++)
            d[x] = unspread((spread(s[x]) * shade[x]) >> 5);
        if (start < x1)
            pane_copy16(d + start, s + start, x1 - start);
    }
}

COLD int pane_slide_offset(uint32_t elapsed, uint32_t duration, int w)
{
    uint32_t u = elapsed >= duration ? 0 : 65536u - (uint32_t)(((uint64_t)elapsed << 16) / duration);
    uint32_t u2 = (uint32_t)(((uint64_t)u * u) >> 16), u4 = (uint32_t)(((uint64_t)u2 * u2) >> 16);
    uint32_t u5 = (uint32_t)(((uint64_t)u4 * u) >> 16);
    return (int)(((uint64_t)u5 * (uint32_t)w) >> 16);
}

void pane_text_blend(pane_image *im, const pane_image *mask, int x0, int x1, int shift, uint32_t rgb)
{
    int r, x, fr = (int)(rgb >> 19 & 31), fg = (int)(rgb >> 10 & 63), fb = (int)(rgb >> 3 & 31);
    if (x0 < 0)
        x0 = 0;
    if (x1 > mask->w)
        x1 = mask->w;
    if (x1 > im->w)
        x1 = im->w;
    for (r = 0; r < mask->h; r++) {
        const uint16_t *m = row(mask, r);
        uint16_t *d;
        if (r + shift < 0 || r + shift >= im->h)
            continue;
        d = row(im, r + shift);
        for (x = x0; x < x1; x++) {
            int c = m[x], ar, ag, ab, t, tr, tg, tb;
            if (c == 0xffff)
                continue;
            ar = ((31 - (c >> 11)) * 1057 + 512) >> 10;      /* the coverage of each channel, of 32 (green 64) */
            ag = ((63 - (c >> 5 & 63)) * 1040 + 512) >> 10;
            ab = ((31 - (c & 31)) * 1057 + 512) >> 10;
            t = d[x];
            tr = t >> 11;
            tg = t >> 5 & 63;
            tb = t & 31;
            tr += ((fr - tr) * ar) >> 5;
            tg += ((fg - tg) * ag) >> 6;
            tb += ((fb - tb) * ab) >> 5;
            d[x] = (uint16_t)(tr << 11 | tg << 5 | tb);
        }
    }
}
