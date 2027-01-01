/* Two copies of one database that each know backups the other lacks are made
 * one again: the open one takes in what the copy on a drive knows.
 *
 * That copy is unpacked among the temp files and attached as "theirs". What
 * is the same in both is known by what never changes: a job by its uid, a
 * drive by its id on the disk, a root by when it was added or its name, a
 * file by the job that found it first and where, else by where it is, its
 * contents by their checksum. All is one transaction, and nothing outside
 * the database is touched.
 *
 * What the open database says is on this PC stays so; of a root whose folder
 * no scan went through yet since the database was recovered it says nothing
 * (behind.c), and there each file is then as it was backed up last, on either
 * side: with that name, or deleted. In three steps:
 *
 *  - The jobs of theirs that this one lacks get numbers among its own: each
 *    after the ones it came after there, and beside those of here by the
 *    time. So the history (history.c) is one: how a file was after a job is
 *    what the last job until then found, on either PC.
 *  - Each file they changed: against how it was when the two last had it
 *    alike, was it changed there, here, or both? Only there: its row says
 *    how it was backed up last, and it is behind (behind.c), older here or
 *    not here. In both: this one's stays, and parted names the other. Moved
 *    or deleted there: it is where it is here, and parted says so.
 *  - Their copies on drives, what they found of the drives, and what was
 *    starred or set to be encrypted.
 *
 * lineage.c then notes their saves as held, so that no drive is asked about
 * again for them. */
#include "internal.h"
#include "disks.h"
#include "look.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- jobs ------------------------------------------------------------------ */

typedef struct { int64_t id, uid, ms, to; int changed, known, added; } job_row; /* to: its number in the end */
typedef struct { job_row *v; size_t n; } job_list;
/* A job in which files got the contents that a backup cut off had read again
 * (unlisted.c), and when that was, as the other database numbers it. */
typedef struct { int64_t job; bd_read_at at; } later_read;

typedef struct {
    bd_catalog *cat;
    job_list mine, theirs;
    later_read *read[2]; /* here, and theirs, for a backup that both know */
    size_t n_read[2];
    int64_t job; /* this one */
    int64_t drive; /* the one their copy is on, as numbered here; 0 not known */
    int may; /* a drive was not gone through yet for files that no list names: a version with no copy may be there (unlisted.c) */
    bd_take_in_stats *st;
    bd_log_fn log;
    void *log_ctx;
    struct moving *moves; /* files that get another place, all at the end (places_give) */
    size_t n_moves, cap_moves;
    sqlite3_stmt *q[40];
} taking;

enum {
    Q_T_PAST, Q_T_NODE, Q_M_PAST, Q_M_NODE, Q_FIND_ID, Q_FIND_BIRTH, Q_FIND_AT, Q_FIND_FOLD, Q_MAP_NODE, Q_MAPPED_NODE, Q_T_VERSIONS, Q_M_VERSION, Q_M_COPIED,
    Q_ADD_VERSION, Q_MAP_VERSION, Q_MAPPED_VERSION, Q_ADD_NODE, Q_PAST_DROP, Q_PAST_ADD, Q_SINCE, Q_ROW, Q_PARTED, Q_PARTED_DROP, Q_OLDER_JOB,
    Q_PLACE, Q_UNKNOWN, Q_LOOKED, Q_THEIRS_AT, Q_THEIRS_ELSEWHERE, Q_UNSETTLED
};

static bd_status fails(taking *k) { return bd_fail_db(k->cat, "take in what the other copy of the database knows"); }

/* The statement of sql, made once, ready to be bound again. */
static sqlite3_stmt *st(taking *k, int which, const char *sql)
{
    if (k->q[which]) {
        sqlite3_reset(k->q[which]);
        sqlite3_clear_bindings(k->q[which]);
    } else if (sqlite3_prepare_v2(k->cat->db, sql, -1, &k->q[which], NULL) != SQLITE_OK) {
        return NULL;
    }
    return k->q[which];
}

