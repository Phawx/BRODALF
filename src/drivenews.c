/* The newest news about a drive.
 *
 * Two copies of one database part when the PC is lost and an older copy is
 * recovered, or when two PCs use it. Each then learns things of the drives that the
 * other does not: that a disk was found emptied, that the drive is well again, that it
 * is lost, or was found. One rule joins them, whichever of the two is the newer copy:
 * of each thing, what was seen or said last holds, and the drive itself, plugged in,
 * ends what was supposed of its disk before.
 *
 *   thing                        when it was so                        what ends it
 *   wiped                        media.wiped_ms                        the drive seen later
 *   disks that look like it      first met, in the list of them        the drive seen later
 *   moved, perhaps wiped         "stood_moved" (not taken over)        the drive seen later
 *   lost, broken                 "stood_lost"                          said later; seen here later (lost)
 *   hit, read errors, in doubt   "stood_hit", "_read", "_doubt"        changed later (never a doubt of here)
 *   failing, its health data     media.last_seen_ms                    read later
 *   set up again                 the job "wiped"                       -
 *
 * The times of what media.standing says are kept by a trigger, so that whoever writes
 * it writes them too: settings "<name>:<drive>". A database from before 0.29.1 has none,
 * and then the day the drive was last seen, or given up, stands in.
 *
 * bd_drive_news_join does it for one drive in the two copies as takein.c joins them;
 * bd_drives_news only asks, of a copy that is not attached, whether it would change
 * anything: a copy of the database that knows of no new file may know that. See
 * docs/DESIGN.md, "The newest news about a drive". */
#include "disks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LOST_IS, HIT_IS, READ_IS, DOUBT_IS, MOVED_IS, N_TIMES };
static const struct { const char *key; int bits; } TIMES[N_TIMES] = {
    {"stood_lost", BD_STAND_LOST | BD_STAND_BROKEN},
    {"stood_hit", BD_STAND_HIT},
    {"stood_read", BD_STAND_READ_ERRORS},
    {"stood_doubt", BD_STAND_DOUBT},
    {"stood_moved", BD_STAND_MOVED | BD_STAND_MAYBE_WIPED},
};

/* ---- When it changed ------------------------------------------------------- */

/* NULL: what is written now is no news (rows that change places, what comes from another copy). */
static void stand_now_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    bd_catalog *cat = sqlite3_user_data(ctx);
    (void)argc;
    (void)argv;
    if (!cat->stand_quiet) sqlite3_result_int64(ctx, bd_now_ms());
}

int bd_drive_times_sql(bd_catalog *cat)
{
    char sql[900];
    int n = snprintf(sql, sizeof(sql), "CREATE TEMP TRIGGER IF NOT EXISTS stood AFTER UPDATE OF standing ON main.media WHEN NEW.standing<>OLD.standing AND stand_now() IS NOT NULL BEGIN"
                                       " INSERT OR REPLACE INTO settings(key, value) SELECT g.column1||':'||NEW.id, CAST(stand_now() AS TEXT) FROM (VALUES ");
    for (int i = 0; i < N_TIMES; i++) n += snprintf(sql + n, sizeof(sql) - (size_t)n, "%s('%s',%d)", i ? "," : "", TIMES[i].key, TIMES[i].bits);
    snprintf(sql + n, sizeof(sql) - (size_t)n, ") g WHERE (NEW.standing & g.column2)<>(OLD.standing & g.column2); END");
    return sqlite3_create_function_v2(cat->db, "stand_now", 0, SQLITE_UTF8 | SQLITE_INNOCUOUS, cat, stand_now_fn, NULL, NULL, NULL) != SQLITE_OK ? -1 : bd_exec(cat, sql);
}

/* ---- One drive in one copy ------------------------------------------------- */

typedef struct {
    int standing, has_disk, other; /* other: a disk that the drive was on */
    int64_t id, seen, wiped, retired, at[N_TIMES];
    bd_disk_ident is;
    char *alike;
} drive_side;

static void side_free(drive_side *d)
{
    free(d->alike);
    memset(d, 0, sizeof(*d));
}

static char *setting_of(sqlite3 *db, const char *schema, const char *name, int64_t id)
{
    char sql[160];
    sqlite3_stmt *q;
    char *v = NULL;
    snprintf(sql, sizeof(sql), "SELECT value FROM %s.settings WHERE key='%s:%lld'", schema, name, (long long)id);
    if (sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) return NULL;
    if (sqlite3_step(q) == SQLITE_ROW) v = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return v;
}

