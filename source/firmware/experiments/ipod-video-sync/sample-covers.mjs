// SPDX-License-Identifier: GPL-3.0-only
// Generated abstract covers for the album art tests, as baseline JPEG, with no dependencies: a
// two-hue gradient with rings and a band, different for every name. The encoder is the JPEG
// standard's baseline process (Annex K tables, YCbCr, 4:2:0 or 4:4:4).
//   import { paintCover, encodeJpeg, coverJpeg } from './sample-covers.mjs';

function hash(s) {
    let h = 2166136261;
    for (const c of Buffer.from(s)) { h ^= c; h = Math.imul(h, 16777619) >>> 0; }
    return h;
}

function hsv(h, s, v) {
    const i = Math.floor(h * 6), f = h * 6 - i, p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    return [[v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q]][i % 6].map(x => x * 255);
}

/** RGB pixels (3 bytes each, rows top down) of the cover for `name`, w x h. */
export function paintCover(name, w, h) {
    let r = hash(name);
    const rnd = () => { r = Math.imul(r ^ (r >>> 15), 2246822507) >>> 0; r = (r ^ (r >>> 13)) >>> 0; return r / 4294967296; };
    const h1 = rnd(), h2 = (h1 + 0.35 + rnd() * 0.3) % 1, ang = rnd() * Math.PI;
    const c1 = hsv(h1, 0.75, 0.95), c2 = hsv(h2, 0.8, 0.45), c3 = hsv((h1 + 0.5) % 1, 0.25, 1);
    const s = Math.min(w, h), cx = w * (0.3 + rnd() * 0.4), cy = h * (0.3 + rnd() * 0.4), ring = s * (0.07 + rnd() * 0.05);
    const px = Buffer.alloc(w * h * 3);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        const t = Math.min(1, Math.max(0, ((x - w / 2) * Math.cos(ang) + (y - h / 2) * Math.sin(ang)) / s + 0.5));
        let c = c1.map((v, i) => v + (c2[i] - v) * t);
        const d = Math.hypot(x - cx, y - cy);
        if (d < s * 0.35 && Math.floor(d / ring) % 2 === 0) c = c.map((v, i) => v * 0.55 + c3[i] * 0.45);
        if (Math.abs(x + y - (cx + cy) - s * 0.2) < s * 0.045) c = c.map(v => v * 0.35);
        for (let i = 0; i < 3; i++) px[(y * w + x) * 3 + i] = Math.round(c[i]);
    }
    return px;
}

const ZZ = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21,
    28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55,
    62, 63];
const QL = [16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51,
    87, 80, 62, 18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92,
    95, 98, 112, 100, 103, 99];
const QC = [17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99,
    ...Array(36).fill(99)];
const AC_L_VALS = [0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71,
    0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a,
    0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45,
    0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a,
    0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96,
    0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9,
    0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa];
const AC_C_VALS = [0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22,
    0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24,
    0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44,
    0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94,
    0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7,
    0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa];
const TABLES = {
    dcL: [[0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]],
    dcC: [[0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]],
    acL: [[0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d], AC_L_VALS],
    acC: [[0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77], AC_C_VALS],
};

function codes([bits, vals]) {
    const t = new Map();
    let code = 0, k = 0;
    for (let len = 1; len <= 16; len++) {
        for (let i = 0; i < bits[len - 1]; i++) t.set(vals[k++], [code++, len]);
        code <<= 1;
    }
    return t;
}
const HUFF = Object.fromEntries(Object.entries(TABLES).map(([k, v]) => [k, codes(v)]));
const COS = Array.from({ length: 8 }, (_, u) => Array.from({ length: 8 }, (_, x) =>
    Math.cos((2 * x + 1) * u * Math.PI / 16) * (u ? 1 : Math.SQRT1_2) / 2));

function fdct(b) {
    const t = new Float64Array(64), out = new Float64Array(64);
    for (let y = 0; y < 8; y++) for (let u = 0; u < 8; u++) {
        let s = 0;
        for (let x = 0; x < 8; x++) s += b[y * 8 + x] * COS[u][x];
        t[y * 8 + u] = s;
    }
    for (let u = 0; u < 8; u++) for (let v = 0; v < 8; v++) {
        let s = 0;
        for (let y = 0; y < 8; y++) s += t[y * 8 + u] * COS[v][y];
        out[v * 8 + u] = s;
    }
    return out;
}

class Bits {
    constructor() { this.out = []; this.acc = 0; this.n = 0; }
    put(code, len) {
        for (let i = len - 1; i >= 0; i--) {
            this.acc = (this.acc << 1) | ((code >> i) & 1);
            if (++this.n === 8) {
                this.out.push(this.acc);
                if (this.acc === 0xff) this.out.push(0);
                this.acc = 0;
                this.n = 0;
            }
        }
    }
    flush() { if (this.n) this.put((1 << (8 - this.n)) - 1, 8 - this.n); }
}

