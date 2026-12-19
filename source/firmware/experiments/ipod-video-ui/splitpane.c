/* SPDX-License-Identifier: GPL-3.0-only */
/* GaryOS's split main menu, as on the iPod classic: the list at x 0-159 and beside it, full height, a preview
 * of the highlighted row. The pane's picture is 160 x 240. The split View (layout.mjs) adds a label element
 * (UI_ID_PANE) over the pane below Apple's title bar: the general lookup answers its text, so Apple draws it,
 * and its draw puts the picture's rows 24-239 there instead of a text; titlebar.c takes rows 0-23
 * (split_pane_top) for the half-width title bar. A timer on the status object follows the highlight: 0.5 s
 * after it settles on a row, the row's preview slides in from the right (0.27 s, quintic ease-out) under the
 * list's shadow. The timer runs, and the pane's images stay on Apple's heap, only while the main menu shows;
 * with Settings > Split Menu Off (Apple's main menu) none of it runs.
 *
 * Previews: Music and the other music rows (pane_music.c; a placeholder without it), Photos (the number of
 * photos About shows, or "No Photos"), Videos (none: GaryOS syncs no videos), Extras (an analogue clock and
 * the date), Settings (the iPod's name, a storage bar, the free
 * space), Shuffle Songs (the name, the shuffle sign, the number of songs), Now Playing (Apple's cover of the
 * song, its title, artist and album). The pixel work is in panedraw.c.
 *
 * Adapted from iPod5.5Firm patches/split-clock/split_clock.c 1.5 (the lookup answer, the status-object timer,
 * the notify, work surfaces, the date from the language manager) and re/split-shade/patch/split_shade.c 0.1
 * (the label draw) (TheFauxDreamer, GPL-2.0-or-later), as GPL-3.0-only. */
#include <stddef.h>
#include "uihooks.h"
#include "uiids.h"
#include "panedraw.h"

int vs_snprintf(char *buf, size_t size, const char *fmt, ...);            /* rt.c */
void *memcpy(void *d, const void *s, size_t n);
size_t strlen(const char *s);
int memcmp(const void *a, const void *b, size_t n);

#define LABEL_VTABLE    0x677920u   /* the text label class (0x1580) */
#define LIST_HOLDER_ID  0xfee0u     /* View -288 in the main menu: it holds the list */
#define LIST_ID         0x5e1eu     /* the list of Menu 24094 */
#define SONG_TITLE      0x63bd      /* the main provider's texts: title, + 1 artist, + 2 album */
#define SONG_COVER      0x63c7      /* 'Draw': the song's cover (a work surface) */
#define IPOD_NAME       0x63f4      /* About's texts: the name, and 0x63f6 the free space */
#define IPOD_FREE       0x63f6
#define ABOUT_PHOTOS    0x63ca      /* About's number of photos (View 24540) */
#define FONT_PODIUM     24124       /* Str: "Podium Sans" */
#define DATE_STYLE      14          /* the language's short date ("Nov 4 2026"), as split-clock */
#define FORMAT_SLOT     0x7c        /* the language manager's date format method (0x250c50) */
#define FOLLOW_US       500000u     /* the preview follows the highlight this much later */
#define SLIDE_US        270000u     /* and slides in for this long */
#define IDLE_MS         100         /* the timer while nothing moves */
#define FRAME_MS        25          /* while the pane slides */
#define HEAP_RESERVE    (512u << 10) /* the pane leaves at least this much of Apple's heap free */
#define PANE_H          240         /* the pane's picture: the screen's height */
#define TEXT_MAX        128
#define TEXT_H          32          /* the text mask's height: a line of Podium Sans up to 22 */
#define CLOCK_R         50          /* the clock's radius */
#define COVER           116         /* the side of the Now Playing cover */

