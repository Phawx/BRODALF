/* Files on this PC that are behind what was backed up last: an older
 * version, or none (nodes.unread BD_UNREAD_OLDER and BD_UNREAD_MISSING).
 *
 * A row of nodes says how a file was backed up last, wherever that was. How
 * it is on this PC is known only of a folder that a scan read here. After a
 * PC was lost, its files come back from the drive at hand, and the database
 * from another one: until a scan went through the whole folder, nothing is
 * known of it, and nothing is said. The setting catch_up.<root> says so: it
 * is there from when the database was recovered, or the root pointed at
 * another folder, until then.
 *
 * What was found here is what a scan of the folder found, and nothing else:
 * the table folder_looks has the jobs that read a root's folder while it was
 * not known how that stands, written with the first change each made. What a
 * take-in, a restore or a recovery wrote is by another job, so it is never
 * taken for something found on this PC. Of each file that such a scan
 * changed, temp.look_base has how it was before the first of them: as it was
 * backed up last. An older version of it here, or none, is not a change by
 * anyone: that is taken back, and the file marked. So it is with the files
 * marked already (look_waits), in any root. Each scan is judged once.
 *
 * A database may know versions that never got a copy: the one a drive has from
 * before a backup's first file knows all that the scan found, and the backup
 * was cut off. So that no drive has the last version says nothing about the
 * person. A file that is not here waits, whatever the drives have: what is
 * brought is then the last version that a drive has, named as an older one;
 * and one that no drive has in any version is named as such until the person
 * says that it is gone (bd_behind_keep). Only a file that is here, and that no
 * drive has a later version of, is taken as it is.
 *
 * A scan that was killed did not get to that: opening the database does it.
 *
 * What is otherwise than it was backed up last, and yet stands as it is, is
 * in the table parted: a file worked on here whose last version from there
 * was never here, one that has an earlier name again, one that was deleted.
 * takein.c marks files in both ways too, in a folder that is known, by what
 * another copy of the database knows; and a restore into the backup root
 * itself marks what it did not bring back (restore_waits, bd_waits_settle). */
#include "internal.h"
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY "catch_up."
/* A drive that is not lost has version v, or one plugged in. */
#define HAS_COPY(v) BD_SQL_RESTORABLE_OWN(v)
/* ... or may have one that is not listed: a drive was not gone through yet
 * (unlisted.c). A file whose last version has no copy waits until it was. */
#define MAY_BE_ON_A_DRIVE "EXISTS(SELECT 1 FROM media dm JOIN settings ds ON ds.key='unlisted_due:'||dm.id WHERE dm.retired_ms IS NULL AND NOT drive_gone(dm.standing))"
#define MAY_HAVE_COPY(v) "(" HAS_COPY(v) " OR " MAY_BE_ON_A_DRIVE ")"

static int run1(bd_catalog *cat, const char *sql, int64_t a, int64_t b)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, a);
    if (sqlite3_bind_parameter_count(q) > 1) sqlite3_bind_int64(q, 2, b);
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {}
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The number the SQL finds with ?1; -1 on an error, 0 for nothing. */
static int64_t one(bd_catalog *cat, const char *sql, int64_t a)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, a);
    int rc = sqlite3_step(q);
    int64_t v = rc == SQLITE_ROW ? sqlite3_column_int64(q, 0) : rc == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(q);
    return v;
}

int bd_behind_from_now(bd_catalog *cat, int64_t source_id)
{
    char key[48], v[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    return bd_setting_get(cat, key, v, sizeof(v)) ? 0 : bd_setting_set(cat, key, "moved");
}

/* Nothing that scans of the root found is held against the last backup. */
static int looks_done(bd_catalog *cat, int64_t source_id)
{
    return run1(cat, "DELETE FROM folder_looks WHERE source_id=?1", source_id, 0) != 0 ||
                   run1(cat, "DELETE FROM look_waits WHERE node_id IN (SELECT id FROM nodes WHERE source_id=?1)", source_id, 0) != 0
               ? -1
               : 0;
}

void bd_behind_none(bd_catalog *cat, int64_t source_id)
{
    char key[48];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    bd_setting_del(cat, key);
    looks_done(cat, source_id);
}

int bd_behind_moved_back(bd_catalog *cat, int64_t source_id)
{
    char key[48], v[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    return bd_setting_get(cat, key, v, sizeof(v)) && strstr(v, "moved") ? bd_setting_del(cat, key) : 0;
}

int bd_behind_into(bd_catalog *cat, int64_t from, int64_t into)
{
    char key[48], to[48], v[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)from);
    snprintf(to, sizeof(to), KEY "%lld", (long long)into);
    if (run1(cat, "INSERT OR IGNORE INTO folder_looks(source_id, job_id, judged) SELECT ?2, job_id, judged FROM folder_looks WHERE source_id=?1", from, into) != 0) return -1;
    if (!bd_setting_get(cat, key, v, sizeof(v))) return 0;
    if (bd_setting_set(cat, to, v) != 0) return -1;
    return bd_setting_del(cat, key);
}

int bd_behind_unknown(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *q;
    int why = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.path, EXISTS(SELECT 1 FROM settings k WHERE k.key='" KEY "'||s.id) FROM sources s WHERE s.active<>0 AND (?1=0 OR s.id=?1)", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    while (sqlite3_step(q) == SQLITE_ROW) {
        bd_stat_t st;
        const char *path = (const char *)sqlite3_column_text(q, 0);
        why |= !path || bd_stat(path, &st) != 0 || !st.is_dir ? BD_UNKNOWN_AWAY : sqlite3_column_int(q, 1) ? BD_UNKNOWN_SCAN : 0;
    }
    sqlite3_finalize(q);
    return why;
}

/* What is at a place where a file waits to be brought back: 1 its last
 * version, 3 a file of the size an earlier one of it had, 0 none of them, as
 * far as can be told without reading all: the scan says what it is. */
static int waits_there(bd_catalog *cat, int64_t node, const char *path, const bd_stat_t *st)
{
    sqlite3_stmt *q;
    char hash[BD_HASH_HEX_LEN + 1];
    int is = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT v.id=n.current_version_id, v.hash, n.mtime_ns, v.mtime_ns FROM nodes n JOIN versions v ON v.node_id=n.id WHERE n.id=?1 AND v.size=?2 ORDER BY 1 DESC", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, node);
    sqlite3_bind_int64(q, 2, st->size);
    while (!is && sqlite3_step(q) == SQLITE_ROW) {
        const char *h = (const char *)sqlite3_column_text(q, 1);
        if (!sqlite3_column_int(q, 0)) is = 3;
        else if (st->mtime_ns == sqlite3_column_int64(q, 2) || st->mtime_ns == sqlite3_column_int64(q, 3)) is = 1;
        else if (st->online_only) is = 1; /* reading it would download it */
        else if (h && bd_hash_file(path, NULL, hash, NULL) == 0 && strcmp(hash, h) == 0) is = 1;
    }
    sqlite3_finalize(q);
    return is;
}

bd_status bd_waits_settle(bd_catalog *cat)
{
    typedef struct { int64_t id, size; int there; } waits_row;
    waits_row *v = NULL;
    size_t n = 0, cap = 0;
    sqlite3_stmt *q, *mark = NULL, *older = NULL, *back = NULL, *drop = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.rel_path, n.unread, n.source_id, s.path, (n.deleted<>0 AND n.left_out=0) OR NOT EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id AND "
                                    BD_SQL_RESTORABLE_OWN("v.id") "), n.deleted, n.left_out FROM restore_waits w JOIN nodes n ON n.id=w.node_id JOIN sources s ON s.id=n.source_id ORDER BY n.source_id",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files a restore has not brought back");
    int64_t root = 0;
    int root_there = 0, rc;
    bd_status s = BD_OK;
    while (s == BD_OK && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        const char *rel = (const char *)sqlite3_column_text(q, 1), *path = (const char *)sqlite3_column_text(q, 4);
        bd_stat_t st;
        if (sqlite3_column_int64(q, 3) != root) {
            root = sqlite3_column_int64(q, 3);
            root_there = path && bd_stat(path, &st) == 0 && st.is_dir;
        }
        if (!root_there || !rel) continue;
        char *at = bd_path_join(path, rel);
        if (!at) { s = bd_fail(cat, BD_ERR_NOMEM, "out of memory"); break; }
        int file = bd_stat(at, &st) == 0 && st.is_file;
        /* One that did not wait before this restore is what it was. */
        int waited = sqlite3_column_int(q, 2) >= BD_UNREAD_OLDER_NO && !sqlite3_column_int(q, 6);
        int there = file && !waited ? 1 : file ? waits_there(cat, sqlite3_column_int64(q, 0), at, &st) : sqlite3_column_int(q, 5) ? 2 : 0;
        free(at);
        /* One a skip rule leaves out: that it waits is all there is to say. */
        if (!file && (waited || (sqlite3_column_int(q, 7) && !there))) continue;
        if (there == 3 && sqlite3_column_int(q, 2) == BD_UNREAD_OLDER) continue;
        if (n == cap) {
            size_t c = cap ? cap * 2 : 256;
            waits_row *more = realloc(v, c * sizeof(*v));
            if (!more) { s = bd_fail(cat, BD_ERR_NOMEM, "out of memory"); break; }
            v = more;
            cap = c;
        }
        v[n].id = sqlite3_column_int64(q, 0);
        v[n].size = file ? st.size : 0;
        v[n++].there = there;
    }
    sqlite3_finalize(q);
    if (s == BD_OK && rc != SQLITE_DONE) s = bd_fail_db(cat, "list the files a restore has not brought back");
    if (s != BD_OK || !n) {
        free(v);
        return s;
    }
    int own = bd_txn_begin(cat);
    bd_history_as(cat, -1);
    int ok = own >= 0 &&
             sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=" BD_STR(BD_UNREAD_MISSING_NO) ", unread_size=NULL, unread_ms=?2 WHERE id=?1", -1, &mark, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=" BD_STR(BD_UNREAD_OLDER_NO) ", unread_size=?2, unread_ms=COALESCE(unread_ms, ?3) WHERE id=?1", -1, &older, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=NULL WHERE id=?1 AND " BD_SQL_BEHIND("nodes"), -1, &back, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "DELETE FROM restore_waits WHERE node_id=?1", -1, &drop, NULL) == SQLITE_OK;
    if (ok) {
        sqlite3_bind_int64(mark, 2, bd_now_ms());
        sqlite3_bind_int64(older, 3, bd_now_ms());
    }
    for (size_t i = 0; ok && i < n; i++) {
        /* 2: it did not wait, and no drive has it: the scan says whether it is gone. */
        sqlite3_stmt *u = v[i].there == 3 ? older : v[i].there ? back : mark;
        sqlite3_reset(u);
        if (u == older) sqlite3_bind_int64(u, 2, v[i].size);
        sqlite3_bind_int64(u, 1, v[i].id);
        ok = sqlite3_step(u) == SQLITE_DONE;
        if (ok && v[i].there && v[i].there != 3) {
            sqlite3_reset(drop);
            sqlite3_bind_int64(drop, 1, v[i].id);
            ok = sqlite3_step(drop) == SQLITE_DONE;
        }
    }
    if (!ok) s = bd_fail_db(cat, "record the files a restore has not brought back");
    sqlite3_finalize(mark);
    sqlite3_finalize(older);
    sqlite3_finalize(back);
    sqlite3_finalize(drop);
    if (own >= 0 && bd_txn_end(cat, own, ok) != 0 && s == BD_OK) s = bd_fail_db(cat, "record the files a restore has not brought back");
    bd_history_as(cat, 0);
    free(v);
    return s;
}

int bd_waits_drop(bd_catalog *cat, int64_t source_id)
{
#define WAITS_OF "(SELECT w.node_id FROM restore_waits w JOIN nodes wn ON wn.id=w.node_id WHERE ?1=0 OR wn.source_id=?1)"
    if (one(cat, "SELECT EXISTS" WAITS_OF, source_id) == 0) return 0;
    bd_history_as(cat, -1);
    int rc = run1(cat, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL WHERE unread=" BD_STR(BD_UNREAD_MISSING_NO) " AND id IN " WAITS_OF, source_id, 0) ||
             run1(cat, "DELETE FROM restore_waits WHERE node_id IN " WAITS_OF, source_id, 0);
    bd_history_as(cat, 0);
    return rc ? -1 : 0;
}

int bd_behind_marks_tidy(bd_catalog *cat)
{
    /* None: nothing is written, so a scan that finds nothing is no change. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM parted LIMIT 1", -1, &q, NULL) != SQLITE_OK) return -1;
    int any = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    if (!any) return 0;
    return bd_exec(cat,
                   "DELETE FROM parted WHERE kind=" BD_STR(BD_PARTED_CONTENTS) " AND (NOT (EXISTS(SELECT 1 FROM copies c WHERE c.version_id=parted.version_id AND c.state='ok') OR " MAY_BE_ON_A_DRIVE ")"
                   "  OR EXISTS(SELECT 1 FROM nodes n WHERE n.id=parted.node_id AND n.deleted=0 AND n.current_version_id=parted.version_id));"
                   " DELETE FROM parted WHERE kind=" BD_STR(BD_PARTED_NAME) " AND EXISTS(SELECT 1 FROM nodes n WHERE n.id=parted.node_id AND (n.deleted<>0 OR n.rel_path=parted.rel_path"
                   /* Another file has that name, and does not wait for another one itself. */
                   "  OR EXISTS(SELECT 1 FROM nodes o WHERE o.source_id=n.source_id AND o.rel_path=parted.rel_path AND o.deleted=0 AND o.id<>n.id"
                   "    AND NOT EXISTS(SELECT 1 FROM parted w WHERE w.node_id=o.id AND w.kind=" BD_STR(BD_PARTED_NAME) "))));"
                   " DELETE FROM parted WHERE kind=" BD_STR(BD_PARTED_DELETED) " AND EXISTS(SELECT 1 FROM nodes n WHERE n.id=parted.node_id AND (n.deleted<>0 OR n.current_version_id IS NOT parted.version_id))");
}

