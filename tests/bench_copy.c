/* How fast a backup, a check and a restore are, on folders given, so that a
 * real drive can be measured, and against a plain copy that promises
 * nothing.
 *
 *   bench_copy run SRC DRIVE DEST FILES BYTES BIGMB
 *       makes FILES files of BYTES on average and BIGMB MB in files of
 *       256 MB in SRC (unless they are there), then: scan, back up to
 *       DRIVE, check, restore to DEST. What the system cached of SRC is
 *       dropped before the backup, of DRIVE before the check (BRODALF does)
 *       and before the restore.
 *   bench_copy loop SRC DST THREADS
 *       a plain copy loop, no flush but one of the system's own at the end
 *   bench_copy settle DIR FILES BYTES THREADS GROUP
 *       files written, flushed and named as a backup does it
 *
 * Not a test: run by hand (docs/DESIGN.md, "Speed"). */
#include "brodalf.h"
#include "internal.h"
#include "prof.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/resource.h>
#include <unistd.h>
#else
#include <windows.h>
#include <winioctl.h>
#include <psapi.h>
#endif

static int64_t t0;

/* Windows, as administrator: what the drives named in BENCH_IO ("CD") wrote
 * and read since the last lap. */
static void drives_io(int say)
{
#ifdef _WIN32
    static int64_t was[26][4];
    const char *l = getenv("BENCH_IO");
    for (; l && *l; l++) {
        char vol[] = "\\\\.\\C:";
        DISK_PERFORMANCE p;
        DWORD k;
        vol[4] = *l;
        HANDLE h = CreateFileA(vol, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        if (DeviceIoControl(h, IOCTL_DISK_PERFORMANCE, NULL, 0, &p, sizeof(p), &k, NULL)) {
            int64_t now[4] = {p.WriteCount, p.BytesWritten.QuadPart, p.ReadCount, p.BytesRead.QuadPart}, *w = was[(*l - 'A') & 31];
            if (say) printf("    %c: %lld writes, %.0f MB; %lld reads, %.0f MB\n", *l, (long long)(uint32_t)(now[0] - w[0]), (double)(now[1] - w[1]) / 1048576.0,
                            (long long)(uint32_t)(now[2] - w[2]), (double)(now[3] - w[3]) / 1048576.0);
            memcpy(w, now, sizeof(now));
        }
        CloseHandle(h);
    }
#else
    (void)say;
#endif
}

static void lap(const char *what, int64_t files, int64_t bytes)
{
    int64_t ms = bd_now_ms() - t0;
    if (ms < 1) ms = 1;
    printf("%-34s %8lld ms %9.0f files/s %8.1f MB/s\n", what, (long long)ms, (double)files * 1000 / (double)ms,
           (double)bytes / 1048576.0 * 1000 / (double)ms);
    drives_io(1);
    fflush(stdout);
    prof_phase(what);
    t0 = bd_now_ms();
}

static void say(void *ctx, const char *msg)
{
    (void)ctx;
    printf("    %s\n", msg);
}

static void ok(bd_status s, const char *what, bd_catalog *cat)
{
    if (s == BD_OK) return;
    printf("%s failed: %s\n", what, cat ? bd_catalog_error(cat) : bd_open_error());
    exit(1);
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

static long peak_mb(void)
{
#ifndef _WIN32
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    return u.ru_maxrss / 1024;
#else
    PROCESS_MEMORY_COUNTERS m;
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m))) return 0;
    return (long)(m.PeakWorkingSetSize / 1048576);
#endif
}

static const int SHARE[8] = {2, 5, 10, 20, 50, 100, 200, 413}; /* hundredths of the average */

static int64_t size_of(long i, long avg) { return (int64_t)avg * SHARE[(i * 5) % 8] / 100; }

static void fill(uint64_t *b, size_t words, uint64_t *x)
{
    for (size_t j = 0; j < words; j++) {
        *x ^= *x << 13;
        *x ^= *x >> 7;
        *x ^= *x << 17;
        b[j] = *x;
    }
}

