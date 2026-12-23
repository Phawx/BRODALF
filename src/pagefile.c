/* See pagefile.h. How the file lies on the disk, in blocks of one page (4 KB):
 *
 *   header 0, header 1 (dbheader.c)
 *   node:  two places for a guard page over 252 leaves    } again every 252
 *     leaf:  two places for a guard page over 252 pages   } leaves
 *       252 pages of the database                         } again
 *
 * A page is SQLite's 4,032 bytes, 24 zeros and the check (below). SQLite is
 * told that 64 bytes of each page are not its own (its "reserved" bytes).
 * A guard page is 252 entries of 16 bytes: the first 15 of the check that
 * the page below has now, and which of its two places holds it (1 or 2; for
 * a page of the database always 1; 0: never written). The header has the
 * entries of the nodes. The block with SQLite's lock bytes (at 1 GB) is left
 * out, since Windows lets nobody read there while they are locked.
 *
 * Folding the log into the file writes pages in place, then guards into the
 * place each did not have, then the header that was not the newest, then
 * flushes once. Until that flush is done the log stays. So a cut leaves
 * either the old header with its guards untouched, or the new one; and every
 * page that may be half written is in the log, whole.
 *
 * The log (<file>-wal) is SQLite's, laid out so that no two commits share a
 * disk sector: a head of 8 KB, holding the log's id and SQLite's own 32 bytes
 * twice, then a block for each frame: 4,032 bytes of page, the frame's
 * header, the check. A frame also says how many frames before it were flushed
 * when it was written: a broken frame below that is damage, not a cut.
 *
 * The check, 40 bytes: encrypted, a random nonce (24) and Poly1305's tag
 * (16); else BLAKE3 (32) and zeros (8). It covers what kind of block it is,
 * its number, the file's id and, for the log, the log's id. */
#include "pagefile.h"

#include "blake3.h"
#include "fastseal.h"
#include "monocypher.h"
#include "platform.h"
#include "zstd.h"

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

enum {
    PAGE = 4096,
    CHECK = 40,
    FRAME_HEAD = 24,
    RESERVED = CHECK + FRAME_HEAD, /* of each page, kept from SQLite */
    BODY = PAGE - CHECK,           /* what a check covers */
    USABLE = PAGE - RESERVED,
    FAN = USABLE / 16,             /* 252 */
    HEAD_BLOCKS = 2,
    LOG_HEAD = 8192,               /* bytes before a log's first frame */
    LOG_COPY = 4096,               /* where the head is again */
    LOG_HEAD_USED = 512,           /* one sector: written whole or not at all */
    FRAME = FRAME_HEAD + PAGE,     /* a frame as SQLite sees it */
    WAL_HEAD = 32,
    GATHER = 256,                  /* blocks written in one call: 1 MB */
    FOLD_AT = 4096,                /* frames in the log: 16 MB */
    AHEAD = 64                     /* blocks read in one call: 256 KB */
};
#define LOCK_BYTES 0x40000000 /* SQLite's PENDING_BYTE */
#ifdef _WIN32
#define ONE_CALL (1024 * 1024)
#else
#define ONE_CALL (64 * 1024) /* SQLite's layer for Unix takes at most 128 KB less a byte */
#endif

uint32_t bd_test_pf_fan = 0, bd_test_pf_lock_block = 0;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static void put_le32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static uint64_t le64(const uint8_t *p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }
static void put_le64(uint8_t *p, uint64_t v)
{
    put_le32(p, (uint32_t)v);
    put_le32(p + 4, (uint32_t)(v >> 32));
}
static int all_zero(const uint8_t *p, size_t n)
{
    return n == 0 || (p[0] == 0 && memcmp(p, p + 1, n - 1) == 0);
}

/* ---- Sealing a block ------------------------------------------------------- */

enum { K_PAGE = 1, K_LEAF, K_NODE, K_FRAME, K_LOG, K_TEMP, K_PACK };

typedef struct {
    int on;           /* encrypted */
    uint8_t key[32];  /* of this file: made from the master key and the file's id */
    uint8_t id[16];   /* the file */
    uint8_t rnd[1536]; /* random bytes for nonces, used from the end */
    size_t left;
} crypt;

static void crypt_set(crypt *c, const uint8_t *master, const uint8_t id[16])
{
    memset(c, 0, sizeof(*c));
    memcpy(c->id, id, 16);
    if (!master) return;
    c->on = 1;
    bd_secret_lock(c->key, sizeof(c->key));
    blake3_hasher h;
    blake3_hasher_init_derive_key(&h, "BRODALF database pages, format 2");
    blake3_hasher_update(&h, master, 32);
    blake3_hasher_update(&h, id, 16);
    blake3_hasher_finalize(&h, c->key, 32);
    crypto_wipe(&h, sizeof(h));
}

static void crypt_end(crypt *c)
{
    if (c->on) bd_secret_unlock(c->key, sizeof(c->key));
    crypto_wipe(c, sizeof(*c));
}

/* What a check is bound to beside the bytes. */
static void bound_to(const crypt *c, int kind, uint64_t n, const uint8_t *extra, uint8_t ad[41])
{
    ad[0] = (uint8_t)kind;
    put_le64(ad + 1, n);
    memcpy(ad + 9, c->id, 16);
    if (extra) memcpy(ad + 25, extra, 16);
    else memset(ad + 25, 0, 16);
}

/* BLAKE3 of the bytes with what they are bound to in the check's place, so
 * that a page is hashed as 4,096 bytes in one go, which BLAKE3 does four
 * times faster than in pieces. The check's 40 bytes at b + body are changed. */
static void plain_check(const uint8_t ad[41], uint8_t *b, size_t body, uint8_t out[32])
{
    blake3_hasher h;
    blake3_hasher_init_keyed(&h, ad + 9); /* the ids; no secret */
    memset(b + body, 0, CHECK);
    memcpy(b + body, ad, 9);
    blake3_hasher_update(&h, b, body + CHECK);
    blake3_hasher_finalize(&h, out, 32);
}

/* body bytes at b, the check after them. 0, or -1: no random numbers. */
static int seal(crypt *c, int kind, uint64_t n, const uint8_t *extra, uint8_t *b, size_t body)
{
    uint8_t ad[41], *check = b + body;
    bound_to(c, kind, n, extra, ad);
    if (!c->on) {
        uint8_t sum[32];
        plain_check(ad, b, body, sum);
        memcpy(check, sum, 32);
        memset(check + 32, 0, 8);
        return 0;
    }
    if (!c->left) {
        if (bd_random_bytes(c->rnd, sizeof(c->rnd)) != 0) return -1;
        c->left = sizeof(c->rnd);
    }
    c->left -= 24;
    memcpy(check, c->rnd + c->left, 24);
    bd_xseal(b, check + 24, c->key, check, ad, sizeof(ad), b, body);
    return 0;
}

/* 0 and the bytes in clear, or -1: not what was sealed there. */
static int unseal(const crypt *c, int kind, uint64_t n, const uint8_t *extra, uint8_t *b, size_t body)
{
    uint8_t ad[41], want[32], *check = b + body;
    bound_to(c, kind, n, extra, ad);
    if (c->on) return bd_xopen(b, check + 24, c->key, check, ad, sizeof(ad), b, body);
    uint8_t was[CHECK];
    memcpy(was, check, CHECK);
    plain_check(ad, b, body, want);
    memcpy(check, was, CHECK);
    return memcmp(want, check, 32) == 0 && all_zero(check + 32, 8) ? 0 : -1;
}

/* An entry for a sealed block: the start of its check, and its place. */
static void entry_of(const crypt *c, const uint8_t *check, int place, uint8_t e[16])
{
    memcpy(e, check + (c->on ? 24 : 0), 15);
    e[15] = (uint8_t)place;
}
static int entry_fits(const crypt *c, const uint8_t *check, const uint8_t e[16])
{
    return memcmp(e, check + (c->on ? 24 : 0), 15) == 0;
}

/* ---- The open file ----------------------------------------------------------- */

typedef struct {
    uint8_t *e;      /* its entries; NULL: not read yet */
    uint8_t durable; /* the place that is on the disk for sure; 0 none */
    uint8_t written; /* the place it was last written to */
    uint8_t dirty;
    uint8_t unknown; /* salvage: it cannot be read */
} guard;

typedef struct {
    sqlite3_file *f;
    int open;
    int fresh;         /* made in this session with nothing before it: its head needs no flush of its own */
    int begun;         /* it has a head */
    uint8_t head[WAL_HEAD]; /* SQLite's */
    uint8_t id[16];
    uint64_t gen;
    uint32_t n;         /* frames in it */
    uint32_t commit_end; /* up to the last commit written, */
    uint32_t committed; /* and up to the last that returned: on the disk, unless it may be lost (bd_pf_lazy) */
    uint32_t flushed;   /* on the disk for sure, flushed since the file was opened: what later frames say of those before */
    uint32_t folded;    /* in the file, for sure */
    uint32_t page1;     /* in a log a crash left: the frame with the newest first page, + 1 */
    int dirty, marked, grown;
    int flush_failed;   /* since frame number flushed: the system may have given up what it was to write */
    uint8_t *buf;       /* GATHER blocks as they are on the disk: */
    uint32_t at, cnt, done; /* frames at.. at+cnt, of them done handed over */
    int asm_have;       /* a frame's header waits for its page */
    uint32_t asm_frame;
    uint8_t asm_head[FRAME_HEAD];
} log_file;

struct bd_pf {
    bd_pf *next; /* open files */
    int id;
    char *path;  /* as given */
    char *name;  /* for SQLite's layer: sqlite3_create_filename */
    const char *log_name;
    sqlite3_vfs *os;
    sqlite3_file *f;
    int open, locked;
    int ro, salvage, flush_volume;
    sqlite3_mutex *m;
    crypt c;
    int have_key;
    uint8_t master[32];
    uint32_t fan;
    uint64_t lock_block;

    bd_dbheader h;      /* as it is now */
    bd_dbheader on_disk; /* as it is on the disk for sure, */
    int place;          /* and in which of the two places */
    uint64_t seq;       /* the highest written */
    int staged;         /* h has news of its own */
    int data_dirty;     /* pages written since the last good flush */
    int twin_ok;        /* both headers say the same */
    int grown;
    guard *leaf;
    uint32_t n_leaf;
    guard node[BD_DBH_ROOTS];
    int frozen;

    uint8_t *w;         /* GATHER blocks to write, */
    uint64_t w_at;      /* from this block on */
    uint32_t w_n;
    uint8_t *r;         /* AHEAD blocks as read */
    uint64_t r_at, r_next;
    uint32_t r_n, r_run;
    uint8_t *one;       /* a block for guards, a page for odd reads */

    log_file log;
    uint32_t *map;      /* read-only with a log: page -> frame + 1 */
    uint32_t map_n;

    sqlite3 *db;
    int lazy;            /* commits are not flushed one by one */
    int lost_rc;         /* the last commit that failed since bd_pf_flush: SQLite's code */
    int dead;            /* the file could not be opened again (bd_pf_recrypt) */
    int away;            /* reading or writing it failed, and not for want of room or a right: bd_pf_away */
    int scratch;         /* read-only, but what is changed is kept here, */
    uint8_t **over;      /* page by page, */
    uint32_t over_n;
    uint32_t own_pages;  /* and the file itself has this many */

    int damaged;
    bd_pf_report damage;
};

static bd_pf *g_open;
static int g_next_id = 1;

static void lock_list(void) { sqlite3_mutex_enter(sqlite3_mutex_alloc(SQLITE_MUTEX_STATIC_APP2)); }
static void unlock_list(void) { sqlite3_mutex_leave(sqlite3_mutex_alloc(SQLITE_MUTEX_STATIC_APP2)); }

static int say(bd_pf_report *rep, int code, const char *fmt, ...)
{
    if (rep) {
        va_list ap;
        va_start(ap, fmt);
        rep->code = code;
        vsnprintf(rep->text, sizeof(rep->text), fmt, ap);
        va_end(ap);
    }
    return code;
}

/* The first damage met is kept. Always SQLITE_IOERR_DATA. */
static int hurt(bd_pf *pf, uint32_t page, const char *fmt, ...)
{
    if (!pf->damaged) {
        va_list ap;
        va_start(ap, fmt);
        pf->damaged = 1;
        pf->damage.code = BD_PF_DAMAGED;
        pf->damage.page = page;
        vsnprintf(pf->damage.text, sizeof(pf->damage.text), fmt, ap);
        va_end(ap);
    }
    return SQLITE_IOERR_DATA;
}

/* rc of a read, write or flush asked for by SQLite. One the disk refused for
 * another cause than its room or a right leaves the file as a disk pulled out
 * does: the handle may never work again, also when the disk is back. */
static int asked(bd_pf *pf, int rc)
{
    if ((rc & 0xff) != SQLITE_IOERR || rc == SQLITE_IOERR_SHORT_READ || rc == SQLITE_IOERR_DATA || pf->away) return rc;
    int e = pf->os->xGetLastError ? pf->os->xGetLastError(pf->os, 0, NULL) : 0;
#ifdef _WIN32
    /* ERROR_ACCESS_DENIED, _WRITE_PROTECT, _SHARING_VIOLATION, _LOCK_VIOLATION, _HANDLE_DISK_FULL, _DISK_FULL */
    if (e == 5 || e == 19 || e == 32 || e == 33 || e == 39 || e == 112) return rc;
#else
    if (e == ENOSPC || e == EACCES || e == EPERM || e == EROFS) return rc;
#endif
    pf->away = 1;
    return rc;
}

/* What a step's SQLite code means for the caller. */
static int say_rc(bd_pf *pf, bd_pf_report *rep, int rc, const char *doing)
{
    if (pf && pf->damaged && rc != SQLITE_FULL) {
        if (rep) {
            int tail = rep->log_tail, rec = rep->recovered;
            *rep = pf->damage;
            rep->log_tail = tail;
            rep->recovered = rec;
        }
        return BD_PF_DAMAGED;
    }
    int e = pf && pf->os->xGetLastError ? pf->os->xGetLastError(pf->os, 0, NULL) : 0;
    /* What SQLite makes of a page it could not read is no word on the file. */
    if (pf && pf->away && rc != SQLITE_FULL && rc != SQLITE_NOMEM) rc = SQLITE_IOERR;
    switch (rc & 0xff) {
    case SQLITE_NOMEM: return say(rep, BD_PF_NOMEM, "out of memory");
    case SQLITE_FULL: return say(rep, BD_PF_FULL, "the disk is full (%s)", doing);
    case SQLITE_BUSY: case SQLITE_LOCKED: return say(rep, BD_PF_BUSY, "the database is in use (%s)", doing);
    case SQLITE_CORRUPT: case SQLITE_NOTADB:
        return say(rep, BD_PF_DAMAGED, "the database is not whole (%s)", doing);
    case SQLITE_IOERR: case SQLITE_CANTOPEN: case SQLITE_READONLY:
        return say(rep, BD_PF_IO, "the disk or the system refused (%s; code %d, system error %d)", doing, rc, e);
    }
    return say(rep, BD_PF_DB, "%s failed (code %d%s%s)", doing, rc, pf && pf->db ? ": " : "",
               pf && pf->db ? sqlite3_errmsg(pf->db) : "");
}

/* ---- Blocks of the file -------------------------------------------------------- */

static uint32_t n_leaves(const bd_pf *pf, uint32_t pages) { return pages ? (pages - 1) / pf->fan + 1 : 0; }
static uint64_t node_block(const bd_pf *pf, uint32_t m) /* its first place */
{
    return HEAD_BLOCKS + (uint64_t)m * (2 + (uint64_t)pf->fan * (pf->fan + 2));
}
static uint64_t leaf_block(const bd_pf *pf, uint32_t l)
{
    return node_block(pf, l / pf->fan) + 2 + (uint64_t)(l % pf->fan) * (pf->fan + 2);
}
static uint64_t page_block(const bd_pf *pf, uint32_t pgno)
{
    return leaf_block(pf, (pgno - 1) / pf->fan) + 2 + (pgno - 1) % pf->fan;
}
static uint32_t most_pages(const bd_pf *pf)
{
    uint64_t n = (uint64_t)BD_DBH_ROOTS * pf->fan * pf->fan;
    return n > 0xfffffff0u ? 0xfffffff0u : (uint32_t)n;
}
static sqlite3_int64 offset_of(const bd_pf *pf, uint64_t block)
{
    return (sqlite3_int64)(block >= pf->lock_block ? block + 1 : block) * PAGE;
}

/* Reads and writes of any length through SQLite's layer. A read past the
 * end gives zeros. */
static int os_read(sqlite3_file *f, uint8_t *b, size_t n, sqlite3_int64 at)
{
    while (n) {
        int one = n > ONE_CALL ? ONE_CALL : (int)n;
        int rc = f->pMethods->xRead(f, b, one, at);
        if (rc == SQLITE_IOERR_SHORT_READ) {
            memset(b + one, 0, n - (size_t)one);
            return SQLITE_OK; /* it filled up with zeros itself */
        }
        if (rc != SQLITE_OK) return rc;
        b += one;
        at += one;
        n -= (size_t)one;
    }
    return SQLITE_OK;
}
static int os_write(sqlite3_file *f, const uint8_t *b, size_t n, sqlite3_int64 at)
{
    while (n) {
        int one = n > ONE_CALL ? ONE_CALL : (int)n;
        int rc = f->pMethods->xWrite(f, b, one, at);
        if (rc != SQLITE_OK) return rc;
        b += one;
        at += one;
        n -= (size_t)one;
    }
    return SQLITE_OK;
}

