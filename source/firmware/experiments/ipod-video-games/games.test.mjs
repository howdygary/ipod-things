// SPDX-License-Identifier: GPL-3.0-only
// GaryOS's 2048 on the host: the rules, screens and save record of g2048.c (host/g2048_test.c), the save
// files make-save.mjs writes for emulator tests, the tiles, the pinned Rockbox files, and the UI's shared
// hooks, which ask the games only in builds with them. Needs a host clang (on macOS Apple's, not
// LLVM-MinGW's).
//   node --test games.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { after, before, test } from 'node:test';
import { checkPinned, folder, pinned, tilesSource, TILE, TILES } from './recipe.mjs';
import { saveRecord } from './make-save.mjs';
import { uiDefines } from '../ipod-video-ui/recipe.mjs';

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'g2048-test-'));
const exe = path.join(work, process.platform === 'win32' ? 'g2048_test.exe' : 'g2048_test');

function run(cmd, args) {
    const r = spawnSync(cmd, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (r.error) throw r.error;
    return r;
}

before(() => {
    fs.writeFileSync(path.join(work, 'g2048_tiles.c'), tilesSource(fs.readFileSync(path.join(pinned, 'tiles.bmp'))));
    const r = run('clang', ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
        path.join(folder, 'host', 'g2048_test.c'), path.join(folder, 'g2048.c'), path.join(pinned, 'game.c'),
        path.join(work, 'g2048_tiles.c'), '-o', exe]);
    assert.equal(r.status, 0, r.stderr);
});
after(() => fs.rmSync(work, { recursive: true, force: true }));

test('moves, endings, the pause menu and the save record (host/g2048_test.c)', () => {
    const r = run(exe, []);
    assert.equal(r.status, 0, r.stderr);
    assert.equal(r.stdout.trim(), 'ok');
});

test('a record from make-save.mjs is what the game loads', () => {
    const load = record => {
        const file = path.join(work, 'record.sav');
        fs.writeFileSync(file, record);
        const r = run(exe, [file]);
        assert.equal(r.status, 0, r.stderr);
        return r.stdout.trim();
    };
    const rows = [[2, 4, 8, 16], [32, 64, 128, 256], [2, 4, 8, 16], [32, 64, 128, 0]];
    assert.equal(load(saveRecord({ rows, score: 1234, best: 5000 })),
        'loaded=2 score=1234 best=5000 won=0 screen=0 board=2,4,8,16/32,64,128,256/2,4,8,16/32,64,128,0');
    assert.equal(load(saveRecord({ rows: [[2048, 131072, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0, 2]], score: 9, won: true })),
        'loaded=2 score=9 best=9 won=1 screen=0 board=2048,131072,0,0/0,0,0,0/0,0,0,0/0,0,0,2');
    assert.match(load(saveRecord({ rows, score: 10, best: 70, ended: true })), /^loaded=1 score=0 best=70 /);
    const bad = saveRecord({ rows, score: 10 });
    bad[30] ^= 1;
    assert.match(load(bad), /^loaded=0 /);
    assert.throws(() => saveRecord({ rows: [[3, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0]] }), /not one of 2048's/);
});

test("the tiles: Rockbox's strip as RGB565, the empty cell first", () => {
    const c = tilesSource(fs.readFileSync(path.join(pinned, 'tiles.bmp')));
    const tiles = [...c.matchAll(/\{\n([^}]*)\n {4}\}/g)].map(m => m[1].match(/0x[0-9a-f]{4}/g).map(h => parseInt(h, 16)));
    assert.equal(tiles.length, TILES);
    assert(tiles.every(t => t.length === TILE * TILE));
    const rgb565 = (r, g, b) => ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    const centre = t => tiles[t][24 * TILE + 24];
    assert.equal(centre(0), rgb565(0xcd, 0xc0, 0xb4));            // the empty cell
    assert.equal(centre(11), rgb565(0xed, 0xc2, 0x2e));           // 2048
    assert.equal(centre(6), rgb565(0xf6, 0x5e, 0x3b));            // 64
    assert.throws(() => tilesSource(Buffer.from('BMnot a strip')), /BMP|strip/);
});

test('the pinned Rockbox files are refused when they change', () => {
    assert.deepEqual(checkPinned().map(entry => entry.name).sort(), ['game.c', 'game.h', 'tiles.bmp']);
    const copy = path.join(work, 'pinned');
    fs.cpSync(pinned, copy, { recursive: true });
    fs.appendFileSync(path.join(copy, 'game.c'), '\n');
    assert.throws(() => checkPinned(copy), /game\.c differs/);
    fs.cpSync(pinned, copy, { recursive: true });
    fs.writeFileSync(path.join(copy, 'extra.c'), '');
    assert.throws(() => checkPinned(copy), /C files SHA256SUMS does not list/);
});

test("the UI's shared hooks ask the games only in builds with them", () => {
    const ui = path.join(folder, '..', 'ipod-video-ui');
    const called = featureList => {
        // LLVM IR: the hooks' ARM assembly is not assembled on the host, and only functions used are declared
        const r = run('clang', ['-std=gnu11', '-Oz', '-S', '-emit-llvm', ...uiDefines(featureList), '-I', ui,
            path.join(ui, 'uihooks.c'), '-o', '-']);
        assert.equal(r.status, 0, r.stderr);
        return [...new Set(r.stdout.match(/@games_\w+/g))].sort();
    };
    assert.deepEqual(called(['split', 'coverflow']), []);
    assert.deepEqual(called(['games']), ['@games_after_lookup', '@games_busy', '@games_try_damage',
        '@games_try_list_event', '@games_try_row', '@games_try_ui_event']);
});
