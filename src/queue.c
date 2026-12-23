/* What a backup to a drive would copy, and what of it fits there, for every
 * drive from one reading of the files.
 *
 * The files some drive has yet to get are read once, in the order a backup
 * takes them, and kept while nothing in the database changes (bd_memo_key).
 * That order is the same for every drive: starred files, then those with no
 * copy that counts, then those with too few, the smaller before the bigger.
 * What a drive has of a file follows from the file's kind (facts.c), and
 * there are few kinds: so a drive costs a walk through a list in memory,
 * not a question to the database for each file. The preview, "which drive
 * helps" and "what fits" ask this for each drive after each job; with
 * 200,000 files and twelve drives that took a minute and a half. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    int64_t node_id, size, holes;
    int64_t folder; /* the folder it is in, 0 none; its index in folders + 1 once those are read */
    uint32_t kind;  /* bd_facts_at */
    unsigned char star, enc, rank; /* enc: in a folder set to be encrypted; rank: see cmp_file */
} queue_file;

typedef struct { int64_t node_id, media_id; } plain_copy;
typedef struct { int64_t id; size_t up; } queue_folder; /* up: the folder it is in, its index + 1; 0 none */
typedef struct { size_t folder; uint32_t kind; } folder_kind;

struct bd_queue {
    int64_t key;
    int users;
    bd_facts *facts;
    queue_file *v;
    size_t n;
    /* Files in folders set to be encrypted whose plain copy on a drive is
     * not enough (SQL_PLAIN_NOT_ENOUGH), by file, then by drive. */
    plain_copy *plain;
    size_t n_plain;
    /* Read when the room is short: the folders by ID, and which kinds of
     * files are in each, deleted ones too. */
    int folders_read;
    queue_folder *folders;
    size_t n_folders;
    folder_kind *in;
    size_t n_in;
};

static void queue_free(bd_catalog *cat, bd_queue *q)
{
    if (!q || --q->users > 0) return;
    bd_facts_done(cat, q->facts);
    free(q->v);
    free(q->plain);
    free(q->folders);
    free(q->in);
    free(q);
}

void bd_queue_forget(bd_catalog *cat)
{
    queue_free(cat, cat->queue);
    cat->queue = NULL;
}

static void queue_done(bd_catalog *cat, bd_queue *q)
{
    bd_db_lock(cat);
    queue_free(cat, q);
    bd_db_unlock(cat);
}

static int cmp_file(const void *a, const void *b)
{
    const queue_file *x = a, *y = b;
    if (x->rank != y->rank) return x->rank < y->rank ? -1 : 1;
    if (x->size != y->size) return x->size < y->size ? -1 : 1;
    return x->node_id < y->node_id ? -1 : x->node_id > y->node_id;
}

static int cmp_plain(const void *a, const void *b)
{
    const plain_copy *x = a, *y = b;
    if (x->node_id != y->node_id) return x->node_id < y->node_id ? -1 : 1;
    return x->media_id < y->media_id ? -1 : x->media_id > y->media_id;
}

static int cmp_folder(const void *a, const void *b)
{
    const queue_folder *x = a, *y = b;
    return x->id < y->id ? -1 : x->id > y->id;
}

/* Room for one more of size bytes in *v; -1 without. */
static int grow(void *v, size_t n, size_t *cap, size_t size)
{
    if (n < *cap) return 0;
    size_t c = *cap ? *cap * 2 : 256;
    void *p = realloc(*(void **)v, c * size);
    if (!p) return -1;
    memcpy(v, &p, sizeof(p));
    *cap = c;
    return 0;
}

