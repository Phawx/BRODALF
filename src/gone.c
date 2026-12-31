/* What is said to be gone, or to be on other drives too, only when that is certain.
 *
 * Three things a person acts on by giving a disk away, or a file up:
 *   - "no good copy left" of an older version or a deleted file. The copies
 *     recorded say where it was put. It may be where nothing was recorded: a
 *     drive that another one's files were copied to by hand, one that another
 *     copy of this database was used with. So each version that lost its last
 *     good copy gets a number in gone_versions, and each drive that is there
 *     after that is gone through for it (unlisted.c) as it is plugged in:
 *     media.gone_looked is the number up to which it was. Until every drive
 *     was, it is said which were not (bd_gone_places).
 *   - "what was on it is on your drives too", of another disk of a drive
 *     (otherdisk.c). It holds only as long as nobody else used that disk:
 *     media.known says that all that was on it was known here when it was
 *     plugged in last. That ends when the database is recovered from a copy,
 *     and when another copy of it is met that went on by itself, whose PC may
 *     have had the disk since; until the disk is plugged in here again.
 *   - files in a drive's folder that no list names: more of them, or fewer, than
 *     when it was gone through last (media.strays), and it is gone through
 *     again.
 * docs/DESIGN.md, "What is said to be gone". */
#include "disks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int64_t number(bd_catalog *cat, const char *sql, int64_t a, int64_t b)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_bind_parameter_count(q) > 0) sqlite3_bind_int64(q, 1, a);
    if (sqlite3_bind_parameter_count(q) > 1) sqlite3_bind_int64(q, 2, b);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static int run(bd_catalog *cat, const char *sql, int64_t a, int64_t b)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) return -1;
    if (sqlite3_bind_parameter_count(u) > 0) sqlite3_bind_int64(u, 1, a);
    if (sqlite3_bind_parameter_count(u) > 1) sqlite3_bind_int64(u, 2, b);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    return rc == SQLITE_DONE || rc == SQLITE_ROW ? 0 : -1;
}

/* ---- versions no good copy is known of ----------------------------------- */

/* Of a file of this kind, a version has no good copy that a restore can take,
 * and no backup writes it again: an older one, or any of a file not on this PC. */
static int kind_lost(const bd_pass *w, const bd_held *h)
{
    const bd_pass_file *f = &h->f;
    if (f->deleted && !f->n_copies && f->cur_taken) return 1;
    for (int i = 0, k; i < f->n_copies; i = k) {
        int good = 0;
        for (k = i; k < f->n_copies && f->copies[k].version_id == f->copies[i].version_id; k++) {
            const bd_pass_drive *d = f->copies[k].ok && f->copies[k].drive >= 0 ? bd_pass_drive_at(w, f->copies[k].drive) : NULL;
            good |= d && (!d->gone || d->connected);
        }
        if (!good && f->copies[i].drive >= 0 && (f->deleted || f->copies[i].version_id != f->current)) return 1;
    }
    return f->deleted && f->cur_taken && !f->cur_ok;
}