/* Lab measurements, read with the emulator's --dump-words (index: meaning; times in µs). */
enum { ST_MAGIC, ST_DRAWS, ST_TICKS, ST_SLIDES, ST_FRAMES, ST_RENDER_US, ST_RENDER_MAX_US, ST_COMPOSE_US,
       ST_BLIT_US, ST_HEAP_BEFORE, ST_HEAP_AFTER, ST_NO_MEMORY, ST_FOLLOW_US, ST_SLIDE_US, ST_KIND, ST_DRAW_MAX_US,
       ST_RENDER_BY_KIND, ST_REFRESH_US = ST_RENDER_BY_KIND + 8, ST_COUNT };
uint32_t split_pane_stats[ST_COUNT] = { 0x50414e45 };

static char *pane;                          /* the pane label (Apple makes the main menu once, at the start) */
static void *status_owner;
static uint32_t timer[10];                  /* a firmware timer, 0x28 bytes, on the status object */
static uint8_t armed, sliding, np_dirty;
static uint8_t want, shown, incoming;       /* the previews of the highlighted row, in the pane, sliding in */
static uint32_t want_since, slide_start, music_next;
static int clock_second = -1;               /* the second the clock shows */
static uint32_t clock_base_us;              /* the clock: seconds of the day at clock_base_us (read seldom) */
static int clock_base_s = -1;
static const void *np_pixels;               /* the Now Playing preview: the cover and the title it shows */
static char np_title[TEXT_MAX];

static uint32_t img_surface[45], img_gc[17], out_surface[45], out_gc[17];   /* 0xb4- and 0x44-byte objects */
static uint32_t txt_surface[45], txt_gc[17];
static pane_image img, out, txt;            /* the preview being drawn or sliding in; the pane as shown; text */
static uint8_t have;                        /* the three images exist */
static uint8_t shade[PANE_SHADOW];
static char fitted[TEXT_MAX], line[TEXT_MAX + 8], words[TEXT_MAX];   /* texts (only the UI task draws) */

/* ---------------------------------------------------------------- text */

struct type_record {                        /* a Type resource: font name (Str ID), size, colour, style, align */
    int16_t font;
    uint16_t pad;
    uint32_t size;
    uint8_t rgba[4];
    uint8_t style, align, pad2[2];
};

/* The width of s in the gc's font, and in *fits how many of its characters fit `width` px: Apple's own measure
 * (0xe1d38, with which its plain text draw 0x210744 aligns and cuts its texts), as coverflow_card.c measures. */
static int text_width(void *gc, const char *s, int width, int *fits)
{
    char *g = (char *)gc;
    const char *p;
    int chars = 0, used = 0, n;
    for (p = s; *p; p++)
        chars += (*p & 0xc0) != 0x80;
    n = fw_text_fit(*(void **)(g + 0x1c), s, chars, g + 0x20, (uint8_t)g[0x28], width, &used, 0);
    if (fits)
        *fits = n;
    return used;
}

/* `s`, or its longest start that fits `width` with an ellipsis (in buf). */
static const char *fit(void *gc, const char *s, int width, char *buf)
{
    static const char ellipsis[] = "\xe2\x80\xa6";
    int room, n, k;
    if (text_width(gc, s, 0x7fff, 0) <= width)
        return s;
    room = width - text_width(gc, ellipsis, 0x7fff, 0);
    text_width(gc, s, room > 0 ? room : 0, &n);
    for (k = 0; s[k] && k < TEXT_MAX - 4; k++)      /* the byte after the n-th character */
        if ((s[k] & 0xc0) != 0x80 && n-- == 0)
            break;
    while (k > 0 && (s[k] & 0xc0) == 0x80)
        k--;
    while (k > 0 && s[k - 1] == ' ')
        k--;
    memcpy(buf, s, (size_t)k);
    memcpy(buf + k, ellipsis, sizeof ellipsis);
    return buf;
}

/* Apple's renderer draws a work surface's glyphs in black, whatever the gc's colour (seen in the emulator),
 * with a coverage for each channel. Thus the text goes black on white into `txt`, and that is the coverage
 * with which `rgb` covers the image. */
