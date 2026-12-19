/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of the split main menu's Music preview: the pan paths, their frames and the crossfades
 * (pane_music.h), and pane_music.c itself against stand-ins for Apple's clock, heap, drive power and backlight
 * and for uiart's albums and cover reads. Every frame is checked pixel for pixel against the covers it should
 * show and where (synthetic covers whose pixels name their place), and nothing is drawn outside the image.
 * Also: the first cover fading in from black, pans by whole pixels at 5-8 frames a second, crossfades with
 * both covers moving, new covers read only while the drive is on, no recent repeats, the pause while the
 * backlight is off, the memory kept and freed, a library without art. With an output folder as its argument
 * it writes frames there as PPMs. Build with Apple's clang (and again with -DFIRST_AT_ONCE=0):
 *   /usr/bin/clang -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unknown-warning-option -I ../ipod-video-sync \
 *       pane_music.test.c */
#include <stdint.h>

#define PM_HOST
static uint32_t host_usec, host_heap[2] = { 32u << 20, 0 }, host_gpo32;
static uint8_t host_backlight = 1;
#define USEC()      host_usec
#define HEAP()      host_heap
#define GPO32_VAL() host_gpo32
#define BACKLIGHT() host_backlight
#include "pane_music.c"                         /* before <string.h>: its memset may be a macro */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W       160
#define H       240
#define STRIDE  (W + 8)                         /* a row longer than the image: its end is a guard */
#define GUARD   (4 * STRIDE)
#define MARK    0x1234u
#define ALBUMS  9

static const char *out_dir;
static uint16_t mem[GUARD + STRIDE * H + GUARD] __attribute__((aligned(4)));
static pane_image im = { mem + GUARD, STRIDE, W, H, 0 };

/* ---------- Apple's heap ---------- */
static long live_blocks, live_bytes;

void *ui_alloc(uint32_t n)
{
    uint32_t *p = malloc(n + 8u);
    assert(p);
    p[0] = n;
    live_blocks++;
    live_bytes += n;
    host_heap[0] -= n;
    return p + 2;
}

void ui_free(void *q)
{
    uint32_t *p = (uint32_t *)q - 2;
    live_blocks--;
    live_bytes -= p[0];
    host_heap[0] += p[0];
    free(p);
}

/* ---------- uiart: albums 0-8, album 2 without art, album 4 with a 100 x 100 cover ---------- */
static int art[ALBUMS] = { 1, 1, 0, 1, 1, 1, 1, 1, 1 };
static int albums = ALBUMS, fail_album = -1, pretty, file_open;
static uint32_t generation = 1;
static int reads[64], n_reads;
static struct { const uint16_t *px; int album; } loaded[8];

int uiart_refresh(void) { return albums; }
uint32_t uiart_generation(void) { return generation; }
void uiart_close_file(void) { file_open = 0; }

int uiart_random(uint32_t *seed, const int *avoid, int n)
{
    uint32_t s = *seed ? *seed : 0x9e3779b9u, i, tries;
    int k;
    if (!albums)
        return -1;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    *seed = s;
    i = (uint32_t)(((uint64_t)s * (uint32_t)albums) >> 32);
    for (tries = 0; tries < (uint32_t)albums; tries++, i = i + 1 < (uint32_t)albums ? i + 1 : 0) {
        if (!art[i])
            continue;
        for (k = 0; k < n && avoid[k] != (int)i; k++)
            ;
        if (k == n)
            return (int)i;
    }
    return -1;
}

static int side_of(int album) { return album == 4 ? UIART_SIDE_SMALL : UIART_SIDE_LARGE; }

/* A cover's pixel: its place (unique in a cover) and its album, or (pretty) a picture. */
static uint16_t cover_px(int album, int u, int v)
{
    if (pretty) {
        static const uint32_t ink[ALBUMS] = { 0xd04a2c, 0x2f6fd0, 0, 0x3fa34d, 0xe0b028, 0x8a3fc0, 0x1aa6a6,
                                              0xe06090, 0x505a64 };
        int s = side_of(album), cx = u - s / 2, cy = v - s / 3, ring = ((cx * cx + cy * cy) / (s * 3)) & 1;
        uint32_t c = ink[album], k = (uint32_t)(160 + 95 * v / s), r = (c >> 16) * k / 255, g = (c >> 8 & 255) * k / 255,
                 b = (c & 255) * k / 255;
        if (ring || (u / (s / 8) + v / (s / 8)) % 7 == 0)
            r = 255 - r / 2, g = 255 - g / 2, b = 255 - b / 2;
        return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
    }
    return (uint16_t)((u + 200 * v + 1) ^ (album * 0x2b9));
}

