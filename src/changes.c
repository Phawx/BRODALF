/* Changes of many files at once, and which files they hit.
 *
 * alarms has the changes: one that waits for the person's word, and those that were
 * accepted. A job says when, but not what: the scan that finds what ransomware encrypted finds what
 * the person wrote that day too, and the first and the last few files of an
 * attack are found by scans that raise no alarm. So what belongs to a change is
 * told file by file, here, and every view goes by it (temp.change_ver,
 * temp.change_went, temp.change_ev, filled by bd_change_jobs):
 *
 *  - A change encrypts when ENCRYPTS_MIN files or more of its scans turned (TURNED:
 *    text or a known type before, noise since, all of it or from some place on), or most
 *    were noise before and since. Then its files are those that turned, however few in a
 *    scan, in its own scans, in those of the weeks before (AROUND_MS) and in those after
 *    it, one after another. <name>.<more> that came as <name> went counts as the same
 *    file, and turned whatever it holds, but where <more> is an ending that a program or
 *    a person gives (bd_ending_usual) and what it holds may well be of it.
 *  - What was changed or came in the same scans and can be shown to be text or of a
 *    known type throughout is the person's own work, and no part of it.
 *  - Of the rest it cannot be told: what was noise before too (an encrypted vault, a type
 *    not known), and what is of a known type of which a part can be encrypted and none
 *    could tell (a film, a document with pictures). CHANGE_UNSURE where the scan also
 *    found files that turned, or is between such scans, and taken with the change, but
 *    named apart; CHANGE_KEPT elsewhere around it, and left as the newest, and named. So
 *    are those of a known type where the change took the mark of such a type from others,
 *    and left nothing of any file as it was: they would not be of it.
 *  - A change that did not encrypt (many files edited, or deleted) is all that its
 *    scans found, as nothing tells one file from another.
 *
 *  - A file that came under quite another name counts as one that turned when it looks
 *    encrypted, or is not what its ending says, a file went in the same scan for it, and
 *    several such have something in common: the ending, the shape of the name, the folder
 *    with the size (names_find).
 *
 * And where no alarm says anything, FEW_MIN files or more that turned, weeks apart
 * at most, are a change that nobody was asked about: found each time anew from what the
 * scans wrote, so a new PC sees what this one does. A few (change_ev.few), or as many in
 * a week as BURST_MIN_FILES: both are said when a restore brings them or a catch-up
 * would put them over what is here. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* The weeks before and after a change in which a file that turned is of it (goes_on). */
#define AROUND_MS (35 * 86400000LL)
#define DAY_MS 86400000LL
#define ENCRYPTS_MIN 3
#define FEW_MIN 3
/* Files that were noise and are other noise now, each for the first time: spoken of where one scan
 * found one in NOISY_SHARE of all; a quarter would have been asked about. */
#define NOISY_SHARE 10

/* The jobs [first, last), and when first began. */
typedef struct { int64_t first, last, ms; int brought; int64_t answered; } past_span; /* answered: when, 0 not known */
enum { PAST_SPANS = 16 };

/* The accepted alarms, newest first, those that follow one another within
 * BURST_WINDOW_MS as one. The number of them, or -1. */
static int past_spans(bd_catalog *cat, int64_t source_id, past_span *v, int cap)
{
    sqlite3_stmt *q;
    int n = 0, rc;
    if (sqlite3_prepare_v2(cat->db, "SELECT a.first_job, a.accepted_job, " BD_SQL_JOB_MS("a.first_job") ", a.how<>" BD_STR(BD_ALARM_HERE) ", COALESCE(a.answered_ms,0) FROM alarms a"
                                    " WHERE a.accepted_job>a.first_job AND (?1=0 OR a.source_id IS NULL OR a.source_id=?1)"
                                    " AND NOT EXISTS(SELECT 1 FROM sources s WHERE s.id=a.source_id AND s.active=0)"
                                    " ORDER BY a.first_job DESC", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, source_id);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        past_span a = {sqlite3_column_int64(q, 0), sqlite3_column_int64(q, 1), sqlite3_column_int64(q, 2), sqlite3_column_int(q, 3), sqlite3_column_int64(q, 4)};
        if (n && (a.last >= v[n - 1].first || v[n - 1].ms - a.ms <= BURST_WINDOW_MS)) {
            v[n - 1].first = a.first;
            v[n - 1].ms = a.ms;
            if (a.last > v[n - 1].last) v[n - 1].last = a.last;
            v[n - 1].brought |= a.brought;
            if (a.answered > v[n - 1].answered) v[n - 1].answered = a.answered;
        } else if (n < cap) {
            v[n++] = a;
        } else {
            break;
        }
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE || rc == SQLITE_ROW ? n : -1;
}

/* One row of up to three numbers; 0, or -1. */
static int past_ask(bd_catalog *cat, const char *sql, int64_t a, int64_t b, int64_t c, int64_t *x, int64_t *y)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, a);
    sqlite3_bind_int64(q, 2, b);
    sqlite3_bind_int64(q, 3, c);
    int rc = sqlite3_step(q);
    *x = rc == SQLITE_ROW ? sqlite3_column_int64(q, 0) : 0;
    if (y) *y = rc == SQLITE_ROW ? sqlite3_column_int64(q, 1) : 0;
    sqlite3_finalize(q);
    return rc == SQLITE_ROW || rc == SQLITE_DONE ? 0 : -1;
}

/* SQL: the files that went from their folders in the jobs ?1 to ?2 (not ?2),
 * by the job that found them gone, but not one moved, or whose contents
 * another file has at that point: a folder copied, and the old one deleted
 * later. Contents are looked for in one pass over all versions. */
#define STATE_AFTER(n, j) /* 1: node n is not in its folder after job j */                             \
    "COALESCE((SELECT xa.state&" BD_STR(BD_PAST_DELETED) " FROM past xa WHERE xa.node_id=" n ".id AND xa.from_job<=" j " AND xa.to_job>" j ")," \
    " CASE WHEN " n ".since<=" j " THEN " n ".deleted<>0 ELSE 1 END)"
#define WENT_CTE                                                                                        \
    "went AS MATERIALIZED (SELECT p.to_job AS job, p.from_job AS from_job, g.id AS id, g.source_id AS src, COALESCE(g.parent_id,0) AS dir," \
    "  v.id AS vid, v.hash AS hash, v.size AS size FROM past p JOIN nodes g ON g.id=p.node_id LEFT JOIN versions v ON v.id=p.version_id" \
    "  WHERE p.to_job>=?1 AND p.to_job<?2 AND p.state&" BD_STR(BD_PAST_DELETED) "=0 AND g.is_dir=0 AND " BD_SQL_ACTIVE("g") \
    "  AND COALESCE((SELECT x.state FROM past x WHERE x.node_id=p.node_id AND x.from_job=p.to_job), (g.deleted<>0)+2*(g.left_out<>0))" \
    "   &(" BD_STR(BD_PAST_DELETED) "|" BD_STR(BD_PAST_LEFT_OUT) ")=" BD_STR(BD_PAST_DELETED) "),"         \
    /* By contents, not by file: many may be alike. A file that went is not there itself. */             \
    " alike AS MATERIALIZED (SELECT DISTINCT job, hash, size FROM went WHERE hash IS NOT NULL),"            \
    " kept AS MATERIALIZED (SELECT w.job AS job, w.hash AS hash, w.size AS size, MAX(o.first_job=w.job) AS came FROM versions o CROSS JOIN alike w ON w.hash=o.hash AND w.size=o.size" \
    "  JOIN nodes n ON n.id=o.node_id WHERE o.first_job<=w.job AND NOT " STATE_AFTER("n", "w.job") " GROUP BY 1, 2, 3)," \
    " lost AS MATERIALIZED (SELECT * FROM went w WHERE NOT EXISTS(SELECT 1 FROM kept k WHERE k.job=w.job AND k.hash=w.hash AND k.size=w.size))"

/* The first job of the week before ms that a look back from job `to` goes
 * to; or `to`. */
static int week_before(bd_catalog *cat, int64_t to, int64_t ms, int64_t *from)
{
    if (past_ask(cat, "SELECT MIN(j.id) FROM jobs j WHERE j.id<?1 AND (j.started_ms>=?2 OR j.started_ms>?3)", to, ms - BURST_WINDOW_MS, bd_now_ms(), from, NULL) != 0) return -1;
    if (!*from) *from = to;
    return 0;
}

/* SQL: job j found files that a change encrypted: that one is told of on its own. */
#define OF_ENCRYPTING(j) "EXISTS(SELECT 1 FROM temp.change_ver oh JOIN temp.change_ev oe ON oe.ev=oh.ev WHERE oh.job=" j " AND oe.encrypts AND oh.how=" BD_STR(CHANGE_HIT) ")"
/* The scans in the week before span s that hit fewer files at once, as
 * bursts_of takes them: BURST_MIN_FILES rewritten of those the change hit
 * too, or as many files as that, and one in BURST_SHARE of all, rewritten
 * or gone. Of those gone only as many as came new in the same folder in the
 * same scan, as when ransomware puts <name>.locked in the place of each: a
 * folder the user cleared up is none. But where the change itself was files
 * deleted and nothing in their place, so is what began it. note: given each of
 * those scans as its first parameter, or NULL. */
static int past_earlier(bd_catalog *cat, const past_span *s, bd_mass_past *out, sqlite3_stmt *note)
{
    sqlite3_stmt *q;
    int64_t files = 0, from = 0, went = 0, replaced = 0;
    if (past_ask(cat, "SELECT COUNT(*) FROM nodes n WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND ?1=?1 AND ?2=?2 AND ?3=?3", 0, 0, 0, &files, NULL) != 0 ||
        week_before(cat, s->first, s->ms, &from) != 0)
        return -1;
    if (from == s->first) return 0;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH " WENT_CTE ","
                           " came AS MATERIALIZED (SELECT v.first_job AS job, n.source_id AS src, COALESCE(n.parent_id,0) AS dir, COUNT(*) AS files"
                           "  FROM versions v JOIN nodes n ON n.id=v.node_id WHERE v.first_job>=?1 AND v.first_job<?2 AND NOT " BD_SQL_NOT_FIRST("v") " GROUP BY 1, 2, 3),"
                           " per AS (SELECT job, src, dir, COUNT(*) AS files FROM lost GROUP BY 1, 2, 3)"
                           " SELECT j.id, j.started_ms, SUM(c.rewrote), SUM(c.again), SUM(c.went), SUM(c.replaced) FROM ("
                           "  SELECT per.job AS job, 0 AS rewrote, 0 AS again, per.files AS went, MIN(per.files, COALESCE(came.files,0)) AS replaced"
                           "   FROM per LEFT JOIN came ON came.job=per.job AND came.src=per.src AND came.dir=per.dir"
                           "  UNION ALL SELECT v.first_job, 1, EXISTS(SELECT 1 FROM past p WHERE p.node_id=v.node_id AND p.to_job>=?3 AND p.to_job<?2), 0, 0"
                           "   FROM versions v JOIN nodes n ON n.id=v.node_id WHERE v.first_job>=?1 AND v.first_job<?3 AND " BD_SQL_NOT_FIRST("v") " AND " BD_SQL_ACTIVE("n")
                           " ) c JOIN jobs j ON j.id=c.job WHERE j.id>=?3 OR NOT (" BD_SQL_YOURS_JOB("j.id") " OR " OF_ENCRYPTING("j.id") ") GROUP BY j.id ORDER BY j.id DESC", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, from);
    sqlite3_bind_int64(q, 2, s->last);
    sqlite3_bind_int64(q, 3, s->first);
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t at = sqlite3_column_int64(q, 1), gone = sqlite3_column_int64(q, 4), instead = sqlite3_column_int64(q, 5);
        if (sqlite3_column_int64(q, 0) >= s->first) { /* the change itself: first, as the newest */
            went += gone;
            replaced += instead;
            continue;
        }
        if (at < s->ms - BURST_WINDOW_MS) continue;
        int64_t hit = sqlite3_column_int64(q, 2) + (replaced * 2 < went ? gone : instead);
        if (hit < BURST_MIN_FILES || (sqlite3_column_int64(q, 3) < BURST_MIN_FILES && hit * BURST_SHARE < files)) continue;
        out->files_earlier += hit;
        out->earlier_ms = out->before_ms = at;
        if (note) {
            sqlite3_reset(note);
            sqlite3_bind_int64(note, 1, sqlite3_column_int64(q, 0));
            if (sqlite3_step(note) != SQLITE_DONE) break;
        }
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* ---- File by file ------------------------------------------------------------ */

typedef struct {
    int64_t node, ver, job, ms, prev, size, prev_size, src, dir;
    int first, looks, was, pair, sure, how, ev; /* first: the file's first contents; pair: what it took the place of (PAIR_*), looked like was; sure: with PAIR_SCAN, by what names_find saw */
    int mine, again;                             /* mine: with PAIR_NAME, the ending is one that a program or a person gives (bd_ending_person); again: as was (again()) */
    int back;                                    /* it held something once, went, and is there again with this: where it took another's place, first too */
    int maybe;                                   /* a new file, found with those of an attack that gives other names, where files went: it may be one of them */
    int typed, ending, once;                     /* its name says that it is text or of a known type (bd_ending_typed); has an ending; noise in the place of noise, for the first time */
    int marked;                                  /* with PAIR_NAME: ENCRYPTS_MIN files or more that turned got the same ending */
    char *name;                                  /* of a first one */
    size_t mate;                                 /* with PAIR_NAME: the one that went, by its place in hits.w from 1 on; 0: not known */
    const char *mark;                            /* in name: the ending that others of an attack got too (names_find) */
    size_t more;                                 /* where in it <more> begins, with PAIR_NAME */
} hit_row;
typedef struct {
    int64_t node, job, ms, src, dir, size;
    int still;                              /* it is there under another name: what a scan takes for a new name of a file may be a copy of it, and the file was hit */
    int looks, kept, moved, pair, ev, mine; /* kept: its contents are there under another name; moved: and came there in that very scan; mine: as hit_row's */
    char *name;
} went_row;
enum { PAIR_NONE = 0, PAIR_NAME, PAIR_SCAN };
/* An event: a change with what is around it. ev: its number. mine: its files got an
 * ending that a program or a person gives (gpg, 7z, age): another hand than one that
 * encrypts in place or gives an ending of its own, so that the two are never one event,
 * also where one scan found both. */
typedef struct {
    int64_t first, last, ms;        /* its own scans, [first, last) */
    int64_t core, core_ms;          /* the first of those with a file of it: what the person did before is not */
    int64_t lo, lo_ms, hi, hi_ms;   /* the first and the last job with a file of it */
    int64_t noise, other, noisy;    /* files that turned into noise, into something else; that were noise before too */
    int64_t answered;               /* when somebody said that it was right */
    int ev, encrypts, by_other, by_noisy, by_parts, by_all, brought, mine; /* it left some of what files held; it left not even the mark of a type */
    int asked, few;                 /* a scan raised an alarm for it; or none did (few_find): few, too few in any week for a word of its own */
    int broken;                     /* files went in its scans as several came that look encrypted */
    const char *mark;               /* the ending that it gave the files, where it gave one (mark_of) */
    int yours;                      /* somebody said so, and less than a good part of it looks encrypted (own_scan.part): undone only by its date */
} event;
/* The alarms, each with the event it is part of. scan: the job whose files raised it; turned:
 * files turned in its scans; part: a good part of what they found did; ms: when first began; answered: when somebody said that it was right. */
typedef struct { int64_t first, last, src, scan; int ev, turned; int64_t ms, answered; int part; } own_scan;
/* What one job found: files changed in place, gone, and of those gone the ones that looked like
 * something and whose place no <name>.<more> took; new ones that look like noise in the place
 * of none that can be named (came); files that turned, by the hand (event.mine). */
typedef struct { int64_t job, ms, changed, lost, gone, came, noisy, turned[2]; int large, tenth; } job_sum; /* large: as many of the files there then as are asked about; tenth: noise for noise, NOISY_SHARE of them */
typedef struct {
    hit_row *v;
    size_t n, cap;
    went_row *w;
    size_t nw, capw;
    event *e;
    int ne;
    own_scan *a;
    int na;
    int64_t (*scan)[2]; /* the scans there were: the job, and when it began */
    size_t nscan;
    job_sum *j; /* by their number */
    size_t nj, capj;
} hits;

static void hits_free(hits *h)
{
    for (size_t i = 0; i < h->n; i++) free(h->v[i].name);
    for (size_t i = 0; i < h->nw; i++) free(h->w[i].name);
    free(h->v);
    free(h->w);
    free(h->e);
    free(h->a);
    free(h->scan);
    free(h->j);
    memset(h, 0, sizeof(*h));
}

static int more_room(void **v, size_t n, size_t *cap, size_t each)
{
    if (n < *cap) return 0;
    size_t c = *cap ? *cap * 2 : 256;
    void *p = realloc(*v, c * each);
    if (!p) return -1;
    *v = p;
    *cap = c;
    return 0;
}

/* The event whose own scans, of that root, job is one of; NULL: of none. One that was
 * answered before the one that waits, which goes on for as long as it does: another
 * copy of the database may have had its own since. */
static const own_scan *own_scan_of(const hits *h, int64_t job, int64_t src)
{
    for (int i = 0; i < h->na; i++)
        if (job >= h->a[i].first && job < h->a[i].last && (!h->a[i].src || h->a[i].src == src)) return &h->a[i];
    return NULL;
}

/* The events there are by the alarms: 0 the one that waits, then the others,
 * newest first. */
