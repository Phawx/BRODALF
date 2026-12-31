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
 * folder's name was taken, the file was renamed since), by its checksum. The
 * files written last are read too, whatever those say: a drive that calls data
 * written before it is may have lost it when the power went, and leaves the
 * name, size and date of a file with blocks of zeros in it. They are the last
 * two groups that a backup flushes at a time, so the time that takes is
 * bounded (late_pick). What is told without being read is recorded as a backup
 * records a copy: written, not read back yet.
 *
 * A group of copies gets its names once all of it was flushed. Cut off before
 * that, its files are whole and still named like half a copy. So those are
 * told by their checksum alone, and one that is a version gets the name a
 * backup would have given it, never over a file there. Nothing else on the
 * drive changes. Until then none of them is removed as a leftover
 * (bd_whole_temp).
 *
 * A file edited after the scan was read again by the backup, and only the PC's
 * database knew those contents. The backup noted each on the drive with its
 * checksum (reread.c): a whole file that such a line names becomes a version
 * of the file that was read, and which of its versions is the last one is told
 * in one place (bd_seen_since). Nothing else makes a file on a drive a
 * version. One at a known place that no line names may be a copy that the disk
 * damaged, or that somebody or something changed on the drive; and on an
 * encrypted drive, where the seal says that BRODALF wrote it, one from any
 * backup that this database does not know: a later one, or one of another copy
 * of it. Which of them is the newest is not written on them, and the copy of
 * the database that knows it is there most often. So files that match no
 * version are counted, and each is named with the file whose place it has
 * (bd_unlisted_next, bd_list_unlisted).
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
    uint64_t sum; /* how its checksum begins: many files of one size are told apart by it, without asking the database for each */
    char row; /* its row for a copy on the drive: 0 none, 'o' ok, else the first letter of its state; 'T' taken in this run */
    char now; /* the file's version now */
} ver;

/* A place on the drive a backup would give a version, by its hash. no 0: the
 * usual place, of any version of the file; else that version's own. */
typedef struct { uint64_t h; size_t first; int64_t no; int sealed; } spot;

/* temp: named like half a copy; suspect: a copy that was found missing had
 * this place (2: that is what the database says there is; its copy of the
 * drive is from before the drive was emptied and filled again; 3: a damaged one has it); aside: named like a damaged copy that a backup moved aside;
 * made_ns: when it was made there, 0 not known; late: one of the last (late_pick). */
typedef struct { char *rel; int64_t size, mtime_ns, made_ns; int temp, suspect, aside, late; } stray;

/* no, node: whose it is. entry: the contents of f->e[entry - 1], a version
 * once they are recorded. */
typedef struct { int64_t version, node, no, size, mtime_ns; char *rel; int sealed, read_back, evict, temp, back, moved; size_t entry; } taken;

/* Contents a backup read again (reread.c). node: the file that had the name
 * then. version: its version with these contents, 0 not one yet. seen: the
 * file was seen since (bd_seen_since), so that these are not its last.
 * looks: BD_LOOKS_* */
typedef struct { bd_reread r; int64_t node, version, seen; bd_read_at at; int have, apart, looks; } entry;

typedef struct { char *rel, *file; int64_t size, mtime_ns; } unknown;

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
    uint64_t *odd; /* and those whose copy is damaged, when versions are looked for that no good copy is known of */
    size_t n_odd, cap_odd;
    stray *s;
    size_t n_s, cap_s;
    ver *v;        /* by file, then number */
    size_t n_v, cap_v;
    size_t *by_size;
    uint64_t *places; /* with hidden names: the places in s, hashed, in order */
    size_t n_places;
    spot *spots;
    size_t n_spots, cap_spots;
    taken *t;
    size_t n_t, cap_t;
    entry *e;      /* in the order of the time */
    size_t n_e, cap_e;
    int64_t *e_sizes; /* of the first n_e_sizes / 2, plain and sealed, in order */
    size_t n_e_sizes;
    unknown *u;
    size_t n_u, cap_u;
    uint64_t *given; /* names given in this run */
    size_t n_given, cap_given;
    size_t *by_hash; /* f->e by their contents */
    struct { int64_t backup, job; } *jobs; /* what the backup read again is recorded in this one */
    size_t n_jobs, cap_jobs;
    int fresh;       /* schema is a database that no scan of this PC followed: a recovery, or a copy taken in */
    int light;       /* no doubt about the copies recorded: of those marked missing only the ones of versions no good copy is known of are read */
    int hands_off;   /* another disk of a drive: nothing on it gets another name */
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

static int64_t one_i64(finder *f, const char *fmt, int64_t a, int64_t b);

static void known_read(finder *f)
{
    sqlite3_stmt *q;
    if (ask(f, &q, "SELECT path_on_media, CASE state WHEN 'missing' THEN NOT ?3 OR version_id IN (SELECT version_id FROM main.gone_versions) WHEN 'bad' THEN 3*?2 ELSE 0 END FROM @copies WHERE media_id=?1 UNION ALL SELECT path_on_media, 0 FROM @forgotten_copies WHERE media_id=?1"
                   " UNION ALL SELECT path_on_media, 0 FROM @plain_left WHERE media_id=?1") != 0)
        return;
    sqlite3_bind_int64(q, 1, f->media_id);
    /* A copy that is not as it was written: another file was copied over it,
     * maybe, and may be the only one of a version of its own. */
    sqlite3_bind_int(q, 2, strcmp(f->schema, "main") == 0 && one_i64(f, "SELECT EXISTS(SELECT 1 FROM main.gone_versions)", 0, 0) != 0);
    sqlite3_bind_int(q, 3, f->light);
    while (!f->broken && sqlite3_step(q) == SQLITE_ROW) {
        uint64_t h = path_hash(f, (const char *)sqlite3_column_text(q, 0));
        if (more((void **)&f->known, f->n_known, &f->cap_known, sizeof(*f->known)) != 0) f->broken = 1;
        else f->known[f->n_known++] = h;
        int how = sqlite3_column_int(q, 1);
        if (!how) continue;
        if (how == 3) {
            if (more((void **)&f->odd, f->n_odd, &f->cap_odd, sizeof(*f->odd)) != 0) f->broken = 1;
            else f->odd[f->n_odd++] = h;
            continue;
        }
        if (more((void **)&f->gone, f->n_gone, &f->cap_gone, sizeof(*f->gone)) != 0) f->broken = 1;
        else f->gone[f->n_gone++] = h;
    }
    ended(f, q);
    if (f->n_known) qsort(f->known, f->n_known, sizeof(*f->known), by_u64);
    if (f->n_gone) qsort(f->gone, f->n_gone, sizeof(*f->gone), by_u64);
    if (f->n_odd) qsort(f->odd, f->n_odd, sizeof(*f->odd), by_u64);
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
        if (!suspect && f->n_odd && bsearch(&h, f->odd, f->n_odd, sizeof(h), by_u64)) suspect = 3;
        if (!suspect && f->n_known && bsearch(&h, f->known, f->n_known, sizeof(h), by_u64)) {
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
        s->made_ns = e->btime_ns ? e->btime_ns : e->st.ctime_ns;
        s->late = 0;
        s->temp = ends_in(e->name, BD_TMP_MARKER) || bd_temp_name_is_short(e->name);
        s->suspect = suspect;
        s->aside = !f->hide && set_aside(rel);
    }
    return 0;
}

/* ---- the places ------------------------------------------------------------- */

static uint64_t sum_begins(const char *hash)
{
    char b[17];
    snprintf(b, sizeof(b), "%.16s", hash ? hash : "");
    return strtoull(b, NULL, 16);
}

