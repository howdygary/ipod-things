/* SPDX-License-Identifier: GPL-3.0-only */
/* The iPod classic's main-menu title bar on Apple's firmware 1.3. While the
 * main menu is the settled screen, the title bar covers the list half only - "iPod" at the left, Apple's
 * play/pause, lock and busy icons and the battery at the half's end - and the pane's top 24 rows fill
 * x 160-319, so the pane runs the full height. Every other screen, and every push or pop, keeps Apple's
 * full-width title bar.
 *
 * How it works (this experiment's disassembly of package 13):
 *  - Apple draws all views into the screen bitmap (display info 0x10883614 + 0x20, whose pixels are the
 *    layer framebuffer). A drawing pass locks the bitmap (0x10a450); each primitive reports the rectangle it
 *    has just written to the damage callback with zero = 1 (0x121b90, 0x11aafc, 0xc0240); the last unlock
 *    (0x1053e4) reports the merged rectangles again with zero = 0, then calls the end-of-drawing callback
 *    0xc3004, which flushes the dirty rows to the LCD. 0x17eeb0 registers both from literals: 0x17ef8c
 *    (damage 0x17ef98) and 0x17ef94 (end 0xc3004).
 *  - The title bar (View 24506 in the title layer 24069, y 0-23) is a sibling of the screens (View 24085,
 *    class 0x2f00, y 24-239). A push or pop draws the new title at once and slides the two screens below
 *    y 24 (0x202d0c); stack + 0xb0 is set while it runs (0x2028d0, cleared by 0x202100), + 0x108 is the
 *    incoming screen and + 0x218 its rectangle in the current frame.
 *  - title_before_flush, called just before Apple's flush, takes Apple's rows 0-23 as a shadow when the
 *    main menu settles, writes the half bar built from it and adds rows 0-23 to the flushed rows; once the
 *    main menu is no longer settled it puts the shadow back. While the half bar shows, title_try_damage
 *    copies each of Apple's draws in rows 0-23 into the shadow at its zero = 1 report (the pixels are
 *    Apple's then). Rows 0-23 change only between the end of a pass and its flush, so the LCD never shows
 *    an unfinished bar, and while Apple's bar shows they are Apple's own pixels. */
#include <stddef.h>
#include "uihooks.h"

void *memcpy(void *d, const void *s, size_t n);

#ifndef TITLE_LOG
#define TITLE_LOG 0                                 /* 1 (lab only): a ring of events, read with the emulator's --dump */
#endif

#define ROWS        24                              /* the title bar */
#define HALF        160                             /* the list half */
#define SCREEN_W    320
#define DITHER      20                              /* picture 24379 (the bar) repeats every 20 px in each row */
#define ID_TITLE    0x5fbc                          /* Str 24508: the title label */
#define ID_GROUP    0xfee3                          /* View -285: the title's group in the bar */
#define ID_BAR      0x5fba                          /* View 24506: Apple's standard title bar */
#define ID_STACK    0x5e15                          /* View 24085: the screens */
#define ID_MENU     0x5f6e                          /* View 24430: the main menu */
#define STACK_MOVING 0xb0                           /* byte: a push or pop runs */
#define STACK_INCOMING 0x108                        /* the screen that comes in */
#define STACK_IN_RECT 0x218                         /* its rectangle in this frame: top, left, bottom, right */
#define SCREEN      ((volatile uint32_t *)0x10883634u)   /* the screen bitmap: [1] pixels, [2] row bytes, [3] bits, [5] format */
#define TITLE_LEFT  6                               /* where the classic's "iPod" starts */
#define BATTERY_MARGIN 6                            /* Apple's battery ends 6 px before the bar's end */
#define ICON_GAP    4

enum { DRAWN_TITLE = 1, DRAWN_PANE = 2 };

static char *bar, *stack, *menu;                    /* Apple's views, learnt from the title label */
static uint16_t *shadow;                            /* while the half bar shows: Apple's rows 0-23 (320 px) */
static int session, drawn, shown, progressed, win = -1;
static short ext[6];                                /* the ink columns of the title, left icons, battery */

#if TITLE_LOG
#define LOG_N 1024
volatile uint32_t title_log[4 * LOG_N + 16] = { 0x544c4f47 };   /* 'TLOG', [1] next record, [2..] counters */
static void log4(uint32_t tag, uint32_t a, uint32_t b)
{
    uint32_t i = title_log[1]++ % LOG_N, *p = (uint32_t *)&title_log[16 + 4 * i];
    p[0] = FW_USEC_NOW;
    p[1] = tag;
    p[2] = a;
    p[3] = b;
}
#define LOG(tag, a, b) log4(tag, (uint32_t)(a), (uint32_t)(b))
#define COUNT(i) (title_log[2 + (i)]++)
#define NOW() FW_USEC_NOW
#else
#define LOG(tag, a, b) ((void)0)
#define COUNT(i) ((void)0)
#define NOW() 0u
#endif

