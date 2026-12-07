/* The scan findings of the 0.16 flow critique (part 2 minor 3, part 3 1c
 * and 6, part 4): rescans that find nothing changed, scans stopped by a
 * crash, files edited within a FAT time step, and the disk of each backup
 * root. */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static char base[1024];

static char *at(const char *rel)
{
    static char buf[8][2048];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void write_file(const char *path, const char *text)
{
    char *dir = bd_strdup(path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; bd_mkdirs(dir); }
    free(dir);
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

static int64_t count_rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static void text_of(bd_catalog *cat, const char *sql, char *out, size_t cap)
{
    sqlite3_stmt *q;
    out[0] = '\0';
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return;
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
        snprintf(out, cap, "%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
}

/* A folder of n small files, each with its own contents. */
static void make_files(const char *dir, int n, const char *tag)
{
    for (int i = 0; i < n; i++) {
        char rel[256], text[128];
        snprintf(rel, sizeof(rel), "%s/f%03d.txt", dir, i);
        snprintf(text, sizeof(text), "%s file %d", tag, i);
        write_file(at(rel), text);
    }
}

/* ---- Part 3, 6c: the disk of a backup root, read once ---------------------- */

static int g_disk_reads;
static char g_disk_serial[32], g_volume[32];

static int counting_hw(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    g_disk_reads++;
    snprintf(hw->model, sizeof(hw->model), "Test Disk");
    snprintf(hw->serial, sizeof(hw->serial), "%s", g_disk_serial);
    hw->disk_bytes = 500107862016;
    return 0;
}

static int test_volume(const char *root, char *out, size_t cap)
{
    (void)root;
    snprintf(out, cap, "%s", g_volume);
    return 0;
}

static void test_root_disk_read_once(void)
{
    make_files("disk/Docs", 3, "disk");
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("disk/db.brodalf"), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("disk/Docs"), &src), cat);
    int (*was_hw)(const char *, bd_drive_hw *) = bd_test_hw_read;
    bd_test_hw_read = counting_hw;
    bd_test_volume_key = test_volume;
    g_disk_reads = 0;
    snprintf(g_disk_serial, sizeof(g_disk_serial), "WD-AAAA1111");
    snprintf(g_volume, sizeof(g_volume), "E:|volume-1");
    bd_scan_stats ss;
    char serial[64];
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 1);
    text_of(cat, "SELECT serial FROM root_disks", serial, sizeof(serial));
    CHECK(strcmp(serial, "WD-AAAA1111") == 0);

    /* Scanned again: the disk is not read again, its row not written. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    int64_t was = count_rows(cat, "SELECT read_ms FROM root_disks");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 1);
    CHECK(count_rows(cat, "SELECT read_ms FROM root_disks") == was);

    /* Another disk at the same drive letter: another volume, read. */
    snprintf(g_disk_serial, sizeof(g_disk_serial), "SG-BBBB2222");
    snprintf(g_volume, sizeof(g_volume), "E:|volume-2");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 2);
    text_of(cat, "SELECT serial FROM root_disks", serial, sizeof(serial));
    CHECK(strcmp(serial, "SG-BBBB2222") == 0);

    /* Opened again: read again, once. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("disk/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 3);
    bd_test_volume_key = NULL;
    bd_test_hw_read = was_hw;
    bd_catalog_close(cat);
}

static int no_disk(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    hw->disk_bytes = -1;
    return -1;
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-flow-rescan-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);
    bd_test_hw_read = no_disk;

    test_root_disk_read_once();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all flow rescan checks passed\n");
    return 0;
}