static int blocks_io(bd_pf *pf, int write, uint64_t block, uint32_t n, uint8_t *b)
{
    while (n) {
        uint32_t one = n;
        if (block < pf->lock_block && block + n > pf->lock_block) one = (uint32_t)(pf->lock_block - block);
        int rc = write ? os_write(pf->f, b, (size_t)one * PAGE, offset_of(pf, block))
                       : os_read(pf->f, b, (size_t)one * PAGE, offset_of(pf, block));
        if (rc != SQLITE_OK) return rc;
        block += one;
        b += (size_t)one * PAGE;
        n -= one;
    }
    return SQLITE_OK;
}

static int flush_gathered(bd_pf *pf)
{
    if (!pf->w_n) return SQLITE_OK;
    int rc = blocks_io(pf, 1, pf->w_at, pf->w_n, pf->w);
    pf->w_n = 0; /* on an error the folding fails, and is done again whole */
    pf->grown = 1;
    return rc;
}

/* One block as it is on the disk; many at once when they are read in order. */
static int read_block(bd_pf *pf, uint64_t block, uint8_t *b)
{
    int rc;
    if (pf->w_n && block >= pf->w_at && block < pf->w_at + pf->w_n) {
        memcpy(b, pf->w + (size_t)(block - pf->w_at) * PAGE, PAGE);
        return SQLITE_OK;
    }
    if (pf->r_n && block >= pf->r_at && block < pf->r_at + pf->r_n) {
        memcpy(b, pf->r + (size_t)(block - pf->r_at) * PAGE, PAGE);
        pf->r_next = block + 1;
        return SQLITE_OK;
    }
    pf->r_run = block >= pf->r_next && block <= pf->r_next + 4 ? pf->r_run + 1 : 0;
    pf->r_next = block + 1;
    uint32_t n = pf->r_run < 2 ? 1 : pf->r_run < 6 ? 4u << (pf->r_run - 2) : AHEAD;
    if (n > 1 && !pf->r) pf->r = sqlite3_malloc64((sqlite3_uint64)AHEAD * PAGE);
    if (n == 1 || !pf->r) return blocks_io(pf, 0, block, 1, b);
    pf->r_n = 0;
    if ((rc = blocks_io(pf, 0, block, n, pf->r)) != SQLITE_OK) return rc;
    pf->r_at = block;
    pf->r_n = n;
    memcpy(b, pf->r, PAGE);
    return SQLITE_OK;
}

/* ---- Guards ---------------------------------------------------------------------- */

static int guard_read(bd_pf *pf, guard *g, int kind, uint32_t n, const uint8_t want[16], uint64_t first)
{
    if (g->e) return SQLITE_OK;
    uint8_t *e = sqlite3_malloc(PAGE);
    if (!e) return SQLITE_NOMEM;
    memset(e, 0, PAGE);
    if (want[15] == 0) {
        g->e = e;
        return SQLITE_OK;
    }
    int rc = want[15] > 2 ? SQLITE_OK : read_block(pf, first + want[15] - 1u, e);
    if (rc != SQLITE_OK) {
        sqlite3_free(e);
        return rc;
    }
    int fits = want[15] <= 2 && entry_fits(&pf->c, e + BODY, want);
    if (!fits || unseal(&pf->c, kind, n, NULL, e, BODY) != 0) {
        if (pf->salvage) {
            memset(e, 0, PAGE);
            g->e = e;
            g->unknown = 1;
            return SQLITE_OK;
        }
        sqlite3_free(e);
        return hurt(pf, 0, "a guard page (%s %u) is damaged", kind == K_LEAF ? "leaf" : "node", (unsigned)n);
    }
    memset(e + USABLE, 0, RESERVED);
    g->e = e;
    g->durable = g->written = want[15];
    return SQLITE_OK;
}

static int leaf_get(bd_pf *pf, uint32_t l, guard **out)
{
    if (l >= pf->n_leaf) {
        uint32_t cap = pf->n_leaf ? pf->n_leaf * 2 : 64;
        while (cap <= l) cap *= 2;
        guard *g = sqlite3_realloc64(pf->leaf, (sqlite3_uint64)cap * sizeof(*g));
        if (!g) return SQLITE_NOMEM;
        memset(g + pf->n_leaf, 0, (size_t)(cap - pf->n_leaf) * sizeof(*g));
        pf->leaf = g;
        pf->n_leaf = cap;
    }
    guard *g = &pf->leaf[l], *up = &pf->node[l / pf->fan];
    *out = g;
    if (g->e) return SQLITE_OK;
    int rc = guard_read(pf, up, K_NODE, l / pf->fan, pf->h.root[l / pf->fan], node_block(pf, l / pf->fan));
    if (rc != SQLITE_OK) return rc;
    if (up->unknown) {
        static const uint8_t none[16];
        rc = guard_read(pf, g, K_LEAF, l, none, 0);
        g->unknown = 1;
        return rc;
    }
    return guard_read(pf, g, K_LEAF, l, up->e + 16 * (size_t)(l % pf->fan), leaf_block(pf, l));
}

static void guards_forget(bd_pf *pf)
{
    for (uint32_t i = 0; i < pf->n_leaf; i++) sqlite3_free(pf->leaf[i].e);
    sqlite3_free(pf->leaf);
    pf->leaf = NULL;
    pf->n_leaf = 0;
    for (int i = 0; i < BD_DBH_ROOTS; i++) sqlite3_free(pf->node[i].e);
    memset(pf->node, 0, sizeof(pf->node));
}

/* Every guard page, read and checked. */
static int guards_check(bd_pf *pf)
{
    uint32_t n = n_leaves(pf, pf->h.n_pages);
    guard *g;
    int rc = SQLITE_OK;
    for (uint32_t l = 0; l < n && rc == SQLITE_OK; l++) rc = leaf_get(pf, l, &g);
    return rc;
}

/* ---- Pages -------------------------------------------------------------------------- */

static int log_frame_get(bd_pf *pf, uint32_t frame, uint8_t *head, uint8_t *page);
static int log_sync(bd_pf *pf);

/* Page pgno as SQLite wants it. *absent: it was never written (zeros). */
static int page_get(bd_pf *pf, uint32_t pgno, uint8_t *out, int *absent)
{
    int rc;
    if (absent) *absent = 0;
    if (pgno <= pf->map_n && pf->map[pgno - 1]) {
        uint8_t head[FRAME_HEAD];
        rc = log_frame_get(pf, pf->map[pgno - 1] - 1, head, out);
    } else {
        guard *g;
        if ((rc = leaf_get(pf, (pgno - 1) / pf->fan, &g)) != SQLITE_OK) return rc;
        const uint8_t *e = g->e + 16 * (size_t)((pgno - 1) % pf->fan);
        if (!g->unknown && e[15] == 0) {
            memset(out, 0, PAGE);
            if (absent) *absent = 1;
            return SQLITE_OK;
        }
        if ((rc = read_block(pf, page_block(pf, pgno), out)) != SQLITE_OK) return rc;
        int fits = g->unknown || entry_fits(&pf->c, out + BODY, e);
        if (unseal(&pf->c, K_PAGE, pgno, NULL, out, BODY) != 0) {
            int empty = all_zero(out, PAGE);
            memset(out, 0, PAGE);
            return hurt(pf, pgno, empty ? "page %u is missing: the file ends too early or was not written there"
                                        : "page %u is damaged, or belongs to another place", (unsigned)pgno);
        }
        if (!fits && !pf->salvage) {
            memset(out, 0, PAGE);
            return hurt(pf, pgno, "page %u is an older state of itself: something put it back, or the disk lost a write", (unsigned)pgno);
        }
        memset(out + USABLE, 0, RESERVED);
    }
    /* Read-only there is no log for SQLite: the pages it is given are the
     * newest. So it is told of a database without one. */
    if (rc == SQLITE_OK && pgno == 1 && pf->ro) out[18] = out[19] = 1;
    return rc;
}

static int page_put(bd_pf *pf, uint32_t pgno, const uint8_t *in)
{
    guard *g;
    int rc;
    if (pgno == 0 || pgno > most_pages(pf)) return SQLITE_FULL;
    /* A page is written in its place only when the log that has it whole is
     * on the disk, also where commits are not flushed (bd_pf_lazy). */
    if (pf->log.begun && pf->log.dirty && (rc = log_sync(pf)) != SQLITE_OK) return rc;
    if ((rc = leaf_get(pf, (pgno - 1) / pf->fan, &g)) != SQLITE_OK) return rc;
    if (!pf->w && !(pf->w = sqlite3_malloc64((sqlite3_uint64)GATHER * PAGE))) return SQLITE_NOMEM;
    uint64_t block = page_block(pf, pgno);
    if (pf->w_n && (block != pf->w_at + pf->w_n || pf->w_n == GATHER) && (rc = flush_gathered(pf)) != SQLITE_OK) return rc;
    uint8_t *b = pf->w + (size_t)pf->w_n * PAGE;
    memcpy(b, in, USABLE);
    memset(b + USABLE, 0, RESERVED);
    if (seal(&pf->c, K_PAGE, pgno, NULL, b, BODY) != 0) return SQLITE_IOERR_WRITE;
    if (!pf->w_n) pf->w_at = block;
    pf->w_n++;
    pf->r_n = 0;
    entry_of(&pf->c, b + BODY, 1, g->e + 16 * (size_t)((pgno - 1) % pf->fan));
    g->dirty = 1;
    pf->data_dirty = 1;
    if (pgno > pf->h.n_pages) pf->h.n_pages = pgno;
    return SQLITE_OK;
}

/* The database has n pages from now on; the file gets shorter once that is
 * on the disk. */
static int pages_cut(bd_pf *pf, uint32_t n)
{
    guard *g;
    int rc;
    if (n >= pf->h.n_pages) return SQLITE_OK;
    uint32_t keep = n_leaves(pf, n), had = n_leaves(pf, pf->h.n_pages);
    if (n % pf->fan) {
        if ((rc = leaf_get(pf, keep - 1, &g)) != SQLITE_OK) return rc;
        memset(g->e + 16 * (size_t)(n % pf->fan), 0, 16 * (size_t)(pf->fan - n % pf->fan));
        g->dirty = 1;
    }
    for (uint32_t l = keep; l < had; l++) {
        /* Its node says "none" from now on; its place on the disk stays
         * known, for a leaf that comes again. */
        if ((rc = leaf_get(pf, l, &g)) != SQLITE_OK) return rc;
        memset(g->e, 0, USABLE);
        g->dirty = 1;
    }
    pf->h.n_pages = n;
    pf->data_dirty = 1;
    return SQLITE_OK;
}

/* ---- Making it last -------------------------------------------------------------------- */

static int os_sync(bd_pf *pf, sqlite3_file *f, int *grown)
{
    int rc = f->pMethods->xSync(f, SQLITE_SYNC_FULL);
    /* FAT and exFAT keep a file's length and its chain of clusters in tables
     * of the volume, and no log of either. */
    if (rc == SQLITE_OK && pf->flush_volume && *grown && bd_fsync_volume(pf->path) < 0) rc = SQLITE_IOERR_FSYNC;
    if (rc == SQLITE_OK) *grown = 0;
    return rc;
}

static int header_write(bd_pf *pf, const bd_dbheader *h, int place)
{
    uint8_t b[BD_DBH_SIZE];
    bd_dbh_encode(h, pf->have_key ? pf->master : NULL, b);
    return os_write(pf->f, b, sizeof(b), (sqlite3_int64)place * BD_DBH_SIZE);
}

static int guard_write(bd_pf *pf, guard *g, int kind, uint32_t n, uint64_t first, uint8_t up[16])
{
    int place = g->durable == 1 ? 2 : 1;
    memcpy(pf->one, g->e, PAGE);
    if (seal(&pf->c, kind, n, NULL, pf->one, BODY) != 0) return SQLITE_IOERR_WRITE;
    entry_of(&pf->c, pf->one + BODY, place, up);
    g->written = (uint8_t)place;
    pf->r_n = 0;
    return blocks_io(pf, 1, first + (uint64_t)place - 1u, 1, pf->one);
}

/* Everything written so far becomes the file's state: guards, header, one
 * flush. need_log: commits in the log are not in the file yet. */
static int make_last(bd_pf *pf, int need_log)
{
    int rc = flush_gathered(pf);
    if (rc != SQLITE_OK || (!pf->data_dirty && !pf->staged)) return rc;
    if (need_log && (rc = log_sync(pf)) != SQLITE_OK) return rc;
    for (uint32_t l = 0; l < pf->n_leaf; l++) {
        guard *g = &pf->leaf[l], *up = &pf->node[l / pf->fan];
        if (!g->dirty) continue;
        uint8_t *e = up->e + 16 * (size_t)(l % pf->fan);
        up->dirty = 1;
        if (all_zero(g->e, USABLE)) {
            memset(e, 0, 16);
            g->written = g->durable;
        } else if ((rc = guard_write(pf, g, K_LEAF, l, leaf_block(pf, l), e)) != SQLITE_OK) {
            return rc;
        }
    }
    for (uint32_t m = 0; m < BD_DBH_ROOTS; m++) {
        guard *g = &pf->node[m];
        if (!g->dirty) continue;
        if (all_zero(g->e, USABLE)) {
            memset(pf->h.root[m], 0, 16);
            g->written = g->durable;
        } else if ((rc = guard_write(pf, g, K_NODE, m, node_block(pf, m), pf->h.root[m])) != SQLITE_OK) {
            return rc;
        }
    }
    bd_dbheader h = pf->h;
    h.flags &= ~(uint32_t)(BD_DBH_TWIN | BD_DBH_LOG_NEEDED);
    if (need_log) h.flags |= BD_DBH_LOG_NEEDED;
    if (pf->log.begun && (pf->data_dirty || need_log)) {
        memcpy(h.log_id, pf->log.id, 16);
        h.log_gen = pf->log.gen;
        h.log_frames = pf->log.committed;
    }
    h.seq = ++pf->seq;
    int place = 1 - pf->place;
    if ((rc = header_write(pf, &h, place)) != SQLITE_OK || (rc = os_sync(pf, pf->f, &pf->grown)) != SQLITE_OK) return rc;
    for (uint32_t l = 0; l < pf->n_leaf; l++)
        if (pf->leaf[l].dirty) pf->leaf[l].durable = pf->leaf[l].written, pf->leaf[l].dirty = 0;
    for (int m = 0; m < BD_DBH_ROOTS; m++)
        if (pf->node[m].dirty) pf->node[m].durable = pf->node[m].written, pf->node[m].dirty = 0;
    int shorter = pf->data_dirty && h.n_pages < pf->on_disk.n_pages;
    pf->h = pf->on_disk = h;
    pf->place = place;
    pf->staged = pf->data_dirty = 0;
    pf->twin_ok = 0;
    pf->log.marked = need_log;
    if (shorter && h.n_pages) { /* the room given back; no harm when not */
        sqlite3_int64 end = offset_of(pf, page_block(pf, h.n_pages)) + PAGE;
        (void)pf->f->pMethods->xTruncate(pf->f, end);
        pf->r_n = 0;
    }
    return SQLITE_OK;
}

/* The first commit into a log is on the disk: the file says from now on that
 * it is not the newest without it. No flush: a file without its log is met
 * after a crash or in a copy made meanwhile, and both see it. */
static void mark_log_needed(bd_pf *pf)
{
    bd_dbheader h = pf->on_disk;
    if (memcmp(h.log_id, pf->log.id, 16) != 0) h.log_frames = 0;
    memcpy(h.log_id, pf->log.id, 16);
    h.log_gen = pf->log.gen;
    h.flags = (h.flags & ~(uint32_t)BD_DBH_TWIN) | BD_DBH_LOG_NEEDED;
    h.seq = ++pf->seq;
    pf->twin_ok = 0;
    (void)header_write(pf, &h, 1 - pf->place);
    pf->log.marked = 1;
}

/* The header in both places, so that one broken place of the disk does not
 * take the way to everything. The first is on the disk already, so a cut now
 * harms nothing, and without a flush this costs next to nothing. */
static int twin_write(bd_pf *pf, int flush)
{
    bd_dbheader h = pf->on_disk;
    h.flags |= BD_DBH_TWIN;
    h.seq = ++pf->seq;
    int rc = header_write(pf, &h, 1 - pf->place);
    if (rc == SQLITE_OK && flush) rc = os_sync(pf, pf->f, &pf->grown);
    pf->twin_ok = rc == SQLITE_OK;
    return rc;
}

/* ---- The log ------------------------------------------------------------------------------ */

static const uint8_t LOG_MAGIC[8] = {'B', 'R', 'D', 'L', 'L', 'O', 'G', 0x1a};

/* The log's head: magic, format, page size, file id (16), gen (8), id (16),
 * the id of the log folded before it (16), SQLite's 32 bytes; zeros; at the
 * end of its sector 40 bytes of check. Nothing in it is secret, so it is only
 * checked, but the check needs the key: its body is sealed on the side. */
typedef struct {
    uint8_t file_id[16], id[16], prev[16], head[WAL_HEAD];
    uint64_t gen;
} log_head;

static void log_head_check(bd_pf *pf, const uint8_t *b, uint8_t out[32])
{
    blake3_hasher h;
    if (pf->c.on) blake3_hasher_init_keyed(&h, pf->c.key);
    else blake3_hasher_init(&h);
    uint8_t kind = K_LOG;
    blake3_hasher_update(&h, &kind, 1);
    blake3_hasher_update(&h, b, LOG_HEAD_USED - 32);
    blake3_hasher_finalize(&h, out, 32);
    crypto_wipe(&h, sizeof(h));
}

