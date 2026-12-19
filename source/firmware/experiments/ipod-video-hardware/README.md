# iPod Video hardware toolkit (experimental)

Tools for the first on-device test of GaryOS: Apple's iPod Video firmware 1.3 with the
[music folder sync](../ipod-video-sync/README.md) added. Rehearsed on emulator and lab drive images,
then **installed on the owner's iPod on 2026-12-18 from a Mac** ([`MACOS.md`](MACOS.md)). Start
with [`HANDOFF.md`](HANDOFF.md) (agent) or [`OWNER-CHECKLIST.md`](OWNER-CHECKLIST.md) (owner, on
Windows).

| Step | Tool | What it does |
|---|---|---|
| H2 | `dump-head.mjs` | Read-only backup of LBA 0 up to the music volume, read twice |
| H3 | `inspect-head.mjs` | Layout, firmware identity, hibernation area and free space of a dump |
| H4 | `make-plan.mjs` | Puts the build into a copy of the dump and lists every sector that changes |
| H5 | `write-sectors.mjs` | Checks, then writes the plan; `--restore` undoes it |
| Mac format only | `apm-to-mbr.mjs` | Builds a Windows-format disk start from a Mac-format dump, and finds the end of a fresh FAT32 image's structures ([`MACOS.md`](MACOS.md)) |

## Mac-formatted iPods: read-only support

H2 and H3 also handle a bounded Apple Partition Map (APM) with one `Apple_MDFW` firmware partition
and one `Apple_HFS` data partition. `dump-head.mjs --list` still identifies the USB iPod first;
then use the same `--disk N --out ...` command as for a Windows-formatted iPod. Windows may call
an APM disk either MBR or RAW; the reader determines the format from the disk, not that label.
Do not initialize or format a RAW disk.

The reader checks the `ER` driver descriptor and every `PM` entry (at most 64), big-endian block
counts, bounds, alignment, overlaps, partition order and Apple's firmware header. It checks a
native HFS, HFS+ or HFSX volume header at data-partition offset 1024 without decoding its name.
Wrapped HFS+, unknown partition types, duplicate firmware/data partitions and unsupported layouts
stop rather than being guessed. APM block sizes and USB sector sizes of 512 or 2048 bytes are
recognized when all partition boundaries are aligned to the USB sector size.

The dump still ends **before** the music volume, is at most 256 MiB, and must match across two
reads and a file read-back. The copied map must equal the initially inspected map, and the live
layout and volume-header geometry are checked again before keeping the dump. Names in the map
remain private inside the backup; names, serial numbers and paths are not included in the report.
The only reads inside the data partition are a bounded volume-header probe (2048 bytes).

`inspect-head.mjs` reports the map type, filesystem and firmware images. Its independent marker
tool cross-check is explicitly unavailable for APM. **This is not HFS filesystem access, a music
backup, or GaryOS installation support.** GaryOS's current music sync and write planner require
MBR/FAT32. Mac dumps are refused by the planner and writer even with override flags; do not install
the FAT32-specific build onto an HFS volume. The way from Mac format to an install is a conversion to
Windows format that erases the music volume: `apm-to-mbr.mjs` and the steps in
[`MACOS.md`](MACOS.md), only with the owner's approval.

