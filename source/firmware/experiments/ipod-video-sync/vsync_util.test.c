/* SPDX-License-Identifier: GPL-3.0-only */
/* Host tests of the iPod Video sync's pure helpers and its empty database seed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "foldersync/libsync.h"
#include "vsync_report.h"
#include "vsync_screen.h"
#include "vsync_seed.h"
#include "vsync_util.h"

/* libsync's port layer over a small in-memory drive, so a sync can start from the seed. */
#define NF 8
static struct mfile { char path[128]; uint8_t *data; long size, cap; int used; } files[NF];
static struct { int f; long pos; int used; } fds[NF];

static struct mfile *mfind(const char *p)
{
    for (int i = 0; i < NF; i++) if (files[i].used && !strcmp(files[i].path, p)) return &files[i];
    return NULL;
}
static int mput(const char *p, const uint8_t *d, long n)
{
    struct mfile *f = mfind(p);
    for (int i = 0; !f && i < NF; i++) if (!files[i].used) f = &files[i];
    if (!f) return -1;
    free(f->data);
    memset(f, 0, sizeof *f);
    snprintf(f->path, sizeof f->path, "%s", p);
    f->data = malloc(n > 0 ? (size_t)n : 1);
    memcpy(f->data, d, (size_t)n);
    f->size = f->cap = n;
    f->used = 1;
    return 0;
}
static int mopen(const char *p, int w)
{
    struct mfile *f;
    if (w && !mfind(p) && mput(p, (const uint8_t *)"", 0)) return -1;
    if (!(f = mfind(p))) return -1;
    if (w) f->size = 0;
    for (int i = 0; i < NF; i++)
        if (!fds[i].used) { fds[i].f = (int)(f - files); fds[i].pos = 0; fds[i].used = 1; return i; }
    return -1;
}
int ls_open_r(const char *p) { return mopen(p, 0); }
int ls_open_w(const char *p) { return mopen(p, 1); }
long ls_read(int fd, void *b, long n)
{
    struct mfile *f = &files[fds[fd].f];
    if (n > f->size - fds[fd].pos) n = f->size - fds[fd].pos;
    memcpy(b, f->data + fds[fd].pos, (size_t)n);
    fds[fd].pos += n;
    return n;
}
long ls_write(int fd, const void *b, long n)
{
    struct mfile *f = &files[fds[fd].f];
    if (fds[fd].pos + n > f->cap) { f->cap = (fds[fd].pos + n) * 2; f->data = realloc(f->data, (size_t)f->cap); }
    memcpy(f->data + fds[fd].pos, b, (size_t)n);
    fds[fd].pos += n;
    if (fds[fd].pos > f->size) f->size = fds[fd].pos;
    return n;
}
long ls_seek(int fd, long o) { return o <= files[fds[fd].f].size ? (fds[fd].pos = o) : -1; }
long ls_fsize(int fd) { return files[fds[fd].f].size; }
int ls_close(int fd) { fds[fd].used = 0; return 0; }
int ls_remove(const char *p)
{
    struct mfile *f = mfind(p);
    if (!f) return -1;
    free(f->data);
    memset(f, 0, sizeof *f);
    return 0;
}
int ls_rename(const char *a, const char *b)
{
    struct mfile *f = mfind(a);
    if (!f || mfind(b)) return -1;
    snprintf(f->path, sizeof f->path, "%s", b);
    return 0;
}
static int dir_i;
void *ls_opendir(const char *p) { dir_i = 0; return strcmp(p, "/Music") ? NULL : (void *)&dir_i; }
int ls_readdir(void *d, struct ls_dirent *e)
{
    int *i = d;
    for (; *i < NF; (*i)++) {
        struct mfile *f = &files[*i];
        if (f->used && !strncmp(f->path, "/Music/", 7) && !strchr(f->path + 7, '/')) {
            e->name = f->path + 7; e->is_dir = 0; e->size = (uint32_t)f->size; e->mtime = 1181910896u;
            (*i)++;
            return 1;
        }
    }
    return 0;
}
void ls_closedir(void *d) { (void)d; }
void ls_qsort(void *b, size_t n, size_t s, int (*c)(const void *, const void *)) { qsort(b, n, s, c); }
void ls_status(const char *m) { (void)m; }

