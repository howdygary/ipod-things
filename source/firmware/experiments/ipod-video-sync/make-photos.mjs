// SPDX-License-Identifier: GPL-3.0-only
// Synthetic photos for the GaryOS photo tests: generic gradients, rings and shapes, never real
// pictures. Every photo has four corner markers in the upright picture (top left red, top right
// green, bottom left blue, bottom right yellow) and a white arrow pointing up, so a thumbnail shows
// at a glance whether it was turned the right way. A photo with an EXIF orientation is stored turned
// so that applying the tag gives the upright picture back. Encoded as baseline JPEG with
// sample-covers.mjs's encoder (no dependencies).
//   node make-photos.mjs OUT_DIR [--batch basic|orient|aspect|odd|unicode|large] [--count N] [--size WxH]
// OUT_DIR is the folder that plays the iPod's Photos folder.
import * as fs from 'node:fs';
import * as path from 'node:path';
import { deflateSync } from 'node:zlib';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { encodeJpeg } from './sample-covers.mjs';

export const MARKERS = Object.freeze({ tl: [230, 40, 40], tr: [40, 200, 60], bl: [40, 80, 230], br: [240, 220, 40] });

function hash(s) {
    let h = 2166136261;
    for (const c of Buffer.from(s)) { h ^= c; h = Math.imul(h, 16777619) >>> 0; }
    return h;
}

function hsv(h, s, v) {
    const i = Math.floor(h * 6), f = h * 6 - i, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    return [[v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q]][i % 6].map(x => x * 255);
}

/** RGB pixels (3 bytes each, rows top down) of the upright photo `name`, w x h. */
export function paintPhoto(name, w, h) {
    let r = hash(name);
    const rnd = () => { r = Math.imul(r ^ (r >>> 15), 2246822507) >>> 0; r = (r ^ (r >>> 13)) >>> 0; return r / 4294967296; };
    const h1 = rnd(), h2 = (h1 + 0.3 + rnd() * 0.4) % 1, ang = rnd() * Math.PI;
    const c1 = hsv(h1, 0.55, 0.9), c2 = hsv(h2, 0.7, 0.5), c3 = hsv((h1 + 0.5) % 1, 0.3, 1);
    const s = Math.min(w, h), m = Math.max(2, Math.round(s / 6));
    const cx = w * (0.35 + rnd() * 0.3), cy = h * (0.4 + rnd() * 0.2), ring = s * (0.05 + rnd() * 0.04);
    const px = Buffer.alloc(w * h * 3);
    const ax = w / 2, ay = h * 0.12, ah = s * 0.28;           // the arrow: tip at (ax, ay), pointing up
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        let c;
        if (x < m && y < m) c = MARKERS.tl;
        else if (x >= w - m && y < m) c = MARKERS.tr;
        else if (x < m && y >= h - m) c = MARKERS.bl;
        else if (x >= w - m && y >= h - m) c = MARKERS.br;
        else {
            const t = Math.min(1, Math.max(0, ((x - w / 2) * Math.cos(ang) + (y - h / 2) * Math.sin(ang)) / Math.max(w, h) + 0.5));
            c = c1.map((v, i) => v + (c2[i] - v) * t);
            const d = Math.hypot(x - cx, y - cy);
            if (d < s * 0.3 && Math.floor(d / ring) % 2 === 0) c = c.map((v, i) => v * 0.5 + c3[i] * 0.5);
            const dy = y - ay;
            if (dy >= 0 && dy < ah && Math.abs(x - ax) <= (dy < ah * 0.45 ? dy * 0.75 : ah * 0.12)) c = [250, 250, 250];
        }
        px[(y * w + x) * 3] = Math.round(c[0]);
        px[(y * w + x) * 3 + 1] = Math.round(c[1]);
        px[(y * w + x) * 3 + 2] = Math.round(c[2]);
    }
    return px;
}

/** Where the upright pixel (X, Y) of a W x H picture is kept in a photo stored with EXIF
 * orientation o (stored size w x h, swapped for 5 to 8). Applying o to the stored photo shows
 * stored[x, y] at (X, Y). */
export function storedAt(o, X, Y, W, H) {
    switch (o) {
    case 2: return [W - 1 - X, Y];
    case 3: return [W - 1 - X, H - 1 - Y];
    case 4: return [X, H - 1 - Y];
    case 5: return [Y, X];
    case 6: return [Y, W - 1 - X];
    case 7: return [H - 1 - Y, W - 1 - X];
    case 8: return [H - 1 - Y, X];
    default: return [X, Y];
    }
}

/** The stored pixels of an upright W x H picture for EXIF orientation o: [pixels, w, h]. */
export function storeOriented(rgb, W, H, o) {
    const swap = o >= 5 && o <= 8, w = swap ? H : W, h = swap ? W : H, out = Buffer.alloc(rgb.length);
    for (let Y = 0; Y < H; Y++) for (let X = 0; X < W; X++) {
        const [x, y] = storedAt(o, X, Y, W, H);
        rgb.copy(out, (y * w + x) * 3, (Y * W + X) * 3, (Y * W + X) * 3 + 3);
    }
    return [out, w, h];
}

