# iPod Video: the iPod classic's split main menu and Cover Flow (experimental)

GaryOS's main menu and Cover Flow as on the iPod classic (6th and 7th generation), on Apple's firmware 1.3
for the iPod Video (5th generation, package 13), built into GaryOS with `build.mjs --ui`:

- **Split main menu.** The list keeps the left half; the right half, full height, previews the highlighted
  row, and the title bar covers the list's half only. Settings > Split Menu turns it off (Apple's main menu).
- **Cover Flow.** Music > Cover Flow (first in the Music menu, as on the classic) and Select held in the
  Albums list open the albums as covers in perspective; Select flips a cover over to its songs.

**Status: emulator only.** Nothing here has run on a real iPod. Every hooked word is checked against Apple's
image before the build changes it, `--ui none` (the default) builds GaryOS without the UI byte for byte
(`11cbde3f…` on the split menu's own branch; `da3dbee0…` with photos in the combined build,
[`COMBINED.md`](../ipod-video-sync/COMBINED.md)),
and an upgrade from the build installed on the owner's iPod is one in-place stage (rehearsed on a copy of its
firmware partition; see [Hardware](#hardware)). Apple's firmware bytes are never in this repository: the build
copies Apple's stock View and Menu records out of the image you supply, into its output folder only.

## What it does

### The main menu

The list ends at x 160. Beside it, half a second after the highlight settles on a row, that row's preview
slides in from the right (0.27 s, quintic ease-out) under the list's shadow, as on the classic:

| Row | Preview |
|---|---|
| Music, and rows the menu adds (Playlists, Albums, …) | your album covers, one at a time, each filling the pane and slowly panning, then a 0.7 s crossfade to the next, in random order; without art, a note and the number of songs |
| Photos | the number of photos, as About counts them; "No Photos" without a Photo Database or with none in it |
| Videos | "No Videos" (GaryOS syncs no videos) |
| Extras | an analogue clock and the date, in the iPod's language |
| Settings | the iPod's name, a storage bar and the free space (About's figures) |
| Shuffle Songs | the iPod's name, the shuffle sign and the number of songs |
| Now Playing | the song's cover (Apple's own image of it), title, artist and album |

The pane runs the full height: on the settled main menu the title bar covers x 0–159 only, with "iPod" at its
left and the play state and battery at its end, as on the classic. Every push and pop, and every other screen,
keeps Apple's full-width title bar.

The covers pan at about 7 frames a second, a pixel at a time, a new one every 7.6 s. While the backlight is
off the picture stands still. A new cover is read only while the drive is already on, so the menu never wakes
it; in between the show goes on with the covers it has.

**Settings > Split Menu** (after Main Menu) is On or Off, kept in `iPod_Control\iTunes\GaryOSSplitMenu` (`0`:
Off; no file: On). Changing it saves the iPod's settings and restarts it, because 1.3 builds its screens once,
at the start; Off is Apple's main menu.

### Cover Flow

- **Music > Cover Flow** is the Music menu's first row; Select held for half a second on an album in the Albums
  list opens Cover Flow at that album (a short push still opens the album).
- Albums are in the classic's order, by artist and then album, on a white ground: the middle cover 128 px, the
  others turned edge-on to it as walls, three a side at rest, all with reflections; the album and its artist
  under them in Apple's font. An album without art shows a blue tile with a white double note.
- The wheel moves one album per 4 wheel positions; each move eases out over 1 s and restarts from where the
  covers are, so a fast turn flows.
- **Select** turns the middle cover over (0.39 s, its right edge coming forward) to a card of its album's songs
  in Apple's order with their lengths; the wheel moves the highlight (with the click) and the card scrolls as
  Apple's lists do. Select on a song opens Apple's songs of that album at the song, and the next Select (or
  Play) plays it. Menu turns the card back, even halfway through a turn.
- **Play** on a cover, while nothing plays, plays its album from its first song (Now Playing opens); while a
  song plays, Play pauses it as everywhere, and Cover Flow stays.
- **Menu** goes back: from Cover Flow to the Albums list, or to Music when it was opened from there.

## How

### Hooks

`recipe.mjs` lists every changed word with the word Apple's image must hold there; the build refuses any other
image and asserts that no other word changes. Each hook runs in `uihooks.c`, which asks the feature modules in a
fixed order (weak defaults in `uiweak.c` leave everything to Apple). None of these words is one of the sync's
six or the native FLAC build's two (`0x1287c8`, `0xdc8b0`).

