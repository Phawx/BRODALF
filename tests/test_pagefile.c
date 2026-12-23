/* The database used in place (src/pagefile.c), its headers (src/dbheader.c)
 * and its cipher (src/fastseal.c).
 *
 * Under pagefile.c lies, instead of the system's own layer of SQLite, a
 * recorder that hands everything on to it: it can refuse any single write,
 * flush or opening, and it writes down what is written and flushed. From
 * that record the files are made as a power cut at any point could have left
 * them (writes since the last flush done, not done, or done in part, in any
 * mix; names not yet there or still there), and the database must open with
 * the state of a whole commit, none that had returned missing.
 *
 *   test_pagefile                 all tests, in a folder of its own
 *   test_pagefile -n PART         one part (names below)
 *   BRODALF_PAGEFILE_STEP=1       at every write, not every fifth; _SEED=N other mixes;
 *   _DIR=PATH where (else the temp folder)
 *   test_pagefile bench DIR [MB]  times (not a test)
 *   test_pagefile try PATH ro|rw  opens PATH: exit code is bd_pf_open's */
#include "blake3.h"
#include "dbheader.h"
#include "fastseal.h"
#include "internal.h"
#include "monocypher.h"
#include "pagefile.h"
#include "platform.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#include <windows.h>
static double now(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
#include <time.h>
static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
#endif

static int g_failed, g_checks;
static char g_at[256];
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(c)) {                                                                                                    \
            if (g_failed++ < 40) {                                                                                     \
                printf("FAILED %s:%d [%s] %s: ", __FILE__, __LINE__, g_at, #c);                                         \
                printf(__VA_ARGS__);                                                                                   \
                printf("\n");                                                                                          \
                fflush(stdout);                                                                                        \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

static uint64_t g_rnd = 88172645463325252ull;
static uint32_t rnd(uint32_t n)
{
    g_rnd ^= g_rnd << 13;
    g_rnd ^= g_rnd >> 7;
    g_rnd ^= g_rnd << 17;
    return n ? (uint32_t)((g_rnd >> 16) % n) : 0;
}

/* ---- Files as bytes ------------------------------------------------------ */

typedef struct {
    int there;
    uint8_t *b;
    size_t n, cap;
} image;

static void img_size(image *i, size_t n)
{
    if (n > i->cap) {
        size_t cap = i->cap ? i->cap : 65536;
        while (cap < n) cap *= 2;
        i->b = realloc(i->b, cap);
        i->cap = cap;
    }
    if (n > i->n) memset(i->b + i->n, 0, n - i->n);
    i->n = n;
}
static void img_copy(image *to, const image *from)
{
    to->n = 0;
    img_size(to, from->n);
    if (from->n) memcpy(to->b, from->b, from->n);
    to->there = from->there;
}
static void img_free(image *i)
{
    free(i->b);
    memset(i, 0, sizeof(*i));
}
static void img_load(image *i, const char *path)
{
    i->n = 0;
    FILE *f = bd_fopen_own(path);
    i->there = f != NULL;
    if (!f) return;
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        size_t at = i->n;
        img_size(i, at + n);
        memcpy(i->b + at, buf, n);
    }
    fclose(f);
}
static void img_store(const image *i, const char *path)
{
    if (!i->there) {
        bd_stat_t st;
        if (bd_stat_ex(path, &st) == 0) bd_remove(path);
        return;
    }
    FILE *f = bd_fopen(path, "wb");
    if (!f || (i->n && fwrite(i->b, 1, i->n, f) != i->n)) printf("cannot write %s\n", path);
    if (f) fclose(f);
}

/* ---- The recorder ---------------------------------------------------------- */

enum { OP_MAKE, OP_WRITE, OP_CUT, OP_SYNC, OP_DELETE };
typedef struct {
    int op, file; /* 0 the database, 1 its log */
    int64_t off;
    size_t n;
    uint8_t *data;
    int lost; /* a flush that failed took it: no later one brings it to the disk */
} rec_op;
static rec_op *g_op;
static int g_ops, g_op_cap, g_recording;
static int g_calls, g_fail_at = -1, g_fail_on; /* the call to refuse; and all after it */
static int g_wrote, g_opened_rw;
static int g_die_in, g_dead;   /* operations until the program is no more; it is */
static int g_bad_flush;        /* the next flush fails, and what it was for may be lost for good */
static sqlite3_vfs g_rec, *g_real;

typedef struct {
    sqlite3_file base;
    int file;
    sqlite3_file *real;
} rec_file;
#define REC_ROOM ((sizeof(rec_file) + 15) & ~(size_t)15)

static void note(int op, int file, int64_t off, const void *data, size_t n)
{
    g_wrote++;
    if (!g_recording) return;
    if (g_ops == g_op_cap) g_op = realloc(g_op, sizeof(*g_op) * (size_t)(g_op_cap = g_op_cap ? g_op_cap * 2 : 1024));
    rec_op *o = &g_op[g_ops++];
    o->op = op;
    o->file = file;
    o->off = off;
    o->n = n;
    o->data = NULL;
    o->lost = 0;
    if (data) {
        o->data = malloc(n ? n : 1);
        memcpy(o->data, data, n);
    }
    if (g_die_in && --g_die_in == 0) g_dead = 1;
}
static void record_clear(void)
{
    for (int i = 0; i < g_ops; i++) free(g_op[i].data);
    g_ops = 0;
}
static int refuse(void)
{
    if (g_dead) return 1;
    int c = g_calls++;
    return g_fail_at >= 0 && (c == g_fail_at || (g_fail_on && c > g_fail_at));
}

static sqlite3_file *real_of(sqlite3_file *f) { return ((rec_file *)f)->real; }
static int r_close(sqlite3_file *f) { return real_of(f)->pMethods->xClose(real_of(f)); }
static int r_read(sqlite3_file *f, void *b, int n, sqlite3_int64 at) { return real_of(f)->pMethods->xRead(real_of(f), b, n, at); }
static int r_write(sqlite3_file *f, const void *b, int n, sqlite3_int64 at)
{
    rec_file *r = (rec_file *)f;
    if (g_dead) return SQLITE_IOERR_WRITE;
    if (refuse()) { /* some of it may have been done */
        int part = (int)rnd((uint32_t)n / 512 + 1) * 512;
        if (part && real_of(f)->pMethods->xWrite(real_of(f), b, part, at) == SQLITE_OK) note(OP_WRITE, r->file, at, b, (size_t)part);
        return rnd(2) ? SQLITE_FULL : SQLITE_IOERR_WRITE;
    }
    int rc = real_of(f)->pMethods->xWrite(real_of(f), b, n, at);
    if (rc == SQLITE_OK) note(OP_WRITE, r->file, at, b, (size_t)n);
    return rc;
}
static int r_truncate(sqlite3_file *f, sqlite3_int64 n)
{
    if (refuse()) return SQLITE_IOERR_TRUNCATE;
    int rc = real_of(f)->pMethods->xTruncate(real_of(f), n);
    if (rc == SQLITE_OK) note(OP_CUT, ((rec_file *)f)->file, n, NULL, 0);
    return rc;
}
static int g_real_flush = 1;
static int r_sync(sqlite3_file *f, int flags)
{
    if (refuse()) return SQLITE_IOERR_FSYNC;
    if (g_bad_flush) {
        int file = ((rec_file *)f)->file;
        g_bad_flush = 0;
        for (int i = g_ops; i-- > 0 && !(g_op[i].file == file && g_op[i].op == OP_SYNC);)
            if (g_op[i].file == file && g_op[i].op == OP_WRITE && rnd(2)) g_op[i].lost = 1;
        return SQLITE_IOERR_FSYNC;
    }
    int rc = g_real_flush ? real_of(f)->pMethods->xSync(real_of(f), flags) : SQLITE_OK;
    if (rc == SQLITE_OK) note(OP_SYNC, ((rec_file *)f)->file, 0, NULL, 0);
    return rc;
}
static int r_size(sqlite3_file *f, sqlite3_int64 *n) { return real_of(f)->pMethods->xFileSize(real_of(f), n); }
static int r_lock(sqlite3_file *f, int l) { return real_of(f)->pMethods->xLock(real_of(f), l); }
static int r_unlock(sqlite3_file *f, int l) { return real_of(f)->pMethods->xUnlock(real_of(f), l); }
static int r_reserved(sqlite3_file *f, int *out) { return real_of(f)->pMethods->xCheckReservedLock(real_of(f), out); }
static int r_control(sqlite3_file *f, int op, void *a) { return real_of(f)->pMethods->xFileControl(real_of(f), op, a); }
static int r_sector(sqlite3_file *f) { return real_of(f)->pMethods->xSectorSize(real_of(f)); }
static int r_device(sqlite3_file *f) { return real_of(f)->pMethods->xDeviceCharacteristics(real_of(f)); }
static const sqlite3_io_methods r_methods = {1, r_close, r_read, r_write, r_truncate, r_sync, r_size, r_lock, r_unlock, r_reserved,
                                             r_control, r_sector, r_device, NULL, NULL, NULL, NULL, NULL, NULL};

static int r_open(sqlite3_vfs *v, sqlite3_filename name, sqlite3_file *file, int flags, int *out)
{
    (void)v;
    rec_file *r = (rec_file *)file;
    memset(r, 0, sizeof(*r));
    r->real = (sqlite3_file *)((char *)file + REC_ROOM);
    r->file = !name ? 2 : (flags & SQLITE_OPEN_WAL) != 0; /* 2 a temporary file */
    int make = 0;
    if (name) {
        int there = 0;
        g_real->xAccess(g_real, name, SQLITE_ACCESS_EXISTS, &there);
        make = !there && (flags & SQLITE_OPEN_CREATE);
        if (flags & SQLITE_OPEN_READWRITE) g_opened_rw++;
        if (make && refuse()) return SQLITE_CANTOPEN;
    }
    int rc = g_real->xOpen(g_real, name, r->real, flags, out);
    if (rc == SQLITE_OK) {
        file->pMethods = &r_methods;
        if (make) note(OP_MAKE, r->file, 0, NULL, 0);
    }
    return rc;
}
static int r_delete(sqlite3_vfs *v, const char *name, int sync)
{
    (void)v;
    if (refuse()) return SQLITE_IOERR_DELETE;
    int rc = g_real->xDelete(g_real, name, sync);
    size_t n = strlen(name);
    if (rc == SQLITE_OK) note(OP_DELETE, n > 4 && !strcmp(name + n - 4, "-wal"), 0, NULL, 0);
    return rc;
}
static int r_access(sqlite3_vfs *v, const char *n, int f, int *o) { (void)v; return g_real->xAccess(g_real, n, f, o); }
static int r_full(sqlite3_vfs *v, const char *p, int n, char *o) { (void)v; return g_real->xFullPathname(g_real, p, n, o); }
static int r_random(sqlite3_vfs *v, int n, char *o) { (void)v; return g_real->xRandomness(g_real, n, o); }
static int r_sleep(sqlite3_vfs *v, int us) { (void)v; return g_real->xSleep(g_real, us); }
static int r_time(sqlite3_vfs *v, double *o) { (void)v; return g_real->xCurrentTime(g_real, o); }
static int r_error(sqlite3_vfs *v, int n, char *o) { (void)v; return g_real->xGetLastError(g_real, n, o); }
static int r_time64(sqlite3_vfs *v, sqlite3_int64 *o) { (void)v; return g_real->xCurrentTimeInt64(g_real, o); }

static void recorder_begin(void)
{
    sqlite3_initialize();
    g_real = sqlite3_vfs_find("win32-longpath");
    if (!g_real) g_real = sqlite3_vfs_find(NULL);
    g_rec = *g_real;
    g_rec.iVersion = 2;
    g_rec.pNext = NULL;
    g_rec.zName = "recorder";
    g_rec.szOsFile = (int)REC_ROOM + g_real->szOsFile;
    g_rec.xOpen = r_open;
    g_rec.xDelete = r_delete;
    g_rec.xAccess = r_access;
    g_rec.xFullPathname = r_full;
    g_rec.xRandomness = r_random;
    g_rec.xSleep = r_sleep;
    g_rec.xCurrentTime = r_time;
    g_rec.xGetLastError = r_error;
    g_rec.xCurrentTimeInt64 = r_time64;
    sqlite3_vfs_register(&g_rec, 1);
}

/* ---- What the database holds -------------------------------------------------- */

static char g_dir[1024];
static uint8_t g_key[32], g_key2[32];

static const char *in_dir(const char *name) /* the same name gives the same string */
{
    static char *p[64];
    static int n;
    char r[1200];
    snprintf(r, sizeof(r), "%s%c%s", g_dir, BD_SEP, name);
    for (int i = 0; i < n; i++)
        if (!strcmp(p[i], r)) return p[i];
    p[n] = malloc(strlen(r) + 1);
    return strcpy(p[n++], r);
}
static void gone(const char *path)
{
    bd_stat_t st;
    char w[1300];
    if (bd_stat_ex(path, &st) == 0) bd_remove(path);
    snprintf(w, sizeof(w), "%s-wal", path);
    if (bd_stat_ex(w, &st) == 0) bd_remove(w);
    /* Logs of another file: what the bytes of an old one, lying where a new
     * one was to come, look like. */
    for (int i = 1; i < 1000; i++) {
        snprintf(w, sizeof(w), "%s-wal-unused-%d", path, i);
        if (bd_stat_ex(w, &st) != 0) break;
        bd_remove(w);
    }
}

static void header_for(bd_dbheader *h, int enc)
{
    memset(h, 0, sizeof(*h));
    h->flags = enc ? BD_DBH_ENCRYPTED : 0;
    memset(h->catalog_id, 0xca, 16);
    memset(h->save_id, 1, 16);
    memset(h->line_id, 0x11, 16);
    h->number = 1;
    h->saved_ms = 1700000000000ll;
    if (enc) memset(h->key_block, 0x5b, 96);
}

static int sql(bd_pf *pf, const char *s) { return sqlite3_exec(bd_pf_db(pf), s, NULL, NULL, NULL); }
static int64_t number(bd_pf *pf, const char *s, int *rc)
{
    sqlite3_stmt *q;
    int64_t v = -1;
    int r = sqlite3_prepare_v2(bd_pf_db(pf), s, -1, &q, NULL);
    if (r == SQLITE_OK && (r = sqlite3_step(q)) == SQLITE_ROW) v = sqlite3_column_int64(q, 0), r = SQLITE_OK;
    else if (r == SQLITE_DONE) r = SQLITE_OK;
    int f = sqlite3_finalize(q);
    if (rc) *rc = r != SQLITE_OK ? r : f;
    return v;
}
/* All rows, through SQLite, into 16 bytes. 0 or SQLite's code. */
static int digest(bd_pf *pf, uint8_t out[16])
{
    sqlite3_stmt *q;
    blake3_hasher h;
    blake3_hasher_init(&h);
    int rc = sqlite3_prepare_v2(bd_pf_db(pf), "SELECT id, n, body FROM t ORDER BY id", -1, &q, NULL);
    if (rc != SQLITE_OK) return rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t v[2] = {sqlite3_column_int64(q, 0), sqlite3_column_int64(q, 1)};
        blake3_hasher_update(&h, v, sizeof(v));
        blake3_hasher_update(&h, sqlite3_column_blob(q, 2), (size_t)sqlite3_column_bytes(q, 2));
    }
    int f = sqlite3_finalize(q);
    blake3_hasher_finalize(&h, out, 16);
    return rc == SQLITE_DONE ? f : rc;
}

enum { MAX_COMMITS = 4000 };
static uint8_t g_digest[MAX_COMMITS][16];
static int g_begun[MAX_COMMITS], g_acked[MAX_COMMITS], g_commits; /* op numbers */

/* One change under number c; its state is known by g_digest[c]. A commit that
 * failed uses its number up. 0 done. */
static int change(bd_pf *pf, int kind)
{
    int c = g_commits;
    char s[900];
    int rc = sql(pf, "BEGIN IMMEDIATE");
    if (rc != SQLITE_OK) return rc;
    snprintf(s, sizeof(s), "UPDATE state SET c=%d;", c);
    rc = sql(pf, s);
    if (rc == SQLITE_OK) {
        if (kind == 1) snprintf(s, sizeof(s), "WITH RECURSIVE k(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM k WHERE i<120) INSERT INTO t(n, body) SELECT %d, randomblob(300+i) FROM k;", c);
        else if (kind == 2) snprintf(s, sizeof(s), "DELETE FROM t WHERE id%%3=%d;", c % 3);
        else if (kind == 4) snprintf(s, sizeof(s), "DELETE FROM t WHERE id%%7;");
        else if (kind == 3) snprintf(s, sizeof(s), "UPDATE t SET body=randomblob(length(body)), n=%d; UPDATE t SET n=n+1; UPDATE t SET body=randomblob(length(body));", c);
        else snprintf(s, sizeof(s), "INSERT INTO t(n, body) VALUES(%d, randomblob(200)); UPDATE t SET n=%d WHERE id=(SELECT max(id) FROM t)/2;", c, c);
        rc = sql(pf, s);
    }
    uint8_t d[16];
    if (rc == SQLITE_OK) rc = digest(pf, d);
    if (rc != SQLITE_OK) {
        sql(pf, "ROLLBACK");
        return rc;
    }
    memcpy(g_digest[c], d, 16);
    g_begun[c] = g_ops;
    g_commits++;
    rc = sql(pf, "COMMIT");
    if (rc != SQLITE_OK) {
        sql(pf, "ROLLBACK");
        g_acked[c] = -1;
        return rc;
    }
    g_acked[c] = g_ops;
    return 0;
}

static int make_db(const char *path, int enc, bd_pf **out)
{
    bd_dbheader h;
    bd_pf_report rep;
    header_for(&h, enc);
    gone(path);
    int rc = bd_pf_create(path, &h, enc ? g_key : NULL, &rep);
    CHECK(rc == 0, "create: %d %s", rc, rep.text);
    if (rc) return rc;
    rc = bd_pf_open(path, enc ? g_key : NULL, 0, out, &rep);
    CHECK(rc == 0, "open: %d %s", rc, rep.text);
    if (rc) return rc;
    g_commits = 0;
    CHECK(sql(*out, "CREATE TABLE state(c INTEGER); INSERT INTO state VALUES(-1); CREATE TABLE t(id INTEGER PRIMARY KEY, n INTEGER, body BLOB);"
                    "CREATE INDEX t_n ON t(n);") == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(*out)));
    return 0;
}

