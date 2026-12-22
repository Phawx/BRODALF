/* Compressing a backup drive, when the person asks.
 *
 * BRODALF uses Windows' own file compression (NTFS): the copies stay
 * ordinary files that any Windows PC reads without BRODALF, and Windows
 * makes them smaller on the drive and whole again as they are read. It is
 * set on BRODALF's folder on the drive and on every folder and file in it;
 * a compressed folder makes the files later copied into it compressed
 * too, so backups after that need nothing more. Nothing here runs by
 * itself.
 *
 * An encrypted drive is left out: encrypted copies look like random data,
 * which cannot be made smaller. So are drives formatted exFAT or FAT32,
 * which cannot compress files, and every drive outside Windows.
 *
 * Changing a file's compression rewrites its data on the drive, and a
 * power cut while it is rewritten may leave it torn. So before any copy is
 * rewritten, the time it was last read back is cleared and the catalog
 * saved (it is due for a check, which reads it); each file changed is
 * flushed as it is changed, through the handle that changed it
 * (bd_fs_set_compressed), and one the drive does not confirm is said; and
 * when the drive goes, it stops there. */
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

int (*bd_test_fs_compressed)(const char *path) = NULL;
int (*bd_test_fs_set_compressed)(const char *path, int on) = NULL;

static int fs_compressed(const char *path)
{
    return bd_test_fs_compressed ? bd_test_fs_compressed(path) : bd_fs_compressed(path);
}

int bd_test_compress_flush_errno = 0;

/* 0 changed and flushed, -1 not changed, -2 changed but not confirmed
 * written (bd_fs_set_compressed). */
static int fs_set_compressed(const char *path, int on)
{
    if (!bd_test_fs_set_compressed) return bd_fs_set_compressed(path, on);
    int rc = bd_test_fs_set_compressed(path, on);
    bd_stat_t st;
    if (rc == 0 && bd_test_compress_flush_errno && bd_stat(path, &st) == 0 && st.is_file) rc = -2;
    return rc;
}

static int fs_can_compress(const char *path)
{
    return bd_test_fs_set_compressed ? 1 : bd_fs_can_compress(path);
}

/* The drive's folder for this catalog, <root>/BRODALF/<catalog uuid>, when
 * it is plugged in. */
static char *drive_dir(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    char *dir = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT root FROM temp.connected WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return NULL;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        char *base = bd_path_join((const char *)sqlite3_column_text(q, 0), "BRODALF");
        if (base) dir = bd_path_join(base, bd_catalog_uuid(cat));
        free(base);
    }
    sqlite3_finalize(q);
    return dir;
}

static const char *cannot_why(bd_catalog *cat, int64_t media_id, const char *dir)
{
#ifndef _WIN32
    if (!bd_test_fs_set_compressed)
        return "Compressing a drive uses Windows' own file compression, so it works only on Windows.";
#endif
    if (bd_media_encrypted(cat, media_id))
        return "This drive is encrypted. Encrypted copies look like random data, which cannot be made smaller.";
    if (!fs_can_compress(dir))
        return "This drive cannot compress files: it is not formatted NTFS (exFAT and FAT32 drives cannot).";
    return NULL;
}

bd_status bd_media_compression(bd_catalog *cat, int64_t media_id, int *can, int *on, const char **why)
{
    *can = 0;
    *on = 0;
    if (why) *why = NULL;
    char *dir = drive_dir(cat, media_id);
    if (!dir) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not plugged in");
    const char *no = cannot_why(cat, media_id, dir);
    if (why) *why = no;
    *can = no == NULL;
    *on = fs_compressed(dir) == 1;
    free(dir);
    return BD_OK;
}

typedef struct {
    bd_catalog *cat;
    int64_t media_id;
    const char *dir;
    int on, counting;
    int64_t total_files, total_bytes;
    int64_t to_change;     /* counting: files whose compression changes */
    sqlite3_stmt *unread;  /* counting: clears a copy's read-back time, by its path */
    sqlite3_stmt *unread_id; /* ... by its id */
    bd_copy_folds *folds;  /* counting: the drive's copies, letter case aside */
    int db_failed;
    bd_compress_stats *stats;
    bd_log_fn log;
    void *log_ctx;
    int cancelled, gone;
} compress_walk;

