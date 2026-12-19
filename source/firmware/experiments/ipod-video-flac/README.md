# iPod Video FLAC (experimental, opt-in)

**Direct FLAC now reaches Apple's native Music-menu PCM/DMA/FIFO path, bit-exactly, in the
emulator. Physical sound and hardware readiness are not proven.** The opt-in source bridge
streams compressed `.flac` files through Apple's existing PCM player, preserving its UI.
Only a 44-byte RIFF header exists in memory; there is no intermediate WAV file, complete-track
PCM allocation or host conversion in the playback path.

The [Video sync](../ipod-video-sync/README.md) builder now offers a **combined, opt-in
`--flac` hardware-test build**, linking sync, indexing and the bridge once. Its default
still excludes FLAC and reproduces the unchanged `11cbde3f...` image. The combined build
is not an approved installation or a hardware-validated release. The separate stock-only
two-hook experiment remains available for isolating the playback path.

## Decoder contract

`vflac.c` wraps the existing Rockbox-derived
[`rbflac`](../../extensions/flac/rbflac.h), retaining its portable decoder and ARM LPC assembly.
It does not reuse the Classic's Apple 2.0.5 reader/output addresses or `.rvx` loader.

- Native `fLaC` files, **16-bit stereo at 44,100 Hz**, blocks up to 4,608 samples/channel,
  compressed frames up to 32 KiB, metadata ending within the first 16 MiB. Other sample
  rates/depths/channel counts are rejected, not resampled or silently downmixed.
- Constant, verbatim, fixed prediction, narrow/wide LPC, stereo decorrelation, wasted bits,
  fixed/variable block numbering, and unknown STREAMINFO duration. The experimental Apple
  source bridge additionally requires a known, nonzero duration for its virtual PCM length.
- Caller-owned `struct vflac`: **69,736 bytes on ARM**, including compressed input padding
  and both decoded channels. No heap allocation, mutable global decoder state, filesystem
  dependency or firmware addresses. Allocate the state outside the small playback task stack.
  The caller also supplies PCM output space and must account for call-stack/I/O/output costs;
  this number is not total Apple playback memory usage.
- `vflac_open` takes a file length and an absolute-read callback. Partial reads are accepted;
  negative reads, premature zero reads and impossible callback byte counts fail explicitly.
  Metadata is skipped by offset without allocating it. File offsets are unsigned 32-bit.
- `vflac_read` returns interleaved stereo `int16_t` samples from at most one frame per call.
  Header checks, frame CRC16, sample continuity, declared total length and reconstructed
  sample range are checked before any part of that frame is published. A damaged frame
  produces no PCM; preceding valid frames may already have been returned.
- Decode/I/O errors remain sticky until reopen/seek; every error has a `vflac_message`.
  The source bridge returns native file error 4 and records the decoder error in diagnostics;
  it does not disguise damaged input as normal EOF.
- `vflac_seek` resets and decodes from the beginning to the exact sample. Memory stays bounded,
  but work is linear in seek distance; fast seeking/SEEKTABLE acceleration is not implemented.
  Pausing/stopping means not calling read; there is no owned file/buffer to close or free.

No whole-file MD5 verification, ID3-wrapped FLAC, foreign trailing tags, hi-res support,
real-time/battery guarantees or physical audio output is claimed. Apple's existing PCM/DSP
path is retained; EQ-on regression and native UI pause/seek behavior remain unverified.

## Reproducible checks

From the repository root, with Node.js and Clang (including ASan/UBSan):

```sh
node --test source/firmware/experiments/ipod-video-flac/*.test.mjs
```

Fixtures are synthesized in private temporary directories and removed afterward. Tests cover
short reads, tiny output buffers, refill boundaries, metadata/resource rejection, sample seeks,
CRC/truncation/sequence errors, sticky I/O failures and recovery, range validation and
deterministic malformed-frame mutations. On macOS, `afconvert` independently encodes synthetic
PCM into real FLAC; decoder output must equal the original PCM byte for byte. WAV is used
only as that host encoder's test input, not as the decoder's input or an on-device intermediate.
LeakSanitizer is disabled on macOS, where it is unsupported; ASan and UBSan remain enabled.
`source.test.mjs` also compiles the actual source adapter with host substitutes for native
file calls. It checks final positive short reads, byte-unaligned/relative/end seeks, sticky
I/O and CRC failure recovery, reopen, unsupported formats/modes, non-FLAC passthrough,
independent simultaneous contexts and paired allocation/destruction/free. These host
substitutes test adapter behavior, not Apple's ABI; the optional target checks below do that.
Without their explicitly supplied inputs, target/menu checks are skipped.

