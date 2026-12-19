/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow's pictures and motion (cfdraw.h): the stock geometry and ease, the nearest cover of each column,
 * columns drawn in a strip, the captions over them, and the two tiles. */
#include "cfdraw.h"

#define HALF        (CF_SIDE / 2)
#define DEN_MIN     1024            /* Q16: a column of a cover nearly edge on to the eye is not drawn */
#define FAR         500             /* albums: farther ones are placed as if this far (Q16 numbers in 32 bits) */
#define NONE        0xffu
#define TEX_PER_UNIT 119837         /* CF_TEX / CF_SIDE, Q16 */

typedef struct { uint32_t w[4]; } __attribute__((may_alias)) row8;   /* 8 pixels: a row of the strip */

/* sin of a quarter turn in 256 steps, Q15 */
static const uint16_t quarter_sin[257] = {
    0, 201, 402, 603, 804, 1005, 1206, 1407, 1608, 1809, 2009, 2210, 2411, 2611, 2811, 3012, 3212, 3412, 3612, 3812,
    4011, 4211, 4410, 4609, 4808, 5007, 5205, 5404, 5602, 5800, 5998, 6195, 6393, 6590, 6787, 6983, 7180, 7376,
    7571, 7767, 7962, 8157, 8351, 8546, 8740, 8933, 9127, 9319, 9512, 9704, 9896, 10088, 10279, 10469, 10660, 10850,
    11039, 11228, 11417, 11605, 11793, 11980, 12167, 12354, 12540, 12725, 12910, 13095, 13279, 13463, 13646, 13828,
    14010, 14192, 14373, 14553, 14733, 14912, 15091, 15269, 15447, 15624, 15800, 15976, 16151, 16326, 16500, 16673,
    16846, 17018, 17190, 17361, 17531, 17700, 17869, 18037, 18205, 18372, 18538, 18703, 18868, 19032, 19195, 19358,
    19520, 19681, 19841, 20001, 20160, 20318, 20475, 20632, 20788, 20943, 21097, 21251, 21403, 21555, 21706, 21856,
    22006, 22154, 22302, 22449, 22595, 22740, 22884, 23028, 23170, 23312, 23453, 23593, 23732, 23870, 24008, 24144,
    24279, 24414, 24548, 24680, 24812, 24943, 25073, 25202, 25330, 25457, 25583, 25708, 25833, 25956, 26078, 26199,
    26320, 26439, 26557, 26674, 26791, 26906, 27020, 27133, 27246, 27357, 27467, 27576, 27684, 27791, 27897, 28002,
    28106, 28209, 28311, 28411, 28511, 28610, 28707, 28803, 28899, 28993, 29086, 29178, 29269, 29359, 29448, 29535,
    29622, 29707, 29792, 29875, 29957, 30038, 30118, 30196, 30274, 30350, 30425, 30499, 30572, 30644, 30715, 30784,
    30853, 30920, 30986, 31050, 31114, 31177, 31238, 31298, 31357, 31415, 31471, 31527, 31581, 31634, 31686, 31737,
    31786, 31834, 31881, 31927, 31972, 32015, 32058, 32099, 32138, 32177, 32214, 32251, 32286, 32319, 32352, 32383,
    32413, 32442, 32470, 32496, 32522, 32546, 32568, 32590, 32610, 32629, 32647, 32664, 32679, 32693, 32706, 32718,
    32729, 32738, 32746, 32753, 32758, 32762, 32766, 32767, 32768,
};

/* sin of a yaw within a quarter turn either way, Q16 */
static int32_t sin_quarter(int32_t yaw)
{
    uint32_t a = (uint32_t)(yaw < 0 ? -yaw : yaw), i, f;
    int32_t v;
    if (a >= CF_QUARTER)
        v = CF_ONE;
    else {
        i = a >> 8;
        f = a & 255;
        v = (int32_t)(quarter_sin[i] * 2 + (((quarter_sin[i + 1] - quarter_sin[i]) * 2 * f) >> 8));
    }
    return yaw < 0 ? -v : v;
}

