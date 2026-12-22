/* A restore of the files as they were at a date (bd_restore_opts.before_ms).
 *
 * The catalog keeps each version's first scan and the order in which a
 * file's versions were last current (versions.current_seq), not when each
 * was current (the owner did not want a full history: answer 122). For a
 * file whose contents never went back to earlier ones the version of a date
 * follows from the first scans. For the others it is worked out from the
 * order and from when copies were written (a backup copies the version
 * current then), and where that does not settle it the file is given as it
 * most likely was and named (critique 0.26.0, 2). The same goes for a file
 * deleted and made again since, and for its name.
 *
 * temp.restore_then gets a row only for the files that need one. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    int64_t id, first_ms;
    int seq; /* the last switch to it: 1 the file's first version */
    int old; /* from before current_seq was kept */
    int lo, hi; /* the switch at which it was first current: at least, at most */
} then_version;

typedef struct {
    int64_t ms;
    int v; /* which version was current */
} then_seen;

static int seen_cmp(const void *a, const void *b)
{
    int64_t x = ((const then_seen *)a)->ms, y = ((const then_seen *)b)->ms;
    return x < y ? -1 : x > y;
}

/* Which of v[0..k-1] (by number, so by first scan) was current at t, with
 * the copies written (seen) and the root's last scan (scan_ms), at which it
 * was the one it is now. When that leaves two, the one it is now if the
 * file was last modified (mtime_ms) before t. *sure 0 when that is not known. */
static int then_pick(then_version *v, int k, const then_seen *copies, int nc, int64_t scan_ms, int64_t mtime_ms, int64_t t,
                     int *sure)
{
    int i = 0, S = 0, last = 0;
    while (i + 1 < k && v[i + 1].first_ms < t) i++;
    *sure = 1;
    if (i == 0 && (k == 1 || v[1].first_ms >= t)) return 0; /* no other contents yet */
    for (int j = 0; j < k; j++)
        if (v[j].seq > S) {
            S = v[j].seq;
            last = j;
        }
    /* The switches that are no version's last one. */
    char *spare = calloc((size_t)S + 2, 1);
    then_seen *ev = calloc((size_t)nc + 3, sizeof(*ev));
    if (!spare || !ev) {
        free(spare);
        free(ev);
        *sure = 0;
        return i;
    }
    for (int q = 1; q <= S; q++) spare[q] = 1;
    for (int j = 0; j < k; j++) spare[v[j].seq] = 0;
    int bad = 0;
    for (int j = 0; j < k && !bad; j++) {
        int q = j ? v[j - 1].lo + 1 : 1;
        while (q < v[j].seq && !spare[q]) q++;
        v[j].lo = q;
        bad = q > v[j].seq || (!j && q != 1);
    }
    for (int j = k - 1; j >= 0 && !bad; j--) {
        int q = j < k - 1 && v[j + 1].hi - 1 < v[j].seq ? v[j + 1].hi - 1 : v[j].seq;
        while (q > 0 && !spare[q] && q != v[j].seq) q--;
        v[j].hi = q;
        bad = q < v[j].lo;
    }
    /* Went back to earlier contents after this version came? */
    int back = 0;
    for (int j = 0; j < i; j++) back |= v[j].seq > v[i].lo;
    int end = i + 1 < k; /* the next version's first scan ends this one's time */
    int spares = bad ? S : (end ? v[i + 1].hi : S + 1) - v[i].lo - 1;
    if (!bad && !v[i].old && (!back || spares <= 0)) {
        free(spare);
        free(ev);
        return i;
    }
    /* What was current when, from this version's first scan on. */
    int n = 0;
    ev[n].ms = v[i].first_ms;
    ev[n++].v = i;
    for (int c = 0; c < nc; c++)
        if (copies[c].v <= i && copies[c].ms >= v[i].first_ms && (!end || copies[c].ms < v[i + 1].first_ms)) ev[n++] = copies[c];
    if (!end && scan_ms > v[i].first_ms) {
        ev[n].ms = scan_ms;
        ev[n++].v = last;
    }
    if (!end) {
        ev[n].ms = INT64_MAX;
        ev[n++].v = last;
    }
    qsort(ev + 1, (size_t)(n - 1), sizeof(*ev), seen_cmp);
    int at = 0;
    while (at + 1 < n && ev[at + 1].ms < t) at++;
    for (int e = 1; e < n; e++) spares -= ev[e].v != ev[e - 1].v;
    if (at + 1 == n) *sure = spares < 1; /* then the next version came */
    else *sure = ev[at].v == ev[at + 1].v && spares < 2;
    if (bad || v[i].old) *sure = 0;
    int pick = ev[at].v;
    if (!*sure && at + 1 < n && ev[at + 1].v == last && mtime_ms > ev[at].ms && mtime_ms < t) pick = last;
    free(spare);
    free(ev);
    return pick;
}

