/* What all files together come to: the files short of the copies the user
 * wants, how far each full copy is, and what each drive holds. Worked out
 * from the kinds of files there are (facts.c), so it takes the same short
 * time however many files there are; and kept while nothing in the database
 * changes. bd_survey_audit works it out file by file (pass.c), with the same
 * code, and compares. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* The files that hold the same in a full copy: the drives (and whether the
 * copy there was read back), by a few numbers. */
typedef struct {
    int n;
    int *key;
    int64_t files, bytes;
} alike;

typedef struct {
    alike *v;
    size_t n, cap;
    size_t *slots, n_slots;
} alikes;

struct bd_survey {
    int64_t key; /* bd_memo_key when it was made */
    int copies;  /* the goal its risk figures are for */
    bd_survey_root *roots;
    int n_roots;
    bd_survey_drive *drives;
    int n_drives;
    int64_t files, bytes;  /* live files of roots that are backed up */
    bd_survey_set *sets;   /* by full copy, then by drive */
    int n_sets;
};

static uint64_t hash_key(const int *k, int n)
{
    uint64_t h = 1469598103934665603u;
    for (int i = 0; i < n; i++) h = (h ^ (uint64_t)(uint32_t)k[i]) * 1099511628211u;
    return h ^ h >> 31;
}

/* The files alike in key: found, or added empty. NULL when out of memory. */
static alike *alike_of(alikes *a, const int *key, int n)
{
    if (a->n * 2 >= a->n_slots) {
        size_t ns = a->n_slots ? a->n_slots * 2 : 64;
        size_t *t = calloc(ns, sizeof(*t));
        if (!t) return NULL;
        for (size_t k = 0; k < a->n; k++) {
            size_t i = (size_t)hash_key(a->v[k].key, a->v[k].n) & (ns - 1);
            while (t[i]) i = (i + 1) & (ns - 1);
            t[i] = k + 1;
        }
        free(a->slots);
        a->slots = t;
        a->n_slots = ns;
    }
    size_t i = (size_t)hash_key(key, n) & (a->n_slots - 1);
    for (; a->slots[i]; i = (i + 1) & (a->n_slots - 1)) {
        alike *x = &a->v[a->slots[i] - 1];
        if (x->n == n && memcmp(x->key, key, (size_t)n * sizeof(*key)) == 0) return x;
    }
    if (a->n == a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 32;
        alike *p = realloc(a->v, cap * sizeof(*p));
        if (!p) return NULL;
        a->v = p;
        a->cap = cap;
    }
    alike *x = &a->v[a->n];
    memset(x, 0, sizeof(*x));
    x->key = malloc((size_t)(n ? n : 1) * sizeof(*key));
    if (!x->key) return NULL;
    memcpy(x->key, key, (size_t)n * sizeof(*key));
    x->n = n;
    a->slots[i] = ++a->n;
    return x;
}

static void alikes_free(alikes *a)
{
    for (size_t i = 0; i < a->n; i++) free(a->v[i].key);
    free(a->v);
    free(a->slots);
}

/* Files and folders the user marked: the starred ones, or those set to be
 * encrypted. */
typedef struct { int64_t source_id; char *path; size_t len; } mark;
typedef struct { mark *v; size_t n; } marks;

typedef struct {
    bd_catalog *cat;
    bd_survey *s;
    bd_survey_root *root;
    alikes full;
    sqlite3_stmt *gone; /* the deleted files of a kind */
    int *key;          /* room for a file's drives */
    int key_cap;
    int *held;         /* for each drive: 2 it holds this file's current version, 1 another, 0 none */
    marks stars;       /* read only where there is an extra place */
    marks sealed;
    int places;
    /* Of the files counted now, those starred and those in folders set to
     * be encrypted: a file is one or not, of a kind some may be. */
    int64_t star_files, star_bytes, sealed_files;
    int64_t all_files[2], all_bytes[2], starred_files[2], starred_bytes[2]; /* live, by root backed up or not */
    int failed;
} make_ctx;

