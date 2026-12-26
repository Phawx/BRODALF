/* Whole files on a drive that the database has no copy recorded of.
 *
 * A backup puts a copy of the database on the drive before its first file
 * and another after its last (dbcopy.c). When it is cut off in between (the
 * drive pulled out, the program or the PC gone), the one there knows every
 * version that was to be copied, and not which of them were. The files
 * themselves say it: a copy has its own name on the drive only once all of
 * it was flushed and its checksum was right, so a file with one is whole.
 *
 * bd_unlisted_find goes through the drive's folder of this database once and
 * tells each file nobody recorded by the place a backup would have given it
 * (its folder and name, or .v<N> under .versions, hidden names too), its size
 * and its date; where those leave a doubt, or the place is another one (a
 * folder's name was taken, the file was renamed since), by its checksum. What
 * it tells is recorded as a backup records a copy: written, not read back
 * yet. Files that match no version are counted and named (bd_unlisted_get),
 * as nothing brings them back. Nothing on the drive changes.
 *
 * When: a database being recovered, before it has its name; a drive's copy of
 * it being taken in, before it is held against this one; and any drive that
 * may hold such files (bd_unlisted_due), as it is plugged in: every drive of
 * a recovered database once, one whose backup was cut off here, and one that
 * another copy of the database may have been used with since. */
#include "internal.h"
#include "walk.h"

#include "blake3.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* ---- what is known of the versions ---------------------------------------- */

typedef struct {
    int64_t id, node, no, size, mtime_ns;
    char row; /* its row for a copy on the drive: 0 none, 'o' ok, else the first letter of its state */
    char now; /* the file's version now */
} ver;

/* A place on the drive a backup would give a version, by its hash. no 0: the
 * usual place, of any version of the file; else that version's own. */
typedef struct { uint64_t h; size_t first; int64_t no; int sealed; } spot;

typedef struct { char *rel; int64_t size, mtime_ns; int temp, suspect; } stray;

typedef struct { int64_t version, size, mtime_ns; char *rel; int sealed, read_back, evict; } taken;

typedef struct {
    bd_catalog *cat;
    const char *schema, *dir;
    int64_t media_id;
    const uint8_t *key;
    int encrypted, hide, no_case;
    uint8_t names[32];
    uint64_t *known; /* the paths the database knows on the drive, hashed */
    size_t n_known, cap_known;
    uint64_t *gone; /* of them, those marked missing */
    size_t n_gone, cap_gone;
    stray *s;
    size_t n_s, cap_s;
    ver *v;        /* by file, then number */
    size_t n_v, cap_v;
    size_t *by_size;
    spot *spots;
    size_t n_spots, cap_spots;
    taken *t;
    size_t n_t, cap_t;
    int broken; /* out of memory, or the database cannot be read */
    int partly; /* not all of the folder could be listed, or stopped */
    bd_unlisted *out;
} finder;

static uint64_t text_hash(const char *s)
{
    blake3_hasher h;
    uint64_t v;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, s, strlen(s));
    blake3_hasher_finalize(&h, (uint8_t *)&v, sizeof(v));
    return v;
}

static int more(void **v, size_t n, size_t *cap, size_t one)
{
    if (n < *cap) return 0;
    size_t to = *cap ? *cap * 2 : 256;
    void *p = realloc(*v, to * one);
    if (!p) return -1;
    *v = p;
    *cap = to;
    return 0;
}

static int by_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static int by_spot(const void *a, const void *b)
{
    const spot *x = a, *y = b;
    return x->h != y->h ? (x->h < y->h ? -1 : 1) : x->no != y->no ? (x->no > y->no ? -1 : 1) : x->first < y->first ? -1 : x->first > y->first;
}

static const ver *sorting; /* qsort has no context; the catalog's lock is held */

static int by_ver_size(const void *a, const void *b)
{
    size_t i = *(const size_t *)a, j = *(const size_t *)b;
    const ver *x = &sorting[i], *y = &sorting[j];
    return x->size != y->size ? (x->size < y->size ? -1 : 1) : i < j ? -1 : i > j;
}

static int ask(finder *f, sqlite3_stmt **q, const char *fmt)
{
    char sql[1400];
    size_t o = 0;
    for (const char *p = fmt; *p && o + 16 < sizeof(sql); p++) {
        if (*p == '@') o += (size_t)snprintf(sql + o, sizeof(sql) - o, "%s.", f->schema);
        else sql[o++] = *p;
    }
    sql[o] = '\0';
    if (sqlite3_prepare_v2(f->cat->db, sql, -1, q, NULL) == SQLITE_OK) return 0;
    f->broken = 1;
    return -1;
}

static void ended(finder *f, sqlite3_stmt *q)
{
    if (sqlite3_finalize(q) != SQLITE_OK) f->broken = 1;
}

