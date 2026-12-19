/* SPDX-License-Identifier: GPL-3.0-only */
/* The hooks GaryOS's UI features share, and what each feature module may implement. uihooks.c owns every
 * hooked word and calls the modules in a fixed order; uiweak.c gives each module function a weak default
 * that leaves the event to Apple, so a feature that is not built changes nothing and no module edits
 * another's file. A "try" function returns nonzero when it took the call (and sets *ret / *out). Each module
 * has its own prefix, so two modules can serve the same hook. */
#ifndef UIHOOKS_H
#define UIHOOKS_H
#include <stdint.h>
#include "fw13ui.h"

/* Apple's general lookup (0x21f254) with its first instruction run here: the call every hook passes on. */
void *ui_lookup_original(void *start, unsigned type, int id);

/* ---- Cover Flow (coverflow.c, coverflow_card.c) ---- */
int cf_try_list_event(int *list, int *ev, void *a3, int a4, int *ret);   /* browse lists (0x6772c0) */
int cf_try_ui_event(void *ui, int *ev, int *ret);                       /* UI event handler (0x6701f0) */
int cf_try_damage(void *unused, fw_rect *r, int zero, int *ret);        /* display damage (0x17ef98) */

/* Cover Flow opens over the Albums list as soon as it shows; Menu then leaves both (Music > Cover Flow). */
void cf_open_from_menu(void);

/* ---- Music > Cover Flow and Settings > Split Menu (uientry.c) ---- */
extern int ui_split_menu_on;     /* Settings > Split Menu, from the first View lookup on: 0 = Apple's main menu */
int entry_try_lookup(void *start, unsigned type, int id, void **out);   /* the two labels */
int entry_try_menu_activate(void *list, int row, int *ret);             /* menu lists (0x6776f8) */
int entry_try_settings_get(void *self, unsigned op, unsigned key, void *out, int *ret);
int entry_try_settings_set(void *self, unsigned op, unsigned key, void *value, int *ret);

/* ---- the title bar beside the full-height pane (titlebar.c) ---- */
int title_try_lookup(void *start, unsigned type, int id, void **out);
int title_try_label_draw(void *view, const char *text, void *a3);      /* 1: drawn, skip Apple's */
int title_try_damage(void *unused, fw_rect *r, int zero, int *ret);
void title_before_flush(void);                                          /* before Apple's end of drawing */

/* ---- the split main menu's pane (splitpane.c, pane_music.c) ---- */
int split_try_lookup(void *start, unsigned type, int id, void **out);
int split_try_label_draw(void *view, const char *text, void *a3);      /* 1: drawn, skip Apple's */
int split_try_status_event(void *self, const int *ev, int *ret);
void split_after_notify(void *self, unsigned type, int id);             /* after Apple's notify */
int split_try_damage(void *unused, fw_rect *r, int zero, int *ret);
/* The pane's rows 0-23 (160 px wide, list shadow and slide-in included) into dst for the half-width title bar
 * (titlebar.c); swap: the screen's pixels are byte-swapped. 0: no pane, Apple's full-width bar stays. */
int split_pane_top(uint16_t *dst, int stride, int swap);
/* The Music preview (pane_music.c), drawn by splitpane.c into the pane's image (splitpane.h). */
struct pane_image;
int pane_music_draw(struct pane_image *im, uint32_t now_us, int start);
void pane_music_release(void);

/* ---- GaryOS games: rows at the end of Extras > Games and the game they open (../ipod-video-games) ----
 * Called only in builds with games (UI_FEATURE_GAMES), which define them all; asked first, each returns at
 * once unless a game shows or the call is about the Games screen. */
int games_try_list_event(int *list, int *ev, void *a3, int a4, int *ret);
int games_try_ui_event(void *ui, int *ev, int *ret);
int games_try_damage(void *unused, fw_rect *r, int zero, int *ret);
/* The Games screen's provider: after its lookup (the list's row count), and its row data. */
void games_after_lookup(void *provider, unsigned tag, unsigned id, void *out, int ret);
int games_try_row(void *provider, void *a1, unsigned element, int row, const char **out, int *ret);
int games_busy(void);                                                  /* a game of GaryOS shows */

#endif