| Word | Apple's | Now | Used by |
|---|---|---|---|
| `0x6772c0` | `0x23b704`, the browse lists' event method | `ui_hook_list_event` | Cover Flow, 2048 |
| `0x6701f0` | `0x1d81cc`, the UI event handler | `ui_hook_ui_event` | Cover Flow, 2048 |
| `0x17ef8c` | `0x17ef98`, the display's damage callback | `ui_hook_damage` | Cover Flow, title bar, 2048 |
| `0x17ef94` | `0xc3004`, the screen's end-of-drawing callback | `ui_hook_flush` | title bar |
| `0x6776f8` | `0x23ca4c`, the menu lists' activate method | `ui_hook_menu_activate` | Music > Cover Flow |
| `0x21f254` | `push {r3–r7, lr}`, the general lookup | `b ui_hook_lookup` | labels, the pane |
| `0x677a14` | `0x244924`, the text label's draw | `ui_hook_label_draw` | the pane, title bar |
| `0x6701ec` | `0x1d93c4`, the status object's events | `ui_hook_status_event` | the pane's timer |
| `0x670fa8` | `0x21f37c`, the provider's notify | `ui_hook_notify` | the pane (song changes) |
| `0x66c94c`, `0x66c950` | `0x190b00`, `0x1919d8`, Settings' get and set | `ui_hook_settings_*` | Split Menu |
| `0x337428` | View 24430's table entry (`0x1a41c4`, `0xd0`) | the split View | the main menu |
| `0x333234` | Menu 24440's entry (`0x176d54`, 404) | Music with Cover Flow | Music > Cover Flow |
| `0x33324c` | Menu 24598's entry (`0x176f3c`, 724) | Settings with Split Menu | Split Menu |

`--ui split` changes the words of the main menu and Split Menu, `--ui coverflow` those of Cover Flow and its
Music row, `--ui games` those of 2048 in Extras > Games ([`../ipod-video-games`](../ipod-video-games/README.md));
`--ui all` all three. The hooks ask 2048 only in builds with it (`-DUI_FEATURE_GAMES`), so the builds without
it are byte for byte those without its folder.

### The main menu

- **The View.** `layout.mjs` reads Apple's View 24430 (the main menu: a scroll bar and the list) from the
  image, checks it against its SHA-256, moves the scroll bar's right edge to −160 (the list's right edge is the
  scroll bar's left) and adds a text label element (ID `0x7e60`, unused in the image) over the pane. The new
  View goes into the payload and the View's table entry points at it. The edge format and the method are
  iPod5.5Firm's Split layout (`re/home-screen.md`), which ran on a real 5.5G at ⅔–⅓.
- **The pane.** The lookup answers the label's text, so Apple draws it, and its draw puts the pane's picture
  there instead (`splitpane.c`). The picture is 160 × 240, drawn into Apple's own off-screen images on Apple's
  heap while the main menu shows (`panedraw.c` holds the pixel work). A timer on Apple's status object (as
  iPod5.5Firm's split-clock does, on a real iPod) follows the highlight, which the main menu's list keeps; the
  notify hook redraws Now Playing when the song changes. The Photos number is About's own text (`Str 0x63ca`),
  asked for only when Apple's photo library (music library + `0xd0c`) is loaded.
- **The Music slideshow** (`pane_music.c`). Each cover is scaled once, bilinear, in slices of 24 rows spread
  over the frames of the cover before it, into the part its pan shows (at most 224 × 258); a frame copies rows
  of that at whole-pixel offsets, or blends two in the crossfade. A frame does at most one more step: one
  cover's read or one slice. Only the first frame of a showing scales its cover whole, so the main menu comes on
  screen with it. Apple's 1.3 powers the drive off about a second after its last access and a read then waits
  for it to spin up, so a new cover is read only while `GPO32_VAL` bit 30 says the drive is on; the last two
  covers stay on Apple's heap from one showing to the next. Apple's backlight task keeps its state in the byte
  at `0x1081ff40` (0 off); while it is 0 the pan stops. Three switches at the top of the file (`KEEP_COVERS`,
  `DRIVE_GATE`, `FIRST_AT_ONCE`, all 1) turn these choices off for a test.