/* sin and cos of any yaw (two quarters each way and on, for a cover turned over) */
static void sincos_yaw(int32_t yaw, int32_t *s, int32_t *c)
{
    int32_t y = yaw % (4 * CF_QUARTER), sign = 1;
    if (y > 2 * CF_QUARTER)
        y -= 4 * CF_QUARTER;
    else if (y < -2 * CF_QUARTER)
        y += 4 * CF_QUARTER;
    if (y > CF_QUARTER) {                  /* sin(a) = sin(h - a), cos(a) = -cos(h - a) */
        y = 2 * CF_QUARTER - y;
        sign = -1;
    } else if (y < -CF_QUARTER) {
        y = -2 * CF_QUARTER - y;
        sign = -1;
    }
    *s = sin_quarter(y);
    *c = sign * sin_quarter(CF_QUARTER - (y < 0 ? -y : y));
}

/* ---------- the motion ---------- */

cf_pose cf_slot(int rel)
{
    cf_pose p = { 0, CF_MIDDLE_Z, 0 };
    if (rel) {
        int n = rel > 0 ? rel : -rel;
        if (n > FAR)
            n = FAR;
        p.x = (CF_WALL_X + CF_WALL_GAP * (n - 1)) * CF_ONE;
        p.z = CF_WALL_Z * CF_ONE;
        p.yaw = CF_QUARTER;
        if (rel < 0) {
            p.x = -p.x;
            p.yaw = -p.yaw;
        }
    }
    return p;
}

int32_t cf_ease_at(uint32_t us)
{
    uint32_t t, u, u2, u4;
    if (us >= CF_EASE_US)
        return CF_ONE;
    t = ((us >> 4) * 4295u) >> 12;        /* us / 1e6, Q16 */
    if (t == 0)
        return 0;
    if (t >= CF_ONE)
        return CF_ONE;
    u = CF_ONE - t;
    u2 = (u * u) >> 16;
    u4 = (u2 * u2) >> 16;
    return CF_ONE - (int32_t)((u4 * u) >> 16);
}

static cf_pose start_of(const cf_motion *m, int album)
{
    cf_pose p;
    int d;
    if (album < m->first) {
        p = m->start[0];
        d = m->first - album;
        p.x -= (d > FAR ? FAR : d) * CF_WALL_GAP * CF_ONE;
    } else if (album >= m->first + m->n) {
        p = m->start[m->n - 1];
        d = album - (m->first + m->n - 1);
        p.x += (d > FAR ? FAR : d) * CF_WALL_GAP * CF_ONE;
    } else
        p = m->start[album - m->first];
    return p;
}

static int32_t lerp(int32_t from, int32_t to, int32_t e)
{
    return from + (int32_t)(((int64_t)(to - from) * e) >> 16);
}

cf_pose cf_pose_of(const cf_motion *m, int album)
{
    cf_pose from, to = cf_slot(album - m->centre), p;
    if (m->ease >= CF_ONE || m->n <= 0)
        return to;
    from = start_of(m, album);
    p.x = lerp(from.x, to.x, m->ease);
    p.z = lerp(from.z, to.z, m->ease);
    p.yaw = lerp(from.yaw, to.yaw, m->ease);
    return p;
}

void cf_rest(cf_motion *m, int count, int centre)
{
    int first, last, i;
    if (centre > count - 1)
        centre = count - 1;
    if (centre < 0)
        centre = 0;
    m->count = count;
    m->centre = centre;
    m->ease = CF_ONE;
    m->span = 0;
    first = centre - CF_REST_WALLS < 0 ? 0 : centre - CF_REST_WALLS;
    last = centre + CF_REST_WALLS > count - 1 ? count - 1 : centre + CF_REST_WALLS;
    m->first = first;
    m->n = last >= first ? last - first + 1 : 0;
    for (i = 0; i < m->n; i++)
        m->start[i] = cf_slot(first + i - centre);
}

