/* Optional encryption.
 *
 * A catalog with a passphrase has a random 32-byte master key. The key is
 * stored in the catalog wrapped (XChaCha20-Poly1305) by a key derived from
 * the passphrase with Argon2id, so the passphrase can change without
 * re-encrypting anything. A wrong passphrase fails to unwrap.
 *
 * Encrypted files ("sealed" streams) look like this:
 *
 *   bytes 0-7    magic "BRDLFENC"
 *   bytes 8-11   stream version, little endian (1)
 *   bytes 12-15  chunk size, little endian (65536)
 *   bytes 16-39  random 24-byte nonce
 *   then chunks: 16-byte MAC + ciphertext
 *
 * Every chunk holds exactly chunk-size bytes of plaintext except the last,
 * which holds fewer (possibly none). Each chunk is authenticated with the
 * header and a "last chunk" flag, and the stream rekeys after every chunk,
 * so reordering, truncation and tampering are all detected. */
#include "internal.h"

#include "blake3.h"
#include "hashfast.h"
#include "monocypher.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define SEAL_MAGIC "BRDLFENC"
#define SEAL_VERSION 1u
#define SEAL_CHUNK 65536u
#define SEAL_HEADER 40
#define SEAL_MAC 16

#define KDF_MEM_KIB 65536u /* 64 MiB */
#define KDF_PASSES 3u
/* What a key block may ask for. BRODALF writes 64 MiB and 3 passes (and
 * always uses one lane, which the block does not store); anything far
 * outside that was not written by it, and could make opening take hours
 * or all the memory there is. */
#define KDF_MIN_MEM_KIB 8192u    /* 8 MiB */
#define KDF_MAX_MEM_KIB 1048576u /* 1 GiB */
#define KDF_MIN_PASSES 1u
#define KDF_MAX_PASSES 16u

int bd_test_random_fail = 0;

/* Random bytes for keys, salts and nonces. Never use the buffer if this
 * fails: a predictable key or a repeated nonce gives the data away. */
static int random_bytes(void *buf, size_t n)
{
    if (bd_test_random_fail) return -1;
    return bd_random_bytes(buf, n);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- Sealed streams ---------------------------------------------------- */

struct bd_sealer {
    FILE *out;
    crypto_aead_ctx ctx;
    uint8_t ad[SEAL_HEADER + 1];
    uint8_t *plain, *cipher;
    size_t fill, high; /* high: most plaintext the buffer has held */
    int err;
};

/* Tests only (internal.h): a file written through a sink or sealer takes
 * no bytes past this offset, as on a full or failing disk; 0: no limit. */
int64_t bd_test_write_fail_at = 0;

/* fwrite, but with bd_test_write_fail_at set only what fits goes in. */
static size_t out_write(const void *data, size_t n, FILE *f)
{
    if (bd_test_write_fail_at > 0) {
        long at = ftell(f);
        if (at >= 0 && (int64_t)at + (int64_t)n > bd_test_write_fail_at)
            return fwrite(data, 1, at < bd_test_write_fail_at ? (size_t)(bd_test_write_fail_at - at) : 0, f);
    }
    return fwrite(data, 1, n, f);
}

static void seal_emit(bd_sealer *s, int last)
{
    uint8_t mac[SEAL_MAC];
    s->ad[SEAL_HEADER] = (uint8_t)last;
    crypto_aead_write(&s->ctx, s->cipher, mac, s->ad, sizeof(s->ad), s->plain, s->fill);
    if (out_write(mac, SEAL_MAC, s->out) != SEAL_MAC || out_write(s->cipher, s->fill, s->out) != s->fill) s->err = -2;
    s->fill = 0;
}

bd_sealer *bd_seal_begin(FILE *out, const uint8_t key[32])
{
    bd_sealer *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->plain = malloc(SEAL_CHUNK);
    s->cipher = malloc(SEAL_CHUNK);
    if (!s->plain || !s->cipher) { free(s->plain); free(s->cipher); free(s); return NULL; }
    s->out = out;
    memcpy(s->ad, SEAL_MAGIC, 8);
    put_u32(s->ad + 8, SEAL_VERSION);
    put_u32(s->ad + 12, SEAL_CHUNK);
    if (random_bytes(s->ad + 16, 24) != 0) {
        /* Nothing is written. */
        free(s->plain);
        free(s->cipher);
        free(s);
        return NULL;
    }
    crypto_aead_init_x(&s->ctx, key, s->ad + 16);
    if (out_write(s->ad, SEAL_HEADER, out) != SEAL_HEADER) s->err = -2;
    return s;
}

int bd_seal_write(bd_sealer *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    while (n > 0 && !s->err) {
        if (s->fill == SEAL_CHUNK) seal_emit(s, 0);
        size_t take = SEAL_CHUNK - s->fill;
        if (take > n) take = n;
        memcpy(s->plain + s->fill, p, take);
        s->fill += take;
        if (s->fill > s->high) s->high = s->fill;
        p += take;
        n -= take;
    }
    return s->err;
}

int bd_seal_end(bd_sealer *s)
{
    if (!s) return -2;
    if (!s->err) {
        /* A full buffer is never the last chunk; the last one is short. */
        if (s->fill == SEAL_CHUNK) seal_emit(s, 0);
        seal_emit(s, 1);
    }
    int err = s->err;
    crypto_wipe(&s->ctx, sizeof(s->ctx));
    crypto_wipe(s->plain, s->high); /* only what held plaintext: a small file is quick */
    free(s->plain);
    free(s->cipher);
    free(s);
    return err;
}

struct bd_opener {
    FILE *in;
    crypto_aead_ctx ctx;
    uint8_t ad[SEAL_HEADER + 1];
    uint8_t *plain, *cipher;
    size_t pos, len, high;
    int done;
};

bd_opener *bd_open_begin(FILE *in, const uint8_t key[32])
{
    bd_opener *o = calloc(1, sizeof(*o));
    if (!o) return NULL;
    if (fread(o->ad, 1, SEAL_HEADER, in) != SEAL_HEADER || memcmp(o->ad, SEAL_MAGIC, 8) != 0 ||
        get_u32(o->ad + 8) != SEAL_VERSION || get_u32(o->ad + 12) != SEAL_CHUNK) {
        free(o);
        return NULL;
    }
    o->plain = malloc(SEAL_CHUNK);
    o->cipher = malloc(SEAL_CHUNK + SEAL_MAC);
    if (!o->plain || !o->cipher) { free(o->plain); free(o->cipher); free(o); return NULL; }
    o->in = in;
    crypto_aead_init_x(&o->ctx, key, o->ad + 16);
    return o;
}

long bd_open_read(bd_opener *o, void *buf, size_t cap)
{
    if (o->pos == o->len) {
        if (o->done) return 0;
        size_t n = fread(o->cipher, 1, SEAL_CHUNK + SEAL_MAC, o->in);
        if (ferror(o->in)) {
            bd_note_read_error();
            return -1;
        }
        if (n < SEAL_MAC) return -3; /* truncated */
        size_t plain_len = n - SEAL_MAC;
        int last = plain_len < SEAL_CHUNK;
        if (last && fgetc(o->in) != EOF) return -3;
        o->ad[SEAL_HEADER] = (uint8_t)last;
        if (crypto_aead_read(&o->ctx, o->plain, o->cipher, o->ad, sizeof(o->ad), o->cipher + SEAL_MAC, plain_len) != 0)
            return -3;
        o->pos = 0;
        o->len = plain_len;
        if (plain_len > o->high) o->high = plain_len;
        o->done = last;
        if (plain_len == 0) return 0;
    }
    size_t take = o->len - o->pos;
    if (take > cap) take = cap;
    memcpy(buf, o->plain + o->pos, take);
    o->pos += take;
    return (long)take;
}

void bd_open_end(bd_opener *o)
{
    if (!o) return;
    crypto_wipe(&o->ctx, sizeof(o->ctx));
    crypto_wipe(o->plain, o->high);
    free(o->plain);
    free(o->cipher);
    free(o);
}

/* ---- The same of a small file, in memory ------------------------------- */

size_t bd_sealed_size(size_t n)
{
    return SEAL_HEADER + n + (n / SEAL_CHUNK + 1) * SEAL_MAC;
}

int bd_seal_mem(const uint8_t key[32], const void *data, size_t n, uint8_t *out)
{
    crypto_aead_ctx ctx;
    uint8_t ad[SEAL_HEADER + 1];
    memcpy(ad, SEAL_MAGIC, 8);
    put_u32(ad + 8, SEAL_VERSION);
    put_u32(ad + 12, SEAL_CHUNK);
    if (random_bytes(ad + 16, 24) != 0) return -1;
    crypto_aead_init_x(&ctx, key, ad + 16);
    memcpy(out, ad, SEAL_HEADER);
    out += SEAL_HEADER;
    const uint8_t *p = data;
    for (int last = 0; !last;) {
        size_t take = n < SEAL_CHUNK ? n : SEAL_CHUNK;
        last = take < SEAL_CHUNK; /* the last one is never full */
        ad[SEAL_HEADER] = (uint8_t)last;
        crypto_aead_write(&ctx, out + SEAL_MAC, out, ad, sizeof(ad), p, take);
        out += SEAL_MAC + take;
        p += take;
        n -= take;
    }
    crypto_wipe(&ctx, sizeof(ctx));
    return 0;
}

int64_t bd_unseal_mem(const uint8_t key[32], const uint8_t *in, size_t n, uint8_t *out)
{
    uint8_t ad[SEAL_HEADER + 1];
    if (n < SEAL_HEADER + SEAL_MAC || memcmp(in, SEAL_MAGIC, 8) != 0 || get_u32(in + 8) != SEAL_VERSION || get_u32(in + 12) != SEAL_CHUNK)
        return -3;
    memcpy(ad, in, SEAL_HEADER);
    crypto_aead_ctx ctx;
    crypto_aead_init_x(&ctx, key, ad + 16);
    in += SEAL_HEADER;
    n -= SEAL_HEADER;
    int64_t got = 0;
    for (int last = 0; !last;) {
        if (n < SEAL_MAC) { got = -3; break; }
        size_t take = n - SEAL_MAC < SEAL_CHUNK ? n - SEAL_MAC : SEAL_CHUNK;
        last = take < SEAL_CHUNK;
        ad[SEAL_HEADER] = (uint8_t)last;
        if (crypto_aead_read(&ctx, out + got, in, ad, sizeof(ad), in + SEAL_MAC, take) != 0) { got = -3; break; }
        got += (int64_t)take;
        in += SEAL_MAC + take;
        n -= SEAL_MAC + take;
    }
    crypto_wipe(&ctx, sizeof(ctx));
    return got;
}

void bd_hash_hex(const uint8_t h[32], char out[BD_HASH_HEX_LEN + 1])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < BLAKE3_OUT_LEN; i++) {
        out[i * 2] = hex[h[i] >> 4];
        out[i * 2 + 1] = hex[h[i] & 15];
    }
    out[BD_HASH_HEX_LEN] = '\0';
}

