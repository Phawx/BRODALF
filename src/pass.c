/* One pass over the files of the database, each with all its copies, and
 * what follows from them: which drives hold it, what a restore gives. The
 * views that need this for every file (the tree, the roots, the files at
 * risk, the full copies) read the database once here, in the order of the
 * paths, instead of asking about each file in a dozen subqueries; the
 * answers are those of the SQL macros of the same names in internal.h.
 *
 * What a pass found is kept while nothing in the database changes
 * (bd_memo_key), so a view that needs it again does not read it again. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* ---- while nothing changes -------------------------------------------- */

int64_t bd_memo_key(bd_catalog *cat)
{
    if (!cat->db) return -1;
    /* A rollback takes back what was read: it counts as a change. */
    return (int64_t)sqlite3_total_changes64(cat->db) - cat->memo_own + cat->memo_rolled;
}

void bd_db_lock(bd_catalog *cat)
{
    sqlite3_mutex *mx = sqlite3_db_mutex(cat->db);
    if (mx) sqlite3_mutex_enter(mx);
}

void bd_db_unlock(bd_catalog *cat)
{
    sqlite3_mutex *mx = sqlite3_db_mutex(cat->db);
    if (mx) sqlite3_mutex_leave(mx);
}

int64_t bd_own_begin(bd_catalog *cat)
{
    bd_db_lock(cat);
    return (int64_t)sqlite3_total_changes64(cat->db);
}

void bd_own_end(bd_catalog *cat, int64_t began)
{
    cat->memo_own += (int64_t)sqlite3_total_changes64(cat->db) - began;
    bd_db_unlock(cat);
}

/* What is kept: the folder sums of a root (sums), or bytes under a name. */
typedef struct memo_item {
    struct memo_item *next;
    const char *name; /* a literal */
    int64_t id, id2;
    bd_sums *sums;
    size_t n;
    int64_t bytes[]; /* so aligned for all that is kept */
} memo_item;

struct bd_memo {
    int64_t key;
    memo_item *items;
};

static void memo_clear(struct bd_memo *m)
{
    while (m->items) {
        memo_item *r = m->items;
        m->items = r->next;
        bd_sums_free(r->sums);
        free(r);
    }
}

void bd_memo_free(bd_catalog *cat)
{
    if (!cat->memo) return;
    memo_clear(cat->memo);
    free(cat->memo);
    cat->memo = NULL;
}

static memo_item *memo_find(bd_catalog *cat, const char *name, int64_t id, int64_t id2)
{
    int64_t key = bd_memo_key(cat);
    if (key < 0 || !cat->memo || cat->memo->key != key) return NULL;
    for (memo_item *r = cat->memo->items; r; r = r->next)
        if (r->id == id && r->id2 == id2 && strcmp(r->name, name) == 0) return r;
    return NULL;
}

/* Room for one more, when what it holds was made while nothing changed. */
static memo_item *memo_add(bd_catalog *cat, const char *name, int64_t id, int64_t id2, int64_t key, size_t n)
{
    if (key < 0 || key != bd_memo_key(cat)) return NULL;
    if (!cat->memo && !(cat->memo = calloc(1, sizeof(*cat->memo)))) return NULL;
    if (cat->memo->key != key) memo_clear(cat->memo);
    cat->memo->key = key;
    memo_item *r = calloc(1, sizeof(*r) + n);
    if (!r) return NULL;
    r->name = name;
    r->id = id;
    r->id2 = id2;
    r->n = n;
    r->next = cat->memo->items;
    cat->memo->items = r;
    return r;
}

const void *bd_memo_get(bd_catalog *cat, const char *name, int64_t id, int64_t id2, size_t *n)
{
    memo_item *r = memo_find(cat, name, id, id2);
    if (!r) return NULL;
    *n = r->n;
    return r->bytes;
}

void bd_memo_put(bd_catalog *cat, const char *name, int64_t id, int64_t id2, int64_t key, const void *p, size_t n)
{
    memo_item *r = memo_add(cat, name, id, id2, key, n);
    if (r && n) memcpy(r->bytes, p, n);
}

/* ---- the drives --------------------------------------------------------- */

