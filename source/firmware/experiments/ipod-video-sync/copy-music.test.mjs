// SPDX-License-Identifier: GPL-3.0-only
// copy-music.mjs: FAT32 names, FLAC and MP4 reading, the MP4 tag writer, covers, the encoders' command lines, and whole
// runs with a stand-in encoder; on macOS also afconvert and sips themselves (results checked with afinfo).
//   node --test copy-music.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { after, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import * as zlib from 'node:zlib';
import {
    SKIP, afconvertSteps, alacTarget, buildUdta, copyMusic, encodingItem, ffmpegArgs, fitName, ilstItems, imageKind,
    jpegProblem, needsReencode, pickEncoder, pickPicture, readFlac, readMp4Audio, readMp4Tags, rewriteMp4, sameMtime,
    sanitizeName, tagItems, tagsFromVorbis, uniqueName,
} from './copy-music.mjs';

const tool = path.join(path.dirname(fileURLToPath(import.meta.url)), 'copy-music.mjs');
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'copy-music-test-'));
after(() => { if (!process.env.COPY_MUSIC_KEEP) fs.rmSync(work, { recursive: true, force: true }); else console.log(work); });
let scratches = 0;
const scratch = () => {
    const dir = path.join(work, String(++scratches));
    fs.mkdirSync(dir);
    return dir;
};
const has = (command, args) => !spawnSync(command, args, { stdio: 'ignore' }).error;
const macTool = command => process.platform === 'darwin' && has(command, command === 'sips' ? ['-v'] : ['-h']);
const run = (command, args) => {
    const r = spawnSync(command, args, { encoding: 'utf8' });
    assert.equal(r.status, 0, `${command} ${args.join(' ')}: ${r.stderr}${r.stdout}`);
    return r.stdout;
};

const be16 = v => { const b = Buffer.alloc(2); b.writeUInt16BE(v); return b; };
const be32 = v => { const b = Buffer.alloc(4); b.writeUInt32BE(v >>> 0); return b; };
const le32 = v => { const b = Buffer.alloc(4); b.writeUInt32LE(v); return b; };
const box = (type, ...parts) => { const body = Buffer.concat(parts); return Buffer.concat([be32(8 + body.length), Buffer.from(type, 'latin1'), body]); };
const full = (type, verFlags, ...parts) => box(type, be32(verFlags), ...parts);
const dataBox = (type, payload) => box('data', be32(type), be32(0), payload);
const text = (type, value) => box(type, dataBox(1, Buffer.from(value)));
const freeform = (name, value) => box('----', full('mean', 0, Buffer.from('com.apple.iTunes')), full('name', 0, Buffer.from(name)), dataBox(1, Buffer.from(value)));

/** The boxes of an MP4 buffer in [start, end). */
function boxes(buf, start = 0, end = buf.length) {
    const out = [];
    for (let pos = start; pos + 8 <= end; pos += buf.readUInt32BE(pos)) {
        out.push({ type: buf.toString('latin1', pos + 4, pos + 8), start: pos, body: pos + 8, end: pos + buf.readUInt32BE(pos) });
    }
    return out;
}
const find = (buf, ...types) => types.reduce((at, type) => at && boxes(buf, at.body, at.end).find(b => b.type === type), { body: 0, end: buf.length });
function chunkOffsets(buf) {
    const stbl = find(buf, 'moov', 'trak', 'mdia', 'minf', 'stbl');
    const table = boxes(buf, stbl.body, stbl.end).find(b => b.type === 'stco' || b.type === 'co64');
    const wide = table.type === 'co64';
    return Array.from({ length: buf.readUInt32BE(table.body + 4) }, (_, i) =>
        (wide ? Number(buf.readBigUInt64BE(table.body + 8 + 8 * i)) : buf.readUInt32BE(table.body + 8 + 4 * i)));
}

const CHUNKS = [Buffer.from('first chunk of samples'), Buffer.from('second chunk'), Buffer.from('third')];

/** A small MP4 with one sound track: AAC ('mp4a'), or Apple Lossless ('alac') whose sample entry says 2 channels, 16-bit,
 * 44.1 kHz as afconvert writes it while its magic cookie has the real values; CHUNKS in one mdat; `items` in its ilst. */
function mp4({ format = 'alac', bits = 16, rate = 44100, channels = 2, moovFirst = true, free = 0, co64 = false,
    items = [text('\xa9too', 'Sample Encoder 1.0')] } = {}) {
    const cookie = Buffer.alloc(24);
    cookie.writeUInt32BE(4096, 0);
    cookie.set([0, bits, 40, 10, 14, channels], 4);
    cookie.writeUInt16BE(255, 10);
    cookie.writeUInt32BE(rate, 20);
    const sound = (type, ...kids) => box(type, Buffer.alloc(6), be16(1), Buffer.alloc(8), be16(2), be16(16), Buffer.alloc(4), be32(44100 * 65536), ...kids);
    const entry = format === 'alac' ? sound('alac', full('alac', 0, cookie)) : sound(format);
    const moov = mdatAt => {
        let at = mdatAt + 8;
        const offsets = CHUNKS.map(c => (at += c.length) - c.length);
        const stco = co64 ? full('co64', 0, be32(CHUNKS.length), ...offsets.map(o => Buffer.concat([be32(0), be32(o)])))
            : full('stco', 0, be32(CHUNKS.length), ...offsets.map(be32));
        const stbl = box('stbl', full('stsd', 0, be32(1), entry), full('stts', 0, be32(1), be32(CHUNKS.length), be32(4096)),
            full('stsc', 0, be32(1), be32(1), be32(1), be32(1)), full('stsz', 0, be32(0), be32(CHUNKS.length), ...CHUNKS.map(c => be32(c.length))), stco);
        const mdia = box('mdia', full('mdhd', 0, be32(0), be32(0), be32(rate), be32(4096 * CHUNKS.length), be32(0)),
            full('hdlr', 0, be32(0), Buffer.from('soun'), Buffer.alloc(12), Buffer.from('SoundHandler\0')), box('minf', full('smhd', 0, be32(0)), stbl));
        const udta = items.length ? [box('udta', full('meta', 0, full('hdlr', 0, be32(0), Buffer.from('mdirappl'), Buffer.alloc(10)), box('ilst', ...items)))] : [];
        return box('moov', full('mvhd', 0, be32(0), be32(0), be32(rate), be32(4096 * CHUNKS.length), Buffer.alloc(80)), box('trak', full('tkhd', 7, Buffer.alloc(80)), mdia), ...udta);
    };
    const ftyp = box('ftyp', Buffer.from('M4A '), be32(0), Buffer.from('M4A mp42isom'));
    const pad = free ? box('free', Buffer.alloc(free)) : Buffer.alloc(0);
    const mdat = box('mdat', ...CHUNKS);
    if (!moovFirst) return Buffer.concat([ftyp, pad, mdat, moov(ftyp.length + pad.length)]);
    return Buffer.concat([ftyp, moov(ftyp.length + moov(0).length + pad.length), pad, mdat]);
}

