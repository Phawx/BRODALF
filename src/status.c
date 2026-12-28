/* What each drive holds and when it was last backed up to or checked, and
 * a list of every file to open in a spreadsheet. All of it only reads the
 * catalog. */
#include "internal.h"
#include "platform.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_text(char *dst, size_t cap, const unsigned char *src)
{
    snprintf(dst, cap, "%s", src ? (const char *)src : "");
}

static bd_status media_status(bd_catalog *cat, int64_t media_id, int counts, bd_media_status *out)
{
    memset(out, 0, sizeof(*out));
    int64_t reads = cat->reads_failed;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive");
    sqlite3_bind_int64(q, 1, media_id);
    int found = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    if (!found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");

    /* Live files: the file as it is now is here (current), only an older
     * version is, or it changed since and could not be read (behind;
     * critique 0.26.0, 1), or nothing of it is (not_here); of an extra
     * place, only starred files are missing (full pass 0.23.0, U64). Counted
     * for all drives at once (survey.c). */
    bd_db_lock(cat);
    const bd_survey *all = counts ? bd_survey_get(cat) : NULL;
    const bd_survey_drive *d = all ? bd_survey_drive_of(all, media_id) : NULL;
    if (d) {
        out->files_current = d->files_current;
        out->bytes_current = d->bytes_current;
        out->files_behind = d->files_behind;
        out->bytes_behind = d->bytes_behind;
        out->files_stopped = d->files_stopped;
        out->bytes_stopped = d->bytes_stopped;
        out->files_not_here = d->files_not_here;
        out->bytes_not_here = d->bytes_not_here;
        out->deleted_kept = d->deleted_kept;
        out->old_versions = d->old_versions;
        out->old_bytes = d->old_bytes;
        out->copies_never_read = d->never_read;
        out->left_out_kept = d->left_out_kept;
    }
    bd_db_unlock(cat);
    if (counts && !d) return bd_rows_failed(cat, reads, "count the files on the drive");
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(state<>'unreadable'),0), COALESCE(SUM(state='unreadable'),0),"
                                    " (SELECT drive_read_errors(standing) FROM media WHERE id=?1) FROM copies WHERE media_id=?1 AND state<>'ok'",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the copies on the drive");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->copies_bad = sqlite3_column_int64(q, 0);
        out->copies_unreadable = sqlite3_column_int64(q, 1);
        out->read_errors = sqlite3_column_int(q, 2);
    }
    sqlite3_finalize(q);

    /* Set up again as wiped: a check before that was of the old disk's
     * contents, and the copies marked missing then went with the wipe
     * (critique 0.21.0, 31). */
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MAX(finished_ms),0) FROM jobs WHERE media_id=? AND kind='wiped'", -1, &q,
                           NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive's last check");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) out->wiped_ms = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    /* A backup from before it was set up again as wiped was to the old
     * disk's contents: not its last backup now (critique 0.25.0, 37). */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT started_ms, COALESCE(finished_ms,0), status, files_done, files_failed, COALESCE(copies_made,0) FROM jobs"
                           " WHERE kind='backup' AND media_id=?1 AND id>COALESCE((SELECT MAX(id) FROM jobs WHERE media_id=?1 AND kind='wiped'),0)"
                           " ORDER BY id DESC LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive's last backup");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->last_backup_ms = sqlite3_column_int64(q, 0);
        out->last_backup_end_ms = sqlite3_column_int64(q, 1);
        copy_text(out->last_backup_status, sizeof(out->last_backup_status), sqlite3_column_text(q, 2));
        out->last_backup_files = sqlite3_column_int64(q, 3);
        out->last_backup_failed = sqlite3_column_int64(q, 4);
        /* Copies the backup found there already and took in (critique 0.25.0, 32). */
        int64_t made = sqlite3_column_int64(q, 5);
        if (counts && out->last_backup_end_ms && made > out->last_backup_files) out->last_backup_adopted = made - out->last_backup_files;
    }
    sqlite3_finalize(q);

    if (out->wiped_ms) {
        if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*), COALESCE(SUM(v.id IS NOT n.current_version_id OR n.deleted=1),0)"
                                        " FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                                        " WHERE c.media_id=?1 AND c.state='missing'"
                                        " AND COALESCE(c.last_quick_check_ms,0)<=?2 AND COALESCE(c.last_full_check_ms,0)<=?2",
                               -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "count the copies on the drive");
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int64(q, 2, out->wiped_ms);
        if (sqlite3_step(q) == SQLITE_ROW) {
            out->copies_wiped = sqlite3_column_int64(q, 0);
            out->copies_wiped_old = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
        if (out->copies_wiped > out->copies_bad) out->copies_wiped = out->copies_bad;
        if (out->copies_wiped_old > out->copies_wiped) out->copies_wiped_old = out->copies_wiped;
    }

    /* Bad and unreadable copies no backup writes again: of older versions or of deleted
     * files (full pass 0.23.0, U30). Those the user accepted are left out
     * of copies_bad too. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COALESCE(SUM(a.copy_id IS NULL AND c.state<>'unreadable'),0), COALESCE(SUM(a.copy_id IS NULL AND c.state<>'unreadable' AND EXISTS("
                           "   SELECT 1 FROM copies g WHERE g.version_id=c.version_id AND g.state='ok' AND g.media_id<>c.media_id"
                           "   AND " BD_SQL_USABLE("g") " AND g.media_id NOT IN (SELECT id FROM media WHERE secondary<>0))),0),"
                           " COALESCE(SUM(a.copy_id IS NOT NULL AND c.state<>'unreadable'),0),"
                           " COALESCE(SUM(a.copy_id IS NULL AND c.state='unreadable'),0), COALESCE(SUM(a.copy_id IS NOT NULL AND c.state='unreadable'),0)"
                           " FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                           " LEFT JOIN copies_accepted a ON a.copy_id=c.id"
                           " WHERE c.media_id=?1 AND c.state<>'ok' AND (v.id IS NOT n.current_version_id OR n.deleted=1)"
                           " AND NOT (?2>0 AND c.state='missing' AND COALESCE(c.last_quick_check_ms,0)<=?2"
                           "          AND COALESCE(c.last_full_check_ms,0)<=?2)",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the copies on the drive");
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, out->wiped_ms);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->copies_bad_old = sqlite3_column_int64(q, 0);
        out->copies_bad_old_elsewhere = sqlite3_column_int64(q, 1);
        out->copies_bad -= sqlite3_column_int64(q, 2);
        if (out->copies_bad < 0) out->copies_bad = 0;
        out->copies_unreadable_old = sqlite3_column_int64(q, 3);
        out->copies_unreadable -= sqlite3_column_int64(q, 4);
        if (out->copies_unreadable < 0) out->copies_unreadable = 0;
    }
    sqlite3_finalize(q);

    if (sqlite3_prepare_v2(cat->db,
                           "SELECT finished_ms, kind, status FROM jobs WHERE media_id=?1 AND finished_ms IS NOT NULL"
                           " AND kind IN ('check','quick check','full check','read back')"
                           " AND id>COALESCE((SELECT MAX(id) FROM jobs WHERE media_id=?1 AND kind='wiped'),0) ORDER BY id DESC LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive's last check");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->last_check_ms = sqlite3_column_int64(q, 0);
        copy_text(out->last_check_kind, sizeof(out->last_check_kind), sqlite3_column_text(q, 1));
        copy_text(out->last_check_status, sizeof(out->last_check_status), sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);

    /* The database's copy on it, as last put there; on a drive plugged in
     * now, what the copies there say when that is newer. */
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(revision,0), COALESCE(written_ms,0), COALESCE(failed_ms,0),"
                                    " COALESCE(failed_revision,0), COALESCE(list_missing_rev,0) FROM media_catalog WHERE media_id=?",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            out->catalog_revision = sqlite3_column_int64(q, 0);
            out->catalog_written_ms = sqlite3_column_int64(q, 1);
            out->catalog_failed_ms = sqlite3_column_int64(q, 2);
            out->catalog_failed_revision = sqlite3_column_int64(q, 3);
            out->list_missing_rev = sqlite3_column_int64(q, 4);
        }
        sqlite3_finalize(q);
    }
    out->catalog_misses = bd_media_copy_misses(cat, media_id);
    if (out->catalog_misses < 0) out->catalog_misses = 0; /* it has none at all: catalog_revision 0 */
    /* A cut just after the list took its name leaves the note behind: on a
     * drive plugged in now, a list of that revision at its own name is
     * there, so it is not missing (critique 0.25.0, 60). */
    if (out->list_missing_rev > 0) {
        char *root = bd_connected_root(cat, media_id);
        char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
        char name[64], tag[9];
        bd_line_tag(cat, tag);
        snprintf(name, sizeof(name), "newest-copies-r%08lld-%s.txt", (long long)out->list_missing_rev, tag);
        char *p = dir ? bd_path_join(dir, name) : NULL;
        bd_stat_t st;
        if (p && bd_stat(p, &st) == 0 && st.is_file && st.size > 0) out->list_missing_rev = 0;
        free(p);
        free(dir);
        free(root);
    }
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(write_refused,0), COALESCE(write_refused_ms,0) FROM media WHERE id=?", -1, &q,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            out->write_refused = sqlite3_column_int(q, 0);
            out->write_refused_ms = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    char *root = bd_connected_root(cat, media_id);
    bd_drive_catalog dc;
    if (root && bd_media_catalog_newest(cat, media_id, &dc) == BD_OK) {
        if (dc.revision > out->catalog_revision) {
            out->catalog_revision = dc.revision;
            out->catalog_written_ms = dc.written_ms;
        }
        free(dc.path);
    }
    free(root);
    out->catalog_failed_later = out->catalog_failed_ms && out->last_backup_end_ms && out->catalog_revision &&
                                out->catalog_written_ms >= out->last_backup_end_ms;
    out->opens_with_earlier = bd_media_opens_with_earlier(cat, media_id, 0);
    out->opens_with_old_key = bd_media_opens_with_earlier(cat, media_id, 1);
    return BD_OK;
}