bd_status bd_behind_begin(bd_catalog *cat)
{
    /* What was marked was so on the PC the copy is from. The rows say how
     * the files were backed up last, and a scan says how they are here. */
    int own = bd_txn_begin(cat);
    bd_history_as(cat, -1);
    int ok = own >= 0 &&
             bd_exec(cat, "INSERT OR REPLACE INTO settings(key, value) SELECT '" KEY "'||id, 'recovered' FROM sources WHERE COALESCE(last_scan_ms,0)>0;"
                          " UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) " WHERE is_dir=0 AND unread<>0 AND " BD_SQL_BEHIND("nodes") ";"
                          " DELETE FROM restore_waits; DELETE FROM folder_looks; DELETE FROM look_waits") == 0;
    bd_history_as(cat, 0);
    if (own >= 0 && bd_txn_end(cat, own, ok) != 0) ok = 0;
    return ok ? BD_OK : bd_fail_db(cat, "note that the database was recovered");
}

int bd_behind_look(bd_catalog *cat, int64_t source_id)
{
    /* Nearly always: nothing is written, so a scan that finds nothing is no
     * change. */
    if (one(cat, "SELECT EXISTS(SELECT 1 FROM settings WHERE key='" KEY "'||?1) OR EXISTS(SELECT 1 FROM nodes n INDEXED BY nodes_unread WHERE n.is_dir=0 AND n.source_id=?1 AND n.unread<>0 AND n.left_out=0 AND "
                 BD_SQL_BEHIND("n") ")", source_id) == 0)
        return 0;
    return run1(cat, "INSERT OR IGNORE INTO look_waits(node_id) SELECT n.id FROM nodes n INDEXED BY nodes_unread WHERE n.is_dir=0 AND n.source_id=?1 AND n.unread<>0 AND n.left_out=0 AND "
                     BD_SQL_BEHIND("n"), source_id, 0) != 0 ||
                   run1(cat, "INSERT OR IGNORE INTO folder_looks(source_id, job_id) SELECT ?1, ?2 WHERE EXISTS(SELECT 1 FROM settings WHERE key='" KEY "'||?1)"
                             " OR EXISTS(SELECT 1 FROM look_waits w JOIN nodes n ON n.id=w.node_id WHERE n.source_id=?1)", source_id, cat->job_top) != 0
               ? -1
               : 0;
}

/* SQL: job was one that read the folder of root r (folder_looks). */
#define LOOKED(r, job) "EXISTS(SELECT 1 FROM folder_looks fl WHERE fl.source_id=" r " AND fl.job_id=" job ")"
/* SQL: ... and what it found was not judged yet. */
#define FOUND_NOW(r, job) "EXISTS(SELECT 1 FROM folder_looks fl WHERE fl.source_id=" r " AND fl.job_id=" job " AND fl.judged=0)"
/* SQL: no scan went through all of root r since its folder is another one;
 * nor was it pointed at the folder above it, or one inside it, in this scan:
 * what is outside it now was left out on purpose. */
#define UNKNOWN(r) "(EXISTS(SELECT 1 FROM settings ks WHERE ks.key='" KEY "'||" r ") AND " r " NOT IN (SELECT source_id FROM temp.root_shifts))"
/* SQL: contents v (of versions) were had by another file under the name that
 * file n has here. */
#define HAD_HERE(n, v)                                                                                      \
    "EXISTS(SELECT 1 FROM past kp JOIN versions kv ON kv.node_id=kp.node_id WHERE kp.source_id=" n ".source_id AND kp.rel_path=" n ".rel_path" \
    " AND kp.node_id<>" n ".id AND kv.hash=" v ".hash)"
/* The files of root r a drive restored from had: none of them is from a job
 * after this one, by those that are here as they were backed up last. */
#define HERE_UNTIL(r)                                                                                       \
    "COALESCE((SELECT MAX(hv.first_job) FROM nodes h JOIN versions hv ON hv.id=h.current_version_id WHERE h.source_id=" r " AND h.is_dir=0 AND h.deleted=0 AND h.unread=0" \
    "  AND NOT " LOOKED("h.source_id", "h.since") " AND h.id NOT IN (SELECT id FROM temp.behind_now)),0)"
/* SQL: file n was, as b of temp.look_base says it was, one that is deleted in
 * the other place. */
#define LEFT_OVER(n, b)                                                                                     \
    "EXISTS(SELECT 1 FROM parted lp WHERE lp.node_id=" n ".id AND lp.kind=" BD_STR(BD_PARTED_DELETED) " AND lp.version_id=" b ".version_id)"
/* SQL: when version v was the file's last, before the scans of the folder: the
 * job since when; 0 for one that they found first, which other contents of
 * that name were (HAD_HERE). */
#define LAST_IN(v, b)                                                                                       \
    "(CASE WHEN " LOOKED("n.source_id", v ".first_job") " THEN 0 ELSE COALESCE((SELECT MAX(hp.from_job) FROM past hp WHERE hp.node_id=" v ".node_id" \
    " AND hp.version_id=" v ".id AND hp.from_job<=" b ".from_job)," v ".first_job) END)"
/* SQL: a drive has, or may have, the last version pv of file n, or one that
 * was its last later than what is here (v). */
#define LATER_ON_A_DRIVE                                                                                    \
    "(" BD_SQL_RESTORABLE("pv.id") " OR " MAY_BE_ON_A_DRIVE " OR EXISTS(SELECT 1 FROM versions tv WHERE tv.node_id=n.id AND tv.id NOT IN (pv.id, v.id)" \
    "  AND " HAS_COPY("tv.id") " AND (" LAST_IN("tv", "b") ", tv.version_no)>(" LAST_IN("v", "b") ", v.version_no)))"
/* SQL: what is here of file n (v) is one of its earlier versions, or one of a
 * file that had this name before. */
#define OLDER_HERE                                                                                          \
    "(v.id<>pv.id AND " BD_SQL_UNREAD("n") "=0 AND n.cloud=0 AND (NOT " LOOKED("n.source_id", "v.first_job") " OR (v.size>0 AND " HAD_HERE("n", "v") ")))"
/* Node n is as it was before the scans of the folder (b) again. */
#define TAKE_BACK                                                                                           \
    " " BD_SQL_IS_THERE ", current_version_id=b.version_id, mtime_ns=b.mtime_ns, btime_ns=b.btime_ns, since=b.from_job"

/* temp.look_base: each file and folder that is, since a scan of its folder not
 * judged yet, otherwise than it was before the first of them (from_job on, so;
 * rel_path: it had this name, NULL when it is the one it has); now: this scan
 * (?1) changed it. */
static const char LOOK_BASE[] =
    "INSERT INTO temp.look_base SELECT p.node_id, p.from_job, p.state, p.version_id, p.mtime_ns, p.btime_ns,"
    "  (SELECT x.source_id FROM past x WHERE x.node_id=p.node_id AND x.from_job>=p.from_job AND x.rel_path IS NOT NULL ORDER BY x.from_job LIMIT 1),"
    "  (SELECT x.rel_path FROM past x WHERE x.node_id=p.node_id AND x.from_job>=p.from_job AND x.rel_path IS NOT NULL ORDER BY x.from_job LIMIT 1), n.since=?1"
    " FROM (SELECT p.node_id AS id, MAX(p.from_job) AS job FROM past p CROSS JOIN nodes n ON n.id=p.node_id WHERE p.to_job IN (SELECT job_id FROM folder_looks WHERE judged=0)"
    "   AND " FOUND_NOW("n.source_id", "p.to_job") " AND NOT " FOUND_NOW("n.source_id", "p.from_job") " AND " FOUND_NOW("n.source_id", "n.since") " GROUP BY 1) f"
    " CROSS JOIN past p ON p.node_id=f.id AND p.from_job=f.job CROSS JOIN nodes n ON n.id=f.id"
    /* An edit in between was by BRODALF itself, which knew what it did. */
    " WHERE NOT EXISTS(SELECT 1 FROM past y WHERE y.node_id=p.node_id AND y.from_job>p.from_job AND NOT " FOUND_NOW("n.source_id", "y.from_job") ")";

/* Files that wait to be brought here and are here all the same: as they were
 * before they were renamed on the lost PC, older and under the earlier name.
 * The scan took each for a new file; it is that one. 0, or -1. */
static int old_names(bd_catalog *cat, int64_t job, bd_scan_stats *stats)
{
    sqlite3_stmt *q;
    int rc, bad = 0;
    if (run1(cat, "CREATE TEMP TABLE IF NOT EXISTS behind_name(id INTEGER PRIMARY KEY, found INTEGER NOT NULL UNIQUE, rel_path TEXT NOT NULL, found_now INTEGER)", 0, 0) != 0 ||
        run1(cat, "DELETE FROM temp.behind_name", 0, 0) != 0 ||
        run1(cat, "CREATE TEMP TABLE IF NOT EXISTS behind_place AS SELECT source_id, parent_id, rel_path, name, rel_fold, attrs, last_seen_ms, size, mtime_ns, btime_ns, current_version_id FROM nodes WHERE 0", 0, 0) != 0 ||
        run1(cat, "INSERT OR IGNORE INTO temp.behind_name SELECT b.id, f.id, n.rel_path, f.since=?1 FROM temp.behind_now b JOIN nodes n ON n.id=b.id"
                  " JOIN past e ON e.node_id=n.id AND e.rel_path IS NOT NULL AND e.source_id=n.source_id"
                  " JOIN nodes f ON f.source_id=n.source_id AND f.rel_path=e.rel_path AND f.is_dir=0 AND f.deleted=0 AND f.id<>n.id"
                  " JOIN versions fv ON fv.id=f.current_version_id WHERE b.why=" BD_STR(BD_UNREAD_MISSING_NO)
                  "  AND " LOOKED("f.source_id", "f.since") " AND NOT EXISTS(SELECT 1 FROM past fp WHERE fp.node_id=f.id)"
                  "  AND NOT EXISTS(SELECT 1 FROM copies c JOIN versions x ON x.id=c.version_id WHERE x.node_id=f.id)"
                  "  AND EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id AND v.hash=fv.hash) ORDER BY e.from_job DESC", job, 0) != 0 ||
        sqlite3_prepare_v2(cat->db, "SELECT id, found, found_now FROM temp.behind_name", -1, &q, NULL) != SQLITE_OK)
        return -1;
    while (!bad && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t id = sqlite3_column_int64(q, 0), found = sqlite3_column_int64(q, 1);
        int found_now = sqlite3_column_int(q, 2);
        bad = run1(cat, "INSERT OR REPLACE INTO parted(node_id, kind, rel_path) SELECT id, " BD_STR(BD_PARTED_NAME) ", rel_path FROM temp.behind_name WHERE id=?1", id, 0) != 0 ||
              run1(cat, "DELETE FROM temp.behind_place", 0, 0) != 0 ||
              run1(cat, "INSERT INTO temp.behind_place SELECT source_id, parent_id, rel_path, name, rel_fold, attrs, last_seen_ms, size, mtime_ns, btime_ns, current_version_id FROM nodes WHERE id=?1", found, 0) != 0;
        /* Only renamed since: then it is here, and nothing waits. */
        int same = !bad && one(cat, "SELECT EXISTS(SELECT 1 FROM temp.behind_place p JOIN versions f ON f.id=p.current_version_id JOIN nodes n ON n.id=?1"
                                    " JOIN versions v ON v.id=n.current_version_id AND v.hash=f.hash)", id) == 1;
        bad = bad ||
              run1(cat, "DELETE FROM nodes WHERE id=?1", found, 0) != 0 || run1(cat, "DELETE FROM temp.scan_new WHERE node_id=?1", found, 0) != 0 ||
              run1(cat, "UPDATE nodes SET (source_id, parent_id, rel_path, name, rel_fold, attrs, last_seen_ms, unread_size)="
                        "(SELECT source_id, parent_id, rel_path, name, rel_fold, attrs, last_seen_ms, size FROM temp.behind_place), unread=" BD_STR(BD_UNREAD_OLDER_NO) " WHERE id=?1", id, 0) != 0 ||
              (same && run1(cat, "UPDATE nodes SET unread=0, unread_ms=NULL, unread_size=NULL, (mtime_ns, btime_ns)=(SELECT mtime_ns, btime_ns FROM temp.behind_place) WHERE id=?1", id, 0) != 0);
        stats->files_new -= found_now;
        stats->files_missing_here--;
        stats->files_older_here += !same;
    }
    sqlite3_finalize(q);
    return bad || rc != SQLITE_DONE ? -1 : 0;
}

/* What the scans of folders found, held against how the files were backed up
 * last. job: the scan that ends, 0 when none runs. */
