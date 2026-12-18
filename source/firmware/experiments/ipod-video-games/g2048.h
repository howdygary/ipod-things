/* SPDX-License-Identifier: GPL-3.0-only */
/* 2048 for GaryOS (README.md): its screens, moves, save record and drawing into a 320 x 240 RGB565
 * frame. No firmware calls: games.c gives it the keys and shows its frames, and the host tests and
 * mockups use it as it is. The rules are Rockbox's (rockbox-2048/game.c). */
#ifndef G2048_HEADER
#define G2048_HEADER
#include <stdint.h>
#include "rockbox-2048/game.h"

#define G2048_W 320
#define G2048_H 240
#define G2048_TILE 48                   /* rockbox-2048/tiles.bmp: 48 x 48 */
#define G2048_TILES 18                  /* [0] the empty cell, [n] the tile 2^n, up to 131072 */
#define G2048_SAVE_BYTES 128

/* What a player does. Directions on the iPod: Menu up, Play/Pause down, Previous left, Next right. */
enum g2048_input {
    G2048_MENU, G2048_PLAY, G2048_PREV, G2048_NEXT, G2048_SELECT,
    G2048_WHEEL_BACK, G2048_WHEEL_ON,   /* one step of the wheel, anticlockwise or clockwise */
};

enum g2048_screen { G2048_PLAYING, G2048_PAUSED, G2048_OVER, G2048_WON };

struct g2048 {
    struct game game;                   /* the board, the score, the 2048 reached once */
    uint32_t best;
    uint8_t screen;                     /* enum g2048_screen */
    uint8_t row;                        /* the highlighted row of a dialog */
    uint8_t style;                      /* the look: 0 classic, 1 board on the right, 2 white */
    uint8_t pad;
};

/* What games.c does after an input (g2048_input's result). */
#define G2048_DRAW  1u                  /* draw and show the frame */
#define G2048_SAVE  2u                  /* write the save record */
#define G2048_CLOSE 4u                  /* back to the Games list */

/* The random numbers of the new tiles (xorshift32); any seed but 0. */
void g2048_seed(uint32_t seed);
/* A new board; the best score stays. */
void g2048_new(struct g2048 *g);
/* One input. A move shows each of its steps through frame(ctx) (draw and show, then wait a moment)
 * before the new tile; frame may be NULL. */
unsigned g2048_input(struct g2048 *g, enum g2048_input input, void (*frame)(void *ctx), void *ctx);
/* The whole frame. */
void g2048_draw(const struct g2048 *g, uint16_t *fb);

/* The save record (README.md, "Save file"): the board to resume (unless the game ended) and the
 * best score, little-endian, with a checksum. g2048_load returns 2 when it restored a board, 1 the
 * best score alone, 0 when the record is not one (the game stays as it was). */
void g2048_save(const struct g2048 *g, uint8_t out[G2048_SAVE_BYTES]);
int g2048_load(struct g2048 *g, const uint8_t in[G2048_SAVE_BYTES]);

/* The tile of a value: 0 for an empty cell, n for 2^n (at most G2048_TILES - 1). */
unsigned g2048_tile_index(uint32_t value);

#endif