static int compress_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    compress_walk *w = ctx;
    /* The drive's ID file is left as it is, and not counted: it is tiny,
     * and torn by a power cut while it was rewritten, the drive could not
     * be told. */
    if (st->is_file && strcmp(rel, BD_MEDIA_FILE) == 0) return 0;
    if (w->counting) {
        if (st->is_file) {
            w->total_files++;
            w->total_bytes += st->size;
            /* A copy here that is rewritten is read back again before it
             * counts as read back. */
            char *path = bd_path_join(w->dir, rel);
            if (!path) return 1;
            if (fs_compressed(path) != w->on) {
                w->to_change++;
                sqlite3_reset(w->unread);
                sqlite3_bind_text(w->unread, 2, rel, -1, SQLITE_STATIC);
                if (sqlite3_step(w->unread) != SQLITE_DONE) w->db_failed = 1;
                sqlite3_reset(w->unread);
                /* No copy has this very path: one whose path differs only
                 * in letter case is this file where the drive ignores case
                 * (all of them are marked: more read back, never fewer). */
                if (!w->db_failed && sqlite3_changes(w->cat->db) == 0) {
                    int64_t *ids = NULL;
                    size_t n = 0;
                    int found = bd_copy_folds_find(w->folds, rel, &ids, &n);
                    if (found < 0) w->db_failed = 1;
                    for (size_t i = 0; found > 0 && i < n && !w->db_failed; i++) {
                        sqlite3_reset(w->unread_id);
                        sqlite3_bind_int64(w->unread_id, 1, ids[i]);
                        if (sqlite3_step(w->unread_id) != SQLITE_DONE) w->db_failed = 1;
                        sqlite3_reset(w->unread_id);
                    }
                    free(ids);
                }
            }
            free(path);
            if (w->db_failed) return 1;
        }
        return 0;
    }
    if (bd_cancelled(w->cat)) {
        w->cancelled = 1;
        return 1;
    }
    char *path = bd_path_join(w->dir, rel);
    if (!path) return 1;
    if (st->is_dir) {
        /* So the files later copied into it come out compressed (or not). */
        int rc = fs_compressed(path) != w->on ? fs_set_compressed(path, w->on) : 0;
        if (rc != 0) {
            if (!bd_media_present(w->cat, w->media_id)) {
                w->gone = 1;
                free(path);
                return 1;
            }
            if (rc == -2) bd_logf(w->log, w->log_ctx, "the drive did not confirm that the folder %s was changed", rel);
            else bd_logf(w->log, w->log_ctx, "cannot change the folder %s", rel);
        }
        free(path);
        return 0;
    }
    if (!st->is_file) {
        free(path);
        return 0;
    }
    bd_compress_stats *s = w->stats;
    s->files++;
    s->bytes += st->size;
    bd_report_file(w->cat, s->files, rel, st->size);
    if (fs_compressed(path) != w->on) {
        int rc = fs_set_compressed(path, w->on);
        if (rc == 0) {
            s->changed++;
        } else {
            if (!bd_media_present(w->cat, w->media_id)) {
                w->gone = 1;
                free(path);
                return 1;
            }
            /* Its copy is due for a check already (its read-back time was
             * cleared before it was rewritten). */
            s->failed++;
            if (rc == -2) bd_logf(w->log, w->log_ctx, "the drive did not confirm that %s was written; the next check reads it", rel);
            else bd_logf(w->log, w->log_ctx, "cannot %s %s (another program may have it open)", w->on ? "compress" : "uncompress", rel);
        }
    }
    bd_io_tick(st->size);
    int64_t room = bd_fs_size_on_disk(path);
    s->bytes_on_disk += room >= 0 ? room : st->size;
    free(path);
    return 0;
}

