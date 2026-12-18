/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of GaryOS's 2048 (games.test.mjs builds and runs this): the moves and the screens of
 * g2048.c with Rockbox's rules, and its save record. With a file argument it loads that record (as
 * make-save.mjs writes it) and prints what it restored. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../g2048.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void set(struct g2048 *g, const uint32_t rows[4][4])
{
    int x, y;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            g->game.grid[x][y] = rows[y][x];
}

static int tiles(const struct g2048 *g)
{
    int x, y, n = 0;
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            n += g->game.grid[x][y] != 0;
    return n;
}

static int frames;
static void count_frame(void *ctx) { (void)ctx; frames++; }

static void moves(void)
{
    static const uint32_t row[4][4] = { { 2, 2, 2, 2 }, { 0 }, { 0 }, { 0 } };
    static const uint32_t stuck[4][4] = { { 2, 0, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 }, { 16, 0, 0, 0 } };
    struct g2048 g;
    memset(&g, 0, sizeof g);
    g2048_seed(1);
    set(&g, row);
    frames = 0;
    /* Previous slides left: 2 2 2 2 merges once per pair, and a new tile comes */
    CHECK(g2048_input(&g, G2048_PREV, count_frame, NULL) == G2048_DRAW);
    CHECK(g.game.grid[0][0] == 4 && g.game.grid[1][0] == 4);
    CHECK(g.game.score == 8 && g.best == 8);
    CHECK(tiles(&g) == 3);
    CHECK(frames >= 1 && frames <= 3);
    /* a move that changes nothing: no new tile, nothing to draw */
    memset(&g, 0, sizeof g);
    set(&g, stuck);
    CHECK(g2048_input(&g, G2048_PREV, NULL, NULL) == 0);
    CHECK(tiles(&g) == 4 && g.game.score == 0);
    /* Menu slides up, Play down, Next right */
    CHECK(g2048_input(&g, G2048_NEXT, NULL, NULL) == G2048_DRAW);
    CHECK(g.game.grid[3][0] == 2 && g.game.grid[3][3] == 16);
    memset(&g, 0, sizeof g);
    set(&g, stuck);
    CHECK(g2048_input(&g, G2048_PLAY, NULL, NULL) == 0);   /* the column is full and has no pair */
    CHECK(g2048_input(&g, G2048_MENU, NULL, NULL) == 0);
    /* the wheel does nothing on the board */
    CHECK(g2048_input(&g, G2048_WHEEL_ON, NULL, NULL) == 0 && g.screen == G2048_PLAYING);
}

static void endings(void)
{
    /* one move from the end: Play fills the last cell, and nothing can merge whatever tile comes */
    static const uint32_t last[4][4] = { { 2, 4, 8, 16 }, { 32, 64, 128, 256 }, { 2, 4, 8, 16 }, { 32, 64, 128, 0 } };
    static const uint32_t pair[4][4] = { { 1024, 1024, 0, 0 }, { 2, 4, 8, 16 }, { 32, 64, 128, 256 }, { 2, 4, 8, 16 } };
    struct g2048 g;
    int seed;
    for (seed = 1; seed <= 8; seed++) {
        memset(&g, 0, sizeof g);
        g2048_seed((uint32_t)seed);
        set(&g, last);
        CHECK(g2048_input(&g, G2048_PLAY, NULL, NULL) == (G2048_DRAW | G2048_SAVE));
        CHECK(g.screen == G2048_OVER && g.row == 0);
    }
    /* Menu on the end of a game leaves it; Quit too, both with a save */
    CHECK(g2048_input(&g, G2048_MENU, NULL, NULL) == (G2048_CLOSE | G2048_SAVE));
    CHECK(g2048_input(&g, G2048_NEXT, NULL, NULL) == G2048_DRAW && g.row == 1);
    CHECK(g2048_input(&g, G2048_NEXT, NULL, NULL) == 0 && g.row == 1);      /* two rows */
    CHECK(g2048_input(&g, G2048_SELECT, NULL, NULL) == (G2048_CLOSE | G2048_SAVE));
    /* New Game: a fresh board of two tiles; the best score stays */
    g.row = 0;
    g.best = 777;
    CHECK(g2048_input(&g, G2048_SELECT, NULL, NULL) == G2048_DRAW);
    CHECK(g.screen == G2048_PLAYING && tiles(&g) == 2 && g.game.score == 0 && g.best == 777);
    /* 2048 is reached once: the dialog, then Keep Going and no second dialog */
    memset(&g, 0, sizeof g);
    set(&g, pair);
    CHECK(g2048_input(&g, G2048_PREV, NULL, NULL) == (G2048_DRAW | G2048_SAVE));
    CHECK(g.screen == G2048_WON && g.game.already_won && g.game.grid[0][0] == 2048 && g.game.score == 2048);
    CHECK(g2048_input(&g, G2048_SELECT, NULL, NULL) == G2048_DRAW && g.screen == G2048_PLAYING);
    g.game.grid[0][0] = 1024;
    g.game.grid[1][0] = 1024;
    g.game.grid[2][0] = g.game.grid[3][0] = 0;
    CHECK(g2048_input(&g, G2048_PREV, NULL, NULL) == G2048_DRAW && g.screen == G2048_PLAYING);
}

