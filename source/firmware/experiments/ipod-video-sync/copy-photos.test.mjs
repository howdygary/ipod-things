// SPDX-License-Identifier: GPL-3.0-only
// copy-photos.mjs: photo kinds, what the iPod decodes, the converters' command lines, and whole runs with a stand-in
// converter; on macOS also sips itself, every output decoded here (a baseline JPEG decoder, as the iPod's) and turned as
// its EXIF orientation says (as the iPod does), then checked against the upright scene it was made from. The pictures
// are made here, synthetic and generic: coloured quadrants, stripes, gradients and noise.
//   node --test copy-photos.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { after, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import * as zlib from 'node:zlib';
import {
    DEFAULT_MAX_SIDE, SKIP, copyPhotos, jpegFacts, magickArgs, photoKind, pickConverter, sipsSteps,
} from './copy-photos.mjs';
import { encodeJpeg } from './sample-covers.mjs';

const tool = path.join(path.dirname(fileURLToPath(import.meta.url)), 'copy-photos.mjs');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'copy-photos-test-'));
after(() => { if (!process.env.COPY_PHOTOS_KEEP) fs.rmSync(work, { recursive: true, force: true }); else console.log(work); });
let scratches = 0;
const scratch = () => {
    const dir = path.join(work, String(++scratches));
    fs.mkdirSync(dir);
    return dir;
};
const has = (command, args) => !spawnSync(command, args, { stdio: 'ignore' }).error;
const macSips = process.platform === 'darwin' && has('sips', ['-v']);
const noSips = !macSips && 'needs sips (macOS)';
const run = (command, args) => {
    const r = spawnSync(command, args, { encoding: 'utf8', maxBuffer: 64 << 20 });
    assert.equal(r.status, 0, `${command} ${args.join(' ')}: ${r.stderr}${r.stdout}`);
    return r.stdout;
};
const sips = (...args) => run('sips', args);

const be16 = v => { const b = Buffer.alloc(2); b.writeUInt16BE(v); return b; };
const be32 = v => { const b = Buffer.alloc(4); b.writeUInt32BE(v >>> 0); return b; };
const segment = (marker, body) => Buffer.concat([Buffer.from([0xff, marker]), be16(body.length + 2), Buffer.from(body)]);

const TIME = new Date('2021-03-04T05:06:08Z');
function put(root, rel, data, time = TIME) {
    const file = path.join(root, ...rel.split('/'));
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, data);
    fs.utimesSync(file, time, time);
    return file;
}
/** Every file under `root`, as sorted relative paths with '/'. */
function listing(root) {
    return fs.readdirSync(root, { recursive: true }).map(f => f.split(path.sep).join('/'))
        .filter(f => fs.statSync(path.join(root, f)).isFile()).sort();
}
function snapshot(root) {
    return Object.fromEntries(listing(root).map(f => {
        const st = fs.statSync(path.join(root, f));
        return [f, [st.size, st.mtimeMs, st.ctimeMs]];
    }));
}

// ---- pictures: { w, h, px } with px RGB, 3 bytes a pixel, rows top down ----
const COLORS = { TL: [230, 30, 30], TR: [30, 200, 40], BL: [40, 60, 230], BR: [240, 220, 30] };

/** An upright scene: four coloured quadrants, red top left, green top right, blue bottom left, yellow bottom right. */
function quadrants(w, h) {
    const px = Buffer.alloc(w * h * 3);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) px.set(COLORS[(y < h / 2 ? 'T' : 'B') + (x < w / 2 ? 'L' : 'R')], (y * w + x) * 3);
    return { w, h, px };
}

/** A horizontal gradient with vertical stripes. */
function stripes(w, h) {
    const px = Buffer.alloc(w * h * 3);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) px.set([Math.round(255 * x / w), (x >> 3) % 2 ? 200 : 60, Math.round(255 * y / h)], (y * w + x) * 3);
    return { w, h, px };
}

/** Where the pixel shown at (X, Y) is stored, in a picture stored w x h with EXIF orientation o (as the EXIF standard
 * says: 6, the stored top row is shown as the right column; 8, as the left; 5 and 7 those mirrored). */
function storedAt(o, X, Y, w, h) {
    return [null, [X, Y], [w - 1 - X, Y], [w - 1 - X, h - 1 - Y], [X, h - 1 - Y],
        [Y, X], [Y, h - 1 - X], [w - 1 - Y, h - 1 - X], [w - 1 - Y, X]][o];
}
const sideways = o => o >= 5;

/** What a viewer shows of a picture stored with orientation o. */
function orient(img, o) {
    const w = sideways(o) ? img.h : img.w, h = sideways(o) ? img.w : img.h, px = Buffer.alloc(w * h * 3);
    for (let Y = 0; Y < h; Y++) for (let X = 0; X < w; X++) {
        const [x, y] = storedAt(o, X, Y, img.w, img.h);
        img.px.copy(px, (Y * w + X) * 3, (y * img.w + x) * 3, (y * img.w + x) * 3 + 3);
    }
    return { w, h, px };
}

/** The picture a camera held as orientation o says stores for an upright scene. */
function stored(scene, o) {
    const w = sideways(o) ? scene.h : scene.w, h = sideways(o) ? scene.w : scene.h, px = Buffer.alloc(w * h * 3);
    for (let Y = 0; Y < scene.h; Y++) for (let X = 0; X < scene.w; X++) {
        const [x, y] = storedAt(o, X, Y, w, h);
        scene.px.copy(px, (y * w + x) * 3, (Y * scene.w + X) * 3, (Y * scene.w + X) * 3 + 3);
    }
    return { w, h, px };
}

const pixel = (img, x, y) => [...img.px.subarray((y * img.w + x) * 3, (y * img.w + x) * 3 + 3)];
const near = (a, b, by = 24) => a.every((v, i) => Math.abs(v - b[i]) <= by);

/** The colours at the centres of the four quadrants, by name: 'TL TR BL BR' for the upright scene. */
function layout(img) {
    return [[0.25, 0.25], [0.75, 0.25], [0.25, 0.75], [0.75, 0.75]].map(([fx, fy]) => {
        const c = pixel(img, Math.floor(img.w * fx), Math.floor(img.h * fy));
        return Object.keys(COLORS).find(name => near(c, COLORS[name], 40)) ?? `(${c})`;
    }).join(' ');
}

// ---- files of pictures ----
function bmpFile(img) {
    const row = Math.ceil(img.w * 3 / 4) * 4, b = Buffer.alloc(54 + row * img.h);
    b.write('BM', 0, 'latin1');
    b.writeUInt32LE(b.length, 2);
    b.writeUInt32LE(54, 10);
    b.writeUInt32LE(40, 14);
    b.writeInt32LE(img.w, 18);
    b.writeInt32LE(img.h, 22);
    b.writeUInt16LE(1, 26);
    b.writeUInt16LE(24, 28);
    b.writeUInt32LE(row * img.h, 34);
    for (let y = 0; y < img.h; y++) {
        for (let x = 0, i = y * img.w * 3, o = 54 + (img.h - 1 - y) * row; x < img.w; x++, i += 3, o += 3) {
            [b[o], b[o + 1], b[o + 2]] = [img.px[i + 2], img.px[i + 1], img.px[i]];
        }
    }
    return b;
}

/** A BMP's pixels: 24 or 32 bits, rows bottom up or top down. */
function readBmp(b) {
    const at = b.readUInt32LE(10), w = b.readInt32LE(18), rows = b.readInt32LE(22), bytes = b.readUInt16LE(28) / 8;
    const h = Math.abs(rows), row = Math.ceil(w * bytes / 4) * 4, px = Buffer.alloc(w * h * 3);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        const o = at + (rows > 0 ? h - 1 - y : y) * row + x * bytes;
        px.set([b[o + 2], b[o + 1], b[o]], (y * w + x) * 3);
    }
    return { w, h, px };
}

