/* SPDX-License-Identifier: GPL-3.0-only */
/* The split main menu's Music preview (the contract is in splitpane.h), as on the iPod classic: the library's
 * covers one at a time, each filling the pane (rows 0-23 show beside the half-width title bar) and slowly
 * panning, then a 0.7 s crossfade into the next; covers in random order without recent repeats, only albums
 * with art (uiart.c). A library without art gets splitpane.c's placeholder (a note and the number of songs).
 * pane_music.h has the timing, the pan paths and the crossfades.
 *
 * The work of a frame is bounded. Each cover is scaled once (bilinear, as uiart_scale samples), in slices of
 * rows over the frames of the cover before it, into a buffer of the part of it that its pan shows (at most
 * 224 x 258 pixels); a frame copies rows of that buffer at whole-pixel offsets, or blends two of them in a
 * crossfade. Frames come when the pan has moved a pixel (5-8 a second), every 50 ms or more in a crossfade.
 * A frame does at most one more step: a cover's read (uiart_load) or a slice of its scaling. Only the first
 * frame of a showing does more: it scales its cover whole (about 20 ms in the emulator), so that the main
 * menu comes on screen with it.
 *
 * The drive. Apple's 1.3 powers the drive off about 1 s after its last access (iPod5.5Firm
 * re/play-latency.md), and a read then waits in the UI task for it to power on and spin up (seconds on a hard
 * disk or a flash adapter). So a new cover is read only while the drive is on (GPO32_VAL bit 30 clear: this
 * experiment's disassembly of Apple's drive power state, 0x2651e4 -> 0x282ad4, on the iPod Video); otherwise
 * the show goes on with the covers it has. It keeps the last two covers it read (80 KB each, Apple's heap)
 * from one showing of the main menu to the next, so the main menu does not wait for the drive; only the first
 * cover after a start, with none kept, is read whatever the drive's state. The scaled buffers (2 x 113 KB)
 * exist only while the main menu shows.
 *
 * The .ithmb is open only for a read (Apple's file layer holds about 130 KB of its heap while it is).
 *
 * The backlight. While the backlight is off the pan stops (a still picture, looked at again each second).
 * BacklightTask (0x28453c; iPod5.5Firm re/firmware-power.md) keeps its state in the byte at 0x1081ff40 (this
 * experiment's disassembly: 0 off, 1 on, 2 dimming, 3 brightening). If the backlight was not on while the
 * pane showed (Backlight Timer Off), the pan stops 30 s after it began. */
#include <stddef.h>
#include "uihooks.h"
#include "splitpane.h"
#include "uiart.h"
#include "pane_music.h"

void *memset(void *d, int c, size_t n);

#define COLD __attribute__((minsize, noinline))  /* once a frame or less: small; the pixel loops are -O2 */
#define HOT  __attribute__((noinline))

#ifndef KEEP_COVERS                    /* the choices (the host tests try them) */
#define KEEP_COVERS    1               /* 0: pane_music_release frees the kept covers too */
#endif
#ifndef FIRST_AT_ONCE
#define FIRST_AT_ONCE  1               /* 0: the first cover is scaled over frames of black, then fades in */
#endif
#ifndef DRIVE_GATE
#define DRIVE_GATE     1               /* 0: read a new cover for each one, waking the drive */
#endif
#define KEPT           2               /* covers read and kept */
#define HEAP_RESERVE   (512u << 10)    /* the preview leaves at least this much of Apple's heap free */
#define POLL_MS        1000            /* while stopped: the backlight is looked at again */
#define DARK_STOP_US   30000000u       /* the backlight never on: the pan stops this long after it began */
#define MAX_STEP_US    250000u         /* the clock moves at most this much from a frame to the next */
#define SLICE_ROWS     24              /* rows scaled in a frame of the cover before */
#define FIRST_ROWS     64              /* rows scaled in a frame while the pane is black */
#define PREP_WAIT_US   200000u         /* frames come at least this often while a cover is scaled */
#define RECENT         16              /* albums not shown again soon */
#define MAX_W          160             /* the widest pane (half the screen) */
#define MAX_RW         (MAX_W + PM_DX_MAX)
#define DRIVE_OFF      0x40000000u     /* GPO32_VAL: the drive's power is cut */
#ifndef PM_HOST                        /* pane_music.test.c has its own */
#define USEC()         FW_USEC_NOW
#define HEAP()         FW_HEAP_OBJECT
#define GPO32_VAL()    (*(volatile uint32_t *)0x70000080u)
#define BACKLIGHT()    (*(volatile uint8_t *)0x1081ff40u)
#endif

