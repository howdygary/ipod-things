/* SPDX-License-Identifier: GPL-3.0-only */
/* GaryOS games (README.md): the row "2048" at the end of Extras > Games, and the game it opens over
 * the Games list, the way Cover Flow opens over the Albums list (iPod5.5Firm, GPL-2.0-or-later; see
 * NOTICE): the game draws whole frames into the UI layer's framebuffer and sends them (bind, dirty
 * rows, flush), the firmware's own drawing stays off the LCD meanwhile, and on the way out the
 * firmware draws its screen again.
 *
 * Entries from the UI dispatcher (../ipod-video-ui/uihooks.c, which owns every hooked word):
 *  - games_after_lookup: the Games screen's provider (object 0x10a1d408, lookup 0x12e138 at its
 *    vtable word 0x666544) gives the list's row count as 'VMax' of element 0x6600; one row more.
 *  - games_try_row: the provider's row data (0x12e8b4, word 0x66655c) gives a row's title for
 *    element 0x6604; the title of that last row.
 *  - games_try_list_event (browse lists, 0x6772c0): Select on that row opens 2048; while it shows,
 *    the wheel moves through its dialogs.
 *  - games_try_ui_event (the UI handler 0x1d81cc, 0x6701f0): while 2048 shows, every key is the
 *    game's and the firmware sees none of them, so Play/Pause, Previous and Next leave the music
 *    alone; the backlight and the idle timer are kept as for any key.
 *  - games_try_damage (0x17ef8c): while 2048 shows, the firmware's drawing is not sent; when the
 *    firmware puts up another screen, 2048 closes and the screen shows.
 *  - games_busy (the script's binding of 0x12d890, word 0x4fd670): while 2048 shows, the script sees a
 *    built-in game running, as during Brick, and does not open Now Playing after 10 s without input.
 * The board and the best score are kept in iPod_Control\GaryOS\2048.sav (g2048.h, "save record"). */
#include <stddef.h>
#include <stdint.h>
#include "fw13.h"
#include "uihooks.h"
#include "g2048.h"

void *memset(void *d, int c, size_t n);

#define GAMES_LIST      0x6600u         /* element ID of the Games list (a browse list, class 0x677290) */
#define GAMES_TITLE     0x6604u         /* element ID of a row's title in it */
#define GAMES_ROWS      1               /* the rows GaryOS adds: 2048 */
#define TAG_VMAX        0x564d6178u     /* 'VMax' */
#define KEY_PREV        0x59
#define KEY_NEXT        0x5a
#define EV_WHEEL_MENU   0x10            /* wheel events of the menus, never the game's */
#define EV_WHEEL_OTHER  0x1c
#define LIST_SELECTION  0xa4u           /* an object whose word at +0x14 is the selected row */
#define UI_KEYS_DOWN    0x44u           /* byte: keys down, as the UI handler counts them (0x1d820c) */
#define CONTEXT_FOCUS   0x28u           /* the focused view in the UI context (0x101800) */
#define LAYER_SURFACE   0x0cu           /* the layer's BCM surface; its stride at +0x10 */
#define WHEEL_STEP      4               /* wheel ticks for one row of a dialog, as Apple's lists move */
#define STEP_MS         30              /* each step of a move stays this long on the screen */
#define SAVE_DIR        "iPod_Control\\GaryOS"
#define SAVE_PATH       "iPod_Control\\GaryOS\\2048.sav"

/* For the emulator lab (the address is in the build's symbols): what happened and how long it took. */
struct games_diag {
    uint32_t magic;                     /* 'G48D' */
    int32_t vmax;                       /* the Games list's rows as the firmware counted them, -1 before */
    uint32_t titles, opens, closes, autocloses, keys, last_key, moves, frames, ignored;
    uint32_t draw_us, draw_us_max, present_us, present_us_max, move_us, move_us_max;
    int32_t read_rc, write_rc, loaded, saves;
    uint32_t wheels;                    /* wheel events while 2048 shows */
    int32_t wheel_sum;                  /* and their ticks */
    uint32_t keys_down;                 /* the firmware's count of keys down (UI + 0x44) at the last key event */
};
struct games_diag games_diag = { .magic = 0x44383447u, .vmax = -1, .read_rc = 1, .write_rc = 1 };