const CRC = Array.from({ length: 256 }, (_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    return c >>> 0;
});
const crc32 = buf => (buf.reduce((c, b) => CRC[(c ^ b) & 255] ^ (c >>> 8), 0xffffffff) ^ 0xffffffff) >>> 0;

/** A PNG of a picture; with `alpha(x, y)`, RGBA with that opacity. */
function pngFile(img, alpha) {
    const chunk = (type, data) => {
        const body = Buffer.concat([Buffer.from(type, 'latin1'), data]);
        return Buffer.concat([be32(data.length), body, be32(crc32(body))]);
    };
    const ch = alpha ? 4 : 3, rows = Buffer.alloc((img.w * ch + 1) * img.h);
    for (let y = 0; y < img.h; y++) for (let x = 0; x < img.w; x++) {
        rows.set(alpha ? [...pixel(img, x, y), alpha(x, y)] : pixel(img, x, y), y * (img.w * ch + 1) + 1 + x * ch);
    }
    return Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
        chunk('IHDR', Buffer.concat([be32(img.w), be32(img.h), Buffer.from([8, alpha ? 6 : 2, 0, 0, 0])])),
        chunk('IDAT', zlib.deflateSync(rows)), chunk('IEND', Buffer.alloc(0))]);
}

// ---- JPEG ----
/** An APP1 EXIF segment whose IFD0 has the Orientation, little- or big-endian. */
function exif(orientation, bigEndian = false) {
    const t = Buffer.alloc(26), w16 = (v, at) => (bigEndian ? t.writeUInt16BE(v, at) : t.writeUInt16LE(v, at));
    t.write(bigEndian ? 'MM' : 'II', 0, 'latin1');
    w16(42, 2);
    bigEndian ? t.writeUInt32BE(8, 4) : t.writeUInt32LE(8, 4);
    w16(1, 8);
    w16(0x0112, 10);
    w16(3, 12);
    bigEndian ? t.writeUInt32BE(1, 14) : t.writeUInt32LE(1, 14);
    w16(orientation, 18);
    return segment(0xe1, Buffer.concat([Buffer.from('Exif\0\0', 'latin1'), t]));
}
const withSegments = (jpeg, ...segments) => Buffer.concat([jpeg.subarray(0, 2), ...segments, jpeg.subarray(2)]);

/** A real baseline JPEG of a picture (4:2:0 unless subsample is false), with EXIF orientation o if given. */
function jpegOf(img, { o = 0, subsample = true, quality = 90 } = {}) {
    const jpeg = encodeJpeg(img.px, img.w, img.h, { subsample, quality });
    return o ? withSegments(jpeg, exif(o)) : jpeg;
}

/** JPEG headers (no real image data) with the given frame and scan, `extra` segments first, `size` bytes long. */
function jpegHeader({ sof = 0xc0, precision = 8, width = 64, height = 48, components = 3, sampling = [0x22, 0x11, 0x11], scan = components,
    extra = [], size = 0 } = {}) {
    const frame = [precision, height >> 8, height & 255, width >> 8, width & 255, components];
    for (let i = 0; i < components; i++) frame.push(i + 1, sampling[i] ?? 0x11, i ? 1 : 0);
    const sos = [scan];
    for (let i = 0; i < scan; i++) sos.push(i + 1, i ? 0x11 : 0);
    const head = Buffer.concat([Buffer.from([0xff, 0xd8]), segment(0xe0, [...Buffer.from('JFIF\0'), 1, 1, 0, 0, 1, 0, 1, 0, 0]), ...extra,
        segment(0xdb, [0, ...Array(64).fill(1)]), segment(sof, frame), segment(0xda, [...sos, 0, 63, 0])]);
    return Buffer.concat([head, Buffer.alloc(Math.max(16, size - head.length - 2), 0x55), Buffer.from([0xff, 0xd9])]);
}

/** The frame markers (SOF0 0xc0, SOF2 0xc2...) of a JPEG. */
const framesOf = buf => segmentsOf(buf).segments.map(s => s.marker).filter(m => m >= 0xc0 && m <= 0xcf && ![0xc4, 0xc8, 0xcc].includes(m));

const ZZ = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21,
    28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55,
    62, 63];

/** The segments of a JPEG up to its first scan, and where that scan's data starts. */
function segmentsOf(buf) {
    const segments = [];
    for (let p = 2; p + 4 <= buf.length;) {
        if (buf[p + 1] === 0xff) { p++; continue; }
        const marker = buf[p + 1], end = p + 2 + buf.readUInt16BE(p + 2);
        segments.push({ marker, body: buf.subarray(p + 4, end) });
        if (marker === 0xda) return { segments, data: end };
        p = end;
    }
    throw new Error('a JPEG without a scan');
}

/** The Huffman tables of the DHT segments, [DC, AC] by id: for decoding, and their codes for encoding. */
function huffmanTables(segments) {
    const tables = [[], []];
    for (const { body } of segments.filter(s => s.marker === 0xc4)) {
        for (let q = 0; q < body.length;) {
            const counts = body.subarray(q + 1, q + 17), n = counts.reduce((a, c) => a + c, 0);
            const t = { values: body.subarray(q + 17, q + 17 + n), maxcode: [], valptr: [], mincode: [], codes: new Map() };
            for (let l = 1, code = 0, k = 0; l <= 16; l++, code <<= 1) {
                [t.valptr[l], t.mincode[l]] = [k, code];
                for (let i = 0; i < counts[l - 1]; i++) t.codes.set(t.values[k++], [code++, l]);
                t.maxcode[l] = counts[l - 1] ? code - 1 : -1;
            }
            tables[body[q] >> 4][body[q] & 15] = t;
            q += 17 + n;
        }
    }
    return tables;
}

/** A baseline JPEG's frame, with the quantized coefficients (zigzag order) of every block of each component, from its
 * one scan (interleaved, or of its only component), restart intervals honoured. */
