/* Read-only queries behind the ghost tree. "Connected" means the drive was
 * passed to bd_media_connect in this session (temp.connected). */
#include "disks.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int bd_row(bd_catalog *cat, sqlite3_stmt *q)
{
    int rc = sqlite3_step(q);
    if (rc == SQLITE_ROW) return 1;
    if (rc != SQLITE_DONE && cat) {
        char err[sizeof(cat->err)];
        int fe = cat->fail_errno;
        memcpy(err, cat->err, sizeof(err));
        bd_fail_db(cat, "read the database");
        memcpy(cat->read_err, cat->err, sizeof(cat->read_err) - 1);
        cat->read_err[sizeof(cat->read_err) - 1] = '\0';
        cat->read_errno = cat->fail_errno;
        memcpy(cat->err, err, sizeof(err)); /* told by bd_rows_ok */
        cat->fail_errno = fe;
        cat->reads_failed++;
    }
    return 0;
}

bd_status bd_rows_ok(bd_catalog *cat, int64_t before, bd_status s)
{
    if (s != BD_OK || cat->reads_failed == before) return s;
    bd_fail(cat, BD_ERR_DB, "%s", cat->read_err);
    cat->fail_errno = cat->read_errno; /* a full disk is no fault in BRODALF */
    return BD_ERR_DB;
}

bd_status bd_rows_failed(bd_catalog *cat, int64_t before, const char *what)
{
    bd_status s = bd_rows_ok(cat, before, BD_OK);
    return s != BD_OK ? s : bd_fail_db(cat, what);
}

const char *bd_catalog_read_failed(const bd_catalog *cat)
{
    return cat && cat->reads_failed ? cat->read_err : NULL;
}

/* A folder the last scan could not list: what is in it now is not known,
 * so it is never "available" whole. */
static bd_node_state unlisted_state(bd_node_state st, int64_t total)
{
    return st != BD_STATE_AVAILABLE ? st : total ? BD_STATE_PARTIAL : BD_STATE_NO_COPY;
}
/* Names, with sep between them (", "), built up one at a time. */
typedef struct { char *p; size_t len, cap; } name_list;

static void names_add_sep(name_list *l, const char *name, const char *sep)
{
    if (!name) return;
    size_t add = strlen(name) + 2;
    if (l->len + add + 1 > l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        while (cap < l->len + add + 1) cap *= 2;
        char *p = realloc(l->p, cap);
        if (!p) return;
        l->p = p;
        l->cap = cap;
    }
    if (l->len) {
        memcpy(l->p + l->len, sep, 2);
        l->len += 2;
    }
    memcpy(l->p + l->len, name, strlen(name));
    l->len += strlen(name);
    l->p[l->len] = 0;
}

static void names_add(name_list *l, const char *name)
{
    names_add_sep(l, name, ", ");
}

/* The drives that hold part of a folder, and those of them plugged in, by
 * name. The strings are "" when there is none; free both. A drive marked
 * lost or broken, or that looks wiped, is named only while it is plugged in
 * (a restore reads from it then). */
static int drive_named(const bd_pass_drive *d)
{
    return !d->gone || d->connected;
}

/* Another disk of a drive (otherdisk.c) is named only where that tells something:
 * no drive holds it, or none that is plugged in, and that disk is. */
static int other_told(const bd_pass_drive *d, int drives, int drives_plugged)
{
    return !d->other || !drives || (d->connected && !drives_plugged);
}

static void drives_under(const bd_pass *w, const bd_folder_sum *f, int with_deleted, char **all, char **plugged)
{
    name_list a = {NULL, 0, 0}, p = {NULL, 0, 0};
    int drives = 0, there = 0;
    for (int i = 0; f && i < bd_pass_drives(w); i++) {
        const bd_pass_drive *d = bd_pass_drive_at(w, i);
        if (d->other || !drive_named(d) || !bd_sum_holds(f, i, with_deleted)) continue;
        drives = 1;
        there |= d->connected;
    }
    for (int i = 0; f && i < bd_pass_drives(w); i++) {
        const bd_pass_drive *d = bd_pass_drive_at(w, i);
        if (!drive_named(d) || !bd_sum_holds(f, i, with_deleted) || !other_told(d, drives, there)) continue;
        names_add(&a, d->label);
        if (d->connected) names_add(&p, d->label);
    }
    *all = a.p ? a.p : bd_strdup("");
    *plugged = p.p ? p.p : bd_strdup("");
}

static int oldest_scan_cb(void *ctx, const bd_source_info *s)
{
    int64_t *oldest = ctx;
    if (s->active && !s->missing && s->last_scan_ms > 0 && (!*oldest || s->last_scan_ms < *oldest)) *oldest = s->last_scan_ms;
    return 0;
}

int64_t bd_oldest_scan_ms(bd_catalog *cat)
{
    int64_t oldest = 0;
    return cat && bd_list_source_rows(cat, oldest_scan_cb, &oldest) == BD_OK ? oldest : 0;
}

/* The drive to plug in for a folder's files, the oldest: one marked
 * lost, or wiped, only when no other holds any of it. */
static const char *drive_to_plug_in(const bd_pass *w, const bd_folder_sum *f)
{
    for (int named = 2; f && named >= 0; named--) { /* 2: no other disk of a drive either */
        const bd_pass_drive *first = NULL;
        for (int i = 0; i < bd_pass_drives(w); i++) {
            const bd_pass_drive *d = bd_pass_drive_at(w, i);
            if (!d->secondary && (!named || drive_named(d)) && (named < 2 || !d->other) && bd_sum_holds(f, i, 0) && (!first || d->id < first->id)) first = d;
        }
        if (first) return first->label;
    }
    return NULL;
}

/* The sums of the folders of a root, and of the whole of it, kept from
 * before or made now; bd_sums_free them. Under the database's lock. */
static bd_sums *sums_of(bd_facts *t, bd_catalog *cat, int64_t source_id)
{
    bd_sums *s = bd_sums_kept(cat, source_id);
    if (s) return s;
    int64_t key = bd_memo_key(cat);
    s = bd_sums_make(cat, t, source_id, NULL);
    if (s) bd_sums_keep(cat, source_id, key, s);
    return s;
}

static bd_status list_sources(bd_catalog *cat, int counts, bd_source_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT s.id, s.name, s.path, s.active,"
                           " EXISTS(SELECT 1 FROM temp.missing_sources ms WHERE ms.source_id=s.id),"
                           " COALESCE(s.last_scan_ms,0),"
                           " COALESCE((SELECT ms.files_gone FROM temp.missing_sources ms WHERE ms.source_id=s.id),0),"
                           " EXISTS(SELECT 1 FROM settings st WHERE st.key='wait_disk.'||s.id),"
                           " CASE WHEN s.active=0 THEN COALESCE(s.stopped_ms,0) ELSE 0 END,"
                           " CASE WHEN NOT ?1 AND (s.active=0 OR EXISTS(SELECT 1 FROM temp.missing_sources ms WHERE ms.source_id=s.id))"
                           "  THEN (SELECT COALESCE(SUM(k.files),0) FROM kinds k WHERE k.source_id=s.id AND (k.situation&1)=0) ELSE 0 END,"
                           " COALESCE((SELECT ms.files_new FROM temp.missing_sources ms WHERE ms.source_id=s.id),0)"
                           " FROM sources s ORDER BY s.name COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list sources");
    sqlite3_bind_int(q, 1, counts);
    bd_facts *t = counts ? bd_facts_get(cat) : NULL;
    const bd_pass *w = t ? bd_facts_drives(t) : NULL;
    if (counts && !t) {
        sqlite3_finalize(q);
        return bd_rows_failed(cat, reads, "list sources");
    }
    bd_status st = BD_OK;
    while (bd_row(cat, q)) {
        bd_source_info info;
        memset(&info, 0, sizeof(info));
        info.source_id = sqlite3_column_int64(q, 0);
        info.name = (const char *)sqlite3_column_text(q, 1);
        info.path = (const char *)sqlite3_column_text(q, 2);
        info.active = sqlite3_column_int(q, 3);
        info.missing = sqlite3_column_int(q, 4);
        info.last_scan_ms = sqlite3_column_int64(q, 5);
        info.files_gone = sqlite3_column_int64(q, 6);
        info.wait_for_disk = sqlite3_column_int(q, 7);
        info.stopped_ms = sqlite3_column_int64(q, 8);
        info.files_total = sqlite3_column_int64(q, 9);
        info.files_new_there = sqlite3_column_int64(q, 10);
        if (info.missing && info.wait_for_disk && info.path) {
            bd_stat_t sb;
            info.disk_there = !(bd_stat(info.path, &sb) == 0 && sb.is_dir) && bd_root_disk_there(cat, info.source_id, info.path);
        }
        if (info.active && bd_source_other_disk(cat, info.source_id)) info.missing = info.other_disk = 1;
        info.state = BD_STATE_NO_COPY;
        info.copies_on = info.copies_on_plugged = "";
        char *all = NULL, *plugged = NULL;
        if (counts) {
            bd_folder_sum all_of, *f = &all_of;
            if (bd_root_sum(t, info.source_id, f) != 0) {
                st = bd_rows_failed(cat, reads, "count the files of a backup root");
            } else {
                /* files_available: what a restore gives now; the state goes
                 * by the files whose newest version is plugged in (U130). */
                info.files_total = f->files;
                info.files_available = f->available;
                info.files_older_only = f->older_only;
                info.files_backed_up = f->backed_up;
                info.files_not_counted = f->as[BD_STATE_NOT_COUNTED];
                info.bytes_total = f->bytes;
                info.state = bd_state_of_folder(f);
                drives_under(w, f, 0, &all, &plugged);
                if (info.state == BD_STATE_OFFLINE || (info.state == BD_STATE_NOT_COUNTED && plugged && !*plugged))
                    info.offline_media_label = drive_to_plug_in(w, f);
                info.copies_on = all ? all : "";
                info.copies_on_plugged = plugged ? plugged : "";
            }
            free(all_of.on);
        }
        int stop = st != BD_OK || fn(ctx, &info);
        free(all);
        free(plugged);
        if (stop) break;
    }
    bd_facts_done(cat, t);
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, st);
}

bd_status bd_list_sources(bd_catalog *cat, bd_source_fn fn, void *ctx)
{
    return list_sources(cat, 1, fn, ctx);
}

bd_status bd_list_source_rows(bd_catalog *cat, bd_source_fn fn, void *ctx)
{
    return list_sources(cat, 0, fn, ctx);
}

/* ---- the tree ------------------------------------------------------------ */

struct bd_tree {
    bd_catalog *cat;
    int64_t source_id;
    int whole;      /* every folder will be asked for */
    int subfolders; /* count them */
    bd_facts *facts;
    sqlite3_stmt *q;
    bd_sums *sums; /* as facts were */
    /* What a line of the skip lists left out at the last scan
     * (left_out_items), by the folder it is in; read once. */
    struct left_item { char *dir, *name, *rel; int is_dir; } *left;
    size_t n_left;
    int left_read;
};

/* ---- what is left out --------------------------------------------------- */

/* A folder that a skip rule leaves out is not looked into, so the database has
 * a row of it only from before the rule began, if any: the scan keeps which
 * there are. They are shown where they are, as left out. */
static int cmp_left(const void *a, const void *b)
{
    const struct left_item *x = a, *y = b;
    int d = strcmp(x->dir, y->dir);
    return d ? d : strcmp(x->name, y->name);
}

