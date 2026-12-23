/* Starred files, the extra places they also go to, and folders set to be
 * encrypted. Both kinds of mark are a backup root and a path in it ("" for
 * the whole root); a folder's mark covers everything under it, so files
 * added there later are covered too. */
#include "store.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIVE_FILES " n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n")

/* '/' separators, no slash at either end. malloc'd. */
static char *clean_rel(const char *rel)
{
    char *p = bd_strdup(rel ? rel : "");
    if (!p) return NULL;
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    size_t n = strlen(p);
    while (n > 0 && p[n - 1] == '/') p[--n] = '\0';
    size_t lead = strspn(p, "/");
    if (lead) memmove(p, p + lead, strlen(p + lead) + 1);
    return p;
}

static int source_exists(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *q;
    int ok = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM sources WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    ok = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return ok;
}

static bd_status mark_set(bd_catalog *cat, const char *table, int64_t source_id, const char *rel_path, int on)
{
    if (!source_exists(cat, source_id)) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such backup root");
    char *rel = clean_rel(rel_path);
    if (!rel) return BD_ERR_NOMEM;
    char sql[160];
    sqlite3_stmt *u;
    bd_status s = BD_OK;
    if (on) {
        int64_t node = 0;
        if (*rel && bd_find_node(cat, source_id, rel, &node) != BD_OK) {
            free(rel);
            return bd_fail(cat, BD_ERR_NOT_FOUND, "that file or folder is not in the catalog; scan first");
        }
        /* Kept as the catalog spells it, typed in another Unicode form or
         * letter case or not (U218): marks are matched by the path as is. */
        char *sp = *rel ? bd_node_spelling(cat, source_id, rel) : NULL;
        if (sp) {
            free(rel);
            rel = sp;
        }
        snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO %s(source_id, rel_path, added_ms, after_job) VALUES(?,?,?,(SELECT COALESCE(MAX(id),0) FROM jobs))", table);
    } else {
        snprintf(sql, sizeof(sql), "DELETE FROM %s WHERE source_id=? AND rel_path=?", table);
    }
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) {
        free(rel);
        return bd_fail_db(cat, "mark the file");
    }
    sqlite3_bind_int64(u, 1, source_id);
    sqlite3_bind_text(u, 2, rel, -1, SQLITE_STATIC);
    if (on) sqlite3_bind_int64(u, 3, bd_now_ms());
    if (sqlite3_step(u) != SQLITE_DONE) s = bd_fail_db(cat, "mark the file");
    sqlite3_finalize(u);
    free(rel);
    return s;
}

static int mark_get(bd_catalog *cat, const char *table, int64_t source_id, const char *rel_path)
{
    char *rel = clean_rel(rel_path);
    if (!rel) return 0;
    char sql[320];
    snprintf(sql, sizeof(sql),
             "SELECT MIN(CASE WHEN rel_path=?2 THEN 1 ELSE 2 END) FROM %s WHERE source_id=?1"
             " AND (rel_path='' OR rel_path=?2 OR substr(?2,1,length(rel_path)+1)=rel_path||'/')",
             table);
    sqlite3_stmt *q;
    int r = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_type(q, 0) != SQLITE_NULL) r = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    free(rel);
    return r;
}

