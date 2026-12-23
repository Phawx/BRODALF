/* How long scans take: the first of many small files, one with nothing
 * changed, and those with a little changed, renamed and deleted.
 *
 *   bench_scan FOLDER [files [bytes each [drives [scans]]]]
 *
 * The files are made in FOLDER/Root when they are not there (200,000 of 2,048
 * bytes, 40 to a folder) and left there, so that two builds can be compared
 * on the same ones; what a run changes it puts back. Drives: backed up to so
 * many first (folders in FOLDER), and the scans timed again after it. Scans:
 * no more than so many of each round (to look at one alone). Each
 * line says what a scan took, and what it found. Not a test: nothing is
 * checked but that. BENCH_WORKERS=n: hash on n threads; BENCH_COLD=1: the
 * files are not in the system's memory at the first scan; BENCH_WAIT=ms:
 * before each scan, for the system to write out what was changed before. */
#include "brodalf.h"
#include "internal.h"
#include "prof.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
static double peak_mb(void)
{
    PROCESS_MEMORY_COUNTERS m;
    m.cb = sizeof(m);
    return GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m)) ? (double)m.PeakWorkingSetSize / 1048576.0 : 0;
}
static int64_t cpu_ms(void)
{
    FILETIME a, b, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) return 0;
    return (int64_t)((((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000);
}
#else
#include <sys/resource.h>
static int64_t cpu_ms(void)
{
    struct rusage u;
    if (getrusage(RUSAGE_SELF, &u) != 0) return 0;
    return (int64_t)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}
static double peak_mb(void)
{
    struct rusage u;
    return getrusage(RUSAGE_SELF, &u) == 0 ? (double)u.ru_maxrss / 1024.0 : 0;
}
#endif

static char base[1024];
static long count = 200000, bytes_each = 2048, most = 1000, done;

static void die(const char *what, bd_catalog *cat)
{
    fprintf(stderr, "%s: %s\n", what, cat ? bd_catalog_error(cat) : bd_open_error());
    exit(1);
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

static void path_of(char *out, size_t cap, long i, int folder)
{
    long d = i / 40;
    int k = snprintf(out, cap, "%s/Root/part %02ld/set %03ld", base, d / 200, d % 200);
    if (!folder) snprintf(out + k, cap - (size_t)k, "/Picture %06ld.jpg", i);
}

static void write_one(long i, long salt)
{
    char p[1200];
    path_of(p, sizeof(p), i, 0);
    char *data = malloc((size_t)bytes_each + 64);
    if (!data) exit(1);
    int k = snprintf(data, 64, "file %ld as written the %ld. time ", i, salt);
    for (long b = k; b < bytes_each; b++) data[b] = (char)('a' + (b * 7 + i) % 26);
    FILE *f = bd_fopen(p, "wb");
    if (!f || fwrite(data, 1, (size_t)bytes_each, f) != (size_t)bytes_each) { fprintf(stderr, "cannot write %s\n", p); exit(1); }
    fclose(f);
    free(data);
}

static void timed(bd_catalog *cat, const char *what)
{
    bd_scan_stats s;
    if (done++ >= most) return;
    if (getenv("BENCH_WAIT")) bd_sleep_ms(atoi(getenv("BENCH_WAIT")));
    int64_t t = bd_now_ms(), c = cpu_ms();
    if (bd_scan(cat, &s, quiet, NULL) != BD_OK) die("scan", cat);
    t = bd_now_ms() - t;
    c = cpu_ms() - c;
    printf("%-34s %7lld ms, processor %6lld ms;  seen %lld, new %lld, changed %lld, moved %lld, deleted %lld, errors %lld; peak %.0f MB\n", what, (long long)t, (long long)c,
           (long long)s.files_seen, (long long)s.files_new, (long long)s.files_changed, (long long)s.files_moved,
           (long long)s.files_deleted, (long long)s.errors, peak_mb());
    fflush(stdout);
    prof_phase(what);
}

static void rounds(bd_catalog *cat, const char *when)
{
    char what[64], a[1200], b[1200];
    if (*when) done = 0;
    for (int i = 0; i < 3; i++) {
        snprintf(what, sizeof(what), "nothing changed%s", when);
        timed(cat, what);
    }
    if (most <= 4) return;
    /* never the same twice, not in the next run in the same folder either: the same bytes again are no edit */
    static long salt;
    salt = salt ? salt + 1 : (long)(bd_now_ms() % 1000000000);
    for (long i = 0; i < count; i += 100) write_one(i, salt);
    snprintf(what, sizeof(what), "1 in 100 edited%s", when);
    timed(cat, what);
    snprintf(a, sizeof(a), "%s/Root/part 00", base);
    snprintf(b, sizeof(b), "%s/Root/part 00 renamed", base);
    if (bd_rename_noreplace(a, b) != 0) { fprintf(stderr, "cannot rename %s\n", a); exit(1); }
    snprintf(what, sizeof(what), "a folder of %ld renamed%s", count < 8000 ? count : 8000, when);
    timed(cat, what);
    if (bd_rename_noreplace(b, a) != 0) exit(1);
    snprintf(what, sizeof(what), "and back%s", when);
    timed(cat, what);
    for (long i = 50; i < count; i += 100) {
        path_of(a, sizeof(a), i, 0);
        bd_remove(a);
    }
    snprintf(what, sizeof(what), "1 in 100 deleted%s", when);
    timed(cat, what);
    for (long i = 50; i < count; i += 100) write_one(i, 0);
    snprintf(what, sizeof(what), "and back again%s", when);
    timed(cat, what);
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "bench_scan FOLDER [files [bytes each [drives [scans]]]]\n"); return 2; }
    bd_test_hw_read = no_disk_known;
    snprintf(base, sizeof(base), "%s", argv[1]);
    if (argc > 2) count = atol(argv[2]);
    if (argc > 3) bytes_each = atol(argv[3]);
    if (bytes_each < 64) bytes_each = 64;
    int drives = argc > 4 ? atoi(argv[4]) : 0;
    if (argc > 5) most = atol(argv[5]);
    prof_start();
    char p[1200];
    bd_stat_t st;
    path_of(p, sizeof(p), count - 1, 0);
    if (bd_stat(p, &st) != 0) {
        for (long i = 0; i < count; i++) {
            if (i % 40 == 0) {
                path_of(p, sizeof(p), i, 1);
                bd_mkdirs(p);
            }
            write_one(i, 0);
        }
        printf("%ld files of %ld bytes made in %s/Root\n", count, bytes_each, base);
    }
    char id[37], db[1200];
    bd_uuid_v4(id);
    snprintf(db, sizeof(db), "%s/bench-%.8s.brodalf", base, id);
    bd_catalog *cat;
    if (bd_catalog_create(db, &cat) != BD_OK) die("create", NULL);
    int64_t src;
    snprintf(p, sizeof(p), "%s/Root", base);
    if (bd_source_add(cat, p, &src) != BD_OK) die("add", cat);
    if (getenv("BENCH_WORKERS")) bd_test_scan_workers = atoi(getenv("BENCH_WORKERS"));
    if (getenv("BENCH_COLD"))
        for (long i = 0; i < count; i++) {
            char one[1200];
            path_of(one, sizeof(one), i, 0);
            bd_drop_cached(one);
        }
    prof_phase("made ready");
    timed(cat, "first scan");
    rounds(cat, "");
    for (int d = 0; d < drives; d++) {
        int64_t m;
        char name[32];
        snprintf(name, sizeof(name), "Drive %d", d + 1);
        snprintf(p, sizeof(p), "%s/%.8s-drive%d", base, id, d + 1);
        bd_mkdirs(p);
        if (bd_media_init(cat, p, name, 0, &m) != BD_OK) die("drive", cat);
        bd_backup_stats bs;
        if (bd_backup(cat, m, 0, &bs, quiet, NULL) != BD_OK) die("back up", cat);
        printf("backed up to drive %d: %lld files\n", d + 1, (long long)bs.files_copied);
    }
    if (drives) rounds(cat, ", with copies");
    bd_catalog_close(cat);
    bd_remove(db);
    return 0;
}
