/* Jobs cut short (table jobs_open).
 *
 * While a job that writes or marks runs on a catalog (a backup, a restore,
 * a check, a read back, compressing or uncompressing a drive, the drive
 * test, a copy of the database to a drive; not a scan, which a later scan
 * simply does again), a row in the database names it. The row is on the disk
 * before the job does anything and goes when it ends, however it ended. One
 * found when the database is opened is of a job that was cut short: a power
 * cut, a crash, a forced shutdown or the program being ended, as nothing
 * else leaves it there. It is marked so and kept until
 * bd_catalog_job_cut_seen, so a job that starts before the person is told
 * does not wipe it out. A reader (bd_catalog_open_read) tells of it too, and
 * leaves it as it is. */
#include "internal.h"

#include "pagefile.h"

#include <stdlib.h>
#include <string.h>

void bd_jobs_opened(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int any = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM jobs_open WHERE cut=0 LIMIT 1", -1, &q, NULL) == SQLITE_OK) {
        any = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    /* What a backup had copied last may be whole on its drive and not be
     * recorded here (unlisted.c). */
    if (any)
        bd_exec(cat, "INSERT OR REPLACE INTO settings(key, value) SELECT 'unlisted_due:'||media_id, '1' FROM jobs_open WHERE cut=0 AND kind='backup' AND media_id IS NOT NULL;"
                     " UPDATE jobs_open SET cut=1");
}

void bd_jobs_running_add(bd_catalog *cat, int64_t job_id, const char *kind, int64_t media_id, const char *detail,
                         int64_t started_ms)
{
    if (!cat || !kind || strcmp(kind, "scan") == 0 || strcmp(kind, "bit-rot scan") == 0) return;
    sqlite3_stmt *q;
    int64_t before = cat->changes;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO jobs_open(job_id, kind, media_id, detail, started_ms) VALUES(?,?,?,?,?)", -1, &q,
                           NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, job_id);
    sqlite3_bind_text(q, 2, kind, -1, SQLITE_STATIC);
    if (media_id) sqlite3_bind_int64(q, 3, media_id);
    sqlite3_bind_text(q, 4, detail ? detail : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 5, started_ms);
    if (sqlite3_step(q) != SQLITE_DONE)
        bd_applog("cannot note that a job (%s) runs: if it is cut short, BRODALF cannot say so later (%s)", kind, sqlite3_errmsg(cat->db));
    sqlite3_finalize(q);
    bd_catalog_noted(cat, before);
}

int bd_jobs_running(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int any = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM jobs_open WHERE cut=0 LIMIT 1", -1, &q, NULL) != SQLITE_OK) return 1;
    any = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return any;
}

/* A running job's detail, changed as it moves on: a copy of the database
 * that is on the drive, and whose list of newest copies is not yet, says
 * "list" (critique 0.24.0, U206). */
void bd_jobs_running_detail(bd_catalog *cat, int64_t job_id, const char *detail)
{
    sqlite3_stmt *q;
    if (!cat) return;
    int64_t before = cat->changes;
    if (sqlite3_prepare_v2(cat->db, "UPDATE jobs_open SET detail=?2 WHERE job_id=?1 AND cut=0", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, job_id);
    sqlite3_bind_text(q, 2, detail ? detail : "", -1, SQLITE_STATIC);
    sqlite3_step(q);
    sqlite3_finalize(q);
    bd_catalog_noted(cat, before);
}

/* Not flushed on its own: the next change is, or the save that follows. */
void bd_jobs_running_remove(bd_catalog *cat, int64_t job_id)
{
    sqlite3_stmt *q;
    if (!cat) return;
    int64_t before = cat->changes;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM jobs_open WHERE job_id=? AND cut=0", -1, &q, NULL) != SQLITE_OK) return;
    int lazy = bd_pf_lazy(cat->pf, 1);
    sqlite3_bind_int64(q, 1, job_id);
    sqlite3_step(q);
    sqlite3_finalize(q);
    bd_pf_lazy(cat->pf, lazy);
    bd_catalog_noted(cat, before);
}

/* ---- Public ------------------------------------------------------------- */

int bd_catalog_job_cut_at(bd_catalog *cat, int i, bd_job_cut *out)
{
    sqlite3_stmt *q;
    int found = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!cat || !cat->db || i < 0) return 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT o.kind, COALESCE(m.uuid,''), COALESCE(m.label,''), COALESCE(m.id,0), o.detail, o.started_ms,"
                           " (SELECT COUNT(*) FROM jobs_open WHERE cut<>0)"
                           " FROM jobs_open o LEFT JOIN media m ON m.id=o.media_id WHERE o.cut<>0 ORDER BY o.id LIMIT 1 OFFSET ?",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int(q, 1, i);
    if (sqlite3_step(q) == SQLITE_ROW) {
        found = 1;
        if (out) {
            snprintf(out->kind, sizeof(out->kind), "%s", (const char *)sqlite3_column_text(q, 0));
            snprintf(out->media_uuid, sizeof(out->media_uuid), "%s", (const char *)sqlite3_column_text(q, 1));
            snprintf(out->media_label, sizeof(out->media_label), "%s", (const char *)sqlite3_column_text(q, 2));
            out->media_id = sqlite3_column_int64(q, 3);
            snprintf(out->detail, sizeof(out->detail), "%s", (const char *)sqlite3_column_text(q, 4));
            out->started_ms = sqlite3_column_int64(q, 5);
            out->count = sqlite3_column_int(q, 6);
        }
    }
    sqlite3_finalize(q);
    return found;
}

int bd_catalog_job_cut(bd_catalog *cat, bd_job_cut *out) { return bd_catalog_job_cut_at(cat, 0, out); }

void bd_catalog_job_cut_seen(bd_catalog *cat)
{
    if (!cat || !cat->db || !bd_catalog_job_cut_at(cat, 0, NULL)) return;
    int64_t before = cat->changes;
    bd_exec(cat, "DELETE FROM jobs_open WHERE cut<>0");
    bd_catalog_noted(cat, before);
}