static void make(const char *src, long n, long avg, long big_mb, int64_t *bytes, int64_t *big)
{
    bd_stat_t st;
    int there = bd_stat(src, &st) == 0;
    uint64_t *buf = malloc(4 << 20), x = 0x9E3779B97F4A7C15ull;
    char *p;
    *bytes = *big = 0;
    for (long i = 0; i < n; i++) {
        int64_t size = size_of(i, avg);
        *bytes += size;
        if (there) continue;
        if (i % 50 == 0) {
            p = bd_sprintf("%s/small/d%03ld/e%03ld", src, i / 5000, i / 50 % 100);
            bd_mkdirs(p);
            free(p);
        }
        p = bd_sprintf("%s/small/d%03ld/e%03ld/file number %07ld.txt", src, i / 5000, i / 50 % 100, i);
        FILE *f = bd_fopen(p, "wb");
        fill(buf, (size_t)(size + 7) / 8, &x);
        if (!f || fwrite(buf, 1, (size_t)size, f) != (size_t)size || fclose(f) != 0) { printf("cannot write %s\n", p); exit(1); }
        free(p);
    }
    for (long i = 0; i * 256 < big_mb; i++) {
        long mb = big_mb - i * 256 > 256 ? 256 : big_mb - i * 256;
        *big += (int64_t)mb << 20;
        if (there) continue;
        p = bd_sprintf("%s/big", src);
        bd_mkdirs(p);
        free(p);
        p = bd_sprintf("%s/big/big%02ld.bin", src, i);
        FILE *f = bd_fopen(p, "wb");
        for (long k = 0; k < mb; k += 4) {
            fill(buf, 4 << 17, &x);
            if (!f || fwrite(buf, 1, 4 << 20, f) != 4 << 20) { printf("cannot write %s\n", p); exit(1); }
        }
        fclose(f);
        free(p);
    }
    free(buf);
}

typedef struct { char **v; size_t n, cap; const char *root; int files_only; } list;

static int note(void *ctx, const char *rel, const bd_stat_t *st)
{
    list *l = ctx;
    if (l->files_only && !st->is_file) return 0;
    if (l->n == l->cap) l->v = realloc(l->v, (l->cap = l->cap ? l->cap * 2 : 1024) * sizeof(char *));
    l->v[l->n++] = bd_strdup(rel);
    return 0;
}

static void drop(const char *root)
{
#ifndef _WIN32
    sync();
#endif
    list l = {0};
    l.files_only = 1;
    bd_walk(root, note, NULL, &l);
    for (size_t i = 0; i < l.n; i++) {
        char *p = bd_path_join(root, l.v[i]);
        bd_drop_cached(p);
        free(p);
        free(l.v[i]);
    }
    free(l.v);
}

static int knob(const char *name);

static int run(char **a)
{
    const char *src = a[0], *drive = a[1], *dest = a[2];
    long n = atol(a[3]), avg = atol(a[4]), mb = atol(a[5]);
    int64_t bytes, big;
    bd_test_hw_read = no_disk_known;
    make(src, n, avg, mb, &bytes, &big);
    int64_t files = n + (mb + 255) / 256;
    bytes += big;
    char *db = bd_sprintf("%s.brodalf", src);
    bd_catalog *cat;
    bd_remove(db);
    ok(bd_catalog_create(db, &cat), "create", NULL);
    if (getenv("BENCH_LOW")) bd_option_set(cat, "low_priority", knob("BENCH_LOW"));
    int64_t root, d;
    ok(bd_source_add(cat, src, &root), "root", cat);
    bd_scan_stats ss;
    t0 = bd_now_ms();
    ok(bd_scan(cat, &ss, say, NULL), "scan", cat);
    lap("first scan", files, bytes);
    bd_mkdirs(drive);
    ok(bd_media_init(cat, drive, "Bench", 0, &d), "drive", cat);
    if (!getenv("BENCH_WARM")) drop(src);
    prof_phase("");
    drives_io(0);
    bd_backup_stats bs;
    t0 = bd_now_ms();
    ok(bd_backup(cat, d, 0, &bs, say, NULL), "backup", cat);
    lap("back up", files, bytes);
    if (bs.files_copied != files || bs.files_failed) printf("  copied %lld, failed %lld\n", (long long)bs.files_copied, (long long)bs.files_failed);
    t0 = bd_now_ms();
    bd_check_stats cs;
    ok(bd_media_check(cat, d, &cs, say, NULL), "check", cat);
    lap("check", files, bytes);
    if (cs.ok != files) printf("  ok %lld\n", (long long)cs.ok);
    drop(drive);
    prof_phase("");
    drives_io(0);
    bd_restore_stats rs;
    t0 = bd_now_ms();
    ok(bd_restore(cat, root, "", dest, &rs, say, NULL), "restore", cat);
    lap("restore", files, bytes);
    if (rs.files_restored != files || rs.files_failed) printf("  restored %lld, failed %lld\n", (long long)rs.files_restored, (long long)rs.files_failed);
    ok(bd_catalog_save(cat), "save", cat);
    bd_catalog_close(cat);
    printf("most memory used: %ld MB\n", peak_mb());
    return 0;
}