/* BD_SQL_MARKED. */
static int marked(const marks *m, const bd_pass_file *f)
{
    for (size_t i = 0; i < m->n; i++) {
        const mark *s = &m->v[i];
        if (s->source_id == f->source_id &&
            (!s->len || (strncmp(f->rel_path, s->path, s->len) == 0 && (!f->rel_path[s->len] || f->rel_path[s->len] == '/'))))
            return 1;
    }
    return 0;
}

/* What each drive holds of a file, or of all files of a kind
 * (bd_media_status_get). */
static void count_held(make_ctx *m, const bd_pass_file *f, int not_current)
{
    bd_survey *s = m->s;
    int64_t n = f->files;
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (c->drive < 0) continue;
        bd_survey_drive *d = &s->drives[c->drive];
        int cur = f->current && c->version_id == f->current;
        if (!c->missing) d->copies += n;
        if (!c->ok) {
            if (c->unreadable) d->unreadable += n;
            else if (!c->missing) d->damaged += n;
            continue;
        }
        if (!c->read_back) d->never_read += n;
        if (!cur) {
            /* Of a kind, their bytes are counted apart (count_older). */
            d->old_versions += n;
            d->old_bytes += c->stored_size;
            d->bytes += c->size;
        } else {
            d->bytes += f->bytes;
            if (not_current) { /* the file changed since: an older version, as in count_kept */
                d->old_versions += n;
                d->old_bytes += f->bytes;
            } else if (f->deleted) {
                d->deleted_kept += n;
                if (f->left_out) d->left_out_kept += n;
            }
        }
        if (!f->deleted && f->current && m->held[c->drive] < 1 + cur) m->held[c->drive] = 1 + cur;
    }
    if (f->deleted) return;
    /* One no scan could read is on no drive either. */
    int out = !m->root->active;
    m->all_files[out] += n;
    m->all_bytes[out] += f->bytes;
    m->starred_files[out] += m->star_files;
    m->starred_bytes[out] += m->star_bytes;
    for (int i = 0; i < f->n_copies; i++) {
        int k = f->copies[i].drive;
        if (k < 0 || !m->held[k]) continue;
        bd_survey_drive *d = &s->drives[k];
        /* An extra place is to have the starred files, and has what it has. */
        d->extra_files[out] += n - m->star_files;
        d->extra_bytes[out] += f->bytes - m->star_bytes;
        if (!out && m->held[k] == 2 && !not_current) {
            d->files_current += n;
            d->bytes_current += f->bytes;
        } else if (!out) {
            d->files_behind += n;
            d->bytes_behind += f->bytes;
        }
        m->held[k] = 0;
    }
}

/* The bytes of the older versions of the files of all kinds that have any:
 * those are few, and no kind says how big they are. */
static int count_older(make_ctx *m, const bd_pass *w)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(m->cat->db,
                           "SELECT c.media_id, SUM(c.stored_size), SUM(v.size) FROM kinds k CROSS JOIN nodes n INDEXED BY nodes_kind"
                           " ON n.kind=k.id CROSS JOIN versions v ON v.node_id=n.id AND v.id IS NOT n.current_version_id"
                           " CROSS JOIN copies c INDEXED BY copies_version ON c.version_id=v.id"
                           " WHERE k.older<>'' AND c.state='ok' GROUP BY c.media_id",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    while (bd_row(m->cat, q)) {
        int i = bd_pass_drive_index(w, sqlite3_column_int64(q, 0));
        if (i < 0) continue;
        m->s->drives[i].old_bytes += sqlite3_column_int64(q, 1);
        m->s->drives[i].bytes += sqlite3_column_int64(q, 2);
    }
    return sqlite3_finalize(q) == SQLITE_OK ? 0 : -1;
}

int bd_changed_on(const bd_pass *w, const bd_pass_file *f, int drive)
{
    int newest = -1, now = f->version_no;
    (void)w;
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (f->current && c->version_id == f->current) now = c->version_no;
        if (c->ok && c->drive >= 0 && (drive < 0 ? !c->held : c->drive == drive) && c->version_no > newest) newest = c->version_no;
    }
    if (newest < 0) return 0;
    return f->deleted || ((!f->current || newest != now) && !f->backed_up) ? 2 : 1;
}