function readJpeg(buf) {
    const { segments, data } = segmentsOf(buf), [dc, ac] = huffmanTables(segments);
    const sof = segments.find(s => s.marker === 0xc0 || s.marker === 0xc1)?.body;
    assert(sof, `not a baseline JPEG (frames ${framesOf(buf).map(m => m.toString(16))})`);
    const f = { height: sof.readUInt16BE(1), width: sof.readUInt16BE(3), comps: [], segments, dc, ac };
    for (let i = 0; i < sof[5]; i++) f.comps.push({ id: sof[6 + 3 * i], H: sof[7 + 3 * i] >> 4, V: sof[7 + 3 * i] & 15, tq: sof[8 + 3 * i] });
    if (f.comps.length === 1) Object.assign(f.comps[0], { H: 1, V: 1 });   // a lone component's scan has a block per MCU
    f.Hmax = Math.max(...f.comps.map(c => c.H));
    f.Vmax = Math.max(...f.comps.map(c => c.V));
    const across = Math.ceil(f.width / (8 * f.Hmax)), down = Math.ceil(f.height / (8 * f.Vmax));
    for (const c of f.comps) Object.assign(c, { bw: across * c.H, bh: down * c.V, blocks: [] });
    const sos = segments.at(-1).body, restart = segments.find(s => s.marker === 0xdd)?.body.readUInt16BE(0) ?? 0;
    assert.equal(sos[0], f.comps.length, 'one interleaved scan');
    const scan = f.comps.map((_, i) => ({ c: f.comps.find(c => c.id === sos[1 + 2 * i]), dc: dc[sos[2 + 2 * i] >> 4], ac: ac[sos[2 + 2 * i] & 15], pred: 0 }));
    let p = data, acc = 0, bits = 0;
    const bit = () => {
        if (!bits) {
            const marker = buf[p] === 0xff && buf[p + 1] !== 0;
            acc = marker ? 0 : buf[p];
            p += marker ? 0 : buf[p] === 0xff ? 2 : 1;
            bits = 8;
        }
        return (acc >> --bits) & 1;
    };
    const receive = n => { let v = 0; while (n--) v = (v << 1) | bit(); return v; };
    const extend = (v, n) => (n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v);
    const decode = t => {
        for (let l = 1, code = bit(); l <= 16; l++, code = (code << 1) | bit()) {
            if (t.maxcode[l] >= 0 && code <= t.maxcode[l]) return t.values[t.valptr[l] + code - t.mincode[l]];
        }
        throw new Error('bad Huffman code');
    };
    const block = s => {
        const z = new Int32Array(64), size = decode(s.dc);
        z[0] = s.pred += extend(receive(size), size);
        for (let k = 1; k < 64;) {
            const rs = decode(s.ac);
            if (!(rs & 15)) {
                if (rs !== 0xf0) break;
                k += 16;
                continue;
            }
            k += rs >> 4;
            z[k++] = extend(receive(rs & 15), rs & 15);
        }
        return z;
    };
    for (let m = 0; m < across * down; m++) {
        if (restart && m && m % restart === 0) {
            bits = 0;
            while (p < buf.length && !(buf[p] === 0xff && buf[p + 1] >= 0xd0 && buf[p + 1] <= 0xd7)) p++;
            p += 2;
            for (const s of scan) s.pred = 0;
        }
        const mx = m % across, my = Math.floor(m / across);
        for (const s of scan) for (let v = 0; v < s.c.V; v++) for (let h = 0; h < s.c.H; h++) {
            s.c.blocks[(my * s.c.V + v) * s.c.bw + mx * s.c.H + h] = block(s);
        }
    }
    return f;
}

const COS = Array.from({ length: 8 }, (_, x) => Array.from({ length: 8 }, (_, u) => Math.cos((2 * x + 1) * u * Math.PI / 16) * (u ? 1 : Math.SQRT1_2) / 2));
const clamp = v => Math.min(255, Math.max(0, Math.round(v)));

/** The pixels of a baseline JPEG as stored, before any orientation (as the iPod's decoder gives them; chroma repeated). */
function decodeJpeg(buf) {
    const f = readJpeg(buf), qt = [];
    for (const { body } of f.segments.filter(s => s.marker === 0xdb)) {
        for (let q = 0; q < body.length; q += body[q] >> 4 ? 129 : 65) {
            qt[body[q] & 15] = Array.from({ length: 64 }, (_, k) => (body[q] >> 4 ? body.readUInt16BE(q + 1 + 2 * k) : body[q + 1 + k]));
        }
    }
    const planes = f.comps.map(c => {
        const stride = c.bw * 8, plane = new Uint8Array(stride * c.bh * 8), coef = new Float64Array(64), rows = new Float64Array(64);
        c.blocks.forEach((z, b) => {
            for (let k = 0; k < 64; k++) coef[ZZ[k]] = z[k] * qt[c.tq][k];
            for (let v = 0; v < 8; v++) for (let x = 0; x < 8; x++) {
                let s = 0;
                for (let u = 0; u < 8; u++) s += coef[v * 8 + u] * COS[x][u];
                rows[v * 8 + x] = s;
            }
            const at = Math.floor(b / c.bw) * 8 * stride + (b % c.bw) * 8;
            for (let y = 0; y < 8; y++) for (let x = 0; x < 8; x++) {
                let s = 0;
                for (let v = 0; v < 8; v++) s += rows[v * 8 + x] * COS[y][v];
                plane[at + y * stride + x] = clamp(s + 128);
            }
        });
        return { c, stride, plane };
    });
    const px = Buffer.alloc(f.width * f.height * 3);
    for (let y = 0; y < f.height; y++) for (let x = 0; x < f.width; x++) {
        const [Y, cb = 128, cr = 128] = planes.map(({ c, stride, plane }) => plane[Math.floor(y * c.V / f.Vmax) * stride + Math.floor(x * c.H / f.Hmax)]);
        px.set([clamp(Y + 1.402 * (cr - 128)), clamp(Y - 0.344136 * (cb - 128) - 0.714136 * (cr - 128)), clamp(Y + 1.772 * (cb - 128))], (y * f.width + x) * 3);
    }
    return { w: f.width, h: f.height, px };
}

class BitWriter {
    constructor() { [this.out, this.acc, this.n] = [[], 0, 0]; }
    bits(v, n) {
        for (let i = n - 1; i >= 0; i--) {
            this.acc = (this.acc << 1) | ((v >> i) & 1);
            if (++this.n < 8) continue;
            this.out.push(this.acc, ...(this.acc === 0xff ? [0] : []));
            [this.acc, this.n] = [0, 0];
        }
    }
    code([code, length]) { this.bits(code, length); }
    value(v, n) { this.bits(v >= 0 ? v : v + (1 << n) - 1, n); }
    bytes() { if (this.n) this.bits(0xff, 8 - this.n); return Buffer.from(this.out); }
}
const category = v => { let a = Math.abs(v), n = 0; while (a) { n++; a >>= 1; } return n; };

/** The same picture as a real progressive JPEG (SOF2): a DC scan of all components, then an AC scan of each, from a
 * 4:4:4 baseline JPEG's coefficients. */
function progressive(buf) {
    const f = readJpeg(buf), sos = f.segments.at(-1).body;
    assert(f.comps.every(c => c.H === 1 && c.V === 1), 'progressive() takes 4:4:4');
    const tables = f.comps.map((c, i) => ({ dc: f.dc[sos[2 + 2 * i] >> 4], ac: f.ac[sos[2 + 2 * i] & 15], ids: sos[2 + 2 * i] }));
    const parts = [Buffer.from([0xff, 0xd8]), ...f.segments.slice(0, -1).map(s => segment(s.marker === 0xc0 ? 0xc2 : s.marker, s.body))];
    const dc = new BitWriter(), preds = f.comps.map(() => 0);
    for (let b = 0; b < f.comps[0].blocks.length; b++) f.comps.forEach((c, i) => {
        const diff = c.blocks[b][0] - preds[i], n = category(diff);
        preds[i] = c.blocks[b][0];
        dc.code(tables[i].dc.codes.get(n));
        dc.value(diff, n);
    });
    parts.push(segment(0xda, [f.comps.length, ...f.comps.flatMap((c, i) => [c.id, tables[i].ids & 0xf0]), 0, 0, 0]), dc.bytes());
    f.comps.forEach((c, i) => {
        const out = new BitWriter(), codes = tables[i].ac.codes;
        for (const z of c.blocks) {
            let run = 0;
            for (let k = 1; k < 64; k++) {
                if (!z[k]) { run++; continue; }
                for (; run > 15; run -= 16) out.code(codes.get(0xf0));
                const n = category(z[k]);
                out.code(codes.get((run << 4) | n));
                out.value(z[k], n);
                run = 0;
            }
            if (run) out.code(codes.get(0x00));
        }
        parts.push(segment(0xda, [1, c.id, tables[i].ids & 0x0f, 1, 63, 0]), out.bytes());
    });
    return Buffer.concat([...parts, Buffer.from([0xff, 0xd9])]);
}