typedef struct { const char *src, *dst; list *l; volatile long next; bd_mutex *m; int64_t bytes; } loop_ctx;

static void loop_thread(void *arg)
{
    loop_ctx *c = arg;
    char *buf = malloc(1 << 20);
    for (;;) {
        bd_mutex_lock(c->m);
        size_t i = (size_t)c->next++;
        bd_mutex_unlock(c->m);
        if (i >= c->l->n) break;
        char *a = bd_path_join(c->src, c->l->v[i]), *b = bd_path_join(c->dst, c->l->v[i]);
        FILE *in = bd_fopen(a, "rb"), *out = in ? bd_fopen(b, "wb") : NULL;
        if (out) {
            setvbuf(in, NULL, _IONBF, 0);
            setvbuf(out, NULL, _IONBF, 0);
            size_t k;
            while ((k = fread(buf, 1, 1 << 20, in)) > 0) {
                fwrite(buf, 1, k, out);
                bd_mutex_lock(c->m);
                c->bytes += (int64_t)k;
                bd_mutex_unlock(c->m);
            }
            fclose(out);
        }
        if (in) fclose(in);
        free(a);
        free(b);
    }
    free(buf);
}

static int loop(char **a)
{
    int threads = atoi(a[2]);
    if (!getenv("BENCH_WARM")) drop(a[0]);
    list l = {0};
    t0 = bd_now_ms();
    bd_walk(a[0], note, NULL, &l);
    list files = {0};
    bd_mkdirs(a[1]);
    for (size_t i = 0; i < l.n; i++) {
        char *p = bd_path_join(a[0], l.v[i]), *q = bd_path_join(a[1], l.v[i]);
        bd_stat_t st;
        if (bd_stat(p, &st) == 0 && st.is_dir) bd_mkdirs(q);
        else {
            if (files.n == files.cap) files.v = realloc(files.v, (files.cap = files.cap ? files.cap * 2 : 1024) * sizeof(char *));
            files.v[files.n++] = l.v[i];
        }
        free(p);
        free(q);
    }
    loop_ctx c = {a[0], a[1], &files, 0, bd_mutex_new(), 0};
    bd_thread *t[64];
    for (int i = 0; i < threads; i++) t[i] = bd_thread_start(loop_thread, &c);
    for (int i = 0; i < threads; i++) bd_thread_join(t[i]);
    char what[64];
    snprintf(what, sizeof(what), "plain copy, %d threads", threads);
#ifndef _WIN32
    int64_t was = t0;
    lap(what, (int64_t)files.n, c.bytes);
    t0 = was;
    sync();
    lap("  and sync", (int64_t)files.n, c.bytes);
#else
    lap(what, (int64_t)files.n, c.bytes);
#endif
    return 0;
}

