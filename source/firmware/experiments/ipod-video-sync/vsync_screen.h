/* SPDX-License-Identifier: GPL-3.0-only */
/* The progress screen of the iPod Video music sync: "Updating Library" with what it is doing and a
 * bar, and the notice after a sync that left songs out or could not update the library (its lines
 * from vsync_report.h), drawn with this experiment's own 5 x 9 font (this file's glyphs; 2 rows
 * for descenders) into
 * the CPU framebuffer of the display's layer 0 (RGB565, 320 x 240) and shown with the firmware's
 * bind, update and flush, as its full update 0x169718 does. Pure drawing here (host-testable);
 * vsync.c does the showing. */
#ifndef VSYNC_SCREEN_H
#define VSYNC_SCREEN_H
#include <stdint.h>

#define VS_W 320
#define VS_H 240
#define VS_WHITE 0xffffu
#define VS_BLACK 0x0000u
#define VS_GREY  0x8410u
#define VS_BLUE  0x2b9fu

/* 9 rows of 5 bits per glyph (7 above the baseline, 2 for descenders), the leftmost pixel in bit 4. */
static const char vs_chars[] = "0123456789ULCASabcdefghiklmnoprstuvwy ,.MNTFPGORHEI";
static const uint8_t vs_glyphs[][9] = {
    { 14, 17, 19, 21, 25, 17, 14 }, { 4, 12, 4, 4, 4, 4, 14 }, { 14, 17, 1, 2, 4, 8, 31 },
    { 31, 2, 4, 2, 1, 17, 14 }, { 2, 6, 10, 18, 31, 2, 2 }, { 31, 16, 30, 1, 1, 17, 14 },
    { 6, 8, 16, 30, 17, 17, 14 }, { 31, 1, 2, 4, 8, 8, 8 }, { 14, 17, 17, 14, 17, 17, 14 },
    { 14, 17, 17, 15, 1, 2, 12 },
    { 17, 17, 17, 17, 17, 17, 14 },     /* U */
    { 16, 16, 16, 16, 16, 16, 31 },     /* L */
    { 14, 17, 16, 16, 16, 17, 14 },     /* C */
    { 14, 17, 17, 31, 17, 17, 17 },     /* A */
    { 15, 16, 16, 14, 1, 1, 30 },       /* S */
    { 0, 0, 14, 1, 15, 17, 15 },        /* a */
    { 16, 16, 22, 25, 17, 17, 30 },     /* b */
    { 0, 0, 14, 16, 16, 17, 14 },       /* c */
    { 1, 1, 13, 19, 17, 17, 15 },       /* d */
    { 0, 0, 14, 17, 31, 16, 14 },       /* e */
    { 6, 9, 8, 28, 8, 8, 8 },           /* f */
    { 0, 0, 15, 17, 17, 17, 15, 1, 14 }, /* g */
    { 16, 16, 22, 25, 17, 17, 17 },     /* h */
    { 4, 0, 12, 4, 4, 4, 14 },          /* i */
    { 16, 16, 18, 20, 24, 20, 18 },     /* k */
    { 12, 4, 4, 4, 4, 4, 14 },          /* l */
    { 0, 0, 26, 21, 21, 17, 17 },       /* m */
    { 0, 0, 22, 25, 17, 17, 17 },       /* n */
    { 0, 0, 14, 17, 17, 17, 14 },       /* o */
    { 0, 0, 30, 17, 17, 17, 30, 16, 16 }, /* p */
    { 0, 0, 22, 25, 16, 16, 16 },       /* r */
    { 0, 0, 14, 16, 14, 1, 30 },        /* s */
    { 8, 8, 28, 8, 8, 9, 6 },           /* t */
    { 0, 0, 17, 17, 17, 19, 13 },       /* u */
    { 0, 0, 17, 17, 17, 10, 4 },        /* v */
    { 0, 0, 17, 17, 21, 21, 10 },       /* w */
    { 0, 0, 17, 17, 17, 17, 15, 1, 14 }, /* y */
    { 0, 0, 0, 0, 0, 0, 0 },            /* space */
    { 0, 0, 0, 0, 0, 12, 12, 4, 8 },    /* , */
    { 0, 0, 0, 0, 0, 12, 12 },          /* . */
    { 17, 27, 21, 21, 17, 17, 17 },     /* M */
    { 17, 17, 25, 21, 19, 17, 17 },     /* N */
    { 31, 4, 4, 4, 4, 4, 4 },           /* T */
    { 31, 16, 16, 30, 16, 16, 16 },     /* F */
    { 30, 17, 17, 30, 16, 16, 16 },     /* P */
    { 14, 17, 16, 23, 17, 17, 15 },     /* G */
    { 14, 17, 17, 17, 17, 17, 14 },     /* O */
    { 30, 17, 17, 30, 20, 18, 17 },     /* R */
    { 17, 17, 17, 31, 17, 17, 17 },     /* H */
    { 31, 16, 16, 30, 16, 16, 31 },     /* E */
    { 14, 4, 4, 4, 4, 4, 14 },          /* I */
};

static void vs_fill(uint16_t *fb, int x0, int y0, int w, int h, uint16_t c)
{
    int x, y;
    for (y = y0 < 0 ? 0 : y0; y < y0 + h && y < VS_H; y++)
        for (x = x0 < 0 ? 0 : x0; x < x0 + w && x < VS_W; x++)
            fb[y * VS_W + x] = c;
}

