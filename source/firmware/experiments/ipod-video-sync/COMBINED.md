# GaryOS: the combined build

`build.mjs` links every GaryOS feature into one payload, after Apple's image in the extended area
iPod5.5Firm uses (`0x736800` up to `0x7F8000`):

| Feature | Option | Doc |
|---|---|---|
| The music folder sync, with album art, the sync report and playlists | always | [README.md](README.md) |
| Photos from a `Photos` folder | always | [PHOTOS.md](PHOTOS.md) |
| The iPod classic's split main menu, Cover Flow, and 2048 in Extras > Games | `--ui` | [`../ipod-video-ui`](../ipod-video-ui), [`../ipod-video-games`](../ipod-video-games/README.md) |
| Native FLAC (experimental, off by default) | `--flac` | [`../ipod-video-flac`](../ipod-video-flac/README.md) |

No feature's built image is ever copied or laid over another's. Each option adds its objects,
checked words and resource entries to the same link, and `build.mjs` refuses a word that two of
them claim. The hardware test and its undo are in
[`../ipod-video-hardware/COMBINED-CHECKLIST.md`](../ipod-video-hardware/COMBINED-CHECKLIST.md).

```sh
node build.mjs --input package-13.osos.bin --output-dir OUT --ui all --flac   # the test build
```

## Builds

Built with LLVM-MinGW 20261020 (LLVM 23.1.4; its macOS universal release gives the same bytes).
`--ui all` is `split,coverflow,games`.

| Options | OSOS SHA-256 | Bytes | Payload | `.bss` | Room below `0x7F8000` |
|---|---|---|---|---|---|
| --ui all --flac | `eb382ad7…` | 7,958,528 | 394,288 | 41,704 | 398,288 |
| default | `da3dbee0…` | 7,770,112 | 206,176 | 34,016 | 586,400 |
| --flac | `f29408b5…` | 7,784,448 | 219,344 | 34,064 | 573,232 |
| --ui games | `96f88473…` | 7,868,416 | 303,664 | 34,232 | 488,912 |
| --ui all | `0aeddf6a…` | 7,946,240 | 381,104 | 41,656 | 411,472 |
| --ui split,coverflow | `9ffb8a33…` | 7,847,936 | 283,920 | 41,440 | 508,656 |

**What each hash proves:**

- **The default is the photos build `da3dbee0…`, byte for byte.** That is the build without `--ui`
  or `--flac`.
- **Each branch's own builds still reproduce.**
  - The branch builds are:
    - FLAC's `--flac`: `dab3a881…`
    - 2048's `--ui games`: `dd081d10…`
    - the UI and 2048 branch's `--ui all` (at `e031c9c`): `4ff48ce0…`
    - the default before photos: `11cbde3f…`
  - Each of them was rebuilt from its own branch, and so were the photos build `da3dbee0…` and the
    split menu's final `--ui all` `b63cfa33…` (from a clean archive of `4a6e984`). Each gives the
    same bytes again.
  - The combined branch gave the first four too, at its FLAC merge before photos (`77ba9f0`).
- **The other options change hash because every build now has photos.** Merging photos changed the
  hash of every option.
  - Every FLAC object (`flac-*.o`), every UI object (`ui-*.o`) and `vphoto.o` stayed byte for byte
    the one its own branch builds.
  - `vsync.c` and its headers carry both branches' line changes. Only `vsync.o` and the link
    combine them.
- **Later changes made since.**
  - The FLAC report's wording fix changes `--flac` builds only.
  - The UI commits merged last (the Music slideshow, the Photos count, the flip card, the text fit), and 2048's fix that compiles the games' calls into the shared hooks only with `games` (`551866d`), leave `--ui games` as it was (`96f88473…`). `--ui split,coverflow` (`9ffb8a33…`) has every UI object of the split menu's own build `b63cfa33…`.

## Hooked words

