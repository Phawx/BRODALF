/* Testing whether a drive holds what it says.
 *
 * Some drives, mostly cheap USB sticks and memory cards, say they are
 * bigger than they are: what goes past their real size is lost, or lands
 * on top of what is already there, and reads back as something else. A
 * backup to such a drive looks fine until the files are needed. The test
 * does what H2testw, f3 and ValiDrive do: it fills the drive's free space
 * with test data, the person unplugs the drive and plugs it in again (so
 * nothing comes from what the PC or the drive kept in memory), and it
 * reads it all back.
 *
 * The test data is BRODALF's own files, test-00001.bin and on, in
 * BRODALF/<catalog id>-drive-test on the drive, beside the catalog's own
 * folder: never a copy of a file, and nothing else on the drive is
 * touched. Each 512-byte block of it starts with its place in the test
 * data and the test's seed, and the rest is made from those: a block that
 * turns up where another should be (a drive that wraps around) is told
 * apart from the right one. Once read back, the test files are removed,
 * and so is their folder. Nothing here runs by itself. */
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

int64_t bd_test_drive_test_file_bytes = 0;

#define SECTOR 512
#define CHUNK (1024 * 1024)
#define FILE_BYTES ((int64_t)1024 * 1024 * 1024)

/* "171 MB", as Explorer counts them and BRODALF says sizes everywhere. */
static const char *size_text(int64_t n, char *out, size_t cap)
{
    bd_size_text(n, out, cap);
    return out;
}

static int64_t file_bytes_now(void)
{
    int64_t n = bd_test_drive_test_file_bytes > 0 ? bd_test_drive_test_file_bytes : FILE_BYTES;
    n -= n % SECTOR;
    return n > 0 ? n : SECTOR;
}

static uint64_t splitmix(uint64_t *x)
{
    uint64_t z = (*x += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

static void put_u64(unsigned char *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (8 * i));
}

/* The block of test data at offset (a multiple of SECTOR). */
static void make_sector(unsigned char *out, uint64_t seed, uint64_t offset)
{
    put_u64(out, offset);
    put_u64(out + 8, seed);
    uint64_t mixed = offset;
    uint64_t x = seed ^ splitmix(&mixed);
    for (int i = 16; i < SECTOR; i += 8) put_u64(out + i, splitmix(&x));
}

/* <root>/BRODALF/<catalog id>-drive-test */
static char *test_dir(bd_catalog *cat, const char *root)
{
    char *base = bd_path_join(root, BD_MEDIA_DIR);
    if (!base) return NULL;
    char name[64];
    snprintf(name, sizeof(name), "%s-drive-test", bd_catalog_uuid(cat));
    char *dir = bd_path_join(base, name);
    free(base);
    return dir;
}

static char *test_file(const char *dir, int64_t i)
{
    char name[32];
    snprintf(name, sizeof(name), "test-%05lld.bin", (long long)i);
    return bd_path_join(dir, name);
}

/* test-<digits>.bin, as written here (and its folder's files only). */
static int is_test_name(const char *rel)
{
    if (strncmp(rel, "test-", 5)) return 0;
    const char *p = rel + 5;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') p++;
    return !strcmp(p, ".bin");
}

typedef struct { const char *dir; int64_t removed, left; } remove_walk;

static int remove_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    remove_walk *w = ctx;
    if (!st->is_file || strchr(rel, '/') || !is_test_name(rel)) return 0;
    char *path = bd_path_join(w->dir, rel);
    if (path && bd_remove(path) == 0) w->removed++;
    else w->left++;
    free(path);
    return 0;
}

/* The test files past the first keep: those a test cut short did not
 * finish, or all with keep 0. */
typedef struct { const char *dir; int64_t keep, removed, bytes; } tidy_walk;

static int tidy_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    tidy_walk *w = ctx;
    if (!st->is_file || strchr(rel, '/') || !is_test_name(rel) || strtoll(rel + 5, NULL, 10) <= w->keep) return 0;
    char *path = bd_path_join(w->dir, rel);
    if (path && bd_remove(path) == 0) {
        w->removed++;
        w->bytes += st->size;
    }
    free(path);
    return 0;
}

typedef struct { int64_t n, bytes; } count_walk;

static int count_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    count_walk *w = ctx;
    if (st->is_file && !strchr(rel, '/') && is_test_name(rel)) {
        w->n++;
        w->bytes += st->size;
    }
    return 0;
}

/* Remove BRODALF's test files from the drive, then their folder if that
 * leaves it empty. Nothing else is touched. On a drive that needs a check
 * (bd_needs_check) none goes: all are left. */
static void remove_test_files(const char *dir, int64_t *removed, int64_t *left)
{
    remove_walk w = {dir, 0, 0};
    bd_stat_t st;
    if (bd_stat(dir, &st) == 0 && st.is_dir) {
        if (bd_needs_check(dir) == 1) {
            count_walk c = {0, 0};
            bd_walk(dir, count_cb, NULL, &c);
            w.left = c.n;
        } else {
            bd_walk(dir, remove_cb, NULL, &w);
            bd_rmdir_empty(dir);
        }
    }
    if (removed) *removed = w.removed;
    if (left) *left = w.left;
}

