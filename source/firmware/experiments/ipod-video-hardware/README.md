# iPod Video hardware toolkit (experimental)

Tools for the first on-device test of the [music folder sync](../ipod-video-sync/README.md) on a
5th-generation iPod Video. **Rehearsed on emulator and lab drive images only; nothing here has
touched a real iPod.** Start with [`HANDOFF.md`](HANDOFF.md) (agent) or
[`OWNER-CHECKLIST.md`](OWNER-CHECKLIST.md) (owner).

| Step | Tool | State |
|---|---|---|
| H2 | `dump-head.mjs`: read-only backup of LBA 0 up to the music volume, read twice | Ready |
| H3 | `inspect-head.mjs`: layout, firmware identity, hibernation area and free space of a dump | Ready |
| H4 | Write plan for the sync build | In progress |
| H5 | `write-sectors.mjs` with `--restore` | In progress |

Shared code: `disk-head.mjs` (byte sources, MBR, FAT32 and firmware-header checks, Windows disk
identification, output guards) and `firmware-layout.mjs` (the firmware partition's directory,
image base, checksums, hibernation area and free space). `fixtures.mjs` builds synthetic drives in
Apple's container format with made-up bytes for the tests.

## Why it differs from the marker handoff

- **Sector size.** Windows-formatted 5G iPods report 2048-byte logical sectors over USB; ipodpatcher
  prints `Sector size is 2048 bytes` for 32 MB and 64 MB 5G models, including one with a flash
  adapter ([ipodloader2's install guide](https://github.com/crozone/ipodloader2/blob/master/docs/INSTALL.md)),
  and Rockbox's iPod Video configuration sets `MAX_VIRT_SECTOR_SIZE 2048` ("larger sectors when
  accessed via USB"). The partition table counts in that unit and ipodpatcher puts image bytes one sector into each slot (image base 0x800). The
  emulator's drives use 512 and base 0x200. These tools take the unit from the operating system
  (or `--sector-size` for files) and prove it against the disk.
- **Head size.** iPod5.5Firm measured firmware partitions of 64 MiB, about 125 MiB and 192 MiB; the
  limit is 256 MiB.
- **Hibernation.** iPod5.5Firm found a `hibe` image after `aupd` on a real 5.5G and showed the
  iPod's start code can clear its directory entry while the stale image stays
  ([re/hibernation-restore.md](https://github.com/TheFauxDreamer/iPod5.5Firm/blob/main/re/hibernation-restore.md)).
  `firmware-layout.mjs` reserves the area from the entry, from a cleared slot, or from non-zero
  bytes after the last image (4 KiB boot page, 0x800-byte header, then 64 MB of RAM if it fits,
  else 32 MB, else the rest of the partition). Free space is whole sectors that are all zero and
  that no image, the directory or the hibernation area claims.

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

## Tests

```powershell
$hw = '.\source\firmware\experiments\ipod-video-hardware'
node --test "$hw\dump-head.test.mjs" "$hw\inspect-head.test.mjs"
```

They cover both sector sizes, refusals (Mac, GPT, exFAT, wrong partition types, extra partitions,
mismatched sector size, unsupported sector size, a table past the disk's end, a head over 256 MiB,
missing Apple header or FAT32), reads that differ, existing outputs, outputs inside the worktree,
on the iPod or on a device, Windows disk selection, hibernation entries, cleared slots and stale
data, unknown directory entries, checksum mismatches, an appended bootloader and a dump that no
longer matches its record.

## Rehearsal

On copies of drive images, never a device:

| Drive | Head | Result |
|---|---|---|
| Emulator drive (`ipod-boot make-disk`, Apple 1.3, 512-byte sectors, 2 GiB) | 16 MiB in 0.4 s | Both reads match and equal the drive's first 16 MiB; drive unchanged. Package 13, image base 0x200, no slack after `aupd`, 5,565 empty sectors before the music volume; `virtual-disk.mjs --inspect` agrees. |
| Lab drive from the same firmware: 2048-byte sectors, image base 0x800, 64 MiB partition 0, 32 MB `hibe` entry | 64 MiB in 2.5 s | Package 13, base 0x800, hibernation area reserved (`booting!` and `hotstuff` markers), 18.6 MiB free after it. `virtual-disk.mjs --inspect` misreads it, as expected. |
| The same with the `hibe` entry cleared | 64 MiB in 1.0 s | Same result, from the cleared slot. |

Existing outputs, outputs inside the worktree and a wrong `--sector-size` were refused.