/* Lab measurements, read with the emulator's --dump-words (index: meaning; times in µs). */
enum { PS_MAGIC, PS_CALLS, PS_FRAMES, PS_STILL = PS_FRAMES + 4, PS_LOADS, PS_LOAD_FAILS, PS_LOAD_US,
       PS_LOAD_MAX_US, PS_SKIPS, PS_REUSES, PS_SLICES, PS_SLICE_MAX_US, PS_CALL_US, PS_CALL_MAX_US,
       PS_CALL_SUM_US, PS_HEAP_BEFORE, PS_HEAP_AFTER, PS_HEAP_RELEASED, PS_NO_MEMORY, PS_FIRST_US,
       PS_BACKLIGHT, PS_STOPS, PS_RELEASES, PS_ONE_MAX_US, PS_CROSS_MAX_US, PS_ALBUM, PS_SETUP_US,
       PS_DRIVE, PS_COUNT };
uint32_t pane_music_stats[PS_COUNT] = { 0x504d5553 };

/* For --enterlog / --regs-at: one call each frame. a: kind (0 black, 1 from black, 2 one, 3 crossfade,
 * 4 still) | now >> 10 << 8; b: the call's µs; c: its step (1 read, 3 slice, 4 kept cover, 5 kept cover with
 * the drive off) << 24 | the step's µs; d: alpha << 16 | x << 8 | y. */
__attribute__((noinline, used)) void pm_probe(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    __asm__ volatile("" : : "r"(a), "r"(b), "r"(c), "r"(d) : "memory");
}

enum { STEP_NONE, STEP_READ, STEP_SLICE = 3, STEP_KEPT, STEP_KEPT_DARK };

static struct {
    uint16_t *px;               /* UIART_SOURCE_BYTES */
    int album;                  /* in the table of generation `gen`; -1 unknown */
    int16_t side;               /* 200 or 100; 0 empty */
    uint32_t used;              /* when it last began a cover (pm.uses) */
} kept[KEPT];

static struct {
    uint16_t *buf[2];           /* the slots' scaled regions */
    int8_t from[2];             /* the kept cover each slot shows */
    int8_t prep;                /* the slot being scaled; -1 none */
    int8_t dir;                 /* the last pan's direction */
    uint8_t seen_lit, stopped, recent_n, first;
    uint16_t prep_row;
    int w, h, side;
    pm_show show;
    uint32_t clk, last;         /* the slideshow's clock; the time of the last frame */
    uint32_t began, seed, uses, gen;
    int recent[RECENT];         /* the albums read, latest first */
} pm = { .prep = -1, .dir = 1 };

static uint32_t heap_free(void)
{
    uint32_t *heap = HEAP();
    return heap ? heap[0] : 0;
}

COLD static void *take(uint32_t bytes)
{
    if (heap_free() < HEAP_RESERVE + bytes) {
        pane_music_stats[PS_NO_MEMORY]++;
        return 0;
    }
    return ui_alloc(bytes);
}

COLD static void drop(uint16_t **p)
{
    if (*p) {
        ui_free(*p);
        *p = 0;
    }
}

static int drive_on(void)
{
    return !DRIVE_GATE || !(GPO32_VAL() & DRIVE_OFF);
}

/* ---------------------------------------------------------------- covers */

/* The album table is up to date; a new one makes the albums of the kept covers and the recent ones
 * unknown. The number of albums. */
COLD static int table(void)
{
    int n = uiart_refresh(), k;
    uint32_t gen = uiart_generation();
    if (gen != pm.gen) {
        pm.gen = gen;
        pm.recent_n = 0;
        for (k = 0; k < KEPT; k++)
            kept[k].album = -1;
    }
    return n;
}

COLD static void remember(int album)
{
    int k = pm.recent_n < RECENT ? pm.recent_n++ : RECENT - 1;
    for (; k > 0; k--)
        pm.recent[k] = pm.recent[k - 1];
    pm.recent[0] = album;
}