void pane_text(pane_image *im, const char *s, int x0, int x1, int top, int bottom, int size, uint32_t rgb, int align)
{
    struct type_record type = { FONT_PODIUM, 0, (uint32_t)size, { 0, 0, 0, 0xff }, 1, (uint8_t)align, { 0, 0 } };
    uint8_t aligned;
    int ascent, descent, base, r, x;
    if (!pane || !txt.px || !s || !*s)
        return;
    if (x0 < 0)
        x0 = 0;
    if (x1 > txt.w)
        x1 = txt.w;
    if (x1 <= x0)
        return;
    for (r = 0; r < TEXT_H; r++)
        for (x = x0; x < x1; x++)
            txt.px[r * txt.stride + x] = 0xffff;
    fw_apply_type(pane, &type, txt.gc, &aligned);
    fw_gc_set_mode(txt.gc, 1);
    s = fit(txt.gc, s, x1 - x0, fitted);
    ascent = fw_gc_ascent(txt.gc);
    descent = fw_gc_descent(txt.gc);
    base = (TEXT_H - (ascent + descent)) / 2 + ascent;
    fw_gc_move(txt.gc, x0, base);
    fw_gc_text(txt.gc, s, x1 - x0, align);
    pane_text_blend(im, &txt, x0, x1, top + ((bottom - top) - (ascent + descent)) / 2 + ascent - base, rgb);
}

/* ---------------------------------------------------------------- data */

static const char *provider_text(unsigned type, int id)
{
    char *provider = FW_PROVIDER;
    return provider ? ui_lookup_original(provider, type, id) : 0;
}

static void copy_text(char *dst, const char *src)
{
    int n = src ? (int)strlen(src) : 0;
    if (n > TEXT_MAX - 1)
        n = TEXT_MAX - 1;
    if (n)
        memcpy(dst, src, (size_t)n);
    dst[n] = 0;
}

unsigned pane_song_count(void)
{
    char *provider = FW_PROVIDER, *library = provider ? *(char **)(provider + FW_PROVIDER_LIBRARY) : 0;
    char *db = library ? *(char **)(library + FW_LIBRARY_DB) : 0;
    return db ? *(uint32_t *)(db + FW_DB_TRACK_COUNT) : 0;
}

/* The number of photos as About writes it, or 0 without any: the photo library exists once Apple has loaded a
 * Photo Database (at the start, and again when GaryOS's photo sync changed it). */
static const char *photo_count(void)
{
    char *provider = FW_PROVIDER, *library;
    const char *n;
    if (!provider || !(library = fw_lib_resolve(*(void **)(provider + FW_PROVIDER_LIBRARY)))
        || !*(void **)(library + FW_LIB_PHOTO))
        return 0;
    n = provider_text(FW_TAG_STR, ABOUT_PHOTOS);
    return n && n[0] && (n[0] != '0' || n[1]) ? n : 0;
}

/* The time of day in seconds: the clock chip when the clock starts showing and each minute, the microsecond
 * timer in between; -1 if the chip has no date (iPod5.5Firm split-clock's test). */
static int seconds_of_day(uint32_t now)
{
    if (clock_base_s < 0 || now - clock_base_us >= 60000000u) {
        uint32_t calendar[3];
        unsigned day, month;
        fw_current_time(calendar);
        day = calendar[0] >> 24;
        month = calendar[1] & 0xff;
        clock_base_us = now;
        clock_base_s = day < 1 || day > 31 || month < 1 || month > 12 ? -1
            : (int)((calendar[0] >> 16 & 0xff) * 3600 + (calendar[0] >> 8 & 0xff) * 60 + (calendar[0] & 0xff));
        if (clock_base_s < 0)
            return -1;
    }
    return (clock_base_s + (int)((now - clock_base_us) / 1000000u)) % 86400;
}

typedef int (*format_fn)(void *manager, char *text, unsigned size, unsigned style, const void *calendar);

