/* SPDX-License-Identifier: GPL-3.0-only */
/* The split main menu's pane (splitpane.c): the image a preview draws into, and drawing helpers a preview
 * module (pane_music.c) may use. Everything runs on the UI task, inside Apple's timer events and draws.
 *
 * The Music preview (pane_music.c) implements, for the rows Music, Playlists, Artists, Albums, Songs, … and
 * any row splitpane.c does not know (panedraw.c pane_preview_of):
 *   int pane_music_draw(pane_image *im, uint32_t now_us, int start)
 *     Draw the whole picture (im->w x im->h, 160 x 240: rows 0-23 show beside the half-width title bar) for
 *     the time now_us (FW_USEC_NOW). start is 1 for the first frame of each showing (the main menu comes on
 *     screen, or Music slides in), 0 after. Return the milliseconds until the next frame (the pane's timer
 *     calls again then, ~25 ms at the soonest), 0 for a still picture, or -1 to have splitpane.c draw its
 *     placeholder. splitpane.c adds the list's shadow, the slide-in and the screen updates.
 *   void pane_music_release(void)
 *     The main menu left the screen (or the pane let its images go): free what the preview holds.
 * Their weak defaults (uiweak.c) give the placeholder. Keep one frame short: it runs in the UI task. */
#ifndef SPLITPANE_H
#define SPLITPANE_H
#include <stdint.h>

/* A preview's image: RGB565 pixels in rows, and Apple's graphics context on them (text, blits). */
struct pane_image {
    uint16_t *px;
    int stride;                 /* pixels from one row to the next */
    int w, h;                   /* 160 x 240: the pane's full height */
    void *gc;
};
typedef struct pane_image pane_image;

#define PANE_ALIGN_LEFT   0
#define PANE_ALIGN_CENTRE 1
#define PANE_ALIGN_RIGHT  2

/* Colours are 0xRRGGBB. */
uint16_t pane_rgb565(uint32_t rgb);
/* Rows y0..y1-1 from `top` to `bottom`, dithered. */
void pane_gradient(pane_image *im, int y0, int y1, uint32_t top, uint32_t bottom);
/* Apple's Podium Sans at `size` (14, 16, 18, …) between x0 and x1, centred between top and bottom; a text too
 * wide for its line ends with an ellipsis. */
void pane_text(pane_image *im, const char *utf8, int x0, int x1, int top, int bottom, int size, uint32_t rgb,
               int align);
/* The tile of a song without art: a blue square with a white double note (as Cover Flow's). */
void pane_note_tile(pane_image *im, int x, int y, int side);
/* RGB565 pixels scaled (bilinear) into a side x side square at x, y. */
void pane_put_scaled(pane_image *im, int x, int y, int side, const uint16_t *src, int sw, int sh, int sstride);
/* The number of songs in the library, 0 if none. */
unsigned pane_song_count(void);

#endif
