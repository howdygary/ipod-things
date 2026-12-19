/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow for GaryOS on Apple's iPod Video firmware 1.3, as on the iPod classic (coverflow.h).
 *
 * It opens when Select is held in the Albums list (Apple's hold event, type 6, after 0.5 s; or a push 0.7 s
 * old) at the highlighted album, or from Music > Cover Flow (uientry.c calls cf_open_from_menu()) as soon as
 * the Albums list shows. The wheel moves through the albums, which are in order of artist, then album; Select
 * flips the middle cover over to its songs (coverflow_card.c), or, when the card cannot open, opens them in
 * Apple's Albums list (the owner's fallback A); Menu goes back to the Albums list (opened from Music > Cover
 * Flow: to Music); Play, while no song plays, plays the middle album (coverflow_card.c). A short push of Select
 * still opens the highlighted album.
 *
 * Adapted from iPod5.5Firm patches/cover-flow/cover_flow.c 0.6.8 (TheFauxDreamer, GPL-2.0-or-later), as
 * GPL-3.0-only: the kept push of Select and its copy sent through Apple's dispatcher, the hold, the hooks of
 * the list's events, the UI's events and the display's damage, the copy of the screen and the sends to the
 * LCD, the list's timer as the frame timer, the wheel's ticks, the list's selection for Select, the caption
 * drawn with the list's own album label. Firmware facts: its re/cover-flow.md. The look, the motion and the
 * order are the classic's (cfdraw.c, uiart.c); cover_flow.c's check of the up-next file is gone. */
#include <stddef.h>
#include "fw13.h"
#include "cfdraw.h"
#include "coverflow.h"
#include "uiart.h"
#include "uihooks.h"

void *memcpy(void *d, const void *s, size_t n);

#define COLD            __attribute__((minsize))
#define WEAK            __attribute__((weak, noinline))
#define USEC            FW_USEC_NOW
#define HOLD_US         700000      /* no hold event (type 6) yet: a push this old opens Cover Flow */
#define TICK_MS         15          /* the frame timer */
#define LIST_TIMER_MS   100         /* the list's own period (0x23b97c) */
#define STRAY_TICK_US   300000      /* a frame tick can come this long after the close */
#define MENU_WAIT_US    2000000     /* Music > Cover Flow: the Albums list shows within this, or Apple draws */
#define MENU_SETTLE_MS  60          /* and Cover Flow opens once Apple has drawn nothing for this long */
#define SLOTS_MAX       10          /* textures (48 KB each): the covers loaded at a time */
#define SLOTS_MIN       7           /* the covers showing at rest */
#define OPEN_LOADS      3           /* the first frame loads the middle cover and its neighbours */
#define CAPTION_GAP_US  90000       /* while the covers move, a new caption at most this often */
#define ALBUM_TOP       188         /* the caption's rows: the album's caps end on row 203, the artist's on 221 */
#define ARTIST_TOP      206
#define CAPS_FOOT       15          /* the label's caps end this many rows under its top (emulator) */
#define LABEL_LEFT      8
#define GREY            0x528au     /* the artist: #505050 */
#define TITLE_FOOT      17          /* Apple's title bar: its title's caps end on row 17 */
#define TITLE_X0        28          /* the title's room, clear of the play sign and the battery */
#define TITLE_X1        284
#define TITLE_SAMPLE    24          /* a column of the bar's gradient only */
#define TEX_BYTES       (CF_TEX * CF_COL * 2)     /* a cover and its reflection */
#define FIELD(p, off, type) (*(type *)((char *)(p) + (off)))

static struct {
    int active, from_menu, slots, frames;
    int *list;
    uint16_t *fb, *saved, *src, *tex, *note, *blank, *strip;
    uint8_t *alpha;             /* the caption's two lines of coverage, then the title's */
    cf_frame *frame;
    cf_text lines[2], title;
    int16_t slot[SLOTS_MAX];    /* the album of each texture; -1 none */
    cf_motion motion;
    int caption;                /* the album of the caption; -1 none */
    uint32_t caption_at;
    int loads_left, missing, animating, title_dirty, caption_dirty, caption_hidden, wheel;
    int shown_y0, shown_y1;     /* the covers' rows last sent */
} cf;
static int last_album = -1;     /* the middle album when Cover Flow last closed */

/* the push of Select kept until it is a hold or a release (cover_flow.c) */
static void *ui_object;         /* the UI handler's object: fw_ui_activity wants it */
static int pending, *pending_list, swallow_key = -1, sending, menu_pending, *leaving;
static uint32_t push_time, closed_at, menu_at, leave_at;
static void *copy_vtable[6];
static int copy_event[FW_EVENT_WORDS], kept[FW_EVENT_WORDS];

