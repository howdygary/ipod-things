// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { applyPayload, branch, checkVendored, expectedWord, linkerScript, recipe, sha256, sourceManifest, validateInput } from './build.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));

/** A small image with the recipe's shape: four patch sites (one conditional), the end marker, an empty tail. */
function fixture() {
    const sites = [
        { at: 0x10, kind: 'bl', original: 0x40, hook: 'hook_a' },
        { at: 0x20, kind: 'bl', original: 0x48, hook: 'hook_b' },
        { at: 0x30, kind: 'b', word: 0xe92d4070, hook: 'hook_c' },
        { at: 0x40, kind: 'bl', cond: 1, original: 0x50, hook: 'hook_d' },
    ];
    const input = Buffer.alloc(0x100);
    for (const site of sites) input.writeUInt32LE(expectedWord(site), site.at);
    input.writeUInt32LE(0xaa55aa55, 0x80);
    const spec = { sha256: sha256(input), bytes: 0x100, codeEnd: 0x80, base: 0x200, limit: 0x400, round: 0x80, sites };
    const hooks = { hook_a: 0x200, hook_b: 0x210, hook_c: 0x220, hook_d: 0x230 };
    return { input, spec, hooks };
}

test('branch reproduces the package-13 words the recipe expects', () => {
    assert.equal(branch(0x0b4bd4, 0x0af930), 0xebffeb55);
    assert.equal(branch(0x117aa0, 0x119fbc), 0xeb000945);
    assert.equal(branch(0x1ed2d0, 0x0b4a64, { cond: 1 }), 0x1bfb1de3);    // the loader's blne after USB
    assert.equal(branch(0x1e8a94, 0x09ee70), 0xebfad8f5);                 // About's version formatter
    assert.equal(branch(0x0b78b8, 0x736a58, { link: false }) >>> 24, 0xea);
    assert.throws(() => branch(0, 0x2000008), /out of range/);
    assert.deepEqual(recipe.sites.map(site => site.hook),
        ['vs_parse_hook', 'vs_loc_db_hook', 'vs_loc_path_hook', 'vs_resolve_hook', 'vs_usb_hook',
            'vs_version_hook']);
});

test('only the patch sites change, keeping conditions; the payload sits at base, zero-padded', () => {
    const { input, spec, hooks } = fixture();
    const before = Buffer.from(input);
    const payload = Buffer.alloc(0x40, 0x5a);
    const out = applyPayload(input, payload, hooks, spec);
    assert(input.equals(before));
    assert.equal(out.length, 0x280);
    assert.equal(out.readUInt32LE(0x10), branch(0x10, 0x200));
    assert.equal(out.readUInt32LE(0x20), branch(0x20, 0x210));
    assert.equal(out.readUInt32LE(0x30), branch(0x30, 0x220, { link: false }));
    assert.equal(out.readUInt32LE(0x40), branch(0x40, 0x230, { cond: 1 }));
    assert.equal(out.readUInt32LE(0x40) >>> 28, 1);
    assert(out.subarray(0x200, 0x200 + payload.length).equals(payload));
    const expected = Buffer.from(out);
    for (const site of spec.sites) expected.writeUInt32LE(expectedWord(site), site.at);
    assert(expected.subarray(0, 0x100).equals(before));
    assert(out.subarray(0x100, 0x200).every(byte => byte === 0));
    assert(out.subarray(0x200 + payload.length).every(byte => byte === 0));
});

test('refuses other images, changed sites, a used tail and misplaced payloads or hooks', () => {
    const { input, spec, hooks } = fixture();
    const other = Buffer.from(input);
    other[0] ^= 1;
    assert.throws(() => validateInput(other, spec), /SHA-256 mismatch/);
    assert.throws(() => validateInput(input.subarray(4), spec), /size mismatch/);
    for (const at of [0x10, 0x30]) {
        const moved = Buffer.from(input);
        moved.writeUInt32LE(0xe1a00000, at);
        assert.throws(() => validateInput(moved, { ...spec, sha256: sha256(moved) }), /Patch site 0x[13]0 mismatch/);
    }
    const always = Buffer.from(input);    // the same bl without its condition
    always.writeUInt32LE(branch(0x40, 0x50), 0x40);
    assert.throws(() => validateInput(always, { ...spec, sha256: sha256(always) }), /Patch site 0x40 mismatch/);
    const used = Buffer.from(input);
    used[0xf0] = 1;
    assert.throws(() => validateInput(used, { ...spec, sha256: sha256(used) }), /tail is not empty/);
    assert.throws(() => applyPayload(input, Buffer.alloc(0), hooks, spec), /exceeds/);
    assert.throws(() => applyPayload(input, Buffer.alloc(0x201), hooks, spec), /exceeds/);
    assert.throws(() => applyPayload(input, Buffer.alloc(0x10), hooks, spec), /hook_b outside the payload/);
    assert.throws(() => applyPayload(input, Buffer.alloc(0x40), { ...hooks, hook_c: 0x100 }, spec), /hook_c outside/);
});

test('the pinned foldersync copy matches its hashes, and a changed, extra or missing file is refused', () => {
    assert.equal(checkVendored().length, 10);
    const copy = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'vsync-pin-')), 'foldersync');
    fs.cpSync(path.join(here, 'foldersync'), copy, { recursive: true });
    checkVendored(copy);
    fs.appendFileSync(path.join(copy, 'audio_tags.h'), '\n');
    assert.throws(() => checkVendored(copy), /audio_tags\.h differs from its pinned hash/);
    fs.cpSync(path.join(here, 'foldersync', 'audio_tags.h'), path.join(copy, 'audio_tags.h'));
    fs.writeFileSync(path.join(copy, 'extra.c'), '');
    assert.throws(() => checkVendored(copy), /does not list, or misses some/);
    fs.rmSync(path.join(copy, 'extra.c'));
    fs.rmSync(path.join(copy, 'tables.h'));
    assert.throws(() => checkVendored(copy), /does not list, or misses some/);
});

