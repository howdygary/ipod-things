/* SPDX-License-Identifier: GPL-3.0-only */
/* Cover Flow's flip card, as on the iPod classic (coverflow.h, cfcard.h). Select turns the middle cover over to
 * its album's songs; the wheel moves the highlight (the list scrolls as Apple's lists do), with the click;
 * Select on a song opens Apple's songs of the album at that song, where the user's next Select or Play plays it
 * (the owner's fallback A, at the song); Menu turns the card back. Play, while no song plays, plays the middle
 * album from its first song; while a song plays it is Apple's (it pauses) and Cover Flow stays.
 *
 * The card is drawn once, when it opens, into a texture of 256 x 256 (128 KB, column after column): its ground
 * (cfcard.c), then each text black on white by Apple's renderer in a work surface of the card's own, with the
 * Type of the list's row label (the rows' font, Podium Sans), taken as coverage; texts too wide end with an
 * ellipsis, measured by Apple's own fit. The turn warps the texture (cf_draw_quad); flat, its rows are copied to
 * the framebuffer, and a move of the highlight sends only the two rows (the highlight is made from the row's
 * plain pixels, kept for its way back); a scroll moves the rows and draws the new ones. All of it is freed when
 * Cover Flow closes or the card has turned back.
 *
 * Through Apple's screens, with the user's own keys. Apple acts on Select and Play at their release, from the
 * focused list's selected row. Select on a song: Cover Flow closes on Apple's Albums list at the album's row (in
 * Apple's order) and the push goes on to that list (coverflow.c, as fallback A), whose release Apple opens the
 * album's songs at; a firmware timer on the Albums list (which stays under them) then highlights the song's row
 * (found by its track) in them. Play on a cover: the Albums list gets the album's row and Apple's UI handler
 * the release, which plays the album as from Apple's own list. With CARD_PLAY, Select or Play on a song plays it
 * at once (the C0 spike's method): the album's row gets a whole push of Select of the card's own (key-down, then
 * key-up, sent through Apple's dispatcher, which Apple's UI handler takes as the user's), within which Apple
 * opens the songs; the song's row is highlighted and the user's own release, which Apple's UI handler gets
 * next, plays it. In the emulator, a song started within moments of Cover Flow closing stopped at 0:00 in some
 * runs, by Apple's own Play over Cover Flow too (and Apple's next change of song then waited for it); started
 * by the user's next Select in Apple's songs, none did: CARD_PLAY is off.
 *
 * Adapted from iPod5.5Firm patches/cover-flow/cover_flow.c 0.6.8 (TheFauxDreamer, GPL-2.0-or-later), as
 * GPL-3.0-only: the copied event with a copied vtable whose delete does nothing, sent through Apple's
 * dispatcher, and the keys-down count of a push kept from Apple. Firmware facts beyond fw13ui.h: this
 * experiment's spike C0 (emulator): the browse lists' vtable, the music browser's rows and their tracks; this
 * experiment's disassembly and emulator runs: the label's Type at + 0xc8 (the label draw 0x244924 reads its
 * colour there), the player's state byte (the stop's wait 0xd33fc polls it). */
#include <stddef.h>
#include "cfcard.h"
#include "coverflow.h"
#include "uiart.h"
#include "uihooks.h"

void *memcpy(void *d, const void *s, size_t n);

#define USEC            FW_USEC_NOW
#define FIELD(p, off, type) (*(type *)((char *)(p) + (off)))
#define LIST_VTABLE     0x677290u       /* the browse lists' class (their event method at + 0x30: 0x6772c0) */
#define BROWSER_ROWS    0xc88u          /* the music browser (provider + 0x1c): the open list's rows */
#define BROWSER_COUNT   0xc90u
#define ITEM_TRACK      0x20u           /* a row's track, unless the row's byte + 0x1d has bit 0 */
#define PLAYER_STATE    0x1081e07eu     /* byte: Apple's player, 0 playing, 1 paused, 2 stopped, 5 stopping */
#define PLAYER_PLAYING  0
#define LABEL_TYPE      0xc8u           /* a label's Type: font (Str ID), size, colour, style, align */
#define FONT_PODIUM     24124           /* Str: "Podium Sans", if the row label has no Type */
#define TEXT_H          32              /* the text surface: 256 x 32 */
#define TEXT_BASE       22              /* its texts' baseline */
#define TEXT_MAX        160
#define ALBUM_BASE      20              /* card rows: the album's baseline, the artist's, a song's in its row */
#define ARTIST_BASE     37
#define ROW_BASE        16              /* Apple's song lists: caps in rows 5-16 of 24, on baseline 16 */
#define TICK_MS         20              /* the steps */
#define STEP_MAX_US     2000000u        /* songs Apple has not opened in this long: the step stops there */
#define PLAY_MAX_US     300000u         /* Apple has had the release this long and still shows the songs */
/* 0: Select on a song of the card opens Apple's songs of the album at that song (the user's next Select or Play
 * plays it); Play plays the middle album from its first song (Apple's own Play on its row). 1: Select or Play on
 * a song plays it at once, with one push of the card's own (songs_now; off, see above). */
