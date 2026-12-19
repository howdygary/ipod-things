/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of Cover Flow's flip card (cfcard.c with cfdraw.c): the turn's ease and key frames (the cover at
 * the start, its right edge forward at a quarter, edge on at the half, the card's back from three quarters,
 * the flat card 1:1 at its place at the end), the order of an album's songs, the list's scroll, the lengths,
 * and the card's pictures: its ground, text copied or laid over by its coverage, the highlight on a row and
 * off again, rows moved, and the flat card on the screen. With an output folder as its argument it writes the
 * turn's key frames there as PPMs (coverflow.test.mjs makes PNGs of them). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfcard.h"

#define GUARD 4096
#define TITLE 0x1234u

static uint16_t fb_mem[GUARD + CF_W * CF_H + GUARD], *const fb = fb_mem + GUARD;
static uint16_t cover[CF_TEX * CF_COL], card[CARD_SIDE * CARD_SIDE], saved[CARD_ROW * CARD_SIDE];
static const char *out_dir;

static uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

static void guards_set(void)
{
    for (int i = 0; i < GUARD; i++)
        fb_mem[i] = fb_mem[GUARD + CF_W * CF_H + i] = 0xa5a5;
    for (int i = 0; i < CF_W * CF_TOP; i++)
        fb[i] = TITLE;
    for (int i = CF_TOP * CF_W; i < CF_W * CF_H; i++)
        fb[i] = CF_BG;
}

static void guards_check(void)
{
    for (int i = 0; i < GUARD; i++)
        assert(fb_mem[i] == 0xa5a5 && fb_mem[GUARD + CF_W * CF_H + i] == 0xa5a5);
    for (int i = 0; i < CF_W * CF_TOP; i++)
        assert(fb[i] == TITLE);
}

