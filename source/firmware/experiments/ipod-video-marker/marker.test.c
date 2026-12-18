/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <string.h>

void video_version_hook(unsigned short *text);

static const char *formatted;
static unsigned calls;

void version_format(unsigned short *text)
{
    unsigned length = (unsigned)strlen(formatted);
    ++calls;
    text[0] = (unsigned short)length;
    for (unsigned i = 0; i < length; ++i)
        text[i + 1] = (unsigned char)formatted[i];
}

static void check(const char *value, const char *expected)
{
    unsigned short text[256];
    unsigned length = (unsigned)strlen(expected);
    memset(text, 0xa5, sizeof(text));
    formatted = value;
    calls = 0;
    video_version_hook(text);
    assert(calls == 1 && text[0] == length);
    for (unsigned i = 0; i < length; ++i)
        assert(text[i + 1] == (unsigned char)expected[i]);
    for (unsigned i = length + 1; i < 256; ++i)
        assert(text[i] == 0xa5a5);
}

int main(void)
{
    check("1.3", "1.3 RevisionOS");
    check("1.3.1", "1.3.1");
    check("1.2", "1.2");
    check("13", "13");
    check("", "");
    return 0;
}