static int events_find(bd_catalog *cat, hits *h)
{
    past_span v[PAST_SPANS];
    sqlite3_stmt *q;
    int n = past_spans(cat, 0, v, PAST_SPANS), rc, cap = 0;
    if (n < 0 || !(h->e = calloc((size_t)n + 1, sizeof(*h->e)))) return -1;
    for (int i = 0; i < n; i++) {
        event *e = &h->e[h->ne++];
        e->first = v[i].first;
        e->last = v[i].last;
        e->ms = v[i].ms;
        e->ev = i + 1;
        e->asked = 1;
        e->answered = v[i].answered;
        e->brought = v[i].brought;
    }
    if (sqlite3_prepare_v2(cat->db, "SELECT a.first_job, COALESCE(a.accepted_job,0), COALESCE(a.source_id,0), COALESCE(" BD_SQL_JOB_MS("a.first_job") ",0), a.found_job, COALESCE(a.answered_ms,0)"
                                    " FROM alarms a WHERE (a.accepted_job IS NULL OR a.accepted_job>a.first_job)"
                                    " AND NOT EXISTS(SELECT 1 FROM sources s WHERE s.id=a.source_id AND s.active=0) ORDER BY a.accepted_job IS NULL, a.first_job DESC", -1, &q, NULL) != SQLITE_OK)
        return -1;
    event *waits = NULL;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        own_scan a = {sqlite3_column_int64(q, 0), sqlite3_column_int64(q, 1), sqlite3_column_int64(q, 2), sqlite3_column_int64(q, 4), -1, 0, sqlite3_column_int64(q, 3), sqlite3_column_int64(q, 5), 0};
        if (!a.last) {
            a.last = INT64_MAX;
            a.ev = 0;
            if (!waits) {
                waits = &h->e[h->ne++];
                waits->asked = 1;
                waits->first = a.first;
                waits->last = INT64_MAX;
                waits->ms = a.ms;
            } else if (a.first < waits->first) {
                waits->first = a.first;
                waits->ms = a.ms;
            }
        } else {
            for (int i = 0; i < n && a.ev < 0; i++) if (a.first >= v[i].first && a.first < v[i].last) a.ev = i + 1;
        }
        if (a.ev < 0) continue;
        if (h->na == cap) {
            own_scan *p = realloc(h->a, (size_t)(cap = cap ? 2 * cap : 16) * sizeof(*p));
            if (!p) break;
            h->a = p;
        }
        h->a[h->na++] = a;
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* SQL: the job j is one of the changes' own (temp.change_own). */
#define OWN_JOB(j) "EXISTS(SELECT 1 FROM temp.change_own co WHERE " j ">=co.first AND " j "<co.last)"
/* SQL: the folders that a file went from, and the jobs that found it gone. */
#define DIRS_CTE                                                                                        \
    "dirs AS MATERIALIZED (SELECT source_id AS src, COALESCE(parent_id,0) AS dir FROM nodes WHERE is_dir=0 AND deleted<>0 AND left_out=0" \
    " UNION SELECT n.source_id, COALESCE(n.parent_id,0) FROM past p JOIN nodes n ON n.id=p.node_id WHERE p.state&" BD_STR(BD_PAST_DELETED) "<>0 AND n.is_dir=0)," \
    " wents AS MATERIALIZED (SELECT since AS job FROM nodes WHERE is_dir=0 AND deleted<>0 AND left_out=0 UNION SELECT p.from_job FROM past p JOIN nodes n ON n.id=p.node_id WHERE p.state&" BD_STR(BD_PAST_DELETED) "<>0 AND n.is_dir=0)"

/* SQL: the path of node n as it was then, where that is not its path now: a file may
 * have been moved or renamed since, here or where the other copy of the database was. */
#define PATH_THEN(n, then) "(SELECT xp.rel_path FROM past xp WHERE xp.node_id=" n " AND " then " AND xp.rel_path IS NOT NULL ORDER BY xp.from_job LIMIT 1)"

/* *name and *dir from such a path (NULL: as they are). q finds a folder by its path. */
static int place_then(sqlite3_stmt *q, const char *path, int64_t src, char **name, int64_t *dir)
{
    const char *slash = path ? strrchr(path, '/') : NULL;
    if (!path) return 0;
    char *was = bd_strdup(slash ? slash + 1 : path);
    if (!was) return -1;
    free(*name);
    *name = was;
    if (!slash) {
        *dir = 0;
        return 0;
    }
    sqlite3_reset(q);
    sqlite3_bind_int64(q, 1, src);
    sqlite3_bind_text(q, 2, path, (int)(slash - path), SQLITE_TRANSIENT);
    if (sqlite3_step(q) == SQLITE_ROW) *dir = sqlite3_column_int64(q, 0);
    sqlite3_reset(q);
    return 0;
}
#define FOLDER_BY_PATH "SELECT id FROM nodes WHERE source_id=?1 AND rel_path=?2 AND is_dir<>0"

/* SQL: as version v came, its file was not in its folder. */
#define BACK_WITH(v) "EXISTS(SELECT 1 FROM past bp WHERE bp.node_id=" v ".node_id AND bp.to_job=" v ".first_job AND bp.state&" BD_STR(BD_PAST_DELETED) "<>0)"
/* SQL: what a row says of a version. */
#define ROW_COLS                                                                                           \
    " SELECT v.node_id, v.id, v.first_job, (SELECT j.started_ms FROM jobs j WHERE j.id=v.first_job), NOT " BD_SQL_NOT_FIRST("v") ", COALESCE(v.looks,0), v.size," \
    "  COALESCE(o.id,0), COALESCE(o.looks,0), COALESCE(o.size,0), n.source_id, COALESCE(n.parent_id,0), CASE WHEN NOT " BD_SQL_NOT_FIRST("v") " OR " BACK_WITH("v") " THEN n.name END," \
    "  CASE WHEN NOT " BD_SQL_NOT_FIRST("v") " OR " BACK_WITH("v") " THEN " PATH_THEN("n.id", "xp.to_job>v.first_job") " END, bd_typed(n.name), instr(n.name,'.')>1," \
    "  " BD_SQL_NOT_FIRST("v") " AND " BACK_WITH("v")                                                         \
    " FROM versions v JOIN nodes n ON n.id=v.node_id LEFT JOIN versions o ON o.id=COALESCE("                    \
    /* What it held just before; or, where that is not told, the version before by number. */                  \
    "   (SELECT p.version_id FROM past p WHERE p.node_id=v.node_id AND p.to_job=v.first_job AND p.version_id<>v.id)," \
    "   (SELECT x.id FROM versions x WHERE x.node_id=v.node_id AND x.version_no=v.version_no-1))"

/* The rows of q (ROW_COLS; ?1 from, ?2 news), and then it is done with. */
static int rows_take(bd_catalog *cat, hits *h, sqlite3_stmt *q, int64_t from, int64_t news)
{
    sqlite3_stmt *d = NULL;
    int rc;
    if (sqlite3_prepare_v2(cat->db, FOLDER_BY_PATH, -1, &d, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    sqlite3_bind_int64(q, 1, from);
    sqlite3_bind_int64(q, 2, news);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (more_room((void **)&h->v, h->n, &h->cap, sizeof(*h->v)) != 0) break;
        hit_row *r = &h->v[h->n++];
        memset(r, 0, sizeof(*r));
        r->ev = -1;
        r->node = sqlite3_column_int64(q, 0);
        r->ver = sqlite3_column_int64(q, 1);
        r->job = sqlite3_column_int64(q, 2);
        r->ms = sqlite3_column_int64(q, 3);
        r->first = sqlite3_column_int(q, 4);
        r->looks = sqlite3_column_int(q, 5);
        r->size = sqlite3_column_int64(q, 6);
        r->prev = sqlite3_column_int64(q, 7);
        r->was = sqlite3_column_int(q, 8);
        r->prev_size = sqlite3_column_int64(q, 9);
        r->src = sqlite3_column_int64(q, 10);
        r->dir = sqlite3_column_int64(q, 11);
        r->typed = sqlite3_column_int(q, 14);
        r->ending = sqlite3_column_int(q, 15);
        r->back = sqlite3_column_int(q, 16);
        const int named = r->first || r->back;
        if (named && !(r->name = bd_strdup(sqlite3_column_text(q, 12) ? (const char *)sqlite3_column_text(q, 12) : ""))) break;
        if (named && place_then(d, (const char *)sqlite3_column_text(q, 13), r->src, &r->name, &r->dir) != 0) break;
    }
    sqlite3_finalize(d);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The versions from job `from` on that a change may have left: all that its own
 * scans found; of the others what does not look like text or a type as it should,
 * a file's first contents only where others went from the folder or in the same job, or from job `news`
 * on; and there also what has a name with an ending of no program known. */
static int rows_find(bd_catalog *cat, hits *h, int64_t from, int64_t news)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH " DIRS_CTE ROW_COLS
                           " WHERE v.first_job>=?1 AND n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND (" OWN_JOB("v.first_job")
                           "  OR ((v.looks IN " LOOKS_NOT_TOLD " OR v.looks=" BD_STR(LOOKS_WEAK) ") AND (" BD_SQL_NOT_FIRST("v") " OR v.first_job>=?2 OR v.first_job IN (SELECT job FROM wents) OR (n.source_id, COALESCE(n.parent_id,0)) IN (SELECT src, dir FROM dirs)))"
                           "  OR (v.looks IN (" BD_STR(LOOKS_KNOWN) "," BD_STR(LOOKS_ODD) ") AND " BD_SQL_NOT_FIRST("v") ")"
                           "  OR (NOT " BD_SQL_NOT_FIRST("v") " AND NOT bd_usual(n.name) AND ((n.source_id, COALESCE(n.parent_id,0)) IN (SELECT src, dir FROM dirs) OR (v.looks<>" BD_STR(LOOKS_TEXT) " AND v.first_job IN (SELECT job FROM wents))))"
                           "  OR (v.looks IS NULL AND " BD_SQL_NOT_FIRST("v") " AND v.first_job>=?2))"
                           " ORDER BY v.node_id, v.first_job, v.version_no", -1, &q, NULL) != SQLITE_OK)
        return -1;
    return rows_take(cat, h, q, from, news);
}

/* The row of what the file of row i held just before; NULL: not looked at. */
static const hit_row *row_before(const hits *h, size_t i)
{
    for (size_t k = i; !h->v[i].first && k-- > 0 && h->v[k].node == h->v[i].node;) if (h->v[k].ver == h->v[i].prev) return &h->v[k];
    return NULL;
}

static int by_place(const void *a, const void *b)
{
    const went_row *x = a, *y = b;
    int d;
    if (x->src != y->src) return x->src < y->src ? -1 : 1;
    if (x->dir != y->dir) return x->dir < y->dir ? -1 : 1;
    if ((d = strcmp(x->name, y->name)) != 0) return d;
    return x->job != y->job ? (x->job < y->job ? -1 : 1) : x->node < y->node ? -1 : x->node > y->node;
}

/* Beside those that went, the places that files left which a scan found under another name or in another folder, each by
 * itself, as new files came: a person's copy of a file is taken for the file where that went as the copy came. */
