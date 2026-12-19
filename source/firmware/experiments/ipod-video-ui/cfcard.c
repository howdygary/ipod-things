/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow's flip card (cfcard.h): the turn, the song list's order and scroll, and the card's pictures. */
#include "cfcard.h"

#define WHITE 0xffffu

static int32_t mul(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b) >> 16);
}

/* px a unit at depth z (Q16) */
static int32_t per_unit(int32_t z)
{
    return (int32_t)(((int64_t)CF_FOCAL << 32) / (CF_EYE * CF_ONE - z));
}

/* ---------- the turn ---------- */

int32_t card_ease(int32_t p)
{
    int64_t t = p;
    if (p <= 0)
        return 0;
    if (p >= CF_ONE)
        return CF_ONE;
    return (int32_t)((t * t * (3 * CF_ONE - 2 * t)) >> 32);
}

void card_pose(const cf_pose *from, int32_t e, cf_pose *p, int32_t *lift)
{
    int32_t mid0 = CF_HORIZON * CF_ONE - CF_LIFT * per_unit(from->z), mid;
    p->x = from->x - mul(from->x, e);
    p->z = from->z + mul(CARD_Z - from->z, e);
    p->yaw = from->yaw + mul(2 * CF_QUARTER - from->yaw, e);
    mid = mid0 + mul(CARD_MIDDLE * CF_ONE - mid0, e);
    /* cf_draw_quad puts the face's middle at row 120 - (9 + lift) k */
    *lift = (int32_t)(((int64_t)(CF_HORIZON * CF_ONE - mid) << 16) / per_unit(p->z)) - CF_LIFT * CF_ONE;
}

/* ---------- the list ---------- */

int card_scroll(int sel, int top, int count)
{
    if (sel < top)
        top = sel;
    if (sel > top + CARD_SHOWN - 1)
        top = sel - (CARD_SHOWN - 1);
    if (top > count - CARD_SHOWN)
        top = count - CARD_SHOWN;
    return top < 0 ? 0 : top;
}

/* a UTF-16 unit without case, as GaryOS's sync compares titles: Latin, Greek and Cyrillic capitals */
static uint32_t lower(uint32_t c)
{
    if (c < 0x80)
        return c - 'A' < 26u ? c + 32 : c;
    if (c >= 0xc0 && c <= 0xde && c != 0xd7)
        return c + 32;
    if (c >= 0x100 && c <= 0x17f) {
        if (c == 0x130)
            return 'i';
        if (c == 0x178)
            return 0xff;
        if (c == 0x138 || c == 0x149 || c == 0x17f)
            return c;
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e))
            return c & 1 ? c + 1 : c;
        return c & 1 ? c : c + 1;
    }
    if ((c >= 0x391 && c <= 0x3ab && c != 0x3a2) || (c >= 0x410 && c <= 0x42f) || (c >= 0xff21 && c <= 0xff3a))
        return c + 32;
    if (c >= 0x400 && c <= 0x40f)
        return c + 80;
    return c;
}

int card_compare(const card_key *a, const card_key *b)
{
    int i;
    if (a->disc != b->disc)
        return a->disc < b->disc ? -1 : 1;
    if (a->number != b->number)
        return a->number < b->number ? -1 : 1;
    for (i = 0; i < a->units && i < b->units; i++) {
        uint32_t x = lower(a->title[i]), y = lower(b->title[i]);
        if (x != y)
            return x < y ? -1 : 1;
    }
    if (a->units != b->units)
        return a->units < b->units ? -1 : 1;
    return (a->index > b->index) - (a->index < b->index);
}

void card_sort(card_key *keys, int n)
{
    static const int gaps[] = { 701, 301, 132, 57, 23, 10, 4, 1 };
    unsigned g;
    int i, j;
    for (g = 0; g < sizeof gaps / sizeof gaps[0]; g++)
        for (i = gaps[g]; i < n; i++) {
            card_key k = keys[i];
            for (j = i; j >= gaps[g] && card_compare(&keys[j - gaps[g]], &k) > 0; j -= gaps[g])
                keys[j] = keys[j - gaps[g]];
            keys[j] = k;
        }
}

static char *two(char *p, uint32_t v)
{
    *p++ = (char)('0' + v / 10);
    *p++ = (char)('0' + v % 10);
    return p;
}

int card_length_text(uint32_t ms, char *out)
{
    uint32_t s = ms / 1000, h = s / 3600, m = s / 60 % 60;
    char digits[10], *p = out;
    int n = 0;
    uint32_t lead = h ? h : m;
    do
        digits[n++] = (char)('0' + lead % 10);
    while ((lead /= 10) && n < 10);
    while (n)
        *p++ = digits[--n];
    if (h) {
        *p++ = ':';
        p = two(p, m);
    }
    *p++ = ':';
    p = two(p, s % 60);
    *p = 0;
    return (int)(p - out);
}