static void left_read(bd_tree *t)
{
    sqlite3_stmt *q;
    size_t cap = 0;
    t->left_read = 1;
    if (sqlite3_prepare_v2(t->cat->db, "SELECT rel_path, is_dir FROM left_out_items WHERE source_id=?1 AND rel_path IS NOT NULL", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, t->source_id);
    while (bd_row(t->cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 0);
        if (t->n_left == cap) {
            size_t c = cap ? cap * 2 : 16;
            struct left_item *more = realloc(t->left, c * sizeof(*more));
            if (!more) break;
            t->left = more;
            cap = c;
        }
        struct left_item *x = &t->left[t->n_left];
        x->dir = bd_rel_dirname(rel);
        x->name = bd_strdup(bd_rel_basename(rel));
        x->rel = bd_strdup(rel);
        x->is_dir = sqlite3_column_int(q, 1);
        t->n_left++;
        if (!x->dir || !x->name || !x->rel) {
            t->n_left--;
            free(x->dir);
            free(x->name);
            free(x->rel);
            break;
        }
    }
    sqlite3_finalize(q);
    if (t->n_left) qsort(t->left, t->n_left, sizeof(*t->left), cmp_left);
}

/* The first of them in folder dir. */
static size_t left_first(const bd_tree *t, const char *dir)
{
    size_t lo = 0, hi = t->n_left;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (strcmp(t->left[mid].dir, dir) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static int same_place(const char *a, const char *b)
{
    if (strcmp(a, b) == 0) return 1;
    if (strlen(a) != strlen(b)) return 0;
    char *x = bd_path_key(a), *y = bd_path_key(b); /* where names ignore case */
    int same = x && y && strcmp(x, y) == 0;
    free(x);
    free(y);
    return same;
}

/* No row of the database: below 0, and the same each time. */
static int64_t left_id(const char *rel)
{
    char key[33];
    bd_text_key(rel, key);
    key[15] = '\0';
    return -(int64_t)strtoull(key, NULL, 16) - 1;
}

/* Those in the folder parent_node_id, in out. */
static bd_status left_in(bd_tree *t, int64_t parent_node_id, bd_tree_list *out, size_t cap)
{
    sqlite3_stmt *q;
    char *dir = NULL;
    if (!t->left_read) left_read(t);
    if (!t->n_left) return BD_OK;
    if (!parent_node_id) {
        dir = bd_strdup("");
    } else if (sqlite3_prepare_v2(t->cat->db, "SELECT rel_path FROM nodes WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, parent_node_id);
        if (sqlite3_step(q) == SQLITE_ROW) dir = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    if (!dir) return BD_OK;
    for (size_t i = left_first(t, dir), had = out->n; i < t->n_left && strcmp(t->left[i].dir, dir) == 0; i++) {
        const struct left_item *x = &t->left[i];
        size_t at = 0; /* its row from before */
        while (at < had && (!out->v[at].is_dir != !x->is_dir || !same_place(out->v[at].rel_path, x->rel))) at++;
        if (at < had) {
            if (out->v[at].state == BD_STATE_DELETED) out->v[at].left_out = 1;
            continue;
        }
        if (out->n == cap) {
            cap = cap ? cap * 2 : 32;
            bd_node_info *p = realloc(out->v, cap * sizeof(*p));
            if (!p) {
                free(dir);
                return bd_fail(t->cat, BD_ERR_NOMEM, "out of memory");
            }
            out->v = p;
        }
        bd_node_info *n = &out->v[out->n++];
        memset(n, 0, sizeof(*n));
        n->node_id = left_id(x->rel);
        n->source_id = t->source_id;
        n->is_dir = x->is_dir;
        n->name = bd_strdup(x->name);
        n->rel_path = bd_strdup(x->rel);
        n->state = BD_STATE_DELETED;
        n->left_out = 1;
        n->data_bytes = -1;
        n->copies_on = bd_strdup("");
        n->copies_on_plugged = bd_strdup("");
        n->older_on = bd_strdup("");
    }
    free(dir);
    return BD_OK;
}

/* As the rows come: folders first, each by name. */
static int cmp_node(const void *a, const void *b)
{
    const bd_node_info *x = a, *y = b;
    if (!x->is_dir != !y->is_dir) return x->is_dir ? -1 : 1;
    int d = sqlite3_stricmp(x->name ? x->name : "", y->name ? y->name : "");
    return d ? d : x->node_id < y->node_id ? -1 : x->node_id > y->node_id;
}

static bd_status tree_open(bd_catalog *cat, int64_t source_id, int whole, bd_tree **out)
{
    int64_t reads = cat->reads_failed;
    bd_tree *t = calloc(1, sizeof(*t));
    *out = NULL;
    if (!t) return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    t->cat = cat;
    t->source_id = source_id;
    t->whole = whole;
    t->subfolders = !whole;
    t->facts = bd_facts_get(cat);
    if (!t->facts ||
        sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.is_dir, n.name, n.rel_path, n.size, n.deleted, n.mtime_ns, n.left_out, n.kind,"
                           " n.efs, CASE WHEN " BD_SQL_HOLES("n", "n.size") ">0 THEN n.data_bytes ELSE -1 END,"
                           " n.is_dir AND n.unread<>0,"
                           " CASE WHEN ?3 AND n.is_dir THEN (SELECT COUNT(*) FROM nodes d WHERE d.source_id=n.source_id"
                           "   AND d.parent_id=n.id AND d.is_dir=1) ELSE 0 END, n.unread, v.version_no, v.mtime_ns,"
                           " CASE WHEN v.id IS NOT NULL THEN (SELECT COUNT(*) FROM versions a WHERE a.node_id=n.id) ELSE 0 END"
                           " FROM nodes n LEFT JOIN versions v ON v.id=n.current_version_id WHERE n.source_id=?1 AND n.parent_id IS ?2"
                           " ORDER BY n.is_dir DESC, n.name COLLATE NOCASE",
                           -1, &t->q, NULL) != SQLITE_OK) {
        bd_status s = bd_rows_failed(cat, reads, "list folder");
        bd_tree_close(t);
        return s;
    }
    *out = t;
    return BD_OK;
}

bd_status bd_tree_open(bd_catalog *cat, int64_t source_id, bd_tree **out)
{
    return tree_open(cat, source_id, 1, out);
}

void bd_tree_close(bd_tree *t)
{
    if (!t) return;
    for (size_t i = 0; i < t->n_left; i++) {
        free(t->left[i].dir);
        free(t->left[i].name);
        free(t->left[i].rel);
    }
    free(t->left);
    sqlite3_finalize(t->q);
    bd_sums_free(t->sums);
    bd_facts_done(t->cat, t->facts);
    free(t);
}

void bd_tree_list_free(bd_tree_list *l)
{
    for (size_t i = 0; i < l->n; i++) {
        free((char *)l->v[i].name);
        free((char *)l->v[i].rel_path);
        free((char *)l->v[i].copies_on);
        free((char *)l->v[i].copies_on_plugged);
        free((char *)l->v[i].older_on);
    }
    free(l->v);
    l->v = NULL;
    l->n = 0;
}

/* A drive has a good copy of a file (by its kind): which 0 of its contents
 * now, 1 the same on a drive plugged in, 2 of an older version (or of one
 * that changed since and could not be read), 3 of the older version a
 * restore gives. A drive marked lost or wiped only while it is plugged in. */
static int holds_copy(const bd_pass *w, const bd_pass_file *f, int drive, int which)
{
    const bd_pass_drive *d = bd_pass_drive_at(w, drive);
    if (which == 1 ? !d->connected : !drive_named(d)) return 0;
    for (int k = 0; k < f->n_copies; k++) {
        const bd_pass_copy *c = &f->copies[k];
        int now = f->current && BD_OO_KNOWN(f->oo) && c->version_id == f->current;
        if (c->drive == drive && c->ok && now == (which < 2) && (which < 3 || c->version_id == f->restore_version)) return 1;
    }
    return 0;
}

/* The names of those drives, each once, in order. */
static char *drives_of(const bd_pass *w, const bd_pass_file *f, int which)
{
    name_list a = {NULL, 0, 0};
    const char *was = NULL;
    int drives = 0, there = 0;
    for (int i = 0; i < bd_pass_drives(w) && !there; i++) {
        const bd_pass_drive *d = bd_pass_drive_at(w, i);
        if (d->other || !holds_copy(w, f, i, which == 1 ? 0 : which)) continue;
        drives = 1;
        there = d->connected;
    }
    for (int i = 0; i < bd_pass_drives(w); i++) {
        const char *label = bd_pass_drive_at(w, i)->label;
        if (!holds_copy(w, f, i, which) || (was && strcmp(was, label) == 0) || !other_told(bd_pass_drive_at(w, i), drives, there)) continue;
        names_add(&a, label);
        was = label;
    }
    return a.p ? a.p : bd_strdup("");
}

/* The drive to plug in for a file: one that holds the current version, else
 * the version current last; one marked lost, or wiped, only when no other
 * holds any of it. */
static const char *drive_for_file(const bd_pass *w, const bd_pass_file *f)
{
    for (int named = 2; named >= 0; named--) {
        const bd_pass_copy *best = NULL;
        for (int cur = 1; cur >= 0 && !best; cur--)
            for (int k = 0; k < f->n_copies; k++) {
                const bd_pass_copy *c = &f->copies[k];
                if (!c->ok || c->drive < 0 || (cur && (!f->current || c->version_id != f->current))) continue;
                const bd_pass_drive *d = bd_pass_drive_at(w, c->drive);
                if (d->secondary || (named && !drive_named(d)) || (named == 2 && d->other)) continue;
                if (!best || c->seq > best->seq || (c->seq == best->seq && c->version_no > best->version_no)) best = c;
            }
        if (best) return bd_pass_drive_at(w, best->drive)->label;
    }
    return NULL;
}

static void fill_folder(bd_tree *t, bd_node_info *n, int deleted)
{
    const bd_folder_sum *f = t->sums ? bd_sums_find(t->sums, n->rel_path) : NULL;
    if (f) {
        n->files_total = f->files;
        n->files_available = f->available;
        n->files_backed_up = f->backed_up;
        n->files_not_counted = f->as[BD_STATE_NOT_COUNTED];
        n->files_older_only = f->older_only;
        /* Left out by a skip rule, still in its folder: a deleted folder
         * whose deleted files all are (fix check 0.24.0, U142). */
        n->left_out = deleted && f->left_out && f->left_out == f->deleted;
    }
    n->state = deleted ? BD_STATE_DELETED : bd_state_of_folder(f);
    if (n->unread) n->state = unlisted_state(n->state, n->files_total);
    char *all, *plugged;
    drives_under(bd_facts_drives(t->facts), f, deleted, &all, &plugged);
    if (n->state == BD_STATE_OFFLINE || (n->state == BD_STATE_NOT_COUNTED && plugged && !*plugged))
        n->offline_media_label = drive_to_plug_in(bd_facts_drives(t->facts), f);
    n->copies_on = all;
    n->copies_on_plugged = plugged;
    n->older_on = bd_strdup("");
}

static bd_status tree_rows(bd_tree *t, int64_t parent_node_id, bd_tree_list *out, size_t *had)
{
    size_t cap = 0;
    int folders = 0;
    int64_t reads = t->cat->reads_failed;
    /* Something changed since: the tree goes on as things are now. */
    bd_facts *now = bd_facts_get(t->cat);
    if (!now) return bd_rows_failed(t->cat, reads, "list folder");
    if (now != t->facts) {
        bd_sums_free(t->sums);
        t->sums = NULL;
    }
    bd_facts_done(t->cat, t->facts);
    t->facts = now;
    sqlite3_stmt *q = t->q;
    sqlite3_bind_int64(q, 1, t->source_id);
    if (parent_node_id) sqlite3_bind_int64(q, 2, parent_node_id);
    else sqlite3_bind_null(q, 2);
    sqlite3_bind_int(q, 3, t->subfolders);
    bd_status s = BD_OK;
    while (s == BD_OK && bd_row(t->cat, q)) {
        int is_dir = sqlite3_column_int(q, 1), deleted = sqlite3_column_int(q, 5);
        const bd_held *h = is_dir ? NULL : bd_held_get(t->facts, sqlite3_column_int64(q, 8));
        if (!is_dir && !h) { s = bd_fail_db(t->cat, "list folder"); break; }
        if (out->n == cap) {
            size_t c = cap ? cap * 2 : 32;
            bd_node_info *p = realloc(out->v, c * sizeof(*p));
            if (!p) { s = bd_fail(t->cat, BD_ERR_NOMEM, "out of memory"); break; }
            out->v = p;
            *had = cap = c;
        }
        bd_node_info *n = &out->v[out->n++];
        memset(n, 0, sizeof(*n));
        n->node_id = sqlite3_column_int64(q, 0);
        n->source_id = t->source_id;
        n->is_dir = is_dir;
        n->name = bd_strdup((const char *)sqlite3_column_text(q, 2));
        n->rel_path = bd_strdup((const char *)sqlite3_column_text(q, 3));
        n->size = sqlite3_column_int64(q, 4);
        n->version_no = sqlite3_column_int(q, 14);
        n->version_count = sqlite3_column_int(q, 16);
        n->efs = sqlite3_column_int(q, 9);
        n->data_bytes = sqlite3_column_int64(q, 10);
        n->mtime_ns = sqlite3_column_int64(q, is_dir || !sqlite3_column_int64(q, 15) ? 6 : 15);
        if (is_dir) {
            /* The sums come after the rows, once, when there is a folder. */
            folders = 1;
            n->state = deleted ? BD_STATE_DELETED : BD_STATE_NO_COPY;
            n->subfolders = sqlite3_column_int64(q, 12);
            n->unread = !deleted && sqlite3_column_int(q, 11) ? BD_UNREAD_FAILED : 0;
            continue;
        }
        bd_pass_file own;
        const bd_pass_file *f = bd_held_file(t->facts, h, sqlite3_column_int64(q, 0), &own);
        const bd_pass *w = bd_facts_drives(t->facts);
        n->online_only = f->online;
        n->left_out = deleted && sqlite3_column_int(q, 7);
        n->unread = deleted ? (n->left_out && sqlite3_column_int(q, 13) == BD_UNREAD_MISSING ? BD_UNREAD_MISSING : 0) : f->online ? 4 : f->unread || f->behind ? (bd_unread_why)sqlite3_column_int(q, 13) : f->current ? 0 : 1;
        n->state = bd_state_of(f);
        n->copies_on = drives_of(w, f, 0);
        n->copies_on_plugged = drives_of(w, f, 1);
        n->files_backed_up = f->cp > 0;
        n->files_not_counted = n->state == BD_STATE_NOT_COUNTED;
        if (n->state == BD_STATE_OFFLINE || n->state == BD_STATE_CHANGED ||
            (n->state == BD_STATE_NOT_COUNTED && n->copies_on_plugged && !*n->copies_on_plugged))
            n->offline_media_label = drive_for_file(w, f);
        /* The older version a restore gives, or, where another file's copy
         * gives its contents now, any older one. */
        n->older_on = !n->copies_on || !n->copies_on[0] ? drives_of(w, f, f->same ? 2 : 3) : bd_strdup("");
    }
    if (sqlite3_reset(q) != SQLITE_OK && s == BD_OK) s = bd_rows_failed(t->cat, reads, "list folder");
    if (s != BD_OK || !folders) return s;
    if (!t->sums) {
        if (t->whole || !parent_node_id) {
            t->sums = sums_of(t->facts, t->cat, t->source_id);
        } else if (!(t->sums = bd_sums_kept(t->cat, t->source_id))) {
            /* One folder deep in a big root: only what is in it is read. */
            sqlite3_stmt *pq;
            char *under = NULL;
            if (sqlite3_prepare_v2(t->cat->db, "SELECT rel_path FROM nodes WHERE id=?", -1, &pq, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(pq, 1, parent_node_id);
                if (sqlite3_step(pq) == SQLITE_ROW) under = bd_strdup((const char *)sqlite3_column_text(pq, 0));
                sqlite3_finalize(pq);
            }
            t->sums = under ? bd_sums_make(t->cat, t->facts, t->source_id, under) : NULL;
            free(under);
        }
        if (!t->sums) return bd_rows_failed(t->cat, reads, "count folder");
    }
    for (size_t i = 0; i < out->n; i++)
        if (out->v[i].is_dir) fill_folder(t, &out->v[i], out->v[i].state == BD_STATE_DELETED);
    return BD_OK;
}

static bd_status tree_children(bd_tree *t, int64_t parent_node_id, bd_tree_list *out)
{
    size_t cap = 0;
    bd_status s = tree_rows(t, parent_node_id, out, &cap);
    size_t n = out->n;
    if (s == BD_OK) s = left_in(t, parent_node_id, out, cap);
    if (s == BD_OK && out->n > n) qsort(out->v, out->n, sizeof(*out->v), cmp_node);
    /* A folder that holds none but those has something in it to show too. */
    for (size_t i = 0; s == BD_OK && t->subfolders && t->n_left && i < out->n; i++) {
        bd_node_info *f = &out->v[i];
        if (!f->is_dir || f->subfolders || f->node_id < 0) continue;
        for (size_t k = left_first(t, f->rel_path); k < t->n_left && strcmp(t->left[k].dir, f->rel_path) == 0; k++) f->subfolders += t->left[k].is_dir;
    }
    return s;
}

bd_status bd_tree_children(bd_tree *t, int64_t parent_node_id, bd_tree_list *out)
{
    memset(out, 0, sizeof(*out));
    /* One step of the database: a thread that uses it meanwhile waits. */
    bd_db_lock(t->cat);
    bd_status s = tree_children(t, parent_node_id, out);
    bd_db_unlock(t->cat);
    if (s != BD_OK) bd_tree_list_free(out);
    return s;
}

bd_status bd_list_children(bd_catalog *cat, int64_t source_id, int64_t parent_node_id, bd_node_fn fn, void *ctx)
{
    bd_tree *t;
    bd_tree_list l;
    bd_status s = tree_open(cat, source_id, 0, &t);
    if (s != BD_OK) return s;
    s = bd_tree_children(t, parent_node_id, &l);
    for (size_t i = 0; s == BD_OK && i < l.n; i++)
        if (fn(ctx, &l.v[i])) break;
    bd_tree_list_free(&l);
    bd_tree_close(t);
    return s;
}

/* One more that fits rel, in found: 1 when it is another name than out,
 * so that none is meant for sure. A file and a folder of one name (one of
 * them deleted) are one name; the file, which comes first, is meant, as
 * the one with versions. */
static int fits_too(sqlite3_stmt *q, int *found, char **out, int64_t *node_id)
{
    const char *rel = (const char *)sqlite3_column_text(q, 1);
    if (*found && *out && rel && strcmp(*out, rel) == 0) return 0;
    if ((*found)++) {
        free(*out);
        *out = NULL;
        return 1;
    }
    *node_id = sqlite3_column_int64(q, 0);
    *out = bd_strdup(rel);
    return 0;
}

/* rel as the catalog spells it: the same, or, where names ignore case, in
 * other letter case, or in another Unicode form (U218); the one file or
 * folder that fits. NULL if none or more than one does. */
static char *spelled(bd_catalog *cat, int64_t source_id, const char *rel, int64_t *node_id)
{
    sqlite3_stmt *q;
    char *out = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes WHERE source_id=? AND rel_path=? ORDER BY is_dir LIMIT 1", -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        *node_id = sqlite3_column_int64(q, 0);
        out = bd_strdup((const char *)sqlite3_column_text(q, 1));
    }
    sqlite3_finalize(q);
    if (out) return out;
    char *key = bd_path_key(rel);
    if (key && sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes WHERE source_id=? AND rel_fold=? ORDER BY is_dir", -1, &q,
                                  NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, key, -1, SQLITE_STATIC);
        while (bd_row(cat, q))
            if (fits_too(q, &found, &out, node_id)) break;
        sqlite3_finalize(q);
    }
    free(key);
    if (out || found) return out;
    /* Another Unicode form: only a path with letters beyond ASCII can be
     * one, and only paths like that are compared. */
    int high = 0;
    for (const char *c = rel; *c; c++) high |= (unsigned char)*c >= 0x80;
    char *want = high ? bd_nfd(rel) : NULL;
    char *want_key = want ? bd_path_key(want) : NULL;
    if (want && sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes WHERE source_id=?"
                                            " AND length(rel_path)<>length(CAST(rel_path AS BLOB)) ORDER BY is_dir", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        while (bd_row(cat, q)) {
            char *have = bd_nfd((const char *)sqlite3_column_text(q, 1));
            char *have_key = have && want_key ? bd_path_key(have) : NULL;
            int same = have && (want_key ? have_key && strcmp(have_key, want_key) == 0 : strcmp(have, want) == 0);
            free(have);
            free(have_key);
            if (same && fits_too(q, &found, &out, node_id)) break;
        }
        sqlite3_finalize(q);
    }
    free(want);
    free(want_key);
    return out;
}

/* The path with the \n, \t, \r and \xNN the command line prints for a
 * control character in a name, and the \uD83D it prints for half an emoji,
 * read back as that character, or NULL when it holds none (what was left of
 * critique 0.25.0, 46). */
static char *shown_back(const char *shown)
{
    char *out = bd_strdup(shown ? shown : "");
    if (!out) return NULL;
    size_t o = 0;
    int found = 0;
    for (const char *p = shown ? shown : ""; *p; p++) {
        int c = -1, skip = 1;
        if (*p == '\\') {
            c = p[1] == 'n' ? '\n' : p[1] == 't' ? '\t' : p[1] == 'r' ? '\r' : -1;
            unsigned v = 0;
            if (p[1] == 'x' && isxdigit((unsigned char)p[2]) && isxdigit((unsigned char)p[3]) && sscanf(p + 2, "%2x", &v) == 1 &&
                v > 0 && (v < 0x20 || v == 0x7f)) {
                c = (int)v;
                skip = 3;
            }
            if (p[1] == 'u' && toupper((unsigned char)p[2]) == 'D' && isxdigit((unsigned char)p[3]) && isxdigit((unsigned char)p[4]) &&
                isxdigit((unsigned char)p[5]) && sscanf(p + 2, "%4x", &v) == 1 && v >= 0xD800) {
                out[o++] = (char)0xED;
                out[o++] = (char)(0x80 | ((v >> 6) & 0x3F));
                out[o++] = (char)(0x80 | (v & 0x3F));
                p += 5;
                found = 1;
                continue;
            }
        }
        out[o++] = c >= 0 ? (char)c : *p;
        if (c >= 0) { p += skip; found = 1; }
    }
    out[o] = '\0';
    if (found) return out;
    free(out);
    return NULL;
}

char *bd_node_spelling(bd_catalog *cat, int64_t source_id, const char *rel_path)
{
    char *rel = bd_strdup(rel_path ? rel_path : "");
    if (!rel) return NULL;
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    char *start = rel;
    while (*start == '/') start++;
    size_t len = strlen(start);
    while (len > 0 && start[len - 1] == '/') start[--len] = '\0';
    int64_t id = 0;
    char *out = *start ? spelled(cat, source_id, start, &id) : NULL;
    free(rel);
    /* As it is typed first: on Windows \\ parts folders. */
    char *back = out ? NULL : shown_back(rel_path);
    if (back) out = bd_node_spelling(cat, source_id, back);
    free(back);
    return out;
}

char *bd_moved_to(bd_catalog *cat, int64_t source_id, const char *rel_path, int64_t *node_id, int64_t *moved_ms)
{
    if (node_id) *node_id = 0;
    if (moved_ms) *moved_ms = 0;
    char *rel = bd_strdup(rel_path ? rel_path : "");
    if (!rel) return NULL;
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    char *start = rel;
    while (*start == '/') start++;
    size_t len = strlen(start);
    while (len > 0 && start[len - 1] == '/') start[--len] = '\0';
    char *was = NULL;
    if (*start && source_id) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT name||'/'||?2 FROM sources WHERE id=?1", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, source_id);
            sqlite3_bind_text(q, 2, start, -1, SQLITE_STATIC);
            if (sqlite3_step(q) == SQLITE_ROW) was = bd_strdup((const char *)sqlite3_column_text(q, 0));
            sqlite3_finalize(q);
        }
    } else if (*start) {
        was = bd_strdup(start);
    }
    free(rel);
    if (!was) return NULL;
    /* The file itself, or the files under a folder: where they are now,
     * less what follows the folder in their old place. A file still there
     * comes first. Any name a file had before, not only the last
     * (past, U183). */
    char *out = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT CASE WHEN k.rest='' THEN n.id ELSE 0 END, s.name||'/'||substr(n.rel_path, 1, length(n.rel_path)-length(k.rest)),"
                           " COALESCE(" BD_SQL_JOB_MS("k.to_job") ",0)"
                           " FROM (SELECT p.node_id, p.to_job, p.source_id, p.rel_path, substr(p.rel_path, length(w.rel)+1) AS rest"
                           "   FROM (SELECT id, substr(?1, length(name)+2) AS rel FROM sources WHERE substr(?1, 1, length(name)+1)=name||'/') w"
                           "   CROSS JOIN past p ON p.source_id=w.id AND p.rel_path IS NOT NULL AND (p.rel_path=w.rel OR"
                           "    (p.rel_path>w.rel||'/' AND p.rel_path<w.rel||'0'))) k"
                           " JOIN nodes n ON n.id=k.node_id JOIN sources s ON s.id=n.source_id"
                           " WHERE substr(n.rel_path, length(n.rel_path)-length(k.rest)+1)=k.rest"
                           "  AND NOT (n.source_id=k.source_id AND n.rel_path=k.rel_path)"
                           " ORDER BY k.rest<>'', n.deleted, k.to_job DESC LIMIT 1",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, was, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) {
            if (node_id) *node_id = sqlite3_column_int64(q, 0);
            if (moved_ms) *moved_ms = sqlite3_column_int64(q, 2);
            out = bd_strdup((const char *)sqlite3_column_text(q, 1));
        }
        sqlite3_finalize(q);
    }
    free(was);
    return out;
}

