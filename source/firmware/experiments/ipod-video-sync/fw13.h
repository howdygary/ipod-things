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

/* The music library. A track object is 272 bytes; its location is 36 bytes at +0xb8 with the
 * flag at +0xdc (1: the text follows "iPod_Control\\Music\\"). */
int fw_track_set_location(uint8_t *track, const char *s, int n);
#define FW_TRACK_LOC   0xb8u
#define FW_TRACK_FLAG  0xdcu
#define FW_LOC_FLAG    0x24u              /* FW_TRACK_FLAG - FW_TRACK_LOC */

#endif
