/* The one place that knows whether files are safe.
 *
 * Files do not have sets of drives of their own; whole backups do. Of
 * 200,000 files on two drives there are a handful of answers to "which
 * drives hold it, in what condition". So each file has the number of its
 * kind (nodes.kind), and the table kinds has a row for each kind there is:
 *
 *   source_id   its backup root
 *   situation   BD_KIND_*: deleted, left out, not read, only in the cloud ...
 *   held        the copies of its current version: "1gr,2g", each a drive's
 *               number, g good, b bad or m missing, r when it was read back
 *               since it was written, s when it is encrypted
 *   older       the same for each other version that has copies, the one
 *               current last first, "|" between them; before a version's
 *               copies n when its number is higher than the current
 *               version's, h when it was found in a mass change not
 *               accepted yet; "*3" after them for three alike in a row
 *   files, bytes, bytes_now
 *
 * What is so of a drive (lost, wiped, failing, plugged in, on the disk of
 * a root) is in no key: marking a drive lost touches no file. bd_facts_get
 * works out what follows for each kind as the drives stand now, and every
 * view, number and exit code takes it from there.
 *
 * How it stays right: triggers tell bd_dirty of each file whose row,
 * versions or copies change. bd_commit works out the kind of those files
 * again, and the counts, before it commits; the commit hook refuses a
 * commit with files left to do, so no writer can forget. bd_audit works
 * all of it out from the tables again (pass.c), and compares. */
#include "internal.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* ---- the files that changed since the last commit ------------------------ */

typedef struct {
    int64_t id, kind, size, now; /* as they were when the transaction began */
    int known;                   /* kind, size and now are; else its row still has them */
} dirty_file;

/* A kind as counted in the open transaction. */
typedef struct {
    int64_t id, source_id, files, bytes, now;
    int situation, changed, is_new;
    char *held, *older;
} kind_row;

struct bd_dirty {
    dirty_file *v;
    size_t n, cap;
    size_t *slots, n_slots; /* v's index + 1 by id */
    kind_row *kinds;        /* read when first needed */
    size_t n_kinds, cap_kinds;
    size_t *by_key, n_by_key, *by_id, n_by_id; /* kinds' index + 1 */
    int have_kinds;
    int64_t next_kind;
    size_t last; /* the kind of the file before: files come in runs */
    sqlite3_stmt *read, *set;
    int settling;
    char savepoint[32]; /* the savepoint that began the transaction */
    int in_savepoint;   /* savepoints open inside it */
    /* Copies recorded on each drive (bd_wrote). */
    struct { int64_t media_id, n; } *wrote;
    size_t n_wrote;
};

static uint64_t mix(uint64_t h)
{
    h = (h ^ h >> 30) * 0xbf58476d1ce4e5b9u;
    h = (h ^ h >> 27) * 0x94d049bb133111ebu;
    return h ^ h >> 31;
}

static void dirty_clear(struct bd_dirty *d)
{
    d->n = 0;
    if (d->slots) memset(d->slots, 0, d->n_slots * sizeof(*d->slots));
}

static void kinds_forget(struct bd_dirty *d)
{
    for (size_t i = 0; i < d->n_kinds; i++) {
        free(d->kinds[i].held);
        free(d->kinds[i].older);
    }
    d->n_kinds = d->last = 0;
    d->have_kinds = 0;
    if (d->by_key) memset(d->by_key, 0, d->n_by_key * sizeof(*d->by_key));
    if (d->by_id) memset(d->by_id, 0, d->n_by_id * sizeof(*d->by_id));
}

static dirty_file *dirty_add(struct bd_dirty *d, int64_t id)
{
    if (d->n * 2 >= d->n_slots) {
        size_t ns = d->n_slots ? d->n_slots * 2 : 256;
        size_t *t = calloc(ns, sizeof(*t));
        if (!t) return NULL;
        for (size_t k = 0; k < d->n; k++) {
            size_t i = (size_t)mix((uint64_t)d->v[k].id) & (ns - 1);
            while (t[i]) i = (i + 1) & (ns - 1);
            t[i] = k + 1;
        }
        free(d->slots);
        d->slots = t;
        d->n_slots = ns;
    }
    size_t i = (size_t)mix((uint64_t)id) & (d->n_slots - 1);
    for (; d->slots[i]; i = (i + 1) & (d->n_slots - 1))
        if (d->v[d->slots[i] - 1].id == id) return &d->v[d->slots[i] - 1];
    if (d->n == d->cap) {
        size_t cap = d->cap ? d->cap * 2 : 128;
        dirty_file *p = realloc(d->v, cap * sizeof(*p));
        if (!p) return NULL;
        d->v = p;
        d->cap = cap;
    }
    dirty_file *f = &d->v[d->n];
    memset(f, 0, sizeof(*f));
    f->id = id;
    d->slots[i] = ++d->n;
    return f;
}

/* bd_dirty(node), or bd_dirty(node, kind, size, size now) with what its row
 * says before the change. */
static void dirty_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    bd_catalog *cat = sqlite3_user_data(ctx);
    if (sqlite3_value_type(argv[0]) == SQLITE_NULL) return; /* a copy whose version just went: that told of the file */
    dirty_file *f = dirty_add(cat->dirty, sqlite3_value_int64(argv[0]));
    if (!f) {
        sqlite3_result_error_nomem(ctx);
        return;
    }
    if (argc == 4 && !f->known) {
        f->known = 1;
        f->kind = sqlite3_value_int64(argv[1]);
        f->size = sqlite3_value_int64(argv[2]);
        f->now = sqlite3_value_int64(argv[3]);
    }
}

static void wrote_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    (void)argc;
    struct bd_dirty *d = ((bd_catalog *)sqlite3_user_data(ctx))->dirty;
    int64_t id = sqlite3_value_int64(argv[0]);
    for (size_t i = 0; i < d->n_wrote; i++)
        if (d->wrote[i].media_id == id) {
            d->wrote[i].n++;
            return;
        }
}

void bd_wrote_begin(bd_catalog *cat, int64_t media_id)
{
    struct bd_dirty *d = cat->dirty;
    if (!d || !media_id) return;
    bd_db_lock(cat);
    size_t i = 0;
    while (i < d->n_wrote && d->wrote[i].media_id != media_id) i++;
    if (i == d->n_wrote) {
        void *p = realloc(d->wrote, (d->n_wrote + 1) * sizeof(*d->wrote));
        if (p) {
            d->wrote = p;
            d->wrote[d->n_wrote++].media_id = media_id;
        }
    }
    if (i < d->n_wrote) d->wrote[i].n = 0;
    bd_db_unlock(cat);
}

int64_t bd_wrote(bd_catalog *cat, int64_t media_id)
{
    struct bd_dirty *d = cat->dirty;
    int64_t n = 0;
    if (!d) return 0;
    bd_db_lock(cat);
    for (size_t i = 0; i < d->n_wrote; i++)
        if (d->wrote[i].media_id == media_id) n = d->wrote[i].n;
    bd_db_unlock(cat);
    return n;
}

static void on_rollback(void *ctx)
{
    bd_catalog *cat = ctx;
    struct bd_dirty *d = cat->dirty;
    dirty_clear(d);
    kinds_forget(d);
    d->savepoint[0] = '\0';
    d->in_savepoint = 0;
    cat->memo_rolled++;
}

int bd_dirty_left(const bd_catalog *cat)
{
    const struct bd_dirty *d = cat->dirty;
    if (!d || !d->n) return 0;
    /* A writer that did not end in bd_commit: a mistake in BRODALF. */
    fprintf(stderr, "BRODALF: %lld file(s) changed, but not through bd_commit (file %lld): not saved\n", (long long)d->n, (long long)d->v[0].id);
    if (bd_audit_on()) abort();
    return 1;
}