bd_status bd_find_node(bd_catalog *cat, int64_t source_id, const char *rel_path, int64_t *out_node_id)
{
    char *rel = bd_strdup(rel_path);
    if (!rel) return BD_ERR_NOMEM;
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    char *start = rel;
    while (*start == '/') start++;
    size_t len = strlen(start);
    while (len > 0 && start[len - 1] == '/') start[--len] = '\0';

    sqlite3_stmt *q;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM nodes WHERE source_id=? AND rel_path=? ORDER BY is_dir LIMIT 1", -1, &q, NULL) != SQLITE_OK) {
        free(rel);
        return bd_fail_db(cat, "find file");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, start, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) *out_node_id = sqlite3_column_int64(q, 0);
    else {
        /* Typed in other letter case or another Unicode form (U218). */
        int64_t id = 0;
        char *sp = spelled(cat, source_id, start, &id);
        char *back = sp ? NULL : shown_back(rel_path);
        if (sp) *out_node_id = id;
        else if (back) s = bd_find_node(cat, source_id, back, out_node_id);
        else s = bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not in the catalog", rel_path);
        free(sp);
        free(back);
    }
    sqlite3_finalize(q);
    free(rel);
    return s;
}

int64_t bd_restore_version_at(bd_catalog *cat, int64_t node_id, int64_t kind_version)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (kind_version <= 0) return 0;
    if (sqlite3_prepare_v2(cat->db,
                           kind_version == BD_KIND_CURRENT
                               ? "SELECT current_version_id FROM nodes WHERE id=?1 AND ?2=?2"
                               : "SELECT v.id FROM versions v JOIN nodes n ON n.id=v.node_id WHERE v.node_id=?1 AND v.id IS NOT n.current_version_id"
                                 " AND EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id) ORDER BY " BD_SQL_RECENT_FIRST("v") " LIMIT 1 OFFSET ?2",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, node_id);
    sqlite3_bind_int64(q, 2, kind_version - BD_KIND_CURRENT - 1);
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

bd_status bd_list_retired_holding(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t node_id, bd_retired_fn fn,
                                  void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (!cat || !cat->db || !fn) return BD_ERR_INVALID;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';
    sqlite3_stmt *q;
    /* Of one file, from its versions: by drive it would read all a drive
     * holds, for each file of a list. */
    static const char one[] =
        "SELECT m.label, COALESCE(drive_lost_why(m.standing),'wiped') FROM media m"
        " WHERE m.id IN (SELECT c.media_id FROM versions v CROSS JOIN copies c ON c.version_id=v.id"
        "   WHERE v.node_id=?3 AND c.state='ok')"
        " AND drive_gone(m.standing)"
        " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
        " ORDER BY m.label COLLATE NOCASE";
    if (!node_id) {
        /* Of a folder, a root (none, all of them), by the kinds of the files in it. */
        bd_facts *t = bd_facts_get(cat);
        const bd_pass *w = t ? bd_facts_drives(t) : NULL;
        unsigned char *holds = t ? calloc((size_t)bd_pass_drives(w) + 1, 1) : NULL;
        int away = 0, stop = 0;
        for (int i = 0; holds && i < bd_pass_drives(w); i++) away |= !drive_named(bd_pass_drive_at(w, i));
        q = NULL;
        if (away && *prefix && sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes WHERE kind=?1 AND rel_path=?2 UNION ALL SELECT 1 FROM nodes"
                                                           " WHERE kind=?1 AND rel_path>=?2||'/' AND rel_path<?2||'0' LIMIT 1",
                                                  -1, &q, NULL) != SQLITE_OK)
            q = NULL;
        for (size_t i = 0; away && i < bd_facts_count(t); i++) {
            const bd_held *h = bd_facts_at(t, i);
            int wanted = 0;
            if (source_id && h->source_id != source_id) continue;
            for (int k = 0; k < h->f.n_copies && !wanted; k++) {
                const bd_pass_copy *c = &h->f.copies[k];
                wanted = c->ok && c->drive >= 0 && !holds[c->drive] && !drive_named(bd_pass_drive_at(w, c->drive));
            }
            if (wanted && *prefix) {
                sqlite3_reset(q);
                sqlite3_bind_int64(q, 1, h->kind);
                sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
                wanted = sqlite3_step(q) == SQLITE_ROW;
            }
            for (int k = 0; k < h->f.n_copies && wanted; k++)
                if (h->f.copies[k].ok && h->f.copies[k].drive >= 0) holds[h->f.copies[k].drive] = 1;
        }
        sqlite3_finalize(q);
        for (int i = 0; away && !stop && i < bd_pass_drives(w); i++) {
            const bd_pass_drive *d = bd_pass_drive_at(w, i);
            if (holds[i] && !drive_named(d)) stop = fn(ctx, d->label, !d->retired ? "wiped" : d->lost_why[0] ? d->lost_why : "broken");
        }
        int ok = holds != NULL;
        free(holds);
        bd_facts_done(cat, t);
        free(prefix);
        return ok ? bd_rows_ok(cat, reads, BD_OK) : bd_rows_failed(cat, reads, "list the drives marked lost or broken");
    }
    if (sqlite3_prepare_v2(cat->db, one, -1, &q, NULL) != SQLITE_OK) {
        free(prefix);
        return bd_fail_db(cat, "list the drives marked lost or broken");
    }
    sqlite3_bind_int64(q, 3, node_id);
    while (bd_row(cat, q))
        if (fn(ctx, (const char *)sqlite3_column_text(q, 0), (const char *)sqlite3_column_text(q, 1))) break;
    sqlite3_finalize(q);
    free(prefix);
    return bd_rows_ok(cat, reads, BD_OK);
}

