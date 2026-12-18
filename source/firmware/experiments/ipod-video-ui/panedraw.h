/* SPDX-License-Identifier: GPL-3.0-only */
/* The split main menu's pixel work (panedraw.c): anti-aliased shapes in RGB565, the pane's composition under
 * the list's shadow, the slide-in, the row-to-preview map and the previews' pictures. No firmware calls, so
 * host tests run it (panedraw.test.c). Coordinates of shapes are in 1/16 pixel unless named in pixels. */
#ifndef PANEDRAW_H
#define PANEDRAW_H
#include <stdint.h>
#include "splitpane.h"

#define PANE_SHADOW 24                      /* the list's shadow on the pane, in pixels */

/* The previews, by main menu row. */
enum { PV_NONE, PV_MUSIC, PV_PHOTOS, PV_VIDEOS, PV_EXTRAS, PV_SETTINGS, PV_SHUFFLE, PV_NOW_PLAYING };

/* A main menu row's preview from its label (Menu 24094); a row this list does not know shows Music. */
int pane_preview_of(int16_t label);

void pane_circle(pane_image *im, int cx, int cy, int r, uint32_t rgb);
/* Pixels x0..x1-1, y0..y1-1, corners of radius `rad` pixels. */
void pane_round_rect(pane_image *im, int x0, int y0, int x1, int y1, int rad, uint32_t rgb);
/* Through n (≤ 9) points with round ends and joins, `half` each side. */
void pane_polyline(pane_image *im, const int *pts, int n, int half, uint32_t rgb);
/* A union of convex polygons, clockwise on the screen: `sizes` gives each polygon's points, ending with 0. */
void pane_polygons(pane_image *im, const int *pts, const uint8_t *sizes, uint32_t rgb);
/* From `from` to `to` away from the centre at `degrees` clockwise from 12. */
void pane_ray(pane_image *im, int cx, int cy, int degrees, int from, int to, int half, uint32_t rgb);

/* The pictures of the previews, centred on cx (pixels). */
void pane_empty_icon(pane_image *im, int cx, int cy, int photo);
void pane_clock_face(pane_image *im, int cx, int cy, int radius);
void pane_clock_hands(pane_image *im, int cx, int cy, int seconds_of_day);
void pane_ipod_icon(pane_image *im, int cx, int top);
void pane_storage_bar(pane_image *im, int cx, int top, int used_of_124);
void pane_shuffle_sign(pane_image *im, int cx, int cy);

/* The shadow's brightness by column, of 32: 1 - 0.28 (1 - x / 24)^2. */
void pane_shade(uint8_t shade[PANE_SHADOW]);
/* `out` columns x0..x1-1 (from `off` on), rows y0..y1-1: `img` moved `off` pixels to the right, shaded. */
void pane_compose(pane_image *out, const pane_image *img, const uint8_t *shade, int off, int x0, int y0, int x1, int y1);
void pane_copy16(uint16_t *d, const uint16_t *s, int n);
/* The incoming preview's distance from its place, in pixels of w: quintic ease-out over `duration`. */
int pane_slide_offset(uint32_t elapsed, uint32_t duration, int w);
/* Black-on-white text in `mask` (rows 0..mask->h-1, columns x0..x1-1) as the coverage, channel by channel,
 * with which `rgb` covers `im`, `shift` rows lower. */
void pane_text_blend(pane_image *im, const pane_image *mask, int x0, int x1, int shift, uint32_t rgb);

#endif
