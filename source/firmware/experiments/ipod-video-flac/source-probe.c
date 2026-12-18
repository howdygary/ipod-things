/* SPDX-License-Identifier: GPL-3.0-only */
/* Native source bridge for the isolated experiment and opt-in GaryOS --flac build. */
#include "vflac.h"
#include "../ipod-video-sync/fw13.h"

extern int native_factory_original(void *, int, const uint16_t *, int, void **);
extern int native_classify_original(const uint16_t *);

#ifndef NATIVE
#define NATIVE(address, type) ((type)(address))
#endif
#define FILE_BYTES 532u
#define FILE_STATUS 0x210u

struct bridge {
    uint32_t file[FILE_BYTES / 4];
    struct vflac decoder;
    uint32_t position, bytes, cached_sample;
    int active, cached, error;
    uint8_t header[44], sample[4];
};

volatile uint32_t flac_source_diagnostics[12];

static int is_flac(const uint16_t *path)
{
    unsigned n = 0;
    if (!path) return 0;
    while (n < 256 && path[n]) n++;
    return n >= 5 && n < 256 && path[n - 5] == '.' &&
        (path[n - 4] | 32) == 'f' && (path[n - 3] | 32) == 'l' &&
        (path[n - 2] | 32) == 'a' && (path[n - 1] | 32) == 'c';
}

static int status(struct bridge *s, int result)
{
    ((uint8_t *)s)[FILE_STATUS] = (uint8_t)result;
    return result;
}

static int raw_read_at(void *context, uint32_t offset, void *out, uint32_t bytes)
{
    struct bridge *s = context;
    int64_t position = offset;
    int error = NATIVE(0x125bec, int (*)(void *, int64_t *, int))(s, &position, 0);
    if (error) return -1;
    error = NATIVE(0x125b94, int (*)(void *, void *, uint32_t *))(s, out, &bytes);
    if (error && error != 8) return -1;
    return (int)bytes;
}

static int fail(struct bridge *s, int result)
{
    s->error = result;
    flac_source_diagnostics[3]++;
    flac_source_diagnostics[4] = (uint32_t)result;
    return status(s, 4);
}

static void put32(uint8_t *p, uint32_t n)
{
    for (unsigned k = 0; k < 4; k++) p[k] = (uint8_t)(n >> (k * 8));
}

static int bridge_open_path(struct bridge *s, int volume, const uint16_t *path, int mode)
{
    static const uint8_t header[44] = {
        'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0,
        0x44, 0xac, 0, 0, 0x10, 0xb1, 2, 0, 4, 0, 16, 0,
        'd', 'a', 't', 'a', 0, 0, 0, 0
    };
    int selected = is_flac(path);
    s->active = s->cached = s->error = 0;
    int result = NATIVE(0x125b04, int (*)(void *, int, const uint16_t *, int))(
        s, volume, path, mode);
    if (result || !selected) return result;
    flac_source_diagnostics[1]++;
    uint64_t bytes = NATIVE(0x125cc4, uint64_t (*)(void *))(s);
    if (mode != 1 || bytes > UINT32_MAX) result = VFLAC_UNSUPPORTED;
    else result = vflac_open(&s->decoder, raw_read_at, s, (uint32_t)bytes);
    if (result == VFLAC_OK && (!s->decoder.total_samples ||
        s->decoder.total_samples > (INT32_MAX - sizeof(header)) / 4))
        result = VFLAC_UNSUPPORTED;
    if (result != VFLAC_OK) {
        NATIVE(0x125c6c, int (*)(void *))(s);
        return fail(s, result);
    }
    s->active = 1;
    s->position = 0;
    s->bytes = sizeof(header) + (uint32_t)s->decoder.total_samples * 4;
    for (unsigned k = 0; k < sizeof(header); k++) s->header[k] = header[k];
    put32(s->header + 4, s->bytes - 8);
    put32(s->header + 40, s->bytes - sizeof(header));
    flac_source_diagnostics[5] = sizeof(*s);
    return status(s, 0);
}

static int bridge_open(struct bridge *s)
{
    return bridge_open_path(s, (int)s->file[2], (const uint16_t *)((uint8_t *)s + 12),
        (int)s->file[0x20c / 4]);
}

static int at_sample(struct bridge *s, uint32_t sample)
{
    if (s->decoder.position == sample && !s->decoder.error) return VFLAC_OK;
    return vflac_seek(&s->decoder, sample);
}

