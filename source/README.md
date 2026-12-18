# RevisionOS source code

This directory contains the GPL-3.0 corresponding source code for the RevisionOS binaries, recipes, extensions, games, and desktop installer distributed in this repository. Apple copyrighted firmware bytes and personal NOR backups are never included; building firmware images reads from your own copy of `iPod_38.2.0.5.ipsw`.

## Layout

| Folder | Contents |
|---|---|
| `firmware/core/` | RevisionOS core firmware, extension loader, UI runtime, settings store, SDK, and recipe generator |
| `firmware/extensions/` | Loadable `.rvx` modules (`iap2`, `lyrics`, `appearance`, `flac`, `codec`, `opus`, `vorbis`, `wavpack`, `hires-wav`, `foldersync`, `listening-stats`, `recently-added`, `starred-songs`, `years`, `playback-queue`, `hold-standby-clock`, `silent-remote-volume`, and upstream extensions) |
| `firmware/themes/` | `.rvt` theme compiler, Classic dark theme rules, and Flat theme |
| `games/eapp-sdk/` | Native `.eapp` SDK and packaging tools |
| `games/homebrew/` | Native `.eapp` homebrew games and apps (`2048`, `dice`) |
| `games/doodle-jump/` | Native `.eapp` Doodle Jump port source (requires your own extracted J2ME assets) |
| `games/plants-vs-zombies/` | Native `.eapp` Plants vs. Zombies port C source and Makefile (`make build/pvz.eapp` builds `pvz.eapp` directly with `eapp-sdk`) |
| `host/` | Rust host crates (`reprise-cli` recipe assembler, `reprise-bundle`, and `reprise-device`) |
| `installer/` | Cross-platform Revision Manager desktop app (Tauri 2, Rust `revisionos-core`, and React/TypeScript UI) |

## Prerequisites

- Bare-metal ARM GCC toolchain (`arm-elf-eabi-` or `arm-none-eabi-`) for firmware, extensions, and `.eapp` games
- Python 3.10+ (with `pytest` for core unit tests)
- Rust toolchain (stable) for `host/` and `installer/`
- Node.js 20+ for the `installer/` frontend

## Build examples

### 1. Build the `reprise` host assembler

```bash
cd source/host
cargo build --release -p reprise-cli
```

### 2. Test core and build the extension SDK

```bash
cd source/firmware/core
PYTHONPATH=tools pytest -q
python3 tools/build.py sdk --cross-prefix arm-elf-eabi- --out .build/sdk
```

To build non-distributive firmware recipes (`firmware.json`, `firmware.data`) or a local `revision.bin`, pass your decrypted local Apple 2.0.5 inputs via `--inputs` and the `reprise` binary via `--assembler`.

### 3. Build `.rvx` extensions

```bash
make -C source/firmware/extensions SDK="$(pwd)/source/firmware/core/.build/sdk" CROSS_COMPILE=arm-elf-eabi-
```

Run host unit tests for individual extensions such as `lyrics` and `iap2`:

```bash
make -C source/firmware/extensions/lyrics check SDK="$(pwd)/source/firmware/core/.build/sdk"
make -C source/firmware/extensions/iap2 check SDK="$(pwd)/source/firmware/core/.build/sdk"
```

### 4. Build `.eapp` games and apps

```bash
make -C source/games/homebrew SDK="$(pwd)/source/games/eapp-sdk" CROSS_COMPILE=arm-elf-eabi-
```

### 5. Test and build the desktop installer

```bash
cd source/installer/crates/revisionos-core && cargo test
cd ../.. && npm install && npm run check
```

To build native desktop installers (`deb`, `rpm`, `AppImage`, `dmg`, `exe`), run `npm run tauri build` inside `source/installer/`. See `source/installer/README.md` for Linux WebKitGTK system dependencies.

## Experimental iPod Video tools

The [iPod Video hardware toolkit](firmware/experiments/ipod-video-hardware/README.md) is separate
from the Classic RevisionOS installer. It supports read-only firmware-head backup and inspection
for Windows MBR/FAT32 and supported Mac Apple Partition Map/HFS-family layouts. This is not a
music backup. Mac-format installation and conversion are not supported: the experimental GaryOS
music-sync build and its write planner still require MBR/FAT32.
