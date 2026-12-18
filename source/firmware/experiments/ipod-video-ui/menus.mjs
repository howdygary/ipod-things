// SPDX-License-Identifier: GPL-3.0-only
// Build-time Menu edits for GaryOS's UI features, as on the iPod classic:
//   coverflow  Music > Cover Flow, first in the Music menu (Menu 24440): a copy of the Albums item, so Apple
//              opens the Albums list, which Cover Flow then covers (uientry.c)
//   split      Settings > Split Menu, after Main Menu (Menu 24598): a copy of the Sound Check On/Off row
// The new Menus go into generated C (build output only: they hold Apple's items) and each Menu's table entry
// becomes a guarded 'data' site. Item format and insertion adapted from iPod5.5Firm src/ipodfw/patcher.py
// (insert_menu_item, insert_settings_item) and docs/patch-system.md ("Menu items", "Settings items") at commit 43eda56
// (TheFauxDreamer, GPL-2.0-or-later), as GPL-3.0-only.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { fileURLToPath } from 'node:url';
import { cArray, idUses, package13, resourceTables } from './layout.mjs';

const folder = path.dirname(fileURLToPath(import.meta.url));

/** The IDs in uiids.h ({UI_LABEL_COVER_FLOW: 0x7e61, …}). */
export function uiIds(text = fs.readFileSync(path.join(folder, 'uiids.h'), 'utf8')) {
    return Object.fromEntries([...text.matchAll(/^#define\s+(UI_\w+)\s+(0x[0-9a-f]+)u?\b/gim)]
        .map(([, name, value]) => [name, parseInt(value, 16) >>> 0]));
}

export const ITEM_BYTES = 40;     // {.., +0x18 u16 label, +0x1c u32 settings key, +0x20 u16 label, ..}
export const menus13 = Object.freeze({
    // Menu 24440, Music: Playlists, Artists, Albums, Compilations, Songs, Podcasts, Radio, Genres, Composers, Audiobooks
    music: Object.freeze({ id: 24440, entry: 0x333230, offset: 0x176d54, size: 404,
        sha256: '76d860adf05f902bd538f08226c3d8210ed109a6927dc04cfd6effa06e8da57f' }),
    // Menu 24598, Settings: About, Main Menu, Shuffle, Repeat, … Sound Check, Clicker, …
    settings: Object.freeze({ id: 24598, entry: 0x333248, offset: 0x176f3c, size: 724,
        sha256: 'f205a92f2fddeea38121491699c1bd6b6ae419c5cf702189ef3d1789b4c798df' }),
    albumsLabel: 0xff81,          // Str -127, "Albums"
    mainMenuKey: 0x60006018,      // Settings > Main Menu
    soundCheckKey: 0x600060b7,    // Settings > Sound Check, an On/Off row
});

const hex = value => `0x${(value >>> 0).toString(16)}`;

/** The items of a Menu (count, then 40-byte items), as copies. */
export function menuItems(menu) {
    assert(menu.length >= 4, 'Not a Menu');
    const count = menu.readUInt32LE(0);
    assert.equal(menu.length, 4 + ITEM_BYTES * count, 'The Menu is not complete');
    return Array.from({ length: count }, (_, i) => Buffer.from(menu.subarray(4 + ITEM_BYTES * i, 4 + ITEM_BYTES * (i + 1))));
}

function menuOf(items) {
    const count = Buffer.alloc(4);
    count.writeUInt32LE(items.length);
    return Buffer.concat([count, ...items]);
}

const labelOf = item => item.readUInt16LE(0x18);
const keyOf = item => item.readUInt32LE(0x1c);

/** Music with a copy of its Albums item labelled `label`, first. */
export function musicMenu(stock, { label, albums = menus13.albumsLabel }) {
    const items = menuItems(stock);
    const labels = items.map(labelOf);
    assert(!labels.includes(label), `The Music menu already has the label ${hex(label)}`);
    assert(labels.includes(albums), 'The Music menu has no Albums item');
    const item = Buffer.from(items[labels.indexOf(albums)]);
    item.writeUInt16LE(label, 0x18);
    item.writeUInt16LE(label, 0x20);
    return menuOf([item, ...items]);
}

/** Settings with a copy of its Sound Check row, with `key` and `label`, after Main Menu (else at the end). */
export function settingsMenu(stock, { key, label, after = menus13.mainMenuKey, template = menus13.soundCheckKey }) {
    const items = menuItems(stock);
    const keys = items.map(keyOf);
    assert(!keys.includes(key >>> 0), `The Settings menu already has the key ${hex(key)}`);
    assert(keys.includes(template), 'The Settings menu has no Sound Check row');
    const item = Buffer.from(items[keys.indexOf(template)]);
    item.writeUInt32LE(label, 0x18);
    item.writeUInt32LE(key >>> 0, 0x1c);
    item.writeUInt32LE(label, 0x20);
    const at = keys.includes(after) ? keys.indexOf(after) + 1 : items.length;
    return menuOf([...items.slice(0, at), item, ...items.slice(at)]);
}

/** The new Menus for `featureList` from `input` (the checked OSOS): C source and data sites. */
export function menusLayout({ input, featureList, spec = package13, menus = menus13, ids = uiIds() }) {
    const wanted = [
        featureList.includes('coverflow') && { name: 'ui_menu_music', menu: menus.music,
            make: stock => musicMenu(stock, { label: ids.UI_LABEL_COVER_FLOW }) },
        featureList.includes('split') && { name: 'ui_menu_settings', menu: menus.settings,
            make: stock => settingsMenu(stock, { key: ids.UI_KEY_SPLIT_MENU, label: ids.UI_LABEL_SPLIT_MENU }) },
    ].filter(Boolean);
    if (!wanted.length) return { source: '', sites: [] };
    const tables = resourceTables(input, spec.block);
    assert.equal(tables.dataBase, spec.dataBase, 'Resource data base mismatch');
    for (const id of [ids.UI_LABEL_COVER_FLOW, ids.UI_LABEL_SPLIT_MENU, ids.UI_KEY_SPLIT_MENU & 0xffff]) {
        const uses = idUses(input, tables, id, spec.codeEnd);
        assert(!uses.length, `ID ${hex(id)} is used: ${uses.join(', ')}`);
    }
    const parts = ['/* Generated by menus.mjs: GaryOS\'s Music and Settings menus. Holds Apple\'s items copied from the input',
        ' * image: build output only, never commit. */', '#include <stdint.h>', ''];
    const sites = [];
    for (const { name, menu, make } of wanted) {
        const found = (tables.types.Menu ?? []).filter(entry => entry.id === menu.id);
        assert(found.length === 1 && found[0].at === menu.entry, `Menu ${menu.id} table entry mismatch`);
        assert(found[0].offset === menu.offset && found[0].size === menu.size, `Menu ${menu.id} offset or size mismatch`);
        const stock = input.subarray(tables.dataBase + menu.offset, tables.dataBase + menu.offset + menu.size);
        assert.equal(createHash('sha256').update(stock).digest('hex'), menu.sha256, `Menu ${menu.id} differs from Apple's stock Menu`);
        const bytes = make(stock);
        parts.push(cArray(name, bytes, { section: `.rodata.ui_layout_${name}`, align: 16 }));
        sites.push({
            at: menu.entry + 4, kind: 'data', name, expect: [menu.offset, menu.size],
            words: symbols => [symbols[name] - tables.dataBase, bytes.length],
        });
    }
    return { source: parts.join('\n'), sites };
}
