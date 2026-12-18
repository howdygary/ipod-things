# iPod Video FLAC decoder (experimental, not integrated)

**This is a working standalone decoder, not native FLAC playback in GaryOS's Music menus.**
It decodes direct FLAC bytes into small PCM buffers, without conversion or an intermediate
WAV file. Host sanitizer tests and standalone ARM7TDMI emulator execution compare the output
sample for sample, including independently encoded FLAC. Apple's 1.3 playback ABI is not yet
established: no playback hook, database change, firmware patch or installer is provided here.
The [Video sync](../ipod-video-sync/README.md) still excludes FLAC. Existing MP3/AAC/ALAC
handling and the GaryOS firmware build inputs are unchanged.

## Decoder contract

`vflac.c` wraps the existing Rockbox-derived
[`rbflac`](../../extensions/flac/rbflac.h), retaining its portable decoder and ARM LPC assembly.
It does not reuse the Classic's Apple 2.0.5 reader/output addresses or `.rvx` loader.

- Native `fLaC` files, **16-bit stereo at 44,100 Hz**, blocks up to 4,608 samples/channel,
  compressed frames up to 32 KiB, metadata ending within the first 16 MiB. Other sample
  rates/depths/channel counts are rejected, not resampled or silently downmixed.
- Constant, verbatim, fixed prediction, narrow/wide LPC, stereo decorrelation, wasted bits,
  fixed/variable block numbering, and unknown STREAMINFO duration.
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
  A future player adapter must surface them and stop output, not treat them as normal EOF.
- `vflac_seek` resets and decodes from the beginning to the exact sample. Memory stays bounded,
  but work is linear in seek distance; fast seeking/SEEKTABLE acceleration is not implemented.
  Pausing/stopping means not calling read; there is no owned file/buffer to close or free.

No whole-file MD5 verification, ID3-wrapped FLAC, foreign trailing tags, hi-res support,
DSP/EQ, Apple pause/seek callbacks or physical audio output is claimed.

## Reproducible checks

From the repository root, with Node.js and Clang (including ASan/UBSan):

```sh
node --test source/firmware/experiments/ipod-video-flac/vflac.test.mjs
```

Fixtures are synthesized in private temporary directories and removed afterward. Tests cover
short reads, tiny output buffers, refill boundaries, metadata/resource rejection, sample seeks,
CRC/truncation/sequence errors, sticky I/O failures and recovery, range validation and
deterministic malformed-frame mutations. On macOS, `afconvert` independently encodes synthetic
PCM into real FLAC; decoder output must equal the original PCM byte for byte. WAV is used
only as that host encoder's test input, not as the decoder's input or an on-device intermediate.
LeakSanitizer is disabled on macOS, where it is unsupported; ASan and UBSan remain enabled.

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

With this experiment isolated, rebuilding the existing Video sync recipe reproduced its
unchanged OSOS SHA-256
`11cbde3f4a22a205a911120175b08fe7238a4de609ada5827926c7407d172476`.
The existing guarded-build and sync-policy checks, including case-insensitive FLAC exclusion,
also pass. This does not upgrade the separately installed, older `82bcfc6a...` build.

## Why playback/indexing remain gated

Apple 2.0.5's Classic integration cannot be transplanted into Video 1.3. Static disassembly
of a locally supplied, SHA-checked package-13 OSOS
(`f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7`) establishes:

- The known `0x10b894` "open" candidate builds a track path, allocates a 700-byte object
  and calls `0xde500`. It is high-level track setup, not an established PCM decoder factory.
- `0xde500` initializes a stream object (magic `tply`), constructs further objects via
  `0x1449b8`/`0x1332d4`, and calls `0xec31c`. None establishes the contract for supplying PCM.
- The RIFF parser near `0xc4c7c` fills file metadata using chunk helpers; finding a WAV
  parser does not prove that replacing it can create a streaming FLAC decoder.

A separate, writable **virtual image copy** containing a synthetic WAV was traced for
24 emulated seconds with Music-menu selections. It reached `0x10b894` once and `0xc4c7c`
three times. Other candidate addresses (`0x144684`, `0x15a21c`, `0x159f8c`) were not reached.
The I2S sink reported FIFO activity but **zero captured frames** (codec/TX gating); this
is neither a successful WAV playback control nor proof of FLAC output.

Still missing are a verified codec-dispatch hook, decoder object/vtable layout, PCM
buffer ownership/enqueue contract, executing task/core, and stop/seek/error lifecycle.
Guessing any of these risks crashes, memory corruption or disruption of existing playback.
Therefore **do not remove `vs_hidden_file`'s FLAC exclusion or label this installable FLAC
firmware**. The next integration milestone requires a known-good Apple PCM playback control
and traces proving those contracts before adding guarded hooks. Actual Apple-menu FLAC
playback, real-time deadlines, battery use and physical sound remain unproven.

## Provenance

The wrapper/test code is GPL-3.0-only. The existing decoder retains its Rockbox/FFmpeg
LGPL-2.1-or-later provenance and ARM assembly's GPL-2.0-or-later provenance; see
[`rbflac.c`](../../extensions/flac/rbflac.c) and the repository `NOTICE`.
No Apple firmware bytes or private drive contents are included.