#define NOW(r) "CASE WHEN " r ".unread<>0 THEN COALESCE(" r ".unread_size," r ".size) ELSE " r ".size END"
#define WAS(r) "SELECT bd_dirty(" r ".id, COALESCE(" r ".kind,0), " r ".size, " NOW(r) ")"
#define OF_VERSION(r) "SELECT bd_dirty((SELECT node_id FROM main.versions WHERE id=" r ".version_id))"
static const char TRIGGERS[] =
    "CREATE TEMP TRIGGER facts_file_new AFTER INSERT ON main.nodes WHEN NEW.is_dir=0"
    " BEGIN SELECT bd_dirty(NEW.id, 0, 0, 0); END;"
    "CREATE TEMP TRIGGER facts_file BEFORE UPDATE OF source_id, is_dir, deleted, left_out, deleted_ack, unread, unread_size, cloud,"
    "  current_version_id, size ON main.nodes WHEN OLD.is_dir=0"
    "  AND (OLD.source_id, OLD.is_dir, OLD.deleted, OLD.left_out, OLD.deleted_ack, OLD.unread, OLD.unread_size, OLD.cloud,"
    "   OLD.current_version_id, OLD.size) IS NOT (NEW.source_id, NEW.is_dir, NEW.deleted, NEW.left_out, NEW.deleted_ack, NEW.unread,"
    "   NEW.unread_size, NEW.cloud, NEW.current_version_id, NEW.size)"
    " BEGIN " WAS("OLD") "; END;"
    "CREATE TEMP TRIGGER facts_file_gone BEFORE DELETE ON main.nodes WHEN OLD.is_dir=0 BEGIN " WAS("OLD") "; END;"
    "CREATE TEMP TRIGGER facts_version BEFORE UPDATE OF node_id, version_no, current_seq, held_ms ON main.versions"
    " BEGIN SELECT bd_dirty(OLD.node_id); SELECT bd_dirty(NEW.node_id); END;"
    "CREATE TEMP TRIGGER facts_version_gone BEFORE DELETE ON main.versions BEGIN SELECT bd_dirty(OLD.node_id); END;"
    "CREATE TEMP TRIGGER facts_copy_new AFTER INSERT ON main.copies"
    " BEGIN " OF_VERSION("NEW") "; SELECT bd_wrote(NEW.media_id); END;"
    "CREATE TEMP TRIGGER facts_copy BEFORE UPDATE OF version_id, media_id, state, encrypted, last_full_check_ms ON main.copies"
    "  WHEN (OLD.version_id, OLD.media_id, OLD.state, OLD.encrypted, OLD.last_full_check_ms IS NULL)"
    "   IS NOT (NEW.version_id, NEW.media_id, NEW.state, NEW.encrypted, NEW.last_full_check_ms IS NULL)"
    " BEGIN " OF_VERSION("OLD") "; " OF_VERSION("NEW") "; END;"
    "CREATE TEMP TRIGGER facts_copy_again AFTER UPDATE OF written_ms ON main.copies WHEN OLD.written_ms IS NOT NEW.written_ms"
    " BEGIN SELECT bd_wrote(NEW.media_id); END;"
    "CREATE TEMP TRIGGER facts_copy_gone BEFORE DELETE ON main.copies BEGIN " OF_VERSION("OLD") "; END;";

static int ids_module(bd_catalog *cat);

int bd_dirty_begin(bd_catalog *cat)
{
    cat->dirty = calloc(1, sizeof(*cat->dirty));
    if (!cat->dirty) return -1;
    if (sqlite3_create_function_v2(cat->db, "bd_dirty", 1, SQLITE_UTF8, cat, dirty_fn, NULL, NULL, NULL) != SQLITE_OK ||
        sqlite3_create_function_v2(cat->db, "bd_dirty", 4, SQLITE_UTF8, cat, dirty_fn, NULL, NULL, NULL) != SQLITE_OK ||
        sqlite3_create_function_v2(cat->db, "bd_wrote", 1, SQLITE_UTF8, cat, wrote_fn, NULL, NULL, NULL) != SQLITE_OK ||
        bd_facts_functions(cat) != 0 || ids_module(cat) != 0)
        return -1;
    sqlite3_rollback_hook(cat->db, on_rollback, cat);
    return bd_exec(cat, TRIGGERS);
}

/* ---- a list of ids as a table ------------------------------------------- */

/* bd_ids('[1,5,9]'): a row (value) for each number in the text. SQLite's
 * own json_each would do, but its table keeps pointing at the schema that
 * sqlite3_deserialize throws away (SQLite 3.45), and is no more to be used
 * after it; this one is made again (ids_module). */
typedef struct { sqlite3_vtab_cursor base; char *list; const char *p; int64_t value; int done; } ids_cursor;

static int ids_connect(sqlite3 *db, void *aux, int argc, const char *const *argv, sqlite3_vtab **out, char **err)
{
    (void)aux; (void)argc; (void)argv; (void)err;
    int rc = sqlite3_declare_vtab(db, "CREATE TABLE x(value INTEGER, list HIDDEN)");
    if (rc != SQLITE_OK) return rc;
    sqlite3_vtab_config(db, SQLITE_VTAB_INNOCUOUS);
    if (!(*out = sqlite3_malloc(sizeof(**out)))) return SQLITE_NOMEM;
    memset(*out, 0, sizeof(**out));
    return SQLITE_OK;
}

static int ids_disconnect(sqlite3_vtab *t)
{
    sqlite3_free(t);
    return SQLITE_OK;
}

static int ids_best_index(sqlite3_vtab *t, sqlite3_index_info *info)
{
    (void)t;
    int known = 0;
    for (int i = 0; i < info->nConstraint; i++) {
        if (info->aConstraint[i].iColumn != 1 || info->aConstraint[i].op != SQLITE_INDEX_CONSTRAINT_EQ) continue;
        if (!info->aConstraint[i].usable) return SQLITE_CONSTRAINT;
        info->aConstraintUsage[i].argvIndex = 1;
        info->aConstraintUsage[i].omit = 1;
        known = 1;
    }
    info->idxNum = known;
    info->estimatedCost = 10;
    info->estimatedRows = 20;
    return SQLITE_OK;
}

static int ids_open(sqlite3_vtab *t, sqlite3_vtab_cursor **out)
{
    (void)t;
    ids_cursor *c = sqlite3_malloc(sizeof(*c));
    if (!c) return SQLITE_NOMEM;
    memset(c, 0, sizeof(*c));
    c->done = 1;
    *out = &c->base;
    return SQLITE_OK;
}

static int ids_close(sqlite3_vtab_cursor *base)
{
    ids_cursor *c = (ids_cursor *)base;
    free(c->list);
    sqlite3_free(c);
    return SQLITE_OK;
}