/* ---------- the pictures ---------- */

uint16_t card_rgb565(uint32_t rgb)
{
    return (uint16_t)((rgb >> 19 & 31) << 11 | (rgb >> 10 & 63) << 5 | (rgb >> 3 & 31));
}

static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

/* Row i of n of a gradient from `top` to `foot`, ordered-dithered to RGB565: its pixels by column & 3. */
static void gradient(uint16_t quad[4], int y, int i, int n, uint32_t top, uint32_t foot)
{
    uint32_t c[3];
    int k;
    for (k = 0; k < 3; k++) {
        int a = (int)(top >> (16 - 8 * k) & 255), b = (int)(foot >> (16 - 8 * k) & 255);
        c[k] = (uint32_t)(a + (b - a) * i / (n > 1 ? n - 1 : 1));
    }
    for (k = 0; k < 4; k++) {
        uint32_t t = 2u * bayer[(y & 3) << 2 | k] + 1;
        quad[k] = (uint16_t)((c[0] * 992 + t * 255) / 8160 << 11 | (c[1] * 2016 + t * 255) / 8160 << 5 |
                             (c[2] * 992 + t * 255) / 8160);
    }
}

static void fill_rows(uint16_t *card, int x0, int x1, int y0, int y1, uint16_t c)
{
    int x, y;
    for (x = x0; x < x1; x++)
        for (y = y0; y < y1; y++)
            card[x * CARD_SIDE + y] = c;
}

/* the highlight's 24 rows: its line, then the gradient */
static void highlight(uint16_t hl[CARD_ROW][4], int y0)
{
    int r;
    for (r = 0; r < CARD_ROW; r++)
        if (r == 0)
            hl[r][0] = hl[r][1] = hl[r][2] = hl[r][3] = card_rgb565(CARD_HL_LINE);
        else
            gradient(hl[r], y0 + r, r - 1, CARD_ROW - 1, CARD_HL_TOP, CARD_HL_FOOT);
}

void card_ground(uint16_t *card)
{
    uint16_t quad[4];
    int x, y;
    for (y = 1; y <= CARD_HEAD; y++) {
        gradient(quad, y, y - 1, CARD_HEAD, CARD_HL_TOP, CARD_HL_LINE);
        for (x = 1; x < CARD_SIDE - 1; x++)
            card[x * CARD_SIDE + y] = quad[x & 3];
    }
    fill_rows(card, 1, CARD_SIDE - 1, CARD_HEAD + 1, CARD_LIST, card_rgb565(CARD_RULE_RGB));
    fill_rows(card, 1, CARD_SIDE - 1, CARD_LIST, CARD_SIDE - 1, WHITE);
    fill_rows(card, 0, 1, 0, CARD_SIDE, card_rgb565(CARD_EDGE));
    fill_rows(card, CARD_SIDE - 1, CARD_SIDE, 0, CARD_SIDE, card_rgb565(CARD_EDGE));
    fill_rows(card, 1, CARD_SIDE - 1, CARD_SIDE - 1, CARD_SIDE, card_rgb565(CARD_EDGE));
    fill_rows(card, 1, CARD_SIDE - 1, 0, 1, card_rgb565(CARD_EDGE_TOP));
}

/* the card rows of a song row inside the edge: [*y0, *y1) */
static int slot_rows(int slot, int *y0, int *y1)
{
    *y0 = CARD_LIST + slot * CARD_ROW;
    *y1 = *y0 + CARD_ROW < CARD_SIDE - 1 ? *y0 + CARD_ROW : CARD_SIDE - 1;
    return *y0 < *y1;
}

void card_row_ground(uint16_t *card, int slot, int selected)
{
    uint16_t hl[CARD_ROW][4];
    int x, y, y0, y1;
    if (!slot_rows(slot, &y0, &y1))
        return;
    if (!selected) {
        fill_rows(card, 1, CARD_SIDE - 1, y0, y1, WHITE);
        return;
    }
    highlight(hl, y0);
    for (x = 1; x < CARD_SIDE - 1; x++)
        for (y = y0; y < y1; y++)
            card[x * CARD_SIDE + y] = hl[y - y0][x & 3];
}

