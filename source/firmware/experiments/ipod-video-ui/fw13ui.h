/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple iPod Video firmware 1.3 (package-13 OSOS, SHA-256 f7b7670b...): the user-interface entry points,
 * objects and offsets GaryOS's split main menu and Cover Flow use. Image offsets are addresses (RetailOS
 * runs the image at 0). recipe.mjs links each name to its address and checks every hooked word.
 *
 * Sources: iPod5.5Firm (TheFauxDreamer, GPL-2.0-or-later; see NOTICE) re/cover-flow.md, re/home-screen.md,
 * re/split-clock.md, re/play-next.md, re/song-info.md, re/album-artist.md, docs/patch-system.md and its
 * patches cover-flow 0.6.8, split-clock 1.5, album-art, album-artists and up-next. Its 1.3 image is this
 * package-13 OSOS plus 1,536 zero bytes, so its addresses are these. Each hooked word was checked against
 * package 13 (recipe.mjs). */
#ifndef FW13UI_H
#define FW13UI_H
#include <stdint.h>

#define FW_USEC_NOW    (*(volatile uint32_t *)0x60005010u)  /* microsecond timer */
#define FW_TAG_STR     0x53747220u                           /* 'Str ' */

typedef struct { int32_t top, left, bottom, right; } fw_rect;

/* ---- hooked entry points: Apple's originals, called by uihooks.c ---- */
int   fw_list_event(int *list, int *ev, void *a3, int a4);    /* 0x23b704, browse-list class slot +0x30 */
int   fw_ui_event(void *ui, int *ev);                         /* 0x1d81cc, the UI event handler */
int   fw_display_damage(void *unused, fw_rect *r, int zero);  /* 0x17ef98, the display's damage callback */
int   fw_menu_activate(void *list, int row);                  /* 0x23ca4c, menu-list slot (word 0x6776f8) */
void  fw_label_draw(void *view, const char *text, void *a3);  /* 0x244924, generic label draw */
int   fw_status_event(void *self, const int *ev);             /* 0x1d93c4, status object's event method */
int   fw_notify(void *self, unsigned type, int id);           /* 0x21f37c, provider notify (slot +0x54) */
int   fw_settings_get(void *self, unsigned op, unsigned key, void *out);    /* 0x190b00 */
int   fw_settings_set(void *self, unsigned op, unsigned key, void *value);  /* 0x1919d8 */
void  fw_lookup_continue(void);                               /* 0x21f258: the general lookup after its first word */
/* the provider of Extras > Games (object 0x10a1d408): its lookup ('VMax' of the list 0x6600 is the
 * row count) and its row data (a row's title for element 0x6604, as UTF-8) */
int   fw_games_lookup(void *provider, unsigned tag, unsigned id, void *out);                  /* 0x12e138 */
int   fw_games_row(void *provider, void *a1, unsigned element, int row, const char **out);    /* 0x12e8b4 */
int   fw_games_busy(void *provider);                          /* 0x12d890: a built-in game runs (+0xd4) */
void  fw_task_sleep(int ms);                                  /* 0x11c9fc: the current task sleeps */

/* ---- the display (iPod5.5Firm cover-flow.md, "The screen") ---- */
void *fw_display_server(void);                                /* 0x1647c0: RAM 0x10882c3c */
int   fw_display_bind(void *server, int layer);               /* 0x164878 */
int   fw_display_flush(void *server, int layer);              /* 0x1650f8 */
void  fw_display_lock(void *mutex);                           /* 0xc9a84 (also the play list's lock) */
void  fw_display_unlock(void *mutex);                         /* 0xc9b58 */
void  fw_display_end(void *arg, int zero);                    /* 0xc3004: the end-of-drawing callback, flushes */
#define FW_LAYER_INDEX     (*(volatile int *)0x1081e0d4u)
#define FW_SERVER_LAYERS   0x110u                             /* layer N = server + 0x110 + N * 0x90 */
#define FW_LAYER_SIZE      0x90u
#define FW_LAYER_FB        4u                                 /* the CPU framebuffer, RGB565 320 x 240 */
#define FW_SERVER_LOCK     0x6c8u
#define FW_SERVER_DIRTY    0x6beu                             /* byte: 1 = send the dirty rows */
#define FW_SERVER_TOP      0x6c0u                             /* u16 first dirty row */
#define FW_SERVER_BOTTOM   0x6c2u                             /* u16 end of the dirty rows */
#define FW_SERVER_BOUND    0x6c4u                             /* the layer being presented, 0 when none */