static int bridge_read(struct bridge *s, void *out, uint32_t *bytes)
{
    if (!s->active) {
        if (s->error) { *bytes = 0; return status(s, 4); }
        return NATIVE(0x125b94, int (*)(void *, void *, uint32_t *))(s, out, bytes);
    }
    uint8_t *p = out;
    uint32_t wanted = *bytes, done = 0;
    *bytes = 0;
    flac_source_diagnostics[2]++;
    if (s->error) return status(s, 4);
    while (done < wanted && s->position < s->bytes) {
        if (s->position < sizeof(s->header)) {
            p[done++] = s->header[s->position++];
            continue;
        }
        uint32_t offset = s->position - sizeof(s->header);
        uint32_t sample = offset / 4, frames;
        int result;
        if (offset % 4 || wanted - done < 4) {
            if (!s->cached || s->cached_sample != sample) {
                int16_t pcm[2];
                result = at_sample(s, sample);
                if (result == VFLAC_OK) result = vflac_read(&s->decoder, pcm, 1, &frames);
                if (result != VFLAC_OK) return fail(s, result ? result : VFLAC_TRUNCATED);
                s->sample[0] = (uint8_t)pcm[0];
                s->sample[1] = (uint8_t)((uint16_t)pcm[0] >> 8);
                s->sample[2] = (uint8_t)pcm[1];
                s->sample[3] = (uint8_t)((uint16_t)pcm[1] >> 8);
                s->cached_sample = sample;
                s->cached = 1;
            }
            p[done++] = s->sample[offset % 4];
            s->position++;
            continue;
        }
        int16_t pcm[256 * 2];
        uint32_t capacity = (wanted - done) / 4;
        if (capacity > 256) capacity = 256;
        result = at_sample(s, sample);
        if (result == VFLAC_OK) result = vflac_read(&s->decoder, pcm, capacity, &frames);
        if (result != VFLAC_OK) return fail(s, result ? result : VFLAC_TRUNCATED);
        for (uint32_t k = 0; k < frames * 2; k++) {
            p[done + k * 2] = (uint8_t)pcm[k];
            p[done + k * 2 + 1] = (uint8_t)((uint16_t)pcm[k] >> 8);
        }
        done += frames * 4;
        s->position += frames * 4;
        s->cached = 0;
    }
    *bytes = done;
    flac_source_diagnostics[6] += done;
    /* Native readers accept a successful short buffer, including the final one. */
    return status(s, done || !wanted ? 0 : 8);
}

static int bridge_seek(struct bridge *s, int64_t *offset, int origin)
{
    if (!s->active)
        return NATIVE(0x125bec, int (*)(void *, int64_t *, int))(s, offset, origin);
    int64_t base;
    if (origin == 0) base = 0;
    else if (origin == 1) base = s->position;
    else if (origin == 2) base = s->bytes;
    else return status(s, 4);
    if (*offset < -base || *offset > (int64_t)s->bytes - base) return status(s, 4);
    s->position = (uint32_t)(base + *offset);
    *offset = s->position;
    s->cached = 0;
    s->error = 0;
    flac_source_diagnostics[7]++;
    return status(s, 0);
}

static int64_t bridge_tell(struct bridge *s)
{
    return s->active ? (int64_t)s->position : NATIVE(0x125a8c, int64_t (*)(void *))(s);
}

static uint64_t bridge_size(struct bridge *s)
{
    return s->active ? s->bytes : NATIVE(0x125cc4, uint64_t (*)(void *))(s);
}

static int bridge_close(struct bridge *s)
{
    s->active = s->cached = 0;
    flac_source_diagnostics[8]++;
    return NATIVE(0x125c6c, int (*)(void *))(s);
}

static void *bridge_destroy(struct bridge *s)
{
    s->active = s->cached = 0;
    return NATIVE(0x125dcc, void *(*)(void *))(s);
}

static void bridge_delete(struct bridge *s)
{
    bridge_destroy(s);
    flac_source_diagnostics[9]++;
    fw_free(s);
}

static const uintptr_t bridge_ops[20] = {
    (uintptr_t)bridge_open, 0, (uintptr_t)bridge_read, 0,
    (uintptr_t)bridge_seek, (uintptr_t)bridge_tell, 0, (uintptr_t)bridge_close,
    (uintptr_t)bridge_destroy, (uintptr_t)bridge_delete, (uintptr_t)bridge_open_path, 0,
    0x125acc, 0, (uintptr_t)bridge_size, 0x125cbc, 0x125d30, 0x125cb4, 0, 0
};

int flac_source_factory(void *factory, int volume, const uint16_t *path, int mode, void **out)
{
    if (!is_flac(path)) return native_factory_original(factory, volume, path, mode, out);
    if (!out) return 8;
    *out = 0;
    struct bridge *s = fw_malloc(sizeof(*s));
    if (!s) {
        flac_source_diagnostics[10]++;
        return 7;
    }
    uint8_t *p = (uint8_t *)s;
    for (unsigned k = 0; k < sizeof(*s); k++) p[k] = 0;
    NATIVE(0x125d38, void *(*)(void *, int, const uint16_t *, int))(s, volume, path, mode);
    s->file[0] = (uint32_t)(uintptr_t)bridge_ops;
    *out = s;
    flac_source_diagnostics[0]++;
    return 0;
}

int flac_source_classify_impl(const uint16_t *path)
{
    if (is_flac(path)) {
        flac_source_diagnostics[11]++;
        return 1;
    }
    return native_classify_original(path);
}