static void log_head_encode(bd_pf *pf, const log_head *l, uint8_t b[LOG_HEAD_USED])
{
    memset(b, 0, LOG_HEAD_USED);
    memcpy(b, LOG_MAGIC, 8);
    put_le32(b + 8, BD_DBH_FORMAT);
    put_le32(b + 12, PAGE);
    memcpy(b + 16, l->file_id, 16);
    put_le64(b + 32, l->gen);
    memcpy(b + 40, l->id, 16);
    memcpy(b + 56, l->prev, 16);
    memcpy(b + 72, l->head, WAL_HEAD);
    log_head_check(pf, b, b + LOG_HEAD_USED - 32);
}

/* 1 good, 0 never written, -1 damaged; -2 another file's (its check needs
 * another key). */
static int log_head_decode(bd_pf *pf, const uint8_t *b, log_head *l)
{
    if (memcmp(b, LOG_MAGIC, 8) != 0) return 0;
    uint8_t want[32];
    log_head_check(pf, b, want);
    memcpy(l->file_id, b + 16, 16);
    l->gen = le64(b + 32);
    memcpy(l->id, b + 40, 16);
    memcpy(l->prev, b + 56, 16);
    memcpy(l->head, b + 72, WAL_HEAD);
    if (memcmp(want, b + LOG_HEAD_USED - 32, 32) != 0) return memcmp(l->file_id, pf->c.id, 16) ? -2 : -1;
    return le32(b + 8) == BD_DBH_FORMAT && le32(b + 12) == PAGE ? 1 : -1;
}

static sqlite3_int64 frame_at(uint32_t frame) { return LOG_HEAD + (sqlite3_int64)frame * PAGE; }

/* A frame between its form for SQLite (header, page) and for the disk. */
static int frame_seal(bd_pf *pf, uint32_t frame, const uint8_t *head, const uint8_t *page, uint8_t *b)
{
    /* SQLite's checksum in the frame covers its page whole. */
    if (!all_zero(page + USABLE, RESERVED)) return SQLITE_IOERR_WRITE;
    memcpy(b, page, USABLE);
    uint8_t *h = b + USABLE;
    memcpy(h, head, 8);          /* page, pages after a commit */
    memcpy(h + 8, head + 16, 8); /* checksum; the salt between is the log head's */
    put_le32(h + 16, pf->log.flushed);
    put_le32(h + 20, 0);
    return seal(&pf->c, K_FRAME, frame, pf->log.id, b, BODY) == 0 ? SQLITE_OK : SQLITE_IOERR_WRITE;
}
/* In place; the page is then b's first bytes. *synced as it was written. */
static int frame_open(bd_pf *pf, uint32_t frame, uint8_t *b, uint8_t *head, uint32_t *synced)
{
    if (unseal(&pf->c, K_FRAME, frame, pf->log.id, b, BODY) != 0) return -1;
    const uint8_t *h = b + USABLE;
    memcpy(head, h, 8);
    memcpy(head + 8, pf->log.head + 16, 8);
    memcpy(head + 16, h + 8, 8);
    if (synced) *synced = le32(h + 16);
    int odd = !all_zero(h + 20, 4);
    memset(b + USABLE, 0, RESERVED);
    return odd ? -1 : 0;
}

static int log_hand_over(bd_pf *pf)
{
    log_file *l = &pf->log;
    if (l->cnt == l->done) return SQLITE_OK;
    int rc = os_write(l->f, l->buf + (size_t)l->done * PAGE, (size_t)(l->cnt - l->done) * PAGE, frame_at(l->at + l->done));
    if (rc == SQLITE_OK) {
        l->done = l->cnt;
        return rc;
    }
    /* They are of a transaction that has not committed, which fails now. */
    l->cnt = l->done;
    if (l->n > l->at + l->done) l->n = l->at + l->done;
    return rc;
}

static int log_frame_get(bd_pf *pf, uint32_t frame, uint8_t *head, uint8_t *page)
{
    log_file *l = &pf->log;
    int rc = SQLITE_OK;
    if (l->cnt && frame >= l->at && frame < l->at + l->cnt) memcpy(page, l->buf + (size_t)(frame - l->at) * PAGE, PAGE);
    else rc = os_read(l->f, page, PAGE, frame_at(frame));
    if (rc != SQLITE_OK) return rc;
    if (frame_open(pf, frame, page, head, NULL) != 0) {
        memset(page, 0, PAGE);
        return hurt(pf, 0, "the log beside the database is damaged (frame %u)", (unsigned)frame);
    }
    return SQLITE_OK;
}

static int log_frame_put(bd_pf *pf, uint32_t frame, const uint8_t *head, const uint8_t *page)
{
    log_file *l = &pf->log;
    int rc;
    if (!l->buf && !(l->buf = sqlite3_malloc64((sqlite3_uint64)GATHER * PAGE))) return SQLITE_NOMEM;
    if (!l->cnt || frame < l->at || frame > l->at + l->cnt || (frame == l->at + l->cnt && l->cnt == GATHER)) {
        if ((rc = log_hand_over(pf)) != SQLITE_OK) return rc;
        l->at = frame;
        l->cnt = l->done = 0;
    }
    uint32_t i = frame - l->at;
    if ((rc = frame_seal(pf, frame, head, page, l->buf + (size_t)i * PAGE)) != SQLITE_OK) return rc;
    if (i == l->cnt) l->cnt++;
    if (i < l->done) l->done = i;
    l->dirty = 1;
    /* SQLite takes a commit back (it ran out of memory after it). */
    if (frame < l->committed) l->committed = frame;
    if (frame < l->flushed) l->flushed = frame;
    if (frame < l->commit_end) l->commit_end = l->committed;
    if (frame >= l->n) l->n = frame + 1, l->grown = 1;
    if (be32(head + 4) != 0) { /* a commit goes to the system at once */
        if ((rc = log_hand_over(pf)) != SQLITE_OK) return rc;
        l->commit_end = frame + 1;
    }
    return SQLITE_OK;
}

/* A frame's header that came without its page after it: SQLite wrote the
 * checksums of a frame again. */
static int log_settle(bd_pf *pf)
{
    log_file *l = &pf->log;
    if (!l->asm_have) return SQLITE_OK;
    l->asm_have = 0;
    if (l->asm_frame >= l->n) return SQLITE_OK; /* its page never came: a write failed */
    uint8_t head[FRAME_HEAD];
    uint8_t *page = sqlite3_malloc(PAGE);
    if (!page) return SQLITE_NOMEM;
    int rc = log_frame_get(pf, l->asm_frame, head, page);
    if (rc == SQLITE_OK) rc = log_frame_put(pf, l->asm_frame, l->asm_head, page);
    crypto_wipe(page, PAGE);
    sqlite3_free(page);
    return rc;
}

static int log_os_open(bd_pf *pf, int create)
{
    log_file *l = &pf->log;
    if (l->open) return SQLITE_OK;
    if (!l->f && !(l->f = sqlite3_malloc(pf->os->szOsFile))) return SQLITE_NOMEM;
    memset(l->f, 0, (size_t)pf->os->szOsFile);
    int flags = SQLITE_OPEN_WAL | (pf->ro ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0));
    int out = flags;
    int rc = pf->os->xOpen(pf->os, pf->log_name, l->f, flags, &out);
    if (rc == SQLITE_OK && !pf->ro && (out & SQLITE_OPEN_READONLY)) rc = SQLITE_CANTOPEN;
    if (rc != SQLITE_OK) {
        if (l->f->pMethods) l->f->pMethods->xClose(l->f);
#ifndef _WIN32
        /* SQLite tries once more to read it, so errno tells of that: that it
         * is not there, for one that a full disk had no room for. */
        if (create && !pf->ro && errno == ENOENT) {
            errno = 0;
            FILE *f = fopen(pf->log_name, "ab");
            if (f) fclose(f), errno = EIO;
        }
#endif
        return rc;
    }
    l->open = 1;
    return rc;
}

/* The commits in the log are in the file, on the disk. */
static int log_is_folded(const bd_pf *pf) { return !pf->log.begun || pf->log.committed <= pf->log.folded; }

/* SQLite begins the log anew: a new id, over frames that are folded. */
static int log_begin(bd_pf *pf, const uint8_t head[WAL_HEAD])
{
    log_file *l = &pf->log;
    int rc, was_open = l->open;
    l->asm_have = 0;
    if (!log_is_folded(pf)) {
        /* Commits that SQLite took back (above). The file must not go on
         * saying that it needs them. */
        if (pf->data_dirty) return SQLITE_IOERR_WRITE;
        l->committed = 0;
        pf->staged = 1;
        if ((rc = make_last(pf, 0)) != SQLITE_OK) return rc;
    }
    if ((rc = log_os_open(pf, 1)) != SQLITE_OK) return rc;
    log_head h;
    memset(&h, 0, sizeof(h));
    memcpy(h.file_id, pf->c.id, 16);
    memcpy(h.prev, pf->on_disk.log_id, 16);
    memcpy(h.head, head, WAL_HEAD);
    h.gen = (l->gen > pf->on_disk.log_gen ? l->gen : pf->on_disk.log_gen) + 1;
    if (bd_random_bytes(h.id, 16) != 0) return SQLITE_IOERR_WRITE;
    uint8_t *b = sqlite3_malloc(LOG_HEAD);
    if (!b) return SQLITE_NOMEM;
    memset(b, 0, LOG_HEAD);
    log_head_encode(pf, &h, b);
    memcpy(b + LOG_COPY, b, LOG_HEAD_USED);
    int had = l->begun;
    l->begun = 0;
    rc = os_write(l->f, b, LOG_HEAD, 0);
    sqlite3_free(b);
    if (rc != SQLITE_OK) return rc;
    l->fresh = !had && !was_open;
    l->begun = 1;
    memcpy(l->head, head, WAL_HEAD);
    memcpy(l->id, h.id, 16);
    l->gen = h.gen;
    l->n = l->commit_end = l->committed = l->flushed = l->folded = l->page1 = 0;
    l->at = l->cnt = l->done = 0;
    l->dirty = 1;
    l->grown = l->grown || l->fresh;
    l->marked = 0;
    return SQLITE_OK;
}

/* A flush that failed may have been the only one for what it was to bring to
 * the disk: a system can take those blocks for written, and the next flush
 * then says nothing of them. So all since the last good one is written again:
 * the log's head, and its frames from.. to. */
static int log_again(bd_pf *pf, uint32_t from, uint32_t to)
{
    log_file *l = &pf->log;
    uint8_t *b = sqlite3_malloc(LOG_HEAD), head[FRAME_HEAD];
    if (!b) return SQLITE_NOMEM;
    log_head h;
    int rc = os_read(l->f, b, LOG_HEAD, 0);
    if (rc == SQLITE_OK) { /* the one of the two that is whole */
        uint8_t *other = b + LOG_COPY;
        if (log_head_decode(pf, b, &h) == 1 && memcmp(h.id, l->id, 16) == 0) memcpy(other, b, LOG_HEAD_USED);
        else if (log_head_decode(pf, other, &h) == 1 && memcmp(h.id, l->id, 16) == 0) memcpy(b, other, LOG_HEAD_USED);
        else rc = SQLITE_IOERR_READ;
    }
    if (rc == SQLITE_OK) rc = os_write(l->f, b, LOG_HEAD, 0);
    for (uint32_t i = from; i < to && rc == SQLITE_OK; i++) {
        uint8_t *was = b + PAGE;
        if ((rc = os_read(l->f, b, PAGE, frame_at(i))) != SQLITE_OK) break;
        memcpy(was, b, PAGE);
        if (frame_open(pf, i, b, head, NULL) != 0) rc = SQLITE_IOERR_READ;
        else rc = os_write(l->f, was, PAGE, frame_at(i));
    }
    crypto_wipe(b, PAGE);
    sqlite3_free(b);
    return rc;
}

static int log_sync(bd_pf *pf)
{
    log_file *l = &pf->log;
    int rc = log_settle(pf);
    if (rc != SQLITE_OK || !l->open || !l->dirty) return rc;
    /* A new log's head goes to the disk with the first commit: without it
     * there is no log, and nothing in it was promised. */
    if (l->fresh && l->n == 0) return SQLITE_OK;
    if ((rc = log_hand_over(pf)) != SQLITE_OK || (l->flush_failed && (rc = log_again(pf, l->flushed, l->n)) != SQLITE_OK)) return rc;
    if ((rc = os_sync(pf, l->f, &l->grown)) != SQLITE_OK) {
        l->flush_failed = 1;
        return rc;
    }
    l->dirty = l->flush_failed = 0;
    l->fresh = 0;
    l->committed = l->flushed = l->commit_end; /* frames after it may be written again */
    if (l->committed > l->folded && !l->marked) mark_log_needed(pf);
    return SQLITE_OK;
}

/* A commit that may be lost in a cut (bd_pf_lazy): it is written, and goes
 * to the disk with the next one that is flushed. */
static int log_lazy(bd_pf *pf)
{
    log_file *l = &pf->log;
    /* A log begun anew over an old one: its head first, for good, or a cut
     * leaves the old head over frames of both. */
    if (l->begun && l->n == 0 && !l->fresh) return log_sync(pf);
    int rc = log_settle(pf);
    if (rc != SQLITE_OK || !l->open || !l->dirty || (rc = log_hand_over(pf)) != SQLITE_OK) return rc;
    l->committed = l->commit_end;
    return SQLITE_OK;
}

/* An error goes to SQLite: the commit it was part of fails, and must not
 * come back after a crash. */
static int log_failed(bd_pf *pf, int rc)
{
    log_file *l = &pf->log;
    pf->lost_rc = rc;
    if (!l->open || !l->begun || l->commit_end <= l->committed) return rc;
    l->commit_end = l->committed;
    l->asm_have = 0;
    if (l->n > l->committed) l->n = l->committed;
    l->cnt = l->done = 0;
    (void)l->f->pMethods->xTruncate(l->f, frame_at(l->committed));
    return rc;
}

static void log_close(bd_pf *pf)
{
    if (pf->log.open) pf->log.f->pMethods->xClose(pf->log.f);
    pf->log.open = pf->log.begun = 0;
}

/* SQLite's checksum of a log, for reading without SQLite. */
static void wal_sum(int big, const uint8_t *p, size_t n, uint32_t s[2])
{
    for (; n; n -= 8, p += 8) {
        s[0] += (big ? be32(p) : le32(p)) + s[1];
        s[1] += (big ? be32(p + 4) : le32(p + 4)) + s[0];
    }
}

/* Reads the log through: how far whole commits go, and whether what is
 * broken in it is only what a cut leaves. Fills the map when reading only. */
static int log_scan(bd_pf *pf, const bd_dbheader *with, bd_pf_report *rep)
{
    log_file *l = &pf->log;
    sqlite3_int64 size = 0;
    int rc = l->f->pMethods->xFileSize(l->f, &size);
    if (rc != SQLITE_OK) return rc;
    uint32_t total = size > LOG_HEAD ? (uint32_t)((size - LOG_HEAD + PAGE - 1) / PAGE) : 0;
    int big = (int)(be32(l->head) & 1);
    uint32_t sum[2] = {be32(l->head + 24), be32(l->head + 28)};
    uint32_t end = 0, whole = 0, commit = 0, pages = 0, most_synced = 0, map_cap = 0, first = 0, page1 = 0;
    int ended = 0;
    uint32_t *pgnos = NULL;
    uint8_t *buf = sqlite3_malloc64((sqlite3_uint64)GATHER * PAGE);
    if (!buf) return SQLITE_NOMEM;
    if (total && !(pgnos = sqlite3_malloc64((sqlite3_uint64)total * 4))) rc = SQLITE_NOMEM;
    for (uint32_t i = 0; i < total && rc == SQLITE_OK; i++) {
        uint8_t head[FRAME_HEAD], *b = buf + (size_t)(i % GATHER) * PAGE;
        if (i % GATHER == 0) {
            uint32_t n = total - i < GATHER ? total - i : GATHER;
            if ((rc = os_read(l->f, buf, (size_t)n * PAGE, frame_at(i))) != SQLITE_OK) break;
        }
        uint32_t synced = 0;
        int ok = frame_open(pf, i, b, head, &synced) == 0;
        if (ok && synced > most_synced) most_synced = synced;
        if (ok) whole = i + 1;
        if (!ended && ok) {
            wal_sum(big, head, 8, sum);
            wal_sum(big, b, PAGE, sum);
            ok = sum[0] == be32(head + 16) && sum[1] == be32(head + 20) && be32(head) != 0;
        }
        if (!ended && !ok) {
            ended = 1;
            end = i;
        }
        if (ended) continue;
        pgnos[i] = be32(head);
        if (be32(head + 4)) {
            commit = i + 1;
            pages = be32(head + 4);
        }
        if (pgnos[i] == 1) first = i + 1;
        if (commit == i + 1) page1 = first;
    }
    crypto_wipe(buf, pf->c.on ? (size_t)GATHER * PAGE : 0);
    sqlite3_free(buf);
    l->n = whole;
    if (rc == SQLITE_OK && ended && most_synced > end)
        rc = hurt(pf, 0, "the log beside the database is damaged (frame %u of %u): changes made after that place cannot be read",
                  (unsigned)end, (unsigned)total);
    if (rc == SQLITE_OK && memcmp(with->log_id, l->id, 16) == 0 && commit < with->log_frames)
        rc = hurt(pf, 0, "the log beside the database is damaged: %u of its %u frames that the database counts on are there",
                  (unsigned)commit, (unsigned)with->log_frames);
    if (rc == SQLITE_OK) {
        l->n = l->commit_end = l->committed = commit;
        l->folded = l->flushed = 0; /* they may be in the system's memory only (state_again) */
        l->page1 = page1;
        if (rep) {
            rep->log_tail = whole > commit ? (int)(whole - commit) : 0;
            rep->recovered = commit > 0;
        }
    }
    if (rc == SQLITE_OK && pages > most_pages(pf)) rc = hurt(pf, 0, "the log beside the database is damaged");
    if (rc == SQLITE_OK && pf->ro && commit) {
        for (uint32_t i = 0; i < commit; i++)
            if (pgnos[i] > map_cap) map_cap = pgnos[i];
        pf->map = map_cap <= most_pages(pf) ? sqlite3_malloc64((sqlite3_uint64)map_cap * 4) : NULL;
        if (!pf->map) rc = SQLITE_NOMEM;
        else {
            memset(pf->map, 0, (size_t)map_cap * 4);
            for (uint32_t i = 0; i < commit; i++) pf->map[pgnos[i] - 1] = i + 1;
            pf->map_n = map_cap;
            pf->h.n_pages = pages;
        }
    }
    sqlite3_free(pgnos);
    return rc;
}

