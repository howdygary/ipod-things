// SPDX-License-Identifier: GPL-3.0-only
// GaryOS's UI features for Apple's iPod Video firmware 1.3 (package 13): which sources, firmware entry
// points, guarded words and resource edits each feature adds to the GaryOS build. build.mjs in
// ../ipod-video-sync builds GaryOS; with --ui it links these into the same payload.
//   split      the iPod classic's main menu: list beside a preview of the highlighted row, Settings switch
//   coverflow  Cover Flow: Music > Cover Flow, hold Select in Albums, the flip card
//   games      GaryOS's games (../ipod-video-games): 2048 at the end of Extras > Games
// Firmware addresses: iPod5.5Firm (GPL-2.0-or-later; see NOTICE and fw13ui.h), whose 1.3 image is this
// package-13 OSOS plus 1,536 zero bytes, and this experiment's own disassembly.
import * as fs from 'node:fs';
import * as path from 'node:path';
import { fileURLToPath } from 'node:url';
import { uiLayout } from './layout.mjs';
import { menusLayout } from './menus.mjs';
import { gamesGenerated, gamesSourceNames, gamesSources } from '../ipod-video-games/recipe.mjs';

export const folder = path.dirname(fileURLToPath(import.meta.url));
export const features = Object.freeze(['split', 'coverflow', 'games']);

/** --ui none|all|split,coverflow,games → the features, in a fixed order. */
export function parseFeatures(value = 'none') {
    if (value === 'none') return [];
    if (value === 'all') return [...features];
    const asked = value.split(',').map(s => s.trim()).filter(Boolean);
    for (const name of asked) if (!features.includes(name)) throw new Error(`Unknown UI feature: ${name}`);
    return features.filter(name => asked.includes(name));
}

