# iPod Video music folder sync (experimental)

Copy album folders into `Music` on the iPod's drive with File Explorer or Finder, eject, and the
songs show in the stock Music menus, with their album art. No iTunes, no app on the computer, and
no RevisionOS core, extension loader or `/Revision` folder: a small, guarded change to Apple's
firmware 1.3 for the iPod Video (5th generation, package 13) runs foldersync's `libsync` before
Apple loads the music database. Photos copied into a `Photos` folder show in the stock Photos menu
the same way ([PHOTOS.md](PHOTOS.md)).

**Status: running on one iPod, without album art.** The build `82bcfc6a…` (commit `fa47102`, no
album art) has been on the owner's 5G since 2026-12-18, installed with the
[hardware toolkit](../ipod-video-hardware/MACOS.md): About shows `1.3 GaryOS`, the first start
seeded the database, three generic tracks copied into `Music` were listed after ejecting, and an MP3
played. This folder now builds GaryOS with album art, a [sync report](#sync-report),
[`.m3u` playlists](#playlists) and [photos from a folder](PHOTOS.md) (`da3dbee0…`; `11cbde3f…`
without photos), tested in the emulator only; it installs over the running build in place
([upgrading](../ipod-video-hardware/MACOS.md#8-upgrading-an-installed-build)). With
`--ui all --flac` it is the combined test build: the iPod classic's split main menu, Cover Flow,
2048 and native FLAC too ([COMBINED.md](COMBINED.md),
[checklist](../ipod-video-hardware/COMBINED-CHECKLIST.md)).
[`copy-music.mjs`](#copying-a-library-copy-musicmjs) copies a library into `Music` as files the
iPod plays, FLAC converted to Apple Lossless, and [`copy-photos.mjs`](PHOTOS.md#copying-photos-copy-photosmjs)
photos into `Photos` as JPEGs it shows. With `--ui all` the build adds the iPod classic's split main
menu and Cover Flow ([`../ipod-video-ui/README.md`](../ipod-video-ui/README.md)), and 2048
([`../ipod-video-games/README.md`](../ipod-video-games/README.md)), also tested in the emulator only.
The separate [Video FLAC experiment](../ipod-video-flac/README.md) streams CD-quality FLAC
through Apple's Music player to bit-exact raw DMA/FIFO output in the emulator. Physical sound
remains unproven. Native playback and indexing are available only in the experimental
`build.mjs --flac` configuration; the default build below still excludes FLAC.
Install a build on any device only with the backup, plan approval and recovery steps in
[`../ipod-video-hardware/HANDOFF.md`](../ipod-video-hardware/HANDOFF.md). Apple's firmware bytes are
never in this repository; the recipe patches a firmware image you supply, into a folder outside the
Git worktree.

## What it does

When the music library loads (see [When it runs](#when-it-runs)):

- Finds MP3, AAC and Apple Lossless (`.m4a`, `.m4b`, `.mp4`) files anywhere under `Music`
  (folders nested up to 32 deep; WAV tested in the emulator, AIFF untested) and reads title, artist, album,
  album artist, track and disc number, genre, year, composer and duration from their tags
  (foldersync's `audio_tags.h`).
- Adds new files, rereads changed ones (size or time), drops deleted ones and keeps unchanged
  entries byte for byte, with their ids. Nothing is written when nothing changed. (libsync also
  merges Apple's `Play Counts` file as on the Classic; not tested on the Video.)
- Keeps every track iTunes put in `iPod_Control\Music` exactly as it was.
- Shows each album folder's cover in Now Playing and full size: a `cover.jpg` (or `folder`,
  `front`, `albumart`, `album`) in the folder, else the picture in its first song's tags, else
  another `.jpg` there, decoded and scaled on the iPod. Only new and changed albums are read, and
  iTunes's art is kept. See [Album art](#album-art).
- Writes `iTunesDB.new`, checks it, moves the old database to `iTunesDB.old`, then renames the new
  one into place. A replace cut short (`.new` and `.old`, no `iTunesDB`) is finished at the next
  load before anything else, and an `.old` alone is put back. Audio files are never changed,
  moved or deleted.
- On a drive iTunes never synced (no `iTunesDB`, `.new` or `.old`) and with a `Music` folder,
  writes an empty database first (`vsync_seed.h`), under a temporary name renamed into place.
- By default, leaves out FLAC (unmodified Apple's 1.3 cannot play it; convert it with
  [`copy-music.mjs`](#copying-a-library-copy-musicmjs)) and the Classic-only `TV Shows` folder. Keeps
  libsync's state in `iPod_Control\iTunes\MusicFolderSync.state`.
- Makes a playlist of each `.m3u` or `.m3u8` file in a `Playlists` folder at the top of the drive
  (see [Playlists](#playlists)).
- Adds the JPEG photos in a `Photos` folder at the top of the drive to Apple's Photo Library, each
  folder there an album (see [Photos](#photos)).
- Writes `GaryOS Sync Report.txt` at the top of the drive after a sync that found changes or a
  problem, and says so on screen for 4 s when songs were left out (FLAC, formats the iPod cannot
  play, files it could not read) or the library could not be updated (see [Sync report](#sync-report)).
- Shows "Updating Library" with progress while a sync takes longer than 1.5 s.
- Updates libraries of about 20,000 tracks in the 32 MB iPod's memory (the database stays on the
  drive; see [Memory and stack](#memory-and-stack)).
- Shows `1.3 GaryOS` as the version in Settings > About, so an installed build can be told apart
  at a glance; a restored iPod shows `1.3` again.

## When it runs

- **After disk mode, always.** The loader's reload after USB (`blne 0xb4a64` at `0x1ed2d0`) goes
  through `vs_usb_hook`, which marks the next load as following a disk-mode session.
- **At start, only when something may have changed.** The FAT volume's next-free-cluster hints
  (read from FSInfo at mount, kept by every allocation) and the database's size and time are
  compared with what the last run saw, kept in `iPod_Control\iTunes\MusicFolderSync.check`
  (48 bytes, rewritten in place so that keeping it moves nothing). A file the iPod writes moves a
  hint, and so do most a computer writes; macOS's FAT driver, though, does not keep FSInfo's
  next-free hint (in the emulator lab, files copied in from a Mac, 2 MB among them, left it as it
  was), so a drive changed in a card reader from a Mac may wait for the eighth start below. Over
  USB this does not matter: the sync after disk mode always runs. If nothing moved and the album
  art is up to date, the start costs a few milliseconds.
  Apple's 1.3 does not keep the free-cluster count (it reads 0 and writes 0 to FSInfo), so the
  hints are the signal.
- **Every eighth start lists `Music` anyway**, for changes that allocate nothing: a rename or a
  delete made in a card reader. Until then (or the next disk-mode session, or the next file
  written anywhere), such a change is not seen.
- **When it runs, the listing comes first.** Every folder and entry under `Music` (name, size,
  time; the FLAC files the sync leaves out too) and in `Playlists` goes into a 64-bit fingerprint;
  if it and the database are those of the last run, nothing more is read.

## Progress screen

A sync that takes longer than 1.5 s draws "Updating Library" over the boot screen, at most four
times a second: "Checking for new music" with the number of folders listed, "Adding songs" with
a bar and *n of m* while tags are read, "Saving library" with a bar while the database is
written, and "Adding artwork" with a bar and *n of m* while covers are read. The screen it found is
put back at the end. It uses the firmware's own display server
(Apple's bind `0x164878`, update `0x16492c` and flush `0x1650f8` on layer 0, as its full update
`0x169718` does) and this experiment's 5 × 9 font (`vsync_screen.h`). Nothing is drawn while
the display is still presenting an earlier frame, or before the firmware has set up its display.

**Why its own font.** The sync runs inside Apple's library loader while the boot screen is up,
before any of Apple's menus exist. Apple draws text through its views: a label lays out and draws
the text its provider gives it (the marker experiment changes the About screen's version text that
way), and there is no view on screen at this point. Drawing into the framebuffer with a small
font of its own needs only the three display-server calls above, and the drawing is tested on the
host (`vsync_util.test.c`). Matching the iPod's font later looks feasible: find Apple's lower-level
text renderer and show that it works this early in boot, or read Apple's font from the firmware's
resources at run time and draw its glyphs. Neither is mapped yet, and Apple's glyphs cannot be
copied into this repository.

## Names beyond ASCII

Folder and file names are read as the drive keeps them (UTF-8 from Apple's FAT layer) and given to
Apple's player whole; titles, artists and albums come from the tags. In the emulator, songs in
folders and files named in accented Latin, Cyrillic and Japanese sync, show in the menus and Now
Playing as Apple's fonts draw them, and play when selected.

## Sync report

After a sync that reached `Music` and found changes or a problem, the iPod writes
`GaryOS Sync Report.txt` at the top of its drive, where a computer shows it beside `Music`. In
plain text (CRLF lines), it gives:

- whether the library was updated, and, when it could not be, why in words: a `Music` folder that
  looks empty (libsync keeps the songs rather than drop them all), too many files, a path too long,
  not enough memory, a database problem, else libsync's own message;
- the songs in `Music` and in the library, what was added, updated, removed and moved, the album
  art (covers made, covers that could not be read, albums without one) and the playlists;
- what was not added and why: FLAC files, with how to convert them; other audio the iPod cannot
  play (Ogg, Opus, WMA, APE and the like, by extension); files it could not read, the first five by
  path.

It is written before the check file is saved, so writing it never makes the next start sync, and
the same text is not written again. A start that changes nothing leaves the last report as it was;
after a failed sync the sync tries again at the next disk-mode session.

When songs were left out or the library could not be updated, the iPod also shows a notice for
4 s, drawn as the progress screen is, then the screen it found: "Music Sync", up to three lines such
as "12 FLAC files not added", "2 files could not be read" or "Library not updated" with a short
reason, and "See GaryOS Sync Report". A sync that left nothing out shows none. The FLAC files the
sync leaves out are in the listing's fingerprint, so copying only FLAC files still makes a sync and
a notice. `vsync_report.h` builds the text and the notice's lines; both are tested on the host
(`vsync_util.test.c`, `VSYNC_REPORT_TXT=out.txt` and `VSYNC_NOTICE_PPM=out.ppm` write a look at
them).

## Playlists

Each `.m3u` or `.m3u8` file in a `Playlists` folder at the top of the drive becomes a playlist in
Music > Playlists, named after the file (or its `#PLAYLIST:` line), with its songs in the file's
order. This is libsync's playlist support, as on the Classic:

- A line is a path under `Music` (`Artist/Album/01 Song.mp3`) or from the top of the drive
  (`/Music/Artist/...`, also with `\` and a `/<HDD0>` prefix); other `#` lines, blank lines, a byte
  order mark and CRLF are fine. A line whose file is not in the library is left out.
- At most 64 playlists, 4,096 songs a playlist and 256 KB a file (libsync's limits).
- The sync's playlists carry ids of its own: one whose file changed is written again, one whose file
  is gone is dropped, and iTunes's playlists and On-The-Go are kept.
- The `Playlists` folder is in the listing's fingerprint, so a changed playlist alone makes a sync.

The streaming update writes them as `ls_sync()` does, with one difference: libsync keeps every
track's location key to match the lines against, where `vstream.c` keeps a 64-bit hash of it
(8 bytes a track) read from the database and the spill file. `stream.test.mjs` checks the result
against `ls_sync()`'s byte for byte: three playlists (relative, absolute, backslash and `/<HDD0>`
lines, a missing file, a repeat, an iTunes track, a `#PLAYLIST:` name, an empty one) in 3 MB of
scratch, then unchanged, touched, renamed and removed.

## Copying a library: `copy-music.mjs`

Copies a library (a NAS share, a drive) into `Music` as files the iPod Video plays, from macOS,
Windows or Linux, with Node.js only:

```sh
node copy-music.mjs /Volumes/NAS/Music /Volumes/IPOD/Music --dry-run
node copy-music.mjs /Volumes/NAS/Music /Volumes/IPOD/Music
node copy-music.mjs \\nas\music E:\Music [--force] [--encoder auto|afconvert|ffmpeg]
```

- MP3, AAC, WAV, AIFF and Apple Lossless up to 16-bit, 48 kHz and stereo are copied byte for byte,
  with the source's date and without extended attributes (no `._` files).
- FLAC becomes Apple Lossless `.m4a` with its tags and front cover. FLAC and Apple Lossless above
  16-bit or 48 kHz become 16-bit at 44.1 kHz (from 88.2 and 176.4 kHz) or 48 kHz (from 96 and
  192 kHz), dithered; more than two channels are mixed to stereo. It encodes with `afconvert` on
  macOS and `ffmpeg` elsewhere (the `ffmpeg` path is checked as command lines only).
- Covers named `cover`, `folder`, `front`, `albumart` or `album` are copied; on macOS, `sips` turns
  PNG and progressive JPEG covers (which `vart.c` cannot decode) into baseline JPEG. Ogg, Opus, WMA
  and protected files are left out, with the reason in the summary.
- Names are made FAT32-safe and fit the 255-byte paths the firmware opens. Every file is written
  under a temporary name and renamed into place. Reruns copy only new or changed files (`--force`
  redoes all); `--dry-run` writes nothing. It refuses a destination not named `Music`, or inside
  `iPod_Control`, and never deletes anything on the iPod but its own leftover temporary files.
- Tests: `node --test copy-music.test.mjs` (synthetic FLAC, MP4, JPEG and PNG; on macOS also the
  real `afconvert` and `sips`).

## Photos

JPEG photos copied into a `Photos` folder at the top of the drive show in Apple's Photos menu,
grid and full screen after ejecting (the slideshow, which uses the same pictures, is not seen yet),
each folder at the top of `Photos` an album. The
iPod decodes them (baseline JPEG; EXIF orientation and date) into Apple's Photo Database and
thumbnails, which 1.3 keeps in that same folder, after the music sync and album art; only new and
changed photos are read, Hold stops a long import and leaves the rest for later, and the report and
notice say what was left out (HEIC, PNG, progressive JPEG...). `copy-photos.mjs` converts and
shrinks photos for it. Details, sizes and emulator results: [PHOTOS.md](PHOTOS.md).

## How

| Address | Apple's word | Change |
|---|---|---|
| `0x0b4bd4` | `bl 0xaf930`, the loader's iTunesDB parse | `bl vs_parse_hook`: sync, then the parse with the same registers and stack |
| `0x117aa0` | `bl 0x119fbc`, the track location setter (its only caller) | `bl vs_loc_db_hook` |
| `0x0b78b8` | `push {r4, r5, r6, lr}`, first word of the path builder | `b vs_loc_path_hook`, a full replacement |
| `0x27a2b0` | `push {r4-r7, lr}`, first word of the FAT path resolver | `b vs_resolve_hook`: during a sync, start at the deepest folder the sync knows; otherwise Apple's resolver |
| `0x1ed2d0` | `blne 0xb4a64`, the loader after disk mode | `blne vs_usb_hook`: note the disk-mode session, then the loader |
| `0x1e8a94` | `bl 0x9ee70`, the About screen's version text (its only caller) | `bl vs_version_hook`: Apple's text, then exactly `1.3` becomes `1.3 GaryOS` (the marker experiment's M1a) |

`build.mjs` checks the image hash and each word before changing anything, and asserts that only
these six words of Apple's image change. The payload (206,176 bytes, then 34,016 bytes of zeroed
`.bss`; 162,608 and 23,464 without photos, 99,216 and 15,976 without album art) goes at
`0x736800`, the extended area iPod5.5Firm uses on real iPods (RAM Apple's code does not use, up to
`0x7F8000`, below the 8 MB limit of the reset code); the firmware partition grows, as with
iPod5.5Firm's extended patches.

The loader `0xb4a64` runs at start (from `0xa23fc`) and after USB (`blne` at `0x1ed2d0`); both
reach the parse at `0xb4bd4` after the volume is mounted. Emulator trace: the boot load parses at
about 21.7 M instructions.

**Why the location hooks.** Apple's 1.3 keeps a track's location in a 36-byte field (track
`+0xb8`, flag `+0xdc`): the setter `0x119fbc` skips the first 20 characters of every location
(`:iPod_Control:Music:`), converts at most 35 more, and the path builder `0xb78b8` puts
`iPod_Control\Music\` back in front. A track in `Music` therefore opens the wrong file. Emulator
trace with stock 1.3 and a database written by `host-sync`: selecting
`:Music:Example Band:Example Album:01 Example Track.mp3` opened
`iPod_Control\Music\Example Album\01 Example Track.mp3` and Now Playing stalled. With the hooks,
locations that do not fit are kept whole in records (`'FLPT'`, the scheme foldersync's
`path_hooks.c` uses on the Classic, whose field is the same 8 bytes further on) and the same
selection opens `Music\Example Band\Example Album\01 Example Track.mp3` and plays. iTunes
locations still fit the field and take Apple's path unchanged. The setter is also given the UTF-8
length: Apple passes the UTF-16 unit count, short by one or two bytes per non-ASCII character (as
on the Classic). The records live in 16 KB pools, the folder part kept once per run of tracks in
the same folder, so a track costs about its file name plus 8 bytes for as long as its library is
in use.

**Why the resolver hook.** Apple's FAT layer resolves every path from the root, listing each
folder on the way, so the sync's thousands of opens in a 1,000-folder tree spent half of a
no-change boot in Apple's buffer-cache search (`0x278aac`). While a sync runs, the first cluster of
every folder it lists is remembered (`vs_dc`, path to cluster); folders are listed from their
cluster, and the resolver starts a path at the deepest remembered folder above its last name, so
Apple's code returns the same cursor it would have. Outside a sync the hook runs Apple's resolver
unchanged; the cache is gone when the sync ends.

**Streaming update.** `vstream.c` is libsync's `ls_sync()` step for step with the database left on
the drive: a first pass keeps per track only what the decisions need, new and changed tracks are
built by libsync's own `make_track()` and written to `iPod_Control\iTunes\iTunesDB.spill`, and a
second pass writes the new database from the old one and the spill file. `host/host_stream.c`
and `stream.test.mjs` check that it writes the same bytes as `ls_sync()`. It refuses what the Video
sync never has (full mode, signed databases, TV episodes), leaving the database as it is; `.m3u`
playlists it writes (see [Playlists](#playlists)).

**Firmware calls** (`fw13.h`): the C file layer (open, read, write, seek, close, delete, create)
and heap from iPod5.5Firm's research; the volume (lock, get, rename slot `+0x64`, mkdir `+0x58`),
the FAT find calls (same record layout as the Classic's), the FAT internals behind the resolver,
the path builder and the display server from this experiment's disassembly and traces. Apple's
`file_open_rw` only opens existing files, so a new file is created the way Apple's `0xe468c`
does: delete, create (mode 2), close, open.

**Database format.** Apple's 1.3 reads the databases libsync writes for the Classic: header
version `0x19`, `0x270`-byte track headers, sections 1 to 4 (the album list is ignored), unsigned
(zero hash58, as iTunes writes them for this iPod). Proven in the emulator with databases written
by `host-sync` and by the iPod itself.

## Album art

**What 1.3 needs** (this experiment's disassembly of package 13; `fw13.h`):

- `iPod_Control\Artwork\ArtworkDB`, which the loader loads with `0xa1ff0` (called at `0xb4b70`,
  before the iTunesDB parse). Its parser (`0xafd5c`) wants the `mhfd` header's length to be the
  file's size and its word at `+0xc` to be 0, and reads the images (`mhsd` type 1) and albums
  (type 2).
- An image (`mhii`) per song, naming the song by its dbid (`mhii + 0x14`, 64 bits). In it, a
  thumbnail (`mhod` type 2 holding an `mhni`) per cover format: the format, the offset and size of
  its pixels in an `.ithmb` file in the same folder, height and width, and the file's name
  (`mhod` type 3, UTF-16, such as `:F1028_50.ithmb`).
- Two formats (table at `0x1be630`): 1028, 100 × 100, shown in Now Playing, and 1029, 200 × 200,
  the full-size view (Select twice in Now Playing). Both RGB565, little-endian, rows top down.
- Has-artwork on the song (`mhit + 0xa4` = 1): the track parser (`0xd7888`) turns it into bit 6
  of the track's flags (`+0x1c`), which every art lookup checks (`0x21bf84`). Song and image are
  linked by the dbid alone; 1.3 reads neither `mhit + 0x7c` (artwork count) nor `mhit + 0x160`
  (the image id later iPods use).

This was proven first with an ArtworkDB and thumbnails written on the PC for a `host-sync`
library: stock 1.3 and this build show them in Now Playing and full size; without has-artwork no
art shows, and has-artwork without an ArtworkDB shows none and does no harm.

**On the iPod** (`vart.c`), after the songs, with the music sync's scratch freed. No further word
of Apple's code changes:

- While libsync lists `Music`, each folder with songs is noted with its possible covers. Its
  cover is the first of: an image named `cover`, `folder`, `front`, `albumart` or `album` (`.jpg`
  or `.jpeg`, any case); the picture in its first song's tags (ID3v2 `APIC`, `PIC` in v2.2, the
  front cover first; MP4 `covr`); another `.jpg` in the folder, not one whose name has the word
  back, rear, cd, disc, disk, inlay, inside, tray, booklet, label or scan (`small` and `thumb`
  last, `._` files ignored). A cover that cannot be decoded gives way to the next one.
- foldersync's `rbjpeg.c` decodes baseline JPEG (up to 8 MB) scaled to 200 × 200, through
  foldersync's blue-noise dither (`dither565.c`) to RGB565; the 100 × 100 is its 2 × 2 average.
  Both go into a slot of the sync's own files, `F1028_50.ithmb` and `F1029_50.ithmb` (iTunes
  numbers its files from 1): one slot of 100 KB per album, shared by its songs.
- Only new and changed albums are read. An album's signature is the name, size and time of its
  possible covers; each of its images carries it, with the album's key (from its folder), in 24
  bytes after Apple's `0x98`-byte header (the parser skips header bytes it does not use), so the
  ArtworkDB on the drive says which slot holds which cover. An album without a cover, or whose
  cover could not be read, is not read again until its signature changes. New thumbnails go only
  into slots the ArtworkDB in place does not use, so a cover that shows is never overwritten.
- The new ArtworkDB is streamed from the one in place: iTunes's images, the header's fields and
  the other sets are copied byte for byte, followed by an image of 512 bytes for each song from
  `Music` with a cover. It is written as `ArtworkDB.new`, read back and checked as Apple's parser
  reads it, and renamed into place like the iTunesDB (`ArtworkDB` to `.old`, `.new` to
  `ArtworkDB`, `.old` removed). A replace cut short is finished at the next load before anything
  else, and an `.old` alone is put back. A run that fails or is cut off before the replace leaves
  the art as it was.
- The iTunesDB is not changed for art. `iPod_Control\Artwork\MusicFolderSync.art` keeps the
  dbids of the songs given a cover; at every load, while Apple parses, the location hook (which
  sees every track) sets has-artwork on them, and the list is freed once it has seen them all.
  iTunes's songs keep their own has-artwork.
- When the art changed, the hook has Apple load the new ArtworkDB (`0xa1ff0`) before the parse:
  the loader had read the old one.
- `MusicFolderSync.art` also notes the ArtworkDB's and iTunesDB's sizes and times and every
  album's signature. When they match and the start check finds nothing moved, the art costs a
  few milliseconds; when they do not (after an iTunes sync, say), that load lists `Music` and
  brings the art up to date.

Art is per album folder: every song in it shows the folder's cover, and pictures in the tags of
its other songs are not read. (Apple's Albums menu groups songs by their album tag, not by
folder.) The art reads and writes through Apple's file layer like the rest of the sync, so
nothing in it counts sectors; it has been run on the 512-byte drive only.

## Memory and stack

At the hook the emulator's 32 MB iPod has 20 MiB of free heap. The sync gets up to 16 MiB of
scratch, the firmware keeps at least 2 MiB (4 MiB here), and the scratch is freed before Apple's
parse. The streaming update keeps per old track only what its decisions need (ids, sizes, times,
flags, location key, the six sort strings), reads the old database and the spill file through
64 KB windows, and writes through a 64 KB buffer. Peak scratch use, measured with a 32-bit host
build of the same engine (pointers as on the iPod) in a 16 MiB arena:

| Library | First sync | 2 added | Whole database reread and checked |
|---|---|---|---|
| 5,000 tracks, uniform names (7.5 MB database) | 10.1 MiB | 10.7 MiB | yes |
| 20,000 tracks, uniform names (30.0 MB database) | 9.9 MiB | 13.3 MiB | no, it does not fit |
| 20,000 tracks, varied names (31.5 MB database) | 10.9 MiB | 14.9 MiB | no, it does not fit |

An update needs about 680 bytes of scratch per track already in the library with the uniform
names and 770 with the varied ones, mostly the sort strings and location keys, so the 16 MiB run
out at roughly 24,000 and 22,000 tracks; longer real tags lower that. When the scratch runs out
the sync stops and the library stays as it was: the new songs do not appear, and nothing says so
on screen. (The emulator's RAM snapshots miss memory written by disk transfers, so these figures
come from the host build.)

**What is checked before the new database replaces the old one.** Every time: no two tracks
share an id or a dbid (`ls_verify()`'s rules, checked from the sync's own records; a duplicate
dbid gets a new seed and a retry); the writing pass must produce exactly the length the measuring
pass computed; and `verify_stream()` rereads the whole file from the drive and checks its size, the
`mhbd` header and its lengths, the zero signature of an unsigned database, and that the chain of
sections covers the file exactly. When the new database also fits in what is left of the scratch
(5,000 tracks: yes), it is read back whole and checked record by record by libsync's
`ls_verify()`, as on the Classic: every track and string record, ids ascending and unique, every
album used, the playlists and their sort indexes. At 20,000 tracks (30 MB) that record-by-record
check is skipped: a write that keeps the file's length and section structure but damages records
inside it would not be caught before the database is put in place. The records come from
libsync's own code, which writes the same bytes as `ls_sync()` (`stream.test.mjs`, where
`ls_verify()` checks them).

The sync goes 4,072 bytes below the loader's stack pointer (measured on a first sync, folders
three deep; each further level of folders adds libsync's 88-byte `scan` frame, so 32 levels stay
under 7 KB), and Nucleus' fill pattern shows 117 KB untouched below everything the boot used on
that stack. The largest frames are libsync's `make_track` (1,304 bytes) and `st_emit` (1,064).

**Album art.** The art step takes its own scratch by the same rule once the music sync's is free.
A first run over 5,000 songs in 500 albums peaked at 479.6 KiB of it; a cover is read whole into
it, so covers up to 8 MB fit. The albums noted during the listing take 16 KB blocks of Apple's
heap (65,600 bytes for 500 albums) until the step ends, and the list of songs with art (8 bytes a
song) is held from the start of the load until Apple's parse has seen them all. Apple's own
ArtworkDB library takes about 145 bytes of its heap per image for as long as the library is in use:
708.9 KiB at 5,000 songs (about 2.8 MiB at 20,000, extrapolated), as for an iTunes-synced library
with one image a song. Statically (the compiler's frame sizes along the deepest call chain), the
art step's own frames reach 2,864 bytes below the hook (`art_sync` 1,488 bytes, the decoder's row
output 640), and it calls Apple's file layer at most 2,824 bytes down, against 2,680 for the music
sync's deepest file read.

## Start-up time and the ceiling

Apple's own library load follows the sync at every start and after every disk-mode session, and on
a large library it is the wait. Emulator time to the main menu, and Apple's parse alone
(instructions at the emulator's 75 M a second):

| Library | Apple's parse | Main menu (stock 1.3, same database) |
|---|---|---|
| 5 sample files | 0.3 s | 3.3 s |
| 5,000 tracks, varied names | 3.0 s | 6.6 s |
| 5,000 tracks, uniform names | 14.1 s | 17.6 s (17.5 s) |
| 20,000 tracks, varied names | 24.4 s | 29.6 s |
| 20,000 tracks, uniform names | 196 s | 201.4 s (200.6 s) |

Stock 1.3 loading the same database takes the same time: when nothing changed the sync adds 5 ms,
and the location records under 1% of the parse. An iTunes-synced library with the same names goes
through the same loader. Profiled at 5,000 uniform tracks, 77% of the parse is one loop of Apple's
(`0x88680`, comparing with `0xa7f1c`): each string is looked up in a table of the strings seen so
far by walking the table, comparing lengths and then bytes from the start. The time grows with
tracks × distinct strings, and most where many names have the same length and begin the same way.
The uniform samples (`Sample Artist 0001` … `Sample Album 2000`) are that worst case; the varied
samples (`make-samples.mjs --large N --varied`, generic words of different lengths) are closer to a
real library. In a real library, numbered series (`Volume 1` … `Volume 9`), classical works
(`Symphony No. 5 in C minor` …) and many names with a common beginning (`The …`) cost more than
names that differ early.

**The ceiling.** At about 20,000 tracks the first limit is the sync's 16 MiB of scratch (above):
past roughly 22,000 tracks with the varied names an update would not fit. Apple's heap comes
later: its parse of these short tags uses about 476 bytes a track and leaves 10.9 MiB of the
20 MiB after 20,000 tracks. (What is free once the menus show, 2.9 to 3.3 MiB, is the same for any
library: the firmware takes the rest for itself.) Long before either, the start-up wait above is
what a large library costs every start and every eject. Album art adds Apple's load of the
ArtworkDB to each of them: 0.23 s for 5,000 songs with art (see [Emulator results](#emulator-results)).

## Build and test

**Experimental native FLAC:** `build.mjs --flac` links the bounded decoder, native source
bridge and FLAC indexing into this same payload. It accepts direct 16-bit stereo 44.1 kHz
FLAC under `Music`, checks each file's metadata and first frame before indexing it and reports
unsupported files (a frame damaged later reaches the player's error path).
No host conversion or on-device WAV file is used. The default remains unchanged and excludes
FLAC. First-sync FLAC and ordinary WAV both reach bit-exact raw native DMA/FIFO output in
the emulator, but physical audio remains unproven. See the [FLAC experiment](../ipod-video-flac/README.md)
for limits, memory map, optional end-to-end checks, the rehearsed reversible upgrade and
owner-approval gate. Do not install the candidate without separate approval.

Requires Node.js, LLVM-MinGW (`clang`, `ld.lld`, `llvm-objcopy`, `llvm-nm`, `llvm-readelf`,
`llvm-objdump`) and, for the emulator, the setup in the marker experiment's README.

foldersync's `libsync` and JPEG decoder are compiled in from a pinned copy in
[`foldersync/`](foldersync/README.md), not from `../../extensions/foldersync`: a newer foldersync
elsewhere in the repository cannot change this build, and `build.mjs` refuses to build if the copy
differs from its `SHA256SUMS`. Each build's `report.json` lists the SHA-256 of every firmware
source. Built with LLVM-MinGW 20261020 (LLVM 23.1.4; its macOS universal release gives the same
bytes), this folder gives GaryOS with album art, the sync report, playlists and photos, `da3dbee0…`
(7,770,112 bytes). Earlier builds: without photos, `11cbde3f…` (7,727,104 bytes, commit `9946413`
of `howdygary-ipod-update`); album art alone, `d3d91eb4…` (7,714,816 bytes, commit `c9c1a7c`
of `howdygary-ipod-update`), and the installed build without album art, `82bcfc6a…` (7,663,616
bytes), commit `fa47102` (branch `howdygary-ipod-video-hardware-toolkit`), whose foldersync is the
pinned copy.

`--ui` adds GaryOS's UI features to the same payload, each with its own checked words; without it
(or with `--ui none`) and without `--flac` the build is the sync with photos alone, `da3dbee0…`.
`--ui games` adds 2048 to Extras > Games ([`../ipod-video-games`](../ipod-video-games/README.md)).
Every option links into the same payload. [COMBINED.md](COMBINED.md) lists:
- each option's hash;
- every hooked word;
- the memory map;
- the emulator results of the test build `--ui all --flac`.

On macOS, the host builds below use Apple's `clang` (Xcode Command Line Tools), which needs
`-Wno-unknown-warning-option` for `-Wno-unused-but-set-global`; keep LLVM-MinGW first in `PATH` only
for `build.mjs`.

```powershell
$exp = '.\source\firmware\experiments\ipod-video-sync'
node --test "$exp\build.test.mjs" "$exp\stream.test.mjs" "$exp\art.test.mjs" "$exp\copy-music.test.mjs" `
  "$exp\photo.test.mjs" "$exp\copy-photos.test.mjs"
clang -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-but-set-global `
  "$exp\vsync_util.test.c" "$exp\foldersync\libsync.c" -o C:\Private\vsync-util-test.exe
C:\Private\vsync-util-test.exe

# The patched OSOS, from your own package-13 OSOS (see the marker experiment for extracting it)
node "$exp\build.mjs" --input C:\Private\package-13.osos.bin --output-dir C:\Private\vsync-build
# The same with the split main menu, Cover Flow and 2048 (..\ipod-video-ui, ..\ipod-video-games)
node "$exp\build.mjs" --input C:\Private\package-13.osos.bin --output-dir C:\Private\vsync-build-ui --ui all

# Host reference: sync a folder laid out like the iPod's drive (libsync, or the streaming update)
clang -std=gnu11 -O2 "$exp\host\host_sync.c" "$exp\foldersync\libsync.c" -o C:\Private\host-sync.exe
clang -std=gnu11 -O2 "$exp\host\host_stream.c" -o C:\Private\host-stream.exe
node "$exp\make-samples.mjs" C:\Private\lib\Music
C:\Private\host-sync.exe C:\Private\lib --seed
C:\Private\host-stream.exe C:\Private\lib --engine stream --mem 16777216

# The same with the album art step (vart.c)
$fsx = "$exp\foldersync"
clang -std=gnu11 -O2 "$exp\host\host_art.c" "$exp\vart.c" "$fsx\rbjpeg.c" "$fsx\dither565.c" -o C:\Private\host-art.exe
node "$exp\make-samples.mjs" C:\Private\art\Music --batch art
C:\Private\host-art.exe C:\Private\art --seed --load
```

`make-samples.mjs` writes small generic tagged files (`--batch 2` the second set, `--batch unicode`
names in accented Latin, Cyrillic and Japanese, `--batch art` albums with each kind of cover the
sync reads, `--large N [--from K] [--varied] [--art]` N one-frame MP3s in 10-track albums, with
uniform or varied names, and with `--art` a `cover.jpg` in even albums and a picture in the songs'
tags in odd ones). The covers are abstract pictures drawn by `sample-covers.mjs` and encoded as
baseline JPEG without dependencies. For the emulator, install the OSOS on a copy of a virtual drive
with `../ipod-video-marker/virtual-disk.mjs`, copy the samples with `ipod-boot put-files`, boot with
`trace --osos-from-disk --disk-writable --boot-osos ...` and dump `vs_diag` (its address is in the
build's `report.json`) with `--dump=ADDR:0x280`. `ipod-boot put-files` does not move FSInfo's
next-free hint as a computer does; move it by one to make a start notice copied files.

## Emulator results

siggifly/ipod-emulator, synthetic NOR (`MA002`, 32 MB), times are emulator time, not iPod time.

**Library updates** (each boot stops where Apple's parse starts; the time is the sync's own):

| Library | First sync | 2 songs added | Start, nothing written since | Start after a write elsewhere |
|---|---|---|---|---|
| 3 sample files | 102 ms | 52 ms | 4.8 ms (database byte-identical) | |
| 5,000 one-frame MP3s, 1,000 folders | 20.8 s (F1: 223 s) | 5.1 s (F1: 40 s) | 5 ms (F1: 20.5 s) | 1.9 s, listing only |
| 20,000 one-frame MP3s, 4,000 folders | 136.6 s | 19.1 s | 5 ms | 7.7 s, listing only |

"Start after a write elsewhere" is a start whose volume moved but whose `Music` listing did not:
the listing is made and compared, and nothing more is read. The F1 suite, with the start check:

| Boot | Drive | Result |
|---|---|---|
| 1 | 3 sample files in `Music`, no database | seeded, added 3, verified, written |
| 2 | 2 more files copied | kept 3, added 2, written |
| 3 | nothing changed | sync skipped (volume unchanged); database byte-identical |
| 1 | an iTunes track in `iPod_Control\Music` plus `Music` files | iTunes track kept unchanged |
| 1 | `iTunesDB.new` and `.old`, no `iTunesDB` (a replace cut short) | replace finished, then synced; iTunes track kept |
| 1 | only `iTunesDB.old` | backup put back, then synced; iTunes track kept |

Music > Artists, Albums and Songs list the new tracks after each boot, and an MP3 from `Music`
plays (the position advances) after the first and after the incremental sync. Songs in folders
and files named in accented Latin, Cyrillic and Japanese are listed with their tags and play when
selected. AAC cannot be played in this emulator: the iPod Video decodes AAC on its Broadcom
VideoCore (`AACDEC.VLL`), which the emulator does not run, and an `.m4a` at an iTunes path stalls
the same way with stock 1.3. The player also prefetches the next songs, and in this emulator a
song stalls at 0:00 now and then whatever its name, depending on where things land on the drive
and in memory: an all-ASCII library of six MP3s stopped at its sixth song, and a Japanese-named
song that stalled every time played once its folder's name was one character longer. Playback is
therefore checked with songs selected one at a time. AAC and Apple Lossless playback need a
hardware test.

**Album art**, first with the `art` batch (7 album folders, 10 songs), on the first boot:

| Album folder | Its cover | Shown in Now Playing and full size |
|---|---|---|
| First Canvas | `cover.jpg` | yes |
| Second Canvas | `Second Canvas.jpg`, 400 × 400, its only image | yes |
| Tiles | ID3v2.3 `APIC` in both songs (a 4:4:4 JPEG) | yes |
| Spectrum | MP4 `covr` in its first song, an `.m4a` | yes, with its second song, an MP3 without a picture |
| Outline | `Folder.JPG`, beside a `back.jpg` | `Folder.JPG` |
| Layers | a progressive `cover.jpg`, and ID3v2.4 `APIC` in its song | the `APIC` (the progressive JPEG is passed over) |
| Blank Wall | none | no art |

The six covers took 1.4 s and at most 243 KiB of scratch, and the thumbnails the iPod wrote are
byte-identical to the host build's. Then:

| Boot | Drive | Result |
|---|---|---|
| 2 | another album folder copied | only its cover read (306 ms); Apple's reload 5.8 ms |
| 1 | `ArtworkDB.new` and a damaged `.old`, no `ArtworkDB` (a replace cut short) | replace finished, `.old` removed, the art loaded and shown |
| 1 | an iTunes song with iTunes's art (its image, `F1028_1.ithmb`, `F1029_1.ithmb`) beside the `Music` folders | its image copied byte for byte, its files untouched; its cover shown, and ours |
| 2 | nothing changed | art up to date in 3.8 ms, nothing written |
| 1 | album folders named in accented Latin, Cyrillic and Japanese | their covers shown |

At 5,000 songs in 500 albums (`--large 5000 --varied --art`: 300 × 300 covers, half of them
`cover.jpg` and half in the songs' tags):

- **First sync:** 156.8 s, of which album art 138.0 s: 500 covers, about 0.28 s each, with
  "Adding artwork" and *n of m* on screen. Profiled, rbjpeg's row output and scaler take more than
  half of it, Apple's file calls under a tenth. The ArtworkDB is 2,560,944 bytes and the
  thumbnails 50 MB.
- **Next start** (the first wrote, so `Music` is listed): 2.18 s; the art is found up to date in
  16.3 ms.
- **Every start:** Apple's load of the ArtworkDB takes 231 ms, as on stock 1.3 for a library with
  art. An ordinary start (nothing changed) reaches the main menu 53 ms later than the build
  without the art step on the same drive (6.80 s against 6.75 s): reading the list of songs with
  art, and marking them.

At 20,000 songs (not measured, extrapolated): a first sync would read 2,000 covers for about
9 minutes at this rate; the ArtworkDB would be about 10 MB, and Apple's load about 0.9 s.

**Sync report, notice and playlists** (build `11cbde3f…`, installed in place over `82bcfc6a…` on a
4 GiB drive made from the owner's head, after the `art` batch's first sync):

| Boot | Drive | Result |
|---|---|---|
| 1 | the `art` batch, first sync | report written: library updated, 10 added, 6 of 7 albums with a cover, nothing left out; no notice |
| 2 | two FLAC files, an Ogg file, an MP3 of zeros and an empty `.m4a` added | full run; report: 2 FLAC, 1 other format, the 2 unreadable files by path; the notice for 4 s (from 0.37 s), then the boot went on |
| 3 | nothing changed | start skipped (volume unchanged); report as it was |
| 4 | one more FLAC file alone (the start made to list `Music`) | full run, report rewritten in place (3 FLAC), notice. The album art build (`d3d91eb4…`) found that listing unchanged and did nothing |
| 1 | `Playlists/Road Trip.m3u` (three songs, one missing line) and `evening.m3u8` (`#PLAYLIST:Evening Mix`) written from macOS | Music > Playlists: Road Trip, Evening Mix, On-The-Go; each lists its songs in the file's order; a song plays from Road Trip ("1 of 3", the time advancing) |
| 2 | nothing changed | listing unchanged; playlists as before |

`copy-music.mjs`'s output, from FLAC test tones made with `afconvert` (16-bit/44.1 kHz and
24-bit/96 kHz, generic tags): Apple Lossless 16-bit at 44.1 and 48 kHz that `afconvert` decodes back
to the source's samples bit for bit, laid out as `afconvert`'s own (`ftyp`, `moov`, `mdat`; the same
sample tables). The sync added both with their tags, and Apple's menus list them. Neither plays in
this emulator, no more than an Apple Lossless file straight from `afconvert` (both sit at 0:00;
with another Apple Lossless song next, the player skips on instead), so playback needs a hardware
test, as for AAC.

## Sector size: 512 bytes on a 5G, 2048 on a 5.5G

Firmware 1.3 takes its logical sector size from the hardware, not from the drive. `0x2657c8`
returns 4 (2048-byte sectors) when the Gestalt ID (the boot handoff's `+0x84`, the NOR's `HwVr`,
read by `0x265164`) has family `0xB` and revision `0x11` or more, and 1 (512 bytes) otherwise. The
ATA device keeps it at `+0x18` (constructor `0x22846c`; block size `0x228348`), and the partition
table, the FAT volume and the firmware images all count in it: `0xc6100` finds an image at
partition + `devOffset` + one sector, and only when `devOffset` and the length are whole sectors.
Apple's retail 5G NOR reads `HwVr` `0x000B0005`, so a 5G, the owner's PA002 included, uses 512-byte
sectors. The 5G and 5.5G packages carry the same OS code: package 13's image offsets (`0x4400`,
`0xc3a200`) work only at 512 bytes, and package 25's only at 2048, its OSOS padded to whole
2048-byte sectors (package 13 plus 1,536 zero bytes, which this recipe refuses).

Emulator (stock 1.3), Gestalt by drive:

| Gestalt | 512-byte drive (5G layout) | 2048-byte drive (5.5G layout) |
|---|---|---|
| `0x000B0005` (5G) | starts, plays | stops after two reads (the data partition read at 512-byte LBA 32768) |
| `0x000B0011` | stops after one read | starts; data partition at LBA 131072, `rsrc` at `devOffset + 0x800`; plays |

On the 2048-byte drive this build passes the same six-boot suite as on the 512-byte one (first
sync 113 ms against 102 ms, two added 55 ms against 52 ms, an unchanged start 4.9 ms with the
database byte-identical; the iTunes track, the cut-short replace and the backup handled alike),
Now Playing advances after the first and the incremental sync, and About shows `1.3 GaryOS`. The
sync reads and writes through Apple's file layer and takes the start check's hints from Apple's
volume object, so nothing in it counts sectors.

To repeat it: `../ipod-video-marker/drive-2048.mjs --disk stock.img --output stock2048.img
--hibernation` re-lays a make-disk drive as an iTunes-restored 5.5G's (partition 0 at LBA 63 and
about 64 MiB, a boot page and hibernation image after `aupd`, FAT32 at 64 MiB with 2048-byte
sectors); `../ipod-video-marker/emulator-2048.patch` lets `put-files` and `--osos-from-disk` find
2048-byte drives; and `--rdval=0x4001591c=0x000b0011` gives RetailOS a 5.5G-class Gestalt. The
emulator's own handoff writes `0x000B0005` for a 5G and `0x000B0010` (which its author notes was
not measured) for a 5.5G, and both mean 512-byte sectors.

## Not done

- Hardware beyond the first install's checks (above, and in
  [`../ipod-video-hardware/MACOS.md`](../ipod-video-hardware/MACOS.md)): AAC and Apple Lossless
  playback, a real library and its "Updating Library" time.
- The reload after disk mode is not exercised in the emulator (no USB host there). On the owner's
  iPod, tracks copied over USB were listed after ejecting, without a reset.
- A rename or delete made in a card reader, with nothing written, waits for the eighth start, the
  next disk-mode session or the next write.
- Libraries past about 22,000 tracks: the update's scratch runs out. A larger share of the free
  heap, or sort strings read from the drive instead of kept in RAM, would raise the limit.
- At 20,000 tracks the new database is not reread record by record (it does not fit); a checksum
  taken while writing and checked by `verify_stream()` would cover that at any size.
- FLAC on the iPod itself (`copy-music.mjs` converts it instead), and TV episodes.
- Album art:
  - progressive JPEG and PNG covers are passed over (the next possible cover is used, else none),
    and art is per album folder, not per song;
  - a first run cut off before its end keeps none of the covers it read, and the next start reads
    them all again; committing every few dozen covers would keep that progress. A decoder path
    made for 200 × 200 output could shorten the 0.28 s a cover;
  - after an iTunes sync every cover would be read again, as iTunes writes the ArtworkDB from
    its own library; not tried with iTunes itself;
  - past about 6,000 albums: the sync's thumbnail files grow 80 KB and 20 KB an album, and
    Apple's own thumbnail writer (`0x88094`) keeps such a file under 500 MB, so whether 1.3
    reads larger ones is unknown;
  - the 2048-byte drive, and the speed on an iPod.
- A 5.5G: the same OS code, but this recipe accepts only package 13 (the 5.5G runs package 25),
  and the 2048-byte drive is checked in the emulator only.
- The date added comes from the drive's file times (no clock call yet).
- The sync report is in English, and the notice's font has only the letters its lines use.
- Hardware: the sync report, the notice and playlists (emulator only so far).
- Photos: see [PHOTOS.md](PHOTOS.md#not-done); nothing of them has run on an iPod yet.
