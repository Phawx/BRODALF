#include "hashfast.h"

#include "hashjoin.h"
#include "platform.h"

#include "blake3_impl.h"

#include <stdlib.h>
#include <string.h>

/* ---- Big inputs ------------------------------------------------------------ */

enum { POOL_MAX = 64 };
/* The least one thread is handed: 128 KiB take 16 to 45 microseconds, handing
 * them to a thread that is awake about 1. */
#define GRAIN_MIN ((size_t)128 * 1024)

/* A right half waiting for a thread. It lives on the stack of the thread
 * that forked, which does not leave before it is done. */
typedef struct job {
    const bd_hash_half *half;
    size_t grain;
    struct job *above, *below; /* in the pool's pile */
    enum { JOB_WAITS, JOB_TAKEN, JOB_DONE } state;
} job;

struct bd_hash_pool {
    bd_mutex *m;
    bd_cond *work; /* a job was put down, or stop */
    bd_cond *done; /* a job was done, or put down while someone waits here */
    job *top;      /* the newest; a thread takes the newest, whose data the
                      caches are likeliest to hold and which holds up the least */
    int idle;      /* threads waiting at work */
    int waiting;   /* threads waiting at done */
    int stop;
    int threads; /* the callers' own not counted */
    bd_thread *t[POOL_MAX];
};

/* What a thread that hashes for a pool sets while it does. */
typedef struct {
    bd_hash_forker f; /* first */
    bd_hash_pool *p;
} pool_forker;

static void pile_take(bd_hash_pool *p, job *j)
{
    if (j->above) j->above->below = j->below;
    else p->top = j->below;
    if (j->below) j->below->above = j->above;
    j->state = JOB_TAKEN;
}

static void pool_fork(bd_hash_forker *f, const bd_hash_half *left, const bd_hash_half *right);

static void half_run(bd_hash_pool *p, size_t grain, const bd_hash_half *h)
{
    pool_forker pf = {{pool_fork, grain}, p};
    bd_hash_forker *was = bd_hash_fork_with(&pf.f);
    bd_hash_half_run(h);
    bd_hash_fork_with(was);
}

/* Take the newest job and do it. Called and left with the lock held. */
static void pool_do_one(bd_hash_pool *p)
{
    job *j = p->top;
    pile_take(p, j);
    bd_mutex_unlock(p->m);
    half_run(p, j->grain, j->half);
    bd_mutex_lock(p->m);
    j->state = JOB_DONE; /* from here on j may be gone as soon as the lock is */
    if (p->waiting) bd_cond_broadcast(p->done);
}

static void pool_fork(bd_hash_forker *f, const bd_hash_half *left, const bd_hash_half *right)
{
    bd_hash_pool *p = ((pool_forker *)f)->p;
    job j = {right, f->grain, NULL, NULL, JOB_WAITS};
    bd_mutex_lock(p->m);
    j.below = p->top;
    if (p->top) p->top->above = &j;
    p->top = &j;
    if (p->idle) bd_cond_signal(p->work);
    else if (p->waiting) bd_cond_broadcast(p->done);
    bd_mutex_unlock(p->m);

    bd_hash_half_run(left); /* forks again with the same forker */

    bd_mutex_lock(p->m);
    if (j.state == JOB_WAITS) {
        pile_take(p, &j);
        bd_mutex_unlock(p->m);
        bd_hash_half_run(right);
        return;
    }
    while (j.state != JOB_DONE) {
        if (p->top) {
            pool_do_one(p);
        } else {
            p->waiting++;
            bd_cond_wait(p->done, p->m);
            p->waiting--;
        }
    }
    bd_mutex_unlock(p->m);
}

static void pool_thread(void *arg)
{
    bd_hash_pool *p = arg;
    bd_mutex_lock(p->m);
    while (!p->stop) {
        if (p->top) {
            pool_do_one(p);
        } else {
            p->idle++;
            bd_cond_wait(p->work, p->m);
            p->idle--;
        }
    }
    bd_mutex_unlock(p->m);
}

bd_hash_pool *bd_hash_pool_new(int threads)
{
    if (threads <= 0) {
        threads = bd_cpu_count();
        if (threads > 8) threads = 8;
    }
    if (threads > POOL_MAX) threads = POOL_MAX;
    if (threads < 2) return NULL;
    bd_hash_pool *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->m = bd_mutex_new();
    p->work = bd_cond_new();
    p->done = bd_cond_new();
    while (p->m && p->work && p->done && p->threads < threads - 1 &&
           (p->t[p->threads] = bd_thread_start(pool_thread, p)) != NULL)
        p->threads++;
    if (p->threads) return p;
    bd_hash_pool_free(p);
    return NULL;
}

