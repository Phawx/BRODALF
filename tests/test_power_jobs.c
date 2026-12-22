/* Power cuts in the middle of BRODALF's jobs other than a backup's own
 * copies (the audit of 2026-12-07): each test fails before its fix (see
 * the note at each one). A cut is made here as the disk would hold it
 * after one: the catalog file as it was last saved, the drive as it is. */
#include "brodalf.h"
#include "internal.h"

#include <errno.h>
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
    /* A job whose results wait to be saved stays in its marker until that
     * save (here the one that copies the catalog to the drive as the backup
     * ends), and then the marker's removal is made to last (critique
     * 0.22.0, 7). */
    long removals = bd_test_removals_made_last;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bd_test_removals_made_last == removals + 1 && !there(at("dt/c.brodalf.job")));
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
    /* Nothing written yet, so nothing waits to be read back and backups
     * are not held up by it (critique 0.23.0, U15); the seed is there. */
    CHECK(saved_test_state(at("dt/at-write.brodalf"), drive, &written) == BD_DRIVE_TEST_NONE && written == 0);
    {
        bd_catalog *c;
        REQUIRE_OK(bd_catalog_open(at("dt/at-write.brodalf"), &c), NULL);
        CHECK(count_rows(c, "SELECT COUNT(*) FROM media_test WHERE seed IS NOT NULL") == 1);
        bd_catalog_close(c);
    }
    /* ...and with what it wrote once it is written, without the caller's save. */
    CHECK(copy_file(at("dt/c.brodalf"), at("dt/after-write.brodalf")));
    CHECK(saved_test_state(at("dt/after-write.brodalf"), drive, &written) == BD_DRIVE_TEST_WAITING &&
          written == st.bytes_written && written > 0);

    /* The read back: the result is saved while the test files are still
     * there. Saved before the job ends, so the marker's removal is made to
     * last at once: no save comes after to do it. */
    snap_at r = {"the drive passed", at("dt/c.brodalf"), at("dt/at-result.brodalf"), test_dir, 0, 0};
    removals = bd_test_removals_made_last;
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, snap_log, &r), cat);
    CHECK(bd_test_removals_made_last == removals + 1 && !there(at("dt/c.brodalf.job")));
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
     * failure either, and the test files are BRODALF's to remove, as the
     * drive is plugged in (bd_drive_test_tidy). */
    snap_at w2 = {"writing ", at("dt/c.brodalf"), at("dt/at-write2.brodalf"), test_dir, 0, 0};
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, snap_log, &w2), cat);
    bd_catalog_close(cat);
    CHECK(copy_file(at("dt/at-write2.brodalf"), at("dt/c.brodalf")));
    REQUIRE_OK(bd_catalog_open(at("dt/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("dt/drive"), &drive, quiet, NULL), cat);
    CHECK(bd_drive_test_read(cat, drive, &st, quiet, NULL) == BD_ERR_NOT_FOUND);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_NONE && !ti.failed && ti.files_on_drive == 0);

    /* One test file gone of several, the others read back right: gone
     * too, not read back wrong (as a cut while an earlier test's files
     * were removed left it, before the fix). The rest goes with it. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    char one[1300], other[1300];
    snprintf(one, sizeof(one), "%s/test-00002.bin", test_dir);
    snprintf(other, sizeof(other), "%s/test-00003.bin", test_dir);
    CHECK(bd_remove(one) == 0);
    CHECK(bd_drive_test_read(cat, drive, &st, quiet, NULL) == BD_ERR_NOT_FOUND);
    CHECK(st.data_gone && !st.passed && st.bytes_bad == 0 && st.files_left == 0);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_NONE && !ti.failed && ti.files_on_drive == 0);

    /* A new test over one that waits: the waiting one is forgotten, and
     * saved so, before its files go. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    snap_at rm = {"removed ", at("dt/c.brodalf"), at("dt/at-removed.brodalf"), test_dir, 0, 0};
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, snap_log, &rm), cat);
    CHECK(rm.taken && rm.files_then == 0);
    CHECK(saved_test_state(at("dt/at-removed.brodalf"), drive, NULL) == BD_DRIVE_TEST_NONE);

    /* Test data that is there but reads back wrong still fails the drive,
     * though another of its files is gone. */
    CHECK(bd_remove(other) == 0);
    write_file(one, "not what was written");
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(!st.passed && !st.data_gone && st.bytes_bad == 1024 * 1024);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_FAILED);

    /* Removing the test data: forgotten and saved first; a save the disk
     * did not confirm removes no test file. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    int before = 0, after = 0;
    bd_walk(test_dir, count_test_files, NULL, &before);
    CHECK(before == 4);
    bd_test_rename_unconfirmed = "/dt/c.brodalf";
    int64_t removed = -1;
    CHECK(bd_drive_test_remove(cat, drive, &removed) == BD_ERR_NOT_CONFIRMED);
    bd_test_rename_unconfirmed = NULL;
    bd_walk(test_dir, count_test_files, NULL, &after);
    CHECK(after == 4);
    REQUIRE_OK(bd_drive_test_remove(cat, drive, &removed), cat);
    CHECK(removed == 4 && !there(test_dir));
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_FAILED && ti.files_on_drive == 0);
    bd_catalog_close(cat);
    bd_test_free_bytes = -1;
    bd_test_drive_test_file_bytes = 0;
}

/* ---- Copies found on a drive, files found already there ------------------ */

/* How many good copies on the drive the version version_no of the file
 * named name has, and whether one at a path holding like. */
static int64_t good_copies(bd_catalog *cat, const char *name, int64_t version_no, const char *like)
{
    char sql[1024];
    snprintf(sql, sizeof(sql),
             "SELECT COUNT(*) FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
             " WHERE n.name='%s' AND v.version_no=%lld AND c.state='ok' AND c.path_on_media LIKE '%%%s%%'",
             name, (long long)version_no, like ? like : "");
    return count_rows(cat, sql);
}

/* A backup cut short before its catalog was saved: the catalog file as it
 * was before (as a power cut leaves it), the drive with what was copied. */
static bd_catalog *backup_cut_short(const char *catalog, const char *before, const char *drive_root, int64_t *drive)
{
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_open(catalog, &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, drive_root, drive, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(copy_file(catalog, before));
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, *drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied >= 1);
    bd_catalog_close(cat);
    CHECK(copy_file(before, catalog));
    REQUIRE_OK(bd_catalog_open(catalog, &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, drive_root, drive, quiet, NULL), cat);
    return cat;
}

/* A copy a backup finds on the drive (one a backup cut short left there
 * unrecorded, or one marked missing that is back) is recorded only once
 * it is flushed, and not if the drive does not confirm it; an earlier
 * version's copy left at the file's place is kept as that version's.
 * Before: such a copy was recorded as soon as it read back right, which
 * it may do from memory only (the run that wrote it stopped before its
 * flush), so a cut after the save lost a copy the catalog counted; and an
 * earlier version's copy was "a file BRODALF did not write", never
 * recorded. */
static void test_found_copies_flushed(void)
{
    write_file(at("fd/Src/a.txt"), "alpha");
    bd_mkdirs(at("fd/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("fd/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("fd/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("fd/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    write_file(at("fd/Src/b.txt"), "bravo");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    /* b.txt's copy is on the drive, unrecorded. */
    cat = backup_cut_short(at("fd/c.brodalf"), at("fd/before.brodalf"), at("fd/drive"), &drive);
    CHECK(good_copies(cat, "b.txt", 1, NULL) == 0);
    log_kept lk = {""};
    bd_test_found_flush_errno = EIO;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, keep_log, &lk), cat);
    CHECK(bs.files_failed == 1 && bs.files_already_there == 0 && bs.files_copied == 0);
    CHECK(strstr(lk.text, "did not confirm") != NULL);
    CHECK(good_copies(cat, "b.txt", 1, NULL) == 0);
    bd_test_found_flush_errno = 0;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_failed == 0 && bs.files_already_there == 1 && bs.files_copied == 0);
    CHECK(good_copies(cat, "b.txt", 1, NULL) == 1);

    /* a.txt's copy, marked missing, is there again. */
    CHECK(bd_exec(cat, "UPDATE copies SET state='missing' WHERE version_id IN (SELECT v.id FROM versions v"
                       " JOIN nodes n ON n.id=v.node_id WHERE n.name='a.txt')") == 0);
    bd_test_found_flush_errno = EIO;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_failed == 1 && bs.files_already_there == 0 && bs.files_copied == 0);
    CHECK(good_copies(cat, "a.txt", 1, NULL) == 0);
    bd_test_found_flush_errno = 0;
    lk.text[0] = '\0';
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, keep_log, &lk), cat);
    CHECK(bs.files_failed == 0 && bs.files_already_there == 1 && bs.files_copied == 0);
    CHECK(good_copies(cat, "a.txt", 1, NULL) == 1);
    CHECK(strstr(lk.text, "counts again") != NULL);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    /* c.txt's first version is on the drive, unrecorded, and the file
     * changed since: it is kept as the first version's copy, the second
     * goes alongside. */
    write_file(at("fd/Src/c.txt"), "charlie");
    REQUIRE_OK(bd_catalog_open(at("fd/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    cat = backup_cut_short(at("fd/c.brodalf"), at("fd/before.brodalf"), at("fd/drive"), &drive);
    write_file(at("fd/Src/c.txt"), "charlie, changed");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    lk.text[0] = '\0';
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, keep_log, &lk), cat);
    CHECK(bs.files_failed == 0 && bs.files_copied == 1 && bs.files_already_there == 0);
    CHECK(strstr(lk.text, "an earlier version's copy") != NULL);
    CHECK(strstr(lk.text, "did not write") == NULL);
    CHECK(good_copies(cat, "c.txt", 1, NULL) == 1 && good_copies(cat, "c.txt", 1, ".versions") == 0);
    CHECK(good_copies(cat, "c.txt", 2, ".versions") == 1);
    bd_catalog_close(cat);
}

