/* Read-only queries behind the ghost tree. "Connected" means the drive was
 * passed to bd_media_connect in this session (temp.connected). */
#include "internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int bd_row(bd_catalog *cat, sqlite3_stmt *q)
{
    int rc = sqlite3_step(q);
    if (rc == SQLITE_ROW) return 1;
    if (rc != SQLITE_DONE && cat) {
        char err[sizeof(cat->err)];
        int fe = cat->fail_errno;
        memcpy(err, cat->err, sizeof(err));
        bd_fail_db(cat, "read the database");
        memcpy(cat->read_err, cat->err, sizeof(cat->read_err) - 1);
        cat->read_err[sizeof(cat->read_err) - 1] = '\0';
        cat->read_errno = cat->fail_errno;
        memcpy(cat->err, err, sizeof(err)); /* told by bd_rows_ok */
        cat->fail_errno = fe;
        cat->reads_failed++;
    }
    return 0;
}

bd_status bd_rows_ok(bd_catalog *cat, int64_t before, bd_status s)
{
    if (s != BD_OK || cat->reads_failed == before) return s;
    bd_fail(cat, BD_ERR_DB, "%s", cat->read_err);
    cat->fail_errno = cat->read_errno; /* a full disk is no fault in BRODALF */
    return BD_ERR_DB;
}

const char *bd_catalog_read_failed(const bd_catalog *cat)
{
    return cat && cat->reads_failed ? cat->read_err : NULL;
}

/* Per-file availability, shared by children listing and folder totals.
 * Only drives make a file available: an extra place (a Dropbox folder, a
 * share) is a second line that never counts, so a file whose only copy is
 * there has a state of its own, BD_STATE_PLACE_ONLY (critique 0.23.0, U42). */
#define ON_DRIVE(c) "NOT EXISTS(SELECT 1 FROM media pm WHERE pm.id=" c ".media_id AND pm.secondary<>0)"
/* The file as it is now: not one that changed and no scan could read since,
 * whose copies are of its older contents (critique 0.26.0, 1). */
#define CUR_AVAILABLE \
    "(EXISTS(SELECT 1 FROM copies c JOIN temp.connected k ON k.media_id=c.media_id" \
    " WHERE c.version_id=n.current_version_id AND c.state='ok' AND " ON_DRIVE("c") ") AND NOT " BD_SQL_UNREAD("n") ")"
#define ANY_AVAILABLE \
    "EXISTS(SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id JOIN temp.connected k ON k.media_id=c.media_id" \
    " WHERE v.node_id=n.id AND c.state='ok' AND " ON_DRIVE("c") ")"
#define BAD_CONNECTED \
    "EXISTS(SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id JOIN temp.connected k ON k.media_id=c.media_id" \
    " WHERE v.node_id=n.id AND c.state<>'ok')"
/* A good copy of any version on a drive, plugged in or not. */
#define ANY_COPY \
    "EXISTS(SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id WHERE v.node_id=n.id AND c.state='ok' AND " ON_DRIVE("c") ")"
/* No drive holds the current version, an extra place does; or no drive
 * holds any version, an extra place holds one. */
#define PLACE_ONLY \
    "(NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=n.current_version_id AND c.state='ok' AND " ON_DRIVE("c") ")" \
    " AND EXISTS(SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id WHERE v.node_id=n.id AND c.state='ok'" \
    "  AND (v.id=n.current_version_id OR NOT " ANY_COPY ")))"
/* The version a restore brings back (BD_SQL_RESTORE_VERSION) has a good
 * copy on a plugged-in drive: a restore with the drives plugged in now
 * gives it. A file whose newest backed-up version waits for a drive that
 * is not plugged in is not available, even when an older version is on a
 * plugged-in one (critique 0.23.0, U130). ANY_AVAILABLE first: most files
 * have no copy plugged in at all, and that is quicker to tell. */
#define RESTORE_AVAILABLE \
    "(" ANY_AVAILABLE " AND EXISTS(SELECT 1 FROM copies c JOIN temp.connected k ON k.media_id=c.media_id" \
    " WHERE c.version_id=" BD_SQL_RESTORE_VERSION("n") " AND c.state='ok' AND " ON_DRIVE("c") "))"
/* A restore gives an older version from a plugged-in drive: the newest
 * was never backed up (the folders' count). */
#define OLDER_ONLY "(NOT " CUR_AVAILABLE " AND " RESTORE_AVAILABLE ")"
/* What a restore gives now: the newest version, or an older one. */
#define RESTORE_NOW "(" CUR_AVAILABLE " OR " RESTORE_AVAILABLE ")"

static bd_node_state file_state(int deleted, int cur_avail, int any_avail, int bad_connected, int any_copy, int place_only)
{
    if (deleted) return BD_STATE_DELETED;
    if (cur_avail) return BD_STATE_AVAILABLE;
    if (place_only) return BD_STATE_PLACE_ONLY;
    if (any_avail) return BD_STATE_AVAILABLE_OLDER;
    if (bad_connected) return BD_STATE_BAD;
    if (any_copy) return BD_STATE_OFFLINE;
    return BD_STATE_NO_COPY;
}

/* A folder: older counts files with only an older version on a plugged-in
 * drive, so a folder whose files all changed since their backup is not
 * called backed up on a drive that is not plugged in (critique 0.23.0,
 * U116); place_only files only an extra place holds. */
static bd_node_state folder_state(int64_t total, int64_t available, int64_t with_copy, int64_t older, int64_t place_only)
{
    if (available == total) return BD_STATE_AVAILABLE;
    if (available > 0) return BD_STATE_PARTIAL;
    if (older > 0) return BD_STATE_AVAILABLE_OLDER;
    if (with_copy > 0) return BD_STATE_OFFLINE;
    if (place_only > 0) return BD_STATE_PLACE_ONLY;
    return BD_STATE_NO_COPY;
}

/* A folder the last scan could not list: what is in it now is not known,
 * so it is never "available" whole. */
static bd_node_state unlisted_state(bd_node_state st, int64_t total)
{
    return st != BD_STATE_AVAILABLE ? st : total ? BD_STATE_PARTIAL : BD_STATE_NO_COPY;
}
/* ... folder ?2 of root ?1. */
#define UNLISTED "EXISTS(SELECT 1 FROM unread_folders f WHERE f.source_id=?1 AND f.rel_path=?2)"

/* The good copies of the current version of a node n, on drives that count. */
#define CUR_COPY \
    "(EXISTS(SELECT 1 FROM copies c WHERE c.version_id=n.current_version_id AND c.state='ok' AND " BD_SQL_USABLE("c") \
    " AND " ON_DRIVE("c") ") AND NOT " BD_SQL_UNREAD("n") ")"

/* SQL: drive m is one to name where copies are: it is not marked lost or
 * broken and does not look wiped, or it is plugged in now (a restore reads
 * from it then). */
#define NAMED_DRIVE \
    "(NOT EXISTS(SELECT 1 FROM temp.drive_now dn WHERE dn.media_id=m.id AND dn.gone) OR EXISTS(SELECT 1 FROM temp.connected rk WHERE rk.media_id=m.id))"

/* Drives and extra places holding a good copy of the current version of a
 * file under a folder (?2 its path, "" for the whole source ?1), counting
 * the deleted files when ?3 is not 0: name, plugged in now. */
/* Everything in folder ?2 ('' for the whole root) is a range of rel_path:
 * from "folder/" up to "folder0" ('0' comes right after '/'), which the
 * (source_id, rel_path) index finds without reading the root's other
 * files. A text is less than any blob, so x'' has no upper end. Written
 * with substr(), each folder read every file in the root: a root of
 * 1,000 folders and 100,000 files took 30 seconds to list. */
#define DRIVES_UNDER \
    "SELECT m.label, k.media_id IS NOT NULL FROM media m LEFT JOIN temp.connected k ON k.media_id=m.id" \
    " WHERE " NAMED_DRIVE " AND m.id IN (SELECT c.media_id FROM nodes n JOIN copies c ON c.version_id=n.current_version_id" \
    "   WHERE n.source_id=?1 AND n.is_dir=0 AND (n.deleted=0 OR ?3) AND c.state='ok'" \
    "   AND n.rel_path>=CASE WHEN ?2='' THEN '' ELSE ?2||'/' END AND n.rel_path<CASE WHEN ?2='' THEN x'' ELSE ?2||'0' END)" \
    " ORDER BY m.label COLLATE NOCASE"

/* SQL: node n is a deleted file whose name a folder has now: the files in
 * that folder are under the same node (U03). */
#define FOLDER_NOW(n)                                                                                       \
    "(" n ".is_dir=0 AND " n ".deleted<>0 AND EXISTS(SELECT 1 FROM nodes ic WHERE ic.source_id=" n ".source_id" \
    " AND ic.parent_id=" n ".id AND ic.deleted=0))"

/* Names, ", " between them, built up one at a time. */
typedef struct { char *p; size_t len, cap; } name_list;

static void names_add(name_list *l, const char *name)
{
    if (!name) return;
    size_t add = strlen(name) + 2;
    if (l->len + add + 1 > l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        while (cap < l->len + add + 1) cap *= 2;
        char *p = realloc(l->p, cap);
        if (!p) return;
        l->p = p;
        l->cap = cap;
    }
    if (l->len) {
        memcpy(l->p + l->len, ", ", 2);
        l->len += 2;
    }
    memcpy(l->p + l->len, name, strlen(name));
    l->len += strlen(name);
    l->p[l->len] = 0;
}

/* Run a DRIVES_UNDER statement: every drive, and those plugged in. The
 * strings are "" when there is none; free both. */
static void drives_under(bd_catalog *cat, sqlite3_stmt *q, int64_t source_id, const char *rel, int with_deleted, char **all,
                         char **plugged)
{
    name_list a = {NULL, 0, 0}, p = {NULL, 0, 0};
    if (q) {
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, rel ? rel : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 3, with_deleted);
        while (bd_row(cat, q)) {
            const char *label = (const char *)sqlite3_column_text(q, 0);
            names_add(&a, label);
            if (sqlite3_column_int(q, 1)) names_add(&p, label);
        }
    }
    *all = a.p ? a.p : bd_strdup("");
    *plugged = p.p ? p.p : bd_strdup("");
}