static int cmp_id(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

static int cmp_by_id(const void *a, const void *b)
{
    int64_t x = ((const bd_pass_drive *)a)->by_id, y = ((const bd_pass_drive *)b)->by_id;
    return x < y ? -1 : x > y;
}

struct bd_pass {
    bd_catalog *cat;
    bd_pass_drive *drives; /* sorted by name */
    int n_drives;
    int64_t *same_now, *same_disk; /* same_disk: pairs of media_id, source_id */
    size_t n_same_now, n_same_disk;
    bd_pass_copy *copies;
    int cap;
};

static int drive_index(const bd_pass *w, int64_t media_id);
int bd_pass_drive_index(const bd_pass *w, int64_t media_id) { return drive_index(w, media_id); }

int bd_pass_drives(const bd_pass *w) { return w->n_drives; }
const bd_pass_drive *bd_pass_drive_at(const bd_pass *w, int i) { return &w->drives[i]; }

static int drive_index(const bd_pass *w, int64_t media_id)
{
    int lo = 0, hi = w->n_drives;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (w->drives[mid].by_id < media_id) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= w->n_drives || w->drives[lo].by_id != media_id) return -1;
    return w->drives[lo].slot;
}

/* The numbers a query gives, in groups of one or two, sorted by the first. */
static int load_ids(bd_catalog *cat, const char *sql, int cols, int64_t **out, size_t *n)
{
    sqlite3_stmt *q;
    size_t cap = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    while (bd_row(cat, q)) {
        if (*n == cap) {
            size_t c = cap ? cap * 2 : 64;
            int64_t *p = realloc(*out, c * (size_t)cols * sizeof(*p));
            if (!p) { sqlite3_finalize(q); return -1; }
            *out = p;
            cap = c;
        }
        for (int i = 0; i < cols; i++) (*out)[*n * (size_t)cols + (size_t)i] = sqlite3_column_int64(q, i);
        (*n)++;
    }
    return sqlite3_finalize(q) == SQLITE_OK ? 0 : -1;
}

void bd_pass_close(bd_pass *w)
{
    if (!w) return;
    for (int i = 0; i < w->n_drives; i++) {
        free(w->drives[i].label);
        free(w->drives[i].location);
        free(w->drives[i].lost_why);
    }
    free(w->drives);
    free(w->same_now);
    free(w->same_disk);
    free(w->copies);
    free(w);
}

