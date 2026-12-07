/* Power cuts in the middle of BRODALF's jobs other than a backup's own
 * copies (the audit of 2026-12-07): each test fails before its fix (see
 * the note at each one). A cut is made here as the disk would hold it
 * after one: the catalog file as it was last saved, the drive as it is. */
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

static int copy_file(const char *from, const char *to)
{
    FILE *in = bd_fopen(from, "rb"), *out = in ? bd_fopen(to, "wb") : NULL;
    char buf[65536];
    size_t n;
    int ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = 0;
    return ok;
}

static int file_is(const char *path, const char *text)
{
    FILE *f = bd_fopen(path, "rb");
    if (!f) return 0;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strcmp(buf, text) == 0;
}

static int there(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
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
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    return n;
}

/* Log lines, kept to look through. */
typedef struct { char text[16384]; } log_kept;

static void keep_log(void *ctx, const char *msg)
{
    log_kept *k = ctx;
    size_t len = strlen(k->text);
    snprintf(k->text + len, sizeof(k->text) - len, "%s\n", msg);
}

/* The test folders all sit on one disk: every drive is a disk of its own. */
static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

/* ---- Drive test ----------------------------------------------------------- */

/* The catalog file as saved at a moment of the job: what a power cut
 * then would leave. */
typedef struct {
    const char *when; /* a log line that starts so */
    const char *catalog, *saved_as;
    const char *test_dir; /* the drive's test folder: its files then */
    int taken, files_then;
} snap_at;

static int count_test_files(void *ctx, const char *rel, const bd_stat_t *st)
{
    int *n = ctx;
    if (st->is_file && strncmp(rel, "test-", 5) == 0) (*n)++;
    return 0;
}

static void snap_log(void *ctx, const char *msg)
{
    snap_at *s = ctx;
    if (s->taken || strncmp(msg, s->when, strlen(s->when)) != 0) return;
    s->taken = 1;
    CHECK(copy_file(s->catalog, s->saved_as));
    s->files_then = 0;
    if (s->test_dir && there(s->test_dir)) bd_walk(s->test_dir, count_test_files, NULL, &s->files_then);
}

/* The drive test's state in a catalog file as saved. */
static int saved_test_state(const char *path, int64_t drive, int64_t *written)
{
    bd_catalog *c;
    if (bd_catalog_open(path, &c) != BD_OK) return -1;
    bd_drive_test_info ti;
    int state = bd_drive_test_get(c, drive, &ti) == BD_OK ? ti.state : -1;
    if (written) *written = ti.bytes_written;
    bd_catalog_close(c);
    return state;
}

/* A drive test's result is saved before its test files are removed, and a
 * new test's seed before its first file is written; test data that is
 * gone is no failure, only a test to make again. Before: the result and
 * the seed were in memory only until the caller saved, so a cut after the
 * read back's removal left a saved catalog waiting for test data that was
 * gone, and reading back again failed a good drive and refused backups to
 * it (the audit's repro, drivetest_cut.c); a cut during a write read the
 * new test's data with the old seed. */
static void test_drive_test_cut(void)
{
    write_file(at("dt/Src/a.txt"), "alpha");
    bd_mkdirs(at("dt/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("dt/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("dt/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("dt/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_test_free_bytes = 3 * 1024 * 1024 + 4096;
    bd_test_drive_test_file_bytes = 1024 * 1024;
    char test_dir[1200];
    snprintf(test_dir, sizeof(test_dir), "%s/dt/drive/BRODALF/%s-drive-test", base, bd_catalog_uuid(cat));

    /* The write: saved with its seed before the first file. */
    snap_at w = {"writing ", at("dt/c.brodalf"), at("dt/at-write.brodalf"), test_dir, 0, 0};
    bd_drive_test_stats st;
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, snap_log, &w), cat);
    CHECK(w.taken && w.files_then == 0);
    int64_t written = -1;
    CHECK(saved_test_state(at("dt/at-write.brodalf"), drive, &written) == BD_DRIVE_TEST_WAITING && written == 0);
    /* ...and with what it wrote once it is written, without the caller's save. */
    CHECK(copy_file(at("dt/c.brodalf"), at("dt/after-write.brodalf")));
    CHECK(saved_test_state(at("dt/after-write.brodalf"), drive, &written) == BD_DRIVE_TEST_WAITING &&
          written == st.bytes_written && written > 0);

    /* The read back: the result is saved while the test files are still there. */
    snap_at r = {"the drive passed", at("dt/c.brodalf"), at("dt/at-result.brodalf"), test_dir, 0, 0};
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, snap_log, &r), cat);
    CHECK(st.passed && !st.data_gone && st.files_left == 0);
    CHECK(r.taken && r.files_then == 4);
    CHECK(saved_test_state(at("dt/at-result.brodalf"), drive, NULL) == BD_DRIVE_TEST_PASSED);
    CHECK(!there(test_dir));
    bd_catalog_close(cat);

    /* Cut: the catalog as saved after the write, the test files gone (as a
     * cut between their removal and a save that came after, before the fix). */
    CHECK(copy_file(at("dt/after-write.brodalf"), at("dt/c.brodalf")));
    REQUIRE_OK(bd_catalog_open(at("dt/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("dt/drive"), &drive, quiet, NULL), cat);
    bd_drive_test_info ti;
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_WAITING && ti.files_on_drive == 0);
    log_kept lk = {""};
    CHECK(bd_drive_test_read(cat, drive, &st, keep_log, &lk) == BD_ERR_NOT_FOUND);
    CHECK(st.data_gone && !st.passed && st.bytes_bad == 0);
    CHECK(strstr(bd_catalog_error(cat), "test it again") != NULL);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_NONE && !ti.failed);
    /* Forgotten, and saved so. */
    CHECK(copy_file(at("dt/c.brodalf"), at("dt/after-gone.brodalf")));
    CHECK(saved_test_state(at("dt/after-gone.brodalf"), drive, NULL) == BD_DRIVE_TEST_NONE);
    write_file(at("dt/Src/b.txt"), "bravo");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1);

    /* Cut during a write: the catalog as saved before its first file, the
     * drive holding what it wrote. Nothing was recorded as written: no
     * failure either, and the test files are BRODALF's to remove. */
    snap_at w2 = {"writing ", at("dt/c.brodalf"), at("dt/at-write2.brodalf"), test_dir, 0, 0};
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, snap_log, &w2), cat);
    bd_catalog_close(cat);
    CHECK(copy_file(at("dt/at-write2.brodalf"), at("dt/c.brodalf")));
    REQUIRE_OK(bd_catalog_open(at("dt/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("dt/drive"), &drive, quiet, NULL), cat);
    CHECK(bd_drive_test_read(cat, drive, &st, quiet, NULL) == BD_ERR_NOT_FOUND && st.data_gone);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_NONE && !ti.failed && ti.files_on_drive == 0);

    /* Test data that is there but reads back wrong still fails the drive;
     * one file gone of several is wrong too. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    char one[1300];
    snprintf(one, sizeof(one), "%s/test-00002.bin", test_dir);
    CHECK(bd_remove(one) == 0);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(!st.passed && !st.data_gone && st.bytes_bad == 1024 * 1024);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_FAILED);
    bd_catalog_close(cat);
    bd_test_free_bytes = -1;
    bd_test_drive_test_file_bytes = 0;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-powerjobs-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_drive_test_cut();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all power-cut job checks passed\n");
    return 0;
}