bd_status bd_list_sources(bd_catalog *cat, bd_source_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT s.id, s.name, s.path,"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0),"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0 AND " RESTORE_NOW "),"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0 AND " ANY_COPY "),"
                           " COALESCE((SELECT m.label FROM nodes n JOIN copies c ON c.version_id=n.current_version_id"
                           "   JOIN media m ON m.id=c.media_id WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0"
                           "   AND c.state='ok' AND m.secondary=0 AND " NAMED_DRIVE " LIMIT 1),"
                           "  (SELECT m.label FROM nodes n JOIN copies c ON c.version_id=n.current_version_id"
                           "   JOIN media m ON m.id=c.media_id WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0"
                           "   AND c.state='ok' AND m.secondary=0 LIMIT 1)),"
                           " (SELECT COALESCE(SUM(n.size),0) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0),"
                           " s.active, EXISTS(SELECT 1 FROM temp.missing_sources ms WHERE ms.source_id=s.id),"
                           " COALESCE(s.last_scan_ms,0),"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0 AND " CUR_COPY "),"
                           " COALESCE((SELECT ms.files_gone FROM temp.missing_sources ms WHERE ms.source_id=s.id),0),"
                           " EXISTS(SELECT 1 FROM settings st WHERE st.key='wait_disk.'||s.id),"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0 AND " OLDER_ONLY "),"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0 AND " PLACE_ONLY "),"
                           " CASE WHEN s.active=0 THEN COALESCE(s.stopped_ms,0) ELSE 0 END"
                           " FROM sources s ORDER BY s.name COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list sources");
    sqlite3_stmt *dq = NULL;
    if (sqlite3_prepare_v2(cat->db, DRIVES_UNDER, -1, &dq, NULL) != SQLITE_OK) dq = NULL;
    while (bd_row(cat, q)) {
        bd_source_info info;
        memset(&info, 0, sizeof(info));
        info.source_id = sqlite3_column_int64(q, 0);
        info.name = (const char *)sqlite3_column_text(q, 1);
        info.path = (const char *)sqlite3_column_text(q, 2);
        info.files_total = sqlite3_column_int64(q, 3);
        info.files_available = sqlite3_column_int64(q, 4);
        /* files_available: what a restore gives now; the state goes by the
         * files whose newest version is plugged in (U130). */
        info.files_older_only = sqlite3_column_int64(q, 14);
        info.state = folder_state(info.files_total, info.files_available - sqlite3_column_int64(q, 14),
                                  sqlite3_column_int64(q, 5), sqlite3_column_int64(q, 14), sqlite3_column_int64(q, 15));
        if (info.state == BD_STATE_OFFLINE) info.offline_media_label = (const char *)sqlite3_column_text(q, 6);
        info.bytes_total = sqlite3_column_int64(q, 7);
        info.active = sqlite3_column_int(q, 8);
        info.missing = sqlite3_column_int(q, 9);
        info.last_scan_ms = sqlite3_column_int64(q, 10);
        info.files_backed_up = sqlite3_column_int64(q, 11);
        info.files_gone = sqlite3_column_int64(q, 12);
        info.wait_for_disk = sqlite3_column_int(q, 13);
        if (info.missing && info.wait_for_disk && info.path) {
            bd_stat_t st;
            info.disk_there = !(bd_stat(info.path, &st) == 0 && st.is_dir) && bd_root_disk_there(cat, info.source_id, info.path);
        }
        info.stopped_ms = sqlite3_column_int64(q, 16);
        char *all = NULL, *plugged = NULL;
        drives_under(cat, dq, info.source_id, "", 0, &all, &plugged);
        info.copies_on = all ? all : "";
        info.copies_on_plugged = plugged ? plugged : "";
        int stop = fn(ctx, &info);
        free(all);
        free(plugged);
        if (stop) break;
    }
    sqlite3_finalize(dq);
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_list_children(bd_catalog *cat, int64_t source_id, int64_t parent_node_id, bd_node_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q = NULL, *agg = NULL, *dq = NULL;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.is_dir, n.name, n.rel_path, n.size, n.deleted,"
                           " COALESCE((SELECT version_no FROM versions WHERE id=n.current_version_id),0),"
                           " (SELECT COUNT(*) FROM versions WHERE node_id=n.id),"
                           " " CUR_AVAILABLE ", " RESTORE_AVAILABLE ", " BAD_CONNECTED ", " ANY_COPY ","
                           /* The drive to plug in: one marked lost, or wiped, only when
                            * no other holds any of it. */
                           " COALESCE((SELECT m.label FROM copies c JOIN media m ON m.id=c.media_id"
                           "   WHERE c.version_id=n.current_version_id AND c.state='ok' AND m.secondary=0 AND " NAMED_DRIVE " LIMIT 1),"
                           "  (SELECT m.label FROM copies c JOIN versions v ON v.id=c.version_id JOIN media m ON m.id=c.media_id"
                           "   WHERE v.node_id=n.id AND c.state='ok' AND m.secondary=0 AND " NAMED_DRIVE
                           "   ORDER BY " BD_SQL_RECENT_FIRST("v") " LIMIT 1),"
                           "  (SELECT m.label FROM copies c JOIN media m ON m.id=c.media_id"
                           "   WHERE c.version_id=n.current_version_id AND c.state='ok' AND m.secondary=0 LIMIT 1),"
                           "  (SELECT m.label FROM copies c JOIN versions v ON v.id=c.version_id JOIN media m ON m.id=c.media_id"
                           "   WHERE v.node_id=n.id AND c.state='ok' AND m.secondary=0 ORDER BY " BD_SQL_RECENT_FIRST("v") " LIMIT 1)),"
                           " n.mtime_ns, COALESCE((SELECT mtime_ns FROM versions WHERE id=n.current_version_id),0),"
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label AS label FROM copies c"
                           "   JOIN media m ON m.id=c.media_id WHERE c.version_id=n.current_version_id AND c.state='ok'"
                           "   AND " NAMED_DRIVE " AND NOT " BD_SQL_UNREAD("n") " ORDER BY m.label COLLATE NOCASE)),"
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label AS label FROM copies c"
                           "   JOIN media m ON m.id=c.media_id JOIN temp.connected k ON k.media_id=m.id"
                           "   WHERE c.version_id=n.current_version_id AND c.state='ok' AND NOT " BD_SQL_UNREAD("n")
                           "   ORDER BY m.label COLLATE NOCASE)),"
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label AS label FROM copies c"
                           "   JOIN versions v ON v.id=c.version_id JOIN media m ON m.id=c.media_id"
                           "   WHERE v.node_id=n.id AND (v.id<>COALESCE(n.current_version_id,0) OR " BD_SQL_UNREAD("n") ") AND c.state='ok'"
                           "   AND " NAMED_DRIVE " ORDER BY m.label COLLATE NOCASE)),"
                           " CASE WHEN n.is_dir OR " FOLDER_NOW("n") " THEN (SELECT COUNT(*) FROM nodes d WHERE d.source_id=n.source_id"
                           "   AND d.parent_id=n.id AND (d.is_dir=1 OR " FOLDER_NOW("d") ")) ELSE 0 END,"
                           " COALESCE((SELECT o.changed+1 FROM online_only o WHERE o.node_id=n.id"
                           "   AND o.version_id IS n.current_version_id),0),"
                           " COALESCE(t.efs,0), CASE WHEN t.data_bytes IS NOT NULL AND t.size=n.size AND t.size-t.data_bytes>=" BD_HOLES_MIN_SQL
                           "  THEN t.data_bytes ELSE -1 END, " PLACE_ONLY ","
                           /* Left out by a skip rule, still in its folder: a
                            * file so marked, or a deleted folder whose deleted
                            * files all are (fix check 0.24.0, U142). */
                           " CASE WHEN n.deleted=0 THEN 0 WHEN n.is_dir=0 THEN n.left_out<>0"
                           "  ELSE EXISTS(SELECT 1 FROM nodes d WHERE d.source_id=n.source_id AND d.is_dir=0 AND d.deleted<>0"
                           "   AND d.left_out<>0 AND d.rel_path>n.rel_path||'/' AND d.rel_path<n.rel_path||'0')"
                           "  AND NOT EXISTS(SELECT 1 FROM nodes d WHERE d.source_id=n.source_id AND d.is_dir=0 AND d.deleted<>0"
                           "   AND d.left_out=0 AND d.rel_path>n.rel_path||'/' AND d.rel_path<n.rel_path||'0') END,"
                           " CASE WHEN n.is_dir THEN CASE WHEN EXISTS(SELECT 1 FROM unread_folders f WHERE f.source_id=n.source_id"
                           "   AND f.rel_path=n.rel_path) THEN 2 ELSE 0 END"
                           "  WHEN EXISTS(SELECT 1 FROM online_only o WHERE o.node_id=n.id AND o.version_id IS n.current_version_id) THEN 4"
                           "  ELSE COALESCE((SELECT u.why FROM unread_files u WHERE u.node_id=n.id AND u.version_id IS n.current_version_id),"
                           "   CASE WHEN n.current_version_id IS NULL THEN 1 ELSE 0 END) END, " FOLDER_NOW("n")
                           " FROM nodes n LEFT JOIN file_traits t ON t.node_id=n.id WHERE n.source_id=? AND n.parent_id IS ?"
                           " ORDER BY n.is_dir OR " FOLDER_NOW("n") " DESC, n.name COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "list folder");
        goto done;
    }
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(" RESTORE_NOW "),0), COALESCE(SUM(" ANY_COPY "),0),"
                           " COALESCE(SUM(" CUR_COPY "),0),"
                           " COALESCE((SELECT m.label FROM nodes n2 JOIN copies c ON c.version_id=n2.current_version_id"
                           "   JOIN media m ON m.id=c.media_id WHERE n2.source_id=?1 AND n2.is_dir=0 AND n2.deleted=0"
                           "   AND c.state='ok' AND m.secondary=0 AND " NAMED_DRIVE " AND n2.rel_path>?2||'/' AND n2.rel_path<?2||'0' LIMIT 1),"
                           "  (SELECT m.label FROM nodes n2 JOIN copies c ON c.version_id=n2.current_version_id"
                           "   JOIN media m ON m.id=c.media_id WHERE n2.source_id=?1 AND n2.is_dir=0 AND n2.deleted=0"
                           "   AND c.state='ok' AND m.secondary=0 AND n2.rel_path>?2||'/' AND n2.rel_path<?2||'0' LIMIT 1)),"
                           " COALESCE(SUM(" OLDER_ONLY "),0), COALESCE(SUM(" PLACE_ONLY "),0)"
                           " FROM nodes n WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0"
                           " AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'",
                           -1, &agg, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "count folder");
        goto done;
    }
    if (sqlite3_prepare_v2(cat->db, DRIVES_UNDER, -1, &dq, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "list the drives of a folder");
        goto done;
    }
    sqlite3_bind_int64(q, 1, source_id);
    if (parent_node_id) sqlite3_bind_int64(q, 2, parent_node_id);
    else sqlite3_bind_null(q, 2);

    /* A deleted file whose name a folder took is two entries: the folder
     * as it is now, and the file (critique 0.26.0, 58). */
    int as_folder = 0;
    while (as_folder == 1 || bd_row(cat, q)) {
        as_folder = as_folder == 1 ? 2 : sqlite3_column_int(q, 25) ? 1 : 0;
        bd_node_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = source_id;
        info.is_dir = as_folder == 1 || sqlite3_column_int(q, 1);
        info.name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        int deleted = as_folder != 1 && sqlite3_column_int(q, 5);
        if (as_folder == 1) info.size = 0;
        info.version_no = sqlite3_column_int(q, 6);
        info.version_count = sqlite3_column_int(q, 7);
        info.offline_media_label = (const char *)sqlite3_column_text(q, 12);

        info.subfolders = info.is_dir ? sqlite3_column_int64(q, 18) : 0;
        info.online_only = sqlite3_column_int(q, 19);
        info.efs = sqlite3_column_int(q, 20);
        info.data_bytes = sqlite3_column_int64(q, 21);
        info.left_out = sqlite3_column_int(q, 23);
        info.unread = deleted ? 0 : (bd_unread_why)sqlite3_column_int(q, 24);
        info.mtime_ns = sqlite3_column_int64(q, info.is_dir ? 13 : 14);
        if (!info.mtime_ns) info.mtime_ns = sqlite3_column_int64(q, 13);
        char *label_copy = NULL, *all = NULL, *plugged = NULL;
        if (!info.is_dir) {
            info.state = file_state(deleted, sqlite3_column_int(q, 8), sqlite3_column_int(q, 9),
                                    sqlite3_column_int(q, 10), sqlite3_column_int(q, 11), sqlite3_column_int(q, 22));
            if (info.state != BD_STATE_OFFLINE) info.offline_media_label = NULL;
            info.copies_on = sqlite3_column_type(q, 15) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 15);
            info.copies_on_plugged = sqlite3_column_type(q, 16) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 16);
            info.older_on = "";
            /* Also when an older version is all a plugged-in drive holds (U73). */
            if ((!info.copies_on[0] || info.state == BD_STATE_AVAILABLE_OLDER) && sqlite3_column_type(q, 17) != SQLITE_NULL)
                info.older_on = (const char *)sqlite3_column_text(q, 17);
        } else {
            sqlite3_reset(agg);
            sqlite3_bind_int64(agg, 1, source_id);
            sqlite3_bind_text(agg, 2, info.rel_path, -1, SQLITE_TRANSIENT);
            int64_t with_copy = 0, older = 0, place_only = 0;
            info.offline_media_label = NULL;
            if (sqlite3_step(agg) == SQLITE_ROW) {
                info.files_total = sqlite3_column_int64(agg, 0);
                info.files_available = sqlite3_column_int64(agg, 1);
                with_copy = sqlite3_column_int64(agg, 2);
                info.files_backed_up = sqlite3_column_int64(agg, 3);
                label_copy = bd_strdup((const char *)sqlite3_column_text(agg, 4));
                older = sqlite3_column_int64(agg, 5);
                place_only = sqlite3_column_int64(agg, 6);
            }
            info.files_older_only = older;
            info.state = deleted ? BD_STATE_DELETED
                                 : folder_state(info.files_total, info.files_available - older, with_copy, older, place_only);
            if (info.unread) info.state = unlisted_state(info.state, info.files_total);
            if (info.state == BD_STATE_OFFLINE) info.offline_media_label = label_copy;
            drives_under(cat, dq, source_id, info.rel_path, deleted, &all, &plugged);
            info.copies_on = all ? all : "";
            info.copies_on_plugged = plugged ? plugged : "";
            info.older_on = "";
        }
        int stop = fn(ctx, &info);
        free(label_copy);
        free(all);
        free(plugged);
        if (stop) break;
    }