bd_pass *bd_pass_open(bd_catalog *cat)
{
    bd_pass *w = calloc(1, sizeof(*w));
    sqlite3_stmt *q;
    if (!w) return NULL;
    w->cat = cat;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.label, m.secondary, EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id),"
                           " drive_gone(m.standing), COALESCE(m.disk_id,-m.id),"
                           " drive_uncounted(m.standing), m.retired_ms IS NOT NULL,"
                           " MAX(COALESCE(m.through_job,0)," BD_SQL_ACCEPTED_JOB "),"
                           " CASE WHEN " BD_SQL_TEST_FAILED("m.id") " THEN 1 WHEN " BD_SQL_TEST_WAITS("m.id") " THEN 2 ELSE 0 END,"
                           " trim(COALESCE(m.location,'')), COALESCE(drive_lost_why(m.standing),''), " BD_SQL_READ_RANK("m.id")
                           " FROM media m ORDER BY m.label COLLATE NOCASE, m.id",
                           -1, &q, NULL) != SQLITE_OK) {
        free(w);
        return NULL;
    }
    int64_t *disks = NULL;
    int cap = 0, ok = 1;
    while (ok && bd_row(cat, q)) {
        if (w->n_drives == cap) {
            int c = cap ? cap * 2 : 16;
            bd_pass_drive *p = realloc(w->drives, (size_t)c * sizeof(*p));
            int64_t *d = p ? realloc(disks, (size_t)c * sizeof(*d)) : NULL;
            if (p) w->drives = p;
            if (d) disks = d;
            if (!p || !d) { ok = 0; break; }
            cap = c;
        }
        bd_pass_drive *d = &w->drives[w->n_drives];
        memset(d, 0, sizeof(*d));
        d->id = d->by_id = sqlite3_column_int64(q, 0);
        d->slot = w->n_drives;
        d->label = bd_strdup((const char *)sqlite3_column_text(q, 1));
        d->other = sqlite3_column_int(q, 2) == BD_OTHER_DISK;
        d->secondary = sqlite3_column_int(q, 2) == 1;
        d->connected = sqlite3_column_int(q, 3);
        d->off = !bd_drive_counts(cat, d->id);
        d->gone = sqlite3_column_int(q, 4);
        d->uncounted = d->other && !d->gone ? 9 : sqlite3_column_int(q, 6);
        d->retired = sqlite3_column_int(q, 7);
        d->through_job = sqlite3_column_int64(q, 8);
        d->test = sqlite3_column_int(q, 9);
        d->location = bd_strdup((const char *)sqlite3_column_text(q, 10));
        d->lost_why = bd_strdup((const char *)sqlite3_column_text(q, 11));
        d->rank = sqlite3_column_int(q, 12);
        disks[w->n_drives] = sqlite3_column_int64(q, 5);
        for (d->disk = 0; disks[d->disk] != disks[w->n_drives];) d->disk++;
        if (!d->label || !d->location || !d->lost_why) ok = 0;
        w->n_drives++;
    }
    if (sqlite3_finalize(q) != SQLITE_OK) ok = 0;
    free(disks);
    if (ok && w->n_drives) {
        /* by_id and slot: the drives by ID, each saying where it is. */
        bd_pass_drive *t = malloc((size_t)w->n_drives * sizeof(*t));
        if (!t) ok = 0;
        else {
            memcpy(t, w->drives, (size_t)w->n_drives * sizeof(*t));
            qsort(t, (size_t)w->n_drives, sizeof(*t), cmp_by_id);
            for (int i = 0; i < w->n_drives; i++) {
                w->drives[i].by_id = t[i].by_id;
                w->drives[i].slot = t[i].slot;
            }
            free(t);
        }
    }
    if (!ok || load_ids(cat, "SELECT version_id FROM temp.same_now ORDER BY version_id", 1, &w->same_now, &w->n_same_now) != 0 ||
        load_ids(cat, "SELECT media_id, source_id FROM temp.same_disk ORDER BY media_id, source_id", 2, &w->same_disk, &w->n_same_disk) != 0) {
        bd_pass_close(w);
        return NULL;
    }
    return w;
}

/* ---- one file ----------------------------------------------------------- */

static int add_copy(bd_pass *w, bd_pass_file *f, const bd_pass_copy *c)
{
    if (f->n_copies == w->cap) {
        int cap = w->cap ? w->cap * 2 : 16;
        bd_pass_copy *p = realloc(w->copies, (size_t)cap * sizeof(*p));
        if (!p) return -1;
        w->copies = p;
        w->cap = cap;
    }
    w->copies[f->n_copies++] = *c;
    return 0;
}

int bd_pass_same_disk(const bd_pass *w, int64_t media_id, int64_t source_id)
{
    for (size_t i = 0; i < w->n_same_disk; i++)
        if (w->same_disk[2 * i] == media_id && w->same_disk[2 * i + 1] == source_id) return 1;
    return 0;
}

int bd_pass_counts(const bd_pass *w, const bd_pass_file *f, const bd_pass_copy *c)
{
    return c->ok && c->drive >= 0 && !w->drives[c->drive].off &&
           !(w->n_same_disk && bd_pass_same_disk(w, w->drives[c->drive].id, f->source_id));
}