int cf_scroll(cf_motion *m, int to, uint32_t now)
{
    int i, steps;
    int32_t residual;
    if (m->count <= 0)
        return 0;
    if (to > m->count - 1)
        to = m->count - 1;
    if (to < 0)
        to = 0;
    if (to == m->centre)
        return to;
    if (m->ease < CF_ONE)
        m->ease = cf_ease_at(now - m->t0);
    residual = (int32_t)(((int64_t)(CF_ONE - m->ease) * m->span) >> 16);
    for (i = 0; i < m->n; i++)            /* every cover from where it is now */
        m->start[i] = cf_pose_of(m, m->first + i);
    steps = to > m->centre ? to - m->centre : m->centre - to;
    m->span = CF_WALL_X + CF_WALL_GAP * (steps > FAR ? FAR : steps) + residual;
    m->centre = to;
    m->t0 = now;
    m->ease = 0;
    return to;
}

/* The covers in the band now get starts of their own; those that left it are forgotten (RockWheel's
 * stock_band: one that left may come back at once beside its neighbour, so again until nothing changes). */
static void band_update(cf_motion *m)
{
    int pass, lo, hi, mid, first, last, a;
    cf_pose st[CF_LIVE];
    for (pass = 0; pass < 4; pass++) {
        lo = 0;
        hi = m->count;
        while (lo < hi) {
            mid = (lo + hi) >> 1;
            if (cf_pose_of(m, mid).x > -CF_BAND * CF_ONE)
                hi = mid;
            else
                lo = mid + 1;
        }
        first = lo;
        hi = m->count;
        while (lo < hi) {
            mid = (lo + hi) >> 1;
            if (cf_pose_of(m, mid).x >= CF_BAND * CF_ONE)
                hi = mid;
            else
                lo = mid + 1;
        }
        last = lo - 1 < first + CF_LIVE - 1 ? lo - 1 : first + CF_LIVE - 1;
        if (last < first || (first == m->first && last == m->first + m->n - 1))
            return;
        for (a = first; a <= last; a++)
            st[a - first] = start_of(m, a);
        for (a = 0; a <= last - first; a++)
            m->start[a] = st[a];
        m->first = first;
        m->n = last - first + 1;
    }
}

int cf_update(cf_motion *m, uint32_t now)
{
    int32_t e;
    if (m->ease >= CF_ONE)
        return 0;
    e = cf_ease_at(now - m->t0);
    /* the rest of the way under 1/8 unit (a quarter of a pixel): at rest */
    if ((int64_t)(CF_ONE - e) * m->span < CF_ONE / 8) {
        cf_rest(m, m->count, m->centre);
        return 1;
    }
    if (e == m->ease)
        return 0;
    m->ease = e;
    band_update(m);
    return 1;
}

void cf_band(const cf_motion *m, int *first, int *last)
{
    *first = m->first;
    *last = m->first + m->n - 1;
}

/* ---------- a frame ---------- */

void cf_frame_begin(cf_frame *f)
{
    int j;
    f->n = 0;
    for (j = 0; j < CF_W; j++) {
        f->who[j] = NONE;
        f->best[j] = 0;
    }
}