done:
    sqlite3_finalize(q);
    sqlite3_finalize(agg);
    sqlite3_finalize(dq);
    return bd_rows_ok(cat, reads, s);
}

/* rel as the catalog spells it: the same, or, where names ignore case, in
 * other letter case, or in another Unicode form (U218); the one file or
 * folder that fits. NULL if none or more than one does. */
static char *spelled(bd_catalog *cat, int64_t source_id, const char *rel, int64_t *node_id)
{
    sqlite3_stmt *q;
    char *out = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes WHERE source_id=? AND rel_path=?", -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        *node_id = sqlite3_column_int64(q, 0);
        out = bd_strdup((const char *)sqlite3_column_text(q, 1));
    }
    sqlite3_finalize(q);
    if (out) return out;
    char *key = bd_path_key(rel);
    if (key && sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes WHERE source_id=? AND rel_fold=? LIMIT 2", -1, &q,
                                  NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, key, -1, SQLITE_STATIC);
        while (bd_row(cat, q)) {
            if (found++) { free(out); out = NULL; break; }
            *node_id = sqlite3_column_int64(q, 0);
            out = bd_strdup((const char *)sqlite3_column_text(q, 1));
        }
        sqlite3_finalize(q);
    }
    free(key);
    if (out || found) return out;
    /* Another Unicode form: only a path with letters beyond ASCII can be
     * one, and only paths like that are compared. */
    int high = 0;
    for (const char *c = rel; *c; c++) high |= (unsigned char)*c >= 0x80;
    char *want = high ? bd_nfd(rel) : NULL;
    char *want_key = want ? bd_path_key(want) : NULL;
    if (want && sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes WHERE source_id=?"
                                            " AND length(rel_path)<>length(CAST(rel_path AS BLOB))", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        while (bd_row(cat, q)) {
            char *have = bd_nfd((const char *)sqlite3_column_text(q, 1));
            char *have_key = have && want_key ? bd_path_key(have) : NULL;
            int same = have && (want_key ? have_key && strcmp(have_key, want_key) == 0 : strcmp(have, want) == 0);
            free(have);
            free(have_key);
            if (!same) continue;
            if (found++) { free(out); out = NULL; break; }
            *node_id = sqlite3_column_int64(q, 0);
            out = bd_strdup((const char *)sqlite3_column_text(q, 1));
        }
        sqlite3_finalize(q);
    }
    free(want);
    free(want_key);
    return out;
}

/* The path with the \n, \t, \r and \xNN the command line prints for a
 * control character in a name read back as that character, or NULL when it
 * holds none (what was left of critique 0.25.0, 46). */
static char *shown_back(const char *shown)
{
    char *out = bd_strdup(shown ? shown : "");
    if (!out) return NULL;
    size_t o = 0;
    int found = 0;
    for (const char *p = shown ? shown : ""; *p; p++) {
        int c = -1, skip = 1;
        if (*p == '\\') {
            c = p[1] == 'n' ? '\n' : p[1] == 't' ? '\t' : p[1] == 'r' ? '\r' : -1;
            unsigned v = 0;
            if (p[1] == 'x' && isxdigit((unsigned char)p[2]) && isxdigit((unsigned char)p[3]) && sscanf(p + 2, "%2x", &v) == 1 &&
                v > 0 && (v < 0x20 || v == 0x7f)) {
                c = (int)v;
                skip = 3;
            }
        }
        out[o++] = c >= 0 ? (char)c : *p;
        if (c >= 0) { p += skip; found = 1; }
    }
    out[o] = '\0';
    if (found) return out;
    free(out);
    return NULL;
}

char *bd_node_spelling(bd_catalog *cat, int64_t source_id, const char *rel_path)
{
    char *rel = bd_strdup(rel_path ? rel_path : "");
    if (!rel) return NULL;
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    char *start = rel;
    while (*start == '/') start++;
    size_t len = strlen(start);
    while (len > 0 && start[len - 1] == '/') start[--len] = '\0';
    int64_t id = 0;
    char *out = *start ? spelled(cat, source_id, start, &id) : NULL;
    free(rel);
    /* As it is typed first: on Windows \\ parts folders. */
    char *back = out ? NULL : shown_back(rel_path);
    if (back) out = bd_node_spelling(cat, source_id, back);
    free(back);
    return out;
}

char *bd_moved_to(bd_catalog *cat, int64_t source_id, const char *rel_path, int64_t *node_id, int64_t *moved_ms)
{
    if (node_id) *node_id = 0;
    if (moved_ms) *moved_ms = 0;
    char *rel = bd_strdup(rel_path ? rel_path : "");
    if (!rel) return NULL;
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    char *start = rel;
    while (*start == '/') start++;
    size_t len = strlen(start);
    while (len > 0 && start[len - 1] == '/') start[--len] = '\0';
    char *was = NULL;
    if (*start && source_id) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT name||'/'||?2 FROM sources WHERE id=?1", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, source_id);
            sqlite3_bind_text(q, 2, start, -1, SQLITE_STATIC);
            if (sqlite3_step(q) == SQLITE_ROW) was = bd_strdup((const char *)sqlite3_column_text(q, 0));
            sqlite3_finalize(q);
        }
    } else if (*start) {
        was = bd_strdup(start);
    }
    free(rel);
    if (!was) return NULL;
    /* The file itself, or the files under a folder: where they are now,
     * less what follows the folder in their old place. A file still there
     * comes first. Any name a file had before, not only the last
     * (node_names, U183). */
    char *out = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT CASE WHEN k.path=?1 THEN n.id ELSE 0 END, s.name||'/'||CASE WHEN k.path=?1 THEN n.rel_path"
                           " ELSE substr(n.rel_path, 1, length(n.rel_path)-(length(k.path)-length(?1))) END,"
                           " COALESCE(k.moved_ms,0)"
                           " FROM node_names k JOIN nodes n ON n.id=k.node_id JOIN sources s ON s.id=n.source_id"
                           " WHERE k.path=?1 OR (k.path>?1||'/' AND k.path<?1||'0'"
                           "  AND substr(n.rel_path, length(n.rel_path)-(length(k.path)-length(?1))+1)"
                           "   =substr(k.path, length(?1)+1))"
                           " ORDER BY k.path<>?1, n.deleted, k.rowid DESC LIMIT 1",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, was, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) {
            if (node_id) *node_id = sqlite3_column_int64(q, 0);
            if (moved_ms) *moved_ms = sqlite3_column_int64(q, 2);
            out = bd_strdup((const char *)sqlite3_column_text(q, 1));
        }
        sqlite3_finalize(q);
    }
    free(was);
    return out;
}

bd_status bd_find_node(bd_catalog *cat, int64_t source_id, const char *rel_path, int64_t *out_node_id)
{
    char *rel = bd_strdup(rel_path);
    if (!rel) return BD_ERR_NOMEM;
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    char *start = rel;
    while (*start == '/') start++;
    size_t len = strlen(start);
    while (len > 0 && start[len - 1] == '/') start[--len] = '\0';

    sqlite3_stmt *q;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM nodes WHERE source_id=? AND rel_path=?", -1, &q, NULL) != SQLITE_OK) {
        free(rel);
        return bd_fail_db(cat, "find file");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, start, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) *out_node_id = sqlite3_column_int64(q, 0);
    else {
        /* Typed in other letter case or another Unicode form (U218). */
        int64_t id = 0;
        char *sp = spelled(cat, source_id, start, &id);
        char *back = sp ? NULL : shown_back(rel_path);
        if (sp) *out_node_id = id;
        else if (back) s = bd_find_node(cat, source_id, back, out_node_id);
        else s = bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not in the catalog", rel_path);
        free(sp);
        free(back);
    }
    sqlite3_finalize(q);
    free(rel);
    return s;
}

int64_t bd_restore_version_of(bd_catalog *cat, int64_t node_id, int *order_unknown)
{
    if (order_unknown) *order_unknown = 0;
    sqlite3_stmt *q;
    int64_t vid = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.id, CASE WHEN v.id<>n.current_version_id THEN " BD_SQL_ORDER_UNKNOWN("v", "n") " ELSE 0 END"
                           " FROM nodes n JOIN versions v ON v.id=" BD_SQL_RESTORE_VERSION("n") " WHERE n.id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        vid = sqlite3_column_int64(q, 0);
        if (order_unknown) *order_unknown = sqlite3_column_int(q, 1);
    }
    sqlite3_finalize(q);
    return vid;
}