static int still_find(bd_catalog *cat, hits *h, sqlite3_stmt *folder, int64_t from)
{
    sqlite3_stmt *q;
    int rc;
    if (sqlite3_prepare_v2(cat->db, "SELECT p.node_id, p.to_job, j.started_ms, n.source_id, COALESCE(n.parent_id,0), COALESCE(v.looks,0), p.rel_path, COALESCE(v.size,0), n.name"
                                    " FROM past p JOIN nodes n ON n.id=p.node_id JOIN jobs j ON j.id=p.to_job LEFT JOIN versions v ON v.id=p.version_id"
                                    " WHERE p.rel_path IS NOT NULL AND p.to_job>=?1 AND n.is_dir=0 AND n.left_out=0 AND " BD_SQL_ACTIVE("n") " AND p.state&" BD_STR(BD_PAST_DELETED) "=0"
                                    "  AND NOT EXISTS(SELECT 1 FROM past x WHERE x.node_id=p.node_id AND x.from_job=p.to_job AND (x.state&" BD_STR(BD_PAST_DELETED) "<>0 OR x.rel_path=p.rel_path))"
                                    "  AND p.to_job IN (SELECT first_job FROM versions nv WHERE NOT " BD_SQL_NOT_FIRST("nv") " AND nv.looks IN " LOOKS_NOT_TOLD ")", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, from);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        const char *path = (const char *)sqlite3_column_text(q, 6), *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path, *now = (const char *)sqlite3_column_text(q, 8);
        went_row g;
        memset(&g, 0, sizeof(g));
        g.ev = -1;
        g.src = sqlite3_column_int64(q, 3);
        g.dir = slash ? -1 : 0;
        if (place_then(folder, path, g.src, &g.name, &g.dir) != 0) break;
        /* With its folder, or its folder went too: that is no file by itself. */
        if (g.dir < 0 || (g.dir == sqlite3_column_int64(q, 4) && now && strcmp(now, name) == 0)) {
            free(g.name);
            continue;
        }
        g.node = sqlite3_column_int64(q, 0);
        g.job = sqlite3_column_int64(q, 1);
        g.ms = sqlite3_column_int64(q, 2);
        g.looks = sqlite3_column_int(q, 5);
        g.size = sqlite3_column_int64(q, 7);
        g.kept = g.still = 1;
        if (more_room((void **)&h->w, h->nw, &h->capw, sizeof(*h->w)) != 0) {
            free(g.name);
            break;
        }
        h->w[h->nw++] = g;
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The files that went from their folders from job `from` on, by folder and name. */
static int went_find(bd_catalog *cat, hits *h, int64_t from)
{
    sqlite3_stmt *q, *d = NULL;
    int rc;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH " WENT_CTE " SELECT w.id, w.job, (SELECT j.started_ms FROM jobs j WHERE j.id=w.job), w.src, w.dir, COALESCE(v.looks,0),"
                           " COALESCE((SELECT 1+k.came FROM kept k WHERE k.job=w.job AND k.hash=w.hash AND k.size=w.size),0), g.name, " PATH_THEN("w.id", "xp.to_job>=w.job") ", COALESCE(w.size,0) FROM went w JOIN nodes g ON g.id=w.id LEFT JOIN versions v ON v.id=w.vid WHERE g.left_out=0"
                           "", -1, &q, NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_prepare_v2(cat->db, FOLDER_BY_PATH, -1, &d, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    sqlite3_bind_int64(q, 1, from);
    sqlite3_bind_int64(q, 2, INT64_MAX);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (more_room((void **)&h->w, h->nw, &h->capw, sizeof(*h->w)) != 0) break;
        went_row *g = &h->w[h->nw++];
        memset(g, 0, sizeof(*g));
        g->ev = -1;
        g->node = sqlite3_column_int64(q, 0);
        g->job = sqlite3_column_int64(q, 1);
        g->ms = sqlite3_column_int64(q, 2);
        g->src = sqlite3_column_int64(q, 3);
        g->dir = sqlite3_column_int64(q, 4);
        g->looks = sqlite3_column_int(q, 5);
        g->moved = sqlite3_column_int(q, 6) == 2;
        g->kept = sqlite3_column_int(q, 6) != 0;
        g->size = sqlite3_column_int64(q, 9);
        if (!(g->name = bd_strdup(sqlite3_column_text(q, 7) ? (const char *)sqlite3_column_text(q, 7) : "")) ||
            place_then(d, (const char *)sqlite3_column_text(q, 8), g->src, &g->name, &g->dir) != 0) break;
    }
    if (rc == SQLITE_DONE && still_find(cat, h, d, from) != 0) rc = SQLITE_NOMEM;
    if (rc == SQLITE_DONE && h->nw) qsort(h->w, h->nw, sizeof(*h->w), by_place);
    sqlite3_finalize(d);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The files that went, of that folder and name (its first len bytes): the first
 * of them, or h->nw. */
static size_t went_at(const hits *h, int64_t src, int64_t dir, const char *name, size_t len)
{
    size_t lo = 0, hi = h->nw;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const went_row *g = &h->w[mid];
        int d = g->src != src ? (g->src < src ? -1 : 1) : g->dir != dir ? (g->dir < dir ? -1 : 1) : strncmp(g->name, name, len);
        if (!d && g->name[len]) d = 1;
        if (d < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo < h->nw && h->w[lo].src == src && h->w[lo].dir == dir && strncmp(h->w[lo].name, name, len) == 0 && !h->w[lo].name[len] ? lo : h->nw;
}

/* What became of row r (TURN_*; 0: it is as a program leaves it). In the place of
 * <name>, with an ending of its own and other contents, it turned whatever it holds. What
 * has a name that says text or a known type, and was that, and is neither now, can be read no more. */
static int turned_as(const hit_row *r)
{
    if (r->first && r->pair != PAIR_NAME) return r->pair == PAIR_SCAN ? TURN_NOISE : 0;
    const int as = bd_looks_turned(r->was, r->prev_size, r->looks, r->size);
    if (!r->first) return as == TURN_OTHER && r->typed ? TURN_NOISE : as;
    if (!r->looks && !r->size) return as;
    return as == TURN_NOISY ? r->looks == BD_LOOKS_NOISE || r->looks == BD_LOOKS_MARK ? TURN_NAMED : TURN_NOISY : as == TURN_OTHER && bd_ending_person(r->name, r->looks) ? TURN_OTHER : TURN_NOISE;
}

/* A new file that an archiver, a converter or a person made of another. */
static int made_of_another(const hit_row *r) { return (bd_looks_something(r->looks) || !r->looks) && bd_ending_usual(r->name); }

/* A file that came to its folder in the scan: new there, or there again after it had gone. What takes the
 * place of another is new, whatever its name held once (newcomer): the same attack may come back. named: it has the
 * whole name of the one that went; else what it held has to have been nothing that anybody could read. */
static int comes(const hit_row *r, int named) { return r->first || (r->back && ((named && !bd_ending_person(r->name, r->looks)) || !bd_looks_something(r->was))); }
static void newcomer(hit_row *r, int pair)
{
    r->pair = pair;
    r->first = 1;
}

/* What one scan found in one folder: files that went (of those that looked like something), and new
 * ones that may be those under other names (names_find). */
typedef struct { int64_t job, src, dir, went, something, came, any; int sure, pool, stands, open; } folder_pair; /* came: with evidence; any: taken for some that went; pool: the folder went whole; stands: its scan has an attack; open: more went from it than came for those */

static int by_folder(const void *a, const void *b)
{
    const folder_pair *x = a, *y = b;
    return x->job != y->job ? (x->job < y->job ? -1 : 1) : x->src != y->src ? (x->src < y->src ? -1 : 1) : x->dir != y->dir ? (x->dir < y->dir ? -1 : 1) : 0;
}

static int by_name(const void *a, const void *b)
{
    const went_row *x = *(went_row *const *)a, *y = *(went_row *const *)b;
    int d = strcmp(x->name, y->name);
    return d ? d : x->job != y->job ? (x->job < y->job ? -1 : 1) : x->kept - y->kept;
}

/* <name>.<more>, in another folder than the one <name> went from in
 * the same scan: the folder was moved or renamed too. Whether the contents are elsewhere as well (kept) says
 * nothing against it, but such a one is taken last. Of many of one name each is
 * taken once: next[i] leads to the first from i on that is not taken. */
static int pairs_moved(hits *h)
{
    went_row **by = h->nw ? malloc(h->nw * sizeof(*by)) : NULL;
    size_t *next = h->nw ? malloc((h->nw + 1) * sizeof(*next)) : NULL, n = 0;
    if (h->nw && (!by || !next)) {
        free(by);
        free(next);
        return -1;
    }
    for (size_t i = 0; i < h->nw; i++) if (!h->w[i].pair) by[n++] = &h->w[i];
    if (n) qsort(by, n, sizeof(*by), by_name);
    for (size_t i = 0; n && i <= n; i++) next[i] = i;
    for (size_t i = 0; i < h->n && n; i++) {
        hit_row *r = &h->v[i];
        if (!comes(r, 1) || r->pair || made_of_another(r)) continue;
        for (const char *dot = strchr(r->name, '.'); dot && !r->pair; dot = strchr(dot + 1, '.')) {
            const size_t len = (size_t)(dot - r->name);
            size_t lo = 0, hi = len ? n : 0;
            while (lo < hi) {
                const size_t mid = lo + (hi - lo) / 2;
                int d = strncmp(by[mid]->name, r->name, len);
                if (!d) d = by[mid]->name[len] ? 1 : by[mid]->job < r->job ? -1 : 1;
                if (d < 0) lo = mid + 1;
                else hi = mid;
            }
            if (!len) continue;
            while (next[lo] != lo) lo = next[lo] = next[next[lo]];
            if (lo >= n || strncmp(by[lo]->name, r->name, len) != 0 || by[lo]->name[len] || by[lo]->job != r->job) continue;
            newcomer(r, PAIR_NAME);
            by[lo]->pair = PAIR_NAME;
            by[lo]->mine = r->mine = bd_ending_person(r->name, r->looks);
            r->mate = (size_t)(by[lo] - h->w) + 1;
            r->more = len;
            r->was = by[lo]->looks;
            r->prev_size = by[lo]->size;
            next[lo] = lo + 1;
        }
    }
    free(by);
    free(next);
    return 0;
}

static int by_text(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

/* <name>.<more> that takes the place of no file known, nor of any that went from there (names_find, before this), where ENCRYPTS_MIN
 * others or more got the same <more> in the place of one: <name> came and went before
 * any backup had it. */
static int pairs_by_mark(hits *h)
{
    const char **mark = NULL;
    size_t n = 0, cap = 0, k = 0;
    for (size_t i = 0; i < h->n; i++) {
        if (h->v[i].pair != PAIR_NAME || !h->v[i].more) continue;
        if (more_room((void **)&mark, n, &cap, sizeof(*mark)) != 0) {
            free((void *)mark);
            return -1;
        }
        mark[n++] = h->v[i].name + h->v[i].more;
    }
    if (n) qsort((void *)mark, n, sizeof(*mark), by_text);
    for (size_t i = 0, j; i < n; i = j) { /* those that enough have */
        for (j = i + 1; j < n && strcmp(mark[j], mark[i]) == 0; j++) ;
        if (j - i >= ENCRYPTS_MIN) mark[k++] = mark[i];
    }
    for (size_t i = 0; i < h->n && k; i++) {
        hit_row *r = &h->v[i];
        if (!comes(r, 0) || r->pair || r->maybe || made_of_another(r)) continue;
        for (const char *dot = strchr(r->name, '.'); dot && !r->pair; dot = strchr(dot + 1, '.')) {
            if (dot == r->name || !bsearch(&dot, mark, k, sizeof(*mark), by_text)) continue;
            newcomer(r, PAIR_NAME);
            r->mine = bd_ending_person(r->name, r->looks);
            r->was = BD_LOOKS_KNOWN;
        }
    }
    free((void *)mark);
    return 0;
}

/* marked, of the files whose contents tell nothing, as they were noise before too. */
static int marks_find(hits *h)
{
    const char **mark = NULL;
    size_t n = 0, cap = 0, k = 0;
    for (size_t i = 0; i < h->n; i++) {
        if (h->v[i].pair != PAIR_NAME || !h->v[i].more || turned_as(&h->v[i]) != TURN_NOISE) continue;
        if (more_room((void **)&mark, n, &cap, sizeof(*mark)) != 0) {
            free((void *)mark);
            return -1;
        }
        mark[n++] = h->v[i].name + h->v[i].more;
    }
    if (n) qsort((void *)mark, n, sizeof(*mark), by_text);
    for (size_t i = 0, j; i < n; i = j) {
        for (j = i + 1; j < n && strcmp(mark[j], mark[i]) == 0; j++) ;
        if (j - i >= ENCRYPTS_MIN) mark[k++] = mark[i];
    }
    for (size_t i = 0; i < h->n && k; i++) {
        hit_row *r = &h->v[i];
        const char *of = r->pair == PAIR_NAME && r->more ? r->name + r->more : NULL;
        r->marked = of && turned_as(r) == TURN_NAMED && bsearch(&of, mark, k, sizeof(*mark), by_text) != NULL;
    }
    free((void *)mark);
    return 0;
}

/* ---- Under other names --------------------------------------------------------
 *
 * Many attacks give what they encrypt a name that says nothing of the one it had: random letters, or an
 * ending of their own in the place of the old one. A scan finds files gone, and in their
 * folders new ones that look encrypted. Which of those was which cannot be told, but it need not be:
 * all that went from there comes back, and none of the new ones. That the person deleted
 * some and got others is as likely, though, unless the new ones have something in common (evident):
 *  - an ending of their own, or a part of the name of one that went, or no ending at all; and no
 *    such file was in that folder before with such an ending (or anywhere, with a name without one), that had
 *    come in the place of none: elsewhere it may be what an attack left in a folder not scanned before;
 *  - or an ending of a type that they are not whole files of.
 * None of them is what a program for that leaves (bd_ending_usual, bd_ending_own, a vault's folder).
 * How many there have to be is said where they are counted (few_find). */
typedef struct { const char *end; int shape; int64_t first, broken, all, named; int home, shared; } name_mark; /* shape: without an ending, by the name; first: the first job; named: behind the whole name of one that went, or found in a scan that stands */
typedef struct { hit_row *r; int like, own, vault, home; int64_t dir; name_mark *mark; } stray; /* like: it looks encrypted; own: of the person's, by its ending; vault: in one; home: such files were there before; dir: where others went as it came, POOL, or NOWHERE */
enum { NOWHERE = -2, POOL = -1 }; /* POOL: a folder that was new then, as others went with theirs */

static const char *ending_of(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? dot + 1 : "";
}

static int end_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        const int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : (unsigned char)*a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : (unsigned char)*b;
        if (x != y || !x) return x - y;
    }
}

/* A name with no ending: how long it is, and whether it is a number. */
static int shape_of(const char *name, const char *end)
{
    const size_t n = strlen(name);
    return *end ? 0 : (int)(n > 9999 ? 9999 : n) * 2 + (strspn(name, "0123456789abcdefABCDEF-") == n) + 1;
}

static int by_mark(const void *a, const void *b)
{
    const name_mark *x = a, *y = b;
    const int d = end_cmp(x->end, y->end);
    return d ? d : (x->shape > y->shape) - (x->shape < y->shape);
}

static int by_id(const void *a, const void *b)
{
    const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

static folder_pair *folder_of(folder_pair *f, size_t nf, int64_t job, int64_t src, int64_t dir)
{
    folder_pair key = {job, src, dir, 0, 0, 0, 0, 0, 0, 0, 0};
    return nf ? bsearch(&key, f, nf, sizeof(key), by_folder) : NULL;
}

/* The files of a vault, whose folder says so by one of these: gocryptfs, EncFS and CryFS give them names
 * with no ending. */
#define VAULT_NAMES "('gocryptfs.conf','.encfs6.xml','encfs6.xml','cryfs.config','vault.cryptomator','masterkey.cryptomator','.securefs.json')"
static int in_vaults(bd_catalog *cat, stray *v, size_t n)
{
    int64_t any = 0;
    sqlite3_stmt *q;
    if (past_ask(cat, "SELECT EXISTS(SELECT 1 FROM nodes WHERE name IN " VAULT_NAMES " AND is_dir=0) AND ?1=?1 AND ?2=?2 AND ?3=?3", 0, 0, 0, &any, NULL) != 0) return -1;
    if (!any) return 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes n WHERE n.id=?1 AND EXISTS(SELECT 1 FROM nodes k WHERE k.name IN " VAULT_NAMES " AND k.is_dir=0 AND k.source_id=n.source_id"
                                    " AND substr(n.rel_path,1,length(k.rel_path)-length(k.name))=substr(k.rel_path,1,length(k.rel_path)-length(k.name)))", -1, &q, NULL) != SQLITE_OK) return -1;
    int rc = SQLITE_DONE;
    for (size_t i = 0; i < n && (rc == SQLITE_DONE || rc == SQLITE_ROW); i++) {
        if (v[i].dir == NOWHERE || !v[i].like) continue;
        sqlite3_bind_int64(q, 1, v[i].r->node);
        rc = sqlite3_step(q);
        v[i].vault = rc == SQLITE_ROW;
        sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE || rc == SQLITE_ROW ? 0 : -1;
}

typedef struct { int64_t dir; const name_mark *mark; } mark_place;
static int by_mark_place(const void *a, const void *b)
{
    const mark_place *x = a, *y = b;
    return x->dir != y->dir ? (x->dir < y->dir ? -1 : 1) : x->mark != y->mark ? (x->mark < y->mark ? -1 : 1) : 0;
}

/* home of each mark: a file with it was there before that looks like no known type either, and had come in the
 * place of none that went. Of a stray whose mark is an ending: one was in its folder. */
static int marks_home(bd_catalog *cat, const hits *h, folder_pair *f, size_t nf, name_mark *m, size_t nm, stray *v, size_t ns)
{
    size_t n = 0;
    int64_t *came = malloc((h->n + 1) * sizeof(*came)); /* those that did, or got their name in the place of another */
    mark_place *at = malloc((ns + 1) * sizeof(*at));      /* where there are strays with a mark that is an ending */
    char *home = calloc(ns + 1, 1);
    size_t na = 0;
    if (!came || !at || !home) {
        free(came);
        free(at);
        free(home);
        return -1;
    }
    for (size_t i = 0; i < ns; i++) if (v[i].mark && *v[i].mark->end) at[na++] = (mark_place){v[i].r->dir, v[i].mark};
    qsort(at, na, sizeof(*at), by_mark_place);
    for (size_t i = 0; i < h->n; i++)
        if (h->v[i].first && (h->v[i].pair == PAIR_NAME || folder_of(f, nf, h->v[i].job, h->v[i].src, h->v[i].dir))) came[n++] = h->v[i].node;
    qsort(came, n, sizeof(*came), by_id);
    sqlite3_stmt *q = NULL, *a = NULL;
    int rc = sqlite3_prepare_v2(cat->db, "SELECT n.id, n.name, COALESCE(n.parent_id,0) FROM nodes n WHERE n.is_dir=0", -1, &q, NULL);
    if (rc == SQLITE_OK) rc = sqlite3_prepare_v2(cat->db, "SELECT first_job, COALESCE(looks,0) FROM versions WHERE node_id=?1 ORDER BY first_job LIMIT 1", -1, &a, NULL);
    while (rc == SQLITE_OK && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        rc = SQLITE_OK;
        const int64_t id = sqlite3_column_int64(q, 0);
        const char *name = (const char *)sqlite3_column_text(q, 1);
        if (!name) continue;
        name_mark key = {ending_of(name), 0, 0, 0, 0, 0, 0, 0};
        key.shape = shape_of(name, key.end);
        name_mark *k = bsearch(&key, m, nm, sizeof(key), by_mark);
        const mark_place here = {sqlite3_column_int64(q, 2), k};
        const mark_place *p = k ? bsearch(&here, at, na, sizeof(here), by_mark_place) : NULL;
        if (!k || (k->home && (!p || home[p - at])) || bsearch(&id, came, n, sizeof(id), by_id)) continue;
        sqlite3_bind_int64(a, 1, id);
        const int there = sqlite3_step(a) == SQLITE_ROW && sqlite3_column_int64(a, 0) < k->first, looks = there ? sqlite3_column_int(a, 1) : 0;
        sqlite3_reset(a);
        /* A source file that is noise is none, though others there have its ending. */
        if (!there || (*k->end && bd_looks_something(looks))) continue;
        k->home = 1;
        if (p) home[p - at] = 1;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(a);
    for (size_t i = 1; i < na; i++) if (by_mark_place(&at[i - 1], &at[i]) == 0) home[i] |= home[i - 1];
    for (size_t i = na; i-- > 1;) if (by_mark_place(&at[i - 1], &at[i]) == 0) home[i - 1] |= home[i];
    for (size_t i = 0; i < ns && rc == SQLITE_DONE; i++) {
        const mark_place key = {v[i].r->dir, v[i].mark};
        const mark_place *p = v[i].mark && *v[i].mark->end && v[i].dir != POOL ? bsearch(&key, at, na, sizeof(key), by_mark_place) : NULL;
        v[i].home = v[i].mark && (p ? home[p - at] : v[i].mark->home);
    }
    free(came);
    free(at);
    free(home);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* <name>.<more> with another ending than the one that went from there in the same scan: which, from 1 on; 0 none. */
static size_t stem_went(const hits *h, const hit_row *r)
{
    const size_t len = (size_t)(ending_of(r->name) - r->name);
    size_t lo = 0, hi = h->nw;
    if (!r->name[len] || r->name[len - 1] != '.') return 0;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const went_row *g = &h->w[mid];
        const int d = g->src != r->src ? (g->src < r->src ? -1 : 1) : g->dir != r->dir ? (g->dir < r->dir ? -1 : 1) : strncmp(g->name, r->name, len);
        if (d < 0) lo = mid + 1;
        else hi = mid;
    }
    for (; lo < h->nw && h->w[lo].src == r->src && h->w[lo].dir == r->dir && strncmp(h->w[lo].name, r->name, len) == 0; lo++)
        if (h->w[lo].job == r->job && bd_looks_something(h->w[lo].looks) && !strchr(h->w[lo].name + len, '.')) return lo + 1;
    return 0;
}

static int evident(const hits *h, const stray *s)
{
    if (!s->like || s->own || s->vault || s->dir == NOWHERE) return 0;
    if (!s->mark) return s->r->typed == 1;
    return !s->home && (s->mark->shared || stem_went(h, s->r) != 0);
}

/* The folders from which files went, by job; and POOL, of each job and root the files of those that went whole. */
static int folders_find(bd_catalog *cat, const hits *h, folder_pair **out, size_t *n)
{
    sqlite3_stmt *q;
    size_t k = 0;
    int rc = SQLITE_ROW;
    folder_pair *f = malloc((2 * h->nw + 1) * sizeof(*f));
    if (!f) return -1;
    for (size_t i = 0; i < h->nw; i++) {
        const went_row *g = &h->w[i];
        f[i] = (folder_pair){g->job, g->src, g->dir, 1, !g->pair && !g->moved && bd_looks_something(g->looks), 0, 0, 0, 0, 0, 0};
    }
    *n = h->nw;
    qsort(f, *n, sizeof(*f), by_folder);
    for (size_t i = 1; i < *n; i++) {
        if (by_folder(&f[k], &f[i]) == 0) {
            f[k].went += f[i].went;
            f[k].something += f[i].something;
        } else f[++k] = f[i];
    }
    *n = k + 1;
    /* Whole: it is gone, or nothing is left in it but files of before that look encrypted now. */
    if (sqlite3_prepare_v2(cat->db, "SELECT " STATE_AFTER("n", "?2") " OR NOT EXISTS(SELECT 1 FROM nodes k WHERE k.parent_id=?1 AND k.is_dir=0 AND NOT " STATE_AFTER("k", "?2") " AND NOT EXISTS(SELECT 1 FROM versions kv WHERE kv.id=k.current_version_id AND kv.looks=" BD_STR(LOOKS_NOISE) " AND EXISTS(SELECT 1 FROM versions kf WHERE kf.node_id=k.id AND kf.first_job<?2))) FROM nodes n WHERE n.id=?1", -1, &q, NULL) != SQLITE_OK) {
        free(f);
        return -1;
    }
    const size_t folders = *n;
    for (size_t i = 0; i < folders && rc == SQLITE_ROW; i++) {
        if (!f[i].dir || !f[i].something) continue;
        sqlite3_bind_int64(q, 1, f[i].dir);
        sqlite3_bind_int64(q, 2, f[i].job);
        rc = sqlite3_step(q);
        const int gone = rc == SQLITE_ROW && sqlite3_column_int(q, 0) != 0;
        sqlite3_reset(q);
        if (!gone) continue;
        f[i].pool = 1;
        if (*n > folders && f[*n - 1].job == f[i].job && f[*n - 1].src == f[i].src) f[*n - 1].something += f[i].something;
        else f[(*n)++] = (folder_pair){f[i].job, f[i].src, POOL, 0, f[i].something, 0, 0, 0, 0, 0, 0};
    }
    sqlite3_finalize(q);
    qsort(f, *n, sizeof(*f), by_folder);
    *out = f;
    return rc == SQLITE_ROW || rc == SQLITE_DONE ? 0 : -1;
}

/* A file as long as r, to the byte, went from there in the same scan. */
static int same_size_went(const hits *h, const hit_row *r)
{
    size_t lo = 0, hi = h->nw;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const went_row *g = &h->w[mid];
        if (g->src != r->src ? g->src < r->src : g->dir < r->dir) lo = mid + 1;
        else hi = mid;
    }
    for (; lo < h->nw && h->w[lo].src == r->src && h->w[lo].dir == r->dir; lo++) if (h->w[lo].job == r->job && r->size > 0 && h->w[lo].size == r->size) return 1;
    return 0;
}

/* The new files that may be some that went: strays, and where they came. */
static int strays_find(bd_catalog *cat, hits *h, folder_pair *f, size_t nf, stray **out, size_t *n)
{
    sqlite3_stmt *q;
    size_t cap = 0;
    int rc = SQLITE_ROW;
    if (sqlite3_prepare_v2(cat->db, "SELECT " STATE_AFTER("n", "(?2-1)") " FROM nodes n WHERE n.id=?1", -1, &q, NULL) != SQLITE_OK) return -1;
    for (size_t i = 0; i < h->n && rc == SQLITE_ROW; i++) {
        hit_row *r = &h->v[i];
        if (!comes(r, 0) || r->pair || !r->looks) continue;
        const int usual = bd_ending_usual(r->name) || bd_ending_own(r->name);
        const int like = BD_LOOKS_BROKEN(r->looks) || r->looks == BD_LOOKS_ODD || ((r->looks == BD_LOOKS_OTHER || r->looks == BD_LOOKS_MIXED) && same_size_went(h, r));
        if (usual && !(r->typed == 1 ? like : r->looks == BD_LOOKS_NOISE)) continue;
        if (more_room((void **)out, *n, &cap, sizeof(**out)) != 0) {
            rc = SQLITE_NOMEM;
            break;
        }
        stray *s = &(*out)[(*n)++];
        *s = (stray){r, like, usual && r->typed != 1, 0, 0, NOWHERE, NULL};
        folder_pair *at = folder_of(f, nf, r->job, r->src, r->dir);
        if (at) s->dir = r->dir;
        else if (r->dir && (at = folder_of(f, nf, r->job, r->src, POOL)) != NULL) {
            sqlite3_bind_int64(q, 1, r->dir);
            sqlite3_bind_int64(q, 2, r->job);
            rc = sqlite3_step(q);
            if (rc == SQLITE_ROW && sqlite3_column_int(q, 0)) s->dir = POOL;
            else if (rc == SQLITE_DONE) rc = SQLITE_ROW;
            sqlite3_reset(q);
        }
    }
    sqlite3_finalize(q);
    return rc == SQLITE_ROW ? 0 : -1;
}

/* The endings, or the names without one, that those that look encrypted have. */
static int name_marks(bd_catalog *cat, hits *h, folder_pair *f, size_t nf, stray *v, size_t n, name_mark **out, size_t *nm)
{
    size_t cap = 0, k = 0;
    for (size_t i = 0; i < n + h->n; i++) {
        const stray *s = i < n ? &v[i] : NULL;
        const hit_row *r = s ? s->r : &h->v[i - n];
        if (s ? !s->like || s->own || s->vault || s->dir == NOWHERE || r->typed == 1 : r->pair != PAIR_NAME || r->mine || !r->first || turned_as(r) != TURN_NOISE) continue;
        if (more_room((void **)out, *nm, &cap, sizeof(**out)) != 0) return -1;
        const char *end = ending_of(r->name);
        (*out)[(*nm)++] = (name_mark){end, shape_of(r->name, end), r->job, 1, 1, !s, 0, 0};
    }
    if (!*nm) return 0;
    name_mark *m = *out;
    qsort(m, *nm, sizeof(*m), by_mark);
    for (size_t i = 1; i < *nm; i++) {
        if (by_mark(&m[k], &m[i]) == 0) {
            m[k].broken++;
            m[k].all++;
            m[k].named += m[i].named;
            if (m[i].first < m[k].first) m[k].first = m[i].first;
        } else m[++k] = m[i];
    }
    *nm = k + 1;
    for (size_t i = 0; i < n; i++) {
        name_mark key = {ending_of(v[i].r->name), 0, 0, 0, 0, 0, 0, 0};
        if (v[i].own || (v[i].r->typed == 1 && v[i].like)) continue;
        key.shape = shape_of(v[i].r->name, key.end);
        v[i].mark = bsearch(&key, m, *nm, sizeof(key), by_mark);
    }
    if (marks_home(cat, h, f, nf, m, *nm, v, n) != 0) return -1;
    for (size_t i = 0; i < n; i++) if (v[i].mark && v[i].dir != NOWHERE && !v[i].home) v[i].mark->home = 0; /* some came where none was */
    for (size_t i = 0; i < n; i++) {
        /* Of others nothing is told, nor of one of a known type of which some may be encrypted. */
        if (v[i].mark && bd_looks_something(v[i].r->looks) && v[i].r->looks != BD_LOOKS_KNOWN && !v[i].like) v[i].mark->all++;
    }
    /* Shared: by most of what has it; by names with no ending, or each with another one as long, together. */
    enum { LONGEST = 32 };
    int64_t few[LONGEST + 1][2] = {{0}};
    for (size_t i = 0; i < *nm; i++) {
        const size_t len = strlen(m[i].end);
        if (m[i].home || len > LONGEST || (len && m[i].broken >= ENCRYPTS_MIN)) continue;
        few[len][0] += m[i].broken;
        few[len][1] += m[i].all;
    }
    for (size_t i = 0; i < *nm; i++) {
        const size_t len = strlen(m[i].end);
        const int alone = len > LONGEST || (len && m[i].broken >= ENCRYPTS_MIN);
        const int64_t broken = alone ? m[i].broken : few[len][0], all = alone ? m[i].all : few[len][1];
        m[i].shared = !m[i].home && broken >= ENCRYPTS_MIN && broken * 2 >= all;
    }
    return 0;
}

/* Of the strays of that job, how many have a part of the name of one that went from there, or are as
 * long as one, or little longer: what encrypts leaves the length, or puts its own few bytes to it. */
static int64_t fits(const hits *h, const stray *v, size_t n, int64_t job)
{
    int64_t fit = 0;
    for (size_t i = 0; i < n; i++) {
        const hit_row *r = v[i].r;
        if (r->job != job || !evident(h, &v[i])) continue;
        int is = stem_went(h, r) != 0;
        for (size_t k = 0; k < h->nw && !is; k++) {
            const went_row *g = &h->w[k];
            is = g->job == job && g->src == r->src && g->dir == r->dir && g->size > 0 && g->size <= r->size && r->size - g->size <= 1024;
        }
        fit += is;
    }
    return fit;
}

static int by_node(const void *a, const void *b)
{
    const hit_row *x = a, *y = b;
    return x->node != y->node ? (x->node < y->node ? -1 : 1) : x->job != y->job ? (x->job < y->job ? -1 : 1) : (x->ver > y->ver) - (x->ver < y->ver);
}

/* How a name is made: how long it is before the ending, and whether of hex digits alone. */
typedef struct { int64_t job, src; int is; int64_t ms, n; } name_shape;

static int by_shape(const void *a, const void *b)
{
    const name_shape *x = a, *y = b;
    return x->job != y->job ? (x->job < y->job ? -1 : 1) : x->src != y->src ? (x->src < y->src ? -1 : 1) : (x->is > y->is) - (x->is < y->is);
}

static name_shape shape_in(int64_t job, int64_t src, const char *name)
{
    const size_t n = strcspn(name, ".");
    return (name_shape){job, src, n < 8 ? 0 : (int)n * 2 + (strspn(name, "0123456789abcdefABCDEF-") >= n), 0, 0};
}

/* The names that those have that are no whole files of their ending, and none of what went in the same scan:
 * all that came there with such a name is of one hand, also that of which it cannot be told by what it holds. */
static int shapes_find(const hits *h, name_shape **out, size_t *n)
{
    size_t k = 0;
    name_shape *v = malloc((h->n + 1) * sizeof(*v));
    if (!v) return -1;
    for (size_t i = 0; i < h->n; i++) {
        const hit_row *r = &h->v[i];
        if (r->first && r->pair == PAIR_SCAN && r->typed == 1) v[k++] = shape_in(r->job, r->src, r->name);
    }
    qsort(v, k, sizeof(*v), by_shape);
    *n = 0;
    for (size_t i = 0; i < k; i++) if (v[i].is && (!*n || by_shape(&v[*n - 1], &v[i]) != 0)) v[(*n)++] = v[i];
    for (size_t i = 0; i < h->nw && *n; i++) {
        const name_shape key = shape_in(h->w[i].job, h->w[i].src, h->w[i].name);
        name_shape *is = bsearch(&key, v, *n, sizeof(key), by_shape);
        if (is) memmove(is, is + 1, (size_t)(v + --*n - is) * sizeof(*is));
    }
    *out = v;
    return 0;
}

/* Those that ENCRYPTS_MIN files or more of a scan have: other scans may have found files of the same hand. */
static int hands_find(const hits *h, name_shape **out, size_t *n)
{
    size_t k = 0;
    if (shapes_find(h, out, n) != 0) return -1;
    name_shape *v = *out;
    for (size_t i = 0; i < h->n && *n; i++) {
        const hit_row *r = &h->v[i];
        if (!r->first || r->pair != PAIR_SCAN || r->mine) continue;
        const name_shape key = shape_in(r->job, r->src, r->name);
        name_shape *is = bsearch(&key, v, *n, sizeof(key), by_shape);
        if (!is) continue;
        is->n++;
        is->ms = r->ms;
    }
    for (size_t i = 0; i < *n; i++) if (v[i].n >= ENCRYPTS_MIN) v[k++] = v[i];
    *n = k;
    return 0;
}

static int of_hand(const name_shape *v, size_t n, const name_shape *key, int64_t ms)
{
    for (size_t i = 0; i < n; i++) if (v[i].src == key->src && v[i].is == key->is && llabs(v[i].ms - ms) <= AROUND_MS) return 1;
    return 0;
}

/* New files in folders from which more went than came under other names: the original of such a one is among
 * those, if a part of it is encrypted and none could tell. One that is whole has to be as long as one that went.
 * hands (NULL: of the scans that have an attack): in the others, those alone with a name as one of them gave. */
static int maybes_find(bd_catalog *cat, hits *h, folder_pair *f, size_t nf, const name_shape *hands, size_t nh)
{
    sqlite3_stmt *q, *put;
    int rc = bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS change_open(job INTEGER PRIMARY KEY); DELETE FROM temp.change_open"), any = 0;
    if (rc || sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.change_open VALUES(?1)", -1, &put, NULL) != SQLITE_OK) return -1;
    for (size_t i = 0; i < nf && !rc; i++) {
        f[i].open = f[i].dir != POOL && f[i].went > f[i].any && !f[i].stands == !!hands;
        if (!f[i].open) continue;
        sqlite3_bind_int64(put, 1, f[i].job);
        rc = sqlite3_step(put) == SQLITE_DONE ? 0 : -1;
        sqlite3_reset(put);
        any = 1;
    }
    sqlite3_finalize(put);
    if (rc || !any) return rc;
    if (sqlite3_prepare_v2(cat->db, ROW_COLS " WHERE v.first_job>=?1 AND ?2=?2 AND v.first_job IN (SELECT job FROM temp.change_open) AND n.is_dir=0 AND " BD_SQL_ACTIVE("n")
                                    " AND NOT " BD_SQL_NOT_FIRST("v") "", -1, &q, NULL) != SQLITE_OK) return -1;
    const size_t had = h->n;
    if (rows_take(cat, h, q, 0, 0) != 0) return -1;
    size_t k = had, ns = 0;
    name_shape *shapes = NULL;
    int64_t (*seen)[2] = malloc((had + 1) * sizeof(*seen)); /* the versions there were, and where */
    if (seen && hands && (shapes = malloc((h->nw + 1) * sizeof(*shapes))) != NULL) { /* what went had such names: a program's own */
        for (size_t i = 0; i < h->nw; i++) {
            const name_shape key = shape_in(h->w[i].job, h->w[i].src, h->w[i].name);
            if (of_hand(hands, nh, &key, h->w[i].ms)) shapes[ns++] = key;
        }
        qsort(shapes, ns, sizeof(*shapes), by_shape);
    }
    if (!seen || (hands ? !shapes : shapes_find(h, &shapes, &ns) != 0)) {
        free(seen);
        return -1;
    }
    for (size_t i = 0; i < had; i++) {
        seen[i][0] = h->v[i].ver;
        seen[i][1] = (int64_t)i;
    }
    qsort(seen, had, sizeof(*seen), by_id);
    for (size_t i = had; i < h->n; i++) {
        hit_row *r = &h->v[i];
        const int64_t *was = bsearch(&r->ver, seen, had, sizeof(*seen), by_id);
        hit_row *of = was ? &h->v[was[1]] : r;
        folder_pair *at = folder_of(f, nf, r->job, r->src, r->dir);
        const name_shape key = shape_in(r->job, r->src, r->name);
        const int alike = ns && bsearch(&key, shapes, ns, sizeof(key), by_shape);
        const int may = at && at->open && ((r->looks != BD_LOOKS_TEXT && r->looks != BD_LOOKS_WHOLE) || same_size_went(h, r)) &&
                        (!hands || (!alike && of_hand(hands, nh, &key, r->ms)));
        if (!was && !may) {
            free(r->name);
            continue;
        }
        if (may && !of->pair && !of->maybe) {
            of->sure = hands || alike;
            if (of->sure) of->pair = PAIR_SCAN;
            else of->maybe = 1;
            at->any++;
        }
        if (was) free(r->name);
        else h->v[k++] = *r;
    }
    h->n = k;
    free(shapes);
    free(seen);
    qsort(h->v, h->n, sizeof(*h->v), by_node);
    return 0;
}

/* What the person encrypted in the scans of an alarm that another hand raised (event.mine): <name>.gpg in the place
 * of <name>.txt, by the same rule as <name>.txt.gpg. Where nothing else in them turned, it is what raised it. */
static int own_in_alarms(hits *h, stray *v, size_t n)
{
    char *other = calloc((size_t)h->na + 1, 1);
    if (!other) return -1;
    for (size_t i = 0; i < h->n + n; i++) {
        const stray *s = i < n ? &v[i] : NULL;
        const hit_row *r = s ? s->r : &h->v[i - n];
        const own_scan *a = (s ? s->like && !s->own && s->dir != NOWHERE : !r->mine && turned_as(r) == TURN_NOISE) ? own_scan_of(h, r->job, r->src) : NULL;
        if (a) other[a - h->a] = 1;
    }
    for (size_t i = 0; i < n; i++) {
        hit_row *r = v[i].r;
        const own_scan *a = v[i].like && v[i].own && !r->pair ? own_scan_of(h, r->job, r->src) : NULL;
        const size_t of = a && other[a - h->a] ? stem_went(h, r) : 0;
        if (!of || h->w[of - 1].pair) continue;
        newcomer(r, PAIR_SCAN);
        h->w[of - 1].pair = PAIR_SCAN;
        h->w[of - 1].mine = r->mine = 1;
        r->mate = of;
        r->sure = 1;
    }
    free(other);
    return 0;
}

static int names_find(bd_catalog *cat, hits *h)
{
    folder_pair *f = NULL;
    stray *v = NULL;
    name_mark *m = NULL;
    size_t nf = 0, n = 0, nm = 0, any = 0;
    if (!h->nw || !h->n) return 0;
    int rc = folders_find(cat, h, &f, &nf);
    if (!rc) rc = strays_find(cat, h, f, nf, &v, &n);
    for (size_t i = 0; i < n; i++) any += v[i].like && v[i].dir != NOWHERE;
    if (!rc && any) rc = in_vaults(cat, v, n);
    if (!rc && any) rc = name_marks(cat, h, f, nf, v, n, &m, &nm);
    for (size_t i = 0; i < n && !rc && any; i++) if (evident(h, &v[i])) folder_of(f, nf, v[i].r->job, v[i].r->src, v[i].dir)->came++;
    /* In the place of as many, or nearly, each scan by itself: else some were deleted, and others came. A quarter
     * of those looked like something: a program that keeps its files encrypted replaces them by others. In
     * one folder alone, as where downloads are kept, their names or sizes have to say so too. */
    for (size_t i = 0, j; i < nf && !rc && any; i = j) {
        int64_t pairs = 0, things = 0, came = 0, places = 0;
        for (j = i; j < nf && f[j].job == f[i].job; j++) {
            const int64_t went = f[j].dir == POOL ? f[j].something : f[j].went;
            pairs += f[j].came < went ? f[j].came : went;
            things += f[j].came < f[j].something ? f[j].came : f[j].something;
            came += f[j].came;
            places += !f[j].came ? 0 : f[j].dir == POOL ? 2 : 1;
        }
        const int stands = pairs * 2 >= came && things && things * 4 >= came && (places > 1 || fits(h, v, n, f[i].job) * 2 >= came);
        for (size_t k = i; k < j; k++) {
            f[k].stands = came && stands;
            f[k].sure = f[k].came && stands;
        }
    }
    for (size_t i = 0; i < n && !rc && any; i++)
        if (v[i].mark && evident(h, &v[i]) && folder_of(f, nf, v[i].r->job, v[i].r->src, v[i].dir)->sure) v[i].mark->named += ENCRYPTS_MIN;
    for (size_t i = 0; i < n && !rc && any; i++) {
        hit_row *r = v[i].r;
        const folder_pair *at = v[i].dir == NOWHERE ? NULL : folder_of(f, nf, r->job, r->src, v[i].dir);
        const int its = v[i].mark && v[i].mark->shared && (*v[i].mark->end ? !v[i].home : at && !v[i].vault) && v[i].mark->named >= ENCRYPTS_MIN;
        if (!its && !(at && at->sure && evident(h, &v[i]))) continue;
        newcomer(r, PAIR_SCAN);
        r->sure = 1;
        r->mark = its && *v[i].mark->end ? v[i].mark->end : NULL;
        folder_pair *of = v[i].dir == POOL ? folder_of(f, nf, r->job, r->src, POOL) : folder_of(f, nf, r->job, r->src, r->dir);
        if (of) of->any++;
    }
    if (!rc && any) rc = own_in_alarms(h, v, n);
    /* A scan that raised an alarm needs no other evidence, but a vault that came as others went is the person's. */
    for (int way = 0; way < 2; way++)
        for (size_t i = 0; i < n && !rc && any; i++) {
            hit_row *r = v[i].r;
            if (r->pair || !v[i].like || v[i].vault || v[i].dir == NOWHERE || !own_scan_of(h, r->job, r->src)) continue;
            folder_pair *at = folder_of(f, nf, r->job, r->src, v[i].dir);
            if (!at->something) continue;
            if (way) {
                newcomer(r, PAIR_SCAN);
                r->sure = at->any >= ENCRYPTS_MIN && at->any <= at->something;
            } else at->any++;
        }
    /* Others that look encrypted, of which nothing else says so: named, and what went from there comes back too. */
    for (size_t i = 0; i < n && !rc && any; i++) {
        hit_row *r = v[i].r;
        folder_pair *at = r->pair || !v[i].like || v[i].own || v[i].vault || v[i].dir == NOWHERE || !*ending_of(r->name) ? NULL : folder_of(f, nf, r->job, r->src, v[i].dir);
        if (!at || !at->stands) continue;
        r->maybe = 1;
        at->any++;
    }
    free(v);
    v = NULL;
    if (!rc && any) rc = maybes_find(cat, h, f, nf, NULL, 0);
    name_shape *hands = NULL;
    size_t nh = 0;
    if (!rc && any) rc = hands_find(h, &hands, &nh);
    if (!rc && nh) rc = maybes_find(cat, h, f, nf, hands, nh);
    free(hands);
    for (size_t i = 0; i < h->nw && !rc && any; i++) {
        went_row *g = &h->w[i];
        const folder_pair *at = folder_of(f, nf, g->job, g->src, g->dir);
        if (at->pool) at = folder_of(f, nf, g->job, g->src, POOL);
        if (!g->pair && at->any) g->pair = PAIR_SCAN;
    }
    free(f);
    free(v);
    free(m);
    return rc;
}

/* pair and was of the rows that came where others went. */
static int pairs_find(bd_catalog *cat, hits *h)
{
    for (size_t i = 0; i < h->n; i++) {
        hit_row *r = &h->v[i];
        const hit_row *was = row_before(h, i);
        /* What is rewritten each time anew is a vault in use; and what has no ending, a part of one. */
        r->once = r->ending && !(was && !was->first && bd_looks_turned(was->was, was->prev_size, was->looks, was->size) == TURN_NOISY);
    }
    for (size_t i = 0; i < h->n && h->nw; i++) {
        hit_row *r = &h->v[i];
        if (!comes(r, 1) || made_of_another(r)) continue;
        for (const char *dot = strchr(r->name, '.'); dot && !r->pair; dot = strchr(dot + 1, '.')) {
            size_t len = (size_t)(dot - r->name);
            for (size_t k = len ? went_at(h, r->src, r->dir, r->name, len) : h->nw; k < h->nw && !r->pair; k++) {
                went_row *g = &h->w[k];
                if (g->src != r->src || g->dir != r->dir || strncmp(g->name, r->name, len) != 0 || g->name[len]) break;
                if (g->job < r->job || g->ms - r->ms > BURST_WINDOW_MS) continue;
                newcomer(r, PAIR_NAME);
                g->pair = PAIR_NAME;
                g->mine = r->mine = bd_ending_person(r->name, r->looks);
                r->mate = k + 1;
                r->more = len;
                r->was = g->looks;
                r->prev_size = g->size;
            }
        }
    }
    return pairs_moved(h) != 0 || marks_find(h) != 0 || names_find(cat, h) != 0 || pairs_by_mark(h) != 0 ? -1 : 0;
}

/* ---- What each job found ------------------------------------------------------ */

static int by_sum(const void *a, const void *b)
{
    const job_sum *x = a, *y = b;
    return (x->job > y->job) - (x->job < y->job);
}

static const job_sum *sum_of(const hits *h, int64_t job)
{
    job_sum key;
    key.job = job;
    return h->nj ? bsearch(&key, h->j, h->nj, sizeof(key), by_sum) : NULL;
}

static int sums_find(hits *h)
{
    h->nj = 0;
    for (size_t i = 0; i < h->n + h->nw; i++) {
        const hit_row *r = i < h->n ? &h->v[i] : NULL;
        const went_row *g = r ? NULL : &h->w[i - h->n];
        const int as = r ? turned_as(r) : 0;
        if (more_room((void **)&h->j, h->nj, &h->capj, sizeof(*h->j)) != 0) return -1;
        job_sum *s = &h->j[h->nj++];
        memset(s, 0, sizeof(*s));
        s->job = r ? r->job : g->job;
        s->ms = r ? r->ms : g->ms;
        s->changed = r && !r->first;
        s->lost = g && !g->kept;
        s->gone = s->lost && !g->pair && bd_looks_something(g->looks);
        s->came = r && r->first && r->pair != PAIR_NAME && BD_LOOKS_BROKEN(r->looks) && !bd_ending_usual(r->name);
        s->noisy = as == TURN_NOISY && !r->first && !bd_looks_something(r->was) && r->once;
        if (as && as != TURN_UNTOLD) s->turned[r->mine]++;
    }
    if (!h->nj) return 0;
    qsort(h->j, h->nj, sizeof(*h->j), by_sum);
    size_t k = 0;
    for (size_t i = 1; i < h->nj; i++) {
        job_sum *s = &h->j[k];
        const job_sum *x = &h->j[i];
        if (x->job != s->job) {
            h->j[++k] = *x;
            continue;
        }
        s->changed += x->changed;
        s->lost += x->lost;
        s->gone += x->gone;
        s->came += x->came;
        s->noisy += x->noisy;
        s->turned[0] += x->turned[0];
        s->turned[1] += x->turned[1];
    }
    h->nj = k + 1;
    return 0;
}

/* That hand did something in the job: files turned, or went while as many or
 * ENCRYPTS_MIN came that look like noise. */
static int job_hit(const job_sum *s, int mine)
{
    return s && (s->turned[mine] || (!mine && s->came >= ENCRYPTS_MIN && s->gone));
}

/* large: BURST_MIN_FILES or more, and a quarter of those that were there before the job. Only of
 * jobs in which files turned: of others nothing goes by it. */
static int larges_find(bd_catalog *cat, hits *h)
{
    sqlite3_stmt *q;
    int rc = SQLITE_ROW;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n WHERE n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id AND v.first_job<?1) AND NOT " STATE_AFTER("n", "(?1-1)"),
                           -1, &q, NULL) != SQLITE_OK) return -1;
    for (size_t i = 0; i < h->nj && rc == SQLITE_ROW; i++) {
        job_sum *s = &h->j[i];
        if (s->changed + s->lost < BURST_MIN_FILES || (!job_hit(s, 0) && s->noisy < BURST_MIN_FILES)) continue;
        sqlite3_bind_int64(q, 1, s->job);
        rc = sqlite3_step(q);
        const int64_t there = rc == SQLITE_ROW ? sqlite3_column_int64(q, 0) : 0;
        s->large = rc == SQLITE_ROW && job_hit(s, 0) && (s->changed + s->lost) * 4 >= there;
        s->tenth = rc == SQLITE_ROW && s->noisy >= BURST_MIN_FILES && s->noisy * NOISY_SHARE >= there;
        sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_ROW ? 0 : -1;
}

/* All else that was changed in the jobs in which files turned: rows_find leaves out what
 * looks as it should. */
static int rows_with(bd_catalog *cat, hits *h, int64_t news)
{
    sqlite3_stmt *q;
    const size_t had = h->n;
    int rc = SQLITE_DONE, any = 0;
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS change_with(job INTEGER PRIMARY KEY); DELETE FROM temp.change_with") != 0 ||
        sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.change_with SELECT ?1", -1, &q, NULL) != SQLITE_OK) return -1;
    for (size_t i = 0; i < h->nj && rc == SQLITE_DONE; i++) {
        if (!job_hit(&h->j[i], 0)) continue;
        sqlite3_bind_int64(q, 1, h->j[i].job);
        rc = sqlite3_step(q);
        sqlite3_reset(q);
        any = 1;
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) return -1;
    if (!any) return 0;
    if (sqlite3_prepare_v2(cat->db, ROW_COLS " WHERE v.first_job>=?1 AND v.first_job IN (SELECT job FROM temp.change_with) AND NOT " OWN_JOB("v.first_job")
                                    " AND n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND " BD_SQL_NOT_FIRST("v")
                                    " AND (v.looks IN (" BD_STR(LOOKS_TEXT) "," BD_STR(LOOKS_WHOLE) ") OR (v.looks IS NULL AND v.first_job<?2))", -1, &q, NULL) != SQLITE_OK) return -1;
    if (rows_take(cat, h, q, 0, news) != 0) return -1;
    if (h->n == had) return 0;
    qsort(h->v, h->n, sizeof(*h->v), by_node);
    return sums_find(h);
}

/* A job in which files turned that no change's own scans have (its_event). ev: whose;
 * mine: as event.mine, those of either hand on their own. */
typedef struct { int64_t job, ms, files; int mine, ev; } around;

static int by_job(const void *a, const void *b)
{
    const around *x = a, *y = b;
    return x->job != y->job ? (x->job < y->job ? -1 : 1) : x->mine - y->mine;
}

static int by_first(const void *a, const void *b)
{
    const event *x = a, *y = b;
    return x->first != y->first ? (x->first < y->first ? -1 : 1) : 0;
}

static event *event_no(const hits *h, int ev)
{
    for (int i = 0; i < h->ne; i++) if (h->e[i].ev == ev) return &h->e[i];
    return NULL;
}

/* The change that has what that hand did in that job, by its own scans (events_judge):
 * one that encrypted has no more than what its hand did, the other is on its own. */
static event *its_event(const hits *h, int64_t job, int64_t src, int mine)
{
    const own_scan *a = own_scan_of(h, job, src);
    event *e = a ? event_no(h, a->ev) : NULL;
    return e && e->encrypts && e->mine != mine ? NULL : e;
}

static event *encrypting_event(const hits *h, int64_t job, int64_t src, int mine)
{
    event *e = its_event(h, job, src, mine);
    return e && e->encrypts ? e : NULL;
}

/* What the same hand did up to job hi and from job lo on is one event: within a week of
 * one another; or within five, unless the first was over: somebody said that it was
 * right (answered), or a scan on a later day found that it had not gone on. */
static int goes_on(const hits *h, int64_t hi, int64_t hi_ms, int answered, int64_t lo, int64_t lo_ms)
{
    if (lo_ms - hi_ms <= BURST_WINDOW_MS) return 1;
    if (answered || lo_ms - hi_ms > AROUND_MS) return 0;
    for (size_t i = 0; i < h->nscan; i++)
        if (h->scan[i][0] > hi && h->scan[i][0] < lo && h->scan[i][1] >= hi_ms + DAY_MS && h->scan[i][1] < lo_ms) return 0;
    return 1;
}

static int scans_find(bd_catalog *cat, hits *h)
{
    sqlite3_stmt *q;
    size_t cap = 0;
    int rc;
    if (sqlite3_prepare_v2(cat->db, "SELECT j.id, j.started_ms FROM jobs j WHERE j.id IN (SELECT job_id FROM root_scans WHERE whole<>0)", -1, &q, NULL) != SQLITE_OK) return -1;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (more_room((void **)&h->scan, h->nscan, &cap, sizeof(*h->scan)) != 0) break;
        h->scan[h->nscan][0] = sqlite3_column_int64(q, 0);
        h->scan[h->nscan++][1] = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The rows that turned (for a few: into noise, or got the ending of others that did, or as noise with
 * many more) outside the own scans of changes that encrypted and are in none yet: also those that turned
 * into noise among many files that the person deleted or edited. */
static int around_find(const hits *h, int few, around **out, size_t *n)
{
    size_t cap = 0, k = 0;
    *out = NULL;
    *n = 0;
    for (size_t i = 0; i < h->n; i++) {
        const hit_row *r = &h->v[i];
        const int as = turned_as(r);
        const job_sum *s = few && as == TURN_NOISY && !r->first && r->once ? sum_of(h, r->job) : NULL;
        const int counts = as == TURN_NOISE || (as == TURN_NAMED && (!few || r->marked)) || (as == TURN_OTHER && !few) || (s && s->tenth);
        if ((r->how && !(few && r->how == CHANGE_ALL)) || !counts || encrypting_event(h, r->job, r->src, r->mine)) continue;
        if (as == TURN_OTHER && its_event(h, r->job, r->src, r->mine)) continue;
        if (more_room((void **)out, *n, &cap, sizeof(**out)) != 0) return -1;
        /* A vault that the person encrypts is alone no reason to speak of a change. */
        (*out)[(*n)++] = (around){r->job, r->ms, !(few && as == TURN_NAMED && r->mine), r->mine, -1};
    }
    if (!*n) return 0;
    qsort(*out, *n, sizeof(**out), by_job);
    for (size_t i = 1; i < *n; i++) {
        if (by_job(&(*out)[k], &(*out)[i]) == 0) (*out)[k].files += (*out)[i].files;
        else (*out)[++k] = (*out)[i];
    }
    *n = k + 1;
    return 0;
}

static void event_reaches(event *e, int64_t job, int64_t ms)
{
    if (!e->lo || job < e->lo) {
        e->lo = job;
        e->lo_ms = ms;
    }
    if (job > e->hi) {
        e->hi = job;
        e->hi_ms = ms;
    }
}

/* What the change e, which turned r into noise, leaves of a file. */
static void leaves(event *e, const hit_row *r)
{
    if (r->looks != BD_LOOKS_NOISE && r->looks != BD_LOOKS_WEAK) e->by_parts = 1;
    if (r->looks == BD_LOOKS_NOISE && r->was != BD_LOOKS_TEXT && r->was != BD_LOOKS_OTHER) e->by_all = 1;
}

/* scan and turned of each alarm: the last job that found something by the time it was raised
 * (own_scan.scan was that time). */
static void scans_judge(hits *h)
{
    for (int i = 0; i < h->na; i++) {
        own_scan *a = &h->a[i];
        const event *e = event_no(h, a->ev);
        int64_t last = 0;
        a->turned = 0;
        for (size_t k = 0; k < h->nj && e; k++) {
            const job_sum *s = &h->j[k];
            if (s->job < a->first || s->job >= a->last) continue;
            if (s->job <= a->scan && s->changed + s->lost) last = s->job;
            if (job_hit(s, e->mine)) a->turned = 1;
        }
        a->scan = last;
    }
}

/* The change that a job is of as a whole, whatever its files look like: the scan that raised
 * its alarm, and every other of that alarm in which its files turned; NULL: file by file. */
static event *whole_event(const hits *h, int64_t job, int64_t src)
{
    const own_scan *a = own_scan_of(h, job, src);
    event *e = a && a->turned ? event_no(h, a->ev) : NULL;
    return e && e->encrypts && (job == a->scan || job_hit(sum_of(h, job), e->mine)) ? e : NULL;
}

/* Whether files went in a scan of e as several came that look encrypted, or are so from some place on. */
static int scan_broken(const hits *h, const own_scan *a)
{
    for (size_t k = 0; k < h->nj; k++)
        if (h->j[k].job >= a->first && h->j[k].job < a->last && h->j[k].came >= ENCRYPTS_MIN && h->j[k].gone) return 1;
    return 0;
}

static int came_broken(const hits *h, const event *e)
{
    for (int i = 0; i < h->na; i++)
        if (h->a[i].ev == e->ev && scan_broken(h, &h->a[i])) return 1;
    return 0;
}

/* part of each alarm: one in YOURS_SHARE of the files that its scans found changed or gone, or more, look encrypted
 * since. Somebody who says that a change was theirs has seen what most of it is: with fewer such files in it than that
 * it stays theirs, and the few are spoken of on their own (few_find). */
enum { YOURS_SHARE = 3 };
static int parts_find(hits *h)
{
    int64_t (*n)[2] = calloc((size_t)h->na + 1, sizeof(*n)); /* all, and turned */
    if (!n) return -1;
    for (size_t i = 0; i < h->n; i++) {
        const own_scan *a = own_scan_of(h, h->v[i].job, h->v[i].src);
        const int as = a ? turned_as(&h->v[i]) : 0;
        if (a) n[a - h->a][0] += !h->v[i].first;
        if (as && as != TURN_UNTOLD) n[a - h->a][1]++;
    }
    for (size_t i = 0; i < h->nw; i++) {
        const own_scan *a = own_scan_of(h, h->w[i].job, h->w[i].src);
        if (a) n[a - h->a][0] += !h->w[i].still && (h->w[i].pair || !h->w[i].kept);
    }
    for (size_t k = 0; k < h->nj; k++) /* files that look encrypted came as others went, and which for which is not known */
        for (int i = 0; i < h->na; i++)
            if (h->j[k].job >= h->a[i].first && h->j[k].job < h->a[i].last && h->j[k].came >= ENCRYPTS_MIN && h->j[k].gone) n[i][1] += h->j[k].came;
    for (int i = 0; i < h->na; i++) h->a[i].part = n[i][1] && n[i][1] * YOURS_SHARE >= n[i][0];
    free(n);
    return 0;
}

/* Somebody said that e was theirs, and of what none of its alarms found does a good part look encrypted. */
static int is_yours(const hits *h, const event *e)
{
    int is = e->ev && e->answered;
    for (int i = 0; i < h->na && is; i++) if (h->a[i].ev == e->ev && h->a[i].part) is = 0;
    return is;
}

/* When somebody answered for what that job found; 0: nobody did. */
static int64_t answered_at(const hits *h, int64_t job)
{
    for (int i = 0; i < h->na; i++) if (h->a[i].ev > 0 && job >= h->a[i].first && job < h->a[i].last && h->a[i].answered) return h->a[i].answered;
    return 0;
}

/* An alarm that somebody answered, of which no good part looks encrypted, within a week of
 * a change that encrypted: a change of its own, the person's. */
static int answered_apart(hits *h)
{
    int next = 1;
    for (int i = 0; i < h->ne; i++) if (h->e[i].ev >= next) next = h->e[i].ev + 1;
    for (int i = 0; i < h->na; i++) {
        own_scan *a = &h->a[i];
        const event *of = event_no(h, a->ev);
        int64_t first = 0, last = 0, ms = 0;
        int alone = 1;
        if (!of || !of->ev || !of->encrypts || !a->answered || a->part) continue;
        for (int k = 0; k < h->na; k++) {
            const own_scan *b = &h->a[k];
            if (b == a || b->ev != a->ev) continue;
            if (b->first < a->last && a->first < b->last) alone = 0;
            if (!first || b->first < first) {
                first = b->first;
                ms = b->ms;
            }
            if (b->last > last) last = b->last;
        }
        if (!alone || !first) continue;
        event *p = realloc(h->e, ((size_t)h->ne + 1) * sizeof(*p));
        if (!p) return -1;
        h->e = p;
        event *e = event_no(h, a->ev), *own = &h->e[h->ne++];
        memset(own, 0, sizeof(*own));
        own->first = own->core = own->hi = a->first;
        own->last = a->last;
        own->ms = own->core_ms = own->hi_ms = a->ms;
        own->asked = own->yours = 1;
        own->answered = a->answered;
        own->brought = e->brought;
        own->ev = a->ev = next++;
        e->first = first;
        e->last = last;
        e->ms = ms;
        e->answered = 0;
        for (int k = 0; k < h->na; k++) if (h->a[k].ev == e->ev && h->a[k].answered > e->answered) e->answered = h->a[k].answered;
    }
    return 0;
}

/* What each change is, by the files its own scans found. */
static int events_judge(hits *h)
{
    /* Whose hand, by most of the files that turned in its scans. */
    for (size_t i = 0; i < h->n; i++) {
        const own_scan *a = own_scan_of(h, h->v[i].job, h->v[i].src);
        event *e = a ? event_no(h, a->ev) : NULL;
        const int as = e ? turned_as(&h->v[i]) : 0;
        if (as && as != TURN_UNTOLD) e->mine += h->v[i].mine ? 1 : -1;
    }
    for (int i = 0; i < h->ne; i++) h->e[i].mine = h->e[i].mine > 0;
    for (size_t i = 0; i < h->n; i++) {
        const own_scan *a = own_scan_of(h, h->v[i].job, h->v[i].src);
        event *e = a ? event_no(h, a->ev) : NULL;
        int as = e && e->mine == h->v[i].mine ? turned_as(&h->v[i]) : 0;
        if (as == TURN_NOISE || as == TURN_NAMED) e->noise++;
        if (as == TURN_OTHER) e->other++;
        if (as == TURN_NOISY) e->noisy++;
        if (as == TURN_NOISE) leaves(e, &h->v[i]);
    }
    scans_judge(h);
    if (parts_find(h) != 0) return -1;
    for (int i = 0; i < h->ne; i++) {
        event *e = &h->e[i];
        e->by_noisy = e->noisy >= BURST_MIN_FILES && e->noisy > e->noise + e->other;
        e->encrypts = (e->noise + e->other >= ENCRYPTS_MIN || e->by_noisy) && !is_yours(h, e);
    }
    if (answered_apart(h) != 0) return -1;
    qsort(h->e, (size_t)h->ne, sizeof(*h->e), by_first);
    for (int i = 0; i < h->ne; i++) {
        event *e = &h->e[i];
        e->by_other = e->other > e->noise;
        e->core = e->first;
        e->core_ms = e->hi_ms = e->ms;
        e->hi = e->first;
        e->broken = came_broken(h, e);
        e->yours = is_yours(h, e);
        if (!e->encrypts) continue;
        /* It began with the first file that turned, or the scan that raised the alarm: what was
         * deleted before may have been the person's doing, and a restore says that it is not in it. */
        int64_t turned = 0, turned_ms = 0;
#define EARLIER(j, m, job, ms) do { if (!(j) || (job) < (j)) { (j) = (job); (m) = (ms); } } while (0)
        for (size_t k = 0; k < h->n; k++) {
            const hit_row *r = &h->v[k];
            const own_scan *a = own_scan_of(h, r->job, r->src);
            const int as = a && a->ev == e->ev && r->mine == e->mine ? turned_as(r) : 0;
            if (as && as != TURN_UNTOLD && (as != TURN_NOISY || e->by_noisy)) EARLIER(turned, turned_ms, r->job, r->ms);
        }
        for (int k = 0; k < h->na && turned; k++) {
            const own_scan *a = &h->a[k];
            const job_sum *s = a->ev == e->ev && a->turned && a->scan ? sum_of(h, a->scan) : NULL;
            if (s) EARLIER(turned, turned_ms, s->job, s->ms);
        }
#undef EARLIER
        if (!turned) continue;
        e->core = e->hi = turned;
        e->core_ms = e->hi_ms = turned_ms;
    }
    for (int i = 0; i < h->ne; i++) {
        h->e[i].lo = h->e[i].core;
        h->e[i].lo_ms = h->e[i].core_ms;
    }
    for (size_t i = 0; i < h->n; i++) {
        event *e = its_event(h, h->v[i].job, h->v[i].src, h->v[i].mine);
        if (e && h->v[i].job >= e->core) event_reaches(e, h->v[i].job, h->v[i].ms);
    }
    for (size_t i = 0; i < h->nw; i++) {
        event *e = its_event(h, h->w[i].job, h->w[i].src, h->w[i].mine);
        if (e && h->w[i].job >= e->core) event_reaches(e, h->w[i].job, h->w[i].ms);
    }
    return 0;
}

/* Whose the scans around are in which files turned, of the same hand and as far as it
 * went on (goes_on): the change that follows within a week, else the one before, else
 * the one that follows. e: by first. */
static void around_give(const hits *h, event *e, int ne, around *v, size_t n)
{
    for (int way = 0; way < 3; way++)
        for (size_t k = 0; k < n; k++) {
            around *a = &v[way == 1 ? k : n - 1 - k]; /* from the one next to the change on */
            event *of = NULL;
            if (a->ev >= 0) continue;
            for (int i = 0; i < ne; i++) {
                if (!e[i].encrypts || e[i].mine != a->mine) continue;
                if (e[i].first <= a->job ? way == 1 : (way != 1 && !of)) of = &e[i];
            }
            if (!of || (way == 1 ? !goes_on(h, of->hi, of->hi_ms, of->asked && of->ev, a->job, a->ms) : !goes_on(h, a->job, a->ms, 0, of->lo, of->lo_ms))) continue;
            if (!way && of->lo_ms - a->ms > BURST_WINDOW_MS) continue;
            a->ev = of->ev;
            event_reaches(of, a->job, a->ms);
        }
}

static const around *around_at(const around *v, size_t n, int64_t job, int mine)
{
    around key = {job, 0, 0, mine, 0};
    return n ? bsearch(&key, v, n, sizeof(*v), by_job) : NULL;
}

/* What row r is in event e, by its contents: 0 the person's own. with: it was found by
 * the same scan as files that turned. */
static int judged(const hit_row *r, const event *e, int with)
{
    int as = turned_as(r);
    if (r->pair == PAIR_NAME && !r->looks && !r->size) return 0;
    if (r->first && r->pair == PAIR_SCAN && !r->sure) return CHANGE_UNSURE;
    if (r->maybe) return CHANGE_KEPT;
    if (as == TURN_NOISE || as == TURN_NAMED || (as == TURN_OTHER && e->by_other) || (as == TURN_NOISY && e->by_noisy)) return CHANGE_HIT;
    if (r->first && r->pair == PAIR_NONE) {
        if (r->looks == BD_LOOKS_TEXT || r->looks == BD_LOOKS_WHOLE || (!r->looks && !r->size)) return 0;
        return BD_LOOKS_BROKEN(r->looks) || r->looks == BD_LOOKS_WEAK || !r->looks || (r->looks != BD_LOOKS_KNOWN && e->by_other) || (with && !bd_ending_usual(r->name)) ? CHANGE_KEPT : 0;
    }
    if (r->looks == BD_LOOKS_TEXT || r->looks == BD_LOOKS_WHOLE) return 0;
    if (!r->looks && !r->size && !r->prev_size) return 0;
    if (r->looks == BD_LOOKS_OTHER && as != TURN_OTHER) return e->by_other ? CHANGE_UNSURE : 0; /* what encrypts leaves none with a structure */
    /* Something is left of it: as far as it can be told, as it was before or written so. */
    if (as == TURN_UNTOLD && r->looks && r->looks != BD_LOOKS_WEAK && !(r->looks == BD_LOOKS_MIXED && e->by_other)) return !with ? 0 : e->by_all && !e->by_parts ? CHANGE_KEPT : CHANGE_UNSURE;
    return CHANGE_UNSURE;
}

/* The scan that found r is of the time that e went on, or no more than a week from it. */
static int near_to(const hit_row *r, const event *e)
{
    return (r->job < e->lo ? e->lo_ms - r->ms : r->job > e->hi ? r->ms - e->hi_ms : 0) <= BURST_WINDOW_MS;
}

/* judged; and of what another scan found while e went on, or within a week of it,
 * nobody says that it is the person's where it cannot be told. */
static int judged_in(const hit_row *r, const event *e, int with)
{
    const int how = judged(r, e, with);
    if (how || with || !near_to(r, e)) return how;
    return judged(r, e, 1) ? CHANGE_KEPT : 0;
}

static const event *event_around(const hits *h, int64_t job, int64_t ms, int mine)
{
    const event *of = NULL;
    for (int i = 0; i < h->ne; i++) {
        const event *e = &h->e[i];
        if (!e->encrypts || !e->asked || e->mine != mine) continue;
        if (job >= e->lo && job <= e->hi) return e;
        if (job < e->lo ? e->lo_ms - ms <= BURST_WINDOW_MS : goes_on(h, e->hi, e->hi_ms, e->asked && e->ev, job, ms)) of = e;
    }
    return of;
}

/* Encrypted again: of the same change, whenever that was, unless a later one did it
 * (again_settle). */
static int again(hit_row *r, const hit_row *was)
{
    if (!was || bd_looks_something(was->looks) || (was->how != CHANGE_HIT && was->how != CHANGE_UNSURE) || (!BD_LOOKS_BROKEN(r->looks) && (r->looks != was->looks || bd_looks_something(r->looks)))) return 0;
    r->how = was->how;
    r->ev = was->ev;
    r->again = 1;
    return 1;
}

/* What was noise and is so again, once it is known which event every scan has files of: a
 * version that a scan of a later event found is of that one, not of the older one that
 * left the file as noise first. Whether it hit the file cannot be told, unless most of
 * what it hit was noise before; and a scan within a week of it that found no file of it
 * may still have met one: kept, and named. In the order the files had their contents. */
static int again_settle(hits *h)
{
    around *v = NULL;
    size_t n = 0, cap = 0;
    for (size_t i = 0; i < h->n; i++) {
        const hit_row *r = &h->v[i];
        if (r->how != CHANGE_HIT || r->again || r->mine) continue;
        if (more_room((void **)&v, n, &cap, sizeof(*v)) != 0) {
            free(v);
            return -1;
        }
        v[n++] = (around){r->job, r->ms, 1, 0, r->ev};
    }
    if (n) qsort(v, n, sizeof(*v), by_job);
    for (size_t i = 0; i < h->n; i++) {
        hit_row *r = &h->v[i];
        const hit_row *was = r->again ? row_before(h, i) : NULL;
        if (!was) continue;
        const event *then = event_no(h, was->ev), *of = encrypting_event(h, r->job, r->src, 0);
        const around *at = of ? NULL : around_at(v, n, r->job, 0);
        if (at) of = event_no(h, at->ev);
        r->how = was->how;
        r->ev = was->ev;
        if (of && of->ev != was->ev) {
            r->how = of->by_noisy ? CHANGE_HIT : CHANGE_UNSURE;
            r->ev = of->ev;
        }
        for (int k = 0; k < h->ne && !of && then; k++) {
            const event *e = &h->e[k];
            if (!e->encrypts || e->mine || e == then || e->lo <= then->hi || !near_to(r, e)) continue;
            r->how = CHANGE_KEPT;
            r->ev = e->ev;
        }
    }
    free(v);
    return 0;
}

/* how and ev of every row, in the order the files had their contents. */
static void rows_judge(hits *h, const around *v, size_t n)
{
    for (size_t i = 0; i < h->n; i++) {
        hit_row *r = &h->v[i];
        const event *e = its_event(h, r->job, r->src, r->mine);
        const around *at = e && e->encrypts ? NULL : around_at(v, n, r->job, r->mine);
        if (again(r, row_before(h, i))) {
            if (e && e->encrypts) r->ev = e->ev;
            continue;
        }
        const event *of = r->first ? NULL : whole_event(h, r->job, r->src);
        if (of && (of->mine == r->mine || !turned_as(r) || turned_as(r) == TURN_UNTOLD)) {
            r->how = judged(r, of, 1) == CHANGE_HIT ? CHANGE_HIT : CHANGE_UNSURE;
            r->ev = of->ev;
            continue;
        }
        const int with = job_hit(sum_of(h, r->job), r->mine);
        if (e && !e->encrypts && at && at->ev >= 0 && (turned_as(r) == TURN_NOISE || turned_as(r) == TURN_NAMED)) e = NULL; /* of another */
        if (e && !e->encrypts) {
            r->how = r->first && bd_looks_something(r->looks) && !r->pair && !(e->broken && !bd_ending_usual(r->name)) ? 0 : CHANGE_ALL;
            r->ev = e->ev;
            continue;
        }
        if (!e && at && at->ev >= 0) e = event_no(h, at->ev);
        int in = e != NULL && r->job >= e->lo;
        if (!e && !(e = event_around(h, r->job, r->ms, r->mine))) continue;
        if (!in && r->job > e->lo && r->job < e->hi) in = 1;
        r->how = judged_in(r, e, with);
        if (!in && r->how == CHANGE_UNSURE) r->how = CHANGE_KEPT;
        /* Found with files that turned, it is nobody's for certain. */
        if (with && !r->first && r->how != CHANGE_HIT && (!r->how || sum_of(h, r->job)->large)) r->how = in && sum_of(h, r->job)->large ? CHANGE_UNSURE : CHANGE_KEPT;
        r->ev = e->ev;
    }
}

/* What went with a change: from its own scans all of it, from those around it what
 * others took the place of. */
static void went_judge(hits *h, const around *v, size_t n)
{
    for (size_t i = 0; i < h->nw; i++) {
        went_row *g = &h->w[i];
        const event *e = its_event(h, g->job, g->src, g->mine);
        const around *at = e && e->encrypts ? NULL : around_at(v, n, g->job, g->mine);
        if (!e && g->pair == PAIR_NONE) e = whole_event(h, g->job, g->src);
        if (e && g->job >= e->lo && !(at && at->ev >= 0 && g->pair)) g->ev = e->ev;
        else if (at && at->ev >= 0 && g->pair) g->ev = at->ev;
        /* Its place was taken in an earlier scan than the one that found it gone. */
        if (g->ev < 0 && g->pair == PAIR_NAME)
            for (size_t k = n; k-- > 0;) if (v[k].job <= g->job && v[k].mine == g->mine) {
                if (v[k].ev >= 0 && g->ms - v[k].ms <= BURST_WINDOW_MS) g->ev = v[k].ev;
                break;
            }
    }
}

/* Changes that encrypted, one after the other and by the same hand as far as it went on
 * (goes_on), are one: the later says what the earlier was, whatever the person took that for. Not one
 * that was answered in another copy of the database, into the one that waits here: it
 * is said on its own. */
static void events_join(hits *h)
{
    for (int i = 0; i < h->ne; i++) {
        event *was = &h->e[i], *next = NULL;
        for (int j = 0; j < h->ne && was->encrypts; j++) {
            event *e = &h->e[j];
            if (!e->encrypts || e->mine != was->mine || e->lo <= was->hi || !goes_on(h, was->hi, was->hi_ms, was->asked && was->ev, e->lo, e->lo_ms) || (!e->ev && was->brought && was->asked)) continue;
            if (!next || e->lo < next->lo) next = e;
        }
        if (!next) continue;
        for (size_t k = 0; k < h->n; k++) if (h->v[k].ev == was->ev) h->v[k].ev = next->ev;
        for (size_t k = 0; k < h->nw; k++) if (h->w[k].ev == was->ev) h->w[k].ev = next->ev;
        for (int k = 0; k < h->na; k++) if (h->a[k].ev == was->ev) h->a[k].ev = next->ev;
        next->lo = was->lo;
        next->lo_ms = was->lo_ms;
        next->asked |= was->asked;
        if (was->answered > next->answered) next->answered = was->answered;
        next->brought |= was->brought;
        memmove(was, was + 1, (size_t)(h->ne - i - 1) * sizeof(*was));
        h->ne--;
        i = -1; /* from the start: what was joined reaches further */
    }
}

/* The files that turned and are of no change: FEW_MIN or more that one hand did, as far
 * as it went on (goes_on), are an event of a few. */
static int few_find(hits *h, around *v, size_t n)
{
    int next = 1;
    for (int i = 0; i < h->ne; i++) if (h->e[i].ev >= next) next = h->e[i].ev + 1;
    for (int mine = 0; mine < 2; mine++)
        for (size_t i = 0, k; i < n; i = k) {
            int64_t files = 0, most = 0; /* most: in a week */
            size_t last = i;
            for (k = i; k < n; k++) {
                if (v[k].mine != mine) continue;
                if (files && !goes_on(h, v[last].job, v[last].ms, answered_at(h, v[last].job) != 0, v[k].job, v[k].ms)) break;
                if (!files) i = k;
                files += v[k].files;
                last = k;
            }
            if (files < FEW_MIN) continue;
            for (size_t a = i; a <= last; a++) {
                int64_t week = 0;
                for (size_t b = a; b <= last && v[b].ms - v[a].ms <= BURST_WINDOW_MS; b++) if (v[b].mine == mine) week += v[b].files;
                if (v[a].mine == mine && week > most) most = week;
            }
            event *p = realloc(h->e, ((size_t)h->ne + 1) * sizeof(*p));
            if (!p) return -1;
            h->e = p;
            event *e = &h->e[h->ne++];
            memset(e, 0, sizeof(*e));
            e->ev = next++;
            e->encrypts = 1;
            e->few = mine || most < BURST_MIN_FILES;
            e->mine = mine;
            e->first = e->core = e->lo = v[i].job;
            e->last = v[last].job + 1;
            e->hi = v[last].job;
            e->ms = e->core_ms = e->lo_ms = v[i].ms;
            e->hi_ms = v[last].ms;
            for (size_t j = i; j <= last; j++) if (v[j].mine == mine) v[j].ev = e->ev;
            /* Found by a scan that somebody was asked about, and answered: a small part of what they said was theirs. */
            for (size_t j = i; j <= last; j++) {
                const int64_t at = v[j].mine == mine ? answered_at(h, v[j].job) : 0;
                if (at > e->answered) e->answered = at;
            }
            if (e->answered) {
                e->asked = 1;
                e->few = 0;
            }
        }
    /* Two changes that the same scan found: the one that was the person's is dated a second before, as a restore is told
     * by the date which to undo. */
    for (int i = 0; i < h->ne; i++)
        for (int k = 0; k < h->ne && h->e[i].yours; k++)
            if (h->e[k].encrypts && h->e[k].lo == h->e[i].lo) {
                h->e[i].lo_ms -= 1000;
                break;
            }
    for (size_t i = 0; i < h->n; i++) {
        hit_row *r = &h->v[i];
        int as = r->how && r->how != CHANGE_ALL ? 0 : turned_as(r);
        const around *at = as != TURN_NOISE && (as != TURN_NOISY || r->how) && as != TURN_NAMED ? NULL : around_at(v, n, r->job, r->mine);
        if (r->how == CHANGE_ALL ? !at || at->ev < 0 : r->how || again(r, row_before(h, i)) || !at || at->ev < 0) continue;
        r->how = as == TURN_NOISY ? CHANGE_UNSURE : CHANGE_HIT;
        r->ev = at->ev;
        event *e = as == TURN_NOISE ? event_no(h, at->ev) : NULL;
        if (e) leaves(e, r);
    }
    /* What else those scans found, of which it cannot be told. */
    for (size_t i = 0; i < h->n; i++) {
        hit_row *r = &h->v[i];
        if (r->maybe && !r->how) {
            const around *of = around_at(v, n, r->job, 0);
            if (of && of->ev >= 0) {
                r->how = CHANGE_KEPT;
                r->ev = of->ev;
            }
        }
        const int as = r->how || r->first ? 0 : turned_as(r);
        const around *at = r->how || r->first ? NULL : around_at(v, n, r->job, 0);
        if (!as && at && at->ev >= 0 && (r->looks || r->size)) { /* it can be read, and was found with them */
            r->how = CHANGE_KEPT;
            r->ev = at->ev;
        }
        if (as != TURN_UNTOLD && as != TURN_OTHER && as != TURN_NOISY) continue;
        const event *e = at && at->ev >= 0 ? event_no(h, at->ev) : NULL;
        for (int k = 0; k < h->ne && !e; k++) if (!h->e[k].asked && !h->e[k].mine && judged_in(r, &h->e[k], 0) && (as == TURN_UNTOLD || near_to(r, &h->e[k]))) e = &h->e[k];
        if (!e || e->asked || !(r->how = judged_in(r, e, at && at->ev >= 0))) continue;
        if (as != TURN_UNTOLD && !(at && at->ev >= 0)) r->how = CHANGE_KEPT;
        r->ev = e->ev;
    }
    for (size_t i = 0; i < h->nw; i++) {
        const event *of = h->w[i].ev >= 0 ? event_no(h, h->w[i].ev) : NULL;
        const around *at = (of && of->encrypts) || !h->w[i].pair ? NULL : around_at(v, n, h->w[i].job, h->w[i].mine);
        if (at && at->ev >= 0) h->w[i].ev = at->ev;
    }
    return 0;
}

/* The ending that an attack gave what row r holds, or NULL. */
static const char *mark_of(const hit_row *r)
{
    if (!r->first || r->mine || !(r->pair == PAIR_NAME ? turned_as(r) == TURN_NOISE && *ending_of(r->name) : r->pair == PAIR_SCAN && r->mark)) return NULL;
    return r->mark ? r->mark : ending_of(r->name);
}

typedef struct { const char *end; int ev; } known_mark;

static int by_end(const void *a, const void *b)
{
    const known_mark *x = a, *y = b;
    const int d = end_cmp(x->end, y->end);
    return d ? d : x->ev - y->ev;
}

/* The ending that each change gave its files. One or two that got that of a change known by now, whenever that
 * was, are of it. */
static int marks_claim(hits *h)
{
    known_mark *v = NULL;
    size_t n = 0, cap = 0;
    for (size_t i = 0; i < h->n; i++) {
        const char *end = h->v[i].how == CHANGE_HIT && h->v[i].ev >= 0 ? mark_of(&h->v[i]) : NULL;
        if (!end) continue;
        if (more_room((void **)&v, n, &cap, sizeof(*v)) != 0) {
            free(v);
            return -1;
        }
        v[n++] = (known_mark){end, h->v[i].ev};
        event *e = event_no(h, h->v[i].ev);
        if (e && !e->mark) e->mark = end;
    }
    if (n) qsort(v, n, sizeof(*v), by_end);
    for (size_t i = 0; i < h->n && n; i++) {
        hit_row *r = &h->v[i];
        const char *end = (r->how && r->how != CHANGE_KEPT) ? NULL : mark_of(r);
        if (!end) continue;
        known_mark key = {end, 0};
        size_t lo = 0, hi = n;
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (end_cmp(v[mid].end, key.end) < 0) lo = mid + 1;
            else hi = mid;
        }
        if (lo == n || end_cmp(v[lo].end, end) != 0) continue;
        r->how = CHANGE_HIT;
        r->ev = v[lo].ev;
        event_reaches(event_no(h, r->ev), r->job, r->ms);
        if (r->mate && h->w[r->mate - 1].ev < 0) h->w[r->mate - 1].ev = r->ev;
        for (size_t k = 0; k < h->nw && r->pair == PAIR_SCAN; k++) {
            went_row *g = &h->w[k];
            if (g->ev < 0 && g->pair == PAIR_SCAN && g->job == r->job && g->src == r->src && g->dir == r->dir) g->ev = r->ev;
        }
    }
    free(v);
    return 0;
}

static int hits_write(bd_catalog *cat, const hits *h)
{
    sqlite3_stmt *v = NULL, *w = NULL, *e = NULL, *c = NULL;
    int ok = sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.change_ver(id, node_id, job, ev, how, told, anew, turned) VALUES(?,?,?,?,?,?,?,?)", -1, &v, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.change_went(node_id, job, ev, paired) VALUES(?,?,?,?)", -1, &w, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.change_still(node_id, job, ev) VALUES(?,?,?)", -1, &c, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "INSERT INTO temp.change_ev(ev, core, core_end, first, last, core_ms, first_ms, encrypts, few, asked, brought, own, mine, answered, yours, scan, mark) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,lower(?))", -1, &e, NULL) == SQLITE_OK;
    for (size_t i = 0; ok && i < h->n; i++) {
        const hit_row *r = &h->v[i];
        if (!r->how || r->ev < 0) continue;
        const int as = turned_as(r);
        const int64_t x[] = {r->ver, r->node, r->job, r->ev, r->how, r->first && (r->pair == PAIR_NAME ? !r->mine : r->pair == PAIR_SCAN) && r->how == CHANGE_HIT,
                             r->back && r->first && r->pair, as == TURN_NOISE || as == TURN_NAMED};
        for (int k = 0; k < 8; k++) sqlite3_bind_int64(v, k + 1, x[k]);
        ok = sqlite3_step(v) == SQLITE_DONE;
        sqlite3_reset(v);
    }
    for (size_t i = 0; ok && i < h->nw; i++) {
        if (h->w[i].ev < 0) continue;
        if (h->w[i].still) { /* it did not go: named where the change is undone */
            if (!h->w[i].pair) continue;
            sqlite3_bind_int64(c, 1, h->w[i].node);
            sqlite3_bind_int64(c, 2, h->w[i].job);
            sqlite3_bind_int(c, 3, h->w[i].ev);
            ok = sqlite3_step(c) == SQLITE_DONE;
            sqlite3_reset(c);
            continue;
        }
        sqlite3_bind_int64(w, 1, h->w[i].node);
        sqlite3_bind_int64(w, 2, h->w[i].job);
        sqlite3_bind_int(w, 3, h->w[i].ev);
        sqlite3_bind_int(w, 4, h->w[i].pair != PAIR_NONE);
        ok = sqlite3_step(w) == SQLITE_DONE;
        sqlite3_reset(w);
    }
    for (int i = 0; ok && i < h->ne; i++) {
        const event *p = &h->e[i];
        int64_t scan = 0;
        for (int k = 0; k < h->na; k++) if (h->a[k].ev == p->ev && h->a[k].scan > scan) scan = h->a[k].scan;
        const int64_t x[] = {p->ev, p->core, p->last, p->lo, p->hi, p->core_ms, p->lo_ms, p->encrypts, p->few, p->asked, p->brought, p->first, p->mine, p->answered, p->yours, scan ? scan : p->first};
        for (int k = 0; k < 16; k++) sqlite3_bind_int64(e, k + 1, x[k]);
        sqlite3_bind_text(e, 17, p->mark, -1, SQLITE_STATIC); /* NULL: none */
        ok = sqlite3_step(e) == SQLITE_DONE;
        sqlite3_reset(e);
    }
    sqlite3_finalize(v);
    sqlite3_finalize(w);
    sqlite3_finalize(e);
    sqlite3_finalize(c);
    return ok ? 0 : -1;
}

/* A change that did not encrypt, and began small: all that the scans before it
 * found that past_earlier takes. */
static int earlier_write(bd_catalog *cat, const event *e)
{
    past_span s = {e->first, e->last, e->ms, 0, 0};
    bd_mass_past p;
    sqlite3_stmt *note;
    char sql[1200];
    memset(&p, 0, sizeof(p));
    if (e->ev == 0) { /* by the files that changed since a backup, as a restore of the changed files alone does */
        if (bd_change_bursts(cat) != 0 || past_ask(cat, "SELECT COUNT(*) FROM versions v WHERE v.first_job IN (SELECT first FROM temp.change_own WHERE src=-1) AND ?1=?1 AND ?2=?2 AND ?3=?3", 0, 0, 0, &p.files_earlier, NULL) != 0) return -1;
        if (!p.files_earlier) return 0;
    } else {
        if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.change_own(first, last, src) VALUES(?1, ?1+1, -1)", -1, &note, NULL) != SQLITE_OK) return -1;
        int rc = past_earlier(cat, &s, &p, note);
        sqlite3_finalize(note);
        if (rc || !p.files_earlier) return rc;
    }
    snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO temp.change_ver(id, node_id, job, ev, how) SELECT v.id, v.node_id, v.first_job, %d, CASE WHEN " BD_SQL_NOT_FIRST("v") " THEN " BD_STR(CHANGE_UNSURE) " ELSE " BD_STR(CHANGE_ALL) " END FROM versions v JOIN nodes n ON n.id=v.node_id"
                               " WHERE n.is_dir=0 AND v.first_job IN (SELECT first FROM temp.change_own WHERE src=-1) AND (" BD_SQL_NOT_FIRST("v") " OR v.looks IN " LOOKS_NOT_TOLD ");"
                               " INSERT OR IGNORE INTO temp.change_went(node_id, job, ev) SELECT p.node_id, p.to_job, %d FROM past p JOIN nodes g ON g.id=p.node_id"
                               " WHERE p.to_job IN (SELECT first FROM temp.change_own WHERE src=-1) AND p.state&" BD_STR(BD_PAST_DELETED) "=0 AND g.is_dir=0 AND g.left_out=0"
                               " AND COALESCE((SELECT x.state&" BD_STR(BD_PAST_DELETED) " FROM past x WHERE x.node_id=p.node_id AND x.from_job=p.to_job), g.deleted<>0)<>0;"
                               " UPDATE temp.change_ev SET (first, first_ms)=(SELECT j.id, j.started_ms FROM jobs j WHERE j.id=(SELECT MIN(first) FROM temp.change_own WHERE src=-1)), files_earlier=%lld WHERE ev=%d;"
                               " DELETE FROM temp.change_own WHERE src=-1", e->ev, e->ev, (long long)p.files_earlier, e->ev);
    return bd_exec(cat, sql);
}

/* With what no alarm says, for which all versions are gone through. */
static int changes_fill(bd_catalog *cat)
{
    hits h;
    around *v = NULL;
    size_t n = 0;
    int64_t back = INT64_MAX;
    memset(&h, 0, sizeof(h));
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS change_went(node_id INTEGER NOT NULL, job INTEGER NOT NULL, ev INTEGER NOT NULL, paired INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(node_id, job)) WITHOUT ROWID;"
                     " CREATE TEMP TABLE IF NOT EXISTS change_ev(ev INTEGER PRIMARY KEY, own INTEGER, core INTEGER, core_end INTEGER, first INTEGER, last INTEGER, core_ms INTEGER, first_ms INTEGER, encrypts INTEGER, few INTEGER,"
                     "  asked INTEGER, brought INTEGER, mine INTEGER, answered INTEGER, yours INTEGER, scan INTEGER, files_earlier INTEGER NOT NULL DEFAULT 0, mark TEXT);"
                     " CREATE TEMP TABLE IF NOT EXISTS change_pick(ev INTEGER PRIMARY KEY, from_job INTEGER NOT NULL);"
                     " CREATE TEMP TABLE IF NOT EXISTS change_own(first INTEGER, last INTEGER, src INTEGER, PRIMARY KEY(first, last, src)) WITHOUT ROWID;"
                     " CREATE TEMP TABLE IF NOT EXISTS change_still(node_id INTEGER NOT NULL, job INTEGER NOT NULL, ev INTEGER NOT NULL, PRIMARY KEY(node_id, job)) WITHOUT ROWID;"
                     " DELETE FROM temp.change_still; DELETE FROM temp.change_ver; DELETE FROM temp.change_went; DELETE FROM temp.change_ev; DELETE FROM temp.change_own") != 0 ||
        events_find(cat, &h) != 0) {
        hits_free(&h);
        return -1;
    }
    int rc = 0;
    for (int i = 0; i < h.na && !rc; i++) {
        char sql[200];
        snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO temp.change_own(first, last, src) VALUES(%lld,%lld,%lld)", (long long)h.a[i].first, (long long)h.a[i].last, (long long)h.a[i].src);
        rc = bd_exec(cat, sql);
    }
    for (int i = 0; i < h.ne && !rc; i++) {
        int64_t j = 0;
        rc = past_ask(cat, "SELECT MIN(j.id) FROM jobs j WHERE j.id<=?1 AND (j.started_ms>=?2 OR j.started_ms>?3)", h.e[i].first, h.e[i].ms - AROUND_MS, bd_now_ms(), &j, NULL);
        if (j && j < back) back = j;
    }
    if (!rc) {
        rc = rows_find(cat, &h, 0, back);
        int came = 0;
        for (size_t i = 0; i < h.n && !came; i++) came = h.v[i].first;
        if (!rc && (came || h.ne)) rc = went_find(cat, &h, 0);
        if (!rc) rc = pairs_find(cat, &h);
        if (!rc) rc = scans_find(cat, &h);
        if (!rc) rc = sums_find(&h);
        if (!rc) rc = rows_with(cat, &h, back);
        if (!rc) rc = larges_find(cat, &h);
        if (!rc) {
            qsort(h.e, (size_t)h.ne, sizeof(*h.e), by_first);
            rc = events_judge(&h);
        }
        if (!rc) rc = around_find(&h, 0, &v, &n);
        if (!rc) {
            around_give(&h, h.e, h.ne, v, n);
            rows_judge(&h, v, n);
            went_judge(&h, v, n);
            events_join(&h);
        }
        if (!rc) {
            free(v);
            v = NULL;
            rc = around_find(&h, 1, &v, &n);
            if (!rc) rc = few_find(&h, v, n);
            if (!rc) rc = again_settle(&h);
            if (!rc) rc = marks_claim(&h);
        }
    }
    int began = !rc && bd_exec(cat, "SAVEPOINT change_fill") == 0;
    if (!rc) rc = hits_write(cat, &h);
    for (int i = 0; i < h.ne && !rc; i++) if (!h.e[i].encrypts) rc = earlier_write(cat, &h.e[i]);
    if (began) bd_exec(cat, "RELEASE change_fill");
    int any = h.ne > 0;
    free(v);
    hits_free(&h);
    return rc ? -1 : any;
}

