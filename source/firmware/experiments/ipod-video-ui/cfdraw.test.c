/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of Cover Flow's drawing and motion (cfdraw.c): frames of synthetic covers at rest, on the way,
 * at both ends of the list, with an album without art and a cover still loading, and the invariants: nothing
 * written outside the frame or into Apple's title bar, the middle cover pixel for pixel at rest, mirror
 * symmetry at rest, the nearest cover in front in every column (against a floating-point ray cast), the
 * ease and a scroll's continuity. With an output folder as its argument it writes each frame there as a PPM
 * (cfdraw.test.mjs makes PNGs of them). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfdraw.h"

#define ALBUMS 12
#define GUARD  4096
#define TITLE  0x1234u

static uint16_t tex[ALBUMS][CF_TEX * CF_COL], note[CF_TEX * CF_COL], blank[CF_COL];
static uint16_t fb_mem[GUARD + CF_W * CF_H + GUARD], strip_mem[GUARD + 8 * CF_H + GUARD];
static uint16_t *const fb = fb_mem + GUARD, *const strip = strip_mem + GUARD;
static cf_frame frame;
static uint8_t text_alpha[2][CF_TEXT_ROWS * CF_W];
static const char *out_dir;

static uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

/* Album i: its own hue, stripes, a dark frame and (unless symmetric) a white mark at its top left. */
static void paint(uint16_t *t, int i, int symmetric)
{
    static const int hue[ALBUMS][3] = { { 200, 60, 60 }, { 60, 160, 70 }, { 60, 90, 200 }, { 210, 170, 40 },
        { 150, 60, 190 }, { 40, 170, 170 }, { 230, 120, 60 }, { 120, 120, 120 }, { 90, 200, 120 },
        { 200, 80, 150 }, { 100, 60, 40 }, { 30, 60, 110 } };
    for (int u = 0; u < CF_TEX; u++)
        for (int v = 0; v < CF_TEX; v++) {
            int su = symmetric ? (u < CF_TEX / 2 ? u : CF_TEX - 1 - u) : u;
            int k = ((su + v) / 12) & 1 ? 100 : 70, edge = su < 4 || v < 4 || v >= CF_TEX - 4 || (!symmetric && u >= CF_TEX - 4);
            uint16_t c = rgb(hue[i][0] * k / 100, hue[i][1] * k / 100, hue[i][2] * k / 100);
            if (edge)
                c = rgb(20, 20, 20);
            else if (!symmetric && u < 28 && v < 28)
                c = 0xffff;
            t[u * CF_COL + v] = c;
        }
    cf_reflect(t);
}

static void guards_set(void)
{
    for (int i = 0; i < GUARD; i++) {
        fb_mem[i] = fb_mem[GUARD + CF_W * CF_H + i] = 0xa5a5;
        strip_mem[i] = strip_mem[GUARD + 8 * CF_H + i] = 0x5a5a;
    }
    for (int i = 0; i < CF_W * CF_TOP; i++)
        fb[i] = TITLE;
}

static void guards_check(void)
{
    for (int i = 0; i < GUARD; i++) {
        assert(fb_mem[i] == 0xa5a5 && fb_mem[GUARD + CF_W * CF_H + i] == 0xa5a5);
        assert(strip_mem[i] == 0x5a5a && strip_mem[GUARD + 8 * CF_H + i] == 0x5a5a);
    }
    for (int i = 0; i < CF_W * CF_TOP; i++)
        assert(fb[i] == TITLE);
}