static void versions_read(finder *f)
{
    sqlite3_stmt *q;
    if (ask(f, &q, "SELECT v.id, v.node_id, v.version_no, v.size, v.mtime_ns, (SELECT substr(c.state,1,1) FROM @copies c WHERE c.version_id=v.id AND c.media_id=?1),"
                   " n.current_version_id=v.id, substr(v.hash,1,16) FROM @versions v JOIN @nodes n ON n.id=v.node_id ORDER BY v.node_id, v.version_no") != 0)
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
        v->sum = sum_begins((const char *)sqlite3_column_text(q, 7));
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

/* 1 when a file is there, of those nobody recorded. */
static int spot_add(finder *f, char *plain, size_t first, int64_t no, int sealed)
{
    char *rel = plain && f->hide ? bd_hide_rel(f->names, plain) : plain;
    int there = 0;
    if (!rel || more((void **)&f->spots, f->n_spots, &f->cap_spots, sizeof(*f->spots)) != 0) f->broken = 1;
    else {
        uint64_t h = path_hash(f, rel);
        f->spots[f->n_spots++] = (spot){h, first, no, sealed};
        there = f->places && bsearch(&h, f->places, f->n_places, sizeof(h), by_u64) != NULL;
    }
    if (rel != plain) free(rel);
    free(plain);
    return there;
}

/* With hidden names a number that this database does not know is told by
 * trying: so many past the last one found. */
#define NOT_KNOWN_YET 3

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
        /* Hidden, a number not known here cannot be read from the name. */
        size_t last = first;
        while (last + 1 < f->n_v && f->v[last + 1].node == f->v[first].node) last++;
        for (int64_t k = 1, found = 0; at && f->hide && k <= found + NOT_KNOWN_YET; k++) {
            char tag[32];
            snprintf(tag, sizeof(tag), "v%lld", (long long)(f->v[last].no + k));
            if (spot_add(f, bd_copy_versions_rel(1, at, tag), first, f->v[last].no + k, sealed)) found = k;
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
    if (f->hide && (f->places = malloc((f->n_s ? f->n_s : 1) * sizeof(*f->places))) != NULL) {
        for (size_t i = 0; i < f->n_s; i++) f->places[f->n_places++] = path_hash(f, f->s[i].rel);
        qsort(f->places, f->n_places, sizeof(*f->places), by_u64);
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

/* A place on the drive of the file's own: rel, or the name rel is to get. */
static int names_file(const finder *f, const char *rel, int64_t node)
{
    uint64_t h = path_hash(f, rel);
    for (size_t i = first_spot(f, h); i < f->n_spots && f->spots[i].h == h; i++)
        if (f->v[f->spots[i].first].node == node) return 1;
    return 0;
}

/* Where the database says a copy of the version is; NULL none. To free. */
static char *recorded_at(finder *f, int64_t version)
{
    sqlite3_stmt *q;
    char *rel = NULL;
    if (ask(f, &q, "SELECT path_on_media FROM @copies WHERE version_id=?1 AND media_id=?2") != 0) return NULL;
    sqlite3_bind_int64(q, 1, version);
    sqlite3_bind_int64(q, 2, f->media_id);
    if (sqlite3_step(q) == SQLITE_ROW) rel = bd_strdup((const char *)sqlite3_column_text(q, 0));
    ended(f, q);
    return rel;
}

/* A file is where that copy is to be. (The drive was emptied since the copy of
 * the database was made, say, and is being filled again.) */
static int recorded_there(finder *f, const ver *v)
{
    char *rel = recorded_at(f, v->id), *p = rel ? bd_path_join(f->dir, rel) : NULL;
    bd_stat_t st;
    int there = !p || bd_stat_ex(p, &st) == 0;
    free(p);
    free(rel);
    return there;
}

/* The drive has a copy of it that is recorded, or taken in this run. */
static int has_copy(finder *f, const ver *v) { return v->row == 'T' || (v->row == 'o' && recorded_there(f, v)); }

static taken *taken_add(finder *f, stray *s, int64_t node, int sealed, int read_back)
{
    if (more((void **)&f->t, f->n_t, &f->cap_t, sizeof(*f->t)) != 0) {
        f->broken = 1;
        return NULL;
    }
    taken *t = &f->t[f->n_t++];
    memset(t, 0, sizeof(*t));
    t->node = node;
    t->size = s->size;
    t->mtime_ns = s->mtime_ns;
    t->sealed = sealed;
    t->read_back = read_back;
    t->evict = s->suspect == 3 ? 1 : s->suspect;
    /* (A file of the person's own may be named like half a copy.) */
    t->temp = s->temp && !names_file(f, s->rel, node);
    t->rel = s->rel;
    s->rel = NULL;
    return t;
}

static void take(finder *f, stray *s, ver *v, int sealed, int read_back)
{
    /* Its contents twice there: the one recorded is enough. */
    if (has_copy(f, v)) return;
    /* A command that only reads keeps rows it adds, and of others no more than
     * their state (looked.c): a copy with another place now waits for one that
     * writes. */
    if ((v->row || s->suspect) && f->cat->reading && strcmp(f->schema, "main") == 0) {
        f->partly = 1;
        return;
    }
    taken *t = taken_add(f, s, v->node, sealed, read_back);
    if (!t) return;
    t->version = v->id;
    t->back = v->row != 0;
    t->moved = t->back && !s->suspect;
    t->no = v->no;
    v->row = 'T';
}

static void take_entry(finder *f, stray *s, entry *e, int sealed)
{
    if (e->have) return; /* there twice */
    taken *t = taken_add(f, s, e->node, sealed, 1);
    if (!t) return;
    t->entry = (size_t)(e - f->e) + 1;
    e->have = 1;
}

/* The files with a place at rel, or at the name that a file with a temp name
 * was to get; under .versions also with a number that is not known here. The
 * first of their spots (all have its hash); n_spots none. */
static size_t place_of(const finder *f, const stray *s)
{
    char *rel = bd_strdup(s->rel);
    size_t n = rel ? strlen(rel) : 0, m = sizeof(BD_TMP_MARKER) - 1, at = f->n_spots;
    for (int step = 0; rel && at == f->n_spots && step < 4; step++) {
        if (step == 1) {
            if (!s->temp || n <= m || bd_temp_name_is_short(bd_rel_basename(rel))) continue;
            rel[n - m] = '\0';
        } else if (step == 2) { /* <name>.<k>.brodalf-tmp */
            char *dot = s->temp ? strrchr(rel, '.') : NULL;
            if (!dot || !dot[1] || dot[1 + strspn(dot + 1, "0123456789")]) continue;
            *dot = '\0';
        } else if (step == 3) {
            size_t k = sizeof(BD_VERSIONS_DIR), len = strlen(rel);
            if (f->hide || strncmp(rel, BD_VERSIONS_DIR "/", k) != 0) continue;
            memmove(rel, rel + k, len - k + 1);
            char *v = NULL;
            for (char *p = strstr((char *)bd_rel_basename(rel), ".v"); p; p = strstr(p + 1, ".v"))
                if (p[2] >= '0' && p[2] <= '9') v = p;
            char *e = v ? v + 2 + strspn(v + 2, "0123456789") : NULL;
            if (e && *e == '-') e += 1 + strspn(e + 1, "0123456789");
            if (!e || (*e && *e != '.')) continue;
            memmove(v, e, strlen(e) + 1);
        }
        uint64_t h = path_hash(f, rel);
        size_t i = first_spot(f, h);
        if (i < f->n_spots && f->spots[i].h == h) at = i;
    }
    free(rel);
    return at;
}

/* The place at (place_of) is one of the file's: two files can have had a name
 * one after the other. */
static int is_place_of(const finder *f, size_t at, int64_t node)
{
    for (size_t i = at; i < f->n_spots && f->spots[i].h == f->spots[at].h; i++)
        if (f->v[f->spots[i].first].node == node) return 1;
    return 0;
}

/* ---- read again by the backup -------------------------------------------------- */

static int by_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

static int64_t one_i64(finder *f, const char *fmt, int64_t a, int64_t b)
{
    sqlite3_stmt *q;
    int64_t v = 0;
    if (ask(f, &q, fmt) != 0) return 0;
    if (sqlite3_bind_parameter_count(q) >= 1) sqlite3_bind_int64(q, 1, a);
    if (sqlite3_bind_parameter_count(q) >= 2) sqlite3_bind_int64(q, 2, b);
    if (sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int64(q, 0);
    ended(f, q);
    return v;
}

/* The file on this PC is what the backup read. */
static int here_now(finder *f, const entry *e)
{
    sqlite3_stmt *q;
    bd_stat_t st;
    int yes = 0;
    if (ask(f, &q, "SELECT s.path, n.rel_path FROM @nodes n JOIN @sources s ON s.id=n.source_id WHERE n.id=?1") != 0) return 0;
    sqlite3_bind_int64(q, 1, e->node);
    if (sqlite3_step(q) == SQLITE_ROW) {
        char *p = bd_path_join((const char *)sqlite3_column_text(q, 0), (const char *)sqlite3_column_text(q, 1));
        yes = p && bd_stat(p, &st) == 0 && st.is_file && st.size == e->r.size && st.mtime_ns == e->r.mtime_ns;
        free(p);
    }
    sqlite3_finalize(q);
    return yes;
}

/* ---- which contents are a file's last ------------------------------------------------ */

/* The rule, for all that a backup read again of a file and no scan did:
 *
 *   A file's last contents are those that were seen last. A backup saw what it
 *   read at that time; everything after it that saw the file overrules it.
 *
 * What saw a file: a scan that went to its end, and could list the folder and
 * knew the contents, also when they were what the database had already and
 * nothing was written; any job that recorded something else of the file, as
 * other contents, another place, or that it was gone; another backup that read
 * it again. The order is that of the jobs (history.c): the time says it only
 * where the database does not know the backup. With nothing after it, what the
 * backup read is the file's last version; else it is one before that, and what
 * was seen stays (entry_version). The file is the one that had the name when it
 * was read (file_then), whatever has that name now.
 *
 * Asked as such files are found, here and in a copy of the database that is
 * taken in, and as the two are held against each other (takein.c). */

bd_read_at bd_read_when(bd_catalog *cat, const char *schema, int64_t backup, int64_t ms)
{
    char sql[300];
    sqlite3_stmt *q;
    bd_read_at at = {0, ms};
    snprintf(sql, sizeof(sql), "SELECT COALESCE((SELECT id FROM %s.jobs WHERE uid=?1), (SELECT MAX(id) FROM %s.jobs WHERE started_ms<=?2 AND note IS NULL), 0)", schema, schema);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return at;
    sqlite3_bind_int64(q, 1, backup);
    sqlite3_bind_int64(q, 2, ms);
    if (sqlite3_step(q) == SQLITE_ROW) at.job = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return at;
}

/* jobs.note of a job in which files got contents that a backup cut off had
 * read again: which backup, and when it read the first of them. */
#define READ_NOTE "read again "

int bd_read_note(const char *note, int64_t *backup, int64_t *ms)
{
    unsigned long long uid;
    long long at;
    if (!note || strncmp(note, READ_NOTE, sizeof(READ_NOTE) - 1) != 0 || sscanf(note + sizeof(READ_NOTE) - 1, "%16llx %lld", &uid, &at) != 2) return 0;
    *backup = (int64_t)uid;
    *ms = at;
    return 1;
}

/* When what job recorded was seen: as it ran, or, of what a backup had read
 * again, as that did. ms: when the contents were found, 0 not known. looked: it
 * is a job that goes through the files. */
static bd_read_at seen_when(bd_catalog *cat, const char *schema, int64_t job, int64_t ms, int *looked)
{
    char sql[160];
    sqlite3_stmt *q;
    bd_read_at at = {job, 0};
    int64_t backup, first;
    if (looked) *looked = 0;
    snprintf(sql, sizeof(sql), "SELECT kind, note FROM %s.jobs WHERE id=?1", schema);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return at;
    sqlite3_bind_int64(q, 1, job);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *kind = (const char *)sqlite3_column_text(q, 0);
        if (looked) *looked = kind && (strcmp(kind, "scan") == 0 || strcmp(kind, "bit-rot scan") == 0 || strcmp(kind, "backup") == 0);
        if (bd_read_note((const char *)sqlite3_column_text(q, 1), &backup, &first)) at = bd_read_when(cat, schema, backup, ms ? ms : first);
    }
    sqlite3_finalize(q);
    return at;
}

static int is_after(bd_read_at a, bd_read_at b) { return a.job != b.job ? a.job > b.job : a.ms > b.ms; }

/* The first scan in the numbers [from, to), of those after a job and begun
 * before before_ms, that went through the root and could list the folders the
 * file is in; 0 none. */
static int64_t scan_through(bd_catalog *cat, const char *schema, int64_t node, int64_t root, int64_t after, int64_t from, int64_t to, int64_t before_ms)
{
    char sql[1400];
    sqlite3_stmt *q;
    int64_t job = 0;
    /* What came with a copy taken in just now is of its PC. */
    int joined = strcmp(schema, "main") == 0 && cat->job_as == -1;
    snprintf(sql, sizeof(sql),
             "WITH RECURSIVE up(id) AS (SELECT parent_id FROM %s.nodes WHERE id=?1 UNION SELECT n.parent_id FROM up JOIN %s.nodes n ON n.id=up.id WHERE n.parent_id IS NOT NULL),"
             " shut(a, b) AS MATERIALIZED (SELECT p.from_job, p.to_job FROM up JOIN %s.past p ON p.node_id=up.id WHERE p.state&" BD_STR(BD_PAST_UNREAD)
             "  UNION ALL SELECT n.since, 9223372036854775807 FROM up JOIN %s.nodes n ON n.id=up.id WHERE " BD_SQL_UNREAD("n") ")"
             " SELECT r.job_id FROM %s.root_scans r JOIN %s.jobs j ON j.id=r.job_id JOIN %s.sources s ON s.id=r.source_id"
             " WHERE r.source_id=?2 AND r.whole<>0 AND r.job_id>?3 AND r.job_id>=?4 AND r.job_id<?5 AND j.started_ms<?6"
             " AND (s.unlisted_ms IS NULL OR j.started_ms<s.unlisted_ms) AND NOT EXISTS(SELECT 1 FROM shut WHERE r.job_id>=a AND r.job_id<b)%s"
             " ORDER BY r.job_id LIMIT 1",
             schema, schema, schema, schema, schema, schema, schema, joined ? " AND r.job_id NOT IN (SELECT m FROM temp.take_jobs WHERE added)" : "");
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, node);
    sqlite3_bind_int64(q, 2, root);
    sqlite3_bind_int64(q, 3, after);
    sqlite3_bind_int64(q, 4, from);
    sqlite3_bind_int64(q, 5, to);
    sqlite3_bind_int64(q, 6, before_ms);
    int rc = sqlite3_step(q);
    if (rc == SQLITE_ROW) job = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return rc == SQLITE_ROW || rc == SQLITE_DONE ? job : -1;
}

/* How a file was from a job on, as past and nodes have it. behind_ms: since
 * when the row says how it was backed up last, and not how it is here
 * (behind.c); INT64_MAX: it does not. */
typedef struct { int64_t from, version, root, behind_ms; int state; bd_read_at at; int looked; } then;

static int thens_read(bd_catalog *cat, const char *schema, int64_t node, then **out, size_t *count)
{
    char sql[1000];
    sqlite3_stmt *q;
    then *v = NULL;
    size_t n = 0, cap = 0;
    int rc;
    *out = NULL;
    *count = 0;
    snprintf(sql, sizeof(sql),
             "SELECT from_job, version_id, state, source_id, (SELECT first_seen_ms FROM %s.versions WHERE id=version_id AND first_job=from_job), NULL FROM %s.past WHERE node_id=?1"
             " UNION ALL SELECT since, current_version_id, " BD_SQL_STATE("") ", source_id,"
             " (SELECT first_seen_ms FROM %s.versions WHERE id=current_version_id AND first_job=since), CASE WHEN unread>=" BD_STR(BD_UNREAD_OLDER_NO) " THEN COALESCE(unread_ms,0) END"
             " FROM %s.nodes WHERE id=?1 ORDER BY 1", schema, schema, schema, schema);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, node);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (more((void **)&v, n, &cap, sizeof(*v)) != 0) break;
        then *t = &v[n++];
        t->from = sqlite3_column_int64(q, 0);
        t->version = sqlite3_column_int64(q, 1);
        t->state = sqlite3_column_int(q, 2);
        t->root = sqlite3_column_int64(q, 3);
        t->behind_ms = sqlite3_column_type(q, 5) == SQLITE_NULL ? INT64_MAX : sqlite3_column_int64(q, 5);
        t->at = seen_when(cat, schema, t->from, sqlite3_column_int64(q, 4), &t->looked);
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) {
        free(v);
        return -1;
    }
    for (size_t i = n; i-- > 1;)
        if (!v[i - 1].root) v[i - 1].root = v[i].root;
    *out = v;
    *count = n;
    return 0;
}