#define CARD_PLAY       0

enum { NONE, OPENING, OPEN, CLOSING };                      /* the card */
enum { IDLE, TO_SONGS, TO_PLAY };                           /* the step */

struct type_record {                    /* a Type resource (splitpane.c) */
    int16_t font;
    uint16_t pad;
    uint32_t size;
    uint8_t rgba[4];
    uint8_t style, align, pad2[2];
};

static struct {
    int state, album;
    uint32_t t0;
    int32_t p0, at;                     /* progress at t0, and now: 0 the cover, CF_ONE the card */
    cf_pose from;                       /* the cover's place when the turn began */
    int last_y0, last_y1;               /* rows the turning face covered in the last frame */
    int dirty_y0, dirty_y1;             /* screen rows of the flat card to send again */
    uint16_t *tex, *saved;
    void **songs;                       /* the album's tracks in Apple's order */
    int count, sel, top, wheel, sel_slot;
    int slot_song[CARD_SLOTS];
} card;

static struct {
    uint32_t surface[45], gc[17];       /* 0xb4- and 0x44-byte objects */
    uint16_t *px;
    int stride;
    void *label;
    struct type_record row, small;
} text;

static struct {
    int state;
    int *albums;                        /* the Albums list under Cover Flow (the timer's owner) */
    int *songs;                         /* the list Apple shows on if it does not play */
    void *track;                        /* the song asked for */
    uint32_t t0;
} hand;

static uint32_t timer[10];              /* a firmware timer (0x28 bytes) on the Albums list */
static int *timer_owner;
static int pushing, swallowed = -1, play_push, play_held, select_armed;
static void *push_vtable[6];
static int push_event[FW_EVENT_WORDS], model[FW_EVENT_WORDS];

static void probe(uint32_t what, uint32_t a, uint32_t b, uint32_t c)
{
    cf_probe(what | (USEC >> 10) << 8, a, b, c);
}

static uint32_t heap_free(void)
{
    uint32_t *heap = FW_HEAP_OBJECT;
    return heap ? heap[0] : 0;
}

/* ---------- Apple's objects ---------- */

static int *focus(void)
{
    char *context = fw_ui_context();
    return context ? FIELD(context, FW_CONTEXT_FOCUS, int *) : 0;
}

static int visible(int *view)
{
    return view && (FIELD(view, FW_VIEW_FLAGS, int) & 0x1800) == 0x800;
}

static int is_list(int *view)
{
    return view && *(uint32_t *)view == LIST_VTABLE;
}

static int selected_row(int *list)
{
    char *selection = FIELD(list, FW_LIST_SELECTION, char *);
    return selection ? FIELD(selection, 0x14, int) : -1;
}

static void set_selection(int *list, int row)
{
    ((void (*)(int *, int))(*(void ***)list)[FW_LIST_SET_SELECTION / 4])(list, row);
}

static char *browser(void)
{
    char *provider = FW_PROVIDER;
    return provider ? FIELD(provider, FW_PROVIDER_LIBRARY, char *) : 0;
}

static char *database(void)
{
    char *b = browser(), *lib = b ? fw_lib_resolve(b) : 0;
    return lib ? FIELD(lib, FW_LIBRARY_DB, char *) : 0;
}

static char *item_track(char *item)
{
    return item && !(item[0x1d] & 1) ? FIELD(item, ITEM_TRACK, char *) : 0;
}

/* the row of a track in the open song list, -1 if none */
static int row_of_track(void *track)
{
    char *b = browser();
    int row, count = b ? FIELD(b, BROWSER_COUNT, int) : 0;
    for (row = 0; track && row < count; row++)
        if (item_track(FIELD(b, BROWSER_ROWS, char **)[row]) == track)
            return row;
    return -1;
}