/* A one-frame MP3 with ID3v2.3 title, artist and album. */
static long tiny_mp3(uint8_t *m)
{
    static const char *const tags[3][2] = { { "TIT2", "Test Song" }, { "TPE1", "Test Artist" }, { "TALB", "Test Album" } };
    long n = 10;
    memcpy(m, "ID3\3\0\0", 6);
    for (int k = 0; k < 3; k++) {
        size_t l = strlen(tags[k][1]) + 1;
        memcpy(m + n, tags[k][0], 4);
        m[n + 4] = 0; m[n + 5] = 0; m[n + 6] = 0; m[n + 7] = (uint8_t)l; m[n + 8] = 0; m[n + 9] = 0;
        m[n + 10] = 0;                                  /* ISO-8859-1 */
        memcpy(m + n + 11, tags[k][1], l - 1);
        n += 10 + (long)l;
    }
    m[6] = 0; m[7] = 0; m[8] = (uint8_t)((n - 10) >> 7); m[9] = (uint8_t)((n - 10) & 127);
    memset(m + n, 0, 417 * 4);
    for (int k = 0; k < 4; k++) { m[n] = 0xff; m[n + 1] = 0xfb; m[n + 2] = 0x90; m[n + 3] = 0x44; n += 417; }
    return n;
}

static void test_locations(void)
{
    const char *itunes = ":iPod_Control:Music:F00:ABCD.mp3";
    const char *upper = ":IPOD_CONTROL:MUSIC:F01:WXYZ.m4a";
    const char *ours = ":Music:Example Band:Example Album:01 Example Track.mp3";
    const char *deep = ":iPod_Control:Music:F00:a very long file name that does not fit.mp3";
    char d[64];
    uint8_t loc[37];

    /* What Apple's 36-byte field holds is left to Apple; the rest gets a record. */
    assert(!vs_loc_needs_record(itunes, (int)strlen(itunes)));
    assert(!vs_loc_needs_record(upper, (int)strlen(upper)));
    assert(vs_loc_needs_record(ours, (int)strlen(ours)));
    assert(vs_loc_needs_record(deep, (int)strlen(deep)));
    assert(vs_loc_needs_record(":iPod", 5));

    /* Apple's own conversion: no leading ':', ':' -> '\', '\' -> '_'. */
    assert(vs_loc_convert(d, sizeof d, ":Music:A:B\\C.mp3", 16) == 15 && !strcmp(d, "Music\\A\\B_C.mp3"));
    assert(vs_loc_convert(d, 8, ":Music:A:B.mp3", 14) == -1);
    assert(vs_loc_convert(d, sizeof d, "Music:x", 7) == 7 && !strcmp(d, "Music\\x"));

    /* Apple passes UTF-16 units; recover the UTF-8 length only when the text agrees. */
    assert(vs_loc_len(":Music:caf\xc3\xa9.mp3", 15) == 16);
    assert(vs_loc_len(":Music:\xf0\x9f\x8e\xb5.mp3", 13) == 15);
    assert(vs_loc_len(":Music:plain.mp3", 16) == 16);
    assert(vs_loc_len(":Music:caf\xc3\xa9.mp3", 12) == 12);

    memset(loc, 0x41, sizeof loc);
    loc[0x24] = 1;
    vs_loc_mark(loc, 0x11db5a00u);
    /* the marker replaces Apple's 36 bytes and keeps its flag after them */
    assert(loc[0] == 1 && loc[5] == 0 && loc[35] == 0 && loc[0x24] == 1);
    assert(vs_loc_marked(loc) == 0x11db5a00u);
    loc[0x24] = 0;
    assert(vs_loc_marked(loc) == 0);
    loc[0x24] = 1;
    loc[0] = 'F';
    assert(vs_loc_marked(loc) == 0);
    printf("PASS locations\n");
}