static int done(sqlite3_stmt *q)
{
    int rc = sqlite3_step(q);
    sqlite3_reset(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

static int64_t one(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t v = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return v;
}

static int jobs_read(bd_catalog *cat, const char *sql, job_list *l)
{
    sqlite3_stmt *q;
    size_t cap = 0;
    int rc;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (l->n == cap) {
            cap = cap ? cap * 2 : 256;
            job_row *v = realloc(l->v, cap * sizeof(*v));
            if (!v) break;
            l->v = v;
        }
        job_row *j = &l->v[l->n++];
        memset(j, 0, sizeof(*j));
        j->id = j->to = sqlite3_column_int64(q, 0);
        j->uid = sqlite3_column_int64(q, 1);
        j->ms = sqlite3_column_int64(q, 2);
        j->changed = sqlite3_column_int(q, 3);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The index of the last job with a number not above id; -1 none. */
static ptrdiff_t job_at(const job_list *l, int64_t id)
{
    size_t lo = 0, hi = l->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (l->v[mid].id <= id) lo = mid + 1;
        else hi = mid;
    }
    return (ptrdiff_t)lo - 1;
}

/* Their job id as it is numbered here. One they no longer have is taken for
 * the one before it. */
static int64_t job_here(const taking *k, int64_t id)
{
    ptrdiff_t i = job_at(&k->theirs, id);
    if (i < 0) return 1;
    return k->theirs.v[i].to > 0 ? k->theirs.v[i].to : 1;
}

/* Did this database not know their job id? */
static int job_is_new(const taking *k, int64_t id)
{
    ptrdiff_t i = job_at(&k->theirs, id);
    return i >= 0 && !k->theirs.v[i].known;
}

/* Did they not know the job of here with (its new) number id? */
static int job_is_ours(const taking *k, int64_t id)
{
    if (id >= k->job) return 1;
    size_t lo = 0, hi = k->mine.n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (k->mine.v[mid].to <= id) lo = mid + 1;
        else hi = mid;
    }
    return lo && !k->mine.v[lo - 1].known;
}

typedef struct { int64_t uid; size_t i; } by_uid;
static int cmp_uid(const void *a, const void *b)
{
    const by_uid *x = a, *y = b;
    return x->uid < y->uid ? -1 : x->uid > y->uid;
}

/* Every column that holds a job's number. */
static const char *const JOB_COLUMNS[][2] = {
    {"nodes", "since"}, {"versions", "first_job"}, {"versions", "taken_job"}, {"media", "through_job"}, {"copies", "job"}, {"alarms", "first_job"},
    {"alarms", "found_job"}, {"alarms", "accepted_job"}, {"stars", "after_job"}, {"encrypt_paths", "after_job"}, {"root_scans", "job_id"}, {"folder_looks", "job_id"},
    {"media_catalog", "known_job"}, {"jobs", "id"},
};

/* The jobs of here get the numbers they have in the end. */
static int jobs_shift(taking *k)
{
    bd_catalog *cat = k->cat;
    size_t first = 0;
    while (first < k->mine.n && k->mine.v[first].to == k->mine.v[first].id) first++;
    if (first == k->mine.n) return 0;
    int64_t from = k->mine.v[first].id, far = k->mine.v[k->mine.n - 1].to + k->mine.v[k->mine.n - 1].id + 1000;
    sqlite3_stmt *q;
    if (bd_exec(cat, "DROP TABLE IF EXISTS temp.job_shift; CREATE TEMP TABLE job_shift(at_job INTEGER PRIMARY KEY, more INTEGER NOT NULL)") != 0 ||
        sqlite3_prepare_v2(cat->db, "INSERT INTO temp.job_shift VALUES(?,?)", -1, &q, NULL) != SQLITE_OK)
        return -1;
    int rc = 0;
    for (size_t i = first; i < k->mine.n && !rc; i++) {
        sqlite3_bind_int64(q, 1, k->mine.v[i].id);
        sqlite3_bind_int64(q, 2, k->mine.v[i].to - k->mine.v[i].id);
        rc = done(q);
    }
    sqlite3_finalize(q);
#define SHIFTED(col) "%s+(SELECT s.more FROM temp.job_shift s WHERE s.at_job<=%s ORDER BY s.at_job DESC LIMIT 1)"
    char sql[600];
    /* What is unique goes far up first, so that none meets another on the way. */
    for (size_t i = 0; i < sizeof(JOB_COLUMNS) / sizeof(JOB_COLUMNS[0]) && !rc; i++) {
        const char *t = JOB_COLUMNS[i][0], *c = JOB_COLUMNS[i][1];
        int unique = strcmp(t, "jobs") == 0 || strcmp(t, "root_scans") == 0 || strcmp(t, "folder_looks") == 0;
        snprintf(sql, sizeof(sql), "UPDATE main.%s SET %s=" SHIFTED("") "+%lld WHERE %s>=%lld", t, c, c, c, (long long)(unique ? far : 0), c, (long long)from);
        rc = bd_exec(cat, sql);
        if (unique && !rc) {
            snprintf(sql, sizeof(sql), "UPDATE main.%s SET %s=%s-%lld WHERE %s>%lld", t, c, c, (long long)far, c, (long long)far);
            rc = bd_exec(cat, sql);
        }
    }
    if (!rc) {
        snprintf(sql, sizeof(sql), "UPDATE main.past SET from_job=CASE WHEN from_job>=%lld THEN " SHIFTED("") "+%lld ELSE from_job END, to_job=" SHIFTED("") "+%lld WHERE to_job>=%lld",
                 (long long)from, "from_job", "from_job", (long long)far, "to_job", "to_job", (long long)far, (long long)from);
        rc = bd_exec(cat, sql);
    }
    if (!rc) {
        snprintf(sql, sizeof(sql), "UPDATE main.past SET from_job=CASE WHEN from_job>%lld THEN from_job-%lld ELSE from_job END, to_job=to_job-%lld WHERE to_job>%lld", (long long)far,
                 (long long)far, (long long)far, (long long)far);
        rc = bd_exec(cat, sql);
    }
#undef SHIFTED
    /* A setting that is one: the scan's note of moves it did not match yet. */
    for (size_t i = first; i < k->mine.n && !rc; i++) {
        if (k->mine.v[i].to == k->mine.v[i].id) continue;
        snprintf(sql, sizeof(sql), "UPDATE main.settings SET value='#%lld'||substr(value,length('%lld')+1) WHERE key='moves_left'"
                                   " AND CAST(value AS INTEGER)=%lld AND value NOT GLOB '#*'",
                 (long long)k->mine.v[i].to, (long long)k->mine.v[i].id, (long long)k->mine.v[i].id);
        rc = one(cat, "SELECT EXISTS(SELECT 1 FROM main.settings WHERE key='moves_left')") > 0 ? bd_exec(cat, sql) : 0;
    }
    return rc ? rc : bd_exec(cat, "UPDATE main.settings SET value=substr(value,2) WHERE key='moves_left' AND value GLOB '#*';"
                                  " DROP TABLE temp.job_shift");
}

static int64_t numbered(const job_list *l, int64_t uid)
{
    for (size_t i = l->n; i-- > 0;)
        if (l->v[i].uid == uid) return l->v[i].to;
    return 0;
}

/* Before a number here changes. (Theirs keep, in their database, the numbers
 * they have there.) */
static int reads_read(taking *k, int theirs)
{
    const job_list *l = theirs ? &k->theirs : &k->mine;
    sqlite3_stmt *q;
    size_t cap = 0;
    int rc;
    if (sqlite3_prepare_v2(k->cat->db, theirs ? "SELECT id, note FROM theirs.jobs WHERE note IS NOT NULL" : "SELECT id, note FROM main.jobs WHERE note IS NOT NULL", -1, &q, NULL) != SQLITE_OK) return -1;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t job = sqlite3_column_int64(q, 0), uid, ms;
        ptrdiff_t j = job_at(l, job);
        if (j < 0 || !bd_read_note((const char *)sqlite3_column_text(q, 1), &uid, &ms)) continue;
        /* Only of a backup that both know: else the other is of another PC, or
         * of this one as it was before. */
        int64_t backup = theirs ? numbered(&k->mine, uid) : 0;
        for (size_t i = k->theirs.n; !theirs && i-- > 0 && !backup;)
            if (k->theirs.v[i].uid == uid) backup = k->theirs.v[i].id;
        if (!backup) continue;
        if (k->n_read[theirs] == cap) {
            cap = cap ? cap * 2 : 8;
            later_read *v = realloc(k->read[theirs], cap * sizeof(*v));
            if (!v) break;
            k->read[theirs] = v;
        }
        k->read[theirs][k->n_read[theirs]++] = (later_read){theirs ? job : l->v[j].to, {backup, ms}};
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* Their jobs among those of here, and all of them into the table. */
static int jobs_join(taking *k)
{
    bd_catalog *cat = k->cat;
    if (jobs_read(cat, "SELECT id, uid, started_ms, changed FROM main.jobs ORDER BY id", &k->mine) != 0 ||
        jobs_read(cat, "SELECT id, uid, started_ms, changed OR id IN (SELECT job FROM theirs.copies) FROM theirs.jobs ORDER BY id", &k->theirs) != 0)
        return -1;
    job_list *m = &k->mine, *t = &k->theirs;
    by_uid *u = calloc(m->n + 1, sizeof(*u));
    size_t *after = calloc(t->n + 1, sizeof(*after)), *next = calloc(t->n + 1, sizeof(*next)); /* indexes of here + 1 */
    if (!u || !after || !next) {
        free(u);
        free(after);
        free(next);
        return -1;
    }
    for (size_t i = 0; i < m->n; i++) {
        u[i].uid = m->v[i].uid;
        u[i].i = i;
    }
    qsort(u, m->n, sizeof(*u), cmp_uid);
    for (size_t i = 0; i < t->n; i++) {
        by_uid want = {t->v[i].uid, 0}, *f = bsearch(&want, u, m->n, sizeof(*u), cmp_uid);
        if (!f) continue;
        t->v[i].known = m->v[f->i].known = 1;
        after[i] = f->i + 1;
    }
    free(u);
    size_t limit = 0; /* the next job both know, as numbered here */
    for (size_t i = t->n; i-- > 0;) {
        if (after[i]) limit = after[i];
        next[i] = limit;
    }
    size_t pos = 0; /* how many of here come before it */
    for (size_t i = 0; i < t->n; i++) {
        if (after[i]) {
            if (after[i] > pos) pos = after[i];
            continue;
        }
        while (pos < m->n && (next[i] <= pos || pos + 1 < next[i]) && m->v[pos].ms <= t->v[i].ms) pos++;
        after[i] = pos;
        /* Dropped here long ago, as nothing came of it (bd_job_start). */
        if (!t->v[i].changed && m->n > pos + 1500) t->v[i].to = -1;
    }
    /* The numbers, in that order: those of here keep theirs where they can. */
    int64_t last = 0;
    size_t a = 0, b = 0;
    while (a < m->n || b < t->n) {
        if (b < t->n && t->v[b].known) {
            b++;
            continue;
        }
        if (b < t->n && (a == m->n || after[b] <= a)) {
            if (t->v[b].to >= 0) {
                t->v[b].to = ++last;
                t->v[b].added = 1;
            }
            b++;
            continue;
        }
        m->v[a].to = m->v[a].id > last ? m->v[a].id : last + 1;
        last = m->v[a++].to;
    }
    for (size_t i = 0; i < t->n; i++) {
        if (t->v[i].known) t->v[i].to = m->v[after[i] - 1].to;
        else if (!t->v[i].added) t->v[i].to = i && t->v[i - 1].to > 0 ? t->v[i - 1].to : 1;
    }
    /* The order of the two differs: never backwards. */
    for (size_t i = 1; i < t->n; i++)
        if (t->v[i].known && t->v[i].to < t->v[i - 1].to) t->v[i].to = t->v[i - 1].to;
    int rc = reads_read(k, 0) != 0 || reads_read(k, 1) != 0 ? -1 : jobs_shift(k);
    sqlite3_stmt *q = NULL;
    if (!rc && (bd_exec(cat, "DROP TABLE IF EXISTS temp.take_jobs; CREATE TEMP TABLE take_jobs(t INTEGER PRIMARY KEY, m INTEGER NOT NULL, added INTEGER NOT NULL)") != 0 ||
                sqlite3_prepare_v2(cat->db, "INSERT INTO temp.take_jobs VALUES(?,?,?)", -1, &q, NULL) != SQLITE_OK))
        rc = -1;
    for (size_t i = 0; i < t->n && !rc; i++) {
        sqlite3_bind_int64(q, 1, t->v[i].id);
        sqlite3_bind_int64(q, 2, t->v[i].to);
        sqlite3_bind_int(q, 3, t->v[i].added);
        rc = done(q);
    }
    sqlite3_finalize(q);
    free(after);
    free(next);
    return rc;
}

static int jobs_add(bd_catalog *cat)
{
    return bd_exec(cat,
                   "INSERT INTO main.jobs(id, kind, media_id, started_ms, finished_ms, status, files_done, files_failed, bytes_done, copies_made, changed, note, uid)"
                   " SELECT j.m, x.kind, (SELECT m FROM temp.take_media WHERE t=x.media_id), x.started_ms, x.finished_ms,"
                   "  CASE WHEN x.status='running' THEN 'stopped' ELSE x.status END, x.files_done, x.files_failed, x.bytes_done, x.copies_made, x.changed, x.note, x.uid"
                   "  FROM temp.take_jobs j CROSS JOIN theirs.jobs x ON x.id=j.t WHERE j.added;"
                   /* One that still ran as the copy was made, and that was taken in before. */
                   " UPDATE main.jobs SET (finished_ms, status, files_done, files_failed, bytes_done, copies_made)="
                   "  (SELECT x.finished_ms, x.status, x.files_done, x.files_failed, x.bytes_done, x.copies_made FROM theirs.jobs x WHERE x.uid=jobs.uid)"
                   "  WHERE finished_ms IS NULL AND uid IN (SELECT uid FROM theirs.jobs WHERE finished_ms IS NOT NULL);"
                   " UPDATE sqlite_sequence SET seq=MAX(seq, (SELECT MAX(id) FROM main.jobs)) WHERE name='jobs';"
                   " INSERT OR IGNORE INTO main.root_scans(source_id, job_id, whole, changed)"
                   "  SELECT s.m, j.m, x.whole, x.changed FROM temp.take_jobs j CROSS JOIN theirs.root_scans x ON x.job_id=j.t JOIN temp.take_roots s ON s.t=x.source_id WHERE j.added");
}

/* ---- drives and roots -------------------------------------------------------- */

/* The disk that row t of theirs.disks is: the row here that says the same of itself, or a
 * new one. 0 when there is none. */
static int64_t disk_here(bd_catalog *cat, int64_t t)
{
    sqlite3_stmt *d;
    int64_t disk = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.id FROM theirs.disks x JOIN main.disks m ON (m.model IS x.model AND m.serial IS x.serial AND m.bytes IS x.bytes"
                                    "  AND m.table_id IS x.table_id AND m.volume_serial IS x.volume_serial)"
                                    "  OR (x.sure AND m.sure AND NOT x.twin AND NOT m.twin AND ((length(x.serial)>3 AND m.serial=x.serial) OR (length(x.table_id)>3 AND m.table_id=x.table_id)))"
                                    " WHERE x.id=?1 ORDER BY m.id LIMIT 1", -1, &d, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(d, 1, t);
        if (sqlite3_step(d) == SQLITE_ROW) disk = sqlite3_column_int64(d, 0);
        sqlite3_finalize(d);
    }
    if (!disk && sqlite3_prepare_v2(cat->db, "INSERT INTO main.disks(model, serial, bytes, table_id, volume_serial, sure, twin)"
                                             " SELECT model, serial, bytes, table_id, volume_serial, sure, twin FROM theirs.disks WHERE id=?1", -1, &d, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(d, 1, t);
        if (sqlite3_step(d) == SQLITE_DONE && sqlite3_changes(cat->db)) disk = sqlite3_last_insert_rowid(cat->db);
        sqlite3_finalize(d);
    }
    return disk;
}

/* The drive m was seen here since it was set up again there (its number there t), and
 * looked like another disk than before: the one before is this one, before it was
 * emptied. So nothing is left of it, and when the disk is the one that it was set up
 * again on, nothing is in doubt. */
static void disk_before_gone(bd_catalog *cat, int64_t m, int64_t t, int64_t at)
{
    sqlite3_stmt *q;
    int64_t old[64];
    int n = 0;
    bd_disk_ident now;
    char sql[120];
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id FROM main.media m JOIN main.media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 AND COALESCE(o.last_seen_ms,0)<?2"
                                    " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=o.id)", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, m);
    sqlite3_bind_int64(q, 2, at);
    while (n < 64 && sqlite3_step(q) == SQLITE_ROW) old[n++] = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    int read = bd_disk_last(cat, m, &now);
    for (int i = 0; i < n; i++) {
        bd_disk_ident was;
        /* Two serial numbers are two disks, whatever was said as it was set up. */
        if (read && bd_disk_last(cat, old[i], &was) && bd_serial_tells(was.serial) && bd_serial_tells(now.serial) && !bd_same_serial(was.serial, now.serial)) continue;
        bd_other_disk_drop(cat, old[i]);
    }
    snprintf(sql, sizeof(sql), "SELECT drive_doubt(standing) FROM theirs.media WHERE id=%lld", (long long)t);
    if (bd_drive_stands(cat, m, BD_STAND_OTHER_DISK) && !bd_drive_stands(cat, m, BD_STAND_HIT | BD_STAND_TWICE | BD_STAND_OLDER) && !bd_has_other_disks(cat, m) &&
        read && bd_disk_read_by(cat->db, "theirs", t, &now) && one(cat, sql) == 0)
        bd_drive_doubt_over(cat, m);
}

/* A drive was set up again, emptied, and one of the two (into) does not know it from the
 * other (from): what was on it before is gone there too, whatever its disk says of itself
 * since; and that disk, as it was read then, is the drive's. A copy read back later is
 * not of before. What "theirs" gets is in a scratch file: so that it says nothing of how
 * the drive was before. */
static int set_up_again(bd_catalog *cat, const char *into, const char *from)
{
    typedef struct { int64_t m, t, at, disk, seen; } again;
    sqlite3_stmt *q;
    again *v = NULL;
    int n = 0, rc = 0, here = strcmp(into, "main") == 0;
    char *sql = bd_sprintf("SELECT m.id, x.id, MAX(j.started_ms), COALESCE(x.disk_id,0), COALESCE(m.last_seen_ms,0) FROM %s.jobs j JOIN %s.media x ON x.id=j.media_id"
                           " JOIN %s.media m ON m.uuid=x.uuid COLLATE NOCASE WHERE j.kind='wiped' AND x.secondary=0 AND m.secondary=0 AND j.uid NOT IN (SELECT uid FROM %s.jobs)"
                           " GROUP BY m.id", from, from, into, into);
    if (!sql || sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) {
        free(sql);
        return -1;
    }
    free(sql);
    while (sqlite3_step(q) == SQLITE_ROW) {
        again *more = realloc(v, (size_t)(n + 1) * sizeof(*v));
        if (!more) {
            rc = -1;
            break;
        }
        v = more;
        v[n].m = sqlite3_column_int64(q, 0);
        v[n].t = sqlite3_column_int64(q, 1);
        v[n].at = sqlite3_column_int64(q, 2);
        v[n].disk = sqlite3_column_int64(q, 3);
        v[n++].seen = sqlite3_column_int64(q, 4);
    }
    if (sqlite3_finalize(q) != SQLITE_OK) rc = -1;
    for (int i = 0; i < n && !rc; i++) {
        long long m = v[i].m, t = v[i].t, at = v[i].at;
        sql = bd_sprintf("UPDATE %s.copies SET state='missing', last_quick_check_ms=%lld WHERE media_id=%lld AND state<>'missing' AND MAX(written_ms, COALESCE(last_quick_check_ms,0), COALESCE(last_full_check_ms,0))<%lld;"
                         " DELETE FROM %s.plain_left WHERE media_id=%lld AND NOT EXISTS(SELECT 1 FROM %s.copies c WHERE c.media_id=%lld AND c.state='ok');", into, at, m, at, into, m, into, m);
        rc = sql ? bd_exec(cat, sql) : -1;
        free(sql);
        /* Seen since: its disk was read then, and what is in doubt is of that one. */
        if (rc) continue;
        if (v[i].seen >= v[i].at) {
            if (here) disk_before_gone(cat, v[i].m, v[i].t, v[i].at);
            continue;
        }
        sql = bd_sprintf("DELETE FROM %s.media_hardware WHERE media_id=%lld;"
                         " INSERT INTO %s.media_hardware SELECT %lld, h.read_ms, h.vendor, h.model, h.serial, h.firmware, h.bus, h.disk_bytes, h.volume_name, h.volume_serial, h.filesystem,"
                         "  h.smart, h.health, h.temperature_c, h.power_on_hours, h.power_cycles, h.reallocated, h.pending, h.uncorrectable, h.percent_used, h.note, h.table_id FROM %s.media_hardware h WHERE h.media_id=%lld;"
                         " UPDATE %s.media SET standing=standing & ~%d, doubt_root=NULL, doubt_other=NULL,"
                         "  (total_bytes, free_bytes)=(SELECT total_bytes, free_bytes FROM %s.media x WHERE x.id=%lld) WHERE id=%lld;"
                         " DELETE FROM %s.media_catalog WHERE media_id=%lld; DELETE FROM %s.forgotten_copies WHERE media_id=%lld;"
                         " UPDATE %s.drive_tests SET result='dropped', ended_ms=%lld WHERE media_id=%lld AND result IS NULL;",
                         into, m, into, m, from, t, into, BD_STAND_DOUBT, from, t, m, into, m, into, m, into, at, m);
        rc = sql ? bd_exec(cat, sql) : -1;
        free(sql);
        if (rc || !here) continue;
        int64_t disk = v[i].disk ? disk_here(cat, v[i].disk) : 0;
        char own[120];
        snprintf(own, sizeof(own), "UPDATE main.media SET disk_id=NULLIF(%lld,0) WHERE id=%lld", (long long)disk, m);
        rc = bd_exec(cat, own);
    }
    free(v);
    return rc;
}

/* When each drive was set up, in each of the two (drives_held). */
static const char SET_UP_AT[] = "MAX(COALESCE(%s.added_ms,0), COALESCE((SELECT MAX(j.started_ms) FROM %s.jobs j WHERE j.media_id=%s.id AND j.kind='wiped'),0))";

static int media_join(taking *k)
{
    bd_catalog *cat = k->cat;
    char here[200], there[200], sql[900];
    snprintf(here, sizeof(here), SET_UP_AT, "m", "main", "m");
    snprintf(there, sizeof(there), SET_UP_AT, "x", "theirs", "x");
    snprintf(sql, sizeof(sql), "DROP TABLE IF EXISTS temp.take_set_up; CREATE TEMP TABLE take_set_up(uuid TEXT PRIMARY KEY COLLATE NOCASE, here INTEGER, there INTEGER);"
                               " INSERT INTO temp.take_set_up SELECT m.uuid, %s, NULL FROM main.media m WHERE m.secondary=0;"
                               " INSERT INTO temp.take_set_up SELECT x.uuid, NULL, %s FROM theirs.media x WHERE x.secondary=0 ON CONFLICT(uuid) DO UPDATE SET there=excluded.there", here, there);
    if (bd_exec(cat, sql) != 0 || set_up_again(cat, "main", "theirs") != 0 || set_up_again(cat, "theirs", "main") != 0) return -1;
    if (bd_exec(cat, "DROP TABLE IF EXISTS temp.take_media; CREATE TEMP TABLE take_media(t INTEGER PRIMARY KEY, m INTEGER NOT NULL, added INTEGER NOT NULL);"
                     " INSERT INTO temp.take_media SELECT x.id, m.id, 0 FROM theirs.media x JOIN main.media m ON m.uuid=x.uuid COLLATE NOCASE") != 0 ||
        bd_other_disks_join(cat, k->drive) != 0)
        return -1;
    sqlite3_stmt *q, *add, *map;
    if (sqlite3_prepare_v2(cat->db, "SELECT x.id, x.label, x.disk_id, x.uuid, x.secondary FROM theirs.media x WHERE x.id NOT IN (SELECT t FROM temp.take_media) ORDER BY x.id", -1, &q, NULL) != SQLITE_OK) return -1;
    int rc = sqlite3_prepare_v2(cat->db,
                                "INSERT INTO main.media(uuid, label, last_root, total_bytes, free_bytes, added_ms, last_seen_ms, encrypted, location, disk_id, standing, retired_ms,"
                                "  doubt_root, doubt_other, wiped_ms, secondary, limit_bytes, hide_names, write_refused, write_refused_ms, setup_ms, through_job, known)"
                                " SELECT ?4, ?2, last_root, total_bytes, free_bytes, added_ms, last_seen_ms, encrypted, location, ?3, standing, retired_ms,"
                                "  doubt_root, doubt_other, wiped_ms, ?5, limit_bytes, hide_names, write_refused, write_refused_ms, setup_ms, through_job, 0"
                                "  FROM theirs.media WHERE id=?1", -1, &add, NULL) == SQLITE_OK ? 0 : -1;
    if (rc || sqlite3_prepare_v2(cat->db, "INSERT INTO temp.take_media VALUES(?1,?2,1)", -1, &map, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        if (!rc) sqlite3_finalize(add);
        return -1;
    }
    int step;
    while (!rc && (step = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t id = sqlite3_column_int64(q, 0), disk = 0;
        const char *label = (const char *)sqlite3_column_text(q, 1);
        /* Another disk of a drive that is known here. */
        char other[80], called[400];
        int as = bd_other_disk_as(cat, id, other, called, sizeof(called));
        if (as < 0) { rc = -1; break; }
        char *name = bd_strdup(as ? called : label);
        for (int i = 2; name && bd_media_named(cat, name, 0) && i < 1000; i++) {
            free(name);
            name = bd_sprintf("%s %d", label, i);
        }
        if (!name) rc = -1;
        /* The disk it is on: the row here that says the same of itself. */
        if (!rc && sqlite3_column_type(q, 2) != SQLITE_NULL) disk = disk_here(cat, sqlite3_column_int64(q, 2));
        if (!rc) {
            sqlite3_bind_int64(add, 1, id);
            sqlite3_bind_text(add, 2, name, -1, SQLITE_STATIC);
            if (disk) sqlite3_bind_int64(add, 3, disk);
            else sqlite3_bind_null(add, 3);
            sqlite3_bind_text(add, 4, as ? other : (const char *)sqlite3_column_text(q, 3), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(add, 5, as ? BD_OTHER_DISK : sqlite3_column_int(q, 4));
            rc = done(add);
            sqlite3_bind_int64(map, 1, id);
            sqlite3_bind_int64(map, 2, sqlite3_last_insert_rowid(cat->db));
            if (!rc) rc = done(map);
            k->st->drives++;
        }
        free(name);
    }
    if (!rc && step != SQLITE_DONE) rc = -1;
    sqlite3_finalize(q);
    sqlite3_finalize(add);
    sqlite3_finalize(map);
    return rc;
}

/* After the jobs: what was found of the drives. */
/* The drives to go through for files that no list names: those that came with
 * this copy, those that had some, as they may be of a version that comes
 * with it, and those they did not get to. id: the drive of the copy, when
 * that was just done with it; else 0. */
static int media_due(taking *k, int64_t id)
{
    char sql[300];
    if (bd_exec(k->cat, "INSERT OR REPLACE INTO main.settings(key, value) SELECT 'unlisted_due:'||t.m, '1' FROM temp.take_media t JOIN main.media m ON m.id=t.m AND m.retired_ms IS NULL"
                        " WHERE t.added OR EXISTS(SELECT 1 FROM main.settings s WHERE s.key IN ('unlisted:'||t.m, 'unlisted_seen:'||t.m))"
                        "  OR EXISTS(SELECT 1 FROM theirs.settings s WHERE s.key='unlisted_due:'||t.t)") != 0)
        return -1;
    snprintf(sql, sizeof(sql), "SELECT EXISTS(SELECT 1 FROM main.media m JOIN main.settings s ON s.key='unlisted_due:'||m.id WHERE m.retired_ms IS NULL AND m.id<>%lld)", (long long)id);
    k->may = one(k->cat, sql) == 1;
    return 0;
}

/* Whether the drive is the disk it was is in doubt here alone: theirs has no
 * doubt of the disk it is on now, and that is the one it was on, formatted since.
 * With two disks what is on this one is known once a check read every copy. */
static void disk_settled(taking *k)
{
    char sql[96];
    bd_disk_ident now;
    if (!bd_drive_stands(k->cat, k->drive, BD_STAND_OTHER_DISK) || bd_drive_stands(k->cat, k->drive, BD_STAND_HIT | BD_STAND_TWICE | BD_STAND_OLDER) || !bd_disk_last(k->cat, k->drive, &now)) return;
    snprintf(sql, sizeof(sql), "SELECT t FROM temp.take_media WHERE m=%lld", (long long)k->drive);
    int64_t there = one(k->cat, sql);
    if (!bd_disk_read_by(k->cat->db, "theirs", there, &now) || bd_other_disk_formatted(k->cat, k->drive, &now) != 0) return;
    snprintf(sql, sizeof(sql), "SELECT drive_doubt(standing) FROM theirs.media WHERE id=%lld", (long long)there);
    if (one(k->cat, sql) == 0) bd_drive_doubt_over(k->cat, k->drive);
}

/* What was found of the drives, or said of them: of each thing the newest holds, in
 * whichever of the two it is (drivenews.c). Before when they were last seen is joined. */
static int drives_news(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int rc = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT m, t FROM temp.take_media WHERE NOT added ORDER BY m, t", -1, &q, NULL) != SQLITE_OK) return -1;
    while (!rc && sqlite3_step(q) == SQLITE_ROW) rc = bd_drive_news_join(cat, sqlite3_column_int64(q, 0), sqlite3_column_int64(q, 1));
    if (sqlite3_finalize(q) != SQLITE_OK) rc = -1;
    /* A drive only they knew comes with all that they knew. */
    return rc ? -1 : bd_exec(cat, "INSERT OR REPLACE INTO main.settings(key, value) SELECT substr(s.key,1,instr(s.key,':'))||t.m, s.value FROM temp.take_media t"
                                  " JOIN theirs.settings s ON s.key IN ('alike_disks:'||t.t,'stood_lost:'||t.t,'stood_hit:'||t.t,'stood_read:'||t.t,'stood_doubt:'||t.t,'stood_moved:'||t.t) WHERE t.added");
}

/* A drive that one of the two did not know when the other was set up there, on a disk:
 * it may have been on that disk. Whoever knew both, and that drive as it is now, asked
 * that then. 10 s: one PC's
 * ID file and database are not written in one moment. */
static int drives_held(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int rc = bd_drives_held(cat, "SELECT x.id AS x, y.id AS y, MAX(COALESCE(u.here,0), COALESCE(u.there,0)) AS at FROM main.media y JOIN temp.take_set_up u ON u.uuid=y.uuid JOIN main.media x"
                                 " JOIN temp.take_set_up w ON w.uuid=x.uuid"
                                 " WHERE NOT (w.here IS NOT NULL AND w.here+10000>=COALESCE(w.there,0) AND COALESCE(u.here,0)+10000>=COALESCE(u.there,0))"
                                 "  AND NOT (w.there IS NOT NULL AND w.there+10000>=COALESCE(w.here,0) AND COALESCE(u.there,0)+10000>=COALESCE(u.here,0))");
    if (rc || sqlite3_prepare_v2(cat->db, "SELECT m FROM temp.take_media WHERE added", -1, &q, NULL) != SQLITE_OK) return -1;
    while (!rc && sqlite3_step(q) == SQLITE_ROW) rc = bd_drive_held_against_met(cat, sqlite3_column_int64(q, 0));
    return sqlite3_finalize(q) != SQLITE_OK ? -1 : rc;
}

static int media_facts(bd_catalog *cat)
{
    if (bd_exec(cat,
             "UPDATE main.media SET through_job=(SELECT MAX(j.m) FROM theirs.media x JOIN temp.take_jobs j ON j.t<=x.through_job WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id))"
             "  WHERE id IN (SELECT m FROM temp.take_media WHERE added);"
             " UPDATE main.media SET through_job=NULLIF(MAX(COALESCE(through_job,0), COALESCE((SELECT MAX(j.m) FROM theirs.media x JOIN temp.take_jobs j ON j.t<=x.through_job"
             "   WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id)),0)),0),"
             "  setup_ms=NULLIF(MAX(COALESCE(setup_ms,0), COALESCE((SELECT x.setup_ms FROM theirs.media x WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id)),0)),0),"
             "  last_seen_ms=MAX(COALESCE(last_seen_ms,0), COALESCE((SELECT x.last_seen_ms FROM theirs.media x WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id)),0)),"
             "  added_ms=MIN(added_ms, COALESCE((SELECT x.added_ms FROM theirs.media x WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id)),added_ms)),"
             "  encrypted=MAX(encrypted, (SELECT x.encrypted FROM theirs.media x WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id))),"
             "  hide_names=MAX(hide_names, (SELECT x.hide_names FROM theirs.media x WHERE x.id=(SELECT t FROM temp.take_media WHERE m=media.id)))"
             "  WHERE id IN (SELECT m FROM temp.take_media WHERE NOT added);"
             " INSERT OR IGNORE INTO main.media_hardware SELECT t.m, h.read_ms, h.vendor, h.model, h.serial, h.firmware, h.bus, h.disk_bytes, h.volume_name, h.volume_serial, h.filesystem,"
             "  h.smart, h.health, h.temperature_c, h.power_on_hours, h.power_cycles, h.reallocated, h.pending, h.uncorrectable, h.percent_used, h.note, h.table_id"
             "  FROM temp.take_media t JOIN theirs.media_hardware h ON h.media_id=t.t WHERE t.added") != 0) return -1;
    return bd_exec(cat,
                   " INSERT INTO main.space_log(media_id, at_ms, total_bytes, free_bytes, event) SELECT t.m, x.at_ms, x.total_bytes, x.free_bytes, x.event"
                   "  FROM temp.take_media t JOIN theirs.space_log x ON x.media_id=t.t"
                   "  WHERE NOT EXISTS(SELECT 1 FROM main.space_log y WHERE y.media_id=t.m AND y.at_ms=x.at_ms AND y.event=x.event);"
                   /* A drive test tells until a later one does. */
                   " INSERT INTO main.drive_tests(media_id, seed, planned, file_bytes, began_ms, free_bytes, plug, written, result, ended_ms, good, bad, first_bad, why)"
                   "  SELECT t.m, x.seed, x.planned, x.file_bytes, x.began_ms, x.free_bytes, x.plug, x.written, x.result, x.ended_ms, x.good, x.bad, x.first_bad, x.why"
                   "  FROM temp.take_media t JOIN theirs.drive_tests x ON x.media_id=t.t WHERE x.result IS NOT NULL"
                   "  AND NOT EXISTS(SELECT 1 FROM main.drive_tests y WHERE y.media_id=t.m AND (y.seed=x.seed OR y.began_ms>=x.began_ms)) ORDER BY x.id;"
                   " INSERT OR IGNORE INTO main.media_catalog(media_id, revision, written_ms, own_db_copies, own_db_bytes, own_db_newest, own_db_plain, own_db_old_key,"
                   "  own_other_bytes, own_ms, save_id, key8, recovery8, sealed, known_job) SELECT t.m, c.revision, c.written_ms, c.own_db_copies, c.own_db_bytes, c.own_db_newest, c.own_db_plain,"
                   "  c.own_db_old_key, c.own_other_bytes, c.own_ms, c.save_id, c.key8, c.recovery8, c.sealed, (SELECT MAX(j.m) FROM temp.take_jobs j WHERE j.t<=c.known_job) FROM temp.take_media t JOIN theirs.media_catalog c ON c.media_id=t.t WHERE t.added;"
                   " INSERT OR IGNORE INTO main.forgotten_copies SELECT t.m, f.path_on_media FROM temp.take_media t JOIN theirs.forgotten_copies f ON f.media_id=t.t"
                   "  WHERE NOT EXISTS(SELECT 1 FROM main.copies c WHERE c.media_id=t.m AND c.path_on_media=f.path_on_media)") != 0
               ? -1
               : bd_exec(cat, "UPDATE main.media SET standing=standing|" BD_STR(BD_STAND_TEST_FAILED_NO) " WHERE standing & " BD_STR(BD_STAND_TEST_FAILED_NO) "=0 AND " BD_SQL_TEST_FAILED("media.id"));
}

/* a is b, or in it. Both as paths of folders. */
static int path_in(const char *a, const char *b)
{
    char *x = bd_path_key(a), *y = bd_path_key(b);
    const char *p = x ? x : a, *r = y ? y : b;
    size_t n = strlen(r);
    while (n > 1 && (r[n - 1] == '/' || r[n - 1] == '\\')) n--;
    int in = strncmp(p, r, n) == 0 && (!p[n] || p[n] == '/' || p[n] == '\\' || p[n - 1] == '/' || p[n - 1] == '\\');
    free(x);
    free(y);
    return in;
}

static int roots_join(taking *k)
{
    bd_catalog *cat = k->cat;
    sqlite3_stmt *q, *r, *add, *map;
    if (bd_exec(cat, "DROP TABLE IF EXISTS temp.take_roots; CREATE TEMP TABLE take_roots(t INTEGER PRIMARY KEY, m INTEGER NOT NULL, added INTEGER NOT NULL);"
                     " INSERT INTO temp.take_roots SELECT x.id, m.id, 0 FROM theirs.sources x JOIN main.sources m ON m.id=x.id AND m.added_ms=x.added_ms;"
                     " INSERT INTO temp.take_roots SELECT x.id, m.id, 0 FROM theirs.sources x JOIN main.sources m ON m.name=x.name WHERE x.id NOT IN (SELECT t FROM temp.take_roots)"
                     "  AND m.id NOT IN (SELECT m FROM temp.take_roots);"
#ifdef _WIN32
                     " INSERT OR IGNORE INTO temp.take_roots SELECT x.id, m.id, 0 FROM theirs.sources x JOIN main.sources m ON m.name=x.name COLLATE NOCASE WHERE x.id NOT IN (SELECT t FROM temp.take_roots)"
                     "  AND m.id NOT IN (SELECT m FROM temp.take_roots);"
#endif
                     ) != 0 ||
        sqlite3_prepare_v2(cat->db, "SELECT id, path, active, name FROM theirs.sources WHERE id NOT IN (SELECT t FROM temp.take_roots) ORDER BY id", -1, &q, NULL) != SQLITE_OK)
        return -1;
    r = add = map = NULL;
    int rc = sqlite3_prepare_v2(cat->db, "SELECT path, active FROM main.sources", -1, &r, NULL) == SQLITE_OK &&
                     sqlite3_prepare_v2(cat->db, "INSERT INTO main.sources(path, name, added_ms, last_scan_ms, scan_mark, active, stopped_ms)"
                                                 " SELECT ?2, ?3, added_ms, last_scan_ms, scan_mark, ?4, CASE WHEN ?4 THEN NULL ELSE COALESCE(stopped_ms, ?5) END FROM theirs.sources WHERE id=?1",
                                        -1, &add, NULL) == SQLITE_OK &&
                     sqlite3_prepare_v2(cat->db, "INSERT INTO temp.take_roots VALUES(?1,?2,1)", -1, &map, NULL) == SQLITE_OK
                 ? 0
                 : -1;
    int step = SQLITE_DONE;
    while (!rc && (step = sqlite3_step(q)) == SQLITE_ROW) {
        const char *path = (const char *)sqlite3_column_text(q, 1), *was = (const char *)sqlite3_column_text(q, 3);
        int active = sqlite3_column_int(q, 2), taken = 0;
        sqlite3_reset(r);
        while (sqlite3_step(r) == SQLITE_ROW) {
            const char *p = (const char *)sqlite3_column_text(r, 0);
            taken |= path_in(p, path) && path_in(path, p);
            /* Two roots never hold one file: that is the one of here. */
            if (sqlite3_column_int(r, 1) && (path_in(p, path) || path_in(path, p))) active = 0;
        }
        char *as = taken ? bd_sprintf("%s (from the other copy of this database)", path) : bd_strdup(path), *name = bd_strdup(was);
        for (int i = 2; name && i < 1000; i++) {
            sqlite3_stmt *n;
            int there = 0;
            if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM main.sources WHERE name=? COLLATE NOCASE", -1, &n, NULL) != SQLITE_OK) break;
            sqlite3_bind_text(n, 1, name, -1, SQLITE_STATIC);
            there = sqlite3_step(n) == SQLITE_ROW;
            sqlite3_finalize(n);
            if (!there) break;
            free(name);
            name = bd_sprintf("%s-%d", was, i);
        }
        if (!as || !name) rc = -1;
        if (!rc) {
            sqlite3_bind_int64(add, 1, sqlite3_column_int64(q, 0));
            sqlite3_bind_text(add, 2, as, -1, SQLITE_STATIC);
            sqlite3_bind_text(add, 3, name, -1, SQLITE_STATIC);
            sqlite3_bind_int(add, 4, active);
            sqlite3_bind_int64(add, 5, bd_now_ms());
            rc = done(add);
            sqlite3_bind_int64(map, 1, sqlite3_column_int64(q, 0));
            sqlite3_bind_int64(map, 2, sqlite3_last_insert_rowid(cat->db));
            if (!rc) rc = done(map);
            k->st->roots++;
        }
        free(as);
        free(name);
    }
    if (!rc && step != SQLITE_DONE) rc = -1;
    sqlite3_finalize(q);
    sqlite3_finalize(r);
    sqlite3_finalize(add);
    sqlite3_finalize(map);
    return rc;
}

/* ---- a file's history ---------------------------------------------------------- */

/* How a file or folder was from job on. */
typedef struct {
    int64_t job, version, mtime, btime, root;
    int state, ours; /* ours: found in a job the other database does not know */
    char *rel;
} was;
typedef struct { was *v; size_t n, cap; } story;

static void story_free(story *s)
{
    for (size_t i = 0; i < s->n; i++) free(s->v[i].rel);
    free(s->v);
    memset(s, 0, sizeof(*s));
}

static was *story_add(story *s, const was *w)
{
    if (s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 8;
        was *v = realloc(s->v, cap * sizeof(*v));
        if (!v) return NULL;
        s->v = v;
        s->cap = cap;
    }
    was *x = &s->v[s->n];
    *x = *w;
    x->rel = w->rel ? bd_strdup(w->rel) : NULL;
    if (w->rel && !x->rel) return NULL;
    s->n++;
    return x;
}

/* All of node id's rows, in the numbers of its own database. */
static int story_read(taking *k, int theirs, int64_t id, story *s)
{
    sqlite3_stmt *q = theirs ? st(k, Q_T_PAST, "SELECT from_job, state, version_id, mtime_ns, btime_ns, source_id, rel_path FROM theirs.past WHERE node_id=?1 ORDER BY from_job")
                             : st(k, Q_M_PAST, "SELECT from_job, state, version_id, mtime_ns, btime_ns, source_id, rel_path FROM main.past WHERE node_id=?1 ORDER BY from_job");
    if (!q) return -1;
    for (int now = 0; now < 2; now++) {
        if (now) q = theirs ? st(k, Q_T_NODE, "SELECT since, " BD_SQL_STATE("") ", current_version_id, mtime_ns, btime_ns, source_id, rel_path FROM theirs.nodes WHERE id=?1")
                            : st(k, Q_M_NODE, "SELECT since, " BD_SQL_STATE("") ", current_version_id, mtime_ns, btime_ns, source_id, rel_path FROM main.nodes WHERE id=?1");
        if (!q) return -1;
        sqlite3_bind_int64(q, 1, id);
        int rc;
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            was w;
            w.job = sqlite3_column_int64(q, 0);
            w.state = sqlite3_column_int(q, 1);
            w.version = sqlite3_column_int64(q, 2);
            w.mtime = sqlite3_column_int64(q, 3);
            w.btime = sqlite3_column_int64(q, 4);
            w.root = sqlite3_column_int64(q, 5);
            w.rel = (char *)sqlite3_column_text(q, 6);
            w.ours = 0;
            if (!story_add(s, &w)) rc = SQLITE_NOMEM;
            if (rc == SQLITE_NOMEM) break;
        }
        sqlite3_reset(q);
        if (rc != SQLITE_DONE) return -1;
    }
    /* A place is given where the next one is another. */
    for (size_t i = s->n > 1 ? s->n - 1 : 0; i-- > 0;)
        if (!s->v[i].rel) {
            s->v[i].root = s->v[i + 1].root;
            if (!(s->v[i].rel = bd_strdup(s->v[i + 1].rel))) return -1;
        }
    return s->n ? 0 : -1;
}

static int same_contents(const was *a, const was *b) { return a->state == b->state && a->version == b->version && a->mtime == b->mtime && a->btime == b->btime; }
static int same_place(const was *a, const was *b) { return a->root == b->root && strcmp(a->rel, b->rel) == 0; }

/* The two as one: each job changes what it found otherwise, and leaves the
 * rest as the job before it, on whichever PC, had it. In out, strictly by
 * job. */
static int story_join(const story *mine, const story *theirs, story *out)
{
    size_t i = 0, j = 0;
    while (i < mine->n || j < theirs->n) {
        int from_mine = j == theirs->n || (i < mine->n && mine->v[i].job <= theirs->v[j].job);
        const story *s = from_mine ? mine : theirs;
        size_t at = from_mine ? i++ : j++;
        was w = s->v[at];
        const was *last = out->n ? &out->v[out->n - 1] : NULL;
        if (last && at) {
            const was *before = &s->v[at - 1];
            if (same_contents(&w, before)) {
                w.state = last->state;
                w.version = last->version;
                w.mtime = last->mtime;
                w.btime = last->btime;
            }
            if (same_place(&w, before)) {
                w.root = last->root;
                w.rel = last->rel;
            }
        }
        if (last && same_contents(&w, last) && same_place(&w, last)) continue;
        if (last && last->job == w.job) {
            char *rel = bd_strdup(w.rel);
            if (!rel) return -1;
            free(out->v[out->n - 1].rel);
            out->v[out->n - 1] = w;
            out->v[out->n - 1].rel = rel;
        } else if (!story_add(out, &w)) {
            return -1;
        }
    }
    return 0;
}

/* Node id's past is s but for the last, which its row says already. */
static int story_write(taking *k, int64_t id, const story *s)
{
    sqlite3_stmt *q = st(k, Q_PAST_DROP, "DELETE FROM main.past WHERE node_id=?1");
    if (!q) return -1;
    sqlite3_bind_int64(q, 1, id);
    if (done(q) != 0) return -1;
    for (size_t i = 0; i + 1 < s->n; i++) {
        const was *w = &s->v[i];
        int moved = !same_place(w, w + 1);
        q = st(k, Q_PAST_ADD, "INSERT INTO main.past(node_id, from_job, to_job, state, version_id, mtime_ns, btime_ns, source_id, rel_path) VALUES(?1,?2,?3,?4,NULLIF(?5,0),?6,?7,?8,?9)");
        if (!q) return -1;
        sqlite3_bind_int64(q, 1, id);
        sqlite3_bind_int64(q, 2, w->job);
        sqlite3_bind_int64(q, 3, w[1].job);
        sqlite3_bind_int(q, 4, w->state);
        sqlite3_bind_int64(q, 5, w->version);
        sqlite3_bind_int64(q, 6, w->mtime);
        sqlite3_bind_int64(q, 7, w->btime);
        if (moved) {
            sqlite3_bind_int64(q, 8, w->root);
            sqlite3_bind_text(q, 9, w->rel, -1, SQLITE_STATIC);
        }
        if (done(q) != 0) return -1;
    }
    if (!(q = st(k, Q_SINCE, "UPDATE main.nodes SET since=?2 WHERE id=?1 AND since<>?2"))) return -1;
    sqlite3_bind_int64(q, 1, id);
    sqlite3_bind_int64(q, 2, s->v[s->n - 1].job);
    return done(q);
}

/* Node id is so from this job on: the last of s, or one more. */
static int story_ends(taking *k, story *s, const was *now)
{
    was w = *now;
    w.job = k->job;
    was *last = s->n ? &s->v[s->n - 1] : NULL;
    if (last && same_contents(last, now) && same_place(last, now)) return 0;
    if (!last || last->job != k->job) return story_add(s, &w) ? 0 : -1;
    /* Once more in this job: as it is in the end. */
    if (!(w.rel = bd_strdup(now->rel))) return -1;
    free(last->rel);
    *last = w;
    if (s->n > 1 && same_contents(last, last - 1) && same_place(last, last - 1)) {
        free(last->rel);
        s->n--;
    }
    return 0;
}

static int there(const was *w) { return !(w->state & (BD_PAST_DELETED | BD_PAST_LEFT_OUT)); }

/* What only this side did to the file since the two last had it alike. A job
 * that both know may stand after one that only one of them knows, and then
 * its row has what that one did too; so it is asked of each thing who did it
 * last, and from what. */
typedef struct {
    int alike;     /* a job that both know saw it */
    int changed;   /* its contents, or that it is there; to what they were: no change */
    int moved;
    int64_t from;  /* changed: the version before that, 0 when it was not there */
} since_alike;

static since_alike since_of(const story *s)
{
    since_alike r = {0, 0, 0, 0};
    const was *before = NULL, *place = NULL;
    for (size_t i = 0; i < s->n; i++) {
        const was *w = &s->v[i], *prev = i ? w - 1 : NULL;
        r.alike |= !w->ours;
        if (!prev || prev->version != w->version || there(prev) != there(w)) {
            if (!w->ours) r.changed = 0;
            else if (!r.changed) r.changed = 1, before = prev;
        }
        if (!prev || !same_place(prev, w)) {
            if (!w->ours) r.moved = 0;
            else if (!r.moved) r.moved = 1, place = prev;
        }
    }
    const was *last = s->n ? &s->v[s->n - 1] : NULL;
    if (r.changed && before && there(before) == there(last) && (before->version == last->version || !there(last))) r.changed = 0; /* deleted before and after: whatever it had */
    if (r.moved && place && same_place(place, last)) r.moved = 0;
    r.from = r.changed && before && there(before) ? before->version : 0;
    return r;
}

/* A file that a skip rule leaves out was not deleted: it is as it was backed up
 * last, and whether it is out here is for the next scan to say. */
static int as_backed_up(was *w)
{
    if (!(w->state & BD_PAST_LEFT_OUT)) return 0;
    w->state &= ~(BD_PAST_DELETED | BD_PAST_LEFT_OUT);
    return 1;
}

/* since_of, but that it is left out since is no change. */
static since_alike since_backed_up(story *s)
{
    was *last = &s->v[s->n - 1];
    int state = last->state;
    as_backed_up(last);
    since_alike r = since_of(s);
    last->state = state;
    return r;
}

/* ---- which file here is which of theirs ---------------------------------------- */

enum { HOW_ID = 1, HOW_PLACE, HOW_BESIDE, HOW_NEW, HOW_HELD /* new, and its place is still another file's */ }; /* temp.take_nodes.how; BESIDE: only its versions go to the file of its name here */

static int64_t mapped(taking *k, int which, const char *sql, int64_t id, int *how)
{
    sqlite3_stmt *q = st(k, which, sql);
    int64_t m = -1;
    if (!q) return -1;
    sqlite3_bind_int64(q, 1, id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        m = sqlite3_column_int64(q, 0);
        if (how) *how = sqlite3_column_int(q, 1);
    }
    sqlite3_reset(q);
    return m;
}

/* The person has not settled yet what this says of the file. */
static int unsettled_here(taking *k, int64_t node, int kind)
{
    sqlite3_stmt *q = st(k, Q_UNSETTLED, "SELECT 1 FROM main.parted WHERE node_id=?1 AND kind=?2");
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, node);
    sqlite3_bind_int(q, 2, kind);
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_reset(q);
    return yes;
}

/* The person has not settled yet that it has an earlier name here: that is no
 * move by anyone. */
static int name_unsettled(taking *k, int64_t node) { return unsettled_here(k, node, BD_PARTED_NAME); }

/* It has its place here only because it could not get theirs when an earlier
 * copy was taken in: another file had that. s: how it was here. */
static int held_here(taking *k, const story *s)
{
    size_t i = s->n;
    while (i > 1 && same_place(&s->v[i - 1], &s->v[i - 2])) i--;
    if (i < 2) return 0;
    char sql[128];
    snprintf(sql, sizeof(sql), "SELECT kind='take-in' FROM main.jobs WHERE id=%lld", (long long)s->v[i - 1].job);
    return one(k->cat, sql) == 1;
}

/* ... or that it is here still though deleted in the other place: nobody put it
 * there. */
static int left_over(taking *k, int64_t node) { return unsettled_here(k, node, BD_PARTED_DELETED); }

/* Nothing is known of how the files of this root (as numbered here) are on
 * this PC (behind.c): the rows only say how they were backed up last. */
static int root_unknown(taking *k, int64_t root)
{
    sqlite3_stmt *q = st(k, Q_UNKNOWN, "SELECT EXISTS(SELECT 1 FROM main.settings WHERE key='catch_up.'||?1) OR EXISTS(SELECT 1 FROM temp.take_roots WHERE m=?1 AND added)");
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, root);
    int yes = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0);
    sqlite3_reset(q);
    return yes;
}

/* Job job read the folder of the root on this PC. */
static int job_looked(taking *k, int64_t root, int64_t job)
{
    sqlite3_stmt *q = st(k, Q_LOOKED, "SELECT 1 FROM main.folder_looks WHERE source_id=?1 AND job_id=?2");
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, root);
    sqlite3_bind_int64(q, 2, job);
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_reset(q);
    return yes;
}