static int is_gone(const then *t) { return (t->state & BD_PAST_DELETED) && !(t->state & BD_PAST_LEFT_OUT); }

int64_t bd_seen_since(bd_catalog *cat, const char *schema, int64_t node, bd_read_at at)
{
    then *v;
    size_t n;
    int64_t seen = 0;
    if (thens_read(cat, schema, node, &v, &n) != 0) return -1;
    for (size_t i = 0; i < n && !seen; i++) {
        const then *t = &v[i], *was = i ? t - 1 : NULL;
        int64_t to = i + 1 < n ? v[i + 1].from : INT64_MAX;
        int known = !(t->state & (BD_PAST_DELETED | BD_PAST_LEFT_OUT | BD_PAST_UNREAD | BD_PAST_CLOUD_CHANGED | BD_PAST_NOT_YET));
        if (is_after(t->at, at) && ((was && was->version != t->version) || (was && !is_gone(was) && is_gone(t)) || (t->looked && known))) seen = t->from;
        else if (known && to > at.job) seen = scan_through(cat, schema, node, t->root, at.job, t->from, to, t->behind_ms);
    }
    free(v);
    return seen;
}

/* The file's row says that its contents on this PC are other ones, or not
 * known, and what the backup read before that does not settle it: 1; -1. */
static int stays_marked(finder *f, int64_t node, bd_read_at at)
{
    then *v;
    size_t n;
    if (thens_read(f->cat, f->schema, node, &v, &n) != 0 || !n) return -1;
    then now = v[n - 1];
    free(v);
    if (now.behind_ms != INT64_MAX) return 1;
    if (!(now.state & (BD_PAST_UNREAD | BD_PAST_CLOUD_CHANGED))) return 0;
    if (now.from > at.job) return 1;
    int64_t scan = scan_through(f->cat, f->schema, node, now.root, at.job, now.from, INT64_MAX, INT64_MAX);
    return scan < 0 ? -1 : scan > 0;
}

/* The file that had this name then; 0 none. */
static int64_t file_then(finder *f, const entry *e)
{
    sqlite3_stmt *q;
    int64_t node = 0;
    /* The one that had it when the backup read it, there rather than deleted;
     * else the one that has it now, or had it once. */
    if (ask(f, &q, "WITH root AS (SELECT id FROM @sources WHERE name=?1),"
                   " had AS (SELECT id FROM @nodes WHERE source_id=(SELECT id FROM root) AND rel_path=?2 AND is_dir=0"
                   "  UNION SELECT p.node_id FROM @past p JOIN @nodes n ON n.id=p.node_id AND n.is_dir=0 WHERE p.source_id=(SELECT id FROM root) AND p.rel_path=?2)"
                   " SELECT h.id FROM had h JOIN @nodes n ON n.id=h.id"
                   " LEFT JOIN @past m ON m.node_id=h.id AND m.from_job=(SELECT MIN(x.from_job) FROM @past x WHERE x.node_id=h.id AND x.to_job>?3 AND x.rel_path IS NOT NULL)"
                   " LEFT JOIN @past t ON t.node_id=h.id AND t.from_job<=?3 AND t.to_job>?3"
                   " ORDER BY COALESCE(m.source_id, n.source_id)=(SELECT id FROM root) AND COALESCE(m.rel_path, n.rel_path)=?2 DESC, COALESCE(t.from_job, n.since)<=?3 DESC,"
                   "  COALESCE(t.state&" BD_STR(BD_PAST_DELETED) ", n.deleted)=0 DESC, n.source_id=(SELECT id FROM root) AND n.rel_path=?2 DESC, h.id LIMIT 1") != 0) return 0;
    sqlite3_bind_text(q, 1, e->r.source, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, e->r.rel, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, e->at.job);
    if (sqlite3_step(q) == SQLITE_ROW) node = sqlite3_column_int64(q, 0);
    ended(f, q);
    return node;
}

/* ---- read again by the backup, and which database it goes into -------------------------- */

/* The database is the one whose backup it was, on the PC with the files: the
 * next scan goes on from what the backup found. Any other holds what the
 * drive's copy of the database knows against its own first (takein.c), as a
 * file here may be older than either. */
static int goes_on(finder *f, const entry *e)
{
    if (f->fresh) return 1;
    /* Older than what this one knows, and knew when it came from the lost PC. */
    int64_t seen = bd_seen_since(f->cat, f->schema, e->node, e->at);
    if (seen < 0) f->broken = 1;
    if (seen > 0 && one_i64(f, "SELECT EXISTS(SELECT 1 FROM @jobs b, @jobs s WHERE b.uid=?1 AND s.id=?2 AND s.started_ms<=(SELECT MAX(began_ms) FROM @lines WHERE own<>0))",
                            e->r.job_uid, seen)) return 1;
    return one_i64(f, "SELECT EXISTS(SELECT 1 FROM @jobs WHERE uid=?1) AND COALESCE((SELECT MAX(began_ms) FROM @lines WHERE own<>0),0)<=?2", e->r.job_uid, e->r.at_ms) != 0 || here_now(f, e);
}