static bd_status mark_list(bd_catalog *cat, const char *table, bd_mark_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    char sql[1400];
    snprintf(sql, sizeof(sql),
             "SELECT k.source_id, s.name, k.rel_path, k.added_ms,"
             " CASE WHEN k.rel_path='' THEN 1 ELSE COALESCE(m.is_dir,0) END,"
             " k.rel_path='' OR (m.id IS NOT NULL AND m.deleted=0),"
             " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=k.source_id AND" LIVE_FILES
             "   AND (k.rel_path='' OR n.rel_path=k.rel_path OR substr(n.rel_path,1,length(k.rel_path)+1)=k.rel_path||'/')),"
             " (SELECT COALESCE(SUM(v.size),0) FROM nodes n JOIN versions v ON v.id=n.current_version_id"
             "   WHERE n.source_id=k.source_id AND" LIVE_FILES
             "   AND (k.rel_path='' OR n.rel_path=k.rel_path OR substr(n.rel_path,1,length(k.rel_path)+1)=k.rel_path||'/'))"
             " FROM %s k JOIN sources s ON s.id=k.source_id"
             /* A file and a folder of that name: the one that is there. */
             " LEFT JOIN nodes m ON m.id=(SELECT f.id FROM nodes f WHERE f.source_id=k.source_id AND f.rel_path=k.rel_path"
             "  ORDER BY f.deleted, f.is_dir LIMIT 1)"
             " ORDER BY s.name COLLATE NOCASE, k.rel_path COLLATE NOCASE",
             table);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return bd_fail_db(cat, "list marked files");
    while (bd_row(cat, q)) {
        bd_mark_info m;
        m.source_id = sqlite3_column_int64(q, 0);
        m.source_name = (const char *)sqlite3_column_text(q, 1);
        m.rel_path = (const char *)sqlite3_column_text(q, 2);
        m.added_ms = sqlite3_column_int64(q, 3);
        m.is_dir = sqlite3_column_int(q, 4);
        m.found = sqlite3_column_int(q, 5);
        m.files = sqlite3_column_int64(q, 6);
        m.bytes = sqlite3_column_int64(q, 7);
        if (fn && fn(ctx, &m)) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_star_set(bd_catalog *cat, int64_t source_id, const char *rel_path, int on)
{
    return mark_set(cat, "stars", source_id, rel_path, on);
}

int bd_starred(bd_catalog *cat, int64_t source_id, const char *rel_path)
{
    return mark_get(cat, "stars", source_id, rel_path);
}

bd_status bd_list_stars(bd_catalog *cat, bd_mark_fn fn, void *ctx)
{
    return mark_list(cat, "stars", fn, ctx);
}

bd_status bd_list_stars_lost(bd_catalog *cat, bd_mark_fn fn, void *ctx, int64_t *count)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (count) *count = 0;
    sqlite3_stmt *q;
    /* As the scan says them (say_lost_marks): a root not found this
     * session is not looked at. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT k.source_id, s.name, k.rel_path, k.added_ms FROM stars k"
                           " JOIN sources s ON s.id=k.source_id AND s.active=1"
                           " WHERE k.rel_path<>'' AND substr(k.rel_path,1,3)<>'../'" /* set aside by a root-move (U197) */
                           " AND NOT EXISTS(SELECT 1 FROM nodes n WHERE n.source_id=k.source_id AND n.deleted=0"
                           " AND (n.rel_path=k.rel_path OR (n.rel_path>k.rel_path||'/' AND n.rel_path<k.rel_path||'0')))"
                           " AND NOT EXISTS(SELECT 1 FROM temp.missing_sources m WHERE m.source_id=k.source_id)"
                           " ORDER BY s.name COLLATE NOCASE, k.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the stars that match nothing");
    int stop = 0;
    while (bd_row(cat, q)) {
        if (count) ++*count;
        if (!fn || stop) continue;
        bd_mark_info m;
        memset(&m, 0, sizeof(m));
        m.source_id = sqlite3_column_int64(q, 0);
        m.source_name = (const char *)sqlite3_column_text(q, 1);
        m.rel_path = (const char *)sqlite3_column_text(q, 2);
        m.added_ms = sqlite3_column_int64(q, 3);
        stop = fn(ctx, &m);
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* 1 when something is marked in table: without it no file need be asked. */
static int any_marked(bd_catalog *cat, const char *table)
{
    char sql[80];
    sqlite3_stmt *q;
    snprintf(sql, sizeof(sql), "SELECT 1 FROM %s LIMIT 1", table);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 1;
    int any = sqlite3_step(q) != SQLITE_DONE;
    sqlite3_finalize(q);
    return any;
}

bd_status bd_starred_totals(bd_catalog *cat, int64_t *files, int64_t *bytes)
{
    sqlite3_stmt *q;
    if (files) *files = 0;
    if (bytes) *bytes = 0;
    if (!any_marked(cat, "stars")) return BD_OK;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(v.size),0) FROM nodes n JOIN versions v ON v.id=n.current_version_id"
                           " WHERE" LIVE_FILES " AND " BD_SQL_MARKED("stars", "n"),
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count starred files");
    if (sqlite3_step(q) == SQLITE_ROW) {
        if (files) *files = sqlite3_column_int64(q, 0);
        if (bytes) *bytes = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    return BD_OK;
}

bd_status bd_encrypt_path_set(bd_catalog *cat, int64_t source_id, const char *rel_path, int on)
{
    if (on && !bd_catalog_has_passphrase(cat))
        return bd_fail(cat, BD_ERR_PASSPHRASE, "set a passphrase first: encrypted copies are locked with it");
    return mark_set(cat, "encrypt_paths", source_id, rel_path, on);
}

int bd_encrypt_marked(bd_catalog *cat, int64_t source_id, const char *rel_path)
{
    return mark_get(cat, "encrypt_paths", source_id, rel_path);
}

bd_status bd_list_encrypt_paths(bd_catalog *cat, bd_mark_fn fn, void *ctx)
{
    return mark_list(cat, "encrypt_paths", fn, ctx);
}

/* SQL: c is a good encrypted copy of version v on a drive in use: one on a
 * drive marked lost or broken is no copy to count on (critique 0.26.0,
 * 52). */
#define SEALED_COPY                                                                         \
    " c.version_id=v.id AND c.state='ok' AND c.encrypted<>0"                                 \
    " AND NOT EXISTS(SELECT 1 FROM media lm WHERE lm.id=c.media_id AND lm.retired_ms IS NOT NULL)"

/* SQL: FROM the plain files (p: mid, path, older) of files set to be
 * encrypted, on the drives m that are not encrypted themselves: of every
 * version, of deleted files, those whose record an encrypted copy took
 * (plain_left), and those of files no longer tracked (forgotten_copies).
 * A damaged one may still be read in part, so it counts. */
#define PLAIN_ON                                                                                                      \
    " FROM (SELECT c.media_id AS mid, c.path_on_media AS path, (n.deleted<>0 OR v.id IS NOT n.current_version_id) AS older" \
    "   FROM nodes n CROSS JOIN versions v ON v.node_id=n.id"                                                          \
    "   CROSS JOIN copies c ON c.version_id=v.id AND c.encrypted=0 AND c.state<>'missing'"                            \
    "   WHERE " BD_SQL_MARKED("encrypt_paths", "n")                                                                    \
    "  UNION ALL SELECT f.mid, f.path, f.older FROM (SELECT l.media_id AS mid, l.path_on_media AS path,"              \
    "    (n.id IS NULL OR n.deleted<>0 OR v.id IS NOT n.current_version_id) AS older,"                                \
    "    COALESCE(n.source_id,l.source_id) AS source_id, COALESCE(n.rel_path,l.rel_path) AS rel_path"                 \
    "    FROM plain_left l LEFT JOIN versions v ON v.id=l.version_id LEFT JOIN nodes n ON n.id=v.node_id) f"          \
    "   WHERE " BD_SQL_MARKED("encrypt_paths", "f")                                                                    \
    "   AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.media_id=f.mid AND c.path_on_media=f.path)"                      \
    "  UNION ALL SELECT f.media_id, f.path_on_media, 1 FROM forgotten_copies f"                                       \
    "   WHERE substr(f.path_on_media,-6)<>'" BD_SEALED_SUFFIX "'"                                                      \
    "   AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.media_id=f.media_id AND c.path_on_media=f.path_on_media)"        \
    "   AND NOT EXISTS(SELECT 1 FROM plain_left l WHERE l.media_id=f.media_id AND l.path_on_media=f.path_on_media)"    \
    "   AND EXISTS(SELECT 1 FROM (SELECT s.name||CASE WHEN e.rel_path='' THEN '' ELSE '/'||e.rel_path END AS top"      \
    "     FROM encrypt_paths e JOIN sources s ON s.id=e.source_id) t WHERE f.path_on_media=t.top"                      \
    "     OR substr(f.path_on_media,1,length(t.top)+1)=t.top||'/'"                                                     \
    "     OR substr(f.path_on_media,1,length(t.top)+11)='.versions/'||t.top||'/')"                                      \
    " ) p JOIN media m ON m.id=p.mid AND m.encrypted=0"

bd_status bd_encrypt_stats_get(bd_catalog *cat, bd_encrypt_stats *out)
{
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    if (!any_marked(cat, "encrypt_paths")) goto done;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(v.size),0),"
                           " COALESCE(SUM((SELECT COUNT(*) FROM copies c WHERE" SEALED_COPY ")),0),"
                           " COALESCE(SUM(NOT EXISTS(SELECT 1 FROM copies c WHERE" SEALED_COPY ")),0)"
                           " FROM nodes n JOIN versions v ON v.id=n.current_version_id"
                           " WHERE" LIVE_FILES " AND " BD_SQL_MARKED("encrypt_paths", "n"),
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count encrypted files");
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->files = sqlite3_column_int64(q, 0);
        out->bytes = sqlite3_column_int64(q, 1);
        out->sealed_copies = sqlite3_column_int64(q, 2);
        out->files_waiting = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    /* Of those with no encrypted copy, the ones a backup leaves as they
     * are: every drive and place that counts or takes them holds a plain
     * copy made before they were set, so "yet" would promise a copy that
     * is not made until the file changes (critique 0.25.0, 29). */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*) FROM nodes n JOIN versions v ON v.id=n.current_version_id"
                           " WHERE" LIVE_FILES " AND " BD_SQL_MARKED("encrypt_paths", "n")
                           " AND NOT EXISTS(SELECT 1 FROM copies c WHERE" SEALED_COPY ")"
                           " AND EXISTS(SELECT 1 FROM copies c JOIN media m ON m.id=c.media_id WHERE c.version_id=v.id"
                           "  AND c.state='ok' AND m.retired_ms IS NULL AND NOT " SQL_PLAIN_NOT_ENOUGH("c", "n") ")"
                           " AND NOT EXISTS(SELECT 1 FROM media m WHERE m.retired_ms IS NULL"
                           "  AND (m.secondary=0 OR " BD_SQL_MARKED("stars", "n") ")"
                           "  AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=m.id AND c.state='ok'"
                           "   AND NOT " SQL_PLAIN_NOT_ENOUGH("c", "n") "))",
                           -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) out->files_plain_only = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(p.older),0), COALESCE(SUM(m.retired_ms IS NOT NULL),0)" PLAIN_ON,
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the plain copies");
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->plain_copies = sqlite3_column_int64(q, 0);
        out->plain_older = sqlite3_column_int64(q, 1);
        out->plain_lost = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