function streamInfo({ rate, channels, bits, samples }) {
    const b = Buffer.alloc(34);
    b.writeUInt16BE(4096, 0);
    b.writeUInt16BE(4096, 2);
    b.writeBigUInt64BE(BigInt(rate) << 44n | BigInt(channels - 1) << 41n | BigInt(bits - 1) << 36n | BigInt(samples), 10);
    return b;
}
const vorbisComment = comments => Buffer.concat([le32(6), Buffer.from('sample'), le32(comments.length),
    ...comments.flatMap(c => [le32(Buffer.byteLength(c)), Buffer.from(c)])]);
const flacPicture = ({ type = 3, mime = 'image/jpeg', data }) => Buffer.concat([be32(type), be32(mime.length), Buffer.from(mime, 'latin1'),
    be32(5), Buffer.from('front'), be32(1), be32(1), be32(24), be32(0), be32(data.length), data]);

/** "fLaC", metadata blocks ([type, body]), then `frames`. */
function flacFile(blocks, frames = Buffer.alloc(0)) {
    return Buffer.concat([Buffer.from('fLaC'), ...blocks.map(([type, body], i) => {
        const h = be32(body.length);
        h[0] = type | (i === blocks.length - 1 ? 0x80 : 0);
        return Buffer.concat([h, body]);
    }), frames]);
}
const flac = ({ rate = 96000, channels = 2, bits = 24, samples = 96000, comments = [], pictures = [] } = {}) =>
    flacFile([[0, streamInfo({ rate, channels, bits, samples })], [4, vorbisComment(comments)], ...pictures.map(p => [6, flacPicture(p)])]);

/** A real FLAC (from afconvert) with its comment and picture blocks replaced. */
function retagFlac(buf, comments, pictures = []) {
    const keep = [];
    let p = 4;
    for (let last = false; !last;) {
        const type = buf[p] & 127, length = buf.readUIntBE(p + 1, 3);
        last = (buf[p] & 128) !== 0;
        if (type !== 1 && type !== 4 && type !== 6) keep.push([type, buf.subarray(p + 4, p + 4 + length)]);
        p += 4 + length;
    }
    return flacFile([...keep, [4, vorbisComment(comments)], ...pictures.map(x => [6, flacPicture(x)])], buf.subarray(p));
}

/** JPEG headers (no real image data) with the given frame and scan. */
function jpeg({ sof = 0xc0, precision = 8, width = 64, height = 64, components = 3, sampling = [0x22, 0x11, 0x11], scan = components, size = 0 } = {}) {
    const seg = (marker, body) => Buffer.concat([Buffer.from([0xff, marker]), be16(body.length + 2), Buffer.from(body)]);
    const frame = [precision, height >> 8, height & 255, width >> 8, width & 255, components];
    for (let i = 0; i < components; i++) frame.push(i + 1, sampling[i] ?? 0x11, i ? 1 : 0);
    const sos = [scan];
    for (let i = 0; i < scan; i++) sos.push(i + 1, i ? 0x11 : 0);
    const head = Buffer.concat([Buffer.from([0xff, 0xd8]), seg(0xe0, [...Buffer.from('JFIF\0'), 1, 1, 0, 0, 1, 0, 1, 0, 0]),
        seg(0xdb, [0, ...Array(64).fill(1)]), seg(sof, frame), seg(0xda, [...sos, 0, 63, 0])]);
    return Buffer.concat([head, Buffer.alloc(Math.max(16, size - head.length - 2), 0x55), Buffer.from([0xff, 0xd9])]);
}

/** A real progressive JPEG: 8 x 8 grey, one component, a DC scan and an AC scan. */
function progressiveJpeg() {
    const seg = (marker, body) => Buffer.concat([Buffer.from([0xff, marker]), be16(body.length + 2), Buffer.from(body)]);
    const table = cls => seg(0xc4, [cls, 1, ...Array(15).fill(0), 0]);
    return Buffer.concat([Buffer.from([0xff, 0xd8]), seg(0xdb, [0, ...Array(64).fill(1)]), seg(0xc2, [8, 0, 8, 0, 8, 1, 1, 0x11, 0]),
        table(0x00), seg(0xda, [1, 1, 0x00, 0, 0, 0]), Buffer.from([0x7f]),
        table(0x10), seg(0xda, [1, 1, 0x00, 1, 63, 0]), Buffer.from([0x7f]), Buffer.from([0xff, 0xd9])]);
}

const CRC = Array.from({ length: 256 }, (_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    return c >>> 0;
});
const crc32 = buf => (buf.reduce((c, b) => CRC[(c ^ b) & 255] ^ (c >>> 8), 0xffffffff) ^ 0xffffffff) >>> 0;

/** A real RGB PNG of width x height. */
function png(width = 16, height = 12) {
    const chunk = (type, data) => {
        const body = Buffer.concat([Buffer.from(type, 'latin1'), data]);
        return Buffer.concat([be32(data.length), body, be32(crc32(body))]);
    };
    const rows = Buffer.alloc((width * 3 + 1) * height);
    for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) rows.set([x * 15, y * 20, 128], y * (width * 3 + 1) + 1 + x * 3);
    return Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
        chunk('IHDR', Buffer.concat([be32(width), be32(height), Buffer.from([8, 2, 0, 0, 0])])), chunk('IDAT', zlib.deflateSync(rows)), chunk('IEND', Buffer.alloc(0))]);
}

