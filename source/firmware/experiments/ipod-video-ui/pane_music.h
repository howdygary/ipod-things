/* SPDX-License-Identifier: GPL-3.0-only */
/* The Music preview's timing, pan paths and crossfades (pane_music.c): integer functions without firmware
 * calls, so host tests run them (pane_music.test.c).
 *
 * The slideshow has a clock of its own (microseconds) that runs only while the preview is drawn and not
 * paused. Each cover has a life on that clock: a 0.7 s fade in from the cover before it (the first of a
 * showing comes at once, pm_show_start(), or from black, pm_advance()), 6.9 s alone, then a 0.7 s fade out
 * while the next one fades in; it pans all along, at a constant speed, by
 * whole pixels of its picture scaled to 1.18 times the pane's height. The pane shows two covers at a time
 * at most, from two slots (0 and 1); pm_advance() moves the show on, pm_plan() says what a frame shows and
 * when the next one is due. */
#ifndef PANE_MUSIC_H
#define PANE_MUSIC_H
#include <stdint.h>

#define PM_SOLO_US       6900000u                      /* a cover alone */
#define PM_FADE_US        700000u                      /* the crossfade */
#define PM_CYCLE_US      (PM_SOLO_US + PM_FADE_US)     /* from a cover's fade in to the next one's */
#define PM_LIFE_US       (PM_CYCLE_US + PM_FADE_US)    /* a cover's pan: fade in, alone, fade out */
#define PM_LIFE_MS       (PM_LIFE_US / 1000u)
#define PM_ZOOM_PERCENT  118                           /* the scaled cover's side: 1.18 the pane's height */
#define PM_DX_MIN        44                            /* the horizontal travel over a life, in pixels */
#define PM_DX_MAX        64
#define PM_DY_MAX        18                            /* the vertical travel: up to this, up or down */
#define PM_FADE_FRAME_US 50000u                        /* a crossfade's frames */
#define PM_WAIT_US       25000u                        /* while the first cover is prepared */

/* xorshift32 */
static inline uint32_t pm_rand(uint32_t *seed)
{
    uint32_t s = *seed ? *seed : 0x2545f491u;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return *seed = s;
}

/* The side of a cover scaled to fill a w x h pane, 1.18 times its longer side. */
static inline int pm_side(int w, int h)
{
    return ((w > h ? w : h) * PM_ZOOM_PERCENT + 50) / 100;
}

/* A cover's pan: the window (the pane's w x h) moves from (x0, y0) by (dx, dy) over PM_LIFE_US, inside a
 * region (rx, ry, rw x rh) of the cover scaled to side x side; only the region is scaled and kept. x0, y0
 * are relative to the region. */
typedef struct {
    int16_t rx, ry, rw, rh;
    int16_t x0, y0, dx, dy;
} pm_path;

/* The most pixels a region of a w x h pane has (its scaled buffer). */
static inline uint32_t pm_region_pixels(int w, int h)
{
    int side = pm_side(w, h), rw = w + PM_DX_MAX, rh = h + PM_DY_MAX;
    return (uint32_t)(rw < side ? rw : side) * (uint32_t)(rh < side ? rh : side);
}

/* A path from 32 random bits: mostly horizontal (dir > 0 to the right, < 0 to the left), its travel, slope
 * and place in the cover from rnd. */
static inline void pm_path_make(pm_path *p, uint32_t rnd, int side, int w, int h, int dir)
{
    int room_x = side - w, room_y = side - h, ax, ay, sx, sy;
    if (room_x < 0)
        room_x = 0;
    if (room_y < 0)
        room_y = 0;
    ax = PM_DX_MIN + (int)(((rnd & 0xffu) * (uint32_t)(PM_DX_MAX - PM_DX_MIN + 1)) >> 8);
    ay = (int)((((rnd >> 8) & 0xffu) * (uint32_t)(2 * PM_DY_MAX + 1)) >> 8) - PM_DY_MAX;
    if (ax > room_x)
        ax = room_x;
    if (ay > room_y)
        ay = room_y;
    if (ay < -room_y)
        ay = -room_y;
    sx = (int)((((rnd >> 16) & 0xffu) * (uint32_t)(room_x - ax + 1)) >> 8);
    sy = (int)((((rnd >> 24) & 0xffu) * (uint32_t)(room_y - (ay < 0 ? -ay : ay) + 1)) >> 8);
    p->rx = (int16_t)sx;
    p->ry = (int16_t)sy;
    p->rw = (int16_t)(w + ax);
    p->rh = (int16_t)(h + (ay < 0 ? -ay : ay));
    p->dx = (int16_t)(dir < 0 ? -ax : ax);
    p->dy = (int16_t)ay;
    p->x0 = (int16_t)(dir < 0 ? ax : 0);
    p->y0 = (int16_t)(ay < 0 ? -ay : 0);
}

