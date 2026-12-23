/* Loaded with LD_PRELOAD into brodalf-cli-cut (Linux), for r3_m3_cuts.py:
 * the power goes at the CUT_AT'th write, flush, shortening or removal of the
 * database (CUT_DB) or its log. Of the 4 KB blocks written to either since
 * its last flush each is lost with a chance of CUT_LOSS in 100, whatever was
 * written after it, as a disk and a system that write in any order leave
 * them; a log removed since may be there again. CUT_SEED: the dice.
 * CUT_SAY=<file>: how many there were, or where it was cut. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    int file;       /* 1 the database, 2 its log */
    long long at;
    int had;        /* bytes there were, */
    char was[4096]; /* and which */
} block;
static block *g_v;
static size_t g_n, g_cap;
static long g_ops;
static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static char g_kept[4200];

static void *real(const char *name) { return dlsym(RTLD_NEXT, name); }
static ssize_t put(int fd, const void *b, size_t n, off64_t at)
{
    return ((ssize_t(*)(int, const void *, size_t, off64_t))real("pwrite64"))(fd, b, n, at);
}
static int name_is(const char *p)
{
    const char *d = getenv("CUT_DB");
    size_t n = d ? strlen(d) : 0;
    if (!n || strncmp(p, d, n) != 0) return 0;
    return !p[n] ? 1 : !strcmp(p + n, "-wal") ? 2 : 0;
}
static int which(int fd)
{
    char l[64], p[4200];
    if (!getenv("CUT_DB")) return 0;
    snprintf(l, sizeof(l), "/proc/self/fd/%d", fd);
    ssize_t k = readlink(l, p, sizeof(p) - 1);
    if (k < 0) return 0;
    p[k] = 0;
    return name_is(p);
}
static void say(const char *fmt, long a, long b, long c)
{
    const char *f = getenv("CUT_SAY");
    int fd = f ? ((int (*)(const char *, int, ...))real("open"))(f, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
    char line[200];
    int n = snprintf(line, sizeof(line), fmt, a, b, c);
    if (fd >= 0) put(fd, line, (size_t)n, 0), close(fd);
}
static void power_off(void)
{
    const char *d = getenv("CUT_DB"), *s = getenv("CUT_SEED"), *l = getenv("CUT_LOSS");
    unsigned seed = s ? (unsigned)atoi(s) : 1;
    int loss = l ? atoi(l) : 30, lost = 0, fd[3] = {-1, -1, -1};
    char w[4300];
    snprintf(w, sizeof(w), "%s-wal", d);
    int (*op)(const char *, int, ...) = (int (*)(const char *, int, ...))real("open");
    fd[1] = op(d, O_RDWR);
    fd[2] = op(w, O_RDWR);
    if (g_kept[0] && fd[2] < 0 && rand_r(&seed) % 2) rename(g_kept, w); /* its removal never reached the disk */
    for (size_t i = g_n; i--;) { /* newest first, so the oldest state wins */
        block *b = &g_v[i];
        struct stat st;
        if (fd[b->file] < 0 || (int)(rand_r(&seed) % 100) >= loss || fstat(fd[b->file], &st) != 0) continue;
        if (b->had > 0) put(fd[b->file], b->was, (size_t)b->had, b->at);
        char zero[4096] = {0};
        long long end = b->at + 4096 < st.st_size ? b->at + 4096 : st.st_size;
        if (end > b->at + b->had) put(fd[b->file], zero, (size_t)(end - b->at - b->had), b->at + b->had);
        lost++;
    }
    say("cut at %ld: %ld of %ld blocks lost\n", g_ops, lost, (long)g_n);
    kill(getpid(), SIGKILL);
    for (;;) pause();
}
static void one_op(void)
{
    const char *a = getenv("CUT_AT");
    g_ops++;
    if (a && atol(a) == g_ops) power_off();
}
static void remember(int file, int fd, long long at, size_t n)
{
    char l[64];
    snprintf(l, sizeof(l), "/proc/self/fd/%d", fd);
    int r = ((int (*)(const char *, int, ...))real("open"))(l, O_RDONLY);
    for (long long b = at / 4096 * 4096; b < at + (long long)n; b += 4096) {
        if (g_n == g_cap && !(g_v = realloc(g_v, (g_cap = g_cap ? g_cap * 2 : 1024) * sizeof(*g_v)))) abort();
        block *k = &g_v[g_n++];
        k->file = file;
        k->at = b;
        ssize_t got = pread(r, k->was, 4096, b);
        k->had = got < 0 ? 0 : (int)got;
    }
    close(r);
}
static void lasts(int file)
{
    size_t k = 0;
    for (size_t i = 0; i < g_n; i++)
        if (g_v[i].file != file) g_v[k++] = g_v[i];
    g_n = k;
}

static ssize_t do_write(int fd, const void *b, size_t n, off64_t at)
{
    int f = which(fd);
    if (!f) return put(fd, b, n, at);
    pthread_mutex_lock(&g_m);
    one_op();
    remember(f, fd, at, n);
    ssize_t r = put(fd, b, n, at);
    pthread_mutex_unlock(&g_m);
    return r;
}
ssize_t pwrite64(int fd, const void *b, size_t n, off64_t at) { return do_write(fd, b, n, at); }
ssize_t pwrite(int fd, const void *b, size_t n, off_t at) { return do_write(fd, b, n, at); }
static int do_flush(int fd, const char *name)
{
    int (*f)(int) = (int (*)(int))real(name), w = which(fd);
    if (!w) return f(fd);
    pthread_mutex_lock(&g_m);
    one_op();
    lasts(w);
    pthread_mutex_unlock(&g_m);
    return 0; /* what this file takes for flushed is; the disk below need not */
}
int fsync(int fd) { return do_flush(fd, "fsync"); }
int fdatasync(int fd) { return do_flush(fd, "fdatasync"); }
static int do_cut(int fd, off64_t n)
{
    int w = which(fd);
    int (*f)(int, off64_t) = (int (*)(int, off64_t))real("ftruncate64");
    if (!w) return f(fd, n);
    pthread_mutex_lock(&g_m);
    one_op();
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size > n) remember(w, fd, n, (size_t)(st.st_size - n));
    int r = f(fd, n);
    pthread_mutex_unlock(&g_m);
    return r;
}
int ftruncate(int fd, off_t n) { return do_cut(fd, n); }
int ftruncate64(int fd, off64_t n) { return do_cut(fd, n); }
int unlink(const char *p)
{
    if (name_is(p) != 2) return ((int (*)(const char *))real("unlink"))(p);
    pthread_mutex_lock(&g_m);
    one_op();
    snprintf(g_kept, sizeof(g_kept), "%s.kept", p);
    lasts(2);
    int r = rename(p, g_kept);
    pthread_mutex_unlock(&g_m);
    return r;
}
__attribute__((destructor)) static void over(void)
{
    if (getenv("CUT_DB")) say("%ld operations%.0ld%.0ld\n", g_ops, 0, 0);
}
