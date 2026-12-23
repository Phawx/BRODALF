/* Files on this PC that are behind what was backed up last: an older
 * version, or none (nodes.unread BD_UNREAD_OLDER and BD_UNREAD_MISSING).
 *
 * After a PC was lost, its files come back from the drive at hand, and the
 * database from the drive backed up last. What the older drive did not have
 * is then neither changed nor deleted by anyone: it was never brought back.
 * The setting catch_up.<root> holds the last job of the database from before
 * the folder was another one. The next whole scan of the root looks at what
 * it recorded as changed to an older version, or deleted, of the files
 * nothing had happened to since that job, takes that back and marks them;
 * after it, only those marked are looked at so. */
#include "internal.h"
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY "catch_up."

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

int bd_behind_from_now(bd_catalog *cat, int64_t source_id)
{
    char key[48], v[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    if (bd_setting_get(cat, key, v, sizeof(v))) return 0; /* not scanned since: from the first of them */
    snprintf(v, sizeof(v), "%lld moved", (long long)bd_last_job(cat));
    return bd_setting_set(cat, key, v);
}

void bd_behind_none(bd_catalog *cat, int64_t source_id)
{
    char key[48];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    bd_setting_del(cat, key);
    run1(cat, "DELETE FROM temp.behind_was WHERE id IN (SELECT id FROM nodes WHERE source_id=?1)", source_id, 0);
}

int bd_behind_moved_back(bd_catalog *cat, int64_t source_id)
{
    char key[48], v[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)source_id);
    return bd_setting_get(cat, key, v, sizeof(v)) && strstr(v, "moved") ? bd_setting_del(cat, key) : 0;
}

int bd_behind_into(bd_catalog *cat, int64_t from, int64_t into)
{
    char key[48], to[48], v[32], have[32];
    snprintf(key, sizeof(key), KEY "%lld", (long long)from);
    snprintf(to, sizeof(to), KEY "%lld", (long long)into);
    if (!bd_setting_get(cat, key, v, sizeof(v))) return 0;
    /* Of several, the earliest: what changed later is not asked about. */
    if ((!bd_setting_get(cat, to, have, sizeof(have)) || strtoll(have, NULL, 10) > strtoll(v, NULL, 10)) && bd_setting_set(cat, to, v) != 0) return -1;
    return bd_setting_del(cat, key);
}

bd_status bd_behind_begin(bd_catalog *cat)
{
    char sql[160];
    snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO settings(key, value) SELECT '" KEY "'||id, '%lld' FROM sources WHERE COALESCE(last_scan_ms,0)>0",
             (long long)bd_last_job(cat));
    return bd_exec(cat, sql) == 0 ? BD_OK : bd_fail_db(cat, "note that the database was recovered");
}

int bd_behind_scan_begin(bd_catalog *cat)
{
    return bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS behind_was(id INTEGER PRIMARY KEY);"
                        " DELETE FROM temp.behind_was;"
                        " INSERT INTO temp.behind_was SELECT n.id FROM nodes n INDEXED BY nodes_unread WHERE n.is_dir=0 AND n.unread<>0 AND " BD_SQL_BEHIND("n"));
}

/* SQL: node n is, since the scan now (?1) or one cut short since the setting
 * was made, otherwise than its past row p. */
#define FOUND_SINCE                                                                                         \
    "n.since=p.to_job AND (p.to_job=?1 OR p.to_job>(SELECT CAST(ks.value AS INTEGER) FROM settings ks WHERE ks.key='" KEY "'||n.source_id))"
/* Node n is as it was before that (p, which goes) again. */
#define TAKE_BACK                                                                                           \
    " deleted=0, left_out=0, current_version_id=p.version_id, mtime_ns=p.mtime_ns, btime_ns=p.btime_ns, since=p.from_job"