static char *parent(char *v) { return *(char **)(v + FW_VIEW_PARENT); }
static unsigned eid(char *v) { return *(uint16_t *)(v + FW_VIEW_ELEMENT_ID); }
static int visible(char *v) { return (*(uint32_t *)(v + FW_VIEW_FLAGS) & 0x1800) == 0x800; }
static int moving(void) { return stack && *(volatile uint8_t *)(stack + STACK_MOVING); }

static char *child(char *v, unsigned id)
{
    char **kids = *(char ***)(v + FW_VIEW_CHILDREN);
    int n = *(int *)(v + FW_VIEW_CHILD_COUNT), k;
    for (k = 0; kids && k < n; k++)
        if (kids[k] && eid(kids[k]) == id)
            return kids[k];
    return 0;
}

static uint16_t *screen(int *stride)
{
    if (SCREEN[3] != 16 || (SCREEN[5] & 0xdfff) != 0x565 || !SCREEN[1])
        return 0;
    *stride = (int)SCREEN[2] / 2;
    return (uint16_t *)SCREEN[1];
}

/* From the title label of Apple's standard bar: the bar, the screens and the main menu (and the shadow). */
static void learn(char *label)
{
    char *group = parent(label), *b, *layer, *root, *s, *m;
    if (!group || eid(group) != ID_GROUP || !(b = parent(group)) || eid(b) != ID_BAR)
        return;
    if (!(layer = parent(b)) || !(root = parent(layer)) || !(s = child(root, ID_STACK)) || !(m = child(s, ID_MENU)))
        return;
    if (!shadow && !(shadow = ui_alloc(ROWS * SCREEN_W * 2)))
        return;
    if (b != bar || m != menu)
        LOG('L', b, m);
    bar = b;
    stack = s;
    menu = m;
}

static int settled(void)
{
    return bar && visible(bar) && visible(parent(bar)) && !moving() && visible(menu);
}

/* The last frame of a push or pop into the main menu: the incoming screen has reached x 0-320 after it
 * moved. 0x2028fc draws that frame before 0x202100 ends the move, so the bar changes with it. */
static int last_frame_into_menu(void)
{
    const int32_t *r = (const int32_t *)(stack + STACK_IN_RECT);
    if (!moving()) {
        progressed = 0;
        return 0;
    }
    if (r[1] != 0) {
        progressed = 1;
        return 0;
    }
    return progressed && r[3] == SCREEN_W && *(char **)(stack + STACK_INCOMING) == menu;
}

/* Apple's fresh pixels of rows 0-23 inside r, into the shadow. */
static void save(const fw_rect *r)
{
    int stride, y, top = r->top < 0 ? 0 : r->top, bottom = r->bottom > ROWS ? ROWS : r->bottom;
    int left = r->left < 0 ? 0 : r->left, right = r->right > SCREEN_W ? SCREEN_W : r->right;
    uint16_t *fb = screen(&stride);
    if (!fb || left >= right)
        return;
    for (y = top; y < bottom; y++)
        memcpy(shadow + y * SCREEN_W + left, fb + y * stride + left, (unsigned)(right - left) * 2);
}

/* A clean 20-px window of the bar's picture: two windows near the ends that agree hold no title. */
static int clean_window(void)
{
    static const short pairs[][2] = { { 40, 260 }, { 60, 240 }, { 80, 220 } };
    unsigned p;
    int y, k;
    for (p = 0; p < sizeof pairs / sizeof pairs[0]; p++) {
        for (y = 0; y < ROWS; y++) {
            for (k = 0; k < DITHER; k++)
                if (shadow[y * SCREEN_W + pairs[p][0] + k] != shadow[y * SCREEN_W + pairs[p][1] + k])
                    break;
            if (k < DITHER)
                break;
        }
        if (y == ROWS)
            return pairs[p][0];
    }
    return -1;
}

/* The first and last columns in [from, to) where the shadow differs from the clean picture (ink). */
static void ink(int from, int to, short *range)
{
    int x, y, p = from % DITHER;
    range[0] = range[1] = -1;
    for (x = from; x < to; x++) {
        const uint16_t *s = shadow + x, *bg = shadow + win + p;
        for (y = 0; y < ROWS - 1; y++)
            if (s[y * SCREEN_W] != bg[y * SCREEN_W])
                break;
        if (y < ROWS - 1) {
            if (range[0] < 0)
                range[0] = (short)x;
            range[1] = (short)x;
        }
        if (++p == DITHER)
            p = 0;
    }
}

