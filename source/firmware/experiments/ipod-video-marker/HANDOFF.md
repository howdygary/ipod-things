# Handoff: getting the iPod Video markers onto real hardware

**State on 2026-12-17:** M1a and M1b work in an emulator. **Nothing has been
read from or written to a real iPod.** This file is for the next machine — one
the iPod can be plugged into — and for an agent working there. Design and
evidence are in [README.md](README.md).

## Kickoff prompt for the next agent

> Continue the experimental iPod Video work on branch
> `howdygary-ipod-video-port-feasibility`. Read
> `source/firmware/experiments/ipod-video-marker/HANDOFF.md`, then `README.md`.
> Do H0 (no iPod needed). After I confirm H1, do H2 to H4. Open the iPod
> read-only only. Stop after H4 and show me the write plan; write nothing to the
> iPod until I approve that plan.

## Where things stand

| Commit | Content |
|---|---|
| `aa79a4d` | First M1a (draw-pointer hook). Superseded: in the emulator its text was clipped. |
| `1c156ed` | First M1b (same hook). Superseded for the same reason. |
| `2834bd9` | Both markers hook the About version formatter's only call; `virtual-disk.mjs`; emulator results. |
| This handoff | `HANDOFF.md`, `virtual-disk.mjs --inspect`, `emulator-windows.patch`. |
| `1e9ed3c` | 2048-byte sector drives: `drive-2048.mjs`, `emulator-2048.patch`, a unit-aware `virtual-disk.mjs`. |
| GaryOS rename | The markers say GaryOS and read `GaryOS\hello.txt`; the hashes below are the renamed builds. |

| Item | Value |
|---|---|
| Accepted input | OSOS from Apple `iPod_13.1.3.ipsw` (package 13): 7,559,680 bytes, SHA-256 `f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7` |
| Patch | `bl 0x9ee70` at `0x1e8a94` becomes a call to the payload at `0x7358d0` |
| M1a | Same size. OSOS SHA-256 `e5a6eada51f68d3e2b2ec8de6b587dba360971402d1c9fb2239ba61ece1443c1`. Changes **3 disk sectors** on the stock layout. |
| M1b | 1,536 bytes longer. OSOS SHA-256 `a3729ce1107a7e7de970b1892d4af41edeaddc1a0f5b0cfd7b645245e0e2d062`. Changes 10,615 sectors on the emulator's layout, including the partition table. |

Files in this directory: `build.mjs` (guarded recipe), `marker.c` and
`file-marker.c` (payloads) with native tests, `virtual-disk.mjs` (edits copies
of drive images; `--inspect` reports a layout), `drive-2048.mjs` (builds a
5.5G-style emulator drive), `emulator-windows.patch`, `emulator-2048.patch`,
and `README.md`.

**Never commit, upload or share** Apple IPSWs or OSOS, patched images, iPod
dumps, emulator drives or screenshots. Keep them outside the repository. The
earlier session's private reports and drives stay on the previous machine; all
of them can be regenerated below.

## The target iPod (owner-reported, unverified)

- Back: A1136. Settings > About: model PA002LL, version 1.3. Stock Apple
  firmware; boots and plays normally.
- PA002LL matches an original white 30 GB 5G, normally with 32 MB of RAM. Not
  verified on this unit.
- The hard drive was replaced with a flash adapter of roughly 128 GB (model and
  exact capacity unknown).
- Unknown: the installed firmware package (13, 20 or 25), logical sector size
  (expected 512 bytes: firmware 1.3 uses 2048 only on 5.5G hardware),
  Windows (FAT32/MBR) versus Mac (HFS+) format, partition layout, and whether
  Rockbox was ever installed.

## Rules

1. Open the iPod's disk read-only until H5 is approved.
2. Every write needs the owner's explicit approval for that specific plan. It
   must check each target sector before writing and read it back afterwards.
3. Never write the iPod's NOR flash, run Apple's updater, use iTunes Restore or
   Update, or format or initialize the disk. Dismiss any Windows prompt offering
   to format or initialize it.
4. Don't use the RevisionOS installer; it is for the iPod Classic.
5. If any check fails, stop and report. Don't work around it.

## H0: Reproduce without the iPod

### Tools

Windows (verified with these versions):

```powershell
winget install --id Git.Git -e
winget install --id OpenJS.NodeJS.LTS -e
winget install --id Rustlang.Rustup -e
winget install --id MartinStorsjo.LLVM-MinGW.UCRT -e --version 23.1.4-20261020
```

