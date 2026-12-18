/* SPDX-License-Identifier: GPL-3.0-only */
/* Streaming update for the iPod Video music sync: libsync's ls_sync() without the database in
 * RAM. foldersync's libsync reads the whole iTunesDB into memory, about 1.5 KB a track, so a
 * 32 MB iPod could not update a library much past 8,000 tracks. ls_sync_stream() reads the
 * database twice from the drive instead:
 *  - a first pass keeps per track only what the decisions need (ids, sizes, times, flags, the
 *    location key of the tracks it owns and the six sort strings);
 *  - new and changed tracks are built by libsync's own make_track(), written to a spill file and
 *    their memory given back;
 *  - the new database is written by a second pass: kept tracks are copied from the old file
 *    (with the Play Counts and marker changes libsync makes in memory), the others from the
 *    spill file, the master playlists rebuilt as libsync rebuilds them.
 * It is included after libsync.c and uses its internals, so the decisions, entries, sort indexes
 * and errors are libsync's; host/host_stream.c checks its databases against ls_sync's byte for
 * byte. Sort orders are computed once (libsync sorts each index three times).
 * Not covered (ls_sync_stream() refuses them, leaving the database as it is; ls_sync() handles
 * them): full mode, signed databases (hash58) and TV episodes. The Video sync has none of them.
 * .m3u playlists are: their lines are matched by a hash of each track's location key instead of
 * the key (st_pl_resolve), and each playlist is written after the master as libsync writes it. */

#define ST_RD     (64u * 1024u)       /* read window of the old database and the spill file */
#define ST_SPILL  "/iPod_Control/iTunes/iTunesDB.spill"

#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
#include "../ipod-video-flac/vflac.h"
#define ST_NATIVE_FLAC 0x8000u

static int st_flac_read(void *context, uint32_t offset, void *out, uint32_t bytes)
{
    int fd = *(int *)context;
    /* ls_seek uses signed long on the device; do not wrap an absolute offset. */
    if (offset > 0x7fffffffu || ls_seek(fd, (long)offset) != (long)offset) return -1;
    return (int)ls_read(fd, out, (long)bytes);
}

/* Use the playback validator, not foldersync's broader Classic FLAC support.
 * The decoder's scratch is borrowed from the sync arena, never the ARM stack. */
static int st_flac_info(const struct fent *f, uint64_t *samples)
{
    struct vflac *d;
    int fd, rc;
    int16_t pcm[2];
    uint32_t frames;
    size_t save = t_used;
    /* Native source paths have 256 UTF-16 slots, including the terminator.
     * Counting UTF-8 bytes is conservative; reserve 20 units for drive prefixes. */
    if (LS_STRLEN(f->path) > 235u) return 0;
    LS_SNPRINTF(g_path, sizeof g_path, "%s%s", OP->root, f->path);
    fd = ls_open_r(g_path);
    if (fd < 0) return 0;
    if (ls_fsize(fd) < 0 || (uint64_t)ls_fsize(fd) > 0xffffffffu) {
        ls_close(fd);
        return 0;
    }
    d = tmem(sizeof *d);
    if (!d) { ls_close(fd); return fail("out of memory"); }
    rc = vflac_open(d, st_flac_read, &fd, f->size);
    *samples = d->total_samples;
    if (rc > 0 && (!*samples || *samples > (0x7fffffffu - 44u) / 4u ||
                   d->audio_offset >= f->size))
        rc = VFLAC_UNSUPPORTED;
    if (rc > 0) rc = vflac_read(d, pcm, 1, &frames);
    t_used = save;
    ls_close(fd);
    return rc > 0;
}

/* Keep foldersync's tag/title/album handling, then expose the same native WAV
 * metadata as the virtual RIFF source. The unused marker tail saves the real
 * compressed size for update matching; both Apple size fields describe RIFF. */
static void st_flac_track(struct trk *t, const struct fent *f, uint64_t samples)
{
    static const char kind[] = "WAV audio file";
    uint8_t *h = t->h;
    uint32_t bytes = 44u + (uint32_t)samples * 4u;
    p32(h + 24, FT_WAV);
    h[28] = h[29] = 0;
    p32(h + 36, bytes);
    p32(h + 40, (uint32_t)(samples * 1000u / 44100u));
    p32(h + 56, 1411u);             /* mhit stores kbps, RIFF byte rate is 176400 */
    p32(h + 0x12c, bytes);
    if (t->hl >= LS_MARK + 16) {
        p16(h + LS_MARK + 6, g16(h + LS_MARK + 6) | ST_NATIVE_FLAC);
        p32(h + LS_MARK + 12, f->size);
    }
    for (uint32_t p = 0; p + 40 <= t->ml;) {
        uint8_t *m = h + t->hl + p;
        uint32_t n = g32(m + 8);
        if (n < 40 || n > t->ml - p) break;
        if (g32(m + 12) == 6) {
            uint32_t text = (sizeof kind - 1) * 2u, size = 40u + text;
            uint32_t shrink = n - size;
            /* Apple advances by the string length, not mhod padding. Compact
             * the shorter WAV kind or the following location is misaligned. */
            for (uint32_t j = p + n; j < t->ml; j++)
                h[t->hl + j - shrink] = h[t->hl + j];
            p32(m + 8, size);
            p32(m + 28, text);
            for (unsigned j = 0; j < sizeof kind - 1; j++) p16(m + 40 + j * 2, kind[j]);
            t->ml -= shrink;
            p32(h + 8, t->hl + t->ml);
            break;
        }
        p += n;
    }
}
#endif

struct st_rd { int fd; uint32_t pos, len, size; uint8_t *buf; };

/* Bytes [off, off + n) of the file, n <= ST_RD. NULL on a read error. */
static const uint8_t *st_at(struct st_rd *r, uint32_t off, uint32_t n)
{
    uint32_t want;
    long got;
    if (off >= r->pos && n <= r->len && off - r->pos <= r->len - n) return r->buf + (off - r->pos);
    if (n > ST_RD || off > r->size || n > r->size - off) return NULL;
    if (ls_seek(r->fd, (long)off) != (long)off) return NULL;
    want = r->size - off < ST_RD ? r->size - off : ST_RD;
    got = ls_read(r->fd, r->buf, (long)want);
    if (got < (long)n) { r->len = 0; return NULL; }
    r->pos = off;
    r->len = (uint32_t)got;
    return r->buf;
}

/* n bytes of the file at off into the output (lengths only when measuring). */
static void st_copy(struct st_rd *r, uint32_t off, uint32_t n)
{
    if (o_mode == O_MEASURE) { oput(NULL, n); return; }
    while (n && !OERR) {
        uint32_t k = n < ST_RD ? n : ST_RD;
        const uint8_t *p = st_at(r, off, k);
        if (!p) { OERR = 1; fail("can't read iTunesDB"); return; }
        oput(p, k);
        off += k;
        n -= k;
    }
}

/* What the first pass keeps of a track of the old database. */
#define SF_REBUILD   1u     /* needs_rebuild() */
#define SF_MARKER    2u     /* has_marker() */
#define SF_UNMARKED  4u     /* long header without this version's marker */
#define SF_REC3      8u     /* has an album record (restamp) */
#define SF_REC4      16u    /* has an artist or album artist record (restamp) */
struct st_old {
    uint32_t off, ml, nm, id, type, size, mtime, aid;
    uint16_t hl, flags, mflags, pad;
    uint8_t dbid[8];
    const struct key *k;
};
/* A track as written: from the old file (old >= 0) or from the spill file. */
#define ST_RESTAMP 1u
struct st_trk {
    uint32_t id, aid, off, len;
    int32_t old;
    uint32_t flags;
    uint8_t dbid[8];
    const struct key *k;
};

static struct st_old *SO;
static struct st_trk *ST;
static uint32_t S_off[16];                  /* file offset of each section's body */
static struct st_rd st_db, st_sp;
static int st_spfd;
static uint32_t st_spill_len;
static uint8_t *st_spbuf;                   /* spill file writes, ST_RD at a time */
static uint32_t st_spused;
static uint8_t *st_pc;                      /* Play Counts entries, merged as tracks are copied */
static uint32_t st_pc_el, st_pc_n;
static int st_pl_changed;
static struct { uint16_t *k; int n; } *st_lk;   /* location keys of the tracks we own (tmem) */
static uint32_t *st_order[10];              /* sort orders, computed once */
/* Set by the device build: called after the scan, nonzero to stop there (the listing and the
 * database are those of the last run, so the update would find nothing to do). */
static int (*st_unchanged)(void);
/* Set by the device build: the write pass's progress, every 256 tracks. */
static void (*st_tick)(uint32_t done, uint32_t total);
/* Set by the device build: a file the update could not read ("/Music/a/b.mp3"), for its report. */
static void (*st_skip)(const char *path);

static int st_is_master(const uint8_t *pl) { return pl[20] == 1; }

/* The six sort strings and the disc and track numbers of an entry, kept for put_index. */
static const struct key *st_keys(const uint8_t *h, const uint8_t *m, uint32_t ml)
{
    static const uint32_t types[6] = { 1, 3, 4, 5, 12, 22 };
    struct key k, *r;
    uint32_t total = 0;
    uint8_t *s;
    int j;
    for (j = 0; j < 6; j++) {
        mhod_find(m, ml, types[j], &k.s[j], &k.n[j]);
        total += (k.n[j] + 1u) & ~1u;
    }
    if (!(r = amem(sizeof *r + total))) return NULL;
    s = (uint8_t *)(r + 1);
    for (j = 0; j < 6; j++) {
        r->n[j] = k.n[j];
        r->s[j] = k.n[j] ? s : NULL;
        if (k.n[j]) LS_MEMCPY(s, k.s[j], k.n[j]);
        s += (k.n[j] + 1u) & ~1u;
    }
    r->cd = g32(h + 0x5c);
    r->tn = g32(h + 0x2c);
    return r;
}

