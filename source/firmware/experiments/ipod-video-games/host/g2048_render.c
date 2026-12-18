/* SPDX-License-Identifier: GPL-3.0-only */
/* Host renderer of GaryOS's 2048 (render.mjs runs it): frames from the real drawing code (g2048.c)
 * with generic boards, as raw RGB565 files, and a labelled contact sheet of the looks.
 *   g2048_render OUTDIR      -> OUTDIR/<look>-<screen>.rgb565 (320 x 240), OUTDIR/sheet.rgb565 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../g2048.h"
#include "../g2048_font.h"

#define SHEET_GAP 16
#define SHEET_LABEL 28
#define COLS 3
#define ROWS 2

static const char *look_names[COLS] = { "A  CLASSIC", "B  BOARD RIGHT", "C  WHITE" };
static const char *look_files[COLS] = { "a-classic", "b-board-right", "c-white" };

static void sample(struct g2048 *g, int look)
{
    static const uint32_t board[4][4] = {        /* [y][x]: a generic game in progress */
        { 2, 4, 8, 16 }, { 32, 64, 128, 256 }, { 512, 1024, 2048, 4 }, { 0, 2, 0, 8 } };
    int x, y;
    memset(g, 0, sizeof *g);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++)
            g->game.grid[x][y] = board[y][x];
    g->game.score = 20480;
    g->game.already_won = 1;
    g->best = 35764;
    g->style = (uint8_t)look;
}

static int write_raw(const char *dir, const char *name, const uint16_t *px, int w, int h)
{
    char path[1024];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s.rgb565", dir, name);
    if (!(f = fopen(path, "wb"))) return -1;
    fwrite(&w, 4, 1, f);
    fwrite(&h, 4, 1, f);
    fwrite(px, 2, (size_t)w * h, f);
    return fclose(f);
}

static void label(uint16_t *px, int w, int x, int y, const char *s)
{
    for (; *s; s++, x += 12) {
        int g = 0, r, k, a, b;
        while (g2048_chars[g] && g2048_chars[g] != *s) g++;
        if (!g2048_chars[g]) continue;
        for (r = 0; r < 7; r++)
            for (k = 0; k < 5; k++)
                if (g2048_glyphs[g][r] & (16 >> k))
                    for (a = 0; a < 2; a++)
                        for (b = 0; b < 3; b++) px[(y + r * 2 + a) * w + x + k * 2 + b] = 0x0000;
    }
}

int main(int argc, char **argv)
{
    static uint16_t fb[G2048_W * G2048_H];
    const int sw = COLS * G2048_W + (COLS + 1) * SHEET_GAP;
    const int sh = ROWS * (G2048_H + SHEET_LABEL) + (ROWS + 1) * SHEET_GAP;
    static const struct { const char *name; uint8_t screen, row; } screens[] = {
        { "playing", G2048_PLAYING, 0 }, { "paused", G2048_PAUSED, 1 },
        { "over", G2048_OVER, 0 }, { "won", G2048_WON, 0 } };
    uint16_t *sheet;
    struct g2048 g;
    int look, s, y;
    if (argc != 2) { fprintf(stderr, "usage: g2048_render OUTDIR\n"); return 2; }
    sheet = malloc((size_t)sw * sh * 2);
    for (y = 0; y < sw * sh; y++) sheet[y] = 0xffff;
    for (look = 0; look < COLS; look++)
        for (s = 0; s < 4; s++) {
            char name[64];
            sample(&g, look);
            g.screen = screens[s].screen;
            g.row = screens[s].row;
            g2048_draw(&g, fb);
            snprintf(name, sizeof name, "%s-%s", look_files[look], screens[s].name);
            if (write_raw(argv[1], name, fb, G2048_W, G2048_H)) return 1;
            if (s < ROWS) {
                int x0 = SHEET_GAP + look * (G2048_W + SHEET_GAP);
                int y0 = SHEET_GAP + s * (G2048_H + SHEET_LABEL + SHEET_GAP);
                label(sheet, sw, x0, y0, look_names[look]);
                for (y = 0; y < G2048_H; y++)
                    memcpy(sheet + (y0 + SHEET_LABEL + y) * sw + x0, fb + y * G2048_W, G2048_W * 2);
            }
        }
    return write_raw(argv[1], "sheet", sheet, sw, sh) ? 1 : 0;
}