static int any_row(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

/* Some drive has yet to get files of the kind. sealed: a folder is set to
 * be encrypted, so a plain copy may not be enough. */
static int some_drive_wants(void *ctx, const bd_facts *t, const bd_held *h)
{
    const bd_pass *w = bd_facts_drives(t);
    if (!h->active || h->f.deleted || !h->f.current || h->f.behind) return 0; /* behind: what is on this PC is older */
    for (int i = 0; i < bd_pass_drives(w); i++) {
        bd_drive_part p = bd_held_on(t, h, bd_pass_drive_at(w, i)->id);
        if (!p.good || (*(const int *)ctx && !p.sealed)) return 1;
    }
    return 0;
}

static int read_files(bd_catalog *cat, bd_queue *q, int sealed, int starred)
{
    bd_target t;
    bd_target_get(cat, &t);
    sqlite3_stmt *s = NULL;
    char *kinds = bd_kinds_json(q->facts, some_drive_wants, &sealed);
    char *sql = bd_sprintf("SELECT n.id, COALESCE(n.parent_id,0), n.kind, n.size, " BD_SQL_HOLES("n", "n.size") ", %s, %s"
                           " FROM json_each(?1) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value",
                           sealed ? BD_SQL_MARKED("encrypt_paths", "n") : "0", starred ? BD_SQL_MARKED("stars", "n") : "0");
    int rc = kinds && sql && sqlite3_prepare_v2(cat->db, sql, -1, &s, NULL) == SQLITE_OK ? 0 : -1;
    size_t cap = 0;
    if (rc == 0) sqlite3_bind_text(s, 1, kinds, -1, SQLITE_STATIC);
    int64_t reads = cat->reads_failed, last = -1;
    const bd_held *h = NULL;
    while (rc == 0 && bd_row(cat, s)) {
        int64_t kind = sqlite3_column_int64(s, 2);
        if (kind != last) h = bd_held_get(q->facts, last = kind);
        if (!h || grow(&q->v, q->n, &cap, sizeof(*q->v)) != 0) { rc = -1; break; }
        queue_file *f = &q->v[q->n++];
        memset(f, 0, sizeof(*f));
        f->node_id = sqlite3_column_int64(s, 0);
        f->folder = sqlite3_column_int64(s, 1);
        f->kind = (uint32_t)(h - bd_facts_at(q->facts, 0));
        f->size = sqlite3_column_int64(s, 3);
        f->holes = sqlite3_column_int64(s, 4);
        f->enc = sqlite3_column_int(s, 5) != 0;
        f->star = sqlite3_column_int(s, 6) != 0;
        f->rank = (unsigned char)((f->star ? 0 : 4) + (h->f.copies_counted >= t.copies ? 2 : 0) + (h->f.copies_counted > 0 ? 1 : 0));
    }
    if (cat->reads_failed != reads) rc = -1;
    sqlite3_finalize(s);
    s = NULL;
    free(sql);
    if (rc == 0 && q->n) qsort(q->v, q->n, sizeof(*q->v), cmp_file);
    if (rc == 0 && sealed) {
        cap = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT n.id, c.media_id FROM json_each(?1) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value"
                                        " CROSS JOIN copies c ON c.version_id=n.current_version_id WHERE c.state='ok' AND " SQL_PLAIN_NOT_ENOUGH("c", "n"),
                               -1, &s, NULL) != SQLITE_OK)
            rc = -1;
        if (rc == 0) sqlite3_bind_text(s, 1, kinds, -1, SQLITE_STATIC);
        while (rc == 0 && bd_row(cat, s)) {
            if (grow(&q->plain, q->n_plain, &cap, sizeof(*q->plain)) != 0) { rc = -1; break; }
            q->plain[q->n_plain].node_id = sqlite3_column_int64(s, 0);
            q->plain[q->n_plain++].media_id = sqlite3_column_int64(s, 1);
        }
        if (cat->reads_failed != reads) rc = -1;
        sqlite3_finalize(s);
        if (q->n_plain) qsort(q->plain, q->n_plain, sizeof(*q->plain), cmp_plain);
    }
    free(kinds);
    return rc;
}

static bd_queue *queue_get(bd_catalog *cat)
{
    bd_db_lock(cat);
    bd_facts *t = bd_facts_get(cat); /* first: it settles what changed */
    int64_t key = bd_memo_key(cat);
    bd_queue *q = cat->queue && cat->queue->key == key ? cat->queue : NULL;
    if (q) {
        bd_facts_done(cat, t);
    } else if (t) {
        bd_queue_forget(cat);
        if ((q = calloc(1, sizeof(*q))) != NULL) {
            q->users = 1;
            q->key = key;
            q->facts = t;
            if (read_files(cat, q, any_row(cat, "SELECT 1 FROM encrypt_paths LIMIT 1"), any_row(cat, "SELECT 1 FROM stars LIMIT 1")) != 0) {
                queue_free(cat, q);
                q = NULL;
            }
            cat->queue = q;
        } else {
            bd_facts_done(cat, t);
        }
    }
    if (q) q->users++;
    bd_db_unlock(cat);
    return q;
}

