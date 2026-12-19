# GaryOS combined build: one install, one hardware test, one undo

This is the checklist for the first test of the combined GaryOS on the owner's iPod Video. It is a
single in-place upgrade over the build that is on the iPod now (`82bcfc6a…`, GaryOS without album
art). It brings together everything built since:

- **Music:** the folder sync, now with album art, the sync report, the on-screen notice and `.m3u`
  playlists ([sync README](../ipod-video-sync/README.md)).
- **Photos:** JPEGs from a `Photos` folder, shown in Apple's Photos menu
  ([PHOTOS.md](../ipod-video-sync/PHOTOS.md)).
- **The iPod classic's split main menu and Cover Flow** ([`../ipod-video-ui`](../ipod-video-ui)).
- **2048** in Extras > Games ([games README](../ipod-video-games/README.md)).
- **Native FLAC**, the experimental `--flac` option. It is in this test build so that one install
  tests everything ([FLAC README](../ipod-video-flac/README.md)).

**Status: tested in the emulator only.** The emulator has no sound and can't play AAC, and the iPod
draws and reads several times more slowly than the emulator. The checks in step 7 are the ones only
the iPod can answer. Nothing here is installed without your go-ahead on the plan printed in step 3.
The way back is in [Undo](#undo).

The combined build, its hooked words, memory map and emulator results are in
[`../ipod-video-sync/COMBINED.md`](../ipod-video-sync/COMBINED.md).

You need:
- the Mac and toolkit setup of [`MACOS.md`](MACOS.md) ("What you need", and its variables `hw`,
  `b`, `fw`, `node` and `bytes`);
- a clone with the branch `howdygary-garyos-combined-build`, as `repo`;
- the iPod and its cable, and about an hour. Most of the hour is listening and trying things.

## 1. Build (the iPod can stay unplugged)

```sh
repo=/path/to/your/clone        # branch howdygary-garyos-combined-build
new=eb382ad7a1694dc017c686d44bf3d758df54f11d154a1b5c96407b6414937e50
node "$repo/source/firmware/experiments/ipod-video-sync/build.mjs" --input "$fw/package-13.osos.bin" \
  --output-dir "$fw/build-combined" --ui all --flac
shasum -a 256 "$fw/build-combined/osos-vsync.bin"   # eb382ad7…7e50, 7,958,528 bytes
```

The hash must match: the compiler is pinned (LLVM-MinGW 20261020 first in `PATH`) and so are the
sources. A different hash means a different compiler or checkout; stop.

## 2. Fresh backups

The iPod has written to its disk since the install, so the plan needs today's head.

1. **The library, with the iPod connected normally, not in Disk Mode.**

   ```sh
   mkdir -p "$b/library-before-combined"
   rsync -a /Volumes/IPOD/iPod_Control/iTunes/ "$b/library-before-combined/iTunes/"
   (cd "$b/library-before-combined" && find . -type f -exec shasum -a 256 {} + > SHA256SUMS)
   ```

   Write down Settings > About: Songs, Photos and Version (`1.3 GaryOS`). Then eject.
2. **The head, in Disk Mode with the agent paused and the volume unmounted** (MACOS.md, "Keep
   Finder away"):

   ```sh
   sudo "$node" "$hw/dump-head.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" --out "$b/ipod-head-combined.img"
   sudo chown -R "$(id -un)" "$b"
   ```

Copy both, and the files from step 1, to the second drive.

## 3. The plan, then wait for the go-ahead

```sh
installed="$fw/build-fa47102"   # the installed build's folder (MACOS.md section 2 builds it as $fw/build)
node -p "require('$installed/report.json').outputSha256"   # must print 82bcfc6a…e7d4
node "$hw/make-plan.mjs" --dump "$b/ipod-head-combined.img" --build "$fw/build-combined" --expect-osos-sha256 $new \
  --installed-build "$installed" --stock-osos "$fw/package-13.osos.bin" --out "$b/garyos-upgrade-combined"
```

`make-plan.mjs` checks three things before it plans:
- the iPod's firmware is that installed build;
- the new build changes Apple's code only at the words its report lists;
- everything fits in place.

It writes nothing to the iPod.

What it should print:
- `in place`, with the partition table unchanged;
- one stage of 792 sectors;
- OSOS `82bcfc6a…` to `eb382ad7…`;
- 8 sites and 17 UI sites.

The rehearsal on a copy of the head after the install gave exactly that. **Send what it printed and
wait for the go-ahead.** Any `Stopped:` line: stop and send it.

## 4. Install (only after the go-ahead)

Disk Mode, agent paused, volume unmounted:

```sh
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" \
  --dump "$b/ipod-head-combined.img" --plan "$b/garyos-upgrade-combined"            # must print: Check passed
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" \
  --dump "$b/ipod-head-combined.img" --plan "$b/garyos-upgrade-combined" --write    # each read back correctly
diskutil eject /dev/diskN
```

Unplug, then reset: hold **Menu** and **Select** until the Apple logo.

## 5. First start: time it

**First-start album-art build time.** The installed build made no album art. So, even with nothing
new on the drive, the first start makes the album art for the songs you have.
- Start a stopwatch at the Apple logo.
- "Adding artwork" may show, with *n* of *m* and the time left.
- Stop the stopwatch when the main menu shows.

Note:
- [ ] the seconds to the menu, and the Songs and Albums counts (About; Music > Albums). In the
      emulator, 13 generic songs in 9 albums took 1.4 s; the iPod reads covers about 4.4 times more
      slowly.
- [ ] About: Version `1.3 GaryOS`, and Songs the same as before the upgrade.
- [ ] The main menu: the list is half width, a preview is on the right, and the title bar reads
      "iPod".

## 6. Test files (generic)

Make generic files on the Mac, then connect the iPod normally (not Disk Mode). Spoken clips make it
easy to hear whether playback is right, and the same speech in FLAC, WAV and ALAC gives a direct
comparison.

```sh
t=$(mktemp -d); cd "$t"
say -o a.aiff "GaryOS test, track one. One, two, three, four, five, six, seven, eight, nine, ten."
say -o b.aiff "GaryOS test, track two. The quick brown fox jumps over the lazy dog."
say -o long.aiff "$(for i in $(seq 60); do printf 'GaryOS long test, part %d of sixty. ' $i; done)"
for x in a b long; do afconvert -f WAVE -d LEI16@44100 -c 2 $x.aiff $x.wav; done   # 16-bit stereo 44.1 kHz
d="/Volumes/IPOD/Music/GaryOS Test"; mkdir -p "$d"
afconvert -f flac -d flac a.wav "$d/01 FLAC one.flac"
afconvert -f flac -d flac b.wav "$d/02 FLAC two.flac"
afconvert -f flac -d flac long.wav "$d/03 FLAC long.flac"          # about 3 minutes
afconvert -f flac -d flac b.wav "$d/04 FLAC damaged.flac"
node -e "const fs=require('fs'),p=process.argv[1],b=fs.readFileSync(p);b[b.length-1]^=1;fs.writeFileSync(p,b)" "$d/04 FLAC damaged.flac"
afconvert -f m4af -d alac a.wav "$d/05 ALAC.m4a"
afconvert -f m4af -d aac -b 256000 a.wav "$d/06 AAC.m4a"
cp a.wav "$d/07 WAV.wav"
cd; rm -rf "$t"
```

Add photos too:
- `mkdir -p "/Volumes/IPOD/Photos/GaryOS Test"`;
- copy 20 to 30 of your own JPEGs into it, or convert a folder:
  `node "$repo/source/firmware/experiments/ipod-video-sync/copy-photos.mjs" ~/Pictures/SomeFolder "/Volumes/IPOD/Photos/GaryOS Test"`.

Then eject in Finder. The sync runs after the eject: "Updating Library", then "Adding Photos" with
*n* of *m* and the time left.

Note:
- [ ] the seconds for the photos, and how many there were;
- [ ] the notice, if one shows;
- [ ] `GaryOS Sync Report.txt` at the top of the drive. It should count the 7 test files as songs
      and leave nothing out: the damaged FLAC is listed too, because the sync checks only a FLAC's
      first frame.
- [ ] About: Songs is 7 more than before, and Photos is the number copied.

## 7. The checks

Tick what works, and write a word on how it felt.

**A. Music you already had, and AAC and ALAC.** The emulator can't play AAC or Apple Lossless; FLAC's
hooks must pass them through untouched.
- [ ] an MP3 you already had: play, pause, Next and Previous, scrub;
- [ ] `06 AAC` and `05 ALAC`: play to the end, pause and resume, scrub;
- [ ] album art in Now Playing for songs with covers.

**B. FLAC: audible output and controls.** So far FLAC is proven only as exact samples reaching the
emulator's audio FIFO.
- [ ] `01 FLAC one` plays, and sounds the same as `07 WAV` and `05 ALAC`: no clicks, no gaps, at the
      right speed;
- [ ] pause and resume, scrub forward and back, and the time display;
- [ ] Next, Previous, and the end of a track going on to the next one;
- [ ] `03 FLAC long` all the way through, then a scrub to about 2:15, and one to near its end. A
      scrub is silent while the decoder works through the file from its start. In the emulator
      that is about 0.075 s per second skipped: 10.5 s to reach 2:15, and 16 s to the end, which
      then went on to the next song. Note the iPod's times;
- [ ] `04 FLAC damaged`: in the emulator it plays, stops about 1.4 s before its end (the player
      reads ahead into the damaged last frame) and goes on to the next song. Note what the iPod
      does, and that it keeps responding;
- [ ] Cover Flow opened while a FLAC plays: the sound goes on;
- [ ] a reset (Menu and Select) while a FLAC plays: it starts again normally;
- [ ] with Settings > EQ on (any preset), a FLAC still plays.

**C. Photos: import time, slideshow and the Hold switch**
- [ ] Photos > `GaryOS Test` album: the grid, full screen, Next and Previous;
- [ ] the slideshow (Photos > Slideshow Settings, then play): pictures, not black. The emulator
      can't show this;
- [ ] Hold:
  1. copy 20 more JPEGs into `Photos/GaryOS Test`;
  2. eject;
  3. slide Hold on during "Adding Photos". It must stop early, and the notice must say photos were
     left for later;
  4. Hold off, then reset: the rest are added.

**D. The split main menu: feel, and sound alongside it**
- [ ] Go down the main menu row by row. The preview follows after about half a second and slides
      in. Note whether it feels smooth or jerky. The first time the Music preview shows after a sync
      it builds the album table: about 0.6 s with 500 albums (estimated), a pause in the slide. The
      rows:

  | Row | Preview |
  |---|---|
  | Music | a slow slideshow of your covers |
  | Photos | "N Photos", as About counts them |
  | Videos | "No Videos" |
  | Extras | a clock with the date |
  | Settings | the iPod's name, a storage bar and the free space |
  | Shuffle Songs | the song count |
  | Now Playing | the song's cover, title, artist and album, while something plays |

- [ ] The title bar covers only the list's half ("iPod", play state, battery) and does not flicker
      when you go into a menu and back.
- [ ] **Sound with the slideshow running.** Play `01 FLAC one`, then an MP3, and go back to the
      main menu with Music highlighted (the slideshow running) until each ends. Do they skip? In
      the emulator the slideshow is estimated at 22 to 25 % of the iPod's CPU, and FLAC decoding
      shares that CPU, so this is the biggest unknown.
- [ ] Settings > Split Menu > Off: the iPod restarts with Apple's full-width menu. Then turn it On
      again.

**E. Cover Flow: feel and timing**
- [ ] Music > Cover Flow (the first row), and Select held for half a second in Music > Albums: Cover
      Flow opens. Note how long until the covers show (estimated about 0.3 s after the Albums list).
- [ ] The wheel: one album per 4 clicks, easing to a stop. Is it smooth (estimated about 40 frames a
      second)? Does it keep up with a fast spin? Are the covers sharp, and the album and artist names
      right? Albums are in artist order.
- [ ] An album without art shows a blue tile with a white note. Known: with only one album in the
      library, Music > Cover Flow does nothing visible, because Apple opens a lone album's songs
      directly.
- [ ] **The card.**
  1. Select on the middle cover turns it over (0.39 s) to a card of the album's songs. The wheel
     moves the highlight.
  2. Select on a song opens Apple's list of the album's songs at that song, and Select or Play
     there plays it.
  3. Back in Cover Flow, Menu turns a card back, and Menu again leaves.
  4. Play on a cover with nothing playing plays its album.
- [ ] Cover Flow and the card while a song plays (a FLAC too, see B): the sound goes on.

**F. 2048: the Previous and Next keys**
- [ ] Extras > Games > 2048 (last row). The board shows.
- [ ] Next slides right, Previous slides left, Menu slides up and Play/Pause slides down. Only the
      first two are unproven on a real iPod: their key codes came from the emulator.
- [ ] Select: Paused (Resume, New Game, Quit). Quit goes back to Games. Open 2048 again: the same
      board.
- [ ] A reset, then 2048: the same board and best score, from `iPod_Control/GaryOS/2048.sav`. That
      is the first save on the real drive.
- [ ] While 2048 shows, leave it for 15 s with a song playing: 2048 stays and does not switch to Now
      Playing.
- [ ] Open 2048 just before a song ends, and Paused as the next one starts. Quit, then Now Playing:
      the next song plays and its time runs. In the emulator a song sometimes sticks at 0:00, with
      or without 2048.

**G. General**
- [ ] two more resets: it starts every time;
- [ ] with Cover Flow and then 2048 showing: sleep (hold Play/Pause) and wake. Plug in USB: Apple's
      screen takes over, and they close;
- [ ] connect and eject once more with nothing changed: no long "Updating Library".

## 8. Send back

- The times and ticks from steps 5 to 7, and anything that didn't work or felt slow.
- `GaryOS Sync Report.txt` from the top of the drive. It has song and photo counts, and no names
  but your file names; check it before sending.
- Don't send the backups or the plan: they hold Apple's firmware.

## Undo

**Back to the build you had (`82bcfc6a…`).** Disk Mode, agent paused, volume unmounted:

```sh
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" \
  --dump "$b/ipod-head-combined.img" --plan "$b/garyos-upgrade-combined" --restore            # the check
sudo "$node" "$hw/write-sectors.mjs" --device /dev/rdiskN --sector-size 512 --disk-bytes "$bytes" \
  --dump "$b/ipod-head-combined.img" --plan "$b/garyos-upgrade-combined" --restore --write    # the undo
diskutil eject /dev/diskN
```

The second command must end with `the whole head now matches the dump`. Unplug and reset. About
still shows `1.3 GaryOS`, now the installed build again.

**Then clean the drive.** Connect normally and delete `Music/GaryOS Test`. Eject: the old build
syncs after the eject and drops those songs. Notes:
- Its sync leaves out FLAC files, as before.
- Apple's own 1.3 still shows the album art and the photos the new build made. They are Apple's
  formats, in the places Apple reads them, so they do no harm. Delete `Photos` too if you don't
  want them.
- These files can stay or go:
  - `GaryOS Sync Report.txt`
  - `iPod_Control/GaryOS`
  - `iPod_Control/iTunes/PhotoFolderSync.check`
  - `iPod_Control/iTunes/GaryOSSplitMenu`

If the song list looks wrong after that, put the library back. Connect normally,
`rsync -a "$b/library-before-combined/iTunes/" /Volumes/IPOD/iPod_Control/iTunes/`, then eject.

**Back to Apple's 1.3:** first the undo above, then [`MACOS.md`](MACOS.md) section 7 with the
install's own plan.

**If the iPod doesn't start:**
1. Reset it: Menu and Select for 6 to 8 s.
2. Put it in Disk Mode: Select and Play/Pause at the Apple logo.
3. Run the undo above.

Never use Finder's or iTunes's Restore. Never reuse an old plan: its expected bytes no longer match
the iPod.