/* The files each drive holds, and those of them that changed since: see
 * HELD_CTE in backup.c, whose words these are. The newest version it
 * has a good copy of (over every drive, but for contents found in a mass
 * change not yet accepted) is the file's contents now, or a backup took
 * those in, whatever became of the copy (backed_up). kind: f stands for all files of
 * it; when each of them was deleted is read here. */
static int count_mass(make_ctx *m, bd_pass *w, const bd_pass_file *f, int64_t kind)
{
    int nd = m->s->n_drives;
    if (f->deleted && (f->left_out || f->deleted_ack)) return 0; /* bd_gone_counts */
    if (!f->cur_ok && !f->older_ok) return 0;
    for (int i = 0; i <= nd; i++) m->held[i] = bd_changed_on(w, f, i < nd ? i : -1);
    sqlite3_stmt *q = NULL;
    if (f->deleted && kind) {
        if (!m->gone && sqlite3_prepare_v2(m->cat->db, "SELECT n.since, " BD_SQL_IN_ALARM("n", "n.since") " FROM nodes n"
                                                       " INDEXED BY nodes_kind WHERE n.kind=?1", -1, &m->gone, NULL) != SQLITE_OK)
            return -1;
        q = m->gone;
        sqlite3_bind_int64(q, 1, kind);
    }
    int64_t since = f->since;
    int in_change = f->gone_held;
    for (int first = 1; q ? bd_row(m->cat, q) : first; first = 0) {
        if (q) {
            since = sqlite3_column_int64(q, 0);
            in_change = sqlite3_column_int(q, 1);
        }
        for (int i = 0; i <= nd; i++) {
            if (!m->held[i] || (f->deleted && !bd_gone_counts(w, f, since, in_change, i, i == nd))) continue;
            int64_t *t = &m->root->mass[3 * i];
            int64_t n = f->deleted ? 1 : f->files;
            t[0] += n;
            if (m->held[i] == 2) t[1] += n;
            if (f->deleted) t[2] += n;
        }
    }
    for (int i = 0; i <= nd; i++) m->held[i] = 0;
    return q && sqlite3_reset(q) != SQLITE_OK ? -1 : 0;
}

/* How many disks hold the version of f whose copies are from to to, with
 * a copy that counts. */
static int counted(bd_pass *w, const bd_pass_file *f, int from, int to)
{
    int n = 0;
    for (int i = from; i < to; i++) {
        if (!bd_pass_counts(w, f, &f->copies[i])) continue;
        int seen = 0, disk = bd_pass_drive_at(w, f->copies[i].drive)->disk;
        for (int k = from; k < i && !seen; k++)
            seen = bd_pass_counts(w, f, &f->copies[k]) && bd_pass_drive_at(w, f->copies[k].drive)->disk == disk;
        n += !seen;
    }
    return n;
}

/* Deleted files (their last version) and older versions that have copies. */
static void count_kept(make_ctx *m, bd_pass *w, const bd_pass_file *f, int not_current)
{
    bd_risk_stats *r = &m->root->risk;
    for (int i = 0, j; i < f->n_copies; i = j) {
        for (j = i; j < f->n_copies && f->copies[j].version_id == f->copies[i].version_id;) j++;
        int other = !f->current || f->copies[i].version_id != f->current;
        if (!other && !f->deleted) continue;
        int n = other ? counted(w, f, i, j) : f->copies_counted;
        if (!n) continue;
        if (other || not_current) {
            r->old_versions_kept += f->files;
            if (n < m->s->copies) r->old_versions_short += f->files;
            continue;
        }
        r->deleted_kept += f->files;
        if (n < m->s->copies) r->deleted_short += f->files;
        if (f->left_out) {
            r->left_out_kept += f->files;
            if (n < m->s->copies) r->left_out_short += f->files;
        }
    }
}