/** A JPEG as the iPod shows it: decoded here, then turned as its EXIF orientation says. */
const shown = buf => orient(decodeJpeg(buf), jpegFacts(buf).orientation || 1);

/** A file as macOS shows it: sips writes BMP upright, as the file's orientation says. */
function sipsShown(file, bmp) {
    sips('-s', 'format', 'bmp', file, '--out', bmp);
    return readBmp(fs.readFileSync(bmp));
}

/** A converter for the tests: writes `make(job)` (a small baseline JPEG header by default) and records the jobs. */
function fakeConverter(make = () => FAKE_JPEG) {
    const jobs = [];
    return { jobs, name: 'sample converter', convert: job => { jobs.push(job); fs.writeFileSync(job.output, make(job)); } };
}
const FAKE_JPEG = jpegHeader({ width: 100, height: 75, size: 999 });

/** An ftyp box with major brand `major` and compatible `brands`, then the start of a meta box. */
const ftyp = (major, ...brands) => {
    const body = Buffer.concat([Buffer.from(major, 'latin1'), be32(0), ...brands.map(b => Buffer.from(b, 'latin1'))]);
    return Buffer.concat([be32(8 + body.length), Buffer.from('ftyp'), body, be32(8), Buffer.from('meta')]);
};

test('photo kinds: JPEG, PNG, HEIC, AVIF, GIF, TIFF, BMP and WebP from their first bytes', () => {
    const heads = [
        [jpegHeader(), 'jpeg'], [pngFile(quadrants(4, 4)), 'png'], [Buffer.from('GIF89a'), 'gif'], [Buffer.from('BM\0\0'), 'bmp'],
        [Buffer.from('II*\0'), 'tiff'], [Buffer.from('MM\0*'), 'tiff'], [Buffer.from('RIFF\0\0\0\0WEBPVP8 '), 'webp'],
        [ftyp('heic', 'mif1', 'heic'), 'heic'], [ftyp('mif1', 'heic'), 'heic'], [ftyp('heix', 'mif1'), 'heic'], [ftyp('msf1', 'hevc'), 'heic'],
        [ftyp('avci'), 'heic'], [ftyp('avif', 'mif1', 'miaf'), 'avif'], [ftyp('mif1', 'avif'), 'avif'],
        [ftyp('qt  ', 'qt  '), ''], [ftyp('isom', 'mp41', 'mp42'), ''], [ftyp('M4A ', 'mp42'), ''], [Buffer.from('plain text, no picture'), ''],
        [Buffer.alloc(0), ''],
    ];
    assert.deepEqual(heads.map(([head]) => photoKind(head.subarray(0, 64))), heads.map(([, kind]) => kind));
});

test('JPEG: what the iPod decodes (baseline, 8-bit, 1 or 3 components, luma at most 2 x 2), within 12 MiB and 32,767 pixels', () => {
    const adobe = transform => segment(0xee, [...Buffer.from('Adobe'), 0, 100, 0, 0, 0, 0, transform]);
    const trailer = Buffer.concat([jpegHeader(), Buffer.alloc(200000, 0x20)]);    // as an Android motion photo's video
    for (const ok of [jpegHeader(), jpegHeader({ sof: 0xc1 }), jpegHeader({ sampling: [0x11, 0x11, 0x11] }), jpegHeader({ sampling: [0x21, 0x11, 0x11] }),
        jpegHeader({ sampling: [0x12, 0x11, 0x11] }), jpegHeader({ components: 1, sampling: [0x22], scan: 1 }), jpegHeader({ extra: [adobe(1)] }),
        jpegHeader({ width: 32767, height: 32767 }), jpegHeader({ size: 12 << 20 }), trailer]) assert.equal(jpegFacts(ok).problem, '');
    const problems = [
        [jpegHeader({ sof: 0xc2 }), 'progressive JPEG'], [jpegHeader({ sof: 0xc9 }), 'arithmetic-coded JPEG'],
        [jpegHeader({ extra: [segment(0xcc, [0, 0x10])] }), 'arithmetic-coded JPEG'], [jpegHeader({ sof: 0xc3 }), 'lossless or hierarchical JPEG'],
        [jpegHeader({ precision: 12 }), '12-bit JPEG'], [jpegHeader({ components: 4, sampling: [0x11, 0x11, 0x11, 0x11] }), 'CMYK JPEG'],
        [jpegHeader({ components: 2, sampling: [0x11, 0x11] }), 'JPEG with 2 components'],
        [jpegHeader({ sampling: [0x41, 0x11, 0x11] }), 'JPEG with unusual chroma subsampling'],
        [jpegHeader({ sampling: [0x22, 0x21, 0x11] }), 'JPEG with unusual chroma subsampling'],
        [jpegHeader({ scan: 1 }), 'JPEG with a scan per colour'], [jpegHeader({ extra: [adobe(0)] }), 'RGB JPEG'],
        [jpegHeader({ width: 32768 }), 'JPEG more than 32767 pixels a side'], [jpegHeader({ height: 40000 }), 'JPEG more than 32767 pixels a side'],
        [jpegHeader({ size: (12 << 20) + 1 }), 'JPEG larger than 12 MiB'], [pngFile(quadrants(4, 4)), 'not a JPEG'],
        [jpegHeader().subarray(0, 30), 'damaged JPEG'], [jpegHeader().subarray(0, -2), 'JPEG cut short (no end of image)'],
        [jpegHeader({ extra: [segment(0xe2, [0xff, 0xd9])] }).subarray(0, -2), 'JPEG cut short (no end of image)'],
    ];
    for (const [bytes, problem] of problems) assert.equal(jpegFacts(bytes).problem, problem);
    assert.deepEqual(jpegFacts(jpegHeader({ width: 4032, height: 3024, extra: [exif(6)] })), { problem: '', width: 4032, height: 3024, orientation: 6 });
    assert.deepEqual(jpegFacts(jpegHeader({ sof: 0xc2, width: 640, height: 480, extra: [exif(3, true)] })),
        { problem: 'progressive JPEG', width: 640, height: 480, orientation: 3 });
    assert.equal(jpegFacts(jpegHeader({ extra: [exif(9)] })).orientation, 0);
    assert.equal(jpegFacts(jpegOf(quadrants(24, 16), { o: 8 })).orientation, 8);
});

test('the test decoder and progressive writer: a JPEG of a scene decodes to it, stored as each EXIF orientation says', () => {
    const scene = quadrants(48, 32);
    for (let o = 1; o <= 8; o++) {
        const store = stored(scene, o);
        assert.deepEqual([store.w, store.h], o >= 5 ? [32, 48] : [48, 32]);
        assert(orient(store, o).px.equals(scene.px), `orientation ${o}`);
        for (const jpeg of [jpegOf(store, { o }), withSegments(progressive(jpegOf(store, { subsample: false })), exif(o))]) {
            assert.equal(jpegFacts(jpeg).orientation, o);
            if (framesOf(jpeg)[0] === 0xc0) assert.equal(layout(shown(jpeg)), 'TL TR BL BR', `orientation ${o}`);
        }
    }
    const prog = progressive(jpegOf(stripes(40, 24), { subsample: false }));
    assert.deepEqual(framesOf(prog), [0xc2]);
    assert.equal(prog.toString('latin1').split('\xff\xda').length - 1, 4, 'a DC scan and three AC scans');
});