/* An album with a cover, not among the recent ones if there are others; -1 if none has one. */
COLD static int pick(void)
{
    int n = pm.recent_n, album;
    for (;;) {
        album = uiart_random(&pm.seed, pm.recent, n);
        if (album >= 0 || !n)
            return album;
        n >>= 1;
    }
}

/* A new album's cover into kept[k]: 1 if read. */
COLD static int read_cover(int k)
{
    uint32_t t0 = USEC(), us;
    int album, side, j;
    if (!kept[k].px && !(kept[k].px = take(UIART_SOURCE_BYTES)))
        return 0;
    if (table() <= 0 || (album = pick()) < 0)
        return 0;
    for (j = 0; j < KEPT; j++)
        if (j != k && kept[j].side && kept[j].album == album)
            return 0;                                   /* the only album with art: it is kept already */
    side = uiart_load((unsigned)album, kept[k].px);
    uiart_close_file();                                 /* the next read is a cover later; open, Apple's file
                                                         * layer holds about 130 KB of its heap */
    remember(album);
    us = USEC() - t0;
    pane_music_stats[PS_LOAD_US] = us;
    if (us > pane_music_stats[PS_LOAD_MAX_US])
        pane_music_stats[PS_LOAD_MAX_US] = us;
    if (side <= 0) {
        kept[k].side = 0;
        kept[k].album = -1;
        pane_music_stats[PS_LOAD_FAILS]++;
        return 0;
    }
    kept[k].side = (int16_t)side;
    kept[k].album = album;
    pane_music_stats[PS_LOADS]++;
    pane_music_stats[PS_ALBUM] = (uint32_t)album;
    return 1;
}

/* The kept cover shown longest ago, other than `not` (-1: any); -1 if none. */
COLD static int oldest_kept(int not)
{
    int k, best = -1;
    for (k = 0; k < KEPT; k++)
        if (k != not && kept[k].side && (best < 0 || (int32_t)(kept[k].used - kept[best].used) < 0))
            best = k;
    return best;
}

/* Slot `slot` will show kept[k] along a new path; it is scaled from the next frame on (or this one). */
COLD static void begin_slot(int slot, int k)
{
    pm.from[slot] = (int8_t)k;
    kept[k].used = ++pm.uses;
    pm.dir = (int8_t)-pm.dir;
    pm_path_make(&pm.show.path[slot], pm_rand(&pm.seed), pm.side, pm.w, pm.h, pm.dir);
    pm.prep = (int8_t)slot;
    pm.prep_row = 0;
}

/* The next cover for `slot`: a new one read while the drive is on, else the kept one shown longest ago. */
COLD static int next_cover(int slot)
{
    int now_k = pm.from[pm.show.cur], k = -1, j;
    if (drive_on()) {
        for (j = 0; j < KEPT && k < 0; j++)
            if (!kept[j].side)
                k = j;                                  /* an empty place first */
        if (k < 0)
            k = oldest_kept(now_k);
        if (k >= 0 && read_cover(k)) {
            begin_slot(slot, k);
            return STEP_READ;
        }
    } else {
        pane_music_stats[PS_SKIPS]++;
    }
    k = oldest_kept(now_k);
    begin_slot(slot, k >= 0 ? k : now_k);
    pane_music_stats[PS_REUSES]++;
    return drive_on() ? STEP_KEPT : STEP_KEPT_DARK;
}

/* The scaling: bilinear (uiart_scale's sampling, pm_blend's 32 weights), each row of the cover interpolated
 * across once into `across` and kept for the next rows of the region (a cover row serves 1.4 of them). */
static uint16_t across[2][MAX_RW];          /* two rows of the cover, interpolated across */
static int16_t across_row[2];               /* which rows; -1 none */
static uint8_t col[MAX_RW], frac[MAX_RW];   /* a region column: its left pixel in the cover, the right's weight */

COLD static void columns(const pm_path *p, int side, int32_t step)
{
    int x, last = side - 1;
    for (x = 0; x < p->rw; x++) {
        int32_t sx = (p->rx + x) * step + (step >> 1) - 0x8000;
        int c;
        if (sx < 0)
            sx = 0;
        c = sx >> 16;
        col[x] = (uint8_t)(c < last ? c : last - 1);
        frac[x] = (uint8_t)(c < last ? (((sx >> 8) & 255) + 4) >> 3 : 32);   /* the last column: the right pixel */
    }
    across_row[0] = across_row[1] = -1;
}