static int date_text(char *text, unsigned size)
{
    uint32_t calendar[3];
    void *manager = fw_str_table();
    unsigned day, month;
    fw_current_time(calendar);
    day = calendar[0] >> 24;
    month = calendar[1] & 0xff;
    text[0] = 0;
    if (!manager || day < 1 || day > 31 || month < 1 || month > 12)
        return 0;
    (*(format_fn *)(*(char **)manager + FORMAT_SLOT))(manager, text, size, DATE_STYLE, calendar);
    return text[0] != 0;
}

/* The song's cover from the main provider (the surface Now Playing draws), or 0 without pixels. */
static uint32_t *song_cover(void)
{
    uint32_t *cover = (uint32_t *)provider_text(FW_TAG_DRAW, SONG_COVER);
    return cover && cover[FW_SURFACE_PIXELS / 4] && cover[FW_SURFACE_BITS / 4] == 16 ? cover : 0;
}

/* ---------------------------------------------------------------- previews */

static void draw_media(pane_image *im, int photo, const char *text)
{
    int cy = im->h * 43 / 100;
    pane_gradient(im, 0, im->h, 0xf4f4f6, 0xd4d6da);
    pane_empty_icon(im, im->w / 2, cy, photo);
    pane_text(im, text, 4, im->w - 4, cy + 46, cy + 70, 16, 0x5a5f68, PANE_ALIGN_CENTRE);
}

static void draw_photos(pane_image *im)
{
    const char *n = photo_count();
    if (n) {
        copy_text(words, n);
        vs_snprintf(line, sizeof line, words[0] == '1' && !words[1] ? "%s Photo" : "%s Photos", words);
    }
    draw_media(im, 1, n ? line : "No Photos");
}

static void draw_extras(pane_image *im)
{
    char date[40];
    int cy = im->h * 42 / 100;
    pane_gradient(im, 0, im->h, 0x3a5d86, 0x101f33);
    pane_clock_face(im, im->w / 2, cy, CLOCK_R);
    if (date_text(date, sizeof date))
        pane_text(im, date, 4, im->w - 4, cy + CLOCK_R + 26, cy + CLOCK_R + 48, 16, 0xffffff, PANE_ALIGN_CENTRE);
}

static void draw_name(pane_image *im, int top)
{
    copy_text(words, provider_text(FW_TAG_STR, IPOD_NAME));
    pane_text(im, words[0] ? words : "iPod", 4, im->w - 4, top, top + 26, 18, 0x000000, PANE_ALIGN_CENTRE);
}

static void draw_settings(pane_image *im)
{
    int cx = im->w / 2, top = im->h / 10, used = 0;
    int capacity = fw_volume_kb(0), available = fw_volume_free_kb(0);
    pane_gradient(im, 0, im->h, 0xf4f4f6, 0xd4d6da);
    draw_name(im, top);
    pane_ipod_icon(im, cx, top + 32);
    if (capacity > 0 && available >= 0 && available <= capacity)
        used = (int)(124u * (uint32_t)((capacity - available) >> 10) / (uint32_t)((capacity >> 10) | 1));
    pane_storage_bar(im, cx, top + 124, used);
    copy_text(words, provider_text(FW_TAG_STR, IPOD_FREE));
    if (words[0]) {
        vs_snprintf(line, sizeof line, "%s free", words);
        pane_text(im, line, 4, im->w - 4, top + 144, top + 166, 16, 0x3c4048, PANE_ALIGN_CENTRE);
    }
}

static void draw_songs(pane_image *im, int top)
{
    unsigned songs = pane_song_count();
    vs_snprintf(line, sizeof line, songs == 1 ? "%u Song" : "%u Songs", songs);
    pane_text(im, line, 4, im->w - 4, top, top + 24, 16, 0x3c4048, PANE_ALIGN_CENTRE);
}