static void test_paths_and_policy(void)
{
    char d[64];
    assert(vs_ospath(d, "/Music/a/b.mp3", sizeof d) && !strcmp(d, "Music\\a\\b.mp3"));
    assert(vs_ospath(d, "/iPod_Control/iTunes/iTunesDB", sizeof d) && !strcmp(d, "iPod_Control\\iTunes\\iTunesDB"));
    assert(vs_ospath(d, "/Revision/Data/Extensions/foldersync/libsync.state", sizeof d) &&
           !strcmp(d, "iPod_Control\\iTunes\\MusicFolderSync.state"));
    assert(vs_ospath(d, "/Revision/Data/Extensions/foldersync/libsync.stateX", sizeof d) &&
           !strcmp(d, "Revision\\Data\\Extensions\\foldersync\\libsync.stateX"));
    assert(!vs_ospath(d, "/Music/a/b.mp3", 8));

    assert(vs_hidden_file("01 Song.FLAC") && vs_hidden_file("x.flac"));
    assert(!vs_hidden_file("x.mp3") && !vs_hidden_file("flac") && !vs_hidden_file("x.m4a"));
    assert(vs_hidden_folder("/TV Shows") && !vs_hidden_folder("/Playlists"));
    assert(!vs_hidden_folder("/TV Shows/x") && !vs_hidden_folder("/Music") && !vs_hidden_folder("/TV Show"));
    assert(vs_unplayable_audio("a.OGG") && vs_unplayable_audio("b.opus") && vs_unplayable_audio("c.wma"));
    assert(!vs_unplayable_audio("a.mp3") && !vs_unplayable_audio("b.m4a") && !vs_unplayable_audio("cover.jpg") &&
           !vs_unplayable_audio("x.flac") && !vs_unplayable_audio("ogg"));
    assert(vs_in_music("/Music") && vs_in_music("/Music/a/b") && !vs_in_music("/Musical") && !vs_in_music("/TV Shows"));

    /* 2007-06-15 12:34:56 */
    assert(vs_dos_time((uint16_t)((27 << 9) | (6 << 5) | 15), (uint16_t)((12 << 11) | (34 << 5) | 28)) == 1181910896u);
    /* 2008-03-01 00:00:00, after a leap day */
    assert(vs_dos_time((uint16_t)((28 << 9) | (3 << 5) | 1), 0) == 1204329600u);
    printf("PASS paths and policy\n");
}

static void test_version_mark(void)
{
    uint16_t t[256] = { 3, '1', '.', '3' }, other[8] = { 3, '1', '.', '2' }, longer[8] = { 5, '1', '.', '3', '.', '1' };
    const char *want = "1.3 GaryOS";
    vs_mark_version(t, want);
    assert(t[0] == strlen(want));
    for (size_t i = 0; i < strlen(want); i++) assert(t[i + 1] == (uint16_t)want[i]);
    vs_mark_version(t, want);                        /* already marked: left alone */
    assert(t[0] == strlen(want));
    vs_mark_version(other, want);
    assert(other[0] == 3 && other[3] == '2');
    vs_mark_version(longer, want);
    assert(longer[0] == 5 && longer[5] == '1');
    vs_mark_version(NULL, want);
    printf("PASS version mark\n");
}

