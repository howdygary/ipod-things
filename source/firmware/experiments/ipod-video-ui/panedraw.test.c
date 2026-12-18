/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of the split main menu's pixel work (panedraw.c): no shape writes outside its image, the shadow
 * and the slide-in composition, the 32-bit row copy at every alignment, the ease of the slide, coloured text
 * from a black mask, the cover scale, the gradient's ends and the row-to-preview map. With an output folder
 * as its argument it writes the previews' pictures there as PPMs. Build with Apple's clang:
 *   /usr/bin/clang -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unknown-warning-option panedraw.c panedraw.test.c */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "panedraw.h"

#define W      160
#define H      240
#define STRIDE (W + 8)                          /* a row longer than the image: its end is a guard */
#define GUARD  (4 * STRIDE)
#define MARK   0x1234u

static uint16_t mem[GUARD + STRIDE * H + GUARD];
static const char *out_dir;

static pane_image image(void)
{
    pane_image im = { mem + GUARD, STRIDE, W, H, 0 };
    size_t i;
    for (i = 0; i < sizeof mem / sizeof mem[0]; i++)
        mem[i] = MARK;
    for (i = 0; i < H; i++)
        memset(im.px + i * STRIDE, 0, W * 2);
    return im;
}

/* Every pixel outside the image (rows above and below, the end of each row) still holds the mark. */
static void guards_intact(const char *what)
{
    size_t i;
    for (i = 0; i < sizeof mem / sizeof mem[0]; i++) {
        long at = (long)i - GUARD;
        int inside = at >= 0 && at < STRIDE * H && at % STRIDE < W;
        if (!inside && mem[i] != MARK) {
            fprintf(stderr, "%s wrote outside the image at %ld\n", what, at);
            abort();
        }
    }
}

static void save(const pane_image *im, const char *name)
{
    char path[512];
    FILE *f;
    int x, y;
    if (!out_dir)
        return;
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", im->w, im->h);
    for (y = 0; y < im->h; y++)
        for (x = 0; x < im->w; x++) {
            unsigned c = im->px[y * im->stride + x];
            fputc((int)((c >> 11) * 255 / 31), f);
            fputc((int)((c >> 5 & 63) * 255 / 63), f);
            fputc((int)((c & 31) * 255 / 31), f);
        }
    fclose(f);
}

static void test_shapes_stay_inside(void)
{
    static const uint8_t sizes[] = { 3, 4, 0 };
    int pts[] = { -400, -400, 3000, 200, 200, 5000,              /* a triangle past three edges */
                  2400, 3600, 2800, 3700, 2700, 4200, 2300, 4100 }; /* a quad past the right and bottom edges */
    int line[] = { -320, 1600, 1280, -160, 2880, 1600, 1280, 4000 };
    pane_image im = image();
    pane_circle(&im, 0, 0, 40 * 16, 0xff0000);
    pane_circle(&im, W * 16, H * 16, 30 * 16, 0x00ff00);
    pane_round_rect(&im, -20, 200, 40, 260, 8, 0x0000ff);
    pane_round_rect(&im, 140, -10, 200, 30, 6, 0xffff00);
    pane_polygons(&im, pts, sizes, 0xff00ff);
    pane_polyline(&im, line, 4, 6 * 16, 0x00ffff);
    pane_ray(&im, 0, H * 16, 45, 0, 400 * 16, 32, 0xffffff);
    pane_note_tile(&im, 100, 200, 116);                        /* does not fit: nothing */
    pane_note_tile(&im, 44, 100, 116);
    pane_clock_face(&im, 150, 230, 50);
    pane_clock_hands(&im, 150, 230, 10 * 3600 + 9 * 60 + 13);
    pane_shuffle_sign(&im, 5, 5);
    pane_ipod_icon(&im, 155, 200);
    pane_storage_bar(&im, 150, 234, 500);
    pane_gradient(&im, -10, H + 10, 0x000000, 0xffffff);
    guards_intact("a shape");
}