For freestanding ARM7TDMI linkage with LLVM tools:

```sh
VFLAC_TOOLCHAIN=/absolute/path/to/llvm/bin \
  node --test source/firmware/experiments/ipod-video-flac/arm.test.mjs
```

Set `VFLAC_TRACE=/absolute/path/to/ipod-emulator/trace` as well to execute the ARM code.
The tested emulator is `siggifly/ipod-emulator` revision
`561457307a90622fa24224b55b8325ec5450382c`. The test passes a newly generated standalone
binary to `trace --osos=... --boot-osos --no-second-core`, **without a drive, disk-write
option, NOR image or Apple firmware**. It compares every PCM sample and exercises restart,
mid-frame and end seeks. Success requires reaching the completion sentinel and reading the
expected result words, not just an emulator zero exit status.

`arm-start.S` and `arm-probe.c` are test-only. The ARM image links `rbflac_arm.S`, this folder's
ARM7 `__clzsi2` helper and the existing Video sync's freestanding runtime, with no unresolved
symbols. The check rejects dynamic stack allocation or any single function stack frame over
4 KiB; that is not a measurement of total playback-task stack depth. Without `VFLAC_TRACE`,
the check explicitly reports linkage only. Without `VFLAC_TOOLCHAIN`, it is skipped.

### Actual Apple parser experiment (optional, local firmware only)

In addition to both variables above, set `VFLAC_APPLE_OSOS=/absolute/path/to/package-13.osos.bin`
to run `apple-parser-probe.c`. The test rejects anything except the exact stock OSOS hash
listed below. It reads the supplied file without changing it and creates a private temporary
emulator image, replacing its entry point with the test probe. **This image deliberately
bypasses normal OS initialization; it is not bootable GaryOS and must never be installed.**
It runs without a drive, disk-write option or NOR, then deletes the temporary image.
Apple firmware, derived images and disassembly are not checked into the repository.

The probe calls the actual `0x1343b8` RIFF classifier and `0xc4c7c` format parser with a
test-only source implementing the observed read and seek vtable slots. Its 44-byte in-memory
RIFF header describes PCM decoded on demand from the original FLAC fixture. It never writes
a WAV file or holds the complete decoded track. The native parser must return codec 1,
1,411,200 bit/s, stereo 16-bit 44,100 Hz, data offset 44 and the exact decoded data length.
After native parsing, unaligned reads and backward seeks through that same source must
match every expected PCM byte. All six fixture families above, including the independent
macOS encoder, pass actual ARM execution.
The same probe also checks classifier result passthrough and preservation of distinct
markers in r1-r7 for FLAC and non-FLAC paths. Apple's entry saves these registers, including
the normally volatile r1-r3; a plain C replacement broke combined-build WAV playback.
The assembly entry shim now preserves that extended contract.

This isolates the parser/callback boundary; the normal-boot bridge experiment below establishes
the native file-factory/streaming path separately. The parser probe is test glue, not the
shipping adapter. Its ARM state is 69,808 bytes, excluding stack and fixtures. Only the
temporary parser image uses code at `0x10736800`, stack at `0x11e00000` and result words at
`0x11f00000`. The default GaryOS recipe still consumes **zero FLAC payload space**.

With this experiment isolated, rebuilding the existing Video sync recipe reproduced its
unchanged OSOS SHA-256
`11cbde3f4a22a205a911120175b08fe7238a4de609ada5827926c7407d172476`.
The existing guarded-build and sync-policy checks, including case-insensitive FLAC exclusion,
also pass. This does not upgrade the separately installed, older `82bcfc6a...` build.

## Native source bridge

Apple 2.0.5's Classic integration cannot be transplanted into Video 1.3. Static disassembly
of a locally supplied, SHA-checked package-13 OSOS
(`f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7`) establishes:

- `0x10b894` builds a track path, allocates a 700-byte object and calls `0xde500`.
  This is high-level track setup, not the PCM decoder factory.
- `0xde500` initializes a stream object (magic `tply`), constructs objects via
  `0x1449b8`/`0x1332d4`, and calls `0xec31c`.