static int all_zero(const unsigned char *p, size_t n)
{
    return n == 0 || (p[0] == 0 && memcmp(p, p + 1, n - 1) == 0);
}

int bd_sink_write(bd_sink *k, const void *data, size_t n)
{
    if (k->sealer) return bd_seal_write(k->sealer, data, n);
    if (!k->holes) return out_write(data, n, k->file) == n ? 0 : -2;
    const unsigned char *p = data;
    while (n > 0) {
        size_t take = BD_HOLE_UNIT - (size_t)(k->pos % BD_HOLE_UNIT);
        if (take > n) take = n;
        if (take == BD_HOLE_UNIT && all_zero(p, take)) {
            k->skip += (int64_t)take; /* a hole */
        } else {
            if (k->skip && bd_file_skip(k->file, k->skip) != 0) return -2;
            k->skip = 0;
            if (out_write(p, take, k->file) != take) return -2;
        }
        k->pos += (int64_t)take;
        p += take;
        n -= take;
    }
    return 0;
}

/* A hole at the end gets its length from a last zero written after it. */
int bd_sink_end(bd_sink *k)
{
    if (!k->skip) return 0;
    int rc = bd_file_skip(k->file, k->skip - 1) == 0 && out_write("", 1, k->file) == 1 ? 0 : -2;
    k->skip = 0;
    return rc;
}

long bd_source_read(bd_source *k, void *buf, size_t cap)
{
    if (k->opener) return bd_open_read(k->opener, buf, cap);
    size_t n = fread(buf, 1, cap, k->file);
    if (n == 0 && ferror(k->file)) {
        bd_note_read_error();
        return -1;
    }
    return (long)n;
}

/* ---- Hash while copying ------------------------------------------------ */

enum { COPY_BUF = 1 << 20, COPY_THREAD_AFTER = 4 };
/* A file is first read into a buffer of SMALL_BUF; one that fills it gets
 * one of COPY_BUF. Most files are small, and a buffer of 1 MiB comes from
 * the system each time (on Windows a fresh mapping, given back on free):
 * for many small files that cost more than reading them. */
enum { SMALL_BUF = 64 * 1024 };

/* buf (holding at most *high bytes used) traded for one of COPY_BUF; kept
 * as it is when there is no memory for that. */
static void grow_buf(unsigned char **buf, size_t *cap, size_t *high)
{
    unsigned char *big = malloc(COPY_BUF);
    if (!big) return;
    crypto_wipe(*buf, *high);
    free(*buf);
    *buf = big;
    *cap = COPY_BUF;
    *high = 0;
}

/* How big the open file is; 0 when that is not told. */
static int64_t file_size_of(FILE *f)
{
#ifdef _WIN32
    int64_t at = _ftelli64(f), n = _fseeki64(f, 0, SEEK_END) == 0 ? _ftelli64(f) : 0;
    if (at < 0 || _fseeki64(f, at, SEEK_SET) != 0) return 0;
#else
    int64_t at = (int64_t)ftello(f), n = fseeko(f, 0, SEEK_END) == 0 ? (int64_t)ftello(f) : 0;
    if (at < 0 || fseeko(f, (off_t)at, SEEK_SET) != 0) return 0;
#endif
    return n < 0 ? 0 : n;
}

/* A whole block where there is one: a sealed source gives a chunk a time. */
static long read_block(bd_source *src, unsigned char *b, size_t cap)
{
    if (!src->opener) return bd_source_read(src, b, cap); /* fread fills it */
    size_t got = 0;
    while (got < cap) {
        long n = bd_source_read(src, b + got, cap - got);
        if (n < 0) return n;
        if (n == 0) break;
        got += (size_t)n;
    }
    return (long)got;
}

/* A big file, from COPY_THREAD_AFTER full blocks on: one thread reads (and
 * opens a sealed source), the caller hashes, and one thread for each copy
 * writes (and seals), all at the same time and in blocks of STREAM_BUF, so
 * the job takes what the slowest of them takes, not their sum. A block's
 * buffer is used again only once it is hashed and every copy still being
 * written has it: a copy holds exactly the bytes that were hashed. Takes
 * STREAM_RING * STREAM_BUF of memory. */
