/* src/hashfast.c: the hash is BLAKE3's whatever the threads, the pieces it is
 * fed in and the files hashed beside it (all official test vectors of BLAKE3
 * 1.8.9, "hash", first 32 bytes; then against blake3_hasher), with many
 * callers on one pool. */
#include "hashfast.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                        \
        }                                                                      \
    } while (0)

/* The input is 0, 1, ..., 250, 0, 1, ... */
static const struct { size_t len; const char *hash; } vectors[] = {
    {0, "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262"},
    {1, "2d3adedff11b61f14c886e35afa036736dcd87a74d27b5c1510225d0f592e213"},
    {2, "7b7015bb92cf0b318037702a6cdd81dee41224f734684c2c122cd6359cb1ee63"},
    {3, "e1be4d7a8ab5560aa4199eea339849ba8e293d55ca0a81006726d184519e647f"},
    {4, "f30f5ab28fe047904037f77b6da4fea1e27241c5d132638d8bedce9d40494f32"},
    {5, "b40b44dfd97e7a84a996a91af8b85188c66c126940ba7aad2e7ae6b385402aa2"},
    {6, "06c4e8ffb6872fad96f9aaca5eee1553eb62aed0ad7198cef42e87f6a616c844"},
    {7, "3f8770f387faad08faa9d8414e9f449ac68e6ff0417f673f602a646a891419fe"},
    {8, "2351207d04fc16ade43ccab08600939c7c1fa70a5c0aaca76063d04c3228eaeb"},
    {63, "e9bc37a594daad83be9470df7f7b3798297c3d834ce80ba85d6e207627b7db7b"},
    {64, "4eed7141ea4a5cd4b788606bd23f46e212af9cacebacdc7d1f4c6dc7f2511b98"},
    {65, "de1e5fa0be70df6d2be8fffd0e99ceaa8eb6e8c93a63f2d8d1c30ecb6b263dee"},
    {127, "d81293fda863f008c09e92fc382a81f5a0b4a1251cba1634016a0f86a6bd640d"},
    {128, "f17e570564b26578c33bb7f44643f539624b05df1a76c81f30acd548c44b45ef"},
    {129, "683aaae9f3c5ba37eaaf072aed0f9e30bac0865137bae68b1fde4ca2aebdcb12"},
    {1023, "10108970eeda3eb932baac1428c7a2163b0e924c9a9e25b35bba72b28f70bd11"},
    {1024, "42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7"},
    {1025, "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444"},
    {2048, "e776b6028c7cd22a4d0ba182a8bf62205d2ef576467e838ed6f2529b85fba24a"},
    {2049, "5f4d72f40d7a5f82b15ca2b2e44b1de3c2ef86c426c95c1af0b6879522563030"},
    {3072, "b98cb0ff3623be03326b373de6b9095218513e64f1ee2edd2525c7ad1e5cffd2"},
    {3073, "7124b49501012f81cc7f11ca069ec9226cecb8a2c850cfe644e327d22d3e1cd3"},
    {4096, "015094013f57a5277b59d8475c0501042c0b642e531b0a1c8f58d2163229e969"},
    {4097, "9b4052b38f1c5fc8b1f9ff7ac7b27cd242487b3d890d15c96a1c25b8aa0fb995"},
    {5120, "9cadc15fed8b5d854562b26a9536d9707cadeda9b143978f319ab34230535833"},
    {5121, "628bd2cb2004694adaab7bbd778a25df25c47b9d4155a55f8fbd79f2fe154cff"},
    {6144, "3e2e5b74e048f3add6d21faab3f83aa44d3b2278afb83b80b3c35164ebeca205"},
    {6145, "f1323a8631446cc50536a9f705ee5cb619424d46887f3c376c695b70e0f0507f"},
    {7168, "61da957ec2499a95d6b8023e2b0e604ec7f6b50e80a9678b89d2628e99ada77a"},
    {7169, "a003fc7a51754a9b3c7fae0367ab3d782dccf28855a03d435f8cfe74605e7817"},
    {8192, "aae792484c8efe4f19e2ca7d371d8c467ffb10748d8a5a1ae579948f718a2a63"},
    {8193, "bab6c09cb8ce8cf459261398d2e7aef35700bf488116ceb94a36d0f5f1b7bc3b"},
    {16384, "f875d6646de28985646f34ee13be9a576fd515f76b5b0a26bb324735041ddde4"},
    {31744, "62b6960e1a44bcc1eb1a611a8d6235b6b4b78f32e7abc4fb4c6cdcce94895c47"},
    {102400, "bc3e3d41a1146b069abffad3c0d44860cf664390afce4d9661f7902e7943e085"},
};
enum { VECTORS = sizeof(vectors) / sizeof(vectors[0]) };

static void to_hex(const uint8_t *b, char out[65])
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < 32; i++) {
        out[i * 2] = hex[b[i] >> 4];
        out[i * 2 + 1] = hex[b[i] & 15];
    }
    out[64] = '\0';
}

static void plain(const uint8_t *d, size_t n, uint8_t out[32])
{
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, d, n);
    blake3_hasher_finalize(&h, out, 32);
}

static uint32_t seed = 12345;
static uint32_t rnd(uint32_t below)
{
    seed = seed * 1664525u + 1013904223u;
    return (uint32_t)(((uint64_t)(seed >> 8) * below) >> 24);
}