__attribute__((noinline, used)) void cf_probe(uint32_t what, uint32_t a, uint32_t b, uint32_t c)
{
    __asm__ volatile("" : : "r"(what), "r"(a), "r"(b), "r"(c) : "memory");
}

static void probe(uint32_t what, uint32_t a, uint32_t b, uint32_t c)
{
    cf_probe(what | (USEC >> 10) << 8, a, b, c);
}

/* ---------- the card's part: none unless coverflow_card.c is built ---------- */

WEAK int cf_card_event(int *ev, int type, int key)
{
    (void)ev, (void)type, (void)key;
    return 0;
}

WEAK void cf_card_frame(uint32_t now, cf_card_state *st)
{
    (void)now, (void)st;
}

WEAK void cf_card_draw(uint16_t *fb, int y0, int y1)
{
    (void)fb, (void)y0, (void)y1;
}

WEAK void cf_card_closed(void)
{
}

WEAK int cf_card_list_event(int *list, int *ev, int *ret)
{
    (void)list, (void)ev, (void)ret;
    return 0;
}

WEAK int cf_card_ui_event(void *ui, int *ev, int *ret)
{
    (void)ui, (void)ev, (void)ret;
    return 0;
}

/* ---------- helpers ---------- */

static uint32_t heap_free(void)
{
    uint32_t *heap = FW_HEAP_OBJECT;
    return heap ? heap[0] : 0;
}

static void *list_timer(void)
{
    return (char *)cf.list + FW_LIST_TIMER;
}

static void arm_list(int *list, int ms)
{
    void *timer = (char *)list + FW_LIST_TIMER;
    fw_timer_stop(timer);
    fw_timer_set(timer, ms);
    fw_timer_start(timer);
}

static void arm(void)
{
    arm_list(cf.list, TICK_MS);
}

static void timer_back(int *list)          /* the list's timer as Apple uses it */
{
    void *timer = (char *)list + FW_LIST_TIMER;
    fw_timer_stop(timer);
    fw_timer_set(timer, LIST_TIMER_MS);
}

static void *focused(void)
{
    char *context = fw_ui_context();
    return context ? *(void **)(context + FW_CONTEXT_FOCUS) : 0;
}

static int visible(int *view)
{
    return (FIELD(view, FW_VIEW_FLAGS, int) & 0x1800) == 0x800;
}

static int is_albums_list(int *list)
{
    return FIELD(list, FW_VIEW_ELEMENT_ID, uint16_t) == FW_ALBUMS_LIST_ID && visible(list);
}

static char *library(void)
{
    char *provider = FW_PROVIDER;
    return provider ? fw_lib_resolve(*(void **)(provider + FW_PROVIDER_LIBRARY)) : 0;
}

/* The steps of 0x169718: bind (it waits for the last update), the rows, flush. Never the damage function
 * here: with the flag at 0x1081ec54 set it binds again and waits for its own update (cover-flow.md). */
COLD static void send_screen(int top, int bottom)
{
    char *server = fw_display_server();
    fw_display_bind(server, FW_LAYER_INDEX);
    fw_display_lock(server + FW_SERVER_LOCK);
    server[FW_SERVER_DIRTY] = 1;
    FIELD(server, FW_SERVER_TOP, uint16_t) = (uint16_t)top;
    FIELD(server, FW_SERVER_BOTTOM, uint16_t) = (uint16_t)bottom;
    fw_display_unlock(server + FW_SERVER_LOCK);
    fw_display_flush(server, FW_LAYER_INDEX);
}

/* ---------- the Albums list under Cover Flow ---------- */

/* The rows of an Albums list: the album pool indexes of the library's album list (*count of them), after
 * "All" when the list has it. Returns the row of the first album, -1 if the list does not show that list. */
static int list_rows(int *list, int **rows, int *count, char **db)
{
    char *lib = library();
    int shown;
    if (!lib || !list || !(*db = FIELD(lib, FW_LIBRARY_DB, char *)) || !(*rows = FIELD(lib, FW_LIBRARY_ALBUMS, int *)))
        return -1;
    *count = FIELD(lib, FW_LIBRARY_ALBUM_COUNT, int);
    shown = FIELD(list, FW_LIST_ROWS, int);
    return shown == *count + 1 ? 1 : shown == *count ? 0 : -1;
}

int cf_album_row(int album)
{
    const uiart_album *al = uiart_album_at((unsigned)album);
    char *db;
    int *rows, count, first = list_rows(cf.list, &rows, &count, &db), i;
    if (!al || !cf.active || first < 0)
        return -1;
    for (i = 0; i < count; i++)
        if (uiart_pool_hash(db + FW_DB_ALBUM_POOL, rows[i]) == al->hash)
            return i + first;
    return -1;
}