done:
    out->bytes_per_second = bd_crypto_speed();
    return BD_OK;
}

/* The rows of a query on drives with plain copies, one drive each. */
static bd_status plain_media_rows(bd_catalog *cat, sqlite3_stmt *q, bd_plain_copies_fn fn, void *ctx)
{
    int64_t reads = cat->reads_failed;
    while (bd_row(cat, q)) {
        bd_plain_on on;
        memset(&on, 0, sizeof(on));
        on.label = (const char *)sqlite3_column_text(q, 0);
        on.extra_place = sqlite3_column_int(q, 1);
        on.copies = sqlite3_column_int64(q, 2);
        on.older = sqlite3_column_int64(q, 3);
        on.lost_why = (const char *)sqlite3_column_text(q, 4);
        on.media_id = sqlite3_column_int64(q, 5);
        if (fn(ctx, &on) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

#define PLAIN_MEDIA_COLS                                                                                              \
    "SELECT m.label, m.secondary<>0, COUNT(*), SUM(p.older),"                                                          \
    " drive_lost_why(m.standing), m.id"
#define PLAIN_MEDIA_ORDER " GROUP BY m.id ORDER BY m.retired_ms IS NOT NULL, m.secondary, m.label COLLATE NOCASE"

bd_status bd_encrypt_plain_media(bd_catalog *cat, bd_plain_copies_fn fn, void *ctx)
{
    sqlite3_stmt *q;
    if (!any_marked(cat, "encrypt_paths")) return BD_OK;
    if (sqlite3_prepare_v2(cat->db, PLAIN_MEDIA_COLS PLAIN_ON PLAIN_MEDIA_ORDER, -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the plain copies");
    return plain_media_rows(cat, q, fn, ctx);
}

bd_status bd_encrypt_plain_media_in(bd_catalog *cat, int64_t source_id, const char *rel_path, int is_dir, bd_plain_copies_fn fn,
                                    void *ctx)
{
    /* Each form of the path test is one the index on (source_id, rel_path)
     * answers: this is asked for what is selected in the window. */
    const char *rel = rel_path ? rel_path : "";
    const char *in_n = !is_dir ? " AND n.rel_path=?2" : *rel ? " AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'" : " AND ?2=''";
    const char *in_f = !is_dir ? " AND f.rel_path=?2" : *rel ? " AND f.rel_path>?2||'/' AND f.rel_path<?2||'0'" : " AND ?2=''";
    char *sql = sqlite3_mprintf(
        PLAIN_MEDIA_COLS
        " FROM (SELECT c.media_id AS mid, (n.deleted<>0 OR v.id IS NOT n.current_version_id) AS older"
        "   FROM nodes n CROSS JOIN versions v ON v.node_id=n.id"
        "   CROSS JOIN copies c ON c.version_id=v.id AND c.encrypted=0 AND c.state<>'missing'"
        "   WHERE n.source_id=?1%s AND " BD_SQL_MARKED("encrypt_paths", "n")
        "  UNION ALL SELECT f.mid, f.older FROM (SELECT l.media_id AS mid, l.path_on_media AS path,"
        "    (n.id IS NULL OR n.deleted<>0 OR v.id IS NOT n.current_version_id) AS older,"
        "    COALESCE(n.source_id,l.source_id) AS source_id, COALESCE(n.rel_path,l.rel_path) AS rel_path"
        "    FROM plain_left l LEFT JOIN versions v ON v.id=l.version_id LEFT JOIN nodes n ON n.id=v.node_id) f"
        "   WHERE f.source_id=?1%s AND " BD_SQL_MARKED("encrypt_paths", "f")
        "   AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.media_id=f.mid AND c.path_on_media=f.path)"
        " ) p JOIN media m ON m.id=p.mid AND m.encrypted=0" PLAIN_MEDIA_ORDER,
        in_n, in_f);
    if (!sql) return BD_ERR_NOMEM;
    sqlite3_stmt *q;
    int rc = sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL);
    sqlite3_free(sql);
    if (rc != SQLITE_OK) return bd_fail_db(cat, "list the plain copies");
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    return plain_media_rows(cat, q, fn, ctx);
}

int bd_plain_left_add(bd_catalog *cat, int64_t version_id, int64_t media_id, const char *path)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR REPLACE INTO plain_left(media_id, path_on_media, version_id, source_id, rel_path)"
                           " SELECT ?2, ?3, v.id, n.source_id, n.rel_path FROM versions v JOIN nodes n ON n.id=v.node_id WHERE v.id=?1"
                           " AND EXISTS(SELECT 1 FROM media m WHERE m.id=?2 AND m.encrypted=0)",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, version_id);
    sqlite3_bind_int64(q, 2, media_id);
    sqlite3_bind_text(q, 3, path, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(q);
    return rc;
}

void bd_plain_left_check(bd_catalog *cat, struct bd_store *store, int64_t media_id)
{
    static const char *const list[] = {"SELECT rowid, path_on_media FROM plain_left WHERE media_id=?",
                                       "SELECT rowid, path_on_media FROM forgotten_copies WHERE media_id=?"};
    static const char *const drop[] = {"DELETE FROM plain_left WHERE rowid=?", "DELETE FROM forgotten_copies WHERE rowid=?"};
    for (int t = 0; t < 2; t++) {
        sqlite3_stmt *q;
        int64_t *gone = NULL;
        size_t n = 0, cap = 0;
        if (sqlite3_prepare_v2(cat->db, list[t], -1, &q, NULL) != SQLITE_OK) return;
        sqlite3_bind_int64(q, 1, media_id);
        while (bd_row(cat, q)) {
            bd_remote_stat st;
            if (store->ops->stat(store, (const char *)sqlite3_column_text(q, 1), &st) != 1) continue;
            if (n == cap) {
                size_t nc = cap ? cap * 2 : 64;
                int64_t *more = realloc(gone, nc * sizeof(*more));
                if (!more) break;
                gone = more;
                cap = nc;
            }
            gone[n++] = sqlite3_column_int64(q, 0);
        }
        sqlite3_finalize(q);
        if (n && bd_media_present(cat, media_id) && sqlite3_prepare_v2(cat->db, drop[t], -1, &q, NULL) == SQLITE_OK) {
            for (size_t i = 0; i < n; i++) {
                sqlite3_bind_int64(q, 1, gone[i]);
                sqlite3_step(q);
                sqlite3_reset(q);
            }
            sqlite3_finalize(q);
        }
        free(gone);
    }
}

bd_status bd_efs_files(bd_catalog *cat, int64_t source_id, int64_t *files, int64_t *not_sealed)
{
    *files = *not_sealed = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(NOT " BD_SQL_MARKED("encrypt_paths", "n") "),0)"
                           " FROM nodes n INDEXED BY nodes_efs"
                           " WHERE n.efs<>0 AND n.is_dir=0 AND n.deleted=0 AND (?1=0 OR n.source_id=?1) AND " BD_SQL_ACTIVE("n"),
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the files Windows encrypts");
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        *files = sqlite3_column_int64(q, 0);
        *not_sealed = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    return BD_OK;
}

static void cost_size(int64_t n, char *out, size_t cap)
{
    bd_size_text(n, out, cap);
}

static void cost_time(double s, char *out, size_t cap)
{
    if (s < 1) snprintf(out, cap, "under a second");
    else if (s < 90) snprintf(out, cap, "about %.0f seconds", s);
    else if (s < 90 * 60) snprintf(out, cap, "about %.0f minutes", s / 60);
    else snprintf(out, cap, "about %.1f hours", s / 3600);
}

void bd_encrypt_cost_text(int64_t bytes, char *out, size_t cap)
{
    int64_t bps = bd_crypto_speed();
    char speed[32], size[32], work[48], extra[48];
    if (!cap) return;
    if (bps <= 0) {
        snprintf(out, cap, "Encrypting takes some extra time while each copy is written, and checking or restoring "
                           "an encrypted copy takes the same again. Encrypted copies need the passphrase to restore.");
        return;
    }
    /* The copy is sealed on its way to the drive, so the two overlap: a
     * backup takes about as long as the slower of writing and encrypting.
     * drive is a typical USB hard drive. */
    const double drive = 120e6;
    double crypt_s = (double)bytes / (double)bps, write_s = (double)bytes / drive;
    cost_size(bps, speed, sizeof(speed));
    cost_size(bytes, size, sizeof(size));
    cost_time(crypt_s, work, sizeof(work));
    if (bytes <= 0) {
        snprintf(out, cap, "This PC encrypts about %s a second. Encrypting runs while each copy is written, so on a "
                           "USB hard drive a backup takes about as long as before. Checking and restoring an encrypted "
                           "copy decrypt it at about the same speed. Encrypted copies take about 0.1%% more space and "
                           "need the passphrase to restore.", speed);
    } else if (crypt_s < 1) {
        /* Not "up to under a second longer" (full pass 0.23.0, U95). */
        snprintf(out, cap, "This PC encrypts about %s a second, so the %s set to be encrypted in all take under a second of extra work, "
                           "done while each copy is written: a backup takes about as long as before. Checking and "
                           "restoring them decrypt at about the same speed. Encrypted copies take about 0.1%% more "
                           "space and need the passphrase to restore.", speed, size);
    } else if (crypt_s <= write_s) {
        snprintf(out, cap, "This PC encrypts about %s a second, so the %s set to be encrypted in all take %s of extra work, done while "
                           "each copy is written. On a USB hard drive a backup takes about as long as before; on a fast "
                           "SSD it can take up to %s longer. Checking and restoring them decrypt at about the same "
                           "speed. Encrypted copies take about 0.1%% more space and need the passphrase to restore.",
                 speed, size, work, work);
    } else {
        cost_time(crypt_s - write_s, extra, sizeof(extra));
        snprintf(out, cap, "This PC encrypts about %s a second, slower than a USB hard drive writes, so the %s set to be "
                           "encrypted in all add %s to a full backup of them (%s of work in all). Checking and restoring them decrypt at "
                           "about the same speed. Encrypted copies take about 0.1%% more space and need the passphrase "
                           "to restore.", speed, size, extra, work);
    }
}

/* ---- Extra places -------------------------------------------------------- */

/* At least two words and 10 characters, so the place can be told apart
 * later from the name alone. */
static int good_description(const char *label)
{
    if (!label) return 0;
    int words = 0, in_word = 0;
    size_t chars = 0;
    for (const unsigned char *p = (const unsigned char *)label; *p; p++) {
        if (isspace(*p)) { in_word = 0; continue; }
        chars++;
        if (!in_word) { words++; in_word = 1; }
    }
    return words >= 2 && chars >= 9 && strlen(label) >= 10;
}

static bd_status set_limit(bd_catalog *cat, int64_t media_id, int64_t limit_bytes)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET limit_bytes=? WHERE id=? AND secondary<>0", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "set the limit");
    if (limit_bytes > 0) sqlite3_bind_int64(u, 1, limit_bytes);
    else sqlite3_bind_null(u, 1);
    sqlite3_bind_int64(u, 2, media_id);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "set the limit");
    if (sqlite3_changes(cat->db) == 0) return bd_fail(cat, BD_ERR_INVALID, "that is not an extra place for starred files");
    return BD_OK;
}