int bd_drives_wiped(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM media WHERE drive_gone(standing) AND retired_ms IS NULL",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return n;
}

bd_status bd_list_copies(bd_catalog *cat, int64_t node_id, bd_copy_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.version_no, v.id=n.current_version_id, v.hash, v.size, v.mtime_ns, v.first_seen_ms,"
                           " COALESCE(c.media_id,0), m.label, c.path_on_media, c.state, k.media_id IS NOT NULL,"
                           " MAX(COALESCE(c.last_full_check_ms,0), COALESCE(c.last_quick_check_ms,0)), COALESCE(c.encrypted<>0 OR m.encrypted<>0,0),"
                           " COALESCE(m.location,''), v.id, m.retired_ms IS NOT NULL, c.last_full_check_ms IS NOT NULL,"
                           " " BD_SQL_TEST_FAILED("c.media_id") ","
                           " EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=c.media_id AND sd.source_id=n.source_id),"
                           " COALESCE((SELECT CASE WHEN uc.secondary=" BD_STR(BD_OTHER_DISK) " AND NOT drive_wiped(uc.standing) THEN 9 ELSE drive_uncounted(uc.standing) END FROM media uc WHERE uc.id=c.media_id),0),"
                           " v.id=n.current_version_id AND " BD_SQL_NOT_CURRENT("n") ", COALESCE(m.secondary,0)=1"
                           " FROM versions v JOIN nodes n ON n.id=v.node_id"
                           " LEFT JOIN copies c ON c.version_id=v.id"
                           /* Another disk of a drive: where no drive has a good copy. */
                           "  AND NOT EXISTS(SELECT 1 FROM media od WHERE od.id=c.media_id AND od.secondary=" BD_STR(BD_OTHER_DISK) " AND (c.state<>'ok' OR EXISTS("
                           "   SELECT 1 FROM copies oc JOIN media om ON om.id=oc.media_id WHERE oc.version_id=v.id AND oc.state='ok' AND om.secondary<>" BD_STR(BD_OTHER_DISK)
                           "   AND NOT drive_gone(om.standing))))"
                           " LEFT JOIN media m ON m.id=c.media_id"
                           " LEFT JOIN temp.connected k ON k.media_id=c.media_id"
                           " WHERE v.node_id=? ORDER BY v.version_no DESC, m.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list copies");
    sqlite3_bind_int64(q, 1, node_id);
    while (bd_row(cat, q)) {
        bd_copy_info info;
        info.version_no = sqlite3_column_int(q, 0);
        info.is_current = sqlite3_column_int(q, 1);
        info.hash = (const char *)sqlite3_column_text(q, 2);
        info.size = sqlite3_column_int64(q, 3);
        info.mtime_ns = sqlite3_column_int64(q, 4);
        info.first_seen_ms = sqlite3_column_int64(q, 5);
        info.media_id = sqlite3_column_int64(q, 6);
        info.media_label = (const char *)sqlite3_column_text(q, 7);
        info.path_on_media = (const char *)sqlite3_column_text(q, 8);
        info.copy_state = (const char *)sqlite3_column_text(q, 9);
        info.connected = sqlite3_column_int(q, 10);
        info.last_check_ms = sqlite3_column_int64(q, 11);
        info.encrypted = sqlite3_column_int(q, 12);
        info.media_location = info.media_id ? (const char *)sqlite3_column_text(q, 13) : "";
        info.version_id = sqlite3_column_int64(q, 14);
        info.media_lost = info.media_id ? sqlite3_column_int(q, 15) : 0;
        info.read_back = info.media_id ? sqlite3_column_int(q, 16) : 0;
        info.test_failed = info.media_id ? sqlite3_column_int(q, 17) : 0;
        info.same_disk = info.media_id ? sqlite3_column_int(q, 18) : 0;
        info.uncounted = info.media_id ? sqlite3_column_int(q, 19) : 0;
        info.changed_unread = sqlite3_column_int(q, 20);
        info.extra_place = sqlite3_column_int(q, 21);
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

static void col_text(sqlite3_stmt *q, int col, char *out, size_t cap)
{
    const unsigned char *t = sqlite3_column_text(q, col);
    snprintf(out, cap, "%s", t ? (const char *)t : "");
}

static int64_t col_num(sqlite3_stmt *q, int col)
{
    return sqlite3_column_type(q, col) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, col);
}

/* SQL: o is another drive, not marked lost or broken, on the same physical
 * disk as the drive m (two partitions of one disk). Extra places are left
 * out: their copies never count, so sharing a disk with one takes nothing
 * from a drive (full pass 0.23.0, U64). So is a drive found wiped: nothing
 * of it is on that disk any more, which may be the other, set up new. */
#define NONE_WIPED "NOT drive_wiped(o.standing) AND NOT drive_wiped(m.standing)"
#define SAME_DISK_OTHER                                                                                          \
    "o.id<>m.id AND o.retired_ms IS NULL"                                  \
    " AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED                                                       \
    " AND " BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id")

/* SQL: o is a drive marked lost or broken on the same physical disk as
 * the drive m, which is not: if that disk went, so did m, whose copies
 * still count until it is marked too (critique 0.25.0, W2). */
#define SAME_DISK_LOST                                                                                           \
    "o.id<>m.id AND o.retired_ms IS NOT NULL AND m.retired_ms IS NULL"     \
    " AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED                                                       \
    " AND " BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id")

/* SQL: o may be on the same physical disk as the drive m, set up or read
 * after it: their disks have the same partition table's ID but two serial
 * numbers, as one disk in two USB cases has, and a disk and its sector copy;
 * or a serial number that several disks have (disks.maybe). Told once both
 * are plugged in at once. */
#define MAYBE_SAME_DISK                                                                                          \
    "o.id<>m.id AND o.retired_ms IS NULL AND m.retired_ms IS NULL"         \
    " AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED                                                       \
    " AND o.disk_id=(SELECT md.maybe FROM disks md WHERE md.id=m.disk_id)"                                       \
    " AND EXISTS(SELECT 1 FROM copies mc WHERE mc.media_id=m.id AND mc.state='ok')"

/* Every drive's row, or one drive's (?1 its id, 0 for all). The totals over
 * a drive's copies are not in it: drive_totals reads them. */
/* SQL: o is another drive of yours where the drive m, found wiped, was
 * last seen, there since: m cannot be set up again there while o is. */
#define WIPED_PLACE_TAKEN                                                                                        \
    "drive_wiped(m.standing) AND o.last_root=m.last_root AND o.id<>m.id AND o.secondary=0"     \
    " AND o.retired_ms IS NULL AND COALESCE(o.last_seen_ms,0)>=COALESCE(m.last_seen_ms,0)"                         \
    " AND (COALESCE(o.last_seen_ms,0)>=COALESCE(m.wiped_ms,0) OR (o.disk_id IS m.disk_id AND o.disk_id IS NOT NULL)" \
    "  OR EXISTS(SELECT 1 FROM temp.connected ko WHERE ko.media_id=o.id))"                                         \
    " AND NOT drive_wiped(o.standing) ORDER BY o.last_seen_ms DESC, o.id LIMIT 1"
/* SQL: o is another drive of yours, plugged in where a disk that may be the drive m,
 * wiped, was seen: that disk is not there now. */
#define LIKELY_PLACE_TAKEN                                                                                       \
    "drive_maybe_wiped(m.standing)=2 AND NOT drive_hit(m.standing) AND o.id<>m.id AND o.secondary=0"             \
    " AND EXISTS(SELECT 1 FROM temp.connected ko WHERE ko.media_id=o.id AND ko.root=m.seen_at) ORDER BY o.id LIMIT 1"
/* SQL: ... and it is on m's own disk: the wiped disk set up as a new drive.
 * Where a disk tells nothing, by when it was set up. */
#define WIPED_DISK_TAKEN                                                                                         \
    "(o.disk_id IS m.disk_id AND o.disk_id IS NOT NULL"                                                          \
    " OR ((o.disk_id IS NULL OR m.disk_id IS NULL) AND o.added_ms>=m.wiped_ms))"

