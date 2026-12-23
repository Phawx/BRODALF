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
 *   bench_copy ways DIR FILES BYTES   (Windows)
 *       ways to write many files so that they last
 *
 * Not a test: run by hand (docs/DESIGN.md, "Speed of backup, check and
 * restore"). */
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
#include <psapi.h>
#endif

static int64_t t0;

static void lap(const char *what, int64_t files, int64_t bytes)
{
    int64_t ms = bd_now_ms() - t0;
    if (ms < 1) ms = 1;
    printf("%-34s %8lld ms %9.0f files/s %8.1f MB/s\n", what, (long long)ms, (double)files * 1000 / (double)ms,
           (double)bytes / 1048576.0 * 1000 / (double)ms);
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

#ifdef _WIN32
typedef LONG(WINAPI *flush_ex_fn)(HANDLE, ULONG, PVOID, ULONG, void *);
typedef struct { long n, avg, group; int how; const char *dir; HANDLE *h; volatile LONG next; long from, to; int stage; flush_ex_fn fx; double ms[5]; } ways;
enum { HOW_NOW, HOW_KEEP, HOW_NB, HOW_WT, HOW_NONE, HOW_ONE };

static void way_name(ways *w, long i, const char *suffix, wchar_t **out)
{
    char *p = bd_sprintf("%s/d%05ld/file number %07ld.txt%s", w->dir, i / 50, i, suffix);
    *out = bd_wide_path(p);
    free(p);
}

static DWORD WINAPI way_thread(LPVOID arg)
{
    ways *w = arg;
    unsigned char *buf = VirtualAlloc(NULL, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    memset(buf, 'x', 1 << 20);
    for (;;) {
        long i = InterlockedIncrement(&w->next) - 1;
        if (i >= w->to) break;
        wchar_t *p;
        DWORD got;
        if (w->stage == 0) {
            way_name(w, i, ".brodalf-tmp", &p);
            DWORD fl = w->how == HOW_NB ? FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH : w->how == HOW_WT ? FILE_FLAG_WRITE_THROUGH : 0;
            HANDLE h = CreateFileW(p, GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_NEW, fl, NULL);
            if (h == INVALID_HANDLE_VALUE) { printf("create %lu\n", GetLastError()); exit(1); }
            DWORD size = (DWORD)size_of(i, w->avg), put = w->how == HOW_NB ? (size + 4095) / 4096 * 4096 : size;
            memcpy(buf, &i, sizeof(i));
            if (put && !WriteFile(h, buf, put, &got, NULL)) printf("write %lu\n", GetLastError());
            if (put != size) {
                FILE_END_OF_FILE_INFO e;
                e.EndOfFile.QuadPart = size;
                if (!SetFileInformationByHandle(h, FileEndOfFileInfo, &e, sizeof(e))) printf("eof %lu\n", GetLastError());
            }
            FILETIME ft = {0, 30000000};
            SetFileTime(h, NULL, NULL, &ft);
            if (w->how == HOW_NONE || w->how == HOW_NOW) { CloseHandle(h); h = NULL; }
            w->h[i] = h;
            free(p);
        } else if (w->stage == 1) {
            struct { void *s; ULONG_PTR i; } io;
            if (w->how == HOW_KEEP && w->fx(w->h[i], 2, NULL, 0, &io) < 0) printf("flush\n");
        } else if (w->stage == 2) {
            way_name(w, i, "", &p);
            size_t len = wcslen(p), size = sizeof(FILE_RENAME_INFO) + len * 2;
            FILE_RENAME_INFO *ri = calloc(1, size);
            ri->FileNameLength = (DWORD)(len * 2);
            memcpy(ri->FileName, p, len * 2);
            if (!SetFileInformationByHandle(w->h[i], FileRenameInfo, ri, (DWORD)size)) printf("rename %lu\n", GetLastError());
            free(ri);
            free(p);
        } else {
            CloseHandle(w->h[i]);
        }
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    return 0;
}

static double now_ms(void)
{
    LARGE_INTEGER a, f;
    QueryPerformanceCounter(&a);
    QueryPerformanceFrequency(&f);
    return (double)a.QuadPart * 1000 / (double)f.QuadPart;
}

static void stage(ways *w, int s, int threads)
{
    HANDLE t[64];
    double at = now_ms();
    w->stage = s;
    w->next = w->from;
    for (int i = 0; i < threads; i++) t[i] = CreateThread(NULL, 0, way_thread, w, 0, NULL);
    WaitForMultipleObjects((DWORD)threads, t, TRUE, INFINITE);
    for (int i = 0; i < threads; i++) CloseHandle(t[i]);
    w->ms[s] += now_ms() - at;
}

static int ways_run(char **a)
{
    static const char *const names[] = {"as now", "kept open, light flush", "unbuffered", "written through", "no flush", "?"};
    static const int hows[][3] = {{HOW_NONE, 1, 4096}, {HOW_NONE, 4, 4096}, {HOW_NONE, 8, 4096}, {HOW_NOW, 1, 256}, {HOW_NOW, 1, 4096},
                                  {HOW_KEEP, 1, 256},  {HOW_KEEP, 4, 4096}, {HOW_KEEP, 8, 4096},
                                  {HOW_KEEP, 16, 4096}, {HOW_NB, 1, 4096}, {HOW_NB, 4, 4096}, {HOW_NB, 8, 4096}, {HOW_NB, 16, 4096}, {HOW_NB, 32, 4096},
                                  {HOW_WT, 8, 4096}};
    long n = atol(a[1]);
    for (size_t k = 0; k < sizeof(hows) / sizeof(hows[0]); k++) {
        ways w;
        memset(&w, 0, sizeof(w));
        w.dir = bd_sprintf("%s/w%02d", a[0], (int)k);
        w.n = n;
        w.avg = atol(a[2]);
        w.how = hows[k][0];
        w.h = calloc((size_t)n, sizeof(HANDLE));
        w.fx = (flush_ex_fn)(void (*)(void))GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtFlushBuffersFileEx");
        for (long i = 0; i < n; i += 50) {
            char *p = bd_sprintf("%s/d%05ld", w.dir, i / 50);
            bd_mkdirs(p);
            free(p);
        }
        double at = now_ms();
        for (w.from = 0; w.from < n; w.from = w.to) {
            w.to = w.from + hows[k][2] < n ? w.from + hows[k][2] : n;
            stage(&w, 0, hows[k][1]);
            if (w.how == HOW_NONE) continue;
            if (w.how == HOW_NOW) {
                size_t m = (size_t)(w.to - w.from);
                char **from = calloc(m, sizeof(char *)), **to = calloc(m, sizeof(char *));
                int *r = calloc(m, sizeof(int)), *e = calloc(m, sizeof(int));
                for (size_t i = 0; i < m; i++) {
                    to[i] = bd_sprintf("%s/d%05ld/file number %07ld.txt", w.dir, (w.from + (long)i) / 50, w.from + (long)i);
                    from[i] = bd_sprintf("%s.brodalf-tmp", to[i]);
                }
                double s = now_ms();
                if (bd_settle_files(from, to, m, r, e)) printf("settle\n");
                w.ms[1] += now_ms() - s;
                continue;
            }
            stage(&w, 1, hows[k][1]);
            double s = now_ms();
            if (!FlushFileBuffers(w.h[w.to - 1])) printf("flush %lu\n", GetLastError());
            w.ms[4] += now_ms() - s;
            stage(&w, 2, hows[k][1] > 4 ? 4 : hows[k][1]);
            s = now_ms();
            if (!FlushFileBuffers(w.h[w.to - 1])) printf("flush %lu\n", GetLastError());
            w.ms[4] += now_ms() - s;
            stage(&w, 3, hows[k][1] > 4 ? 4 : hows[k][1]);
        }
        double all = now_ms() - at;
        printf("%-24s %2d threads, groups of %4d: %7.0f ms %7.0f files/s | write %.0f flush each %.0f rename %.0f close %.0f flush all %.0f\n",
               names[w.how], hows[k][1], hows[k][2], all, (double)n * 1000 / all, w.ms[0], w.ms[1], w.ms[2], w.ms[3], w.ms[4]);
        fflush(stdout);
        Sleep(1500);
    }
    return 0;
}
#endif

int main(int argc, char **argv)
{
    prof_start();
    if (argc == 8 && !strcmp(argv[1], "run")) return run(argv + 2);
    if (argc == 5 && !strcmp(argv[1], "loop")) return loop(argv + 2);
#ifdef _WIN32
    if (argc == 5 && !strcmp(argv[1], "ways")) return ways_run(argv + 2);
#endif
    puts("bench_copy run SRC DRIVE DEST FILES BYTES BIGMB\nbench_copy loop SRC DST THREADS");
    return 2;
}