/* round(a * t / PM_LIFE_MS), a >= 0, 0 <= t <= PM_LIFE_MS */
static inline int pm_part(int a, uint32_t t)
{
    return (int)((2u * (uint32_t)a * t + PM_LIFE_MS) / (2u * PM_LIFE_MS));
}

/* The window's place in the region at `t` microseconds of the cover's life (held at the path's ends). */
static inline void pm_path_at(const pm_path *p, uint32_t t, int *x, int *y)
{
    uint32_t ms = t >= PM_LIFE_US ? PM_LIFE_MS : t / 1000u;
    int ax = p->dx < 0 ? -p->dx : p->dx, ay = p->dy < 0 ? -p->dy : p->dy;
    *x = p->x0 + (p->dx < 0 ? -pm_part(ax, ms) : pm_part(ax, ms));
    *y = p->y0 + (p->dy < 0 ? -pm_part(ay, ms) : pm_part(ay, ms));
}

/* Microseconds from `t` until the window next moves a pixel along its main axis (at least 1); the frame
 * interval of a pan, about 130-190 ms. PM_LIFE_US once it is at the path's end. */
static inline uint32_t pm_path_wait(const pm_path *p, uint32_t t)
{
    uint32_t ax = (uint32_t)(p->dx < 0 ? -p->dx : p->dx), ay = (uint32_t)(p->dy < 0 ? -p->dy : p->dy);
    uint32_t d = ax > ay ? ax : ay, ms, k, next;
    if (!d || t >= PM_LIFE_US)
        return PM_LIFE_US;
    ms = t / 1000u;
    k = (2u * d * ms + PM_LIFE_MS) / (2u * PM_LIFE_MS);        /* the pixel it is on */
    if (k >= d)
        return PM_LIFE_US;
    next = ((2u * k + 1u) * PM_LIFE_MS + 2u * d - 1u) / (2u * d); /* the first ms of the next one */
    return next * 1000u > t ? next * 1000u - t : 1u;
}

/* The incoming cover's weight (0-256) at `t` microseconds into a crossfade: linear. */
static inline uint32_t pm_alpha(uint32_t t)
{
    return t >= PM_FADE_US ? 256u : (t * 256u + PM_FADE_US / 2u) / PM_FADE_US;
}

/* a to b by w (0: a, 32: b), RGB565: green spread to the upper half, one multiplication for the three channels
 * (each field has room above it for the borrow of a negative difference, which the mask then drops). */
static inline uint16_t pm_blend(uint32_t a, uint32_t b, uint32_t w)
{
    a = (a | a << 16) & 0x07e0f81fu;
    b = (b | b << 16) & 0x07e0f81fu;
    a = (a + (((b - a) * w) >> 5)) & 0x07e0f81fu;
    return (uint16_t)(a | a >> 16);
}

/* ---- the show: two slots, the cover on show and the one fading out ---- */

typedef struct {
    pm_path path[2];
    uint32_t t0[2];         /* the clock at the start of each slot's life (its fade in) */
    uint32_t ready_at[2];   /* the clock when each slot's picture was complete */
    uint8_t ready[2];       /* 1: the slot's picture is complete */
    int8_t cur;             /* the slot on show (fading in or alone); -1: none yet */
    uint8_t fading;         /* 1: the other slot is the cover before, fading out */
} pm_show;

