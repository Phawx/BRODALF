/* The hook through which BLAKE3 hands out the two halves of a subtree
 * (blake3_hasher_update_tbb calls it at every fork; the name is BLAKE3's,
 * Intel's TBB is not used). Built into the BLAKE3 library, which knows
 * nothing of threads: hashfast.c says for the calling thread who does the
 * halves. */
#ifndef BD_HASHJOIN_H
#define BD_HASHJOIN_H

#include <stddef.h>
#include <stdint.h>

/* One half: a whole subtree (or the last, short one) to be hashed. */
typedef struct {
    const uint32_t *key;
    uint8_t flags;
    const uint8_t *input;
    size_t input_len;
    uint64_t chunk_counter;
    uint8_t *cvs; /* gets the chaining values */
    size_t *n;    /* and how many they are */
} bd_hash_half;

typedef struct bd_hash_forker bd_hash_forker;
struct bd_hash_forker {
    /* Do both halves, returning when both are done. */
    void (*fork)(bd_hash_forker *f, const bd_hash_half *left, const bd_hash_half *right);
    /* A right half shorter than this is not worth handing out. */
    size_t grain;
};

/* Who does the halves of what this thread hashes from now on (NULL: this
 * thread). Returns who did before. */
bd_hash_forker *bd_hash_fork_with(bd_hash_forker *f);
/* Hash one half on this thread, handing out its own halves where a forker
 * is set. */
void bd_hash_half_run(const bd_hash_half *h);

#endif