/* An entry of the old database (header and records) read whole: into the read window, or into
 * temporary memory when larger. */
static const uint8_t *st_entry(uint32_t off, uint32_t tl)
{
    uint8_t *b;
    if (tl <= ST_RD) return st_at(&st_db, off, tl);
    if (!(b = tmem(tl)) || ls_seek(st_db.fd, (long)off) != (long)off || ls_read(st_db.fd, b, (long)tl) != (long)tl)
        return NULL;
    return b;
}

/* The first pass: parse_db() reading the file. Keeps the header, the section headers, the album
 * list, per track an st_old and, for the tracks we own, the location key (in tmem). */
static int st_parse(void)
{
    const uint8_t *p;
    uint32_t o, hl;
    NS = 0; NOT = 0; ALS = -1; st_pl_changed = 0; item_base = 0;
    if (DBN < 0x100 || !(p = st_at(&st_db, 0, 0x100)) || LS_MEMCMP(p, "mhbd", 4) || (hl = g32(p + 4)) < 0x6c ||
        hl > DBN || g32(p + 8) != DBN)
        return fail("iTunesDB header not understood");
    if (!(DB = amem(hl)) || !(p = st_entry(0, hl))) return fail("out of memory");
    LS_MEMCPY(DB, p, hl);
    for (o = hl; o < DBN;) {
        uint32_t shl, stl;
        uint8_t *h;
        if (o + 16 > DBN || !(p = st_at(&st_db, o, 16)) || LS_MEMCMP(p, "mhsd", 4) || NS == 16)
            return fail("iTunesDB section not understood");
        shl = g32(p + 4); stl = g32(p + 8);
        if (shl < 16 || stl < shl || stl > DBN - o) return fail("iTunesDB section size bad");
        S[NS].type = g32(p + 12);
        if (!(h = amem(shl)) || !(p = st_entry(o, shl))) return fail("out of memory");
        LS_MEMCPY(h, p, shl);
        S[NS].h = h; S[NS].hl = shl;
        S[NS].b = NULL; S[NS].bl = stl - shl;
        S_off[NS] = o + shl;
        NS++;
        o += stl;
    }
    for (int i = 0; i < NS; i++) {
        uint32_t bl = S[i].bl, n, q;
        if (S[i].type != 1 && S[i].type != 4) continue;
        if (bl < 12 || !(p = st_at(&st_db, S_off[i], 12))) return fail("iTunesDB list bad");
        n = g32(p + 8); q = g32(p + 4);
        if (S[i].type == 4) {
            uint8_t *b;
            if (LS_MEMCMP(p, "mhla", 4) || ALS >= 0) return fail("iTunesDB album list bad");
            ALS = i;
            if (!(b = amem(bl))) return fail("out of memory");
            if (ls_seek(st_db.fd, (long)S_off[i]) != (long)S_off[i] || ls_read(st_db.fd, b, (long)bl) != (long)bl)
                return fail("can't read iTunesDB");
            st_db.len = 0;
            S[i].b = b;
            continue;
        }
        if (LS_MEMCMP(p, "mhlt", 4) || NOT) return fail("iTunesDB track list bad");
        NEW(OT, (n + 1) * sizeof *OT);
        NEW(SO, (n + 1) * sizeof *SO);
        TNEW(st_lk, (n + 1) * sizeof *st_lk);
        for (uint32_t k = 0; k < n; k++) {
            uint32_t ehl, tl;
            const uint8_t *e;
            struct trk t;
            struct st_old *so = &SO[k];
            const uint8_t *s; uint32_t sn;
            size_t tsave = t_used;
            int big;
            if (q + 16 > bl || !(e = st_at(&st_db, S_off[i] + q, 16)) || LS_MEMCMP(e, "mhit", 4))
                return fail("iTunesDB track bad");
            ehl = g32(e + 4); tl = g32(e + 8);
            if (ehl < 0x30 || tl < ehl || tl > bl - q) return fail("iTunesDB track size bad");
            if (!(e = st_entry(S_off[i] + q, tl))) return fail("can't read iTunesDB");
            big = t_used != tsave;              /* a copy in tmem, released below */
            t.h = (uint8_t *)e; t.hl = ehl; t.m = e + ehl; t.ml = tl - ehl; t.nm = g32(e + 12);
            t.used = 0; t.ours = is_ours(e, t.m, t.ml); t.oo = 0;
            OT[k] = t;
            OT[k].h = NULL; OT[k].m = NULL;
            so->off = S_off[i] + q; so->ml = t.ml; so->nm = t.nm; so->hl = (uint16_t)ehl;
            so->id = g32(e + 16); so->type = g32(e + 24); so->size = g32(e + 0x24); so->mtime = g32(e + 0x20);
            so->aid = g32(e + 0x120);
            LS_MEMCPY(so->dbid, e + 0x70, 8);
            so->flags = 0; so->mflags = 0; so->pad = 0;
            if (needs_rebuild(&t)) so->flags |= SF_REBUILD;
            if (has_marker(&t)) { so->flags |= SF_MARKER; so->mflags = (uint16_t)g16(e + LS_MARK + 6); }
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
            if (has_marker(&t) && (so->mflags & ST_NATIVE_FLAC))
                so->size = g32(e + LS_MARK + 12);
#endif
            if (ehl >= LS_MARK + 16 && !has_marker(&t)) so->flags |= SF_UNMARKED;
            if (has_record(&t, 3)) so->flags |= SF_REC3;
            if (has_record(&t, 4) || has_record(&t, 22)) so->flags |= SF_REC4;
            if (!(so->k = st_keys(e, t.m, t.ml))) return fail("out of memory");
            st_lk[k].k = NULL; st_lk[k].n = 0;
            if (t.ours && mhod_find(t.m, t.ml, 2, &s, &sn)) {
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
                if (sn >= 10 && g16(s + sn - 10) == '.' &&
                    (g16(s + sn - 8) | 32) == 'f' && (g16(s + sn - 6) | 32) == 'l' &&
                    (g16(s + sn - 4) | 32) == 'a' && (g16(s + sn - 2) | 32) == 'c' &&
                    !(so->mflags & ST_NATIVE_FLAC))
                    so->flags |= SF_REBUILD;
#endif
                /* in tmem with the other keys; a big entry's in amem, its copy going */
                uint16_t *kb = big ? amem(sn + 2) : tmem(sn + 2);
                if (!kb) return fail("out of memory");
                st_lk[k].k = kb;
                st_lk[k].n = loc_key(s, sn, kb);
            }
            if (big) t_used = tsave;
            q += tl;
        }
        NOT = (int)n;
    }
    tmpl_hl = NOT ? OT[0].hl : MHIT_DEFLEN;
    if (tmpl_hl < 0x170) return fail("iTunesDB track header too short");

    /* max_master_items()'s item ids, from the file */
    for (int s = 0; s < NS; s++) {
        uint32_t bl = S[s].bl, n, q;
        if ((S[s].type != 2 && S[s].type != 3) || bl < 12) continue;
        if (!(p = st_at(&st_db, S_off[s], 12))) return fail("can't read iTunesDB");
        q = g32(p + 4); n = g32(p + 8);
        for (uint32_t i = 0; i < n && q + 24 <= bl; i++) {
            uint32_t l, phl, nmh, nit, c;
            if (!(p = st_at(&st_db, S_off[s] + q, 24))) return fail("can't read iTunesDB");
            l = g32(p + 8); phl = g32(p + 4); nmh = g32(p + 12); nit = g32(p + 16);
            if (l < 24 || l > bl - q) break;
            c = q + phl;
            for (uint32_t k = 0; k < nmh + nit && c + 24 <= q + l; k++) {
                const uint8_t *ch = st_at(&st_db, S_off[s] + c, 24);
                uint32_t cl;
                if (!ch) return fail("can't read iTunesDB");
                cl = g32(ch + 8);
                if (cl < 24 || cl > q + l - c) break;
                if (k >= nmh && !LS_MEMCMP(ch, "mhip", 4) && g32(ch + 20) > item_base) item_base = g32(ch + 20);
                c += cl;
            }
            q += l;
        }
    }
    /* pl_check(): our playlists (PL_TAG ids) against the .m3u files pl_scan() found; one of ours
       without its file, or a file without its playlist (or with another time), changes */
    for (int s = 0; s < NS; s++) {
        uint32_t bl = S[s].bl, n, q;
        if (S[s].type != 3 || bl < 12) continue;
        if (!(p = st_at(&st_db, S_off[s], 12))) return fail("can't read iTunesDB");
        q = g32(p + 4); n = g32(p + 8);
        for (uint32_t k = 0; k < n && q + 0x28 <= bl; k++) {
            uint32_t l;
            if (!(p = st_at(&st_db, S_off[s] + q, 0x28))) return fail("can't read iTunesDB");
            l = g32(p + 8);
            if (l < 0x28 || l > bl - q) break;
            if (p[20] != 1 && p[0x1c + 7] == PL_TAG) {
                uint64_t id = g64(p + 0x1c);
                int found = 0;
                for (int i = 0; i < NPL; i++)
                    if (PL[i].id == id) { found = 1; if (g32(p + 0x18) == mac_time(PL[i].mtime)) PL[i].seen = 1; }
                if (!found) st_pl_changed = 1;
            }
            q += l;
        }
    }
    for (int i = 0; i < NPL; i++) if (!PL[i].seen) st_pl_changed = 1;
    return 0;
}