static struct g2048 game;
static int known;                       /* the save file was read (once a start) */
static int shown;                       /* 2048 shows */
static int *games_list;                 /* the list it shows over */
static int apple_rows = -1;             /* the firmware's own rows of the Games list */
/* Keys by code (0-0x78): pushed with the firmware counting them (UI + 0x44), and those whose next
 * events up to the release are the game's, whether it still shows or not. */
static uint32_t counted[4], ours[4];
static int wheel_ticks;

/* ---- the screen ---- */
static uint16_t *framebuffer(void)
{
    uint8_t *server = fw_display_server(), *layer, *surface;
    int index = FW_LAYER_INDEX;
    if (!server || index < 0 || index >= 11)
        return 0;
    layer = server + FW_SERVER_LAYERS + index * FW_LAYER_SIZE;
    surface = *(uint8_t **)(layer + LAYER_SURFACE);
    if (layer[0] != 1 || !surface || *(int32_t *)(surface + 0x10) != G2048_W * 2)
        return 0;
    return *(uint16_t **)(layer + FW_LAYER_FB);
}

static uint32_t since(uint32_t t0, uint32_t *last, uint32_t *max)
{
    uint32_t us = FW_USEC_NOW - t0;
    *last = us;
    if (us > *max)
        *max = us;
    return us;
}

/* The steps of the firmware's full update 0x169718. Not the damage function 0x17ef98: once its flag
 * is set, it binds the layer again and waits for this very update. */
static void present(void)
{
    uint8_t *server = fw_display_server();
    fw_display_bind(server, FW_LAYER_INDEX);            /* waits for the end of the last update */
    fw_display_lock(server + FW_SERVER_LOCK);
    server[FW_SERVER_DIRTY] = 1;
    *(uint16_t *)(server + FW_SERVER_TOP) = 0;
    *(uint16_t *)(server + FW_SERVER_BOTTOM) = G2048_H;
    fw_display_unlock(server + FW_SERVER_LOCK);
    fw_display_flush(server, FW_LAYER_INDEX);
}

static void show(void)
{
    uint16_t *fb = framebuffer();
    uint32_t t0 = FW_USEC_NOW, t1;
    if (!fb)
        return;
    g2048_draw(&game, fb);
    since(t0, &games_diag.draw_us, &games_diag.draw_us_max);
    t1 = FW_USEC_NOW;
    present();
    since(t1, &games_diag.present_us, &games_diag.present_us_max);
    games_diag.frames++;
}

/* A step of a move: shown, and left on the screen for a moment (the UI task sleeps meanwhile). */
static void step_frame(void *ctx)
{
    uint32_t t0 = FW_USEC_NOW, ms;
    (void)ctx;
    show();
    ms = (FW_USEC_NOW - t0) / 1000u;
    if (ms < STEP_MS)
        fw_task_sleep((int)(STEP_MS - ms));
}

/* ---- the save file, through the firmware's C file layer (fw13.h) ---- */
typedef int (*vol1_fn)(void *, void *);

static void make_dir(const char *path)
{
    uint32_t lk[8], s[2];
    void **vol;
    fw_str_init(s, path);
    fw_vol_lock(lk, 0);
    vol = fw_vol_get(lk, 1);
    ((vol1_fn)((void **)*vol)[FW_VOL_MKDIR / 4u])(vol, s);   /* fails harmlessly when it exists */
    fw_vol_unlock(lk);
    fw_str_destroy(s);
}

/* A path record: a zero word, then the path (fw13.h). */
static void record(uint32_t rec[0x108 / 4], const char *path)
{
    char *p = (char *)rec + 4;
    memset(rec, 0, 0x108);
    while (*path)
        *p++ = *path++;
}

static int save_read(uint8_t *buf)
{
    uint32_t rec[0x108 / 4], fh[0x30 / 4], len = G2048_SAVE_BYTES;
    int rc;
    record(rec, SAVE_PATH);
    memset(fh, 0, sizeof fh);
    if ((rc = fw_file_open(rec, fh, 0, FW_TYPE_DATA)))
        return rc;
    rc = fw_file_read(fh, &len, buf);
    fw_file_close(fh);
    return rc ? rc : len == G2048_SAVE_BYTES ? 0 : -39;
}

