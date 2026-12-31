/* What a plugged-in drive really holds of the copies recorded on it.
 *
 * Every time a drive is looked at (plugged in, before a backup, set up
 * again, or found without its ID file) what is there decides what counts,
 * not that its BRODALF folder is there. One look does it for all:
 *   - every copy by name and size, held against what the drive's folders list
 *     (drivelist.c): each folder is read once, and only a copy that is not
 *     listed as it should be is asked for. So before each backup, and as the
 *     drive is plugged in when that takes no time to speak of (LOOK_LIST_MS).
 *     When it was last done is kept (bd_looked_through),
 *   - else a sample of them (look_sample),
 *   - a few small ones read through (look_inside), so that contents written
 *     over in place, at the same size, are seen too; one that cannot be read
 *     at all says nothing of its contents: it does not count, but it is the
 *     drive's fault (BD_STAND_READ_ERRORS), and no sign of ransomware,
 *   - when one of those is not as it was written, every copy by name and
 *     size, and those that are not do not count from then on,
 *   - files nobody recorded beside copies that are gone: with those, or with
 *     contents replaced, it looks like ransomware (bd_looks_replaced), and
 *     the drive is left alone (BD_STAND_HIT).
 * The drive may carry a copy of the database that knows it better than the
 * open one (drivesays.c). What that one explains is neither lost nor
 * replaced: the open one's list is out of date there, and what it had in it
 * goes. And that list is looked at the same way, as it may have files that
 * the open one never heard of.
 * docs/DESIGN.md, "What a drive still holds". */
#include "disks.h"
#include "dbheader.h"
#include "drivelist.h"
#include "drivesays.h"
#include "store.h"

#include <stdlib.h>
#include <string.h>

/* How many copies the quick look goes to, and how many folders it takes them
 * from, one of each. */
enum { LOOK_COPIES = 64, LOOK_FOLDERS = 40 };
/* Copies read through: how many as a drive is plugged in or backed up to,
 * and how many more when one of them is wrong; for how long at most, and
 * only files up to this size. */
enum { LOOK_READ = 8, LOOK_READ_MORE = 48, LOOK_READ_MS = 1000, LOOK_READ_MORE_MS = 4000 };
#define LOOK_READ_SIZE ((int64_t)16 << 20)
#define LOOK_READ_BYTES ((int64_t)48 << 20)
/* Folders looked through for files nobody recorded, and files counted. */
enum { LOOK_BESIDE = 200, LOOK_BESIDE_FILES = 20000 };
/* As a drive is plugged in, its folders are listed for no longer than this,
 * and not when that did not do the last time. */
enum { LOOK_LIST_MS = 1500 };
/* Folders kept apart when it is said where copies are gone, how many of them
 * are named, and how many files that cannot be copied again. */
enum { GONE_FOLDERS = 1000, SAY_FOLDERS = 8, SAY_FILES = 20 };

/* A file nobody recorded beside a copy that is gone. */
typedef struct { char *path; int64_t size, mtime_ns; int same; } stranger;

/* Where copies are not as they were: n in one folder. what: the whole folder
 * is gone, those in it, or they have another size. */
typedef struct { char *folder; int64_t n; enum { GONE_FOLDER, GONE_FILES, OTHER_SIZE } what; } gone_in;

typedef struct {
    bd_catalog *cat;
    int64_t media_id;
    sqlite3 *db;    /* whose list is looked at: the open database's, or a copy's on the drive, */
    int64_t media;  /* the drive's number in it, */
    int list, encrypted; /* and which of says' lists that is */
    bd_drive_says *says;
    bd_says_reads reads;
    char *dir; /* this database's folder on the disk, with a slash */
    bd_copies_found f;
    int64_t untold;             /* not as recorded, and it cannot be told whether they are newer */
    int64_t may_gone, may_other; /* the same, but nothing says that they are BRODALF's */
    sqlite3_stmt *known; /* a path BRODALF wrote to the drive */
    char **beside;       /* folders looked through */
    int n_beside;
    int64_t read[LOOK_READ + LOOK_READ_MORE]; /* copies read through */
    int64_t seen[LOOK_COPIES];                /* copies in the sample */
    int n_read, n_seen;
    int read_errors; /* the drive gave errors for some of those not read */
    const bd_drive_list *files; /* what its folders list, or NULL */
    int64_t listed;             /* good copies that those list */
    int64_t unseen;             /* copies in folders that cannot be listed or asked: nothing is said of them */
    stranger *odd;              /* the strangers, by name */
    size_t n_odd, cap_odd;
    gone_in *in;
    size_t n_in, cap_in;
    int64_t more_in[2];         /* folders past those, [1] where copies have another size */
    const char *no_folder;      /* the copy counted now is in this folder, which is gone */
    int hidden;                 /* names on the drive say nothing to a person */
    int heed;                   /* bd_catalog_cancel stops the look */
} looker;

/* list: of says. */
static void looker_list(looker *k, int list)
{
    k->list = list;
    k->db = bd_drive_says_db(k->says, list, &k->media, &k->encrypted);
}

static int looker_begin(looker *k, bd_catalog *cat, int64_t media_id, const char *root)
{
    memset(k, 0, sizeof(*k));
    k->cat = cat;
    k->media_id = k->media = media_id;
    char *own = bd_media_catalog_dir(cat, root);
    k->dir = own ? bd_sprintf("%s/", own) : NULL;
    if (own) k->says = bd_drive_says_open(cat, media_id, own);
    free(own);
    if (!k->dir || !k->says) return -1;
    looker_list(k, 0);
    k->hidden = bd_media_hides_names(cat, media_id, NULL);
    k->reads = (bd_says_reads){LOOK_READ_MORE, 0, LOOK_READ_BYTES, bd_now_ms() + LOOK_READ_MORE_MS};
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT 1 FROM copies WHERE media_id=?1 AND path_on_media=?2 UNION ALL"
                           " SELECT 1 FROM forgotten_copies WHERE media_id=?1 AND path_on_media=?2 UNION ALL"
                           " SELECT 1 FROM plain_left WHERE media_id=?1 AND path_on_media=?2 LIMIT 1",
                           -1, &k->known, NULL) != SQLITE_OK)
        k->known = NULL;
    return 0;
}

static void beside_forget_list(looker *k)
{
    for (int i = 0; i < k->n_beside; i++) free(k->beside[i]);
    free(k->beside);
    k->beside = NULL;
    k->n_beside = 0;
    for (size_t i = 0; i < k->n_odd; i++) free(k->odd[i].path);
    free(k->odd);
    k->odd = NULL;
    k->n_odd = k->cap_odd = 0;
}

static void gone_forget(looker *k)
{
    for (size_t i = 0; i < k->n_in; i++) free(k->in[i].folder);
    free(k->in);
    k->in = NULL;
    k->n_in = k->cap_in = 0;
    k->more_in[0] = k->more_in[1] = 0;
}

static void beside_forget(looker *k)
{
    beside_forget_list(k);
    k->f.strangers = 0;
}

static void looker_end(looker *k)
{
    beside_forget(k);
    gone_forget(k);
    sqlite3_finalize(k->known);
    bd_drive_says_close(k->says);
    free(k->dir);
}

/* What the drive's folder says of one copy: 0 a file of the size it was
 * written with, 1 nothing there, 2 a bigger file, 3 a smaller one, -1 it
 * could not be looked at. dir ends in a slash. */
static int copy_is(const char *dir, const char *rel, int64_t stored_size)
{
    char *p = bd_sprintf("%s%s", dir, rel);
    bd_stat_t st;
    int rc = p ? bd_stat_ex(p, &st) : -1;
    free(p);
    if (rc == 0) return !st.is_file ? 1 : st.size == stored_size ? 0 : st.size > stored_size ? 2 : 3;
    return rc == 1 ? 1 : -1;
}

int bd_copy_there(const char *dir, const char *rel, int64_t stored_size)
{
    return copy_is(dir, rel, stored_size) == 0;
}

/* ---- Files nobody recorded ----------------------------------------------- */

typedef struct { looker *k; const char *folder; int seen; } beside_walk;

static int head_is(const char *path, int magic);

static int beside_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    beside_walk *b = ctx;
    looker *k = b->k;
    if (st->is_dir) return BD_WALK_SKIP;
    if (++b->seen > LOOK_BESIDE_FILES) return 1;
    size_t n = strlen(rel), m = sizeof(BD_TMP_MARKER) - 1;
    if (!st->is_file || (n > m && strcmp(rel + n - m, BD_TMP_MARKER) == 0) || bd_temp_name_is_short(rel)) return 0;
    char *path = bd_sprintf("%s%s", b->folder, rel);
    if (path && k->known) {
        sqlite3_reset(k->known);
        sqlite3_bind_int64(k->known, 1, k->media_id);
        sqlite3_bind_text(k->known, 2, path, -1, SQLITE_STATIC);
        int listed = sqlite3_step(k->known) != SQLITE_DONE || bd_drive_says_listed(k->says, path);
        sqlite3_reset(k->known);
        /* A list that cannot be read may have it: what begins as an encrypted
         * copy of BRODALF's is one. */
        char *at = !listed && bd_drive_says_unread(k->says) ? bd_sprintf("%s%s", k->dir, path) : NULL;
        if (at) listed = head_is(at, 1) == 0;
        free(at);
        if (!listed) {
            k->f.strangers++;
            if (k->n_odd == k->cap_odd && k->cap_odd < LOOK_BESIDE_FILES) {
                size_t cap = k->cap_odd ? k->cap_odd * 2 : 64;
                stranger *more = realloc(k->odd, cap * sizeof(*more));
                if (more) {
                    k->odd = more;
                    k->cap_odd = cap;
                }
            }
            if (k->n_odd < k->cap_odd) {
                k->odd[k->n_odd++] = (stranger){path, st->size, st->mtime_ns, 0};
                path = NULL;
            }
        }
    }
    free(path);
    return 0;
}

static void quiet(void *ctx, const char *path, const char *message)
{
    (void)ctx;
    (void)path;
    (void)message;
}

