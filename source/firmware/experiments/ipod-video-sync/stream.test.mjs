// SPDX-License-Identifier: GPL-3.0-only
// The Video's streaming update (vstream.c) against libsync's ls_sync, byte for byte: both engines
// run on copies of the same generated drive with the same dbid seed and clock, and must write the
// same iTunesDB and report the same counts. Needs clang (LLVM-MinGW on Windows).
//   node --test stream.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { after, before, test } from 'node:test';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'vstream-'));
const exe = path.join(work, process.platform === 'win32' ? 'host-stream.exe' : 'host-stream');
const NOW = '1700000000';
const RNG = '0123456789abcdef';

function run(cmd, args) {
    const r = spawnSync(cmd, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (r.error) throw r.error;
    return r;
}

before(() => {
    const r = run('clang', ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
        '-Wno-unknown-warning-option', '-Wno-unused-but-set-global', path.join(here, 'host', 'host_stream.c'), '-o', exe]);
    assert.equal(r.status, 0, r.stderr);
});
after(() => { if (!process.env.VSTREAM_KEEP) fs.rmSync(work, { recursive: true, force: true }); else console.log(work); });

function samples(dir, ...args) {
    const r = run(process.execPath, [path.join(here, 'make-samples.mjs'), path.join(dir, 'Music'), ...args]);
    assert.equal(r.status, 0, r.stderr);
    // libsync's state file (the device build keeps it beside the database): with it, entries the
    // Music app left without markers are kept rather than rebuilt
    fs.mkdirSync(path.join(dir, 'Revision', 'Data', 'Extensions', 'foldersync'), { recursive: true });
}
const copy = (from, to) => fs.cpSync(from, to, { recursive: true, preserveTimestamps: true });
const db = root => path.join(root, 'iPod_Control', 'iTunes', 'iTunesDB');

/** Runs one engine; returns its counts line without the engine-specific fields. */
function sync(root, engine, rng, ...extra) {
    const r = run(exe, [root, '--engine', engine, '--rng', rng, '--now', NOW, ...extra]);
    const line = r.stdout.trim();
    assert.match(line, /^rc=/, `${engine} (status ${r.status}): ${r.stdout}${r.stderr}`);
    return { line: line.replace(/ engine=\S+/, '').replace(/ touched=\d+/, ''), touched: Number(/touched=(\d+)/.exec(line)[1]) };
}

let n = 0;
/** Both engines on copies of `base` (left as it was); returns the libsync copy for the next step.
 *  Each step gets its own dbid seed, as the device's syncs do (a repeated one repeats dbids). */
function compare(base, { lsMem = [], streamMem = [], expect } = {}) {
    const a = path.join(work, `ls-${++n}`), b = path.join(work, `st-${n}`);
    const rng = ((BigInt(n) * 0x9e3779b97f4a7c15n + 0x0123456789abcdefn) & 0xffffffffffffffffn).toString(16).padStart(16, '0');
    copy(base, a);
    copy(base, b);
    const ra = sync(a, 'ls', rng, ...lsMem), rb = sync(b, 'stream', rng, ...streamMem);
    assert.equal(rb.line, ra.line);
    if (expect) assert.match(ra.line, expect);
    assert(fs.readFileSync(db(a)).equals(fs.readFileSync(db(b))), 'databases differ');
    const names = dir => fs.readdirSync(path.join(dir, 'iPod_Control', 'iTunes')).sort();
    assert.deepEqual(names(b), names(a));
    return { root: a, stream: rb };
}

// ---- small iTunesDB edits, as other software leaves databases ----
function tracks(buf) {
    const out = [];
    for (let o = buf.readUInt32LE(4); o < buf.length; o += buf.readUInt32LE(o + 8)) {
        if (buf.readUInt32LE(o + 12) !== 1) continue;
        const lt = o + buf.readUInt32LE(o + 4);
        let p = lt + buf.readUInt32LE(lt + 4);
        for (let k = 0; k < buf.readUInt32LE(lt + 8); k++) {
            out.push({ at: p, hl: buf.readUInt32LE(p + 4), tl: buf.readUInt32LE(p + 8), section: o });
            p += buf.readUInt32LE(p + 8);
        }
    }
    return out;
}
function location(buf, t) {
    for (let o = t.at + t.hl; o < t.at + t.tl; o += buf.readUInt32LE(o + 8))
        if (buf.readUInt32LE(o + 12) === 2) return { at: o, len: buf.readUInt32LE(o + 8), text: buf.toString('utf16le', o + 40, o + 40 + buf.readUInt32LE(o + 28)) };
    return null;
}
/** Points the track whose location contains `match` at an iTunes path (iTunes's own tracks). */
function retarget(file, match, to) {
    const buf = fs.readFileSync(file);
    const t = tracks(buf).find(t => location(buf, t)?.text.includes(match));
    const loc = location(buf, t), text = Buffer.from(to, 'utf16le');
    const mhod = Buffer.alloc(40 + text.length);
    buf.copy(mhod, 0, loc.at, loc.at + 40);
    mhod.writeUInt32LE(40 + text.length, 8);
    mhod.writeUInt32LE(text.length, 28);
    text.copy(mhod, 40);
    const delta = mhod.length - loc.len;
    const out = Buffer.concat([buf.subarray(0, loc.at), mhod, buf.subarray(loc.at + loc.len)]);
    out.writeUInt32LE(t.tl + delta, t.at + 8);
    out.writeUInt32LE(out.readUInt32LE(t.section + 8) + delta, t.section + 8);
    out.writeUInt32LE(out.length, 8);
    fs.writeFileSync(file, out);
}
function edit(file, fn) {
    const buf = fs.readFileSync(file);
    fn(buf, tracks(buf));
    fs.writeFileSync(file, buf);
}
function swapFirstTwo(file) {
    const buf = fs.readFileSync(file);
    const [x, y] = tracks(buf);
    const out = Buffer.concat([buf.subarray(0, x.at), buf.subarray(y.at, y.at + y.tl),
        buf.subarray(x.at, x.at + x.tl), buf.subarray(y.at + y.tl)]);
    fs.writeFileSync(file, out);
}
function playCounts(root, count, perTrack) {
    const el = 0x1c, b = Buffer.alloc(0x60 + el * count);
    b.write('mhdp', 0); b.writeUInt32LE(0x60, 4); b.writeUInt32LE(el, 8); b.writeUInt32LE(count, 12);
    for (let i = 0; i < count; i++) {
        const [plays, last, rating] = perTrack(i);
        b.writeUInt32LE(plays, 0x60 + i * el); b.writeUInt32LE(last, 0x60 + i * el + 4);
        b.writeUInt32LE(rating, 0x60 + i * el + 12);
    }
    fs.writeFileSync(path.join(root, 'iPod_Control', 'iTunes', 'Play Counts'), b);
}