/** An APP1 Exif segment with Orientation (IFD0) and DateTimeOriginal (Exif IFD), little- or big-endian. */
export function exifSegment({ orientation = 1, date = '2026:01:02 03:04:05', bigEndian = false } = {}) {
    const le = !bigEndian, b = Buffer.alloc(8 + 2 + 2 * 12 + 4 + 2 + 12 + 4 + 20);
    const u16 = (v, o) => le ? b.writeUInt16LE(v, o) : b.writeUInt16BE(v, o);
    const u32 = (v, o) => le ? b.writeUInt32LE(v, o) : b.writeUInt32BE(v, o);
    b.write(le ? 'II' : 'MM', 0, 'latin1');
    u16(42, 2); u32(8, 4);
    u16(2, 8);                                          // IFD0: two entries
    u16(0x0112, 10); u16(3, 12); u32(1, 14); u16(orientation, 18);
    const exifIfd = 8 + 2 + 24 + 4;
    u16(0x8769, 22); u16(4, 24); u32(1, 26); u32(exifIfd, 30);
    u32(0, 34);                                         // no IFD1
    u16(1, exifIfd);
    const dateAt = exifIfd + 2 + 12 + 4;
    u16(0x9003, exifIfd + 2); u16(2, exifIfd + 4); u32(20, exifIfd + 6); u32(dateAt, exifIfd + 10);
    u32(0, exifIfd + 14);
    b.write(date.padEnd(19).slice(0, 19), dateAt, 'latin1');
    const body = Buffer.concat([Buffer.from('Exif\0\0', 'latin1'), b]);
    return Buffer.concat([Buffer.from([0xff, 0xe1, (body.length + 2) >> 8, (body.length + 2) & 255]), body]);
}

/** A JPEG with an Exif segment put right after the JFIF one. */
export function withExif(jpeg, exif) {
    const app0 = jpeg[2] === 0xff && jpeg[3] === 0xe0 ? 4 + jpeg.readUInt16BE(4) : 2;
    return Buffer.concat([jpeg.subarray(0, app0), exif, jpeg.subarray(app0)]);
}

/** The photo `name` as a JPEG: upright size w x h, stored for EXIF orientation (1 = none, no
 * Exif segment unless exif is set), baseline unless progressive (marked SOF2, which the iPod's
 * decoder refuses). */
export function photoJpeg(name, { width = 640, height = 480, orientation = 1, quality = 85, subsample = true,
    progressive = false, exif = orientation !== 1, bigEndian = false, date } = {}) {
    const [px, w, h] = storeOriented(paintPhoto(name, width, height), width, height, orientation);
    const jpeg = encodeJpeg(px, w, h, { quality, subsample, sof: progressive ? 0xc2 : 0xc0 });
    return exif ? withExif(jpeg, exifSegment({ orientation, bigEndian, date })) : jpeg;
}

/** A small PNG (RGB, no dependencies). */
export function pngOf(rgb, w, h) {
    const crcTable = Array.from({ length: 256 }, (_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c >>> 0; });
    const crc = b => { let c = 0xffffffff; for (const x of b) c = crcTable[(c ^ x) & 255] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; };
    const chunk = (type, data) => {
        const t = Buffer.concat([Buffer.from(type, 'latin1'), data]), len = Buffer.alloc(4), sum = Buffer.alloc(4);
        len.writeUInt32BE(data.length); sum.writeUInt32BE(crc(t));
        return Buffer.concat([len, t, sum]);
    };
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
    const raw = Buffer.alloc((w * 3 + 1) * h);
    for (let y = 0; y < h; y++) rgb.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
    return Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]), chunk('IHDR', ihdr), chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

/** The files of a batch, relative to the Photos folder: [{ rel, data, album, name, width, height,
 * orientation, expect: 'photo' | reason }]. Albums are top-level folders (null: Photo Library only). */