void bd_hash_pool_free(bd_hash_pool *p)
{
    if (!p) return;
    if (p->threads) {
        bd_mutex_lock(p->m);
        p->stop = 1;
        bd_cond_broadcast(p->work);
        bd_mutex_unlock(p->m);
        for (int i = 0; i < p->threads; i++) bd_thread_join(p->t[i]);
    }
    if (p->work) bd_cond_free(p->work);
    if (p->done) bd_cond_free(p->done);
    if (p->m) bd_mutex_free(p->m);
    free(p);
}

int bd_hash_pool_threads(const bd_hash_pool *p)
{
    return p ? p->threads + 1 : 1;
}

void bd_hash_pool_update(bd_hash_pool *p, blake3_hasher *h, const void *data, size_t n)
{
    if (!p || n < BD_HASH_ALONE_MAX) {
        blake3_hasher_update(h, data, n);
        return;
    }
    /* Pieces small enough that a thread kept from its work by the system
     * holds up little, large enough that handing them over costs nothing
     * next to them. */
    size_t grain = n / ((size_t)(p->threads + 1) * 8);
    if (grain < GRAIN_MIN) grain = GRAIN_MIN;
    pool_forker pf = {{pool_fork, grain}, p};
    bd_hash_forker *was = bd_hash_fork_with(&pf.f);
    blake3_hasher_update_tbb(h, data, n);
    bd_hash_fork_with(was);
}

void bd_hashfast(bd_hash_pool *p, const void *data, size_t n, uint8_t out[BLAKE3_OUT_LEN])
{
    blake3_hasher h;
    blake3_hasher_init(&h);
    bd_hash_pool_update(p, &h, data, n);
    blake3_hasher_finalize(&h, out, BLAKE3_OUT_LEN);
}

/* ---- Many small inputs ------------------------------------------------------
 *
 * A file of n bytes is chunks of 1 KiB, numbered from 0, the last one maybe
 * short; each gives a chaining value (CV). Neighbours are joined two and two,
 * an odd one at the end going up as it is, until one is left, whose join has
 * the ROOT flag. blake3_hash_many hashes several inputs of the same number of
 * whole blocks at once, with one chunk number for all or numbers that count
 * up: so chunk 0 of every file goes together, then chunk 1 of every file, and
 * so on, and the joins of one level of all files. A short last chunk has a
 * length of its own and is done alone. */

enum {
    SMALL_CHUNKS = MAX_SIMD_DEGREE, /* the most a file here has */
    SMALL_FILES = 32,               /* done together; 16 KiB of CVs on the stack */
};

typedef struct {
    const uint8_t *in[MAX_SIMD_DEGREE];
    uint8_t *to[MAX_SIMD_DEGREE];
    size_t n, blocks;
    uint8_t flags, start, end;
    uint64_t counter;
} lanes;

static void lanes_go(lanes *l)
{
    if (!l->n) return;
    uint8_t cv[MAX_SIMD_DEGREE * BLAKE3_OUT_LEN];
    blake3_hash_many(l->in, l->n, l->blocks, IV, l->counter, false, l->flags, l->start, l->end, cv);
    for (size_t i = 0; i < l->n; i++) memcpy(l->to[i], cv + i * BLAKE3_OUT_LEN, BLAKE3_OUT_LEN);
    l->n = 0;
}

static void lanes_add(lanes *l, size_t width, const uint8_t *in, uint8_t *to)
{
    l->in[l->n] = in;
    l->to[l->n] = to;
    if (++l->n == width) lanes_go(l);
}

/* The last chunk of a file, shorter than a chunk (0 bytes only for an empty
 * file), its number counter; end: ROOT when it is all of the file. */
static void short_chunk(const uint8_t *p, size_t n, uint64_t counter, uint8_t end, uint8_t out[BLAKE3_OUT_LEN])
{
    uint32_t cv[8];
    memcpy(cv, IV, sizeof(cv));
    uint8_t flags = CHUNK_START;
    while (n > BLAKE3_BLOCK_LEN) {
        blake3_compress_in_place(cv, p, BLAKE3_BLOCK_LEN, counter, flags);
        flags = 0;
        p += BLAKE3_BLOCK_LEN;
        n -= BLAKE3_BLOCK_LEN;
    }
    uint8_t last[BLAKE3_BLOCK_LEN] = {0};
    if (n) memcpy(last, p, n);
    blake3_compress_in_place(cv, last, (uint8_t)n, counter, flags | CHUNK_END | end);
    store_cv_words(out, cv);
}

