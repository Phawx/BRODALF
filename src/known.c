#include "known.h"

#include "internal.h"

#include <stdlib.h>
#include <string.h>

static uint64_t hash_path(const char *p, size_t n)
{
    uint64_t h = 1469598103934665603u ^ n;
    for (; n >= 8; n -= 8, p += 8) {
        uint64_t w;
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9E3779B97F4A7C15u;
        h ^= h >> 32;
    }
    for (; n; n--, p++) h = (h ^ (unsigned char)*p) * 1099511628211u;
    return h ^ h >> 29;
}

static int grow(void **p, size_t *cap, size_t need, size_t size, size_t first)
{
    if (need <= *cap) return 0;
    size_t c = *cap ? *cap + *cap / 2 : first;
    if (c < need) c = need;
    void *more = realloc(*p, c * size);
    if (!more) return -2;
    *p = more;
    *cap = c;
    return 0;
}

/* s and a 0 after it, kept; where. (size_t)-1: out of memory. */
static size_t keep(bd_known *k, const char *s, size_t n)
{
    size_t at = k->text_len;
    if (at + n + 1 > UINT32_MAX || grow((void **)&k->text, &k->text_cap, at + n + 1, 1, 4096) != 0) return (size_t)-1;
    memcpy(k->text + at, s, n);
    k->text[at + n] = '\0';
    k->text_len = at + n + 1;
    return at;
}

bd_known_folder *bd_known_find_folder(bd_known *k, const char *path, size_t len)
{
    if (!k->n_bucket) return NULL;
    for (uint32_t i = k->bucket[hash_path(path, len) & (k->n_bucket - 1)]; i; i = k->f[i - 1].next) {
        bd_known_folder *f = &k->f[i - 1];
        if (f->path_len == len && memcmp(k->text + f->path_at, path, len) == 0) return f;
    }
    return NULL;
}

/* The folder's place in f, made when it is not there; -2. */
static int64_t folder_at(bd_known *k, const char *path, size_t len)
{
    bd_known_folder *f = bd_known_find_folder(k, path, len);
    if (f) return f - k->f;
    if (k->n_f >= k->n_bucket) {
        size_t n = k->n_bucket ? k->n_bucket * 4 : 256;
        uint32_t *b = calloc(n, sizeof(*b));
        if (!b) return -2;
        free(k->bucket);
        k->bucket = b;
        k->n_bucket = n;
        for (size_t i = 0; i < k->n_f; i++) {
            size_t h = hash_path(k->text + k->f[i].path_at, k->f[i].path_len) & (n - 1);
            k->f[i].next = b[h];
            b[h] = (uint32_t)i + 1;
        }
    }
    size_t at = keep(k, path, len);
    if (at == (size_t)-1 || grow((void **)&k->f, &k->cap_f, k->n_f + 1, sizeof(*k->f), 64) != 0) return -2;
    f = &k->f[k->n_f];
    memset(f, 0, sizeof(*f));
    f->path_at = at;
    f->path_len = len;
    size_t h = hash_path(path, len) & (k->n_bucket - 1);
    f->next = k->bucket[h];
    k->bucket[h] = (uint32_t)++k->n_f;
    return (int64_t)k->n_f - 1;
}

int bd_known_put_folder(bd_known *k, const char *path, size_t len, int64_t node_id)
{
    int64_t i = folder_at(k, path, len);
    if (i < 0) return -2;
    k->f[i].node_id = node_id;
    return 0;
}

static int cmp_item(const bd_known *k, const bd_known_item *a, const char *name, int is_dir)
{
    int c = strcmp(bd_known_name(k, a), name);
    return c ? c : (int)(a->flags & BD_KNOWN_DIR) - (is_dir ? 1 : 0);
}

typedef struct {
    const char *name;
    uint32_t dir, at;
} name_key;

static int by_name(const void *a, const void *b)
{
    const name_key *x = a, *y = b;
    int c = strcmp(x->name, y->name);
    return c ? c : (int)x->dir - (int)y->dir;
}