static int restore_into(const char *catalog, const char *dest, int flush_errno, bd_restore_stats *rs)
{
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_open(catalog, &cat), NULL);
    int64_t drive;
    REQUIRE_OK(bd_media_connect(cat, at("fd/drive"), &drive, quiet, NULL), cat);
    bd_test_found_flush_errno = flush_errno;
    bd_status s = bd_restore(cat, 0, NULL, dest, rs, quiet, NULL);
    bd_test_found_flush_errno = 0;
    bd_catalog_close(cat);
    return s;
}

/* A file a restore finds already where it goes counts only once flushed
 * (one that cannot be opened to write counts as it is). Before: it was
 * counted, and noted as checked so a later run never looked again, from
 * a read of what may be in memory only. */
static void test_restore_there_flushed(void)
{
    const char *names[] = {"a.txt", "b.txt", "c.txt"};
    const char *texts[] = {"alpha", "bravo", "charlie, changed"};
    bd_restore_stats rs;
    for (int i = 0; i < 3; i++) {
        char p[64];
        snprintf(p, sizeof(p), "fd/out1/%s", names[i]);
        write_file(at(p), texts[i]);
        snprintf(p, sizeof(p), "fd/out2/%s", names[i]);
        write_file(at(p), texts[i]);
    }
    CHECK(restore_into(at("fd/c.brodalf"), at("fd/out1"), EIO, &rs) == BD_OK);
    /* Not confirmed: not "could not be written" (critique 0.23.0, U84). */
    CHECK(rs.files_already_there == 0 && rs.files_failed == 3 && rs.files_not_confirmed == 3 && rs.files_cannot_write == 0);
    CHECK(restore_into(at("fd/c.brodalf"), at("fd/out1"), 0, &rs) == BD_OK);
    CHECK(rs.files_already_there == 3 && rs.files_failed == 0);
    CHECK(restore_into(at("fd/c.brodalf"), at("fd/out2"), EACCES, &rs) == BD_OK);
    CHECK(rs.files_already_there == 3 && rs.files_failed == 0);
    for (int i = 0; i < 3; i++) {
        char p[64];
        snprintf(p, sizeof(p), "fd/out1/%s", names[i]);
        CHECK(file_is(at(p), texts[i]));
    }
}