bd_status bd_media_set_compression(bd_catalog *cat, int64_t media_id, int on, bd_compress_stats *stats, bd_log_fn log,
                                   void *log_ctx)
{
    memset(stats, 0, sizeof(*stats));
    bd_cancel_reset(cat);
    char *dir = drive_dir(cat, media_id);
    if (!dir) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not plugged in");
    const char *no = cannot_why(cat, media_id, dir);
    /* Making a drive's files whole again is allowed wherever Windows can
     * compress files, even on an encrypted drive. */
    if (no && (on || !bd_fs_can_compress(dir))) {
        free(dir);
        return bd_fail(cat, BD_ERR_INVALID, "%s", no);
    }
    /* Each copy is rewritten where it is: nothing on a drive that needs a
     * check is written over (bd_needs_check). */
    if (bd_needs_check(dir) == 1) {
        free(dir);
        return bd_fail(cat, BD_ERR_INVALID, "%s: " BD_WHY_NEEDS_CHECK,
                       on ? "nothing was compressed" : "nothing was made whole again");
    }
    bd_status s = BD_OK;
    compress_walk w;
    memset(&w, 0, sizeof(w));
    w.cat = cat;
    w.media_id = media_id;
    w.dir = dir;
    w.on = on ? 1 : 0;
    w.counting = 1;
    w.stats = stats;
    w.log = log;
    w.log_ctx = log_ctx;
    /* Before any copy is rewritten: each one to be is due for a check, and
     * the catalog is saved so (a power cut while one is rewritten may tear
     * it). */
    if (sqlite3_prepare_v2(cat->db, "UPDATE copies SET last_full_check_ms=NULL WHERE media_id=?1 AND path_on_media=?2", -1,
                           &w.unread, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "UPDATE copies SET last_full_check_ms=NULL WHERE id=?1", -1, &w.unread_id, NULL) !=
            SQLITE_OK ||
        !(w.folds = bd_copy_folds_new(cat, media_id, 0))) {
        sqlite3_finalize(w.unread);
        sqlite3_finalize(w.unread_id);
        free(dir);
        return bd_fail_db(cat, "mark the copies to read back");
    }
    sqlite3_bind_int64(w.unread, 1, media_id);
    int txn = bd_exec(cat, "BEGIN") == 0;
    int walked = bd_walk(dir, compress_cb, NULL, &w);
    sqlite3_finalize(w.unread);
    sqlite3_finalize(w.unread_id);
    bd_copy_folds_free(w.folds);
    w.unread = w.unread_id = NULL;
    w.folds = NULL;
    if (txn && bd_exec(cat, w.db_failed || walked != 0 ? "ROLLBACK" : "COMMIT") != 0) w.db_failed = 1;
    if (w.db_failed || walked != 0) {
        free(dir);
        return w.db_failed ? bd_fail_db(cat, "mark the copies to read back") : bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }
    if (w.to_change) {
        bd_status saved = bd_catalog_save(cat);
        if (saved != BD_OK) {
            char why[sizeof(cat->err)];
            snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
            free(dir);
            return bd_fail(cat, saved, "%s, so nothing on the drive was changed: %s", bd_save_failed_words(saved), why);
        }
    }
    bd_progress_begin(cat, on ? "compress" : "uncompress", w.total_files, w.total_bytes);
    int64_t job = bd_job_start(cat, on ? "compress" : "uncompress", media_id);
    int top = fs_set_compressed(dir, w.on);
    if (top != 0) {
        /* No copy rewritten yet: it stops before any is. */
        s = !bd_media_present(cat, media_id) ? bd_fail_drive_gone(cat, media_id, "\"%s\" was unplugged or stopped answering", NULL)
            : top == -2 ? bd_fail(cat, BD_ERR_IO, "the drive did not confirm that BRODALF's folder on it was changed, so no copy was rewritten")
                        : bd_fail(cat, BD_ERR_IO, "cannot change BRODALF's folder on the drive");
    } else {
        w.counting = 0;
        int stopped = bd_walk(dir, compress_cb, NULL, &w) != 0;
        if (w.gone)
            s = bd_fail_drive_gone(cat, media_id,
                                   "\"%s\" was unplugged or stopped answering: what was changed until then stays, and the next "
                                   "check reads it", NULL);
        else if (w.cancelled) s = bd_fail_cancelled(cat);
        else if (stopped) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }
    bd_report(cat, stats->files, NULL, 1);
    bd_progress_end(cat);
    bd_job_finish(cat, job, s == BD_ERR_CANCELLED ? "stopped" : s != BD_OK ? "failed" : stats->failed ? "partial" : "done",
                  stats->files, stats->failed, stats->bytes);
    if (stats->changed) bd_media_space_again(cat, media_id, 0);
    if (s == BD_OK)
        bd_logf(log, log_ctx, "%s: %lld files, %lld changed, %lld could not be", on ? "compressed" : "uncompressed",
                (long long)stats->files, (long long)stats->changed, (long long)stats->failed);
    free(dir);
    return s;
}