bd_status bd_list_retired_holding(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t node_id, bd_retired_fn fn,
                                  void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (!cat || !cat->db || !fn) return BD_ERR_INVALID;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';
    sqlite3_stmt *q;
    /* Of one file, from its versions: by drive it would read all a drive
     * holds, for each file of a list. */
    static const char one[] =
        "SELECT m.label, CASE WHEN m.retired_ms IS NULL THEN 'wiped' ELSE COALESCE(m.lost_why,'broken') END FROM media m"
        " WHERE m.id IN (SELECT c.media_id FROM versions v CROSS JOIN copies c ON c.version_id=v.id"
        "   WHERE v.node_id=?3 AND c.state='ok')"
        " AND EXISTS(SELECT 1 FROM temp.drive_now dn WHERE dn.media_id=m.id AND dn.gone)"
        " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
        " ORDER BY m.label COLLATE NOCASE";
    if (sqlite3_prepare_v2(cat->db, node_id ? one :
                           "SELECT m.label, CASE WHEN m.retired_ms IS NULL THEN 'wiped' ELSE COALESCE(m.lost_why,'broken') END FROM media m"
                           " WHERE EXISTS(SELECT 1 FROM temp.drive_now dn WHERE dn.media_id=m.id AND dn.gone)"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " AND EXISTS(SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                           "   WHERE c.media_id=m.id AND c.state='ok' AND n.is_dir=0"
                           "   AND (?1=0 OR n.source_id=?1)"
                           "   AND (?2='' OR n.rel_path=?2 OR (n.rel_path>=?2||'/' AND n.rel_path<?2||'0')))"
                           " ORDER BY m.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK) {
        free(prefix);
        return bd_fail_db(cat, "list the drives marked lost or broken");
    }
    if (node_id) sqlite3_bind_int64(q, 3, node_id);
    else {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
    }
    while (bd_row(cat, q))
        if (fn(ctx, (const char *)sqlite3_column_text(q, 0), (const char *)sqlite3_column_text(q, 1))) break;
    sqlite3_finalize(q);
    free(prefix);
    return bd_rows_ok(cat, reads, BD_OK);
}

int bd_drives_wiped(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM temp.drive_now dn JOIN media m ON m.id=dn.media_id WHERE dn.gone AND m.retired_ms IS NULL",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return n;
}

bd_status bd_list_copies(bd_catalog *cat, int64_t node_id, bd_copy_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.version_no, v.id=n.current_version_id, v.hash, v.size, v.mtime_ns, v.first_seen_ms,"
                           " COALESCE(c.media_id,0), m.label, c.path_on_media, c.state, k.media_id IS NOT NULL,"
                           " MAX(COALESCE(c.last_full_check_ms,0), COALESCE(c.last_quick_check_ms,0)), COALESCE(c.encrypted<>0 OR m.encrypted<>0,0),"
                           " COALESCE(m.location,''), v.id, m.retired_ms IS NOT NULL, c.last_full_check_ms IS NOT NULL,"
                           " " BD_SQL_TEST_FAILED("c.media_id") ","
                           " EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=c.media_id AND sd.source_id=n.source_id),"
                           " COALESCE((SELECT uc.why FROM temp.uncounted uc WHERE uc.media_id=c.media_id),0),"
                           " v.id=n.current_version_id AND " BD_SQL_NOT_CURRENT("n")
                           " FROM versions v JOIN nodes n ON n.id=v.node_id"
                           " LEFT JOIN copies c ON c.version_id=v.id LEFT JOIN media m ON m.id=c.media_id"
                           " LEFT JOIN temp.connected k ON k.media_id=c.media_id"
                           " WHERE v.node_id=? ORDER BY v.version_no DESC, m.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list copies");
    sqlite3_bind_int64(q, 1, node_id);
    while (bd_row(cat, q)) {
        bd_copy_info info;
        info.version_no = sqlite3_column_int(q, 0);
        info.is_current = sqlite3_column_int(q, 1);
        info.hash = (const char *)sqlite3_column_text(q, 2);
        info.size = sqlite3_column_int64(q, 3);
        info.mtime_ns = sqlite3_column_int64(q, 4);
        info.first_seen_ms = sqlite3_column_int64(q, 5);
        info.media_id = sqlite3_column_int64(q, 6);
        info.media_label = (const char *)sqlite3_column_text(q, 7);
        info.path_on_media = (const char *)sqlite3_column_text(q, 8);
        info.copy_state = (const char *)sqlite3_column_text(q, 9);
        info.connected = sqlite3_column_int(q, 10);
        info.last_check_ms = sqlite3_column_int64(q, 11);
        info.encrypted = sqlite3_column_int(q, 12);
        info.media_location = info.media_id ? (const char *)sqlite3_column_text(q, 13) : "";
        info.version_id = sqlite3_column_int64(q, 14);
        info.media_lost = info.media_id ? sqlite3_column_int(q, 15) : 0;
        info.read_back = info.media_id ? sqlite3_column_int(q, 16) : 0;
        info.test_failed = info.media_id ? sqlite3_column_int(q, 17) : 0;
        info.same_disk = info.media_id ? sqlite3_column_int(q, 18) : 0;
        info.uncounted = info.media_id ? sqlite3_column_int(q, 19) : 0;
        info.changed_unread = sqlite3_column_int(q, 20);
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

static void col_text(sqlite3_stmt *q, int col, char *out, size_t cap)
{
    const unsigned char *t = sqlite3_column_text(q, col);
    snprintf(out, cap, "%s", t ? (const char *)t : "");
}

static int64_t col_num(sqlite3_stmt *q, int col)
{
    return sqlite3_column_type(q, col) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, col);
}

/* SQL: o is another drive, not marked lost or broken, on the same physical
 * disk as the drive m (two partitions of one disk). Extra places are left
 * out: their copies never count, so sharing a disk with one takes nothing
 * from a drive (full pass 0.23.0, U64). So is a drive found wiped: nothing
 * of it is on that disk any more, which may be the other, set up new. */
#define NONE_WIPED "NOT EXISTS(SELECT 1 FROM media_suspect ws WHERE ws.media_id IN (o.id, m.id) AND ws.why=4)"
#define SAME_DISK_OTHER                                                                                          \
    "o.id<>m.id AND o.kind='drive' AND o.retired_ms IS NULL AND m.kind='drive'"                                  \
    " AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED                                                       \
    " AND " BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id")

/* SQL: o is a drive marked lost or broken on the same physical disk as
 * the drive m, which is not: if that disk went, so did m, whose copies
 * still count until it is marked too (critique 0.25.0, W2). */
#define SAME_DISK_LOST                                                                                           \
    "o.id<>m.id AND o.kind='drive' AND o.retired_ms IS NOT NULL AND m.kind='drive' AND m.retired_ms IS NULL"     \
    " AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED                                                       \
    " AND " BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id")

/* SQL: o may be on the same physical disk as the drive m, not plugged in
 * since a BRODALF that did not read partition table IDs yet (disk_id NULL,
 * not ""): neither disk says a serial number, and nothing of what they do
 * say tells them apart. Told once m is plugged in (fix check 0.26.0, 4).
 * An o whose disk has no partition table holds no second partition. */
#define MAYBE_SAME_DISK                                                                                          \
    "o.id<>m.id AND o.kind='drive' AND o.retired_ms IS NULL AND m.kind='drive' AND m.retired_ms IS NULL"         \
    " AND o.secondary=0 AND m.secondary=0 AND k.media_id IS NULL AND h.media_id IS NOT NULL AND h.disk_id IS NULL" \
    " AND " BD_SQL_HW_KEY("h") " IS NULL AND " BD_SQL_DISK("o.id") "<>" BD_SQL_DISK("m.id")                       \
    " AND EXISTS(SELECT 1 FROM copies mc WHERE mc.media_id=m.id AND mc.state='ok')"                              \
    " AND EXISTS(SELECT 1 FROM media_hardware oh WHERE oh.media_id=o.id AND " BD_SQL_HW_KEY("oh") " IS NULL"      \
    "  AND COALESCE(oh.disk_id,'?')<>'' AND lower(trim(COALESCE(oh.model,'')))=lower(trim(COALESCE(h.model,'')))" \
    "  AND (COALESCE(oh.disk_bytes,0)<=0 OR COALESCE(h.disk_bytes,0)<=0 OR oh.disk_bytes=h.disk_bytes))"

/* Every drive's row, or one drive's (?1 its id, 0 for all). The totals over
 * a drive's copies are not in it: drive_totals reads them. */
/* SQL: o is another drive of yours where the drive m, found wiped (ws), was
 * last seen, there since: m cannot be set up again there while o is. */
#define WIPED_PLACE_TAKEN                                                                                        \
    "ws.media_id=m.id AND ws.why=4 AND o.last_root=m.last_root AND o.id<>m.id AND o.kind='drive' AND o.secondary=0" \
    " AND o.retired_ms IS NULL AND COALESCE(o.last_seen_ms,0)>=COALESCE(m.last_seen_ms,0)"                         \
    " AND NOT EXISTS(SELECT 1 FROM media_suspect os WHERE os.media_id=o.id AND os.why=4)"                         \
    " ORDER BY o.last_seen_ms DESC, o.id LIMIT 1"
/* SQL: ... and it is on m's own disk: the wiped disk set up as a new drive.
 * Where a disk tells nothing, by when it was set up. */
#define WIPED_DISK_TAKEN                                                                                         \
    "(" BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id") " OR ((" BD_SQL_DISK("o.id") " LIKE 'm:%' OR "                \
    BD_SQL_DISK("m.id") " LIKE 'm:%') AND o.added_ms>=ws.found_ms))"

#define MEDIA_SQL                                                                                              \
    "SELECT m.id, m.label, m.kind, COALESCE(k.root, m.last_root), k.media_id IS NOT NULL,"                       \
    " COALESCE(m.total_bytes,0), COALESCE(m.free_bytes,0), COALESCE(m.last_seen_ms,0),"                          \
    " 0, m.encrypted, COALESCE(m.location,''), m.added_ms,"                                              \
    " h.read_ms, h.vendor, h.model, h.serial, h.firmware, h.bus, h.disk_bytes, h.volume_name, h.volume_serial,"  \
    " h.filesystem, h.smart, h.health, h.temperature_c, h.power_on_hours, h.power_cycles, h.reallocated,"        \
    " h.pending, h.uncorrectable, h.percent_used, h.note,"                                                       \
    " NULL,"                                                                                         \
    " (SELECT MAX(l.at_ms) FROM space_log l WHERE l.media_id=m.id),"                                              \
    " m.retired_ms, COALESCE(m.lost_why,''),"                                                                     \
    " 0,"                                                                                           \
    " m.secondary, COALESCE(m.limit_bytes,0), m.hide_names,"                                                      \
    " NULL,"                                                                                        \
    " COALESCE((SELECT u.why FROM temp.uncounted u WHERE u.media_id=m.id),"                                       \
    "  (SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=m.id LIMIT 1),0),"                                       \
    " (SELECT o.label FROM media o WHERE " SAME_DISK_OTHER " ORDER BY o.id LIMIT 1),"                              \
    " (SELECT CASE WHEN t.seed IS NOT NULL AND COALESCE(t.written_bytes,0)>0 THEN 'written' ELSE t.result END"    \
    "   FROM media_test t"                                                                                         \
    "   WHERE t.media_id=m.id),"                                                                                 \
    " 0, NULL,"                                                                              \
    " (SELECT o.id FROM media o WHERE " SAME_DISK_OTHER " ORDER BY o.id LIMIT 1),"                                \
    " " BD_SQL_DISK("m.id") " LIKE 'v:%',"                                                                       \
    " (SELECT group_concat(name, ', ') FROM (SELECT s.name AS name FROM temp.same_disk sd JOIN sources s"           \
    "   ON s.id=sd.source_id WHERE sd.media_id=m.id ORDER BY s.name COLLATE NOCASE)),"                             \
    " NOT EXISTS(SELECT 1 FROM sources s WHERE s.active<>0 AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd"         \
    "   WHERE sd.media_id=m.id AND sd.source_id=s.id)),"                                                           \
    " h.disk_id,"                                                                                                 \
    " (SELECT o.label FROM media o WHERE " SAME_DISK_LOST " ORDER BY o.id LIMIT 1),"                                \
    " (SELECT o.label FROM media o WHERE " MAYBE_SAME_DISK " ORDER BY o.id LIMIT 1),"                               \
    " EXISTS(SELECT 1 FROM temp.maybe_wiped w WHERE w.media_id=m.id), 0,"                                         \
    " EXISTS(SELECT 1 FROM media_suspect ws WHERE ws.media_id=m.id AND ws.why=4),"                                 \
    " (SELECT o.label FROM media o JOIN media_suspect ws WHERE " WIPED_PLACE_TAKEN "),"                              \
    " (SELECT " WIPED_DISK_TAKEN " FROM media o JOIN media_suspect ws WHERE " WIPED_PLACE_TAKEN ")"                  \
    " FROM media m LEFT JOIN temp.connected k ON k.media_id=m.id LEFT JOIN media_hardware h ON h.media_id=m.id"