/* 1, 0 no such drive, -1. */
static int side_read(sqlite3 *db, const char *schema, int64_t id, drive_side *d)
{
    char sql[500];
    sqlite3_stmt *q;
    memset(d, 0, sizeof(*d));
    snprintf(sql, sizeof(sql), "SELECT m.standing, COALESCE(m.last_seen_ms,0), COALESCE(m.wiped_ms,0), COALESCE(m.retired_ms,0), h.media_id IS NOT NULL, m.secondary,"
                               " h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes FROM %s.media m LEFT JOIN %s.media_hardware h ON h.media_id=m.id WHERE m.id=?", schema, schema);
    if (sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, id);
    int got = sqlite3_step(q) == SQLITE_ROW;
    if (got) {
        d->id = id;
        d->standing = sqlite3_column_int(q, 0);
        d->seen = sqlite3_column_int64(q, 1);
        d->wiped = sqlite3_column_int64(q, 2);
        d->retired = sqlite3_column_int64(q, 3);
        d->has_disk = sqlite3_column_int(q, 4);
        d->other = sqlite3_column_int(q, 5) != 0;
        bd_disk_ident_col(q, 6, &d->is);
    }
    if (sqlite3_finalize(q) != SQLITE_OK) return -1;
    if (!got) return 0;
    for (int i = 0; i < N_TIMES; i++) {
        char *v = setting_of(db, schema, TIMES[i].key, id);
        d->at[i] = v ? strtoll(v, NULL, 10) : 0;
        free(v);
        /* From before the times were kept. */
        if (!d->at[i] && (d->standing & TIMES[i].bits)) d->at[i] = i == LOST_IS && d->retired ? d->retired : d->seen ? d->seen : 1;
    }
    if (!(d->standing & BD_STAND_WIPED)) d->wiped = 0;
    else if (!d->wiped) d->wiped = d->seen + 1;
    d->alike = setting_of(db, schema, "alike_disks", id);
    return 1;
}

/* ---- The two as one --------------------------------------------------------- */

static int take(bd_catalog *cat, int64_t m, int set, int clear, int64_t wiped, int lost, int64_t retired)
{
    char sql[400];
    snprintf(sql, sizeof(sql), "UPDATE main.media SET standing=(standing & ~%d) | %d, wiped_ms=NULLIF(%lld,0), retired_ms=CASE WHEN %d THEN NULLIF(%lld,0) ELSE retired_ms END%s WHERE id=%lld", clear, set,
             (long long)wiped, lost, (long long)retired, clear & BD_STAND_MOVED ? ", seen_at=NULL, belongs_at=NULL" : "", (long long)m);
    if (bd_exec(cat, sql) != 0) return -1;
    return set & (BD_STAND_LOST | BD_STAND_BROKEN | BD_STAND_WIPED) ? bd_given_copies_told(cat) : 0;
}

static int join(bd_catalog *cat, int64_t m, const drive_side *h, const drive_side *t, int write)
{
    char *root = bd_connected_root(cat, m);
    int here = root != NULL, set = 0, clear = 0, lost = 0, rc = 0;
    free(root);
    int64_t wiped = h->wiped;
    /* What was found of its disk while it was away. */
    if (!here) {
        if (wiped && t->seen > wiped) wiped = 0;
        if (t->wiped > wiped && t->wiped > h->seen && t->wiped > t->seen) wiped = t->wiped;
        if (wiped && !h->wiped) set |= BD_STAND_WIPED;
        if (!wiped && h->wiped) clear |= BD_STAND_WIPED;
        if (t->seen > h->at[MOVED_IS]) clear |= h->standing & TIMES[MOVED_IS].bits;
        if (wiped) clear |= h->standing & TIMES[MOVED_IS].bits;
        if (t->seen > h->seen && t->has_disk) {
            set |= t->standing & ~h->standing & BD_STAND_FAILING;
            clear |= h->standing & ~t->standing & BD_STAND_FAILING;
        }
    }
    /* What was said of it, and what a check found. */
    for (int i = 0; i < N_TIMES && !rc; i++) {
        if (i == MOVED_IS || t->at[i] <= h->at[i]) continue;
        int mine = h->standing & TIMES[i].bits, theirs = t->standing & TIMES[i].bits;
        if (i == LOST_IS && (theirs & BD_STAND_LOST) && (here || h->seen > t->at[i])) continue;
        if (i == DOUBT_IS) {
            if (!theirs) continue;
            theirs |= mine;
        }
        set |= theirs & ~mine;
        clear |= mine & ~theirs;
        if (i == LOST_IS && mine != theirs) lost = 1;
        if (write) {
            char key[48], at[32];
            snprintf(key, sizeof(key), "%s:%lld", TIMES[i].key, (long long)m);
            snprintf(at, sizeof(at), "%lld", (long long)t->at[i]);
            bd_setting_set(cat, key, at);
        }
    }
    int news = set || clear;
    /* Its health, and what the disk says of itself, as it was read last. */
    if (write && !here && t->seen > h->seen && t->has_disk && bd_disk_compare(&h->is, &t->is, 1) != BD_DISK_OTHER) {
        char sql[500];
        snprintf(sql, sizeof(sql), "INSERT OR REPLACE INTO main.media_hardware SELECT %lld, h.read_ms, h.vendor, h.model, h.serial, h.firmware, h.bus, h.disk_bytes, h.volume_name, h.volume_serial, h.filesystem,"
                                   " h.smart, h.health, h.temperature_c, h.power_on_hours, h.power_cycles, h.reallocated, h.pending, h.uncorrectable, h.percent_used, h.note, h.table_id"
                                   " FROM theirs.media_hardware h WHERE h.media_id=%lld", (long long)m, (long long)t->id);
        if (bd_exec(cat, sql) != 0) return -1;
    }
    if (write && (news || wiped != h->wiped)) rc = take(cat, m, set, clear, wiped, lost, t->standing & TIMES[LOST_IS].bits ? t->retired : 0);
    /* After it: a drive that is wiped, or moved, is not asked about. */
    if (!rc && (h->alike || t->alike) && !h->other) news |= bd_alike_join(cat, m, here ? INT64_MAX : h->seen, t->alike, &t->is, t->seen, write);
    return rc ? -1 : news;
}