static int ids_next(sqlite3_vtab_cursor *base)
{
    ids_cursor *c = (ids_cursor *)base;
    const char *p = c->p;
    while (*p && *p != '-' && (*p < '0' || *p > '9')) p++;
    c->done = !*p;
    int minus = *p == '-';
    p += minus;
    int64_t v = 0;
    for (; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0');
    c->value = minus ? -v : v;
    c->p = p;
    return SQLITE_OK;
}

static int ids_filter(sqlite3_vtab_cursor *base, int num, const char *str, int argc, sqlite3_value **argv)
{
    (void)str;
    ids_cursor *c = (ids_cursor *)base;
    const char *list = num && argc ? (const char *)sqlite3_value_text(argv[0]) : NULL;
    free(c->list);
    c->list = bd_strdup(list ? list : "");
    if (!c->list) return SQLITE_NOMEM;
    c->p = c->list;
    return ids_next(base);
}

static int ids_eof(sqlite3_vtab_cursor *base) { return ((ids_cursor *)base)->done; }

static int ids_column(sqlite3_vtab_cursor *base, sqlite3_context *ctx, int i)
{
    if (i == 0) sqlite3_result_int64(ctx, ((ids_cursor *)base)->value);
    return SQLITE_OK;
}

static int ids_rowid(sqlite3_vtab_cursor *base, sqlite3_int64 *id)
{
    *id = ((ids_cursor *)base)->p - ((ids_cursor *)base)->list;
    return SQLITE_OK;
}

/* No xCreate: a table that is there without being made, and that nothing is written to. */
static const sqlite3_module IDS = {
    .xConnect = ids_connect, .xBestIndex = ids_best_index, .xDisconnect = ids_disconnect, .xOpen = ids_open, .xClose = ids_close,
    .xFilter = ids_filter, .xNext = ids_next, .xEof = ids_eof, .xColumn = ids_column, .xRowid = ids_rowid,
};

static int ids_module(bd_catalog *cat)
{
    return sqlite3_create_module_v2(cat->db, "bd_ids", &IDS, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

/* The database moved into memory: every trigger was of the one before, and
 * fires no more. All of them again. */
int bd_dirty_pause(bd_catalog *cat)
{
    char sql[128];
    if (!cat->dirty) return 0;
    for (;;) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT name FROM temp.sqlite_schema WHERE type='trigger' LIMIT 1", -1, &q, NULL) != SQLITE_OK) return -1;
        int more = sqlite3_step(q) == SQLITE_ROW;
        if (more) snprintf(sql, sizeof(sql), "DROP TRIGGER temp.%s", (const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
        /* Nor SQLite's tables that are functions, as above. */
        if (!more) return sqlite3_drop_modules(cat->db, NULL) == SQLITE_OK ? 0 : -1;
        if (bd_exec(cat, sql) != 0) return -1;
    }
}

int bd_dirty_again(bd_catalog *cat)
{
    if (!cat->dirty) return 0;
    return ids_module(cat) == 0 && bd_drives_now_fill(cat) == 0 ? bd_exec(cat, TRIGGERS) : -1;
}

void bd_dirty_end(bd_catalog *cat)
{
    struct bd_dirty *d = cat->dirty;
    if (!d) return;
    if (cat->db) sqlite3_rollback_hook(cat->db, NULL, NULL);
    kinds_forget(d);
    sqlite3_finalize(d->read);
    sqlite3_finalize(d->set);
    free(d->v);
    free(d->slots);
    free(d->kinds);
    free(d->by_key);
    free(d->by_id);
    free(d->wrote);
    free(d);
    cat->dirty = NULL;
}

/* ---- a file's kind -------------------------------------------------------- */

typedef struct { char *p; size_t n, cap; } text;

static int put(text *t, const char *s, size_t n)
{
    if (t->n + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 128;
        while (cap < t->n + n + 1) cap *= 2;
        char *p = realloc(t->p, cap);
        if (!p) return -1;
        t->p = p;
        t->cap = cap;
    }
    if (n) memcpy(t->p + t->n, s, n);
    t->n += n;
    t->p[t->n] = '\0';
    return 0;
}

/* The versions with copies, before their keys are written. */
typedef struct {
    int64_t version_id, seq, media_id;
    int version_no, held; /* held: found in a mass change not accepted yet */
    char state;           /* g, b, m */
    int read_back, sealed;
} raw_copy;

static int cmp_raw(const void *a, const void *b)
{
    const raw_copy *x = a, *y = b;
    if (x->seq != y->seq) return x->seq > y->seq ? -1 : 1;
    if (x->version_no != y->version_no) return x->version_no > y->version_no ? -1 : 1;
    return x->media_id < y->media_id ? -1 : x->media_id > y->media_id;
}

/* The keys of a file with these copies, in place; cur_no: the number of its
 * current version, or -1. */
static int write_keys(raw_copy *c, size_t n, int64_t current, int cur_no, text *held, text *older)
{
    size_t prev = 0, prev_n = 0;
    int run = 1;
    held->n = older->n = 0;
    if (put(held, "", 0) != 0 || put(older, "", 0) != 0) return -1;
    if (n > 1) qsort(c, n, sizeof(*c), cmp_raw);
    for (size_t i = 0, j; i < n; i = j) {
        int cur = current && c[i].version_id == current;
        text *t = cur ? held : older;
        size_t at = t->n;
        if (!cur) {
            if (older->n && put(older, "|", 1) != 0) return -1;
            at = older->n;
            if (c[i].version_no > cur_no && put(older, "n", 1) != 0) return -1;
            if (c[i].held && put(older, "h", 1) != 0) return -1;
        }
        for (j = i; j < n && c[j].version_id == c[i].version_id; j++) {
            char one[32];
            int k = snprintf(one, sizeof(one), "%s%lld%c%s%s", j > i ? "," : "", (long long)c[j].media_id, c[j].state,
                             c[j].read_back ? "r" : "", c[j].sealed ? "s" : "");
            if (put(t, one, (size_t)k) != 0) return -1;
        }
        if (cur) continue;
        /* As the one before it: counted, not written again. */
        size_t len = older->n - at;
        if (prev_n && len == prev_n && memcmp(older->p + at, older->p + prev, len) == 0) {
            char times[16];
            int k = snprintf(times, sizeof(times), "*%d", ++run);
            older->n = prev + prev_n;
            if (put(older, times, (size_t)k) != 0) return -1;
        } else {
            prev = at;
            prev_n = len;
            run = 1;
        }
    }
    return 0;
}

int bd_situation(const bd_pass_file *f)
{
    return (f->deleted ? BD_KIND_DELETED | (f->left_out ? BD_KIND_LEFT_OUT : 0) | (f->deleted_ack ? BD_KIND_SEEN : 0) : 0) |
           (f->unread_why ? BD_KIND_UNREAD : 0) | (f->online == 1 ? BD_KIND_CLOUD : f->online ? BD_KIND_CLOUD_CHANGED : 0) |
           (f->current ? 0 : BD_KIND_NEVER_READ) | (f->current && f->cur_held ? BD_KIND_HELD : 0);
}

static uint64_t hash_kind(int64_t source_id, int situation, const char *held, const char *older)
{
    uint64_t h = mix((uint64_t)source_id * 512 + (uint64_t)situation);
    for (const char *p = held; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211u;
    h = mix(h);
    for (const char *p = older; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211u;
    return mix(h);
}

/* The kind (d->kinds' index + 1) put where it is found by its key and ID. */
static int kind_index(struct bd_dirty *d, size_t at)
{
    if (at * 2 >= d->n_by_key) {
        size_t ns = d->n_by_key ? d->n_by_key * 2 : 64;
        while (at * 2 >= ns) ns *= 2;
        size_t *a = calloc(ns, sizeof(*a)), *b = calloc(ns, sizeof(*b));
        if (!a || !b) {
            free(a);
            free(b);
            return -1;
        }
        free(d->by_key);
        free(d->by_id);
        d->by_key = a;
        d->by_id = b;
        d->n_by_key = d->n_by_id = ns;
        for (size_t k = 1; k < at; k++)
            if (kind_index(d, k) != 0) return -1;
    }
    const kind_row *r = &d->kinds[at - 1];
    size_t i = (size_t)hash_kind(r->source_id, r->situation, r->held, r->older) & (d->n_by_key - 1);
    while (d->by_key[i]) i = (i + 1) & (d->n_by_key - 1);
    d->by_key[i] = at;
    i = (size_t)mix((uint64_t)r->id) & (d->n_by_id - 1);
    while (d->by_id[i]) i = (i + 1) & (d->n_by_id - 1);
    d->by_id[i] = at;
    return 0;
}

static kind_row *kind_push(struct bd_dirty *d, int64_t id, int64_t source_id, int situation, const char *held, const char *older)
{
    if (d->n_kinds == d->cap_kinds) {
        size_t cap = d->cap_kinds ? d->cap_kinds * 2 : 64;
        kind_row *p = realloc(d->kinds, cap * sizeof(*p));
        if (!p) return NULL;
        d->kinds = p;
        d->cap_kinds = cap;
    }
    kind_row *r = &d->kinds[d->n_kinds];
    memset(r, 0, sizeof(*r));
    r->id = id;
    r->source_id = source_id;
    r->situation = situation;
    r->held = bd_strdup(held);
    r->older = bd_strdup(older);
    if (!r->held || !r->older) {
        free(r->held);
        free(r->older);
        return NULL;
    }
    if (id >= d->next_kind) d->next_kind = id + 1;
    d->n_kinds++;
    return kind_index(d, d->n_kinds) == 0 ? &d->kinds[d->n_kinds - 1] : NULL;
}

static int kinds_read(bd_catalog *cat, struct bd_dirty *d)
{
    sqlite3_stmt *q;
    int rc;
    if (d->have_kinds) return 0;
    if (!d->next_kind) d->next_kind = 1;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, source_id, situation, held, older, files, bytes, bytes_now FROM kinds", -1, &q, NULL) != SQLITE_OK)
        return -1;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        kind_row *r = kind_push(d, sqlite3_column_int64(q, 0), sqlite3_column_int64(q, 1), sqlite3_column_int(q, 2),
                                (const char *)sqlite3_column_text(q, 3), (const char *)sqlite3_column_text(q, 4));
        if (!r) break;
        r->files = sqlite3_column_int64(q, 5);
        r->bytes = sqlite3_column_int64(q, 6);
        r->now = sqlite3_column_int64(q, 7);
    }
    sqlite3_finalize(q);
    d->have_kinds = rc == SQLITE_DONE;
    return d->have_kinds ? 0 : -1;
}

static kind_row *kind_by_id(struct bd_dirty *d, int64_t id)
{
    if (d->last && d->kinds[d->last - 1].id == id) return &d->kinds[d->last - 1];
    if (!d->n_by_id) return NULL;
    for (size_t i = (size_t)mix((uint64_t)id) & (d->n_by_id - 1); d->by_id[i]; i = (i + 1) & (d->n_by_id - 1))
        if (d->kinds[d->by_id[i] - 1].id == id) return &d->kinds[d->by_id[i] - 1];
    return NULL;
}

static kind_row *kind_of(struct bd_dirty *d, int64_t source_id, int situation, const char *held, const char *older)
{
    for (size_t at = d->last; at; at = 0) {
        kind_row *r = &d->kinds[at - 1];
        if (r->source_id == source_id && r->situation == situation && strcmp(r->held, held) == 0 && strcmp(r->older, older) == 0) return r;
    }
    if (d->n_by_key)
        for (size_t i = (size_t)hash_kind(source_id, situation, held, older) & (d->n_by_key - 1); d->by_key[i]; i = (i + 1) & (d->n_by_key - 1)) {
            kind_row *r = &d->kinds[d->by_key[i] - 1];
            if (r->source_id == source_id && r->situation == situation && strcmp(r->held, held) == 0 && strcmp(r->older, older) == 0) {
                d->last = d->by_key[i];
                return r;
            }
        }
    kind_row *r = kind_push(d, d->next_kind, source_id, situation, held, older);
    if (r) {
        r->is_new = 1;
        d->last = d->n_kinds;
    }
    return r;
}

#define COPY_COLUMNS                                                                                         \
    " v.id, v.version_no, COALESCE(v.current_seq,0), v.held_ms IS NOT NULL, c.media_id, c.state, c.last_full_check_ms IS NOT NULL," \
    " c.encrypted<>0"

/* Work out the kind of every file that changed again, and how many files
 * each kind has now. 0, or -1 (then nothing may be committed). */
static int settle(bd_catalog *cat)
{
    struct bd_dirty *d = cat->dirty;
    if (!d || !d->n || d->settling) return 0;
    if (kinds_read(cat, d) != 0) return -1;
    if (!d->read &&
        sqlite3_prepare_v3(cat->db, "SELECT n.is_dir, n.source_id, n.deleted, n.left_out, n.deleted_ack, n.unread, n.cloud,"
                                    " COALESCE(n.current_version_id,0), COALESCE(n.kind,0), n.size, " NOW("n") "," COPY_COLUMNS
                                    " FROM main.nodes n LEFT JOIN main.versions v ON v.node_id=n.id"
                                    " LEFT JOIN main.copies c INDEXED BY copies_version ON c.version_id=v.id WHERE n.id=?1",
                           -1, SQLITE_PREPARE_PERSISTENT, &d->read, NULL) != SQLITE_OK)
        return -1;
    if (!d->set && sqlite3_prepare_v3(cat->db, "UPDATE main.nodes SET kind=?2 WHERE id=?1", -1, SQLITE_PREPARE_PERSISTENT, &d->set, NULL) !=
                       SQLITE_OK)
        return -1;
    d->settling = 1;
    raw_copy *c = NULL;
    size_t cap = 0;
    text held = {NULL, 0, 0}, older = {NULL, 0, 0};
    int rc = 0;
    for (size_t i = 0; rc == 0 && i < d->n; i++) {
        dirty_file was = d->v[i];
        sqlite3_stmt *q = d->read;
        bd_pass_file f;
        int64_t kind = 0, size = 0, now = 0;
        size_t n = 0;
        int there = 0, cur_no = -1, st;
        memset(&f, 0, sizeof(f));
        sqlite3_bind_int64(q, 1, was.id);
        while ((st = sqlite3_step(q)) == SQLITE_ROW) {
            if (!there) {
                there = 1;
                if (sqlite3_column_int(q, 0)) break; /* a folder */
                f.source_id = sqlite3_column_int64(q, 1);
                f.deleted = sqlite3_column_int(q, 2);
                f.left_out = sqlite3_column_int(q, 3);
                f.deleted_ack = sqlite3_column_int(q, 4);
                f.unread_why = sqlite3_column_int(q, 5);
                f.online = sqlite3_column_int(q, 6);
                f.current = sqlite3_column_int64(q, 7);
                kind = sqlite3_column_int64(q, 8);
                size = sqlite3_column_int64(q, 9);
                now = sqlite3_column_int64(q, 10);
            }
            if (sqlite3_column_type(q, 11) == SQLITE_NULL) continue;
            int64_t version_id = sqlite3_column_int64(q, 11);
            int version_no = sqlite3_column_int(q, 12), is_held = sqlite3_column_int(q, 14);
            if (version_id == f.current) {
                cur_no = version_no;
                f.cur_held = is_held;
            }
            if (sqlite3_column_type(q, 15) == SQLITE_NULL) continue;
            if (n == cap) {
                size_t more = cap ? cap * 2 : 16;
                raw_copy *p = realloc(c, more * sizeof(*p));
                if (!p) { rc = -1; break; }
                c = p;
                cap = more;
            }
            raw_copy *x = &c[n++];
            const char *state = (const char *)sqlite3_column_text(q, 16);
            x->version_id = version_id;
            x->version_no = version_no;
            x->seq = sqlite3_column_int64(q, 13);
            x->held = is_held;
            x->media_id = sqlite3_column_int64(q, 15);
            x->state = !state || strcmp(state, "ok") == 0 ? 'g' : state[0];
            x->read_back = sqlite3_column_int(q, 17);
            x->sealed = sqlite3_column_int(q, 18);
        }
        int folder = st == SQLITE_ROW && rc == 0;
        if (sqlite3_reset(q) != SQLITE_OK) rc = -1;
        if (rc != 0) break;
        /* What was counted for it, off. */
        if (!was.known) {
            was.kind = kind;
            was.size = size;
            was.now = now;
        }
        kind_row *r = NULL;
        if (there && !folder) {
            if (write_keys(c, n, f.current, cur_no, &held, &older) != 0 ||
                !(r = kind_of(d, f.source_id, bd_situation(&f), held.p, older.p))) {
                rc = -1;
                break;
            }
            r->files++;
            r->bytes += size;
            r->now += now;
            r->changed = 1;
            int64_t id = r->id;
            if (id != kind) {
                sqlite3_bind_int64(d->set, 1, was.id);
                sqlite3_bind_int64(d->set, 2, id);
                if (sqlite3_step(d->set) != SQLITE_DONE) rc = -1;
                sqlite3_reset(d->set);
            }
        }
        if (was.kind) {
            kind_row *o = kind_by_id(d, was.kind);
            if (!o) { rc = -1; break; }
            o->files--;
            o->bytes -= was.size;
            o->now -= was.now;
            o->changed = 1;
        }
    }
    free(c);
    free(held.p);
    free(older.p);
    sqlite3_stmt *set = NULL, *drop = NULL;
    if (rc == 0 && (sqlite3_prepare_v2(cat->db, "INSERT INTO main.kinds(id, source_id, situation, held, older, files, bytes, bytes_now)"
                                                " VALUES(?1,?2,?3,?4,?5,?6,?7,?8) ON CONFLICT(id) DO UPDATE SET files=excluded.files,"
                                                " bytes=excluded.bytes, bytes_now=excluded.bytes_now", -1, &set, NULL) != SQLITE_OK ||
                    sqlite3_prepare_v2(cat->db, "DELETE FROM main.kinds WHERE id=?1", -1, &drop, NULL) != SQLITE_OK))
        rc = -1;
    int dropped = 0;
    for (size_t i = 0; rc == 0 && i < d->n_kinds; i++) {
        kind_row *r = &d->kinds[i];
        if (!r->changed) continue;
        r->changed = 0;
        if (r->files < 0) rc = -1;
        sqlite3_stmt *q = r->files ? set : drop;
        if (!r->files) dropped = 1;
        if (!r->files && r->is_new) continue;
        r->is_new = 0;
        sqlite3_bind_int64(q, 1, r->id);
        if (r->files) {
            sqlite3_bind_int64(q, 2, r->source_id);
            sqlite3_bind_int(q, 3, r->situation);
            sqlite3_bind_text(q, 4, r->held, -1, SQLITE_STATIC);
            sqlite3_bind_text(q, 5, r->older, -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 6, r->files);
            sqlite3_bind_int64(q, 7, r->bytes);
            sqlite3_bind_int64(q, 8, r->now);
        }
        if (sqlite3_step(q) != SQLITE_DONE) rc = -1;
        sqlite3_reset(q);
    }
    sqlite3_finalize(set);
    sqlite3_finalize(drop);
    d->settling = 0;
    if (rc == 0) dirty_clear(d);
    /* A kind no file is of any more is gone; its number is not used again
     * while this catalog is open. */
    if (dropped || rc != 0) kinds_forget(d);
    return rc;
}

/* The kinds as of now, also inside a transaction (but not inside a
 * savepoint, which could be taken back alone: they are done after it). */
static int settle_now(bd_catalog *cat)
{
    return cat->dirty && !cat->dirty->in_savepoint ? settle(cat) : 0;
}

int bd_commit(bd_catalog *cat)
{
    bd_db_lock(cat);
    int rc = settle(cat) == 0 && sqlite3_exec(cat->db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
    if (rc == 0 && cat->dirty) {
        cat->dirty->savepoint[0] = '\0';
        cat->dirty->in_savepoint = 0;
    }
    bd_db_unlock(cat);
    return rc;
}

int bd_begin(bd_catalog *cat)
{
    if (!sqlite3_get_autocommit(cat->db)) return 0;
    return sqlite3_exec(cat->db, "BEGIN", NULL, NULL, NULL) == SQLITE_OK ? 1 : -1;
}

int bd_end(bd_catalog *cat, int own, int ok)
{
    if (own < 0) return -1;
    if (!own) return ok ? 0 : -1;
    if (ok && bd_commit(cat) == 0) return 0;
    if (!sqlite3_get_autocommit(cat->db)) sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
    return -1;
}

int bd_step_change(bd_catalog *cat, sqlite3_stmt *q)
{
    int own = bd_begin(cat), rc = sqlite3_step(q);
    sqlite3_reset(q); /* a transaction is not taken back while it runs */
    return bd_end(cat, own, rc == SQLITE_DONE) == 0 ? SQLITE_DONE : rc == SQLITE_DONE ? SQLITE_ERROR : rc;
}

/* bd_exec's: SAVEPOINT name, RELEASE name and ROLLBACK TO name go through
 * here, so that one that began the transaction ends as a commit does. */
int bd_savepoint(bd_catalog *cat, const char *sql)
{
    struct bd_dirty *d = cat->dirty;
    int rc;
    bd_db_lock(cat);
    if (!d) {
        rc = sqlite3_exec(cat->db, sql, NULL, NULL, NULL);
    } else if (strncmp(sql, "SAVEPOINT ", 10) == 0) {
        int first = sqlite3_get_autocommit(cat->db);
        rc = sqlite3_exec(cat->db, sql, NULL, NULL, NULL);
        if (rc == SQLITE_OK && first) snprintf(d->savepoint, sizeof(d->savepoint), "%s", sql + 10);
        else if (rc == SQLITE_OK) d->in_savepoint++;
    } else if (strncmp(sql, "RELEASE ", 8) == 0) {
        int first = strcmp(d->savepoint, sql + 8) == 0;
        rc = first && settle(cat) != 0 ? SQLITE_ERROR : sqlite3_exec(cat->db, sql, NULL, NULL, NULL);
        if (rc == SQLITE_OK && first) d->savepoint[0] = '\0';
        else if (rc == SQLITE_OK && d->in_savepoint) d->in_savepoint--;
    } else {
        rc = sqlite3_exec(cat->db, sql, NULL, NULL, NULL);
        cat->memo_rolled++;
        /* Back where the transaction began. */
        if (rc == SQLITE_OK && strcmp(d->savepoint, sql + 12) == 0) {
            dirty_clear(d);
            kinds_forget(d);
        }
    }
    bd_db_unlock(cat);
    return rc == SQLITE_OK ? 0 : -1;
}

/* ---- what follows from each kind, as the drives stand now ---------------- */

/* A file whose contents now have no copy of its own to restore from, while
 * another file with the same contents has one (critique 0.26.0, 18). */
typedef struct { int64_t node_id, kind; char *path; } borrower;

struct bd_facts {
    int64_t key;
    int users;
    bd_catalog *cat;
    bd_pass *w;
    bd_held *v; /* by kind */
    size_t n;
    borrower *borrow; /* by node_id; looked up when first asked for */
    size_t n_borrow;
    int borrow_known;
};

static void facts_free(bd_facts *f)
{
    if (!f || --f->users > 0) return;
    for (size_t i = 0; i < f->n; i++) free((void *)f->v[i].f.copies);
    free(f->v);
    for (size_t i = 0; i < f->n_borrow; i++) free(f->borrow[i].path);
    free(f->borrow);
    bd_pass_close(f->w);
    free(f);
}

void bd_facts_done(bd_catalog *cat, bd_facts *f)
{
    if (!f) return;
    bd_db_lock(cat);
    facts_free(f);
    bd_db_unlock(cat);
}

void bd_facts_forget(bd_catalog *cat)
{
    facts_free(cat->facts);
    cat->facts = NULL;
}

/* One version's copies, from key on, up to what ends them. */
static const char *read_copies(const bd_pass *w, const char *p, bd_pass_copy **v, size_t *n, size_t *cap, bd_pass_copy like)
{
    while (*p >= '0' && *p <= '9') {
        bd_pass_copy c = like;
        int64_t id = 0;
        for (; *p >= '0' && *p <= '9'; p++) id = id * 10 + (*p - '0');
        c.drive = bd_pass_drive_index(w, id);
        c.ok = *p == 'g';
        c.missing = *p == 'm';
        if (*p) p++;
        c.read_back = *p == 'r';
        if (*p == 'r') p++;
        c.sealed = *p == 's';
        if (*p == 's') p++;
        if (*n == *cap) {
            size_t more = *cap ? *cap * 2 : 4;
            bd_pass_copy *t = realloc(*v, more * sizeof(*t));
            if (!t) return NULL;
            *v = t;
            *cap = more;
        }
        (*v)[(*n)++] = c;
        if (*p == ',') p++;
    }
    return p;
}

/* The versions in a kind have no numbers of their own: the current one is
 * BD_KIND_CURRENT, the others follow in the order of its key; and by
 * version_no only whether it is above the current one's is known. */
#define CUR_NO 1000000

static int held_read(bd_pass *w, bd_held *h, const char *held, const char *older)
{
    bd_pass_copy *v = NULL, like;
    size_t n = 0, cap = 0;
    int rank = 0;
    memset(&like, 0, sizeof(like));
    like.version_id = BD_KIND_CURRENT;
    like.version_no = CUR_NO;
    like.seq = INT64_MAX / 2;
    like.held = (h->situation & BD_KIND_HELD) != 0;
    if (!read_copies(w, held, &v, &n, &cap, like)) goto fail;
    for (const char *p = older; *p;) {
        int no = CUR_NO - 1;
        like.held = 0;
        if (*p == 'n') { no = CUR_NO + 1; p++; }
        if (*p == 'h') { like.held = 1; p++; }
        const char *from = p;
        int times = 1;
        for (int k = 0; k < times; k++) {
            rank++;
            like.version_id = BD_KIND_CURRENT + rank;
            like.seq = INT64_MAX / 2 - rank;
            like.version_no = no > CUR_NO ? CUR_NO + CUR_NO - rank : CUR_NO - rank;
            p = read_copies(w, from, &v, &n, &cap, like);
            if (!p) goto fail;
            if (k == 0 && *p == '*') times = atoi(p + 1);
        }
        if (*p == '*') for (p++; *p >= '0' && *p <= '9'; p++) {}
        if (*p == '|') p++;
        else if (*p) goto fail;
    }
    h->f.version_no = CUR_NO;
    bd_pass_settle(w, &h->f, v, (int)n);
    return 0;
fail:
    free(v);
    return -1;
}

static bd_facts *facts_make(bd_catalog *cat)
{
    bd_facts *t = calloc(1, sizeof(*t));
    sqlite3_stmt *q = NULL;
    size_t cap = 0;
    int rc = SQLITE_ERROR;
    if (!t) return NULL;
    t->users = 1;
    t->cat = cat;
    t->w = bd_pass_open(cat);
    if (!t->w || sqlite3_prepare_v2(cat->db, "SELECT k.id, k.source_id, k.situation, k.held, k.older, k.files, k.bytes, k.bytes_now, s.active IS NOT 0"
                                             " FROM kinds k LEFT JOIN sources s ON s.id=k.source_id ORDER BY k.id",
                                    -1, &q, NULL) != SQLITE_OK)
        goto done;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (t->n == cap) {
            size_t c = cap ? cap * 2 : 32;
            bd_held *p = realloc(t->v, c * sizeof(*p));
            if (!p) break;
            t->v = p;
            cap = c;
        }
        bd_held *h = &t->v[t->n];
        memset(h, 0, sizeof(*h));
        h->kind = sqlite3_column_int64(q, 0);
        h->source_id = h->f.source_id = sqlite3_column_int64(q, 1);
        int s = h->situation = sqlite3_column_int(q, 2);
        h->active = sqlite3_column_int(q, 8);
        h->f.files = sqlite3_column_int64(q, 5);
        h->f.bytes = sqlite3_column_int64(q, 6);
        h->f.bytes_now = sqlite3_column_int64(q, 7);
        h->f.deleted = (s & BD_KIND_DELETED) != 0;
        h->f.left_out = (s & BD_KIND_LEFT_OUT) != 0;
        h->f.deleted_ack = (s & BD_KIND_SEEN) != 0;
        h->f.unread_why = (s & BD_KIND_UNREAD) != 0;
        h->f.unread_size = -1;
        h->f.online = s & BD_KIND_CLOUD ? 1 : s & BD_KIND_CLOUD_CHANGED ? 2 : 0;
        h->f.current = s & BD_KIND_NEVER_READ ? 0 : BD_KIND_CURRENT;
        h->f.cur_held = (s & BD_KIND_HELD) != 0;
        h->f.rel_path = "";
        if (held_read(t->w, h, (const char *)sqlite3_column_text(q, 3), (const char *)sqlite3_column_text(q, 4)) != 0) break;
        t->n++;
    }
done:
    sqlite3_finalize(q);
    if (rc == SQLITE_DONE) return t;
    facts_free(t);
    return NULL;
}

bd_facts *bd_facts_get(bd_catalog *cat)
{
    bd_facts *f = NULL;
    bd_db_lock(cat);
    if (settle_now(cat) == 0) {
        int64_t key = bd_memo_key(cat);
        if (!cat->facts || cat->facts->key != key) {
            f = facts_make(cat);
            if (f) {
                f->key = key;
                bd_facts_forget(cat);
                cat->facts = f;
            }
        } else {
            f = cat->facts;
        }
        if (f) f->users++;
    }
    bd_db_unlock(cat);
    return f;
}

bd_pass *bd_facts_drives(const bd_facts *f) { return f->w; }
size_t bd_facts_count(const bd_facts *f) { return f->n; }
const bd_held *bd_facts_at(const bd_facts *f, size_t i) { return &f->v[i]; }

const bd_held *bd_held_get(const bd_facts *f, int64_t kind)
{
    size_t lo = 0, hi = f->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (f->v[mid].kind < kind) lo = mid + 1;
        else hi = mid;
    }
    return lo < f->n && f->v[lo].kind == kind ? &f->v[lo] : NULL;
}

/* ---- files whose contents another file's copy has ------------------------- */

/* What it holds now is known, and has no copy of its own to restore from. */
static int borrower_kind(const bd_held *h)
{
    return h->f.current && !h->f.cur_restorable && h->f.oo < 2;
}

static int may_borrow(void *ctx, const bd_facts *t, const bd_held *h)
{
    (void)ctx;
    (void)t;
    return borrower_kind(h);
}

/* Some file of the kind has a copy that can be read now, or once its drive
 * is plugged in: with none there is nothing to borrow. */
static int may_lend(void *ctx, const bd_facts *t, const bd_held *h)
{
    (void)ctx;
    (void)t;
    return h->f.restorable;
}

typedef struct { borrower b; uint64_t key; int64_t version_id; char hash[BD_HASH_HEX_LEN + 1]; int found; } wanted;

/* Of a file's contents, enough to look for them. */
static uint64_t contents_key(const char *hash, int64_t size)
{
    uint64_t k = (uint64_t)size * 1099511628211u;
    for (int i = 0; i < 16 && hash[i]; i++) k = k << 4 ^ k >> 60 ^ (uint64_t)hash[i] * 0x9E3779B97F4A7C15u;
    return k ^ k >> 29;
}

static int cmp_borrower(const void *a, const void *b)
{
    const borrower *x = a, *y = b;
    return x->node_id < y->node_id ? -1 : x->node_id > y->node_id;
}

static void borrow_fill(bd_facts *t)
{
    bd_catalog *cat = t->cat;
    wanted *v = NULL;
    size_t n = 0, cap = 0, k = 0, mask = 0;
    uint32_t *slots = NULL; /* into v, from 1: the first with these contents */
    sqlite3_stmt *q = NULL, *own = NULL;
    if (t->borrow_known) return;
    t->borrow_known = 1;
    if (!bd_kinds_files(t, may_lend, NULL, NULL)) return;
    char *kinds = bd_kinds_json(t, may_borrow, NULL);
    if (!kinds || strcmp(kinds, "[]") == 0) goto done;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.kind, n.rel_path, v.size, v.hash, v.id FROM bd_ids(?1) j CROSS JOIN nodes n INDEXED BY nodes_kind"
                                    " ON n.kind=j.value CROSS JOIN versions v ON v.id=n.current_version_id",
                           -1, &q, NULL) != SQLITE_OK)
        goto done;
    sqlite3_bind_text(q, 1, kinds, -1, SQLITE_STATIC);
    while (bd_row(cat, q)) {
        const char *p = (const char *)sqlite3_column_text(q, 2), *hash = (const char *)sqlite3_column_text(q, 4);
        if (!p || !hash) continue;
        if (n == cap) {
            size_t c = cap ? cap * 2 : 64;
            wanted *m = realloc(v, c * sizeof(*m));
            if (!m) goto done;
            v = m;
            cap = c;
        }
        wanted *x = &v[n];
        memset(x, 0, sizeof(*x));
        x->b.node_id = sqlite3_column_int64(q, 0);
        x->b.kind = sqlite3_column_int64(q, 1);
        x->key = contents_key(hash, sqlite3_column_int64(q, 3));
        x->version_id = sqlite3_column_int64(q, 5);
        snprintf(x->hash, sizeof(x->hash), "%s", hash);
        if (!(x->b.path = bd_strdup(p))) goto done;
        n++;
    }
    sqlite3_finalize(q);
    q = NULL;
    if (!n || n > UINT32_MAX / 4) goto done;
    for (mask = 64; mask < n * 2; mask *= 2) {}
    slots = calloc(mask--, sizeof(*slots));
    if (!slots) goto done;
    for (size_t i = 0; i < n; i++) {
        size_t at = (size_t)v[i].key & mask;
        while (slots[at] && v[slots[at] - 1].key != v[i].key) at = (at + 1) & mask;
        if (!slots[at]) slots[at] = (uint32_t)i + 1;
    }
    if (sqlite3_prepare_v2(cat->db, "SELECT id, size, hash FROM versions", -1, &q, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "SELECT 1 WHERE " BD_SQL_RESTORABLE_OWN("?1"), -1, &own, NULL) != SQLITE_OK)
        goto done;
    while (bd_row(cat, q)) {
        const char *hash = (const char *)sqlite3_column_text(q, 2);
        if (!hash) continue;
        uint64_t key = contents_key(hash, sqlite3_column_int64(q, 1));
        size_t at = (size_t)key & mask;
        while (slots[at] && v[slots[at] - 1].key != key) at = (at + 1) & mask;
        wanted *x = slots[at] ? &v[slots[at] - 1] : NULL;
        if (!x || x->found || strcmp(x->hash, hash) != 0 || x->version_id == sqlite3_column_int64(q, 0)) continue;
        sqlite3_bind_int64(own, 1, sqlite3_column_int64(q, 0));
        x->found = sqlite3_step(own) == SQLITE_ROW;
        sqlite3_reset(own);
    }
    for (size_t i = 0; i < n; i++) {
        size_t at = (size_t)v[i].key & mask;
        while (v[slots[at] - 1].key != v[i].key) at = (at + 1) & mask;
        const wanted *first = &v[slots[at] - 1];
        if (first->found && strcmp(first->hash, v[i].hash) == 0) v[i].found = 1;
        k += (size_t)v[i].found;
    }
    if (k && (t->borrow = malloc(k * sizeof(*t->borrow))) != NULL) {
        for (size_t i = 0; i < n; i++) {
            if (!v[i].found) continue;
            t->borrow[t->n_borrow++] = v[i].b;
            v[i].b.path = NULL;
        }
        qsort(t->borrow, t->n_borrow, sizeof(*t->borrow), cmp_borrower);
    }
done:
    sqlite3_finalize(q);
    sqlite3_finalize(own);
    free(kinds);
    free(slots);
    for (size_t i = 0; i < n; i++) free(v[i].b.path);
    free(v);
}

int bd_borrows(bd_facts *t, int64_t node_id)
{
    bd_db_lock(t->cat);
    borrow_fill(t);
    bd_db_unlock(t->cat);
    borrower key = {node_id, 0, NULL};
    return t->n_borrow && bsearch(&key, t->borrow, t->n_borrow, sizeof(key), cmp_borrower) != NULL;
}

const bd_pass_file *bd_held_same(const bd_held *h, bd_pass_file *own)
{
    /* A restore gives its contents now, from where the other file's are. */
    *own = h->f;
    own->same = 1;
    own->restore_version = own->current;
    own->restore_available = 0;
    return own;
}

const bd_pass_file *bd_held_file(bd_facts *t, const bd_held *h, int64_t node_id, bd_pass_file *own)
{
    if (!borrower_kind(h) || !bd_borrows(t, node_id)) return &h->f;
    return bd_held_same(h, own);
}

int64_t bd_held_borrow(bd_facts *t, const bd_held *h, const char *under)
{
    if (!borrower_kind(h)) return 0;
    bd_db_lock(t->cat);
    borrow_fill(t);
    bd_db_unlock(t->cat);
    int64_t k = 0;
    size_t len = under ? strlen(under) : 0;
    for (size_t i = 0; i < t->n_borrow; i++)
        k += t->borrow[i].kind == h->kind && (!len || (strncmp(t->borrow[i].path, under, len) == 0 && t->borrow[i].path[len] == '/'));
    return k;
}

/* ---- in one word -------------------------------------------------------- */

bd_node_state bd_state_of(const bd_pass_file *f)
{
    if (f->deleted) return BD_STATE_DELETED;
    int on_drive = f->oo < 2 && f->cur_drive;
    if (f->cur_available) return f->cp > 0 ? BD_STATE_AVAILABLE : BD_STATE_NOT_COUNTED;
    if (f->same) return BD_STATE_SAME;
    if (f->place_only) return BD_STATE_PLACE_ONLY;
    if (f->restore_available) return BD_STATE_AVAILABLE_OLDER;
    if (f->bad_connected) return BD_STATE_BAD;
    if (f->cp > 0) return BD_STATE_OFFLINE;
    if (on_drive) return BD_STATE_NOT_COUNTED;
    if (f->cur_ok || f->older_ok) return BD_STATE_CHANGED;
    return BD_STATE_NO_COPY;
}

/* Files with only an older version on a plugged-in drive come before those
 * backed up on one that is not, so a folder whose files all changed since
 * their backup is not called backed up (critique 0.23.0, U116). */
bd_node_state bd_state_of_folder(const bd_folder_sum *s)
{
    static const bd_node_state FIRST[] = {BD_STATE_AVAILABLE_OLDER, BD_STATE_OFFLINE, BD_STATE_NOT_COUNTED, BD_STATE_CHANGED, BD_STATE_PLACE_ONLY};
    if (!s || s->as[BD_STATE_AVAILABLE] == s->files) return BD_STATE_AVAILABLE;
    if (s->as[BD_STATE_AVAILABLE] > 0) return BD_STATE_PARTIAL;
    for (size_t i = 0; i < sizeof(FIRST) / sizeof(FIRST[0]); i++)
        if (s->as[FIRST[i]] > 0) return FIRST[i];
    return BD_STATE_NO_COPY;
}

/* A drive's part in a kind: see bd_drive_part. */
bd_drive_part bd_held_on(const bd_facts *t, const bd_held *h, int64_t media_id)
{
    bd_drive_part p;
    memset(&p, 0, sizeof(p));
    int d = bd_pass_drive_index(t->w, media_id);
    for (int i = 0; d >= 0 && i < h->f.n_copies; i++) {
        const bd_pass_copy *c = &h->f.copies[i];
        if (c->drive != d) continue;
        p.any = 1;
        if (c->version_id != h->f.current) {
            if (c->ok) p.older = 1;
            continue;
        }
        if (c->ok) p.good = 1;
        else p.bad = 1;
        if (c->sealed) p.sealed = 1;
    }
    return p;
}

bd_status bd_safety_get(bd_catalog *cat, int64_t source_id, bd_safety *out)
{
    memset(out, 0, sizeof(*out));
    bd_db_lock(cat);
    bd_status s = bd_list_at_risk(cat, source_id, NULL, NULL, &out->risk);
    if (s == BD_OK) s = bd_unseen_get(cat, source_id, &out->unseen);
    if (s == BD_OK && out->risk.files_at_risk) s = bd_risk_roots_away_root(cat, source_id, NULL, NULL, &out->waiting);
    bd_db_unlock(cat);
    if (s != BD_OK) {
        memset(out, 0, sizeof(*out));
        out->problem = out->to_do = 1; /* not known to be well */
        return s;
    }
    const bd_unseen *u = &out->unseen;
    out->safe = out->risk.files_total - out->risk.files_at_risk;
    int unseen = u->files_not_yet || u->files_unreadable || u->files_cloud || u->folders || u->roots_not_scanned || u->roots_not_found ||
                 u->roots_held || u->roots_to_scan;
    out->problem = out->risk.files_at_risk > 0 || unseen;
    out->to_do = out->risk.files_at_risk > out->waiting || unseen;
    return s;
}

/* ---- for SQL -------------------------------------------------------------- */

/* As of now: a query runs on while something else changes a drive. */
static const bd_facts *facts_now(bd_catalog *cat)
{
    int64_t key = bd_memo_key(cat);
    if (cat->facts && cat->facts->key == key) return cat->facts;
    bd_facts *f = facts_make(cat);
    if (!f) return NULL;
    f->key = key;
    bd_facts_forget(cat);
    return cat->facts = f;
}

/* bd_fact(kind, what), bd_fact(kind, what, drive or root): BD_SQL_FACT. */
static void fact_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    bd_catalog *cat = sqlite3_user_data(ctx);
    const bd_facts *t = facts_now(cat);
    const bd_held *h = t ? bd_held_get(t, sqlite3_value_int64(argv[0])) : NULL;
    if (!h) return;
    int64_t arg = argc > 2 ? sqlite3_value_int64(argv[2]) : 0;
    bd_drive_part p;
    switch (sqlite3_value_int(argv[1])) {
    case BD_FACT_CP: sqlite3_result_int(ctx, h->f.cp); break;
    case BD_FACT_COPIES: sqlite3_result_int(ctx, h->f.copies_counted); break;
    case BD_FACT_OLDER: sqlite3_result_int(ctx, h->f.older_only); break;
    case BD_FACT_OO: sqlite3_result_int(ctx, h->f.oo); break;
    case BD_FACT_ANY_ON:
        p = bd_held_on(t, h, arg);
        sqlite3_result_int(ctx, p.any);
        break;
    case BD_FACT_AGAIN_ON:
        p = bd_held_on(t, h, arg);
        sqlite3_result_int(ctx, p.bad);
        break;
    case BD_FACT_GOOD_ON:
        p = bd_held_on(t, h, arg);
        sqlite3_result_int(ctx, p.good);
        break;
    case BD_FACT_HELD: sqlite3_result_int(ctx, h->f.cur_held); break;
    case BD_FACT_BACKED_UP: sqlite3_result_int(ctx, h->f.backed_up); break;
    case BD_FACT_RESTORABLE: sqlite3_result_int(ctx, h->f.restorable); break;
    case BD_FACT_RESTORE_RANK: sqlite3_result_int64(ctx, h->f.restore_version - BD_KIND_CURRENT); break;
    case BD_FACT_DISK: {
        /* A copy that counts is on the disk of drive arg. */
        int d = bd_pass_drive_index(t->w, arg), yes = 0;
        for (int i = 0; d >= 0 && i < h->f.n_copies && !yes; i++) {
            const bd_pass_copy *c = &h->f.copies[i];
            yes = c->version_id == h->f.current && bd_pass_counts(t->w, &h->f, c) &&
                  bd_pass_drive_at(t->w, c->drive)->disk == bd_pass_drive_at(t->w, d)->disk;
        }
        sqlite3_result_int(ctx, yes);
        break;
    }
    default: break;
    }
}

/* bd_gone(kind, mark, found in a mass change, drive): bd_gone_counts. */
static void gone_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    bd_catalog *cat = sqlite3_user_data(ctx);
    const bd_facts *t = facts_now(cat);
    const bd_held *h = t ? bd_held_get(t, sqlite3_value_int64(argv[0])) : NULL;
    (void)argc;
    sqlite3_result_int(ctx, h && bd_gone_counts(t->w, &h->f, sqlite3_value_int64(argv[1]), sqlite3_value_int(argv[2]),
                                                bd_pass_drive_index(t->w, sqlite3_value_int64(argv[3])), !sqlite3_value_int64(argv[3])));
}

