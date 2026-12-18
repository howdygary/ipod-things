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

/* ---- the display (iPod5.5Firm cover-flow.md, "The screen") ---- */
void *fw_display_server(void);                                /* 0x1647c0: RAM 0x10882c3c */
int   fw_display_bind(void *server, int layer);               /* 0x164878 */
int   fw_display_flush(void *server, int layer);              /* 0x1650f8 */
void  fw_display_lock(void *mutex);                           /* 0xc9a84 (also the play list's lock) */
void  fw_display_unlock(void *mutex);                         /* 0xc9b58 */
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

/* ---- the music library (iPod5.5Firm cover-flow.md, song-info.md, album-artist.md) ---- */
#define FW_PROVIDER        (*(char **)0x1081da18u)            /* the main provider of the music screens */
#define FW_PROVIDER_LIBRARY 0x1cu
void *fw_lib_resolve(void *ref);                              /* 0x9bc6c */
int   fw_pool_copy(void *pool, int index, void *buf, int *len, int max);   /* 0x9eff8: UTF-16, index from 1 */
#define FW_LIBRARY_DB      0xcf8u
#define FW_LIBRARY_ALBUMS  0xc60u                             /* album pool indexes in Albums-list order */
#define FW_LIBRARY_ALBUM_COUNT 0xc6cu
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

#endif
