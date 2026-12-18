// SPDX-License-Identifier: GPL-3.0-only
// Album art (vart.c) on the host: covers from folder images and from songs' tags written as an
// ArtworkDB Apple's 1.3 reads, only new and changed covers read, slots in use never overwritten,
// iTunes's art kept, an interrupted replace finished. Runs host/host_art.c (the streaming music
// sync, then the art step) on generated drives. Needs clang (LLVM-MinGW on Windows).
//   node --test art.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { after, before, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { coverJpeg, paintCover } from './sample-covers.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const foldersync = path.join(here, 'foldersync');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'vart-'));
const exe = path.join(work, process.platform === 'win32' ? 'host-art.exe' : 'host-art');

function run(cmd, args) {
    const r = spawnSync(cmd, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (r.error) throw r.error;
    return r;
}

before(() => {
    const r = run('clang', ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
        '-Wno-unknown-warning-option', '-Wno-unused-but-set-global', path.join(here, 'host', 'host_art.c'), path.join(here, 'vart.c'),
        path.join(foldersync, 'rbjpeg.c'), path.join(foldersync, 'dither565.c'), '-o', exe]);
    assert.equal(r.status, 0, r.stderr);
});
after(() => { if (!process.env.VART_KEEP) fs.rmSync(work, { recursive: true, force: true }); else console.log(work); });

function samples(dir, ...args) {
    const r = run(process.execPath, [path.join(here, 'make-samples.mjs'), path.join(dir, 'Music'), ...args]);
    assert.equal(r.status, 0, r.stderr);
    fs.mkdirSync(path.join(dir, 'Revision', 'Data', 'Extensions', 'foldersync'), { recursive: true });
}
const artDir = root => path.join(root, 'iPod_Control', 'Artwork');
const itdb = root => path.join(root, 'iPod_Control', 'iTunes', 'iTunesDB');

/** The music sync and the art step; the art step's counts as numbers. */
function sync(root, ...extra) {
    const r = run(exe, [root, '--load', ...extra]);
    const art = /^art (.*)$/m.exec(r.stdout), load = /^load current=(\d) flagged=(\d+)$/m.exec(r.stdout);
    assert(art, `no art line (status ${r.status}): ${r.stdout}${r.stderr}`);
    const out = Object.fromEntries([...art[1].matchAll(/(\w+)=(-?\d+)/g)].map(m => [m[1], Number(m[2])]));
    out.msg = /msg=(.*)$/.exec(art[1])[1];
    out.current = Number(load[1]);
    out.flagged = Number(load[2]);
    return out;
}