/* They have a file other than their id at this place, there still or deleted. */
static int place_wanted(taking *k, int64_t root, const char *rel, int64_t id)
{
    sqlite3_stmt *q = st(k, Q_THEIRS_AT, "SELECT 1 FROM temp.take_roots r JOIN theirs.nodes x ON x.source_id=r.t AND x.rel_path=?2 AND x.is_dir=0 WHERE r.m=?1 AND x.id<>?3");
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, root);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, id);
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_reset(q);
    return yes;
}

static int64_t root_here(taking *k, int64_t root)
{
    sqlite3_stmt *q = st(k, Q_ROW, "SELECT m FROM temp.take_roots WHERE t=?1");
    int64_t m = 0;
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, root);
    if (sqlite3_step(q) == SQLITE_ROW) m = sqlite3_column_int64(q, 0);
    sqlite3_reset(q);
    return m;
}

/* The row here at a place; 0 none. */
static int64_t node_at(taking *k, int64_t root, const char *rel, int is_dir)
{
    int64_t id = 0;
    sqlite3_stmt *q = st(k, Q_FIND_AT, "SELECT id FROM main.nodes WHERE source_id=?1 AND rel_path=?2 AND is_dir=?3");
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, root);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 3, is_dir);
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_reset(q);
    char *fold = id ? NULL : bd_path_key(rel);
    if (fold && (q = st(k, Q_FIND_FOLD, "SELECT id FROM main.nodes WHERE source_id=?1 AND rel_fold=?2 AND is_dir=?3 ORDER BY deleted LIMIT 1")) != NULL) {
        sqlite3_bind_int64(q, 1, root);
        sqlite3_bind_text(q, 2, fold, -1, SQLITE_STATIC);
        sqlite3_bind_int(q, 3, is_dir);
        if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
        sqlite3_reset(q);
    }
    free(fold);
    return id;
}