int cf_frame_add(cf_frame *f, const uint16_t *tex, int columns, const cf_pose *p)
{
    int32_t s, c, ez, a, left, right, j0, j1, j, e, xe, de, sx, fa, va;
    int shown = 0, idx;
    cf_face *face;
    if (f->n >= CF_LIVE)
        return 0;
    sincos_yaw(p->yaw, &s, &c);
    ez = CF_EYE * CF_ONE - p->z;
    /* the eye's distance d to the cover's point in a column is A / (cos + q sin), q the column's slope */
    a = (int32_t)(((int64_t)ez * c + (int64_t)p->x * s) >> 16);
    if (a < CF_ONE / 4)
        return 0;                          /* seen from behind or edge on */
    left = 0x7fffffff;
    right = -0x7fffffff;
    for (e = -HALF; e <= HALF; e += 2 * HALF) {
        xe = p->x + e * c;
        de = ez - e * s;
        if (de < CF_ONE)
            return 0;                      /* an edge at the eye */
        sx = (CF_W / 2) * CF_ONE + (int32_t)(((int64_t)xe * (CF_FOCAL * CF_ONE)) / de);
        if (sx < left)
            left = sx;
        if (sx > right)
            right = sx;
    }
    j0 = (left + 32767) >> 16;             /* the columns whose middles are on the cover */
    j1 = (right + 32767) >> 16;
    if (j0 < 0)
        j0 = 0;
    if (j1 > CF_W)
        j1 = CF_W;
    if (j0 >= j1)
        return 0;
    fa = (int32_t)(((int64_t)CF_FOCAL << 32) / a);              /* F / A */
    va = (int32_t)(((int64_t)a * CF_TEX) / (CF_SIDE * CF_FOCAL)); /* CF_TEX A / (CF_SIDE F) */
    idx = f->n;
    for (j = j0; j < j1; j++) {
        int32_t q = ((2 * j - (CF_W - 1)) * 13107) >> 6;         /* (j + 0.5 - 160) / 160 */
        int32_t den = c + (int32_t)(((int64_t)q * s) >> 16);
        int32_t k;
        if (den < DEN_MIN)
            continue;
        k = (int32_t)(((int64_t)den * fa) >> 16);                /* F / d: px a unit */
        if (k > f->best[j]) {
            f->best[j] = k;
            f->who[j] = (uint8_t)idx;
            shown = 1;
        }
    }
    face = &f->face[idx];
    face->tex = tex;
    face->columns = columns;
    face->c = c;
    face->s = s;
    face->ez = ez;
    face->x = p->x;
    face->fa = fa;
    face->va = va;
    f->n++;
    return shown;
}

/* 1 / den (Q16) from 1 / last (inv), last within 1/16 of den: two Newton steps x (2 - den x) */
static uint32_t reciprocal_near(uint32_t den, uint32_t inv)
{
    inv = (uint32_t)(((uint64_t)inv * ((1ull << 33) - (uint64_t)den * inv)) >> 32);
    return (uint32_t)(((uint64_t)inv * ((1ull << 33) - (uint64_t)den * inv)) >> 32);
}

void cf_frame_finish(cf_frame *f)
{
    int j, y0 = CF_H, y1 = 0, last_face = NONE;
    int32_t last_den = 0;
    uint32_t inv = 0;
    for (j = 0; j < CF_W; j++) {
        const cf_face *face;
        int32_t q, den, num, along, u, k, top;
        int ys, re;
        if (f->who[j] == NONE) {
            f->col[j].tex = 0;
            last_face = NONE;
            continue;
        }
        face = &f->face[f->who[j]];
        q = ((2 * j - (CF_W - 1)) * 13107) >> 6;
        den = face->c + (int32_t)(((int64_t)q * face->s) >> 16);
        /* 1 / den, Q16: a division for a face's first column, then from the column before (they differ by
         * about 1 %), which spares a software division a column */
        if (f->who[j] == last_face && den - last_den <= last_den >> 4 && last_den - den <= last_den >> 4)
            inv = reciprocal_near((uint32_t)den, inv);
        else
            inv = 0xffffffffu / (uint32_t)den + 1;
        last_face = f->who[j];
        last_den = den;
        num = (int32_t)(((int64_t)q * face->ez) >> 16) - face->x;
        along = (int32_t)(((int64_t)num * inv) >> 16);           /* units from the cover's middle */
        u = (int32_t)(((int64_t)along * TEX_PER_UNIT) >> 16) + (CF_TEX / 2) * CF_ONE;
        u >>= 16;
        if (u < 0)
            u = 0;
        if (u > CF_TEX - 1)
            u = CF_TEX - 1;
        k = f->best[j];
        top = CF_HORIZON * CF_ONE - (CF_LIFT + HALF) * k;
        f->col[j].tex = face->tex + u * face->columns;
        f->col[j].top = top;
        f->col[j].k = k;
        f->col[j].vstep = (int32_t)(((int64_t)face->va * inv) >> 16);
        ys = (top + 32767) >> 16;
        re = (top + 3 * HALF * k + 32767) >> 16;
        if (ys < y0)
            y0 = ys;
        if (re > y1)
            y1 = re;
    }
    if (y0 < CF_TOP)
        y0 = CF_TOP;
    if (y1 > CF_H)
        y1 = CF_H;
    if (y0 >= y1)
        y0 = y1 = CF_TOP;
    f->y0 = y0;
    f->y1 = y1;
}

