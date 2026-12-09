/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stddef.h>
#include <string.h>

void video_marker_draw(void *view, const char *text, void *options);

static void *seen_view;
static const char *seen_text;
static void *seen_options;
static unsigned calls;

void label_draw(void *view, const char *text, void *options)
{
    seen_view = view;
    seen_text = text;
    seen_options = options;
    ++calls;
}

static void check(unsigned short element, const char *text, int replace)
{
    struct {
        unsigned char padding[0x1c];
        unsigned short element;
    } view = {{0}, element}, before = view;
    int options = 0;
    calls = 0;
    video_marker_draw(&view, text, &options);
    assert(calls == 1);
    assert(seen_view == &view && seen_options == &options);
    assert(memcmp(&view, &before, sizeof(view)) == 0);
    if (replace) {
        assert(strcmp(seen_text, "1.3 RevisionOS") == 0);
    } else {
        assert(seen_text == text);
    }
}

int main(void)
{
    check(0x63f8, "1.3", 1);
    check(0x63bd, "1.3", 0);
    check(0x63f8, "1.3.1", 0);
    check(0x63f8, "1", 0);
    check(0x63f8, "", 0);
    check(0x63f8, NULL, 0);
    check(0x63f8, "\001opaque", 0);
    return 0;
}