// ---- Apple's side: the ArtworkDB as 1.3's parser (0xafd5c) reads it ----
const u32 = (b, o) => b.readUInt32LE(o), u16 = (b, o) => b.readUInt16LE(o), tag = (b, o) => b.toString('latin1', o, o + 4);
function artworkDB(root) {
    const db = fs.readFileSync(path.join(artDir(root), 'ArtworkDB'));
    assert.equal(tag(db, 0), 'mhfd');
    assert.equal(u32(db, 8), db.length, 'mhfd length is the file size');
    assert.equal(u32(db, 12), 0, 'mhfd + 0xc must be 0');
    const out = { db, images: [], sets: [], files: [] };
    let off = u32(db, 4);
    for (let i = 0; i < u32(db, 0x14); i++) {
        assert.equal(tag(db, off), 'mhsd');
        const shl = u32(db, off + 4), stl = u32(db, off + 8), type = u16(db, off + 12), end = off + stl;
        assert(shl >= 0x60 && end <= db.length);
        out.sets.push({ type, bytes: db.subarray(off, end) });
        if (type === 1) {
            const l = off + shl;
            assert.equal(tag(db, l), 'mhli');
            let q = l + u32(db, l + 4);
            for (let k = 0; k < u32(db, l + 8); k++) {
                assert.equal(tag(db, q), 'mhii');
                const ihl = u32(db, q + 4), itl = u32(db, q + 8);
                assert(ihl >= 0x98 && q + itl <= end);
                const img = { id: u32(db, q + 0x10), dbid: db.readBigUInt64LE(q + 0x14), ours: ihl >= 0xb0 && u32(db, q + 0x98) === 0x52415356,
                    bytes: db.subarray(q, q + itl), thumbs: [] };
                let p = q + ihl;
                for (let c = 0; c < u32(db, q + 12); c++) {
                    assert.equal(tag(db, p), 'mhod');
                    const mhl = u32(db, p + 4), mtl = u32(db, p + 8);
                    if (u16(db, p + 12) === 2) {
                        const n = p + mhl, nm = n + u32(db, n + 4);
                        assert.equal(tag(db, n), 'mhni');
                        assert.equal(tag(db, nm), 'mhod');
                        assert.equal(u16(db, nm + 12), 3);
                        assert.equal(db[nm + 0x1c], 2, 'UTF-16 file name');
                        const t = { fmt: u32(db, n + 0x10), offset: u32(db, n + 0x14), size: u32(db, n + 0x18), h: u16(db, n + 0x20), w: u16(db, n + 0x22),
                            file: db.toString('utf16le', nm + 0x24, nm + 0x24 + u32(db, nm + 0x18)) };
                        assert.equal(0x24 + u32(db, nm + 0x18) + db[nm + 15], u32(db, nm + 8), 'name, then its padding');
                        img.thumbs.push(t);
                    }
                    p += mtl;
                }
                out.images.push(img);
                q += itl;
            }
        }
        if (type === 3) {
            const l = off + shl;
            let q = l + u32(db, l + 4);
            for (let k = 0; k < u32(db, l + 8); k++) { out.files.push(u32(db, q + 0x10)); q += u32(db, q + 8); }
        }
        off = end;
    }
    assert.equal(off, db.length, 'the sets cover the file');
    return out;
}
/** A thumbnail's pixels: RGB565 little-endian, read from its .ithmb. */
function pixels(root, t) {
    const f = path.join(artDir(root), t.file.replace(/^:/, ''));
    assert(fs.statSync(f).size >= t.offset + t.size, `${t.file} holds the thumbnail`);
    const fd = fs.openSync(f, 'r'), b = Buffer.alloc(t.size);
    fs.readSync(fd, b, 0, t.size, t.offset);
    fs.closeSync(fd);
    return b;
}
/** Mean difference (0..255) between a thumbnail and the painted cover `name`. */
function distance(px, side, name) {
    const ref = paintCover(name, 200, 200), k = 200 / side;
    let s = 0;
    for (let y = 0; y < side; y++) for (let x = 0; x < side; x++) {
        const v = px.readUInt16LE((y * side + x) * 2), o = (Math.floor(y * k + k / 2) * 200 + Math.floor(x * k + k / 2)) * 3;
        s += Math.abs(((v >> 11) & 31) * 255 / 31 - ref[o]) + Math.abs(((v >> 5) & 63) * 255 / 63 - ref[o + 1]) + Math.abs((v & 31) * 255 / 31 - ref[o + 2]);
    }
    return s / (side * side * 3);
}

// ---- the iTunesDB's tracks: dbid, location, header (stream.test.mjs's reader) ----
function tracks(root) {
    const buf = fs.readFileSync(itdb(root)), out = [];
    for (let o = u32(buf, 4); o < buf.length; o += u32(buf, o + 8)) {
        if (u32(buf, o + 12) !== 1) continue;
        const lt = o + u32(buf, o + 4);
        let p = lt + u32(buf, lt + 4);
        for (let k = 0; k < u32(buf, lt + 8); k++) {
            const t = { at: p, hl: u32(buf, p + 4), tl: u32(buf, p + 8), dbid: buf.readBigUInt64LE(p + 0x70), section: o, header: buf.subarray(p, p + u32(buf, p + 4)) };
            for (let m = p + t.hl; m < p + t.tl; m += u32(buf, m + 8))
                if (u32(buf, m + 12) === 2) t.location = buf.toString('utf16le', m + 40, m + 40 + u32(buf, m + 28));
            out.push(t);
            p += t.tl;
        }
    }
    return out;
}
const album = t => t.location.split(':').slice(0, -1).join('/');