bd_status bd_media_status_get(bd_catalog *cat, int64_t media_id, bd_media_status *out)
{
    return media_status(cat, media_id, 1, out);
}

bd_status bd_media_status_light(bd_catalog *cat, int64_t media_id, bd_media_status *out)
{
    return media_status(cat, media_id, 0, out);
}

bd_status bd_media_accept_old_bad(bd_catalog *cat, int64_t media_id, int64_t *accepted)
{
    if (accepted) *accepted = 0;
    if (!cat || !cat->db) return BD_ERR_INVALID;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR IGNORE INTO copies_accepted(copy_id, accepted_ms)"
                           " SELECT c.id, ?2 FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                           " WHERE c.media_id=?1 AND c.state<>'ok' AND (v.id IS NOT n.current_version_id OR n.deleted=1)",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "accept the damaged copies of older versions");
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, bd_now_ms());
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "accept the damaged copies of older versions");
    if (accepted) *accepted = sqlite3_changes(cat->db);
    bd_catalog_mark_changed(cat);
    return BD_OK;
}

/* ---- The file list as CSV ----------------------------------------------- */

/* Days since 1970-01-01 to a calendar date (Howard Hinnant's algorithm). */
static void civil_from_days(int64_t z, int *y, int *m, int *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

void bd_format_utc(int64_t ms, char *out, size_t cap)
{
    if (ms <= 0) { snprintf(out, cap, "%s", ""); return; }
    int64_t secs = ms / 1000;
    int64_t days = secs / 86400, rem = secs % 86400;
    int y, mo, d;
    civil_from_days(days, &y, &mo, &d);
    snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, (int)(rem / 3600), (int)(rem / 60 % 60),
             (int)(rem % 60));
}

