// SPDX-License-Identifier: GPL-3.0-only
// Build-time resource edits for GaryOS's UI features: returns generated C (Apple's stock records copied
// out of the input image, written only to the build's output folder) and the resource table entries to
// change as guarded 'data' sites.
//   split  the main menu's View 24430 again with the list ending at x 160 and a pane label beside it
// The resource format, the element edges and the ½–½ split are adapted from iPod5.5Firm
// src/ipodfw/resources.py, src/ipodfw/themeimport.py (view_elements) and re/home-screen-views.py with
// re/home-screen.md ("Edge format of a View element", "Half width") at commit 43eda56 (TheFauxDreamer,
// GPL-2.0-or-later), as GPL-3.0-only.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { fileURLToPath } from 'node:url';

const folder = path.dirname(fileURLToPath(import.meta.url));

/** The `#define NAME 0x…` values of a header in this folder. */
export function headerValues(name, text = fs.readFileSync(path.join(folder, name), 'utf8')) {
    return Object.fromEntries([...text.matchAll(/^[ \t]*#[ \t]*define\s+(\w+)\s+(0x[0-9a-f]+)u?\b/gim)]
        .map(([, key, value]) => [key, parseInt(value, 16) >>> 0]));
}

// Package 13's main resource block (BMap, Str, View, Menu, Type, TCmd …): a header {3, table bytes,
// sections}, 16-byte sections {type reversed, count, -, table start}, 12-byte entries {i16 id, u16, offset,
// size}; a resource's address is the block's data base plus its offset.
export const package13 = Object.freeze({
    block: 0x331da0,
    dataBase: 0x3385f4,
    // View 24430: the main menu (a scroll bar and the list of Menu 24094), a child of View 24085
    mainMenu: Object.freeze({
        id: 24430, entry: 0x337424, offset: 0x1a41c4, size: 0xd0,
        sha256: '90d2d6a3d392033cb246bc8af8b7b5a726ad28c1dd4c219be7d680ffd5646be6',
    }),
    // where code can hold a literal (Apple's code ends at the first language block)
    codeEnd: 0x2aadfc,
});

// The pane label's element ID (uiids.h UI_ID_PANE, which splitpane.c uses). Unused in package 13: no View,
// Menu or resource ID and no literal word of the code has it (checked by uiLayout), nor iPod5.5Firm's
// 0x7e01–0x7e05, 0x7e14, 0x7e15, 0x7e40–0x7e44.
export const PANE_ID = headerValues('uiids.h').UI_ID_PANE;
export const SCREEN_WIDTH = 320;
export const LIST_WIDTH = 160;                      // ½–½: list x 0–159, pane x 160–319

// An element: u32 bytes − 4, u32 class, tag (reversed), u32 ID (i16), …; then 4 edges (top, left,
// bottom, right), each {reference, mode, value}. Mode 0x80000002: the parent's same edge + value.
const EDGE = Object.freeze({ top: 28, left: 40, bottom: 52, right: 64 });
const MODE_PARENT = 0x80000002;
const CLASS_LABEL = 0x1580;                        // a text label (constructor 0x243850)
const CLASS_SCROLL_BAR = 0x1f00;
const TAG_STR = 0x53747220;                        // 'Str '
const ITEM_BYTES = 40;                             // a Menu item

function sha256(bytes) {
    return createHash('sha256').update(bytes).digest('hex');
}

const hex = value => `0x${(value >>> 0).toString(16)}`;

/** The resource tables of the block at `start`: its data base and entries by type ({id, offset, size, at}). */
export function resourceTables(image, start) {
    assert(start % 4 === 0 && start + 12 <= image.length, 'Resource block outside the image');
    const [magic, tableBytes, count] = [0, 4, 8].map(k => image.readUInt32LE(start + k));
    assert(magic === 3 && tableBytes > 0 && count > 0 && count < 50, `No resource block at ${hex(start)}`);
    const types = {};
    let entries = 0;
    for (let k = 0; k < count; k++) {
        const at = start + 12 + 16 * k;
        const type = [...image.toString('latin1', at, at + 4)].reverse().join('');
        const n = image.readUInt32LE(at + 4), table = start + image.readUInt32LE(at + 12);
        assert(!(type in types), `Resource type ${type} listed twice`);
        types[type] = Array.from({ length: n }, (_, i) => {
            const pos = table + 12 * i;
            return { id: image.readInt16LE(pos), offset: image.readUInt32LE(pos + 4), size: image.readUInt32LE(pos + 8), at: pos };
        });
        entries += n;
    }
    assert.equal(12 + 16 * count + 12 * entries, tableBytes, `Malformed resource tables at ${hex(start)}`);
    const dataBase = start + tableBytes;
    for (const list of Object.values(types))
        for (const entry of list) assert(dataBase + entry.offset + entry.size <= image.length, `Resource ${entry.id} outside the image`);
    return { dataBase, types };
}

/** The elements of a View ({at, size, cls, tag, id}), or null if the bytes are not a View. */
export function viewElements(view) {
    if (view.length < 4) return null;
    const out = [];
    let at = 4;
    while (at + 16 <= view.length) {
        const size = view.readUInt32LE(at) + 4;
        if (size < 16 || size % 4 || at + size > view.length) return null;
        out.push({ at, size, cls: view.readUInt32LE(at + 4), tag: [...view.toString('latin1', at + 8, at + 12)].reverse().join(''),
            id: view.readInt16LE(at + 12) });
        at += size;
    }
    return at === view.length && view.readUInt32LE(0) === out.length ? out : null;
}

/** Edge `name` of the element at `at` in `view`: {reference, mode, value}. */
export function edge(view, at, name) {
    const p = at + EDGE[name];
    return { reference: view.readUInt32LE(p), mode: view.readUInt32LE(p + 4), value: view.readInt32LE(p + 8) };
}

function setEdge(view, at, name, { reference = 0, mode = MODE_PARENT, value }) {
    const p = at + EDGE[name];
    view.writeUInt32LE(reference >>> 0, p);
    view.writeUInt32LE(mode >>> 0, p + 4);
    view.writeInt32LE(value, p + 8);
}

/** A 96-byte text label element (class 0x1580) whose edges are the parent's plus `inset` {top, left, bottom,
 *  right}. The other words are those of the Split View's song lines (home-screen-views.py text()), which a
 *  real iPod drew in this View: owner 0x2b00 (the panel data object), data 0x5fbc, flags 0x1000a00, Apple's
 *  highlight colours, Type 24227 (Podium Sans 16), draw mode 0xc. */
export function labelElement(id, inset) {
    const words = [0x5c, CLASS_LABEL, TAG_STR, id & 0xffff, 0x2b00, 0x5fbc, 0x1000a00, ...Array(12).fill(0),
        0xffd06428, 0xffe89858, 24227 << 16, 0, 0xc];
    const element = Buffer.alloc(4 * words.length);
    words.forEach((word, i) => element.writeUInt32LE(word >>> 0, 4 * i));
    for (const name of Object.keys(EDGE)) setEdge(element, 0, name, { value: inset[name] });
    return element;
}

/** The split main menu from the stock View 24430: its scroll bar with the right edge at −(320 − listWidth)
 *  (the list's right edge is the scroll bar's left, so both end there), its list, then the pane label over
 *  the rest of the parent, full height. */
export function splitView(stock, { paneId = PANE_ID, listWidth = LIST_WIDTH } = {}) {
    const elements = viewElements(stock);
    assert(elements && elements.length === 2, 'The main menu View must have 2 elements');
    const [bar, list] = elements;
    assert(bar.cls === CLASS_SCROLL_BAR && list.id === -288, 'The main menu View must be a scroll bar and List View -288');
    assert.deepEqual(edge(stock, bar.at, 'right'), { reference: 0, mode: MODE_PARENT, value: 0 }, 'Unexpected scroll bar right edge');
    assert.deepEqual(edge(stock, list.at, 'right'), { reference: 0, mode: 0x200, value: 0 }, "The list's right edge must be the scroll bar's left");
    const label = labelElement(paneId, { top: 0, left: listWidth, bottom: 0, right: 0 });
    const view = Buffer.concat([stock, label]);
    view.writeUInt32LE(3, 0);
    setEdge(view, bar.at, 'right', { value: listWidth - SCREEN_WIDTH });
    assert.equal(viewElements(view)?.length, 3);
    return view;
}

/** Where `id` occurs as a resource ID, in any halfword of a View or Menu, or as a literal word of the code. */
export function idUses(image, tables, id, codeEnd) {
    const uses = [];
    for (const [type, list] of Object.entries(tables.types)) {
        for (const entry of list) {
            if ((entry.id & 0xffff) === id) uses.push(`${type} ${entry.id}`);
            if (type !== 'View' && type !== 'Menu') continue;
            const start = tables.dataBase + entry.offset;
            for (let at = start; at + 2 <= start + entry.size; at += 2)
                if (image.readUInt16LE(at) === id) uses.push(`${type} ${entry.id} +${at - start}`);
        }
    }
    for (let at = 0; at + 4 <= codeEnd; at += 4) {
        const word = image.readUInt32LE(at);
        if (word === id || word === (0x60000000 | id) >>> 0) uses.push(`word ${hex(at)}`);
    }
    return uses;
}

/** C source of a const byte array in its own kept section. */
export function cArray(name, bytes, { section = `.rodata.${name}`, align = 16 } = {}) {
    const rows = [];
    for (let i = 0; i < bytes.length; i += 16)
        rows.push(`    ${[...bytes.subarray(i, i + 16)].map(b => `0x${b.toString(16).padStart(2, '0')}`).join(', ')},`);
    return `__attribute__((section("${section}"), aligned(${align}), used))\nconst uint8_t ${name}[${bytes.length}] = {\n${rows.join('\n')}\n};\n`;
}

/** The split View from `input` (the checked OSOS), its C source and the View 24430 table entry's data site. */
export function splitLayout(input, spec = package13) {
    const tables = resourceTables(input, spec.block);
    assert.equal(tables.dataBase, spec.dataBase, 'Resource data base mismatch');
    const menu = spec.mainMenu;
    const found = (tables.types.View ?? []).filter(entry => entry.id === menu.id);
    assert(found.length === 1 && found[0].at === menu.entry, `View ${menu.id} table entry mismatch`);
    assert(found[0].offset === menu.offset && found[0].size === menu.size, `View ${menu.id} offset or size mismatch`);
    const stock = input.subarray(tables.dataBase + menu.offset, tables.dataBase + menu.offset + menu.size);
    assert.equal(sha256(stock), menu.sha256, `View ${menu.id} differs from Apple's stock View`);
    const uses = idUses(input, tables, PANE_ID, spec.codeEnd);
    assert(!uses.length, `Element ID ${hex(PANE_ID)} is used: ${uses.join(', ')}`);
    const view = splitView(stock);
    // the Settings switch (uientry.c) writes fw13ui.h's stock entry back: it must be this table's
    const fw = headerValues('fw13ui.h', spec.fw13ui);
    assert(fw.FW_VIEW_MAIN_MENU_ENTRY === menu.entry + 4 && fw.FW_VIEW_MAIN_MENU_STOCK_OFFSET === menu.offset
        && fw.FW_VIEW_MAIN_MENU_STOCK_SIZE === menu.size, `fw13ui.h's View ${menu.id} entry differs from the input's`);
    const source = [
        `/* Generated by layout.mjs: the split main menu (View ${menu.id}) for GaryOS. Holds Apple's stock elements`,
        ` * copied from the input image: build output only, never commit. */`,
        '#include <stdint.h>',
        '',
        cArray('ui_layout_split_view', view),
    ].join('\n');
    const site = {
        at: menu.entry + 4, kind: 'data', name: 'ui_layout_split_view', expect: [menu.offset, menu.size],
        words: symbols => [symbols.ui_layout_split_view - tables.dataBase, view.length],
    };
    return { view, source, sites: [site] };
}

export function uiLayout({ input, featureList, spec = package13 }) {
    if (!featureList.includes('split')) return { source: '', sites: [] };
    const { source, sites } = splitLayout(input, spec);
    return { source, sites };
}