Open a new terminal afterwards so `node`, `clang` and `cargo` are on PATH (if
`cargo` is still missing, add `$HOME\.cargo\bin`). Rust's default Windows
toolchain links with the Visual Studio C++ build tools; install them if `cargo`
reports a missing `link.exe`. The hashes above come from that exact LLVM build
(clang 23.1.4). Another version may emit different but valid bytes. In that
case, review `disassembly.txt` against the README and rerun the emulator before
trusting it.

macOS and Linux (not tested): Git, Node.js 20 or later, Rust via rustup, and
`clang`, `ld.lld`, `llvm-objcopy`, `llvm-objdump` and `llvm-readelf` on PATH
(Homebrew `llvm` and `lld`, or apt `clang lld llvm`). Drop `.exe` from the
commands below, and use `unzip` on Linux in place of `tar`.

### Firmware and builds

Apple still serves this package. It is copyrighted; keep it private.

```powershell
$work = "$HOME\ipod-work"            # everything private lives here, outside the repository
New-Item -ItemType Directory -Force $work | Out-Null
Set-Location $work
git clone -b howdygary-ipod-video-port-feasibility https://github.com/howdygary/ipod-things.git
$d = "$work\ipod-things\source\firmware\experiments\ipod-video-marker"

$ProgressPreference = 'SilentlyContinue'
Invoke-WebRequest https://secure-appldnld.apple.com/iPod/SBML/osx/bundles/061-2965.20080313.R45jT/iPod_13.1.3.ipsw -OutFile iPod_13.1.3.ipsw
if ((Get-FileHash iPod_13.1.3.ipsw).Hash -ne '66AAD071F960061DCFBDFE69773A698A59B9635C18BA9CB4478F57FD69306CB7') { throw 'Unexpected IPSW' }
tar -xf iPod_13.1.3.ipsw Firmware-13.6.3
node -e "const fs=require('node:fs');fs.writeFileSync(process.argv[2],fs.readFileSync(process.argv[1]).subarray(0x4600,0x73a000),{flag:'wx'});" Firmware-13.6.3 package-13.osos.bin
if ((Get-FileHash package-13.osos.bin).Hash -ne 'F7B7670BAFD1D6AC45EFFA00B4D314550C030218A953468CFC6057D6D80E6EA7') { throw 'Unexpected OSOS' }

node --test "$d\build.test.mjs" "$d\virtual-disk.test.mjs" "$d\drive-2048.test.mjs"
clang -std=c11 -O2 -Wall -Wextra -Werror "$d\marker.c" "$d\marker.test.c" -o marker-test.exe
.\marker-test.exe; if ($LASTEXITCODE) { throw 'M1a native test failed' }
clang -std=c11 -O2 -Wall -Wextra -Werror "$d\file-marker.c" "$d\file-marker.test.c" -o file-marker-test.exe
foreach ($case in 0..16) { .\file-marker-test.exe $case; if ($LASTEXITCODE) { throw "M1b case $case failed" } }

node "$d\build.mjs" --input package-13.osos.bin --output-dir m1a
node "$d\build.mjs" --variant file --input package-13.osos.bin --output-dir m1b
(Get-FileHash m1a\patched.osos.bin).Hash   # E5A6EADA...
(Get-FileHash m1b\patched.osos.bin).Hash   # A3729CE1...
```

### Emulator