/* the album of the list's highlighted row; -1 for "All" or a row of no album of the table */
COLD static int album_of_selection(int *list)
{
    char *db, *selection = FIELD(list, FW_LIST_SELECTION, char *);
    int *rows, count, first = list_rows(list, &rows, &count, &db), row;
    if (first < 0 || !selection)
        return -1;
    row = FIELD(selection, 0x14, int) - first;
    if (row < 0 || row >= count)
        return -1;
    return uiart_find_hash(uiart_pool_hash(db + FW_DB_ALBUM_POOL, rows[row]));
}

/* ---------- covers ---------- */

static int cached(int album)
{
    int s;
    for (s = 0; s < cf.slots; s++)
        if (cf.slot[s] == album)
            return s;
    return -1;
}

/* The album's texture: loaded, the note tile (no cover), or the blank tile (a load in a later frame). */
static const uint16_t *texture(int album, int load)
{
    const uiart_album *al = uiart_album_at((unsigned)album);
    int s = cached(album), far = 0, far_d = -1, side;
    uint32_t t0, read;
    uint16_t *t;
    if (!al || al->art_offset == UIART_NONE)
        return cf.note;
    if (s >= 0)
        return cf.tex + s * CF_TEX * CF_COL;
    if (!load || cf.loads_left <= 0) {
        cf.missing = 1;
        return cf.blank;
    }
    cf.loads_left--;
    for (s = 0; s < cf.slots; s++) {      /* the slot of the cover farthest from the middle */
        int d = cf.slot[s] < 0 ? 0x7fffffff : cf.slot[s] - cf.motion.centre;
        if (d < 0)
            d = -d;
        if (d > far_d) {
            far_d = d;
            far = s;
        }
    }
    t = cf.tex + far * CF_TEX * CF_COL;
    t0 = USEC;
    side = uiart_load((unsigned)album, cf.src);
    read = USEC - t0;
    if (side > 0) {
        uiart_texture(cf.src, side, t, CF_COL);
        cf_reflect(t);
    } else
        memcpy(t, cf.note, TEX_BYTES);     /* unreadable: the note, not tried again while Cover Flow shows */
    cf.slot[far] = (int16_t)album;
    probe(CF_PROBE_LOAD, USEC - t0, (uint32_t)album | read << 16, (uint32_t)(side & 0xff));
    return t;
}

const uint16_t *cf_texture(int album)
{
    const uiart_album *al = uiart_album_at((unsigned)album);
    int s = cf.active ? cached(album) : -1;
    if (cf.active && al && al->art_offset == UIART_NONE)
        return cf.note;
    return s >= 0 ? cf.tex + s * CF_TEX * CF_COL : 0;
}

/* At rest: one more cover around the middle, as many as the slots keep without one pushing out another.
 * Returns 1 if it loaded one. */
static int preload(void)
{
    int k, a, c = cf.motion.centre;
    for (k = 1; k <= (cf.slots - 1) / 2; k++)
        for (a = c - k; a <= c + k; a += 2 * k) {
            const uiart_album *al = uiart_album_at((unsigned)a);
            if (al && al->art_offset != UIART_NONE && cached(a) < 0) {
                cf.loads_left = 1;
                texture(a, 1);
                return 1;
            }
        }
    return 0;
}

/* ---------- the caption ---------- */

/* The album label of the list's row template: the font and colours of the rows. */
COLD static int *row_label(void)
{
    int *cell = FIELD(cf.list, FW_LIST_CELL, int *), k, n;
    int **kids;
    if (!cell)
        return 0;
    n = FIELD(cell, FW_VIEW_CHILD_COUNT, int);
    kids = FIELD(cell, FW_VIEW_CHILDREN, int **);
    for (k = 0; kids && k < n; k++)
        if (FIELD(kids[k], FW_VIEW_ELEMENT_ID, uint16_t) == FW_ALBUM_CELL_ID)
            return kids[k];
    return 0;
}

/* The label draws the text in rows [top, bottom) of the screen: on the top view for this draw, then every
 * field it changed back. */
COLD static void label_text(int *label, const char *text, int top, int bottom)
{
    int *root = cf.list, saved_rect[4], k;
    void *saved_parent = FIELD(label, FW_VIEW_PARENT, void *);
    int saved_flags = FIELD(label, FW_VIEW_FLAGS, int);
    uint8_t saved_state = FIELD(label, FW_LABEL_STATE, uint8_t);
    int *rect = &FIELD(label, FW_VIEW_RECT, int);
    while (FIELD(root, FW_VIEW_PARENT, int *))
        root = FIELD(root, FW_VIEW_PARENT, int *);
    for (k = 0; k < 4; k++)
        saved_rect[k] = rect[k];
    FIELD(label, FW_VIEW_PARENT, void *) = root;
    rect[0] = top;
    rect[1] = LABEL_LEFT;
    rect[2] = bottom;
    rect[3] = CF_W - LABEL_LEFT;
    fw_label_draw(label, text, 0);
    for (k = 0; k < 4; k++)
        rect[k] = saved_rect[k];
    FIELD(label, FW_VIEW_FLAGS, int) = saved_flags;
    FIELD(label, FW_VIEW_PARENT, void *) = saved_parent;
    FIELD(label, FW_LABEL_STATE, uint8_t) = saved_state;
}

