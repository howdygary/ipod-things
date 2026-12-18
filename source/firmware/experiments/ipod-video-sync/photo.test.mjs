// SPDX-License-Identifier: GPL-3.0-only
// Photos (vphoto.c) on the host: JPEGs in Photos written as a Photo Database Apple's 1.3 reads,
// with thumbnails fitted, turned by their EXIF orientation and centred; only new and changed photos
// decoded, moved ones kept, slots in use never overwritten, iTunes's photos kept byte for byte,
// Hold honoured, a replace cut short finished. Runs host/host_photo.c on generated drives of
// synthetic photos (make-photos.mjs) and reads the result with photo-db.mjs. Needs clang.
//   node --test photo.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { after, before, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { batch, writeBatch, photoJpeg, paintPhoto, MARKERS } from './make-photos.mjs';
import { FORMATS, PHOTO_FORMATS, fitBox, meanRgb, readPhotoDb, readThumb, writePhotoLibrary } from './photo-db.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const foldersync = path.join(here, 'foldersync');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'vphoto-'));
const exe = path.join(work, process.platform === 'win32' ? 'host-photo.exe' : 'host-photo');

function run(cmd, args) {
    const r = spawnSync(cmd, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (r.error) throw r.error;
    return r;
}

before(() => {
    const r = run('clang', ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
        '-Wno-unknown-warning-option', '-Wno-unused-but-set-global', path.join(here, 'host', 'host_photo.c'), path.join(here, 'vphoto.c'),
        path.join(foldersync, 'rbjpeg.c'), path.join(foldersync, 'dither565.c'), '-o', exe]);
    assert.equal(r.status, 0, r.stderr);
});
after(() => { if (!process.env.VPHOTO_KEEP) fs.rmSync(work, { recursive: true, force: true }); else console.log(work); });

let drives = 0;
function drive(...names) {
    const root = path.join(work, `drive${++drives}`);
    const files = writeBatch(path.join(root, 'Photos'), names.flatMap(n => batch(n)));
    return { root, files };
}
const dbPath = root => path.join(root, 'Photos', 'Photo Database');
const thumbsDir = root => path.join(root, 'Photos', 'Thumbs');
const sha = file => createHash('sha256').update(fs.readFileSync(file)).digest('hex');

/** One run with the drive's start check (kept beside the drive, as the iPod keeps it). */
function sync(root, ...extra) {
    const r = run(exe, [root, '--check', `${root}.check`, ...extra]);
    assert(r.stdout.trim(), `no result (status ${r.status}): ${r.stderr}`);
    const out = JSON.parse(r.stdout);
    assert.equal(out.rc, 0, out.msg);
    return out;
}

/** FNV-1a 64 of a path below Photos, as vphoto.c keys a photo (ASCII letters in lower case). */
function keyOf(rel) {
    let h = 0xcbf29ce484222325n;
    for (const c of Buffer.from(rel.replace(/\\/g, '/').replace(/[A-Z]/g, ch => ch.toLowerCase()))) {
        h ^= BigInt(c);
        h = (h * 0x100000001b3n) & 0xffffffffffffffffn;
    }
    return h;
}

/** The database as Apple's parser reads it, with each of our images tied to its file. */
function photos(root, files = []) {
    const db = readPhotoDb(fs.readFileSync(dbPath(root)));
    const byKey = new Map(files.map(f => [keyOf(f.rel), f]));
    for (const im of db.images) {
        im.ours = im.headerLength >= 0xb8 && im.trailer.readUInt32LE(0) === 0x48505356;
        if (!im.ours) continue;
        im.key = im.trailer.readBigUInt64LE(4);
        im.slot = im.trailer.readUInt32LE(0x14);
        im.file = byKey.get(im.key);
    }
    return db;
}