static void test_vectors(bd_hash_pool *p, const uint8_t *data)
{
    const void *in[VECTORS];
    size_t len[VECTORS];
    uint8_t out[VECTORS][32], one[32];
    char hex[65];
    for (int i = 0; i < VECTORS; i++) {
        in[i] = data;
        len[i] = vectors[i].len;
        bd_hashfast(p, data, len[i], one);
        to_hex(one, hex);
        CHECK(strcmp(hex, vectors[i].hash) == 0);
    }
    bd_hashfast_many(in, len, VECTORS, out);
    for (int i = 0; i < VECTORS; i++) {
        to_hex(out[i], hex);
        CHECK(strcmp(hex, vectors[i].hash) == 0);
    }
}

/* One go and random pieces, some through the plain call. */
static void test_big(bd_hash_pool *p, const uint8_t *data, size_t cap)
{
    static const size_t sizes[] = {BD_HASH_ALONE_MAX - 1, BD_HASH_ALONE_MAX, BD_HASH_ALONE_MAX + 1, 1 << 20, (1 << 20) + 1, 3000000,
                                   BD_HASH_BLOCK, BD_HASH_BLOCK + 1023, 9437185};
    for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]) + 6; s++) {
        size_t n = s < sizeof(sizes) / sizeof(sizes[0]) ? sizes[s] : rnd((uint32_t)cap);
        if (n > cap) continue;
        uint8_t want[32], got[32];
        plain(data, n, want);
        bd_hashfast(p, data, n, got);
        CHECK(memcmp(want, got, 32) == 0);
        blake3_hasher h;
        blake3_hasher_init(&h);
        for (size_t at = 0; at < n;) {
            size_t k = 1 + rnd(rnd(4) ? 2000000 : 3000);
            if (rnd(3) == 0) k = (k + 65535) / 65536 * 65536;
            if (k > n - at) k = n - at;
            if (rnd(4) == 0) blake3_hasher_update(&h, data + at, k);
            else bd_hash_pool_update(p, &h, data + at, k);
            at += k;
        }
        blake3_hasher_finalize(&h, got, 32);
        CHECK(memcmp(want, got, 32) == 0);
    }
}

/* Every length to 20 KiB beside every other, and groups of every number. */
static void test_many(const uint8_t *data)
{
    enum { MOST = 70 };
    const void *in[MOST];
    size_t len[MOST];
    uint8_t out[MOST][32], want[32];
    for (size_t base = 0; base < 20 * 1024 + 5; base += MOST) {
        for (size_t i = 0; i < MOST; i++) {
            len[i] = base + i;
            in[i] = data + rnd(1000);
        }
        bd_hashfast_many(in, len, MOST, out);
        for (size_t i = 0; i < MOST; i++) {
            plain(in[i], len[i], want);
            CHECK(memcmp(out[i], want, 32) == 0);
        }
    }
    for (size_t round = 0; round < 600; round++) {
        size_t n = round % (MOST + 1);
        for (size_t i = 0; i < n; i++) {
            len[i] = rnd(3) == 0 ? (size_t)rnd(18) * 1024 : rnd(rnd(2) ? 18000 : 2100);
            in[i] = data + rnd(1000);
        }
        bd_hashfast_many(in, len, n, out);
        for (size_t i = 0; i < n; i++) {
            plain(in[i], len[i], want);
            CHECK(memcmp(out[i], want, 32) == 0);
        }
    }
}

typedef struct {
    bd_hash_pool *p;
    const uint8_t *data;
    size_t n;
    int rounds, bad;
} caller;

static void calls(void *arg)
{
    caller *c = arg;
    uint8_t want[32], got[32];
    plain(c->data, c->n, want);
    for (int i = 0; i < c->rounds; i++) {
        bd_hashfast(c->p, c->data, c->n, got);
        if (memcmp(want, got, 32) != 0) c->bad++;
    }
}

/* Many threads on one pool. */
static void test_callers(bd_hash_pool *p, const uint8_t *data)
{
    enum { CALLERS = 6 };
    caller c[CALLERS];
    bd_thread *t[CALLERS];
    for (int i = 0; i < CALLERS; i++) {
        c[i] = (caller){p, data + i, (size_t)300000 * (size_t)(i + 1) + 7, 30, 0};
        t[i] = bd_thread_start(calls, &c[i]);
    }
    for (int i = 0; i < CALLERS; i++) {
        if (t[i]) bd_thread_join(t[i]);
        CHECK(t[i] && c[i].bad == 0);
    }
}

int main(void)
{
    size_t cap = 12 * 1024 * 1024;
    uint8_t *data = malloc(cap);
    if (!data) return 1;
    for (size_t i = 0; i < cap; i++) data[i] = (uint8_t)(i % 251);
    static const int threads[] = {1, 2, 3, 4, 7, 0};
    for (size_t i = 0; i < sizeof(threads) / sizeof(threads[0]); i++) {
        bd_hash_pool *p = bd_hash_pool_new(threads[i]);
        CHECK(threads[i] < 2 || bd_hash_pool_threads(p) == threads[i]);
        test_vectors(p, data);
        test_big(p, data, cap);
        test_callers(p, data);
        bd_hash_pool_free(p);
    }
    for (int i = 0; i < 50; i++) bd_hash_pool_free(bd_hash_pool_new(4)); /* made and gone without work */
    test_many(data);
    free(data);
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("hashfast ok\n");
    return 0;
}