Each word below changes once, and each changed word is listed once:
- `validateInput` refuses a word claimed twice.
- `make-plan.mjs` refuses a changed word the report doesn't list.
- `ipod-video-flac/combined.test.mjs` checks this on the release configuration: reverting the
  listed words gives Apple's image back.

How the features share words:
- **The UI dispatcher.** The UI features share five words (`0x6772c0`, `0x6701f0`, `0x17ef8c`,
  `0x6776f8`, `0x21f254`). Each goes to one entry in
  [`uihooks.c`](../ipod-video-ui/uihooks.c), which asks each built module in turn.
- **FLAC's two words.** They are function entries: the extension classifier and the source factory.
  Both hand every format but `.flac` straight back to Apple's code.

| Word | Was | Kind | Through | Feature |
|---|---|---|---|---|
| `0xb4bd4` | `0xebffeb55` | bl | `vs_parse_hook` | sync |
| `0x117aa0` | `0xeb000945` | bl | `vs_loc_db_hook` | sync |
| `0xb78b8` | `0xe92d4070` | b | `vs_loc_path_hook` | sync |
| `0x27a2b0` | `0xe92d40f0` | b | `vs_resolve_hook` | sync |
| `0x1ed2d0` | `0x1bfb1de3` | bl | `vs_usb_hook` | sync |
| `0x1e8a94` | `0xebfad8f5` | bl | `vs_version_hook` | sync |
| `0x1287c8` | `0xe92d41f0` | b | `flac_source_factory` | FLAC |
| `0xdc8b0` | `0xe92d40fe` | b | `flac_source_classify` | FLAC |
| `0x6772c0` | `0x23b704` | word | `ui_hook_list_event` | UI dispatcher |
| `0x6701f0` | `0x1d81cc` | word | `ui_hook_ui_event` | UI dispatcher |
| `0x17ef8c` | `0x17ef98` | word | `ui_hook_damage` | UI dispatcher |
| `0x6776f8` | `0x23ca4c` | word | `ui_hook_menu_activate` | UI dispatcher |
| `0x21f254` | `0xe92d40f8` | b | `ui_hook_lookup` | UI dispatcher |
| `0x677a14` | `0x244924` | word | `ui_hook_label_draw` | UI dispatcher |
| `0x6701ec` | `0x1d93c4` | word | `ui_hook_status_event` | UI dispatcher |
| `0x670fa8` | `0x21f37c` | word | `ui_hook_notify` | UI dispatcher |
| `0x17ef94` | `0xc3004` | word | `ui_hook_flush` | UI dispatcher |
| `0x66c94c` | `0x190b00` | word | `ui_hook_settings_get` | UI dispatcher |
| `0x66c950` | `0x1919d8` | word | `ui_hook_settings_set` | UI dispatcher |
| `0x666544` | `0x12e138` | word | `ui_hook_games_lookup` | games |
| `0x66655c` | `0x12e8b4` | word | `ui_hook_games_row` | games |
| `0x4fd670` | `0x12d890` | word | `ui_hook_games_busy` | games |
| `0x337428` | `0x1a41c4, 0xd0` | data | `ui_layout_split_view` | split |
| `0x333234` | `0x176d54, 0x194` | data | `ui_menu_music` | coverflow |
| `0x33324c` | `0x176f3c, 0x2d4` | data | `ui_menu_settings` | split |

`report.json` lists the sync's and FLAC's words under `sites`, and the UI's under `ui.sites`.

## Memory map

### The payload

Payload `0x736800..0x796c30`: 394,288 bytes, 41,704 of them `.bss`; 398,288 bytes free below `0x7F8000`.