static int judge(bd_catalog *cat, int64_t job, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    static const char *const FIND[] = {
        "CREATE TEMP TABLE IF NOT EXISTS look_base(id INTEGER PRIMARY KEY, from_job INTEGER, state INTEGER, version_id INTEGER, mtime_ns INTEGER, btime_ns INTEGER,"
        "  source_id INTEGER, rel_path TEXT, now INTEGER)",
        "DELETE FROM temp.look_base",
        LOOK_BASE,
        "CREATE TEMP TABLE IF NOT EXISTS left_out_back(id INTEGER PRIMARY KEY)", /* scan.c */
        "CREATE TEMP TABLE IF NOT EXISTS behind_now(id INTEGER PRIMARY KEY, why INTEGER NOT NULL, now INTEGER NOT NULL)",
        "DELETE FROM temp.behind_now",
        /* It is not there; or what is there is one of its earlier versions,
         * or of a file that had this name before. */
        "INSERT INTO temp.behind_now(id, why, now)"
        " SELECT n.id, CASE WHEN n.deleted THEN " BD_STR(BD_UNREAD_MISSING_NO) " ELSE " BD_STR(BD_UNREAD_OLDER_NO) " END, b.now"
        " FROM temp.look_base b CROSS JOIN nodes n ON n.id=b.id JOIN versions pv ON pv.id=b.version_id LEFT JOIN versions v ON v.id=n.current_version_id"
        " WHERE b.state=0 AND b.rel_path IS NULL AND n.is_dir=0 AND n.left_out=0"
        " AND (n.id IN (SELECT node_id FROM look_waits) OR " UNKNOWN("n.source_id") ")"
        " AND CASE WHEN n.deleted THEN NOT " LEFT_OVER("n", "b") " ELSE " OLDER_HERE " AND " LATER_ON_A_DRIVE " END",
        /* One that was here still though deleted in the other place, and is
         * not here either any more: that is no news. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_over(id INTEGER PRIMARY KEY, now INTEGER NOT NULL)",
        "DELETE FROM temp.behind_over",
        "INSERT INTO temp.behind_over SELECT n.id, b.now FROM temp.look_base b CROSS JOIN nodes n ON n.id=b.id WHERE b.state=0 AND n.is_dir=0 AND n.deleted<>0 AND n.deleted_ack=0"
        " AND " UNKNOWN("n.source_id") " AND " LEFT_OVER("n", "b"),
        /* Worked on here, from an earlier version than the last: it was one
         * of those that waited (not one that a rule left out: it was worked on
         * with no backup of that, on either PC); or others of the root are from before, and
         * none here is as late as that version. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_both(id INTEGER PRIMARY KEY, version_id INTEGER NOT NULL, source_id INTEGER NOT NULL, first_job INTEGER NOT NULL, sure INTEGER NOT NULL)",
        "DELETE FROM temp.behind_both",
        "INSERT INTO temp.behind_both SELECT n.id, pv.id, n.source_id, pv.first_job, n.id IN (SELECT node_id FROM look_waits)"
        " FROM temp.look_base b CROSS JOIN nodes n ON n.id=b.id JOIN versions pv ON pv.id=b.version_id JOIN versions v ON v.id=n.current_version_id"
        " WHERE b.state=0 AND n.is_dir=0 AND n.deleted=0 AND n.left_out=0 AND " BD_SQL_UNREAD("n") "=0 AND n.cloud=0 AND v.id<>pv.id"
        " AND n.id NOT IN (SELECT id FROM temp.behind_now) AND n.id NOT IN (SELECT id FROM temp.left_out_back) AND " MAY_HAVE_COPY("pv.id")
        " AND (n.id IN (SELECT node_id FROM look_waits) OR (" UNKNOWN("n.source_id")
        "  AND EXISTS(SELECT 1 FROM versions ev WHERE ev.node_id=n.id AND ev.first_job<pv.first_job)"
        "  AND (n.source_id IN (SELECT o.source_id FROM temp.behind_now x JOIN nodes o ON o.id=x.id)"
        "   OR EXISTS(SELECT 1 FROM nodes o INDEXED BY nodes_unread WHERE o.is_dir=0 AND o.source_id=n.source_id AND o.unread<>0 AND " BD_SQL_BEHIND("o") "))))",
        "CREATE TEMP TABLE IF NOT EXISTS behind_until(source_id INTEGER PRIMARY KEY, job INTEGER NOT NULL)",
        "DELETE FROM temp.behind_until",
        "INSERT INTO temp.behind_until SELECT source_id, " HERE_UNTIL("x.source_id") " FROM (SELECT DISTINCT source_id FROM temp.behind_both WHERE NOT sure) x",
        "INSERT OR IGNORE INTO parted(node_id, kind, version_id) SELECT id, " BD_STR(BD_PARTED_CONTENTS) ", version_id FROM temp.behind_both b"
        " WHERE sure OR first_job>(SELECT job FROM temp.behind_until u WHERE u.source_id=b.source_id)",
        /* An earlier name again, or there again though it was deleted: from
         * the folder being an older one, not by the person. So is a file
         * that has a name another had, with the contents of that one, which
         * is here too. */
        "INSERT OR IGNORE INTO parted(node_id, kind, version_id, rel_path)"
        " SELECT n.id, CASE WHEN b.state THEN " BD_STR(BD_PARTED_DELETED) " ELSE " BD_STR(BD_PARTED_NAME) " END, CASE WHEN b.state THEN n.current_version_id END,"
        "  CASE WHEN b.state=0 THEN b.rel_path END"
        " FROM temp.look_base b CROSS JOIN nodes n ON n.id=b.id JOIN versions v ON v.id=n.current_version_id"
        " WHERE n.is_dir=0 AND n.deleted=0 AND n.left_out=0"
        " AND ((b.state=" BD_STR(BD_PAST_DELETED) " AND b.rel_path IS NULL AND ((" UNKNOWN("n.source_id") " AND NOT " LOOKED("n.source_id", "v.first_job") ") OR (v.size>0 AND " HAD_HERE("n", "v") ")))"
        "  OR (" UNKNOWN("n.source_id") " AND NOT " LOOKED("n.source_id", "v.first_job") " AND b.state=0 AND b.source_id=n.source_id AND EXISTS(SELECT 1 FROM past e WHERE e.node_id=n.id"
        "   AND e.to_job<=b.from_job AND e.source_id=n.source_id AND e.rel_path=n.rel_path)))",
        /* Older here, and no drive has a later one. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_lost(id INTEGER PRIMARY KEY)",
        "DELETE FROM temp.behind_lost",
        "INSERT INTO temp.behind_lost SELECT n.id FROM temp.look_base b CROSS JOIN nodes n ON n.id=b.id JOIN versions pv ON pv.id=b.version_id JOIN versions v ON v.id=n.current_version_id"
        " WHERE b.now AND b.state=0 AND n.is_dir=0 AND n.deleted=0 AND n.left_out=0 AND " OLDER_HERE " AND n.id NOT IN (SELECT id FROM temp.behind_now)"
        " AND (n.id IN (SELECT node_id FROM look_waits) OR " UNKNOWN("n.source_id") ") AND NOT " BD_SQL_RESTORABLE("pv.id") " AND NOT " MAY_BE_ON_A_DRIVE,
    };
    static const char *const TAKE[] = {
        "UPDATE nodes SET unread_ms=CASE WHEN nodes.id IN (SELECT w.node_id FROM look_waits w) AND nodes.unread_ms IS NOT NULL THEN nodes.unread_ms"
        "  ELSE (SELECT j.started_ms FROM jobs j WHERE j.id=nodes.since) END,"
        /* What is here is told by its size (HERE_IS): -1 where that would be
         * that of the later one which a drive has. */
        " unread_size=CASE WHEN nodes.deleted THEN NULL WHEN EXISTS(SELECT 1 FROM versions tv WHERE tv.node_id=nodes.id AND tv.size=nodes.size AND tv.id NOT IN (nodes.current_version_id, b.version_id) AND " HAS_COPY("tv.id") ")"
        "  AND NOT " HAS_COPY("b.version_id") " THEN -1 ELSE nodes.size END, unread=x.why, size=v.size, ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) ", data_size=NULL, data_bytes=NULL,"
        TAKE_BACK
        " FROM temp.behind_now x JOIN temp.look_base b ON b.id=x.id JOIN versions v ON v.id=b.version_id WHERE nodes.id=x.id",
        "DELETE FROM past WHERE node_id IN (SELECT id FROM temp.behind_now) AND from_job>=(SELECT b.from_job FROM temp.look_base b WHERE b.id=past.node_id)",
        /* What a scan recorded of the older contents alone goes again; never
         * a version that a drive has or had. */
        "DELETE FROM versions WHERE id IN (SELECT v.id FROM temp.behind_now x JOIN nodes n ON n.id=x.id JOIN versions v ON v.node_id=n.id WHERE " LOOKED("n.source_id", "v.first_job")
        "  AND v.id<>n.current_version_id AND v.taken_job IS NULL AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id)"
        "  AND NOT EXISTS(SELECT 1 FROM past p WHERE p.node_id=n.id AND p.version_id=v.id))",
        "DELETE FROM temp.scan_gone WHERE node_id IN (SELECT id FROM temp.behind_now)",
        /* The scan made the older one the file's last, and this undid that:
         * which was its last when goes by its history again. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_seq(id INTEGER PRIMARY KEY, seq INTEGER NOT NULL)",
        "DELETE FROM temp.behind_seq",
        "INSERT INTO temp.behind_seq SELECT v.id, ROW_NUMBER() OVER (PARTITION BY v.node_id ORDER BY v.id=n.current_version_id,"
        "  COALESCE((SELECT MAX(p.from_job) FROM past p WHERE p.node_id=v.node_id AND p.version_id=v.id), v.first_job), COALESCE(v.current_seq,0), v.version_no)"
        " FROM temp.behind_now x JOIN nodes n ON n.id=x.id JOIN versions v ON v.node_id=n.id WHERE x.why=" BD_STR(BD_UNREAD_OLDER_NO),
        "UPDATE versions SET current_seq=q.seq FROM temp.behind_seq q WHERE versions.id=q.id AND versions.current_seq IS NOT q.seq",
        /* The folders they are in. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_dir(id INTEGER PRIMARY KEY)",
        "DELETE FROM temp.behind_dir",
        "INSERT INTO temp.behind_dir WITH RECURSIVE up(id) AS (SELECT n.parent_id FROM temp.behind_now x JOIN nodes n ON n.id=x.id WHERE n.parent_id IS NOT NULL"
        "  UNION SELECT n.parent_id FROM up JOIN nodes n ON n.id=up.id WHERE n.parent_id IS NOT NULL) SELECT up.id FROM up JOIN nodes n ON n.id=up.id JOIN temp.look_base b ON b.id=n.id"
        "  WHERE n.deleted<>0 AND b.rel_path IS NULL",
        "UPDATE nodes SET " TAKE_BACK " FROM temp.behind_dir x JOIN temp.look_base b ON b.id=x.id WHERE nodes.id=x.id",
        "DELETE FROM past WHERE node_id IN (SELECT id FROM temp.behind_dir) AND from_job>=(SELECT b.from_job FROM temp.look_base b WHERE b.id=past.node_id)",
        "UPDATE root_scans SET changed=MAX(0, changed-(SELECT COUNT(*) FROM temp.behind_now x JOIN nodes n ON n.id=x.id"
        "  WHERE x.now AND x.why=" BD_STR(BD_UNREAD_OLDER_NO) " AND n.source_id=root_scans.source_id)) WHERE job_id=?1",
    };
    sqlite3_stmt *q;
    for (size_t i = 0; i < 3; i++)
        if (run1(cat, FIND[i], job, 0) != 0) return -1;
    /* What such a file held last may be on a drive as another file's. */
    int alike = one(cat, "SELECT EXISTS(SELECT 1 FROM temp.look_base b CROSS JOIN nodes n ON n.id=b.id WHERE b.state=0 AND n.is_dir=0 AND n.deleted=0 AND n.current_version_id<>b.version_id"
                         " AND NOT " HAS_COPY("b.version_id") ")", 0) == 1;
    int bad = alike && bd_same_hold(cat) != 0;
    for (size_t i = 3; !bad && i < sizeof(FIND) / sizeof(FIND[0]); i++) bad = run1(cat, FIND[i], job, 0) != 0;
    if (alike) bd_same_let_go(cat);
    if (bad) return -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*), COALESCE(SUM(why=" BD_STR(BD_UNREAD_OLDER_NO) "),0), COALESCE(SUM(now AND why=" BD_STR(BD_UNREAD_OLDER_NO) "),0),"
                                    " COALESCE(SUM(now),0) FROM temp.behind_now", -1, &q, NULL) != SQLITE_OK) return -1;
    int64_t all = 0, older = 0, older_now = 0, all_now = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        all = sqlite3_column_int64(q, 0);
        older = sqlite3_column_int64(q, 1);
        older_now = sqlite3_column_int64(q, 2);
        all_now = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    int rc = 0;
    bd_history_as(cat, -1);
    for (size_t i = 0; all && !rc && i < sizeof(TAKE) / sizeof(TAKE[0]); i++) rc = run1(cat, TAKE[i], job, 0);
    if (one(cat, "SELECT EXISTS(SELECT 1 FROM temp.behind_over)", 0) == 1) {
        stats->files_deleted -= one(cat, "SELECT COUNT(*) FROM temp.behind_over WHERE now", 0);
        rc = run1(cat, "UPDATE nodes SET deleted_ack=1 WHERE id IN (SELECT id FROM temp.behind_over)", 0, 0) || run1(cat, "DELETE FROM temp.scan_gone WHERE node_id IN (SELECT id FROM temp.behind_over)", 0, 0) ? -1 : 0;
    }
    stats->files_older_here += older;
    stats->files_missing_here += all - older;
    stats->files_changed -= older_now;
    stats->files_deleted -= all_now - older_now;
    /* The name it has here is a step of its history, in the scan that found it. */
    bd_history_as(cat, job ? 0 : one(cat, "SELECT MAX(job_id) FROM folder_looks", 0));
    if (!rc) rc = all ? old_names(cat, job, stats) : 0;
    bd_history_as(cat, -1);
    /* A file with a name another had, and the contents of that, which is here
     * as it was backed up last, or waits to be: it is left from before. */
    if (!rc)
        rc = run1(cat, "INSERT OR IGNORE INTO parted(node_id, kind, version_id) SELECT f.id, " BD_STR(BD_PARTED_DELETED) ", v.id FROM folder_looks l JOIN nodes f ON f.source_id=l.source_id"
                       " AND f.since=l.job_id AND f.is_dir=0 AND f.deleted=0 AND f.left_out=0 JOIN versions v ON v.id=f.current_version_id AND v.size>0"
                       " WHERE ?1=?1 AND l.judged=0 AND l.source_id NOT IN (SELECT source_id FROM temp.root_shifts) AND NOT EXISTS(SELECT 1 FROM past p WHERE p.node_id=f.id) AND " HAD_HERE("f", "v"), job, 0);
    bd_history_as(cat, 0);
    /* Each is judged once: the next is held against what came of this. */
    if (rc || run1(cat, "UPDATE folder_looks SET judged=1 WHERE judged=0", 0, 0) != 0 || run1(cat, "DELETE FROM look_waits", 0, 0) != 0) return -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.name||'/'||n.rel_path FROM temp.behind_lost l JOIN nodes n ON n.id=l.id JOIN sources s ON s.id=n.source_id ORDER BY 1 LIMIT 100", -1, &q, NULL) != SQLITE_OK) return -1;
    while (sqlite3_step(q) == SQLITE_ROW)
        bd_logf(log, log_ctx, "no drive has a good copy of the last version of %s: the older one that is here is taken as it is", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return 0;
}

