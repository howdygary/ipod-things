/* SPDX-License-Identifier: GPL-3.0-only */
/* What a music sync did, written for people: the text of "GaryOS Sync Report.txt" at the top of
 * the iPod's drive, and the notice the iPod shows when songs were left out or the library could
 * not be updated; with a Photos section when the photo step (vphoto.c) found changes or a problem.
 * Pure (host-tested in vsync_util.test.c); vsync.c writes and shows them. */
#ifndef VSYNC_REPORT_H
#define VSYNC_REPORT_H
#include <stdint.h>

#include "foldersync/libsync.h"
#include "vart.h"
#include "vphoto.h"
#include "vsync_screen.h"

#define VS_REPORT_FILE  "/GaryOS Sync Report.txt"
#define VS_REPORT_MAX   8192u     /* the text's room, its end included */
#define VS_REPORT_NAMES 5         /* unreadable files named in the report */
#define VS_REPORT_NAME  100       /* bytes kept of each one's path */
#define VS_NOTICE_LINE  32

enum { VS_OUT_SYNCED, VS_OUT_FAILED, VS_OUT_NO_MEMORY, VS_OUT_DATABASE };
/* What the report says of music when it has a Photos section: the music sync's result, nothing
 * changed since the last report, or no Music folder. */
enum { VS_MUSIC_REPORTED, VS_MUSIC_SAME, VS_MUSIC_NONE };