/* A drive's totals over its copies. */
typedef struct { int64_t media_id, copies, damaged, bytes, unread, oldest_check, oldest_unread, oldest_read; } drive_total;

static int64_t earlier(int64_t a, int64_t b)
{
    return a < 0 || b < a ? b : a;
}

/* The totals of every drive, or of one (media_id), in one pass over the
 * copies: seven sums for each drive, each of its own, read all of them 21
 * times with three drives (200,000 files took status and sets seconds). NULL
 * with *n 0 when there are none; *failed 1 when they could not be read. */
static drive_total *drive_totals(bd_catalog *cat, int64_t media_id, int *n, int *failed)
{
    drive_total *t = NULL;
    int cap = 0, at = 0, rc;
    *n = 0;
    *failed = 1;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           media_id ? "SELECT c.media_id, c.state, c.last_full_check_ms, c.written_ms, v.size FROM copies c"
                                      " CROSS JOIN versions v ON v.id=c.version_id WHERE c.media_id=?1 AND c.state<>'missing'"
                                    : "SELECT c.media_id, c.state, c.last_full_check_ms, c.written_ms, v.size FROM copies c"
                                      " CROSS JOIN versions v ON v.id=c.version_id WHERE c.state<>'missing'",
                           -1, &q, NULL) != SQLITE_OK)
        return NULL;
    if (media_id) sqlite3_bind_int64(q, 1, media_id);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t id = sqlite3_column_int64(q, 0);
        if (at >= *n || t[at].media_id != id)
            for (at = 0; at < *n && t[at].media_id != id;) at++;
        if (at == *n) {
            if (*n == cap) {
                drive_total *more = realloc(t, sizeof(*t) * (size_t)(cap = cap ? cap * 2 : 16));
                if (!more) break;
                t = more;
            }
            memset(&t[at], 0, sizeof(t[at]));
            t[at].media_id = id;
            t[at].oldest_check = t[at].oldest_unread = t[at].oldest_read = -1;
            (*n)++;
        }
        drive_total *d = &t[at];
        d->copies++;
        if (strcmp((const char *)sqlite3_column_text(q, 1), "ok") != 0) {
            d->damaged++;
            continue;
        }
        int64_t read = sqlite3_column_type(q, 2) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 2), written = sqlite3_column_int64(q, 3);
        d->bytes += sqlite3_column_int64(q, 4);
        d->oldest_check = earlier(d->oldest_check, read >= 0 ? read : written);
        if (read >= 0) d->oldest_read = earlier(d->oldest_read, read);
        else {
            d->oldest_unread = earlier(d->oldest_unread, written);
            d->unread++;
        }
    }
    sqlite3_finalize(q);
    *failed = rc != SQLITE_DONE;
    return t;
}

static bd_status list_media(bd_catalog *cat, int64_t media_id, int totals, bd_media_fn fn, void *ctx, int *found)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    int nt = 0, failed = 0;
    drive_total *tot = totals ? drive_totals(cat, media_id, &nt, &failed) : NULL;
    if (failed || sqlite3_prepare_v2(cat->db, MEDIA_SQL " WHERE ?1=0 OR m.id=?1 ORDER BY m.label COLLATE NOCASE", -1, &q, NULL) !=
                      SQLITE_OK) {
        free(tot);
        return bd_fail_db(cat, "list drives");
    }
    sqlite3_bind_int64(q, 1, media_id);
    int check_days = bd_option_get(cat, "check_days");
    /* A copy never read back since it was written is due sooner: whatever
     * went wrong in the writing shows up while the file is still on the PC. */
    int unread_days = check_days < BD_UNREAD_CHECK_DAYS ? check_days : BD_UNREAD_CHECK_DAYS;
    int64_t reserve = bd_reserve_bytes(cat);
    int64_t now = bd_now_ms();
    while (bd_row(cat, q)) {
        bd_media_info info;
        info.media_id = sqlite3_column_int64(q, 0);
        static const drive_total none = {0, 0, 0, 0, 0, -1, -1, -1};
        const drive_total *t = &none;
        for (int i = 0; i < nt; i++)
            if (tot[i].media_id == info.media_id) t = &tot[i];
        info.label = (const char *)sqlite3_column_text(q, 1);
        info.kind = (const char *)sqlite3_column_text(q, 2);
        info.last_root = (const char *)sqlite3_column_text(q, 3);
        info.connected = sqlite3_column_int(q, 4);
        info.total_bytes = sqlite3_column_int64(q, 5);
        info.free_bytes = sqlite3_column_int64(q, 6);
        info.last_seen_ms = sqlite3_column_int64(q, 7);
        info.copies = t->copies;
        info.copies_damaged = t->damaged;
        info.encrypted = sqlite3_column_int(q, 9);
        info.location = (const char *)sqlite3_column_text(q, 10);
        info.added_ms = sqlite3_column_int64(q, 11);
        info.oldest_check_ms = t->oldest_check;
        info.space_ms = col_num(q, 33);
        if (info.space_ms < 0) info.space_ms = 0;
        if (info.oldest_check_ms < 0) info.oldest_check_ms = 0;
        info.lost_ms = sqlite3_column_type(q, 34) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 34);
        info.lost_why = info.lost_ms ? (const char *)sqlite3_column_text(q, 35) : "";
        if (info.lost_ms && !info.lost_why[0]) info.lost_why = "lost";
        info.bytes_held = t->bytes;
        info.reserve_bytes = reserve;
        info.secondary = sqlite3_column_int(q, 37);
        info.limit_bytes = sqlite3_column_int64(q, 38);
        info.hide_names = sqlite3_column_int(q, 39);
        info.uncounted = sqlite3_column_int(q, 41);
        info.same_disk_as = sqlite3_column_type(q, 42) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 42);
        info.same_disk_id = sqlite3_column_type(q, 46) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 46);
        info.same_disk_volume_only = info.same_disk_id && sqlite3_column_int(q, 47);
        info.same_disk_lost_as = sqlite3_column_type(q, 51) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 51);
        info.maybe_same_disk_as = sqlite3_column_type(q, 52) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 52);
        info.maybe_wiped = sqlite3_column_int(q, 53);
        info.wiped = sqlite3_column_int(q, 55);
        info.wiped_place_of = sqlite3_column_type(q, 56) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 56);
        info.wiped_set_up_new = sqlite3_column_int(q, 57);
        /* A RAM disk keeps nothing past a restart (critique 0.23.0, U06):
         * told while its folder is there. */
        info.ram_disk = bd_on_ram_disk(info.last_root) == 1;
        info.same_disk_roots = sqlite3_column_type(q, 48) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 48);
        info.same_disk_all_roots = info.same_disk_roots[0] && sqlite3_column_int(q, 49);
        const char *test = (const char *)sqlite3_column_text(q, 43);
        info.drive_test = !test ? BD_DRIVE_TEST_NONE
                          : !strcmp(test, "written") ? BD_DRIVE_TEST_WAITING
                          : !strcmp(test, "passed")  ? BD_DRIVE_TEST_PASSED
                          : !strcmp(test, "failed")  ? BD_DRIVE_TEST_FAILED
                                                     : BD_DRIVE_TEST_NONE;
        info.copies_unread = t->unread;
        info.oldest_read_back_ms = t->oldest_read;
        if (info.oldest_read_back_ms < 0) info.oldest_read_back_ms = 0;
        int64_t oldest_unread = t->oldest_unread;
        info.oldest_unread_ms = oldest_unread > 0 ? oldest_unread : 0;
        info.check_due = totals && check_days > 0 &&
                         ((info.oldest_check_ms > 0 && now - info.oldest_check_ms >= (int64_t)check_days * 24 * 3600 * 1000) ||
                          (oldest_unread > 0 && now - oldest_unread >= (int64_t)unread_days * 24 * 3600 * 1000));
        bd_drive_hw hw;
        info.hw = NULL;
        info.hw_read_ms = 0;
        if (sqlite3_column_type(q, 12) != SQLITE_NULL) {
            memset(&hw, 0, sizeof(hw));
            info.hw_read_ms = sqlite3_column_int64(q, 12);
            col_text(q, 13, hw.vendor, sizeof(hw.vendor));
            col_text(q, 14, hw.model, sizeof(hw.model));
            col_text(q, 15, hw.serial, sizeof(hw.serial));
            col_text(q, 16, hw.firmware, sizeof(hw.firmware));
            col_text(q, 17, hw.bus, sizeof(hw.bus));
            hw.disk_bytes = col_num(q, 18);
            col_text(q, 19, hw.volume_name, sizeof(hw.volume_name));
            col_text(q, 20, hw.volume_serial, sizeof(hw.volume_serial));
            col_text(q, 21, hw.filesystem, sizeof(hw.filesystem));
            hw.smart = sqlite3_column_int(q, 22);
            col_text(q, 23, hw.health, sizeof(hw.health));
            hw.temperature_c = (int)col_num(q, 24);
            hw.power_on_hours = col_num(q, 25);
            hw.power_cycles = col_num(q, 26);
            hw.reallocated_sectors = col_num(q, 27);
            hw.pending_sectors = col_num(q, 28);
            hw.uncorrectable_sectors = col_num(q, 29);
            hw.percent_used = (int)col_num(q, 30);
            col_text(q, 31, hw.note, sizeof(hw.note));
            col_text(q, 50, hw.disk_id, sizeof(hw.disk_id));
            info.hw = &hw;
        }
        {
            /* A serial number tells the disk when it has 4 characters or
             * more and not only zeros (BD_SQL_HW_KEY). */
            const char *sn = info.hw ? hw.serial : "";
            size_t len = strlen(sn), zeros = strspn(sn, "0 ");
            info.disk_untold = !info.secondary && strcmp(info.kind, "drive") == 0 && (!info.hw || !hw.disk_id[0]) &&
                               (len < 4 || zeros == len);
        }
        if (found) *found = 1;
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    free(tot);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_list_media(bd_catalog *cat, bd_media_fn fn, void *ctx)
{
    return list_media(cat, 0, 1, fn, ctx, NULL);
}