int bd_facts_functions(bd_catalog *cat)
{
    return sqlite3_create_function_v2(cat->db, "bd_fact", 2, SQLITE_UTF8, cat, fact_fn, NULL, NULL, NULL) == SQLITE_OK &&
                   sqlite3_create_function_v2(cat->db, "bd_fact", 3, SQLITE_UTF8, cat, fact_fn, NULL, NULL, NULL) == SQLITE_OK &&
                   sqlite3_create_function_v2(cat->db, "bd_gone", 4, SQLITE_UTF8, cat, gone_fn, NULL, NULL, NULL) == SQLITE_OK
               ? 0
               : -1;
}

char *bd_kinds_json(const bd_facts *f, bd_kind_fn want, void *ctx)
{
    text t = {NULL, 0, 0};
    if (put(&t, "[", 1) != 0) return NULL;
    for (size_t i = 0; i < f->n; i++) {
        char one[32];
        if (!want(ctx, f, &f->v[i])) continue;
        int k = snprintf(one, sizeof(one), "%s%lld", t.n > 1 ? "," : "", (long long)f->v[i].kind);
        if (put(&t, one, (size_t)k) != 0) { free(t.p); return NULL; }
    }
    if (put(&t, "]", 1) != 0) { free(t.p); return NULL; }
    return t.p;
}