/* ---- SQLite's side -------------------------------------------------------------------------- */

enum { F_MAIN = 1, F_LOG, F_TEMP };

typedef struct {
    sqlite3_file base;
    int kind;
    bd_pf *pf;
    /* Temporary files: blocks of 4 KB and a check, under a key that nobody
     * else ever has. */
    sqlite3_file *real;
    crypt *c;
    sqlite3_int64 size;
    uint8_t *block; /* the one held, in clear */
    sqlite3_int64 held;
    int held_dirty;
} pf_file;
#define PF_FILE_ROOM ((sizeof(pf_file) + 15) & ~(size_t)15)
enum { TEMP_BLOCK = PAGE + CHECK };

/* How many pages the file itself has. */
static uint32_t pages_there(const bd_pf *pf) { return pf->scratch ? pf->own_pages : pf->h.n_pages; }

/* A page changed in memory only (BD_PF_SCRATCH), or NULL. */
static const uint8_t *over_get(const bd_pf *pf, sqlite3_int64 p) { return p < pf->over_n ? pf->over[p] : NULL; }

static int over_put(bd_pf *pf, uint32_t p, const uint8_t *in)
{
    if (p >= pf->over_n) {
        uint32_t n = pf->over_n ? pf->over_n : 256;
        while (n <= p) n *= 2;
        uint8_t **more = sqlite3_realloc64(pf->over, (sqlite3_uint64)n * sizeof(*more));
        if (!more) return SQLITE_NOMEM;
        memset(more + pf->over_n, 0, (size_t)(n - pf->over_n) * sizeof(*more));
        pf->over = more;
        pf->over_n = n;
    }
    if (!pf->over[p] && !(pf->over[p] = sqlite3_malloc(PAGE))) return SQLITE_NOMEM;
    memcpy(pf->over[p], in, PAGE);
    if (p >= pf->h.n_pages) pf->h.n_pages = p + 1;
    return SQLITE_OK;
}

static int main_read(bd_pf *pf, uint8_t *out, int amt, sqlite3_int64 off)
{
    while (amt > 0) {
        sqlite3_int64 p = off / PAGE;
        int in = (int)(off % PAGE), n = PAGE - in < amt ? PAGE - in : amt, rc;
        if (p >= pf->h.n_pages) {
            memset(out, 0, (size_t)amt);
            return SQLITE_IOERR_SHORT_READ;
        }
        const uint8_t *o = over_get(pf, p);
        if (o) {
            memcpy(out, o + in, (size_t)n);
            rc = SQLITE_OK;
        } else if (p >= pages_there(pf)) { /* a hole in what was added */
            memset(out, 0, (size_t)n);
            rc = SQLITE_OK;
        } else if (n == PAGE) {
            rc = page_get(pf, (uint32_t)p + 1, out, NULL);
        } else {
            /* SQLite looks at the first page's header before it looks for a
             * log; a cut may have left that page half written. */
            uint8_t head[FRAME_HEAD];
            if (p == 0 && pf->log.begun && pf->log.page1 && !pf->ro) rc = log_frame_get(pf, pf->log.page1 - 1, head, pf->one);
            else rc = page_get(pf, (uint32_t)p + 1, pf->one, NULL);
            memcpy(out, pf->one + in, (size_t)n);
        }
        if (rc != SQLITE_OK) return rc;
        out += n;
        off += n;
        amt -= n;
    }
    return SQLITE_OK;
}

static int main_write(bd_pf *pf, const uint8_t *in, int amt, sqlite3_int64 off)
{
    if (pf->scratch) return amt == PAGE && off % PAGE == 0 ? over_put(pf, (uint32_t)(off / PAGE), in) : SQLITE_IOERR_WRITE;
    if (pf->ro) return SQLITE_READONLY;
    if (pf->frozen) return SQLITE_BUSY;
    if (amt != PAGE || off % PAGE) return SQLITE_IOERR_WRITE;
    if (off == 0 && (in[18] != 2 || in[19] != 2 || in[20] != RESERVED)) return SQLITE_IOERR_WRITE;
    return page_put(pf, (uint32_t)(off / PAGE) + 1, in);
}

static int log_read(bd_pf *pf, uint8_t *out, int amt, sqlite3_int64 off)
{
    log_file *l = &pf->log;
    int rc = log_settle(pf);
    if (rc != SQLITE_OK) return rc;
    uint8_t head[FRAME_HEAD];
    while (amt > 0) {
        int n;
        if (!l->begun || off >= WAL_HEAD + (sqlite3_int64)l->n * FRAME) {
            memset(out, 0, (size_t)amt);
            return SQLITE_IOERR_SHORT_READ;
        }
        if (off < WAL_HEAD) {
            n = WAL_HEAD - (int)off < amt ? WAL_HEAD - (int)off : amt;
            memcpy(out, l->head + off, (size_t)n);
        } else {
            uint32_t frame = (uint32_t)((off - WAL_HEAD) / FRAME);
            int in = (int)((off - WAL_HEAD) % FRAME);
            if (in >= FRAME_HEAD && in == FRAME_HEAD && amt >= PAGE) {
                n = PAGE;
                rc = log_frame_get(pf, frame, head, out);
            } else {
                uint8_t *page = pf->one;
                if ((rc = log_frame_get(pf, frame, head, page)) != SQLITE_OK) return rc;
                if (in < FRAME_HEAD) {
                    n = FRAME_HEAD - in < amt ? FRAME_HEAD - in : amt;
                    memcpy(out, head + in, (size_t)n);
                    if (amt > n) { /* the page is here already */
                        int m = amt - n < PAGE ? amt - n : PAGE;
                        memcpy(out + n, page, (size_t)m);
                        n += m;
                    }
                } else {
                    n = FRAME - in < amt ? FRAME - in : amt;
                    memcpy(out, page + in - FRAME_HEAD, (size_t)n);
                }
            }
            if (rc != SQLITE_OK) return rc;
        }
        out += n;
        off += n;
        amt -= n;
    }
    return SQLITE_OK;
}

static int log_write(bd_pf *pf, const uint8_t *in, int amt, sqlite3_int64 off)
{
    log_file *l = &pf->log;
    int rc;
    if (pf->ro) return SQLITE_READONLY;
    if (off == 0 && amt == WAL_HEAD) return log_begin(pf, in);
    if (off < WAL_HEAD || !l->begun) return SQLITE_IOERR_WRITE;
    uint32_t frame = (uint32_t)((off - WAL_HEAD) / FRAME);
    int at = (int)((off - WAL_HEAD) % FRAME);
    if (at == FRAME_HEAD && amt == PAGE && l->asm_have && l->asm_frame == frame) {
        l->asm_have = 0;
        return log_frame_put(pf, frame, l->asm_head, in);
    }
    if ((rc = log_settle(pf)) != SQLITE_OK) return rc;
    if (at == 0 && amt == FRAME_HEAD) {
        l->asm_have = 1;
        l->asm_frame = frame;
        memcpy(l->asm_head, in, FRAME_HEAD);
        return SQLITE_OK;
    }
    if (at == FRAME_HEAD && amt == PAGE && frame < l->n) { /* a page again, its header follows later */
        uint8_t head[FRAME_HEAD];
        if ((rc = log_frame_get(pf, frame, head, pf->one)) != SQLITE_OK) return rc;
        return log_frame_put(pf, frame, head, in);
    }
    return SQLITE_IOERR_WRITE;
}

/* ---- Temporary files */

static int temp_put(pf_file *f)
{
    if (!f->held_dirty) return SQLITE_OK;
    uint8_t *b = f->block + PAGE + CHECK; /* the second half of the buffer */
    memcpy(b, f->block, PAGE);
    if (seal(f->c, K_TEMP, (uint64_t)f->held, NULL, b, PAGE) != 0) return SQLITE_IOERR_WRITE;
    int rc = f->real->pMethods->xWrite(f->real, b, TEMP_BLOCK, f->held * TEMP_BLOCK);
    if (rc == SQLITE_OK) f->held_dirty = 0;
    return rc;
}
static int temp_hold(pf_file *f, sqlite3_int64 n, int whole)
{
    if (f->held == n) return SQLITE_OK;
    int rc = temp_put(f);
    if (rc != SQLITE_OK) return rc;
    f->held = -1;
    if (whole || n * PAGE >= f->size) {
        memset(f->block, 0, PAGE);
    } else {
        rc = f->real->pMethods->xRead(f->real, f->block, TEMP_BLOCK, n * TEMP_BLOCK);
        if (rc != SQLITE_OK && rc != SQLITE_IOERR_SHORT_READ) return rc;
        /* A hole reads as zeros. */
        if (!all_zero(f->block, TEMP_BLOCK) && unseal(f->c, K_TEMP, (uint64_t)n, NULL, f->block, PAGE) != 0) return SQLITE_IOERR_DATA;
    }
    f->held = n;
    return SQLITE_OK;
}

/* ---- The calls */

static int f_close(sqlite3_file *file)
{
    pf_file *f = (pf_file *)file;
    int rc = SQLITE_OK;
    if (f->kind == F_TEMP) {
        rc = f->real->pMethods->xClose(f->real);
        if (f->block) crypto_wipe(f->block, 2 * TEMP_BLOCK);
        sqlite3_free(f->block);
        if (f->c) crypt_end(f->c);
        sqlite3_free(f->c);
    } else if (f->kind == F_LOG) {
        sqlite3_mutex_enter(f->pf->m);
        rc = log_settle(f->pf);
        if (rc == SQLITE_OK) rc = log_hand_over(f->pf);
        sqlite3_mutex_leave(f->pf->m);
    } /* the database itself stays open until bd_pf_close */
    f->base.pMethods = NULL;
    return rc;
}

static int f_read(sqlite3_file *file, void *out, int amt, sqlite3_int64 off)
{
    pf_file *f = (pf_file *)file;
    int rc;
    if (f->kind != F_TEMP) {
        if (f->pf->dead) return SQLITE_IOERR_READ;
        sqlite3_mutex_enter(f->pf->m);
        rc = asked(f->pf, f->kind == F_MAIN ? main_read(f->pf, out, amt, off) : log_read(f->pf, out, amt, off));
        if (rc != SQLITE_OK && rc != SQLITE_IOERR_SHORT_READ && f->kind == F_LOG) log_failed(f->pf, rc);
        sqlite3_mutex_leave(f->pf->m);
        return rc;
    }
    uint8_t *o = out;
    while (amt > 0) {
        if (off >= f->size) {
            memset(o, 0, (size_t)amt);
            return SQLITE_IOERR_SHORT_READ;
        }
        int in = (int)(off % PAGE), n = PAGE - in < amt ? PAGE - in : amt;
        if (n > f->size - off) n = (int)(f->size - off);
        if ((rc = temp_hold(f, off / PAGE, 0)) != SQLITE_OK) return rc;
        memcpy(o, f->block + in, (size_t)n);
        o += n;
        off += n;
        amt -= n;
    }
    return SQLITE_OK;
}

static int f_write(sqlite3_file *file, const void *data, int amt, sqlite3_int64 off)
{
    pf_file *f = (pf_file *)file;
    int rc;
    if (f->kind != F_TEMP) {
        if (f->pf->dead) return SQLITE_IOERR_WRITE;
        sqlite3_mutex_enter(f->pf->m);
        /* Once a page was found damaged, what was looked up may have been
         * missed: nothing decided from it goes into the file any more. */
        rc = f->pf->damaged && !f->pf->ro ? SQLITE_IOERR_WRITE :
             asked(f->pf, f->kind == F_MAIN ? main_write(f->pf, data, amt, off) : log_write(f->pf, data, amt, off));
        if (rc != SQLITE_OK && f->kind == F_LOG) log_failed(f->pf, rc);
        sqlite3_mutex_leave(f->pf->m);
        return rc;
    }
    const uint8_t *p = data;
    while (amt > 0) {
        int in = (int)(off % PAGE), n = PAGE - in < amt ? PAGE - in : amt;
        if ((rc = temp_hold(f, off / PAGE, n == PAGE)) != SQLITE_OK) return rc;
        memcpy(f->block + in, p, (size_t)n);
        f->held_dirty = 1;
        p += n;
        off += n;
        amt -= n;
        if (off > f->size) f->size = off;
    }
    return SQLITE_OK;
}

static int f_truncate(sqlite3_file *file, sqlite3_int64 size)
{
    pf_file *f = (pf_file *)file;
    bd_pf *pf = f->pf;
    int rc = SQLITE_OK;
    if (f->kind == F_TEMP) {
        if (size >= f->size) return SQLITE_OK;
        if (size % PAGE) { /* what is cut off reads as zeros if it comes again */
            if ((rc = temp_hold(f, size / PAGE, 0)) != SQLITE_OK) return rc;
            memset(f->block + size % PAGE, 0, (size_t)(PAGE - size % PAGE));
            f->held_dirty = 1;
        } else if (f->held >= size / PAGE) {
            f->held = -1;
            f->held_dirty = 0;
        }
        f->size = size;
        return f->real->pMethods->xTruncate(f->real, (size + PAGE - 1) / PAGE * TEMP_BLOCK);
    }
    if (pf->dead) return SQLITE_IOERR_TRUNCATE;
    sqlite3_mutex_enter(pf->m);
    if (pf->scratch && f->kind == F_MAIN) {
        uint32_t n = (uint32_t)(size / PAGE);
        for (uint32_t p = n; p < pf->over_n; p++) {
            sqlite3_free(pf->over[p]);
            pf->over[p] = NULL;
        }
        if (n < pf->h.n_pages) pf->h.n_pages = n;
        if (n < pf->own_pages) pf->own_pages = n; /* what comes there again is new */
    } else if (pf->ro) rc = SQLITE_READONLY;
    else if (f->kind == F_MAIN) rc = pf->frozen ? SQLITE_BUSY : size % PAGE ? SQLITE_IOERR_TRUNCATE : pages_cut(pf, (uint32_t)(size / PAGE));
    else if ((rc = log_settle(pf)) == SQLITE_OK && (rc = log_hand_over(pf)) == SQLITE_OK && pf->log.open) {
        log_file *l = &pf->log;
        if (size == 0) {
            if (!log_is_folded(pf)) rc = SQLITE_IOERR_TRUNCATE;
            else if ((rc = l->f->pMethods->xTruncate(l->f, 0)) == SQLITE_OK) l->n = l->commit_end = l->committed = l->flushed = l->folded = l->at = l->cnt = l->done = 0, l->begun = 0;
        } else {
            uint32_t n = (uint32_t)((size - WAL_HEAD + FRAME - 1) / FRAME);
            if (n >= l->commit_end) {
                rc = l->f->pMethods->xTruncate(l->f, frame_at(n));
                if (l->n > n) l->n = n;
            }
        }
    }
    sqlite3_mutex_leave(pf->m);
    return rc;
}

static int f_sync(sqlite3_file *file, int flags)
{
    pf_file *f = (pf_file *)file;
    (void)flags;
    if (f->kind == F_TEMP) return SQLITE_OK; /* gone with the process */
    bd_pf *pf = f->pf;
    int rc;
    if (pf->dead) return SQLITE_IOERR_FSYNC;
    sqlite3_mutex_enter(pf->m);
    if (pf->ro) rc = SQLITE_OK;
    else if (f->kind == F_LOG && pf->lazy) rc = (rc = log_lazy(pf)) == SQLITE_OK ? rc : log_failed(pf, rc);
    else if (f->kind == F_LOG) rc = (rc = log_sync(pf)) == SQLITE_OK ? rc : log_failed(pf, rc);
    else if (pf->frozen) rc = SQLITE_BUSY;
    /* The end of a folding: SQLite has written every page of the log. */
    else if ((rc = make_last(pf, 0)) == SQLITE_OK) pf->log.folded = pf->log.committed;
    asked(pf, rc);
    sqlite3_mutex_leave(pf->m);
    return rc;
}

static int f_size(sqlite3_file *file, sqlite3_int64 *size)
{
    pf_file *f = (pf_file *)file;
    if (f->kind == F_TEMP) *size = f->size;
    else if (f->kind == F_MAIN) *size = (sqlite3_int64)f->pf->h.n_pages * PAGE;
    else *size = f->pf->log.begun ? WAL_HEAD + (sqlite3_int64)f->pf->log.n * FRAME : 0;
    return SQLITE_OK;
}

/* The lock on the file is taken by bd_pf_open and held until bd_pf_close. */
static int f_lock(sqlite3_file *file, int level) { (void)file; (void)level; return SQLITE_OK; }
static int f_reserved(sqlite3_file *file, int *out) { (void)file; *out = 0; return SQLITE_OK; }