/* Rewritten in place once it exists, so a save never allocates on the drive. */
static int save_write(const uint8_t *buf)
{
    uint32_t rec[0x108 / 4], fh[0x30 / 4], len = G2048_SAVE_BYTES;
    int rc, ref = -1;
    record(rec, SAVE_PATH);
    memset(fh, 0, sizeof fh);
    if (fw_file_open_rw(rec, fh, 0x8000, FW_TYPE_DATA)) {    /* the first save: folder and file */
        make_dir(SAVE_DIR);
        record(rec, SAVE_PATH);
        if ((rc = fw_file_create(rec, FW_TYPE_DATA, 2, &ref)))
            return rc;
        fw_ref_close(ref);
        record(rec, SAVE_PATH);
        memset(fh, 0, sizeof fh);
        if ((rc = fw_file_open_rw(rec, fh, 0x8000, FW_TYPE_DATA)))
            return rc;
    }
    rc = fw_file_write(fh, &len, buf);
    fw_file_close(fh);
    return rc ? rc : len == G2048_SAVE_BYTES ? 0 : -1;
}

static void save(void)
{
    uint8_t buf[G2048_SAVE_BYTES];
    g2048_save(&game, buf);
    games_diag.write_rc = save_write(buf);
    games_diag.saves++;
}

/* ---- open and close ---- */
static int has(const uint32_t *set, int key) { return (set[(key >> 5) & 3] >> (key & 31)) & 1u; }
static void put(uint32_t *set, int key) { set[(key >> 5) & 3] |= 1u << (key & 31); }
static void drop(uint32_t *set, int key) { set[(key >> 5) & 3] &= ~(1u << (key & 31)); }

static int is_games_list(int *list)
{
    return *(uint16_t *)((uint8_t *)list + FW_VIEW_ELEMENT_ID) == GAMES_LIST &&
           (list[FW_VIEW_FLAGS / 4] & 0x1800) == 0x800;
}

static int selected_row(int *list)
{
    uint8_t *sel = *(uint8_t **)((uint8_t *)list + LIST_SELECTION);
    return sel ? *(int32_t *)(sel + 0x14) : -1;
}

static int open_game(int *list)
{
    if (!framebuffer())
        return 0;
    g2048_seed(FW_USEC_NOW ^ (uint32_t)games_diag.opens << 16 ^ 0x20480000u);
    if (!known) {                                       /* the first open since the start */
        uint8_t buf[G2048_SAVE_BYTES];
        known = 1;
        games_diag.read_rc = save_read(buf);
        games_diag.loaded = games_diag.read_rc ? 0 : g2048_load(&game, buf);
        if (games_diag.loaded != 2)
            g2048_new(&game);
    }
    if (game.screen != G2048_OVER)                      /* back to the board, not to a dialog */
        game.screen = G2048_PLAYING;
    games_list = list;
    shown = 1;
    wheel_ticks = 0;
    games_diag.opens++;
    show();
    return 1;
}

/* The firmware draws its screen again: the top view of the list, and everything in it. */
static void close_game(int keep)
{
    int *view = games_list;
    if (!shown)
        return;
    shown = 0;
    games_diag.closes++;
    if (keep)
        save();
    if (!view)
        return;
    while (*(int **)((uint8_t *)view + FW_VIEW_PARENT))
        view = *(int **)((uint8_t *)view + FW_VIEW_PARENT);
    fw_view_invalidate(view);
}

static void input(enum g2048_input in)
{
    uint32_t t0 = FW_USEC_NOW;
    int on_board = game.screen == G2048_PLAYING;
    unsigned r = g2048_input(&game, in, step_frame, 0);
    if (r & G2048_CLOSE) {
        close_game((r & G2048_SAVE) != 0);
        return;
    }
    if (r & G2048_DRAW)
        show();
    if (r & G2048_SAVE)                                 /* the end of a game, or 2048: after the frame */
        save();
    if (on_board && in <= G2048_NEXT && (r & G2048_DRAW)) {
        games_diag.moves++;
        since(t0, &games_diag.move_us, &games_diag.move_us_max);
    }
}

static int key_input(int key)
{
    switch (key) {
    case FW_KEY_MENU: return G2048_MENU;
    case FW_KEY_PLAY: return G2048_PLAY;
    case KEY_PREV: return G2048_PREV;
    case KEY_NEXT: return G2048_NEXT;
    case FW_KEY_SELECT: return G2048_SELECT;
    default: return -1;
    }
}