/* One quoted field. A text that a spreadsheet would read as a formula
 * gets a leading ' so it shows as text. A path (is_path) is written with
 * Windows' separators on Windows; any other text, like a drive's label or
 * where it is kept ("shelf 2/3"), is written as it is. */
static int put_field(FILE *f, const char *s, int is_path, int last)
{
    if (!s) s = "";
    if (fputc('"', f) == EOF) return -1;
    if (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' || s[0] == '\t' || s[0] == '\r')
        fputc('\'', f);
    for (const char *p = s; *p; p++) {
#ifdef _WIN32
        char c = is_path && *p == '/' ? '\\' : *p;
#else
        (void)is_path;
        char c = *p;
#endif
        if (c == '"') fputc('"', f);
        fputc(c, f);
    }
    fputc('"', f);
    return fputs(last ? "\r\n" : ",", f) == EOF ? -1 : 0;
}

static int put_number(FILE *f, int64_t v, int last)
{
    return fprintf(f, "%lld%s", (long long)v, last ? "\r\n" : ",") < 0 ? -1 : 0;
}

static int ends_with_ci(const char *s, const char *end)
{
    size_t n = strlen(s), e = strlen(end);
    if (n < e) return 0;
    for (size_t i = 0; i < e; i++) {
        char a = s[n - e + i], b = end[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

/* 1 when path is the catalog's own file or one of the files it keeps
 * beside it (its log and its lock), by
 * name or as the same file under another name (a link): an export there
 * would spoil the database (full pass 0.23.0, U04). A name ending in
 * .brodalf is refused too: it is some database, never a file list. */
static int export_target_refused(bd_catalog *cat, const char *path)
{
    static const char *const ends[] = {".brodalf", ".brodalf.lock", ".brodalf-wal", ".brodalf.new"};
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++)
        if (ends_with_ci(path, ends[i])) return 1;
    char *log = bd_sprintf("%s-wal", cat->path);
    const char *own[] = {cat->path, log, cat->lock_path};
    int hit = 0;
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]) && !hit; i++) {
        if (!own[i]) continue;
        if (strcmp(own[i], path) == 0 || bd_same_file(own[i], path) == 1) hit = 1;
    }
    free(log);
    return hit;
}

