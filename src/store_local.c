/* Storage on a drive or folder: plain file operations under
 * <root>/BRODALF/<catalog uuid>. */
#include <errno.h>
#include "store.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    char *root;
    char *dir; /* <root>/BRODALF/<catalog uuid> */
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

static char *l_staging_path(bd_store *s, const char *rel)
{
    char *p = full(s, rel);
    if (p && ensure_parent(s, p) != 0) {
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
    if (l) { free(l->root); free(l->dir); free(l); }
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

static int l_settle(bd_store *s, char **from, char **to, size_t n, int *result, int *why)
{
    char **a = calloc(n, sizeof(*a)), **b = calloc(n, sizeof(*b));
    char **ga = calloc(n, sizeof(*ga)), **gb = calloc(n, sizeof(*gb));
    int *gr = calloc(n, sizeof(*gr)), *ge = calloc(n, sizeof(*ge));
    size_t *at = calloc(n, sizeof(*at));
    int rc = -1;
    if (!a || !b || !ga || !gb || !gr || !ge || !at) goto out;
    rc = 0;
    /* The folders above each new name, made once per folder. */
    char *ready = NULL;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        result[i] = -1;
        if (why) why[i] = 0;
        a[i] = full(s, from[i]);
        b[i] = full(s, to[i]);
        if (!a[i] || !b[i]) continue;
        char *dir = parent_dir(b[i]);
        int ok = dir && ready && strcmp(dir, ready) == 0;
        if (dir && !ok && ensure_parent(s, b[i]) == 0) {
            free(ready);
            ready = dir;
            dir = NULL;
            ok = 1;
        }
        free(dir);
        if (!ok) continue;
        ga[k] = a[i];
        gb[k] = b[i];
        at[k++] = i;
    }
    free(ready);
    bd_settle_files(ga, gb, k, gr, ge);
    /* No folder is removed on a drive that needs a check (bd_needs_check):
     * asked once, when one could be left empty. */
    int check = -1;
    for (size_t j = 0; j < k; j++) {
        size_t i = at[j];
        result[i] = gr[j];
        if (why && gr[j] < 0) why[i] = ge[j];
        if (gr[j] != 0) continue;
        /* Renamed within its folder (a copy's temp name is beside its own
         * name): no folder was left empty. */
        char *da = parent_dir(a[i]), *db = parent_dir(b[i]);
        if (da && db && strcmp(da, db) != 0) {
            if (check < 0) check = bd_needs_check(a[i]) == 1;
            if (!check) drop_empty_parents(s, a[i]);
        }
        free(da);
        free(db);
    }
    for (size_t i = 0; i < n; i++) {
        if (result[i] < 0 && result[i] != -2) snprintf(s->err, sizeof(s->err), "cannot move %s to %s", from[i], to[i]);
        free(a[i]);
        free(b[i]);
    }
out:
    free(a);
    free(b);
    free(ga);
    free(gb);
    free(gr);
    free(ge);
    free(at);
    return rc;
}

static const bd_store_ops local_ops = {l_stat, l_local_path, l_download, l_staging_path, l_upload,
                                       l_move, l_remove, l_space, l_close, l_settle};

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