struct vs_report {
    int outcome;                       /* VS_OUT_* */
    int db_code;                       /* vs_database()'s code, for VS_OUT_DATABASE */
    const struct ls_result *r;         /* the music sync's counts and message (zero if it never ran) */
    int art_rc;                        /* 0 ran, 1 not run, 2 no memory, -1 failed */
    const struct art_result *art;
    uint32_t flacs, others;            /* audio files in Music the iPod cannot play, left out */
    int names;                         /* the first of r->skipped, by path */
    const char *name[VS_REPORT_NAMES];
    int music;                         /* VS_MUSIC_*, when photo is set */
    int photo_rc;                      /* 0 ran, 2 no memory, -1 failed */
    const struct vp_result *photo;     /* NULL: no Photos section (the music report as it always was) */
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

/* The music sync's part of the report. */
static void vr_music(struct vr_text *tt, const struct vs_report *in)
{
    static const struct ls_result none;
    struct vr_text t = *tt;
    const struct ls_result *r = in->r ? in->r : &none;
    const struct art_result *a = in->art;
    const char *line;
    int k, any = 0;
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
        vr_line(&t, r->skipped == 1 ? " could not be read or is unsupported:" : " could not be read or are unsupported:");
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
    *tt = t;
}

/* "- 3 HEIC photos." and the advice, for one reason a photo was left out */
static void vr_photo_left(struct vr_text *t, int n, const char *one, const char *many, const char *why)
{
    if (!n) return;
    vr_add(t, "- ");
    vr_count(t, n, one, many);
    vr_line(t, why);
}

/* The photo step's part of the report. */
static void vr_photos(struct vr_text *t, const struct vs_report *in)
{
    static const char *const why[VP_SKIP_N] = { "HEIC", "PNG", "progressive JPEG", "other format", "too large",
                                                 "could not be read", "over the limit" };
    const struct vp_result *p = in->photo;
    int k, any = 0, left = 0;
    for (k = 0; k < VP_SKIP_N; k++) left += p->skipped[k];
    vr_line(t, "Photos");
    vr_line(t, "------");
    if (in->photo_rc == 0) {
        vr_line(t, p->wrote ? "Result: Photo Library updated." : "Result: the Photo Library was already up to date.");
        vr_add(t, "Photos (JPEG files) in the Photos folder: ");
        vr_num(t, p->photos);
        vr_line(t, "");
        vr_add(t, "Changes: ");
        vr_num(t, p->added); vr_add(t, " added, ");
        vr_num(t, p->updated); vr_add(t, " updated, ");
        vr_num(t, p->moved); vr_add(t, " moved or renamed, ");
        vr_num(t, p->removed); vr_line(t, " removed");
        vr_add(t, "In the Photo Library: ");
        vr_count(t, p->library, "photo", "photos");
        vr_add(t, " in ");
        vr_count(t, p->albums, "album", "albums");
        vr_line(t, p->foreign ? " (with the photos iTunes put on the iPod)" : "");
        if (p->postponed) {
            vr_add(t, "Left for later: ");
            vr_count(t, p->postponed, "photo", "photos");
            vr_line(t, ", because Hold was on. They are added at the next sync");
            vr_line(t, "with Hold off (eject the iPod, or restart it).");
        }
    } else {
        vr_add(t, "Result: Photo Library NOT updated: ");
        vr_add(t, in->photo_rc == 2 ? "there was not enough free memory" : p->msg[0] ? p->msg : "an error");
        vr_line(t, ".");
        vr_line(t, "The photos already on the iPod were kept as they were. The sync tries again");
        vr_line(t, "each time the iPod leaves disk mode.");
    }
    vr_line(t, "");
    vr_line(t, "Not added to the Photo Library:");
    if (left) any = 1;
    vr_photo_left(t, p->skipped[VP_SKIP_HEIC], "HEIC photo", "HEIC photos", " (iPhone's High Efficiency format).");
    vr_photo_left(t, p->skipped[VP_SKIP_PNG], "PNG image", "PNG images", " (screenshots and the like).");
    vr_photo_left(t, p->skipped[VP_SKIP_PROGRESSIVE], "progressive JPEG", "progressive JPEGs",
                  ": the iPod reads baseline JPEG only.");
    vr_photo_left(t, p->skipped[VP_SKIP_OTHER], "image", "images",
                  " in a format the iPod can't show (GIF, TIFF, RAW, CMYK JPEG and the like).");
    vr_photo_left(t, p->skipped[VP_SKIP_LARGE], "photo", "photos", " too large for the iPod's memory (over 12 MB).");
    vr_photo_left(t, p->skipped[VP_SKIP_DAMAGED], "photo", "photos", " could not be read (damaged, or a copy cut short).");
    vr_photo_left(t, p->skipped[VP_SKIP_LIMIT], "photo", "photos", " over the limit of 10,000 photos.");
    if (p->skipped[VP_SKIP_HEIC] || p->skipped[VP_SKIP_PNG] || p->skipped[VP_SKIP_PROGRESSIVE] || p->skipped[VP_SKIP_OTHER] ||
        p->skipped[VP_SKIP_LARGE]) {
        vr_line(t, "  The iPod shows baseline JPEG photos only. Export them as JPEG (Photos: File >");
        vr_line(t, "  Export; Finder: Quick Actions > Convert Image), or run copy-photos.mjs from the");
        vr_line(t, "  ipod-things repository, which converts and shrinks photos for the iPod.");
    }
    if (p->names) vr_line(t, left > p->names ? "  The first of them:" : "  They are:");
    for (k = 0; k < p->names && k < VP_NAMES; k++) {
        vr_add(t, "    ");
        vr_add(t, p->name[k]);
        vr_add(t, " (");
        vr_add(t, p->reason[k] < VP_SKIP_N ? why[p->reason[k]] : "?");
        vr_line(t, ")");
    }
    if (left > k) {
        vr_add(t, "    and ");
        vr_num(t, left - k);
        vr_line(t, " more");
    }
    if (!any) vr_line(t, in->photo_rc == 0 ? "- nothing: every photo in Photos is in the Photo Library."
                                           : "- nothing known (the sync did not finish).");
    vr_line(t, "");
    vr_add(t, "Details: photos ");
    vr_num(t, in->photo_rc);
    if (p->msg[0]) { vr_add(t, " \""); vr_add(t, p->msg); vr_add(t, "\""); }
    vr_add(t, ", decoded ");
    vr_num(t, (int)p->decoded);
    vr_add(t, " in ");
    vr_num(t, (int)(p->decode_usec / 1000u));
    vr_line(t, " ms");
}

/* The report, CRLF lines, NUL-terminated within cap; returns its length. */
static uint32_t vs_report_text(char *buf, uint32_t cap, const struct vs_report *in)
{
    struct vr_text t = { buf, 0, cap };
    buf[0] = 0;
    if (!in->photo) {
        vr_line(&t, "GaryOS music sync report");
        vr_line(&t, "========================");
        vr_line(&t, "The iPod writes this file after a music sync that found changes or a problem.");
        vr_line(&t, "It is replaced each time, and deleting it is fine.");
        vr_line(&t, "");
        vr_music(&t, in);
        return t.n;
    }
    vr_line(&t, "GaryOS sync report");
    vr_line(&t, "==================");
    vr_line(&t, "The iPod writes this file after a sync that found changes or a problem.");
    vr_line(&t, "It is replaced each time, and deleting it is fine.");
    vr_line(&t, "");
    vr_line(&t, "Music");
    vr_line(&t, "-----");
    if (in->music == VS_MUSIC_REPORTED) vr_music(&t, in);
    else vr_line(&t, in->music == VS_MUSIC_NONE ? "There is no Music folder." : "No changes since the last sync.");
    vr_line(&t, "");
    vr_photos(&t, in);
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

/* The photo step's lines of the notice, after k lines of music; the new k. */
static int vr_photo_notice(const struct vs_report *in, char lines[3][VS_NOTICE_LINE], int k)
{
    const struct vp_result *p = in->photo;
    int left = 0, i;
    if (!p) return k;
    if (in->photo_rc != 0) {
        if (k < 3) vr_copy(lines[k++], "Photo Library not updated");
        if (k < 3 && in->photo_rc == 2) vr_copy(lines[k++], "Not enough memory");
        return k;
    }
    for (i = 0; i < VP_SKIP_N; i++) left += p->skipped[i];
    if (k < 3 && left == p->skipped[VP_SKIP_HEIC] && left)
        vr_notice_count(lines[k++], (uint32_t)left, "HEIC photo not added", "HEIC photos not added");
    else if (k < 3 && left)
        vr_notice_count(lines[k++], (uint32_t)left, "photo not added", "photos not added");
    if (k < 3 && p->postponed) vr_notice_count(lines[k++], (uint32_t)p->postponed, "photo left for later", "photos left for later");
    return k;
}

/* The notice's lines after a run (empty when unused); 0 when there is nothing to show. */
static int vs_report_notice(const struct vs_report *in, char lines[3][VS_NOTICE_LINE])
{
    const char *line;
    int k = 0, skipped = in->r ? in->r->skipped : 0;
    lines[0][0] = lines[1][0] = lines[2][0] = 0;
    if (in->photo && in->music != VS_MUSIC_REPORTED) return vr_photo_notice(in, lines, 0) > 0;
    if (in->outcome != VS_OUT_SYNCED) {
        vr_copy(lines[k++], "Library not updated");
        vr_reason(in, &line);
        if (line) vr_copy(lines[k++], line);
        if (in->flacs) vr_notice_count(lines[k++], in->flacs, "FLAC file not added", "FLAC files not added");
        vr_photo_notice(in, lines, k);
        return 1;
    }
    if (in->flacs) vr_notice_count(lines[k++], in->flacs, "FLAC file not added", "FLAC files not added");
    if (skipped) vr_notice_count(lines[k++], (uint32_t)skipped, "file could not be read", "files could not be read");
    if (in->others) vr_notice_count(lines[k++], in->others, "unsupported file", "unsupported files");
    return vr_photo_notice(in, lines, k) > 0;
}

/* The notice's title: what its lines are about. */
static const char *vs_report_title(const struct vs_report *in, char lines[3][VS_NOTICE_LINE])
{
    int music = 0, photo = 0, k;
    if (!in->photo) return "Music Sync";
    for (k = 0; k < 3; k++) {
        if (!lines[k][0]) continue;
        if (vr_has(lines[k], "hoto")) photo = 1;
        else music = 1;
    }
    return music && photo ? "GaryOS Sync" : photo ? "Photo Sync" : "Music Sync";
}

#define VS_NOTICE_TITLE "Music Sync"
#define VS_NOTICE_HINT  "See GaryOS Sync Report"
#endif
