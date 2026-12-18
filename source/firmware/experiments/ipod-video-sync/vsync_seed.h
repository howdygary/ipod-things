/* SPDX-License-Identifier: GPL-3.0-only */
/* An empty iTunesDB for a drive that has never been synced. Apple's 1.3 firmware keeps its
 * empty library in RAM only and writes no database, while libsync updates an existing one.
 * Layout follows the minimal database the foldersync tests use (sections 1, 2 and 3, the
 * master playlist in both playlist sections); libsync adds the album list when it writes. */
#ifndef VSYNC_SEED_H
#define VSYNC_SEED_H
#include <stdint.h>

/* 0xf4 header, 0x60 + 92 for the track section, 2 x (0x60 + 92 + 108 + 48) for the playlists */
#define VSYNC_SEED_LEN 1120u
#define VSYNC_SEED_MAX 1152u
#define VSYNC_DB_VERSION 0x19u
_Static_assert(VSYNC_SEED_LEN <= VSYNC_SEED_MAX, "seed buffer");

static void vs_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Writes the database into db (VSYNC_SEED_MAX bytes, zeroed by the caller) and returns its
 * length, VSYNC_SEED_LEN.
 * id: 8 bytes that make the database and playlist ids unique to this iPod. */
static uint32_t vsync_seed_db(uint8_t *db, const uint8_t id[8])
{
    static const char name[] = "iPod";
    uint32_t pos, k;
    db[0] = 'm'; db[1] = 'h'; db[2] = 'b'; db[3] = 'd';
    vs_put32(db + 4, 0xf4);
    vs_put32(db + 12, 1);
    vs_put32(db + 16, VSYNC_DB_VERSION);
    vs_put32(db + 20, 3);
    for (k = 0; k < 8; k++) db[0x18 + k] = id[k];
    db[0x20] = 2;                       /* written on a FAT32 volume */
    db[0x30] = 1;
    db[0x46] = 'e'; db[0x47] = 'n';
    pos = 0xf4;

    /* section 1: no tracks */
    db[pos] = 'm'; db[pos + 1] = 'h'; db[pos + 2] = 's'; db[pos + 3] = 'd';
    vs_put32(db + pos + 4, 0x60); vs_put32(db + pos + 8, 0x60 + 92); vs_put32(db + pos + 12, 1);
    pos += 0x60;
    db[pos] = 'm'; db[pos + 1] = 'h'; db[pos + 2] = 'l'; db[pos + 3] = 't';
    vs_put32(db + pos + 4, 92);
    pos += 92;

    /* sections 2 and 3: the master playlist, empty, named after the iPod */
    for (uint32_t type = 2; type <= 3; type++) {
        uint32_t sd = pos, yp, tl = 40 + 2 * (uint32_t)(sizeof name - 1);
        db[pos] = 'm'; db[pos + 1] = 'h'; db[pos + 2] = 's'; db[pos + 3] = 'd';
        vs_put32(db + pos + 4, 0x60); vs_put32(db + pos + 12, type);
        pos += 0x60;
        db[pos] = 'm'; db[pos + 1] = 'h'; db[pos + 2] = 'l'; db[pos + 3] = 'p';
        vs_put32(db + pos + 4, 92); vs_put32(db + pos + 8, 1);
        pos += 92;
        yp = pos;
        db[pos] = 'm'; db[pos + 1] = 'h'; db[pos + 2] = 'y'; db[pos + 3] = 'p';
        vs_put32(db + pos + 4, 108); vs_put32(db + pos + 8, 108 + tl); vs_put32(db + pos + 12, 1);
        db[pos + 20] = 1;               /* master */
        for (k = 0; k < 8; k++) db[pos + 0x1c + k] = id[k];
        db[pos + 0x1c] ^= (uint8_t)type;
        pos += 108;
        db[pos] = 'm'; db[pos + 1] = 'h'; db[pos + 2] = 'o'; db[pos + 3] = 'd';
        vs_put32(db + pos + 4, 24); vs_put32(db + pos + 8, tl); vs_put32(db + pos + 12, 1);
        vs_put32(db + pos + 24, 1); vs_put32(db + pos + 28, tl - 40); vs_put32(db + pos + 32, 1);
        for (k = 0; name[k]; k++) db[pos + 40 + 2 * k] = (uint8_t)name[k];
        pos += tl;
        vs_put32(db + sd + 8, pos - sd);
        (void)yp;
    }
    vs_put32(db + 8, pos);
    return pos;
}
#endif