int bd_behind_opened(bd_catalog *cat)
{
    bd_scan_stats none;
    memset(&none, 0, sizeof(none));
    if (one(cat, "SELECT EXISTS(SELECT 1 FROM folder_looks WHERE judged=0)", 0) != 1) return 0;
    int own = bd_txn_begin(cat);
    int ok = own >= 0 && judge(cat, 0, &none, NULL, NULL) == 0;
    return own < 0 || bd_txn_end(cat, own, ok) != 0 ? -1 : 0;
}

int bd_behind_before_moves(bd_catalog *cat)
{
    /* A file found under a name that another had, with contents of that one,
     * is that one as it was before (old_names): nobody moved it now, and it is
     * no other file that is gone, though that had the same contents. One that no
     * drive has is matched as always, or it would be lost; so is one that was
     * here as it is known, and has another of its names now. */
    return run1(cat, "DELETE FROM temp.scan_new WHERE node_id IN (SELECT f.id FROM temp.scan_new w CROSS JOIN nodes f ON f.id=w.node_id JOIN versions v ON v.id=f.current_version_id"
                     " WHERE EXISTS(SELECT 1 FROM folder_looks l WHERE l.source_id=f.source_id) AND f.source_id NOT IN (SELECT source_id FROM temp.root_shifts) AND " HAD_HERE("f", "v")
                     " AND NOT EXISTS(SELECT 1 FROM past e JOIN temp.scan_gone g ON g.node_id=e.node_id JOIN nodes o ON o.id=e.node_id JOIN versions ov ON ov.id=o.current_version_id"
                     "  WHERE e.source_id=f.source_id AND e.rel_path=f.rel_path AND o.source_id=f.source_id AND ov.hash=v.hash"
                     "   AND (NOT " MAY_HAVE_COPY("ov.id") " OR (o.id NOT IN (SELECT node_id FROM look_waits) AND NOT EXISTS(SELECT 1 FROM settings ks WHERE ks.key='" KEY "'||o.source_id)))))", 0, 0);
}

int bd_behind_scan_end(bd_catalog *cat, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    int64_t job = cat->job_top;
    /* Found there by this scan, so back. */
    static const char came[] = " FROM restore_waits WHERE node_id IN (SELECT n.id FROM nodes n WHERE n.unread<>" BD_STR(BD_UNREAD_MISSING_NO)
                               " AND n.left_out=0"
                               " AND n.source_id IN (SELECT source_id FROM root_scans WHERE job_id=?1 AND whole<>0))";
    char sql[320];
    snprintf(sql, sizeof(sql), "SELECT EXISTS(SELECT 1%s)", came);
    if (one(cat, sql, job) == 1) {
        snprintf(sql, sizeof(sql), "DELETE%s", came);
        if (run1(cat, sql, job, 0) != 0) return -1;
    }
    if (one(cat, "SELECT EXISTS(SELECT 1 FROM folder_looks WHERE judged=0)", 0) != 1) return bd_behind_marks_tidy(cat);
    if (judge(cat, job, stats, log, log_ctx) != 0) return -1;
    if (bd_behind_marks_tidy(cat) != 0) return -1; /* now that each file that waits has its last version again */
    /* Those roots were gone through: how their files stand is known. */
#define THROUGH "(SELECT source_id FROM root_scans WHERE job_id=?1 AND whole<>0)"
    return run1(cat, "DELETE FROM settings WHERE key IN (SELECT '" KEY "'||source_id FROM root_scans WHERE job_id=?1 AND whole<>0)", job, 0) != 0 ||
                   run1(cat, "DELETE FROM folder_looks WHERE source_id IN " THROUGH, job, 0) != 0
               ? -1
               : 0;
#undef THROUGH
}

/* ---- the files ---------------------------------------------------------------- */

/* temp.known_here: the roots backed up whose folder is on this PC and was gone
 * through, so that it is known how the files in it stand. Of any other
 * nothing is said here: the root itself is what is missing, or to be scanned
 * (bd_list_roots_left_out). 0, or -1. */
static int known_here(bd_catalog *cat)
{
    /* A note for the view that asks: it changes no answer (bd_memo_key). */
    int64_t own = bd_own_begin(cat);
    sqlite3_stmt *q = NULL, *in = NULL;
    int rc = -1;
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS known_here(source_id INTEGER PRIMARY KEY); DELETE FROM temp.known_here") == 0 &&
        sqlite3_prepare_v2(cat->db, "SELECT s.id, s.path FROM sources s WHERE s.active<>0 AND NOT EXISTS(SELECT 1 FROM settings k WHERE k.key='" KEY "'||s.id)", -1, &q, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(cat->db, "INSERT INTO temp.known_here(source_id) VALUES(?)", -1, &in, NULL) == SQLITE_OK) {
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            bd_stat_t st;
            const char *path = (const char *)sqlite3_column_text(q, 1);
            if (!path || bd_stat(path, &st) != 0 || !st.is_dir) continue;
            sqlite3_reset(in);
            sqlite3_bind_int64(in, 1, sqlite3_column_int64(q, 0));
            if (sqlite3_step(in) != SQLITE_DONE) break;
        }
        rc = rc == SQLITE_DONE ? 0 : -1;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(in);
    bd_own_end(cat, own);
    return rc;
}

/* ... and one that opens without the passphrase: neither it nor its drive is
 * encrypted. */
#define PLAIN_HERE(v)                                                                                       \
    "EXISTS(SELECT 1 FROM copies c JOIN temp.connected k ON k.media_id=c.media_id JOIN media m ON m.id=c.media_id WHERE c.version_id=" v \
    " AND c.state='ok' AND c.encrypted=0 AND m.encrypted=0)"
#define BEHIND_FROM                                                                                         \
    " FROM nodes n INDEXED BY nodes_unread JOIN sources s ON s.id=n.source_id AND s.id IN (SELECT source_id FROM temp.known_here)" \
    " WHERE n.is_dir=0 AND n.unread<>0 AND n.deleted=0 AND " BD_SQL_BEHIND("n") " AND (?1=0 OR n.source_id=?1)"
/* w: those files. last: their last version, had: it can be had; br: the
 * version that a restore brings: the last, or where no drive has that, the
 * last one that a drive has (had_br: one has). v: br. */
#define BEHIND_WITH                                                                                         \
    "WITH w AS MATERIALIZED (SELECT n.id AS id, n.source_id AS source_id, s.name AS root, s.path AS root_path, n.rel_path AS rel_path, n.unread AS unread, n.unread_size AS unread_size," \
    " n.mtime_ns AS mtime_ns, n.current_version_id AS last, " BD_SQL_RESTORABLE("n.current_version_id") " AS had, " BD_SQL_RESTORE_VERSION("n") " AS br" BEHIND_FROM ")"
#define BEHIND_ROWS " FROM w JOIN versions v ON v.id=w.br"
#define HAD_BR "(w.had OR " HAS_COPY("w.br") ")"
/* What would be brought is what is here already. */
#define HERE_IS "(NOT w.had AND w.unread=" BD_STR(BD_UNREAD_OLDER_NO) " AND w.unread_size=v.size)"
/* A drive plugged in brings it. */
#define READY "(" BD_SQL_BRINGS_FROM("w.br", "w.last", "", "") " AND NOT " HERE_IS ")"
#define READY_PLAIN BD_SQL_BRINGS_FROM("w.br", "w.last", " AND bc.encrypted=0 AND bm.encrypted=0", " AND so.sealed=0 AND bm.encrypted=0")

/* SQL: node n was gone from its folder after a job of a change of many files at
 * once, whatever became of it here. */
#define WENT_IN(n) "EXISTS(SELECT 1 FROM temp.change_went gw WHERE gw.node_id=" n ".id AND gw.ev NOT IN " BD_SQL_YOURS ")"
/* SQL: what would be brought in contents v came with one (1), or it cannot be told
 * (2: it is brought, and named). */
#define IN_CHANGE(v) "COALESCE((SELECT CASE hv.how WHEN " BD_STR(CHANGE_KEPT) " THEN 2 ELSE 1 END FROM temp.change_ver hv WHERE hv.id=" v ".id AND hv.ev NOT IN " BD_SQL_YOURS "),0)"

/* The last version of one of them has no copy: another file may have the same
 * contents, and one. 1: held, to be let go of; -1 when it fails. */
static int behind_alike(bd_catalog *cat, int64_t source_id)
{
    if (one(cat, "SELECT EXISTS(SELECT 1" BEHIND_FROM " AND NOT " HAS_COPY("n.current_version_id") ")", source_id) != 1) return 0;
    int64_t own = bd_own_begin(cat);
    int rc = bd_same_hold(cat);
    bd_own_end(cat, own);
    if (rc == 0) return 1;
    bd_same_let_go(cat);
    return -1;
}

static void behind_alike_end(bd_catalog *cat, int held)
{
    if (held <= 0) return;
    int64_t own = bd_own_begin(cat);
    bd_same_let_go(cat);
    bd_own_end(cat, own);
}

#define PARTED_READY "EXISTS(SELECT 1 FROM copies c JOIN temp.connected k ON k.media_id=c.media_id WHERE c.version_id=d.version_id AND c.state='ok')"
#define PARTED_FROM                                                                                         \
    " FROM parted d JOIN nodes n ON n.id=d.node_id JOIN sources s ON s.id=n.source_id AND s.id IN (SELECT source_id FROM temp.known_here) LEFT JOIN versions v ON v.id=d.version_id" \
    " WHERE (?1=0 OR n.source_id=?1)"

/* Of several changes one is asked about, and undone, at a time: one that encrypted
 * before one that did not, one that is likely the person's own (event.mine in
 * changes.c) after others, then the newest, as bd_change_since has it: what an older one
 * left is what the newest found. The least of them is it; its first job. None that the
 * person said was theirs, with nothing in it that looks encrypted: what it left is brought. */
#define ASKED_FIRST "(CASE WHEN e.encrypts THEN 0 ELSE 4503599627370496 END+CASE WHEN e.mine THEN 2251799813685248 ELSE 0 END+1099511627776-e.first)"
#define ASKED_JOB(key) ((1LL << 40) - ((key) & ((1LL << 40) - 1)))

/* The change_* of out: which of the files listed a change of many left so. */
static bd_status behind_change(bd_catalog *cat, int64_t source_id, bd_behind *out)
{
    static const char what[] = "look for a change of many files at once";
    sqlite3_stmt *q;
    int any = bd_change_jobs(cat);
    if (any <= 0) return any ? bd_fail_db(cat, what) : BD_OK;
    int alike = behind_alike(cat, source_id);
    if (alike < 0 || sqlite3_prepare_v2(cat->db, BEHIND_WITH " SELECT COALESCE(SUM(w.unread=" BD_STR(BD_UNREAD_OLDER_NO) "),0), COUNT(*), COALESCE(SUM(" READY "),0),"
                                                 " MIN((SELECT " ASKED_FIRST " FROM temp.change_ver cv JOIN temp.change_ev e ON e.ev=cv.ev WHERE cv.id=v.id)), COALESCE(SUM((SELECT cv.how=" BD_STR(CHANGE_UNSURE) " FROM temp.change_ver cv WHERE cv.id=v.id)),0)" BEHIND_ROWS
                                                 " WHERE " BD_SQL_OF_CHANGE("v"), -1, &q, NULL) != SQLITE_OK) {
        behind_alike_end(cat, alike);
        return bd_fail_db(cat, what);
    }
    int64_t first = INT64_MAX;
    sqlite3_bind_int64(q, 1, source_id);
    if (bd_row(cat, q)) {
        out->change_older = sqlite3_column_int64(q, 0);
        out->change_missing = sqlite3_column_int64(q, 1) - out->change_older;
        out->change_ready = sqlite3_column_int64(q, 2);
        if (sqlite3_column_type(q, 3) != SQLITE_NULL) first = sqlite3_column_int64(q, 3);
        out->change_unsure = sqlite3_column_int64(q, 4);
    }
    sqlite3_finalize(q);
    behind_alike_end(cat, alike);
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(both),0), COALESCE(SUM(NOT both),0), MIN(at) FROM (SELECT d.kind=" BD_STR(BD_PARTED_CONTENTS) " AS both,"
                                    " CASE d.kind WHEN " BD_STR(BD_PARTED_CONTENTS) " THEN (SELECT " ASKED_FIRST " FROM temp.change_ver cv JOIN temp.change_ev e ON e.ev=cv.ev WHERE cv.id=v.id AND NOT e.yours AND cv.how<>" BD_STR(CHANGE_KEPT) ")"
                                    "  ELSE (SELECT MIN(" ASKED_FIRST ") FROM temp.change_went cw JOIN temp.change_ev e ON e.ev=cw.ev WHERE cw.node_id=n.id AND NOT e.yours) END AS at"
                                    PARTED_FROM " AND d.kind IN (" BD_STR(BD_PARTED_CONTENTS) "," BD_STR(BD_PARTED_DELETED) ")) WHERE at IS NOT NULL", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, what);
    sqlite3_bind_int64(q, 1, source_id);
    if (bd_row(cat, q)) {
        out->change_both = sqlite3_column_int64(q, 0);
        out->change_deleted = sqlite3_column_int64(q, 1);
        if (sqlite3_column_type(q, 2) != SQLITE_NULL && sqlite3_column_int64(q, 2) < first) first = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    if (first == INT64_MAX) return BD_OK;
    first = ASKED_JOB(first);
    if (sqlite3_prepare_v2(cat->db, "SELECT (SELECT started_ms FROM jobs WHERE id=?1), (SELECT COUNT(*) FROM (SELECT cv.node_id FROM temp.change_ev e JOIN temp.change_ver cv ON cv.ev=e.ev JOIN versions v ON v.id=cv.id"
                                    "  WHERE e.first=?1 AND cv.how<>" BD_STR(CHANGE_KEPT) " AND " BD_SQL_NOT_FIRST("v") " UNION SELECT cw.node_id FROM temp.change_ev e JOIN temp.change_went cw ON cw.ev=e.ev WHERE e.first=?1)),"
                                    " (SELECT MAX(few) FROM temp.change_ev WHERE first=?1)", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, what);
    sqlite3_bind_int64(q, 1, first);
    if (bd_row(cat, q)) {
        out->change_ms = sqlite3_column_int64(q, 0);
        out->change_files = sqlite3_column_int64(q, 1);
        out->change_few = sqlite3_column_int(q, 2);
    }
    sqlite3_finalize(q);
    if (!out->change_ms) out->change_ms = 1;
    return BD_OK;
}

bd_status bd_behind_get(bd_catalog *cat, int64_t source_id, bd_behind *out)
{
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    int locked = !bd_catalog_is_unlocked(cat);
    int alike = known_here(cat) != 0 || bd_change_jobs(cat) < 0 ? -1 : behind_alike(cat, source_id);
    if (alike < 0 || sqlite3_prepare_v2(cat->db, BEHIND_WITH ", x AS MATERIALIZED (SELECT w.unread=" BD_STR(BD_UNREAD_OLDER_NO) " AS older, v.size AS size, " READY " AS r, w.had AS had,"
                                    " NOT w.had AND " HAD_BR " AND NOT " HERE_IS " AS any_had, NOT w.had AND " MAY_BE_ON_A_DRIVE " AS may, ?2 AND NOT " READY_PLAIN " AS sealed" BEHIND_ROWS ")"
                                    " SELECT COALESCE(SUM(older),0), COUNT(*), COALESCE(SUM(r),0), COALESCE(SUM(CASE WHEN r THEN size END),0),"
                                    " COALESCE(SUM(NOT had AND NOT any_had AND older AND NOT may),0), COALESCE(SUM(any_had),0), COALESCE(SUM(r AND sealed),0), COALESCE(SUM(may),0),"
                                    " COALESCE(SUM(NOT had AND NOT any_had AND NOT older AND NOT may),0), COALESCE(SUM(r AND NOT had),0)"
                                    " FROM x", -1, &q, NULL) != SQLITE_OK) {
        behind_alike_end(cat, alike);
        return bd_fail_db(cat, "count the files not brought up to date yet");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_int(q, 2, locked);
    if (bd_row(cat, q)) {
        out->older = sqlite3_column_int64(q, 0);
        out->missing = sqlite3_column_int64(q, 1) - out->older;
        out->ready = sqlite3_column_int64(q, 2);
        out->ready_bytes = sqlite3_column_int64(q, 3);
        out->lost = sqlite3_column_int64(q, 4);
        out->only_older = sqlite3_column_int64(q, 5);
        if (locked) out->need_passphrase = sqlite3_column_int64(q, 6);
        out->unlisted = sqlite3_column_int64(q, 7);
        out->no_copy = sqlite3_column_int64(q, 8);
        out->older_ready = sqlite3_column_int64(q, 9);
    }
    sqlite3_finalize(q);
    behind_alike_end(cat, alike);
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(d.kind=1),0), COALESCE(SUM(d.kind=2),0), COALESCE(SUM(d.kind=3),0), COALESCE(SUM(d.kind=1 AND " PARTED_READY "),0), COALESCE(SUM(d.kind=1 AND " PARTED_READY " AND NOT " PLAIN_HERE("d.version_id") "),0)" PARTED_FROM, -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the files changed in two places");
    sqlite3_bind_int64(q, 1, source_id);
    if (bd_row(cat, q)) {
        out->both = sqlite3_column_int64(q, 0);
        out->renamed = sqlite3_column_int64(q, 1);
        out->deleted = sqlite3_column_int64(q, 2);
        out->both_ready = sqlite3_column_int64(q, 3);
        if (locked) out->both_need_passphrase = sqlite3_column_int64(q, 4);
    }
    sqlite3_finalize(q);
    return out->older + out->missing + out->both + out->deleted ? behind_change(cat, source_id, out) : BD_OK;
}