/* Row r of the cover across the region, in one of the two places: not in the one holding row `keep`. */
static const uint16_t *across_of(const uint16_t *src, int side, int rw, int r, int keep)
{
    const uint16_t *line = src + r * side;
    uint16_t *out;
    int k = across_row[0] == r ? 0 : across_row[1] == r ? 1 : -1, x;
    if (k >= 0)
        return across[k];
    k = across_row[0] == keep ? 1 : 0;
    across_row[k] = (int16_t)r;
    out = across[k];
    for (x = 0; x < rw; x++)
        out[x] = pm_blend(line[col[x]], line[col[x] + 1], frac[x]);
    return out;
}

/* A slice of the scaling of the slot being prepared. */
HOT static void slice(int rows)
{
    int slot = pm.prep, k = pm.from[slot], side = kept[k].side, last = side - 1, n, y, x;
    const pm_path *p = &pm.show.path[slot];
    int32_t step = uiart_step(side, pm.side);
    uint32_t t0 = USEC(), us;
    uint16_t *out = pm.buf[slot] + pm.prep_row * p->rw;
    if (!pm.prep_row)
        columns(p, side, step);
    n = p->rh - pm.prep_row;
    if (n > rows)
        n = rows;
    for (y = pm.prep_row; y < pm.prep_row + n; y++, out += p->rw) {
        int32_t sy = (p->ry + y) * step + (step >> 1) - 0x8000;
        int r, r1, fy;
        const uint16_t *a, *b;
        if (sy < 0)
            sy = 0;
        r = sy >> 16;
        if (r > last)
            r = last;
        fy = (((sy >> 8) & 255) + 4) >> 3;
        r1 = r < last ? r + 1 : r;
        a = across_of(kept[k].px, side, p->rw, r, r1);
        b = across_of(kept[k].px, side, p->rw, r1, r);
        for (x = 0; x < p->rw; x++)
            out[x] = pm_blend(a[x], b[x], (uint32_t)fy);
    }
    pm.prep_row = (uint16_t)(pm.prep_row + n);
    if (pm.prep_row >= p->rh) {
        pm_slot_ready(&pm.show, slot, pm.clk);
        pm.prep = -1;
    }
    us = USEC() - t0;
    pane_music_stats[PS_SLICES]++;
    if (us > pane_music_stats[PS_SLICE_MAX_US])
        pane_music_stats[PS_SLICE_MAX_US] = us;
}

/* One step towards the next picture. */
COLD static int prepare(void)
{
    int slot, step = STEP_SLICE;
    if (pm.prep < 0) {
        if (pm.show.cur < 0 || (slot = pm_free_slot(&pm.show)) < 0)
            return STEP_NONE;
        step = next_cover(slot);
        if (step == STEP_READ)
            return step;                                /* the read was this frame's step */
    }
    slice(pm.show.cur < 0 ? FIRST_ROWS : SLICE_ROWS);
    return step;
}

/* ---------------------------------------------------------------- showing */

COLD static void free_slots(void)
{
    drop(&pm.buf[0]);
    drop(&pm.buf[1]);
    pm.prep = -1;
    pm_show_reset(&pm.show);
}

COLD static void forget_kept(void)
{
    int k;
    for (k = 0; k < KEPT; k++) {
        drop(&kept[k].px);
        kept[k].side = 0;
        kept[k].album = -1;
    }
}

/* The buffers for an im->w x im->h pane and its first cover (a kept one, else one read), scaled at once (Apple
 * then slides the main menu in with it): 1, or 0 for the placeholder (no album with art, or no memory). */