/* match_files() with the location keys of the first pass. */
static int st_match_files(void)
{
    uint32_t cap = 64, mask;
    int *tab, i, nours = 0;
    uint16_t *kb;
    uint8_t *u16;
    size_t tsave = t_used;
    for (i = 0; i < NOT; i++) if (OT[i].ours) nours++;
    while (cap < 2 * (uint32_t)nours + 2) cap <<= 1;
    mask = cap - 1;
    TNEW(tab, cap * sizeof *tab);
    for (uint32_t j = 0; j < cap; j++) tab[j] = -1;
    for (i = 0; i < NOT; i++) {
        if (!OT[i].ours || !st_lk[i].k) continue;
        for (uint32_t h = key_hash(st_lk[i].k, st_lk[i].n) & mask; ; h = (h + 1) & mask)
            if (tab[h] < 0) { tab[h] = i; break; }
    }
    TNEW(u16, 4 * PATHMAX);
    TNEW(kb, 4 * PATHMAX);
    for (int f = 0; f < NF; f++) {
        uint32_t n = u8to16((const uint8_t *)F[f].path, (int)LS_STRLEN(F[f].path), u16, 1);
        int kn = loc_key(u16, n, kb);
        for (uint32_t h = key_hash(kb, kn) & mask; tab[h] >= 0; h = (h + 1) & mask) {
            int t = tab[h];
            if (st_lk[t].n == kn && !LS_MEMCMP(st_lk[t].k, kb, kn * 2) && !OT[t].used) {
                OT[t].used = 1;
                F[f].old = t;
                break;
            }
        }
    }
    t_used = tsave;
    return 0;
}

/* match_renames() needs the header start and the title, location, album and artist records of
 * the tracks no file matched: those are read back (into tmem, released by the caller). */
static int st_load_removed(void)
{
    static const uint32_t keep[4] = { 1, 2, 3, 4 };
    int nnew = 0, nrem = 0, i, f;
    for (f = 0; f < NF; f++) if (F[f].old < 0) nnew++;
    for (i = 0; i < NOT; i++) if (OT[i].ours && !OT[i].used) nrem++;
    if (!nnew || !nrem) return 0;
    for (i = 0; i < NOT; i++) {
        const uint8_t *e;
        uint8_t *h, *m;
        uint32_t hl = SO[i].hl, ml = 0, o, nm = 0, hk = hl < 0xc4 ? hl : 0xc4;
        if (!OT[i].ours || OT[i].used) continue;
        if (!(e = st_entry(SO[i].off, hl + SO[i].ml))) return fail("can't read iTunesDB");
        for (o = 0; o + 40 <= SO[i].ml;) {             /* mhod_find's walk */
            uint32_t l = g32(e + hl + o + 8), ty = g32(e + hl + o + 12);
            if (l < 24 || o + l > SO[i].ml) break;
            if (ty == keep[0] || ty == keep[1] || ty == keep[2] || ty == keep[3]) ml += l;
            o += l;
        }
        TNEW(h, hk + ml);                            /* e stays valid: no read in between */
        LS_MEMCPY(h, e, hk);
        m = h + hk;
        ml = 0;
        for (o = 0; o + 40 <= SO[i].ml;) {
            uint32_t l = g32(e + hl + o + 8), ty = g32(e + hl + o + 12);
            if (l < 24 || o + l > SO[i].ml) break;
            if (ty == keep[0] || ty == keep[1] || ty == keep[2] || ty == keep[3]) {
                LS_MEMCPY(m + ml, e + hl + o, l);
                ml += l;
                nm++;
            }
            o += l;
        }
        OT[i].h = h; OT[i].m = m; OT[i].ml = ml; OT[i].nm = nm;   /* SO keeps the real sizes */
    }
    return 0;
}

/* merge_playcounts(): the entries are kept and applied as each track is copied. */
static int st_load_playcounts(const char *path)
{
    int fd = ls_open_r(path);
    long n;
    uint8_t *b;
    uint32_t hl, el, cnt;
    st_pc = NULL;
    if (fd < 0) return 0;
    n = ls_fsize(fd);
    if (n < 16 || n > 8 * 1024 * 1024 || !(b = amem((size_t)n)) || ls_read(fd, b, n) != n) { ls_close(fd); return 0; }
    ls_close(fd);
    hl = g32(b + 4); el = g32(b + 8); cnt = g32(b + 12);
    if (LS_MEMCMP(b, "mhdp", 4) || el < 12 || cnt != (uint32_t)NOT || hl > (uint32_t)n ||
        (uint64_t)hl + (uint64_t)cnt * el > (uint64_t)n)
        return 0;
    st_pc = b + hl; st_pc_el = el; st_pc_n = cnt;
    return 1;
}

/* merge_playcounts()'s change to track i's header h. */
static void st_apply_playcounts(uint8_t *h, int i)
{
    const uint8_t *e;
    uint32_t pc, lp, bm;
    if (!st_pc || (uint32_t)i >= st_pc_n || SO[i].hl < 0xb4) return;
    e = st_pc + (uint32_t)i * st_pc_el;
    pc = g32(e); lp = g32(e + 4); bm = g32(e + 8);
    if (st_pc_el >= 16) h[0x1f] = (uint8_t)g32(e + 12);
    if (lp) p32(h + 0x58, lp);
    if (bm) p32(h + 0x6c, bm);
    p32(h + 0x50, g32(h + 0x50) + pc);
    p32(h + 0x54, g32(h + 0x54) + pc);
    if (pc) h[0xb2] = 1;
    if (st_pc_el >= 0x1c) {
        p32(h + 0x9c, g32(h + 0x9c) + g32(e + 20));
        if (g32(e + 24)) p32(h + 0xa0, g32(e + 24));
    }
}

/* Old track i's header as libsync holds it at this point (Play Counts merged), in tmem. */
static uint8_t *st_old_header(int i)
{
    const uint8_t *e = st_entry(SO[i].off, SO[i].hl);
    uint8_t *h;
    if (!e || !(h = tmem(SO[i].hl))) return NULL;
    LS_MEMCPY(h, e, SO[i].hl);
    st_apply_playcounts(h, i);
    return h;
}

static void st_from_old(struct st_trk *t, int i, uint32_t flags)
{
    t->id = SO[i].id; t->aid = SO[i].aid; t->off = SO[i].off; t->len = SO[i].hl + SO[i].ml;
    t->old = i; t->flags = flags; t->k = SO[i].k;
    LS_MEMCPY(t->dbid, SO[i].dbid, 8);
}

/* The spill file, written through st_spbuf. */
static int st_spill_flush(void)
{
    if (st_spused && ls_write(st_spfd, st_spbuf, (long)st_spused) != (long)st_spused) return -1;
    st_spused = 0;
    return 0;
}
static int st_spill(const uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t k = ST_RD - st_spused < n ? ST_RD - st_spused : n;
        LS_MEMCPY(st_spbuf + st_spused, p, k);
        st_spused += k; p += k; n -= k;
        if (st_spused == ST_RD && st_spill_flush() < 0) return -1;
    }
    return 0;
}

/* make_track() for one file, its entry written to the spill file and its memory given back.
 * make_track allocates the entry first, then maybe a new album (album_for: two keys and the mhia);
 * the album moves down over the entry. 1 made, 0 not readable, -1 error. */