static void draw_shuffle(pane_image *im)
{
    int cy = im->h * 43 / 100;
    pane_gradient(im, 0, im->h, 0xf4f4f6, 0xd4d6da);
    draw_name(im, im->h / 10);
    pane_shuffle_sign(im, im->w / 2, cy);
    draw_songs(im, cy + 46);
}

static void draw_now_playing(pane_image *im)
{
    uint32_t *cover = song_cover();
    int x0 = (im->w - COVER) / 2, y0 = im->h * 12 / 100, ty = y0 + COVER, k;
    pane_gradient(im, 0, im->h, 0xffffff, 0xeceef2);
    np_pixels = cover ? (const void *)cover[FW_SURFACE_PIXELS / 4] : 0;
    if (cover) {
        const int *r = (const int *)((char *)cover + FW_SURFACE_RECT);
        pane_put_scaled(im, x0, y0, COVER, (const uint16_t *)cover[FW_SURFACE_PIXELS / 4], r[3] - r[1], r[2] - r[0],
                        (int)cover[FW_SURFACE_ROW / 4] / 2);
    } else {
        pane_note_tile(im, x0, y0, COVER);
    }
    copy_text(np_title, provider_text(FW_TAG_STR, SONG_TITLE));
    pane_text(im, np_title, 6, im->w - 6, ty + 10, ty + 32, 16, 0x000000, PANE_ALIGN_CENTRE);
    for (k = 1; k <= 2; k++) {
        copy_text(words, provider_text(FW_TAG_STR, SONG_TITLE + k));
        pane_text(im, words, 6, im->w - 6, ty + 14 + 18 * k, ty + 32 + 18 * k, 14, 0x3c4048, PANE_ALIGN_CENTRE);
    }
}

/* Music without pane_music.c: the library's tile and its number of songs. */
static void draw_music_placeholder(pane_image *im)
{
    int y0 = im->h * 12 / 100;
    pane_gradient(im, 0, im->h, 0xf4f4f6, 0xd4d6da);
    pane_note_tile(im, (im->w - COVER) / 2, y0, COVER);
    draw_songs(im, y0 + COVER + 9);
}

static void render(int kind, uint32_t now)
{
    uint32_t t0 = FW_USEC_NOW, us;
    switch (kind) {
    case PV_PHOTOS: draw_photos(&img); break;
    case PV_VIDEOS: draw_media(&img, 0, "No Videos"); break;
    case PV_EXTRAS: draw_extras(&img); break;
    case PV_SETTINGS: draw_settings(&img); break;
    case PV_SHUFFLE: draw_shuffle(&img); break;
    case PV_NOW_PLAYING: draw_now_playing(&img); np_dirty = 0; break;
    default: {
        int ms = pane_music_draw(&img, now, 1);
        if (ms < 0)
            draw_music_placeholder(&img);
        music_next = ms > 0 ? now + (uint32_t)ms * 1000u : 0;
        break;
    }
    }
    us = FW_USEC_NOW - t0;
    split_pane_stats[ST_RENDER_US] = us;
    split_pane_stats[ST_KIND] = (uint32_t)kind;
    split_pane_stats[ST_RENDER_BY_KIND + kind] = us;
    if (us > split_pane_stats[ST_RENDER_MAX_US])
        split_pane_stats[ST_RENDER_MAX_US] = us;
}

/* ---------------------------------------------------------------- the pane */

static void compose(int off, int x0, int y0, int x1, int y1)
{
    uint32_t t0 = FW_USEC_NOW;
    pane_compose(&out, &img, shade, off, x0, y0, x1, y1);
    split_pane_stats[ST_COMPOSE_US] = FW_USEC_NOW - t0;
}

/* The clock's hands in `out`, `off` pixels to the right. */
static void hands_now(int off, uint32_t now)
{
    int seconds = seconds_of_day(now);
    clock_second = seconds;
    if (seconds >= 0)
        pane_clock_hands(&out, out.w / 2 + off, out.h * 42 / 100, seconds);
}

