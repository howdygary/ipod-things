// SPDX-License-Identifier: GPL-3.0-only
// Apple's Photo Database for the iPod Video (firmware 1.3), in JavaScript: a reader that checks a
// database as Apple's parser (0xafd5c) reads it, and a reference writer laid out as iTunes (and
// libgpod) write it, with RGB565 thumbnails in .ithmb files. The tests use it to check what the
// iPod's own writer (vphoto.c) produces, and the emulator lab to put an iTunes-style photo library
// on a drive. Formats of the iPod Video: 1036 (50 x 41, the grid), 1015 (130 x 88), 1024
// (320 x 240, full screen), all RGB565 little-endian, rows top down; 1019 (720 x 480 UYVY, TV out)
// is known but not written here.
//   import { readPhotoDb, writePhotoLibrary, fitBox, ... } from './photo-db.mjs';
import * as fs from 'node:fs';
import * as path from 'node:path';

export const FORMATS = Object.freeze({
    1036: Object.freeze({ w: 50, h: 41 }),
    1015: Object.freeze({ w: 130, h: 88 }),
    1024: Object.freeze({ w: 320, h: 240 }),
    1019: Object.freeze({ w: 720, h: 480, uyvy: true }),
});
export const PHOTO_FORMATS = Object.freeze([1036, 1015, 1024]);
export const MAC_EPOCH = 2082844800;       // seconds from 1904 to 1970
export const PHOTO_DB = 'Photos/Photo Database';      // at the top of the drive, as iTunes keeps it
export const THUMBS_DIR = 'Photos/Thumbs';

const HL = Object.freeze({ mhfd: 0x84, mhsd: 0x60, mhl: 0x5c, mhii: 0x98, mhod: 0x18, mhni: 0x4c, mhba: 0x94, mhia: 0x28, mhif: 0x7c });

/** Size of a format's thumbnail block in bytes (the whole format, padding included). */
export const blockSize = fmt => FORMATS[fmt].w * FORMATS[fmt].h * 2;

/** libgpod's fit (ithumb-writer.c): the image scaled to fit the format, never cropped, and the
 * padding that centres it, in whole numbers as vphoto.c computes it. width and height include the
 * padding before the image, as iTunes keeps them in mhni. */
export function fitBox(iw, ih, W, H) {
    let w = W, h = H;
    if (W * ih < H * iw) h = Math.min(Math.floor((ih * W + iw - 1) / iw), H);
    else if (W * ih > H * iw) w = Math.min(Math.floor((iw * H + ih - 1) / ih), W);
    w = Math.max(1, w);
    h = Math.max(1, h);
    const hpad = Math.floor((W - w) / 2), vpad = Math.floor((H - h) / 2);
    return { w, h, hpad, vpad, width: hpad + w, height: vpad + h };
}

/** Area-average resize of RGB pixels (3 bytes each). */
export function resizeArea(rgb, sw, sh, dw, dh) {
    const out = Buffer.alloc(dw * dh * 3);
    for (let y = 0; y < dh; y++) {
        const y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
        for (let x = 0; x < dw; x++) {
            const x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            const acc = [0, 0, 0];
            let wsum = 0;
            for (let sy = Math.floor(y0); sy < Math.min(sh, Math.ceil(y1)); sy++) {
                const wy = Math.min(y1, sy + 1) - Math.max(y0, sy);
                for (let sx = Math.floor(x0); sx < Math.min(sw, Math.ceil(x1)); sx++) {
                    const wgt = wy * (Math.min(x1, sx + 1) - Math.max(x0, sx)), p = (sy * sw + sx) * 3;
                    acc[0] += rgb[p] * wgt; acc[1] += rgb[p + 1] * wgt; acc[2] += rgb[p + 2] * wgt;
                    wsum += wgt;
                }
            }
            for (let c = 0; c < 3; c++) out[(y * dw + x) * 3 + c] = Math.round(acc[c] / wsum);
        }
    }
    return out;
}