bd_status bd_list_parted(bd_catalog *cat, int64_t source_id, bd_parted_fn fn, void *ctx)
{
    int64_t reads = cat->reads_failed;
    sqlite3_stmt *q;
    if (known_here(cat) != 0 || bd_change_jobs(cat) < 0 || sqlite3_prepare_v2(cat->db, "SELECT n.id, n.source_id, s.name, n.rel_path, n.deleted, d.kind, COALESCE(d.rel_path,''), COALESCE(d.version_id,0), COALESCE(v.version_no,0),"
                                    " COALESCE(v.mtime_ns,0), COALESCE(v.size,0), " PARTED_READY ", COALESCE((SELECT version_no FROM versions WHERE id=n.current_version_id),0),"
                                    " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label AS label FROM copies c JOIN media m ON m.id=c.media_id"
                                    "  WHERE c.version_id=d.version_id AND c.state='ok' AND " BD_SQL_USABLE("c") " ORDER BY m.label)),"
                                    " CASE d.kind WHEN " BD_STR(BD_PARTED_CONTENTS) " THEN v.id IS NOT NULL AND " BD_SQL_OF_CHANGE("v") " WHEN " BD_STR(BD_PARTED_DELETED) " THEN " WENT_IN("n") " ELSE 0 END"
                                    PARTED_FROM " ORDER BY d.kind, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE, d.version_id", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files changed in two places");
    sqlite3_bind_int64(q, 1, source_id);
    while (bd_row(cat, q)) {
        bd_parted_info f;
        memset(&f, 0, sizeof(f));
        f.node_id = sqlite3_column_int64(q, 0);
        f.source_id = sqlite3_column_int64(q, 1);
        f.source_name = (const char *)sqlite3_column_text(q, 2);
        f.rel_path = (const char *)sqlite3_column_text(q, 3);
        f.not_here = sqlite3_column_int(q, 4) != 0;
        f.kind = (bd_parted_kind)sqlite3_column_int(q, 5);
        f.other_name = (const char *)sqlite3_column_text(q, 6);
        f.version_id = sqlite3_column_int64(q, 7);
        f.version_no = sqlite3_column_int(q, 8);
        f.mtime_ns = sqlite3_column_int64(q, 9);
        f.size = sqlite3_column_int64(q, 10);
        f.ready = sqlite3_column_int(q, 11);
        f.version_here = sqlite3_column_int(q, 12);
        f.drives = sqlite3_column_type(q, 13) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 13);
        f.in_change = sqlite3_column_int(q, 14);
        if (fn(ctx, &f) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_list_behind(bd_catalog *cat, int64_t source_id, bd_behind_fn fn, void *ctx)
{
    int64_t reads = cat->reads_failed;
    sqlite3_stmt *q;
    int alike = known_here(cat) != 0 || bd_change_jobs(cat) < 0 ? -1 : behind_alike(cat, source_id);
    /* First those whose last version no drive has: what is to be known of them
     * is not that they come back. */
    if (alike < 0 || sqlite3_prepare_v2(cat->db, BEHIND_WITH " SELECT w.id, w.source_id, w.root, w.rel_path, w.unread, v.size, CASE WHEN w.br=w.last THEN w.mtime_ns ELSE v.mtime_ns END, v.version_no, " READY ","
                                    " (SELECT group_concat(label, ', ') FROM (SELECT m.label AS label FROM copies c JOIN media m ON m.id=c.media_id"
                                    "  WHERE c.version_id=w.br AND c.state='ok' AND " BD_SQL_USABLE("c")
                                    "  UNION SELECT m.label FROM temp.same_on so JOIN media m ON m.id=so.media_id WHERE w.br=w.last AND so.hash=v.hash AND so.size=v.size AND " BD_SQL_USABLE("so") " ORDER BY 1)),"
                                    " w.had, w.br<>w.last AND NOT " HERE_IS ", " MAY_BE_ON_A_DRIVE ", EXISTS(SELECT 1 FROM versions x WHERE x.node_id=w.id AND (x.taken_job IS NOT NULL OR EXISTS(SELECT 1 FROM copies c WHERE c.version_id=x.id))), " IN_CHANGE("v")
                                    BEHIND_ROWS " ORDER BY w.had, w.br=w.last, w.root COLLATE NOCASE, w.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK) {
        behind_alike_end(cat, alike);
        return bd_fail_db(cat, "list the files not brought up to date yet");
    }
    sqlite3_bind_int64(q, 1, source_id);
    while (bd_row(cat, q)) {
        bd_behind_info f;
        memset(&f, 0, sizeof(f));
        f.node_id = sqlite3_column_int64(q, 0);
        f.source_id = sqlite3_column_int64(q, 1);
        f.source_name = (const char *)sqlite3_column_text(q, 2);
        f.rel_path = (const char *)sqlite3_column_text(q, 3);
        f.why = (bd_unread_why)sqlite3_column_int(q, 4);
        f.size = sqlite3_column_int64(q, 5);
        f.mtime_ns = sqlite3_column_int64(q, 6);
        f.version_no = sqlite3_column_int(q, 7);
        f.ready = sqlite3_column_int(q, 8);
        f.drives = sqlite3_column_type(q, 9) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 9);
        f.last = sqlite3_column_int(q, 10) ? BD_LAST_THERE : sqlite3_column_int(q, 11) ? BD_LAST_OLDER : sqlite3_column_int(q, 13) ? BD_LAST_LOST : BD_LAST_NEVER;
        f.may_be_there = !sqlite3_column_int(q, 10) && sqlite3_column_int(q, 12);
        f.in_change = sqlite3_column_int(q, 14);
        if (fn(ctx, &f) != 0) break;
    }
    sqlite3_finalize(q);
    behind_alike_end(cat, alike);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_behind_keep(bd_catalog *cat, int64_t source_id)
{
    if (bd_exec(cat, "BEGIN IMMEDIATE") != 0) return bd_fail_db(cat, "keep the files as they are");
    bd_history_as(cat, -1);
    int rc = run1(cat, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) " WHERE is_dir=0 AND " BD_SQL_BEHIND("nodes")
                       " AND (?1=0 OR source_id=?1)", source_id, 0) ||
             run1(cat, "DELETE FROM look_waits WHERE ?1=0 OR node_id IN (SELECT id FROM nodes WHERE source_id=?1)", source_id, 0) ||
             run1(cat, "DELETE FROM parted WHERE ?1=0 OR node_id IN (SELECT id FROM nodes WHERE source_id=?1)", source_id, 0);
    bd_history_as(cat, 0);
    if (!rc) rc = bd_waits_drop(cat, source_id);
    if (rc || bd_commit(cat) != 0) {
        bd_exec(cat, "ROLLBACK");
        return bd_fail_db(cat, "keep the files as they are");
    }
    if (source_id) return BD_OK;
    bd_status s = bd_unlisted_seen(cat);
    return s == BD_OK ? bd_recover_lacks_done(cat) : s;
}

/* ---- bringing them up to date ----------------------------------------------- */

/* In the person's own folders. For each file, in this order:
 *  1. what is there now is read: it is a version BRODALF knows, no link, and
 *     no other program has it open;
 *  2. it is renamed to <name>.brodalf-older, and the new name lasts;
 *  3. the restore writes the last version under a temp name, reads it back,
 *     flushes it, and gives it the name, over nothing;
 *  4. only then, with the last version there as the restore left it, the
 *     older one is read again, a copy of it on a drive plugged in now is
 *     read whole too, and it is removed when they are the same. Else it
 *     stays beside, and that is said.
 * What fails at 3 puts the older file back. So at every moment what was
 * there is there still, under one of the two names, or whole on a drive that
 * was read just before. */

/* id 0: a file where a folder for one of them must go. version: what the
 * restore brings. last: the file's last one, when that is another, which no
 * drive has; last_hash, last_size: of that. */
typedef struct { int64_t id, version, size, source_id, last, last_size; char *hash, *rel, *path, *aside, *last_hash; int there; /* is_there */ } behind_file;
typedef struct { behind_file *v; size_t n, cap; } behind_list;

static void list_free(behind_list *l)
{
    for (size_t i = 0; i < l->n; i++) {
        free(l->v[i].hash);
        free(l->v[i].rel);
        free(l->v[i].path);
        free(l->v[i].aside);
        free(l->v[i].last_hash);
    }
    free(l->v);
}

/* 1 when contents with this checksum are an earlier version of what belongs
 * at f's place: one of the file itself, or of a file that had this name.
 * Contents known from any other file only were put there by the person. */
static int known(bd_catalog *cat, const behind_file *f, const char *hash)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM versions v WHERE v.node_id=?1 AND v.hash=?2 AND v.id<>?3)"
                                    " OR EXISTS(SELECT 1 FROM past p JOIN versions v ON v.node_id=p.node_id WHERE p.source_id=?4 AND p.rel_path=?5 AND p.node_id<>?1 AND v.hash=?2)"
                                    " OR (?1=0 AND EXISTS(SELECT 1 FROM nodes n JOIN versions v ON v.node_id=n.id WHERE n.source_id=?4 AND n.rel_path=?5 AND n.is_dir=0 AND v.hash=?2))",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, f->id);
    sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, f->version);
    sqlite3_bind_int64(q, 4, f->source_id);
    sqlite3_bind_text(q, 5, f->rel, -1, SQLITE_STATIC);
    int yes = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return yes;
}

static behind_file *list_add(behind_list *l, int64_t source_id, const char *root, const char *rel)
{
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        behind_file *v = realloc(l->v, cap * sizeof(*v));
        if (!v) return NULL;
        l->v = v;
        l->cap = cap;
    }
    behind_file *f = &l->v[l->n];
    memset(f, 0, sizeof(*f));
    f->source_id = source_id;
    f->rel = bd_strdup(rel);
    f->path = bd_path_join(root, rel);
    f->aside = f->path ? bd_sprintf("%s" BD_OLDER_MARKER, f->path) : NULL;
    if (!f->rel || !f->aside) {
        free(f->rel);
        free(f->path);
        free(f->aside);
        return NULL;
    }
    l->n++;
    return f;
}

/* The file at rel is a file of this PC, not one left from before: it was
 * renamed on the lost PC and has its earlier name here, the only one it has;
 * or the person worked on it here. */
static int stands_here(bd_catalog *cat, int64_t source_id, const char *rel)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes n WHERE n.source_id=?1 AND n.rel_path=?2 AND n.is_dir=0 AND n.deleted=0"
                                    " AND NOT EXISTS(SELECT 1 FROM parted d WHERE d.node_id=n.id AND d.kind=" BD_STR(BD_PARTED_DELETED) ")", -1, &q, NULL) != SQLITE_OK) return 1;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

