/* A database that cannot take a batch's records (its disk full), a list
 * that cannot be read to its end, something at a copy's name when it is to
 * take it, and the test file a drive test cut short leaves. */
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
    static char buf[8][4096];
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

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

static char said[65536];

static void keep(void *ctx, const char *msg)
{
    (void)ctx;
    size_t n = strlen(said);
    snprintf(said + n, sizeof(said) - n, "%s\n", msg);
}

static int64_t rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static bd_catalog *begin(const char *tag, int files, int64_t *drive)
{
    char name[256], text[64];
    for (int i = 0; i < files; i++) {
        snprintf(name, sizeof(name), "%s/Src/d%d/f%04d.txt", tag, i / 100, i);
        snprintf(text, sizeof(text), "file %d of %s", i, tag);
        write_file(at(name), text);
    }
    snprintf(name, sizeof(name), "%s/drive", tag);
    bd_mkdirs(at(name));
    bd_catalog *cat;
    char db[256];
    snprintf(db, sizeof(db), "%s/c.brodalf", tag);
    REQUIRE_OK(bd_catalog_create(at(db), &cat), NULL);
    char src[256];
    snprintf(src, sizeof(src), "%s/Src", tag);
    REQUIRE_OK(bd_source_add(cat, at(src), NULL), cat);
    bd_option_set(cat, "reserve_mb", 0);
    REQUIRE_OK(bd_media_init(cat, at(name), "D", 0, drive), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
    said[0] = '\0';
    return cat;
}

/* The database's disk is full from the second group of files on: no page
 * more than it has. */
static bd_catalog *full_cat;
static int full_at, settles, full_ends_at;

static void fill_disk(void *ctx)
{
    (void)ctx;
    if (++settles == full_at) sqlite3_exec(full_cat->db, "PRAGMA max_page_count=1", NULL, NULL, NULL);
}

static int64_t full_since;

/* ... and has room again once the wait tried a few times. */
static int trace(unsigned what, void *ctx, void *p, void *x)
{
    (void)ctx;
    (void)what;
    (void)p;
    const char *sql = x;
    if (sql && strstr(sql, "room_probe") && strstr(sql, "DROP") && full_ends_at && ++settles >= full_ends_at)
        full_since = 1;
    return 0;
}

static void test_full(void)
{
    int64_t drive;
    bd_backup_stats bs;
    bd_catalog *cat = full_cat = begin("full", 700, &drive);
    bd_test_db_wait_ms = 0;
    full_at = 2;
    settles = 0;
    bd_test_before_settle = fill_disk;
    bd_status s = bd_backup(cat, drive, 0, &bs, keep, NULL);
    bd_test_before_settle = NULL;
    sqlite3_exec(cat->db, "PRAGMA max_page_count=1000000", NULL, NULL, NULL);
    int64_t recorded = rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'");
    /* Not "done": what could not be recorded is not counted. */
    CHECK(s != BD_OK);
    CHECK(strstr(said, "the backup stops, as the database cannot be read or written") != NULL);
    CHECK(bs.files_copied == recorded);
    CHECK(recorded < 700);
    CHECK(rows(cat, "SELECT COUNT(*) FROM jobs WHERE kind='backup' AND status='failed'") == 1);
    said[0] = '\0';
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, keep, NULL), cat);
    CHECK(bs.files_failed == 0);
    CHECK(rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 700);
    CHECK(rows(cat, "SELECT COUNT(*) FROM copies WHERE path_on_media LIKE '.versions%'") == 0);
    CHECK(rows(cat, "SELECT COUNT(*) FROM sqlite_master WHERE name='room_probe'") == 0);
    bd_catalog_close(cat);
}

/* The same, but there is room again while it waits. */
static void lift_thread(void *arg)
{
    bd_catalog *cat = arg;
    while (!full_since) bd_sleep_ms(20);
    sqlite3_exec(cat->db, "PRAGMA max_page_count=1000000", NULL, NULL, NULL);
}

static void test_full_a_while(void)
{
    int64_t drive;
    bd_backup_stats bs;
    bd_catalog *cat = full_cat = begin("while", 700, &drive);
    bd_test_db_wait_ms = 30000;
    full_at = 2;
    full_ends_at = 4;
    settles = 0;
    full_since = 0;
    bd_test_before_settle = fill_disk;
    sqlite3_trace_v2(cat->db, SQLITE_TRACE_STMT, trace, NULL);
    bd_thread *t = bd_thread_start(lift_thread, cat);
    CHECK(t != NULL);
    bd_status s = bd_backup(cat, drive, 0, &bs, keep, NULL);
    full_since = 1;
    bd_thread_join(t);
    bd_test_before_settle = NULL;
    sqlite3_trace_v2(cat->db, 0, NULL, NULL);
    CHECK(s == BD_OK);
    CHECK(bs.files_failed == 0);
    CHECK(bs.files_copied + bs.files_already_there == 700);
    CHECK(rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 700);
    bd_catalog_close(cat);
}

/* A list that breaks off is an error, not its end. */
static int stop_after(void *ctx)
{
    return ++*(int *)ctx > 40;
}

static int count_media(void *ctx, const bd_risk_info *r)
{
    (void)r;
    ++*(int *)ctx;
    return 0;
}

