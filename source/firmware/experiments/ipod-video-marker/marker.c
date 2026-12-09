/* SPDX-License-Identifier: GPL-3.0-only
 * Label ABI and vtable-hook approach adapted from TheFauxDreamer/iPod5.5Firm,
 * commit 43eda56bcef7375c53462e2df54da61a6a9a5a16 (GPL-2.0-or-later).
 */

extern void label_draw(void *view, const char *text, void *options);

void video_marker_draw(void *view, const char *text, void *options)
{
    /* About View 24540, element 11; do not mistake a song called "1.3" for it. */
    if (view && text &&
        *(const unsigned short *)((const unsigned char *)view + 0x1c) == 0x63f8 &&
        text[0] == '1' && text[1] == '.' && text[2] == '3' && text[3] == '\0') {
        text = "1.3 RevisionOS";
    }
    label_draw(view, text, options);
}
