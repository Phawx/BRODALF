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

/* Which files are short of the goal follows from their kinds (facts.c), and
 * how many from those (survey.c). "older" means the file changed since its
 * last backup: no good copy of the current version anywhere, but an older
 * version has one. A cloud file edited elsewhere (nodes.cloud) has a newer
 * version than the catalog's current one, only in the cloud: it counts as
 * changed since its last backup, with no copies of that version. So does a
 * file that changed and that the scan could not read (nodes.unread; critique
 * 0.26.0, 1). Each disk with a copy is a place, so the places
 * are the copies. */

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

/* What the files short of the goal are picked by. */
typedef struct {
    int copies;
    int64_t source_id; /* 0: all */
    const int64_t *out; /* roots a backup leaves out, whose files no drive helps */
    size_t n_out;
} short_ctx;

static int is_short(void *ctx, const bd_facts *t, const bd_held *h)
{
    const short_ctx *c = ctx;
    (void)t;
    if (!h->active || h->f.deleted || h->f.cp >= c->copies || (c->source_id && h->source_id != c->source_id)) return 0;
    for (size_t i = 0; i < c->n_out; i++)
        if (c->out[i] == h->source_id) return 0;
    return 1;
}

/* The files short of the goal that a backup could help: not those of a
 * root a backup leaves out (it waits for its disk, is not found, or is held
 * back), as a backup to any drive copies none of them (critique 0.23.0,
 * U11); bd_risk_roots_away counts them. */
static int short_begin(bd_catalog *cat, int64_t source_id, short_ctx *c, int64_t **out)
{
    bd_target t;
    bd_target_get(cat, &t);
    memset(c, 0, sizeof(*c));
    int64_t n = bd_roots_left_out_ids(cat, 0, out);
    if (n < 0) return -1;
    c->copies = t.copies;
    c->source_id = source_id;
    c->out = *out;
    c->n_out = (size_t)n;
    return 0;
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

    /* Another thread may change what the kinds say: all of it is read in the
     * first step, under the database's lock (the query sorts it). */
    int more = 0;
    short_ctx c = {t->copies, source_id, NULL, 0};
    q = NULL;
    bd_db_lock(cat);
    bd_facts *f = bd_facts_get(cat);
    char *kinds = f ? bd_kinds_json(f, is_short, &c) : NULL;
    if (kinds && sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.source_id, s.name, n.rel_path, " BD_SQL_SIZE_NOW("n") ", " BD_SQL_FACT("n", BD_FACT_CP) " AS cp,"
                           " " BD_SQL_FACT("n", BD_FACT_OLDER) ", " BD_SQL_FACT("n", BD_FACT_OO) " AS oo, COALESCE(NULLIF(n.unread,0),1), "
                           " " BD_SQL_FACT("n", BD_FACT_GONE)
                           " FROM json_each(?1) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value JOIN sources s ON s.id=n.source_id"
                           " ORDER BY cp, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, kinds, -1, SQLITE_STATIC);
        more = bd_row(cat, q);
    }
    bd_facts_done(cat, f);
    bd_db_unlock(cat);
    if (!q) {
        free(kinds);
        return bd_rows_failed(cat, reads, "list files at risk");
    }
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
        info.unread = sqlite3_column_int(q, 7) < 3 ? 0 : (bd_unread_why)sqlite3_column_int(q, 8);
        info.copies_gone = !info.copies && !info.unread && !info.online_only && sqlite3_column_int(q, 9);
        if (info.copies_gone) info.older_copies = 0;
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    free(kinds);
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
                           "SELECT n.id, n.source_id, s.name, n.rel_path, " BD_SQL_SIZE_NOW("n") " AS now, n.kind, n.unread"
                           " FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n")
                           " ORDER BY now DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE, n.rel_path LIMIT ?1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the largest files");
    bd_facts *t = bd_facts_get(cat);
    if (!t) {
        sqlite3_finalize(q);
        return bd_rows_failed(cat, reads, "list the largest files");
    }
    sqlite3_bind_int(q, 1, limit);
    while (bd_row(cat, q)) {
        bd_risk_info info;
        const bd_held *h = bd_held_get(t, sqlite3_column_int64(q, 5));
        if (!h) continue; /* changed meanwhile, by another thread */
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.copies = info.places = h->f.cp;
        info.older_copies = h->f.older_only;
        info.copies_gone = !h->f.cp && !h->f.oo && h->f.copies_gone;
        if (info.copies_gone) info.older_copies = 0;
        info.online_only = h->f.online;
        info.unread = h->f.oo < 3 ? 0 : sqlite3_column_int(q, 6) ? (bd_unread_why)sqlite3_column_int(q, 6) : 1;
        if (fn(ctx, &info) != 0) break;
    }
    bd_facts_done(cat, t);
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
                           " FROM kinds k CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=k.id JOIN sources s ON s.id=n.source_id AND s.active=1"
                           " LEFT JOIN versions cv ON cv.id=n.current_version_id"
                           " JOIN versions v ON v.node_id=n.id AND v.id IS NOT n.current_version_id"
                           /* Not on a drive marked lost or broken (critique
                            * 0.26.0, 52). */
                           " JOIN copies c ON c.version_id=v.id AND c.state<>'missing'"
                           " AND NOT EXISTS(SELECT 1 FROM media lm WHERE lm.id=c.media_id AND lm.retired_ms IS NOT NULL)"
                           " WHERE k.older<>'' AND n.is_dir=0 AND n.deleted=0"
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