export function batch(name, { count = 20, size = '640x480' } = {}) {
    const [sw, sh] = size.split('x').map(Number);
    const photo = (rel, opts = {}) => {
        const album = rel.includes('/') ? rel.split('/')[0] : null, base = path.basename(rel);
        const width = opts.width ?? 640, height = opts.height ?? 480;
        return { rel, album, name: base, width, height, orientation: opts.orientation ?? 1, expect: 'photo',
            data: photoJpeg(`${name}/${rel}`, { width, height, ...opts }) };
    };
    switch (name) {
    case 'basic':
        return [
            photo('Pattern 01.jpg'),
            photo('Shapes/Circles.jpg', { width: 800, height: 600 }),
            photo('Shapes/Tall Shapes.JPG', { width: 480, height: 640 }),
            photo('Shapes/More/Nested Shape.jpeg', { width: 640, height: 427 }),
            photo('Gradients/Gradient 1.jpg', { width: 1024, height: 768 }),
            photo('Gradients/Gradient 2.jpg', { width: 600, height: 600, subsample: false }),
        ];
    case 'orient':
        return [1, 2, 3, 4, 5, 6, 7, 8].map(o => photo(`Orientation/Orientation ${o}.jpg`, { orientation: o, width: 640, height: 480 }))
            .concat([photo('Orientation/Orientation 6 big-endian.jpg', { orientation: 6, bigEndian: true, width: 480, height: 640 })]);
    case 'aspect':
        return [
            photo('Aspect/4x3.jpg', { width: 800, height: 600 }),
            photo('Aspect/3x2.jpg', { width: 900, height: 600 }),
            photo('Aspect/16x9.jpg', { width: 1280, height: 720 }),
            photo('Aspect/3x4 portrait.jpg', { width: 600, height: 800 }),
            photo('Aspect/Square.jpg', { width: 700, height: 700 }),
            photo('Aspect/Panorama.jpg', { width: 2000, height: 500 }),
            photo('Aspect/Small.jpg', { width: 120, height: 90 }),
        ];
    case 'unicode':
        return [
            photo('Été à la plage/Soleil.jpg'),
            photo('Фотографии/Узор.jpg', { width: 480, height: 640 }),
            photo('写真/模様.jpg', { width: 640, height: 360 }),
        ];
    case 'odd': {
        const jpeg = photoJpeg('odd/base');
        const sof = jpeg.indexOf(Buffer.from([0xff, 0xc0])), end = sof + 2 + jpeg.readUInt16BE(sof + 2);
        const four = Buffer.concat([jpeg.subarray(0, sof),           // a CMYK-like frame: 4 components
            Buffer.from([0xff, 0xc0, 0, 20, 8, jpeg[sof + 5], jpeg[sof + 6], jpeg[sof + 7], jpeg[sof + 8], 4,
                1, 0x11, 0, 2, 0x11, 1, 3, 0x11, 1, 4, 0x11, 0]), jpeg.subarray(end)]);
        return [
            photo('Odd/Fine.jpg'),
            { rel: 'Odd/Progressive.jpg', data: photoJpeg('odd/progressive', { progressive: true }), expect: 'progressive' },
            { rel: 'Odd/Screenshot.png', data: pngOf(paintPhoto('odd/png', 64, 48), 64, 48), expect: 'png' },
            { rel: 'Odd/Phone photo.HEIC', data: Buffer.concat([Buffer.from([0, 0, 0, 24]), Buffer.from('ftypheic\0\0\0\0mif1heic', 'latin1'), Buffer.alloc(200)]), expect: 'heic' },
            { rel: 'Odd/Cut short.jpg', data: jpeg.subarray(0, Math.floor(jpeg.length / 3)), expect: 'damaged' },
            { rel: 'Odd/Empty.jpg', data: Buffer.alloc(0), expect: 'damaged' },
            { rel: 'Odd/Four colours.jpg', data: four, expect: 'other' },
            { rel: 'Odd/notes.txt', data: Buffer.from('not a photo\n'), expect: 'ignored' },
            { rel: 'Odd/._Fine.jpg', data: Buffer.from([0, 5, 22, 7, 0, 2, 0, 0]), expect: 'ignored' },
            { rel: '.DS_Store', data: Buffer.alloc(64), expect: 'ignored' },
            { rel: 'Full Resolution/2006/01/01/Kept by iTunes.jpg', data: photoJpeg('odd/full'), expect: 'ignored' },
        ];
    }
    case 'large':
        return Array.from({ length: count }, (_, i) => {
            const album = `Set ${String(Math.floor(i / 10) + 1).padStart(3, '0')}`;
            return photo(`${album}/Photo ${String(i + 1).padStart(5, '0')}.jpg`, { width: sw, height: sh, quality: 90 });
        });
    default:
        throw new Error(`Unknown batch ${name}`);
    }
}

/** Writes a batch into dir (the Photos folder), with every file's time set to `mtime` (seconds). */
export function writeBatch(dir, files, mtime = 1767225600) {
    for (const f of files) {
        const file = path.join(dir, ...f.rel.split('/'));
        fs.mkdirSync(path.dirname(file), { recursive: true });
        fs.writeFileSync(file, f.data);
        fs.utimesSync(file, mtime, mtime);
    }
    return files;
}

function main() {
    const { values, positionals } = parseArgs({ allowPositionals: true, options: {
        batch: { type: 'string', default: 'basic' }, count: { type: 'string', default: '20' }, size: { type: 'string', default: '640x480' } } });
    if (positionals.length !== 1) throw new Error('usage: node make-photos.mjs OUT_DIR [--batch NAME] [--count N] [--size WxH]');
    const files = writeBatch(positionals[0], batch(values.batch, { count: Number(values.count), size: values.size }));
    console.log(`${files.length} files written to ${positionals[0]}`);
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) main();