int64_t bd_kinds_files(const bd_facts *f, bd_kind_fn want, void *ctx, int64_t *bytes)
{
    int64_t n = 0;
    if (bytes) *bytes = 0;
    for (size_t i = 0; i < f->n; i++) {
        if (!want(ctx, f, &f->v[i])) continue;
        n += f->v[i].f.files;
        if (bytes) *bytes += f->v[i].f.bytes;
    }
    return n;
}

/* ---- the audit ------------------------------------------------------------- */

int bd_audit_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BRODALF_AUDIT");
        on = e && *e && strcmp(e, "0") != 0;
    }
    return on;
}

typedef struct {
    bd_catalog *cat;
    const bd_facts *t;
    int64_t *files, *bytes, *now; /* counted for each kind */
    text held, older;
    raw_copy *raw;
    size_t cap;
    sqlite3_stmt *kind; /* a file's kind */
    char *differs;
    size_t differs_cap;
    int bad;
} audit;

static int audit_say(audit *a, const bd_pass_file *f, const char *what, int64_t x, int64_t y)
{
    if (!a->bad++)
        snprintf(a->differs, a->differs_cap, "%s: %lld, counted %lld (file %lld, %s)", what, (long long)y, (long long)x, f ? (long long)f->node_id : 0,
                 f && f->rel_path ? f->rel_path : "");
    return 1;
}

