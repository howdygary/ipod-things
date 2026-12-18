/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow (coverflow.c): what the flip card (coverflow_card.c) and the other UI modules may use.
 *
 * Cover Flow shows over Apple's Albums list, which stays the focused, visible list under it: Apple's damage
 * is held back while Cover Flow shows (rows 0-23, Apple's title bar, are sent with Cover Flow's frames), the
 * list's timer is Cover Flow's frame timer, and the list's events come to coverflow.c first.
 *
 * A frame: cf_card_frame() is asked what the card needs; the covers are drawn (cfdraw.c) without the middle
 * one if the card hides it; the caption over them unless the card hides it; then cf_card_draw() draws over
 * the rows being drawn; then those rows go to the LCD. Frames come while anything moves (the covers, a card
 * that says busy) and stop at rest; cf_redraw() asks for one.
 *
 * Input: while Cover Flow shows, each key event (push, repeat, hold, release) and wheel event of the list
 * goes to cf_card_event() first; if it returns 1, Cover Flow does nothing more with it. Otherwise: the wheel
 * scrolls (one album per CF_WHEEL_TICKS raw positions, the rest kept either way), Select opens the middle
 * album's songs in Apple's list (fallback A), Menu closes Cover Flow (and from Music > Cover Flow, the Albums
 * list too), Play is Apple's. The weak defaults in coverflow.c take nothing and draw nothing. */
#ifndef COVERFLOW_H
#define COVERFLOW_H
#include <stdint.h>
#include "cfdraw.h"

#define CF_WHEEL_TICKS  4           /* raw wheel positions (96 a turn) per album: 24 albums a turn */

/* ---- Cover Flow, for the card and the other modules ---- */
int   cf_shown(void);               /* 1 while Cover Flow shows */
int  *cf_albums_list(void);         /* the Albums list under it */
int   cf_centre(void);              /* the album (uiart index) the covers rest at or go to */
int   cf_album_row(int album);      /* its row in the list under Cover Flow, -1 if that list has none */
void  cf_open_album_list(int album);/* fallback A: closes Cover Flow on the album's row; the caller then gives
                                     * Apple the push of Select (cf_try_list_event returns 0) */
void  cf_close(int send);           /* Apple's screen back (send: to the LCD now, else Apple sends it) */
void  cf_redraw(void);              /* a frame soon */
uint16_t *cf_framebuffer(void);     /* the LCD's framebuffer, 320 x 240 RGB565 (while Cover Flow shows) */
const uint16_t *cf_texture(int album);   /* the album's 128 x 128 texture (column after column) if loaded */
uint32_t cf_now(void);              /* microseconds */

/* ---- the card (coverflow_card.c) ---- */
typedef struct {
    int hide_middle;                /* 1: the middle album's cover is not drawn among the covers */
    int hide_caption;               /* 1: no caption */
    int y0, y1;                     /* rows the card draws in this frame (y0 >= y1: none) */
    int busy;                       /* 1: frames go on (the card is turning) */
} cf_card_state;

int  cf_card_event(int *ev, int type, int key);         /* 1: taken (key 0 for the wheel; ev[3] its ticks) */
void cf_card_frame(uint32_t now, cf_card_state *st);    /* before each frame; st comes zeroed */
void cf_card_draw(uint16_t *fb, int y0, int y1);         /* after the covers and the caption, rows [y0, y1) */
void cf_card_closed(void);                              /* Cover Flow closed (free the card's memory) */

/* a measurement point for the emulator (--enterlog=cf_probe): what in bits 0-7 and the time in units of
 * 1024 us above them, then three values */
void cf_probe(uint32_t what, uint32_t a, uint32_t b, uint32_t c);
#define CF_PROBE_OPEN   1           /* us to open (the first frame sent), us since the push, heap free */
#define CF_PROBE_FRAME  2           /* us, y0 << 16 | y1, centre << 16 | loads << 8 | caption */
#define CF_PROBE_LOAD   3           /* us, album | us of the read << 16, side (0 none, 255 failed) */
#define CF_PROBE_CLOSE  4           /* heap free, frames, why */
#define CF_PROBE_TABLE  5           /* us, albums, heap free before */
#define CF_PROBE_CAPTION 6          /* us, album, 0 */
#define CF_PROBE_WHEEL  7           /* the event's ticks, the ticks kept, the centre */
#define CF_PROBE_PREP   8           /* us of the open before its first frame (table, memory, tiles), slots */

#endif
