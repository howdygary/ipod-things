# Handoff: first hardware test of the iPod Video music folder sync

**State on 2026-12-17:** part 1 (read-only, H1 to H3) is ready and rehearsed on emulator and lab
drive images. Part 2 (H4 write plan, H5 write, restore) is being finished on this branch.
**Nothing has been read from or written to a real iPod.** The firmware this test installs is
[`../ipod-video-sync`](../ipod-video-sync/README.md); the owner's steps are in
[`OWNER-CHECKLIST.md`](OWNER-CHECKLIST.md); tool details are in [`README.md`](README.md).

## Kickoff prompt for an agent on the owner's machine

> Read `source/firmware/experiments/ipod-video-hardware/HANDOFF.md` on branch
> `howdygary-ipod-video-hardware-toolkit`, then `OWNER-CHECKLIST.md`. Walk me through part 1
> (H1 to H3). Open the iPod read-only only and write nothing to it. Stop after H3 and show me
> `inspect.json`.

## Rules

1. Part 1 only reads. `dump-head.mjs` is the only tool that opens the iPod's disk.
2. Never format or initialize the iPod's disk; cancel any Windows prompt offering to. Never use
   iTunes Restore or Update, write the NOR flash, run Rockbox's `ipodpatcher` or the RevisionOS
   installer.
3. If any check prints `Stopped:` or a value below is unexpected, stop and report it. Don't work
   around it.
4. Dumps stay outside the repository and off the iPod. Never commit, upload or paste their bytes.
5. Reports carry nothing identifying: no serial number, no iPod name, no paths with the user's
   name. `--list` and `inspect-head.mjs` print none of these.

## What changed from the marker handoff

[`../ipod-video-marker/HANDOFF.md`](../ipod-video-marker/HANDOFF.md) H2 and H3 assumed the
emulator's layout. These tools replace them:

- **2048-byte sectors.** Windows-formatted 5G iPods report 2048-byte logical sectors over USB
  (ipodpatcher logs from 32 MB and 64 MB 5G models, one with a flash adapter). The partition table
  counts in those units and the images start 0x800 into their slots. The tools accept 512 or 2048
  and prove the unit: Apple's header must be where partition 0 starts and a FAT32 boot sector with
  the same sector size where partition 1 starts. `virtual-disk.mjs --inspect` assumes 512 and
  misreads a 2048 dump ("Image 0 is not OSOS").
- **Up to 256 MiB**, not 64: measured firmware partitions are 64 MiB, about 125 MiB and 192 MiB.
- **The hibernation area.** Real iPods keep a `hibe` image after `aupd`: a 4 KiB boot page, a
  0x800-byte header and a copy of the RAM (32 MB on the 30 GB 5G). The iPod can clear its
  directory entry and leave the data. Inspection reserves it; no plan may write there.

## Part 1

**H1** is the owner's: checklist section 1. **Setup**: checklist sections 2 and 3 (Git and
Node.js only).

**H2.** `node "$hw\dump-head.mjs" --list` must show exactly one `=>` line: USB, MBR, 512 or 2048
bytes per sector. Then `node "$hw\dump-head.mjs" --disk N --out "$HOME\ipod-backup\ipod-head.img"`
must end with `Read the first X MiB twice; both reads match`, X between 16 and 256. Then the
second copy and its `True` hash check (checklist 4.4). Likely stops:

| Message | Meaning |
|---|---|
| `EPERM` or `EACCES` opening `\\.\PhysicalDriveN` | PowerShell is not elevated |
| `Mac-formatted iPods show as RAW` | HFS+ iPod; these tools handle Windows-formatted iPods only |
| `does the partition table count in N-byte sectors?` | The reported sector size does not match the disk's layout |
| `The two reads differ` | Cable, port or flash adapter unreliable. Retry once on another port; if it repeats, report it: it matters for part 2 |
| `reads at most 256 MiB` | A larger firmware partition than any measured; report it |

**H3.** `node "$hw\inspect-head.mjs" "$HOME\ipod-backup\ipod-head.img"`. Read it with the owner:

- `layoutUnderstood` must be `true` and `problems` empty.
- `osos.accepted` must be `true` (Apple 1.3, package 13). Package 25 is the 5.5G's firmware;
  `Unknown` means another version, a modified image or Rockbox. Either way, stop.
- `disk.sectorSize`: 2048 is expected; 512 is the emulator's.
- `hibernation`: `directory entry`, `cleared directory slot`, `data after the last image`, or
  `null`. Note which.
- `roomAfterOsos` and `largestFreeRuns`: the sync build (F2 candidate) is 0x19600 bytes longer than
  Apple's OSOS. With less room after OSOS, part 2 must move `rsrc` (5 MiB) into free space outside
  the hibernation area, or grow partition 0. Report both values.

Send the coordinator `inspect.json`, the `=>` line, and the About screen's Version and Model.

## Part 2 (next update of this branch)

The plan generator, `write-sectors.mjs` with `--restore`, the firmware build steps and the
recovery steps. The owner's PC needs Git, Node.js and LLVM-MinGW 23.1.4-20261020 (checklist,
last section): the firmware is built locally from Apple's IPSW because Apple's bytes can't be
distributed, and the pinned compiler makes the build byte-identical to the rehearsed one.