/* bench_copy settle DIR FILES BYTES THREADS GROUP: files made, flushed and
 * named as a backup does it, without the backup. */
typedef struct { bd_settle_item *v; bd_new_file *f; const char *dir; long avg, from, to, next; bd_mutex *m; void *data; } settle_ctx;

static void settle_thread(void *arg)
{
    settle_ctx *c = arg;
    for (;;) {
        bd_mutex_lock(c->m);
        long i = c->next;
        c->next += 8;
        bd_mutex_unlock(c->m);
        if (i >= c->to) break;
        for (long k = i; k < i + 8 && k < c->to; k++) {
            int e = bd_write_new(c->v[k - c->from].from, c->data, (size_t)size_of(k, c->avg), 1600000000000000000LL, 0, BD_NEW_KEEP, &c->f[k - c->from]);
            if (e) printf("write: %d\n", e);
        }
    }
}

static int settle(char **a)
{
    long n = atol(a[1]), avg = atol(a[2]), group = atol(a[4]);
    int threads = atoi(a[3]);
    settle_ctx c = {0};
    c.dir = a[0];
    c.avg = avg;
    c.m = bd_mutex_new();
    c.data = malloc((size_t)avg * 5);
    memset(c.data, 'x', (size_t)avg * 5);
    c.v = calloc((size_t)group, sizeof(*c.v));
    c.f = calloc((size_t)group, sizeof(*c.f));
    for (long i = 0; i < n; i += 50) {
        char *p = bd_sprintf("%s/d%05ld", a[0], i / 50);
        bd_mkdirs(p);
        free(p);
    }
    bd_settler *s = bd_settler_open(a[0]);
    int64_t w = 0, f = 0;
    for (c.from = 0; c.from < n; c.from = c.to) {
        c.to = c.from + group < n ? c.from + group : n;
        c.next = c.from;
        for (long k = c.from; k < c.to; k++) {
            bd_settle_item *t = &c.v[k - c.from];
            memset(t, 0, sizeof(*t));
            t->to = bd_sprintf("%s/d%05ld/file number %07ld.txt", a[0], k / 50, k);
            t->from = bd_sprintf("%s.brodalf-tmp", t->to);
            t->file = &c.f[k - c.from];
        }
        int64_t at = bd_now_ms();
        bd_thread *t[32];
        for (int i = 0; i < threads; i++) t[i] = bd_thread_start(settle_thread, &c);
        for (int i = 0; i < threads; i++) bd_thread_join(t[i]);
        w += bd_now_ms() - at;
        at = bd_now_ms();
        bd_settle_new(s, c.v, (size_t)(c.to - c.from), 0);
        f += bd_now_ms() - at;
        for (long k = 0; k < c.to - c.from; k++) {
            if (c.v[k].result) printf("result %d\n", c.v[k].result);
            free(c.v[k].from);
            free(c.v[k].to);
        }
    }
    printf("%d writers, groups of %4ld: %6.0f files/s (write %lld ms, flush and name %lld ms)\n", threads, group,
           (double)n * 1000 / (double)(w + f + 1), (long long)w, (long long)f);
    return 0;
}

static int knob(const char *name)
{
    const char *v = getenv(name);
    return v ? atoi(v) : 0;
}

int main(int argc, char **argv)
{
    prof_start();
#ifdef _WIN32
    {
        extern int bd_test_low_mode;
        bd_test_low_mode = knob("BENCH_LOWMODE");
    }
#endif
    bd_test_writers = knob("BENCH_WRITERS");
    bd_test_readers = knob("BENCH_READERS");
    bd_test_group_files = knob("BENCH_GROUP");
    if (argc == 8 && !strcmp(argv[1], "run")) return run(argv + 2);
    if (argc == 5 && !strcmp(argv[1], "loop")) return loop(argv + 2);
    if (argc == 7 && !strcmp(argv[1], "settle")) return settle(argv + 2);
    puts("bench_copy run SRC DRIVE DEST FILES BYTES BIGMB\nbench_copy loop SRC DST THREADS");
    return 2;
}
