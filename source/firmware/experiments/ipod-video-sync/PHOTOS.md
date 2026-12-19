# Photos from a folder (experimental)

Copy JPEG photos into a `Photos` folder at the top of the iPod's drive with Finder or File
Explorer, eject, and they show in Apple's own Photos menu: the Photo Library, an album for each
folder, the grid and full screen (the slideshow asks for the same full-screen pictures; it is not
seen yet, see [Not done](#not-done)). No iTunes and no photo sync on the computer: the
same start-up sync that adds the songs in `Music` ([README](README.md)) decodes the photos on the
iPod and writes Apple's Photo Database and thumbnails, as iTunes would.

**Status: emulator only.** Build `da3dbee0…` (music, album art, sync report, playlists and photos;
see [Build](#tests-and-lab)) passes the suites below in the emulator and installs over the owner's
`82bcfc6a…` in place ([upgrading](../ipod-video-hardware/MACOS.md#8-upgrading-an-installed-build)),
rehearsed on copies only. Nothing of it has run on an iPod yet; see [Not done](#not-done).

## Using it

```
Photos/                    at the top of the drive, beside Music
  Beach day.jpg            in the Photo Library only
  Holidays 2025/           an album, "Holidays 2025"
    001.jpg
    Day 2/002.jpg          in "Holidays 2025" too (subfolders belong to their top-level album)
  Garden/...               another album
  Photo Database, Thumbs/  Apple's, written by the iPod: leave them alone
```

- **Albums** are the folders at the top of `Photos`, named as the folders are (accented Latin,
  Cyrillic and Japanese shown as Apple's fonts draw them). Photos at the top of `Photos` are in the
  Photo Library only. The Photo Library lists those first, then each album's; albums and photos
  are in name order as a person reads it (numbers as numbers, case and Latin accents ignored).
- **What shows:** JPEG files (`.jpg`, `.jpeg`, `.jpe`) in baseline coding, greyscale or colour, up
  to 12 MB and 32,767 pixels a side: what phones, cameras and "Export as JPEG" make. Each is turned
  upright by its EXIF orientation, fitted to the screen without cropping, and dated by its EXIF
  date taken, else by the file's time.
- **Left out and reported:** HEIC, HEIF and AVIF; PNG; progressive JPEG; other images (GIF, TIFF,
  BMP, WebP, RAW, PSD, JPEG 2000 and XL, CMYK or arithmetic-coded JPEG); JPEGs over 12 MB; damaged
  ones or copies cut short (no end of image); photos past 10,000. Anything else (videos, `._`
  files, text) is ignored. [`copy-photos.mjs`](#copying-photos-copy-photosmjs) converts what the
  iPod cannot show.
- **Changes:** a new photo is added; one replaced under the same name (another size or time) is
  made again; one moved or renamed keeps its thumbnails; a deleted one leaves the library. Nothing
  is read again when nothing changed. Deleting every photo removes the sync's thumbnail files, and
  the database too unless iTunes put photos in it.
- **When:** as for music: after every disk-mode session, and at a start when the drive may have
  changed (and every eighth start). The photo step runs after the music sync and album art.
- **Progress:** an import that takes longer than 1.5 s shows "Adding Photos", a bar, *n of m*,
  the time left once two photos have been decoded ("Less than a minute left", "About 3 minutes
  left") and "Slide Hold to finish later".
- **Hold:** switching Hold on during an import stops it after the current photo, keeps the ones
  done (they show at once) and leaves the rest for the next start with Hold off (or the next
  disk-mode session). With Hold on from the start, nothing is decoded; moved and deleted photos
  are still applied.
- **Notice and report:** when photos were left out, left for later, or the library could not be
  updated, a notice shows for 4 s ("Photo Sync", or "GaryOS Sync" with the music's lines), such as
  "6 photos not added" and "3 photos left for later", then "See GaryOS Sync Report".
  `GaryOS Sync Report.txt` gets a Photos section:

```
Photos
------
Result: Photo Library updated.
Photos (JPEG files) in the Photos folder: 30
Changes: 26 added, 0 updated, 0 moved or renamed, 0 removed
In the Photo Library: 26 photos in 8 albums

Not added to the Photo Library:
- 1 HEIC photo (iPhone's High Efficiency format).
- 1 progressive JPEG: the iPod reads baseline JPEG only.
- 2 photos could not be read (damaged, or a copy cut short).
  The iPod shows baseline JPEG photos only. Export them as JPEG (Photos: File >
  Export; Finder: Quick Actions > Convert Image), or run copy-photos.mjs from the
  ipod-things repository, which converts and shrinks photos for the iPod.
  They are:
    Odd/Phone photo.HEIC (HEIC)
    ...
```

  (up to five files by path; the music part of a report without photos is as before).
- **iTunes's photos** in the same database (an iPod synced with iTunes before) are kept with their
  albums and thumbnails, byte for byte. Running iTunes's photo sync afterwards is not tried.
- **Time:** the iPod decodes a 12-megapixel phone photo in about 3 to 5 s in the emulator, and
  one of 1,024 pixels in about 1 s (see [Speed](#speed)); the iPod itself is not measured. For
  hundreds of large photos, copy them with `copy-photos.mjs`, which shrinks them first.

## Copying photos: `copy-photos.mjs`

Copies a folder of photos into `Photos` as files the iPod shows, from macOS, Windows or Linux,
with Node.js:

```sh
node copy-photos.mjs ~/Pictures/Export /Volumes/IPOD/Photos --dry-run
node copy-photos.mjs ~/Pictures/Export /Volumes/IPOD/Photos
node copy-photos.mjs D:\Pictures E:\Photos [--force] [--max-side N] [--keep-size]
```

- The folder layout is kept, so its top-level folders become albums.
- A baseline JPEG of at most `--max-side` pixels a side (1,024 by default) is copied byte for byte,
  with its date and EXIF orientation (the iPod turns it).
- Anything else (HEIC, AVIF, PNG, GIF, TIFF, BMP, WebP, progressive or CMYK JPEG, a larger JPEG)
  becomes an upright baseline JPEG in sRGB of at most that size, quality 80, with `sips` on macOS
  and ImageMagick elsewhere. `--keep-size` keeps every size (within 12 MB and 32,767 pixels).
- Names are made FAT32-safe; Apple's names at the top of `Photos` (`Photo Database`, `Thumbs`,
  `Full Resolution`) get a `_` in front. Files are written under a temporary name and renamed;
  reruns copy only new or changed photos; `--dry-run` writes nothing. It refuses a destination not
  named `Photos` and never deletes anything on the iPod but its own temporary files.
- Tests: `node --test copy-photos.test.mjs` (synthetic images; on macOS also the real `sips`).

## How

**What Apple's 1.3 needs** (this experiment's disassembly of package 13; `fw13.h`):

- `Photos\Photo Database` at the top of the drive, which the library loader (`0xb4a64`) loads at
  `0xb4b38` with `0xa2458`, before the ArtworkDB and before the iTunesDB parse where the sync's hook
  runs. Its path is from the root of the drive (the open fails with -43 under `iPod_Control`), as
  libgpod puts it at the mount point. `0xa2458` first unloads the library it holds (`0x91208`),
  then parses with the ArtworkDB's parser (`0xafd5c`), so loading it again is safe.
- iTunes's layout (libgpod's `db-artwork-writer.c`): `mhfd` with three sets: images (`mhii`, each
  with an `mhod` type 2 holding an `mhni` per format: the format, offset and size of its pixels in
  `Photos\Thumbs\F<format>_<n>.ithmb`, its padding and size, and the file's name in UTF-16),
  albums (`mhba`: the Photo Library, type 1, with every image, then albums, type 2, named in UTF-8)
  and files (`mhif`, one per format).
- The formats the Photos screens ask for (`0x1be63c`): 1036 (50 × 41, the grid), 1015 (130 × 88)
  and 1024 (320 × 240, full screen and the slideshow), RGB565 little-endian; 1019 (720 × 480) is TV
  out. Each thumbnail is the whole format with the picture fitted and centred on black, its
  padding in the `mhni` (libgpod's layout).

Stock 1.3 shows a database written this way (by `photo-db.mjs`'s reference writer, then by the
iPod's own) in the emulator, albums with names beyond ASCII included, and accepts records with
bytes after Apple's headers, which the sync uses for its own fields.

**On the iPod** (`vphoto.c`, run by `vsync.c` after the music sync and album art, with the music
sync's scratch). No further word of Apple's code changes: still the six of the [README](README.md#how).

- **Listing.** Every folder and entry under `Photos`, but Apple's own (`Photo Database*`, `Thumbs`,
  `Full Resolution`) and names starting with `.`, goes into a 64-bit fingerprint. When it and the
  database are those of the last run (`iPod_Control\iTunes\PhotoFolderSync.check`, kept with the
  music's start check), nothing more is read. The folder cache the music sync uses for Apple's path
  resolver (`vs_dc`) is on for the listing only, which writes nothing.
- **Matching.** Each image of ours carries its photo's key (a hash of its path), its signature
  (name, size and time), its slot and its orientation in 0x20 bytes after Apple's `0x98`-byte
  `mhii` header. Same key and signature: kept as it is. Same key, other signature: made again. A
  new key with the signature of a photo that is gone: moved, thumbnails kept. iTunes's images and
  albums (any record without our fields) are copied byte for byte.
- **Decoding.** foldersync's `rbjpeg.c` (as for album art) decodes the JPEG scaled near 320 × 240,
  turned by its EXIF orientation, through foldersync's blue-noise dither (`dither565.c`) into the
  1024 block; the 1015 and 1036 blocks are averages of it. A JPEG is read whole into the scratch.
- **Slots.** The thumbnails go into the sync's own files, `Photos\Thumbs\F1024_50.ithmb`,
  `F1015_50`, `F1036_50` (iTunes numbers its files from 1; the next file of a format starts at
  256,000,000 bytes), never into a slot the database in place uses, so a photo that shows is never
  overwritten while it shows.
- **Writing.** `Photo Database.new` is written, read back and checked as Apple's parser reads it,
  and renamed into place (`Photo Database` to `.old`, `.new` to `Photo Database`, `.old` removed),
  every 25 photos or 60 s and at the end: a run cut short keeps what it did. A replace cut short is
  finished at the next start before anything else, and an `.old` alone is put back.
- **Reload.** When the database changed, the hook has Apple load it again (`0xa2458`), as it does
  the ArtworkDB: the loader read the old one just before.
- **Hold:** `GPIOA_INPUT_VAL` (`0x6000d030`) bit 5, low while Hold is on (Rockbox's
  `button-clickwheel.c`; the emulator models the same bit).

**Code and RAM.** The payload grows by 43,568 bytes (206,176 in all) and its zeroed `.bss` by
10,552 bytes (34,016), in the same appended area at `0x736800` as the rest of the sync. The photo
code is its own files (`vphoto.c`, `vphoto.h`; host side `host/host_photo.c`, `photo.test.mjs`,
`make-photos.mjs`, `photo-db.mjs`, `copy-photos.mjs`) plus the photo step's calls in `vsync.c`,
two firmware entries in `fw13.h` (`fw_photo_load`, the Hold bit), its section of the report and
notice (`vsync_report.h`), the progress screen (`vsync_screen.h`) and one more source in
`build.mjs`. Other GaryOS work that uses the area at `0x736800` combines with it by merging
sources and building again, never by copying bytes between built images.

## Memory

- **Scratch:** the photo step borrows the music sync's scratch (up to 16 MiB of Apple's heap) and
  frees it before Apple loads its libraries. Peak use: 0.33 MB to list 1,000 photos and 1.97 MB for
  5,000; 0.67 MB for the 26-photo suite; while a photo is decoded, its file's size plus about
  0.6 MB (6.8 MB for a 6.2 MB 12-megapixel JPEG), hence the 12 MB limit.
- **Resident:** 10,464 bytes of `.bss` for the photo step.
- **Apple's photo library**, once loaded, takes about 215 bytes of its heap a photo plus about
  50 KB: 221 KB at 1,000 photos, 1.08 MB at 5,000, from the 21.0 MB free at the hook.
- **Stack:** the photo step's largest frames are 352 bytes (`vp_commit`), 344 (`vp_sync`) and 304
  (`vp_db_read`); the decoder's are album art's (`store_row_jpeg`, 640).

## Speed

Emulator time (synthetic NOR `MA002`, 32 MB); an iPod adds the drive's read time and runs at its
own speed, so these are a guide, not a measurement.

**One photo**, decoded into its three thumbnails (synthetic pictures with fine detail, so that the
files are as large as a phone's):

| Photo | File | Decode |
|---|---|---|
| 4032 × 3024 (12 MP), quality 90 | 6.2 MB | 5.30 s |
| 4032 × 3024, quality 80 | 4.7 MB | 4.38 s |
| 4032 × 3024, quality 60 | 2.9 MB | 3.13 s |
| 4032 × 3024, smooth gradient | 0.29 MB | 1.34 s |
| 1600 × 1200 | 0.74 MB | 1.17 s |
| 1024 × 768 (`copy-photos.mjs`'s default size) | 0.43 MB | 1.17 s |
| 640 × 480 to 2000 × 500, smooth (the 26-photo suite) | 2 to 32 KB | 386 ms on average, 648 ms at most |

**Libraries** (prepared on the computer by the host build, as the iPod writes them; 320 × 240
photos in albums of ten):

| | 1,000 photos, 100 albums | 5,000 photos, 500 albums |
|---|---|---|
| Photo Database / thumbnails | 825 KB / 172 MB | 4.12 MB / 861 MB |
| Listing `Photos` | 0.31 s | 1.80 s |
| A run that lists, reads the database and finds nothing to do | 0.54 s | 3.02 s |
| A start whose listing is unchanged (after a disk-mode session, say) | 0.34 s | 2.00 s |
| A start with nothing moved on the drive | 9.6 ms | 30 ms |
| Apple's load of the Photo Database, every start | about 0.10 s | about 0.53 s |
| First menu on screen, at a start with nothing moved | 3.44 s | 3.95 s |

## Emulator results

siggifly/ipod-emulator with a synthetic NOR, build `da3dbee0…` (the suites also ran on the build
before the listing cache, with the same results):

| Run | Drive | Result |
|---|---|---|
| 1 | 36 files: 26 JPEGs in 7 albums and at the top, odd files (HEIC, PNG, progressive, four-colour, cut short, empty, `._`, text, iTunes's `Full Resolution`) | 26 added in 10.3 s, two commits; 6 left out with the right reasons, the rest ignored; notice and report; every thumbnail's corner markers where they belong |
| 2 | the same, a tour | Photos menu with the albums in order (`Été à la plage`, `Фотографии`, `写真` drawn by Apple's fonts), the Photo Library grid (dated "Dec 2025" from the files), full screen, Next |
| 3 | 2 added, 1 replaced, 4 moved (a folder renamed, a photo to another album), 1 deleted | 20 kept, 3 decoded, in 1.44 s; database valid |
| 4 | EXIF orientations 1 to 8 (and a big-endian 6) | all upright in the grid and full screen |
| 5 | 10 photos of 1600 × 1200, Hold switched on at 5 s | 7 added, 3 left for later; the notice says so |
| 6 | the same drive, Hold off | the 3 added; nothing pending |
| 1 | an iTunes-style library (4 photos, album "From iTunes") plus `Photos` | iTunes's 4 kept byte for byte (thumbnails unchanged); its album and ours shown |
| 1 | `Photo Database.new` and `.old`, no `Photo Database` | replace finished, then loaded and shown |
| 1 | music (10 songs, 6 covers, a FLAC file) and 7 photos | songs, art and photos; one report; notice "GaryOS Sync" with both |
| 1 | music only, no `Photos` (against the build before photos, `11cbde3f…`) | the same six screens, notice "Music Sync" and report byte for byte; the photo step did nothing |
| 1–2 | the upgrade: a 4 GiB drive made from the owner's head with `82bcfc6a…` and synced music, then the in-place plan to this build, photos copied | About `1.3 GaryOS`, Songs 13, Photos 17; album art made for the existing songs; grid and full screen |

The slideshow could not be checked: the emulator does not run the Broadcom video processor's
compositing, and stock 1.3 shows black there too. It asks for format 1024, as full screen does.

Every row was run again on the combined test build (`--ui all --flac`, [COMBINED.md](COMBINED.md)).
Every count, thumbnail and screen of the photo step came out the same, and the photo step's times
were within 0.3 %. With `--flac`, the music row's dummy FLAC file is reported as unreadable instead
of "not added".

## Tests and lab

```sh
exp=source/firmware/experiments/ipod-video-sync
node --test "$exp/photo.test.mjs" "$exp/copy-photos.test.mjs"
clang -std=gnu11 -O2 "$exp/host/host_photo.c" "$exp/vphoto.c" "$exp/foldersync/rbjpeg.c" "$exp/foldersync/dither565.c" -o host-photo
node "$exp/make-photos.mjs" drive/Photos --batch basic
./host-photo drive
```

- `photo.test.mjs` (7 tests) runs the host build of `vphoto.c` on drives of synthetic photos and
  reads the result with `photo-db.mjs`: albums and order, thumbnails fitted and upright, nothing
  rewritten when nothing changed, the changes above, Hold, iTunes's photos kept, a replace cut
  short, memory limits. `vsync_util.test.c` checks the report, notice and progress screen.
- `make-photos.mjs` makes the synthetic photos (gradients, rings and shapes, four coloured corner
  markers and an arrow pointing up, EXIF orientations, odd files); `photo-db.mjs` reads and checks a
  Photo Database and writes iTunes-style ones.
- `host-photo` takes `--mem`, `--check FILE`, `--hold` and `--hold-after N`; with
  `HOST_FAT_TIMES=1` it reads file times as the iPod reads a FAT drive written by a computer (local
  time, even seconds), to prepare large lab drives.

## Not done

- **Hardware:** nothing of this has run on an iPod: the decode time, the slideshow on the screen,
  the Hold switch, Apple's load time and a large library on the real drive.
- TV out: format 1019 is not written, so a slideshow on a TV has no pictures of ours.
- HEIC, PNG and progressive JPEG are not decoded on the iPod (`copy-photos.mjs` converts them).
  No full-resolution copies are kept for disk mode, as iTunes's option does: the photos stay in
  `Photos`.
- iTunes's photo sync after this one, and more than 10,000 photos.
- A 5.5G's 2048-byte drive, not run with photos.
- Dates from file times are as the iPod reads FAT times (the computer's local time).