int bd_drive_news_join(bd_catalog *cat, int64_t here, int64_t there)
{
    drive_side h, t;
    int rc = side_read(cat->db, "main", here, &h);
    if (rc == 1) rc = side_read(cat->db, "theirs", there, &t);
    else memset(&t, 0, sizeof(t));
    if (rc == 1) {
        cat->stand_quiet++;
        rc = join(cat, here, &h, &t, 1) < 0 ? -1 : 0;
        cat->stand_quiet--;
    }
    side_free(&h);
    side_free(&t);
    return rc < 0 ? -1 : 0;
}

/* ---- Is there any? ---------------------------------------------------------- */

static int64_t number(sqlite3 *db, const char *sql, int64_t a, const char *text)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (text) sqlite3_bind_text(q, 1, text, -1, SQLITE_STATIC);
    else sqlite3_bind_int64(q, 1, a);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

#define NEWS(c) "MAX(" c ".written_ms, COALESCE(" c ".last_quick_check_ms,0), COALESCE(" c ".last_full_check_ms,0))"

/* A copy that was found gone or damaged there, later than it was found good here. */
static int copies_worse(bd_catalog *cat, sqlite3 *theirs, int64_t here, int64_t there)
{
    sqlite3_stmt *q, *c;
    int rc = SQLITE_DONE, worse = 0;
    if (sqlite3_prepare_v2(theirs, "SELECT x.path_on_media, v.hash, " NEWS("x") " FROM copies x JOIN versions v ON v.id=x.version_id WHERE x.media_id=?1 AND x.state<>'ok'"
                                   " AND (x.last_quick_check_ms IS NOT NULL OR x.last_full_check_ms IS NOT NULL)", -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id WHERE c.media_id=?1 AND c.path_on_media=?2 AND v.hash=?3 AND c.state='ok' AND " NEWS("c") "<=?4", -1, &c,
                           NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    sqlite3_bind_int64(q, 1, there);
    while (!worse && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        sqlite3_reset(c);
        sqlite3_bind_int64(c, 1, here);
        for (int i = 0; i < 3; i++) sqlite3_bind_value(c, i + 2, sqlite3_column_value(q, i));
        worse = sqlite3_step(c) == SQLITE_ROW;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(c);
    return worse || rc == SQLITE_DONE ? worse : -1;
}

int bd_drives_news(bd_catalog *cat, sqlite3 *theirs)
{
    sqlite3_stmt *q;
    int news = 0, rc = SQLITE_ERROR;
    if (sqlite3_prepare_v2(theirs, "SELECT x.id, x.uuid FROM media x WHERE x.secondary=0 ORDER BY x.id", -1, &q, NULL) != SQLITE_OK) return -1;
    while (!news && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t there = sqlite3_column_int64(q, 0), here = number(cat->db, "SELECT id FROM media WHERE uuid=?1 COLLATE NOCASE AND secondary=0", 0, (const char *)sqlite3_column_text(q, 1));
        if (here <= 0) continue;
        /* Set up again there. */
        sqlite3_stmt *j;
        if (sqlite3_prepare_v2(theirs, "SELECT uid FROM jobs WHERE kind='wiped' AND media_id=?1 ORDER BY id DESC LIMIT 1", -1, &j, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(j, 1, there);
            if (sqlite3_step(j) == SQLITE_ROW) news = number(cat->db, "SELECT EXISTS(SELECT 1 FROM jobs WHERE uid=?1)", sqlite3_column_int64(j, 0), NULL) == 0;
            sqlite3_finalize(j);
        }
        if (news) break;
        drive_side h, t;
        int ok = side_read(cat->db, "main", here, &h);
        if (ok == 1) ok = side_read(theirs, "main", there, &t);
        else memset(&t, 0, sizeof(t));
        /* Set up again here, and not known there: what it says is of the same drive. */
        if (ok == 1 && t.seen < number(cat->db, "SELECT MAX(started_ms) FROM jobs WHERE kind='wiped' AND media_id=?1", here, NULL)) {
            t.is = h.is;
            t.standing &= ~BD_STAND_DOUBT;
        }
        /* On two disks: what each knows is of its own (otherdisk.c). */
        if (ok == 1 && bd_disk_compare(&h.is, &t.is, 1) != BD_DISK_OTHER) {
            news = join(cat, here, &h, &t, 0);
            if (!news) news = copies_worse(cat, theirs, here, there);
        }
        side_free(&h);
        side_free(&t);
    }
    sqlite3_finalize(q);
    return news ? news : rc == SQLITE_DONE ? 0 : -1;
}