#define MEDIA_SQL                                                                                              \
    "SELECT m.id, m.label, COALESCE(k.root, m.last_root), k.media_id IS NOT NULL,"                       \
    " COALESCE(m.total_bytes,0), COALESCE(m.free_bytes,0), COALESCE(m.last_seen_ms,0),"                          \
    " m.encrypted, COALESCE(m.location,''), m.added_ms,"                                              \
    " h.read_ms, h.vendor, h.model, h.serial, h.firmware, h.bus, h.disk_bytes, h.volume_name, h.volume_serial,"  \
    " h.filesystem, h.smart, h.health, h.temperature_c, h.power_on_hours, h.power_cycles, h.reallocated,"        \
    " h.pending, h.uncorrectable, h.percent_used, h.note,"                                                       \
    " (SELECT MAX(l.at_ms) FROM space_log l WHERE l.media_id=m.id),"                                              \
    " m.retired_ms, COALESCE(drive_lost_why(m.standing),''),"                                                                     \
    " m.secondary, COALESCE(m.limit_bytes,0), m.hide_names,"                                                      \
    " COALESCE(CASE WHEN m.secondary=" BD_STR(BD_OTHER_DISK) " AND NOT drive_wiped(m.standing) THEN 9 END, NULLIF(drive_uncounted(m.standing),0),"                                                            \
    "  (SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=m.id LIMIT 1),0),"                                       \
    " (SELECT o.label FROM media o WHERE " SAME_DISK_OTHER " ORDER BY o.id LIMIT 1),"                              \
    " CASE WHEN " BD_SQL_TEST_WAITS("m.id") " THEN 'written' ELSE (SELECT t.result FROM drive_tests t"             \
    "   WHERE t.media_id=m.id AND t.result IN ('passed','failed') ORDER BY t.id DESC LIMIT 1) END,"               \
    " (SELECT o.id FROM media o WHERE " SAME_DISK_OTHER " ORDER BY o.id LIMIT 1),"                                \
    " EXISTS(SELECT 1 FROM disks md WHERE md.id=m.disk_id AND md.sure=0),"                                        \
    " (SELECT group_concat(name, ', ') FROM (SELECT s.name AS name FROM temp.same_disk sd JOIN sources s"           \
    "   ON s.id=sd.source_id WHERE sd.media_id=m.id ORDER BY s.name COLLATE NOCASE)),"                             \
    " NOT EXISTS(SELECT 1 FROM sources s WHERE s.active<>0 AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd"         \
    "   WHERE sd.media_id=m.id AND sd.source_id=s.id)),"                                                           \
    " h.table_id,"                                                                                                \
    " (SELECT o.label FROM media o WHERE " SAME_DISK_LOST " ORDER BY o.id LIMIT 1),"                                \
    " (SELECT o.label FROM media o WHERE " MAYBE_SAME_DISK " ORDER BY o.id LIMIT 1),"                               \
    " drive_maybe_wiped(m.standing),"                                                                          \
    " drive_wiped(m.standing),"                                                                                   \
    " COALESCE((SELECT o.label FROM media o WHERE " WIPED_PLACE_TAKEN "),(SELECT o.label FROM media o WHERE " LIKELY_PLACE_TAKEN ")),"  \
    " (SELECT " WIPED_DISK_TAKEN " FROM media o WHERE " WIPED_PLACE_TAKEN "),"                                    \
    " drive_doubt(m.standing), drive_hit(m.standing), drive_read_errors(m.standing),"                                                            \
    " drive_moved(m.standing), COALESCE(m.seen_at,''), COALESCE(m.belongs_at,'')"                                                               \
    " FROM media m LEFT JOIN temp.connected k ON k.media_id=m.id LEFT JOIN media_hardware h ON h.media_id=m.id"

/* A drive's totals over its copies: how many, and how big, from the kinds
 * of files (survey.c), the oldest reading back from the ends of an index. */
typedef struct { int64_t copies, damaged, unreadable, bytes, unread, oldest_check, oldest_unread, oldest_read; int time_unknown; } drive_total;

static int64_t earlier(int64_t a, int64_t b)
{
    return a < 0 || (b >= 0 && b < a) ? b : a;
}

static int drive_totals(bd_catalog *cat, sqlite3_stmt **oldest, int64_t media_id, drive_total *t)
{
    memset(t, 0, sizeof(*t));
    t->oldest_read = t->oldest_unread = -1;
    bd_db_lock(cat);
    const bd_survey *all = bd_survey_get(cat);
    const bd_survey_drive *d = all ? bd_survey_drive_of(all, media_id) : NULL;
    if (d) {
        t->copies = d->copies;
        t->damaged = d->damaged;
        t->unreadable = d->unreadable;
        t->bytes = d->bytes;
        t->unread = d->never_read;
    }
    bd_db_unlock(cat);
    if (!d) return -1;
    if (!*oldest && sqlite3_prepare_v2(cat->db, "SELECT (SELECT MIN(last_full_check_ms) FROM copies INDEXED BY copies_times WHERE state='ok' AND stored_size>=0"
                                                " AND media_id=?1 AND last_full_check_ms IS NOT NULL),"
                                                " (SELECT MIN(written_ms) FROM copies INDEXED BY copies_times WHERE state='ok' AND stored_size>=0"
                                                " AND media_id=?1 AND last_full_check_ms IS NULL),"
                                                /* Read back while the PC's clock was ahead: when is not known. */
                                                " EXISTS(SELECT 1 FROM copies INDEXED BY copies_times WHERE state='ok' AND stored_size>=0"
                                                " AND media_id=?1 AND last_full_check_ms>?2)", -1, oldest, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(*oldest, 1, media_id);
    sqlite3_bind_int64(*oldest, 2, bd_now_ms() + 120000);
    if (sqlite3_step(*oldest) == SQLITE_ROW) {
        if (sqlite3_column_type(*oldest, 0) != SQLITE_NULL) t->oldest_read = sqlite3_column_int64(*oldest, 0);
        if (sqlite3_column_type(*oldest, 1) != SQLITE_NULL) t->oldest_unread = sqlite3_column_int64(*oldest, 1);
        t->time_unknown = sqlite3_column_int(*oldest, 2);
    }
    t->oldest_check = earlier(t->oldest_read, t->oldest_unread);
    return sqlite3_reset(*oldest) == SQLITE_OK ? 0 : -1;
}

static bd_status list_media(bd_catalog *cat, int64_t media_id, int totals, bd_media_fn fn, void *ctx, int *found)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q, *oldest = NULL;
    int failed = 0;
    if (sqlite3_prepare_v2(cat->db, MEDIA_SQL " WHERE (?1=0 AND m.secondary<>" BD_STR(BD_OTHER_DISK) ") OR m.id=?1 ORDER BY m.label COLLATE NOCASE", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list drives");
    sqlite3_bind_int64(q, 1, media_id);
    int check_days = bd_option_get(cat, "check_days");
    /* A copy never read back since it was written is due sooner: whatever
     * went wrong in the writing shows up while the file is still on the PC. */
    int unread_days = check_days < BD_UNREAD_CHECK_DAYS ? check_days : BD_UNREAD_CHECK_DAYS;
    int64_t reserve = bd_reserve_bytes(cat);
    while (bd_row(cat, q)) {
        bd_media_info info;
        info.media_id = sqlite3_column_int64(q, 0);
        drive_total none = {0, 0, 0, 0, 0, -1, -1, -1, 0};
        const drive_total *t = &none;
        if (totals && drive_totals(cat, &oldest, info.media_id, &none) != 0) { failed = 1; break; }
        info.label = (const char *)sqlite3_column_text(q, 1);
        info.last_root = (const char *)sqlite3_column_text(q, 2);
        info.connected = sqlite3_column_int(q, 3);
        info.total_bytes = sqlite3_column_int64(q, 4);
        info.free_bytes = sqlite3_column_int64(q, 5);
        info.last_seen_ms = sqlite3_column_int64(q, 6);
        info.copies = t->copies;
        info.copies_damaged = t->damaged;
        info.copies_unreadable = t->unreadable;
        info.encrypted = sqlite3_column_int(q, 7);
        info.location = (const char *)sqlite3_column_text(q, 8);
        info.added_ms = sqlite3_column_int64(q, 9);
        info.oldest_check_ms = t->oldest_check;
        info.space_ms = col_num(q, 30);
        if (info.space_ms < 0) info.space_ms = 0;
        if (info.oldest_check_ms < 0) info.oldest_check_ms = 0;
        info.lost_ms = sqlite3_column_type(q, 31) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 31);
        info.lost_why = info.lost_ms ? (const char *)sqlite3_column_text(q, 32) : "";
        if (info.lost_ms && !info.lost_why[0]) info.lost_why = "lost";
        info.bytes_held = t->bytes;
        info.reserve_bytes = reserve;
        info.secondary = sqlite3_column_int(q, 33) == 1;
        info.limit_bytes = sqlite3_column_int64(q, 34);
        info.hide_names = sqlite3_column_int(q, 35);
        info.uncounted = sqlite3_column_int(q, 36);
        info.same_disk_as = sqlite3_column_type(q, 37) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 37);
        info.same_disk_id = sqlite3_column_type(q, 39) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 39);
        info.same_disk_volume_only = info.same_disk_id && sqlite3_column_int(q, 40);
        info.same_disk_lost_as = sqlite3_column_type(q, 44) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 44);
        info.maybe_same_disk_as = sqlite3_column_type(q, 45) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 45);
        info.maybe_wiped = sqlite3_column_int(q, 46);
        info.wiped = sqlite3_column_int(q, 47);
        info.wiped_place_of = sqlite3_column_type(q, 48) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 48);
        info.wiped_set_up_new = sqlite3_column_int(q, 49);
        info.suspect = sqlite3_column_int(q, 50);
        info.hit = sqlite3_column_int(q, 51);
        info.read_errors = sqlite3_column_int(q, 52);
        info.moved = sqlite3_column_int(q, 53);
        info.moved_from = info.moved ? (const char *)sqlite3_column_text(q, 54) : "";
        info.moved_to = info.moved ? (const char *)sqlite3_column_text(q, 55) : "";
        info.maybe_at = info.maybe_wiped ? (const char *)sqlite3_column_text(q, 54) : "";
        /* A RAM disk keeps nothing past a restart (critique 0.23.0, U06):
         * told while its folder is there. */
        info.ram_disk = bd_on_ram_disk(info.last_root) == 1;
        info.same_disk_roots = sqlite3_column_type(q, 41) == SQLITE_NULL ? "" : (const char *)sqlite3_column_text(q, 41);
        info.same_disk_all_roots = info.same_disk_roots[0] && sqlite3_column_int(q, 42);
        const char *test = (const char *)sqlite3_column_text(q, 38);
        info.drive_test = !test ? BD_DRIVE_TEST_NONE
                          : !strcmp(test, "written") ? BD_DRIVE_TEST_WAITING
                          : !strcmp(test, "passed")  ? BD_DRIVE_TEST_PASSED
                          : !strcmp(test, "failed")  ? BD_DRIVE_TEST_FAILED
                                                     : BD_DRIVE_TEST_NONE;
        info.copies_unread = t->unread;
        info.looked_ms = bd_looked_through(cat, info.media_id);
        info.looked_since_plugged = bd_looked_since_plugged(cat, info.media_id);
        info.oldest_read_back_ms = t->oldest_read;
        if (info.oldest_read_back_ms < 0) info.oldest_read_back_ms = 0;
        int64_t oldest_unread = t->oldest_unread;
        info.oldest_unread_ms = oldest_unread > 0 ? oldest_unread : 0;
        info.check_due = totals && check_days > 0 &&
                         (bd_is_old(info.oldest_check_ms, (int64_t)check_days * 24 * 3600 * 1000) ||
                          bd_is_old(oldest_unread, (int64_t)unread_days * 24 * 3600 * 1000) || t->time_unknown);
        bd_drive_hw hw;
        info.hw = NULL;
        info.hw_read_ms = 0;
        if (sqlite3_column_type(q, 10) != SQLITE_NULL) {
            memset(&hw, 0, sizeof(hw));
            info.hw_read_ms = sqlite3_column_int64(q, 10);
            col_text(q, 11, hw.vendor, sizeof(hw.vendor));
            col_text(q, 12, hw.model, sizeof(hw.model));
            col_text(q, 13, hw.serial, sizeof(hw.serial));
            col_text(q, 14, hw.firmware, sizeof(hw.firmware));
            col_text(q, 15, hw.bus, sizeof(hw.bus));
            hw.disk_bytes = col_num(q, 16);
            col_text(q, 17, hw.volume_name, sizeof(hw.volume_name));
            col_text(q, 18, hw.volume_serial, sizeof(hw.volume_serial));
            col_text(q, 19, hw.filesystem, sizeof(hw.filesystem));
            hw.smart = sqlite3_column_int(q, 20);
            col_text(q, 21, hw.health, sizeof(hw.health));
            hw.temperature_c = (int)col_num(q, 22);
            hw.power_on_hours = col_num(q, 23);
            hw.power_cycles = col_num(q, 24);
            hw.reallocated_sectors = col_num(q, 25);
            hw.pending_sectors = col_num(q, 26);
            hw.uncorrectable_sectors = col_num(q, 27);
            hw.percent_used = (int)col_num(q, 28);
            col_text(q, 29, hw.note, sizeof(hw.note));
            col_text(q, 43, hw.disk_id, sizeof(hw.disk_id));
            info.hw = &hw;
        }
        info.disk_untold = !info.secondary && (!info.hw || !hw.disk_id[0]) && !bd_serial_tells(info.hw ? hw.serial : "");
        if (found) *found = 1;
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(oldest);
    if (failed) return bd_rows_failed(cat, reads, "list drives");
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_list_media(bd_catalog *cat, bd_media_fn fn, void *ctx)
{
    return list_media(cat, 0, 1, fn, ctx, NULL);
}

bd_status bd_list_media_light(bd_catalog *cat, bd_media_fn fn, void *ctx)
{
    return list_media(cat, 0, 0, fn, ctx, NULL);
}