bd_status bd_place_add(bd_catalog *cat, const char *folder, const char *label, int64_t limit_bytes, unsigned flags,
                       int64_t *out_media_id)
{
    if (!good_description(label))
        return bd_fail(cat, BD_ERR_INVALID,
                       "\"%s\" is too short to tell the place by: describe it in at least two words and 10 characters, "
                       "saying what it is and where it lives, like \"Dropbox folder on the laptop\"",
                       label ? label : "");
    if (limit_bytes < 0) return bd_fail(cat, BD_ERR_INVALID, "the limit cannot be negative");
    /* Not inside BRODALF's own folder on a drive, where its copies would
     * mix with that drive's (critique 0.23.0, U65). */
    bd_status nested = bd_place_nest_check(cat, folder);
    if (nested != BD_OK) return nested == BD_ERR_NOMEM ? nested : BD_ERR_INVALID;
    int64_t id = 0;
    /* With a limit, BRODALF's own first files go there once it is set, so
     * the program is not put there past it (critique 0.25.0, 25). */
    unsigned later = limit_bytes > 0 ? BD_MEDIA_COPY_LATER : 0;
    bd_status s =
        bd_media_init(cat, folder, label, (flags & (BD_MEDIA_ENCRYPTED | BD_MEDIA_HIDE_NAMES)) | BD_MEDIA_SECONDARY | later, &id);
    if (s != BD_OK) return s;
    if (limit_bytes > 0 && (s = set_limit(cat, id, limit_bytes)) != BD_OK) return s;
    if (later) bd_catalog_copy_to_media(cat, id);
    if (out_media_id) *out_media_id = id;
    return BD_OK;
}

