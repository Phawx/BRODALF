/* The files a backup read again because they changed after the scan.
 *
 * The copy of the database a backup puts on the drive before its first file
 * (dbcopy.c) knows what the scan found. A file edited since is read again as
 * its turn comes and copied as it is then, and until the copy of the database
 * from the end is there, only the PC knows those contents. So each is noted
 * on the drive as well, before its copy is written: a line in
 * read-again-<job>.list, beside the copies of the database, with the file,
 * its checksum, and that of the contents it had before. When the backup is
 * cut off and the PC is lost, that tells a whole copy of the person's newest
 * contents from a copy that the disk damaged, or that anyone but BRODALF
 * changed on the drive, which has the same place and is not in any list
 * either (unlisted.c).
 *
 * A line is <check>\t<text>. The text of a copy that is encrypted is sealed
 * as the copy is. The check tells a line that was cut short, or that the disk
 * changed. The list is on the disk before the copies it names get their
 * names, and is BRODALF's own scratch file: it goes once the copy of the
 * database from the end of a backup, which knows all of it, is there. */
#include "internal.h"

#include "blake3.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define LIST_PREFIX "read-again-"
#define LIST_SUFFIX ".list"
#define LINE_MOST (1 << 20)

struct bd_reread_list {
    FILE *f;
    char *path;
    int fresh, waits; /* its name, or a line, is not on the disk yet */
};

static int64_t list_job(const char *name)
{
    size_t n = strlen(name), a = sizeof(LIST_PREFIX) - 1, b = sizeof(LIST_SUFFIX) - 1;
    uint64_t v = 0;
    if (n != a + 16 + b || strncmp(name, LIST_PREFIX, a) != 0 || strcmp(name + a + 16, LIST_SUFFIX) != 0) return 0;
    for (size_t i = a; i < a + 16; i++) {
        char c = name[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) return 0;
        v = v << 4 | (uint64_t)d;
    }
    return (int64_t)v;
}

static void check_of(const char *text, char out[17])
{
    blake3_hasher h;
    uint8_t v[8];
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, text, strlen(text));
    blake3_hasher_finalize(&h, v, sizeof(v));
    for (int i = 0; i < 8; i++) snprintf(out + 2 * i, 3, "%02x", v[i]);
}

/* ---- written ---------------------------------------------------------------- */

/* A path in one line: what would end it, or a field, as %XX. */
static char *path_out(const char *source, const char *rel)
{
    char *all = bd_sprintf("%s/%s", source, rel), *out = all ? malloc(3 * strlen(all) + 1) : NULL, *o = out;
    for (const char *p = all; o && *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == '%' || c == 0x7f) o += snprintf(o, 4, "%%%02x", c);
        else *o++ = (char)c;
    }
    if (o) *o = '\0';
    free(all);
    return out;
}

static char *seal_line(const uint8_t key[32], const char *text)
{
    size_t n = strlen(text), m = bd_sealed_size(n);
    uint8_t *sealed = malloc(m);
    char *out = malloc(2 * m + 2);
    int bad = !sealed || !out || bd_seal_mem(key, text, n, sealed) != 0;
    if (!bad) {
        out[0] = '*';
        for (size_t i = 0; i < m; i++) snprintf(out + 1 + 2 * i, 3, "%02x", sealed[i]);
    }
    free(sealed);
    if (bad) {
        free(out);
        return NULL;
    }
    return out;
}

