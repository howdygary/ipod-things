/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

void video_version_hook(unsigned short *text);

static int scenario;
static unsigned allocations, opens, reads, closes, releases, formats, calls;
static unsigned char *memory;
static const char *formatted;

void version_format(unsigned short *text)
{
    unsigned length = (unsigned)strlen(formatted);
    ++formats;
    text[0] = (unsigned short)length;
    for (unsigned i = 0; i < length; ++i)
        text[i + 1] = (unsigned char)formatted[i];
}

/* One provider call: Apple formats `value`, and the hook must leave exactly `expected`. */
static void call(const char *value, const char *expected)
{
    unsigned short text[256];
    unsigned length = (unsigned)strlen(expected), first = ++calls, before = formats;
    memset(text, 0xa5, sizeof(text));
    formatted = value;
    video_version_hook(text);
    /* One format per provider call, counting a call nested inside loading. */
    assert(formats - before == calls - first + 1 && text[0] == length);
    for (unsigned i = 0; i < length; ++i)
        assert(text[i + 1] == (unsigned char)expected[i]);
    for (unsigned i = length + 1; i < 256; ++i)
        assert(text[i] == 0xa5a5);
}

void *fw_alloc(unsigned size)
{
    assert(size == 340);
    assert(++allocations == 1);
    if (scenario == 10)
        call("1.3", "RevisionOS: loading");
    if (scenario == 8)
        return NULL;
    memory = malloc(size);
    assert(memory);
    memset(memory, 0xa5, size);
    return memory;
}

void fw_free(void *allocation)
{
    assert(allocation == memory);
    ++releases;
    free(memory);
    memory = NULL;
}

int file_open(void *path, void *handle, int zero, unsigned mode)
{
    assert(path == memory && handle == memory + 0x108);
    assert(zero == 0 && mode == 0x64617461u);
    assert(*(unsigned *)path == 0);
    assert(strcmp((char *)path + 4, "Revision\\hello.txt") == 0);
    for (unsigned i = 4 + sizeof("Revision\\hello.txt"); i < 340; ++i)
        assert(memory[i] == 0);
    ++opens;
    return scenario == 1 ? -43 : scenario == 2 ? -50 : 0;
}

int file_read(void *handle, unsigned *length, void *buffer)
{
    const char *text = scenario == 5 ? "bad\ttext" :
        scenario == 6 ? "" : scenario == 7 ? "1234567890123456789012345" :
        scenario == 11 ? "Hello RevisionOS\r\n" :
        scenario == 13 ? "bad\001text" :
        scenario == 14 ? "123456789012345678901234\r\nX" :
        scenario == 15 ? "123456789012345678901234\n\n\n" :
        scenario == 16 ? "123456789012345678901234\r\n" : "Hello RevisionOS";
    assert(handle == memory + 0x108 && buffer == memory + 0x138 && *length == 27);
    ++reads;
    *length = scenario == 12 ? 28 : (unsigned)strlen(text);
    memcpy(buffer, text, strlen(text));
    if (scenario == 3)
        return -36;
    return scenario == 9 || scenario == 14 || scenario == 15 ? 0 : -39;
}

int file_close(void *handle)
{
    assert(handle == memory + 0x108);
    ++closes;
    return scenario == 4 ? -36 : 0;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = atoi(argv[1]);
    assert(scenario >= 0 && scenario <= 16);
    call("1.2", "1.2");
    assert(allocations == 0);
    const char *expected = scenario == 1 ? "1.3 RevisionOS" :
        scenario == 2 ? "RevisionOS: open error" :
        scenario == 3 || scenario == 12 ? "RevisionOS: read error" :
        scenario == 4 ? "RevisionOS: close error" :
        scenario == 5 || scenario == 13 ? "RevisionOS: text error" :
        scenario == 6 || scenario == 7 || scenario == 14 || scenario == 15 ?
        "RevisionOS: text size" :
        scenario == 8 ? "RevisionOS: alloc error" :
        scenario == 16 ? "123456789012345678901234" : "Hello RevisionOS";
    call("1.3", expected);
    assert(allocations == 1);
    assert(opens == (unsigned)(scenario != 8));
    unsigned opened = scenario != 1 && scenario != 2 && scenario != 8;
    assert(reads == opened && closes == opened);
    unsigned failed = scenario >= 1 && scenario <= 8 && scenario != 8;
    if (scenario >= 12 && scenario <= 15)
        failed = 1;
    assert(releases == failed);
    call("1.3", expected);
    assert(allocations == 1 && opens == (unsigned)(scenario != 8));
    assert(reads == opened && closes == opened && releases == failed);
    call("1.3.1", "1.3.1");
    assert(allocations == 1);
    free(memory);
    return 0;
}
