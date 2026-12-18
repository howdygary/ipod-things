/* SPDX-License-Identifier: GPL-3.0-only */
/* What a music sync did, written for people: the text of "GaryOS Sync Report.txt" at the top of
 * the iPod's drive, and the notice the iPod shows when songs were left out or the library could
 * not be updated. Pure (host-tested in vsync_util.test.c); vsync.c writes and shows them. */
#ifndef VSYNC_REPORT_H
#define VSYNC_REPORT_H
#include <stdint.h>

#include "foldersync/libsync.h"
#include "vart.h"
#include "vsync_screen.h"

#define VS_REPORT_FILE  "/GaryOS Sync Report.txt"
#define VS_REPORT_MAX   4096u     /* the text's room, its end included */
#define VS_REPORT_NAMES 5         /* unreadable files named in the report */
#define VS_REPORT_NAME  100       /* bytes kept of each one's path */
#define VS_NOTICE_LINE  32

enum { VS_OUT_SYNCED, VS_OUT_FAILED, VS_OUT_NO_MEMORY, VS_OUT_DATABASE };

struct vs_report {
    int outcome;                       /* VS_OUT_* */
    int db_code;                       /* vs_database()'s code, for VS_OUT_DATABASE */
    const struct ls_result *r;         /* the music sync's counts and message (zero if it never ran) */
    int art_rc;                        /* 0 ran, 1 not run, 2 no memory, -1 failed */
    const struct art_result *art;
    uint32_t flacs, others;            /* audio files in Music the iPod cannot play, left out */
    int names;                         /* the first of r->skipped, by path */
    const char *name[VS_REPORT_NAMES];
};

struct vr_text { char *b; uint32_t n, cap; };

static void vr_add(struct vr_text *t, const char *s)
{
    for (; *s && t->n + 1 < t->cap; s++) t->b[t->n++] = *s;
    t->b[t->n] = 0;
}

static void vr_num(struct vr_text *t, int v)
{
    char d[16];
    if (v < 0) { vr_add(t, "-"); v = -v; }
    vs_num(d, (uint32_t)v);
    vr_add(t, d);
}

static void vr_line(struct vr_text *t, const char *s)
{
    vr_add(t, s);
    vr_add(t, "\r\n");
}

/* "1 song" or "2 songs" */
static void vr_count(struct vr_text *t, int n, const char *one, const char *many)
{
    vr_num(t, n);
    vr_add(t, " ");
    vr_add(t, n == 1 ? one : many);
}

static int vr_starts(const char *s, const char *p)
{
    while (*p) if (*s++ != *p++) return 0;
    return 1;
}

static int vr_has(const char *s, const char *w)
{
    for (; *s; s++) if (vr_starts(s, w)) return 1;
    return 0;
}

/* Why the library was not updated: a sentence for the report, and a short line for the screen
 * (NULL when the report's details say it better). */
static const char *vr_reason(const struct vs_report *in, const char **line)
{
    const char *m = in->r ? in->r->msg : "";
    *line = NULL;
    if (in->outcome == VS_OUT_DATABASE) {
        *line = "Library database problem";
        return "the library database (iPod_Control/iTunes/iTunesDB) could not be opened or repaired";
    }
    if (in->outcome == VS_OUT_NO_MEMORY || vr_starts(m, "out of memory") || vr_has(m, "too large for RAM")) {
        *line = "Not enough memory";
        return "there was not enough free memory for the sync";
    }
    if (vr_starts(m, "no .flac files found")) {
        *line = "No songs found in Music";
        return "the Music folder has no songs the iPod can play, so the songs synced from it before were "
               "kept (a Music folder that suddenly looks empty is more likely a read problem than a wish "
               "to remove every song)";
    }
    if (vr_starts(m, "too many files")) {
        *line = "Too many files in Music";
        return "the Music folder holds more files than the sync can list (32,768)";
    }
    if (vr_starts(m, "too many entries in one folder")) {
        *line = "Too many files in a folder";
        return "a folder in Music holds more files than the sync can list";
    }
    if (vr_starts(m, "path too long")) {
        *line = "A file path is too long";
        return "a file's path in Music is too long (shorten its folder or file names)";
    }
    if (vr_starts(m, "folders nested too deep")) {
        *line = "Folders nested too deep";
        return "the folders in Music are nested too deep";
    }
    if (vr_starts(m, "can't open /Music")) {
        *line = "A folder could not be read";
        return "a folder in Music could not be read";
    }
    if (vr_has(m, "signature doesn't match")) {
        *line = "Library from another iPod";
        return "the library database was made for another iPod";
    }
    return "the sync stopped at an error (see Details below)";
}