export const rgb565 = (r, g, b) => (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
export const rgbOf565 = v => [((v >> 11) & 31) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31].map(Math.round);

/** A thumbnail of RGB pixels (iw x ih) in format fmt: the block (RGB565 LE, black padding) and its
 * mhni fields. */
export function makeThumb(rgb, iw, ih, fmt) {
    const { w: W, h: H } = FORMATS[fmt];
    const box = fitBox(iw, ih, W, H);
    const px = resizeArea(rgb, iw, ih, box.w, box.h);
    const data = Buffer.alloc(W * H * 2);
    for (let y = 0; y < box.h; y++) for (let x = 0; x < box.w; x++) {
        const p = (y * box.w + x) * 3;
        data.writeUInt16LE(rgb565(px[p], px[p + 1], px[p + 2]), ((y + box.vpad) * W + x + box.hpad) * 2);
    }
    return { fmt, data, size: data.length, hpad: box.hpad, vpad: box.vpad, width: box.width, height: box.height };
}

// ---- writing ----
function header(tag, hl, total = hl) {
    const b = Buffer.alloc(hl);
    b.write(tag, 0, 'latin1');
    b.writeUInt32LE(hl, 4);
    b.writeUInt32LE(total, 8);
    return b;
}

/** mhod of type 3 (a file name, UTF-16) or type 1 (an album name, UTF-8, as libgpod writes it). */
function stringMhod(type, text) {
    const body = type === 3 ? Buffer.from(text, 'utf16le') : Buffer.from(text, 'utf8');
    const pad = (4 - ((0x24 + body.length) % 4)) % 4;
    const b = header('mhod', HL.mhod, 0x24 + body.length + pad);
    const out = Buffer.concat([b, Buffer.alloc(0x24 - HL.mhod), body, Buffer.alloc(pad)]);
    out.writeUInt16LE(type, 12);
    out[15] = pad;
    out.writeUInt32LE(body.length, 0x18);
    out[0x1c] = type === 3 ? 2 : 1;
    return out;
}

function thumbMhod(t) {
    const name = stringMhod(3, t.name);
    const ni = header('mhni', HL.mhni, HL.mhni + name.length);
    ni.writeUInt32LE(1, 12);
    ni.writeUInt32LE(t.fmt, 0x10);
    ni.writeUInt32LE(t.offset, 0x14);
    ni.writeUInt32LE(t.size, 0x18);
    ni.writeInt16LE(t.vpad, 0x1c);
    ni.writeInt16LE(t.hpad, 0x1e);
    ni.writeInt16LE(t.height, 0x20);
    ni.writeInt16LE(t.width, 0x22);
    ni.writeUInt32LE(t.size, 0x28);
    const body = Buffer.concat([ni, name]);
    const m = header('mhod', HL.mhod, HL.mhod + body.length);
    m.writeUInt16LE(2, 12);
    return Buffer.concat([m, body]);
}

function imageRecord(im) {
    const kids = im.thumbs.map(thumbMhod);
    const hl = HL.mhii + (im.trailer ? im.trailer.length : 0);
    const h = header('mhii', hl, hl + kids.reduce((n, k) => n + k.length, 0));
    h.writeUInt32LE(kids.length, 12);
    h.writeUInt32LE(im.id, 0x10);
    h.writeBigUInt64LE(BigInt(im.songId ?? im.id + 2), 0x14);
    h.writeUInt32LE((im.origDate ?? 0) >>> 0, 0x28);
    h.writeUInt32LE((im.digitizedDate ?? im.origDate ?? 0) >>> 0, 0x2c);
    h.writeUInt32LE((im.origSize ?? 0) >>> 0, 0x30);
    if (im.trailer) im.trailer.copy(h, HL.mhii);
    return Buffer.concat([h, ...kids]);
}

function albumRecord(al) {
    const name = stringMhod(1, al.name);
    const items = al.imageIds.map(id => { const a = header('mhia', HL.mhia); a.writeUInt32LE(id, 0x10); return a; });
    const hl = HL.mhba + (al.trailer ? al.trailer.length : 0);
    const h = header('mhba', hl, hl + name.length + items.length * HL.mhia);
    h.writeUInt32LE(1, 0x0c);
    h.writeUInt32LE(items.length, 0x10);
    h.writeUInt32LE(al.id, 0x14);
    h[0x1e] = al.type;
    h.writeUInt32LE(al.prevId ?? 0, 0x3c);
    if (al.trailer) al.trailer.copy(h, HL.mhba);
    return Buffer.concat([h, name, ...items]);
}

function list(tag, count, records) {
    const l = header(tag, HL.mhl, count);   // a list header keeps its count where others keep a length
    return Buffer.concat([l, ...records]);
}

function set(index, body) {
    const s = header('mhsd', HL.mhsd, HL.mhsd + body.length);
    s.writeUInt16LE(index, 12);
    return Buffer.concat([s, body]);
}

/** A Photo Database: images [{ id, thumbs: [{ fmt, name, offset, size, hpad, vpad, width, height }],
 * origDate, origSize, trailer? }], albums [{ id, prevId, type, name, imageIds }] (the first one the
 * Photo Library, type 1, holding every image), formats [fmt, ...] for the file list. */
export function writePhotoDb({ images, albums, formats = PHOTO_FORMATS, nextId }) {
    const ids = [...images.map(i => i.id), ...albums.map(a => a.id)];
    const sets = [
        set(1, list('mhli', images.length, images.map(imageRecord))),
        set(2, list('mhla', albums.length, albums.map(albumRecord))),
        set(3, list('mhlf', formats.length, formats.map(fmt => {
            const f = header('mhif', HL.mhif);
            f.writeUInt32LE(fmt, 0x10);
            f.writeUInt32LE(blockSize(fmt), 0x14);
            return f;
        }))),
    ];
    const total = HL.mhfd + sets.reduce((n, s) => n + s.length, 0);
    const h = header('mhfd', HL.mhfd, total);
    h.writeUInt32LE(2, 0x10);
    h.writeUInt32LE(sets.length, 0x14);
    h.writeUInt32LE(nextId ?? Math.max(0, ...ids) + 1, 0x1c);
    h[0x30] = 2;
    return Buffer.concat([h, ...sets]);
}

/** iTunes's numbering (libgpod's itdb_photodb_write): photos from 0x40; albums after them, each
 * album's previous id counting the photos of the albums before it. */
export function assignIds(nphotos, albumSizes) {
    const photoIds = Array.from({ length: nphotos }, (_, i) => 0x40 + i);
    let prev = 0x64, id = prev + nphotos;
    const albums = albumSizes.map((n, i) => {
        const a = { id, prevId: prev };
        id++; prev++;
        if (i) prev += n;
        return a;
    });
    return { photoIds, albums };
}

/** Writes an iTunes-style photo library under root (a folder laid out like the iPod's drive):
 * photos [{ rgb, w, h, album (or null), origDate, origSize }], thumbnails in F<fmt>_<fileNo>.ithmb.
 * Returns what it wrote, with every thumbnail's place. */
export function writePhotoLibrary(root, photos, { fileNo = 1, formats = PHOTO_FORMATS, albumTrailer } = {}) {
    const thumbs = path.join(root, ...THUMBS_DIR.split('/'));
    fs.mkdirSync(thumbs, { recursive: true });
    const names = [...new Set(photos.map(p => p.album).filter(a => a != null))];
    const members = names.map(n => photos.flatMap((p, i) => p.album === n ? [i] : []));
    const { photoIds, albums: aid } = assignIds(photos.length, [photos.length, ...members.map(m => m.length)]);
    const files = Object.fromEntries(formats.map(fmt => [fmt, []]));
    const images = photos.map((p, i) => ({
        id: photoIds[i],
        origDate: p.origDate ?? 0,
        origSize: p.origSize ?? 0,
        trailer: p.trailer,
        thumbs: formats.map(fmt => {
            const t = makeThumb(p.rgb, p.w, p.h, fmt), offset = files[fmt].length * t.size;
            files[fmt].push(t.data);
            return { ...t, name: `:Thumbs:F${fmt}_${fileNo}.ithmb`, offset, data: undefined };
        }),
    }));
    for (const fmt of formats) fs.writeFileSync(path.join(thumbs, `F${fmt}_${fileNo}.ithmb`), Buffer.concat(files[fmt]));
    const albums = [
        { ...aid[0], type: 1, name: 'Photo Library', imageIds: photoIds },
        ...names.map((name, k) => ({ ...aid[k + 1], type: 2, name, imageIds: members[k].map(i => photoIds[i]), trailer: albumTrailer })),
    ];
    const db = writePhotoDb({ images, albums, formats });
    fs.writeFileSync(path.join(root, ...PHOTO_DB.split('/')), db);
    return { db, images, albums };
}

// ---- reading ----
class Reader {
    constructor(buf) { this.b = buf; }
    need(at, n, what) {
        if (at < 0 || at + n > this.b.length) throw new Error(`${what} at 0x${at.toString(16)} runs past the end`);
    }
    tag(at, t, what = t) {
        this.need(at, 12, what);
        const got = this.b.toString('latin1', at, at + 4);
        if (got !== t) throw new Error(`expected ${t} at 0x${at.toString(16)}, found ${JSON.stringify(got)}`);
        return { hl: this.b.readUInt32LE(at + 4), tl: this.b.readUInt32LE(at + 8) };
    }
}

function readString(r, at, end) {
    const { hl, tl } = r.tag(at, 'mhod');
    if (hl < 0x18 || tl < 0x24 || at + tl > end) throw new Error(`bad string mhod at 0x${at.toString(16)}`);
    const type = r.b.readUInt16LE(at + 12), n = r.b.readUInt32LE(at + 0x18), enc = r.b[at + 0x1c];
    if (0x24 + n > tl) throw new Error(`string longer than its mhod at 0x${at.toString(16)}`);
    const raw = r.b.subarray(at + 0x24, at + 0x24 + n);
    return { type, encoding: enc, text: enc === 2 ? raw.toString('utf16le') : raw.toString('utf8'), tl };
}

/** Reads a Photo Database (or an ArtworkDB) and checks it as Apple's parser does: the header's
 * length is the file's, its word at +0xc is 0, every record lies inside its parent and the counts
 * match. Returns the header fields, images, albums and file list. */
export function readPhotoDb(buf) {
    const r = new Reader(buf);
    const { hl, tl } = r.tag(0, 'mhfd');
    if (hl < HL.mhfd) throw new Error('mhfd header too short');
    if (tl !== buf.length) throw new Error(`mhfd says ${tl} bytes, the file has ${buf.length}`);
    if (buf.readUInt32LE(0x0c) !== 0) throw new Error('mhfd +0xc is not 0');
    const out = { unknown2: buf.readUInt32LE(0x10), sets: buf.readUInt32LE(0x14), nextId: buf.readUInt32LE(0x1c),
        flag1: buf[0x30], headerLength: hl, images: [], albums: [], files: [] };
    let off = hl;
    for (let s = 0; s < out.sets; s++) {
        const { hl: shl, tl: stl } = r.tag(off, 'mhsd');
        if (shl < 0x10 || stl < shl || off + stl > buf.length) throw new Error(`mhsd ${s} does not fit`);
        const index = buf.readUInt16LE(off + 12), end = off + stl;
        let p = off + shl;
        const listTag = { 1: 'mhli', 2: 'mhla', 3: 'mhlf' }[index];
        if (listTag) {
            const { hl: lhl, tl: count } = r.tag(p, listTag);
            p += lhl;
            for (let k = 0; k < count; k++) {
                if (index === 1) p += readImage(r, p, end, out.images);
                else if (index === 2) p += readAlbum(r, p, end, out.albums);
                else {
                    const { tl: ftl } = r.tag(p, 'mhif');
                    if (p + ftl > end) throw new Error('mhif does not fit');
                    out.files.push({ fmt: buf.readUInt32LE(p + 0x10), size: buf.readUInt32LE(p + 0x14) });
                    p += ftl;
                }
            }
            if (p !== end) throw new Error(`mhsd ${index} has ${end - p} bytes after its records`);
        }
        off = end;
    }
    if (off !== buf.length) throw new Error(`${buf.length - off} bytes after the last mhsd`);
    return out;
}

function readImage(r, at, end, images) {
    const b = r.b, { hl, tl } = r.tag(at, 'mhii');
    if (hl < HL.mhii || tl < hl || at + tl > end) throw new Error(`mhii at 0x${at.toString(16)} does not fit`);
    const im = { at, id: b.readUInt32LE(at + 0x10), songId: b.readBigUInt64LE(at + 0x14), origDate: b.readUInt32LE(at + 0x28),
        digitizedDate: b.readUInt32LE(at + 0x2c), origSize: b.readUInt32LE(at + 0x30), headerLength: hl,
        trailer: b.subarray(at + HL.mhii, at + hl), length: tl, thumbs: [] };
    let p = at + hl;
    for (let c = 0, n = b.readUInt32LE(at + 12); c < n; c++) {
        const { hl: mhl, tl: mtl } = r.tag(p, 'mhod');
        if (mhl < 0x18 || mtl < mhl || p + mtl > at + tl) throw new Error(`mhod in image ${im.id} does not fit`);
        if (b.readUInt16LE(p + 12) === 2) {
            const n0 = p + mhl, { hl: nhl, tl: ntl } = r.tag(n0, 'mhni');
            if (nhl < HL.mhni || ntl < nhl || n0 + ntl > p + mtl) throw new Error(`mhni in image ${im.id} does not fit`);
            const name = readString(r, n0 + nhl, n0 + ntl);
            im.thumbs.push({ fmt: b.readUInt32LE(n0 + 0x10), offset: b.readUInt32LE(n0 + 0x14), size: b.readUInt32LE(n0 + 0x18),
                vpad: b.readInt16LE(n0 + 0x1c), hpad: b.readInt16LE(n0 + 0x1e), height: b.readInt16LE(n0 + 0x20),
                width: b.readInt16LE(n0 + 0x22), name: name.text });
        }
        p += mtl;
    }
    if (p !== at + tl) throw new Error(`image ${im.id} has ${at + tl - p} bytes after its children`);
    images.push(im);
    return tl;
}

function readAlbum(r, at, end, albums) {
    const b = r.b, { hl, tl } = r.tag(at, 'mhba');
    if (hl < 0x40 || tl < hl || at + tl > end) throw new Error(`mhba at 0x${at.toString(16)} does not fit`);
    const al = { id: b.readUInt32LE(at + 0x14), type: b[at + 0x1e], prevId: b.readUInt32LE(at + 0x3c), name: null, imageIds: [],
        headerLength: hl, trailer: b.subarray(at + HL.mhba, at + hl) };
    let p = at + hl;
    for (let c = 0, n = b.readUInt32LE(at + 0x0c); c < n; c++) {
        const s = readString(r, p, at + tl);
        if (s.type === 1) al.name = s.text;
        p += s.tl;
    }
    for (let c = 0, n = b.readUInt32LE(at + 0x10); c < n; c++) {
        const { tl: atl } = r.tag(p, 'mhia');
        if (p + atl > at + tl) throw new Error('mhia does not fit');
        al.imageIds.push(b.readUInt32LE(p + 0x10));
        p += atl;
    }
    if (p !== at + tl) throw new Error(`album ${al.id} has ${at + tl - p} bytes after its children`);
    albums.push(al);
    return tl;
}

/** The pixels of a thumbnail (RGB565 LE) from its .ithmb file under root. */
export function readThumb(root, t) {
    const file = path.join(root, 'Photos', ...t.name.split(':').filter(Boolean));
    const fd = fs.openSync(file, 'r');
    try {
        const data = Buffer.alloc(t.size);
        if (fs.readSync(fd, data, 0, t.size, t.offset) !== t.size) throw new Error(`${t.name} is shorter than ${t.offset + t.size}`);
        return data;
    } finally {
        fs.closeSync(fd);
    }
}

/** Mean RGB of a rectangle of a thumbnail (fmt's width W) — for checking where colours landed. */
export function meanRgb(data, W, x0, y0, w, h) {
    const acc = [0, 0, 0];
    for (let y = y0; y < y0 + h; y++) for (let x = x0; x < x0 + w; x++) {
        const c = rgbOf565(data.readUInt16LE((y * W + x) * 2));
        for (let k = 0; k < 3; k++) acc[k] += c[k];
    }
    return acc.map(v => Math.round(v / (w * h)));
}
