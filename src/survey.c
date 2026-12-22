/* What every file together comes to, from one pass over them (pass.c): the
 * files short of the copies the user wants, how far each full copy is, and
 * what each drive holds. Kept while nothing in the database changes, so a
 * view that asks for several of these reads the files once. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

/* The files that hold the same: in a full copy, the drives (and whether
 * the copy there was read back); short of copies, those that are helped by
 * the same drives. By a few numbers, the first of which says which. */
typedef struct {
    int n;
    int *key;
    int64_t files, bytes, version;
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
    alikes full, risk;
    sqlite3_stmt *ins; /* temp.risk_files */
    sqlite3_stmt *gone; /* bd_gone_counts */
    int *newest;       /* for each drive, and last for all: the newest version with a good copy there + 1, 0 none */
    int *key;          /* room for a file's drives */
    int key_cap;
    int *held;         /* for each drive: 2 it holds this file's current version, 1 another, 0 none */
    marks stars;       /* read only where there is an extra place */
    marks sealed;
    int places;
    int64_t all_files[2], all_bytes[2], starred_files[2], starred_bytes[2]; /* live with a version, by root backed up or not */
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

/* What each drive holds of a file (bd_media_status_get). */
static void count_held(make_ctx *m, const bd_pass_file *f, int not_current)
{
    bd_survey *s = m->s;
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (c->drive < 0) continue;
        bd_survey_drive *d = &s->drives[c->drive];
        int cur = f->current && c->version_id == f->current;
        if (!c->ok) continue;
        if (!c->read_back) d->never_read++;
        if (d->backup_ms && c->written_ms >= d->backup_ms && c->written_ms <= d->backup_end_ms) d->written_then++;
        if (!cur) {
            d->old_versions++;
            d->old_bytes += c->stored_size;
        } else if (f->deleted) {
            d->deleted_kept++;
            if (f->left_out) d->left_out_kept++;
        }
        if (!f->deleted && f->current && m->held[c->drive] < 1 + cur) m->held[c->drive] = 1 + cur;
    }
    if (f->deleted || !f->current) return;
    int out = !m->root->active, star_ = m->places && marked(&m->stars, f);
    m->all_files[out]++;
    m->all_bytes[out] += f->size;
    if (star_) {
        m->starred_files[out]++;
        m->starred_bytes[out] += f->size;
    }
    for (int i = 0; i < f->n_copies; i++) {
        int k = f->copies[i].drive;
        if (k < 0 || !m->held[k]) continue;
        bd_survey_drive *d = &s->drives[k];
        /* An extra place is to have the starred files, and has what it has. */
        if (!star_) {
            d->extra_files[out]++;
            d->extra_bytes[out] += f->size;
        }
        if (!out && m->held[k] == 2 && !not_current) {
            d->files_current++;
            d->bytes_current += f->size;
        } else if (!out) {
            d->files_behind++;
            d->bytes_behind += f->size;
        }
        m->held[k] = 0;
    }
}

/* The files each drive holds, and those of them that changed since: see
 * MASS_COUNT_SQL in backup.c, whose words these are. The newest version it
 * has a good copy of (over every drive, but for contents found in a mass
 * change not yet accepted) is the file's contents now, or some drive that
 * counts for it holds those (CURRENT_BACKED_UP). */