/* The files beside a copy that is gone, each folder once. Not in the
 * database's own folder: BRODALF's own files are there, and no copy. */
static void look_beside(looker *k, const char *rel)
{
    const char *slash = strrchr(rel, '/');
    if (!slash || k->n_beside >= LOOK_BESIDE) return;
    size_t n = (size_t)(slash - rel) + 1;
    for (int i = k->n_beside; i-- > 0;)
        if (strncmp(k->beside[i], rel, n) == 0 && !k->beside[i][n]) return;
    char **more = realloc(k->beside, (size_t)(k->n_beside + 1) * sizeof(*more));
    char *folder = bd_sprintf("%.*s", (int)n, rel);
    if (more) k->beside = more;
    if (!more || !folder) {
        free(folder);
        return;
    }
    k->beside[k->n_beside++] = folder;
    char *at = bd_sprintf("%s%.*s", k->dir, (int)n - 1, rel);
    bd_stat_t st;
    beside_walk b = {k, folder, 0};
    if (at && bd_stat(at, &st) == 0 && st.is_dir) bd_walk(at, beside_cb, quiet, &b);
    free(at);
}

/* The folder a person knows a copy by: on the drive, or, where names are
 * hidden there, the file's own. rel to its last '/' else. malloc'd. */
static char *folder_known(looker *k, int64_t id, const char *rel)
{
    const char *slash = strrchr(rel, '/');
    if (!k->hidden) return slash ? bd_sprintf("%.*s", (int)(slash - rel), rel) : bd_strdup("");
    char *f = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(k->cat->db,
                           "SELECT s.name, n.rel_path FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                           " JOIN sources s ON s.id=n.source_id WHERE c.id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *in = (const char *)sqlite3_column_text(q, 1);
        slash = strrchr(in, '/');
        f = slash ? bd_sprintf("%s/%.*s", (const char *)sqlite3_column_text(q, 0), (int)(slash - in), in)
                  : bd_strdup((const char *)sqlite3_column_text(q, 0));
    }
    sqlite3_finalize(q);
    return f;
}

/* One more copy that is not as it was. They come in the order of their
 * places, so its folder is among the last. */
static void gone_note(looker *k, int64_t id, const char *rel, int gone)
{
    if (k->list) return; /* not the open database's */
    int what = !gone ? OTHER_SIZE : k->no_folder && !k->hidden ? GONE_FOLDER : GONE_FILES;
    char *folder = what == GONE_FOLDER ? bd_sprintf("%.*s", (int)strlen(k->no_folder) - 1, k->no_folder) : folder_known(k, id, rel);
    if (!folder) return;
    for (size_t i = k->n_in; i-- > 0 && k->n_in - i <= 64;)
        if ((int)k->in[i].what == what && strcmp(k->in[i].folder, folder) == 0) {
            k->in[i].n++;
            free(folder);
            return;
        }
    if (k->n_in == k->cap_in && k->cap_in < GONE_FOLDERS) {
        size_t cap = k->cap_in ? GONE_FOLDERS : 16;
        gone_in *more = realloc(k->in, cap * sizeof(*more));
        if (more) {
            k->in = more;
            k->cap_in = cap;
        }
    }
    if (k->n_in == k->cap_in) {
        k->more_in[what == OTHER_SIZE]++;
        free(folder);
        return;
    }
    k->in[k->n_in].folder = folder;
    k->in[k->n_in].n = 1;
    k->in[k->n_in++].what = what;
}

/* A copy at rel is as copy_is said. hash, written_ms, news: what
 * the list says of it. marks (may be NULL): what is so of copy id from now on. */
static int count_copy(looker *k, int64_t id, const char *rel, int is, const char *hash, int64_t written_ms, int64_t news, int sealed, bd_copy_marks *marks)
{
    if (is < 0) {
        k->unseen++;
        return 0;
    }
    if (is > 0) {
        char *path = bd_sprintf("%s%s", k->dir, rel);
        bd_stat_t st;
        int there = is != 1 && path && bd_stat(path, &st) == 0;
        bd_says_what w = is == 1 || there ? bd_drive_says_why(k->says, k->list, path, rel, hash, written_ms, news, sealed || k->encrypted, there ? &st : NULL, &k->reads) : BD_SAYS_NOTHING;
        free(path);
        if (w == BD_SAYS_OTHER || w == BD_SAYS_GONE) {
            if (w == BD_SAYS_OTHER) k->f.looked++, k->f.there++; /* a copy of BRODALF's */
            k->f.replaced++;
            return marks ? bd_copy_marks_add(marks, id, k->media_id, BD_COPY_NOT_ITS_PLACE, 0) : 0;
        }
        if (w == BD_SAYS_UNTOLD || w == BD_SAYS_PERHAPS) {
            k->f.looked++;
            if (w == BD_SAYS_UNTOLD) k->f.there++, k->untold++;
            else if (is == 1) {
                k->may_gone++;
                look_beside(k, rel);
            } else k->may_other++;
            return marks && !(bd_drive_says_unread(k->says) & BD_SAYS_NOT_NOW) ? bd_copy_marks_add(marks, id, k->media_id, BD_COPY_MISSING, 0) : 0;
        }
    }
    k->f.looked++;
    if (is == 0) k->f.there++;
    else if (is == 1) {
        k->f.gone++;
        look_beside(k, rel);
    } else if (is == 2) k->f.longer++;
    else k->f.shorter++;
    if (is > 0) gone_note(k, id, rel, is == 1);
    return is > 0 && marks ? bd_copy_marks_add(marks, id, k->media_id, is != 1 ? BD_COPY_BAD : BD_COPY_MISSING, 0) : 0;
}

/* A list on the drive that may explain it cannot be opened. That much spoilt
 * at once is no newer backup, whatever that list has. What is less cannot be
 * told, and is no reason for an alarm. */
static void weigh(looker *k)
{
    int64_t n = (k->may_gone < k->f.strangers ? k->may_gone : k->f.strangers) + k->may_other;
    if (n >= 3 && n * 2 >= k->f.looked) {
        k->f.gone += k->may_gone;
        k->f.longer += k->may_other;
    } else {
        k->untold += k->may_gone + k->may_other;
        if (!k->f.gone) k->f.strangers = 0;
    }
    k->may_gone = k->may_other = 0;
    k->f.untold = k->untold;
}

/* ---- The quick look ------------------------------------------------------- */

/* What the statements of a look give of a copy. */
#define LOOK_COLS "c.path_on_media, c.stored_size, c.id, v.hash, c.written_ms, MAX(c.written_ms, COALESCE(c.last_full_check_ms,0)), c.encrypted"

/* One of the sample: q gives LOOK_COLS. */
static void sample_copy(looker *k, sqlite3_stmt *q)
{
    int64_t id = sqlite3_column_int64(q, 2);
    for (int i = 0; i < k->n_seen; i++)
        if (k->seen[i] == id) return;
    if (k->n_seen < LOOK_COPIES) k->seen[k->n_seen++] = id;
    const char *path = (const char *)sqlite3_column_text(q, 0);
    count_copy(k, id, path, copy_is(k->dir, path, sqlite3_column_int64(q, 1)), (const char *)sqlite3_column_text(q, 3), sqlite3_column_int64(q, 4),
               sqlite3_column_int64(q, 5), sqlite3_column_int(q, 6), NULL);
}

/* One copy from each of the top folders on the drive (a folder for each
 * backup root), then from the folders in those, then some anywhere, others
 * each time. */
static void look_sample(looker *k)
{
    /* ?2 (a folder with its slash, "" for the top) to ?3, the first path past
     * it: the first copy past what was looked at already, ?4. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(k->db,
                           "SELECT " LOOK_COLS " FROM copies c JOIN versions v ON v.id=c.version_id WHERE c.media_id=?1 AND c.path_on_media>=?2"
                           " AND c.path_on_media<?3 AND c.state='ok' ORDER BY c.path_on_media LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    char *folders[LOOK_FOLDERS + 1];
    int nf = 0, looked = 0;
    folders[nf++] = bd_strdup("");
    for (int f = 0; f < nf && looked < LOOK_FOLDERS; f++) {
        if (!folders[f]) continue;
        size_t base = strlen(folders[f]);
        char *from = bd_strdup(folders[f]);
        /* '0' follows '/': past everything in the folder. */
        char *to = base ? bd_strdup(folders[f]) : bd_strdup("\xf4\x8f\xbf\xbf");
        if (base && to) to[base - 1] = '0';
        while (from && to && looked < LOOK_FOLDERS) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, k->media);
            sqlite3_bind_text(q, 2, from, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(q, 3, to, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(q) != SQLITE_ROW) break;
            const char *path = (const char *)sqlite3_column_text(q, 0);
            const char *slash = strchr(path + base, '/');
            looked++;
            sample_copy(k, q);
            free(from);
            if (slash) {
                size_t n = (size_t)(slash - path) + 1;
                from = bd_strdup(path);
                if (from) {
                    from[n] = '\0';
                    if (nf < LOOK_FOLDERS) folders[nf++] = bd_strdup(from);
                    from[n - 1] = '0';
                }
            } else {
                /* A file in the folder itself: on to the next name. */
                from = bd_sprintf("%s\x01", path);
            }
        }
        free(from);
        free(to);
    }
    sqlite3_finalize(q);
    for (int f = 0; f < nf; f++) free(folders[f]);
    int64_t lo = 0, hi = 0;
    if (sqlite3_prepare_v2(k->db, "SELECT (SELECT MIN(id) FROM copies), (SELECT MAX(id) FROM copies)", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) {
            lo = sqlite3_column_int64(q, 0);
            hi = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    if (hi < lo || sqlite3_prepare_v2(k->db,
                                      /* The first of its own in the next 64, by the number alone: a
                                       * drive's copies lie together, or among those of the drives
                                       * backed up with it. */
                                      "SELECT " LOOK_COLS " FROM copies c CROSS JOIN versions v ON v.id=c.version_id WHERE c.id>=?2 AND c.id<?2+64"
                                      " AND +c.media_id=?1 AND +c.state='ok' ORDER BY c.id LIMIT 1",
                                      -1, &q, NULL) != SQLITE_OK)
        return;
    for (int i = looked; i < LOOK_COPIES; i++) {
        uint64_t r = 0;
        if (bd_random_bytes(&r, sizeof(r)) != 0) break;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, k->media);
        sqlite3_bind_int64(q, 2, lo + (int64_t)(r % (uint64_t)(hi - lo + 1)));
        if (sqlite3_step(q) == SQLITE_ROW) sample_copy(k, q);
    }
    sqlite3_finalize(q);
}