/* the release of a key the UI handler counted (0x1d820c) */
static void released(void *ui)
{
    uint8_t *down = (uint8_t *)ui + FW_UI_KEYS_DOWN;
    if (*down)
        (*down)--;
}

/* ---------- text: Apple's renderer, black on white, in a surface of the card's own ---------- */

static int utf8(const uint16_t *in, int units, char *out, int max)
{
    int i, o = 0;
    for (i = 0; i < units; i++) {
        uint32_t c = in[i];
        if (c < 0x80 && o + 1 < max)
            out[o++] = (char)c;
        else if (c >= 0x80 && c < 0x800 && o + 2 < max) {
            out[o++] = (char)(0xc0 | c >> 6);
            out[o++] = (char)(0x80 | (c & 0x3f));
        } else if (c >= 0x800 && o + 3 < max) {
            out[o++] = (char)(0xe0 | c >> 12);
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3f));
            out[o++] = (char)(0x80 | (c & 0x3f));
        } else
            break;
    }
    out[o] = 0;
    return o;
}

static int title(void *track, char *out, int max)
{
    char *db = database(), *pool;
    const uint16_t *t = 0;
    int bytes = 0, index = FIELD(track, FW_TRACK_TITLE, int), n = 0;
    out[0] = 0;
    if (!db || index <= 0)
        return 0;
    pool = db + FW_DB_TITLE_POOL;
    fw_pool_lock(pool);
    if (fw_pool_text(pool, index, &t, &bytes) == 0 && t && bytes > 0)
        n = utf8(t, bytes / 2, out, max);
    fw_pool_unlock(pool);
    return n;
}

static void text_close(void)
{
    if (text.px) {
        fw_gc_free(text.gc);
        fw_surface_free(text.surface);
        text.px = 0;
    }
}

static int text_open(void)
{
    fw_rect r = { 0, 0, TEXT_H, CARD_SIDE };
    const struct type_record *t;
    text.label = cf_row_label();
    t = text.label ? FIELD(text.label, LABEL_TYPE, const struct type_record *) : 0;
    text.row = (struct type_record){ FONT_PODIUM, 0, 18, { 0, 0, 0, 0xff }, 1, 0, { 0, 0 } };
    if (t && t->size >= 10 && t->size <= 30)
        text.row = *t;
    text.small = text.row;
    text.small.size = text.row.size * 7 / 9;
    if (!text.label)
        text.label = cf_albums_list();
    if (text.px)
        return 1;
    fw_surface_make(text.surface, &r, FW_DISPLAY_FORMAT, 0, 0);
    if (!text.surface[FW_SURFACE_PIXELS / 4] || text.surface[FW_SURFACE_BITS / 4] != 16) {
        fw_surface_free(text.surface);
        return 0;
    }
    fw_gc_make(text.gc, text.surface);
    text.px = (uint16_t *)text.surface[FW_SURFACE_PIXELS / 4];
    text.stride = (int)text.surface[FW_SURFACE_ROW / 4] / 2;
    return 1;
}

static void text_clear(const struct type_record *type)
{
    uint8_t aligned;
    int r, x;
    for (r = 0; r < TEXT_H; r++)
        for (x = 0; x < CARD_SIDE; x++)
            text.px[r * text.stride + x] = 0xffff;
    fw_apply_type(text.label, type, text.gc, &aligned);
    fw_gc_set_mode(text.gc, 1);
}

/* The characters of s that fit `width` px in the text's font (*fits), and their width: Apple's own measure (its
 * plain text draw 0x210744 aligns and cuts its texts with it). */
static int text_width(const char *s, int width, int *fits)
{
    char *gc = (char *)text.gc;
    const char *p;
    int chars = 0, used = 0, n;
    for (p = s; *p; p++)
        chars += (*p & 0xc0) != 0x80;
    n = fw_text_fit(*(void **)(gc + 0x1c), s, chars, gc + 0x20, (uint8_t)gc[0x28], width, &used, 0);
    if (fits)
        *fits = n;
    return used;
}

