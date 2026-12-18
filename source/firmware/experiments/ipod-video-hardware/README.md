# iPod Video hardware toolkit (experimental)

Tools for the first on-device test of GaryOS: Apple's iPod Video firmware 1.3 with the
[music folder sync](../ipod-video-sync/README.md) added. **Rehearsed on emulator and lab drive
images only; nothing here has touched a real iPod.** Start with [`HANDOFF.md`](HANDOFF.md) (agent)
or [`OWNER-CHECKLIST.md`](OWNER-CHECKLIST.md) (owner).

| Step | Tool | What it does |
|---|---|---|
| H2 | `dump-head.mjs` | Read-only backup of LBA 0 up to the music volume, read twice |
| H3 | `inspect-head.mjs` | Layout, firmware identity, hibernation area and free space of a dump |
| H4 | `make-plan.mjs` | Puts the build into a copy of the dump and lists every sector that changes |
| H5 | `write-sectors.mjs` | Checks, then writes the plan; `--restore` undoes it |

Shared code: `disk-head.mjs` (byte sources, MBR, FAT32 and firmware-header checks, Windows disk
identification, output guards), `firmware-layout.mjs` (the firmware partition's directory, image
base, checksums, hibernation area and free space) and `osos-install.mjs` (where the larger OSOS
goes). `fixtures.mjs` builds synthetic drives in Apple's container format with made-up bytes.

## What real iPods look like, and why it matters

[`../ipod-video-marker/HANDOFF.md`](../ipod-video-marker/HANDOFF.md) planned against the emulator's
drives: 512-byte sectors, a firmware partition exactly as long as its images, nothing after them.
Real iPods differ:

- **Sector size.** Windows-formatted 5G iPods report 2048-byte logical sectors over USB:
  ipodpatcher prints `Sector size is 2048 bytes` for 32 MB and 64 MB 5G models, including one with a
  flash adapter ([ipodloader2's install guide](https://github.com/crozone/ipodloader2/blob/master/docs/INSTALL.md)),
  and Rockbox's iPod Video configuration sets `MAX_VIRT_SECTOR_SIZE 2048` ("larger sectors when
  accessed via USB"). The partition table counts in that unit and ipodpatcher puts image bytes one
  sector into each slot (image base 0x800). The tools take the unit from the operating system, or
  `--sector-size` for files, and prove it against the disk.
- **Partition size.** iPod5.5Firm measured firmware partitions of 64 MiB, about 125 MiB and
  192 MiB. The dump limit is 256 MiB.
- **Hibernation.** iPod5.5Firm found a `hibe` image after `aupd` on a real 5.5G and showed the
  iPod's start code can clear its directory entry while the stale image stays
  ([re/hibernation-restore.md](https://github.com/TheFauxDreamer/iPod5.5Firm/blob/main/re/hibernation-restore.md)).
  `firmware-layout.mjs` reserves the area from the entry, from a cleared slot, or from non-zero
  bytes after `aupd`: a 4 KiB boot page, a 0x800-byte header, then 64 MB of RAM if it fits, else
  32 MB, else the rest of the partition. Free space means whole sectors that are all zero and that
  no image, the directory or the hibernation area claims.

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
   512-byte sectors, no hibernation area and empty space where things move. This is what the
   emulator's drives need.

Anything else stops with "Not enough room" and the reasons.

## Guards

`dump-head.mjs` opens the disk with Node's `'r'` flag only, and:

- with `--disk N` (Windows), requires exactly one USB disk that identifies as an iPod, with an MBR
  and 512- or 2048-byte sectors (`Get-Disk`; serial number and unique ID are never queried);
- requires the `0x55AA` signature, partition 0 of type `0x00` and partition 1 of type `0x0B` or
  `0x0C`, nothing else, and stops with a specific message on a Mac (Apple Partition Map), GPT,
  exFAT or NTFS disk;
- requires Apple's header (banner, `]ih[`, format 3) where partition 0 starts and a FAT32 boot
  sector whose sector size equals the disk's where partition 1 starts;
- reads at most 256 MiB, in aligned 1 MiB chunks, twice; both passes, every chunk and the file read
  back must have the same SHA-256, and sector 0 is read again at the end;
- writes only new files (`.partial`, then the dump and `.json`), outside the Git worktree and off
  the iPod's own drive letters; a failed run leaves nothing behind;
- records sizes, sector size, partitions and hashes, but no serial number and no volume label
  (the iPod's name).

`inspect-head.mjs` checks the dump against its record (size, SHA-256, partition table) and prints a
report without paths. For 512-byte dumps it also includes `virtual-disk.mjs`'s own inspection.

`make-plan.mjs` stops unless:

- the dump matches its record, its MBR is a Windows-formatted iPod's and its layout is understood;
- the installed OSOS is Apple's package 13 (`f7b7670b…`);
- the build's report names this OSOS as its input and the new OSOS changes Apple's code only at the
  words the report lists (and, with `--expect-osos-sha256`, is byte-identical to the rehearsed one);
- the sectors are 512 bytes, or 2048 with `--allow-2048-sectors`;
- there is room (see above); a plan that touches LBA 0 also needs `--allow-partition-table`, writes
  LBA 0 last, and saves `lba0-original.bin`;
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
- requires every planned sector to be exactly as in the dump before applying, and writes nothing
  otherwise (an already-written plan is reported as such);
- requires `--allow-partition-table` and a matching `lba0-original.bin` for a plan with LBA 0, and
  `--allow-2048-sectors` for 2048-byte sectors;
- writes only the planned sectors, in the plan's order, opening disks write-through; reads each one
  back; flushes; then reads the whole head back and compares it with `after.img`'s hash;
- with `--restore`, accepts each sector in any state the plan passes through (so an interrupted
  write can be undone), writes the earlier states in reverse order, and requires the head to equal
  the dump afterwards.

## Tests

```powershell
$hw = '.\source\firmware\experiments\ipod-video-hardware'
node --test "$hw\dump-head.test.mjs" "$hw\inspect-head.test.mjs" "$hw\make-plan.test.mjs" "$hw\write-sectors.test.mjs"
```

Synthetic drives in both sector sizes cover:

- **Dumps:** refusals (Mac, GPT, exFAT, wrong partition types, extra partitions, mismatched or
  unsupported sector size, a table past the disk's end, a head over 256 MiB, missing Apple header
  or FAT32), reads that differ, existing outputs, outputs inside the worktree, on the iPod or on a
  device, and Windows disk selection.
- **Inspection:** hibernation entries, cleared slots and stale data, unknown directory entries,
  checksum mismatches and an appended bootloader.
- **Plans:** the three strategies, the LBA 0 flag and write order, unknown firmware, builds that
  differ from their report, no room (hibernation area, music volume, 2048-byte shift), a changed
  dump, a Mac dump and the size limit.
- **Writes:** check-only, apply, already applied, restore to the original bytes, a different or
  changed disk, mismatched or tampered plans, missing flags, and restore after a write interrupted
  in either stage.

## Rehearsal

Each run uses a copy of a drive image as the "iPod":

1. `dump-head.mjs`, then `inspect-head.mjs`.
2. `make-plan.mjs` with the F2 build (`2a06a6ca…`, five patch sites, 0x74f000 bytes).
3. `write-sectors.mjs`: check, then `--write`.
4. Boot a throwaway copy in the emulator with batch 1 of `make-samples.mjs` (generic names) in
   `Music`.
5. `--restore`, then boot the restored drive.

| Drive | Plan | Result |
|---|---|---|
| Emulator drive: `make-disk`, 512-byte sectors, partition 0 exactly 27,140 sectors | Shift: 10,768 sectors (5.3 MiB), LBA 0 grows partition 0 by 203 sectors; refused without `--allow-partition-table` | Written in 2 s. Synced 3 tracks; Songs listed them; an MP3 played to 0:02. Restore byte-identical (SHA-256 of all 2 GiB); stock About: `1.3`, 521 ATA commands as before |
| Real-like, 512-byte sectors: 64 MiB partition 0 with boot page and 32 MB `hibe` after `aupd`, music volume at 64 MiB | Move `rsrc` past the hibernation area: 8,842 sectors (4.3 MiB) in 2 stages, no LBA 0 | Written in 1 s. RetailOS loaded `rsrc` from its new place (menus drawn), synced 3 tracks, an MP3 played to 0:02. Restore byte-identical; stock About: `1.3` |
| Lab, 2048-byte sectors: image base 0x800, the same partition shape | Move `rsrc`: 2,232 sectors (4.4 MiB), no LBA 0 | Written and restored byte-identically. Not bootable in the emulator. |

Emulator caveat (from the F2 report): its player sometimes stalls at 0:00 depending on where files
sit on the drive. A run that moved FSInfo's next-free hint before the first boot stalled; the same
drive without that move played, frame for frame like the F2 suite.