int bd_behind_scan_end(bd_catalog *cat, bd_scan_stats *stats)
{
    static const char *const FIND[] = {
        /* Contents recorded as new now that some file had before. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_known(hash TEXT PRIMARY KEY) WITHOUT ROWID",
        "DELETE FROM temp.behind_known",
        "INSERT INTO temp.behind_known(hash) SELECT hash FROM versions WHERE hash IN (SELECT v.hash FROM past p"
        "  CROSS JOIN nodes n ON n.id=p.node_id JOIN versions v ON v.id=n.current_version_id WHERE " FOUND_SINCE " AND v.first_job=n.since AND v.size>0)"
        "  GROUP BY hash HAVING MIN(first_job)<MAX(first_job)",
        "CREATE TEMP TABLE IF NOT EXISTS behind_now(id INTEGER PRIMARY KEY, why INTEGER NOT NULL, made INTEGER, now INTEGER NOT NULL)",
        "DELETE FROM temp.behind_now",
        /* p: how it was until this job, as it was backed up last. What is
         * there now is one of its older versions, or an older one of a file
         * that had this name (made: the version recorded for it now; now: by
         * this scan). */
        "INSERT INTO temp.behind_now(id, why, made, now)"
        " SELECT n.id, CASE WHEN n.deleted THEN " BD_STR(BD_UNREAD_MISSING_NO) " ELSE " BD_STR(BD_UNREAD_OLDER_NO) " END,"
        " CASE WHEN n.deleted=0 AND v.first_job=n.since THEN v.id END, n.since=?1"
        " FROM past p CROSS JOIN nodes n ON n.id=p.node_id JOIN versions pv ON pv.id=p.version_id LEFT JOIN versions v ON v.id=n.current_version_id"
        " WHERE " FOUND_SINCE " AND p.state=0 AND p.rel_path IS NULL AND n.is_dir=0 AND n.left_out=0"
        " AND (n.deleted<>0 OR (v.id<>pv.id AND (v.first_job<n.since OR (v.first_job=n.since"
        "   AND v.hash IN (SELECT hash FROM temp.behind_known))) AND " BD_SQL_UNREAD("n") "=0 AND n.cloud=0))"
        " AND (n.id IN (SELECT id FROM temp.behind_was)"
        "  OR (p.from_job<=(SELECT CAST(value AS INTEGER) FROM settings WHERE key='" KEY "'||n.source_id)"
        /* Pointed at the folder above it, or one inside it: what is outside
         * it now was left out on purpose. */
        "   AND n.source_id NOT IN (SELECT source_id FROM temp.root_shifts)))",
    };
    static const char *const TAKE[] = {
        "UPDATE nodes SET unread_ms=CASE WHEN nodes.id IN (SELECT w.id FROM temp.behind_was w) THEN nodes.unread_ms"
        "  ELSE (SELECT j.started_ms FROM jobs j WHERE j.id=?1) END,"
        " unread_size=CASE WHEN nodes.deleted THEN NULL ELSE nodes.size END, unread=b.why, size=v.size, ctime_ns=NULL, data_size=NULL, data_bytes=NULL,"
        TAKE_BACK
        " FROM temp.behind_now b JOIN past p ON p.node_id=b.id JOIN versions v ON v.id=p.version_id WHERE nodes.id=b.id AND p.to_job=nodes.since",
        "DELETE FROM past WHERE ?1 AND node_id IN (SELECT id FROM temp.behind_now) AND from_job=(SELECT n.since FROM nodes n WHERE n.id=past.node_id)",
        "DELETE FROM versions WHERE ?1 AND id IN (SELECT made FROM temp.behind_now WHERE made IS NOT NULL)",
        "DELETE FROM temp.scan_gone WHERE ?1 AND node_id IN (SELECT id FROM temp.behind_now)",
        /* The folders they are in. */
        "CREATE TEMP TABLE IF NOT EXISTS behind_dir(id INTEGER PRIMARY KEY)",
        "DELETE FROM temp.behind_dir",
        "INSERT INTO temp.behind_dir WITH RECURSIVE up(id) AS (SELECT n.parent_id FROM temp.behind_now b JOIN nodes n ON n.id=b.id WHERE n.parent_id IS NOT NULL"
        "  UNION SELECT n.parent_id FROM up JOIN nodes n ON n.id=up.id WHERE n.parent_id IS NOT NULL) SELECT id FROM up"
        "  WHERE EXISTS(SELECT 1 FROM nodes n JOIN past p ON p.node_id=n.id WHERE n.id=up.id AND n.deleted<>0 AND " FOUND_SINCE ")",
        "UPDATE nodes SET " TAKE_BACK " FROM temp.behind_dir b JOIN past p ON p.node_id=b.id WHERE ?1 AND nodes.id=b.id AND p.to_job=nodes.since",
        "DELETE FROM past WHERE ?1 AND node_id IN (SELECT id FROM temp.behind_dir) AND from_job=(SELECT n.since FROM nodes n WHERE n.id=past.node_id)",
        "UPDATE root_scans SET changed=MAX(0, changed-(SELECT COUNT(*) FROM temp.behind_now b JOIN nodes n ON n.id=b.id"
        "  WHERE b.now AND b.why=" BD_STR(BD_UNREAD_OLDER_NO) " AND n.source_id=root_scans.source_id)) WHERE job_id=?1",
    };
    sqlite3_stmt *q;
    int64_t job = cat->job_top;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 WHERE EXISTS(SELECT 1 FROM sources s JOIN settings k ON k.key='" KEY "'||s.id WHERE s.active<>0) OR EXISTS(SELECT 1 FROM temp.behind_was)",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    int any = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    if (!any) return 0;
    for (size_t i = 0; i < sizeof(FIND) / sizeof(FIND[0]); i++)
        if (run1(cat, FIND[i], job, 0) != 0) return -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(why=" BD_STR(BD_UNREAD_OLDER_NO) "),0), COUNT(*),"
                                    " COALESCE(SUM(now AND why=" BD_STR(BD_UNREAD_OLDER_NO) "),0), COALESCE(SUM(now),0) FROM temp.behind_now", -1, &q, NULL) != SQLITE_OK) return -1;
    int64_t older = 0, all = 0, older_now = 0, all_now = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        older = sqlite3_column_int64(q, 0);
        all = sqlite3_column_int64(q, 1);
        older_now = sqlite3_column_int64(q, 2);
        all_now = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    int rc = 0;
    bd_history_as(cat, -1);
    for (size_t i = 0; all && !rc && i < sizeof(TAKE) / sizeof(TAKE[0]); i++) rc = run1(cat, TAKE[i], job, 0);
    bd_history_as(cat, 0);
    if (rc) return -1;
    stats->files_older_here += older;
    stats->files_missing_here += all - older;
    stats->files_changed -= older_now;
    stats->files_deleted -= all_now - older_now;
    /* Those roots were looked at whole. */
    return run1(cat, "DELETE FROM settings WHERE key IN (SELECT '" KEY "'||source_id FROM root_scans WHERE job_id=?1 AND whole<>0)", job, 0);
}

