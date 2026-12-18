/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple iPod Video firmware 1.3, package-13 OSOS (SHA-256 f7b7670b...): the firmware entry
 * points the music sync calls. RetailOS runs the image at address 0, so image offsets are
 * addresses. build.mjs links each name to its address (FW13_SYMBOLS) and refuses any other image.
 *
 * Sources: iPod5.5Firm docs/firmware-functions.md and patches/battery-log (research by
 * TheFauxDreamer, GPL-2.0-or-later; see NOTICE) for the C file layer and heap, and this
 * experiment's own disassembly and emulator traces (README.md) for the volume, find and
 * location calls. */
#ifndef FW13_H
#define FW13_H
#include <stdint.h>

#define FW_TYPE_DATA     0x64617461u      /* 'data', the file type of the C file layer */
#define FW_USEC          (*(volatile uint32_t *)0x60005010u)  /* microsecond timer */

/* Heap (C allocator, flag 1). */
void *fw_malloc(uint32_t n);
void  fw_free(void *p);
uint32_t fw_heap_free(void);

/* C file layer. A path record is 0x108 bytes: a zero word, then the path with backslashes and
 * no drive ("iPod_Control\\iTunes\\iTunesDB"). A handle is 0x30 bytes, zeroed before the open.
 * Functions return 0 or a negative Mac OS style error (-43 not found, -39 end of file). */
int fw_file_open(void *rec, void *fh, uint32_t block, uint32_t type);     /* read */
int fw_file_open_rw(void *rec, void *fh, uint32_t block, uint32_t type);  /* existing files only */
int fw_file_read(void *fh, uint32_t *len, void *buf);
int fw_file_write(void *fh, uint32_t *len, const void *buf);
int fw_file_seek(void *fh, int unused, uint64_t pos);                     /* from the start */
int fw_file_close(void *fh);                                              /* flushes */
int fw_file_delete(void *rec);
/* mode 2 creates the file; the reference then goes to fw_ref_close (as 0xe468c does) */
int fw_file_create(void *rec, uint32_t type, int mode, int *ref);
int fw_ref_close(int ref);

/* The disk volume: lock (16 bytes, volume ref 0 = the data volume), the volume object (vtable),
 * unlock. Paths are firmware strings {vtable, char *}: init from a C string, destroy. */
void  *fw_vol_lock(void *lk, int vref);
void **fw_vol_get(void *lk, int flags);
void   fw_vol_unlock(void *lk);
void   fw_vol_fatpath(void *vol, void *str);                 /* adds the drive to a path */
void   fw_str_init(void *str, const char *s);
void   fw_str_destroy(void *str);
const char *fw_str_utf8(void *str);
#define FW_VOL_MKDIR   0x58u              /* (vol, path) */
#define FW_VOL_DELETE  0x5cu              /* (vol, path) */
#define FW_VOL_RENAME  0x64u              /* (vol, path, new name) */

/* FAT find records: the same layout as the Classic's (foldersync.h FS_FIND_*). */
int  fw_find_first(void *rec, const char *pattern);          /* nonzero: an entry */
int  fw_find_next(void *rec);
void fw_find_close(void *rec);
#define FW_FIND_BYTES  0x300u
#define FW_FIND_NAME   0x0du
#define FW_FIND_ATTR   0x11cu
#define FW_FIND_TIME   0x11eu
#define FW_FIND_DATE   0x120u
#define FW_FIND_SIZE   0x124u
#define FW_FIND_HANDLE 0x258u             /* set to -1 before the first find, as 0x1c35f0 does */

/* The FAT layer under the find calls (this experiment's disassembly). A cursor (0x1c bytes from a
 * pool) is {volume, entry object, first sector, sector, index, root flag, block}; the entry object
 * (84 bytes, from a pool) starts with a copy of the 32-byte directory entry and keeps a reference
 * count at +0x24. The resolver 0x27a2b0 walks a path from the root one component at a time and
 * returns a cursor at the last component's entry; every name lookup reads the folder from its
 * start, so a path under a folder with N entries costs O(N). Callers hold the volume lock. */
