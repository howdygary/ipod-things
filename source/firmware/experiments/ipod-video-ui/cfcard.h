/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow's flip card as the iPod classic shows it: the album's songs on the back of its cover. Pure code
 * (no firmware calls): coverflow_card.c draws and turns the card with it; the host tests run it (cfcard.test.c).
 *
 * The card is CARD_SIDE x CARD_SIDE texels, column after column (texel (x, y) at x * CARD_SIDE + y), the layout
 * cf_draw_quad() turns. Flat, it shows 1:1 at columns 32-287 from row 27, under Apple's title bar, to the
 * screen's foot. Its places are a stock iPod classic 2.0.5's as RockWheel measured them on the Video (design
 * reference only: RockWheel apps/plugins/pictureflow/pictureflow.c, panel_places()): a 1-texel edge, a head of
 * 42 rows with the album and its artist, a rule of 2, then the songs in rows of 24 from card row 45 (screen
 * row 72), seven of them on the screen, their text 12 from the inside of the edge. The head and the selected
 * row have the gradient of Apple's list highlight (sampled from firmware 1.3's lists in the emulator), the
 * edge and the rule the owner's mockup's colours.
 *
 * The turn (CARD_FLIP_US): the cover's right edge comes forward and sweeps to the left; past the quarter turn
 * the card's back shows. The face goes from the cover's place (z 72.5, 128 px) to the card's (z 116.25:
 * 160 x 70 / (160 - z) = 256 px), its middle row straight from the cover's to the card's (row 155), all on a
 * smoothstep ease; the turn back plays it backwards. */
#ifndef CFCARD_H
#define CFCARD_H
#include <stdint.h>
#include "cfdraw.h"

#define CARD_SIDE       256
#define CARD_X          32              /* the flat card's place on the screen */
#define CARD_Y          27
#define CARD_HEAD       42              /* the head's rows, inside the edge */
#define CARD_RULE       2
#define CARD_ROW        24              /* a song's rows */
#define CARD_LIST       (1 + CARD_HEAD + CARD_RULE)    /* 45: the card row of the first song row */
#define CARD_SHOWN      7               /* song rows on the screen when flat (screen rows 72-239) */
#define CARD_SLOTS      9               /* song rows on the card: the ninth is cut by the edge */
#define CARD_PAD        12              /* the text from the inside of the edge */
#define CARD_TEXT_X0    (1 + CARD_PAD)  /* 13 */
#define CARD_TEXT_X1    (CARD_SIDE - 1 - CARD_PAD)     /* 243: the end of a length */
#define CARD_GAP        8               /* between a song's name and its length */
#define CARD_Z          (465 * CF_ONE / 4)             /* 116.25 */
#define CARD_MIDDLE     (CARD_Y + CARD_SIDE / 2)       /* 155: the flat card's middle row */
#define CARD_FLIP_US    390000u

/* colours, 0xRRGGBB */
#define CARD_EDGE       0xbdbdbdu
#define CARD_EDGE_TOP   0x9db9e0u
#define CARD_RULE_RGB   0x1d4f9eu
#define CARD_HL_LINE    0x2965d6u       /* Apple's highlight: its first row, then a gradient */
#define CARD_HL_TOP     0x5a9aefu
#define CARD_HL_FOOT    0x2866d4u
#define CARD_ARTIST_RGB 0xdde8ffu       /* the artist in the head */

/* ---- the turn ---- */
int32_t card_ease(int32_t p);           /* smoothstep of a Q16 progress */
/* The face at eased progress e (Q16, 0 the cover, CF_ONE the card) from the cover's pose when the turn began:
 * its pose and its lift for cf_draw_quad() (units, Q16). */
void card_pose(const cf_pose *from, int32_t e, cf_pose *p, int32_t *lift);

/* ---- the list ---- */
/* The first song shown with `sel` highlighted, the list having shown `top` first, as Apple's lists scroll. */
int card_scroll(int sel, int top, int count);

/* A song's place in Apple's order of an album (GaryOS's sync writes Apple's album index so: foldersync
 * libsync.c, sort_fields "LDNT"): disc, track number, title without case, then the database's order. */
typedef struct {
    void *track;
    const uint16_t *title;              /* UTF-16 */
    int units;
    uint16_t disc, number;
    int index;                          /* in the database */
} card_key;
int  card_compare(const card_key *a, const card_key *b);
void card_sort(card_key *keys, int n);

/* "m:ss", or "h:mm:ss" from an hour, of a length in ms (whole seconds); returns its length. */
int card_length_text(uint32_t ms, char *out);

/* ---- the pictures ---- */
uint16_t card_rgb565(uint32_t rgb);
/* The card without text: the edge, the head's gradient, the rule, and white song rows. */
void card_ground(uint16_t *card);
/* Song row `slot` without text: white, or Apple's highlight. */
void card_row_ground(uint16_t *card, int slot, int selected);
/* Text drawn black on white in `mask` (RGB565 rows of `stride`): its columns [x0, x1) and rows [m0, m1) at card
 * row y0 on: copied (on white ground), or `rgb` laid over the card by the text's coverage, channel by
 * channel. */
void card_text(uint16_t *card, const uint16_t *mask, int stride, int x0, int x1, int m0, int m1, int y0,
               int copy, uint32_t rgb);
/* Song row `slot` highlighted from its plain pixels (kept in `saved`, CARD_ROW x CARD_SIDE), or back. */
void card_select(uint16_t *card, int slot, uint16_t *saved);
void card_unselect(uint16_t *card, int slot, const uint16_t *saved);
/* The song rows moved `n` rows up (n > 0) or down; the bottom edge stays. */
void card_shift(uint16_t *card, int n);
/* The flat card's pixels for the screen's rows [y0, y1) (rows 27-239 hold it) into the framebuffer, through a
 * strip of 8 columns: the card is in columns, the screen in rows. */
void card_to_screen(const uint16_t *card, uint16_t *fb, int y0, int y1);

#endif