test('converters: sips and ImageMagick command lines; sips on macOS, ImageMagick elsewhere, never Windows\'s convert.exe', () => {
    assert.deepEqual(sipsSteps({ input: 'in.heic', output: 'out.jpg', intermediate: 'mid.bmp', resize: 1024 }), [
        ['sips', ['-s', 'format', 'bmp', '-Z', '1024', 'in.heic', '--out', 'mid.bmp']],
        ['sips', ['-s', 'format', 'jpeg', '-s', 'formatOptions', '80', 'mid.bmp', '--out', 'out.jpg']],
    ]);
    assert.deepEqual(sipsSteps({ input: 'in.png', output: 'out.jpg', intermediate: 'mid.bmp', resize: 0 })[0], ['sips', ['-s', 'format', 'bmp', 'in.png', '--out', 'mid.bmp']]);
    const head = ['in.heic[0]', '-auto-orient', '-colorspace', 'sRGB', '-background', 'white', '-alpha', 'remove', '-alpha', 'off'];
    const tail = ['-strip', '-interlace', 'none', '-sampling-factor', '2x2,1x1,1x1', '-quality', '80', 'jpeg:out.jpg'];
    assert.deepEqual(magickArgs({ input: 'in.heic', output: 'out.jpg', maxSide: 1024 }), [...head, '-resize', '1024x1024>', ...tail]);
    assert.deepEqual(magickArgs({ input: 'in.heic', output: 'out.jpg', maxSide: 0 }), [...head, ...tail]);
    const pick = (platform, ...found) => pickConverter('auto', { platform, has: command => found.includes(command) })?.name ?? null;
    assert.equal(pick('darwin', 'sips', 'magick'), 'sips');
    assert.equal(pick('darwin', 'magick'), 'ImageMagick (magick)');
    assert.equal(pick('linux', 'magick', 'convert'), 'ImageMagick (magick)');
    assert.equal(pick('linux', 'convert'), 'ImageMagick (convert)');
    assert.equal(pick('linux', 'sips'), null);
    assert.equal(pick('win32', 'magick', 'convert'), 'ImageMagick (magick)');
    assert.equal(pick('win32', 'convert'), null);
    const mine = fakeConverter();
    assert.equal(pickConverter(mine), mine);
    assert.equal(pickConverter(null), null);
});

/** Photos of every kind in albums (and at the top), with files to leave out; returns the JPEG copied as it is. */
function photoFolder(root) {
    const small = jpegOf(stored(quadrants(64, 48), 6), { o: 6 });
    put(root, 'IMG_0100.JPG', small);
    put(root, 'Holiday/IMG_0001.JPG', small);
    put(root, 'Holiday/IMG_0001.HEIC', ftyp('heic', 'mif1', 'heic'));
    put(root, 'Holiday/IMG_0002.jpeg', jpegHeader({ sof: 0xc2, width: 640, height: 480 }));
    put(root, 'Holiday/IMG_0003.JPG', jpegHeader({ width: 4032, height: 3024, extra: [exif(6)] }));
    put(root, 'Holiday/Beach/sunset.png', pngFile(stripes(40, 30)));
    put(root, 'Holiday/Beach/waves.webp', Buffer.from('RIFF\0\0\0\0WEBPVP8 sample'));
    put(root, 'Holiday/Beach/.DS_Store', 'finder');
    put(root, 'Holiday/._IMG_0001.JPG', 'resource fork');
    put(root, 'Holiday/Thumbs.db', 'thumbnails');
    put(root, 'Holiday/@eaDir/IMG_0001.JPG/SYNOPHOTO_THUMB_M.jpg', small);
    put(root, 'Holiday/IMG_0001.MOV', ftyp('qt  ', 'qt  '));
    put(root, 'Holiday/IMG_0001.AAE', '<plist/>');
    put(root, 'Holiday/notes.txt', 'notes');
    put(root, 'Holiday/empty.jpg', '');
    put(root, 'Old.photoslibrary/originals/IMG_0009.JPG', small);
    put(root, 'Scans/page.tif', Buffer.from('II*\0sample'));
    put(root, 'Scans/page.gif', Buffer.from('GIF89asample'));
    put(root, 'Scans/cmyk.jpg', jpegHeader({ components: 4, sampling: [0x11, 0x11, 0x11, 0x11] }));
    return small;
}
const FOLDER_OUT = [
    'Holiday/Beach/sunset.jpg', 'Holiday/Beach/waves.jpg', 'Holiday/IMG_0001 (2).jpg', 'Holiday/IMG_0001.JPG', 'Holiday/IMG_0002.jpeg',
    'Holiday/IMG_0003.JPG', 'IMG_0100.JPG', 'Scans/cmyk.jpg', 'Scans/page (2).jpg', 'Scans/page.jpg',
];

test('a folder of photos: copies, conversions, albums and names, skips with reasons; a rerun writes nothing; --force again', () => {
    const dir = scratch(), src = path.join(dir, 'NAS Photos'), photos = path.join(dir, 'IPOD', 'Photos'), stage = path.join(dir, 'stage');
    fs.mkdirSync(path.dirname(photos));
    fs.mkdirSync(stage);
    const small = photoFolder(src), converter = fakeConverter(), lines = [];
    const go = (extra = {}) => copyPhotos(src, photos, { converter, stageRoot: stage, log: line => lines.push(line), ...extra });
    const first = go();
    assert.deepEqual(listing(photos), FOLDER_OUT);
    assert.deepEqual([first.copied.files, first.converted.files, first.errors.length], [2, 8, 0]);
    assert.deepEqual(Object.fromEntries(first.converted.why), {
        'HEIC image': 1, 'progressive JPEG': 1, 'JPEG larger than 1024 pixels': 1, 'PNG image': 1, 'WebP image': 1, 'CMYK JPEG': 1, 'GIF image': 1,
        'TIFF image': 1,
    });
    assert.deepEqual(Object.fromEntries(first.skipped), { [SKIP.system]: 4, [SKIP.notPhoto]: 3, [SKIP.unknown]: 1, [SKIP.library]: 1 });
    assert.deepEqual(converter.jobs.map(j => [path.basename(j.input), j.maxSide, j.width, j.height]), [
        ['IMG_0001.HEIC', 1024, undefined, undefined], ['IMG_0002.jpeg', 1024, 640, 480], ['IMG_0003.JPG', 1024, 4032, 3024],
        ['sunset.png', 1024, undefined, undefined], ['waves.webp', 1024, undefined, undefined], ['cmyk.jpg', 1024, 64, 48],
        ['page.gif', 1024, undefined, undefined], ['page.tif', 1024, undefined, undefined],
    ]);
    for (const line of [
        'copy      IMG_0100.JPG',
        'convert   Holiday/IMG_0001.HEIC -> IMG_0001 (2).jpg  (HEIC image to baseline JPEG of at most 1024 pixels)',
        'convert   Holiday/IMG_0003.JPG  (3024 x 4032 pixels to at most 1024)',
        'convert   Holiday/IMG_0002.jpeg  (progressive JPEG to baseline JPEG of at most 1024 pixels)',
        'skip      Holiday/empty.jpg: not a JPEG, PNG, HEIC, AVIF, GIF, TIFF, BMP or WebP image',
        'skip      Old.photoslibrary: photo library: export its photos to a folder first',
        `  converted   8 files to baseline JPEG, ${(8 * FAKE_JPEG.length / 1024).toFixed(1)} KiB`,
        `                   4  ${SKIP.system}`,
    ]) assert(lines.includes(line), line);
    for (const file of listing(photos)) assert(Math.abs(fs.statSync(path.join(photos, file)).mtimeMs - TIME.getTime()) <= 2000, file);
    for (const file of ['IMG_0100.JPG', 'Holiday/IMG_0001.JPG']) assert(fs.readFileSync(path.join(photos, file)).equals(small), file);
    assert(fs.readFileSync(path.join(photos, 'Holiday/IMG_0001 (2).jpg')).equals(FAKE_JPEG));
    assert.deepEqual(fs.readdirSync(stage), []);

    const before = snapshot(photos);
    const second = go();
    assert.deepEqual([second.copied.files, second.converted.files, second.skipped.get(SKIP.upToDate), converter.jobs.length], [0, 0, 10, 8]);
    assert.deepEqual(snapshot(photos), before);

    const third = go({ force: true });
    assert.deepEqual([third.copied.files, third.converted.files, converter.jobs.length], [2, 8, 16]);
    assert.deepEqual(listing(photos), FOLDER_OUT);

    const later = new Date('2022-05-06T07:08:10Z');
    put(src, 'Holiday/IMG_0001.HEIC', ftyp('heic', 'mif1'), later);
    put(src, 'IMG_0100.JPG', jpegOf(quadrants(32, 24)), later);
    const fourth = go();
    assert.deepEqual([fourth.copied.files, fourth.converted.files, fourth.skipped.get(SKIP.upToDate), converter.jobs.length], [1, 1, 8, 17]);
    assert.equal(path.basename(converter.jobs.at(-1).input), 'IMG_0001.HEIC');
});