/* A file, or (kind not 0) all files of a kind. */
static int survey_one(make_ctx *m, bd_pass *w, const bd_pass_file *f, int64_t kind)
{
    bd_survey *s = m->s;
    int not_current = f->unread || f->online == 2; /* BD_SQL_NOT_CURRENT */
    count_held(m, f, not_current);
    if (f->n_copies) count_kept(m, w, f, not_current);
    if (m->root->active && count_mass(m, w, f, kind) != 0) return -1;
    if (f->deleted || !m->root->active) return 0;
    s->files += f->files;
    s->bytes += f->bytes_now;

    /* The full copies: one copy on each disk that holds any that counts, of
     * two drives on one disk the one read back, else the oldest drive's. */
    if (f->copies_counted && !not_current) {
        int n = 0;
        if (f->n_copies > m->key_cap) {
            int cap = f->n_copies * 2 + 16;
            int *p = realloc(m->key, (size_t)cap * sizeof(*p));
            if (!p) return -1;
            m->key = p;
            m->key_cap = cap;
        }
        for (int i = 0; i < f->n_copies; i++) {
            const bd_pass_copy *c = &f->copies[i];
            if (!f->current || c->version_id != f->current || !bd_pass_counts(w, f, c)) continue;
            const bd_pass_drive *d = bd_pass_drive_at(w, c->drive);
            int at = 0;
            while (at < n && bd_pass_drive_at(w, m->key[at] / 2)->disk != d->disk) at++;
            int mine = c->drive * 2 + (c->read_back != 0);
            if (at == n) m->key[n++] = mine;
            else if ((mine & 1) > (m->key[at] & 1) || ((mine & 1) == (m->key[at] & 1) && d->id < bd_pass_drive_at(w, m->key[at] / 2)->id))
                m->key[at] = mine;
        }
        for (int i = 1; i < n; i++)
            for (int k = i; k > 0 && m->key[k - 1] > m->key[k]; k--) {
                int t = m->key[k];
                m->key[k] = m->key[k - 1];
                m->key[k - 1] = t;
            }
        alike *a = alike_of(&m->full, m->key, n);
        if (!a) return -1;
        a->files += f->files;
        a->bytes += f->bytes_now;
    }

    /* Short of the copies wanted? */
    bd_risk_stats *r = &m->root->risk;
    r->files_total += f->files;
    if (f->cp >= s->copies) return 0;
    r->files_at_risk += f->files;
    r->bytes_at_risk += f->bytes_now;
    if (f->oo == 3 || f->oo == 4) r->files_unread += f->files;
    if (f->oo == 5) r->files_behind += f->files;
    if (f->oo == 1 || f->oo == 2) r->files_cloud += f->files;
    r->files_need_passphrase += m->sealed_files;
    if (f->cp) return 0;
    r->files_no_copy += f->files;
    if (f->older_only) r->files_older_only += f->files;
    for (int i = 0; BD_OO_KNOWN(f->oo) && i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (!f->current || c->version_id != f->current || !c->ok || c->drive < 0) continue;
        const bd_pass_drive *d = bd_pass_drive_at(w, c->drive);
        if (d->gone || !(d->uncounted || bd_pass_same_disk(w, d->id, f->source_id))) continue;
        r->files_uncounted_only += f->files;
        break;
    }
    return 0;
}

static int survey_file(void *ctx, bd_pass *w, const bd_pass_file *f)
{
    make_ctx *m = ctx;
    m->star_files = m->places && marked(&m->stars, f);
    m->star_bytes = m->star_files ? f->bytes : 0;
    m->sealed_files = m->sealed.n && marked(&m->sealed, f);
    if (survey_one(m, w, f, 0) != 0) m->failed = 1;
    return m->failed;
}

/* The files of each kind under the marks: v[i] for kind i. */
typedef struct { int64_t files, bytes; } part;

