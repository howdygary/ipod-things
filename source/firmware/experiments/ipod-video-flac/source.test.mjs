// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import {test} from 'node:test';
import * as fs from 'node:fs';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawnSync} from 'node:child_process';
import {fixture, wav} from './fixtures.mjs';
import {buildSourceProbe, sourceRecipe} from './source-probe.mjs';
import {applyPayload, branch, expectedWord, sha256, validateInput} from '../ipod-video-sync/build.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const run = (command, args, options = {}) => {
    const r = spawnSync(command, args, {encoding: 'utf8', timeout: 120000, ...options});
    assert.equal(r.status, 0, `${r.error?.message || ''}\n${r.stderr}\n${r.stdout}`);
    return r;
};

test('native source adapter streams, seeks, recovers errors, preserves fallback and frees each context', () => {
    const temp = fs.mkdtempSync(path.join(tmpdir(), 'video-flac-source-'));
    try {
        const host = path.join(temp, 'source-host');
        run(process.env.CC || 'clang', ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            path.join(here, 'source-host.test.c'), path.join(here, 'vflac.c'),
            path.join(here, '../../extensions/flac/rbflac.c'), '-o', host]);
        const fixtures = ['verbatim', 'fixed', 'lpc', 'wide-lpc'].map(mode =>
            fixture({mode, blocks: [4608, 4608, 31]}));
        if (process.platform === 'darwin') {
            const pcm = fixtures[0].pcm;
            fs.writeFileSync(path.join(temp, 'input.wav'), wav(pcm));
            run('/usr/bin/afconvert', ['-f', 'flac', '-d', 'flac',
                path.join(temp, 'input.wav'), path.join(temp, 'encoded.flac')]);
            fixtures.push({flac: fs.readFileSync(path.join(temp, 'encoded.flac')), pcm});
        }
        for (const f of fixtures) {
            const input = path.join(temp, 'input.flac'), expected = path.join(temp, 'expected.pcm');
            fs.writeFileSync(input, f.flac);
            fs.writeFileSync(expected, f.pcm);
            const r = run(host, [input, expected], {env: {...process.env,
                ASAN_OPTIONS: `detect_leaks=${process.platform === 'darwin' ? 0 : 1}`,
                UBSAN_OPTIONS: 'halt_on_error=1'}});
            assert.match(r.stderr, /source adapter checks passed/);
        }
    } finally {
        fs.rmSync(temp, {recursive: true, force: true});
    }
});

test('source experiment changes only its two guarded entries and rejects damaged sites or overlap', () => {
    const input = Buffer.alloc(sourceRecipe.bytes);
    input.writeUInt32LE(0xaa55aa55, sourceRecipe.codeEnd);
    for (const site of sourceRecipe.sites) input.writeUInt32LE(expectedWord(site), site.at);
    const spec = {...sourceRecipe, sha256: sha256(input)};
    const symbols = {flac_source_factory: spec.base, flac_source_classify: spec.base + 4};
    const payload = Buffer.alloc(16, 0x5a), before = Buffer.from(input);
    const image = applyPayload(input, payload, symbols, spec);
    assert.deepEqual(input, before);
    for (const site of spec.sites) {
        assert.equal(image.readUInt32LE(site.at), branch(site.at, symbols[site.hook], {link: false}));
        image.writeUInt32LE(expectedWord(site), site.at);
        const corrupt = Buffer.from(input);
        corrupt[site.at] ^= 1;
        assert.throws(() => validateInput(corrupt, {...spec, sha256: sha256(corrupt)}), /Patch site/);
    }
    assert.deepEqual(image.subarray(0, input.length), before);
    assert.deepEqual(image.subarray(spec.base, spec.base + payload.length), payload);
    assert.throws(() => validateInput(input, sourceRecipe), /SHA-256 mismatch/);
    assert.throws(() => validateInput(input.subarray(1), spec), /size mismatch/);
    assert.throws(() => applyPayload(input, Buffer.alloc(spec.limit - spec.base + 1), symbols, spec),
        /exceeds/);
    assert.throws(() => applyPayload(input, payload, {...symbols, flac_source_factory: spec.base - 4}, spec),
        /outside the payload/);
});

test('optional source-image build preserves stock bytes, records dependencies and refuses overwrites', {
    skip: !process.env.VFLAC_APPLE_OSOS || !process.env.VFLAC_TOOLCHAIN ?
        'set VFLAC_APPLE_OSOS and VFLAC_TOOLCHAIN for the guarded local image build' : false,
}, () => {
    const temp = fs.mkdtempSync(path.join(tmpdir(), 'video-flac-image-'));
    try {
        const input = fs.readFileSync(process.env.VFLAC_APPLE_OSOS);
        const output = path.join(temp, 'build');
        const report = buildSourceProbe(process.env.VFLAC_APPLE_OSOS, output, process.env.VFLAC_TOOLCHAIN);
        const image = fs.readFileSync(path.join(output, 'emulator-source.osos.bin'));
        assert.equal(sha256(image), report.sha256);
        for (const site of sourceRecipe.sites) image.writeUInt32LE(expectedWord(site), site.at);
        assert.deepEqual(image.subarray(0, input.length), input);
        assert.deepEqual(fs.readFileSync(process.env.VFLAC_APPLE_OSOS), input);
        for (const file of ['source-probe.c', 'source-probe.S', 'vflac.h',
            '../../extensions/flac/rbflac.h', '../ipod-video-sync/fw13.h'])
            assert.equal(report.sources[file], sha256(fs.readFileSync(path.resolve(here, file))));
        assert.throws(() => buildSourceProbe(process.env.VFLAC_APPLE_OSOS, output,
            process.env.VFLAC_TOOLCHAIN), /EEXIST/);
        assert.throws(() => buildSourceProbe(process.env.VFLAC_APPLE_OSOS,
            path.join(here, 'must-not-create-source-output'), process.env.VFLAC_TOOLCHAIN), /outside Git/);
    } finally {
        fs.rmSync(temp, {recursive: true, force: true});
    }
});
