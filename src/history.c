/* How every file was after any scan or backup.
 *
 * The clock is the number of a job (jobs.id): a later job has a higher one,
 * whatever the PC's clock said. A row of nodes says how a file or folder is
 * since the job nodes.since; past has a row for each time that was
 * otherwise. Triggers on nodes write past, so no writer can forget to, and
 * a change outside a job is refused (bd_job). Two changes in one job leave
 * no row for what was in between: nobody saw that as the end of a job.
 *
 * bd_state_at gives how everything was after a job. A date becomes a job
 * once, in bd_then_get: the last job that began before it, in the order of
 * the jobs. That is the one place where times are compared. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* ---- the job a change belongs to ----------------------------------------- */

void bd_job_began(bd_catalog *cat, int64_t id)
{
    bd_db_lock(cat);
    cat->jobs_open++;
    if (id) cat->job_top = id;
    bd_db_unlock(cat);
}

void bd_job_ended(bd_catalog *cat)
{
    bd_db_lock(cat);
    if (cat->jobs_open > 0) cat->jobs_open--;
    bd_db_unlock(cat);
}

int64_t bd_edit_begin(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t id = 0, now = bd_now_ms();
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO jobs(kind, started_ms, finished_ms, status) VALUES('edit',?1,?1,'done')", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, now);
        if (sqlite3_step(q) == SQLITE_DONE) id = sqlite3_last_insert_rowid(cat->db);
        sqlite3_finalize(q);
    }
    bd_job_began(cat, id);
    return id;
}

void bd_edit_end(bd_catalog *cat)
{
    bd_job_ended(cat);
}

int64_t bd_last_job(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT MAX(id) FROM jobs", -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

/* bd_job(): the job running now, for what it changes (of several, the one
 * that began last), or what bd_history_as says. */
static void job_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    bd_catalog *cat = sqlite3_user_data(ctx);
    (void)argc;
    (void)argv;
    if (cat->job_as) {
        sqlite3_result_int64(ctx, cat->job_as);
        return;
    }
    if (cat->jobs_open < 1 || !cat->job_top) {
        sqlite3_result_error(ctx, "a file was changed outside a job", -1);
        return;
    }
    cat->job_changes = 1;
    sqlite3_result_int64(ctx, cat->job_top);
}

void bd_history_as(bd_catalog *cat, int64_t job)
{
    cat->job_as = job;
}