int uiart_load(unsigned i, uint16_t *src)
{
    int u, v, s, k;
    assert(i < (unsigned)albums && art[i]);
    reads[n_reads++ & 63] = (int)i;
    file_open = 1;
    if ((int)i == fail_album)
        return -1;
    s = side_of((int)i);
    for (v = 0; v < s; v++)
        for (u = 0; u < s; u++)
            src[v * s + u] = cover_px((int)i, u, v);
    for (k = 0; k < 8 && loaded[k].px && loaded[k].px != src; k++)
        ;
    assert(k < 8);
    loaded[k].px = src;
    loaded[k].album = (int)i;
    return s;
}

static int album_of(const uint16_t *px)
{
    int k;
    for (k = 0; k < 8; k++)
        if (loaded[k].px == px)
            return loaded[k].album;
    assert(0);
    return -1;
}

/* ---------- the image ---------- */

static void reset_image(void)
{
    size_t i;
    for (i = 0; i < sizeof mem / sizeof mem[0]; i++)
        mem[i] = MARK;
}

static void guards_intact(void)
{
    size_t i;
    for (i = 0; i < sizeof mem / sizeof mem[0]; i++) {
        long at = (long)i - GUARD;
        if (!(at >= 0 && at < STRIDE * H && at % STRIDE < W) && mem[i] != MARK) {
            fprintf(stderr, "drawn outside the image at %ld\n", at);
            abort();
        }
    }
}

static void save(const char *name)
{
    char path[512];
    FILE *f;
    int x, y;
    if (!out_dir)
        return;
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            uint16_t p = im.px[y * STRIDE + x];
            fputc((p >> 11) * 255 / 31, f);
            fputc((p >> 5 & 63) * 255 / 63, f);
            fputc((p & 31) * 255 / 31, f);
        }
    fclose(f);
}

/* Pixel (x, y) of a cover scaled by `step` (Q16): uiart_scale's sampling, weights of 32. */
static uint16_t scaled_px(const uint16_t *src, int side, int x, int y, int32_t step)
{
    int32_t sx = x * step + (step >> 1) - 0x8000, sy = y * step + (step >> 1) - 0x8000;
    int last = side - 1, c, d, r, fx, fy;
    const uint16_t *r0, *r1;
    if (sx < 0)
        sx = 0;
    if (sy < 0)
        sy = 0;
    c = sx >> 16 > last ? last : sx >> 16;
    d = c < last ? c + 1 : c;
    r = sy >> 16 > last ? last : sy >> 16;
    fx = (((sx >> 8) & 255) + 4) >> 3;
    fy = (((sy >> 8) & 255) + 4) >> 3;
    r0 = src + r * side;
    r1 = r < last ? r0 + side : r0;
    return pm_blend(pm_blend(r0[c], r0[d], (uint32_t)fx), pm_blend(r1[c], r1[d], (uint32_t)fx), (uint32_t)fy);
}

/* The pixel slot `slot` shows at (x, y) of its region. */
static uint16_t expect_px(int slot, int x, int y)
{
    const pm_path *p = &pm.show.path[slot];
    int k = pm.from[slot], side = kept[k].side;
    return scaled_px(kept[k].px, side, p->rx + x, p->ry + y, uiart_step(side, pm.side));
}

/* The frame just drawn is what pm_plan says, pixel for pixel. */
static void check_frame(const pm_frame *f)
{
    int x, y;
    guards_intact();
    for (y = 0; y < H; y += 3)
        for (x = 0; x < W; x += 3) {
            uint16_t got = im.px[y * STRIDE + x], want;
            if (f->kind == PM_BLACK)
                want = 0;
            else if (f->kind == PM_ONE)
                want = expect_px(f->a, f->ax + x, f->ay + y);
            else if (f->kind == PM_FROM_BLACK)
                want = pm_blend(0, expect_px(f->b, f->bx + x, f->by + y), (f->alpha + 4) >> 3);
            else
                want = pm_blend(expect_px(f->a, f->ax + x, f->ay + y), expect_px(f->b, f->bx + x, f->by + y),
                                (f->alpha + 4) >> 3);
            if (got != want) {
                fprintf(stderr, "frame kind %d at %u us: (%d, %d) is %04x, not %04x\n", f->kind, host_usec, x, y, got,
                        want);
                abort();
            }
        }
}