- The source descriptor chain continues through `0x13326c`, `0x1f7d00` and `0x1f79d8`.
  The last calls `0xd0664`, which classifies a UTF-16 extension via `0xdc8b0` and dispatches
  WAV/AIFF metadata parsing through `0xc7960`.
- `0xc7960` constructs a RIFF parser via `0x134924`, obtains a native source through
  `0x12873c`, and invokes `0xc4c7c` for WAV. Its input is a parser object, not a PCM buffer.
  The underlying 532-byte native file object uses vtable `0x6662a8`: read at slot `+0x08`
  (`0x125b94`), seek at `+0x10` (`0x125bec`). Read takes a byte-count pointer and returns
  status separately. **A positive short read returns success, including the final buffer;
  status 8 means an empty EOF read.** Returning 8 with a final nonempty buffer made Apple's
  stream cache discard the tail; the adapter regression explicitly covers this.
- A normal Music-menu WAV trace reached read `0x125b94` from both the RIFF parser
  (`0x1346b8`) and the actual streaming cache (`0x216aa8`). Thus the same native source
  abstraction feeds playback, not merely metadata.
- The PCM task acquires buffers through `0x8459c`, passes them to `0x24ab48` from
  `0x23fd48`, then releases/acknowledges consumption through `0x845a4`. The normal-boot FLAC
  run processes 154 PCM buffers and reaches the same DMA/FIFO output as the WAV control.
  `0x2403c4` is EQ processing, not a newly identified FLAC decoder factory.

`source-probe.c` intercepts the UTF-16 extension classifier at `0xdc8b0` and file factory at
`0x1287c8`, for case-insensitive `.flac` paths only. Other formats execute the original entry
instructions through `source-probe.S` and continue unchanged. FLAC uses an expanded native
file prefix, an immutable 20-slot vtable, the bounded decoder, virtual read/seek/tell/size
methods and the native open/close/destructor. Compressed reads call the original native
methods directly, avoiding recursion. No replacement PCM decoder/output object is guessed.
It rejects non-read modes, unknown/zero duration, compressed sizes beyond unsigned 32-bit,
and virtual RIFF sizes beyond signed 32-bit. Seeking remains exact but linear.

### Build the isolated experiment

```sh
VFLAC_TOOLCHAIN=/absolute/path/to/llvm/bin \
  node source/firmware/experiments/ipod-video-flac/source-probe.mjs \
  --input /private/package-13.osos.bin --output-dir /private/new-source-experiment
```

The builder requires the exact stock hash/size, both original entry words, an empty payload
region, bounded hooks and no unresolved ARM symbols. It refuses an existing output directory
or output inside Git. Reports include source/header hashes, compiler version and symbol map.
No individual function may have dynamic stack usage or a frame over 4 KiB; total playback
task stack depth has not been measured. The optional build test additionally verifies that
only the two entry words change within the original stock image.

The exercised bridge payload is **12,224 bytes at `0x736800..0x7397c0` (end exclusive)**,
including static data, with **70,344 bytes per open-source object** excluding native file,
cache, PCM queue and stack costs. The successful run creates six and deletes five objects;
one remains owned by the player after EOF. This is not a long-duration leak test.
The mutable diagnostic array is 12 words; its address is in `source-report.json`.
Its indices are factory allocations, FLAC opens, virtual reads, failures, last decoder
error, object bytes, virtual bytes read, seeks, closes, deletes, allocation failures and
FLAC classifications.

**This standalone range overlaps GaryOS's normal appended payload and the sibling UI work.**
The combined builder below links sync and FLAC once and combines their guarded sites.
UI integration must do the same, not paste appended payloads or patched images over one another.

### Combined GaryOS build and indexing

Put the tested LLVM-MinGW 20261020 toolchain first in `PATH`, then:

```sh
node source/firmware/experiments/ipod-video-sync/build.mjs --flac \
  --input /private/package-13.osos.bin --output-dir /private/new-garyos-flac
```

The flag enables both playback and the scanner; there is no indexing-only build that publishes
unplayable entries. Supported files under `Music` retain their `.flac` paths and tags while the
database describes the bridge's decoded PCM length and WAV-native format. Compressed sizes
remain the update/removal fingerprints. Before publishing a track, indexing checks its metadata
(format, length and limits) and decodes its first frame; files that fail are excluded and named in
the sync report. A frame damaged later in the file is not read then: it reaches the native error
path during playback, as in the damaged-final-frame case below (a host sync of a 10 s FLAC indexed
it with its last byte changed and left it out with its first frame damaged). Indexing reads the
metadata and the first frame of each new or changed file; large-library timing is unproven.
Paths are limited to 235 UTF-8 bytes including `/Music`, conservatively reserving native
drive-prefix space. The native kind record is physically compacted to its new string length:
padding it without moving subsequent records caused Apple's real parser to reject the library.