void *fw_fat_vol(uint32_t volidx);                            /* 0 if not mounted */
void  fw_fat_lock(uint32_t volidx);
void  fw_fat_unlock(uint32_t volidx);
/* next entry of the folder `dir` points at matching name (flag 1: pattern), after prev (0: first) */
void *fw_fat_iter(void *prev, void *dir, const char *name, void *scratch, int flag);
void  fw_fat_fill(void *rec);                                 /* find record from rec+0x240 */
uint32_t fw_fat_cluster(void *vol, const void *dirent);       /* first cluster of an entry */
void  fw_fat_unref(void *entry);
void *fw_fat_entry_new(void);                                 /* blank entry object */
void  fw_fat_release(void *cursor);
void *fw_fat_open_dir(void *cursor);                          /* cursor at "." of the folder */
const char *fw_fat_drive(uint32_t *volidx, const char *path); /* skips "X:" */
void *fw_fat_root(void *vol);
const char *fw_fat_component(char *name, void *scratch, const char *path);
int   fw_fat_is_dot(const char *name, void *scratch);
int   fw_fat_is_dotdot(const char *name, void *scratch);
void *fw_fat_resolve_rest(const char *path);                  /* 0x27a2b0 after its first word */
#define FW_FIND_VOL    0x128u
#define FW_FIND_PAT    0x12cu             /* the pattern, as find_first split it (13 bytes) */
#define FW_FIND_ENTRY  0x240u
#define FW_FIND_DIR    0x244u
#define FW_VOL_INDEX   120u               /* u16 in the volume */

/* The music library. A track object is 272 bytes; its location is 36 bytes at +0xb8 with the
 * flag at +0xdc (1: the text follows "iPod_Control\\Music\\"). */
void fw_load_music_db(void);                                  /* the loader 0xb4a64 (vs_usb_hook) */

/* The display (iPod5.5Firm docs/firmware-functions.md, "The display", and this experiment's
 * disassembly of 0x1647c0, 0x16471c and 0x169718). The server is a static object, built on first
 * use (the guard's bit 0); layer N is server + 0x110 + N * 0x90: +0 valid, +4 its CPU framebuffer
 * (RGB565, 320 x 240). A full update is bind, update (a rectangle), flush. */
#define FW_DISP_GUARD  (*(volatile uint32_t *)0x1081e0d0u)
#define FW_DISP_SERVER ((uint8_t *)0x10882c3cu)
#define FW_DISP_LAYER  (*(volatile uint32_t *)0x1081e0d4u)   /* the UI's layer (0x17ef98 reads it) */
#define FW_DISP_BOUND  0x6c4u                 /* the layer being presented, 0 when none */
int fw_disp_bind(void *server, int layer);
/* marks rows dirty for the next flush: rect (top, left, bottom, right), as the damage callback
 * 0x17ef98 does; the layer must be bound */
int fw_disp_dirty(void *server, int layer, const int32_t rect[4]);
int fw_disp_flush(void *server, int layer);
int fw_track_set_location(uint8_t *track, const char *s, int n);
#define FW_TRACK_LOC   0xb8u
#define FW_TRACK_FLAG  0xdcu
#define FW_LOC_FLAG    0x24u              /* FW_TRACK_FLAG - FW_TRACK_LOC */

/* Settings > About (the marker experiment's M1a): the version formatter 0x9ee70 writes the
 * length-prefixed UTF-16 text "1.3". Its only caller, 0x1e8a94, does not use a return value. */
void fw_version_format(uint16_t *text);

/* Album art (this experiment's disassembly; README.md, "Album art"). The loader 0xb4a64 loads
 * iPod_Control\Artwork\ArtworkDB with 0xa1ff0 (from 0xb4b70, before the iTunesDB parse): it
 * deletes the artwork library the music library object holds at +0xd2c, builds and parses a new
 * one and, when that succeeds, makes it the one in use at +0xd14 (index 2 of the libraries at
 * +0xd0c; every reader checks it for 0, the state without an ArtworkDB). The track parser 0xd7888
 * keeps a track's dbid (mhit + 0x70) at +0x108 and turns has-artwork (mhit + 0xa4 == 1) into bit 6
 * of its flags at +0x1c, all HasArtwork() (0x21bf84) reads. */
void fw_art_load(void *music_library);
#define FW_LIB_ART        0xd14u
#define FW_TRACK_FLAGS    0x1cu
#define FW_TRACK_HAS_ART  0x40u
#define FW_TRACK_DBID     0x108u

/* Photos (this experiment's disassembly; README.md, "Photos"). The loader 0xb4a64 loads
 * Photos\Photo Database (relative to the top of the drive, as iTunes keeps it) with 0xa2458(lib,
 * 0, path) at 0xb4b38, before the ArtworkDB and the iTunesDB parse: kind 0 keeps the photo library
 * at lib + 0xd0c. 0xa2458 first unloads the one there (0x91208, which zeroes the pointer), then opens
 * the file, parses it with the ArtworkDB's parser 0xafd5c and returns 1; on a failure the pointer
 * stays 0 (no photos). */
int fw_photo_load(void *music_library, int kind, const char *path);
#define FW_LIB_PHOTO      0xd0cu

/* The Hold switch: GPIOA's input, bit 5, active low (Rockbox button-clickwheel.c; RetailOS reads
 * it there at start and then on its interrupt). Reading it has no side effect. */
#define FW_GPIOA_IN       (*(volatile uint32_t *)0x6000d030u)
#define FW_HOLD_BIT       0x20u

#endif