/* What the copies of f say. */
void bd_pass_settle(const bd_pass *w, bd_pass_file *f, const bd_pass_copy *cs, int n)
{
    f->copies = cs;
    f->n_copies = n;
    f->behind = f->unread_why >= BD_UNREAD_OLDER && !f->deleted;
    f->unread = f->unread_why != 0 && f->unread_why < BD_UNREAD_OLDER;
    f->size_now = f->unread && f->unread_size >= 0 ? f->unread_size : f->size;
    f->restorable = 0;
    /* Whatever became of the copy: its drive died, it was found damaged. */
    f->backed_up = f->current && f->cur_taken && !f->cur_held;
    f->cur_available = f->cur_copy = f->bad_connected = f->any_copy = f->cur_ok = f->older_ok = f->copies_counted = 0;
    f->cur_drive = f->same = 0;
    int any_available = 0, cur_restorable = 0, best_available = 0;
    int64_t best = 0, best_seq = -1;
    int best_no = -1;
    uint64_t disks = 0; /* the first 64 disks seen; more are looked for in the copies */
    for (int i = 0; i < f->n_copies;) {
        /* One version. */
        int64_t vid = cs[i].version_id;
        int is_cur = f->current && vid == f->current, restorable = 0, available = 0, j = i;
        for (; j < f->n_copies && cs[j].version_id == vid; j++) {
            if (is_cur && !f->cur_held) f->backed_up |= cs[j].drive >= 0;
            if (cs[j].drive < 0) continue;
            const bd_pass_drive *d = &w->drives[cs[j].drive];
            if (!cs[j].ok) {
                if (d->connected) f->bad_connected = 1;
                continue;
            }
            if (is_cur) f->cur_ok = 1;
            else f->older_ok = 1;
            if (!d->gone || d->connected) restorable = 1;
            if (!d->secondary) {
                f->any_copy = 1;
                if (d->connected) available = 1;
                if (is_cur) {
                    f->cur_drive = 1;
                    if (!d->gone) f->cur_copy = 1;
                }
            }
            if (is_cur && bd_pass_counts(w, f, &cs[j])) {
                if (d->disk < 64) {
                    if (!(disks >> d->disk & 1)) f->copies_counted++;
                    disks |= (uint64_t)1 << d->disk;
                } else {
                    int seen = 0;
                    for (int k = i; k < j && !seen; k++)
                        seen = bd_pass_counts(w, f, &cs[k]) && w->drives[cs[k].drive].disk == d->disk;
                    f->copies_counted += !seen;
                }
            }
        }
        if (available) any_available = 1;
        if (!restorable && is_cur && w->n_same_now && bsearch(&vid, w->same_now, w->n_same_now, sizeof(vid), cmp_id)) restorable = 1;
        if (is_cur) {
            if (available) f->cur_available = 1;
            cur_restorable = restorable;
        }
        if (restorable && (cs[i].seq > best_seq || (cs[i].seq == best_seq && cs[i].version_no > best_no))) {
            best = vid;
            best_seq = cs[i].seq;
            best_no = cs[i].version_no;
            best_available = available;
        }
        i = j;
    }
    /* BD_SQL_RESTORE_VERSION: the current one if it can be restored, else
     * the one current last that can, else the current one. */
    if (cur_restorable || !best) {
        f->restore_version = f->current;
        best_available = f->cur_available;
    } else {
        f->restore_version = best;
    }
    f->any_available = any_available;
    f->restore_available = best_available;
    f->restorable = cur_restorable || best;
    f->cur_restorable = cur_restorable;
    f->oo = f->online ? f->online : !f->current ? 4 : f->unread ? 3 : f->behind ? 5 : 0;
    int known = BD_OO_KNOWN(f->oo); /* its copies are of what it holds */
    f->cp = known ? f->copies_counted : 0;
    f->place_only = known && f->cur_ok && !f->cur_drive;
    if (!known) f->cur_available = f->cur_copy = 0; /* what it holds now was never read */
    f->copies_gone = f->backed_up && !f->cur_copy && !f->place_only;
    f->older_only = known ? !f->cur_ok && f->older_ok : f->cur_ok || f->older_ok;
}

int bd_gone_counts(const bd_pass *w, const bd_pass_file *f, int64_t since, int in_mass_change, int drive, int every)
{
    if (!f->deleted || f->left_out || f->deleted_ack) return 0;
    if (!every) return drive >= 0 && since > w->drives[drive].through_job;
    int before = 0, after = 0; /* a drive that holds it had its last backup go through before, or after */
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (!c->ok || c->drive < 0 || w->drives[c->drive].secondary || w->drives[c->drive].other) continue;
        if (w->drives[c->drive].through_job < since) before = 1;
        else after = 1;
    }
    return in_mass_change ? before : !after;
}

static void done_with(bd_pass *w, bd_pass_file *f)
{
    f->files = 1;
    f->bytes = f->size;
    bd_pass_settle(w, f, w->copies, f->n_copies);
    f->bytes_now = f->size_now;
}

/* ---- every file --------------------------------------------------------- */

