/* A drive that fills up during a backup (critique 0.21.0, 39): each copy
 * that cannot be written says why, not only "cannot copy ... to the
 * drive". The drive is a small tmpfs, which takes mounting: as root on
 * Linux only, and skipped elsewhere. The backup is told the drive has
 * plenty of room (bd_test_free_bytes), as when another program fills it
 * while the backup runs. */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef __linux__
int main(void)
{
    printf("skipped: needs Linux\n");
    return 0;
}
#else
#include <sys/mount.h>
#include <unistd.h>

static int failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                        \
        }                                                                      \
    } while (0)

#define REQUIRE_OK(expr, cat)                                                  \
    do {                                                                       \
        bd_status _s = (expr);                                                 \
        if (_s != BD_OK) {                                                     \
            fprintf(stderr, "%s:%d: %s -> %s: %s\n", __FILE__, __LINE__, #expr, \
                    bd_status_name(_s), (cat) ? bd_catalog_error(cat) : bd_open_error()); \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

typedef struct { int failed_lines, with_reason; } lines;

static void log_cb(void *ctx, const char *msg)
{
    lines *l = ctx;
    if (strncmp(msg, "cannot copy ", 12) && strncmp(msg, "cannot write the copy of ", 25)) return;
    printf("  %s\n", msg);
    l->failed_lines++;
    if (strstr(msg, ": the disk is full")) l->with_reason++;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37], base[1024], src[1100], drv[1100], db[1100];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-drive-fills-%.8s", tmp, id);
    snprintf(src, sizeof(src), "%s/src", base);
    snprintf(drv, sizeof(drv), "%s/drive", base);
    snprintf(db, sizeof(db), "%s/db.brodalf", base);
    bd_mkdirs(src);
    bd_mkdirs(drv);
    if (geteuid() != 0 || mount("tmpfs", drv, "tmpfs", 0, "size=1m") != 0) {
        printf("skipped: cannot mount a small tmpfs here (needs root)\n");
        return 0;
    }
    /* 8 files of 300 KB: two or three fit in 1 MB. */
    char *data = malloc(300 * 1024);
    if (!data) return 1;
    for (int i = 0; i < 8; i++) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/f%d.bin", src, i);
        for (int k = 0; k < 300 * 1024; k++) data[k] = (char)(k * 31 + i * 7);
        FILE *f = fopen(path, "wb");
        if (!f || fwrite(data, 1, 300 * 1024, f) != 300 * 1024) return 1;
        fclose(f);
    }
    free(data);
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(db, &cat), NULL);
    int64_t sid, mid;
    REQUIRE_OK(bd_source_add(cat, src, &sid), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, NULL, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, drv, "Tiny", 0, &mid), cat);
    lines l = {0, 0};
    bd_backup_stats bs;
    bd_test_free_bytes = (int64_t)1024 * 1024 * 1024;
    bd_status s = bd_backup(cat, mid, 0, &bs, log_cb, &l);
    bd_test_free_bytes = -1;
    printf("backup: %s, %lld copied, %lld failed\n", bd_status_name(s), (long long)bs.files_copied, (long long)bs.files_failed);
    CHECK(bs.files_failed > 0);
    CHECK(l.failed_lines > 0);
    /* 0.21.0: "cannot copy .../f3.bin to the drive", with no reason. */
    CHECK(l.with_reason == l.failed_lines);
    bd_catalog_close(cat);
    umount(drv);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all drive-fills checks passed\n");
    return 0;
}
#endif
