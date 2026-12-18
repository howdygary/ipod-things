/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uintptr_t test_native(unsigned address);
#define NATIVE(address, type) ((type)test_native(address))
#include "source-probe.c"
#define flac_source_classify flac_source_classify_impl

static uint8_t *input, *expected;
static uint32_t input_bytes, expected_bytes;
static unsigned allocations, frees, originals, destructors;
static int allocation_fault, read_fault;
static const uint16_t flac_path[] = {'T', '.', 'F', 'l', 'A', 'c', 0};
static const uint16_t wav_path[] = {'T', '.', 'w', 'a', 'v', 0};

void *fw_malloc(uint32_t bytes)
{
    if (allocation_fault) return 0;
    void *p = malloc(bytes);
    assert(p);
    allocations++;
    return p;
}

void fw_free(void *p)
{
    frees++;
    free(p);
}

int native_factory_original(void *factory, int volume, const uint16_t *path, int mode, void **out)
{
    assert(factory == (void *)1 && volume == 2 && path == wav_path && mode == 1);
    originals++;
    *out = (void *)3;
    return 17;
}

int native_classify_original(const uint16_t *path)
{
    (void)path;
    return 23;
}

static int raw_open(void *object, int volume, const uint16_t *path, int mode)
{
    struct bridge *s = object;
    uint16_t copy[256] = {0};
    unsigned n = 0;
    while (path[n] && n < 255) { copy[n] = path[n]; n++; }
    memcpy((uint8_t *)s + 12, copy, sizeof(copy));
    s->file[1] = 0;
    s->file[2] = (uint32_t)volume;
    s->file[0x20c / 4] = (uint32_t)mode;
    ((uint8_t *)s)[0x211] = 1;
    return 0;
}

static void *raw_construct(void *object, int volume, const uint16_t *path, int mode)
{
    struct bridge *s = object;
    raw_open(s, volume, path, mode);
    ((uint8_t *)s)[0x211] = 0;
    return s;
}

static int raw_read(void *object, void *out, uint32_t *bytes)
{
    struct bridge *s = object;
    if (read_fault || !((uint8_t *)s)[0x211]) {
        *bytes = 0;
        return 4;
    }
    uint32_t count = *bytes;
    if (count > input_bytes - s->file[1]) count = input_bytes - s->file[1];
    if (count > 127) count = 127;
    memcpy(out, input + s->file[1], count);
    s->file[1] += count;
    *bytes = count;
    return count ? 0 : 8;
}

static int raw_seek(void *object, int64_t *offset, int origin)
{
    struct bridge *s = object;
    int64_t base = origin == 0 ? 0 : origin == 1 ? s->file[1] : input_bytes;
    assert(origin >= 0 && origin <= 2);
    if (*offset < -base || *offset > (int64_t)input_bytes - base) return 4;
    *offset += base;
    s->file[1] = (uint32_t)*offset;
    return 0;
}

static int64_t raw_tell(void *object) { return ((struct bridge *)object)->file[1]; }
static uint64_t raw_size(void *object) { (void)object; return input_bytes; }

static int raw_close(void *object)
{
    struct bridge *s = object;
    ((uint8_t *)s)[0x211] = 0;
    return 0;
}

static void *raw_destroy(void *object)
{
    struct bridge *s = object;
    destructors++;
    raw_close(s);
    return s;
}

static uintptr_t test_native(unsigned address)
{
    switch (address) {
    case 0x125d38: return (uintptr_t)raw_construct;
    case 0x125b04: return (uintptr_t)raw_open;
    case 0x125b94: return (uintptr_t)raw_read;
    case 0x125bec: return (uintptr_t)raw_seek;
    case 0x125a8c: return (uintptr_t)raw_tell;
    case 0x125cc4: return (uintptr_t)raw_size;
    case 0x125c6c: return (uintptr_t)raw_close;
    case 0x125dcc: return (uintptr_t)raw_destroy;
    default: assert(!"unexpected firmware call"); return 0;
    }
}

static struct bridge *create(int mode)
{
    void *out = 0;
    assert(flac_source_factory(0, 0, flac_path, mode, &out) == 0 && out);
    return out;
}

static void seek_to(struct bridge *s, int64_t position)
{
    int64_t offset = position;
    assert(bridge_seek(s, &offset, 0) == 0 && offset == position);
    assert(bridge_tell(s) == position);
}

static void check_stream(struct bridge *s)
{
    uint32_t total = expected_bytes + 44, done = 0;
    uint8_t *out = malloc(total + 32768);
    assert(out && bridge_size(s) == total);
    seek_to(s, 0);
    while (done < total) {
        uint32_t bytes = 32768;
        assert(bridge_read(s, out + done, &bytes) == 0);
        assert(bytes > 0 && bytes <= total - done);
        done += bytes;
    }
    assert(memcmp(out, "RIFF", 4) == 0);
    assert(memcmp(out + 44, expected, expected_bytes) == 0);
    uint32_t bytes = 1;
    assert(bridge_read(s, out, &bytes) == 8 && bytes == 0);
    assert(bridge_read(s, out, &bytes) == 0 && bytes == 0);
    free(out);
}

