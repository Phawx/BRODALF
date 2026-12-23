/* BLAKE3, the same hash as blake3_hasher gives, faster:
 *
 * - big inputs on several threads. BLAKE3 is a tree: its subtrees are hashed
 *   side by side and joined, by the hook BLAKE3 has for that (hashjoin.h).
 * - many small inputs at once (bd_hashfast_many): the wide SIMD paths hash 8
 *   or 16 chunks of 1 KiB at a time, more than a small file has; taken from
 *   several files they are full.
 *
 * Threads belong to a pool, which any number of threads may use at a time:
 * what one hands out is done by whoever is idle, and a thread that waits for
 * its own halves does others' meanwhile. An input too small to gain from
 * threads never touches the pool. */
#ifndef BD_HASHFAST_H
#define BD_HASHFAST_H

#include "blake3.h"

#include <stddef.h>
#include <stdint.h>

typedef struct bd_hash_pool bd_hash_pool;

/* A pool whose callers hash on up to threads threads, the caller's own
 * included; 0: as many as pay here (one per processor, at most 8: memory
 * gives no more). NULL when that is one, or when no thread could be
 * started: NULL is a pool that does everything on the caller's thread. */
bd_hash_pool *bd_hash_pool_new(int threads);
/* No call that uses it may be running. */
void bd_hash_pool_free(bd_hash_pool *p);
/* The threads a caller hashes on, itself included; 1 for NULL. */
int bd_hash_pool_threads(const bd_hash_pool *p);

/* Blocks smaller than this are hashed on the caller's thread: waking a
 * sleeping one takes 10 to 50 microseconds, in which a processor hashes 50 to
 * 400 KiB. Feed a stream in blocks of BD_HASH_BLOCK: 1 MiB gains little, 4
 * MiB about 2 times on 4 threads, 8 to 16 MiB about 3 times. Addresses and
 * lengths may be of any kind; lengths of a power of two are best. */
#define BD_HASH_ALONE_MAX ((size_t)1024 * 1024)
#define BD_HASH_BLOCK ((size_t)8 * 1024 * 1024)

/* blake3_hasher_update on the pool's threads. h is an ordinary
 * blake3_hasher: blake3_hasher_init before (or _init_keyed),
 * blake3_hasher_finalize after, and plain blake3_hasher_update may be mixed
 * in. Returns when data has been read and may be changed. */
void bd_hash_pool_update(bd_hash_pool *p, blake3_hasher *h, const void *data, size_t n);

/* The hash of one buffer. */
void bd_hashfast(bd_hash_pool *p, const void *data, size_t n, uint8_t out[BLAKE3_OUT_LEN]);

/* The hashes of count buffers, each of any size (also 0), on the caller's
 * thread. Worth it for files under 16 KiB given 8 or more at a time;
 * never slower than one by one. */
void bd_hashfast_many(const void *const *data, const size_t *n, size_t count, uint8_t (*out)[BLAKE3_OUT_LEN]);

#endif