int bd_change_jobs(bd_catalog *cat)
{
    bd_db_lock(cat);
    if (cat->change_jobs_at != cat->changes + 1) {
        int64_t own = bd_own_begin(cat);
        cat->change_jobs = changes_fill(cat);
        bd_own_end(cat, own);
        cat->change_jobs_at = cat->change_jobs < 0 ? 0 : cat->changes + 1;
    }
    int r = cat->change_jobs;
    bd_db_unlock(cat);
    return r;
}

bd_status bd_restore_went_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t before_ms, bd_restore_went *out)
{
    bd_then t;
    int64_t from = 0, near = 0;
    memset(out, 0, sizeof(*out));
    if (before_ms <= 0) return BD_OK;
    bd_status s = bd_then_get(cat, before_ms, 0, &t);
    if (s != BD_OK || !t.job) return s;
    if (past_ask(cat, "SELECT EXISTS(SELECT 1 FROM alarms a WHERE (?1=0 OR a.source_id IS NULL OR a.source_id=?1)"
                      " AND " BD_SQL_JOB_MS("a.first_job") " BETWEEN ?2 AND ?3)", source_id, before_ms - BURST_WINDOW_MS, before_ms + BURST_WINDOW_MS, &near, NULL) != 0 ||
        (near && week_before(cat, t.job + 1, before_ms, &from) != 0))
        return bd_fail_db(cat, "look for files gone before the date");
    if (!near || from > t.job) return BD_OK;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    for (size_t len = strlen(prefix); len > 0 && prefix[len - 1] == '/'; len--) prefix[len - 1] = '\0';
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH " WENT_CTE ","
                           " still AS MATERIALIZED (SELECT l.job AS job, l.from_job AS from_job FROM lost l JOIN nodes n ON n.id=l.id WHERE " STATE_AFTER("n", "(?2-1)")
                           "  AND l.job=(SELECT MAX(m.job) FROM lost m WHERE m.id=l.id) AND (?3=0 OR n.source_id=?3)"
                           "  AND (?4='' OR n.rel_path=?4 OR substr(n.rel_path,1,length(?4)+1)=?4||'/')"
                           "  AND EXISTS(SELECT 1 FROM copies c WHERE c.version_id=l.vid AND c.state='ok')),"
                           " first AS (SELECT MIN(job) AS job FROM still)"
                           " SELECT COUNT(*), COALESCE(SUM(st.from_job<f.job),0), " BD_SQL_JOB_MS("f.job") " FROM still st JOIN first f", -1, &q, NULL) != SQLITE_OK) {
        free(prefix);
        return bd_fail_db(cat, "look for files gone before the date");
    }
    sqlite3_bind_int64(q, 1, from);
    sqlite3_bind_int64(q, 2, t.job + 1);
    sqlite3_bind_int64(q, 3, source_id);
    sqlite3_bind_text(q, 4, prefix, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q);
    if (rc == SQLITE_ROW && sqlite3_column_int64(q, 0)) {
        out->files = sqlite3_column_int64(q, 0);
        out->files_back = sqlite3_column_int64(q, 1);
        out->before_ms = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    free(prefix);
    return rc == SQLITE_ROW ? BD_OK : bd_fail_db(cat, "look for files gone before the date");
}