/* ---- A few read through --------------------------------------------------- */

typedef struct { int64_t id, size; char *rel; char hash[BD_HASH_HEX_LEN + 1]; int sealed; } read_item;

static int read_smaller_first(const void *a, const void *b)
{
    const read_item *x = a, *y = b;
    return x->size != y->size ? (x->size < y->size ? -1 : 1) : x->id < y->id ? -1 : x->id > y->id;
}

/* The first 4 KB: all zeros, as a disk that lost what was written leaves
 * them, or (magic) without the mark every encrypted copy begins with, -1
 * when that cannot be read. */
static int head_is(const char *path, int magic)
{
    unsigned char b[4096];
    FILE *in = bd_test_copy_fails(path) ? NULL : bd_fopen_own(path);
    size_t n = in ? fread(b, 1, sizeof(b), in) : 0;
    int failed = !in || ferror(in);
    if (in) fclose(in);
    if (magic && failed) return -1;
    if (magic) return (n < 8 || memcmp(b, "BRDLFENC", 8) != 0);
    for (size_t i = 0; i < n; i++)
        if (b[i]) return 0;
    return n > 0;
}

static int read_add(looker *k, read_item *v, int n, sqlite3_stmt *q)
{
    int64_t id = sqlite3_column_int64(q, 0);
    for (int i = 0; i < n; i++)
        if (v[i].id == id) return n;
    for (int i = 0; i < k->n_read; i++)
        if (k->read[i] == id) return n;
    memset(&v[n], 0, sizeof(v[n]));
    v[n].id = id;
    v[n].rel = bd_strdup((const char *)sqlite3_column_text(q, 1));
    v[n].size = sqlite3_column_int64(q, 2);
    v[n].sealed = sqlite3_column_int(q, 3);
    snprintf(v[n].hash, sizeof(v[n].hash), "%s", (const char *)sqlite3_column_text(q, 4));
    return v[n].rel ? n + 1 : n;
}

/* Up to want copies read through, others each time, the smallest of those
 * drawn first, for no longer than max_ms: those that are not as they were
 * written, or cannot be read, are counted, and marked so in marks (may be
 * NULL). Without
 * the passphrase an encrypted copy is only looked at where it begins. */
static void look_inside(looker *k, int want, int64_t max_ms, bd_copy_marks *marks)
{
    enum { DRAWN = 4 };
    if (want > (int)(sizeof(k->read) / sizeof(k->read[0])) - k->n_read) want = (int)(sizeof(k->read) / sizeof(k->read[0])) - k->n_read;
    read_item *v = want > 0 ? calloc((size_t)want * DRAWN, sizeof(*v)) : NULL;
    if (!v) return;
    int n = 0, whole = k->encrypted;
    sqlite3_stmt *q;
    int64_t lo = 0, hi = -1;
    if (sqlite3_prepare_v2(k->db, "SELECT (SELECT MIN(id) FROM copies), (SELECT MAX(id) FROM copies)", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_type(q, 0) != SQLITE_NULL) {
            lo = sqlite3_column_int64(q, 0);
            hi = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
#define READ_COLS "SELECT c.id, c.path_on_media, c.stored_size, c.encrypted, v.hash FROM copies c CROSS JOIN versions v ON v.id=c.version_id WHERE "
    if (hi >= lo && sqlite3_prepare_v2(k->db,
                                       READ_COLS "c.id>=?2 AND c.id<?2+1000 AND +c.media_id=?1 AND +c.state='ok'"
                                                 " AND c.stored_size BETWEEN 1 AND ?3 ORDER BY c.id LIMIT 1",
                                       -1, &q, NULL) == SQLITE_OK) {
        for (int i = 0; i < want * DRAWN; i++) {
            uint64_t r = 0;
            if (bd_random_bytes(&r, sizeof(r)) != 0) break;
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, k->media);
            sqlite3_bind_int64(q, 2, lo + (int64_t)(r % (uint64_t)(hi - lo + 1)));
            sqlite3_bind_int64(q, 3, LOOK_READ_SIZE);
            if (sqlite3_step(q) == SQLITE_ROW) n = read_add(k, v, n, q);
        }
        sqlite3_finalize(q);
    }
    if (n < want && sqlite3_prepare_v2(k->db, READ_COLS "c.media_id=?1 AND c.state='ok' ORDER BY c.path_on_media LIMIT ?2", -1, &q,
                                       NULL) == SQLITE_OK) {
        /* Few copies, or few of this drive's among the others'. */
        sqlite3_bind_int64(q, 1, k->media);
        sqlite3_bind_int(q, 2, want * DRAWN);
        while (n < want && bd_row(k->cat, q)) {
            int64_t size = sqlite3_column_int64(q, 2);
            if (size > 0 && size <= LOOK_READ_SIZE) n = read_add(k, v, n, q);
        }
        sqlite3_finalize(q);
    }
    if (n) qsort(v, (size_t)n, sizeof(*v), read_smaller_first);
    int64_t until = bd_now_ms() + max_ms, bytes = 0;
    int read = 0;
    for (int i = 0; i < n && read < want && bytes < LOOK_READ_BYTES && bd_now_ms() < until && bd_now_ms() >= until - max_ms; i++) {
        if (copy_is(k->dir, v[i].rel, v[i].size) != 0) continue; /* counted by its size */
        char *path = bd_sprintf("%s%s", k->dir, v[i].rel);
        if (!path) break;
        char hash[BD_HASH_HEX_LEN + 1] = "";
        int sealed = whole || v[i].sealed, wrong, unreadable = 0;
        if (sealed && !k->cat->have_key) {
            wrong = head_is(path, 1);
            unreadable = wrong < 0;
        }
        else {
            int rc = bd_hash_copy_fresh(path, sealed ? k->cat->key : NULL, hash, NULL);
            if (rc == -4) {
                free(path);
                break; /* stopped */
            }
            unreadable = rc == -1;
            wrong = rc != 0 || strcmp(hash, v[i].hash) != 0;
        }
        read++;
        bytes += v[i].size;
        k->read[k->n_read++] = v[i].id;
        if (unreadable) {
            k->f.unreadable++;
            bd_copy_found why = bd_copy_why_unreadable(path);
            if (why == BD_COPY_UNREADABLE) k->read_errors = 1;
            if (marks) bd_copy_marks_add(marks, v[i].id, k->media_id, why, 0);
            free(path);
            continue;
        }
        if (wrong && hash[0] && bd_drive_says_holds(k->says, v[i].rel, hash, v[i].size) == BD_SAYS_OTHER) {
            k->f.replaced++;
            if (marks) bd_copy_marks_add(marks, v[i].id, k->media_id, BD_COPY_NOT_ITS_PLACE, 0);
            free(path);
            continue;
        }
        if (wrong && bd_drive_says_unread(k->says) && (hash[0] || !sealed)) { /* one that opens is BRODALF's */
            if (sealed) k->untold++;
            else k->may_other++;
            if (marks && !(bd_drive_says_unread(k->says) & BD_SAYS_NOT_NOW)) bd_copy_marks_add(marks, v[i].id, k->media_id, BD_COPY_MISSING, 0);
            free(path);
            continue;
        }
        k->f.read++;
        if (wrong) {
            k->f.wrong++;
            if (head_is(path, 0)) k->f.zeros++;
            if (marks) bd_copy_marks_add(marks, v[i].id, k->media_id, BD_COPY_BAD, 1);
        }
        free(path);
    }
    for (int i = 0; i < n; i++) free(v[i].rel);
    free(v);
}

/* ---- What it comes to ----------------------------------------------------- */

int bd_looks_replaced(const bd_copies_found *f)
{
    /* Shorter ones and zeros are what a pulled drive leaves, of what was
     * written last. Most of the copies at once it does not: that is a program
     * that wipes files, or a disk that falls apart, and nothing is to be
     * written to either. */
    int64_t inside = f->wrong - f->zeros, spoilt = f->shorter + f->longer + inside;
    if (spoilt >= 20 && spoilt * 2 >= f->looked) return 1;
    int64_t n = (f->gone < f->strangers ? f->gone : f->strangers) + f->longer;
    if (inside >= 3 && inside * 10 >= f->read) return 1;
    n += inside;
    return n >= 3 && (n >= 20 || n * 10 >= f->looked);
}

int bd_none_left(const bd_copies_found *f)
{
    return f->looked > 0 && (!f->there || (f->read > 0 && f->wrong == f->read && (f->read >= 3 || f->read >= f->there)));
}

/* ---- The copy of the database on it --------------------------------------- */

typedef struct { int64_t rev; int state; } last_db; /* state: 0 not there, 1 reads as one, -1 it does not, -2 it cannot be read */

static int last_db_cb(void *ctx, const bd_catalog_copy_info *info)
{
    last_db *l = ctx;
    if (info->revision != l->rev) return info->revision < l->rev;
    bd_dbheader h;
    int d = l->state == 1 ? BD_DBH_CANNOT_READ : bd_dbh_read(info->path, &h);
    if (d != BD_DBH_CANNOT_READ) l->state = d == BD_DBH_OK ? 1 : -1;
    else if (!l->state) l->state = -2;
    return 0;
}

/* The copy of the database put on the drive last, gone from it or written
 * over: it is not counted on, said, and the next backup puts one there. */
static void look_database(looker *k, const char *label, bd_log_fn log, void *log_ctx)
{
    bd_catalog *cat = k->cat;
    sqlite3_stmt *q;
    last_db l = {0, 0};
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(revision,0) FROM media_catalog WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, k->media_id);
    if (sqlite3_step(q) == SQLITE_ROW) l.rev = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    if (l.rev <= 0) return;
    char *own = bd_sprintf("%.*s", (int)strlen(k->dir) - 1, k->dir);
    bd_stat_t st;
    int there = own && bd_stat(own, &st) == 0 && st.is_dir;
    /* Where another one is, the drive was emptied and filled again. */
    int other = bd_drive_says_lists(k->says) > 1 || bd_drive_says_unread(k->says);
    if (there) bd_find_catalog_revisions(own, last_db_cb, &l);
    free(own);
    if (!there || l.state == 1 || !bd_media_present(cat, k->media_id)) return;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media_catalog SET revision=NULL, written_ms=NULL WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, k->media_id);
    sqlite3_step(q);
    sqlite3_finalize(q);
    bd_catalog_mark_changed(cat);
    if (other) return;
    bd_logf(log, log_ctx, l.state == -2 ? "the newest copy of the database on \"%s\" could not be read: a backup to it puts a new one there"
                          : l.state   ? "the newest copy of the database on \"%s\" was written over by something else: a backup to it puts a new one there"
                                      : "the newest copy of the database on \"%s\" is gone from it: a backup to it puts a new one there", label);
}