/** The cover each of our songs shows: album folder -> painted name of the best match. */
function shown(root, names) {
    const art = artworkDB(root), byDbid = new Map(art.images.map(i => [i.dbid, i])), out = {};
    for (const t of tracks(root).filter(t => /^:Music:/i.test(t.location))) {
        const img = byDbid.get(t.dbid);
        if (!img) { out[album(t)] ??= null; continue; }
        assert(img.ours);
        const [s, l] = [img.thumbs.find(x => x.fmt === 1028), img.thumbs.find(x => x.fmt === 1029)];
        assert.deepEqual([s.w, s.h, s.size, l.w, l.h, l.size], [100, 100, 20000, 200, 200, 80000]);
        assert.equal(s.offset / 20000, l.offset / 80000, 'both sizes in the same slot');
        const best = names.map(n => [n, distance(pixels(root, l), 200, n)]).sort((a, b) => a[1] - b[1])[0];
        assert(best[1] < 8, `${album(t)}: closest cover ${best[0]} is ${best[1].toFixed(1)} away`);
        assert(distance(pixels(root, s), 100, best[0]) < 8, `${album(t)}: the 100 x 100 thumbnail`);
        const prev = out[album(t)];
        assert(prev === undefined || prev.name === best[0], 'one cover per album');
        out[album(t)] = { name: best[0], slot: l.offset / 80000 };
    }
    return out;
}

const COVERS = ['First Canvas', 'Second Canvas', 'Tiles', 'Spectrum', 'Outline', 'Outline back', 'Layers', 'Layers cover',
    'First Canvas v2', 'Blank Wall', 'Cover Story', 'Late Cover'];

test('covers from folder images and from songs\' tags, one image per song; nothing read again', () => {
    const root = path.join(work, 'art');
    samples(root, '--batch', 'art');
    const first = sync(root, '--seed');
    assert.deepEqual([first.rc, first.albums, first.art, first.made, first.failed, first.none, first.tracks, first.wrote],
        [0, 7, 6, 6, 0, 1, 9, 1], first.msg);
    assert.deepEqual([first.current, first.flagged], [1, 9]);
    const art = artworkDB(root);
    assert.deepEqual(art.sets.map(s => s.type), [1, 2, 3]);
    assert.deepEqual(art.files, [1028, 1029]);
    assert.equal(art.images.length, 9);
    assert.equal(new Set(art.images.map(i => i.id)).size, 9, 'image ids are unique');
    const covers = shown(root, COVERS);
    assert.deepEqual(Object.fromEntries(Object.entries(covers).map(([k, v]) => [k, v && v.name])), {
        '/Music/Sample Painter/First Canvas': 'First Canvas',      // cover.jpg
        '/Music/Sample Painter/Second Canvas': 'Second Canvas',    // the folder's only other .jpg
        '/Music/Example Mosaic/Tiles': 'Tiles',                    // ID3v2.3 APIC
        '/Music/Demo Prism/Spectrum': 'Spectrum',                  // MP4 covr
        '/Music/Test Sketch/Outline': 'Outline',                   // Folder.JPG, not back.jpg
        '/Music/Trial Studio/Layers': 'Layers',                    // ID3v2.4 APIC: its cover.jpg is progressive
        '/Music/Mock Gallery/Blank Wall': null,
    });
    // the iTunesDB is the music sync's: has-artwork comes from the flag list at load time
    for (const t of tracks(root)) assert.equal(t.header[0xa4], 0);
    const db = fs.readFileSync(path.join(artDir(root), 'ArtworkDB')), itunes = fs.readFileSync(itdb(root));
    const again = sync(root);
    assert.deepEqual([again.rc, again.made, again.wrote, again.art, again.tracks, again.flagged], [0, 0, 0, 6, 9, 9]);
    assert(fs.readFileSync(path.join(artDir(root), 'ArtworkDB')).equals(db));
    assert(fs.readFileSync(itdb(root)).equals(itunes));
});

test('a library without covers: no ArtworkDB, the list written, and the next run reads nothing', () => {
    const root = path.join(work, 'plain');
    samples(root, '--batch', '1');
    const first = sync(root, '--seed');
    assert.deepEqual([first.rc, first.albums, first.art, first.none, first.wrote, first.current, first.flagged], [0, 2, 0, 2, 0, 1, 0], first.msg);
    assert(!fs.existsSync(path.join(artDir(root), 'ArtworkDB')));
    assert(fs.existsSync(path.join(artDir(root), 'MusicFolderSync.art')));
    const again = sync(root);
    assert.deepEqual([again.rc, again.made, again.wrote, again.current], [0, 0, 0, 1]);
    assert(again.peak < 4096, 'the listing and the last run agree: nothing read');
});