static void test_copy16(void)
{
    static uint16_t src[64], dst[64], want[64];
    int from, to, n, i;
    for (i = 0; i < 64; i++)
        src[i] = (uint16_t)(0x1000 + i);
    for (from = 0; from < 4; from++)
        for (to = 0; to < 4; to++)
            for (n = 0; n <= 40; n++) {
                for (i = 0; i < 64; i++)
                    dst[i] = want[i] = 0xbeef;
                memcpy(want + to, src + from, (size_t)n * 2);
                pane_copy16(dst + to, src + from, n);
                assert(!memcmp(dst, want, sizeof dst));
            }
}

static void test_compose_and_shadow(void)
{
    static uint16_t img_mem[W * H], out_mem[W * H];
    pane_image img = { img_mem, W, W, H, 0 }, out = { out_mem, W, W, H, 0 };
    uint8_t shade[PANE_SHADOW];
    int x, y, off;
    pane_shade(shade);
    assert(shade[0] == 23 && shade[PANE_SHADOW - 1] == 32);    /* 1 - 0.28 at the list's edge, none at 24 px */
    for (x = 1; x < PANE_SHADOW; x++)
        assert(shade[x] >= shade[x - 1]);
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            img_mem[y * W + x] = (uint16_t)(31 << 11 | (x & 63) << 5 | (y & 31));
    for (off = 0; off <= W; off += 7) {
        for (x = 0; x < W * H; x++)
            out_mem[x] = 0xbeef;
        pane_compose(&out, &img, shade, off, 0, 0, W, H);
        for (y = 0; y < H; y += 13)
            for (x = 0; x < W; x++) {
                unsigned d = out_mem[y * W + x], s;
                if (x < off) {
                    assert(d == 0xbeef);                         /* the preview going out stays */
                    continue;
                }
                s = img_mem[y * W + x - off];
                if (x >= PANE_SHADOW)
                    assert(d == s);
                else
                    assert(d >> 11 == ((s >> 11) * shade[x]) >> 5 && (d & 31) == ((s & 31) * shade[x]) >> 5);
            }
    }
}

static void test_slide(void)
{
    int t, last = W + 1;
    assert(pane_slide_offset(0, 270000, W) == W);
    assert(pane_slide_offset(270000, 270000, W) == 0 && pane_slide_offset(999999, 270000, W) == 0);
    assert(pane_slide_offset(135000, 270000, W) == 5);         /* (1 - 1/2)^5 of 160 */
    for (t = 0; t <= 270000; t += 1000) {
        int off = pane_slide_offset((uint32_t)t, 270000, W);
        assert(off <= last);
        last = off;
    }
}

static void test_text_blend(void)
{
    static uint16_t mask_mem[W * 8], im_mem[W * 8];
    pane_image mask = { mask_mem, W, W, 8, 0 }, im = { im_mem, W, W, 8, 0 };
    int i;
    for (i = 0; i < W * 8; i++) {
        mask_mem[i] = 0xffff;
        im_mem[i] = 0x18e3;                                    /* a dark blue grey */
    }
    mask_mem[2 * W + 10] = 0x0000;                             /* full coverage */
    mask_mem[2 * W + 11] = 0x7bef;                             /* half */
    mask_mem[2 * W + 12] = 0x07ff;                             /* red only, as subpixel text has */
    pane_text_blend(&im, &mask, 0, W, 3, 0xffffff);
    assert(im_mem[5 * W + 10] == 0xffff);
    assert(im_mem[5 * W + 9] == 0x18e3 && im_mem[2 * W + 10] == 0x18e3);
    assert((im_mem[5 * W + 11] >> 11) > 14 && (im_mem[5 * W + 11] >> 11) < 18);
    assert((im_mem[5 * W + 12] >> 11) == 31 && (im_mem[5 * W + 12] & 31) == (0x18e3 & 31));
    pane_text_blend(&im, &mask, 0, W, 6, 0x000000);           /* rows past the image are left out */
    assert(im_mem[7 * W + 10] == 0x18e3);
}

