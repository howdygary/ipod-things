// SPDX-License-Identifier: GPL-3.0-only
// Synthetic fixtures only; no recordings or copyrighted firmware.
export function crc(bytes, bits, polynomial) {
    let value = 0;
    for (const byte of bytes) {
        value ^= byte << (bits - 8);
        for (let k = 0; k < 8; k++)
            value = ((value << 1) ^ (value & (1 << (bits - 1)) ? polynomial : 0)) & ((1 << bits) - 1);
    }
    return value;
}

class Bits {
    bytes = [];
    value = 0;
    count = 0;
    put(value, bits) {
        for (let k = bits - 1; k >= 0; k--) {
            this.value = (this.value << 1) | ((value >>> k) & 1);
            if (++this.count === 8) {
                this.bytes.push(this.value);
                this.value = this.count = 0;
            }
        }
    }
    finish() {
        if (this.count) this.put(0, 8 - this.count);
        return Buffer.from(this.bytes);
    }
}

function utf8(value) {
    if (value < 128) return [value];
    if (value < 2048) return [0xc0 | (value >> 6), 0x80 | (value & 63)];
    if (value < 65536) return [0xe0 | (value >> 12), 0x80 | ((value >> 6) & 63), 0x80 | (value & 63)];
    return [0xf0 | (value >> 18), 0x80 | ((value >> 12) & 63), 0x80 | ((value >> 6) & 63), 0x80 | (value & 63)];
}

function frame({samples, number, variable = false, mode = 'verbatim', assignment = 1, wasted = 0}) {
    const n = samples.length;
    const h = Buffer.from([0xff, variable ? 0xf9 : 0xf8, 0x79, (assignment << 4) | 8,
        ...utf8(number), (n - 1) >> 8, (n - 1) & 255]);
    const header = Buffer.concat([h, Buffer.from([crc(h, 8, 7)])]);
    const bits = new Bits();
    const channels = samples.map(([l, r]) => {
        if (assignment === 8) return [l, l - r];
        if (assignment === 9) return [l - r, r];
        if (assignment === 10) return [Math.floor((l + r) / 2), l - r];
        return [l, r];
    });
    for (let c = 0; c < 2; c++) {
        const depth = 16 + ((assignment === 8 && c === 1) || (assignment === 9 && c === 0) ||
            (assignment === 10 && c === 1) ? 1 : 0) - wasted;
        const order = mode === 'wide-lpc' ? 9 : mode === 'lpc' ? 4 : mode === 'fixed' ? 1 : 0;
        const type = mode === 'constant' ? 0 : mode === 'fixed' ? 9 : order ? 31 + order : 1;
        bits.put((type << 1) | (wasted ? 1 : 0), 8);
        if (wasted) {
            bits.put(0, wasted - 1);
            bits.put(1, 1);
        }
        const values = channels.map(pair => pair[c] >> wasted);
        if (mode === 'constant') bits.put(values[0], depth);
        else if (!order) {
            for (const v of values) bits.put(v, depth);
        } else {
            for (let k = 0; k < order; k++) bits.put(values[k], depth);
            if (mode !== 'fixed') {
                bits.put(14, 4); // 15-bit LPC coefficients, zero shift
                bits.put(0, 5);
                const coefficients = mode === 'wide-lpc'
                    ? [10000, -10000, 10000, -10000, 10000, -10000, 10000, -10000, 1]
                    : [1, 0, 0, 0];
                for (const v of coefficients) bits.put(v, 15);
            }
            bits.put(0, 2); // Rice method 0, one partition, k=0
            bits.put(0, 4);
            bits.put(0, 4);
            for (let k = order; k < n; k++) bits.put(1, 1);
        }
    }
    const body = Buffer.concat([header, bits.finish()]);
    const checksum = crc(body, 16, 0x8005);
    return Buffer.concat([body, Buffer.from([checksum >> 8, checksum & 255])]);
}

export function fixture({blocks = [4608, 4608, 17], mode = 'verbatim', assignment = 1,
    variable = false, wasted = 0, unknownTotal = false} = {}) {
    let sample = 0;
    const frames = [], pairs = [], offsets = [];
    for (const [index, n] of blocks.entries()) {
        const samples = Array.from({length: n}, (_, k) => {
            if (mode !== 'verbatim') return [4, -12];
            const i = sample + k;
            const mask = (1 << (wasted + (assignment === 10 && wasted ? 1 : 0))) - 1;
            return [(((i * 1709) & 65535) - 32768) & ~mask,
                (((i * 7919 + 1) & 65535) - 32768) & ~mask];
        });
        offsets.push(42 + frames.reduce((s, f) => s + f.length, 0));
        frames.push(frame({samples, number: variable ? sample : index, variable, mode, assignment, wasted}));
        pairs.push(...samples);
        sample += n;
    }
    const info = Buffer.alloc(34);
    info.writeUInt16BE(Math.max(16, Math.min(...blocks)), 0);
    info.writeUInt16BE(Math.max(16, ...blocks), 2);
    const packed = (44100n << 44n) | (1n << 41n) | (15n << 36n) | (unknownTotal ? 0n : BigInt(sample));
    info.writeBigUInt64BE(packed, 10);
    const pcm = Buffer.alloc(pairs.length * 4);
    pairs.forEach(([l, r], i) => { pcm.writeInt16LE(l, i * 4); pcm.writeInt16LE(r, i * 4 + 2); });
    return {flac: Buffer.concat([Buffer.from('fLaC'), Buffer.from([128, 0, 0, 34]), info, ...frames]),
        pcm, offsets, frames};
}

export function wav(pcm, {rate = 44100, channels = 2, depth = 16} = {}) {
    const h = Buffer.alloc(44);
    h.write('RIFF');
    h.writeUInt32LE(pcm.length + 36, 4);
    h.write('WAVEfmt ', 8);
    h.writeUInt32LE(16, 16);
    h.writeUInt16LE(1, 20);
    h.writeUInt16LE(channels, 22);
    h.writeUInt32LE(rate, 24);
    h.writeUInt32LE(rate * channels * depth / 8, 28);
    h.writeUInt16LE(channels * depth / 8, 32);
    h.writeUInt16LE(depth, 34);
    h.write('data', 36);
    h.writeUInt32LE(pcm.length, 40);
    return Buffer.concat([h, pcm]);
}