static int f_control(sqlite3_file *file, int op, void *arg)
{
    pf_file *f = (pf_file *)file;
    switch (op) {
    case SQLITE_FCNTL_PRAGMA: {
        char **a = arg;
        if (f->kind != F_MAIN || !a[1] || !a[2] || f->pf->ro) return SQLITE_NOTFOUND;
        int journal = sqlite3_stricmp(a[1], "journal_mode") == 0 && sqlite3_stricmp(a[2], "wal") != 0;
        int locking = sqlite3_stricmp(a[1], "locking_mode") == 0 && sqlite3_stricmp(a[2], "exclusive") != 0;
        int sync = sqlite3_stricmp(a[1], "synchronous") == 0 && sqlite3_stricmp(a[2], "full") != 0 && strcmp(a[2], "2") != 0;
        if (!journal && !locking && !sync) return SQLITE_NOTFOUND;
        a[0] = sqlite3_mprintf("%s is fixed for a BRODALF database", a[1]);
        return SQLITE_ERROR;
    }
    case SQLITE_FCNTL_VFSNAME: *(char **)arg = sqlite3_mprintf("brodalf"); return SQLITE_OK;
    case SQLITE_FCNTL_HAS_MOVED: *(int *)arg = 0; return SQLITE_OK;
    case SQLITE_FCNTL_SIZE_HINT: return SQLITE_OK;
    }
    return SQLITE_NOTFOUND;
}

static int f_sector(sqlite3_file *file) { (void)file; return PAGE; }
/* Commits share no sector (above), so what a cut does to one sector harms
 * nothing written before it. */
static int f_device(sqlite3_file *file) { (void)file; return SQLITE_IOCAP_POWERSAFE_OVERWRITE | SQLITE_IOCAP_UNDELETABLE_WHEN_OPEN; }

/* Version 1: no shared memory, so SQLite uses a log only while it has the
 * file alone, and never makes a -shm file. */
static const sqlite3_io_methods pf_methods = {
    1, f_close, f_read, f_write, f_truncate, f_sync, f_size, f_lock, f_lock, f_reserved, f_control, f_sector, f_device,
    NULL, NULL, NULL, NULL, NULL, NULL,
};

static sqlite3_vfs g_vfs;
static sqlite3_vfs *os_vfs(void) { return (sqlite3_vfs *)g_vfs.pAppData; }

/* SQLite knows the file as "brodalf-<id>", its log as "brodalf-<id>-wal". */
static bd_pf *pf_named(const char *name, const char **rest)
{
    if (!name || strncmp(name, "brodalf-", 8) != 0) return NULL;
    char *end;
    long id = strtol(name + 8, &end, 10);
    *rest = end;
    lock_list();
    bd_pf *pf = g_open;
    while (pf && pf->id != id) pf = pf->next;
    unlock_list();
    return pf;
}

static int v_open(sqlite3_vfs *v, sqlite3_filename name, sqlite3_file *file, int flags, int *out)
{
    (void)v;
    pf_file *f = (pf_file *)file;
    memset(f, 0, sizeof(*f));
    if (!name || (flags & (SQLITE_OPEN_TEMP_DB | SQLITE_OPEN_TRANSIENT_DB | SQLITE_OPEN_TEMP_JOURNAL | SQLITE_OPEN_SUBJOURNAL))) {
        f->kind = F_TEMP;
        f->held = -1;
        f->real = (sqlite3_file *)((char *)file + PF_FILE_ROOM);
        f->c = sqlite3_malloc(sizeof(*f->c));
        f->block = sqlite3_malloc(2 * TEMP_BLOCK);
        uint8_t rnd[48];
        int rc = !f->c || !f->block ? SQLITE_NOMEM : bd_random_bytes(rnd, sizeof(rnd)) != 0 ? SQLITE_IOERR : SQLITE_OK;
        if (rc == SQLITE_OK) {
            crypt_set(f->c, rnd, rnd + 32);
            rc = os_vfs()->xOpen(os_vfs(), name, f->real, flags, out);
            if (rc != SQLITE_OK) {
                if (f->real->pMethods) f->real->pMethods->xClose(f->real);
                crypt_end(f->c);
            }
        }
        crypto_wipe(rnd, sizeof(rnd));
        if (rc != SQLITE_OK) {
            sqlite3_free(f->c);
            sqlite3_free(f->block);
            return rc;
        }
    } else {
        const char *rest = "";
        bd_pf *pf = pf_named(name, &rest);
        /* No journal: it would lie on the disk in clear. */
        if (!pf || (*rest && strcmp(rest, "-wal") != 0)) return SQLITE_CANTOPEN;
        f->kind = *rest ? F_LOG : F_MAIN;
        f->pf = pf;
        if (out) *out = pf->ro && !pf->scratch ? (flags & ~(SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE)) | SQLITE_OPEN_READONLY : flags;
    }
    f->base.pMethods = &pf_methods;
    return SQLITE_OK;
}

/* The log is removed only when all of it is in the file. */
static int log_remove(bd_pf *pf)
{
    if (pf->ro || !log_is_folded(pf) || pf->data_dirty) return SQLITE_IOERR_DELETE;
    if (!pf->log.open) return SQLITE_OK;
    log_close(pf);
    int rc = pf->os->xDelete(pf->os, pf->log_name, 0);
    return rc == SQLITE_IOERR_DELETE_NOENT ? SQLITE_OK : rc;
}

static int v_delete(sqlite3_vfs *v, const char *name, int sync)
{
    (void)v;
    (void)sync;
    const char *rest = "";
    bd_pf *pf = pf_named(name, &rest);
    if (!pf || strcmp(rest, "-wal") != 0) return SQLITE_IOERR_DELETE_NOENT;
    sqlite3_mutex_enter(pf->m);
    int rc = log_remove(pf);
    sqlite3_mutex_leave(pf->m);
    return rc;
}

static int v_access(sqlite3_vfs *v, const char *name, int flags, int *out)
{
    (void)v;
    const char *rest = "";
    bd_pf *pf = pf_named(name, &rest);
    *out = pf && !pf->dead && (!*rest || (strcmp(rest, "-wal") == 0 && !pf->ro && pf->log.begun));
    if (!pf && flags != SQLITE_ACCESS_EXISTS) *out = 1; /* the folder for temporary files */
    return SQLITE_OK;
}

static int v_full(sqlite3_vfs *v, const char *name, int n, char *out)
{
    (void)v;
    sqlite3_snprintf(n, out, "%s", name);
    return SQLITE_OK;
}
static void *v_dl_open(sqlite3_vfs *v, const char *name) { (void)v; return os_vfs()->xDlOpen(os_vfs(), name); }
static void v_dl_error(sqlite3_vfs *v, int n, char *out) { (void)v; os_vfs()->xDlError(os_vfs(), n, out); }
static void (*v_dl_sym(sqlite3_vfs *v, void *h, const char *s))(void) { (void)v; return os_vfs()->xDlSym(os_vfs(), h, s); }
static void v_dl_close(sqlite3_vfs *v, void *h) { (void)v; os_vfs()->xDlClose(os_vfs(), h); }
static int v_random(sqlite3_vfs *v, int n, char *out) { (void)v; return os_vfs()->xRandomness(os_vfs(), n, out); }
static int v_sleep(sqlite3_vfs *v, int us) { (void)v; return os_vfs()->xSleep(os_vfs(), us); }
static int v_time(sqlite3_vfs *v, double *out) { (void)v; return os_vfs()->xCurrentTime(os_vfs(), out); }
static int v_error(sqlite3_vfs *v, int n, char *out) { (void)v; return os_vfs()->xGetLastError(os_vfs(), n, out); }
static int v_time64(sqlite3_vfs *v, sqlite3_int64 *out) { (void)v; return os_vfs()->xCurrentTimeInt64(os_vfs(), out); }

/* SQLite's own layer of the system, and ours over it. NULL: no SQLite. */
static sqlite3_vfs *layer(void)
{
    if (sqlite3_initialize() != SQLITE_OK) return NULL;
    lock_list();
    if (!g_vfs.zName) {
        sqlite3_vfs *os = sqlite3_vfs_find(NULL);
        /* The same calls, for paths longer than 260 characters. */
        if (os && strcmp(os->zName, "win32") == 0 && sqlite3_vfs_find("win32-longpath")) os = sqlite3_vfs_find("win32-longpath");
        if (os) {
            sqlite3_vfs v;
            memset(&v, 0, sizeof(v));
            v.iVersion = os->iVersion >= 2 ? 2 : 1;
            v.szOsFile = (int)PF_FILE_ROOM + os->szOsFile;
            v.mxPathname = 128;
            v.zName = "brodalf";
            v.pAppData = os;
            v.xOpen = v_open;
            v.xDelete = v_delete;
            v.xAccess = v_access;
            v.xFullPathname = v_full;
            v.xDlOpen = v_dl_open;
            v.xDlError = v_dl_error;
            v.xDlSym = v_dl_sym;
            v.xDlClose = v_dl_close;
            v.xRandomness = v_random;
            v.xSleep = v_sleep;
            v.xCurrentTime = v_time;
            v.xGetLastError = v_error;
            v.xCurrentTimeInt64 = os->iVersion >= 2 ? v_time64 : NULL;
            g_vfs = v;
            if (sqlite3_vfs_register(&g_vfs, 0) != SQLITE_OK) g_vfs.zName = NULL;
        }
    }
    sqlite3_vfs *os = g_vfs.zName ? os_vfs() : NULL;
    unlock_list();
    return os;
}

/* ---- Opening ----------------------------------------------------------------------------------- */

static void pf_free(bd_pf *pf)
{
    if (!pf) return;
    lock_list();
    for (bd_pf **p = &g_open; *p; p = &(*p)->next)
        if (*p == pf) {
            *p = pf->next;
            break;
        }
    unlock_list();
    log_close(pf);
    if (pf->open) {
        if (pf->locked) pf->f->pMethods->xUnlock(pf->f, SQLITE_LOCK_NONE);
        pf->f->pMethods->xClose(pf->f);
    }
    guards_forget(pf);
    for (uint32_t p = 0; p < pf->over_n; p++)
        if (pf->over[p]) {
            crypto_wipe(pf->over[p], PAGE);
            sqlite3_free(pf->over[p]);
        }
    sqlite3_free(pf->over);
    sqlite3_free(pf->f);
    sqlite3_free(pf->log.f);
    sqlite3_free(pf->log.buf);
    sqlite3_free(pf->w);
    sqlite3_free(pf->r);
    if (pf->one) crypto_wipe(pf->one, PAGE);
    sqlite3_free(pf->one);
    sqlite3_free(pf->map);
    sqlite3_free_filename(pf->name);
    sqlite3_free(pf->path);
    sqlite3_mutex_free(pf->m);
    if (pf->have_key) bd_secret_unlock(pf->master, sizeof(pf->master));
    crypt_end(&pf->c);
    crypto_wipe(pf, sizeof(*pf));
    sqlite3_free(pf);
}

/* The path as SQLite's layer must be given it: on Windows with the prefix
 * that lets it be long. */
static char *os_path(const char *path)
{
    char *full = bd_full_path(path), *r = NULL;
    if (!full) return NULL;
#ifdef _WIN32
    if (strlen(full) >= 240 && strncmp(full, "\\\\?\\", 4) != 0) {
        for (char *s = full; *s; s++)
            if (*s == '/') *s = '\\';
        r = strncmp(full, "\\\\", 2) == 0 ? sqlite3_mprintf("\\\\?\\UNC\\%s", full + 2) : sqlite3_mprintf("\\\\?\\%s", full);
    }
#endif
    if (!r) r = sqlite3_mprintf("%s", full);
    free(full);
    return r;
}

/* A log that belongs to no file here keeps its bytes under another name. */
static int set_log_aside(const char *path, bd_pf_report *rep)
{
    char *from = sqlite3_mprintf("%s-wal", path);
    int rc = -1;
    for (int i = 1; from && i < 1000 && rc == -1; i++) {
        char *to = sqlite3_mprintf("%s-wal-unused-%d", path, i);
        bd_stat_t st;
        if (to && bd_stat_ex(to, &st) == 1) rc = bd_rename_noreplace(from, to);
        if (rc == 0 && rep) rep->log_aside = i;
        sqlite3_free(to);
    }
    sqlite3_free(from);
    return rc == 0 ? BD_PF_OK : say(rep, BD_PF_IO, "a log left from another database (its name ends in -wal) could not be given another name");
}

/* path, or where it leads when it is a link: the log lies beside the file
 * itself, and a file written anew takes the place of the file, not of the
 * link. sqlite3_free it. */
static char *without_link(const char *path)
{
    bd_stat_t st;
    char *to = bd_stat(path, &st) == 0 && st.is_link ? bd_link_target(path, NULL) : NULL;
    char *r = sqlite3_mprintf("%s", to ? to : path);
    free(to);
    return r;
}

static bd_pf *pf_new(const char *path, sqlite3_vfs *os)
{
    bd_pf *pf = sqlite3_malloc(sizeof(*pf));
    if (!pf) return NULL;
    memset(pf, 0, sizeof(*pf));
    pf->os = os;
    pf->fan = FAN;
    pf->lock_block = bd_test_pf_lock_block ? bd_test_pf_lock_block : LOCK_BYTES / PAGE;
    pf->m = sqlite3_mutex_alloc(SQLITE_MUTEX_RECURSIVE);
    pf->f = sqlite3_malloc(os->szOsFile);
    pf->one = sqlite3_malloc(PAGE);
    pf->path = without_link(path);
    char *p = pf->path ? os_path(pf->path) : NULL, *j = p ? sqlite3_mprintf("%s-journal", p) : NULL, *w = p ? sqlite3_mprintf("%s-wal", p) : NULL;
    if (p && j && w) pf->name = (char *)sqlite3_create_filename(p, j, w, 0, NULL);
    sqlite3_free(p);
    sqlite3_free(j);
    sqlite3_free(w);
    if (!pf->m || !pf->f || !pf->one || !pf->path || !pf->name) {
        pf_free(pf);
        return NULL;
    }
    memset(pf->f, 0, (size_t)os->szOsFile);
    pf->log_name = sqlite3_filename_wal(pf->name);
#ifdef _WIN32
    char fs[32];
    /* On a new or longer file these file systems need their volume flushed
     * too; bd_fsync_volume knows which do, NTFS never. */
    pf->flush_volume = bd_fs_name(pf->path, fs, sizeof(fs)) != 0 || strcmp(fs, "NTFS") != 0;
#endif
    return pf;
}

/* A program that holds a file for a moment is waited for by SQLite's layer
 * for Windows (raised here from 1.4 to 5 seconds) and by bd_fopen. */
static int os_open(bd_pf *pf, int create, bd_pf_report *rep)
{
    int flags = SQLITE_OPEN_MAIN_DB | (pf->ro ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE);
    if (create) flags |= SQLITE_OPEN_CREATE | SQLITE_OPEN_EXCLUSIVE;
    for (int again = 0;; again++) {
        int out = flags;
        memset(pf->f, 0, (size_t)pf->os->szOsFile);
        int rc = pf->os->xOpen(pf->os, pf->name, pf->f, flags, &out);
        if (rc == SQLITE_OK && (pf->ro || !(out & SQLITE_OPEN_READONLY))) break;
        if (pf->f->pMethods) pf->f->pMethods->xClose(pf->f);
        if ((rc & 0xff) == SQLITE_NOMEM) return say(rep, BD_PF_NOMEM, "out of memory");
        if (create) { /* why, in the system's words */
            errno = 0;
            FILE *n = bd_fopen_new(pf->path);
            int e = errno;
            if (n) {
                fclose(n);
                bd_remove(pf->path);
                if (again < 3) continue;
            }
            return say(rep, e == ENOSPC ? BD_PF_FULL : e == EACCES || e == EROFS || e == EPERM ? BD_PF_NO_ACCESS : BD_PF_IO,
                       "the new file could not be made (%s)", strerror(e));
        }
        bd_stat_t st;
        int there = bd_stat_ex(pf->path, &st);
        if (there == 1) return say(rep, BD_PF_NOT_FOUND, "the file is not there");
        if (there == 0 && st.is_dir) return say(rep, BD_PF_NOT_OURS, "this is a folder, not a BRODALF database");
        FILE *f = pf->ro ? bd_fopen_own(pf->path) : bd_fopen(pf->path, "r+b");
        int e = errno;
        if (f) fclose(f);
        if (f && again < 3) continue;
        if (f || bd_open_was_in_use()) return say(rep, BD_PF_BUSY, "another program holds the file");
        return say(rep, BD_PF_NO_ACCESS, "the file cannot be opened%s (%s)", pf->ro ? "" : " for writing", strerror(e));
    }
    pf->open = 1;
#ifdef _WIN32
    int retry[2] = {20, 25}; /* 25, 50, 75 ... ms: 5 s in all */
    pf->f->pMethods->xFileControl(pf->f, SQLITE_FCNTL_WIN32_AV_RETRY, retry);
#endif
    return BD_PF_OK;
}

static int take_lock(bd_pf *pf, int elsewhere, bd_pf_report *rep)
{
    const sqlite3_io_methods *m = pf->f->pMethods;
    int rc = SQLITE_OK;
    /* Two that begin at once can each keep the other out: both let go, and
     * one is first the next time. */
    for (int i = 0; i < 8; i++) {
        rc = m->xLock(pf->f, SQLITE_LOCK_SHARED);
        if (rc == SQLITE_OK && !pf->ro) {
            rc = m->xLock(pf->f, SQLITE_LOCK_RESERVED);
            if (rc == SQLITE_OK) rc = m->xLock(pf->f, SQLITE_LOCK_EXCLUSIVE);
        }
        if (rc == SQLITE_OK) {
            pf->locked = 1;
            return BD_PF_OK;
        }
        m->xUnlock(pf->f, SQLITE_LOCK_NONE);
        if ((rc & 0xff) != SQLITE_BUSY) break;
        uint8_t r = 0;
        (void)bd_random_bytes(&r, 1);
        bd_sleep_ms(5 + r % 20);
    }
    if ((rc & 0xff) == SQLITE_BUSY) return say(rep, BD_PF_BUSY, "another BRODALF has the database open");
    if (pf->ro || elsewhere) return BD_PF_OK;
    return say(rep, BD_PF_IO, "the file system cannot lock the file, so that two programs could change it at once");
}

