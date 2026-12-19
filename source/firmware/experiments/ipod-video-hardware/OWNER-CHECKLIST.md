# GaryOS on your iPod Video: test checklist

GaryOS is Apple's iPod Video firmware 1.3 with one addition: album folders you copy into a `Music`
folder on the iPod show up in its Music menus, without iTunes. Settings > About shows `1.3 GaryOS`.

- **Part 1 (read-only):** copies the start of the iPod's disk (the partition table and Apple's
  firmware, between about 16 and 256 MB, not your music) to your computer, twice, and checks both
  copies match. Nothing on the iPod changes.
- **Part 2 (install):** builds GaryOS on your PC from Apple's own update file and writes it to the
  iPod. Only after you've approved the exact plan from step 8. It can be undone at any time.

You need Windows 10 or 11, the iPod and its USB cable, a USB stick or external drive for a second
copy of the backup, and about 15 minutes per part.

**Status:** GaryOS has been on the owner's iPod since 2026-12-18, installed from a Mac:
[`MACOS.md`](MACOS.md) has those steps, the results, how to add music and how to undo it. This
checklist is the Windows way to do the same. A newer build (album art, a sync report, playlists,
photos) goes over an installed one in place: [`MACOS.md`](MACOS.md) section 8 (on Windows, the
same tools with `--disk N` in place of `--device`), also with the iPod classic's split main menu and
Cover Flow ([`../ipod-video-ui/README.md`](../ipod-video-ui/README.md)). The combined test build
(split menu, Cover Flow, 2048 and native FLAC too) has its own checklist:
[`COMBINED-CHECKLIST.md`](COMBINED-CHECKLIST.md).

## Part 1

Mac-formatted iPods can now use Part 1's read-only backup and inspection if they have a supported
Apple Partition Map and native HFS/HFS+/HFSX volume. Windows may not show them in File Explorer.
Cancel any format/initialize prompt. **For a Mac dump, stop after Part 1:** Part 2 requires
MBR/FAT32 and cannot install GaryOS on HFS. The report says `installation.supported: false`.
Converting to Windows format erases your music; it is done from a Mac, only if you approve it, as
in [`MACOS.md`](MACOS.md). The head backup does not include your music or photos.

### 1. Prepare (no commands)

1. Back up the music and photos you care about. Neither part touches them, but a backup is cheap.
2. If iTunes is installed: Edit > Preferences > Devices, tick "Prevent iPods, iPhones, and iPads
   from syncing automatically", then OK. Never click Restore or Update during this test.
3. Charge the iPod. Use a cable you trust, plugged straight into the computer, not a hub.
4. On the iPod, open Settings > About and write down **Version** and **Model**. Don't share the
   serial number.

### 2. Install Git and Node.js (once)

Open PowerShell as administrator: Start, type `PowerShell`, right-click **Windows PowerShell**,
choose **Run as administrator**, then **Yes**. Paste:

```powershell
winget install --id Git.Git -e --accept-source-agreements --accept-package-agreements
winget install --id OpenJS.NodeJS.LTS -e --accept-source-agreements --accept-package-agreements
```

Close that window and open a new administrator PowerShell. Check both print a version (Node.js
v20 or later):

```powershell
git --version
node --version
```

### 3. Download the toolkit

```powershell
$work = "$HOME\ipod-work"
New-Item -ItemType Directory -Force $work | Out-Null
git clone --depth 1 -b howdygary-ipod-video-hardware-toolkit https://github.com/howdygary/ipod-things.git "$work\ipod-things"
$hw = "$work\ipod-things\source\firmware\experiments\ipod-video-hardware"
```

Whenever you open a new window, paste the `$work = ...` and `$hw = ...` lines again first.

### 4. Back up the start of the iPod's disk

1. Plug in the iPod and wait until it shows "Do not disconnect" or "Connected". **If Windows asks
   to format or initialize a disk, click Cancel**, every time.
2. Find the iPod:

   ```powershell
   node "$hw\dump-head.mjs" --list
   ```

   One line starts with `=>` and the last line says `The iPod is disk N.` If not, stop and send
   what it printed.