/* The first job and place of each row here, for those with other numbers. */
static int births(bd_catalog *cat)
{
    return bd_exec(cat, "CREATE TEMP TABLE take_born(job INTEGER NOT NULL, rel_path TEXT NOT NULL, source_id INTEGER NOT NULL, is_dir INTEGER NOT NULL, id INTEGER NOT NULL,"
                        "  PRIMARY KEY(job, rel_path, source_id, is_dir, id)) WITHOUT ROWID;"
                        " INSERT INTO temp.take_born SELECT COALESCE((SELECT p.from_job FROM main.past p WHERE p.node_id=n.id ORDER BY p.from_job LIMIT 1), n.since),"
                        "  COALESCE((SELECT p.rel_path FROM main.past p WHERE p.node_id=n.id AND p.rel_path IS NOT NULL ORDER BY p.from_job LIMIT 1), n.rel_path),"
                        "  COALESCE((SELECT p.source_id FROM main.past p WHERE p.node_id=n.id AND p.rel_path IS NOT NULL ORDER BY p.from_job LIMIT 1), n.source_id), n.is_dir, n.id FROM main.nodes n");
}

/* The row here that is theirs id, whose story (in their numbers, places as
 * here) is s: 0 none; -1 an error. */
static int64_t node_find(taking *k, int64_t id, const story *s, int is_dir, int *how)
{
    const was *born = &s->v[0], *now = &s->v[s->n - 1];
    *how = HOW_ID;
    if (!job_is_new(k, born->job)) {
        int64_t job = job_here(k, born->job), found = 0;
        for (int all = 0; all < 2 && !found; all++) {
            /* Nearly always it has the number it has there. */
            sqlite3_stmt *q = !all ? st(k, Q_FIND_ID, "SELECT n.id FROM main.nodes n WHERE n.id=?1 AND n.is_dir=?5"
                                                      " AND COALESCE((SELECT p.from_job FROM main.past p WHERE p.node_id=n.id ORDER BY p.from_job LIMIT 1), n.since)=?2"
                                                      " AND COALESCE((SELECT p.rel_path FROM main.past p WHERE p.node_id=n.id AND p.rel_path IS NOT NULL ORDER BY p.from_job LIMIT 1), n.rel_path)=?4"
                                                      " AND ?3=?3")
                                   : NULL;
            if (all) {
                if (one(k->cat, "SELECT COUNT(*) FROM temp.sqlite_schema WHERE name='take_born'") == 0 && births(k->cat) != 0) return -1;
                q = st(k, Q_FIND_BIRTH, "SELECT id FROM temp.take_born WHERE job=?2 AND rel_path=?4 AND source_id=?3 AND is_dir=?5 AND ?1=?1");
            }
            if (!q) return -1;
            sqlite3_bind_int64(q, 1, id);
            sqlite3_bind_int64(q, 2, job);
            sqlite3_bind_int64(q, 3, born->root);
            sqlite3_bind_text(q, 4, born->rel, -1, SQLITE_STATIC);
            sqlite3_bind_int(q, 5, is_dir);
            if (sqlite3_step(q) == SQLITE_ROW) found = sqlite3_column_int64(q, 0);
            sqlite3_reset(q);
        }
        if (found) return found;
    }
    int64_t at = node_at(k, now->root, now->rel, is_dir);
    if (!at) return 0;
    /* The one of that name here is another file they know, moved there here. */
    story m = {0};
    if (story_read(k, 0, at, &m) != 0) {
        story_free(&m);
        return -1;
    }
    *how = job_is_ours(k, m.v[0].job) ? HOW_PLACE : HOW_BESIDE;
    /* ... or was, when both last had it, and has another place there now:
     * then this one is a file of its own, and gets the name once that one
     * has its new place (places_give). */
    if (*how == HOW_BESIDE) {
        for (size_t i = 0; i < m.n; i++) m.v[i].ours = job_is_ours(k, m.v[i].job);
        sqlite3_stmt *q = st(k, Q_THEIRS_ELSEWHERE, "SELECT 1 FROM theirs.nodes x JOIN temp.take_roots r ON r.t=x.source_id WHERE x.id=?1 AND x.is_dir=0 AND (r.m, x.rel_path) IS NOT (?2, ?3)");
        if (!q) {
            story_free(&m);
            return -1;
        }
        sqlite3_bind_int64(q, 1, at);
        sqlite3_bind_int64(q, 2, now->root);
        sqlite3_bind_text(q, 3, now->rel, -1, SQLITE_STATIC);
        int elsewhere = !is_dir && sqlite3_step(q) == SQLITE_ROW;
        sqlite3_reset(q);
        if (elsewhere && (!since_of(&m).moved || name_unsettled(k, at))) {
            *how = HOW_HELD;
            at = 0;
        }
    }
    story_free(&m);
    return at;
}

/* ---- one file ---------------------------------------------------------------------- */

typedef struct { int64_t id, seq; int ok, copied; char hash[BD_HASH_HEX_LEN + 1]; int64_t size, first, mine; int fresh, was_here; } their_version;

/* Theirs of node id, each as a version of node here (made when it is not
 * there); 0, or -1. */
static int versions_take(taking *k, int64_t id, int64_t node, their_version **out, size_t *n_out, int *added)
{
    sqlite3_stmt *q = st(k, Q_T_VERSIONS, "SELECT v.id, v.hash, v.size, v.mtime_ns, v.first_seen_ms, v.first_job, v.taken_job, COALESCE(v.current_seq,0),"
                                          " EXISTS(SELECT 1 FROM theirs.copies c JOIN temp.take_media t ON t.t=c.media_id JOIN main.media m ON m.id=t.m WHERE c.version_id=v.id AND c.state='ok' AND NOT drive_gone(m.standing)),"
                                          " v.taken_job IS NOT NULL OR EXISTS(SELECT 1 FROM theirs.copies c WHERE c.version_id=v.id)"
                                          " FROM theirs.versions v WHERE v.node_id=?1 ORDER BY v.version_no");
    if (!q) return -1;
    sqlite3_bind_int64(q, 1, id);
    size_t cap = 0;
    int rc, bad = 0;
    while (!bad && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (*n_out == cap) {
            cap = cap ? cap * 2 : 8;
            their_version *v = realloc(*out, cap * sizeof(*v));
            if (!v) { bad = 1; break; }
            *out = v;
        }
        their_version *v = &(*out)[*n_out];
        memset(v, 0, sizeof(*v));
        v->id = sqlite3_column_int64(q, 0);
        snprintf(v->hash, sizeof(v->hash), "%s", (const char *)sqlite3_column_text(q, 1));
        v->size = sqlite3_column_int64(q, 2);
        v->first = sqlite3_column_int64(q, 5);
        v->fresh = job_is_new(k, v->first);
        v->seq = sqlite3_column_int64(q, 7);
        v->ok = sqlite3_column_int(q, 8);
        v->copied = sqlite3_column_int(q, 9);
        (*n_out)++;
        if (!node) continue; /* only asked what there is */
        int64_t first = job_here(k, v->first), taken = sqlite3_column_type(q, 6) == SQLITE_NULL ? 0 : job_here(k, sqlite3_column_int64(q, 6));
        sqlite3_stmt *f = st(k, Q_M_VERSION, "SELECT id FROM main.versions WHERE node_id=?1 AND hash=?2");
        if (!f) { bad = 1; break; }
        sqlite3_bind_int64(f, 1, node);
        sqlite3_bind_text(f, 2, v->hash, -1, SQLITE_STATIC);
        if (sqlite3_step(f) == SQLITE_ROW) v->mine = sqlite3_column_int64(f, 0);
        sqlite3_reset(f);
        v->was_here = v->mine != 0;
        if (v->mine && !v->ok) { /* a drive has it that theirs did not know of */
            f = st(k, Q_M_COPIED, "SELECT EXISTS(SELECT 1 FROM main.copies c JOIN main.media m ON m.id=c.media_id WHERE c.version_id=?1 AND c.state='ok' AND NOT drive_gone(m.standing))");
            if (!f) { bad = 1; break; }
            sqlite3_bind_int64(f, 1, v->mine);
            if (sqlite3_step(f) == SQLITE_ROW && sqlite3_column_int(f, 0)) v->ok = v->copied = 1;
            sqlite3_reset(f);
        }
        if (v->mine) {
            f = st(k, Q_OLDER_JOB, "UPDATE main.versions SET first_job=MIN(first_job,?2), taken_job=CASE WHEN ?3 THEN MIN(COALESCE(taken_job,?3),?3) ELSE taken_job END"
                                   " WHERE id=?1 AND (first_job>?2 OR (?3 AND COALESCE(taken_job,?3+1)>?3))");
            if (!f) { bad = 1; break; }
            sqlite3_bind_int64(f, 1, v->mine);
            sqlite3_bind_int64(f, 2, first);
            sqlite3_bind_int64(f, 3, taken);
            bad = done(f) != 0;
        } else {
            f = st(k, Q_ADD_VERSION, "INSERT INTO main.versions(node_id, version_no, hash, size, mtime_ns, first_seen_ms, first_job, taken_job, looks)"
                                     " SELECT ?1, COALESCE((SELECT MAX(version_no) FROM main.versions WHERE node_id=?1),0)+1, ?2, ?3, ?4, ?5, ?6, NULLIF(?7,0), (SELECT looks FROM theirs.versions WHERE id=?8)");
            if (!f) { bad = 1; break; }
            sqlite3_bind_int64(f, 1, node);
            sqlite3_bind_text(f, 2, v->hash, -1, SQLITE_STATIC);
            sqlite3_bind_int64(f, 3, v->size);
            sqlite3_bind_int64(f, 4, sqlite3_column_int64(q, 3));
            sqlite3_bind_int64(f, 5, sqlite3_column_int64(q, 4));
            sqlite3_bind_int64(f, 6, first);
            sqlite3_bind_int64(f, 7, taken);
            sqlite3_bind_int64(f, 8, v->id);
            bad = done(f) != 0;
            v->mine = sqlite3_last_insert_rowid(k->cat->db);
            if (v->copied) k->st->versions++;
            *added = 1;
        }
        if (!bad && (f = st(k, Q_MAP_VERSION, "INSERT OR REPLACE INTO temp.take_versions VALUES(?1,?2)")) != NULL) {
            sqlite3_bind_int64(f, 1, v->id);
            sqlite3_bind_int64(f, 2, v->mine);
            bad = done(f) != 0;
        } else bad = 1;
    }
    sqlite3_reset(q);
    return bad || rc != SQLITE_DONE ? -1 : 0;
}

static const their_version *version_of(const their_version *v, size_t n, int64_t id)
{
    for (size_t i = 0; i < n; i++)
        if (v[i].id == id) return &v[i];
    return NULL;
}

static int parted_set(taking *k, int64_t node, int kind, int64_t version, const char *rel)
{
    sqlite3_stmt *q = st(k, Q_PARTED, "INSERT OR REPLACE INTO main.parted(node_id, kind, version_id, rel_path) VALUES(?1,?2,NULLIF(?3,0),?4)");
    if (!q) return -1;
    sqlite3_bind_int64(q, 1, node);
    sqlite3_bind_int(q, 2, kind);
    sqlite3_bind_int64(q, 3, version);
    if (rel) sqlite3_bind_text(q, 4, rel, -1, SQLITE_STATIC);
    return done(q);
}

/* What was said of earlier contents of the very same file there. */
static int parted_drop(taking *k, int64_t node, const their_version *v, size_t nv)
{
    for (size_t i = 0; i < nv; i++) {
        sqlite3_stmt *q = st(k, Q_PARTED_DROP, "DELETE FROM main.parted WHERE node_id=?1 AND kind=" BD_STR(BD_PARTED_CONTENTS) " AND version_id=?2");
        if (!q) return -1;
        sqlite3_bind_int64(q, 1, node);
        sqlite3_bind_int64(q, 2, v[i].mine);
        if (done(q) != 0) return -1;
    }
    return 0;
}

/* A new row at a place, deleted until it is said to be otherwise; its id. */
static int64_t node_add(taking *k, int64_t root, const char *rel, int is_dir, int64_t parent, int64_t since)
{
    sqlite3_stmt *q = st(k, Q_ADD_NODE, "INSERT INTO main.nodes(source_id, parent_id, rel_path, name, is_dir, last_seen_ms, rel_fold, since, deleted, deleted_ack, ctime_ns)"
                                    " VALUES(?1,NULLIF(?2,0),?3,?4,?5,0,?6,?7,1,1,CASE WHEN ?5 THEN NULL ELSE " BD_STR(BD_CTIME_READ_AGAIN) " END)");
    char *fold = bd_path_key(rel);
    if (!q) {
        free(fold);
        return 0;
    }
    sqlite3_bind_int64(q, 1, root);
    sqlite3_bind_int64(q, 2, parent);
    sqlite3_bind_text(q, 3, rel, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 4, bd_rel_basename(rel), -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 5, is_dir);
    if (fold) sqlite3_bind_text(q, 6, fold, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 7, since);
    int rc = done(q);
    free(fold);
    return rc == 0 ? sqlite3_last_insert_rowid(k->cat->db) : 0;
}

static int live(taking *k, int64_t id)
{
    char sql[96];
    snprintf(sql, sizeof(sql), "SELECT deleted=0 FROM main.nodes WHERE id=%lld", (long long)id);
    return one(k->cat, sql) == 1;
}

/* A folder has the place of this file in the other place, where the file is
 * deleted; here it is as both had it. Bringing the files up to date puts it
 * aside. */
static int gives_way(taking *k, int64_t file)
{
    if (left_over(k, file)) return 1;
    /* There, a file that waits can have the name of a folder too. */
    char sql[300];
    snprintf(sql, sizeof(sql), "SELECT 1 FROM main.nodes n JOIN temp.take_roots r ON r.m=n.source_id JOIN theirs.nodes x ON x.source_id=r.t AND x.rel_path=n.rel_path AND x.is_dir=0"
                               " WHERE n.id=%lld AND x.deleted=0", (long long)file);
    if (one(k->cat, sql) != 0) return 0;
    story s = {0};
    int yes = story_read(k, 0, file, &s) == 0 && s.n;
    for (size_t i = 0; i < s.n; i++) s.v[i].ours = job_is_ours(k, s.v[i].job);
    if (yes) {
        since_alike did = since_of(&s);
        yes = did.alike && !did.changed;
    }
    story_free(&s);
    return yes;
}

/* The folder of the file at rel, made or there again when alive is set: its
 * row, 0 when it is in the root itself, -1 when a file is in the way or on
 * an error (*bad). */
static int64_t folder_for(taking *k, int64_t root, const char *rel, int alive, int64_t since, int *bad)
{
    int64_t parent = 0;
    for (const char *e = strchr(rel, '/'); e; e = strchr(e + 1, '/')) {
        char *part = bd_sprintf("%.*s", (int)(e - rel), rel);
        if (!part) { *bad = 1; return -1; }
        int64_t id = node_at(k, root, part, 1), file = alive ? node_at(k, root, part, 0) : 0;
        if (file && live(k, file) && !gives_way(k, file)) {
            free(part);
            return -1;
        }
        if (!id) {
            id = node_add(k, root, part, 1, parent, since);
            char sql[128];
            snprintf(sql, sizeof(sql), "UPDATE main.nodes SET deleted=%d, deleted_ack=%d WHERE id=%lld", !alive, !alive, (long long)id);
            if (!id || bd_exec(k->cat, sql) != 0) *bad = 1;
        } else if (alive && !live(k, id)) {
            story s = {0};
            char sql[128];
            snprintf(sql, sizeof(sql), "UPDATE main.nodes SET " BD_SQL_IS_THERE " WHERE id=%lld", (long long)id);
            if (story_read(k, 0, id, &s) != 0) *bad = 1;
            else {
                was w = s.v[s.n - 1];
                w.state = 0;
                if (story_ends(k, &s, &w) != 0 || story_write(k, id, &s) != 0 || bd_exec(k->cat, sql) != 0) *bad = 1;
            }
            story_free(&s);
        }
        free(part);
        if (*bad) return -1;
        parent = id;
    }
    return parent;
}

