# GaryOS games: 2048 in Extras > Games (experimental)

Extras > Games lists **2048** after Apple's Brick, Music Quiz, Parachute and Solitaire. Select it
and the game fills the screen; Quit goes back to the Games list. Music keeps playing. The game is
compiled into the GaryOS payload: no eApp, no files on the drive besides its save.

**Status: emulator only.** On the 2048 branch:
- `--ui games` is `dd081d10…` (7,823,360 bytes, LLVM-MinGW 20261020);
- `--ui all` includes it (`4ba15a64…`, with the split menu and Cover Flow);
- without `--ui`, GaryOS is `11cbde3f…`;
- builds without `games` are byte for byte those without this folder.

Since photos joined every GaryOS build, the combined build's hashes, its test build
(`--ui all --flac`) and the 2048 results on it are in [`COMBINED.md`](../ipod-video-sync/COMBINED.md).
There, without `--ui`, GaryOS is the photos build `da3dbee0…`. Nothing here has run on an iPod yet
(see [Not proven on hardware](#not-proven-on-hardware)).

## Playing

| Button | On the board | In a dialog |
|---|---|---|
| Menu | slide up | back (Resume, or leave a finished game) |
| Play/Pause | slide down | — |
| Previous | slide left | highlight up |
| Next | slide right | highlight down |
| Select | Paused: Resume, New Game, Quit | choose |
| Wheel | — | highlight up and down |

Two equal tiles that touch merge into their sum, which adds to the score; a new 2 or 4 appears
after every move that changed the board. Reaching 2048 shows "You win!" once (Keep Going, New
Game, Quit); a full board with no merge left shows "Game over" (New Game, Quit). Each step of a
slide is shown, as in Rockbox.

While 2048 shows, every button is the game's: Play/Pause does not pause the music and Previous and
Next do not skip, and the iPod does not go to sleep from a held Play/Pause (quit first). The backlight
and the idle timers restart at each button as they do in Apple's menus, and Now Playing does not open
by itself after 10 seconds without input, as during Brick.

The board and the best score are kept in RAM until the iPod restarts, and in
`iPod_Control\GaryOS\2048.sav` (written at Quit, at the end of a game and at 2048, never during a
move). The first open after a start reads it and resumes the board. When Apple puts up another
screen (a message, say), 2048 closes and that screen shows; Select on 2048 then resumes from RAM.

## How

The rules are Rockbox's (`rockbox-2048/game.c`, a pinned copy). The game runs over the Games list
the way iPod5.5Firm's Cover Flow runs over the Albums list: it draws whole frames into the CPU
framebuffer of the UI's display layer and sends them with the firmware's bind, dirty rows and flush
(the steps of Apple's full update `0x169718`), and while it shows, the firmware's own drawing is not
sent. On the way out the firmware draws its screen again (`0x21ac04` on the list's top view).

Apple's Games list is a browse list (class `0x677290`, element `0x6600`) fed by the Games screen's
provider (object `0x10a1d408`), whose container holds the built-in games and any titles in
`games_RO`. The list asks the provider for its row count (`'VMax'` of `0x6600`) and for each row's
title (element `0x6604`); the provider's two vtable words are wrapped to add one row and its title.
The list and the script's bytecode do not change.

| Word | Was | Through | What 2048 does |
|---|---|---|---|
| `0x666544` | `0x12e138`, the Games provider's lookup | `ui_hook_games_lookup` | `'VMax'` of `0x6600`: Apple's count + 1 |
| `0x66655c` | `0x12e8b4`, its row data | `ui_hook_games_row` | the title of the last row (`0x6604`): "2048" |
| `0x4fd670` | `0x12d890`, the script's binding of "a built-in game runs" | `ui_hook_games_busy` | true while 2048 shows: no Now Playing after 10 s |
| `0x6772c0` | `0x23b704`, the browse lists' event method | `ui_hook_list_event` (shared) | Select on the 2048 row opens it; while it shows, the wheel |
| `0x6701f0` | `0x1d81cc`, the UI handler | `ui_hook_ui_event` (shared) | while it shows, every key; the rest of the push that opened or closed it |
| `0x17ef8c` | `0x17ef98`, the display's damage callback | `ui_hook_damage` (shared) | while it shows, the firmware's drawing is not sent; another screen closes it |

All six go through the UI dispatcher (`../ipod-video-ui/uihooks.c`), which owns every hooked word of
GaryOS's UI features; `games.c` is asked first in the shared chains and returns at once unless 2048
shows or the call is about the Games screen. The three shared words are the ones Cover Flow and the
split menu use, changed once whichever features are built. The dispatcher asks the games only in
builds with them (`-DUI_FEATURE_GAMES`, from `recipe.mjs`), so `--ui split`, `--ui coverflow` and
`--ui split,coverflow` build the same bytes as without this folder.

**Keys.** The UI handler gets each key before the focused list, and alone gets its repeat, hold and
release. While 2048 shows, the hook takes every key event there, so the firmware never counts the
push (UI + `0x44`) and never sees the release. A push the firmware did count (the Select that opened
2048, or a key held as it opened) has its release taken and the count lowered, as `0x1d820c` does
(the method of iPod5.5Firm's Cover Flow and playlist folders); a push 2048 took keeps its repeat,
hold and release from the firmware even when 2048 has closed meanwhile. Select on the 2048 row never
reaches the firmware's list, whose provider has no entry for it. Each push calls `0x1d813c`, the
backlight and idle timer. Key codes: Select `0x6f`, Menu `0x6e`, Play/Pause `0x10`, Previous
`0x59`, Next `0x5a` (the last two from the emulator).

**Wheel.** Wheel events reach the list after the UI handler (which keeps the backlight on for
them); four ticks move a dialog's highlight one row, as one gesture moves one row of Apple's lists.

**Now Playing.** The script opens Now Playing after 10 s without input during playback unless it
may not interrupt the screen; one of its questions is the Games provider's `0x12d890` ("a built-in
game runs", provider + `0xd4`), which it reaches through the member pointer at `0x4fd670`
(iPod5.5Firm `re/now-playing-open.md`). The wrapper answers yes while 2048 shows. The UI handler
calls `0x12d890` directly and still gets Apple's answer.

**Look.** A 4 × 4 board of Rockbox's 48 × 48 tiles (`rockbox-2048/tiles.bmp`, turned into RGB565 C
at build time, in the build's output folder only) with 6-pixel gaps, 222 pixels square, and a panel
with the 2048 tile, SCORE and BEST; the text is this folder's own 5 × 7 font (`g2048_font.h`).
`node render.mjs OUT` draws each look on each screen with generic boards, and a labelled contact
sheet; look A (classic, panel on the right) is the one built.

## Save file

`iPod_Control\GaryOS\2048.sav`, 128 bytes, little-endian, made once (with the folder) and then
rewritten in place, so a save never allocates on the drive.

| Offset | Bytes | |
|---|---|---|
| 0 | 4 | `2048` |
| 4 | 4 | version, 1 |
| 8 | 4 | flags: 1 the board can be played on (not a finished game), 2 the 2048 tile was reached |
| 12 | 4 | score |
| 16 | 4 | best score |
| 20 | 16 | tiles, rows top down: 0 empty, n for 2^n (up to 17, 131072) |
| 36 | 88 | zeros |
| 124 | 4 | FNV-1a of bytes 0–123 |

A record that is not one (another magic or version, a bad checksum, a tile above 17) is ignored and
a new game starts. `make-save.mjs` writes records for tests (a board one move from the end, say).

## Memory and payload

In the payload, with `--ui games` (`build.mjs` report, `ui.bytes`):

| Object | Bytes |
|---|---|
| tiles (generated) | 82,944 |
| `g2048.c` (screens, moves, drawing) | 7,468 |
| `rockbox-2048/game.c` | 4,100 |
| `games.c` | 3,532 |
| `uihooks.c` and `uiweak.c` (the six hooks) | 724 |

The UI's common `uiart.c` and `uientry.c` add nothing without their features. The payload grows
from 162,608 to 260,080 bytes and `.bss` from 23,464 to 23,672; the image keeps 532,496 bytes free
below `0x7F8000`. No heap: the board, its state and the frame counters are static. The largest
stack frames are the save (512 bytes, with the 264-byte path record and the 128-byte record) and
the open that reads the save (480).

## Build and test

```sh
exp=source/firmware/experiments
node --test "$exp/ipod-video-games/games.test.mjs" "$exp/ipod-video-ui/recipe.test.mjs" "$exp/ipod-video-sync/build.test.mjs"
node "$exp/ipod-video-sync/build.mjs" --input package-13.osos.bin --output-dir OUT --ui games
node "$exp/ipod-video-games/render.mjs" mockups      # the looks, and a contact sheet
```

The tests and `render.mjs` need a host `clang` (on macOS Apple's; LLVM-MinGW first in `PATH` only
for `build.mjs`). `rockbox-2048/` must match its `SHA256SUMS`, as the sync's foldersync copy must.

## Emulator results

siggifly/ipod-emulator (`5614573`), synthetic NOR, a 2 GiB stock lab drive with the build
(`dd081d10…`) installed by `../ipod-video-marker/virtual-disk.mjs`; times are emulator time. Frames of Apple's screens stay in
the private lab, never in the repository.

| Run | Result |
|---|---|
| Extras > Games | Brick, Music Quiz, Parachute, Solitaire, **2048**, in Apple's font with Apple's arrow |
| Select on 2048 | a new board; Next, Previous, Menu and Play/Pause each slide it, the score grows |
| Select, the wheel to Quit, Select | the Games list with 2048 selected, the same picture as before 2048 opened |
| Select on 2048 again | the same board, from RAM |
| a restart, then 2048 | the board and best score read back from `2048.sav`, the same picture as before the restart |
| a save one move from the end, Play/Pause | Game over, saved; New Game; Quit |
| a save with 1024 1024, Previous | You win! with the score; Keep Going; the board plays on |
| a 30 s song playing; 2048 opened, two moves, Paused, Quit | at 65.9 s Now Playing shows the same song and time (2 of 10, 0:17) as a run without 2048 |
| a song playing, 2048 showing, 19 s without input | 2048 stayed (before the `0x4fd670` wrapper, Now Playing opened 10.2 s after the last key and closed it) |
| `--ui all` | Extras > Games from the split main menu; 2048 plays, pauses and quits; after it the split menu's previews and Cover Flow (open, the wheel, Menu) work; Brick launches and Menu leaves it; Menu in Paused resumes |
| Play/Pause on the 2048 row, then the Hold switch on with 2048 showing | nothing happens on the row; with Hold on, no button reaches 2048, and after Hold off they do |
| Select held 1.5 s to open, Next held, Select held on Quit | one open, one move, one close; the list stays as it was; the firmware's count of keys down is 0 after |
| the owner's installed head (`82bcfc6a`) upgraded in place by `make-plan.mjs` to `dd081d10…` | one stage of 519 sectors (265,728 bytes), the partition table unchanged; `write-sectors.mjs --file` on a full-size sparse copy of the head wrote and read back the 519 sectors, and `--restore` put the dump back |
| that planned head on a 4 GiB lab drive with no `GaryOS` folder | About shows `1.3 GaryOS`; 2048 plays, saves (making the folder and the file) and quits |

All rows were run on `dd081d10…` (`--ui all` on `4ba15a64…`, with the UI's final split menu and
Cover Flow), except the Hold switch row and Brick and Menu in Paused under `--ui all`, run on
`bdb3a288…`: the same game before its rebase onto the UI branch's split menu and Cover Flow.

Timing, from the build's `games_diag` counters (`--dump-words=ADDR:0x60`, the address in the build's
symbols): a board frame draws in 5.7–6.1 ms and a dialog frame in 12.5–13.1 ms (the dimmed board); the
emulator sends a frame in 0.2–1.2 ms. A move is 37 ms with one step (45 ms when it ends the game),
67 ms with two and 98–100 ms with three: each step stays 30 ms on the screen (the UI task sleeps),
then the frame with the new tile.
On a real iPod the send takes longer (iPod5.5Firm measured 11–16 ms for Cover Flow's full frames on a
5.5G), within the 30 ms of a step.

## Not proven on hardware

- Previous and Next codes (`0x59`, `0x5a`) on the real buttons; Select, Menu and Play/Pause are the
  codes Cover Flow uses on real iPods.
- The time to draw and send a frame, and the feel of the wheel's four ticks a row.
- The first save (the folder and the file) on the iPod's drive, and how long a save takes when the
  drive has to spin up (the UI waits for it).
- Sleep, USB, low battery and alarms while 2048 shows (the damage hook should close it and let their
  screens show); the Hold switch behaved in the emulator.
- Titles in `games_RO` beside 2048 (it stays the last row; not tried).
- Whether the script asks `0x12d890` for anything else that matters while 2048 shows.