/* ---- The whole look -------------------------------------------------------- */

/* Every copy by name and size: one that its folder lists as it should be is
 * there, any other is asked for. 0, or -1 when it did not get to the end. */
static int look_every(looker *k, bd_copy_marks *marks)
{
    sqlite3_stmt *q = NULL, *m = NULL;
    int stopped = 0;
    int64_t read = k->f.read, wrong = k->f.wrong, zeros = k->f.zeros, unreadable = k->f.unreadable;
    beside_forget(k);
    gone_forget(k);
    memset(&k->f, 0, sizeof(k->f));
    k->f.read = read;
    k->f.wrong = wrong;
    k->f.zeros = zeros;
    k->f.unreadable = unreadable;
    k->unseen = k->listed = 0;
    char *no_folder = NULL; /* a folder that is not there, with its slash: nothing in it is */
    if (sqlite3_prepare_v2(k->db,
                           /* One found damaged does not count as it is: a backup may
                            * have moved it aside to write it again. */
                           "SELECT path_on_media, stored_size, id FROM copies WHERE media_id=? AND state='ok' ORDER BY path_on_media", -1, &q, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(k->db, "SELECT " LOOK_COLS " FROM copies c JOIN versions v ON v.id=c.version_id WHERE c.id=?", -1, &m, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    sqlite3_bind_int64(q, 1, k->media);
    while (!stopped && bd_row(k->cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 0);
        int64_t id = sqlite3_column_int64(q, 2);
        int is;
        if (k->files && bd_drive_list_has(k->files, rel, sqlite3_column_int64(q, 1))) {
            k->f.looked++;
            k->f.there++;
            k->listed++;
            continue;
        }
        if (k->heed && bd_cancelled(k->cat)) break;
        if (no_folder && strncmp(rel, no_folder, strlen(no_folder)) == 0) {
            is = 1;
        } else {
            free(no_folder);
            no_folder = NULL;
            is = copy_is(k->dir, rel, sqlite3_column_int64(q, 1));
            /* The highest folder above it that is gone too. */
            const char *slash = is == 1 ? strchr(rel, '/') : NULL;
            while (slash) {
                size_t n = (size_t)(slash - rel);
                char *f = bd_sprintf("%s%.*s", k->dir, (int)n, rel);
                bd_stat_t st;
                int there = f ? bd_stat_ex(f, &st) : -1;
                free(f);
                if (there == 1) {
                    no_folder = bd_sprintf("%.*s/", (int)n, rel);
                    break;
                }
                slash = there == 0 ? strchr(slash + 1, '/') : NULL;
            }
        }
        sqlite3_reset(m);
        sqlite3_bind_int64(m, 1, id);
        if (!bd_row(k->cat, m)) stopped = 1;
        k->no_folder = no_folder;
        if (!stopped && count_copy(k, id, rel, is, (const char *)sqlite3_column_text(m, 3), sqlite3_column_int64(m, 4), sqlite3_column_int64(m, 5),
                                   sqlite3_column_int(m, 6), marks) != 0)
            stopped = 1;
        k->no_folder = NULL;
    }
    sqlite3_finalize(m);
    if (sqlite3_finalize(q) != SQLITE_OK) stopped = 1; /* not every copy was looked for */
    free(no_folder);
    return stopped || (k->heed && bd_cancelled(k->cat)) ? -1 : 0;
}

/* Files at the place, and of the size, of a copy that does not count: they are in
 * the list all the same. How many. */
static int64_t listed_beside(looker *k)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(k->cat->db, "SELECT path_on_media, stored_size FROM copies WHERE media_id=? AND state<>'ok'", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, k->media_id);
    while (bd_row(k->cat, q)) n += bd_drive_list_has(k->files, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1));
    sqlite3_finalize(q);
    return n;
}

static int stranger_order(const void *a, const void *b)
{
    const stranger *x = a, *y = b;
    return x->size != y->size ? (x->size < y->size ? -1 : 1) : x->mtime_ns < y->mtime_ns ? -1 : x->mtime_ns > y->mtime_ns;
}

/* Strangers beside copies that are gone may be those copies, which a person
 * gave other names or moved to another folder there: of the same size and
 * date, and those of them that are read (the small ones, a few) with the
 * same contents. Those are no sign of ransomware, which writes others. */
static void beside_moved(looker *k)
{
    if (!k->files || k->f.gone < 3 || k->n_odd < 3) return;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(k->db,
                           "SELECT c.path_on_media, c.stored_size, c.stored_mtime_ns, c.encrypted, v.hash FROM copies c JOIN versions v ON v.id=c.version_id"
                           " WHERE c.media_id=? AND c.state='ok'",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, k->media);
    qsort(k->odd, k->n_odd, sizeof(*k->odd), stranger_order);
    int64_t same = 0, until = bd_now_ms() + LOOK_READ_MS;
    int read = 0, wrong = 0;
    while (!wrong && bd_row(k->cat, q)) {
        if (bd_drive_list_has(k->files, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1))) continue;
        stranger x = {NULL, sqlite3_column_int64(q, 1), sqlite3_column_int64(q, 2), 0};
        size_t from = 0, to = k->n_odd;
        while (from < to) {
            size_t mid = from + (to - from) / 2;
            if (stranger_order(&k->odd[mid], &x) < 0) from = mid + 1;
            else to = mid;
        }
        while (from < k->n_odd && k->odd[from].same && stranger_order(&k->odd[from], &x) == 0) from++;
        if (from == k->n_odd || stranger_order(&k->odd[from], &x) != 0) continue;
        k->odd[from].same = 1;
        same++;
        if (read >= LOOK_READ || x.size <= 0 || x.size > LOOK_READ_SIZE || bd_now_ms() >= until) continue;
        char *path = bd_sprintf("%s%s", k->dir, k->odd[from].path), hash[BD_HASH_HEX_LEN + 1] = "";
        int sealed = k->encrypted || sqlite3_column_int(q, 3);
        if (!path) break;
        if (sealed && !k->cat->have_key) wrong = head_is(path, 1) != 0;
        else wrong = bd_hash_copy_fresh(path, sealed ? k->cat->key : NULL, hash, NULL) != 0 || strcmp(hash, (const char *)sqlite3_column_text(q, 4)) != 0;
        read++;
        free(path);
    }
    sqlite3_finalize(q);
    if (!wrong) k->f.strangers = k->f.strangers > same ? k->f.strangers - same : 0;
}

/* ---- Copies under another name ------------------------------------------- */

/* Folders whose copies are gone, and that are there under another name or in
 * another folder of BRODALF's: a person renamed or moved them. For how long
 * they are looked for, in how many folders, and how many are kept. */
enum { ELSEWHERE_MS = 1500, ELSEWHERE_FOLDERS = 4000, ELSEWHERE_KEPT = 8, ELSEWHERE_ASKED = 5 };

typedef struct { char *tail; int64_t size, mtime_ns; } sample_file;
typedef struct { char *was, *is; int64_t n; sample_file s[ELSEWHERE_ASKED]; int n_s; } elsewhere;

static void renamed_key(char key[48], int64_t media_id)
{
    snprintf(key, 48, "renamed_inside:%lld", (long long)media_id);
}

static void elsewhere_free(elsewhere *v, int n)
{
    for (int i = 0; i < n; i++) {
        free(v[i].was);
        free(v[i].is);
        for (int k = 0; k < v[i].n_s; k++) free(v[i].s[k].tail);
    }
}

/* Some of the copies that were in the folder, with what is asked of them. */
static void elsewhere_sample(looker *k, elsewhere *e)
{
    sqlite3_stmt *q;
    char *from = bd_sprintf("%s/", e->was), *to = bd_sprintf("%s0", e->was); /* '0' follows '/' */
    if (from && to && sqlite3_prepare_v2(k->db, "SELECT path_on_media, stored_size, stored_mtime_ns FROM copies WHERE media_id=?1 AND path_on_media>=?2 AND path_on_media<?3"
                                                " AND stored_size>0 ORDER BY (id*7919)%1009 LIMIT ?4", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, k->media);
        sqlite3_bind_text(q, 2, from, -1, SQLITE_STATIC);
        sqlite3_bind_text(q, 3, to, -1, SQLITE_STATIC);
        sqlite3_bind_int(q, 4, ELSEWHERE_ASKED);
        while (e->n_s < ELSEWHERE_ASKED && bd_row(k->cat, q)) {
            sample_file *s = &e->s[e->n_s];
            s->tail = bd_strdup((const char *)sqlite3_column_text(q, 0) + strlen(from));
            s->size = sqlite3_column_int64(q, 1);
            s->mtime_ns = sqlite3_column_int64(q, 2);
            if (s->tail) e->n_s++;
        }
        sqlite3_finalize(q);
    }
    free(from);
    free(to);
}

