// SPDX-License-Identifier: GPL-3.0-only
// Optional stock Music-menu integration. All writes are confined to temporary virtual drives.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import * as fs from 'node:fs';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawnSync} from 'node:child_process';
import {buildSourceProbe} from './source-probe.mjs';
import {sha256} from '../ipod-video-sync/build.mjs';
import {wav} from './fixtures.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const env = process.env;
const required = ['VFLAC_APPLE_OSOS', 'VFLAC_TOOLCHAIN', 'VFLAC_MENU_DISK',
    'VFLAC_MENU_NOR', 'VFLAC_IPOD_BOOT', 'VFLAC_FIFO_TRACE'];
const run = (command, args, options = {}) => {
    const r = spawnSync(command, args, {encoding: 'utf8', timeout: 240000,
        maxBuffer: 8 << 20, ...options});
    assert.equal(r.status, 0, `${command}: ${r.error?.message || ''}\n${r.stderr}\n${r.stdout}`);
    return r.stdout + r.stderr;
};

function location(database, replacement) {
    const bytes = Buffer.from(database), old = Buffer.from(':Music:Control.wav', 'utf16le');
    const value = Buffer.from(replacement, 'utf16le'), at = bytes.indexOf(old);
    assert(at >= 40 && bytes.indexOf(old, at + 1) < 0, 'Expected exactly one synthetic track');
    let parents = 0;
    for (const tag of ['mhbd', 'mhsd', 'mhit', 'mhod']) {
        for (let p = bytes.indexOf(tag); p >= 0; p = bytes.indexOf(tag, p + 1)) {
            const length = bytes.readUInt32LE(p + 8);
            if (p <= at && at + old.length <= p + length && p + length <= bytes.length) {
                bytes.writeUInt32LE(length + value.length - old.length, p + 8);
                parents++;
                if (tag === 'mhod') {
                    assert.equal(bytes.readUInt32LE(p + 12), 2);
                    assert.equal(bytes.readUInt32LE(p + 28), old.length);
                    bytes.writeUInt32LE(value.length, p + 28);
                }
            }
        }
    }
    assert.equal(parents, 4);
    return Buffer.concat([bytes.subarray(0, at), value, bytes.subarray(at + old.length)]);
}