/* A file was there where a folder is now, and the older drive gave that
 * file back: it goes aside as an older version does. 0, or -1. */
static int add_in_the_way(bd_catalog *cat, behind_list *l, int64_t source_id, const char *root, const char *rel)
{
    for (const char *s = strchr(rel, '/'); s; s = strchr(s + 1, '/')) {
        char *part = bd_sprintf("%.*s", (int)(s - rel), rel), *path = part ? bd_path_join(root, part) : NULL;
        if (!path) {
            free(part);
            return -1;
        }
        bd_stat_t st;
        if (bd_stat(path, &st) != 0 || !st.is_file) {
            int gone = bd_stat(path, &st) != 0;
            free(part);
            free(path);
            if (gone) return 0;
            continue;
        }
        int leave = stands_here(cat, source_id, part);
        for (size_t i = 0; !leave && i < l->n; i++) leave = !l->v[i].id && strcmp(l->v[i].path, path) == 0;
        int rc = leave || list_add(l, source_id, root, part) ? 0 : -1;
        free(part);
        free(path);
        return rc;
    }
    return 0;
}

/* What a catch-up cut short by a crash or a power cut left half written
 * beside f goes, if it is no file of the person's. */
static void drop_half_written(bd_catalog *cat, int64_t source_id, const behind_file *f, const char *root)
{
    char *tmp = f->id ? bd_sprintf("%s" BD_TMP_MARKER, f->path) : NULL;
    bd_stat_t st;
    sqlite3_stmt *q;
    if (tmp && bd_stat(tmp, &st) == 0 && st.is_file &&
        sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes WHERE source_id=?1 AND rel_path=?2", -1, &q, NULL) == SQLITE_OK) {
        const char *rel = tmp + strlen(root);
        while (*rel == '/' || *rel == '\\') rel++;
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
        int own = sqlite3_step(q) != SQLITE_ROW;
        sqlite3_finalize(q);
        if (own) bd_remove_left(tmp);
    }
    free(tmp);
}

/* What is here is a later version of the file than what would be brought. */
static int later_here(bd_catalog *cat, const behind_file *f, const char *hash)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM versions h, versions b WHERE h.node_id=?1 AND h.hash=?2 AND b.id=?3 AND (COALESCE(h.current_seq,0), h.version_no)>(COALESCE(b.current_seq,0), b.version_no)", -1, &q, NULL) != SQLITE_OK) return 1;
    sqlite3_bind_int64(q, 1, f->id);
    sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, f->version);
    int yes = sqlite3_step(q) != SQLITE_DONE;
    sqlite3_finalize(q);
    return yes;
}

/* The file has its last contents after all: then those are what is to be
 * here, and nothing is brought. */
static void last_here(behind_file *f)
{
    bd_stat_t st;
    char hash[BD_HASH_HEX_LEN + 1];
    if (!f->last || bd_stat(f->path, &st) != 0 || !st.is_file || st.is_link || st.size != f->last_size || bd_hash_file(f->path, NULL, hash, NULL) != 0 || strcmp(hash, f->last_hash) != 0) return;
    char *was = f->hash;
    f->hash = f->last_hash;
    f->last_hash = was;
    f->version = f->last;
    f->size = f->last_size;
    f->last = 0;
}

/* The older file at f->path goes aside, in its folder: a restore writes over
 * nothing. When it does not, it is left as it is, and why is said. */
static void put_aside(bd_catalog *cat, const char *root, const behind_file *f, bd_log_fn log, void *log_ctx)
{
    bd_stat_t st, now;
    char hash[BD_HASH_HEX_LEN + 1];
    if (bd_stat(f->path, &st) != 0 || (!st.is_file && !st.is_link)) return;
    char *link = st.is_link ? bd_strdup(f->path) : bd_link_on_way(root, f->path);
    if (link) {
        bd_logf(log, log_ctx, "%s is not brought up to date: %s is a link", f->path, link);
        free(link);
        return;
    }
    if (bd_hash_file(f->path, NULL, hash, NULL) != 0) {
        bd_logf(log, log_ctx, bd_open_was_in_use() ? "%s is open in another program: left as it is. Close it and do this again"
                                                   : "%s cannot be read: left as it is", f->path);
        return;
    }
    if (f->hash && strcmp(hash, f->hash) == 0) return; /* up to date */
    if (f->last && later_here(cat, f, hash)) {
        bd_logf(log, log_ctx, "%s is left as it is: what the drives have of it is older than what is here", f->path);
        return;
    }
    if (!known(cat, f, hash)) {
        bd_logf(log, log_ctx, f->id ? "%s changed since it was scanned: left as it is" : "%s is where a folder must go, and was never backed up: left as it is", f->path);
        return;
    }
    if (bd_open_elsewhere(f->path)) {
        bd_logf(log, log_ctx, "%s is open in another program: left as it is. Close it and do this again", f->path);
        return;
    }
    /* Cut short between the two halves of a rename, one file has both names:
     * once the new one lasts, the old one goes. */
    if (bd_same_file(f->path, f->aside) == 1) {
        char *dir = bd_strdup(f->path);
        size_t n = dir ? strlen(dir) - strlen(bd_rel_basename(dir)) : 0;
        if (n > 1) dir[n - 1] = '\0';
        int gone = n > 1 && bd_fsync_dir(dir) == 0 && bd_same_file(f->path, f->aside) == 1 && bd_remove(f->path) == 0;
        free(dir);
        if (gone) return;
    }
    if (bd_stat(f->aside, &now) == 0) {
        bd_logf(log, log_ctx, "%s is left as it is: there is a %s already. Move that away and do this again", f->path, f->aside);
        return;
    }
    if (bd_stat(f->path, &now) != 0 || now.size != st.size || now.mtime_ns != st.mtime_ns) {
        bd_logf(log, log_ctx, "%s changed since it was scanned: left as it is", f->path);
        return;
    }
    int rc = bd_rename_noreplace(f->path, f->aside);
    if (rc == 0 && bd_stat(f->aside, &now) == 0 && now.size == st.size && now.mtime_ns == st.mtime_ns) return;
    if (rc != -1) (void)bd_rename_noreplace(f->aside, f->path); /* written to just now, or the disk did not confirm the name */
    bd_logf(log, log_ctx, "%s could not be put aside: left as it is", f->path);
}

static void put_back(const behind_file *f, bd_log_fn log, void *log_ctx)
{
    if (bd_rename_noreplace(f->aside, f->path) == -1) bd_logf(log, log_ctx, "%s could not be put back: it is %s now", f->path, f->aside);
}

/* The last version of f is at its place: 2 as the restore wrote or found it,
 * and flushed it; 1 by its contents; 0 no. */
static int is_there(bd_catalog *cat, const behind_file *f)
{
    bd_stat_t st;
    char hash[BD_HASH_HEX_LEN + 1];
    if (bd_stat(f->path, &st) != 0 || !st.is_file || st.is_link || st.size != f->size) return 0;
    if (bd_restored_there(cat, f->id, f->version, f->path)) return 2;
    return f->hash && bd_hash_file(f->path, NULL, hash, NULL) == 0 && strcmp(hash, f->hash) == 0;
}

/* The older file put aside is removed when the same contents were just read
 * from a drive; else it stays, counted. lasts: what took its place is on the
 * disk. */
static void drop_aside(bd_catalog *cat, const behind_file *f, int lasts, bd_store **store, bd_catch_up_stats *out, bd_log_fn log, void *log_ctx)
{
    bd_stat_t st, now;
    char hash[BD_HASH_HEX_LEN + 1];
    int why = !lasts                                                                                             ? 1
              : bd_cancelled(cat)                                                                                 ? 2
              : bd_stat(f->aside, &st) != 0 || bd_hash_file(f->aside, NULL, hash, NULL) != 0                      ? 3
              : !known(cat, f, hash)                                                                          ? 4
              : !bd_read_back_somewhere(cat, f->id, hash, st.size, store)                                         ? 5
              : bd_open_elsewhere(f->aside)                                                                       ? 6
              : bd_stat(f->aside, &now) != 0 || now.size != st.size || now.mtime_ns != st.mtime_ns || now.ctime_ns != st.ctime_ns ? 4
              : bd_remove_read_only(f->aside) != 0                                                                ? 3
                                                                                                                  : 0;
    if (!why) return;
    out->files_kept++;
    bd_logf(log, log_ctx,
            why == 1   ? "the older version of %s is kept as %s, as the disk did not confirm that the newer one lasts. Delete it once you no longer need it"
            : why == 2 ? "the older version of %s is kept as %s, as this was stopped. Delete it once you no longer need it"
            : why == 3 ? "the older version of %s is kept as %s, as it cannot be read or removed. Delete it once you no longer need it"
            : why == 4 ? "the older version of %s is kept as %s, as it changed since it was backed up. Delete it once you no longer need it"
            : why == 5 ? "the older version of %s is kept as %s, as no drive plugged in now has a copy of it that reads back right. Delete it once you no longer need it"
                       : "the older version of %s is kept as %s, as another program has it open. Delete it once you no longer need it",
            f->path, f->aside);
}

/* The folders from top down made for the file at path, where one was left
 * empty. */
static void drop_empty(const char *top, const char *path)
{
    char *p = bd_strdup(path);
    for (size_t i = p ? strlen(p) : 0; p && i-- > strlen(top);) {
        if (p[i] != '/' && p[i] != '\\') continue;
        p[i] = '\0';
        bd_rmdir_empty(p);
    }
    free(p);
}

/* The files of the root that have an earlier name here get their last one,
 * over nothing: their contents are what the scan found, or were just brought
 * up to date. */
static bd_status rename_as_last(bd_catalog *cat, int64_t source_id, const char *root, bd_catch_up_stats *out, bd_log_fn log, void *log_ctx)
{
    typedef struct { int64_t id, size, mtime; char *rel, *to; int named; } one;
    one *v = NULL;
    size_t n = 0, cap = 0;
    sqlite3_stmt *q;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.size, n.mtime_ns, n.rel_path, d.rel_path FROM parted d JOIN nodes n ON n.id=d.node_id WHERE d.kind=" BD_STR(BD_PARTED_NAME)
                                    " AND n.source_id=?1 AND n.deleted=0 AND n.unread=0 AND n.is_dir=0 ORDER BY n.rel_path", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files with an earlier name");
    sqlite3_bind_int64(q, 1, source_id);
    while (s == BD_OK && bd_row(cat, q)) {
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            one *p = realloc(v, cap * sizeof(*p));
            if (!p) {
                s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
                break;
            }
            v = p;
        }
        v[n].named = 0;
        v[n].id = sqlite3_column_int64(q, 0);
        v[n].size = sqlite3_column_int64(q, 1);
        v[n].mtime = sqlite3_column_int64(q, 2);
        v[n].rel = bd_strdup((const char *)sqlite3_column_text(q, 3));
        v[n].to = bd_strdup((const char *)sqlite3_column_text(q, 4));
        n++;
        if (!v[n - 1].rel || !v[n - 1].to) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }
    sqlite3_finalize(q);
    int began = s == BD_OK && n && bd_exec(cat, "BEGIN") == 0;
    if (began) bd_edit_begin(cat);
    /* One waits for the name that another gives up: each round names those
     * that can be, and the last one says why the others cannot. */
    for (size_t i = 0, named = 0, last = n < 2; began && !bd_cancelled(cat); i++) {
        if (i == n) {
            if (last) break;
            last = !named;
            named = i = 0;
        }
        if (v[i].named) continue;
        char *from = bd_path_join(root, v[i].rel), *to = bd_path_join(root, v[i].to), *link = NULL;
        bd_stat_t st, there;
        const char *why = NULL;
        int done = 0;
        if (!from || !to || !bd_stored_path_safe(v[i].to)) why = "its last name cannot be used";
        /* A run cut short gave it the name, and could not record it. */
        else if (bd_stat_ex(from, &st) == 1 && bd_stat(to, &there) == 0 && there.is_file && !there.is_link && there.size == v[i].size && there.mtime_ns == v[i].mtime) done = 1;
        else if (bd_stat(from, &st) != 0 || !st.is_file || st.size != v[i].size || st.mtime_ns != v[i].mtime) why = "it changed since it was scanned";
        else if (st.is_link || (link = bd_link_on_way(root, from)) != NULL || (link = bd_link_on_way(root, to)) != NULL) why = "there is a link on the way";
        else if (bd_open_elsewhere(from)) why = "another program has it open";
        else if (bd_stat(to, &there) == 0 && bd_same_file(from, to) != 1) why = "something else has that name";
        if (!why && !done) {
            char *dir = bd_strdup(to);
            size_t len = dir ? strlen(dir) - strlen(bd_rel_basename(dir)) : 0;
            if (len > 1) dir[len - 1] = '\0';
            if (!dir || bd_mkdirs(dir) != 0 || bd_rename_noreplace(from, to) == -1) why = "the disk did not take the name";
            free(dir);
        }
        if (why && !last) {
            /* the next round */
        } else if (why) {
            out->files_failed++;
            bd_logf(log, log_ctx, "%s was called %s when it was backed up last, and keeps its earlier name: %s", v[i].rel, v[i].to, why);
        } else {
            out->files_renamed++;
            v[i].named = 1;
            named++;
            size_t top = strlen(root);
            char *first = bd_sprintf("%s/", root); /* the root itself stays */
            if (first && strlen(from) > top) drop_empty(first, from);
            free(first);
            bd_node_renamed(cat, v[i].id, source_id, v[i].to);
            run1(cat, "DELETE FROM parted WHERE node_id=?1 AND kind=" BD_STR(BD_PARTED_NAME), v[i].id, 0);
        }
        free(link);
        free(from);
        free(to);
    }
    if (began && bd_commit(cat) != 0) {
        bd_exec(cat, "ROLLBACK");
        s = bd_fail_db(cat, "record the files that were renamed");
    }
    if (began) bd_edit_end(cat);
    for (size_t i = 0; i < n; i++) {
        free(v[i].rel);
        free(v[i].to);
    }
    free(v);
    return s;
}