/* Pixel width of s at the scale (a glyph is 5 wide and advances 6). */
static int vs_text_width(const char *s, int scale)
{
    int n = 0;
    while (s[n]) n++;
    return n ? (6 * n - 1) * scale : 0;
}

static void vs_text(uint16_t *fb, int x, int y, int scale, uint16_t c, const char *s)
{
    for (; *s; s++, x += 6 * scale) {
        int g = 0, r, k;
        while (vs_chars[g] && vs_chars[g] != *s) g++;
        if (!vs_chars[g]) continue;                 /* not in the font: a gap */
        for (r = 0; r < 9; r++)
            for (k = 0; k < 5; k++)
                if (vs_glyphs[g][r] & (16 >> k)) vs_fill(fb, x + k * scale, y + r * scale, scale, scale, c);
    }
}

static void vs_text_centred(uint16_t *fb, int y, int scale, uint16_t c, const char *s)
{
    vs_text(fb, (VS_W - vs_text_width(s, scale)) / 2, y, scale, c, s);
}

/* n with thousands separators. */
static char *vs_num(char *d, uint32_t n)
{
    char t[16];
    int k = 0, i = 0;
    do { if (k && k % 3 == 0) t[i++] = ','; t[i++] = (char)('0' + n % 10); n /= 10; k++; } while (n);
    while (i) *d++ = t[--i];
    *d = 0;
    return d;
}

/* The whole screen: title, what it is doing, and a bar when the amount is known (den > 0). */
static void vs_draw_progress(uint16_t *fb, const char *doing, uint32_t num, uint32_t den)
{
    char line[48], *p;
    vs_fill(fb, 0, 0, VS_W, VS_H, VS_WHITE);
    vs_text_centred(fb, 62, 3, VS_BLACK, "Updating Library");
    vs_text_centred(fb, 108, 2, VS_BLACK, doing);
    if (den) {
        uint32_t w = num >= den ? 236u : (uint32_t)((uint64_t)num * 236u / den);
        vs_fill(fb, 40, 144, 240, 16, VS_GREY);
        vs_fill(fb, 42, 146, 236, 12, VS_WHITE);
        vs_fill(fb, 42, 146, (int)w, 12, VS_BLUE);
        p = vs_num(line, num);
        *p++ = ' '; *p++ = 'o'; *p++ = 'f'; *p++ = ' ';
        vs_num(p, den);
        vs_text_centred(fb, 172, 2, VS_GREY, line);
    } else if (num) {
        p = vs_num(line, num);
        for (const char *s = " folders"; *s; s++) *p++ = *s;
        *p = 0;
        vs_text_centred(fb, 150, 2, VS_GREY, line);
    }
}

/* The photo step (vphoto.c): "Adding Photos", a bar with n of m, the time left once it can be told
 * (secs_left > 0) and how to stop. */
static void vs_draw_photos(uint16_t *fb, uint32_t num, uint32_t den, uint32_t secs_left)
{
    char line[48], *p;
    const char *s;
    uint32_t w = !den || num >= den ? 236u : (uint32_t)((uint64_t)num * 236u / den), mins = (secs_left + 30u) / 60u;
    vs_fill(fb, 0, 0, VS_W, VS_H, VS_WHITE);
    vs_text_centred(fb, 44, 3, VS_BLACK, "Adding Photos");
    vs_fill(fb, 40, 96, 240, 16, VS_GREY);
    vs_fill(fb, 42, 98, 236, 12, VS_WHITE);
    vs_fill(fb, 42, 98, (int)w, 12, VS_BLUE);
    p = vs_num(line, num);
    *p++ = ' '; *p++ = 'o'; *p++ = 'f'; *p++ = ' ';
    vs_num(p, den);
    vs_text_centred(fb, 124, 2, VS_GREY, line);
    if (secs_left) {
        if (mins < 1u) {
            vs_text_centred(fb, 160, 2, VS_BLACK, "Less than a minute left");
        } else {
            p = line;
            for (s = "About "; *s; s++) *p++ = *s;
            p = vs_num(p, mins);
            for (s = mins == 1u ? " minute left" : " minutes left"; *s; s++) *p++ = *s;
            *p = 0;
            vs_text_centred(fb, 160, 2, VS_BLACK, line);
        }
    }
    vs_text_centred(fb, 204, 2, VS_GREY, "Slide Hold to finish later");
}

/* A notice in place of the progress screen: the title, up to three lines (NULL or empty ones
 * skipped) and a grey hint at the bottom. A line too wide at twice the font's size is drawn at
 * its own size. */
static void vs_draw_notice(uint16_t *fb, const char *title, const char *const lines[3], const char *hint)
{
    int k, y = 100;
    vs_fill(fb, 0, 0, VS_W, VS_H, VS_WHITE);
    vs_text_centred(fb, 46, 3, VS_BLACK, title);
    for (k = 0; k < 3; k++) {
        if (!lines[k] || !lines[k][0]) continue;
        vs_text_centred(fb, y, vs_text_width(lines[k], 2) <= VS_W - 8 ? 2 : 1, VS_BLACK, lines[k]);
        y += 28;
    }
    vs_text_centred(fb, 196, 2, VS_GREY, hint);
}
#endif