/* ---------- pane_music.h ---------- */

static void test_paths(void)
{
    static const int sizes[][2] = { { 160, 240 }, { 160, 216 }, { 107, 216 }, { 240, 160 } };
    uint32_t seed = 1;
    int s, i, t;
    assert(pm_side(160, 240) == 283);
    assert(pm_region_pixels(160, 240) == 224u * 258u);
    for (s = 0; s < 4; s++) {
        int w = sizes[s][0], h = sizes[s][1], side = pm_side(w, h);
        for (i = 0; i < 4000; i++) {
            pm_path p;
            int ax, ay, x, y, lx = -1, ly = -1, dir = i & 1 ? 1 : -1;
            pm_path_make(&p, pm_rand(&seed), side, w, h, dir);
            ax = p.dx < 0 ? -p.dx : p.dx;
            ay = p.dy < 0 ? -p.dy : p.dy;
            assert(p.rx >= 0 && p.ry >= 0 && p.rx + p.rw <= side && p.ry + p.rh <= side);
            assert((uint32_t)p.rw * (uint32_t)p.rh <= pm_region_pixels(w, h));
            assert(p.rw == w + ax && p.rh == h + ay);
            assert((p.dx > 0) == (dir > 0) && ax >= (side - w < PM_DX_MIN ? side - w : PM_DX_MIN) && ax <= PM_DX_MAX);
            assert(ay <= PM_DY_MAX && (side - w < PM_DX_MIN || ay < ax));       /* mostly horizontal */
            for (t = 0; t <= (int)PM_LIFE_US + 500000; t += 37000) {
                pm_path_at(&p, (uint32_t)t, &x, &y);
                assert(x >= 0 && y >= 0 && x + w <= p.rw && y + h <= p.rh);  /* the window stays in the region */
                if (lx >= 0)
                    assert((x - lx) * (p.dx < 0 ? -1 : 1) >= 0 && (y - ly) * (p.dy < 0 ? -1 : 1) >= 0);
                lx = x;
                ly = y;
            }
            pm_path_at(&p, 0, &x, &y);
            assert(x == p.x0 && y == p.y0);
            pm_path_at(&p, PM_LIFE_US, &x, &y);
            assert(x == p.x0 + p.dx && y == p.y0 + p.dy);
        }
    }
}

/* Frames at pm_path_wait: one pixel along the main axis each, at 5-8 a second. */
static void test_pan_frames(void)
{
    uint32_t seed = 7;
    int i;
    for (i = 0; i < 300; i++) {
        pm_path p;
        uint32_t t = 0, frames = 0, wait;
        int x, y, lx, ly, ax, ay;
        pm_path_make(&p, pm_rand(&seed), 283, 160, 240, i & 1 ? 1 : -1);
        ax = p.dx < 0 ? -p.dx : p.dx;
        ay = p.dy < 0 ? -p.dy : p.dy;
        pm_path_at(&p, 0, &lx, &ly);
        while ((wait = pm_path_wait(&p, t)) < PM_LIFE_US) {
            double fps = 1e6 / wait;
            t += wait;
            pm_path_at(&p, t, &x, &y);
            assert(abs(x - lx) == 1 && abs(y - ly) <= 1);
            if (frames && t < PM_LIFE_US - 200000)
                assert(fps > 5.0 && fps < 8.0);
            lx = x;
            ly = y;
            frames++;
        }
        assert(frames == (uint32_t)(ax > ay ? ax : ay));
    }
}

/* pm_blend against the exact mix, channel by channel: within one step; its ends exact. */
static void test_blend(void)
{
    uint32_t seed = 11, w, i;
    for (i = 0; i < 200000; i++) {
        uint32_t a = pm_rand(&seed) & 0xffff, b = pm_rand(&seed) & 0xffff, c;
        w = i % 33;
        c = pm_blend(a, b, w);
        if (w == 0)
            assert(c == a);
        if (w == 32)
            assert(c == b);
        {
            static const int shift[3] = { 11, 5, 0 }, mask[3] = { 31, 63, 31 };
            int ch;
            for (ch = 0; ch < 3; ch++) {
                double x = (a >> shift[ch]) & mask[ch], y = (b >> shift[ch]) & mask[ch];
                double want = x + (y - x) * w / 32.0, got = (c >> shift[ch]) & mask[ch];
                assert(got >= want - 1.0 && got <= want + 1.0);
            }
        }
    }
}