static int marked_parts(make_ctx *m, const bd_facts *t, const marks *k, part *v)
{
    sqlite3_stmt *q = NULL;
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < k->n; i++) {
        const mark *a = &k->v[i];
        int inside = 0;
        for (size_t j = 0; j < k->n && !inside; j++) {
            const mark *b = &k->v[j];
            inside = j != i && b->source_id == a->source_id && b->len < a->len &&
                     (!b->len || (strncmp(a->path, b->path, b->len) == 0 && a->path[b->len] == '/'));
        }
        if (inside) continue; /* counted with the folder it is in */
        if (!a->len) {
            for (size_t j = 0; j < bd_facts_count(t); j++) {
                const bd_held *h = bd_facts_at(t, j);
                if (h->source_id != a->source_id) continue;
                v[j].files += h->f.files;
                v[j].bytes += h->f.bytes;
            }
            continue;
        }
        if (!q && sqlite3_prepare_v2(m->cat->db, "SELECT kind, COUNT(*), SUM(size) FROM (SELECT kind, size FROM nodes WHERE source_id=?1"
                                                 " AND rel_path=?2 AND is_dir=0 UNION ALL SELECT kind, size FROM nodes WHERE source_id=?1"
                                                 " AND rel_path>?2||'/' AND rel_path<?2||'0' AND is_dir=0) GROUP BY kind",
                                     -1, &q, NULL) != SQLITE_OK)
            return -1;
        sqlite3_bind_int64(q, 1, a->source_id);
        sqlite3_bind_text(q, 2, a->path, -1, SQLITE_STATIC);
        while (bd_row(m->cat, q)) {
            const bd_held *h = bd_held_get(t, sqlite3_column_int64(q, 0));
            if (!h) { rc = -1; break; }
            size_t j = (size_t)(h - bd_facts_at(t, 0));
            v[j].files += sqlite3_column_int64(q, 1);
            v[j].bytes += sqlite3_column_int64(q, 2);
        }
        if (sqlite3_reset(q) != SQLITE_OK) rc = -1;
    }
    sqlite3_finalize(q);
    return rc;
}

/* Every kind of file. */
static int survey_kinds(make_ctx *m, bd_pass *w, const bd_facts *t)
{
    size_t n = bd_facts_count(t);
    part *star = calloc(2 * n + 1, sizeof(*star)), *sealed = star ? star + n : NULL;
    int rc = star && (!m->places || marked_parts(m, t, &m->stars, star) == 0) && marked_parts(m, t, &m->sealed, sealed) == 0 ? 0 : -1;
    for (size_t i = 0; rc == 0 && i < n; i++) {
        const bd_held *h = bd_facts_at(t, i);
        m->root = NULL;
        for (int k = 0; k < m->s->n_roots && !m->root; k++)
            if (m->s->roots[k].source_id == h->source_id) m->root = &m->s->roots[k];
        if (!m->root) { rc = -1; break; }
        m->star_files = star[i].files;
        m->star_bytes = star[i].bytes;
        m->sealed_files = sealed[i].files;
        rc = survey_one(m, w, &h->f, h->kind);
    }
    free(star);
    return rc == 0 ? count_older(m, w) : -1;
}

typedef struct { int64_t id, files; int drive, place; } by_size;

static int cmp_by_size(const void *a, const void *b)
{
    const by_size *x = a, *y = b;
    if (x->files != y->files) return x->files > y->files ? -1 : 1;
    return x->id < y->id ? -1 : x->id > y->id;
}

static int cmp_set(const void *a, const void *b)
{
    const bd_survey_set *x = a, *y = b;
    return x->set != y->set ? (x->set < y->set ? -1 : 1) : x->place < y->place ? -1 : x->place > y->place;
}

/* The drives in one order for all files, the one that holds most first,
 * then the oldest: a file's copies go into the full copies in that order,
 * so a drive that holds every file is a full copy of its own, whichever was
 * checked last (critique 0.21.0, 10; critique 0.26.0, 17). */