/* A file whose row gets the place it has there: with all the others, once
 * every file was gone through, as one may get the place another leaves.
 * here: where its row is, or NULL for a new one, which has none yet. */
typedef struct moving {
    int64_t node, root, here_root;
    char *to, *here;
    story s;       /* what it was until this job */
    was end;       /* how it is in the end, but for the place */
    int alive, stays;
    int64_t left;  /* a file with the contents of this version is under the earlier name on this PC; 0 none */
    int64_t left_mtime, left_btime;
    int unread;    /* nodes.unread and unread_size of one that stays where it is here */
    int64_t unread_size;
} moving;

/* Takes over s. */
static int place_later(taking *k, int64_t node, const was *here, const was *to, story *s, const was *end, int left, int unread, int64_t unread_size)
{
    if (k->n_moves == k->cap_moves) {
        size_t cap = k->cap_moves ? k->cap_moves * 2 : 64;
        moving *v = realloc(k->moves, cap * sizeof(*v));
        if (!v) return -1;
        k->moves = v;
        k->cap_moves = cap;
    }
    moving *m = &k->moves[k->n_moves];
    memset(m, 0, sizeof(*m));
    m->node = node;
    m->root = to->root;
    m->to = bd_strdup(to->rel);
    m->here_root = here ? here->root : 0;
    m->here = here ? bd_strdup(here->rel) : NULL;
    m->end = *end;
    m->end.rel = NULL;
    m->alive = there(end);
    m->unread = unread;
    m->unread_size = unread_size;
    if (left) {
        m->left = here->version;
        m->left_mtime = here->mtime;
        m->left_btime = here->btime;
    }
    if (!m->to || (here && !m->here)) {
        free(m->to);
        free(m->here);
        return -1;
    }
    m->s = *s;
    memset(s, 0, sizeof(*s));
    k->n_moves++;
    return 0;
}

static void places_free(taking *k)
{
    for (size_t i = 0; i < k->n_moves; i++) {
        free(k->moves[i].to);
        free(k->moves[i].here);
        story_free(&k->moves[i].s);
    }
    free(k->moves);
    k->moves = NULL;
    k->n_moves = k->cap_moves = 0;
}

static int cmp_moving(const void *a, const void *b)
{
    int64_t x = ((const moving *)a)->node, y = ((const moving *)b)->node;
    return x < y ? -1 : x > y;
}

/* The row at a place is one that leaves it. */
static int leaves(const taking *k, int64_t node)
{
    moving want = {0}, *m;
    want.node = node;
    m = k->n_moves ? bsearch(&want, k->moves, k->n_moves, sizeof(want), cmp_moving) : NULL;
    return m && !m->stays;
}

static int place_set(taking *k, int64_t node, int64_t root, int64_t parent, const char *rel, int real)
{
    sqlite3_stmt *q = st(k, Q_PLACE, "UPDATE main.nodes SET source_id=?2, parent_id=NULLIF(?3,0), rel_path=?4, name=?5, rel_fold=?6 WHERE id=?1");
    char *fold = real ? bd_path_key(rel) : NULL;
    if (!q) {
        free(fold);
        return -1;
    }
    sqlite3_bind_int64(q, 1, node);
    sqlite3_bind_int64(q, 2, root);
    sqlite3_bind_int64(q, 3, parent);
    sqlite3_bind_text(q, 4, rel, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 5, bd_rel_basename(rel), -1, SQLITE_STATIC);
    if (fold) sqlite3_bind_text(q, 6, fold, -1, SQLITE_STATIC);
    int rc = done(q);
    free(fold);
    return rc;
}

/* What keeps the row of m from its place: another that stays there, or, for
 * a file that is there, a folder of that name or a file where one must be. */
static int place_held(taking *k, const moving *m)
{
    int64_t at = node_at(k, m->root, m->to, 0);
    if (at && at != m->node && !leaves(k, at)) return 1;
    if (!m->alive) return 0;
    int64_t dir = node_at(k, m->root, m->to, 1);
    if (dir && live(k, dir)) return 1;
    int held = 0;
    for (const char *e = strchr(m->to, '/'); e && !held; e = strchr(e + 1, '/')) {
        char *part = bd_sprintf("%.*s", (int)(e - m->to), m->to);
        int64_t file = part ? node_at(k, m->root, part, 0) : 0;
        held = !part || (file && !leaves(k, file) && live(k, file) && !gives_way(k, file));
        free(part);
    }
    return held;
}

/* The file under the earlier name of m is there still. Where another file has
 * that name now, it is an older one of that; else it is one of its own that is
 * here though it is gone from there in the other place. 0, or -1. */
static int left_here(taking *k, const moving *m)
{
    char sql[900];
    int bad = 0;
    int64_t at = node_at(k, m->here_root, m->here, 0);
    if (at && live(k, at)) {
        snprintf(sql, sizeof(sql), "SELECT unread FROM main.nodes WHERE id=%lld", (long long)at);
        if (one(k->cat, sql) != BD_UNREAD_MISSING_NO) return 0;
        k->st->missing--;
        k->st->older++;
        snprintf(sql, sizeof(sql), "UPDATE main.nodes SET unread=" BD_STR(BD_UNREAD_OLDER_NO) ", unread_size=(SELECT size FROM main.versions WHERE id=%lld) WHERE id=%lld",
                 (long long)m->left, (long long)at);
        return bd_exec(k->cat, sql);
    }
    int64_t parent = folder_for(k, m->here_root, m->here, 1, k->job, &bad); /* a folder that is to come there gives way until then */
    if (bad) return -1;
    if (parent < 0) return 0;
    int fresh = !at;
    if (fresh && !(at = node_add(k, m->here_root, m->here, 0, parent, k->job))) return -1;
    snprintf(sql, sizeof(sql),
             "INSERT INTO main.versions(node_id, version_no, hash, size, mtime_ns, first_seen_ms, first_job, looks)"
             " SELECT %lld, COALESCE((SELECT MAX(version_no) FROM main.versions WHERE node_id=%lld),0)+1, v.hash, v.size, %lld, %lld, %lld, v.looks FROM main.versions v WHERE v.id=%lld"
             "  AND NOT EXISTS(SELECT 1 FROM main.versions o WHERE o.node_id=%lld AND o.hash=v.hash)",
             (long long)at, (long long)at, (long long)m->left_mtime, (long long)bd_now_ms(), (long long)k->job, (long long)m->left, (long long)at);
    if (bd_exec(k->cat, sql) != 0) return -1;
    snprintf(sql, sizeof(sql),
             "UPDATE main.nodes SET " BD_SQL_IS_THERE ", parent_id=NULLIF(%lld,0), mtime_ns=%lld, btime_ns=%lld,"
             " (current_version_id, size)=(SELECT o.id, o.size FROM main.versions v JOIN main.versions o ON o.node_id=%lld AND o.hash=v.hash WHERE v.id=%lld) WHERE id=%lld",
             (long long)parent, (long long)m->left_mtime, (long long)m->left_btime, (long long)at, (long long)m->left, (long long)at);
    if (!fresh) bd_history_as(k->cat, k->job);
    bad = bd_exec(k->cat, sql) != 0;
    bd_history_as(k->cat, -1);
    snprintf(sql, sizeof(sql), "INSERT OR REPLACE INTO main.parted(node_id, kind, version_id) SELECT id, " BD_STR(BD_PARTED_DELETED) ", current_version_id FROM main.nodes WHERE id=%lld", (long long)at);
    k->st->deleted++;
    return bad || bd_exec(k->cat, sql) != 0 ? -1 : 0;
}

/* The file of m, which was to get another place and stays, is on this PC as
 * it was: as it was backed up last, an older version of that, or one that is
 * deleted in the other place. 0, or -1. */
static int stays_here(taking *k, moving *m)
{
    char sql[600];
    if (!m->alive) {
        if (!m->left) return 0;
        bd_history_as(k->cat, k->job);
        snprintf(sql, sizeof(sql),
                 "UPDATE main.nodes SET " BD_SQL_IS_THERE ", unread=0, unread_ms=NULL, unread_size=NULL, current_version_id=%lld, size=(SELECT size FROM main.versions WHERE id=%lld), mtime_ns=%lld, btime_ns=%lld WHERE id=%lld",
                 (long long)m->left, (long long)m->left, (long long)m->left_mtime, (long long)m->left_btime, (long long)m->node);
        int rc = bd_exec(k->cat, sql);
        bd_history_as(k->cat, -1);
        if (rc != 0 || parted_set(k, m->node, BD_PARTED_DELETED, m->left, NULL) != 0) return -1;
        m->end.state = 0;
        m->end.version = m->left;
        m->end.mtime = m->left_mtime;
        m->end.btime = m->left_btime;
        k->st->deleted++;
        return 0;
    }
    snprintf(sql, sizeof(sql), "SELECT unread FROM main.nodes WHERE id=%lld", (long long)m->node);
    int64_t was_marked = one(k->cat, sql);
    if (was_marked < 0) return -1;
    if (was_marked == m->unread) return 0;
    k->st->missing += (m->unread == BD_UNREAD_MISSING_NO) - (was_marked == BD_UNREAD_MISSING_NO);
    k->st->older += (m->unread == BD_UNREAD_OLDER_NO) - (was_marked == BD_UNREAD_OLDER_NO);
    char size[32] = "NULL";
    if (m->unread && m->unread != BD_UNREAD_MISSING_NO && m->unread_size >= 0) snprintf(size, sizeof(size), "%lld", (long long)m->unread_size);
    snprintf(sql, sizeof(sql), "UPDATE main.nodes SET unread=%d, unread_ms=CASE WHEN %d THEN COALESCE(unread_ms, (SELECT started_ms FROM main.jobs WHERE id=%lld)) END, unread_size=%s WHERE id=%lld",
             m->unread, m->unread, (long long)k->job, size, (long long)m->node);
    return bd_exec(k->cat, sql);
}

static bd_status places_give(taking *k)
{
    if (!k->n_moves) return BD_OK;
    qsort(k->moves, k->n_moves, sizeof(*k->moves), cmp_moving);
    /* One that cannot leave holds the place of another. */
    for (int again = 1; again;) {
        again = 0;
        for (size_t i = 0; i < k->n_moves; i++)
            if (!k->moves[i].stays && place_held(k, &k->moves[i])) again = k->moves[i].stays = 1;
    }
    char tmp[64];
    for (size_t i = 0; i < k->n_moves; i++) {
        moving *m = &k->moves[i];
        snprintf(tmp, sizeof(tmp), "\001%lld", (long long)m->node);
        if (!m->stays && m->here && place_set(k, m->node, m->here_root, 0, tmp, 0) != 0) return fails(k);
    }
    for (size_t i = 0; i < k->n_moves; i++) {
        moving *m = &k->moves[i];
        char *other = NULL;
        int bad = 0;
        if (m->stays && m->here) {
            /* It keeps the name it has here, and the file is there under it. */
            if (stays_here(k, m) != 0) return fails(k);
            if (m->alive && m->root == m->here_root) {
                if (parted_set(k, m->node, BD_PARTED_NAME, 0, m->to) != 0) return fails(k);
                k->st->renamed++;
            }
            m->end.root = m->here_root;
            m->end.rel = m->here;
        } else {
            for (int n = 1; m->stays && n < 10000; n++) {
                free(other);
                other = bd_sprintf("%s (from the other copy of this database %d)", m->to, n);
                if (!other) return fails(k);
                if (!node_at(k, m->root, other, 0) && !node_at(k, m->root, other, 1)) break;
            }
            m->end.root = m->root;
            m->end.rel = other ? other : m->to;
            int64_t parent = folder_for(k, m->root, m->end.rel, m->alive, k->job, &bad);
            if (bad || place_set(k, m->node, m->root, parent > 0 ? parent : 0, m->end.rel, 1) != 0) {
                free(other);
                return fails(k);
            }
        }
        bad = story_ends(k, &m->s, &m->end) != 0 || story_write(k, m->node, &m->s) != 0;
        free(other);
        if (bad) return fails(k);
    }
    for (size_t i = 0; i < k->n_moves; i++)
        if (k->moves[i].left && !k->moves[i].stays && left_here(k, &k->moves[i]) != 0) return fails(k);
    places_free(k);
    return BD_OK;
}

/* Folders that both knew, that are gone there, and that nothing is in here any
 * more. (One whose files all moved has no row there at all.) 0, or -1. */
static int folders_gone(taking *k)
{
    int rc = 0;
    for (int again = 1; again && !rc;) {
        sqlite3_stmt *q;
        int64_t *ids = NULL;
        size_t n = 0, cap = 0;
        int step;
        again = 0;
        if (sqlite3_prepare_v2(k->cat->db,
                               "SELECT n.id, n.since FROM temp.take_roots r CROSS JOIN main.nodes n ON n.source_id=r.m WHERE NOT r.added AND n.is_dir=1 AND n.deleted=0 AND n.rel_path<>''"
                               " AND NOT EXISTS(SELECT 1 FROM main.nodes c WHERE c.parent_id=n.id AND c.deleted=0)"
                               " AND NOT EXISTS(SELECT 1 FROM theirs.nodes x WHERE x.source_id=r.t AND x.rel_path=n.rel_path AND x.is_dir=1 AND x.deleted=0)",
                               -1, &q, NULL) != SQLITE_OK)
            return -1;
        while (!rc && (step = sqlite3_step(q)) == SQLITE_ROW) {
            if (job_is_ours(k, sqlite3_column_int64(q, 1))) continue;
            if (n == cap) {
                size_t c = cap ? cap * 2 : 32;
                int64_t *more = realloc(ids, c * sizeof(*more));
                if (!more) {
                    rc = -1;
                    break;
                }
                ids = more;
                cap = c;
            }
            ids[n++] = sqlite3_column_int64(q, 0);
        }
        if (!rc && step != SQLITE_DONE) rc = -1;
        sqlite3_finalize(q);
        bd_history_as(k->cat, k->job);
        for (size_t i = 0; !rc && i < n; i++) {
            char sql[128];
            snprintf(sql, sizeof(sql), "UPDATE main.nodes SET deleted=1, deleted_ack=1 WHERE id=%lld", (long long)ids[i]);
            rc = bd_exec(k->cat, sql);
            again = 1;
        }
        bd_history_as(k->cat, -1);
        free(ids);
    }
    return rc;
}

/* The version of a file that is here in place of its last one (nodes.unread
 * BD_UNREAD_OLDER), by its size; 0 not known, -1 an error. */
static int64_t older_here(taking *k, int64_t node)
{
    char sql[300];
    snprintf(sql, sizeof(sql), "SELECT COALESCE((SELECT v.id FROM main.nodes n JOIN main.versions v ON v.node_id=n.id AND v.id<>n.current_version_id AND v.size=n.unread_size"
                               " WHERE n.id=%lld ORDER BY v.version_no DESC LIMIT 1),0)", (long long)node);
    return one(k->cat, sql);
}

/* What a side got from a backup cut off, though the other saw the file since
 * (bd_seen_since; node: the file there): the other side went on from there, and
 * it is no change of this one. Not where the other began anew in between, on a
 * PC that never had these contents. How many; -1. */
static int reads_known(taking *k, int theirs, story *s, int64_t node)
{
    int n = 0;
    for (size_t i = 0; k->n_read[theirs] && node && i < s->n; i++) {
        const later_read *r = NULL;
        for (size_t x = 0; s->v[i].ours && x < k->n_read[theirs]; x++)
            if (k->read[theirs][x].job == s->v[i].job) r = &k->read[theirs][x];
        if (!r) continue;
        const char *other = theirs ? "main" : "theirs";
        int64_t seen = bd_seen_since(k->cat, other, node, r->at);
        if (seen < 0) return -1;
        if (!seen) continue;
        char sql[240];
        snprintf(sql, sizeof(sql), "SELECT EXISTS(SELECT 1 FROM %s.lines WHERE began_ms>%lld AND began_ms<=(SELECT started_ms FROM %s.jobs WHERE id=%lld))", other, (long long)r->at.ms, other, (long long)seen);
        int64_t anew = one(k->cat, sql);
        if (anew < 0) return -1;
        if (!anew) s->v[i].ours = 0, n++;
    }
    return n;
}

/* What the file held last there never got a copy: counted, and named. older:
 * an older version of it did. */
static void never_backed(taking *k, const was *now, int older)
{
    enum { NAMED = 50 };
    char sql[96];
    if (++k->st->never_backed > NAMED) return;
    sqlite3_stmt *q;
    snprintf(sql, sizeof(sql), "SELECT name FROM main.sources WHERE id=%lld", (long long)now->root);
    if (sqlite3_prepare_v2(k->cat->db, sql, -1, &q, NULL) != SQLITE_OK) return;
    const char *root = sqlite3_step(q) == SQLITE_ROW ? (const char *)sqlite3_column_text(q, 0) : NULL;
    bd_logf(k->log, k->log_ctx, older ? "%s/%s: what it held last there was never backed up; the drives have an older version of it" : "%s/%s was never backed up there: no drive has it", root ? root : "?", now->rel);
    sqlite3_finalize(q);
}