#define EXPORT_TMP_MAX 100

bd_status bd_export_csv(bd_catalog *cat, const char *path, int replace, int64_t *out_rows)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (out_rows) *out_rows = 0;
    if (export_target_refused(cat, path))
        return bd_fail(cat, BD_ERR_INVALID, "%s is the database or one of its own files: give the file list another name", path);
    bd_stat_t pst;
    int there = bd_stat_ex(path, &pst);
    if (there == 0 && pst.is_dir) return bd_fail(cat, BD_ERR_INVALID, "%s is a folder: give the file list a file name", path);
    /* On a drive that needs a check (bd_needs_check) nothing there is
     * written over: on FAT and exFAT a file there may share its space on
     * the disk with another name, which writing over it would spoil. */
    int check = bd_needs_check(path) == 1;
    if (check && there != 1)
        return bd_fail(cat, BD_ERR_IO,
                       "%s is on a drive that needs a check, so BRODALF does not write over it: choose another name "
                       "or place, or check the drive first (File Explorer: right-click it, Properties, Tools, Check)",
                       path);
    /* A file there is written over only when the person said so (U04). */
    if (there == 0 && !replace)
        return bd_fail(cat, BD_ERR_EXISTS, "%s is already there: give another file name (nothing was written)", path);
    sqlite3_stmt *q;
    bd_facts_done(cat, bd_facts_get(cat)); /* brought up to date for BD_SQL_FACT */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT s.path, n.rel_path, n.size, n.mtime_ns, CASE WHEN n.deleted=0 THEN 0 WHEN n.left_out THEN 2 ELSE 1 END,"
                           " (SELECT COUNT(*) FROM versions v WHERE v.node_id=n.id),"
                           /* Counted as at-risk counts them: by disk (two folders on one
                            * disk are one), and only copies that count (not on a drive
                            * marked lost or broken, failing, failed a test, on the
                            * file's own disk, nor in an extra place); those that do
                            * not count are still listed, and say so (critique 0.23.0,
                            * U32). */
                           " CASE WHEN " BD_SQL_NOT_CURRENT("n") " THEN 0 ELSE " BD_SQL_FACT("n", BD_FACT_COPIES) " END,"
                           " (SELECT group_concat(lbl, '; ') FROM (SELECT DISTINCT m.label ||"
                           "   CASE WHEN trim(COALESCE(m.location,''))<>'' THEN ' (' || trim(m.location) || ')' ELSE '' END ||"
                           "   CASE WHEN m.secondary=1 THEN ' (extra place)' WHEN NOT (" BD_SQL_COUNTS("c") ")"
                           "    THEN ' (does not count)' ELSE '' END ||"
                           "   CASE WHEN " BD_SQL_NOT_CURRENT("n") " THEN ' (as it was before it changed)' ELSE '' END AS lbl"
                           "   FROM copies c JOIN media m ON m.id=c.media_id"
                           "   WHERE c.version_id=n.current_version_id AND c.state='ok' AND m.retired_ms IS NULL"
                           /* Another disk of a drive only where no drive has it, as the tree. */
                           "    AND (m.secondary<>" BD_STR(BD_OTHER_DISK) " OR NOT EXISTS(SELECT 1 FROM copies dc JOIN media dm ON dm.id=dc.media_id"
                           "     WHERE dc.version_id=c.version_id AND dc.state='ok' AND dm.retired_ms IS NULL AND dm.secondary<>" BD_STR(BD_OTHER_DISK) "))"
                           "   ORDER BY m.label COLLATE NOCASE))"
                           " FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.is_dir=0"
                           " ORDER BY s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files");
    /* Written whole to a file of its own beside path, then renamed over
     * it: a disk that fills part way, or a power cut, leaves a file that
     * was there as it was (U04). */
    char *tmp = NULL;
    FILE *f = NULL;
    for (int k = 0; k < EXPORT_TMP_MAX && !f; k++) {
        free(tmp);
        tmp = bd_temp_name(path, k);
        if (!tmp) {
            sqlite3_finalize(q);
            return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
        }
        errno = 0;
        f = bd_fopen_new(tmp);
        if (!f && errno != EEXIST) break;
    }
    if (!f) {
        int e = errno;
        free(tmp);
        sqlite3_finalize(q);
        return bd_fail_io(cat, BD_ERR_IO, e, "cannot write %s", path);
    }
    /* A byte order mark, so Excel reads the names as UTF-8. */
    int rc = fputs("\xEF\xBB\xBF", f) == EOF ? -1 : 0;
    if (rc == 0)
        rc = fputs("\"Folder\",\"File\",\"Size (bytes)\",\"Modified (UTC)\",\"Deleted from the folder\","
                   "\"Versions\",\"Drives with the file as it is now\",\"On drives\"\r\n",
                   f) == EOF ? -1 : 0;
    int64_t rows = 0;
    while (rc == 0 && bd_row(cat, q)) {
        char when[32];
        int64_t mtime_ns = sqlite3_column_int64(q, 3);
        bd_format_utc(mtime_ns > 0 ? mtime_ns / 1000000 : 0, when, sizeof(when));
        int deleted = sqlite3_column_int(q, 4);
        rc = put_field(f, (const char *)sqlite3_column_text(q, 0), 1, 0);
        if (rc == 0) rc = put_field(f, (const char *)sqlite3_column_text(q, 1), 1, 0);
        if (rc == 0) rc = put_number(f, sqlite3_column_int64(q, 2), 0);
        if (rc == 0) rc = put_field(f, when, 0, 0);
        /* Left out by a skip rule is not deleted: it is still in its
         * folder (U142). */
        if (rc == 0) rc = put_field(f, deleted == 1 ? "yes" : deleted == 2 ? "no (left out by a skip rule)" : "no", 0, 0);
        if (rc == 0) rc = put_number(f, sqlite3_column_int64(q, 5), 0);
        if (rc == 0) rc = put_field(f, (const char *)sqlite3_column_text(q, 7), 0, 0);
        if (rc == 0) rc = put_number(f, sqlite3_column_int64(q, 6), 1);
        rows++;
    }
    sqlite3_finalize(q);
    int e = rc != 0 || ferror(f) ? (errno ? errno : EIO) : 0;
    if (!e && bd_fsync(f) != 0) e = errno ? errno : EIO;
    if (fclose(f) != 0 && !e) e = errno ? errno : EIO;
    int placed = e ? -1 : check ? bd_rename_noreplace(tmp, path) : bd_rename_replace(tmp, path);
    if (placed == -1 && !e) e = errno ? errno : EIO;
    if (placed == -1) bd_remove(tmp); /* only BRODALF's own file: path is as it was */
    free(tmp);
    if (placed == -2) return bd_fail(cat, BD_ERR_IO, "the disk did not confirm that %s was written", path);
    if (placed != 0) return bd_fail_io(cat, BD_ERR_IO, e, "cannot write %s", path);
    if (out_rows) *out_rows = rows;
    return bd_rows_ok(cat, reads, BD_OK);
}