static void save(const char *name)
{
    char path[1024];
    FILE *f;
    if (!out_dir)
        return;
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", CF_W, CF_H);
    for (int i = 0; i < CF_W * CF_H; i++) {
        uint16_t c = fb[i] == TITLE ? rgb(214, 219, 222) : fb[i];
        unsigned char px[3] = { (unsigned char)((c >> 11) * 255 / 31), (unsigned char)(((c >> 5) & 63) * 255 / 63),
                                (unsigned char)((c & 31) * 255 / 31) };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

/* a cover: red on its left half, green on its right, a reflection under it */
static void paint_cover(void)
{
    for (int u = 0; u < CF_TEX; u++)
        for (int v = 0; v < CF_TEX; v++)
            cover[u * CF_COL + v] = u < CF_TEX / 2 ? rgb(200, 40, 40) : rgb(40, 160, 40);
    cf_reflect(cover);
}

/* a mask of black-on-white "text": bars in columns [x0, x1) of rows 4-15 of a 32-row surface, grey edges */
static uint16_t mask[32 * CARD_SIDE];
static void paint_mask(int x0, int x1)
{
    for (int i = 0; i < 32 * CARD_SIDE; i++)
        mask[i] = 0xffff;
    for (int y = 4; y < 16; y++)
        for (int x = x0; x < x1; x++)
            mask[y * CARD_SIDE + x] = (x == x0 || y == 4) ? rgb(128, 128, 128) : 0;
}

static void test_ease(void)
{
    assert(card_ease(0) == 0 && card_ease(CF_ONE) == CF_ONE && card_ease(-5) == 0 && card_ease(CF_ONE + 9) == CF_ONE);
    assert(card_ease(CF_ONE / 2) == CF_ONE / 2);
    for (int32_t p = 1, last = 0; p <= CF_ONE; p += 97) {
        int32_t e = card_ease(p);
        assert(e >= last);
        last = e;
        /* symmetric: the turn back is the turn played backwards */
        assert(abs(e + card_ease(CF_ONE - p) - CF_ONE) <= 1);
    }
}

/* The turn's key frames from the middle cover at rest. */
static void test_turn(void)
{
    cf_pose from = cf_slot(0), p;
    int32_t lift;
    int top, bottom, flat_top = 0;
    static const struct { const char *name; int32_t e; } keys[] = {
        { "turn-0-start", 0 }, { "turn-1-quarter", CF_ONE / 4 }, { "turn-2-half", CF_ONE / 2 },
        { "turn-3-three-quarters", 3 * CF_ONE / 4 }, { "turn-4-end", CF_ONE } };
    paint_cover();
    card_ground(card);
    for (int s = 0; s < CARD_SLOTS; s++)
        card_row_ground(card, s, s == 1);
    /* the card's left quarter dark, so that its side can be told */
    for (int x = 1; x < 64; x++)
        for (int y = CARD_LIST; y < CARD_SIDE - 1; y++)
            card[x * CARD_SIDE + y] = rgb(60, 60, 60);
    card_pose(&from, 0, &p, &lift);
    assert(p.x == from.x && p.z == from.z && p.yaw == 0 && lift == 0);
    card_pose(&from, CF_ONE, &p, &lift);
    assert(p.x == 0 && p.z == CARD_Z && p.yaw == 2 * CF_QUARTER);
    assert(abs(lift + 1857 * CF_ONE / 100) < CF_ONE / 50);      /* -18.57 units */
    for (unsigned k = 0; k < sizeof keys / sizeof keys[0]; k++) {
        int shown, mtop, mbottom, back = keys[k].e > CF_ONE / 2;
        guards_set();
        card_pose(&from, keys[k].e, &p, &lift);
        /* the rows measured are the rows drawn */
        shown = cf_draw_quad(0, CF_TOP, CF_H, back ? card : cover, back ? CARD_SIDE : CF_TEX, back ? 0 : CF_TEX / 2,
                             back ? CARD_SIDE : CF_COL, &p, lift, &mtop, &mbottom);
        assert(shown == cf_draw_quad(fb, CF_TOP, CF_H, back ? card : cover, back ? CARD_SIDE : CF_TEX,
                                     back ? 0 : CF_TEX / 2, back ? CARD_SIDE : CF_COL, &p, lift, &top, &bottom));
        guards_check();
        assert(!shown || (top == mtop && bottom == mbottom));
        save(keys[k].name);
        if (k == 0)                        /* the cover at rest with its reflection */
            assert(shown && top == 40 && bottom == 232 && fb[100 * CF_W + 100] == rgb(200, 40, 40));
        if (k == 1) {
            /* a quarter of the way: its right edge nearer the eye than its left, so taller; still the cover */
            int left = CF_W, right = -1, hl = 0, hr = 0;
            for (int x = 0; x < CF_W; x++)
                for (int y = CF_TOP; y < CF_H; y++)
                    if (fb[y * CF_W + x] != CF_BG) {
                        left = x < left ? x : left;
                        right = x > right ? x : right;
                    }
            for (int y = CF_TOP; y < CF_H; y++) {
                hl += fb[y * CF_W + left] == rgb(200, 40, 40);
                hr += fb[y * CF_W + right] == rgb(40, 160, 40);
            }
            assert(shown && hl > 0 && hr > hl);
        }
        if (k == 2)                        /* edge on */
            assert(!shown);
        if (k == 3) {
            /* the card's back: its left (dark) on the left, nearer the eye than its right */
            int left = CF_W, right = -1, hl = 0, hr = 0;
            for (int x = 0; x < CF_W; x++)
                for (int y = CF_TOP; y < CF_H; y++)
                    if (fb[y * CF_W + x] != CF_BG) {
                        left = x < left ? x : left;
                        right = x > right ? x : right;
                    }
            for (int y = CF_TOP; y < CF_H; y++) {
                hl += fb[y * CF_W + left] != CF_BG;
                hr += fb[y * CF_W + right] != CF_BG;
            }
            assert(shown && hl > hr && fb[(top + bottom) / 2 * CF_W + left + 2] == rgb(60, 60, 60));
        }
        if (k == 4) {
            /* flat at its place, 1:1: the same pixels as the flat card's copy */
            static uint16_t quad[CF_W * CF_H];
            assert(shown && top == CARD_Y && bottom == CF_H);
            flat_top = top;
            memcpy(quad, fb, sizeof quad);
            guards_set();
            card_to_screen(card, fb, CF_TOP, CF_H);
            guards_check();
            for (int y = CF_TOP; y < CF_H; y++)
                for (int x = 0; x < CF_W; x++) {
                    int in = x >= CARD_X && x < CARD_X + CARD_SIDE && y >= CARD_Y;
                    assert(fb[y * CF_W + x] == (in ? card[(x - CARD_X) * CARD_SIDE + y - CARD_Y] : CF_BG));
                    assert(quad[y * CF_W + x] == fb[y * CF_W + x]);
                }
        }
    }
    assert(flat_top == CARD_Y);
    /* from a cover still on its way (off the middle, turned): the same end */
    from.x = 9 * CF_ONE;
    from.z = 60 * CF_ONE;
    from.yaw = CF_QUARTER / 5;
    card_pose(&from, CF_ONE, &p, &lift);
    assert(p.x == 0 && p.z == CARD_Z && p.yaw == 2 * CF_QUARTER && abs(lift + 1857 * CF_ONE / 100) < CF_ONE / 50);
}

static void test_order(void)
{
    static const uint16_t a[] = { 'b', 'e', 't', 'a' }, A[] = { 'B', 'E', 'T', 'A' }, b[] = { 'a', 'l', 'p', 'h', 'a' },
                          e[] = { 0xc9, 't', 0xe9 }, ee[] = { 0xe9, 't', 0xe9 }, z[] = { 'z' };
    card_key k[] = {
        { (void *)1, a, 4, 1, 3, 0 },      /* disc 1, track 3 */
        { (void *)2, b, 5, 2, 1, 1 },      /* disc 2, track 1 */
        { (void *)3, z, 1, 1, 1, 2 },      /* disc 1, track 1 */
        { (void *)4, A, 4, 1, 2, 3 },      /* disc 1, track 2: BETA */
        { (void *)5, b, 5, 1, 2, 4 },      /* disc 1, track 2: alpha, before BETA */
        { (void *)6, a, 4, 1, 2, 5 },      /* disc 1, track 2: beta, the same as BETA: database order */
        { (void *)7, e, 3, 0, 0, 6 },      /* no disc, no number: first */
        { (void *)8, ee, 3, 0, 0, 7 },     /* the same title without case */
    };
    static const int want[] = { 7, 8, 3, 5, 4, 6, 1, 2 };
    card_sort(k, 8);
    for (int i = 0; i < 8; i++)
        assert((int)(intptr_t)k[i].track == want[i]);
    /* many: sorted, and stable by the database's order */
    {
        static card_key many[1000];
        static const uint16_t t[] = { 'x' };
        for (int i = 0; i < 1000; i++)
            many[i] = (card_key){ (void *)(intptr_t)i, t, 1, 0, (uint16_t)((i * 7919) % 37), i };
        card_sort(many, 1000);
        for (int i = 1; i < 1000; i++)
            assert(card_compare(&many[i - 1], &many[i]) < 0);
    }
}

static void test_scroll(void)
{
    assert(card_scroll(0, 0, 3) == 0 && card_scroll(2, 0, 3) == 0);
    assert(card_scroll(6, 0, 20) == 0 && card_scroll(7, 0, 20) == 1 && card_scroll(12, 1, 20) == 6);
    assert(card_scroll(5, 6, 20) == 5 && card_scroll(19, 0, 20) == 13 && card_scroll(0, 13, 20) == 0);
    assert(card_scroll(9, 0, 10) == 3 && card_scroll(3, 9, 10) == 3);   /* never past a full last page */
}

static void test_lengths(void)
{
    char s[16];
    assert(card_length_text(0, s) == 4 && !strcmp(s, "0:00"));
    assert(card_length_text(30040, s) == 4 && !strcmp(s, "0:30"));
    assert(card_length_text(29999, s) && !strcmp(s, "0:29"));
    assert(card_length_text(61000, s) && !strcmp(s, "1:01"));
    assert(card_length_text(3599999, s) && !strcmp(s, "59:59"));
    assert(card_length_text(3600000, s) == 7 && !strcmp(s, "1:00:00"));
    assert(card_length_text(36125000, s) && !strcmp(s, "10:02:05"));
}

static void test_pictures(void)
{
    uint16_t white = 0xffff, hl_line = card_rgb565(CARD_HL_LINE);
    card_ground(card);
    /* the edge, the head's gradient (light at its top, dark at its foot), the rule, white rows */
    assert(card[0] == card_rgb565(CARD_EDGE) && card[255 * CARD_SIDE + 100] == card_rgb565(CARD_EDGE));
    assert(card[100 * CARD_SIDE] == card_rgb565(CARD_EDGE_TOP) &&
           card[100 * CARD_SIDE + 255] == card_rgb565(CARD_EDGE));
    assert((card[100 * CARD_SIDE + 1] & 31) > (card[100 * CARD_SIDE + 42] & 31) - 2);
    assert(((card[100 * CARD_SIDE + 1] >> 5) & 63) > ((card[100 * CARD_SIDE + 42] >> 5) & 63) + 10);
    assert(card[100 * CARD_SIDE + 43] == card_rgb565(CARD_RULE_RGB) &&
           card[100 * CARD_SIDE + 44] == card_rgb565(CARD_RULE_RGB));
    assert(card[100 * CARD_SIDE + CARD_LIST] == white && card[100 * CARD_SIDE + 254] == white);
    /* a row's text copied: Apple's pixels as they are */
    paint_mask(CARD_TEXT_X0, 80);
    card_text(card, mask, CARD_SIDE, 1, CARD_SIDE - 1, 0, CARD_ROW, CARD_LIST + CARD_ROW, 1, 0);
    assert(card[20 * CARD_SIDE + CARD_LIST + CARD_ROW + 8] == 0 &&
           card[100 * CARD_SIDE + CARD_LIST + CARD_ROW + 8] == white);
    assert(card[CARD_TEXT_X0 * CARD_SIDE + CARD_LIST + CARD_ROW + 8] == rgb(128, 128, 128));
    /* highlighted: the line, then the gradient, the text white; and back, exactly */
    {
        static uint16_t before[CARD_SIDE * CARD_SIDE];
        memcpy(before, card, sizeof before);
        card_select(card, 1, saved);
        int y0 = CARD_LIST + CARD_ROW;
        assert(card[100 * CARD_SIDE + y0] == hl_line && card[100 * CARD_SIDE + y0 + 8] != white);
        assert(card[20 * CARD_SIDE + y0 + 8] == white);                       /* black text turns white */
        uint16_t half = card[CARD_TEXT_X0 * CARD_SIDE + y0 + 8];              /* half coverage: between */
        assert(half != white && (half >> 11) > (card[100 * CARD_SIDE + y0 + 8] >> 11));
        assert(card[0 * CARD_SIDE + y0 + 8] == card_rgb565(CARD_EDGE));       /* the edge stays */
        card_unselect(card, 1, saved);
        assert(!memcmp(before, card, sizeof before));
        /* the same highlight from a plain row as card_row_ground draws */
        card_row_ground(card, 3, 0);
        card_select(card, 3, saved);
        memcpy(before, card, sizeof before);
        card_row_ground(card, 3, 1);
        assert(!memcmp(before, card, sizeof before));
    }
    /* text over the head's gradient in white: the gradient where it is clear */
    {
        uint16_t g = card[100 * CARD_SIDE + 10];
        paint_mask(30, 60);
        card_text(card, mask, CARD_SIDE, 1, CARD_SIDE - 1, 0, 20, 2, 0, 0xffffff);
        assert(card[100 * CARD_SIDE + 10] == g && card[40 * CARD_SIDE + 2 + 8] == white);
    }
    /* rows moved up and down by a song row; the foot's edge stays */
    {
        for (int x = 1; x < CARD_SIDE - 1; x++)
            for (int y = CARD_LIST; y < CARD_SIDE - 1; y++)
                card[x * CARD_SIDE + y] = (uint16_t)(y * 3 + x);
        card_shift(card, 1);
        assert(card[7 * CARD_SIDE + CARD_LIST] == (uint16_t)((CARD_LIST + CARD_ROW) * 3 + 7));
        assert(card[7 * CARD_SIDE + 254 - CARD_ROW] == (uint16_t)(254 * 3 + 7));
        assert(card[7 * CARD_SIDE + 255] == card_rgb565(CARD_EDGE));
        card_shift(card, -2);
        assert(card[7 * CARD_SIDE + CARD_LIST + 2 * CARD_ROW] == (uint16_t)((CARD_LIST + CARD_ROW) * 3 + 7));
        assert(card[7 * CARD_SIDE + 255] == card_rgb565(CARD_EDGE));
    }
    /* the flat card's rows on the screen: only rows asked, only the card's columns */
    {
        guards_set();
        card_to_screen(card, fb, 72, 96);
        guards_check();
        for (int y = CF_TOP; y < CF_H; y++)
            for (int x = 0; x < CF_W; x++) {
                int in = x >= CARD_X && x < CARD_X + CARD_SIDE && y >= 72 && y < 96;
                assert(fb[y * CF_W + x] == (in ? card[(x - CARD_X) * CARD_SIDE + y - CARD_Y] : CF_BG));
            }
        card_to_screen(card, fb, 0, 400);                                     /* clipped to the card and screen */
        guards_check();
    }
}

int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : 0;
    test_ease();
    test_turn();
    test_order();
    test_scroll();
    test_lengths();
    test_pictures();
    puts("cfcard: all tests passed");
    return 0;
}