static void pause_menu(void)
{
    struct g2048 g;
    memset(&g, 0, sizeof g);
    g2048_seed(5);
    g2048_new(&g);
    CHECK(tiles(&g) == 2);
    CHECK(g2048_input(&g, G2048_SELECT, NULL, NULL) == G2048_DRAW && g.screen == G2048_PAUSED && g.row == 0);
    CHECK(g2048_input(&g, G2048_WHEEL_BACK, NULL, NULL) == 0 && g.row == 0);
    CHECK(g2048_input(&g, G2048_WHEEL_ON, NULL, NULL) == G2048_DRAW && g.row == 1);
    CHECK(g2048_input(&g, G2048_WHEEL_ON, NULL, NULL) == G2048_DRAW && g.row == 2);
    CHECK(g2048_input(&g, G2048_WHEEL_ON, NULL, NULL) == 0 && g.row == 2);
    CHECK(g2048_input(&g, G2048_PLAY, NULL, NULL) == 0 && g.screen == G2048_PAUSED);
    CHECK(g2048_input(&g, G2048_SELECT, NULL, NULL) == (G2048_CLOSE | G2048_SAVE));   /* Quit */
    CHECK(g2048_input(&g, G2048_MENU, NULL, NULL) == G2048_DRAW && g.screen == G2048_PLAYING);  /* Menu: back */
    g2048_input(&g, G2048_SELECT, NULL, NULL);
    CHECK(g2048_input(&g, G2048_SELECT, NULL, NULL) == G2048_DRAW && g.screen == G2048_PLAYING);  /* Resume */
}

static void saves(void)
{
    static const uint32_t board[4][4] = { { 2, 0, 4, 0 }, { 0, 131072, 0, 8 }, { 16, 0, 0, 0 }, { 0, 0, 0, 2048 } };
    uint8_t rec[G2048_SAVE_BYTES], bad[G2048_SAVE_BYTES];
    struct g2048 g, h;
    memset(&g, 0, sizeof g);
    set(&g, board);
    g.game.score = 123456;
    g.game.already_won = 1;
    g.best = 200000;
    g2048_save(&g, rec);
    memset(&h, 0, sizeof h);
    CHECK(g2048_load(&h, rec) == 2);
    CHECK(!memcmp(h.game.grid, g.game.grid, sizeof g.game.grid) && h.game.score == 123456 &&
          h.game.already_won == 1 && h.best == 200000 && h.screen == G2048_PLAYING);
    /* a better best score on the iPod stays */
    h.best = 300000;
    CHECK(g2048_load(&h, rec) == 2 && h.best == 300000);
    /* a game that ended keeps only its best score */
    g.screen = G2048_OVER;
    g2048_save(&g, rec);
    memset(&h, 0, sizeof h);
    CHECK(g2048_load(&h, rec) == 1 && h.best == 200000 && tiles(&h) == 0);
    /* not a record: changed bytes, an impossible tile, another version */
    g.screen = G2048_PLAYING;
    g2048_save(&g, rec);
    memcpy(bad, rec, sizeof bad);
    bad[12] ^= 1;
    memset(&h, 0, sizeof h);
    CHECK(g2048_load(&h, bad) == 0 && h.best == 0 && tiles(&h) == 0);
    memcpy(bad, rec, sizeof bad);
    bad[4] = 2;
    CHECK(g2048_load(&h, bad) == 0);
    CHECK(g2048_tile_index(0) == 0 && g2048_tile_index(2) == 1 && g2048_tile_index(2048) == 11 &&
          g2048_tile_index(131072) == 17 && g2048_tile_index(262144) == 17);
}

static int load_file(const char *path)
{
    uint8_t rec[G2048_SAVE_BYTES];
    struct g2048 g;
    FILE *f = fopen(path, "rb");
    int x, y, r;
    if (!f || fread(rec, 1, sizeof rec, f) != sizeof rec) return 2;
    fclose(f);
    memset(&g, 0, sizeof g);
    r = g2048_load(&g, rec);
    printf("loaded=%d score=%u best=%u won=%u screen=%u board=", r, (unsigned)g.game.score, (unsigned)g.best,
           (unsigned)g.game.already_won, (unsigned)g.screen);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            printf("%u%s", (unsigned)g.game.grid[x][y], x < 3 ? "," : y < 3 ? "/" : "\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2)
        return load_file(argv[1]);
    moves();
    endings();
    pause_menu();
    saves();
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    puts("ok");
    return 0;
}