/** A WAV of sines, one pitch per channel. */
function wav({ rate, bits, channels, seconds = 0.5 }) {
    const frames = Math.round(rate * seconds), bytes = bits / 8, data = Buffer.alloc(frames * channels * bytes);
    for (let i = 0; i < frames; i++) for (let c = 0; c < channels; c++) {
        data.writeIntLE(Math.round(Math.sin(2 * Math.PI * (330 + 110 * c) * i / rate) * 0.4 * 2 ** (bits - 1)), (i * channels + c) * bytes, bytes);
    }
    const fmt = Buffer.alloc(16);
    fmt.writeUInt16LE(1, 0);
    fmt.writeUInt16LE(channels, 2);
    fmt.writeUInt32LE(rate, 4);
    fmt.writeUInt32LE(rate * channels * bytes, 8);
    fmt.writeUInt16LE(channels * bytes, 12);
    fmt.writeUInt16LE(bits, 14);
    const chunk = (id, body) => Buffer.concat([Buffer.from(id), le32(body.length), body]);
    const body = Buffer.concat([Buffer.from('WAVE'), chunk('fmt ', fmt), chunk('data', data)]);
    return Buffer.concat([Buffer.from('RIFF'), le32(body.length), body]);
}
function wavData(buf) {
    for (let p = 12; p + 8 <= buf.length; p += 8 + buf.readUInt32LE(p + 4) + (buf.readUInt32LE(p + 4) & 1)) {
        if (buf.toString('latin1', p, p + 4) === 'data') return buf.subarray(p + 8, p + 8 + buf.readUInt32LE(p + 4));
    }
    return null;
}

const MP3 = Buffer.concat([Buffer.from('ID3\x03\0\0\0\0\0\0', 'latin1'), Buffer.from([0xff, 0xfb, 0x90, 0x44]), Buffer.alloc(413)]);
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

/** An encoder for the tests: a small 16-bit Apple Lossless MP4 at the job's rate and channels, laid out as afconvert
 * writes them (moov, free space, mdat) with an encoder tag. */
function fakeEncoder() {
    const jobs = [];
    return {
        jobs, name: 'sample encoder',
        convert(job) {
            jobs.push(job);
            fs.writeFileSync(job.output, mp4({ rate: job.rate, channels: job.channels, free: 3000 }));
        },
    };
}
/** An image converter for the tests: writes a baseline JPEG header 100 pixels wide. */
function fakeImages() {
    const calls = [];
    const convert = (input, output, kind) => {
        calls.push(kind);
        fs.writeFileSync(output, jpeg({ width: 100 }));
    };
    return Object.assign(convert, { calls });
}

test('names: FAT32 characters, trailing dots and spaces, device names, NFC', () => {
    assert.equal(sanitizeName('AC/DC: Live? <Best> "Of" *|\\'), 'AC_DC_ Live_ _Best_ _Of_ ___');
    assert.equal(sanitizeName('Album. . '), 'Album');
    assert.equal(sanitizeName('...'), '_');
    assert.equal(sanitizeName('tab\there\u0001.mp3'), 'tab_here_.mp3');
    assert.equal(sanitizeName('con'), 'con_');
    assert.equal(sanitizeName('NUL.mp3'), 'NUL_.mp3');
    assert.equal(sanitizeName('console.mp3'), 'console.mp3');
    assert.equal(sanitizeName('Cafe\u0301'), 'Caf\u00e9');
});

test('names: shortened at character boundaries within the byte limit, unique without case', () => {
    assert.equal(fitName('short.mp3', 50), 'short.mp3');
    assert.equal(fitName('\u3042'.repeat(100) + '.mp3', 50), '\u3042'.repeat(15) + '.mp3');
    assert.equal(fitName('Long Title . . . more.m4a', 19), 'Long Title.m4a');
    assert.equal(fitName('x.mp3', 0), null);
    const taken = new Set();
    assert.equal(uniqueName('Song.m4a', taken, 255), 'Song.m4a');
    assert.equal(uniqueName('SONG.m4a', taken, 255), 'SONG (2).m4a');
    assert.equal(uniqueName('song.M4A', taken, 255), 'song (3).M4A');
    assert.equal(uniqueName('cover.jpg', taken, 255, false), 'cover.jpg');
    assert.equal(uniqueName('Cover.JPG', taken, 255, false), null);
    assert.equal(uniqueName('a'.repeat(20) + '.mp3', taken, 24), 'a'.repeat(20) + '.mp3');
    assert.equal(uniqueName('a'.repeat(30) + '.mp3', taken, 24), 'a'.repeat(16) + ' (2).mp3');
});

test('times: the same on FAT32 within 2 seconds, or apart by whole quarter hours after a time zone change', () => {
    assert(sameMtime(0, 2000));
    assert(!sameMtime(0, 2001));
    assert(sameMtime(3600000 + 1500, 0));
    assert(sameMtime(0, 5.5 * 3600000));
    assert(!sameMtime(0, 600000));
    assert(!sameMtime(0, 15 * 3600000));
});

test('FLAC: STREAMINFO, Vorbis comments as libsync reads them, the front cover first', () => {
    const cover = jpeg(), dir = scratch();
    const id3 = Buffer.concat([Buffer.from('ID3\x03\0\0\0\0\0\x0a', 'latin1'), Buffer.alloc(10)]);
    const file = put(dir, 'a.flac', Buffer.concat([id3, flac({
        rate: 88200, bits: 24, channels: 2, samples: 12345,
        comments: ['title=Sample Song', 'ARTIST=Sample Artist', 'ARTIST=Second Artist', 'Album=Sample Album', 'ALBUM ARTIST=Sample Band',
            'TRACKNUMBER=03/12', 'DISCNUMBER= 1 ', 'DISCTOTAL=2', 'GENRE=Sample Genre', 'YEAR=1999', 'DATE=2001-05-06',
            'COMPOSER=Sample Composer', 'COMMENT=a=b'],
        pictures: [{ type: 0, mime: 'image/png', data: png() }, { type: 3, data: cover }, { type: 3, mime: '-->', data: Buffer.from('http://example.invalid/') }],
    })]));
    const info = readFlac(file);
    assert.deepEqual([info.rate, info.channels, info.bits, info.samples], [88200, 2, 24, 12345]);
    assert.deepEqual(tagsFromVorbis(info.comments), {
        title: 'Sample Song', artist: 'Sample Artist', album: 'Sample Album', albumArtist: 'Sample Band', genre: 'Sample Genre',
        date: '2001-05-06', composer: 'Sample Composer', track: 3, trackTotal: 12, disc: 1, discTotal: 2,
    });
    assert(pickPicture(info.pictures).data.equals(cover));
    assert.equal(pickPicture(info.pictures.filter(p => p.type !== 3)).mime, 'image/png');
    assert.equal(pickPicture(info.pictures.filter(p => p.mime === '-->')), null);
    const loose = tagsFromVorbis([['TRACKNUMBER', 'A1'], ['TOTALTRACKS', '9'], ['ALBUMARTIST', ''], ['ALBUM_ARTIST', 'Sample Band']]);
    assert.deepEqual([loose.track, loose.trackTotal, loose.albumArtist], [0, 9, 'Sample Band']);
    assert.throws(() => readFlac(put(dir, 'b.flac', MP3)), /not a FLAC file/);
});