int bd_pass_files(bd_pass *w, int64_t source_id, const char *under, int with_deleted, bd_pass_fn fn, void *ctx)
{
    sqlite3_stmt *q;
    size_t len = under ? strlen(under) : 0;
    char *from = NULL, *to = NULL;
    /* Everything in a folder is a range of rel_path, from "folder/" up to
     * "folder0" ('0' comes right after '/'): the (source_id, rel_path)
     * index finds it, in order. */
    if (len) {
        from = malloc(len + 2);
        to = malloc(len + 2);
        if (!from || !to) { free(from); free(to); return -1; }
        memcpy(from, under, len);
        memcpy(from + len, "/", 2);
        memcpy(to, under, len);
        memcpy(to + len, "0", 2);
    }
    if (sqlite3_prepare_v2(w->cat->db,
                           len ? "SELECT n.id, n.rel_path, n.size, n.deleted, n.left_out, n.current_version_id, v.id, v.version_no,"
                                 " COALESCE(v.current_seq,0), c.media_id, c.state='ok', c.last_full_check_ms IS NOT NULL,"
                                 " c.stored_size, c.written_ms, " BD_SQL_HELD("v", "n") ", n.deleted_ack, n.unread, COALESCE(n.unread_size,-1), n.cloud,"
                                 " n.since, n.deleted<>0 AND " BD_SQL_IN_ALARM("n", "n.since") ", (c.state='missing')+2*(c.state='unreadable'), c.encrypted<>0, v.size, v.taken_job IS NOT NULL FROM nodes n LEFT JOIN versions v ON v.node_id=n.id"
                                 " LEFT JOIN copies c INDEXED BY copies_version ON c.version_id=v.id"
                                 " WHERE n.source_id=?1 AND n.is_dir=0 AND (n.deleted=0 OR ?2) AND n.rel_path>?3 AND n.rel_path<?4"
                                 " ORDER BY n.rel_path"
                               : "SELECT n.id, n.rel_path, n.size, n.deleted, n.left_out, n.current_version_id, v.id, v.version_no,"
                                 " COALESCE(v.current_seq,0), c.media_id, c.state='ok', c.last_full_check_ms IS NOT NULL,"
                                 " c.stored_size, c.written_ms, " BD_SQL_HELD("v", "n") ", n.deleted_ack, n.unread, COALESCE(n.unread_size,-1), n.cloud,"
                                 " n.since, n.deleted<>0 AND " BD_SQL_IN_ALARM("n", "n.since") ", (c.state='missing')+2*(c.state='unreadable'), c.encrypted<>0, v.size, v.taken_job IS NOT NULL FROM nodes n LEFT JOIN versions v ON v.node_id=n.id"
                                 " LEFT JOIN copies c INDEXED BY copies_version ON c.version_id=v.id"
                                 " WHERE n.source_id=?1 AND n.is_dir=0 AND (n.deleted=0 OR ?2) ORDER BY n.rel_path",
                           -1, &q, NULL) != SQLITE_OK) {
        free(from);
        free(to);
        return -1;
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_int(q, 2, with_deleted);
    if (len) {
        sqlite3_bind_text(q, 3, from, -1, SQLITE_STATIC);
        sqlite3_bind_text(q, 4, to, -1, SQLITE_STATIC);
    }
    /* A file is several rows, one after another: its path is kept until
     * the next file's first row is there. */
    char *path = NULL;
    size_t path_cap = 0;
    bd_pass_file f;
    memset(&f, 0, sizeof(f));
    int bad = 0, stop = 0;
    while (!bad && !stop && bd_row(w->cat, q)) {
        int64_t id = sqlite3_column_int64(q, 0);
        if (id != f.node_id) {
            if (f.node_id) {
                done_with(w, &f);
                if (fn(ctx, w, &f)) { stop = 1; f.node_id = 0; break; }
            }
            memset(&f, 0, sizeof(f));
            const char *p = (const char *)sqlite3_column_text(q, 1);
            size_t n = (size_t)sqlite3_column_bytes(q, 1) + 1;
            if (n > path_cap) {
                char *np = realloc(path, n * 2);
                if (!np) { bad = 1; break; }
                path = np;
                path_cap = n * 2;
            }
            memcpy(path, p ? p : "", p ? n : 1);
            f.node_id = id;
            f.source_id = source_id;
            f.rel_path = path;
            f.size = sqlite3_column_int64(q, 2);
            f.deleted = sqlite3_column_int(q, 3);
            f.left_out = sqlite3_column_int(q, 4);
            f.current = sqlite3_column_int64(q, 5);
            f.deleted_ack = sqlite3_column_int(q, 15);
            f.unread_why = sqlite3_column_int(q, 16);
            f.unread_size = sqlite3_column_int64(q, 17);
            f.online = sqlite3_column_int(q, 18);
            f.since = sqlite3_column_int64(q, 19);
            f.gone_held = sqlite3_column_int(q, 20);
        }
        if (sqlite3_column_type(q, 6) == SQLITE_NULL) continue;
        bd_pass_copy c;
        c.version_id = sqlite3_column_int64(q, 6);
        c.version_no = sqlite3_column_int(q, 7);
        c.seq = sqlite3_column_int64(q, 8);
        c.drive = sqlite3_column_type(q, 9) == SQLITE_NULL ? -1 : drive_index(w, sqlite3_column_int64(q, 9));
        c.ok = sqlite3_column_int(q, 10);
        c.read_back = sqlite3_column_int(q, 11);
        c.stored_size = sqlite3_column_int64(q, 12);
        c.written_ms = sqlite3_column_int64(q, 13);
        c.held = sqlite3_column_int(q, 14);
        c.missing = sqlite3_column_int(q, 21) == 1;
        c.unreadable = sqlite3_column_int(q, 21) == 2;
        c.sealed = sqlite3_column_int(q, 22);
        c.size = sqlite3_column_int64(q, 23);
        if (f.current && c.version_id == f.current) {
            f.cur_held = c.held;
            f.cur_taken = c.drive < 0 && sqlite3_column_int(q, 24);
        }
        if (add_copy(w, &f, &c) != 0) bad = 1;
    }
    if (!bad && !stop && f.node_id) {
        done_with(w, &f);
        fn(ctx, w, &f);
    }
    if (sqlite3_finalize(q) != SQLITE_OK) bad = 1;
    free(path);
    free(from);
    free(to);
    return bad ? -1 : 0;
}

/* ---- folder sums -------------------------------------------------------- */

struct bd_sums {
    bd_folder_sum *v;
    size_t n, cap;
    size_t *slots, n_slots; /* v's index + 1 by the path's hash; 0 none */
    int words;              /* of 64 drives each */
    int users;
};

void bd_sums_free(bd_sums *s)
{
    if (!s || --s->users > 0) return;
    for (size_t i = 0; i < s->n; i++) {
        free(s->v[i].path);
        free(s->v[i].on);
    }
    free(s->v);
    free(s->slots);
    free(s);
}

static uint64_t hash_path(const char *p, size_t n)
{
    uint64_t h = 1469598103934665603u;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)p[i]) * 1099511628211u;
    return h ^ h >> 29;
}