static void test_seed(void)
{
    static const uint8_t id[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    static const char loc[] = ":Music:01 Test Song.mp3";
    uint8_t db[VSYNC_SEED_MAX + 16], mp3[2048];
    size_t memsz = 4u << 20;
    void *mem = malloc(memsz);
    struct ls_opts o;
    struct ls_result r;
    struct mfile *out;
    char msg[128];
    uint32_t n;
    int v;
    memset(db, 0xee, sizeof db);
    memset(db, 0, VSYNC_SEED_MAX);
    n = vsync_seed_db(db, id);
    assert(n == VSYNC_SEED_LEN);
    for (size_t i = VSYNC_SEED_MAX; i < sizeof db; i++) assert(db[i] == 0xee);   /* stays in its buffer */
    assert(!memcmp(db, "mhbd", 4) && db[16] == VSYNC_DB_VERSION && db[20] == 3);
    assert((uint32_t)(db[8] | db[9] << 8 | db[10] << 16 | db[11] << 24) == n);

    /* libsync takes the seed as the database to update, and what it writes passes its checks */
    assert(mem && !mput("/iPod_Control/iTunes/iTunesDB", db, n));
    assert(!mput("/Music/01 Test Song.mp3", mp3, tiny_mp3(mp3)));
    memset(&o, 0, sizeof o);
    o.root = "";
    o.now = 1181910896u;
    memcpy(o.seed, "UNITTEST", 8);
    v = ls_sync(&o, mem, memsz, &r);
    if (v) fprintf(stderr, "ls_sync: %s\n", r.msg);
    assert(v == 0 && r.added == 1 && r.tracks == 1 && r.wrote == 1 && r.verified == 1);
    assert(mfind("/iPod_Control/iTunes/iTunesDB.old")->size == (long)n);
    out = mfind("/iPod_Control/iTunes/iTunesDB");
    v = ls_verify(out->data, (uint32_t)out->size, NULL, 0, 1, -1, mem, memsz, msg, sizeof msg);
    if (v) fprintf(stderr, "ls_verify: %s\n", msg);
    assert(v == 0);
    {
        uint8_t u16[2 * sizeof loc];
        size_t k = 2 * (sizeof loc - 1), at;
        for (size_t i = 0; i < sizeof loc - 1; i++) { u16[2 * i] = (uint8_t)loc[i]; u16[2 * i + 1] = 0; }
        for (at = 0; at + k <= (size_t)out->size && memcmp(out->data + at, u16, k); at++) {}
        assert(at + k <= (size_t)out->size);                 /* the track's location, in UTF-16 */
    }
    free(mem);
    printf("PASS seed and first sync\n");
}

struct srt { uint32_t key, at; };
static int srt_key(const void *a, const void *b)
{
    uint32_t x = ((const struct srt *)a)->key, y = ((const struct srt *)b)->key;
    return (x > y) - (x < y);
}
static int srt_total(const void *a, const void *b)
{
    int c = srt_key(a, b);
    if (c) return c;
    return (((const struct srt *)a)->at > ((const struct srt *)b)->at) - (((const struct srt *)a)->at < ((const struct srt *)b)->at);
}

static void test_sort(void)
{
    static struct srt a[1000], ref[1000], tmp[1000];
    uint32_t r = 12345;
    for (size_t n = 0; n <= 1000; n = n < 20 ? n + 1 : n * 3 + 7) {
        if (n > 1000) n = 1000;
        for (size_t i = 0; i < n; i++) { r = r * 1103515245u + 12345u; a[i].key = (r >> 16) % 37; a[i].at = (uint32_t)i; }
        memcpy(ref, a, n * sizeof *a);
        qsort(ref, n, sizeof *ref, srt_total);
        /* by key alone: stable, so the same order as the total one */
        struct srt *out = vs_msort(a, tmp, n, sizeof *a, srt_key);
        assert(!memcmp(out, ref, n * sizeof *a));
        if (n == 1000) break;
    }
    printf("PASS merge sort\n");
}

static void test_screen(void)
{
    static uint16_t fb[VS_W * VS_H + 64];
    char n[16];
    size_t black = 0, blue = 0;
    for (size_t i = 0; i < sizeof fb / sizeof fb[0]; i++) fb[i] = 0x1234;
    vs_draw_progress(fb, "Adding songs", 1234, 5678);
    for (size_t i = VS_W * VS_H; i < sizeof fb / sizeof fb[0]; i++) assert(fb[i] == 0x1234);   /* in bounds */
    for (size_t i = 0; i < VS_W * VS_H; i++) { black += fb[i] == VS_BLACK; blue += fb[i] == VS_BLUE; }
    assert(black > 1000);                           /* the title and the line of text */
    assert(blue == (size_t)(1234u * 236u / 5678u) * 12u);   /* the bar: done/total of 236 x 12 */
    vs_num(n, 1234567);
    assert(!strcmp(n, "1,234,567"));
    vs_num(n, 0);
    assert(!strcmp(n, "0"));
    assert(vs_text_width("Updating Library", 3) <= VS_W);
    assert(vs_text_width("Checking for new music", 2) <= VS_W);
    {
        /* every phase is in the font (vs_text leaves a gap where it has no glyph) */
        static const char *const phases[] = { "Updating Library", "Checking for new music", "Adding songs",
                                               "Saving library", "Adding artwork", "folders", "of" };
        for (size_t k = 0; k < sizeof phases / sizeof phases[0]; k++)
            for (const char *c = phases[k]; *c; c++) assert(strchr(vs_chars, *c));
    }
    if (getenv("VSYNC_SCREEN_PPM")) {                /* a look at it: VSYNC_SCREEN_PPM=out.ppm */
        FILE *f = fopen(getenv("VSYNC_SCREEN_PPM"), "wb");
        fprintf(f, "P6 %d %d 255\n", VS_W, VS_H);
        for (size_t i = 0; i < VS_W * VS_H; i++) {
            uint16_t p = fb[i];
            fputc((p >> 11) << 3, f); fputc(((p >> 5) & 63) << 2, f); fputc((p & 31) << 3, f);
        }
        fclose(f);
    }
    printf("PASS progress screen\n");
}

/* Every character of a notice line is in the font, and the line fits the screen. */
static void notice_fits(const char *s)
{
    for (const char *c = s; *c; c++) assert(strchr(vs_chars, *c));
    assert(vs_text_width(s, 1) <= VS_W);
}

static void test_report(void)
{
    static char text[VS_REPORT_MAX];
    char lines[3][VS_NOTICE_LINE];
    struct ls_result r;
    struct art_result art;
    struct vs_report in;
    uint32_t n;

    /* a sync that added songs, left FLAC and Ogg files out and could not read 7 files */
    memset(&r, 0, sizeof r);
    memset(&art, 0, sizeof art);
    memset(&in, 0, sizeof in);
    r.flacs = 1234; r.added = 10; r.updated = 2; r.removed = 1; r.renamed = 3; r.tracks = 1300; r.skipped = 7; r.wrote = 1;
    r.playlists = 2;
    art.albums = 120; art.art = 118; art.made = 6; art.failed = 1; art.none = 1;
    in.outcome = VS_OUT_SYNCED; in.r = &r; in.art = &art; in.art_rc = 0; in.flacs = 12; in.others = 1;
    in.names = VS_REPORT_NAMES;
    for (int k = 0; k < VS_REPORT_NAMES; k++) in.name[k] = "/Music/Artist/Album/01 Song.mp3";
    in.name[4] = "...a/very/long/path.m4a";
    n = vs_report_text(text, sizeof text, &in);
    assert(n == strlen(text) && n < VS_REPORT_MAX);
    for (uint32_t i = 0; i < n; i++) if (text[i] == '\n') assert(i && text[i - 1] == '\r');   /* CRLF lines */
    assert(strstr(text, "Result: library updated.\r\n"));
    assert(strstr(text, "Songs in Music: 1,234\r\n"));
    assert(strstr(text, "Changes: 10 added, 2 updated, 1 removed, 3 moved or renamed\r\n"));
    assert(strstr(text, "Songs in the library: 1,300"));
    assert(strstr(text, "\r\nPlaylists: 2 from the Playlists folder\r\n"));
    assert(strstr(text, "Album art: 118 of 120 albums have a cover (6 new); 1 cover could not be read"));
    assert(strstr(text, "; 1 album has none.\r\n"));
    assert(strstr(text, "- 12 FLAC files. The iPod Video can't play FLAC"));
    assert(strstr(text, "- 1 file in formats the iPod can't play"));
    assert(strstr(text, "- 7 files could not be read"));
    assert(strstr(text, "\r\n    Music/Artist/Album/01 Song.mp3\r\n"));          /* without the leading / */
    assert(strstr(text, "\r\n    ...a/very/long/path.m4a\r\n"));
    assert(strstr(text, "\r\n    and 2 more\r\n"));
    assert(vs_report_notice(&in, lines));
    assert(!strcmp(lines[0], "12 FLAC files not added") && !strcmp(lines[1], "7 files could not be read") &&
           !strcmp(lines[2], "1 unsupported file"));
    for (int k = 0; k < 3; k++) notice_fits(lines[k]);
    {
        /* a small buffer: cut short, still terminated */
        char small[64];
        memset(small, 'x', sizeof small);
        assert(vs_report_text(small, sizeof small, &in) == sizeof small - 1 && small[sizeof small - 1] == 0);
    }

    /* nothing left out: no notice, and the report says so */
    r.skipped = 0; in.flacs = in.others = 0; in.names = 0; r.wrote = 0;
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "Result: the library was already up to date."));
    assert(strstr(text, "- nothing: every song file in Music is in the library."));
    assert(!vs_report_notice(&in, lines) && !lines[0][0]);

    /* a failure: the reason in words, on the screen in short */
    memset(&r, 0, sizeof r);
    snprintf(r.msg, sizeof r.msg, "no .flac files found, keeping 12 tracks");
    in.outcome = VS_OUT_FAILED; in.art_rc = 1; in.flacs = 1;
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "Result: library NOT updated: the Music folder has no songs the iPod can play"));
    assert(strstr(text, "sync \"no .flac files found, keeping 12 tracks\""));
    assert(strstr(text, "- 1 FLAC file. "));
    assert(vs_report_notice(&in, lines));
    assert(!strcmp(lines[0], "Library not updated") && !strcmp(lines[1], "No songs found in Music") &&
           !strcmp(lines[2], "1 FLAC file not added"));
    for (int k = 0; k < 3; k++) notice_fits(lines[k]);
    snprintf(r.msg, sizeof r.msg, "iTunesDB track bad");           /* no short reason: the report has it */
    in.flacs = 0;
    assert(vs_report_notice(&in, lines) && !lines[1][0]);
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "the sync stopped at an error (see Details below)") && strstr(text, "\"iTunesDB track bad\""));
    assert(strstr(text, "- nothing known (the sync did not finish)."));

    /* every short reason is in the font and fits */
    {
        static const char *const msgs[] = { "out of memory", "iTunesDB too large for RAM", "too many files",
            "too many entries in one folder", "path too long", "folders nested too deep", "can't open /Music/x",
            "iTunesDB signature doesn't match this iPod" };
        for (size_t k = 0; k < sizeof msgs / sizeof msgs[0]; k++) {
            snprintf(r.msg, sizeof r.msg, "%s", msgs[k]);
            assert(vs_report_notice(&in, lines) && lines[1][0]);
            notice_fits(lines[1]);
        }
    }
    in.r = NULL; in.outcome = VS_OUT_DATABASE; in.db_code = -3;
    assert(vs_report_notice(&in, lines) && !strcmp(lines[1], "Library database problem"));
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "could not be opened or repaired") && strstr(text, "database code -3"));
    in.outcome = VS_OUT_NO_MEMORY;
    assert(vs_report_notice(&in, lines) && !strcmp(lines[1], "Not enough memory"));
    notice_fits(VS_NOTICE_TITLE);
    notice_fits(VS_NOTICE_HINT);
    assert(vs_text_width(VS_NOTICE_TITLE, 3) <= VS_W && vs_text_width(VS_NOTICE_HINT, 2) <= VS_W);
    if (getenv("VSYNC_REPORT_TXT")) {                /* a look at it: VSYNC_REPORT_TXT=out.txt */
        FILE *f = fopen(getenv("VSYNC_REPORT_TXT"), "wb");
        in = (struct vs_report){ VS_OUT_SYNCED, 0, &r, 0, &art, 12, 1, 2, { "/Music/A/B/01 x.mp3", "/Music/A/B/02 y.m4a" },
                                 VS_MUSIC_REPORTED, 0, NULL };
        memset(&r, 0, sizeof r);
        r.flacs = 1234; r.added = 10; r.tracks = 1300; r.skipped = 2; r.wrote = 1;
        fwrite(text, 1, vs_report_text(text, sizeof text, &in), f);
        fclose(f);
    }

    {
        /* the notice: in bounds, text drawn */
        static uint16_t fb[VS_W * VS_H + 64];
        const char *const l[3] = { "12 FLAC files not added", "", "7 files could not be read" };
        size_t black = 0;
        for (size_t i = 0; i < sizeof fb / sizeof fb[0]; i++) fb[i] = 0x1234;
        vs_draw_notice(fb, VS_NOTICE_TITLE, l, VS_NOTICE_HINT);
        for (size_t i = VS_W * VS_H; i < sizeof fb / sizeof fb[0]; i++) assert(fb[i] == 0x1234);
        for (size_t i = 0; i < VS_W * VS_H; i++) { black += fb[i] == VS_BLACK; assert(fb[i] != 0x1234); }
        assert(black > 1000);
        if (getenv("VSYNC_NOTICE_PPM")) {
            FILE *f = fopen(getenv("VSYNC_NOTICE_PPM"), "wb");
            fprintf(f, "P6 %d %d 255\n", VS_W, VS_H);
            for (size_t i = 0; i < VS_W * VS_H; i++) {
                uint16_t p = fb[i];
                fputc((p >> 11) << 3, f); fputc(((p >> 5) & 63) << 2, f); fputc((p & 31) << 3, f);
            }
            fclose(f);
        }
    }
    printf("PASS sync report and notice\n");
}