test('only new and changed covers are read, never into a slot the ArtworkDB in place uses', () => {
    const root = path.join(work, 'changes');
    samples(root, '--batch', 'art');
    sync(root, '--seed');
    const before = shown(root, COVERS), ithmb = f => fs.readFileSync(path.join(artDir(root), f));
    const slotBytes = (f, size, slot) => ithmb(f).subarray(slot * size, (slot + 1) * size);
    const oldFirst = slotBytes('F1029_50.ithmb', 80000, before['/Music/Sample Painter/First Canvas'].slot);
    const m = path.join(root, 'Music');
    fs.writeFileSync(path.join(m, 'Sample Painter', 'First Canvas', 'cover.jpg'), coverJpeg('First Canvas v2'));
    fs.writeFileSync(path.join(m, 'Mock Gallery', 'Blank Wall', 'cover.jpg'), coverJpeg('Blank Wall'));
    fs.rmSync(path.join(m, 'Test Sketch'), { recursive: true });
    const second = sync(root);
    assert.deepEqual([second.rc, second.albums, second.made, second.art, second.none, second.tracks, second.wrote], [0, 6, 2, 6, 0, 9, 1], second.msg);
    const now = shown(root, COVERS);
    assert.equal(now['/Music/Sample Painter/First Canvas'].name, 'First Canvas v2');
    assert.equal(now['/Music/Mock Gallery/Blank Wall'].name, 'Blank Wall');
    assert.equal(now['/Music/Test Sketch/Outline'], undefined);
    // the slots the old ArtworkDB used stayed as they were; the new covers went past them
    const taken = new Set(Object.values(before).filter(Boolean).map(v => v.slot));
    for (const k of ['/Music/Sample Painter/First Canvas', '/Music/Mock Gallery/Blank Wall']) assert(!taken.has(now[k].slot));
    assert(slotBytes('F1029_50.ithmb', 80000, before['/Music/Sample Painter/First Canvas'].slot).equals(oldFirst));
    for (const [k, v] of Object.entries(before)) if (v && now[k] && k !== '/Music/Sample Painter/First Canvas') assert.equal(now[k].slot, v.slot);
    // the next cover takes a slot that no image uses any more, and the files do not grow
    const size = ithmb('F1029_50.ithmb').length;
    fs.mkdirSync(path.join(m, 'Late Band', 'Cover Story'), { recursive: true });
    fs.copyFileSync(path.join(m, 'Mock Gallery', 'Blank Wall', '01 Empty Frame.mp3'), path.join(m, 'Late Band', 'Cover Story', '01 Late Song.mp3'));
    fs.writeFileSync(path.join(m, 'Late Band', 'Cover Story', 'front.jpeg'), coverJpeg('Cover Story'));
    const third = sync(root);
    assert.deepEqual([third.made, third.art, third.tracks, third.wrote], [1, 7, 10, 1], third.msg);
    const last = shown(root, COVERS);
    assert.equal(last['/Music/Late Band/Cover Story'].name, 'Cover Story');
    assert(!new Set(Object.entries(now).filter(([, v]) => v).map(([, v]) => v.slot)).has(last['/Music/Late Band/Cover Story'].slot));
    assert.equal(ithmb('F1029_50.ithmb').length, size);
});

test('a cover that cannot be read is not read again until it changes', () => {
    const root = path.join(work, 'unreadable');
    samples(root, '--batch', 'art');
    // Layers without its tagged picture: only the progressive cover.jpg is left
    const song = path.join(root, 'Music', 'Trial Studio', 'Layers', '01 Fallback.mp3');
    fs.copyFileSync(path.join(root, 'Music', 'Mock Gallery', 'Blank Wall', '01 Empty Frame.mp3'), song);
    const first = sync(root, '--seed');
    assert.deepEqual([first.made, first.failed, first.art], [5, 1, 5]);
    fs.writeFileSync(path.join(root, 'Music', 'Mock Gallery', 'Blank Wall', 'cover.jpg'), coverJpeg('Blank Wall'));
    const second = sync(root);
    assert.deepEqual([second.made, second.failed, second.art], [1, 1, 6], 'only Blank Wall read');
    fs.writeFileSync(path.join(root, 'Music', 'Trial Studio', 'Layers', 'cover.jpg'), coverJpeg('Late Cover'));
    const third = sync(root);
    assert.deepEqual([third.made, third.failed, third.art], [1, 0, 7]);
    assert.equal(shown(root, COVERS)['/Music/Trial Studio/Layers'].name, 'Late Cover');
});