static void free_image(pane_image *im, uint32_t *surface, uint32_t *gc)
{
    if (im->px) {
        fw_gc_free(gc);
        fw_surface_free(surface);
        im->px = 0;
    }
}

static void release_images(void)
{
    free_image(&img, img_surface, img_gc);
    free_image(&out, out_surface, out_gc);
    free_image(&txt, txt_surface, txt_gc);
    have = 0;
}

static int make_image(pane_image *im, uint32_t *surface, uint32_t *gc, int w, int h)
{
    fw_rect r = { 0, 0, h, w };
    fw_surface_make(surface, &r, FW_DISPLAY_FORMAT, 0, 0);
    if (!surface[FW_SURFACE_PIXELS / 4] || surface[FW_SURFACE_BITS / 4] != 16) {
        fw_surface_free(surface);
        return 0;
    }
    fw_gc_make(gc, surface);
    im->px = (uint16_t *)surface[FW_SURFACE_PIXELS / 4];
    im->stride = (int)surface[FW_SURFACE_ROW / 4] / 2;
    im->w = w;
    im->h = h;
    im->gc = gc;
    return 1;
}

/* The images for a w x h pane, on Apple's heap; 0 (and the pane stays white) if the heap is short. */
static int acquire(int w, int h)
{
    uint32_t *heap = FW_HEAP_OBJECT;
    if (have && img.w == w && img.h == h)
        return 1;
    release_images();
    shown = PV_NONE;
    if (w <= 0 || h <= 0 || !heap || heap[0] < HEAP_RESERVE + 2u * (uint32_t)(w * (2 * h + TEXT_H))) {
        split_pane_stats[ST_NO_MEMORY]++;
        return 0;
    }
    split_pane_stats[ST_HEAP_BEFORE] = heap[0];
    if (!make_image(&img, img_surface, img_gc, w, h) || !make_image(&out, out_surface, out_gc, w, h)
        || !make_image(&txt, txt_surface, txt_gc, w, TEXT_H)) {
        release_images();
        split_pane_stats[ST_NO_MEMORY]++;
        return 0;
    }
    split_pane_stats[ST_HEAP_AFTER] = heap[0];
    pane_shade(shade);
    have = 1;
    return 1;
}

static void release(void)
{
    release_images();
    pane_music_release();
    shown = want = incoming = PV_NONE;
    sliding = 0;
    music_next = 0;
    clock_second = -1;
    clock_base_s = -1;
    np_pixels = 0;
}

static int visible(void)
{
    return pane && *(uint32_t *)pane == LABEL_VTABLE && *(uint16_t *)(pane + FW_VIEW_ELEMENT_ID) == UI_ID_PANE
        && (*(uint32_t *)(pane + FW_VIEW_FLAGS) & 0x1800) == 0x800;
}

static char *child_with_id(char *view, unsigned id)
{
    int n = *(int *)(view + FW_VIEW_CHILD_COUNT), k;
    char **kids = *(char ***)(view + FW_VIEW_CHILDREN);
    for (k = 0; kids && k < n; k++)
        if (*(uint16_t *)(kids[k] + FW_VIEW_ELEMENT_ID) == id)
            return kids[k];
    return 0;
}

/* The preview of the main menu's highlighted row: the list's highlighted row, its item in Menu 24094, its label. */
static int highlighted(void)
{
    char *parent = *(char **)(pane + FW_VIEW_PARENT), *holder, *list, *selection, *item, *record;
    void *menu;
    if (!parent || !(holder = child_with_id(parent, LIST_HOLDER_ID)) || !(list = child_with_id(holder, LIST_ID)))
        return PV_MUSIC;
    selection = *(char **)(list + FW_LIST_SELECTION);
    menu = *(void **)(list + FW_LIST_MENU);
    if (!selection || !menu || !(item = fw_menu_item_at(menu, *(int *)(selection + 0x14)))
        || !(record = *(char **)(item + FW_MENU_ITEM_RECORD)))
        return PV_MUSIC;
    return pane_preview_of(*(int16_t *)(record + 0x14));
}