3. Back up, with your disk number in place of `N`:

   ```powershell
   node "$hw\dump-head.mjs" --disk N --out "$HOME\ipod-backup\ipod-head.img"
   ```

   It takes under a minute and ends with `both reads match`. If a line starts with `Stopped:`,
   stop and send that line.
4. Make the second copy. Plug in the USB stick or external drive, and use its letter in place of
   `E:`:

   ```powershell
   New-Item -ItemType Directory -Force E:\ipod-backup | Out-Null
   Copy-Item "$HOME\ipod-backup\ipod-head.img", "$HOME\ipod-backup\ipod-head.img.json" E:\ipod-backup\
   (Get-FileHash E:\ipod-backup\ipod-head.img).Hash -eq (Get-Content "$HOME\ipod-backup\ipod-head.img.json" | ConvertFrom-Json).head.sha256
   ```

   The last line must print `True`.
5. Eject the iPod (File Explorer: right-click it, **Eject**) and unplug it. It works as before.

### 5. Check the backup and send the result

```powershell
node "$hw\inspect-head.mjs" "$HOME\ipod-backup\ipod-head.img" | Set-Content "$HOME\ipod-backup\inspect.json"
notepad "$HOME\ipod-backup\inspect.json"
```

Send back:

- everything in `inspect.json`;
- the `=>` line from step 4.2;
- Version and Model from Settings > About.

None of these contain the serial number, the iPod's name or your folder names. **Don't send the
backup files.**

## Part 2

Start only when you've been told part 1's result looks right.

### 6. Update the toolkit and add the compiler (once)

```powershell
git -C "$work\ipod-things" pull --ff-only
winget install --id MartinStorsjo.LLVM-MinGW.UCRT -e --version 23.1.4-20261020 --accept-source-agreements --accept-package-agreements
```

Close the window, open a new administrator PowerShell, paste the `$work` and `$hw` lines, then
check that this prints `clang version 23.1.4`:

```powershell
clang --version
```

The compiler is pinned so your GaryOS is byte-for-byte the one that was tested.

### 7. Build GaryOS (the iPod can stay unplugged)

This downloads Apple's iPod Video 1.3 update from Apple and checks it, then builds GaryOS from it.
Build in the `howdygary-ipod-video-hardware-toolkit` clone from step 3: this checklist installs its
build, GaryOS without album art. Newer branches build newer versions with other hashes.

```powershell
$fw = "$HOME\ipod-backup\garyos"
New-Item -ItemType Directory -Force $fw | Out-Null
Set-Location $fw
$ProgressPreference = 'SilentlyContinue'
Invoke-WebRequest https://secure-appldnld.apple.com/iPod/SBML/osx/bundles/061-2965.20080313.R45jT/iPod_13.1.3.ipsw -OutFile iPod_13.1.3.ipsw
if ((Get-FileHash iPod_13.1.3.ipsw).Hash -ne '66AAD071F960061DCFBDFE69773A698A59B9635C18BA9CB4478F57FD69306CB7') { throw 'Unexpected download' }
tar -xf iPod_13.1.3.ipsw Firmware-13.6.3
node -e "const fs=require('node:fs');fs.writeFileSync(process.argv[2],fs.readFileSync(process.argv[1]).subarray(0x4600,0x73a000),{flag:'wx'});" Firmware-13.6.3 package-13.osos.bin
if ((Get-FileHash package-13.osos.bin).Hash -ne 'F7B7670BAFD1D6AC45EFFA00B4D314550C030218A953468CFC6057D6D80E6EA7') { throw 'Unexpected firmware' }
node "$work\ipod-things\source\firmware\experiments\ipod-video-sync\build.mjs" --input package-13.osos.bin --output-dir build | Out-Null
(Get-FileHash build\osos-vsync.bin).Hash
```

The last line must print:

```text
82BCFC6A378215F57EE282AE8D79725F8A9E9A1C91254507F19833673CA4E7D4
```

If anything else prints or a command fails, stop and send it.

### 8. Make the plan and send it (the iPod can stay unplugged)