/* ---- the folders, for the room that new ones take ------------------------ */

static size_t folder_at(const bd_queue *q, int64_t id)
{
    queue_folder key = {id, 0};
    const queue_folder *f = id && q->n_folders ? bsearch(&key, q->folders, q->n_folders, sizeof(key), cmp_folder) : NULL;
    return f ? (size_t)(f - q->folders) + 1 : 0;
}

static int read_folders(bd_catalog *cat, bd_queue *q)
{
    if (q->folders_read) return q->folders_read > 0 ? 0 : -1;
    q->folders_read = -1;
    sqlite3_stmt *s;
    int64_t reads = cat->reads_failed, *up = NULL;
    size_t cap = 0, cap_up = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, COALESCE(parent_id,0) FROM nodes WHERE is_dir<>0 ORDER BY id", -1, &s, NULL) != SQLITE_OK) return -1;
    int rc = 0;
    while (rc == 0 && bd_row(cat, s)) {
        if (grow(&q->folders, q->n_folders, &cap, sizeof(*q->folders)) != 0 || grow(&up, q->n_folders, &cap_up, sizeof(*up)) != 0) { rc = -1; break; }
        up[q->n_folders] = sqlite3_column_int64(s, 1);
        q->folders[q->n_folders].up = 0;
        q->folders[q->n_folders++].id = sqlite3_column_int64(s, 0);
    }
    sqlite3_finalize(s);
    for (size_t i = 0; rc == 0 && i < q->n_folders; i++) q->folders[i].up = folder_at(q, up[i]);
    free(up);
    cap = 0;
    if (rc == 0 && sqlite3_prepare_v2(cat->db, "SELECT DISTINCT parent_id, kind FROM nodes WHERE is_dir=0 AND parent_id IS NOT NULL AND kind IS NOT NULL",
                                      -1, &s, NULL) == SQLITE_OK) {
        while (rc == 0 && bd_row(cat, s)) {
            const bd_held *h = bd_held_get(q->facts, sqlite3_column_int64(s, 1));
            size_t f = folder_at(q, sqlite3_column_int64(s, 0));
            if (!h || !f) continue;
            if (grow(&q->in, q->n_in, &cap, sizeof(*q->in)) != 0) { rc = -1; break; }
            q->in[q->n_in].folder = f - 1;
            q->in[q->n_in++].kind = (uint32_t)(h - bd_facts_at(q->facts, 0));
        }
        sqlite3_finalize(s);
    } else {
        rc = -1;
    }
    if (rc != 0 || cat->reads_failed != reads) return -1;
    for (size_t i = 0; i < q->n; i++) q->v[i].folder = (int64_t)folder_at(q, q->v[i].folder);
    q->folders_read = 1;
    return 0;
}

/* The folders a drive has: those with a good copy of some file in them, and
 * so those above. NULL without memory. */
static unsigned char *folders_there(const bd_queue *q, int drive)
{
    unsigned char *there = calloc(q->n_folders + 1, 1);
    if (!there) return NULL;
    size_t kinds = bd_facts_count(q->facts);
    unsigned char *has = calloc(kinds + 1, 1);
    if (!has) { free(there); return NULL; }
    for (size_t i = 0; i < kinds; i++) {
        const bd_pass_file *f = &bd_facts_at(q->facts, i)->f;
        for (int k = 0; k < f->n_copies && !has[i]; k++) has[i] = f->copies[k].ok && f->copies[k].drive == drive;
    }
    for (size_t i = 0; i < q->n_in; i++)
        if (has[q->in[i].kind]) there[q->in[i].folder] = 1;
    free(has);
    return there;
}

/* The room the new folders above a file's copy take; make: they are there
 * from now on. */
static int64_t folders_room(const bd_queue *q, unsigned char *there, size_t folder, int64_t unit, int make)
{
    int64_t room = 0;
    for (; folder && !there[folder - 1]; folder = q->folders[folder - 1].up) {
        if (make) there[folder - 1] = 1;
        room += unit;
    }
    return room;
}

