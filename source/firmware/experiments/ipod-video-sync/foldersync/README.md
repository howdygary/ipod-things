# Pinned foldersync

The parts of [foldersync](../../../extensions/foldersync/README.md) that the iPod Video music sync
compiles into the firmware, copied unchanged from commit `fa47102`, the sources of the build first
installed on hardware (`82bcfc6a…`):

- the library sync: `libsync.c`, `libsync.h`, `tables.h`, `audio_tags.h`;
- the album art decoder: `rbjpeg.c`, `rbjpeg.h`, `rbjpeg_idct.h`, `dither565.c`, `dither565.h`,
  `bluenoise.h`.

RevisionOS keeps developing foldersync for the iPod Classic; v1.80.0 changed `audio_tags.h`, which
gave a different, untested GaryOS build. With this copy, the firmware changes only when GaryOS
changes. `../build.mjs` refuses to build unless every file here matches [`SHA256SUMS`](SHA256SUMS)
and no file is missing or added.

To take a newer foldersync deliberately: copy the files, regenerate `SHA256SUMS`
(`shasum -a 256 *.c *.h > SHA256SUMS`), run the tests, test the new build in the emulator, and
record its hash in `../README.md`.