/* 1 when h's files already have a good copy of what they are now on drive d
 * (own: its own copies speak), or one that counts on d's disk. */
static int disk_has(const bd_pass *w, const bd_pass_drive *d, const bd_held *h, int own)
{
    for (int i = 0; i < h->f.n_copies; i++) {
        const bd_pass_copy *c = &h->f.copies[i];
        if (!c->ok || c->drive < 0 || c->version_id != h->f.current) continue;
        const bd_pass_drive *on = bd_pass_drive_at(w, c->drive);
        if ((own && on->id == d->id) || (bd_pass_counts(w, &h->f, c) && on->disk == d->disk)) return 1;
    }
    return 0;
}

/* Would a backup to drive d help h's files, which are short of copies: d is
 * a drive not marked lost or broken, not an extra place, whose copies count
 * (not failing, its ID not on two disks; not on the disk of their root),
 * with no drive test holding backups off it; and neither it nor another
 * drive on its physical disk holds a good copy of their current version
 * yet. A file no copy can be of as it is now (oo) no drive helps. */
static int helps(const bd_pass *w, const bd_pass_drive *d, const bd_held *h)
{
    return !d->retired && !d->secondary && !d->other && !d->uncounted && !d->test && h->f.oo == 0 &&
           !bd_pass_same_disk(w, d->id, h->source_id) && !disk_has(w, d, h, 1);
}

/* Would it, but for what holds the drive back: a check of all its copies
 * (uncounted 3), or test data on it that waits to be read back.
 * After a check its own copies count again, so they do not speak against
 * it. */
static int held_back(const bd_pass_drive *d)
{
    return !d->retired && !d->secondary && !d->other && (!d->uncounted || d->uncounted == 3) && d->test != 1 && (d->uncounted || d->test);
}

static int would_help(const bd_pass *w, const bd_pass_drive *d, const bd_held *h)
{
    return h->f.oo == 0 && !bd_pass_same_disk(w, d->id, h->source_id) && !disk_has(w, d, h, d->uncounted != 3);
}

/* One drive that may help, read from the query before it is weighed (the
 * weighing reads the database again). */
typedef struct {
    bd_risk_help h;
    char *label, *location;
    int plugged; /* free_bytes read now */
    int order;   /* as the query gives them: by name last */
} help_row;

/* As the list is given and bd_suggest_drive picks: the drive that leaves
 * the fewest files short first, then one with room for all it helps, then
 * a plugged-in one (critique 0.25.0, 38, and what was left of it); one that
 * gives read errors after those, and one that could not be written to last. */