/* s in columns [x0, x1) on the baseline, left (align 0) or right (2); a text too wide ends with an ellipsis */
static void text_put(const char *s, int x0, int x1, int align)
{
    static const char ellipsis[] = "\xe2\x80\xa6";
    static char fitted[TEXT_MAX + 4];
    int width = x1 - x0, n, k;
    if (width <= 0 || !*s)
        return;
    if (text_width(s, 0x7fff, 0) > width) {
        text_width(s, width - text_width(ellipsis, 0x7fff, 0), &n);
        for (k = 0; s[k] && k < TEXT_MAX; k++)          /* the byte after the n-th character */
            if ((s[k] & 0xc0) != 0x80 && n-- == 0)
                break;
        while (k > 0 && s[k - 1] == ' ')
            k--;
        memcpy(fitted, s, (size_t)k);
        memcpy(fitted + k, ellipsis, sizeof ellipsis);
        s = fitted;
    }
    fw_gc_move(text.gc, x0, TEXT_BASE);
    fw_gc_text(text.gc, s, width, align);
}

/* the text surface into card rows [y0, y1), its baseline on card row `base` */
static void text_to_card(int y0, int y1, int base, int copy, uint32_t rgb)
{
    int m0 = TEXT_BASE - (base - y0);
    card_text(card.tex, text.px, text.stride, 1, CARD_SIDE - 1, m0, m0 + (y1 - y0), y0, copy, rgb);
}

/* ---------- the card ---------- */

static void card_free(void)
{
    if (card.tex)
        ui_free(card.tex);
    if (card.saved)
        ui_free(card.saved);
    if (card.songs)
        ui_free(card.songs);
    card.tex = card.saved = 0;
    card.songs = 0;
    card.count = 0;
    text_close();
}

/* The album's tracks in Apple's order (cfcard.c card_sort). */
static int load_songs(int album)
{
    const uiart_album *al = uiart_album_at((unsigned)album);
    void *const *tracks = uiart_tracks();
    char *db = database(), *pool;
    card_key *k;
    int i, n;
    if (!al || !tracks || !db || !al->tracks)
        return 0;
    n = al->tracks;
    if (!(k = ui_alloc((uint32_t)n * sizeof *k)))
        return 0;
    pool = db + FW_DB_TITLE_POOL;
    fw_pool_lock(pool);
    for (i = 0; i < n; i++) {
        char *t = tracks[al->first + i];
        int bytes = 0, index = FIELD(t, FW_TRACK_TITLE, int);
        k[i].track = t;
        k[i].title = 0;
        k[i].units = 0;
        if (index > 0 && fw_pool_text(pool, index, &k[i].title, &bytes) == 0 && k[i].title && bytes > 0)
            k[i].units = bytes / 2;
        k[i].disc = FIELD(t, FW_TRACK_DISC, uint16_t);
        k[i].number = FIELD(t, FW_TRACK_NUMBER, uint16_t);
        k[i].index = i;                 /* uiart keeps them in the database's order */
    }
    card_sort(k, n);
    fw_pool_unlock(pool);
    card.songs = (void **)(void *)k;
    for (i = 0; i < n; i++)             /* in place: a pointer is smaller than a key */
        card.songs[i] = k[i].track;
    card.count = n;
    return 1;
}

/* song row `slot` of the card, plain, with the song it shows now */
static void draw_slot(int slot)
{
    char s[TEXT_MAX], len[16];
    int i = card.top + slot, y0 = CARD_LIST + slot * CARD_ROW, w;
    card_row_ground(card.tex, slot, 0);
    card.slot_song[slot] = i < card.count ? i : -1;
    if (i >= card.count)
        return;
    text_clear(&text.row);
    card_length_text(FIELD(card.songs[i], FW_TRACK_LENGTH_MS, uint32_t), len);
    w = text_width(len, 0x7fff, 0);
    text_put(len, CARD_TEXT_X0, CARD_TEXT_X1, 2);
    if (title(card.songs[i], s, sizeof s))
        text_put(s, CARD_TEXT_X0, CARD_TEXT_X1 - w - CARD_GAP, 0);
    text_to_card(y0, y0 + CARD_ROW, y0 + ROW_BASE, 1, 0);
}

static int slot_of(int song)
{
    int s = song - card.top;
    return s >= 0 && s < CARD_SLOTS ? s : -1;
}