static int make_sets(make_ctx *m, bd_pass *w)
{
    bd_survey *s = m->s;
    int nd = s->n_drives;
    if (!nd || !m->full.n) return 0;
    by_size *o = calloc((size_t)nd, sizeof(*o));
    int *place = calloc((size_t)nd, sizeof(*place));
    int rc = o && place ? 0 : -1, deepest = 0;
    for (int i = 0; rc == 0 && i < nd; i++) {
        o[i].id = bd_pass_drive_at(w, i)->id;
        o[i].drive = i;
    }
    for (size_t i = 0; rc == 0 && i < m->full.n; i++) {
        const alike *a = &m->full.v[i];
        if (a->n > deepest) deepest = a->n;
        for (int k = 0; k < a->n; k++) o[a->key[k] / 2].files += a->files;
    }
    if (rc == 0) {
        qsort(o, (size_t)nd, sizeof(*o), cmp_by_size);
        for (int i = 0; i < nd; i++) place[o[i].drive] = i;
    }
    /* Full copy k on drive d: at k * nd + d, those with no file left out. */
    bd_survey_set *t = rc == 0 ? calloc((size_t)deepest * (size_t)nd, sizeof(*t)) : NULL;
    if (!t) rc = -1;
    for (size_t i = 0; rc == 0 && i < m->full.n; i++) {
        alike *a = &m->full.v[i];
        for (int j = 1; j < a->n; j++)
            for (int k = j; k > 0 && place[a->key[k - 1] / 2] > place[a->key[k] / 2]; k--) {
                int x = a->key[k];
                a->key[k] = a->key[k - 1];
                a->key[k - 1] = x;
            }
        for (int k = 0; k < a->n; k++) {
            int d = a->key[k] / 2;
            bd_survey_set *x = &t[k * nd + d];
            x->set = k + 1;
            x->media_id = bd_pass_drive_at(w, d)->id;
            x->place = place[d];
            x->files += a->files;
            x->bytes += a->bytes;
            if (a->key[k] & 1) {
                x->files_read_back += a->files;
                x->bytes_read_back += a->bytes;
            }
        }
    }
    if (rc == 0) {
        for (int i = 0; i < deepest * nd; i++)
            if (t[i].files) t[s->n_sets++] = t[i];
        qsort(t, (size_t)s->n_sets, sizeof(*t), cmp_set);
        s->sets = t;
    }
    free(o);
    free(place);
    return rc;
}

static int load_roots(bd_catalog *cat, bd_survey *s)
{
    sqlite3_stmt *q;
    int cap = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, active IS NOT 0 FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK) return -1;
    while (bd_row(cat, q)) {
        if (s->n_roots == cap) {
            int c = cap ? cap * 2 : 16;
            bd_survey_root *p = realloc(s->roots, (size_t)c * sizeof(*p));
            if (!p) { sqlite3_finalize(q); return -1; }
            s->roots = p;
            cap = c;
        }
        bd_survey_root *r = &s->roots[s->n_roots++];
        memset(r, 0, sizeof(*r));
        r->source_id = sqlite3_column_int64(q, 0);
        r->active = sqlite3_column_int(q, 1);
        r->mass = calloc(3 * ((size_t)s->n_drives + 1), sizeof(*r->mass));
        if (!r->mass) { sqlite3_finalize(q); return -1; }
    }
    return sqlite3_finalize(q) == SQLITE_OK ? 0 : -1;
}

static int load_marks(bd_catalog *cat, const char *sql, marks *m)
{
    sqlite3_stmt *q;
    size_t cap = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    while (bd_row(cat, q)) {
        if (m->n == cap) {
            size_t c = cap ? cap * 2 : 16;
            mark *p = realloc(m->v, c * sizeof(*p));
            if (!p) { sqlite3_finalize(q); return -1; }
            m->v = p;
            cap = c;
        }
        mark *s = &m->v[m->n];
        const char *p = (const char *)sqlite3_column_text(q, 1);
        s->source_id = sqlite3_column_int64(q, 0);
        s->path = bd_strdup(p ? p : "");
        if (!s->path) { sqlite3_finalize(q); return -1; }
        s->len = strlen(s->path);
        m->n++;
    }
    return sqlite3_finalize(q) == SQLITE_OK ? 0 : -1;
}

static void marks_free(marks *m)
{
    for (size_t i = 0; i < m->n; i++) free(m->v[i].path);
    free(m->v);
}

static void survey_free(bd_survey *s)
{
    if (!s) return;
    for (int i = 0; i < s->n_roots; i++) free(s->roots[i].mass);
    free(s->roots);
    free(s->drives);
    free(s->sets);
    free(s);
}

