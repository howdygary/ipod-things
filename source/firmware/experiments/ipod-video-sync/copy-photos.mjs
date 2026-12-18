// SPDX-License-Identifier: GPL-3.0-only
// Copies photos into the Photos folder of an iPod Video running GaryOS (PHOTOS.md), which builds the iPod's
// Photo Database from it on eject: every folder at the top of Photos an album (with its subfolders' photos), the photos
// at the top in the Photo Library only. The iPod decodes baseline JPEG only: a 12 MP photo in 3 to 5 seconds in the
// emulator, one of 1,024 pixels in about one. So a JPEG it decodes, of at most --max-side pixels a side (1,024), is
// copied byte for byte with its EXIF orientation (the iPod turns it); anything else (HEIC, AVIF, PNG, GIF, TIFF, BMP,
// WebP, progressive or CMYK JPEG, larger JPEG) becomes a baseline JPEG of at most that size, upright and in sRGB, made
// with sips on macOS, else with ImageMagick on PATH. --keep-size keeps every size, within the iPod's 12 MiB and 32,767
// pixels a side. SOURCE_DIR is only read.
//   node copy-photos.mjs SOURCE_DIR DEST_PHOTOS_DIR [--dry-run] [--force] [--max-side N] [--keep-size]
// DEST_PHOTOS_DIR is the Photos folder at the top of the iPod's drive: /Volumes/IPOD/Photos, E:\Photos.
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { imageKind, sameMtime, sanitizeName, uniqueName } from './copy-music.mjs';

const PATH_MAX = 255;            // vsync_util.h VS_PATH_MAX: the longest path ("Photos\Album\...") the firmware opens
const FILE_ROOM = 48;            // bytes a folder's path leaves for "\" and a file name
const MAX_DEPTH = 15;            // folders below Photos that vphoto.c lists (VP_DEPTH counts Photos too)
const PHOTO_JPEG_MAX = 12 << 20; // vphoto.h VP_JPEG_MAX: the largest JPEG the iPod decodes
const PHOTO_MAX_SIDE = 32767;    // and VP_MAX_SIDE, its most pixels a side
const MIN_SIDE = 16;
export const DEFAULT_MAX_SIDE = 1024;
const JPEG_QUALITY = 80;         // sips's own default is 75
const FAT_TIME_MIN = Date.UTC(1980, 0, 2);
const FAT_TIME_MAX = Date.UTC(2107, 11, 30);
const IMAGE_EXTS = new Set(['.jpg', '.jpeg', '.jpe', '.jfif', '.jif', '.png', '.heic', '.heif', '.hif', '.avif', '.gif',
    '.tif', '.tiff', '.bmp', '.dib', '.webp']);
const JPEG_EXTS = new Set(['.jpg', '.jpeg', '.jpe']);    // what vphoto.c reads: a JPEG keeps its name, others become .jpg
const KIND_NAMES = { jpeg: 'JPEG', png: 'PNG', heic: 'HEIC', avif: 'AVIF', gif: 'GIF', tiff: 'TIFF', bmp: 'BMP', webp: 'WebP' };
const HEIF_BRANDS = new Set(['heic', 'heix', 'hevc', 'hevx', 'heim', 'heis', 'hevm', 'hevs', 'mif1', 'msf1', 'avci']);
const AVIF_BRANDS = new Set(['avif', 'avis']);
const SYSTEM_NAMES = new Set(['thumbs.db', 'desktop.ini', '@eadir', '#recycle', '#snapshot', '$recycle.bin', 'system volume information']);
const LIBRARY = /\.(photoslibrary|migratedphotolibrary|photolibrary|aplibrary)$|^iphoto library$/i;
const APPLE_NAMES = /^photo database|^(thumbs|full resolution)$/i;   // Apple's at the top of Photos, which vphoto.c leaves alone
const FATAL = new Set(['ENOSPC', 'EROFS', 'EDQUOT']);
const TEMP_NAME = /^\.copy-photos-(\d+)-\d+\.part$/;
const TOO_LARGE = 'JPEG larger than 12 MiB';