static void test_alpha(void)
{
    uint32_t t, last = 0;
    assert(pm_alpha(0) == 0 && pm_alpha(PM_FADE_US) == 256 && pm_alpha(PM_FADE_US + 1) == 256);
    assert(pm_alpha(PM_FADE_US / 2) == 128);
    for (t = 0; t <= PM_FADE_US; t += 1000) {
        assert(pm_alpha(t) >= last);
        last = pm_alpha(t);
    }
}

/* The show alone: the first cover from black, alone, the next one's crossfade (on time and late). */
static void test_schedule(void)
{
    pm_show s;
    pm_frame f;
    uint32_t seed = 3, clk = 1000;
    int x0, x1;
    pm_show_reset(&s);
    pm_path_make(&s.path[0], pm_rand(&seed), 283, 160, 240, 1);
    pm_path_make(&s.path[1], pm_rand(&seed), 283, 160, 240, -1);
    pm_advance(&s, clk);
    pm_plan(&s, clk, &f);
    assert(s.cur < 0 && f.kind == PM_BLACK && f.wait == PM_WAIT_US && pm_free_slot(&s) == 0);
    pm_slot_ready(&s, 0, clk);
    pm_advance(&s, clk);
    pm_plan(&s, clk, &f);
    assert(s.cur == 0 && f.kind == PM_FROM_BLACK && f.alpha == 0 && f.wait == PM_FADE_FRAME_US);
    assert(pm_free_slot(&s) == 1);
    pm_plan(&s, clk + PM_FADE_US - 10000, &f);
    assert(f.kind == PM_FROM_BLACK && f.wait == 10000);
    pm_plan(&s, clk + PM_FADE_US, &f);
    assert(f.kind == PM_ONE && f.a == 0);
    pm_plan(&s, clk + PM_CYCLE_US - 1000, &f);
    assert(f.kind == PM_ONE && f.wait <= 1000);                     /* due at the crossfade's start */
    pm_slot_ready(&s, 1, clk + 3000000);
    assert(pm_free_slot(&s) < 0);
    pm_advance(&s, clk + PM_CYCLE_US - 1);
    assert(s.cur == 0);
    pm_advance(&s, clk + PM_CYCLE_US + 20000);                        /* a frame a little late */
    assert(s.cur == 1 && s.fading && s.t0[1] == clk + PM_CYCLE_US);
    pm_plan(&s, clk + PM_CYCLE_US + 20000, &f);
    assert(f.kind == PM_CROSS && f.a == 0 && f.b == 1 && f.alpha == pm_alpha(20000));
    x0 = f.ax;
    pm_plan(&s, clk + PM_CYCLE_US + PM_FADE_US - 1, &f);
    x1 = f.ax;
    assert(f.kind == PM_CROSS && x1 != x0);                           /* the cover going keeps moving */
    pm_path_at(&s.path[1], PM_FADE_US - 1, &x0, &x1);
    assert(f.bx == x0 && f.by == x1);                                 /* so does the one coming */
    pm_advance(&s, clk + PM_CYCLE_US + PM_FADE_US);
    assert(s.cur == 1 && !s.fading && !s.ready[0] && pm_free_slot(&s) == 0);
    /* the next one late: the cover pans on to its path's end and waits there */
    clk = s.t0[1];
    pm_plan(&s, clk + PM_CYCLE_US + 300000, &f);
    assert(f.kind == PM_ONE && f.a == 1);
    pm_plan(&s, clk + PM_LIFE_US + 5000000, &f);
    pm_path_at(&s.path[1], PM_LIFE_US, &x0, &x1);
    assert(f.kind == PM_ONE && f.ax == x0 && f.ay == x1);
    pm_slot_ready(&s, 0, clk + PM_CYCLE_US + 2000000);
    pm_advance(&s, clk + PM_CYCLE_US + 2000000);
    assert(s.cur == 0 && s.t0[0] == clk + PM_CYCLE_US + 2000000);    /* its crossfade starts when it is ready */
}

/* ---------- pane_music.c ---------- */

struct run {
    int frames[5], calls, covers, shown[64], fades;
    uint32_t fade_at[64], pan_calls, pan_us, fade_calls;
};

