/* SPDX-License-Identifier: GPL-3.0-only */
/* Host-only test adapter: never linked into GaryOS. */
#include "vflac.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct source {
    uint8_t *bytes;
    uint32_t length, chunk, fault_at;
    int fault;
};

static int read_at(void *context, uint32_t offset, void *out, uint32_t bytes)
{
    struct source *s = context;
    if (offset >= s->fault_at) {
        if (s->fault == 1) return -1;
        if (s->fault == 2) return 0;
        if (s->fault == 3) return (int)bytes + 1;
    }
    if (offset > s->length) return -1;
    if (bytes > s->length - offset) bytes = s->length - offset;
    if (s->chunk && bytes > s->chunk) bytes = s->chunk;
    memcpy(out, s->bytes + offset, bytes);
    return (int)bytes;
}

int main(int argc, char **argv)
{
    struct source s = {0};
    struct vflac *d;
    FILE *input, *output;
    long length;
    int result;
    uint32_t capacity, frames;
    int16_t pcm[VFLAC_BLOCK_SAMPLES * 2];
    if (argc != 9) {
        fprintf(stderr, "usage: host INPUT OUTPUT READ_CHUNK PCM_CAPACITY SEEK FAULT FAULT_AT SIZE_DELTA\n");
        return 2;
    }
    input = fopen(argv[1], "rb");
    if (!input || fseek(input, 0, SEEK_END) || (length = ftell(input)) < 0 ||
        (unsigned long)length > UINT32_MAX || fseek(input, 0, SEEK_SET)) {
        fprintf(stderr, "Cannot read test input\n");
        return 2;
    }
    s.length = (uint32_t)length;
    s.bytes = malloc(s.length ? s.length : 1);
    d = malloc(sizeof(*d));
    if (!s.bytes || !d || fread(s.bytes, 1, s.length, input) != s.length || fclose(input)) {
        fprintf(stderr, "Cannot load test input\n");
        return 2;
    }
    s.chunk = (uint32_t)strtoul(argv[3], NULL, 10);
    capacity = (uint32_t)strtoul(argv[4], NULL, 10);
    s.fault = atoi(argv[6]);
    s.fault_at = (uint32_t)strtoul(argv[7], NULL, 10);
    assert(capacity && capacity <= VFLAC_BLOCK_SAMPLES);
    output = fopen(argv[2], "wb");
    if (!output) { fprintf(stderr, "Cannot create test output\n"); return 2; }
    result = vflac_open(d, read_at, &s, s.length + (uint32_t)atoi(argv[8]));
    if (result > 0) {
        frames = 123;
        assert(vflac_read(d, pcm, 0, &frames) == VFLAC_ARGUMENT && frames == 0);
        assert(!d->error && d->position == 0);
        if (d->total_samples)
            assert(vflac_seek(d, d->total_samples + 1) == VFLAC_SEEK && !d->error);
        result = vflac_seek(d, strtoull(argv[5], NULL, 10));
        while (result > 0 && (result = vflac_read(d, pcm, capacity, &frames)) > 0) {
            for (uint32_t k = 0; k < frames * 2; k++) {
                uint16_t value = (uint16_t)pcm[k];
                assert(fputc(value & 255, output) != EOF);
                assert(fputc(value >> 8, output) != EOF);
            }
        }
        if (result < 0) {
            int again = vflac_read(d, pcm, capacity, &frames);
            assert(again == result && frames == 0);
            if (s.fault == 1 || s.fault == 2 || s.fault == 3) {
                s.fault = 0;
                assert(vflac_seek(d, 0) == VFLAC_OK);
                assert(vflac_read(d, pcm, capacity, &frames) == VFLAC_OK && frames > 0);
            }
        } else {
            assert(vflac_read(d, pcm, capacity, &frames) == VFLAC_EOF && frames == 0);
            assert(vflac_seek(d, 0) == VFLAC_OK);
        }
    }
    assert(!fclose(output));
    fprintf(stderr, "result=%d state_bytes=%zu position=%llu: %s\n", result, sizeof(*d),
            (unsigned long long)d->position, vflac_message(result));
    free(d);
    free(s.bytes);
    return result < 0 ? 1 : 0;
}