static void dirty_slot(int slot)
{
    int y0 = CARD_Y + CARD_LIST + slot * CARD_ROW, y1 = y0 + CARD_ROW;
    if (y0 >= CF_H)
        return;
    if (card.dirty_y0 >= card.dirty_y1 || y0 < card.dirty_y0)
        card.dirty_y0 = y0;
    if (y1 > card.dirty_y1)
        card.dirty_y1 = y1 > CF_H ? CF_H : y1;
}

/* The card of the album, its first song highlighted; 0 without memory or songs. */
static int card_make(int album)
{
    char s[TEXT_MAX];
    uint32_t t0 = USEC;
    int i;
    card_free();
    card.tex = ui_alloc(CARD_SIDE * CARD_SIDE * 2);
    card.saved = ui_alloc(CARD_ROW * CARD_SIDE * 2);
    if (!card.tex || !card.saved || !load_songs(album) || !text_open()) {
        card_free();
        return 0;
    }
    card.album = album;
    card.sel = 0;
    card.top = card_scroll(card.sel, 0, card.count);
    card.wheel = 0;
    card_ground(card.tex);
    text_clear(&text.row);
    if (uiart_text((unsigned)album, 0, s, sizeof s) > 0)
        text_put(s, CARD_TEXT_X0, CARD_TEXT_X1, 0);
    text_to_card(1, ARTIST_BASE - 12, ALBUM_BASE, 0, 0xffffff);
    text_clear(&text.small);
    if (uiart_text((unsigned)album, 1, s, sizeof s) > 0)
        text_put(s, CARD_TEXT_X0, CARD_TEXT_X1, 0);
    text_to_card(ALBUM_BASE + 3, CARD_HEAD + 1, ARTIST_BASE, 0, CARD_ARTIST_RGB);
    for (i = 0; i < CARD_SLOTS; i++)
        draw_slot(i);
    card.sel_slot = slot_of(card.sel);
    card_select(card.tex, card.sel_slot, card.saved);
    probe(CF_PROBE_CARD, USEC - t0, (uint32_t)card.count, heap_free());
    return 1;
}

/* the highlight on song `sel`, the list scrolled as Apple's lists scroll */
static void move_to(int sel)
{
    uint32_t t0 = USEC;
    int top = card_scroll(sel, card.top, card.count), d = top - card.top, s, redrawn = 0;
    if (card.sel_slot >= 0) {
        card_unselect(card.tex, card.sel_slot, card.saved);
        dirty_slot(card.sel_slot);
    }
    if (d) {
        if (d > -(CARD_SLOTS - 1) && d < CARD_SLOTS - 1) {
            int was[CARD_SLOTS];
            card_shift(card.tex, d);
            for (s = 0; s < CARD_SLOTS; s++)
                was[s] = card.slot_song[s];
            for (s = 0; s < CARD_SLOTS; s++)
                card.slot_song[s] = s + d >= 0 && s + d < CARD_SLOTS ? was[s + d] : -1;
            if (d > 0)
                card.slot_song[CARD_SLOTS - 1 - d] = -1;    /* it came from the cut row */
        } else
            for (s = 0; s < CARD_SLOTS; s++)
                card.slot_song[s] = -1;
        card.top = top;
        for (s = 0; s < CARD_SLOTS; s++) {
            if (card.slot_song[s] != (card.top + s < card.count ? card.top + s : -1) || card.slot_song[s] < 0) {
                draw_slot(s);
                redrawn++;
            }
            dirty_slot(s);
        }
    }
    card.sel = sel;
    card.sel_slot = slot_of(sel);
    card_select(card.tex, card.sel_slot, card.saved);
    dirty_slot(card.sel_slot);
    probe(CF_PROBE_ROWS, USEC - t0, (uint32_t)(sel << 16 | top), (uint32_t)redrawn);
}

static void wheel(int ticks)
{
    int steps, sel;
    card.wheel += ticks;
    steps = card.wheel / CF_WHEEL_TICKS;
    card.wheel -= steps * CF_WHEEL_TICKS;
    sel = card.sel + steps;
    if (sel < 0)
        sel = 0;
    if (sel > card.count - 1)
        sel = card.count - 1;
    if (sel == card.sel)
        return;
    fw_ui_click();
    move_to(sel);
    cf_redraw();
}

static int32_t progress(uint32_t now)
{
    int32_t d = (int32_t)(((uint64_t)(now - card.t0) << 16) / CARD_FLIP_US), p;
    p = card.state == OPENING ? card.p0 + d : card.p0 - d;
    return p < 0 ? 0 : p > CF_ONE ? CF_ONE : p;
}