/* SQL: contents that can be read from end to end: no encryption left them. */
#define CAN_BE_READ(v) "(COALESCE(" v ".looks,0) IN (" BD_STR(LOOKS_TEXT) "," BD_STR(LOOKS_WHOLE) "))"

/* ---- A change that is over ------------------------------------------------------ */

#define ITS_ROOT "(?2=0 OR n.source_id=?2)"
#define IS_HIT "ch.how=" BD_STR(CHANGE_HIT)

/* What is left of the change that waits, for the alarm over root src (0: every one) from job
 * first on, by the scan scan_job. sure: files as it left them for certain: they turned, or were found with it, or hit
 * once, and look encrypted; or others are in their place. Of one that encrypted nothing, those that cannot be read from
 * end to end. rest: found with it, and nothing shows what they are: of one that encrypted, files that went, and those of a
 * type of which a part could be encrypted unseen; of another, each file that changed or went. hits: how many files it had hit. What this scan is
 * the first to find is judged by itself after this (bd_mass_change_hold_scan), unless it looks encrypted. */
typedef struct { int64_t sure, rest, hits; int encrypts; } left_of_it;
static int left_find(bd_catalog *cat, int64_t src, int64_t first, int64_t scan_job, left_of_it *l)
{
    static const char *const FILL[] = { /* temp.change_left: the files, each with whether it is sure */
        "INSERT INTO temp.change_left SELECT id, hit OR (noise AND (held OR was_hit)) OR (NOT encrypts AND NOT readable) AS sure FROM ("
        "SELECT n.id AS id, COALESCE(" IS_HIT ",0) AS hit, e.encrypts AS encrypts, " BD_SQL_HELD("cv", "n") " AND CASE WHEN e.encrypts THEN cv.first_job<=e.scan ELSE cv.first_job<?1 END AS held, " CAN_BE_READ("cv") " AS readable,"
        "  (cv.looks IS NULL OR cv.looks IN " LOOKS_NOT_TOLD " OR cv.looks=" BD_STR(LOOKS_WEAK) ") AS noise, e.encrypts AND EXISTS(SELECT 1 FROM temp.change_ver wh WHERE wh.node_id=n.id AND wh.ev=0 AND wh.how=" BD_STR(CHANGE_HIT) ") AS was_hit"
        " FROM (SELECT id FROM versions WHERE first_job>=?3 UNION SELECT id FROM temp.change_ver WHERE ev=0) c CROSS JOIN versions cv ON cv.id=c.id"
        " JOIN nodes n ON n.id=cv.node_id AND n.current_version_id=cv.id JOIN temp.change_ev e ON e.ev=0 LEFT JOIN temp.change_ver ch ON ch.id=cv.id AND ch.ev=0"
        " WHERE n.is_dir=0 AND n.deleted=0 AND " ITS_ROOT " AND " BD_SQL_NOT_FIRST("cv") ")"
        " WHERE hit OR (noise AND was_hit) OR (held AND NOT (encrypts AND readable))",
        /* Gone, was good, and a drive has it. */
        "INSERT INTO temp.change_left SELECT n.id, w.paired FROM temp.change_went w CROSS JOIN temp.change_ev e ON e.ev=0 JOIN nodes n ON n.id=w.node_id"
        " WHERE w.ev=0 AND (w.paired OR w.job<=e.scan) AND ?1=?1 AND ?3=?3 AND n.is_dir=0 AND n.deleted<>0 AND n.left_out=0 AND " ITS_ROOT " AND w.job=" BD_SQL_WENT_AT("n")
        "  AND NOT EXISTS(SELECT 1 FROM temp.change_ver ch WHERE ch.id=n.current_version_id AND ch.ev=0 AND " IS_HIT ")"
        "  AND EXISTS(SELECT 1 FROM versions gv WHERE gv.node_id=n.id AND " BD_SQL_RESTORABLE_OWN("gv.id") ")",
    };
    int64_t encrypts = 0;
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS change_left(id INTEGER PRIMARY KEY, sure INTEGER NOT NULL); DELETE FROM temp.change_left") != 0) return -1;
    for (int i = 0; i < 2; i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, FILL[i], -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(q, 1, scan_job);
        sqlite3_bind_int64(q, 2, src);
        sqlite3_bind_int64(q, 3, first);
        int rc = sqlite3_step(q);
        sqlite3_finalize(q);
        if (rc != SQLITE_DONE) return -1;
    }
    if (past_ask(cat, "SELECT COALESCE(SUM(sure),0), COALESCE(SUM(NOT sure),0) FROM temp.change_left WHERE ?1=?1 AND ?2=?2 AND ?3=?3", 0, 0, 0, &l->sure, &l->rest) != 0 ||
        past_ask(cat, "SELECT COALESCE(SUM(hit),0)>0, COUNT(*) FROM (SELECT cv.node_id AS id, MAX(cv.how=" BD_STR(CHANGE_HIT) ") AS hit FROM temp.change_ver cv WHERE cv.ev=0 GROUP BY 1 UNION ALL"
                      "  SELECT node_id, 0 FROM temp.change_went WHERE ev=0 AND node_id NOT IN (SELECT node_id FROM temp.change_ver WHERE ev=0)) h JOIN nodes n ON n.id=h.id WHERE " ITS_ROOT " AND ?1=?1 AND ?3=?3",
                 0, src, 0, &encrypts, &l->hits) != 0)
        return -1;
    l->encrypts = encrypts != 0;
    return 0;
}

