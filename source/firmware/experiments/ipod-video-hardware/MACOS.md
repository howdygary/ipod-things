# GaryOS from a Mac

How GaryOS was installed on the owner's Mac-formatted iPod from macOS on 2026-12-18, and how to
repeat or undo it. The rules and the Windows path are in [`HANDOFF.md`](HANDOFF.md); tools and
guards in [`README.md`](README.md).

**Result:** the owner's 5G (rear A1136, About model PA002LL, Apple 1.3, 256 GB flash adapter) was
converted from Mac format to Windows format with the owner's approval, which erased its music
volume, then GaryOS `82bcfc6a…` was installed with the "move rsrc" plan. Settings > About shows
`1.3 GaryOS`; three generic sample tracks copied into `Music` were listed after ejecting, and an
MP3 played. The run used a Mac mini (M2, macOS 15.7) and its USB-A port.

## What you need

- `sudo` (an administrator's password) for raw disk access, Git, and the iPod in Disk Mode for
  the steps that read or write the start of its disk.
- Node.js 20 or later. The official tarball needs no installer:

  ```sh
  v=v26.15.1; mkdir -p "$HOME/ipod-work"; cd "$HOME/ipod-work"
  curl -fsSLO "https://nodejs.org/dist/$v/node-$v-darwin-arm64.tar.xz"
  curl -fsSL "https://nodejs.org/dist/$v/SHASUMS256.txt" | grep " node-$v-darwin-arm64.tar.xz\$" | shasum -a 256 -c -
  tar -xJf "node-$v-darwin-arm64.tar.xz"
  export PATH="$HOME/ipod-work/node-$v-darwin-arm64/bin:$PATH"
  ```

- For the build only: LLVM-MinGW 20261020 (LLVM 23.1.4) in its macOS universal release, which
  gives the tested build byte for byte. Keep it first in `PATH`: `/usr/bin/clang` is Apple's
  compiler and only asks to install the Xcode tools.

  ```sh
  cd "$HOME/ipod-work"
  f=llvm-mingw-20261020-ucrt-macos-universal.tar.xz
  gh release download 20261020 --repo mstorsjo/llvm-mingw --pattern "$f"   # or from the release page
  echo "e9c13e4ede38e715003ffc674d4d00a1088df8235439d1f0c16188ff0704c17e  $f" | shasum -a 256 -c -
  tar -xJf "$f"
  export PATH="$HOME/ipod-work/llvm-mingw-20261020-ucrt-macos-universal/bin:$PATH"
  clang --version   # clang version 23.1.4
  ```

`sudo` does not keep your `PATH`, so the commands below give it Node's full path. Files written
under `sudo` belong to root; run `sudo chown -R "$(id -un)" "$HOME/ipod-backup"` afterwards. The
commands share these variables (set `bytes` to the iPod's exact **Disk Size** in bytes from
`diskutil info`, and use the iPod's whole-disk number for `N`):

```sh
hw=/path/to/your/clone/source/firmware/experiments/ipod-video-hardware
b="$HOME/ipod-backup"; fw="$b/garyos"; mkdir -p "$fw"
node=$(command -v node)
gary=82bcfc6a378215f57ee282ae8d79725f8a9e9a1c91254507f19833673ca4e7d4
```

## Keep Finder away from the iPod

Finder's `AMPDeviceDiscoveryAgent` mounts a Disk Mode iPod, logs `no volume path for device`, and
about 15 seconds later unmounts and ejects the whole disk: the iPod shows "OK to disconnect" and
raw reads and writes fail. Pause the agent before connecting the iPod in Disk Mode and resume it
when finished (`STOP` keeps it from being relaunched; `CONT` resumes it):

```sh
agent=$(pgrep -f AMPDevices.framework/Versions/A/Support/AMPDeviceDiscoveryAgent)
kill -STOP "$agent"
# ... Disk Mode steps ...
kill -CONT "$agent"
```

Connected normally (from the menus, not Disk Mode), the converted iPod stays mounted with the agent
running. Cancel any Restore, Update or Initialize prompt, and never sync the iPod from Finder.

## USB on the owner's iPod

In Disk Mode, sustained transfers failed every 30 seconds or so: a USB transaction error or a
30-second command timeout, then a reset and a new enumeration. Reading music files from the HFS
volume once hung until the iPod itself was reset. The toolkit's double reads and read-backs absorbed
the resets: every backup matched and every write read back correctly, only slowly (the install's
backup, check and write took about 6 minutes). Connected normally, the same cable and port wrote
150 MiB in 9 s and read it back in 8 s with no error. So: Disk Mode only for the steps below, and
copy music with the iPod connected normally. In Disk Mode, unmount the volume as soon as it
appears, before Spotlight starts reading it.

## 1. Back up the Mac-format head (read-only)

Follow "Continuing on macOS (read-only)" in [`HANDOFF.md`](HANDOFF.md) with the agent paused, into
`$b/ipod-head-apm.img`. On the owner's iPod: `/dev/rdisk5`, 512-byte sectors, 256,060,514,304
bytes, `Read the first 64 MiB twice; both reads match`. `inspect-head.mjs` found APM; Apple's
firmware partition at sector 63, 131,072 sectors (64 MiB); HFS+ from sector 131,136 with 16 KiB
blocks; OSOS `f7b7670b…` (Apple 1.3, package 13) accepted; a `hibe` entry with a 32 MiB area
(32 MB of RAM: a 5G); no free run longer than 2.5 KiB; and `installation.supported: false`.

## 2. Build GaryOS

Apple's update and its OSOS, as in checklist section 7:

```sh
cd "$fw"
curl -fsSL -o iPod_13.1.3.ipsw https://secure-appldnld.apple.com/iPod/SBML/osx/bundles/061-2965.20080313.R45jT/iPod_13.1.3.ipsw
echo "66aad071f960061dcfbdfe69773a698a59b9635c18ba9cb4478f57fd69306cb7  iPod_13.1.3.ipsw" | shasum -a 256 -c -
tar -xf iPod_13.1.3.ipsw Firmware-13.6.3
node -e "const fs=require('node:fs');fs.writeFileSync(process.argv[2],fs.readFileSync(process.argv[1]).subarray(0x4600,0x73a000),{flag:'wx'});" Firmware-13.6.3 package-13.osos.bin
echo "f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7  package-13.osos.bin" | shasum -a 256 -c -
```

Build from the tested sources, commit `fa47102` (branch `howdygary-ipod-video-hardware-toolkit`):
that is the build installed on the owner's iPod, GaryOS without album art. This branch's own
`build.mjs` builds GaryOS with album art, the sync report, playlists and photos (`da3dbee0…`) from a
pinned copy of foldersync (see the sync README, and section 8 to put it over the installed build); an
older checkout whose foldersync came from RevisionOS v1.80.0 gave `178bc0da…` instead, which was
never tested. Don't install that.

```sh
repo=/path/to/your/clone
git -C "$repo" fetch origin howdygary-ipod-video-hardware-toolkit
src="$HOME/ipod-work/garyos-src-fa47102"; mkdir -p "$src"
git -C "$repo" archive fa47102 source/firmware/experiments/ipod-video-sync source/firmware/extensions/foldersync | tar -x -C "$src"
node "$src/source/firmware/experiments/ipod-video-sync/build.mjs" --input package-13.osos.bin --output-dir build
shasum -a 256 build/osos-vsync.bin   # 82bcfc6a…e7d4, 7,663,616 bytes
```

## 3. Convert to Windows format (erases the music volume)

Only with the owner's explicit approval: the music, playlists and settings on the iPod are lost.
Apple's firmware partition stays at the same sectors with the same bytes, and grows:

| | Mac format (before) | Windows format (after) |
|---|---|---|
| Sector 0 | APM driver descriptor | MBR |
| Sectors 1-62 | APM map | zeros |
| Firmware | `Apple_MDFW` at sector 63, 131,072 sectors | Partition 0, type `0x00`, at sector 63, 147,393 sectors (72 MiB): the same 64 MiB, then zeros |
| Music | `Apple_HFS` from sector 131,136 | Partition 1, type `0x0B`, FAT32 from sector 147,456 (1 MiB aligned) to the end, 32 KiB clusters |

The added 8 MiB is the free space the plan moves `rsrc` (5 MiB) into, leaving the partition table
alone. Bigger is not better: if the iPod ever clears its `hibe` entry, the toolkit reserves room
for 64 MB of RAM after `aupd` when that fits in partition 0 (iPod5.5Firm's rule), which at 128 MiB
would cover where `rsrc` moves. At 72 MiB it falls back to 32 MB, the 5G's RAM.

Build the new start of the disk, then an iPod-sized image holding it with an empty FAT32 volume
from macOS's own `newfs_msdos` (`-o` is the FAT32 start sector: MiB × 2048). The image is sparse.
Never mount it: `apm-to-mbr.mjs --fat32-end` refuses an image whose volume has been used.

```sh
mkdir -p "$b/convert" && cd "$b/convert"
node "$hw/apm-to-mbr.mjs" --dump "$b/ipod-head-apm.img" --data-start-mib 72 --out mbr-head.bin
node -e "const fs=require('node:fs');const fd=fs.openSync('rehearsal.img','wx');fs.ftruncateSync(fd,+process.argv[1]);fs.closeSync(fd)" "$bytes"
dd if=mbr-head.bin of=rehearsal.img bs=1m conv=notrunc
dev=$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount rehearsal.img | awk '/DOS_FAT_32/{print $1}')
newfs_msdos -F 32 -c 64 -o 147456 -h 255 -u 63 -v IPOD "/dev/r${dev#/dev/}"
fsck_msdos -n "/dev/r${dev#/dev/}"
hdiutil detach "${dev%s2}"
end=$(node "$hw/apm-to-mbr.mjs" --fat32-end rehearsal.img)
head -c "$end" rehearsal.img > new-head.img
```

On the owner's iPod: `mbr-head.bin` `68ce6d1b…` (75,497,472 bytes), FAT32 with 7,810,134 free
clusters, and `end` 138,028,032 (131.6 MiB). Then rehearse the install on the image: section 4 with
`--file rehearsal.img --sector-size 512` for `dump-head.mjs` and `--file rehearsal.img` for
`write-sectors.mjs` (the check, `--write`, then `--restore` and `--restore --write`).
`inspect-head.mjs` must show MBR, `installation.supported: true` and a free run of about 8 MiB at
`0x4000000`; the plan must be `move rsrc` with `partitionTable: false`.

Write it with the iPod in Disk Mode, the agent paused and its volume unmounted. A fresh backup must
equal the first, which proves it is the same iPod and nothing changed since (if it differs, start
again from the fresh one). Then write the whole cut and read it back:

```sh
diskutil list external physical      # the iPod's whole disk: /dev/diskN
diskutil info /dev/diskN             # iPod, USB, Disk Size exactly $bytes, Device Block Size 512
diskutil unmountDisk /dev/diskN
sudo "$node" "$hw/dump-head.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --out "$b/ipod-head-apm-2.img"
shasum -a 256 "$b/ipod-head-apm.img" "$b/ipod-head-apm-2.img"            # must be equal
sudo dd if=new-head.img of=/dev/rdiskN bs=1m
sudo dd if=/dev/rdiskN bs=1m count=$(( (end + 1048575) / 1048576 )) 2>/dev/null | head -c "$end" | shasum -a 256
shasum -a 256 new-head.img                                                 # must be equal
```

The owner's run wrote only the parts that change (from the old end of the firmware partition to
`end`, then the 63 sectors before the firmware, the MBR last) to spare its unreliable Disk Mode link
64 MiB of writes. Writing the whole cut is equivalent: those firmware sectors already hold the same
bytes.

When the write finishes, macOS reads the new partition table and mounts `IPOD`. Add the folders
GaryOS uses, and keep Spotlight off the iPod:

```sh
mkdir -p /Volumes/IPOD/Music /Volumes/IPOD/iPod_Control/iTunes
touch /Volumes/IPOD/.metadata_never_index
diskutil unmountDisk /dev/diskN
```

GaryOS seeds its database with a single `mkdir` of `iPod_Control\iTunes`; making it beforehand
avoids depending on that creating the parent too. On its first start, Apple's 1.3 added
`Calendars`, `Contacts`, `Notes` and `iPod_Control/Device` by itself.

## 4. Install (H4 and H5)

Disk Mode, agent paused, volume unmounted. Get the owner's approval of the printed plan before
`--write`.

```sh
sudo "$node" "$hw/dump-head.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --out "$b/ipod-head-mbr.img"
node "$hw/inspect-head.mjs" "$b/ipod-head-mbr.img"
node "$hw/make-plan.mjs" --dump "$b/ipod-head-mbr.img" --build "$fw/build" --expect-osos-sha256 $gary --out "$b/garyos-plan"
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --dump "$b/ipod-head-mbr.img" --plan "$b/garyos-plan"
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --dump "$b/ipod-head-mbr.img" --plan "$b/garyos-plan" --write
diskutil eject /dev/diskN
```

On the owner's iPod the backup (`68ce6d1b…`, 72 MiB) equaled the rehearsal's, and the plan was the
rehearsal's: `move rsrc` from `0x73a000` to `0x4000000`, OSOS grown in place, `aupd`, `hibe` and the
partition table untouched, 8,634 then 210 sectors. Then `Check passed: 8843 sectors would change in
8844 writes`, and `Changed 8843 sectors in 8844 writes; each read back correctly, and the whole head
now matches the plan's result.`

## 5. Results

| Check | On the owner's iPod, 2026-12-18 |
|---|---|
| Settings > About | `1.3 GaryOS` |
| First start | GaryOS wrote `iPod_Control/iTunes/iTunesDB` (its seed), `MusicFolderSync.state` and `MusicFolderSync.check`; `Music` was empty |
| Folder sync | Batch 1 of `make-samples.mjs` (generic names: two MP3s, one AAC) copied into `Music` with the iPod connected normally; after ejecting, Music > Songs listed all three without a reset |
| Playback | An MP3 played; the time advanced |
| Not yet tried | AAC and Apple Lossless playback, a real library and its "Updating Library" time, repeated resets, album art (not in this build) |

## 6. Using it

- Connect normally and copy album folders into `Music`; the `._` files Finder adds are skipped.
  MP3, AAC and Apple Lossless up to 16-bit and 48 kHz, up to about 20,000 tracks. FLAC and hi-res
  files need converting first: `copy-music.mjs` (in the sync folder) copies a library and converts
  them, for example `node copy-music.mjs /Volumes/NAS/Music /Volumes/IPOD/Music`.
- Eject in Finder before unplugging: the sync runs then, showing "Updating Library" if it takes a
  while.
- With the build of section 8 (`da3dbee0…`): album art shows in Now Playing; `.m3u` files in a
  `Playlists` folder at the top of the drive become playlists; after a sync that left songs out
  (FLAC, unreadable files) the screen says so for 4 s, and `GaryOS Sync Report.txt` at the top of
  the drive says what the last sync did.
- With that build, JPEG photos copied into a `Photos` folder at the top of the drive show in Photos
  after ejecting, each folder there an album; slide Hold on to stop a long import (the rest follow
  at the next start). HEIC and PNG need converting: `copy-photos.mjs`, for example
  `node copy-photos.mjs ~/Pictures/Export /Volumes/IPOD/Photos` (the sync's
  [PHOTOS.md](../ipod-video-sync/PHOTOS.md)). Leave `Photo Database` and `Thumbs` in it alone.
- Never use Finder's Restore, Update or Sync on it: a restore erases the iPod and brings back the
  Mac format and Apple's firmware.

## 7. Undo

Back to Apple's 1.3, keeping the Windows format and the music: Disk Mode, agent paused, then the
check and the write:

```sh
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --dump "$b/ipod-head-mbr.img" --plan "$b/garyos-plan" --restore
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --dump "$b/ipod-head-mbr.img" --plan "$b/garyos-plan" --restore --write
```

Back to Mac format: Finder's Restore, which erases the iPod.

## 8. Upgrading an installed build

A newer GaryOS goes over the installed one in place. Given the installed build and Apple's OSOS it
was made from (`--installed-build`, `--stock-osos`), `make-plan.mjs` checks that the drive's OSOS is
that build, rebuilds what the stock firmware looked like, and plans only the sectors that change,
inside the room the OSOS already has: it refuses a plan that would move an image or touch the
partition table. Its `--restore` goes back to the installed build.

Build the new one from this branch. Its foldersync is pinned, so a newer checkout gives the same
bytes only if the sync folder is unchanged. Without options it is GaryOS with album art, the sync
report, playlists and photos:

```sh
new=da3dbee0e6dce6c7112e58bde0c057dcb09ef48d61b4aef435fa1b1c629787b9
node "$repo/source/firmware/experiments/ipod-video-sync/build.mjs" --input "$fw/package-13.osos.bin" --output-dir "$fw/build-new"
shasum -a 256 "$fw/build-new/osos-vsync.bin"   # da3dbee0…87b9, 7,770,112 bytes
```

The combined test build is `--ui all --flac`. It adds the split main menu, Cover Flow, 2048 and
native FLAC, and is `eb382ad7…`. Its one install, test and undo are a checklist of their
own: [`COMBINED-CHECKLIST.md`](COMBINED-CHECKLIST.md).

Then Disk Mode, agent paused, volume unmounted: a fresh backup of the head (the iPod has written
to it since the install), the plan, the check, and, with the owner's approval of the plan, the write:

```sh
sudo "$node" "$hw/dump-head.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --out "$b/ipod-head-upgrade.img"
node "$hw/make-plan.mjs" --dump "$b/ipod-head-upgrade.img" --build "$fw/build-new" --expect-osos-sha256 $new \
  --installed-build "$fw/build" --stock-osos "$fw/package-13.osos.bin" --out "$b/garyos-upgrade-plan"
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --dump "$b/ipod-head-upgrade.img" --plan "$b/garyos-upgrade-plan"
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --dump "$b/ipod-head-upgrade.img" --plan "$b/garyos-upgrade-plan" --write
diskutil eject /dev/diskN
```

Rehearsed, not yet done on the iPod: from a full-size copy of the owner's head after the install
(`garyos-plan/after.img`), `82bcfc6a…` to `11cbde3f…` is one in-place stage of 326 sectors, and
`--restore` puts `82bcfc6a…` back byte for byte. The same plan on a 4 GiB emulator drive made from
that head boots with About `1.3 GaryOS`, album art, the sync report and notice, and playlists (see
the sync README). To `da3dbee0…` (with photos) it is one in-place stage of 385 sectors, written and
read back as planned on such a copy, with `--restore` again giving back `82bcfc6a…`'s head byte for
byte; on the 4 GiB drive, after `82bcfc6a…` had synced generic songs, the upgraded build kept them,
made their album art, added the photos copied into `Photos`, and showed About `1.3 GaryOS` with
the songs and photos counted.

With `--ui all` added to the build command, the build also has the iPod classic's split main menu,
Cover Flow and 2048 ([`../ipod-video-ui/README.md`](../ipod-video-ui/README.md)). From this branch
that build is `0aeddf6a…`; put its full hash from the build's `report.json` in `new`. On the split
menu's own branch, without photos, it is `b63cfa33…` (7,804,928 bytes). That build was rehearsed the
same way, not yet on the iPod: one in-place stage of 488 sectors, and `--restore` puts `82bcfc6a…`
back byte for byte.

2048 in Extras > Games ([`../ipod-video-games/README.md`](../ipod-video-games/README.md)) is the
same build with `--ui games`, from branch `howdygary-garyos-2048`: `dd081d10…` (7,823,360 bytes).
Rehearsed the same way, not yet done on the iPod: one in-place stage of 519 sectors, and `--restore`
puts `82bcfc6a…` back byte for byte. On that branch `--ui split,coverflow` is still `b63cfa33…`;
`--ui all` (`4ba15a64…`) has all three and is not rehearsed.

To the combined test build `eb382ad7…` it is one in-place stage of 792 sectors,
written, read back and restored byte for byte the same way. On the 4 GiB drive the upgraded build:
- kept `82bcfc6a…`'s songs and made their album art, even with nothing new on the drive;
- added a FLAC and photos copied in after the upgrade;
- showed About `1.3 GaryOS` with the songs and photos counted, and the split main menu
  ([`../ipod-video-sync/COMBINED.md`](../ipod-video-sync/COMBINED.md)).

Undo an upgrade with its plan and `--restore`; to go back to Apple's 1.3 after that, section 7.

## Private files

`~/ipod-backup` holds `ipod-head-apm.img` (the Mac-format start), `ipod-head-mbr.img` and
`garyos-plan` (the undo source) and `garyos` (Apple's update and the build). Keep a second copy on a
USB drive; never commit, upload or share them: they contain Apple's firmware and may contain a
snapshot of the iPod's memory.
