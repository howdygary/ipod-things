# Experimental iPod Video markers (M1a/M1b)

**Proof of concept, not iPod Video support or an installer. Do not flash the
output.** Both markers have run in an emulator with a synthesized boot ROM; no
physical-device behavior has been validated. The supported RevisionOS Classic
installer is unchanged. To continue on a machine the iPod can connect to, start
with [HANDOFF.md](HANDOFF.md).

- **M1a** (default): Settings > About shows `1.3 GaryOS` instead of `1.3`.
- **M1b** (`--variant file`): About shows the text of `/GaryOS/hello.txt` on
  the data volume, read once per boot through Apple's own allocator and file
  APIs. If the file is unavailable, it falls back to `1.3 GaryOS`.

Other labels, playback, files, and boot logic are not intentionally changed.
Neither variant loads RevisionOS core or extensions.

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
node .\source\firmware\experiments\ipod-video-marker\build.mjs --variant file --input 'C:\Private\package-13.osos.bin' --output-dir 'C:\Private\video-file-marker'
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

## Hook point and evidence

Both variants replace one instruction: `bl 0x9ee70` at `0x1e8a94` becomes a call
to the payload at `0x7358d0`. The recipe refuses any input whose word there is
not exactly that original call. The payload calls Apple's formatter itself and
substitutes text only when the result is exactly `1.3`.

- The About version is element 11 of View 24540, generic-label class `0x1580`,
  element ID `0x63f8`. The provider at `0x1e804c` compares the property ID with
  the `0x63f8` literal at `0x1e85c0`; its `beq` at `0x1e82ac` is the **only**
  branch to `0x1e8a90`, and nothing branches to `0x1e8a94` directly.
- `0x9ee70` has exactly one caller: the ARM `bl` at `0x1e8a94`. No Thumb call,
  and no stored pointer at its low or `0x10000000` alias, targets it.
- The formatter writes a length-prefixed UTF-16 string, at most 255 units,
  into the provider's buffer at `sp+20`. The provider reserves a 532-byte frame
  (`sub sp, sp, #0x214` at `0x1e8058`), so that buffer has 512 bytes. The
  copy at `0x1e8ad8` (`0x1e99c0`) converts it to UTF-8 at provider offset
  `+0xe0`, which the label then lays out and draws.

An earlier revision instead replaced the generic label's draw pointer at
`0x677a14`. In the emulator that hook ran and M1b read its file, but the label
had already been sized for `1.3`, so M1b's file text was clipped to its first
two characters and M1a's marker rendered exactly like stock `1.3`.
Substituting before the provider stores the text lets layout size the new
value.

## Placement and RAM bounds

The recipe checks the complete input hash and size, the call word, the
`0xaa55aa55` end marker at `0x7358c0`, and empty padding after that marker.
Payloads start at `0x7358d0`. M1a fits in the original image end `0x735a00`
(304 bytes). The linker rejects excess payload size and mutable data other
than M1b's declared cache word.

The reset path at `0x27c..0x294` compares masked image-end and data-region
literals; RAM initialization at `0xc90` uses the image-end literal at `0xdec`
and data-region base `0x10800000` at `0xdf0`. Payloads remain below that 8 MiB
data boundary. The physical SDRAM alias `0x107358d0` is also within 32 MiB
starting at `0x10000000`. Neither variant assumes 64 MiB or changes Apple's RAM
detection. This is not proof against all runtime overwrites, DMA, or
actual-board differences.

With LLVM 23.1.4, M1a is 123 bytes, uses an 8-byte stack frame, and has two
resolved relocations: the call to `0x9ee70` and a pointer to its marker
string. The candidate OSOS SHA-256 is
`e5a6eada51f68d3e2b2ec8de6b587dba360971402d1c9fb2239ba61ece1443c1`.
Different toolchains must be reviewed again; inspect the emitted reports.

## M1b: cached file-read seed

The first matching provider call (opening About) allocates and reads. It sets
an in-progress cache value before calling Apple, so a nested call cannot start
a second load. Later calls use the cached result; changing the file requires a
fresh boot. Synchronous disk access in UI context follows `album_art.c`'s
lazy, cached loads.

The verified calls are allocator `0x25a974`, free `0x25a8e4`, open `0x08f38c`,
read `0x08f464`, and close `0x08f184`. The path is encoded as
`GaryOS\hello.txt` at offset 4 of a zero-initialized `0x108`-byte record, with
a separate `0x30`-byte handle and read mode `0x64617461` (`data`). A successful
open is followed by one read and one close, including when reading fails.
There is no file-write call, but Apple's read-open/close internals have not
been proven free of all filesystem metadata/cache side effects.

