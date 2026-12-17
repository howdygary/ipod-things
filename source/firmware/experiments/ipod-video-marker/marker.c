/* SPDX-License-Identifier: GPL-3.0-only
 * Guarded call-site recipe pattern adapted from TheFauxDreamer/iPod5.5Firm,
 * commit 43eda56bcef7375c53462e2df54da61a6a9a5a16 (GPL-2.0-or-later).
 */

/* Apple's About version formatter: a length-prefixed UTF-16 string, at most 255 units. */
extern void version_format(unsigned short *text);

void video_version_hook(unsigned short *text)
{
    static const char marker[] = "1.3 RevisionOS";

    version_format(text);
    if (text[0] == 3 && text[1] == '1' && text[2] == '.' && text[3] == '3') {
        for (unsigned i = 0; i < sizeof(marker) - 1; ++i)
            text[i + 1] = (unsigned char)marker[i];
        text[0] = sizeof(marker) - 1;
    }
}