/* Over: nothing is left for certain, and of the rest one or two, or of a change that encrypted nothing one in ten:
 * those are as likely what the person did in the days when they took the others back. */
static int is_over(const left_of_it *l) { return !l->sure && (l->rest < FEW_MIN || (!l->encrypts && l->rest * 10 <= l->hits)); }

/* Those of the rest, by name: who changed or deleted them nothing shows. */
static int rest_name(bd_catalog *cat, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.name||'/'||n.rel_path, n.deleted FROM temp.change_left l JOIN nodes n ON n.id=l.id JOIN sources s ON s.id=n.source_id ORDER BY 1", -1, &q, NULL) != SQLITE_OK) return -1;
    while (bd_row(cat, q))
        bd_logf(log, log_ctx, sqlite3_column_int(q, 1) ? "%s: went from its folder in the days of the change of many files, which is undone, and is not back; if that was not you, the drives hold it (deleted lists it)"
                                                       : "%s: was changed in the days of the change of many files, which is undone, and is not back as it was; if that was not you, the drives hold it as before (versions lists it)",
                (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return 0;
}

/* What the scan `scan_job` found of changes of many files that somebody was undoing.
 *  - Files that came with one that encrypted, look so, and held nothing before, are gone from
 *    their folders: junk that was cleared away. It is taken as seen (deleted_ack 2), so it counts
 *    toward no warning and comes with no restore but one of the deleted files (stats->files_junk).
 *  - Nothing is left of an alarm (is_over): it ends (stats->change_over). Nobody said that the change was
 *    theirs (answered_ms stays NULL). One that encrypted stays on record, as drives may have some of it; of
 *    another there is nothing to tell any more, as its files are told by its scans alone.
 * 0, or -1. In the caller's transaction. */
static int gone_unseen(void *ctx, const bd_facts *t, const bd_held *h)
{
    (void)ctx;
    (void)t;
    return h->f.deleted && !h->f.left_out && !h->f.deleted_ack;
}

int bd_change_clear(bd_catalog *cat, int64_t scan_job, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    int64_t waits = 0, may = 0, from = 0;
    sqlite3_stmt *q;
    char sql[400];
    /* Also those that a scan found gone which was stopped, or cut off, before it came to this. */
    bd_facts *t = bd_facts_get(cat);
    char *kinds = t ? bd_kinds_json(t, gone_unseen, NULL) : NULL;
    bd_facts_done(cat, t);
    int rc = !kinds || bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS change_junk(id INTEGER PRIMARY KEY); DELETE FROM temp.change_junk") != 0 ||
             sqlite3_prepare_v2(cat->db, "INSERT INTO temp.change_junk SELECT n.id FROM json_each(?1) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value JOIN versions cv ON cv.id=n.current_version_id"
                                         " WHERE n.is_dir=0 AND NOT " CAN_BE_READ("cv"), -1, &q, NULL) != SQLITE_OK ? -1 : 0;
    if (!rc) {
        sqlite3_bind_text(q, 1, kinds, -1, SQLITE_STATIC);
        rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
        sqlite3_finalize(q);
    }
    free(kinds);
    if (rc || past_ask(cat, "SELECT COALESCE((SELECT MIN(first_job) FROM alarms WHERE accepted_job IS NULL),0), (SELECT COUNT(*) FROM temp.change_junk) WHERE ?1=?1 AND ?2=?2 AND ?3=?3", 0, 0, 0, &waits, &may) != 0) return -1;
    if (!waits && !may) return 0;
    bd_db_lock(cat);
    rc = bd_change_jobs(cat) < 0 ? -1 : 0;
    /* First what is to go by the tables as they are. */
    if (!rc) rc = bd_exec(cat, "DELETE FROM temp.change_junk WHERE NOT EXISTS(SELECT 1 FROM nodes n JOIN temp.change_ver ch ON ch.id=n.current_version_id JOIN temp.change_ev e ON e.ev=ch.ev"
                               " WHERE n.id=change_junk.id AND e.encrypts AND NOT e.mine AND NOT e.yours AND ch.how IN (" BD_STR(CHANGE_HIT) "," BD_STR(CHANGE_UNSURE) "))"
                               " OR EXISTS(SELECT 1 FROM versions ov WHERE ov.node_id=change_junk.id AND ov.id NOT IN (SELECT id FROM temp.change_ver WHERE how<>" BD_STR(CHANGE_KEPT) "))") != 0;
    if (!rc) rc = past_ask(cat, "SELECT COUNT(*), (SELECT COUNT(*) FROM temp.change_junk) FROM temp.change_junk WHERE id IN (SELECT node_id FROM temp.scan_gone WHERE NOT before) AND ?1=?1 AND ?2=?2 AND ?3=?3", 0, 0, 0, &stats->files_junk, &may);
    struct { int64_t id, src, first; left_of_it left; } al[32];
    int n = 0;
    if (!rc && waits) {
        rc = sqlite3_prepare_v2(cat->db, "SELECT id, COALESCE(source_id,0), first_job FROM alarms WHERE accepted_job IS NULL "
                                         /* Not one over a root that nobody looks into now. */
                                         " AND NOT EXISTS(SELECT 1 FROM sources s WHERE s.active=0 AND (s.id=alarms.source_id OR (alarms.source_id IS NULL AND EXISTS(SELECT 1 FROM root_scans r"
                                         "  WHERE r.source_id=s.id AND r.job_id>=alarms.first_job))))", -1, &q, NULL) != SQLITE_OK;
        while (!rc && n < 32 && sqlite3_step(q) == SQLITE_ROW) {
            al[n].id = sqlite3_column_int64(q, 0);
            al[n].src = sqlite3_column_int64(q, 1);
            al[n++].first = sqlite3_column_int64(q, 2);
        }
        if (!rc) sqlite3_finalize(q);
        for (int i = 0; i < n && !rc; i++) {
            rc = left_find(cat, al[i].src, al[i].first, scan_job, &al[i].left);
            if (!rc && is_over(&al[i].left) && al[i].left.rest) rc = rest_name(cat, log, log_ctx);
        }
    }
    bd_db_unlock(cat);
    if (rc) return -1;
    if (may && bd_exec(cat, "UPDATE nodes SET deleted_ack=2 WHERE id IN (SELECT id FROM temp.change_junk); DELETE FROM temp.scan_gone WHERE node_id IN (SELECT id FROM temp.change_junk)") != 0) return -1;
    for (int i = 0; i < n; i++) {
        if (!is_over(&al[i].left)) continue;
        stats->change_over = 1;
        stats->change_rest += al[i].left.rest;
        if (!from || al[i].first < from) from = al[i].first;
        if (al[i].left.encrypts) snprintf(sql, sizeof(sql), "UPDATE alarms SET accepted_job=%lld, deletions=0 WHERE id=%lld", (long long)scan_job, (long long)al[i].id);
        else snprintf(sql, sizeof(sql), "DELETE FROM alarms WHERE id=%lld", (long long)al[i].id);
        if (bd_exec(cat, sql) != 0) return -1;
    }
    return stats->change_over && bd_alarms_changed(cat, from) != 0 ? -1 : 0;
}

/* ---- What to say of them ------------------------------------------------------- */

#define IN_SCOPE "(?1=0 OR n.source_id=?1) AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/')"
/* SQL: the file n, there now, looks encrypted, and what it held before did not. */
#define TURNED_NOW                                                                                          \
    "(NOT n.deleted AND cv.looks IN (" BD_STR(LOOKS_NOISE) "," BD_STR(LOOKS_MARK) "," BD_STR(LOOKS_PART) ") AND EXISTS(SELECT 1 FROM versions pv"  \
    " WHERE pv.node_id=n.id AND pv.version_no<cv.version_no AND pv.looks IN (" BD_STR(LOOKS_TEXT) "," BD_STR(LOOKS_KNOWN) "," BD_STR(LOOKS_WHOLE) ")"  \
    " AND (cv.looks=" BD_STR(LOOKS_NOISE) " OR cv.size>=pv.size)))"
/* SQL: node n, there before job ?3 and now, holds something else since that is of no change picked: the person's own
 * work where it is as a program leaves it. (A change that they said was theirs is spoken of on its own.) Of what
 * looks like noise, whatever it was before, nobody says whose it is. */
#define LIKE_NOISE "(cv.looks IN (" BD_STR(LOOKS_NOISE) "," BD_STR(LOOKS_MARK) "," BD_STR(LOOKS_PART) "," BD_STR(LOOKS_WEAK) "," BD_STR(LOOKS_MIXED) ") OR (cv.looks IS NULL AND cv.size>0))"
#define LATER                                                                                               \
    " FROM nodes n JOIN versions cv ON cv.id=n.current_version_id WHERE n.is_dir=0 AND n.left_out=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND " IN_SCOPE \
    " AND " BD_SQL_NOT_FIRST("cv") " AND cv.first_job>=?3 AND NOT " BD_SQL_ANEW("n")                          \
    " AND NOT EXISTS(SELECT 1 FROM temp.change_ver ch WHERE ch.id=cv.id AND (ch.how<>" BD_STR(CHANGE_ALL) " OR ch.ev IN (SELECT ev FROM temp.change_pick)))" \
    " AND EXISTS(SELECT 1 FROM versions fv WHERE fv.node_id=n.id AND fv.first_job<?3)"
#define OWN_SINCE LATER " AND NOT EXISTS(SELECT 1 FROM temp.change_ver yh JOIN temp.change_ev ye ON ye.ev=yh.ev WHERE yh.id=cv.id AND ye.yours) AND NOT " LIKE_NOISE
#define UNTOLD_SINCE LATER " AND " LIKE_NOISE
/* SQL: node n went since a change picked began, and that did not take it as far as can be told: it
 * is not in a restore that undoes that. Nothing shows who deleted a file, so it is never called the person's
 * doing: it is named (restore_net counts the same by what the restore takes). */
#define GONE_SINCE                                                                                          \
    " FROM nodes n WHERE n.is_dir=0 AND n.left_out=0 AND n.deleted AND " BD_SQL_ACTIVE("n") " AND " IN_SCOPE \
    " AND ?3=?3 AND NOT " BD_SQL_HIT_NOW("n") " AND " BD_SQL_GONE_SINCE("n", "temp.change_pick")

static char *scope_path(const char *rel)
{
    char *prefix = bd_strdup(rel ? rel : "");
    for (char *p = prefix; p && *p; p++) if (*p == '\\') *p = '/';
    for (size_t len = prefix ? strlen(prefix) : 0; len > 0 && prefix[len - 1] == '/'; len--) prefix[len - 1] = '\0';
    return prefix;
}

/* A query with source, prefix, a job and a change (?1 to ?4): one row. */
static int scope_ask(bd_catalog *cat, const char *sql, int64_t source_id, const char *prefix, int64_t job, int ev, int64_t *x, int n)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_bind_parameter_index(q, "?1")) sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_bind_parameter_index(q, "?2")) sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
    if (sqlite3_bind_parameter_index(q, "?3")) sqlite3_bind_int64(q, 3, job);
    if (sqlite3_bind_parameter_index(q, "?4")) sqlite3_bind_int(q, 4, ev);
    int rc = sqlite3_step(q) == SQLITE_ROW ? 0 : -1;
    for (int i = 0; i < n; i++) x[i] = rc ? 0 : sqlite3_column_int64(q, i);
    sqlite3_finalize(q);
    return rc;
}