test('dry run: prints the plan, writes nothing and converts nothing', () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), stage = path.join(dir, 'stage');
    fs.mkdirSync(stage);
    photoFolder(src);
    const converter = fakeConverter(), lines = [];
    const summary = copyPhotos(src, photos, { dryRun: true, converter, stageRoot: stage, log: line => lines.push(line) });
    assert(!fs.existsSync(photos));
    assert.deepEqual([fs.readdirSync(stage), converter.jobs], [[], []]);
    assert.deepEqual([summary.copied.files, summary.converted.files], [2, 8]);
    assert(lines[0].startsWith('Dry run, nothing is written: '));
    for (const line of [
        'convert   Holiday/Beach/sunset.png -> sunset.jpg  (PNG image to baseline JPEG of at most 1024 pixels)',
        'copy      Holiday/IMG_0001.JPG',
        'Summary (dry run: nothing was written)',
    ]) assert(lines.includes(line), line);
});

test('--keep-size: JPEG the iPod decodes copied at any size; the rest converted at full size, smaller again until within 12 MiB', () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos');
    const big = jpegHeader({ width: 4032, height: 3024 });
    put(src, 'big.jpg', big);
    put(src, 'heavy.jpg', jpegHeader({ width: 3000, height: 2000, size: (12 << 20) + 1 }));
    put(src, 'pano.png', pngFile(stripes(30, 20)));
    put(src, 'wide.jpg', jpegHeader({ width: 40000, height: 3000 }));
    // as a real converter: at most maxSide pixels a side; larger than 12 MiB above 2,500 pixels
    const converter = fakeConverter(job => {
        const width = Math.min(3000, job.maxSide);
        return jpegHeader({ width, height: Math.round(width * 2 / 3), size: width > 2500 ? 13 << 20 : 50000 });
    });
    const summary = copyPhotos(src, photos, { keepSize: true, converter, log: () => {} });
    assert.deepEqual(listing(photos), ['big.jpg', 'heavy.jpg', 'pano.jpg', 'wide.jpg']);
    assert(fs.readFileSync(path.join(photos, 'big.jpg')).equals(big));
    assert.deepEqual([summary.copied.files, summary.converted.files, summary.errors.length], [1, 3, 0]);
    assert.deepEqual(Object.fromEntries(summary.converted.why), { 'JPEG larger than 12 MiB': 1, 'PNG image': 1, 'JPEG more than 32767 pixels a side': 1 });
    assert.deepEqual(converter.jobs.map(j => [path.basename(j.input), j.maxSide]), ['heavy.jpg', 'pano.png', 'wide.jpg'].flatMap(name =>
        [[name, 32767], [name, 2594], [name, 2243]]));
    for (const name of ['heavy.jpg', 'pano.jpg', 'wide.jpg']) {
        const out = fs.readFileSync(path.join(photos, name));
        assert.deepEqual([jpegFacts(out).problem, jpegFacts(out).width, out.length], ['', 2243, 50000], name);
    }
    // without --keep-size: the copy of big.jpg is not a conversion, so it is converted now; the others were converted
    const again = copyPhotos(src, photos, { converter, log: () => {} });
    assert.deepEqual([again.converted.files, again.skipped.get(SKIP.upToDate), converter.jobs.at(-1).maxSide], [1, 3, 1024]);
    assert.equal(fs.readFileSync(path.join(photos, 'big.jpg')).length, 50000);
});

test('no converter: JPEG the iPod decodes is copied, a larger one at full size with a note; the rest is left out', () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), lines = [];
    photoFolder(src);
    const summary = copyPhotos(src, photos, { converter: null, log: line => lines.push(line) });
    assert.deepEqual(listing(photos), ['Holiday/IMG_0001.JPG', 'Holiday/IMG_0003.JPG', 'IMG_0100.JPG']);
    assert.deepEqual([summary.copied.files, summary.converted.files, summary.skipped.get(SKIP.noConverter), summary.errors.length], [3, 0, 7, 0]);
    assert.match(lines[1], /^Converter: none/);
    assert.deepEqual(summary.notes.map(n => n.path), ['Holiday/IMG_0003.JPG']);
});

test('names on the iPod: FAT32-safe, within 255 bytes of path and 15 folders below Photos, never Apple\'s own at the top', () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), photo = jpegHeader();
    put(src, `${'A'.repeat(100)}/${'B'.repeat(100)}/${'C'.repeat(100)}.heic`, ftyp('heic'));
    let deep = '';
    for (let i = 1; i <= 16; i++) {
        deep += `d${i}/`;
        if (i === 15) put(src, `${deep}ok.jpg`, photo);
    }
    put(src, `${deep}deep.jpg`, photo);
    if (process.platform !== 'win32') {
        put(src, 'Odd: Album?/Photo*.png', pngFile(quadrants(4, 4)));
        put(src, 'Trailing. /CON.jpg', photo);
    }
    for (const name of ['Thumbs/a.jpg', 'full resolution/b.jpe', 'Photo Database.jpg', 'Album/Thumbs/c.jpg']) put(src, name, photo);
    put(photos, 'Photo Database', 'the iPod\'s own');
    put(photos, 'Thumbs/F1024_1.ithmb', 'thumbnails');
    const summary = copyPhotos(src, photos, { converter: fakeConverter(), log: () => {} });
    const files = listing(photos);
    const long = files.find(f => f.startsWith('AAA'));
    assert.equal(long, `${'A'.repeat(100)}/${'B'.repeat(99)}/${'C'.repeat(43)}.jpg`);
    assert.equal(Buffer.byteLength(`Photos\\${long}`), 255);
    assert(files.includes(`${deep.split('/').slice(0, 15).join('/')}/ok.jpg`));
    assert.equal(summary.skipped.get(SKIP.tooDeep), 1);
    if (process.platform !== 'win32') assert(files.includes('Odd_ Album_/Photo_.jpg') && files.includes('Trailing/CON_.jpg'));
    for (const name of ['_Thumbs/a.jpg', '_full resolution/b.jpe', '_Photo Database.jpg', 'Album/Thumbs/c.jpg']) assert(files.includes(name), name);
    assert.deepEqual([fs.readFileSync(path.join(photos, 'Photo Database'), 'utf8'), listing(path.join(photos, 'Thumbs'))],
        ['the iPod\'s own', ['F1024_1.ithmb']]);
    assert.equal(summary.errors.length, 0);
});

