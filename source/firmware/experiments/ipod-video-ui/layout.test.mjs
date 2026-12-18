// SPDX-License-Identifier: GPL-3.0-only
// layout.mjs on synthetic resource tables and Views (no Apple bytes).
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { test } from 'node:test';
import { PANE_ID, edge, headerValues, idUses, labelElement, resourceTables, splitLayout, splitView, uiLayout,
    viewElements } from './layout.mjs';

const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');

/** An element of `words` (word 0 is filled in: bytes − 4). */
function element(words) {
    const out = Buffer.alloc(4 * words.length);
    words.forEach((word, i) => out.writeUInt32LE(word >>> 0, 4 * i));
    out.writeUInt32LE(out.length - 4, 0);
    return out;
}

/** Edges as words: [top, left, bottom, right], each {reference, mode, value}. */
const edges = list => list.flatMap(({ reference = 0, mode, value }) => [reference, mode, value >>> 0]);
const PARENT = 0x80000002;

/** A made-up main menu View with the stock one's shape: a scroll bar (11 wide, at the parent's right) and a
 *  View -288 element whose right edge is the scroll bar's left. */
function stockView() {
    const bar = element([0, 0x1f00, 0x4e6f6e65, 0, 0xffffffff, 0, 0x6000a00,
        ...edges([{ mode: PARENT, value: 0 }, { mode: 0x80000014, value: 11 }, { mode: PARENT, value: 0 }, { mode: PARENT, value: 0 }]),
        0x11111111, 0x22222222, 0, 0, 0, 0, 0xfffffee0, 0]);
    const list = element([0, 0x1180, 0x4e6f6e65, 0xfee0, 0xffffffff, 0xfffffee0, 0xa03,
        ...edges([{ mode: 0x100, value: 0 }, { mode: PARENT, value: 0 }, { mode: PARENT, value: 0 }, { mode: 0x200, value: 0 }]),
        0x33333333, 0x44444444, 0, 0, 0]);
    const count = Buffer.alloc(4);
    count.writeUInt32LE(2);
    return Buffer.concat([count, bar, list]);
}

/** A resource block at `block` in a 64 KiB image: sections View (the main menu, id 24430, and View 7) and
 *  Menu (1 item), then their data. */
function image({ view = stockView(), block = 0x400, viewId = 24430, menuBytes = Buffer.alloc(44, 0x10) } = {}) {
    const img = Buffer.alloc(0x10000);
    const sections = [['View', [[viewId, view], [7, Buffer.alloc(20, 0x20)]]], ['Menu', [[24094, menuBytes]]]];
    const entries = sections.reduce((n, [, list]) => n + list.length, 0);
    const tableBytes = 12 + 16 * sections.length + 12 * entries;
    const dataBase = block + tableBytes;
    img.writeUInt32LE(3, block);
    img.writeUInt32LE(tableBytes, block + 4);
    img.writeUInt32LE(sections.length, block + 8);
    let table = block + 12 + 16 * sections.length, offset = 0;
    const at = {};
    sections.forEach(([type, list], k) => {
        const s = block + 12 + 16 * k;
        img.write([...type].reverse().join(''), s, 'latin1');
        img.writeUInt32LE(list.length, s + 4);
        img.writeUInt32LE(table - block, s + 12);
        for (const [id, bytes] of list) {
            img.writeInt16LE(id, table);
            img.writeUInt32LE(offset, table + 4);
            img.writeUInt32LE(bytes.length, table + 8);
            bytes.copy(img, dataBase + offset);
            at[`${type} ${id}`] = { entry: table, offset, size: bytes.length };
            table += 12;
            offset += (bytes.length + 3) & ~3;
        }
    });
    return { img, dataBase, at };
}

/** The spec splitLayout checks a fixture against, with an fw13ui.h that agrees with the fixture. */
function specOf(fixture, block = 0x400) {
    const main = fixture.at['View 24430'];
    const view = fixture.img.subarray(fixture.dataBase + main.offset, fixture.dataBase + main.offset + main.size);
    return {
        block, dataBase: fixture.dataBase, codeEnd: 0x200,
        mainMenu: { id: 24430, entry: main.entry, offset: main.offset, size: main.size, sha256: sha256(view) },
        fw13ui: `#define FW_VIEW_MAIN_MENU_ENTRY 0x${(main.entry + 4).toString(16)}u\n` +
            `#define FW_VIEW_MAIN_MENU_STOCK_OFFSET 0x${main.offset.toString(16)}u\n` +
            `#define FW_VIEW_MAIN_MENU_STOCK_SIZE 0x${main.size.toString(16)}u\n`,
    };
}

