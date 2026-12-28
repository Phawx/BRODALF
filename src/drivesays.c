/* What the copies of the database on a drive say is on it.
 *
 * A drive may carry a copy of the database that knows more of it than the
 * open one: it was erased and filled again, and the open database was then
 * recovered from another drive; or two PCs use it. What the open one has in
 * its list for the drive is then out of date there, and other contents at a
 * place, or none, are no damage. So before anything on a drive is called
 * missing, damaged or replaced, it is held against every list there is of it
 * (drivelook.c, and media.c for a check):
 *
 *  - each copy of the database on it whose save the open one does not hold
 *    (lineage.c) is unpacked and asked: which contents are at a place, when
 *    was the drive emptied, which versions of a file there are;
 *  - what a backup that was cut off had read again (reread.c);
 *  - the open one: also of a file other than the one its list has there.
 *
 * One that cannot be opened, as it is damaged or wants its passphrase, says
 * only that there is more to know: what is not as the open database has it
 * cannot be told then. */
#include "drivesays.h"

#include "dbheader.h"
#include "store.h"

#include <stdlib.h>
#include <string.h>

enum { AT, VERSION_SIZED, VERSION_IS, FILE_IS, N_ASK };

static const char *const ASK[N_ASK] = {
    /* AT: what the list has at a place */
    "SELECT v.hash, c.stored_size, c.stored_mtime_ns, c.state='ok', MAX(c.written_ms, COALESCE(c.last_full_check_ms,0)), c.written_ms, c.version_id"
    " FROM copies c JOIN versions v ON v.id=c.version_id WHERE c.media_id=?1 AND c.path_on_media=?2",
    /* VERSION_SIZED: another version of the file whose copy is there, of a size */
    "SELECT EXISTS(SELECT 1 FROM versions o JOIN versions v ON v.node_id=o.node_id WHERE o.id=?1 AND v.size=?2)",
    /* VERSION_IS: a version of that file with these contents */
    "SELECT EXISTS(SELECT 1 FROM versions o JOIN versions v ON v.node_id=o.node_id WHERE o.id=?1 AND v.hash=?2)",
    /* FILE_IS: whether a file has a version with these contents at all; read whole once (hashes) */
    "SELECT hash FROM versions WHERE size>0",
};

typedef struct {
    sqlite3 *db;
    int64_t media, emptied_ms;
    int encrypted;
    bd_look look;
    sqlite3_stmt *q[N_ASK];
    uint64_t *hashes; /* the start of each version's checksum, in order; NULL not read yet */
    size_t n_hashes;
} side;

struct bd_drive_says {
    bd_catalog *cat;
    int64_t media_id;
    side s[1 + BD_COPY_HEADS]; /* 0: the open database */
    int n, unread;
    bd_rereads again;
};

static sqlite3_stmt *ask(side *s, int which)
{
    if (s->q[which]) sqlite3_reset(s->q[which]);
    else if (sqlite3_prepare_v2(s->db, ASK[which], -1, &s->q[which], NULL) != SQLITE_OK) return NULL;
    return s->q[which];
}