static const entry *entries_of; /* as sorting */

static int by_contents(const void *a, const void *b)
{
    size_t i = *(const size_t *)a, j = *(const size_t *)b;
    int c = strcmp(entries_of[i].r.hash, entries_of[j].r.hash);
    return c ? c : i < j ? -1 : i > j;
}

static void entries_read(finder *f)
{
    bd_rereads all;
    if (bd_rereads_read(f->dir, f->key, &all) != 0) f->partly = 1;
    f->out->locked += all.locked;
    for (size_t i = 0; i < all.n && !f->broken; i++) {
        if (more((void **)&f->e, f->n_e, &f->cap_e, sizeof(*f->e)) != 0) {
            f->broken = 1;
            break;
        }
        entry *e = &f->e[f->n_e++];
        memset(e, 0, sizeof(*e));
        e->r = all.v[i];
        all.v[i].source = all.v[i].rel = NULL;
        e->at = bd_read_when(f->cat, f->schema, e->r.job_uid, e->r.at_ms);
        e->node = file_then(f, e);
    }
    bd_rereads_free(&all);
    if (f->n_e && (!(f->e_sizes = malloc(2 * f->n_e * sizeof(*f->e_sizes))) || !(f->by_hash = malloc(f->n_e * sizeof(*f->by_hash))))) f->broken = 1;
    if (f->broken || !f->n_e) return;
    for (size_t i = 0; i < f->n_e; i++) {
        f->e_sizes[2 * i] = f->e[i].r.size;
        f->e_sizes[2 * i + 1] = (int64_t)bd_sealed_size((size_t)f->e[i].r.size);
        f->by_hash[i] = i;
    }
    f->n_e_sizes = 2 * f->n_e;
    qsort(f->e_sizes, f->n_e_sizes, sizeof(*f->e_sizes), by_i64);
    bd_db_lock(f->cat);
    entries_of = f->e;
    qsort(f->by_hash, f->n_e, sizeof(*f->by_hash), by_contents);
    bd_db_unlock(f->cat);
}

static int entry_sized(const finder *f, int64_t size)
{
    return f->n_e_sizes && bsearch(&size, f->e_sizes, f->n_e_sizes, sizeof(size), by_i64) != NULL;
}

/* The places that the database gives to copies of files that were read again,
 * where a file as big as the new contents is now: looked at too. */
static void entries_places(finder *f)
{
    sqlite3_stmt *q;
    if (!f->n_e || ask(f, &q, "SELECT c.path_on_media, c.stored_size, c.stored_mtime_ns FROM @versions v CROSS JOIN @copies c WHERE v.node_id=?1 AND c.version_id=v.id AND c.media_id=?2 AND c.state<>'missing'") != 0) return;
    for (size_t i = 0; i < f->n_e && !f->broken; i++) {
        const entry *e = &f->e[i];
        int again = !e->node;
        for (size_t k = 0; k < i && !again; k++) again = f->e[k].node == e->node;
        if (again) continue;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, e->node);
        sqlite3_bind_int64(q, 2, f->media_id);
        while (!f->broken && sqlite3_step(q) == SQLITE_ROW) {
            const char *rel = (const char *)sqlite3_column_text(q, 0);
            char *p = bd_path_join(f->dir, rel);
            bd_stat_t st;
            if (p && bd_stat(p, &st) == 0 && st.is_file && !st.is_link && entry_sized(f, st.size) &&
                (st.size != sqlite3_column_int64(q, 1) || !same_date(st.mtime_ns, sqlite3_column_int64(q, 2)))) {
                if (more((void **)&f->s, f->n_s, &f->cap_s, sizeof(*f->s)) != 0) f->broken = 1;
                else f->s[f->n_s++] = (stray){bd_strdup(rel), st.size, st.mtime_ns, 0, 0, 2, 0, 0};
            }
            free(p);
        }
    }
    ended(f, q);
}

/* The contents hash as a backup read them again: of a file with this place
 * (place_of), else, with any, of any file. NULL none. */
static entry *entry_with(const finder *f, const char *hash, size_t place, int any)
{
    entry *best = NULL;
    size_t lo = 0, hi = f->n_e;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (strcmp(f->e[f->by_hash[mid]].r.hash, hash) < 0) lo = mid + 1;
        else hi = mid;
    }
    for (size_t i = lo; i < f->n_e && strcmp(f->e[f->by_hash[i]].r.hash, hash) == 0; i++) {
        entry *e = &f->e[f->by_hash[i]];
        if (!e->node) continue; /* of a file that is not known here */
        if (is_place_of(f, place, e->node)) return e;
        if (any && (!best || (best->have && !e->have))) best = e;
    }
    return best;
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
    if (n != 1 || s->temp || s->suspect || (s->late && (!*sealed || f->key)) || entry_sized(f, s->size)) return 0;
    take(f, s, is, *sealed, 0);
    return 1;
}

/* By its checksum: 1 it is told, 0 no version is that, -1 it could not be
 * read, -2 it is encrypted and there is no key, -3 stopped, -4 left for a
 * command that writes. */
static int by_sum(finder *f, stray *s, int sealed)
{
    size_t from = first_sized(f, s->size, sealed);
    int known = from < f->n_v && size_as(&f->v[f->by_size[from]], sealed) == s->size;
    if (!known && !entry_sized(f, s->size)) return 0;
    if (sealed && !f->key) return -2;
    if (s->temp && ((f->cat->reading && strcmp(f->schema, "main") == 0) || f->hands_off)) return -4;
    char hash[BD_HASH_HEX_LEN + 1], *path = bd_sprintf("%s/%s", f->dir, s->rel);
    int rc = path ? bd_hash_copy_fresh(path, sealed ? f->key : NULL, hash, NULL) : -1, looks = bd_looks_last();
    free(path);
    if (rc == -4) return -3;
    if (rc == -3) return 0; /* damaged, or another key's */
    if (rc != 0) return -1;
    sqlite3_stmt *q;
    if (ask(f, &q, "SELECT 1 FROM @versions WHERE id=?1 AND hash=?2") != 0) return -1;
    /* Of several with these contents: one the place says, one with no copy
     * there, one that is a file's version now. */
    ver *best = NULL;
    int most = -1, best_placed = 0;
    size_t place = place_of(f, s);
    uint64_t sum = sum_begins(hash);
    for (size_t i = from; known && i < f->n_v && size_as(&f->v[f->by_size[i]], sealed) == s->size; i++) {
        ver *v = &f->v[f->by_size[i]];
        if (v->sum != sum) continue;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, v->id);
        sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
        if (sqlite3_step(q) != SQLITE_ROW) continue;
        int placed = is_place_of(f, place, v->node), worth = (placed ? 4 : 0) + (v->row != 'o' && v->row != 'T' ? 2 : 0) + v->now;
        if (worth > most) {
            most = worth;
            best = v;
            best_placed = placed;
        }
    }
    /* A backup read them again, of a file that had this place: a version of
     * that file, unless another has the place and these contents now, or needs
     * the copy. */
    entry *e = best_placed && best->now ? NULL : entry_with(f, hash, place, !best || has_copy(f, best));
    /* Which had them before, and has them again. */
    for (size_t i = e ? versions_of(f, e->node) : f->n_v; i < f->n_v && f->v[i].node == e->node; i++) {
        if (f->v[i].size != e->r.size || f->v[i].sum != sum) continue;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, f->v[i].id);
        sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
        if (sqlite3_step(q) != SQLITE_ROW) continue;
        best = &f->v[i];
        e = NULL;
        break;
    }
    sqlite3_finalize(q);
    if (e) {
        if (f->cat->reading && strcmp(f->schema, "main") == 0) return -4;
        if (!goes_on(f, e)) {
            if (!e->apart++) f->out->apart++;
            return 1;
        }
        e->looks = looks;
        take_entry(f, s, e, sealed);
        return 1;
    }
    if (!best || s->suspect == 2) return 0;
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