enum { MULTI_MAX = 16, STREAM_RING = 4, STREAM_BUF = 4 << 20 };
/* Hashing takes several threads from this size on, unless the job is to
 * step aside for other programs: starting them costs what hashing some 100
 * KB does, and a smaller file is over before they matter. */
#define STREAM_POOL_FROM ((int64_t)64 << 20)

typedef struct stream stream;
typedef struct {
    stream *p;
    int index;
} stream_writer;

struct stream {
    bd_source *src;
    bd_sink *dst;
    int n;
    unsigned char *buf[STREAM_RING];
    size_t len[STREAM_RING];
    int64_t produced, hashed; /* blocks */
    int64_t consumed[MULTI_MAX];
    int err[MULTI_MAX], err_no[MULTI_MAX]; /* of the write that failed */
    int eof, stop;            /* the reader is done; it is to stop */
    int read_rc, in_use;      /* what ended it: 0, or as bd_source_read (-4 cancelled) */
    bd_mutex *m;
    bd_cond *cv;
    bd_thread *reader, *thread[MULTI_MAX];
    stream_writer w[MULTI_MAX];
    bd_hash_pool *pool;
};

/* Blocks nobody needs any more. */
static int64_t stream_low(const stream *p)
{
    int64_t low = p->hashed;
    for (int i = 0; i < p->n; i++)
        if (!p->err[i] && p->consumed[i] < low) low = p->consumed[i];
    return low;
}

static void stream_read(void *arg)
{
    stream *p = arg;
    if (bd_job_is_low()) bd_thread_low_priority();
    bd_mutex_lock(p->m);
    for (;;) {
        while (!p->stop && p->produced - stream_low(p) == STREAM_RING) bd_cond_wait(p->cv, p->m);
        if (p->stop) break;
        int slot = (int)(p->produced % STREAM_RING);
        bd_mutex_unlock(p->m);
        long n = bd_cancel_pending() ? -4 : read_block(p->src, p->buf[slot], STREAM_BUF);
        int in_use = n < 0 && bd_open_was_in_use();
        bd_mutex_lock(p->m);
        if (n <= 0) {
            p->read_rc = (int)n;
            p->in_use = in_use;
            break;
        }
        p->len[slot] = (size_t)n;
        p->produced++;
        bd_cond_broadcast(p->cv);
    }
    p->eof = 1;
    bd_cond_broadcast(p->cv);
    bd_mutex_unlock(p->m);
}

static void stream_write(void *arg)
{
    stream_writer *w = arg;
    stream *p = w->p;
    int i = w->index;
    if (bd_job_is_low()) bd_thread_low_priority();
    int64_t at = 0;
    bd_mutex_lock(p->m);
    for (;;) {
        while (p->consumed[i] == p->produced && !p->eof) bd_cond_wait(p->cv, p->m);
        if (p->consumed[i] == p->produced) break; /* all written */
        int slot = (int)(p->consumed[i] % STREAM_RING);
        bd_mutex_unlock(p->m);
        errno = 0;
        int rc = bd_sink_write(&p->dst[i], p->buf[slot], p->len[slot]);
        if (!rc) rc = bd_file_write_on(p->dst[i].file, at += (int64_t)p->len[slot]);
        int e = errno;
        bd_mutex_lock(p->m);
        if (rc != 0) {
            p->err[i] = 1;
            p->err_no[i] = e;
        } else {
            p->consumed[i]++;
        }
        bd_cond_broadcast(p->cv);
        if (p->err[i]) break;
    }
    bd_mutex_unlock(p->m);
}

/* Let the writers finish what was read, and everything go. */
static void stream_end(stream *p)
{
    if (p->m && p->cv) {
        bd_mutex_lock(p->m);
        p->stop = 1;
        if (!p->reader) p->eof = 1;
        bd_cond_broadcast(p->cv);
        bd_mutex_unlock(p->m);
    }
    if (p->reader) bd_thread_join(p->reader);
    for (int i = 0; i < p->n; i++)
        if (p->thread[i]) bd_thread_join(p->thread[i]);
    for (int i = 0; i < STREAM_RING; i++)
        if (p->buf[i]) { crypto_wipe(p->buf[i], STREAM_BUF); free(p->buf[i]); }
    if (p->cv) bd_cond_free(p->cv);
    if (p->m) bd_mutex_free(p->m);
    bd_hash_pool_free(p->pool);
}

/* From where src stands to its end, on threads: hashed into h, and written
 * to the n copies of dst but those that failed already (failed[i], which
 * gets those that fail now; *werr why the first did). 1: no thread or no
 * memory for it, nothing was read: go on without. 0 done; -1 it could not
 * be read, -3 a sealed source is damaged, -4 stopped; -2 no copy is left. */
static int stream_rest(bd_source *src, bd_sink *dst, int n, int *failed, blake3_hasher *h, int64_t size, int64_t *total, int *werr)
{
    stream p;
    memset(&p, 0, sizeof(p));
    p.src = src;
    p.dst = dst;
    p.n = n;
    int ok = (p.m = bd_mutex_new()) != NULL && (p.cv = bd_cond_new()) != NULL;
    for (int i = 0; ok && i < STREAM_RING; i++) ok = (p.buf[i] = malloc(STREAM_BUF)) != NULL;
    for (int i = 0; i < n; i++) p.err[i] = 1; /* until its writer runs */
    for (int i = 0; ok && i < n; i++) {
        if (failed[i]) continue;
        p.w[i].p = &p;
        p.w[i].index = i;
        p.err[i] = 0;
        ok = (p.thread[i] = bd_thread_start(stream_write, &p.w[i])) != NULL;
    }
    /* The reader last: once it runs, what it read must be used. */
    if (ok) ok = (p.reader = bd_thread_start(stream_read, &p)) != NULL;
    if (!ok) {
        stream_end(&p);
        return 1;
    }
    if (size >= STREAM_POOL_FROM && !bd_job_is_low()) p.pool = bd_hash_pool_new(0);
    int rc = 0;
    bd_mutex_lock(p.m);
    for (;;) {
        int left = n == 0;
        for (int i = 0; i < n; i++) left |= !p.err[i];
        if (!left) { rc = -2; break; }
        if (p.hashed == p.produced) {
            if (p.eof) { rc = p.read_rc; break; }
            bd_cond_wait(p.cv, p.m);
            continue;
        }
        int slot = (int)(p.hashed % STREAM_RING);
        bd_mutex_unlock(p.m);
        bd_hash_pool_update(p.pool, h, p.buf[slot], p.len[slot]);
        *total += (int64_t)p.len[slot];
        bd_io_tick((int64_t)p.len[slot]);
        bd_mutex_lock(p.m);
        p.hashed++;
        bd_cond_broadcast(p.cv);
    }
    bd_mutex_unlock(p.m);
    int in_use = p.in_use;
    stream_end(&p);
    int left = n == 0;
    for (int i = 0; i < n; i++) {
        if (p.err[i] && !failed[i]) {
            failed[i] = 1;
            if (werr && !*werr) *werr = p.err_no[i];
        }
        left |= !failed[i];
    }
    if (rc == -1) bd_open_in_use_is(in_use);
    /* A failed write was of an earlier block than any failed read. */
    return !left ? -2 : rc;
}