/* Up to SMALL_FILES files of at most SMALL_CHUNKS chunks. */
static void small_files(const uint8_t *const *data, const size_t *n, uint8_t *const *out, size_t files, size_t width)
{
    uint8_t cv[SMALL_FILES][SMALL_CHUNKS * BLAKE3_OUT_LEN];
    size_t have[SMALL_FILES], most = 0;
    lanes l = {.blocks = BLAKE3_CHUNK_LEN / BLAKE3_BLOCK_LEN, .start = CHUNK_START, .end = CHUNK_END | ROOT};
    /* Files of exactly one chunk: that chunk is the root. */
    for (size_t f = 0; f < files; f++) {
        have[f] = n[f] <= BLAKE3_CHUNK_LEN ? 1 : (n[f] + BLAKE3_CHUNK_LEN - 1) / BLAKE3_CHUNK_LEN;
        if (have[f] > most) most = have[f];
        if (n[f] == BLAKE3_CHUNK_LEN) lanes_add(&l, width, data[f], out[f]);
        else if (n[f] < BLAKE3_CHUNK_LEN) short_chunk(data[f], n[f], 0, ROOT, out[f]);
    }
    lanes_go(&l);
    if (most < 2) return;
    l.end = CHUNK_END;
    for (size_t c = 0; c < most; c++) {
        l.counter = c;
        for (size_t f = 0; f < files; f++) {
            if (have[f] < 2 || c >= have[f]) continue;
            size_t at = c * BLAKE3_CHUNK_LEN, left = n[f] - at;
            uint8_t *to = cv[f] + c * BLAKE3_OUT_LEN;
            if (left >= BLAKE3_CHUNK_LEN) lanes_add(&l, width, data[f] + at, to);
            else short_chunk(data[f] + at, left, c, 0, to);
        }
        lanes_go(&l);
    }
    /* The joins, level by level. A join's result takes the place of the
     * first of its two, or one before it, so a batch written back lies over
     * nothing that is still to be read. */
    lanes join = {.blocks = 1, .flags = PARENT}, root = {.blocks = 1, .flags = PARENT | ROOT};
    while (most > 1) {
        most = 0;
        size_t was[SMALL_FILES];
        for (size_t f = 0; f < files; f++) {
            was[f] = have[f];
            if (have[f] < 2) continue;
            if (have[f] == 2) {
                lanes_add(&root, width, cv[f], out[f]);
                have[f] = 1;
                continue;
            }
            for (size_t i = 0; i < have[f] / 2; i++)
                lanes_add(&join, width, cv[f] + i * 2 * BLAKE3_OUT_LEN, cv[f] + i * BLAKE3_OUT_LEN);
            have[f] = (have[f] + 1) / 2;
            if (have[f] > most) most = have[f];
        }
        lanes_go(&join);
        /* The odd one at a file's end goes up as it is. */
        for (size_t f = 0; f < files; f++)
            if (was[f] > 2 && (was[f] & 1))
                memcpy(cv[f] + (have[f] - 1) * BLAKE3_OUT_LEN, cv[f] + (was[f] - 1) * BLAKE3_OUT_LEN, BLAKE3_OUT_LEN);
    }
    lanes_go(&root);
}

void bd_hashfast_many(const void *const *data, const size_t *n, size_t count, uint8_t (*out)[BLAKE3_OUT_LEN])
{
    /* A file with as many chunks as there are lanes fills them alone. */
    size_t width = blake3_simd_degree();
    if (width > MAX_SIMD_DEGREE) width = MAX_SIMD_DEGREE;
    size_t small = width > 1 ? width * BLAKE3_CHUNK_LEN : 0;
    const uint8_t *d[SMALL_FILES];
    size_t len[SMALL_FILES], k = 0;
    uint8_t *to[SMALL_FILES];
    for (size_t i = 0; i < count; i++) {
        if (n[i] >= small) {
            bd_hashfast(NULL, data[i], n[i], out[i]);
            continue;
        }
        d[k] = data[i];
        len[k] = n[i];
        to[k] = out[i];
        if (++k == SMALL_FILES) {
            small_files(d, len, to, k, width);
            k = 0;
        }
    }
    if (k == 1) bd_hashfast(NULL, d[0], len[0], to[0]);
    else if (k) small_files(d, len, to, k, width);
}