/* ---- the files ---------------------------------------------------------------- */

#define READY                                                                                               \
    "EXISTS(SELECT 1 FROM copies c JOIN temp.connected k ON k.media_id=c.media_id WHERE c.version_id=n.current_version_id AND c.state='ok')"
#define BEHIND_FROM                                                                                         \
    " FROM nodes n INDEXED BY nodes_unread JOIN sources s ON s.id=n.source_id AND s.active<>0 JOIN versions v ON v.id=n.current_version_id" \
    " WHERE n.is_dir=0 AND n.unread<>0 AND n.deleted=0 AND " BD_SQL_BEHIND("n") " AND (?1=0 OR n.source_id=?1)"

bd_status bd_behind_get(bd_catalog *cat, int64_t source_id, bd_behind *out)
{
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(u=" BD_STR(BD_UNREAD_OLDER_NO) "),0), COUNT(*), COALESCE(SUM(r),0), COALESCE(SUM(CASE WHEN r THEN size END),0)"
                                    " FROM (SELECT n.unread AS u, v.size AS size, " READY " AS r" BEHIND_FROM ")", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the files not brought up to date yet");
    sqlite3_bind_int64(q, 1, source_id);
    if (bd_row(cat, q)) {
        out->older = sqlite3_column_int64(q, 0);
        out->missing = sqlite3_column_int64(q, 1) - out->older;
        out->ready = sqlite3_column_int64(q, 2);
        out->ready_bytes = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    return BD_OK;
}