[siggifly/ipod-emulator](https://github.com/siggifly/ipod-emulator) is a
third-party GPL-3.0 project. Its `arm7tdmi` and `ipod-machine` crates have no
crates.io dependencies, so a two-crate workspace builds without registry
access. The full workspace also pulls in about 350 crates for its GUI, which
does not compile on Windows at this commit. On Linux or macOS with crates.io
access, the full workspace may also build the `ipod-emulator` window (not
tested).

```powershell
Set-Location $work
git clone https://github.com/siggifly/ipod-emulator.git
git -C ipod-emulator checkout 561457307a90622fa24224b55b8325ec5450382c
git -C ipod-emulator apply "$d\emulator-windows.patch"   # Windows only
New-Item -ItemType Directory emu\tools | Out-Null
Copy-Item -Recurse ipod-emulator\tools\arm7tdmi, ipod-emulator\tools\ipod-machine emu\tools
@'
[workspace]
resolver = "2"
members = ["tools/arm7tdmi", "tools/ipod-machine"]

[workspace.package]
version = "0.5.0"

[profile.release]
opt-level = 3
lto = "thin"
codegen-units = 1
'@ | Set-Content emu\Cargo.toml
cargo build --release --manifest-path emu\Cargo.toml -p ipod-machine
if ($LASTEXITCODE) { throw 'Emulator build failed' }
$bin = "$work\emu\target\release"

# A deliberately fake identity, and drives built from the package-13 IPSW.
& "$bin\ipod-boot.exe" make-nor --model A002 --serial DEMODEMO001 --guid 000A270000000001 synthetic-nor.bin
& "$bin\ipod-boot.exe" make-disk iPod_13.1.3.ipsw stock.img 4194304
node "$d\virtual-disk.mjs" --disk stock.img --osos m1a\patched.osos.bin --output m1a.img
node "$d\virtual-disk.mjs" --disk stock.img --osos m1b\patched.osos.bin --output m1b.img
New-Item -ItemType Directory sample\GaryOS | Out-Null
Set-Content sample\GaryOS\hello.txt 'Hello GaryOS' -NoNewline -Encoding ascii
& "$bin\ipod-boot.exe" put-files m1b.img sample

# Boots a throwaway copy, opens Settings > About, and prints the final screen's PNG.
$wheel = '@6s:touch,+100ms:press=select,+200ms:release,' +
    '@9s:touch,+100ms:rotate=+8,+300ms:release,@10s:touch,+100ms:rotate=+8,+300ms:release,' +
    '@11s:touch,+100ms:rotate=+8,+300ms:release,@12s:touch,+100ms:rotate=+8,+300ms:release,' +
    '@14s:touch,+100ms:press=select,+200ms:release,@16s:touch,+100ms:press=select,+200ms:release'
function Show-About($name) {
    Copy-Item "$name.img" "run-$name.img"
    & "$bin\trace.exe" 30000000000 --osos-from-disk "--disk=run-$name.img" --disk-writable --boot-osos `
        --flash=synthetic-nor.bin --sysinfo=0x02000000 --bcm --pmu --until=22s "--wheel=$wheel" `
        "--bcm-film=e0000:140:f0:2M:film-$name" > "$name.log"
    $code = $LASTEXITCODE
    Remove-Item "run-$name.img"
    if ($code) { throw "$name did not boot; see $name.log" }
    "$work\film-$name\" + (Get-Content "film-$name\frames.tsv" | Select-Object -Last 1).Split("`t")[1]
}
Show-About stock; Show-About m1a; Show-About m1b
```

Each run takes about a minute. Expected Version on the About screen: `1.3`,
`1.3 GaryOS`, then `Hello GaryOS`. Each log should report 521, 521 and
522 `ata commands`. This boot enters RetailOS directly; it does not run Apple's
bootloader. See the optional section at the end.

## H1: Owner prepares (no agent work)

1. Back up the music and photos you care about. The firmware backup below
   does not include them.
2. If iTunes is installed, set Edit > Preferences > Devices > "Prevent iPods,
   iPhones, and iPads from syncing automatically" before connecting. Don't click
   Restore or Update.
3. Charge the iPod and use a known-good cable plugged directly into the
   computer.
4. Check that it boots and plays. Note Settings > About: Version, Model and
   Capacity.

## H2: Read-only backup of the start of the disk

The goal is two identical copies of the MBR, the firmware partition, and any
gap before the data partition. That is about 16 MB on a standard layout.

1. With the iPod connected, identify its disk:
   - Windows: `Get-Disk | Format-Table Number, FriendlyName, BusType, PartitionStyle, LogicalSectorSize, Size, NumberOfPartitions`
   - macOS: `diskutil list`
   - Linux: `lsblk -o NAME,VENDOR,MODEL,SIZE,LOG-SEC,PTTYPE,TRAN`

   Expect exactly one USB disk identifying as an Apple iPod, with MBR partitioning,
   512-byte logical sectors, and two partitions. Firmware 1.3 takes the sector
   size from the hardware: 512 bytes on a 5G, 2048 only on a 5.5G board (see the
   music sync's README). **Stop** if it uses a Mac layout, has another sector size
   (a 5.5G board, which runs package 25), or more than one disk could be the iPod;
   the plans below assume 512-byte sectors.
2. Write a small `dump-head.mjs` here, with tests, that:
   - takes a device (`\\.\PhysicalDriveN`, `/dev/rdiskN` or `/dev/sdX`) and a new
     output path outside the repository, refusing existing files;
   - opens the device with Node's read-only flag `'r'` only, never `'r+'` or `'w'`;
   - reads LBA 0, requires the `0x55AA` signature and partition 0 type `0x00`, then
     reads from LBA 0 to the data partition's start (refuse above 64 MiB) in
     sector-aligned 1 MiB chunks;
   - reads everything twice, requires matching SHA-256 values, and writes the dump
     plus a JSON record of disk model, size, sector size and hashes.

   Test it on a regular file first, such as the first 16 MiB of `stock.img`.
3. The owner runs it elevated: an Administrator PowerShell on Windows, or `sudo`
   on macOS and Linux. The iPod's music volume can stay mounted while reading.
4. Keep the dump and a second copy off the iPod. It is the restore source.

Alternative: Rockbox `ipodpatcher N --read-partition FILE` dumps only partition 0.
On Windows it opens the disk read-write even to read. Run without arguments, it
can start installing Rockbox. Use it only if the owner accepts both risks.

## H3: Identify what is installed (offline)

```powershell
node "$d\virtual-disk.mjs" --inspect ipod-head.img
```

| `osos.identity` | Meaning | Next |
|---|---|---|
| package 13 | The same bytes the emulator tested | Continue to H4 |
| package 25 | 5.5G firmware: package 13 plus 1,536 zero bytes | Stop. The recipes need a package-25 variant. |
| Unknown | Possibly package 20, an earlier version, a modified image, or Rockbox | Stop. With approval, download `iPod_20.1.3.ipsw` from Apple and compare its OSOS. |

Also stop if `layoutUnderstood` is `false`; report its `problem`. Record
`slackBytesInFirmwarePartition` and `sectorsBeforeNextPartition`. M1b needs
1,536 spare bytes, or three empty sectors plus a partition-table change.

As a cross-check, the dump's firmware partition should equal `stock.img`'s
(LBA 63 onward on the emulator drive), except for directory fields that
`make-disk` sets to their post-update values: the `aupd` entry's word at +8, and
the `rsrc` entry's load address (+0x14) and entry offset (+0x18). Explain any
other difference.

## H4: Rehearse the M1a write offline

1. Patch a copy of the dump. The tool refuses anything other than package 13 and
   reads every image back:

   ```powershell
   node "$d\virtual-disk.mjs" --disk ipod-head.img --osos m1a\patched.osos.bin --output ipod-head-m1a.img
   ```

2. Compare the two files sector by sector. With 512-byte sectors, expect exactly
   three changes, relative to partition 0's first sector: +33 (firmware
   directory), +3944 (patched call) and +14799 (payload). On the emulator drive
   those are LBAs 96, 4007 and 14862. **Stop** on any other change.
3. Save the write plan: for each sector, its LBA, original SHA-256 and new
   SHA-256, plus a file with the new bytes. Show it to the owner. Stop here.

## H5: First write, M1a (only with the owner's explicit approval)

1. Write `write-sectors.mjs` here, testing it on regular files first. It should
   take the device, the original dump and the H4 plan, then:
   - require the device's size and LBA 0 to match the dump;
   - require every planned sector to still match the original before writing;
     otherwise write nothing;
   - write only the planned sectors, read each back, compare it, and flush;
   - provide `--restore`, which swaps the original and new contents;
   - refuse any plan containing LBA 0. M1a does not need it.
2. Run it elevated. Eject the iPod safely, then reset it by holding Menu +
   Select until the Apple logo appears.
3. Check that Settings > About shows `1.3 GaryOS`. Also play a song, browse
   the menus, and reset twice more.
4. The owner decides whether to keep it or run `--restore`.

## H6: M1b, later and with separate approval

M1b reads `/GaryOS/hello.txt` (see README). Its larger OSOS moves `rsrc` and
`aupd`. Without enough slack, it also grows partition 0 in the partition table.
Do it only after M1a works on the device, using the same compare, write and
verify tool. Its restore source is the original dump.

## Recovery

- Reset: hold Menu + Select for about 6 to 8 seconds, until the Apple logo.
- Disk Mode: after a reset, when the Apple logo appears, hold Select +
  Play/Pause until the Disk Mode screen. Then connect it and run
  `write-sectors.mjs --restore`, or write the dump's original sectors back.
- Disk Mode runs from the iPod's NOR flash, which this work never writes. It
  should therefore survive a broken disk firmware, but that is not yet verified
  on this unit.
- Last resort: iTunes Restore. It erases the iPod, can update the NOR flash, and
  may fail with a flash adapter.

## Optional: test with Apple's own bootloader

The emulator runs above enter RetailOS directly. They skip Apple's bootloader,
which reads the firmware directory and checksum on a real boot.
`ipod-boot retail` runs that bootloader, but needs this iPod's 1 MB NOR dump.
Getting it requires temporarily installing Rockbox and using System > Debug >
Dump ROM contents. Installing Rockbox is itself a write to the firmware
partition, so it is the owner's call. While Rockbox's bootloader is installed,
an `apple_os.ipod` file on the music volume takes precedence over Apple's
firmware; never leave one there.

If the goal is features rather than this experiment, Rockbox already supports
the 5G.