/* SQL: node n is there, came with a change picked, and no version of it is older; and it is not
 * certain that something else than the person gave it its name. */
#define CAME_UNTOLD(n)                                                                                      \
    "(NOT " n ".deleted AND " BD_SQL_HOLDS_HIT(n) " AND " BD_SQL_BEFORE_CHANGE(n) " IS NULL"                    \
    " AND NOT EXISTS(SELECT 1 FROM temp.change_ver tv WHERE tv.node_id=" n ".id AND tv.told))"

/* temp.change_pick, of the changes as they were found (bd_change_pick). */
static int pick_since(bd_catalog *cat, int64_t since_ms)
{
    char sql[1200];
    int64_t from = 0;
    if (bd_exec(cat, "DELETE FROM temp.change_pick") != 0) return -1;
    snprintf(sql, sizeof(sql), "SELECT MIN(j.id) FROM jobs j WHERE j.started_ms>=%lld AND j.id>=(SELECT MIN(first) FROM temp.change_ev)", (long long)since_ms);
    if (scope_ask(cat, sql, 0, "", 0, 0, &from, 1) != 0) return -1;
    if (!from) return 0;
    /* Those that began then or later, or go on after it. Where the one asked about
     * encrypted, only others that did: many files edited later are the person's. So is
     * what the person encrypted after it (event.mine). One that goes on after it is undone
     * from its own beginning; or, where no change began then, from that date, which the
     * person chose. */
#define SINCE " FROM temp.change_ev o WHERE o.last>=%lld"
#define FIRST_OF " ORDER BY o.first<%lld, o.first, o.first_ms/1000<>%lld, o.mine LIMIT 1"
    const long long f = (long long)from, sec = (long long)(since_ms / 1000);
    /* Of two that began with the same scan, the one of that second. */
    snprintf(sql, sizeof(sql), "INSERT INTO temp.change_pick(ev, from_job) SELECT e.ev, CASE WHEN e.first<%lld AND NOT EXISTS(SELECT 1 FROM temp.change_ev b WHERE b.first=%lld) THEN %lld ELSE e.first END"
                               " FROM temp.change_ev e WHERE e.last>=%lld"
                               " AND (e.encrypts OR NOT (SELECT o.encrypts" SINCE FIRST_OF "))"
                               " AND NOT (e.mine AND EXISTS(SELECT 1 FROM (SELECT o.first AS first, o.mine AS mine" SINCE " AND o.encrypts" FIRST_OF ") t WHERE NOT t.mine AND t.first<=e.first))",
             f, f, f, f, f, f, sec, f, f, sec);
#undef SINCE
#undef FIRST_OF
    return bd_exec(cat, sql) == 0 ? 1 : -1;
}

/* SQL: what file nid held first is what change ev made: found otherwise again, it is no file that was there before it. */
#define MADE_BY(nid, ev)                                                                                     \
    "EXISTS(SELECT 1 FROM temp.change_ver mb JOIN versions mv ON mv.id=mb.id WHERE mb.node_id=" nid " AND mb.ev=" ev " AND mb.how=" BD_STR(CHANGE_HIT) " AND NOT " BD_SQL_NOT_FIRST("mv") ")"
/* SQL: the files that change ev changed or took from their folders, and has not made: those that it is spoken of by number. */
#define ITS_FILES(ev)                                                                                        \
    "(SELECT iv.node_id FROM temp.change_ver iv JOIN versions v ON v.id=iv.id WHERE iv.ev=" ev " AND iv.how<>" BD_STR(CHANGE_KEPT) " AND NOT iv.anew AND " BD_SQL_NOT_FIRST("v") " AND NOT " MADE_BY("iv.node_id", ev) \
    " UNION SELECT node_id FROM temp.change_went WHERE ev=" ev ")"
/* SQL: version v has no copy of its own to restore, but another file with the same contents has: a restore brings it
 * from that (temp.same_now). The files with copies are looked up once, and only where v is asked for. */
#define HELD_BY_A_TWIN(v) "(" v ".hash IN (SELECT tw.hash FROM versions tw WHERE " BD_SQL_RESTORABLE_OWN("tw.id") "))"
/* SQL: what the drives hold of node n as it was before the changes picked: 2 just that, 1 an older version alone,
 * -1 just that, but only drives marked lost, 0 nothing.
 * All that is said of what drives hold comes from this one, never from how many files there were. */
#define HELD_AS_BEFORE                                                                                      \
    "(CASE WHEN EXISTS(SELECT 1 FROM versions jv WHERE jv.id=" BD_SQL_JUST_BEFORE_CHANGE("n") " AND " BD_SQL_RESTORABLE_OWN("jv.id") ") THEN 2" \
    " WHEN EXISTS(SELECT 1 FROM versions jv WHERE jv.id=" BD_SQL_BEFORE_CHANGE("n") " AND " BD_SQL_RESTORABLE_OWN("jv.id") ") THEN 1" \
    " WHEN EXISTS(SELECT 1 FROM versions jv WHERE jv.id=" BD_SQL_JUST_BEFORE_CHANGE("n") " AND " HELD_BY_A_TWIN("jv") ") THEN 2" \
    " WHEN EXISTS(SELECT 1 FROM copies lc WHERE lc.version_id=" BD_SQL_JUST_BEFORE_CHANGE("n") " AND lc.state='ok') THEN -1 ELSE 0 END)"

/* p, of event ev: 1 there is something to say of it, 0 not, -1 it fails. What it
 * and the changes after it left is counted (bd_change_pick), as going back to before
 * it undoes those too. */