test('MP4: AAC or Apple Lossless from the sample entry, bits, rate and channels from the magic cookie', () => {
    const dir = scratch();
    assert.equal(readMp4Audio(put(dir, 'aac.m4a', mp4({ format: 'mp4a' }))).format, 'mp4a');
    assert.deepEqual(readMp4Audio(put(dir, 'hires.m4a', mp4({ bits: 24, rate: 96000 }))),
        { format: 'alac', bits: 24, rate: 96000, channels: 2, entry: { channels: 2, bits: 16, rate: 44100 } });
    assert.throws(() => readMp4Audio(put(dir, 'not.m4a', MP3)), /not an MP4 file/);
    assert(!needsReencode({ bits: 16, rate: 48000, channels: 2 }));
    assert(needsReencode({ bits: 24, rate: 44100, channels: 2 }) && needsReencode({ bits: 16, rate: 88200, channels: 2 }));
    assert(needsReencode({ bits: 16, rate: 44100, channels: 6 }));
    const target = (rate, bits, channels) => alacTarget({ rate, bits, channels });
    assert.deepEqual(target(96000, 24, 2), { rate: 48000, bits: 16, channels: 2, lossy: true });
    assert.deepEqual([88200, 176400, 352800, 192000, 64000].map(r => target(r, 24, 2).rate), [44100, 44100, 44100, 48000, 48000]);
    assert.deepEqual(target(44100, 16, 2), { rate: 44100, bits: 16, channels: 2, lossy: false });
    assert.deepEqual(target(32000, 8, 1), { rate: 32000, bits: 16, channels: 1, lossy: false });
    assert.deepEqual(target(48000, 16, 6), { rate: 48000, bits: 16, channels: 2, lossy: true });
});

test('MP4 rewrite: our tags only, moov first, every chunk offset following the media', () => {
    const dir = scratch(), cover = jpeg({ size: 100000 });
    const tags = { title: 'Sample Song', artist: 'Sample Artist', albumArtist: 'Sample Band', album: 'Sample Album', genre: 'Sample Genre',
        date: '2001', composer: 'Sample Composer', track: 2, trackTotal: 9, disc: 1, discTotal: 2 };
    for (const [i, layout] of [{ free: 3000 }, { moovFirst: false }, { free: 0 }, { co64: true }].entries()) {
        const input = put(dir, 'in.m4a', mp4({ channels: 1, rate: 48000, items: [text('\xa9too', 'Sample Encoder'), freeform('iTunSMPB', ' 0 0 0')], ...layout }));
        const output = path.join(dir, `out-${i}.m4a`);
        rewriteMp4(input, output, buildUdta(tagItems(tags, { type: 13, data: cover })));
        const out = fs.readFileSync(output);
        assert.deepEqual(boxes(out).map(b => b.type), ['ftyp', 'moov', 'mdat'], JSON.stringify(layout));
        assert.deepEqual(chunkOffsets(out).map((o, i) => out.subarray(o, o + CHUNKS[i].length).toString()), CHUNKS.map(String));
        const read = readMp4Tags(output);
        assert.deepEqual({ ...read, covers: undefined }, { ...tags, covers: undefined });
        assert.deepEqual(read.covers.map(c => c.type), [13]);
        assert(read.covers[0].data.equals(cover));
        const moov = out.subarray(find(out, 'moov').start, find(out, 'moov').end);
        assert.deepEqual(ilstItems(moov).map(i => i.toString('latin1', 4, 8)), ['\xa9nam', '\xa9ART', 'aART', '\xa9alb', '\xa9gen', '\xa9day', '\xa9wrt', 'trkn', 'disk', 'covr']);
        // libsync reads trkn at +2 (track) and +4 (total) of the data, disk at +2
        const trkn = ilstItems(moov).find(i => i.toString('latin1', 4, 8) === 'trkn');
        assert.deepEqual([...trkn.subarray(24)], [0, 0, 0, 2, 0, 9, 0, 0]);
        assert.deepEqual(readMp4Audio(output), { format: 'alac', bits: 16, rate: 48000, channels: 1, entry: { channels: 1, bits: 16, rate: 48000 } });
    }
    const plain = path.join(dir, 'plain.m4a');
    rewriteMp4(put(dir, 'in.m4a', mp4()), plain, buildUdta([]));
    assert.equal(find(fs.readFileSync(plain), 'moov', 'udta'), undefined);
    assert(encodingItem(freeform('iTunSMPB', ' 0')) && encodingItem(text('\xa9too', 'x')));
    assert(!encodingItem(freeform('iTunNORM', ' 0')) && !encodingItem(text('\xa9nam', 'x')));
});

test('covers: what vart.c can decode (foldersync rbjpeg: baseline, 8-bit, 1 or 3 components, chroma 1 x 1)', () => {
    assert.deepEqual([jpeg(), png(), Buffer.from('GIF89a'), Buffer.from('BM00'), Buffer.from('II*\0'), Buffer.from('RIFF0000WEBP'), MP3].map(imageKind),
        ['jpeg', 'png', 'gif', 'bmp', 'tiff', 'webp', '']);
    for (const ok of [jpeg(), jpeg({ sof: 0xc1 }), jpeg({ sampling: [0x11, 0x11, 0x11] }), jpeg({ sampling: [0x21, 0x11, 0x11] }),
        jpeg({ components: 1, sampling: [0x22], scan: 1 }), jpeg({ width: 8192 })]) assert.equal(jpegProblem(ok), '');
    const problems = [
        [jpeg({ sof: 0xc2 }), /progressive/], [progressiveJpeg(), /progressive/], [jpeg({ sof: 0xc9 }), /arithmetic/],
        [jpeg({ sof: 0xc3 }), /lossless/], [jpeg({ precision: 12 }), /12-bit/], [jpeg({ components: 4, sampling: [0x11, 0x11, 0x11, 0x11] }), /CMYK/],
        [jpeg({ sampling: [0x41, 0x11, 0x11] }), /subsampling/], [jpeg({ sampling: [0x22, 0x21, 0x11] }), /subsampling/],
        [jpeg({ scan: 1 }), /scan per colour/], [jpeg({ width: 8193 }), /pixels wide/], [jpeg({ size: (8 << 20) + 1 }), /8 MiB/],
        [png(), /not a JPEG/], [jpeg().subarray(0, 30), /damaged/],
    ];
    for (const [bytes, problem] of problems) assert.match(jpegProblem(bytes), problem);
});