/* The report, CRLF lines, NUL-terminated within cap; returns its length. */
static uint32_t vs_report_text(char *buf, uint32_t cap, const struct vs_report *in)
{
    static const struct ls_result none;
    struct vr_text t = { buf, 0, cap };
    const struct ls_result *r = in->r ? in->r : &none;
    const struct art_result *a = in->art;
    const char *line;
    int k, any = 0;
    buf[0] = 0;
    vr_line(&t, "GaryOS music sync report");
    vr_line(&t, "========================");
    vr_line(&t, "The iPod writes this file after a music sync that found changes or a problem.");
    vr_line(&t, "It is replaced each time, and deleting it is fine.");
    vr_line(&t, "");
    if (in->outcome == VS_OUT_SYNCED) {
        vr_line(&t, r->wrote ? "Result: library updated." : "Result: the library was already up to date.");
        vr_line(&t, "");
        vr_add(&t, "Songs in Music: ");
        vr_num(&t, r->flacs);
        vr_line(&t, "");
        vr_add(&t, "Changes: ");
        vr_num(&t, r->added); vr_add(&t, " added, ");
        vr_num(&t, r->updated); vr_add(&t, " updated, ");
        vr_num(&t, r->removed); vr_add(&t, " removed, ");
        vr_num(&t, r->renamed); vr_line(&t, " moved or renamed");
        vr_add(&t, "Songs in the library: ");
        vr_num(&t, r->tracks);
        vr_line(&t, " (with any songs iTunes put on the iPod)");
        if (r->playlists) {
            vr_add(&t, "Playlists: ");
            vr_num(&t, r->playlists);
            vr_line(&t, " from the Playlists folder");
        }
        if (in->art_rc == 0 && a && a->albums) {
            vr_add(&t, "Album art: ");
            vr_num(&t, a->art); vr_add(&t, " of "); vr_count(&t, a->albums, "album has", "albums have");
            vr_add(&t, " a cover (");
            vr_num(&t, a->made); vr_add(&t, " new)");
            if (a->failed) { vr_add(&t, "; "); vr_count(&t, a->failed, "cover", "covers");
                             vr_add(&t, " could not be read (save as a baseline JPEG)"); }
            if (a->none) { vr_add(&t, "; "); vr_count(&t, a->none, "album has", "albums have"); vr_add(&t, " none"); }
            vr_line(&t, ".");
        } else if (in->art_rc == 2) {
            vr_line(&t, "Album art: not updated (not enough memory).");
        } else if (in->art_rc < 0) {
            vr_add(&t, "Album art: not updated (");
            vr_add(&t, a && a->msg[0] ? a->msg : "error");
            vr_line(&t, ").");
        }
    } else {
        vr_add(&t, "Result: library NOT updated: ");
        vr_add(&t, vr_reason(in, &line));
        vr_line(&t, ".");
        vr_line(&t, "The songs already on the iPod were kept as they were. The sync tries again");
        vr_line(&t, "each time the iPod leaves disk mode.");
    }
    vr_line(&t, "");
    vr_line(&t, "Not added to the library:");
    if (in->flacs) {
        any = 1;
        vr_add(&t, "- ");
        vr_count(&t, (int)in->flacs, "FLAC file", "FLAC files");
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
        vr_line(&t, " could not be indexed by the native FLAC player.");
#else
        vr_line(&t, ". The iPod Video can't play FLAC: convert them to Apple Lossless");
        vr_line(&t, "  (ALAC, 16-bit) .m4a files and copy those into Music instead. copy-music.mjs");
        vr_line(&t, "  in the ipod-things repository does this.");
#endif
    }
    if (in->others) {
        any = 1;
        vr_add(&t, "- ");
        vr_count(&t, (int)in->others, "file", "files");
        vr_line(&t, " in formats the iPod can't play (such as Ogg, Opus, WMA or APE).");
    }
    if (r->skipped) {
        any = 1;
        vr_add(&t, "- ");
        vr_count(&t, r->skipped, "file", "files");
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
        vr_line(&t, " could not be read or is unsupported:");
        vr_line(&t, "  Native FLAC needs stereo 16-bit 44100 Hz, a known decoded length <=2 GiB,");
        vr_line(&t, "  blocks <=4608 samples, frames <=32 KiB and metadata <=16 MiB.");
        vr_line(&t, "  FLAC paths are limited to 235 UTF-8 bytes including /Music/ (drive prefix reserved).");
#else
        vr_line(&t, " could not be read (damaged, or not what the name says):");
#endif
        for (k = 0; k < in->names && k < VS_REPORT_NAMES; k++) {
            vr_add(&t, "    ");
            vr_line(&t, in->name[k][0] == '/' ? in->name[k] + 1 : in->name[k]);
        }
        if (r->skipped > k) {
            vr_add(&t, "    and ");
            vr_num(&t, r->skipped - k);
            vr_line(&t, " more");
        }
    }
    if (!any) vr_line(&t, in->outcome == VS_OUT_SYNCED ? "- nothing: every song file in Music is in the library."
                                                       : "- nothing known (the sync did not finish).");
    vr_line(&t, "");
    vr_add(&t, "Details: outcome ");
    vr_num(&t, in->outcome);
    if (in->outcome == VS_OUT_DATABASE) { vr_add(&t, ", database code "); vr_num(&t, in->db_code); }
    if (r->msg[0]) { vr_add(&t, ", sync \""); vr_add(&t, r->msg); vr_add(&t, "\""); }
    if (in->art_rc != 1) { vr_add(&t, ", art "); vr_num(&t, in->art_rc); }
    if (a && a->msg[0]) { vr_add(&t, " \""); vr_add(&t, a->msg); vr_add(&t, "\""); }
    vr_line(&t, "");
    return t.n;
}