/* ---- A drive set up again, wiped -------------------------------------------- */

/* A disk said to be a drive, wiped: its copies are marked missing and the
 * catalog saved so before its ID file is written back. Before: the ID file
 * was written first and nothing saved, so a cut after it left a catalog
 * where the wiped drive's copies counted, on a disk known again as that
 * drive (the audit's media_erased finding). */
static void test_erased_saved_first(void)
{
    write_file(at("er/Src/a.txt"), "alpha");
    write_file(at("er/Src/b.txt"), "bravo");
    bd_mkdirs(at("er/drive"));
    bd_mkdirs(at("er/wiped"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("er/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("er/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("er/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    REQUIRE_OK(bd_catalog_open(at("er/c.brodalf"), &cat), NULL);
    /* The disk wiped: its ID file reads at no other place (critique
     * 0.23.0, U01). */
    CHECK(bd_rename_noreplace(at("er/drive"), at("er/was")) == 0);
    REQUIRE_OK(bd_media_erased(cat, drive, at("er/wiped")), cat);
    /* A cut now: the catalog file as it is. */
    CHECK(copy_file(at("er/c.brodalf"), at("er/cut.brodalf")));
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("er/cut.brodalf"), &cat), NULL);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='missing'") == 2);
    int64_t again = 0;
    REQUIRE_OK(bd_media_connect(cat, at("er/wiped"), &again, quiet, NULL), cat);
    CHECK(again == drive);
    bd_catalog_close(cat);
}

/* ---- A damaged drive ID file -------------------------------------------- */

/* A torn or garbled BRODALF.media is told from one that is not there, and
 * said plainly; it is moved aside, never deleted, only when asked, and the
 * disk can then be set up again. A rename no longer writes the ID file
 * again (a replace on FAT is a delete and a rename). Before: a damaged one
 * read as "no BRODALF drive ID", setting the disk up failed with "cannot
 * write the drive ID file", and nothing could move it aside. */
static void test_damaged_id_file(void)
{
    write_file(at("id/Src/a.txt"), "alpha");
    bd_mkdirs(at("id/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("id/c.brodalf"), &cat), NULL);
    int64_t src, drive, other = 0;
    REQUIRE_OK(bd_source_add(cat, at("id/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("id/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    char idf[1300];
    snprintf(idf, sizeof(idf), "%s/id/drive/BRODALF/%s/BRODALF.media", base, bd_catalog_uuid(cat));

    /* A rename stays in the catalog: the ID file is not written again. */
    REQUIRE_OK(bd_media_rename(cat, drive, "Blue stick"), cat);
    REQUIRE_OK(bd_media_connect(cat, at("id/drive"), &other, quiet, NULL), cat);
    CHECK(other == drive);
    FILE *f = bd_fopen(idf, "rb");
    char text[1024] = "";
    if (f) { text[fread(text, 1, sizeof(text) - 1, f)] = '\0'; fclose(f); }
    CHECK(strstr(text, "label=Stick\n") != NULL);
    bd_catalog_close(cat);

    /* Torn after the drive's own ID, the rest zeros (a drive that said a
     * flush was done before it was): damaged, not another catalog's. */
    {
        const char *mu = strstr(text, "media_uuid=");
        CHECK(mu != NULL);
        char torn[200];
        memset(torn, 0, sizeof(torn));
        if (mu) snprintf(torn, sizeof(torn), "brodalf_media=1\nmedia_uuid=%.36s\n", mu + strlen("media_uuid="));
        FILE *tf = bd_fopen(idf, "wb");
        CHECK(tf != NULL);
        if (tf) { fwrite(torn, 1, sizeof(torn), tf); fclose(tf); }
        REQUIRE_OK(bd_catalog_open(at("id/c.brodalf"), &cat), NULL);
        CHECK(bd_media_id_damaged(cat, at("id/drive")) == 1);
        CHECK(bd_media_connect(cat, at("id/drive"), &other, quiet, NULL) == BD_ERR_NOT_FOUND);
        CHECK(strstr(bd_catalog_error(cat), "damaged") != NULL);
        CHECK(bd_media_erased(cat, drive, at("id/drive")) == BD_ERR_FORMAT);
        CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 1);
        bd_catalog_close(cat);
    }

    /* Torn as at a power cut while it was written. */
    write_file(idf, "brodalf_media=1\nmedia_uuid=1f0c");
    REQUIRE_OK(bd_catalog_open(at("id/c.brodalf"), &cat), NULL);
    CHECK(bd_media_id_damaged(cat, at("id/drive")) == 1);
    CHECK(bd_media_connect(cat, at("id/drive"), &other, quiet, NULL) == BD_ERR_NOT_FOUND);
    CHECK(strstr(bd_catalog_error(cat), "damaged") != NULL);
    CHECK(bd_media_init(cat, at("id/drive"), "New one", 0, &other) == BD_ERR_FORMAT);
    CHECK(strstr(bd_catalog_error(cat), "damaged") != NULL);
    CHECK(bd_media_erased(cat, drive, at("id/drive")) == BD_ERR_FORMAT);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM media") == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 1);
    CHECK(file_is(idf, "brodalf_media=1\nmedia_uuid=1f0c"));

    /* Moved aside on a yes, kept, and the disk set up again as the drive it was. */
    char *aside = NULL;
    REQUIRE_OK(bd_media_id_set_aside(cat, at("id/drive"), &aside), cat);
    CHECK(aside && strstr(aside, "BRODALF.media.damaged") != NULL && file_is(aside, "brodalf_media=1\nmedia_uuid=1f0c"));
    free(aside);
    CHECK(!there(idf));
    CHECK(bd_media_id_damaged(cat, at("id/drive")) == -1);
    CHECK(bd_media_id_set_aside(cat, at("id/drive"), NULL) == BD_ERR_NOT_FOUND);
    /* Not as wiped while its copies are still there (critique 0.23.0,
     * U225): as the drive it was, with its copies. */
    CHECK(bd_media_erased(cat, drive, at("id/drive")) == BD_ERR_EXISTS);
    CHECK(strstr(bd_catalog_error(cat), "still holds the copies") != NULL);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 1);
    REQUIRE_OK(bd_media_id_rewrite(cat, drive, at("id/drive")), cat);
    CHECK(bd_media_id_damaged(cat, at("id/drive")) == 0);
    CHECK(bd_media_id_set_aside(cat, at("id/drive"), NULL) == BD_ERR_INVALID);
    REQUIRE_OK(bd_media_connect(cat, at("id/drive"), &other, quiet, NULL), cat);
    CHECK(other == drive);

    /* Garbled again: the next one aside takes a name of its own. */
    write_file(idf, "not an ID file at all");
    REQUIRE_OK(bd_media_id_set_aside(cat, at("id/drive"), &aside), cat);
    CHECK(aside && strstr(aside, "BRODALF.media.damaged-2") != NULL && file_is(aside, "not an ID file at all"));
    free(aside);
    char first_aside[1400];
    snprintf(first_aside, sizeof(first_aside), "%s.damaged", idf);
    CHECK(file_is(first_aside, "brodalf_media=1\nmedia_uuid=1f0c"));
    REQUIRE_OK(bd_media_init(cat, at("id/drive"), "New one", 0, &other), cat);
    CHECK(other != drive);
    bd_catalog_close(cat);
}

/* ---- A drive's ID file lost, its copies still on it ---------------------- */

/* On the person's yes the disk is that drive: its ID file is written back,
 * its copies keep counting, every one due for a read back, and the catalog
 * is saved so before the ID file is written. A disk without this catalog's
 * folder, one with an ID file, or another disk while the drive is plugged
 * in with its ID file, is refused with nothing changed. Before: the only ways back
 * were a new drive or --wiped, whose copies stop counting. */
static void test_id_rewrite(void)
{
    write_file(at("rw/Src/a.txt"), "alpha");
    write_file(at("rw/Src/b.txt"), "bravo");
    bd_mkdirs(at("rw/drive"));
    bd_mkdirs(at("rw/empty"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("rw/c.brodalf"), &cat), NULL);
    int64_t src, drive, other = 0;
    REQUIRE_OK(bd_source_add(cat, at("rw/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("rw/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    bd_check_stats cs;
    REQUIRE_OK(bd_media_verify(cat, drive, 0, &cs, quiet, NULL), cat);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok' AND last_full_check_ms IS NOT NULL") == 2);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    char idf[1300], clone[1300];
    snprintf(idf, sizeof(idf), "%s/rw/drive/BRODALF/%s/BRODALF.media", base, bd_catalog_uuid(cat));
    snprintf(clone, sizeof(clone), "%s/rw/clone/BRODALF/%s", base, bd_catalog_uuid(cat));
    bd_catalog_close(cat);

    REQUIRE_OK(bd_catalog_open(at("rw/c.brodalf"), &cat), NULL);
    /* Its ID file is there: nothing to write back. */
    CHECK(bd_media_id_rewrite(cat, drive, at("rw/drive")) == BD_ERR_EXISTS);
    /* The drive is plugged in, with its ID file: a disk with a folder like
     * its own is another one (a copy of it), not that drive. */
    REQUIRE_OK(bd_media_connect(cat, at("rw/drive"), &other, quiet, NULL), cat);
    bd_mkdirs(clone);
    CHECK(bd_media_id_rewrite(cat, drive, at("rw/clone")) == BD_ERR_EXISTS);
    CHECK(strstr(bd_catalog_error(cat), "another one") != NULL);
    CHECK(bd_media_id_damaged(cat, at("rw/clone")) == -1);
    CHECK(bd_remove(idf) == 0);
    /* No folder for this catalog: not the disk that holds its copies. */
    CHECK(bd_media_id_rewrite(cat, drive, at("rw/empty")) == BD_ERR_NOT_FOUND);
    CHECK(strstr(bd_catalog_error(cat), "nothing was changed") != NULL);
    CHECK(bd_media_id_damaged(cat, at("rw/empty")) == -1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE last_full_check_ms IS NOT NULL") == 2);

    /* The disk it is: written back, copies counting but due for a read
     * back. The disk did not confirm the ID file lasts: the catalog was
     * saved so before it was written, and says so. */
    bd_test_rename_unconfirmed = "/" BD_MEDIA_FILE;
    CHECK(bd_media_id_rewrite(cat, drive, at("rw/drive")) == BD_ERR_IO);
    bd_test_rename_unconfirmed = NULL;
    CHECK(strstr(bd_catalog_error(cat), "did not confirm") != NULL);
    CHECK(copy_file(at("rw/c.brodalf"), at("rw/cut.brodalf")));
    CHECK(there(idf));
    CHECK(bd_media_id_damaged(cat, at("rw/drive")) == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 2);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE last_full_check_ms IS NOT NULL") == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM media") == 1);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("rw/cut.brodalf"), &cat), NULL);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok' AND last_full_check_ms IS NULL") == 2);
    bd_catalog_close(cat);

    REQUIRE_OK(bd_catalog_open(at("rw/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("rw/drive"), &other, quiet, NULL), cat);
    CHECK(other == drive);
    /* Written back already: nothing to do again. */
    CHECK(bd_media_id_rewrite(cat, drive, at("rw/drive")) == BD_ERR_EXISTS);
    memset(&cs, 0, sizeof(cs));
    REQUIRE_OK(bd_media_verify_unread(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.ok == 2 && cs.missing == 0 && cs.bad == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok' AND last_full_check_ms IS NOT NULL") == 2);
    bd_catalog_close(cat);
}

/* ---- A user's file named like a temp file, forgotten ----------------------- */

static void set_old(const char *path)
{
    FILE *f = bd_fopen(path, "r+b");
    CHECK(f && bd_set_mtime(f, (bd_now_ms() - 30LL * 24 * 3600 * 1000) * 1000000) == 0);
    if (f) fclose(f);
}

/* A user's file named x.brodalf-tmp, backed up, then deleted and
 * forgotten (its copies stay on the drives, as forgetting says): its copy
 * is never taken for a temp file, neither by leftovers nor by a backup
 * that wants that temp name. Before: forgetting took its copy's row and
 * its name from the catalog, and both removed the copy. */
static void test_forgotten_tmp_named(void)
{
    write_file(at("tn/Src/x.brodalf-tmp"), "the user's own data");
    set_old(at("tn/Src/x.brodalf-tmp"));
    write_file(at("tn/Src/keep.txt"), "kept");
    bd_mkdirs(at("tn/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("tn/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("tn/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("tn/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2);
    char copy[1300];
    snprintf(copy, sizeof(copy), "%s/tn/drive/BRODALF/%s/Src/x.brodalf-tmp", base, bd_catalog_uuid(cat));
    CHECK(file_is(copy, "the user's own data"));

    CHECK(bd_remove(at("tn/Src/x.brodalf-tmp")) == 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    int64_t forgotten = 0;
    REQUIRE_OK(bd_deleted_forget(cat, 0, &forgotten), cat);
    CHECK(forgotten == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies") == 1);

    int64_t n = -1, bytes = -1, removed = -1;
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 0);
    REQUIRE_OK(bd_media_remove_leftovers(cat, drive, &removed), cat);
    CHECK(removed == 0);
    CHECK(file_is(copy, "the user's own data"));

    /* A new file x: its copy's temp name is that copy's name. */
    write_file(at("tn/Src/x"), "a file called x");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    CHECK(file_is(copy, "the user's own data"));
    snprintf(copy, sizeof(copy), "%s/tn/drive/BRODALF/%s/Src/x", base, bd_catalog_uuid(cat));
    CHECK(file_is(copy, "a file called x"));

    /* Saved with the catalog: still kept when it is opened again. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("tn/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("tn/drive"), &drive, quiet, NULL), cat);
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 0);
    bd_catalog_close(cat);
}

/* ---- Compressing a drive ----------------------------------------------------- */

/* Windows' file compression, as a list of the paths set compressed. */
static char fake_on[64][1300];
static int nfake_on, fake_calls, fake_pull_at;
static const char *fake_snap_from, *fake_snap_to, *fake_idfile;

static int fake_compressed(const char *path)
{
    for (int i = 0; i < nfake_on; i++)
        if (strcmp(fake_on[i], path) == 0) return 1;
    return 0;
}

static int fake_set_compressed(const char *path, int on)
{
    bd_stat_t st;
    if (bd_stat(path, &st) == 0 && st.is_file) {
        if (++fake_calls == 1 && fake_snap_from) CHECK(copy_file(fake_snap_from, fake_snap_to));
        if (fake_pull_at && fake_calls == fake_pull_at) {
            /* The drive is pulled out as this file is rewritten. */
            char away[1400];
            snprintf(away, sizeof(away), "%s.away", fake_idfile);
            CHECK(bd_rename_noreplace(fake_idfile, away) == 0);
            return -1;
        }
    }
    for (int i = 0; i < nfake_on; i++)
        if (strcmp(fake_on[i], path) == 0) {
            if (!on) snprintf(fake_on[i], sizeof(fake_on[i]), "%s", fake_on[--nfake_on]);
            return 0;
        }
    if (on && nfake_on < 64) snprintf(fake_on[nfake_on++], sizeof(fake_on[0]), "%s", path);
    return 0;
}

/* Compressing a drive rewrites its copies: each one rewritten is due for a
 * check (its read-back time cleared), saved so before any is rewritten;
 * the files changed are flushed, one the drive does not confirm is said;
 * when the drive goes it stops there (BD_ERR_DRIVE_GONE); the drive's ID
 * file is left as it is. Before: nothing of this, so a power cut while a
 * copy was rewritten could leave it torn while counted as read back, and
 * a drive pulled out was only a long list of files that could not be. */
static void test_compress_drive(void)
{
    write_file(at("cp/Src/a.txt"), "alpha alpha alpha");
    write_file(at("cp/Src/b.txt"), "bravo bravo bravo");
    write_file(at("cp/Src/c.txt"), "charlie charlie");
    bd_mkdirs(at("cp/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("cp/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("cp/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("cp/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bd_exec(cat, "UPDATE copies SET last_full_check_ms=123") == 0);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    char idfile[1300];
    snprintf(idfile, sizeof(idfile), "%s/cp/drive/BRODALF/%s/BRODALF.media", base, bd_catalog_uuid(cat));
    fake_idfile = idfile;

    bd_test_fs_compressed = fake_compressed;
    bd_test_fs_set_compressed = fake_set_compressed;
    int can = 0, on = 1;
    const char *why = NULL;
    REQUIRE_OK(bd_media_compression(cat, drive, &can, &on, &why), cat);
    CHECK(can && !on && !why);

    fake_snap_from = at("cp/c.brodalf");
    fake_snap_to = at("cp/at-first.brodalf");
    bd_compress_stats cs;
    REQUIRE_OK(bd_media_set_compression(cat, drive, 1, &cs, quiet, NULL), cat);
    CHECK(cs.changed >= 3 && cs.failed == 0);
    CHECK(!fake_compressed(idfile));
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE last_full_check_ms IS NULL") == 3);
    bd_catalog *then;
    REQUIRE_OK(bd_catalog_open(at("cp/at-first.brodalf"), &then), NULL);
    CHECK(count_rows(then, "SELECT COUNT(*) FROM copies WHERE last_full_check_ms IS NULL") == 3);
    bd_catalog_close(then);
    fake_snap_from = NULL;

    /* Made whole again, the drive not confirming the flush. */
    bd_test_compress_flush_errno = EIO;
    log_kept lk = {""};
    REQUIRE_OK(bd_media_set_compression(cat, drive, 0, &cs, keep_log, &lk), cat);
    bd_test_compress_flush_errno = 0;
    CHECK(cs.changed == 0 && cs.failed >= 3);
    CHECK(strstr(lk.text, "did not confirm") != NULL);

    /* Pulled out during it. */
    fake_calls = 0;
    fake_pull_at = 2;
    CHECK(bd_media_set_compression(cat, drive, 1, &cs, quiet, NULL) == BD_ERR_DRIVE_GONE);
    CHECK(fake_calls == 2);
    fake_pull_at = 0;
    char away[1400];
    snprintf(away, sizeof(away), "%s.away", idfile);
    CHECK(bd_rename_noreplace(away, idfile) == 0);
    bd_test_fs_compressed = NULL;
    bd_test_fs_set_compressed = NULL;
    bd_catalog_close(cat);
}

/* ---- A copy left under its temp name ----------------------------------------- */

/* A copy the catalog counts, whose rename into place did not last (its
 * data under the temp name it was written as): a check puts it in place,
 * never over a file, and leftovers keep it until then; a temp file that
 * is not this version is left alone and the copy is missing. Before: the
 * copy was marked missing and its temp file, the only data, could be
 * removed as a leftover. */
static void test_copy_left_as_temp(void)
{
    write_file(at("lt/Src/a.txt"), "alpha");
    write_file(at("lt/Src/b.txt"), "bravo");
    bd_mkdirs(at("lt/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("lt/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("lt/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("lt/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    char a[1300], a_tmp[1400], b[1300], b_tmp[1400];
    snprintf(a, sizeof(a), "%s/lt/drive/BRODALF/%s/Src/a.txt", base, bd_catalog_uuid(cat));
    snprintf(a_tmp, sizeof(a_tmp), "%s.brodalf-tmp", a);
    snprintf(b, sizeof(b), "%s/lt/drive/BRODALF/%s/Src/b.txt", base, bd_catalog_uuid(cat));
    snprintf(b_tmp, sizeof(b_tmp), "%s.brodalf-tmp", b);
    CHECK(bd_rename_noreplace(a, a_tmp) == 0);
    set_old(a_tmp);
    CHECK(bd_remove(b) == 0);
    write_file(b_tmp, "not b at all");
    set_old(b_tmp);

    int64_t n = -1, bytes = -1;
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 0); /* both kept: a copy row names the place each was for */

    bd_check_stats cs;
    log_kept lk = {""};
    REQUIRE_OK(bd_media_check(cat, drive, &cs, keep_log, &lk), cat);
    CHECK(cs.ok == 1 && cs.missing == 1);
    CHECK(strstr(lk.text, "temp name") != NULL);
    CHECK(file_is(a, "alpha") && !there(a_tmp));
    CHECK(!there(b) && file_is(b_tmp, "not b at all"));
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 1);
    /* Put in place, it is no leftover; b's stays kept while its row is there. */
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 0);
    bd_catalog_close(cat);
}

/* ---- Names on a drive whose letter case differs from the catalog's -------- */

/* Where a drive ignores letter case (Windows, and FAT and exFAT anywhere),
 * a file's name there may differ in case from the path a copy row gives
 * it: it is still that copy's file. A temp file left where a copy's rename
 * did not last is kept, not removed as a leftover; a compress marks the
 * copy to read back; a user's file named like a temp file with letters
 * past ASCII in another case may still be a copy. Before: those compared
 * paths byte for byte. */
static void test_case_differs(void)
{
    write_file(at("cs/Src/Alpha.txt"), "alpha");
    write_file(at("cs/Src/Bravo.txt"), "bravo");
    bd_mkdirs(at("cs/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("cs/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("cs/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("cs/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2);
    char dir[1300], a[1400], a_tmp[1500], b[1400], b_low[1400];
    snprintf(dir, sizeof(dir), "%s/cs/drive/BRODALF/%s/Src", base, bd_catalog_uuid(cat));
    snprintf(a, sizeof(a), "%s/Alpha.txt", dir);
    snprintf(a_tmp, sizeof(a_tmp), "%s/ALPHA.TXT.brodalf-tmp", dir);
    snprintf(b, sizeof(b), "%s/Bravo.txt", dir);
    snprintf(b_low, sizeof(b_low), "%s/bravo.txt", dir);

    /* Alpha's copy under its temp name, spelled in other letters. */
    CHECK(bd_rename_noreplace(a, a_tmp) == 0);
    set_old(a_tmp);
    int64_t n = -1, bytes = -1, removed = -1;
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 0);
    REQUIRE_OK(bd_media_remove_leftovers(cat, drive, &removed), cat);
    CHECK(removed == 0 && file_is(a_tmp, "alpha"));
    CHECK(bd_rename_noreplace(a_tmp, a) == 0);

    /* Bravo's copy spelled in other letters: a compress marks it. */
    CHECK(bd_rename_noreplace(b, b_low) == 0);
    CHECK(bd_exec(cat, "UPDATE copies SET last_full_check_ms=123") == 0);
    bd_test_fs_compressed = fake_compressed;
    bd_test_fs_set_compressed = fake_set_compressed;
    nfake_on = 0;
    fake_calls = 0;
    bd_compress_stats cs;
    REQUIRE_OK(bd_media_set_compression(cat, drive, 1, &cs, quiet, NULL), cat);
    bd_test_fs_compressed = NULL;
    bd_test_fs_set_compressed = NULL;
    nfake_on = 0;
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes d ON d.id=v.node_id"
                          " WHERE d.name='Bravo.txt' AND c.last_full_check_ms IS NULL") == 1);
    CHECK(bd_rename_noreplace(b_low, b) == 0);

    /* Names past ASCII: a file named like a temp file, spelled in the other
     * case, may be its copy (as the platform folds names; ASCII here). */
    char *names[1] = {"Ébauche.brodalf-tmp"};
    CHECK(bd_tmp_name_may_be_copy("ÉBAUCHE.BRODALF-TMP", names, 1));
    CHECK(bd_tmp_name_may_be_copy("Ébauche.v2.brodalf-tmp", names, 1));
    CHECK(!bd_tmp_name_may_be_copy("Other.brodalf-tmp", names, 1));
    bd_catalog_close(cat);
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
    test_found_copies_flushed();
    test_restore_there_flushed();
    test_erased_saved_first();
    test_damaged_id_file();
    test_id_rewrite();
    test_forgotten_tmp_named();
    test_compress_drive();
    test_copy_left_as_temp();
    test_case_differs();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all power-cut job checks passed\n");
    return 0;
}
