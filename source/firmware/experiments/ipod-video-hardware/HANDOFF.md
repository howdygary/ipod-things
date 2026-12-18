# Handoff: first hardware test of GaryOS on the iPod Video

GaryOS is Apple's firmware 1.3 for the 5G iPod Video (package 13) plus the
[music folder sync](../ipod-video-sync/README.md), with Settings > About showing `1.3 GaryOS`.
This toolkit installs it on the owner's iPod and undoes it. **Everything here is rehearsed on
emulator and lab drive images only; nothing has been read from or written to a real iPod.** The
owner's own steps are [`OWNER-CHECKLIST.md`](OWNER-CHECKLIST.md); tool details and guards are in
[`README.md`](README.md).

## Kickoff prompt for an agent on the owner's machine

> Read `source/firmware/experiments/ipod-video-hardware/HANDOFF.md` on branch
> `howdygary-ipod-video-hardware-toolkit`, then `OWNER-CHECKLIST.md`. Walk me through part 1
> (H1 to H3) if it isn't done, then part 2. Open the iPod read-only until I approve the plan that
> H4 prints. Write nothing else, and stop at any failed check.

## Rules

1. Only `write-sectors.mjs` writes to the iPod, only with a plan the owner approved, and only after
   its check (without `--write`) passed on the connected iPod.
2. Never format or initialize the iPod's disk; cancel any Windows prompt offering to. Never use
   iTunes Restore or Update, write the NOR flash, run Rockbox's `ipodpatcher` or the RevisionOS
   installer.
3. If any check prints `Stopped:` or a value below is unexpected, stop and report it. Don't work
   around it, and don't add `--allow-partition-table` or `--allow-2048-sectors` on your own.
4. Private files stay in `%USERPROFILE%\ipod-backup` and its second copy: never in the repository,
   on the iPod, or uploaded. Reports carry no serial number, iPod name or user paths.

## The target iPod (owner-reported, unverified)

Rear A1136, About model PA002LL (an original 30 GB 5G, normally 32 MB of RAM), Apple software 1.3,
stock firmware. The drive was replaced by a flash adapter of about 128 GB. Expected, not yet seen:
**512-byte sectors** (firmware 1.3 picks 2048 only on 5.5G hardware, and the 5G's IPSW-13 layout
only works at 512), Windows (FAT32) format, and partition 0 either exactly as long as its images
(then the plan grows it) or larger, with a hibernation area after `aupd` (then the plan moves
`rsrc`). Part 1 measures all of this.

## Part 1: read-only (H1 to H3)

H1 is the owner's (checklist section 1); setup is Git and Node.js only (sections 2 and 3).

**H2.** `node "$hw\dump-head.mjs" --list` must show exactly one `=>` line: USB, MBR, 512 or 2048
bytes per sector. Then `node "$hw\dump-head.mjs" --disk N --out "$HOME\ipod-backup\ipod-head.img"`
must end with `Read the first X MiB twice; both reads match`, X between 16 and 256, followed by the
second copy and its `True` hash check. Likely stops:

| Message | Meaning |
|---|---|
| `EPERM` or `EACCES` opening `\\.\PhysicalDriveN` | PowerShell is not elevated |
| `Mac-formatted iPods show as RAW` | HFS+ iPod; these tools handle Windows-formatted iPods only |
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
23.1.4-20261020 by winget, and check `clang --version`. No Rust, emulator or iTunes.

**H4: build and plan, offline.** Checklist sections 7 and 8.

- `iPod_13.1.3.ipsw` must hash to `66AAD071…6CB7`, its OSOS to `F7B7670B…6EA7`, and the GaryOS
  build's `osos-vsync.bin` to
  `82BCFC6A378215F57EE282AE8D79725F8A9E9A1C91254507F19833673CA4E7D4` (7,663,616 bytes). A
  different build hash means a different compiler or source; stop.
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
Menu + Select.

**H6: check.** Checklist section 10: About shows `1.3 GaryOS`; an old song plays; menus work; two
more resets; a folder copied into `Music` appears in Music > Songs after ejecting and plays. Report
anything else, including how long "Updating Library" showed. The owner decides whether to keep
GaryOS.

**Undo** (checklist "Undo"): `write-sectors.mjs ... --restore`, then `--restore --write`. It
accepts every planned sector in any state the plan passes through, so it also undoes an interrupted
write, including one cut off inside a sector. The iPod's start code may rewrite its own directory
entries after a flash (iPod5.5Firm saw the hibernation entry cleared and `aupd`'s load address
set); the restore keeps those and says so. Every other byte must match the dump afterwards.
Expected: About shows `1.3`.

**Recovery** (checklist "If the iPod doesn't start"): reset, then Disk Mode (Select + Play/Pause at
the Apple logo), connect, Undo. Disk Mode runs from the NOR flash, which nothing here writes; it is
not yet verified on this unit. Last resort only with the owner: iTunes Restore, which erases the
iPod and may fail with a flash adapter.

## Open risks

- **The real layout.** iTunes' layout on this iPod (partition 0's size, a hibernation entry, the
  gap before the music volume) has not been seen. `inspect-head.mjs` stops on anything it does not
  understand, and both strategies the plan can pick were boot-rehearsed.
- **Sector size.** 512 is expected. 2048 is supported, rehearsed with boots on a 2048-byte drive
  with the 5.5G hardware setting, and gated by `--allow-2048-sectors`; a real 5.5G runs Apple's
  package 25, which this build does not accept. Whether the NOR's Disk Mode reports the same sector
  size as the running firmware is unverified; if it differs, `write-sectors.mjs` refuses and Undo
  must run with the firmware booted.
- **The flash adapter.** Unknown model. The dump reads twice and every write is read back, so a
  flaky adapter stops rather than corrupts. Unwritten space that reads as `0xFF` counts as free.
- **Disk format.** Mac-formatted (HFS+) iPods are not supported; they stop in H2.
- **Apple's bootloader** checks the OSOS checksum on a real boot; the emulator skips it. The plan
  sets length and checksum like Apple's directory and iPod5.5Firm's flasher do.
- **AAC and Apple Lossless playback**, the reload after disk mode and large libraries on this
  hardware are untested (see the sync README).
