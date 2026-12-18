/* SPDX-License-Identifier: GPL-3.0-only */
/* Emulator-only ABI experiment. Never link this into GaryOS or install it. */
#include "vflac.h"

extern const uint8_t fixture_flac[], fixture_pcm[];
extern const uint32_t fixture_flac_bytes, fixture_pcm_frames;
extern int flac_classify_registers(const uint16_t *, uint32_t *);
extern int native_classify_original(const uint16_t *);
static volatile uint32_t *const report = (volatile uint32_t *)0x11f00000;

struct source;
struct source_ops {
    int (*open)(struct source *);
    void (*reserved_04)(void);
    int (*read)(struct source *, void *, uint32_t *);
    void (*reserved_0c)(void);
    int (*seek)(struct source *, int64_t *, int);
};

struct source {
    const struct source_ops *ops;
    struct vflac decoder;
    uint32_t position, bytes, cached_sample;
    int cached;
    uint8_t header[44], sample[4];
};

static struct source source;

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

static void put32(uint8_t *p, uint32_t n)
{
    for (unsigned k = 0; k < 4; k++) p[k] = (uint8_t)(n >> (k * 8));
}

static int source_read(struct source *s, void *out, uint32_t *bytes)
{
    uint8_t *p = out;
    uint32_t wanted = *bytes, done = 0;
    report[11]++;
    *bytes = 0;
    while (done < wanted && s->position < s->bytes) {
        if (s->position < sizeof(s->header)) {
            p[done++] = s->header[s->position++];
            continue;
        }
        uint32_t offset = s->position - sizeof(s->header);
        uint32_t sample = offset / 4;
        if (!s->cached || s->cached_sample != sample) {
            int16_t pcm[2];
            uint32_t frames;
            int result;
            if (s->decoder.position != sample) {
                result = vflac_seek(&s->decoder, sample);
                if (result != VFLAC_OK) return 4;
            }
            result = vflac_read(&s->decoder, pcm, 1, &frames);
            if (result != VFLAC_OK || frames != 1) return 4;
            s->sample[0] = (uint8_t)pcm[0];
            s->sample[1] = (uint8_t)((uint16_t)pcm[0] >> 8);
            s->sample[2] = (uint8_t)pcm[1];
            s->sample[3] = (uint8_t)((uint16_t)pcm[1] >> 8);
            s->cached_sample = sample;
            s->cached = 1;
        }
        p[done++] = s->sample[offset % 4];
        s->position++;
    }
    *bytes = done;
    return done || !wanted ? 0 : 8;
}

static int source_seek(struct source *s, int64_t *offset, int origin)
{
    int64_t base;
    report[12]++;
    if (origin == 0) base = 0;
    else if (origin == 1) base = s->position;
    else if (origin == 2) base = s->bytes;
    else return 4;
    if (*offset < -base || *offset > (int64_t)s->bytes - base) return 4;
    s->position = (uint32_t)(base + *offset);
    *offset = s->position;
    return 0;
}

static const struct source_ops source_ops = {0, 0, source_read, 0, source_seek};

static int check_pcm(uint32_t offset)
{
    uint8_t bytes[257];
    int64_t position = (int64_t)sizeof(source.header) + offset;
    if (source_seek(&source, &position, 0)) return __LINE__;
    while (offset < fixture_pcm_frames * 4) {
        uint32_t count = fixture_pcm_frames * 4 - offset;
        if (count > sizeof(bytes)) count = sizeof(bytes);
        if (source_read(&source, bytes, &count)) return __LINE__;
        for (uint32_t k = 0; k < count; k++)
            if (bytes[k] != fixture_pcm[offset + k]) return __LINE__;
        offset += count;
    }
    uint32_t count = 1;
    if (source_read(&source, bytes, &count) != 8 || count != 0) return __LINE__;
    report[3] = offset / 4;
    return 0;
}

void vflac_probe(void)
{
    static const uint16_t paths[2][8] = {
        {'T', '.', 'f', 'l', 'a', 'c', 0}, {'T', '.', 'w', 'a', 'v', 0}
    };
    static const uint8_t header[44] = {
        'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0,
        0x44, 0xac, 0, 0, 0x10, 0xb1, 2, 0, 4, 0, 16, 0,
        'd', 'a', 't', 'a', 0, 0, 0, 0
    };
    uint32_t riff[12] = {0}, format[16] = {0}, extra[4] = {0};
    int error;
    report[0] = 0x56464c41;
    report[1] = 0xffffffffu;
    report[4] = sizeof(source);
    for (unsigned k = 0; k < 2; k++) {
        uint32_t preserved[7] = {0};
        int expected = k ? native_classify_original(paths[k]) : 1;
        if (flac_classify_registers(paths[k], preserved) != expected) {
            report[1] = __LINE__;
            return;
        }
        for (unsigned n = 0; n < 7; n++) if (preserved[n] != (n + 1) * 0x11) {
            report[1] = __LINE__;
            return;
        }
    }
    error = vflac_open(&source.decoder, read_at, 0, fixture_flac_bytes);
    report[2] = (uint32_t)error;
    if (error != VFLAC_OK) { report[1] = __LINE__; return; }
    source.ops = &source_ops;
    source.bytes = sizeof(header) + fixture_pcm_frames * 4;
    for (unsigned k = 0; k < sizeof(header); k++) source.header[k] = header[k];
    put32(source.header + 4, source.bytes - 8);
    put32(source.header + 40, source.bytes - sizeof(header));
    ((uint8_t *)riff)[0x20] = 250;
    for (unsigned k = 0x21; k <= 0x24; k++) ((uint8_t *)riff)[k] = 255;
    riff[10] = (uint32_t)&source;
    format[7] = (uint32_t)extra;
    report[13] = 1;
    error = ((int (*)(void *))0x1343b8)(riff);
    report[2] = (uint32_t)error;
    if (error != 0) { report[1] = __LINE__; return; }
    report[13] = 2;
    error = ((int (*)(void *, void *))0xc4c7c)(riff, format);
    report[2] = (uint32_t)error;
    if (error != 0) { report[1] = __LINE__; return; }
    report[5] = format[0];
    report[6] = format[1];
    report[7] = format[3] & 0xffff;
    report[8] = format[5];
    report[9] = format[4];
    report[10] = ((uint8_t *)format)[0x18];
    report[13] = 3;
    error = check_pcm(0);
    if (!error) error = check_pcm(fixture_pcm_frames * 2 + 1);
    if (!error) error = check_pcm(1);
    report[1] = (uint32_t)error;
    if (!error) report[13] = 4;
}