/** Checks every thumbnail of an image of ours: fitted as libgpod fits it, and upright. */
function checkThumbs(root, im) {
    const f = im.file;
    assert(f, `image ${im.id} is not one of the files`);
    assert.deepEqual(im.thumbs.map(t => t.fmt), PHOTO_FORMATS);
    for (const t of im.thumbs) {
        const F = FORMATS[t.fmt], box = fitBox(f.width, f.height, F.w, F.h);
        assert.deepEqual({ hpad: t.hpad, vpad: t.vpad, width: t.width, height: t.height },
            { hpad: box.hpad, vpad: box.vpad, width: box.width, height: box.height }, `${f.rel} ${t.fmt}`);
        assert.equal(t.size, F.w * F.h * 2);
        if (t.fmt === 1036) continue;                     // too small for the corner squares
        const px = readThumb(root, t), s = Math.max(1, Math.floor(Math.min(box.w, box.h) / 12));
        const corner = { tl: [box.hpad, box.vpad], tr: [box.width - s, box.vpad], bl: [box.hpad, box.height - s], br: [box.width - s, box.height - s] };
        for (const [k, [x, y]] of Object.entries(corner)) {
            const got = meanRgb(px, F.w, x, y, s, s);
            assert(got.every((v, i) => Math.abs(v - MARKERS[k][i]) < 60), `${f.rel} ${t.fmt} ${k}: ${got} for ${MARKERS[k]}`);
        }
        if (box.vpad) assert.deepEqual(meanRgb(px, F.w, 0, 0, F.w, box.vpad), [0, 0, 0], 'black above');
        if (box.hpad) assert.deepEqual(meanRgb(px, F.w, 0, 0, box.hpad, F.h), [0, 0, 0], 'black at the left');
    }
}

/** vphoto.c's order of names: letters without case or Latin-1 accents, digit runs as numbers, other
 * letters by code point, and bytes when that finds them equal. */
const LATIN1 = 'aaaaaaaceeeeiiiidnooooo×ouuuuytsaaaaaaaceeeeiiiidnooooo÷ouuuuyty';
const fold = c => c >= 65 && c <= 90 ? c + 32 : c >= 0xc0 && c <= 0xff && c !== 0xd7 && c !== 0xf7 ? LATIN1.charCodeAt(c - 0xc0) : c;
const isDigit = ch => ch >= '0' && ch <= '9';
function natural(a, b) {
    const A = [...a], B = [...b];
    let i = 0, j = 0;
    while (i < A.length && j < B.length) {
        if (isDigit(A[i]) && isDigit(B[j])) {
            while (A[i] === '0') i++;
            while (B[j] === '0') j++;
            let x = '', y = '';
            while (i < A.length && isDigit(A[i])) x += A[i++];
            while (j < B.length && isDigit(B[j])) y += B[j++];
            if (x.length !== y.length) return x.length - y.length;
            if (x !== y) return x < y ? -1 : 1;
            continue;
        }
        const x = fold(A[i++].codePointAt(0)), y = fold(B[j++].codePointAt(0));
        if (x !== y) return x - y;
    }
    if (i < A.length || j < B.length) return i < A.length ? 1 : -1;
    return Buffer.compare(Buffer.from(a), Buffer.from(b));
}

test('first sync: albums by name, the Photo Library in order, thumbnails fitted and upright, others left out', () => {
    const { root, files } = drive('basic', 'orient', 'aspect', 'unicode', 'odd');
    const r = sync(root);
    const want = files.filter(f => f.expect === 'photo');
    assert.equal(r.photos, want.length + 4);            // the odd batch's progressive, damaged and 4-colour JPEGs
    assert.equal(r.added, want.length);
    assert.equal(r.ours, want.length);
    assert.deepEqual(r.skipped, { heic: 1, png: 1, progressive: 1, other: 1, large: 0, damaged: 2, limit: 0 });
    assert.deepEqual(r.names.map(n => `${n.path} ${n.why}`).sort(), ['Odd/Cut short.jpg damaged', 'Odd/Empty.jpg damaged',
        'Odd/Four colours.jpg other', 'Odd/Phone photo.HEIC heic', 'Odd/Screenshot.png png']);
    assert.equal(r.wrote, 1);
    assert.equal(r.commits, 2, 'a commit after 25 photos and one at the end');

    const db = photos(root, want);
    assert.equal(db.unknown2, 2);
    assert.deepEqual(db.files.map(f => f.fmt).sort(), [1015, 1024, 1036]);
    const ids = [...db.images.map(i => i.id), ...db.albums.map(a => a.id)];
    assert.equal(new Set(ids).size, ids.length, 'ids are unique');
    assert(db.nextId > Math.max(...ids));
    const albums = [...new Set(want.map(f => f.album).filter(Boolean))].sort(natural);
    const order = rels => rels.slice().sort(natural);
    assert.deepEqual(db.albums.map(a => [a.name, a.type]), [['Photo Library', 1], ...albums.map(n => [n, 2])]);
    const relOf = new Map(db.images.map(im => [im.id, im.file.rel]));
    const loose = want.filter(f => !f.album).map(f => f.rel);
    assert.deepEqual(db.albums[0].imageIds.map(id => relOf.get(id)),
        [...order(loose), ...albums.flatMap(n => order(want.filter(f => f.album === n).map(f => f.rel)))]);
    for (const a of db.albums.slice(1))
        assert.deepEqual(a.imageIds.map(id => relOf.get(id)), order(want.filter(f => f.album === a.name).map(f => f.rel)));
    for (const im of db.images) checkThumbs(root, im);
    assert.deepEqual(fs.readdirSync(thumbsDir(root)).sort(), ['F1015_50.ithmb', 'F1024_50.ithmb', 'F1036_50.ithmb']);
});