static void dump_ppm(const char *env, const uint16_t *fb)
{
    FILE *f;
    if (!getenv(env) || !(f = fopen(getenv(env), "wb"))) return;
    fprintf(f, "P6 %d %d 255\n", VS_W, VS_H);
    for (size_t i = 0; i < VS_W * VS_H; i++) {
        uint16_t p = fb[i];
        fputc((p >> 11) << 3, f); fputc(((p >> 5) & 63) << 2, f); fputc((p & 31) << 3, f);
    }
    fclose(f);
}

/* The photo step's part of the report and the notice (vphoto.c's results). */
static void test_photo_report(void)
{
    static char text[VS_REPORT_MAX];
    char lines[3][VS_NOTICE_LINE];
    struct ls_result r;
    struct art_result art;
    struct vp_result p;
    struct vs_report in;
    uint32_t n;

    memset(&r, 0, sizeof r);
    memset(&art, 0, sizeof art);
    memset(&p, 0, sizeof p);
    memset(&in, 0, sizeof in);
    p.photos = 34; p.added = 26; p.moved = 2; p.removed = 1; p.library = 29; p.ours = 29; p.albums = 8; p.wrote = 1;
    p.postponed = 4; p.held = 1; p.decoded = 26; p.decode_usec = 61234;
    p.skipped[VP_SKIP_HEIC] = 3; p.skipped[VP_SKIP_PNG] = 1; p.skipped[VP_SKIP_DAMAGED] = 1;
    p.names = 3;
    snprintf(p.name[0], VP_NAME, "Trips/IMG_0001.HEIC"); p.reason[0] = VP_SKIP_HEIC;
    snprintf(p.name[1], VP_NAME, "Trips/IMG_0002.HEIC"); p.reason[1] = VP_SKIP_HEIC;
    snprintf(p.name[2], VP_NAME, "Screenshot.png"); p.reason[2] = VP_SKIP_PNG;
    in.music = VS_MUSIC_SAME; in.photo = &p; in.photo_rc = 0; in.art_rc = 1;
    n = vs_report_text(text, sizeof text, &in);
    assert(n == strlen(text) && n < VS_REPORT_MAX);
    for (uint32_t i = 0; i < n; i++) if (text[i] == '\n') assert(i && text[i - 1] == '\r');
    assert(!strncmp(text, "GaryOS sync report\r\n==================\r\n", 40));
    assert(strstr(text, "\r\nMusic\r\n-----\r\nNo changes since the last sync.\r\n"));
    assert(strstr(text, "\r\nPhotos\r\n------\r\nResult: Photo Library updated.\r\n"));
    assert(strstr(text, "Photos (JPEG files) in the Photos folder: 34\r\n"));
    assert(strstr(text, "Changes: 26 added, 0 updated, 2 moved or renamed, 1 removed\r\n"));
    assert(strstr(text, "In the Photo Library: 29 photos in 8 albums\r\n"));
    assert(strstr(text, "Left for later: 4 photos, because Hold was on."));
    assert(strstr(text, "- 3 HEIC photos (iPhone's High Efficiency format).\r\n"));
    assert(strstr(text, "- 1 PNG image (screenshots and the like).\r\n"));
    assert(strstr(text, "- 1 photo could not be read (damaged, or a copy cut short).\r\n  The iPod shows baseline JPEG"));
    assert(strstr(text, "  The first of them:\r\n    Trips/IMG_0001.HEIC (HEIC)\r\n") && strstr(text, "    Screenshot.png (PNG)\r\n"));
    assert(strstr(text, "\r\n    and 2 more\r\n"));
    {
        const char *a = strstr(text, "Export them as JPEG");             /* the advice once */
        assert(a && !strstr(a + 1, "Export them as JPEG"));
    }
    assert(strstr(text, "Details: photos 0, decoded 26 in 61 ms\r\n"));
    assert(vs_report_notice(&in, lines));
    assert(!strcmp(lines[0], "5 photos not added") && !strcmp(lines[1], "4 photos left for later") && !lines[2][0]);
    assert(!strcmp(vs_report_title(&in, lines), "Photo Sync"));
    for (int k = 0; k < 2; k++) notice_fits(lines[k]);

    /* HEIC alone says so; nothing left out and nothing postponed: no notice */
    p.skipped[VP_SKIP_PNG] = p.skipped[VP_SKIP_DAMAGED] = 0; p.postponed = 0;
    assert(vs_report_notice(&in, lines) && !strcmp(lines[0], "3 HEIC photos not added") && !lines[1][0]);
    notice_fits(lines[0]);
    p.skipped[VP_SKIP_HEIC] = 0; p.names = 0;
    assert(!vs_report_notice(&in, lines));
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "- nothing: every photo in Photos is in the Photo Library."));

    /* no Music folder; a photo step that failed */
    in.music = VS_MUSIC_NONE; in.photo_rc = -1;
    snprintf(p.msg, sizeof p.msg, "can't write the thumbnails");
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "\r\nMusic\r\n-----\r\nThere is no Music folder.\r\n"));
    assert(strstr(text, "Result: Photo Library NOT updated: can't write the thumbnails."));
    assert(vs_report_notice(&in, lines) && !strcmp(lines[0], "Photo Library not updated") && !lines[1][0]);
    in.photo_rc = 2;
    assert(vs_report_notice(&in, lines) && !strcmp(lines[1], "Not enough memory"));
    vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "NOT updated: there was not enough free memory."));

    /* music and photos together: music's lines first, the title for both */
    memset(&p, 0, sizeof p);
    p.photos = 3; p.added = 2; p.library = 2; p.ours = 2; p.albums = 1; p.wrote = 1; p.skipped[VP_SKIP_HEIC] = 1;
    r.flacs = 40; r.added = 5; r.tracks = 40; r.wrote = 1;
    in.music = VS_MUSIC_REPORTED; in.photo_rc = 0; in.outcome = VS_OUT_SYNCED; in.r = &r; in.art = &art; in.flacs = 12;
    n = vs_report_text(text, sizeof text, &in);
    assert(strstr(text, "Result: library updated.\r\n") && strstr(text, "Result: Photo Library updated.\r\n"));
    assert(strstr(text, "- 12 FLAC files.") && strstr(text, "- 1 HEIC photo (iPhone"));
    assert(vs_report_notice(&in, lines));
    assert(!strcmp(lines[0], "12 FLAC files not added") && !strcmp(lines[1], "1 HEIC photo not added"));
    assert(!strcmp(vs_report_title(&in, lines), "GaryOS Sync"));
    notice_fits("GaryOS Sync");
    notice_fits("Photo Sync");
    assert(vs_text_width("GaryOS Sync", 3) <= VS_W && vs_text_width("Photo Sync", 3) <= VS_W);
    in.photo = NULL;                                 /* without photos: the music report as it always was */
    vs_report_text(text, sizeof text, &in);
    assert(!strncmp(text, "GaryOS music sync report\r\n", 26) && !strstr(text, "Photos"));
    in.photo = &p;

    /* the longest report: every music and photo line, with long names, fits */
    r.skipped = 900; r.playlists = 64; snprintf(r.msg, sizeof r.msg, "%95s", "x");
    in.others = 7; in.names = VS_REPORT_NAMES;
    for (int k = 0; k < VS_REPORT_NAMES; k++) in.name[k] = "/Music/A very long artist name/A very long album name/01 A very long title.mp3";
    art.albums = 9999; art.failed = 9; art.none = 9; in.art_rc = 0; snprintf(art.msg, sizeof art.msg, "%63s", "y");
    for (int k = 0; k < VP_SKIP_N; k++) p.skipped[k] = 9999;
    p.names = VP_NAMES; p.postponed = 9999; snprintf(p.msg, sizeof p.msg, "%63s", "z");
    for (int k = 0; k < VP_NAMES; k++) memset(p.name[k], 'n', VP_NAME - 1), p.name[k][VP_NAME - 1] = 0;
    n = vs_report_text(text, sizeof text, &in);
    assert(n == strlen(text) && n + 1 < VS_REPORT_MAX && strstr(text, "Details: photos 0"));

    {
        /* the photo progress screen: in bounds, its texts in the font */
        static uint16_t fb[VS_W * VS_H + 64];
        static const char *const texts[] = { "Adding Photos", "Slide Hold to finish later", "Less than a minute left",
                                               "About 12 minutes left", "About 1 minute left", "Photo Library not updated",
                                               "photos left for later", "HEIC photos not added" };
        for (size_t k = 0; k < sizeof texts / sizeof texts[0]; k++) {
            for (const char *c = texts[k]; *c; c++) assert(strchr(vs_chars, *c));
            assert(vs_text_width(texts[k], k ? 2 : 3) <= VS_W);
        }
        for (size_t i = 0; i < sizeof fb / sizeof fb[0]; i++) fb[i] = 0x1234;
        vs_draw_photos(fb, 12, 340, 25 * 60);
        for (size_t i = VS_W * VS_H; i < sizeof fb / sizeof fb[0]; i++) assert(fb[i] == 0x1234);
        for (size_t i = 0; i < VS_W * VS_H; i++) assert(fb[i] != 0x1234);
        dump_ppm("VSYNC_PHOTOS_PPM", fb);
        vs_draw_photos(fb, 0, 3, 0);                 /* no estimate yet: no line for it */
        {
            const char *const l[3] = { "12 HEIC photos not added", "4 photos left for later", "" };
            vs_draw_notice(fb, "Photo Sync", l, VS_NOTICE_HINT);
            dump_ppm("VSYNC_PHOTO_NOTICE_PPM", fb);
        }
    }
    printf("PASS photo report, notice and progress\n");
}

int main(void)
{
    test_locations();
    test_paths_and_policy();
    test_version_mark();
    test_sort();
    test_screen();
    test_report();
    test_photo_report();
    test_seed();
    return 0;
}
