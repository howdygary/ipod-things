#!/usr/bin/env node
// Writes small, generic, silent sample tracks for the iPod Video music sync tests:
// MPEG-1 Layer III files with ID3v2.3 tags and AAC-LC .m4a files with iTunes-style tags.
//   node make-samples.mjs OUT_DIR [--batch 1|2|unicode|art | --large N [--from K] [--varied] [--art]]
// Batch 1 is the first library, batch 2 the files added for the incremental-sync test, batch
// unicode names beyond ASCII, batch art albums with every kind of cover the sync reads (generated
// abstract images: sample-covers.mjs). --large makes N one-frame MP3s in 10-track albums, numbered
// from K; with --varied their names are generic words of different lengths (up to 2,000 artists
// and albums) instead of "Sample Artist 0001", the worst case for Apple's library load; with --art
// every album has a cover: a cover.jpg in even-numbered albums, a picture in each song's tags in
// odd-numbered ones.
import fs from 'node:fs';
import path from 'node:path';
import { coverJpeg } from './sample-covers.mjs';

const BATCHES = {
  1: [
    { file: 'Sample Artist/Sample Album/01 First Sample.mp3', title: 'First Sample', artist: 'Sample Artist', album: 'Sample Album', track: [1, 2], seconds: 6 },
    { file: 'Sample Artist/Sample Album/02 Second Sample.m4a', title: 'Second Sample', artist: 'Sample Artist', album: 'Sample Album', track: [2, 2], seconds: 7 },
    { file: 'Example Band/Example Album/01 Example Track.mp3', title: 'Example Track', artist: 'Example Band', album: 'Example Album', albumArtist: 'Example Band', track: [1, 1], seconds: 5 },
  ],
  2: [
    { file: 'Demo Group/Demo Record/01 Demo Song.m4a', title: 'Demo Song', artist: 'Demo Group', album: 'Demo Record', track: [1, 2], seconds: 6 },
    { file: 'Demo Group/Demo Record/02 Demo Song Two.mp3', title: 'Demo Song Two', artist: 'Demo Group', album: 'Demo Record', track: [2, 2], seconds: 4 },
  ],
  // names beyond ASCII: accented Latin, Cyrillic and Japanese (generic words: sample, album, song)
  unicode: [
    { file: 'Café Échantillon/Été Album/01 Señor Canción.mp3', title: 'Señor Canción', artist: 'Café Échantillon', album: 'Été Album', track: [1, 2], seconds: 4 },
    { file: 'Café Échantillon/Été Album/02 Über Straße.mp3', title: 'Über Straße', artist: 'Café Échantillon', album: 'Été Album', track: [2, 2], seconds: 4 },
    { file: 'Образец/Альбом/01 Песня.mp3', title: 'Песня', artist: 'Образец', album: 'Альбом', track: [1, 1], seconds: 4 },
    { file: 'サンプル/アルバム/01 うた.mp3', title: 'うた', artist: 'サンプル', album: 'アルバム', track: [1, 1], seconds: 4 },
  ],
  // every kind of cover (songs of 30 s, to look at Now Playing): an image named cover.jpg, the picture in the first song's ID3 tag (v2.3,
  // and v2.4 behind a cover.jpg the iPod cannot decode), an MP4 covr, a Folder.JPG beside a back
  // cover, another .jpg of the folder, and an album with none
  art: [
    { file: 'Sample Painter/First Canvas/cover.jpg', image: () => coverJpeg('First Canvas') },
    { file: 'Sample Painter/First Canvas/01 Canvas One.mp3', title: 'Canvas One', artist: 'Sample Painter', album: 'First Canvas', track: [1, 2], seconds: 30 },
    { file: 'Sample Painter/First Canvas/02 Canvas Two.mp3', title: 'Canvas Two', artist: 'Sample Painter', album: 'First Canvas', track: [2, 2], seconds: 30 },
    { file: 'Sample Painter/Second Canvas/Second Canvas.jpg', image: () => coverJpeg('Second Canvas', { size: 400 }) },
    { file: 'Sample Painter/Second Canvas/01 Sketch.mp3', title: 'Sketch', artist: 'Sample Painter', album: 'Second Canvas', track: [1, 1], seconds: 30 },
    { file: 'Example Mosaic/Tiles/01 Tile One.mp3', title: 'Tile One', artist: 'Example Mosaic', album: 'Tiles', track: [1, 2], seconds: 30, picture: () => coverJpeg('Tiles', { subsample: false }) },
    { file: 'Example Mosaic/Tiles/02 Tile Two.mp3', title: 'Tile Two', artist: 'Example Mosaic', album: 'Tiles', track: [2, 2], seconds: 30, picture: () => coverJpeg('Tiles', { subsample: false }) },
    { file: 'Demo Prism/Spectrum/01 Red Shift.m4a', title: 'Red Shift', artist: 'Demo Prism', album: 'Spectrum', track: [1, 2], seconds: 30, picture: () => coverJpeg('Spectrum', { size: 500 }) },
    { file: 'Demo Prism/Spectrum/02 Blue Shift.mp3', title: 'Blue Shift', artist: 'Demo Prism', album: 'Spectrum', track: [2, 2], seconds: 30 },
    { file: 'Test Sketch/Outline/Folder.JPG', image: () => coverJpeg('Outline', { size: 240, subsample: false }) },
    { file: 'Test Sketch/Outline/back.jpg', image: () => coverJpeg('Outline back') },
    { file: 'Test Sketch/Outline/01 Outline.mp3', title: 'Outline', artist: 'Test Sketch', album: 'Outline', track: [1, 1], seconds: 30 },
    { file: 'Mock Gallery/Blank Wall/01 Empty Frame.mp3', title: 'Empty Frame', artist: 'Mock Gallery', album: 'Blank Wall', track: [1, 1], seconds: 30 },
    { file: 'Trial Studio/Layers/cover.jpg', image: () => coverJpeg('Layers cover', { progressive: true }) },
    { file: 'Trial Studio/Layers/01 Fallback.mp3', title: 'Fallback', artist: 'Trial Studio', album: 'Layers', track: [1, 1], seconds: 30, id3: 4, picture: () => coverJpeg('Layers') },
  ],
};