static int st_make(const struct fent *f, uint32_t id, const struct trk *old, struct st_trk *out)
{
    struct trk slot, *save_t = T;
    int save_nt = NT, nal = NAL, rc;
    size_t mark = m_used, len, tsave;
    uint8_t *e = m_base + m_used;
    const uint8_t *h;
    const struct key *k;
    struct key tmpk;
    uint8_t *ks;
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    uint64_t samples = 0;
    size_t entry_alloc;
    int native_flac = !f->video && has_ext(f->path, ".flac");
    if (native_flac) {
        rc = st_flac_info(f, &samples);
        if (rc <= 0) return rc;
    }
#endif
    T = &slot; NT = 0;
    rc = make_track(f, id, old);
    T = save_t; NT = save_nt;
    if (rc <= 0) return rc;
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
    entry_alloc = (slot.hl + slot.ml + 7u) & ~(size_t)7;
    if (native_flac) st_flac_track(&slot, f, samples);
#endif
    if (slot.h != e) return fail("internal: entry not where expected");
    h = slot.h;
    len = slot.hl + slot.ml;
    if (st_spill(h, (uint32_t)len) < 0) return fail("can't write the spill file");
    out->id = g32(h + 16); out->aid = g32(h + 0x120); out->off = st_spill_len; out->len = (uint32_t)len;
    out->old = -1; out->flags = 0;
    LS_MEMCPY(out->dbid, h + 0x70, 8);
    st_spill_len += (uint32_t)len;
    /* the sort strings, through tmem, before the entry's memory is reused */
    tsave = t_used;
    {
        static const uint32_t types[6] = { 1, 3, 4, 5, 12, 22 };
        uint32_t total = 0;
        for (int j = 0; j < 6; j++) { mhod_find(slot.m, slot.ml, types[j], &tmpk.s[j], &tmpk.n[j]); total += tmpk.n[j]; }
        TNEW(ks, total + 1);
        total = 0;
        for (int j = 0; j < 6; j++) {
            if (tmpk.n[j]) LS_MEMCPY(ks + total, tmpk.s[j], tmpk.n[j]);
            tmpk.s[j] = ks + total;
            total += tmpk.n[j];
        }
        tmpk.cd = g32(h + 0x5c); tmpk.tn = g32(h + 0x2c);
    }
    {
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
        /* Compaction changes the serialized length, not the album's arena address. */
        size_t elen = entry_alloc;
#else
        size_t elen = (len + 7) & ~(size_t)7;
#endif
        if (NAL > nal) {
            struct alb *a = &AL[NAL - 1];
            uint8_t *from = e + elen;
            size_t n = m_used - (mark + elen);
            if (NAL != nal + 1 || (uint8_t *)a->k[0] != from) { t_used = tsave; return fail("internal: album not where expected"); }
            for (size_t b = 0; b < n; b++) e[b] = from[b];
            a->k[0] -= elen; a->k[1] -= elen; a->p -= elen;
            m_used -= elen;
        } else {
            m_used = mark;
        }
    }
    {
        /* st_keys() wants records: make the key record straight from tmpk */
        uint32_t total = 0;
        struct key *r;
        uint8_t *s;
        for (int j = 0; j < 6; j++) total += (tmpk.n[j] + 1u) & ~1u;
        if (!(r = amem(sizeof *r + total))) { t_used = tsave; return fail("out of memory"); }
        s = (uint8_t *)(r + 1);
        for (int j = 0; j < 6; j++) {
            r->n[j] = tmpk.n[j];
            r->s[j] = tmpk.n[j] ? s : NULL;
            if (tmpk.n[j]) LS_MEMCPY(s, tmpk.s[j], tmpk.n[j]);
            s += (tmpk.n[j] + 1u) & ~1u;
        }
        r->cd = tmpk.cd; r->tn = tmpk.tn;
        k = r;
    }
    t_used = tsave;
    out->k = k;
    return 1;
}

static int st_trk_cmp(const void *a, const void *b)
{
    uint32_t x = ((const struct st_trk *)a)->id, y = ((const struct st_trk *)b)->id;
    return (x > y) - (x < y);
}

/* scmp() with lc()'s ASCII case inline: the same order, fewer calls. */
static int st_scmp(const uint8_t *a, uint32_t an, const uint8_t *b, uint32_t bn)
{
    uint32_t i;
    for (i = 0; i + 1 < an && i + 1 < bn; i += 2) {
        uint32_t x = a[i] | a[i + 1] << 8, y = b[i] | b[i + 1] << 8;
        if (x == y) continue;
        x = x < 0x80 ? (x - 'A' < 26u ? x + 32 : x) : lc(x);
        y = y < 0x80 ? (y - 'A' < 26u ? y + 32 : y) : lc(y);
        if (x != y) return x < y ? -1 : 1;
    }
    return (an > bn) - (an < bn);
}
static int st_idx_cmp(const void *pa, const void *pb)
{
    uint32_t a = *(const uint32_t *)pa, b = *(const uint32_t *)pb;
    const struct key *x = &KY[a], *y = &KY[b];
    for (const char *f = sort_fields(sort_st); *f; f++) {
        int c = 0, i;
        switch (*f) {
        case 'D': if (x->cd != y->cd) return x->cd < y->cd ? -1 : 1; continue;
        case 'N': if (x->tn != y->tn) return x->tn < y->tn ? -1 : 1; continue;
        case 'A': {
            int ix = x->n[5] ? 5 : 2, iy = y->n[5] ? 5 : 2;
            c = st_scmp(x->s[ix], x->n[ix], y->s[iy], y->n[iy]);
            break; }
        default:
            i = *f == 'T' ? 0 : *f == 'L' ? 1 : *f == 'R' ? 2 : *f == 'G' ? 3 : 4;
            c = st_scmp(x->s[i], x->n[i], y->s[i], y->n[i]);
        }
        if (c) return c;
    }
    return (a > b) - (a < b);
}

/* The sort orders of the ten indexes, once, before the passes (0x24 keeps 0x23's, as put_index
 * leaves it; the ones without fields are the identity). */
static const int ST_SORTS[10] = { 3, 5, 4, 7, 0x12, 0x23, 0x24, 0x1d, 0x1e, 0x1f };
static int st_orders(void)
{
    for (int si = 0; si < 10; si++) {
        int st = ST_SORTS[si];
        st_order[si] = NULL;
        if (!*sort_fields(st)) continue;
        if (st == 0x24) { st_order[si] = st_order[si - 1]; continue; }
        TNEW(st_order[si], ((size_t)NT + 1) * sizeof *st_order[si]);
        for (uint32_t i = 0; i < (uint32_t)NT; i++) st_order[si][i] = i;
        sort_st = st;
        ls_qsort(st_order[si], NT, sizeof *st_order[si], st_idx_cmp);
    }
    return 0;
}

/* put_index() with the orders of st_orders(). */
static int st_put_index(int si, int st)
{
    uint32_t nj = 0, L = 0, i, *ix = st_order[si];
    int has53 = (st == 3 || st == 5 || st == 4 || st == 7 || st == 0x12 || st == 0x1d);
    int fields = *sort_fields(st) != 0;
#define IX(n) (ix ? ix[n] : (n))
    if (o_mode == O_MEASURE) {
        ON += 4u * (uint32_t)NT + 72u;
        if (!has53) return 0;
        if (!o_nj_have) {
            if (!fields) {
                nj = NT ? 1u : 0u;
            } else {
                for (i = 0; i < (uint32_t)NT; i++) {
                    uint32_t l = letter(&KY[IX(i)], st);
                    if (!i || l != L) { nj++; L = l; }
                }
            }
            o_nj[si] = nj;
        }
        ON += 12u * o_nj[si] + 40u;
        return 0;
    }
    oput("mhod", 4); oput32(24); oput32(4 * NT + 72); oput32(52); oput32(0); oput32(0);
    oput32(st); oput32(NT); oput(NULL, 40);
    for (i = 0; i < (uint32_t)NT; ) {
        uint8_t chunk[256];
        uint32_t k = 0;
        while (i < (uint32_t)NT && k < 64) { p32(chunk + k * 4, IX(i)); i++; k++; }
        oput(chunk, k * 4);
    }
    if (!has53)
        return 0;
    for (i = 0; i < (uint32_t)NT; i++) {
        uint32_t l = letter(&KY[IX(i)], st);
        if (!i || l != L) { nj++; L = l; }
    }
    oput("mhod", 4); oput32(24); oput32(12 * nj + 40); oput32(53); oput32(0); oput32(0);
    oput32(st); oput32(nj); oput(NULL, 8);
    for (i = 0; i < (uint32_t)NT; ) {
        uint32_t j = i;
        uint8_t e[12];
        L = letter(&KY[IX(i)], st);
        while (j < (uint32_t)NT && letter(&KY[IX(j)], st) == L) j++;
        p16(e, L); p16(e + 2, 0); p32(e + 4, i); p32(e + 8, j - i);
        oput(e, 12);
        i = j;
    }
#undef IX
    return 0;
}