test('encoders: afconvert and ffmpeg command lines', () => {
    const job = (rate, bits, channels) => ({ input: 'in.flac', output: 'out.m4a', intermediate: 'mix.caf', ...alacTarget({ rate, bits, channels }), sourceChannels: channels });
    assert.deepEqual(afconvertSteps(job(44100, 16, 2)), [['afconvert', ['-f', 'm4af', '-d', 'alac@44100/1', 'in.flac', 'out.m4a']]]);
    assert.deepEqual(afconvertSteps(job(96000, 24, 2)), [['afconvert', ['-f', 'm4af', '-d', 'alac@48000/1', '--dither', '1', 'in.flac', 'out.m4a']]]);
    assert.deepEqual(afconvertSteps(job(48000, 16, 6)), [
        ['afconvert', ['-f', 'caff', '-d', 'LEF32@48000', '-c', '2', '--mix', 'in.flac', 'mix.caf']],
        ['afconvert', ['-f', 'm4af', '-d', 'alac@48000/1', '--dither', '1', 'mix.caf', 'out.m4a']],
    ]);
    const head = ['-hide_banner', '-nostdin', '-loglevel', 'error', '-y', '-i', 'in.flac', '-map', '0:a:0', '-vn', '-sn', '-dn', '-map_metadata', '-1', '-map_chapters', '-1'];
    const tail = (rate, channels) => ['-c:a', 'alac', '-sample_fmt', 's16p', '-ar', String(rate), '-ac', String(channels), '-fflags', '+bitexact', '-f', 'ipod', 'out.m4a'];
    assert.deepEqual(ffmpegArgs(job(44100, 16, 2)), [...head, ...tail(44100, 2)]);
    assert.deepEqual(ffmpegArgs(job(44100, 16, 1)), [...head, ...tail(44100, 1)]);
    assert.deepEqual(ffmpegArgs(job(176400, 24, 2)), [...head, '-af', 'aresample=osr=44100:osf=s16p:dither_method=triangular', ...tail(44100, 2)]);
    assert.deepEqual(ffmpegArgs(job(96000, 24, 6)),
        [...head, '-af', 'aformat=channel_layouts=stereo,aresample=osr=48000:osf=s16p:dither_method=triangular', ...tail(48000, 2)]);
    assert.equal(pickEncoder('auto', { platform: 'darwin', has: () => true }).name, 'afconvert');
    assert.equal(pickEncoder('auto', { platform: 'win32', has: command => command === 'ffmpeg' }).name, 'ffmpeg');
    assert.equal(pickEncoder('auto', { platform: 'linux', has: () => false }), null);
    assert.equal(pickEncoder('ffmpeg', { platform: 'darwin', has: () => true }).name, 'ffmpeg');
    assert.throws(() => pickEncoder('ffmpeg', { has: () => false }), /ffmpeg was not found/);
    assert.throws(() => pickEncoder('afconvert', { has: () => false }), /afconvert was not found/);
    assert.throws(() => pickEncoder('lame'), /--encoder takes auto, afconvert or ffmpeg/);
});

/** A small library with every kind of file; returns the JPEG used as cover. */
function library(root) {
    const cover = jpeg();
    put(root, 'Sample Artist/Sample Album/01 First Song.mp3', MP3);
    put(root, 'Sample Artist/Sample Album/02 Second Song.m4a', mp4({ format: 'mp4a' }));
    put(root, 'Sample Artist/Sample Album/03 Third Song.ogg', 'OggS');
    put(root, 'Sample Artist/Sample Album/04 Fourth Song.m4p', 'protected');
    put(root, 'Sample Artist/Sample Album/05 Fifth Song.m4a', mp4({ format: 'drms' }));
    put(root, 'Sample Artist/Sample Album/cover.jpg', cover);
    put(root, 'Sample Artist/Sample Album/back.jpg', cover);
    put(root, 'Sample Artist/Sample Album/notes.txt', 'liner notes');
    put(root, 'Sample Artist/Sample Album/._01 First Song.mp3', 'resource fork');
    put(root, 'Sample Artist/Sample Album/.DS_Store', 'finder');
    put(root, 'Sample Artist/Sample Album/Thumbs.db', 'thumbnails');
    put(root, 'Sample Artist/Hi-Res Album/01 CD Song.m4a', mp4({ bits: 16, rate: 44100 }));
    put(root, 'Sample Artist/Hi-Res Album/02 Studio Song.m4a', mp4({ bits: 24, rate: 96000,
        items: [text('\xa9nam', 'Studio Song'), text('\xa9too', 'Sample Encoder'), freeform('iTunSMPB', ' 0 0 0'), box('covr', dataBox(13, cover))] }));
    put(root, 'Sample Artist/Hi-Res Album/03 Sample Song.flac', flac({
        comments: ['TITLE=Sample Song', 'ARTIST=Sample Artist', 'ALBUM=Hi-Res Album', 'TRACKNUMBER=3/12', 'DATE=2001'], pictures: [{ data: cover }] }));
    put(root, 'Sample Artist/Hi-Res Album/04 Same Name.flac', flac({ rate: 44100, bits: 16 }));
    put(root, 'Sample Artist/Hi-Res Album/04 Same Name.m4a', mp4({ format: 'mp4a' }));
    put(root, 'Sample Artist/Hi-Res Album/folder.png', png());
    return cover;
}

