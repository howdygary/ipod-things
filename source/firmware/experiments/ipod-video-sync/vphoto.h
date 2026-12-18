/* SPDX-License-Identifier: GPL-3.0-only */
/* Photos for the iPod Video music folder sync (vphoto.c): JPEG files copied into the Photos folder
 * at the top of the drive become Apple's Photo Database and .ithmb thumbnails, which firmware 1.3
 * shows in its Photos menu, grid and slideshow. Apple keeps that database in the same folder
 * (Photos/Photo Database, Photos/Thumbs), as iTunes does; the sync leaves those names alone. */
#ifndef VPHOTO_H
#define VPHOTO_H
#include <stddef.h>
#include <stdint.h>

#include "foldersync/libsync.h"

/* Paths as libsync's port layer takes them (after the root). */
#define VP_DIR        "/Photos"
#define VP_DB         VP_DIR "/Photo Database"
#define VP_THUMBS     VP_DIR "/Thumbs"
#define VP_FILE_NO    50u               /* our thumbnails: F1024_50.ithmb, _51...; iTunes numbers from 1 */
#define VP_MAX_PHOTOS 10000u            /* photos of ours in the database */
#define VP_JPEG_MAX   (12u << 20)       /* a JPEG is read whole */
#define VP_MAX_SIDE   32767u            /* rbjpeg's limit */
#define VP_NAMES      5                 /* files left out, named in the report */
#define VP_NAME       100

/* Why a file in Photos was left out. */
enum { VP_SKIP_HEIC, VP_SKIP_PNG, VP_SKIP_PROGRESSIVE, VP_SKIP_OTHER, VP_SKIP_LARGE, VP_SKIP_DAMAGED, VP_SKIP_LIMIT,
       VP_SKIP_N };

/* The port: libsync's ls_* calls and these (vsync.c on the iPod, host/host_photo.c on a computer). */
int      vp_open_rw(const char *path);                                  /* an existing file, written in place */
int      vp_stat(const char *path, uint32_t *size, uint32_t *mtime);   /* 0 a file, 1 a folder, -1 neither */
int      vp_mkdir(const char *path);
uint32_t vp_usec(void);                                                 /* a microsecond clock */
int      vp_hold(void);                                                 /* 1 while the Hold switch is on */
void     vp_progress(uint32_t done, uint32_t total, uint32_t secs_left);
void     vp_listing(int on);                                            /* 1 before the listing, 0 after: nothing is written between */

/* What a run leaves for the next one to compare (kept with the music sync's start check). */
struct vp_check {
    uint32_t fp_lo, fp_hi, entries;   /* the Photos listing's fingerprint */
    uint32_t db_size, db_mtime;       /* the Photo Database after the run (0 when there is none) */
    uint32_t thumbs;                  /* the sizes of our .ithmb files */
    uint32_t pending;                 /* photos left for later (Hold) */
    uint32_t ours, library;           /* photos of ours and all images in the database */
};

struct vp_result {
    int photos;          /* JPEG files in Photos */
    int albums;          /* albums: top-level folders with photos */
    int library;         /* images in the Photo Database afterwards (ours and iTunes's) */
    int ours;            /* of them, photos from the Photos folder */
    int kept, added, updated, moved, removed, repaired;
    int foreign;         /* iTunes's images, kept as they were */
    int postponed;       /* photos left for the next sync because Hold was on */
    int held;            /* 1: Hold stopped the run, 2: Hold was on from the start */
    int listed;          /* 1: the listing and the database were those of the last run: nothing more read */
    int skipped[VP_SKIP_N];
    int names;           /* files left out, the first VP_NAMES by path, with their reasons */
    char name[VP_NAMES][VP_NAME];
    uint8_t reason[VP_NAMES];
    int wrote;           /* 1: the Photo Database changed: the firmware must load it again */
    int commits;         /* databases put in place during the run */
    int recovered;       /* a replace cut short: 2 finished, 3 the backup put back */
    uint32_t db_bytes, slots, peak, decoded, decode_usec, max_decode_usec, list_usec, usec;
    char msg[64];
};

/* At every library load, before all else: finishes a Photo Database replace cut short (0 nothing
 * to do, 2 finished, 3 backup put back, -1 failed). */
int vp_recover(const char *root);

/* One run: lists Photos, decodes new and changed photos into thumbnails and writes the Photo
 * Database, with mem as scratch. last: what the last run left (NULL: none); now: what this run
 * leaves. Returns 0 (r->wrote says whether the database changed) or -1, the database left as it
 * was (or as the last of the run's commits left it). */
int vp_sync(const char *root, void *mem, size_t memsz, const struct vp_check *last, struct vp_check *now,
            struct vp_result *r);

#endif