/* Opens path and says which commit it holds: >=0, or -1 - code. */
static int state_of(const char *path, int enc, int flags, bd_pf_report *rep, int whole)
{
    bd_pf *pf;
    bd_pf_report r;
    if (!rep) rep = &r;
    int code = bd_pf_open(path, enc ? g_key : NULL, flags, &pf, rep);
    if (code) return -1 - code;
    int rc, c = (int)number(pf, "SELECT c FROM state", &rc);
    uint8_t d[16];
    if (rc == SQLITE_OK) rc = digest(pf, d);
    if (rc == SQLITE_OK && whole) {
        sqlite3_stmt *q;
        rc = sqlite3_prepare_v2(bd_pf_db(pf), "PRAGMA integrity_check", -1, &q, NULL);
        int ok = rc == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(q, 0), "ok");
        rc = sqlite3_finalize(q);
        if (!ok) rc = SQLITE_CORRUPT; /* with damage noted, or this fails below */
    }
    if (rc != SQLITE_OK) {
        CHECK(bd_pf_damage(pf, rep), "SQLite code %d without damage noted", rc);
        c = -1 - BD_PF_DAMAGED;
    } else {
        CHECK(c >= 0 && c < g_commits && !memcmp(d, g_digest[c], 16), "wrong data as commit %d", c);
        if (whole && (code = bd_pf_verify(pf, NULL, NULL, rep)) != 0) c = -1 - code;
    }
    bd_pf_report last;
    code = bd_pf_close(pf, &last);
    CHECK(code == 0 || c < 0, "close: %d %s", code, last.text);
    return c;
}

/* ---- The parts ------------------------------------------------------------------ */

static void hexs(const char *h, uint8_t *out)
{
    for (; *h; h += 2) {
        unsigned v;
        sscanf(h, "%2x", &v);
        *out++ = (uint8_t)v;
    }
}

static void test_cipher(void)
{
    /* draft-irtf-cfrg-xchacha-03, A.3.1 */
    const char *plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    uint8_t key[32], nonce[24], ad[12], want[114], tag[16], mac[16], c[114], p[114];
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)(0x80 + i);
    for (int i = 0; i < 24; i++) nonce[i] = (uint8_t)(0x40 + i);
    hexs("50515253c0c1c2c3c4c5c6c7", ad);
    hexs("bd6d179d3e83d43b9576579493c0e939572a1700252bfaccbed2902c21396cbb731c7f1b0b4aa6440bf3a82f4eda7e39ae64c6708c54c216cb96"
         "b72e1213b4522f8c9ba40db5d945b11b69b982c1bb9e3f3fac2bc369488f76b2383565d3fff921f9664c97637da9768812f615c68b13b52e", want);
    hexs("c0875924c1c7987947deafd8780acf49", tag);
    /* RFC 8439, 2.5.2 and A.3, 7 to 11 (and 10, 11 with two limbs) */
    static const char *poly[][3] = {
        {"0200000000000000000000000000000000000000000000000000000000000000", "ffffffffffffffffffffffffffffffff", "03000000000000000000000000000000"},
        {"02000000000000000000000000000000ffffffffffffffffffffffffffffffff", "02000000000000000000000000000000", "03000000000000000000000000000000"},
        {"0100000000000000000000000000000000000000000000000000000000000000", "fffffffffffffffffffffffffffffffff0ffffffffffffffffffffffffffffff11000000000000000000000000000000", "05000000000000000000000000000000"},
        {"0100000000000000000000000000000000000000000000000000000000000000", "fffffffffffffffffffffffffffffffffbfefefefefefefefefefefefefefefe01010101010101010101010101010101", "00000000000000000000000000000000"},
        {"0200000000000000000000000000000000000000000000000000000000000000", "fdffffffffffffffffffffffffffffff", "faffffffffffffffffffffffffffffff"},
        {"0100000000000000040000000000000000000000000000000000000000000000", "e33594d7505e43b900000000000000003394d7505e4379cd01000000000000000000000000000000000000000000000001000000000000000000000000000000", "14000000000000005500000000000000"},
        {"0100000000000000040000000000000000000000000000000000000000000000", "e33594d7505e43b900000000000000003394d7505e4379cd010000000000000000000000000000000000000000000000", "13000000000000000000000000000000"},
    };
    static uint8_t a[9000], b[9000], d[9000], e[9000];
    for (int most = 0; most <= 2; most++) {
        int lv = bd_xseal_level(most);
        bd_xseal(c, mac, key, nonce, ad, 12, (const uint8_t *)plain, 114);
        CHECK(!memcmp(c, want, 114) && !memcmp(mac, tag, 16), "vector, level %d", lv);
        CHECK(bd_xopen(p, mac, key, nonce, ad, 12, c, 114) == 0 && !memcmp(p, plain, 114), "vector back, level %d", lv);
        for (size_t i = 0; i < sizeof(poly) / sizeof(poly[0]); i++) {
            uint8_t k[32], m[64], t[16];
            hexs(poly[i][0], k);
            hexs(poly[i][1], m);
            hexs(poly[i][2], t);
            bd_test_poly1305(mac, k, m, strlen(poly[i][1]) / 32);
            CHECK(!memcmp(mac, t, 16), "Poly1305 vector %d", (int)i);
        }
        for (int i = 0; i < 6000; i++) {
            uint8_t k[32], n[24], x[64], m1[16], m2[16];
            size_t len = rnd(i % 10 ? 700 : 9000), al = rnd(64);
            for (int j = 0; j < 32; j++) k[j] = i % 7 ? (uint8_t)rnd(256) : 255;
            for (int j = 0; j < 24; j++) n[j] = (uint8_t)rnd(256);
            for (int j = 0; j < 64; j++) x[j] = (uint8_t)rnd(256);
            for (size_t j = 0; j < len; j++) a[j] = i % 5 ? (uint8_t)rnd(256) : 255;
            crypto_aead_lock(b, m1, k, n, x, al, a, len);
            memcpy(d, a, len);
            bd_xseal(d, m2, k, n, x, al, d, len); /* in place */
            CHECK(!memcmp(b, d, len) && !memcmp(m1, m2, 16), "level %d, %d bytes", lv, (int)len);
            CHECK(bd_xopen(e, m1, k, n, x, al, b, len) == 0 && !memcmp(e, a, len), "level %d, %d bytes", lv, (int)len);
            if (len) b[rnd((uint32_t)len)] ^= (uint8_t)(1u << rnd(8));
            else m1[rnd(16)] ^= 1;
            CHECK(bd_xopen(e, m1, k, n, x, al, b, len) != 0, "a changed byte goes through");
        }
    }
    printf("cipher level here: %d\n", bd_xseal_level(2));
}

/* h begins a new line, its present one becoming the nearest ancestor. */
static void new_line(bd_dbheader *h, const uint8_t line_id[16])
{
    uint32_t n = h->n_ancestors < BD_DBH_ANCESTORS ? h->n_ancestors : BD_DBH_ANCESTORS - 1;
    memmove(h->ancestor + 1, h->ancestor, n * sizeof(h->ancestor[0]));
    memcpy(h->ancestor[0].line, h->line_id, 16);
    h->ancestor[0].sure = h->number - 1; /* the save it began from, and all before it */
    h->ancestor[0].last = h->number;
    memcpy(h->ancestor[0].save, h->save_id, 16);
    h->n_ancestors = n + 1;
    h->ancestors_total++;
    memcpy(h->line_id, line_id, 16);
}