static int side_begin(side *s, sqlite3 *db, const char *uuid)
{
    sqlite3_stmt *q;
    s->db = db;
    if (sqlite3_prepare_v2(db, "SELECT m.id, m.encrypted, COALESCE((SELECT MAX(j.finished_ms) FROM jobs j WHERE j.media_id=m.id AND j.kind='wiped'),0)"
                               " FROM media m WHERE m.uuid=?1 COLLATE NOCASE", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(q, 1, uuid, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        s->media = sqlite3_column_int64(q, 0);
        s->encrypted = sqlite3_column_int(q, 1) != 0;
        s->emptied_ms = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    return s->media ? 0 : -1;
}

static void side_end(side *s)
{
    for (int i = 0; i < N_ASK; i++) sqlite3_finalize(s->q[i]);
    free(s->hashes);
    bd_look_close(&s->look);
    memset(s, 0, sizeof(*s));
}

bd_drive_says *bd_drive_says_open(bd_catalog *cat, int64_t media_id, const char *dir)
{
    bd_drive_says *d = calloc(1, sizeof(*d));
    char uuid[64] = "";
    sqlite3_stmt *q;
    if (!d) return NULL;
    d->cat = cat;
    d->media_id = media_id;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) snprintf(uuid, sizeof(uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    if (!uuid[0] || side_begin(&d->s[0], cat->db, uuid) != 0) {
        free(d);
        return NULL;
    }
    /* Another disk of a drive has that one's ID on it: so the lists there know it. */
    if (strlen(uuid) > 36) uuid[36] = '\0';
    d->n = 1;
    bd_copy_head heads[BD_COPY_HEADS];
    int n = bd_drive_copies_not_held(cat, dir, heads, &d->unread);
    if (n) {
        uint8_t key[32];
        if (cat->have_key) memcpy(key, cat->key, sizeof(key));
        int have = cat->have_key || (cat->pf && bd_pf_key(cat->pf, key));
        for (int i = 0; i < n; i++) {
            side *s = &d->s[d->n];
            bd_pf_report rep;
            int rc = bd_look_open(heads[i].path, have ? key : NULL, 0, &s->look, &rep);
            /* (One of a drive that it never had says nothing of this one.) */
            if (rc == BD_PF_OK && side_begin(s, bd_pf_db(s->look.pf), uuid) == 0) d->n++;
            else {
                if (rc == BD_PF_NEEDS_KEY || rc == BD_PF_WRONG_KEY) d->unread |= BD_SAYS_LOCKED;
                else if (rc == BD_PF_DAMAGED || (rc == BD_PF_IO && strncmp(rep.text, "the copy", 8) == 0)) d->unread |= BD_SAYS_DAMAGED; /* as bd_take_in tells */
                else if (rc != BD_PF_OK) d->unread |= BD_SAYS_NOT_NOW;
                side_end(s);
            }
        }
        bd_wipe(key, sizeof(key));
        bd_copy_heads_free(heads, n);
        bd_rereads_read(dir, cat->have_key ? cat->key : NULL, &d->again);
    }
    return d;
}

void bd_drive_says_close(bd_drive_says *d)
{
    if (!d) return;
    for (int i = 0; i < d->n; i++) side_end(&d->s[i]);
    bd_rereads_free(&d->again);
    free(d);
}

int bd_drive_says_lists(const bd_drive_says *d) { return d ? d->n : 0; }
int bd_drive_says_unread(const bd_drive_says *d) { return d ? d->unread : 0; }

sqlite3 *bd_drive_says_db(const bd_drive_says *d, int list, int64_t *media_id, int *encrypted)
{
    *media_id = d->s[list].media;
    *encrypted = d->s[list].encrypted;
    return d->s[list].db;
}

int64_t bd_drive_says_emptied(const bd_drive_says *d, int list) { return d->s[list].emptied_ms; }

/* ---- one place ----------------------------------------------------------- */

typedef struct { char hash[BD_HASH_HEX_LEN + 1]; int64_t size, mtime_ns, news, written_ms, version; int is, ok; } listed;

static listed at_place(side *s, const char *rel)
{
    listed r;
    memset(&r, 0, sizeof(r));
    sqlite3_stmt *q = ask(s, AT);
    if (!q) return r;
    sqlite3_bind_int64(q, 1, s->media);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        r.is = 1;
        snprintf(r.hash, sizeof(r.hash), "%s", (const char *)sqlite3_column_text(q, 0));
        r.size = sqlite3_column_int64(q, 1);
        r.mtime_ns = sqlite3_column_int64(q, 2);
        r.ok = sqlite3_column_int(q, 3);
        r.news = sqlite3_column_int64(q, 4);
        r.written_ms = sqlite3_column_int64(q, 5);
        r.version = sqlite3_column_int64(q, 6);
    }
    sqlite3_reset(q);
    return r;
}

int bd_drive_says_listed(bd_drive_says *d, const char *rel)
{
    for (int i = 1; d && i < d->n; i++)
        if (at_place(&d->s[i], rel).is) return 1;
    return 0;
}

static int by_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static uint64_t hash_start(const char *hex)
{
    char s[17];
    snprintf(s, sizeof(s), "%.16s", hex);
    return strtoull(s, NULL, 16);
}

/* Is any version of any file that? (Nothing at all is in too many.) */
static int version_with(side *s, const char *hash)
{
    if (!s->hashes) {
        size_t cap = 1024, n = 0;
        uint64_t *v = malloc(cap * sizeof(*v));
        sqlite3_stmt *q = ask(s, FILE_IS);
        while (v && q && sqlite3_step(q) == SQLITE_ROW) {
            if (n == cap) {
                uint64_t *more = realloc(v, 2 * cap * sizeof(*v));
                if (!more) break;
                v = more;
                cap *= 2;
            }
            v[n++] = hash_start((const char *)sqlite3_column_text(q, 0));
        }
        if (q) sqlite3_reset(q);
        if (!v) return 0;
        qsort(v, n, sizeof(*v), by_u64);
        s->hashes = v;
        s->n_hashes = n;
    }
    uint64_t h = hash_start(hash);
    return bsearch(&h, s->hashes, s->n_hashes, sizeof(h), by_u64) != NULL;
}

static int ask_version(side *s, int which, int64_t version, int64_t size, const char *hash)
{
    sqlite3_stmt *q = version ? ask(s, which) : NULL;
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, version);
    if (hash) sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
    else sqlite3_bind_int64(q, 2, size);
    int yes = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0);
    sqlite3_reset(q);
    return yes;
}

bd_says_what bd_drive_says_holds(bd_drive_says *d, const char *rel, const char *hash, int64_t size)
{
    if (!d) return BD_SAYS_NOTHING;
    for (int i = 0; i < d->n; i++) {
        listed r = at_place(&d->s[i], rel);
        if (r.is && ask_version(&d->s[i], VERSION_IS, r.version, 0, hash)) return BD_SAYS_OTHER;
        if (size > 0 && version_with(&d->s[i], hash)) return BD_SAYS_OTHER;
    }
    for (size_t i = 0; size > 0 && i < d->again.n; i++)
        if (strcmp(d->again.v[i].hash, hash) == 0) return BD_SAYS_OTHER;
    return BD_SAYS_NOTHING;
}

/* Does the drive's file system keep b as a? (100 ns, 10 ms, 2 s) */
static int same_date(int64_t a, int64_t b)
{
    int64_t d = a > b ? a - b : b - a;
    return d == 0 || (a % 100 == 0 && d < 100) || (a % 10000000 == 0 && d < 10000000) || (a % 2000000000 == 0 && d < 2000000000);
}

/* A small file in the place of a copy, read to tell what it is. BD_SAYS_MORE:
 * enough were read. */
static bd_says_what read_it(bd_drive_says *d, bd_says_reads *b, const char *path, const char *rel, int64_t size, int sealed)
{
    char hash[BD_HASH_HEX_LEN + 1];
    if (!b || b->left <= 0 || size > BD_SAYS_READ_SIZE || size > b->bytes || bd_now_ms() > b->until_ms) return BD_SAYS_MORE;
    b->left--;
    b->bytes -= size;
    int rc = bd_hash_copy_fresh(path, sealed ? d->cat->key : NULL, hash, NULL);
    if (rc == -1 || rc == -4) return BD_SAYS_MORE;
    return rc == 0 ? bd_drive_says_holds(d, rel, hash, size) : BD_SAYS_NOTHING;
}

/* 1 when the file begins as an encrypted copy does; -1 it cannot be read. */
static int sealed_head(const char *path)
{
    unsigned char b[8];
    FILE *f = bd_test_copy_fails(path) ? NULL : bd_fopen_own(path);
    size_t n = f ? fread(b, 1, sizeof(b), f) : 0;
    int bad = !f || ferror(f);
    if (f) fclose(f);
    return bad ? -1 : n == 8 && memcmp(b, "BRDLFENC", 8) == 0;
}

/* How big the contents of an encrypted copy of this size are; -1 none is. */
static int64_t unsealed_size(int64_t sealed)
{
    int64_t lo = 0, hi = sealed;
    while (lo < hi) {
        int64_t mid = lo + (hi - lo) / 2;
        if ((int64_t)bd_sealed_size((size_t)mid) < sealed) lo = mid + 1;
        else hi = mid;
    }
    return (int64_t)bd_sealed_size((size_t)lo) == sealed ? lo : -1;
}

/* What stands at a place that a list has with the contents hash since
 * written_ms, and that is not there so. st: the file there, NULL none. */
bd_says_what bd_drive_says_why(bd_drive_says *d, int list, const char *path, const char *rel, const char *hash, int64_t written_ms, int64_t news, int sealed,
                               const bd_stat_t *st, bd_says_reads *b)
{
    if (!d || (d->n == 1 && !d->unread)) return BD_SAYS_NOTHING;
    int agrees = 0, sized = 0;
    for (int i = 0; i < d->n; i++) {
        if (i == list) continue;
        side *s = &d->s[i];
        listed r = at_place(s, rel);
        if (r.ok && strcmp(r.hash, hash) == 0) {
            agrees |= r.news >= s->emptied_ms;
            continue;
        }
        if (r.ok) {
            if (!st || st->size != r.size) continue; /* nor is it what that one has there */
            /* The other's contents, as far as this tells: of two of one size
             * by the date, else by who found it last. */
            listed own = at_place(&d->s[list], rel);
            if (own.size != r.size) return BD_SAYS_OTHER;
            int theirs = same_date(st->mtime_ns, r.mtime_ns), ours = same_date(st->mtime_ns, own.mtime_ns);
            if (theirs != ours ? theirs : r.news > news) return BD_SAYS_OTHER;
            return BD_SAYS_NOTHING;
        }
        if (!st && (r.is || s->emptied_ms > written_ms)) return BD_SAYS_GONE;
        if (st && r.is && r.version) {
            /* It was emptied, and a backup that filled it again was cut off:
             * a newer version of that file, which no list has there. */
            int64_t plain = sealed ? unsealed_size(st->size) : st->size;
            sized |= plain >= 0 && ask_version(s, VERSION_SIZED, r.version, plain, NULL);
        }
    }
    if (agrees && !st) return BD_SAYS_NOTHING; /* it was there, says who knows, and is not */
    if (st) {
        if (sealed && !d->cat->have_key) {
            int head = sealed_head(path);
            return head ? BD_SAYS_UNTOLD : BD_SAYS_NOTHING;
        }
        bd_says_what w = d->n > 1 ? read_it(d, b, path, rel, st->size, sealed) : BD_SAYS_NOTHING;
        if (w == BD_SAYS_MORE) w = sized && !agrees && b && !b->strange ? BD_SAYS_OTHER : BD_SAYS_NOTHING;
        else if (w == BD_SAYS_NOTHING && b) b->strange = 1;
        if (w != BD_SAYS_NOTHING) return w;
        /* Only BRODALF with this key writes one that opens. */
        if (d->unread && sealed && sealed_head(path) == 1) return BD_SAYS_UNTOLD;
    }
    return d->unread && !agrees ? BD_SAYS_PERHAPS : BD_SAYS_NOTHING;
}