/* ---- one drive ------------------------------------------------------------ */

/* What a drive has of a kind, for each file of it. */
typedef struct {
    unsigned char wants, good, again, any, held;
    unsigned char gains; /* one more copy that counts of a file short of them */
} kind_on;

/* source_id: only that root (0: all); short_of: files short of the goal are
 * those of this root (0: of all). NULL when it cannot be worked out. */
static kind_on *kinds_on(bd_catalog *cat, const bd_queue *q, int64_t media_id, int64_t source_id, int64_t short_of)
{
    bd_target t;
    bd_target_get(cat, &t);
    int64_t *out = NULL, n_out = bd_roots_left_out_ids(cat, source_id, &out);
    if (n_out < 0) return NULL;
    size_t n = bd_facts_count(q->facts);
    kind_on *v = calloc(n + 1, sizeof(*v));
    const bd_pass *w = bd_facts_drives(q->facts);
    int d = bd_pass_drive_index(w, media_id);
    const bd_pass_drive *on = d >= 0 ? bd_pass_drive_at(w, d) : NULL;
    int sealed = q->n_plain > 0;
    for (size_t i = 0; v && i < n; i++) {
        const bd_held *h = bd_facts_at(q->facts, i);
        int out_of = !h->active || h->f.deleted || !h->f.current || h->f.behind || (source_id && h->source_id != source_id);
        for (int64_t k = 0; k < n_out && !out_of; k++) out_of = out[k] == h->source_id;
        if (out_of) continue;
        bd_drive_part p = bd_held_on(q->facts, h, media_id);
        v[i].good = p.good;
        v[i].again = p.bad;
        v[i].any = p.any;
        v[i].held = h->f.cur_held != 0;
        v[i].wants = !p.good || (sealed && !p.sealed);
        if (!on || on->off || h->f.copies_counted >= t.copies || h->f.unread || h->f.online == 2 || (short_of && h->source_id != short_of) ||
            bd_pass_same_disk(w, media_id, h->source_id))
            continue;
        int here = 0;
        for (int k = 0; k < h->f.n_copies && !here; k++) {
            const bd_pass_copy *c = &h->f.copies[k];
            here = c->version_id == h->f.current && bd_pass_counts(w, &h->f, c) && bd_pass_drive_at(w, c->drive)->disk == on->disk;
        }
        v[i].gains = !here;
    }
    free(out);
    return v;
}

/* Does the drive get the file: it has no good copy of its contents now, or
 * only a plain one that is not enough; an extra place only starred files. */
static int takes(const bd_queue *q, const kind_on *k, const queue_file *f, int64_t media_id, int place)
{
    if (!k->wants || (place && !f->star)) return 0;
    if (!k->good) return 1;
    plain_copy key = {f->node_id, media_id};
    return f->enc && bsearch(&key, q->plain, q->n_plain, sizeof(key), cmp_plain) != NULL;
}

static int is_place(const bd_queue *q, int64_t media_id)
{
    int d = bd_pass_drive_index(bd_facts_drives(q->facts), media_id);
    return d >= 0 && bd_pass_drive_at(bd_facts_drives(q->facts), d)->secondary;
}

/* A sealed copy is a little bigger than the file. */
static int64_t seal_bytes(int64_t size) { return size / 1024 + 4096; }

int bd_queue_count(bd_catalog *cat, int64_t media_id, int64_t source_id, const bd_queue_drive *d, bd_queue_sum *s)
{
    memset(s, 0, sizeof(*s));
    s->smallest = -1;
    bd_queue *q = queue_get(cat);
    kind_on *on = q ? kinds_on(cat, q, media_id, source_id, 0) : NULL;
    int place = q && is_place(q, media_id);
    for (size_t i = 0; on && i < q->n; i++) {
        const queue_file *f = &q->v[i];
        const kind_on *k = &on[f->kind];
        if (!takes(q, k, f, media_id, place)) continue;
        int seal = d->sealed || f->enc;
        int64_t sealed = f->size + (seal ? seal_bytes(f->size) : 0), stored = !seal && d->keeps_holes ? f->size - f->holes : sealed;
        int big = d->max_file >= 0 && sealed > d->max_file;
        s->files++;
        s->bytes += f->size;
        if (k->good) s->to_encrypt++;
        else if (k->again) s->again++;
        else if (k->any) s->changed++;
        if (k->held) s->held++;
        if (f->enc) { s->enc_files++; s->enc_bytes += f->size; }
        if (big) {
            s->big_files++;
            s->big_bytes += f->size;
            if (f->enc) { s->big_enc_files++; s->big_enc_bytes += f->size; }
            continue;
        }
        if (!seal && d->keeps_holes) s->holes += f->holes;
        s->slack += (stored + d->cluster - 1) / d->cluster * d->cluster - stored;
        if (s->smallest < 0 || stored < s->smallest) s->smallest = stored;
    }
    int ok = on != NULL;
    free(on);
    if (q) queue_done(cat, q);
    return ok ? 0 : -1;
}