/* The file at path opened, encryption turned, and closed. */
static int recrypt_at(const char *path, const uint8_t *key, const bd_dbheader *new_h, const uint8_t *new_key, bd_pf_report *rep)
{
    bd_pf *pf;
    bd_pf_report at_close;
    int rc = bd_pf_open(path, key, 0, &pf, rep);
    if (rc != 0) return rc;
    rc = bd_pf_recrypt(pf, new_h, new_key, rep);
    int closed = bd_pf_close(pf, rc ? &at_close : rep);
    return rc ? rc : closed;
}

static void test_header(void)
{
    bd_dbheader h, g;
    uint8_t b[BD_DBH_SIZE], line2[16], line3[16];
    memset(line2, 0x22, 16);
    memset(line3, 0x33, 16);
    header_for(&h, 1);
    h.number = 7;
    for (int i = 0; i < 70; i++) {
        uint8_t l[16];
        memset(l, 0x40 + i, 16);
        new_line(&h, l);
        h.number++;
    }
    CHECK(h.n_ancestors == BD_DBH_ANCESTORS && h.ancestors_total == 70 && h.ancestor[0].line[0] == 0x40 + 68 && h.ancestor[0].last == 76, "%u %u", h.n_ancestors, h.ancestors_total);
    h.seq = 5;
    h.root[63][15] = 2;
    bd_dbh_encode(&h, g_key, b);
    CHECK(bd_dbh_decode(b, &g) == 0 && !memcmp(&g, &h, sizeof(h)), "a header comes back as it was");
    CHECK(bd_dbh_check_key(b, g_key) == 0 && bd_dbh_check_key(b, g_key2) != 0, "the key");
    for (int i = 0; i < BD_DBH_SIZE; i++) {
        b[i] ^= (uint8_t)(1u << rnd(8));
        int d = bd_dbh_decode(b, &g);
        CHECK(d != 0 || bd_dbh_check_key(b, g_key) != 0, "a flip at %d is not seen", i);
        bd_dbh_encode(&h, g_key, b);
    }
    bd_dbheader a, c;
    header_for(&a, 0);
    a.number = 5;
    c = a;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_SAME, "same");
    c.number = 6;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_OLDER && bd_dbh_order(&c, &a) == BD_DBH_NEWER, "number");
    c = a;
    c.save_id[0] ^= 1;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_APART, "one number, two saves");
    c = a;
    new_line(&c, line2);
    c.number = 6;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_OLDER && bd_dbh_order(&c, &a) == BD_DBH_NEWER, "line that came from it");
    a.save_id[0] ^= 1;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_APART && bd_dbh_order(&c, &a) == BD_DBH_APART, "a save beside the one it began from");
    a.save_id[0] ^= 1;
    a.number = 4;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_OLDER, "a save before the one it began from");
    a.number = 9;
    CHECK(bd_dbh_order(&a, &c) == BD_DBH_APART && bd_dbh_order(&c, &a) == BD_DBH_APART, "both went on");
    bd_dbheader e = c;
    new_line(&e, line3);
    a.number = 5;
    CHECK(bd_dbh_order(&a, &e) == BD_DBH_OLDER && bd_dbh_order(&c, &e) == BD_DBH_OLDER, "two lines back");
    a.catalog_id[0] ^= 1;
    CHECK(bd_dbh_order(&a, &e) == BD_DBH_APART, "another database");
}

/* Everyday use, all calls of the interface, every kind of statement. */
static void test_use(int enc)
{
    const char *p = in_dir("use.brodalf"), *k = in_dir("copy.brodalf"), *u = in_dir("back.brodalf");
    bd_pf *pf, *two;
    bd_pf_report rep;
    if (make_db(p, enc, &pf)) return;
    for (int i = 0; i < 12; i++) CHECK(change(pf, i % 4) == 0 || i == 0, "change %d", i);
    CHECK(sql(pf, "PRAGMA journal_mode=DELETE") != SQLITE_OK && sql(pf, "PRAGMA locking_mode=NORMAL") != SQLITE_OK, "journal mode can be changed");
    CHECK(sql(pf, "PRAGMA journal_mode=WAL") == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(pf)));
    /* Big sorts and temporary tables through files. */
    CHECK(sql(pf, "PRAGMA temp_store=FILE; PRAGMA temp.cache_size=5; CREATE TEMP TABLE x AS WITH RECURSIVE k(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM k WHERE i<9000) SELECT i, randomblob(400) b FROM k;") == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(pf)));
    CHECK(sql(pf, "CREATE INDEX temp.xb ON x(b); DELETE FROM temp.x WHERE i%5; PRAGMA temp.integrity_check;") == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(pf)));
    CHECK(number(pf, "SELECT count(*) FROM (SELECT b FROM temp.x ORDER BY b DESC)", NULL) == 1800, "temporary table");
    CHECK(number(pf, "SELECT count(*) FROM temp.x a JOIN temp.x b USING(b)", NULL) == 1800, "temporary index");
    /* A second one, in this process: not twice. */
    CHECK(bd_pf_open(p, g_key, 0, &two, &rep) == BD_PF_BUSY, "opened twice");
    bd_dbheader h = *bd_pf_header(pf), seen;
    h.number = 2;
    memset(h.save_id, 2, 16);
    bd_pf_set_header(pf, &h);
    CHECK(bd_dbh_read(p, &seen) == 0 && seen.number == 2, "header in memory");
    int last = g_commits - 1;
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    bd_stat_t st;
    char w[1300];
    snprintf(w, sizeof(w), "%s-wal", p);
    CHECK(bd_stat_ex(w, &st) == 1, "the log is still there");
    CHECK(bd_dbh_read(p, &seen) == 0 && seen.number == 2 && seen.save_id[0] == 2, "header on the disk: %d", (int)seen.number);
    CHECK(state_of(p, enc, 0, &rep, 1) == last, "%s", rep.text);

    /* VACUUM and big deletes give room back. */
    CHECK(bd_pf_open(p, g_key, 0, &pf, &rep) == 0, "%s", rep.text);
    for (int i = 0; i < 12; i++) change(pf, 1);
    CHECK(bd_pf_fold(pf, &rep) == 0, "%s", rep.text);
    uint32_t big = bd_pf_header(pf)->n_pages;
    sql(pf, "DELETE FROM t WHERE id%50");
    CHECK(sql(pf, "VACUUM") == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(pf)));
    CHECK(change(pf, 0) == 0, "after VACUUM");
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    CHECK(bd_stat(p, &st) == 0 && st.size < (int64_t)big * 4096 / 2, "size %lld after VACUUM, %u pages before", (long long)st.size, big);
    last = g_commits - 1;
    CHECK(state_of(p, enc, 0, &rep, 1) == last, "%s", rep.text);
    CHECK(bd_pf_open(p, g_key, 0, &pf, &rep) == 0, "%s", rep.text);
    CHECK(sql(pf, "PRAGMA synchronous=OFF") != 0 && sql(pf, "PRAGMA synchronous=FULL; PRAGMA wal_autocheckpoint=20;") == 0, "synchronous can be changed");
    for (int i = 0; i < 9; i++) CHECK(change(pf, i % 4) == 0, "folded often, %d", i);
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    last = g_commits - 1;
    CHECK(state_of(p, enc, BD_PF_READ, &rep, 1) == last, "%s", rep.text);

    /* A copy, while the database goes on. */
    CHECK(bd_pf_open(p, g_key, 0, &pf, &rep) == 0, "%s", rep.text);
    CHECK(change(pf, 1) == 0 && change(pf, 2) == 0, "before the copy");
    CHECK(bd_pf_freeze(pf, &rep) == 0, "%s", rep.text);
    last = g_commits - 1;
    CHECK(change(pf, 3) == 0, "a change beside the copy");
    CHECK(sql(pf, "PRAGMA wal_autocheckpoint=1") == 0 && change(pf, 1) == 0, "a folding beside the copy");
    FILE *f = bd_fopen(k, "wb");
    extern int to_file(void *, const void *, size_t);
    CHECK(bd_pf_pack(pf, NULL, 1, 3, to_file, f, &rep) == 0, "%s", rep.text);
    fclose(f);
    bd_pf_thaw(pf);
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    CHECK(state_of(p, enc, 0, &rep, 1) == g_commits - 1, "%s", rep.text);
    CHECK(bd_pf_open(k, g_key, 0, &pf, &rep) == BD_PF_PACKED, "a copy opened as a database");
    CHECK(bd_dbh_read(k, &seen) == 0 && (seen.flags & BD_DBH_PACKED) && seen.number == 2, "the copy's header");
    CHECK(bd_pf_unpack(k, g_key, NULL, &rep) == 0, "%s", rep.text);
    gone(u);
    CHECK(bd_pf_unpack(k, g_key, u, &rep) == 0, "%s", rep.text);
    CHECK(bd_pf_unpack(k, g_key, u, &rep) == BD_PF_EXISTS, "written over");
    CHECK(state_of(u, enc, 0, &rep, 1) == last, "%s", rep.text);
    if (enc) {
        CHECK(bd_pf_unpack(k, NULL, NULL, &rep) == BD_PF_NEEDS_KEY && bd_pf_unpack(k, g_key2, NULL, &rep) == BD_PF_WRONG_KEY, "key of a copy");
        CHECK(bd_pf_open(p, NULL, 0, &pf, &rep) == BD_PF_NEEDS_KEY && bd_pf_open(p, g_key2, 0, &pf, &rep) == BD_PF_WRONG_KEY, "key of a database");
        /* New key blocks: in both headers. */
        uint8_t kb[96], rb[96];
        memset(kb, 0x71, 96);
        memset(rb, 0x72, 96);
        CHECK(bd_pf_open(p, g_key, 0, &pf, &rep) == 0, "%s", rep.text);
        change(pf, 0);
        CHECK(bd_pf_set_key_blocks(pf, kb, rb, &rep) == 0, "%s", rep.text);
        image im = {0};
        CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
        img_load(&im, p);
        CHECK(!memcmp(im.b + 1624, kb, 96) && !memcmp(im.b + 4096 + 1624, kb, 96), "the old key block is still there");
        img_free(&im);
        CHECK(state_of(p, enc, 0, &rep, 1) == g_commits - 1, "%s", rep.text);
        CHECK(bd_dbh_read(p, &seen) == 0 && (seen.flags & BD_DBH_HAS_RECOVERY) && seen.recovery_block[0] == 0x72, "recovery block");
    }
    /* Copies: every byte flipped somewhere is seen, and every length. */
#ifndef _WIN32
    /* Through a link: the log is beside the file, and the link stays one. */
    const char *ln = in_dir("link.brodalf");
    remove(ln);
    CHECK(symlink(p, ln) == 0, "link");
    CHECK(bd_pf_open(ln, g_key, 0, &pf, &rep) == 0 && change(pf, 0) == 0, "%s", rep.text);
    CHECK(bd_stat_ex(w, &st) == 0, "the log is not beside the file");
    CHECK(bd_pf_open(p, g_key, 0, &two, &rep) == BD_PF_BUSY, "opened twice, by its link");
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    header_for(&h, enc);
    memset(h.key_block, 0x66, 96);
    CHECK(recrypt_at(ln, enc ? g_key : NULL, &h, enc ? g_key : NULL, &rep) == 0, "%s", rep.text);
    CHECK(bd_stat(ln, &st) == 0 && st.is_link && state_of(p, enc, 0, &rep, 1) == g_commits - 1, "%s", rep.text);
    remove(ln);
#endif
    /* A log left from a database that is gone is not the new one's. */
    gone(u);
    FILE *stray = bd_fopen(in_dir("back.brodalf-wal"), "wb");
    image im = {0};
    img_load(&im, p);
    fwrite("BRDLLOG\x1a", 1, 8, stray);
    fwrite(im.b + 100, 1, 9000, stray);
    fclose(stray);
    CHECK(bd_pf_unpack(k, g_key, u, &rep) == 0 && state_of(u, enc, 0, &rep, 1) == last, "%s", rep.text);
    CHECK(bd_stat_ex(in_dir("back.brodalf-wal-unused-1"), &st) == 0, "the stray log is gone");
    bd_remove(in_dir("back.brodalf-wal-unused-1"));
    img_load(&im, k);
    const char *kd = in_dir("copy-damaged.brodalf");
    for (int i = 0; i < 300; i++) {
        size_t at = i < 60 ? (size_t)i * 70 : (size_t)rnd((uint32_t)im.n);
        im.b[at] ^= (uint8_t)(1u << rnd(8));
        img_store(&im, kd);
        CHECK(bd_pf_unpack(kd, g_key, NULL, &rep) != 0, "flip at %d of a copy", (int)at);
        img_load(&im, k);
        im.n = rnd((uint32_t)im.n);
        img_store(&im, kd);
        CHECK(bd_pf_unpack(kd, g_key, NULL, &rep) != 0, "copy cut to %d", (int)im.n);
        img_load(&im, k);
    }
    img_free(&im);
    /* Encryption turned, and turned back; the pages of then beside it. */
    bd_dbheader nh;
    header_for(&nh, !enc);
    CHECK(recrypt_at(p, enc ? g_key : NULL, &nh, enc ? NULL : g_key, &rep) == 0, "%s", rep.text);
    CHECK(bd_dbh_read(p, &seen) == 0 && ((seen.flags & BD_DBH_ENCRYPTED) == 0) == enc && seen.number == 2, "flags %u", seen.flags);
    CHECK(state_of(p, !enc, 0, &rep, 1) == g_commits - 1, "%s", rep.text);
}