bd_status bd_list_behind(bd_catalog *cat, int64_t source_id, bd_behind_fn fn, void *ctx)
{
    int64_t reads = cat->reads_failed;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.source_id, s.name, n.rel_path, n.unread, v.size, n.mtime_ns, v.version_no, " READY ","
                                    " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label AS label FROM copies c JOIN media m ON m.id=c.media_id"
                                    "  WHERE c.version_id=n.current_version_id AND c.state='ok' AND " BD_SQL_USABLE("c") " ORDER BY m.label))"
                                    BEHIND_FROM " ORDER BY s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files not brought up to date yet");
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
        if (fn(ctx, &f) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_behind_keep(bd_catalog *cat, int64_t source_id)
{
    if (bd_exec(cat, "BEGIN IMMEDIATE") != 0) return bd_fail_db(cat, "keep the files as they are");
    bd_history_as(cat, -1);
    int rc = run1(cat, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=NULL WHERE is_dir=0 AND " BD_SQL_BEHIND("nodes")
                       " AND (?1=0 OR source_id=?1)", source_id, 0);
    bd_history_as(cat, 0);
    if (rc || bd_commit(cat) != 0) {
        bd_exec(cat, "ROLLBACK");
        return bd_fail_db(cat, "keep the files as they are");
    }
    return BD_OK;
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

/* id 0: a file where a folder for one of them must go. */
typedef struct { int64_t id, version, size; char *hash, *path, *aside; int there; /* is_there */ } behind_file;
typedef struct { behind_file *v; size_t n, cap; } behind_list;

static void list_free(behind_list *l)
{
    for (size_t i = 0; i < l->n; i++) {
        free(l->v[i].hash);
        free(l->v[i].path);
        free(l->v[i].aside);
    }
    free(l->v);
}

/* 1 when contents with this checksum are a version of file id, as they nearly
 * always are, or of any other. */
static int known(bd_catalog *cat, int64_t id, const char *hash)
{
    int yes = 0;
    for (int any = !id; any < 2 && !yes; any++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, any ? "SELECT 1 FROM versions WHERE hash=?1 AND ?2=?2 LIMIT 1" : "SELECT 1 FROM versions WHERE hash=?1 AND node_id=?2 LIMIT 1",
                               -1, &q, NULL) != SQLITE_OK)
            return 0;
        sqlite3_bind_text(q, 1, hash, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 2, id);
        yes = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    return yes;
}

static behind_file *list_add(behind_list *l, char *path)
{
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        behind_file *v = realloc(l->v, cap * sizeof(*v));
        if (!v) {
            free(path);
            return NULL;
        }
        l->v = v;
        l->cap = cap;
    }
    behind_file *f = &l->v[l->n];
    memset(f, 0, sizeof(*f));
    f->path = path;
    f->aside = path ? bd_sprintf("%s.brodalf-older", path) : NULL;
    if (!f->aside) {
        free(path);
        return NULL;
    }
    l->n++;
    return f;
}

/* The file at rel was renamed on the lost PC, and has its earlier name here:
 * the only one it has. */