/* The log beside the file: what is it to this header? */
enum { LOG_NONE, LOG_OURS, LOG_OLD, LOG_OTHER };
static int log_relation(const log_head *l, const bd_dbheader *h)
{
    if (memcmp(l->file_id, h->file_id, 16) != 0) return memcmp(l->file_id, h->prev_file_id, 16) == 0 ? LOG_OLD : LOG_OTHER;
    if (memcmp(l->id, h->log_id, 16) == 0) return LOG_OURS;
    if (l->gen > h->log_gen) return memcmp(l->prev, h->log_id, 16) == 0 ? LOG_OURS : LOG_OTHER;
    return LOG_OLD;
}

static void use_header(bd_pf *pf, const bd_dbheader *h, int place)
{
    guards_forget(pf);
    pf->h = pf->on_disk = *h;
    pf->place = place;
    pf->h.flags &= ~(uint32_t)(BD_DBH_TWIN | BD_DBH_LOG_NEEDED);
    pf->fan = h->fan;
}

static int verify_all(bd_pf *pf, int (*tick)(void *, int64_t, int64_t), void *ctx)
{
    uint8_t *b = sqlite3_malloc(PAGE);
    if (!b) return SQLITE_NOMEM;
    int rc = SQLITE_OK;
    for (uint32_t p = 1; rc == SQLITE_OK; p++) {
        sqlite3_mutex_enter(pf->m);
        uint32_t n = pages_there(pf);
        if (p <= n) rc = page_get(pf, p, b, NULL);
        sqlite3_mutex_leave(pf->m);
        if (p > n) break;
        if (tick && (p % 256 == 0 || p == n) && tick(ctx, (int64_t)p * PAGE, (int64_t)n * PAGE) != 0) rc = SQLITE_INTERRUPT;
    }
    crypto_wipe(b, PAGE);
    sqlite3_free(b);
    return rc;
}

/* After a crash: what counts now is written once more where it is, and
 * flushed. The program that wrote it may have ended at a flush that failed,
 * and then the system can show blocks that no flush brings to the disk any
 * more (log_again). Pages in the log are written with its next folding. */
static int state_again(bd_pf *pf, int with_log)
{
    log_file *l = &pf->log;
    int rc = SQLITE_OK, g = 1;
    uint8_t b[BD_DBH_SIZE];
    if (with_log) {
        for (uint32_t i = 0; i < pf->n_leaf && rc == SQLITE_OK; i++) {
            uint64_t at = pf->leaf[i].durable ? leaf_block(pf, i) + pf->leaf[i].durable - 1u : 0;
            if (at && (rc = blocks_io(pf, 0, at, 1, pf->one)) == SQLITE_OK) rc = blocks_io(pf, 1, at, 1, pf->one);
        }
        for (uint32_t i = 0; i < BD_DBH_ROOTS && rc == SQLITE_OK; i++) {
            uint64_t at = pf->node[i].durable ? node_block(pf, i) + pf->node[i].durable - 1u : 0;
            if (at && (rc = blocks_io(pf, 0, at, 1, pf->one)) == SQLITE_OK) rc = blocks_io(pf, 1, at, 1, pf->one);
        }
    }
    sqlite3_int64 at = (sqlite3_int64)pf->place * BD_DBH_SIZE;
    if (rc == SQLITE_OK) rc = os_read(pf->f, b, sizeof(b), at);
    if (rc == SQLITE_OK) rc = os_write(pf->f, b, sizeof(b), at);
    if (rc == SQLITE_OK) rc = os_sync(pf, pf->f, &g);
    g = 1;
    if (rc == SQLITE_OK && with_log && l->committed && (rc = log_again(pf, 0, l->committed)) == SQLITE_OK) rc = os_sync(pf, l->f, &g);
    if (rc == SQLITE_OK && with_log) l->flushed = l->committed;
    return rc;
}

/* Which header counts, and what the log is. */
static int find_state(bd_pf *pf, const uint8_t *key, int flags, bd_pf_report *rep)
{
    uint8_t both[2 * BD_DBH_SIZE];
    bd_dbheader h[2];
    int rc = os_read(pf->f, both, sizeof(both), 0), good[2], say_no = BD_DBH_NOT_OURS, wrong_key = 0;
    if (rc != SQLITE_OK) return say_rc(pf, rep, rc, "reading the header");
    for (int i = 0; i < 2; i++) {
        const uint8_t *b = both + i * BD_DBH_SIZE;
        int d = bd_dbh_decode(b, &h[i]);
        good[i] = d == BD_DBH_OK;
        if (i == 0 && good[0] && (h[0].flags & BD_DBH_PACKED)) return say(rep, BD_PF_PACKED, "this is a packed copy of a database");
        if (d < say_no) say_no = d;
        if (good[i] && (h[i].page_size != PAGE || h[i].fan < 2 || h[i].fan > FAN || (h[i].flags & BD_DBH_PACKED) ||
                        h[i].n_pages > (uint64_t)BD_DBH_ROOTS * h[i].fan * h[i].fan))
            good[i] = 0, say_no = BD_DBH_DAMAGED;
        if (good[i] && (h[i].flags & BD_DBH_ENCRYPTED)) {
            if (!key) return say(rep, BD_PF_NEEDS_KEY, "the database is encrypted");
            if (bd_dbh_check_key(b, key) != BD_DBH_OK) good[i] = 0, wrong_key = 1;
        }
    }
    if (!good[0] && !good[1]) {
        if (wrong_key) return say(rep, BD_PF_WRONG_KEY, "the key does not open this database");
        if (say_no == BD_DBH_DAMAGED) return say(rep, BD_PF_DAMAGED, "both headers of the file are damaged");
        if (say_no == BD_DBH_OTHER_FORMAT) return say(rep, BD_PF_OTHER_FORMAT, "the file is of another version of BRODALF");
        return say(rep, BD_PF_NOT_OURS, "this is not a BRODALF database");
    }
    int one_broken = !good[0] || !good[1];
    int top = good[0] && (!good[1] || h[0].seq > h[1].seq) ? 0 : 1;
    pf->seq = h[top].seq;
    if (h[top].flags & BD_DBH_ENCRYPTED) {
        bd_secret_lock(pf->master, sizeof(pf->master));
        memcpy(pf->master, key, 32);
        pf->have_key = 1;
    }
    crypt_set(&pf->c, pf->have_key ? key : NULL, h[top].file_id);

    /* The second header of two that say the same is written only when all of
     * the first's state is on the disk. */
    int twins = good[0] && good[1] && (h[top].flags & BD_DBH_TWIN) && h[1 - top].seq + 1 == h[top].seq;

    /* The log. */
    int is = LOG_NONE, told = 0; /* told: whose log it is is beyond doubt */
    log_head lh, l2;
    int there = 0;
    rc = pf->os->xAccess(pf->os, pf->log_name, SQLITE_ACCESS_EXISTS, &there);
    if (rc != SQLITE_OK) return say_rc(pf, rep, rc, "looking for the log");
    if (there) {
        if ((rc = log_os_open(pf, 0)) != SQLITE_OK) return say_rc(pf, rep, rc, "opening the log");
        uint8_t b[LOG_COPY + LOG_HEAD_USED];
        if ((rc = os_read(pf->log.f, b, sizeof(b), 0)) != SQLITE_OK) return say_rc(pf, rep, rc, "reading the log");
        int a1 = log_head_decode(pf, b, &lh), a2 = log_head_decode(pf, b + LOG_COPY, &l2);
        if (a2 == 1 && (a1 != 1 || l2.gen > lh.gen)) lh = l2, a1 = 1;
        if (a1 == 1) is = log_relation(&lh, &h[top]);
        told = a1 == 1 || (a1 == -2 && a2 == -2 && memcmp(lh.file_id, l2.file_id, 16) == 0);
        if (a1 == 1) {
        } else if (a1 == -2 || a2 == -2) {
            if (a1 != -2) lh = l2;
            is = memcmp(lh.file_id, h[top].prev_file_id, 16) ? LOG_OTHER : LOG_OLD;
        } else if ((a1 == -1 || a2 == -1) && !(flags & BD_PF_WITHOUT_LOG))
            return say(rep, BD_PF_DAMAGED, "the log beside the database is damaged at its start: the newest changes cannot be read");
        /* Neither was ever written: a cut before the first commit; no log. */

        /* All of it is in the file: only its removal did not work. */
        if (is == LOG_OURS && twins && !(h[top].flags & BD_DBH_LOG_NEEDED) && memcmp(lh.id, h[top].log_id, 16) == 0) is = LOG_OLD;
        if (is == LOG_OURS) {
            memcpy(pf->log.id, lh.id, 16);
            memcpy(pf->log.head, lh.head, WAL_HEAD);
            pf->log.gen = lh.gen;
        }
    }
    int unclean = is == LOG_OURS || !twins;

    /* A log of another database altogether, beside one that says it needs
     * none: one that was recovered, say, and given the name of the one that
     * was here. It has nothing to do with this file. */
    int strange = is == LOG_OTHER && told && memcmp(lh.file_id, h[top].file_id, 16) != 0 && !(h[top].flags & BD_DBH_LOG_NEEDED);
    if (((flags & BD_PF_WITHOUT_LOG) && (is == LOG_OURS || is == LOG_OTHER)) || strange) {
        log_close(pf);
        if (!pf->ro && (rc = set_log_aside(pf->path, rep)) != BD_PF_OK) return rc;
        is = LOG_NONE;
        if (!strange) one_broken = 1; /* look at everything */
    }
    if (rep) rep->log_needed = (h[top].flags & BD_DBH_LOG_NEEDED) != 0;
    if (is == LOG_OTHER)
        return say(rep, BD_PF_LOG_FOREIGN, "the file ending in -wal beside the database belongs to another state of it: one of the two was replaced");

    /* What this process or another wrote and did not flush, before it is
     * counted on. */
    if (unclean && !pf->ro) {
        int g = 1;
        if ((rc = os_sync(pf, pf->f, &g)) == SQLITE_OK && is == LOG_OURS) rc = os_sync(pf, pf->log.f, &g);
        if (rc != SQLITE_OK) return say_rc(pf, rep, rc, "flushing the database");
    }

    if (!unclean) {
        /* Written second, not flushed: the other one is on the disk for sure. */
        use_header(pf, &h[1 - top], 1 - top);
        pf->twin_ok = 1;
    } else {
        use_header(pf, &h[top], top);
    }
    if (is == LOG_OURS) {
        /* A cut while folding: the newest header may be there without all of
         * its guards. The one before it then has its own, untouched. */
        if (guards_check(pf) != SQLITE_OK) {
            if (!pf->damaged) return say(rep, BD_PF_IO, "the database could not be read");
            if (!good[1 - top] || log_relation(&lh, &h[1 - top]) != LOG_OURS) return say_rc(pf, rep, SQLITE_IOERR_DATA, "");
            pf->damaged = 0;
            use_header(pf, &h[1 - top], 1 - top);
            if (guards_check(pf) != SQLITE_OK) return say_rc(pf, rep, SQLITE_IOERR_DATA, "reading the guards");
        }
        rc = log_scan(pf, &pf->on_disk, rep);
        if (rc != SQLITE_OK && pf->damaged && !(pf->on_disk.flags & BD_DBH_LOG_NEEDED) &&
            memcmp(pf->on_disk.log_id, lh.id, 16) == 0 && pf->log.n <= pf->on_disk.log_frames) {
            /* A broken log that the file says it does not need: it is right
             * when all of its pages are there. (A log removed earlier lay
             * where a new one was being made when the power went.) */
            bd_pf_report keep = pf->damage;
            pf->damaged = 0;
            if (verify_all(pf, NULL, NULL) == SQLITE_OK) {
                rc = SQLITE_OK;
                pf->log.committed = pf->log.n = 0;
            } else {
                pf->damage = keep;
                pf->damaged = 1;
            }
        }
        if (rc != SQLITE_OK) return say_rc(pf, rep, rc, "reading the log");
        if (!pf->ro && (rc = state_again(pf, 1)) != SQLITE_OK) return say_rc(pf, rep, rc, "flushing the database");
        if (pf->log.committed) {
            pf->log.begun = 1;
            pf->log.marked = (pf->on_disk.flags & BD_DBH_LOG_NEEDED) != 0;
        }
    } else {
        if ((pf->on_disk.flags & BD_DBH_LOG_NEEDED) && !(flags & BD_PF_WITHOUT_LOG))
            return say(rep, BD_PF_LOG_MISSING, "the newest changes are in a file ending in -wal that belongs beside this one, and it is not there");
        if (one_broken && !pf->salvage) {
            /* A header is broken, and nothing says that the other is the
             * newest: it is when every page is what it says. */
            if ((rc = verify_all(pf, NULL, NULL)) != SQLITE_OK) return say_rc(pf, rep, rc, "reading the database");
        }
        sqlite3_int64 size = 0;
        rc = pf->f->pMethods->xFileSize(pf->f, &size);
        if (rc != SQLITE_OK) return say_rc(pf, rep, rc, "reading the file's size");
        if (pf->h.n_pages && size < offset_of(pf, leaf_block(pf, n_leaves(pf, pf->h.n_pages) - 1)) && !pf->salvage) {
            hurt(pf, 0, "the file ends too early: %lld bytes, for %u pages", (long long)size, (unsigned)pf->h.n_pages);
            return say_rc(pf, rep, SQLITE_IOERR_DATA, "");
        }
    }
    if (unclean && is != LOG_OURS && !pf->ro && (rc = state_again(pf, 0)) != SQLITE_OK) return say_rc(pf, rep, rc, "flushing the database");
    if (pf->salvage) {
        /* The header may be an older one: the first page knows the size. */
        uint8_t *b = pf->one;
        if (page_get(pf, 1, b, NULL) == SQLITE_OK && be32(b + 28) > pf->h.n_pages) pf->h.n_pages = be32(b + 28);
        pf->damaged = 0;
    }
    return BD_PF_OK;
}

int bd_pf_header_if_open(const char *path, bd_dbheader *out)
{
    int found = 0;
    lock_list();
    for (bd_pf *pf = g_open; pf && !found; pf = pf->next)
        if (strcmp(pf->path, path) == 0 || bd_same_file(pf->path, path) == 1) {
            *out = pf->h;
            found = 1;
        }
    unlock_list();
    return found;
}

static int db_exec(sqlite3 *db, const char *sql) { return sqlite3_exec(db, sql, NULL, NULL, NULL); }

int bd_pf_open(const char *path, const uint8_t *key, int flags, bd_pf **out, bd_pf_report *rep)
{
    bd_pf_report none;
    if (!rep) rep = &none;
    memset(rep, 0, sizeof(*rep));
    *out = NULL;
    sqlite3_vfs *os = layer();
    bd_pf *pf = os ? pf_new(path, os) : NULL;
    if (!pf) return say(rep, BD_PF_NOMEM, "out of memory");
    pf->ro = (flags & BD_PF_READ) != 0;
    pf->salvage = pf->ro && (flags & BD_PF_SALVAGE);
    pf->scratch = pf->ro && (flags & BD_PF_SCRATCH);
    /* Not twice in one process: on POSIX closing the second would let go of
     * the first one's lock. */
    bd_dbheader h;
    int rc = bd_pf_header_if_open(path, &h) ? say(rep, BD_PF_BUSY, "the database is open already") : os_open(pf, 0, rep);
    if (rc == BD_PF_OK) rc = take_lock(pf, (flags & BD_PF_LOCK_ELSEWHERE) != 0, rep);
    if (rc == BD_PF_OK) rc = find_state(pf, key, flags, rep);
    if (rc != BD_PF_OK) {
        pf_free(pf);
        return rc;
    }
    pf->own_pages = pf->h.n_pages;
    lock_list();
    pf->id = g_next_id++;
    pf->next = g_open;
    g_open = pf;
    unlock_list();
    char name[32];
    snprintf(name, sizeof(name), "brodalf-%d", pf->id);
    rc = sqlite3_open_v2(name, &pf->db, pf->ro && !pf->scratch ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE, "brodalf");
    /* Exclusive before anything is read: then SQLite keeps the log's index
     * in memory. The last one reads, and takes in a log a crash left. */
    if (rc == SQLITE_OK && !pf->ro)
        rc = db_exec(pf->db, "PRAGMA locking_mode=EXCLUSIVE; PRAGMA synchronous=FULL; PRAGMA secure_delete=FAST; "
                             "PRAGMA journal_size_limit=67108864;");
    if (rc == SQLITE_OK && !pf->ro) rc = sqlite3_wal_autocheckpoint(pf->db, FOLD_AT);
    if (rc == SQLITE_OK && pf->scratch) rc = db_exec(pf->db, "PRAGMA journal_mode=MEMORY; PRAGMA synchronous=OFF;");
    if (rc == SQLITE_OK) rc = db_exec(pf->db, "SELECT count(*) FROM sqlite_schema");
    if (rc == SQLITE_OK) {
        *out = pf;
        return BD_PF_OK;
    }
    rc = say_rc(pf, rep, rc, "opening the database");
    /* The log stays as it is. */
    pf->frozen = 1;
    sqlite3_close_v2(pf->db);
    pf_free(pf);
    return rc;
}

sqlite3 *bd_pf_db(bd_pf *pf) { return pf->db; }

int bd_pf_attach(bd_pf *of, sqlite3 *db, const char *as)
{
    char sql[128];
    sqlite3_snprintf(sizeof(sql), sql, "ATTACH 'brodalf-%d' AS %s; SELECT count(*) FROM %s.sqlite_schema", of->id, as, as);
    return db_exec(db, sql);
}
const bd_dbheader *bd_pf_header(bd_pf *pf) { return &pf->h; }