- **The title bar** (`titlebar.c`). 1.3 draws the title bar (View 24506, rows 0–23) apart from the screens
  (View 24085, from row 24), so no layout can give the pane rows 0–23. Apple reports every drawn rectangle to
  the damage callback and then calls the end-of-drawing callback, which sends the dirty rows to the LCD. Just
  before that send, when the main menu is the settled screen, `titlebar.c` keeps a copy of Apple's rows 0–23,
  writes the half-width bar built from them (Apple's picture of the bar, the title moved left, the play state
  and battery moved to x 160) and the pane's rows 0–23; when anything else shows it puts Apple's rows back.
  The LCD never shows an unfinished bar: the rows change only between the end of Apple's drawing and the send.
- **The entries** (`menus.mjs`, `uientry.c`). Music > Cover Flow is a copy of Apple's Albums item, so Apple
  opens the Albums list and Cover Flow opens over it; Split Menu is a copy of the Sound Check row. The labels
  come from the lookup hook. Split Menu is read at the first View lookup, before 1.3 builds its screens.

### Cover Flow

- **Covers** (`uiart.c`). The album table is built from the library Apple keeps in RAM, again only when the
  library changes, and sorted by artist, then album. Each album's cover comes from `iPod_Control\Artwork`:
  ArtworkDB links images to tracks; the 200 × 200 image (else the 100 × 100) of one of its tracks, from GaryOS's
  `F1029_50.ithmb` or iTunes's `F1029_N.ithmb`, read through a kept-open file. The pane uses the same layer.
- **Drawing** (`cfdraw.c`). The classic's geometry (RockWheel's measured model): each screen column shows the
  nearest cover in it, drawn in strips of 8 columns from a 128 × 128 texture with its reflection faded once.