static bd_status file_take(taking *k, int64_t id, int is_dir)
{
    bd_catalog *cat = k->cat;
    story t = {0}, m = {0}, all = {0};
    their_version *v = NULL;
    size_t nv = 0;
    int how = 0, added = 0, bad = 0;
    bd_status s = BD_OK;
    if (story_read(k, 1, id, &t) != 0) goto fail;
    for (size_t i = 0; i < t.n; i++) {
        t.v[i].ours = job_is_new(k, t.v[i].job);
        t.v[i].root = root_here(k, t.v[i].root);
        /* A root they have no more: where it was in the one it is in now. */
        if (!t.v[i].root) t.v[i].root = -1;
    }
    for (size_t i = t.n; i-- > 0;)
        if (t.v[i].root < 0 && i + 1 < t.n) t.v[i].root = t.v[i + 1].root;
    if (t.v[t.n - 1].root < 0) goto fail;
    int64_t node = node_find(k, id, &t, is_dir, &how);
    if (node < 0) goto fail;
    if (is_dir && node) goto map;
    int held = !node && how == HOW_HELD;
    if (!node) how = HOW_NEW;
    was now = t.v[t.n - 1]; /* as they have it, in numbers of theirs */
    as_backed_up(&now);     /* what a skip list left out there is for the one here to leave out */
    if (!node && !is_dir) {
        /* A file never backed up is only on the other PC, once each drive was
         * gone through. In a folder that nobody looked into here yet it is a
         * file of the lost PC, as it is in a database recovered from that copy:
         * a restore, or the scan, says that nothing brings it. */
        if (versions_take(k, id, 0, &v, &nv, &added) != 0) goto fail;
        int copied = 0;
        for (size_t i = 0; i < nv; i++) copied |= v[i].copied;
        if (!copied && !k->may && !(there(&now) && root_unknown(k, now.root))) {
            if (there(&now)) never_backed(k, &now, 0);
            goto map;
        }
        free(v);
        v = NULL;
        nv = 0;
    }
    if (!node) {
        int64_t parent = folder_for(k, now.root, now.rel, 0, job_here(k, t.v[0].job), &bad);
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "\001new %lld", (long long)id);
        if (bad || !(node = node_add(k, now.root, held ? tmp : now.rel, is_dir, parent > 0 ? parent : 0, job_here(k, t.v[0].job)))) goto fail;
    } else if (story_read(k, 0, node, &m) != 0) goto fail;
    for (size_t i = 0; i < m.n; i++) m.v[i].ours = job_is_ours(k, m.v[i].job);
    int overruled = is_dir ? 0 : reads_known(k, 0, &m, id);
    if (overruled < 0 || (!is_dir && reads_known(k, 1, &t, node) < 0)) goto fail;
    if (!is_dir && versions_take(k, id, node, &v, &nv, &added) != 0) goto fail;

    /* Their last contents that a drive has. */
    since_alike t_did = since_backed_up(&t), m_did = since_of(&m);
    /* What is here came from a backup cut off, and they saw the file after it:
     * what they have now is the later one, though it is what it was before. */
    if (overruled && !t_did.changed) t_did.changed = 1, t_did.from = 0;
    for (size_t i = 0; i < nv && k->may && there(&now); i++) v[i].ok |= v[i].id == now.version;
    const their_version *last = version_of(v, nv, now.version), *want = last;
    if (last && !last->ok) {
        want = NULL;
        for (size_t i = 0; i < nv; i++)
            if (v[i].ok && (!want || v[i].seq > want->seq)) want = &v[i];
        if (last->fresh && !last->copied && there(&now)) never_backed(k, &now, want != NULL);
    }
    /* What the person there has not settled yet is no change of theirs: a file
     * deleted or renamed on this PC, say, that is there as it was. */
    char open_sql[200];
    snprintf(open_sql, sizeof(open_sql), "SELECT COALESCE(SUM(DISTINCT 1<<kind),0) FROM theirs.parted WHERE node_id=%lld AND kind IN (" BD_STR(BD_PARTED_NAME) "," BD_STR(BD_PARTED_DELETED) ")", (long long)id);
    int64_t unsettled = one(cat, open_sql);
    if (unsettled < 0) goto fail;
    if (unsettled & (1 << BD_PARTED_NAME)) t_did.moved = 0;
    if ((unsettled & (1 << BD_PARTED_DELETED)) && (!t_did.from || !last || t_did.from == last->id)) t_did.changed = 0;
    int t_moved = t_did.alike && t_did.moved;
    int t_gone = (now.state & BD_PAST_DELETED) && !(now.state & BD_PAST_LEFT_OUT) && t_did.changed;

    /* In numbers of here. */
    for (size_t i = 0; i < t.n; i++) {
        const their_version *x = version_of(v, nv, t.v[i].version);
        t.v[i].version = x ? x->mine : 0;
        t.v[i].job = job_here(k, t.v[i].job);
    }
    now = t.v[t.n - 1];
    as_backed_up(&now);
    for (size_t i = 0; i < t.n; i++)
        if (i && t.v[i].job < t.v[i - 1].job) t.v[i].job = t.v[i - 1].job;

    char sql[1200];
    if (how == HOW_NEW) {
        if (story_join(&m, &t, &all) != 0) goto fail;
        int64_t root_active;
        snprintf(sql, sizeof(sql), "SELECT active FROM main.sources WHERE id=%lld", (long long)now.root);
        root_active = root_unknown(k, now.root) ? 2 : one(cat, sql);
        int alive = there(&now) && (is_dir || want || (last && root_active == 2));
        int64_t parent = folder_for(k, now.root, now.rel, alive && (!is_dir || root_active == 2), k->job, &bad), other = alive ? node_at(k, now.root, now.rel, !is_dir) : 0;
        if (bad) goto fail;
        int blocked = alive && (parent < 0 || (other && live(k, other)));
        was end = now;
        /* A folder is here once a file in it waits to be brought here. */
        if (blocked || (!alive && there(&now)) || (is_dir && root_active != 2)) end.state = BD_PAST_DELETED;
        else if (alive && !is_dir) {
            /* Its last one, though no drive may have that: what is brought here
             * in its place is then named as an older one. */
            end.version = (last ? last : want)->mine;
            end.state = 0;
        }
        int left = (end.state & BD_PAST_LEFT_OUT) != 0, gone = (end.state & BD_PAST_DELETED) != 0 || left;
        /* In a root whose files are known here: not here. In any other the
         * next scan says. */
        int missing = !gone && !is_dir && root_active != 2;
        snprintf(sql, sizeof(sql),
                 "UPDATE main.nodes SET parent_id=NULLIF(%lld,0), deleted=%d, deleted_ack=%d, left_out=%d, current_version_id=NULLIF(%lld,0), mtime_ns=%lld, btime_ns=%lld,"
                 " (size, attrs)=(SELECT COALESCE((SELECT size FROM main.versions WHERE id=%lld), size), attrs FROM theirs.nodes WHERE id=%lld), unread=%d, unread_ms=%s WHERE id=%lld",
                 (long long)(parent > 0 ? parent : 0), gone, gone, left, (long long)end.version, (long long)end.mtime, (long long)end.btime, (long long)end.version, (long long)id,
                 missing ? BD_UNREAD_MISSING_NO : 0, missing ? "(SELECT started_ms FROM main.jobs WHERE id=(SELECT MAX(id) FROM main.jobs))" : "NULL", (long long)node);
        if (left) end.state |= BD_PAST_DELETED;
        if (bd_exec(cat, sql) != 0 || (held ? place_later(k, node, NULL, &now, &all, &end, 0, 0, 0) : story_ends(k, &all, &end) != 0 || story_write(k, node, &all) != 0)) goto fail;
        if (blocked && !is_dir && want && parted_set(k, node, BD_PARTED_CONTENTS, want->mine, NULL) != 0) goto fail;
        if (blocked && !is_dir && want) k->st->both++;
        if (!is_dir) k->st->files++;
        if (missing) k->st->missing++;
        goto map;
    }

    /* Known here. How it is here, and what changed on either side since the
     * two had it alike. */
    was here = m.v[m.n - 1];
    snprintf(sql, sizeof(sql), "SELECT unread FROM main.nodes WHERE id=%lld", (long long)node);
    int unread = (int)one(cat, sql), behind = unread >= BD_UNREAD_OLDER_NO;
    snprintf(sql, sizeof(sql), "SELECT COALESCE(CASE WHEN unread<>0 THEN unread_size END, size, -1) FROM main.nodes WHERE id=%lld", (long long)node);
    int64_t size_here = one(cat, sql);
    /* No scan found it in its folder on this PC, or that it is not: its row
     * only says how it was backed up last, and does so again. */
    int unknown = how != HOW_BESIDE && !behind && root_unknown(k, here.root) && !job_looked(k, here.root, here.job);
    /* Nor did any look at it where a skip rule leaves it out (look_left_out_of). */
    int back = (unknown || behind) && as_backed_up(&here);
    if (back) m_did = since_backed_up(&m);
    int over = how != HOW_BESIDE && left_over(k, node);
    int m_changed = (m_did.changed && !over) || (here.state & ~(BD_PAST_DELETED | BD_PAST_LEFT_OUT)) != 0, m_moved = m_did.moved && !name_unsettled(k, node);
    /* What the file is to be here: as for a new one, the last they had. But in
     * a folder looked into, only when a drive has a later one than is here. */
    const their_version *to = last && (unknown || (want && want->mine != here.version)) ? last : want;
    int t_changed = there(&now) && to && t_did.changed && t_did.from != (unknown || !want ? to : want)->id;
    int not_here = unknown || (how != HOW_BESIDE && (unread == BD_UNREAD_MISSING_NO || !there(&here)));
    /* It gets the place it has there; with a file on this PC that is so only
     * where another file has its name now, there or here, or it is in
     * another root. The file under the earlier name is then for a scan to
     * tell of, and it is not here itself. */
    /* An older version waited here for one that is deleted there: it waits for
     * nothing then. It is what is still here, though deleted. */
    if (unread == BD_UNREAD_OLDER_NO && how != HOW_BESIDE && t_gone && !m_changed && there(&here)) {
        int64_t old = older_here(k, node);
        if (old < 0) goto fail;
        if (old) {
            here.version = old;
            snprintf(sql, sizeof(sql), "SELECT mtime_ns FROM main.versions WHERE id=%lld", (long long)old);
            here.mtime = one(cat, sql);
            snprintf(sql, sizeof(sql), "UPDATE main.nodes SET unread=0, unread_size=NULL, unread_ms=NULL, current_version_id=%lld, size=%lld, mtime_ns=%lld,"
                                       " ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) ", data_size=NULL, data_bytes=NULL WHERE id=%lld",
                     (long long)old, (long long)size_here, (long long)here.mtime, (long long)node);
            if (bd_exec(cat, sql) != 0) goto fail;
            k->st->older--;
            unread = behind = 0;
        }
    }
    int64_t was_older = unread == BD_UNREAD_OLDER_NO && t_moved ? older_here(k, node) : 0; /* before the row says otherwise */
    if (was_older < 0) goto fail;
    /* What had the place then may leave it now. */
    if (how != HOW_BESIDE && !t_moved && t_did.alike && there(&now) && !same_place(&here, &now) && held_here(k, &m)) t_moved = 1, m_moved = 0;
    int moves = how != HOW_BESIDE && t_moved && !m_moved && !same_place(&here, &now), renamed = 0;
    /* Deleted there, and nobody looked here yet: the place it has here is one
     * that a scan of another folder gave it by its contents, and those may be
     * another file's there. That one is to have the place. */
    if (how != HOW_BESIDE && t_gone && unknown && !m_changed && !same_place(&here, &now)) moves = 1;
    int64_t at = moves ? node_at(k, now.root, now.rel, 0) : 0;
    if (moves && !not_here && !(here.root != now.root || place_wanted(k, here.root, here.rel, id) || (at && at != node))) moves = 0, renamed = 1;
    if (how != HOW_BESIDE && t_moved && !m_moved) { /* the name it was to get before that */
        snprintf(sql, sizeof(sql), "DELETE FROM main.parted WHERE node_id=%lld AND kind=" BD_STR(BD_PARTED_NAME), (long long)node);
        if (bd_exec(cat, sql) != 0) goto fail;
    }
    if (over && t.v[t.n - 1].ours && there(&now)) { /* and there again in the other place */
        snprintf(sql, sizeof(sql), "DELETE FROM main.parted WHERE node_id=%lld AND kind=" BD_STR(BD_PARTED_DELETED), (long long)node);
        if (bd_exec(cat, sql) != 0) goto fail;
    }
    /* What they have now is what is here: nothing is apart any more. */
    if (how != HOW_BESIDE && there(&now) && there(&here) && !behind && last && last->mine == here.version && parted_drop(k, node, v, nv) != 0) goto fail;
    was end = here;
    int older = 0, both = 0, mark = unread;
    if (here.state & BD_PAST_LEFT_OUT) {
        /* What a skip list leaves out here is not asked about. */
        moves = renamed = 0;
    } else if (t_changed && to->mine != here.version) {
        const their_version *same = NULL; /* what is here, as one of theirs */
        for (size_t i = 0; i < nv; i++)
            if (v[i].mine == here.version) same = &v[i];
        /* Changed here too: to what they had meanwhile, and went on from; or
         * from what they have now, which this one knew before; or apart. */
        if (how != HOW_BESIDE && (!m_changed || (there(&here) && same && same->fresh && same->was_here && same->id != to->id))) older = 1;
        else if (want && want->mine != here.version && !want->was_here) both = 1;
    } else if (t_changed && !there(&here) && !m_changed) {
        older = 1; /* there again on the other PC */
    }
    if (how != HOW_BESIDE && story_join(&m, &t, &all) != 0) goto fail;
    if (((older && !there(&here)) || back) && !moves) {
        int64_t parent = folder_for(k, here.root, here.rel, 1, k->job, &bad), other = node_at(k, here.root, here.rel, 1);
        if (bad) goto fail;
        if (parent < 0 || (other && live(k, other))) {
            both = older && want != NULL;
            older = 0;
            if (back) end.state |= BD_PAST_DELETED | BD_PAST_LEFT_OUT;
            back = 0;
        }
    }
    int gone = how != HOW_BESIDE && t_gone && !m_changed && there(&here);
    /* The first scan here found it before anything was known of it: what they
     * had, and deleted since. */
    for (size_t i = 0; how == HOW_PLACE && t_gone && m.n == 1 && there(&here) && !unread && i < nv; i++) gone |= v[i].copied && v[i].mine == here.version;
    if (gone && (not_here || moves)) end.state = BD_PAST_DELETED;
    if (older) {
        end.version = to->mine;
        end.state = 0;
        snprintf(sql, sizeof(sql), "SELECT mtime_ns FROM main.versions WHERE id=%lld", (long long)to->mine);
        end.mtime = one(cat, sql);
        end.btime = now.btime;
        if (parted_drop(k, node, v, nv) != 0) goto fail;
    }
    /* What is so of the file on this PC then; and should another hold the
     * place it was to get (stays_here). */
    int stays = unknown ? 0 : older && !behind ? there(&here) ? BD_UNREAD_OLDER_NO : BD_UNREAD_MISSING_NO : unread;
    if (!there(&end)) mark = older || end.state != here.state ? 0 : unread;
    else if (moves ? root_unknown(k, now.root) : unknown) mark = 0;
    else if (moves) mark = BD_UNREAD_MISSING_NO;
    else if (older && !behind) mark = there(&here) ? BD_UNREAD_OLDER_NO : BD_UNREAD_MISSING_NO;
    if (mark != unread || older || back || end.state != here.state) {
        snprintf(sql, sizeof(sql),
                 "UPDATE main.nodes SET unread_ms=CASE WHEN %d<%d THEN NULL WHEN unread>=%d THEN unread_ms ELSE (SELECT started_ms FROM main.jobs WHERE id=%lld) END,"
                 " unread_size=CASE WHEN %d<>%d THEN NULL WHEN unread>=%d THEN unread_size ELSE size END, unread=%d, cloud=CASE WHEN %d THEN 0 ELSE cloud END, deleted=%d, deleted_ack=%d, left_out=(%d AND left_out<>0),"
                 " current_version_id=NULLIF(%lld,0), size=COALESCE((SELECT size FROM main.versions WHERE id=%lld), size), mtime_ns=%lld, btime_ns=%lld,"
                 " ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN) ", data_size=NULL, data_bytes=NULL WHERE id=%lld",
                 mark, BD_UNREAD_OLDER_NO, BD_UNREAD_OLDER_NO, (long long)k->job, mark, BD_UNREAD_OLDER_NO, BD_UNREAD_OLDER_NO, mark, mark >= BD_UNREAD_OLDER_NO || older, !there(&end), !there(&end), !there(&end),
                 (long long)end.version, (long long)end.version, (long long)end.mtime, (long long)end.btime, (long long)node);
        if (bd_exec(cat, sql) != 0) goto fail;
        k->st->older += (mark == BD_UNREAD_OLDER_NO) - (unread == BD_UNREAD_OLDER_NO);
        k->st->missing += (mark == BD_UNREAD_MISSING_NO) - (unread == BD_UNREAD_MISSING_NO);
    }
    if (both) {
        if (parted_drop(k, node, v, nv) != 0 || parted_set(k, node, BD_PARTED_CONTENTS, want->mine, NULL) != 0) goto fail;
        k->st->both++;
    }
    if (gone && there(&end)) {
        if (parted_set(k, node, BD_PARTED_DELETED, here.version, NULL) != 0) goto fail;
        k->st->deleted++;
    }
    if (renamed && there(&here) && there(&now)) {
        int64_t dir = node_at(k, now.root, now.rel, 1);
        if (!(dir && live(k, dir))) {
            if (parted_set(k, node, BD_PARTED_NAME, 0, now.rel) != 0) goto fail;
            k->st->renamed++;
        }
    }
    /* The file under the earlier name, as one of its versions. */
    int64_t left = !moves || not_here || !there(&here) ? 0 : !unread ? here.version : unread == BD_UNREAD_OLDER_NO ? was_older : 0;
    if (left && unread) {
        here.version = left;
        snprintf(sql, sizeof(sql), "SELECT mtime_ns FROM main.versions WHERE id=%lld", (long long)left);
        here.mtime = one(cat, sql);
    }
    if (how != HOW_BESIDE &&
        (moves ? place_later(k, node, &here, &now, &all, &end, left != 0, stays, size_here) != 0 : story_ends(k, &all, &end) != 0 || story_write(k, node, &all) != 0)) goto fail;
map:
    if (node && added) {
        snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO temp.take_order VALUES(%lld)", (long long)node);
        if (bd_exec(cat, sql) != 0) goto fail;
    }
    {
        sqlite3_stmt *q = st(k, Q_MAP_NODE, "INSERT OR REPLACE INTO temp.take_nodes VALUES(?1,?2,?3)");
        if (!q) goto fail;
        sqlite3_bind_int64(q, 1, id);
        sqlite3_bind_int64(q, 2, node);
        sqlite3_bind_int(q, 3, how);
        if (done(q) != 0) goto fail;
    }
    if (0) {
fail:
        s = fails(k);
    }
    story_free(&t);
    story_free(&m);
    story_free(&all);
    free(v);
    return s;
}

/* The numbers of a file's versions follow the time they were found in, on
 * either PC, but for the contents it has here now, which stay the highest
 * where they were; and which was current last follows its history. */
static int versions_order(taking *k)
{
    bd_catalog *cat = k->cat;
    if (bd_exec(cat,
                "CREATE TEMP TABLE take_no(id INTEGER PRIMARY KEY, no INTEGER NOT NULL, seq INTEGER NOT NULL);"
                " INSERT INTO temp.take_no SELECT v.id,"
                "  ROW_NUMBER() OVER (PARTITION BY v.node_id ORDER BY v.id IS n.current_version_id AND v.first_job>=COALESCE((SELECT MAX(x.first_job) FROM main.versions x"
                "    WHERE x.node_id=v.node_id AND x.id NOT IN (SELECT m FROM temp.take_versions)),0), v.first_job, v.version_no),"
                "  ROW_NUMBER() OVER (PARTITION BY v.node_id ORDER BY v.id IS n.current_version_id,"
                "    COALESCE((SELECT MAX(p.from_job) FROM main.past p WHERE p.node_id=v.node_id AND p.version_id=v.id), v.first_job), COALESCE(v.current_seq,0), v.version_no)"
                "  FROM temp.take_order o CROSS JOIN main.nodes n ON n.id=o.id JOIN main.versions v ON v.node_id=n.id;"
                " UPDATE main.versions SET version_no=-version_no WHERE id IN (SELECT id FROM temp.take_no);"
                " UPDATE main.versions SET (version_no, current_seq)=(SELECT no, seq FROM temp.take_no t WHERE t.id=versions.id) WHERE id IN (SELECT id FROM temp.take_no);"
                " DROP TABLE temp.take_no") != 0)
        return -1;
    return 0;
}

