/* SPDX-License-Identifier: GPL-3.0-only */
/* Pure helpers of the iPod Video music sync, shared by the firmware build and the host tests.
 *
 * Track locations on firmware 1.3: Apple's setter 0x119fbc skips the first 20 characters of
 * every location (":iPod_Control:Music:"), converts at most 35 more and keeps them in a
 * 36-byte field of the track; the path builder 0xb78b8 puts "iPod_Control\Music\" back in
 * front. A location outside iPod_Control\Music, or a longer one, therefore opens the wrong
 * file. Such a location is kept whole in a heap record ('FLPT', as foldersync's path_hooks.c
 * does on the Classic) and the field holds a marker: byte 0 = 1, bytes 1..4 = the record. */
#ifndef VSYNC_UTIL_H
#define VSYNC_UTIL_H
#include <stdint.h>

#define VS_LPMAGIC   0x54504c46u          /* 'FLPT' */
#define VS_PATH_MAX  255                  /* the longest path the firmware's FAT layer takes */
#define VS_LOC_INLINE 55                  /* Apple's cap: 20 skipped + 35 kept */

/* Settings > About: Apple's version formatter writes a length-prefixed UTF-16 text (at most 255
 * units). Exactly "1.3" becomes the ASCII `mark`; any other text is left as Apple wrote it. */
static void vs_mark_version(uint16_t *text, const char *mark)
{
    unsigned i;
    if (!text || !mark || text[0] != 3 || text[1] != '1' || text[2] != '.' || text[3] != '3')
        return;
    for (i = 0; mark[i] && i < 255; i++) text[i + 1] = (uint8_t)mark[i];
    text[0] = (uint16_t)i;
}

/* Apple passes the UTF-16 unit count as the byte length of the UTF-8 text, one byte short per
 * non-ASCII character. The real length when the NUL-terminated text has exactly n units. */
static int vs_loc_len(const char *s, int n)
{
    int m = 0, units = 0;
    if (!s || n <= 0) return n;
    while (m < 3 * n + 3 && m < 1024 && s[m]) {
        unsigned char c = (unsigned char)s[m++];
        if ((c & 0xc0u) != 0x80u)
            units += (c >= 0xf0u) ? 2 : 1;
    }
    return (m > n && !s[m] && units == n) ? m : n;
}

/* 1 if Apple's field cannot hold the location (s, n bytes of UTF-8). */
static int vs_loc_needs_record(const char *s, int n)
{
    static const char prefix[] = ":ipod_control:music:";
    int i;
    if (n > VS_LOC_INLINE || n < 20) return 1;
    for (i = 0; i < 20; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != prefix[i]) return 1;
    }
    return 0;
}

/* Apple's conversion of a whole location into a volume path: no leading ':', ':' becomes '\',
 * '\' becomes '_'. Returns the length, or -1 if the path does not fit (cap bytes with the NUL). */
static int vs_loc_convert(char *d, int cap, const char *s, int n)
{
    int i = (n > 0 && s[0] == ':') ? 1 : 0, k = 0;
    for (; i < n && s[i]; i++) {
        char c = s[i];
        if (k >= cap - 1) return -1;
        d[k++] = c == ':' ? '\\' : c == '\\' ? '_' : c;
    }
    d[k] = 0;
    return k;
}

/* The record address of a marked location field, or 0. */
static uint32_t vs_loc_marked(const uint8_t *loc)
{
    if (!loc[0x24] || loc[0] != 1) return 0;
    return (uint32_t)loc[1] | (uint32_t)loc[2] << 8 | (uint32_t)loc[3] << 16 | (uint32_t)loc[4] << 24;
}

static void vs_loc_mark(uint8_t *loc, uint32_t record)
{
    int i;
    for (i = 0; i < 36; i++) loc[i] = 0;
    loc[0] = 1;
    loc[1] = (uint8_t)record; loc[2] = (uint8_t)(record >> 8);
    loc[3] = (uint8_t)(record >> 16); loc[4] = (uint8_t)(record >> 24);
}

/* libsync's paths ("/Music/a/b.mp3") as firmware paths ("Music\a\b.mp3"). libsync keeps its
 * state under /Revision on the Classic; here it lives beside the database, so the sync needs
 * no RevisionOS folders. Returns 0 if the path does not fit. */
static int vs_ospath(char *d, const char *s, int cap)
{
    static const char state[] = "/Revision/Data/Extensions/foldersync/libsync.state";
    static const char here[] = "iPod_Control\\iTunes\\MusicFolderSync.state";
    int i = 0, k;
    for (k = 0; state[k] && s[k] == state[k]; k++) {}
    if (!state[k] && !s[k]) s = here;
    while (*s == '/') s++;
    while (*s) {
        if (i >= cap - 1) { d[i] = 0; return 0; }
        d[i++] = *s == '/' ? '\\' : *s;
        s++;
    }
    d[i] = 0;
    return 1;
}

