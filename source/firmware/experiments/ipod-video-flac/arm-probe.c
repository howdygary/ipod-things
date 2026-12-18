/* SPDX-License-Identifier: GPL-3.0-only */
/* Standalone emulator test image. Not an Apple firmware patch or installable OS. */
#include "vflac.h"

extern const uint8_t fixture_flac[], fixture_pcm[];
extern const uint32_t fixture_flac_bytes, fixture_pcm_frames;
static struct vflac decoder;
static volatile uint32_t *const report = (volatile uint32_t *)0x11f00000;

static int read_at(void *context, uint32_t offset, void *out, uint32_t bytes)
{
    uint8_t *p = out;
    (void)context;
    if (offset > fixture_flac_bytes || bytes > fixture_flac_bytes - offset)
        return -1;
    if (bytes > 127) bytes = 127;
    for (uint32_t k = 0; k < bytes; k++) p[k] = fixture_flac[offset + k];
    return (int)bytes;
}

static int check_tail(uint32_t position)
{
    int16_t pcm[257 * 2];
    uint32_t frames;
    int result;
    while ((result = vflac_read(&decoder, pcm, 257, &frames)) == VFLAC_OK) {
        if (frames > fixture_pcm_frames - position) return __LINE__;
        for (uint32_t k = 0; k < frames * 2; k++) {
            uint16_t expected = fixture_pcm[position * 4 + k * 2] |
                (uint16_t)fixture_pcm[position * 4 + k * 2 + 1] << 8;
            if ((uint16_t)pcm[k] != expected) return __LINE__;
        }
        position += frames;
    }
    report[2] = (uint32_t)result;
    report[3] = position;
    if (result != VFLAC_EOF || position != fixture_pcm_frames) return __LINE__;
    return 0;
}

void vflac_probe(void)
{
    uint32_t seeks[6] = {0, 1, 16, fixture_pcm_frames / 2, fixture_pcm_frames - 1, fixture_pcm_frames};
    int error;
    report[0] = 0x56464c41;
    report[1] = 0xffffffffu;
    report[2] = report[3] = 0;
    report[4] = sizeof(decoder);
    error = vflac_open(&decoder, read_at, 0, fixture_flac_bytes);
    if (error != VFLAC_OK) {
        report[1] = __LINE__;
        report[2] = (uint32_t)error;
        return;
    }
    for (unsigned k = 0; k < 6; k++) {
        error = vflac_seek(&decoder, seeks[k]);
        if (error != VFLAC_OK) {
            report[1] = __LINE__;
            report[2] = (uint32_t)error;
            return;
        }
        error = check_tail(seeks[k]);
        if (error) {
            report[1] = (uint32_t)error;
            return;
        }
    }
    report[1] = 0;
}