/* order: folder by folder, by name in each. */
static int put_in_order(bd_known *k)
{
    if (!(k->order = malloc((k->n ? k->n : 1) * sizeof(*k->order)))) return -2;
    for (size_t i = 0; i < k->n; i++) k->f[k->v[i].folder].n++;
    uint32_t at = 0;
    for (size_t i = 0; i < k->n_f; i++) {
        k->f[i].first = at;
        at += k->f[i].n;
        k->f[i].n = 0;
    }
    for (size_t i = 0; i < k->n; i++) {
        bd_known_folder *f = &k->f[k->v[i].folder];
        k->order[f->first + f->n++] = (uint32_t)i;
    }
    name_key *s = NULL;
    size_t cap = 0;
    for (size_t i = 0; i < k->n_f; i++) {
        bd_known_folder *f = &k->f[i];
        uint32_t *o = k->order + f->first;
        uint32_t j = 1;
        while (j < f->n && cmp_item(k, &k->v[o[j - 1]], bd_known_name(k, &k->v[o[j]]), (int)(k->v[o[j]].flags & BD_KNOWN_DIR)) < 0) j++;
        if (j >= f->n) continue;
        if (grow((void **)&s, &cap, f->n, sizeof(*s), 256) != 0) {
            free(s);
            return -2;
        }
        for (j = 0; j < f->n; j++) {
            s[j].at = o[j];
            s[j].name = bd_known_name(k, &k->v[o[j]]);
            s[j].dir = k->v[o[j]].flags & BD_KNOWN_DIR;
        }
        qsort(s, f->n, sizeof(*s), by_name);
        for (j = 0; j < f->n; j++) o[j] = s[j].at;
    }
    free(s);
    return 0;
}

/* The columns of a row, as LOAD hands them over. */
enum { C_ID, C_PARENT, C_REL, C_DIR, C_SIZE, C_MTIME, C_VERSION, C_DELETED, C_LEFT_OUT, C_ACK, C_UNREAD, C_CLOUD, C_CTIME, C_TRAITS, C_BTIME,
       C_ATTRS, COLUMNS };
static const char LOAD[] = "SELECT bd_known(?2, id, parent_id, rel_path, is_dir, size, mtime_ns, current_version_id, deleted, left_out,"
                           " deleted_ack, unread, cloud, ctime_ns, efs<>0 OR data_bytes IS NOT NULL, btime_ns, attrs)"
                           " FROM nodes INDEXED BY nodes_parent WHERE source_id=?1";

static int take_row(bd_known *k, sqlite3_value **c)
{
    if (k->n >= UINT32_MAX - 1 || grow((void **)&k->v, &k->cap, k->n + 1, sizeof(*k->v), 256) != 0) return -2;
    const char *rel = (const char *)sqlite3_value_text(c[C_REL]);
    size_t len = (size_t)sqlite3_value_bytes(c[C_REL]);
    if (!rel) return -2;
    size_t dir = len;
    while (dir && rel[dir - 1] != '/') dir--;
    const char *name = rel + dir;
    if (dir) dir--;
    /* Rows come folder by folder, more or less. */
    const bd_known_folder *l = &k->f[k->last];
    if (l->path_len != dir || memcmp(k->text + l->path_at, rel, dir) != 0) {
        int64_t f = folder_at(k, rel, dir);
        if (f < 0) return -2;
        k->last = (size_t)f;
    }
    bd_known_item *v = &k->v[k->n];
    size_t name_at = keep(k, name, len - (size_t)(name - rel));
    if (name_at == (size_t)-1) return -2;
    int cloud = sqlite3_value_int(c[C_CLOUD]);
    v->id = sqlite3_value_int64(c[C_ID]);
    v->parent_id = sqlite3_value_int64(c[C_PARENT]);
    v->version_id = sqlite3_value_int64(c[C_VERSION]);
    v->size = sqlite3_value_int64(c[C_SIZE]);
    v->mtime_ns = sqlite3_value_int64(c[C_MTIME]);
    v->btime_ns = sqlite3_value_int64(c[C_BTIME]);
    v->ctime_ns = sqlite3_value_int64(c[C_CTIME]);
    v->name_at = (uint32_t)name_at;
    v->folder = (uint32_t)k->last;
    v->attrs = (uint32_t)sqlite3_value_int64(c[C_ATTRS]);
    v->flags = (sqlite3_value_int(c[C_DIR]) ? BD_KNOWN_DIR : 0) | (sqlite3_value_int(c[C_DELETED]) ? BD_KNOWN_DELETED : 0) |
               (sqlite3_value_int(c[C_LEFT_OUT]) ? BD_KNOWN_LEFT_OUT : 0) | (sqlite3_value_int(c[C_ACK]) ? BD_KNOWN_ACK : 0) |
               (sqlite3_value_int(c[C_UNREAD]) ? BD_KNOWN_UNREAD : 0) | (cloud == 1 ? BD_KNOWN_CLOUD : cloud ? BD_KNOWN_CLOUD_CHANGED : 0) |
               (sqlite3_value_type(c[C_CTIME]) != SQLITE_NULL ? BD_KNOWN_CTIME : 0) | (sqlite3_value_int(c[C_TRAITS]) ? BD_KNOWN_TRAITS : 0);
    if (!(v->flags & (BD_KNOWN_DIR | BD_KNOWN_DELETED))) k->live_files++;
    if (v->flags & BD_KNOWN_DIR) {
        int64_t f = folder_at(k, rel, len);
        if (f < 0) return -2;
        k->f[f].node_id = v->id;
    }
    k->n++;
    return 0;
}