static void turn(int to)
{
    uint32_t now = USEC;
    card.p0 = card.state == NONE ? 0 : card.state == OPEN ? CF_ONE : progress(now);
    card.t0 = now;
    card.state = to;
    cf_redraw();
}

/* the turning face at progress `at`: its pose, its lift, and whether the card's back shows */
static int face(int32_t at, cf_pose *p, int32_t *lift)
{
    card_pose(&card.from, card_ease(at), p, lift);
    return p->yaw >= CF_QUARTER;
}

static int face_rows(int32_t at, int *y0, int *y1)
{
    cf_pose p;
    int32_t lift;
    if (face(at, &p, &lift))
        return cf_draw_quad(0, CF_TOP, CF_H, card.tex, CARD_SIDE, 0, CARD_SIDE, &p, lift, y0, y1);
    return cf_draw_quad(0, CF_TOP, CF_H, cf_texture(card.album), CF_TEX, CF_TEX / 2, CF_COL, &p, lift, y0, y1);
}

/* ---------- Cover Flow's card hooks (coverflow.h) ---------- */

void cf_card_frame(uint32_t now, cf_card_state *st)
{
    int y0 = 0, y1 = 0;
    if (card.state == NONE)
        return;
    st->hide_middle = 1;
    st->hide_caption = 1;
    if (card.state == OPEN) {
        if (card.dirty_y0 < card.dirty_y1) {
            st->y0 = card.dirty_y0;
            st->y1 = card.dirty_y1;
            st->only = 1;
        }
        card.dirty_y0 = card.dirty_y1 = 0;
        return;
    }
    card.at = progress(now);
    if (card.state == OPENING && card.at >= CF_ONE) {
        card.state = OPEN;
        y0 = CARD_Y;
        y1 = CF_H;
    } else if (card.state == CLOSING && card.at <= 0) {
        card.state = NONE;
        st->hide_middle = st->hide_caption = 0;
        card_free();
    } else {
        if (!face_rows(card.at, &y0, &y1))
            y0 = y1 = 0;
        st->busy = 1;
    }
    st->y0 = y0 < y1 ? y0 : card.last_y0;
    st->y1 = y0 < y1 ? y1 : card.last_y1;
    if (card.last_y0 < card.last_y1) {  /* where the face was: drawn again */
        if (card.last_y0 < st->y0 || st->y0 >= st->y1)
            st->y0 = card.last_y0;
        if (card.last_y1 > st->y1)
            st->y1 = card.last_y1;
    }
    card.last_y0 = y0;
    card.last_y1 = y1;
}

void cf_card_draw(uint16_t *fb, int y0, int y1)
{
    uint32_t t0 = USEC;
    cf_pose p;
    int32_t lift;
    if (card.state == OPEN)
        card_to_screen(card.tex, fb, y0, y1);
    else if (card.state == OPENING || card.state == CLOSING) {
        const uint16_t *cover;
        if (face(card.at, &p, &lift))
            cf_draw_quad(fb, y0, y1, card.tex, CARD_SIDE, 0, CARD_SIDE, &p, lift, 0, 0);
        else if ((cover = cf_texture(card.album)) != 0)
            cf_draw_quad(fb, y0, y1, cover, CF_TEX, CF_TEX / 2, CF_COL, &p, lift, 0, 0);
    } else
        return;
    probe(CF_PROBE_TURN, USEC - t0, (uint32_t)(y0 << 16 | y1), (uint32_t)(card.state << 24 | card.at));
}

void cf_card_closed(void)
{
    if (select_armed) {                 /* closed under a push of Select: its release is the card's */
        select_armed = 0;
        swallowed = FW_KEY_SELECT;
    }
    card.state = NONE;
    card.last_y0 = card.last_y1 = 0;
    card.dirty_y0 = card.dirty_y1 = 0;
    play_push = 0;
    card_free();
}

/* ---------- the album's songs and the play, through Apple's screens ---------- */

static void ev_keep(int *ev)
{
    (void)ev;                           /* the dispatcher deletes an event with its slot + 4 */
}

/* A whole push of `key` (down, then up), made of the model event, through Apple's dispatcher: Apple's UI handler
 * and the focused list take it as the user's. */
