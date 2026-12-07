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
 * saved (it is due for a check, which reads it); the files changed are
 * flushed in groups; and when the drive goes, it stops there. */
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define GROUP_FILES 256
#define GROUP_BYTES (64 * 1024 * 1024)

int (*bd_test_fs_compressed)(const char *path) = NULL;
int (*bd_test_fs_set_compressed)(const char *path, int on) = NULL;

static int fs_compressed(const char *path)
{
    return bd_test_fs_compressed ? bd_test_fs_compressed(path) : bd_fs_compressed(path);
}

static int fs_set_compressed(const char *path, int on)
{
    return bd_test_fs_set_compressed ? bd_test_fs_set_compressed(path, on) : bd_fs_set_compressed(path, on);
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
    sqlite3_stmt *unread;  /* counting: clears a copy's read-back time */
    int db_failed;
    bd_compress_stats *stats;
    bd_log_fn log;
    void *log_ctx;
    int cancelled, gone;
    char *group[GROUP_FILES]; /* files changed, not flushed yet */
    char *group_rel[GROUP_FILES];
    size_t ng;
    int64_t group_bytes;
} compress_walk;

int bd_test_compress_flush_errno = 0;

/* Flush the files changed since the last flush, all at once, once the
 * drive is known to be still there. One the drive does not confirm is
 * said; its copy is due for a check already (its read-back time was
 * cleared before it was rewritten). 0, or -1 when the drive is gone. */
static int group_flush(compress_walk *w)
{
    int rc = 0;
    if (w->ng && !w->gone && !bd_media_present(w->cat, w->media_id)) w->gone = 1;
    if (w->gone) {
        rc = -1;
    } else if (w->ng) {
        int failed[GROUP_FILES];
        bd_fsync_paths(w->group, w->ng, failed);
        for (size_t i = 0; i < w->ng; i++) {
            if (bd_test_compress_flush_errno) failed[i] = bd_test_compress_flush_errno;
            if (!failed[i]) continue;
            w->stats->changed--;
            w->stats->failed++;
            bd_logf(w->log, w->log_ctx, "the drive did not confirm that %s was written; the next check reads it", w->group_rel[i]);
        }
    }
    for (size_t i = 0; i < w->ng; i++) {
        free(w->group[i]);
        free(w->group_rel[i]);
    }
    w->ng = 0;
    w->group_bytes = 0;
    return rc;
}

static int compress_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    compress_walk *w = ctx;
    if (w->counting) {
        if (st->is_file) {
            w->total_files++;
            w->total_bytes += st->size;
            /* A copy here that is rewritten is read back again before it
             * counts as read back. */
            char *path = bd_path_join(w->dir, rel);
            if (!path) return 1;
            if (fs_compressed(path) != w->on && strcmp(rel, BD_MEDIA_FILE) != 0) {
                w->to_change++;
                sqlite3_reset(w->unread);
                sqlite3_bind_text(w->unread, 2, rel, -1, SQLITE_STATIC);
                if (sqlite3_step(w->unread) != SQLITE_DONE) w->db_failed = 1;
                sqlite3_reset(w->unread);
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
        if (fs_compressed(path) != w->on && fs_set_compressed(path, w->on) != 0) {
            if (!bd_media_present(w->cat, w->media_id)) {
                w->gone = 1;
                free(path);
                return 1;
            }
            bd_logf(w->log, w->log_ctx, "cannot change the folder %s", rel);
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
    /* The drive's ID file is left as it is: it is tiny, and torn by a power
     * cut while it was rewritten, the drive could not be told. */
    if (fs_compressed(path) != w->on && strcmp(rel, BD_MEDIA_FILE) != 0) {
        if (fs_set_compressed(path, w->on) == 0) {
            s->changed++;
            char *r = bd_strdup(rel);
            if (!r) {
                free(path);
                return 1;
            }
            w->group[w->ng] = path;
            w->group_rel[w->ng++] = r;
            w->group_bytes += st->size;
            path = NULL;
            if ((w->ng == GROUP_FILES || w->group_bytes >= GROUP_BYTES) && group_flush(w) != 0) return 1;
        } else {
            if (!bd_media_present(w->cat, w->media_id)) {
                w->gone = 1;
                free(path);
                return 1;
            }
            s->failed++;
            bd_logf(w->log, w->log_ctx, "cannot %s %s (another program may have it open)", w->on ? "compress" : "uncompress", rel);
        }
    }
    bd_io_tick(st->size);
    char *at = path ? path : bd_path_join(w->dir, rel);
    int64_t room = at ? bd_fs_size_on_disk(at) : -1;
    s->bytes_on_disk += room >= 0 ? room : st->size;
    if (at != path) free(at);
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
                           &w.unread, NULL) != SQLITE_OK) {
        free(dir);
        return bd_fail_db(cat, "mark the copies to read back");
    }
    sqlite3_bind_int64(w.unread, 1, media_id);
    int txn = bd_exec(cat, "BEGIN") == 0;
    int walked = bd_walk(dir, compress_cb, NULL, &w);
    sqlite3_finalize(w.unread);
    w.unread = NULL;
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
            return bd_fail(cat, saved, "the catalog could not be saved, so nothing on the drive was changed: %s", why);
        }
    }
    bd_progress_begin(cat, on ? "compress" : "uncompress", w.total_files, w.total_bytes);
    int64_t job = bd_job_start(cat, on ? "compress" : "uncompress", media_id);
    if (fs_set_compressed(dir, w.on) != 0) {
        s = bd_media_present(cat, media_id) ? bd_fail(cat, BD_ERR_IO, "cannot change BRODALF's folder on the drive")
                                             : bd_fail(cat, BD_ERR_DRIVE_GONE, "the drive was unplugged or stopped answering");
    } else {
        w.counting = 0;
        int stopped = bd_walk(dir, compress_cb, NULL, &w) != 0;
        /* What was changed is flushed, also when it stops here. */
        if (group_flush(&w) != 0) w.gone = 1;
        if (w.gone)
            s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                        "the drive was unplugged or stopped answering: what was changed until then stays, and the next "
                        "check reads it");
        else if (w.cancelled) s = bd_fail_cancelled(cat);
        else if (stopped) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }
    bd_report(cat, stats->files, NULL, 1);
    bd_progress_end(cat);
    for (size_t i = 0; i < w.ng; i++) {
        free(w.group[i]);
        free(w.group_rel[i]);
    }
    bd_job_finish(cat, job, s == BD_ERR_CANCELLED ? "stopped" : s != BD_OK ? "failed" : stats->failed ? "partial" : "done",
                  stats->files, stats->failed, stats->bytes);
    if (s == BD_OK)
        bd_logf(log, log_ctx, "%s: %lld files, %lld changed, %lld could not be", on ? "compressed" : "uncompressed",
                (long long)stats->files, (long long)stats->changed, (long long)stats->failed);
    free(dir);
    return s;
}
