/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow's pictures and motion as the iPod classic shows them: pure code (no firmware calls), built into
 * GaryOS (coverflow.c draws with it) and into the host tests (cfdraw.test.c).
 *
 * The geometry and the motion are the stock iPod classic's as RockWheel measured them (design reference only:
 * RockWheel apps/plugins/pictureflow/pictureflow.c, PF_STOCK). A cover is a square 70 units wide; the eye is
 * 160 units in front of the plane z = 0, and a point (x, y, z) shows at column 160 + 160 x / (160 - z) and row
 * 120 + 160 y / (160 - z) (y down). The middle cover rests at z 72.5 facing the eye, 128 px wide; the others
 * stand beside it as walls turned a quarter, edge on to it, at x 55, 70, 85 ... and z 40, so three show on each
 * side. Every cover's middle is 9 units above the screen's middle; under it is its reflection, the lower half
 * of it mirrored, from half opaque at its foot to clear. A scroll takes every cover from where it is to its new
 * place in 1 s, eased out (E(t) = 1 - (1 - t)^5); a scroll on the way starts them all again from where they are.
 *
 * All covers share the eye's horizon and the same size in units, so in any column of the screen the nearest
 * cover's column (with its reflection) covers every farther cover's column: each column shows one cover, the
 * nearest there, and the frame is drawn without sorting and with every pixel written once. Columns are drawn
 * into a strip 8 columns wide that stays in the cache, and the strip is copied into the framebuffer a row of
 * 8 pixels (four words) at a time: drawn down the framebuffer's columns, every pixel would be a write to a far
 * address (iPod5.5Firm cover-flow.md, version 0.6.7: 380 ns a pixel on a 5.5G). */
#ifndef CFDRAW_H
#define CFDRAW_H
#include <stdint.h>

#define CF_W            320
#define CF_H            240
#define CF_TOP          24          /* the rows above are Apple's title bar */
#define CF_TEX          128         /* a cover's texture: CF_TEX x CF_TEX texels, column after column */
#define CF_COL          (CF_TEX + CF_TEX / 2)   /* texels a column: the cover's, then its reflection's (cf_reflect) */
#define CF_ONE          65536       /* 1.0 in the Q16 numbers below */
#define CF_QUARTER      65536       /* yaw of a quarter turn */
#define CF_EYE          160         /* units from the plane z = 0 to the eye */
#define CF_FOCAL        160         /* px: the screen's half width */
#define CF_SIDE         70          /* a cover's side, units */
#define CF_LIFT         9           /* units the covers' middles are above the screen's */
#define CF_MIDDLE_Z     (145 * CF_ONE / 2)  /* 72.5: the middle cover, 128 px */
#define CF_WALL_X       55
#define CF_WALL_GAP     15
#define CF_WALL_Z       40
#define CF_BAND         100         /* units: covers farther from the middle are not drawn */
#define CF_REST_WALLS   3           /* walls on each side at rest: (CF_BAND - CF_WALL_X - 1) / CF_WALL_GAP + 1 */
#define CF_EASE_US      1000000     /* a scroll's whole way */
#define CF_LIVE         16          /* covers with a start of their own: at most 14 are in the band */
#define CF_HORIZON      120         /* the screen's middle row */
#define CF_BG           0xffffu     /* white */
#define CF_TEXT_ROWS    20          /* rows of a caption line's coverage */

/* A cover's place: x and z in units (Q16), yaw from facing the eye (CF_QUARTER a quarter turn; a wall on the
 * right is +CF_QUARTER: its right edge comes toward the eye). */
typedef struct { int32_t x, z, yaw; } cf_pose;

/* The covers' motion. The covers first .. first + n - 1 have the start of the last scroll; those beyond them
 * start as walls 15 units on from the nearest one's start (RockWheel's model). */
typedef struct {
    int count;                  /* albums */
    int centre;                 /* the album the covers go to, or rest at */
    uint32_t t0;                /* microseconds at the last scroll */
    int32_t ease;               /* E now (Q16); CF_ONE at rest */
    int32_t span;               /* units the covers go in this scroll at most: when it settles */
    int first, n;
    cf_pose start[CF_LIVE];
} cf_motion;

cf_pose cf_slot(int rel);                               /* the rest place rel albums from the middle */
int32_t cf_ease_at(uint32_t us);                        /* E(t), Q16, us after a scroll */
void    cf_rest(cf_motion *m, int count, int centre);   /* at rest around centre */
int     cf_scroll(cf_motion *m, int to, uint32_t now);  /* every cover on to centre `to` (clamped); the centre */
int     cf_update(cf_motion *m, uint32_t now);          /* the motion now; 1 if it moved since the last call */
cf_pose cf_pose_of(const cf_motion *m, int album);      /* where an album's cover is now */
void    cf_band(const cf_motion *m, int *first, int *last);  /* albums with covers in the band now */

