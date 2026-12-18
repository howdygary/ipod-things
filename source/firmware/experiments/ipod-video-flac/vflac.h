/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VFLAC_H
#define VFLAC_H

#include <stdint.h>
#include "../../extensions/flac/rbflac.h"

#define VFLAC_BLOCK_SAMPLES 4608u
#define VFLAC_INPUT_BYTES 32768u

enum vflac_result {
    VFLAC_OK = 1,
    VFLAC_EOF = 0,
    VFLAC_ARGUMENT = -1,
    VFLAC_IO = -2,
    VFLAC_FORMAT = -3,
    VFLAC_UNSUPPORTED = -4,
    VFLAC_TRUNCATED = -5,
    VFLAC_FRAME = -6,
    VFLAC_CRC = -7,
    VFLAC_SEEK = -8
};

/* Absolute reads: return 0 at EOF, a positive byte count, or negative on failure.
 * Short reads are allowed; returning more than requested is an I/O error. */
typedef int (*vflac_read_at)(void *context, uint32_t offset, void *out, uint32_t bytes);

/* Caller-owned, one per stream. No allocation, firmware addresses, or output device.
 * The decoded samples remain private until the complete frame passes CRC16. */
struct vflac {
    vflac_read_at read_at;
    void *context;
    rbflac_stream format;
    uint64_t total_samples, decoded_samples, position;
    uint32_t file_bytes, audio_offset, input_offset, input_bytes;
    uint32_t pending, available;
    int error, opened;
    uint8_t input[VFLAC_INPUT_BYTES + RBFLAC_PAD];
    int32_t samples[2][VFLAC_BLOCK_SAMPLES];
};

/* Native FLAC only: 16-bit stereo, 44100 Hz, blocks <= 4608, frames <= 32 KiB.
 * Open validates metadata and limits; read validates each frame before emitting it.
 * MD5 is not verified. ID3-wrapped FLAC and trailing foreign tags are not supported. */
int vflac_open(struct vflac *decoder, vflac_read_at read_at, void *context, uint32_t file_bytes);

/* Pull interleaved stereo PCM, at most capacity_frames, never more than one FLAC
 * frame per call. *frames is zero on EOF or error. Decode/I/O errors are sticky
 * until seek or open. Caller argument errors do not change playback state. */
int vflac_read(struct vflac *decoder, int16_t *pcm, uint32_t capacity_frames, uint32_t *frames);

/* Exact sample seek by decoding from the beginning. Bounded memory, O(target);
 * no promise of fast seeking. Seeking to the exact end succeeds. */
int vflac_seek(struct vflac *decoder, uint64_t sample);
const char *vflac_message(int result);

#endif