/** Reasons for files left out, as the summary counts them. */
export const SKIP = {
    upToDate: 'already on the iPod',
    system: 'system file',
    notPhoto: 'not a photo',
    unknown: 'not a JPEG, PNG, HEIC, AVIF, GIF, TIFF, BMP or WebP image',
    noConverter: 'needs a converter (sips on macOS, or ImageMagick on PATH)',
    library: 'photo library: export its photos to a folder first',
    tooDeep: `in a folder nested more than ${MAX_DEPTH} deep below Photos`,
    tooLong: `path longer than the ${PATH_MAX} bytes the iPod opens`,
    linked: 'folder already copied through another link',
    broken: 'link to a missing file',
};
const QUIET = new Set([SKIP.upToDate, SKIP.system, SKIP.notPhoto, SKIP.noConverter]);

function check(condition, message) {
    if (!condition) throw new Error(message);
}

const utf8Len = s => Buffer.byteLength(s, 'utf8');
// FAT keeps local time, in 2-second steps, from 1980 to 2107.
const fatTime = ms => Math.min(Math.max(ms, FAT_TIME_MIN), FAT_TIME_MAX);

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

/** Copies the bytes only: fs.copyFile may copy extended attributes, which macOS keeps in "._" files on FAT32. */
function copyBytes(src, dst) {
    withFile(src, (fd, size) => {
        const out = fs.openSync(dst, 'w');
        try {
            const buf = Buffer.allocUnsafe(1 << 20);
            for (let pos = 0; pos < size;) {
                const n = fs.readSync(fd, buf, 0, Math.min(buf.length, size - pos), pos);
                check(n > 0, 'the file got shorter while it was copied');
                for (let done = 0; done < n;) done += fs.writeSync(out, buf, done, n - done);
                pos += n;
            }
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

// ---- photos ----
/** 'jpeg', 'png', 'heic', 'avif', 'gif', 'tiff', 'bmp' or 'webp' from an image's first bytes (at least 32 of them for
 * HEIF: its ftyp box's brands); '' for anything else. */
export function photoKind(head) {
    const kind = imageKind(head);
    if (kind || head.length < 16 || head.toString('latin1', 4, 8) !== 'ftyp') return kind;
    const brands = [head.toString('latin1', 8, 12)];
    for (let p = 16, end = Math.min(head.length, head.readUInt32BE(0)); p + 4 <= end; p += 4) brands.push(head.toString('latin1', p, p + 4));
    if (brands.some(b => AVIF_BRANDS.has(b))) return 'avif';
    return brands.some(b => HEIF_BRANDS.has(b)) ? 'heic' : '';
}

/** The Orientation (1 to 8) in IFD0 of an EXIF block ("II" or "MM", then a TIFF header); 0 without a valid one. */
function exifOrientation(tiff) {
    if (tiff.length < 8) return 0;
    const le = tiff.toString('latin1', 0, 2) === 'II';
    const u16 = at => (le ? tiff.readUInt16LE(at) : tiff.readUInt16BE(at)), u32 = at => (le ? tiff.readUInt32LE(at) : tiff.readUInt32BE(at));
    const ifd = u32(4);
    if (ifd + 2 > tiff.length) return 0;
    for (let i = 0, n = u16(ifd); i < n && ifd + 14 + 12 * i <= tiff.length; i++) {
        const entry = ifd + 2 + 12 * i;
        if (u16(entry) !== 0x0112) continue;
        const value = u16(entry + 8);
        return u16(entry + 2) === 3 && value >= 1 && value <= 8 ? value : 0;
    }
    return 0;
}

/** Whether a JPEG has an end of image after `from` (the start of its first scan's data), looked for from the end as
 * vphoto.c does: anything may follow it (an Android motion photo's video...), but a copy cut short has none. */
function hasEnd(read, from, size) {
    for (let end = size, window = 1024; end - from >= 2; window = 1 << 16) {
        const start = Math.max(from, end - window), chunk = read(start, end - start);
        for (let i = chunk.length - 2; i >= 0; i--) if (chunk[i] === 0xff && chunk[i + 1] === 0xd9) return true;
        if (start === from) break;
        end = start + 1;
    }
    return false;
}

/** What the iPod makes of a JPEG of `size` bytes, from its markers up to the first scan (`read(position, length)` gives
 * its bytes): width, height, the EXIF orientation (0 without one), and `problem`, why the iPod cannot show it ('' if
 * it can). Its decoder, foldersync's rbjpeg, takes baseline and extended Huffman JPEGs: 8-bit, 1 or 3 components (YCbCr),
 * luma sampled at most 2 x 2 and chroma 1 x 1, in one interleaved scan; vphoto.c reads at most 12 MiB, 32,767 pixels
 * a side, and leaves out a JPEG without an end. */
export function inspectJpeg(read, size) {
    const facts = { problem: '', width: 0, height: 0, orientation: 0 };
    const fail = problem => Object.assign(facts, { problem });
    const soi = read(0, 2);
    if (soi.length < 2 || soi[0] !== 0xff || soi[1] !== 0xd8) return fail('not a JPEG');
    let components = 0, adobe = -1;
    for (let p = 2; ;) {
        const h = read(p, 4);
        if (h.length < 2 || h[0] !== 0xff) return fail('damaged JPEG');
        const marker = h[1];
        if (marker === 0xff) { p++; continue; }
        if (marker === 0x01 || (marker >= 0xd0 && marker <= 0xd8)) { p += 2; continue; }
        if (marker === 0xd9 || h.length < 4) return fail('damaged JPEG');
        const length = h.readUInt16BE(2);
        if (length < 2 || p + 2 + length > size) return fail('damaged JPEG');
        const body = () => read(p + 4, length - 2);
        if (marker >= 0xc0 && marker <= 0xcf && ![0xc4, 0xc8, 0xcc].includes(marker)) {
            const f = body();
            components = f.length >= 6 ? f[5] : 0;
            if (!components || f.length < 6 + 3 * components) return fail('damaged JPEG');
            facts.height = f.readUInt16BE(1);
            facts.width = f.readUInt16BE(3);
            if ([0xc2, 0xc6, 0xca, 0xce].includes(marker)) return fail('progressive JPEG');
            if (marker === 0xc9) return fail('arithmetic-coded JPEG');
            if (marker !== 0xc0 && marker !== 0xc1) return fail('lossless or hierarchical JPEG');
            if (!facts.width || !facts.height) return fail('damaged JPEG');
            if (f[0] !== 8) return fail(`${f[0]}-bit JPEG`);
            if (components === 4) return fail('CMYK JPEG');
            if (components !== 1 && components !== 3) return fail(`JPEG with ${components} components`);
            const sampled = v => v >> 4 >= 1 && v >> 4 <= 2 && (v & 15) >= 1 && (v & 15) <= 2;
            if (components === 3 && (!sampled(f[7]) || f[10] !== 0x11 || f[13] !== 0x11)) return fail('JPEG with unusual chroma subsampling');
        } else if (marker === 0xcc) {
            return fail('arithmetic-coded JPEG');
        } else if (marker === 0xe1 && !facts.orientation) {
            const app = body();
            if (app.toString('latin1', 0, 6) === 'Exif\0\0') facts.orientation = exifOrientation(app.subarray(6));
        } else if (marker === 0xee) {
            const app = body();
            if (app.length >= 12 && app.toString('latin1', 0, 5) === 'Adobe') adobe = app[11];
        } else if (marker === 0xda) {
            if (!components) return fail('damaged JPEG');
            if (read(p + 4, 1)[0] !== components) return fail('JPEG with a scan per colour');
            if (components === 3 && adobe === 0) return fail('RGB JPEG');
            if (size > PHOTO_JPEG_MAX) return fail(TOO_LARGE);
            if (Math.max(facts.width, facts.height) > PHOTO_MAX_SIDE) return fail(`JPEG more than ${PHOTO_MAX_SIDE} pixels a side`);
            return hasEnd(read, p + 2 + length, size) ? facts : fail('JPEG cut short (no end of image)');
        }
        p += 2 + length;
    }
}

/** inspectJpeg for a JPEG in memory. */
export const jpegFacts = buf => inspectJpeg((position, length) => buf.subarray(position, position + length), buf.length);

const fileJpegFacts = file => withFile(file, (fd, size) => inspectJpeg((position, length) => readAt(fd, position, length), size));

// ---- converters ----
/** Runs a tool and returns what it printed; an error ends with its error line, else the last line it printed. */
function runTool(command, args) {
    const r = spawnSync(command, args, { encoding: 'utf8', maxBuffer: 64 << 20, stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true });
    if (r.error) throw new Error(r.error.code === 'ENOENT' ? `${command} was not found` : `${command}: ${r.error.message}`);
    if (r.status !== 0) {
        const lines = `${r.stdout}\n${r.stderr}`.split(/\r?\n/).map(s => s.trim()).filter(Boolean);
        const said = lines.find(s => /^error\b/i.test(s)) ?? lines.pop();
        throw new Error(`${command} failed (${r.signal ?? `exit ${r.status}`})${said ? `: ${said}` : ''}`);
    }
    return r.stdout;
}

const hasCommand = (command, args) => !spawnSync(command, args, { stdio: 'ignore', windowsHide: true }).error;

/** sips's runs for a job: to BMP, shrunk with -Z to `resize` pixels if given (-Z also enlarges, so only for larger
 * images), then to baseline JPEG. sips keeps a JPEG's progressive mode when it writes JPEG, and keeps the EXIF
 * orientation (a HEIC's irot and imir too) with the pixels as stored, also through PNG, TIFF and HEIC; BMP holds none,
 * so sips writes it upright, turned and mirrored as the orientation says, and in sRGB (a Display P3 photo's colours
 * converted), and the JPEG made from it is upright, without an orientation, in sRGB, transparency on white. */
export function sipsSteps({ input, output, intermediate, resize }) {
    return [
        ['sips', ['-s', 'format', 'bmp', ...(resize ? ['-Z', String(resize)] : []), input, '--out', intermediate]],
        ['sips', ['-s', 'format', 'jpeg', '-s', 'formatOptions', String(JPEG_QUALITY), intermediate, '--out', output]],
    ];
}

/** Width and height of an image as sips reads them (as stored, before any orientation). */
function sipsSize(file) {
    const said = runTool('sips', ['-g', 'pixelWidth', '-g', 'pixelHeight', file]);
    const width = /pixelWidth:\s*(\d+)/.exec(said), height = /pixelHeight:\s*(\d+)/.exec(said);
    check(width && height, 'sips cannot read this image');
    return { width: Number(width[1]), height: Number(height[1]) };
}

function sipsConvert(job) {
    const { width, height } = job.width && job.height ? job : sipsSize(job.input);
    const resize = job.maxSide && Math.max(width, height) > job.maxSide ? job.maxSide : 0;
    for (const [command, args] of sipsSteps({ ...job, resize })) runTool(command, args);
}

/** ImageMagick's arguments for a job (magick, or convert before version 7): the first frame, turned upright as its
 * orientation says, in sRGB, transparency on white, shrunk (never enlarged) to `maxSide` pixels a side if given,
 * without metadata, as baseline JPEG with chroma at half the resolution (4:2:0); -interlace none, as ImageMagick too
 * keeps a progressive JPEG progressive. */
export function magickArgs({ input, output, maxSide }) {
    return [
        `${input}[0]`, '-auto-orient', '-colorspace', 'sRGB', '-background', 'white', '-alpha', 'remove', '-alpha', 'off',
        ...(maxSide ? ['-resize', `${maxSide}x${maxSide}>`] : []),
        '-strip', '-interlace', 'none', '-sampling-factor', '2x2,1x1,1x1', '-quality', String(JPEG_QUALITY), `jpeg:${output}`,
    ];
}

export const CONVERTERS = {
    sips: { name: 'sips', convert: sipsConvert },
    magick: { name: 'ImageMagick (magick)', convert: job => { runTool('magick', magickArgs(job)); } },
    convert: { name: 'ImageMagick (convert)', convert: job => { runTool('convert', magickArgs(job)); } },
};

/** The converter for `choice`: 'auto' takes sips on macOS, else ImageMagick's magick on PATH, else its convert (never on
 * Windows, whose convert.exe turns FAT drives into NTFS), else none (null). A converter object ({ name, convert(job) })
 * or null is taken as it is. */
export function pickConverter(choice = 'auto', { platform = process.platform, has = hasCommand } = {}) {
    if (choice === null || typeof choice === 'object') return choice;
    check(choice === 'auto', 'the converter is auto, null or { name, convert(job) }');
    if (platform === 'darwin' && has('sips', ['-v'])) return CONVERTERS.sips;
    if (has('magick', ['-version'])) return CONVERTERS.magick;
    return platform !== 'win32' && has('convert', ['-version']) ? CONVERTERS.convert : null;
}

// ---- copying ----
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

/** A note, once per folder. */
function note(ctx, item, message) {
    const key = `${path.posix.dirname(item.at)}\0${message}`;
    if (ctx.noted.has(key)) return;
    ctx.noted.add(key);
    ctx.summary.notes.push({ path: item.at, message });
    ctx.log(`note      ${item.at}: ${message}`);
}

function count(ctx, what, bytes, why) {
    const tally = ctx.summary[what];
    tally.files++;
    tally.bytes += bytes;
    if (why) tally.why.set(why, (tally.why.get(why) ?? 0) + 1);
}

function stagePath(ctx, ext) {
    ctx.stageDir ??= fs.mkdtempSync(path.join(ctx.stageRoot, 'copy-photos-'));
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
    const temp = path.join(dir, `.copy-photos-${process.pid}-${++ctx.temps}.part`);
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

/** Whether a conversion's output is there already, dated as its source; never with --force. A JPEG the iPod decodes may
 * be there unchanged instead, of its very size, copied by a run with --keep-size or without a converter. */
function convertedAlready(ctx, item) {
    const st = !ctx.force && fileStat(item.dest);
    const copied = !!st && item.kind === 'jpeg' && !item.jpeg.problem && st.size === item.size;
    return !!st && !copied && sameMtime(st.mtimeMs, fatTime(item.mtimeMs));
}

/** Converts `item` with ctx.converter to `output`, a JPEG in the stage folder, and checks that the iPod can show it,
 * upright as it is; one larger than 12 MiB is made again, smaller, until it fits. */
function toJpeg(ctx, item, output) {
    const intermediate = stagePath(ctx, '.bmp');
    let side = ctx.keepSize ? PHOTO_MAX_SIDE : ctx.maxSide;
    try {
        for (let tries = 1; ; tries++) {
            fs.rmSync(output, { force: true });
            ctx.converter.convert({ input: item.src, output, intermediate, maxSide: side, width: item.jpeg?.width, height: item.jpeg?.height });
            const st = fileStat(output);
            check(st, `${ctx.converter.name} wrote no JPEG`);
            const facts = fileJpegFacts(output);
            if (facts.problem === TOO_LARGE && tries < 6) {
                const longest = Math.max(facts.width, facts.height);
                side = Math.max(MIN_SIDE, Math.min(longest - 1, Math.floor(longest * Math.sqrt(PHOTO_JPEG_MAX / st.size) * 0.9)));
                continue;
            }
            check(!facts.problem, `${ctx.converter.name} made a ${facts.problem}`);
            check(facts.orientation <= 1, `${ctx.converter.name} left EXIF orientation ${facts.orientation} in the JPEG`);
            return;
        }
    } finally {
        fs.rmSync(intermediate, { force: true });
    }
}

function copyItem(ctx, item, why) {
    if (upToDate(ctx, item)) return skip(ctx, item.at, SKIP.upToDate);
    show(ctx, 'copy', item);
    if (why) note(ctx, item, why);
    count(ctx, 'copied', ctx.dryRun ? item.size : writeOutput(ctx, item, temp => copyBytes(item.src, temp)));
}

function photoItem(ctx, item) {
    if (item.copy) return copyItem(ctx, item);
    if (!ctx.converter) {
        if (item.kind === 'jpeg' && !item.jpeg.problem) {
            return copyItem(ctx, item, 'copied at full size, as there is no converter here to make it smaller: the iPod takes longer to show it');
        }
        return skip(ctx, item.at, SKIP.noConverter);
    }
    if (convertedAlready(ctx, item)) return skip(ctx, item.at, SKIP.upToDate);
    show(ctx, 'convert', item, item.detail);
    if (ctx.dryRun) return count(ctx, 'converted', 0, item.why);
    const output = stagePath(ctx, '.jpg');
    try {
        toJpeg(ctx, item, output);
        count(ctx, 'converted', writeOutput(ctx, item, temp => copyBytes(output, temp)), item.why);
    } finally {
        fs.rmSync(output, { force: true });
    }
}

// ---- the folders ----
const byName = (a, b) => {
    const x = a.normalize('NFC'), y = b.normalize('NFC');
    return x < y ? -1 : x > y ? 1 : a < b ? -1 : a > b ? 1 : 0;
};

/** What happens to a file: a photo (by its extension, its kind by its first bytes) is copied as it is (`copy`) or
 * converted (`why`, for the summary, and `detail`), under `outName`; anything else is skipped with a reason. */
function classify(ctx, name, at, src, st) {
    const ext = path.extname(name).toLowerCase(), item = { name, at, src, size: st.size, mtimeMs: st.mtimeMs };
    if (!IMAGE_EXTS.has(ext)) return Object.assign(item, { skip: SKIP.notPhoto });
    Object.assign(item, withFile(src, (fd, size) => {
        const kind = photoKind(readAt(fd, 0, 64));
        return { kind, jpeg: kind === 'jpeg' ? inspectJpeg((position, length) => readAt(fd, position, length), size) : null };
    }));
    if (!item.kind) return Object.assign(item, { skip: SKIP.unknown });
    item.outName = item.kind === 'jpeg' && JPEG_EXTS.has(ext) ? name : `${name.slice(0, name.length - ext.length)}.jpg`;
    const target = ctx.keepSize ? 'baseline JPEG' : `baseline JPEG of at most ${ctx.maxSide} pixels`;
    if (item.kind !== 'jpeg' || item.jpeg.problem) {
        item.why = item.kind === 'jpeg' ? item.jpeg.problem : `${KIND_NAMES[item.kind]} image`;
        item.detail = `${item.why} to ${target}`;
    } else if (!ctx.keepSize && Math.max(item.jpeg.width, item.jpeg.height) > ctx.maxSide) {
        const { width, height, orientation } = item.jpeg;
        item.why = `JPEG larger than ${ctx.maxSide} pixels`;
        item.detail = `${orientation >= 5 ? `${height} x ${width}` : `${width} x ${height}`} pixels to at most ${ctx.maxSide}`;
    } else {
        item.copy = true;
    }
    return item;
}

/** One folder of the source: its files, then its folders, under names that suit the iPod. */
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
        try {
            const st = fs.statSync(path.join(src, name));
            if (st.isDirectory()) {
                if (LIBRARY.test(name)) skip(ctx, here, SKIP.library);
                else dirs.push({ name, at: here });
            } else if (st.isFile()) {
                files.push(classify(ctx, name, here, path.join(src, name), st));
            }
        } catch (error) {
            if (FATAL.has(error.code)) throw error;
            if (error.code === 'ENOENT') skip(ctx, here, SKIP.broken);
            else fail(ctx, here, error);
        }
    }
    // Names kept come first, then folders, then the names conversions make (IMG_0001.HEIC to IMG_0001.jpg), so a
    // collision renames the converted photo: IMG_0001 (2).jpg next to IMG_0001.JPG. At the top, a name the iPod keeps
    // for Apple's Photo Database, Thumbs or Full Resolution gets a "_" before it.
    const fileRoom = PATH_MAX - utf8Len(destRel ? `Photos/${destRel}` : 'Photos') - 1, taken = new Set();
    const fit = (name, room) => uniqueName(!destRel && APPLE_NAMES.test(name) ? `_${name}` : name, taken, room);
    const place = item => {
        item.destName = fit(sanitizeName(item.outName), fileRoom);
        if (!item.destName) item.skip = SKIP.tooLong;
    };
    for (const item of files) if (!item.skip && item.outName === item.name) place(item);
    for (const dir of dirs) dir.destName = fit(sanitizeName(dir.name), fileRoom - FILE_ROOM);
    for (const item of files) if (!item.skip && item.outName !== item.name) place(item);
    for (const item of files) {
        if (item.skip || blocked) {
            skip(ctx, item.at, item.skip || blocked);
            continue;
        }
        item.dest = path.join(dest, item.destName);
        item.destRel = destRel ? `${destRel}/${item.destName}` : item.destName;
        try {
            photoItem(ctx, item);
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

/** The source folder and the iPod's Photos folder, refused when they could be a mistake. */
function checkFolders(source, dest) {
    const src = path.resolve(source), photos = path.resolve(dest), parent = path.dirname(photos);
    const inIpodControl = p => p.split(path.sep).some(part => part.toLowerCase() === 'ipod_control');
    const control = `${dest} is inside iPod_Control, where iTunes keeps the iPod's own Photo Database: give the Photos folder at the top of the iPod's drive`;
    check(fs.existsSync(src) && fs.statSync(src).isDirectory(), `${source} is not a folder`);
    check(path.basename(photos).toLowerCase() === 'photos',
        `${dest} is not a folder named Photos: give the Photos folder at the top of the iPod's drive (/Volumes/IPOD/Photos, E:\\Photos)`);
    check(!inIpodControl(parent), control);
    check(fs.existsSync(parent) && fs.statSync(parent).isDirectory(), `${parent} does not exist: is the iPod connected?`);
    check(!inIpodControl(fs.realpathSync(parent)), control);
    check(!fs.existsSync(photos) || fs.statSync(photos).isDirectory(), `${dest} is not a folder`);
    const fold = s => (process.platform === 'linux' ? s : s.toLowerCase());
    const realSrc = fold(fs.realpathSync(src)), realPhotos = fold(path.join(fs.realpathSync(parent), path.basename(photos)));
    const within = (a, b) => {
        const r = path.relative(b, a);
        return r === '' || (r.split(path.sep)[0] !== '..' && !path.isAbsolute(r));
    };
    check(!within(realPhotos, realSrc) && !within(realSrc, realPhotos), 'the source folder and the Photos folder overlap');
    return { src, photos };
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
    const reasons = counts => {
        for (const [reason, k] of [...counts].sort((a, b) => b[1] - a[1] || (a[0] < b[0] ? -1 : 1))) {
            lines.push(`  ${''.padEnd(11)} ${String(k).padStart(6)}  ${reason}`);
        }
    };
    row('copied', `${files(s.copied.files)} byte for byte${sized(s.copied)}`);
    row('converted', `${files(s.converted.files)} to baseline JPEG${sized(s.converted)}`);
    reasons(s.converted.why);
    row('skipped', files([...s.skipped.values()].reduce((n, k) => n + k, 0)));
    reasons(s.skipped);
    if (s.removed) row('cleaned', `${files(s.removed, 'temporary file')} left by a stopped run`);
    row('errors', String(s.errors.length));
    row(dryRun ? 'to copy' : 'written', dryRun ? `${formatBytes(s.copied.bytes)}, conversions not counted`
        : formatBytes(s.copied.bytes + s.converted.bytes));
    return lines;
}

const sideError = `--max-side takes a whole number of pixels from ${MIN_SIDE} to ${PHOTO_MAX_SIDE}`;

/** Copies the photos in `source` into `dest`, the Photos folder at the top of the iPod's drive, and returns the summary.
 * Options: dryRun, force, maxSide (DEFAULT_MAX_SIDE), keepSize, converter ('auto', null for none, or
 * { name, convert(job) }: job { input, output, intermediate, maxSide, width?, height? }), log (console.log), stageRoot
 * (os.tmpdir(): where converters write before the result is copied to the iPod). */
export function copyPhotos(source, dest, options = {}) {
    const keepSize = !!options.keepSize, maxSide = options.maxSide ?? DEFAULT_MAX_SIDE;
    check(Number.isInteger(maxSide) && maxSide >= MIN_SIDE && maxSide <= PHOTO_MAX_SIDE, sideError);
    check(!keepSize || options.maxSide === undefined, '--keep-size and --max-side do not go together');
    const { src, photos } = checkFolders(source, dest);
    const ctx = {
        dryRun: !!options.dryRun, force: !!options.force, keepSize, maxSide, log: options.log ?? console.log,
        converter: pickConverter(options.converter === undefined ? 'auto' : options.converter),
        stageRoot: options.stageRoot ?? os.tmpdir(), stageDir: null, staged: 0, temps: 0,
        seen: new Set([fs.realpathSync(src)]), noted: new Set(),
        summary: {
            copied: { files: 0, bytes: 0 }, converted: { files: 0, bytes: 0, why: new Map() },
            skipped: new Map(), errors: [], notes: [], removed: 0,
        },
    };
    ctx.log(`${ctx.dryRun ? 'Dry run, nothing is written: ' : ''}${src} -> ${photos}`);
    ctx.log(ctx.converter ? `Converter: ${ctx.converter.name}`
        : 'Converter: none, so photos that are not baseline JPEG are left out (install ImageMagick, or use a Mac)');
    ctx.log(keepSize ? `Size: kept (--keep-size), within the iPod's 12 MiB and ${PHOTO_MAX_SIDE} pixels a side`
        : `Size: at most ${maxSide} pixels a side (--max-side); baseline JPEG within it are copied as they are`);
    try {
        if (!ctx.dryRun && !fs.existsSync(photos)) fs.mkdirSync(photos);
        visit(ctx, src, '', photos, '', 0, '');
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
    const usage = 'usage: node copy-photos.mjs SOURCE_DIR DEST_PHOTOS_DIR [--dry-run] [--force] [--max-side N] [--keep-size]';
    const { values, positionals } = parseArgs({
        allowPositionals: true,
        options: {
            'dry-run': { type: 'boolean' }, force: { type: 'boolean' }, 'max-side': { type: 'string' }, 'keep-size': { type: 'boolean' },
            help: { type: 'boolean', short: 'h' },
        },
    });
    if (values.help) return console.log(usage);
    check(positionals.length === 2, usage);
    const side = values['max-side'];
    check(side === undefined || /^\d+$/.test(side), sideError);
    const summary = copyPhotos(positionals[0], positionals[1], {
        dryRun: values['dry-run'], force: values.force, keepSize: values['keep-size'], maxSide: side === undefined ? undefined : Number(side),
    });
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