test('resource tables: entries by type and the data base; malformed tables are refused', () => {
    const fixture = image();
    const tables = resourceTables(fixture.img, 0x400);
    assert.equal(tables.dataBase, fixture.dataBase);
    assert.deepEqual(tables.types.View.map(e => [e.id, e.offset, e.size, e.at]),
        [[24430, 0, 208, fixture.at['View 24430'].entry], [7, 208, 20, fixture.at['View 7'].entry]]);
    assert.deepEqual(tables.types.Menu.map(e => e.id), [24094]);
    const bad = Buffer.from(fixture.img);
    bad.writeUInt32LE(bad.readUInt32LE(0x404) + 12, 0x404);              // table bytes disagree with the counts
    assert.throws(() => resourceTables(bad, 0x400), /Malformed resource tables/);
    assert.throws(() => resourceTables(fixture.img, 0x408), /No resource block/);
    const far = Buffer.from(fixture.img);
    far.writeUInt32LE(0xfff0, fixture.at['View 7'].entry + 4);              // data past the image
    assert.throws(() => resourceTables(far, 0x400), /Resource 7 outside the image/);
});

test('View elements: sizes, classes, tags and IDs; a malformed View is null', () => {
    const view = stockView();
    assert.deepEqual(viewElements(view).map(e => [e.at, e.size, e.cls, e.tag, e.id]),
        [[4, 108, 0x1f00, 'None', 0], [112, 96, 0x1180, 'None', -288]]);
    assert.deepEqual(edge(view, 4, 'left'), { reference: 0, mode: 0x80000014, value: 11 });
    assert.deepEqual(edge(view, 112, 'right'), { reference: 0, mode: 0x200, value: 0 });
    const short = Buffer.from(view.subarray(0, 200));
    assert.equal(viewElements(short), null);                                // an element past the end
    const counted = Buffer.from(view);
    counted.writeUInt32LE(3, 0);                                            // the count disagrees
    assert.equal(viewElements(counted), null);
    const odd = Buffer.from(view);
    odd.writeUInt32LE(106, 4);                                              // not whole words
    assert.equal(viewElements(odd), null);
});

test('the split View: the scroll bar (and so the list) ends at x 160, then a full-height pane label', () => {
    const stock = stockView();
    const view = splitView(stock);
    const elements = viewElements(view);
    assert.equal(view.length, stock.length + 96);
    assert.equal(view.readUInt32LE(0), 3);
    assert.deepEqual(elements.map(e => [e.cls, e.tag, e.id]), [[0x1f00, 'None', 0], [0x1180, 'None', -288], [0x1580, 'Str ', PANE_ID]]);
    assert.deepEqual(edge(view, 4, 'right'), { reference: 0, mode: PARENT, value: -160 });
    // everything else of the stock elements is copied as it is
    const changed = [];
    for (let i = 4; i < stock.length; i++) if (view[i] !== stock[i]) changed.push(i);
    assert.deepEqual(changed, [76, 77, 78, 79]);
    const pane = elements[2].at;
    assert.deepEqual(['top', 'left', 'bottom', 'right'].map(name => edge(view, pane, name)),
        [0, 160, 0, 0].map(value => ({ reference: 0, mode: PARENT, value })));
    assert.equal(view.readUInt32LE(pane + 16), 0x2b00);                     // the panel data object owns it
    assert.deepEqual(labelElement(0x1234, { top: 1, left: 2, bottom: -3, right: -4 }).subarray(28, 76),
        Buffer.from(edges([1, 2, -3, -4].map(value => ({ mode: PARENT, value }))).flatMap(w => [w & 255, w >>> 8 & 255, w >>> 16 & 255, w >>> 24])));
    assert.deepEqual(edge(splitView(stock, { listWidth: 213 }), 4, 'right').value, -107);
});