Format references: [Rockbox's iPod partition reader](https://github.com/Rockbox/rockbox/blob/master/utils/ipodpatcher/ipodpatcher.c)
and [Apple TN1150](https://developer.apple.com/library/archive/technotes/tn/tn1150.html).
APM coverage uses synthetic drives and one real iPod: the owner's, backed up from macOS with
`--device /dev/rdiskN` on 2026-12-18.

Shared code: `disk-head.mjs` (byte sources, MBR, FAT32 and firmware-header checks, Windows disk
identification, output guards), `firmware-layout.mjs` (the firmware partition's directory, image
base, checksums, hibernation area and free space) and `osos-install.mjs` (where the larger OSOS
goes). `fixtures.mjs` builds synthetic drives in Apple's container format with made-up bytes.

## What real iPods look like, and why it matters

[`../ipod-video-marker/HANDOFF.md`](../ipod-video-marker/HANDOFF.md) planned against the emulator's
drives: 512-byte sectors, a firmware partition exactly as long as its images, nothing after them.
Real iPods differ:

- **Sector size.** Apple's firmware 1.3 picks its logical sector size from the hardware: 2048 bytes
  only on 5.5G hardware (Gestalt `0x000B0011` or later), 512 on the original 5G (`0x000B0005`), as
  the port session traced in OSOS (`0x2657c8`). A 5G such as the PA002LL therefore most likely
  reports 512-byte sectors, and its IPSW-13 layout only works at 512; the owner's does, in Disk
  Mode on a Mac. ipodpatcher's
  `Sector size is 2048 bytes` logs
  ([ipodloader2's install guide](https://github.com/crozone/ipodloader2/blob/master/docs/INSTALL.md))
  call 5G and 5.5G alike "Video (aka 5th Generation)", and Rockbox's iPod Video configuration sets
  `MAX_VIRT_SECTOR_SIZE 2048` for the larger sectors seen over USB. With 2048, the partition table
  counts in that unit and image bytes start one sector into each slot (image base 0x800). The tools
  take the unit from the operating system, or `--sector-size` for files, prove it against the disk,
  and write 2048-byte sectors only with `--allow-2048-sectors`.
- **Image lookup.** OSOS's image locator (`0xc6100`) reads an image at partition + `devOffset` + one
  sector and fails unless `devOffset` and the length are whole sectors. Plans keep that true for
  every image they move or resize.
- **Partition size.** The emulator's authors found partition 0 on a real iPod exactly as long as
  its images, with the music volume at 16 MiB; iPod5.5Firm measured firmware partitions of 64 MiB,
  about 125 MiB and 192 MiB. The owner's Mac-formatted 5G had 64 MiB: its images, a 32 MiB
  hibernation area and old data, with no blank run near 5 MiB. The dump limit is 256 MiB.
- **Hibernation.** iPod5.5Firm found a `hibe` image after `aupd` on a real 5.5G and showed the
  iPod's start code can clear its directory entry while the stale image stays
  ([re/hibernation-restore.md](https://github.com/TheFauxDreamer/iPod5.5Firm/blob/main/re/hibernation-restore.md)).
  `firmware-layout.mjs` reserves the area from the entry, from a cleared slot, or from data after
  `aupd`: a 4 KiB boot page, a 0x800-byte header, then 64 MB of RAM if it fits, else 32 MB, else the
  rest of the partition. Free space means whole sectors that are all 0x00 or all 0xFF (erased flash
  often reads 0xFF) and that no image, the directory or the hibernation area claims.

## Where the larger OSOS goes

The sync build's OSOS is 0x19600 bytes (103,936) longer than Apple's, and Apple's layout leaves no
room after OSOS. `osos-install.mjs` picks the first that fits:

1. **In place**, if the new OSOS ends before `rsrc` (not the case for this build).
2. **Move `rsrc`**: copy `rsrc` (5 MiB) into free space in partition 0, then let OSOS grow into its
   old place. `aupd`, the hibernation area and the partition table stay as they are. iPod5.5Firm
   moves `rsrc` this way on real 5.5G iPods; RetailOS finds `rsrc` through the directory. Two
   stages, each written directory-last, so an interrupted write leaves either Apple's firmware with
   `rsrc` moved or the new firmware, apart from the last few sectors.
3. **Shift**: `../ipod-video-marker/virtual-disk.mjs` moves `rsrc` and `aupd` up and grows partition
   0 into empty sectors before the music volume, which rewrites the partition table. Only with
   512-byte sectors, no hibernation area and empty space where things move. This is what an
   exact-fit partition 0 needs: the emulator's drives, and the real iPod its authors measured.
   `make-plan.mjs` prints such a plan but saves it only with `--allow-partition-table`.

Anything else stops with "Not enough room" and the reasons.

## Guards

`dump-head.mjs` opens the disk with Node's `'r'` flag only, and:

- with `--disk N` (Windows), requires exactly one USB disk that identifies as an iPod and 512- or
  2048-byte sectors (`Get-Disk`; serial number and unique ID are never queried);
- requires the `0x55AA` signature, partition 0 of type `0x00` and partition 1 of type `0x0B` or
  `0x0C`, nothing else, on MBR disks; Mac APM disks follow the read-only rules above.
  GPT, exFAT and NTFS disks stop;
- requires Apple's header (banner, `]ih[`, format 3) at the firmware partition and either a FAT32
  boot sector whose sector size equals the disk's, or an HFS-family volume header for APM;
- reads at most 256 MiB, in aligned 1 MiB chunks, twice; both passes, every chunk and the file read
  back must have the same SHA-256, and sector 0 is read again at the end;
- writes only new files (`.partial`, then the dump and `.json`), outside the Git worktree and off
  the iPod's own drive letters; a failed run leaves nothing behind;
- records sizes, sector size, partitions and hashes, but no serial number and no volume label
  (the iPod's name).

`inspect-head.mjs` checks the dump against its record (size, SHA-256, partition table) and prints a
report without paths. It also includes `virtual-disk.mjs`'s own inspection as a cross-check.

`apm-to-mbr.mjs` never opens a device; it writes one new file (outside the Git worktree, never
replacing anything) or prints a number. It:

- requires a Mac-format dump that matches its record, 512-byte sectors and Apple's firmware header;
- puts the FAT32 partition on a whole MiB after Apple's firmware partition, within the 256 MiB the
  toolkit reads and the disk's end, and copies that partition byte for byte to the same sector;
- zeros the APM map and everything it adds, and reads its MBR back as an iPod's before returning;
- with `--fat32-end`, requires the image's MBR and FAT32 boot sector to agree (hidden sectors, length),
  the root directory to be the first cluster, both FATs to be identical with nothing allocated past
  the root directory, and that directory to hold at most a volume label: a volume that was mounted
  or written is refused, since its new clusters would be missing from the cut.

`make-plan.mjs` stops unless:

- the dump matches its record, its MBR is a Windows-formatted iPod's and its layout is understood;
- the installed OSOS is Apple's package 13 (`f7b7670b…`), or, for an upgrade
  (`--installed-build OLD_BUILD --stock-osos package-13.osos.bin`), byte for byte the old build's
  OSOS, with both builds checked as builds of that stock OSOS (`f7b7670b…`);
- the build's report names this OSOS as its input and the new OSOS changes Apple's code only at the
  words the report lists (and, with `--expect-osos-sha256`, is byte-identical to the rehearsed one);
- the sectors are 512 bytes, or 2048 with `--allow-2048-sectors`;
- there is room (see above); a plan that touches LBA 0 also needs `--allow-partition-table`, writes
  LBA 0 last, and saves `lba0-original.bin`. An upgrade is planned in place only: the new OSOS must
  end before the next image, so nothing moves and the partition table is untouched;
- every changed sector is LBA 0 or inside partition 0, and the plan is at most 32 MiB.

Each stage is read back before the plan is saved: OSOS has the new hash, every other image's bytes
are unchanged (only `rsrc`, or with shift `rsrc` and `aupd`, may move), the hibernation area is
untouched, nothing outside LBA 0 and partition 0 changed, and the partition table changed at most
in partition 0's length. The plan folder holds `plan.json` (each step's LBA, stage and old and new
SHA-256), `old-sectors.bin`, `new-sectors.bin`, `after.img` with a record for `inspect-head.mjs`,
and `lba0-original.bin` when needed.

`write-sectors.mjs` only checks unless given `--write`. It:

- checks the plan's files against `plan.json`, and its first-stage sectors against the dump;
- requires the disk's size, sector size and sector 0 to match the dump (on Windows, the same
  one-iPod check as `dump-head.mjs`);
- before applying, requires the whole head to equal the dump, except the hibernation area, which the
  iPod rewrites itself; anything else that changed since the backup stops it with nothing written
  (an already-written plan is reported as such);
- requires `--allow-partition-table` and a matching `lba0-original.bin` for a plan with LBA 0, and
  `--allow-2048-sectors` for 2048-byte sectors;
- writes only the planned sectors, in the plan's order, opening disks write-through; reads each one
  back; flushes; then reads the whole head back and compares it with the plan's result;
- with `--restore`, requires every sector the plan never writes to equal the dump and every planned
  sector to be in a state the plan passes through, so an interrupted write can be undone. One sector
  may be torn if it is the one being written when the write stopped. In the directory it keeps the
  fields the iPod may rewrite after a flash (the hibernation slot and `aupd`'s id and load addresses,
  as iPod5.5Firm observed) rather than recreating a hibernation entry. Afterwards the head must
  equal the dump apart from those.

## Tests

```powershell
$hw = '.\source\firmware\experiments\ipod-video-hardware'
node --test "$hw\dump-head.test.mjs" "$hw\inspect-head.test.mjs" "$hw\make-plan.test.mjs" "$hw\write-sectors.test.mjs" "$hw\apm-to-mbr.test.mjs"
```

Synthetic drives in both sector sizes cover:

- **Dumps:** refusals (Mac, GPT, exFAT, wrong partition types, extra partitions, mismatched or
  unsupported sector size, a table past the disk's end, a head over 256 MiB, missing Apple header
  or FAT32), reads that differ, existing outputs, outputs inside the worktree, on the iPod or on a
  device, and Windows disk selection.
- **Inspection:** hibernation entries, cleared slots and stale data, unknown directory entries,
  checksum mismatches and an appended bootloader.
- **Mac read-only:** APM/HFS, HFS+ and HFSX in both sector sizes; bad map counts, signatures,
  bounds, overlaps, types, volume geometry, metadata changing before or during a dump; refusal
  to plan, apply or restore an APM write, even with both override flags.
- **Plans:** the three strategies, the LBA 0 flag and write order, unknown firmware, builds that
  differ from their report, no room (hibernation area, music volume, 2048-byte shift), a changed
  dump, a Mac dump and the size limit; an upgrade from an installed build in place, with `rsrc`,
  `aupd` and the hibernation area unmoved and the directory last, and refused upgrades: no
  installed build given, an iPod running another build, a build that differs from its report, a
  stock OSOS that is not Apple's baseline, a new OSOS that would not fit in place.
- **Writes:** check-only, apply, already applied, restore to the original bytes, a different or
  changed disk, mismatched or tampered plans, missing flags, free space that reads as `0xFF`, the
  hibernation area changing between steps, the iPod rewriting its own directory fields, and restore
  after a write interrupted before or after either stage's directory write or torn inside a
  2048-byte sector.
- **Mac-format conversion:** a Mac dump becomes an MBR head with the firmware unchanged and the
  added space free, which the toolkit then dumps and inspects as a Windows-format iPod it can plan
  for; tampered and Windows-format dumps, 2048-byte sectors and FAT32 starts that are not whole MiB,
  inside the firmware partition or past the disk are refused; the cut ends after an empty FAT32's
  root directory, and used clusters, entries in the root directory, a moved root directory, a wrong
  hidden-sector count or differing FATs are refused.

## Rehearsal

Each run uses a copy of a drive image as the "iPod":

1. `dump-head.mjs`, then `inspect-head.mjs`.
2. `make-plan.mjs` with the GaryOS build (`82bcfc6a…`, six patch sites, 0x74f000 bytes) and
   `--expect-osos-sha256`.
3. `write-sectors.mjs`: check, then `--write`; the head must equal the plan's `after.img`, and
   writing again is refused as already written.
4. Boot throwaway copies in the emulator: Settings > About, then batch 1 of `make-samples.mjs`
   (generic names) in `Music`: Artists, Albums, Songs, play.
5. `--restore`, then boot the restored drive: Settings > About.

| Drive | Plan | Result |
|---|---|---|
| Emulator drive: `make-disk`, 512-byte sectors, partition 0 exactly 27,140 sectors, 5G hardware | Shift: 10,769 sectors (5.3 MiB) including LBA 0, which grows partition 0 by 203 sectors. Printed but not saved without `--allow-partition-table` | About: `1.3 GaryOS`. Synced 3 tracks; Songs listed them; an MP3 played to 0:02. Restore byte-identical (SHA-256 of all 2 GiB); About: `1.3`, 521 ATA commands as before |
| Real-like, 512-byte sectors: 64 MiB partition 0 with boot page and 32 MB `hibe` after `aupd`, music volume at 64 MiB | Move `rsrc` past the hibernation area: 8,843 sectors (4.3 MiB) in 2 stages, no LBA 0 | About: `1.3 GaryOS`; RetailOS loaded `rsrc` from its new place. Synced 3 tracks; Songs listed them. The player stalled at 0:00 with this library (caveat below); with only its two MP3s an MP3 played to 0:03. Restore byte-identical; About: `1.3` |
| The port session's 2048-byte drive (`drive-2048.mjs`, 5.5G hardware via `--rdval=0x4001591c=0x000b0011`): image base 0x800, 64 MiB partition 0, 32 MB `hibe` | Move `rsrc`: 2,233 sectors (4.4 MiB), no LBA 0, with `--allow-2048-sectors` | About: `1.3 GaryOS`. Synced 3 tracks; Songs listed them. The player stalled at 0:00 with this library; with one folder name a character longer, one MP3 played to its end and the next advanced. Restore byte-identical; About: `1.3` |

The F2 build (`2a06a6ca…`) passed the same three rehearsals earlier, playing an MP3 on each.

On the owner's iPod (real hardware, 2026-12-18, from macOS): converted from Mac format first, then
rehearsed on a sparse, iPod-sized copy of the converted layout (move `rsrc`, 8,843 sectors, no LBA 0;
write and restore byte-identical), then installed with the same plan. About: `1.3 GaryOS`. Batch 1
of `make-samples.mjs` copied into `Music` was listed after ejecting, and an MP3 played. Details,
including the Disk Mode USB resets the double reads and read-backs absorbed, are in
[`MACOS.md`](MACOS.md).

Upgrades (`--installed-build`, `--stock-osos`), rehearsed from a full-size sparse copy of the owner's
head after that install and on a 4 GiB emulator drive made from it: `82bcfc6a…` to the album art
build `d3d91eb4…` is one in-place stage of 302 sectors, to `11cbde3f…` (album art, sync report,
playlists) 326 sectors, to `da3dbee0…` (photos too) 385, and to the combined test build
`eb382ad7…` (`--ui all --flac`) 792. Each wrote and read back as planned, and
`--restore` brought the installed head back byte for byte. The upgraded drives boot in the emulator
with About `1.3 GaryOS` and the new features working ([`MACOS.md`](MACOS.md) section 8, the sync
README, [`COMBINED-CHECKLIST.md`](COMBINED-CHECKLIST.md)).

Emulator caveat (from the F2 report): the emulator's player sometimes stalls at 0:00 depending on
where files sit on the drive and in memory, whatever the firmware. Here a moved FSInfo hint, a
144-byte larger payload or a one-character folder name flipped it either way, and every stall was
at 0:00 with the songs listed and the database written.