The exercised combined image is 7,739,392 bytes, SHA-256
`dab3a881bf97060bf586b84dee3388d045d0583b318ce3b67408002c75b9ae74`.
Its single payload occupies **`0x736800..0x7615f0`**, 175,600 bytes including 23,512 bytes
of zero-initialized static storage. Eight guarded Apple words change: the six sync sites plus
classifier `0xdc8b0` and source factory `0x1287c8`. No code cave or fixed playback RAM is reserved.
There are 616,976 bytes left below `0x7f8000`, before linking optional UI modules.
`report.json` records sites, dependency hashes, feature gate and diagnostics; `vsync.map`
records the complete link. The source object needs 70,344 bytes per open context from
`fw_malloc`. That is Apple's general heap, the one the UI's `ui_alloc` uses (`*0x1081da00`):
`fw_malloc` hands the request to `0x25aa00`, which does not use the context's heap pointer. In the
combined build each open context took exactly 70,348 bytes from that heap's free count in the
emulator; two are open while a FLAC plays
([the combined build's memory map](../ipod-video-sync/COMBINED.md#memory-map)).

Since photos joined every GaryOS build, `--flac` alone builds `f29408b5…` (photos included), and
the release configuration for the hardware test is `--ui all --flac`
([`COMBINED.md`](../ipod-video-sync/COMBINED.md)). Every FLAC object in those builds is byte for
byte the one above.

The final candidate was rehearsed on a regular sparse lab image made from the installed
`82bcfc6a...` head snapshot, using the
[in-place upgrade/undo tools](../ipod-video-hardware/MACOS.md#8-upgrading-an-installed-build).
The guarded plan changed and read back 345 sectors in place, moved no firmware images and
did not write the partition table. `--restore` read back all 345 reverse writes; all
75,497,472 snapshot bytes then matched the original head byte for byte. This verifies that
specific virtual rehearsal, not a fresh device backup or permission to write hardware.

### Real Music-menu regression (optional)

`menu.test.mjs` synthesizes a four-second stereo tone, independently encodes it with macOS
`afconvert`, seeds a generic one-track database with the existing host sync and puts its
location under `iPod_Control/Music/F00`. For the FLAC cases, the virtual library contains only
the compressed `.flac` and database, not the host encoder's WAV input. This is deliberately
manual **test-only indexing** for the isolated bridge. Set `VFLAC_GARYOS_MENU=1` to also build
combined GaryOS and run `drop-flac`/`drop-wav`: each starts with only `/Music/Control.flac`
or `.wav`, no database. GaryOS must seed and sync it, open it through Music > Songs and
deliver the complete reference PCM through the native path. No host-generated database or
intermediate WAV is present in the FLAC drop case. `VFLAC_MENU_CASES=drop-flac,drop-wav`
selects just these cases for focused diagnosis. `VFLAC_GARYOS_UI=all` builds the drop cases'
GaryOS with `--ui all --flac`, the release configuration. Cover Flow is then the Music menu's first
row, so the wheel goes one more row down to Songs. In this emulator a song can stay at 0:00 when
Select lands at some moments: the player's open waits on Apple's source-list lock (`0x17b44c`).
Stock 1.3 does the same at 8 of 13 moments tried, for WAV as for FLAC, so run such a case again
before suspecting the bridge.

```sh
VFLAC_APPLE_OSOS=/private/package-13.osos.bin \
VFLAC_TOOLCHAIN=/absolute/path/to/llvm/bin \
VFLAC_MENU_DISK=/private/pristine-stock.img \
VFLAC_MENU_NOR=/private/synthetic-nor.bin \
VFLAC_IPOD_BOOT=/absolute/path/to/ipod-boot \
VFLAC_FIFO_TRACE=/absolute/path/to/diagnostic-trace \
  node --test source/firmware/experiments/ipod-video-flac/menu.test.mjs
```

Inputs must be regular files. The test only patches newly created temporary virtual drives;
it never writes to the supplied firmware/disk/NOR. All drive copies and derived firmware
are removed afterward. `VFLAC_FIFO_TRACE` must be a local diagnostic emulator that writes
the **raw, pre-clock-validation FIFO words** to `PCM_DIAG_FIFO_PATH`; an unmodified upstream
`trace` does not provide that diagnostic interface. The source-only diagnostic patch and
separate candidate I2C-model patch are retained with the investigation's local artifacts,
not applied to shared emulator checkouts. No clock/DAC force or capture bypass is used.
The tested emulator source revision is the one listed in the ARM section above.

| Normal Music-menu case | Verified result |
|---|---|
| Direct CD-quality FLAC | All 176,400 stereo frames / 705,600 bytes match the reference contiguously at raw FIFO offset 1,972,224 |
| Normal WAV with both hooks present | The same complete bit-exact output; zero FLAC adapter allocations/classifications |
| Corrupted final FLAC frame CRC | Explicit decoder error -7 reaches the native error path; no complete valid-track output |
| Unsupported STREAMINFO channel layout | Explicit decoder error -4; no reference PCM reaches the FIFO; both allocated objects deleted |
| Combined GaryOS, first sync of `/Music/Control.flac` | Successful sync and path hooks; all 705,600 reference bytes at raw FIFO offset 1,972,224 |
| Combined GaryOS, first sync of ordinary WAV | The same complete output; zero FLAC adapter allocations |

Reference PCM SHA-256:
`0e468287fb4e3a75cec0d61c57f5167eb541af4b5088a7418dde4db08ebe8713`.
The exercised stock-only image SHA-256 is
`dead2d4bc2c93f669d3e569c32a71d53748793cdaf368b04ae9aa213ec3611ef`.
These checks execute real firmware paths, not just linkage/parser tests.

## Remaining gate and proposed hardware test

**Raw FIFO equality is not an audio capture.** Both known-good WAV and direct FLAC still
produce zero clock-validated frames in this emulator. Investigation found packed I2C-word
handling and unresolved MCLK/codec-power modelling: the current fixed clock predicts about
88.2 kHz, although a 12 MHz input would predict about 44.1 kHz; that clock-select encoding is
not established. The DMA model's fallback 44.1 kHz pacing is not independent clock evidence.
Fixing packed writes alone does not resolve the clock/power gate.

Physical sound, sustained decoding deadlines, long tracks, seek latency, UI pause/seek/stop,
EQ settings, low-memory behavior and battery cost remain unproven. MP3/AAC/ALAC dispatch is
unchanged, but their complete playback regressions on a combined GaryOS image are also
outstanding. Therefore **keep native FLAC default-off and do not label the opt-in candidate
a hardware-validated GaryOS FLAC release**.

The smallest useful hardware trial requires separate owner approval; nothing here installs
or accesses the iPod:

1. Review the combined sync/FLAC candidate's complete hook/payload map and virtual results.
   UI modules are not included in this candidate; adding them requires a new combined build
   and repeated controls. Keep the default scanner gated; use a disposable library copy
   with one short synthetic supported FLAC and ordinary playback controls.
2. Before any approved write, preserve the current firmware/head and library database,
   verify their hashes and rehearse a fresh reversible upgrade plan on a virtual copy.
   The [macOS in-place upgrade/undo procedure](../ipod-video-hardware/MACOS.md) distinguishes
   restoring the previously installed GaryOS from restoring Apple's original firmware.
   Existing backups remain read-only during this work.
3. After approval, compare the short CD-quality FLAC with known-good WAV and ALAC/MP3
   controls; exercise pause/resume, restart, near-end seek, EOF/next-track, corrupted-input
   error/recovery and reboot. Record actual sound, responsiveness and memory use. Do not
   promote the opt-in to a default on the strength of the emulator FIFO alone.
4. On failure, use that trial's verified reverse plan to restore the previous GaryOS head,
   restore its matching database and remove only the synthetic test tracks. Confirm the
   previous firmware hash and ordinary playback. Do not use a factory restore or reuse an
   old plan whose expected current bytes no longer match.

## Provenance

The wrapper/test code is GPL-3.0-only. The existing decoder retains its Rockbox/FFmpeg
LGPL-2.1-or-later provenance and ARM assembly's GPL-2.0-or-later provenance; see
[`rbflac.c`](../../extensions/flac/rbflac.c) and the repository `NOTICE`.
No Apple firmware bytes or private drive contents are included.