/* The folder at (rel, under k->dir) holds what the other one held: each of
 * those asked for, by its name, size and date. */
static int elsewhere_is(const looker *k, const elsewhere *e, const char *rel)
{
    for (int i = 0; i < e->n_s; i++) {
        char *p = bd_sprintf("%s%s/%s", k->dir, rel, e->s[i].tail);
        bd_stat_t st;
        int64_t off = 0;
        int is = p && bd_stat(p, &st) == 0 && st.is_file && st.size == e->s[i].size;
        if (is) off = st.mtime_ns > e->s[i].mtime_ns ? st.mtime_ns - e->s[i].mtime_ns : e->s[i].mtime_ns - st.mtime_ns;
        free(p);
        if (!is || off > (int64_t)2 * 1000000000) return 0; /* FAT keeps two seconds */
    }
    return e->n_s > 0;
}

typedef struct { const looker *k; elsewhere *v; int n; char **dirs; size_t nd, cap; const char *at; int64_t until; } elsewhere_walk;

static int elsewhere_dir(void *ctx, const char *name, int is_dir)
{
    elsewhere_walk *w = ctx;
    if (!is_dir || w->nd >= ELSEWHERE_FOLDERS) return 0;
    if (w->nd == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 64;
        char **more = realloc(w->dirs, cap * sizeof(*more));
        if (!more) return 1;
        w->dirs = more;
        w->cap = cap;
    }
    char *rel = *w->at ? bd_sprintf("%s/%s", w->at, name) : bd_strdup(name);
    if (rel) w->dirs[w->nd++] = rel;
    return bd_now_ms() >= w->until;
}

/* The folders that are gone looked for among all there are. */
static void look_renamed(looker *k)
{
    elsewhere v[ELSEWHERE_KEPT];
    int n = 0, left;
    memset(v, 0, sizeof(v));
    if (k->list || k->hidden) return;
    for (size_t i = 0; i < k->n_in && n < ELSEWHERE_KEPT; i++) {
        if (k->in[i].what != GONE_FOLDER) continue;
        v[n].was = bd_strdup(k->in[i].folder);
        v[n].n = k->in[i].n;
        if (!v[n].was) continue;
        elsewhere_sample(k, &v[n]);
        n++;
    }
    left = n;
    elsewhere_walk w = {k, v, n, NULL, 0, 0, "", bd_now_ms() + ELSEWHERE_MS};
    if (n) bd_list_kinds(k->dir, elsewhere_dir, &w);
    for (size_t i = 0; i < w.nd && left; i++) {
        for (int e = 0; e < n; e++)
            if (!v[e].is && strcmp(v[e].was, w.dirs[i]) != 0 && elsewhere_is(k, &v[e], w.dirs[i])) {
                v[e].is = bd_strdup(w.dirs[i]);
                left--;
            }
        if (bd_now_ms() >= w.until) break;
        char *path = bd_sprintf("%s%s", k->dir, w.dirs[i]), *rel = bd_strdup(w.dirs[i]);
        w.at = rel;
        if (path && rel && w.nd < ELSEWHERE_FOLDERS) bd_list_kinds(path, elsewhere_dir, &w);
        free(path);
        free(rel);
    }
    for (size_t i = 0; i < w.nd; i++) free(w.dirs[i]);
    free(w.dirs);
    /* Kept, to be said until they are back. */
    char key[48], *text = NULL;
    renamed_key(key, k->media_id);
    char *had = malloc(16384);
    if (had && !bd_setting_get(k->cat, key, had, 16384)) had[0] = '\0';
    if (had) text = bd_strdup(had);
    for (int e = 0; e < n && text; e++) {
        if (!v[e].is) continue;
        char *line = bd_sprintf("%s\t%s\t%lld\n", v[e].was, v[e].is, (long long)v[e].n);
        if (line && !strstr(text, line) && strlen(text) + strlen(line) < 16000) {
            char *more = bd_sprintf("%s%s", text, line);
            free(text);
            text = more;
        }
        free(line);
    }
    if (text && had && strcmp(text, had) != 0) bd_setting_set(k->cat, key, text);
    free(text);
    free(had);
    elsewhere_free(v, n);
}

/* Each line of the setting: fn not 0: that line goes. How many are left. */
typedef int (*renamed_line)(void *ctx, const char *was, const char *is, int64_t n);

static int renamed_lines(bd_catalog *cat, int64_t media_id, renamed_line fn, void *ctx)
{
    char key[48], *v = malloc(16384), *kept = NULL;
    int left = 0, went = 0;
    renamed_key(key, media_id);
    if (!v || !bd_setting_get(cat, key, v, 16384)) {
        free(v);
        return 0;
    }
    kept = bd_strdup("");
    for (char *line = v, *end; *line && (end = strchr(line, '\n')) != NULL; line = end + 1) {
        *end = '\0';
        char *is = strchr(line, '\t'), *n = is ? strchr(is + 1, '\t') : NULL;
        if (!n) continue;
        *is++ = *n++ = '\0';
        if (fn(ctx, line, is, strtoll(n, NULL, 10))) {
            went++;
            continue;
        }
        left++;
        char *more = kept ? bd_sprintf("%s%s\t%s\t%s\n", kept, line, is, n) : NULL;
        free(kept);
        kept = more;
    }
    if (went && kept) {
        if (*kept) bd_setting_set(cat, key, kept);
        else bd_setting_del(cat, key);
    }
    free(kept);
    free(v);
    return left;
}

typedef struct { const char *dir; int back; } renamed_ctx;

static int renamed_back_cb(void *ctx, const char *was, const char *is, int64_t n)
{
    renamed_ctx *r = ctx;
    char *a = bd_sprintf("%s/%s", r->dir, was), *b = bd_sprintf("%s/%s", r->dir, is);
    bd_stat_t st;
    int back = a && bd_stat(a, &st) == 0 && st.is_dir, there = b && bd_stat(b, &st) == 0 && st.is_dir;
    (void)n;
    free(a);
    free(b);
    /* Both there: a backup made the folder again, and the copies are still in
     * the other. */
    r->back |= back && !there;
    return !there;
}

int bd_renamed_back(bd_catalog *cat, int64_t media_id, const char *root)
{
    renamed_ctx r = {bd_media_catalog_dir(cat, root), 0};
    bd_stat_t st;
    if (r.dir && bd_stat(r.dir, &st) == 0) renamed_lines(cat, media_id, renamed_back_cb, &r);
    free((char *)r.dir);
    return r.back;
}

typedef struct { bd_renamed_fn fn; void *ctx; int64_t media_id; int stop; } list_ctx;

static int renamed_list_cb(void *ctx, const char *was, const char *is, int64_t n)
{
    list_ctx *l = ctx;
    if (!l->stop) l->stop = l->fn(l->ctx, l->media_id, was, is, n);
    return 0;
}

int bd_list_renamed_inside(bd_catalog *cat, int64_t media_id, bd_renamed_fn fn, void *ctx)
{
    list_ctx l = {fn, ctx, media_id, 0};
    return cat && cat->db ? renamed_lines(cat, media_id, renamed_list_cb, &l) : 0;
}

/* rel is in a folder that is there under another name. */
typedef struct { const char *rel; int in; } in_renamed;

static int in_renamed_cb(void *ctx, const char *was, const char *is, int64_t n)
{
    in_renamed *r = ctx;
    size_t len = strlen(was);
    (void)is;
    (void)n;
    r->in |= strncmp(r->rel, was, len) == 0 && r->rel[len] == '/';
    return 0;
}

typedef struct { const char *label; bd_log_fn log; void *log_ctx; } say_renamed_ctx;

static int say_renamed_cb(void *ctx, const char *was, const char *is, int64_t n)
{
    say_renamed_ctx *s = ctx;
    bd_logf(s->log, s->log_ctx, n == 1 ? "%lld copy on \"%s\" is there under another name: the folder \"%s\" is \"%s\" now. Give it its old name back, or move what is in it back to the old folder if that is there again, and it counts again"
                                       : "%lld copies on \"%s\" are there under another name: the folder \"%s\" is \"%s\" now. Give it its old name back, or move what is in it back to the old folder if that is there again, and they count again",
            (long long)n, s->label, was, is);
    return 0;
}

/* The open database's list held against those on the drive: where one of them
 * has other contents, or knows that the drive was emptied since, and the drive
 * is so, the open one's is out of date. Before anything is counted: by size
 * and date of the copies that they differ in alone. 0, or -1. */
static int look_apart(looker *k, bd_copy_marks *marks)
{
    static const char LIST[] = "SELECT c.path_on_media, c.stored_size, c.id, v.hash, c.written_ms, MAX(c.written_ms, COALESCE(c.last_full_check_ms,0)), c.encrypted, c.state='ok', c.stored_mtime_ns"
                               " FROM copies c JOIN versions v ON v.id=c.version_id WHERE c.media_id=?1 ORDER BY c.path_on_media";
    int bad = 0;
    for (int i = 1; i < bd_drive_says_lists(k->says) && !bad; i++) {
        sqlite3_stmt *m, *t = NULL;
        int64_t media, emptied = bd_drive_says_emptied(k->says, i);
        int sealed;
        sqlite3 *db = bd_drive_says_db(k->says, i, &media, &sealed);
        if (sqlite3_prepare_v2(k->cat->db, LIST, -1, &m, NULL) != SQLITE_OK || sqlite3_prepare_v2(db, LIST, -1, &t, NULL) != SQLITE_OK) {
            sqlite3_finalize(m);
            return -1;
        }
        sqlite3_bind_int64(m, 1, k->media);
        sqlite3_bind_int64(t, 1, media);
        int more = sqlite3_step(t) == SQLITE_ROW;
        while (!bad && bd_row(k->cat, m)) {
            if (!sqlite3_column_int(m, 7)) continue;
            const char *rel = (const char *)sqlite3_column_text(m, 0), *hash = (const char *)sqlite3_column_text(m, 3);
            int c = -1;
            while (more && (c = strcmp((const char *)sqlite3_column_text(t, 0), rel)) < 0) more = sqlite3_step(t) == SQLITE_ROW;
            int is = more && c == 0, theirs = is && sqlite3_column_int(t, 7);
            int64_t size = sqlite3_column_int64(m, 1), written = sqlite3_column_int64(m, 4);
            if (theirs && strcmp((const char *)sqlite3_column_text(t, 3), hash) == 0) continue;
            if (!is && emptied <= written) continue;
            char *path = bd_sprintf("%s%s", k->dir, rel);
            bd_stat_t st;
            int rc = path ? bd_stat_ex(path, &st) : -1;
            if (rc >= 0 && (rc == 1 || (st.is_file && (st.size != size || (theirs && sqlite3_column_int64(t, 1) == size))))) {
                bd_says_what w = bd_drive_says_why(k->says, 0, path, rel, hash, written, sqlite3_column_int64(m, 5), sqlite3_column_int(m, 6) || k->encrypted, rc ? NULL : &st, &k->reads);
                if (w == BD_SAYS_OTHER || w == BD_SAYS_GONE) bad = bd_copy_marks_add(marks, sqlite3_column_int64(m, 2), k->media_id, BD_COPY_NOT_ITS_PLACE, 0) != 0;
            }
            free(path);
        }
        sqlite3_finalize(m);
        sqlite3_finalize(t);
    }
    return bad ? -1 : 0;
}