static void count_mass(make_ctx *m, bd_pass *w, const bd_pass_file *f)
{
    int nd = m->s->n_drives, any = 0, cur_no = -1, backed_up = 0;
    if (f->deleted && (f->left_out || f->deleted_ack)) return; /* GONE_COUNTS */
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        int cur = f->current && c->version_id == f->current;
        if (cur) cur_no = c->version_no;
        if (c->drive < 0 || !c->ok) continue;
        any = 1;
        if (m->newest[c->drive] <= c->version_no) m->newest[c->drive] = c->version_no + 1;
        if (!c->held && m->newest[nd] <= c->version_no) m->newest[nd] = c->version_no + 1;
        const bd_pass_drive *d = bd_pass_drive_at(w, c->drive);
        if (cur && !c->held && !d->secondary && !d->retired) backed_up = 1;
    }
    if (!any) return;
    for (int i = 0; i <= nd; i++) {
        int no = m->newest[i] - 1;
        m->newest[i] = 0;
        if (no < 0 || (f->deleted && !bd_gone_counts(m->cat, &m->gone, f->node_id, i < nd ? bd_pass_drive_at(w, i)->id : 0))) continue;
        int64_t *t = &m->root->mass[3 * i];
        t[0]++;
        t[1] += f->deleted || (no != cur_no && !backed_up);
        t[2] += f->deleted != 0;
    }
}

/* How many disks hold version vid of f with a copy that counts. */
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
            r->old_versions_kept++;
            r->old_versions_short += n < m->s->copies;
            continue;
        }
        r->deleted_kept++;
        r->deleted_short += n < m->s->copies;
        if (f->left_out) {
            r->left_out_kept++;
            r->left_out_short += n < m->s->copies;
        }
    }
}

static int survey_file(void *ctx, bd_pass *w, const bd_pass_file *f)
{
    make_ctx *m = ctx;
    bd_survey *s = m->s;
    int not_current = f->unread || f->online == 2; /* BD_SQL_NOT_CURRENT */
    count_held(m, f, not_current);
    if (f->n_copies > 1 || f->deleted || !f->current) count_kept(m, w, f, not_current);
    if (m->root->active) count_mass(m, w, f);
    if (f->deleted || !m->root->active) return 0;
    s->files++;
    s->bytes += f->size_now;
    if (f->n_copies * 2 + 4 > m->key_cap) {
        int cap = f->n_copies * 4 + 64;
        int *p = realloc(m->key, (size_t)cap * sizeof(*p));
        if (!p) { m->failed = 1; return 1; }
        m->key = p;
        m->key_cap = cap;
    }

    /* The full copies: one copy on each disk that holds any that counts, of
     * two drives on one disk the one read back, else the oldest drive's. */
    if (f->copies_counted && !not_current) {
        int n = 0;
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
        if (!a) { m->failed = 1; return 1; }
        a->files++;
        a->bytes += f->size_now;
    }

    /* Short of the copies wanted? oo: 1 a cloud file never on this PC, 2
     * one changed in the cloud, 3 one changed here and not read, 4 any
     * other never read; those have no copies as they are now. */
    bd_risk_stats *r = &m->root->risk;
    int oo = f->online ? f->online : !f->current ? 4 : f->unread ? 3 : 0;
    int cp = oo >= 2 ? 0 : f->copies_counted;
    r->files_total++;
    if (cp >= s->copies) return 0;
    int older = oo >= 2 ? f->cur_ok || f->older_ok : !f->cur_ok && f->older_ok;
    r->files_at_risk++;
    r->bytes_at_risk += f->size_now;
    r->files_unread += oo > 2;
    r->files_cloud += oo == 1 || oo == 2;
    if (m->sealed.n && marked(&m->sealed, f)) r->files_need_passphrase++;
    int n = 0;
    m->key[n++] = (int)(m->root - s->roots);
    m->key[n++] = cp;
    m->key[n++] = oo;
    int uncounted = 0;
    for (int i = 0; i < f->n_copies; i++) {
        const bd_pass_copy *c = &f->copies[i];
        if (!f->current || c->version_id != f->current || !c->ok || c->drive < 0) continue;
        const bd_pass_drive *d = bd_pass_drive_at(w, c->drive);
        if (!d->gone && (d->uncounted || bd_pass_same_disk(w, d->id, f->source_id))) uncounted = 1;
        int k = n++;
        for (; k > 3 && m->key[k - 1] > c->drive; k--) m->key[k] = m->key[k - 1];
        m->key[k] = c->drive;
    }
    if (!cp) {
        r->files_no_copy++;
        if (oo < 2 && uncounted) r->files_uncounted_only++;
        if (older) r->files_older_only++;
    }
    alike *a = alike_of(&m->risk, m->key, n);
    if (!a) { m->failed = 1; return 1; }
    if (!a->files++) a->version = f->current;
    a->bytes += f->size_now;
    if (!m->ins) return 0;
    sqlite3_bind_int64(m->ins, 1, f->node_id);
    sqlite3_bind_int64(m->ins, 2, f->source_id);
    sqlite3_bind_int64(m->ins, 3, f->size_now);
    if (f->current) sqlite3_bind_int64(m->ins, 4, f->current);
    else sqlite3_bind_null(m->ins, 4);
    sqlite3_bind_int(m->ins, 5, oo);
    sqlite3_bind_int(m->ins, 6, cp);
    sqlite3_bind_int(m->ins, 7, older);
    sqlite3_bind_int64(m->ins, 8, (sqlite3_int64)(a - m->risk.v) + 1);
    if (sqlite3_step(m->ins) != SQLITE_DONE) m->failed = 1;
    sqlite3_reset(m->ins);
    return m->failed;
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

/* temp.risk_groups: the files at risk that are alike to every drive (their
 * root, how many copies, which drives hold them), with a version to ask
 * about for all of them. */
static int put_groups(make_ctx *m)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(m->cat->db, "INSERT INTO temp.risk_groups(g, source_id, cp, oo, v, files, bytes) VALUES(?,?,?,?,?,?,?)", -1, &q,
                           NULL) != SQLITE_OK)
        return -1;
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < m->risk.n; i++) {
        const alike *a = &m->risk.v[i];
        sqlite3_bind_int64(q, 1, (sqlite3_int64)i + 1);
        sqlite3_bind_int64(q, 2, m->s->roots[a->key[0]].source_id);
        sqlite3_bind_int(q, 3, a->key[1]);
        sqlite3_bind_int(q, 4, a->key[2]);
        if (a->version) sqlite3_bind_int64(q, 5, a->version);
        else sqlite3_bind_null(q, 5);
        sqlite3_bind_int64(q, 6, a->files);
        sqlite3_bind_int64(q, 7, a->bytes);
        if (sqlite3_step(q) != SQLITE_DONE) rc = -1;
        sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    return rc;
}

