// SPDX-License-Identifier: GPL-3.0-only
// Mockups of GaryOS's 2048 from its real drawing code (g2048.c), with generic boards: each look on
// each screen as a PNG, and a labelled contact sheet of the looks. Needs a host clang (on macOS
// Apple's, not LLVM-MinGW's).
//   node render.mjs OUTDIR
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { deflateSync, crc32 } from 'node:zlib';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { folder, pinned, tilesSource } from './recipe.mjs';

function run(cmd, args) {
    const r = spawnSync(cmd, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (r.error) throw r.error;
    assert.equal(r.status, 0, `${cmd} failed:\n${r.stderr}${r.stdout}`);
    return r.stdout;
}

/** The host renderer, with the generated tiles, in `work`; returns the executable. */
export function buildRenderer(work) {
    fs.writeFileSync(path.join(work, 'g2048_tiles.c'), tilesSource(fs.readFileSync(path.join(pinned, 'tiles.bmp'))));
    const exe = path.join(work, process.platform === 'win32' ? 'g2048_render.exe' : 'g2048_render');
    run('clang', ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
        path.join(folder, 'host', 'g2048_render.c'), path.join(folder, 'g2048.c'),
        path.join(pinned, 'game.c'), path.join(work, 'g2048_tiles.c'), '-o', exe]);
    return exe;
}

/** A raw RGB565 file (width, height, pixels) as an RGB PNG. */
export function rawToPng(raw) {
    const w = raw.readUInt32LE(0), h = raw.readUInt32LE(4);
    const rows = Buffer.alloc((w * 3 + 1) * h);
    for (let y = 0; y < h; y++)
        for (let x = 0; x < w; x++) {
            const p = raw.readUInt16LE(8 + 2 * (y * w + x)), at = y * (w * 3 + 1) + 1 + x * 3;
            rows[at] = ((p >> 11) & 31) * 255 / 31 | 0;
            rows[at + 1] = ((p >> 5) & 63) * 255 / 63 | 0;
            rows[at + 2] = (p & 31) * 255 / 31 | 0;
        }
    const chunk = (type, data) => {
        const head = Buffer.alloc(8);
        head.writeUInt32BE(data.length, 0);
        head.write(type, 4, 'latin1');
        const crc = Buffer.alloc(4);
        crc.writeUInt32BE(crc32(Buffer.concat([head.subarray(4), data])) >>> 0, 0);
        return Buffer.concat([head, data, crc]);
    };
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(w, 0);
    ihdr.writeUInt32BE(h, 4);
    ihdr[8] = 8;
    ihdr[9] = 2;                                         // 8-bit RGB
    return Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', ihdr),
        chunk('IDAT', deflateSync(rows)), chunk('IEND', Buffer.alloc(0))]);
}

function main(out) {
    assert(out, 'usage: node render.mjs OUTDIR');
    fs.mkdirSync(out, { recursive: true });
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'g2048-render-'));
    try {
        run(buildRenderer(work), [work]);
        for (const name of fs.readdirSync(work).filter(name => name.endsWith('.rgb565'))) {
            const png = path.join(out, name.replace(/\.rgb565$/, '.png'));
            fs.writeFileSync(png, rawToPng(fs.readFileSync(path.join(work, name))));
            console.log(png);
        }
    } finally {
        fs.rmSync(work, { recursive: true, force: true });
    }
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) main(process.argv[2]);
