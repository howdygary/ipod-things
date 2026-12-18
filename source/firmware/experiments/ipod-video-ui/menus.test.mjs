// SPDX-License-Identifier: GPL-3.0-only
// Synthetic Menus only: no Apple bytes.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { ITEM_BYTES, menuItems, menus13, musicMenu, settingsMenu, uiIds } from './menus.mjs';

function item({ label, key = 0, action = 0x415a }) {
    const b = Buffer.alloc(ITEM_BYTES);
    b.writeUInt32LE(0x24, 0); b.writeUInt32LE(0x24, 4); b.writeUInt32LE(0x3eb2, 8); b.writeUInt32LE(action, 12);
    b.writeUInt16LE(label, 0x18); b.writeUInt32LE(key >>> 0, 0x1c); b.writeUInt16LE(label, 0x20);
    return b;
}

function menu(items) {
    const count = Buffer.alloc(4);
    count.writeUInt32LE(items.length);
    return Buffer.concat([count, ...items]);
}

test('the IDs come from uiids.h, are distinct, and the key is in the settings range', () => {
    const ids = uiIds();
    assert.deepEqual(Object.keys(ids).sort(), ['UI_ID_PANE', 'UI_KEY_SPLIT_MENU', 'UI_LABEL_COVER_FLOW', 'UI_LABEL_SPLIT_MENU']);
    const halves = [ids.UI_ID_PANE, ids.UI_LABEL_COVER_FLOW, ids.UI_LABEL_SPLIT_MENU, ids.UI_KEY_SPLIT_MENU & 0xffff];
    assert.equal(new Set(halves).size, halves.length);
    assert.equal(ids.UI_KEY_SPLIT_MENU >>> 16, 0x6000);
    assert.deepEqual(uiIds('#define UI_X 0x12u\n#define OTHER 3\n'), { UI_X: 0x12 });
});

test("Cover Flow is a copy of the Albums item, first in Music, with only its labels changed", () => {
    const stock = menu([item({ label: 0xff83, action: 0x40b2 }), item({ label: 0xff82, action: 0x41a2 }),
        item({ label: menus13.albumsLabel, action: 0x415a })]);
    const out = musicMenu(stock, { label: 0x7e61 });
    const items = menuItems(out);
    assert.equal(items.length, 4);
    assert.equal(items[0].readUInt16LE(0x18), 0x7e61);
    assert.equal(items[0].readUInt16LE(0x20), 0x7e61);
    const albums = menuItems(stock)[2];
    const copy = Buffer.from(items[0]);
    copy.writeUInt16LE(menus13.albumsLabel, 0x18);
    copy.writeUInt16LE(menus13.albumsLabel, 0x20);
    assert(copy.equals(albums), 'everything else is the Albums item');
    assert(Buffer.concat(items.slice(1)).equals(stock.subarray(4)), 'the stock items follow unchanged');
    assert.throws(() => musicMenu(out, { label: 0x7e61 }), /already has the label/);
    assert.throws(() => musicMenu(menu([item({ label: 0xff83 })]), { label: 0x7e61 }), /no Albums item/);
    assert.throws(() => musicMenu(stock.subarray(0, 50), { label: 0x7e61 }), /not complete/);
});

test('Split Menu is a copy of the Sound Check row after Main Menu, with its key and labels', () => {
    const stock = menu([item({ label: 0xff7b, key: 0x00085ecc }), item({ label: 0xff7a, key: menus13.mainMenuKey }),
        item({ label: 0xff79, key: 0x60006057 }), item({ label: 0xff69, key: menus13.soundCheckKey, action: 0x4382 })]);
    const out = settingsMenu(stock, { key: 0x60007e63, label: 0x7e62 });
    const items = menuItems(out);
    assert.deepEqual(items.map(it => it.readUInt32LE(0x1c) >>> 0), [0x00085ecc, menus13.mainMenuKey, 0x60007e63, 0x60006057, menus13.soundCheckKey]);
    assert.equal(items[2].readUInt32LE(0x18), 0x7e62);
    assert.equal(items[2].readUInt32LE(0x20), 0x7e62);
    assert.equal(items[2].readUInt32LE(12), 0x4382, "the Sound Check row's action");
    const end = settingsMenu(stock, { key: 0x60007e63, label: 0x7e62, after: 0x12345678 });
    assert.equal(menuItems(end).at(-1).readUInt32LE(0x1c) >>> 0, 0x60007e63);
    assert.throws(() => settingsMenu(out, { key: 0x60007e63, label: 0x7e62 }), /already has the key/);
    assert.throws(() => settingsMenu(menu([item({ label: 1, key: 2 })]), { key: 0x60007e63, label: 0x7e62 }), /no Sound Check row/);
});
