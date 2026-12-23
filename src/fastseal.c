/* See fastseal.h. */
#include "fastseal.h"

#include "monocypher.h"

#include <string.h>

#if !defined(BD_NO_FASTSEAL) && (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(_MSC_VER))
#define BD_FAST 1
#include <immintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#define TARGET(x)
#else
#define TARGET(x) __attribute__((target(x)))
#endif
#endif

#ifndef BD_FAST

int bd_xseal_level(int most)
{
    (void)most;
    return 0;
}
void bd_test_poly1305(uint8_t mac[16], const uint8_t key[32], const uint8_t *m, size_t blocks)
{
    crypto_poly1305(mac, m, blocks * 16, key);
}
void bd_xseal(uint8_t *cipher, uint8_t mac[16], const uint8_t key[32], const uint8_t nonce[24], const uint8_t *ad,
              size_t ad_len, const uint8_t *plain, size_t len)
{
    crypto_aead_lock(cipher, mac, key, nonce, ad, ad_len, plain, len);
}
int bd_xopen(uint8_t *plain, const uint8_t mac[16], const uint8_t key[32], const uint8_t nonce[24], const uint8_t *ad,
             size_t ad_len, const uint8_t *cipher, size_t len)
{
    return crypto_aead_unlock(plain, mac, key, nonce, ad, ad_len, cipher, len) == 0 ? 0 : -1;
}

#else

/* ---- What the processor has ---------------------------------------------- */

static int cpu_level(void)
{
#ifdef _MSC_VER
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return 0;
    __cpuid(r, 1);
    if (!(r[2] & (1 << 27))) return 0; /* the system saves the wide registers */
    unsigned long long x = _xgetbv(0);
    if ((x & 6) != 6) return 0;
    __cpuidex(r, 7, 0);
    if (!(r[1] & (1 << 5))) return 0;
    return (r[1] & (1 << 16)) && (x & 0xe6) == 0xe6 ? 2 : 1;
#else
    __builtin_cpu_init();
    if (!__builtin_cpu_supports("avx2")) return 0;
    return __builtin_cpu_supports("avx512f") ? 2 : 1;
#endif
}

static volatile int g_level = -1;

static int level(void)
{
    int l = g_level;
    if (l < 0) g_level = l = cpu_level(); /* the same whoever asks first */
    return l;
}

int bd_xseal_level(int most)
{
    int l = cpu_level();
    g_level = l < most ? l : most;
    return g_level;
}

/* ---- ChaCha20 ------------------------------------------------------------- */

static uint32_t le32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4); /* x86-64 is little endian */
    return v;
}
static uint64_t le64(const uint8_t *p)
{
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
}

#define QR(add, xor, r16, r12, r8, r7, a, b, c, d)                                                                     \
    a = add(a, b); d = r16(xor(d, a));                                                                                \
    c = add(c, d); b = r12(xor(b, c));                                                                                \
    a = add(a, b); d = r8(xor(d, a));                                                                                 \
    c = add(c, d); b = r7(xor(b, c))
#define ROUNDS(add, xor, r16, r12, r8, r7, x)                                                                          \
    for (int i_ = 0; i_ < 10; i_++) {                                                                                 \
        QR(add, xor, r16, r12, r8, r7, x[0], x[4], x[8], x[12]);                                                      \
        QR(add, xor, r16, r12, r8, r7, x[1], x[5], x[9], x[13]);                                                      \
        QR(add, xor, r16, r12, r8, r7, x[2], x[6], x[10], x[14]);                                                     \
        QR(add, xor, r16, r12, r8, r7, x[3], x[7], x[11], x[15]);                                                     \
        QR(add, xor, r16, r12, r8, r7, x[0], x[5], x[10], x[15]);                                                     \
        QR(add, xor, r16, r12, r8, r7, x[1], x[6], x[11], x[12]);                                                     \
        QR(add, xor, r16, r12, r8, r7, x[2], x[7], x[8], x[13]);                                                      \
        QR(add, xor, r16, r12, r8, r7, x[3], x[4], x[9], x[14]);                                                      \
    }

/* The state before the rounds: constant, key, counter, nonce. */
static void chacha_state(uint32_t s[16], const uint8_t key[32], uint32_t ctr, const uint8_t nonce[8])
{
    s[0] = 0x61707865u; s[1] = 0x3320646eu; s[2] = 0x79622d32u; s[3] = 0x6b206574u;
    for (int i = 0; i < 8; i++) s[4 + i] = le32(key + 4 * i);
    s[12] = ctr;
    s[13] = 0; /* a page is far below 2^32 blocks */
    s[14] = le32(nonce);
    s[15] = le32(nonce + 4);
}