static int vs_ends_ci(const char *s, const char *ext)
{
    int n = 0, e = 0, i;
    while (s[n]) n++;
    while (ext[e]) e++;
    if (n <= e) return 0;
    for (i = 0; i < e; i++) {
        char c = s[n - e + i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != ext[i]) return 0;
    }
    return 1;
}

/* Folder entries the default Video sync leaves out: FLAC, and the folder of
 * the Classic feature not taken over yet (TV episodes). */
static int vs_hidden_file(const char *name)
{
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    (void)name;
    return 0;
#else
    return vs_ends_ci(name, ".flac");
#endif
}
static int vs_hidden_folder(const char *path)
{
    static const char skip[] = "/TV Shows";
    int i;
    for (i = 0; skip[i] && path[i] == skip[i]; i++) {}
    return !skip[i] && !path[i];
}

/* Audio files the iPod cannot play that libsync passes over without a word (it lists only the
 * formats it reads), counted for the sync report. */
static int vs_unplayable_audio(const char *name)
{
    static const char *const ext[] = { ".ogg", ".oga", ".opus", ".wma", ".ape", ".wv", ".dsf", ".dff",
                                       ".aac", ".ac3", ".mka", ".mpc", ".tak", ".tta" };
    unsigned k;
    for (k = 0; k < sizeof ext / sizeof ext[0]; k++)
        if (vs_ends_ci(name, ext[k])) return 1;
    return 0;
}

/* A path in the Music folder ("/Music" or under it), whose listings the report counts. */
static int vs_in_music(const char *path)
{
    static const char m[] = "/Music";
    int i;
    for (i = 0; m[i]; i++)
        if (path[i] != m[i]) return 0;
    return !path[i] || path[i] == '/';
}

/* FAT date and time to seconds since 1970 (foldersync sync_bridge.c fs_dos_mktime). */
static uint32_t vs_dos_time(uint16_t date, uint16_t time)
{
    static const uint16_t cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    uint32_t y = 1980u + (date >> 9), m = (date >> 5) & 15u, d = date & 31u, days;
    if (m < 1u) m = 1u;
    if (m > 12u) m = 12u;
    days = (y - 1970u) * 365u + (y - 1969u) / 4u - (y - 1901u) / 100u + (y - 1601u) / 400u +
           cum[m - 1u] + (d ? d - 1u : 0u);
    if (m > 2u && ((y % 4u == 0u && y % 100u != 0u) || y % 400u == 0u)) days++;
    return days * 86400u + (time >> 11) * 3600u + ((time >> 5) & 63u) * 60u + (time & 31u) * 2u;
}

/* One element of vs_msort: words when it can (the sort arrays are word-aligned). */
static void vs_elcpy(unsigned char *d, const unsigned char *s, size_t n)
{
    if (!(n & 3u) && !(((uintptr_t)d | (uintptr_t)s) & 3u)) {
        uint32_t *dw = (uint32_t *)(void *)d;
        const uint32_t *sw = (const uint32_t *)(const void *)s;
        for (n >>= 2; n; n--) *dw++ = *sw++;
    } else {
        while (n--) *d++ = *s++;
    }
}

/* Bottom-up merge sort of n elements of `size` bytes at b, with t (as large) as the other half
 * of the ping-pong; stable. Returns the buffer holding the result (b or t). About half the
 * comparisons of a heapsort: the sort indexes are the costliest part of writing a database. */
static void *vs_msort(void *base, void *tmp, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    unsigned char *b = base, *t = tmp, *x;
    size_t w, i, j, k, lo, mid, hi;
    for (w = 1; w < n; w *= 2) {
        for (lo = 0; lo < n; lo += 2 * w) {
            mid = lo + w < n ? lo + w : n;
            hi = lo + 2 * w < n ? lo + 2 * w : n;
            if (mid == hi || cmp(b + (mid - 1) * size, b + mid * size) <= 0) {
                vs_elcpy(t + lo * size, b + lo * size, (hi - lo) * size);
                continue;
            }
            for (i = lo, j = mid, k = lo; k < hi; k++) {
                const unsigned char *s = (j >= hi || (i < mid && cmp(b + i * size, b + j * size) <= 0)) ? b + i++ * size : b + j++ * size;
                vs_elcpy(t + k * size, s, size);
            }
        }
        x = b; b = t; t = x;
    }
    return b;
}

#endif
