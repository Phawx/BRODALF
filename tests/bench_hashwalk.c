/* How fast src/hashfast.c and src/walk.c are here, beside what they stand in
 * for. Run by hand:
 *   bench_hashwalk hash [MB]        hashing from memory
 *   bench_hashwalk file <file>      a file read and hashed, block by block
 *   bench_hashwalk walk <folder>    every way of walking the folder
 *   bench_hashwalk once <folder> <threads, or old>   one walk, for a disk
 *                                   just plugged in
 *   bench_hashwalk make <folder> <files>   a tree to walk: 40 files a folder */
#include "hashfast.h"
#include "platform.h"
#include "walk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
static double now(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}
static double cpu(void)
{
    FILETIME a, b, k, u;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    return ((double)(((uint64_t)k.dwHighDateTime << 32) | k.dwLowDateTime) + (double)(((uint64_t)u.dwHighDateTime << 32) | u.dwLowDateTime)) * 1e-7;
}
#else
#include <time.h>
#include <sys/resource.h>
static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static double cpu(void)
{
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (double)(r.ru_utime.tv_sec + r.ru_stime.tv_sec) + (double)(r.ru_utime.tv_usec + r.ru_stime.tv_usec) * 1e-6;
}
#endif

static volatile uint8_t keep;

/* The best of a few runs of one hash of n bytes, in seconds. */
static double best_of(bd_hash_pool *p, const uint8_t *d, size_t n, size_t block, int rounds)
{
    double best = 1e9;
    for (int r = 0; r < 9; r++) {
        double t = now();
        for (int i = 0; i < rounds; i++) {
            blake3_hasher h;
            uint8_t out[32];
            blake3_hasher_init(&h);
            for (size_t at = 0; at < n; at += block) {
                size_t k = n - at < block ? n - at : block;
                if (p) bd_hash_pool_update(p, &h, d + at, k);
                else blake3_hasher_update(&h, d + at, k);
            }
            blake3_hasher_finalize(&h, out, 32);
            keep = out[0];
        }
        t = (now() - t) / rounds;
        if (t < best) best = t;
    }
    return best;
}

static int hash(size_t mb)
{
    size_t cap = mb << 20;
    uint8_t *d = malloc(cap);
    if (!d) return 1;
    for (size_t i = 0; i < cap; i++) d[i] = (uint8_t)(i * 7 + (i >> 9));
    printf("processors: %d\n\none buffer at a time\n%10s %10s %8s", bd_cpu_count(), "bytes", "1 thread", "GB/s");
    int threads[] = {2, 3, 4, 8};
    int kinds = 0;
    bd_hash_pool *p[4];
    for (int i = 0; i < 4; i++) {
        if (i && threads[i] > bd_cpu_count() && threads[i] > 4) break;
        p[kinds++] = bd_hash_pool_new(threads[i]);
        printf("   x%d gain", threads[i]);
    }
    printf("\n");
    for (size_t n = 1024; n <= cap; n *= n < 65536 ? 2 : 4) {
        int rounds = (int)(3000000 / n) + 1;
        double one = best_of(NULL, d, n, n, rounds);
        printf("%10zu %7.0f ns %8.2f", n, one * 1e9, (double)n / one / 1e9);
        for (int i = 0; i < kinds; i++) printf("  %8.2f", one / best_of(p[i], d, n, n, rounds));
        printf("\n");
    }
    printf("\n%zu MB as a stream, GB/s, by block\n", mb);
    for (size_t b = 65536; b <= ((size_t)16 << 20); b *= 4) {
        printf("%10zu %19.2f", b, (double)cap / best_of(NULL, d, cap, b, 1) / 1e9);
        for (int i = 0; i < kinds; i++) printf("  %8.2f", (double)cap / best_of(p[i], d, cap, b, 1) / 1e9);
        printf("\n");
    }
    for (int i = 0; i < kinds; i++) bd_hash_pool_free(p[i]);
    printf("\nsmall files, ns a file: one by one, 32 at once\n");
    enum { FILES = 2048 };
    static const void *in[FILES];
    static size_t len[FILES];
    static uint8_t out[FILES][32];
    static const size_t sizes[] = {500, 1024, 1500, 2048, 3000, 4096, 6000, 8192, 12000, 16384};
    for (size_t s = 0; s <= sizeof(sizes) / sizeof(sizes[0]); s++) {
        size_t all = 0;
        for (int i = 0; i < FILES; i++) {
            len[i] = s < sizeof(sizes) / sizeof(sizes[0]) ? sizes[s] : (size_t)((i * 7919u) % 16384u);
            in[i] = d + all % (cap / 2);
            all += len[i];
        }
        double a = 1e9, b = 1e9;
        for (int r = 0; r < 9; r++) {
            double t = now();
            for (int i = 0; i < FILES; i++) bd_hashfast(NULL, in[i], len[i], out[i]);
            if ((t = now() - t) < a) a = t;
            t = now();
            for (int i = 0; i < FILES; i += 32) bd_hashfast_many(in + i, len + i, 32, out + i);
            if ((t = now() - t) < b) b = t;
        }
        if (s < sizeof(sizes) / sizeof(sizes[0])) printf("%10zu", len[0]);
        else printf("%10s", "0-16383");
        printf(" %8.0f %8.0f  x%.2f\n", a / FILES * 1e9, b / FILES * 1e9, a / b);
    }
    free(d);
    return 0;
}

