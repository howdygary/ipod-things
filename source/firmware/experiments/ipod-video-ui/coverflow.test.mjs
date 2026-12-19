// SPDX-License-Identifier: GPL-3.0-only
// Cover Flow on the host: cfdraw.test.c (frames of synthetic covers at rest, on the way, at both ends of the
// list, with an album without art; nothing drawn outside the frame or over Apple's title bar, the middle
// cover texel for texel, mirror symmetry, the nearest cover in front against a ray cast, the ease, blends),
// uiart.test.c (the album table and its order, GaryOS's and iTunes's ArtworkDBs, cover reads) and
// cfcard.test.c (the flip card: the turn's key frames, the songs' order and scroll, lengths, the card's
// pictures), built with the host's clang (Apple's on macOS). COVERFLOW_PNG=DIR keeps cfdraw's frames there
// as PNGs.
//   node --test coverflow.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import * as zlib from 'node:zlib';
import { after, test } from 'node:test';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const sync = path.join(here, '..', 'ipod-video-sync');
const clang = process.platform === 'darwin' && fs.existsSync('/usr/bin/clang') ? '/usr/bin/clang' : 'clang';
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'coverflow-'));
const exe = name => path.join(work, process.platform === 'win32' ? `${name}.exe` : name);
const noClang = spawnSync(clang, ['--version'], { stdio: 'ignore' }).error && 'needs clang';

function run(cmd, args) {
    const r = spawnSync(cmd, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (r.error) throw r.error;
    return r;
}

function build(name, sources) {
    const r = run(clang, ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unknown-warning-option',
        '-Wno-int-to-pointer-cast', '-I', here, '-I', sync, ...sources.map(file => path.join(here, file)), '-o', exe(name)]);
    assert.equal(r.status, 0, r.stderr);
}

after(() => fs.rmSync(work, { recursive: true, force: true }));

/** A binary PPM (P6) as an RGB PNG. */
export function ppmToPng(ppm) {
    const m = /^P6\s+(\d+)\s+(\d+)\s+255\s/.exec(ppm.toString('latin1', 0, 32));
    const width = Number(m[1]), height = Number(m[2]), pixels = ppm.subarray(m[0].length);
    const raw = Buffer.alloc((width * 3 + 1) * height);
    for (let y = 0; y < height; y++) pixels.copy(raw, y * (width * 3 + 1) + 1, y * width * 3, (y + 1) * width * 3);
    const chunk = (type, body) => {
        const head = Buffer.alloc(4), crc = Buffer.alloc(4), typed = Buffer.concat([Buffer.from(type), body]);
        head.writeUInt32BE(body.length);
        crc.writeUInt32BE(zlib.crc32(typed));
        return Buffer.concat([head, typed, crc]);
    };
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(width, 0);
    ihdr.writeUInt32BE(height, 4);
    ihdr[8] = 8;
    ihdr[9] = 2;
    return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr),
        chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

test('Cover Flow frames: geometry, order, reflections, captions, tiles (cfdraw.test.c)', { skip: noClang }, () => {
    build('cfdraw-test', ['cfdraw.c', 'cfdraw.test.c']);
    const frames = path.join(work, 'frames');
    fs.mkdirSync(frames);
    const r = run(exe('cfdraw-test'), [frames]);
    assert.equal(r.status, 0, r.stdout + r.stderr);
    assert.match(r.stdout, /cfdraw: all tests passed/);
    const names = fs.readdirSync(frames).filter(name => name.endsWith('.ppm')).sort();
    assert.equal(names.filter(name => /^(rest|end-first|end-last|missing-art)\.ppm$/.test(name)).length, 4);
    if (process.env.COVERFLOW_PNG) {
        fs.mkdirSync(process.env.COVERFLOW_PNG, { recursive: true });
        for (const name of names)
            fs.writeFileSync(path.join(process.env.COVERFLOW_PNG, name.replace(/\.ppm$/, '.png')),
                ppmToPng(fs.readFileSync(path.join(frames, name))));
    }
});

test("the albums and their covers: order, lookups, GaryOS's and iTunes's ArtworkDBs (uiart.test.c)", { skip: noClang }, () => {
    build('uiart-test', ['uiart.c', 'uiart.test.c']);
    const r = run(exe('uiart-test'), []);
    assert.equal(r.status, 0, r.stdout + r.stderr);
    assert.match(r.stdout, /uiart: all tests passed/);
});

test("the flip card: the turn's key frames, the songs' order and scroll, lengths, the card's pictures (cfcard.test.c)", { skip: noClang }, () => {
    build('cfcard-test', ['cfdraw.c', 'cfcard.c', 'cfcard.test.c']);
    const frames = path.join(work, 'card-frames');
    fs.mkdirSync(frames);
    const r = run(exe('cfcard-test'), [frames]);
    assert.equal(r.status, 0, r.stdout + r.stderr);
    assert.match(r.stdout, /cfcard: all tests passed/);
    const names = fs.readdirSync(frames).filter(name => name.endsWith('.ppm')).sort();
    assert.equal(names.filter(name => /^turn-\d-[a-z-]+\.ppm$/.test(name)).length, 5);
    if (process.env.COVERFLOW_PNG) {
        fs.mkdirSync(process.env.COVERFLOW_PNG, { recursive: true });
        for (const name of names)
            fs.writeFileSync(path.join(process.env.COVERFLOW_PNG, name.replace(/\.ppm$/, '.png')),
                ppmToPng(fs.readFileSync(path.join(frames, name))));
    }
});