static int hash_copy(const char *path, int fresh, const uint8_t *src_key, FILE *copy_to, const uint8_t *dst_key,
                     int holes, char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out)
{
    FILE *f = fresh ? bd_fopen_uncached(path) : bd_fopen(path, "rb");
    if (!f) return -1;
    size_t cap = SMALL_BUF;
    unsigned char *buf = malloc(cap);
    bd_source src = {f, NULL};
    bd_sink dst = {copy_to, NULL, holes && !dst_key, 0, 0};
    int rc = 0, werr = 0; /* werr: errno of a write that failed, given back in errno */
    if (!buf) rc = -1;
    if (!rc && src_key && !(src.opener = bd_open_begin(f, src_key))) rc = -3;
    if (!rc && copy_to && dst_key && !(dst.sealer = bd_seal_begin(copy_to, dst_key))) rc = -2;

    blake3_hasher h;
    blake3_hasher_init(&h);
    int64_t total = 0;
    size_t high = 0; /* most of buf that was used: wiping all 1 MiB per small file was most of a backup's time */
    int blocks = 0;
    while (!rc) {
        if (bd_cancel_pending()) { rc = -4; break; }
        long n = read_block(&src, buf, cap);
        if (n < 0) { rc = (int)n; break; }
        if (n == 0) break;
        if ((size_t)n > high) high = (size_t)n;
        blake3_hasher_update(&h, buf, (size_t)n);
        total += n;
        bd_io_tick(n);
        if (copy_to && bd_sink_write(&dst, buf, (size_t)n) != 0) { rc = -2; werr = errno; break; }
        if (cap < COPY_BUF) {
            if ((size_t)n == cap) grow_buf(&buf, &cap, &high);
            continue;
        }
        if (++blocks == COPY_THREAD_AFTER && n == COPY_BUF) {
            int gone = 0, r = stream_rest(&src, &dst, copy_to ? 1 : 0, &gone, &h, file_size_of(f), &total, &werr);
            if (r == 1) continue; /* no threads: on as before */
            rc = r;
            break;
        }
    }
    if (copy_to && !rc && bd_sink_end(&dst) != 0) { rc = -2; werr = errno; }
    if (dst.sealer && bd_seal_end(dst.sealer) != 0 && !rc) { rc = -2; werr = errno; }
    bd_open_end(src.opener);
    if (buf) { crypto_wipe(buf, high); free(buf); }
    fclose(f);
    if (rc == -2) errno = werr ? werr : EIO;
    if (rc != 0) return rc;

    uint8_t out[BLAKE3_OUT_LEN];
    blake3_hasher_finalize(&h, out, BLAKE3_OUT_LEN);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < BLAKE3_OUT_LEN; i++) {
        hex_out[i * 2] = hex[out[i] >> 4];
        hex_out[i * 2 + 1] = hex[out[i] & 15];
    }
    hex_out[BD_HASH_HEX_LEN] = '\0';
    if (size_out) *size_out = total;
    return 0;
}

void bd_text_key(const char *text, char out[33])
{
    uint8_t d[16];
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, text, strlen(text));
    blake3_hasher_finalize(&h, d, sizeof(d));
    for (int i = 0; i < 16; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
}

int bd_hash_copy(const char *path, const uint8_t *src_key, FILE *copy_to, const uint8_t *dst_key,
                 char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out)
{
    return hash_copy(path, 0, src_key, copy_to, dst_key, 0, hex_out, size_out);
}

int bd_hash_copy_holes(const char *path, const uint8_t *src_key, FILE *copy_to, char hex_out[BD_HASH_HEX_LEN + 1],
                       int64_t *size_out)
{
    return hash_copy(path, 0, src_key, copy_to, NULL, 1, hex_out, size_out);
}

int bd_hash_copy_fresh(const char *path, const uint8_t *src_key, char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out)
{
    return hash_copy(path, 1, src_key, NULL, NULL, 0, hex_out, size_out);
}

/* ---- One read, several copies ------------------------------------------- */

int bd_hash_copy_multi(const char *path, FILE *const *copy_to, const uint8_t *const *dst_keys, int n,
                       char hex_out[BD_HASH_HEX_LEN + 1], int64_t *sizes, int *failed)
{
    return bd_hash_copy_many(path, copy_to, dst_keys, NULL, n, hex_out, sizes, failed);
}

int bd_hash_copy_many(const char *path, FILE *const *copy_to, const uint8_t *const *dst_keys, const int *holes, int n,
                      char hex_out[BD_HASH_HEX_LEN + 1], int64_t *sizes, int *failed)
{
    if (n < 1 || n > MULTI_MAX) return -1;
    for (int i = 0; i < n; i++) { failed[i] = 0; sizes[i] = 0; }
    if (n == 1) {
        int rc = hash_copy(path, 0, NULL, copy_to[0], dst_keys[0], holes && holes[0], hex_out, &sizes[0]);
        if (rc == -2) { failed[0] = 1; return -2; }
        return rc;
    }
    FILE *f = bd_fopen(path, "rb");
    if (!f) return -1;
    size_t cap = SMALL_BUF;
    unsigned char *buf = malloc(cap);
    bd_sink dst[MULTI_MAX];
    bd_source src = {f, NULL};
    int rc = buf ? 0 : -1;
    for (int i = 0; i < n; i++) {
        dst[i].file = copy_to[i];
        dst[i].sealer = NULL;
        dst[i].holes = holes && holes[i] && !dst_keys[i];
        dst[i].pos = dst[i].skip = 0;
        if (!rc && dst_keys[i] && !(dst[i].sealer = bd_seal_begin(copy_to[i], dst_keys[i]))) failed[i] = 1;
    }
    blake3_hasher h;
    blake3_hasher_init(&h);
    int64_t total = 0;
    size_t high = 0;
    int blocks = 0;
    while (!rc) {
        if (bd_cancel_pending()) { rc = -4; break; }
        long got = read_block(&src, buf, cap);
        if (got < 0) { rc = (int)got; break; }
        if (got == 0) break;
        if ((size_t)got > high) high = (size_t)got;
        blake3_hasher_update(&h, buf, (size_t)got);
        total += got;
        bd_io_tick(got);
        int left = 0;
        for (int i = 0; i < n; i++) {
            if (failed[i]) continue;
            if (bd_sink_write(&dst[i], buf, (size_t)got) != 0) failed[i] = 1;
            else left++;
        }
        if (!left) break;
        if (cap < COPY_BUF) {
            if ((size_t)got == cap) grow_buf(&buf, &cap, &high);
            continue;
        }
        if (++blocks == COPY_THREAD_AFTER && got == COPY_BUF) {
            int r = stream_rest(&src, dst, n, failed, &h, file_size_of(f), &total, NULL);
            if (r == 1) continue; /* no threads: on as before */
            if (r != -2) rc = r; /* -2: every copy failed: failed[] says so */
            break;
        }
    }
    int left = 0;
    for (int i = 0; i < n; i++) {
        if (!rc && !failed[i] && bd_sink_end(&dst[i]) != 0) failed[i] = 1;
        if (dst[i].sealer && bd_seal_end(dst[i].sealer) != 0) failed[i] = 1;
        if (!failed[i]) { sizes[i] = total; left++; }
    }
    if (buf) { crypto_wipe(buf, high); free(buf); }
    fclose(f);
    if (rc != 0) return rc;
    if (!left) return -2;

    uint8_t out[BLAKE3_OUT_LEN];
    blake3_hasher_finalize(&h, out, BLAKE3_OUT_LEN);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < BLAKE3_OUT_LEN; i++) {
        hex_out[i * 2] = hex[out[i] >> 4];
        hex_out[i * 2 + 1] = hex[out[i] & 15];
    }
    hex_out[BD_HASH_HEX_LEN] = '\0';
    return 0;
}

