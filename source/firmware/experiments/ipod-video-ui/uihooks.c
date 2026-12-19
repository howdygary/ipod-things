/* SPDX-License-Identifier: GPL-3.0-only */
/* The entry of every hooked word of GaryOS's UI features (recipe.mjs lists the words). Each entry asks the
 * feature modules in a fixed order and otherwise does what Apple's code does. The word hooks replace a
 * method address in a vtable or a literal; the lookup hook replaces the first instruction of 0x21f254.
 * The order and the method follow iPod5.5Firm's hook chains (docs/patch-system.md, GPL-2.0-or-later). */
#include "uihooks.h"

/* The general lookup's replaced first instruction, then the rest of Apple's function. */
__attribute__((naked)) void *ui_lookup_original(void *start __attribute__((unused)),
                                                unsigned type __attribute__((unused)),
                                                int id __attribute__((unused)))
{
    __asm__ volatile("push {r3, r4, r5, r6, r7, lr}\n"
                     "b fw_lookup_continue\n");
}

void *ui_hook_lookup(void *start, unsigned type, int id)
{
    void *out = 0;
    if (entry_try_lookup(start, type, id, &out) || title_try_lookup(start, type, id, &out)
        || split_try_lookup(start, type, id, &out))
        return out;
    return ui_lookup_original(start, type, id);
}

/* GaryOS's games (../ipod-video-games) are asked first in the three chains they share, and only in builds
 * with them (-DUI_FEATURE_GAMES, recipe.mjs): the other builds stay byte for byte as they were. */
int ui_hook_list_event(int *list, int *ev, void *a3, int a4)
{
    int ret;
#ifdef UI_FEATURE_GAMES
    if (games_try_list_event(list, ev, a3, a4, &ret))
        return ret;
#endif
    if (cf_try_list_event(list, ev, a3, a4, &ret))
        return ret;
    return fw_list_event(list, ev, a3, a4);
}

int ui_hook_ui_event(void *ui, int *ev)
{
    int ret;
#ifdef UI_FEATURE_GAMES
    if (games_try_ui_event(ui, ev, &ret))
        return ret;
#endif
    if (cf_try_ui_event(ui, ev, &ret))
        return ret;
    return fw_ui_event(ui, ev);
}

int ui_hook_damage(void *unused, fw_rect *r, int zero)
{
    int ret;
#ifdef UI_FEATURE_GAMES
    if (games_try_damage(unused, r, zero, &ret))
        return ret;
#endif
    if (cf_try_damage(unused, r, zero, &ret) || title_try_damage(unused, r, zero, &ret)
        || split_try_damage(unused, r, zero, &ret))
        return ret;
    return fw_display_damage(unused, r, zero);
}

int ui_hook_menu_activate(void *list, int row)
{
    int ret;
    if (entry_try_menu_activate(list, row, &ret))
        return ret;
    return fw_menu_activate(list, row);
}

/* The screen bitmap's end-of-drawing callback: 0xc3004 flushes the drawn rows to the LCD. */
void ui_hook_flush(void *arg, int zero)
{
    title_before_flush();
    fw_display_end(arg, zero);
}

void ui_hook_label_draw(void *view, const char *text, void *a3)
{
    if (!title_try_label_draw(view, text, a3) && !split_try_label_draw(view, text, a3))
        fw_label_draw(view, text, a3);
}

int ui_hook_status_event(void *self, const int *ev)
{
    int ret;
    if (split_try_status_event(self, ev, &ret))
        return ret;
    return fw_status_event(self, ev);
}

int ui_hook_notify(void *self, unsigned type, int id)
{
    int ret = fw_notify(self, type, id);
    split_after_notify(self, type, id);
    return ret;
}

int ui_hook_settings_get(void *self, unsigned op, unsigned key, void *out)
{
    int ret;
    if (entry_try_settings_get(self, op, key, out, &ret))
        return ret;
    return fw_settings_get(self, op, key, out);
}

int ui_hook_settings_set(void *self, unsigned op, unsigned key, void *value)
{
    int ret;
    if (entry_try_settings_set(self, op, key, value, &ret))
        return ret;
    return fw_settings_set(self, op, key, value);
}

#ifdef UI_FEATURE_GAMES
/* The Games screen's provider (vtable words 0x666544 and 0x66655c): GaryOS's games add rows. */
int ui_hook_games_lookup(void *provider, unsigned tag, unsigned id, void *out)
{
    int ret = fw_games_lookup(provider, tag, id, out);
    games_after_lookup(provider, tag, id, out, ret);
    return ret;
}

/* The script's binding of 0x12d890 (word 0x4fd670), "a built-in game runs": also while a game of GaryOS
 * shows, so the script treats it as it treats Brick (no Now Playing after 10 s without input). The UI
 * handler calls 0x12d890 directly and is not affected. */
int ui_hook_games_busy(void *provider)
{
    return games_busy() || fw_games_busy(provider);
}

int ui_hook_games_row(void *provider, void *a1, unsigned element, int row, const char **out)
{
    int ret;
    if (games_try_row(provider, a1, element, row, out, &ret))
        return ret;
    return fw_games_row(provider, a1, element, row, out);
}
#endif