void bd_survey_forget(bd_catalog *cat)
{
    survey_free(cat->survey);
    cat->survey = NULL;
}

/* one_by_one: from each file, for the audit. */
static bd_survey *survey_make(bd_catalog *cat, int copies, int one_by_one)
{
    make_ctx m;
    memset(&m, 0, sizeof(m));
    m.cat = cat;
    m.s = calloc(1, sizeof(*m.s));
    bd_facts *t = bd_facts_get(cat);
    bd_pass *w = one_by_one ? bd_pass_open(cat) : t ? bd_facts_drives(t) : NULL;
    if (!m.s || !w) m.failed = 1;
    if (!m.failed) {
        m.s->copies = copies;
        m.s->n_drives = bd_pass_drives(w);
        m.s->drives = calloc((size_t)m.s->n_drives + 1, sizeof(*m.s->drives));
        m.held = calloc((size_t)m.s->n_drives + 1, sizeof(*m.held));
        if (!m.s->drives || !m.held || load_roots(cat, m.s) != 0) m.failed = 1;
        for (int i = 0; !m.failed && i < m.s->n_drives; i++) {
            m.s->drives[i].media_id = bd_pass_drive_at(w, i)->id;
            if (bd_pass_drive_at(w, i)->secondary) m.places = 1;
        }
    }
    if (!m.failed && (load_marks(cat, "SELECT source_id, rel_path FROM encrypt_paths", &m.sealed) != 0 ||
                      (m.places && load_marks(cat, "SELECT source_id, rel_path FROM stars", &m.stars) != 0)))
        m.failed = 1;
    for (int i = 0; one_by_one && !m.failed && i < m.s->n_roots; i++) {
        m.root = &m.s->roots[i];
        if (bd_pass_files(w, m.root->source_id, NULL, 1, survey_file, &m) != 0) m.failed = 1;
    }
    if (!one_by_one && !m.failed && survey_kinds(&m, w, t) != 0) m.failed = 1;
    for (int i = 0; !m.failed && i < m.s->n_drives; i++) {
        /* Not there at all: of an extra place, only the starred files. */
        bd_survey_drive *d = &m.s->drives[i];
        int place = bd_pass_drive_at(w, i)->secondary;
        int64_t files[2], bytes[2];
        for (int k = 0; k < 2; k++) {
            files[k] = place ? m.starred_files[k] + d->extra_files[k] : m.all_files[k];
            bytes[k] = place ? m.starred_bytes[k] + d->extra_bytes[k] : m.all_bytes[k];
        }
        d->files_not_here = files[0] - d->files_current - d->files_behind;
        d->bytes_not_here = bytes[0] - d->bytes_current - d->bytes_behind;
        d->files_stopped = files[1];
        d->bytes_stopped = bytes[1];
    }
    if (!m.failed && make_sets(&m, w) != 0) m.failed = 1;
    alikes_free(&m.full);
    marks_free(&m.stars);
    marks_free(&m.sealed);
    free(m.key);
    free(m.held);
    sqlite3_finalize(m.gone);
    if (one_by_one) bd_pass_close(w);
    bd_facts_done(cat, t);
    if (!m.failed) return m.s;
    survey_free(m.s);
    return NULL;
}

int bd_survey_mass(const bd_survey *s, int i, int64_t media_id, int64_t *source_id, int64_t *held, int64_t *changed, int64_t *deleted)
{
    int d = 0;
    if (i >= s->n_roots) return 0;
    if (!media_id) d = s->n_drives;
    else while (d < s->n_drives && s->drives[d].media_id != media_id) d++;
    const int64_t *t = d == s->n_drives && media_id ? NULL : &s->roots[i].mass[3 * d];
    *source_id = s->roots[i].source_id;
    *held = t ? t[0] : 0;
    *changed = t ? t[1] : 0;
    *deleted = t ? t[2] : 0;
    return 1;
}