/* The drive's root, when it is plugged in and answers; else fails. */
static bd_status drive_root(bd_catalog *cat, int64_t media_id, char **root)
{
    *root = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT kind, secondary FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive");
    sqlite3_bind_int64(q, 1, media_id);
    int found = sqlite3_step(q) == SQLITE_ROW;
    int drive = found && sqlite3_column_text(q, 0) && !strcmp((const char *)sqlite3_column_text(q, 0), "drive") &&
                !sqlite3_column_int(q, 1);
    sqlite3_finalize(q);
    if (!found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    if (!drive) return bd_fail(cat, BD_ERR_INVALID, "only a backup drive can be tested, not an extra place");
    if (!(*root = bd_connected_root(cat, media_id))) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not plugged in");
    if (!bd_media_present(cat, media_id)) {
        free(*root);
        *root = NULL;
        return bd_fail_drive_gone(cat, media_id, "\"%s\" is not answering or was unplugged; plug it in again", NULL);
    }
    return BD_OK;
}

/* What is left of free_bytes for test data (test_plan). */
static int64_t plan_of(bd_catalog *cat, int64_t free_bytes)
{
    int64_t plan = free_bytes;
    if (bd_test_free_bytes < 0) plan -= bd_reserve_bytes(cat) + 16 * (int64_t)CHUNK + free_bytes / 1000;
    return plan - plan % SECTOR;
}

/* How much test data the test that waits meant to write, never less than
 * it wrote: more, and the test was cut short (critique 0.26.0, 3). BRODALF
 * 0.26.0 and earlier did not record it (nor clear it: it is of this test
 * only with this test's seed). Then a last file smaller than the others
 * shows that all was written, since only whole files are ever recorded;
 * else it is what was free then, less what a test leaves free. */
static int64_t meant_bytes(bd_catalog *cat, int64_t written, int64_t file_bytes, int64_t free_bytes, const char *seed,
                           const char *planned_seed, int64_t planned)
{
    if (!planned_seed || !seed || strcmp(planned_seed, seed) != 0)
        planned = file_bytes > 0 && written % file_bytes ? written : plan_of(cat, free_bytes);
    return planned > written ? planned : written;
}

/* The test data waiting on the drive: 1 with its seed, size and file size,
 * and how much was meant to be written; 0 none, -1 on a database error. */
static int waiting(bd_catalog *cat, int64_t media_id, uint64_t *seed, int64_t *written, int64_t *file_bytes, int64_t *meant)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT seed, COALESCE(written_bytes,0), COALESCE(file_bytes,0), COALESCE(free_bytes,0),"
                                    " planned_seed, COALESCE(planned_bytes,0) FROM media_test"
                                    " WHERE media_id=? AND seed IS NOT NULL",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, media_id);
    int r = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        r = 1;
        if (seed) *seed = strtoull((const char *)sqlite3_column_text(q, 0), NULL, 16);
        if (written) *written = sqlite3_column_int64(q, 1);
        if (file_bytes) *file_bytes = sqlite3_column_int64(q, 2);
        if (meant)
            *meant = meant_bytes(cat, sqlite3_column_int64(q, 1), sqlite3_column_int64(q, 2), sqlite3_column_int64(q, 3),
                                 (const char *)sqlite3_column_text(q, 0), (const char *)sqlite3_column_text(q, 4),
                                 sqlite3_column_int64(q, 5));
    }
    sqlite3_finalize(q);
    return r;
}

/* 1 when the drive was not unplugged since the test data that waits was
 * written, 0 when it was (or the PC was started again), -1 when the system
 * does not tell (critique 0.26.0, 46). */
static int same_plug(bd_catalog *cat, int64_t media_id, const char *root)
{
    char now[160];
    if (bd_drive_plugged_key(root, now, sizeof(now)) != 0) return -1;
    sqlite3_stmt *q;
    int same = -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT written_plug=?2 FROM media_test WHERE media_id=?1 AND written_plug IS NOT NULL", -1, &q,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_text(q, 2, now, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) same = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    return same;
}

/* No test data waits any more: a drive never read back is forgotten. */
static void forget_waiting(bd_catalog *cat, int64_t media_id)
{
    char sql[256];
    snprintf(sql, sizeof(sql),
             "UPDATE media_test SET seed=NULL, file_bytes=NULL, written_bytes=NULL, written_ms=NULL, free_bytes=NULL"
             " WHERE media_id=%lld; DELETE FROM media_test WHERE media_id=%lld AND result IS NULL;",
             (long long)media_id, (long long)media_id);
    bd_exec(cat, sql);
}

/* How much test data the test the drive failed was to cover, when it still
 * counts as failed and a test of bytes is too small to clear that: the
 * fault may be in the part left out. Up to 1% less is let through (what
 * BRODALF keeps on the drive grows), but never less than up to the first
 * fault. 0 when it is not failed, or bytes is enough. */
static int64_t failed_covers_more(bd_catalog *cat, int64_t media_id, int64_t bytes)
{
    sqlite3_stmt *q;
    int64_t before = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT MAX(COALESCE(tested_bytes,0), COALESCE(failed_bytes,0)), COALESCE(first_bad,-1) FROM media_test"
                                    " WHERE media_id=? AND result='failed'", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        before = sqlite3_column_int64(q, 0);
        if (bytes >= before - before / 100 && bytes > sqlite3_column_int64(q, 1)) before = 0;
    }
    sqlite3_finalize(q);
    return before;
}