/* The highlighted row's preview; a change starts the 0.5 s wait. */
static void follow(uint32_t now)
{
    int kind = highlighted();
    if (kind != want) {
        want = (uint8_t)kind;
        want_since = now;
    }
}

static void arm(int ms)
{
    if (!status_owner || armed)
        return;
    fw_timer_set(timer, ms);
    fw_timer_start(timer);
    armed = 1;
}

/* Shows `kind` at once (the main menu comes on screen): no slide. */
static void show_now(int kind, uint32_t now)
{
    shown = want = (uint8_t)kind;
    want_since = now;
    render(kind, now);
    compose(0, 0, 0, out.w, out.h);
    if (kind == PV_EXTRAS)
        hands_now(0, now);
}

/* One frame of the slide. */
static void slide_frame(uint32_t now)
{
    int off = pane_slide_offset(now - slide_start, SLIDE_US, out.w);
    if (incoming == PV_MUSIC && music_next && (int32_t)(now - music_next) >= 0) {
        int ms = pane_music_draw(&img, now, 0);
        music_next = ms > 0 ? now + (uint32_t)ms * 1000u : 0;
    }
    compose(off, 0, 0, out.w, out.h);
    if (incoming == PV_EXTRAS)
        hands_now(off, now);
    split_pane_stats[ST_FRAMES]++;
    if (!off) {
        sliding = 0;
        shown = incoming;
        split_pane_stats[ST_SLIDE_US] = now - slide_start;
    }
}

static void start_slide(uint32_t now)
{
    incoming = want;
    split_pane_stats[ST_FOLLOW_US] = now - want_since;
    render(incoming, now);
    sliding = 1;
    slide_start = FW_USEC_NOW;
    split_pane_stats[ST_SLIDES]++;
}

/* The shown preview's own changes: the clock's second, the Music preview's frames, a new song. 1: redraw. */
static int refresh(uint32_t now, int *ms)
{
    uint32_t t0 = FW_USEC_NOW;
    if (shown == PV_EXTRAS) {
        int seconds = seconds_of_day(now), cx = out.w / 2, cy = out.h * 42 / 100;
        if (seconds == clock_second)
            return 0;
        compose(0, cx - CLOCK_R - 6, cy - CLOCK_R - 6, cx + CLOCK_R + 6, cy + CLOCK_R + 6);
        hands_now(0, now);
    } else if (shown == PV_MUSIC && music_next) {
        int32_t wait = (int32_t)(music_next - now);
        if (wait > 0) {
            if (wait < *ms * 1000)
                *ms = (wait + 999) / 1000;
            return 0;
        }
        wait = pane_music_draw(&img, now, 0);
        music_next = wait > 0 ? now + (uint32_t)wait * 1000u : 0;
        if (wait > 0 && wait < *ms)
            *ms = wait;
        compose(0, 0, 0, out.w, out.h);
    } else if (shown == PV_NOW_PLAYING) {
        uint32_t *cover = song_cover();
        const char *title = provider_text(FW_TAG_STR, SONG_TITLE);
        if (!np_dirty && (cover ? (const void *)cover[FW_SURFACE_PIXELS / 4] : 0) == np_pixels
            && !memcmp(title ? title : "", np_title, strlen(np_title) + 1))
            return 0;
        render(PV_NOW_PLAYING, now);
        compose(0, 0, 0, out.w, out.h);
    } else {
        return 0;
    }
    split_pane_stats[ST_REFRESH_US] = FW_USEC_NOW - t0;
    return 1;
}