const be32 = v => { const b = Buffer.alloc(4); b.writeUInt32BE(v >>> 0); return b; };
const be16 = v => { const b = Buffer.alloc(2); b.writeUInt16BE(v); return b; };
const box = (type, ...parts) => { const body = Buffer.concat(parts); return Buffer.concat([be32(8 + body.length), Buffer.from(type, 'latin1'), body]); };
const full = (type, verFlags, ...parts) => box(type, be32(verFlags), ...parts);
const syncsafe = n => Buffer.from([(n >> 21) & 127, (n >> 14) & 127, (n >> 7) & 127, n & 127]);

// ID3v2 frames: sizes are plain in v2.3 and syncsafe in v2.4
function id3Frame(id, text, v = 3) {
  const body = Buffer.concat([Buffer.from([1, 0xff, 0xfe]), Buffer.from(text, 'utf16le')]);
  return Buffer.concat([Buffer.from(id, 'latin1'), v === 4 ? syncsafe(body.length) : be32(body.length), Buffer.from([0, 0]), body]);
}
// a front cover (picture type 3) with an empty description
function apicFrame(jpeg, v = 3) {
  const body = Buffer.concat([Buffer.from([0]), Buffer.from('image/jpeg\0', 'latin1'), Buffer.from([3, 0]), jpeg]);
  return Buffer.concat([Buffer.from('APIC', 'latin1'), v === 4 ? syncsafe(body.length) : be32(body.length), Buffer.from([0, 0]), body]);
}

function mp3(t) {
  const v = t.id3 ?? 3;
  const frames = [id3Frame('TIT2', t.title, v), id3Frame('TPE1', t.artist, v), id3Frame('TALB', t.album, v), id3Frame('TRCK', `${t.track[0]}/${t.track[1]}`, v)];
  if (t.albumArtist) frames.push(id3Frame('TPE2', t.albumArtist, v));
  if (t.picture) frames.push(apicFrame(t.picture, v));
  const tags = Buffer.concat(frames);
  const head = Buffer.concat([Buffer.from('ID3'), Buffer.from([v, 0, 0]), syncsafe(tags.length)]);
  // 128 kbit/s, 44.1 kHz, joint stereo, no CRC: 417-byte frames whose all-zero side info decodes to silence.
  const frame = Buffer.alloc(417);
  frame.set([0xff, 0xfb, 0x90, 0x44]);
  const n = Math.round(t.seconds * 44100 / 1152);
  return Buffer.concat([head, tags, ...Array(n).fill(frame)]);
}