int to_file(void *ctx, const void *data, size_t n) { return fwrite(data, 1, n, ctx) == n ? 0 : -1; }

/* A passphrase, then another: the same key inside, no page written again. */
static void test_passphrase(void)
{
    const char *p = in_dir("use.brodalf");
    bd_dbheader h;
    bd_pf *pf;
    bd_pf_report rep;
    uint8_t key[32], got[32], block[96];
    gone(p);
    header_for(&h, 1);
    bd_random_bytes(key, 32);
    CHECK(bd_make_key_block("first passphrase", key, h.key_block) == 0, "key block");
    CHECK(bd_pf_create(p, &h, key, &rep) == 0, "%s", rep.text);
    CHECK(bd_dbh_read(p, &h) == 0 && bd_unwrap_key_block("first passphrase", h.key_block, got) == 0 && !memcmp(got, key, 32), "first");
    CHECK(bd_pf_open(p, got, 0, &pf, &rep) == 0, "%s", rep.text);
    CHECK(bd_make_key_block("second passphrase", got, block) == 0, "key block");
    g_wrote = 0;
    CHECK(bd_pf_set_key_blocks(pf, block, NULL, &rep) == 0, "%s", rep.text);
    CHECK(g_wrote == 4, "%d writes and flushes instead of two each", g_wrote);
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    CHECK(bd_dbh_read(p, &h) == 0 && bd_unwrap_key_block("first passphrase", h.key_block, got) == -3, "the first passphrase opens it");
    CHECK(bd_unwrap_key_block("second passphrase", h.key_block, got) == 0 && bd_pf_open(p, got, BD_PF_READ, &pf, &rep) == 0, "%s", rep.text);
    bd_pf_close(pf, NULL);
}

/* A copy packed in one thread while another goes on changing the database. */
typedef struct {
    bd_pf *pf;
    FILE *f;
    int rc;
    bd_pf_report rep;
} packing;
static void pack_run(void *arg)
{
    packing *k = arg;
    k->rc = bd_pf_pack(k->pf, NULL, 1, 3, to_file, k->f, &k->rep);
}
static void test_beside(int enc)
{
    const char *p = in_dir("use.brodalf"), *k = in_dir("copy.brodalf"), *u = in_dir("back.brodalf");
    bd_pf *pf;
    bd_pf_report rep;
    if (make_db(p, enc, &pf)) return;
    for (int i = 0; i < 20; i++) change(pf, 1);
    for (int i = 0; i < 3; i++) {
        change(pf, i ? 1 : 2);
        CHECK(bd_pf_freeze(pf, &rep) == 0, "%s", rep.text);
        int last = g_commits - 1, n = 0;
        packing job = {pf, bd_fopen(k, "wb"), -1, {0}};
        bd_thread *t = bd_thread_start(pack_run, &job);
        for (; n < 12; n++) CHECK(change(pf, n % 4) == 0, "%s", sqlite3_errmsg(bd_pf_db(pf)));
        bd_thread_join(t);
        fclose(job.f);
        CHECK(job.rc == 0, "%s", job.rep.text);
        bd_pf_thaw(pf);
        gone(u);
        CHECK(bd_pf_unpack(k, g_key, u, &rep) == 0, "%s", rep.text);
        CHECK(state_of(u, enc, 0, &rep, 1) == last, "%s", rep.text);
    }
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    CHECK(state_of(p, enc, 0, &rep, 1) == g_commits - 1, "%s", rep.text);
}

/* Encrypted, no words of the database are on the disk: not in the file, the
 * log, the temporary files or a copy. */
static int has(const image *i, const char *what)
{
    size_t n = strlen(what);
    for (size_t k = 0; k + n <= i->n; k++)
        if (i->b[k] == (uint8_t)what[0] && !memcmp(i->b + k, what, n)) return 1;
    return 0;
}
static void test_nothing_in_clear(void)
{
    for (int enc = 1; enc >= 0; enc--) {
        const char *p = in_dir("clear.brodalf"), *k = in_dir("clear-copy.brodalf");
        bd_pf *pf;
        if (make_db(p, enc, &pf)) return;
        record_clear();
        g_recording = 1;
        CHECK(sql(pf, "PRAGMA temp_store=FILE; PRAGMA cache_size=5; PRAGMA temp.cache_size=5; CREATE TABLE names(a TEXT, b TEXT);"
                      "WITH RECURSIVE k(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM k WHERE i<4000) INSERT INTO names SELECT 'SecretName'||(i*7919%4001), 'x' FROM k;"
                      "CREATE INDEX nn ON names(a); CREATE TEMP TABLE y AS SELECT * FROM names ORDER BY a DESC;"
                      "BEGIN; SAVEPOINT a; UPDATE names SET b='SecretName'||a; ROLLBACK TO a; COMMIT;") == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(pf)));
        image im = {0};
        for (int i = 0; i < g_ops; i++) {
            size_t at = im.n;
            img_size(&im, at + g_op[i].n);
            if (g_op[i].n) memcpy(im.b + at, g_op[i].data, g_op[i].n);
        }
        g_recording = 0;
        record_clear();
        CHECK(has(&im, "SecretName") == !enc, "names in what was written, encrypted %d", enc);
        CHECK(has(&im, "CREATE TABLE") == !enc, "tables in what was written, encrypted %d", enc);
        bd_pf_report rep;
        CHECK(bd_pf_freeze(pf, &rep) == 0, "%s", rep.text);
        FILE *f = bd_fopen(k, "wb");
        CHECK(bd_pf_pack(pf, NULL, 1, 0, to_file, f, &rep) == 0, "%s", rep.text);
        fclose(f);
        bd_pf_close(pf, NULL);
        img_load(&im, k);
        CHECK(!enc || !has(&im, "SecretName"), "names in a copy");
        img_free(&im);
    }
}

/* Two processes. */
static const char *g_self;
static int other_tries(const char *path, const char *how)
{
    char c[3000];
#ifdef _WIN32
    snprintf(c, sizeof(c), "\"\"%s\" try \"%s\" %s\"", g_self, path, how);
    return system(c);
#else
    snprintf(c, sizeof(c), "'%s' try '%s' %s", g_self, path, how);
    int r = system(c);
    return WIFEXITED(r) ? WEXITSTATUS(r) : -1;
#endif
}
#ifdef _WIN32
/* A program (a virus scanner, a sync client) that holds a file for a while. */
typedef struct {
    const char *path;
    int ms;
    volatile long held;
} holder;
static void hold(void *arg)
{
    holder *h = arg;
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 2000 && f == INVALID_HANDLE_VALUE; i++) {
        f = CreateFileA(h->path, GENERIC_READ, h->ms < 1000 ? FILE_SHARE_READ | FILE_SHARE_WRITE : 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) Sleep(1);
    }
    bd_flag_set(&h->held, f == INVALID_HANDLE_VALUE ? 2 : 1);
    Sleep((DWORD)h->ms);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}
static void test_held(void)
{
    const char *p = in_dir("two.brodalf"), *w = in_dir("two.brodalf-wal");
    bd_pf *pf;
    bd_pf_report rep;
    bd_stat_t st;
    static const int ms[] = {1500, 20000};
    for (int i = 0; i < 2; i++) {
        holder h = {p, ms[i], 0};
        bd_thread *t = bd_thread_start(hold, &h);
        while (!bd_flag_get(&h.held)) Sleep(1);
        CHECK(h.held == 1, "not held");
        double t0 = now();
        int rc = bd_pf_open(p, NULL, 0, &pf, &rep);
        printf("held for %d ms: result %d after %.0f ms (%s)\n", ms[i], rc, now() - t0, rep.text);
        CHECK(rc == (i ? BD_PF_BUSY : 0), "%s", rep.text);
        if (!rc) bd_pf_close(pf, NULL);
        bd_thread_join(t);
    }
    /* The log, while it is to be removed. */
    CHECK(bd_pf_open(p, NULL, 0, &pf, &rep) == 0 && change(pf, 1) == 0, "%s", rep.text);
    holder h = {w, 900, 0};
    bd_thread *t = bd_thread_start(hold, &h);
    while (!bd_flag_get(&h.held)) Sleep(1);
    CHECK(h.held == 1, "log not held");
    double t0 = now();
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    printf("log held for 900 ms: closed after %.0f ms\n", now() - t0);
    bd_thread_join(t);
    CHECK(bd_stat_ex(w, &st) == 1, "the log is still there");
}
#endif

static void test_two(void)
{
    const char *p = in_dir("two.brodalf");
    bd_pf *pf;
    bd_pf_report rep;
    if (make_db(p, 0, &pf)) return;
    change(pf, 1);
    bd_dbheader h;
    CHECK(bd_dbh_read(p, &h) == 0, "looking at it does not let go of the lock");
    CHECK(other_tries(p, "rw") == BD_PF_BUSY, "a second writer");
    CHECK(other_tries(p, "ro") == BD_PF_BUSY, "a reader beside the writer");
    bd_pf_close(pf, NULL);
    CHECK(other_tries(p, "rw") == 0, "after it was closed");
    CHECK(bd_pf_open(p, NULL, BD_PF_READ, &pf, &rep) == 0, "%s", rep.text);
    CHECK(other_tries(p, "ro") == 0, "two readers");
    CHECK(other_tries(p, "rw") == BD_PF_BUSY, "a writer beside a reader");
    bd_pf_close(pf, NULL);
#ifdef _WIN32
    test_held();
#endif
    CHECK(bd_pf_open(in_dir("not-there.brodalf"), NULL, 0, &pf, &rep) == BD_PF_NOT_FOUND, "%d", rep.code);
    CHECK(bd_pf_open(g_dir, NULL, 0, &pf, &rep) != 0, "a folder opened");
    FILE *f = bd_fopen(in_dir("text.brodalf"), "wb");
    fputs("hello", f);
    fclose(f);
    CHECK(bd_pf_open(in_dir("text.brodalf"), NULL, 0, &pf, &rep) == BD_PF_NOT_OURS, "%d", rep.code);
}

/* A file in a folder that takes no writes, with and without a log. */
static void test_read_only(int enc)
{
    const char *p = in_dir("ro.brodalf"), *w = in_dir("ro.brodalf-wal");
    bd_pf *pf;
    bd_pf_report rep;
    if (make_db(p, enc, &pf)) return;
    for (int i = 0; i < 6; i++) change(pf, i % 2);
    bd_pf_fold(pf, NULL);
    for (int i = 0; i < 6; i++) change(pf, 1 + i % 3);
    image db = {0}, log = {0}, db2 = {0}, log2 = {0};
    img_load(&db, p); /* as another process killed now would leave them */
    img_load(&log, w);
    int last = g_commits - 1;
    bd_pf_close(pf, NULL);
    for (int with = 0; with < 2; with++) {
        if (with) {
            img_store(&db, p);
            img_store(&log, w);
        } else {
            img_load(&db2, p);
            img_load(&log2, w);
        }
        g_wrote = g_opened_rw = 0;
        CHECK(state_of(p, enc, BD_PF_READ, &rep, 1) == last, "%s", rep.text);
        CHECK(rep.recovered == 0 && g_wrote == 0 && g_opened_rw == 0, "read only, log %d: %d writes, %d openings for writing", with, g_wrote, g_opened_rw);
        CHECK(bd_pf_open(p, enc ? g_key : NULL, BD_PF_READ, &pf, &rep) == 0 && rep.recovered == with, "recovered %d", rep.recovered);
        CHECK(sql(pf, "UPDATE state SET c=9") != SQLITE_OK, "written");
        FILE *f = bd_fopen(in_dir("ro-copy.brodalf"), "wb");
        CHECK(bd_pf_pack(pf, NULL, 1, 2, to_file, f, &rep) == 0, "%s", rep.text);
        fclose(f);
        bd_pf_close(pf, NULL);
        gone(in_dir("ro-back.brodalf"));
        CHECK(bd_pf_unpack(in_dir("ro-copy.brodalf"), g_key, in_dir("ro-back.brodalf"), &rep) == 0, "%s", rep.text);
        CHECK(state_of(in_dir("ro-back.brodalf"), enc, 0, &rep, 1) == last, "%s", rep.text);
        image a = {0}, b = {0};
        img_load(&a, p);
        img_load(&b, w);
        const image *x = with ? &db : &db2, *y = with ? &log : &log2;
        CHECK(a.n == x->n && !memcmp(a.b, x->b, a.n) && b.there == y->there && b.n == y->n && (!b.n || !memcmp(b.b, y->b, b.n)), "changed by reading");
        img_free(&a);
        img_free(&b);
#ifndef _WIN32
        if (geteuid() == 0) { /* as somebody who may not write there */
            chmod(g_dir, 0555);
            chmod(p, 0444);
            fflush(stdout);
            pid_t c = fork();
            if (c == 0) {
                if (setegid(65534) || seteuid(65534)) _exit(77);
                int ok = state_of(p, enc, BD_PF_READ, &rep, 1) == last && bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == BD_PF_NO_ACCESS;
                if (!ok) printf("as nobody: %d %s\n", rep.code, rep.text);
                fflush(stdout);
                _exit(ok && !g_failed ? 0 : 1);
            }
            int s = 0;
            waitpid(c, &s, 0);
            chmod(g_dir, 0755);
            chmod(p, 0644);
            CHECK(WIFEXITED(s) && (WEXITSTATUS(s) == 0 || WEXITSTATUS(s) == 77), "in a folder without the right to write");
        }
#else
        char c[3000];
        snprintf(c, sizeof(c), "attrib +R \"%s\" & icacls \"%s\" /deny *S-1-1-0:(WD,AD,DC) >nul", p, g_dir);
        system(c);
        CHECK(state_of(p, enc, BD_PF_READ, &rep, 1) == last, "%s", rep.text);
        CHECK(bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == BD_PF_NO_ACCESS, "%d %s", rep.code, rep.text);
        snprintf(c, sizeof(c), "icacls \"%s\" /remove:d *S-1-1-0 >nul & attrib -R \"%s\"", g_dir, p);
        system(c);
#endif
    }
    /* A log without its file's state, and a file without its log. */
    img_store(&db, p);
    gone(w);
    bd_remove(w);
    int c = state_of(p, enc, BD_PF_READ, &rep, 1);
    CHECK(c == -1 - BD_PF_LOG_MISSING, "log missing: %d", c);
    CHECK(state_of(p, enc, 0, &rep, 1) == -1 - BD_PF_LOG_MISSING, "log missing: %d %s", rep.code, rep.text);
    CHECK(state_of(p, enc, BD_PF_WITHOUT_LOG, &rep, 1) == 5, "without the log: %d %s", rep.code, rep.text);
    img_store(&db2, p);
    img_store(&log, w); /* belongs to an earlier state: all of it is in the file */
    CHECK(state_of(p, enc, 0, &rep, 1) == last, "an old log: %d %s", rep.code, rep.text);
    img_free(&db);
    img_free(&db2);
    img_free(&log);
    img_free(&log2);
}

