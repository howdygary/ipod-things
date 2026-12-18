/* SPDX-License-Identifier: GPL-3.0-only */
#include "vflac.h"

#define METADATA_LIMIT (16u * 1024u * 1024u)

_Static_assert(sizeof(struct vflac) <= 72u * 1024u, "FLAC decoder state exceeds its memory budget");

static int fail(struct vflac *d, int result)
{
    d->error = result;
    d->available = d->pending = 0;
    return result;
}

static uint32_t be24(const uint8_t *p)
{
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

static int exact(struct vflac *d, uint32_t offset, uint8_t *out, uint32_t bytes)
{
    if (offset > d->file_bytes || bytes > d->file_bytes - offset)
        return fail(d, VFLAC_TRUNCATED);
    while (bytes) {
        int n = d->read_at(d->context, offset, out, bytes);
        if (n < 0 || (uint32_t)n > bytes)
            return fail(d, VFLAC_IO);
        if (!n)
            return fail(d, VFLAC_TRUNCATED);
        offset += (uint32_t)n;
        out += n;
        bytes -= (uint32_t)n;
    }
    return VFLAC_OK;
}

int vflac_open(struct vflac *d, vflac_read_at read_at, void *context, uint32_t file_bytes)
{
    uint8_t h[34];
    uint32_t offset = 4;
    int last = 0, streaminfo = 0;
    if (!d)
        return VFLAC_ARGUMENT;
    *d = (struct vflac){0};
    if (!read_at)
        return fail(d, VFLAC_ARGUMENT);
    d->read_at = read_at;
    d->context = context;
    d->file_bytes = file_bytes;
    if (exact(d, 0, h, 4) < 0)
        return d->error;
    if (h[0] != 'f' || h[1] != 'L' || h[2] != 'a' || h[3] != 'C')
        return fail(d, VFLAC_FORMAT);
    while (!last) {
        uint32_t len, type;
        if (offset > METADATA_LIMIT - 4)
            return fail(d, VFLAC_UNSUPPORTED);
        if (exact(d, offset, h, 4) < 0)
            return d->error;
        last = h[0] & 0x80;
        type = h[0] & 0x7f;
        len = be24(h + 1);
        offset += 4;
        if (len > d->file_bytes - offset)
            return fail(d, VFLAC_TRUNCATED);
        if (len > METADATA_LIMIT - offset)
            return fail(d, VFLAC_UNSUPPORTED);
        if ((!streaminfo && type != 0) || type == 127)
            return fail(d, VFLAC_FORMAT);
        if (type == 0) {
            uint32_t minbs, minfs, maxfs, channels, bits;
            if (streaminfo || len != 34)
                return fail(d, VFLAC_FORMAT);
            if (exact(d, offset, h, 34) < 0)
                return d->error;
            minbs = (uint32_t)h[0] << 8 | h[1];
            d->format.maxbs = (int)((uint32_t)h[2] << 8 | h[3]);
            minfs = be24(h + 4);
            maxfs = be24(h + 7);
            d->format.sr = (int)((uint32_t)h[10] << 12 | (uint32_t)h[11] << 4 | h[12] >> 4);
            channels = ((h[12] >> 1) & 7) + 1u;
            bits = (((h[12] & 1u) << 4) | h[13] >> 4) + 1u;
            d->total_samples = (uint64_t)(h[13] & 15u) << 32 |
                (uint64_t)h[14] << 24 | (uint64_t)h[15] << 16 | (uint64_t)h[16] << 8 | h[17];
            if (minbs < 16 || (uint32_t)d->format.maxbs < minbs || !d->format.sr ||
                (maxfs && minfs > maxfs))
                return fail(d, VFLAC_FORMAT);
            if (d->format.sr != 44100 || channels != 2 || bits != 16 ||
                d->format.maxbs > (int)VFLAC_BLOCK_SAMPLES || maxfs > VFLAC_INPUT_BYTES)
                return fail(d, VFLAC_UNSUPPORTED);
            d->format.ch = 2;
            d->format.bps = 16;
            d->format.flags = RBFLAC_F_CRC16;
            streaminfo = 1;
        }
        offset += len;
    }
    d->audio_offset = d->input_offset = offset;
    d->opened = 1;
    return VFLAC_OK;
}

static int next_frame(struct vflac *d)
{
    rbflac_frame frame;
    int32_t *channels[2] = {d->samples[0], d->samples[1]};
    uint32_t bytes;
    int n;
    if (d->error)
        return d->error;
    bytes = d->file_bytes - d->input_offset;
    if (bytes > VFLAC_INPUT_BYTES)
        bytes = VFLAC_INPUT_BYTES;
    if (!bytes) {
        if (d->total_samples && d->decoded_samples != d->total_samples)
            return fail(d, VFLAC_TRUNCATED);
        return VFLAC_EOF;
    }
    if (d->total_samples && d->decoded_samples == d->total_samples)
        return fail(d, VFLAC_FRAME);
    if (exact(d, d->input_offset + d->input_bytes, d->input + d->input_bytes,
              bytes - d->input_bytes) < 0)
        return d->error;
    d->input_bytes = bytes;
    for (uint32_t k = 0; k < RBFLAC_PAD; k++)
        d->input[bytes + k] = 0;
    n = rbflac_decode_frame(&d->format, d->input, (int)bytes, channels, &frame);
    if (n < 0) {
        if (n == RBFLAC_ECRC)
            return fail(d, VFLAC_CRC);
        if (n == RBFLAC_ESHORT || n == RBFLAC_EOVER)
            return fail(d, bytes == VFLAC_INPUT_BYTES ? VFLAC_UNSUPPORTED : VFLAC_TRUNCATED);
        return fail(d, VFLAC_FRAME);
    }
    if (frame.sample != d->decoded_samples ||
        (d->total_samples && (uint64_t)frame.blocksize > d->total_samples - d->decoded_samples))
        return fail(d, VFLAC_FRAME);
    for (int c = 0; c < 2; c++)
        for (int k = 0; k < frame.blocksize; k++)
            if (d->samples[c][k] < -32768 || d->samples[c][k] > 32767)
                return fail(d, VFLAC_FRAME);
    d->input_offset += (uint32_t)n;
    d->input_bytes -= (uint32_t)n;
    for (uint32_t k = 0; k < d->input_bytes; k++)
        d->input[k] = d->input[k + (uint32_t)n];
    d->decoded_samples += (uint32_t)frame.blocksize;
    d->pending = 0;
    d->available = (uint32_t)frame.blocksize;
    return VFLAC_OK;
}

int vflac_read(struct vflac *d, int16_t *pcm, uint32_t capacity, uint32_t *frames)
{
    uint32_t n;
    int result;
    if (frames)
        *frames = 0;
    if (!d || !pcm || !capacity || !frames || !d->opened)
        return VFLAC_ARGUMENT;
    if (d->error)
        return d->error;
    if (!d->available) {
        result = next_frame(d);
        if (result != VFLAC_OK)
            return result;
    }
    n = d->available < capacity ? d->available : capacity;
    for (uint32_t k = 0; k < n; k++) {
        pcm[k * 2] = (int16_t)d->samples[0][d->pending + k];
        pcm[k * 2 + 1] = (int16_t)d->samples[1][d->pending + k];
    }
    d->position += n;
    d->pending += n;
    d->available -= n;
    *frames = n;
    return VFLAC_OK;
}

int vflac_seek(struct vflac *d, uint64_t sample)
{
    int result;
    if (!d || !d->opened)
        return VFLAC_ARGUMENT;
    if (d->total_samples && sample > d->total_samples)
        return VFLAC_SEEK;
    d->error = 0;
    d->input_offset = d->audio_offset;
    d->input_bytes = d->available = d->pending = 0;
    d->position = d->decoded_samples = 0;
    while (d->decoded_samples < sample) {
        result = next_frame(d);
        if (result != VFLAC_OK)
            return result == VFLAC_EOF ? fail(d, VFLAC_SEEK) : result;
        if (d->decoded_samples >= sample) {
            d->pending = (uint32_t)(sample - d->position);
            d->available = (uint32_t)(d->decoded_samples - sample);
            break;
        }
        d->position = d->decoded_samples;
        d->available = 0;
    }
    d->position = sample;
    return VFLAC_OK;
}

const char *vflac_message(int result)
{
    switch (result) {
    case VFLAC_OK: return "PCM available";
    case VFLAC_EOF: return "End of stream";
    case VFLAC_ARGUMENT: return "Invalid decoder argument";
    case VFLAC_IO: return "FLAC read failed";
    case VFLAC_FORMAT: return "Invalid native FLAC metadata";
    case VFLAC_UNSUPPORTED: return "Requires 16-bit stereo 44.1 kHz FLAC, blocks <=4608, frames <=32 KiB, metadata <=16 MiB";
    case VFLAC_TRUNCATED: return "Truncated FLAC stream";
    case VFLAC_FRAME: return "Invalid or out-of-sequence FLAC frame";
    case VFLAC_CRC: return "FLAC frame checksum failed";
    case VFLAC_SEEK: return "Seek past end of FLAC stream";
    default: return "Unknown FLAC error";
    }
}