/* ---- How fast this PC encrypts ------------------------------------------- */

int64_t bd_crypto_speed(void)
{
    static int64_t measured = 0;
    if (measured > 0) return measured;
    enum { SAMPLE = 4 << 20 };
    uint8_t key[32], nonce[24], mac[16], ad[8] = {0};
    unsigned char *buf = malloc(SAMPLE);
    if (!buf) return 0;
    memset(buf, 0x5a, SAMPLE);
    memset(key, 7, sizeof(key));
    memset(nonce, 9, sizeof(nonce));
    int64_t start = bd_now_ms(), bytes = 0, now;
    /* About a quarter of a second of sealing in 64 KiB chunks, the size
     * the copy format uses. */
    do {
        for (size_t off = 0; off < SAMPLE; off += 65536)
            crypto_aead_lock(buf + off, mac, key, nonce, ad, sizeof(ad), buf + off, 65536);
        bytes += SAMPLE;
        now = bd_now_ms();
    } while (now - start < 250 && bytes < ((int64_t)4 << 30));
    free(buf);
    crypto_wipe(key, sizeof(key));
    int64_t ms = now - start;
    if (ms < 1) ms = 1;
    measured = bytes * 1000 / ms;
    return measured;
}

/* ---- Keys ---------------------------------------------------------------- */

/* 0, -1 out of memory, -2 settings out of range. */
static int derive_kek(const char *pass, const uint8_t salt[16], uint32_t mem_kib, uint32_t passes, uint8_t kek[32])
{
    if (mem_kib < KDF_MIN_MEM_KIB || mem_kib > KDF_MAX_MEM_KIB || passes < KDF_MIN_PASSES || passes > KDF_MAX_PASSES)
        return -2;
    void *work = malloc((size_t)mem_kib * 1024);
    if (!work) return -1;
    crypto_argon2_config config = {CRYPTO_ARGON2_ID, mem_kib, passes, 1};
    crypto_argon2_inputs inputs = {(const uint8_t *)pass, salt, (uint32_t)strlen(pass), 16};
    crypto_argon2(kek, 32, work, config, inputs, crypto_argon2_no_extras);
    crypto_wipe(work, (size_t)mem_kib * 1024);
    free(work);
    return 0;
}

/* Key block: salt(16) mem_kib(4) passes(4) nonce(24) mac(16) wrapped key(32). */
static int wrap_key(const uint8_t kek[32], const uint8_t key[32], uint8_t block[BD_KEY_BLOCK])
{
    if (random_bytes(block + 24, 24) != 0) return -4;
    crypto_aead_lock(block + 64, block + 48, kek, block + 24, block, 24, key, 32);
    return 0;
}

/* 0, -1 out of memory, -2 the block's settings are out of range, -3 wrong
 * passphrase. */
static int unwrap_key(const char *pass, const uint8_t block[BD_KEY_BLOCK], uint8_t key[32])
{
    uint8_t kek[32];
    int d = derive_kek(pass, block, get_u32(block + 16), get_u32(block + 20), kek);
    if (d != 0) return d;
    int rc = crypto_aead_unlock(key, block + 48, kek, block + 24, block, 24, block + 64, 32);
    crypto_wipe(kek, sizeof(kek));
    return rc == 0 ? 0 : -3;
}

/* 0, -1 out of memory, -4 no random numbers. */
static int make_key_block(const char *pass, const uint8_t key[32], uint8_t block[BD_KEY_BLOCK])
{
    uint8_t kek[32];
    if (random_bytes(block, 16) != 0) return -4;
    put_u32(block + 16, KDF_MEM_KIB);
    put_u32(block + 20, KDF_PASSES);
    if (derive_kek(pass, block, KDF_MEM_KIB, KDF_PASSES, kek) != 0) return -1;
    int rc = wrap_key(kek, key, block);
    crypto_wipe(kek, sizeof(kek));
    return rc;
}

int bd_make_key_block(const char *pass, const uint8_t key[32], uint8_t block[BD_KEY_BLOCK])
{
    return make_key_block(pass, key, block);
}

int bd_unwrap_key_block(const char *pass, const uint8_t block[BD_KEY_BLOCK], uint8_t key[32])
{
    return unwrap_key(pass, block, key);
}

static void to_hex(const uint8_t *b, size_t n, char *out)
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = hex[b[i] >> 4];
        out[i * 2 + 1] = hex[b[i] & 15];
    }
    out[n * 2] = '\0';
}

static int from_hex(const char *s, uint8_t *b, size_t n)
{
    if (!s || strlen(s) != n * 2) return -1;
    for (size_t i = 0; i < n; i++) {
        int v = 0;
        for (int j = 0; j < 2; j++) {
            char c = s[i * 2 + j];
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return -1;
            v = v * 16 + d;
        }
        b[i] = (uint8_t)v;
    }
    return 0;
}

int bd_setting_get(bd_catalog *cat, const char *key, char *out, size_t cap)
{
    sqlite3_stmt *q;
    int found = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT value FROM settings WHERE key=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        snprintf(out, cap, "%s", (const char *)sqlite3_column_text(q, 0));
        found = 1;
    }
    sqlite3_finalize(q);
    return found;
}

int bd_setting_set(bd_catalog *cat, const char *key, const char *value)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO settings(key, value) VALUES(?,?)", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, value, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(q);
    return rc;
}

int bd_catalog_key_block(bd_catalog *cat, uint8_t block[BD_KEY_BLOCK])
{
    char hex[BD_KEY_BLOCK * 2 + 1];
    if (!bd_setting_get(cat, "key_block", hex, sizeof(hex))) return -1;
    return from_hex(hex, block, BD_KEY_BLOCK);
}

int bd_catalog_has_passphrase(bd_catalog *cat)
{
    uint8_t block[BD_KEY_BLOCK];
    return bd_catalog_key_block(cat, block) == 0;
}

int bd_catalog_is_unlocked(bd_catalog *cat)
{
    return cat->have_key;
}

void bd_catalog_set_key(bd_catalog *cat, const uint8_t key[32])
{
    memcpy(cat->key, key, 32);
    cat->have_key = 1;
}

static bd_status store_block(bd_catalog *cat, const uint8_t block[BD_KEY_BLOCK])
{
    char hex[BD_KEY_BLOCK * 2 + 1];
    to_hex(block, BD_KEY_BLOCK, hex);
    return bd_setting_set(cat, "key_block", hex) == 0 ? BD_OK : bd_fail_db(cat, "store the encryption key");
}

/* The revision the next save gets, under which: a copy of the database of
 * that revision or later has the new passphrase or recovery key, an older
 * one the one it had then (bd_media_copy_has_key). */
static void note_key_change(bd_catalog *cat, const char *which)
{
    char v[32];
    snprintf(v, sizeof(v), "%lld", (long long)(bd_catalog_revision(cat) + 1));
    bd_setting_set(cat, which, v);
}

