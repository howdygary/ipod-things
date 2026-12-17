# iPod Video music folder sync (experimental)

Copy album folders into `Music` on the iPod's drive with File Explorer or Finder, eject, and the
songs show in the stock Music menus. No iTunes, no app on the computer, and no RevisionOS core,
extension loader or `/Revision` folder: a small, guarded change to Apple's firmware 1.3 for the
iPod Video (5th generation, package 13) runs foldersync's `libsync` before Apple loads the
music database.

**Status: emulator only.** Nothing here has run on an iPod. Do not install it on a device
without a separate decision and the backup and recovery steps in
[`../ipod-video-marker/HANDOFF.md`](../ipod-video-marker/HANDOFF.md). Apple's firmware bytes are
never in this repository; the recipe patches a firmware image you supply, into a folder outside
the Git worktree.

## What it does

At every music library load (each start, and after each disk-mode session):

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

## How

| Address | Apple's word | Change |
|---|---|---|
| `0x0b4bd4` | `bl 0xaf930`, the loader's iTunesDB parse | `bl vs_parse_hook`: sync, then the parse with the same registers and stack |
| `0x117aa0` | `bl 0x119fbc`, the track location setter (its only caller) | `bl vs_loc_db_hook` |
| `0x0b78b8` | `push {r4, r5, r6, lr}`, first word of the path builder | `b vs_loc_path_hook`, a full replacement |

`build.mjs` checks the image hash and each word before changing anything, and asserts that only
these three words of Apple's image change. The payload (about 86 KB, with its data and zeroed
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
locations that do not fit are kept whole in heap records (`'FLPT'`, the scheme foldersync's
`path_hooks.c` uses on the Classic, whose field is the same 8 bytes further on) and the same
selection opens `Music\Example Band\Example Album\01 Example Track.mp3` and plays. iTunes
locations still fit the field and take Apple's path unchanged. The setter is also given the UTF-8
length: Apple passes the UTF-16 unit count, one byte short per non-ASCII character (as on the
Classic).

**Firmware calls** (`fw13.h`): the C file layer (open, read, write, seek, close, delete, create)
and heap from iPod5.5Firm's research; the volume (lock, get, rename slot `+0x64`, mkdir `+0x58`),
the FAT find calls (same record layout as the Classic's) and the path builder from this
experiment's disassembly and traces. Apple's `file_open_rw` only opens existing files, so a new
file is created the way Apple's `0xe468c` does: delete, create (mode 2), close, open.

**Database format.** Apple's 1.3 reads the databases libsync writes for the Classic: header
version `0x19`, `0x270`-byte track headers, sections 1 to 4 (the album list is ignored), unsigned
(zero hash58, as iTunes writes them for this iPod). Proven in the emulator with databases written
by `host-sync` and by the iPod itself.

**Memory and stack.** At the hook the emulator's 32 MB iPod has 20 MiB of free heap. libsync
gets up to 16 MiB and the firmware keeps at least 2 MiB (5 MiB here); the scratch is freed before
Apple's parse. An update needs about 2 KB per track (5,000 tracks: 7.2 MiB database, 9.8 MiB
scratch, measured with `host-sync --mem`), so about 8,000 tracks fit. The sync goes 4 KB below the
loader's stack pointer; Nucleus' fill pattern shows at least 36 KB free there.

## Build and test

Requires Node.js, LLVM-MinGW (`clang`, `ld.lld`, `llvm-objcopy`, `llvm-nm`, `llvm-readelf`,
`llvm-objdump`) and, for the emulator, the setup in the marker experiment's README.

```powershell
$exp = '.\source\firmware\experiments\ipod-video-sync'
node --test "$exp\build.test.mjs"
clang -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-but-set-global `
  "$exp\vsync_util.test.c" .\source\firmware\extensions\foldersync\libsync.c -o C:\Private\vsync-util-test.exe
C:\Private\vsync-util-test.exe