test('leftover temporary files of a stopped run are removed, and nothing else', () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos');
    put(src, 'Album/a.jpg', jpegHeader());
    put(photos, 'Album/.copy-photos-999999999-3.part', 'cut short');
    put(photos, 'Album/.copy-music-999999999-1.part', 'not ours');
    put(photos, 'Album/old.jpg', 'copied before, its source gone since');
    const summary = copyPhotos(src, photos, { converter: null, log: () => {} });
    assert.deepEqual(listing(photos), ['Album/.copy-music-999999999-1.part', 'Album/a.jpg', 'Album/old.jpg']);
    assert.equal(summary.removed, 1);
});

test('a full iPod stops the run, with the summary so far', () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), lines = [];
    put(src, 'a.png', pngFile(quadrants(4, 4)));
    put(src, 'b.png', pngFile(quadrants(4, 4)));
    const converter = fakeConverter(() => { throw Object.assign(new Error('no space left on device'), { code: 'ENOSPC' }); });
    assert.throws(() => copyPhotos(src, photos, { converter, log: line => lines.push(line) }), /the iPod is full/);
    assert.deepEqual([converter.jobs.length, lines.includes('Summary')], [1, true]);
});

test('refuses a destination that could be a mistake; the command line stops with exit code 1', () => {
    const dir = scratch(), src = path.join(dir, 'src');
    put(src, 'a.jpg', jpegHeader());
    fs.mkdirSync(path.join(dir, 'iPod_Control', 'Photos'), { recursive: true });
    put(dir, 'file/Photos', 'not a folder');
    const quiet = { converter: null, log: () => {} };
    assert.throws(() => copyPhotos(src, path.join(dir, 'Pictures'), quiet), /is not a folder named Photos/);
    assert.throws(() => copyPhotos(src, path.join(dir, 'iPod_Control', 'Photos'), quiet), /inside iPod_Control, where iTunes keeps/);
    assert.throws(() => copyPhotos(src, path.join(dir, 'iPod_Control', 'Photos', 'Photos'), quiet), /inside iPod_Control/);
    assert.throws(() => copyPhotos(src, path.join(dir, 'IPOD_CONTROL', 'Thumbs', 'Photos'), quiet), /inside iPod_Control/);
    if (process.platform !== 'win32') {
        fs.symlinkSync(path.join(dir, 'iPod_Control'), path.join(dir, 'link'));
        assert.throws(() => copyPhotos(src, path.join(dir, 'link', 'Photos'), quiet), /inside iPod_Control/);
    }
    assert.throws(() => copyPhotos(src, path.join(dir, 'missing', 'Photos'), quiet), /does not exist: is the iPod connected\?/);
    assert.throws(() => copyPhotos(src, path.join(src, 'Photos'), quiet), /overlap/);
    assert.throws(() => copyPhotos(path.join(dir, 'no such folder'), path.join(dir, 'Photos'), quiet), /is not a folder/);
    assert.throws(() => copyPhotos(src, path.join(dir, 'file', 'Photos'), quiet), /Photos is not a folder/);
    assert.throws(() => copyPhotos(src, path.join(dir, 'Photos'), { ...quiet, maxSide: 8 }), /--max-side takes a whole number of pixels from 16 to 32767/);
    assert.throws(() => copyPhotos(src, path.join(dir, 'Photos'), { ...quiet, maxSide: 640, keepSize: true }), /do not go together/);
    assert(!fs.existsSync(path.join(dir, 'Photos')));
    const cli = (...args) => spawnSync(process.execPath, [tool, ...args], { encoding: 'utf8' });
    for (const [args, said] of [
        [[src, path.join(dir, 'Elsewhere')], /^Stopped: .*is not a folder named Photos/],
        [[src], /^Stopped: usage: node copy-photos\.mjs SOURCE_DIR DEST_PHOTOS_DIR/],
        [[src, path.join(dir, 'Photos'), '--max-side', 'big'], /^Stopped: --max-side takes a whole number/],
        [[src, path.join(dir, 'Photos'), '--bogus'], /^Stopped: /],
    ]) {
        const r = cli(...args);
        assert.equal(r.status, 1, args.join(' '));
        assert.match(r.stderr, said);
    }
    assert(!fs.existsSync(path.join(dir, 'Photos')));
});

// ---- sips (macOS) ----
test('sips: a JPEG the iPod decodes is copied byte for byte, a larger one shrunk to 1,024 pixels, a progressive or cut short one made baseline',
    { skip: noSips }, () => {
        const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), stage = path.join(dir, 'stage');
        fs.mkdirSync(stage);
        const small = jpegOf(stored(quadrants(320, 240), 6), { o: 6 }), whole = jpegOf(quadrants(320, 240));
        const prog = withSegments(progressive(jpegOf(stored(quadrants(480, 320), 3), { subsample: false })), exif(3));
        assert.deepEqual([framesOf(prog), jpegFacts(prog).problem], [[0xc2], 'progressive JPEG']);
        put(src, 'Album/small.jpg', small);
        put(src, 'Album/large.jpg', jpegOf(stored(quadrants(1600, 1200), 6), { o: 6 }));
        put(src, 'Album/progressive.jpg', prog);
        put(src, 'Album/cut.jpg', whole.subarray(0, Math.floor(whole.length * 0.6)));
        const summary = copyPhotos(src, photos, { stageRoot: stage, log: () => {} });
        assert.deepEqual([summary.copied.files, summary.converted.files, summary.errors.length], [1, 3, 0]);
        const out = name => fs.readFileSync(path.join(photos, 'Album', name));
        assert(out('small.jpg').equals(small));
        for (const [name, w, h] of [['small.jpg', 320, 240], ['large.jpg', 1024, 768], ['progressive.jpg', 480, 320]]) {
            const view = shown(out(name));
            assert.deepEqual([view.w, view.h, layout(view)], [w, h, 'TL TR BL BR'], name);
        }
        for (const name of ['large.jpg', 'progressive.jpg', 'cut.jpg']) {
            assert.deepEqual([framesOf(out(name)), jpegFacts(out(name)).problem, jpegFacts(out(name)).orientation], [[0xc0], '', 0], name);
        }
        const cut = shown(out('cut.jpg'));
        assert.deepEqual([cut.w, cut.h, layout(cut).split(' ').slice(0, 2)], [320, 240, ['TL', 'TR']], 'what there is of a cut short JPEG');
        assert.deepEqual(fs.readdirSync(stage), []);
    });