/* Copies the ink of the shadow's columns range[0..1] to the screen moved by dx, clipped to [lo, hi). */
static void move_ink(uint16_t *fb, int stride, const short *range, int dx, int lo, int hi)
{
    int x, y, p;
    if (range[0] < 0)
        return;
    p = range[0] % DITHER;
    for (x = range[0]; x <= range[1]; x++) {
        const uint16_t *s = shadow + x, *bg = shadow + win + p;
        if (++p == DITHER)
            p = 0;
        if (x + dx < lo || x + dx >= hi)
            continue;
        for (y = 0; y < ROWS - 1; y++)
            if (s[y * SCREEN_W] != bg[y * SCREEN_W])
                fb[y * stride + x + dx] = s[y * SCREEN_W];
    }
}

/* The half bar over x 0-159 from the shadow: the bar's picture, the title moved to the left, the battery
 * with Apple's margin at the half's end and the left icons (x 2-38 in Apple's bar) just before it.
 * 0: the shadow has no clean picture window (a title over 120 px wide). */
static int compose_left(uint16_t *fb, int stride)
{
    int x, y, p, right = HALF - BATTERY_MARGIN, dx;
    if ((win = clean_window()) < 0)
        return 0;
    ink(40, SCREEN_W - 40, ext);
    ink(0, 40, ext + 2);
    ink(SCREEN_W - 40, SCREEN_W, ext + 4);
    for (y = 0; y < ROWS; y++) {
        const uint16_t *bg = shadow + y * SCREEN_W + win;
        uint16_t *out = fb + y * stride;
        for (x = 0, p = 0; x < HALF; x++) {
            out[x] = bg[p];
            if (++p == DITHER)
                p = 0;
        }
    }
    if (ext[4] >= 0) {
        move_ink(fb, stride, ext + 4, HALF - SCREEN_W, 0, HALF);
        right = ext[4] + HALF - SCREEN_W;
    }
    if (ext[2] >= 0) {
        dx = right - ICON_GAP - ext[3] - 1;
        move_ink(fb, stride, ext + 2, dx, 0, right);
        right = ext[2] + dx;
    }
    move_ink(fb, stride, ext, TITLE_LEFT - ext[0], TITLE_LEFT, right - ICON_GAP);
    return 1;
}

static void restore(uint16_t *fb, int stride)
{
    int y;
    for (y = 0; y < ROWS; y++)
        memcpy(fb + y * stride, shadow + y * SCREEN_W, SCREEN_W * 2);
}

/* While Apple's bar shows, the framebuffer's rows 0-23 are Apple's: they become the shadow. */
static void snapshot(const uint16_t *fb, int stride)
{
    int y;
    for (y = 0; y < ROWS; y++)
        memcpy(shadow + y * SCREEN_W, fb + y * stride, SCREEN_W * 2);
}

/* Adds rows 0-23 to the rows that Apple's flush sends (0x17ef98 binds the layer first if it must). */
static void flush_rows(void)
{
    fw_rect r = { 0, 0, ROWS, SCREEN_W };
    fw_display_damage(0, &r, 0);
}

int title_try_label_draw(void *view, const char *text, void *a3)
{
    (void)text; (void)a3;
    if (eid(view) == ID_TITLE)
        learn(view);
    return 0;
}

int title_try_damage(void *unused, fw_rect *r, int zero, int *ret)
{
    (void)unused; (void)ret;
    if (shown && r->top < ROWS && r->bottom > r->top && r->right > r->left) {
        if (zero || !session) {                     /* zero = 0 inside a pass repeats saved rectangles */
            save(r);
            drawn |= DRAWN_TITLE;
        }
        LOG('D', r->top << 16 | (r->left & 0xffff), (r->bottom << 16 | (r->right & 0xffff)) | (uint32_t)zero << 31);
    }
    if (r->bottom > ROWS && r->right > HALF)
        drawn |= DRAWN_PANE;
    if (zero)
        session = 1;
    return 0;
}

void title_before_flush(void)
{
    int now, stride;
    uint16_t *fb;
    uint32_t t0 = NOW();
    (void)t0;
    COUNT(1);
    if (ui_split_menu_on && shadow && (fb = screen(&stride))) {
        now = last_frame_into_menu();
        now = settled() || now;
        if (now && (!shown || drawn)) {
            int pane_only = shown && !(drawn & DRAWN_TITLE);
            if (!shown)
                snapshot(fb, stride);               /* Apple's bar is all of rows 0-23 now */
            if ((pane_only || compose_left(fb, stride)) && split_pane_top(fb + HALF, stride, SCREEN[5] & 0x2000)) {
                flush_rows();
                shown = 1;
                COUNT(2);
                LOG(pane_only ? 'P' : 'C', NOW() - t0, ext[0] << 16 | (ext[2] & 0xffff));
            } else {
                restore(fb, stride);                    /* no clean picture or no pane rows: Apple's bar */
                flush_rows();
                shown = 0;
            }
        } else if (!now && shown) {
            restore(fb, stride);
            flush_rows();
            shown = 0;
            COUNT(3);
            LOG('R', NOW() - t0, drawn);
        }
        LOG('F', now | shown << 1 | drawn << 2 | session << 4, moving());
    }
    session = 0;
    drawn = 0;
}