static bd_status files_take(taking *k)
{
    bd_catalog *cat = k->cat;
    if (bd_exec(cat,
                "DROP TABLE IF EXISTS temp.take_nodes; DROP TABLE IF EXISTS temp.take_versions; DROP TABLE IF EXISTS temp.take_order;"
                " DROP TABLE IF EXISTS temp.take_todo; DROP TABLE IF EXISTS temp.take_born; DROP TABLE IF EXISTS temp.take_no;"
                " CREATE TEMP TABLE take_nodes(t INTEGER PRIMARY KEY, m INTEGER NOT NULL, how INTEGER NOT NULL);"
                " CREATE TEMP TABLE take_versions(t INTEGER PRIMARY KEY, m INTEGER NOT NULL);"
                " CREATE TEMP TABLE take_order(id INTEGER PRIMARY KEY);"
                " CREATE TEMP TABLE take_todo(id INTEGER PRIMARY KEY);"
                /* What one of their jobs this database lacks had a part in. */
                " INSERT OR IGNORE INTO temp.take_todo SELECT id FROM theirs.nodes WHERE since IN (SELECT t FROM temp.take_jobs WHERE added);"
                " INSERT OR IGNORE INTO temp.take_todo SELECT node_id FROM theirs.past WHERE to_job IN (SELECT t FROM temp.take_jobs WHERE added);"
                " INSERT OR IGNORE INTO temp.take_todo SELECT node_id FROM theirs.versions WHERE first_job IN (SELECT t FROM temp.take_jobs WHERE added);"
                " INSERT OR IGNORE INTO temp.take_todo SELECT v.node_id FROM theirs.copies c JOIN theirs.versions v ON v.id=c.version_id WHERE c.job IN (SELECT t FROM temp.take_jobs WHERE added)") != 0)
        return fails(k);
    /* Folders first, each after the one it is in. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.is_dir FROM temp.take_todo t CROSS JOIN theirs.nodes n ON n.id=t.id ORDER BY n.is_dir DESC, CASE WHEN n.is_dir THEN n.rel_path END, n.id", -1, &q, NULL) != SQLITE_OK)
        return fails(k);
    int rc;
    bd_status s = BD_OK;
    while (s == BD_OK && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (bd_cancelled(cat)) s = bd_fail_cancelled(cat);
        else s = file_take(k, sqlite3_column_int64(q, 0), sqlite3_column_int(q, 1));
    }
    if (s == BD_OK && rc != SQLITE_DONE) s = fails(k);
    sqlite3_finalize(q);
    if (s == BD_OK) s = places_give(k);
    if (s == BD_OK && folders_gone(k) != 0) s = fails(k);
    /* Deleted there, but the same contents are at that place there as well: a
     * file renamed over another, which each database told apart by itself. It
     * is right here, and is not one to delete. */
    if (s == BD_OK && bd_exec(cat, "DELETE FROM main.parted WHERE kind=" BD_STR(BD_PARTED_DELETED) " AND node_id IN (SELECT n.id FROM main.parted d JOIN main.nodes n ON n.id=d.node_id"
                                   " JOIN main.versions v ON v.id=n.current_version_id JOIN temp.take_roots r ON r.m=n.source_id"
                                   " JOIN theirs.nodes o ON o.source_id=r.t AND o.rel_path=n.rel_path AND o.is_dir=0 AND o.deleted=0"
                                   " JOIN theirs.versions w ON w.id=o.current_version_id AND w.hash=v.hash WHERE d.kind=" BD_STR(BD_PARTED_DELETED) ")") != 0) s = fails(k);
    if (s == BD_OK) k->st->deleted -= sqlite3_changes64(cat->db);
    return s;
}

/* ---- copies -------------------------------------------------------------------------- */

/* The version here of their version id of their node; 0: this database
 * dropped the file, or never knew it. */
static int64_t version_here(taking *k, int64_t version, int64_t node, const char *hash)
{
    int64_t m = mapped(k, Q_MAPPED_VERSION, "SELECT m FROM temp.take_versions WHERE t=?1", version, NULL);
    if (m > 0) return m;
    int how = 0;
    int64_t at = mapped(k, Q_MAPPED_NODE, "SELECT m, how FROM temp.take_nodes WHERE t=?1", node, &how);
    if (at < 0) {
        /* Not touched by any job this database lacks. */
        story s = {0};
        if (story_read(k, 1, node, &s) == 0) {
            for (size_t i = 0; i < s.n; i++) s.v[i].root = root_here(k, s.v[i].root);
            at = node_find(k, node, &s, 0, &how);
            if (how != HOW_ID) at = 0; /* stopped tracking it here (bd_deleted_forget) */
        }
        story_free(&s);
        if (at < 0) return -1;
        sqlite3_stmt *q = st(k, Q_MAP_NODE, "INSERT OR REPLACE INTO temp.take_nodes VALUES(?1,?2,?3)");
        if (!q) return -1;
        sqlite3_bind_int64(q, 1, node);
        sqlite3_bind_int64(q, 2, at);
        sqlite3_bind_int(q, 3, how);
        if (done(q) != 0) return -1;
    }
    if (!at) return 0;
    sqlite3_stmt *f = st(k, Q_M_VERSION, "SELECT id FROM main.versions WHERE node_id=?1 AND hash=?2");
    if (!f) return -1;
    m = 0;
    sqlite3_bind_int64(f, 1, at);
    sqlite3_bind_text(f, 2, hash, -1, SQLITE_STATIC);
    if (sqlite3_step(f) == SQLITE_ROW) m = sqlite3_column_int64(f, 0);
    sqlite3_reset(f);
    return m;
}

#define NEWS(c) "MAX(" c ".written_ms, COALESCE(" c ".last_quick_check_ms,0), COALESCE(" c ".last_full_check_ms,0))"

