// SPDX-License-Identifier: GPL-3.0-only
// Production streaming indexer, synthetic audio only. Scratch stays in the checkout.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import * as fs from 'node:fs';
import * as path from 'node:path';
import {fileURLToPath} from 'node:url';
import {after, before, test} from 'node:test';
import {fixture, wav} from '../ipod-video-flac/fixtures.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const work = path.join(here, `.flac-index-work-${process.pid}`);
const exe = enabled => path.join(work, enabled ? 'native-sync' : 'default-sync');
const db = root => path.join(root, 'iPod_Control/iTunes/iTunesDB');
function run(command, args, input) {
    const r = spawnSync(command, args, {encoding: 'utf8', input});
    assert.equal(r.status, 0, `${command}: ${r.stdout}\n${r.stderr}`);
    return r.stdout;
}
before(() => {
    fs.mkdirSync(work);
    for (const enabled of [false, true]) {
        const flags = enabled ? ['-DVS_NATIVE_FLAC=1',
            path.join(here, '../ipod-video-flac/vflac.c'),
            path.join(here, '../../extensions/flac/rbflac.c')] : [];
        run('clang', ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-Wno-unused-function', '-Wno-unused-but-set-variable', '-DVS_HOST_VIDEO_FILTER=1',
            ...flags, path.join(here, 'host/host_stream.c'), '-o', exe(enabled)]);
    }
});
after(() => fs.rmSync(work, {recursive: true, force: true}));

function drive(name) {
    const root = path.join(work, name);
    fs.mkdirSync(path.join(root, 'Music'), {recursive: true});
    fs.mkdirSync(path.join(root, 'Revision/Data/Extensions/foldersync'), {recursive: true});
    // Keep an ordinary song: production deliberately preserves a suddenly empty Music folder.
    fs.writeFileSync(path.join(root, 'Music/Control.wav'), wav(Buffer.alloc(441 * 4)));
    return root;
}
function sync(root, enabled = true) {
    return run(exe(enabled), [root, '--seed', '--now', '1700000000', '--rng', '0123456789abcdef']);
}
function tracks(root) {
    const b = fs.readFileSync(db(root)), tracks = [];
    for (let s = b.readUInt32LE(4); s < b.length; s += b.readUInt32LE(s + 8)) {
        if (b.readUInt32LE(s + 12) !== 1) continue;
        const lt = s + b.readUInt32LE(s + 4);
        let p = lt + b.readUInt32LE(lt + 4);
        for (let i = 0; i < b.readUInt32LE(lt + 8); i++) {
            const end = p + b.readUInt32LE(p + 8), h = b.subarray(p, p + b.readUInt32LE(p + 4));
            const tags = {};
            for (let q = p + h.length; q < end; q += b.readUInt32LE(q + 8)) {
                assert.equal(b.readUInt32LE(q + 8), 40 + b.readUInt32LE(q + 28),
                    'Apple advances by string bytes, not trailing mhod padding');
                tags[b.readUInt32LE(q + 12)] = b.toString('utf16le', q + 40, q + 40 + b.readUInt32LE(q + 28));
            }
            tracks.push({h, tags, at: p});
            p = end;
        }
    }
    return tracks;
}
function tagged(flac) {
    const fields = ['TITLE=Native Song', 'ARTIST=Test Artist', 'ALBUM=Test Album', 'TRACKNUMBER=3/9'];
    const comments = Buffer.concat([Buffer.alloc(4), Buffer.from([fields.length, 0, 0, 0]),
        ...fields.flatMap(s => {
            const b = Buffer.from(s), n = Buffer.alloc(4);
            n.writeUInt32LE(b.length);
            return [n, b];
        })]);
    const h = Buffer.alloc(4);
    h[0] = 0x84;
    h.writeUIntBE(comments.length, 1, 3);
    const first = Buffer.from(flac.subarray(0, 42));
    first[4] = 0;
    return Buffer.concat([first, h, comments, flac.subarray(42)]);
}