/* "root/path" of a file, "" none. To free. */
static char *file_named(finder *f, int64_t node)
{
    sqlite3_stmt *q;
    char *name = NULL;
    if (node && ask(f, &q, "SELECT s.name||'/'||n.rel_path FROM @nodes n JOIN @sources s ON s.id=n.source_id WHERE n.id=?1") == 0) {
        sqlite3_bind_int64(q, 1, node);
        if (sqlite3_step(q) == SQLITE_ROW) name = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    return name ? name : bd_strdup("");
}

static void not_known(finder *f, stray *s)
{
    if (s->suspect > 1) return; /* for a check to say, or said */
    size_t place = place_of(f, s);
    /* A damaged copy moved aside, where no file is really named so. */
    if (s->aside && place == f->n_spots) return;
    if (!f->out->unknown) snprintf(f->out->example, sizeof(f->out->example), "%s", s->rel);
    f->out->unknown++;
    f->out->unknown_bytes += s->size;
    if (more((void **)&f->u, f->n_u, &f->cap_u, sizeof(*f->u)) != 0) {
        f->broken = 1;
        return;
    }
    unknown *u = &f->u[f->n_u++];
    u->file = file_named(f, place < f->n_spots ? f->v[f->spots[place].first].node : 0);
    u->size = s->size;
    u->mtime_ns = s->mtime_ns;
    u->rel = s->rel;
    s->rel = NULL;
}

/* The files made last on the drive, as many as two groups of a backup are
 * (backup.c, SYNC_BYTES and GROUP_FILES): these are read. */
#define LATE_BYTES (2 * 64 * 1024 * 1024)
#define LATE_FILES (2 * 4096)

static const stray *late_of; /* as sorting */

static int by_made(const void *a, const void *b)
{
    size_t i = *(const size_t *)a, j = *(const size_t *)b;
    const stray *x = &late_of[i], *y = &late_of[j];
    return x->made_ns != y->made_ns ? (x->made_ns > y->made_ns ? -1 : 1) : i > j ? -1 : i < j;
}

static void late_pick(finder *f)
{
    size_t *at = malloc((f->n_s ? f->n_s : 1) * sizeof(*at)), n = 0;
    int64_t bytes = 0;
    if (!at) {
        f->broken = 1;
        return;
    }
    for (size_t i = 0; i < f->n_s; i++) at[i] = i;
    late_of = f->s;
    if (f->n_s) qsort(at, f->n_s, sizeof(*at), by_made);
    for (size_t i = 0; i < f->n_s && n < LATE_FILES; i++) {
        stray *s = &f->s[at[i]];
        /* (A bigger one is only said not to be read yet.) */
        if (s->temp || s->suspect || !s->size || s->size > LATE_BYTES - bytes) continue;
        s->late = 1;
        bytes += s->size;
        n++;
    }
    free(at);
}

static void tell(finder *f, stray *s)
{
    int sealed = f->encrypted;
    if (by_place(f, s, &sealed) || f->broken) return;
    /* Nothing is in it: a copy of an empty file only where that one goes, else
     * what is left of a copy that did not last. */
    if (!s->size && !empty_there(f, s)) return;
    /* A plain drive has encrypted copies of what is in a folder set to be
     * encrypted, and a file may be named like one. */
    size_t n = strlen(s->rel), m = sizeof(BD_SEALED_SUFFIX BD_TMP_MARKER) - 1;
    int maybe = !f->encrypted && (ends_in(s->rel, BD_SEALED_SUFFIX) || (s->temp && (n < m || strstr(s->rel + n - m, BD_SEALED_SUFFIX) || bd_temp_name_is_short(bd_rel_basename(s->rel)))));
    int r = by_sum(f, s, maybe ? 1 : sealed);
    if (maybe && (r == 0 || r == -2)) {
        int plain = by_sum(f, s, 0);
        if (plain) r = plain;
    }
    if (r > 0 || f->broken) return;
    if (r == -3) {
        f->partly = 1;
        return;
    }
    if (r == -4) {
        f->out->temps++;
        f->partly = 1;
        return;
    }
    if (r == -2) {
        f->out->locked++;
        f->out->temps += s->temp;
        return;
    }
    if (s->temp) { /* half a file, unless it could not be read */
        if (r == -1) f->partly = 1;
        return;
    }
    not_known(f, s);
}

/* ---- names --------------------------------------------------------------------- */

static int64_t entry_number(finder *f, const entry *e);

static int name_free(const finder *f, const char *rel, const char *own, int *missing)
{
    uint64_t h = path_hash(f, rel);
    *missing = 0;
    for (size_t i = 0; i < f->n_given; i++)
        if (f->given[i] == h) return 0;
    if ((!own || path_hash(f, own) != h) && f->n_known && bsearch(&h, f->known, f->n_known, sizeof(h), by_u64)) {
        if (!f->n_gone || !bsearch(&h, f->gone, f->n_gone, sizeof(h), by_u64)) return 0;
        *missing = 1;
    }
    char *p = bd_path_join(f->dir, rel);
    bd_stat_t st;
    int none = p && bd_stat_ex(p, &st) != 0 && errno != EIO;
    free(p);
    return none;
}

/* Where a backup puts a copy of version no of the file node (backup.c,
 * dest_place). NULL: there is no place for it. */
static char *name_for(finder *f, const taken *t, int *evicts)
{
    char *file = file_named(f, t->node), *at, *to = NULL;
    int missing;
    *evicts = 0;
    if (!file || !*file) {
        free(file);
        return NULL;
    }
    at = t->sealed ? bd_copy_rel_with(f->hide, file, "", BD_SEALED_SUFFIX) : bd_strdup(file);
    char *own = t->version ? recorded_at(f, t->version) : NULL;
    const entry *e = t->entry ? &f->e[t->entry - 1] : NULL;
    int64_t no = t->no ? t->no : e && e->seen ? entry_number(f, e) : one_i64(f, "SELECT MAX(version_no)+1 FROM @versions WHERE node_id=?1", t->node, 0);
    /* (What was the file's before what it holds now does not take the place
     * where a person looks for that.) */
    for (int k = e && e->seen; at && k < 1000; k++) {
        char tag[48], *plain;
        snprintf(tag, sizeof(tag), k < 2 ? "v%lld" : "v%lld-%d", (long long)no, k);
        plain = k ? bd_copy_versions_rel(f->hide, at, tag) : bd_strdup(at);
        to = plain && f->hide ? bd_hide_rel(f->names, plain) : plain;
        if (to != plain) free(plain);
        if (!to) break;
        /* Only at the usual place does the row of a copy that is gone give way. */
        if (name_free(f, to, own, &missing) && (!missing || !k)) {
            *evicts = missing;
            break;
        }
        free(to);
        to = NULL;
    }
    free(own);
    free(at);
    free(file);
    return to;
}

/* Those with a temp name get their own, as the end of their group would have
 * given it: their data is flushed, then each is renamed, over nothing. Where
 * the drive cannot be written to, they count under the name they have. */
static void names_give(finder *f)
{
    size_t n = 0, k = 0;
    for (size_t i = 0; i < f->n_t; i++) n += f->t[i].temp;
    if (!n) return;
    char **from = calloc(n, sizeof(*from)), **to = calloc(n, sizeof(*to)), **rel = calloc(n, sizeof(*rel));
    size_t *of = calloc(n, sizeof(*of));
    int *res = calloc(n, sizeof(*res)), *err = calloc(n, sizeof(*err)), *evicts = calloc(n, sizeof(*evicts));
    if (!from || !to || !rel || !of || !res || !err || !evicts) f->broken = 1;
    for (size_t i = 0; i < f->n_t && !f->broken; i++) {
        if (!f->t[i].temp) continue;
        if (!(rel[k] = name_for(f, &f->t[i], &evicts[k]))) continue;
        from[k] = bd_path_join(f->dir, f->t[i].rel);
        to[k] = bd_path_join(f->dir, rel[k]);
        char *dir = to[k] ? bd_folder_of(to[k]) : NULL;
        if (dir) bd_mkdirs(dir);
        free(dir);
        if (!from[k] || !to[k] || more((void **)&f->given, f->n_given, &f->cap_given, sizeof(*f->given)) != 0) {
            f->broken = 1;
            break;
        }
        f->given[f->n_given++] = path_hash(f, rel[k]);
        of[k++] = i;
    }
    if (!f->broken && k) bd_settle_files(from, to, k, res, err);
    for (size_t i = 0; i < k && !f->broken; i++) {
        taken *t = &f->t[of[i]];
        if (res[i] == 0) {
            free(t->rel);
            t->rel = rel[i];
            rel[i] = NULL;
            t->evict = evicts[i];
            t->temp = 0;
            f->out->named++;
        } else if (res[i] == 1 || (err[i] != EROFS && err[i] != EACCES && err[i] != EPERM)) {
            f->partly = 1; /* another time */
            t->temp = -1;
        }
    }
    /* Taken out, those that could get none now. */
    size_t m = 0;
    for (size_t i = 0; i < f->n_t; i++) {
        if (f->t[i].temp < 0) {
            if (f->t[i].entry) f->e[f->t[i].entry - 1].have = 0;
            free(f->t[i].rel);
        } else f->t[m++] = f->t[i];
    }
    f->n_t = m;
    for (size_t i = 0; from && to && rel && i < n; i++) {
        free(from[i]);
        free(to[i]);
        free(rel[i]);
    }
    free(from);
    free(to);
    free(rel);
    free(of);
    free(res);
    free(err);
    free(evicts);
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
    if (ask(f, &u, t->evict == 2 ? "UPDATE OR IGNORE @copies SET path_on_media=?2, state='missing' WHERE id=?1" : "UPDATE OR IGNORE @copies SET path_on_media=?2 WHERE id=?1 AND state<>'ok'") != 0) return -1;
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

/* The job that what a backup read again is recorded with: the same in every
 * database that takes in the same. Its note says which backup that was. */
static int64_t entry_job(finder *f, const entry *e)
{
    sqlite3_stmt *q;
    for (size_t i = f->n_jobs; i-- > 0;)
        if (f->jobs[i].backup == e->r.job_uid) return f->jobs[i].job;
    if (more((void **)&f->jobs, f->n_jobs, &f->cap_jobs, sizeof(*f->jobs)) != 0) return 0;
    blake3_hasher h;
    int64_t uid;
    char note[64];
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, "read again", 10);
    blake3_hasher_update(&h, &e->r.job_uid, sizeof(e->r.job_uid));
    blake3_hasher_update(&h, e->r.hash, strlen(e->r.hash));
    blake3_hasher_finalize(&h, (uint8_t *)&uid, sizeof(uid));
    snprintf(note, sizeof(note), READ_NOTE "%016llx %lld", (unsigned long long)e->r.job_uid, (long long)e->r.at_ms);
    /* Never before the job it comes after: the history goes by their order,
     * and by their times where a date is asked for. */
    if (ask(f, &q, "INSERT INTO @jobs(kind, media_id, started_ms, finished_ms, status, changed, note, uid)"
                   " SELECT 'take-in', ?1, t, t, 'done', 1, ?4, CASE WHEN EXISTS(SELECT 1 FROM @jobs WHERE uid=?3) THEN random() ELSE ?3 END"
                   " FROM (SELECT MAX(?2, COALESCE((SELECT started_ms FROM @jobs ORDER BY id DESC LIMIT 1),0)) AS t)") != 0)
        return 0;
    sqlite3_bind_int64(q, 1, f->media_id);
    sqlite3_bind_int64(q, 2, e->r.at_ms);
    sqlite3_bind_int64(q, 3, uid);
    sqlite3_bind_text(q, 4, note, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) return 0;
    int64_t job = one_i64(f, "SELECT MAX(id) FROM @jobs", 0, 0);
    f->jobs[f->n_jobs].backup = e->r.job_uid;
    f->jobs[f->n_jobs++].job = job;
    return job;
}

/* The number of a version that was not the file's last: after those found
 * before the backup read it. */
static int64_t entry_number(finder *f, const entry *e)
{
    sqlite3_stmt *q;
    int64_t no = 1;
    if (ask(f, &q, "SELECT version_no, first_job, first_seen_ms FROM @versions WHERE node_id=?1 ORDER BY version_no DESC") != 0) return 0;
    sqlite3_bind_int64(q, 1, e->node);
    while (no == 1 && sqlite3_step(q) == SQLITE_ROW) {
        bd_read_at at = seen_when(f->cat, f->schema, sqlite3_column_int64(q, 1), sqlite3_column_int64(q, 2), NULL);
        if (at.job == e->at.job) at.ms = sqlite3_column_int64(q, 2);
        if (!is_after(at, e->at)) no = sqlite3_column_int64(q, 0) + 1;
    }
    sqlite3_finalize(q);
    return no;
}

/* The version id is as old as the time a backup read it: it goes before each
 * that the file was seen with after that (versions.current_seq), which is what
 * a restore goes by when the last one cannot be had. */
static int entry_order(finder *f, const entry *e, int64_t id)
{
    then *v;
    size_t n;
    sqlite3_stmt *q, *u;
    if (thens_read(f->cat, f->schema, e->node, &v, &n) != 0 || !n) return -1;
    int64_t top = one_i64(f, "SELECT COALESCE(MAX(current_seq),0) FROM @versions WHERE node_id=?1", e->node, 0), now = is_gone(&v[n - 1]) ? 0 : v[n - 1].version;
    int rc = -1;
    if (ask(f, &u, "UPDATE @versions SET current_seq=?2 WHERE id=?1") != 0) goto done;
    if (ask(f, &q, "SELECT id, COALESCE(current_seq,0) FROM @versions WHERE node_id=?1 AND id<>?2") == 0) {
        rc = 0;
        sqlite3_bind_int64(q, 1, e->node);
        sqlite3_bind_int64(q, 2, id);
        while (!rc && sqlite3_step(q) == SQLITE_ROW) {
            int64_t other = sqlite3_column_int64(q, 0);
            int later = other == now;
            for (size_t i = 0; i < n && !later; i++) later = v[i].version == other && !is_gone(&v[i]) && is_after(v[i].at, e->at);
            if (!later) continue;
            sqlite3_reset(u);
            sqlite3_bind_int64(u, 1, other);
            sqlite3_bind_int64(u, 2, top + 2 + sqlite3_column_int64(q, 1));
            if (sqlite3_step(u) != SQLITE_DONE) rc = -1;
        }
        ended(f, q);
    }
    if (!rc) {
        sqlite3_reset(u);
        sqlite3_bind_int64(u, 1, id);
        sqlite3_bind_int64(u, 2, top + 1);
        if (sqlite3_step(u) != SQLITE_DONE) rc = -1;
    }
    ended(f, u);
done:
    free(v);
    return f->broken ? -1 : rc;
}

/* What a backup read again of a file, as a version of it: its last one where
 * nothing saw the file since, else one before that. -1 on an error. */
static int entry_version(finder *f, entry *e)
{
    sqlite3_stmt *q;
    int64_t now = one_i64(f, "SELECT current_version_id FROM @nodes WHERE id=?1", e->node, 0), id = e->version;
    if (f->broken || (id && (id == now || e->seen))) return f->broken ? -1 : 0;
    int64_t job = !e->seen || !e->at.job ? entry_job(f, e) : e->at.job;
    if (!job) return -1;
    if (!id) {
        int64_t no = e->seen ? entry_number(f, e) : one_i64(f, "SELECT COALESCE(MAX(version_no),0)+1 FROM @versions WHERE node_id=?1", e->node, 0);
        for (int back = 0; back < 2 && e->seen; back++) {
            if (ask(f, &q, back ? "UPDATE @versions SET version_no=-version_no WHERE node_id=?1 AND version_no<0 AND ?2"
                                : "UPDATE @versions SET version_no=-(version_no+1) WHERE node_id=?1 AND version_no>=?2") != 0) return -1;
            sqlite3_bind_int64(q, 1, e->node);
            sqlite3_bind_int64(q, 2, no);
            sqlite3_step(q);
            ended(f, q);
        }
        if (f->broken || ask(f, &q, "INSERT INTO @versions(node_id, version_no, hash, size, mtime_ns, first_seen_ms, first_job, looks) VALUES(?1,?2,?3,?4,?5,?6,?7,NULLIF(?8,0))") != 0) return -1;
        sqlite3_bind_int64(q, 1, e->node);
        sqlite3_bind_int64(q, 2, no);
        sqlite3_bind_text(q, 3, e->r.hash, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 4, e->r.size);
        sqlite3_bind_int64(q, 5, e->r.mtime_ns);
        sqlite3_bind_int64(q, 6, e->r.at_ms);
        sqlite3_bind_int64(q, 7, job);
        sqlite3_bind_int(q, 8, e->looks);
        if (sqlite3_step(q) == SQLITE_DONE) id = sqlite3_last_insert_rowid(f->cat->db);
        ended(f, q);
        if (f->broken || !id) return -1;
        e->version = id;
        if (e->seen) return entry_order(f, e, id);
        f->out->newer++;
    }
    /* As a backup writes it. The history: of the open database its triggers
     * write it; one that is taken in has none. */
    int main_db = strcmp(f->schema, "main") == 0, marked = stays_marked(f, e->node, e->at);
    if (marked < 0) return -1;
    if (!main_db) {
        if (ask(f, &q, "INSERT INTO @past(node_id, from_job, to_job, state, version_id, mtime_ns, btime_ns)"
                       " SELECT id, since, ?2, " BD_SQL_STATE("") ", current_version_id, mtime_ns, btime_ns"
                       " FROM @nodes WHERE id=?1 AND since<?2") != 0) return -1;
        sqlite3_bind_int64(q, 1, e->node);
        sqlite3_bind_int64(q, 2, job);
        sqlite3_step(q);
        ended(f, q);
    }
#define READ_AGAIN_ROW "UPDATE @nodes SET size=?3, mtime_ns=?4, current_version_id=?5, unread=CASE WHEN ?6 THEN unread ELSE 0 END, cloud=CASE WHEN ?6 THEN cloud ELSE 0 END, ctime_ns=" BD_STR(BD_CTIME_READ_AGAIN)
    if (f->broken || ask(f, &q, main_db ? READ_AGAIN_ROW " WHERE id=?1 AND ?2" : READ_AGAIN_ROW ", since=?2 WHERE id=?1") != 0) return -1;
#undef READ_AGAIN_ROW
    sqlite3_bind_int64(q, 1, e->node);
    sqlite3_bind_int64(q, 2, job);
    sqlite3_bind_int64(q, 3, e->r.size);
    sqlite3_bind_int64(q, 4, e->r.mtime_ns);
    sqlite3_bind_int64(q, 5, id);
    sqlite3_bind_int(q, 6, marked);
    int64_t as = f->cat->job_as;
    if (main_db) bd_history_as(f->cat, job);
    sqlite3_step(q);
    bd_history_as(f->cat, as);
    ended(f, q);
    return f->broken ? -1 : 0;
}

/* Whether what the backups read again is still what each file held last. */
static int entries_judge(finder *f)
{
    if (f->cat->reading && strcmp(f->schema, "main") == 0) return 0; /* nor are they recorded */
    for (size_t i = f->n_e; i-- > 0;) {
        entry *e = &f->e[i];
        if (!e->node || e->apart || (!e->have && !goes_on(f, e))) continue;
        if ((e->seen = bd_seen_since(f->cat, f->schema, e->node, e->at)) < 0) return -1;
    }
    return f->broken ? -1 : 0;
}

/* The file's version with these contents, when a good copy of it is there. */
static int64_t entry_there(finder *f, const entry *e)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    int ok = 0;
    if (ask(f, &q, "SELECT v.id, EXISTS(SELECT 1 FROM @copies c WHERE c.version_id=v.id AND c.media_id=?2 AND c.state='ok') FROM @versions v WHERE v.node_id=?1 AND v.hash=?3") != 0) return -1;
    sqlite3_bind_int64(q, 1, e->node);
    sqlite3_bind_int64(q, 2, f->media_id);
    sqlite3_bind_text(q, 3, e->r.hash, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        id = sqlite3_column_int64(q, 0);
        ok = sqlite3_column_int(q, 1);
    }
    ended(f, q);
    /* ... or was taken just now. */
    for (size_t i = id && !ok ? versions_of(f, e->node) : f->n_v; i < f->n_v && f->v[i].node == e->node && !ok; i++) ok = f->v[i].id == id && f->v[i].row == 'T';
    for (size_t i = 0; i < f->n_e && id && !ok; i++) ok = f->e[i].have && f->e[i].version == id;
    return ok ? id : 0;
}