static void push(int key)
{
    int i;
    void **vt = *(void ***)model;
    for (i = 0; i < 6; i++)
        push_vtable[i] = vt[i];
    push_vtable[1] = (void *)ev_keep;
    for (i = 0; i < FW_EVENT_WORDS; i++)
        push_event[i] = model[i];
    push_event[0] = (int)push_vtable;
    push_event[4] = (int)(((uint32_t)model[4] & ~0xff0000u) | (uint32_t)key << 16);
    pushing = 1;
    push_event[1] = FW_EV_KEY_DOWN;
    fw_dispatch_event(push_event, 0);
    push_event[1] = FW_EV_KEY_UP;
    fw_dispatch_event(push_event, 0);
    pushing = 0;
}

static void arm(void)
{
    if (timer_owner != hand.albums) {
        if (timer_owner)
            fw_timer_stop(timer);
        fw_timer_make(hand.albums, timer, 0, 0);
        timer_owner = hand.albums;
    }
    fw_timer_stop(timer);
    fw_timer_set(timer, TICK_MS);
    fw_timer_start(timer);
}

static void finish(int ok)
{
    int was = hand.state;
    hand.state = IDLE;
    if (timer_owner)
        fw_timer_stop(timer);
    probe(CF_PROBE_PLAY, (uint32_t)(was << 24 | ok << 16), USEC - hand.t0, heap_free());
}

/* The step: the album's songs open (TO_SONGS: their row of the song is highlighted), or Apple has had the
 * release of a play (TO_PLAY: its Now Playing is up, or the songs stay). */
static void step(void)
{
    int *f = focus(), row;
    uint32_t now = USEC;
    if (hand.state == TO_SONGS) {
        if (is_list(f) && f != hand.albums && visible(f)) {
            row = row_of_track(hand.track);
            if (row >= 0 && row < FIELD(f, FW_LIST_ROWS, int) && selected_row(f) != row)
                set_selection(f, row);
            finish(row >= 0);
            return;
        }
        if (now - hand.t0 > STEP_MAX_US) {
            finish(0);                  /* the songs did not open: Apple's screen as it is */
            return;
        }
    } else if (hand.state == TO_PLAY) {
        if (f != hand.songs || now - hand.t0 > PLAY_MAX_US) {
            finish(f != hand.songs);    /* Apple played: its Now Playing (or it did not: the list stays) */
            return;
        }
    }
    arm();
}

static void start(int state, int *albums, void *track)
{
    hand.state = state;
    hand.albums = hand.songs = albums;
    hand.track = track;
    hand.t0 = USEC;
    arm();
}

/* Select on a song of the card (CARD_PLAY 0): Cover Flow then closes on the album's row and the push goes on to
 * the Albums list (coverflow.c), whose release Apple opens the album's songs at, as from its own list; the step
 * highlights the song's row in them. */
static void songs_at(int album, void *track)
{
    int *albums = cf_albums_list();
    if (albums && cf_album_row(album) >= 0)
        start(TO_SONGS, albums, track);
}

/* One push to the song (CARD_PLAY 1): the album's row (in Apple's order) gets a whole push of Select (made of
 * `ev`, the key event asking for it), within which Apple opens the album's songs; the song's row is highlighted,
 * and the user's own release, which Apple's UI handler gets next, plays it. Returns 1 so, 0 if Cover Flow
 * closed but the songs did not open as asked (Apple's screen as it is), -1 if nothing was done. */
static int songs_now(int album, void *track, const int *ev)
{
    int *albums = cf_albums_list(), row = cf_album_row(album), i, *f, n;
    if (!albums || row < 0)
        return -1;
    for (i = 0; i < FW_EVENT_WORDS; i++)
        model[i] = ev[i];
    hand.t0 = USEC;
    cf_close(1);                        /* Apple's Albums list on the LCD again */
    set_selection(albums, row);
    push(FW_KEY_SELECT);                /* Apple opens the album's songs at the release, and slides them in */
    f = focus();
    n = row_of_track(track);
    probe(CF_PROBE_PLAY, (uint32_t)(row << 16 | (n & 0xffff)), USEC - hand.t0, (uint32_t)f);
    if (!is_list(f) || f == albums || !visible(f) || n < 0 || n >= FIELD(f, FW_LIST_ROWS, int))
        return 0;
    if (selected_row(f) != n)
        set_selection(f, n);
    start(TO_PLAY, albums, track);
    hand.songs = f;
    return 1;
}