#define V_R16(v) _mm256_shuffle_epi8(v, r16)
#define V_R8(v) _mm256_shuffle_epi8(v, r8)
#define V_R12(v) _mm256_or_si256(_mm256_slli_epi32(v, 12), _mm256_srli_epi32(v, 20))
#define V_R7(v) _mm256_or_si256(_mm256_slli_epi32(v, 7), _mm256_srli_epi32(v, 25))

/* n blocks of 8 (512 bytes each) of key stream onto in. */
TARGET("avx2") static void chacha_avx2(uint8_t *out, const uint8_t *in, size_t n8, uint32_t s[16])
{
    const __m256i r16 = _mm256_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13, 2, 3, 0, 1, 6, 7, 4, 5, 10,
                                         11, 8, 9, 14, 15, 12, 13);
    const __m256i r8 = _mm256_setr_epi8(3, 0, 1, 2, 7, 4, 5, 6, 11, 8, 9, 10, 15, 12, 13, 14, 3, 0, 1, 2, 7, 4, 5, 6, 11, 8,
                                        9, 10, 15, 12, 13, 14);
    __m256i first[16];
    for (int i = 0; i < 16; i++) first[i] = _mm256_set1_epi32((int)s[i]);
    first[12] = _mm256_add_epi32(first[12], _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7));
    const __m256i eight = _mm256_set1_epi32(8);
    for (; n8; n8--, in += 512, out += 512) {
        __m256i x[16];
        for (int i = 0; i < 16; i++) x[i] = first[i];
        ROUNDS(_mm256_add_epi32, _mm256_xor_si256, V_R16, V_R12, V_R8, V_R7, x)
        for (int i = 0; i < 16; i++) x[i] = _mm256_add_epi32(x[i], first[i]);
        first[12] = _mm256_add_epi32(first[12], eight);
        /* Words of eight blocks beside one another, turned into blocks. */
        for (int h = 0; h < 2; h++) {
            const __m256i *w = x + 8 * h;
            __m256i t[8], u[8];
            for (int i = 0; i < 4; i++) {
                t[2 * i] = _mm256_unpacklo_epi32(w[2 * i], w[2 * i + 1]);
                t[2 * i + 1] = _mm256_unpackhi_epi32(w[2 * i], w[2 * i + 1]);
            }
            for (int i = 0; i < 2; i++) {
                u[4 * i] = _mm256_unpacklo_epi64(t[4 * i], t[4 * i + 2]);
                u[4 * i + 1] = _mm256_unpackhi_epi64(t[4 * i], t[4 * i + 2]);
                u[4 * i + 2] = _mm256_unpacklo_epi64(t[4 * i + 1], t[4 * i + 3]);
                u[4 * i + 3] = _mm256_unpackhi_epi64(t[4 * i + 1], t[4 * i + 3]);
            }
            for (int i = 0; i < 4; i++) {
                __m256i lo = _mm256_permute2x128_si256(u[i], u[4 + i], 0x20);
                __m256i hi = _mm256_permute2x128_si256(u[i], u[4 + i], 0x31);
                size_t a = (size_t)(64 * i + 32 * h), b = a + 256;
                _mm256_storeu_si256((__m256i *)(void *)(out + a),
                                    _mm256_xor_si256(lo, _mm256_loadu_si256((const __m256i *)(const void *)(in + a))));
                _mm256_storeu_si256((__m256i *)(void *)(out + b),
                                    _mm256_xor_si256(hi, _mm256_loadu_si256((const __m256i *)(const void *)(in + b))));
            }
        }
        s[12] += 8;
    }
    _mm256_zeroupper();
}

#define W_R16(v) _mm512_rol_epi32(v, 16)
#define W_R12(v) _mm512_rol_epi32(v, 12)
#define W_R8(v) _mm512_rol_epi32(v, 8)
#define W_R7(v) _mm512_rol_epi32(v, 7)

