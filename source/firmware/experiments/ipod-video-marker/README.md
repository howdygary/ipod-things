# Experimental iPod Video markers (M1a/M1b)

**Offline proof of concept, not iPod Video support or an installer. Do not flash
the output.** Neither emulator display nor physical-device behavior has been
validated. The supported RevisionOS Classic installer is unchanged.

The default M1a ARMv4T hook is intended to change only Settings > About's software value from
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

## M1a evidence and bounds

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

## M1b: cached file-read seed

This optional variant reads `/Revision/hello.txt` on the data volume and displays
its text instead of About's exact `1.3` value. It is not an executable extension
loader. Build it separately:

```powershell
node .\source\firmware\experiments\ipod-video-marker\build.mjs --variant file --input 'C:\Private\package-13.osos.bin' --output-dir 'C:\Private\video-file-marker'
```

Only the first matching About draw allocates and reads. It sets an in-progress
cache value before calling Apple, preventing a reentrant draw from starting a
second load. Later draws use the cached result; changing the file requires a
fresh boot. Other labels and text values still forward unchanged. Synchronous
disk access in this context follows `album_art.c`'s existing lazy label-render
loads and caching; it is not proof of deadlock-free behavior on this hardware.

The verified calls are allocator `0x25a974`, free `0x25a8e4`, open `0x08f38c`,
read `0x08f464`, and close `0x08f184`. The path is encoded as
`Revision\hello.txt` at offset 4 of a zero-initialized `0x108`-byte record, with
a separate `0x30`-byte handle and read mode `0x64617461` (`data`). A successful
open is followed by one read and one close, including when reading fails.
There is no file-write call, but Apple's read-open/close internals have not
been proven free of all filesystem metadata/cache side effects.

The file must contain 1-24 printable ASCII bytes after trimming trailing CR/LF,
and at most 26 bytes total. A 27-byte probe detects oversized content without
silently accepting its prefix. Empty, oversized, control-character, and
non-ASCII contents produce explicit error labels. EOF status `-39` is accepted.
An unavailable open (`-43`) displays `1.3 RevisionOS`; other open, allocation,
read, and close failures display their respective error labels. **The stock
read-open adapter at `0xa449c` maps any negative backend open result to `-43`
at `0xa44f0`: this fallback is not proof the file was merely absent.**

The 340-byte scratch allocation holds path, handle, and text. Success retains it
until reboot; fallback/error frees it after any required close. Apple allocator
overhead and temporary file-I/O allocations are additional.

Unlike M1a, M1b **grows raw OSOS by 1,536 bytes**, from `0x735a00` to
`0x736000`, the observed zero-extended package-25 boundary. It still accepts
only the package-13 input. The payload budget becomes 1,840 bytes. This is
within the same 8 MiB image region, not evidence that the actual firmware
partition has free space. It requires a different, reviewed packaging step:
update OSOS length/checksum and preserve or safely relocate subsequent images.
Do not pass it to the earlier unmodified raw-write mechanism.

With LLVM 23.1.4, M1b uses 764 payload bytes at `[0x7358d0, 0x735bcc)`, including
exactly four initialized writable cache bytes at `0x735bc8`, and a 40-byte stack
frame. No BSS, startup initializer, additional mutable section, or runtime
helper is linked. The cache's initial zero word is checked by the recipe.
There are six resolved firmware-call relocations and ten internal pointer
relocations. The raw candidate SHA-256 is
`7dd469b11f02dccd8319e1d9b8371ec535d483ed7405af76cdd0b05745f64ee2`.
Neither its writable-state lifetime nor its file access/display has been
emulator- or hardware-validated.

## Local checks

```powershell
node --test .\source\firmware\experiments\ipod-video-marker\build.test.mjs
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
inputs/padding/overflow, write boundaries, exact About-text selection, unchanged
other labels, and exactly-once forwarding. File tests additionally exercise
one load per boot, reentrancy, fallback, error cleanup, EOF, and text limits.
Each file scenario runs in a separate process to model a cold cache.
Native tests do not emulate the iPod.

The inspected Windows release of
[siggifly/ipod-emulator v0.4.0](https://github.com/siggifly/ipod-emulator/releases/tag/v0.4.0)
requires a user-supplied 1 MiB NOR dump, including for its documented warm-boot
recipe. No such dump is available. Newer source has synthetic-NOR support, but
requires a Rust build toolchain not present in the investigation environment.
The user-level install was blocked by sandbox policy on
`C:\Users\hsugary\.cargo\bin`; it was not retried or relocated. Current GUI
source access was also denied, preventing verification of its Windows boot and
control arguments. No boot, rendered marker, audio, or flash-adapter behavior
is claimed. Synthetic Apple NOR must not be confused with the stub NOR used by
the emulator's third-party-OS path.

## Gate before any separately approved device test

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
M1b's growth adds a separate layout/space gate: this method cannot be assumed
to preserve `rsrc` or other images without a reviewed repacker.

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