/* n rows of a texture column into the strip: texel v >> 16 (Q16), v going on by vs a row, the rows past
 * the column's last texel (`end`, rounding) given that texel. Returns where the strip goes on. */
static uint16_t *texels(uint16_t *out, const uint16_t *t, uint32_t v, uint32_t vs, int n, uint32_t end)
{
    int tail = 0;
    while (n > 0 && v + (uint32_t)(n - 1) * vs >= end << 16) {
        n--;
        tail++;
    }
#if defined(__arm__) && !defined(__thumb__)
    if (n & 1) {
        *out = t[v >> 16];
        out += 8;
        v += vs;
        n--;
    }
    if (n > 0) {                           /* five instructions a pixel: ARMv4's ldrh takes [t, offset] */
        uint32_t odd = 0xfffffffeu, a, b;
        __asm__ volatile("1: and %[a], %[odd], %[v], lsr #15\n"
                         "   add %[v], %[v], %[vs]\n"
                         "   and %[b], %[odd], %[v], lsr #15\n"
                         "   add %[v], %[v], %[vs]\n"
                         "   ldrh %[a], [%[t], %[a]]\n"
                         "   ldrh %[b], [%[t], %[b]]\n"
                         "   subs %[n], %[n], #2\n"
                         "   strh %[a], [%[out]], #16\n"
                         "   strh %[b], [%[out]], #16\n"
                         "   bne 1b\n"
                         : [out] "+r"(out), [v] "+r"(v), [n] "+r"(n), [a] "=&r"(a), [b] "=&r"(b)
                         : [t] "r"(t), [vs] "r"(vs), [odd] "r"(odd)
                         : "cc", "memory");
    }
#else
    for (; n > 0; n--, out += 8, v += vs)
        *out = t[v >> 16];
#endif
    for (; tail > 0; tail--, out += 8)
        *out = t[end - 1];
    return out;
}

/* rows of the strip (8 pixels, four words, a row) into the framebuffer at column x0 */
static void strip_out(uint16_t *fb, const uint16_t *strip, int rows)
{
#if defined(__arm__) && !defined(__thumb__)
    __asm__ volatile("1: ldmia %[s]!, {r4, r5, r6, r7}\n"
                     "   stmia %[d], {r4, r5, r6, r7}\n"
                     "   add %[d], %[d], #640\n"
                     "   subs %[n], %[n], #1\n"
                     "   bne 1b\n"
                     : [d] "+r"(fb), [s] "+r"(strip), [n] "+r"(rows)
                     :
                     : "r4", "r5", "r6", "r7", "cc", "memory");
#else
    for (; rows > 0; rows--, fb += CF_W, strip += 8)
        *(row8 *)(void *)fb = *(const row8 *)(const void *)strip;
#endif
}

/* One column into the strip (8 pixels a row) for rows [y0, y1): background, cover, reflection, background. */
static void draw_column(uint16_t *out, int y0, int y1, const cf_column *col)
{
    int y = y0;
    if (col->tex) {
        int32_t top = col->top, k = col->k, vs = col->vstep;
        int32_t bot = top + CF_SIDE * k;
        int ys = (top + 32767) >> 16, ye = (bot + 32767) >> 16, re = (top + 3 * HALF * k + 32767) >> 16;
        if (ys < y0)
            ys = y0;
        if (ys > y1)
            ys = y1;
        if (ye < ys)
            ye = ys;
        if (ye > y1)
            ye = y1;
        if (re < ye)
            re = ye;
        if (re > y1)
            re = y1;
        for (; y < ys; y++, out += 8)
            *out = CF_BG;
        if (y < ye) {
            uint32_t v = (uint32_t)(((int64_t)((y << 16) + 32768 - top) * vs) >> 16);
            out = texels(out, col->tex, v, (uint32_t)vs, ye - y, CF_TEX);
            y = ye;
        }
        if (y < re) {                                           /* the reflection: texels on from the foot */
            uint32_t v = (uint32_t)(((int64_t)((y << 16) + 32768 - bot) * vs) >> 16);
            out = texels(out, col->tex + CF_TEX, v, (uint32_t)vs, re - y, CF_TEX / 2);
            y = re;
        }
    }
    for (; y < y1; y++, out += 8)
        *out = CF_BG;
}