/* A drive went while it was read: s, said as what was going on. */
static bd_status drive_went(bd_catalog *cat, bd_status s, int64_t media_id)
{
    if (s != BD_ERR_DRIVE_GONE || !media_id) return s;
    return bd_fail_drive_gone(cat, media_id,
                              "\"%s\" stopped answering or was unplugged while files were brought up to date. No file was lost, and nothing on"
                              " the drive was marked missing or damaged; plug it in again and bring the files up to date again",
                              NULL);
}

static void cut_to_folder(char *path)
{
    size_t len = strlen(path) - strlen(bd_rel_basename(path));
    if (len > 1) path[len - 1] = '\0';
}

bd_status bd_behind_beside(bd_catalog *cat, int64_t source_id, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_catch_up_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    sqlite3_stmt *q;
    bd_status s = BD_OK;
    int64_t last = 0, version = 0;
    bd_cancel_reset(cat);
    if (known_here(cat) != 0 || sqlite3_prepare_v2(cat->db, "SELECT n.id, d.version_id, s.path, n.rel_path, " PARTED_READY ", " PLAIN_HERE("d.version_id") PARTED_FROM " AND d.kind=" BD_STR(BD_PARTED_CONTENTS) " AND (n.id, d.version_id)>(?2, ?3) ORDER BY n.id, d.version_id LIMIT 1", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files changed in two places");
    while (s == BD_OK && !bd_cancelled(cat)) {
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_int64(q, 2, last);
        sqlite3_bind_int64(q, 3, version);
        if (!bd_row(cat, q)) break;
        last = sqlite3_column_int64(q, 0);
        version = sqlite3_column_int64(q, 1);
        char *root = bd_strdup((const char *)sqlite3_column_text(q, 2)), *rel = bd_strdup((const char *)sqlite3_column_text(q, 3));
        int ready = sqlite3_column_int(q, 4), waits = ready && !sqlite3_column_int(q, 5) && !bd_catalog_is_unlocked(cat);
        sqlite3_reset(q);
        char *path = root && rel && bd_stored_path_safe(rel) ? bd_path_join(root, rel) : NULL, *link = NULL;
        bd_stat_t st;
        if (waits) stats->files_need_passphrase++;
        else if (!ready && !bd_marked_version(cat, version)) stats->files_offline++;
        else if (!path || bd_stat(root, &st) != 0 || !st.is_dir) stats->files_failed++;
        else if ((link = bd_link_on_way(root, path)) != NULL) {
            stats->files_failed++;
            bd_logf(log, log_ctx, "nothing was put beside %s: %s is a link", path, link);
        } else {
            /* In its folder; where a file has the place of that here, in the
             * one above. */
            size_t top = strlen(root);
            char *up = NULL;
            cut_to_folder(path);
            for (up = bd_strdup(path); up && strlen(up) > top; cut_to_folder(up)) {
                if (bd_stat(up, &st) != 0) continue; /* the restore makes it */
                if (st.is_dir) break;
                cut_to_folder(up);
                memcpy(path, up, strlen(up) + 1);
                break;
            }
            free(up);
            bd_restore_opts opts;
            bd_restore_stats rs;
            memset(&opts, 0, sizeof(opts));
            opts.keep_both = 1;
            s = bd_restore_version_ex(cat, version, path, &opts, &rs, log, log_ctx);
            s = drive_went(cat, s, rs.drive_gone);
            if (s == BD_OK && rs.files_restored + rs.files_already_there > 0) {
                stats->files_done++;
                run1(cat, "DELETE FROM parted WHERE node_id=?1 AND kind=" BD_STR(BD_PARTED_CONTENTS) " AND version_id=?2", last, version);
            } else if (s == BD_OK) stats->files_failed++;
        }
        free(link);
        free(root);
        free(rel);
        free(path);
    }
    sqlite3_finalize(q);
    return s;
}

/* The file that was where a folder is now is no more under its name. */
static int set_gone(bd_catalog *cat, const behind_file *f)
{
    static const char *const SET[] = {
        "UPDATE nodes SET deleted=1, deleted_ack=1, unread=0, unread_size=NULL, unread_ms=NULL WHERE source_id=?1 AND rel_path=?2 AND is_dir=0 AND deleted=0",
        "DELETE FROM parted WHERE node_id IN (SELECT id FROM nodes WHERE source_id=?1 AND rel_path=?2 AND is_dir=0)",
    };
    int rc = 0;
    for (size_t i = 0; !rc && i < 2; i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, SET[i], -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(q, 1, f->source_id);
        sqlite3_bind_text(q, 2, f->rel, -1, SQLITE_STATIC);
        rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
        sqlite3_finalize(q);
    }
    return rc;
}

static bd_status catch_up_root(bd_catalog *cat, int64_t source_id, const char *root, bd_catch_up_stats *out, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    behind_list l = {0};
    bd_status s = BD_OK;
    int locked = !bd_catalog_is_unlocked(cat), may = one(cat, "SELECT " MAY_BE_ON_A_DRIVE " AND ?1", 1) != 0;
    int alike = behind_alike(cat, source_id);
    if (alike < 0 || sqlite3_prepare_v2(cat->db, BEHIND_WITH " SELECT w.id, w.rel_path, v.size, v.id, v.hash, " READY_PLAIN ", CASE WHEN w.last<>w.br THEN w.last END,"
                                                 " (SELECT x.hash FROM versions x WHERE x.id=w.last), (SELECT x.size FROM versions x WHERE x.id=w.last)" BEHIND_ROWS " WHERE " READY
                                                 " AND w.id NOT IN (SELECT node_id FROM temp.behind_leave)", -1, &q, NULL) != SQLITE_OK) {
        behind_alike_end(cat, alike);
        return bd_fail_db(cat, "list the files not brought up to date yet");
    }
    sqlite3_bind_int64(q, 1, source_id);
    while (s == BD_OK && bd_row(cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 1);
        /* Left as it is, with nothing put aside for it. */
        if (locked && !sqlite3_column_int(q, 5)) {
            out->files_need_passphrase++;
            continue;
        }
        if (!rel || !bd_stored_path_safe(rel)) {
            out->files_failed++;
            continue;
        }
        int64_t id = sqlite3_column_int64(q, 0), size = sqlite3_column_int64(q, 2), version = sqlite3_column_int64(q, 3);
        char *hash = bd_strdup((const char *)sqlite3_column_text(q, 4));
        behind_file *f = hash && add_in_the_way(cat, &l, source_id, root, rel) == 0 ? list_add(&l, source_id, root, rel) : NULL;
        if (!f) {
            free(hash);
            s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
            break;
        }
        f->id = id;
        f->size = size;
        f->version = version;
        f->hash = hash;
        f->last = sqlite3_column_int64(q, 6);
        f->last_size = sqlite3_column_int64(q, 8);
        if (f->last && !(f->last_hash = bd_strdup((const char *)sqlite3_column_text(q, 7)))) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }
    sqlite3_finalize(q);
    /* One a stop left aside is taken as put aside now. */
    for (size_t i = 0; s == BD_OK && i < l.n && !bd_cancelled(cat); i++) {
        drop_half_written(cat, source_id, &l.v[i], root);
        last_here(&l.v[i]);
        put_aside(cat, root, &l.v[i], log, log_ctx);
    }
    bd_restore_stats rs;
    memset(&rs, 0, sizeof(rs));
    if (s == BD_OK && l.n && !bd_cancelled(cat)) {
        s = bd_restore_behind(cat, source_id, root, &rs, log, log_ctx);
        s = drive_went(cat, s, rs.drive_gone);
    }
    behind_alike_end(cat, alike);
    /* What came of it, whatever stopped it. */
    bd_stat_t st;
    bd_store *store = NULL;
    sqlite3_stmt *u = NULL, *stays = NULL, *was = NULL;
    bd_history_as(cat, -1);
    if (sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) " WHERE id=?1", -1, &u, NULL) != SQLITE_OK && s == BD_OK)
        s = bd_fail_db(cat, "record the files brought up to date");
    /* One that came as an older version: that is its last one now, as of a job
     * of its own; or it goes on waiting, while a drive may have a later one. */
    if ((sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=" BD_STR(BD_UNREAD_OLDER_NO) ", unread_size=?2, unread_ms=COALESCE(unread_ms, ?3), ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) " WHERE id=?1", -1, &stays, NULL) != SQLITE_OK ||
         sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) ", current_version_id=v.id, size=v.size, mtime_ns=v.mtime_ns, data_size=NULL, data_bytes=NULL"
                                     " FROM versions v WHERE nodes.id=?1 AND v.id=?2", -1, &was, NULL) != SQLITE_OK) && s == BD_OK)
        s = bd_fail_db(cat, "record the files brought up to date");
    int began = bd_exec(cat, "BEGIN") == 0;
    int64_t edit = 0;
    for (size_t i = 0; i < l.n; i++) {
        behind_file *f = &l.v[i];
        if (!f->id) continue;
        int aside = bd_stat(f->aside, &st) == 0 && st.is_file;
        f->there = is_there(cat, f);
        if (!f->there) {
            out->files_failed++;
            if (aside && bd_stat(f->path, &st) != 0) put_back(f, log, log_ctx);
            continue;
        }
        if (aside) drop_aside(cat, f, f->there == 2, &store, out, log, log_ctx);
        if (f->last) out->files_older++;
        else out->files_done++;
        sqlite3_stmt *set = !f->last ? u : may ? stays : was;
        if (set) {
            sqlite3_reset(set);
            sqlite3_bind_int64(set, 1, f->id);
            if (set == stays) sqlite3_bind_int64(set, 2, f->size);
            if (set == stays) sqlite3_bind_int64(set, 3, bd_now_ms());
            if (set == was) {
                sqlite3_bind_int64(set, 2, f->version);
                if (!edit) edit = bd_edit_begin(cat);
                bd_history_as(cat, 0);
            }
            if (sqlite3_step(set) != SQLITE_DONE && s == BD_OK) s = bd_fail_db(cat, "record the files brought up to date");
            bd_history_as(cat, -1);
            if (set != stays) run1(cat, "DELETE FROM look_waits WHERE node_id=?1", f->id, 0);
        }
    }
    /* Files where a folder went. */
    for (size_t i = 0; i < l.n; i++) {
        behind_file *f = &l.v[i];
        if (f->id || bd_stat(f->aside, &st) != 0 || !st.is_file) continue;
        int lasts = 0;
        size_t top = strlen(f->path);
        for (size_t k = 0; k < l.n; k++) {
            const behind_file *in = &l.v[k];
            if (!in->id || strncmp(in->path, f->path, top) != 0 || (in->path[top] != '/' && in->path[top] != '\\')) continue;
            if (in->there == 2) lasts = 1;
            else if (bd_stat(in->path, &st) != 0) drop_empty(f->path, in->path);
        }
        if (bd_stat(f->path, &st) != 0) put_back(f, log, log_ctx);
        else if (st.is_dir) {
            drop_aside(cat, f, lasts, &store, out, log, log_ctx);
            if (set_gone(cat, f) != 0 && s == BD_OK) s = bd_fail_db(cat, "record the files brought up to date");
        }
    }
    bd_store_close(store);
    sqlite3_finalize(u);
    sqlite3_finalize(stays);
    sqlite3_finalize(was);
    if (edit) bd_edit_end(cat);
    if (began && bd_commit(cat) != 0) {
        bd_exec(cat, "ROLLBACK");
        if (s == BD_OK) s = bd_fail_db(cat, "record the files brought up to date");
    }
    bd_history_as(cat, 0);
    bd_restore_checked_clear(cat);
    list_free(&l);
    bd_status w = bd_waits_settle(cat);
    return s == BD_OK ? w : s;
}

/* ---- as they were before a change of many files -------------------------------- */

/* The database takes the files of source_id (0: any) and prefix as they were
 * before a change of many files at once: of those that wait to be brought up to
 * date (before_ms 0), or of a root that nothing is known of yet, for each change
 * that began at before_ms or later. All in one transaction, as an edit: the
 * history keeps what was. */