/* The frame of motion m now, every album's texture from `textures` (NULL: the note tile). */
static void draw(const cf_motion *m, const uint16_t *const *textures, int with_text)
{
    int first, last;
    cf_band(m, &first, &last);
    cf_frame_begin(&frame);
    frame.fb = fb;
    frame.strip = strip;
    memset(frame.text, 0, sizeof frame.text);
    for (int a = first; a <= last; a++) {
        cf_pose p = cf_pose_of(m, a);
        if (p.x >= CF_BAND * CF_ONE || p.x <= -CF_BAND * CF_ONE)
            continue;
        cf_frame_add(&frame, textures[a] ? textures[a] : note, textures[a] == blank ? 0 : CF_COL, &p);
    }
    cf_frame_finish(&frame);
    if (with_text) {
        /* bars where the album (bold, black) and the artist (grey) lines go: baselines 203 and 221 */
        for (int l = 0; l < 2; l++) {
            memset(text_alpha[l], 0, sizeof text_alpha[l]);
            for (int y = 4; y < 16; y++)
                for (int x = 0; x < (l ? 90 : 120); x++)
                    if ((x % 9) < 7 || y > 13)
                        text_alpha[l][y * CF_W + x] = (y == 4 || x % 9 == 0) ? 128 : 255;
            int x0 = (CF_W - (l ? 90 : 120)) / 2, x1 = x0 + (l ? 90 : 120);
            for (int y = 0; y < CF_TEXT_ROWS; y++) {
                memmove(text_alpha[l] + y * CF_W + x0, text_alpha[l] + y * CF_W, (size_t)(x1 - x0));
                memset(text_alpha[l] + y * CF_W, 0, (size_t)x0);
            }
            frame.text[l] = (cf_text){ text_alpha[l], l ? 205 : 187, x0, x1, l ? rgb(0x50, 0x50, 0x50) : 0 };
        }
    }
    cf_frame_draw(&frame, CF_TOP, CF_H);
    guards_check();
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

/* ---- a floating-point model of the same scene: the nearest cover at a column's horizon row ---- */
static int reference_album(const cf_motion *m, int column)
{
    double q = (column + 0.5 - 160) / 160.0, best = 1e9;
    int first, last, who = -1;
    cf_band(m, &first, &last);
    for (int a = first; a <= last; a++) {
        cf_pose p = cf_pose_of(m, a);
        if (fabs(p.x / 65536.0) >= CF_BAND)
            continue;
        double X = p.x / 65536.0, Z = p.z / 65536.0, th = p.yaw / 65536.0 * M_PI / 2;
        double den = cos(th) + q * sin(th);
        if (den <= 1e-6)
            continue;
        double s = (q * (CF_EYE - Z) - X) / den, d = CF_EYE - Z - s * sin(th);
        if (s < -35 || s >= 35 || d <= 0)
            continue;
        if (d < best) {
            best = d;
            who = a;
        }
    }
    return who;
}

static int album_at(uint16_t c, const uint16_t *const *textures)
{
    for (int a = 0; a < ALBUMS; a++)
        if (textures[a] && textures[a][0] == c)
            return a;
    return -1;
}

static void test_ease_and_scroll(void)
{
    cf_motion m;
    int32_t last = -1;
    assert(cf_ease_at(0) == 0 && cf_ease_at(CF_EASE_US) == CF_ONE && cf_ease_at(5 * CF_EASE_US) == CF_ONE);
    for (uint32_t us = 0; us <= CF_EASE_US; us += 1000) {
        int32_t e = cf_ease_at(us);
        double want = 1 - pow(1 - us / 1e6, 5);
        assert(e >= last && fabs(e / 65536.0 - want) < 0.002);
        last = e;
    }
    /* half way in 0.129 s, 97% at 0.5 s: the classic's quick start and long settle */
    assert(cf_ease_at(129500) > CF_ONE / 2 - 600 && cf_ease_at(129500) < CF_ONE / 2 + 600);

    cf_rest(&m, ALBUMS, 5);
    assert(m.first == 2 && m.n == 7);
    for (int a = 0; a < ALBUMS; a++) {
        cf_pose p = cf_pose_of(&m, a), s = cf_slot(a - 5);
        assert(p.x == s.x && p.z == s.z && p.yaw == s.yaw);
    }
    assert(cf_slot(0).z == CF_MIDDLE_Z && cf_slot(1).x == 55 * CF_ONE && cf_slot(-3).x == -85 * CF_ONE);
    assert(cf_slot(2).yaw == CF_QUARTER && cf_slot(-2).yaw == -CF_QUARTER && cf_slot(1).z == 40 * CF_ONE);

    /* a scroll on the way: every cover starts again from where it is (no jump) */
    cf_scroll(&m, 6, 1000000);
    cf_update(&m, 1150000);
    cf_pose before[ALBUMS];
    for (int a = 0; a < ALBUMS; a++)
        before[a] = cf_pose_of(&m, a);
    cf_scroll(&m, 9, 1150000);
    for (int a = m.first; a < m.first + m.n; a++) {
        cf_pose p = cf_pose_of(&m, a);
        assert(abs(p.x - before[a].x) <= 2 && abs(p.z - before[a].z) <= 2 && abs(p.yaw - before[a].yaw) <= 2);
    }
    /* the ends: no further */
    assert(cf_scroll(&m, 40, 1200000) == ALBUMS - 1 && cf_scroll(&m, -3, 1300000) == 0);
    /* it settles, at rest at its centre */
    for (uint32_t t = 1300000; t < 2400000; t += 16000)
        cf_update(&m, t);
    assert(m.ease == CF_ONE && m.centre == 0 && m.first == 0 && m.n == 4);
    /* the order of the covers along x never changes, 15 units apart at least */
    cf_rest(&m, ALBUMS, 2);
    cf_scroll(&m, 9, 0);
    for (uint32_t t = 0; t < 900000; t += 20000) {
        cf_update(&m, t);
        for (int a = 1; a < ALBUMS; a++)
            assert(cf_pose_of(&m, a).x - cf_pose_of(&m, a - 1).x >= 15 * CF_ONE - 64);
    }
}

static void test_frames(void)
{
    const uint16_t *textures[ALBUMS], *sym[ALBUMS];
    static uint16_t symmetric[ALBUMS][CF_TEX * CF_COL];
    cf_motion m;
    char name[64];

    for (int a = 0; a < ALBUMS; a++) {
        paint(tex[a], a, 0);
        paint(symmetric[a], a, 1);
        textures[a] = tex[a];
    }
    for (int a = 0; a < ALBUMS; a++)       /* the same cover k albums either side of album 5 */
        sym[a] = symmetric[a > 5 ? a - 5 : 5 - a];
    cf_paint_note(note);
    cf_paint_blank(blank);
    guards_set();

    /* at rest: three walls a side, the middle cover texel for texel at x 96-223, rows 40-167 */
    cf_rest(&m, ALBUMS, 5);
    draw(&m, textures, 1);
    save("rest");
    for (int u = 0; u < CF_TEX; u++)
        for (int v = 0; v < CF_TEX; v++) {
            uint16_t got = fb[(40 + v) * CF_W + 96 + u], want = tex[5][u * CF_COL + v];
            int y = 40 + v, x = 96 + u, text = (y >= 187 && y < 225 && x >= 100 && x < 220);
            assert(text || got == want);
        }
    assert(fb[39 * CF_W + 160] == CF_BG);
    /* its reflection: half way to white at its foot, white at 232 */
    {
        uint16_t foot = fb[168 * CF_W + 120], src = tex[5][24 * CF_COL + 127];
        assert(foot == cf_fade_white(src, 127) && foot == tex[5][24 * CF_COL + CF_TEX]);
        assert(fb[232 * CF_W + 160] == CF_BG && fb[180 * CF_W + 160] != CF_BG);
    }
    /* three walls on each side, the outermost reaching the screen's edges */
    assert(fb[110 * CF_W + 2] != CF_BG && fb[110 * CF_W + 317] != CF_BG);
    assert(frame.y0 == 37 && frame.y1 >= 233 && frame.y1 <= 236);

    /* mirror symmetry at rest (symmetric textures) */
    cf_rest(&m, ALBUMS, 5);
    draw(&m, sym, 0);
    save("rest-symmetric");
    {
        int differ = 0;
        for (int y = CF_TOP; y < CF_H; y++)
            for (int x = 0; x < CF_W / 2; x++)
                differ += fb[y * CF_W + x] != fb[y * CF_W + CF_W - 1 - x];
        printf("rest: %d of %d pixels differ from their mirror image\n", differ, CF_W * (CF_H - CF_TOP) / 2);
        assert(differ * 200 < CF_W * (CF_H - CF_TOP) / 2);
    }

    /* on the way: one album on, then six (a fast turn), against the ray cast (flat covers of their own colours) */
    static const struct { int to; uint32_t us; } steps[] = { { 6, 40000 }, { 6, 100000 }, { 6, 180000 }, { 6, 300000 },
        { 11, 60000 }, { 11, 150000 }, { 11, 330000 } };
    static uint16_t flat[ALBUMS][CF_TEX * CF_COL];
    const uint16_t *flats[ALBUMS];
    for (int a = 0; a < ALBUMS; a++) {
        for (int i = 0; i < CF_TEX * CF_COL; i++)
            flat[a][i] = rgb(20 * a + 10, 255 - 20 * a, (a * 97) & 255);
        flats[a] = flat[a];
    }
    for (unsigned s = 0; s < sizeof steps / sizeof steps[0]; s++) {
        int bad = 0, edges = 0;
        cf_rest(&m, ALBUMS, 5);
        cf_scroll(&m, steps[s].to, 1000);
        cf_update(&m, 1000 + steps[s].us);
        draw(&m, textures, 0);
        snprintf(name, sizeof name, "move-%dto%d-%03ums", 5, steps[s].to, steps[s].us / 1000);
        save(name);
        draw(&m, flats, 0);
        for (int x = 0; x < CF_W; x++) {
            int want = reference_album(&m, x), got = album_at(fb[CF_HORIZON * CF_W + x], flats);
            int near_edge = reference_album(&m, x > 0 ? x - 1 : x) != want || reference_album(&m, x < CF_W - 1 ? x + 1 : x) != want;
            if (want != got) {
                if (near_edge)
                    edges++;
                else
                    bad++;
            }
        }
        printf("%s: %d columns differ from the ray cast (%d at a cover's edge)\n", name, bad + edges, edges);
        assert(bad == 0 && edges <= 4);
    }

    /* the ends of the list: nothing beyond them */
    cf_rest(&m, ALBUMS, 0);
    draw(&m, textures, 1);
    save("end-first");
    for (int y = 40; y < 160; y++)
        for (int x = 0; x < 96; x++)
            assert(fb[y * CF_W + x] == CF_BG);
    cf_rest(&m, ALBUMS, ALBUMS - 1);
    draw(&m, textures, 1);
    save("end-last");
    for (int y = 40; y < 160; y++)
        for (int x = 224; x < CF_W; x++)
            assert(fb[y * CF_W + x] == CF_BG);

    /* an album without art in the middle, a cover still loading beside it */
    textures[5] = NULL;
    textures[6] = blank;
    cf_rest(&m, ALBUMS, 5);
    draw(&m, textures, 1);
    save("missing-art");
    assert(fb[(40 + 5) * CF_W + 96 + 5] == note[5 * CF_COL + 5] && note[5 * CF_COL + 5] != note[5 * CF_COL + 120]);

    /* the frame's rows: only those the covers fill change */
    cf_rest(&m, 1, 0);
    textures[0] = tex[0];
    draw(&m, textures, 0);
    save("one-album");
    assert(frame.y0 == 40 && frame.y1 == 232);
}

/* the flip card's square: face on at rest it is the middle cover exactly; turned a half, its back's texture
 * shows the right way round, 256 px wide from row 27; on the way it stays in the frame */
static void test_quad(void)
{
    static uint16_t card[256 * 256];
    cf_pose p = cf_slot(0);
    int top, bottom;
    for (int u = 0; u < 256; u++)
        for (int v = 0; v < 256; v++)
            card[u * 256 + v] = u < 128 ? rgb(200, 40, 40) : rgb(40, 40, 200);
    guards_set();
    for (int i = CF_TOP * CF_W; i < CF_W * CF_H; i++)
        fb[i] = 0xffff;
    assert(cf_draw_quad(fb, CF_TOP, CF_H, tex[5], CF_TEX, 0, CF_COL, &p, 0, &top, &bottom) && top == 40 && bottom == 168);
    for (int u = 0; u < CF_TEX; u++)
        for (int v = 0; v < CF_TEX; v++)
            assert(fb[(40 + v) * CF_W + 96 + u] == tex[5][u * CF_COL + v]);
    guards_check();
    /* with its reflection, at rest: the middle cover as a frame of it alone draws it, pixel for pixel; without
     * a framebuffer, the same rows and nothing drawn */
    {
        static uint16_t alone[CF_W * CF_H];
        cf_motion m;
        const uint16_t *only[ALBUMS] = { 0 };
        cf_rest(&m, 1, 0);
        only[0] = tex[5];
        draw(&m, only, 0);
        memcpy(alone, fb, sizeof alone);
        for (int i = CF_TOP * CF_W; i < CF_W * CF_H; i++)
            fb[i] = CF_BG;
        assert(cf_draw_quad(0, CF_TOP, CF_H, tex[5], CF_TEX, CF_TEX / 2, CF_COL, &p, 0, &top, &bottom));
        assert(top == 40 && bottom == 232 && fb[100 * CF_W + 160] == CF_BG);
        assert(cf_draw_quad(fb, CF_TOP, CF_H, tex[5], CF_TEX, CF_TEX / 2, CF_COL, &p, 0, &top, &bottom));
        assert(top == 40 && bottom == 232 && !memcmp(fb + CF_TOP * CF_W, alone + CF_TOP * CF_W, (CF_H - CF_TOP) * CF_W * 2));
        guards_check();
    }
    for (int step = 0; step <= 8; step++) {
        char name[32];
        cf_pose q = { 0, CF_MIDDLE_Z + step * (4375 * CF_ONE / 100 / 8), step * CF_QUARTER / 4 };   /* to z 116.25 */
        for (int i = CF_TOP * CF_W; i < CF_W * CF_H; i++)
            fb[i] = 0xffff;
        /* the card's middle from the cover's (row 103.5) down to row 155 (top 27): -18.57 units at z 116.25 */
        int drawn = cf_draw_quad(fb, CF_TOP, CF_H, card, 256, 0, 256, &q, -step * (1857 * CF_ONE / 100 / 8), &top, &bottom);
        guards_check();
        assert(drawn == (step != 4));      /* edge on at a quarter turn */
        if (step == 8) {                   /* its back, flat: 256 px, the texture's left on the left */
            assert(fb[150 * CF_W + 40] == rgb(200, 40, 40) && fb[150 * CF_W + 280] == rgb(40, 40, 200));
            assert(fb[150 * CF_W + 31] == 0xffff && fb[150 * CF_W + 32] != 0xffff && fb[150 * CF_W + 287] != 0xffff);
            assert(top == 27 && bottom == CF_H && fb[26 * CF_W + 160] == 0xffff && fb[27 * CF_W + 160] != 0xffff);
        }
        snprintf(name, sizeof name, "flip-%d", step);
        save(name);
    }
}

static void test_text(void)
{
    static uint16_t page[CF_W * CF_H];
    static uint8_t alpha[CF_TEXT_ROWS * CF_W];
    int x0, x1;
    for (int i = 0; i < CF_W * CF_H; i++)
        page[i] = 0xffff;
    assert(!cf_text_take(page, 190, alpha, &x0, &x1));
    /* a dark word at x 8-57: taken, moved to the middle */
    for (int y = 195; y < 205; y++)
        for (int x = 8; x < 58; x++)
            page[y * CF_W + x] = x == 8 ? rgb(128, 128, 128) : 0;
    assert(cf_text_take(page, 190, alpha, &x0, &x1));
    assert(x0 == 135 && x1 == 185);
    assert(alpha[5 * CF_W + 135] > 100 && alpha[5 * CF_W + 135] < 160 && alpha[5 * CF_W + 136] == 255);
    assert(alpha[5 * CF_W + 8] == 0 && alpha[4 * CF_W + 140] == 0);
}

/* every channel of a blend within 1 step (and the 6-bit alpha's rounding) of the exact one */
static void test_blends(void)
{
    uint32_t seed = 12345;
    for (int n = 0; n < 20000; n++) {
        seed = seed * 1103515245u + 12345u;
        uint16_t p = (uint16_t)(seed >> 8), q = (uint16_t)(seed >> 15);
        uint32_t a = (seed >> 3) % 257;
        uint16_t f = cf_fade_white(p, a), m = cf_mix(p, q, a);
        static const int shift[3] = { 11, 5, 0 }, max[3] = { 31, 63, 31 };
        for (int c = 0; c < 3; c++) {
            double pc = (p >> shift[c]) & max[c], qc = (q >> shift[c]) & max[c], t = a / 256.0;
            double want_f = max[c] - (max[c] - pc) * t, want_m = pc + (qc - pc) * t;
            double slack = 1 + max[c] * 2.0 / 256;   /* the alpha rounded to a multiple of 4 */
            assert(fabs(((f >> shift[c]) & max[c]) - want_f) <= slack);
            assert(fabs(((m >> shift[c]) & max[c]) - want_m) <= slack);
        }
    }
    assert(cf_fade_white(0x1234, 256) == 0x1234 && cf_fade_white(0x1234, 0) == 0xffff);
    assert(cf_mix(0x1234, 0xabcd, 0) == 0x1234 && cf_mix(0x1234, 0xabcd, 256) == 0xabcd);
}

int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : NULL;
    test_blends();
    test_ease_and_scroll();
    test_frames();
    test_quad();
    test_text();
    puts("cfdraw: all tests passed");
    return 0;
}