int bd_reread_note(bd_catalog *cat, bd_reread_list **list, int64_t media_id, int64_t job, const uint8_t *key, const bd_reread *r)
{
    bd_reread_list *l = *list;
    if (!l) {
        sqlite3_stmt *q;
        int64_t uid = 0;
        if (!(l = *list = calloc(1, sizeof(*l)))) return -1;
        if (sqlite3_prepare_v2(cat->db, "SELECT uid FROM jobs WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, job);
            if (sqlite3_step(q) == SQLITE_ROW) uid = sqlite3_column_int64(q, 0);
            sqlite3_finalize(q);
        }
        char *root = bd_connected_root(cat, media_id), *dir = root ? bd_media_catalog_dir(cat, root) : NULL, name[64];
        snprintf(name, sizeof(name), LIST_PREFIX "%016llx" LIST_SUFFIX, (unsigned long long)uid);
        if (dir && uid) l->path = bd_path_join(dir, name);
        if (l->path && (l->f = bd_fopen_new(l->path)) != NULL) l->fresh = 1;
        free(dir);
        free(root);
    }
    if (!l->f) return -1; /* it was said once, below: the copies are what matters */
    char *path = path_out(r->source, r->rel), *line = NULL, check[17];
    char *text = path ? bd_sprintf("%s\t%s\t%lld\t%lld\t%lld\t%s", r->hash, r->was, (long long)r->size, (long long)r->mtime_ns, (long long)r->at_ms, path) : NULL;
    if (text && key) {
        line = seal_line(key, text);
        free(text);
        text = line;
    }
    int ok = 0;
    if (text) {
        check_of(text, check);
        ok = fprintf(l->f, "%s\t%s\n", check, text) > 0 && fflush(l->f) == 0;
        l->waits = 1;
    }
    free(text);
    free(path);
    if (!ok) {
        bd_applog("the list of files read again on the drive cannot be written (%s)", strerror(errno));
        fclose(l->f);
        l->f = NULL;
    }
    return ok ? 0 : -1;
}

void bd_reread_flush(bd_reread_list *l)
{
    if (!l || !l->f || !l->waits) return;
    l->waits = 0;
    bd_fsync(l->f);
    if (!l->fresh) return;
    l->fresh = 0;
    char *dir = bd_folder_of(l->path);
    if (dir) bd_fsync_dir(dir);
    free(dir);
    bd_fsync_volume(l->path);
}

void bd_reread_close(bd_reread_list *l)
{
    if (!l) return;
    if (l->f) fclose(l->f);
    free(l->path);
    free(l);
}

/* ---- read ------------------------------------------------------------------- */

typedef struct {
    const char *dir;
    const uint8_t *key;
    bd_rereads *out;
    int bad;
} reading;

static int hex_digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* The text of a sealed line; NULL when the key does not open it. */
static char *open_line(const uint8_t key[32], const char *hex)
{
    size_t n = strlen(hex) / 2;
    uint8_t *in = malloc(n + 1), *out = malloc(n + 1);
    int64_t got = -1;
    for (size_t i = 0; in && i < n; i++) {
        int a = hex_digit(hex[2 * i]), b = hex_digit(hex[2 * i + 1]);
        if (a < 0 || b < 0) n = 0;
        else in[i] = (uint8_t)(a << 4 | b);
    }
    if (in && out && n) got = bd_unseal_mem(key, in, n, out);
    free(in);
    if (got < 0) {
        free(out);
        return NULL;
    }
    out[got] = '\0';
    return (char *)out;
}

static void path_in(char *p)
{
    char *o = p;
    for (; *p; p++) {
        if (*p == '%' && hex_digit(p[1]) >= 0 && hex_digit(p[2]) >= 0) {
            *o++ = (char)(hex_digit(p[1]) << 4 | hex_digit(p[2]));
            p += 2;
        } else *o++ = *p;
    }
    *o = '\0';
}

static int is_hash(const char *s) { return strlen(s) == BD_HASH_HEX_LEN && strspn(s, "0123456789abcdef") == BD_HASH_HEX_LEN; }

static void line_read(reading *r, int64_t job, char *line)
{
    char check[17], *text = strchr(line, '\t'), *opened = NULL, *f[6] = {0};
    if (!text) return;
    *text++ = '\0';
    check_of(text, check);
    if (strcmp(check, line) != 0) return; /* cut short, or damaged */
    if (*text == '*') {
        if (!r->key || !(opened = open_line(r->key, text + 1))) {
            r->out->locked++;
            return;
        }
        text = opened;
    }
    for (int i = 0; i < 6 && text; i++) {
        f[i] = text;
        if (i < 5 && (text = strchr(text, '\t')) != NULL) *text++ = '\0';
    }
    if (f[5]) path_in(f[5]);
    char *slash = f[5] ? strchr(f[5], '/') : NULL;
    if (slash && is_hash(f[0]) && is_hash(f[1])) {
        bd_rereads *o = r->out;
        if (o->n == o->cap) {
            size_t cap = o->cap ? o->cap * 2 : 64;
            bd_reread *v = realloc(o->v, cap * sizeof(*v));
            if (!v) r->bad = 1;
            else {
                o->v = v;
                o->cap = cap;
            }
        }
        if (!r->bad) {
            bd_reread *x = &o->v[o->n];
            memset(x, 0, sizeof(*x));
            *slash = '\0';
            snprintf(x->hash, sizeof(x->hash), "%s", f[0]);
            snprintf(x->was, sizeof(x->was), "%s", f[1]);
            x->size = strtoll(f[2], NULL, 10);
            x->mtime_ns = strtoll(f[3], NULL, 10);
            x->at_ms = strtoll(f[4], NULL, 10);
            x->job_uid = job;
            x->source = bd_strdup(f[5]);
            x->rel = bd_strdup(slash + 1);
            if (!x->source || !x->rel || x->size < 0) {
                r->bad |= x->size >= 0;
                free(x->source);
                free(x->rel);
            } else o->n++;
        }
    }
    free(opened);
}

static int list_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    reading *r = ctx;
    int64_t job = st->is_dir || !st->is_file ? 0 : list_job(rel);
    if (st->is_dir) return BD_WALK_SKIP;
    if (!job) return 0;
    r->out->lists++;
    char *path = bd_path_join(r->dir, rel), *line = path ? malloc(LINE_MOST) : NULL;
    FILE *f = line ? bd_fopen(path, "rb") : NULL;
    while (f && fgets(line, LINE_MOST, f)) {
        size_t n = strlen(line);
        if (!n || line[n - 1] != '\n') continue; /* the last, cut short */
        line[n - 1] = '\0';
        line_read(r, job, line);
    }
    if (!f || ferror(f)) r->bad = 1;
    if (f) fclose(f);
    free(line);
    free(path);
    return 0;
}

