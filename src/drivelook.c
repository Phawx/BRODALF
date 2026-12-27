/* What a plugged-in drive really holds of the copies recorded on it.
 *
 * Every time a drive is looked at (plugged in, before a backup, set up
 * again, or found without its ID file) what is there decides what counts,
 * not that its BRODALF folder is there. One look does it for all:
 *   - a sample of the copies by name and size (look_sample),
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
}

static void beside_forget(looker *k)
{
    beside_forget_list(k);
    k->f.strangers = 0;
}

static void looker_end(looker *k)
{
    beside_forget(k);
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
        if (!listed) k->f.strangers++;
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

/* A copy at rel is as copy_is said. hash, written_ms, news: what
 * the list says of it. marks (may be NULL): what is so of copy id from now on. */
static int count_copy(looker *k, int64_t id, const char *rel, int is, const char *hash, int64_t written_ms, int64_t news, int sealed, bd_copy_marks *marks)
{
    if (is < 0) return 0;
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

/* Every copy by name and size. */
static int look_every(looker *k, bd_copy_marks *marks)
{
    sqlite3_stmt *q;
    int stopped = 0;
    int64_t read = k->f.read, wrong = k->f.wrong, zeros = k->f.zeros, unreadable = k->f.unreadable, replaced = 0;
    beside_forget(k);
    memset(&k->f, 0, sizeof(k->f));
    k->f.read = read;
    k->f.wrong = wrong;
    k->f.zeros = zeros;
    k->f.unreadable = unreadable;
    k->f.replaced = replaced;
    char *no_folder = NULL; /* a folder that is not there, with its slash: nothing in it is */
    if (sqlite3_prepare_v2(k->db,
                           /* One found damaged does not count as it is: a backup may
                            * have moved it aside to write it again. */
                           "SELECT " LOOK_COLS " FROM copies c JOIN versions v ON v.id=c.version_id WHERE c.media_id=? AND c.state='ok'"
                           " ORDER BY c.path_on_media",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, k->media);
    while (!stopped && bd_row(k->cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 0);
        int is;
        if (no_folder && strncmp(rel, no_folder, strlen(no_folder)) == 0) {
            is = 1;
        } else {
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
                    free(no_folder);
                    no_folder = bd_sprintf("%.*s/", (int)n, rel);
                    break;
                }
                slash = there == 0 ? strchr(slash + 1, '/') : NULL;
            }
        }
        if (count_copy(k, sqlite3_column_int64(q, 2), rel, is, (const char *)sqlite3_column_text(q, 3), sqlite3_column_int64(q, 4), sqlite3_column_int64(q, 5),
                       sqlite3_column_int(q, 6), marks) != 0)
            stopped = 1;
    }
    if (sqlite3_finalize(q) != SQLITE_OK) stopped = 1; /* not every copy was looked for */
    free(no_folder);
    return stopped ? -1 : 0;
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
        weigh(l);
    }
    beside_forget_list(l);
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

static void say_look(const looker *k, const char *label, int hit, int news, bd_log_fn log, void *log_ctx)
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
    if (gone == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" is gone: it no longer counts; the next backup to it copies that file again if you still "
                              "have it", label);
    else if (gone)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" are gone: they no longer count; the next backup to it copies the files you still "
                              "have again", gone, label);
    if (sized == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" has another size than it was written with: it no longer counts; the next backup to it "
                              "copies that file again if you still have it", label);
    else if (sized)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" have another size than they were written with: they no longer count; the next "
                              "backup to it copies the files you still have again", sized, label);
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

/* connecting: just plugged in. unnamed: the disk has no ID file that reads, and is
 * known to be the drive's by its own numbers (bd_media_note_unnamed). 1 when
 * what counts changed. */
static int look(bd_catalog *cat, int64_t media_id, const char *root, int connecting, int unnamed, bd_log_fn log, void *log_ctx)
{
    if (bd_drive_stands(cat, media_id, BD_STAND_HIT)) return 0;
    looker k;
    if (looker_begin(&k, cat, media_id, root) != 0) {
        looker_end(&k);
        return 0;
    }
    char *label = bd_media_label_of(cat, media_id);
    /* What a suspect drive holds is told by a check of every copy; whether
     * something replaced its files is told all the same. */
    int doubt = bd_media_suspect(cat, media_id, NULL, NULL), changed = 0, other_hit = 0;
    bd_copies_found other;
    bd_copy_marks marks = {NULL, 0, 0, unnamed ? root : NULL, 0};
    marks.told = 1;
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
    look_sample(&k);
    look_inside(&k, LOOK_READ, LOOK_READ_MS, &marks);
    if (k.f.wrong) look_inside(&k, LOOK_READ_MORE, LOOK_READ_MORE_MS, &marks);
    weigh(&k);
    /* A drive that went meanwhile has nothing on it: that says nothing. */
    if (!unnamed && !bd_media_present(cat, media_id)) goto done;
    int hit = bd_looks_replaced(&k.f);
    for (int i = 1; i < bd_drive_says_lists(k.says) && !hit; i++) {
        looker l;
        if ((hit = other_hit = look_other(&k, i, &l)) != 0) other = l.f;
    }
    if (!hit && connecting && !doubt) {
        bd_note_older_disk(cat, media_id, root, log, log_ctx);
        doubt = bd_media_suspect(cat, media_id, NULL, NULL);
    }
    int off = hit || k.f.gone || k.f.longer || k.f.shorter || k.f.wrong || k.f.unreadable || k.f.replaced || k.f.untold || (!unnamed && bd_look_due(cat, media_id));
    if ((!hit && doubt) || !off) {
        if (!doubt && !unnamed) look_database(&k, label ? label : "?", log, log_ctx);
        goto done;
    }
    int whole = look_every(&k, &marks) == 0;
    weigh(&k);
    hit |= bd_looks_replaced(&k.f);
    if (doubt) bd_copy_marks_free(&marks); /* which disk's they are is not known */
    int save = bd_exec(cat, "SAVEPOINT look") == 0;
    /* Nothing is marked when the drive itself went meanwhile. */
    int any = marks.n > 0;
    int erred = bd_drive_stands(cat, media_id, BD_STAND_READ_ERRORS); /* said before */
    int64_t dropped = bd_copy_marks_apply(cat, &marks);
    if (dropped == 0 && whole && !unnamed) bd_look_due_set(cat, media_id, 0);
    if (dropped == 0 && hit && (unnamed || bd_media_present(cat, media_id))) bd_drive_stand(cat, media_id, BD_STAND_HIT, 0);
    else hit = 0;
    if (save) bd_exec(cat, "RELEASE look");
    if (dropped == 0) {
        changed |= any || hit;
        if (hit && other_hit && !bd_looks_replaced(&k.f)) k.f = other; /* what says so */
        say_look(&k, label ? label : "?", hit, k.read_errors && !erred, log, log_ctx);
        if (!hit && !unnamed) look_database(&k, label ? label : "?", log, log_ctx);
    }
done:
    bd_copy_marks_free(&marks);
    free(label);
    looker_end(&k);
    return changed;
}

void bd_media_look_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    look(cat, media_id, root, 0, 0, log, log_ctx);
}

void bd_media_look_connected(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    look(cat, media_id, root, 1, 0, log, log_ctx);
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
        changed |= look(cat, u.media_id, root, 0, 1, NULL, NULL);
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
