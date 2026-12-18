// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import {after, test} from 'node:test';
import {mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawnSync} from 'node:child_process';
import {crc, fixture, wav} from './fixtures.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const temp = mkdtempSync(path.join(tmpdir(), 'video-flac-'));
after(() => rmSync(temp, {recursive: true, force: true}));
const host = path.join(temp, 'host');
const compiled = spawnSync(process.env.CC || 'clang', ['-std=c11', '-O1', '-g', '-Wall', '-Wextra',
    '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
    path.join(here, 'host.c'), path.join(here, 'vflac.c'),
    path.join(here, '../../extensions/flac/rbflac.c'), '-o', host], {encoding: 'utf8'});
assert.equal(compiled.status, 0, compiled.stderr || compiled.error?.message);

function decode(flac, {chunk = 0, capacity = 257, seek = 0, fault = 0, faultAt = 42, sizeDelta = 0} = {}) {
    const input = path.join(temp, 'input.flac'), output = path.join(temp, 'output.pcm');
    writeFileSync(input, flac);
    const run = spawnSync(host, [input, output, chunk, capacity, seek, fault, faultAt, sizeDelta].map(String),
        {encoding: 'utf8', timeout: 10000,
            env: {...process.env, ASAN_OPTIONS: `detect_leaks=${process.platform === 'darwin' ? 0 : 1}`,
                UBSAN_OPTIONS: 'halt_on_error=1'}});
    assert(!run.error, run.error?.message);
    assert([0, 1].includes(run.status), `host exited ${run.status}: ${run.stderr}`);
    const match = /result=(-?\d+) state_bytes=(\d+)/.exec(run.stderr);
    assert(match, run.stderr);
    assert(!/Sanitizer|runtime error:/.test(run.stderr), run.stderr);
    assert(Number(match[2]) < 72 * 1024, 'decoder state must stay below 72 KiB');
    return {result: Number(match[1]), pcm: readFileSync(output)};
}

test('streams exact stereo samples across refill boundaries and partial output/short reads', () => {
    const f = fixture();
    for (const [chunk, capacity] of [[0, 4608], [1, 1], [7, 257], [1009, 4608]]) {
        const actual = decode(f.flac, {chunk, capacity});
        assert.equal(actual.result, 0);
        assert.deepEqual(actual.pcm, f.pcm);
    }
});

test('constant, Rice fixed, narrow/wide LPC, stereo decorrelation, wasted bits and unknown duration', () => {
    for (const mode of ['constant', 'fixed', 'lpc', 'wide-lpc', 'verbatim']) {
        for (const assignment of [1, 8, 9, 10]) {
            const f = fixture({mode, assignment, blocks: [256, 256, 31], unknownTotal: true});
            const actual = decode(f.flac, {chunk: 13});
            assert.equal(actual.result, 0, `${mode}/${assignment}`);
            assert.deepEqual(actual.pcm, f.pcm, `${mode}/${assignment}`);
        }
    }
    for (const assignment of [1, 8, 9, 10]) {
        const f = fixture({wasted: 2, assignment, variable: true});
        assert.deepEqual(decode(f.flac).pcm, f.pcm);
    }
});

test('exact restart, mid-frame, boundary, last-sample and EOF seeks in fixed/variable streams', () => {
    for (const variable of [false, true]) {
        const f = fixture({variable});
        for (const seek of [0, 1, 4607, 4608, 4609, 9216, 9232, 9233]) {
            const actual = decode(f.flac, {seek, capacity: 17});
            assert.equal(actual.result, 0, `sample ${seek}`);
            assert.deepEqual(actual.pcm, f.pcm.subarray(seek * 4), `sample ${seek}`);
        }
    }
});

test('rejects invalid metadata, unsupported audio and declared resource excesses', () => {
    const base = fixture({blocks: [16]}).flac;
    const cases = [
        [b => b.write('ID3!'), -3],
        [b => { b[4] = 132; }, -3],
        [b => { b[7] = 33; }, -3],
        [b => b.writeUInt16BE(0, 8), -3],
        [b => b.writeUInt16BE(4609, 10), -4],
        [b => { b[18] = 0x0b; b[19] = 0xb8; b[20] = 0x02; }, -4], // 48000 Hz
        [b => { b[20] &= ~14; }, -4], // mono
        [b => { b[21] = (b[21] & 15) | 0x70; b[20] |= 1; }, -4], // 24 bit
        [b => b.writeUIntBE(32769, 15, 3), -4],
        [b => { b[4] = 255; }, -3],
    ];
    for (const [mutate, expected] of cases) {
        const bytes = Buffer.from(base);
        mutate(bytes);
        const actual = decode(bytes);
        assert.equal(actual.result, expected);
        assert.equal(actual.pcm.length, 0);
    }
    const duplicate = Buffer.concat([base.subarray(0, 4), Buffer.from([0, 0, 0, 34]),
        base.subarray(8, 42), base.subarray(4)]);
    assert.equal(decode(duplicate).result, -3);
    const tooMuchMetadata = Buffer.concat([base.subarray(0, 42), Buffer.from([129, 255, 255, 255])]);
    tooMuchMetadata[4] = 0;
    assert.equal(decode(tooMuchMetadata, {sizeDelta: 0x1000000}).result, -4);
});