| Part | Code | Read-only data | Data | `.bss` | Total |
|---|---|---|---|---|---|
| sync | 129,168 | 7,274 | 1,416 | 23,552 | 161,410 |
| flac | 11,036 | 940 | 0 | 48 | 12,024 |
| ui common | 10,380 | 22 | 96 | 13 | 10,511 |
| split | 26,224 | 1,791 | 404 | 2,839 | 31,258 |
| photos | 24,412 | 165 | 0 | 10,464 | 35,041 |
| coverflow | 29,972 | 518 | 12 | 4,547 | 35,049 |
| games | 13,004 | 83,392 | 104 | 208 | 96,708 |
| linker | 0 | 12,227 | 0 | 0 | 12,227 |

`linker` is merged string constants, which the link map does not assign to an object.

### The heap

Everything larger than the payload comes from Apple's general heap (`*0x1081da00`: +0 free bytes,
+4 used), and only while it is in use.
- That heap is `fw_heap_free`'s, and the UI's `ui_alloc`'s.
- It is also FLAC's `fw_malloc`'s: in the emulator each FLAC context took exactly 70,348 bytes from
  its free count.

The table is emulator measurements on the release build. The 32 MB emulated iPod, synthetic NOR,
generic libraries.

| When (generic library) | Apple's free heap | GaryOS's use then |
|---|---|---|
| The sync hook at a start | 21,031,176 B (20.06 MiB) | nothing yet: the UI and FLAC take nothing before it |
| The music, art or photo step | 4,253,960 B (4.06 MiB) left while the scratch is held | the 16 MiB scratch, freed before Apple's parse; 26 photos peaked at 0.64 MiB of it, 6 covers at 243 KiB |
| Apple's Photo Database load after a photo change | 55,684 to 56,336 B less | Apple's photo library (7 to 26 photos) |
| The split main menu, Music highlighted (10 songs) | 2,386,720 B | the previews' images (163,852 B) and the Music slideshow's covers (311,188 B), only while the main menu shows; afterwards the title bar's copy (15 KB) and the last two covers (160 KB) stay. The split menu gives up a preview rather than leave less than 512 KB |
| Cover Flow open (7 albums) | 2.122 MB while it shows, 3.016 MB before | 0.894 MB: 10 covers of 48 KB, the screen's copy, the source cover; all freed at close |
| Cover Flow and its card (7 albums) | 1.970 MB | the card's 156 KiB more; all freed at close |
| Cover Flow and its card (500 albums) | 1.534 MB with Cover Flow, 1.381 MB with the card, 2.43 MB before | as above; the album table (31 KB at 500 albums) stays after |
| A FLAC playing | 139.5 KB less than the same song as WAV | two source contexts of 70,348 B |
| Cover Flow while a FLAC plays (7 albums, a 20 s FLAC) | 1,493,312 B | Cover Flow's 0.94 MB and FLAC's two contexts; all 10 covers loaded |
| **Cover Flow and its card while a FLAC plays** | **1,333,476 B (1.27 MiB), the least seen** | the card's 156 KiB more; no allocation failed and the sound went on (all 882,000 frames of the tone, in order) |

**Smallest free heap seen: 1,333,476 bytes (1.27 MiB), with Cover Flow and its card open while a FLAC plays.** Every feature degrades rather than fails when the heap
runs short:
- the sync and photos stop and keep the library as it was;
- Cover Flow loads 7 covers instead of 10, at least;
- the split pane stays white when fewer than 512 KB would stay free.

### The stack

The deepest chain of the payload's own frames from each entry, from the compiler's `-fstack-usage`
and the link's call graph. These are static bounds:
- Apple's callees add their own frames.
- libsync's folder `scan` adds 88 bytes per folder level (32 levels at most).