/* Play on a cover: Apple's Albums list gets the album's row, and Apple's UI handler the release, which plays the
 * album from its first song as from Apple's own list. Returns as songs_now(). */
static int play_album(int album)
{
    int *albums = cf_albums_list(), row = cf_album_row(album);
    if (!albums || row < 0)
        return -1;
    cf_close(1);                        /* Apple's Albums list on the LCD again */
    set_selection(albums, row);
    start(TO_PLAY, albums, 0);
    probe(CF_PROBE_PLAY, (uint32_t)(row << 16), 0, (uint32_t)albums);
    return 1;
}

/* ---------- the hooks' events ---------- */

int cf_card_event(int *ev, int type, int key)
{
    if (type == FW_EV_WHEEL) {
        if (card.state == OPEN)
            wheel(ev[3]);
        return card.state != NONE;
    }
    if (key == FW_KEY_PLAY)
        return 1;                       /* its release is the card's (cf_card_ui_event) */
    if (type != FW_EV_KEY_DOWN)
        return card.state != NONE;
    if (key == FW_KEY_SELECT) {
        if (card.state == NONE) {
            if (!card_make(cf_centre()))
                return 0;               /* no card: Apple's songs (fallback A) */
            card.from = cf_pose_now(card.album);
            card.last_y0 = card.last_y1 = 0;
            turn(OPENING);
        } else if (card.state == OPEN) {
            if (CARD_PLAY) {
                select_armed = 1;       /* its release plays (cf_card_ui_event) */
                return 1;
            }
            songs_at(card.album, card.songs[card.sel]);
            return 0;                   /* Cover Flow's Select: Apple's songs of the album */
        } else if (card.state == CLOSING)
            turn(OPENING);
        swallowed = FW_KEY_SELECT;
        return 1;
    }
    if (key == FW_KEY_MENU && card.state != NONE) {
        if (card.state != CLOSING)
            turn(CLOSING);
        swallowed = FW_KEY_MENU;
        return 1;
    }
    return card.state != NONE;
}

int cf_card_list_event(int *list, int *ev, int *ret)
{
    (void)list;
    if (pushing)
        return -1;
    if (ev[1] == FW_EV_TIMER && ev[2] == (int)timer) {
        *ret = 1;
        if (hand.state != IDLE)
            step();
        return 1;
    }
    return 0;
}

int cf_card_ui_event(void *ui, int *ev, int *ret)
{
    int type = ev[1], key, r;
    if (pushing)
        return -1;
    if (type < FW_EV_KEY_DOWN || type > FW_EV_KEY_UP)
        return 0;
    key = (int)FW_KEY_OF(ev);
    *ret = 1;
    if (select_armed && key == FW_KEY_SELECT && type != FW_EV_KEY_DOWN) {   /* Select on a song (CARD_PLAY) */
        if (type != FW_EV_KEY_UP)
            return 1;                   /* its repeats and hold */
        select_armed = 0;
        if (songs_now(card.album, card.songs[card.sel], ev) > 0)
            return 0;                   /* Apple's UI handler has the release: it plays the row */
        released(ui);
        return 1;
    }
    if (key == swallowed && type != FW_EV_KEY_DOWN) {   /* the rest of a push the card used */
        if (type == FW_EV_KEY_UP) {
            swallowed = -1;
            released(ui);
        }
        return 1;
    }
    if (key == FW_KEY_PLAY && cf_shown()) {
        if (type == FW_EV_KEY_DOWN) {
            /* while a song plays, Play is Apple's (it pauses), and Cover Flow stays */
            play_push = FIELD(PLAYER_STATE, 0, uint8_t) != PLAYER_PLAYING;
            play_held = 0;
        } else if (type == FW_EV_KEY_HOLD)
            play_held = 1;              /* held: Apple's (sleep) */
        else if (type == FW_EV_KEY_UP && play_push) {
            play_push = 0;
            if (!play_held) {
                if (CARD_PLAY && (card.state == OPENING || card.state == OPEN))
                    r = songs_now(card.album, card.songs[card.sel], ev);
                else
                    r = play_album(cf_centre());
                if (r > 0)
                    return 0;           /* Apple's UI handler has the release: it plays */
                released(ui);
                return 1;
            }
        }
    }
    return 0;
}