/* The path as the drive tells names apart. */
static uint64_t path_hash(const finder *f, const char *rel)
{
    char *k = f->no_case ? bd_case_key(rel) : NULL;
    uint64_t h = text_hash(k ? k : rel);
    free(k);
    return h;
}

/* Does the folder's volume take "a" and "A" for one name? */
static int one_case(const char *dir)
{
    char *other = bd_strdup(dir);
    int changed = 0;
    for (char *p = other; p && *p; p++) {
        char c = *p;
        if (c >= 'a' && c <= 'z') *p = (char)(c - 32);
        else if (c >= 'A' && c <= 'Z') *p = (char)(c + 32);
        changed |= *p != c;
    }
    bd_stat_t st;
    int one = other && changed && bd_stat(other, &st) == 0 && st.is_dir;
    free(other);
    return one;
}

static void known_read(finder *f)
{
    sqlite3_stmt *q;
    if (ask(f, &q, "SELECT path_on_media, state='missing' FROM @copies WHERE media_id=?1 UNION ALL SELECT path_on_media, 0 FROM @forgotten_copies WHERE media_id=?1"
                   " UNION ALL SELECT path_on_media, 0 FROM @plain_left WHERE media_id=?1") != 0)
        return;
    sqlite3_bind_int64(q, 1, f->media_id);
    while (!f->broken && sqlite3_step(q) == SQLITE_ROW) {
        uint64_t h = path_hash(f, (const char *)sqlite3_column_text(q, 0));
        if (more((void **)&f->known, f->n_known, &f->cap_known, sizeof(*f->known)) != 0) f->broken = 1;
        else f->known[f->n_known++] = h;
        if (!sqlite3_column_int(q, 1)) continue;
        if (more((void **)&f->gone, f->n_gone, &f->cap_gone, sizeof(*f->gone)) != 0) f->broken = 1;
        else f->gone[f->n_gone++] = h;
    }
    ended(f, q);
    if (f->n_known) qsort(f->known, f->n_known, sizeof(*f->known), by_u64);
    if (f->n_gone) qsort(f->gone, f->n_gone, sizeof(*f->gone), by_u64);
}

/* ---- the drive's folder ----------------------------------------------------- */

static int ends_in(const char *s, const char *end)
{
    size_t n = strlen(s), m = strlen(end);
    return n > m && strcmp(s + n - m, end) == 0;
}

/* A damaged copy that a backup moved aside (backup.c, damaged_aside). */
static int set_aside(const char *rel)
{
    if (strncmp(rel, BD_VERSIONS_DIR "/", sizeof(BD_VERSIONS_DIR)) != 0) return 0;
    const char *p = strstr(bd_rel_basename(rel), ".damaged");
    if (!p) return 0;
    p += 8;
    if (*p == '-') p += 1 + strspn(p + 1, "0123456789");
    return !*p || *p == '.';
}

static int folder_cb(void *ctx, bd_walk_folder *w)
{
    finder *f = ctx;
    if (!w->whole) f->partly = 1;
    if (bd_cancelled(f->cat)) {
        f->partly = 1;
        return 1;
    }
    if (!w->rel[0]) return 0; /* BRODALF's own files */
    for (size_t i = 0; i < w->n; i++) {
        const bd_walk_entry *e = &w->e[i];
        if (!e->st.is_file || e->st.is_link) continue;
        char *rel = bd_sprintf("%s/%s", w->rel, e->name);
        if (!rel) {
            f->broken = 1;
            return 1;
        }
        uint64_t h = path_hash(f, rel);
        int suspect = f->n_gone && bsearch(&h, f->gone, f->n_gone, sizeof(h), by_u64) != NULL;
        if ((!suspect && f->n_known && bsearch(&h, f->known, f->n_known, sizeof(h), by_u64)) || (!f->hide && set_aside(rel))) {
            free(rel);
            continue;
        }
        if (more((void **)&f->s, f->n_s, &f->cap_s, sizeof(*f->s)) != 0) {
            free(rel);
            f->broken = 1;
            return 1;
        }
        stray *s = &f->s[f->n_s++];
        s->rel = rel;
        s->size = e->st.size;
        s->mtime_ns = e->st.mtime_ns;
        s->temp = ends_in(e->name, BD_TMP_MARKER) || bd_temp_name_is_short(e->name);
        s->suspect = suspect;
    }
    return 0;
}

/* ---- the places ------------------------------------------------------------- */

