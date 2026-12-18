// SPDX-License-Identifier: GPL-3.0-only
// Copies a music library into the Music folder of an iPod Video running GaryOS (README.md, "What it
// does"), as files its firmware plays: MP3, AAC, WAV and AIFF unchanged; FLAC as Apple Lossless;
// Apple Lossless above 16-bit or 48 kHz as 16-bit at 44.1 or 48 kHz; more than two channels mixed to
// stereo; covers named as vart.c looks for them, as baseline JPEG where sips can make one (macOS).
// Encodes with afconvert on macOS, else with ffmpeg on PATH. SOURCE_DIR is only read.
//   node copy-music.mjs SOURCE_DIR DEST_MUSIC_DIR [--dry-run] [--force] [--encoder auto|afconvert|ffmpeg]
// DEST_MUSIC_DIR is the Music folder at the top of the iPod's drive: /Volumes/IPOD/Music, E:\Music.
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

const PATH_MAX = 255;            // vsync_util.h VS_PATH_MAX: the longest path ("Music\Artist\...") the firmware opens
const FILE_ROOM = 48;            // bytes a folder's path leaves for "\" and a file name
const MAX_DEPTH = 32;            // libsync's MAXDEPTH: folders below Music
const FAT32_MAX = 2 ** 32 - 1;
const ART_JPEG_MAX = 8 << 20;    // vart.c's ART_JPEG_MAX
const ART_MAX_WIDTH = 8192;      // vart.c sizes rbjpeg's work area for images up to 8,192 pixels wide
const MOOV_MAX = 64 << 20;
const FAT_TIME_MIN = Date.UTC(1980, 0, 2);
const FAT_TIME_MAX = Date.UTC(2107, 11, 30);
const COVER_STEMS = new Set(['cover', 'folder', 'front', 'albumart', 'album']);   // vart.c's art_named()
const IMAGE_EXTS = new Set(['.jpg', '.jpeg', '.png', '.gif', '.bmp', '.tif', '.tiff', '.webp']);
const PLAIN_EXTS = new Set(['.mp3', '.wav', '.aif', '.aiff', '.aifc']);
const MP4_EXTS = new Set(['.m4a', '.m4b', '.mp4']);
const VIDEO_EXTS = new Set(['.m4v', '.mov', '.avi', '.mkv', '.webm', '.wmv', '.mpg', '.mpeg', '.flv', '.3gp']);
const SYSTEM_NAMES = new Set(['thumbs.db', 'desktop.ini', '@eadir', '#recycle', '#snapshot', '$recycle.bin', 'system volume information']);
const cannot = what => `${what}: the iPod cannot play it`;
const NOT_PLAYABLE = new Map([
    ['.ogg', cannot('Ogg Vorbis')], ['.oga', cannot('Ogg audio')], ['.opus', cannot('Opus')], ['.spx', cannot('Speex')],
    ['.wma', cannot('Windows Media Audio')], ['.ape', cannot("Monkey's Audio")], ['.wv', cannot('WavPack')],
    ['.mpc', cannot('Musepack')], ['.tta', cannot('TTA')], ['.tak', cannot('TAK')], ['.shn', cannot('Shorten')],
    ['.dsf', cannot('DSD')], ['.dff', cannot('DSD')], ['.mka', cannot('Matroska audio')], ['.ac3', cannot('AC-3')],
    ['.dts', cannot('DTS')], ['.mp2', cannot('MPEG Layer II')], ['.mp1', cannot('MPEG Layer I')], ['.amr', cannot('AMR')],
    ['.ra', cannot('RealAudio')], ['.rm', cannot('RealAudio')], ['.mid', cannot('MIDI')], ['.midi', cannot('MIDI')],
    ['.aac', 'raw AAC (ADTS): the sync reads AAC in .m4a, .m4b and .mp4 files'], ['.m4p', 'protected AAC (DRM)'],
    ['.m4r', 'ringtone: the sync reads .m4a, .m4b and .mp4 files'], ['.caf', 'Core Audio Format: the sync does not read it'],
]);
const FATAL = new Set(['ENOSPC', 'EROFS', 'EDQUOT']);
const TEMP_NAME = /^\.copy-music-(\d+)-\d+\.part$/;

/** Reasons for files left out, as the summary counts them. */
export const SKIP = {
    upToDate: 'already on the iPod',
    converted: 'already converted',
    changed: 'already converted, but the source has changed since: --force converts it again',
    system: 'system file',
    notMusic: 'not music',
    otherImage: 'image not named cover, folder, front, albumart or album',
    noEncoder: 'needs an encoder (afconvert on macOS, or ffmpeg on PATH)',
    tooDeep: `in a folder nested more than ${MAX_DEPTH} deep below Music`,
    tooLong: `path longer than the ${PATH_MAX} bytes the iPod opens`,
    tooBig: 'larger than 4 GiB, the FAT32 limit',
    sameCover: 'another cover image has this name',
    video: 'video: the sync reads music only',
    drm: 'protected (DRM)',
    noAudio: 'MP4 without audio',
    linked: 'folder already copied through another link',
    broken: 'link to a missing file',
};
const QUIET = new Set([SKIP.upToDate, SKIP.converted, SKIP.system, SKIP.notMusic, SKIP.otherImage, SKIP.noEncoder]);

function check(condition, message) {
    if (!condition) throw new Error(message);
}

const utf8Len = s => Buffer.byteLength(s, 'utf8');
const be16 = v => { const b = Buffer.alloc(2); b.writeUInt16BE(v); return b; };
const be32 = v => { const b = Buffer.alloc(4); b.writeUInt32BE(v >>> 0); return b; };
const box = (type, ...parts) => { const body = Buffer.concat(parts); return Buffer.concat([be32(8 + body.length), Buffer.from(type, 'latin1'), body]); };
const full = (type, verFlags, ...parts) => box(type, be32(verFlags), ...parts);

// ---- names on the iPod's FAT32 drive ----
const RESERVED = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/i;
const graphemes = typeof Intl.Segmenter === 'function' ? new Intl.Segmenter('en', { granularity: 'grapheme' }) : null;

/** A name FAT32 and Windows accept: NFC; `\ / : * ? " < > |` and control characters as `_`; no trailing dots or
 * spaces; no device name (CON, NUL, COM1...) before the first dot. */
