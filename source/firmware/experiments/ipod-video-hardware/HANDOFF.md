# Handoff: first hardware test of GaryOS on the iPod Video

GaryOS is Apple's firmware 1.3 for the 5G iPod Video (package 13) plus the
[music folder sync](../ipod-video-sync/README.md), with Settings > About showing `1.3 GaryOS`.
This toolkit installs it on the owner's iPod and undoes it. **GaryOS has been on the owner's iPod
since 2026-12-18, installed from a Mac:** how, and the results, are in [`MACOS.md`](MACOS.md).
Before that, everything was rehearsed on emulator and lab drive images only. The owner's own steps
on Windows are [`OWNER-CHECKLIST.md`](OWNER-CHECKLIST.md); tool details and guards are in
[`README.md`](README.md).

## Kickoff prompt for an agent on the owner's machine

> Read `source/firmware/experiments/ipod-video-hardware/HANDOFF.md` on branch
> `howdygary-ipod-update`, then `OWNER-CHECKLIST.md` (Windows) or `MACOS.md` (Mac). Walk me
> through part 1 (H1 to H3) if it isn't done, then part 2. Open the iPod read-only until I approve
> the plan that H4 prints. Write nothing else, and stop at any failed check.

## Rules

1. Only `write-sectors.mjs` writes to the iPod, only with a plan the owner approved, and only after
   its check (without `--write`) passed on the connected iPod. The one exception is the conversion
   from Mac format in [`MACOS.md`](MACOS.md), which erases the music volume and needs the owner's
   separate approval.
2. Apart from that conversion, never format or initialize the iPod's disk; cancel any Windows or
   Finder prompt offering to. Never use iTunes or Finder Restore or Update, write the NOR flash, run
   Rockbox's `ipodpatcher` or the RevisionOS installer.
3. If any check prints `Stopped:` or a value below is unexpected, stop and report it. Don't work
   around it, and don't add `--allow-partition-table` or `--allow-2048-sectors` on your own.
4. Private files stay in `%USERPROFILE%\ipod-backup` (`~/ipod-backup` on a Mac) and its second
   copy: never in the repository, on the iPod, or uploaded. Reports carry no serial number, iPod
   name or user paths.

## The target iPod (measured 2026-12-18)

Rear A1136, About model PA002LL (an original 30 GB 5G), Apple software 1.3, with a flash adapter in
place of the drive. Measured from macOS: **512-byte sectors**, 256,060,514,304 bytes (not the
128 GB reported earlier), OSOS `f7b7670b…` (package 13) and a `hibe` entry with a 32 MiB area, so
32 MB of RAM. It was **Mac-formatted**: APM, Apple's firmware partition at sector 63 (64 MiB: the
images, the hibernation area and old data, with no blank run near the 5 MiB GaryOS needs), then
HFS+. With the owner's approval it was converted to Windows format: partition 0 (type `0x00`) at
sector 63, now 72 MiB, and FAT32 from sector 147,456. GaryOS went in with the "move rsrc" plan.
Details are in [`MACOS.md`](MACOS.md).

## Part 1: read-only (H1 to H3)

**Mac-format iPods:** H2/H3 support bounded APM with native HFS/HFS+/HFSX for read-only backup and
firmware inspection, verified on the owner's iPod from macOS. Keep the backup private and make the
second copy. The report must identify `partitionMap.scheme: "APM"` and
`installation.supported: false`: the GaryOS music sync is FAT32-specific, and the planner and
writer refuse APM dumps. Stop before H4 unless the owner approves erasing the music volume; then
convert to Windows format as in [`MACOS.md`](MACOS.md), back up again, and continue with Part 2.

### Continuing on macOS (read-only)

The Mac support and this record are on `howdygary-ipod-update` (which includes
`howdygary-part-1-test`), not `main`. With Git and Node.js 20+ available, clone that branch:

```sh
git clone --branch howdygary-ipod-update https://github.com/howdygary/ipod-things.git
cd ipod-things
hw="$PWD/source/firmware/experiments/ipod-video-hardware"
node --test "$hw/dump-head.test.mjs" "$hw/inspect-head.test.mjs" "$hw/make-plan.test.mjs" "$hw/write-sectors.test.mjs" "$hw/apm-to-mbr.test.mjs"
```