static void text_into_strip(const cf_text *t, uint16_t *strip, int x0, int y0, int y1)
{
    int ya = t->top > y0 ? t->top : y0, yb = t->top + CF_TEXT_ROWS < y1 ? t->top + CF_TEXT_ROWS : y1;
    int xa = t->x0 > x0 ? t->x0 : x0, xb = t->x1 < x0 + 8 ? t->x1 : x0 + 8, y, x;
    if (!t->alpha || ya >= yb || xa >= xb)
        return;
    for (y = ya; y < yb; y++) {
        const uint8_t *a = t->alpha + (y - t->top) * CF_W;
        uint16_t *p = strip + (y - y0) * 8 - x0;
        for (x = xa; x < xb; x++)
            if (a[x])
                p[x] = cf_mix(p[x], t->colour, (uint32_t)a[x] + (a[x] >> 7));
    }
}

void cf_frame_draw(cf_frame *f, int y0, int y1)
{
    uint16_t *strip = f->strip, *fb = f->fb;
    int x0, c;
    if (y0 < 0)
        y0 = 0;
    if (y1 > CF_H)
        y1 = CF_H;
    if (y0 >= y1)
        return;
    for (x0 = 0; x0 < CF_W; x0 += 8) {
        for (c = 0; c < 8; c++)
            draw_column(strip + c, y0, y1, &f->col[x0 + c]);
        text_into_strip(&f->text[0], strip, x0, y0, y1);
        text_into_strip(&f->text[1], strip, x0, y0, y1);
        strip_out(fb + y0 * CF_W + x0, strip, y1 - y0);
    }
}

