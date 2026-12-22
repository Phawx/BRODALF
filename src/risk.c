/* The backup target (so many copies in so many places), progress toward
 * each full set of backups, and the files that fall short. */
#include "internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_COPIES 2
#define DEFAULT_PLACES 2
#define MAX_COPIES 16

#define PLACE(m) BD_SQL_PLACE(m)

/* A file's size as the last scan found it, also when it could not read it. */
#define SIZE_NOW(n)                                                                                      \
    "COALESCE((SELECT us.size FROM unread_files us WHERE us.node_id=" n ".id AND us.version_id IS " n ".current_version_id)," \
    " " n ".size)"

/* Every live file with its copies and places; ?3 limits it to one source.
 * "older" means the file changed since its last backup: no good copy of the
 * current version anywhere, but an older version has one. A cloud file
 * edited elsewhere (online_only, changed) has a newer version than the
 * catalog's current one, only in the cloud: it counts as changed since its
 * last backup, with no copies of that version. So does a file that changed
 * and that the scan could not read (unread_files; critique 0.26.0, 1). "oo"
 * is 1 for a cloud file never on this PC, 2 for one changed in the cloud,
 * 3 for one changed here and not read, 4 for any other never read. Each
 * disk with a copy is a place (BD_SQL_PLACE), so the places are the copies.
 * g is made once: its counts are read in several places below it. */
#define FILES_CTE                                                                                        \
    "WITH g AS MATERIALIZED (SELECT n.id, n.source_id, n.rel_path, " SIZE_NOW("n") " AS size, n.current_version_id AS v," \
    "  COALESCE((SELECT o.changed+1 FROM online_only o WHERE o.node_id=n.id"                              \
    "   AND o.version_id IS n.current_version_id),"                                                      \
    "   CASE WHEN n.current_version_id IS NULL THEN 4 WHEN " BD_SQL_UNREAD("n") " THEN 3 ELSE 0 END) AS oo,"  \
    "  (SELECT " BD_SQL_COPIES("c") " FROM copies c"                                                 \
    "    WHERE c.version_id=n.current_version_id AND c.state='ok' AND " BD_SQL_COUNTS("c") ") AS cp0,"    \
    "  (NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=n.current_version_id AND c.state='ok')"     \
    "   AND EXISTS(SELECT 1 FROM copies c JOIN versions ov ON ov.id=c.version_id"                        \
    "    WHERE ov.node_id=n.id AND ov.id IS NOT n.current_version_id AND c.state='ok')) AS older0"       \
    "  FROM nodes n WHERE n.is_dir=0 AND n.deleted=0 AND (?3=0 OR n.source_id=?3)"                       \
    "  AND " BD_SQL_ACTIVE("n") "),"                                                                     \
    " f AS (SELECT id, source_id, rel_path, size, v, oo,"                                                \
    "  CASE WHEN oo>=2 THEN 0 ELSE cp0 END AS cp, CASE WHEN oo>=2 THEN 0 ELSE cp0 END AS pl,"            \
    "  CASE WHEN oo>=2 THEN 0 ELSE (cp0>=?1 AND cp0<?2) END AS unk,"                                     \
    "  CASE WHEN oo>=2 THEN EXISTS(SELECT 1 FROM copies c JOIN versions ov ON ov.id=c.version_id"         \
    "    WHERE ov.node_id=g.id AND c.state='ok') ELSE older0 END AS older FROM g),"                       \
    " r AS (SELECT * FROM f WHERE cp<?1 OR pl<?2) "

bd_status bd_target_get(bd_catalog *cat, bd_target *out)
{
    char v[32];
    out->copies = DEFAULT_COPIES;
    out->places = DEFAULT_PLACES;
    if (bd_setting_get(cat, "target_copies", v, sizeof(v))) out->copies = atoi(v);
    if (bd_setting_get(cat, "target_places", v, sizeof(v))) out->places = atoi(v);
    if (out->copies < 1 || out->copies > MAX_COPIES) out->copies = DEFAULT_COPIES;
    /* Each copy that counts is on a separate physical disk, and each such
     * disk is a place of its own (UX review 0.19.0, 3; critique 0.21.0,
     * 15): the places are always the copies, whatever an older setting
     * says (critique 0.23.0, U179). */
    out->places = out->copies;
    return BD_OK;
}

bd_status bd_target_set(bd_catalog *cat, const bd_target *t)
{
    if (!t || t->copies < 1 || t->copies > MAX_COPIES)
        return bd_fail(cat, BD_ERR_INVALID, "the number of copies must be between 1 and %d", MAX_COPIES);
    if (t->places < 1 || t->places > t->copies)
        return bd_fail(cat, BD_ERR_INVALID, "the number of places must be between 1 and the number of copies");
    char c[16], p[16];
    snprintf(c, sizeof(c), "%d", t->copies);
    snprintf(p, sizeof(p), "%d", t->copies); /* always the copies: bd_target_get */
    if (bd_setting_set(cat, "target_copies", c) != 0 || bd_setting_set(cat, "target_places", p) != 0)
        return bd_fail_db(cat, "save the backup target");
    return BD_OK;
}

static void bind_target(sqlite3_stmt *q, const bd_target *t, int64_t source_id)
{
    sqlite3_bind_int(q, 1, t->copies);
    sqlite3_bind_int(q, 2, t->places);
    sqlite3_bind_int64(q, 3, source_id);
}