int bd_pf_damage(bd_pf *pf, bd_pf_report *rep)
{
    sqlite3_mutex_enter(pf->m);
    int d = pf->damaged;
    if (d && rep) *rep = pf->damage;
    sqlite3_mutex_leave(pf->m);
    return d;
}

int bd_pf_verify(bd_pf *pf, int (*tick)(void *ctx, int64_t done, int64_t total), void *ctx, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    /* Of a page that is newer in the log, the file's own may be half
     * written since a cut. */
    int rc = pf->frozen ? BD_PF_OK : bd_pf_fold(pf, rep);
    if (rc != BD_PF_OK) return rc;
    rc = verify_all(pf, tick, ctx);
    if (rc == SQLITE_INTERRUPT) return say(rep, BD_PF_IO, "stopped");
    return rc == SQLITE_OK ? BD_PF_OK : say_rc(pf, rep, rc, "reading the database");
}

int bd_pf_fold(bd_pf *pf, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    if (pf->ro) return BD_PF_OK;
    int rc = sqlite3_wal_checkpoint_v2(pf->db, "main", SQLITE_CHECKPOINT_PASSIVE, NULL, NULL);
    if (rc == SQLITE_OK && !log_is_folded(pf)) rc = SQLITE_BUSY;
    return rc == SQLITE_OK ? BD_PF_OK : say_rc(pf, rep, rc, "writing the changes into the database");
}

int bd_pf_freeze(bd_pf *pf, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    if (pf->ro) return BD_PF_OK;
    /* Under the connection's own lock, so that no commit comes between. */
    sqlite3_mutex *m = sqlite3_db_mutex(pf->db);
    sqlite3_mutex_enter(m);
    int rc = bd_pf_fold(pf, rep);
    if (rc == BD_PF_OK) {
        pf->frozen = 1;
        sqlite3_wal_autocheckpoint(pf->db, 0);
    }
    sqlite3_mutex_leave(m);
    return rc;
}
void bd_pf_thaw(bd_pf *pf)
{
    if (pf->ro || !pf->frozen) return;
    pf->frozen = 0;
    if (!pf->lazy) sqlite3_wal_autocheckpoint(pf->db, FOLD_AT);
}

/* A folding flushes the log before it writes a page, so none is begun while
 * a flush of the log does not flush. */
int bd_pf_lazy(bd_pf *pf, int on)
{
    if (pf->ro) return 0;
    sqlite3_mutex *m = sqlite3_db_mutex(pf->db);
    sqlite3_mutex_enter(m);
    int was = pf->lazy;
    pf->lazy = on != 0;
    if (!pf->frozen) sqlite3_wal_autocheckpoint(pf->db, on ? 0 : FOLD_AT);
    sqlite3_mutex_leave(m);
    return was;
}

int bd_pf_key(bd_pf *pf, uint8_t key[32])
{
    if (pf->have_key) memcpy(key, pf->master, 32);
    return pf->have_key;
}

int bd_pf_ready(bd_pf *pf)
{
    if (pf->ro) return EROFS;
    sqlite3_mutex_enter(pf->m);
    errno = 0;
    int rc = log_os_open(pf, 1), e = 0;
    if (rc != SQLITE_OK) {
        e = pf->os->xGetLastError ? pf->os->xGetLastError(pf->os, 0, NULL) : errno;
#ifdef _WIN32
        /* ERROR_HANDLE_DISK_FULL, _DISK_FULL, _ACCESS_DENIED, _WRITE_PROTECT */
        e = e == 39 || e == 112 ? ENOSPC : e == 5 ? EACCES : e == 19 ? EROFS : EIO;
#endif
        if (!e) e = EIO;
    }
    sqlite3_mutex_leave(pf->m);
    return e;
}

int bd_pf_away(bd_pf *pf) { return pf->dead || pf->away; }

int bd_pf_there(bd_pf *pf)
{
    uint8_t b[16];
    if (pf->dead || pf->away) return 0;
    sqlite3_mutex_enter(pf->m);
    int rc = asked(pf, pf->f->pMethods->xRead(pf->f, b, sizeof(b), 0));
    sqlite3_mutex_leave(pf->m);
    return rc == SQLITE_OK;
}

int bd_pf_flush(bd_pf *pf, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    if (pf->ro) return BD_PF_OK;
    if (pf->dead) return say(rep, BD_PF_IO, "the database could not be opened again");
    sqlite3_mutex *m = sqlite3_db_mutex(pf->db);
    sqlite3_mutex_enter(m); /* no commit is half written */
    sqlite3_mutex_enter(pf->m);
    int rc = pf->lost_rc;
    pf->lost_rc = SQLITE_OK;
    if (rc == SQLITE_OK && pf->log.open && pf->log.dirty && pf->log.commit_end) rc = asked(pf, log_sync(pf));
    sqlite3_mutex_leave(pf->m);
    sqlite3_mutex_leave(m);
    return rc == SQLITE_OK ? BD_PF_OK : say_rc(pf, rep, rc, "flushing the log");
}

int bd_pf_close(bd_pf *pf, bd_pf_report *rep)
{
    if (!pf) return BD_PF_OK;
    if (rep) memset(rep, 0, sizeof(*rep));
    pf->frozen = pf->lazy = 0;
    int rc = BD_PF_OK;
    if (pf->dead) pf->data_dirty = pf->staged = 0;
    if (pf->db) {
        if (!sqlite3_get_autocommit(pf->db)) (void)db_exec(pf->db, "ROLLBACK");
        rc = bd_pf_fold(pf, rep);
        int e = sqlite3_close(pf->db);
        if (e != SQLITE_OK) return say(rep, BD_PF_BUSY, "the database is still in use here");
        pf->db = NULL;
    }
    sqlite3_mutex_enter(pf->m);
    if (!pf->ro && !pf->dead) {
        if (pf->data_dirty || pf->staged) {
            int e = make_last(pf, !log_is_folded(pf));
            if (e != SQLITE_OK && rc == BD_PF_OK) rc = say_rc(pf, rep, e, "writing the header");
        }
        /* A log that was left over, or whose removal did not work. */
        if (rc == BD_PF_OK && pf->log.open) (void)log_remove(pf);
        if (!pf->twin_ok && !pf->staged && !pf->data_dirty && log_is_folded(pf)) (void)twin_write(pf, 0);
    }
    sqlite3_mutex_leave(pf->m);
    pf_free(pf);
    return rc;
}

/* ---- The header --------------------------------------------------------------------------------- */

static void take_saved(bd_dbheader *to, const bd_dbheader *from)
{
    const uint32_t own = BD_DBH_HAS_RECOVERY;
    to->flags = (to->flags & ~own) | (from->flags & own);
    memcpy(to->catalog_id, from->catalog_id, 16);
    memcpy(to->save_id, from->save_id, 16);
    memcpy(to->line_id, from->line_id, 16);
    to->number = from->number;
    to->saved_ms = from->saved_ms;
    to->n_ancestors = from->n_ancestors;
    to->ancestors_total = from->ancestors_total;
    memcpy(to->ancestor, from->ancestor, sizeof(to->ancestor));
    memcpy(to->key_block, from->key_block, sizeof(to->key_block));
    memcpy(to->recovery_block, from->recovery_block, sizeof(to->recovery_block));
}

void bd_pf_set_header(bd_pf *pf, const bd_dbheader *h)
{
    if (pf->ro) return;
    sqlite3_mutex_enter(pf->m);
    take_saved(&pf->h, h);
    pf->staged = 1;
    sqlite3_mutex_leave(pf->m);
}

static int header_now(bd_pf *pf, int twice)
{
    int rc = make_last(pf, !log_is_folded(pf));
    return rc == SQLITE_OK && twice ? twin_write(pf, 1) : rc;
}

int bd_pf_set_key_blocks(bd_pf *pf, const uint8_t key_block[BD_DBH_KEY_BLOCK], const uint8_t *recovery_block, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    if (pf->ro) return say(rep, BD_PF_NO_ACCESS, "the database is open for reading only");
    sqlite3_mutex_enter(pf->m);
    bd_dbheader was = pf->h;
    memcpy(pf->h.key_block, key_block, BD_DBH_KEY_BLOCK);
    memset(pf->h.recovery_block, 0, BD_DBH_KEY_BLOCK);
    pf->h.flags &= ~(uint32_t)BD_DBH_HAS_RECOVERY;
    if (recovery_block) {
        memcpy(pf->h.recovery_block, recovery_block, BD_DBH_KEY_BLOCK);
        pf->h.flags |= BD_DBH_HAS_RECOVERY;
    }
    pf->staged = 1;
    int rc = header_now(pf, 1);
    if (rc != SQLITE_OK) { /* back to the old ones, which the caller goes on using */
        memcpy(pf->h.key_block, was.key_block, BD_DBH_KEY_BLOCK);
        memcpy(pf->h.recovery_block, was.recovery_block, BD_DBH_KEY_BLOCK);
        pf->h.flags = was.flags;
        pf->staged = 1;
        (void)header_now(pf, 1);
    }
    rc = rc == SQLITE_OK ? BD_PF_OK : say_rc(pf, rep, rc, "writing the header");
    sqlite3_mutex_leave(pf->m);
    return rc;
}

/* ---- Writing a file anew ---------------------------------------------------------------------------- */

/* A new file under a name of its own until it is whole (<path>.new). */
static int build_begin(const char *path, const bd_dbheader *h, const uint8_t *key, bd_pf **out, bd_pf_report *rep)
{
    *out = NULL;
    sqlite3_vfs *os = layer();
    if (!os) return say(rep, BD_PF_NOMEM, "out of memory");
    if ((h->flags & BD_DBH_ENCRYPTED) && !key) return say(rep, BD_PF_NEEDS_KEY, "an encrypted database needs a key");
    char *tmp = sqlite3_mprintf("%s.new", path);
    bd_pf *pf = tmp ? pf_new(tmp, os) : NULL;
    if (tmp) bd_remove(tmp); /* left by a cut */
    sqlite3_free(tmp);
    if (!pf) return say(rep, BD_PF_NOMEM, "out of memory");
    if (bd_test_pf_fan) pf->fan = bd_test_pf_fan;
    int rc = os_open(pf, 1, rep);
    if (rc == BD_PF_OK) {
        pf->h = *h;
        pf->h.flags &= BD_DBH_ENCRYPTED | BD_DBH_HAS_RECOVERY;
        pf->h.page_size = PAGE;
        pf->h.fan = pf->fan;
        pf->h.n_pages = pf->h.log_frames = 0;
        memset(pf->h.root, 0, sizeof(pf->h.root));
        pf->h.log_gen++;
        if (bd_random_bytes(pf->h.file_id, 16) != 0 || bd_random_bytes(pf->h.log_id, 16) != 0) rc = say(rep, BD_PF_IO, "the system gives no random numbers");
    }
    if (rc != BD_PF_OK) {
        pf_free(pf);
        return rc;
    }
    if (h->flags & BD_DBH_ENCRYPTED) {
        bd_secret_lock(pf->master, sizeof(pf->master));
        memcpy(pf->master, key, 32);
        pf->have_key = 1;
    }
    crypt_set(&pf->c, pf->have_key ? key : NULL, pf->h.file_id);
    pf->on_disk = pf->h;
    pf->place = 1; /* so the first header is written to place 0 */
    pf->grown = pf->staged = 1;
    *out = pf;
    return BD_PF_OK;
}

static int build_end(bd_pf *pf, int rc, const char *path, int replace, bd_pf_report *rep)
{
    if (rc == SQLITE_OK) rc = header_now(pf, 1);
    int code = rc == SQLITE_OK ? BD_PF_OK : say_rc(pf, rep, rc, "writing the new file");
    char *tmp = sqlite3_mprintf("%s", pf->path);
    pf_free(pf);
    if (!tmp) return say(rep, BD_PF_NOMEM, "out of memory");
    if (code == BD_PF_OK && !replace) { /* of a database that was here before */
        char *log = sqlite3_mprintf("%s-wal", path);
        bd_stat_t st;
        if (log && bd_stat_ex(log, &st) == 0 && bd_stat_ex(path, &st) == 1) code = set_log_aside(path, rep);
        sqlite3_free(log);
    }
    if (code == BD_PF_OK) {
        int r = replace ? bd_rename_replace(tmp, path) : bd_rename_noreplace(tmp, path);
        bd_stat_t st;
        if (r == -1 && !replace && bd_stat_ex(path, &st) == 0) code = say(rep, BD_PF_EXISTS, "there is a file of that name already");
        else if (r == -1) code = say(rep, BD_PF_IO, "the new file could not be given its name (%s)", strerror(errno));
        else if (r != 0) code = say(rep, BD_PF_IO, "the new file has its name, but the disk did not confirm that");
        if (r != -1) {
            sqlite3_free(tmp);
            return code;
        }
    }
    bd_remove(tmp);
    sqlite3_free(tmp);
    return code;
}

int bd_pf_create(const char *path, const bd_dbheader *h, const uint8_t *key, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    bd_stat_t st;
    if (bd_stat_ex(path, &st) == 0) return say(rep, BD_PF_EXISTS, "there is a file of that name already");
    bd_dbheader n;
    memset(&n, 0, sizeof(n));
    take_saved(&n, h);
    n.flags = h->flags;
    bd_pf *pf;
    int rc = build_begin(path, &n, key, &pf, rep);
    if (rc != BD_PF_OK) return rc;
    /* An empty SQLite database, as SQLite itself would write it. */
    uint8_t *b = pf->one;
    memset(b, 0, PAGE);
    memcpy(b, "SQLite format 3", 16);
    b[16] = PAGE >> 8;
    b[18] = b[19] = 2; /* with a log */
    b[20] = RESERVED;
    b[21] = 64;
    b[22] = b[23] = 32;
    put_be32(b + 24, 1); /* changes */
    put_be32(b + 28, 1); /* pages */
    put_be32(b + 92, 1); /* the change the number of pages is of */
    put_be32(b + 96, SQLITE_VERSION_NUMBER);
    b[100] = 13; /* the table of tables: a leaf without rows */
    b[105] = USABLE >> 8;
    b[106] = (uint8_t)USABLE;
    uint8_t page[PAGE];
    memcpy(page, b, PAGE);
    return build_end(pf, page_put(pf, 1, page), path, 0, rep);
}

/* Every page of from, whose log is folded, into a new file beside it; to is
 * then whole but for its header. */
static int copy_anew(bd_pf *from, const char *path, const bd_dbheader *new_h, const uint8_t *new_key, bd_pf **out, bd_pf_report *rep)
{
    bd_pf *to = NULL;
    bd_dbheader h = from->h;
    h.flags = new_h->flags & (BD_DBH_ENCRYPTED | BD_DBH_HAS_RECOVERY);
    memcpy(h.key_block, new_h->key_block, sizeof(h.key_block));
    memcpy(h.recovery_block, new_h->recovery_block, sizeof(h.recovery_block));
    memcpy(h.prev_file_id, h.file_id, 16);
    int code = build_begin(path, &h, new_key, &to, rep);
    if (code != BD_PF_OK) return code;
    uint8_t *b = sqlite3_malloc(PAGE);
    int rc = b ? SQLITE_OK : SQLITE_NOMEM, wrc = SQLITE_OK;
    for (uint32_t p = 1; p <= from->h.n_pages && rc == SQLITE_OK && wrc == SQLITE_OK; p++) {
        rc = page_get(from, p, b, NULL);
        if (rc == SQLITE_OK) wrc = page_put(to, p, b);
    }
    if (b) crypto_wipe(b, PAGE);
    sqlite3_free(b);
    if (rc != SQLITE_OK) code = say_rc(from, rep, rc, "reading the database");
    else if (wrc != SQLITE_OK) code = say_rc(to, rep, wrc, "writing the new file");
    if (code != BD_PF_OK) (void)build_end(to, SQLITE_ABORT, path, 1, NULL);
    else *out = to;
    return code;
}

