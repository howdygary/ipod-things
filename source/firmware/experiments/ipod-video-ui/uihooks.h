/* SPDX-License-Identifier: GPL-3.0-only */
/* The hooks GaryOS's UI features share, and what each feature module may implement. uihooks.c owns every
 * hooked word and calls the modules in a fixed order; uiweak.c gives each module function a weak default
 * that leaves the event to Apple, so a feature that is not built changes nothing and no module edits
 * another's file. A "try" function returns nonzero when it took the call (and sets *ret / *out). */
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
int cf_try_menu_activate(void *list, int row, int *ret);                /* menu lists (0x6776f8) */
int cf_try_lookup(void *start, unsigned type, int id, void **out);      /* the "Cover Flow" label */

/* ---- the split main menu (splitpane.c, pane_music.c, titlebar.c, uientry.c) ---- */
int split_try_lookup(void *start, unsigned type, int id, void **out);
int split_try_label_draw(void *view, const char *text, void *a3);      /* 1: drawn, skip Apple's */
int split_try_status_event(void *self, const int *ev, int *ret);
void split_after_notify(void *self, unsigned type, int id);             /* after Apple's notify */
int split_try_damage(void *unused, fw_rect *r, int zero, int *ret);
int split_try_settings_get(void *self, unsigned op, unsigned key, void *out, int *ret);
int split_try_settings_set(void *self, unsigned op, unsigned key, void *value, int *ret);
int split_try_menu_activate(void *list, int row, int *ret);

#endif