int cf_draw_quad(uint16_t *fb, int y0, int y1, const uint16_t *tex, int side, int reflect, int columns,
                 const cf_pose *p, int32_t lift, int *top_row, int *bottom_row)
{
    int32_t s, c, ez, a, left = 0x7fffffff, right = -0x7fffffff, e, j, j0, j1, fa, mirror = 0, shown_top = CF_H, shown_bot = 0;
    int texels, rq;
    sincos_yaw(p->yaw, &s, &c);
    ez = CF_EYE * CF_ONE - p->z;
    a = (int32_t)(((int64_t)ez * c + (int64_t)p->x * s) >> 16);
    if (a < 0) {                           /* its back faces the eye: d = A / den with both negative */
        a = -a;
        mirror = 1;
    }
    if (a < CF_ONE / 4 || side <= 0)
        return 0;
    texels = side + (mirror || reflect < 0 ? 0 : reflect);   /* the face's, then its reflection's */
    rq = ((texels - side) << 16) / side;                     /* the reflection's height, of the face's (Q16) */
    for (e = -HALF; e <= HALF; e += 2 * HALF) {
        int32_t xe = p->x + e * c, de = ez - e * s, sx;
        if (de < CF_ONE)
            return 0;
        sx = (CF_W / 2) * CF_ONE + (int32_t)(((int64_t)xe * (CF_FOCAL * CF_ONE)) / de);
        if (sx < left)
            left = sx;
        if (sx > right)
            right = sx;
    }
    j0 = (left + 32767) >> 16;
    j1 = (right + 32767) >> 16;
    if (j0 < 0)
        j0 = 0;
    if (j1 > CF_W)
        j1 = CF_W;
    if (y0 < 0)
        y0 = 0;
    if (y1 > CF_H)
        y1 = CF_H;
    fa = (int32_t)(((int64_t)CF_FOCAL << 32) / a);
    for (j = j0; j < j1; j++) {
        int32_t q = ((2 * j - (CF_W - 1)) * 13107) >> 6;
        int32_t den = c + (int32_t)(((int64_t)q * s) >> 16), num, along, u, k, top, vstep, v;
        uint32_t inv;
        int y, ys, ye;
        if (mirror)
            den = -den;
        if (den < DEN_MIN)
            continue;
        inv = 0xffffffffu / (uint32_t)den + 1;
        num = (int32_t)(((int64_t)q * ez) >> 16) - p->x;
        along = (int32_t)(((int64_t)num * inv) >> 16);
        if (mirror)
            along = -along;
        u = (int32_t)(((int64_t)(along + HALF * CF_ONE) * side) / (CF_SIDE * CF_ONE));
        if (u < 0)
            u = 0;
        if (u > side - 1)
            u = side - 1;
        if (mirror)
            u = side - 1 - u;
        k = (int32_t)(((int64_t)den * fa) >> 16);
        top = CF_HORIZON * CF_ONE - (CF_LIFT + HALF) * k - (int32_t)(((int64_t)lift * k) >> 16);
        vstep = (int32_t)(((int64_t)side << 32) / ((int64_t)CF_SIDE * k));      /* texels a row, Q16 */
        ys = (top + 32767) >> 16;
        ye = (top + CF_SIDE * k + (int32_t)(((int64_t)CF_SIDE * k * rq) >> 16) + 32767) >> 16;
        if (ys < y0)
            ys = y0;
        if (ye > y1)
            ye = y1;
        if (ys >= ye)
            continue;
        if (ys < shown_top)
            shown_top = ys;
        if (ye > shown_bot)
            shown_bot = ye;
        if (!fb)
            continue;
        v = (int32_t)(((int64_t)((ys << 16) + 32768 - top) * vstep) >> 16);
        for (y = ys; y < ye; y++, v += vstep) {
            int32_t t = v >> 16;
            fb[y * CF_W + j] = tex[u * columns + (t < texels ? t : texels - 1)];
        }
    }
    if (shown_top >= shown_bot)
        return 0;
    if (top_row)
        *top_row = shown_top;
    if (bottom_row)
        *bottom_row = shown_bot;
    return 1;
}

/* ---------- the tiles ---------- */

static uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b)
{
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

/* 1 if the point (u, v) of the tile (Q12, 0..4096) is on the double note: two heads, two stems, a beam. */
static int on_note(int32_t u, int32_t v)
{
    static const int32_t head[2][2] = { { 1516, 2724 }, { 2499, 2519 } };
    int h;
    for (h = 0; h < 2; h++) {
        int32_t dx = ((u - head[h][0]) * 4) / 5, dy = v - head[h][1];
        if (dx * dx + dy * dy < 70464)    /* (dx / 1.25)^2 + dy^2 < 0.0042 */
            return 1;
    }
    if (u >= 1659 && u < 1802 && v >= 1229 && v < 2703)
        return 1;
    if (u >= 2642 && u < 2785 && v >= 1024 && v < 2499)
        return 1;
    if (u >= 1659 && u < 2785) {
        int32_t beam = 1229 - (((u - 1659) * 745) >> 12);
        if (v >= beam - 266 && v < beam)
            return 1;
    }
    return 0;
}

static void reflect_column(uint16_t *col)
{
    int r;
    for (r = 0; r < CF_TEX / 2; r++)        /* alpha 128 (1 - (r + 0.5) / 64): half at the foot, none at the end */
        col[CF_TEX + r] = cf_fade_white(col[CF_TEX - 1 - r], (uint32_t)(127 - 2 * r));
}

void cf_reflect(uint16_t *tex)
{
    int u;
    for (u = 0; u < CF_TEX; u++)
        reflect_column(tex + u * CF_COL);
}

/* the note lies within pixels u 35-88, v 21-94 of the tile (u 0.28-0.69, v 0.17-0.74) */
#define NOTE_U0 35
#define NOTE_U1 89
#define NOTE_V0 21
#define NOTE_V1 95

void cf_paint_note(uint16_t *tex)
{
    /* the pixels' corners on the note, a row of corners at a time: a pixel whose four corners agree is all
     * note or all blue (no stroke is thinner than a pixel); the others get 4 x 4 samples */
    uint8_t above[NOTE_U1 - NOTE_U0 + 1], below[NOTE_U1 - NOTE_U0 + 1];
    int u, v, su, sv;
    for (u = NOTE_U0; u <= NOTE_U1; u++)
        below[u - NOTE_U0] = (uint8_t)on_note(u * 32, NOTE_V0 * 32);
    for (v = 0; v < CF_TEX; v++) {
        /* blue from (0x6f, 0x9f, 0xe0) at the top to (0x35, 0x65, 0xb4) at the foot */
        uint16_t bg = rgb565(0x6fu - (0x3au * (uint32_t)v) / (CF_TEX - 1), 0x9fu - (0x3au * (uint32_t)v) / (CF_TEX - 1),
                             0xe0u - (0x2cu * (uint32_t)v) / (CF_TEX - 1));
        int in_rows = v >= NOTE_V0 && v < NOTE_V1;
        if (in_rows)
            for (u = NOTE_U0; u <= NOTE_U1; u++) {
                above[u - NOTE_U0] = below[u - NOTE_U0];
                below[u - NOTE_U0] = (uint8_t)on_note(u * 32, (v + 1) * 32);
            }
        for (u = 0; u < CF_TEX; u++) {
            int hits = 0;
            if (in_rows && u >= NOTE_U0 && u < NOTE_U1) {
                int k = u - NOTE_U0, corners = above[k] + above[k + 1] + below[k] + below[k + 1];
                if (corners == 4)
                    hits = 16;
                else if (corners)
                    for (sv = 0; sv < 4; sv++)
                        for (su = 0; su < 4; su++)
                            hits += on_note((((u << 2) + su) * 2 + 1) * 4, (((v << 2) + sv) * 2 + 1) * 4);
            }
            tex[u * CF_COL + v] = hits ? cf_mix(bg, 0xffff, (uint32_t)hits * 16) : bg;
        }
    }
    cf_reflect(tex);
}

void cf_paint_blank(uint16_t *column)
{
    int v;
    for (v = 0; v < CF_TEX; v++)
        column[v] = 0xdefbu;                /* light grey */
    reflect_column(column);
}

/* ---------- captions ---------- */

int cf_text_take(const uint16_t *fb, int top, uint8_t *alpha, int *x0, int *x1)
{
    int y, x, lo = CF_W, hi = -1, shift;
    for (y = 0; y < CF_TEXT_ROWS; y++) {
        const uint16_t *row = fb + (top + y) * CF_W;
        uint8_t *a = alpha + y * CF_W;
        for (x = 0; x < CF_W; x++) {
            uint32_t g = (row[x] >> 5) & 63, v = ((63 - g) * 1040) >> 8;
            if (v < 8)
                v = 0;                     /* a background a shade off white */
            a[x] = (uint8_t)v;
            if (v) {
                if (x < lo)
                    lo = x;
                if (x > hi)
                    hi = x;
            }
        }
    }
    if (hi < 0)
        return 0;
    shift = ((CF_W - (hi - lo + 1)) >> 1) - lo;
    for (y = 0; y < CF_TEXT_ROWS; y++) {
        uint8_t *a = alpha + y * CF_W;
        if (shift > 0) {
            for (x = hi; x >= lo; x--)
                a[x + shift] = a[x];
            for (x = lo; x < lo + shift; x++)
                a[x] = 0;
        } else if (shift < 0) {
            for (x = lo; x <= hi; x++)
                a[x + shift] = a[x];
            for (x = hi + shift + 1; x <= hi; x++)
                a[x] = 0;
        }
    }
    *x0 = lo + shift;
    *x1 = hi + shift + 1;
    return 1;
}