/* Calls pane_music_draw as splitpane.c does (start, then when it asks) until `until`; checks each frame. */
static int show(struct run *r, uint32_t until, int start, int *ms_out)
{
    int ms = pane_music_draw(&im, host_usec, start), last_cur = -1;
    pm_frame f;
    for (;;) {
        if (ms < 0)
            return ms;
        assert(ms > 0);
        pm_plan(&pm.show, pm.clk, &f);
        check_frame(&f);
        r->calls++;
        r->frames[pm.stopped ? 4 : f.kind]++;
        if (pm.show.cur >= 0 && pm.show.cur != last_cur) {
            int k = pm.from[(int)pm.show.cur];
            r->shown[r->covers++ & 63] = album_of(kept[k].px);
            if (f.kind == PM_CROSS)
                r->fade_at[r->fades++ & 63] = pm.show.t0[(int)pm.show.cur];
            last_cur = pm.show.cur;
        }
        if (!pm.stopped && f.kind == PM_ONE)
            r->pan_calls++, r->pan_us += (uint32_t)ms * 1000u;
        if (!pm.stopped && f.kind == PM_CROSS)
            r->fade_calls++;
        if (host_usec + (uint32_t)ms * 1000u > until)
            break;
        host_usec += (uint32_t)ms * 1000u;
        ms = pane_music_draw(&im, host_usec, 0);
    }
    if (ms_out)
        *ms_out = ms;
    return 0;
}

static void test_first_cover_and_pans(void)
{
    struct run r = { 0 };
    long kept_bytes = KEPT * UIART_SOURCE_BYTES, slot_bytes = 2 * ((long)pm_region_pixels(W, H) * 2 + 4);
    int i;
    reset_image();
    host_usec = 5000000;
    host_gpo32 = 0;                                     /* the drive is on */
    assert(show(&r, host_usec + 60000000, 1, 0) == 0);
    /* the first frame shows the first cover; or (FIRST_AT_ONCE 0) it is black and the cover comes in from
     * black within 0.25 s */
    if (FIRST_AT_ONCE)
        assert(r.frames[PM_BLACK] == 0 && r.frames[PM_FROM_BLACK] == 0 && pane_music_stats[PS_FIRST_US] == 0);
    else
        assert(r.frames[PM_BLACK] >= 1 && r.frames[PM_FROM_BLACK] >= 10 && pane_music_stats[PS_FIRST_US] > 0
               && pane_music_stats[PS_FIRST_US] < 250000);
    /* a new cover every 7.6 s, each crossfade 0.7 s at 20 frames a second, pans at 5-8 frames a second */
    assert(r.covers == 8 && r.fades == 7);
    for (i = 1; i < r.fades; i++)
        assert(r.fade_at[i] - r.fade_at[i - 1] == PM_CYCLE_US);
    assert(r.fade_calls >= 7 * 13 && r.fade_calls <= 7 * 15);
    assert(r.pan_us / r.pan_calls > 125000 && r.pan_us / r.pan_calls < 200000);
    /* covers read while the drive is on: all different from the 4 before (7 albums with art) */
    for (i = 1; i < r.covers; i++) {
        int j;
        for (j = i - 1; j >= 0 && j >= i - 4; j--)
            assert(r.shown[i] != r.shown[j]);
        assert(art[r.shown[i]]);
    }
    assert(live_bytes == kept_bytes + slot_bytes && live_blocks == 4);
    assert(!file_open);                                 /* open only for a read */
    printf("pane_music: 60 s: %d calls (%d black, %d from black, %d pans, %d crossfade), pans every %u ms\n", r.calls,
           r.frames[0], r.frames[1], r.frames[2], r.frames[3], r.pan_us / r.pan_calls / 1000);
}

/* With the drive off the show goes on with the two covers it has; it reads again once the drive is on. */
static void test_drive_gate(void)
{
    struct run r = { 0 };
    int before = n_reads, i;
    host_gpo32 = DRIVE_OFF;
    assert(show(&r, host_usec + 40000000, 0, 0) == 0);
    assert(n_reads == before && r.covers >= 5);
    for (i = 2; i < r.covers; i++)
        assert(r.shown[i] == r.shown[i - 2] && r.shown[i] != r.shown[i - 1]);
    host_gpo32 = 0;
    memset(&r, 0, sizeof r);
    assert(show(&r, host_usec + 16000000, 0, 0) == 0);
    assert(n_reads >= before + 2 && n_reads <= before + 3);
}