static void wheel(int ticks)
{
    if (!ticks) {                                       /* the end of a movement */
        wheel_ticks = 0;
        return;
    }
    if ((ticks > 0) != (wheel_ticks > 0))
        wheel_ticks = 0;
    wheel_ticks += ticks;
    while (shown && wheel_ticks >= WHEEL_STEP) {
        wheel_ticks -= WHEEL_STEP;
        input(G2048_WHEEL_ON);
    }
    while (shown && wheel_ticks <= -WHEEL_STEP) {
        wheel_ticks += WHEEL_STEP;
        input(G2048_WHEEL_BACK);
    }
}

/* ---- the dispatcher's entries (uihooks.h) ---- */
void games_after_lookup(void *provider, unsigned tag, unsigned id, void *out, int ret)
{
    (void)provider;
    if (!ret || tag != TAG_VMAX || id != GAMES_LIST || !out)
        return;
    apple_rows = *(int32_t *)out;
    games_diag.vmax = apple_rows;
    *(int32_t *)out = apple_rows + GAMES_ROWS;
}

int games_try_row(void *provider, void *a1, unsigned element, int row, const char **out, int *ret)
{
    (void)provider;
    (void)a1;
    if (element != GAMES_TITLE || apple_rows < 0 || row != apple_rows)
        return 0;
    if (out)
        *out = "2048";
    games_diag.titles++;
    *ret = 1;
    return 1;
}

int games_busy(void)
{
    return shown;
}

int games_try_list_event(int *list, int *ev, void *a3, int a4, int *ret)
{
    int type = ev[1];
    (void)a3;
    (void)a4;
    if (shown) {
        if (list != games_list)
            return 0;
        if (type == FW_EV_WHEEL) {
            games_diag.wheels++;
            games_diag.wheel_sum += ev[3];
            wheel(ev[3]);
        }
        else if ((type < FW_EV_KEY_DOWN || type > FW_EV_KEY_UP) && type != EV_WHEEL_MENU && type != EV_WHEEL_OTHER)
            return 0;                                   /* the list's timers and the rest stay its own */
        *ret = 1;
        return 1;
    }
    /* Select on the row GaryOS added: never the firmware's (its provider has no such entry), even
       if the game cannot show; the rest of this push is the game's too */
    if (type == FW_EV_KEY_DOWN && (int)FW_KEY_OF(ev) == FW_KEY_SELECT && apple_rows >= 0 &&
        is_games_list(list) && selected_row(list) == apple_rows) {
        open_game(list);
        put(ours, FW_KEY_SELECT);
        *ret = 1;
        return 1;
    }
    return 0;
}

int games_try_ui_event(void *ui, int *ev, int *ret)
{
    int type = ev[1], key;
    if (type < FW_EV_KEY_DOWN || type > FW_EV_KEY_UP)
        return 0;                                       /* the wheel goes on to the list */
    key = (int)FW_KEY_OF(ev);
    games_diag.keys_down = ((uint8_t *)ui)[UI_KEYS_DOWN];
    if (type == FW_EV_KEY_DOWN && !shown) {             /* the firmware's: it counts the push */
        put(counted, key);
        return 0;
    }
    if (type != FW_EV_KEY_DOWN && !shown && !has(ours, key)) {
        if (type == FW_EV_KEY_UP)
            drop(counted, key);
        return 0;
    }
    /* the game's: while it shows every event, and after it the rest of a push it took */
    if (type == FW_EV_KEY_DOWN) {
        int in = key_input(key);
        put(ours, key);
        fw_ui_activity(ui, 0);                          /* the backlight and the idle timer */
        games_diag.keys++;
        games_diag.last_key = (uint32_t)key;
        if (in >= 0)
            input((enum g2048_input)in);
    } else if (type == FW_EV_KEY_UP) {
        uint8_t *down = (uint8_t *)ui + UI_KEYS_DOWN;
        if (has(counted, key) && *down)                 /* pushed before the game showed: as 0x1d820c */
            (*down)--;
        drop(counted, key);
        drop(ours, key);
    }
    *ret = 1;
    return 1;
}

int games_try_damage(void *unused, fw_rect *r, int zero, int *ret)
{
    uint8_t *context;
    (void)unused;
    (void)r;
    (void)zero;
    if (!shown)
        return 0;
    context = fw_ui_context();
    if (is_games_list(games_list) && context && *(int **)(context + CONTEXT_FOCUS) == games_list) {
        games_diag.ignored++;
        *ret = 1;
        return 1;                                       /* 2048 shows: the firmware's drawing stays off the LCD */
    }
    games_diag.autocloses++;
    close_game(0);                                      /* another screen: it shows, the board stays in RAM */
    return 0;
}
