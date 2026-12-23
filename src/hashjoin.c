#include "hashjoin.h"

#include "blake3_impl.h"

#ifdef _MSC_VER
static __declspec(thread) bd_hash_forker *forker;
#else
static __thread bd_hash_forker *forker;
#endif

bd_hash_forker *bd_hash_fork_with(bd_hash_forker *f)
{
    bd_hash_forker *was = forker;
    forker = f;
    return was;
}

void bd_hash_half_run(const bd_hash_half *h)
{
    *h->n = blake3_compress_subtree_wide(h->input, h->input_len, h->key, h->chunk_counter, h->flags, h->cvs, forker != NULL);
}

#if defined(BLAKE3_USE_TBB)
void blake3_compress_subtree_wide_join_tbb(const uint32_t key[8], uint8_t flags, bool use_tbb,
                                           const uint8_t *l_input, size_t l_input_len, uint64_t l_chunk_counter,
                                           uint8_t *l_cvs, size_t *l_n,
                                           const uint8_t *r_input, size_t r_input_len, uint64_t r_chunk_counter,
                                           uint8_t *r_cvs, size_t *r_n) NOEXCEPT
{
    bd_hash_forker *f = use_tbb ? forker : NULL;
    if (!f || r_input_len < f->grain) {
        *l_n = blake3_compress_subtree_wide(l_input, l_input_len, key, l_chunk_counter, flags, l_cvs, false);
        *r_n = blake3_compress_subtree_wide(r_input, r_input_len, key, r_chunk_counter, flags, r_cvs, false);
        return;
    }
    bd_hash_half left = {key, flags, l_input, l_input_len, l_chunk_counter, l_cvs, l_n};
    bd_hash_half right = {key, flags, r_input, r_input_len, r_chunk_counter, r_cvs, r_n};
    f->fork(f, &left, &right);
}
#endif