static void tick(void)
{
    uint32_t now = FW_USEC_NOW;
    int ms = IDLE_MS, dirty = 0;
    armed = 0;
    split_pane_stats[ST_TICKS]++;
    if (!visible()) {
        release();
        return;
    }
    if (!have || shown == PV_NONE)
        return;
    follow(now);
    if (sliding) {
        slide_frame(now);
        dirty = 1;
        ms = FRAME_MS;
    } else if (want != shown && now - want_since >= FOLLOW_US) {
        start_slide(now);
        ms = FRAME_MS;
    } else {
        dirty = refresh(now, &ms);
        if (want != shown) {
            int32_t wait = (int32_t)(want_since + FOLLOW_US - now) / 1000;
            if (wait < ms)
                ms = wait < 1 ? 1 : wait;
        }
    }
    if (dirty)
        fw_view_invalidate(pane);
    arm(ms);
}

/* ---------------------------------------------------------------- hooks */

static const char pane_answer[] = " ";

int split_try_lookup(void *start, unsigned type, int id, void **out_text)
{
    (void)start;
    if (type != FW_TAG_STR || id != UI_ID_PANE || !ui_split_menu_on)
        return 0;
    *out_text = (void *)pane_answer;           /* a label without a text is not drawn */
    return 1;
}

int split_try_label_draw(void *view, const char *text, void *a3)
{
    fw_rect r, whole;
    char *v = view;
    void *gc = v + FW_VIEW_GC;
    uint32_t t0 = FW_USEC_NOW, us;
    (void)text;
    (void)a3;
    if (*(uint16_t *)(v + FW_VIEW_ELEMENT_ID) != UI_ID_PANE || !ui_split_menu_on) {
        if (have && shown != PV_NONE && visible())
            follow(t0);                         /* a row of a list repainted: the highlight may have moved */
        return 0;
    }
    pane = v;
    split_pane_stats[ST_DRAWS]++;
    fw_gc_prepare(v, gc);
    fw_view_bounds(v, &r);
    if (!acquire(r.right - r.left, PANE_H))
        return 1;
    if (shown == PV_NONE)
        show_now(highlighted(), t0);
    whole.top = out.h - (r.bottom - r.top);     /* the label is below the title bar: the picture's last rows */
    whole.left = 0;
    whole.bottom = out.h;
    whole.right = out.w;
    fw_gc_set_mode(gc, 0);
    fw_gc_blit(gc, out.gc, &whole, &r);
    arm(IDLE_MS);
    us = FW_USEC_NOW - t0;
    split_pane_stats[ST_BLIT_US] = us;
    if (us > split_pane_stats[ST_DRAW_MAX_US])
        split_pane_stats[ST_DRAW_MAX_US] = us;
    return 1;
}

int split_try_status_event(void *self, const int *ev, int *ret)
{
    if (!ui_split_menu_on)
        return 0;
    if (!status_owner) {
        status_owner = self;
        fw_timer_make(self, timer, 0, 0);
    }
    if (self != status_owner || ev[1] != FW_EV_TIMER || ev[2] != (int)timer)
        return 0;
    tick();
    *ret = 1;
    return 1;
}

/* The picture's rows above the label (0-23) into the screen beside the half-width title bar (titlebar.c, at
 * Apple's end of drawing): a copy, no allocation. */
int split_pane_top(uint16_t *dst, int stride, int swap)
{
    int y, x, rows = out.h - (pane ? *(int *)(pane + FW_VIEW_RECT + 8) - *(int *)(pane + FW_VIEW_RECT) : 0);
    if (!have || shown == PV_NONE || !ui_split_menu_on || rows <= 0 || rows > out.h)
        return 0;
    for (y = 0; y < rows; y++) {
        const uint16_t *s = out.px + y * out.stride;
        uint16_t *d = dst + y * stride;
        if (!swap)
            pane_copy16(d, s, out.w);
        else
            for (x = 0; x < out.w; x++)
                d[x] = (uint16_t)(s[x] >> 8 | s[x] << 8);
    }
    return 1;
}

void split_after_notify(void *self, unsigned type, int id)
{
    (void)self;
    if ((type == FW_TAG_STR && id == SONG_TITLE) || (type == FW_TAG_DRAW && id == SONG_COVER))
        np_dirty = 1;
}
