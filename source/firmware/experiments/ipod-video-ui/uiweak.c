/* SPDX-License-Identifier: GPL-3.0-only */
/* Weak defaults of the feature modules' hook functions (uihooks.h): each takes nothing, so Apple's code
 * runs as before. A module that is built defines the functions it needs; the linker then uses those.
 * Kept apart from uihooks.c so that no default can be inlined into a hook. */
#include "uihooks.h"

#define WEAK __attribute__((weak))
#define UNUSED __attribute__((unused))

WEAK int cf_try_list_event(int *l UNUSED, int *e UNUSED, void *a UNUSED, int b UNUSED, int *r UNUSED) { return 0; }
WEAK int cf_try_ui_event(void *u UNUSED, int *e UNUSED, int *r UNUSED) { return 0; }
WEAK int cf_try_damage(void *u UNUSED, fw_rect *rc UNUSED, int z UNUSED, int *r UNUSED) { return 0; }

WEAK void cf_open_from_menu(void) {}

WEAK int entry_try_lookup(void *s UNUSED, unsigned t UNUSED, int id UNUSED, void **o UNUSED) { return 0; }
WEAK int entry_try_menu_activate(void *l UNUSED, int row UNUSED, int *r UNUSED) { return 0; }
WEAK int entry_try_settings_get(void *s UNUSED, unsigned op UNUSED, unsigned k UNUSED, void *o UNUSED, int *r UNUSED) { return 0; }
WEAK int entry_try_settings_set(void *s UNUSED, unsigned op UNUSED, unsigned k UNUSED, void *v UNUSED, int *r UNUSED) { return 0; }

WEAK int title_try_lookup(void *s UNUSED, unsigned t UNUSED, int id UNUSED, void **o UNUSED) { return 0; }
WEAK int title_try_label_draw(void *v UNUSED, const char *t UNUSED, void *a UNUSED) { return 0; }
WEAK int title_try_damage(void *u UNUSED, fw_rect *rc UNUSED, int z UNUSED, int *r UNUSED) { return 0; }
WEAK void title_before_flush(void) {}

WEAK int split_try_lookup(void *s UNUSED, unsigned t UNUSED, int id UNUSED, void **o UNUSED) { return 0; }
WEAK int split_try_label_draw(void *v UNUSED, const char *t UNUSED, void *a UNUSED) { return 0; }
WEAK int split_try_status_event(void *s UNUSED, const int *e UNUSED, int *r UNUSED) { return 0; }
WEAK void split_after_notify(void *s UNUSED, unsigned t UNUSED, int id UNUSED) {}
WEAK int split_try_damage(void *u UNUSED, fw_rect *rc UNUSED, int z UNUSED, int *r UNUSED) { return 0; }
WEAK int pane_music_draw(struct pane_image *i UNUSED, uint32_t n UNUSED, int s UNUSED) { return -1; }   /* -1: the placeholder */
WEAK void pane_music_release(void) {}
WEAK int split_pane_top(uint16_t *d UNUSED, int s UNUSED, int w UNUSED) { return 0; }

WEAK int games_try_list_event(int *l UNUSED, int *e UNUSED, void *a UNUSED, int b UNUSED, int *r UNUSED) { return 0; }
WEAK int games_try_ui_event(void *u UNUSED, int *e UNUSED, int *r UNUSED) { return 0; }
WEAK int games_try_damage(void *u UNUSED, fw_rect *rc UNUSED, int z UNUSED, int *r UNUSED) { return 0; }
WEAK void games_after_lookup(void *p UNUSED, unsigned t UNUSED, unsigned id UNUSED, void *o UNUSED, int r UNUSED) {}
WEAK int games_busy(void) { return 0; }
WEAK int games_try_row(void *p UNUSED, void *a UNUSED, unsigned e UNUSED, int row UNUSED, const char **o UNUSED, int *r UNUSED) { return 0; }