test('skips foreign metadata in bounded space and rejects missing/truncated metadata', () => {
    const f = fixture({blocks: [16, 1]});
    const bytes = Buffer.concat([f.flac.subarray(0, 42), Buffer.from([129, 0, 0, 7]),
        Buffer.alloc(7), f.flac.subarray(42)]);
    bytes[4] = 0;
    assert.deepEqual(decode(bytes, {chunk: 1}).pcm, f.pcm);
    for (const size of [0, 3, 4, 7, 8, 20, 41])
        assert.equal(decode(f.flac.subarray(0, size)).result, -5, `size ${size}`);
});

test('I/O errors, premature zero reads and callback over-read are sticky and recoverable by seek', () => {
    const f = fixture();
    for (const fault of [1, 2, 3]) {
        const actual = decode(f.flac, {fault, chunk: 7});
        assert.equal(actual.result, fault === 2 ? -5 : -2);
        assert.equal(actual.pcm.length, 0);
    }
    assert.equal(decode(f.flac, {sizeDelta: 1}).result, -5);
});

test('checksum failures and every frame truncation never publish the damaged frame', () => {
    const f = fixture({blocks: [16, 16]});
    const corrupt = Buffer.from(f.flac);
    corrupt[corrupt.length - 1] ^= 1;
    const actual = decode(corrupt);
    assert.equal(actual.result, -7);
    assert.deepEqual(actual.pcm, f.pcm.subarray(0, 16 * 4));
    for (let size = f.offsets[1]; size < f.flac.length; size++) {
        const out = decode(f.flac.subarray(0, size));
        assert(out.result < 0);
        assert.deepEqual(out.pcm, f.pcm.subarray(0, 16 * 4));
    }
});

test('rejects dropped/reordered frames, mismatched totals, trailing junk and seek beyond unknown end', () => {
    const f = fixture({blocks: [16, 16, 16]});
    assert.equal(decode(Buffer.concat([f.flac.subarray(0, 42), f.frames[1], f.frames[0], f.frames[2]])).result, -6);
    const wrongTotal = Buffer.from(f.flac);
    wrongTotal[25]--;
    assert.equal(decode(wrongTotal).result, -6);
    assert.equal(decode(Buffer.concat([f.flac, Buffer.from([0])])).result, -6);
    const unknown = fixture({blocks: [16], unknownTotal: true});
    assert.equal(decode(unknown.flac, {seek: 17}).result, -8);
});

test('rejects CRC-valid stereo reconstruction outside 16-bit range instead of wrapping or clipping', () => {
    const f = fixture({blocks: [16], mode: 'constant', assignment: 8});
    const frame = Buffer.from(f.frames[0]);
    frame[9] = 0x7f;
    frame[10] = 0xff; // left = 32767
    frame[12] = 0x80;
    frame[13] = frame[14] = 0; // 17-bit side = -65536, so right would be 98303
    frame.writeUInt16BE(crc(frame.subarray(0, -2), 16, 0x8005), frame.length - 2);
    const actual = decode(Buffer.concat([f.flac.subarray(0, 42), frame]));
    assert.equal(actual.result, -6);
    assert.equal(actual.pcm.length, 0);
});

test('deterministic malformed-frame mutations remain bounded under ASan/UBSan', () => {
    const f = fixture({blocks: [256, 256], mode: 'lpc'});
    let state = 0x52f1ba;
    for (let k = 0; k < 96; k++) {
        state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
        const bytes = Buffer.from(f.flac);
        const at = 42 + (state % (bytes.length - 42));
        bytes[at] ^= 1 << (k & 7);
        const actual = decode(bytes);
        assert(actual.result < 0, `mutation ${k}`);
        assert.deepEqual(actual.pcm, f.pcm.subarray(0, actual.pcm.length));
    }
});

test('independent macOS encoder: real LPC FLAC decodes bit-exactly without a WAV intermediate', {
    skip: process.platform !== 'darwin' ? 'afconvert is macOS-only; synthetic tests still run' : false,
}, () => {
    let state = 17;
    const pcm = Buffer.alloc(44100 * 4);
    for (let k = 0; k < 44100; k++) {
        state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
        const l = Math.round(Math.sin(k * 0.062) * 20000);
        pcm.writeInt16LE(l, k * 4);
        pcm.writeInt16LE(k < 22050 ? l : (state & 65535) - 32768, k * 4 + 2);
    }
    const input = path.join(temp, 'reference.wav'), output = path.join(temp, 'native.flac');
    writeFileSync(input, wav(pcm));
    const encoded = spawnSync('/usr/bin/afconvert', ['-f', 'flac', '-d', 'flac', input, output], {encoding: 'utf8'});
    assert.equal(encoded.status, 0, encoded.stderr || encoded.error?.message);
    const f = readFileSync(output);
    const actual = decode(f, {chunk: 127});
    assert.equal(actual.result, 0);
    assert.deepEqual(actual.pcm, pcm);
    assert.deepEqual(decode(f, {seek: 21999}).pcm, pcm.subarray(21999 * 4));
});
