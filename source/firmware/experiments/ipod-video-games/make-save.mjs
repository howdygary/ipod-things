// SPDX-License-Identifier: GPL-3.0-only
// Writes a save record of GaryOS's 2048 (g2048.h, "save record"; README.md, "Save file") for emulator tests:
// a board one move from the end of a game or from 2048, say, put at iPod_Control/GaryOS/2048.sav on a lab
// drive. The format: 128 bytes, little-endian: "2048", version 1, flags (1 the board can be played on,
// 2 the 2048 tile was reached), score, best, 16 tile exponents (rows top down), zeros, FNV-1a of the rest.
//   node make-save.mjs OUT --board 2,4,8,16/32,64,128,256/2,4,8,16/32,64,128,0 [--score N] [--best N] [--ended] [--won]
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { parseArgs } from 'node:util';
import { pathToFileURL } from 'node:url';

export const SAVE_BYTES = 128;

function fnv1a(bytes) {
    let h = 0x811c9dc5;
    for (const b of bytes) h = Math.imul(h ^ b, 0x01000193) >>> 0;
    return h;
}

/** rows: 4 arrays of 4 tile values (0 empty, else powers of two up to 131072). */
export function saveRecord({ rows, score = 0, best = score, ended = false, won = false }) {
    assert(rows.length === 4 && rows.every(row => row.length === 4), 'a board is 4 rows of 4 tiles');
    const out = Buffer.alloc(SAVE_BYTES);
    out.write('2048', 0, 'latin1');
    out.writeUInt32LE(1, 4);
    out.writeUInt32LE((ended ? 0 : 1) | (won ? 2 : 0), 8);
    out.writeUInt32LE(score, 12);
    out.writeUInt32LE(best, 16);
    rows.flat().forEach((value, i) => {
        const n = value ? Math.log2(value) : 0;
        assert(Number.isInteger(n) && n >= 0 && n <= 17 && value !== 1, `tile ${value} is not one of 2048's`);
        out[20 + i] = n;
    });
    out.writeUInt32LE(fnv1a(out.subarray(0, SAVE_BYTES - 4)), SAVE_BYTES - 4);
    return out;
}

function main() {
    const { values, positionals } = parseArgs({ allowPositionals: true, options: {
        board: { type: 'string' }, score: { type: 'string', default: '0' }, best: { type: 'string' },
        ended: { type: 'boolean', default: false }, won: { type: 'boolean', default: false } } });
    assert(positionals.length === 1 && values.board, 'usage: node make-save.mjs OUT --board R/R/R/R [--score N] [--best N] [--ended] [--won]');
    const rows = values.board.split('/').map(row => row.split(',').map(Number));
    const score = Number(values.score);
    fs.writeFileSync(path.resolve(positionals[0]), saveRecord({ rows, score, best: Number(values.best ?? score),
        ended: values.ended, won: values.won }));
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) main();