test('an unchanged Photos folder: nothing more read, the database and thumbnails stay byte for byte', () => {
    const { root } = drive('basic', 'aspect');
    sync(root);
    const before = [dbPath(root), ...fs.readdirSync(thumbsDir(root)).map(f => path.join(thumbsDir(root), f))].map(sha);
    const r = sync(root);
    assert.equal(r.listed, 1);
    assert.equal(r.wrote, 0);
    assert.equal(r.decoded, 0);
    assert.equal(r.ours, 13);
    assert.deepEqual([dbPath(root), ...fs.readdirSync(thumbsDir(root)).map(f => path.join(thumbsDir(root), f))].map(sha), before);
    // without the start check the database is still read and found the same: nothing written
    fs.rmSync(`${root}.check`);
    const again = sync(root);
    assert.equal(again.listed, 0);
    assert.equal(again.kept, 13);
    assert.equal(again.wrote, 0);
    assert.equal(sha(dbPath(root)), before[0]);
});

test('added, changed, moved, renamed and deleted photos: only new and changed ones decoded, slots in use kept', () => {
    const { root, files } = drive('basic', 'aspect');
    sync(root);
    const P = (...p) => path.join(root, 'Photos', ...p);
    const first = photos(root, files);
    const slotOf = new Map(first.images.map(im => [im.file.rel, im.slot]));
    const pixels = rel => readThumb(root, first.images.find(im => im.file.rel === rel).thumbs[2]);
    const keptPx = pixels('Aspect/Square.jpg');

    fs.writeFileSync(P('Gradients', 'Gradient 3.jpg'), photoJpeg('new/3', { width: 640, height: 480 }));
    fs.writeFileSync(P('New Album.jpg'), photoJpeg('new/loose', { width: 500, height: 500 }));
    fs.utimesSync(P('Gradients', 'Gradient 1.jpg'), 1767312000, 1767312000);      // touched: decoded again
    fs.renameSync(P('Aspect', '16x9.jpg'), P('Gradients', '16x9.jpg'));            // moved: kept
    fs.renameSync(P('Shapes'), P('Forms'));                                       // a renamed album: its photos moved
    fs.rmSync(P('Aspect', 'Panorama.jpg'));
    const r = sync(root);
    assert.deepEqual({ added: r.added, updated: r.updated, moved: r.moved, removed: r.removed, decoded: r.decoded },
        { added: 2, updated: 1, moved: 4, removed: 1, decoded: 3 });
    const now = files.filter(f => f.rel !== 'Aspect/Panorama.jpg').map(f => {
        let rel = f.rel === 'Aspect/16x9.jpg' ? 'Gradients/16x9.jpg' : f.rel.replace(/^Shapes\//, 'Forms/');
        return { ...f, rel, album: rel.includes('/') ? rel.split('/')[0] : null };
    }).concat([{ rel: 'Gradients/Gradient 3.jpg', width: 640, height: 480, album: 'Gradients' },
        { rel: 'New Album.jpg', width: 500, height: 500, album: null }]);
    const db = photos(root, now);
    assert.equal(db.images.length, now.length);
    assert.deepEqual(db.albums.map(a => a.name), ['Photo Library', 'Aspect', 'Forms', 'Gradients']);
    for (const im of db.images) checkThumbs(root, im);
    const second = new Map(db.images.map(im => [im.file.rel, im.slot]));
    assert.equal(second.get('Aspect/Square.jpg'), slotOf.get('Aspect/Square.jpg'));
    assert.equal(second.get('Gradients/16x9.jpg'), slotOf.get('Aspect/16x9.jpg'), 'a moved photo keeps its slot');
    assert.equal(second.get('Forms/Tall Shapes.JPG'), slotOf.get('Shapes/Tall Shapes.JPG'));
    assert.equal(second.get('Forms/Circles.jpg'), slotOf.get('Shapes/Circles.jpg'));
    assert.notEqual(second.get('Gradients/Gradient 1.jpg'), slotOf.get('Gradients/Gradient 1.jpg'), 'a changed photo goes to a new slot');
    const inUse = new Set(slotOf.values());
    for (const rel of ['Gradients/Gradient 3.jpg', 'New Album.jpg', 'Gradients/Gradient 1.jpg'])
        assert(!inUse.has(second.get(rel)), `${rel} must not overwrite a slot the old database used`);
    assert.deepEqual(readThumb(root, db.images.find(im => im.file.rel === 'Aspect/Square.jpg').thumbs[2]), keptPx);
});

test('Hold stops after the current photo; the rest follow at the next sync', () => {
    const { root, files } = drive('aspect', 'basic');
    const r = sync(root, '--hold-after', '3');
    assert.equal(r.held, 1);
    assert.equal(r.added, 3);
    assert.equal(r.postponed, 10);
    assert.equal(r.check.pending, 10);
    assert.equal(photos(root, files).images.length, 3);
    const next = sync(root);
    assert.equal(next.listed, 0, 'photos left for later make the next run read on');
    assert.equal(next.added, 10);
    assert.equal(next.check.pending, 0);
    for (const im of photos(root, files).images) checkThumbs(root, im);
    // Hold on from the start: nothing decoded, but removals still made
    fs.rmSync(path.join(root, 'Photos', 'Pattern 01.jpg'));
    fs.writeFileSync(path.join(root, 'Photos', 'Later.jpg'), photoJpeg('later'));
    const held = sync(root, '--hold');
    assert.deepEqual({ held: held.held, decoded: held.decoded, removed: held.removed, postponed: held.postponed },
        { held: 2, decoded: 0, removed: 1, postponed: 1 });
    assert.equal(photos(root, files).images.length, 12);
});

test("iTunes's photos and albums are kept byte for byte beside ours", () => {
    const root = path.join(work, `drive${++drives}`);
    const theirs = ['one', 'two', 'three'].map((n, i) => ({ rgb: paintPhoto(`itunes/${n}`, 400, 300), w: 400, h: 300,
        album: i < 2 ? 'From iTunes' : null }));
    const lib = writePhotoLibrary(root, theirs, { fileNo: 1 });
    const itunes = readPhotoDb(lib.db);
    const thumbs = fs.readdirSync(thumbsDir(root)).map(f => [f, sha(path.join(thumbsDir(root), f))]);
    const files = writeBatch(path.join(root, 'Photos'), batch('basic'));
    const r = sync(root);
    assert.equal(r.foreign, 3);
    assert.equal(r.library, 3 + files.length);
    const db = photos(root, files);
    const foreign = db.images.filter(im => !im.ours);
    assert.deepEqual(foreign.map(im => im.id), itunes.images.map(im => im.id));
    for (const [i, im] of foreign.entries())
        assert.deepEqual(fs.readFileSync(dbPath(root)).subarray(im.at, im.at + im.length),
            lib.db.subarray(itunes.images[i].at, itunes.images[i].at + itunes.images[i].length));
    assert.deepEqual(db.albums[0].imageIds.slice(0, 3), itunes.albums[0].imageIds, "the Photo Library: iTunes's first");
    assert.equal(db.albums[0].id, itunes.albums[0].id);
    assert.deepEqual(db.albums.find(a => a.name === 'From iTunes').imageIds, itunes.albums[1].imageIds);
    for (const [f, h] of thumbs) assert.equal(sha(path.join(thumbsDir(root), f)), h, `${f} untouched`);
    for (const im of db.images.filter(i => i.ours)) checkThumbs(root, im);
    // ours removed again: iTunes's library as it was, but for the file list
    for (const f of files) fs.rmSync(path.join(root, 'Photos', ...f.rel.split('/')));
    sync(root);
    const back = readPhotoDb(fs.readFileSync(dbPath(root)));
    assert.deepEqual(back.images.map(i => i.id), itunes.images.map(i => i.id));
    assert.deepEqual(back.albums.map(a => [a.name, a.imageIds]), itunes.albums.map(a => [a.name, a.imageIds]));
    assert.deepEqual(fs.readdirSync(thumbsDir(root)).sort(), ['F1015_1.ithmb', 'F1024_1.ithmb', 'F1036_1.ithmb']);
});

test('a replace cut short is finished first; missing thumbnails are made again; no photos, no database', () => {
    const { root, files } = drive('basic');
    sync(root);
    const db = dbPath(root);
    fs.copyFileSync(db, `${db}.new`);
    fs.writeFileSync(`${db}.old`, 'damaged');
    fs.rmSync(db);
    const r = sync(root);
    assert.equal(r.recovered, 2);
    assert(!fs.existsSync(`${db}.old`) && !fs.existsSync(`${db}.new`));
    assert.equal(r.kept, files.length);
    fs.renameSync(db, `${db}.old`);
    assert.equal(sync(root).recovered, 3);

    fs.rmSync(thumbsDir(root), { recursive: true });
    const fixed = sync(root);
    assert.equal(fixed.repaired, files.length);
    for (const im of photos(root, files).images) checkThumbs(root, im);

    for (const f of files) fs.rmSync(path.join(root, 'Photos', ...f.rel.split('/')));
    const gone = sync(root);
    assert.equal(gone.removed, files.length);
    assert.equal(gone.wrote, 1);
    assert(!fs.existsSync(db), 'no database without photos, as on an iPod with none');
    assert.deepEqual(fs.readdirSync(thumbsDir(root)), []);
});

test('a JPEG larger than the memory left is left out as too large; names sort as a person reads them', () => {
    const root = path.join(work, `drive${++drives}`);
    // trailing bytes after the end of image (as some cameras write) make it large without more pixels
    const big = Buffer.concat([photoJpeg('big', { width: 1600, height: 1200 }), Buffer.alloc(600000)]);
    const names = ['photo 10.jpg', 'Photo 2.jpg', 'photo 1.jpg', 'Photo 02b.jpg', 'Écran 3.jpg', 'ecran 20.jpg'];
    const files = writeBatch(path.join(root, 'Photos'), [
        { rel: 'Big/Large.jpg', data: big },
        ...names.map(n => ({ rel: `Order/${n}`, data: photoJpeg(n), width: 640, height: 480 })),
    ]);
    const r = sync(root, '--mem', String(1 << 20));                // what is left once the decoder has its room
    assert.equal(r.skipped.large, 1);
    assert.deepEqual(r.names.map(n => n.path), ['Big/Large.jpg']);
    const db = photos(root, files);
    const relOf = new Map(db.images.map(im => [im.id, im.file.rel]));
    assert.deepEqual(db.albums.find(a => a.name === 'Order').imageIds.map(id => relOf.get(id).slice(6)),
        ['photo 1.jpg', 'Photo 2.jpg', 'Photo 02b.jpg', 'Écran 3.jpg', 'photo 10.jpg', 'ecran 20.jpg'].sort(natural));
    assert.deepEqual(names.slice().sort(natural), ['ecran 20.jpg', 'Écran 3.jpg', 'photo 1.jpg', 'Photo 2.jpg', 'Photo 02b.jpg', 'photo 10.jpg']
        .sort(natural), 'the mirror of vphoto.c is consistent');
    assert.deepEqual(db.albums.map(a => a.name), ['Photo Library', 'Order']);
});