function m4a(t) {
  const rate = 44100, n = Math.round(t.seconds * rate / 1024), dur = n * 1024;
  // One silent stereo AAC-LC raw_data_block: a channel pair, both channels with no bands, then END.
  const silent = Buffer.from([0x20, 0xa0, 0x00, 0x02, 0x80, 0x00, 0x0e]);
  // Descriptor lengths in iTunes' four-byte form (0x80 0x80 0x80 n).
  const desc = (tag, ...parts) => { const body = Buffer.concat(parts); return Buffer.concat([Buffer.from([tag, 0x80, 0x80, 0x80, body.length]), body]); };
  const esds = full('esds', 0, desc(0x03, Buffer.from([0, 0, 0]),
    desc(0x04, Buffer.from([0x40, 0x15, 0, 0x18, 0]), be32(64000), be32(64000), desc(0x05, Buffer.from([0x12, 0x10]))),
    desc(0x06, Buffer.from([2]))));
  const mp4a = box('mp4a', Buffer.alloc(6), be16(1), Buffer.alloc(8), be16(2), be16(16), Buffer.alloc(4), be32(rate << 16), esds);
  const ilstItem = (type, data, flags = 1) => box(type, full('data', flags, Buffer.alloc(4), data));
  const ilst = box('ilst',
    ilstItem('\xa9nam', Buffer.from(t.title, 'utf8')),
    ilstItem('\xa9ART', Buffer.from(t.artist, 'utf8')),
    ilstItem('\xa9alb', Buffer.from(t.album, 'utf8')),
    ...(t.albumArtist ? [ilstItem('aART', Buffer.from(t.albumArtist, 'utf8'))] : []),
    ilstItem('trkn', Buffer.concat([be16(0), be16(t.track[0]), be16(t.track[1]), be16(0)]), 0),
    ...(t.picture ? [ilstItem('covr', t.picture, 13)] : []));   // 13: JPEG
  const udta = box('udta', full('meta', 0, full('hdlr', 0, Buffer.alloc(4), Buffer.from('mdir'), Buffer.from('appl'), Buffer.alloc(9)), ilst));
  const build = mdatOffset => {
    const stbl = box('stbl',
      full('stsd', 0, be32(1), mp4a),
      full('stts', 0, be32(1), be32(n), be32(1024)),
      full('stsc', 0, be32(1), be32(1), be32(n), be32(1)),
      full('stsz', 0, be32(silent.length), be32(n)),
      full('stco', 0, be32(1), be32(mdatOffset)));
    const minf = box('minf', full('smhd', 0, be32(0)), box('dinf', full('dref', 0, be32(1), full('url ', 1))), stbl);
    const mdia = box('mdia',
      full('mdhd', 0, be32(0), be32(0), be32(rate), be32(dur), be16(0x55c4), be16(0)),
      full('hdlr', 0, be32(0), Buffer.from('soun'), Buffer.alloc(12), Buffer.from('SoundHandler\0')),
      minf);
    const matrix = Buffer.concat([be32(0x10000), be32(0), be32(0), be32(0), be32(0x10000), be32(0), be32(0), be32(0), be32(0x40000000)]);
    const tkhd = full('tkhd', 7, be32(0), be32(0), be32(1), be32(0), be32(dur), Buffer.alloc(8), be16(0), be16(0), be16(0x100), be16(0), matrix, be32(0), be32(0));
    const mvhd = full('mvhd', 0, be32(0), be32(0), be32(rate), be32(dur), be32(0x10000), be16(0x100), Buffer.alloc(10), matrix, Buffer.alloc(24), be32(2));
    const ftyp = box('ftyp', Buffer.from('M4A '), be32(0), Buffer.from('M4A mp42isom\0\0\0\0'));
    return Buffer.concat([ftyp, box('moov', mvhd, box('trak', tkhd, mdia), udta)]);
  };
  const moov = build(build(0).length + 8); // chunk offset points just past the mdat header
  return Buffer.concat([moov, box('mdat', ...Array(n).fill(silent))]);
}

const out = process.argv[2];
const bi = process.argv.indexOf('--batch');
const li = process.argv.indexOf('--large');
let batch = BATCHES[bi > 0 ? process.argv[bi + 1] : '1'];

/* --varied names for album a and track i: 2,000 distinct artists and albums (20 x 25 x 4) of
 * generic words, without numbered look-alikes; titles end in the track's number. */