```powershell
node "$hw\make-plan.mjs" --dump "$HOME\ipod-backup\ipod-head.img" --build "$fw\build" --expect-osos-sha256 82bcfc6a378215f57ee282ae8d79725f8a9e9a1c91254507f19833673ca4e7d4 --out "$HOME\ipod-backup\garyos-plan"
```

It prints the plan and writes nothing to the iPod. Send everything it printed. **Wait for a
go-ahead for this exact plan before step 9.**

- If it ends with `Stopped: This plan rewrites the partition table`, that's expected on some iPods:
  the firmware area has no spare room, so the plan grows it. Nothing was saved. Send what it printed;
  if you get the go-ahead, run the same command again with ` --allow-partition-table` added at the
  end, and add it to both commands in step 9 and in Undo too.
- Any other `Stopped:` line: stop and send it.

### 9. Install GaryOS (only after the go-ahead)

1. Plug in the iPod; cancel any format prompt. Run `node "$hw\dump-head.mjs" --list` for its disk
   number `N` (it can change between plug-ins).
2. Check, which writes nothing:

   ```powershell
   node "$hw\write-sectors.mjs" --disk N --dump "$HOME\ipod-backup\ipod-head.img" --plan "$HOME\ipod-backup\garyos-plan"
   ```

   It must print `Check passed`. If it says the iPod's firmware area changed since the backup, the
   iPod has updated something itself: stop and send that line (you'll be asked for a fresh backup).
3. Install:

   ```powershell
   node "$hw\write-sectors.mjs" --disk N --dump "$HOME\ipod-backup\ipod-head.img" --plan "$HOME\ipod-backup\garyos-plan" --write
   ```

   It takes a few seconds and prints `each read back correctly`. If it prints `Stopped:`, leave
   the iPod connected and send that line.
4. Eject the iPod in File Explorer and unplug it. Then reset it: hold **Menu** and **Select**
   together until the Apple logo appears.

### 10. Try GaryOS

1. Settings > About shows Version **`1.3 GaryOS`**.
2. Play a song you already had, and browse the Music menus.
3. Reset twice more (Menu + Select). It should start every time.
4. Add music: plug in the iPod, open its drive in File Explorer, create a folder named `Music` at
   the top, and copy album folders (MP3 or AAC) into it. Eject and unplug. The iPod may show
   "Updating Library" for a while. Then Music > Songs lists them; play one.

Send back what you saw, especially anything that didn't work.

## Undo: back to Apple's 1.3

With the iPod plugged in and its disk number from `--list`:

```powershell
node "$hw\write-sectors.mjs" --disk N --dump "$HOME\ipod-backup\ipod-head.img" --plan "$HOME\ipod-backup\garyos-plan" --restore
node "$hw\write-sectors.mjs" --disk N --dump "$HOME\ipod-backup\ipod-head.img" --plan "$HOME\ipod-backup\garyos-plan" --restore --write
```

Add ` --allow-partition-table` to both if you used it in step 8. The first command checks; the
second prints `each read back correctly, and the whole head now matches the dump`. It may add
that the iPod had updated its own entries, which is fine. Eject, unplug and reset: Settings > About
shows `1.3` again. Your music stays. Songs you added to `Music` still appear in the menus, but
Apple's 1.3 can't play them from there.

## If the iPod doesn't start after the install

1. Reset it: hold Menu and Select for 6 to 8 seconds, until the Apple logo.
2. Put it in Disk Mode: as soon as the Apple logo appears, hold **Select** and **Play/Pause** until
   the Disk Mode screen.
3. Plug it in and run the two Undo commands.
4. If Disk Mode doesn't appear, stop and ask. Don't use iTunes Restore: it erases the iPod and may
   not work with its flash storage.

## Where the files live

Everything private is in the `ipod-backup` folder in your home folder, plus the second copy:

- `ipod-head.img` and `ipod-head.img.json`: the backup from part 1. It's the way back: Undo uses it.
- `garyos`: Apple's update file and your GaryOS build.
- `garyos-plan`: the plan, including the bytes it writes and the bytes it replaces.

Keep them until you've decided to stay with GaryOS or go back. Never put them on the iPod or in the
`ipod-work` folder, and never upload, email or share them: they contain Apple's firmware and may
contain a snapshot of the iPod's memory.