static void test_reads(void)
{
    int64_t drive;
    bd_catalog *cat = begin("reads", 700, &drive);
    int n = 0, ticks = 0;
    CHECK(bd_catalog_read_failed(cat) == NULL);
    REQUIRE_OK(bd_list_largest(cat, 700, count_media, &n), cat);
    CHECK(n == 700);
    n = 0;
    sqlite3_progress_handler(cat->db, 100, stop_after, &ticks);
    bd_status s = bd_list_largest(cat, 700, count_media, &n);
    sqlite3_progress_handler(cat->db, 0, NULL, NULL);
    CHECK(n < 700);
    CHECK(s == BD_ERR_DB);
    CHECK(strstr(bd_catalog_error(cat), "read the database") != NULL || strstr(bd_catalog_error(cat), "list") != NULL);
    bd_catalog_close(cat);
}

/* Files put at the names two copies are about to take: left alone, and
 * the copies go alongside in the same backup. */
static void in_the_way(void *ctx)
{
    int *done = ctx;
    if ((*done)++) return;
    char path[1200];
    snprintf(path, sizeof(path), "way/drive/BRODALF/%s/Src/d0/f0001.txt", full_cat->uuid);
    write_file(at(path), "someone else's");
    snprintf(path, sizeof(path), "way/drive/BRODALF/%s/Src/d0/f0002.txt", full_cat->uuid);
    write_file(at(path), "someone else's too");
}

static void test_in_the_way(void)
{
    int64_t drive;
    int done = 0;
    bd_backup_stats bs;
    bd_check_stats cs;
    char path[1200];
    bd_catalog *cat = full_cat = begin("way", 10, &drive);
    bd_test_before_settle = in_the_way;
    bd_test_before_settle_ctx = &done;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, keep, NULL), cat);
    bd_test_before_settle = NULL;
    bd_test_before_settle_ctx = NULL;
    CHECK(bs.files_copied == 10 && bs.files_failed == 0 && bs.copies_alongside == 2);
    REQUIRE_OK(bd_media_check(cat, drive, &cs, keep, NULL), cat);
    CHECK(cs.ok == 10);
    bd_stat_t st;
    snprintf(path, sizeof(path), "way/drive/BRODALF/%s/Src/d0/f0001.txt", cat->uuid);
    CHECK(bd_stat(at(path), &st) == 0 && st.size == (int64_t)strlen("someone else's"));
    bd_catalog_close(cat);
}

/* A drive test cut short: at the next plugging in, the test files no test
 * waits for go, and those one waits for stay. */
static void test_tidy(void)
{
    int64_t drive, id;
    char dir[900], path[1200], sql[300];
    bd_catalog *cat = begin("tidy", 1, &drive);
    snprintf(dir, sizeof(dir), "tidy/drive/BRODALF/%s-drive-test", cat->uuid);
    snprintf(path, sizeof(path), "%s/test-00001.bin", dir);
    write_file(at(path), "half of it");
    snprintf(sql, sizeof(sql), "INSERT INTO drive_tests(media_id, seed, file_bytes, planned, began_ms, written) VALUES(%lld,'00000000000000aa',1024,4096,1,0)",
             (long long)drive);
    CHECK(bd_exec(cat, sql) == 0);
    said[0] = '\0';
    REQUIRE_OK(bd_media_connect(cat, at("tidy/drive"), &id, keep, NULL), cat);
    CHECK(!exists(at(path)) && !exists(at(dir)));
    CHECK(strstr(said, "removed 1 test file") != NULL);
    CHECK(rows(cat, "SELECT COUNT(*) FROM drive_tests WHERE result IS NULL") == 0);
    /* Two files written, the third not finished; and a file of the user's. */
    snprintf(sql, sizeof(sql), "INSERT INTO drive_tests(media_id, seed, file_bytes, planned, began_ms, written) VALUES(%lld,'00000000000000aa',1024,4096,1,2048)",
             (long long)drive);
    CHECK(bd_exec(cat, sql) == 0);
    for (int i = 1; i <= 3; i++) {
        snprintf(path, sizeof(path), "%s/test-%05d.bin", dir, i);
        write_file(at(path), "test data");
    }
    snprintf(path, sizeof(path), "%s/mine.bin", dir);
    write_file(at(path), "mine");
    REQUIRE_OK(bd_media_connect(cat, at("tidy/drive"), &id, keep, NULL), cat);
    CHECK(exists(at(path)));
    for (int i = 1; i <= 3; i++) {
        snprintf(path, sizeof(path), "%s/test-%05d.bin", dir, i);
        CHECK(exists(at(path)) == (i < 3));
    }
    CHECK(rows(cat, "SELECT written FROM drive_tests WHERE result IS NULL") == 2048);
    bd_catalog_close(cat);
}

int main(void)
{
    bd_test_group_files = 256; /* 700 files are three groups */
    char id[37], tmp[800];
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-r1e3-%s", tmp, id);
    for (char *p = base; *p; p++)
        if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    test_full();
    test_full_a_while();
    test_reads();
    test_in_the_way();
    test_tidy();
    if (failures) printf("%d failed\n%s\n", failures, said);
    else printf("ok\n");
    return failures ? 1 : 0;
}