test('a library: copies, conversions and re-encodes, skips with reasons; a second run writes nothing; --force again', () => {
    const dir = scratch(), src = path.join(dir, 'NAS Music'), music = path.join(dir, 'IPOD', 'Music'), stage = path.join(dir, 'stage');
    fs.mkdirSync(path.dirname(music));
    fs.mkdirSync(stage);
    const cover = library(src), encoder = fakeEncoder(), lines = [];
    const go = (extra = {}) => copyMusic(src, music, { encoder, convertImage: null, stageRoot: stage, log: line => lines.push(line), ...extra });
    const first = go();
    assert.deepEqual(listing(music), [
        'Sample Artist/Hi-Res Album/01 CD Song.m4a', 'Sample Artist/Hi-Res Album/02 Studio Song.m4a', 'Sample Artist/Hi-Res Album/03 Sample Song.m4a',
        'Sample Artist/Hi-Res Album/04 Same Name (2).m4a', 'Sample Artist/Hi-Res Album/04 Same Name.m4a', 'Sample Artist/Hi-Res Album/folder.png',
        'Sample Artist/Sample Album/01 First Song.mp3', 'Sample Artist/Sample Album/02 Second Song.m4a', 'Sample Artist/Sample Album/cover.jpg',
    ]);
    assert.deepEqual([first.copied.files, first.converted.files, first.reencoded.files, first.errors.length], [6, 2, 1, 0]);
    assert.deepEqual(Object.fromEntries(first.skipped), {
        [SKIP.system]: 3, 'Ogg Vorbis: the iPod cannot play it': 1, 'protected AAC (DRM)': 1, [SKIP.drm]: 1, [SKIP.otherImage]: 1, [SKIP.notMusic]: 1,
    });
    assert.match(first.notes.map(n => `${n.path}: ${n.message}`).join('\n'), /folder\.png: copied as it is \(PNG image\)/);
    assert(lines.includes('convert   Sample Artist/Hi-Res Album/04 Same Name.flac -> 04 Same Name (2).m4a  '
        + '(FLAC 16-bit 44.1 kHz stereo to Apple Lossless 16-bit 44.1 kHz stereo)'));
    assert(lines.includes('re-encode Sample Artist/Hi-Res Album/02 Studio Song.m4a  (Apple Lossless 24-bit 96 kHz stereo to 16-bit 48 kHz stereo)'));
    assert.deepEqual(encoder.jobs.map(j => [path.basename(j.input), j.rate, j.channels, j.sourceChannels, j.lossy]), [
        ['02 Studio Song.m4a', 48000, 2, 2, true], ['03 Sample Song.flac', 48000, 2, 2, true], ['04 Same Name.flac', 44100, 2, 2, false],
    ]);
    for (const file of listing(music)) assert(Math.abs(fs.statSync(path.join(music, file)).mtimeMs - TIME.getTime()) <= 2000, file);
    assert(fs.readFileSync(path.join(music, 'Sample Artist/Sample Album/01 First Song.mp3')).equals(MP3));
    assert.deepEqual(fs.readdirSync(stage), []);

    const hiRes = file => path.join(music, 'Sample Artist', 'Hi-Res Album', file);
    const converted = readMp4Tags(hiRes('03 Sample Song.m4a'));
    assert.deepEqual([converted.title, converted.artist, converted.album, converted.track, converted.trackTotal, converted.date],
        ['Sample Song', 'Sample Artist', 'Hi-Res Album', 3, 12, '2001']);
    assert.deepEqual(converted.covers.map(c => [c.type, c.data.equals(cover)]), [[13, true]]);
    const kept = fs.readFileSync(hiRes('02 Studio Song.m4a'));
    assert.deepEqual(ilstItems(kept.subarray(find(kept, 'moov').start, find(kept, 'moov').end)).map(i => i.toString('latin1', 4, 8)), ['\xa9nam', 'covr']);
    assert.deepEqual(readMp4Audio(hiRes('02 Studio Song.m4a')), { format: 'alac', bits: 16, rate: 48000, channels: 2, entry: { channels: 2, bits: 16, rate: 48000 } });
    assert.equal(find(fs.readFileSync(hiRes('04 Same Name (2).m4a')), 'moov', 'udta'), undefined);

    const before = snapshot(music);
    const second = go();
    assert.deepEqual([second.copied.files, second.converted.files, second.reencoded.files, encoder.jobs.length], [0, 0, 0, 3]);
    assert.deepEqual([second.skipped.get(SKIP.upToDate), second.skipped.get(SKIP.converted)], [6, 3]);
    assert.deepEqual(snapshot(music), before);

    const third = go({ force: true });
    assert.deepEqual([third.copied.files, third.converted.files, third.reencoded.files, encoder.jobs.length], [6, 2, 1, 6]);
    assert.deepEqual(listing(music), Object.keys(before));
});

test('dry run: prints the plan and writes nothing', () => {
    const dir = scratch(), src = path.join(dir, 'src'), music = path.join(dir, 'Music'), stage = path.join(dir, 'stage');
    fs.mkdirSync(stage);
    library(src);
    const encoder = fakeEncoder(), images = fakeImages(), lines = [];
    const summary = copyMusic(src, music, { dryRun: true, encoder, convertImage: images, stageRoot: stage, log: line => lines.push(line) });
    assert(!fs.existsSync(music));
    assert.deepEqual([fs.readdirSync(stage), encoder.jobs, images.calls], [[], [], []]);
    assert.deepEqual([summary.copied.files, summary.converted.files, summary.reencoded.files, summary.covers.files], [5, 2, 1, 1]);
    for (const line of [
        'convert   Sample Artist/Hi-Res Album/03 Sample Song.flac -> 03 Sample Song.m4a  (FLAC 24-bit 96 kHz stereo to Apple Lossless 16-bit 48 kHz stereo)',
        'cover     Sample Artist/Hi-Res Album/folder.png -> folder.jpg  (PNG image to baseline JPEG)',
        'copy      Sample Artist/Sample Album/01 First Song.mp3',
        'skip      Sample Artist/Sample Album/03 Third Song.ogg: Ogg Vorbis: the iPod cannot play it',
        'Summary (dry run: nothing was written)',
    ]) assert(lines.includes(line), line);
});