test('a first sync, additions, no change, a changed file, a rename and a removal', () => {
    const base = path.join(work, 'base');
    samples(base, '--batch', '1');
    run(exe, [base, '--seed', '--engine', 'ls', '--rng', RNG, '--now', NOW, '--db-out', path.join(work, 'unused')]);
    let lib = compare(base, { expect: /added=3 .*wrote=1/ }).root;
    samples(lib, '--batch', '2');
    lib = compare(lib, { expect: /added=2 .*wrote=1/ }).root;
    compare(lib, { expect: /kept=5 .*wrote=0/ });
    const song = path.join(lib, 'Music', 'Demo Group', 'Demo Record', '02 Demo Song Two.mp3');
    fs.appendFileSync(song, Buffer.alloc(417));
    lib = compare(lib, { expect: /updated=1 .*wrote=1/ }).root;
    fs.renameSync(path.join(lib, 'Music', 'Sample Artist', 'Sample Album', '01 First Sample.mp3'),
        path.join(lib, 'Music', 'Sample Artist', 'Sample Album', '01 First Sample (moved).mp3'));
    lib = compare(lib, { expect: /renamed=1 .*wrote=1/ }).root;
    fs.rmSync(path.join(lib, 'Music', 'Example Band'), { recursive: true });
    compare(lib, { expect: /removed=1 .*wrote=1/ });
});

test("iTunes's tracks, Play Counts, Music app markers and an out-of-order list", () => {
    const base = path.join(work, 'base2');
    samples(base, '--batch', '1');
    samples(base, '--batch', '2');
    run(exe, [base, '--seed', '--engine', 'ls', '--rng', RNG, '--now', NOW]);
    // one track becomes iTunes's: its file under iPod_Control\Music
    const itunes = path.join(work, 'itunes');
    copy(base, itunes);
    fs.mkdirSync(path.join(itunes, 'iPod_Control', 'Music', 'F00'), { recursive: true });
    fs.renameSync(path.join(itunes, 'Music', 'Demo Group', 'Demo Record', '01 Demo Song.m4a'),
        path.join(itunes, 'iPod_Control', 'Music', 'F00', 'DEMO.m4a'));
    retarget(db(itunes), 'Demo Song.m4a', ':iPod_Control:Music:F00:DEMO.m4a');
    compare(itunes, { expect: /kept=4 .*wrote=0/ });
    samples(itunes, '--large', '12');
    const withItunes = compare(itunes, { expect: /added=12 .*wrote=1/ }).root;
    // Play Counts for every track, and a new song so the database is written
    playCounts(withItunes, 17, i => [i % 3, i ? 3700000000 + i : 0, (i % 5) * 20]);
    fs.copyFileSync(path.join(withItunes, 'Music', 'Sample Artist', 'Sample Album', '01 First Sample.mp3'),
        path.join(withItunes, 'Music', 'Sample Artist', 'Sample Album', '03 Third Sample.mp3'));
    compare(withItunes, { expect: /added=1 .*playcounts=1/ });
    // markers cleared as the Music app leaves them, and the first two entries swapped
    const marks = path.join(work, 'marks');
    copy(withItunes, marks);
    edit(db(marks), (buf, list) => list.slice(2, 6).forEach(t => buf.fill(0, t.at + 0x258, t.at + 0x268)));
    compare(marks, { expect: /musicapp=4/ });
    swapFirstTwo(db(marks));
    compare(marks, { expect: /reordered=1 .*wrote=1/ });
});

test('1,500 tracks in a quarter of the memory libsync needs, then additions and removals', () => {
    const base = path.join(work, 'large');
    samples(base, '--large', '1500');
    run(exe, [base, '--seed', '--engine', 'ls', '--rng', RNG, '--now', NOW, '--db-out', path.join(work, 'unused2')]);
    const first = compare(base, { streamMem: ['--mem', String(3 << 20)], expect: /added=1500 .*wrote=1/ });
    const lib = first.root;
    samples(lib, '--batch', '2');
    fs.rmSync(path.join(lib, 'Music', 'Sample Artist 0007'), { recursive: true });
    const second = compare(lib, { streamMem: ['--mem', String(3 << 20)], expect: /added=2 .*removed=10 .*wrote=1/ });
    assert(second.stream.touched < 3 << 20);
    assert(fs.statSync(db(lib)).size > 2 << 20, 'the database alone is larger than three quarters of the memory');
});