test('opt-in writes WAV-native fields and FLAC tags/path without conversion; default excludes FLAC', () => {
    const {flac, pcm} = fixture({blocks: [4608, 4608, 17], mode: 'constant'});
    const audio = tagged(flac);
    for (const enabled of [false, true]) {
        const root = drive(`fields-${enabled}`), file = path.join(root, 'Music/Native.FLAC');
        fs.writeFileSync(file, audio);
        assert.match(sync(root, enabled), enabled ? /added=2 / : /added=1 /);
        assert.deepEqual(fs.readFileSync(file), audio);
        assert.deepEqual(fs.readdirSync(path.join(root, 'Music')).sort(), ['Control.wav', 'Native.FLAC']);
        const list = tracks(root);
        assert.equal(list.length, enabled ? 2 : 1);
        if (!enabled) continue;
        const {h, tags} = list.find(t => t.tags[2].endsWith('Native.FLAC'));
        assert.equal(tags[2], ':Music:Native.FLAC');
        assert.equal(tags[1], 'Native Song');
        assert.equal(tags[3], 'Test Album');
        assert.equal(tags[4], 'Test Artist');
        assert.equal(tags[6], 'WAV audio file');
        assert.equal(h.readUInt32LE(24), 0x57415620);
        assert.equal(h[28], 0);
        assert.equal(h[29], 0);
        assert.equal(h.readUInt32LE(36), pcm.length + 44);
        assert.equal(h.readUInt32LE(0x12c), pcm.length + 44);
        assert.equal(h.readUInt32LE(40), Math.floor(pcm.length / 4 * 1000 / 44100));
        assert.equal(h.readUInt32LE(44), 3);
        assert.equal(h.readUInt32LE(48), 9);
        assert.equal(h.readUInt32LE(56), 1411); // DB kbps; decoded RIFF is 1411200 bps
        assert.equal(h.readUInt32LE(60), (44100 * 65536) >>> 0);
        assert.equal(h.readFloatLE(0x88), 44100);
        assert.equal(h.readBigUInt64LE(0xbc), BigInt(pcm.length / 4));
        assert.match(sync(root), /kept=2 .*wrote=0/);
        const id = h.readUInt32LE(16);
        fs.renameSync(file, path.join(root, 'Music/Moved.flac'));
        assert.match(sync(root), /renamed=1 /);
        const moved = tracks(root).find(t => t.tags[2].endsWith('Moved.flac'));
        assert.equal(moved.h.readUInt32LE(16), id);
        // Apple's Music app can clear the sync marker: revalidate, don't lose the
        // compressed-size fingerprint or turn the virtual RIFF size into a file size.
        const image = fs.readFileSync(db(root));
        image.fill(0, moved.at + 0x258, moved.at + 0x268);
        fs.writeFileSync(db(root), image);
        assert.match(sync(root), /updated=1 /);
        assert.match(sync(root), /kept=2 .*wrote=0/);
    }
});