const bd_folder_sum *bd_sums_find(const bd_sums *s, const char *path)
{
    size_t n = strlen(path);
    if (!s->n_slots) return NULL;
    for (size_t i = (size_t)hash_path(path, n) & (s->n_slots - 1); s->slots[i]; i = (i + 1) & (s->n_slots - 1))
        if (strcmp(s->v[s->slots[i] - 1].path, path) == 0) return &s->v[s->slots[i] - 1];
    return NULL;
}

int bd_sum_holds(const bd_folder_sum *f, int drive, int with_deleted)
{
    return f->on && ((f->on[drive / 64] | (with_deleted ? f->on[f->words + drive / 64] : 0)) >> (drive % 64) & 1);
}

static bd_folder_sum *sums_add(bd_sums *s, const char *path, size_t n)
{
    if (s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 64;
        bd_folder_sum *p = realloc(s->v, cap * sizeof(*p));
        if (!p) return NULL;
        s->v = p;
        s->cap = cap;
    }
    if (s->n * 2 >= s->n_slots) {
        size_t ns = s->n_slots ? s->n_slots * 2 : 128;
        size_t *t = calloc(ns, sizeof(*t));
        if (!t) return NULL;
        for (size_t k = 0; k < s->n; k++) {
            size_t i = (size_t)hash_path(s->v[k].path, strlen(s->v[k].path)) & (ns - 1);
            while (t[i]) i = (i + 1) & (ns - 1);
            t[i] = k + 1;
        }
        free(s->slots);
        s->slots = t;
        s->n_slots = ns;
    }
    bd_folder_sum *f = &s->v[s->n];
    memset(f, 0, sizeof(*f));
    f->path = malloc(n + 1);
    f->on = calloc((size_t)s->words * 2, sizeof(*f->on));
    f->words = s->words;
    if (!f->path || !f->on) {
        free(f->path);
        free(f->on);
        return NULL;
    }
    memcpy(f->path, path, n);
    f->path[n] = '\0';
    size_t i = (size_t)hash_path(path, n) & (s->n_slots - 1);
    while (s->slots[i]) i = (i + 1) & (s->n_slots - 1);
    s->slots[i] = ++s->n;
    return f;
}