// Firmware entry points (image offsets = addresses), linked by name. Names must not repeat build.mjs's fw13.
export const fw13ui = Object.freeze({
    // the hooked functions' originals
    fw_list_event: 0x23b704, fw_ui_event: 0x1d81cc, fw_display_damage: 0x17ef98, fw_menu_activate: 0x23ca4c,
    fw_label_draw: 0x244924, fw_status_event: 0x1d93c4, fw_notify: 0x21f37c, fw_settings_get: 0x190b00,
    fw_settings_set: 0x1919d8, fw_lookup_continue: 0x21f258, fw_games_lookup: 0x12e138, fw_games_row: 0x12e8b4,
    fw_games_busy: 0x12d890,
    // the display
    fw_display_server: 0x1647c0, fw_display_bind: 0x164878, fw_display_flush: 0x1650f8,
    fw_display_lock: 0x0c9a84, fw_display_unlock: 0x0c9b58,
    fw_display_end: 0x0c3004,   // the screen bitmap's end-of-drawing callback (S1: literal 0x17ef94)
    // views, graphics, events, timers
    fw_view_invalidate: 0x21ac04, fw_ui_context: 0x101800, fw_ui_click: 0x0a69dc, fw_dispatch_event: 0x13d524,
    fw_ui_activity: 0x1d813c, fw_timer_make: 0x13d7c8, fw_timer_stop: 0x151c98, fw_timer_set: 0x151c24,
    fw_timer_start: 0x151694, fw_view_bounds: 0x255ac4, fw_gc_prepare: 0x21a27c, fw_gc_set_mode: 0x210290,
    fw_gc_set_color: 0x2106e4, fw_gc_set_colour: 0x2106dc, fw_gc_fill_rect: 0x211a00, fw_gc_blit: 0x210114,
    fw_gc_make: 0x211ac8, fw_gc_free: 0x211c04, fw_gc_colour: 0x2551dc, fw_gc_mode: 0x2551d4,
    fw_surface_make: 0x13b91c, fw_surface_free: 0x13ba74, fw_picture_draw: 0x2506bc, fw_picture_rect: 0x250714,
    fw_child_first: 0x17cda4, fw_child_next: 0x17cc8c, fw_child_end: 0x17cde4, fw_show_child: 0x1ae6d0,
    fw_apply_type: 0x21a168, fw_binding_free: 0x149e8c, fw_clock_row_draw: 0x1ab064,
    // the split pane's text in a gc of its own (this experiment's disassembly of the label's text draw
    // 0x2438bc: the pen, the plain text draw and the font's ascent and descent) and About's disk
    // capacity and free space in KB (0xa0308 and 0xa0328 call them for About)
    fw_gc_move: 0x211754, fw_gc_text: 0x21093c, fw_gc_ascent: 0x2551ec, fw_gc_descent: 0x255220,
    fw_volume_kb: 0x0daf64, fw_volume_free_kb: 0x0d3ee0,
    // the pane's and the flip card's text widths: the characters of a text that fit a width, and their width (this
    // experiment's disassembly of the plain text draw 0x210744, which aligns and cuts its text with it)
    fw_text_fit: 0x0e1d38,
    // memory: the general allocator (not fw_malloc's context heap)
    ui_alloc: 0x25a974, ui_free: 0x25a8e4, ui_free_mode2: 0x25a8f4, fw_memset0: 0x07ccd0, fw_strcpy: 0x07cd6c,
    // the music library, the play list, settings
    fw_lib_resolve: 0x09bc6c, fw_pool_copy: 0x09eff8, fw_pool_text: 0x09efe0, fw_browser_list: 0x09bb98,
    fw_track_artist_text: 0x09f904, fw_text_compare: 0x091c7c, fw_play_state: 0x09ba00,
    fw_playlist_get: 0x196418, fw_playlist_item: 0x235a54, fw_start_list_at_row: 0x0abb98,
    fw_otg_add: 0x0adbb8, fw_item_position: 0x09e57c, fw_tracklist_invalidate: 0x1137c4,
    fw_sort_list_entry: 0x09c8e4, fw_menu_item_at: 0x2183ec, fw_main_menu_visible: 0x193470,
    fw_set_main_menu_visible: 0x19351c, fw_settings_object: 0x193090,
    // strings, time, restart, files (the sync's fw13 has the C file layer)
    fw_str_table: 0x21f3b8, fw_str_lookup: 0x21f418, fw_current_time: 0x0d252c,
    fw_prepare_restart: 0x094e08, fw_restart: 0x001630, fw_save_all: 0x1ee8b8, fw_file_make: 0x0e468c,
    // Cover Flow's album table: a string pool's lock and unlock, which its string view (fw_pool_text) wants
    // (this experiment's disassembly of 0x9efe0 -> 0x10a650, 0xa71d8 and 0xb9ef4: pool + 0x24 counts them)
    fw_pool_lock: 0x0a71d8, fw_pool_unlock: 0x0b9ef4,
    fw_task_sleep: 0x11c9fc,
});

/** Guarded words, by feature (a shared word is changed once if either feature is built). */
export const uiSites = Object.freeze([
    // Cover Flow (iPod5.5Firm cover-flow 0.6.8, real 5.5G)
    { at: 0x6772c0, kind: 'word', word: 0x0023b704, hook: 'ui_hook_list_event', features: ['coverflow', 'games'] },
    { at: 0x6701f0, kind: 'word', word: 0x001d81cc, hook: 'ui_hook_ui_event', features: ['coverflow', 'games'] },
    { at: 0x17ef8c, kind: 'word', word: 0x0017ef98, hook: 'ui_hook_damage', features: ['coverflow', 'split', 'games'] },
    // Music > Cover Flow (menu-list activate; album-artists)
    { at: 0x6776f8, kind: 'word', word: 0x0023ca4c, hook: 'ui_hook_menu_activate', features: ['coverflow', 'split'] },
    // the general lookup's first instruction: labels and the pane's texts (split-clock, real iPod)
    { at: 0x21f254, kind: 'b', word: 0xe92d40f8, hook: 'ui_hook_lookup', features: ['coverflow', 'split'] },
    // the pane (album-art, split-shade, split-clock)
    { at: 0x677a14, kind: 'word', word: 0x00244924, hook: 'ui_hook_label_draw', features: ['split'] },
    { at: 0x6701ec, kind: 'word', word: 0x001d93c4, hook: 'ui_hook_status_event', features: ['split'] },
    { at: 0x670fa8, kind: 'word', word: 0x0021f37c, hook: 'ui_hook_notify', features: ['split'] },
    // the half-width title bar: the end-of-drawing callback literal 0x17eeb0 registers (S1, this experiment)
    { at: 0x17ef94, kind: 'word', word: 0x000c3004, hook: 'ui_hook_flush', features: ['split'] },
    // Settings > Split Menu (album-artists, dark-mode)
    { at: 0x66c94c, kind: 'word', word: 0x00190b00, hook: 'ui_hook_settings_get', features: ['split'] },
    { at: 0x66c950, kind: 'word', word: 0x001919d8, hook: 'ui_hook_settings_set', features: ['split'] },
    // Extras > Games: the Games screen's provider, its lookup ('VMax', the row count) and row data (titles)
    { at: 0x666544, kind: 'word', word: 0x0012e138, hook: 'ui_hook_games_lookup', features: ['games'] },
    { at: 0x66655c, kind: 'word', word: 0x0012e8b4, hook: 'ui_hook_games_row', features: ['games'] },
    // the script's binding of "a built-in game runs" (0x12d890): while 2048 shows, Now Playing does not
    // open by itself after 10 s without input, as during Brick (iPod5.5Firm re/now-playing-open.md)
    { at: 0x4fd670, kind: 'word', word: 0x0012d890, hook: 'ui_hook_games_busy', features: ['games'] },
].map(Object.freeze));