/* put_master() reading the old master from the file. */
struct st_mip { uint32_t id, pos, off, len; };
static int st_mip_cmp(const void *a, const void *b)
{
    const struct st_mip *x = a, *y = b;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return (x->pos > y->pos) - (x->pos < y->pos);
}
static int st_put_master(uint32_t pl, uint32_t pll, uint32_t *ix)
{
    const uint8_t *p;
    uint32_t hl, nmh, nit, o, start = ON, kept = 0, i, tl;
    struct st_mip *mp;
    uint8_t tmpl_buf[0x78], *tmpl;
    size_t tsave = t_used;
    if (!(p = st_at(&st_db, pl, 0x14))) return fail("can't read iTunesDB");
    hl = g32(p + 4); nmh = g32(p + 12); nit = g32(p + 16);
    if (hl < 0x14 || hl > pll) return fail("master playlist bad");
    st_copy(&st_db, pl, hl);
    o = hl;
    for (i = 0; i < nmh; i++) {
        uint32_t l;
        if (o + 16 > pll || !(p = st_at(&st_db, pl + o, 16)) || (l = g32(p + 8)) < 16 || l > pll - o)
            return fail("master playlist bad");
        if (g32(p + 12) != 52 && g32(p + 12) != 53) { st_copy(&st_db, pl + o, l); kept++; }
        o += l;
    }
    for (i = 0; i < 10; i++) if (st_put_index((int)i, ST_SORTS[i]) < 0) return -1;
    if (o_mode == O_MEASURE) o_nj_have = 1;
    TNEW(mp, ((size_t)nit + 1) * sizeof *mp);
    for (i = 0; i < nit; i++) {
        uint32_t l;
        if (o + 28 > pll || !(p = st_at(&st_db, pl + o, 28)) || (l = g32(p + 8)) < 28 || l > pll - o)
            { t_used = tsave; return fail("playlist item bad"); }
        mp[i].id = g32(p + 24); mp[i].pos = i; mp[i].off = pl + o; mp[i].len = l;
        o += l;
    }
    tmpl = NULL;
    tl = 0;
    if (nit && mp[0].len <= ST_RD) {
        if (!(p = st_at(&st_db, mp[0].off, mp[0].len)) || !(tmpl = tmem(mp[0].len))) { t_used = tsave; return fail("can't read iTunesDB"); }
        LS_MEMCPY(tmpl, p, mp[0].len);
        tl = mp[0].len;
    } else if (nit) {
        t_used = tsave;
        return fail("playlist item too large");
    }
    if (!tmpl || tl < 0x34 || g32(tmpl + 4) + 28 > tl) {
        LS_MEMSET(tmpl_buf, 0, sizeof tmpl_buf);
        LS_MEMCPY(tmpl_buf, "mhip", 4);
        p32(tmpl_buf + 4, 0x4c); p32(tmpl_buf + 8, 0x78); p32(tmpl_buf + 12, 1);
        p32(tmpl_buf + 0x1c, mac_time(OP->now));
        LS_MEMCPY(tmpl_buf + 0x4c, "mhod", 4);
        p32(tmpl_buf + 0x50, 0x18); p32(tmpl_buf + 0x54, 0x2c); p32(tmpl_buf + 0x58, 100);
        tmpl = tmpl_buf; tl = sizeof tmpl_buf;
    }
    ls_qsort(mp, nit, sizeof *mp, st_mip_cmp);
    {
        uint32_t max_seen_iid = 0;
        for (int t = 0; t < NT; t++) {
            uint32_t id = ST[t].id;
            int lo = 0, hi = (int)nit - 1, found = -1;
            while (lo <= hi) {
                int mid = (lo + hi) / 2;
                if (mp[mid].id <= id) { if (mp[mid].id == id) found = mid; lo = mid + 1; }
                else hi = mid - 1;
            }
            if (found >= 0) {
                uint32_t len = mp[found].len, iid;
                const uint8_t *src;
                int dup;
                if (len > ST_RD || !(src = st_at(&st_db, mp[found].off, len))) { t_used = tsave; return fail("can't read iTunesDB"); }
                iid = g32(src + 20);
                dup = (iid == 0);
                if (!dup && iid <= max_seen_iid) {
                    for (int prev = 0; prev < t && !dup; prev++)
                        if (ix[prev] == iid) dup = 1;
                }
                if (dup) {
                    iid = ++next_item;
                    if (o_mode == O_MEASURE) {
                        oput(NULL, len);
                    } else {
                        size_t t2 = t_used;
                        uint8_t *buf = tmem(len);
                        if (!buf) { OERR = 1; t_used = tsave; return fail("out of memory"); }
                        LS_MEMCPY(buf, src, len);
                        p32(buf + 20, iid);
                        if (len >= g32(buf + 4) + 28)
                            p32(buf + g32(buf + 4) + 24, iid);
                        oput(buf, len);
                        t_used = t2;
                    }
                } else {
                        oput(o_mode == O_MEASURE ? NULL : src, len);
                }
                if (iid > max_seen_iid) max_seen_iid = iid;
                ix[t] = iid;
            } else {
                next_item++;
                if (o_mode == O_MEASURE) {
                    oput(NULL, tl);
                } else {
                    uint8_t sbuf[512], *buf;
                    size_t t2 = t_used;
                    if (!(buf = tl <= sizeof sbuf ? sbuf : tmem(tl))) { OERR = 1; t_used = tsave; return fail("out of memory"); }
                    LS_MEMCPY(buf, tmpl, tl);
                    p32(buf + 20, next_item);
                    p32(buf + 24, id);
                    LS_MEMCPY(buf + 0x2c, ST[t].dbid, 8);
                    p32(buf + g32(buf + 4) + 24, next_item);
                    oput(buf, tl);
                    t_used = t2;
                }
                if (next_item > max_seen_iid) max_seen_iid = next_item;
                ix[t] = next_item;
            }
        }
    }
    ofix32(start + 8, ON - start);
    ofix32(start + 12, kept + 16);
    ofix32(start + 16, NT);
    t_used = tsave;
    return 0;
}

/* put_playlist() with the master (mpl, mpll, as st_put_master's) read from the old file: one of
 * our playlists from an .m3u file, its items made from the master's first one. */
static int st_put_playlist(uint32_t mpl, uint32_t mpll, const struct plf *pl)
{
    const uint8_t *p;
    uint32_t hl, nmh, nit, o, i, start = ON, n16, npl_mhod = 1, tl = 0, toff = 0;
    int nameln = pl->nameln > 255 ? 255 : pl->nameln;
    uint8_t *tmpl = NULL, *buf;
    size_t tsave = t_used;
    if (!(p = st_at(&st_db, mpl, 0x28 <= mpll ? 0x28 : 0x14))) return fail("can't read iTunesDB");
    hl = g32(p + 4); nmh = g32(p + 12); nit = g32(p + 16);
    if (hl < 0x28 || hl > mpll) return fail("master playlist bad");
    if (o_mode == O_MEASURE) {
        oput(NULL, hl);
    } else {
        uint8_t hbuf[0x28];
        LS_MEMCPY(hbuf, p, 0x28);
        hbuf[0x14] = 0; p32(hbuf + 0x0c, 1); p32(hbuf + 0x10, pl->ntix); p32(hbuf + 0x18, mac_time(pl->mtime));
        p32(hbuf + 0x1c, (uint32_t)pl->id); p32(hbuf + 0x20, (uint32_t)(pl->id >> 32));
        oput(hbuf, 0x28);
        st_copy(&st_db, mpl + 0x28, hl - 0x28);
    }
    n16 = u8to16((const uint8_t *)pl->name, nameln, NULL, 0);
    if (o_mode == O_MEASURE) {
        oput(NULL, 40 + n16);
    } else {
        TNEW(buf, 40 + n16 + 8);
        put_mhod(buf, 1, (const uint8_t *)pl->name, nameln, 0);
        oput(buf, 40 + n16);
        t_used = tsave;
    }
    o = hl;
    for (i = 0; i < nmh; i++) {
        uint32_t l;
        if (o + 16 > mpll || !(p = st_at(&st_db, mpl + o, 16)) || (l = g32(p + 8)) < 16 || l > mpll - o)
            return fail("master playlist bad");
        if (g32(p + 12) == 100 || g32(p + 12) == 102) {
            st_copy(&st_db, mpl + o, l);
            npl_mhod++;
        }
        o += l;
    }
    for (i = 0; i < nit; i++) {
        uint32_t l;
        if (o + 28 > mpll || !(p = st_at(&st_db, mpl + o, 28)) || (l = g32(p + 8)) < 28 || l > mpll - o)
            return fail("playlist item bad");
        if (!toff) { toff = mpl + o; tl = l; }
        o += l;
    }
    if (toff && tl > ST_RD) return fail("playlist item too large");   /* as st_put_master */
    if (toff) {
        if (!(p = st_at(&st_db, toff, tl))) return fail("can't read iTunesDB");
        TNEW(tmpl, tl);
        LS_MEMCPY(tmpl, p, tl);
    }
    if (!tmpl || tl < 0x34 || g32(tmpl + 4) + 28 > tl) {
        TNEW(tmpl, 0x78);
        LS_MEMSET(tmpl, 0, 0x78);
        LS_MEMCPY(tmpl, "mhip", 4);
        p32(tmpl + 4, 0x4c); p32(tmpl + 8, 0x78); p32(tmpl + 12, 1);
        p32(tmpl + 0x1c, mac_time(OP->now));
        LS_MEMCPY(tmpl + 0x4c, "mhod", 4);
        p32(tmpl + 0x50, 0x18); p32(tmpl + 0x54, 0x2c); p32(tmpl + 0x58, 100);
        tl = 0x78;
    }
    TNEW(buf, tl);
    for (int k = 0; k < pl->ntix; k++) {
        uint32_t gid = ++next_item;
        const struct st_trk *t = &ST[pl->tix[k]];
        if (o_mode == O_MEASURE) {
            oput(NULL, tl);
            continue;
        }
        LS_MEMCPY(buf, tmpl, tl);
        p32(buf + 0x14, gid);
        p32(buf + 0x18, t->id);
        LS_MEMCPY(buf + 0x2c, t->dbid, 8);
        p32(buf + g32(buf + 4) + 24, gid);
        oput(buf, tl);
    }
    ofix32(start + 8, ON - start);
    ofix32(start + 12, npl_mhod);
    t_used = tsave;
    return 0;
}

/* One track of the new list. */
static void st_put_track(const struct st_trk *t)
{
    if (o_mode == O_MEASURE) { oput(NULL, t->len); return; }
    if (t->old < 0) { st_copy(&st_sp, t->off, t->len); return; }
    {
        const struct st_old *so = &SO[t->old];
        size_t tsave = t_used;
        const uint8_t *e = st_at(&st_db, so->off, so->hl);
        uint8_t hb[0x300], *h = so->hl <= sizeof hb ? hb : tmem(so->hl);
        if (!e || !h) { OERR = 1; fail("can't read iTunesDB"); t_used = tsave; return; }
        LS_MEMCPY(h, e, so->hl);
        st_apply_playcounts(h, t->old);
        if (t->flags & ST_RESTAMP) {
            uint32_t fl = 0;
            if (!(so->flags & SF_REC3)) fl |= LS_F_NOALBUM;
            if (!(so->flags & SF_REC4)) fl |= LS_F_NOARTIST;
            LS_MEMCPY(h + LS_MARK, "FLSY", 4);
            p16(h + LS_MARK + 4, LS_VER); p16(h + LS_MARK + 6, fl); p32(h + LS_MARK + 8, OP->now);
        }
        p32(h + 8, so->hl + so->ml);
        p32(h + 12, so->nm);
        oput(h, so->hl);
        t_used = tsave;
        st_copy(&st_db, so->off + so->hl, so->ml);
    }
}