/* What the backups read again, in the order they did. An entry that no file
 * taken now has: contents known before, with a good copy there, that the file
 * had again. */
static int entries_record(finder *f)
{
    if (f->cat->reading && strcmp(f->schema, "main") == 0) return 0;
    for (size_t i = 0; i < f->n_e; i++) {
        entry *e = &f->e[i];
        if (!e->node || e->apart) continue;
        if (!e->have && ((e->version = entry_there(f, e)) <= 0 || !goes_on(f, e))) {
            if (e->version < 0) return -1;
            continue;
        }
        if (entry_version(f, e) != 0) return -1;
    }
    for (size_t k = 0; k < f->n_t; k++)
        if (f->t[k].entry) f->t[k].version = f->e[f->t[k].entry - 1].version;
    return f->broken ? -1 : 0;
}

static int record(finder *f)
{
    if (!f->n_t && !f->n_e) return 0;
    if (f->broken || entries_judge(f) != 0) return -1;
    if (f->n_t) names_give(f);
    if (f->broken) return -1;
    if (f->n_t && names_last(f) != 0) {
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
    if (!rc) rc = entries_record(f);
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
        f->out->unread += !t->read_back;
        f->out->back_moved += t->moved;
        if (t->back && !f->out->back++) {
            char *name = file_named(f, t->node);
            snprintf(f->out->back_one, sizeof(f->out->back_one), "%s", name ? name : "");
            free(name);
        }
    }
    sqlite3_finalize(left);
    sqlite3_finalize(u);
    if (own >= 0 && bd_txn_end(f->cat, own, rc == 0) != 0) rc = -1;
    if (rc) f->out->taken = f->out->taken_bytes = f->out->newer = f->out->unread = f->out->back = f->out->back_moved = 0;
    return rc;
}

