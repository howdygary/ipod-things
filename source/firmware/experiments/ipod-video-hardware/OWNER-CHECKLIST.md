# Your iPod Video: test checklist

**Part 1 of 2: read-only.** Part 1 copies the start of your iPod's disk (the partition table and
Apple's firmware, between about 16 and 256 MB, not your music) to your computer, reads it twice and
checks both reads match. Nothing on the iPod changes. Part 2, the install test, comes later with its
own steps and needs your explicit go-ahead.

You need Windows 10 or 11, the iPod and its USB cable, a USB stick or external drive for a second
copy of the backup, and about 15 minutes.

## 1. Prepare (no commands)

1. Back up the music and photos you care about. Part 1 doesn't touch them, but a backup is cheap.
2. If iTunes is installed: Edit > Preferences > Devices, tick "Prevent iPods, iPhones, and iPads
   from syncing automatically", then OK. Never click Restore or Update during this test.
3. Charge the iPod. Use a cable you trust, plugged straight into the computer, not a hub.
4. On the iPod, open Settings > About and write down **Version** and **Model**. Don't share the
   serial number.

## 2. Install Git and Node.js (once)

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

## 3. Download the toolkit

```powershell
$work = "$HOME\ipod-work"
New-Item -ItemType Directory -Force $work | Out-Null
git clone --depth 1 -b howdygary-ipod-video-hardware-toolkit https://github.com/howdygary/ipod-things.git "$work\ipod-things"
$hw = "$work\ipod-things\source\firmware\experiments\ipod-video-hardware"
```

If you open a new window later, paste the `$work = ...` and `$hw = ...` lines again first.

## 4. Back up the start of the iPod's disk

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

## 5. Check the backup and send the result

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

## Where the backup lives

`ipod-head.img` and `ipod-head.img.json`, in the `ipod-backup` folder of your home folder, plus the
second copy. Keep both until the whole test is finished and you've decided what to keep.

- They're the way back: part 2 uses them to undo its change.
- Never put them on the iPod or in the `ipod-work` folder, and never upload, email or share them.
  They contain Apple's firmware and may contain a snapshot of the iPod's memory.

## Getting ready for part 2 (optional, now)

Part 2 builds the music-folder firmware on your PC from Apple's own update file, then installs it
with its own checklist. It needs one more tool, a compiler pinned to the exact version that was
tested, so that your build is byte-for-byte the one that was rehearsed:

```powershell
winget install --id MartinStorsjo.LLVM-MinGW.UCRT -e --version 23.1.4-20261020 --accept-source-agreements --accept-package-agreements
```

Open a new administrator PowerShell, then check that it prints `clang version 23.1.4`:

```powershell
clang --version
```

That's all part 2 needs: Git, Node.js and this compiler. No Rust, no emulator and no iTunes.