test('no encoder: FLAC and hi-res Apple Lossless are left out with a reason, the rest is copied', () => {
    const dir = scratch(), src = path.join(dir, 'src'), music = path.join(dir, 'Music'), lines = [];
    library(src);
    const summary = copyMusic(src, music, { encoder: null, convertImage: null, log: line => lines.push(line) });
    assert.equal(summary.skipped.get(SKIP.noEncoder), 3);
    assert.deepEqual([summary.copied.files, summary.converted.files, summary.errors.length], [6, 0, 0]);
    assert.match(lines[1], /^Encoder: none/);
});

test('covers: PNG and progressive JPEG become baseline JPEG with a converter, are kept as they are without one', () => {
    const dir = scratch(), src = path.join(dir, 'src'), stage = path.join(dir, 'stage');
    for (const folder of [stage, path.join(dir, 'A'), path.join(dir, 'B')]) fs.mkdirSync(folder);
    const picture = png();
    put(src, 'Album/Cover.jpg', jpeg());
    put(src, 'Album/cover.png', png());
    put(src, 'Album/folder.jpg', progressiveJpeg());
    put(src, 'Album/01 Song.flac', flac({ pictures: [{ mime: 'image/png', data: picture }] }));
    put(src, 'Album/02 Song.flac', flac({ pictures: [{ mime: 'image/png', data: picture }] }));
    const images = fakeImages(), converted = jpeg({ width: 100 });
    const withImages = copyMusic(src, path.join(dir, 'A', 'Music'), { encoder: fakeEncoder(), convertImage: images, stageRoot: stage, log: () => {} });
    const a = path.join(dir, 'A', 'Music', 'Album');
    assert.deepEqual(listing(a), ['01 Song.m4a', '02 Song.m4a', 'Cover.jpg', 'folder.jpg']);
    assert.equal(withImages.skipped.get(SKIP.sameCover), 1);
    assert.deepEqual([withImages.covers.files, withImages.covers.tags, images.calls], [1, 2, ['png', 'jpeg']]);
    assert(fs.readFileSync(path.join(a, 'folder.jpg')).equals(converted));
    assert(fs.readFileSync(path.join(a, 'Cover.jpg')).equals(jpeg()));
    for (const song of ['01 Song.m4a', '02 Song.m4a']) {
        assert.deepEqual(readMp4Tags(path.join(a, song)).covers.map(c => [c.type, c.data.equals(converted)]), [[13, true]]);
    }
    assert.deepEqual(fs.readdirSync(stage), []);

    fs.rmSync(path.join(src, 'Album', 'Cover.jpg'));
    const without = copyMusic(src, path.join(dir, 'B', 'Music'), { encoder: fakeEncoder(), convertImage: null, log: () => {} });
    const b = path.join(dir, 'B', 'Music', 'Album');
    assert.deepEqual(listing(b), ['01 Song.m4a', '02 Song.m4a', 'cover.png', 'folder.jpg']);
    assert.deepEqual(readMp4Tags(path.join(b, '01 Song.m4a')).covers.map(c => [c.type, c.data.equals(picture)]), [[14, true]]);
    assert.equal(without.notes.filter(n => /picture in its tags/.test(n.message)).length, 1);
    assert.equal(without.notes.length, 3);
});

test('names on the iPod: FAT32-safe, unique, within 255 bytes of path and 32 folders below Music', () => {
    const dir = scratch(), src = path.join(dir, 'src'), music = path.join(dir, 'Music');
    put(src, `${'A'.repeat(100)}/${'B'.repeat(100)}/${'C'.repeat(100)}.mp3`, MP3);
    let deep = '';
    for (let i = 1; i <= 33; i++) {
        deep += `d${i}/`;
        if (i === 32) put(src, `${deep}ok.mp3`, MP3);
    }
    put(src, `${deep}deep.mp3`, MP3);
    put(src, 'Album/05 Same.flac', flac({ rate: 44100, bits: 16 }));
    put(src, 'Album/05 Same.m4a', mp4({ format: 'mp4a' }));
    if (process.platform !== 'win32') {
        put(src, 'Odd: Name?/Track*.mp3', MP3);
        put(src, 'Trailing. /Song.mp3', MP3);
    }
    const summary = copyMusic(src, music, { encoder: fakeEncoder(), convertImage: null, log: () => {} });
    const files = listing(music);
    const long = files.find(f => f.startsWith('AAA'));
    assert.equal(long, `${'A'.repeat(100)}/${'B'.repeat(100)}/${'C'.repeat(43)}.mp3`);
    assert.equal(Buffer.byteLength(`Music\\${long}`), 255);
    assert(files.includes(`${deep.split('/').slice(0, 32).join('/')}/ok.mp3`));
    assert.equal(summary.skipped.get(SKIP.tooDeep), 1);
    assert(files.includes('Album/05 Same.m4a') && files.includes('Album/05 Same (2).m4a'));
    if (process.platform !== 'win32') assert(files.includes('Odd_ Name_/Track_.mp3') && files.includes('Trailing/Song.mp3'));
    assert.equal(summary.errors.length, 0);
});

test('leftover temporary files of a stopped run are removed', () => {
    const dir = scratch(), src = path.join(dir, 'src'), music = path.join(dir, 'Music');
    put(src, 'Album/01 Song.mp3', MP3);
    put(music, 'Album/.copy-music-999999999-3.part', 'cut short');
    const summary = copyMusic(src, music, { encoder: null, convertImage: null, log: () => {} });
    assert.deepEqual(listing(music), ['Album/01 Song.mp3']);
    assert.equal(summary.removed, 1);
});

test('refuses a destination that could be a mistake; the command line stops with exit code 1', () => {
    const dir = scratch(), src = path.join(dir, 'src');
    put(src, 'a.mp3', MP3);
    fs.mkdirSync(path.join(dir, 'iPod_Control'));
    const quiet = { encoder: null, convertImage: null, log: () => {} };
    assert.throws(() => copyMusic(src, path.join(dir, 'Musik'), quiet), /is not a folder named Music/);
    assert.throws(() => copyMusic(src, path.join(dir, 'missing', 'Music'), quiet), /does not exist: is the iPod connected\?/);
    assert.throws(() => copyMusic(src, path.join(src, 'Music'), quiet), /overlap/);
    assert.throws(() => copyMusic(path.join(dir, 'no such folder'), path.join(dir, 'Music'), quiet), /is not a folder/);
    assert.throws(() => copyMusic(src, path.join(dir, 'iPod_Control', 'Music'), quiet), /iTunes/);
    assert(!fs.existsSync(path.join(dir, 'Music')));
    const wrong = spawnSync(process.execPath, [tool, src, path.join(dir, 'Elsewhere')], { encoding: 'utf8' });
    assert.equal(wrong.status, 1);
    assert.match(wrong.stderr, /^Stopped: .*is not a folder named Music/);
    const usage = spawnSync(process.execPath, [tool, src], { encoding: 'utf8' });
    assert.equal(usage.status, 1);
    assert.match(usage.stderr, /^Stopped: usage: node copy-music\.mjs SOURCE_DIR DEST_MUSIC_DIR/);
});