bd_status bd_list_media_light(bd_catalog *cat, bd_media_fn fn, void *ctx)
{
    return list_media(cat, 0, 0, fn, ctx, NULL);
}

bd_status bd_media_get(bd_catalog *cat, int64_t media_id, int totals, bd_media_fn fn, void *ctx)
{
    int found = 0;
    if (media_id <= 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    bd_status s = list_media(cat, media_id, totals, fn, ctx, &found);
    if (s == BD_OK && !found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    return s;
}

/* As bd_restore_room reads it (free_at in backup.c). */
int64_t bd_free_space_at(const char *path)
{
    if (bd_test_free_bytes >= 0) return bd_test_free_bytes;
    char *p = path ? bd_strdup(path) : NULL;
    int64_t total = 0, freeb = -1;
    for (int tries = 0; p && *p && tries < 256; tries++) {
        if (bd_disk_space(p, &total, &freeb) == 0) break;
        freeb = -1;
        size_t n = strlen(p);
        while (n > 1 && (p[n - 1] == '/' || p[n - 1] == '\\') && !(n == 3 && p[1] == ':')) p[--n] = '\0';
        char *x = strrchr(p, '/'), *y = strrchr(p, '\\');
        char *cut = !x ? y : !y ? x : x > y ? x : y;
        if (!cut || cut[1] == '\0') break; /* the top, and it cannot be read */
        if (cut == p || (cut == p + 2 && p[1] == ':')) cut[1] = '\0'; /* keep "/" or "C:\\" */
        else *cut = '\0';
    }
    free(p);
    return freeb;
}

/* Here rather than in catalog.c: only the window asks for it. */
int64_t bd_catalog_changes(bd_catalog *cat)
{
    return cat ? cat->changes : 0;
}

bd_status bd_count_sources(bd_catalog *cat, int64_t *count)
{
    sqlite3_stmt *q;
    *count = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM sources", -1, &q, NULL) != SQLITE_OK) return bd_fail_db(cat, "count sources");
    if (sqlite3_step(q) == SQLITE_ROW) *count = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return BD_OK;
}

/* ---- Search ------------------------------------------------------------- */

/* "Label (kept in)" for a medium m. */
#define WHERE_TEXT "m.label || CASE WHEN trim(COALESCE(m.location,''))<>'' THEN ' ('||trim(m.location)||')' ELSE '' END"

#define MAX_WORDS 8

/* One code point's upper case, for the letters of the European scripts
 * (Latin, Greek, Cyrillic, Armenian); others are left as they are. The
 * same mapping as Windows' own for these, which bd_path_key uses. */
static uint32_t upper_cp(uint32_t c)
{
    if (c < 0x80) return c >= 'a' && c <= 'z' ? c - 32 : c;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c == 0x131) return 'I';
    if ((c >= 0x100 && c <= 0x12F) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177) ||
        (c >= 0x1DE && c <= 0x1EF) || (c >= 0x1F8 && c <= 0x21F) || (c >= 0x222 && c <= 0x233) ||
        (c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0 && c <= 0x52F) ||
        (c >= 0x1E00 && c <= 0x1E95) || (c >= 0x1EA0 && c <= 0x1EFF))
        return c & ~1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E) || (c >= 0x1CD && c <= 0x1DC) ||
        (c >= 0x4C1 && c <= 0x4CE))
        return c & 1u ? c : c - 1;
    if (c >= 0x3B1 && c <= 0x3CB && c != 0x3C2) return c - 32;
    if (c == 0x3C2) return 0x3A3;
    if (c == 0x3AC) return 0x386;
    if (c >= 0x3AD && c <= 0x3AF) return c - 37;
    if (c == 0x3CC) return 0x38C;
    if (c == 0x3CD || c == 0x3CE) return c - 63;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if (c == 0x4CF) return 0x4C0;
    if (c >= 0x561 && c <= 0x586) return c - 48;
    if (c >= 0xFF41 && c <= 0xFF5A) return c - 32;
    return c;
}

/* The code point at *p (UTF-8), moving *p past it; a byte that does not
 * start one is taken as itself. */
static uint32_t next_cp(const unsigned char **p)
{
    const unsigned char *s = *p;
    uint32_t c = s[0];
    int n = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (c >= 0xF8) n = 0;
    for (int i = 1; i <= n; i++)
        if ((s[i] & 0xC0) != 0x80) n = 0;
    if (n == 0) {
        *p = s + 1;
        return c;
    }
    c &= 0x3F >> n;
    for (int i = 1; i <= n; i++) c = (c << 6) | (s[i] & 0x3F);
    *p = s + n + 1;
    return c;
}

static size_t put_cp(char *out, uint32_t c)
{
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xC0 | (c >> 6)); out[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000) {
        out[0] = (char)(0xE0 | (c >> 12));
        out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (c >> 18));
    out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

char *bd_name_key(const char *s)
{
    char *d = bd_nfd(s);
    if (!d) return NULL;
    /* Upper case is at most one byte longer per code point (put_cp). */
    char *out = malloc(strlen(d) * 2 + 1);
    if (out) {
        size_t j = 0;
        const unsigned char *p = (const unsigned char *)d;
        while (*p) j += put_cp(out + j, upper_cp(next_cp(&p)));
        out[j] = '\0';
    }
    free(d);
    return out;
}

int bd_same_name_nocase(const char *a, const char *b)
{
    if (!a || !b) return 0;
    char *x = bd_name_key(a), *y = bd_name_key(b);
    int same = x && y && strcmp(x, y) == 0;
    free(x);
    free(y);
    return same;
}

/* What the Latin letters U+00C0 to U+017F are without their accents
 * (upper case; "" for one left as it is), so a search for "resume" finds
 * "Résumé" (UX review 0.19.0, 38). */
static const char *const g_unaccented[0x180 - 0xC0] = {
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
    "D", "N", "O", "O", "O", "O", "O", "", "O", "U", "U", "U", "U", "Y", "", "SS",
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
    "D", "N", "O", "O", "O", "O", "O", "", "O", "U", "U", "U", "U", "Y", "", "Y",
    "A", "A", "A", "A", "A", "A", "C", "C", "C", "C", "C", "C", "C", "C", "D", "D",
    "D", "D", "E", "E", "E", "E", "E", "E", "E", "E", "E", "E", "G", "G", "G", "G",
    "G", "G", "G", "G", "H", "H", "H", "H", "I", "I", "I", "I", "I", "I", "I", "I",
    "I", "I", "IJ", "IJ", "J", "J", "K", "K", "K", "L", "L", "L", "L", "L", "L", "L",
    "L", "L", "L", "N", "N", "N", "N", "N", "N", "N", "N", "N", "O", "O", "O", "O",
    "O", "O", "OE", "OE", "R", "R", "R", "R", "R", "R", "S", "S", "S", "S", "S", "S",
    "S", "S", "T", "T", "T", "T", "T", "T", "U", "U", "U", "U", "U", "U", "U", "U",
    "U", "U", "U", "U", "W", "W", "Y", "Y", "Y", "Z", "Z", "Z", "Z", "Z", "Z", "S",
};

/* Folded text without accents, in place: a letter with an accent as the
 * letter, and combining accents (U+0300 to U+036F, as in names written
 * decomposed) left out. Never longer than it was. */
static void strip_accents(char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    char *out = s;
    while (*p) {
        if (*p < 0x80) { *out++ = (char)*p++; continue; }
        const unsigned char *start = p;
        uint32_t c = next_cp(&p);
        if (c >= 0x300 && c <= 0x36F) continue;
        const char *plain = c >= 0xC0 && c < 0x180 ? g_unaccented[c - 0xC0] : "";
        if (plain[0] && strlen(plain) <= (size_t)(p - start)) {
            for (const char *q = plain; *q; q++) *out++ = *q;
        } else {
            while (start < p) *out++ = (char)*start++;
        }
    }
    *out = '\0';
}

/* s with letter case folded (to upper case), accents left out
 * (strip_accents) and '\' as '/', into buf when it fits (else malloc'd:
 * *heap set). On Windows a name with letters past ASCII is folded by
 * Windows itself, as paths are (bd_path_key). */
static char *fold_text(const char *s, char *buf, size_t cap, int *heap)
{
    *heap = 0;
    size_t len = strlen(s);
    int ascii = 1;
    for (size_t i = 0; i < len && ascii; i++) ascii = (unsigned char)s[i] < 0x80;
    char *out = NULL;
#ifdef _WIN32
    if (!ascii) {
        out = bd_fold_case(s);
        if (out) {
            *heap = 1;
            for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
            strip_accents(out);
            return out;
        }
    }
#endif
    /* Upper case is at most one byte longer per code point here (U+0131
     * to 'I' is shorter, U+00FF to U+0178 the same). */
    size_t need = len * 2 + 1;
    out = need <= cap ? buf : malloc(need);
    if (!out) return NULL;
    if (out != buf) *heap = 1;
    size_t j = 0;
    if (ascii) {
        for (size_t i = 0; i < len; i++) {
            char c = s[i];
            out[j++] = c == '\\' ? '/' : c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        }
    } else {
        const unsigned char *p = (const unsigned char *)s;
        while (*p) {
            uint32_t c = next_cp(&p);
            j += put_cp(out + j, c == '\\' ? '/' : upper_cp(c));
        }
    }
    out[j] = '\0';
    if (!ascii) strip_accents(out);
    return out;
}

/* Does the folded text t match the folded pattern g, where '*' is any
 * run of characters and '?' one character (not one byte)? */
static int glob_match(const char *g, const char *t)
{
    const char *star = NULL, *resume = NULL;
    while (*t) {
        if (*g == '*') {
            star = ++g;
            resume = t;
        } else if (*g == '?' || (*g && *g == *t)) {
            if (*g == '?') {
                const unsigned char *u = (const unsigned char *)t;
                next_cp(&u);
                t = (const char *)u;
            } else {
                t++;
            }
            g++;
        } else if (star) {
            g = star;
            const unsigned char *u = (const unsigned char *)resume;
            next_cp(&u);
            resume = (const char *)u;
            t = resume;
        } else {
            return 0;
        }
    }
    while (*g == '*') g++;
    return *g == '\0';
}

/* The words searched for, folded; parsed once per search (auxdata). */
typedef struct {
    int n;
    char *word[MAX_WORDS];
    int wild[MAX_WORDS]; /* has '*' or '?' */
    int path[MAX_WORDS]; /* a wildcard word with '/': matched against the end of the path */
} search_words;

static void words_free(void *p)
{
    search_words *w = p;
    if (!w) return;
    for (int i = 0; i < w->n; i++) free(w->word[i]);
    free(w);
}