test('optional real Music menus: direct FLAC, WAV fallback and native error paths to raw DMA/FIFO', {
    skip: process.platform !== 'darwin' || required.some(name => !env[name]) ?
        'requires macOS afconvert plus the six documented local firmware/virtual-emulator variables' : false,
}, async t => {
    for (const name of required.filter(name => name !== 'VFLAC_TOOLCHAIN'))
        assert(fs.statSync(env[name]).isFile(), `${name} must be a regular file, never a device`);
    const temp = fs.mkdtempSync(path.join(tmpdir(), 'video-flac-menu-'));
    try {
        const out = name => path.join(temp, name);
        const pcm = Buffer.alloc(176400 * 4);
        for (let k = 0; k < 176400; k++) {
            pcm.writeInt16LE(Math.round(10000 * Math.sin(2 * Math.PI * 440 * k / 44100)), k * 4);
            pcm.writeInt16LE(Math.round(7000 * Math.sin(2 * Math.PI * 997 * k / 44100)), k * 4 + 2);
        }
        const reference = wav(pcm);
        fs.mkdirSync(out('seed/Music'), {recursive: true});
        fs.writeFileSync(out('seed/Music/Control.wav'), reference);
        run('/usr/bin/afconvert', ['-f', 'flac', '-d', 'flac',
            out('seed/Music/Control.wav'), out('Control.flac')]);
        const compressed = fs.readFileSync(out('Control.flac'));
        const sync = path.resolve(here, '../ipod-video-sync');
        run(env.CC || 'clang', ['-std=gnu11', '-O2', path.join(sync, 'host/host_sync.c'),
            path.join(sync, 'foldersync/libsync.c'), '-o', out('host-sync')]);
        const seedLog = run(out('host-sync'), [out('seed'), '--seed']);
        assert.match(seedLog, /rc=0 tracks=1 /);
        const database = fs.readFileSync(out('seed/iPod_Control/iTunes/iTunesDB'));
        const report = buildSourceProbe(env.VFLAC_APPLE_OSOS, out('build'), env.VFLAC_TOOLCHAIN);
        run(process.execPath, [path.resolve(here, '../ipod-video-marker/virtual-disk.mjs'),
            '--disk', env.VFLAC_MENU_DISK, '--osos', out('build/emulator-source.osos.bin'),
            '--output', out('base.img')]);
        const address = report.symbols.flac_source_diagnostics;
        const wheel = '@6s:touch,+100ms:press=select,+200ms:release,' +
            '@10s:touch,+100ms:press=select,+200ms:release,' +
            '@12s:touch,+100ms:rotate=+16,+300ms:release,' +
            '@14s:touch,+100ms:press=select,+200ms:release,' +
            '@17s:touch,+100ms:press=select,+200ms:release';
        for (const mode of ['flac', 'wav', 'damaged', 'unsupported']) await t.test(mode, () => {
            const root = out(mode), filename = mode === 'wav' ? 'Control.wav' : 'Control.flac';
            fs.mkdirSync(path.join(root, 'iPod_Control/Music/F00'), {recursive: true});
            fs.mkdirSync(path.join(root, 'iPod_Control/iTunes'), {recursive: true});
            const data = mode === 'wav' ? reference : Buffer.from(compressed);
            if (mode === 'damaged') data[data.length - 1] ^= 1;
            if (mode === 'unsupported') data[20] &= ~14;
            fs.writeFileSync(path.join(root, 'iPod_Control/Music/F00', filename), data);
            fs.writeFileSync(path.join(root, 'iPod_Control/iTunes/iTunesDB'),
                location(database, `:iPod_Control:Music:F00:${filename}`));
            const disk = out(`${mode}.img`), fifo = out(`${mode}.fifo`);
            fs.copyFileSync(out('base.img'), disk, fs.constants.COPYFILE_FICLONE);
            run(env.VFLAC_IPOD_BOOT, ['put-files', disk, root]);
            const log = run(env.VFLAC_FIFO_TRACE, ['3000000000', '--osos-from-disk',
                `--disk=${disk}`, '--disk-writable', '--boot-osos', `--flash=${env.VFLAC_MENU_NOR}`,
                '--sysinfo=0x02000000', '--bcm', '--pmu', '--until=28s', `--wheel=${wheel}`,
                '--rtc=2026-12-18T12:00:00', '--battery=100', `--audio-wav=${out(`${mode}.wav`)}`,
                `--dump-words=0x${address.toString(16)}:48`],
            {env: {...env, PCM_DIAG_FIFO_PATH: fifo}});
            assert.match(log, /LAB-RUN-COMPLETE/);
            const words = [...log.matchAll(/^word ([0-9a-f]+) ([0-9a-f]+)$/gm)]
                .filter(m => parseInt(m[1], 16) >= address && parseInt(m[1], 16) < address + 48)
                .map(m => parseInt(m[2], 16));
            assert.equal(words.length, 12, log);
            const raw = fs.readFileSync(fifo), match = raw.indexOf(pcm);
            const error = mode === 'damaged' ? -7 : mode === 'unsupported' ? -4 : 0;
            assert.equal(words[4], error >>> 0, log);
            if (!error) assert(match >= 0, 'The entire reference must reach native FIFO contiguously');
            else {
                assert.equal(match, -1);
                assert(words[3] > 0 && words[0] > 0, log);
                if (mode === 'unsupported') assert.equal(raw.indexOf(pcm.subarray(0, 8192)), -1);
            }
            if (mode === 'wav') assert(words.every(n => n === 0), 'WAV must bypass the adapter');
            else assert(words[0] >= words[9] && words[0] - words[9] <= 2, log);
            const clock = /(\d+) frames kept/.exec(log);
            assert(clock, 'Missing separate clock-validated sink diagnostics');
            t.diagnostic(JSON.stringify({mode, pcmBytes: pcm.length, pcmSha256: sha256(pcm),
                completePcmOffset: match, nativeError: error,
                clockValidatedFrames: Number(clock[1]),
                firmwareSha256: report.sha256, payloadBytes: report.payloadBytes,
                sourceBytes: words[5], allocations: words[0], deletions: words[9]}));
            fs.rmSync(disk);
        });
    } finally {
        fs.rmSync(temp, {recursive: true, force: true});
    }
});