// ---- iTunes's art: a track of iTunes's own with its image and thumbnails ----
function retarget(root, match, to) {
    const file = itdb(root), buf = fs.readFileSync(file);
    const t = tracks(root).find(t => t.location?.includes(match));
    let loc;
    for (let m = t.at + t.hl; m < t.at + t.tl; m += u32(buf, m + 8)) if (u32(buf, m + 12) === 2) loc = m;
    const text = Buffer.from(to, 'utf16le'), mhod = Buffer.alloc(40 + text.length), len = u32(buf, loc + 8);
    buf.copy(mhod, 0, loc, loc + 40);
    mhod.writeUInt32LE(40 + text.length, 8);
    mhod.writeUInt32LE(text.length, 28);
    text.copy(mhod, 40);
    const delta = mhod.length - len, out = Buffer.concat([buf.subarray(0, loc), mhod, buf.subarray(loc + len)]);
    out.writeUInt32LE(t.tl + delta, t.at + 8);
    out.writeUInt32LE(out.readUInt32LE(t.section + 8) + delta, t.section + 8);
    out.writeUInt32LE(out.length, 8);
    out[t.at + 0xa4] = 1;                                   // iTunes sets has-artwork itself
    fs.writeFileSync(file, out);
    return t.dbid;
}
function itunesArtworkDB(root, dbid) {
    const le = (n, v) => { const b = Buffer.alloc(n); if (n === 2) b.writeUInt16LE(v); else b.writeUInt32LE(v); return b; };
    const chunk = (magic, hl, fill) => { const b = Buffer.alloc(hl); b.write(magic, 0, 'latin1'); b.writeUInt32LE(hl, 4); fill?.(b); return b; };
    const total = (b, ...kids) => { const c = Buffer.concat([b, ...kids]); c.writeUInt32LE(c.length, 8); return c; };
    const name = s => { const t = Buffer.from(s, 'utf16le'), pad = (4 - t.length % 4) % 4;
        return total(chunk('mhod', 0x18, b => { b.writeUInt16LE(3, 12); b[15] = pad; }), le(4, t.length), Buffer.from([2, 0, 0, 0, 0, 0, 0, 0]), t, Buffer.alloc(pad)); };
    const thumb = (fmt, side) => total(chunk('mhod', 0x18, b => b.writeUInt16LE(2, 12)), total(chunk('mhni', 0x4c, b => {
        b.writeUInt32LE(1, 12); b.writeUInt32LE(fmt, 0x10); b.writeUInt32LE(0, 0x14); b.writeUInt32LE(side * side * 2, 0x18);
        b.writeUInt16LE(side, 0x20); b.writeUInt16LE(side, 0x22); }), name(`:F${fmt}_1.ithmb`)));
    const mhii = total(chunk('mhii', 0x98, b => { b.writeUInt32LE(2, 12); b.writeUInt32LE(100, 0x10); b.writeBigUInt64LE(dbid, 0x14); b.writeUInt32LE(4321, 0x30); }),
        thumb(1028, 100), thumb(1029, 200));
    const list = (magic, n, ...kids) => Buffer.concat([chunk(magic, 0x5c, b => b.writeUInt32LE(n, 8)), ...kids]);
    const set = (type, ...kids) => total(chunk('mhsd', 0x60, b => b.writeUInt16LE(type, 12)), ...kids);
    const mhif = (fmt, size) => total(chunk('mhif', 0x7c, b => { b.writeUInt32LE(fmt, 0x10); b.writeUInt32LE(size, 0x14); }));
    const mhfd = chunk('mhfd', 0x84, b => { b.writeUInt32LE(2, 0x10); b.writeUInt32LE(3, 0x14); b.writeUInt32LE(101, 0x1c); b.writeUInt32LE(0x11223344, 0x24); });
    const db = total(mhfd, set(1, list('mhli', 1, mhii)), set(2, list('mhla', 0)), set(3, list('mhlf', 2, mhif(1028, 20000), mhif(1029, 80000))));
    fs.mkdirSync(artDir(root), { recursive: true });
    fs.writeFileSync(path.join(artDir(root), 'ArtworkDB'), db);
    fs.writeFileSync(path.join(artDir(root), 'F1028_1.ithmb'), Buffer.alloc(20000, 0x1f));
    fs.writeFileSync(path.join(artDir(root), 'F1029_1.ithmb'), Buffer.alloc(80000, 0xe0));
    return mhii;
}