/* ---- all of it -------------------------------------------------------------- */

static int drive_read(finder *f)
{
    sqlite3_stmt *q;
    int there = 0;
    if (ask(f, &q, "SELECT encrypted, hide_names, substr(uuid,1,36), secondary FROM @media WHERE id=?1") != 0) return -1;
    sqlite3_bind_int64(q, 1, f->media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        there = 1;
        f->encrypted = sqlite3_column_int(q, 0) != 0;
        f->hide = f->encrypted && sqlite3_column_int(q, 1);
        f->hands_off = sqlite3_column_int(q, 3) == BD_OTHER_DISK;
        if (f->hide && f->key) bd_names_key(f->key, (const char *)sqlite3_column_text(q, 2), f->names);
    }
    ended(f, q);
    return there ? 0 : -1;
}

/* Those that match nothing, for bd_unlisted_keep. A file that the copy taken
 * in knows may be none of here, as no drive has its contents: that one was
 * asked first. */
static int unknown_note(finder *f)
{
    sqlite3_stmt *q;
    int64_t before = f->cat->changes;
    int rc = bd_exec(f->cat, "CREATE TEMP TABLE IF NOT EXISTS unlisted_found(path TEXT, size INTEGER, file TEXT, mtime_ns INTEGER);"
                             " CREATE TEMP TABLE IF NOT EXISTS unlisted_theirs(path TEXT PRIMARY KEY, file TEXT); DELETE FROM temp.unlisted_found");
    int theirs = strcmp(f->schema, "main") != 0;
    if (!rc && theirs) rc = bd_exec(f->cat, "DELETE FROM temp.unlisted_theirs");
    if (!rc && f->n_u) {
        int own = bd_txn_begin(f->cat);
        if (sqlite3_prepare_v2(f->cat->db, "INSERT INTO temp.unlisted_found VALUES(?1,?2,?3,?4)", -1, &q, NULL) != SQLITE_OK) rc = -1;
        for (size_t i = 0; i < f->n_u && !rc; i++) {
            sqlite3_reset(q);
            sqlite3_bind_text(q, 1, f->u[i].rel, -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 2, f->u[i].size);
            sqlite3_bind_text(q, 3, f->u[i].file ? f->u[i].file : "", -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 4, f->u[i].mtime_ns);
            if (sqlite3_step(q) != SQLITE_DONE) rc = -1;
        }
        sqlite3_finalize(q);
        if (!rc)
            rc = bd_exec(f->cat, theirs ? "INSERT OR IGNORE INTO temp.unlisted_theirs SELECT path, file FROM temp.unlisted_found WHERE file<>''"
                                        : "UPDATE temp.unlisted_found SET file=COALESCE((SELECT t.file FROM temp.unlisted_theirs t WHERE t.path=unlisted_found.path),"
                                          "(SELECT u.file FROM main.unlisted_files u WHERE u.path_on_media=unlisted_found.path),'') WHERE file=''");
        if (own >= 0 && bd_txn_end(f->cat, own, rc == 0) != 0) rc = -1;
    }
    bd_catalog_noted(f->cat, before);
    return rc;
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
    f.light = cat->look_light && strcmp(schema, "main") == 0;
    f.fresh = strcmp(schema, "main") != 0 || cat->recovering;
    out->media_id = media_id;
    snprintf(out->folder, sizeof(out->folder), "%s", dir);
    if (bd_stat(dir, &st) != 0 || !st.is_dir) return BD_ERR_NOT_FOUND;
    if (drive_read(&f) != 0) return bd_fail_db(cat, "look for the drive");
    f.no_case = one_case(dir);
    known_read(&f);
    if (!f.broken && bd_walk_folders(dir, NULL, folder_cb, &f) != 0) f.broken = 1;
    if (!f.broken && f.n_s && f.hide && !f.key) out->locked = (int64_t)f.n_s;
    else if (!f.broken) {
        entries_read(&f);
        if (!f.broken) entries_places(&f);
    }
    if (!f.broken && (f.n_s || f.n_e) && !(f.hide && !f.key)) {
        bd_db_lock(cat);
        versions_read(&f);
        late_pick(&f);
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
    if (s == BD_OK && unknown_note(&f) != 0) s = bd_fail_db(cat, "note the files on the drive that are no version of a file");
    for (size_t i = 0; i < f.n_s; i++) free(f.s[i].rel);
    for (size_t i = 0; i < f.n_t; i++) free(f.t[i].rel);
    for (size_t i = 0; i < f.n_u; i++) {
        free(f.u[i].rel);
        free(f.u[i].file);
    }
    for (size_t i = 0; i < f.n_e; i++) {
        free(f.e[i].r.source);
        free(f.e[i].r.rel);
    }
    free(f.u);
    free(f.e);
    free(f.e_sizes);
    free(f.by_hash);
    free(f.jobs);
    free(f.given);
    free(f.s);
    free(f.t);
    free(f.known);
    free(f.gone);
    free(f.odd);
    free(f.v);
    free(f.by_size);
    free(f.spots);
    free(f.places);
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

static void files_drop(bd_catalog *cat, int64_t media_id)
{
    char sql[96];
    snprintf(sql, sizeof(sql), "DELETE FROM unlisted_files WHERE media_id=%lld", (long long)media_id);
    bd_exec(cat, sql);
}

/* unlisted:<drive> = "<files>\t<bytes>\t<folder>\t<one of them>" */
void bd_unlisted_keep(bd_catalog *cat, int64_t media_id, const bd_unlisted *u)
{
    char key[48], was[2400] = "", now[2400];
    key_of(key, "unlisted", media_id);
    int is = bd_setting_get(cat, key, was, sizeof(was));
    snprintf(now, sizeof(now), "%lld\t%lld\t%s\t%s", (long long)u->unknown, (long long)u->unknown_bytes, u->folder, u->example);
    if (!u->unknown || same_as_seen(cat, media_id, u)) {
        if (!is) goto apart;
        bd_setting_del(cat, key);
        files_drop(cat, media_id);
    } else if (!is || strcmp(was, now) != 0) {
        bd_setting_set(cat, key, now);
        files_drop(cat, media_id);
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "INSERT INTO unlisted_files(media_id, path_on_media, size, mtime_ns, file) SELECT ?1, path, size, mtime_ns, file FROM temp.unlisted_found ORDER BY file='', file, path", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, media_id);
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
    }
apart:
    key_of(key, "unlisted_apart", media_id);
    is = bd_setting_get(cat, key, now, sizeof(now));
    if (u->apart && !is) bd_setting_set(cat, key, "1");
    else if (!u->apart && is) bd_setting_del(cat, key);
}

int bd_unlisted_apart(bd_catalog *cat, int64_t media_id)
{
    char key[48], v[8];
    key_of(key, "unlisted_apart", media_id);
    return bd_setting_get(cat, key, v, sizeof(v));
}

bd_status bd_list_unlisted(bd_catalog *cat, int64_t media_id, bd_unlisted_file_fn fn, void *ctx)
{
    sqlite3_stmt *q;
    int rc = SQLITE_ROW;
    if (sqlite3_prepare_v2(cat->db, "SELECT path_on_media, size, file FROM unlisted_files WHERE media_id=? ORDER BY rowid", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files on the drive that are no version of a file");
    sqlite3_bind_int64(q, 1, media_id);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW)
        if (fn(ctx, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1), (const char *)sqlite3_column_text(q, 2)) != 0) break;
    sqlite3_finalize(q);
    return rc == SQLITE_ROW || rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "list the files on the drive that are no version of a file");
}

int bd_unlisted_newer(bd_catalog *cat, int64_t media_id, int64_t source_id, const char *rel)
{
    sqlite3_stmt *q;
    int is = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM unlisted_files u JOIN sources s ON substr(u.file,1,length(s.name)+1)=s.name||'/' WHERE u.media_id=?1 AND (?2=0 OR s.id=?2)"
                                    " AND (?3='' OR substr(u.file,length(s.name)+2)=?3 OR substr(u.file,length(s.name)+2,length(?3)+1)=?3||'/')"
                                    " AND NOT EXISTS(SELECT 1 FROM nodes n JOIN versions v ON v.id=" BD_SQL_RESTORE_VERSION("n")
                                    "  WHERE n.source_id=s.id AND n.rel_path=substr(u.file,length(s.name)+2)"
                                    /* What it held until the last backup began, that one saw, if it wrote the copy. */
                                    "  AND u.mtime_ns/1000000<=2000+MAX(v.mtime_ns/1000000, COALESCE((SELECT MIN(MAX(c.written_ms), (SELECT MAX(j.started_ms) FROM jobs j WHERE j.kind='backup')) FROM copies c WHERE c.version_id=v.id AND c.state='ok'),0))))",
                           -1, &q, NULL) != SQLITE_OK) return 1;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, source_id);
    sqlite3_bind_text(q, 3, rel ? rel : "", -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) is = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return is;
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
                        " DELETE FROM settings WHERE key GLOB 'unlisted:*'; DELETE FROM unlisted_files") == 0 ? BD_OK : bd_fail_db(cat, "note that the files are dealt with");
}