/* A text drawn by Apple's label in rows [top, top + CF_TEXT_ROWS) of the framebuffer (which the next frame
 * draws again), taken as coverage moved to the middle. */
COLD static void take_text(const char *text, int top, uint8_t *alpha, uint16_t colour, cf_text *line)
{
    int *label = row_label(), y, x0, x1;
    uint32_t *row = (uint32_t *)(void *)(cf.fb + top * CF_W);
    for (y = 0; y < CF_TEXT_ROWS * CF_W / 2; y++)
        row[y] = 0xffffffffu;
    if (label && text[0])
        label_text(label, text, top, top + CF_TEXT_ROWS);
    line->alpha = 0;
    if (cf_text_take(cf.fb, top, alpha, &x0, &x1)) {
        line->alpha = alpha;
        line->top = top;
        line->x0 = x0;
        line->x1 = x1;
        line->colour = colour;
    }
}

/* "Cover Flow" in Apple's title bar, as on the classic: the title there gives way to the bar's own gradient
 * (one colour a row), then the text goes on it in black, its caps ending where Apple's do. */
static void paint_title(void)
{
    const cf_text *t = &cf.title;
    int y, x, shift = TITLE_FOOT - CAPS_FOOT;
    for (y = 1; y < CF_TOP - 1; y++) {
        uint16_t *row = cf.fb + y * CF_W, bar = row[TITLE_SAMPLE];
        for (x = TITLE_X0; x < TITLE_X1; x++)
            row[x] = bar;
    }
    if (!t->alpha)
        return;
    for (y = 0; y < CF_TEXT_ROWS; y++) {
        const uint8_t *a = t->alpha + y * CF_W;
        uint16_t *row = cf.fb + (y + shift) * CF_W;
        if (y + shift < 1 || y + shift >= CF_TOP - 1)
            continue;
        for (x = t->x0; x < t->x1; x++)
            if (a[x])
                row[x] = cf_mix(row[x], 0, (uint32_t)a[x] + (a[x] >> 7));
    }
}

/* The album's name and artist, drawn by Apple's label in the caption's rows, taken as coverage and moved to
 * the middle; the frame draws them over the covers. */
COLD static void make_caption(int album)
{
    int line;
    char text[200];
    uint32_t t0 = USEC;
    for (line = 0; line < 2; line++) {
        if (uiart_text((unsigned)album, line, text, sizeof text) <= 0)
            text[0] = 0;
        take_text(text, line ? ARTIST_TOP : ALBUM_TOP, cf.alpha + line * CF_TEXT_ROWS * CF_W, line ? GREY : 0,
                  &cf.lines[line]);
    }
    cf.caption = album;
    cf.caption_at = USEC;
    cf.caption_dirty = 1;
    probe(CF_PROBE_CAPTION, USEC - t0, (uint32_t)album, 0);
}

/* ---------- frames ---------- */

