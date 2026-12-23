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

/* The files short of the goal are worked out for all of them at once and
 * kept in temp.risk_files and temp.risk_groups while nothing changes
 * (survey.c). "older" there means the file changed since its last backup:
 * no good copy of the current version anywhere, but an older version has
 * one. A cloud file edited elsewhere (online_only, changed) has a newer
 * version than the catalog's current one, only in the cloud: it counts as
 * changed since its last backup, with no copies of that version. So does a
 * file that changed and that the scan could not read (unread_files; critique
 * 0.26.0, 1). oo is 1 for a cloud file never on this PC, 2 for one changed in
 * the cloud, 3 for one changed here and not read, 4 for any other never
 * read. Each disk with a copy is a place (BD_SQL_PLACE), so the places are
 * the copies. ?3 limits a query to one source. */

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

/* A query over temp.risk_files or temp.risk_groups as things are now
 * (survey.c), begun: another thread may make them again, so all of them is
 * read in this first step, under the database's lock (each such query sorts
 * or adds up what it gives). ?1 the copies wanted, ?3 the root. 1 when
 * there is a row (bd_row); NULL in *q when it cannot be. */
static int risk_begin(bd_catalog *cat, const char *sql, int copies, int64_t source_id, sqlite3_stmt **q)
{
    int more = 0;
    *q = NULL;
    bd_db_lock(cat);
    if (bd_survey_get(cat) && sqlite3_prepare_v2(cat->db, sql, -1, q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(*q, 1, copies);
        sqlite3_bind_int64(*q, 3, source_id);
        sqlite3_bind_int(*q, 11, EROFS);
        sqlite3_bind_int(*q, 12, EACCES);
        sqlite3_bind_int(*q, 13, EPERM);
        more = bd_row(cat, *q);
    }
    bd_db_unlock(cat);
    return more;
}

static bd_status at_risk(bd_catalog *cat, const bd_target *t, int64_t source_id, bd_risk_fn fn, void *ctx, bd_risk_stats *stats)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;

    if (stats) {
        if (bd_survey_risk(cat, t->copies, source_id, stats) != 0) return bd_rows_failed(cat, reads, "count files at risk");
        /* Those in folders set to be encrypted wait for the passphrase on
         * any drive, while it is not entered. */
        if (!bd_catalog_has_passphrase(cat) || cat->have_key) stats->files_need_passphrase = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM sources WHERE active<>0 AND COALESCE(last_scan_ms,0)=0 AND (?1=0 OR id=?1)",
                               -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "count backup roots not scanned yet");
        sqlite3_bind_int64(q, 1, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) stats->roots_not_scanned = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (!fn) return BD_OK;

    int more = risk_begin(cat,
                           "SELECT r.id, r.source_id, s.name, n.rel_path, r.size, r.cp, r.older, r.oo,"
                           " CASE WHEN r.oo<3 THEN 0 ELSE COALESCE((SELECT u.why FROM unread_files u WHERE u.node_id=r.id"
                           "  AND u.version_id IS r.v),1) END"
                           " FROM temp.risk_files r JOIN nodes n ON n.id=r.id JOIN sources s ON s.id=r.source_id"
                           " WHERE ?3=0 OR r.source_id=?3"
                           " ORDER BY r.cp, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
                        t->copies, source_id, &q);
    if (!q) return bd_rows_failed(cat, reads, "list files at risk");
    for (; more; more = bd_row(cat, q)) {
        bd_risk_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.copies = info.places = sqlite3_column_int(q, 5);
        info.older_copies = sqlite3_column_int(q, 6);
        info.online_only = sqlite3_column_int(q, 7) < 3 ? sqlite3_column_int(q, 7) : 0;
        info.unread = (bd_unread_why)sqlite3_column_int(q, 8);
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* The full copies: every live file's good copies that count, one for each
 * disk that holds any, each put in a full copy (survey.c, make_sets). A file
 * that changed and could not be read, or changed in the cloud, has no copy
 * as it is now (critique 0.26.0, 1). */
bd_status bd_backup_sets(bd_catalog *cat, bd_set_progress *out, int cap, int *sets)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_target t;
    bd_target_get(cat, &t);
    if (sets) *sets = t.copies;
    if (!out || cap <= 0) return BD_OK;
    int n = t.copies < cap ? t.copies : cap;
    memset(out, 0, sizeof(*out) * (size_t)n);
    bd_db_lock(cat);
    const bd_survey *all = bd_survey_get(cat);
    if (all) {
        int parts;
        int64_t files, bytes;
        const bd_survey_set *p = bd_survey_sets(all, &parts, &files, &bytes);
        for (int k = 0; k < n; k++) {
            out[k].set = k + 1;
            out[k].files_total = files;
            out[k].bytes_total = bytes;
        }
        for (int i = 0; i < parts; i++) {
            if (p[i].set > n) continue;
            bd_set_progress *o = &out[p[i].set - 1];
            o->files_done += p[i].files;
            o->bytes_done += p[i].bytes;
            o->files_read_back += p[i].files_read_back;
            o->bytes_read_back += p[i].bytes_read_back;
        }
    }
    bd_db_unlock(cat);
    return all ? BD_OK : bd_rows_failed(cat, reads, "work out the backup sets");
}

bd_status bd_backup_set_drives(bd_catalog *cat, bd_set_drive *out, int cap, int *n)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (n) *n = 0;
    if (!out || cap <= 0) return BD_OK;
    bd_db_lock(cat);
    const bd_survey *all = bd_survey_get(cat);
    int got = 0, parts = 0;
    const bd_survey_set *p = all ? bd_survey_sets(all, &parts, NULL, NULL) : NULL;
    for (; got < cap && got < parts; got++) {
        out[got].set = p[got].set;
        out[got].media_id = p[got].media_id;
        out[got].files = p[got].files;
        out[got].files_unread = p[got].files - p[got].files_read_back;
    }
    bd_db_unlock(cat);
    if (!all) return bd_rows_failed(cat, reads, "work out which drives make up each full copy");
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
    bd_db_lock(cat);
    bd_status s = at_risk(cat, t, 0, NULL, NULL, stats);
    bd_db_unlock(cat);
    return s;
}