/* ---- A cut at every write ------------------------------------------------------------ */

/* Several sessions with everything that writes. */
static void workload(const char *p, int enc, int faults)
{
    bd_pf *pf;
    bd_pf_report rep;
    int from = g_commits;
    for (int s = 0; s < 4; s++) {
        int rc = bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep);
        CHECK(rc == 0 || faults, "open: %d %s", rc, rep.text);
        if (rc) continue;
        sql(pf, "PRAGMA cache_size=8");
        if (s == 1) sql(pf, "PRAGMA wal_autocheckpoint=12"); /* the log begins anew often */
        for (int i = 0; i < (s == 1 ? 9 : 4); i++) {
            rc = change(pf, (i + s) % 4);
            CHECK(rc == 0 || faults, "change: %d %s", rc, sqlite3_errmsg(bd_pf_db(pf)));
            if (i == 1) { /* pages spilled into the log, then not wanted */
                sql(pf, "BEGIN; UPDATE t SET body=randomblob(length(body)); ROLLBACK;");
            }
            if (i == 2) {
                bd_dbheader h = *bd_pf_header(pf);
                h.number = (uint64_t)(g_commits + 1);
                bd_pf_set_header(pf, &h);
                if (s == 0 && enc) {
                    uint8_t kb[96];
                    memset(kb, g_commits, 96);
                    rc = bd_pf_set_key_blocks(pf, kb, NULL, &rep);
                    CHECK(rc == 0 || faults, "key blocks: %s", rep.text);
                }
            }
        }
        if (s == 2) {
            rc = change(pf, 4);
            CHECK(rc == 0 || faults, "a big delete");
            rc = sql(pf, "VACUUM");
            CHECK(rc == 0 || faults, "VACUUM");
            change(pf, 1);
        }
        rc = bd_pf_close(pf, &rep);
        CHECK(rc == 0 || faults, "close: %s", rep.text);
        if (rc == BD_PF_BUSY) printf("not closed: %s [%s] %d\n", rep.text, g_at, s);
    }
    CHECK(faults || g_commits - from == 23, "%d commits", g_commits - from);
}

/* The files as a cut before operation k could leave them. how: 0 all was
 * written (the process was killed), 1 nothing that was not flushed, else any
 * mix. old: what may be on the disk where nothing was written. */
static void cut(const image start[2], int k, int how, const image *old, image out[2])
{
    int last_sync[2] = {-1, -1};
    for (int i = 0; i < k; i++)
        if (g_op[i].op == OP_SYNC && g_op[i].file < 2) last_sync[g_op[i].file] = i;
    int lost[2] = {0, 0}; /* what is written goes to a file whose name never came to the disk */
    img_copy(&out[0], &start[0]);
    img_copy(&out[1], &start[1]);
    for (int i = 0; i < k; i++) {
        const rec_op *o = &g_op[i];
        if (o->file > 1) continue;
        image *f = &out[o->file];
        /* A removed file's writes and its removal: what is flushed is the
         * file it was then. */
        int sure = i < last_sync[o->file];
        if (o->op == OP_DELETE || (sure && o->op != OP_MAKE)) {
            for (int j = i + 1; j < k && sure; j++) {
                if (g_op[j].file != o->file) continue;
                if (g_op[j].op == OP_SYNC) break;
                if (g_op[j].op == OP_DELETE) sure = 0;
            }
        }
        if (o->lost && how) continue;
        int done = sure || how == 0 || (how > 1 && rnd(how == 2 ? 2 : 4) != 0);
        switch (o->op) {
        case OP_MAKE:
            lost[o->file] = !done;
            if (done) {
                f->n = 0;
                f->there = 1;
            }
            break;
        case OP_DELETE:
            lost[o->file] = 0;
            if (done) {
                f->there = 0;
                f->n = 0;
            }
            break;
        case OP_CUT:
            if (done && !lost[o->file]) img_size(f, (size_t)o->off);
            break;
        case OP_WRITE: {
            if (lost[o->file]) break;
            size_t end = (size_t)o->off + o->n, had = f->n;
            int tear = !sure && how > 1 && rnd(3) == 0;
            if (!done && !tear) {
                if (how < 2 || rnd(2)) break;
            }
            if (end > had) {
                img_size(f, end); /* the length can be there without the bytes */
                if (how > 2 && old && old->n) /* and then hold what lay there before */
                    for (size_t b = had; b < end; b++) f->b[b] = old->b[b % old->n];
            }
            for (size_t b = 0; b < o->n; b += 512)
                if (done && !tear ? 1 : tear && rnd(2)) memcpy(f->b + o->off + b, o->data + b, o->n - b < 512 ? o->n - b : 512);
            break;
        }
        }
    }
}

static void check_cut(const char *p, int enc, int k, int first, const char *how)
{
    /* The last commit that had returned, and the last begun. */
    int least = first, most = first;
    for (int c = first; c < g_commits; c++) {
        if (g_acked[c] >= 0 && g_acked[c] <= k) least = c;
        if (g_begun[c] < k) most = c;
    }
    if (most < least) most = least;
    snprintf(g_at, sizeof(g_at), "cut at %d of %d, %s, encrypted %d", k, g_ops, how, enc);
    bd_pf_report rep;
    int a = state_of(p, enc, BD_PF_READ, &rep, 1);
    CHECK(a >= least && a <= most, "reading: commit %d (%s), not %d to %d", a, a < 0 ? rep.text : "", least, most);
    int b = state_of(p, enc, 0, &rep, 1);
    CHECK(b == a, "commit %d (%s) after %d when reading only", b, b < 0 ? rep.text : "", a);
    if (b < 0) return;
    /* And it goes on from there. */
    int was = g_commits;
    bd_pf *pf;
    if (bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == 0) {
        CHECK(change(pf, k % 4) == 0, "going on");
        CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
        CHECK(state_of(p, enc, 0, &rep, 1) == was, "%s", rep.text);
    } else {
        CHECK(0, "%s", rep.text);
    }
    g_commits = was;
}

static void test_cuts(int enc, int step)
{
    const char *p = in_dir("cut.brodalf"), *w = in_dir("cut.brodalf-wal"), *q = in_dir("cut-now.brodalf"), *qw = in_dir("cut-now.brodalf-wal");
    bd_pf *pf;
    image start[2] = {{0}}, now[2] = {{0}}, old = {0};
    if (make_db(p, enc, &pf)) return;
    change(pf, 1);
    change(pf, 0);
    int first = g_commits - 1;
    img_load(&old, w); /* what a log of earlier leaves on a disk */
    bd_pf_close(pf, NULL);
    img_load(&start[0], p);
    img_load(&start[1], w);
    record_clear();
    g_recording = 1;
    workload(p, enc, 0);
    g_recording = 0;
    int ops = g_ops;
    int before = g_failed;
    if (getenv("BRODALF_PAGEFILE_OPS"))
        for (int i = 0; i < ops; i++) {
            static const char *what[] = {"make", "write", "cut", "flush", "delete"};
            printf("%4d %s %s %lld +%d\n", i, g_op[i].file ? "log" : "db ", what[g_op[i].op], (long long)g_op[i].off / 4096, (int)g_op[i].n / 4096);
        }
    g_real_flush = 0;
    for (int k = 0; k <= ops && g_failed < before + 20; k += step) {
        static const char *names[] = {"all written", "only what was flushed", "a mix", "a mix over old bytes", "a mix over old bytes"};
        for (int how = 0; how < 5; how++) {
            cut(start, k, how, &old, now);
            img_store(&now[0], q);
            img_store(&now[1], qw);
            check_cut(q, enc, k, first, names[how]);
            /* What was written after the cut lies in g_op of others: no. */
        }
    }
    g_real_flush = 1;
    g_at[0] = 0;
    printf("cuts: %d operations, encrypted %d\n", ops, enc);
    record_clear();
    for (int i = 0; i < 2; i++) img_free(&start[i]), img_free(&now[i]);
    img_free(&old);
}

/* The process killed at any point, the database opened again and used, and
 * then the power cut: what the first had written and not flushed may be lost
 * all the same. */
static void test_kill_then_cut(int enc, int rounds)
{
    const char *p = in_dir("cut.brodalf"), *w = in_dir("cut.brodalf-wal"), *q = in_dir("cut-now.brodalf"), *qw = in_dir("cut-now.brodalf-wal");
    image start[2] = {{0}}, now[2] = {{0}}, old = {0};
    int before = g_failed, points = 0;
    for (int n = 0; n < rounds && g_failed < before + 20; n++) {
        bd_pf *pf;
        bd_pf_report rep;
        if (make_db(p, enc, &pf)) return;
        change(pf, 1);
        change(pf, 0);
        int first = g_commits - 1;
        img_load(&old, w);
        bd_pf_close(pf, NULL);
        img_load(&start[0], p);
        img_load(&start[1], w);
        record_clear();
        g_recording = 1;
        g_real_flush = 0;
        workload(p, enc, 0);
        g_recording = 0;
        int k = (int)rnd((uint32_t)g_ops);
        cut(start, k, 0, NULL, now);
        img_store(&now[0], p);
        img_store(&now[1], w);
        snprintf(g_at, sizeof(g_at), "round %d, killed at %d", n, k);
        int is = state_of(p, enc, BD_PF_READ, &rep, 1);
        CHECK(is >= first, "%s", rep.text);
        while (g_ops > k) free(g_op[--g_ops].data);
        g_commits = is + 1;
        if (g_acked[is] > k) g_acked[is] = -1; /* it never returned */
        g_recording = 1;
        for (int s = 0; s < 2; s++) {
            CHECK(bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == 0, "%s", rep.text);
            if (s == 0) sql(pf, "PRAGMA wal_autocheckpoint=12");
            for (int i = 0; i < 3; i++) CHECK(change(pf, (i + n) % 4) == 0, "a change after it");
            CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
        }
        g_recording = 0;
        for (int at = k; at <= g_ops && g_failed < before + 20; at++)
            for (int how = 1; how < 4; how++, points++) {
                char name[60];
                snprintf(name, sizeof(name), "way %d, killed at %d before it (round %d)", how, k, n);
                cut(start, at, how, &old, now);
                img_store(&now[0], q);
                img_store(&now[1], qw);
                check_cut(q, enc, at, first, name);
            }
        record_clear();
        g_real_flush = 1;
    }
    g_at[0] = 0;
    printf("killed, then cut: %d states, encrypted %d\n", points, enc);
    for (int i = 0; i < 2; i++) img_free(&start[i]), img_free(&now[i]);
    img_free(&old);
}