const category = v => { let a = Math.abs(v), n = 0; while (a) { n++; a >>= 1; } return n; };

/** Baseline JPEG of RGB pixels. `sof` 0xc2 marks it progressive (a file the iPod's decoder refuses). */
export function encodeJpeg(rgb, w, h, { quality = 85, subsample = true, sof = 0xc0 } = {}) {
    const scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    const table = base => base.map(v => Math.min(255, Math.max(1, Math.floor((v * scale + 50) / 100))));
    const ql = table(QL), qc = table(QC);
    const n = w * h, Y = new Float64Array(n), Cb = new Float64Array(n), Cr = new Float64Array(n);
    for (let i = 0; i < n; i++) {
        const r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
        Y[i] = 0.299 * r + 0.587 * g + 0.114 * b;
        Cb[i] = -0.168736 * r - 0.331264 * g + 0.5 * b + 128;
        Cr[i] = 0.5 * r - 0.418688 * g - 0.081312 * b + 128;
    }
    const at = (p, x, y) => p[Math.min(h - 1, y) * w + Math.min(w - 1, x)];
    const hs = subsample ? 2 : 1;
    const chroma = (p, x, y) => hs === 1 ? at(p, x, y)
        : (at(p, 2 * x, 2 * y) + at(p, 2 * x + 1, 2 * y) + at(p, 2 * x, 2 * y + 1) + at(p, 2 * x + 1, 2 * y + 1)) / 4;
    const bits = new Bits();
    const block = (get, q, dc, ac, prev) => {
        const b = new Float64Array(64);
        for (let y = 0; y < 8; y++) for (let x = 0; x < 8; x++) b[y * 8 + x] = get(x, y) - 128;
        const f = fdct(b), z = ZZ.map(k => Math.round(f[k] / q[k]));
        const diff = z[0] - prev, dcat = category(diff);
        bits.put(...HUFF[dc].get(dcat));
        if (dcat) bits.put(diff >= 0 ? diff : diff + (1 << dcat) - 1, dcat);
        let run = 0;
        for (let k = 1; k < 64; k++) {
            if (!z[k]) { run++; continue; }
            while (run > 15) { bits.put(...HUFF[ac].get(0xf0)); run -= 16; }
            const c = category(z[k]);
            bits.put(...HUFF[ac].get((run << 4) | c));
            bits.put(z[k] >= 0 ? z[k] : z[k] + (1 << c) - 1, c);
            run = 0;
        }
        if (run) bits.put(...HUFF[ac].get(0));
        return z[0];
    };
    let pY = 0, pCb = 0, pCr = 0;
    for (let my = 0; my < h; my += 8 * hs) for (let mx = 0; mx < w; mx += 8 * hs) {
        for (let by = 0; by < hs; by++) for (let bx = 0; bx < hs; bx++)
            pY = block((x, y) => at(Y, mx + bx * 8 + x, my + by * 8 + y), ql, 'dcL', 'acL', pY);
        const cx = mx / hs, cy = my / hs;
        pCb = block((x, y) => chroma(Cb, cx + x, cy + y), qc, 'dcC', 'acC', pCb);
        pCr = block((x, y) => chroma(Cr, cx + x, cy + y), qc, 'dcC', 'acC', pCr);
    }
    bits.flush();
    const seg = (marker, body) => Buffer.concat([Buffer.from([0xff, marker, (body.length + 2) >> 8, (body.length + 2) & 255]), Buffer.from(body)]);
    const dht = ['dcL', 'acL', 'dcC', 'acC'].flatMap((k, i) => [[0x00, 0x10, 0x01, 0x11][i], ...TABLES[k][0], ...TABLES[k][1]]);
    return Buffer.concat([
        Buffer.from([0xff, 0xd8]),
        seg(0xe0, [0x4a, 0x46, 0x49, 0x46, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0]),
        seg(0xdb, [0, ...ZZ.map(k => ql[k]), 1, ...ZZ.map(k => qc[k])]),
        seg(sof, [8, h >> 8, h & 255, w >> 8, w & 255, 3, 1, (hs << 4) | hs, 0, 2, 0x11, 1, 3, 0x11, 1]),
        seg(0xc4, dht),
        seg(0xda, [3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0]),
        Buffer.from(bits.out),
        Buffer.from([0xff, 0xd9]),
    ]);
}

/** The JPEG cover for `name`: `size` square (or width x height), 4:2:0 unless subsample is false. */
export function coverJpeg(name, { size = 300, width = size, height = size, quality = 85, subsample = true, progressive = false } = {}) {
    return encodeJpeg(paintCover(name, width, height), width, height, { quality, subsample, sof: progressive ? 0xc2 : 0xc0 });
}