/* emit_db_body() from the files. */
static int st_emit(uint32_t *ix, const uint8_t *al_used)
{
    uint32_t mhbd_hl = g32(DB + 4);
    ON = 0; FIX_I = 0;
    if (o_mode == O_MEASURE) {
        oput(NULL, mhbd_hl);
    } else {
        uint8_t mh0[0x6c];
        LS_MEMCPY(mh0, DB, 0x6c);
        p16(mh0 + 0x30, 1);
        LS_MEMSET(mh0 + 0x58, 0, 20);              /* unsigned databases only */
        oput(mh0, 0x6c);
        if (mhbd_hl > 0x6c)
            oput(DB + 0x6c, mhbd_hl - 0x6c);
    }
    for (int s = 0; s < NS; s++) {
        uint32_t start = ON;
        oput(S[s].h, S[s].hl);
        if (S[s].type == 1) {
            oput("mhlt", 4); oput32(92); oput32(NT); oput(NULL, 80);
            for (int t = 0; t < NT && !OERR; t++) {
                if (st_tick && o_mode == O_WRITE && !(t & 255)) st_tick((uint32_t)t, (uint32_t)NT);
                st_put_track(&ST[t]);
            }
        } else if (S[s].type == 4) {
            const uint8_t *b = S[s].b;
            uint32_t lstart = ON, n = 0;
            oput(b, g32(b + 4));
            for (int a = 0; a < NAL; a++) {
                if (al_used[a]) { oput(AL[a].p, AL[a].len); n++; }
            }
            ofix32(lstart + 8, n);
        } else if (S[s].type == 2 || S[s].type == 3) {
            const uint8_t *p;
            uint32_t hl, n, o, kept = 0, lstart = ON, bl = S[s].bl, b = S_off[s], moff = 0, mlen = 0;
            if (bl < 12 || !(p = st_at(&st_db, b, 12))) return fail("playlist list bad");
            hl = g32(p + 4); n = g32(p + 8); o = hl;
            if (hl > bl) return fail("playlist list bad");
            next_item = item_base;
            st_copy(&st_db, b, hl);
            for (uint32_t i = 0; i < n; i++) {
                uint32_t l;
                uint8_t pl[0x28];
                if (o + 24 > bl || !(p = st_at(&st_db, b + o, o + 0x28 <= bl ? 0x28 : 24)) || (l = g32(p + 8)) < 24 || l > bl - o)
                    return fail("playlist bad");
                LS_MEMCPY(pl, p, o + 0x28 <= bl ? 0x28 : 24);
                if (st_is_master(pl)) {
                    if (st_put_master(b + o, l, ix) < 0) return -1;
                    moff = b + o; mlen = l;
                    kept++;
                }
                else if (l >= 0x28 && pl[0x1c + 7] == PL_TAG) { /* ours from last time: rebuilt below */ }
                else { st_copy(&st_db, b + o, l); kept++; }
                o += l;
            }
            if (moff)
                for (int i = 0; i < NPL; i++) { if (st_put_playlist(moff, mlen, &PL[i]) < 0) return -1; kept++; }
            ofix32(lstart + 8, kept);
        } else {
            st_copy(&st_db, S_off[s], S[s].bl);
        }
        ofix32(start + 8, ON - start);
        if (OERR) return -1;
    }
    if (ALS < 0 && NAL > 0) {
        uint32_t start = ON, lstart, n = 0;
        oput("mhsd", 4); oput32(0x60); oput32(0); oput32(4); oput(NULL, 0x60 - 16);
        lstart = ON;
        oput("mhla", 4); oput32(0x5c); oput32(0); oput(NULL, 0x5c - 12);
        for (int a = 0; a < NAL; a++) {
            if (al_used[a]) { oput(AL[a].p, AL[a].len); n++; }
        }
        ofix32(lstart + 8, n);
        ofix32(start + 8, ON - start);
        ofix32(20, (uint32_t)(NS + 1));
    }
    ofix32(8, ON);
    return OERR ? -1 : 0;
}

static int st_open_rd(struct st_rd *r, const char *path)
{
    long n;
    r->pos = r->len = 0;
    if ((r->fd = ls_open_r(path)) < 0) return -1;
    n = ls_fsize(r->fd);
    if (n < 0) { ls_close(r->fd); r->fd = -1; return -1; }
    r->size = (uint32_t)n;
    return 0;
}
static void st_close_rd(struct st_rd *r)
{
    if (r->fd >= 0) ls_close(r->fd);
    r->fd = -1;
}

/* ---- playlists: pl_resolve() with the tracks on the drive ----
 * libsync keeps every track's location key to match the .m3u lines against; here each track keeps
 * a 64-bit hash of its key (8 bytes a track), read from its location record in the old file or the
 * spill file, and a line matches the first track (in id order) whose hash equals its key's. Keys
 * that differ with equal hashes are the only way the two could part (about 1 in 10^10 at 30,000
 * tracks). */
static uint64_t st_khash(const uint16_t *k, int n)
{
    uint64_t h = 14695981039346656037ULL;
    for (int i = 0; i < n; i++) { h ^= k[i]; h *= 1099511628211ULL; }
    return h;
}

/* mhod_find(.., 2, ..) over a track's mhods (ml bytes of the file at off): 1 with the location's
 * key hash in *h, 0 none (or too long to match a line), -1 a read error. kb holds kcap units. */
static int st_loc_hash(struct st_rd *rd, uint32_t off, uint32_t ml, uint16_t *kb, uint32_t kcap, uint64_t *h)
{
    uint32_t o = 0;
    while (o + 40 <= ml) {
        const uint8_t *p = st_at(rd, off + o, 40);
        uint32_t l, sl;
        if (!p) return -1;
        l = g32(p + 8);
        if (l < 24 || o + l > ml) break;
        if (g32(p + 12) == 2) {
            sl = g32(p + 28);
            if (l < 40 || 40 + sl > l) break;
            if (sl / 2 > kcap) return 0;              /* longer than any line's key */
            if (!sl) { *h = st_khash(kb, 0); return 1; }
            if (!(p = st_at(rd, off + o + 40, sl))) return -1;
            *h = st_khash(kb, loc_key(p, sl, kb));
            return 1;
        }
        o += l;
    }
    return 0;
}

static int st_pl_resolve(const char *spill)
{
    uint32_t cap = 64, mask, *tab;
    uint64_t *hk;
    uint16_t *kb, *tix_tmp;
    uint8_t *u16, *buf;
    char *path;
    size_t tsave = t_used;
    if (!NPL) return 0;
    while (cap < 2 * (uint32_t)NT + 2) cap <<= 1;
    mask = cap - 1;
    TNEW(tab, cap * sizeof *tab);
    TNEW(hk, ((size_t)NT + 1) * sizeof *hk);
    TNEW(kb, 4 * PATHMAX);
    for (uint32_t j = 0; j < cap; j++) tab[j] = 0xffffffffu;
    st_db.fd = st_sp.fd = -1;
    TNEW(st_db.buf, ST_RD);
    TNEW(st_sp.buf, ST_RD);
    if (st_open_rd(&st_db, OP->db_in ? OP->db_in : dbp) < 0) { t_used = tsave; return fail("can't reopen iTunesDB"); }
    if (st_spill_len && st_open_rd(&st_sp, spill) < 0) { st_close_rd(&st_db); t_used = tsave; return fail("can't read the spill file"); }
    for (int t = 0; t < NT; t++) {
        int k;
        if (ST[t].old >= 0) {
            const struct st_old *so = &SO[ST[t].old];
            k = st_loc_hash(&st_db, so->off + so->hl, so->ml, kb, 2 * PATHMAX, &hk[t]);
        } else {
            const uint8_t *e = ST[t].len >= 12 ? st_at(&st_sp, ST[t].off, 12) : NULL;
            uint32_t hl = e ? g32(e + 4) : 0;
            k = !e ? -1 : hl > ST[t].len ? 0 : st_loc_hash(&st_sp, ST[t].off + hl, ST[t].len - hl, kb, 2 * PATHMAX, &hk[t]);
        }
        if (k < 0) {
            st_close_rd(&st_db); st_close_rd(&st_sp);
            t_used = tsave;
            return fail("can't read iTunesDB");
        }
        if (!k) continue;
        for (uint32_t h = (uint32_t)hk[t] & mask; ; h = (h + 1) & mask)
            if (tab[h] == 0xffffffffu) { tab[h] = (uint32_t)t; break; }
    }
    st_close_rd(&st_db);
    st_close_rd(&st_sp);
    /* the lines, as pl_resolve() reads them (its line buffer in the scratch, not on the stack) */
    TNEW(u16, 4 * PATHMAX); TNEW(buf, PLBUF); TNEW(path, PATHMAX);
    TNEW(tix_tmp, 4096 * sizeof *tix_tmp);
    for (int i = 0; i < NPL; i++) {
        char *line;
        long n, p;
        int fd;
        PL[i].tix = 0; PL[i].ntix = 0;
        LS_SNPRINTF(g_path, sizeof g_path, "%s%s", OP->root, PL[i].path);
        if ((fd = ls_open_r(g_path)) < 0) continue;
        n = ls_read(fd, buf, PLBUF - 1); ls_close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        p = 0;
        if (n >= 3 && buf[0] == 0xef && buf[1] == 0xbb && buf[2] == 0xbf) p = 3;
        while (p < n) {
            long e = p, q;
            int len = 0, kn;
            uint64_t h;
            while (e < n && buf[e] != '\n') e++;
            line = (char *)buf + p; q = e;
            while (q > p && (buf[q - 1] == '\r' || buf[q - 1] == ' ')) q--;
            if (q > p && line[0] == '#') {
                if (q - p > 10 && !LS_MEMCMP(line, "#PLAYLIST:", 10)) {
                    char *nm = amem(q - p - 10 + 1);
                    if (nm) { LS_MEMCPY(nm, line + 10, q - p - 10); nm[q - p - 10] = 0; PL[i].name = nm; PL[i].nameln = (int)(q - p - 10); }
                }
                p = e + 1; continue;
            }
            if (q == p) { p = e + 1; continue; }
            if (q - p >= 7 && !LS_MEMCMP(line, "/<HDD0>", 7)) { line += 7; }
            if (line[0] != '/' && line[0] != '\\') { LS_MEMCPY(path, "/Music/", 7); len = 7; }
            for (long k = 0; line + k < (char *)buf + q && len < PATHMAX - 1; k++) path[len++] = line[k] == '\\' ? '/' : line[k];
            path[len] = 0;
            kn = loc_key(u16, u8to16((const uint8_t *)path, len, u16, 1), kb);
            h = st_khash(kb, kn);
            for (uint32_t j = (uint32_t)h & mask; tab[j] != 0xffffffffu; j = (j + 1) & mask)
                if (hk[tab[j]] == h) { if (PL[i].ntix < 4096) tix_tmp[PL[i].ntix++] = (uint16_t)tab[j]; break; }
            p = e + 1;
        }
        if (PL[i].ntix > 0) {
            NEW(PL[i].tix, (size_t)PL[i].ntix * sizeof *PL[i].tix);
            LS_MEMCPY(PL[i].tix, tix_tmp, (size_t)PL[i].ntix * sizeof *PL[i].tix);
        }
    }
    t_used = tsave;
    return 0;
}

