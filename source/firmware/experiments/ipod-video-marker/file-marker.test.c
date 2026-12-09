/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

void video_marker_draw(void *view, const char *text, void *options);

static struct {
    unsigned char padding[0x1c];
    unsigned short element;
} view = {{0}, 0x63f8};
static int options, scenario;
static unsigned allocations, opens, reads, closes, releases, draws;
static unsigned char *memory;
static const char *seen_text;

void label_draw(void *object, const char *text, void *argument)
{
    assert(object == &view && argument == &options);
    seen_text = text;
    ++draws;
}

void *fw_alloc(unsigned size)
{
    assert(size == 340);
    assert(++allocations == 1);
    if (scenario == 10) {
        video_marker_draw(&view, "1.3", &options);
        assert(strcmp(seen_text, "RevisionOS: loading") == 0);
    }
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
    view.element = 0x63bd;
    video_marker_draw(&view, "1.3", &options);
    assert(allocations == 0 && strcmp(seen_text, "1.3") == 0);
    view.element = 0x63f8;
    video_marker_draw(&view, "1.3", &options);
    const char *expected = scenario == 1 ? "1.3 RevisionOS" :
        scenario == 2 ? "RevisionOS: open error" :
        scenario == 3 || scenario == 12 ? "RevisionOS: read error" :
        scenario == 4 ? "RevisionOS: close error" :
        scenario == 5 || scenario == 13 ? "RevisionOS: text error" :
        scenario == 6 || scenario == 7 || scenario == 14 || scenario == 15 ?
        "RevisionOS: text size" :
        scenario == 8 ? "RevisionOS: alloc error" :
        scenario == 16 ? "123456789012345678901234" : "Hello RevisionOS";
    assert(strcmp(seen_text, expected) == 0);
    assert(allocations == 1);
    assert(opens == (unsigned)(scenario != 8));
    unsigned opened = scenario != 1 && scenario != 2 && scenario != 8;
    assert(reads == opened && closes == opened);
    unsigned failed = scenario >= 1 && scenario <= 8 && scenario != 8;
    if (scenario >= 12 && scenario <= 15)
        failed = 1;
    assert(releases == failed);
    unsigned previous_draws = draws;
    video_marker_draw(&view, "1.3", &options);
    assert(draws == previous_draws + 1 && strcmp(seen_text, expected) == 0);
    assert(allocations == 1 && opens == (unsigned)(scenario != 8));
    assert(reads == opened && closes == opened && releases == failed);
    view.element = 0x63bd;
    video_marker_draw(&view, "1.3", &options);
    assert(strcmp(seen_text, "1.3") == 0 && allocations == 1);
    free(memory);
    return 0;
}