static void list_err(void *ctx, const char *path, const char *message)
{
    (void)path;
    (void)message;
    ((reading *)ctx)->bad = 1;
}

static int by_time(const void *a, const void *b)
{
    const bd_reread *x = a, *y = b;
    return x->at_ms != y->at_ms ? (x->at_ms < y->at_ms ? -1 : 1) : x->seq < y->seq ? -1 : x->seq > y->seq;
}

int bd_rereads_read(const char *dir, const uint8_t *key, bd_rereads *out)
{
    reading r = {dir, key, out, 0};
    memset(out, 0, sizeof(*out));
    if (bd_walk(dir, list_cb, list_err, &r) != 0) r.bad = 1;
    for (size_t i = 0; i < out->n; i++) out->v[i].seq = i;
    if (out->n) qsort(out->v, out->n, sizeof(*out->v), by_time);
    return r.bad ? -1 : 0;
}

static int there_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    if (st->is_dir) return BD_WALK_SKIP;
    *(int *)ctx |= st->is_file && list_job(rel);
    return 0;
}

int bd_rereads_there(const char *dir)
{
    int any = 0;
    bd_walk(dir, there_cb, NULL, &any);
    return any;
}

void bd_rereads_free(bd_rereads *r)
{
    for (size_t i = 0; i < r->n; i++) {
        free(r->v[i].source);
        free(r->v[i].rel);
    }
    free(r->v);
    memset(r, 0, sizeof(*r));
}

/* ---- dealt with --------------------------------------------------------------- */