const bd_survey *bd_survey_get(bd_catalog *cat)
{
    bd_target t;
    bd_target_get(cat, &t);
    bd_facts *f = bd_facts_get(cat); /* files that changed are taken in before the key is read */
    if (!f) return NULL;
    int64_t key = bd_memo_key(cat);
    if (!cat->survey || cat->survey->key != key || cat->survey->copies != t.copies) {
        bd_survey_forget(cat);
        cat->survey = survey_make(cat, t.copies, 0);
        if (cat->survey) cat->survey->key = key;
    }
    bd_facts_done(cat, f);
    return cat->survey;
}

/* The survey file by file, as the kinds give it. */
int bd_survey_audit(bd_catalog *cat, char *differs, size_t cap)
{
    bd_target t;
    bd_target_get(cat, &t);
    bd_survey *a = survey_make(cat, t.copies, 0), *b = survey_make(cat, t.copies, 1);
    const char *what = !a || !b ? "it cannot be read" : NULL;
    int64_t id = 0;
    if (!what && (a->files != b->files || a->bytes != b->bytes)) what = "the live files";
    if (!what && (a->n_sets != b->n_sets || (a->n_sets && memcmp(a->sets, b->sets, (size_t)a->n_sets * sizeof(*a->sets)) != 0))) what = "the full copies";
    for (int i = 0; !what && i < a->n_roots; i++) {
        id = a->roots[i].source_id;
        if (memcmp(&a->roots[i].risk, &b->roots[i].risk, sizeof(a->roots[i].risk)) != 0) what = "the files at risk of a root";
        else if (memcmp(a->roots[i].mass, b->roots[i].mass, 3 * ((size_t)a->n_drives + 1) * sizeof(int64_t)) != 0) what = "the changed files of a root";
        /* Nor may a file be both short of copies and not. */
        else if (a->roots[i].risk.files_at_risk > a->roots[i].risk.files_total) what = "more files at risk than there are in a root";
    }
    for (int i = 0; !what && i < a->n_drives; i++) {
        id = a->drives[i].media_id;
        if (memcmp(&a->drives[i], &b->drives[i], sizeof(a->drives[i])) != 0) what = "what a drive holds";
    }
    if (what) snprintf(differs, cap, "%s (%lld): not as counted file by file", what, (long long)id);
    survey_free(a);
    survey_free(b);
    return what != NULL;
}

int bd_survey_risk(bd_catalog *cat, int copies, int64_t source_id, bd_risk_stats *out)
{
    bd_db_lock(cat);
    const bd_survey *s = bd_survey_get(cat);
    bd_survey *other = NULL;
    if (s && s->copies != copies) s = other = survey_make(cat, copies, 0);
    memset(out, 0, sizeof(*out));
    if (!s) {
        bd_db_unlock(cat);
        return -1;
    }
    for (int i = 0; i < s->n_roots; i++) {
        const bd_risk_stats *r = &s->roots[i].risk;
        if (source_id && s->roots[i].source_id != source_id) continue;
        out->files_total += r->files_total;
        out->files_at_risk += r->files_at_risk;
        out->files_no_copy += r->files_no_copy;
        out->bytes_at_risk += r->bytes_at_risk;
        out->files_uncounted_only += r->files_uncounted_only;
        out->files_older_only += r->files_older_only;
        out->files_unread += r->files_unread;
        out->files_behind += r->files_behind;
        out->files_cloud += r->files_cloud;
        out->files_need_passphrase += r->files_need_passphrase;
        out->deleted_kept += r->deleted_kept;
        out->deleted_short += r->deleted_short;
        out->old_versions_kept += r->old_versions_kept;
        out->old_versions_short += r->old_versions_short;
        out->left_out_kept += r->left_out_kept;
        out->left_out_short += r->left_out_short;
    }
    survey_free(other);
    bd_db_unlock(cat);
    return 0;
}

const bd_survey_drive *bd_survey_drive_of(const bd_survey *s, int64_t media_id)
{
    for (int i = 0; i < s->n_drives; i++)
        if (s->drives[i].media_id == media_id) return &s->drives[i];
    return NULL;
}

const bd_survey_set *bd_survey_sets(const bd_survey *s, int *n, int64_t *files, int64_t *bytes)
{
    *n = s->n_sets;
    if (files) *files = s->files;
    if (bytes) *bytes = s->bytes;
    return s->sets;
}