static void versions_read(finder *f)
{
    sqlite3_stmt *q;
    if (ask(f, &q, "SELECT v.id, v.node_id, v.version_no, v.size, v.mtime_ns, (SELECT substr(c.state,1,1) FROM @copies c WHERE c.version_id=v.id AND c.media_id=?1),"
                   " n.current_version_id=v.id FROM @versions v JOIN @nodes n ON n.id=v.node_id ORDER BY v.node_id, v.version_no") != 0)
        return;
    sqlite3_bind_int64(q, 1, f->media_id);
    while (sqlite3_step(q) == SQLITE_ROW) {
        if (more((void **)&f->v, f->n_v, &f->cap_v, sizeof(*f->v)) != 0) {
            f->broken = 1;
            break;
        }
        ver *v = &f->v[f->n_v++];
        const char *row = (const char *)sqlite3_column_text(q, 5);
        v->id = sqlite3_column_int64(q, 0);
        v->node = sqlite3_column_int64(q, 1);
        v->no = sqlite3_column_int64(q, 2);
        v->size = sqlite3_column_int64(q, 3);
        v->mtime_ns = sqlite3_column_int64(q, 4);
        v->row = row ? row[0] : 0;
        v->now = (char)sqlite3_column_int(q, 6);
    }
    ended(f, q);
    if (f->broken || !f->n_v) return;
    if (!(f->by_size = malloc(f->n_v * sizeof(*f->by_size)))) {
        f->broken = 1;
        return;
    }
    for (size_t i = 0; i < f->n_v; i++) f->by_size[i] = i;
    sorting = f->v;
    qsort(f->by_size, f->n_v, sizeof(*f->by_size), by_ver_size);
}

static void spot_add(finder *f, char *plain, size_t first, int64_t no, int sealed)
{
    char *rel = plain && f->hide ? bd_hide_rel(f->names, plain) : plain;
    if (!rel || more((void **)&f->spots, f->n_spots, &f->cap_spots, sizeof(*f->spots)) != 0) f->broken = 1;
    else f->spots[f->n_spots++] = (spot){path_hash(f, rel), first, no, sealed};
    if (rel != plain) free(rel);
    free(plain);
}

/* The places of a file's versions (from f->v[first] on) under one name. */
static void spots_of(finder *f, const char *root, const char *name, size_t first, int alongside, int sealed_too)
{
    char *plain = bd_sprintf("%s/%s", root, name);
    for (int sealed = f->encrypted; plain && sealed <= (f->encrypted || sealed_too); sealed++) {
        char *at = sealed ? bd_copy_rel_with(f->hide, plain, "", BD_SEALED_SUFFIX) : bd_strdup(plain);
        for (size_t i = first; at && alongside && i < f->n_v && f->v[i].node == f->v[first].node; i++) {
            char tag[32];
            snprintf(tag, sizeof(tag), "v%lld", (long long)f->v[i].no);
            spot_add(f, bd_copy_versions_rel(f->hide, at, tag), first, f->v[i].no, sealed);
        }
        spot_add(f, at, first, 0, sealed);
    }
    if (!plain) f->broken = 1;
    free(plain);
}

/* A file's versions; n_v when it has none. */
static size_t versions_of(const finder *f, int64_t node)
{
    size_t lo = 0, hi = f->n_v;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (f->v[mid].node < node) lo = mid + 1;
        else hi = mid;
    }
    return lo < f->n_v && f->v[lo].node == node ? lo : f->n_v;
}

static void spots_read(finder *f)
{
    int sealed = 0, alongside = f->hide;
    for (size_t i = 0; i < f->n_s; i++) {
        sealed |= ends_in(f->s[i].rel, BD_SEALED_SUFFIX);
        alongside |= strncmp(f->s[i].rel, BD_VERSIONS_DIR "/", sizeof(BD_VERSIONS_DIR)) == 0;
    }
    sqlite3_stmt *q;
    /* The name it has, and those it had: a backup that was cut off before may
     * have used them. */
    if (ask(f, &q, "SELECT n.id, s.name, n.rel_path FROM @nodes n JOIN @sources s ON s.id=n.source_id WHERE n.is_dir=0"
                   " UNION SELECT p.node_id, s.name, p.rel_path FROM @past p JOIN @nodes n ON n.id=p.node_id JOIN @sources s ON s.id=COALESCE(p.source_id, n.source_id)"
                   "  WHERE p.rel_path IS NOT NULL AND n.is_dir=0") != 0)
        return;
    while (!f->broken && sqlite3_step(q) == SQLITE_ROW) {
        size_t first = versions_of(f, sqlite3_column_int64(q, 0));
        if (first < f->n_v) spots_of(f, (const char *)sqlite3_column_text(q, 1), (const char *)sqlite3_column_text(q, 2), first, alongside, sealed);
    }
    ended(f, q);
    if (f->n_spots) qsort(f->spots, f->n_spots, sizeof(*f->spots), by_spot);
}

/* ---- one file --------------------------------------------------------------- */

/* The date on the drive, a, is the date b, as far as the drive's file system
 * keeps dates (100 ns, 10 ms, 2 s). */