/* A list on the drive, looked at as the open database's is: into l, whose
 * looker_end is not called. 1 when something replaced what it has there. */
static int look_other(const looker *k, int list, looker *l)
{
    *l = *k;
    l->beside = NULL;
    l->n_beside = l->n_read = l->n_seen = l->read_errors = 0;
    l->odd = NULL;
    l->in = NULL;
    l->n_odd = l->cap_odd = l->n_in = l->cap_in = 0;
    l->more_in[0] = l->more_in[1] = l->unseen = 0;
    l->untold = l->may_gone = l->may_other = 0;
    memset(&l->f, 0, sizeof(l->f));
    l->reads = (bd_says_reads){LOOK_READ_MORE, 0, LOOK_READ_BYTES, bd_now_ms() + LOOK_READ_MORE_MS};
    looker_list(l, list);
    look_sample(l);
    look_inside(l, LOOK_READ, LOOK_READ_MS, NULL);
    if (l->f.wrong) look_inside(l, LOOK_READ_MORE, LOOK_READ_MORE_MS, NULL);
    weigh(l);
    if (l->f.gone || l->f.longer || l->f.shorter || l->f.wrong) {
        look_every(l, NULL);
        beside_moved(l);
        weigh(l);
    }
    beside_forget_list(l);
    gone_forget(l);
    return bd_looks_replaced(&l->f);
}

void bd_media_find_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_copies_found *out)
{
    looker k, l;
    memset(out, 0, sizeof(*out));
    if (looker_begin(&k, cat, media_id, root) == 0) {
        look_sample(&k);
        look_inside(&k, LOOK_READ, LOOK_READ_MS, NULL);
        weigh(&k);
        *out = k.f;
        for (int i = 1; i < bd_drive_says_lists(k.says) && !bd_looks_replaced(out); i++) {
            if (look_other(&k, i, &l)) *out = l.f;
            else {
                /* What only the drive's own list has shows that it is that drive too. */
                out->looked += l.f.looked;
                out->there += l.f.there;
                out->read += l.f.read;
                out->wrong += l.f.wrong;
            }
        }
    }
    looker_end(&k);
}

int64_t bd_media_copies_present(bd_catalog *cat, int64_t media_id, const char *root, int64_t *looked)
{
    bd_copies_found f;
    bd_media_find_copies(cat, media_id, root, &f);
    if (looked) *looked = f.looked;
    return bd_none_left(&f) ? 0 : f.there - f.wrong > 0 ? f.there - f.wrong : f.there ? 1 : 0;
}

/* In which folders copies are gone, or (sized) have another size. */
static void say_where(const looker *k, const char *label, int sized, bd_log_fn log, void *log_ctx)
{
    int64_t others = k->more_in[sized];
    int said = 0;
    for (size_t i = 0; i < k->n_in; i++) {
        const gone_in *g = &k->in[i];
        if ((g->what == OTHER_SIZE) != sized) continue;
        if (said++ >= SAY_FOLDERS) others++;
        else if (g->what == GONE_FOLDER)
            bd_logf(log, log_ctx, g->n == 1 ? "gone from \"%s\": the folder \"%s\" (%lld copy)" : "gone from \"%s\": the folder \"%s\" (%lld copies)", label, g->folder, (long long)g->n);
        else if (g->what == GONE_FILES)
            bd_logf(log, log_ctx, g->n == 1 ? "gone from \"%s\": files in the folder \"%s\" (%lld copy)" : "gone from \"%s\": files in the folder \"%s\" (%lld copies)", label,
                    g->folder, (long long)g->n);
        else
            bd_logf(log, log_ctx, g->n == 1 ? "of another size on \"%s\": files in the folder \"%s\" (%lld copy)" : "of another size on \"%s\": files in the folder \"%s\" (%lld copies)",
                    label, g->folder, (long long)g->n);
    }
    if (others) bd_logf(log, log_ctx, others == 1 ? "and in %lld more folder there" : "and in %lld more folders there", (long long)others);
}

/* Of the copies just marked, those that no backup copies again, as the PC has
 * no such contents any more: an only copy is named, others are counted. */
static void say_no_more(looker *k, const int64_t *ids, size_t n, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    int64_t lost = 0, held = 0;
    if (!n || sqlite3_prepare_v2(k->cat->db,
                                 "SELECT s.name, n.rel_path, n.deleted<>0, v.version_no, EXISTS(SELECT 1 FROM versions v2 JOIN copies c2 ON c2.version_id=v2.id"
                                 "  JOIN media m2 ON m2.id=c2.media_id WHERE v2.hash=v.hash AND c2.state='ok' AND m2.retired_ms IS NULL"
                                 "  AND NOT drive_wiped(m2.standing) AND NOT drive_hit(m2.standing)), c.path_on_media"
                                 " FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id JOIN sources s ON s.id=n.source_id"
                                 " WHERE c.id=? AND c.state<>'ok' AND (n.deleted<>0 OR n.current_version_id IS NOT v.id)",
                                 -1, &q, NULL) != SQLITE_OK)
        return;
    for (size_t i = 0; i < n; i++) {
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, ids[i]);
        if (!bd_row(k->cat, q)) continue;
        if (sqlite3_column_int(q, 4)) {
            held++;
            continue;
        }
        in_renamed r = {(const char *)sqlite3_column_text(q, 5), 0};
        renamed_lines(k->cat, k->media_id, in_renamed_cb, &r);
        if (r.in) continue; /* said with its folder */
        if (++lost > SAY_FILES) continue;
        const char *root = (const char *)sqlite3_column_text(q, 0), *rel = (const char *)sqlite3_column_text(q, 1);
        if (sqlite3_column_int(q, 2))
            bd_logf(log, log_ctx, "the only copy known of \"%s/%s\" was among them, and it is not on this PC any more: no backup can copy it again", root, rel);
        else
            bd_logf(log, log_ctx, "the only copy known of an older version of \"%s/%s\" (version %lld) was among them: no backup can copy that one again", root, rel,
                    (long long)sqlite3_column_int64(q, 3));
    }
    sqlite3_finalize(q);
    if (lost > SAY_FILES)
        bd_logf(log, log_ctx, lost == SAY_FILES + 1 ? "and the only copy of %lld more like those" : "and the only copies of %lld more like those", (long long)(lost - SAY_FILES));
    if (held == 1) bd_logf(log, log_ctx, "1 of them is an older version, or of a file not on this PC any more: no backup copies it to this drive again, but there is another copy of it");
    else if (held)
        bd_logf(log, log_ctx, "%lld of them are older versions, or of files not on this PC any more: no backup copies them to this drive again, but there are other copies of them",
                (long long)held);
}

/* backup: one to the drive begins now. */
static void say_look(const looker *k, const char *label, int hit, int news, int backup, bd_log_fn log, void *log_ctx)
{
    long long gone = k->f.gone, sized = k->f.longer + k->f.shorter, wrong = k->f.wrong, unreadable = k->f.unreadable;
    if (hit) {
        bd_logf(log, log_ctx,
                "\"%s\" looks hit by ransomware: at least %lld of its %lld copies are gone, cut short, encrypted or replaced by other files. A disk that is failing can look like that too",
                label, gone + sized + wrong, (long long)k->f.looked);
        return;
    }
    if (k->f.untold && (bd_drive_says_unread(k->says) & BD_SAYS_NOT_NOW))
        bd_logf(log, log_ctx, "what is on \"%s\" could not be held against the copy of the database there, which could not be unpacked: is there room for temporary files on "
                              "this PC?", label);
    else if (k->f.untold && (bd_drive_says_unread(k->says) & BD_SAYS_LOCKED))
        bd_logf(log, log_ctx, "copies on \"%s\" are not as this database knows them: they may be newer or damaged, which the copy of the database on the drive tells once "
                              "its passphrase is given. Until then they do not count, and nothing there is moved or written over", label);
    else if (k->f.untold)
        bd_logf(log, log_ctx, "copies on \"%s\" are not as this database knows them: they may be newer or damaged, which cannot be told, as the copy of the database "
                              "on the drive cannot be read. They do not count, and nothing there is moved or written over", label);
    if (gone == 1 && backup)
        bd_logf(log, log_ctx, "1 copy on \"%s\" is gone: it no longer counts; this backup copies that file again if you still have it", label);
    else if (gone && backup)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" are gone: they no longer count; this backup copies the files you still have again", gone, label);
    else if (gone == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" is gone: it no longer counts; the next backup to it copies that file again if you still "
                              "have it", label);
    else if (gone)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" are gone: they no longer count; the next backup to it copies the files you still "
                              "have again", gone, label);
    if (gone) say_where(k, label, 0, log, log_ctx);
    if (sized == 1 && backup)
        bd_logf(log, log_ctx, "1 copy on \"%s\" has another size than it was written with: it no longer counts; this backup copies that file again if you still have it",
                label);
    else if (sized && backup)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" have another size than they were written with: they no longer count; this backup copies the files you still have "
                              "again", sized, label);
    else if (sized == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" has another size than it was written with: it no longer counts; the next backup to it "
                              "copies that file again if you still have it", label);
    else if (sized)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" have another size than they were written with: they no longer count; the next "
                              "backup to it copies the files you still have again", sized, label);
    if (sized) say_where(k, label, 1, log, log_ctx);
    if (wrong == 1)
        bd_logf(log, log_ctx, "1 copy just read on \"%s\" is damaged: it no longer counts. Others on it may be too: check every copy on it",
                label);
    else if (wrong)
        bd_logf(log, log_ctx, "%lld copies just read on \"%s\" are damaged: they no longer count. Others on it may be too: check every "
                              "copy on it", wrong, label);
    if (unreadable == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" could not be read just now: it does not count. Others on it may be so too: check every copy on it",
                label);
    else if (unreadable)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" could not be read just now: they do not count. Others on it may be so too: check every copy "
                              "on it", unreadable, label);
    if (news) bd_say_read_errors(k->cat, k->media_id, log, log_ctx);
}