/* build_db() from the files. */
static int st_build_db(const char *out_path, const char *spill)
{
    uint32_t *ix, total_len;
    uint8_t *al_used;
    size_t tsave = t_used, vsz, avail;
    int rc = -1;

    TNEW(KY, ((size_t)NT + 1) * sizeof *KY);
    TNEW(ix, ((size_t)NT + 1) * sizeof *ix);
    TNEW(FIX, MAXFIX * sizeof *FIX);
    TNEW(al_used, (size_t)NAL + 1);
    LS_MEMSET(al_used, 0, (size_t)NAL + 1);
    if (NAL > 0) {
        size_t tmap = t_used;
        struct aid_map *am;
        TNEW(am, ((size_t)NAL + 1) * sizeof *am);
        for (int a = 0; a < NAL; a++) { am[a].id = AL[a].id; am[a].idx = a; }
        ls_qsort(am, (size_t)NAL, sizeof *am, aid_map_cmp);
        for (int t = 0; t < NT; t++) {
            uint32_t aid = ST[t].aid;
            int lo = 0, hi = NAL;
            while (lo < hi) {
                int mid = (lo + hi) / 2;
                if (am[mid].id < aid) lo = mid + 1; else hi = mid;
            }
            while (lo < NAL && am[lo].id == aid) { al_used[am[lo].idx] = 1; lo++; }
        }
        t_used = tmap;
    }
    for (int t = 0; t < NT; t++) KY[t] = *ST[t].k;
    {
        /* ls_verify's id and dbid rules, checked here too: a database too large for ls_verify
           would otherwise go unchecked, and vsync's retry looks for "duplicate dbid" */
        size_t tv = t_used;
        uint64_t *d;
        for (int t = 1; t < NT; t++)
            if (ST[t].id == ST[t - 1].id) { t_used = tsave; return fail("verify: duplicate track id"); }
        TNEW(d, ((size_t)NT + 1) * 8);
        for (int t = 0; t < NT; t++) d[t] = g64(ST[t].dbid);
        ls_qsort(d, (size_t)NT, 8, u64cmp);
        for (int t = 1; t < NT; t++)
            if (d[t] && d[t] == d[t - 1]) { t_used = tsave; return fail("verify: duplicate dbid"); }
        t_used = tv;
    }
    if (st_orders() < 0) { t_used = tsave; return -1; }

    st_db.fd = st_sp.fd = -1;
    TNEW(st_db.buf, ST_RD);
    TNEW(st_sp.buf, ST_RD);
    if (st_open_rd(&st_db, OP->db_in ? OP->db_in : dbp) < 0) { t_used = tsave; return fail("can't reopen iTunesDB"); }
    if (st_spill_len && st_open_rd(&st_sp, spill) < 0) { st_close_rd(&st_db); t_used = tsave; return fail("can't read the spill file"); }

    o_mode = O_MEASURE; NFIX = 0; OERR = 0; o_nj_have = 0;
    if (st_emit(ix, al_used) < 0) {
        if (!R->msg[0]) fail("too many playlists/sections");
        goto out;
    }
    total_len = ON;
    ls_qsort(FIX, NFIX, sizeof *FIX, fixup_cmp);
    LS_MEMSET(o_hash, 0, sizeof o_hash);
    if (!out_path) {
        R->verified = 1;
        rc = 0;
        goto out;
    }
    avail = m_size - m_used - t_used;
    o_wcap = avail >= 65536u ? 65536u : (avail >= 16384u ? 16384u : 4096u);
    if (!(o_wbuf = tmem(o_wcap))) { fail("out of memory"); goto out; }
    o_wfd = ls_open_w(out_path);
    if (o_wfd < 0) { fail("can't create new iTunesDB"); goto out; }
    o_mode = O_WRITE; o_wused = 0; OERR = 0;
    if (st_emit(ix, al_used) < 0) {
        ls_close(o_wfd);
        ls_remove(out_path);
        fail("can't write new iTunesDB");
        goto out;
    }
    ow_flush();
    if (ls_close(o_wfd) < 0 || OERR || ON != total_len) {
        ls_remove(out_path);
        fail("can't write new iTunesDB");
        goto out;
    }
    st_close_rd(&st_db);
    st_close_rd(&st_sp);
    if (verify_stream(out_path, total_len, NULL) < 0) goto out;
    vsz = 64 * 1024 + 48 * (size_t)(NT + NAL + 1);
    avail = m_size - m_used - t_used;
    if ((size_t)total_len + vsz + 64 <= avail) {
        size_t tvsave = t_used;
        uint8_t *img = tmem(total_len);
        uint8_t *vscratch = tmem(vsz);
        int vfd = (img && vscratch) ? ls_open_r(out_path) : -1;
        if (vfd >= 0) {
            int ok = (ls_read(vfd, img, (long)total_len) == (long)total_len);
            ls_close(vfd);
            if (!ok || ls_verify(img, total_len, NULL, tmpl_hl >= LS_MARK + 16, R->skipped, NPL,
                                 vscratch, vsz, R->msg, sizeof R->msg) < 0)
                goto out;
        }
        t_used = tvsave;
    }
    R->verified = 1;
    rc = 0;
out:
    st_close_rd(&st_db);
    st_close_rd(&st_sp);
    t_used = tsave;
    return rc;
}

