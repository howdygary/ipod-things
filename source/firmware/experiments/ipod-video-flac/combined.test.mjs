// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import {test} from 'node:test';
import * as fs from 'node:fs';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawnSync} from 'node:child_process';
import {buildRecipe, recipe, sha256} from '../ipod-video-sync/build.mjs';
import {flacSites} from './recipe.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));

test('native FLAC build hooks are opt-in and disjoint from the normal sync hooks', () => {
    assert.equal(buildRecipe(), recipe);
    assert.equal(buildRecipe({flac: false}), recipe);
    const enabled = buildRecipe({flac: true});
    assert.deepEqual(enabled.sites, [...recipe.sites, ...flacSites]);
    assert.equal(new Set(enabled.sites.map(s => s.at)).size, enabled.sites.length);
});

test('optional combined build keeps the default hash and links one guarded sync/FLAC image', {
    skip: !process.env.VFLAC_APPLE_OSOS || !process.env.VFLAC_TOOLCHAIN ?
        'set VFLAC_APPLE_OSOS and VFLAC_TOOLCHAIN for default/opt-in firmware builds' : false,
}, () => {
    const temp = fs.mkdtempSync(path.join(tmpdir(), 'video-flac-combined-'));
    try {
        const run = (args, ok = true) => {
            const r = spawnSync(process.execPath, [path.resolve(here, '../ipod-video-sync/build.mjs'), ...args],
                {encoding: 'utf8', timeout: 120000, maxBuffer: 8 << 20,
                    env: {...process.env, PATH: `${process.env.VFLAC_TOOLCHAIN}${path.delimiter}${process.env.PATH}`}});
            if (ok) assert.equal(r.status, 0, `${r.error?.message || ''}\n${r.stderr}\n${r.stdout}`);
            return r;
        };
        const stock = fs.readFileSync(process.env.VFLAC_APPLE_OSOS);
        for (const flac of [false, true]) {
            const output = path.join(temp, flac ? 'flac' : 'default');
            run(['--input', process.env.VFLAC_APPLE_OSOS, '--output-dir', output, ...(flac ? ['--flac'] : [])]);
            const image = fs.readFileSync(path.join(output, 'osos-vsync.bin'));
            const report = JSON.parse(fs.readFileSync(path.join(output, 'report.json')));
            assert.equal(report.outputSha256, sha256(image));
            const sites = buildRecipe({flac}).sites;
            assert.deepEqual(report.sites.map(s => parseInt(s.at, 16)), sites.map(s => s.at));
            for (const site of report.sites) {
                assert.equal(image.readUInt32LE(parseInt(site.at, 16)), parseInt(site.now, 16));
                image.writeUInt32LE(parseInt(site.was, 16), parseInt(site.at, 16));
            }
            assert.deepEqual(image.subarray(0, stock.length), stock);
            assert(report.payload.bytes > 0 && recipe.base + report.payload.bytes <= recipe.limit);
            if (flac) {
                assert.equal(report.features.nativeFlac, true);
                assert(report.symbols.flac_source_diagnostics && report.symbols.vs_diag);
                assert.equal(report.flac.files['source-probe.c'],
                    sha256(fs.readFileSync(path.join(here, 'source-probe.c'))));
                assert(fs.statSync(path.join(output, 'vsync.map')).size > 0);
            } else {
                // the default GaryOS (music sync, album art and photos), unchanged by the FLAC option
                assert.equal(report.outputSha256,
                    'da3dbee0e6dce6c7112e58bde0c057dcb09ef48d61b4aef435fa1b1c629787b9');
                assert(!report.symbols.flac_source_factory && !report.features);
            }
        }
        const r = run(['--input', process.env.VFLAC_APPLE_OSOS, '--output-dir', path.join(temp, 'invalid'),
            '--flac=false'], false);
        assert.notEqual(r.status, 0);
        assert(!fs.existsSync(path.join(temp, 'invalid')));
        assert.deepEqual(fs.readFileSync(process.env.VFLAC_APPLE_OSOS), stock);
    } finally {
        fs.rmSync(temp, {recursive: true, force: true});
    }
});

test('the release configuration (--ui all --flac) links one payload and changes each listed word once', {
    skip: !process.env.VFLAC_APPLE_OSOS || !process.env.VFLAC_TOOLCHAIN ?
        'set VFLAC_APPLE_OSOS and VFLAC_TOOLCHAIN for the release firmware build' : false,
}, () => {
    const temp = fs.mkdtempSync(path.join(tmpdir(), 'video-flac-release-'));
    try {
        const output = path.join(temp, 'release');
        const r = spawnSync(process.execPath, [path.resolve(here, '../ipod-video-sync/build.mjs'),
            '--input', process.env.VFLAC_APPLE_OSOS, '--output-dir', output, '--ui', 'all', '--flac'],
        {encoding: 'utf8', timeout: 240000, maxBuffer: 8 << 20,
            env: {...process.env, PATH: `${process.env.VFLAC_TOOLCHAIN}${path.delimiter}${process.env.PATH}`}});
        assert.equal(r.status, 0, `${r.error?.message || ''}\n${r.stderr}\n${r.stdout}`);
        const stock = fs.readFileSync(process.env.VFLAC_APPLE_OSOS);
        const image = fs.readFileSync(path.join(output, 'osos-vsync.bin'));
        const report = JSON.parse(fs.readFileSync(path.join(output, 'report.json')));
        assert.equal(report.outputSha256, sha256(image));
        assert.deepEqual(report.sites.map(s => parseInt(s.at, 16)), buildRecipe({flac: true}).sites.map(s => s.at));
        assert.deepEqual(report.ui.features, ['split', 'coverflow', 'games']);
        assert(report.features.nativeFlac && report.symbols.flac_source_diagnostics && report.symbols.vp_sync);
        // the sync's and FLAC's words, then the UI's (a resource table entry is two words): each once
        const words = [
            ...report.sites.map(s => [parseInt(s.at, 16), parseInt(s.was, 16), parseInt(s.now, 16)]),
            ...report.ui.sites.flatMap(s => s.was.map((w, i) => [parseInt(s.at, 16) + 4 * i, parseInt(w, 16), parseInt(s.now[i], 16)])),
        ];
        assert.equal(new Set(words.map(([at]) => at)).size, words.length, 'A word is claimed twice');
        for (const [at, was, now] of words) {
            assert.equal(image.readUInt32LE(at), now);
            image.writeUInt32LE(was, at);
        }
        assert.deepEqual(image.subarray(0, stock.length), stock);
        assert(image.subarray(stock.length, recipe.base).every(byte => byte === 0));
        assert(report.payload.bytes > 0 && recipe.base + report.payload.bytes <= recipe.limit);
        assert.equal(report.ui.imageRoom, recipe.limit - recipe.base - report.payload.bytes);
    } finally {
        fs.rmSync(temp, {recursive: true, force: true});
    }
});