/** Sources by feature; -O2 where a loop draws pixels, -Oz elsewhere. Planned files not written yet are left
 *  out (the build report lists what it compiled). */
export const modules = Object.freeze({
    common: [['uihooks.c', '-Oz'], ['uiweak.c', '-Oz'], ['uiart.c', '-O2'], ['uientry.c', '-Oz']],
    coverflow: [['coverflow.c', '-O2'], ['cfdraw.c', '-O2'], ['cfcard.c', '-O2'], ['coverflow_card.c', '-O2']],
    split: [['splitpane.c', '-Oz'], ['panedraw.c', '-O2'], ['pane_music.c', '-O2'], ['titlebar.c', '-O2']],
    games: gamesSources.map(([file, opt]) => [`../ipod-video-games/${file}`, opt]),
});

/**
 * What the build adds for `featureList` (from parseFeatures): sources to compile and their -D flags, firmware
 * symbols, guarded sites (words, the lookup's b, resource table entries) and sections to keep. `input` is the
 * checked OSOS: layout.mjs copies Apple's stock View and Menu records out of it into generated C, written only
 * to the build's output folder.
 */
export function uiModule({ featureList, input }) {
    if (!featureList.length) return null;
    const sources = [...modules.common, ...featureList.flatMap(name => modules[name])]
        .filter(([file]) => fs.existsSync(path.join(folder, file)))
        .map(([file, opt]) => ({ path: path.join(folder, file), opt }));
    const sites = uiSites.filter(site => site.features.some(name => featureList.includes(name)))
        .map(({ features: _features, ...site }) => site);
    const layout = uiLayout({ input, featureList });
    const menus = menusLayout({ input, featureList });
    const generated = [layout.source, menus.source].filter(Boolean).join('\n');
    const games = featureList.includes('games') ? gamesGenerated() : [];   // checks the pinned Rockbox files
    return {
        features: featureList,
        sources,
        defines: uiDefines(featureList),
        includes: [folder],
        symbols: fw13ui,
        sites: [...sites, ...layout.sites, ...menus.sites],
        generated: [...(generated ? [{ name: 'ui_layout.c', text: generated }] : []), ...games],
        keep: ['.rodata.ui_layout*', '.data.ui_layout*'],
    };
}

/** -D flags for the UI's sources: UI_FEATURE_<NAME> for each feature built, for code a shared file keeps for
 *  one feature (the games' calls in uihooks.c), so that the builds without that feature do not change. */
export function uiDefines(featureList) {
    return featureList.map(name => `-DUI_FEATURE_${name.toUpperCase()}`);
}

/** The firmware sources of the build's features for its report, relative to the experiments folder: this
 *  folder's, and with games those of ../ipod-video-games and its pinned Rockbox files. */
export function uiSourceNames(featureList = []) {
    const own = fs.readdirSync(folder).filter(name => /\.[ch]$/.test(name) && !/\.test\.c$/.test(name)).sort();
    return [...own.map(name => `ipod-video-ui/${name}`), ...(featureList.includes('games') ? gamesSourceNames() : [])];
}