static void vr_copy(char *d, const char *s)
{
    int i;
    for (i = 0; s[i] && i < VS_NOTICE_LINE - 1; i++) d[i] = s[i];
    d[i] = 0;
}

/* "1 FLAC file not added" or "12 FLAC files not added" */
static void vr_notice_count(char *d, uint32_t n, const char *one, const char *many)
{
    char b[VS_NOTICE_LINE + 16];
    struct vr_text t = { b, 0, sizeof b };
    b[0] = 0;
    vr_count(&t, (int)n, one, many);
    vr_copy(d, b);
}

/* The notice's lines after a run (empty when unused); 0 when there is nothing to show. */
static int vs_report_notice(const struct vs_report *in, char lines[3][VS_NOTICE_LINE])
{
    const char *line;
    int k = 0, skipped = in->r ? in->r->skipped : 0;
    lines[0][0] = lines[1][0] = lines[2][0] = 0;
    if (in->outcome != VS_OUT_SYNCED) {
        vr_copy(lines[k++], "Library not updated");
        vr_reason(in, &line);
        if (line) vr_copy(lines[k++], line);
        if (in->flacs) vr_notice_count(lines[k++], in->flacs, "FLAC file not added", "FLAC files not added");
        return 1;
    }
    if (in->flacs) vr_notice_count(lines[k++], in->flacs, "FLAC file not added", "FLAC files not added");
    if (skipped) vr_notice_count(lines[k++], (uint32_t)skipped, "file could not be read", "files could not be read");
    if (in->others) vr_notice_count(lines[k++], in->others, "unsupported file", "unsupported files");
    return k > 0;
}

#define VS_NOTICE_TITLE "Music Sync"
#define VS_NOTICE_HINT  "See GaryOS Sync Report"
#endif