bd_status bd_catalog_set_passphrase(bd_catalog *cat, const char *passphrase)
{
    if (!passphrase || strlen(passphrase) < 8)
        return bd_fail(cat, BD_ERR_INVALID, "use a passphrase of at least 8 characters");
    if (bd_catalog_has_passphrase(cat) && !cat->have_key)
        return bd_fail(cat, BD_ERR_PASSPHRASE, "unlock the catalog with its current passphrase first");
    uint8_t key[32], block[BD_KEY_BLOCK];
    int rc = 0;
    if (cat->have_key) memcpy(key, cat->key, 32); /* changing the passphrase keeps the key */
    else if (random_bytes(key, 32) != 0) rc = -4;
    if (rc == 0) rc = make_key_block(passphrase, key, block);
    if (rc != 0) {
        /* Nothing was stored; the catalog is as it was. */
        crypto_wipe(key, sizeof(key));
        crypto_wipe(block, sizeof(block));
        return rc == -4 ? bd_fail(cat, BD_ERR_IO, "cannot make a key: the system gave no random numbers; nothing was changed")
                        : bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
    }
    int first = !bd_catalog_has_passphrase(cat);
    bd_status s = store_block(cat, block);
    if (s == BD_OK) {
        bd_catalog_set_key(cat, key);
        note_key_change(cat, "passphrase_rev");
        /* From this revision on every copy of the database holds the key,
         * wrapped by the passphrase of its time (bd_media_own). */
        if (first) note_key_change(cat, "passphrase_first_rev");
    }
    crypto_wipe(key, sizeof(key));
    return s;
}

bd_status bd_catalog_unlock(bd_catalog *cat, const char *passphrase)
{
    uint8_t block[BD_KEY_BLOCK], key[32];
    if (bd_catalog_key_block(cat, block) != 0) return bd_fail(cat, BD_ERR_INVALID, "this catalog has no passphrase");
    int rc = unwrap_key(passphrase ? passphrase : "", block, key);
    if (rc == -1) return bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
    if (rc == -2) return bd_fail(cat, BD_ERR_FORMAT, BD_KEY_BLOCK_BAD);
    if (rc != 0) return bd_fail(cat, BD_ERR_PASSPHRASE, "wrong passphrase");
    bd_catalog_set_key(cat, key);
    crypto_wipe(key, sizeof(key));
    return BD_OK;
}

void bd_catalog_lock_key(bd_catalog *cat)
{
    crypto_wipe(cat->key, sizeof(cat->key));
    cat->have_key = 0;
}

int bd_catalog_file_encrypted(bd_catalog *cat)
{
    char v[8];
    return bd_setting_get(cat, "encrypt_catalog", v, sizeof(v)) && strcmp(v, "1") == 0;
}

int bd_catalog_encrypts_any(bd_catalog *cat)
{
    if (!cat || !bd_catalog_has_passphrase(cat)) return 0;
    if (bd_catalog_file_encrypted(cat)) return 1;
    sqlite3_stmt *q;
    int any = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT EXISTS(SELECT 1 FROM media WHERE encrypted<>0) OR EXISTS(SELECT 1 FROM encrypt_paths)"
                           " OR EXISTS(SELECT 1 FROM copies WHERE encrypted<>0)",
                           -1, &q, NULL) != SQLITE_OK)
        return 1; /* not known: as before, encrypted */
    any = sqlite3_step(q) != SQLITE_ROW || sqlite3_column_int(q, 0) != 0;
    sqlite3_finalize(q);
    return any;
}

static void forget_kept_recovery_key(bd_catalog *cat);

bd_status bd_catalog_set_file_encrypted(bd_catalog *cat, int on)
{
    if (on && !cat->have_key) return bd_fail(cat, BD_ERR_PASSPHRASE, "set or enter the passphrase first");
    /* From now on nothing of it goes to the disk unencrypted. Turned off,
     * it stays in memory until it is closed. */
    if (on) {
        bd_status s = bd_catalog_keep_in_memory(cat);
        if (s != BD_OK) return s;
    }
    int was = bd_catalog_file_encrypted(cat);
    if (bd_setting_set(cat, "encrypt_catalog", on ? "1" : "0") != 0) return bd_fail_db(cat, "change catalog encryption");
    if (on && !was) note_key_change(cat, "encrypt_catalog_rev"); /* copies before it are not (bd_media_opens_with_earlier) */
    /* A plain file never keeps the recovery key (see below). */
    if (!on) forget_kept_recovery_key(cat);
    return BD_OK;
}

void bd_wipe(void *p, size_t n)
{
    crypto_wipe(p, n);
}

/* A short text sealed with the master key, for a file beside an encrypted
 * catalog (jobcut.c): nonce(24) mac(16) and the text, in hex; malloc'd.
 * NULL without the key. */
#define TEXT_AD "BRODALF sealed text v1"

char *bd_text_seal(bd_catalog *cat, const char *text)
{
    size_t n = strlen(text);
    uint8_t *b = cat->have_key ? malloc(40 + n + 1) : NULL;
    char *out = b ? malloc((40 + n) * 2 + 1) : NULL;
    if (!out || random_bytes(b, 24) != 0) {
        free(b);
        free(out);
        return NULL;
    }
    crypto_aead_lock(b + 40, b + 24, cat->key, b, (const uint8_t *)TEXT_AD, strlen(TEXT_AD), (const uint8_t *)text, n);
    to_hex(b, 40 + n, out);
    free(b);
    return out;
}

/* The text back, into out (cut to cap). 0, or -1. */
int bd_text_unseal(bd_catalog *cat, const char *sealed, char *out, size_t cap)
{
    size_t n = strlen(sealed) / 2;
    if (cap) out[0] = '\0';
    if (!cat->have_key || n < 40) return -1;
    uint8_t *b = malloc(n), *t = malloc(n);
    int rc = b && t && from_hex(sealed, b, n) == 0 &&
                     crypto_aead_unlock(t, b + 24, cat->key, b, (const uint8_t *)TEXT_AD, strlen(TEXT_AD), b + 40, n - 40) == 0
                 ? 0 : -1;
    if (rc == 0) snprintf(out, cap, "%.*s", (int)(n - 40), (const char *)t);
    if (t) crypto_wipe(t, n);
    free(b);
    free(t);
    return rc;
}

/* ---- Recovery key -------------------------------------------------------- *
 * A second way to unlock: 30 random characters from an alphabet with no
 * look-alikes (150 bits), shown once for the recovery sheet. The master key
 * is wrapped by it exactly as by the passphrase (Argon2id, then
 * XChaCha20-Poly1305) and stored as "recovery_block" beside "key_block"; an
 * encrypted catalog file carries both blocks in its header. Only the
 * wrapped key is kept, never the recovery key itself. */