static void test_scale_and_gradient(void)
{
    static uint16_t src[100 * 100];
    pane_image im = image();
    int i, x, y;
    for (i = 0; i < 100 * 100; i++)
        src[i] = (uint16_t)(i * 2654435761u >> 16);
    pane_put_scaled(&im, 30, 40, 100, src, 100, 100, 100);    /* 1:1 is a copy */
    for (y = 0; y < 100; y++)
        for (x = 0; x < 100; x++)
            assert(im.px[(40 + y) * STRIDE + 30 + x] == src[y * 100 + x]);
    for (i = 0; i < 100 * 100; i++)
        src[i] = 0x7bcf;
    pane_put_scaled(&im, 22, 26, 116, src, 100, 100, 100);    /* up, as the Now Playing cover */
    for (y = 0; y < 116; y++)
        for (x = 0; x < 116; x++)
            assert(im.px[(26 + y) * STRIDE + 22 + x] == 0x7bcf);
    pane_put_scaled(&im, 100, 200, 116, src, 100, 100, 100);  /* does not fit: nothing */
    guards_intact("a scale");
    pane_gradient(&im, 0, H, 0xf4f4f6, 0xd4d6da);
    for (x = 0; x < 4; x++) {
        unsigned top = im.px[x], bottom = im.px[(H - 1) * STRIDE + x];
        assert((top >> 11) >= 0xf4 / 8 && (top >> 11) <= 0xf4 / 8 + 1);
        assert((bottom & 31) >= 0xda / 8 && (bottom & 31) <= 0xda / 8 + 1);
    }
}

static void test_rows(void)
{
    assert(pane_preview_of(0x5f7e) == PV_MUSIC);              /* Music */
    assert(pane_preview_of(0x5f80) == PV_MUSIC);              /* Albums */
    assert(pane_preview_of(0x7e61) == PV_MUSIC);              /* a row this map does not know */
    assert(pane_preview_of(0x5f87) == PV_PHOTOS && pane_preview_of(0x5f99) == PV_VIDEOS);
    assert(pane_preview_of(0x5f95) == PV_EXTRAS && pane_preview_of(0x5f84) == PV_EXTRAS);
    assert(pane_preview_of(-124) == PV_SETTINGS && pane_preview_of(0x5f9e) == PV_SHUFFLE);
    assert(pane_preview_of(0x5f7b) == PV_NOW_PLAYING);
}

/* The previews' pictures (without Apple's text), and a slide frame, for a look. */
static void pictures(void)
{
    static uint16_t img_mem[W * H], out_mem[W * H];
    pane_image img = { img_mem, W, W, H, 0 }, out = { out_mem, W, W, H, 0 };
    uint8_t shade[PANE_SHADOW];
    pane_shade(shade);
    pane_gradient(&img, 0, H, 0xf4f4f6, 0xd4d6da);
    pane_empty_icon(&img, W / 2, H * 43 / 100, 1);
    pane_compose(&out, &img, shade, 0, 0, 0, W, H);
    save(&out, "photos");
    pane_gradient(&img, 0, H, 0x3a5d86, 0x101f33);
    pane_clock_face(&img, W / 2, H * 42 / 100, 50);
    pane_clock_hands(&img, W / 2, H * 42 / 100, 10 * 3600 + 9 * 60 + 13);
    pane_compose(&out, &img, shade, 64, 0, 0, W, H);          /* the clock sliding in over the photos */
    save(&out, "slide");
    pane_compose(&out, &img, shade, 0, 0, 0, W, H);
    save(&out, "extras");
    pane_gradient(&img, 0, H, 0xf4f4f6, 0xd4d6da);
    pane_ipod_icon(&img, W / 2, H / 10 + 32);
    pane_storage_bar(&img, W / 2, H / 10 + 124, 20);
    pane_compose(&out, &img, shade, 0, 0, 0, W, H);
    save(&out, "settings");
    pane_gradient(&img, 0, H, 0xf4f4f6, 0xd4d6da);
    pane_shuffle_sign(&img, W / 2, H * 43 / 100);
    pane_note_tile(&img, 4, 4, 40);
    pane_compose(&out, &img, shade, 0, 0, 0, W, H);
    save(&out, "shuffle");
}

int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : 0;
    test_shapes_stay_inside();
    test_copy16();
    test_compose_and_shadow();
    test_slide();
    test_text_blend();
    test_scale_and_gradient();
    test_rows();
    pictures();
    puts("panedraw: all tests passed");
    return 0;
}