bd_status bd_list_largest(bd_catalog *cat, int limit, bd_risk_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (limit <= 0) limit = 100;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.source_id, s.name, n.rel_path, " SIZE_NOW("n") " AS now, n.current_version_id"
                           " FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n")
                           " ORDER BY now DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE, n.rel_path LIMIT ?1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the largest files");
    bd_pass *w = bd_pass_open(cat);
    if (!w) {
        sqlite3_finalize(q);
        return bd_fail_db(cat, "list the largest files");
    }
    sqlite3_bind_int(q, 1, limit);
    bd_status st = BD_OK;
    while (bd_row(cat, q)) {
        bd_risk_info info;
        bd_pass_file f;
        memset(&info, 0, sizeof(info));
        memset(&f, 0, sizeof(f));
        info.node_id = f.node_id = sqlite3_column_int64(q, 0);
        info.source_id = f.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = f.size = sqlite3_column_int64(q, 4);
        f.current = sqlite3_column_int64(q, 5);
        if (bd_pass_one(w, &f) != 0) { st = bd_rows_failed(cat, reads, "list the largest files"); break; }
        /* As survey.c counts them. */
        int no_current = f.online == 2 || f.unread || !f.current;
        info.copies = info.places = no_current && f.online != 1 ? 0 : f.copies_counted;
        info.older_copies = no_current && f.online != 1 ? f.cur_ok || f.older_ok : !f.cur_ok && f.older_ok;
        info.online_only = f.online;
        info.unread = f.online ? 0 : f.unread ? (bd_unread_why)f.unread_why : f.current ? 0 : 1;
        if (fn(ctx, &info) != 0) break;
    }
    bd_pass_close(w);
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, st);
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
                           " GROUP BY n.id ORDER BY used DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE, n.rel_path LIMIT ?",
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

