/* XChaCha20-Poly1305, as Monocypher's crypto_aead_lock and
 * crypto_aead_unlock give it (the same bytes), made fast on x86-64: the
 * open database seals and opens every page and log frame with it.
 *
 * The cipher is the only thing done differently: eight ChaCha20 blocks at a
 * time with AVX2 (sixteen with AVX-512), and Poly1305 with 64-bit words.
 * Where the processor or the compiler has neither, Monocypher does it.
 * tests/test_pagefile.c compares both with the published vectors and with
 * each other. */
#ifndef BD_FASTSEAL_H
#define BD_FASTSEAL_H

#include <stddef.h>
#include <stdint.h>

/* cipher may be plain itself. */
void bd_xseal(uint8_t *cipher, uint8_t mac[16], const uint8_t key[32], const uint8_t nonce[24], const uint8_t *ad,
              size_t ad_len, const uint8_t *plain, size_t len);
/* 0, or -1 when the seal does not fit (plain is then not written). */
int bd_xopen(uint8_t *plain, const uint8_t mac[16], const uint8_t key[32], const uint8_t nonce[24], const uint8_t *ad,
             size_t ad_len, const uint8_t *cipher, size_t len);

/* Tests: 0 Monocypher only, 1 up to AVX2, 2 up to AVX-512 (the default:
 * whatever the processor has). Returns what is used from now on. */
int bd_xseal_level(int most);
/* Tests: Poly1305 alone, as bd_xseal does it, of whole blocks of 16 bytes. */
void bd_test_poly1305(uint8_t mac[16], const uint8_t key[32], const uint8_t *m, size_t blocks);

#endif