static int same_date(int64_t a, int64_t b)
{
    if (a == b) return 1;
    int64_t d = a > b ? a - b : b - a;
    return a > 0 && b > 0 && ((a % 100 == 0 && d < 100) || (a % 10000000 == 0 && d < 10000000) || (a % 2000000000 == 0 && d < 2000000000));
}

/* Was the file dated so while it was this version? */
static int dated(finder *f, const ver *v, int64_t mtime_ns)
{
    if (same_date(mtime_ns, v->mtime_ns)) return 1;
    sqlite3_stmt *q;
    int yes = 0;
    if (ask(f, &q, "SELECT mtime_ns FROM @nodes WHERE id=?1 AND current_version_id=?2 UNION ALL SELECT mtime_ns FROM @past WHERE node_id=?1 AND version_id=?2") != 0) return 0;
    sqlite3_bind_int64(q, 1, v->node);
    sqlite3_bind_int64(q, 2, v->id);
    while (!yes && sqlite3_step(q) == SQLITE_ROW) yes = same_date(mtime_ns, sqlite3_column_int64(q, 0));
    sqlite3_finalize(q);
    return yes;
}

static int64_t size_as(const ver *v, int sealed)
{
    return sealed ? (int64_t)bd_sealed_size((size_t)v->size) : v->size;
}