static void check_seeks(struct bridge *s)
{
    uint8_t out[257];
    uint32_t bytes = sizeof(out);
    seek_to(s, 45);
    assert(bridge_read(s, out, &bytes) == 0 && bytes == sizeof(out));
    assert(memcmp(out, expected + 1, bytes) == 0);
    int64_t offset = -17;
    assert(bridge_seek(s, &offset, 1) == 0 && offset == 285);
    bytes = sizeof(out);
    assert(bridge_read(s, out, &bytes) == 0 && memcmp(out, expected + 241, bytes) == 0);
    offset = -3;
    assert(bridge_seek(s, &offset, 2) == 0 && offset == expected_bytes + 41);
    bytes = 9;
    assert(bridge_read(s, out, &bytes) == 0 && bytes == 3);
    assert(memcmp(out, expected + expected_bytes - 3, 3) == 0);
    for (unsigned k = 0; k < 3; k++) {
        offset = k == 0 ? -1 : INT64_MAX;
        assert(bridge_seek(s, &offset, k == 2 ? 3 : 0) == 4);
        assert(bridge_tell(s) == expected_bytes + 44);
    }
}

static void check_failures(void)
{
    struct bridge *s = create(1);
    assert(bridge_open(s) == 0);
    seek_to(s, 44);
    uint8_t out[4];
    uint32_t bytes = sizeof(out);
    read_fault = 1;
    assert(bridge_read(s, out, &bytes) == 4 && bytes == 0 && s->error == VFLAC_IO);
    read_fault = 0;
    bytes = sizeof(out);
    assert(bridge_read(s, out, &bytes) == 4 && bytes == 0);
    seek_to(s, 44);
    bytes = sizeof(out);
    assert(bridge_read(s, out, &bytes) == 0 && bytes == 4);
    assert(memcmp(out, expected, 4) == 0);

    input[input_bytes - 1] ^= 1;
    seek_to(s, 0);
    uint8_t *all = malloc(expected_bytes + 44);
    assert(all);
    bytes = expected_bytes + 44;
    assert(bridge_read(s, all, &bytes) == 4 && bytes == 0 && s->error == VFLAC_CRC);
    input[input_bytes - 1] ^= 1;
    free(all);
    check_stream(s);
    bridge_delete(s);

    s = create(2);
    assert(bridge_open(s) == 4 && s->error == VFLAC_UNSUPPORTED && !s->active);
    bytes = 4;
    assert(bridge_read(s, out, &bytes) == 4 && bytes == 0);
    assert(bridge_open_path(s, 0, flac_path, 1) == 0);
    assert(bridge_close(s) == 0 && !s->active);
    assert(bridge_open(s) == 0);
    check_stream(s);
    assert(bridge_open_path(s, 0, wav_path, 1) == 0 && !s->active);
    bytes = 4;
    assert(bridge_read(s, out, &bytes) == 0 && memcmp(out, "fLaC", 4) == 0);
    int64_t offset = 1;
    assert(bridge_seek(s, &offset, 0) == 0 && bridge_tell(s) == 1);
    assert(bridge_size(s) == input_bytes);
    bridge_delete(s);

    uint8_t saved = input[20];
    input[20] &= (uint8_t)~14;
    s = create(1);
    assert(bridge_open(s) == 4 && s->error == VFLAC_UNSUPPORTED);
    assert(!((uint8_t *)s)[0x211]);
    input[20] = saved;
    assert(bridge_open(s) == 0);
    bridge_delete(s);

    uint8_t total[5];
    memcpy(total, input + 21, sizeof(total));
    for (unsigned k = 0; k < 2; k++) {
        input[21] &= 0xf0;
        memset(input + 22, 0, 4);
        if (k) input[22] = 0x20;
        s = create(1);
        assert(bridge_open(s) == 4 && s->error == VFLAC_UNSUPPORTED && !s->active);
        bridge_delete(s);
    }
    memcpy(input + 21, total, sizeof(total));
}

static uint8_t *load(const char *path, uint32_t *bytes)
{
    FILE *f = fopen(path, "rb");
    assert(f && fseek(f, 0, SEEK_END) == 0);
    long length = ftell(f);
    assert(length > 0 && length < 100000000 && fseek(f, 0, SEEK_SET) == 0);
    *bytes = (uint32_t)length;
    uint8_t *p = malloc(*bytes);
    assert(p && fread(p, 1, *bytes, f) == *bytes && fclose(f) == 0);
    return p;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    input = load(argv[1], &input_bytes);
    expected = load(argv[2], &expected_bytes);
    assert(expected_bytes > 1024);
    void *out = 0;
    assert(flac_source_factory((void *)1, 2, wav_path, 1, &out) == 17 && out == (void *)3);
    assert(originals == 1 && allocations == 0);
    assert(flac_source_classify(flac_path) == 1 && flac_source_classify(wav_path) == 23);
    assert(flac_source_classify(0) == 23);
    uint16_t long_path[256];
    for (unsigned k = 0; k < 256; k++) long_path[k] = 'x';
    assert(flac_source_classify(long_path) == 23);
    assert(flac_source_factory(0, 0, flac_path, 1, 0) == 8);
    allocation_fault = 1;
    assert(flac_source_factory(0, 0, flac_path, 1, &out) == 7 && !out);
    allocation_fault = 0;
    struct bridge *a = create(1), *b = create(1);
    assert(a != b && bridge_open(a) == 0 && bridge_open(b) == 0);
    check_seeks(a);
    check_stream(b);
    check_stream(a);
    bridge_delete(a);
    bridge_delete(b);
    check_failures();
    assert(allocations == frees && frees == destructors);
    fprintf(stderr, "source adapter checks passed; allocations=%u\n", allocations);
    free(input);
    free(expected);
    return 0;
}