static int then_note(sqlite3_stmt *ins, int64_t node, int64_t version, const char *path, int absent, int unsure)
{
    sqlite3_reset(ins);
    sqlite3_bind_int64(ins, 1, node);
    if (version) sqlite3_bind_int64(ins, 2, version);
    else sqlite3_bind_null(ins, 2);
    if (path) sqlite3_bind_text(ins, 3, path, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(ins, 3);
    sqlite3_bind_int(ins, 4, absent);
    sqlite3_bind_int(ins, 5, unsure);
    return sqlite3_step(ins) == SQLITE_DONE ? 0 : -1;
}

static int then_file(sqlite3_stmt *cq, sqlite3_stmt *ins, int64_t node, then_version *v, int k, int64_t scan_ms,
                     int64_t mtime_ms, int64_t t)
{
    if (!k || v[0].first_ms >= t) return 0;
    /* Those from before the order was kept come first, by number. */
    int nold = 0, rc = 0;
    for (int j = 0; j < k; j++) nold += v[j].old;
    for (int j = 0, o = 0; j < k; j++) v[j].seq = v[j].old ? ++o : v[j].seq + nold;
    then_seen *seen = NULL;
    int n = 0, cap = 0;
    sqlite3_reset(cq);
    sqlite3_bind_int64(cq, 1, node);
    int st;
    while ((st = sqlite3_step(cq)) == SQLITE_ROW) {
        int64_t id = sqlite3_column_int64(cq, 0);
        int j = 0;
        while (j < k && v[j].id != id) j++;
        if (j == k) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            then_seen *g = realloc(seen, (size_t)cap * sizeof(*g));
            if (!g) { rc = -1; break; }
            seen = g;
        }
        seen[n].ms = sqlite3_column_int64(cq, 1);
        seen[n++].v = j;
    }
    if (st != SQLITE_DONE) rc = -1;
    int sure = 1;
    if (!rc) {
        int pick = then_pick(v, k, seen, n, scan_ms, mtime_ms, t, &sure);
        rc = then_note(ins, node, v[pick].id, NULL, 0, sure ? 0 : BD_THEN_CONTENTS);
    }
    free(seen);
    return rc;
}

/* The versions of the files whose contents once went back, or whose order
 * is not all known. */
static int then_versions(bd_catalog *cat, int64_t t, sqlite3_stmt *ins)
{
    sqlite3_stmt *q = NULL, *cq = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.node_id, v.id, v.first_seen_ms, v.current_seq, COALESCE(s.last_scan_ms,0),"
                           " n.mtime_ns/1000000 FROM versions v"
                           " JOIN nodes n ON n.id=v.node_id JOIN sources s ON s.id=n.source_id WHERE v.node_id IN (SELECT node_id"
                           " FROM versions GROUP BY node_id HAVING COUNT(*)>1 AND MIN(first_seen_ms)<?1"
                           " AND (MAX(current_seq)<>COUNT(*) OR COUNT(current_seq)<COUNT(*))) ORDER BY v.node_id, v.version_no",
                           -1, &q, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(cat->db, "SELECT c.version_id, c.written_ms FROM versions v JOIN copies c ON c.version_id=v.id"
                                    " WHERE v.node_id=?1", -1, &cq, NULL) == SQLITE_OK) {
        then_version *v = NULL;
        int k = 0, cap = 0, step;
        int64_t node = 0, scan_ms = 0, mtime_ms = 0;
        rc = 0;
        sqlite3_bind_int64(q, 1, t);
        while (!rc && (step = sqlite3_step(q)) == SQLITE_ROW) {
            int64_t id = sqlite3_column_int64(q, 0);
            if (id != node) {
                rc = then_file(cq, ins, node, v, k, scan_ms, mtime_ms, t);
                node = id;
                scan_ms = sqlite3_column_int64(q, 4);
                mtime_ms = sqlite3_column_int64(q, 5);
                k = 0;
            }
            if (k == cap) {
                cap = cap ? cap * 2 : 16;
                then_version *g = realloc(v, (size_t)cap * sizeof(*g));
                if (!g) { rc = -1; break; }
                v = g;
            }
            memset(&v[k], 0, sizeof(*v));
            v[k].id = sqlite3_column_int64(q, 1);
            v[k].first_ms = sqlite3_column_int64(q, 2);
            v[k].old = sqlite3_column_type(q, 3) == SQLITE_NULL;
            v[k].seq = sqlite3_column_int(q, 3);
            k++;
        }
        if (!rc) rc = step == SQLITE_DONE ? then_file(cq, ins, node, v, k, scan_ms, mtime_ms, t) : -1;
        free(v);
    }
    sqlite3_finalize(q);
    sqlite3_finalize(cq);
    return rc;
}