/* One thread reads into two buffers in turn, one hashes. */
typedef struct {
    FILE *f;
    uint8_t *buf[2];
    size_t len[2], block;
    int full[2], end;
    bd_mutex *m;
    bd_cond *c;
} reader;

static void read_on(void *arg)
{
    reader *r = arg;
    for (int i = 0;; i ^= 1) {
        bd_mutex_lock(r->m);
        while (r->full[i]) bd_cond_wait(r->c, r->m);
        bd_mutex_unlock(r->m);
        size_t n = fread(r->buf[i], 1, r->block, r->f);
        bd_mutex_lock(r->m);
        r->len[i] = n;
        r->full[i] = 1;
        bd_cond_broadcast(r->c);
        bd_mutex_unlock(r->m);
        if (!n) return;
    }
}

static double file_once(const char *path, bd_hash_pool *p, size_t block, int ahead)
{
    double t = now();
    reader r = {0};
    r.f = bd_fopen(path, "rb");
    if (!r.f) return -1;
    setvbuf(r.f, NULL, _IONBF, 0);
    r.block = block;
    r.buf[0] = malloc(block);
    r.buf[1] = malloc(block);
    blake3_hasher h;
    uint8_t out[32];
    double total = 0;
    blake3_hasher_init(&h);
    if (!ahead) {
        for (size_t n; (n = fread(r.buf[0], 1, block, r.f)) > 0; total += (double)n) bd_hash_pool_update(p, &h, r.buf[0], n);
    } else {
        r.m = bd_mutex_new();
        r.c = bd_cond_new();
        bd_thread *th = bd_thread_start(read_on, &r);
        for (int i = 0;; i ^= 1) {
            bd_mutex_lock(r.m);
            while (!r.full[i]) bd_cond_wait(r.c, r.m);
            bd_mutex_unlock(r.m);
            if (!r.len[i]) break;
            bd_hash_pool_update(p, &h, r.buf[i], r.len[i]);
            total += (double)r.len[i];
            bd_mutex_lock(r.m);
            r.full[i] = 0;
            bd_cond_broadcast(r.c);
            bd_mutex_unlock(r.m);
        }
        bd_thread_join(th);
        bd_cond_free(r.c);
        bd_mutex_free(r.m);
    }
    blake3_hasher_finalize(&h, out, 32);
    keep = out[0];
    free(r.buf[0]);
    free(r.buf[1]);
    fclose(r.f);
    return total / (now() - t) / 1e9;
}