static search_words *words_parse(const char *text)
{
    search_words *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    for (const char *p = text ? text : ""; *p && w->n < MAX_WORDS;) {
        while (*p == ' ' || *p == '\t') p++;
        const char *start = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (p == start) continue;
        char word[256];
        size_t n = (size_t)(p - start) < sizeof(word) - 1 ? (size_t)(p - start) : sizeof(word) - 1;
        memcpy(word, start, n);
        word[n] = '\0';
        int heap = 0;
        char fb[512];
        char *f = fold_text(word, fb, sizeof(fb), &heap);
        char *keep = f ? bd_strdup(f) : NULL;
        if (heap) free(f);
        if (!keep) { words_free(w); return NULL; }
        int i = w->n++;
        w->word[i] = keep;
        w->wild[i] = strchr(keep, '*') || strchr(keep, '?');
        w->path[i] = w->wild[i] && strchr(keep, '/');
        /* "Taxes/report*.pdf" matches the end of a path, after a '/'. */
        if (w->path[i] && keep[0] == '/') memmove(keep, keep + 1, strlen(keep));
    }
    return w;
}

/* bd_match(rel_path, name, text): 0 when a word of text is not found, 1
 * when every word is in the path, 2 when every word is in the name. A word
 * with '*' or '?' matches the whole name (or, with a '/', the end of the
 * path); any other word is found anywhere in it. Letter case is folded as
 * fold_text does. */
static void match_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    (void)argc;
    search_words *w = sqlite3_get_auxdata(ctx, 2);
    if (!w) {
        w = words_parse((const char *)sqlite3_value_text(argv[2]));
        if (!w) { sqlite3_result_error_nomem(ctx); return; }
        sqlite3_set_auxdata(ctx, 2, w, words_free);
        w = sqlite3_get_auxdata(ctx, 2);
        if (!w) { sqlite3_result_int(ctx, 0); return; } /* SQLite let go of it: no words */
    }
    const char *rel = (const char *)sqlite3_value_text(argv[0]);
    const char *name = (const char *)sqlite3_value_text(argv[1]);
    /* No name: the last of the path's (a moved file's old place, U183). */
    if (rel && !name) name = strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel;
    if (!rel || !name || w->n == 0) { sqlite3_result_int(ctx, 0); return; }
    char pb[1024], nb[512];
    int ph = 0, nh = 0;
    char *fp = fold_text(rel, pb, sizeof(pb), &ph);
    char *fname = fold_text(name, nb, sizeof(nb), &nh);
    int in_path = fp && fname, in_name = in_path;
    for (int i = 0; in_path && i < w->n; i++) {
        const char *g = w->word[i];
        int p, n;
        if (!w->wild[i]) {
            p = strstr(fp, g) != NULL;
            n = p && strstr(fname, g) != NULL;
        } else if (!w->path[i]) {
            n = p = glob_match(g, fname);
        } else {
            n = 0;
            p = glob_match(g, fp);
            for (const char *s = fp; !p && (s = strchr(s, '/')) != NULL;) p = glob_match(g, ++s);
        }
        in_path = p;
        in_name = in_name && n;
    }
    if (ph) free(fp);
    if (nh) free(fname);
    sqlite3_result_int(ctx, !in_path ? 0 : in_name ? 2 : 1);
}

/* Made once on each database connection; SQLite keeps the mark. */
static int match_ready(bd_catalog *cat)
{
    static const char mark[] = "bd_match";
    if (sqlite3_get_clientdata(cat->db, mark)) return 1;
    if (sqlite3_create_function_v2(cat->db, "bd_match", 3, SQLITE_UTF8 | SQLITE_DETERMINISTIC, NULL, match_fn, NULL, NULL,
                                   NULL) != SQLITE_OK)
        return 0;
    sqlite3_set_clientdata(cat->db, mark, (void *)mark, NULL);
    return 1;
}

bd_status bd_search(bd_catalog *cat, const char *text, int limit, bd_search_fn fn, void *ctx)
{
    int any = 0;
    for (const char *p = text ? text : ""; *p && !any; p++) any = *p != ' ' && *p != '\t';
    if (!any) return BD_OK;
    if (limit <= 0) limit = 500;

    /* The whole search runs as one step of the database: a job on another
     * thread (a scan) waits for it between its own steps, so it sees the
     * database as it stands and a save cannot start halfway. */
    sqlite3_mutex *mx = sqlite3_db_mutex(cat->db);
    if (mx) sqlite3_mutex_enter(mx);
    sqlite3_stmt *q = NULL, *dir = NULL, *older = NULL;
    bd_status st = BD_OK;
    if (!match_ready(cat)) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    /* The drives named are those of the version a restore brings back. */
    if (sqlite3_prepare_v2(
            cat->db,
            "SELECT n.id, n.source_id, s.name, n.rel_path, n.name, n.is_dir, n.size, n.deleted,"
            " " CUR_AVAILABLE ", " RESTORE_AVAILABLE ", " BAD_CONNECTED ", " ANY_COPY ","
            " (SELECT group_concat(w, '; ') FROM (SELECT DISTINCT " WHERE_TEXT " AS w FROM copies c JOIN media m ON m.id=c.media_id"
            "   WHERE c.version_id=" BD_SQL_RESTORE_VERSION("n") " AND c.state='ok' AND " NAMED_DRIVE " ORDER BY 1)),"
            /* Any name it had before, not only the last (node_names, U183);
             * a file with one has moved_from. */
            " MAX(bd_match(n.rel_path, n.name, ?1),"
            "  CASE WHEN n.moved_from IS NULL THEN 0 ELSE COALESCE((SELECT MAX(bd_match(substr(k.path, instr(k.path,'/')+1), NULL, ?1))"
            "   FROM node_names k WHERE k.node_id=n.id), 0) END)"
            " AS mt, n.mtime_ns, CASE WHEN n.moved_from IS NOT NULL AND bd_match(n.rel_path, n.name, ?1)=0 THEN"
            "  (SELECT k.path||char(10)||COALESCE(k.moved_ms,0) FROM node_names k WHERE k.node_id=n.id"
            "   AND bd_match(substr(k.path, instr(k.path,'/')+1), NULL, ?1)>0 ORDER BY k.rowid DESC LIMIT 1) END, " PLACE_ONLY ","
            " COALESCE(n.moved_ms,0), n.deleted<>0 AND n.is_dir=0 AND n.left_out<>0"
            " FROM nodes n JOIN sources s ON s.id=n.source_id WHERE mt>0"
            " ORDER BY mt DESC, n.deleted, n.is_dir DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE LIMIT ?2",
            -1, &q, NULL) != SQLITE_OK) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(" CUR_AVAILABLE "),0), COALESCE(SUM(" ANY_COPY "),0),"
                           " (SELECT group_concat(w, '; ') FROM (SELECT DISTINCT " WHERE_TEXT " AS w"
                           "   FROM nodes n JOIN copies c ON c.version_id=" BD_SQL_RESTORE_VERSION("n")
                           "   JOIN media m ON m.id=c.media_id"
                           "   WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0 AND c.state='ok' AND " NAMED_DRIVE
                           "   AND n.rel_path>?2||'/' AND n.rel_path<?2||'0' ORDER BY 1)),"
                           " COALESCE(SUM(" OLDER_ONLY "),0), COALESCE(SUM(" PLACE_ONLY "),0), " UNLISTED
                           " FROM nodes n WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0"
                           " AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'",
                           -1, &dir, NULL) != SQLITE_OK) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    /* An older version on a drive plugged in, when the one a restore gives
     * is not (U73): the drive "older version available" speaks of. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT group_concat(w, '; ') FROM (SELECT DISTINCT " WHERE_TEXT " AS w FROM nodes n"
                           " JOIN versions v ON v.node_id=n.id JOIN copies c ON c.version_id=v.id"
                           " JOIN media m ON m.id=c.media_id JOIN temp.connected k ON k.media_id=m.id"
                           " WHERE n.id=?1 AND c.state='ok' AND v.id<>" BD_SQL_RESTORE_VERSION("n") " ORDER BY 1)",
                           -1, &older, NULL) != SQLITE_OK) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    sqlite3_bind_text(q, 1, text, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 2, limit);
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        bd_search_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.name = (const char *)sqlite3_column_text(q, 4);
        info.is_dir = sqlite3_column_int(q, 5);
        info.mtime_ns = sqlite3_column_int64(q, 14);
        /* "<earlier name>\n<when it left it>" */
        char *was = sqlite3_column_text(q, 15) ? bd_strdup((const char *)sqlite3_column_text(q, 15)) : NULL;
        char *nl = was ? strrchr(was, '\n') : NULL;
        if (nl) {
            *nl = '\0';
            info.moved_from = was;
            info.moved_ms = strtoll(nl + 1, NULL, 10);
        }
        int deleted = sqlite3_column_int(q, 7);
        info.left_out = sqlite3_column_int(q, 18);
        char *where = NULL, *older_where = NULL;
        if (!info.is_dir) {
            info.size = sqlite3_column_int64(q, 6);
            info.state = file_state(deleted, sqlite3_column_int(q, 8), sqlite3_column_int(q, 9),
                                    sqlite3_column_int(q, 10), sqlite3_column_int(q, 11), sqlite3_column_int(q, 16));
            where = bd_strdup(sqlite3_column_text(q, 12) ? (const char *)sqlite3_column_text(q, 12) : "");
            if (info.state == BD_STATE_OFFLINE) {
                sqlite3_reset(older);
                sqlite3_bind_int64(older, 1, info.node_id);
                if (sqlite3_step(older) == SQLITE_ROW && sqlite3_column_text(older, 0))
                    older_where = bd_strdup((const char *)sqlite3_column_text(older, 0));
            }
        } else {
            sqlite3_reset(dir);
            sqlite3_bind_int64(dir, 1, info.source_id);
            sqlite3_bind_text(dir, 2, info.rel_path, -1, SQLITE_TRANSIENT);
            info.state = BD_STATE_NO_COPY;
            if (sqlite3_step(dir) == SQLITE_ROW) {
                info.state = deleted ? BD_STATE_DELETED
                                     : folder_state(sqlite3_column_int64(dir, 0), sqlite3_column_int64(dir, 1),
                                                    sqlite3_column_int64(dir, 2), sqlite3_column_int64(dir, 4),
                                                    sqlite3_column_int64(dir, 5));
                if (!deleted && sqlite3_column_int(dir, 6)) info.state = unlisted_state(info.state, sqlite3_column_int64(dir, 0));
                where = bd_strdup(sqlite3_column_text(dir, 3) ? (const char *)sqlite3_column_text(dir, 3) : "");
            }
        }
        info.where = where ? where : "";
        info.older_where = older_where ? older_where : "";
        int stop = fn(ctx, &info);
        free(where);
        free(older_where);
        free(was);
        if (stop) break;
    }
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) st = bd_fail_db(cat, "search");
done:
    sqlite3_finalize(q);
    sqlite3_finalize(dir);
    sqlite3_finalize(older);
    if (mx) sqlite3_mutex_leave(mx);
    return st;
}

/* ---- Deleted files ----------------------------------------------------------- */

#define DELETED_WHERE                                                                                        \
    " WHERE n.deleted<>0 AND n.is_dir=0 AND (?1=0 OR n.source_id=?1) AND (?2=0 OR n.deleted_ack=0)"

