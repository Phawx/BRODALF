/* The files a drive's folders list (drivelist.h). */
#include "drivelist.h"
#include "walk.h"

#include "blake3.h"

#include <stdlib.h>
#include <string.h>

/* When the progress is shown. */
enum { SHOWN_AFTER_MS = 700 };

static uint64_t number_of(const char *folder, const char *name, size_t name_len, int64_t size)
{
    blake3_hasher h;
    uint64_t v;
    blake3_hasher_init(&h);
    if (*folder) {
        blake3_hasher_update(&h, folder, strlen(folder));
        blake3_hasher_update(&h, "/", 1);
    }
    blake3_hasher_update(&h, name, name_len + 1); /* its 0 ends it */
    blake3_hasher_update(&h, &size, sizeof(size));
    blake3_hasher_finalize(&h, (uint8_t *)&v, sizeof(v));
    return v;
}

int64_t bd_test_look_ms = 0, bd_test_look_wait = 0;

typedef struct {
    bd_catalog *cat;
    bd_drive_list *l;
    int64_t began, max_ms, files, seen;
    int heed, shown, broken;
} lister;

static int list_folder(void *ctx, bd_walk_folder *f)
{
    lister *k = ctx;
    bd_drive_list *l = k->l;
    if (bd_test_look_wait > 0 && l->folders % 100 == 0) bd_sleep_ms((int)bd_test_look_wait);
    l->folders++;
    if (!f->whole) {
        if (!l->n_closed++) l->closed = bd_strdup(f->rel);
    }
    if (l->n + f->n > l->cap) {
        size_t cap = l->cap ? l->cap : 1024;
        while (cap < l->n + f->n) cap *= 2;
        uint64_t *more = realloc(l->v, cap * sizeof(*more));
        if (!more) {
            k->broken = 1;
            return 1;
        }
        l->v = more;
        l->cap = cap;
    }
    for (size_t i = 0; i < f->n; i++) {
        const bd_walk_entry *e = &f->e[i];
        if (!e->st.is_file) continue;
        l->v[l->n++] = number_of(f->rel, e->name, e->name_len, e->st.size);
        l->in_top += !f->rel[0];
        k->seen++;
    }
    if (k->heed && bd_cancelled(k->cat)) {
        l->stopped = 1;
        return 1;
    }
    int64_t t = bd_now_ms() - k->began;
    if (k->max_ms && (t > k->max_ms || t < 0)) return 1;
    if (!k->shown && !k->max_ms && t > SHOWN_AFTER_MS) {
        k->shown = 1;
        bd_progress_begin(k->cat, "look", k->files, 0);
    }
    if (k->shown) bd_report(k->cat, k->seen, f->rel, 0);
    return 0;
}

static int by_number(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

void bd_drive_list_make(bd_catalog *cat, const char *dir, int64_t max_ms, int64_t files, int heed, bd_drive_list *out)
{
    lister k = {cat, out, bd_now_ms(), max_ms, files, 0, heed, 0, 0};
    int ended = 0;
    memset(out, 0, sizeof(*out));
    bd_walk_opts o;
    memset(&o, 0, sizeof(o));
    o.as_listed = 1;
    if (heed) o.stop = &cat->cancel;
    o.ended = &ended;
    if (bd_walk_folders(dir, &o, list_folder, &k) != 0) ended = 0;
    if (k.shown) bd_progress_end(cat);
    if (heed && bd_cancelled(cat)) out->stopped = 1;
    out->took_ms = bd_now_ms() - k.began;
    out->done = ended && !out->stopped && !k.broken;
    if (out->done && out->n) qsort(out->v, out->n, sizeof(*out->v), by_number);
}

int bd_drive_list_has(const bd_drive_list *l, const char *rel, int64_t size)
{
    size_t from = 0, to = l->n;
    if (!to) return 0;
    uint64_t v = number_of("", rel, strlen(rel), size);
    while (from < to) {
        size_t mid = from + (to - from) / 2;
        if (l->v[mid] < v) from = mid + 1;
        else to = mid;
    }
    return from < l->n && l->v[from] == v;
}

void bd_drive_list_free(bd_drive_list *l)
{
    free(l->v);
    free(l->closed);
    memset(l, 0, sizeof(*l));
}