/* Every write, flush, opening and removal refused, once or from then on. */
static void test_refused(int enc, int step)
{
    const char *only = getenv("BRODALF_PAGEFILE_CALL"); /* one call, for looking into */
    const char *p = in_dir("full.brodalf"), *w = in_dir("full.brodalf-wal");
    bd_pf *pf;
    image start[2] = {{0}};
    if (make_db(p, enc, &pf)) return;
    change(pf, 1);
    change(pf, 0);
    int first = g_commits;
    bd_pf_close(pf, NULL);
    img_load(&start[0], p);
    img_load(&start[1], w);
    g_real_flush = 0;
    g_calls = 0;
    workload(p, enc, 0);
    int calls = g_calls;
    for (int on = 0; on < 2; on++)
        for (int n = only ? atoi(only) : 0; n < calls; n += only ? calls : step) {
            img_store(&start[0], p);
            img_store(&start[1], w);
            g_commits = first;
            g_calls = 0;
            g_fail_at = n;
            g_fail_on = on;
            snprintf(g_at, sizeof(g_at), "call %d of %d refused%s, encrypted %d", n, calls, on ? ", and all after it" : "", enc);
            workload(p, enc, 1);
            g_fail_at = -1;
            int least = first - 1;
            for (int c = first; c < g_commits; c++)
                if (g_acked[c] >= 0) least = c;
            bd_pf_report rep;
            int a = state_of(p, enc, BD_PF_READ, &rep, 1), b = state_of(p, enc, 0, &rep, 1);
            CHECK(a >= least && a < g_commits && a == b, "commit %d and %d (%s), at least %d", a, b, rep.text, least);
        }
    g_real_flush = 1;
    g_at[0] = 0;
    printf("refused: %d calls, encrypted %d\n", calls, enc);
    /* The same while a file is written anew: the old one or the new one. */
    for (int n = 0; n < 400; n++) {
        img_store(&start[0], p);
        img_store(&start[1], w);
        bd_dbheader nh;
        bd_pf_report rep;
        header_for(&nh, !enc);
        g_calls = 0;
        g_fail_at = n;
        g_fail_on = 0;
        int rc = recrypt_at(p, enc ? g_key : NULL, &nh, enc ? NULL : g_key, &rep), all = g_calls <= n;
        g_fail_at = -1;
        g_commits = first;
        snprintf(g_at, sizeof(g_at), "turning encryption, call %d refused", n);
        bd_dbheader h;
        CHECK(bd_dbh_read(p, &h) == 0, "header");
        int is = (h.flags & BD_DBH_ENCRYPTED) != 0;
        CHECK(is == (rc == 0 ? !enc : enc) || rc != 0, "result %d, encrypted %d", rc, is);
        CHECK(state_of(p, is, 0, &rep, 1) == first - 1, "%s", rep.text);
        bd_stat_t st;
        CHECK(bd_stat_ex(in_dir("full.brodalf.new"), &st) == 1, "left over");
        if (all) {
            CHECK(rc == 0, "%s", rep.text);
            break;
        }
    }
    g_at[0] = 0;
    img_free(&start[0]);
    img_free(&start[1]);
}

/* ---- Damage --------------------------------------------------------------------------- */

static int g_seen, g_harmless;
/* The right state, or damage said; never another state. */
static void damaged_is(const char *p, int enc, int want, int also)
{
    bd_pf_report rep;
    for (int ro = 1; ro >= 0; ro--) {
        int c = state_of(p, enc, ro ? BD_PF_READ : 0, &rep, 1);
        if (c < 0) g_seen++;
        else g_harmless++;
        CHECK(c == want || c == also || (c < 0 && c != -1 - BD_PF_DB && c != -1 - BD_PF_IO), "%s: state %d instead of %d, or code %d (%s)", ro ? "reading" : "writing", c, want, -1 - c, rep.text);
    }
}

static void test_damage(int enc)
{
    const char *p = in_dir("bad.brodalf"), *w = in_dir("bad.brodalf-wal");
    bd_pf *pf;
    bd_pf_report rep;
    image old = {0}, db = {0}, x = {0}, kdb = {0}, klog = {0};
    if (make_db(p, enc, &pf)) return;
    for (int i = 0; i < 3; i++) change(pf, 1);
    bd_pf_close(pf, NULL);
    img_load(&old, p);
    CHECK(bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == 0, "%s", rep.text);
    change(pf, 3);
    change(pf, 2);
    int last = g_commits - 1;
    bd_pf_close(pf, NULL);
    img_load(&db, p);
    g_real_flush = 0;
    g_seen = g_harmless = 0;
    size_t blocks = db.n / 4096;
    image none = {0};
    img_store(&none, w);
    /* A bit in every block, near its start, end and anywhere. */
    for (size_t b = 0; b < blocks; b++)
        for (int k = 0; k < 3; k++) {
            size_t at = b * 4096 + (k == 0 ? rnd(4096) : k == 1 ? 4032 + rnd(64) : rnd(100));
            snprintf(g_at, sizeof(g_at), "bit in byte %d of block %d, encrypted %d", (int)(at % 4096), (int)b, enc);
            img_copy(&x, &db);
            x.b[at] ^= (uint8_t)(1u << rnd(8));
            img_store(&x, p);
            damaged_is(p, enc, last, last);
        }
    printf("bits: %d seen, %d where nothing is (or a header's twin)\n", g_seen, g_harmless);
    /* Every block with zeros, with another, and as it was in the state before. */
    g_seen = g_harmless = 0;
    for (size_t b = 0; b < blocks; b++)
        for (int k = 0; k < 4; k++) {
            size_t o = rnd((uint32_t)blocks);
            snprintf(g_at, sizeof(g_at), "block %d: way %d with %d, encrypted %d", (int)b, k, (int)o, enc);
            img_copy(&x, &db);
            if (k == 0) memset(x.b + b * 4096, 0, 4096);
            else if (k == 1) memcpy(x.b + b * 4096, db.b + o * 4096, 4096), memcpy(x.b + o * 4096, db.b + b * 4096, 4096);
            else if (k == 2 && (b + 1) * 4096 <= old.n) memcpy(x.b + b * 4096, old.b + b * 4096, 4096);
            else if (k == 3) memcpy(x.b + b * 4096 + 2048, db.b + o * 4096 + 2048, 2048); /* torn */
            img_store(&x, p);
            damaged_is(p, enc, last, last);
        }
    printf("blocks: %d seen, %d harmless\n", g_seen, g_harmless);
    /* Cut to every length in blocks, and a little beside. */
    for (size_t b = 0; b < blocks; b++) {
        snprintf(g_at, sizeof(g_at), "cut to %d of %d blocks, encrypted %d", (int)b, (int)blocks, enc);
        img_copy(&x, &db);
        x.n = b * 4096 + (b % 2 ? rnd(4096) : 0);
        img_store(&x, p);
        int was = g_harmless;
        damaged_is(p, enc, last, last);
        CHECK(g_harmless == was, "not seen");
    }
    /* The whole state before, both headers and all: that is a good file, and
     * its header says so. */
    img_store(&old, p);
    g_at[0] = 0;
    CHECK(state_of(p, enc, 0, &rep, 1) == 2, "%s", rep.text);

    /* And the log a crash left: 3 commits folded, then 5 more of which the
     * last is one frame or more. */
    img_store(&db, p);
    CHECK(bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == 0, "%s", rep.text);
    change(pf, 0);
    bd_pf_fold(pf, NULL);
    for (int i = 0; i < 5; i++) change(pf, 1 + (i % 2) * 2);
    last = g_commits - 1;
    img_load(&klog, w);
    img_load(&kdb, p);
    bd_pf_close(pf, NULL);
    size_t frames = (klog.n - 8192) / 4096;
    img_store(&kdb, p);
    img_store(&klog, w);
    CHECK(state_of(p, enc, BD_PF_READ, &rep, 1) == last && rep.log_tail == 0, "%d %s", rep.log_tail, rep.text);
    g_seen = g_harmless = 0;
    int lost = 0;
    for (size_t b = 0; b < frames + 2; b++)
        for (int k = 0; k < 4; k++) {
            size_t o = 2 + rnd((uint32_t)frames);
            snprintf(g_at, sizeof(g_at), "log, block %d of %d, way %d, encrypted %d", (int)b, (int)frames + 2, k, enc);
            img_copy(&x, &klog);
            size_t at = b * 4096 + rnd(b < 2 ? 512 : 4096);
            if (k == 0) x.b[at] ^= (uint8_t)(1u << rnd(8));
            else if (k == 1) memset(x.b + b * 4096, 0, 4096);
            else if (k == 2) memcpy(x.b + b * 4096, klog.b + o * 4096, 4096), memcpy(x.b + o * 4096, klog.b + b * 4096, 4096);
            else memcpy(x.b + b * 4096 + 1024, klog.b + o * 4096, 1024);
            img_store(&kdb, p);
            img_store(&x, w);
            /* The commit before is given only when the last one is hurt. */
            int c = state_of(p, enc, BD_PF_READ, &rep, 1);
            lost += c == last - 1;
            damaged_is(p, enc, last, b >= 2 && c == last - 1 ? last - 1 : last);
        }
    printf("log: %d seen, %d harmless or only the last commit gone (%d)\n", g_seen, g_harmless, lost);
    /* An older state of the file under a newer log. */
    img_store(&old, p);
    img_store(&klog, w);
    snprintf(g_at, sizeof(g_at), "older file, newer log");
    CHECK(state_of(p, enc, 0, &rep, 1) == -1 - BD_PF_LOG_FOREIGN, "%d %s", rep.code, rep.text);
    CHECK(state_of(p, enc, BD_PF_WITHOUT_LOG, &rep, 1) == 2, "%d %s", rep.code, rep.text);
    bd_stat_t st;
    CHECK(bd_stat_ex(in_dir("bad.brodalf-wal-unused-1"), &st) == 0 && st.size == (int64_t)klog.n, "the log was not kept");
    bd_remove(in_dir("bad.brodalf-wal-unused-1"));
    /* Salvage: a lost guard page takes no page with it. */
    img_copy(&x, &db);
    memset(x.b + 2 * 4096, 0, 4 * 4096);
    img_store(&x, p);
    img_store(&none, w);
    CHECK(state_of(p, enc, BD_PF_READ, &rep, 1) < 0, "guards gone, not seen");
    int c = state_of(p, enc, BD_PF_READ | BD_PF_SALVAGE, &rep, 1);
    CHECK(c == 4, "salvage: %d %s", c, rep.text);
    g_real_flush = 1;
    g_at[0] = 0;
    img_free(&old), img_free(&db), img_free(&x), img_free(&kdb), img_free(&klog);
}

/* No page lies where the locks are. */
static void test_lock_block(void)
{
    const char *p = in_dir("locks.brodalf");
    bd_test_pf_lock_block = 40;
    bd_pf *pf;
    bd_pf_report rep;
    if (make_db(p, 1, &pf) == 0) {
        for (int i = 0; i < 6; i++) change(pf, 1);
        bd_pf_close(pf, NULL);
        image im = {0};
        img_load(&im, p);
        int used = 0;
        for (size_t i = 40 * 4096; i < 41 * 4096; i++) used |= im.b[i];
        CHECK(im.n > 41 * 4096 && !used, "the block of the locks is used");
        img_free(&im);
        CHECK(state_of(p, 1, 0, &rep, 1) == g_commits - 1, "%s", rep.text);
        CHECK(state_of(p, 1, BD_PF_READ, &rep, 1) == g_commits - 1, "%s", rep.text);
    }
    bd_test_pf_lock_block = 0;
}

/* ---- Times ------------------------------------------------------------------------------ */

static int by_time(const void *a, const void *b) { return *(const double *)a < *(const double *)b ? -1 : 1; }