/* The same, 16 blocks (1,024 bytes) at a time. */
TARGET("avx512f") static void chacha_avx512(uint8_t *out, const uint8_t *in, size_t n16, uint32_t s[16])
{
    __m512i first[16];
    for (int i = 0; i < 16; i++) first[i] = _mm512_set1_epi32((int)s[i]);
    first[12] = _mm512_add_epi32(first[12], _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15));
    const __m512i sixteen = _mm512_set1_epi32(16);
    for (; n16; n16--, in += 1024, out += 1024) {
        __m512i x[16];
        for (int i = 0; i < 16; i++) x[i] = first[i];
        ROUNDS(_mm512_add_epi32, _mm512_xor_si512, W_R16, W_R12, W_R8, W_R7, x)
        for (int i = 0; i < 16; i++) x[i] = _mm512_add_epi32(x[i], first[i]);
        first[12] = _mm512_add_epi32(first[12], sixteen);
        /* Four words of every block together (u), each group of four
         * blocks a lane; then the four groups of a block side by side. */
        __m512i u[4][4];
        for (int g = 0; g < 4; g++) {
            const __m512i *w = x + 4 * g;
            __m512i a = _mm512_unpacklo_epi32(w[0], w[1]), b = _mm512_unpackhi_epi32(w[0], w[1]);
            __m512i c = _mm512_unpacklo_epi32(w[2], w[3]), d = _mm512_unpackhi_epi32(w[2], w[3]);
            u[0][g] = _mm512_unpacklo_epi64(a, c);
            u[1][g] = _mm512_unpackhi_epi64(a, c);
            u[2][g] = _mm512_unpacklo_epi64(b, d);
            u[3][g] = _mm512_unpackhi_epi64(b, d);
        }
        for (int i = 0; i < 4; i++) { /* blocks i, i+4, i+8, i+12 */
            __m512i a = _mm512_shuffle_i32x4(u[i][0], u[i][1], 0x88), b = _mm512_shuffle_i32x4(u[i][0], u[i][1], 0xdd);
            __m512i c = _mm512_shuffle_i32x4(u[i][2], u[i][3], 0x88), d = _mm512_shuffle_i32x4(u[i][2], u[i][3], 0xdd);
            __m512i r[4];
            r[0] = _mm512_shuffle_i32x4(a, c, 0x88);
            r[1] = _mm512_shuffle_i32x4(b, d, 0x88);
            r[2] = _mm512_shuffle_i32x4(a, c, 0xdd);
            r[3] = _mm512_shuffle_i32x4(b, d, 0xdd);
            for (int j = 0; j < 4; j++) {
                size_t at = (size_t)(64 * (i + 4 * j));
                _mm512_storeu_si512(out + at, _mm512_xor_si512(r[j], _mm512_loadu_si512(in + at)));
            }
        }
        s[12] += 16;
    }
    _mm256_zeroupper();
}

/* The key stream from block ctr on, onto in. */
static void chacha(uint8_t *out, const uint8_t *in, size_t len, const uint8_t key[32], uint32_t ctr, const uint8_t nonce[8],
                   int lv)
{
    uint32_t s[16];
    chacha_state(s, key, ctr, nonce);
    if (lv == 2 && len >= 1024) {
        size_t n = len / 1024;
        chacha_avx512(out, in, n, s);
        in += n * 1024;
        out += n * 1024;
        len -= n * 1024;
    }
    if (len >= 512) {
        size_t n = len / 512;
        chacha_avx2(out, in, n, s);
        in += n * 512;
        out += n * 512;
        len -= n * 512;
    }
    if (len) {
        uint8_t tail[512];
        memset(tail, 0, sizeof(tail));
        memcpy(tail, in, len);
        chacha_avx2(tail, tail, 1, s);
        memcpy(out, tail, len);
        crypto_wipe(tail, sizeof(tail));
    }
    crypto_wipe(s, sizeof(s));
}

/* ---- Poly1305 with 64-bit words ------------------------------------------- */

typedef struct {
    uint64_t h0, h1, h2, r0, r1, s1, pad0, pad1;
} poly;

#ifdef _MSC_VER
static uint64_t mul64(uint64_t a, uint64_t b, uint64_t *hi) { return _umul128(a, b, hi); }
static unsigned char add64(unsigned char c, uint64_t a, uint64_t b, uint64_t *r) { return _addcarry_u64(c, a, b, r); }
#else
__extension__ typedef unsigned __int128 u128;
static inline uint64_t mul64(uint64_t a, uint64_t b, uint64_t *hi)
{
    u128 v = (u128)a * b;
    *hi = (uint64_t)(v >> 64);
    return (uint64_t)v;
}
static inline unsigned char add64(unsigned char c, uint64_t a, uint64_t b, uint64_t *r)
{
    u128 v = (u128)a + b + c;
    *r = (uint64_t)v;
    return (unsigned char)(v >> 64);
}
#endif

static void poly_init(poly *p, const uint8_t key[32])
{
    p->h0 = p->h1 = p->h2 = 0;
    p->r0 = le64(key) & 0x0ffffffc0fffffffull;
    p->r1 = le64(key + 8) & 0x0ffffffc0ffffffcull;
    p->s1 = p->r1 + (p->r1 >> 2); /* r1 * 5/4: its low two bits are 0 */
    p->pad0 = le64(key + 16);
    p->pad1 = le64(key + 24);
}