bd_status bd_media_get(bd_catalog *cat, int64_t media_id, int totals, bd_media_fn fn, void *ctx)
{
    int found = 0;
    if (media_id <= 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    bd_status s = list_media(cat, media_id, totals, fn, ctx, &found);
    if (s == BD_OK && !found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    return s;
}

/* As bd_restore_room reads it (free_at in backup.c). */
int64_t bd_free_space_at(const char *path)
{
    if (bd_test_free_bytes >= 0) return bd_test_free_bytes;
    char *p = path ? bd_strdup(path) : NULL;
    int64_t total = 0, freeb = -1;
    for (int tries = 0; p && *p && tries < 256; tries++) {
        if (bd_disk_space(p, &total, &freeb) == 0) break;
        freeb = -1;
        size_t n = strlen(p);
        while (n > 1 && (p[n - 1] == '/' || p[n - 1] == '\\') && !(n == 3 && p[1] == ':')) p[--n] = '\0';
        char *x = strrchr(p, '/'), *y = strrchr(p, '\\');
        char *cut = !x ? y : !y ? x : x > y ? x : y;
        if (!cut || cut[1] == '\0') break; /* the top, and it cannot be read */
        if (cut == p || (cut == p + 2 && p[1] == ':')) cut[1] = '\0'; /* keep "/" or "C:\\" */
        else *cut = '\0';
    }
    free(p);
    return freeb;
}

/* Here rather than in catalog.c: only the window asks for it. */
int64_t bd_catalog_changes(bd_catalog *cat)
{
    return cat ? cat->changes : 0;
}

bd_status bd_source_restorable(bd_catalog *cat, int64_t source_id, int64_t *files, int64_t *restorable)
{
    *files = *restorable = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id"
                           "  JOIN media m ON m.id=c.media_id WHERE v.node_id=n.id AND c.state='ok' AND m.retired_ms IS NULL)),0)"
                           " FROM nodes n WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count the files with a copy");
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        *files = sqlite3_column_int64(q, 0);
        *restorable = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    return BD_OK;
}

bd_status bd_count_sources(bd_catalog *cat, int64_t *count)
{
    sqlite3_stmt *q;
    *count = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM sources", -1, &q, NULL) != SQLITE_OK) return bd_fail_db(cat, "count sources");
    if (sqlite3_step(q) == SQLITE_ROW) *count = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return BD_OK;
}

/* ---- Search ------------------------------------------------------------- */

static int cmp_text(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* "Label (kept in)" of each drive marked in on, "; " between them, each once. */
static char *where_text(const bd_pass *w, const unsigned char *on)
{
    int n = 0;
    char **v = calloc((size_t)bd_pass_drives(w) + 1, sizeof(*v));
    name_list a = {NULL, 0, 0};
    int drives = 0, there = 0;
    for (int i = 0; i < bd_pass_drives(w); i++) {
        const bd_pass_drive *d = bd_pass_drive_at(w, i);
        if (!on[i] || d->other) continue;
        drives = 1;
        there |= d->connected;
    }
    for (int i = 0; v && i < bd_pass_drives(w); i++) {
        const bd_pass_drive *d = bd_pass_drive_at(w, i);
        if (on[i] && other_told(d, drives, there) && (v[n] = d->location[0] ? bd_sprintf("%s (%s)", d->label, d->location) : bd_strdup(d->label))) n++;
    }
    if (n) qsort(v, (size_t)n, sizeof(*v), cmp_text);
    for (int i = 0; i < n; i++)
        if (!i || strcmp(v[i], v[i - 1]) != 0) names_add_sep(&a, v[i], "; ");
    for (int i = 0; i < n; i++) free(v[i]);
    free(v);
    return a.p ? a.p : bd_strdup("");
}

#define MAX_WORDS 8

/* One code point's upper case, for the letters of the European scripts
 * (Latin, Greek, Cyrillic, Armenian); others are left as they are. The
 * same mapping as Windows' own for these, which bd_path_key uses. */
static uint32_t upper_cp(uint32_t c)
{
    if (c < 0x80) return c >= 'a' && c <= 'z' ? c - 32 : c;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c == 0x131) return 'I';
    if ((c >= 0x100 && c <= 0x12F) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177) ||
        (c >= 0x1DE && c <= 0x1EF) || (c >= 0x1F8 && c <= 0x21F) || (c >= 0x222 && c <= 0x233) ||
        (c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0 && c <= 0x52F) ||
        (c >= 0x1E00 && c <= 0x1E95) || (c >= 0x1EA0 && c <= 0x1EFF))
        return c & ~1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E) || (c >= 0x1CD && c <= 0x1DC) ||
        (c >= 0x4C1 && c <= 0x4CE))
        return c & 1u ? c : c - 1;
    if (c >= 0x3B1 && c <= 0x3CB && c != 0x3C2) return c - 32;
    if (c == 0x3C2) return 0x3A3;
    if (c == 0x3AC) return 0x386;
    if (c >= 0x3AD && c <= 0x3AF) return c - 37;
    if (c == 0x3CC) return 0x38C;
    if (c == 0x3CD || c == 0x3CE) return c - 63;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if (c == 0x4CF) return 0x4C0;
    if (c >= 0x561 && c <= 0x586) return c - 48;
    if (c >= 0xFF41 && c <= 0xFF5A) return c - 32;
    return c;
}

/* The code point at *p (UTF-8), moving *p past it; a byte that does not
 * start one is taken as itself. */
static uint32_t next_cp(const unsigned char **p)
{
    const unsigned char *s = *p;
    uint32_t c = s[0];
    int n = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (c >= 0xF8) n = 0;
    for (int i = 1; i <= n; i++)
        if ((s[i] & 0xC0) != 0x80) n = 0;
    if (n == 0) {
        *p = s + 1;
        return c;
    }
    c &= 0x3F >> n;
    for (int i = 1; i <= n; i++) c = (c << 6) | (s[i] & 0x3F);
    *p = s + n + 1;
    return c;
}

static size_t put_cp(char *out, uint32_t c)
{
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xC0 | (c >> 6)); out[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000) {
        out[0] = (char)(0xE0 | (c >> 12));
        out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (c >> 18));
    out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

char *bd_name_key(const char *s)
{
    char *d = bd_nfd(s);
    if (!d) return NULL;
    /* Upper case is at most one byte longer per code point (put_cp). */
    char *out = malloc(strlen(d) * 2 + 1);
    if (out) {
        size_t j = 0;
        const unsigned char *p = (const unsigned char *)d;
        while (*p) j += put_cp(out + j, upper_cp(next_cp(&p)));
        out[j] = '\0';
    }
    free(d);
    return out;
}

int bd_same_name_nocase(const char *a, const char *b)
{
    if (!a || !b) return 0;
    char *x = bd_name_key(a), *y = bd_name_key(b);
    int same = x && y && strcmp(x, y) == 0;
    free(x);
    free(y);
    return same;
}

/* What the Latin letters U+00C0 to U+017F are without their accents
 * (upper case; "" for one left as it is), so a search for "resume" finds
 * "Résumé" (UX review 0.19.0, 38). */
static const char *const g_unaccented[0x180 - 0xC0] = {
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
    "D", "N", "O", "O", "O", "O", "O", "", "O", "U", "U", "U", "U", "Y", "", "SS",
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
    "D", "N", "O", "O", "O", "O", "O", "", "O", "U", "U", "U", "U", "Y", "", "Y",
    "A", "A", "A", "A", "A", "A", "C", "C", "C", "C", "C", "C", "C", "C", "D", "D",
    "D", "D", "E", "E", "E", "E", "E", "E", "E", "E", "E", "E", "G", "G", "G", "G",
    "G", "G", "G", "G", "H", "H", "H", "H", "I", "I", "I", "I", "I", "I", "I", "I",
    "I", "I", "IJ", "IJ", "J", "J", "K", "K", "K", "L", "L", "L", "L", "L", "L", "L",
    "L", "L", "L", "N", "N", "N", "N", "N", "N", "N", "N", "N", "O", "O", "O", "O",
    "O", "O", "OE", "OE", "R", "R", "R", "R", "R", "R", "S", "S", "S", "S", "S", "S",
    "S", "S", "T", "T", "T", "T", "T", "T", "U", "U", "U", "U", "U", "U", "U", "U",
    "U", "U", "U", "U", "W", "W", "Y", "Y", "Y", "Z", "Z", "Z", "Z", "Z", "Z", "S",
};

/* Folded text without accents, in place: a letter with an accent as the
 * letter, and combining accents (U+0300 to U+036F, as in names written
 * decomposed) left out. Never longer than it was. */
static void strip_accents(char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    char *out = s;
    while (*p) {
        if (*p < 0x80) { *out++ = (char)*p++; continue; }
        const unsigned char *start = p;
        uint32_t c = next_cp(&p);
        if (c >= 0x300 && c <= 0x36F) continue;
        const char *plain = c >= 0xC0 && c < 0x180 ? g_unaccented[c - 0xC0] : "";
        if (plain[0] && strlen(plain) <= (size_t)(p - start)) {
            for (const char *q = plain; *q; q++) *out++ = *q;
        } else {
            while (start < p) *out++ = (char)*start++;
        }
    }
    *out = '\0';
}

/* s with letter case folded (to upper case), accents left out
 * (strip_accents) and '\' as '/', into buf when it fits (else malloc'd:
 * *heap set). On Windows a name with letters past ASCII is folded by
 * Windows itself, as paths are (bd_path_key). */
static char *fold_text(const char *s, char *buf, size_t cap, int *heap)
{
    *heap = 0;
    size_t len = strlen(s);
    int ascii = 1;
    for (size_t i = 0; i < len && ascii; i++) ascii = (unsigned char)s[i] < 0x80;
    char *out = NULL;
#ifdef _WIN32
    if (!ascii) {
        out = bd_fold_case(s);
        if (out) {
            *heap = 1;
            for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
            strip_accents(out);
            return out;
        }
    }
#endif
    /* Upper case is at most one byte longer per code point here (U+0131
     * to 'I' is shorter, U+00FF to U+0178 the same). */
    size_t need = len * 2 + 1;
    out = need <= cap ? buf : malloc(need);
    if (!out) return NULL;
    if (out != buf) *heap = 1;
    size_t j = 0;
    if (ascii) {
        for (size_t i = 0; i < len; i++) {
            char c = s[i];
            out[j++] = c == '\\' ? '/' : c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        }
    } else {
        const unsigned char *p = (const unsigned char *)s;
        while (*p) {
            uint32_t c = next_cp(&p);
            j += put_cp(out + j, c == '\\' ? '/' : upper_cp(c));
        }
    }
    out[j] = '\0';
    if (!ascii) strip_accents(out);
    return out;
}

/* Does the folded text t match the folded pattern g, where '*' is any
 * run of characters and '?' one character (not one byte)? */
static int glob_match(const char *g, const char *t)
{
    const char *star = NULL, *resume = NULL;
    while (*t) {
        if (*g == '*') {
            star = ++g;
            resume = t;
        } else if (*g == '?' || (*g && *g == *t)) {
            if (*g == '?') {
                const unsigned char *u = (const unsigned char *)t;
                next_cp(&u);
                t = (const char *)u;
            } else {
                t++;
            }
            g++;
        } else if (star) {
            g = star;
            const unsigned char *u = (const unsigned char *)resume;
            next_cp(&u);
            resume = (const char *)u;
            t = resume;
        } else {
            return 0;
        }
    }
    while (*g == '*') g++;
    return *g == '\0';
}

/* The words searched for, folded; parsed once per search (auxdata). */
typedef struct {
    int n;
    char *word[MAX_WORDS];
    int wild[MAX_WORDS]; /* has '*' or '?' */
    int path[MAX_WORDS]; /* a wildcard word with '/': matched against the end of the path */
} search_words;

static void words_free(void *p)
{
    search_words *w = p;
    if (!w) return;
    for (int i = 0; i < w->n; i++) free(w->word[i]);
    free(w);
}

static search_words *words_parse(const char *text)
{
    search_words *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    for (const char *p = text ? text : ""; *p && w->n < MAX_WORDS;) {
        while (*p == ' ' || *p == '\t') p++;
        const char *start = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (p == start) continue;
        char word[256];
        size_t n = (size_t)(p - start) < sizeof(word) - 1 ? (size_t)(p - start) : sizeof(word) - 1;
        memcpy(word, start, n);
        word[n] = '\0';
        int heap = 0;
        char fb[512];
        char *f = fold_text(word, fb, sizeof(fb), &heap);
        char *keep = f ? bd_strdup(f) : NULL;
        if (heap) free(f);
        if (!keep) { words_free(w); return NULL; }
        int i = w->n++;
        w->word[i] = keep;
        w->wild[i] = strchr(keep, '*') || strchr(keep, '?');
        w->path[i] = w->wild[i] && strchr(keep, '/');
        /* "Taxes/report*.pdf" matches the end of a path, after a '/'. */
        if (w->path[i] && keep[0] == '/') memmove(keep, keep + 1, strlen(keep));
    }
    return w;
}

