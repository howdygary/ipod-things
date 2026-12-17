/* SPDX-License-Identifier: GPL-3.0-only
 * File ABI and lazy, cached UI-context loading follow TheFauxDreamer/iPod5.5Firm,
 * album_art.c at 43eda56bcef7375c53462e2df54da61a6a9a5a16 (GPL-2.0-or-later).
 */

/* Apple's About version formatter: a length-prefixed UTF-16 string, at most 255 units. */
extern void version_format(unsigned short *text);
extern void *fw_alloc(unsigned size);
extern void fw_free(void *memory);
extern int file_open(void *path, void *handle, int zero, unsigned mode);
extern int file_read(void *handle, unsigned *length, void *buffer);
extern int file_close(void *handle);

typedef struct {
    unsigned path[0x108 / 4];
    unsigned handle[0x30 / 4];
    char text[28];
} FileMarker;

_Static_assert(sizeof(FileMarker) == 340, "Unexpected firmware record layout");

/* Explicit PROGBITS, not BSS: a cold image supplies the initial zero word. */
static const char *volatile cached_text __attribute__((section(".marker_state"))) = 0;

static void load_text(void)
{
    static const char name[] = "Revision\\hello.txt";
    FileMarker *file;
    unsigned length = 27;
    int status, close_status;

    /* A nested call sees a stable status instead of starting another operation. */
    cached_text = "RevisionOS: loading";
    file = fw_alloc(sizeof(*file));
    if (!file) {
        cached_text = "RevisionOS: alloc error";
        return;
    }
    for (unsigned i = 0; i < sizeof(*file) / sizeof(unsigned); ++i)
        ((volatile unsigned *)file)[i] = 0;
    for (unsigned i = 0; i < sizeof(name); ++i)
        ((char *)file->path + 4)[i] = name[i];

    status = file_open(file->path, file->handle, 0, 0x64617461u);
    if (status != 0) {
        /* The read-open adapter maps a negative backend open to fnfErr (-43). */
        cached_text = status == -43 ? "1.3 RevisionOS" : "RevisionOS: open error";
        goto release;
    }
    status = file_read(file->handle, &length, file->text);
    close_status = file_close(file->handle);
    if (close_status != 0) {
        cached_text = "RevisionOS: close error";
        goto release;
    }
    if ((status != 0 && status != -39) || length > 27) {
        cached_text = "RevisionOS: read error";
        goto release;
    }
    if (length > 26) {
        cached_text = "RevisionOS: text size";
        goto release;
    }
    while (length && (file->text[length - 1] == '\r' || file->text[length - 1] == '\n'))
        --length;
    if (length == 0 || length > 24) {
        cached_text = "RevisionOS: text size";
        goto release;
    }
    for (unsigned i = 0; i < length; ++i) {
        if ((unsigned char)file->text[i] < 0x20 || (unsigned char)file->text[i] > 0x7e) {
            cached_text = "RevisionOS: text error";
            goto release;
        }
    }
    file->text[length] = '\0';
    cached_text = file->text; /* Retain this one 340-byte allocation until reboot. */
    return;

release:
    fw_free(file);
}

void video_version_hook(unsigned short *text)
{
    const char *source;
    unsigned length = 0;

    version_format(text);
    if (text[0] != 3 || text[1] != '1' || text[2] != '.' || text[3] != '3')
        return;
    if (!cached_text)
        load_text();
    source = cached_text;
    while (length < 32 && source[length]) {
        text[length + 1] = (unsigned char)source[length];
        ++length;
    }
    text[0] = (unsigned short)length;
}