static int change_undo(bd_catalog *cat, int64_t source_id, const char *prefix, int64_t before_ms, int64_t *files, int64_t *left, int64_t *unsure)
{
    /* temp.change_pick: the changes asked about (bd_change_pick), by their date or as
     * those that something waits of. v: the last version the file had before them. */
#define FROM_PICKED(v) "EXISTS(SELECT 1 FROM temp.change_ver pv JOIN temp.change_pick pp ON pp.ev=pv.ev WHERE pv.id=" v " AND pv.job>=pp.from_job AND pv.how<>" BD_STR(CHANGE_KEPT) ")"
#define SCOPE "(?1=0 OR n.source_id=?1) AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/')"
    static const char *const DO[] = {
        "CREATE TEMP TABLE IF NOT EXISTS undo(id INTEGER PRIMARY KEY, v INTEGER, was_gone INTEGER NOT NULL, unknown INTEGER NOT NULL, unsure INTEGER NOT NULL, told INTEGER NOT NULL)",
        "DELETE FROM temp.undo",
        "INSERT OR IGNORE INTO temp.change_pick(ev, from_job) SELECT ev, 0 FROM ("
        "  SELECT cv.ev FROM nodes n JOIN temp.change_ver cv ON cv.id=n.current_version_id WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_BEHIND("n") " AND " SCOPE
        "  UNION SELECT cv.ev FROM parted d JOIN nodes n ON n.id=d.node_id JOIN temp.change_ver cv ON cv.id=d.version_id WHERE d.kind=" BD_STR(BD_PARTED_CONTENTS) " AND " SCOPE
        "  UNION SELECT cw.ev FROM parted d JOIN nodes n ON n.id=d.node_id JOIN temp.change_went cw ON cw.node_id=n.id WHERE d.kind=" BD_STR(BD_PARTED_DELETED) " AND " SCOPE ") WHERE ?3=0 AND ev NOT IN " BD_SQL_YOURS,
        /* The one asked about (behind_change); another is on its own later: it may be the person's. */
        "DELETE FROM temp.change_pick WHERE ?3=0 AND ev<>(SELECT e.ev FROM temp.change_pick p JOIN temp.change_ev e ON e.ev=p.ev ORDER BY " ASKED_FIRST " LIMIT 1)",
        "INSERT INTO temp.undo SELECT n.id, " BD_SQL_BEFORE_CHANGE("n") ", n.deleted<>0, EXISTS(SELECT 1 FROM settings ks WHERE ks.key='" KEY "'||n.source_id),"
        "   " BD_SQL_UNSURE_IN("n") ", EXISTS(SELECT 1 FROM temp.change_ver tv WHERE tv.id=n.current_version_id AND tv.told)"
        "  FROM nodes n WHERE n.is_dir=0 AND n.left_out=0 AND n.current_version_id IS NOT NULL AND " BD_SQL_ACTIVE("n") " AND " SCOPE
        "   AND CASE WHEN n.deleted THEN EXISTS(SELECT 1 FROM temp.change_went cw JOIN temp.change_pick cp ON cp.ev=cw.ev WHERE cw.node_id=n.id AND cw.job>=cp.from_job AND cw.job=" BD_SQL_WENT_AT("n") ")"
        "    ELSE " FROM_PICKED("n.current_version_id") " AND (" BD_SQL_BEHIND("n") " OR EXISTS(SELECT 1 FROM settings ks WHERE ks.key='" KEY "'||n.source_id)) END AND ?3=?3",
        /* Still here, and gone there by the change alone: with a later version
         * from before that, which was never here. */
        "INSERT OR IGNORE INTO temp.undo SELECT n.id, gv.id, 2, 0, 0, 1 FROM parted d JOIN nodes n ON n.id=d.node_id JOIN versions cv ON cv.id=n.current_version_id JOIN versions gv ON gv.id="
        "  (SELECT ov.id FROM versions ov WHERE ov.node_id=n.id AND NOT " BD_SQL_HIT("ov") " AND ov.first_job>cv.first_job AND " BD_SQL_RESTORABLE_OWN("ov.id") " ORDER BY ov.first_job DESC LIMIT 1)"
        "  WHERE d.kind=" BD_STR(BD_PARTED_DELETED) " AND n.deleted=0 AND n.unread=0 AND " SCOPE
        "   AND EXISTS(SELECT 1 FROM temp.change_went cw JOIN temp.change_pick cp ON cp.ev=cw.ev WHERE cw.node_id=n.id AND cw.job>=cp.from_job) AND ?3=?3",
        /* Gone all the same, or new with the change: nothing to go back to. */
        "DELETE FROM temp.undo WHERE v IS NULL AND (was_gone<>0 OR id IN (SELECT n.id FROM nodes n WHERE n.unread=" BD_STR(BD_UNREAD_OLDER_NO) "))",
        "UPDATE nodes SET deleted=1, deleted_ack=1, unread=0, unread_size=NULL, unread_ms=NULL WHERE id IN (SELECT id FROM temp.undo WHERE v IS NULL)",
        "UPDATE nodes SET deleted=0, deleted_ack=0, unread=CASE WHEN u.unknown THEN 0 WHEN u.was_gone=1 THEN " BD_STR(BD_UNREAD_MISSING_NO) " WHEN u.was_gone THEN " BD_STR(BD_UNREAD_OLDER_NO) " ELSE unread END,"
        "  unread_size=CASE WHEN u.unknown OR u.was_gone=1 THEN NULL WHEN u.was_gone THEN nodes.size ELSE unread_size END, unread_ms=CASE WHEN u.unknown OR u.was_gone THEN NULL ELSE unread_ms END,"
        "  ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) ", current_version_id=v.id, size=v.size, mtime_ns=v.mtime_ns, data_size=NULL, data_bytes=NULL"
        "  FROM temp.undo u JOIN versions v ON v.id=u.v WHERE nodes.id=u.id",
        /* The folders they are in. */
        "UPDATE nodes SET deleted=0, deleted_ack=0 WHERE is_dir<>0 AND deleted<>0 AND id IN (WITH RECURSIVE up(id) AS (SELECT n.parent_id FROM temp.undo u JOIN nodes n ON n.id=u.id WHERE u.v IS NOT NULL"
        "  UNION SELECT n.parent_id FROM up JOIN nodes n ON n.id=up.id WHERE n.parent_id IS NOT NULL) SELECT id FROM up)",
        /* What is here is right: the other place had it otherwise by the change alone. */
        "DELETE FROM parted WHERE kind=" BD_STR(BD_PARTED_CONTENTS) " AND EXISTS(SELECT 1 FROM nodes n WHERE n.id=parted.node_id AND " SCOPE " AND " FROM_PICKED("parted.version_id") ")",
        "DELETE FROM parted WHERE kind=" BD_STR(BD_PARTED_DELETED) " AND EXISTS(SELECT 1 FROM nodes n JOIN temp.change_went cw ON cw.node_id=n.id"
        "  JOIN temp.change_pick cp ON cp.ev=cw.ev WHERE n.id=parted.node_id AND cw.job>=cp.from_job AND " SCOPE ")",
        /* One that waited for the person's word has it, unless files here are still as it left them. */
        "UPDATE alarms SET accepted_job=bd_job() WHERE accepted_job IS NULL AND EXISTS(SELECT 1 FROM temp.change_pick WHERE ev=0)"
        "  AND NOT EXISTS(SELECT 1 FROM temp.change_ver cv JOIN versions cv_v ON cv_v.id=cv.id JOIN nodes n ON n.id=cv.node_id AND n.current_version_id=cv.id WHERE cv.ev=0 AND cv.how<>" BD_STR(CHANGE_KEPT) " AND n.is_dir=0 AND n.deleted=0"
        "   AND " BD_SQL_NOT_FIRST("cv_v") " AND (alarms.source_id IS NULL OR alarms.source_id=n.source_id))",
    };
#undef FROM_PICKED
#undef SCOPE
    *files = *left = *unsure = 0;
    int any = before_ms > 0 ? bd_change_pick(cat, before_ms) : bd_change_jobs(cat);
    if (any <= 0) return any;
    if (before_ms <= 0 && bd_exec(cat, "DELETE FROM temp.change_pick") != 0) return -1;
    int64_t waits = one(cat, "SELECT COALESCE((SELECT MIN(first_job) FROM alarms WHERE accepted_job IS NULL),0) WHERE ?1=0", 0);
    int own = bd_txn_begin(cat);
    if (own < 0) return -1;
    int64_t edit = bd_edit_begin(cat);
    int rc = edit ? 0 : -1;
    for (size_t i = 0; i < sizeof(DO) / sizeof(DO[0]) && !rc; i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, DO[i], -1, &q, NULL) != SQLITE_OK) {
            rc = -1;
            break;
        }
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, before_ms);
        rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
        sqlite3_finalize(q);
    }
    if (!rc && waits && one(cat, "SELECT COUNT(*) FROM alarms WHERE accepted_job IS NULL AND ?1=0", 0) == 0) rc = bd_alarms_changed(cat, waits);
    if (!rc) *files = one(cat, "SELECT COUNT(*) FROM temp.undo WHERE v IS NOT NULL AND ?1=0", 0);
    if (!rc) *left = one(cat, "SELECT COUNT(*) FROM temp.undo WHERE v IS NULL AND ?1=0", 0);
    if (!rc) *unsure = one(cat, "SELECT COUNT(*) FROM temp.undo WHERE unsure AND ?1=0", 0);
    bd_edit_end(cat);
    return bd_txn_end(cat, own, !rc) != 0 || rc ? -1 : 0;
}

/* named: each file, not only how many. */
static void change_undone(bd_catalog *cat, int64_t files, int64_t left, int64_t unsure, int named, bd_log_fn log, void *log_ctx)
{
    if (files && !named) bd_logf(log, log_ctx, files == 1 ? "%lld file is taken as it was before many files changed" : "%lld files are taken as they were before many files changed", (long long)files);
    if (left)
        bd_logf(log, log_ctx, left == 1 ? "%lld file that was new with that change is left out; it is listed with the deleted files" : "%lld files that were new with that change are left out; they are listed with the deleted files",
                (long long)left);
    /* Those of which it cannot be told are named, each: a newer one may be good. And all that is left out. */
    sqlite3_stmt *q;
    if ((!unsure && !left && !named) || !log ||
        sqlite3_prepare_v2(cat->db, "SELECT s.name||'/'||n.rel_path, CASE WHEN u.v IS NULL THEN CASE WHEN u.unsure OR NOT u.told THEN 1 ELSE 3 END WHEN u.unsure THEN 0 ELSE 2 END FROM temp.undo u JOIN nodes n ON n.id=u.id JOIN sources s ON s.id=n.source_id"
                                    " WHERE u.unsure OR ?1 OR u.v IS NULL ORDER BY 1", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int(q, 1, named);
    while (bd_row(cat, q)) {
        const char *file = (const char *)sqlite3_column_text(q, 0);
        const int as = sqlite3_column_int(q, 1);
        if (as == 2) bd_logf(log, log_ctx, "%s: taken as it was before the change of many files; what that left is kept (versions lists it)", file);
        else if (as == 3) bd_logf(log, log_ctx, "%s: came with the change of many files, so it is left out; the drives keep it (deleted lists it)", file);
        else if (as) bd_logf(log, log_ctx, "%s: whether that change left it cannot be told from its contents: it came with it, and is left out; the drives keep it (deleted lists it)", file);
        else bd_logf(log, log_ctx, "%s: whether that change hit it cannot be told from its contents: taken as it was before; the drives keep the newer one too (versions lists it)", file);
    }
    sqlite3_finalize(q);
}

bd_status bd_behind_before(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t before_ms, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    int64_t n = 0, left = 0, not_sure = 0;
    /* Also where the folder is still to be made. */
    char key[48], v[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    if (before_ms <= 0 || !bd_setting_get(cat, key, v, sizeof(v))) return BD_OK;
    if (change_undo(cat, source_id, rel_prefix ? rel_prefix : "", before_ms, &n, &left, &not_sure) != 0) return bd_fail_db(cat, "take the files as they were before the change");
    change_undone(cat, n, left, not_sure, stats != NULL, log, log_ctx);
    if (stats) {
        /* Those that come as before count once they are there. */
        bd_exec(cat, "INSERT OR REPLACE INTO temp.restore_undone SELECT id, CASE WHEN unsure THEN " BD_STR(CHANGE_UNSURE) " ELSE " BD_STR(CHANGE_HIT) " END FROM temp.undo WHERE v IS NOT NULL");
        stats->files_came_left_out += left;
        stats->files_came_unsure += one(cat, "SELECT COUNT(*) FROM temp.undo WHERE v IS NULL AND (unsure OR NOT told) AND ?1=0", 0);
    }
    return BD_OK;
}

/* temp.behind_leave: those that wait with what a change of many files left. */
static int leave_find(bd_catalog *cat, int64_t source_id, int64_t *n)
{
    *n = 0;
    if (bd_exec(cat, "DELETE FROM temp.behind_leave") != 0) return -1;
    int any = known_here(cat) != 0 ? -1 : bd_change_jobs(cat);
    if (any <= 0) return any;
    int alike = behind_alike(cat, source_id);
    int rc = alike < 0 ? -1 : run1(cat, "INSERT INTO temp.behind_leave(node_id) " BEHIND_WITH " SELECT w.id" BEHIND_ROWS " WHERE " BD_SQL_OF_CHANGE("v"), source_id, 0);
    behind_alike_end(cat, alike);
    if (!rc) *n = one(cat, "SELECT COUNT(*) FROM temp.behind_leave WHERE ?1=0", 0);
    return rc;
}

bd_status bd_catch_up(bd_catalog *cat, int64_t source_id, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx)
{
    return bd_catch_up_ex(cat, source_id, BD_CHANGE_LEAVE, stats, log, log_ctx);
}

bd_status bd_catch_up_ex(bd_catalog *cat, int64_t source_id, bd_change_way change, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_catch_up_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    bd_behind b;
    bd_cancel_reset(cat);
    bd_restore_opts behind;
    memset(&behind, 0, sizeof(behind));
    behind.behind_only = 1;
    bd_marked_retry(cat, source_id, &behind, log, log_ctx);
    int64_t undone = 0, left = 0, unsure = 0;
    if (change == BD_CHANGE_UNDO && change_undo(cat, source_id, "", 0, &undone, &left, &unsure) != 0) return bd_fail_db(cat, "take the files as they were before the change");
    change_undone(cat, undone, left, unsure, 1, log, log_ctx);
    stats->files_unsure = unsure;
    if (leave_find(cat, source_id, &stats->files_in_change) != 0) return bd_fail_db(cat, "look for a change of many files at once");
    if (change == BD_CHANGE_TAKE) {
        stats->files_in_change = 0;
        if (bd_exec(cat, "DELETE FROM temp.behind_leave") != 0) return bd_fail_db(cat, "bring the files up to date");
        if (bd_mass_past_mine(cat) != BD_OK) return bd_fail_db(cat, "remember that the change was yours");
    }
    bd_status s = bd_behind_get(cat, source_id, &b);
    if (s != BD_OK) return s;
    /* Not those that no drive has, or that are as late here as on any drive. */
    stats->files_offline = b.older + b.missing - b.ready - b.lost - b.no_copy;
    if (change != BD_CHANGE_TAKE) stats->files_offline -= b.change_older + b.change_missing - b.change_ready;
    if (stats->files_offline < 0) stats->files_offline = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, path FROM sources WHERE active<>0 AND (?1=0 OR id=?1) AND id>?2 ORDER BY id LIMIT 1", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the backup roots");
    int64_t last = 0;
    while (s == BD_OK && !bd_cancelled(cat)) {
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_int64(q, 2, last);
        if (!bd_row(cat, q)) break;
        last = sqlite3_column_int64(q, 0);
        char *path = bd_strdup((const char *)sqlite3_column_text(q, 1));
        sqlite3_reset(q);
        bd_stat_t st;
        if (path && bd_stat(path, &st) == 0 && st.is_dir) {
            s = catch_up_root(cat, last, path, stats, log, log_ctx);
            if (s == BD_OK) s = rename_as_last(cat, last, path, stats, log, log_ctx);
        }
        else if (bd_behind_get(cat, last, &b) == BD_OK) stats->files_failed += b.ready;
        free(path);
    }
    sqlite3_finalize(q);
    bd_exec(cat, "DELETE FROM temp.behind_leave");
    return s;
}
