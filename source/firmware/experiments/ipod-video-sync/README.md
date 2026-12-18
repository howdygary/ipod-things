# iPod Video music folder sync (experimental)

Copy album folders into `Music` on the iPod's drive with File Explorer or Finder, eject, and the
songs show in the stock Music menus. No iTunes, no app on the computer, and no RevisionOS core,
extension loader or `/Revision` folder: a small, guarded change to Apple's firmware 1.3 for the
iPod Video (5th generation, package 13) runs foldersync's `libsync` before Apple loads the
music database.

**Status: running on one iPod.** The build `82bcfc6a…` has been on the owner's 5G since 2026-12-18,
installed with the [hardware toolkit](../ipod-video-hardware/MACOS.md): About shows `1.3 GaryOS`,
the first start seeded the database, three generic tracks copied into `Music` were listed after
ejecting, and an MP3 played. Install it on any other device only with the backup, plan approval and
recovery steps in [`../ipod-video-hardware/HANDOFF.md`](../ipod-video-hardware/HANDOFF.md). Apple's
firmware bytes are never in this repository; the recipe patches a firmware image you supply, into a
folder outside the Git worktree.

## What it does

When the music library loads (see [When it runs](#when-it-runs)):

- Finds MP3, AAC and Apple Lossless (`.m4a`, `.m4b`, `.mp4`) files anywhere under `Music`
  (folders nested up to 32 deep; WAV and AIFF too, untested) and reads title, artist, album,
  album artist, track and disc number, genre, year, composer and duration from their tags
  (foldersync's `audio_tags.h`).
- Adds new files, rereads changed ones (size or time), drops deleted ones and keeps unchanged
  entries byte for byte, with their ids. Nothing is written when nothing changed. (libsync also
  merges Apple's `Play Counts` file as on the Classic; not tested on the Video.)
- Keeps every track iTunes put in `iPod_Control\Music` exactly as it was.
- Writes `iTunesDB.new`, checks it, moves the old database to `iTunesDB.old`, then renames the new
  one into place. A replace cut short (`.new` and `.old`, no `iTunesDB`) is finished at the next
  load before anything else, and an `.old` alone is put back. Audio files are never changed,
  moved or deleted.
- On a drive iTunes never synced (no `iTunesDB`, `.new` or `.old`) and with a `Music` folder,
  writes an empty database first (`vsync_seed.h`), under a temporary name renamed into place.
- Leaves out FLAC (Apple's 1.3 cannot play it), and the Classic-only `TV Shows` and `Playlists`
  folders. Keeps libsync's state in `iPod_Control\iTunes\MusicFolderSync.state`.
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
  (48 bytes, rewritten in place so that keeping it moves nothing). Any file a computer, a card
  reader or the iPod writes moves a hint. If nothing moved, the start costs a few milliseconds.
  Apple's 1.3 does not keep the free-cluster count (it reads 0 and writes 0 to FSInfo), so the
  hints are the signal.
- **Every eighth start lists `Music` anyway**, for changes that allocate nothing: a rename or a
  delete made in a card reader. Until then (or the next disk-mode session, or the next file
  written anywhere), such a change is not seen.
- **When it runs, the listing comes first.** Every folder and entry under `Music` (name, size,
  time) goes into a 64-bit fingerprint; if it and the database are those of the last run,
  nothing more is read.

## Progress screen

A sync that takes longer than 1.5 s draws "Updating Library" over the boot screen, at most four
times a second: "Checking for new music" with the number of folders listed, "Adding songs" with
a bar and *n of m* while tags are read, and "Saving library" with a bar while the database is
written. The screen it found is put back at the end. It uses the firmware's own display server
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
these six words of Apple's image change. The payload (99,216 bytes, then 15,976 bytes of zeroed
`.bss`) goes at `0x736800`, the extended area iPod5.5Firm uses on real iPods (RAM Apple's code
does not use, up to `0x7F8000`, below the 8 MB limit of the reset code); the firmware partition
grows, as with iPod5.5Firm's extended patches.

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
sync never has (full mode, signed databases, `.m3u` playlists, TV episodes), leaving the database
as it is.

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
what a large library costs every start and every eject.

## Build and test

Requires Node.js, LLVM-MinGW (`clang`, `ld.lld`, `llvm-objcopy`, `llvm-nm`, `llvm-readelf`,
`llvm-objdump`) and, for the emulator, the setup in the marker experiment's README.

The installed build, `82bcfc6a…` (7,663,616 bytes), is this folder and `extensions/foldersync` at
commit `fa47102` (branch `howdygary-ipod-video-hardware-toolkit`), built with LLVM-MinGW 20261020
(LLVM 23.1.4). Its macOS universal release gives the same bytes. The build compiles foldersync's
`libsync.c` in, so a newer foldersync (RevisionOS v1.80.0's, on `main` and the branches from it)
gives a different, untested build (`178bc0da…`).

```powershell
$exp = '.\source\firmware\experiments\ipod-video-sync'
node --test "$exp\build.test.mjs" "$exp\stream.test.mjs"
clang -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-but-set-global `
  "$exp\vsync_util.test.c" .\source\firmware\extensions\foldersync\libsync.c -o C:\Private\vsync-util-test.exe
C:\Private\vsync-util-test.exe

# The patched OSOS, from your own package-13 OSOS (see the marker experiment for extracting it)
node "$exp\build.mjs" --input C:\Private\package-13.osos.bin --output-dir C:\Private\vsync-build

# Host reference: sync a folder laid out like the iPod's drive (libsync, or the streaming update)
clang -std=gnu11 -O2 "$exp\host\host_sync.c" .\source\firmware\extensions\foldersync\libsync.c -o C:\Private\host-sync.exe
clang -std=gnu11 -O2 "$exp\host\host_stream.c" -o C:\Private\host-stream.exe
node "$exp\make-samples.mjs" C:\Private\lib\Music
C:\Private\host-sync.exe C:\Private\lib --seed
C:\Private\host-stream.exe C:\Private\lib --engine stream --mem 16777216
```

`make-samples.mjs` writes small generic tagged files (`--batch 2` the second set, `--batch unicode`
names in accented Latin, Cyrillic and Japanese, `--large N [--from K] [--varied]` N one-frame MP3s
in 10-track albums, with uniform or varied names). For the emulator, install the OSOS on a copy of
a virtual drive with
`../ipod-video-marker/virtual-disk.mjs`, copy the samples with `ipod-boot put-files`, boot with
`trace --osos-from-disk --disk-writable --boot-osos ...` and dump `vs_diag` (its address is in the
build's `report.json`) with `--dump=ADDR:0x200`. `ipod-boot put-files` does not move FSInfo's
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
- Album art (the ArtworkDB), playlists from `.m3u`, FLAC, and TV episodes.
- A 5.5G: the same OS code, but this recipe accepts only package 13 (the 5.5G runs package 25),
  and the 2048-byte drive is checked in the emulator only.
- The date added comes from the drive's file times (no clock call yet).
- Results are only in `vs_diag`, in RAM; a failed sync leaves the library as it was and says so
  nowhere on screen.