/* The catalog saved, so what was just recorded of the test lasts before
 * anything on the drive changes for it: a power cut never leaves a saved
 * catalog that waits for test data already removed, or for test data of
 * another test (its seed would read the new data as wrong and fail a good
 * drive). On failure the catalog's error says why, after what. */
static bd_status save_now(bd_catalog *cat, const char *what)
{
    bd_status s = bd_catalog_save(cat);
    if (s != BD_OK) {
        char why[sizeof(cat->err)];
        snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
        bd_fail(cat, s, "%s, so %s: %s", bd_save_failed_words(s), what, why);
    }
    return s;
}

/* Record a test read back (or one that could not be), and forget the
 * test data: a failed drive's copies stop counting, a passed one's count
 * again. */
static bd_status record_result(bd_catalog *cat, int64_t media_id, int passed, const char *why, int64_t tested, int64_t good,
                               int64_t bad, int64_t first_bad)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR IGNORE INTO media_test(media_id) VALUES(?1)", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "record the drive test");
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
    if (sqlite3_prepare_v2(cat->db,
                           "UPDATE media_test SET result=?2, tested_ms=?3, tested_bytes=?4, good_bytes=?5, bad_bytes=?6, first_bad=?7,"
                           " failed_bytes=CASE WHEN ?2='failed' THEN MAX(?4, COALESCE(failed_bytes,0),"
                           "  CASE WHEN result='failed' THEN COALESCE(tested_bytes,0) ELSE 0 END) END,"
                           " why=?8, seed=NULL, file_bytes=NULL, written_bytes=NULL, written_ms=NULL, free_bytes=NULL"
                           " WHERE media_id=?1",
                           -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "record the drive test");
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_text(u, 2, passed ? "passed" : "failed", -1, SQLITE_STATIC);
    sqlite3_bind_int64(u, 3, bd_now_ms());
    sqlite3_bind_int64(u, 4, tested);
    sqlite3_bind_int64(u, 5, good);
    sqlite3_bind_int64(u, 6, bad);
    if (first_bad >= 0) sqlite3_bind_int64(u, 7, first_bad);
    else sqlite3_bind_null(u, 7);
    if (why) sqlite3_bind_text(u, 8, why, -1, SQLITE_STATIC);
    else sqlite3_bind_null(u, 8);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "record the drive test");
    bd_refresh_uncounted(cat);
    return BD_OK;
}