static int audit_file(void *ctx, bd_pass *w, const bd_pass_file *f)
{
    audit *a = ctx;
    sqlite3_reset(a->kind);
    sqlite3_bind_int64(a->kind, 1, f->node_id);
    int64_t kind = sqlite3_step(a->kind) == SQLITE_ROW ? sqlite3_column_int64(a->kind, 0) : 0;
    const bd_held *h = bd_held_get(a->t, kind);
    if (!h) return audit_say(a, f, "no such kind", 0, kind);
    size_t at = (size_t)(h - a->t->v);
    a->files[at]++;
    a->bytes[at] += f->size;
    a->now[at] += f->size_now;
    const bd_pass_file *g = &h->f;
    /* What follows, from its rows and from its kind. */
    static const struct { const char *name; size_t off; } SAME[] = {
#define F(x) {#x, offsetof(bd_pass_file, x)}
        F(deleted), F(unread), F(online), F(cur_available), F(any_available), F(restore_available), F(cur_copy), F(cur_drive), F(any_copy), F(place_only),
        F(cur_ok), F(older_ok), F(copies_counted), F(bad_connected), F(oo), F(cp), F(older_only), F(backed_up), F(cur_held), F(restorable)
#undef F
    };
    if (h->source_id != f->source_id) return audit_say(a, f, "its root", h->source_id, f->source_id);
    for (size_t i = 0; i < sizeof(SAME) / sizeof(SAME[0]); i++) {
        int x = *(const int *)((const char *)g + SAME[i].off), y = *(const int *)((const char *)f + SAME[i].off);
        if (x != y) return audit_say(a, f, SAME[i].name, x, y);
    }
    int cur = f->restore_version == f->current, cur_kind = g->restore_version == g->current;
    if (cur != cur_kind) return audit_say(a, f, "the version a restore gives", cur_kind, cur);
    if (!cur && bd_restore_version_at(a->cat, f->node_id, g->restore_version) != f->restore_version)
        return audit_say(a, f, "the older version a restore gives", bd_restore_version_at(a->cat, f->node_id, g->restore_version), f->restore_version);
    (void)w;
    return 0;
}