static void render(int loads, int full, const cf_card_state *card)
{
    uint32_t t0 = USEC;
    cf_frame *f = cf.frame;
    int first, last, a, k, y0, y1, loaded, caption = 0, centre = cf.motion.centre;
    static const cf_text none;
    if (card->only && !full) {            /* the card alone changed: its rows over the covers as they are */
        y0 = card->y0 < CF_TOP ? CF_TOP : card->y0;
        y1 = card->y1 > CF_H ? CF_H : card->y1;
        if (cf.title_dirty)
            paint_title();
        cf_card_draw(cf.fb, y0, y1);
        send_screen(cf.title_dirty ? 0 : y0, y1);
        cf.title_dirty = 0;
        cf.frames++;
        probe(CF_PROBE_FRAME, USEC - t0, (uint32_t)(y0 << 16 | y1), (uint32_t)(centre << 16));
        return;
    }
    cf.loads_left = loads;
    cf.missing = 0;
    cf_band(&cf.motion, &first, &last);
    for (k = 0; cf.loads_left > 0 && (centre - k >= first || centre + k <= last); k++) {
        if (centre - k >= first || k == 0)
            texture(centre - k, 1);        /* the middle first, then outwards */
        if (k && centre + k <= last)
            texture(centre + k, 1);
    }
    loaded = loads - cf.loads_left;
    if (!card->hide_caption && cf.caption != centre &&
        (cf.motion.ease >= CF_ONE || (!loaded && t0 - cf.caption_at >= CAPTION_GAP_US))) {
        make_caption(centre);
        caption = 1;
    }
    if (card->hide_caption != cf.caption_hidden) {
        cf.caption_hidden = card->hide_caption;
        cf.caption_dirty = 1;
    }
    cf_frame_begin(f);
    f->fb = cf.fb;
    f->strip = cf.strip;
    for (a = first; a <= last; a++) {
        cf_pose p = cf_pose_of(&cf.motion, a);
        if (p.x >= CF_BAND * CF_ONE || p.x <= -CF_BAND * CF_ONE || (card->hide_middle && a == centre))
            continue;
        const uint16_t *t = texture(a, 0);
        cf_frame_add(f, t, t == cf.blank ? 0 : CF_COL, &p);
    }
    cf_frame_finish(f);
    f->text[0] = card->hide_caption ? none : cf.lines[0];
    f->text[1] = card->hide_caption ? none : cf.lines[1];
    y0 = f->y0 < cf.shown_y0 ? f->y0 : cf.shown_y0;
    y1 = f->y1 > cf.shown_y1 ? f->y1 : cf.shown_y1;
    if (cf.caption_dirty) {
        if (y0 >= y1 || y0 > ALBUM_TOP)
            y0 = ALBUM_TOP;
        if (y1 < ARTIST_TOP + CF_TEXT_ROWS)
            y1 = ARTIST_TOP + CF_TEXT_ROWS;
        cf.caption_dirty = 0;
    }
    if (card->y0 < card->y1) {
        if (y0 >= y1 || card->y0 < y0)
            y0 = card->y0 < CF_TOP ? CF_TOP : card->y0;
        if (card->y1 > y1)
            y1 = card->y1 > CF_H ? CF_H : card->y1;
    }
    if (full) {
        y0 = CF_TOP;
        y1 = CF_H;
    }
    if (cf.title_dirty)
        paint_title();
    if (y0 < y1) {
        cf_frame_draw(f, y0, y1);
        cf_card_draw(cf.fb, y0, y1);
        send_screen(cf.title_dirty ? 0 : y0, y1);
        cf.title_dirty = 0;
    } else if (cf.title_dirty) {
        send_screen(0, CF_TOP);
        cf.title_dirty = 0;
    }
    cf.shown_y0 = f->y0;
    cf.shown_y1 = f->y1;
    cf.frames++;
    probe(CF_PROBE_FRAME, USEC - t0, (uint32_t)(y0 << 16 | y1), (uint32_t)(centre << 16 | loaded << 8 | caption));
}

/* One tick of the frame timer: a frame while anything moves, else one more cover loaded, else the timer
 * stops. The timer starts before the frame is drawn, so the frames follow each other without a pause. */
static void tick(void)
{
    uint32_t now = USEC;
    cf_card_state card = { 0, 0, 0, 0, 0, 0 };
    int moved = cf_update(&cf.motion, now);
    cf_card_frame(now, &card);
    if (!moved && !cf.missing && !cf.title_dirty && !card.busy && card.y0 >= card.y1 &&
        (card.hide_caption || cf.caption == cf.motion.centre) && card.hide_caption == cf.caption_hidden) {
        cf.animating = preload();
        if (cf.animating)
            arm();
        return;
    }
    /* the card's rows alone while the covers rest, loaded, under the caption as shown */
    card.only = card.only && card.y0 < card.y1 && !moved && !cf.missing && cf.motion.ease >= CF_ONE &&
                card.hide_caption == cf.caption_hidden && (card.hide_caption || cf.caption == cf.motion.centre);
    arm();
    render(1, 0, &card);
    cf.animating = 1;
}

void cf_redraw(void)
{
    if (cf.active && !cf.animating) {
        cf.animating = 1;
        arm();
    }
}

/* n albums on: a new centre, the click of the lists, and the frames from the timer */
static void scroll(int n)
{
    int old = cf.motion.centre;
    if (cf_scroll(&cf.motion, old + n, USEC) == old)
        return;
    fw_ui_click();
    cf_redraw();
}

/* ---------- open and close ---------- */

static void release(void *p)
{
    if (p)
        ui_free(p);
}

COLD static void free_buffers(void)
{
    release(cf.saved);
    release(cf.src);
    release(cf.tex);
    release(cf.note);
    release(cf.blank);
    release(cf.strip);
    release(cf.alpha);
    release(cf.frame);
    cf.saved = cf.src = cf.tex = cf.note = cf.blank = cf.strip = 0;
    cf.alpha = 0;
    cf.frame = 0;
}