/* Not damage, and no copy to write again. */
static void say_replaced(const char *label, int64_t n, bd_log_fn log, void *log_ctx)
{
    if (n == 1)
        bd_logf(log, log_ctx, "1 copy that this database lists on \"%s\" is not there any more: the drive was used with another copy of this database since. "
                              "That is no damage", label);
    else
        bd_logf(log, log_ctx, "%lld copies that this database lists on \"%s\" are not there any more: the drive was used with another copy of this database since. "
                              "That is no damage", (long long)n, label);
}

/* When every copy on the drive was last looked for by name and size, and how
 * long its folders took to list, ms (setting "looked:<drive>"). */
static int64_t looked_through(bd_catalog *cat, int64_t media_id, int64_t *took_ms)
{
    char key[48], v[64];
    long long when = 0, took = 0;
    snprintf(key, sizeof(key), "looked:%lld", (long long)media_id);
    if (!bd_setting_get(cat, key, v, sizeof(v)) || sscanf(v, "%lld %lld", &when, &took) < 1) return 0;
    if (took_ms) *took_ms = took;
    return when;
}

int64_t bd_looked_through(bd_catalog *cat, int64_t media_id)
{
    return looked_through(cat, media_id, NULL);
}

static void looked_through_set(bd_catalog *cat, int64_t media_id, int64_t when_ms, int64_t took_ms)
{
    char key[48], v[64];
    int64_t was = 0, before = cat->changes;
    looked_through(cat, media_id, &was);
    snprintf(key, sizeof(key), "looked:%lld", (long long)media_id);
    snprintf(v, sizeof(v), "%lld %lld", (long long)when_ms, (long long)(took_ms < 0 ? was : took_ms));
    bd_setting_set(cat, key, v);
    bd_catalog_noted(cat, before); /* a reading: nothing that needs a save of its own */
}

int bd_looked_since_plugged(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int looked = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT looked FROM temp.connected WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) looked = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return looked;
}