static int file(const char *path)
{
    bd_hash_pool *p = bd_hash_pool_new(0);
    static const struct { const char *what; int pool, ahead; size_t block; } ways[] = {
        {"1 MiB blocks, one thread (as now)", 0, 0, 1 << 20},
        {"4 MiB blocks, pool", 1, 0, 4 << 20},
        {"8 MiB blocks, pool", 1, 0, 8 << 20},
        {"1 MiB blocks, read ahead, one thread", 0, 1, 1 << 20},
        {"4 MiB blocks, read ahead, pool", 1, 1, 4 << 20},
        {"8 MiB blocks, read ahead, pool", 1, 1, 8 << 20},
    };
    for (int cold = 0; cold < 2; cold++) {
        for (size_t w = 0; w < sizeof(ways) / sizeof(ways[0]); w++) {
            double best = 0;
            for (int r = 0; r < 3; r++) {
                if (cold) bd_drop_cached(path);
                double g = file_once(path, ways[w].pool ? p : NULL, ways[w].block, ways[w].ahead);
                if (g < 0) return 1;
                if (g > best) best = g;
            }
            printf("%-8s %-40s %6.2f GB/s\n", cold ? "dropped" : "cached", ways[w].what, best);
        }
    }
    bd_hash_pool_free(p);
    return 0;
}

static int make(const char *top, int files)
{
    char path[1024];
    for (int i = 0; i < files; i++) {
        int d = i / 40;
        if (i % 40 == 0) {
            snprintf(path, sizeof(path), "%s/a%02d/b%02d/folder %d", top, d / 400, d / 20 % 20, d);
            if (bd_mkdirs(path) != 0) return 1;
        }
        snprintf(path, sizeof(path), "%s/a%02d/b%02d/folder %d/Some file %d.txt", top, d / 400, d / 20 % 20, d, i);
        FILE *f = bd_fopen(path, "wb");
        if (!f) return 1;
        fprintf(f, "file %d\n", i);
        fclose(f);
    }
    return 0;
}

static long long count, bytes;
static int old_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    (void)ctx;
    (void)rel;
    count++;
    bytes += st->size;
    return 0;
}

static int new_cb(void *ctx, bd_walk_folder *f)
{
    (void)ctx;
    count += (long long)f->n;
    for (size_t i = 0; i < f->n; i++) bytes += f->e[i].st.size;
    return 0;
}

static int walk(const char *top)
{
    static const char *media[] = {"not known", "SSD", "hard disk", "FAT", "network"};
    printf("on: %s\n%-34s %8s %8s %9s\n", media[bd_walk_media_of(top)], "", "seconds", "cpu", "entries");
    for (int way = 0; way < 9; way++) {
        static const int threads[] = {-1, 1, 2, 3, 4, 6, 8, 16, 0};
        double best = 1e9, used = 0;
        for (int r = 0; r < 5; r++) {
            count = bytes = 0;
            double t = now(), c = cpu();
            if (threads[way] < 0) {
                bd_walk(top, old_cb, NULL, NULL);
            } else {
                bd_walk_opts o = {0};
                o.threads = threads[way];
                bd_walk_folders(top, &o, new_cb, NULL);
            }
            t = now() - t;
            c = cpu() - c;
            if (t < best) { best = t; used = c; }
        }
        char what[64];
        if (threads[way] < 0) snprintf(what, sizeof(what), "bd_walk (as now)");
        else if (threads[way]) snprintf(what, sizeof(what), "bd_walk_folders, %d thread(s)", threads[way]);
        else snprintf(what, sizeof(what), "bd_walk_folders, as many as fit");
        printf("%-34s %8.3f %8.3f %9lld\n", what, best, used, count);
        fflush(stdout);
    }
    return 0;
}

static int once(const char *top, const char *way)
{
    bd_walk_opts o = {0};
    o.threads = atoi(way);
    count = 0;
    double t = now(), c = cpu();
    if (o.threads) bd_walk_folders(top, &o, new_cb, NULL);
    else bd_walk(top, old_cb, NULL, NULL);
    printf("%s thread(s): %.3f s, cpu %.3f, %lld entries\n", way, now() - t, cpu() - c, count);
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 2 && strcmp(argv[1], "hash") == 0) return hash(argc > 2 ? (size_t)atoi(argv[2]) : 256);
    if (argc == 3 && strcmp(argv[1], "file") == 0) return file(argv[2]);
    if (argc == 3 && strcmp(argv[1], "walk") == 0) return walk(argv[2]);
    if (argc == 4 && strcmp(argv[1], "once") == 0) return once(argv[2], argv[3]);
    if (argc == 4 && strcmp(argv[1], "make") == 0) return make(argv[2], atoi(argv[3]));
    fprintf(stderr, "bench_hashwalk hash [MB] | file <file> | walk <folder> | once <folder> <threads> | make <folder> <files>\n");
    return 2;
}