static void look_at(bd_catalog *cat, int64_t media_id, int all, bd_log_fn log, void *log_ctx)
{
    bd_unlisted u;
    int due = cat && cat->db && bd_unlisted_due(cat, media_id);
    if (!cat || !cat->db || cat->jobs_open || !sqlite3_get_autocommit(cat->db) || !(due || all || cat->strays_of == media_id || bd_gone_due(cat, media_id)) || bd_media_hit(cat, media_id) ||
        bd_media_suspect(cat, media_id, NULL, NULL) || bd_media_copy_not_held(cat, media_id)) /* that is taken in first */
        return;
    char *root = bd_connected_root(cat, media_id), *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    char *label = bd_media_label_of(cat, media_id);
    bd_looked_begin(cat);
    cat->look_light = !due;
    if (dir && bd_unlisted_find(cat, "main", media_id, dir, cat->have_key ? cat->key : NULL, &u) == BD_OK) {
        /* Those that were marked missing or damaged here are no news to the list. */
        int64_t fresh = u.taken - u.back, same = u.back - u.back_moved;
        if (u.back_moved)
            bd_logf(log, log_ctx, u.back_moved == 1 ? "%lld copy marked missing is on \"%s\" under another name, and whole: it counts again"
                                                    : "%lld copies marked missing are on \"%s\" under other names, and whole: they count again",
                    (long long)u.back_moved, label ? label : "?");
        if (same == 1 && u.back == 1) bd_logf(log, log_ctx, "the copy is there again as it was, so it counts again: %s", u.back_one);
        else if (same) bd_logf(log, log_ctx, "%lld copies marked missing are there again as they were, so they count again", (long long)same);
        if (fresh == 1)
            bd_logf(log, log_ctx, due ? "1 whole file on \"%s\" was not in this database's list, as a backup to it was cut off: it counts as backed up now"
                                      : "1 whole file on \"%s\" was not in this database's list, as when files are copied there by hand: it is in it now", label ? label : "?");
        else if (fresh)
            bd_logf(log, log_ctx, due ? "%lld whole files on \"%s\" were not in this database's list, as a backup to it was cut off: they count as backed up now"
                                      : "%lld whole files on \"%s\" were not in this database's list, as when files are copied there by hand: they are in it now",
                    (long long)fresh, label ? label : "?");
        if (u.unread == 1)
            bd_logf(log, log_ctx, "1 file of them was not read yet, and a drive can lose what it was sent last when the power goes: read it back (verify --unread) to be sure");
        else if (u.unread)
            bd_logf(log, log_ctx, "%lld files of them were not read yet, and a drive can lose what it was sent last when the power goes: read them back (verify --unread) to be sure",
                    (long long)u.unread);
        if (u.temps == 1)
            bd_logf(log, log_ctx, "1 file on \"%s\" still has the temp name a backup that was cut off gave it, and may be a whole copy: the next backup, check or restore looks",
                    label ? label : "?");
        else if (u.temps)
            bd_logf(log, log_ctx, "%lld files on \"%s\" still have the temp names a backup that was cut off gave them, and may be whole copies: the next backup, check or restore looks",
                    (long long)u.temps, label ? label : "?");
        if (u.whole && bd_media_present(cat, media_id)) {
            bd_unlisted_keep(cat, media_id, &u);
            bd_unlisted_due_set(cat, media_id, 0);
            bd_gone_looked(cat, media_id);
            bd_strays_looked(cat, media_id, u.taken);
        }
    }
    cat->look_light = 0;
    if (cat->look_unlisted == media_id) cat->look_unlisted = 0;
    bd_looked_end(cat);
    free(label);
    free(dir);
    free(root);
}

void bd_unlisted_look(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    look_at(cat, media_id, 0, log, log_ctx);
}

void bd_unlisted_checked(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    bd_gone_note(cat);
    look_at(cat, media_id, 1, log, log_ctx);
    bd_disk_note_known(cat, media_id);
}

void bd_unlisted_before_removal(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    if (cat->read_only || cat->reading) return;
    bd_unlisted_due_set(cat, media_id, 1);
    bd_unlisted_look(cat, media_id, log, log_ctx);
}

/* ---- leftovers that are whole ------------------------------------------------ */

struct bd_whole_temps {
    bd_catalog *cat;
    int64_t media_id;
    char *dir;
    int state;  /* 0 nothing read yet; 1 read; 2 cannot be told: each is spared */
    int encrypted;
    struct sized { int64_t size, version; } *v; /* the versions with no good copy there, by size */
    size_t n, cap;
    bd_rereads again;
};

static int by_sized(const void *a, const void *b)
{
    const struct sized *x = a, *y = b;
    return x->size != y->size ? (x->size < y->size ? -1 : 1) : x->version < y->version ? -1 : x->version > y->version;
}

bd_whole_temps *bd_whole_temps_open(bd_catalog *cat, int64_t media_id, const char *dir)
{
    bd_whole_temps *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->cat = cat;
    w->media_id = media_id;
    w->dir = bd_strdup(dir);
    return w;
}

static void whole_read(bd_whole_temps *w)
{
    bd_catalog *cat = w->cat;
    sqlite3_stmt *q;
    int rc = SQLITE_ERROR;
    w->state = 2;
    if (!w->dir || bd_media_hit(cat, w->media_id) || bd_media_suspect(cat, w->media_id, NULL, NULL) || bd_media_copy_not_held(cat, w->media_id)) return;
    w->encrypted = bd_media_encrypted(cat, w->media_id);
    if (sqlite3_prepare_v2(cat->db, "SELECT v.size, v.id FROM versions v WHERE NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=?1 AND c.state='ok')", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, w->media_id);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (more((void **)&w->v, w->n, &w->cap, sizeof(*w->v)) != 0) break;
        w->v[w->n++] = (struct sized){sqlite3_column_int64(q, 0), sqlite3_column_int64(q, 1)};
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE || bd_rereads_read(w->dir, cat->have_key ? cat->key : NULL, &w->again) != 0 || w->again.locked) return;
    if (w->n) qsort(w->v, w->n, sizeof(*w->v), by_sized);
    w->state = 1;
}

/* The first version whose copy has this size, sealed or not; n none. */
static size_t whole_sized(const bd_whole_temps *w, int64_t size, int sealed)
{
    size_t lo = 0, hi = w->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if ((sealed ? (int64_t)bd_sealed_size((size_t)w->v[mid].size) : w->v[mid].size) < size) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

int bd_whole_temp(bd_whole_temps *w, const char *rel, int64_t size)
{
    if (!w) return 1;
    if (!w->state) whole_read(w);
    if (w->state == 2) return 1;
    bd_catalog *cat = w->cat;
    int spare = 0;
    for (int sealed = w->encrypted; sealed < 2 && !spare; sealed++) {
        size_t from = whole_sized(w, size, sealed);
        int fits = from < w->n && (sealed ? (int64_t)bd_sealed_size((size_t)w->v[from].size) : w->v[from].size) == size;
        for (size_t i = 0; i < w->again.n && !fits; i++)
            fits = (sealed ? (int64_t)bd_sealed_size((size_t)w->again.v[i].size) : w->again.v[i].size) == size;
        if (!fits) continue;
        if (!size) return 0; /* nothing is in it */
        if (sealed && !cat->have_key) return 1;
        char hash[BD_HASH_HEX_LEN + 1], *path = bd_path_join(w->dir, rel);
        int rc = path ? bd_hash_copy_fresh(path, sealed ? cat->key : NULL, hash, NULL) : -1;
        free(path);
        if (rc == -3) continue; /* cut short */
        if (rc != 0) return 1;
        for (size_t i = 0; i < w->again.n && !spare; i++) spare = strcmp(w->again.v[i].hash, hash) == 0;
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM versions WHERE id=?1 AND hash=?2", -1, &q, NULL) != SQLITE_OK) return 1;
        for (size_t i = from; i < w->n && !spare && (sealed ? (int64_t)bd_sealed_size((size_t)w->v[i].size) : w->v[i].size) == size; i++) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, w->v[i].version);
            sqlite3_bind_text(q, 2, hash, -1, SQLITE_STATIC);
            spare = sqlite3_step(q) == SQLITE_ROW;
        }
        sqlite3_finalize(q);
    }
    return spare;
}

void bd_whole_temps_close(bd_whole_temps *w)
{
    if (!w) return;
    bd_rereads_free(&w->again);
    free(w->v);
    free(w->dir);
    free(w);
}

void bd_unlisted_look_all(bd_catalog *cat, bd_log_fn log, void *log_ctx)
{
    int64_t ids[64];
    int n = 0;
    sqlite3_stmt *q;
    if (!cat || !cat->db || cat->jobs_open || sqlite3_prepare_v2(cat->db, "SELECT media_id FROM temp.connected ORDER BY media_id", -1, &q, NULL) != SQLITE_OK) return;
    while (n < 64 && sqlite3_step(q) == SQLITE_ROW) ids[n++] = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    bd_gone_note(cat);
    for (int i = 0; i < n; i++) {
        bd_unlisted_look(cat, ids[i], log, log_ctx);
        bd_disk_note_known(cat, ids[i]);
    }
}