static void bench(const char *dir, int mb)
{
    snprintf(g_dir, sizeof(g_dir), "%s", dir);
    const char *p = in_dir("bench.brodalf"), *k = in_dir("bench-copy.brodalf"), *s = in_dir("bench.db");
    bd_pf_report rep;
    printf("cipher level %d, %d MB\n", bd_xseal_level(2), mb);
    char fill[600];
    snprintf(fill, sizeof(fill),
             "CREATE TABLE f(id INTEGER PRIMARY KEY, path TEXT, size INTEGER, hash BLOB, note INTEGER); BEGIN;"
             "WITH RECURSIVE k(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM k WHERE i<%d) INSERT INTO f SELECT i, 'Pictures/2019/holiday/IMG_'||printf('%%08d',i)||'.jpg', i*37, randomblob(32), 0 FROM k; COMMIT;"
             "CREATE INDEX fp ON f(path);", mb * 5400);
    const char *scan = "SELECT sum(size+length(hash)+length(path)) FROM f NOT INDEXED";
    /* SQLite alone, for comparing. */
    bd_remove(s);
    sqlite3 *db;
    sqlite3_open_v2(s, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, g_real->zName);
    sqlite3_exec(db, "PRAGMA journal_mode=WAL; PRAGMA locking_mode=EXCLUSIVE; PRAGMA synchronous=FULL;", NULL, NULL, NULL);
    double t = now();
    sqlite3_exec(db, fill, NULL, NULL, NULL);
    sqlite3_close(db);
    printf("SQLite alone: filled in %.0f ms", now() - t);
    double best = 1e9;
    for (int i = 0; i < 3; i++) {
        t = now();
        sqlite3_open_v2(s, &db, SQLITE_OPEN_READWRITE, g_real->zName);
        sqlite3_exec(db, scan, NULL, NULL, NULL);
        sqlite3_close(db);
        if (now() - t < best) best = now() - t;
    }
    printf(", open and scan %.0f ms\n", best);
    bd_remove(s);
    for (int enc = 0; enc < 2; enc++) {
        bd_dbheader h;
        bd_pf *pf;
        header_for(&h, enc);
        gone(p);
        const uint8_t *key = enc ? g_key : NULL;
        if (bd_pf_create(p, &h, key, &rep) || bd_pf_open(p, key, 0, &pf, &rep)) { printf("%s\n", rep.text); return; }
        t = now();
        int rc = sql(pf, fill);
        double filled = now() - t;
        if (rc) printf("%s\n", sqlite3_errmsg(bd_pf_db(pf)));
        bd_pf_close(pf, &rep);
        bd_stat_t st;
        bd_stat(p, &st);
        printf("%s: %.0f MB, filled in %.0f ms (closed %.0f)\n", enc ? "encrypted" : "plain", (double)st.size / 1e6, filled, now() - t);
        double a[40], b[40], o[40];
        for (int i = 0; i < 40; i++) {
            double t0 = now();
            if (bd_pf_open(p, key, 0, &pf, &rep)) { printf("%s\n", rep.text); return; }
            double t1 = now();
            char q[100];
            snprintf(q, sizeof(q), "UPDATE f SET note=note+1 WHERE id=%u", 1 + rnd((uint32_t)mb * 5400));
            sql(pf, q);
            double t2 = now();
            bd_pf_close(pf, &rep);
            a[i] = now() - t0;
            b[i] = t2 - t1;
            o[i] = t1 - t0;
        }
        qsort(a, 40, sizeof(a[0]), by_time);
        qsort(b, 40, sizeof(b[0]), by_time);
        qsort(o, 40, sizeof(o[0]), by_time);
        printf("  open + one change + close: median %.2f ms (90%% %.2f); of it open %.2f, commit %.2f\n", a[20], a[36], o[20], b[20]);
        g_real_flush = 0;
        for (int i = 0; i < 40; i++) {
            double t0 = now();
            bd_pf_open(p, key, 0, &pf, &rep);
            sql(pf, "UPDATE f SET note=note+1 WHERE id=77");
            bd_pf_close(pf, &rep);
            a[i] = now() - t0;
        }
        g_real_flush = 1;
        qsort(a, 40, sizeof(a[0]), by_time);
        printf("  the same without the disk's flushes: median %.2f ms\n", a[20]);
        for (int lv = 0; lv <= (enc ? 2 : 0); lv++) {
            int is = bd_xseal_level(enc ? lv : 2);
            best = 1e9;
            for (int i = 0; i < 3; i++) {
                t = now();
                bd_pf_open(p, key, BD_PF_READ, &pf, &rep);
                sql(pf, scan);
                bd_pf_close(pf, NULL);
                if (now() - t < best) best = now() - t;
            }
            printf("  open and scan, cipher level %d: %.0f ms\n", is, best);
        }
        bd_pf_open(p, key, 0, &pf, &rep);
        t = now();
        bd_pf_verify(pf, NULL, NULL, &rep);
        printf("  every page checked: %.0f ms\n", now() - t);
        t = now();
        bd_pf_freeze(pf, &rep);
        FILE *f = bd_fopen(k, "wb");
        rc = bd_pf_pack(pf, NULL, 1, 0, to_file, f, &rep);
        bd_fsync(f);
        fclose(f);
        bd_pf_close(pf, NULL);
        bd_stat(k, &st);
        printf("  packed (%d): %.0f ms, %.0f MB\n", rc, now() - t, (double)st.size / 1e6);
        t = now();
        rc = bd_pf_unpack(k, key, NULL, &rep);
        printf("  the copy read through (%d): %.0f ms\n", rc, now() - t);
        t = now();
        bd_dbheader nh;
        header_for(&nh, !enc);
        rc = recrypt_at(p, key, &nh, enc ? NULL : g_key, &rep);
        printf("  encryption turned %s (%d): %.0f ms\n", enc ? "off" : "on", rc, now() - t);
        gone(p);
        gone(k);
    }
}

/* A reader's own changes stay in memory; commits that need not be on the disk
 * at once; and one that failed where nobody looked is told by the next flush. */
