# rockbox-2048: the pinned rules and tiles

`game.c`, `game.h` and `tiles.bmp` are copies of `source/games/homebrew/games/2048/` (commit
`3b3fb12`), unchanged: Rockbox's 2048 by Franklin Wei (`apps/plugins/2048.c`, the tile artwork) and
the high score table by Linus Nielsen Feltzing (`apps/plugins/lib/highscore.c`), GPL-2.0-or-later,
as adapted for RevolaOS (see `source/games/homebrew/NOTICE`). Each file keeps its header.

GaryOS's games build (`../recipe.mjs`) refuses to build when a file differs from `SHA256SUMS`, as
the music sync does for its pinned foldersync, so a change elsewhere in the repository never
changes GaryOS. Updating the copy is deliberate: replace the files, regenerate `SHA256SUMS`, and
record the new build's hash.

`eapp.h` is GaryOS's own: game.c includes the eApp SDK's header for `eapp_random()` alone, and
`../g2048.c` defines that function. `tiles.bmp` becomes RGB565 C at build time, written only to the
build's output folder.
