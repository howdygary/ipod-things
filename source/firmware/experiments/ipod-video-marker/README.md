# Experimental iPod Video marker (M1a)

**Offline proof of concept, not iPod Video support or an installer. Do not flash
the output.** Neither emulator display nor physical-device behavior has been
validated. The supported RevisionOS Classic installer is unchanged.

The ARMv4T hook is intended to change only Settings > About's software value from
`1.3` to `1.3 RevisionOS`. It forwards every draw to Apple's original method
exactly once, preserving the view and options. Other labels, other text values,
playback, files, and boot logic are not intentionally changed. This does not load
RevisionOS core or extensions.

## Input and build

Requires Node.js with `node:test` and LLVM tools on PATH: `clang`, `ld.lld`,
`llvm-readelf`, `llvm-objdump`, and `llvm-objcopy`. The build uses ARM7TDMI,
ARM-state instructions, soft float, and no runtime library. It does not use or
modify the Classic ARM926 toolchain.

Use a private, lawfully obtained `iPod_13.1.3.ipsw`. Extract its ZIP member
`Firmware-13.6.3` without invoking iTunes. Within that member the unchanged OSOS
occupies bytes `[0x4600, 0x73a000)`. For example, after extracting the member to a
private directory:

```powershell
node -e "const fs=require('node:fs');fs.writeFileSync(process.argv[2],fs.readFileSync(process.argv[1]).subarray(0x4600,0x73a000),{flag:'wx'});" 'C:\Private\Firmware-13.6.3' 'C:\Private\package-13.osos.bin'
node .\source\firmware\experiments\ipod-video-marker\build.mjs --input 'C:\Private\package-13.osos.bin' --output-dir 'C:\Private\video-marker'
```

The input must be exactly 7,559,680 bytes with SHA-256
`f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7`.
Package 25 is deliberately not accepted. The archive is a research baseline,
not proof that this is the firmware installed on a particular iPod.

The output directory's parent must already exist, the directory itself must be
new, and it must be outside this Git worktree. Outputs include `patched.osos.bin`,
the payload and ELF, relocation/attribute/disassembly reports, stack usage, and
`build.json` with hashes. Never commit or distribute firmware outputs. This
builder opens regular local files only; it has no device, partition, restore,
or flashing operation.

## Evidence and bounds

The recipe checks the complete input hash and size, the original draw pointer
`0x244924` at `0x677a14`, the `0xaa55aa55` end marker at `0x7358c0`, and empty
padding after that marker. It changes only that vtable pointer and a payload
starting at `0x7358d0`, bounded by the original image end `0x735a00` (304 bytes).
The linker rejects mutable data and excess payload size. No OSOS growth,
resource relocation, new heap reservation, or separate RAM arena is involved.

The About version is element 11 of View 24540, generic-label class `0x1580`,
element ID `0x63f8`. The provider's `0x63f8` case calls the version formatter at
`0x9ee70`. The constructor at `0x21af84` copies the resource element ID to object
offset `0x1c`. The generic label constructor selects vtable `0x677920`, whose
draw slot at `+0xf4` points to `0x244924`. This allows a vtable-only hook: the
unrelated row-label path that directly calls `0x244924` is left alone.

The reset path at `0x27c..0x294` compares masked image-end and data-region
literals; RAM initialization at `0xc90` uses the image-end literal at `0xdec`
and data-region base `0x10800000` at `0xdf0`. The proposed payload remains inside
the existing image and below that 8 MiB data boundary. Its physical SDRAM alias
is `0x107358d0`, also within 32 MiB starting at `0x10000000`. It neither assumes
64 MiB nor changes Apple's RAM detection. Static evidence is not proof against
all runtime overwrites, DMA, or actual-board differences.

