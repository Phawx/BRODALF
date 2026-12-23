/* The ransomware alarm, over drives, backup roots and a restart, and a backup
 * root whose restore to its own place still waits for a drive.
 *
 * - a drive whose copies were replaced while it was plugged in: a check says
 *   so and raises the alarm
 * - the check of every copy clears the drive, never the alarm: only the
 *   person's word that the PC is clean does
 * - the word holds until something new is found, over a restart too
 * - a backup root whose files were replaced raises it, once
 * - files not restored yet are not marked deleted by a scan */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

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
    static char buf[8][4096];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void write_n(const char *rel, const char *text, size_t times)
{
    char *path = bd_strdup(at(rel));
    char *slash = strrchr(path, '/');
    *slash = '\0';
    bd_mkdirs(path);
    *slash = '/';
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    for (size_t i = 0; i < times; i++) fputs(text, f);
    fclose(f);
    free(path);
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
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) { fprintf(stderr, "%s\n", sqlite3_errmsg(cat->db)); return -1; }
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static void encrypt(const char *dir, int from, int to, int rename_them)
{
    for (int i = from; i < to; i++) {
        char rel[200], data[64];
        snprintf(rel, sizeof(rel), "%s/f%02d.txt", dir, i);
        if (rename_them) {
            bd_remove(at(rel));
            snprintf(rel, sizeof(rel), "%s/f%02d.txt.locked", dir, i);
        }
        snprintf(data, sizeof(data), "scrambled %d ", i * 7919);
        write_n(rel, data, 40);
    }
}

static int alarm_now(bd_catalog *cat, bd_ransom_info *r)
{
    REQUIRE_OK(bd_ransom_get(cat, r), cat);
    return r->unsaid;
}

static void make(const char *name, bd_catalog **cat, int64_t *src, int64_t *drive)
{
    char rel[200];
    bd_scan_stats ss;
    bd_backup_stats bs;
    for (int i = 0; i < 40; i++) {
        char data[64];
        snprintf(rel, sizeof(rel), "%s/Docs/f%02d.txt", name, i);
        snprintf(data, sizeof(data), "document %d ", i);
        write_n(rel, data, 20);
    }
    snprintf(rel, sizeof(rel), "%s/red", name);
    bd_mkdirs(at(rel));
    char *db = bd_strdup(at(name));
    char path[4200];
    snprintf(path, sizeof(path), "%s/c.brodalf", db);
    REQUIRE_OK(bd_catalog_create(path, cat), NULL);
    snprintf(path, sizeof(path), "%s/Docs", db);
    REQUIRE_OK(bd_source_add(*cat, path, src), *cat);
    snprintf(path, sizeof(path), "%s/red", db);
    REQUIRE_OK(bd_media_init(*cat, path, "Red", 0, drive), *cat);
    REQUIRE_OK(bd_scan(*cat, &ss, quiet, NULL), *cat);
    REQUIRE_OK(bd_backup(*cat, *drive, 0, &bs, quiet, NULL), *cat);
    CHECK(bs.files_copied == 40);
    free(db);
}

static void test_drive(void)
{
    bd_catalog *cat;
    int64_t src, drive;
    bd_ransom_info r;
    bd_check_stats cs;
    make("drive", &cat, &src, &drive);
    CHECK(!alarm_now(cat, &r) && !r.clean);
    char rel[200];
    snprintf(rel, sizeof(rel), "drive/red/BRODALF/%s/Docs", cat->uuid);
    bd_stat_t st;
    CHECK(bd_stat(at(rel), &st) == 0 && st.is_dir);
    encrypt(rel, 0, 40, 1);
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(alarm_now(cat, &r) == 1);
    CHECK(r.media_id == drive);
    REQUIRE_OK(bd_ransom_clean(cat), cat);
    CHECK(!alarm_now(cat, &r));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    /* Said, and it stays said; the same drive is not found again as new. */
    char path[4200];
    snprintf(path, sizeof(path), "%s/drive/c.brodalf", base);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(!alarm_now(cat, &r));
    bd_catalog_close(cat);
}

static void test_root(void)
{
    bd_catalog *cat;
    int64_t src, drive;
    bd_ransom_info r;
    bd_scan_stats ss;
    make("root", &cat, &src, &drive);
    encrypt("root/Docs", 0, 40, 1);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.roots_emptied == 1 && ss.files_deleted == 0);
    CHECK(alarm_now(cat, &r) && r.roots == 1 && r.media_id == 0);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    char path[4200];
    snprintf(path, sizeof(path), "%s/root/c.brodalf", base);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(alarm_now(cat, &r)); /* a restart is no word of theirs */
    REQUIRE_OK(bd_ransom_clean(cat), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(!alarm_now(cat, &r)); /* the same finding again is not a new one */
    bd_catalog_close(cat);
}

static void test_half_restored(void)
{
    bd_catalog *cat;
    int64_t src, drive;
    bd_scan_stats ss;
    make("half", &cat, &src, &drive);
    char dest[4200], rel[200];
    snprintf(dest, sizeof(dest), "%s/half/Docs", base);
    /* 25 of 40 are back: more than a scan takes for another folder. */
    for (int i = 25; i < 40; i++) {
        snprintf(rel, sizeof(rel), "half/Docs/f%02d.txt", i);
        bd_remove(at(rel));
    }
    /* Opened anew, no drive is plugged in: the restore gives nothing. */
    char path[4200];
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    snprintf(path, sizeof(path), "%s/half/c.brodalf", base);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    bd_restore_stats rs;
    REQUIRE_OK(bd_restore(cat, src, "", dest, &rs, quiet, NULL), cat);
    CHECK(rs.files_offline == 15 && rs.files_already_there == 25);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM restore_waits") == 15);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_deleted == 0 && ss.roots_emptied == 0 && ss.files_missing_here == 15);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted<>0") == 0);
    bd_ransom_info r;
    CHECK(!alarm_now(cat, &r));
    /* The person says that they are gone. */
    REQUIRE_OK(bd_behind_keep(cat, 0), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_deleted == 15 && ss.files_missing_here == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM restore_waits") == 0);
    bd_catalog_close(cat);
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-r3-m2-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    test_drive();
    test_root();
    test_half_restored();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\nworking in %s\n", failures, base);
        return 1;
    }
    remove_tree(base);
    printf("ok\n");
    return 0;
}