int bd_audit(bd_catalog *cat, char *differs, size_t cap)
{
    audit a;
    sqlite3_stmt *roots = NULL;
    memset(&a, 0, sizeof(a));
    a.cat = cat;
    a.differs = differs;
    a.differs_cap = cap;
    if (cap) differs[0] = '\0';
    bd_db_lock(cat);
    bd_facts *t = bd_facts_get(cat);
    bd_pass *w = bd_pass_open(cat);
    a.t = t;
    if (t) {
        a.files = calloc(3 * t->n + 1, sizeof(*a.files));
        a.bytes = a.files ? a.files + t->n : NULL;
        a.now = a.files ? a.bytes + t->n : NULL;
    }
    if (!t || !w || !a.files || sqlite3_prepare_v2(cat->db, "SELECT kind FROM nodes WHERE id=?", -1, &a.kind, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "SELECT id FROM sources", -1, &roots, NULL) != SQLITE_OK) {
        if (!a.bad++) snprintf(differs, cap, "it cannot be read: %s", sqlite3_errmsg(cat->db));
    }
    while (!a.bad && sqlite3_step(roots) == SQLITE_ROW)
        if (bd_pass_files(w, sqlite3_column_int64(roots, 0), NULL, 1, audit_file, &a) != 0 && !a.bad++)
            snprintf(differs, cap, "its files cannot be read");
    for (size_t i = 0; !a.bad && i < t->n; i++) {
        const bd_pass_file *f = &t->v[i].f;
        if (a.files[i] != f->files) audit_say(&a, NULL, "files of a kind", f->files, a.files[i]);
        else if (a.bytes[i] != f->bytes) audit_say(&a, NULL, "bytes of a kind", f->bytes, a.bytes[i]);
        else if (a.now[i] != f->bytes_now) audit_say(&a, NULL, "bytes of a kind now", f->bytes_now, a.now[i]);
    }
    if (!a.bad) a.bad = bd_survey_audit(cat, differs, cap);
    /* Rows and columns that must agree. */
    static const struct { const char *what, *sql; } RULES[] = {
        {"a kind with no files, or below none", "SELECT id FROM kinds WHERE files<=0 OR bytes<0 OR bytes_now<0"},
        {"a folder with a kind", "SELECT id FROM nodes WHERE is_dir<>0 AND kind IS NOT NULL"},
        {"the current version of another file", "SELECT n.id FROM nodes n WHERE n.current_version_id IS NOT NULL AND"
                                                " NOT EXISTS(SELECT 1 FROM versions v WHERE v.id=n.current_version_id AND v.node_id=n.id)"},
        {"a file's size is not its version's", "SELECT n.id FROM nodes n JOIN versions v ON v.id=n.current_version_id WHERE n.is_dir=0 AND v.size<>n.size"},
    };
    for (size_t i = 0; !a.bad && i < sizeof(RULES) / sizeof(RULES[0]); i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, RULES[i].sql, -1, &q, NULL) != SQLITE_OK) continue;
        if (sqlite3_step(q) == SQLITE_ROW && !a.bad++) snprintf(differs, cap, "%s (%lld)", RULES[i].what, (long long)sqlite3_column_int64(q, 0));
        sqlite3_finalize(q);
    }
    sqlite3_finalize(a.kind);
    sqlite3_finalize(roots);
    free(a.files);
    bd_pass_close(w);
    bd_facts_done(cat, t);
    bd_db_unlock(cat);
    return a.bad;
}

void bd_audit_end(bd_catalog *cat)
{
    char differs[512];
    if (!bd_audit_on() || !cat->db || !cat->dirty) return;
    if (!sqlite3_get_autocommit(cat->db)) return; /* closed in the middle of something: it is taken back */
    /* One that cannot be read (damaged, as some tests make it) says nothing
     * about the counting. */
    int64_t reads = cat->reads_failed;
    if (!bd_audit(cat, differs, sizeof(differs)) || cat->reads_failed != reads) return;
    fprintf(stderr, "BRODALF_AUDIT: %s: %s\n", cat->path ? cat->path : "?", differs);
    abort();
}