function variedNames(a, i) {
  const A = ['Amber', 'Quiet', 'Northern', 'Velvet', 'Golden', 'Hollow', 'Silver', 'Wild', 'Bright', 'Lonely',
    'Crimson', 'Electric', 'Gentle', 'Paper', 'Distant', 'Frozen', 'Hidden', 'Little', 'Midnight', 'Open'];
  const B = ['Harbor', 'Fields', 'Lights', 'Rivers', 'Echo', 'Garden', 'Signal', 'Avenue', 'Season', 'Mountain',
    'Window', 'Engine', 'Shore', 'Parade', 'Forest', 'Machine', 'Valley', 'Thunder', 'Island', 'Station', 'Kite',
    'Orchard', 'Lantern', 'Meadow', 'Circuit'];
  const C = ['Song', 'Waltz', 'Theme', 'Interlude', 'Dance', 'Lullaby', 'Anthem', 'Reprise', 'Prelude', 'March',
    'Ballad', 'Hymn', 'Overture', 'Serenade', 'Rhapsody'];
  const S = ['', ' Band', ' Trio', ' Collective'], V = ['', ' (Live)', ' (Deluxe)', ' Sessions'];
  const pick = (list, k) => list[k % list.length];
  const g = Math.floor(a / 500) % 4, r = a % 500;
  return {
    artist: `${pick(A, r)} ${pick(B, Math.floor(r / 20))}${S[g]}`,
    album: `${pick(B, r)} of ${pick(A, Math.floor(r / 25))}${V[g]}`,
    title: `${pick(C, i * 7 + a)} for ${pick(B, i * 5 + 1)}${i % 4 ? '' : ' and ' + pick(A, i)} ${i + 1}`,
  };
}
if (li > 0) {
  // N one-frame MP3s in 10-track albums, for memory and timing measurements
  const n = Number(process.argv[li + 1]);
  const fi = process.argv.indexOf('--from'), from = fi > 0 ? Number(process.argv[fi + 1]) / 10 : 0;
  const varied = process.argv.includes('--varied'), art = process.argv.includes('--art');
  batch = Array.from({ length: n }, (_, i) => {
    const a = Math.floor(i / 10) + from, t = (i % 10) + 1;
    let e;
    if (varied) {
      const v = variedNames(a, i);
      e = { file: `${v.artist}/${v.album}/${String(t).padStart(2, '0')} ${v.title}.mp3`, ...v, track: [t, 10], seconds: 0.03 };
    } else {
      const s = String(a + 1).padStart(4, '0');
      e = { file: `Sample Artist ${s}/Sample Album ${s}/${String(t).padStart(2, '0')} Sample Track ${t}.mp3`,
        title: `Sample Track ${t}`, artist: `Sample Artist ${s}`, album: `Sample Album ${s}`, track: [t, 10], seconds: 0.03 };
    }
    if (art && a % 2) e.picture = () => coverJpeg(`${e.artist} ${e.album}`);
    return e;
  });
  if (art) {
    // a cover.jpg in every even-numbered album, beside its first song
    for (let i = n - 1; i >= 0; i--) {
      const e = batch[i], a = Math.floor(i / 10) + from;
      if (a % 2 || i % 10) continue;
      batch.splice(i, 0, { file: `${path.posix.dirname(e.file)}/cover.jpg`, image: () => coverJpeg(`${e.artist} ${e.album}`) });
    }
  }
}
if (!out || !batch) { console.error('usage: node make-samples.mjs OUT_DIR [--batch 1|2|unicode|art | --large N [--from K] [--varied] [--art]]'); process.exit(2); }
const pictures = new Map();   // one encoding per folder: every song of an album carries the same picture
let files = 0;
for (const t of batch) {
  const p = path.join(out, ...t.file.split('/'));
  fs.mkdirSync(path.dirname(p), { recursive: true });
  let bytes;
  if (t.image) {
    bytes = t.image();
  } else {
    const dir = path.posix.dirname(t.file);
    if (t.picture && !pictures.has(dir)) pictures.set(dir, t.picture());
    const picture = t.picture ? pictures.get(dir) : undefined;
    bytes = t.file.endsWith('.mp3') ? mp3({ ...t, picture }) : m4a({ ...t, picture });
  }
  fs.writeFileSync(p, bytes);
  files++;
  if (li < 0) console.log(`${t.file} ${bytes.length} bytes`);
}
if (li > 0) console.log(`${files} files`);