static int cmp_help(const void *a, const void *b)
{
    const help_row *x = a, *y = b;
    if (!x->h.write_refused != !y->h.write_refused) return x->h.write_refused ? 1 : -1;
    if (x->h.read_errors != y->h.read_errors) return x->h.read_errors ? 1 : -1;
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
    sqlite3_stmt *q;
    short_ctx sc;
    int64_t *out;
    if (short_begin(cat, source_id, &sc, &out) != 0) return bd_rows_failed(cat, reads, "list the backup roots left out");
    bd_facts *facts = bd_facts_get(cat);
    if (!facts || sqlite3_prepare_v2(cat->db,
                                     "SELECT m.id, m.label, COALESCE(m.location,''),"
                                     " EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id),"
                                     " m.free_bytes, COALESCE(m.total_bytes,0),"
                                     " (SELECT MAX(l.at_ms) FROM space_log l WHERE l.media_id=m.id),"
                                     " (SELECT k.root FROM temp.connected k WHERE k.media_id=m.id), m.last_root,"
                                     " CASE WHEN m.write_refused IN (?11,?12,?13) THEN m.write_refused ELSE 0 END,"
                                     " COALESCE(m.write_refused_ms,0), drive_read_errors(m.standing)"
                                     " FROM media m ORDER BY m.label COLLATE NOCASE",
                                     -1, &q, NULL) != SQLITE_OK) {
        bd_facts_done(cat, facts);
        free(out);
        return bd_rows_failed(cat, reads, "work out which drive helps");
    }
    sqlite3_bind_int(q, 11, EROFS);
    sqlite3_bind_int(q, 12, EACCES);
    sqlite3_bind_int(q, 13, EPERM);
    const bd_pass *drives = bd_facts_drives(facts);
    help_row *rows = NULL;
    size_t n = 0, cap = 0;
    while (bd_row(cat, q)) {
        int di = bd_pass_drive_index(drives, sqlite3_column_int64(q, 0));
        int64_t files = 0, bytes = 0;
        for (size_t i = 0; di >= 0 && i < bd_facts_count(facts); i++) {
            const bd_held *h = bd_facts_at(facts, i);
            if (!is_short(&sc, facts, h) || !helps(drives, bd_pass_drive_at(drives, di), h)) continue;
            files += h->f.files;
            bytes += h->f.bytes_now;
        }
        if (!files) continue;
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
        w->location = bd_strdup((const char *)sqlite3_column_text(q, 2));
        h->connected = sqlite3_column_int(q, 3);
        h->files = files;
        h->bytes = bytes;
        h->free_bytes = sqlite3_column_type(q, 4) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 4);
        h->space_ms = sqlite3_column_type(q, 6) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 6);
        const char *root = (const char *)sqlite3_column_text(q, 7);
        const char *last = (const char *)sqlite3_column_text(q, 8);
        h->write_refused = sqlite3_column_int(q, 9);
        h->write_refused_ms = sqlite3_column_int64(q, 10);
        h->read_errors = sqlite3_column_int(q, 11);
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
    bd_facts_done(cat, facts);
    free(out);
    int64_t setting = bd_reserve_bytes(cat);
    bd_status st = BD_OK;
    for (size_t i = 0; i < n; i++) {
        help_row *w = &rows[i];
        bd_risk_help *h = &w->h;
        h->label = w->label ? w->label : "";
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
        free(rows[i].location);
    }
    free(rows);
    return bd_rows_ok(cat, reads, BD_OK);
}

typedef struct {
    bd_risk_help best;
    int have;
    char label[256], location[256];
} suggest_ctx;

static int take_suggestion(suggest_ctx *s, const bd_risk_help *h)
{
    s->best = *h;
    s->have = 1;
    snprintf(s->label, sizeof(s->label), "%s", h->label ? h->label : "");
    snprintf(s->location, sizeof(s->location), "%s", h->location ? h->location : "");
    s->best.label = s->label;
    s->best.location = s->location;
    return 0;
}