/* SQL: drive m would help the at-risk files r (temp.risk_groups: r.v is the
 * current version of one of them, and stands for all): m is a drive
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
    int more = risk_begin(cat,
                                     "SELECT m.id, m.label, m.kind, COALESCE(m.location,''),"
                                     " EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id),"
                                     " SUM(r.files), COALESCE(SUM(r.bytes),0), m.free_bytes, COALESCE(m.total_bytes,0),"
                                     " (SELECT MAX(l.at_ms) FROM space_log l WHERE l.media_id=m.id),"
                                     " (SELECT k.root FROM temp.connected k WHERE k.media_id=m.id), m.last_root,"
                                     " CASE WHEN m.write_refused IN (?11,?12,?13) THEN m.write_refused ELSE 0 END,"
                                     " COALESCE(m.write_refused_ms,0)"
                                     " FROM media m JOIN temp.risk_groups r WHERE (?3=0 OR r.source_id=?3)"
                                     " AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id)"
                                     " AND " HELPS
                                     /* Of drives that help as much, a plugged-in one
                                      * first (critique 0.25.0, 38). */
                                     " GROUP BY m.id ORDER BY 6 DESC, 7 DESC, 5 DESC, m.label COLLATE NOCASE",
                        t.copies, source_id, &q);
    if (!q) return bd_rows_failed(cat, reads, "work out which drive helps");
    help_row *rows = NULL;
    size_t n = 0, cap = 0;
    for (; more; more = bd_row(cat, q)) {
        if (n == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            help_row *p = realloc(rows, ncap * sizeof(*p));
            if (!p) break;
            rows = p;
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
    int more = risk_begin(cat,
                                     "WITH h AS (SELECT m.id AS id, m.label AS label,"
                                     "  COALESCE((SELECT uc.why=3 FROM temp.uncounted uc WHERE uc.media_id=m.id),0) AS chk,"
                                     "  EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) AS plugged"
                                     "  FROM media m WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0"
                                     "  AND NOT EXISTS(SELECT 1 FROM temp.uncounted uc WHERE uc.media_id=m.id AND uc.why<>3)"
                                     "  AND NOT EXISTS(SELECT 1 FROM media_test mt WHERE mt.media_id=m.id AND mt.result='failed')"
                                     "  AND (EXISTS(SELECT 1 FROM temp.uncounted uc WHERE uc.media_id=m.id)"
                                     "   OR EXISTS(SELECT 1 FROM media_test mt WHERE mt.media_id=m.id AND mt.seed IS NOT NULL"
                                     "    AND COALESCE(mt.written_bytes,0)>0)))"
                                     " SELECT h.id, h.label, h.plugged, h.chk, SUM(r.files) FROM h JOIN temp.risk_groups r WHERE r.oo=0"
                                     " AND (?3=0 OR r.source_id=?3)"
                                     " AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id)"
                                     " AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=h.id AND sd.source_id=r.source_id)"
                                     " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=r.v AND c.state='ok'"
                                     "  AND ((c.media_id=h.id AND h.chk=0) OR (" BD_SQL_COUNTS("c") " AND " BD_SQL_DISK("c.media_id")
                                     "=" BD_SQL_DISK("h.id") ")))"
                                     " AND (r.cp<?1 OR NOT EXISTS(SELECT 1 FROM copies c JOIN media m2 ON m2.id=c.media_id"
                                     "  JOIN media m3 ON m3.id=h.id WHERE c.version_id=r.v AND c.state='ok' AND " BD_SQL_COUNTS("c")
                                     "  AND " PLACE("m2") "=" PLACE("m3") "))"
                                     " GROUP BY h.id ORDER BY 5 DESC, 3 DESC, h.label COLLATE NOCASE",
                        t.copies, source_id, &q);
    if (!q) return bd_rows_failed(cat, reads, "work out which drive would help");
    for (; more; more = bd_row(cat, q)) {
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
    int64_t own = bd_own_begin(cat);
    int made = bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS help_room(media_id INTEGER PRIMARY KEY, room INTEGER, holes INTEGER,"
                            " sealed INTEGER);"
                            "DELETE FROM temp.help_room");
    bd_own_end(cat, own);
    if (made != 0) return bd_fail_db(cat, "work out which drives have room");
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
            own = bd_own_begin(cat);
            sqlite3_step(ins);
            bd_own_end(cat, own);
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
     * alone where holes are kept (critique 0.26.0, 37). The drives that
     * help are asked for once for all files alike; the room, for each.
     * lvl: 2 a drive that helps has the room, 1 one helps, 0 none. */
    bd_db_lock(cat);
    q = NULL;
    made = -1;
    if (bd_survey_get(cat)) {
        own = bd_own_begin(cat);
        if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS risk_helps(g INTEGER NOT NULL, media_id INTEGER NOT NULL,"
                         " PRIMARY KEY(g, media_id)) WITHOUT ROWID; DELETE FROM temp.risk_helps") == 0 &&
            sqlite3_prepare_v2(cat->db, "INSERT INTO temp.risk_helps SELECT r.g, m.id FROM temp.risk_groups r JOIN media m"
                                        " WHERE m.id IN (SELECT media_id FROM temp.help_room) AND " HELPS,
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int(q, 1, t.copies);
            if (sqlite3_step(q) == SQLITE_DONE) made = 0;
        }
        sqlite3_finalize(q);
        bd_own_end(cat, own);
    }
    int more = made == 0 && risk_begin(cat,
                           "WITH e AS MATERIALIZED (SELECT k.size AS size, COALESCE((SELECT MAX(CASE WHEN hr.room IS NULL"
                           "   OR hr.room>=k.size - CASE WHEN hr.holes AND NOT hr.sealed"
                           "   AND NOT EXISTS(SELECT 1 FROM nodes r WHERE r.id=k.id AND " BD_SQL_MARKED("encrypt_paths", "r") ")"
                           "   THEN COALESCE((SELECT tr.size-tr.data_bytes"
                           "   FROM file_traits tr WHERE tr.node_id=k.id AND tr.size=k.size AND tr.data_bytes IS NOT NULL"
                           "   AND tr.size-tr.data_bytes>=" BD_HOLES_MIN_SQL "),0) ELSE 0 END THEN 2 ELSE 1 END)"
                           "  FROM temp.risk_helps rh JOIN temp.help_room hr ON hr.media_id=rh.media_id WHERE rh.g=k.g),0) AS lvl"
                           " FROM temp.risk_files k WHERE k.oo=0 AND (?3=0 OR k.source_id=?3)"
                           "  AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=k.source_id))"
                           " SELECT COALESCE(SUM(lvl=0),0), COALESCE(SUM(lvl=1),0),"
                           " COALESCE(SUM(CASE WHEN lvl=1 THEN size ELSE 0 END),0) FROM e",
                                                   t.copies, source_id, &q);
    bd_db_unlock(cat);
    if (made != 0 || !q) return bd_fail_db(cat, "work out which files no drive can take");
    if (more) {
        out->files_no_drive = sqlite3_column_int64(q, 0);
        out->files_no_room = sqlite3_column_int64(q, 1);
        out->bytes_no_room = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    /* Those no drive can help until a scan reads them (critique 0.26.0,
     * 1 and 25), or until the cloud brings them here. */
    more = risk_begin(cat,
                           "SELECT COALESCE(SUM(CASE WHEN oo>2 THEN files ELSE 0 END),0), COALESCE(SUM(CASE WHEN oo IN (1,2) THEN files ELSE 0 END),0)"
                           " FROM temp.risk_groups r WHERE (?3=0 OR r.source_id=?3)"
                           " AND NOT EXISTS(SELECT 1 FROM temp.pv_out lo WHERE lo.source_id=r.source_id)",
                    t.copies, source_id, &q);
    if (!q) return bd_rows_failed(cat, reads, "work out which files no drive can take");
    if (more) {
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
