/* Storage on a drive or folder: plain file operations under
 * <root>/BRODALF/<catalog uuid>. */
#include <errno.h>
#include "store.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    char *root;
    char *dir; /* <root>/BRODALF/<catalog uuid> */
    bd_settler *settler;
    int settler_asked, low;
    struct folder **folders; /* what is known of folders there (l_nothing_at): by a hash of the path, chained */
    size_t cap, nfolders, names;
} local_impl;

static char *full(bd_store *s, const char *rel)
{
    local_impl *l = s->impl;
    return bd_path_join(l->dir, rel);
}

/* Make the folders above path. Only while the catalog's own folder is
 * still on the drive: a drive that was unplugged, or a folder standing in
 * for one that was moved away, must not get a new tree written where it
 * was. */
static int ensure_parent(bd_store *s, const char *path)
{
    local_impl *l = s->impl;
    bd_stat_t dst;
    if (bd_stat(l->dir, &dst) != 0 || !dst.is_dir) return -1;
    char *p = bd_strdup(path);
    if (!p) return -1;
    char *slash = strrchr(p, '/');
    char *bslash = strrchr(p, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    int rc = 0;
    if (slash) { *slash = '\0'; rc = bd_mkdirs(p); }
    free(p);
    return rc;
}

/* Not there (1) only when the system says so; a drive that stopped
 * answering is -1, never taken for a missing copy. */
static int l_stat(bd_store *s, const char *rel, bd_remote_stat *st)
{
    char *p = full(s, rel);
    if (!p) return -1;
    bd_stat_t fs;
    int rc = bd_stat_ex(p, &fs);
    if (rc < 0) snprintf(s->err, sizeof(s->err), "cannot look at %s", p);
    free(p);
    memset(st, 0, sizeof(*st));
    if (rc != 0) return rc;
    if (!fs.is_file) return 1;
    st->size = fs.size;
    st->mtime_ns = fs.mtime_ns;
    return 0;
}

static char *l_local_path(bd_store *s, const char *rel)
{
    return full(s, rel);
}

static int l_download(bd_store *s, const char *rel, const char *dest)
{
    (void)s; (void)rel; (void)dest;
    return -1; /* never needed: local_path is used instead */
}

/* ---- What is known of folders on the drive -------------------------------
 *
 * A backup asks of every copy whether its place is free, whether a folder
 * above it is a file, and makes the folders. One listing of a folder tells
 * that for every copy that goes there. It is a hint and nothing more: a
 * file put there since is met when the copy takes its name (never over a
 * file there), a folder gone since when its temp file cannot be made. */
struct folder {
    struct folder *next;
    char *rel;
    uint64_t hash;
    int state;     /* what follows */
    int asked;     /* how often, before it was listed */
    size_t held;   /* how many names it had when they were forgotten (names_forget) */
    char **names;  /* folded; open addressing */
    size_t n, cap;
};
enum { F_THERE, F_LISTED, F_ABSENT, F_UNKNOWN };
/* A folder is listed when this many copies go to it: one or two are asked
 * for by name, however many files it holds. One whose names were forgotten
 * is listed again only once as much was asked for by name as a listing
 * costs: else a folder of 300,000 files, with copies going to it and to
 * others by turns, was listed whole for every few of them. */
#define LIST_AFTER 3
#define NAMES_AN_ASK 64
/* Forgotten and begun anew past this many names, or folders: some 100 bytes each. */
#define NAMES_MOST 300000

static uint64_t text_hash(const char *s, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 1099511628211ull;
    return h ^ (h >> 29);
}

static void l_forget(bd_store *s)
{
    local_impl *l = s->impl;
    for (size_t i = 0; i < l->cap; i++)
        while (l->folders[i]) {
            struct folder *f = l->folders[i];
            l->folders[i] = f->next;
            for (size_t k = 0; k < f->cap; k++) free(f->names[k]);
            free(f->names);
            free(f->rel);
            free(f);
        }
    free(l->folders);
    l->folders = NULL;
    l->cap = l->nfolders = l->names = 0;
}

/* Past NAMES_MOST names: what each folder holds goes, not that it is there. */
static void names_forget(local_impl *l)
{
    for (size_t i = 0; i < l->cap; i++)
        for (struct folder *f = l->folders[i]; f; f = f->next) {
            for (size_t k = 0; k < f->cap; k++) free(f->names[k]);
            free(f->names);
            f->names = NULL;
            if (f->state == F_LISTED) {
                f->held = f->n;
                f->asked = 0;
                f->state = F_THERE;
            }
            f->n = f->cap = 0;
        }
    l->names = 0;
}

static char **name_slot(const struct folder *f, const char *name)
{
    size_t i = (size_t)text_hash(name, strlen(name)) & (f->cap - 1);
    while (f->names[i] && strcmp(f->names[i], name) != 0) i = (i + 1) & (f->cap - 1);
    return &f->names[i];
}

/* A name there from now on. -1 when out of memory. */
static int name_add(local_impl *l, struct folder *f, const char *name)
{
    if ((f->n + 1) * 2 > f->cap) {
        struct folder g = *f;
        g.cap = f->cap ? f->cap * 2 : 16;
        if (!(g.names = calloc(g.cap, sizeof(*g.names)))) return -1;
        for (size_t i = 0; i < f->cap; i++)
            if (f->names[i]) *name_slot(&g, f->names[i]) = f->names[i];
        free(f->names);
        *f = g;
    }
    char *k = bd_fold_case(name);
    if (!k) return -1;
    char **at = name_slot(f, k);
    if (*at) {
        free(k);
        return 0;
    }
    *at = k;
    f->n++;
    l->names++;
    return 0;
}

static struct folder *folder_find(local_impl *l, const char *rel, size_t n)
{
    if (!l->cap) return NULL;
    uint64_t h = text_hash(rel, n);
    struct folder *f = l->folders[h & (l->cap - 1)];
    while (f && (f->hash != h || strncmp(f->rel, rel, n) != 0 || f->rel[n])) f = f->next;
    return f;
}

static struct folder *folder_new(bd_store *s, const char *rel, size_t n)
{
    local_impl *l = s->impl;
    if (l->nfolders > NAMES_MOST) l_forget(s);
    else if (l->names > NAMES_MOST) names_forget(l);
    if (l->nfolders >= l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 256;
        struct folder **v = calloc(cap, sizeof(*v));
        if (!v) return NULL;
        for (size_t i = 0; i < l->cap; i++)
            while (l->folders[i]) {
                struct folder *f = l->folders[i];
                l->folders[i] = f->next;
                f->next = v[f->hash & (cap - 1)];
                v[f->hash & (cap - 1)] = f;
            }
        free(l->folders);
        l->folders = v;
        l->cap = cap;
    }
    struct folder *f = calloc(1, sizeof(*f));
    if (!f || !(f->rel = bd_sprintf("%.*s", (int)n, rel))) {
        free(f);
        return NULL;
    }
    f->hash = text_hash(rel, n);
    f->next = l->folders[f->hash & (l->cap - 1)];
    l->folders[f->hash & (l->cap - 1)] = f;
    l->nfolders++;
    return f;
}

typedef struct {
    local_impl *l;
    struct folder *f;
    int failed;
} listing;

static int listed_name(void *ctx, const char *name)
{
    listing *g = ctx;
    if (name_add(g->l, g->f, name) != 0) g->failed = 1;
    return g->failed;
}

/* Is the folder there, or could it be made: nothing above it, up to the
 * catalog's own folder, is a file? */
static int folder_state(bd_store *s, const char *rel)
{
    local_impl *l = s->impl;
    char *p = full(s, rel);
    size_t keep = strlen(l->dir);
    int state = F_UNKNOWN;
    for (int first = 1; p && strlen(p) >= keep; first = 0) {
        bd_stat_t st;
        int rc = bd_stat_ex(p, &st);
        if (rc == 0) {
            state = !st.is_dir ? F_UNKNOWN : first ? F_THERE : F_ABSENT;
            break;
        }
        if (rc < 0) break;
        char *slash = strrchr(p, '/'), *bslash = strrchr(p, '\\');
        if (bslash && (!slash || bslash > slash)) slash = bslash;
        if (!slash) break;
        *slash = '\0';
    }
    free(p);
    return state;
}

static void l_writing(bd_store *s)
{
    local_impl *l = s->impl;
    if (l->settler_asked) return;
    l->settler_asked = 1;
    l->low = bd_option_get(s->cat, "low_priority");
    l->settler = bd_settler_open(l->dir);
}

static size_t dir_len(const char *rel)
{
    const char *slash = strrchr(rel, '/');
    return slash ? (size_t)(slash - rel) : 0;
}

static int l_nothing_at(bd_store *s, const char *rel)
{
    local_impl *l = s->impl;
    if (!bd_settler_exact(l->settler)) return 0;
    size_t n = dir_len(rel);
    struct folder *f = folder_find(l, rel, n);
    if (!f) {
        if (!(f = folder_new(s, rel, n))) return 0;
        f->state = folder_state(s, f->rel);
    }
    if (f->state == F_ABSENT) return 1;
    if (f->state == F_THERE && ++f->asked >= LIST_AFTER && (size_t)f->asked >= f->held / NAMES_AN_ASK) {
        char *p = full(s, f->rel);
        listing g = {l, f, 0};
        f->state = p && bd_list_names(p, listed_name, &g) == 0 && !g.failed ? F_LISTED : F_UNKNOWN;
        free(p);
    }
    if (f->state != F_LISTED) return 0;
    if (!f->cap) return 1;
    char *k = bd_fold_case(rel + (n ? n + 1 : 0));
    int free_name = k && !*name_slot(f, k);
    free(k);
    return free_name;
}

static int l_folder_ready(bd_store *s, const char *rel)
{
    struct folder *f = folder_find(s->impl, rel, dir_len(rel));
    return f && f->state == F_LISTED;
}

/* The folder of rel is there now: new and empty if nothing_at found none. */
static void folder_made(bd_store *s, const char *rel)
{
    struct folder *f = folder_find(s->impl, rel, dir_len(rel));
    if (!f || f->state != F_ABSENT) return;
    f->state = F_LISTED;
    /* Those above it were made too, up to one that was there: each now
     * holds the one below. */
    char *path = bd_strdup(f->rel);
    for (size_t n = path ? dir_len(path) : 0, was = f->state == F_LISTED; path && was; n = dir_len(path)) {
        const char *name = path + (n ? n + 1 : 0);
        struct folder *up = folder_find(s->impl, path, n);
        was = up && up->state == F_ABSENT;
        if (was) up->state = F_LISTED;
        if (up && up->state == F_LISTED && name_add(s->impl, up, name) != 0) up->state = F_UNKNOWN;
        path[n] = '\0';
        if (!n) break;
    }
    free(path);
}

static void name_there(bd_store *s, const char *rel)
{
    size_t n = dir_len(rel);
    struct folder *f = folder_find(s->impl, rel, n);
    if (f && f->state == F_LISTED && name_add(s->impl, f, rel + (n ? n + 1 : 0)) != 0) f->state = F_UNKNOWN;
}

static char *l_staging_path(bd_store *s, const char *rel)
{
    char *p = full(s, rel);
    if (p && l_folder_ready(s, rel)) return p;
    if (p && ensure_parent(s, p) == 0) {
        folder_made(s, rel);
        return p;
    }
    if (p) {
        /* Why, as the system said: the backup keeps a read-only drive
         * with the drive (critique 0.23.0, U160). errno is kept. */
        int e = errno;
        char why[128];
        if (bd_io_on_disk(e))
            snprintf(s->err, sizeof(s->err), "cannot create the folder for %s: %s", p, bd_io_words(e, why, sizeof(why)));
        else
            snprintf(s->err, sizeof(s->err), "cannot create the folder for %s", p);
        free(p);
        errno = e;
        return NULL;
    }
    return p;
}

static int l_upload(bd_store *s, const char *staged, const char *rel, bd_remote_stat *st)
{
    char *p = full(s, rel);
    if (!p) return -1;
    int rc = 0;
    if (strcmp(p, staged) != 0) {
        /* Over nothing on a drive that needs a check (bd_needs_check). */
        int check = bd_needs_check(p) == 1;
        rc = ensure_parent(s, p) == 0 && (check ? bd_rename_noreplace(staged, p) : bd_rename_replace(staged, p)) == 0 ? 0 : -1;
        if (rc != 0) { bd_remove(staged); snprintf(s->err, sizeof(s->err), "cannot write %s", p); }
    }
    free(p);
    if (rc == 0 && l_stat(s, rel, st) != 0) rc = -1;
    return rc;
}

/* After a move, the folders it left empty go too, up to the catalog's own
 * folder on the drive, so a renamed tree does not leave husks behind. */
static void drop_empty_parents(bd_store *s, char *path)
{
    local_impl *l = s->impl;
    size_t keep = strlen(l->dir);
    for (;;) {
        char *slash = strrchr(path, '/');
        char *bslash = strrchr(path, '\\');
        if (bslash && (!slash || bslash > slash)) slash = bslash;
        if (!slash || (size_t)(slash - path) <= keep) return;
        *slash = '\0';
        if (bd_rmdir_empty(path) != 0) return;
    }
}

static char *parent_dir(const char *path);

/* Whether a rename from a to b can leave a folder empty: only when it
 * moves the file to another folder. */
static int leaves_folder(const char *a, const char *b)
{
    char *da = parent_dir(a), *db = parent_dir(b);
    int other = !da || !db || strcmp(da, db) != 0;
    free(da);
    free(db);
    return other;
}

static int l_move(bd_store *s, const char *from, const char *to, int replace)
{
    char *a = full(s, from), *b = full(s, to);
    int rc = -1;
    bd_stat_t st;
    l_forget(s);
    /* On a drive that needs a check (bd_needs_check) nothing is replaced
     * and no folder removed. Asked only where either could happen, so a
     * copy renamed beside its temp name asks nothing more. */
    int check = a && replace && bd_needs_check(a) == 1;
    if (a && b && ensure_parent(s, b) == 0) {
        if ((!replace || check) && bd_stat(b, &st) == 0) rc = 1;
        else rc = replace && !check ? bd_rename_replace(a, b) : bd_rename_noreplace(a, b);
    }
    if (rc == -2) snprintf(s->err, sizeof(s->err), "the drive did not confirm that %s was moved to %s", from, to);
    else if (rc < 0) snprintf(s->err, sizeof(s->err), "cannot move %s to %s", from, to);
    else if (rc == 1 && replace) snprintf(s->err, sizeof(s->err), "%s is there, on a drive that needs a check", to);
    else if (rc == 0 && !check && leaves_folder(a, b) && bd_needs_check(a) != 1) drop_empty_parents(s, a);
    free(a);
    free(b);
    return rc;
}

static int l_remove(bd_store *s, const char *rel)
{
    char *p = full(s, rel);
    if (!p) return -1;
    bd_stat_t st;
    int rc = bd_stat(p, &st) != 0 || bd_remove(p) == 0 ? 0 : -1;
    free(p);
    return rc;
}

static int l_space(bd_store *s, int64_t *total, int64_t *free_bytes)
{
    local_impl *l = s->impl;
    return bd_disk_space(l->root, total, free_bytes);
}

static void l_close(bd_store *s)
{
    local_impl *l = s->impl;
    if (!l) return;
    l_forget(s);
    bd_settler_close(l->settler);
    free(l->root);
    free(l->dir);
    free(l);
}

/* The folder part of path, or NULL. */
static char *parent_dir(const char *path)
{
    char *p = bd_strdup(path);
    if (!p) return NULL;
    char *slash = strrchr(p, '/');
    char *bslash = strrchr(p, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (slash) *slash = '\0';
    return p;
}

static int l_settle(bd_store *s, bd_settle_item *v, size_t n)
{
    local_impl *l = s->impl;
    bd_settle_item *g = calloc(n, sizeof(*g));
    size_t *at = calloc(n, sizeof(*at));
    if (!g || !at) {
        free(g);
        free(at);
        return -1;
    }
    /* The folders above each new name, made once per folder: only for one
     * that is not where its temp file is. */
    char *ready = NULL;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        v[i].result = -1;
        v[i].err = v[i].known = 0;
        size_t dn = dir_len(v[i].to);
        int moved = dn != dir_len(v[i].from) || strncmp(v[i].from, v[i].to, dn) != 0;
        bd_settle_item *t = &g[k];
        t->file = v[i].file;
        t->from = full(s, v[i].from);
        t->to = full(s, v[i].to);
        int ok = t->from && t->to;
        if (ok && moved) {
            char *dir = parent_dir(t->to);
            ok = dir && ready && strcmp(dir, ready) == 0;
            if (dir && !ok && ensure_parent(s, t->to) == 0) {
                free(ready);
                ready = dir;
                dir = NULL;
                ok = 1;
            }
            free(dir);
        }
        if (!ok) {
            free(t->from);
            free(t->to);
            if (t->file) bd_new_file_close(t->file);
            memset(t, 0, sizeof(*t));
            continue;
        }
        at[k++] = i;
    }
    free(ready);
    bd_settle_new(l->settler, g, k, l->low);
    /* No folder is removed on a drive that needs a check (bd_needs_check):
     * asked once, when one could be left empty. */
    int check = -1;
    for (size_t j = 0; j < k; j++) {
        bd_settle_item *t = &g[j], *o = &v[at[j]];
        o->result = t->result;
        o->err = t->result < 0 ? t->err : 0;
        o->known = t->known;
        o->size = t->size;
        o->mtime_ns = t->mtime_ns;
        if (t->result == 0 || t->result == 1) name_there(s, o->to);
        if (t->result == 0) {
            /* Renamed within its folder (a copy's temp name is beside its
             * own name): no folder was left empty. */
            size_t dn = dir_len(o->to);
            if (dn != dir_len(o->from) || strncmp(o->from, o->to, dn) != 0) {
                if (check < 0) check = bd_needs_check(t->from) == 1;
                if (!check) drop_empty_parents(s, t->from);
            }
        }
        free(t->from);
        free(t->to);
    }
    for (size_t i = 0; i < n; i++)
        if (v[i].result == -1) snprintf(s->err, sizeof(s->err), "cannot move %s to %s", v[i].from, v[i].to);
    free(g);
    free(at);
    return 0;
}

static const bd_store_ops local_ops = {l_stat, l_local_path, l_download, l_staging_path, l_upload,
                                       l_move, l_remove, l_space, l_close, l_settle,
                                       l_writing, l_nothing_at, l_folder_ready, folder_made, l_forget};

bd_store *bd_store_local(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_store *s = calloc(1, sizeof(*s));
    local_impl *l = calloc(1, sizeof(*l));
    if (!s || !l) { free(s); free(l); return NULL; }
    l->root = bd_strdup(root);
    l->dir = bd_media_catalog_dir(cat, root);
    if (!l->root || !l->dir) { free(l->root); free(l->dir); free(l); free(s); return NULL; }
    s->ops = &local_ops;
    s->cat = cat;
    s->media_id = media_id;
    s->impl = l;
    return s;
}

bd_store *bd_store_folder(bd_catalog *cat, const char *folder)
{
    bd_store *s = calloc(1, sizeof(*s));
    local_impl *l = calloc(1, sizeof(*l));
    if (s && l && (l->root = bd_strdup(folder)) != NULL && (l->dir = bd_strdup(folder)) != NULL) {
        s->ops = &local_ops;
        s->cat = cat;
        s->impl = l;
        return s;
    }
    if (l) free(l->root);
    free(l);
    free(s);
    return NULL;
}

/* ---- Shared helpers ---------------------------------------------------- */

char *bd_temp_file(const char *tag)
{
    char dir[1024], id[37];
    if (bd_temp_dir(dir, sizeof(dir)) != 0) return NULL;
    bd_uuid_v4(id);
    return bd_sprintf("%s%cbrodalf-%s-%s", dir, BD_SEP, tag, id);
}

int bd_store_fetch(bd_store *s, const char *rel, char **path_out, int *is_temp)
{
    *path_out = NULL;
    *is_temp = 0;
    char *p = s->ops->local_path(s, rel);
    if (p) {
        bd_stat_t st;
        int rc = bd_stat_ex(p, &st);
        if (rc < 0) snprintf(s->err, sizeof(s->err), "cannot look at %s", p);
        if (rc != 0 || !st.is_file) { free(p); return rc != 0 ? rc : 1; }
        *path_out = p;
        return 0;
    }
    char *tmp = bd_temp_file("download");
    if (!tmp) return -1;
    int rc = s->ops->download(s, rel, tmp);
    if (rc != 0) { bd_remove(tmp); free(tmp); return rc; }
    *path_out = tmp;
    *is_temp = 1;
    return 0;
}

void bd_store_release(char *path, int is_temp)
{
    if (path && is_temp) bd_remove(path);
    free(path);
}

void bd_store_close(bd_store *s)
{
    if (!s) return;
    s->ops->close(s);
    free(s);
}