test("the build report's source list covers the firmware sources and the pinned copy, not tests or host programs", () => {
    const sources = sourceManifest();
    for (const name of ['vsync.c', 'vstream.c', 'vart.c', 'vphoto.c', 'vphoto.h', 'rt.c', 'fw13.h', 'foldersync/libsync.c', 'foldersync/audio_tags.h', 'foldersync/rbjpeg.c']) {
        assert.equal(sources[name], sha256(fs.readFileSync(path.join(here, name))), name);
    }
    assert(!Object.keys(sources).some(name => /\.test\.c$|^host\//.test(name)));
});

test('word sites take the hook address, data sites their words; a data word may keep its value', () => {
    const { input, spec, hooks } = fixture();
    input.writeUInt32LE(0x0023b704, 0x50);                       // a vtable slot
    input.writeUInt32LE(0x001a41c4, 0x60);                       // a resource table entry: offset, size
    input.writeUInt32LE(0x000000d0, 0x64);
    const sites = [...spec.sites, { at: 0x50, kind: 'word', word: 0x0023b704, hook: 'hook_w' },
        { at: 0x60, kind: 'data', expect: [0x1a41c4, 0xd0], words: sym => [sym.view - 0x100, 0xd0] }];
    const ext = { ...spec, sha256: sha256(input), sites };
    const out = applyPayload(input, Buffer.alloc(0x40, 0x5a), { ...hooks, hook_w: 0x228, view: 0x230 }, ext);
    assert.equal(out.readUInt32LE(0x50), 0x228);
    assert.equal(out.readUInt32LE(0x60), 0x130);
    assert.equal(out.readUInt32LE(0x64), 0xd0);                  // unchanged size: still a declared word
    assert.equal(expectedWord(sites[4]), 0x0023b704);
});

test('refuses wrong or doubled word and data sites, data of the wrong length, and stray words', () => {
    const { input, spec, hooks } = fixture();
    input.writeUInt32LE(0x0023b704, 0x50);
    input.writeUInt32LE(0x001a41c4, 0x60);
    const ext = sites => ({ ...spec, sha256: sha256(input), sites: [...spec.sites, ...sites] });
    const word = { at: 0x50, kind: 'word', word: 0x0023b704, hook: 'hook_w' };
    assert.throws(() => validateInput(input, ext([{ ...word, word: 0x0023b708 }])), /Patch site 0x50 mismatch/);
    assert.throws(() => validateInput(input, ext([word, { ...word }])), /given twice/);
    assert.throws(() => validateInput(input, ext([{ at: 0x60, kind: 'data', expect: [0x1a41c4, 1] }])), /Patch site 0x64 mismatch/);
    assert.throws(() => validateInput(input, ext([{ at: 0x50, kind: 'nop', word: 0 }])), /Unknown site kind/);
    const data = { at: 0x60, kind: 'data', expect: [0x1a41c4, 0], words: () => [1] };
    assert.throws(() => applyPayload(input, Buffer.alloc(0x40), { ...hooks, hook_w: 0x228 }, ext([word, data])), /needs 2 words/);
    assert.throws(() => applyPayload(input, Buffer.alloc(0x40), { ...hooks, hook_w: 0x100 }, ext([word])), /hook_w outside/);
});

test("without UI the linker script is the sync's own; with UI it adds the UI names and kept sections", () => {
    const plain = linkerScript();
    assert.equal(plain, linkerScript(null));
    assert.match(plain, /KEEP\(\*\(\.text\.vs_parse_hook\)\) KEEP/);
    assert(!/ui_hook|fw_list_event/.test(plain));
    const ui = { symbols: { fw_list_event: 0x23b704 }, sites: [{ at: 0x6772c0, kind: 'word', hook: 'ui_hook_list_event' },
        { at: 0x337428, kind: 'data', expect: [1, 2], words: () => [1, 2] }], keep: ['.rodata.ui_layout*'] };
    const with_ = linkerScript(ui);
    assert.match(with_, /fw_list_event = 0x23b704;/);
    assert.match(with_, /KEEP\(\*\(\.text\.ui_hook_list_event\)\)/);
    assert.match(with_, /KEEP\(\*\(\.rodata\.ui_layout\*\)\)/);
    assert.throws(() => linkerScript({ ...ui, symbols: { fw_free: 1 } }), /fw_free repeats/);
});

test("with --flac the linker script keeps FLAC's hooks after the sync's and before the UI's", () => {
    const ui = { symbols: {}, sites: [{ at: 0x6772c0, kind: 'word', hook: 'ui_hook_list_event' }], keep: [] };
    const kept = script => [...script.matchAll(/KEEP\(\*\(\.text\.(\w+)\)\)/g)].map(m => m[1]);
    const sync = recipe.sites.map(site => site.hook);
    assert.deepEqual(kept(linkerScript(null, { flac: false })), sync);
    assert.equal(linkerScript(null, { flac: false }), linkerScript());
    assert.deepEqual(kept(linkerScript(null, { flac: true })), [...sync, 'flac_source_factory', 'flac_source_classify']);
    assert.deepEqual(kept(linkerScript(ui, { flac: true })),
        [...sync, 'flac_source_factory', 'flac_source_classify', 'ui_hook_list_event']);
    assert.deepEqual(kept(linkerScript(ui)), [...sync, 'ui_hook_list_event']);
});