COLD static int setup(pane_image *im, uint32_t now)
{
    uint32_t t0 = USEC(), bytes;
    int k, tries;
    free_slots();
    pm.w = im->w;
    pm.h = im->h;
    pm.side = pm_side(im->w, im->h);
    if (!pm.seed)
        pm.seed = now | 1;
    if (im->w > MAX_W || (im->w & 1) || ((uintptr_t)im->px & 3) || (im->stride & 1))
        return 0;                                       /* copy_row's rows: whole words */
    if (table() <= 0 || uiart_random(&pm.seed, (const int *)0, 0) < 0) {
        forget_kept();                                  /* no art in this library */
        return 0;
    }
    pane_music_stats[PS_HEAP_BEFORE] = heap_free();
    bytes = pm_region_pixels(im->w, im->h) * 2u + 4u;    /* + the word copy_row reads after a row's end */
    if (!(pm.buf[0] = take(bytes)) || !(pm.buf[1] = take(bytes))) {
        free_slots();
        return 0;
    }
    k = oldest_kept(-1);
    for (tries = 0; k < 0 && tries < 3; tries++)
        if (read_cover(0))
            k = 0;
    if (k < 0) {
        free_slots();
        return 0;
    }
    begin_slot(0, k);
    if (FIRST_AT_ONCE) {
        slice(pm.show.path[0].rh);
        pm_show_start(&pm.show, 0, pm.clk);
    }
    pane_music_stats[PS_HEAP_AFTER] = heap_free();
    pane_music_stats[PS_SETUP_US] = USEC() - t0;
    return 1;
}

/* Whether the pan stops: the backlight is off (or never came on in 30 s); not before the first cover is in,
 * nor in a crossfade. */
COLD static int stop(uint32_t now)
{
    uint8_t lit = BACKLIGHT();
    const pm_show *s = &pm.show;
    int still;
    pane_music_stats[PS_BACKLIGHT] = lit;
    if (lit)
        pm.seen_lit = 1;
    still = !lit && s->cur >= 0 && !s->fading && pm.clk - s->t0[s->cur] >= PM_FADE_US
            && (pm.seen_lit || now - pm.began >= DARK_STOP_US);
    if (still && !pm.stopped)
        pane_music_stats[PS_STOPS]++;
    pm.stopped = (uint8_t)still;
    return still;
}

/* n pixels (even) to d (a whole word) from s, whose first pixel may be the second half of a word: whole words,
 * shifted into place if it is (little-endian). Reads s's word after the last pixel too (the buffers have it). */
static inline void copy_row(uint16_t *d, const uint16_t *s, int n)
{
    uint32_t *dw = (uint32_t *)d;
    if (!((uintptr_t)s & 2)) {
        const uint32_t *sw = (const uint32_t *)s;
        for (; n >= 8; n -= 8, dw += 4, sw += 4) {
            dw[0] = sw[0];
            dw[1] = sw[1];
            dw[2] = sw[2];
            dw[3] = sw[3];
        }
        for (; n >= 2; n -= 2)
            *dw++ = *sw++;
    } else {
        const uint32_t *sw = (const uint32_t *)(s - 1);
        uint32_t a = *sw++, b, c, e, f;
        for (; n >= 8; n -= 8, dw += 4, sw += 4) {
            b = sw[0];
            c = sw[1];
            e = sw[2];
            f = sw[3];
            dw[0] = a >> 16 | b << 16;
            dw[1] = b >> 16 | c << 16;
            dw[2] = c >> 16 | e << 16;
            dw[3] = e >> 16 | f << 16;
            a = f;
        }
        for (; n >= 2; n -= 2, a = b) {
            b = *sw++;
            *dw++ = a >> 16 | b << 16;
        }
    }
}

/* n (even) pixels of a to b by k (0-32) into d. */
static inline void blend_row(uint16_t *d, const uint16_t *a, const uint16_t *b, int n, uint32_t k)
{
    const uint16_t *end = b + n;
    do {
        *d++ = pm_blend(*a++, *b++, k);
        *d++ = pm_blend(*a++, *b++, k);
    } while (b < end);
}

/* n (even) pixels of black to b by k (0-32) into d. */
static inline void fade_row(uint16_t *d, const uint16_t *b, int n, uint32_t k)
{
    const uint16_t *end = b + n;
    do {
        uint32_t q = *b++, r = *b++;
        q = (((q | q << 16) & 0x07e0f81fu) * k >> 5) & 0x07e0f81fu;
        r = (((r | r << 16) & 0x07e0f81fu) * k >> 5) & 0x07e0f81fu;
        *d++ = (uint16_t)(q | q >> 16);
        *d++ = (uint16_t)(r | r >> 16);
    } while (b < end);
}