The music sync was measured at 4,072 bytes below the loader's stack pointer on a first sync
([README.md](README.md#memory-and-stack)). No function of the payload uses a dynamic stack, and the
largest single frame is 1,488 bytes (`art_sync`).

| Entry | Deepest chain of the payload's own frames | Bytes |
|---|---|---|
| `vs_parse_hook` | vs_parse_hook → vs_before_parse → art_sync → rbjpeg_decode → resize_on_load → h_scaler → store_row_jpeg → memset | 2,760 |
| `vs_resolve_hook` | vs_resolve_hook → (tail) → vs_resolve_at → vs_open_cluster → memset | 408 |
| `ui_hook_list_event` | ui_hook_list_event → games_try_list_event → input → save → g2048_save → memset | 1,096 |
| `ui_hook_ui_event` | ui_hook_ui_event → cf_try_ui_event → open_flow → render → texture → uiart_texture | 1,056 |
| `ui_hook_damage` | ui_hook_damage → games_try_damage → close_game → save → g2048_save → memset | 600 |
| `ui_hook_lookup` | ui_hook_lookup → entry_try_lookup → make_record → memset | 384 |
| `ui_hook_label_draw` | ui_hook_label_draw → split_try_label_draw → render → pane_music_draw → setup → read_cover → table → uiart_refresh → (tail) → uiart_build → open_file → memset | 1,008 |
| `ui_hook_status_event` | ui_hook_status_event → split_try_status_event → render → pane_music_draw → setup → read_cover → table → uiart_refresh → (tail) → uiart_build → open_file → memset | 992 |
| `ui_hook_settings_set` | ui_hook_settings_set → entry_try_settings_set → make_record → memset | 408 |
| FLAC playback (Apple calls the bridge's read) | bridge_read → vflac_seek → next_frame → rbflac_decode_frame → decode_subframe_lpc → decode_residuals | 1,720 |

## Emulator results

Each feature's own emulator scenarios were run again on the release build: siggifly/ipod-emulator
`5614573`, synthetic NOR, generic data. Times are emulator times.

| Feature | Run again | Result on the release build |
|---|---|---|
| Music sync, album art, report, notice, playlists, About | first syncs of 3 and 10 songs (6 covers), an incremental sync, playlists, a notice, About | pass: the same counts and times as the default build (art for 6 covers in 1.41 s); every report byte for byte the default build's unless a file was unreadable (below); About `1.3 GaryOS` |
| Photos | the 10 rows of [PHOTOS.md](PHOTOS.md#emulator-results) | 10 pass: the same counts, thumbnails and screens; the photo step's times within 0.3 % (26 photos in 10.35 s); the split menu's Photos preview says "26 Photos" |
| Native FLAC | the FLAC suites (42 tests, the six Music-menu cases among them), the menu test's drop cases on the release build (`VFLAC_GARYOS_UI=all`), and the checklist's test files | pass: the complete reference PCM in the audio FIFO at offset 1,972,224 for FLAC and for WAV, WAV never touching the bridge; the checklist's spoken FLAC bit for bit the WAV's, its 198 s FLAC complete; damaged and unsupported files take the native error path |
| Split main menu | every row's preview with the Music slideshow and the Photos count, the title bar, Settings > Split Menu off and on | pass: the other screens identical to the default build's; the preview follows after 0.50 s and slides in within about 0.2 s; a new cover every 7.6 s |
| Cover Flow and its card | from Music and by holding Select, the look, the wheel, the card (turn, wheel, Select then Select or Play, Menu), Play on a cover, a song playing on, 500 albums | pass: about 7 ms a frame without cover loads; the turn 22 to 23 frames in 382 to 385 ms; a card made in 17 ms (2 songs) to 46 ms (10); 10 slots |
| The split session's own scenarios | `menu`, `title`, `cf-music`, `cf-hold`, `card`, `card-back`, `cf-play`, `large`, `switch`, `regress` | pass; About, Albums and Songs pixel for pixel the default build's |
| 2048 | the 16 rows of the [games README](../ipod-video-games/README.md#emulator-results) | 15 pass. "Song playing" (the next song after 2048 quits) met the emulator's 0:00 stall: in 4 of 16 runs with 2048 and 1 of 20 without, not a significant difference; stock 1.3 stalls the same way. Timings as documented: a board frame 5.7 to 6.1 ms, moves of 37, 67 and 98 ms |
| Heap | Cover Flow and its card during FLAC playback, the photo scratch | pass: the table above |

Differences and known issues, none a regression of the merge:

- **Unreadable files in a FLAC build.** With `--flac`, the report lists every unreadable file under "could not be read or is unsupported" with the native FLAC limits, a damaged MP3 too. The default build keeps "damaged, or not what the name says".
- **Cover Flow with one album.** With a single album in the library, Music > Cover Flow does nothing visible: Apple opens a lone album's songs directly, and the next Select plays a song. This happens on the split menu's own build too.
- **500 albums.** The Music slideshow builds the album table at the main menu's first Music preview: 179 ms in the emulator, a 240 ms pause in the slide-in (about 0.6 s estimated on the iPod), after which Cover Flow's first open takes 76 ms.
- **The 0:00 stall.** In this emulator a song can stay at 0:00 when Select lands at some moments: the player's open waits on Apple's source-list lock (`0x17b44c`). Stock 1.3 stalls at 8 of 13 such moments, for WAV as for FLAC, and every such run played when Select came a little later. It is not known whether a real iPod does this.

## The upgrade from the installed build

Rehearsed, as each branch did, from a full-size sparse copy of the owner's head after the install (`garyos-plan/after.img`, read only) and the installed build `82bcfc6a…` ([MACOS.md](../ipod-video-hardware/MACOS.md#8-upgrading-an-installed-build) section 8):

- `make-plan.mjs`: one in-place stage of 792 sectors (405,504 bytes), OSOS `82bcfc6a…` to `eb382ad7…`, 8 sites and 17 UI sites; the partition table, `rsrc`, `aupd` and the hibernation area stay put.
- `write-sectors.mjs --file` wrote and read back the 792 sectors, and the head then equalled the plan's result (`ca01f1e6…`); `--restore` wrote them back and the whole 75,497,472-byte head equalled the original (`b6994e19…`) byte for byte.
- On a 4 GiB emulator drive made from that head, `82bcfc6a…` first synced 13 generic songs (no album art). Then the planned head:
  - with nothing new on the drive, kept the 13 songs and made the album art of 6 albums in 1.42 s, as the first start on the iPod will;
  - with a FLAC and 6 photos copied in, added the FLAC as a 14th song and the 6 photos;
  - showed About `1.3 GaryOS` with Songs 14 and Photos 6, and the split main menu with the Music slideshow.

## Not proven

Everything here ran in the emulator only. It has no sound and can't play AAC, and the iPod draws
about 3.4 times and reads covers about 4.4 times more slowly. These are the questions only the iPod
can answer, and [the checklist](../ipod-video-hardware/COMBINED-CHECKLIST.md) asks each of them:

- **FLAC:** the sound itself, sustained decoding on the iPod's CPU, scrub latency (a seek decodes from the start of the file: about 0.075 s per second skipped in the emulator), pause, Next and the end of a track, EQ, battery.
- **Sound beside the UI:** the Music slideshow is estimated at 22 to 25 % of the iPod's CPU while the main menu shows, and FLAC decodes on the same CPU.
- **AAC and Apple Lossless** on the combined build: the emulator can't play them, so FLAC's hooks passing them through is shown for MP3 and WAV only.
- **Photos:** the import time on the iPod's drive and CPU, the slideshow on the screen (the emulator does not composite it), the Hold switch.
- **The split main menu and Cover Flow:** their feel and timing (an estimated 23 to 26 ms a Cover Flow frame on the iPod), cover loading, the card's turn, the half-width title bar.
- **2048:** the Previous and Next key codes (taken from the emulator), and the first save on the iPod's drive.
- **The first start after the upgrade:** making the album art of the owner's library.
- Sleep, USB, low battery and alarms while Cover Flow or 2048 shows.