static bd_status copies_take(taking *k)
{
    bd_catalog *cat = k->cat;
    if (bd_exec(cat,
                "DROP TABLE IF EXISTS temp.take_copies;"
                " CREATE TEMP TABLE take_copies AS SELECT x.id AS t, x.version_id AS version, tv.node_id AS node, tv.hash AS hash, d.m AS media, c.id AS mine,"
                "  mv.hash=tv.hash AS same, x.state='ok' AS ok, c.state='ok' AS mine_ok, c.state='missing' AS mine_gone, " NEWS("x") " AS news, " NEWS("c") " AS mine_news"
                "  FROM theirs.copies x CROSS JOIN temp.take_media d ON d.t=x.media_id CROSS JOIN theirs.versions tv ON tv.id=x.version_id"
                "  LEFT JOIN main.copies c ON c.media_id=d.m AND c.path_on_media=x.path_on_media LEFT JOIN main.versions mv ON mv.id=c.version_id"
                "  WHERE c.id IS NULL OR mv.hash<>tv.hash OR (c.state, c.written_ms, c.last_quick_check_ms, c.last_full_check_ms)"
                "   IS NOT (x.state, x.written_ms, x.last_quick_check_ms, x.last_full_check_ms);"
                " CREATE INDEX temp.take_copies_mine ON take_copies(mine);"
                /* One and the same on both sides: what was found last, and of
                 * two at one time the worse. */
                " UPDATE main.copies SET (state, stored_size, stored_mtime_ns, encrypted, written_ms, last_quick_check_ms, last_full_check_ms)="
                "  (SELECT x.state, x.stored_size, x.stored_mtime_ns, x.encrypted, x.written_ms, x.last_quick_check_ms, x.last_full_check_ms"
                "   FROM temp.take_copies y JOIN theirs.copies x ON x.id=y.t WHERE y.mine=copies.id)"
                "  WHERE id IN (SELECT mine FROM temp.take_copies WHERE same AND (news>mine_news OR (news=mine_news AND mine_ok AND NOT ok)))") != 0)
        return fails(k);
    sqlite3_stmt *q, *drop, *add, *held, *worse, *plain;
    if (sqlite3_prepare_v2(cat->db, "SELECT t, version, node, hash, media, mine, ok, mine_ok, news, mine_news, mine_gone FROM temp.take_copies WHERE NOT COALESCE(same,0) ORDER BY t", -1, &q, NULL) != SQLITE_OK) return fails(k);
    drop = add = held = worse = plain = NULL;
    int bad = sqlite3_prepare_v2(cat->db, "DELETE FROM main.copies WHERE id=?1", -1, &drop, NULL) != SQLITE_OK ||
              sqlite3_prepare_v2(cat->db, "INSERT INTO main.copies(version_id, media_id, path_on_media, encrypted, stored_size, stored_mtime_ns, written_ms, job, last_quick_check_ms, last_full_check_ms, state)"
                                          " SELECT ?2, ?3, path_on_media, encrypted, stored_size, stored_mtime_ns, written_ms, ?4, last_quick_check_ms, last_full_check_ms,"
                                          "  CASE WHEN ?5 THEN 'missing' ELSE state END FROM theirs.copies WHERE id=?1", -1, &add, NULL) != SQLITE_OK ||
              sqlite3_prepare_v2(cat->db, "SELECT id, state='ok', encrypted, path_on_media FROM main.copies WHERE version_id=?1 AND media_id=?2", -1, &held, NULL) != SQLITE_OK ||
              sqlite3_prepare_v2(cat->db, "UPDATE main.copies SET state='missing' WHERE id=?1", -1, &worse, NULL) != SQLITE_OK ||
              sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO main.plain_left(media_id, path_on_media, version_id, source_id, rel_path)"
                                          " SELECT ?2, x.path_on_media, v.id, n.source_id, n.rel_path FROM theirs.copies x JOIN main.versions v ON v.id=?3 JOIN main.nodes n ON n.id=v.node_id"
                                          " WHERE x.id=?1 AND x.encrypted=0", -1, &plain, NULL) != SQLITE_OK;
    int rc = SQLITE_DONE;
    while (!bad && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t t = sqlite3_column_int64(q, 0), media = sqlite3_column_int64(q, 4), mine = sqlite3_column_int64(q, 5);
        int ok = sqlite3_column_int(q, 6), mine_ok = sqlite3_column_int(q, 7), missing = 0;
        int64_t v = version_here(k, sqlite3_column_int64(q, 1), sqlite3_column_int64(q, 2), (const char *)sqlite3_column_text(q, 3));
        if (v < 0) bad = 1;
        if (v <= 0) continue;
        if (mine) {
            /* Two contents at one place: the one found last is the one that
             * can be there. When both say theirs is, neither counts until
             * the drive was gone through again: at once, when it is plugged
             * in. That the one of here is not there says nothing against
             * theirs, whenever it was found: it speaks for it. Read again
             * then, too, when something was there that was not right. */
            int damaged = ok && !mine_ok && !sqlite3_column_int(q, 10);
            missing = ok && (mine_ok || (damaged && media == k->drive));
            if (missing) {
                char due[128];
                snprintf(due, sizeof(due), "INSERT OR REPLACE INTO main.settings(key, value) VALUES('unlisted_due:%lld','1')", (long long)media);
                if ((bad = bd_exec(cat, due) != 0) != 0) break;
                k->st->look_again = 1;
            }
            if (!(ok && !mine_ok) && sqlite3_column_int64(q, 8) <= sqlite3_column_int64(q, 9)) {
                sqlite3_bind_int64(worse, 1, mine);
                if (missing) bad = done(worse) != 0;
                continue;
            }
            sqlite3_bind_int64(drop, 1, mine);
            if ((bad = done(drop) != 0) != 0) break;
        }
        int64_t other = 0;
        int other_ok = 0, other_sealed = 0;
        sqlite3_bind_int64(held, 1, v);
        sqlite3_bind_int64(held, 2, media);
        if (sqlite3_step(held) == SQLITE_ROW) {
            other = sqlite3_column_int64(held, 0);
            other_ok = sqlite3_column_int(held, 1);
            other_sealed = sqlite3_column_int(held, 2);
        }
        sqlite3_reset(held);
        if (other && (other_ok || !ok || missing)) {
            /* The drive has these contents twice; one is told of. A plain
             * one beside an encrypted one is worth knowing. */
            if (other_sealed && ok) {
                sqlite3_bind_int64(plain, 1, t);
                sqlite3_bind_int64(plain, 2, media);
                sqlite3_bind_int64(plain, 3, v);
                bad = done(plain) != 0;
            }
            continue;
        }
        if (other) {
            sqlite3_bind_int64(drop, 1, other);
            if ((bad = done(drop) != 0) != 0) break;
        }
        sqlite3_stmt *j;
        int64_t job = 1;
        if (sqlite3_prepare_v2(cat->db, "SELECT job FROM theirs.copies WHERE id=?1", -1, &j, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(j, 1, t);
            if (sqlite3_step(j) == SQLITE_ROW) job = job_here(k, sqlite3_column_int64(j, 0));
            sqlite3_finalize(j);
        }
        sqlite3_bind_int64(add, 1, t);
        sqlite3_bind_int64(add, 2, v);
        sqlite3_bind_int64(add, 3, media);
        sqlite3_bind_int64(add, 4, job);
        sqlite3_bind_int(add, 5, missing);
        bad = done(add) != 0;
        k->st->copies += ok && !missing;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(drop);
    sqlite3_finalize(add);
    sqlite3_finalize(held);
    sqlite3_finalize(worse);
    sqlite3_finalize(plain);
    if (bad || rc != SQLITE_DONE) return fails(k);
    return bd_exec(cat, "DROP TABLE temp.take_copies;"
                        " INSERT OR IGNORE INTO main.plain_left(media_id, path_on_media, version_id, source_id, rel_path)"
                        "  SELECT d.m, p.path_on_media, v.m, r.m, p.rel_path FROM theirs.plain_left p JOIN temp.take_media d ON d.t=p.media_id JOIN temp.take_versions v ON v.t=p.version_id"
                        "  JOIN temp.take_roots r ON r.t=p.source_id WHERE NOT EXISTS(SELECT 1 FROM main.copies c WHERE c.media_id=d.m AND c.path_on_media=p.path_on_media)") == 0
               ? BD_OK
               : fails(k);
}

/* What they starred, or set to be encrypted, since the two parted; and the
 * settings of roots only they knew. */
static int marks_take(taking *k)
{
    static const char *const T[] = {"stars", "encrypt_paths"};
    char sql[600];
    for (int i = 0; i < 2; i++) {
        snprintf(sql, sizeof(sql),
                 "INSERT OR IGNORE INTO main.%s(source_id, rel_path, added_ms, after_job) SELECT r.m, x.rel_path, x.added_ms, (SELECT m FROM temp.take_jobs WHERE t<=x.after_job ORDER BY t DESC LIMIT 1)"
                 " FROM theirs.%s x JOIN temp.take_roots r ON r.t=x.source_id WHERE EXISTS(SELECT 1 FROM temp.take_jobs WHERE t<=x.after_job)"
                 "  AND x.after_job>=COALESCE((SELECT MAX(t) FROM temp.take_jobs WHERE NOT added AND t<(SELECT MIN(t) FROM temp.take_jobs WHERE added)),0)", T[i], T[i]);
        if (bd_exec(k->cat, sql) != 0) return -1;
    }
    snprintf(sql, sizeof(sql),
             "INSERT OR IGNORE INTO main.settings(key, value) SELECT 'skip_list.'||r.m, x.value FROM temp.take_roots r JOIN theirs.settings x ON x.key='skip_list.'||r.t WHERE r.added;"
             " INSERT OR REPLACE INTO main.settings(key, value) SELECT 'catch_up.'||m, 'taken in' FROM temp.take_roots WHERE added;");
    return bd_exec(k->cat, sql);
}

/* Their changes of many files at once (alarms): with them this database knows
 * which of what comes with the copy such a change left, whichever of the two a
 * PC was recovered from. What waits there for the person's word waits here. One
 * that both had when they parted, and that was accepted there, is accepted here
 * when nothing was found here since that is part of it. What went from its folder here,
 * not known there, is settled by no yes given there (deletions 0). */
static int alarms_take(taking *k)
{
    bd_catalog *cat = k->cat;
#define OURS(j) "(" j " NOT IN (SELECT m FROM temp.take_jobs))"
#define JOB(c) "(SELECT m+(t<x." c ") FROM temp.take_jobs WHERE t<=x." c " ORDER BY t DESC LIMIT 1)"
#define GONE_HERE(cond) "EXISTS(SELECT 1 FROM main.nodes n WHERE n.deleted<>0 AND " OURS("n.since") " AND " cond ")"
    int64_t first = one(cat, "SELECT COALESCE((SELECT MIN(first_job) FROM main.alarms WHERE accepted_job IS NULL),0)");
    if (bd_exec(cat, "DROP TABLE IF EXISTS temp.take_alarms;"
                     " CREATE TEMP TABLE take_alarms AS SELECT r.m AS src, " JOB("first_job") " AS first, " JOB("found_job") " AS found,"
                     "  CASE WHEN x.accepted_job IS NOT NULL THEN MAX(" JOB("accepted_job") ", " JOB("first_job") "+(x.accepted_job>x.first_job)) END AS accepted, x.how AS how, x.deletions AS deletions, x.answered_ms AS answered"
                     "  FROM theirs.alarms x LEFT JOIN temp.take_roots r ON r.t=x.source_id WHERE x.source_id IS NULL OR r.m IS NOT NULL;"
                     " UPDATE main.alarms SET (accepted_job, answered_ms)=(SELECT MAX(a.accepted), MAX(a.answered) FROM temp.take_alarms a WHERE a.src IS alarms.source_id AND a.found=alarms.found_job) WHERE accepted_job IS NULL"
                     "  AND EXISTS(SELECT 1 FROM temp.take_alarms a WHERE a.src IS alarms.source_id AND a.found=alarms.found_job AND a.accepted IS NOT NULL)"
                     "  AND NOT EXISTS(SELECT 1 FROM main.versions v WHERE v.first_job>=alarms.first_job AND v.version_no>1 AND " OURS("v.first_job") ") AND NOT " GONE_HERE("n.since>=alarms.first_job") ";"
                     " INSERT INTO main.alarms(source_id, first_job, found_job, accepted_job, how, deletions, answered_ms)"
                     "  SELECT a.src, a.first, a.found, a.accepted, MAX(a.how, " BD_STR(BD_ALARM_BROUGHT) "),"
                     "   a.deletions AND NOT (a.accepted IS NOT NULL AND " GONE_HERE("n.since<=a.accepted") "), a.answered FROM temp.take_alarms a"
                     "  WHERE NOT EXISTS(SELECT 1 FROM main.alarms o WHERE o.source_id IS a.src AND o.found_job=a.found AND (o.accepted_job IS NOT NULL OR a.accepted IS NULL));"
                     " DROP TABLE temp.take_alarms") != 0)
        return -1;
#undef OURS
#undef JOB
#undef GONE_HERE
    int64_t now = one(cat, "SELECT COALESCE((SELECT MIN(first_job) FROM main.alarms WHERE accepted_job IS NULL),0)");
    if (first < 0 || now < 0 || (first != now && bd_alarms_changed(cat, !first || (now && now < first) ? now : first) != 0)) return -1;
    return 0;
}

/* ---- all of it ------------------------------------------------------------------------ */

static int64_t job_begin(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t id = 0, now = bd_now_ms();
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO main.jobs(kind, started_ms, finished_ms, status, changed) VALUES('take-in',?1,?1,'done',1)", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, now);
    if (sqlite3_step(q) == SQLITE_DONE) id = sqlite3_last_insert_rowid(cat->db);
    sqlite3_finalize(q);
    return id;
}

/* The key of the database at path (its header h) into key: 1 when it is one
 * of the open database's or secret opens it, 0 when it has none that is
 * needed; else the error. */
static bd_status key_for(bd_catalog *cat, const char *path, const bd_dbheader *h, const char *secret, int recovery, uint8_t key[32], int *have)
{
    bd_pf_report rep;
    *have = 0;
    int sealed = (h->flags & BD_DBH_ENCRYPTED) != 0;
    if (cat->have_key) {
        memcpy(key, cat->key, 32);
        *have = 1;
        if (!sealed || bd_pf_unpack(path, key, NULL, &rep) != BD_PF_WRONG_KEY) return BD_OK;
        *have = 0;
    }
    if (secret) {
        int rc = recovery ? bd_unwrap_recovery_block(secret, h->recovery_block, key) : bd_unwrap_key_block(secret, h->key_block, key);
        if (rc == -1) return bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
        if (rc != 0) return bd_fail(cat, BD_ERR_PASSPHRASE, "that does not open the copy of the database on the drive");
        *have = 1;
        return BD_OK;
    }
    return sealed ? bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase of the copy of the database on the drive") : BD_OK;
}

/* Both keys, when they are not one: 0 the same or only one side encrypts,
 * 1 theirs is to be this database's too, -1 two of them. */
static int keys_differ(bd_catalog *cat, const bd_dbheader *h)
{
    static const uint8_t none[BD_KEY_BLOCK];
    char mine[64] = "";
    if (memcmp(h->key_block, none, sizeof(none)) == 0) return 0;
    if (!bd_catalog_has_passphrase(cat)) return 1;
    sqlite3_stmt *q;
    int differ = 0;
    bd_setting_get(cat, "key_id", mine, sizeof(mine));
    if (sqlite3_prepare_v2(cat->db, "SELECT value FROM theirs.settings WHERE key='key_id'", -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW) differ = strcmp((const char *)sqlite3_column_text(q, 0), mine) != 0;
    sqlite3_finalize(q);
    if (!differ) return 0;
    return one(cat, "SELECT EXISTS(SELECT 1 FROM theirs.copies WHERE encrypted<>0) OR EXISTS(SELECT 1 FROM theirs.media WHERE encrypted<>0) OR EXISTS(SELECT 1 FROM theirs.encrypt_paths)") ? -1 : 0;
}

/* The number here of the drive that the copy is on; 0 none. Of two disks with
 * the drive's ID, the one it is on. */
static int64_t copy_drive(bd_catalog *cat, const char *copy)
{
    char *dir = bd_folder_of(copy), *id = dir && *dir ? bd_path_join(dir, BD_MEDIA_FILE) : NULL;
    bd_media_file mf;
    int64_t media = id && bd_media_file_read(id, &mf) == 0 && strcmp(mf.catalog_uuid, cat->uuid) == 0 ? bd_media_id_for_uuid(cat, mf.media_uuid) : 0;
    int64_t other = media && bd_has_other_disks(cat, media) ? bd_other_disk_of_folder(cat, media, dir) : 0;
    free(id);
    free(dir);
    return other ? other : media;
}

/* All that the copy knows is held here, but for files beside it on the drive
 * that a backup had read again (unlisted.c). */
static int copy_apart(bd_catalog *cat, const char *copy)
{
    int64_t media = copy_drive(cat, copy);
    return media && bd_unlisted_apart(cat, media);
}

/* The whole files on the drive the copy is on that it does not list, as a
 * backup cut off leaves them: recorded in it, as unpacked here, before it is
 * held against this database. What matches nothing it knows may be known
 * here: the drive is looked through once more afterwards. */
static void files_unlisted(bd_catalog *cat, const char *copy, const uint8_t *key, bd_take_in_stats *stats, char uuid[64], int *through, bd_log_fn log, void *log_ctx)
{
    char *dir = bd_strdup(copy);
    size_t n = dir ? strlen(dir) : 0;
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\') n--;
    if (n > 1) dir[n - 1] = '\0';
    char *id = n > 1 ? bd_path_join(dir, BD_MEDIA_FILE) : NULL;
    bd_media_file mf;
    sqlite3_stmt *q;
    int64_t media = 0;
    if (id && bd_media_file_read(id, &mf) == 0 && strcmp(mf.catalog_uuid, cat->uuid) == 0 &&
        sqlite3_prepare_v2(cat->db, "SELECT id FROM theirs.media WHERE uuid=? COLLATE NOCASE", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, mf.media_uuid, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) media = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    bd_unlisted u;
    memset(&u, 0, sizeof(u));
    if (media) {
        bd_status s = bd_unlisted_find(cat, "theirs", media, dir, key, &u);
        stats->unlisted = u.taken;
        stats->unlisted_unread = u.unread;
        stats->reread = u.newer;
        if (u.named == 1) bd_logf(log, log_ctx, "1 whole copy on the drive that still had the temp name of a backup cut off has its own name now");
        else if (u.named) bd_logf(log, log_ctx, "%lld whole copies on the drive that still had the temp names of a backup cut off have their own names now", (long long)u.named);
        snprintf(uuid, 64, "%s", mf.media_uuid);
        *through = s == BD_OK && u.whole;
        stats->look_again = s != BD_OK || !u.whole || u.unknown;
    }
    free(id);
    free(dir);
}

bd_status bd_take_in(bd_catalog *cat, const char *copy, const char *secret, int recovery, bd_take_in_stats *stats, bd_log_fn log, void *log_ctx)
{
    static const char *const TEMP[] = {"take_jobs", "take_media", "take_roots", "take_nodes", "take_versions", "take_order", "take_todo", "take_born", "take_copies", "take_set_up", "took_saves"};
    bd_take_in_stats local;
    taking k;
    bd_look l;
    bd_pf_report rep;
    bd_dbheader h;
    uint8_t key[32];
    char drive[64] = "";
    int have = 0, attached = 0, bad = 0, through = 0;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    memset(&k, 0, sizeof(k));
    memset(&l, 0, sizeof(l));
    k.cat = cat;
    k.st = stats;
    k.log = log;
    k.log_ctx = log_ctx;
    bd_cancel_reset(cat);
    if (cat->jobs_open || !sqlite3_get_autocommit(cat->db)) return bd_fail(cat, BD_ERR_LOCKED, "wait until the job that runs is done");
    bd_status s = bd_catalog_can_write(cat);
    if (s != BD_OK) return s;
    int d = bd_dbh_read(copy, &h);
    stats->damaged = d == BD_DBH_DAMAGED;
    if (d != BD_DBH_OK || !(h.flags & BD_DBH_PACKED))
        return bd_copy_status(cat, copy, d == BD_DBH_CANNOT_READ ? BD_PF_NOT_FOUND : d == BD_DBH_OTHER_FORMAT ? BD_PF_OTHER_FORMAT : BD_PF_NOT_OURS, &rep);
    if (memcmp(h.catalog_id, bd_pf_header(cat->pf)->catalog_id, 16) != 0)
        return bd_fail(cat, BD_ERR_INVALID, "%s is a copy of another database, not of this one", copy);
    /* What is known of the files here, first: a scan that failed may not have
     * got to it. */
    if (bd_behind_opened(cat) != 0) return bd_fail_db(cat, "take in what the other copy of the database knows");
    if (bd_line_holds(cat, &h) && !copy_apart(cat, copy)) {
        stats->known = 1;
        return BD_OK;
    }
    if ((s = key_for(cat, copy, &h, secret, recovery, key, &have)) != BD_OK) return s;
    int rc = bd_look_open(copy, have ? key : NULL, 1, &l, &rep);
    /* Damaged, or not to be read while its drive is there: not a temp folder
     * that is full. */
    bad = rc == BD_PF_DAMAGED || (rc == BD_PF_IO && strncmp(rep.text, "the copy", 8) == 0 && bd_dbh_read(copy, &h) == BD_DBH_OK);
    s = bd_copy_status(cat, copy, rc, &rep);
    if (s == BD_OK && bd_pf_attach(l.pf, cat->db, "theirs") != SQLITE_OK) s = fails(&k);
    else if (s == BD_OK) attached = 1;
    if (s == BD_OK && bd_there_repair(cat, "theirs") != 0) s = fails(&k);
    if (s == BD_OK && sqlite3_exec(cat->db, "PRAGMA theirs.journal_mode=MEMORY", NULL, NULL, NULL) == SQLITE_OK) files_unlisted(cat, copy, have ? key : NULL, stats, drive, &through, log, log_ctx);
    int keys = s == BD_OK ? keys_differ(cat, &h) : 0;
    if (keys < 0)
        s = bd_fail(cat, BD_ERR_INVALID, "this database and the copy on the drive were each set to encrypt after they parted, with a key of its own. One database cannot open what both encrypted, "
                                         "so keep both: this one, and the other recovered into a file of its own");
    /* Before the rest: what is encrypted with their key needs it, and a cut in
     * between leaves a database that opens with their passphrase and knows
     * no more than before. */
    if (s == BD_OK && keys > 0) {
        static const uint8_t none[BD_KEY_BLOCK];
        char id[64] = "", enc[8] = "";
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT (SELECT value FROM theirs.settings WHERE key='key_id'), (SELECT value FROM theirs.settings WHERE key='encrypt_catalog')", -1, &q, NULL) == SQLITE_OK) {
            if (sqlite3_step(q) == SQLITE_ROW) {
                snprintf(id, sizeof(id), "%s", sqlite3_column_text(q, 0) ? (const char *)sqlite3_column_text(q, 0) : "");
                snprintf(enc, sizeof(enc), "%s", sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : "");
            }
            sqlite3_finalize(q);
        }
        if (strcmp(enc, "1") == 0 && !have) s = bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase of the copy of the database on the drive");
        if (s == BD_OK && bd_pf_set_key_blocks(cat->pf, h.key_block, memcmp(h.recovery_block, none, sizeof(none)) ? h.recovery_block : NULL, &rep) != BD_PF_OK)
            s = bd_fail_io(cat, BD_ERR_IO, EIO, "nothing was changed, as the database could not be written");
        if (s == BD_OK && id[0]) bd_setting_set(cat, "key_id", id);
        if (s == BD_OK && have) bd_catalog_set_key(cat, key);
        stats->passphrase = s == BD_OK;
        if (s == BD_OK && strcmp(enc, "1") == 0) {
            /* Not with another database attached. */
            bd_exec(cat, "DETACH theirs");
            attached = 0;
            s = bd_catalog_set_file_encrypted(cat, 1);
            if (s == BD_OK && bd_pf_attach(l.pf, cat->db, "theirs") != SQLITE_OK) s = fails(&k);
            else if (s == BD_OK) attached = 1;
        }
    }
    if (s == BD_OK && bd_exec(cat, "BEGIN IMMEDIATE") != 0) s = fails(&k);
    else if (s == BD_OK) {
        k.drive = drive[0] ? copy_drive(cat, copy) : 0;
        /* job_as -1: what is written of the past is written here. */
        bd_history_as(cat, -1);
        if (bd_exec(cat, "PRAGMA defer_foreign_keys=ON") != 0 || media_join(&k) != 0 || roots_join(&k) != 0 || jobs_join(&k) != 0 || jobs_add(cat) != 0 || drives_news(cat) != 0 || media_facts(cat) != 0 || drives_held(cat) != 0 ||
            media_due(&k, through ? k.drive : 0) != 0 ||
            (k.job = job_begin(cat)) <= 0)
            s = fails(&k);
        if (s == BD_OK) s = files_take(&k);
        if (s == BD_OK && k.drive) disk_settled(&k);
        if (s == BD_OK) s = copies_take(&k);
        if (s == BD_OK && (versions_order(&k) != 0 || marks_take(&k) != 0 || alarms_take(&k) != 0 || bd_behind_marks_tidy(cat) != 0)) s = fails(&k);
        if (s == BD_OK) stats->jobs = one(cat, "SELECT COUNT(*) FROM temp.take_jobs j JOIN main.jobs x ON x.id=j.m WHERE j.added AND x.kind='backup'");
        char sql[256], save[37], line[37];
        bd_id_text(h.save_id, save);
        bd_id_text(h.line_id, line);
        snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO temp.took_saves VALUES('%s','%s',%lld)", save, line, (long long)h.number);
        if (s == BD_OK && (bd_exec(cat, "DROP TABLE IF EXISTS temp.took_saves; CREATE TEMP TABLE took_saves(save_id TEXT PRIMARY KEY, line_id TEXT, number INTEGER);"
                                        " INSERT INTO temp.took_saves SELECT save_id, line_id, number FROM theirs.saves") != 0 ||
                           bd_exec(cat, sql) != 0 || bd_line_took(cat, &h) != 0))
            s = fails(&k);
        for (size_t i = 0; i < sizeof(k.q) / sizeof(k.q[0]); i++) sqlite3_finalize(k.q[i]);
        if (s == BD_OK && bd_audit_on()) {
            char differs[256];
            if (bd_history_audit(cat, differs, sizeof(differs)) != 0) s = bd_fail(cat, BD_ERR_DB, "%s", differs);
        }
        if (s == BD_OK && bd_commit(cat) != 0) s = fails(&k);
        if (s != BD_OK && !sqlite3_get_autocommit(cat->db)) bd_exec(cat, "ROLLBACK");
        bd_history_as(cat, 0);
        if (s != BD_OK) bd_line_header(cat);
    }
    for (size_t i = 0; i < sizeof(TEMP) / sizeof(TEMP[0]); i++) {
        char sql[64];
        snprintf(sql, sizeof(sql), "DROP TABLE IF EXISTS temp.%s", TEMP[i]);
        sqlite3_exec(cat->db, sql, NULL, NULL, NULL);
    }
    if (attached) sqlite3_exec(cat->db, "DETACH theirs", NULL, NULL, NULL);
    bd_look_close(&l);
    bd_wipe(key, sizeof(key));
    places_free(&k);
    free(k.mine.v);
    free(k.theirs.v);
    free(k.read[0]);
    free(k.read[1]);
    if (s == BD_OK) {
        bd_applog("took in what %s knows: %lld backups, %lld versions, %lld copies; %lld older here, %lld not here, %lld changed in both", copy, (long long)stats->jobs,
                  (long long)stats->versions, (long long)stats->copies, (long long)stats->older, (long long)stats->missing, (long long)stats->both);
        bd_recover_lacks_known(cat);
        if (drive[0]) stats->media_id = k.drive ? k.drive : bd_media_id_for_uuid(cat, drive);
        if (stats->media_id) {
            if (!stats->look_again) {
                bd_unlisted none;
                memset(&none, 0, sizeof(none));
                bd_unlisted_keep(cat, stats->media_id, &none);
            }
            bd_unlisted_due_set(cat, stats->media_id, stats->look_again);
        }
        /* Whoever has the other copy may use any disk that is not here. */
        bd_disks_unknown(cat, 0);
        bd_unlisted_look_all(cat, log, log_ctx);
        /* What this one had no list of until now was not looked at yet. */
        char *root = stats->media_id && !bd_media_copy_not_held(cat, stats->media_id) ? bd_connected_root(cat, stats->media_id) : NULL;
        if (root) {
            bd_look_due_set(cat, stats->media_id, 1);
            bd_media_look_copies(cat, stats->media_id, root, log, log_ctx);
        }
        free(root);
        s = bd_catalog_save(cat);
    } else {
        memset(stats, 0, sizeof(*stats));
        stats->damaged = bad;
    }
    return s;
}

/* The copy dc does not open: what it knew is lost to this database. */
static void copy_lost(bd_catalog *cat, const bd_drive_catalog *dc, bd_take_in_stats *all, bd_log_fn log, void *log_ctx)
{
    bd_catalog_copy_damaged(cat, dc->revision, dc->written_ms);
    all->damaged++;
    bd_logf(log, log_ctx, "the copy of the database %s is damaged: the one before it on that drive is used", dc->path);
}

bd_status bd_take_in_drive(bd_catalog *cat, int64_t media_id, const char *secret, int recovery, bd_take_in_stats *all, bd_log_fn log, void *log_ctx)
{
    bd_drive_catalog dc, lost;
    bd_status s = BD_OK;
    memset(&lost, 0, sizeof(lost));
    /* Each ends one copy of the drive: taken in, or marked as damaged. */
    for (int i = 0; i < 100; i++) {
        bd_take_in_stats st;
        if ((s = bd_media_catalog_compare(cat, media_id, &dc)) != BD_OK) break;
        /* The newest copy that does not open: files backed up between the
         * one before it and that one may be on the drive, and unknown. */
        if (lost.path) {
            int64_t upto = dc.path ? dc.written_ms : 0;
            bd_recover_lacks_set(cat, upto < lost.written_ms ? upto : lost.written_ms, lost.path);
            bd_recover_lacks_known(cat);
            free(lost.path);
            memset(&lost, 0, sizeof(lost));
        }
        if (!dc.path || (!dc.newer && !dc.other_copy)) {
            bd_drive_catalog bad;
            if (!all->damaged && bd_media_copy_headless(cat, media_id, dc.path ? dc.written_ms : 0, &bad)) {
                copy_lost(cat, &bad, all, log, log_ctx);
                bd_recover_lacks_set(cat, dc.path ? dc.written_ms : 0, bad.path);
                bd_recover_lacks_known(cat);
                free(bad.path);
            }
            free(dc.path);
            break;
        }
        s = bd_take_in(cat, dc.path, secret, recovery, &st, log, log_ctx);
        if (s != BD_OK && st.damaged) {
            copy_lost(cat, &dc, all, log, log_ctx);
            if (all->damaged == 1) lost = dc;
            else free(dc.path);
            continue;
        }
        free(dc.path);
        if (s != BD_OK) break;
        all->taken += !st.known;
        all->passphrase |= st.passphrase;
        all->jobs += st.jobs;
        all->files += st.files;
        all->versions += st.versions;
        all->copies += st.copies;
        all->drives += st.drives;
        all->roots += st.roots;
        all->unlisted += st.unlisted;
        all->unlisted_unread += st.unlisted_unread;
        all->never_backed += st.never_backed;
    }
    free(lost.path);
    return s;
}