int bd_history_commit(bd_catalog *cat)
{
    char sql[96];
    if (!cat->job_changes) return 0;
    cat->job_changes = 0;
    snprintf(sql, sizeof(sql), "UPDATE jobs SET changed=1 WHERE id=%lld AND changed=0", (long long)cat->job_top);
    return sqlite3_exec(cat->db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

/* ---- what writes past ----------------------------------------------------- */

#define ALL(r) BD_SQL_STATE(r ".") "," r ".current_version_id," r ".mtime_ns," r ".btime_ns," r ".source_id," r ".rel_path"
#define PLACE(r) "(" r ".source_id," r ".rel_path)"
static const char TRIGGERS[] =
    "CREATE TEMP TRIGGER nodes_past AFTER UPDATE OF deleted, left_out, unread, cloud, current_version_id, mtime_ns, btime_ns, source_id,"
    "  rel_path ON main.nodes WHEN (" ALL("OLD") ") IS NOT (" ALL("NEW") ") AND OLD.since<bd_job()"
    " BEGIN"
    "  INSERT INTO past(node_id, from_job, to_job, state, version_id, mtime_ns, btime_ns, source_id, rel_path)"
    "   VALUES(OLD.id, OLD.since, bd_job(), " BD_SQL_STATE("OLD.") ", OLD.current_version_id, OLD.mtime_ns, OLD.btime_ns,"
    "   CASE WHEN " PLACE("OLD") " IS NOT " PLACE("NEW") " THEN OLD.source_id END,"
    "   CASE WHEN " PLACE("OLD") " IS NOT " PLACE("NEW") " THEN OLD.rel_path END);"
    "  UPDATE nodes SET since=bd_job() WHERE id=OLD.id;"
    " END;"
    /* A second change in one job writes no row, but the name it had before
     * the job is kept: a scan marks a file gone and then finds it moved. */
    "CREATE TEMP TRIGGER nodes_past_name AFTER UPDATE OF source_id, rel_path ON main.nodes"
    " WHEN " PLACE("OLD") " IS NOT " PLACE("NEW") " AND OLD.since=bd_job()"
    " BEGIN"
    "  UPDATE past SET source_id=OLD.source_id, rel_path=OLD.rel_path WHERE node_id=OLD.id AND to_job=OLD.since AND rel_path IS NULL;"
    " END;"
    /* That a backup copied a version stays known when its copies are no
     * longer recorded (the drive was forgotten): BD_SQL_TAKEN. */
    "CREATE TEMP TRIGGER versions_taken BEFORE DELETE ON main.copies"
    " BEGIN UPDATE versions SET taken_job=MIN(COALESCE(taken_job, OLD.job), OLD.job) WHERE id=OLD.version_id; END;";

int bd_history_begin(bd_catalog *cat)
{
    if (sqlite3_create_function_v2(cat->db, "bd_job", 0, SQLITE_UTF8, cat, job_fn, NULL, NULL, NULL) != SQLITE_OK) return -1;
    return bd_exec(cat, TRIGGERS);
}

int bd_there_repair(bd_catalog *cat, const char *schema)
{
    char sql[400];
    snprintf(sql, sizeof(sql),
             "UPDATE %s.nodes SET " BD_SQL_IS_THERE " WHERE deleted=0 AND (left_out<>0 OR deleted_ack<>0);"
             " UPDATE %s.past SET state=state-" BD_STR(BD_PAST_LEFT_OUT) " WHERE state&(" BD_STR(BD_PAST_DELETED) "|" BD_STR(BD_PAST_LEFT_OUT) ")=" BD_STR(BD_PAST_LEFT_OUT),
             schema, schema);
    return bd_exec(cat, sql) == 0 ? 0 : -1;
}

/* ---- how it was ------------------------------------------------------------ */

int bd_state_at(bd_catalog *cat, int64_t job)
{
    sqlite3_stmt *q;
    if (bd_exec(cat, "DELETE FROM temp.then_job; DELETE FROM temp.then_state") != 0) return -1;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO temp.then_job(job) VALUES(?)", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, job);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE ||
        sqlite3_prepare_v2(cat->db,
#define NAME_THEN(col)                                                                                      \
    " COALESCE(p." col ", (SELECT x." col " FROM past x WHERE x.node_id=n.id AND x.from_job>p.from_job AND x.rel_path IS NOT NULL" \
    "  ORDER BY x.from_job LIMIT 1), n." col ")"
                           "INSERT INTO temp.then_state(node_id, state, version_id, mtime_ns, btime_ns, source_id, rel_path)"
                           " SELECT n.id, COALESCE(p.state," BD_STR(BD_PAST_NOT_YET) "), p.version_id, p.mtime_ns, p.btime_ns,"
                           NAME_THEN("source_id") "," NAME_THEN("rel_path")
                           " FROM nodes n LEFT JOIN past p ON p.node_id=n.id AND p.from_job<=?1 AND p.to_job>?1 WHERE n.since>?1",
#undef NAME_THEN
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, job);
    rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

int bd_is_old(int64_t ms, int64_t age_ms)
{
    int64_t now = bd_now_ms();
    return ms > 0 && (now - ms >= age_ms || ms > now + 120000);
}

/* ---- a date ----------------------------------------------------------------- */

typedef struct { int64_t id, ms; int changed, steady; size_t before; } job_time;

/* The PC's clock may have been wrong for a while. Of the jobs in their
 * order, the most whose times go upward are taken to have the right time
 * (steady); one later than now has not. */
static void find_steady(job_time *v, size_t n, int64_t now)
{
    size_t *top = calloc(n + 1, sizeof(*top)), len = 0; /* top[k]: the job a row of k+1 upward times ends with, the earliest such */
    if (!top) return;
    for (size_t i = 0; i < n; i++) {
        /* Set right by a moment, as clocks are all the time. */
        if (i && v[i].ms < v[i - 1].ms && v[i].ms >= v[i - 1].ms - 120000) v[i].ms = v[i - 1].ms;
        if (v[i].ms > now) continue;
        size_t lo = 0, hi = len;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            if (v[top[mid]].ms <= v[i].ms) lo = mid + 1;
            else hi = mid;
        }
        v[i].before = lo ? top[lo - 1] : SIZE_MAX;
        top[lo] = i;
        if (lo == len) len++;
    }
    for (size_t i = len ? top[len - 1] : SIZE_MAX; i != SIZE_MAX; i = v[i].before) v[i].steady = 1;
    free(top);
}

bd_status bd_then_get(bd_catalog *cat, int64_t before_ms, int64_t source_id, bd_then *out)
{
    memset(out, 0, sizeof(*out));
    if (before_ms <= 0) return BD_OK;
    sqlite3_stmt *q;
    job_time *v = NULL;
    size_t n = 0, cap = 0;
    int64_t now = bd_now_ms() + 120000;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, started_ms, changed FROM jobs ORDER BY id", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "find the scan of that date");
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (n == cap) {
            size_t c = cap ? cap * 2 : 256;
            job_time *p = realloc(v, c * sizeof(*p));
            if (!p) break;
            v = p;
            cap = c;
        }
        memset(&v[n], 0, sizeof(*v));
        v[n].id = sqlite3_column_int64(q, 0);
        v[n].ms = sqlite3_column_int64(q, 1);
        v[n++].changed = sqlite3_column_int(q, 2);
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) {
        free(v);
        return bd_fail_db(cat, "find the scan of that date");
    }
    find_steady(v, n, now);
    size_t at = SIZE_MAX;
    for (size_t i = 0; i < n; i++)
        if (v[i].steady && v[i].ms < before_ms) at = i;
    if (at != SIZE_MAX) out->job = v[at].id;
    /* Jobs next to it whose time is wrong, and that changed something: each
     * may have been before the date or after. */
    for (size_t i = at == SIZE_MAX ? 0 : at + 1; i < n && !v[i].steady; i++) out->unsure |= v[i].changed;
    /* Or it is the job taken whose time is wrong, and not that of one before
     * it that says a later one. */
    for (size_t i = 0; at != SIZE_MAX && i < at; i++)
        out->unsure |= !v[i].steady && v[i].changed && v[i].ms > v[at].ms && v[i].ms < before_ms;
    free(v);
    if (sqlite3_prepare_v2(cat->db, "SELECT j.id, j.started_ms FROM jobs j WHERE j.id=(SELECT MAX(r.job_id) FROM root_scans r"
                                    " WHERE r.job_id<=?1 AND (?2=0 OR r.source_id=?2))", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "find the scan of that date");
    sqlite3_bind_int64(q, 1, out->job);
    sqlite3_bind_int64(q, 2, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) out->scan_ms = sqlite3_column_int64(q, 1);
    sqlite3_finalize(q);
    return BD_OK;
}

/* ---- the audit --------------------------------------------------------------- */

int bd_history_audit(bd_catalog *cat, char *differs, size_t cap)
{
    static const struct { const char *what, *sql; } RULES[] = {
        {"the past of a file has a gap, or does not end where the file's row begins",
         "SELECT p.node_id FROM (SELECT node_id, to_job, LEAD(from_job) OVER (PARTITION BY node_id ORDER BY from_job) AS next FROM past) p"
         " JOIN nodes n ON n.id=p.node_id WHERE p.to_job IS NOT COALESCE(p.next, n.since)"},
        {"the past of a file begins with a job there never was", "SELECT node_id FROM past WHERE from_job<1"},
        {"a file changed in a job yet to come", "SELECT id FROM nodes WHERE since>(SELECT MAX(id) FROM jobs)"},
        {"a version of a file's past is not the file's",
         "SELECT p.node_id FROM past p WHERE p.version_id IS NOT NULL AND NOT EXISTS(SELECT 1 FROM versions v WHERE v.id=p.version_id"
         " AND v.node_id=p.node_id)"},
        {"a file that is in its folder is marked as left out, or as seen to be deleted", "SELECT id FROM nodes WHERE deleted=0 AND (left_out<>0 OR deleted_ack<>0)"},
        {"a file that was in its folder is marked as left out then",
         "SELECT node_id FROM past WHERE state&(" BD_STR(BD_PAST_DELETED) "|" BD_STR(BD_PAST_LEFT_OUT) ")=" BD_STR(BD_PAST_LEFT_OUT)},
        {"a file changed in a job that is not recorded", "SELECT id FROM nodes WHERE since NOT IN (SELECT id FROM jobs)"},
    };
    for (size_t i = 0; i < sizeof(RULES) / sizeof(RULES[0]); i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, RULES[i].sql, -1, &q, NULL) != SQLITE_OK) {
            snprintf(differs, cap, "%s", sqlite3_errmsg(cat->db));
            return 1;
        }
        int bad = sqlite3_step(q) == SQLITE_ROW;
        if (bad) snprintf(differs, cap, "%s (%lld)", RULES[i].what, (long long)sqlite3_column_int64(q, 0));
        sqlite3_finalize(q);
        if (bad) return 1;
    }
    return 0;
}