static int load_roots(bd_catalog *cat, bd_survey *s)
{
    sqlite3_stmt *q;
    int cap = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, active IS NOT 0 FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK) return -1;
    while (sqlite3_step(q) == SQLITE_ROW) {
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
    while (sqlite3_step(q) == SQLITE_ROW) {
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

/* When each drive's last backup began and ended, since it was last set up
 * again as wiped (bd_media_status_get). */
static int load_backups(bd_catalog *cat, bd_survey *s)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT started_ms, COALESCE(finished_ms,0) FROM jobs WHERE kind='backup' AND media_id=?1 AND started_ms>="
                           " (SELECT COALESCE(MAX(finished_ms),0) FROM jobs WHERE media_id=?1 AND kind='wiped')"
                           " ORDER BY started_ms DESC, id DESC LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    int rc = 0;
    for (int i = 0; i < s->n_drives && rc == 0; i++) {
        sqlite3_bind_int64(q, 1, s->drives[i].media_id);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int64(q, 1)) {
            s->drives[i].backup_ms = sqlite3_column_int64(q, 0);
            s->drives[i].backup_end_ms = sqlite3_column_int64(q, 1);
        }
        rc = sqlite3_reset(q) == SQLITE_OK ? 0 : -1;
    }
    sqlite3_finalize(q);
    return rc;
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

/* table 1: temp.risk_files and temp.risk_groups are made too. */
static bd_survey *survey_make(bd_catalog *cat, int copies, int table)
{
    make_ctx m;
    memset(&m, 0, sizeof(m));
    m.cat = cat;
    m.s = calloc(1, sizeof(*m.s));
    bd_pass *w = bd_pass_open(cat);
    int64_t own = bd_own_begin(cat);
    if (!m.s || !w) m.failed = 1;
    if (!m.failed) {
        m.s->copies = copies;
        m.s->n_drives = bd_pass_drives(w);
        m.s->drives = calloc((size_t)m.s->n_drives + 1, sizeof(*m.s->drives));
        m.held = calloc((size_t)m.s->n_drives + 1, sizeof(*m.held));
        m.newest = calloc((size_t)m.s->n_drives + 1, sizeof(*m.newest));
        if (!m.s->drives || !m.held || !m.newest || load_roots(cat, m.s) != 0) m.failed = 1;
        for (int i = 0; !m.failed && i < m.s->n_drives; i++) {
            m.s->drives[i].media_id = bd_pass_drive_at(w, i)->id;
            if (bd_pass_drive_at(w, i)->secondary) m.places = 1;
        }
    }
    if (!m.failed && (load_backups(cat, m.s) != 0 || load_marks(cat, "SELECT source_id, rel_path FROM encrypt_paths", &m.sealed) != 0 ||
                      (m.places && load_marks(cat, "SELECT source_id, rel_path FROM stars", &m.stars) != 0)))
        m.failed = 1;
    if (!m.failed && table &&
        (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS risk_files(id INTEGER PRIMARY KEY, source_id INTEGER NOT NULL,"
                      " size INTEGER NOT NULL, v INTEGER, oo INTEGER NOT NULL, cp INTEGER NOT NULL, older INTEGER NOT NULL,"
                      " g INTEGER NOT NULL);"
                      "CREATE TEMP TABLE IF NOT EXISTS risk_groups(g INTEGER PRIMARY KEY, source_id INTEGER NOT NULL,"
                      " cp INTEGER NOT NULL, oo INTEGER NOT NULL, v INTEGER, files INTEGER NOT NULL, bytes INTEGER NOT NULL);"
                      "DELETE FROM temp.risk_files; DELETE FROM temp.risk_groups") != 0 ||
         sqlite3_prepare_v2(cat->db, "INSERT INTO temp.risk_files(id, source_id, size, v, oo, cp, older, g) VALUES(?,?,?,?,?,?,?,?)", -1,
                            &m.ins, NULL) != SQLITE_OK))
        m.failed = 1;
    for (int i = 0; !m.failed && i < m.s->n_roots; i++) {
        m.root = &m.s->roots[i];
        if (bd_pass_files(w, m.root->source_id, NULL, 1, survey_file, &m) != 0) m.failed = 1;
    }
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
    if (!m.failed && (make_sets(&m, w) != 0 || (table && put_groups(&m) != 0))) m.failed = 1;
    sqlite3_finalize(m.ins);
    /* These two tables are its own, and change no answer. */
    bd_own_end(cat, own);
    alikes_free(&m.full);
    alikes_free(&m.risk);
    marks_free(&m.stars);
    marks_free(&m.sealed);
    free(m.key);
    free(m.held);
    free(m.newest);
    sqlite3_finalize(m.gone);
    bd_pass_close(w);
    if (!m.failed) return m.s;
    survey_free(m.s);
    return NULL;
}

const bd_survey *bd_survey_kept(bd_catalog *cat)
{
    int64_t key = bd_memo_key(cat);
    return cat->survey && key >= 0 && cat->survey->key == key ? cat->survey : NULL;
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
    int64_t key = bd_memo_key(cat);
    bd_target t;
    bd_target_get(cat, &t);
    if (bd_survey_kept(cat) && cat->survey->copies == t.copies) return cat->survey;
    bd_survey_forget(cat);
    cat->survey = survey_make(cat, t.copies, 1);
    if (cat->survey) cat->survey->key = key;
    return cat->survey;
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