/* Returns 1 if Cover Flow shows. album: the middle one; -1 the list's highlighted one (else the first). */
COLD static int open_flow(int *list, int album, int from_menu)
{
    char *server = fw_display_server(), *layer, *surface;
    uint32_t t0 = USEC, heap0 = heap_free();
    cf_card_state card = { 0, 0, 0, 0, 0, 0 };
    int n, s;
    if ((unsigned)FW_LAYER_INDEX >= FW_LAYER_COUNT)
        return 0;
    layer = server + FW_SERVER_LAYERS + FW_LAYER_INDEX * FW_LAYER_SIZE;
    surface = FIELD(layer, FW_LAYER_SURFACE, char *);
    if (*layer != 1 || !surface || FIELD(surface, 0x10, int) != CF_W * 2)
        return 0;
    n = uiart_refresh();
    probe(CF_PROBE_TABLE, USEC - t0, (uint32_t)n, heap0);
    if (n <= 0)
        return 0;
    cf.fb = FIELD(layer, FW_LAYER_FB, uint16_t *);
    cf.saved = ui_alloc(CF_W * CF_H * 2);
    cf.src = ui_alloc(UIART_SOURCE_BYTES);
    cf.note = ui_alloc(TEX_BYTES);
    cf.blank = ui_alloc(CF_COL * 2);
    cf.strip = ui_alloc(8 * CF_H * 2);
    cf.alpha = ui_alloc(3 * CF_TEXT_ROWS * CF_W);
    cf.frame = ui_alloc(sizeof *cf.frame);
    for (cf.slots = SLOTS_MAX; cf.slots >= SLOTS_MIN && !(cf.tex = ui_alloc((uint32_t)cf.slots * TEX_BYTES)); cf.slots--)
        ;
    if (!cf.saved || !cf.src || !cf.note || !cf.blank || !cf.strip || !cf.alpha || !cf.frame || !cf.tex) {
        free_buffers();
        return 0;
    }
    memcpy(cf.saved, cf.fb, CF_W * CF_H * 2);
    cf_paint_note(cf.note);
    cf_paint_blank(cf.blank);
    probe(CF_PROBE_PREP, USEC - t0, (uint32_t)cf.slots, 0);
    for (s = 0; s < SLOTS_MAX; s++)
        cf.slot[s] = -1;
    if (album < 0)
        album = album_of_selection(list);
    cf.list = list;
    cf.from_menu = from_menu;
    cf.active = 1;
    cf.frames = 0;
    cf.wheel = 0;
    cf.caption = -1;
    cf.caption_at = 0;
    cf.caption_hidden = 0;
    cf.caption_dirty = 0;
    cf.lines[0].alpha = cf.lines[1].alpha = 0;
    cf.shown_y0 = cf.shown_y1 = CF_TOP;
    take_text("Cover Flow", ALBUM_TOP, cf.alpha + 2 * CF_TEXT_ROWS * CF_W, 0, &cf.title);
    cf.title_dirty = 1;                   /* the title bar says Cover Flow */
    cf_rest(&cf.motion, n, album < 0 ? 0 : album);
    render(OPEN_LOADS, 1, &card);
    cf.animating = 0;
    if (cf.missing) {                     /* the timer loads the other covers, one a frame */
        cf.animating = 1;
        arm();
    }
    probe(CF_PROBE_OPEN, USEC - t0, USEC - push_time, heap_free());
    return 1;
}

/* Apple's screen back; send: to the LCD now (in the damage hook Apple sends it itself). */
COLD static void close_flow(int send, int why)
{
    int *view = cf.list, frames = cf.frames;
    if (!cf.active)
        return;
    memcpy(cf.fb, cf.saved, CF_W * CF_H * 2);
    timer_back(cf.list);
    closed_at = USEC;
    last_album = cf.motion.centre;
    cf.active = 0;
    cf.animating = 0;
    cf_card_closed();
    free_buffers();
    uiart_close_file();
    if (send)
        send_screen(0, CF_H);
    /* Apple may have changed its views meanwhile: the top view draws again (a hidden view does not) */
    while (FIELD(view, FW_VIEW_PARENT, int *))
        view = FIELD(view, FW_VIEW_PARENT, int *);
    fw_view_invalidate(view);
    probe(CF_PROBE_CLOSE, heap_free(), (uint32_t)frames, (uint32_t)why);
}

int cf_shown(void)
{
    return cf.active;
}

int *cf_albums_list(void)
{
    return cf.active ? cf.list : 0;
}

int cf_centre(void)
{
    return cf.active ? cf.motion.centre : -1;
}

uint16_t *cf_framebuffer(void)
{
    return cf.active ? cf.fb : 0;
}

uint32_t cf_now(void)
{
    return USEC;
}

cf_pose cf_pose_now(int album)
{
    return cf_pose_of(&cf.motion, album);
}

int *cf_row_label(void)
{
    return cf.active ? row_label() : 0;
}

void cf_close(int send)
{
    close_flow(send, 2);
}

static void select_row(int row)
{
    int *list = cf.list;
    ((void (*)(int *, int))(*(void ***)list)[FW_LIST_SET_SELECTION / 4])(list, row);
    close_flow(1, 1);
}