test('the split View refuses a main menu of another shape', () => {
    const stock = stockView();
    assert.throws(() => splitView(stock.subarray(0, 112)), /must have 2 elements|View/);
    const moved = Buffer.from(stock);
    moved.writeInt32LE(-5, 76);                                             // the scroll bar's right edge moved
    assert.throws(() => splitView(moved), /Unexpected scroll bar right edge/);
    const list = Buffer.from(stock);
    list.writeUInt32LE(0x80000002, 112 + 68);                               // the list has a right edge of its own
    assert.throws(() => splitView(list), /scroll bar's left/);
});

test('splitLayout: generated C with the View in its kept section, and the table entry as a data site', () => {
    const fixture = image();
    const spec = specOf(fixture);
    const { view, source, sites } = splitLayout(fixture.img, spec);
    assert.deepEqual(view, splitView(stockView()));
    assert.match(source, /__attribute__\(\(section\("\.rodata\.ui_layout_split_view"\), aligned\(16\), used\)\)/);
    assert.match(source, new RegExp(`const uint8_t ui_layout_split_view\\[${view.length}\\] = \\{`));
    const bytes = [...source.matchAll(/0x([0-9a-f]{2})\b/g)].map(m => parseInt(m[1], 16));
    assert.deepEqual(Buffer.from(bytes), view);                             // the array holds the View, byte for byte
    assert.equal(sites.length, 1);
    const [site] = sites;
    const main = fixture.at['View 24430'];
    assert.deepEqual({ at: site.at, kind: site.kind, name: site.name, expect: site.expect },
        { at: main.entry + 4, kind: 'data', name: 'ui_layout_split_view', expect: [main.offset, main.size] });
    assert.deepEqual(site.words({ ui_layout_split_view: fixture.dataBase + 0x5000 }), [0x5000, view.length]);
    assert.deepEqual(uiLayout({ input: fixture.img, featureList: ['coverflow'], spec }), { source: '', sites: [] });
    assert.equal(uiLayout({ input: fixture.img, featureList: ['split', 'coverflow'], spec }).source, source);
});

test('splitLayout refuses another View, entry, data base or fw13ui.h, and a used pane ID', () => {
    const fixture = image();
    const spec = specOf(fixture);
    assert.throws(() => splitLayout(fixture.img, { ...spec, mainMenu: { ...spec.mainMenu, sha256: '0'.repeat(64) } }),
        /differs from Apple's stock View/);
    assert.throws(() => splitLayout(fixture.img, { ...spec, mainMenu: { ...spec.mainMenu, entry: spec.mainMenu.entry + 12 } }),
        /table entry mismatch/);
    assert.throws(() => splitLayout(fixture.img, { ...spec, mainMenu: { ...spec.mainMenu, size: spec.mainMenu.size + 4 } }),
        /offset or size mismatch/);
    assert.throws(() => splitLayout(fixture.img, { ...spec, dataBase: spec.dataBase + 4 }), /data base mismatch/);
    assert.throws(() => splitLayout(fixture.img, { ...spec, fw13ui: spec.fw13ui.replace(/STOCK_SIZE 0x[0-9a-f]+u/, 'STOCK_SIZE 0x1u') }),
        /fw13ui\.h's View 24430 entry differs/);
    // the pane's ID in a Menu, a View or a literal word of the code
    const menu = Buffer.alloc(44);
    menu.writeUInt16LE(PANE_ID, 4 + 0x18);
    const inMenu = image({ menuBytes: menu });
    assert.throws(() => splitLayout(inMenu.img, specOf(inMenu)), /Element ID 0x7e60 is used: Menu 24094 \+28/);
    const inCode = image();
    inCode.img.writeUInt32LE(0x60000000 | PANE_ID, 0x100);
    assert.throws(() => splitLayout(inCode.img, specOf(inCode)), /is used: word 0x100/);
    const other = image({ viewId: 24431 });
    assert.throws(() => splitLayout(other.img, specOf(image())), /View 24430 table entry mismatch/);
});

test('ID uses: resource IDs, View and Menu halfwords, code literals; the pane ID is uiids.h\'s', () => {
    const fixture = image();
    const tables = resourceTables(fixture.img, 0x400);
    assert.deepEqual(idUses(fixture.img, tables, 0x1234, 0x200), []);
    assert.deepEqual(idUses(fixture.img, tables, 24094 & 0xffff, 0x200), ['Menu 24094']);
    assert.deepEqual(idUses(fixture.img, tables, 0xfee0, 0x200), ['View 24430 +104', 'View 24430 +124', 'View 24430 +132']);
    assert.equal(PANE_ID, headerValues('uiids.h').UI_ID_PANE);
    assert.deepEqual(headerValues('x.h', '#define A 0x10u\n#define B 7\n  #define C 0X1f\n'), { A: 0x10, C: 0x1f });
});