typedef struct {
    bd_sums *s;
    size_t *open;  /* the folders the last file is in, outermost first: s->v's index */
    size_t *lens;  /* ... and the length of their paths */
    size_t depth, cap;
    char *last;    /* the last file's folder */
    size_t last_len, last_cap;
    int failed;
} sums_ctx;

/* A folder done: what is in it is in the one around it too. */
static void sums_close(sums_ctx *c)
{
    bd_folder_sum *f = &c->s->v[c->open[--c->depth]];
    if (!c->depth) return;
    bd_folder_sum *up = &c->s->v[c->open[c->depth - 1]];
    up->files += f->files;
    up->bytes += f->bytes;
    up->available += f->available;
    up->backed_up += f->backed_up;
    up->older_only += f->older_only;
    for (int i = 0; i < BD_STATE_COUNT; i++) up->as[i] += f->as[i];
    up->deleted += f->deleted;
    up->left_out += f->left_out;
    for (int i = 0; i < 2 * c->s->words; i++) up->on[i] |= f->on[i];
}

static int sums_open(sums_ctx *c, const char *path, size_t len)
{
    if (c->depth == c->cap) {
        size_t cap = c->cap ? c->cap * 2 : 32;
        size_t *a = realloc(c->open, cap * sizeof(*a));
        if (a) c->open = a;
        size_t *b = a ? realloc(c->lens, cap * sizeof(*b)) : NULL;
        if (b) c->lens = b;
        if (!a || !b) return -1;
        c->cap = cap;
    }
    if (!sums_add(c->s, path, len)) return -1;
    c->open[c->depth] = c->s->n - 1;
    c->lens[c->depth++] = len;
    return 0;
}

/* n more files of which f is so, bytes in all, in a folder. */
void bd_sum_add(bd_folder_sum *s, const bd_pass_file *f, int64_t n, int64_t bytes)
{
    if (f->deleted) {
        s->deleted += n;
        if (f->left_out) s->left_out += n;
    } else {
        s->files += n;
        s->bytes += bytes;
        if (f->cur_available || f->restore_available) s->available += n;
        if (!f->cur_available && f->restore_available) s->older_only += n;
        if (f->cp > 0) s->backed_up += n;
        bd_pass_file g = *f;
        g.bad_connected = 0;
        s->as[bd_state_of(&g)] += n;
    }
    if (!f->current || !f->cur_ok || (!f->deleted && !BD_OO_KNOWN(f->oo))) return;
    uint64_t *on = s->on + (f->deleted ? s->words : 0);
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (c->ok && c->drive >= 0 && c->version_id == f->current) on[c->drive / 64] |= (uint64_t)1 << (c->drive % 64);
    }
}

static int sums_file(sums_ctx *c, bd_pass_file *f)
{
    const char *slash = strrchr(f->rel_path, '/');
    size_t len = slash ? (size_t)(slash - f->rel_path) : 0;
    if (len != c->last_len || (len && memcmp(c->last, f->rel_path, len) != 0)) {
        /* Out of the folders it is not in, into those it is. */
        while (c->depth > 1 && !(c->lens[c->depth - 1] <= len && memcmp(c->last, f->rel_path, c->lens[c->depth - 1]) == 0 &&
                                 f->rel_path[c->lens[c->depth - 1]] == '/'))
            sums_close(c);
        for (size_t i = c->depth > 1 ? c->lens[c->depth - 1] + 1 : 0; i <= len && len; i++)
            if (f->rel_path[i] == '/' && i && sums_open(c, f->rel_path, i) != 0) { c->failed = 1; return 1; }
        if (len > c->last_cap || !c->last) {
            char *p = realloc(c->last, len * 2 + 64);
            if (!p) { c->failed = 1; return 1; }
            c->last = p;
            c->last_cap = len * 2 + 64;
        }
        memcpy(c->last, f->rel_path, len);
        c->last_len = len;
    }
    bd_sum_add(&c->s->v[c->open[c->depth - 1]], f, 1, f->size);
    return 0;
}

