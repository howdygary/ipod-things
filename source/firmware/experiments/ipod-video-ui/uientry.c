/* SPDX-License-Identifier: GPL-3.0-only */
/* Music > Cover Flow and Settings > Split Menu, the two items menus.mjs adds to Apple's Menus.
 *
 * Cover Flow is a copy of the Albums item, first in the Music menu as on the iPod classic, so Apple opens the
 * Albums list; when a menu list activates that row, Cover Flow is asked to open over the list as soon as it
 * shows (cf_open_from_menu, coverflow.c).
 *
 * Split Menu is On or Off, kept in iPod_Control\iTunes\GaryOSSplitMenu ('0': Off; no file: On). RetailOS
 * builds its screens once, from the View resources, so the setting is read at the first View lookup, before
 * that: Off puts View 24430's stock table entry back (the image holds the split View) and ui_split_menu_on
 * tells the pane and the title bar to stay idle. Selecting the row writes the other value, saves the iPod's
 * settings and restarts it.
 *
 * Adapted from iPod5.5Firm patches/dark-mode/dark_mode.c (the switch and the restart) and
 * patches/album-artists/album_artists.c (the activated row, the labels) at commit 43eda56 (TheFauxDreamer,
 * GPL-2.0-or-later), as GPL-3.0-only. Files are created as the sync creates them (Apple's read-write open
 * does not create one). */
#include <stddef.h>
#include "fw13.h"
#include "uihooks.h"
#include "uiids.h"

const char *fw_str_lookup(void *table, int id);
void *fw_str_table(void);
void *fw_menu_item_at(void *menu_data, int row);
void fw_save_all(void *app);
void fw_prepare_restart(void);
void fw_restart(void);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

#define TAG_VIEW        0x56696577u            /* 'View' */
#define OP_TEXT_ID      0x70724944u            /* 'prID': the string ID of a row's value */
#define OP_TEXT         0x53747220u            /* 'Str ': the value as text */
#define STR_ON          0x602e
#define STR_OFF         0x602f
#define APP             (*(void **)0x1081da18u) /* the object save_all takes (dark_mode.c) */
#define LIST_MENU_DATA  0x144u                 /* a menu list's Menu data (0 for other lists) */
#define ITEM_RES        0x10u                  /* a menu item's resource; its label is the i16 at +0x14 */
#define SPLIT_KEY       (UI_KEY_SPLIT_MENU & 0xffffu)  /* the settings hooks get the key's low half */
#define SPLIT_FILE      "iPod_Control\\iTunes\\GaryOSSplitMenu"

int ui_split_menu_on = 1;
static int decided;
static const char cover_flow_label[] = "Cover Flow";
static const char split_menu_label[] = "Split Menu";

static void make_record(uint32_t *rec)
{
    memset(rec, 0, 0x108);
    memcpy((char *)rec + 4, SPLIT_FILE, sizeof SPLIT_FILE);
}

/* The file's first byte, or 0 without the file or on an error. */
static int read_setting(void)
{
    uint32_t rec[0x108 / 4], fh[0x30 / 4], got = 1;
    uint8_t c = 0;
    make_record(rec);
    memset(fh, 0, sizeof fh);
    if (fw_file_open(rec, fh, 0, FW_TYPE_DATA) != 0)
        return 0;
    if (fw_file_read(fh, &got, &c) != 0 || got != 1)
        c = 0;
    fw_file_close(fh);
    return c;
}

/* '1' or '0' at the file's start; creates the file (as Apple's 0xe468c does) if it is missing. */
static int write_setting(int on)
{
    uint32_t rec[0x108 / 4], fh[0x30 / 4], len = 1;
    uint8_t c = on ? '1' : '0';
    int ref = -1, rc, rc2;
    make_record(rec);
    memset(fh, 0, sizeof fh);
    if (fw_file_open_rw(rec, fh, 0x1000, FW_TYPE_DATA) != 0) {
        if (fw_file_create(rec, FW_TYPE_DATA, 2, &ref) != 0)
            return -1;
        fw_ref_close(ref);
        memset(fh, 0, sizeof fh);
        if ((rc = fw_file_open_rw(rec, fh, 0x1000, FW_TYPE_DATA)) != 0)
            return rc;
    }
    rc = fw_file_seek(fh, 0, 0);
    if (rc == 0)
        rc = fw_file_write(fh, &len, &c);
    rc2 = fw_file_close(fh);
    return rc ? rc : rc2;
}

int entry_try_lookup(void *start, unsigned type, int id, void **out)
{
    (void)start;
    if (!decided && type == TAG_VIEW) {
        decided = 1;
        ui_split_menu_on = read_setting() != '0';
        if (!ui_split_menu_on) {
            volatile uint32_t *entry = (volatile uint32_t *)FW_VIEW_MAIN_MENU_ENTRY;
            entry[0] = FW_VIEW_MAIN_MENU_STOCK_OFFSET;
            entry[1] = FW_VIEW_MAIN_MENU_STOCK_SIZE;
        }
    }
    if (type != FW_TAG_STR)
        return 0;
    if (id == UI_LABEL_COVER_FLOW)
        *out = (void *)cover_flow_label;
    else if (id == UI_LABEL_SPLIT_MENU)
        *out = (void *)split_menu_label;
    else
        return 0;
    return 1;
}

int entry_try_menu_activate(void *list, int row, int *ret)
{
    void *data = *(void **)((char *)list + LIST_MENU_DATA);
    (void)ret;
    if (data) {
        char *item = fw_menu_item_at(data, row);
        const char *res = item ? *(const char **)(item + ITEM_RES) : 0;
        if (res && *(const int16_t *)(res + 0x14) == UI_LABEL_COVER_FLOW)
            cf_open_from_menu();
    }
    return 0;   /* Apple activates the row: the copy of Albums opens the Albums list */
}

int entry_try_settings_get(void *self, unsigned op, unsigned key, void *out, int *ret)
{
    int16_t value = ui_split_menu_on ? STR_ON : STR_OFF;
    if (key != SPLIT_KEY)
        return 0;
    *ret = 1;
    if (op == OP_TEXT_ID) {
        *(int16_t *)((char *)self + 0x88) = value;
        *(void **)out = (char *)self + 0x88;
    } else if (op == OP_TEXT) {
        *(const char **)out = fw_str_lookup(fw_str_table(), value);
    } else {
        *ret = 0;
    }
    return 1;
}

int entry_try_settings_set(void *self, unsigned op, unsigned key, void *value, int *ret)
{
    (void)self, (void)op, (void)value;
    if (key != SPLIT_KEY)
        return 0;
    if (write_setting(!ui_split_menu_on) == 0) {
        if (APP)
            fw_save_all(APP);
        fw_prepare_restart();
        fw_restart();
    }
    *ret = 1;
    return 1;
}