/* `rgb` over pixel t by the coverage of text pixel m (black on white), channel by channel */
static uint16_t over(uint16_t t, uint16_t m, int fr, int fg, int fb)
{
    int ar = ((31 - (m >> 11)) * 1057 + 512) >> 10, ag = ((63 - (m >> 5 & 63)) * 1040 + 512) >> 10,
        ab = ((31 - (m & 31)) * 1057 + 512) >> 10;
    int tr = t >> 11, tg = t >> 5 & 63, tb = t & 31;
    tr += ((fr - tr) * ar) >> 5;
    tg += ((fg - tg) * ag) >> 6;
    tb += ((fb - tb) * ab) >> 5;
    return (uint16_t)(tr << 11 | tg << 5 | tb);
}

void card_text(uint16_t *card, const uint16_t *mask, int stride, int x0, int x1, int m0, int m1, int y0,
               int copy, uint32_t rgb)
{
    int x, m, fr = (int)(rgb >> 19 & 31), fg = (int)(rgb >> 10 & 63), fb = (int)(rgb >> 3 & 31);
    if (x0 < 1)
        x0 = 1;
    if (x1 > CARD_SIDE - 1)
        x1 = CARD_SIDE - 1;
    if (y0 < 0) {
        m0 -= y0;
        y0 = 0;
    }
    if (m1 - m0 > CARD_SIDE - 1 - y0)
        m1 = m0 + CARD_SIDE - 1 - y0;
    for (x = x0; x < x1; x++) {
        uint16_t *col = card + x * CARD_SIDE + y0 - m0;
        const uint16_t *src = mask + x;
        for (m = m0; m < m1; m++) {
            uint16_t px = src[m * stride];
            if (copy)
                col[m] = px;
            else if (px != WHITE)
                col[m] = over(col[m], px, fr, fg, fb);
        }
    }
}

void card_select(uint16_t *card, int slot, uint16_t *saved)
{
    uint16_t hl[CARD_ROW][4];
    int x, y, y0, y1;
    if (!slot_rows(slot, &y0, &y1))
        return;
    highlight(hl, y0);
    for (x = 1; x < CARD_SIDE - 1; x++) {
        uint16_t *col = card + x * CARD_SIDE, *keep = saved + x * CARD_ROW;
        for (y = y0; y < y1; y++) {
            uint16_t px = col[y];
            keep[y - y0] = px;
            col[y] = px == WHITE ? hl[y - y0][x & 3] : over(hl[y - y0][x & 3], px, 31, 63, 31);
        }
    }
}

void card_unselect(uint16_t *card, int slot, const uint16_t *saved)
{
    int x, y, y0, y1;
    if (!slot_rows(slot, &y0, &y1))
        return;
    for (x = 1; x < CARD_SIDE - 1; x++)
        for (y = y0; y < y1; y++)
            card[x * CARD_SIDE + y] = saved[x * CARD_ROW + y - y0];
}

void card_shift(uint16_t *card, int n)
{
    int x, y, rows = CARD_SIDE - 1 - CARD_LIST, d = (n < 0 ? -n : n) * CARD_ROW;
    if (!n)
        return;
    if (d > rows)
        d = rows;
    for (x = 1; x < CARD_SIDE - 1; x++) {
        uint16_t *col = card + x * CARD_SIDE + CARD_LIST;
        if (n > 0)
            for (y = 0; y < rows - d; y++)
                col[y] = col[y + d];
        else
            for (y = rows - 1; y >= d; y--)
                col[y] = col[y - d];
    }
}

void card_to_screen(const uint16_t *card, uint16_t *fb, int y0, int y1)
{
    static uint32_t strip[(CF_H - CARD_Y) * 4];    /* 8 pixels a row */
    int g, c, r, n;
    if (y0 < CARD_Y)
        y0 = CARD_Y;
    if (y1 > CF_H)
        y1 = CF_H;
    if (y1 > CARD_Y + CARD_SIDE)
        y1 = CARD_Y + CARD_SIDE;
    n = y1 - y0;
    if (n <= 0)
        return;
    for (g = 0; g < CARD_SIDE; g += 8) {
        uint16_t *s = (uint16_t *)(void *)strip;
        uint32_t *d = (uint32_t *)(void *)(fb + y0 * CF_W + CARD_X + g);
        for (c = 0; c < 8; c++) {
            const uint16_t *col = card + (g + c) * CARD_SIDE + (y0 - CARD_Y);
            for (r = 0; r < n; r++)
                s[r * 8 + c] = col[r];
        }
        for (r = 0; r < n; r++, d += CF_W / 2) {
            const uint32_t *w = strip + r * 4;
            d[0] = w[0];
            d[1] = w[1];
            d[2] = w[2];
            d[3] = w[3];
        }
    }
}