static inline void pm_show_reset(pm_show *s)
{
    s->ready[0] = s->ready[1] = 0;
    s->cur = -1;
    s->fading = 0;
}

/* The slot the next picture may go into, or -1 (both hold pictures the show needs). */
static inline int pm_free_slot(const pm_show *s)
{
    if (s->cur < 0)
        return s->ready[0] ? -1 : 0;
    if (s->fading || s->ready[s->cur ^ 1])
        return -1;
    return s->cur ^ 1;
}

/* A slot's picture is complete at `clk`. */
static inline void pm_slot_ready(pm_show *s, int slot, uint32_t clk)
{
    s->ready[slot] = 1;
    s->ready_at[slot] = clk;
}

/* The show starts with slot `slot`'s complete picture at `clk`, at once (no fade in). */
static inline void pm_show_start(pm_show *s, int slot, uint32_t clk)
{
    s->ready[slot] = 1;
    s->ready_at[slot] = clk;
    s->cur = (int8_t)slot;
    s->t0[slot] = clk - PM_FADE_US;
    s->fading = 0;
}

/* Moves the show on to `clk`: the first cover comes in (fading in from black), a fade ends, the next cover
 * starts its fade. */
static inline void pm_advance(pm_show *s, uint32_t clk)
{
    int c = s->cur, n;
    if (c < 0) {
        if (s->ready[0]) {
            s->cur = 0;
            s->t0[0] = clk;
            s->fading = 0;
        }
        return;
    }
    n = c ^ 1;
    if (s->fading && clk - s->t0[c] >= PM_FADE_US) {
        s->fading = 0;
        s->ready[n] = 0;                 /* the cover before is gone: its slot is free */
    }
    if (!s->fading && s->ready[n] && (int32_t)(clk - s->t0[c]) >= (int32_t)PM_CYCLE_US) {
        uint32_t due = s->t0[c] + PM_CYCLE_US;
        s->t0[n] = (int32_t)(s->ready_at[n] - due) > 0 ? s->ready_at[n] : due;   /* late: from when it was ready */
        s->cur = (int8_t)n;
        s->fading = 1;
    }
}

enum { PM_BLACK, PM_FROM_BLACK, PM_ONE, PM_CROSS };

typedef struct {
    int kind;
    int a, ax, ay;          /* PM_ONE: the cover; PM_CROSS: the one fading out */
    int b, bx, by;          /* PM_FROM_BLACK, PM_CROSS: the one fading in */
    uint32_t alpha;         /* b's weight, 0-256 */
    uint32_t wait;          /* microseconds until the next frame */
} pm_frame;

/* What the pane shows at `clk` (after pm_advance), and when it next changes. */
static inline void pm_plan(const pm_show *s, uint32_t clk, pm_frame *f)
{
    int c = s->cur;
    uint32_t t;
    f->a = f->b = -1;
    f->ax = f->ay = f->bx = f->by = 0;
    f->alpha = 0;
    if (c < 0) {
        f->kind = PM_BLACK;
        f->wait = PM_WAIT_US;
        return;
    }
    t = (int32_t)(clk - s->t0[c]) > 0 ? clk - s->t0[c] : 0;
    if (t < PM_FADE_US) {
        f->b = c;
        pm_path_at(&s->path[c], t, &f->bx, &f->by);
        f->alpha = pm_alpha(t);
        f->wait = PM_FADE_US - t < PM_FADE_FRAME_US ? PM_FADE_US - t : PM_FADE_FRAME_US;
        if (s->fading) {
            f->kind = PM_CROSS;
            f->a = c ^ 1;
            pm_path_at(&s->path[c ^ 1], clk - s->t0[c ^ 1], &f->ax, &f->ay);
        } else {
            f->kind = PM_FROM_BLACK;
        }
        return;
    }
    f->kind = PM_ONE;
    f->a = c;
    pm_path_at(&s->path[c], t, &f->ax, &f->ay);
    f->wait = pm_path_wait(&s->path[c], t);
    if (t < PM_CYCLE_US && PM_CYCLE_US - t < f->wait)
        f->wait = PM_CYCLE_US - t;       /* the next cover's fade may start then */
}

#endif