With LLVM 23.1.4 the payload is 111 bytes, adds zero stack bytes, and has two
resolved relocations: a branch to Apple's draw method and a pointer to the
marker string. The candidate image SHA-256 is
`8e89d9b2fd48222545eae24911f176d010bcefcf16e713207f902202a221a7b3`.
Different toolchains must be reviewed again; inspect the emitted reports.

## Local checks

```powershell
node --test .\source\firmware\experiments\ipod-video-marker\build.test.mjs
clang -std=c11 -O2 -Wall -Wextra -Werror .\source\firmware\experiments\ipod-video-marker\marker.c .\source\firmware\experiments\ipod-video-marker\marker.test.c -o C:\Private\marker-test.exe
& C:\Private\marker-test.exe
```

Synthetic fixtures contain no Apple firmware. These checks cover rejected
inputs/padding/overflow, write boundaries, exact About-text selection, unchanged
other labels, and exactly-once forwarding. Native tests do not emulate the iPod.

The inspected Windows release of
[siggifly/ipod-emulator v0.4.0](https://github.com/siggifly/ipod-emulator/releases/tag/v0.4.0)
requires a user-supplied 1 MiB NOR dump, including for its documented warm-boot
recipe. No such dump is available. Newer source has synthetic-NOR support, but
requires a Rust build toolchain not present in the investigation environment.
No boot, rendered marker, audio, or flash-adapter behavior is claimed.

## Gate before any separately approved device test

First obtain and verify two matching backups of the actual firmware partition
and a separate data backup; establish the board, adapter, sector size, partition
layout, RAM, installed OSOS hash, and zero stock OSOS entry offset. A1136,
PA002LL, and software version 1.3 alone do not establish all of these.

The prospective method is an OSOS-only write, not iTunes custom restore or the
Classic RevisionOS installer. Rockbox's pinned
[`write_firmware()`](https://github.com/Rockbox/rockbox/blob/f17046eee12aa3bf9e7a6ad2ae653abf55ecb520/utils/ipodpatcher/ipodpatcher.c)
implements `--write-firmware-bin`: it writes sector-padded OSOS to the existing
firmware partition and updates that image's length, entry offset, and additive
checksum in the firmware directory. It does not intentionally write NOR,
`aupd`, `rsrc`, `hibe`, or the music/data partition. This is a source-reviewed
candidate mechanism, **not an approved command to run**. That implementation
does not check every short read/directory write and lacks a complete partition
size check; a reviewed, hardened writer and byte-for-byte readback are required
before recommending a test. Its raw `.bin` path has no model/hash guard.
Windows `ipodpatcher` even requests RW handles for scan/read operations.

Only after explicit approval and those gates would a test write the candidate,
read it back, reboot, and inspect Settings > About. Restore the backed-up stock
OSOS after the bounded test. If stock cannot boot, recovery would attempt
Apple bootloader Disk Mode (often called "ROM Disk Mode": reset with Menu +
Select, then hold Select + Play/Pause) and a normal iTunes Restore.
That is **not guaranteed recovery**: it depends on an intact NOR bootloader,
power, USB, and compatible storage. iTunes Restore erases data and may fail with
a flash adapter or its geometry/capacity. Keep a known-compatible storage
recovery option; no recovery procedure has been rehearsed here.

## Provenance

Label ABI, vtable hooking, padding placement, and expected-word/hash recipe
patterns follow
[TheFauxDreamer/iPod5.5Firm](https://github.com/TheFauxDreamer/iPod5.5Firm/tree/43eda56bcef7375c53462e2df54da61a6a9a5a16):
`patches/album-art/album_art.c`, its patch manifest, `docs/firmware-format.md`,
`src/ipodfw/patcher.py`, `re/home-screen-views.py`, and
`mac/Sources/IPodFWKit/FirmwareVersion.swift`. Its `pyproject.toml` declares
GPL-2.0-or-later, compatible with this GPL-3.0-only adaptation; see root NOTICE.
Apple addresses above were corroborated against the pinned package-13 OSOS,
but remain offline candidates, not hardware-validated integration points.