test("iTunes's images, thumbnails and database fields are kept", () => {
    const root = path.join(work, 'itunes');
    samples(root, '--batch', 'art');
    sync(root, '--seed');
    fs.rmSync(artDir(root), { recursive: true });
    // Outline's song becomes iTunes's: its file under iPod_Control\Music, its art iTunes's
    fs.mkdirSync(path.join(root, 'iPod_Control', 'Music', 'F00'), { recursive: true });
    fs.renameSync(path.join(root, 'Music', 'Test Sketch', 'Outline', '01 Outline.mp3'), path.join(root, 'iPod_Control', 'Music', 'F00', 'OUTL.mp3'));
    const dbid = retarget(root, 'Outline.mp3', ':iPod_Control:Music:F00:OUTL.mp3');
    const mhii = itunesArtworkDB(root, dbid);
    const head = tracks(root).find(t => t.dbid === dbid).header;
    const r = sync(root);
    assert.deepEqual([r.rc, r.foreign, r.art, r.tracks, r.wrote], [0, 1, 5, 8, 1], r.msg);
    const art = artworkDB(root);
    assert.equal(art.images.filter(i => !i.ours).length, 1);
    assert(art.images.find(i => !i.ours).bytes.equals(mhii), "iTunes's image is copied byte for byte");
    assert(!art.images.some(i => i.ours && i.id === 100), 'ours take other ids');
    assert.equal(art.db.readUInt32LE(0x24), 0x11223344, "iTunes's header fields are kept");
    assert(art.db.readUInt32LE(0x1c) > Math.max(...art.images.map(i => i.id)), 'next id past every image');
    assert(fs.readFileSync(path.join(artDir(root), 'F1028_1.ithmb')).equals(Buffer.alloc(20000, 0x1f)));
    assert(fs.readFileSync(path.join(artDir(root), 'F1029_1.ithmb')).equals(Buffer.alloc(80000, 0xe0)));
    assert(tracks(root).find(t => t.dbid === dbid).header.equals(head), "iTunes's track is unchanged");
    const again = sync(root);
    assert.deepEqual([again.made, again.wrote, again.foreign], [0, 0, 1]);
});

test('a replace cut short is finished, and a backup alone is put back', () => {
    const root = path.join(work, 'recover');
    samples(root, '--batch', 'art');
    sync(root, '--seed');
    const a = artDir(root), db = fs.readFileSync(path.join(a, 'ArtworkDB'));
    // cut short between the renames: .new and .old, no ArtworkDB
    fs.renameSync(path.join(a, 'ArtworkDB'), path.join(a, 'ArtworkDB.new'));
    fs.writeFileSync(path.join(a, 'ArtworkDB.old'), Buffer.from('an older database'));
    const finished = sync(root);
    assert.deepEqual([finished.rc, finished.recovered, finished.made], [0, 2, 0], finished.msg);
    assert(fs.readFileSync(path.join(a, 'ArtworkDB')).equals(db));
    assert(!fs.existsSync(path.join(a, 'ArtworkDB.new')));
    assert(!fs.existsSync(path.join(a, 'ArtworkDB.old')));
    // only the backup
    fs.renameSync(path.join(a, 'ArtworkDB'), path.join(a, 'ArtworkDB.old'));
    const back = sync(root);
    assert.deepEqual([back.rc, back.recovered, back.made, back.art], [0, 3, 0, 6], back.msg);
    assert(fs.readFileSync(path.join(a, 'ArtworkDB')).equals(db));
    // a damaged ArtworkDB is replaced, the thumbnails still in its slots read again
    fs.writeFileSync(path.join(a, 'ArtworkDB'), db.subarray(0, 300));
    const damaged = sync(root);
    assert.deepEqual([damaged.rc, damaged.made, damaged.art, damaged.wrote], [0, 6, 6, 1], damaged.msg);
    artworkDB(root);
});

test('1,500 songs in 150 albums: every song its cover, in under 2 MiB of scratch', () => {
    const root = path.join(work, 'large');
    samples(root, '--large', '1500', '--art');
    const r = sync(root, '--seed', '--art-mem', String(2 << 20));
    assert.deepEqual([r.rc, r.albums, r.art, r.made, r.tracks, r.flagged], [0, 150, 150, 150, 1500, 1500], r.msg);
    assert(r.peak < 2 << 20);
    const art = artworkDB(root);
    assert.equal(art.images.length, 1500);
    const again = sync(root, '--art-mem', String(2 << 20));
    assert.deepEqual([again.made, again.wrote], [0, 0]);
});