test('afconvert: hi-res FLAC to 16-bit Apple Lossless with tags and cover, 5.1 mixed to stereo, 16-bit bit for bit',
    { skip: !macTool('afconvert') && 'needs afconvert (macOS)' }, () => {
        const dir = scratch(), src = path.join(dir, 'NAS'), music = path.join(dir, 'IPOD', 'Music'), raw = path.join(dir, 'raw');
        fs.mkdirSync(raw);
        fs.mkdirSync(path.dirname(music));
        const encode = (name, format) => {
            fs.writeFileSync(path.join(raw, `${name}.wav`), wav(format));
            run('afconvert', ['-f', 'flac', '-d', 'flac', path.join(raw, `${name}.wav`), path.join(raw, `${name}.flac`)]);
            return fs.readFileSync(path.join(raw, `${name}.flac`));
        };
        const picture = jpeg();
        const hires = 'Sample Artist/Hi-Res Album/01 Hi-Res Song', surround = 'Sample Artist/Hi-Res Album/02 Surround Song', cd = 'Sample Artist/CD Album/01 CD Song';
        put(src, `${hires}.flac`, retagFlac(encode('hires', { rate: 96000, bits: 24, channels: 2 }), ['TITLE=Hi-Res Song', 'ARTIST=Sample Artist',
            'ALBUM=Hi-Res Album', 'ALBUMARTIST=Sample Band', 'TRACKNUMBER=1/2', 'DISCNUMBER=1/1', 'GENRE=Sample Genre', 'DATE=2001-05-06',
            'COMPOSER=Sample Composer'], [{ data: picture }]));
        put(src, `${surround}.flac`, retagFlac(encode('surround', { rate: 48000, bits: 16, channels: 6 }), ['TITLE=Surround Song'],
            [{ mime: 'image/png', data: png() }]));
        put(src, `${cd}.flac`, retagFlac(encode('cd', { rate: 44100, bits: 16, channels: 2 }), ['TITLE=CD Song']));
        const cli = () => spawnSync(process.execPath, [tool, src, music], { encoding: 'utf8' });
        const first = cli();
        assert.equal(first.status, 0, first.stderr + first.stdout);
        assert.match(first.stdout, /converted\s+3 files/);
        const out = rel => path.join(music, ...`${rel}.m4a`.split('/'));
        const afinfo = rel => run('afinfo', [out(rel)]);
        assert.match(afinfo(hires), /Data format:\s+2 ch,\s+48000 Hz, alac \(0x00000001\) from 16-bit source/);
        assert.match(afinfo(hires), /audio 24000 valid frames/);
        assert.match(afinfo(surround), /Data format:\s+2 ch,\s+48000 Hz, alac \(0x00000001\) from 16-bit source/);
        assert.match(afinfo(cd), /Data format:\s+2 ch,\s+44100 Hz, alac \(0x00000001\) from 16-bit source/);
        assert.deepEqual(readMp4Audio(out(hires)), { format: 'alac', bits: 16, rate: 48000, channels: 2, entry: { channels: 2, bits: 16, rate: 48000 } });
        const output = fs.readFileSync(out(hires));
        assert.deepEqual(boxes(output).map(b => b.type), ['ftyp', 'moov', 'mdat']);
        const tags = readMp4Tags(out(hires));
        assert.deepEqual({ ...tags, covers: tags.covers.map(c => c.type) }, {
            title: 'Hi-Res Song', artist: 'Sample Artist', album: 'Hi-Res Album', albumArtist: 'Sample Band', genre: 'Sample Genre',
            date: '2001-05-06', composer: 'Sample Composer', track: 1, trackTotal: 2, disc: 1, discTotal: 1, covers: [13],
        });
        assert(tags.covers[0].data.equals(picture));
        const pictureTag = readMp4Tags(out(surround)).covers[0];
        if (macTool('sips')) assert.deepEqual([pictureTag.type, jpegProblem(pictureTag.data)], [13, '']);
        else assert.equal(pictureTag.type, 14);
        const back = path.join(raw, 'back.wav');
        run('afconvert', ['-f', 'WAVE', '-d', 'LEI16', out(cd), back]);
        assert(wavData(fs.readFileSync(back)).equals(wavData(fs.readFileSync(path.join(raw, 'cd.wav')))), 'a 16-bit source stays bit for bit');
        const before = snapshot(music);
        const second = cli();
        assert.equal(second.status, 0, second.stderr);
        assert.match(second.stdout, /3 {2}already converted/);
        assert.deepEqual(snapshot(music), before);
    });

test('sips: PNG and progressive JPEG covers become baseline JPEG', { skip: !macTool('sips') && 'needs sips (macOS)' }, () => {
    const dir = scratch(), src = path.join(dir, 'src'), music = path.join(dir, 'Music'), stage = path.join(dir, 'stage');
    fs.mkdirSync(stage);
    put(src, 'Album/01 Song.mp3', MP3);
    put(src, 'Album/cover.png', png(64, 48));
    put(src, 'Other Album/01 Song.mp3', MP3);
    put(src, 'Other Album/folder.jpg', progressiveJpeg());
    const summary = copyMusic(src, music, { encoder: null, stageRoot: stage, log: () => {} });
    assert.deepEqual([summary.covers.files, summary.errors.length], [2, 0]);
    assert.deepEqual(listing(music), ['Album/01 Song.mp3', 'Album/cover.jpg', 'Other Album/01 Song.mp3', 'Other Album/folder.jpg']);
    for (const cover of ['Album/cover.jpg', 'Other Album/folder.jpg']) assert.equal(jpegProblem(fs.readFileSync(path.join(music, cover))), '', cover);
    assert.deepEqual(fs.readdirSync(stage), []);
});