int bd_queue_fit(bd_catalog *cat, int64_t media_id, int64_t short_of, const bd_queue_drive *d, int64_t room, int none, int64_t folder_unit,
                 bd_backup_fit_info *out, bd_wont_fit_fn fn, void *ctx)
{
    bd_queue *q = queue_get(cat);
    kind_on *on = q ? kinds_on(cat, q, media_id, 0, short_of) : NULL;
    unsigned char *there = NULL;
    int place = q && is_place(q, media_id), ok = on != NULL, drive = q ? bd_pass_drive_index(bd_facts_drives(q->facts), media_id) : -1;
    if (room < 0 || none) folder_unit = 0; /* the room is not weighed */
    /* Twice at most: with room for all of it and every folder there is,
     * which folders are there need not be known. */
    for (int look = 0; ok && look < 2; look++) {
        int64_t left = room;
        int stopped = 0, late = 0;
        memset(out, 0, sizeof(*out));
        for (size_t i = 0; i < q->n && !stopped; i++) {
            const queue_file *f = &q->v[i];
            const kind_on *k = &on[f->kind];
            if (!takes(q, k, f, media_id, place)) continue;
            int seal = d->sealed || f->enc, gains = k->gains;
            int64_t sealed = f->size + (seal ? seal_bytes(f->size) : 0), holes = !seal && d->keeps_holes ? f->holes : 0, need = sealed - holes;
            int big = d->max_file >= 0 && sealed > d->max_file;
            if (need < 0) need = 0;
            if (d->cluster > 1 && need > 0) need = (need + d->cluster - 1) / d->cluster * d->cluster;
            out->files_short += gains;
            if (there && !none && !big && room >= 0 && need <= left) need += folders_room(q, there, (size_t)f->folder, folder_unit, 0);
            if (none || big || (room >= 0 && need > left)) {
                late |= !none && !big;
                if (fn && (look || !folder_unit) && fn(ctx, f->node_id, 0)) stopped = 1;
                continue;
            }
            if (room >= 0) {
                left -= need;
                if (there) folders_room(q, there, (size_t)f->folder, folder_unit, 1);
            }
            out->files_fit++;
            out->bytes_fit += f->size;
            out->files_short_fit += gains;
            if (gains) out->holes_short += holes;
        }
        if (look || !folder_unit) break;
        if (!fn && !late && left >= bd_folders_all(cat) * folder_unit) break;
        bd_db_lock(cat);
        ok = read_folders(cat, q) == 0 && (there = folders_there(q, drive)) != NULL;
        bd_db_unlock(cat);
    }
    free(there);
    free(on);
    if (q) queue_done(cat, q);
    return ok ? 0 : -1;
}

/* How many folders the roots have. */
int64_t bd_folders_all(bd_catalog *cat)
{
    size_t size;
    int64_t n = 0;
    bd_db_lock(cat);
    const int64_t *kept = bd_memo_get(cat, "folders", 0, 0, &size);
    if (kept) {
        n = *kept;
    } else {
        sqlite3_stmt *q;
        int64_t key = bd_memo_key(cat);
        if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes WHERE is_dir=1 AND deleted=0", -1, &q, NULL) == SQLITE_OK) {
            if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
            sqlite3_finalize(q);
            bd_memo_put(cat, "folders", 0, 0, key, &n, sizeof(n));
        }
    }
    bd_db_unlock(cat);
    return n;
}