static bd_status at_risk(bd_catalog *cat, const bd_target *target, int64_t source_id, bd_risk_fn fn, void *ctx,
                         bd_risk_stats *stats)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_target t = *target;
    sqlite3_stmt *q;

    if (stats) {
        memset(stats, 0, sizeof(*stats));
        if (sqlite3_prepare_v2(cat->db,
                               FILES_CTE "SELECT (SELECT COUNT(*) FROM f), COUNT(*), COALESCE(SUM(cp=0),0),"
                                         " COALESCE(SUM(size),0),"
                                         " COALESCE(SUM(CASE WHEN cp=0 AND oo<2 THEN EXISTS(SELECT 1 FROM copies c"
                                         "  WHERE c.version_id=r.v AND c.state='ok' AND " BD_SQL_USABLE("c")
                                         "  AND (EXISTS(SELECT 1 FROM temp.uncounted uc WHERE uc.media_id=c.media_id)"
                                         "   OR EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=c.media_id"
                                         "    AND sd.source_id=r.source_id))) ELSE 0 END),0),"
                                         " COALESCE(SUM(unk),0), COALESCE(SUM(cp=0 AND older),0),"
                                         " COALESCE(SUM(oo>2),0), COALESCE(SUM(oo IN (1,2)),0) FROM r",
                               -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "count files at risk");
        bind_target(q, &t, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            stats->files_total = sqlite3_column_int64(q, 0);
            stats->files_at_risk = sqlite3_column_int64(q, 1);
            stats->files_no_copy = sqlite3_column_int64(q, 2);
            stats->bytes_at_risk = sqlite3_column_int64(q, 3);
            stats->files_uncounted_only = sqlite3_column_int64(q, 4);
            stats->files_place_only = sqlite3_column_int64(q, 5);
            stats->files_older_only = sqlite3_column_int64(q, 6);
            stats->files_unread = sqlite3_column_int64(q, 7);
            stats->files_cloud = sqlite3_column_int64(q, 8);
        }
        sqlite3_finalize(q);
        /* Deleted files (their last version) and older versions. */
        if (sqlite3_prepare_v2(cat->db,
                               "WITH k AS (SELECT n.deleted AS del, n.left_out<>0 AS lo, (v.id IS NOT n.current_version_id"
                               "  OR " BD_SQL_NOT_CURRENT("n") ") AS old,"
                               "  (SELECT " BD_SQL_COPIES("c") " FROM copies c WHERE c.version_id=v.id AND c.state='ok'"
                               "   AND " BD_SQL_COUNTS("c") ") AS cp"
                               "  FROM versions v JOIN nodes n ON n.id=v.node_id"
                               "  WHERE n.is_dir=0 AND (?2=0 OR n.source_id=?2)"
                               "  AND (v.id IS NOT n.current_version_id OR n.deleted=1))"
                               " SELECT COALESCE(SUM(del AND NOT old AND cp>0),0), COALESCE(SUM(del AND NOT old AND cp>0 AND cp<?1),0),"
                               " COALESCE(SUM(old AND cp>0),0), COALESCE(SUM(old AND cp>0 AND cp<?1),0),"
                               " COALESCE(SUM(del AND lo AND NOT old AND cp>0),0), COALESCE(SUM(del AND lo AND NOT old AND cp>0 AND cp<?1),0)"
                               " FROM k",
                               -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "count deleted files and old versions");
        sqlite3_bind_int(q, 1, t.copies);
        sqlite3_bind_int64(q, 2, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            stats->deleted_kept = sqlite3_column_int64(q, 0);
            stats->deleted_short = sqlite3_column_int64(q, 1);
            stats->old_versions_kept = sqlite3_column_int64(q, 2);
            stats->old_versions_short = sqlite3_column_int64(q, 3);
            stats->left_out_kept = sqlite3_column_int64(q, 4);
            stats->left_out_short = sqlite3_column_int64(q, 5);
        }
        sqlite3_finalize(q);
        /* Those that wait for the passphrase on any drive. */
        if (bd_catalog_has_passphrase(cat) && !cat->have_key) {
            if (sqlite3_prepare_v2(cat->db, FILES_CTE "SELECT COUNT(*) FROM r WHERE " BD_SQL_MARKED("encrypt_paths", "r"), -1, &q,
                                   NULL) != SQLITE_OK)
                return bd_fail_db(cat, "count files waiting for the passphrase");
            bind_target(q, &t, source_id);
            if (sqlite3_step(q) == SQLITE_ROW) stats->files_need_passphrase = sqlite3_column_int64(q, 0);
            sqlite3_finalize(q);
        }
        if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM sources WHERE active<>0 AND COALESCE(last_scan_ms,0)=0 AND (?1=0 OR id=?1)",
                               -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "count backup roots not scanned yet");
        sqlite3_bind_int64(q, 1, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) stats->roots_not_scanned = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (!fn) return BD_OK;

    if (sqlite3_prepare_v2(cat->db,
                           FILES_CTE "SELECT r.id, r.source_id, s.name, r.rel_path, r.size, r.cp, r.pl, r.unk, r.older, r.oo,"
                                     " CASE WHEN r.oo<3 THEN 0 ELSE COALESCE((SELECT u.why FROM unread_files u WHERE u.node_id=r.id"
                                     "  AND u.version_id IS r.v),1) END"
                                     " FROM r JOIN sources s ON s.id=r.source_id"
                                     " ORDER BY r.cp, r.pl, s.name COLLATE NOCASE, r.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list files at risk");
    bind_target(q, &t, source_id);
    while (bd_row(cat, q)) {
        bd_risk_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.copies = sqlite3_column_int(q, 5);
        info.places = sqlite3_column_int(q, 6);
        info.same_place = sqlite3_column_int(q, 7);
        info.older_copies = sqlite3_column_int(q, 8);
        info.online_only = sqlite3_column_int(q, 9) < 3 ? sqlite3_column_int(q, 9) : 0;
        info.unread = (bd_unread_why)sqlite3_column_int(q, 10);
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* Every live file's good copies that count, one for each disk that holds
 * any (h, d, w: of two drives on one disk the copy read back, else the
 * oldest drive's), each put in a full copy (r: k, on drive mid): the
 * drives in one order for all files, the one that holds most first, then
 * the oldest. So a drive that holds every file is a full copy of its own,
 * whichever drive was checked last (critique 0.21.0, 10), and each full
 * copy has its own drives' copies not read back (critique 0.26.0, 17). */
/* A file that changed and could not be read, or changed in the cloud, has
 * no copy as it is now (critique 0.26.0, 1). */
#define SETS_CTE                                                                                                 \
    "WITH h AS MATERIALIZED (SELECT n.id AS nid, " SIZE_NOW("n") " AS size, c.media_id AS mid, c.last_full_check_ms IS NOT NULL AS rb," \
    "  " BD_SQL_DISK("c.media_id") " AS dk FROM nodes n"                                                             \
    "  JOIN copies c ON c.version_id=n.current_version_id AND c.state='ok' AND " BD_SQL_COUNTS("c")                  \
    "  WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND NOT " BD_SQL_NOT_CURRENT("n") "),"           \
    " w AS MATERIALIZED (SELECT nid, size, mid, rb FROM (SELECT nid, size, mid, rb,"                               \
    "  ROW_NUMBER() OVER (PARTITION BY nid, dk ORDER BY rb DESC, mid) AS j FROM h) WHERE j=1),"                     \
    " o AS MATERIALIZED (SELECT mid, ROW_NUMBER() OVER (ORDER BY COUNT(*) DESC, mid) AS place FROM w GROUP BY mid)," \
    " r AS (SELECT w.size, w.mid, w.rb, ROW_NUMBER() OVER (PARTITION BY w.nid ORDER BY o.place) AS k"               \
    "  FROM w JOIN o ON o.mid=w.mid)"

bd_status bd_backup_sets(bd_catalog *cat, bd_set_progress *out, int cap, int *sets)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_target t;
    bd_target_get(cat, &t);
    if (sets) *sets = t.copies;
    if (!out || cap <= 0) return BD_OK;
    int n = t.copies < cap ? t.copies : cap;
    memset(out, 0, sizeof(*out) * (size_t)n);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(" SIZE_NOW("n") "),0) FROM nodes n"
                           " WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n"),
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out the backup sets");
    int64_t files = 0, bytes = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        files = sqlite3_column_int64(q, 0);
        bytes = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    for (int k = 0; k < n; k++) {
        out[k].set = k + 1;
        out[k].files_total = files;
        out[k].bytes_total = bytes;
    }
    if (sqlite3_prepare_v2(cat->db,
                           SETS_CTE " SELECT k, COUNT(*), SUM(size), SUM(rb), SUM(CASE WHEN rb THEN size ELSE 0 END)"
                                    " FROM r WHERE k<=?1 GROUP BY k",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out the backup sets");
    sqlite3_bind_int(q, 1, n);
    while (bd_row(cat, q)) {
        int k = sqlite3_column_int(q, 0) - 1;
        if (k < 0 || k >= n) continue;
        out[k].files_done = sqlite3_column_int64(q, 1);
        out[k].bytes_done = sqlite3_column_int64(q, 2);
        out[k].files_read_back = sqlite3_column_int64(q, 3);
        out[k].bytes_read_back = sqlite3_column_int64(q, 4);
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_backup_set_drives(bd_catalog *cat, bd_set_drive *out, int cap, int *n)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (n) *n = 0;
    if (!out || cap <= 0) return BD_OK;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           SETS_CTE " SELECT r.k, r.mid, COUNT(*), SUM(1-r.rb) FROM r JOIN o ON o.mid=r.mid"
                                    " GROUP BY r.k, r.mid ORDER BY r.k, o.place",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which drives make up each full copy");
    int got = 0;
    while (got < cap && bd_row(cat, q)) {
        out[got].set = sqlite3_column_int(q, 0);
        out[got].media_id = sqlite3_column_int64(q, 1);
        out[got].files = sqlite3_column_int64(q, 2);
        out[got].files_unread = sqlite3_column_int64(q, 3);
        got++;
    }
    sqlite3_finalize(q);
    if (n) *n = got;
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_list_at_risk(bd_catalog *cat, int64_t source_id, bd_risk_fn fn, void *ctx, bd_risk_stats *stats)
{
    bd_target t;
    bd_target_get(cat, &t);
    return at_risk(cat, &t, source_id, fn, ctx, stats);
}

bd_status bd_count_at_risk(bd_catalog *cat, const bd_target *t, bd_risk_stats *stats)
{
    if (!t || t->copies < 1 || t->copies > MAX_COPIES || t->places < 1 || t->places > t->copies)
        return bd_fail(cat, BD_ERR_INVALID, "the number of copies must be between 1 and %d, in no more places", MAX_COPIES);
    /* One step of the database, as bd_search: a thread that uses the
     * database meanwhile waits for it, and a save cannot start halfway. */
    sqlite3_mutex *mx = sqlite3_db_mutex(cat->db);
    if (mx) sqlite3_mutex_enter(mx);
    bd_status s = at_risk(cat, t, 0, NULL, NULL, stats);
    if (mx) sqlite3_mutex_leave(mx);
    return s;
}

bd_status bd_list_largest(bd_catalog *cat, int limit, bd_risk_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_target t;
    bd_target_get(cat, &t);
    sqlite3_stmt *q;
    if (limit <= 0) limit = 100;
    if (sqlite3_prepare_v2(cat->db,
                           FILES_CTE "SELECT f.id, f.source_id, s.name, f.rel_path, f.size, f.cp, f.pl, f.unk, f.older, f.oo,"
                                     " CASE WHEN f.oo<3 THEN 0 ELSE COALESCE((SELECT u.why FROM unread_files u WHERE u.node_id=f.id"
                                     "  AND u.version_id IS f.v),1) END"
                                     " FROM f JOIN sources s ON s.id=f.source_id ORDER BY f.size DESC LIMIT ?4",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the largest files");
    bind_target(q, &t, 0);
    sqlite3_bind_int(q, 4, limit);
    while (bd_row(cat, q)) {
        bd_risk_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.copies = sqlite3_column_int(q, 5);
        info.places = sqlite3_column_int(q, 6);
        info.same_place = sqlite3_column_int(q, 7);
        info.older_copies = sqlite3_column_int(q, 8);
        info.online_only = sqlite3_column_int(q, 9) < 3 ? sqlite3_column_int(q, 9) : 0;
        info.unread = (bd_unread_why)sqlite3_column_int(q, 10);
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_list_version_space(bd_catalog *cat, int limit, bd_version_space_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (limit <= 0) limit = 100;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.source_id, s.name, n.rel_path, COALESCE(cv.size, n.size),"
                           " COUNT(DISTINCT v.id), SUM(c.stored_size) AS used"
                           " FROM nodes n JOIN sources s ON s.id=n.source_id AND s.active=1"
                           " LEFT JOIN versions cv ON cv.id=n.current_version_id"
                           " JOIN versions v ON v.node_id=n.id AND v.id IS NOT n.current_version_id"
                           /* Not on a drive marked lost or broken (critique
                            * 0.26.0, 52). */
                           " JOIN copies c ON c.version_id=v.id AND c.state<>'missing'"
                           " AND NOT EXISTS(SELECT 1 FROM media lm WHERE lm.id=c.media_id AND lm.retired_ms IS NOT NULL)"
                           " WHERE n.is_dir=0 AND n.deleted=0"
                           " GROUP BY n.id ORDER BY used DESC, n.id LIMIT ?",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files whose older versions take the most space");
    sqlite3_bind_int(q, 1, limit);
    while (bd_row(cat, q)) {
        bd_version_space info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.old_versions = sqlite3_column_int64(q, 5);
        info.old_bytes = sqlite3_column_int64(q, 6);
        if (fn && fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* SQL: drive m would help the at-risk file r (FILES_CTE): m is a drive
 * not marked lost or broken, not an extra place, whose copies count (not
 * failing, its ID not on two disks: temp.uncounted; not on the disk of r's
 * root: temp.same_disk), with no drive test holding backups off it; and
 * neither it nor another drive on its physical disk holds a good copy of
 * r's current version yet; and r either needs more copies or is missing
 * m's place. */
#define HELPS                                                                                                    \
    "m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0 AND r.oo=0"                                         \
    " AND NOT EXISTS(SELECT 1 FROM temp.uncounted uc WHERE uc.media_id=m.id)"                                     \
    " AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=m.id AND sd.source_id=r.source_id)"       \
    " AND NOT EXISTS(SELECT 1 FROM media_test mt WHERE mt.media_id=m.id"                                           \
    "   AND (mt.result='failed' OR (mt.seed IS NOT NULL AND COALESCE(mt.written_bytes,0)>0)))"                    \
    " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=r.v AND c.state='ok'"                               \
    "   AND (c.media_id=m.id OR (" BD_SQL_COUNTS("c") " AND " BD_SQL_DISK("c.media_id") "=" BD_SQL_DISK("m.id") ")))" \
    " AND (r.cp<?1 OR NOT EXISTS(SELECT 1 FROM copies c JOIN media m2 ON m2.id=c.media_id"                         \
    "   WHERE c.version_id=r.v AND c.state='ok' AND " BD_SQL_COUNTS("c")                                          \
    "   AND " PLACE("m2") "=" PLACE("m") "))"

/* One drive that may help, read from the query before it is weighed (the
 * weighing reads the database again). */
typedef struct {
    bd_risk_help h;
    char *label, *kind, *location;
    int plugged; /* free_bytes read now */
    int order;   /* as the query gives them: by name last */
} help_row;

/* As the list is given and bd_suggest_drive picks: the drive that leaves
 * the fewest files short first, then one with room for all it helps, then
 * a plugged-in one (critique 0.25.0, 38, and what was left of it); one that
 * could not be written to last. */
static int cmp_help(const void *a, const void *b)
{
    const help_row *x = a, *y = b;
    if (!x->h.write_refused != !y->h.write_refused) return x->h.write_refused ? 1 : -1;
    if (x->h.files_fit != y->h.files_fit) return x->h.files_fit > y->h.files_fit ? -1 : 1;
    if (x->h.fits != y->h.fits) return x->h.fits ? -1 : 1;
    if (x->h.files != y->h.files) return x->h.files > y->h.files ? -1 : 1;
    if (x->h.bytes != y->h.bytes) return x->h.bytes > y->h.bytes ? -1 : 1;
    if (x->h.connected != y->h.connected) return x->h.connected ? -1 : 1;
    if (!x->h.fits && x->h.free_bytes != y->h.free_bytes) return x->h.free_bytes > y->h.free_bytes ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}

bd_status bd_list_risk_help(bd_catalog *cat, bd_risk_help_fn fn, void *ctx)
{
    return bd_list_risk_help_root(cat, 0, fn, ctx);
}

bd_status bd_list_risk_help_root(bd_catalog *cat, int64_t source_id, bd_risk_help_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_target t;
    bd_target_get(cat, &t);
    sqlite3_stmt *q;
    /* Files of a root a backup leaves out (it waits for its disk, is not
     * found, or is held back) are no drive's to help: a backup to any
     * copies none of them (critique 0.23.0, U11). bd_risk_roots_away
     * counts them. */
    if (bd_roots_left_out_fill(cat) < 0) return bd_fail_db(cat, "list the backup roots left out");
    /* A medium helps a file when its copy there would count: the medium
     * itself counts (not lost or broken, not failing: temp.uncounted; not
     * on the disk of the file's own root: temp.same_disk), and neither it
     * nor another drive on its physical disk holds a good copy of the
     * current version yet; and the file either needs more copies or is
     * missing the medium's place. */
    if (sqlite3_prepare_v2(cat->db,
                           FILES_CTE "SELECT m.id, m.label, m.kind, COALESCE(m.location,''),"
                                     " EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id),"
                                     " COUNT(*), COALESCE(SUM(r.size),0), m.free_bytes, COALESCE(m.total_bytes,0),"
                                     " (SELECT MAX(l.at_ms) FROM space_log l WHERE l.media_id=m.id),"
                                     " (SELECT k.root FROM temp.connected k WHERE k.media_id=m.id), m.last_root,"
                                     " CASE WHEN m.write_refused IN (?11,?12,?13) THEN m.write_refused ELSE 0 END,"
                                     " COALESCE(m.write_refused_ms,0)"
                                     " FROM media m JOIN r WHERE 1"
                                     " AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id)"
                                     " AND " HELPS
                                     /* Of drives that help as much, a plugged-in one
                                      * first (critique 0.25.0, 38). */
                                     " GROUP BY m.id ORDER BY 6 DESC, 7 DESC, 5 DESC, m.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which drive helps");
    bind_target(q, &t, source_id);
    sqlite3_bind_int(q, 11, EROFS);
    sqlite3_bind_int(q, 12, EACCES);
    sqlite3_bind_int(q, 13, EPERM);
    help_row *rows = NULL;
    size_t n = 0, cap = 0;
    while (bd_row(cat, q)) {
        if (n == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            help_row *more = realloc(rows, ncap * sizeof(*more));
            if (!more) break;
            rows = more;
            cap = ncap;
        }
        help_row *w = &rows[n++];
        memset(w, 0, sizeof(*w));
        w->order = (int)n;
        bd_risk_help *h = &w->h;
        h->media_id = sqlite3_column_int64(q, 0);
        w->label = bd_strdup((const char *)sqlite3_column_text(q, 1));
        w->kind = bd_strdup((const char *)sqlite3_column_text(q, 2));
        w->location = bd_strdup((const char *)sqlite3_column_text(q, 3));
        h->connected = sqlite3_column_int(q, 4);
        h->files = sqlite3_column_int64(q, 5);
        h->bytes = sqlite3_column_int64(q, 6);
        h->free_bytes = sqlite3_column_type(q, 7) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 7);
        h->space_ms = sqlite3_column_type(q, 9) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 9);
        const char *root = (const char *)sqlite3_column_text(q, 10);
        const char *last = (const char *)sqlite3_column_text(q, 11);
        h->write_refused = sqlite3_column_int(q, 12);
        h->write_refused_ms = sqlite3_column_int64(q, 13);
        /* A plugged-in drive's free space is read now, as preview and the
         * backup read it (critique 0.23.0, U50). */
        int64_t total = 0, freeb = -1;
        if (root && bd_disk_space(root, &total, &freeb) == 0) {
            h->free_bytes = freeb;
            h->space_ms = bd_now_ms();
            w->plugged = 1;
        }
        /* A RAM disk keeps nothing past a restart: it is no drive to send
         * anyone to (critique 0.23.0, U06). */
        h->ram_disk = bd_on_ram_disk(root ? root : last) == 1;
    }
    sqlite3_finalize(q);
    int64_t setting = bd_reserve_bytes(cat);
    bd_status st = BD_OK;
    for (size_t i = 0; i < n; i++) {
        help_row *w = &rows[i];
        bd_risk_help *h = &w->h;
        h->label = w->label ? w->label : "";
        h->kind = w->kind ? w->kind : "drive";
        h->location = w->location ? w->location : "";
        if (h->ram_disk) continue;
        /* Weighed as the backup weighs it: what is kept free on it (the
         * setting, and room for BRODALF's own files there), each file as
         * stored there (sealed, or its data alone where holes are kept),
         * in the order a backup copies them (critique 0.23.0, U19, U106). */
        h->reserve_setting = setting;
        h->reserve_bytes = bd_test_free_bytes >= 0 ? 0 : bd_media_keep_free(cat, h->media_id);
        /* BRODALF's own half-written files there are room a backup short of
         * it frees first, as the preview counts them (fix check 0.24.0, U08). */
        if (w->plugged && h->free_bytes >= 0 && h->bytes + h->reserve_bytes > h->free_bytes)
            h->free_bytes += bd_leftover_room(cat, h->media_id, h->free_bytes);
        h->room_bytes = h->free_bytes < 0 ? -1 : h->free_bytes > h->reserve_bytes ? h->free_bytes - h->reserve_bytes : 0;
        bd_backup_preview_info pv;
        bd_backup_fit_info fi;
        memset(&pv, 0, sizeof(pv));
        pv.files_to_copy = 1;
        pv.free_bytes = h->free_bytes;
        pv.reserve_bytes = h->reserve_bytes;
        pv.nothing_fits = h->reserve_bytes > 0 && h->free_bytes >= 0 && h->free_bytes <= h->reserve_bytes;
        if (bd_backup_fit_root(cat, h->media_id, source_id, &pv, &fi) == BD_OK) {
            h->holes_bytes = fi.holes_short;
            h->files_fit = fi.files_short_fit < h->files ? fi.files_short_fit : h->files;
            h->fits = h->free_bytes >= 0 && fi.files_short_fit >= fi.files_short && h->files_fit >= h->files;
        } else {
            h->files_fit = h->files;
            h->fits = h->free_bytes >= 0 && h->bytes + h->reserve_bytes <= h->free_bytes;
        }
    }
    if (n) qsort(rows, n, sizeof(*rows), cmp_help);
    for (size_t i = 0; i < n; i++) {
        bd_risk_help *h = &rows[i].h;
        if (h->ram_disk) continue;
        /* A drive with no room for any of these files takes none of them:
         * it is no help, whatever room it has past what is kept free (UX
         * review 2; critique 0.23.0, U07). */
        if (h->free_bytes >= 0 && h->files_fit == 0) continue;
        if (st == BD_OK && fn(ctx, h) != 0) st = BD_ERR_CANCELLED;
    }
    for (size_t i = 0; i < n; i++) {
        free(rows[i].label);
        free(rows[i].kind);
        free(rows[i].location);
    }
    free(rows);
    return bd_rows_ok(cat, reads, BD_OK);
}

typedef struct {
    bd_risk_help best;
    int have;
    char label[256], kind[16], location[256];
} suggest_ctx;

static int take_suggestion(suggest_ctx *s, const bd_risk_help *h)
{
    s->best = *h;
    s->have = 1;
    snprintf(s->label, sizeof(s->label), "%s", h->label ? h->label : "");
    snprintf(s->kind, sizeof(s->kind), "%s", h->kind ? h->kind : "");
    snprintf(s->location, sizeof(s->location), "%s", h->location ? h->location : "");
    s->best.label = s->label;
    s->best.kind = s->kind;
    s->best.location = s->location;
    return 0;
}

/* Rows come most helpful first (cmp_help): the first a backup can write to. */
static int suggest_cb(void *ctx, const bd_risk_help *h)
{
    suggest_ctx *s = ctx;
    /* Not a drive the last backup found read-only: backing up to it fails
     * the same way until it is made writable (critique 0.23.0, U160). */
    if (h->write_refused) return 0;
    take_suggestion(s, h);
    return 1;
}

bd_status bd_suggest_drive(bd_catalog *cat, bd_risk_help *out)
{
    static suggest_ctx s;
    memset(&s, 0, sizeof(s));
    bd_status st = bd_list_risk_help(cat, suggest_cb, &s);
    if (st != BD_OK) return st;
    if (!s.have) return bd_fail(cat, BD_ERR_NOT_FOUND, "no drive would help");
    *out = s.best;
    return BD_OK;
}

bd_status bd_list_risk_held(bd_catalog *cat, bd_risk_held_fn fn, void *ctx)
{
    return bd_list_risk_held_root(cat, 0, fn, ctx);
}

bd_status bd_list_risk_held_root(bd_catalog *cat, int64_t source_id, bd_risk_held_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_target t;
    bd_target_get(cat, &t);
    if (bd_roots_left_out_fill(cat) < 0) return bd_fail_db(cat, "list the backup roots left out");
    sqlite3_stmt *q;
    /* As HELPS, but for the step that holds the drive back. After a check
     * its own copies count again, so they do not speak against it. */
    if (sqlite3_prepare_v2(cat->db,
                           FILES_CTE ", h AS (SELECT m.id AS id, m.label AS label,"
                                     "  COALESCE((SELECT uc.why=3 FROM temp.uncounted uc WHERE uc.media_id=m.id),0) AS chk,"
                                     "  EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) AS plugged"
                                     "  FROM media m WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0"
                                     "  AND NOT EXISTS(SELECT 1 FROM temp.uncounted uc WHERE uc.media_id=m.id AND uc.why<>3)"
                                     "  AND NOT EXISTS(SELECT 1 FROM media_test mt WHERE mt.media_id=m.id AND mt.result='failed')"
                                     "  AND (EXISTS(SELECT 1 FROM temp.uncounted uc WHERE uc.media_id=m.id)"
                                     "   OR EXISTS(SELECT 1 FROM media_test mt WHERE mt.media_id=m.id AND mt.seed IS NOT NULL"
                                     "    AND COALESCE(mt.written_bytes,0)>0)))"
                                     " SELECT h.id, h.label, h.plugged, h.chk, COUNT(*) FROM h JOIN r WHERE r.oo=0"
                                     " AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id)"
                                     " AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=h.id AND sd.source_id=r.source_id)"
                                     " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=r.v AND c.state='ok'"
                                     "  AND ((c.media_id=h.id AND h.chk=0) OR (" BD_SQL_COUNTS("c") " AND " BD_SQL_DISK("c.media_id")
                                     "=" BD_SQL_DISK("h.id") ")))"
                                     " AND (r.cp<?1 OR NOT EXISTS(SELECT 1 FROM copies c JOIN media m2 ON m2.id=c.media_id"
                                     "  JOIN media m3 ON m3.id=h.id WHERE c.version_id=r.v AND c.state='ok' AND " BD_SQL_COUNTS("c")
                                     "  AND " PLACE("m2") "=" PLACE("m3") "))"
                                     " GROUP BY h.id ORDER BY 5 DESC, 3 DESC, h.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which drive would help");
    bind_target(q, &t, source_id);
    while (bd_row(cat, q)) {
        bd_risk_held h = {sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), sqlite3_column_int(q, 2),
                          sqlite3_column_int(q, 3), sqlite3_column_int64(q, 4)};
        if (fn(ctx, &h) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* What a drive's free space is now (plugged in) or was last seen, past what
 * a backup keeps free on it; -1 unknown. -2 on a RAM disk, -3 when there is
 * none past it (no file fits). */
static int64_t drive_room(bd_catalog *cat, int64_t media_id, int64_t stored_free, const char *root, const char *last)
{
    if (bd_on_ram_disk(root ? root : last) == 1) return -2;
    int64_t total = 0, freeb = stored_free;
    if (root && bd_disk_space(root, &total, &freeb) != 0) freeb = stored_free;
    if (freeb < 0) return -1;
    int64_t keep = bd_test_free_bytes >= 0 ? 0 : bd_media_keep_free(cat, media_id);
    /* No room past what is kept free: no file fits, not even an empty one,
     * as the backup weighs it (critique 0.25.0, 9). */
    if (keep > 0 && freeb <= keep) return -3;
    return freeb > keep ? freeb - keep : 0;
}

bd_status bd_risk_unhelped(bd_catalog *cat, bd_risk_unhelped_info *out)
{
    return bd_risk_unhelped_root(cat, 0, out);
}

bd_status bd_risk_unhelped_root(bd_catalog *cat, int64_t source_id, bd_risk_unhelped_info *out)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    memset(out, 0, sizeof(*out));
    bd_target t;
    bd_target_get(cat, &t);
    if (bd_roots_left_out_fill(cat) < 0) return bd_fail_db(cat, "list the backup roots left out");
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS help_room(media_id INTEGER PRIMARY KEY, room INTEGER, holes INTEGER,"
                     " sealed INTEGER);"
                     "DELETE FROM temp.help_room") != 0)
        return bd_fail_db(cat, "work out which drives have room");
    /* Each drive's room, as the backup weighs it; RAM disks left out. */
    sqlite3_stmt *q, *ins;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.free_bytes, (SELECT k.root FROM temp.connected k WHERE k.media_id=m.id), m.last_root"
                           " FROM media m WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which drives have room");
    typedef struct { int64_t id, free_b; char *root, *last; } row;
    row *rows = NULL;
    size_t n = 0, cap = 0;
    while (bd_row(cat, q)) {
        if (n == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            row *more = realloc(rows, ncap * sizeof(*more));
            if (!more) break;
            rows = more;
            cap = ncap;
        }
        rows[n].id = sqlite3_column_int64(q, 0);
        rows[n].free_b = sqlite3_column_type(q, 1) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 1);
        rows[n].root = sqlite3_column_text(q, 2) ? bd_strdup((const char *)sqlite3_column_text(q, 2)) : NULL;
        rows[n].last = sqlite3_column_text(q, 3) ? bd_strdup((const char *)sqlite3_column_text(q, 3)) : NULL;
        n++;
    }
    sqlite3_finalize(q);
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.help_room(media_id, room, holes, sealed) VALUES(?,?,?,?)", -1, &ins, NULL) == SQLITE_OK) {
        for (size_t i = 0; i < n; i++) {
            int64_t room = drive_room(cat, rows[i].id, rows[i].free_b, rows[i].root, rows[i].last);
            if (room == -2) continue;
            sqlite3_reset(ins);
            sqlite3_bind_int64(ins, 1, rows[i].id);
            if (room == -3) sqlite3_bind_int64(ins, 2, -1); /* no file fits */
            else if (room < 0) sqlite3_bind_null(ins, 2);
            else sqlite3_bind_int64(ins, 2, room);
            sqlite3_bind_int(ins, 3, bd_drive_keeps_holes(rows[i].root));
            sqlite3_bind_int(ins, 4, bd_media_encrypted(cat, rows[i].id));
            sqlite3_step(ins);
        }
        sqlite3_finalize(ins);
    }
    for (size_t i = 0; i < n; i++) {
        free(rows[i].root);
        free(rows[i].last);
    }
    free(rows);
    /* The files short of the goal that no drive of yours could help, and
     * those that one could but none has the room for, each file alone
     * (with others it may fit even less), as it is stored there: its data
     * alone where holes are kept (critique 0.26.0, 37). */
    if (sqlite3_prepare_v2(cat->db,
                           /* lvl: 2 a drive that helps has the room, 1 one helps, 0 none. */
                           FILES_CTE ", e AS MATERIALIZED (SELECT r.size AS size, COALESCE((SELECT MAX(CASE WHEN hr.room IS NULL"
                                     "   OR hr.room>=r.size - CASE WHEN hr.holes AND NOT hr.sealed"
                                     "   AND NOT " BD_SQL_MARKED("encrypt_paths", "r") " THEN COALESCE((SELECT tr.size-tr.data_bytes"
                                     "   FROM file_traits tr WHERE tr.node_id=r.id AND tr.size=r.size AND tr.data_bytes IS NOT NULL"
                                     "   AND tr.size-tr.data_bytes>=" BD_HOLES_MIN_SQL "),0) ELSE 0 END THEN 2 ELSE 1 END)"
                                     "  FROM media m JOIN temp.help_room hr ON hr.media_id=m.id WHERE " HELPS "),0) AS lvl"
                                     " FROM r WHERE r.oo=0 AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id))"
                                     " SELECT COALESCE(SUM(lvl=0),0), COALESCE(SUM(lvl=1),0),"
                                     " COALESCE(SUM(CASE WHEN lvl=1 THEN size ELSE 0 END),0) FROM e",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which files no drive can take");
    bind_target(q, &t, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->files_no_drive = sqlite3_column_int64(q, 0);
        out->files_no_room = sqlite3_column_int64(q, 1);
        out->bytes_no_room = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    /* Those no drive can help until a scan reads them (critique 0.26.0,
     * 1 and 25), or until the cloud brings them here. */
    if (sqlite3_prepare_v2(cat->db,
                           FILES_CTE "SELECT COALESCE(SUM(oo>2),0), COALESCE(SUM(oo IN (1,2)),0) FROM r"
                                     " WHERE NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id)",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which files no drive can take");
    bind_target(q, &t, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->files_unread = sqlite3_column_int64(q, 0);
        out->files_cloud = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    /* Drives whose copies count (for some root at least), one for each
     * physical disk, RAM disks left out: the goal asks for a copy on as
     * many of them as it asks copies. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(DISTINCT " BD_SQL_DISK("m.id") ") FROM media m WHERE m.kind='drive' AND m.retired_ms IS NULL"
                           " AND m.secondary=0 AND " BD_SQL_COUNTS_MEDIA("m.id")
                           " AND EXISTS(SELECT 1 FROM sources s WHERE s.active<>0 AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd"
                           "   WHERE sd.media_id=m.id AND sd.source_id=s.id))"
                           " AND EXISTS(SELECT 1 FROM temp.help_room hr WHERE hr.media_id=m.id)",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the drives that count");
    if (sqlite3_step(q) == SQLITE_ROW) out->drives_that_count = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    out->copies_wanted = t.copies;
    out->drives_more = t.copies > out->drives_that_count ? t.copies - out->drives_that_count : 0;
    return bd_rows_ok(cat, reads, BD_OK);
}

typedef struct {
    bd_catalog *cat;
    bd_risk_away_fn fn;
    void *ctx;
    int stop;
    int64_t files;
} away_ctx;

static int away_cb(void *ctx, const bd_root_left_out *r)
{
    away_ctx *a = ctx;
    bd_target t;
    bd_target_get(a->cat, &t);
    bd_risk_stats st;
    if (at_risk(a->cat, &t, r->source_id, NULL, NULL, &st) != BD_OK || st.files_at_risk == 0) return 0;
    a->files += st.files_at_risk;
    if (!a->stop && a->fn && a->fn(a->ctx, r, st.files_at_risk, st.bytes_at_risk) != 0) a->stop = 1;
    return 0;
}

bd_status bd_risk_roots_away(bd_catalog *cat, bd_risk_away_fn fn, void *ctx, int64_t *files)
{
    return bd_risk_roots_away_root(cat, 0, fn, ctx, files);
}

bd_status bd_risk_roots_away_root(bd_catalog *cat, int64_t source_id, bd_risk_away_fn fn, void *ctx, int64_t *files)
{
    away_ctx a = {cat, fn, ctx, 0, 0};
    bd_status s = bd_list_roots_left_out(cat, source_id, away_cb, &a, NULL);
    if (files) *files = a.files;
    return s;
}