void cf_open_album_list(int album)
{
    int row = cf_album_row(album);
    if (row >= 0)
        select_row(row);
}

void cf_open_from_menu(void)
{
    menu_pending = 1;
    menu_at = USEC;
}

/* Apple's screen as it is now, drawn again and sent (the damage no longer held back) */
static void redraw_focused(void)
{
    int *view = focused();
    if (!view)
        return;
    while (FIELD(view, FW_VIEW_PARENT, int *))
        view = FIELD(view, FW_VIEW_PARENT, int *);
    fw_view_invalidate(view);
}

/* ---------- the copy of a push of Select (cover_flow.c) ---------- */

static void event_keep(int *ev)
{
    (void)ev;                             /* the dispatcher deletes an event with its slot +4 */
}

/* A copy of the push with a copy of its vtable (0x676974) whose slot +4 does not delete it. */
COLD static void send_copy(const int *ev, int type)
{
    int i;
    void **vt = *(void ***)ev;
    for (i = 0; i < 6; i++)
        copy_vtable[i] = vt[i];
    copy_vtable[1] = (void *)event_keep;
    for (i = 0; i < FW_EVENT_WORDS; i++)
        copy_event[i] = ev[i];
    copy_event[0] = (int)copy_vtable;
    copy_event[1] = type;
    sending = 1;
    fw_dispatch_event(copy_event, 0);
    sending = 0;
}

/* the release of a key, as the UI handler counts it (0x1d820c) */
static void key_released(void *ui)
{
    uint8_t *down = (uint8_t *)ui + FW_UI_KEYS_DOWN;
    if (*down)
        (*down)--;
}

/* ---------- the hooks ---------- */

static int active_event(int *ev, int *ret)
{
    int type = ev[1], key, steps;
    *ret = 1;
    if (type == FW_EV_TIMER && ev[2] == (int)list_timer()) {
        if (cf.animating)
            tick();
        return 1;
    }
    if (type == FW_EV_WHEEL) {
        if (ui_object)
            fw_ui_activity(ui_object, 0);
        if (cf_card_event(ev, type, 0))
            return 1;
        /* word 3: the wheel's ticks since the last event (96 a turn); Apple adds them up while the UI task
         * draws. The ticks short of an album are kept, either way. */
        cf.wheel += ev[3];
        steps = cf.wheel / CF_WHEEL_TICKS;
        cf.wheel -= steps * CF_WHEEL_TICKS;
        if (steps)
            scroll(steps);
        probe(CF_PROBE_WHEEL, (uint32_t)ev[3], (uint32_t)cf.wheel, (uint32_t)cf.motion.centre);
        return 1;
    }
    if (type < FW_EV_KEY_DOWN || type > FW_EV_KEY_UP)
        return 0;
    key = (int)FW_KEY_OF(ev);
    if (cf_card_event(ev, type, key))
        return 1;
    if (key == FW_KEY_PLAY)
        return 0;
    if (type == FW_EV_KEY_DOWN && key == FW_KEY_SELECT) {
        int row = cf_album_row(cf.motion.centre);
        if (row < 0)
            return 1;                     /* the list under Cover Flow has no such album */
        select_row(row);
        return 0;                         /* the push goes on to the list: Apple opens the album */
    }
    if (type == FW_EV_KEY_DOWN && key == FW_KEY_MENU) {
        if (cf.from_menu) {
            /* Apple goes back to Music at the release; its slide would show the Albums list, so its
             * drawings stay off the LCD until Music is up (cf_try_damage, cf_try_list_event) */
            leaving = cf.list;
            leave_at = USEC;
            close_flow(0, 1);
        } else {
            close_flow(1, 1);
            swallow_key = FW_KEY_MENU;
        }
    }
    return 1;
}