The file must contain 1-24 printable ASCII bytes after trimming trailing CR/LF,
and at most 26 bytes total. A 27-byte probe detects oversized content without
silently accepting its prefix. Empty, oversized, control-character, and
non-ASCII contents produce explicit error labels. EOF status `-39` is accepted.
An unavailable open (`-43`) displays `1.3 GaryOS`; other open, allocation,
read, and close failures display their respective error labels. **The stock
read-open adapter at `0xa449c` maps any negative backend open result to `-43`
at `0xa44f0`: this fallback is not proof the file was merely absent.**

The 340-byte scratch allocation holds path, handle, and text. Success retains it
until reboot; fallback/error frees it after any required close. Apple allocator
overhead and temporary file-I/O allocations are additional.

Unlike M1a, M1b **grows raw OSOS by 1,536 bytes**, from `0x735a00` to
`0x736000`, the observed zero-extended package-25 boundary. It still accepts
only the package-13 input. The payload budget becomes 1,840 bytes. A stock
firmware partition built from this package has no free space after OSOS, so
any container must move `rsrc` and `aupd`; see the emulator section. Do not pass
it to the raw-write mechanism discussed below.

With LLVM 23.1.4, M1b is 732 bytes at `[0x7358d0, 0x735bac)`, including exactly
four initialized writable cache bytes at `0x735ba8`, and uses a 40-byte stack
frame. No BSS, startup initializer, additional mutable section, or runtime
helper is linked; the recipe checks the cache starts at zero. There are six
resolved firmware-call relocations and ten internal pointer relocations. The
candidate OSOS SHA-256 is
`a3729ce1107a7e7de970b1892d4af41edeaddc1a0f5b0cfd7b645245e0e2d062`.

## Local checks

```powershell
node --test .\source\firmware\experiments\ipod-video-marker\build.test.mjs .\source\firmware\experiments\ipod-video-marker\virtual-disk.test.mjs .\source\firmware\experiments\ipod-video-marker\drive-2048.test.mjs
clang -std=c11 -O2 -Wall -Wextra -Werror .\source\firmware\experiments\ipod-video-marker\marker.c .\source\firmware\experiments\ipod-video-marker\marker.test.c -o C:\Private\marker-test.exe
& C:\Private\marker-test.exe
clang -std=c11 -O2 -Wall -Wextra -Werror .\source\firmware\experiments\ipod-video-marker\file-marker.c .\source\firmware\experiments\ipod-video-marker\file-marker.test.c -o C:\Private\file-marker-test.exe
if ($LASTEXITCODE -ne 0) { throw 'File marker compilation failed' }
foreach ($case in 0..16) {
    & C:\Private\file-marker-test.exe $case
    if ($LASTEXITCODE -ne 0) { throw "File marker case $case failed" }
}
```

Synthetic fixtures contain no Apple firmware. These checks cover rejected
inputs/calls/padding/overflow, write boundaries, the BL encoding, exact
`1.3` selection, untouched other values, and one formatter call per provider
call. File tests additionally exercise one load per boot, reentrancy, fallback,
error cleanup, EOF, and text limits; each scenario runs in a separate process
to model a cold cache. Virtual-drive tests cover in-place replacement, growth,
and refusal of unexpected baselines and unsafe layouts, on 512- and 2048-byte
drives; `drive-2048` tests cover its partition table, image layout, FAT32
volume, hibernation slot and refusals.

## Emulator test