HOT static void draw(pane_image *im, const pm_frame *f)
{
    int y, w = im->w;
    uint16_t *d = im->px;
    if (f->kind == PM_BLACK) {
        for (y = 0; y < im->h; y++, d += im->stride)
            memset(d, 0, (size_t)w * 2);
    } else if (f->kind == PM_ONE) {
        const pm_path *p = &pm.show.path[f->a];
        const uint16_t *s = pm.buf[f->a] + f->ay * p->rw + f->ax;
        for (y = 0; y < im->h; y++, d += im->stride, s += p->rw)
            copy_row(d, s, w);
    } else {
        const pm_path *pb = &pm.show.path[f->b];
        const uint16_t *b = pm.buf[f->b] + f->by * pb->rw + f->bx;
        uint32_t k = (f->alpha + 4) >> 3;                /* 0-32 */
        if (f->kind == PM_FROM_BLACK) {
            for (y = 0; y < im->h; y++, d += im->stride, b += pb->rw)
                fade_row(d, b, w, k);
        } else {
            const pm_path *pa = &pm.show.path[f->a];
            const uint16_t *a = pm.buf[f->a] + f->ay * pa->rw + f->ax;
            for (y = 0; y < im->h; y++, d += im->stride, a += pa->rw, b += pb->rw)
                blend_row(d, a, b, w, k);
        }
    }
}

COLD int pane_music_draw(pane_image *im, uint32_t now, int start)
{
    uint32_t t0 = USEC(), dt, us, step_us = 0, wait;
    int step = STEP_NONE, still, fresh = 0;
    pm_frame f;
    pane_music_stats[PS_CALLS]++;
    pane_music_stats[PS_DRIVE] = !(GPO32_VAL() & DRIVE_OFF);
    if (!pm.buf[0] || im->w != pm.w || im->h != pm.h) {
        if (!setup(im, now))
            return -1;
        start = 1;
        fresh = 1;                                      /* the setup (perhaps a read) is this frame's step */
        pm.first = 1;
    }
    if (start) {                                        /* no time passes while the pane shows another row */
        pm.last = now;
        pm.began = now;
        pm.seen_lit = 0;
    }
    dt = now - pm.last;
    pm.last = now;
    still = stop(now);
    if (!still) {
        uint32_t s0;
        pm.clk += dt < MAX_STEP_US ? dt : MAX_STEP_US;
        pm_advance(&pm.show, pm.clk);
        s0 = USEC();
        step = fresh ? STEP_NONE : prepare();
        step_us = USEC() - s0;
        pm_advance(&pm.show, pm.clk);
    }
    pm_plan(&pm.show, pm.clk, &f);
    draw(im, &f);
    if (pm.first && f.kind != PM_BLACK && (f.kind != PM_FROM_BLACK || f.alpha)) {
        pm.first = 0;                                   /* a cover shows: the time since the showing began */
        pane_music_stats[PS_FIRST_US] = USEC() - pm.began;
    }
    us = USEC() - t0;
    if (still)
        pane_music_stats[PS_STILL]++;
    else
        pane_music_stats[PS_FRAMES + f.kind]++;
    pane_music_stats[PS_CALL_US] = us;
    pane_music_stats[PS_CALL_SUM_US] += us;
    if (us > pane_music_stats[PS_CALL_MAX_US])
        pane_music_stats[PS_CALL_MAX_US] = us;
    if (step == STEP_NONE && f.kind == PM_ONE && us > pane_music_stats[PS_ONE_MAX_US])
        pane_music_stats[PS_ONE_MAX_US] = us;
    if (step == STEP_NONE && f.kind == PM_CROSS && us > pane_music_stats[PS_CROSS_MAX_US])
        pane_music_stats[PS_CROSS_MAX_US] = us;
    pm_probe((uint32_t)(still ? 4 : f.kind) | (now >> 10) << 8, us, (uint32_t)step << 24 | (step_us & 0xffffffu),
             f.alpha << 16 | (uint32_t)(f.kind == PM_ONE ? f.ax : f.bx) << 8 | (uint32_t)(f.kind == PM_ONE ? f.ay : f.by));
    if (still)
        return POLL_MS;
    wait = f.wait;
    if (pm.prep >= 0 && wait > PREP_WAIT_US)
        wait = PREP_WAIT_US;
    return (int)((wait + 999u) / 1000u);
}

COLD void pane_music_release(void)
{
    free_slots();
    uiart_close_file();
    if (!KEEP_COVERS)
        forget_kept();
    pm.stopped = 0;
    pane_music_stats[PS_RELEASES]++;
    pane_music_stats[PS_HEAP_RELEASED] = heap_free();
}