static int moved_here(bd_catalog *cat, int64_t source_id, const char *rel)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes n JOIN past p ON p.node_id=n.id AND p.to_job=n.since WHERE n.source_id=?1 AND n.rel_path=?2"
                                    " AND n.deleted=0 AND p.state=0 AND p.rel_path IS NOT NULL", -1, &q, NULL) != SQLITE_OK) return 1;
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
        int leave = moved_here(cat, source_id, part);
        free(part);
        for (size_t i = 0; !leave && i < l->n; i++) leave = !l->v[i].id && strcmp(l->v[i].path, path) == 0;
        if (leave) {
            free(path);
            return 0;
        }
        return list_add(l, path) ? 0 : -1;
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
    if (!known(cat, f->id, hash)) {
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
              : !known(cat, f->id, hash)                                                                          ? 4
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

static bd_status catch_up_root(bd_catalog *cat, int64_t source_id, const char *root, bd_catch_up_stats *out, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    behind_list l = {0};
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.rel_path, v.size, v.id, v.hash" BEHIND_FROM " AND " READY, -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files not brought up to date yet");
    sqlite3_bind_int64(q, 1, source_id);
    while (s == BD_OK && bd_row(cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 1);
        if (!rel || !bd_stored_path_safe(rel)) {
            out->files_failed++;
            continue;
        }
        int64_t id = sqlite3_column_int64(q, 0), size = sqlite3_column_int64(q, 2), version = sqlite3_column_int64(q, 3);
        char *hash = bd_strdup((const char *)sqlite3_column_text(q, 4));
        behind_file *f = hash && add_in_the_way(cat, &l, source_id, root, rel) == 0 ? list_add(&l, bd_path_join(root, rel)) : NULL;
        if (!f) {
            free(hash);
            s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
            break;
        }
        f->id = id;
        f->size = size;
        f->version = version;
        f->hash = hash;
    }
    sqlite3_finalize(q);
    /* One a stop left aside is taken as put aside now. */
    for (size_t i = 0; s == BD_OK && i < l.n && !bd_cancelled(cat); i++) {
        drop_half_written(cat, source_id, &l.v[i], root);
        put_aside(cat, root, &l.v[i], log, log_ctx);
    }
    bd_restore_stats rs;
    memset(&rs, 0, sizeof(rs));
    if (s == BD_OK && l.n && !bd_cancelled(cat)) s = bd_restore_behind(cat, source_id, root, &rs, log, log_ctx);
    /* What came of it, whatever stopped it. */
    bd_stat_t st;
    bd_store *store = NULL;
    sqlite3_stmt *u = NULL;
    bd_history_as(cat, -1);
    if (sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=0, unread_size=NULL, unread_ms=NULL, ctime_ns=NULL WHERE id=?1", -1, &u, NULL) != SQLITE_OK && s == BD_OK)
        s = bd_fail_db(cat, "record the files brought up to date");
    int began = bd_exec(cat, "BEGIN") == 0;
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
        out->files_done++;
        if (u) {
            sqlite3_reset(u);
            sqlite3_bind_int64(u, 1, f->id);
            if (sqlite3_step(u) != SQLITE_DONE && s == BD_OK) s = bd_fail_db(cat, "record the files brought up to date");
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
        else if (st.is_dir) drop_aside(cat, f, lasts, &store, out, log, log_ctx);
    }
    bd_store_close(store);
    sqlite3_finalize(u);
    if (began && bd_commit(cat) != 0) {
        bd_exec(cat, "ROLLBACK");
        if (s == BD_OK) s = bd_fail_db(cat, "record the files brought up to date");
    }
    bd_history_as(cat, 0);
    bd_restore_checked_clear(cat);
    list_free(&l);
    return s;
}

bd_status bd_catch_up(bd_catalog *cat, int64_t source_id, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_catch_up_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    bd_behind b;
    bd_cancel_reset(cat);
    bd_status s = bd_behind_get(cat, source_id, &b);
    if (s != BD_OK) return s;
    stats->files_offline = b.older + b.missing - b.ready;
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
        if (path && bd_stat(path, &st) == 0 && st.is_dir) s = catch_up_root(cat, last, path, stats, log, log_ctx);
        else if (bd_behind_get(cat, last, &b) == BD_OK) stats->files_failed += b.ready;
        free(path);
    }
    sqlite3_finalize(q);
    return s;
}