bd_status bd_place_set_limit(bd_catalog *cat, int64_t media_id, int64_t limit_bytes)
{
    if (limit_bytes < 0) return bd_fail(cat, BD_ERR_INVALID, "the limit cannot be negative");
    return set_limit(cat, media_id, limit_bytes);
}

bd_status bd_place_status_get(bd_catalog *cat, int64_t media_id, bd_place_status *out)
{
    return bd_place_status_each(cat, media_id, out, NULL, NULL);
}

bd_status bd_place_status_each(bd_catalog *cat, int64_t media_id, bd_place_status *out, bd_wont_fit_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    int encrypted = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(limit_bytes,0), encrypted FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the place");
    sqlite3_bind_int64(q, 1, media_id);
    int found = sqlite3_step(q) == SQLITE_ROW;
    if (found) {
        out->limit_bytes = sqlite3_column_int64(q, 0);
        encrypted = sqlite3_column_int(q, 1);
    }
    sqlite3_finalize(q);
    if (!found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such place");
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(stored_size),0) FROM copies WHERE media_id=? AND state='ok'", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) out->used_bytes = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    /* Every starred file, whether it is there, in the order a backup
     * takes them (backup.c: those with no copy that counts anywhere first,
     * then the smaller before the bigger), so the limit is applied the
     * same way (critique 0.22.0, 9: it went by node id). */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.size, EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=?1 AND c.state='ok'),"
                           " " BD_SQL_MARKED("encrypt_paths", "n") ", n.id"
                           " FROM nodes n JOIN versions v ON v.id=n.current_version_id"
                           " WHERE" LIVE_FILES " AND " BD_SQL_MARKED("stars", "n") " ORDER BY"
                           " EXISTS(SELECT 1 FROM copies oc WHERE oc.version_id=v.id AND oc.state='ok' AND " BD_SQL_COUNTS("oc") "),"
                           " v.size, n.id",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the starred files");
    sqlite3_bind_int64(q, 1, media_id);
    /* BRODALF's own files there count against the limit too, and the next
     * backup puts one more copy of the database there. */
    bd_media_own own;
    if (bd_media_own_get(cat, media_id, &own) == BD_OK) {
        out->own_bytes = own.db_bytes + own.other_bytes;
        out->used_bytes += out->own_bytes;
        out->next_db_bytes = bd_next_db_copy_room(cat, own.db_newest_bytes);
    }
    int64_t budget = -1;
    if (out->limit_bytes > 0) {
        budget = out->limit_bytes - out->used_bytes - out->next_db_bytes;
        if (budget < 0) budget = 0;
    }
    /* And its disk's room past what is kept free there, as the backup
     * weighs it (critique 0.23.0, U21). */
    out->free_bytes = bd_media_free_now(cat, media_id, NULL);
    out->keep_free_bytes = bd_test_free_bytes >= 0 ? 0 : bd_media_keep_free(cat, media_id);
    int64_t room = out->free_bytes < 0 ? -1 : out->free_bytes - out->keep_free_bytes;
    if (out->free_bytes >= 0 && room < 0) room = 0;
    while (bd_row(cat, q)) {
        int64_t size = sqlite3_column_int64(q, 0);
        int have = sqlite3_column_int(q, 1), sealed = encrypted || sqlite3_column_int(q, 2);
        out->starred_files++;
        out->starred_bytes += size;
        if (have) {
            out->have_files++;
            out->have_bytes += size;
            continue;
        }
        int64_t need = size + (sealed ? size / 1024 + 4096 : 0);
        if (budget >= 0 && need > budget) {
            out->over_limit_files++;
            out->over_limit_bytes += size;
            if (fn && fn(ctx, sqlite3_column_int64(q, 3), 1)) fn = NULL;
            continue;
        }
        if (room >= 0 && need > room) {
            out->no_room_files++;
            out->no_room_bytes += size;
            continue;
        }
        if (budget >= 0) budget -= need;
        if (room >= 0) room -= need;
        out->waiting_files++;
        out->waiting_bytes += size;
        if (sealed && !cat->have_key) out->locked_files++;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}