/* ---- views, events, timers ---- */
void  fw_view_invalidate(void *view);                         /* 0x21ac04: draws the top view again */
void *fw_ui_context(void);                                    /* 0x101800: +0x28 focus, +0x2c filters */
void  fw_ui_click(void);                                      /* 0xa69dc: the click of the lists (Clicker setting) */
int   fw_dispatch_event(int *ev, void *target);               /* 0x13d524 */
void  fw_ui_activity(void *ui, int button);                   /* 0x1d813c */
void  fw_timer_make(void *owner, void *timer, int a, int b);  /* 0x13d7c8: a 0x28-byte timer, +0x20 owner */
void  fw_timer_stop(void *timer);                             /* 0x151c98 */
void  fw_timer_set(void *timer, int ms);                      /* 0x151c24: the period */
void  fw_timer_start(void *timer);                            /* 0x151694: once */
void  fw_view_bounds(void *view, fw_rect *r);                 /* 0x255ac4 */
void  fw_gc_prepare(void *view, void *gc);                    /* 0x21a27c: origin and clip for a view */
void  fw_gc_set_mode(void *gc, int mode);                     /* 0x210290 */
void  fw_gc_set_color(void *gc, const uint8_t rgba[4]);       /* 0x2106e4 */
void  fw_gc_fill_rect(void *gc, fw_rect *r);                  /* 0x211a00 */
#define FW_VIEW_FLAGS      0x20u                              /* (flags & 0x1800) == 0x800: visible */
#define FW_VIEW_PARENT     0x10u
#define FW_VIEW_ELEMENT_ID 0x1cu                              /* u16: the layout element */
#define FW_VIEW_RECT       0x58u                              /* top, left, bottom, right in the parent */
#define FW_VIEW_GC         0x74u
#define FW_VIEW_CHILD_COUNT 0x7cu
#define FW_VIEW_CHILDREN   0x80u
#define FW_EV_KEY_DOWN     4
#define FW_EV_KEY_REPEAT   5
#define FW_EV_KEY_HOLD     6                                  /* 0.5 s after the push */
#define FW_EV_KEY_UP       7
#define FW_EV_TIMER        9                                  /* word 2: the timer */
#define FW_EV_WHEEL        0xf                                /* word 3: ticks since the last event (+/-) */
#define FW_KEY_OF(ev)      (((uint32_t)(ev)[4] >> 16) & 0xffu)
#define FW_KEY_PLAY        0x10
#define FW_KEY_MENU        0x6e
#define FW_KEY_SELECT      0x6f

/* ---- memory: the general allocator iPod5.5Firm's UI patches use (heap object at *0x1081da00:
 *      +0 free bytes, +4 used bytes). Not GaryOS's fw_malloc (0x7a794, a context heap). ---- */
void *ui_alloc(uint32_t n);                                   /* 0x25a974 */
void  ui_free(void *p);                                       /* 0x25a8e4 */
#define FW_HEAP_OBJECT     (*(uint32_t **)0x1081da00u)

/* ---- resources: View 24430 (the main menu) and its table entry {offset, size} from the data base 0x3385f4 ---- */
#define FW_VIEW_MAIN_MENU_ENTRY        0x337428u
#define FW_VIEW_MAIN_MENU_STOCK_OFFSET 0x1a41c4u
#define FW_VIEW_MAIN_MENU_STOCK_SIZE   0xd0u

/* ---- the music library (iPod5.5Firm cover-flow.md, song-info.md, album-artist.md) ---- */
#define FW_PROVIDER        (*(char **)0x1081da18u)            /* the main provider of the music screens */
#define FW_PROVIDER_LIBRARY 0x1cu
void *fw_lib_resolve(void *ref);                              /* 0x9bc6c */
int   fw_pool_copy(void *pool, int index, void *buf, int *len, int max);   /* 0x9eff8: UTF-16, index from 1 */
#define FW_LIBRARY_DB      0xcf8u
#define FW_LIBRARY_ALBUMS  0xc60u                             /* album pool indexes in Albums-list order */
#define FW_LIBRARY_ALBUM_COUNT 0xc6cu
/* Apple's photo library, which the library loader 0xb4a64 loads from Photos\Photo Database at the start
 * (0xa2458, kind 0, at 0xb4b38), or 0 without one (the same name and value as GaryOS's photo sync in
 * ipod-video-sync/fw13.h; see its PHOTOS.md). */
#ifndef FW_LIB_PHOTO
#define FW_LIB_PHOTO       0xd0cu
#endif
#define FW_DB_TRACK_COUNT  0x1cu
#define FW_DB_TRACKS       0x20u                              /* first track; track + 4 the next */
#define FW_DB_TITLE_POOL   0xb4u
#define FW_DB_ARTIST_POOL  0xe0u
#define FW_DB_ALBUM_POOL   0x138u
#define FW_TRACK_NEXT      4u
#define FW_TRACK_TITLE     0x28u                              /* pool indexes */
#define FW_TRACK_ARTIST    0x2cu
#define FW_TRACK_ALBUM     0x34u
#define FW_TRACK_LENGTH_MS 0x58u
#define FW_TRACK_NUMBER    0x80u                              /* u16 */
#define FW_TRACK_DISC      0x84u                              /* u16 */
#define FW_TRACK_DBID_UI   0x108u                             /* 64-bit */

/* ---- the split main menu's pane (splitpane.c): this experiment's disassembly and emulator probes, and
 *      iPod5.5Firm split-clock 1.5 (work surfaces, the language manager, the time) ---- */