/* The browse lists' event method (0x6772c0): the focused list gets each push and the wheel first. */
int cf_try_list_event(int *list, int *ev, void *a3, int a4, int *ret)
{
    int type = ev[1], card;
    (void)a3, (void)a4;
    if (sending)
        return 0;
    card = cf_card_list_event(list, ev, ret);
    if (card)
        return card > 0;
    if (cf.active)
        return list == cf.list ? active_event(ev, ret) : 0;
    *ret = 1;
    /* back from Music > Cover Flow: the tick cf_try_damage armed once Apple's slide to Music ended */
    if (leaving && list == leaving && type == FW_EV_TIMER && ev[2] == (int)((char *)list + FW_LIST_TIMER)) {
        timer_back(list);
        leaving = 0;
        redraw_focused();
        return 1;
    }
    /* a frame tick after the close: Apple's handler of this timer (the row's blink, counted at list + 0xf8)
     * would count down from 255 and repeat the last key */
    if (type == FW_EV_TIMER && ev[2] == (int)((char *)list + FW_LIST_TIMER) && USEC - closed_at < STRAY_TICK_US)
        return 1;
    /* Music > Cover Flow: the tick cf_try_damage armed once Apple drew the Albums list and then nothing */
    if (menu_pending && type == FW_EV_TIMER && ev[2] == (int)((char *)list + FW_LIST_TIMER) &&
        is_albums_list(list) && focused() == list) {
        menu_pending = 0;
        push_time = menu_at;
        if (!open_flow(list, last_album, 1)) {
            timer_back(list);
            redraw_focused();              /* Apple's screen as Apple drew it */
        }
        return 1;
    }
    if (pending && list == pending_list && USEC - push_time >= HOLD_US) {
        /* the list gets timer events (type 9) while the key is held */
        pending = 0;
        if (open_flow(list, -1, 0)) {
            swallow_key = FW_KEY_SELECT;
            return type >= FW_EV_KEY_DOWN && type <= FW_EV_KEY_UP;
        }
        send_copy(kept, FW_EV_KEY_DOWN);  /* no Cover Flow: as Apple does */
    }
    if (type == FW_EV_KEY_DOWN && FW_KEY_OF(ev) == FW_KEY_SELECT && is_albums_list(list)) {
        int i;
        for (i = 0; i < FW_EVENT_WORDS; i++)
            kept[i] = ev[i];
        pending = 1;
        pending_list = list;
        push_time = USEC;
        return 1;
    }
    return 0;
}

/* The UI event handler (0x6701f0): it gets each key event before the list, and the repeat, the hold and the
 * release alone. Apple acts on Menu at its hold or release here. */
int cf_try_ui_event(void *ui, int *ev, int *ret)
{
    int type = ev[1], key, card;
    ui_object = ui;
    card = cf_card_ui_event(ui, ev, ret);
    if (card)
        return card > 0;
    *ret = 1;
    if (type < FW_EV_KEY_DOWN || type > FW_EV_KEY_UP)
        return 0;
    key = (int)FW_KEY_OF(ev);
    if (sending) {                        /* this handler had the push itself */
        *ret = 0;
        return type == FW_EV_KEY_DOWN;
    }
    if (key == swallow_key && type != FW_EV_KEY_DOWN) {   /* the rest of a push Cover Flow used */
        if (type == FW_EV_KEY_UP) {
            swallow_key = -1;
            key_released(ui);
        }
        return 1;
    }
    if (pending && key == FW_KEY_SELECT && type == FW_EV_KEY_HOLD) {
        pending = 0;
        if (open_flow(pending_list, -1, 0)) {
            swallow_key = FW_KEY_SELECT;
            return 1;
        }
        send_copy(kept, FW_EV_KEY_DOWN);
        return 0;
    }
    if (pending && key == FW_KEY_SELECT && type != FW_EV_KEY_DOWN) {
        if (type != FW_EV_KEY_UP)
            return 1;                     /* the repeats */
        pending = 0;
        if (USEC - push_time >= HOLD_US && open_flow(pending_list, -1, 0)) {
            key_released(ui);
            return 1;
        }
        send_copy(kept, FW_EV_KEY_DOWN);  /* a short push: the album opens as before */
        return 0;
    }
    return 0;
}

/* The display's damage (0x17ef98). While Cover Flow shows over the focused list, Apple's drawings stay in the
 * framebuffer and only Cover Flow's frames go to the LCD; Apple's title bar goes with the next one. Music >
 * Cover Flow: nothing of Apple's new screen shows until Cover Flow opens over it, and nothing of the Albums
 * list on the way back to Music. */
int cf_try_damage(void *unused, fw_rect *r, int zero, int *ret)
{
    void *focus;
    (void)unused, (void)zero;
    if (leaving) {
        if (USEC - leave_at >= MENU_WAIT_US) {
            leaving = 0;
            return 0;
        }
        arm_list(leaving, MENU_SETTLE_MS);  /* its tick lets Apple draw Music (cf_try_list_event) */
        *ret = 1;
        return 1;
    }
    if (menu_pending && !cf.active) {
        if (USEC - menu_at >= MENU_WAIT_US) {
            menu_pending = 0;             /* no Albums list came: Apple's screen as it is */
            return 0;
        }
        focus = focused();
        if (focus && is_albums_list(focus))
            arm_list(focus, MENU_SETTLE_MS);   /* its tick opens Cover Flow (cf_try_list_event) */
        *ret = 1;
        return 1;
    }
    if (!cf.active)
        return 0;
    if (visible(cf.list) && focused() == cf.list) {
        if (r && r->top < CF_TOP) {
            cf.title_dirty = 1;
            cf_redraw();
        }
        *ret = 1;
        return 1;
    }
    close_flow(0, 0);                     /* Apple shows a new screen or a message */
    return 0;
}