void bd_gone_note(bd_catalog *cat)
{
    if (!cat || !cat->db || cat->read_only || cat->jobs_open || !sqlite3_get_autocommit(cat->db)) return;
    bd_looked_begin(cat);
    bd_db_lock(cat);
    int64_t before = cat->changes;
    int any = number(cat, "SELECT EXISTS(SELECT 1 FROM gone_versions)", 0, 0) != 0, rc = 0, changed = 0;
    int64_t *kinds = NULL;
    size_t n = 0;
    bd_facts *t = bd_facts_get(cat);
    if (t) {
        const bd_pass *w = bd_facts_drives(t);
        kinds = malloc((bd_facts_count(t) + 1) * sizeof(*kinds));
        for (size_t i = 0; kinds && i < bd_facts_count(t); i++)
            if (kind_lost(w, bd_facts_at(t, i))) kinds[n++] = bd_facts_at(t, i)->kind;
        bd_facts_done(cat, t);
    }
    if (kinds && (n || any)) {
        int own = bd_txn_begin(cat);
        sqlite3_stmt *q = NULL;
        rc = own < 0 || bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS gone_now(version_id INTEGER PRIMARY KEY); DELETE FROM temp.gone_now") != 0 ||
                     sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.gone_now SELECT v.id FROM nodes n INDEXED BY nodes_kind CROSS JOIN versions v ON v.node_id=n.id"
                                                 " WHERE n.kind=?1 AND (n.deleted<>0 OR v.id<>COALESCE(n.current_version_id,0))"
                                                 " AND (v.taken_job IS NOT NULL OR EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id))"
                                                 " AND NOT EXISTS(SELECT 1 FROM copies c JOIN media m ON m.id=c.media_id WHERE c.version_id=v.id AND c.state='ok'"
                                                 "  AND (NOT drive_gone(m.standing) OR EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)))",
                                        -1, &q, NULL) != SQLITE_OK
                 ? -1
                 : 0;
        for (size_t i = 0; i < n && !rc; i++) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, kinds[i]);
            rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
        }
        sqlite3_finalize(q);
        if (!rc) {
            changed = number(cat, "SELECT EXISTS(SELECT 1 FROM gone_versions WHERE version_id NOT IN (SELECT version_id FROM temp.gone_now))"
                                  " OR EXISTS(SELECT 1 FROM temp.gone_now WHERE version_id NOT IN (SELECT version_id FROM gone_versions))", 0, 0) != 0;
            /* The numbers go on where the highest that any drive was gone through for is. */
            if (changed)
                rc = run(cat, "INSERT INTO gone_versions(version_id, seq) SELECT version_id, 1+MAX((SELECT COALESCE(MAX(seq),0) FROM gone_versions), (SELECT COALESCE(MAX(gone_looked),0) FROM media))"
                              " FROM temp.gone_now WHERE version_id NOT IN (SELECT version_id FROM gone_versions)", 0, 0) != 0 ||
                     run(cat, "DELETE FROM gone_versions WHERE version_id NOT IN (SELECT version_id FROM temp.gone_now)", 0, 0) != 0
                         ? -1
                         : 0;
        }
        if (own >= 0) bd_txn_end(cat, own, rc == 0);
    }
    free(kinds);
    if (!changed || rc || !cat->reading) bd_catalog_noted(cat, before);
    bd_db_unlock(cat);
    bd_looked_end(cat);
    cat->gone_noted = rc ? 0 : cat->changes + 1;
}

int bd_gone_due(bd_catalog *cat, int64_t media_id)
{
    return number(cat, "SELECT EXISTS(SELECT 1 FROM gone_versions g, media m WHERE m.id=?1 AND m.retired_ms IS NULL AND g.seq>m.gone_looked)", media_id, 0) != 0;
}

void bd_gone_looked(bd_catalog *cat, int64_t media_id)
{
    if (bd_gone_due(cat, media_id)) run(cat, "UPDATE media SET gone_looked=(SELECT MAX(seq) FROM gone_versions) WHERE id=?1", media_id, 0);
}

/* A drive that has files no list names, or may have: what nobody can be told is not
 * on it. The files of another disk are known only as long as media.known says so. */
#define NOT_LOOKED(m, seq)                                                                                                  \
    m ".retired_ms IS NULL AND NOT drive_gone(" m ".standing) AND (" m ".gone_looked<" seq " OR (" m ".secondary=" BD_STR(BD_OTHER_DISK) \
    " AND NOT " m ".known) OR EXISTS(SELECT 1 FROM settings ks WHERE ks.key='unlisted_due:'||" m ".id))"

static int names(bd_catalog *cat, sqlite3_stmt *q, char *out, size_t cap)
{
    int n = 0;
    size_t len = 0;
    if (cap) out[0] = '\0';
    while (bd_row(cat, q)) {
        if (cap && len + 1 < cap && n < 6) len += (size_t)snprintf(out + len, cap - len, "%s\"%s\"", n ? ", " : "", (const char *)sqlite3_column_text(q, 0));
        else if (cap && len + 6 < cap && n == 6) snprintf(out + len, cap - len, ", ...");
        n++;
    }
    sqlite3_finalize(q);
    return n;
}

