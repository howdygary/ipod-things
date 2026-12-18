/* SPDX-License-Identifier: GPL-3.0-only */
/* Host build of the GaryOS photo sync (vphoto.c) on a folder laid out like the iPod's drive:
 * ROOT/Photos/... with Apple's Photos/Photo Database and Photos/Thumbs beside the albums.
 *   host-photo ROOT [--mem BYTES] [--check FILE] [--hold] [--hold-after N]
 * --mem limits the scratch as the iPod's heap does (default 16 MiB); --check reads the last run's
 * start check from FILE when it is there and writes this run's to it; --hold has Hold on from the
 * start, --hold-after N switches it on after N photos. Prints the run's result as JSON.
 * Build: clang host_photo.c ../vphoto.c ../foldersync/rbjpeg.c ../foldersync/dither565.c */
#include "host_port.h"
#include "../vphoto.h"

static long hold_after = -1, hold_calls;
static size_t host_peak_dummy;

int vp_open_rw(const char *path) { return open(path, O_RDWR | O_BINARY); }
int vp_stat(const char *path, uint32_t *size, uint32_t *mtime)
{
    struct stat st;
    if (stat(path, &st)) return -1;
    if (S_ISDIR(st.st_mode)) return 1;
    if (size) *size = (uint32_t)st.st_size;
    if (mtime) *mtime = (uint32_t)st.st_mtime;
    return 0;
}
int vp_mkdir(const char *path) { return MKDIR(path); }
uint32_t vp_usec(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u);
}
int vp_hold(void)
{
    hold_calls++;
    return hold_after >= 0 && hold_calls - 1 >= hold_after;
}
void vp_listing(int on) { (void)on; }
void vp_progress(uint32_t done, uint32_t total, uint32_t secs_left)
{
    if (getenv("HOST_STATUS")) fprintf(stderr, "%8.3f s  Adding photos %u/%u, %u s left\n", (double)clock() / CLOCKS_PER_SEC, done, total, secs_left);
}

static void json_str(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') printf("\\%c", *s);
        else if ((unsigned char)*s < 0x20) printf("\\u%04x", *s);
        else putchar(*s);
    }
    putchar('"');
}

int main(int argc, char **argv)
{
    static const char *const why[VP_SKIP_N] = { "heic", "png", "progressive", "other", "large", "damaged", "limit" };
    struct vp_result r;
    struct vp_check last, now;
    const char *root = NULL, *check = NULL;
    size_t mem = 16u << 20;
    int i, rc, have_last = 0;
    void *buf;
    FILE *f;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mem") && i + 1 < argc) mem = (size_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--check") && i + 1 < argc) check = argv[++i];
        else if (!strcmp(argv[i], "--hold")) hold_after = 0;
        else if (!strcmp(argv[i], "--hold-after") && i + 1 < argc) hold_after = strtol(argv[++i], NULL, 0);
        else if (!root) root = argv[i];
        else { fprintf(stderr, "usage: host-photo ROOT [--mem BYTES] [--check FILE] [--hold] [--hold-after N]\n"); return 2; }
    }
    if (!root) { fprintf(stderr, "usage: host-photo ROOT [--mem BYTES] [--check FILE] [--hold] [--hold-after N]\n"); return 2; }
    if (check && (f = fopen(check, "rb"))) {
        have_last = fread(&last, sizeof last, 1, f) == 1;
        fclose(f);
    }
    if (!(buf = malloc(mem))) { perror("malloc"); return 1; }
    rc = vp_sync(root, buf, mem, have_last ? &last : NULL, &now, &r);
    free(buf);
    if (rc == 0 && check && (f = fopen(check, "wb"))) {
        fwrite(&now, sizeof now, 1, f);
        fclose(f);
    }
    (void)host_peak_dummy;
    printf("{\"rc\":%d,\"photos\":%d,\"albums\":%d,\"library\":%d,\"ours\":%d,\"kept\":%d,\"added\":%d,\"updated\":%d,"
           "\"moved\":%d,\"removed\":%d,\"repaired\":%d,\"foreign\":%d,\"postponed\":%d,\"held\":%d,\"listed\":%d,"
           "\"wrote\":%d,\"commits\":%d,\"recovered\":%d,\"dbBytes\":%u,\"slots\":%u,\"peak\":%u,\"decoded\":%u,"
           "\"decodeUsec\":%u,\"maxDecodeUsec\":%u,\"listUsec\":%u,\"usec\":%u,\"msg\":",
           rc, r.photos, r.albums, r.library, r.ours, r.kept, r.added, r.updated, r.moved, r.removed, r.repaired, r.foreign,
           r.postponed, r.held, r.listed, r.wrote, r.commits, r.recovered, r.db_bytes, r.slots, r.peak, r.decoded,
           r.decode_usec, r.max_decode_usec, r.list_usec, r.usec);
    json_str(r.msg);
    printf(",\"skipped\":{");
    for (i = 0; i < VP_SKIP_N; i++) printf("%s\"%s\":%d", i ? "," : "", why[i], r.skipped[i]);
    printf("},\"names\":[");
    for (i = 0; i < r.names; i++) {
        printf("%s{\"path\":", i ? "," : "");
        json_str(r.name[i]);
        printf(",\"why\":\"%s\"}", why[r.reason[i]]);
    }
    printf("],\"check\":{\"fp\":\"%08x%08x\",\"entries\":%u,\"dbSize\":%u,\"thumbs\":%u,\"pending\":%u,\"ours\":%u,\"library\":%u}}\n",
           now.fp_hi, now.fp_lo, now.entries, now.db_size, now.thumbs, now.pending, now.ours, now.library);
    return rc ? 1 : 0;
}