/* bd_match(rel_path, name, text): 0 when a word of text is not found, 1
 * when every word is in the path, 2 when every word is in the name. A word
 * with '*' or '?' matches the whole name (or, with a '/', the end of the
 * path); any other word is found anywhere in it. Letter case is folded as
 * fold_text does. */
static void match_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    (void)argc;
    search_words *w = sqlite3_get_auxdata(ctx, 2);
    if (!w) {
        w = words_parse((const char *)sqlite3_value_text(argv[2]));
        if (!w) { sqlite3_result_error_nomem(ctx); return; }
        sqlite3_set_auxdata(ctx, 2, w, words_free);
        w = sqlite3_get_auxdata(ctx, 2);
        if (!w) { sqlite3_result_int(ctx, 0); return; } /* SQLite let go of it: no words */
    }
    const char *rel = (const char *)sqlite3_value_text(argv[0]);
    const char *name = (const char *)sqlite3_value_text(argv[1]);
    /* No name: the last of the path's (a moved file's old place, U183). */
    if (rel && !name) name = strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel;
    if (!rel || !name || w->n == 0) { sqlite3_result_int(ctx, 0); return; }
    char pb[1024], nb[512];
    int ph = 0, nh = 0;
    char *fp = fold_text(rel, pb, sizeof(pb), &ph);
    char *fname = fold_text(name, nb, sizeof(nb), &nh);
    int in_path = fp && fname, in_name = in_path;
    for (int i = 0; in_path && i < w->n; i++) {
        const char *g = w->word[i];
        int p, n;
        if (!w->wild[i]) {
            p = strstr(fp, g) != NULL;
            n = p && strstr(fname, g) != NULL;
        } else if (!w->path[i]) {
            n = p = glob_match(g, fname);
        } else {
            n = 0;
            p = glob_match(g, fp);
            for (const char *s = fp; !p && (s = strchr(s, '/')) != NULL;) p = glob_match(g, ++s);
        }
        in_path = p;
        in_name = in_name && n;
    }
    if (ph) free(fp);
    if (nh) free(fname);
    sqlite3_result_int(ctx, !in_path ? 0 : in_name ? 2 : 1);
}

/* Made once on each database connection; SQLite keeps the mark. */
static int match_ready(bd_catalog *cat)
{
    static const char mark[] = "bd_match";
    if (sqlite3_get_clientdata(cat->db, mark)) return 1;
    if (sqlite3_create_function_v2(cat->db, "bd_match", 3, SQLITE_UTF8 | SQLITE_DETERMINISTIC, NULL, match_fn, NULL, NULL,
                                   NULL) != SQLITE_OK)
        return 0;
    sqlite3_set_clientdata(cat->db, mark, (void *)mark, NULL);
    return 1;
}

bd_status bd_search(bd_catalog *cat, const char *text, int limit, bd_search_fn fn, void *ctx)
{
    int any = 0;
    for (const char *p = text ? text : ""; *p && !any; p++) any = *p != ' ' && *p != '\t';
    if (!any) return BD_OK;
    if (limit <= 0) limit = 500;

    /* The whole search runs as one step of the database: a job on another
     * thread (a scan) waits for it between its own steps, so it sees the
     * database as it stands and a save cannot start halfway. */
    bd_db_lock(cat);
    sqlite3_stmt *q = NULL, *dir = NULL;
    bd_status st = BD_OK;
    bd_facts *t = bd_facts_get(cat);
    const bd_pass *w = t ? bd_facts_drives(t) : NULL;
    unsigned char *on = t ? malloc((size_t)bd_pass_drives(w) + 1) : NULL;
    if (!on) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    if (!match_ready(cat)) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    if (sqlite3_prepare_v2(
            cat->db,
            "SELECT n.id, n.source_id, s.name, n.rel_path, n.name, n.is_dir, n.size, n.deleted,"
            " n.kind, 0, 0, 0, 0, h.mt, n.mtime_ns, CASE WHEN bd_match(n.rel_path, n.name, ?1)=0 THEN"
            "  (SELECT ps.name||'/'||p.rel_path||char(10)||COALESCE(" BD_SQL_JOB_MS("p.to_job") ",0) FROM past p JOIN sources ps ON ps.id=p.source_id"
            "   WHERE p.node_id=n.id AND p.rel_path IS NOT NULL AND bd_match(p.rel_path, NULL, ?1)>0 ORDER BY p.to_job DESC LIMIT 1) END, n.unread,"
            " 0, n.deleted<>0 AND n.is_dir=0 AND n.left_out<>0"
            /* First which match, and of those the ones to show; only for
             * these where their copies are. */
            " FROM (SELECT n.id AS id, m.mt AS mt FROM (SELECT id, MAX(mt) AS mt FROM"
            "   (SELECT id, bd_match(rel_path, name, ?1) AS mt FROM nodes WHERE mt>0"
            /* Any name it had before, not only the last (U183). */
            "    UNION ALL SELECT p.node_id, bd_match(p.rel_path, NULL, ?1) AS mt FROM past p WHERE p.rel_path IS NOT NULL AND mt>0)"
            "   GROUP BY id) m CROSS JOIN nodes n ON n.id=m.id JOIN sources s ON s.id=n.source_id"
            "  ORDER BY mt DESC, n.deleted, n.is_dir DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE LIMIT ?2) h"
            " CROSS JOIN nodes n ON n.id=h.id JOIN sources s ON s.id=n.source_id"
            " ORDER BY h.mt DESC, n.deleted, n.is_dir DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
            -1, &q, NULL) != SQLITE_OK) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    if (sqlite3_prepare_v2(cat->db, "SELECT kind, COUNT(*) FROM nodes WHERE source_id=?1 AND is_dir=0 AND rel_path>?2||'/' AND rel_path<?2||'0'"
                                    " GROUP BY kind",
                           -1, &dir, NULL) != SQLITE_OK) {
        st = bd_fail_db(cat, "search");
        goto done;
    }
    sqlite3_bind_text(q, 1, text, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 2, limit);
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        bd_search_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.name = (const char *)sqlite3_column_text(q, 4);
        info.is_dir = sqlite3_column_int(q, 5);
        info.mtime_ns = sqlite3_column_int64(q, 14);
        /* "<earlier name>\n<when it left it>" */
        char *was = sqlite3_column_text(q, 15) ? bd_strdup((const char *)sqlite3_column_text(q, 15)) : NULL;
        char *nl = was ? strrchr(was, '\n') : NULL;
        if (nl) {
            *nl = '\0';
            info.moved_from = was;
            info.moved_ms = strtoll(nl + 1, NULL, 10);
        }
        int deleted = sqlite3_column_int(q, 7);
        info.left_out = sqlite3_column_int(q, 18);
        char *where = NULL, *older_where = NULL;
        memset(on, 0, (size_t)bd_pass_drives(w) + 1);
        if (!info.is_dir) {
            const bd_held *h = bd_held_get(t, sqlite3_column_int64(q, 8));
            if (!h) { st = bd_fail_db(cat, "search"); break; }
            info.size = sqlite3_column_int64(q, 6);
            bd_pass_file own;
            const bd_pass_file *f = bd_held_file(t, h, info.node_id, &own);
            info.state = bd_state_of(f);
            int some = 0;
            for (int i = 0; i < bd_pass_drives(w); i++) {
                some |= on[i] = (unsigned char)holds_copy(w, f, i, 0);
                info.connected |= on[i] && bd_pass_drive_at(w, i)->connected;
            }
            where = where_text(w, on);
            /* Older versions: where the newest is on none of them, or on
             * none plugged in while an older one is (U73). */
            if (!some || (!info.connected && !f->deleted)) {
                for (int i = 0; i < bd_pass_drives(w); i++)
                    on[i] = (unsigned char)(some ? holds_copy(w, f, i, 2) && bd_pass_drive_at(w, i)->connected : holds_copy(w, f, i, f->same ? 2 : 3));
                older_where = where_text(w, on);
            }
        } else {
            bd_folder_sum sum;
            if (bd_sum_begin(t, &sum) != 0) { st = bd_fail(cat, BD_ERR_NOMEM, "out of memory"); free(was); break; }
            sqlite3_reset(dir);
            sqlite3_bind_int64(dir, 1, info.source_id);
            sqlite3_bind_text(dir, 2, info.rel_path, -1, SQLITE_TRANSIENT);
            while (bd_row(cat, dir)) {
                const bd_held *h = bd_held_get(t, sqlite3_column_int64(dir, 0));
                if (h) bd_sum_kind(t, h, info.rel_path, sqlite3_column_int64(dir, 1), 0, &sum);
            }
            info.state = deleted ? BD_STATE_DELETED : bd_state_of_folder(&sum);
            if (!deleted && sqlite3_column_int(q, 16)) info.state = unlisted_state(info.state, sum.files);
            for (int i = 0; i < bd_pass_drives(w); i++)
                on[i] = (unsigned char)(drive_named(bd_pass_drive_at(w, i)) && bd_sum_holds(&sum, i, deleted));
            free(sum.on);
            where = where_text(w, on);
        }
        info.where = where ? where : "";
        info.older_where = older_where ? older_where : "";
        int stop = fn(ctx, &info);
        free(where);
        free(older_where);
        free(was);
        if (stop) break;
    }
    if (st == BD_OK && rc != SQLITE_ROW && rc != SQLITE_DONE) st = bd_fail_db(cat, "search");
done:
    sqlite3_finalize(q);
    sqlite3_finalize(dir);
    free(on);
    bd_facts_done(cat, t);
    bd_db_unlock(cat);
    return st;
}

/* ---- Deleted files ----------------------------------------------------------- */

typedef struct { int64_t source_id; int new_only; } deleted_ctx;

static int deleted_want(void *ctx, const bd_facts *t, const bd_held *h)
{
    const deleted_ctx *c = ctx;
    (void)t;
    return h->f.deleted && (!c->source_id || h->source_id == c->source_id) && !(c->new_only && h->f.deleted_ack);
}

/* The names of drives with a good copy of a deleted file's last version
 * (which 0), of those the plugged-in ones (1), or with an older version (2),
 * none of them marked lost or broken or wiped; or those marked lost or broken with
 * any version (3). When no scan could read what the file held last, all
 * its versions are older ones. Another disk of a drive (otherdisk.c) is named
 * where no drive has it. */
static char *deleted_on(const bd_pass *w, const bd_pass_file *f, int which)
{
    name_list a = {NULL, 0, 0};
    const char *was = NULL;
    int64_t last = f->unread || f->online == 2 ? 0 : f->current;
    for (int n = bd_pass_drives(w), at = 0; at < 2 * n && !(at >= n && a.p); at++) {
        int i = at % n, holds = 0;
        const bd_pass_drive *d = bd_pass_drive_at(w, i);
        if (d->other != (at >= n)) continue;
        if (which == 3 ? !d->retired : d->gone || (which == 1 && !d->connected)) continue;
        for (int k = 0; k < f->n_copies && !holds; k++) {
            const bd_pass_copy *c = &f->copies[k];
            holds = c->drive == i && c->ok && (which == 3 || (last && c->version_id == last) == (which < 2));
        }
        if (!holds || (was && strcmp(was, d->label) == 0)) continue;
        names_add(&a, d->label);
        was = d->label;
    }
    return a.p ? a.p : bd_strdup("");
}