#define FW_DISPLAY_FORMAT  (*(volatile uint16_t *)0x1088362eu) /* display info 0x10883614 + 0x1a: 0x565, RGB565 */
#define FW_SURFACE_PIXELS  4u                                 /* a work surface (0xb4 bytes): its pixels, in rows */
#define FW_SURFACE_ROW     8u                                 /* bytes from one row to the next */
#define FW_SURFACE_BITS    0xcu                               /* bits of a pixel */
#define FW_SURFACE_RECT    0x98u                              /* top, left, bottom, right */
#define FW_LIST_SELECTION  0xa4u                              /* a list: an object whose +0x14 is the highlighted row */
#define FW_LIST_MENU       0x144u                             /* a menu list: its menu data (fw_menu_item_at) */
#define FW_MENU_ITEM_RECORD 0x10u                             /* an item: its Menu record; record + 0x14 the label (i16) */
#define FW_TAG_DRAW        0x44726177u                        /* 'Draw': the main provider gives 0x63c7 as the song's cover surface */
void *fw_menu_item_at(void *menu_data, int row);              /* 0x2183ec */
void  fw_surface_make(void *surface, const fw_rect *r, unsigned format, int a, int b); /* 0x13b91c: pixels from the heap */
void  fw_surface_free(void *surface);                         /* 0x13ba74: frees the pixels, not the object */
void  fw_gc_make(void *gc, void *surface);                    /* 0x211ac8: a 0x44-byte gc on a surface */
void  fw_gc_free(void *gc);                                   /* 0x211c04 */
void  fw_gc_blit(void *gc, void *from_gc, const fw_rect *from, const fw_rect *to); /* 0x210114: 1:1; copies in mode 0 */
void  fw_apply_type(void *label, const void *type, void *gc, uint8_t *align); /* 0x21a168: a Type's font, size, colour */
void  fw_gc_move(void *gc, int x, int baseline);              /* 0x211754: the pen */
void  fw_gc_text(void *gc, const char *utf8, int width, int align); /* 0x21093c: align 0 left, 1 centre, 2 right */
/* 0xe1d38: how many characters of utf8 (its first `chars`) fit `width` px in a gc's font, and (*used) their
 * width; the plain text draw 0x210744 calls it with the gc's font (gc + 0x1c), gc + 0x20 and its byte + 0x28 */
int   fw_text_fit(void *font, const char *utf8, int chars, void *state, int flags, int width, int *used, int zero);
int   fw_gc_ascent(void *gc);                                 /* 0x2551ec */
int   fw_gc_descent(void *gc);                                /* 0x255220 */
void  fw_current_time(void *calendar);                        /* 0xd252c: +0 s, +1 min, +2 h, +3 day, +4 month, +6 year */
void *fw_str_table(void);                                     /* 0x21f3b8: the language manager; slot +0x7c formats */
int   fw_play_state(void *library);                           /* 0x9ba00: 0 none, 1 playing, 2 paused */
int   fw_volume_kb(int volume);                               /* 0xdaf64: the disk's capacity (About's) */
int   fw_volume_free_kb(int volume);                          /* 0xd3ee0: its free space (About's) */

/* ---- Cover Flow (coverflow.c, uiart.c): iPod5.5Firm re/cover-flow.md and cover_flow.c 0.6.8, and this
 *      experiment's disassembly of a string pool's lock (0xa71d8: + 0x24 counts), unlock (0xb9ef4) and view
 *      (0x9efe0, which refuses an unlocked pool) ---- */
#define FW_ALBUMS_LIST_ID  0x6382u                            /* the Albums screen's list (element ID) */
#define FW_ALBUM_CELL_ID   0x6421u                            /* the album label of its row template */
#define FW_LIST_CELL       0xa8u                              /* a list: its row template (a view) */
#define FW_LIST_ROWS       0xb8u                              /* a list: its row count */
#define FW_LIST_TIMER      0xccu                              /* a list: its 0x28-byte timer (the row's blink) */
#define FW_LIST_SET_SELECTION 0x138u                          /* browse-list vtable slot (list, row): 0x23a04c */
#define FW_CONTEXT_FOCUS   0x28u                              /* fw_ui_context() + 0x28: the focused object */
#define FW_UI_KEYS_DOWN    0x44u                              /* byte of the UI handler's object: keys down */
#define FW_LABEL_STATE     0x1b8u                             /* a label: a byte the label draw writes */
#define FW_LAYER_SURFACE   0xcu                               /* a layer: its BCM surface (+ 0x10: the stride) */
#define FW_LAYER_COUNT     11
#define FW_EVENT_WORDS     5                                  /* an event: vtable, type, three words */
int   fw_pool_text(void *pool, int index, const uint16_t **text, int *bytes); /* 0x9efe0: bytes of UTF-16 */
int   fw_pool_lock(void *pool);                               /* 0xa71d8 */
int   fw_pool_unlock(void *pool);                             /* 0xb9ef4 */

#endif