int bd_gone_places(bd_catalog *cat, int64_t node_id, char *out, size_t cap)
{
    sqlite3_stmt *q;
    if (cap) out[0] = '\0';
    if (!cat || !cat->db) return 0;
    /* Of all of them: those found to be gone since are among them. */
    if (!node_id && cat->gone_noted != cat->changes + 1) bd_gone_note(cat);
    /* A version with no number is one that was found to be gone just now. */
    if (sqlite3_prepare_v2(cat->db, "SELECT m.label FROM media m WHERE " NOT_LOOKED("m", "(SELECT CASE WHEN ?1=0 THEN COALESCE((SELECT MAX(seq) FROM gone_versions),?2)"
                                    " ELSE COALESCE((SELECT MAX(COALESCE(g.seq,9223372036854775807)) FROM nodes n JOIN versions v ON v.id=n.current_version_id LEFT JOIN gone_versions g ON g.version_id=v.id"
                                    "  WHERE n.id=?1),0) END)")
                                    " ORDER BY m.secondary=" BD_STR(BD_OTHER_DISK) ", m.label COLLATE NOCASE", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, node_id);
    /* A database that is only read, and none was noted in it: nothing was looked through. */
    sqlite3_bind_int64(q, 2, cat->read_only && !cat->gone_noted ? INT64_MAX : 0);
    return names(cat, q, out, cap);
}

/* ---- files no list names --------------------------------------------------- */

void bd_strays_seen(bd_catalog *cat, int64_t media_id, int64_t n)
{
    sqlite3_stmt *q;
    int64_t was = -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(strays,-1) FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) was = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    if (n == was || (n <= 0 && was < 0)) return;
    if (n > 0 && n > was && !bd_drive_stands(cat, media_id, BD_STAND_PARTLY)) {
        cat->strays_of = media_id;
        cat->strays_n = n;
    } else
        run(cat, "UPDATE media SET strays=?2 WHERE id=?1", media_id, n);
}

void bd_strays_looked(bd_catalog *cat, int64_t media_id, int64_t taken)
{
    if (cat->strays_of != media_id) return;
    run(cat, "UPDATE media SET strays=MAX(0,?2) WHERE id=?1", media_id, cat->strays_n - taken);
    cat->strays_of = 0;
}

/* ---- what is known of a disk that is away ----------------------------------- */

void bd_disks_unknown(bd_catalog *cat, int all)
{
    /* (A statement that changes nothing would count as a change.) */
    if (number(cat, "SELECT EXISTS(SELECT 1 FROM media WHERE known<>0 AND (?1 OR id NOT IN (SELECT media_id FROM temp.connected)))", all, 0) == 0) return;
    run(cat, "UPDATE media SET known=0 WHERE known<>0 AND (?1 OR id NOT IN (SELECT media_id FROM temp.connected))", all, 0);
}

void bd_disk_note_known(bd_catalog *cat, int64_t media_id)
{
    if (!cat || !cat->db || cat->read_only || number(cat, "SELECT EXISTS(SELECT 1 FROM temp.connected WHERE media_id=?1)", media_id, 0) == 0) return;
    bd_looked_begin(cat);
    int64_t before = cat->changes;
    int apart = bd_media_copy_not_held(cat, media_id);
    int known = !apart && !bd_drive_stands(cat, media_id, BD_STAND_PARTLY | BD_STAND_HIT) && !bd_media_suspect(cat, media_id, NULL, NULL) && !bd_unlisted_due(cat, media_id) && cat->strays_of != media_id &&
                !bd_media_copy_apart(cat, media_id);
    /* Another copy of the database is in use, and may have been with any disk
     * that is not here. */
    if (apart) bd_disks_unknown(cat, 0);
    if (number(cat, "SELECT known FROM media WHERE id=?1", media_id, 0) != known) run(cat, "UPDATE media SET known=?2 WHERE id=?1", media_id, known);
    if (cat->changes != before && !cat->reading) bd_catalog_noted(cat, before);
    bd_looked_end(cat);
}