static void test_notes(int enc)
{
    const char *p = in_dir("notes.brodalf");
    bd_pf *pf;
    bd_pf_report rep;
    if (make_db(p, enc, &pf)) return;
    CHECK(sqlite3_exec(bd_pf_db(pf), "CREATE TABLE notes(a); INSERT INTO notes VALUES(1)", NULL, NULL, NULL) == SQLITE_OK, "notes");
    CHECK(bd_pf_lazy(pf, 1) == 0, "lazy already");
    for (int i = 0; i < 20; i++) CHECK(sqlite3_exec(bd_pf_db(pf), "INSERT INTO notes VALUES(2)", NULL, NULL, NULL) == SQLITE_OK, "note %d", i);
    CHECK(bd_pf_lazy(pf, 0) == 1, "lazy no more");
    CHECK(bd_pf_flush(pf, &rep) == 0, "%s", rep.text);
    CHECK(bd_pf_ready(pf) == 0 && bd_pf_there(pf), "ready");
    /* Refused from here on. */
    g_calls = 0;
    g_fail_on = 1;
    g_fail_at = 0;
    CHECK(sqlite3_exec(bd_pf_db(pf), "INSERT INTO notes VALUES(3)", NULL, NULL, NULL) != SQLITE_OK, "written all the same");
    g_fail_at = -1;
    CHECK(bd_pf_flush(pf, &rep) != 0, "the commit that failed is not told");
    CHECK(bd_pf_flush(pf, &rep) == 0, "told twice: %s", rep.text);
    CHECK(sqlite3_exec(bd_pf_db(pf), "INSERT INTO notes VALUES(4)", NULL, NULL, NULL) == SQLITE_OK, "%s", sqlite3_errmsg(bd_pf_db(pf)));
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    image im = {0}, after = {0};
    img_load(&im, p);
    CHECK(bd_pf_open(p, enc ? g_key : NULL, BD_PF_READ | BD_PF_SCRATCH, &pf, &rep) == 0, "%s", rep.text);
    CHECK(sqlite3_exec(bd_pf_db(pf), "DELETE FROM notes; INSERT INTO notes VALUES(5); CREATE TABLE more(b)", NULL, NULL, NULL) == SQLITE_OK, "%s",
          sqlite3_errmsg(bd_pf_db(pf)));
    CHECK(bd_pf_ready(pf) != 0, "a reader is ready to write");
    CHECK(bd_pf_close(pf, &rep) == 0, "%s", rep.text);
    img_load(&after, p);
    CHECK(im.n == after.n && memcmp(im.b, after.b, im.n) == 0, "a reader changed the file");
    CHECK(bd_pf_open(p, enc ? g_key : NULL, BD_PF_READ, &pf, &rep) == 0, "%s", rep.text);
    sqlite3_stmt *q;
    int n = -1;
    if (sqlite3_prepare_v2(bd_pf_db(pf), "SELECT count(*) FROM notes", -1, &q, NULL) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    CHECK(n == 22, "%d notes", n);
    bd_pf_close(pf, NULL);
    img_free(&im);
    img_free(&after);
}

/* Two commits that need not be on the disk at once, and a power cut that left
 * the second and not the first: the database is as before both, not damaged.
 * One that was flushed and is broken is damage. */
static void test_lazy_cut(int enc)
{
    const char *p = in_dir("notes.brodalf"), *w = in_dir("notes.brodalf-wal");
    for (int again = 0; again < 2; again++) { /* the second time in a log that a killed program left */
        bd_pf *pf;
        bd_pf_report rep;
        if (make_db(p, enc, &pf)) return;
        CHECK(change(pf, 1) == 0, "change");
        int last = g_commits - 1;
        image db = {0}, log = {0};
        if (again) {
            img_load(&db, p);
            img_load(&log, w);
            bd_pf_close(pf, NULL);
            img_store(&db, p);
            img_store(&log, w);
            CHECK(bd_pf_open(p, enc ? g_key : NULL, 0, &pf, &rep) == 0, "%s", rep.text);
        }
        bd_stat_t before, one, two;
        bd_pf_lazy(pf, 1);
        CHECK(bd_stat_ex(w, &before) == 0, "no log");
        CHECK(sql(pf, "CREATE TABLE lazy1(a)") == SQLITE_OK && bd_stat_ex(w, &one) == 0, "first");
        CHECK(sql(pf, "CREATE TABLE lazy2(a)") == SQLITE_OK && bd_stat_ex(w, &two) == 0, "second");
        CHECK(before.size < one.size && one.size < two.size, "the log did not grow: %lld %lld %lld", (long long)before.size,
              (long long)one.size, (long long)two.size);
        img_load(&db, p);
        img_load(&log, w);
        bd_pf_close(pf, NULL);
        memset(log.b + before.size, 0, 4096);
        img_store(&db, p);
        img_store(&log, w);
        CHECK(state_of(p, enc, BD_PF_READ, &rep, 1) == last, "looking at it: %s", rep.text);
        CHECK(state_of(p, enc, 0, &rep, 1) == last, "opened: %s", rep.text);
        img_free(&db);
        img_free(&log);
    }
}

/* ---- Stories ---------------------------------------------------------------------------- */

/* A long life of one database: changes that wait for the disk and such that
 * do not, transactions that spill and are taken back, foldings, copies of a
 * state held still, new headers, sessions, programs killed in the middle of
 * anything, flushes that fail, and power cuts, after which it goes on from
 * what the cut left. Beside that, cuts at any point that are only looked at. */
typedef struct {
    const char *p, *w, *q, *qw;
    int enc, first, looked, from, lazy;
    bd_pf *pf;
    image start[2], now[2], old;
    char what[4000]; /* the last steps */
} story;

static void story_say(story *s, const char *step)
{
    size_t n = strlen(s->what), m = strlen(step);
    if (n + m + 2 > 400) {
        size_t cut_off = n + m + 2 - 400;
        memmove(s->what, s->what + cut_off, n - cut_off + 1);
    }
    strcat(s->what, " ");
    strcat(s->what, step);
}

/* Everything that was committed is on the disk now. */
static void story_sure(void)
{
    if (g_commits && !g_dead)
        for (int c = g_commits - 1; c >= 0 && g_acked[c] < 0; c--)
            if (g_acked[c] == -2) {
                g_acked[c] = g_ops;
                break;
            }
}

static void story_change(story *s)
{
    int c = g_commits;
    if (c >= MAX_COMMITS - 2) return;
    if (change(s->pf, (int)rnd(8) == 0 ? 4 : (int)rnd(3) ? 0 : (int)rnd(4)) != 0) return;
    if (g_dead) g_acked[c] = -1;
    else if (s->lazy) g_acked[c] = -2; /* it need not last yet */
}

static void story_open(story *s)
{
    bd_pf_report rep;
    s->lazy = 0;
    int rc = bd_pf_open(s->p, s->enc ? g_key : NULL, 0, &s->pf, &rep);
    if (rc != 0) s->pf = NULL;
    CHECK(rc == 0 || g_dead, "open: %d %s", rc, rep.text);
    if (rc == 0 && rnd(2)) sql(s->pf, "PRAGMA cache_size=8");
    if (rc == 0 && rnd(2)) sql(s->pf, "PRAGMA wal_autocheckpoint=12");
}

static void story_look(story *s, int n)
{
    static const char *names[] = {"all written", "only what was flushed", "a mix", "a mix over old bytes", "a mix over old bytes"};
    int before = g_failed;
    int span = g_ops - s->from;
    for (int i = 0; i < n && g_failed < before + 3; i++, s->looked++) {
        int k = s->from + (int)rnd((uint32_t)span + 1), how = 1 + (int)rnd(4);
        int commits = g_commits;
        char at[256];
        cut(s->start, k, how, &s->old, s->now);
        img_store(&s->now[0], s->q);
        img_store(&s->now[1], s->qw);
        snprintf(at, sizeof(at), "%s", g_at);
        int rec = g_recording, dead = g_dead, die_in = g_die_in, bad = g_bad_flush;
        g_recording = g_dead = g_die_in = g_bad_flush = 0; /* this is another day */
        int f = g_failed;
        check_cut(s->q, s->enc, k, s->first, names[how]);
        if (g_failed > f) printf("  after:%s\n", s->what);
        g_recording = rec, g_dead = dead, g_die_in = die_in, g_bad_flush = bad;
        snprintf(g_at, sizeof(g_at), "%s", at);
        g_commits = commits;
    }
}

/* The program is gone; and the power with it, or not. */
static void story_end(story *s, int power)
{
    bd_pf_report rep;
    g_dead = 1;
    if (s->pf) bd_pf_close(s->pf, NULL);
    s->pf = NULL;
    g_die_in = g_dead = g_bad_flush = 0;
    if (power) {
        /* What is left goes on as if nothing else had ever been. */
        int least = s->first, k = g_ops;
        for (int c = s->first; c < g_commits; c++)
            if (g_acked[c] >= 0 && g_acked[c] <= k) least = c;
        cut(s->start, k, 1 + (int)rnd(4), &s->old, s->now);
        for (int i = 0; i < 2; i++) img_copy(&s->start[i], &s->now[i]);
        img_store(&s->start[0], s->p);
        img_store(&s->start[1], s->w);
        record_clear();
        int rec = g_recording;
        g_recording = 0;
        int a = state_of(s->p, s->enc, BD_PF_READ, &rep, 1);
        g_recording = rec;
        CHECK(a >= least, "after a cut: commit %d (%s), at least %d;%s", a, a < 0 ? rep.text : "", least, s->what);
        if (a < 0) return;
        s->first = a;
        g_commits = a + 1;
        g_acked[a] = 0;
        s->from = 0;
    } else {
        int rec = g_recording;
        g_recording = 0;
        int a = state_of(s->p, s->enc, BD_PF_READ, &rep, 1);
        g_recording = rec;
        CHECK(a >= s->first, "killed: %d (%s);%s", a, a < 0 ? rep.text : "", s->what);
        if (a < 0) return;
        if (g_acked[a] == -1) g_acked[a] = -2; /* it is there, and opening it makes it last */
        s->from = g_ops; /* the numbers go on: one told as failed may still come back in a cut before that */
    }
}

static int drop(void *ctx, const void *data, size_t n) { (void)ctx; (void)data; (void)n; return 0; }

static int test_story(int enc, int steps)
{
    story s;
    memset(&s, 0, sizeof(s));
    s.p = in_dir("cut.brodalf"), s.w = in_dir("cut.brodalf-wal"), s.q = in_dir("cut-now.brodalf"), s.qw = in_dir("cut-now.brodalf-wal");
    s.enc = enc;
    if (make_db(s.p, enc, &s.pf)) return 0;
    change(s.pf, 1);
    change(s.pf, 0);
    img_load(&s.old, s.w);
    bd_pf_close(s.pf, NULL);
    s.pf = NULL;
    s.first = g_commits - 1;
    g_acked[s.first] = 0;
    img_load(&s.start[0], s.p);
    img_load(&s.start[1], s.w);
    record_clear();
    g_recording = 1;
    g_real_flush = 0;
    int before = g_failed, cuts = 0, kills = 0;
    bd_pf_report rep;
    for (int n = 0; n < steps && g_failed == before; n++) {
        if (!s.pf) {
            story_say(&s, "open");
            story_open(&s);
            if (s.pf && !g_dead) story_sure();
        }
        if (!g_die_in && rnd(12) == 0) g_die_in = 1 + (int)rnd(rnd(2) ? 12 : 60); /* its end comes in the middle of something */
        if (s.pf && !g_dead) {
            switch (rnd(16)) {
            case 0:
                story_say(&s, "lazy");
                s.lazy = !s.lazy;
                bd_pf_lazy(s.pf, s.lazy);
                break;
            case 1:
                story_say(&s, "spill");
                sql(s.pf, "BEGIN; UPDATE t SET body=randomblob(length(body)); ROLLBACK;");
                break;
            case 2:
                story_say(&s, "flush");
                if (bd_pf_flush(s.pf, &rep) == 0) story_sure();
                break;
            case 3:
                story_say(&s, "fold");
                if (bd_pf_fold(s.pf, &rep) == 0) story_sure();
                break;
            case 4:
                story_say(&s, "freeze");
                if (bd_pf_freeze(s.pf, &rep) == 0) {
                    story_sure();
                    for (uint32_t i = rnd(4); i; i--) story_change(&s);
                    if (rnd(4) == 0) CHECK(bd_pf_pack(s.pf, NULL, 1, 1, drop, NULL, &rep) == 0 || g_dead, "pack: %s", rep.text);
                }
                bd_pf_thaw(s.pf);
                break;
            case 5: {
                bd_dbheader h = *bd_pf_header(s.pf);
                h.number++;
                story_say(&s, "header");
                bd_pf_set_header(s.pf, &h);
                break;
            }
            case 6:
                if (enc) {
                    uint8_t kb[96];
                    memset(kb, (int)rnd(256), 96);
                    story_say(&s, "keys");
                    (void)bd_pf_set_key_blocks(s.pf, kb, NULL, &rep);
                } else {
                    story_say(&s, "restart");
                    if (sql(s.pf, rnd(2) ? "PRAGMA wal_checkpoint(TRUNCATE)" : "PRAGMA wal_checkpoint(RESTART)") == SQLITE_OK) (void)0;
                }
                break;
            case 7:
                if (rnd(3) == 0) {
                    story_say(&s, "vacuum");
                    sql(s.pf, "VACUUM");
                } else if (!g_die_in && !g_bad_flush && rnd(4) == 0) {
                    /* Written anew, encrypted or not from now on: a cut in it
                     * is power_cut.py's; here the life goes on from it. */
                    bd_dbheader nh = *bd_pf_header(s.pf);
                    nh.flags = s.enc ? 0 : BD_DBH_ENCRYPTED;
                    story_say(&s, "recrypt");
                    g_recording = 0;
                    int rc = bd_pf_recrypt(s.pf, &nh, s.enc ? NULL : g_key, &rep);
                    CHECK(rc == 0, "recrypt: %d %s", rc, rep.text);
                    if (rc == 0) s.enc = !s.enc;
                    s.lazy = bd_pf_lazy(s.pf, 0);
                    bd_pf_lazy(s.pf, s.lazy);
                    record_clear();
                    g_recording = 1;
                    img_load(&s.start[0], s.p);
                    img_load(&s.start[1], s.w);
                    s.from = 0;
                    for (int c = g_commits - 1; c >= s.first; c--) /* the last that is there; all of it lasts */
                        if (g_acked[c] != -1) {
                            s.first = c;
                            break;
                        }
                    g_acked[s.first] = 0;
                }
                break;
            case 8:
                story_say(&s, "close");
                if (bd_pf_close(s.pf, &rep) == 0) story_sure();
                s.pf = NULL;
                break;
            case 9:
                if (rnd(2)) {
                    story_say(&s, "badflush");
                    g_bad_flush = 1;
                } else { /* one call refused, as by a disk that is full or fails once */
                    story_say(&s, "refused");
                    g_fail_on = 0;
                    g_fail_at = g_calls + (int)rnd(8);
                }
                story_change(&s);
                if (rnd(3) == 0 && bd_pf_fold(s.pf, &rep) == 0) story_sure();
                g_fail_at = -1;
                break;
            default: {
                char c[2] = {s.lazy ? 'l' : 'c', 0};
                story_say(&s, c);
                int was = g_commits;
                story_change(&s);
                if (g_commits > was && g_acked[was] >= 0) (void)0;
            }
            }
            if (g_bad_flush && rnd(2)) g_bad_flush = 0;
        }
        if (g_dead || rnd(40) == 0) {
            int power = rnd(2);
            story_look(&s, 4);
            story_say(&s, power ? "CUT" : "KILL");
            story_end(&s, power);
            if (power) cuts++;
            else kills++;
        } else if (rnd(3) == 0) {
            story_look(&s, 2);
        }
        if (g_commits > MAX_COMMITS - 20) break;
    }
    if (g_failed > before) printf("  the story:%s\n", s.what);
    g_dead = 1;
    if (s.pf) bd_pf_close(s.pf, NULL);
    g_dead = g_die_in = g_bad_flush = 0;
    g_recording = 0;
    g_real_flush = 1;
    g_at[0] = 0;
    record_clear();
    for (int i = 0; i < 2; i++) img_free(&s.start[i]), img_free(&s.now[i]);
    img_free(&s.old);
    (void)kills;
    return s.looked + cuts;
}

static void test_stories(int rounds)
{
    int looked = 0, before = g_failed;
    for (int i = 0; i < rounds && g_failed < before + 20; i++) {
        uint64_t seed = g_rnd;
        int f = g_failed;
        looked += test_story(i & 1, 120);
        if (g_failed > f) printf("  story %d began at %llu (BRODALF_PAGEFILE_STORY)\n", i, (unsigned long long)seed);
    }
    printf("stories: %d, %d cuts\n", rounds, looked);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 1024);
    g_self = argv[0];
    for (int i = 0; i < 32; i++) g_key[i] = (uint8_t)(i * 7 + 1), g_key2[i] = (uint8_t)(i * 5 + 3);
    if (argc >= 4 && !strcmp(argv[1], "try")) {
        bd_pf *pf;
        bd_pf_report rep;
        int rc = bd_pf_open(argv[2], g_key, strcmp(argv[3], "ro") ? 0 : BD_PF_READ, &pf, &rep);
        if (rc == 0) bd_pf_close(pf, NULL);
        return rc;
    }
    recorder_begin();
    if (argc >= 3 && !strcmp(argv[1], "bench")) {
        bench(argv[2], argc > 3 ? atoi(argv[3]) : 100);
        return 0;
    }
    const char *only = argc >= 3 && !strcmp(argv[1], "-n") ? argv[2] : "";
    const char *seed = getenv("BRODALF_PAGEFILE_SEED"), *steps = getenv("BRODALF_PAGEFILE_STEP");
    if (seed) g_rnd ^= (uint64_t)strtoull(seed, NULL, 10) * 0x9e3779b97f4a7c15ull;
    int step = steps ? atoi(steps) : 5; /* of the calls and writes, every one with 1 */
    char tmp[900];
    if (getenv("BRODALF_PAGEFILE_DIR")) snprintf(tmp, sizeof(tmp), "%s", getenv("BRODALF_PAGEFILE_DIR"));
    else bd_temp_dir(tmp, sizeof(tmp));
    uint32_t own = 0;
    bd_random_bytes(&own, sizeof(own));
    snprintf(g_dir, sizeof(g_dir), "%s%cbrodalf-pagefile-%08x", tmp, BD_SEP, own);
    if (bd_mkdirs(g_dir) != 0) {
        printf("cannot make %s\n", g_dir);
        return 1;
    }
#define PART(name, call)                                                                                               \
    if (!*only || !strcmp(only, name)) {                                                                               \
        double t0 = now();                                                                                             \
        call;                                                                                                          \
        printf("%s: %.1f s, %d checks so far, %d failed\n", name, (now() - t0) / 1000, g_checks, g_failed);             \
    }
    PART("cipher", test_cipher())
    PART("header", test_header())
    for (int fan = 0; fan < 2; fan++) {
        bd_test_pf_fan = fan ? 4 : 0; /* a small database with three levels of guards */
        printf("guard pages of %s entries\n", fan ? "4" : "252");
        PART("use", { test_use(0); test_use(1); })
        PART("readonly", { test_read_only(0); test_read_only(1); })
    }
    PART("passphrase", test_passphrase())
    PART("beside", { test_beside(0); test_beside(1); })
    PART("clear", test_nothing_in_clear())
    PART("two", test_two())
    PART("notes", { test_notes(0); test_notes(1); })
    PART("lazy", { test_lazy_cut(0); test_lazy_cut(1); })
    PART("locks", test_lock_block())
    bd_test_pf_fan = 6;
    PART("damage", { test_damage(0); test_damage(1); })
    PART("refused", { test_refused(0, step); test_refused(1, step * 2); })
    PART("cuts", { test_cuts(0, step); test_cuts(1, step * 2); })
    const char *stories = getenv("BRODALF_PAGEFILE_STORIES"), *one_story = getenv("BRODALF_PAGEFILE_STORY");
    if (one_story) g_rnd = (uint64_t)strtoull(one_story, NULL, 10);
    PART("stories", test_stories(one_story ? 2 : stories ? atoi(stories) : 40))
    PART("killed", { test_kill_then_cut(0, step == 1 ? 12 : 3); test_kill_then_cut(1, step == 1 ? 12 : 3); })
    static const char *left[] = {"use.brodalf", "copy.brodalf", "back.brodalf", "copy-damaged.brodalf", "clear.brodalf", "clear-copy.brodalf",
                                 "two.brodalf", "text.brodalf", "ro.brodalf", "ro-copy.brodalf", "ro-back.brodalf", "cut.brodalf",
                                 "cut-now.brodalf", "full.brodalf", "bad.brodalf", "locks.brodalf", "notes.brodalf"};
    if (!g_failed) {
        for (size_t i = 0; i < sizeof(left) / sizeof(left[0]); i++) gone(in_dir(left[i]));
        CHECK(bd_rmdir_empty(g_dir) == 0, "something is left over in %s", g_dir);
    }
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