/* The file with these contents is known. */
static int reread_known(sqlite3_stmt *q, const bd_reread *r, const char *hash)
{
    sqlite3_reset(q);
    sqlite3_bind_text(q, 1, r->source, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, r->rel, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 3, hash, -1, SQLITE_STATIC);
    int known = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_reset(q);
    return known;
}

typedef struct { const bd_reread *r; } of_file;

static int same_file(const bd_reread *a, const bd_reread *b)
{
    int c = strcmp(a->source, b->source);
    return c ? c : strcmp(a->rel, b->rel);
}

/* The last of a file first. */
static int by_file(const void *a, const void *b)
{
    const bd_reread *x = ((const of_file *)a)->r, *y = ((const of_file *)b)->r;
    int c = same_file(x, y);
    return c ? c : by_time(y, x);
}

int64_t bd_rereads_unknown(bd_catalog *cat, const char *dir, const uint8_t *key, int64_t *before)
{
    bd_rereads all;
    sqlite3_stmt *q;
    int64_t n = 0;
    bd_rereads_read(dir, key, &all);
    n = all.locked;
    *before = 0;
    of_file *f = calloc(all.n + 1, sizeof(*f));
    for (size_t i = 0; f && i < all.n; i++) f[i].r = &all.v[i];
    if (f) qsort(f, all.n, sizeof(*f), by_file);
    if (all.n && f && sqlite3_prepare_v2(cat->db, BD_SQL_REREAD_KNOWN, -1, &q, NULL) == SQLITE_OK) {
        for (size_t i = 0; i < all.n; i++) {
            if ((i && same_file(f[i].r, f[i - 1].r) == 0) || reread_known(q, f[i].r, f[i].r->hash)) continue;
            n++;
            *before += reread_known(q, f[i].r, f[i].r->was);
        }
        sqlite3_finalize(q);
    }
    free(f);
    bd_rereads_free(&all);
    return n;
}

typedef struct { bd_catalog *cat; const char *dir; const bd_rereads *all; sqlite3_stmt *known, *job; int looked; char *drop[64]; int n; } tidying;

static int tidy_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    tidying *t = ctx;
    if (st->is_dir) return BD_WALK_SKIP;
    int64_t job = st->is_file ? list_job(rel) : 0;
    if (!job || t->n == 64) return 0;
    /* A line of a file that never came to be stays unknown: of a backup this
     * database knows, once the drive was gone through. */
    sqlite3_reset(t->job);
    sqlite3_bind_int64(t->job, 1, job);
    int ours = t->looked && sqlite3_step(t->job) == SQLITE_ROW, done = 1;
    for (size_t i = 0; i < t->all->n && done && !ours; i++)
        if (t->all->v[i].job_uid == job) done = reread_known(t->known, &t->all->v[i], t->all->v[i].hash);
    if (done && (t->drop[t->n] = bd_path_join(t->dir, rel)) != NULL) t->n++;
    return 0;
}

void bd_rereads_tidy(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id), *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    bd_rereads all;
    memset(&all, 0, sizeof(all));
    if (dir && bd_rereads_read(dir, cat->have_key ? cat->key : NULL, &all) == 0 && all.lists && !all.locked) {
        tidying t;
        memset(&t, 0, sizeof(t));
        t.cat = cat;
        t.dir = dir;
        t.all = &all;
        t.looked = !bd_unlisted_due(cat, media_id);
        if (sqlite3_prepare_v2(cat->db, BD_SQL_REREAD_KNOWN, -1, &t.known, NULL) == SQLITE_OK &&
            sqlite3_prepare_v2(cat->db, "SELECT 1 FROM jobs WHERE uid=?", -1, &t.job, NULL) == SQLITE_OK)
            bd_walk(dir, tidy_cb, NULL, &t);
        sqlite3_finalize(t.known);
        sqlite3_finalize(t.job);
        for (int i = 0; i < t.n; i++) {
            bd_remove_left(t.drop[i]);
            free(t.drop[i]);
        }
    }
    bd_rereads_free(&all);
    free(dir);
    free(root);
}