test('unsupported metadata, resource limits and damaged frames never become tracks', () => {
    const root = drive('invalid'), base = fixture({blocks: [16], mode: 'constant'}).flac;
    const variants = {
        mono: b => { b[20] &= ~14; },
        hires: b => { b[21] = (23 << 4) | (b[21] & 15); },
        rate: b => { b[18] = 0x17; b[19] = 0x70; b[20] = (b[20] & 15); },
        unknown: b => { b[21] &= 0xf0; b.fill(0, 22, 26); },
        length: b => { b[21] = (b[21] & 0xf0) | 1; },
        block: b => { b.writeUInt16BE(4609, 10); },
        frame: b => { b.writeUIntBE(32769, 15, 3); },
        truncated: b => { b.writeUIntBE(0xffffff, 5, 3); },
        crc: b => { b[b.length - 1] ^= 1; },
        signature: b => { b[0] = 0; },
    };
    for (const [name, change] of Object.entries(variants)) {
        const b = Buffer.from(base);
        change(b);
        fs.writeFileSync(path.join(root, `Music/${name}.flac`), b);
    }
    // Padding ending beyond the metadata ceiling, with a real sparse backing file.
    const large = Buffer.from(base.subarray(0, 42));
    large[4] = 0;
    const file = path.join(root, 'Music/metadata.flac');
    fs.writeFileSync(file, Buffer.concat([large, Buffer.from([0x81, 0xff, 0xff, 0xff])]));
    fs.truncateSync(file, 46 + 0xffffff);
    const oversized = path.join(root, 'Music/oversized.flac');
    fs.writeFileSync(oversized, base);
    fs.truncateSync(oversized, 0x100000000 + base.length);
    assert.match(sync(root), /tracks=1 .*added=1 .*skipped=12 /);
    assert.equal(tracks(root).length, 1);
});

test('FLAC updates/removals use compressed fingerprints, and invalid updates remove stale entries', () => {
    const root = drive('changes'), file = path.join(root, 'Music/Song.flac');
    fs.writeFileSync(file, fixture({blocks: [16], mode: 'constant'}).flac);
    assert.match(sync(root), /added=2 /);
    assert.match(sync(root), /kept=2 .*wrote=0/);
    fs.writeFileSync(file, fixture({blocks: [32], mode: 'verbatim'}).flac);
    assert.match(sync(root), /updated=1 /);
    assert.equal(tracks(root).find(t => t.tags[2].endsWith('Song.flac')).h.readBigUInt64LE(0xbc), 32n);
    fs.rmSync(file);
    assert.match(sync(root), /removed=1 /);
    fs.writeFileSync(file, fixture({blocks: [16], mode: 'constant'}).flac);
    assert.match(sync(root), /added=1 /);
    fs.writeFileSync(file, fixture({unknownTotal: true, blocks: [16]}).flac);
    assert.match(sync(root), /removed=1 skipped=1 /);
    assert.equal(tracks(root).length, 1);
});

test('native path bound includes /Music and reserves room for the firmware drive prefix', () => {
    const root = drive('paths'), flac = fixture({blocks: [16], mode: 'constant'}).flac;
    const names = [235, 236].map(n => 'x'.repeat(n - '/Music/'.length - '.flac'.length) + '.flac');
    for (const name of names) fs.writeFileSync(path.join(root, 'Music', name), flac);
    assert.match(sync(root), /tracks=2 .*added=2 .*skipped=1 /);
    const list = tracks(root);
    assert(list.some(t => t.tags[2] === `:Music:${names[0]}`));
    assert(!list.some(t => t.tags[2] === `:Music:${names[1]}`));
});

test('opt-in report names unsupported files and never recommends converting included FLAC', () => {
    run('clang', ['-x', 'c', '-std=gnu11', '-DVS_NATIVE_FLAC=1', '-I', here, '-', '-o', path.join(work, 'report')], `
        #include <assert.h>
        #include <stddef.h>
        #include <string.h>
        #include "vsync_util.h"
        #include "vsync_report.h"
        int main(void) {
            char text[VS_REPORT_MAX];
            struct ls_result r = {0};
            struct vs_report in = {0};
            in.r = &r; in.art_rc = 1; in.outcome = VS_OUT_SYNCED;
            assert(!vs_hidden_file("song.FLAC"));
            vs_report_text(text, sizeof text, &in);
            assert(!strstr(text, "convert"));
            r.skipped = 1; in.names = 1; in.name[0] = "/Music/mono.flac";
            vs_report_text(text, sizeof text, &in);
            assert(strstr(text, "unsupported") && strstr(text, "Music/mono.flac"));
            assert(strstr(text, "44100 Hz") && !strstr(text, "convert"));
            return 0;
        }`);
    run(path.join(work, 'report'), []);
});