export function sanitizeName(name) {
    let s = name.normalize('NFC').replace(/[\\/:*?"<>|\u0000-\u001f\u007f]/g, '_').replace(/[. ]+$/, '');
    const dot = s.indexOf('.');
    const base = dot < 0 ? s : s.slice(0, dot);
    if (RESERVED.test(base)) s = `${base}_${s.slice(base.length)}`;
    return s || '_';
}

/** Name and extension: from the last dot, unless the name starts with it. */
function splitExt(name) {
    const i = name.lastIndexOf('.');
    return i > 0 ? [name.slice(0, i), name.slice(i)] : [name, ''];
}

/** The longest start of `s` within `max` bytes of UTF-8, in whole characters. */
function cut(s, max) {
    if (utf8Len(s) <= max) return s;
    let out = '', n = 0;
    for (const g of graphemes ? Array.from(graphemes.segment(s), x => x.segment) : s) {
        n += utf8Len(g);
        if (n > max) break;
        out += g;
    }
    return out;
}

/** `name` within `max` bytes of UTF-8, shortened before its extension; null if nothing fits. */
export function fitName(name, max) {
    if (utf8Len(name) <= max) return name;
    let [stem, ext] = splitExt(name);
    if (utf8Len(ext) > 16 || utf8Len(ext) >= max) [stem, ext] = [name, ''];
    const short = cut(stem, max - utf8Len(ext)).replace(/[. ]+$/, '');
    return short ? short + ext : null;
}

const nameKey = s => s.normalize('NFC').toLowerCase();

/** `name` (within `max` bytes) unless `taken` has it already, compared as FAT32 does, without case; else, with
 * `suffix`, "name (2).ext", "name (3).ext"... The result goes into `taken`; null if nothing fits or no suffix. */
export function uniqueName(name, taken, max, suffix = true) {
    let found = fitName(name, max);
    if (found && taken.has(nameKey(found))) {
        found = null;
        const [stem, ext] = splitExt(name);
        for (let n = 2; suffix && !found && n < 1000; n++) {
            const tail = ` (${n})${ext}`;
            const head = utf8Len(tail) < max ? cut(stem, max - utf8Len(tail)).replace(/[. ]+$/, '') : '';
            if (head && !taken.has(nameKey(head + tail))) found = head + tail;
        }
    }
    if (found) taken.add(nameKey(found));
    return found;
}

// FAT keeps local time, in 2-second steps, from 1980 to 2107.
const fatTime = ms => Math.min(Math.max(ms, FAT_TIME_MIN), FAT_TIME_MAX);

/** Whether two modification times are the same on FAT32: within its 2 seconds, or apart by whole quarter hours (up to
 * 14 hours) after a change of time zone or of daylight saving time. */
export function sameMtime(a, b) {
    const d = Math.abs(a - b), r = d % 900000;
    return d <= 2000 || (d <= 14 * 3600000 && (r <= 2000 || r >= 898000));
}

// ---- files ----
function withFile(file, fn) {
    const fd = fs.openSync(file, 'r');
    try {
        return fn(fd, fs.fstatSync(fd).size);
    } finally {
        fs.closeSync(fd);
    }
}

function readAt(fd, position, length) {
    const buf = Buffer.alloc(length);
    let done = 0;
    while (done < length) {
        const n = fs.readSync(fd, buf, done, length - done, position + done);
        if (!n) break;
        done += n;
    }
    return buf.subarray(0, done);
}

function writeAll(fd, buf, length = buf.length) {
    for (let done = 0; done < length;) done += fs.writeSync(fd, buf, done, length - done);
}

function copyRange(from, start, end, to) {
    const buf = Buffer.allocUnsafe(1 << 20);
    for (let pos = start; pos < end;) {
        const n = fs.readSync(from, buf, 0, Math.min(buf.length, end - pos), pos);
        check(n > 0, 'the file got shorter while it was copied');
        writeAll(to, buf, n);
        pos += n;
    }
}

/** Copies the bytes only: fs.copyFile may copy extended attributes, which macOS keeps in "._" files on FAT32. */
function copyBytes(src, dst) {
    withFile(src, (fd, size) => {
        const out = fs.openSync(dst, 'w');
        try {
            copyRange(fd, 0, size, out);
        } finally {
            fs.closeSync(out);
        }
    });
}

const fileStat = file => {
    try {
        const st = fs.statSync(file);
        return st.isFile() ? st : null;
    } catch {
        return null;
    }
};

// ---- FLAC ----
/** STREAMINFO (rate, channels, bits, samples), the Vorbis comments of the first comment block (as libsync reads them,
 * [KEY, value]) and the pictures of a FLAC file, read from its metadata blocks only. */
export function readFlac(file) {
    return withFile(file, (fd, size) => {
        let pos = 0;
        const id3 = readAt(fd, 0, 10);
        if (id3.length === 10 && id3.toString('latin1', 0, 3) === 'ID3') {
            pos = 10 + ((id3[6] & 127) << 21 | (id3[7] & 127) << 14 | (id3[8] & 127) << 7 | (id3[9] & 127)) + (id3[5] & 0x10 ? 10 : 0);
        }
        check(readAt(fd, pos, 4).toString('latin1') === 'fLaC', 'not a FLAC file');
        const flac = { comments: [], pictures: [] };
        let comments = false;
        for (let last = false, at = pos + 4; !last;) {
            const h = readAt(fd, at, 4);
            check(h.length === 4, 'FLAC metadata cut short');
            const type = h[0] & 127, length = h.readUIntBE(1, 3);
            last = (h[0] & 128) !== 0;
            check(type !== 127 && at + 4 + length <= size, 'damaged FLAC metadata');
            if (type === 0 || (type === 4 && !comments) || type === 6) {
                const body = readAt(fd, at + 4, length);
                if (type === 0) Object.assign(flac, streamInfo(body));
                else if (type === 4) [flac.comments, comments] = [vorbisComments(body), true];
                else flac.pictures.push(flacPicture(body));
            }
            at += 4 + length;
        }
        check(flac.rate, 'FLAC without STREAMINFO');
        return flac;
    });
}

function streamInfo(body) {
    check(body.length >= 34, 'FLAC STREAMINFO too short');
    const x = body.readBigUInt64BE(10);
    return { rate: Number(x >> 44n), channels: Number((x >> 41n) & 7n) + 1, bits: Number((x >> 36n) & 31n) + 1, samples: Number(x & 0xfffffffffn) };
}

function vorbisComments(body) {
    const out = [];
    let p = 0;
    const u32 = () => {
        check(p + 4 <= body.length, 'damaged FLAC Vorbis comment');
        p += 4;
        return body.readUInt32LE(p - 4);
    };
    const vendor = u32();
    p += vendor;
    for (let n = u32(); n > 0 && p + 4 <= body.length; n--) {
        const length = u32();
        if (p + length > body.length) break;
        const text = body.toString('utf8', p, p + length);
        p += length;
        const eq = text.indexOf('=');
        if (eq > 0) out.push([text.slice(0, eq).toUpperCase(), text.slice(eq + 1)]);
    }
    return out;
}

function flacPicture(body) {
    let p = 0;
    const u32 = () => {
        p += 4;
        return p <= body.length ? body.readUInt32BE(p - 4) : 0;
    };
    const type = u32(), mimeLength = u32();
    const mime = body.toString('latin1', p, Math.min(p + mimeLength, body.length));
    p += mimeLength;
    const descriptionLength = u32();
    p += descriptionLength + 16;    // the description, then width, height, depth and colours
    const length = u32();
    return length && p + length <= body.length ? { type, mime, data: body.subarray(p, p + length) } : null;
}

/** The picture for the tags: the front cover (type 3), else the first; never a link (MIME type "-->"). */
export function pickPicture(pictures) {
    const usable = pictures.filter(p => p && p.mime !== '-->');
    return usable.find(p => p.type === 3) ?? usable[0] ?? null;
}

/** Part `part` of "n/N" as a whole number, as libsync's tag_num() reads it (digits only, blanks trimmed), else 0. */
function tagNumber(value, part = 0) {
    const field = value.split('/')[part]?.trim() ?? '';
    return /^\d{1,5}$/.test(field) && Number(field) <= 0xffff ? Number(field) : 0;
}

/** The tags libsync reads, from Vorbis comments: the first non-empty value of each. */
export function tagsFromVorbis(comments) {
    const first = (...keys) => {
        for (const key of keys) {
            const hit = comments.find(([k, v]) => k === key && v.trim());
            if (hit) return hit[1].trim();
        }
        return '';
    };
    const track = first('TRACKNUMBER'), disc = first('DISCNUMBER');
    return {
        title: first('TITLE'), artist: first('ARTIST'), album: first('ALBUM'),
        albumArtist: first('ALBUMARTIST', 'ALBUM ARTIST', 'ALBUM_ARTIST'),
        genre: first('GENRE'), date: first('DATE', 'YEAR'), composer: first('COMPOSER'),
        track: tagNumber(track), trackTotal: tagNumber(track, 1) || tagNumber(first('TRACKTOTAL', 'TOTALTRACKS')),
        disc: tagNumber(disc), discTotal: tagNumber(disc, 1) || tagNumber(first('DISCTOTAL', 'TOTALDISCS')),
    };
}

// ---- MP4 ----
/** The boxes in [start, end) of `buf`: type, start, end, and where the body starts. */
function boxesIn(buf, start = 0, end = buf.length) {
    const out = [];
    for (let pos = start; pos + 8 <= end;) {
        let size = buf.readUInt32BE(pos), head = 8;
        if (size === 1) {
            check(pos + 16 <= end, 'damaged MP4 box');
            size = Number(buf.readBigUInt64BE(pos + 8));
            head = 16;
        } else if (size === 0) {
            size = end - pos;
        }
        check(size >= head && pos + size <= end, `damaged MP4 box '${buf.toString('latin1', pos + 4, pos + 8)}'`);
        out.push({ type: buf.toString('latin1', pos + 4, pos + 8), start: pos, body: pos + head, end: pos + size });
        pos += size;
    }
    return out;
}

const childBox = (buf, parent, type) => boxesIn(buf, parent.body, parent.end).find(b => b.type === type);

/** The top-level boxes of an open MP4 file; anything after the last whole box (an ID3v1 tag...) is left out. */
function fileBoxes(fd, size) {
    const out = [];
    for (let pos = 0; pos + 8 <= size;) {
        const h = readAt(fd, pos, 16);
        let length = h.readUInt32BE(0), head = 8;
        if (length === 1) [length, head] = [h.length === 16 ? Number(h.readBigUInt64BE(8)) : 0, 16];
        else if (length === 0) length = size - pos;
        const type = h.toString('latin1', 4, 8);
        if (!/^[\x20-\x7e]{4}$/.test(type) || length < head || pos + length > size || out.length >= 10000) {
            check(out.length, 'not an MP4 file');
            break;
        }
        out.push({ type, start: pos, body: pos + head, end: pos + length });
        pos += length;
    }
    return out;
}

function readMoov(fd, size) {
    const moov = fileBoxes(fd, size).find(b => b.type === 'moov');
    check(moov, 'not an MP4 file (no moov box)');
    check(moov.end - moov.start <= MOOV_MAX, 'MP4 header larger than 64 MiB');
    return readAt(fd, moov.start, moov.end - moov.start);
}

/** An Apple Lossless sample entry's magic cookie (ALACSpecificConfig): where it starts, bits, channels and rate. */
function alacConfig(buf, entry) {
    if (entry.type !== 'alac' || entry.end - entry.start < 36) return null;
    const version = buf.readUInt16BE(entry.start + 16);
    try {
        const kids = boxesIn(buf, entry.start + 36 + (version === 1 ? 16 : version === 2 ? 36 : 0), entry.end);
        const wave = kids.find(b => b.type === 'wave');
        const cookie = kids.find(b => b.type === 'alac') ?? (wave && boxesIn(buf, wave.body, wave.end).find(b => b.type === 'alac'));
        const length = cookie ? cookie.end - cookie.body : 0;
        if (length < 24) return null;
        const at = cookie.body + (length >= 28 ? 4 : 0);
        return { at, bits: buf[at + 5], channels: buf[at + 9], rate: buf.readUInt32BE(at + 20) };
    } catch {
        return null;
    }
}

function mp4Audio(moov) {
    const top = boxesIn(moov)[0];
    for (const trak of boxesIn(moov, top.body, top.end)) {
        if (trak.type !== 'trak') continue;
        const mdia = childBox(moov, trak, 'mdia'), hdlr = mdia && childBox(moov, mdia, 'hdlr');
        if (!hdlr || hdlr.end - hdlr.body < 12 || moov.toString('latin1', hdlr.body + 8, hdlr.body + 12) !== 'soun') continue;
        const minf = childBox(moov, mdia, 'minf'), stbl = minf && childBox(moov, minf, 'stbl'), stsd = stbl && childBox(moov, stbl, 'stsd');
        const entry = stsd && stsd.end - stsd.body >= 8 && moov.readUInt32BE(stsd.body + 4) ? boxesIn(moov, stsd.body + 8, stsd.end)[0] : null;
        if (!entry || entry.end - entry.start < 36) continue;
        const declared = { channels: moov.readUInt16BE(entry.start + 24), bits: moov.readUInt16BE(entry.start + 26), rate: moov.readUInt32BE(entry.start + 32) >>> 16 };
        const alac = alacConfig(moov, entry);
        return { format: entry.type, ...declared, ...(alac && { bits: alac.bits, channels: alac.channels, rate: alac.rate }), entry: declared };
    }
    return null;
}

/** The first sound track of an MP4 file: its sample entry's format ('mp4a', 'alac', 'drms'...), channels, bits and
 * rate (for Apple Lossless from the magic cookie, as libsync reads them), and what the sample entry itself says. */
export function readMp4Audio(file) {
    return withFile(file, (fd, size) => mp4Audio(readMoov(fd, size)));
}

/** Whether the iPod needs Apple Lossless re-encoded: above 16-bit or 48 kHz, or more than two channels. */
export const needsReencode = a => a.bits > 16 || a.rate > 48000 || a.channels > 2;

/** What the iPod gets from audio of `rate` Hz, `bits` and `channels`: 16-bit Apple Lossless, at the same rate up to
 * 48 kHz, else 44.1 kHz from the 44.1 kHz family (88.2, 176.4...) and 48 kHz from the others (96, 192...), at most two
 * channels; `lossy` when the samples change (then dithered), not only their container. */
export function alacTarget({ rate, bits, channels }) {
    const out = { rate: rate <= 48000 ? rate : rate % 11025 === 0 ? 44100 : 48000, bits: 16, channels: Math.min(channels, 2) };
    return { ...out, lossy: bits > 16 || out.rate !== rate || out.channels !== channels };
}

const dataBox = (type, payload) => box('data', be32(type), be32(0), payload);
const COVR_TYPES = { jpeg: 13, png: 14, bmp: 27, gif: 12 };

/** iTunes-style ilst items for `tags` (as tagsFromVorbis returns them) and `cover` ({ type: 13 for JPEG..., data }). */
export function tagItems(tags, cover) {
    const items = [];
    const text = (type, value) => { if (value) items.push(box(type, dataBox(1, Buffer.from(value, 'utf8')))); };
    text('\xa9nam', tags.title);
    text('\xa9ART', tags.artist);
    text('aART', tags.albumArtist);
    text('\xa9alb', tags.album);
    text('\xa9gen', tags.genre);
    text('\xa9day', tags.date);
    text('\xa9wrt', tags.composer);
    if (tags.track) items.push(box('trkn', dataBox(0, Buffer.concat([be16(0), be16(tags.track), be16(tags.trackTotal || 0), be16(0)]))));
    if (tags.disc) items.push(box('disk', dataBox(0, Buffer.concat([be16(0), be16(tags.disc), be16(tags.discTotal || 0)]))));
    if (cover) items.push(box('covr', dataBox(cover.type, cover.data)));
    return items;
}

/** moov/udta with `items` in meta (handler 'mdir') / ilst, as iTunes writes them; null without items. */
export function buildUdta(items) {
    if (!items.length) return null;
    return box('udta', full('meta', 0, full('hdlr', 0, be32(0), Buffer.from('mdirappl', 'latin1'), Buffer.alloc(10)), box('ilst', ...items)));
}

/** The items of an MP4's iTunes tags (moov/udta/meta/ilst, or moov/meta/ilst), whole boxes. */
export function ilstItems(moov) {
    const top = boxesIn(moov)[0];
    for (const holder of [childBox(moov, top, 'udta'), top]) {
        const meta = holder && childBox(moov, holder, 'meta');
        if (!meta || meta.end - meta.body < 8) continue;
        // meta is a full box in iTunes's files (version and flags first), a plain one in some others
        const probe = moov.toString('latin1', meta.body + 4, meta.body + 8);
        const ilst = boxesIn(moov, probe === 'hdlr' || probe === 'ilst' ? meta.body : meta.body + 4, meta.end).find(b => b.type === 'ilst');
        if (ilst) return boxesIn(moov, ilst.body, ilst.end).map(b => moov.subarray(b.start, b.end));
    }
    return [];
}

/** Whether an ilst item describes an encoding rather than the music, and so is wrong after re-encoding: the encoder's
 * name (©too), gapless playback data (iTunSMPB) or encoder settings. */
export function encodingItem(item) {
    const type = item.toString('latin1', 4, 8);
    if (type === '\xa9too') return true;
    if (type !== '----') return false;
    try {
        const name = boxesIn(item, 8).find(b => b.type === 'name');
        return !!name && ['iTunSMPB', 'Encoding Params'].includes(item.toString('utf8', name.body + 4, name.end));
    } catch {
        return false;
    }
}

/** Text, track and disc numbers, and covers ({ type, data }) of ilst items. */
export function decodeIlst(items) {
    const names = { '\xa9nam': 'title', '\xa9ART': 'artist', aART: 'albumArtist', '\xa9alb': 'album', '\xa9gen': 'genre', '\xa9day': 'date', '\xa9wrt': 'composer' };
    const tags = { covers: [] };
    for (const item of items) {
        const type = item.toString('latin1', 4, 8);
        for (const data of boxesIn(item, 8).filter(b => b.type === 'data' && b.end - b.body >= 8)) {
            const kind = item.readUInt32BE(data.body) & 0xffffff, value = item.subarray(data.body + 8, data.end);
            if (names[type]) {
                tags[names[type]] ??= value.toString('utf8');
            } else if ((type === 'trkn' || type === 'disk') && value.length >= 6) {
                const [n, of] = type === 'trkn' ? ['track', 'trackTotal'] : ['disc', 'discTotal'];
                tags[n] ??= value.readUInt16BE(2);
                tags[of] ??= value.readUInt16BE(4);
            } else if (type === 'covr') {
                tags.covers.push({ type: kind, data: value });
            }
        }
    }
    return tags;
}

/** The iTunes tags of an MP4 file. */
export function readMp4Tags(file) {
    return decodeIlst(withFile(file, (fd, size) => ilstItems(readMoov(fd, size))));
}

const CONTAINERS = new Set(['moov', 'trak', 'mdia', 'minf', 'stbl']);
const tree = (buf, start, end) => boxesIn(buf, start, end).map(b => (CONTAINERS.has(b.type)
    ? { type: b.type, children: tree(buf, b.body, b.end) } : { type: b.type, raw: buf.subarray(b.start, b.end) }));
const treeSize = node => (node.raw ? node.raw.length : node.children.reduce((n, c) => n + treeSize(c), 8));
const serialize = node => node.raw ?? box(node.type, ...node.children.map(serialize));
function* nodes(node) {
    yield node;
    for (const c of node.children ?? []) yield* nodes(c);
}

/** afconvert's Apple Lossless sample entry always says 2 channels, 16-bit, 44.1 kHz: set what the magic cookie says. */
function fixAlacEntries(stsd) {
    if (stsd.length < 16) return;
    for (const entry of boxesIn(stsd, 16)) {
        const alac = alacConfig(stsd, entry);
        if (!alac || stsd.readUInt16BE(entry.start + 16) !== 0) continue;
        stsd.writeUInt16BE(alac.channels, entry.start + 24);
        stsd.writeUInt16BE(alac.bits, entry.start + 26);
        if (alac.rate < 65536) stsd.writeUInt32BE(alac.rate * 65536, entry.start + 32);
    }
}

/** Writes the MP4 file `input` to `output` laid out as iTunes writes it, with `udta` as its only tags: ftyp, moov, then
 * the media. The encoder's tags and free space are left out, every stco/co64 chunk offset follows the media it points
 * to, and an Apple Lossless sample entry gets the channels, bits and rate of its magic cookie. */
export function rewriteMp4(input, output, udta) {
    withFile(input, (fd, size) => {
        const top = fileBoxes(fd, size);
        const found = top.find(b => b.type === 'moov');
        check(found, 'not an MP4 file (no moov box)');
        const buf = readAt(fd, found.start, found.end - found.start);
        const moov = tree(buf, 0, buf.length)[0];
        moov.children = moov.children.filter(c => c.type !== 'udta' && c.type !== 'meta');
        for (const trak of moov.children) if (trak.type === 'trak') trak.children = trak.children.filter(c => c.type !== 'udta');
        if (udta) moov.children.push({ type: 'udta', raw: udta });
        for (const node of nodes(moov)) if (node.type === 'stsd') fixAlacEntries(node.raw);
        const order = [...top.filter(b => b.type === 'ftyp'), moov, ...top.filter(b => !['ftyp', 'moov', 'free', 'skip', 'wide'].includes(b.type))];
        const moved = [];
        let pos = 0;
        for (const b of order) {
            if (b !== moov) moved.push({ start: b.start, end: b.end, to: pos });
            pos += b === moov ? treeSize(moov) : b.end - b.start;
        }
        check(pos <= FAT32_MAX, 'the file would be larger than 4 GiB, the FAT32 limit');
        const where = offset => {
            const b = moved.find(m => offset >= m.start && offset < m.end);
            check(b, `chunk offset ${offset} is outside the media data`);
            return b.to + offset - b.start;
        };
        for (const node of nodes(moov)) {
            if (node.type !== 'stco' && node.type !== 'co64') continue;
            const raw = node.raw, wide = node.type === 'co64', step = wide ? 8 : 4;
            const count = raw.length >= 16 && raw.readUInt32BE(0) !== 1 ? raw.readUInt32BE(12) : -1;
            check(count >= 0 && 16 + count * step <= raw.length, `damaged ${node.type} box`);
            for (let at = 16; at < 16 + count * step; at += step) {
                if (wide) raw.writeBigUInt64BE(BigInt(where(Number(raw.readBigUInt64BE(at)))), at);
                else raw.writeUInt32BE(where(raw.readUInt32BE(at)), at);
            }
        }
        const out = fs.openSync(output, 'w');
        try {
            for (const b of order) {
                if (b === moov) writeAll(out, serialize(moov));
                else copyRange(fd, b.start, b.end, out);
            }
        } finally {
            fs.closeSync(out);
        }
    });
}

// ---- covers ----
const PNG_MAGIC = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

/** 'jpeg', 'png', 'gif', 'bmp', 'tiff' or 'webp' from an image's first bytes; '' for anything else. */
export function imageKind(head) {
    const ascii = (a, b) => head.toString('latin1', a, b);
    if (head[0] === 0xff && head[1] === 0xd8) return 'jpeg';
    if (head.subarray(0, 8).equals(PNG_MAGIC)) return 'png';
    if (ascii(0, 4) === 'GIF8') return 'gif';
    if (ascii(0, 2) === 'BM') return 'bmp';
    if (ascii(0, 4) === 'II*\0' || ascii(0, 4) === 'MM\0*') return 'tiff';
    if (ascii(0, 4) === 'RIFF' && ascii(8, 12) === 'WEBP') return 'webp';
    return '';
}

/** Why vart.c cannot show a JPEG, '' if it can. Its decoder, foldersync's rbjpeg, takes baseline and extended Huffman
 * JPEGs: 8-bit, 1 or 3 components, luma sampled at most 2 x 2 and chroma 1 x 1, in one interleaved scan; vart.c reads
 * at most 8 MiB and sizes rbjpeg's work area for images up to 8,192 pixels wide. */
export function jpegProblem(buf) {
    if (buf.length < 4 || buf[0] !== 0xff || buf[1] !== 0xd8) return 'not a JPEG';
    if (buf.length > ART_JPEG_MAX) return 'JPEG larger than 8 MiB';
    let components = 0;
    for (let p = 2; p + 4 <= buf.length;) {
        if (buf[p] !== 0xff) return 'damaged JPEG';
        const marker = buf[p + 1];
        if (marker === 0xff) { p++; continue; }
        if (marker === 0x01 || (marker >= 0xd0 && marker <= 0xd8)) { p += 2; continue; }
        if (marker === 0xd9) break;
        const length = buf.readUInt16BE(p + 2), s = p + 4;
        if (length < 2 || p + 2 + length > buf.length) return 'damaged JPEG';
        if (marker === 0xc0 || marker === 0xc1) {
            components = length >= 8 ? buf[s + 5] : 0;
            if (!components || length < 8 + 3 * components || !buf.readUInt16BE(s + 1) || !buf.readUInt16BE(s + 3)) return 'damaged JPEG';
            if (buf[s] !== 8) return `${buf[s]}-bit JPEG`;
            if (components === 4) return 'CMYK JPEG';
            if (components !== 1 && components !== 3) return `JPEG with ${components} components`;
            if (buf.readUInt16BE(s + 3) > ART_MAX_WIDTH) return `JPEG more than ${ART_MAX_WIDTH} pixels wide`;
            const luma = buf[s + 7], sampled = v => v >> 4 >= 1 && v >> 4 <= 2 && (v & 15) >= 1 && (v & 15) <= 2;
            if (components === 3 && (!sampled(luma) || buf[s + 10] !== 0x11 || buf[s + 13] !== 0x11)) return 'JPEG with unusual chroma subsampling';
        } else if (marker === 0xc2 || marker === 0xc6 || marker === 0xca || marker === 0xce) {
            return 'progressive JPEG';
        } else if (marker === 0xc9 || marker === 0xcc) {
            return 'arithmetic-coded JPEG';
        } else if ([0xc3, 0xc5, 0xc7, 0xc8, 0xcb, 0xcd, 0xcf].includes(marker)) {
            return 'lossless or hierarchical JPEG';
        } else if (marker === 0xda) {
            if (!components) return 'damaged JPEG';
            return buf[s] === components ? '' : 'JPEG with a scan per colour';
        }
        p += 2 + length;
    }
    return 'damaged JPEG';
}

/** Converts an image to baseline JPEG with sips (macOS), shrunk to `maxSide` pixels if given. A JPEG goes through PNG
 * first: sips keeps a JPEG's progressive mode when it writes JPEG again. */
export function sipsToJpeg(input, output, kind, maxSide) {
    let from = input;
    if (kind === 'jpeg') {
        from = `${output}.png`;
        runTool('sips', ['-s', 'format', 'png', input, '--out', from]);
    }
    try {
        runTool('sips', ['-s', 'format', 'jpeg', ...(maxSide ? ['-Z', String(maxSide)] : []), from, '--out', output]);
    } finally {
        if (from !== input) fs.rmSync(from, { force: true });
    }
}

// ---- encoders ----
/** Runs a tool and returns what it printed; an error ends with the last line it printed. */
function runTool(command, args) {
    const r = spawnSync(command, args, { encoding: 'utf8', maxBuffer: 64 << 20, stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true });
    if (r.error) throw new Error(r.error.code === 'ENOENT' ? `${command} was not found` : `${command}: ${r.error.message}`);
    if (r.status !== 0) {
        const said = `${r.stdout}\n${r.stderr}`.split(/\r?\n/).map(s => s.trim()).filter(Boolean).pop();
        throw new Error(`${command} failed (${r.signal ?? `exit ${r.status}`})${said ? `: ${said}` : ''}`);
    }
    return r.stdout;
}

const hasCommand = (command, args) => !spawnSync(command, args, { stdio: 'ignore', windowsHide: true }).error;

/** afconvert's runs for a job: one, or for more than two channels a mix to 32-bit float CAF first (afconvert cannot
 * change the channel count while it transcodes). -d alac@RATE/1 is 16-bit Apple Lossless (flag 1: 16-bit source
 * data); --dither 1 (TPDF) only when samples change, so a 16-bit source stays bit for bit. */
export function afconvertSteps({ input, output, intermediate, rate, channels, sourceChannels, lossy }) {
    const alac = ['-f', 'm4af', '-d', `alac@${rate}/1`, ...(lossy ? ['--dither', '1'] : [])];
    if (sourceChannels <= 2) return [['afconvert', [...alac, input, output]]];
    return [
        ['afconvert', ['-f', 'caff', '-d', `LEF32@${rate}`, '-c', String(channels), '--mix', input, intermediate]],
        ['afconvert', [...alac, intermediate, output]],
    ];
}

/** ffmpeg's arguments for a job: the first audio stream only, without tags or pictures (copy-music.mjs writes its own),
 * as 16-bit Apple Lossless in an iPod MP4; a mix to fewer channels, then a new rate or bit depth with triangular dither. */
export function ffmpegArgs({ input, output, rate, channels, sourceChannels, lossy }) {
    const filters = [];
    if (sourceChannels > channels) filters.push(`aformat=channel_layouts=${channels === 1 ? 'mono' : 'stereo'}`);
    if (lossy) filters.push(`aresample=osr=${rate}:osf=s16p:dither_method=triangular`);
    return [
        '-hide_banner', '-nostdin', '-loglevel', 'error', '-y', '-i', input,
        '-map', '0:a:0', '-vn', '-sn', '-dn', '-map_metadata', '-1', '-map_chapters', '-1',
        ...(filters.length ? ['-af', filters.join(',')] : []),
        '-c:a', 'alac', '-sample_fmt', 's16p', '-ar', String(rate), '-ac', String(channels),
        '-fflags', '+bitexact', '-f', 'ipod', output,
    ];
}

export const ENCODERS = {
    afconvert: { name: 'afconvert', convert: job => { for (const [command, args] of afconvertSteps(job)) runTool(command, args); } },
    ffmpeg: { name: 'ffmpeg', convert: job => { runTool('ffmpeg', ffmpegArgs(job)); } },
};

/** The encoder for `choice`: 'auto' takes afconvert on macOS, else ffmpeg on PATH, else none (null). An encoder object
 * ({ name, convert(job) }) or null is taken as it is. */
export function pickEncoder(choice = 'auto', { platform = process.platform, has = hasCommand } = {}) {
    if (choice === null || typeof choice === 'object') return choice;
    check(['auto', 'afconvert', 'ffmpeg'].includes(choice), '--encoder takes auto, afconvert or ffmpeg');
    const afconvert = () => has('afconvert', ['-h']), ffmpeg = () => has('ffmpeg', ['-version']);
    if (choice === 'afconvert') {
        check(afconvert(), 'afconvert was not found (it comes with macOS)');
        return ENCODERS.afconvert;
    }
    if (choice === 'ffmpeg') {
        check(ffmpeg(), 'ffmpeg was not found on PATH');
        return ENCODERS.ffmpeg;
    }
    if (platform === 'darwin' && afconvert()) return ENCODERS.afconvert;
    return ffmpeg() ? ENCODERS.ffmpeg : null;
}

// ---- copying ----
const describe = ({ bits, rate, channels }) =>
    `${bits}-bit ${rate / 1000} kHz ${channels === 1 ? 'mono' : channels === 2 ? 'stereo' : `${channels} channels`}`;

function show(ctx, verb, item, detail) {
    const sameFolder = path.posix.dirname(item.at) === path.posix.dirname(item.destRel);
    const to = item.destRel === item.at ? '' : ` -> ${sameFolder ? item.destName : item.destRel}`;
    ctx.log(`${verb.padEnd(9)} ${item.at}${to}${detail ? `  (${detail})` : ''}`);
}

function skip(ctx, at, reason) {
    ctx.summary.skipped.set(reason, (ctx.summary.skipped.get(reason) ?? 0) + 1);
    if (!QUIET.has(reason)) ctx.log(`skip      ${at}: ${reason}`);
}

function fail(ctx, at, error) {
    ctx.summary.errors.push({ path: at, message: error.message });
    ctx.log(`error     ${at}: ${error.message}`);
}

/** A note, once per folder: every song of an album usually carries the same picture. */
function note(ctx, item, message) {
    const key = `${path.posix.dirname(item.at)}\0${message}`;
    if (ctx.noted.has(key)) return;
    ctx.noted.add(key);
    ctx.summary.notes.push({ path: item.at, message });
    ctx.log(`note      ${item.at}: ${message}`);
}

function count(ctx, what, bytes) {
    ctx.summary[what].files++;
    ctx.summary[what].bytes += bytes;
}

function stagePath(ctx, ext) {
    ctx.stageDir ??= fs.mkdtempSync(path.join(ctx.stageRoot, 'copy-music-'));
    return path.join(ctx.stageDir, `${++ctx.staged}${ext}`);
}

/** Removes temporary files a stopped run left in a folder of the iPod. */
function removeLeftovers(ctx, dir) {
    let names;
    try {
        names = fs.readdirSync(dir);
    } catch {
        return;
    }
    for (const name of names) {
        const m = TEMP_NAME.exec(name);
        if (!m || Number(m[1]) === process.pid) continue;
        fs.rmSync(path.join(dir, name), { force: true });
        ctx.summary.removed++;
    }
}

/** Writes an output through a temporary file in its folder (made by `produce`), dated as its source and renamed into
 * place, so a stopped run never leaves a cut-short file under the final name. */
function writeOutput(ctx, item, produce) {
    const dir = path.dirname(item.dest);
    fs.mkdirSync(dir, { recursive: true });
    const temp = path.join(dir, `.copy-music-${process.pid}-${++ctx.temps}.part`);
    try {
        produce(temp);
        const time = new Date(fatTime(item.mtimeMs));
        fs.utimesSync(temp, time, time);
        fs.renameSync(temp, item.dest);
    } catch (error) {
        fs.rmSync(temp, { force: true });
        throw error;
    }
    return fs.statSync(item.dest).size;
}

function upToDate(ctx, item) {
    const st = !ctx.force && fileStat(item.dest);
    return !!st && st.size === item.size && sameMtime(st.mtimeMs, fatTime(item.mtimeMs));
}

/** Whether a conversion's output is there already (then counted as skipped); never with --force. */
function converted(ctx, item) {
    const st = !ctx.force && fileStat(item.dest);
    if (st) skip(ctx, item.at, sameMtime(st.mtimeMs, fatTime(item.mtimeMs)) ? SKIP.converted : SKIP.changed);
    return !!st;
}

/** An image file as a baseline JPEG vart.c shows, made by ctx.convertImage; shrunk if it is too large for vart.c. */
function toBaselineJpeg(ctx, input, kind) {
    const output = stagePath(ctx, '.jpg');
    try {
        ctx.convertImage(input, output, kind);
        let jpeg = fs.readFileSync(output), problem = jpegProblem(jpeg);
        if (/8 MiB|pixels wide/.test(problem)) {
            fs.rmSync(output, { force: true });
            ctx.convertImage(input, output, kind, 3000);
            jpeg = fs.readFileSync(output);
            problem = jpegProblem(jpeg);
        }
        check(!problem, `the converted cover is still a ${problem}`);
        return jpeg;
    } finally {
        fs.rmSync(output, { force: true });
    }
}

/** A picture for the covr tag: as it is if vart.c can show it, else as baseline JPEG when ctx.convertImage can make
 * one, else as it is (PNG, BMP, GIF or JPEG) with a note; null for anything else. */
function tagCover(ctx, item, data) {
    const kind = imageKind(data);
    const problem = kind === 'jpeg' ? jpegProblem(data) : `${kind ? kind.toUpperCase() : 'unknown'} image`;
    if (!problem) return { type: COVR_TYPES.jpeg, data };
    if (ctx.convertImage && kind) {
        const key = createHash('sha1').update(data).digest('hex');
        let jpeg = ctx.covers.get(key);
        if (!jpeg) {
            const input = stagePath(ctx, `.${kind}`);
            try {
                fs.writeFileSync(input, data);
                jpeg = toBaselineJpeg(ctx, input, kind);
            } catch (error) {
                note(ctx, item, `the picture in its tags (${problem}) could not be converted: ${error.message}`);
            } finally {
                fs.rmSync(input, { force: true });
            }
            if (ctx.covers.size >= 8) ctx.covers.delete(ctx.covers.keys().next().value);
            if (jpeg) ctx.covers.set(key, jpeg);
        }
        if (jpeg) {
            ctx.summary.covers.tags++;
            return { type: COVR_TYPES.jpeg, data: jpeg };
        }
    } else {
        note(ctx, item, `the picture in its tags is kept as it is (${problem}), and the iPod does not show it`);
    }
    return COVR_TYPES[kind] ? { type: COVR_TYPES[kind], data } : null;
}

/** Encodes `item` to 16-bit Apple Lossless in the stage folder, checks what the encoder made, and writes it into place
 * with `udta` as its tags. */
function encode(ctx, item, source, target, udta) {
    const output = stagePath(ctx, '.m4a'), intermediate = stagePath(ctx, '.caf');
    try {
        ctx.encoder.convert({ input: item.src, output, intermediate, rate: target.rate, channels: target.channels, sourceChannels: source.channels, lossy: target.lossy });
        const got = readMp4Audio(output);
        check(got && got.format === 'alac' && got.bits === 16 && got.rate === target.rate && got.channels === target.channels,
            `${ctx.encoder.name} did not make Apple Lossless ${describe(target)}${got ? ` but ${got.format.trim()} ${describe(got)}` : ''}`);
        return writeOutput(ctx, item, temp => rewriteMp4(output, temp, udta));
    } finally {
        fs.rmSync(output, { force: true });
        fs.rmSync(intermediate, { force: true });
    }
}

function copyItem(ctx, item, why) {
    if (upToDate(ctx, item)) return skip(ctx, item.at, SKIP.upToDate);
    show(ctx, 'copy', item);
    if (why) note(ctx, item, why);
    count(ctx, 'copied', ctx.dryRun ? item.size : writeOutput(ctx, item, temp => copyBytes(item.src, temp)));
}

function mp4Item(ctx, item) {
    if (upToDate(ctx, item)) return skip(ctx, item.at, SKIP.upToDate);
    const audio = readMp4Audio(item.src);
    if (!audio) return skip(ctx, item.at, SKIP.noAudio);
    if (['drms', 'drmi', 'enca'].includes(audio.format)) return skip(ctx, item.at, SKIP.drm);
    if (audio.format === 'alac' && needsReencode(audio)) return reencodeItem(ctx, item, audio);
    if (audio.format !== 'mp4a' && audio.format !== 'alac') {
        return skip(ctx, item.at, `MP4 with '${audio.format.trim()}' audio: the iPod plays AAC and Apple Lossless`);
    }
    copyItem(ctx, item);
}

function reencodeItem(ctx, item, audio) {
    if (converted(ctx, item)) return;
    if (!ctx.encoder) return skip(ctx, item.at, SKIP.noEncoder);
    const target = alacTarget(audio);
    show(ctx, 're-encode', item, `Apple Lossless ${describe(audio)} to ${describe(target)}`);
    if (ctx.dryRun) return count(ctx, 'reencoded', 0);
    const items = withFile(item.src, (fd, size) => ilstItems(readMoov(fd, size))).filter(raw => !encodingItem(raw)).map(raw => {
        if (raw.toString('latin1', 4, 8) !== 'covr') return raw;
        const covers = decodeIlst([raw]).covers.map(c => tagCover(ctx, item, c.data)).filter(Boolean);
        return covers.length ? box('covr', ...covers.map(c => dataBox(c.type, c.data))) : null;
    });
    count(ctx, 'reencoded', encode(ctx, item, audio, target, buildUdta(items.filter(Boolean))));
}

function flacItem(ctx, item) {
    if (converted(ctx, item)) return;
    if (!ctx.encoder) return skip(ctx, item.at, SKIP.noEncoder);
    const flac = readFlac(item.src);
    const target = alacTarget(flac);
    show(ctx, 'convert', item, `FLAC ${describe(flac)} to Apple Lossless ${describe(target)}`);
    if (ctx.dryRun) return count(ctx, 'converted', 0);
    const picture = pickPicture(flac.pictures);
    const cover = picture ? tagCover(ctx, item, picture.data) : null;
    count(ctx, 'converted', encode(ctx, item, flac, target, buildUdta(tagItems(tagsFromVorbis(flac.comments), cover))));
}

function imageItem(ctx, item) {
    const kind = imageKind(withFile(item.src, fd => readAt(fd, 0, 16)));
    const problem = kind !== 'jpeg' ? `${kind ? kind.toUpperCase() : 'unknown'} image`
        : item.size > ART_JPEG_MAX ? 'JPEG larger than 8 MiB' : jpegProblem(fs.readFileSync(item.src));
    if (!problem) return copyItem(ctx, item);
    if (!ctx.convertImage) return copyItem(ctx, item, `copied as it is (${problem}), and the iPod does not show it: make it a baseline JPEG`);
    if (converted(ctx, item)) return;
    show(ctx, 'cover', item, `${problem} to baseline JPEG`);
    if (ctx.dryRun) return count(ctx, 'covers', 0);
    const jpeg = toBaselineJpeg(ctx, item.src, kind);
    count(ctx, 'covers', writeOutput(ctx, item, temp => fs.writeFileSync(temp, jpeg)));
}

const HANDLERS = { copy: copyItem, mp4: mp4Item, flac: flacItem, image: imageItem };

// ---- the library ----
const byName = (a, b) => {
    const x = a.normalize('NFC'), y = b.normalize('NFC');
    return x < y ? -1 : x > y ? 1 : a < b ? -1 : a > b ? 1 : 0;
};

/** What happens to a file, from its name: copy, mp4 (copy or re-encode, from its sample entry), flac (convert to
 * `derived`), image (a cover, as JPEG `derived` when it can be converted), or skip with a reason. */
function classify(ctx, name, at, src, st) {
    const ext = path.extname(name).toLowerCase(), stem = name.slice(0, name.length - ext.length);
    const item = { name, at, src, size: st.size, mtimeMs: st.mtimeMs };
    if (PLAIN_EXTS.has(ext)) item.kind = 'copy';
    else if (MP4_EXTS.has(ext)) item.kind = 'mp4';
    else if (ext === '.flac') Object.assign(item, { kind: 'flac', derived: `${stem}.m4a` });
    else if (IMAGE_EXTS.has(ext) && COVER_STEMS.has(stem.toLowerCase())) {
        item.kind = 'image';
        if (ext !== '.jpg' && ext !== '.jpeg' && ctx.convertImage) item.derived = `${stem}.jpg`;
    } else {
        item.skip = IMAGE_EXTS.has(ext) ? SKIP.otherImage : NOT_PLAYABLE.get(ext) ?? (VIDEO_EXTS.has(ext) ? SKIP.video : SKIP.notMusic);
    }
    if (!item.skip && item.kind !== 'flac' && st.size > FAT32_MAX) item.skip = SKIP.tooBig;
    return item;
}

/** One folder of the source: its files, then its folders (as libsync scans), under names that suit the iPod. */
function visit(ctx, src, at, dest, destRel, depth, blocked) {
    let names;
    try {
        names = fs.readdirSync(src).sort(byName);
    } catch (error) {
        if (FATAL.has(error.code)) throw error;
        return fail(ctx, at || '.', error);
    }
    if (!blocked && !ctx.dryRun) removeLeftovers(ctx, dest);
    const files = [], dirs = [];
    for (const name of names) {
        const here = at ? `${at}/${name}` : name;
        if (name.startsWith('.') || SYSTEM_NAMES.has(name.toLowerCase())) {
            skip(ctx, here, SKIP.system);
            continue;
        }
        let st;
        try {
            st = fs.statSync(path.join(src, name));
        } catch (error) {
            if (error.code === 'ENOENT') skip(ctx, here, SKIP.broken);
            else fail(ctx, here, error);
            continue;
        }
        if (st.isDirectory()) dirs.push({ name, at: here });
        else if (st.isFile()) files.push(classify(ctx, name, here, path.join(src, name), st));
    }
    // Names kept come first, then folders, then the names conversions make (.flac to .m4a, cover.png to cover.jpg),
    // so a collision renames the converted file; a cover that collides is left out.
    const fileRoom = PATH_MAX - utf8Len(destRel ? `Music/${destRel}` : 'Music') - 1, taken = new Set();
    const place = (item, name) => {
        item.destName = uniqueName(sanitizeName(name), taken, fileRoom, item.kind !== 'image');
        if (!item.destName) item.skip = item.kind === 'image' && fitName(sanitizeName(name), fileRoom) ? SKIP.sameCover : SKIP.tooLong;
    };
    for (const item of files) if (!item.skip && !item.derived) place(item, item.name);
    for (const dir of dirs) dir.destName = uniqueName(sanitizeName(dir.name), taken, fileRoom - FILE_ROOM);
    for (const item of files) if (!item.skip && item.derived) place(item, item.derived);
    for (const item of files) {
        if (item.skip || blocked) {
            skip(ctx, item.at, item.skip || blocked);
            continue;
        }
        item.dest = path.join(dest, item.destName);
        item.destRel = destRel ? `${destRel}/${item.destName}` : item.destName;
        try {
            HANDLERS[item.kind](ctx, item);
        } catch (error) {
            if (FATAL.has(error.code)) throw error;
            fail(ctx, item.at, error);
        }
    }
    for (const dir of dirs) {
        const child = path.join(src, dir.name);
        try {
            const real = fs.realpathSync(child);
            if (ctx.seen.has(real)) {
                skip(ctx, dir.at, SKIP.linked);
                continue;
            }
            ctx.seen.add(real);
        } catch (error) {
            fail(ctx, dir.at, error);
            continue;
        }
        const reason = blocked || (depth >= MAX_DEPTH ? SKIP.tooDeep : dir.destName ? '' : SKIP.tooLong);
        const name = dir.destName ?? sanitizeName(dir.name);
        visit(ctx, child, dir.at, path.join(dest, name), destRel ? `${destRel}/${name}` : name, depth + 1, reason);
    }
}

/** The source folder and the iPod's Music folder, refused when they could be a mistake. */
function checkFolders(source, dest) {
    const src = path.resolve(source), music = path.resolve(dest), parent = path.dirname(music);
    check(fs.existsSync(src) && fs.statSync(src).isDirectory(), `${source} is not a folder`);
    check(path.basename(music).toLowerCase() === 'music',
        `${dest} is not a folder named Music: give the Music folder at the top of the iPod's drive (/Volumes/IPOD/Music, E:\\Music)`);
    check(path.basename(parent).toLowerCase() !== 'ipod_control', `${dest} is iTunes's folder: give the Music folder at the top of the iPod's drive`);
    check(fs.existsSync(parent) && fs.statSync(parent).isDirectory(), `${parent} does not exist: is the iPod connected?`);
    check(!fs.existsSync(music) || fs.statSync(music).isDirectory(), `${dest} is not a folder`);
    const fold = s => (process.platform === 'linux' ? s : s.toLowerCase());
    const realSrc = fold(fs.realpathSync(src)), realMusic = fold(path.join(fs.realpathSync(parent), path.basename(music)));
    const within = (a, b) => {
        const r = path.relative(b, a);
        return r === '' || (r.split(path.sep)[0] !== '..' && !path.isAbsolute(r));
    };
    check(!within(realMusic, realSrc) && !within(realSrc, realMusic), 'the source folder and the Music folder overlap');
    return { src, music };
}

function formatBytes(n) {
    if (n < 1024) return `${n} bytes`;
    const units = ['KiB', 'MiB', 'GiB', 'TiB'];
    let v = n / 1024, i = 0;
    for (; v >= 1024 && i < units.length - 1; i++) v /= 1024;
    return `${v.toFixed(1)} ${units[i]}`;
}

/** The lines of the summary printed at the end of a run. */
export function formatSummary(s, dryRun = false) {
    const files = (n, what = 'file') => `${n} ${what}${n === 1 ? '' : 's'}`;
    const sized = x => (x.bytes ? `, ${formatBytes(x.bytes)}` : '');
    const lines = [dryRun ? 'Summary (dry run: nothing was written)' : 'Summary'];
    const row = (label, text) => lines.push(`  ${label.padEnd(11)} ${text}`);
    row('copied', `${files(s.copied.files)}${sized(s.copied)}`);
    row('converted', `${files(s.converted.files)} (FLAC to Apple Lossless)${sized(s.converted)}`);
    row('re-encoded', `${files(s.reencoded.files)} (Apple Lossless to 16-bit)${sized(s.reencoded)}`);
    row('covers', `${files(s.covers.files)} converted to baseline JPEG${sized(s.covers)}${s.covers.tags ? `; pictures in the tags of ${files(s.covers.tags)}` : ''}`);
    const skipped = [...s.skipped].sort((a, b) => b[1] - a[1] || (a[0] < b[0] ? -1 : 1));
    row('skipped', files(skipped.reduce((n, [, k]) => n + k, 0)));
    for (const [reason, k] of skipped) lines.push(`  ${''.padEnd(11)} ${String(k).padStart(6)}  ${reason}`);
    if (s.removed) row('cleaned', `${files(s.removed, 'temporary file')} left by a stopped run`);
    row('errors', String(s.errors.length));
    const bytes = s.copied.bytes + s.converted.bytes + s.reencoded.bytes + s.covers.bytes;
    row(dryRun ? 'to copy' : 'written', dryRun ? `${formatBytes(bytes)}, conversions not counted` : formatBytes(bytes));
    return lines;
}

/** Copies the library in `source` into `dest`, the Music folder at the top of the iPod's drive, and returns the summary.
 * Options: dryRun, force, encoder ('auto', 'afconvert', 'ffmpeg', null for none, or { name, convert(job) }),
 * convertImage (like sipsToJpeg, or null; sips on macOS by default), log (console.log), stageRoot (os.tmpdir(): where
 * encoders write before the result is copied to the iPod). */
export function copyMusic(source, dest, options = {}) {
    const { src, music } = checkFolders(source, dest);
    const ctx = {
        dryRun: !!options.dryRun, force: !!options.force, log: options.log ?? console.log,
        encoder: pickEncoder(options.encoder === undefined ? 'auto' : options.encoder),
        convertImage: options.convertImage !== undefined ? options.convertImage
            : process.platform === 'darwin' && hasCommand('sips', ['-v']) ? sipsToJpeg : null,
        stageRoot: options.stageRoot ?? os.tmpdir(), stageDir: null, staged: 0, temps: 0,
        seen: new Set([fs.realpathSync(src)]), noted: new Set(), covers: new Map(),
        summary: {
            copied: { files: 0, bytes: 0 }, converted: { files: 0, bytes: 0 }, reencoded: { files: 0, bytes: 0 },
            covers: { files: 0, bytes: 0, tags: 0 }, skipped: new Map(), errors: [], notes: [], removed: 0,
        },
    };
    ctx.log(`${ctx.dryRun ? 'Dry run, nothing is written: ' : ''}${src} -> ${music}`);
    ctx.log(ctx.encoder ? `Encoder: ${ctx.encoder.name}`
        : 'Encoder: none, so FLAC and Apple Lossless above 16-bit or 48 kHz are left out (install ffmpeg, or use a Mac)');
    ctx.log(ctx.convertImage ? 'Covers: PNG and progressive JPEG are converted to baseline JPEG'
        : 'Covers: copied as they are (no sips here: PNG and progressive JPEG covers will not show)');
    try {
        if (!ctx.dryRun && !fs.existsSync(music)) fs.mkdirSync(music);
        visit(ctx, src, '', music, '', 0, '');
    } catch (error) {
        if (error.code === 'ENOSPC') error.message = 'the iPod is full (no space left on its drive)';
        throw error;
    } finally {
        if (ctx.stageDir) fs.rmSync(ctx.stageDir, { recursive: true, force: true });
        for (const line of formatSummary(ctx.summary, ctx.dryRun)) ctx.log(line);
    }
    return ctx.summary;
}

function main() {
    const usage = 'usage: node copy-music.mjs SOURCE_DIR DEST_MUSIC_DIR [--dry-run] [--force] [--encoder auto|afconvert|ffmpeg]';
    const { values, positionals } = parseArgs({
        allowPositionals: true,
        options: { 'dry-run': { type: 'boolean' }, force: { type: 'boolean' }, encoder: { type: 'string' }, help: { type: 'boolean', short: 'h' } },
    });
    if (values.help) return console.log(usage);
    check(positionals.length === 2, usage);
    const summary = copyMusic(positionals[0], positionals[1], { dryRun: values['dry-run'], force: values.force, encoder: values.encoder ?? 'auto' });
    if (summary.errors.length) process.exitCode = 1;
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        main();
    } catch (error) {
        console.error(`Stopped: ${error.message}`);
        process.exitCode = 1;
    }
}