bd_status bd_list_deleted(bd_catalog *cat, int64_t source_id, int new_only, bd_deleted_fn fn, void *ctx, int64_t *count)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (count) {
        *count = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n" DELETED_WHERE, -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "count deleted files");
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_int(q, 2, new_only);
        if (sqlite3_step(q) == SQLITE_ROW) *count = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (!fn) return BD_OK;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.source_id, s.name, n.rel_path, COALESCE(v.size, n.size), n.last_seen_ms,"
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label FROM copies c JOIN media m ON m.id=c.media_id"
                           "   WHERE c.version_id=v.id AND c.state='ok' AND " BD_SQL_USABLE("c") " ORDER BY m.label)),"
                           " EXISTS(SELECT 1 FROM copies c JOIN temp.connected k ON k.media_id=c.media_id"
                           "   WHERE c.version_id=v.id AND c.state='ok' AND " BD_SQL_USABLE("c") "),"
                           " EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.state='ok' AND " BD_SQL_USABLE("c") "),"
                           " n.deleted_ack,"
                           /* An older version where the last one has no copy (U163). */
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label FROM versions ov"
                           "   JOIN copies c ON c.version_id=ov.id JOIN media m ON m.id=c.media_id"
                           "   WHERE ov.node_id=n.id AND ov.id IS NOT v.id AND c.state='ok' AND " BD_SQL_USABLE("c") " ORDER BY m.label)),"
                           " n.left_out,"
                           /* Those of the drives plugged in now, by name (U90). */
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label FROM copies c JOIN media m ON m.id=c.media_id"
                           "   JOIN temp.connected k ON k.media_id=m.id"
                           "   WHERE c.version_id=v.id AND c.state='ok' AND " BD_SQL_USABLE("c") " ORDER BY m.label)),"
                           " EXISTS(SELECT 1 FROM versions bv JOIN copies c ON c.version_id=bv.id WHERE bv.node_id=n.id)"
                           "  AND NOT EXISTS(SELECT 1 FROM versions bv JOIN copies c ON c.version_id=bv.id WHERE bv.node_id=n.id"
                           "   AND c.state='ok'), " BD_SQL_NOT_CURRENT("n") ","
                           /* Of any version, on drives marked lost or broken. */
                           " (SELECT group_concat(label, ', ') FROM (SELECT DISTINCT m.label FROM versions lv"
                           "   JOIN copies c ON c.version_id=lv.id JOIN media m ON m.id=c.media_id"
                           "   WHERE lv.node_id=n.id AND c.state='ok' AND m.retired_ms IS NOT NULL ORDER BY m.label))"
                           /* No v when no scan could read what it held last: all
                            * its versions are older ones. */
                           " FROM nodes n JOIN sources s ON s.id=n.source_id LEFT JOIN versions v ON v.id=n.current_version_id"
                           "  AND NOT " BD_SQL_NOT_CURRENT("n")
                           DELETED_WHERE
                           " ORDER BY n.last_seen_ms DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list deleted files");
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_int(q, 2, new_only);
    while (bd_row(cat, q)) {
        bd_deleted_info info;
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.last_seen_ms = sqlite3_column_int64(q, 5);
        info.drives = sqlite3_column_type(q, 6) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 6);
        info.connected = sqlite3_column_int(q, 7);
        info.backed_up = sqlite3_column_int(q, 8);
        info.acknowledged = sqlite3_column_int(q, 9);
        info.older_drives = info.drives[0] || sqlite3_column_type(q, 10) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 10);
        info.left_out = sqlite3_column_int(q, 11);
        info.copies_bad = sqlite3_column_int(q, 13);
        info.last_unread = sqlite3_column_int(q, 14);
        info.drives_plugged = sqlite3_column_type(q, 12) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 12);
        info.lost_drives = info.drives[0] || info.older_drives[0] || sqlite3_column_type(q, 15) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 15);
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_deleted_ack(bd_catalog *cat, int64_t node_id)
{
    return bd_deleted_ack_count(cat, node_id, NULL);
}

bd_status bd_deleted_ack_count(bd_catalog *cat, int64_t node_id, int64_t *marked)
{
    sqlite3_stmt *q;
    if (marked) *marked = 0;
    /* Files not marked yet: folders and those seen before are no news
     * (critique 0.26.0, 68). */
    if (marked && sqlite3_prepare_v2(cat->db,
                                     "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE id=?1"
                                     " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                                     " SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted<>0 AND deleted_ack=0"
                                     " AND (?1=0 OR id IN (SELECT id FROM t))",
                                     -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) *marked = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    /* A deleted folder (moved away): the deleted files under it too, as
     * deleted-forget does, not only its own row (fix check 0.24.0, U63). */
    if (sqlite3_prepare_v2(cat->db,
                           "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE id=?1"
                           " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                           " UPDATE nodes SET deleted_ack=1 WHERE deleted<>0 AND (?1=0 OR id IN (SELECT id FROM t))",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "mark deleted files as seen");
    sqlite3_bind_int64(q, 1, node_id);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "mark deleted files as seen");
    return BD_OK;
}

int bd_deleted_sealed_only(bd_catalog *cat, int64_t node_id)
{
    sqlite3_stmt *q;
    int only = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(c.encrypted<>0 OR m.encrypted<>0 OR m.hide_names<>0),0)"
                           " FROM versions v JOIN copies c ON c.version_id=v.id AND c.state='ok'"
                           " JOIN media m ON m.id=c.media_id AND m.retired_ms IS NULL WHERE v.node_id=?1",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) == SQLITE_ROW) only = sqlite3_column_int64(q, 0) > 0 && sqlite3_column_int64(q, 0) == sqlite3_column_int64(q, 1);
    sqlite3_finalize(q);
    return only;
}

bd_status bd_deleted_forget(bd_catalog *cat, int64_t node_id, int64_t *forgotten)
{
    if (forgotten) *forgotten = 0;
    sqlite3_stmt *q;
    if (node_id) {
        int deleted = -1;
        if (sqlite3_prepare_v2(cat->db, "SELECT deleted FROM nodes WHERE id=?", -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "forget a deleted file");
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) deleted = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
        if (deleted < 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "that file is not in the catalog");
        if (!deleted) return bd_fail(cat, BD_ERR_INVALID, "only a deleted file can be forgotten");
    }
    if (sqlite3_exec(cat->db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK) return bd_fail_db(cat, "forget deleted files");
    /* Their copies stay on the drives: one named like a temp file is never
     * taken for one once the file is forgotten (its name is kept). */
    if (bd_tmp_names_keep_forgotten(cat, node_id) != 0) {
        bd_status s = bd_fail_db(cat, "forget deleted files");
        sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return s;
    }
    /* Where their copies are, which stay on the drives: a backup that
     * finds one there says what it is (U219). */
    {
        int krc = SQLITE_ERROR;
        if (sqlite3_prepare_v2(cat->db,
                               "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                               " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                               " INSERT OR IGNORE INTO forgotten_copies(media_id, path_on_media)"
                               " SELECT c.media_id, c.path_on_media FROM copies c JOIN versions v ON v.id=c.version_id"
                               " JOIN nodes n ON n.id=v.node_id WHERE n.id IN (SELECT id FROM t) AND n.deleted<>0"
                               " AND c.state<>'missing'",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, node_id);
            krc = sqlite3_step(q);
            sqlite3_finalize(q);
        }
        /* Those in folders set to be encrypted, still readable there, by
         * where the file was (critique 0.26.0, 15). */
        if (krc == SQLITE_DONE) {
            krc = SQLITE_ERROR;
            if (sqlite3_prepare_v2(cat->db,
                                   "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                                   " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                                   " INSERT OR REPLACE INTO plain_left(media_id, path_on_media, source_id, rel_path)"
                                   " SELECT p.media_id, p.path_on_media, n.source_id, n.rel_path FROM"
                                   " (SELECT c.version_id, c.media_id, c.path_on_media FROM copies c JOIN media m ON m.id=c.media_id"
                                   "   AND m.encrypted=0 WHERE c.encrypted=0 AND c.state<>'missing'"
                                   "  UNION ALL SELECT l.version_id, l.media_id, l.path_on_media FROM plain_left l) p"
                                   " JOIN versions v ON v.id=p.version_id JOIN nodes n ON n.id=v.node_id"
                                   " WHERE n.id IN (SELECT id FROM t) AND n.deleted<>0 AND " BD_SQL_MARKED("encrypt_paths", "n"),
                                   -1, &q, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(q, 1, node_id);
                krc = sqlite3_step(q);
                sqlite3_finalize(q);
            }
        }
        if (krc != SQLITE_DONE) {
            sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
            return bd_fail_db(cat, "forget deleted files");
        }
    }
    /* Count the files first; the folders' children go with them (ON DELETE CASCADE). */
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                           " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                           " SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted<>0 AND id IN (SELECT id FROM t)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    /* A file that is a folder now (U03) holds the folder's files: only the
     * file is forgotten, with its versions, and its row is the folder's. */
    static const char *const keep_folder[] = {
        "DELETE FROM versions WHERE node_id IN (SELECT n.id FROM nodes n WHERE n.deleted<>0 AND n.is_dir=0 AND (?1=0 OR n.id=?1)"
        " AND EXISTS(SELECT 1 FROM nodes c WHERE c.parent_id=n.id AND c.deleted=0))",
        "UPDATE nodes SET is_dir=1, deleted=0, deleted_ack=0, current_version_id=NULL, size=0, mtime_ns=0"
        " WHERE deleted<>0 AND is_dir=0 AND (?1=0 OR id=?1) AND EXISTS(SELECT 1 FROM nodes c WHERE c.parent_id=nodes.id AND c.deleted=0)",
    };
    for (size_t k = 0; k < sizeof(keep_folder) / sizeof(keep_folder[0]); k++) {
        int krc = SQLITE_ERROR;
        if (sqlite3_prepare_v2(cat->db, keep_folder[k], -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, node_id);
            krc = sqlite3_step(q);
            sqlite3_finalize(q);
        }
        if (krc != SQLITE_DONE) {
            sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
            return bd_fail_db(cat, "forget deleted files");
        }
    }
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)", -1, &q, NULL) != SQLITE_OK) {
        sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return bd_fail_db(cat, "forget deleted files");
    }
    sqlite3_bind_int64(q, 1, node_id);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE || sqlite3_exec(cat->db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return bd_fail_db(cat, "forget deleted files");
    }
    if (forgotten) *forgotten = n;
    return BD_OK;
}

int bd_media_disk_partners(bd_catalog *cat, int64_t media_id, char *labels, size_t cap)
{
    if (cap) labels[0] = '\0';
    sqlite3_stmt *q;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT o.label FROM media o, media m WHERE m.id=?1 AND o.id<>m.id AND o.kind='drive' AND m.kind='drive'"
                           " AND o.retired_ms IS NULL AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED
                           " AND " BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id") " ORDER BY o.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    while (bd_row(cat, q)) {
        size_t used = strlen(labels);
        if (cap > used) snprintf(labels + used, cap - used, "%s\"%s\"", n ? ", " : "", (const char *)sqlite3_column_text(q, 0));
        n++;
    }
    sqlite3_finalize(q);
    return n;
}