static const char RECOVERY_ALPHABET[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"; /* no 0, 1, I or O */
#define RECOVERY_CHARS 30
#define RECOVERY_GROUP 5

/* The 30 characters of a recovery key as typed: any case, with or without
 * dashes and spaces. 0, or -1 if it cannot be a recovery key. */
static int recovery_normalize(const char *in, char out[RECOVERY_CHARS + 1])
{
    size_t n = 0;
    for (; in && *in; in++) {
        char c = *in;
        if (c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (n == RECOVERY_CHARS || !strchr(RECOVERY_ALPHABET, c)) { crypto_wipe(out, n); return -1; }
        out[n++] = c;
    }
    out[n] = '\0';
    if (n == RECOVERY_CHARS) return 0;
    crypto_wipe(out, n);
    return -1;
}

int bd_unwrap_recovery_block(const char *recovery_key, const uint8_t block[BD_KEY_BLOCK], uint8_t key[32])
{
    char norm[RECOVERY_CHARS + 1];
    if (recovery_normalize(recovery_key, norm) != 0) return -3;
    int rc = unwrap_key(norm, block, key);
    crypto_wipe(norm, sizeof(norm));
    return rc;
}

int bd_catalog_recovery_block(bd_catalog *cat, uint8_t block[BD_KEY_BLOCK])
{
    char hex[BD_KEY_BLOCK * 2 + 1];
    if (!bd_setting_get(cat, "recovery_block", hex, sizeof(hex))) return -1;
    return from_hex(hex, block, BD_KEY_BLOCK);
}

int bd_catalog_has_recovery_key(bd_catalog *cat)
{
    uint8_t block[BD_KEY_BLOCK];
    return bd_catalog_recovery_block(cat, block) == 0;
}

/* "recovery_key_unshown" holds the start of the recovery block of the key
 * not shown yet: a key made since (by the window app too) has another
 * block, so the mark speaks only of the key it was set for. */
#define UNSHOWN_CHARS 32

void bd_catalog_set_recovery_key_shown(bd_catalog *cat, int shown)
{
    char hex[BD_KEY_BLOCK * 2 + 1];
    if (!shown && bd_setting_get(cat, "recovery_block", hex, sizeof(hex)) && strlen(hex) > UNSHOWN_CHARS) {
        hex[UNSHOWN_CHARS] = '\0';
        bd_setting_set(cat, "recovery_key_unshown", hex);
        return;
    }
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key='recovery_key_unshown'", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_step(q);
    sqlite3_finalize(q);
}

int bd_catalog_recovery_key_unshown(bd_catalog *cat)
{
    char hex[BD_KEY_BLOCK * 2 + 1], mark[UNSHOWN_CHARS + 8];
    return bd_setting_get(cat, "recovery_key_unshown", mark, sizeof(mark)) &&
           bd_setting_get(cat, "recovery_block", hex, sizeof(hex)) && strlen(mark) == UNSHOWN_CHARS &&
           strncmp(hex, mark, UNSHOWN_CHARS) == 0;
}

bd_status bd_catalog_new_recovery_key(bd_catalog *cat, char out[BD_RECOVERY_KEY_SIZE])
{
    out[0] = '\0';
    if (!bd_catalog_has_passphrase(cat)) return bd_fail(cat, BD_ERR_INVALID, "set a passphrase first");
    if (!cat->have_key) return bd_fail(cat, BD_ERR_PASSPHRASE, "unlock the catalog with its passphrase first");
    uint8_t r[RECOVERY_CHARS];
    char norm[RECOVERY_CHARS + 1];
    if (bd_random_bytes(r, sizeof(r)) != 0) return bd_fail(cat, BD_ERR_IO, "the system could not supply random numbers");
    for (int i = 0; i < RECOVERY_CHARS; i++) norm[i] = RECOVERY_ALPHABET[r[i] & 31]; /* 256 is a multiple of 32: no bias */
    norm[RECOVERY_CHARS] = '\0';
    crypto_wipe(r, sizeof(r));
    size_t j = 0;
    for (int i = 0; i < RECOVERY_CHARS; i++) {
        if (i && i % RECOVERY_GROUP == 0) out[j++] = '-';
        out[j++] = norm[i];
    }
    out[j] = '\0';
    crypto_wipe(norm, sizeof(norm));
    return BD_OK;
}

/* ---- The recovery key kept in an encrypted database ---------------------- *
 * The drives and folder copies are all encrypted with the one master key,
 * which the database keeps wrapped by the passphrase and by the recovery
 * key: an encrypted database file opened with its passphrase already opens
 * every drive. What the person would still have to keep track of is the
 * recovery key, shown once on the sheet. So while the database file itself
 * is encrypted, the recovery key is kept in it as well, as
 * "recovery_key_kept": sealed with the master key (XChaCha20-Poly1305,
 * nonce(24) mac(16) key(30), in hex), with the recovery block it belongs to
 * as associated data, so it opens only beside that very block. Only whoever
 * has the master key can read it, and the master key already opens
 * everything the recovery key does. A plain database file never keeps it:
 * it goes when the file stops being encrypted. A BRODALF from before this
 * leaves the setting alone; it is opened only by one that knows it. */

#define KEPT_AD_LABEL "BRODALF kept recovery key v1"

static void kept_ad(const char *block_hex, uint8_t *ad, size_t *n)
{
    size_t l = strlen(KEPT_AD_LABEL), b = strlen(block_hex);
    memcpy(ad, KEPT_AD_LABEL, l);
    memcpy(ad + l, block_hex, b);
    *n = l + b;
}

static void forget_kept_recovery_key(bd_catalog *cat)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key='recovery_key_kept'", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_step(q);
    sqlite3_finalize(q);
}

/* block_hex: the recovery block this key wraps the master key into. */
static void keep_sealed_recovery_key(bd_catalog *cat, const char *recovery_key, const char *block_hex)
{
    char norm[RECOVERY_CHARS + 1];
    uint8_t sealed[24 + 16 + RECOVERY_CHARS], ad[64 + BD_KEY_BLOCK * 2];
    size_t adn;
    if (!cat->have_key || recovery_normalize(recovery_key, norm) != 0 || random_bytes(sealed, 24) != 0) {
        forget_kept_recovery_key(cat);
        return;
    }
    kept_ad(block_hex, ad, &adn);
    crypto_aead_lock(sealed + 40, sealed + 24, cat->key, sealed, ad, adn, (const uint8_t *)norm, RECOVERY_CHARS);
    crypto_wipe(norm, sizeof(norm));
    char hex[sizeof(sealed) * 2 + 1];
    to_hex(sealed, sizeof(sealed), hex);
    if (bd_setting_set(cat, "recovery_key_kept", hex) != 0) forget_kept_recovery_key(cat);
}

int bd_catalog_has_kept_recovery_key(bd_catalog *cat)
{
    char hex[(24 + 16 + RECOVERY_CHARS) * 2 + 1];
    return bd_catalog_file_encrypted(cat) && bd_catalog_has_recovery_key(cat) &&
           bd_setting_get(cat, "recovery_key_kept", hex, sizeof(hex));
}

bd_status bd_catalog_kept_recovery_key(bd_catalog *cat, char out[BD_RECOVERY_KEY_SIZE])
{
    out[0] = '\0';
    char hex[(24 + 16 + RECOVERY_CHARS) * 2 + 1], block_hex[BD_KEY_BLOCK * 2 + 1];
    uint8_t sealed[24 + 16 + RECOVERY_CHARS], ad[64 + BD_KEY_BLOCK * 2];
    char norm[RECOVERY_CHARS + 1];
    size_t adn;
    if (!bd_catalog_file_encrypted(cat) || !bd_setting_get(cat, "recovery_block", block_hex, sizeof(block_hex)) ||
        !bd_setting_get(cat, "recovery_key_kept", hex, sizeof(hex)) || strlen(hex) != sizeof(sealed) * 2 ||
        from_hex(hex, sealed, sizeof(sealed)) != 0)
        return bd_fail(cat, BD_ERR_INVALID, "this database does not keep its recovery key");
    if (!cat->have_key) return bd_fail(cat, BD_ERR_PASSPHRASE, "unlock the catalog with its passphrase first");
    kept_ad(block_hex, ad, &adn);
    if (crypto_aead_unlock((uint8_t *)norm, sealed + 24, cat->key, sealed, ad, adn, sealed + 40, RECOVERY_CHARS) != 0)
        return bd_fail(cat, BD_ERR_INVALID, "the recovery key kept in this database does not belong to its recovery key now");
    norm[RECOVERY_CHARS] = '\0';
    size_t j = 0;
    for (int i = 0; i < RECOVERY_CHARS; i++) {
        if (i && i % RECOVERY_GROUP == 0) out[j++] = '-';
        out[j++] = norm[i];
    }
    out[j] = '\0';
    crypto_wipe(norm, sizeof(norm));
    return BD_OK;
}

bd_status bd_catalog_keep_recovery_key(bd_catalog *cat, const char *recovery_key)
{
    if (!bd_catalog_has_passphrase(cat)) return bd_fail(cat, BD_ERR_INVALID, "set a passphrase first");
    if (!cat->have_key) return bd_fail(cat, BD_ERR_PASSPHRASE, "unlock the catalog with its passphrase first");
    uint8_t block[BD_KEY_BLOCK];
    char norm[RECOVERY_CHARS + 1];
    if (recovery_normalize(recovery_key, norm) != 0) return bd_fail(cat, BD_ERR_INVALID, "that is not a recovery key");
    int mk = make_key_block(norm, cat->key, block);
    crypto_wipe(norm, sizeof(norm));
    if (mk != 0)
        return mk == -4 ? bd_fail(cat, BD_ERR_IO, "the system could not supply random numbers")
                        : bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
    char hex[BD_KEY_BLOCK * 2 + 1];
    to_hex(block, BD_KEY_BLOCK, hex);
    if (bd_setting_set(cat, "recovery_block", hex) != 0) return bd_fail_db(cat, "store the recovery key");
    note_key_change(cat, "recovery_key_rev");
    /* In an encrypted database file the key itself is kept too, so the
     * sheet can be made again; in a plain one, never. A kept key that
     * cannot be stored only means it is not kept: the recovery key works. */
    if (bd_catalog_file_encrypted(cat)) keep_sealed_recovery_key(cat, recovery_key, hex);
    else forget_kept_recovery_key(cat);
    return BD_OK;
}

bd_status bd_catalog_make_recovery_key(bd_catalog *cat, char out[BD_RECOVERY_KEY_SIZE])
{
    bd_status s = bd_catalog_new_recovery_key(cat, out);
    if (s == BD_OK) s = bd_catalog_keep_recovery_key(cat, out);
    if (s != BD_OK) crypto_wipe(out, BD_RECOVERY_KEY_SIZE);
    return s;
}

bd_status bd_catalog_unlock_recovery(bd_catalog *cat, const char *recovery_key)
{
    uint8_t block[BD_KEY_BLOCK], key[32];
    if (bd_catalog_recovery_block(cat, block) != 0) return bd_fail(cat, BD_ERR_INVALID, "this catalog has no recovery key");
    int rc = bd_unwrap_recovery_block(recovery_key, block, key);
    if (rc == -1) return bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
    if (rc == -2) return bd_fail(cat, BD_ERR_FORMAT, "%s", BD_KEY_BLOCK_BAD);
    if (rc != 0) return bd_fail(cat, BD_ERR_PASSPHRASE, "wrong recovery key");
    bd_catalog_set_key(cat, key);
    crypto_wipe(key, sizeof(key));
    return BD_OK;
}

/* ---- A change of keys taken back ------------------------------------------ *
 * Setting or changing the passphrase, making a recovery key and encrypting
 * the catalog file or not each change several things at once: the wrapped
 * keys ("key_block", "recovery_block"), the revision from which a copy of
 * the database has each ("passphrase_rev", "recovery_key_rev"), whether the
 * file is encrypted ("encrypt_catalog"), the recovery key kept in an
 * encrypted file ("recovery_key_kept"), and the master key in memory. A
 * snapshot keeps them all, so a change whose save fails can be taken back
 * whole. */

static const char *const KEY_SETTINGS[] = {"key_block", "recovery_block", "passphrase_rev", "recovery_key_rev", "encrypt_catalog",
                                            "recovery_key_kept", "recovery_key_unshown", "passphrase_first_rev", "encrypt_catalog_rev"};
#define KEY_SETTINGS_N (sizeof(KEY_SETTINGS) / sizeof(KEY_SETTINGS[0]))

struct bd_keys_snapshot {
    char *value[KEY_SETTINGS_N]; /* NULL: the setting was not there */
    uint8_t key[32];
    int have_key;
};

void bd_catalog_keys_free(bd_keys_snapshot *snap)
{
    if (!snap) return;
    for (size_t i = 0; i < KEY_SETTINGS_N; i++)
        if (snap->value[i]) {
            crypto_wipe(snap->value[i], strlen(snap->value[i]));
            free(snap->value[i]);
        }
    crypto_wipe(snap, sizeof(*snap));
    free(snap);
}

bd_keys_snapshot *bd_catalog_keys_snapshot(bd_catalog *cat)
{
    if (!cat || !cat->db) return NULL;
    bd_keys_snapshot *snap = calloc(1, sizeof(*snap));
    if (!snap) {
        bd_fail(cat, BD_ERR_NOMEM, "out of memory");
        return NULL;
    }
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT value FROM settings WHERE key=?", -1, &q, NULL) != SQLITE_OK) {
        free(snap);
        bd_fail_db(cat, "read the keys");
        return NULL;
    }
    int failed = 0;
    for (size_t i = 0; i < KEY_SETTINGS_N && !failed; i++) {
        sqlite3_reset(q);
        sqlite3_bind_text(q, 1, KEY_SETTINGS[i], -1, SQLITE_STATIC);
        int rc = sqlite3_step(q);
        if (rc == SQLITE_ROW) {
            const char *v = (const char *)sqlite3_column_text(q, 0);
            if (!(snap->value[i] = bd_strdup(v ? v : ""))) failed = 2;
        } else if (rc != SQLITE_DONE) {
            failed = 1;
        }
    }
    sqlite3_finalize(q);
    if (failed) {
        bd_catalog_keys_free(snap);
        if (failed == 2) bd_fail(cat, BD_ERR_NOMEM, "out of memory");
        else bd_fail_db(cat, "read the keys");
        return NULL;
    }
    memcpy(snap->key, cat->key, sizeof(snap->key));
    snap->have_key = cat->have_key;
    return snap;
}

