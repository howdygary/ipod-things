/* SPDX-License-Identifier: GPL-3.0-only */
/* Album art for the iPod Video music folder sync (vart.c): covers from album folders and from the
 * songs' own tags, written as Apple's ArtworkDB and .ithmb thumbnails. */
#ifndef VART_H
#define VART_H
#include <stddef.h>
#include <stdint.h>

#include "../../extensions/foldersync/libsync.h"

/* Paths as libsync's port layer takes them (after the root). The sync's own thumbnails go in
 * F1028_50.ithmb and F1029_50.ithmb: iTunes numbers its files from 1. */
#define ART_ART_DIR  "/iPod_Control/Artwork"
#define ART_DB       ART_ART_DIR "/ArtworkDB"
#define ART_CACHE    ART_ART_DIR "/MusicFolderSync.art"
#define ART_FILE_NO  "50"

/* The port: libsync's ls_* calls and these (vsync.c on the iPod, host/host_art.c on a computer). */
void *art_malloc(uint32_t n);
void  art_free(void *p);
int   art_open_rw(const char *path);     /* an existing file, to write in place; -1 if it is not there */
int   art_stat(const char *path, uint32_t *size, uint32_t *mtime);   /* 0 there, -1 not */
int   art_mkdir(const char *path);
void  art_progress(uint32_t done, uint32_t total);                    /* covers read so far */

struct art_result {
    int albums;      /* album folders the listing found */
    int art;         /* of them with a cover after the run */
    int made;        /* covers read and turned into thumbnails this run */
    int failed;      /* covers found but not readable (progressive JPEG, PNG, damaged, too large) */
    int none;        /* albums with no cover image and no picture in the first song's tags */
    int tracks;      /* songs from Music with a cover */
    int foreign;     /* images of other tracks (iTunes's), kept as they were */
    int wrote;       /* 1: a new ArtworkDB is in place, the firmware must load it again */
    int recovered;   /* an ArtworkDB replace cut short: 2 finished, 3 the backup put back */
    uint32_t db_bytes, slots, peak;
    char msg[64];
};

/* One run, around the music sync: art_begin() before it, art_album() as its ls_opts.album_cb (one
 * call per folder with songs, with the folder's listing), art_sync() after it with the scratch
 * memory (db_changed: the music sync wrote a new iTunesDB), art_end() at the end. art_sync()
 * returns 0 (r->wrote says whether the ArtworkDB changed) or -1, the art on the drive left as it
 * was. */
void art_begin(void);
void art_album(void *ctx, const char *dir, const char *first, const struct ls_dirent *ents, int n);
int  art_sync(const char *root, int db_changed, void *mem, size_t memsz, struct art_result *r);
void art_end(void);

/* At every library load, before Apple's parse: art_recover() finishes an ArtworkDB replace cut
 * short (0 nothing to do, 2 finished, 3 backup put back, -1 failed); art_load() reads the list of
 * the sync's tracks that have art (1 current, 0 none or stale: the next load should list Music so
 * art_sync() can bring it up to date); art_flagged() is 1 for those tracks' dbids. */
int  art_recover(const char *root);
int  art_load(const char *root);
int  art_flagged(const uint8_t *dbid);
int  art_flag_count(void);
void art_unload(void);

#endif