Tested with [siggifly/ipod-emulator](https://github.com/siggifly/ipod-emulator)
at `561457307a90622fa24224b55b8325ec5450382c` (GPL-3.0), a third-party tool
that is not included here. Only its dependency-free crates `arm7tdmi` and
`ipod-machine` are needed; build them in a standalone Cargo workspace. At that
commit, `tools/ipod-machine/src/hw/usbbus.rs` uses Unix-domain sockets and does
not compile on Windows. [`emulator-windows.patch`](emulator-windows.patch),
applied with `git apply` in the emulator clone, makes `Link::listen` return
`Unsupported` on non-Unix; it only affects the optional `--usb-socket=` feature.
[`emulator-2048.patch`](emulator-2048.patch) lets `put-files` and
`--osos-from-disk` find drives that count in 2048-byte sectors, as a 5.5G's do;
[`drive-2048.mjs`](drive-2048.mjs) builds one from a make-disk drive. Firmware
1.3 uses 2048-byte sectors only on 5.5G hardware, so such a drive boots only
with `--rdval=0x4001591c=0x000b0011` (see the music sync's README).

```powershell
ipod-boot make-nor --model A002 --serial DEMODEMO001 --guid 000A270000000001 C:\Private\lab\synthetic-nor.bin
ipod-boot make-disk C:\Private\iPod_13.1.3.ipsw C:\Private\lab\stock.img 4194304
node .\source\firmware\experiments\ipod-video-marker\virtual-disk.mjs --disk C:\Private\lab\stock.img --osos C:\Private\video-file-marker\patched.osos.bin --output C:\Private\lab\m1b.img
ipod-boot put-files C:\Private\lab\m1b.img C:\Private\lab\sample-files
trace 30000000000 --osos-from-disk --disk=C:\Private\lab\work.img --disk-writable --boot-osos --flash=C:\Private\lab\synthetic-nor.bin --sysinfo=0x02000000 --bcm --pmu --until=22s --wheel=<script> --bcm-film=e0000:140:f0:2M:C:\Private\lab\film
```

The ROM identity is deliberately fake. `sample-files\GaryOS\hello.txt` holds
`Hello GaryOS`. Boot a fresh copy (`work.img`) each time: the run writes
the drive. `--osos-from-disk` without `--cold-boot` is the high-level boot the
emulator's window uses; the `warm` recipe is a different memory map. The
wheel script, in simulated time, picks English, moves four rows with one
`touch, rotate=+8, release` gesture each, and opens Settings > About:

```text
@6s:touch,+100ms:press=select,+200ms:release,@9s:touch,+100ms:rotate=+8,+300ms:release,@10s:touch,+100ms:rotate=+8,+300ms:release,@11s:touch,+100ms:rotate=+8,+300ms:release,@12s:touch,+100ms:rotate=+8,+300ms:release,@14s:touch,+100ms:press=select,+200ms:release,@16s:touch,+100ms:press=select,+200ms:release
```

`virtual-disk.mjs` edits a **copy** of an emulator drive image, never a device.
It works in the drive's logical sectors (512 or 2048 bytes) and requires the
drive's OSOS to match the package-13 baseline and its checksums to reproduce.
M1a is replaced in place; for M1b it moves `rsrc` and `aupd` by `0x600` and
grows partition 0 by three sectors, only into verified-empty space before the
data partition. It then reads every image back. `--inspect FILE` reports a
drive image's or disk dump's layout, OSOS identity, and spare room without
writing.

| Drive | About > Version | ATA commands |
|---|---|---|
| stock | `1.3` | 521 |
| M1a | `1.3 GaryOS` | 521 |
| M1b, no file | `1.3 GaryOS` | 521 |
| M1b, `Hello GaryOS` | `Hello GaryOS` | 522 |
| M1b, 39-byte file | `GaryOS: text size` | 522 |
| M1b, a tab and an accented letter | `GaryOS: text error` | 522 |

Every settled screen before About — boot logo, language list, each main-menu
highlight, and Settings — is pixel-identical to stock in every marker run.
Reopening About gives an identical frame and still only one extra ATA command
per boot. The emulator has no audio, uses synthesized co-processor
replies and a high-level boot instead of Apple's bootloader, and models
neither a flash adapter nor this iPod's board. A successful emulator run is not
evidence that a device write is safe.

## Gate before any separately approved device test

[HANDOFF.md](HANDOFF.md) turns this section into a step-by-step plan. On the
emulator's stock layout, M1a changes exactly three disk sectors; M1b changes
10,615, including the partition table.

First obtain and verify two matching backups of the actual firmware partition
and a separate data backup; establish the board, adapter, sector size, partition
layout, RAM, installed OSOS hash, and zero stock OSOS entry offset. A1136,
PA002LL, and software version 1.3 alone do not establish all of these.

For the same-size M1a candidate, the prospective method is an OSOS-only write,
not iTunes custom restore or the Classic RevisionOS installer. Rockbox's pinned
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
M1b's growth adds a separate layout/space gate: the device's partition layout
must have room, and later images must be preserved or safely moved.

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

The file and allocator ABI, lazy cached loading, padding placement, and
expected-word/hash recipe patterns follow
[TheFauxDreamer/iPod5.5Firm](https://github.com/TheFauxDreamer/iPod5.5Firm/tree/43eda56bcef7375c53462e2df54da61a6a9a5a16):
`patches/album-art/album_art.c`, its patch manifest, `docs/firmware-format.md`,
`src/ipodfw/patcher.py`, `re/home-screen-views.py`, and
`mac/Sources/IPodFWKit/FirmwareVersion.swift`. Its `pyproject.toml` declares
GPL-2.0-or-later, compatible with this GPL-3.0-only adaptation; see root NOTICE.
The version call site, formatter string format, and buffer bound come from this
directory's own analysis of package 13. Apple addresses above were corroborated
against the pinned package-13 OSOS and exercised only in the emulator.