/* The backlight off: a still picture once the crossfade is over, the clock stopped; then on. */
static void test_backlight(void)
{
    struct run r = { 0 };
    uint32_t clk;
    int ms, x, y;
    pm_frame f;
    host_backlight = 0;
    assert(show(&r, host_usec + 3000000, 0, &ms) == 0);
    assert(pm.stopped && ms == POLL_MS && !pm.show.fading);
    clk = pm.clk;
    pm_plan(&pm.show, clk, &f);
    x = f.ax;
    y = f.ay;
    memset(&r, 0, sizeof r);
    assert(show(&r, host_usec + 20000000, 0, &ms) == 0);
    assert(r.frames[4] == r.calls && r.calls <= 21 && pm.clk == clk);  /* about one still frame a second */
    host_backlight = 1;
    host_usec += 1000000;
    ms = pane_music_draw(&im, host_usec, 0);
    pm_plan(&pm.show, pm.clk, &f);
    assert(!pm.stopped && ms < POLL_MS && pm.clk - clk <= MAX_STEP_US && abs(f.ax - x) <= 2 && abs(f.ay - y) <= 2);
    check_frame(&f);
    /* the backlight never on in this showing (Backlight Timer Off): the pan stops after 30 s */
    host_backlight = 0;
    memset(&r, 0, sizeof r);
    assert(show(&r, host_usec + 29000000, 1, &ms) == 0);
    assert(!pm.stopped);
    assert(show(&r, host_usec + 10000000, 0, &ms) == 0);
    assert(pm.stopped);
    host_backlight = 1;
}

/* Leaving the main menu frees the scaled buffers and keeps the two covers; back with the drive off, a kept
 * cover shows without a read. */
static void test_release_and_return(void)
{
    struct run r = { 0 };
    int before;
    pane_music_release();
    assert(live_bytes == KEPT * UIART_SOURCE_BYTES && live_blocks == 2 && !file_open);
    host_gpo32 = DRIVE_OFF;
    before = n_reads;
    host_usec += 30000000;
    reset_image();
    assert(show(&r, host_usec + 10000000, 1, 0) == 0);
    assert(n_reads == before && r.covers == 2 && (r.frames[PM_BLACK] >= 1) == !FIRST_AT_ONCE);
    assert(live_bytes == KEPT * UIART_SOURCE_BYTES + 2 * ((long)pm_region_pixels(W, H) * 2 + 4));
    pane_music_release();
    host_gpo32 = 0;
}

/* No album with art: the placeholder, nothing kept; no memory: the placeholder. A failed read is skipped. */
static void test_placeholder_and_failures(void)
{
    struct run r = { 0 };
    int saved[ALBUMS], i;
    memcpy(saved, art, sizeof art);
    for (i = 0; i < ALBUMS; i++)
        art[i] = 0;
    generation++;
    assert(pane_music_draw(&im, host_usec, 1) == -1);
    assert(live_bytes == 0 && live_blocks == 0);
    memcpy(art, saved, sizeof art);
    generation++;
    host_heap[0] = HEAP_RESERVE + 200000;               /* too little for the buffers */
    assert(pane_music_draw(&im, host_usec, 1) == -1 && live_bytes == 0);
    host_heap[0] = 32u << 20;
    fail_album = 5;                                     /* a cover that cannot be read */
    assert(show(&r, host_usec + 30000000, 1, 0) == 0);
    for (i = 0; i < r.covers; i++)
        assert(r.shown[i] != 5);
    fail_album = -1;
    pane_music_release();
}

static void pictures(void)
{
    struct run r = { 0 };
    pm_frame f;
    if (!out_dir)
        return;
    pretty = 1;
    pane_music_release();
    forget_kept();
    memset(loaded, 0, sizeof loaded);
    host_usec = 100000000;
    reset_image();
    show(&r, host_usec + 1500000, 1, 0);
    save("music-pan-a");
    show(&r, host_usec + 5000000, 0, 0);
    save("music-pan-b");
    while (pm_plan(&pm.show, pm.clk, &f), f.kind != PM_CROSS || f.alpha < 110)
        host_usec += 20000, pane_music_draw(&im, host_usec, 0);
    save("music-crossfade");
}

int main(int argc, char **argv)
{
    out_dir = argc > 1 ? argv[1] : 0;
    test_paths();
    test_pan_frames();
    test_alpha();
    test_blend();
    test_schedule();
    test_first_cover_and_pans();
    test_drive_gate();
    test_backlight();
    test_release_and_return();
    test_placeholder_and_failures();
    pictures();
    puts("pane_music: all tests passed");
    return 0;
}