bd_status bd_catalog_keys_restore(bd_catalog *cat, const bd_keys_snapshot *snap)
{
    if (!cat || !cat->db || !snap) return BD_ERR_INVALID;
    /* All of them or none: a savepoint, which also works inside a
     * transaction someone else has open. */
    if (bd_exec(cat, "SAVEPOINT keys_restore") != 0) return bd_fail_db(cat, "put the keys back");
    sqlite3_stmt *set = NULL, *del = NULL;
    int ok = sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO settings(key, value) VALUES(?,?)", -1, &set, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key=?", -1, &del, NULL) == SQLITE_OK;
    for (size_t i = 0; i < KEY_SETTINGS_N && ok; i++) {
        sqlite3_stmt *q = snap->value[i] ? set : del;
        sqlite3_reset(q);
        sqlite3_bind_text(q, 1, KEY_SETTINGS[i], -1, SQLITE_STATIC);
        if (snap->value[i]) sqlite3_bind_text(q, 2, snap->value[i], -1, SQLITE_STATIC);
        ok = sqlite3_step(q) == SQLITE_DONE;
    }
    sqlite3_finalize(set);
    sqlite3_finalize(del);
    if (ok && bd_exec(cat, "RELEASE keys_restore") != 0) ok = 0;
    if (!ok) {
        bd_status s = bd_fail_db(cat, "put the keys back");
        bd_exec(cat, "ROLLBACK TO keys_restore");
        bd_exec(cat, "RELEASE keys_restore");
        return s;
    }
    /* Only once the settings are back: the key in memory goes with them. */
    if (snap->have_key) bd_catalog_set_key(cat, snap->key);
    else bd_catalog_lock_key(cat);
    return BD_OK;
}