- **Events and screen** (`coverflow.c`, adapted from iPod5.5Firm's cover-flow 0.6.8, which ran on a real 5.5G):
  the hold of Select, the event copies through Apple's dispatcher, the frame timer, a copy of Apple's screen
  and Apple's own drawing kept off the LCD while Cover Flow shows.
- **The card** (`cfcard.c`, `coverflow_card.c`). The card is drawn once, when it opens, into a 256 × 256
  texture: the blue head with the album and artist, then the songs (by disc, then track number, from the
  library in RAM) in the Type of Apple's list rows, measured with Apple's own fit (`0xe1d38`) and ended with an
  ellipsis when too wide. The turn warps that texture (`cf_draw_quad`); flat, a move of the highlight sends
  only the two rows it changes.
- **Playing from the card** goes through Apple's own screens: Cover Flow closes on Apple's Albums list at the
  album's row, Apple opens its songs on the user's own push of Select, and a firmware timer highlights the song
  in them; the user's next Select plays it, as from Apple's list. Starting the song at once (one push, with a
  push of Select sent through Apple's dispatcher) is in the code behind `CARD_PLAY`, off: in the emulator a
  song started that way, within moments of Cover Flow closing, stayed at 0:00 in about a third of the runs (so
  did a song started by Apple's own Play over Cover Flow, without the card), and Apple's next change of song
  then waited up to 60 s for it; a song started from Apple's list never did.

## Memory

Code and fixed data go into GaryOS's payload after the sync's, at `0x736800` and below `0x7F8000`. The sync
alone takes 162,608 bytes there (with `.bss`); `--ui split` adds 39,776, `--ui coverflow` 45,616 and
`--ui split,coverflow` 77,744 (7,424 of them `.bss`), leaving 552,224 bytes below `0x7F8000` (2048's own:
[`../ipod-video-games`](../ipod-video-games/README.md#memory-and-payload)). The deepest stack frame is
608 bytes. Everything larger comes from Apple's general heap (`0x25a974`), only while it is on screen, and fails
soft (a placeholder, a still picture, Apple's main menu, Apple's songs instead of the card) when Apple's heap is
short. In the emulator, with 2.6–2.9 MB free at the menus:

| While | Uses | Kept after |
|---|---|---|
| the main menu shows | 164 KB: the pane's images; the slideshow 311 KB more (two scaled covers, a source cover), up to 392 KB | the title bar's copy (15 KB), the last two covers (160 KB) |
| Cover Flow shows | 0.9 MB: 10 covers of 48 KB, the screen's copy, the source cover | the album table (29 KB at 500 albums) |
| the card shows | 153 KB more: its texture (128 KB), its songs | nothing |

## Build and test

```sh
exp=source/firmware/experiments
node --test $exp/ipod-video-sync/build.test.mjs $exp/ipod-video-ui/*.test.mjs
clang -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unknown-warning-option \
  $exp/ipod-video-ui/panedraw.test.c $exp/ipod-video-ui/panedraw.c -o /tmp/panedraw-test && /tmp/panedraw-test
node $exp/ipod-video-sync/build.mjs --input package-13.osos.bin --output-dir OUT --ui all
```

`--ui` takes `none` (the default), `all`, or a comma-separated list of `split`, `coverflow` and `games`. The
report lists the UI's sites, each object's size and the deepest stack frames. The node tests check the
recipe, the View and Menu edits and the build, and
build and run the C host tests with the host's `clang` (Apple's on macOS): `cfdraw.test.c` (Cover Flow's
frames), `uiart.test.c` (the album table and covers), `cfcard.test.c` (the card and its turn) and
`pane_music.test.c` (the slideshow against stand-ins for Apple's clock, heap, drive and backlight);
`panedraw.test.c` (the pane's pixel work) runs on its own. Tests use synthetic data only.

Builds from this folder with LLVM-MinGW 20261020, without photos (the split menu's and 2048's branches):
`--ui split,coverflow` `b63cfa33…` (7,804,928 bytes), `--ui split` `c988ffd3…`, `--ui coverflow` `4b2b2a4f…`;
`--ui none` `11cbde3f…`; `--ui all`, with 2048, `4ba15a64…`.

In the combined build, every UI object is byte for byte the same, and photos are in every build:
- `--ui all`: `0aeddf6a…`;
- the test build `--ui all --flac`: `eb382ad7…`;
- `--ui none`: `da3dbee0…`.

See [`COMBINED.md`](../ipod-video-sync/COMBINED.md).

## Emulator results

siggifly/ipod-emulator at `5614573` with the lab of the [sync](../ipod-video-sync/README.md#build-and-test),
generic samples (`make-samples.mjs --batch art`: 7 albums, one without art; `--large 5000 --varied --art`:
500 albums). Times are emulator times; the iPod draws about 3.4 times and reads covers about 4.4 times more
slowly (iPod5.5Firm's measurements of its Cover Flow and album art on a real 5.5G).

### The main menu

| What | Result |
|---|---|
| Previews | each row's, 0.50 s after the highlight settles, sliding in for 0.27 s (pane 1.7 ms and LCD copy 1.4 ms a frame); Photos "27 Photos" on a drive with 27 generated photos, as About counts them, and "No Photos" on one without a Photo Database |
| Title bar | half width on the settled main menu; Apple's full-width bar through every push and pop, also after three Menus in a row |
| Music slideshow | about 7 frames a second while panning, 2.3 ms a frame (3.3 ms with a slice of the next cover); the first cover with the first frame (25 ms); crossfades at about 16 frames a second; the CPU 6.6–7.3 % busier at the idle main menu, 6.7 % while a song plays, 0.6 % with the backlight off |
| Heap | pane 164 KB, slideshow 311 KB at setup (392 KB at most); 2.3 MB still free |
| Settings > Split Menu | Off: the settings saved, a restart, Apple's main menu and the row Off; On again: the split menu |
| Unchanged screens | About, the Albums list and an album's songs: pixel for pixel those of `--ui none` |

### Cover Flow

| What | 7 albums | 500 albums |
|---|---|---|
| Open, once Apple's Albums list is there | 63 ms (from Music > Cover Flow, the first frame 0.50 s after the push of Select) | 78 ms (0.64 s) |
| A frame while the covers move | 6.9 ms (5.9–8.2) | 7.6 ms (6.6–9.1) |
| A cover's read and scaling | 10–12.5 ms | the same |
| The album table, once per change of the library | | 146 ms |
| Heap while shown | 0.9 MB, all back when it closes | the same |
| The card | made in 18 ms (2 songs); the turn 23 frames in 0.38 s (10.8 ms average, 16.8 at most); a move of the highlight 1.7–2 ms, a scroll 10–14 ms | made in 46 ms (10 songs) |

Both entries, the wheel to both ends, Menu back to the Albums list or to Music, the card (turn, wheel, Menu,
a turn reversed halfway), Select on a song then Select ("2 of 2" playing), Play on a cover (its album plays) and
Play while a song plays (it pauses; Cover Flow stays) all work in the emulator. The emulator's own limits: a
song started within moments of Cover Flow closing sometimes stays at 0:00 (Apple's own Play over Cover Flow
too; see [the card](#cover-flow-1)); on the 500-album drive, whose songs last 30 ms, Apple's own Select of a
song can freeze its screen with or without this UI.

## Hardware

**Ready for a test; not tested.** From the build installed on the owner's iPod (`82bcfc6a…`),
`--ui split,coverflow` (`b63cfa33…`) is one in-place stage of 488 sectors, with the sync's 6 words and the
UI's 14 among them. It was
rehearsed on a full-size copy of the owner's disk start after the install: the written start is the plan's, and
`--restore` puts the installed build back byte for byte ([`MACOS.md`](../ipod-video-hardware/MACOS.md) section
8). Settings > Split Menu Off gives Apple's main menu without reinstalling.

The combined test build `eb382ad7…` (`--ui all --flac`, with photos) is one in-place stage of 792 sectors,
rehearsed the same way. It has one checklist for all its features:
[`COMBINED-CHECKLIST.md`](../ipod-video-hardware/COMBINED-CHECKLIST.md).

Estimates for the iPod (the emulator's times × 3.4 for drawing, × 4.4 for reading covers):

| What | On the iPod, estimated |
|---|---|
| A Cover Flow frame | 23–26 ms: about 40 frames a second (the timer asks every 15 ms) |
| A cover's read | 45–55 ms; Cover Flow opens with three: about 0.3 s after Apple's Albums list |
| The album table at 500 albums | about 0.5 s, once per change of the library |
| The card's turn | about 37 ms a frame: some 10 frames in its 0.39 s (it is timed, so it ends on time) |
| The Music slideshow | 22–25 % of the CPU while the main menu shows with the backlight on; about 2 % with it off |
| The pane's slide | about 10 ms a frame (the timer asks every 25 ms) |

To check on the iPod, after the owner's approval of the plan:

1. About shows `1.3 GaryOS`; the split main menu, its half-width title bar, each row's preview; no flicker of
   the title bar through pushes and pops.
2. The Music preview pans smoothly, does not wake the drive, and music playing meanwhile does not skip (the
   slideshow's CPU share is the largest unknown).
3. Cover Flow from Music > Cover Flow and by holding Select in Albums: smoothness, the wheel, the captions.
4. The card: the turn, the wheel, Select on a song then Select; Play on a cover; Menu.
5. Settings > Split Menu Off, then On (each restarts the iPod).

Unproven on hardware, besides the timings above:

- audio while the slideshow or Cover Flow runs (the emulator plays no sound);
- the half-width title bar, written between the end of Apple's drawing and its send to the LCD;
- the ½–½ layout (iPod5.5Firm ran its ⅔–⅓ on a real 5.5G, ½–½ only in static and emulator checks);
- the drive's power bit (`GPO32_VAL` bit 30) and the backlight byte (`0x1081ff40`), read from Apple's code and
  seen in the emulator;
- the hold of Select (Apple's hold event, half a second) and one album per 4 wheel positions, which may feel
  different on a real wheel;
- the restart after Settings > Split Menu (`0x94e08`, then `0x1630`);
- Apple's heap with a real library: the main menu takes up to 0.55 MB and leaves at least 512 KB free;
  Cover Flow and its card take about 1.1 MB with no such reserve (Cover Flow opens only if all of its 0.9 MB
  is there, else Apple's list stays; the card, else Apple's songs);
- Play on a cover, which in the emulator sometimes leaves a song at 0:00 (Apple's own Play over Cover Flow too).

## Not done

- Playing a song from the card with one push (`CARD_PLAY` is off): Select on a song shows Apple's songs at it
  first.
- Menu in Now Playing goes back to Apple's songs, not to the card: going back to the card means keeping Apple's
  screens off the LCD, which broke Apple's slides in the emulator.
- The Photos and Videos previews show a number or a placeholder, not pictures; GaryOS syncs no videos.
- The pane's own words ("No Photos", "Photos", "No Videos", "free", "Songs") are English in every language.
- Only ½–½, no ⅔–⅓.
- Cover Flow from Music and the Albums list only (not from Artists or playlists); Menu goes back to the Albums
  list at the album Cover Flow opened on, not the one in the middle.
- Nothing has run on an iPod.