test('sips: all eight EXIF orientations come out upright, from JPEG copied, shrunk or made baseline, and from HEIC (irot, imir)',
    { skip: noSips }, t => {
        const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), bmp = path.join(dir, 'shown.bmp');
        const scene = quadrants(160, 96), larger = quadrants(240, 160);
        let heic = true;
        for (let o = 1; o <= 8; o++) {
            put(src, `o${o}/copied.jpg`, jpegOf(stored(scene, o), { o }));
            const shrink = put(src, `o${o}/shrunk.jpg`, jpegOf(stored(larger, o), { o }));
            put(src, `o${o}/progressive.jpg`, withSegments(progressive(jpegOf(stored(scene, o), { subsample: false })), exif(o)));
            heic &&= spawnSync('sips', ['-s', 'format', 'heic', shrink, '--out', path.join(src, `o${o}`, 'camera.heic')]).status === 0;
        }
        if (!heic) for (let o = 1; o <= 8; o++) fs.rmSync(path.join(src, `o${o}`, 'camera.heic'), { force: true });
        else t.diagnostic(`sips writes a HEIC's orientation as irot: ${fs.readFileSync(path.join(src, 'o6', 'camera.heic')).includes('irot')}`);
        const summary = copyPhotos(src, photos, { maxSide: 200, log: () => {} });
        assert.deepEqual([summary.copied.files, summary.converted.files, summary.errors.length], [8, heic ? 24 : 16, 0]);
        const outputs = [['copied.jpg', 160, 96], ['shrunk.jpg', 200, 133], ['progressive.jpg', 160, 96], ...(heic ? [['camera.jpg', 200, 133]] : [])];
        for (let o = 1; o <= 8; o++) {
            for (const [name, w, h] of outputs) {
                const file = path.join(photos, `o${o}`, name), out = fs.readFileSync(file), view = shown(out), what = `orientation ${o}, ${name}`;
                assert.deepEqual([view.w, view.h, layout(view)], [w, h, 'TL TR BL BR'], what);
                assert.equal(layout(sipsShown(file, bmp)), 'TL TR BL BR', `${what}, as macOS shows it`);
                assert.deepEqual([framesOf(out), jpegFacts(out).orientation], [[0xc0], name === 'copied.jpg' ? o : 0], what);
            }
        }
    });

test('sips: PNG, GIF, TIFF and BMP become upright baseline JPEG, transparency on white, Display P3 in sRGB', { skip: noSips }, () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos'), scene = quadrants(120, 80);
    const bmp = put(src, 'scene.bmp', bmpFile(scene));
    sips('-s', 'format', 'gif', bmp, '--out', path.join(src, 'gif.gif'));
    sips('-s', 'format', 'tiff', bmp, '--out', path.join(src, 'tiff.tiff'));
    put(src, 'png.png', pngFile(scene));
    put(src, 'alpha.png', pngFile(scene, x => (x < 60 ? 0 : 255)));
    const p3 = '/System/Library/ColorSync/Profiles/Display P3.icc', orange = { w: 32, h: 32, px: Buffer.alloc(32 * 32 * 3) };
    for (let i = 0; i < orange.px.length; i += 3) orange.px.set([200, 100, 50], i);
    if (fs.existsSync(p3)) sips('-e', p3, put(dir, 'orange.png', pngFile(orange)), '--out', path.join(src, 'p3.png'));
    const summary = copyPhotos(src, photos, { log: () => {} });
    assert.deepEqual([summary.converted.files, summary.errors.length], [fs.existsSync(p3) ? 6 : 5, 0]);
    for (const name of ['scene.jpg', 'gif.jpg', 'tiff.jpg', 'png.jpg']) {
        const out = fs.readFileSync(path.join(photos, name)), view = shown(out);
        assert.deepEqual([framesOf(out), view.w, view.h, layout(view)], [[0xc0], 120, 80, 'TL TR BL BR'], name);
    }
    const alpha = shown(fs.readFileSync(path.join(photos, 'alpha.jpg')));
    assert(near(pixel(alpha, 30, 20), [255, 255, 255], 12) && near(pixel(alpha, 30, 60), [255, 255, 255], 12), 'transparency on white');
    assert.deepEqual(layout(alpha).split(' ').filter((_, i) => i % 2), ['TR', 'BR']);
    if (fs.existsSync(p3)) {
        const colour = pixel(shown(fs.readFileSync(path.join(photos, 'p3.jpg'))), 16, 16);
        assert(near(colour, [215, 93, 31], 8), `Display P3 (200, 100, 50) is sRGB (215, 93, 31), not ${colour}`);
    }
});

test('sips: --keep-size keeps the size, within the iPod\'s 32,767 pixels a side and 12 MiB', { skip: noSips }, () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'Photos');
    const strip = { w: 33000, h: 8, px: Buffer.alloc(33000 * 8 * 3) }, noise = { w: 4800, h: 3600, px: Buffer.alloc(4800 * 3600 * 3) };
    for (let i = 0; i < strip.px.length; i += 3) strip.px.set((i / 3) % strip.w < strip.w / 2 ? COLORS.TL : COLORS.BL, i);
    for (let i = 0, s = 12345; i < noise.px.length; i++) noise.px[i] = (s = (Math.imul(s, 1103515245) + 12345) >>> 0) >>> 24;
    put(src, 'wide.bmp', bmpFile(strip));
    put(src, 'noise.bmp', bmpFile(noise));
    const padding = Array.from({ length: 200 }, () => segment(0xef, Buffer.alloc(65533, 0x20)));
    put(src, 'padded.jpg', withSegments(jpegOf(quadrants(640, 480)), ...padding));
    const big = put(src, 'big.jpg', jpegOf(stripes(1600, 1200)));
    const summary = copyPhotos(src, photos, { keepSize: true, log: () => {} });
    assert.deepEqual([summary.copied.files, summary.converted.files, summary.errors.length], [1, 3, 0]);
    assert(fs.readFileSync(path.join(photos, 'big.jpg')).equals(fs.readFileSync(big)));
    const facts = name => {
        const out = fs.readFileSync(path.join(photos, name));
        return { ...jpegFacts(out), size: out.length, frames: framesOf(out) };
    };
    const wide = facts('wide.jpg'), noisy = facts('noise.jpg'), padded = facts('padded.jpg');
    assert.deepEqual([wide.problem, wide.width, wide.frames], ['', 32767, [0xc0]]);
    assert(wide.height >= 7 && wide.height <= 8, `height ${wide.height}`);
    assert.deepEqual([noisy.problem, noisy.frames], ['', [0xc0]]);
    assert(noisy.size <= 12 << 20 && noisy.width < 4800 && noisy.width > 2400, `noise: ${noisy.width} x ${noisy.height}, ${noisy.size} bytes`);
    assert(Math.abs(noisy.width / noisy.height - 4 / 3) < 0.01);
    assert.deepEqual([padded.problem, padded.width, padded.height, padded.size < 1 << 20], ['', 640, 480, true]);
});

test('sips: the command line, at the default 1,024 pixels; --dry-run writes nothing; a rerun copies nothing', { skip: noSips }, () => {
    const dir = scratch(), src = path.join(dir, 'src'), photos = path.join(dir, 'IPOD', 'Photos');
    fs.mkdirSync(path.dirname(photos));
    put(src, 'Album/small.jpg', jpegOf(quadrants(320, 240)));
    put(src, 'Album/wide.png', pngFile(quadrants(1600, 1000)));
    const cli = (...extra) => spawnSync(process.execPath, [tool, src, photos, ...extra], { encoding: 'utf8' });
    const dry = cli('--dry-run');
    assert.equal(dry.status, 0, dry.stderr);
    assert.match(dry.stdout, /convert {3}Album\/wide\.png -> wide\.jpg {2}\(PNG image to baseline JPEG of at most 1024 pixels\)/);
    assert(!fs.existsSync(photos));
    const first = cli();
    assert.equal(first.status, 0, first.stderr + first.stdout);
    assert.match(first.stdout, /copied {6}1 file byte for byte, /);
    assert.match(first.stdout, /converted {3}1 file to baseline JPEG, /);
    assert.deepEqual(listing(photos), ['Album/small.jpg', 'Album/wide.jpg']);
    const wide = shown(fs.readFileSync(path.join(photos, 'Album', 'wide.jpg')));
    assert.deepEqual([wide.w, wide.h, layout(wide)], [DEFAULT_MAX_SIDE, 640, 'TL TR BL BR']);
    const before = snapshot(photos);
    const second = cli();
    assert.equal(second.status, 0, second.stderr);
    assert.match(second.stdout, / {6}2 {2}already on the iPod/);
    assert.deepEqual(snapshot(photos), before);
});