/* All of them were looked for, from when_ms on. */
static void looked_now(bd_catalog *cat, int64_t media_id, int64_t when_ms, int64_t took_ms)
{
    sqlite3_stmt *u;
    looked_through_set(cat, media_id, when_ms, took_ms);
    if (sqlite3_prepare_v2(cat->db, "UPDATE temp.connected SET looked=1 WHERE media_id=?", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

void bd_looked_by_check(bd_catalog *cat, int64_t media_id, int64_t when_ms)
{
    looked_now(cat, media_id, when_ms, -1);
}

static int64_t copies_listed(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM copies WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* PLUGGED: just plugged in. BACKUP: one to it begins. UNNAMED: the disk has no
 * ID file that reads, and is known to be the drive's by its own numbers
 * (bd_media_note_unnamed). */
typedef enum { LOOK_PLUGGED, LOOK_BACKUP, LOOK_UNNAMED, LOOK_ONCE_MORE } look_when;

/* 1 when what counts changed. kept: what is recorded of another disk of the
 * drive was put apart by the look before this one. */
static int look_at(bd_catalog *cat, int64_t media_id, const char *root, look_when when, int kept, bd_log_fn log, void *log_ctx)
{
    int64_t swaps = cat->other_swaps;
    if (bd_drive_stands(cat, media_id, BD_STAND_HIT)) return 0;
    looker k;
    if (looker_begin(&k, cat, media_id, root) != 0) {
        looker_end(&k);
        return 0;
    }
    char *label = bd_media_label_of(cat, media_id), *dir = bd_sprintf("%.*s", (int)strlen(k.dir) - 1, k.dir);
    int unnamed = when == LOOK_UNNAMED;
    /* A suspect drive's copies do not count until a check of every copy; what is
     * not on it is found all the same. */
    int doubt = bd_media_suspect(cat, media_id, NULL, NULL), changed = 0, other_hit = 0, whole = 0, renamed = 0;
    bd_copies_found other;
    bd_drive_list files;
    memset(&files, 0, sizeof(files));
    bd_copy_marks marks = {NULL, 0, 0, unnamed ? root : NULL, 0};
    marks.told = 1;
    k.heed = when == LOOK_BACKUP || !bd_cancelled(cat); /* else that was asked of a job before */
    if (k.heed && bd_cancelled(cat)) goto done;
    if (!doubt && bd_drive_says_lists(k.says) > 1) {
        bd_copy_marks old = marks;
        int save = look_apart(&k, &old) == 0 && old.n && bd_exec(cat, "SAVEPOINT look") == 0;
        size_t n = old.n;
        if (save && bd_copy_marks_apply(cat, &old) == 0) {
            changed = 1;
            say_replaced(label ? label : "?", (int64_t)n, log, log_ctx);
        }
        if (save) bd_exec(cat, "RELEASE look");
        bd_copy_marks_free(&old);
    }
    int due = !unnamed && bd_look_due(cat, media_id);
    int64_t took = 0, last = looked_through(cat, media_id, &took), began = bd_now_ms();
    int quick = when == LOOK_PLUGGED && !due; /* for no longer than nobody notices */
    int64_t most = bd_test_look_ms > 0 ? bd_test_look_ms : LOOK_LIST_MS;
    if (dir && !unnamed && !(quick && (cat->look_at_backup || took > most))) {
        bd_drive_list_make(cat, dir, quick ? most : 0, quick ? 0 : copies_listed(cat, media_id), k.heed, &files);
        /* It is that slow: not again before a backup listed all of it. */
        if (quick && !files.done && !files.stopped) looked_through_set(cat, media_id, last, most + 1);
        if (files.stopped || (files.n_closed && !bd_media_present(cat, media_id))) goto done;
    }
    if (files.done) {
        k.files = &files;
        whole = look_every(&k, &marks) == 0;
        beside_moved(&k);
    } else look_sample(&k);
    look_inside(&k, LOOK_READ, LOOK_READ_MS, &marks);
    if (k.f.wrong) look_inside(&k, LOOK_READ_MORE, LOOK_READ_MORE_MS, &marks);
    weigh(&k);
    if (k.heed && bd_cancelled(cat)) goto done;
    /* A drive that went meanwhile has nothing on it: that says nothing. */
    if (!unnamed && !bd_media_present(cat, media_id)) goto done;
    int hit = bd_looks_replaced(&k.f);
    for (int i = 1; i < bd_drive_says_lists(k.says) && !hit; i++) {
        looker l;
        if ((hit = other_hit = look_other(&k, i, &l)) != 0) other = l.f;
    }
    if (!hit && when == LOOK_PLUGGED && !doubt) {
        bd_note_older_disk(cat, media_id, root, log, log_ctx);
        doubt = bd_media_suspect(cat, media_id, NULL, NULL);
    }
    /* It is another disk that is known: what was looked for is that of the one before. */
    if (cat->other_swaps != swaps) goto done;
    int off = hit || k.f.gone || k.f.longer || k.f.shorter || k.f.wrong || k.f.unreadable || k.f.replaced || k.f.untold || due;
    if (!off) {
        if (!doubt && whole && !k.unseen) looked_now(cat, media_id, began, files.took_ms);
        if (!doubt && !unnamed) look_database(&k, label ? label : "?", log, log_ctx);
        goto say_unseen;
    }
    if (!k.files) {
        /* One is not right: every one. */
        if (dir) bd_drive_list_make(cat, dir, 0, copies_listed(cat, media_id), k.heed, &files);
        if (files.stopped) goto done;
        if (files.done) k.files = &files;
        whole = look_every(&k, &marks) == 0;
        beside_moved(&k);
        weigh(&k);
        if (k.heed && bd_cancelled(cat)) goto done;
        hit |= bd_looks_replaced(&k.f);
    }
    /* In doubt which disk it is, and its serial number does not tell: what it had
     * may be on the other one (otherdisk.c). */
    bd_disk_ident on;
    int sure = bd_disk_last(cat, media_id, &on) && bd_serial_tells(on.serial) && !bd_other_disk_known(cat, media_id, &on);
    if (doubt && !kept && !sure && bd_other_disk_keep(cat, media_id, root, NULL, 1) != 0) bd_copy_marks_free(&marks);
    if (cat->other_swaps != swaps) goto done;
    size_t n_ids = 0;
    int64_t *ids = marks.n ? malloc(marks.n * sizeof(*ids)) : NULL;
    for (size_t i = 0; ids && i < marks.n; i++)
        if (marks.v[i].found == BD_COPY_MISSING || marks.v[i].found == BD_COPY_BAD) ids[n_ids++] = marks.v[i].copy_id;
    int save = bd_exec(cat, "SAVEPOINT look") == 0;
    /* Nothing is marked when the drive itself went meanwhile. */
    int any = marks.n > 0;
    int erred = bd_drive_stands(cat, media_id, BD_STAND_READ_ERRORS); /* said before */
    int64_t dropped = bd_copy_marks_apply(cat, &marks);
    if (dropped == 0 && any && doubt && !unnamed && !hit) bd_other_disks_look_drive(cat, media_id, root);
    if (dropped == 0 && whole && !unnamed) bd_look_due_set(cat, media_id, 0);
    if (dropped == 0 && whole && !unnamed && !doubt && !hit && files.done && !k.unseen) looked_now(cat, media_id, began, files.took_ms);
    if (dropped == 0 && hit && (unnamed || bd_media_present(cat, media_id))) bd_drive_stand(cat, media_id, BD_STAND_HIT, 0);
    else hit = 0;
    if (save) bd_exec(cat, "RELEASE look");
    if (dropped == 0) {
        changed |= any || hit;
        if (hit && other_hit && !bd_looks_replaced(&k.f)) k.f = other; /* what says so */
        if (!hit) look_renamed(&k);
        say_look(&k, label ? label : "?", hit, k.read_errors && !erred, when == LOOK_BACKUP || cat->look_at_backup, log, log_ctx);
        renamed = !hit && k.f.gone;
        if (!hit) say_no_more(&k, ids, n_ids, log, log_ctx);
        if (!hit && !unnamed) look_database(&k, label ? label : "?", log, log_ctx);
    }
    free(ids);
say_unseen:
    if (k.unseen && files.closed)
        bd_logf(log, log_ctx, k.unseen == 1 ? "%lld copy on \"%s\" could not be looked for: the folder \"%s\" there cannot be listed"
                                            : "%lld copies on \"%s\" could not be looked for: the folder \"%s\" there cannot be listed",
                (long long)k.unseen, label ? label : "?", files.closed);
    if (k.files && whole && !unnamed && !hit) k.listed += listed_beside(&k);
    if (k.files && whole && !unnamed && !hit) bd_strays_seen(cat, media_id, (int64_t)files.n - files.in_top - k.listed);
    /* (Where the drive is gone through next, they are found and count.) */
    if (renamed && (cat->strays_of != media_id || cat->reading || (k.encrypted && !cat->have_key))) {
        say_renamed_ctx sr = {label ? label : "?", log, log_ctx};
        renamed_lines(cat, media_id, say_renamed_cb, &sr);
    }
done:
    bd_copy_marks_free(&marks);
    bd_drive_list_free(&files);
    free(label);
    free(dir);
    looker_end(&k);
    if (cat->other_swaps != swaps && !kept) return look_at(cat, media_id, root, when, 1, log, log_ctx) | 1;
    return changed;
}

static int look(bd_catalog *cat, int64_t media_id, const char *root, look_when when, bd_log_fn log, void *log_ctx)
{
    return look_at(cat, media_id, root, when, 0, log, log_ctx);
}

void bd_media_look_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    look(cat, media_id, root, LOOK_ONCE_MORE, log, log_ctx);
}

void bd_media_look_backup(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    look(cat, media_id, root, LOOK_BACKUP, log, log_ctx);
}

void bd_media_look_connected(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    look(cat, media_id, root, LOOK_PLUGGED, log, log_ctx);
}

void bd_catalog_backup_follows(bd_catalog *cat, int on)
{
    if (cat) cat->look_at_backup = on;
}

int bd_media_hit(bd_catalog *cat, int64_t media_id)
{
    return cat && cat->db && bd_drive_stands(cat, media_id, BD_STAND_HIT);
}

/* ---- Is this PC clean? ---------------------------------------------------- */

/* settings "ransom": the drive found hit last (0: a backup root); "clean"
 * once the person said so, "clean before" when many files changed at once
 * since then. */
static int said_clean(const char *v) { return strncmp(v, "clean", 5) == 0; }

void bd_ransom_raise(bd_catalog *cat, int64_t media_id)
{
    char v[32];
    if (!media_id && bd_setting_get(cat, "ransom", v, sizeof(v)) && !said_clean(v)) return; /* raised already */
    snprintf(v, sizeof(v), "%lld", (long long)media_id);
    bd_setting_set(cat, "ransom", v);
}

void bd_ransom_new_change(bd_catalog *cat)
{
    char v[32];
    if (bd_setting_get(cat, "ransom", v, sizeof(v)) && strcmp(v, "clean") == 0) bd_setting_set(cat, "ransom", "clean before");
}

bd_status bd_ransom_get(bd_catalog *cat, bd_ransom_info *out)
{
    memset(out, 0, sizeof(*out));
    if (!cat || !cat->db) return BD_ERR_INVALID;
    int64_t reads = cat->reads_failed;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, drive_hit(standing) FROM media WHERE retired_ms IS NULL", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "look for drives hit by ransomware");
    char v[32] = "";
    int64_t last = bd_setting_get(cat, "ransom", v, sizeof(v)) && !said_clean(v) ? strtoll(v, NULL, 10) : 0;
    while (bd_row(cat, q)) {
        out->drives += sqlite3_column_int(q, 1) != 0;
        if (last && sqlite3_column_int64(q, 0) == last) out->media_id = last;
    }
    sqlite3_finalize(q);
    out->roots = bd_roots_replaced(cat);
    out->clean = strcmp(v, "clean") == 0;
    out->unsaid = !said_clean(v) && (out->drives || out->roots > 0 || out->media_id);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_ransom_clean(bd_catalog *cat)
{
    return bd_setting_set(cat, "ransom", "clean") == 0 ? BD_OK : bd_fail_db(cat, "remember that this PC is clean");
}

/* ---- A disk with BRODALF's folder and no ID file -------------------------- */

typedef struct { int64_t id; int here, is, some, score; bd_copies_found f; } unnamed_try;

int bd_media_unnamed(bd_catalog *cat, const char *root, bd_unnamed_drive *out)
{
    memset(out, 0, sizeof(*out));
    if (!cat || !cat->db || !root || bd_root_locked(root)) return 0;
    char *dir = bd_media_catalog_dir(cat, root);
    bd_stat_t st;
    int folder = dir && bd_stat(dir, &st) == 0 && st.is_dir && !st.is_link;
    free(dir);
    if (!folder || bd_media_at(cat, root, NULL) == 1) return 0;
    unnamed_try *v = NULL;
    int n = 0, cap = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root FROM media m WHERE m.secondary=0 AND m.retired_ms IS NULL"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) ORDER BY COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return 1;
    while (bd_row(cat, q)) {
        if (n == cap) {
            unnamed_try *more = realloc(v, (size_t)(cap = cap ? cap * 2 : 8) * sizeof(*v));
            if (!more) break;
            v = more;
        }
        const char *last = (const char *)sqlite3_column_text(q, 1);
        memset(&v[n], 0, sizeof(v[n]));
        v[n].id = sqlite3_column_int64(q, 0);
        v[n++].here = last && *last && bd_same_root(last, root);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        unnamed_try *t = &v[i];
        t->is = bd_wiped_disk_is(cat, t->id, root);
        if (!t->is) continue;
        bd_media_find_copies(cat, t->id, root, &t->f);
        t->some = t->f.looked > 0 && !bd_none_left(&t->f);
        /* The disk's own numbers, then the copies on it, then its place. */
        t->score = t->is == 2 ? 8 : 0;
        t->score += t->some ? 4 : 0;
        t->score += t->here ? 2 : 0;
    }
    while (!out->media_id) {
        int best = -1, tied = 0;
        for (int i = 0; i < n; i++) {
            if (v[i].score <= 0) continue;
            if (best < 0 || v[i].score > v[best].score) {
                best = i;
                tied = 0;
            } else if (v[i].score == v[best].score && !v[best].here) /* of two last seen here, the one seen later */
                tied = 1;
        }
        if (best < 0) break;
        /* Its ID file reads at another place: it is there. */
        char *at = bd_media_find_any(cat, v[best].id, root);
        int away = !at;
        free(at);
        if (!away) {
            v[best].score = 0;
            continue;
        }
        if (tied) { /* the copies on it fit more than one */
            out->several = 1;
            break;
        }
        out->media_id = v[best].id;
        out->known = v[best].is == 2;
        if (!out->known) {
            /* A disk that says too little: this database's folder is on it,
             * so it is one of these drives, and no other one's copies are. */
            out->known = 1;
            for (int i = 0; i < n; i++) out->known &= i == best || !v[i].some;
        }
        out->found = v[best].f;
        out->none_left = bd_none_left(&v[best].f);
        /* Found so before: what is left on it may be right, all of it looked
         * at then was not. */
        out->hit = bd_looks_replaced(&v[best].f) || bd_media_hit(cat, v[best].id);
    }
    free(v);
    return 1;
}

static int note_unnamed(bd_catalog *cat, const char *root)
{
    bd_unnamed_drive u;
    if (!bd_media_unnamed(cat, root, &u) || !u.media_id) return 0;
    int changed = 0;
    if (u.known) {
        /* Where it is now, so that what is said of it names this place. */
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "UPDATE media SET last_root=?2 WHERE id=?1 AND last_root IS NOT ?2", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, u.media_id);
            sqlite3_bind_text(q, 2, root, -1, SQLITE_STATIC);
            sqlite3_step(q);
            changed = sqlite3_changes(cat->db) > 0;
            sqlite3_finalize(q);
        }
    }
    if (u.known && u.none_left)
        changed |= bd_drive_stand(cat, u.media_id, BD_STAND_WIPED | (u.hit ? BD_STAND_HIT : 0), 0);
    else if (u.known && u.found.looked) {
        changed |= bd_drive_stand(cat, u.media_id, 0, BD_STAND_WIPED);
        changed |= look(cat, u.media_id, root, LOOK_UNNAMED, NULL, NULL);
    }
    bd_drive_stand(cat, u.media_id, 0, BD_STAND_MAYBE_WIPED);
    return changed;
}

int bd_media_note_unnamed(bd_catalog *cat, const char *root)
{
    if (!cat || !cat->db) return 0;
    bd_looked_begin(cat);
    int changed = note_unnamed(cat, root);
    bd_looked_end(cat);
    return changed;
}