static void set_written(bd_catalog *cat, int64_t media_id, int64_t written)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media_test SET written_bytes=? WHERE media_id=?", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, written);
    sqlite3_bind_int64(u, 2, media_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

static int disk_full(const char *dir)
{
    if (errno == ENOSPC) return 1;
    int64_t total, free_bytes;
    return bd_test_free_bytes < 0 && bd_disk_space(dir, &total, &free_bytes) == 0 && free_bytes < 2 * CHUNK;
}

/* How much test data the drive takes: its free space (and extra, the
 * test files of an earlier test that go first), less what a backup keeps
 * free and a little more for the file system's own records of the test
 * files. Fails when that leaves nothing to test. */
static bd_status test_plan(bd_catalog *cat, const char *root, int64_t extra, int64_t *free_out, int64_t *plan_out)
{
    int64_t total = 0, free_bytes = 0;
    if (bd_test_free_bytes >= 0) free_bytes = bd_test_free_bytes;
    else if (bd_disk_space(root, &total, &free_bytes) != 0)
        return bd_fail(cat, BD_ERR_IO, "cannot read how much free space the drive has");
    free_bytes += extra;
    int64_t plan = plan_of(cat, free_bytes);
    *free_out = free_bytes;
    *plan_out = plan;
    if (plan < SECTOR)
        return bd_fail(cat, BD_ERR_INVALID, "the drive has no free space to test, beyond what BRODALF keeps free on it");
    return BD_OK;
}

bd_status bd_drive_test_room(bd_catalog *cat, int64_t media_id, int64_t *bytes)
{
    *bytes = 0;
    char *root;
    bd_status s = drive_root(cat, media_id, &root);
    if (s != BD_OK) return s;
    char *dir = test_dir(cat, root);
    if (!dir) {
        free(root);
        return BD_ERR_NOMEM;
    }
    /* The test data of an earlier test is removed first: its room counts. */
    count_walk c = {0, 0};
    bd_stat_t st;
    if (bd_stat(dir, &st) == 0 && st.is_dir) bd_walk(dir, count_cb, NULL, &c);
    free(dir);
    int64_t free_bytes = 0;
    s = test_plan(cat, root, c.bytes, &free_bytes, bytes);
    free(root);
    return s;
}

bd_status bd_drive_test_write(bd_catalog *cat, int64_t media_id, bd_drive_test_stats *stats, bd_log_fn log, void *log_ctx)
{
    memset(stats, 0, sizeof(*stats));
    stats->first_bad_at = -1;
    bd_cancel_reset(cat);
    char *root;
    bd_status s = drive_root(cat, media_id, &root);
    if (s != BD_OK) return s;
    char *dir = test_dir(cat, root);
    if (!dir) {
        free(root);
        return BD_ERR_NOMEM;
    }
    /* Test data from an earlier test would have to go, and the test fills
     * what the drive's records say is free: not on a drive that needs a
     * check (bd_needs_check). */
    if (bd_needs_check(root) == 1) {
        free(dir);
        free(root);
        return bd_fail(cat, BD_ERR_INVALID, "the drive was not tested: " BD_WHY_NEEDS_CHECK);
    }
    /* Test data from an earlier test goes first: it would only take room.
     * A test that waits for it is forgotten, and saved so, before any of
     * it goes: a power cut between would leave a saved catalog waiting for
     * test data partly gone. */
    int w = waiting(cat, media_id, NULL, NULL, NULL, NULL);
    if (w < 0) {
        free(dir);
        free(root);
        return bd_fail_db(cat, "read the drive test");
    }
    if (w) {
        forget_waiting(cat, media_id);
        s = save_now(cat, "the test data of the earlier test stays on the drive and no new test started");
        if (s != BD_OK) {
            free(dir);
            free(root);
            return s;
        }
    }
    int64_t old = 0;
    remove_test_files(dir, &old, NULL);
    if (old) bd_logf(log, log_ctx, "removed %lld test file%s left from an earlier drive test", (long long)old, old == 1 ? "" : "s");

    int64_t free_bytes = 0, plan = 0;
    s = test_plan(cat, root, 0, &free_bytes, &plan);
    if (s != BD_OK) {
        free(dir);
        free(root);
        return s;
    }
    stats->bytes_planned = plan;
    int64_t fb = file_bytes_now();
    int64_t nfiles = (plan + fb - 1) / fb;

    uint64_t seed;
    if (bd_random_bytes(&seed, sizeof(seed)) != 0) seed = (uint64_t)bd_now_ms() * 0x9E3779B97F4A7C15ull;
    char seed_hex[17];
    snprintf(seed_hex, sizeof(seed_hex), "%016llx", (unsigned long long)seed);
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT INTO media_test(media_id, seed, file_bytes, written_bytes, written_ms, free_bytes, planned_bytes,"
                           " planned_seed, written_plug) VALUES(?1,?2,?3,0,?4,?5,?6,?2,?7) ON CONFLICT(media_id) DO UPDATE SET seed=?2,"
                           " file_bytes=?3, written_bytes=0, written_ms=?4, free_bytes=?5, planned_bytes=?6, planned_seed=?2,"
                           " written_plug=?7",
                           -1, &u, NULL) != SQLITE_OK) {
        free(dir);
        free(root);
        return bd_fail_db(cat, "record the drive test");
    }
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_text(u, 2, seed_hex, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(u, 3, fb);
    sqlite3_bind_int64(u, 4, bd_now_ms());
    sqlite3_bind_int64(u, 5, free_bytes);
    sqlite3_bind_int64(u, 6, plan);
    char plug[160];
    if (bd_drive_plugged_key(root, plug, sizeof(plug)) == 0) sqlite3_bind_text(u, 7, plug, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(u, 7);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) {
        free(dir);
        free(root);
        return bd_fail_db(cat, "record the drive test");
    }
    /* The new test's seed lasts before its first file is written: a saved
     * catalog that still waited for the earlier test would read this
     * test's data with the earlier seed, and fail a good drive. */
    s = save_now(cat, "the drive test did not start");
    if (s != BD_OK) {
        forget_waiting(cat, media_id);
        free(dir);
        free(root);
        return s;
    }

    unsigned char *buf = malloc(CHUNK);
    if (!buf || bd_mkdirs(dir) != 0) {
        free(buf);
        /* Nothing written: nothing waits, and saved so (critique 0.23.0,
         * U15). */
        forget_waiting(cat, media_id);
        bd_catalog_save(cat);
        s = buf ? bd_fail(cat, BD_ERR_IO, "cannot make a folder for the test data on the drive: it may be read-only or "
                                          "write-protected; nothing was tested")
                : BD_ERR_NOMEM;
        /* The drive's, not a fault in BRODALF: no error report (full pass
         * 0.23.0, U52). */
        if (buf) cat->fail_errno = EROFS;
        bd_rmdir_empty(dir);
        free(dir);
        free(root);
        return s;
    }
    char sz[32], sz2[32];
    bd_logf(log, log_ctx, "writing %s of test data in %lld file%s to %s", size_text(plan, sz, sizeof(sz)), (long long)nfiles,
            nfiles == 1 ? "" : "s", dir);
    int64_t failed_of = failed_covers_more(cat, media_id, plan);
    if (failed_of)
        bd_logf(log, log_ctx, "the test this drive failed covered %s: this one is smaller, so it cannot clear that; free up room on the"
                " drive first", size_text(failed_of, sz, sizeof(sz)));
    bd_progress_begin(cat, "test write", nfiles, plan);
    int64_t job = bd_job_start(cat, "drive test", media_id);
    int gone = 0, cancelled = 0;
    for (int64_t i = 1; i <= nfiles && !stats->full_early && !stats->write_failed && !gone && !cancelled; i++) {
        int64_t start = (i - 1) * fb;
        int64_t size = plan - start < fb ? plan - start : fb;
        char *path = test_file(dir, i);
        if (!path) {
            s = BD_ERR_NOMEM;
            break;
        }
        bd_report_file(cat, stats->files, path + strlen(dir) + 1, size);
        FILE *f = bd_fopen(path, "wb");
        int bad = !f;
        int64_t done = 0;
        while (!bad && done < size) {
            if (bd_cancelled(cat)) {
                cancelled = 1;
                break;
            }
            size_t n = size - done < CHUNK ? (size_t)(size - done) : CHUNK;
            for (size_t k = 0; k < n; k += SECTOR) make_sector(buf + k, seed, (uint64_t)(start + done + (int64_t)k));
            errno = 0;
            if (fwrite(buf, 1, n, f) != n) bad = 1;
            else {
                done += (int64_t)n;
                bd_io_tick((int64_t)n);
            }
        }
        if (!bad && !cancelled) {
            errno = 0;
            if (bd_fsync(f) != 0) bad = 1;
        }
        int full = bad && disk_full(dir);
        if (f && fclose(f) != 0 && !cancelled && !bad) {
            bad = 1;
            full = disk_full(dir);
        }
        if (cancelled || bad) {
            bd_remove(path); /* never kept half-written */
            if (bad && !cancelled) {
                if (!bd_media_present(cat, media_id)) gone = 1;
                else if (full) stats->full_early = 1;
                else stats->write_failed = 1;
            }
        } else {
            stats->files++;
            stats->bytes_written += size;
            set_written(cat, media_id, stats->bytes_written);
        }
        free(path);
    }
    free(buf);
    bd_fsync_dir(dir);
    bd_report(cat, stats->files, NULL, 1);
    bd_progress_end(cat);

    if (s != BD_OK) {
        forget_waiting(cat, media_id);
        remove_test_files(dir, NULL, NULL);
    } else if (cancelled) {
        /* As before the test: its files go, and an earlier result stays. */
        remove_test_files(dir, NULL, NULL);
        forget_waiting(cat, media_id);
        s = bd_fail_cancelled(cat);
    } else if (gone) {
        /* What it wrote stays recorded, to be read back or removed. */
        bd_status saved = bd_catalog_save(cat);
        if (saved != BD_OK) bd_logf(log, log_ctx, "%s: %s", bd_save_failed_words(saved), bd_catalog_error(cat));
        char away[400];
        if (stats->bytes_written)
            snprintf(away, sizeof(away),
                     "\"%%s\" stopped answering or was unplugged while the test data was written, so the test is not done. Plug it in"
                     " again, and read back the %s written before, or start the test again",
                     size_text(stats->bytes_written, sz, sizeof(sz)));
        else
            snprintf(away, sizeof(away),
                     "\"%%s\" stopped answering or was unplugged while the test data was written, so nothing was tested. Plug it in"
                     " again (the test file begun on it is removed then), and start the test again");
        s = bd_fail_drive_gone(cat, media_id, away, NULL);
    } else if (stats->write_failed && stats->bytes_written == 0) {
        /* Refused from the first file on: a drive that takes nothing, as
         * one that is read-only or write-protected, says nothing of its
         * size. Nothing waits and nothing failed, and saved so (critique
         * 0.23.0, U15). */
        stats->write_failed = 0;
        forget_waiting(cat, media_id);
        remove_test_files(dir, NULL, NULL);
        bd_status saved = bd_catalog_save(cat);
        if (saved != BD_OK) bd_logf(log, log_ctx, "%s: %s", bd_save_failed_words(saved), bd_catalog_error(cat));
        s = bd_fail(cat, BD_ERR_IO, "the drive took none of the test data: it may be read-only or write-protected; nothing "
                                    "was tested");
        cat->fail_errno = EROFS;
    } else if (stats->write_failed) {
        bd_logf(log, log_ctx, "the drive refused the test data after %s: it failed the test",
                size_text(stats->bytes_written, sz, sizeof(sz)));
        s = record_result(cat, media_id, 0, "write", plan, stats->bytes_written, plan - stats->bytes_written,
                          stats->bytes_written);
        /* The result lasts before its test data goes. */
        if (s == BD_OK) s = save_now(cat, "the test data stays on the drive");
        if (s == BD_OK) remove_test_files(dir, &old, &stats->files_left);
    } else if (stats->bytes_written == 0) {
        forget_waiting(cat, media_id);
        remove_test_files(dir, NULL, NULL);
        s = bd_fail(cat, BD_ERR_IO, "the drive was full before any test data could be written");
    } else {
        if (stats->full_early)
            bd_logf(log, log_ctx, "the drive was full after %s of the %s it had free: only that much can be tested",
                    size_text(stats->bytes_written, sz, sizeof(sz)), size_text(plan, sz2, sizeof(sz2)));
        /* How much waits to be read back lasts too: a catalog saved before
         * it says none, and a read back then asks for a new test. */
        bd_status saved = bd_catalog_save(cat);
        if (saved != BD_OK) bd_logf(log, log_ctx, "%s: %s", bd_save_failed_words(saved), bd_catalog_error(cat));
        bd_logf(log, log_ctx, "test data written: %s in %lld file%s; unplug the drive, plug it in again and read it back",
                size_text(stats->bytes_written, sz, sizeof(sz)), (long long)stats->files, stats->files == 1 ? "" : "s");
    }
    bd_job_finish(cat, job,
                  s == BD_ERR_CANCELLED ? "stopped" : s != BD_OK || stats->write_failed ? "failed" : "done", stats->files,
                  stats->write_failed, stats->bytes_written);
    bd_media_space_again(cat, media_id, 0);
    free(dir);
    free(root);
    return s;
}

/* The test data that waits is not on the drive (its folder is gone, or
 * some or all of its files are and those there read back right), or none
 * was recorded as written (the catalog was saved before a write that was
 * cut short): there is nothing to read
 * back, which says nothing of the drive. The test is forgotten, so the
 * drive is as before it (an earlier result stays), and it can be tested
 * again. */
static bd_status test_data_gone(bd_catalog *cat, int64_t media_id, const char *dir, bd_drive_test_stats *stats, bd_log_fn log,
                                void *log_ctx)
{
    stats->data_gone = 1;
    stats->bytes_bad = 0;
    stats->first_bad_at = -1;
    stats->passed = 0;
    forget_waiting(cat, media_id);
    bd_status saved = bd_catalog_save(cat);
    if (saved != BD_OK)
        bd_logf(log, log_ctx, "%s, so the test files left stay on the drive: %s", bd_save_failed_words(saved),
                bd_catalog_error(cat));
    else
        remove_test_files(dir, NULL, &stats->files_left); /* an empty folder, or test files never recorded */
    bd_media_space_again(cat, media_id, 0);
    bd_logf(log, log_ctx, "the test data is gone from the drive, so there is nothing to read back: the test is forgotten");
    return bd_fail(cat, BD_ERR_NOT_FOUND, "the test data is gone from the drive; test it again");
}

bd_status bd_drive_test_read(bd_catalog *cat, int64_t media_id, bd_drive_test_stats *stats, bd_log_fn log, void *log_ctx)
{
    memset(stats, 0, sizeof(*stats));
    stats->first_bad_at = -1;
    bd_cancel_reset(cat);
    uint64_t seed = 0;
    int64_t written = 0, fb = 0, meant = 0;
    int w = waiting(cat, media_id, &seed, &written, &fb, &meant);
    if (w < 0) return bd_fail_db(cat, "read the drive test");
    if (w == 0 || fb <= 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no test data waits to be read back on that drive");
    char *root;
    bd_status s = drive_root(cat, media_id, &root);
    if (s != BD_OK) return s;
    char *dir = test_dir(cat, root);
    unsigned char *buf = malloc(CHUNK), want[SECTOR];
    if (!dir || !buf) {
        free(dir);
        free(buf);
        free(root);
        return BD_ERR_NOMEM;
    }
    if (written <= 0) {
        s = test_data_gone(cat, media_id, dir, stats, log, log_ctx);
        free(dir);
        free(buf);
        free(root);
        return s;
    }
    bd_stat_t dst;
    int dir_there = bd_stat_ex(dir, &dst);
    if ((dir_there == 1 || (dir_there == 0 && !dst.is_dir)) && bd_media_present(cat, media_id)) {
        s = test_data_gone(cat, media_id, dir, stats, log, log_ctx);
        free(dir);
        free(buf);
        free(root);
        return s;
    }
    int plug = same_plug(cat, media_id, root);
    stats->same_plug = plug == 1;
    stats->plug_unknown = plug < 0;
    int64_t nfiles = (written + fb - 1) / fb, missing = 0;
    stats->bytes_planned = written;
    stats->bytes_meant = meant;
    char sz[32], sz2[32], sz3[32];
    bd_logf(log, log_ctx, "reading back %s of test data in %lld file%s", size_text(written, sz, sizeof(sz)), (long long)nfiles,
            nfiles == 1 ? "" : "s");
    bd_progress_begin(cat, "test read", nfiles, written);
    int64_t job = bd_job_start(cat, "drive test", media_id);
    int gone = 0, cancelled = 0;
    for (int64_t i = 1; i <= nfiles && !gone && !cancelled; i++) {
        int64_t start = (i - 1) * fb;
        int64_t size = written - start < fb ? written - start : fb;
        char *path = test_file(dir, i);
        if (!path) {
            s = BD_ERR_NOMEM;
            break;
        }
        bd_report_file(cat, stats->files, path + strlen(dir) + 1, size);
        /* From the drive, not from what the PC kept of it. */
        bd_drop_cached(path);
        FILE *f = bd_fopen(path, "rb");
        int64_t done = 0;
        int broke = !f;
        bd_stat_t fst;
        /* Not there: test data gone, which says nothing of the drive. */
        int absent = !f && bd_stat_ex(path, &fst) == 1;
        if (absent) missing++;
        while (f && done < size) {
            if (bd_cancelled(cat)) {
                cancelled = 1;
                break;
            }
            size_t want_n = size - done < CHUNK ? (size_t)(size - done) : CHUNK;
            size_t got = fread(buf, 1, want_n, f);
            got -= got % SECTOR;
            for (size_t k = 0; k < got; k += SECTOR) {
                int64_t at = start + done + (int64_t)k;
                make_sector(want, seed, (uint64_t)at);
                if (!memcmp(buf + k, want, SECTOR)) {
                    stats->bytes_good += SECTOR;
                } else {
                    stats->bytes_bad += SECTOR;
                    if (stats->first_bad_at < 0) stats->first_bad_at = at;
                }
            }
            done += (int64_t)got;
            stats->bytes_read += (int64_t)got;
            bd_io_tick((int64_t)got);
            if (got < want_n) {
                broke = 1; /* short, or it could not be read */
                break;
            }
        }
        if (f) fclose(f);
        free(path);
        if (cancelled) break;
        if (broke && !bd_media_present(cat, media_id)) {
            gone = 1;
            break;
        }
        if (done < size && !absent) {
            /* There, but cut short or unreadable: wrong as well. */
            stats->bytes_bad += size - done;
            if (stats->first_bad_at < 0 || stats->first_bad_at > start + done) stats->first_bad_at = start + done;
        }
        stats->files++;
    }
    free(buf);
    bd_report(cat, stats->files, NULL, 1);
    bd_progress_end(cat);

    if (s != BD_OK) {
        /* out of memory: nothing recorded */
    } else if (cancelled) {
        s = bd_fail_cancelled(cat);
    } else if (gone) {
        s = bd_fail_drive_gone(cat, media_id, "\"%s\" stopped answering or was unplugged while the test data was read back", NULL);
    } else if (missing && !stats->bytes_bad) {
        /* Test files gone (some or all), and those there read back right:
         * gone, not read back wrong. Only test data that is there and
         * reads back wrong or short fails a drive. */
        if (bd_media_present(cat, media_id))
            s = test_data_gone(cat, media_id, dir, stats, log, log_ctx);
        else
            s = bd_fail_drive_gone(cat, media_id, "\"%s\" stopped answering or was unplugged while the test data was read back", NULL);
    } else if (written < meant && !stats->bytes_bad && stats->bytes_good == written) {
        /* A test cut short, by a drive that went away or was full before
         * its time: a fault may be in the part that was never written.
         * That is no pass: nothing is recorded, an earlier result stays,
         * and the drive can be tested again (critique 0.26.0, 3). */
        stats->cut_short = 1;
        forget_waiting(cat, media_id);
        s = save_now(cat, "the test data stays on the drive");
        if (s == BD_OK) {
            bd_logf(log, log_ctx,
                    "not a full test: %s of test data read back as written, but the test was to cover %s; the drive did not pass,"
                    " test it again",
                    size_text(written, sz, sizeof(sz)), size_text(meant, sz2, sizeof(sz2)));
            remove_test_files(dir, NULL, &stats->files_left);
            if (stats->files_left)
                bd_logf(log, log_ctx, "%lld test file%s could not be removed from the drive", (long long)stats->files_left,
                        stats->files_left == 1 ? "" : "s");
        }
    } else if (!stats->bytes_bad && stats->bytes_good == written &&
               (stats->failed_covered = failed_covers_more(cat, media_id, written)) > 0) {
        /* A smaller test than the one the drive failed says nothing of the
         * part where the fault may be: it stays failed. */
        stats->cut_short = 1;
        forget_waiting(cat, media_id);
        s = save_now(cat, "the test data stays on the drive");
        if (s == BD_OK) {
            bd_logf(log, log_ctx,
                    "%s of test data read back as written, but the test the drive failed covered %s: it still counts as failed",
                    size_text(written, sz, sizeof(sz)), size_text(stats->failed_covered, sz2, sizeof(sz2)));
            remove_test_files(dir, NULL, &stats->files_left);
            if (stats->files_left)
                bd_logf(log, log_ctx, "%lld test file%s could not be removed from the drive", (long long)stats->files_left,
                        stats->files_left == 1 ? "" : "s");
        }
    } else {
        stats->passed = stats->bytes_bad == 0 && stats->bytes_good == written;
        s = record_result(cat, media_id, stats->passed, stats->passed ? NULL : "read", written, stats->bytes_good,
                          stats->bytes_bad, stats->first_bad_at);
        /* The result lasts before the test data goes: a saved catalog
         * that still waited for test data no longer there would find it
         * gone, and the test would have to be made again. */
        if (s == BD_OK) s = save_now(cat, "the test data stays on the drive");
        if (s == BD_OK) {
            if (stats->passed)
                bd_logf(log, log_ctx, "the drive passed the test: all %s of test data read back as written",
                        size_text(written, sz, sizeof(sz)));
            else
                bd_logf(log, log_ctx,
                        "the drive failed the test: %s of the %s of test data read back wrong or not at all, the first"
                        " %s into it; it holds less than it says, and its copies do not count",
                        size_text(stats->bytes_bad, sz, sizeof(sz)), size_text(written, sz2, sizeof(sz2)),
                        size_text(stats->first_bad_at, sz3, sizeof(sz3)));
            int64_t removed = 0;
            remove_test_files(dir, &removed, &stats->files_left);
            if (stats->files_left)
                bd_logf(log, log_ctx, "%lld test file%s could not be removed from the drive", (long long)stats->files_left,
                        stats->files_left == 1 ? "" : "s");
        }
    }
    bd_job_finish(cat, job, s == BD_ERR_CANCELLED ? "stopped" : s != BD_OK ? "failed" : stats->passed ? "done" : "partial",
                  stats->files, stats->bytes_bad ? 1 : 0, stats->bytes_read);
    bd_media_space_again(cat, media_id, 0); /* the test data's room is free again (critique 0.26.0, 30) */
    free(dir);
    free(root);
    return s;
}

bd_status bd_drive_test_remove(bd_catalog *cat, int64_t media_id, int64_t *removed)
{
    if (removed) *removed = 0;
    char *root;
    bd_status s = drive_root(cat, media_id, &root);
    if (s != BD_OK) return s;
    char *dir = test_dir(cat, root);
    int check = bd_needs_check(root) == 1;
    free(root);
    if (!dir) return BD_ERR_NOMEM;
    if (check) {
        free(dir);
        return bd_fail(cat, BD_ERR_INVALID, "no test data was removed: " BD_WHY_NEEDS_CHECK);
    }
    /* Forgotten, and saved so, before any test file goes: a power cut
     * between would leave a saved catalog waiting for test data partly
     * gone. */
    forget_waiting(cat, media_id);
    s = save_now(cat, "no test data was removed");
    if (s != BD_OK) {
        free(dir);
        return s;
    }
    int64_t left = 0;
    remove_test_files(dir, removed, &left);
    free(dir);
    bd_media_space_again(cat, media_id, 0);
    if (left) return bd_fail(cat, BD_ERR_IO, "%lld test file%s could not be removed from the drive", (long long)left,
                               left == 1 ? "" : "s");
    return BD_OK;
}

void bd_drive_test_tidy(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    /* One that runs now, in this window or in another BRODALF that has the
     * database, writes to them. */
    if (bd_catalog_read_only(cat) || cat->reading || bd_jobs_running(cat)) return;
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? test_dir(cat, root) : NULL;
    bd_stat_t st;
    if (dir && bd_stat(dir, &st) == 0 && st.is_dir && bd_needs_check(root) != 1) {
        int64_t written = 0, fb = 0;
        int w = waiting(cat, media_id, NULL, &written, &fb, NULL);
        tidy_walk t = {dir, 0, 0, 0};
        if (w > 0 && written > 0 && fb > 0) t.keep = (written + fb - 1) / fb;
        if (w >= 0) {
            if (w > 0 && !t.keep) forget_waiting(cat, media_id);
            bd_walk(dir, tidy_cb, NULL, &t);
            bd_rmdir_empty(dir);
        }
        if (t.removed) {
            char sz[32];
            bd_logf(log, log_ctx, t.removed == 1 ? "removed %lld test file (%s) that a drive test cut short left on the drive"
                                                 : "removed %lld test files (%s) that a drive test cut short left on the drive",
                    (long long)t.removed, size_text(t.bytes, sz, sizeof(sz)));
            bd_media_space_again(cat, media_id, 0);
        }
    }
    free(dir);
    free(root);
}

bd_status bd_drive_test_unreadable(bd_catalog *cat, int64_t media_id)
{
    int64_t written = 0;
    int w = waiting(cat, media_id, NULL, &written, NULL, NULL);
    if (w < 0) return bd_fail_db(cat, "read the drive test");
    if (w == 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no test data waits to be read back on that drive");
    return record_result(cat, media_id, 0, "unreadable", written, 0, written, 0);
}

bd_status bd_drive_test_get(bd_catalog *cat, int64_t media_id, bd_drive_test_info *out)
{
    memset(out, 0, sizeof(*out));
    out->first_bad_at = -1;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT result, COALESCE(tested_ms,0), COALESCE(tested_bytes,0), COALESCE(good_bytes,0),"
                           " COALESCE(bad_bytes,0), first_bad, COALESCE(why,''), seed IS NOT NULL AND COALESCE(written_bytes,0)>0,"
                           " COALESCE(written_ms,0),"
                           " COALESCE(written_bytes,0), COALESCE(free_bytes,0), COALESCE(file_bytes,0), seed, planned_seed,"
                           " COALESCE(planned_bytes,0) FROM media_test WHERE media_id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive test");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *result = (const char *)sqlite3_column_text(q, 0);
        const char *why = (const char *)sqlite3_column_text(q, 6);
        out->failed = result && !strcmp(result, "failed");
        out->state = sqlite3_column_int(q, 7) ? BD_DRIVE_TEST_WAITING
                     : out->failed           ? BD_DRIVE_TEST_FAILED
                     : result                ? BD_DRIVE_TEST_PASSED
                                             : BD_DRIVE_TEST_NONE;
        out->tested_ms = sqlite3_column_int64(q, 1);
        out->bytes_tested = sqlite3_column_int64(q, 2);
        out->bytes_good = sqlite3_column_int64(q, 3);
        out->bytes_bad = sqlite3_column_int64(q, 4);
        if (sqlite3_column_type(q, 5) != SQLITE_NULL) out->first_bad_at = sqlite3_column_int64(q, 5);
        out->write_failed = out->failed && !strcmp(why, "write");
        out->unreadable = out->failed && !strcmp(why, "unreadable");
        out->written_ms = sqlite3_column_int64(q, 8);
        out->bytes_written = sqlite3_column_int64(q, 9);
        out->free_bytes = sqlite3_column_int64(q, 10);
        if (out->state == BD_DRIVE_TEST_WAITING)
            out->bytes_meant = meant_bytes(cat, out->bytes_written, sqlite3_column_int64(q, 11), out->free_bytes,
                                           (const char *)sqlite3_column_text(q, 12), (const char *)sqlite3_column_text(q, 13),
                                           sqlite3_column_int64(q, 14));
    }
    sqlite3_finalize(q);
    char *root = bd_connected_root(cat, media_id);
    if (root) {
        char *dir = test_dir(cat, root);
        count_walk c = {0, 0};
        bd_stat_t st;
        if (dir && bd_stat(dir, &st) == 0 && st.is_dir) bd_walk(dir, count_cb, NULL, &c);
        out->files_on_drive = c.n;
        out->bytes_on_drive = c.bytes;
        free(dir);
        free(root);
    }
    return BD_OK;
}