Pause Finder's iPod agent first ([`MACOS.md`](MACOS.md)): otherwise it ejects the iPod about 15
seconds after it appears. Connect the iPod in Disk Mode. Cancel any offer to initialize, erase or
restore it. Find its **external physical** disk, not a mounted partition or the Mac's internal disk:

```sh
diskutil list external physical
diskutil info /dev/diskN
```

Replace `N` with the actual disk number. Note **Device Block Size** and the exact **Disk Size**
in bytes (not the rounded GB value). Do not assume the previous Windows disk number, sector size
or capacity. Quit any application syncing the iPod. Unmount without ejecting; if that fails,
stop rather than using force:

```sh
diskutil unmountDisk /dev/diskN
mkdir -p "$HOME/ipod-backup"
```

Use the matching raw **whole-disk** path `/dev/rdiskN` below (never `/dev/rdiskNs1`). Replace
`SECTOR_BYTES` with Device Block Size, which must be 512 or 2048, and `DISK_BYTES` with the
exact byte count:

```sh
sudo "$(command -v node)" "$hw/dump-head.mjs" \
  --device /dev/rdiskN --sector-size SECTOR_BYTES --disk-bytes DISK_BYTES \
  --out "$HOME/ipod-backup/ipod-head-apm.img"
node "$hw/inspect-head.mjs" "$HOME/ipod-backup/ipod-head-apm.img"
```