static size_t first_spot(const finder *f, uint64_t h)
{
    size_t lo = 0, hi = f->n_spots;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (f->spots[mid].h < h) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* The first of by_size whose copy has this size, or more. */
static size_t first_sized(const finder *f, int64_t size, int sealed)
{
    size_t lo = 0, hi = f->n_v;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (size_as(&f->v[f->by_size[mid]], sealed) < size) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static void take(finder *f, stray *s, ver *v, int sealed, int read_back)
{
    if (v->row == 'o') return; /* its contents twice there: the one recorded is enough */
    /* A command that only reads keeps rows it adds, and of others no more than
     * their state (looked.c): a copy with another place now waits for one that
     * writes. */
    if ((v->row || s->suspect) && f->cat->reading && strcmp(f->schema, "main") == 0) {
        f->partly = 1;
        return;
    }
    if (more((void **)&f->t, f->n_t, &f->cap_t, sizeof(*f->t)) != 0) {
        f->broken = 1;
        return;
    }
    f->t[f->n_t++] = (taken){v->id, s->size, s->mtime_ns, s->rel, sealed, read_back, s->suspect};
    s->rel = NULL;
    v->row = 'o';
}

/* By its place, size and date: 1 it is told. */
static int by_place(finder *f, stray *s, int *sealed)
{
    uint64_t h = path_hash(f, s->rel);
    ver *is = NULL;
    int n = 0;
    for (size_t i = first_spot(f, h); i < f->n_spots && f->spots[i].h == h; i++) {
        const spot *p = &f->spots[i];
        *sealed = p->sealed;
        for (size_t k = p->first; k < f->n_v && f->v[k].node == f->v[p->first].node; k++) {
            ver *v = &f->v[k];
            if ((p->no && v->no != p->no) || size_as(v, p->sealed) != s->size || !dated(f, v, s->mtime_ns)) continue;
            if (v == is) continue;
            is = v;
            n++;
        }
    }
    /* What may be half a file, or what was found gone, is read. */
    if (n != 1 || s->temp || s->suspect) return 0;
    take(f, s, is, *sealed, 0);
    return 1;
}

/* By its checksum: 1 it is told, 0 no version is that, -1 it could not be
 * read, -2 it is encrypted and there is no key, -3 stopped. */
static int by_sum(finder *f, stray *s, int sealed)
{
    size_t from = first_sized(f, s->size, sealed);
    if (from == f->n_v || size_as(&f->v[f->by_size[from]], sealed) != s->size) return 0;
    if (sealed && !f->key) return -2;
    char hash[BD_HASH_HEX_LEN + 1], *path = bd_sprintf("%s/%s", f->dir, s->rel);
    int rc = path ? bd_hash_copy_fresh(path, sealed ? f->key : NULL, hash, NULL) : -1;
    free(path);
    if (rc == -4) return -3;
    if (rc == -3) return 0; /* damaged, or another key's */
    if (rc != 0) return -1;
    sqlite3_stmt *q;
    if (ask(f, &q, "SELECT 1 FROM @versions WHERE id=?1 AND hash=?2") != 0) return -1;
    /* Of several with these contents: one the place says, one with no copy
     * there, one that is a file's version now. */
    ver *best = NULL;
    int most = -1;
    uint64_t h = path_hash(f, s->rel);
    size_t at = first_spot(f, h);
    for (size_t i = from; i < f->n_v && size_as(&f->v[f->by_size[i]], sealed) == s->size; i++) {
        ver *v = &f->v[f->by_size[i]];
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, v->id);
        sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
        if (sqlite3_step(q) != SQLITE_ROW) continue;
        int placed = 0;
        for (size_t k = at; k < f->n_spots && f->spots[k].h == h && !placed; k++) placed = f->v[f->spots[k].first].node == v->node;
        int worth = (placed ? 4 : 0) + (v->row != 'o' ? 2 : 0) + v->now;
        if (worth > most && (placed || !s->temp)) {
            most = worth;
            best = v;
        }
    }
    sqlite3_finalize(q);
    if (!best) return 0;
    take(f, s, best, sealed, 1);
    return 1;
}

static int empty_there(finder *f, const stray *s)
{
    uint64_t h = path_hash(f, s->rel);
    for (size_t i = first_spot(f, h); i < f->n_spots && f->spots[i].h == h; i++)
        for (size_t k = f->spots[i].first; k < f->n_v && f->v[k].node == f->v[f->spots[i].first].node; k++)
            if (!f->v[k].size) return 1;
    return 0;
}

static void tell(finder *f, stray *s)
{
    int sealed = f->encrypted;
    if (by_place(f, s, &sealed) || f->broken) return;
    /* Nothing is in it: a copy of an empty file only where that one goes, else
     * what is left of a copy that did not last. */
    if (!s->size && !empty_there(f, s)) return;
    /* A file of the person's own may be named like half a copy; else it is. */
    if (s->temp) {
        uint64_t h = path_hash(f, s->rel);
        size_t at = first_spot(f, h);
        if (at == f->n_spots || f->spots[at].h != h) return;
    }
    /* A plain drive has encrypted copies of what is in a folder set to be
     * encrypted, and a file may be named like one. */
    int maybe = !f->encrypted && ends_in(s->rel, BD_SEALED_SUFFIX);
    int r = by_sum(f, s, maybe ? 1 : sealed);
    if (maybe && (r == 0 || r == -2)) {
        int plain = by_sum(f, s, 0);
        if (plain) r = plain;
    }
    if (r > 0) return;
    if (r == -3) {
        f->partly = 1;
        return;
    }
    if (s->temp || s->suspect) return; /* half a file; or what is known to be gone, with something else there */
    if (r == -2) {
        f->out->locked++;
        return;
    }
    if (!f->out->unknown) snprintf(f->out->example, sizeof(f->out->example), "%s", s->rel);
    f->out->unknown++;
    f->out->unknown_bytes += s->size;
}

/* ---- recorded --------------------------------------------------------------- */

/* The names of what was found last on the disk: a run that was stopped may
 * have given them moments ago. 0; -1 the drive does not confirm that. */
static int names_last(const finder *f)
{
    char *one = bd_sprintf("%s/%s", f->dir, f->t[f->n_t - 1].rel);
    int why = 0, rc = one ? bd_sync_volume(f->dir) : -1;
    if (!rc) bd_fsync_paths(&one, 1, &why);
    free(one);
    /* Nothing waits to be written to a disk that cannot be written to. */
    return rc || (why && why != EROFS && why != EACCES && why != EPERM) ? -1 : 0;
}

/* The path is another version's, whose copy there is gone: its row gets the
 * name it would have alongside, as a backup gives it. */
static int evict(finder *f, const taken *t)
{
    sqlite3_stmt *q, *u;
    int64_t id = 0, no = 0;
    if (ask(f, &q, "SELECT c.id, v.version_no FROM @copies c JOIN @versions v ON v.id=c.version_id WHERE c.media_id=?1 AND c.path_on_media=?2 AND c.version_id<>?3") != 0) return -1;
    sqlite3_bind_int64(q, 1, f->media_id);
    sqlite3_bind_text(q, 2, t->rel, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, t->version);
    if (sqlite3_step(q) == SQLITE_ROW) {
        id = sqlite3_column_int64(q, 0);
        no = sqlite3_column_int64(q, 1);
    }
    ended(f, q);
    if (!id) return 0;
    if (ask(f, &u, "UPDATE OR IGNORE @copies SET path_on_media=?2 WHERE id=?1 AND state='missing'") != 0) return -1;
    int moved = 0;
    for (int k = 1; k < 1000 && !moved; k++) {
        char tag[48];
        snprintf(tag, sizeof(tag), k == 1 ? "v%lld" : "v%lld-%d", (long long)no, k);
        char *to = bd_copy_versions_rel(0, t->rel, tag);
        if (!to) break;
        sqlite3_reset(u);
        sqlite3_bind_int64(u, 1, id);
        sqlite3_bind_text(u, 2, to, -1, SQLITE_STATIC);
        int rc = sqlite3_step(u);
        moved = rc == SQLITE_DONE && sqlite3_changes(f->cat->db) == 1;
        free(to);
        if (rc != SQLITE_DONE) break;
    }
    sqlite3_finalize(u);
    return moved ? 0 : -1;
}

static int record(finder *f)
{
    if (!f->n_t) return 0;
    if (names_last(f) != 0) {
        f->partly = 1; /* another time */
        return 0;
    }
    sqlite3_stmt *left, *u;
    /* The plain file such a version had there stays known (as record_copy). */
    if (ask(f, &left, "INSERT OR REPLACE INTO @plain_left(media_id, path_on_media, version_id, source_id, rel_path)"
                      " SELECT c.media_id, c.path_on_media, v.id, n.source_id, n.rel_path FROM @copies c JOIN @versions v ON v.id=c.version_id JOIN @nodes n ON n.id=v.node_id"
                      " JOIN @media m ON m.id=c.media_id AND m.encrypted=0 WHERE c.version_id=?1 AND c.media_id=?2 AND c.path_on_media<>?3 AND c.encrypted=0 AND c.state<>'missing'") != 0)
        return -1;
    if (ask(f, &u, "INSERT INTO @copies(version_id, media_id, path_on_media, stored_size, stored_mtime_ns, written_ms, last_quick_check_ms, last_full_check_ms, encrypted, job)"
                   " VALUES(?1,?2,?3,?4,?5,?6,?6,CASE WHEN ?7 THEN ?6 END,?8,COALESCE((SELECT MAX(id) FROM @jobs WHERE kind='backup' AND media_id=?2),(SELECT MAX(id) FROM @jobs),1))"
                   " ON CONFLICT(version_id, media_id) DO UPDATE SET path_on_media=excluded.path_on_media, stored_size=excluded.stored_size, stored_mtime_ns=excluded.stored_mtime_ns,"
                   " written_ms=excluded.written_ms, last_full_check_ms=excluded.last_full_check_ms, last_quick_check_ms=excluded.last_quick_check_ms, state='ok', encrypted=excluded.encrypted") != 0) {
        sqlite3_finalize(left);
        return -1;
    }
    int own = bd_txn_begin(f->cat), rc = own < 0 ? -1 : 0;
    int64_t now = bd_now_ms();
    for (size_t i = 0; i < f->n_t && !rc; i++) {
        const taken *t = &f->t[i];
        if (t->evict) rc = evict(f, t);
        sqlite3_reset(left);
        sqlite3_bind_int64(left, 1, t->version);
        sqlite3_bind_int64(left, 2, f->media_id);
        sqlite3_bind_text(left, 3, t->rel, -1, SQLITE_STATIC);
        if (!rc && sqlite3_step(left) != SQLITE_DONE) rc = -1;
        sqlite3_reset(u);
        sqlite3_bind_int64(u, 1, t->version);
        sqlite3_bind_int64(u, 2, f->media_id);
        sqlite3_bind_text(u, 3, t->rel, -1, SQLITE_STATIC);
        sqlite3_bind_int64(u, 4, t->size);
        sqlite3_bind_int64(u, 5, t->mtime_ns);
        sqlite3_bind_int64(u, 6, now);
        sqlite3_bind_int(u, 7, t->read_back);
        sqlite3_bind_int(u, 8, t->sealed);
        if (!rc && sqlite3_step(u) != SQLITE_DONE) rc = -1;
        f->out->taken++;
        f->out->taken_bytes += t->size;
    }
    sqlite3_finalize(left);
    sqlite3_finalize(u);
    if (own >= 0 && bd_txn_end(f->cat, own, rc == 0) != 0) rc = -1;
    if (rc) f->out->taken = f->out->taken_bytes = 0;
    return rc;
}

/* ---- all of it -------------------------------------------------------------- */

static int drive_read(finder *f)
{
    sqlite3_stmt *q;
    int there = 0;
    if (ask(f, &q, "SELECT encrypted, hide_names, uuid FROM @media WHERE id=?1") != 0) return -1;
    sqlite3_bind_int64(q, 1, f->media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        there = 1;
        f->encrypted = sqlite3_column_int(q, 0) != 0;
        f->hide = f->encrypted && sqlite3_column_int(q, 1);
        if (f->hide && f->key) bd_names_key(f->key, (const char *)sqlite3_column_text(q, 2), f->names);
    }
    ended(f, q);
    return there ? 0 : -1;
}

bd_status bd_unlisted_find(bd_catalog *cat, const char *schema, int64_t media_id, const char *dir, const uint8_t *key, bd_unlisted *out)
{
    finder f;
    bd_stat_t st;
    memset(&f, 0, sizeof(f));
    memset(out, 0, sizeof(*out));
    f.cat = cat;
    f.schema = schema;
    f.dir = dir;
    f.media_id = media_id;
    f.key = key;
    f.out = out;
    snprintf(out->folder, sizeof(out->folder), "%s", dir);
    if (bd_stat(dir, &st) != 0 || !st.is_dir) return BD_ERR_NOT_FOUND;
    if (drive_read(&f) != 0) return bd_fail_db(cat, "look for the drive");
    f.no_case = one_case(dir);
    known_read(&f);
    if (!f.broken && bd_walk_folders(dir, NULL, folder_cb, &f) != 0) f.broken = 1;
    if (!f.broken && f.n_s && f.hide && !f.key) out->locked = (int64_t)f.n_s;
    else if (!f.broken && f.n_s) {
        bd_db_lock(cat);
        versions_read(&f);
        bd_db_unlock(cat);
        if (!f.broken) spots_read(&f);
        for (size_t i = 0; i < f.n_s && !f.broken && !bd_cancelled(cat); i++) tell(&f, &f.s[i]);
        f.partly |= bd_cancelled(cat) != 0;
        if (!f.broken && record(&f) != 0) f.broken = 1;
    }
    bd_status s = f.broken ? bd_fail_db(cat, "look for whole files on the drive that the database does not list") : BD_OK;
    /* Not to its end, or the drive went: what was found counts, and what was
     * not is not known. */
    out->whole = !f.broken && !f.partly && !out->locked && bd_stat(dir, &st) == 0;
    for (size_t i = 0; i < f.n_s; i++) free(f.s[i].rel);
    for (size_t i = 0; i < f.n_t; i++) free(f.t[i].rel);
    free(f.s);
    free(f.t);
    free(f.known);
    free(f.gone);
    free(f.v);
    free(f.by_size);
    free(f.spots);
    return s;
}

/* ---- which drives, and what was found ----------------------------------------- */

static void key_of(char out[48], const char *what, int64_t media_id)
{
    snprintf(out, 48, "%s:%lld", what, (long long)media_id);
}

int bd_unlisted_due(bd_catalog *cat, int64_t media_id)
{
    char key[48], v[8];
    key_of(key, "unlisted_due", media_id);
    if (cat->look_unlisted == media_id || bd_setting_get(cat, key, v, sizeof(v))) return 1;
    /* A backup to it was cut off, and this database is only read since. */
    sqlite3_stmt *q;
    int cut = 0;
    if (cat->jobs_open || sqlite3_prepare_v2(cat->db, "SELECT 1 FROM jobs_open WHERE kind='backup' AND media_id=? LIMIT 1", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    cut = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return cut && cat->reading;
}

void bd_unlisted_due_set(bd_catalog *cat, int64_t media_id, int due)
{
    char key[48];
    key_of(key, "unlisted_due", media_id);
    int64_t before = cat->changes;
    char v[8];
    int is = bd_setting_get(cat, key, v, sizeof(v));
    if (due && !is) bd_setting_set(cat, key, "1");
    else if (!due && is) bd_setting_del(cat, key);
    /* Kept also by a command that only reads (looked.c): not looked for by
     * each. */
    if (!cat->reading) bd_catalog_noted(cat, before);
}

void bd_unlisted_due_all(bd_catalog *cat)
{
    bd_exec(cat, "INSERT OR REPLACE INTO settings(key, value) SELECT 'unlisted_due:'||id, '1' FROM media WHERE retired_ms IS NULL");
}

int bd_unlisted_drives(bd_catalog *cat, char *out, size_t cap)
{
    sqlite3_stmt *q;
    int n = 0;
    size_t len = 0;
    if (cap) out[0] = '\0';
    if (sqlite3_prepare_v2(cat->db, "SELECT m.label FROM media m JOIN settings k ON k.key='unlisted_due:'||m.id WHERE m.retired_ms IS NULL ORDER BY m.label", -1, &q, NULL) != SQLITE_OK) return 0;
    while (sqlite3_step(q) == SQLITE_ROW) {
        if (len < cap) len += (size_t)snprintf(out + len, cap - len, "%s%s", n ? ", " : "", (const char *)sqlite3_column_text(q, 0));
        n++;
    }
    sqlite3_finalize(q);
    return n;
}

int bd_unlisted_needs_key(bd_catalog *cat)
{
    sqlite3_stmt *q;
    if (bd_catalog_is_unlocked(cat) || !bd_catalog_has_passphrase(cat) ||
        sqlite3_prepare_v2(cat->db, "SELECT 1 FROM temp.connected c JOIN media m ON m.id=c.media_id AND m.encrypted AND m.hide_names JOIN settings k ON k.key='unlisted_due:'||m.id", -1, &q,
                           NULL) != SQLITE_OK)
        return 0;
    int needs = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return needs;
}

/* What was said of the drive before, and was dealt with (bd_unlisted_seen). */
static int same_as_seen(bd_catalog *cat, int64_t media_id, const bd_unlisted *u)
{
    char key[48], seen[2400] = "", now[64];
    key_of(key, "unlisted_seen", media_id);
    if (!bd_setting_get(cat, key, seen, sizeof(seen))) return 0;
    int n = snprintf(now, sizeof(now), "%lld\t%lld\t", (long long)u->unknown, (long long)u->unknown_bytes);
    const char *example = strrchr(seen, '\t'); /* the folder in between may have another drive letter now */
    return strncmp(seen, now, (size_t)n) == 0 && example && strcmp(example + 1, u->example) == 0;
}

/* unlisted:<drive> = "<files>\t<bytes>\t<folder>\t<one of them>" */
void bd_unlisted_keep(bd_catalog *cat, int64_t media_id, const bd_unlisted *u)
{
    char key[48], was[2400] = "", now[2400];
    key_of(key, "unlisted", media_id);
    int is = bd_setting_get(cat, key, was, sizeof(was));
    snprintf(now, sizeof(now), "%lld\t%lld\t%s\t%s", (long long)u->unknown, (long long)u->unknown_bytes, u->folder, u->example);
    if (!u->unknown || same_as_seen(cat, media_id, u)) {
        if (is) bd_setting_del(cat, key);
    } else if (!is || strcmp(was, now) != 0) bd_setting_set(cat, key, now);
}

int bd_unlisted_next(bd_catalog *cat, int64_t after, bd_unlisted *out)
{
    sqlite3_stmt *q;
    memset(out, 0, sizeof(*out));
    if (!cat || !cat->db ||
        sqlite3_prepare_v2(cat->db, "SELECT m.id, k.value FROM media m JOIN settings k ON k.key='unlisted:'||m.id WHERE m.id>? AND m.retired_ms IS NULL ORDER BY m.id LIMIT 1", -1,
                           &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, after);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *v = (const char *)sqlite3_column_text(q, 1);
        char *end;
        out->media_id = sqlite3_column_int64(q, 0);
        out->unknown = strtoll(v, &end, 10);
        if (*end) out->unknown_bytes = strtoll(end + 1, &end, 10);
        if (*end) {
            size_t n = strcspn(++end, "\t");
            snprintf(out->folder, sizeof(out->folder), "%.*s", (int)n, end);
            if (end[n]) snprintf(out->example, sizeof(out->example), "%s", end + n + 1);
        }
    }
    sqlite3_finalize(q);
    return out->media_id != 0;
}

bd_status bd_unlisted_seen(bd_catalog *cat)
{
    return bd_exec(cat, "INSERT OR REPLACE INTO settings(key, value) SELECT 'unlisted_seen:'||substr(key,10), value FROM settings WHERE key GLOB 'unlisted:*';"
                        " DELETE FROM settings WHERE key GLOB 'unlisted:*'") == 0 ? BD_OK : bd_fail_db(cat, "note that the files are dealt with");
}

void bd_unlisted_look(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    bd_unlisted u;
    if (!cat || !cat->db || cat->jobs_open || !sqlite3_get_autocommit(cat->db) || !bd_unlisted_due(cat, media_id) || bd_media_hit(cat, media_id) ||
        bd_media_suspect(cat, media_id, NULL, NULL) || bd_media_copy_not_held(cat, media_id)) /* that is taken in first */
        return;
    char *root = bd_connected_root(cat, media_id), *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    char *label = bd_media_label_of(cat, media_id);
    bd_looked_begin(cat);
    if (dir && bd_unlisted_find(cat, "main", media_id, dir, cat->have_key ? cat->key : NULL, &u) == BD_OK) {
        if (u.taken == 1)
            bd_logf(log, log_ctx, "1 whole file on \"%s\" was not in this database's list, as a backup to it was cut off: it counts as backed up now", label ? label : "?");
        else if (u.taken)
            bd_logf(log, log_ctx, "%lld whole files on \"%s\" were not in this database's list, as a backup to it was cut off: they count as backed up now",
                    (long long)u.taken, label ? label : "?");
        if (u.whole && bd_media_present(cat, media_id)) {
            bd_unlisted_keep(cat, media_id, &u);
            bd_unlisted_due_set(cat, media_id, 0);
        }
    }
    if (cat->look_unlisted == media_id) cat->look_unlisted = 0;
    bd_looked_end(cat);
    free(label);
    free(dir);
    free(root);
}

void bd_unlisted_look_all(bd_catalog *cat, bd_log_fn log, void *log_ctx)
{
    int64_t ids[64];
    int n = 0;
    sqlite3_stmt *q;
    if (!cat || !cat->db || cat->jobs_open || sqlite3_prepare_v2(cat->db, "SELECT media_id FROM temp.connected ORDER BY media_id", -1, &q, NULL) != SQLITE_OK) return;
    while (n < 64 && sqlite3_step(q) == SQLITE_ROW) ids[n++] = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) bd_unlisted_look(cat, ids[i], log, log_ctx);
}