/* Rows come most helpful first (cmp_help): the first a backup can write to. */
static int suggest_cb(void *ctx, const bd_risk_help *h)
{
    suggest_ctx *s = ctx;
    /* Not a drive the last backup found read-only: backing up to it fails
     * the same way until it is made writable (critique 0.23.0, U160). Nor
     * one that gives read errors: another drive is what is needed. */
    if (h->write_refused || h->read_errors) return 0;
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

typedef struct { bd_risk_held h; int plugged; } held_row;

static int cmp_held(const void *a, const void *b)
{
    const held_row *x = a, *y = b;
    if (x->h.files != y->h.files) return x->h.files > y->h.files ? -1 : 1;
    if (x->plugged != y->plugged) return x->plugged ? -1 : 1;
    int c = sqlite3_stricmp(x->h.label, y->h.label);
    return c ? c : x->h.media_id < y->h.media_id ? -1 : x->h.media_id > y->h.media_id;
}

bd_status bd_list_risk_held_root(bd_catalog *cat, int64_t source_id, bd_risk_held_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    short_ctx sc;
    int64_t *out;
    if (short_begin(cat, source_id, &sc, &out) != 0) return bd_rows_failed(cat, reads, "list the backup roots left out");
    bd_facts *facts = bd_facts_get(cat);
    const bd_pass *w = facts ? bd_facts_drives(facts) : NULL;
    held_row *rows = w ? calloc((size_t)bd_pass_drives(w) + 1, sizeof(*rows)) : NULL;
    size_t n = 0;
    for (int k = 0; rows && k < bd_pass_drives(w); k++) {
        const bd_pass_drive *d = bd_pass_drive_at(w, k);
        int64_t files = 0;
        for (size_t i = 0; held_back(d) && i < bd_facts_count(facts); i++) {
            const bd_held *h = bd_facts_at(facts, i);
            if (is_short(&sc, facts, h) && would_help(w, d, h)) files += h->f.files;
        }
        if (!files) continue;
        bd_risk_held h = {d->id, d->label, d->connected, d->uncounted == 3, files};
        rows[n].plugged = d->connected;
        rows[n++].h = h;
    }
    if (n) qsort(rows, n, sizeof(*rows), cmp_held);
    for (size_t i = 0; i < n; i++)
        if (fn(ctx, &rows[i].h) != 0) break;
    int ok = rows != NULL;
    free(rows);
    free(out);
    bd_facts_done(cat, facts);
    return ok ? BD_OK : bd_rows_failed(cat, reads, "work out which drive would help");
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
    short_ctx sc;
    int64_t *roots;
    /* Each drive's room, as the backup weighs it; RAM disks left out. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.free_bytes, (SELECT k.root FROM temp.connected k WHERE k.media_id=m.id), m.last_root"
                           " FROM media m WHERE m.retired_ms IS NULL AND m.secondary=0",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "work out which drives have room");
    /* room: -1 no file fits, -2 a RAM disk, INT64_MAX not known */
    typedef struct { int64_t id, free_b, room; char *root, *last; int holes, sealed; } row;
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
    for (size_t i = 0; i < n; i++) {
        int64_t room = drive_room(cat, rows[i].id, rows[i].free_b, rows[i].root, rows[i].last);
        rows[i].room = room == -2 ? -2 : room == -3 ? -1 : room < 0 ? INT64_MAX : room;
        rows[i].holes = bd_drive_keeps_holes(rows[i].root);
        rows[i].sealed = bd_media_encrypted(cat, rows[i].id);
        free(rows[i].root);
        free(rows[i].last);
    }
    if (short_begin(cat, source_id, &sc, &roots) != 0) {
        free(rows);
        return bd_rows_failed(cat, reads, "list the backup roots left out");
    }
    /* The files short of the goal that no drive of yours could help, and
     * those that one could but none has the room for, each file alone
     * (with others it may fit even less), as it is stored there: its data
     * alone where holes are kept (critique 0.26.0, 37). The drives that
     * help are the same for all files of a kind; only where one of these
     * may be too big for the room are they looked at one by one. */
    bd_db_lock(cat);
    bd_facts *facts = bd_facts_get(cat);
    const bd_pass *w = facts ? bd_facts_drives(facts) : NULL;
    int bad = !facts;
    q = NULL;
    for (size_t i = 0; !bad && i < bd_facts_count(facts); i++) {
        const bd_held *h = bd_facts_at(facts, i);
        if (!is_short(&sc, facts, h)) continue;
        /* Those no drive can help until a scan reads them (critique 0.26.0,
         * 1 and 25), or until the cloud brings them here. */
        if (h->f.oo == 3 || h->f.oo == 4) out->files_unread += h->f.files;
        if (h->f.oo == 5) out->files_behind += h->f.files;
        if (h->f.oo == 1 || h->f.oo == 2) out->files_cloud += h->f.files;
        if (h->f.oo) continue;
        int64_t most = -1, most_holes = -1; /* the most room on a drive that helps, and on one that keeps holes */
        int any = 0;
        for (size_t k = 0; k < n; k++) {
            int d = bd_pass_drive_index(w, rows[k].id);
            if (rows[k].room == -2 || d < 0 || !helps(w, bd_pass_drive_at(w, d), h)) continue;
            any = 1;
            if (rows[k].room > most) most = rows[k].room;
            if (rows[k].holes && !rows[k].sealed && rows[k].room > most_holes) most_holes = rows[k].room;
        }
        if (!any) {
            out->files_no_drive += h->f.files;
            continue;
        }
        if (most >= h->f.bytes_now) continue; /* room for all of them, so for each */
        if (!q && sqlite3_prepare_v2(cat->db,
                                     "SELECT COUNT(*), COALESCE(SUM(size),0) FROM (SELECT " BD_SQL_SIZE_NOW("n") " AS size,"
                                     " CASE WHEN ?3>=0 AND NOT " BD_SQL_MARKED("encrypt_paths", "n") " THEN " BD_SQL_HOLES("n", "n.size")
                                     " ELSE 0 END AS holes FROM nodes n INDEXED BY nodes_kind WHERE n.kind=?1)"
                                     " WHERE size>?2 AND (?3<0 OR size-holes>?3)",
                                     -1, &q, NULL) != SQLITE_OK) {
            bad = 1;
            break;
        }
        sqlite3_bind_int64(q, 1, h->kind);
        sqlite3_bind_int64(q, 2, most);
        sqlite3_bind_int64(q, 3, most_holes);
        if (bd_row(cat, q)) {
            out->files_no_room += sqlite3_column_int64(q, 0);
            out->bytes_no_room += sqlite3_column_int64(q, 1);
        }
        sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    /* Drives whose copies count (for some root at least), one for each
     * physical disk, RAM disks left out: the goal asks for a copy on as
     * many of them as it asks copies. */
    int64_t *active = NULL;
    size_t n_active = 0, active_cap = 0;
    if (!bad && sqlite3_prepare_v2(cat->db, "SELECT id FROM sources WHERE active<>0", -1, &q, NULL) == SQLITE_OK) {
        while (bd_row(cat, q)) {
            if (n_active == active_cap) {
                int64_t *p = realloc(active, (active_cap = active_cap * 2 + 8) * sizeof(*p));
                if (!p) { bad = 1; break; }
                active = p;
            }
            active[n_active++] = sqlite3_column_int64(q, 0);
        }
        sqlite3_finalize(q);
    } else {
        bad = 1;
    }
    for (int d = 0; !bad && d < bd_pass_drives(w); d++) {
        const bd_pass_drive *a = bd_pass_drive_at(w, d);
        int counts = 0;
        for (size_t k = 0; k < n && !counts; k++) counts = rows[k].id == a->id && rows[k].room != -2;
        if (!counts || a->off) continue;
        counts = 0;
        for (size_t k = 0; k < n_active && !counts; k++) counts = !bd_pass_same_disk(w, a->id, active[k]);
        for (int e = 0; counts && e < d; e++) {
            /* Its disk was counted with a drive before it. */
            const bd_pass_drive *b = bd_pass_drive_at(w, e);
            if (b->disk != a->disk || b->off) continue;
            int there = 0, some = 0;
            for (size_t k = 0; k < n && !there; k++) there = rows[k].id == b->id && rows[k].room != -2;
            for (size_t k = 0; k < n_active && !some; k++) some = !bd_pass_same_disk(w, b->id, active[k]);
            if (there && some) counts = 0;
        }
        out->drives_that_count += counts;
    }
    free(active);
    free(rows);
    free(roots);
    bd_facts_done(cat, facts);
    bd_db_unlock(cat);
    if (bad) return bd_rows_failed(cat, reads, "work out which files no drive can take");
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