bd_status bd_list_deleted(bd_catalog *cat, int64_t source_id, int new_only, bd_deleted_fn fn, void *ctx, int64_t *count)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q = NULL;
    deleted_ctx c = {source_id, new_only};
    if (count) *count = 0;
    bd_facts *t = bd_facts_get(cat);
    if (!t) return bd_rows_failed(cat, reads, "list deleted files");
    if (count) *count = bd_kinds_files(t, deleted_want, &c, NULL);
    if (!fn) {
        bd_facts_done(cat, t);
        return BD_OK;
    }
    const bd_pass *w = bd_facts_drives(t);
    char *kinds = bd_kinds_json(t, deleted_want, &c);
    if (!kinds || sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.source_id, s.name, n.rel_path, n.size, " BD_SQL_LAST_SEEN("n") ", n.kind"
                           " FROM json_each(?1) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value JOIN sources s ON s.id=n.source_id"
                           " ORDER BY n.since DESC, s.name COLLATE NOCASE, n.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK) {
        free(kinds);
        bd_facts_done(cat, t);
        return bd_fail_db(cat, "list deleted files");
    }
    sqlite3_bind_text(q, 1, kinds, -1, SQLITE_STATIC);
    int stop = 0;
    char same_as[4200], same_on[1000], maybe[1000];
    int64_t asked = 0;
    while (!stop && bd_row(cat, q)) {
        const bd_held *h = bd_held_get(t, sqlite3_column_int64(q, 6));
        if (!h) continue;
        const bd_pass_file *f = &h->f;
        char *names[4];
        for (int i = 0; i < 4; i++) names[i] = deleted_on(w, f, i);
        bd_deleted_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.last_seen_ms = sqlite3_column_int64(q, 5);
        info.drives = names[0] ? names[0] : "";
        info.drives_plugged = names[1] ? names[1] : "";
        info.connected = info.drives_plugged[0] != '\0';
        info.backed_up = 0;
        for (int i = 0; info.drives[0] && i < f->n_copies; i++)
            info.backed_up |= f->copies[i].ok && f->copies[i].version_id == f->current && bd_pass_counts(w, f, &f->copies[i]);
        info.acknowledged = f->deleted_ack != 0;
        /* An older version where the last one has no copy (U163). */
        info.older_drives = info.drives[0] || !names[2] ? "" : names[2];
        info.left_out = f->left_out;
        info.other_disk_only = info.drives[0] || info.older_drives[0];
        for (int i = 0; info.other_disk_only && i < f->n_copies; i++) {
            const bd_pass_copy *c = &f->copies[i];
            const bd_pass_drive *d = c->ok && c->drive >= 0 ? bd_pass_drive_at(w, c->drive) : NULL;
            if (d && !d->other && !d->gone && (!info.drives[0] || c->version_id == f->current)) info.other_disk_only = 0;
        }
        info.copies_bad = (f->n_copies > 0 || f->cur_taken) && !f->cur_ok && !f->older_ok;
        info.last_bad = !f->cur_ok && f->older_ok && f->cur_taken && !(f->unread || f->online == 2);
        info.maybe_on = "";
        if (info.copies_bad || info.last_bad) {
            if (asked++ < 200) bd_gone_places(cat, info.node_id, maybe, sizeof(maybe));
            else if (asked == 201) bd_gone_places(cat, 0, maybe, sizeof(maybe));
            info.maybe_on = maybe;
        }
        info.last_unread = f->unread || f->online == 2;
        info.lost_drives = info.drives[0] || info.older_drives[0] || !names[3] ? "" : names[3];
        info.same_as = same_as;
        info.same_drives = same_on;
        if (info.drives[0] || !bd_borrows(t, info.node_id) ||
            !bd_same_contents(cat, info.node_id, same_as, sizeof(same_as), same_on, sizeof(same_on)))
            same_as[0] = same_on[0] = '\0';
        info.restorable = info.drives[0] || info.older_drives[0] || info.lost_drives[0] || same_as[0];
        stop = fn(ctx, &info) != 0;
        for (int i = 0; i < 4; i++) free(names[i]);
    }
    sqlite3_finalize(q);
    free(kinds);
    bd_facts_done(cat, t);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_deleted_ack(bd_catalog *cat, int64_t node_id)
{
    return bd_deleted_ack_count(cat, node_id, NULL);
}

bd_status bd_deleted_ack_count(bd_catalog *cat, int64_t node_id, int64_t *marked)
{
    sqlite3_stmt *q;
    if (marked) *marked = 0;
    /* Files not marked yet: folders and those seen before are no news
     * (critique 0.26.0, 68). */
    if (marked && sqlite3_prepare_v2(cat->db,
                                     "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE id=?1"
                                     " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                                     " SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted<>0 AND deleted_ack=0"
                                     " AND (?1=0 OR id IN (SELECT id FROM t))",
                                     -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) *marked = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    /* A deleted folder (moved away): the deleted files under it too, as
     * deleted-forget does, not only its own row (fix check 0.24.0, U63). */
    if (sqlite3_prepare_v2(cat->db,
                           "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE id=?1"
                           " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                           " UPDATE nodes SET deleted_ack=1 WHERE deleted<>0 AND deleted_ack=0 AND (?1=0 OR id IN (SELECT id FROM t))",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "mark deleted files as seen");
    sqlite3_bind_int64(q, 1, node_id);
    int own = bd_txn_begin(cat), ok = sqlite3_step(q) == SQLITE_DONE;
    sqlite3_finalize(q);
    if (bd_txn_end(cat, own, ok) != 0) return bd_fail_db(cat, "mark deleted files as seen");
    return BD_OK;
}

int bd_deleted_sealed_only(bd_catalog *cat, int64_t node_id)
{
    sqlite3_stmt *q;
    int only = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(c.encrypted<>0 OR m.encrypted<>0 OR m.hide_names<>0),0)"
                           " FROM versions v JOIN copies c ON c.version_id=v.id AND c.state='ok'"
                           " JOIN media m ON m.id=c.media_id AND m.retired_ms IS NULL WHERE v.node_id=?1",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) == SQLITE_ROW) only = sqlite3_column_int64(q, 0) > 0 && sqlite3_column_int64(q, 0) == sqlite3_column_int64(q, 1);
    sqlite3_finalize(q);
    return only;
}

bd_status bd_deleted_junk(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t *files)
{
    *files = 0;
    char *in = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!in) return BD_ERR_NOMEM;
    for (char *p = in; *p; p++) if (*p == '\\') *p = '/';
    for (size_t n = strlen(in); n > 0 && in[n - 1] == '/'; n--) in[n - 1] = '\0';
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n WHERE n.deleted<>0 AND n.deleted_ack=2 AND n.is_dir=0 AND n.left_out=0 AND " BD_SQL_ACTIVE("n") " AND (?1=0 OR n.source_id=?1)"
                                    " AND (?2='' OR substr(n.rel_path,1,length(?2)+1)=?2||'/') AND EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=n.id AND c.state='ok')",
                           -1, &q, NULL) != SQLITE_OK) {
        free(in);
        return bd_fail_db(cat, "count the files of an attack that were cleared away");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) *files = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    free(in);
    return BD_OK;
}

bd_status bd_deleted_forget(bd_catalog *cat, int64_t node_id, int64_t *forgotten)
{
    if (forgotten) *forgotten = 0;
    sqlite3_stmt *q;
    if (node_id) {
        int deleted = -1;
        if (sqlite3_prepare_v2(cat->db, "SELECT deleted FROM nodes WHERE id=?", -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "forget a deleted file");
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) deleted = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
        if (deleted < 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "that file is not in the catalog");
        if (!deleted) return bd_fail(cat, BD_ERR_INVALID, "only a deleted file can be forgotten");
    }
    if (sqlite3_exec(cat->db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK) return bd_fail_db(cat, "forget deleted files");
    /* Their copies stay on the drives: one named like a temp file is never
     * taken for one once the file is forgotten (its name is kept). */
    if (bd_tmp_names_keep_forgotten(cat, node_id) != 0) {
        bd_status s = bd_fail_db(cat, "forget deleted files");
        sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return s;
    }
    /* Where their copies are, which stay on the drives: a backup that
     * finds one there says what it is (U219). */
    {
        int krc = SQLITE_ERROR;
        if (sqlite3_prepare_v2(cat->db,
                               "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                               " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                               " INSERT OR IGNORE INTO forgotten_copies(media_id, path_on_media)"
                               " SELECT c.media_id, c.path_on_media FROM copies c JOIN versions v ON v.id=c.version_id"
                               " JOIN nodes n ON n.id=v.node_id WHERE n.id IN (SELECT id FROM t) AND n.deleted<>0"
                               " AND c.state<>'missing'",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, node_id);
            krc = sqlite3_step(q);
            sqlite3_finalize(q);
        }
        /* Those in folders set to be encrypted, still readable there, by
         * where the file was (critique 0.26.0, 15). */
        if (krc == SQLITE_DONE) {
            krc = SQLITE_ERROR;
            if (sqlite3_prepare_v2(cat->db,
                                   "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                                   " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                                   " INSERT OR REPLACE INTO plain_left(media_id, path_on_media, source_id, rel_path)"
                                   " SELECT p.media_id, p.path_on_media, n.source_id, n.rel_path FROM"
                                   " (SELECT c.version_id, c.media_id, c.path_on_media FROM copies c JOIN media m ON m.id=c.media_id"
                                   "   AND m.encrypted=0 WHERE c.encrypted=0 AND c.state<>'missing'"
                                   "  UNION ALL SELECT l.version_id, l.media_id, l.path_on_media FROM plain_left l) p"
                                   " JOIN versions v ON v.id=p.version_id JOIN nodes n ON n.id=v.node_id"
                                   " WHERE n.id IN (SELECT id FROM t) AND n.deleted<>0 AND " BD_SQL_MARKED("encrypt_paths", "n"),
                                   -1, &q, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(q, 1, node_id);
                krc = sqlite3_step(q);
                sqlite3_finalize(q);
            }
        }
        if (krc != SQLITE_DONE) {
            sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
            return bd_fail_db(cat, "forget deleted files");
        }
    }
    /* That there were some, for a restore to a date when they were there. */
    {
        int frc = SQLITE_ERROR;
        if (sqlite3_prepare_v2(cat->db,
                               "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                               " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                               " INSERT INTO forgotten(source_id, dir, came_ms, gone_ms, forgot_ms, files, sealed)"
                               " SELECT src, dir, came, gone, ?2, COUNT(*), SUM(sealed) FROM (SELECT n.source_id AS src, COALESCE(p.rel_path,'') AS dir,"
                               "  COALESCE((SELECT MIN(j.started_ms) FROM versions v JOIN jobs j ON j.id=v.first_job WHERE v.node_id=n.id),0) AS came, COALESCE(" BD_SQL_JOB_MS("n.since") ",?2) AS gone,"
                               "  NOT EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id JOIN media m ON m.id=c.media_id WHERE v.node_id=n.id AND c.state='ok' AND c.encrypted=0 AND m.encrypted=0 AND m.hide_names=0) AS sealed"
                               "  FROM t JOIN nodes n ON n.id=t.id LEFT JOIN nodes p ON p.id=n.parent_id WHERE n.is_dir=0 AND n.deleted<>0 AND n.deleted_ack<>2"
                               "  AND EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=n.id AND c.state='ok')) GROUP BY 1, 2, 3, 4",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, node_id);
            sqlite3_bind_int64(q, 2, bd_now_ms());
            frc = sqlite3_step(q);
            sqlite3_finalize(q);
        }
        if (frc != SQLITE_DONE) {
            sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
            return bd_fail_db(cat, "forget deleted files");
        }
    }
    /* Count the files first; the folders' children go with them (ON DELETE CASCADE). */
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                           " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                           " SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted<>0 AND id IN (SELECT id FROM t)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)", -1, &q, NULL) != SQLITE_OK) {
        sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return bd_fail_db(cat, "forget deleted files");
    }
    sqlite3_bind_int64(q, 1, node_id);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE || bd_commit(cat) != 0) {
        sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return bd_fail_db(cat, "forget deleted files");
    }
    if (forgotten) *forgotten = n;
    return BD_OK;
}

bd_status bd_forgotten_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t before_ms, bd_forgotten *out)
{
    memset(out, 0, sizeof(*out));
    bd_then t;
    bd_status s = bd_then_get(cat, before_ms, source_id, &t);
    if (s != BD_OK || !t.job) return s;
    char *in = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!in) return BD_ERR_NOMEM;
    for (char *p = in; *p; p++) if (*p == '\\') *p = '/';
    for (size_t n = strlen(in); n > 0 && in[n - 1] == '/'; n--) in[n - 1] = '\0';
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT f.files, f.sealed, f.forgot_ms, s.name||CASE WHEN f.dir='' THEN '' ELSE '/'||f.dir END FROM forgotten f JOIN sources s ON s.id=f.source_id"
                                    " WHERE (?1=0 OR f.source_id=?1) AND (?2='' OR f.dir=?2 OR substr(f.dir,1,length(?2)+1)=?2||'/')"
                                    " AND f.came_ms<=" BD_SQL_JOB_MS("?3") " AND f.gone_ms>" BD_SQL_JOB_MS("?3") " ORDER BY f.files DESC, 4", -1, &q, NULL) != SQLITE_OK) {
        free(in);
        return bd_fail_db(cat, "look for files forgotten since");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, t.job);
    while (bd_row(cat, q)) {
        const char *dir = (const char *)sqlite3_column_text(q, 3);
        if (!out->files) snprintf(out->dir, sizeof(out->dir), "%s", dir ? dir : "");
        else if (dir && strcmp(out->dir, dir) != 0) out->more_dirs = 1;
        out->files += sqlite3_column_int64(q, 0);
        out->sealed += sqlite3_column_int64(q, 1);
        if (sqlite3_column_int64(q, 2) > out->last_ms) out->last_ms = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    free(in);
    return BD_OK;
}

int bd_media_disk_partners(bd_catalog *cat, int64_t media_id, char *labels, size_t cap)
{
    if (cap) labels[0] = '\0';
    sqlite3_stmt *q;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT o.label FROM media o, media m WHERE m.id=?1 AND o.id<>m.id"
                           " AND o.retired_ms IS NULL AND o.secondary=0 AND m.secondary=0 AND " NONE_WIPED
                           " AND " BD_SQL_DISK("o.id") "=" BD_SQL_DISK("m.id") " ORDER BY o.label COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    while (bd_row(cat, q)) {
        size_t used = strlen(labels);
        if (cap > used) snprintf(labels + used, cap - used, "%s\"%s\"", n ? ", " : "", (const char *)sqlite3_column_text(q, 0));
        n++;
    }
    sqlite3_finalize(q);
    return n;
}