# The patched OSOS, from your own package-13 OSOS (see the marker experiment for extracting it)
node "$exp\build.mjs" --input C:\Private\package-13.osos.bin --output-dir C:\Private\vsync-build

# Host reference: sync a folder laid out like the iPod's drive
clang -std=gnu11 -O2 "$exp\host\host_sync.c" .\source\firmware\extensions\foldersync\libsync.c -o C:\Private\host-sync.exe
node "$exp\make-samples.mjs" C:\Private\lib\Music
C:\Private\host-sync.exe C:\Private\lib --seed
```

`make-samples.mjs` writes small generic tagged files (`--batch 2` the second set, `--large N`
N one-frame MP3s in 10-track albums). For the emulator, install the OSOS on a copy of a virtual
drive with `../ipod-video-marker/virtual-disk.mjs`, copy the samples with `ipod-boot put-files`,
boot with `trace --osos-from-disk --disk-writable --boot-osos ...` and dump `vs_diag` (its
address is in the build's `report.json`) with `--dump=ADDR:0x130`.

## Emulator results

siggifly/ipod-emulator, synthetic NOR (`MA002`, 32 MB), times are emulator time, not iPod time.

| Boot | Drive | Result |
|---|---|---|
| 1 | 3 sample files in `Music`, no database | seeded, added 3, verified, written; 81 ms |
| 2 | 2 more files copied | kept 3, added 2, written; 36 ms |
| 3 | nothing changed | kept 5, nothing written, database byte-identical; 12 ms |
| 1 | an iTunes track in `iPod_Control\Music` plus `Music` files | iTunes track kept unchanged |
| 1 | `iTunesDB.new` and `.old`, no `iTunesDB` (a replace cut short) | replace finished, then synced; iTunes track kept |
| 1 | only `iTunesDB.old` | backup put back, then synced; iTunes track kept |
| 1 | 5,000 one-frame MP3s in 1,000 album folders, no database | added 5,000, written; 223 s |
| 2 | 2 more files | kept 5,000, added 2, written; 40 s |
| 3 | nothing changed | kept 5,002, nothing written; 20.5 s |

Music > Artists, Albums and Songs list the new tracks after each boot, and an MP3 from `Music`
plays (the position advances) after the first and after the incremental sync; a trace shows the
player opening `Music\Example Band\Example Album\01 Example Track.mp3`. AAC cannot be played in
this emulator: the iPod Video decodes AAC on its Broadcom VideoCore (`AACDEC.VLL`), which the
emulator does not run, and an `.m4a` at an iTunes path stalls the same way with stock 1.3. The
player also prefetches the next songs, so an `.m4a` right after an MP3 stalls the MP3 here too;
the suite plays songs with none after them. AAC and Apple Lossless playback need a hardware test.

**Where the time goes on a large library.** In the 20.5 s no-change boot, listing the 1,001
folders (6,505 entries through Apple's FAT find calls) takes 97% of the instructions; reading and
comparing the 7.2 MiB database takes the rest. Every load pays it, so a large library slows every
start and every eject. The incremental sync never rereads unchanged files, but the listing has
no cheap way to know a folder is unchanged (FAT does not update a folder's time when its files
change).

## Not done

- Any hardware test, and the install method for this OSOS (the marker experiment's handoff
  covers the firmware-partition write and recovery; this image is larger and moves `rsrc`).
- Only scanning when something can have changed: the folder listing dominates every load on a
  large library. Syncing only after a disk-mode session, or when the volume's free space changed
  since the last sync, would make ordinary starts free; the post-USB reload is not exercised in
  the emulator yet.
- Libraries over about 8,000 tracks: libsync holds the whole database in RAM. A streaming update,
  smaller track headers or more scratch would raise the limit. The first sync of a large library
  is long (5,000 new files: 223 s of emulator time).
- Album art (the ArtworkDB), playlists from `.m3u`, FLAC, and TV episodes.
- The date added comes from the drive's file times (no clock call yet).
- No on-screen status: results are only in `vs_diag`, in RAM.
- Non-ASCII file names are covered by host tests only.