/* Whole blocks of 16, each with the bit after it. */
static void poly_blocks(poly *p, const uint8_t *m, size_t n)
{
    uint64_t h0 = p->h0, h1 = p->h1, h2 = p->h2;
    const uint64_t r0 = p->r0, r1 = p->r1, s1 = p->s1;
    for (; n; n--, m += 16) {
        unsigned char c = add64(0, h0, le64(m), &h0);
        c = add64(c, h1, le64(m + 8), &h1);
        h2 += 1u + c;
        uint64_t hi, lo, d0, d1, d2, e;
        d0 = mul64(h0, r0, &d1);         /* d2:d1:d0 = h * r mod 2^130 - 5, partly reduced */
        lo = mul64(h1, s1, &hi);
        c = add64(0, d0, lo, &d0);
        add64(c, d1, hi, &d1);
        lo = mul64(h0, r1, &d2);
        c = add64(0, d1, lo, &d1);
        add64(c, d2, 0, &d2);
        lo = mul64(h1, r0, &hi);
        c = add64(0, d1, lo, &d1);
        add64(c, d2, hi, &d2);
        e = h2 * s1;                     /* h2 is at most 6: no overflow */
        c = add64(0, d1, e, &d1);
        add64(c, d2, h2 * r0, &d2);
        e = (d2 & ~(uint64_t)3) + (d2 >> 2);
        h2 = d2 & 3;
        c = add64(0, d0, e, &h0);
        c = add64(c, d1, 0, &h1);
        h2 += c;
    }
    p->h0 = h0;
    p->h1 = h1;
    p->h2 = h2;
}

/* n bytes, then zeros up to a whole block. */
static void poly_padded(poly *p, const uint8_t *m, size_t n)
{
    poly_blocks(p, m, n / 16);
    if (n % 16) {
        uint8_t last[16] = {0};
        memcpy(last, m + n / 16 * 16, n % 16);
        poly_blocks(p, last, 1);
    }
}

static void poly_end(poly *p, uint8_t mac[16])
{
    uint64_t g0, g1, g2;
    unsigned char c = add64(0, p->h0, 5, &g0);
    c = add64(c, p->h1, 0, &g1);
    g2 = p->h2 + c;
    uint64_t past = (uint64_t)0 - (g2 >> 2); /* all ones when h >= 2^130 - 5 */
    uint64_t h0 = (p->h0 & ~past) | (g0 & past), h1 = (p->h1 & ~past) | (g1 & past);
    c = add64(0, h0, p->pad0, &h0);
    add64(c, h1, p->pad1, &h1);
    memcpy(mac, &h0, 8);
    memcpy(mac + 8, &h1, 8);
}

static void mac_of(uint8_t mac[16], const uint8_t poly_key[32], const uint8_t *ad, size_t ad_len, const uint8_t *cipher,
                   size_t len)
{
    poly p;
    poly_init(&p, poly_key);
    poly_padded(&p, ad, ad_len);
    poly_padded(&p, cipher, len);
    uint64_t sizes[2] = {ad_len, len};
    poly_blocks(&p, (const uint8_t *)sizes, 1);
    poly_end(&p, mac);
    crypto_wipe(&p, sizeof(p));
}

void bd_test_poly1305(uint8_t mac[16], const uint8_t key[32], const uint8_t *m, size_t blocks)
{
    poly p;
    poly_init(&p, key);
    poly_blocks(&p, m, blocks);
    poly_end(&p, mac);
}

/* ---- Both together -------------------------------------------------------- */

void bd_xseal(uint8_t *cipher, uint8_t mac[16], const uint8_t key[32], const uint8_t nonce[24], const uint8_t *ad,
              size_t ad_len, const uint8_t *plain, size_t len)
{
    int lv = level();
    if (!lv) {
        crypto_aead_lock(cipher, mac, key, nonce, ad, ad_len, plain, len);
        return;
    }
    uint8_t sub[32], first[64] = {0};
    crypto_chacha20_h(sub, key, nonce);
    chacha(first, first, 64, sub, 0, nonce + 16, 1);
    chacha(cipher, plain, len, sub, 1, nonce + 16, lv);
    mac_of(mac, first, ad, ad_len, cipher, len);
    crypto_wipe(sub, sizeof(sub));
    crypto_wipe(first, sizeof(first));
}

int bd_xopen(uint8_t *plain, const uint8_t mac[16], const uint8_t key[32], const uint8_t nonce[24], const uint8_t *ad,
             size_t ad_len, const uint8_t *cipher, size_t len)
{
    int lv = level();
    if (!lv) return crypto_aead_unlock(plain, mac, key, nonce, ad, ad_len, cipher, len) == 0 ? 0 : -1;
    uint8_t sub[32], first[64] = {0}, real[16];
    crypto_chacha20_h(sub, key, nonce);
    chacha(first, first, 64, sub, 0, nonce + 16, 1);
    mac_of(real, first, ad, ad_len, cipher, len);
    int bad = crypto_verify16(mac, real);
    if (!bad) chacha(plain, cipher, len, sub, 1, nonce + 16, lv);
    crypto_wipe(sub, sizeof(sub));
    crypto_wipe(first, sizeof(first));
    crypto_wipe(real, sizeof(real));
    return bad ? -1 : 0;
}

#endif