/* ls_sync(), step for step, with the database on the drive. */
static int st_sync(const struct ls_opts *o, struct ls_result *r, const char *spill)
{
    int i, nflac_old = 0, nours_old = 0, todo = 0, done = 0, unordered = 0;
    void *tv;
    uint32_t next_id = 0;
    long n;
    size_t tsave_scan, tsave0, tsave_tag, avail;
    const char *out_path;

    trust_unmarked = state_current(stp);

    /* A replace cut short (new file complete, old one moved away) is finished first. */
    st_db.fd = ls_open_r(dbp);
    if (st_db.fd < 0 && !o->db_out && !o->dry && ls_rename(tmp, dbp) == 0) st_db.fd = ls_open_r(dbp);
    if (st_db.fd < 0) return fail("no iTunesDB");
    if (!o->db_out && !o->dry) ls_remove(tmp);
    ls_remove(spill);
    n = ls_fsize(st_db.fd);
    if (n < 0x100 || n > 256L * 1024 * 1024) return fail("iTunesDB size bad");
    DBN = (uint32_t)n;
    st_db.size = DBN; st_db.pos = st_db.len = 0;

    /* The scan comes before the first pass (ls_sync reads the database first; neither depends
       on the other), so an unchanged listing can stop here without reading the database. */
    {
        int music;
        tsave_scan = t_used;
        TNEW(DE, MAXDE * sizeof *DE);
        ls_status("Scanning /Music");
        LS_SNPRINTF(g_path, sizeof g_path, "%s/Music", o->root);
        if ((music = (tv = ls_opendir(g_path)) != NULL)) {
            ls_closedir(tv);
            LS_SNPRINTF(g_rel, sizeof g_rel, "/Music");
            g_video = 0;
            if (scan(6, 0) < 0) return -1;
        }
        r->flacs = NF;
        LS_SNPRINTF(g_path, sizeof g_path, "%s/TV Shows", o->root);
        if ((tv = ls_opendir(g_path))) {
            ls_closedir(tv);
            return fail("TV Shows need ls_sync");
        }
        r->videos = 0;
        /* the playlists before the unchanged check too: a device build's fingerprint of the
           listing then covers /Playlists, so a changed .m3u alone is not taken for no change */
        if (pl_scan() < 0) return -1;
        t_used = tsave_scan;
        DE = 0;
        if (compact_files() < 0) return -1;
        if (st_unchanged && st_unchanged()) {
            r->kept = NF;
            return 0;
        }

        /* first pass; the window and the location keys (tmem) go after the matching */
        tsave0 = t_used;
        TNEW(st_db.buf, ST_RD);
        if (st_parse() < 0) return -1;
        for (i = 0; i < NOT; i++) {
            if (SO[i].id > next_id) next_id = SO[i].id;
            if (OT[i].ours && SO[i].type != M4V_TYPE) nflac_old++;
            if (OT[i].ours) nours_old++;
        }
        r_ctr = next_id;
        if (!music && nflac_old > 0) return fail("can't open /Music");
    }

    if (!r->flacs && nflac_old) {
        /* An empty or missing /Music is more likely a read failure than an intent to drop the library. */
        LS_SNPRINTF(r->msg, sizeof r->msg, "no .flac files found, keeping %d tracks", nflac_old);
        return -1;
    }
    if (load_albums() < 0) return -1;
    if (st_match_files() < 0) return -1;
    t_used = tsave0;
    TNEW(st_db.buf, ST_RD);
    st_db.len = 0;

    /* the tag buffer, as ls_sync takes it before match_renames */
    tsave_tag = t_used;
    avail = m_size - m_used - t_used;
    if (avail >= (size_t)TAGLIM + (256u << 10)) tagbuf_cap = TAGLIM;
    else if (avail >= (256u << 10) + (64u << 10)) tagbuf_cap = 256u << 10;
    else tagbuf_cap = 64u << 10;
    TNEW(tagbuf, tagbuf_cap);
    {
        size_t tsave_rn = t_used;
        if (st_load_removed() < 0) return -1;
        if (match_renames() < 0) return -1;
        t_used = tsave_rn;
    }
    {
        int unmarked = 0;
        for (int f = 0; f < NF; f++) {
            const struct st_old *t = F[f].old >= 0 ? &SO[F[f].old] : NULL;
            if (!t || F[f].renamed) todo++;
            else if (t->size != F[f].size || t->mtime != mac_time(F[f].mtime)) todo++;
            else if (t->flags & SF_REBUILD) todo++;
            else if (t->flags & SF_UNMARKED) unmarked++;
        }
        r->removed = nours_old;
        for (i = 0; i < NOT; i++) if (OT[i].used) r->removed--;
        pl_changed = st_pl_changed;
        /* a list not in ascending id order is rewritten even when no file changed */
        for (i = 1; i < NOT; i++) if (SO[i].id <= SO[i - 1].id) { unordered = 1; break; }
        if (!todo && !r->removed && !pl_changed && !unordered) {
            r->kept = NF;
            r->tracks = NOT;
            r->musicapp = unmarked;
            if (!unmarked && !trust_unmarked && !o->db_out && !o->dry) state_write(stp);
            return 0;
        }
    }

    g_unsigned_db = is_zero20(DB + 0x58);
    if (!g_unsigned_db) return fail("signed databases need ls_sync");
    if (!o->db_out)
        r->playcounts = st_load_playcounts(pcp);

    NEW(ST, ((size_t)NOT + NF + 1) * sizeof *ST);
    TNEW(st_spbuf, ST_RD);
    st_spused = 0;
    if ((st_spfd = ls_open_w(spill)) < 0) return fail("can't create the spill file");

    for (i = 0; i < NOT; i++)
        if (!OT[i].ours) st_from_old(&ST[NT++], i, 0);
    for (int f = 0; f < NF; f++) {
        int oi = F[f].old, rc;
        const struct st_old *so = oi >= 0 ? &SO[oi] : NULL;
        int same = so && !F[f].renamed && so->size == F[f].size && so->mtime == mac_time(F[f].mtime);
        struct trk oldt;
        size_t tsave = t_used;
        if (same && !(so->flags & SF_REBUILD)) {
            uint32_t fl = 0, mflags = so->mflags;
            int marked = (so->flags & SF_MARKER) != 0;
            if (so->flags & SF_UNMARKED) {      /* restamp() */
                fl = ST_RESTAMP;
                r->musicapp++;
                marked = 1;
                mflags = 0;
                if (!(so->flags & SF_REC3)) mflags |= LS_F_NOALBUM;
                if (!(so->flags & SF_REC4)) mflags |= LS_F_NOARTIST;
            }
            st_from_old(&ST[NT++], oi, fl);
            r->kept++;
            if (marked && (mflags & LS_F_NOALBUM)) r->noalbum++;
            continue;
        }
        if (!(done++ & 7)) {
            char m[48];
            LS_SNPRINTF(m, sizeof m, "Reading tags %d/%d", done, todo);
            ls_status(m);
        }
        if (so) {
            oldt = OT[oi];
            oldt.hl = so->hl;
            if (!(oldt.h = st_old_header(oi))) return fail("can't read iTunesDB");
        }
        rc = st_make(&F[f], so ? so->id : next_id + 1, so ? &oldt : NULL, &ST[NT]);
        t_used = tsave;
        if (rc < 0) return -1;
        if (!rc) {
            /* not readable now: an entry it already had stays as it was */
            r->skipped++;
            if (st_skip) st_skip(F[f].path);
#if defined(VS_NATIVE_FLAC) && VS_NATIVE_FLAC
            /* Never retain a now-unsupported FLAC's stale playable entry. */
            if (has_ext(F[f].path, ".flac")) {
                if (so) r->removed++;
                continue;
            }
#endif
            if (so) { st_from_old(&ST[NT++], oi, 0); r->kept++; }
            continue;
        }
        NT++;
        if (!so) { r->added++; next_id++; }
        else if (F[f].renamed) r->renamed++;
        else if (same) r->migrated++;
        else r->updated++;
    }
    st_close_rd(&st_db);
    if (st_spill_flush() < 0 || ls_close(st_spfd) < 0) { st_spfd = -1; return fail("can't write the spill file"); }
    st_spfd = -1;
    t_used = tsave_tag;
    tagbuf = 0;

    r->tracks = NT;
    if (!r->added && !r->updated && !r->renamed && !r->migrated && !r->removed && !pl_changed && !unordered)
        return 0;   /* only unreadable files differed: nothing to write */
    if (unordered) r->reordered = 1;
    ls_qsort(ST, NT, sizeof *ST, st_trk_cmp);
    if (st_pl_resolve(spill) < 0) return -1;
    r->playlists = NPL;
    ls_status("Writing iTunesDB");
    out_path = o->dry ? NULL : (o->db_out ? o->db_out : tmp);
    if (st_build_db(out_path, spill) < 0) {
        if (out_path && !o->db_out) ls_remove(out_path);
        return -1;
    }
    if (o->dry) return 0;
    if (!o->db_out) {
        ls_remove(bak);
        if (ls_rename(dbp, bak) < 0) { ls_remove(tmp); return fail("can't move the old iTunesDB"); }
        if (ls_rename(tmp, dbp) < 0) { ls_rename(bak, dbp); return fail("can't put the new iTunesDB in place"); }
        if (r->playcounts) ls_remove(pcp);
        if (!trust_unmarked) state_write(stp);
    }
    r->wrote = 1;
    return 0;
}

int ls_sync_stream(const struct ls_opts *o, void *mem, size_t memsz, struct ls_result *r)
{
    static char spill[PATHMAX];
    int rc;
    LS_MEMSET(r, 0, sizeof *r);
    R = r; OP = o;
    m_base = mem; m_used = 0; m_size = memsz & ~(size_t)7;
    LS_MEMCPY(r_seed, o->seed, 8); r_ctr = 0;
    NT = NOT = NAL = NF = DET = NPL = 0; AL = 0; OT = 0; FC0 = FCL = 0; t_used = 0; ON = 0;
    DE = 0; tagbuf = 0; tagbuf_cap = 0; SO = 0; ST = 0; st_pc = 0; st_spill_len = 0;
    st_db.fd = st_sp.fd = st_spfd = -1;
    if (o->full) return fail("full mode needs ls_sync");
    if (o->db_in) LS_SNPRINTF(dbp, sizeof dbp, "%s", o->db_in);
    else LS_SNPRINTF(dbp, sizeof dbp, "%s/iPod_Control/iTunes/iTunesDB", o->root);
    LS_SNPRINTF(tmp, sizeof tmp, "%s.new", dbp);
    LS_SNPRINTF(bak, sizeof bak, "%s.old", dbp);
    LS_SNPRINTF(pcp, sizeof pcp, "%s/iPod_Control/iTunes/Play Counts", o->root);
    LS_SNPRINTF(stp, sizeof stp, "%s/Revision/Data/Extensions/foldersync/libsync.state", o->root);
    LS_SNPRINTF(spill, sizeof spill, "%s%s", o->root, ST_SPILL);
    rc = st_sync(o, r, spill);
    st_close_rd(&st_db);
    st_close_rd(&st_sp);
    if (st_spfd >= 0) ls_close(st_spfd);
    st_spfd = -1;
    ls_remove(spill);
    return rc;
}