static int past_of(bd_catalog *cat, int64_t source_id, const char *prefix, int ev, bd_mass_past *p)
{
    int64_t e[13], x[13], held[5];
    char sql[8000];
    memset(p, 0, sizeof(*p));
    snprintf(sql, sizeof(sql), "SELECT first, first_ms, core, core_ms, encrypts, few, asked, brought, files_earlier, core_end, mine, answered, yours FROM temp.change_ev WHERE ev=%d", ev);
    if (scope_ask(cat, sql, 0, "", 0, 0, e, 13) != 0 || pick_since(cat, e[1]) < 0) return -1;
    p->before_ms = e[1];
    p->changed_ms = e[3];
    p->few = e[5] != 0;
    p->unasked = !e[6];
    p->by_scans = !e[4];
    p->brought = e[7] != 0;
    p->by_program = e[4] && e[10];
    p->answered_ms = e[11];
    p->yours = e[12] != 0;
    /* What scans before its own found is said apart, where somebody was asked. */
    int apart = e[2] > e[0] && (e[6] || !e[4]);
    snprintf(sql, sizeof(sql),
             "WITH c AS (SELECT nid, MAX(gone) AS gone, MIN(job) AS job, MAX(hit) AS hit FROM (SELECT cv.node_id AS nid, 0 AS gone, cv.job AS job, cv.how<>" BD_STR(CHANGE_UNSURE) " AS hit FROM temp.change_ver cv JOIN versions v ON v.id=cv.id"
             "   WHERE cv.ev=%d AND cv.how<>" BD_STR(CHANGE_KEPT) " AND " BD_SQL_NOT_FIRST("v") " AND NOT cv.anew AND NOT " MADE_BY("cv.node_id", "cv.ev") " UNION ALL SELECT node_id, 1, job, 1 FROM temp.change_went WHERE ev=%d) GROUP BY nid)"
             " SELECT COALESCE(SUM(c.job>=%lld),0), COALESCE(SUM(c.gone AND c.job>=%lld),0), COALESCE(SUM(c.job<%lld),0), COALESCE(SUM(NOT c.hit),0) FROM c JOIN nodes n ON n.id=c.nid WHERE " BD_SQL_ACTIVE("n"),
             ev, ev, (long long)(apart ? e[2] : 0), (long long)(apart ? e[2] : 0), (long long)(apart ? e[2] : 0));
    if (scope_ask(cat, sql, 0, "", 0, 0, x, 4) != 0) return -1;
    p->files = x[0];
    p->files_readable = x[3];
    p->files_deleted = x[1];
    snprintf(sql, sizeof(sql), "SELECT COALESCE(SUM(held=2),0), COALESCE(SUM(held=1),0), COALESCE(SUM(held=0),0), COALESCE(SUM(held=-1),0), (SELECT COUNT(*) FROM temp.change_ver tv JOIN nodes n ON n.current_version_id=tv.id WHERE tv.ev=%d AND tv.turned AND NOT n.deleted)"
                               " FROM (SELECT " HELD_AS_BEFORE " AS held FROM nodes n WHERE n.id IN " ITS_FILES("%d") " AND " BD_SQL_ACTIVE("n") " LIMIT -1)", ev, ev, ev, ev); /* LIMIT: each held worked out once (SQLite joins the two queries else) */
    if (scope_ask(cat, sql, 0, "", 0, 0, held, 5) != 0) return -1;
    p->files_held = held[0];
    p->files_held_older = held[1];
    p->files_never = held[2];
    p->files_lost = held[3];
    p->files_turned = held[4];
    if (apart) {
        p->earlier_ms = e[1];
        p->files_earlier = e[4] ? x[2] : e[8];
        if (!p->files_earlier) p->earlier_ms = 0;
    }
    if (scope_ask(cat, "SELECT COALESCE(SUM(back),0), COALESCE(SUM(back AND sure),0), COALESCE(SUM(came),0), COALESCE(SUM(unsure),0), COALESCE(SUM(back AND sure AND own AND job<?3),0), COALESCE(SUM(own AND (back OR came)),0), COALESCE(SUM(own AND back AND sure),0),"
                       " COALESCE(SUM(NOT deleted AND kept),0), COALESCE(SUM(own AND NOT deleted AND how=" BD_STR(CHANGE_HIT) "),0), COALESCE(SUM(back AND NOT own),0) FROM (SELECT"
                       " NOT kept AND (SELECT " BD_SQL_RESTORABLE_OWN("gv.id") " OR " HELD_BY_A_TWIN("gv") " FROM versions gv WHERE gv.id=" BD_SQL_BEFORE_CHANGE("n") ") IS TRUE AS back,"
                       " NOT kept AND NOT deleted AND first AS came, (NOT deleted AND kept) OR " BD_SQL_UNSURE_IN("n") " OR " CAME_UNTOLD("n") " AS unsure,"
                       " deleted=0 OR how IS NOT NULL OR EXISTS(SELECT 1 FROM temp.change_went cw WHERE cw.node_id=n.id AND cw.paired) AS sure,"
                       " COALESCE(job, (SELECT MIN(cw.job) FROM temp.change_went cw WHERE cw.node_id=n.id)) AS job, own, deleted, how, kept"
                       " FROM (SELECT n.id AS id, n.deleted AS deleted, n.current_version_id AS current_version_id, NOT " BD_SQL_NOT_FIRST("cv") " OR " BD_SQL_ANEW("n") " AS first, ch.how AS how, ch.job AS job, (COALESCE(ch.how,0)=" BD_STR(CHANGE_KEPT) " AND NOT n.deleted) AS kept,"
                       "   EXISTS(SELECT 1 FROM temp.change_ver oh WHERE oh.node_id=n.id AND oh.ev=?4) OR EXISTS(SELECT 1 FROM temp.change_went ow WHERE ow.node_id=n.id AND ow.ev=?4) AS own"
                       "  FROM " BD_CHANGE_FROM " JOIN versions cv ON cv.id=n.current_version_id LEFT JOIN temp.change_ver ch ON ch.id=cv.id WHERE n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND " IN_SCOPE
                       "  AND (" BD_SQL_HIT_NOW("n") " OR (ch.how=" BD_STR(CHANGE_KEPT) " AND NOT n.deleted))) n LIMIT -1)", source_id, prefix, e[9], ev, x, 10) != 0 ||
        scope_ask(cat, "SELECT COUNT(*)" OWN_SINCE, source_id, prefix, e[0], ev, x + 10, 1) != 0 ||
        scope_ask(cat, "SELECT COUNT(*)" GONE_SINCE, source_id, prefix, e[0], ev, x + 11, 1) != 0 ||
        scope_ask(cat, "SELECT COUNT(*)" UNTOLD_SINCE, source_id, prefix, e[0], ev, x + 12, 1) != 0)
        return -1;
    p->files_back = x[0];
    p->files_came = x[2];
    p->files_unsure = x[3] + x[12];
    p->files_its = x[6];
    p->files_kept = x[7] + x[12];
    p->files_back_others = x[9];
    p->files_later = x[10];
    p->files_gone = x[11];
    int64_t left = x[5]; /* of this change itself */
    if (!ev) return left > 0;
    if (source_id || *prefix) {
        bd_mass_past whole; /* what is nothing to speak of in all of it is not in a part */
        return !left ? 0 : x[8] ? 1 : past_of(cat, 0, "", ev, &whole);
    }
    /* Where it encrypted, what is left of it is told by the contents: three or more, or
     * fewer that certainly are of it (the others were put back, say), or that its own scans
     * found, where nobody was asked. Else a few are what is left of one that was undone. */
    if (e[4] && left >= FEW_MIN && !x[8]) {
        /* None that turned is left: then what was found with those, and can be read from end to end, is nothing to speak of. */
        int64_t plain = 0;
        if (scope_ask(cat, "SELECT COUNT(*) FROM temp.change_ver ch JOIN nodes n ON n.id=ch.node_id AND n.current_version_id=ch.id JOIN versions cv ON cv.id=ch.id WHERE EXISTS(SELECT 1 FROM temp.change_ver oh WHERE oh.node_id=n.id AND oh.ev=?4) AND ch.how=" BD_STR(CHANGE_UNSURE)
                           " AND n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND " CAN_BE_READ("cv") " AND " BD_SQL_NOT_FIRST("cv")
                           " AND (SELECT " BD_SQL_RESTORABLE_OWN("gv.id") " FROM versions gv WHERE gv.id=" BD_SQL_BEFORE_CHANGE("n") ") IS TRUE", 0, "", 0, ev, &plain, 1) != 0) return -1;
        left -= plain;
    }
    if (e[4]) return left >= FEW_MIN || x[8] > 0 || (!p->few && p->unasked && x[4] > 0);
    return left >= BURST_MIN_FILES || (left && p->files_back + p->files_later >= BURST_MIN_FILES);
}

/* few: 0 those of many files, 1 those of a few, -1 the one that waits. One statement at a
 * time looks at temp.change_pick: under the lock. */
static bd_status past_list(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int few, bd_mass_past *out, int cap, int *n)
{
    *n = 0;
    int any = bd_change_jobs(cat), bad = any < 0;
    if (any <= 0) return bad ? bd_fail_db(cat, "look for changes of many files that were backed up") : BD_OK;
    char *prefix = scope_path(rel_prefix);
    if (!prefix) return BD_ERR_NOMEM;
    int64_t own = bd_own_begin(cat);
    int evs[64], ne = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT ev FROM temp.change_ev WHERE CASE WHEN ?1<0 THEN ev=0 ELSE ev>0 AND few=?1 END ORDER BY last DESC, ev", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, few);
        while (ne < 64 && sqlite3_step(q) == SQLITE_ROW) evs[ne++] = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    } else bad = 1;
    for (int i = 0; i < ne && !bad && *n < cap; i++) {
        int r = past_of(cat, source_id, prefix, evs[i], &out[*n]);
        if (r < 0) bad = 1;
        else if (r) (*n)++;
    }
    bd_own_end(cat, own);
    free(prefix);
    return bad ? bd_fail_db(cat, "look for changes of many files that were backed up") : BD_OK;
}

bd_status bd_list_mass_past(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_mass_past *out, int cap, int *n)
{
    return past_list(cat, source_id, rel_prefix, 0, out, cap, n);
}

bd_status bd_mass_past_waits(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_mass_past *out, int *n)
{
    return past_list(cat, source_id, rel_prefix, -1, out, 1, n);
}

bd_status bd_few_turned(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_mass_past *out, int cap, int *n)
{
    return past_list(cat, source_id, rel_prefix, 1, out, cap, n);
}

bd_status bd_gone_with_change(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t since_ms, int64_t *files)
{
    *files = 0;
    int any = bd_change_jobs(cat);
    if (any <= 0) return any < 0 ? bd_fail_db(cat, "count the files gone with a change") : BD_OK;
    char *prefix = scope_path(rel_prefix);
    if (!prefix) return BD_ERR_NOMEM;
    int64_t own = bd_own_begin(cat);
    int bad = (since_ms > 0 ? bd_change_pick(cat, since_ms) < 0 : bd_exec(cat, "DELETE FROM temp.change_pick") != 0) ||
              scope_ask(cat, "SELECT COUNT(*) FROM nodes n WHERE n.id IN (SELECT node_id FROM temp.change_went) AND n.is_dir=0 AND n.deleted AND n.left_out=0 AND " BD_SQL_ACTIVE("n") " AND " IN_SCOPE
                             " AND EXISTS(SELECT 1 FROM temp.change_went cw JOIN temp.change_ev e ON e.ev=cw.ev WHERE cw.node_id=n.id AND cw.paired AND e.encrypts AND NOT e.mine AND NOT e.yours"
                             "  AND cw.job=" BD_SQL_WENT_AT("n") " AND cw.ev NOT IN (SELECT ev FROM temp.change_pick))"
                             " AND EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id AND " BD_SQL_RESTORABLE_OWN("v.id") ")", source_id, prefix, 0, 0, files, 1) != 0;
    bd_own_end(cat, own);
    free(prefix);
    return bad ? bd_fail_db(cat, "count the files gone with a change") : BD_OK;
}

bd_status bd_mass_past_mine(bd_catalog *cat)
{
    char sql[600];
    if (bd_change_jobs(cat) < 0) return bd_fail_db(cat, "remember that the change was yours");
    snprintf(sql, sizeof(sql), "INSERT INTO alarms(first_job, found_job, accepted_job, how, deletions) SELECT first, first, last+1, " BD_STR(BD_ALARM_HERE) ", 0 FROM temp.change_ev WHERE NOT asked;"
                               " UPDATE alarms SET how=" BD_STR(BD_ALARM_HERE) ", answered_ms=COALESCE(answered_ms,%lld) WHERE accepted_job IS NOT NULL AND (how<>" BD_STR(BD_ALARM_HERE) " OR answered_ms IS NULL)",
             (long long)bd_now_ms());
    return bd_exec(cat, sql) == 0 ? BD_OK : bd_fail_db(cat, "remember that the change was yours");
}

/* The one that waits, else the newest that encrypted and of which something is left, but
 * none that is likely the person's own (event.mine): that one is undone only by its
 * date. Else the newest that did not encrypt; but none that somebody said was theirs
 * (event.yours), for the same reason. From the first of those that gave their files the same ending
 * on: that is one hand, however long after. */
int64_t bd_change_since(bd_catalog *cat)
{
    int64_t ms = 0, ev = 0;
    sqlite3_stmt *q;
    if (bd_change_jobs(cat) < 0) return -1;
    if (scope_ask(cat, "SELECT COALESCE((SELECT first_ms FROM temp.change_ev WHERE ev=0),0)", 0, "", 0, 0, &ms, 1) != 0) return -1;
    int64_t own = bd_own_begin(cat);
    int bad = 0;
    /* One of which a drive has a file as before, else any; then those of the same ending. */
    for (int way = 0; way < 3 && !bad; way++) {
        const int same = way == 2;
        if (!same && ms) continue;
        if (sqlite3_prepare_v2(cat->db, !same ? "SELECT ev FROM temp.change_ev WHERE NOT (encrypts AND mine) AND NOT yours ORDER BY encrypts DESC, last DESC"
                                              : "SELECT ev FROM temp.change_ev WHERE ev>0 AND NOT yours AND first_ms<?1 AND mark=(SELECT mark FROM temp.change_ev WHERE ev=?2) ORDER BY first_ms", -1, &q, NULL) != SQLITE_OK) {
            bad = 1;
            break;
        }
        if (same) sqlite3_bind_int64(q, 1, ms);
        if (same) sqlite3_bind_int64(q, 2, ev);
        for (int found = 0; !bad && !found && sqlite3_step(q) == SQLITE_ROW;) {
            bd_mass_past p;
            const int64_t at = sqlite3_column_int64(q, 0);
            const int r = past_of(cat, 0, "", (int)at, &p);
            if (r < 0) bad = 1;
            if (r <= 0 || (!way && !p.files_back)) continue;
            ms = p.before_ms;
            ev = at;
            found = 1;
        }
        sqlite3_finalize(q);
    }
    bd_own_end(cat, own);
    return bad ? -1 : ms;
}

int bd_change_undoes(bd_catalog *cat, int64_t since_ms, int64_t before_ms)
{
    int64_t with = 0;
    if (since_ms <= 0) return 0;
    if (bd_change_jobs(cat) < 0) return -1;
    int64_t own = bd_own_begin(cat);
    int any = bd_change_pick(cat, since_ms);
    char sql[200];
    snprintf(sql, sizeof(sql), "SELECT EXISTS(SELECT 1 FROM temp.change_pick p JOIN temp.change_ev e ON e.ev=p.ev WHERE e.first_ms=%lld)", (long long)before_ms);
    if (any > 0 && scope_ask(cat, sql, 0, "", 0, 0, &with, 1) != 0) any = -1;
    bd_own_end(cat, own);
    return any < 0 ? -1 : with != 0;
}

int bd_change_pick(bd_catalog *cat, int64_t since_ms)
{
    int any = bd_change_jobs(cat);
    return any < 0 || bd_exec(cat, "DELETE FROM temp.change_pick") != 0 ? -1 : any ? pick_since(cat, since_ms) : 0;
}

/* Taken as nobody can tell whether the change left it so, and kept in its newest version. */
#define KEPT_NOW "(n.deleted=0 AND ch.how=" BD_STR(CHANGE_KEPT) " AND ch.ev IN (SELECT ev FROM temp.change_pick))"
bd_status bd_list_change_files(bd_catalog *cat, int64_t since_ms, int64_t source_id, const char *rel_prefix, bd_change_file kind, bd_changed_fn fn, void *ctx, int64_t *count)
{
    static const char what[] = "list the files of a change of many";
    static const char cols[] = "SELECT n.id, s.name, n.rel_path, COALESCE(gv.version_no,0), cv.version_no, COALESCE(gv.size,0), cv.size, COALESCE(" BD_SQL_JOB_MS("COALESCE(ch.job, n.since)") ",0),"
                               " n.deleted<>0, COALESCE(gv.id,0)";
    static const char joins[] = " JOIN sources s ON s.id=n.source_id JOIN versions cv ON cv.id=n.current_version_id LEFT JOIN temp.change_ver ch ON ch.id=cv.id"
                                " LEFT JOIN versions gv ON gv.id=" BD_SQL_BEFORE_CHANGE("n") " WHERE n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND " IN_SCOPE;
    int64_t from = 0, reads = cat->reads_failed;
    if (count) *count = 0;
    if (since_ms <= 0 && (since_ms = bd_change_since(cat)) <= 0) return since_ms ? bd_fail_db(cat, what) : BD_OK;
    char *prefix = scope_path(rel_prefix), *sql = NULL;
    if (!prefix) return BD_ERR_NOMEM;
    bd_then t;
    bd_status s = bd_then_get(cat, since_ms, 0, &t);
    if (s == BD_OK) from = t.job + 1;
    if (s == BD_OK && bd_change_jobs(cat) < 0) s = bd_fail_db(cat, what);
    int64_t own = bd_own_begin(cat);
    int any = s == BD_OK ? bd_change_pick(cat, since_ms) : 0;
    /* Of the one that waits, also what the person changed before it, which waits too. */
    int64_t waits = 0;
    const int since = kind == BD_CHANGE_OWN || kind == BD_CHANGE_GONE || kind == BD_CHANGE_KEPT || kind == BD_CHANGE_UNSURE || kind == BD_CHANGE_UNTOLD;
    if (any > 0 && since && scope_ask(cat, "SELECT COALESCE((SELECT e.own FROM temp.change_ev e JOIN temp.change_pick p ON p.ev=e.ev WHERE e.ev=0),0)", 0, "", 0, 0, &waits, 1) != 0) any = -1;
    if (waits && waits < from) from = waits;
    if (any < 0) s = bd_fail_db(cat, what);
    sqlite3_stmt *q = NULL;
    if (s == BD_OK && any) {
#define ITS_EV "(SELECT e.ev FROM temp.change_pick p JOIN temp.change_ev e ON e.ev=p.ev ORDER BY e.first_ms<>?5, NOT e.encrypts, e.first, e.mine LIMIT 1)"
#define ITS " AND (EXISTS(SELECT 1 FROM temp.change_ver ih WHERE ih.node_id=n.id AND ih.how<>" BD_STR(CHANGE_KEPT) " AND ih.ev=" ITS_EV ")" \
            " OR EXISTS(SELECT 1 FROM temp.change_went iw WHERE iw.node_id=n.id AND iw.ev=" ITS_EV "))"
#define OF_CHANGE(which) "SELECT n.id FROM " BD_CHANGE_FROM " LEFT JOIN temp.change_ver ch ON ch.id=n.current_version_id WHERE " which
#define TAKEN "(" BD_SQL_HIT_NOW("n") " AND " BD_SQL_UNSURE_IN("n") ")"
#define HIT "" BD_SQL_HIT_NOW("n") " AND (n.deleted OR COALESCE(ch.how,0)<>" BD_STR(CHANGE_KEPT) ") AND NOT " BD_SQL_UNSURE_IN("n") " AND " BD_SQL_BEFORE_CHANGE("n") " IS NOT NULL"
        static const char *const OF[] = {
            [BD_CHANGE_HIT] = OF_CHANGE(HIT),
            [BD_CHANGE_ITS] = OF_CHANGE(HIT) ITS,
            [BD_CHANGE_CAME] = OF_CHANGE("NOT n.deleted AND " BD_SQL_HIT_NOW("n") " AND " BD_SQL_BEFORE_CHANGE("n") " IS NULL") ITS,
            [BD_CHANGE_TAKEN] = OF_CHANGE(TAKEN " AND " BD_SQL_BEFORE_CHANGE("n") " IS NOT NULL"),
            [BD_CHANGE_KEPT] = OF_CHANGE(KEPT_NOW) " UNION SELECT n.id" UNTOLD_SINCE,
            [BD_CHANGE_UNSURE] = OF_CHANGE("(" KEPT_NOW " OR " TAKEN " OR " CAME_UNTOLD("n") ")") " UNION SELECT n.id" UNTOLD_SINCE,
            [BD_CHANGE_UNTOLD] = "SELECT n.id" UNTOLD_SINCE,
            [BD_CHANGE_OWN] = "SELECT n.id" OWN_SINCE,
            [BD_CHANGE_GONE] = "SELECT n.id" GONE_SINCE,
            [BD_CHANGE_TURNED] = OF_CHANGE("NOT n.deleted AND ch.turned AND ch.ev=" ITS_EV),
            [BD_CHANGE_NEVER] = "SELECT n.id FROM nodes n WHERE n.id IN " ITS_FILES(ITS_EV) " AND " HELD_AS_BEFORE "<2",
        };
#undef ITS_EV
#undef ITS
#undef OF_CHANGE
#undef TAKEN
#undef HIT
        const char *mark = kind == BD_CHANGE_KEPT || kind == BD_CHANGE_UNSURE || kind == BD_CHANGE_UNTOLD ? TURNED_NOW : kind == BD_CHANGE_NEVER ? HELD_AS_BEFORE : "0";
        sql = bd_sprintf("%s, %s AS mark FROM nodes n%s AND n.id IN (%s) ORDER BY mark DESC, 2, 3", cols, mark, joins, OF[kind]);
        if (!sql || sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) s = bd_fail_db(cat, what);
    }
    if (s == BD_OK && any) {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
        if (since) sqlite3_bind_int64(q, 3, from);
        if (strstr(sql, "?5")) sqlite3_bind_int64(q, 5, since_ms);
        int stop = !fn;
        while (bd_row(cat, q)) {
            if (count) (*count)++;
            if (stop) continue;
            bd_changed_info c;
            memset(&c, 0, sizeof(c));
            c.node_id = sqlite3_column_int64(q, 0);
            c.source_name = (const char *)sqlite3_column_text(q, 1);
            c.rel_path = (const char *)sqlite3_column_text(q, 2);
            c.version_on_drive = sqlite3_column_int64(q, 3);
            c.version_now = sqlite3_column_int64(q, 4);
            c.size_on_drive = sqlite3_column_int64(q, 5);
            c.size_now = sqlite3_column_int64(q, 6);
            c.changed_ms = sqlite3_column_int64(q, 7);
            c.deleted = sqlite3_column_int(q, 8);
            c.version_id_on_drive = sqlite3_column_int64(q, 9);
            c.turned = kind != BD_CHANGE_NEVER && sqlite3_column_int(q, 10);
            c.held = kind == BD_CHANGE_NEVER ? sqlite3_column_int(q, 10) : 0;
            stop = fn(ctx, &c);
        }
        s = bd_rows_ok(cat, reads, BD_OK);
    }
    sqlite3_finalize(q);
    bd_own_end(cat, own);
    free(sql);
    free(prefix);
    return s;
}