int bd_pf_recrypt(bd_pf *pf, const bd_dbheader *new_h, const uint8_t *new_key, bd_pf_report *rep)
{
    bd_pf_report r;
    if (!rep) rep = &r;
    memset(rep, 0, sizeof(*rep));
    if (pf->ro) return say(rep, BD_PF_NO_ACCESS, "the database is open for reading only");
    if (pf->dead) return say(rep, BD_PF_IO, "the database could not be opened again");
    sqlite3_mutex *m = sqlite3_db_mutex(pf->db);
    sqlite3_mutex_enter(m);
    int busy = !sqlite3_get_autocommit(pf->db) || pf->frozen;
    for (sqlite3_stmt *st = NULL; !busy && (st = sqlite3_next_stmt(pf->db, st)) != NULL;) busy = sqlite3_stmt_busy(st);
    if (busy) {
        sqlite3_mutex_leave(m);
        return say(rep, BD_PF_BUSY, "the database is in use");
    }
    bd_pf *to = NULL;
    uint8_t old_key[32];
    int had_key = pf->have_key, code = BD_PF_OK;
    memcpy(old_key, pf->master, 32);
    /* The log emptied, so that SQLite begins a new one with the next change. */
    int rc = sqlite3_wal_checkpoint_v2(pf->db, "main", SQLITE_CHECKPOINT_TRUNCATE, NULL, NULL);
    sqlite3_mutex_enter(pf->m);
    if (rc == SQLITE_OK && !log_is_folded(pf)) rc = SQLITE_BUSY;
    if (rc == SQLITE_OK) rc = header_now(pf, 1);
    if (rc == SQLITE_OK) rc = log_remove(pf);
    if (rc != SQLITE_OK) code = say_rc(pf, rep, rc, "writing the changes into the database");
    if (code == BD_PF_OK) code = copy_anew(pf, pf->path, new_h, new_key, &to, rep);
    if (code == BD_PF_OK) {
        /* Windows gives a name only to a file nobody has open, and takes
         * the name only from such a one. The caller's lock keeps others
         * away meanwhile. */
        pf->f->pMethods->xUnlock(pf->f, SQLITE_LOCK_NONE);
        pf->f->pMethods->xClose(pf->f);
        pf->open = pf->locked = 0;
        int done = build_end(to, SQLITE_OK, pf->path, 1, rep);
        bd_dbheader now;
        guards_forget(pf);
        crypt_end(&pf->c);
        if (had_key) bd_secret_unlock(pf->master, sizeof(pf->master));
        pf->have_key = pf->data_dirty = pf->staged = pf->twin_ok = pf->grown = 0;
        pf->w_n = pf->r_n = pf->r_run = 0;
        pf->r_next = 0;
        pf->log.n = pf->log.commit_end = pf->log.committed = pf->log.flushed = pf->log.folded = pf->log.page1 = 0;
        pf->log.at = pf->log.cnt = pf->log.done = 0;
        pf->log.dirty = pf->log.flush_failed = pf->log.marked = pf->log.grown = pf->log.asm_have = pf->log.fresh = 0;
        bd_pf_report again;
        memset(&again, 0, sizeof(again));
        int is = BD_PF_IO;
        for (int i = 0; i < 2 && is != BD_PF_OK; i++) {
            is = os_open(pf, 0, &again);
            if (is == BD_PF_OK) is = take_lock(pf, 1, &again);
            /* Which of the two is there, when that was not confirmed. */
            uint8_t head[BD_DBH_SIZE];
            const uint8_t *key = new_key;
            if (is == BD_PF_OK && done != BD_PF_OK && had_key && os_read(pf->f, head, sizeof(head), 0) == SQLITE_OK &&
                bd_dbh_decode(head, &now) == BD_DBH_OK && (now.flags & BD_DBH_ENCRYPTED) && bd_dbh_check_key(head, old_key) == BD_DBH_OK)
                key = old_key;
            if (is == BD_PF_OK) is = find_state(pf, key, 0, &again);
            if (is != BD_PF_OK && pf->open) {
                if (pf->locked) pf->f->pMethods->xUnlock(pf->f, SQLITE_LOCK_NONE);
                pf->f->pMethods->xClose(pf->f);
                pf->open = pf->locked = 0;
            }
        }
        code = done;
        if (is != BD_PF_OK) {
            pf->dead = 1;
            *rep = again;
            code = is;
        }
    }
    crypto_wipe(old_key, sizeof(old_key));
    sqlite3_mutex_leave(pf->m);
    sqlite3_mutex_leave(m);
    return code;
}

/* ---- Packed copies -------------------------------------------------------------------------------------
 *
 * One header; then pieces: its length and the length of what it holds (4
 * bytes each), the bytes (zstd, a frame of its own), the check. A piece holds
 * up to 256 pages of 4,032 bytes. The last has length 0 and the number of
 * pieces before it. Each is bound to its number and to the header. */

enum { PIECE_PAGES = 256, PIECE_RAW = PIECE_PAGES * USABLE, MAX_THREADS = 16 };

typedef struct {
    bd_pf *pf;           /* packing: read from it */
    const uint8_t *skip; /* a bit for each page that holds nothing */
    uint32_t first, pages;
    crypt c;
    uint8_t bind[16];
    uint64_t piece;
    int level;
    uint8_t *raw, *out;
    size_t out_cap, out_len, raw_len;
    int rc; /* SQLite's code */
} piece_job;

static void piece_pack(void *arg)
{
    piece_job *j = arg;
    uint8_t *page = sqlite3_malloc(PAGE);
    j->rc = page ? SQLITE_OK : SQLITE_NOMEM;
    for (uint32_t i = 0; i < j->pages && j->rc == SQLITE_OK;) {
        sqlite3_mutex_enter(j->pf->m);
        for (int k = 0; k < 16 && i < j->pages && j->rc == SQLITE_OK; k++, i++) {
            uint32_t p = j->first + i;
            if (j->skip && (j->skip[p / 8] >> (p % 8) & 1)) memset(j->raw + (size_t)i * USABLE, 0, USABLE);
            else if ((j->rc = page_get(j->pf, p, page, NULL)) == SQLITE_OK) memcpy(j->raw + (size_t)i * USABLE, page, USABLE);
        }
        sqlite3_mutex_leave(j->pf->m);
    }
    /* The copy is of a database with a log again (page_get). */
    if (j->rc == SQLITE_OK && j->first == 1) j->raw[18] = j->raw[19] = 2;
    if (page) crypto_wipe(page, PAGE);
    sqlite3_free(page);
    if (j->rc != SQLITE_OK) return;
    j->raw_len = (size_t)j->pages * USABLE;
    size_t n = ZSTD_compress(j->out + 8, j->out_cap - 8 - CHECK, j->raw, j->raw_len, j->level);
    if (ZSTD_isError(n)) {
        j->rc = SQLITE_NOMEM;
        return;
    }
    put_le32(j->out, (uint32_t)n);
    put_le32(j->out + 4, (uint32_t)j->raw_len);
    if (seal(&j->c, K_PACK, j->piece, j->bind, j->out + 8, n) != 0) j->rc = SQLITE_IOERR;
    j->out_len = 8 + n + CHECK;
}

static void piece_unpack(void *arg)
{
    piece_job *j = arg;
    size_t n = j->out_len;
    j->rc = SQLITE_IOERR_DATA;
    if (unseal(&j->c, K_PACK, j->piece, j->bind, j->out, n) != 0) return;
    size_t got = ZSTD_decompress(j->raw, PIECE_RAW, j->out, n);
    if (!ZSTD_isError(got) && got == j->raw_len) j->rc = SQLITE_OK;
}

static void jobs_free(piece_job *j, int n)
{
    for (int i = 0; j && i < n; i++) {
        if (j[i].raw) crypto_wipe(j[i].raw, PIECE_RAW);
        if (j[i].out) crypto_wipe(j[i].out, j[i].out_cap);
        sqlite3_free(j[i].raw);
        sqlite3_free(j[i].out);
        crypt_end(&j[i].c);
    }
    sqlite3_free(j);
}

static piece_job *jobs_new(int n, const crypt *c, const uint8_t bind[16])
{
    piece_job *j = sqlite3_malloc64((sqlite3_uint64)n * sizeof(*j));
    if (!j) return NULL;
    memset(j, 0, (size_t)n * sizeof(*j));
    for (int i = 0; i < n; i++) {
        j[i].out_cap = ZSTD_compressBound(PIECE_RAW) + 8 + CHECK;
        j[i].raw = sqlite3_malloc(PIECE_RAW);
        j[i].out = sqlite3_malloc64(j[i].out_cap);
        memcpy(j[i].bind, bind, 16);
        memcpy(&j[i].c, c, sizeof(*c));
        j[i].c.left = 0; /* its own random numbers */
        if (c->on) bd_secret_lock(j[i].c.key, 32);
        if (!j[i].raw || !j[i].out) {
            jobs_free(j, n);
            return NULL;
        }
    }
    return j;
}

/* The jobs beside each other; without threads one after another. */
static void jobs_run(piece_job *j, int n, bd_thread_fn fn)
{
    bd_thread *t[MAX_THREADS] = {NULL};
    for (int i = 1; i < n; i++) t[i] = bd_thread_start(fn, &j[i]);
    if (n) fn(&j[0]);
    for (int i = 1; i < n; i++) {
        if (t[i]) bd_thread_join(t[i]);
        else fn(&j[i]);
    }
}

static int thread_count(int threads)
{
    if (threads <= 0) threads = bd_cpu_count() < 4 ? bd_cpu_count() : 4;
    return threads > MAX_THREADS ? MAX_THREADS : threads;
}

/* The pages SQLite has free and will not read again: a bit each. What was in
 * them (rows that were deleted) does not go into a copy. *out NULL when
 * there are none. */
static int free_pages(bd_pf *pf, uint8_t **out)
{
    *out = NULL;
    sqlite3_mutex_enter(pf->m);
    uint32_t n = pages_there(pf), seen = 0;
    uint8_t *b = sqlite3_malloc(PAGE);
    int rc = b ? page_get(pf, 1, b, NULL) : SQLITE_NOMEM;
    uint32_t trunk = rc == SQLITE_OK ? be32(b + 32) : 0;
    if (trunk && !(*out = sqlite3_malloc64((sqlite3_uint64)n / 8 + 1))) rc = SQLITE_NOMEM;
    if (*out) memset(*out, 0, (size_t)n / 8 + 1);
    while (rc == SQLITE_OK && trunk) {
        if (trunk > n || seen++ > n) { rc = SQLITE_CORRUPT; break; }
        if ((rc = page_get(pf, trunk, b, NULL)) != SQLITE_OK) break;
        uint32_t k = be32(b + 4);
        if (k > USABLE / 4 - 2) { rc = SQLITE_CORRUPT; break; }
        for (uint32_t i = 0; i < k; i++) {
            uint32_t p = be32(b + 8 + 4 * i);
            if (p == 0 || p > n) { rc = SQLITE_CORRUPT; break; }
            (*out)[p / 8] |= (uint8_t)(1u << (p % 8));
        }
        trunk = be32(b);
    }
    sqlite3_free(b);
    sqlite3_mutex_leave(pf->m);
    return rc;
}

static void bind_to(const uint8_t *header, uint8_t bind[16])
{
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, header, BD_DBH_SIZE);
    blake3_hasher_finalize(&h, bind, 16);
}

int bd_pf_pack(bd_pf *pf, const uint8_t *key, int level, int threads, bd_pf_write_fn write, void *ctx, bd_pf_report *rep)
{
    if (!key && pf->have_key) key = pf->master;
    if (rep) memset(rep, 0, sizeof(*rep));
    if (!pf->ro && !pf->frozen) return say(rep, BD_PF_DB, "the database was not held still (bd_pf_freeze)");
    sqlite3_mutex_enter(pf->m);
    bd_dbheader h = pf->h;
    sqlite3_mutex_leave(pf->m);
    h.n_pages = pages_there(pf);
    h.flags = (h.flags & BD_DBH_HAS_RECOVERY) | (key ? BD_DBH_ENCRYPTED : 0) | BD_DBH_PACKED;
    h.seq = h.log_gen = 0;
    h.log_frames = 0;
    memset(h.log_id, 0, 16);
    memset(h.root, 0, sizeof(h.root));
    memset(h.prev_file_id, 0, 16);
    if (bd_random_bytes(h.file_id, 16) != 0) return say(rep, BD_PF_IO, "the system gives no random numbers");
    uint8_t head[BD_DBH_SIZE], bind[16], *skip = NULL;
    bd_dbh_encode(&h, key, head);
    bind_to(head, bind);
    crypt c;
    crypt_set(&c, key, h.file_id);
    int nt = thread_count(threads), stopped = 0;
    int rc = free_pages(pf, &skip);
    piece_job *j = rc == SQLITE_OK ? jobs_new(nt, &c, bind) : NULL;
    if (rc == SQLITE_OK && !j) rc = SQLITE_NOMEM;
    if (rc == SQLITE_OK) stopped = write(ctx, head, sizeof(head)) != 0;
    uint64_t piece = 0;
    for (uint32_t p = 1; p <= h.n_pages && rc == SQLITE_OK && !stopped;) {
        int n = 0;
        for (; n < nt && p <= h.n_pages; n++) {
            j[n].pf = pf;
            j[n].skip = skip;
            j[n].first = p;
            j[n].pages = h.n_pages - p + 1 < PIECE_PAGES ? h.n_pages - p + 1 : PIECE_PAGES;
            j[n].piece = piece++;
            j[n].level = level;
            p += j[n].pages;
        }
        jobs_run(j, n, piece_pack);
        for (int i = 0; i < n && rc == SQLITE_OK && !stopped; i++) {
            rc = j[i].rc;
            if (rc == SQLITE_OK) stopped = write(ctx, j[i].out, j[i].out_len) != 0;
        }
    }
    if (rc == SQLITE_OK && !stopped) {
        uint8_t last[8 + CHECK];
        put_le32(last, 0);
        put_le32(last + 4, (uint32_t)piece);
        if (seal(&c, K_PACK, piece, bind, last + 8, 0) != 0) rc = SQLITE_IOERR;
        else stopped = write(ctx, last, sizeof(last)) != 0;
    }
    jobs_free(j, nt);
    sqlite3_free(skip);
    crypt_end(&c);
    if (rc != SQLITE_OK) return say_rc(pf, rep, rc, "making the copy");
    return stopped ? say(rep, BD_PF_IO, "the copy could not be written") : BD_PF_OK;
}

int bd_pf_unpack(const char *from, const uint8_t *key, const char *to, bd_pf_report *rep)
{
    if (rep) memset(rep, 0, sizeof(*rep));
    bd_stat_t st;
    if (to && bd_stat_ex(to, &st) == 0) return say(rep, BD_PF_EXISTS, "there is a file of that name already");
    FILE *f = bd_fopen_own(from);
    if (!f) return bd_stat_ex(from, &st) == 1 ? say(rep, BD_PF_NOT_FOUND, "the copy is not there")
                                              : say(rep, BD_PF_NO_ACCESS, "the copy cannot be opened (%s)", strerror(errno));
    uint8_t head[BD_DBH_SIZE], bind[16];
    bd_dbheader h;
    int code = BD_PF_OK;
    size_t got = fread(head, 1, sizeof(head), f);
    if (got < sizeof(head)) memset(head + got, 0, sizeof(head) - got);
    int d = bd_dbh_decode(head, &h);
    if (ferror(f)) code = say(rep, BD_PF_IO, "the copy cannot be read (%s)", strerror(errno));
    else if (d == BD_DBH_NOT_OURS) code = say(rep, BD_PF_NOT_OURS, "this is not a BRODALF database");
    else if (d == BD_DBH_OTHER_FORMAT) code = say(rep, BD_PF_OTHER_FORMAT, "the copy is of another version of BRODALF");
    else if (d != BD_DBH_OK) code = say(rep, BD_PF_DAMAGED, "the copy's header is damaged");
    else if (!(h.flags & BD_DBH_PACKED)) code = say(rep, BD_PF_NOT_OURS, "this is a database, not a packed copy of one");
    else if (h.page_size != PAGE || h.n_pages == 0) code = say(rep, BD_PF_DAMAGED, "the copy's header is damaged");
    else if ((h.flags & BD_DBH_ENCRYPTED) && !key) code = say(rep, BD_PF_NEEDS_KEY, "the copy is encrypted");
    else if ((h.flags & BD_DBH_ENCRYPTED) && bd_dbh_check_key(head, key) != BD_DBH_OK) code = say(rep, BD_PF_WRONG_KEY, "the key does not open this copy");
    if (code != BD_PF_OK) {
        fclose(f);
        return code;
    }
    bind_to(head, bind);
    crypt c;
    crypt_set(&c, h.flags & BD_DBH_ENCRYPTED ? key : NULL, h.file_id);
    int nt = thread_count(0), rc = SQLITE_OK, end = 0, bad = 0;
    piece_job *j = jobs_new(nt, &c, bind);
    bd_pf *pf = NULL;
    uint8_t *page = sqlite3_malloc(PAGE);
    if (!j || !page) code = say(rep, BD_PF_NOMEM, "out of memory");
    if (code == BD_PF_OK && to) code = build_begin(to, &h, key, &pf, rep);
    uint64_t piece = 0;
    uint32_t pages = 0;
    while (code == BD_PF_OK && rc == SQLITE_OK && !end && !bad) {
        int n = 0;
        for (; n < nt && !end && !bad; n++) {
            uint8_t len[8];
            if (fread(len, 1, 8, f) != 8) { bad = 1; break; }
            size_t clen = le32(len);
            uint32_t raw = le32(len + 4);
            if (clen == 0) {
                uint8_t check[CHECK + 1];
                bad = raw != piece || fread(check, 1, CHECK + 1, f) != CHECK || unseal(&c, K_PACK, piece, bind, check, 0) != 0;
                end = !bad;
                break;
            }
            if (clen > j[n].out_cap - CHECK || raw > PIECE_RAW || raw % USABLE || fread(j[n].out, 1, clen + CHECK, f) != clen + CHECK) { bad = 1; break; }
            j[n].out_len = clen;
            j[n].raw_len = raw;
            j[n].piece = piece++;
        }
        jobs_run(j, n, piece_unpack);
        for (int i = 0; i < n && rc == SQLITE_OK; i++) {
            if (j[i].rc != SQLITE_OK) { bad = 1; break; }
            memset(page, 0, PAGE);
            for (size_t at = 0; at < j[i].raw_len && rc == SQLITE_OK; at += USABLE) {
                pages++;
                if (!pf) continue;
                memcpy(page, j[i].raw + at, USABLE);
                rc = page_put(pf, pages, page);
            }
        }
    }
    int unread = ferror(f) != 0;
    fclose(f);
    if (code == BD_PF_OK && rc == SQLITE_OK) {
        if (unread) code = say(rep, BD_PF_IO, "the copy cannot be read to its end");
        else if (bad || pages != h.n_pages) code = say(rep, BD_PF_DAMAGED, "the copy is damaged or cut short (piece %llu)", (unsigned long long)piece);
    }
    if (page) crypto_wipe(page, PAGE);
    sqlite3_free(page);
    jobs_free(j, nt);
    crypt_end(&c);
    if (pf) {
        int e = build_end(pf, code == BD_PF_OK ? rc : SQLITE_ABORT, to, 0, code == BD_PF_OK ? rep : NULL);
        if (code == BD_PF_OK) code = e;
    }
    return code;
}