/* A column of the frame: the nearest cover's texture column there, or none (the background). */
typedef struct {
    const uint16_t *tex;        /* CF_COL texels; 0: background */
    int32_t top;                /* Q16 row of the cover's top edge */
    int32_t k;                  /* Q16 px a unit at this column */
    int32_t vstep;              /* Q16 texels a row */
} cf_column;

/* A caption line: coverage of its text (0-255, CF_W bytes a row), drawn in `colour` over the frame. */
typedef struct {
    const uint8_t *alpha;       /* CF_TEXT_ROWS rows of CF_W; 0: no line */
    int top;                    /* screen row of its first row */
    int x0, x1;                 /* the columns with text */
    uint16_t colour;
} cf_text;

/* A cover added to the frame, with its numbers for this frame. */
typedef struct {
    const uint16_t *tex;
    int32_t columns;            /* texels from a column to the next: CF_COL, or 0 for a tile of one column */
    int32_t c, s, ez, x, fa, va;
} cf_face;

/* One frame: covers are added (cf_frame_add), the nearest of each column found (cf_frame_finish), then rows
 * are drawn (cf_frame_draw). The caller owns the memory (about 8 KB). */
typedef struct {
    uint16_t *fb;               /* the 320 x 240 RGB565 framebuffer */
    uint16_t *strip;            /* 8 x CF_H pixels, 4-byte aligned */
    int n;                      /* covers added */
    int y0, y1;                 /* rows the covers fill (cf_frame_finish) */
    cf_text text[2];
    cf_face face[CF_LIVE];
    uint8_t who[CF_W];          /* the nearest face of each column, 0xff none */
    int32_t best[CF_W];         /* its k */
    cf_column col[CF_W];
} cf_frame;

void cf_frame_begin(cf_frame *f);
/* a cover with its texture (columns: CF_COL, or 0 for one column shown across it); 1 if any column shows it */
int  cf_frame_add(cf_frame *f, const uint16_t *tex, int columns, const cf_pose *p);
void cf_frame_finish(cf_frame *f);
void cf_frame_draw(cf_frame *f, int y0, int y1);       /* rows [y0, y1) of the framebuffer */

/* One square posed at p, CF_SIDE units wide as a cover, at any yaw (past a quarter turn its back shows:
 * tex is then the back's, drawn the right way round, as the card on a cover's back), its middle `lift` units
 * (Q16) above where the covers' are, drawn straight into the framebuffer's rows [y0, y1) over what is there:
 * for the flip card (coverflow_card.c). tex: side x side texels, a column after another `columns` apart;
 * reflect: texels after each column's `side` drawn under the face as a cover's reflection (a cover's
 * CF_TEX / 2; 0 none; none on a back). fb 0: nothing drawn, the rows only. Returns 1 and the rows it drew in
 * (*top, *bottom), or 0 if it showed nowhere. */
int cf_draw_quad(uint16_t *fb, int y0, int y1, const uint16_t *tex, int side, int reflect, int columns,
                 const cf_pose *p, int32_t lift, int *top, int *bottom);

/* Textures: CF_TEX columns of CF_COL texels (texel (u, v) at u * CF_COL + v): the cover's CF_TEX rows, then
 * its reflection's CF_TEX / 2: the cover's lower half upside down, faded toward white from half at its foot
 * to none, made once (cf_reflect) so that the frame copies it as it copies the cover. */
void cf_reflect(uint16_t *tex);         /* the reflection rows from the cover's */
void cf_paint_note(uint16_t *tex);      /* an album without art: a blue tile with a white double note */
void cf_paint_blank(uint16_t *column); /* a cover still loading: one column of CF_COL texels (columns 0) */

/* After Apple's label drew dark text on white in rows [top, top + CF_TEXT_ROWS) of fb: the text's coverage,
 * moved to the middle of the screen. Returns 0 if the rows hold no text. */
int cf_text_take(const uint16_t *fb, int top, uint8_t *alpha, int *x0, int *x1);

/* RGB565 helpers. Red and blue are scaled in one multiplication: the alpha is rounded to a multiple of 4
 * (6 bits) so that red's product starts above blue's field (RockWheel's fade_color does the same). */
static inline uint16_t cf_fade_white(uint16_t px, uint32_t a)    /* px toward white: a = 256 keeps px */
{
    uint32_t c = (uint16_t)~px;
    a = (a + 2) & 0x1fcu;
    c = (((c & 0xf81fu) * a) & 0xf81f00u) | (((c & 0x07e0u) * a) & 0x07e000u);
    return (uint16_t)~(c >> 8);
}

static inline uint16_t cf_mix(uint16_t px, uint16_t col, uint32_t a)   /* a = 0: px, 256: col */
{
    uint32_t p = px, q = col, b;
    a = (a + 2) & 0x1fcu;
    b = 256 - a;
    uint32_t rb = ((p & 0xf81fu) * b + (q & 0xf81fu) * a) & 0xf81f00u;
    uint32_t g = ((p & 0x07e0u) * b + (q & 0x07e0u) * a) & 0x07e000u;
    return (uint16_t)((rb | g) >> 8);
}

#endif