The device is opened with `r` only. `--device` relies on the operator's disk selection and
geometry; macOS enumeration is not automated. Raw access works under `sudo` on macOS 15 (the
owner's iPod, 2026-12-18).
Stop at any `Stopped:` message; never reuse an existing dump filename or override a failed guard.
Success requires `both reads match`, `layoutUnderstood: true` and no `problems`. Unknown OSOS or
package 25 still stops the GaryOS install path even if the backup succeeds. Make a second copy
of both `.img` and `.img.json` on separate storage and verify its SHA-256 against
`head.sha256` in the record. The backup contains private Apple firmware and potentially a
hibernation memory snapshot; do not commit, upload or send it.

For APM, `installation.supported` must be `false`: do not proceed to H4/H5 on that disk or use the
Classic RevisionOS installer. The way forward is the owner-approved conversion in
[`MACOS.md`](MACOS.md). Installing on HFS itself would need an HFS-aware GaryOS sync and a
separately validated APM install and undo plan, not merely removing the planner's refusal.

### Continuing on Windows (read-only)

H1 is the owner's (checklist section 1); setup is Git and Node.js only (sections 2 and 3).

**H2.** `node "$hw\dump-head.mjs" --list` must show exactly one `=>` line: USB, MBR, 512 or 2048
bytes per sector. Then `node "$hw\dump-head.mjs" --disk N --out "$HOME\ipod-backup\ipod-head.img"`
must end with `Read the first X MiB twice; both reads match`, X between 16 and 256, followed by the
second copy and its `True` hash check. Likely stops:

| Message | Meaning |
|---|---|
| `EPERM` or `EACCES` opening `\\.\PhysicalDriveN` | PowerShell is not elevated |
| `Wrapped HFS+ volumes are not supported` | No backup was kept; report the unsupported volume layout |
| `does the partition table count in N-byte sectors?` | The reported sector size does not match the disk's layout |
| `The two reads differ` | Cable, port or flash adapter unreliable. Retry once on another port; if it repeats, report it |
| `reads at most 256 MiB` | A larger firmware partition than any measured; report it |

**H3.** `node "$hw\inspect-head.mjs" "$HOME\ipod-backup\ipod-head.img"` must show
`layoutUnderstood: true`, no `problems`, and `osos.accepted: true` (Apple 1.3, package 13; package
25 is the 5.5G's, `Unknown` is anything else: stop). `disk.sectorSize` should be 512; 2048 means a
5.5G or something unexpected, so stop and report. Note `hibernation`, `roomAfterOsos`,
`largestFreeRuns` and `gapBeforeData`: GaryOS needs either a free run for `rsrc` (5 MiB) or, with no
hibernation area, about 203 empty sectors before the music volume. Send the coordinator
`inspect.json`, the `=>` line, and About's Version and Model.

## Part 2: install (H4 to H6)

**Setup** (checklist section 6): `git pull --ff-only` in the clone, then LLVM-MinGW
23.1.4-20261020 by winget, and check `clang --version`. No Rust, emulator or iTunes. On a Mac,
LLVM-MinGW 20261020's macOS universal release gives the same bytes ([`MACOS.md`](MACOS.md)).

**H4: build and plan, offline.** Checklist sections 7 and 8.

- `iPod_13.1.3.ipsw` must hash to `66AAD071…6CB7`, its OSOS to `F7B7670B…6EA7`, and the GaryOS
  build's `osos-vsync.bin` to
  `82BCFC6A378215F57EE282AE8D79725F8A9E9A1C91254507F19833673CA4E7D4` (7,663,616 bytes). A
  different build hash means a different compiler or source; stop. `82bcfc6a…` is GaryOS without
  album art, from commit `fa47102` (`howdygary-ipod-video-hardware-toolkit`). This branch builds
  GaryOS with album art, a sync report, `.m3u` playlists and photos (`da3dbee0…`) from a pinned copy
  of foldersync; see the sync README, and **Upgrade** below for putting it over `82bcfc6a…`.
- `make-plan.mjs --expect-osos-sha256 82bcfc6a…e7d4` (full value in checklist section 8) repeats
  that check, re-verifies that the build changes Apple's code only at its six reported words,
  picks where things go, and reads every stage back. 2048-byte sectors need
  `--allow-2048-sectors`, which this 5G should never need.
- Expect one of two strategies, both rehearsed with boots in the emulator:
  - `"strategy": "move rsrc"`, `"partitionTable": false` (partition 0 has free space, usually
    after a hibernation area): `rsrc` goes into the free space, OSOS grows into its old place, and
    `aupd`, the hibernation image and the partition table are untouched. About 4.3 MiB (8,843
    sectors) in two stages, the first of which leaves Apple's firmware running.
  - `"strategy": "shift"`, `"partitionTable": true` (partition 0 exactly as long as its images, with
    empty sectors before the music volume): `rsrc` and `aupd` move up 0x19600 bytes and partition 0
    grows by 203 sectors, which rewrites LBA 0. About 5.3 MiB (10,769 sectors), LBA 0 last. The
    tool prints this plan but saves it only when run again with `--allow-partition-table`, after the
    owner approves; the plan folder then holds `lba0-original.bin` too.
- **Stop and report** on `Not enough room` or anything else.
- Show the owner the printed plan and get explicit approval for it. `inspect-head.mjs` on the
  plan's `after.img` shows the planned layout.

**H5: write, after approval.** Checklist section 9. Run `--list` again (disk numbers change between
plug-ins). The check without `--write` must pass on the connected iPod: right size, sector size and
sector 0, and the whole head equal to the dump apart from the hibernation area (which the iPod
rewrites itself). If it reports that the firmware area changed since the backup, the iPod changed
something: make a fresh dump under a new name (`ipod-head-2.img`) and a new plan, and get the new
plan approved. Then `--write` (plus `--allow-partition-table` for a shift plan): it writes in the
plan's order (free space first, the firmware directory last in each stage, LBA 0 last), reads
every sector back, and compares the whole head with the plan's result. Eject, unplug, reset with
Menu + Select. On a Mac: `write-sectors.mjs --device /dev/rdiskN --sector-size 512 --disk-bytes N`
under `sudo`, with Finder's iPod agent paused ([`MACOS.md`](MACOS.md)).

**H6: check.** Checklist section 10: About shows `1.3 GaryOS`; an old song plays; menus work; two
more resets; a folder copied into `Music` appears in Music > Songs after ejecting and plays. Report
anything else, including how long "Updating Library" showed. The owner decides whether to keep
GaryOS. First result, on the owner's converted (so empty) iPod: About shows `1.3 GaryOS`, three
generic tracks copied into `Music` were listed after ejecting, and an MP3 played
([`MACOS.md`](MACOS.md) has the rest).

**Undo** (checklist "Undo"): `write-sectors.mjs ... --restore`, then `--restore --write`. It
accepts every planned sector in any state the plan passes through, so it also undoes an interrupted
write, including one cut off inside a sector. The iPod's start code may rewrite its own directory
entries after a flash (iPod5.5Firm saw the hibernation entry cleared and `aupd`'s load address
set); the restore keeps those and says so. Every other byte must match the dump afterwards.
Expected: About shows `1.3`.

**Upgrade** (a newer build over an installed one; [`MACOS.md`](MACOS.md) section 8): the same rules,
with a fresh dump (the iPod writes to its head after an install) and `make-plan.mjs` given the
installed build and Apple's OSOS it was made from (`--installed-build`, `--stock-osos`). It accepts
only that build on the iPod and plans in place only: no image moves and the partition table stays,
326 sectors from `82bcfc6a…` to `11cbde3f…`, 385 to `da3dbee0…` (with photos), 792 to the
combined test build `eb382ad7…` (`--ui all --flac`, [`COMBINED-CHECKLIST.md`](COMBINED-CHECKLIST.md)).
Its `--restore` goes back to the installed build; undo that first before the install's own Undo.
Rehearsed on copies of the owner's head and in the emulator; not yet done on the iPod.

**Recovery** (checklist "If the iPod doesn't start"): reset, then Disk Mode (Select + Play/Pause at
the Apple logo), connect, Undo. Disk Mode runs from the NOR flash, which nothing here writes; on the
owner's iPod it served the backups, the conversion and the install, though its USB link resets under
sustained transfers. Last resort only with the owner: iTunes or Finder Restore, which erases the
iPod (Finder's brings back the Mac format) and may fail with a flash adapter.

## Open risks

- **The real layout.** Seen on the owner's iPod: Mac format, with no room for GaryOS until the
  conversion. Other iPods may differ; `inspect-head.mjs` stops on anything it does not understand,
  and both strategies the plan can pick were boot-rehearsed.
- **Sector size.** 512 on the owner's 5G, as reported in Disk Mode and accepted by the running
  firmware. 2048 is supported, rehearsed with boots on a 2048-byte drive with the 5.5G hardware
  setting, and gated by `--allow-2048-sectors`; a real 5.5G runs Apple's package 25, which this
  build does not accept.
- **The flash adapter.** Unknown model, 256 GB. In Disk Mode its USB link times out under sustained
  transfers ([`MACOS.md`](MACOS.md)); the double reads and read-backs turned that into delays, not
  errors. Connected normally it is fast and clean. Unwritten space that reads as `0xFF` counts as
  free.
- **Disk format.** Mac-formatted (HFS+) iPods stop in H2/H4; converting them erases the music
  volume ([`MACOS.md`](MACOS.md)).
- **Apple's bootloader** checks the OSOS checksum on a real boot; the emulator skips it. The plan
  sets length and checksum like Apple's directory and iPod5.5Firm's flasher do, and the owner's
  iPod booted the result.
- **AAC and Apple Lossless playback** and large libraries are untested on hardware (see the sync
  README). The reload after a USB session worked: songs copied in appeared after ejecting.
- **The upgrade build's new parts** (album art, the sync report and its notice, playlists) are
  tested on the host and in the emulator only. `copy-music.mjs`'s Apple Lossless files sync and
  list in the emulator, which cannot decode AAC or Apple Lossless, so their playback is untested.
- **The split main menu and Cover Flow** (`--ui all`,
  [`../ipod-video-ui/README.md`](../ipod-video-ui/README.md#hardware)) are tested in the emulator
  only: their speed, music playing alongside them and the half-width title bar are unproven on an
  iPod. Settings > Split Menu Off brings back Apple's main menu without reinstalling.
- **2048** (`--ui games`,
  [`../ipod-video-games/README.md`](../ipod-video-games/README.md#not-proven-on-hardware)) is tested
  in the emulator only: the Previous and Next buttons, its speed and its first save on the iPod's
  drive are unproven on an iPod.