int bd_restore_then_fill(bd_catalog *cat, int64_t before_ms)
{
    if (bd_exec(cat, "DELETE FROM temp.restore_then") != 0) return -1;
    if (before_ms <= 0) return 0;
    sqlite3_stmt *ins = NULL, *q = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT INTO temp.restore_then(node_id, version_id, path, absent, unsure) VALUES(?1,?2,?3,?4,?5)"
                           " ON CONFLICT(node_id) DO UPDATE SET version_id=COALESCE(excluded.version_id,version_id),"
                           " path=COALESCE(excluded.path,path), absent=absent|excluded.absent, unsure=unsure|excluded.unsure",
                           -1, &ins, NULL) == SQLITE_OK)
        rc = then_versions(cat, before_ms, ins);
    /* Deleted and there again: gone from its folder between two scans that
     * are known when it happened once; more than once (or left out by a
     * skip rule in between), only from the first to the last. */
    if (!rc) {
        rc = -1;
        if (sqlite3_prepare_v2(cat->db, "SELECT id, gap_n FROM nodes WHERE gap_n>0 AND gap_from_ms<?1 AND gap_to_ms>=?1", -1, &q,
                               NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, before_ms);
            int step;
            rc = 0;
            while (!rc && (step = sqlite3_step(q)) == SQLITE_ROW) {
                int once = sqlite3_column_int(q, 1) == 1;
                rc = then_note(ins, sqlite3_column_int64(q, 0), 0, NULL, once, once ? 0 : BD_THEN_THERE);
            }
            if (!rc && step != SQLITE_DONE) rc = -1;
        }
        sqlite3_finalize(q);
        q = NULL;
    }
    /* The name it had: the one it was moved away from first after the date,
     * when it had that name by then (node_names.came_ms; NULL: from the
     * start). Else a name in between that was dropped as it came back to
     * it: most likely the one it has now. A name kept by an older BRODALF
     * (-1) does not say when it came to it: a copy made under another name
     * before then tells that there was one. */
    if (!rc) {
        rc = -1;
        if (sqlite3_prepare_v2(cat->db,
                               "SELECT n.id, nn.path, s.name||'/'||n.rel_path, CASE WHEN nn.came_ms IS NULL THEN 1"
                               " WHEN nn.came_ms>=0 THEN nn.came_ms<?1"
                               " ELSE NOT EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id"
                               "  JOIN media m ON m.id=c.media_id WHERE v.node_id=n.id AND m.hide_names=0 AND c.written_ms<nn.moved_ms"
                               "  AND c.path_on_media=s.name||'/'||n.rel_path||CASE WHEN c.encrypted<>0 THEN '" BD_SEALED_SUFFIX
                               "' ELSE '' END) END"
                               " FROM (SELECT node_id, MIN(moved_ms) AS ms FROM node_names WHERE moved_ms>=?1 GROUP BY node_id) f"
                               " JOIN node_names nn ON nn.node_id=f.node_id AND nn.moved_ms=f.ms"
                               " JOIN nodes n ON n.id=nn.node_id JOIN sources s ON s.id=n.source_id",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, before_ms);
            int step;
            rc = 0;
            while (!rc && (step = sqlite3_step(q)) == SQLITE_ROW) {
                int known = sqlite3_column_int(q, 3);
                rc = then_note(ins, sqlite3_column_int64(q, 0), 0, (const char *)sqlite3_column_text(q, known ? 1 : 2), 0,
                               known ? 0 : BD_THEN_NAME);
            }
            if (!rc && step != SQLITE_DONE) rc = -1;
        }
        sqlite3_finalize(q);
    }
    sqlite3_finalize(ins);
    return rc;
}