/* bd_known(...), over all rows at once: a row handed to a function of
 * SQLite's costs half of one that comes out of sqlite3_step and is asked for
 * column by column. */
static void take_step(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    (void)argc;
    bd_known *k = sqlite3_value_pointer(argv[0], "bd_known");
    if (!k || take_row(k, argv + 1) != 0) sqlite3_result_error_nomem(ctx);
}

static void take_end(sqlite3_context *ctx)
{
    sqlite3_result_int(ctx, 1);
}

int bd_known_function(bd_catalog *cat)
{
    return sqlite3_create_function_v2(cat->db, "bd_known", COLUMNS + 1, SQLITE_UTF8, NULL, NULL, take_step, take_end, NULL) == SQLITE_OK ? 0 : -1;
}

int bd_known_load(bd_catalog *cat, int64_t source_id, bd_known *k)
{
    memset(k, 0, sizeof(*k));
    if (folder_at(k, "", 0) < 0) return -2;
    sqlite3_stmt *q = NULL;
    int rc = sqlite3_prepare_v2(cat->db, LOAD, -1, &q, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_pointer(q, 2, k, "bd_known", NULL);
        rc = sqlite3_step(q);
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_ROW) return rc == SQLITE_NOMEM ? -2 : -1;
    return put_in_order(k);
}

void bd_known_free(bd_known *k)
{
    free(k->v);
    free(k->order);
    free(k->text);
    free(k->f);
    free(k->bucket);
    memset(k, 0, sizeof(*k));
}

bd_known_item *bd_known_find(bd_known *k, const char *rel, int is_dir)
{
    const char *slash = strrchr(rel, '/'), *name = slash ? slash + 1 : rel;
    const bd_known_folder *f = bd_known_find_folder(k, rel, slash ? (size_t)(slash - rel) : 0);
    size_t lo = 0, hi = f ? f->n : 0;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        bd_known_item *v = &k->v[k->order[f->first + mid]];
        int c = cmp_item(k, v, name, is_dir);
        if (!c) return v;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

char *bd_known_rel(const bd_known *k, const bd_known_item *v)
{
    const bd_known_folder *f = &k->f[v->folder];
    const char *name = bd_known_name(k, v);
    size_t n = strlen(name);
    char *s = malloc(f->path_len + n + 2);
    if (!s) return NULL;
    memcpy(s, k->text + f->path_at, f->path_len);
    size_t at = f->path_len;
    if (at) s[at++] = '/';
    memcpy(s + at, name, n + 1);
    return s;
}