/* The files of source_id, or of the folder under in it, in the order of
 * their paths, each with what follows for its kind. 0, or -1. */
static int sums_files(bd_catalog *cat, bd_facts *t, int64_t source_id, const char *under, sums_ctx *c)
{
    sqlite3_stmt *q;
    int some = under && *under;
    if (sqlite3_prepare_v2(cat->db, some ? "SELECT rel_path, size, kind, id FROM nodes WHERE source_id=?1 AND is_dir=0 AND rel_path>?2||'/'"
                                           " AND rel_path<?2||'0' ORDER BY rel_path"
                                         : "SELECT rel_path, size, kind, id FROM nodes WHERE source_id=?1 AND is_dir=0 ORDER BY rel_path",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, source_id);
    if (some) sqlite3_bind_text(q, 2, under, -1, SQLITE_STATIC);
    const bd_held *h = NULL;
    while (!c->failed && bd_row(cat, q)) {
        int64_t kind = sqlite3_column_int64(q, 2);
        if (!h || h->kind != kind) h = bd_held_get(t, kind);
        const char *p = (const char *)sqlite3_column_text(q, 0);
        if (!h || !p) { c->failed = 1; break; }
        bd_pass_file f, own;
        f = *bd_held_file(t, h, sqlite3_column_int64(q, 3), &own);
        f.rel_path = p;
        f.size = sqlite3_column_int64(q, 1);
        sums_file(c, &f);
    }
    return sqlite3_finalize(q) == SQLITE_OK ? 0 : -1;
}

bd_sums *bd_sums_make(bd_catalog *cat, bd_facts *t, int64_t source_id, const char *under)
{
    bd_sums *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->users = 1;
    s->words = (bd_pass_drives(bd_facts_drives(t)) + 63) / 64;
    if (!s->words) s->words = 1;
    sums_ctx c;
    memset(&c, 0, sizeof(c));
    c.s = s;
    if (sums_open(&c, "", 0) != 0 || sums_files(cat, t, source_id, under, &c) != 0) c.failed = 1;
    while (!c.failed && c.depth) sums_close(&c);
    free(c.open);
    free(c.lens);
    free(c.last);
    if (!c.failed) return s;
    bd_sums_free(s);
    return NULL;
}

int bd_sum_begin(const bd_facts *t, bd_folder_sum *s)
{
    memset(s, 0, sizeof(*s));
    s->words = (bd_pass_drives(bd_facts_drives(t)) + 63) / 64;
    if (!s->words) s->words = 1;
    s->on = calloc((size_t)s->words * 2, sizeof(*s->on));
    return s->on ? 0 : -1;
}

void bd_sum_kind(bd_facts *t, const bd_held *h, const char *under, int64_t n, int64_t bytes, bd_folder_sum *s)
{
    bd_pass_file own;
    int64_t same = bd_held_borrow(t, h, under);
    if (n > same) bd_sum_add(s, &h->f, n - same, bytes);
    if (same) bd_sum_add(s, bd_held_same(h, &own), same, n > same ? 0 : bytes);
}

int bd_root_sum(bd_facts *t, int64_t source_id, bd_folder_sum *s)
{
    if (bd_sum_begin(t, s) != 0) return -1;
    for (size_t i = 0; i < bd_facts_count(t); i++)
        if (bd_facts_at(t, i)->source_id == source_id)
            bd_sum_kind(t, bd_facts_at(t, i), NULL, bd_facts_at(t, i)->f.files, bd_facts_at(t, i)->f.bytes, s);
    return 0;
}

bd_sums *bd_sums_kept(bd_catalog *cat, int64_t source_id)
{
    memo_item *r = memo_find(cat, "sums", source_id, 0);
    if (!r) return NULL;
    r->sums->users++;
    return r->sums;
}

void bd_sums_keep(bd_catalog *cat, int64_t source_id, int64_t key, bd_sums *s)
{
    memo_item *r = memo_add(cat, "sums", source_id, 0, key, 0);
    if (!r) return;
    r->sums = s;
    s->users++;
}
