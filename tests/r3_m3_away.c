/* Loaded with LD_PRELOAD into brodalf-cli (Linux): the disk one folder is on
 * is pulled out and put back. AWAY_DIR=<folder>; at the AWAY_AT'th write or
 * flush of a file in it the disk goes, and AWAY_MS milliseconds later it is
 * there again (-1: never). While it is away nothing in the folder is there;
 * a file that was open when it went gives EIO for good, as a real one does.
 * AWAY_READS=1 counts readings too; each line of AWAY_AT (N,N,...) is one
 * more time. AWAY_SAY=<file>: a line is added for each time it went. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static long g_ops, g_next = -1;
static int g_times;            /* how often it went */
static long long g_back;       /* when it is there again; 0 it is */
static int g_opened[4096];     /* 1 + g_times when this file was opened; 0 not in the folder */

static long long now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000ll + t.tv_nsec / 1000000;
}
static void *real(const char *name) { return dlsym(RTLD_NEXT, name); }
static int in_dir(const char *p)
{
    const char *d = getenv("AWAY_DIR");
    size_t n = d ? strlen(d) : 0;
    return n && p && strncmp(p, d, n) == 0 && (p[n] == '/' || !p[n]);
}
static int away(void)
{
    if (g_back && now() >= g_back) g_back = 0;
    return g_back != 0;
}
/* The N of its next going. */
static long next_at(void)
{
    const char *a = getenv("AWAY_AT");
    for (int i = 0; a && i < g_times; i++) a = strchr(a, ',') ? strchr(a, ',') + 1 : NULL;
    return a ? atol(a) : 0;
}
static int path_away(const char *p)
{
    pthread_mutex_lock(&g_m);
    int r = in_dir(p) && away();
    pthread_mutex_unlock(&g_m);
    if (r) errno = ENOENT;
    return r;
}
static void opened(int fd, const char *p)
{
    if (fd >= 0 && fd < 4096) g_opened[fd] = in_dir(p) ? 1 + g_times : 0;
}
/* Something done with an open file; 1 when its disk is not there. */
static int use(int fd, int counts)
{
    if (fd < 0 || fd >= 4096 || !g_opened[fd]) return 0;
    pthread_mutex_lock(&g_m);
    if (g_next < 0) g_next = next_at();
    if (counts && g_next > 0 && ++g_ops == g_next) {
        const char *ms = getenv("AWAY_MS"), *say = getenv("AWAY_SAY");
        long long w = ms ? atoll(ms) : 1000;
        g_back = w < 0 ? 1ll << 60 : now() + w;
        g_times++;
        g_ops = 0;
        g_next = next_at();
        FILE *(*o)(const char *, const char *) = (FILE * (*)(const char *, const char *))real("fopen");
        FILE *f = say ? o(say, "a") : NULL;
        if (f) fprintf(f, "went\n"), fclose(f);
    }
    int r = g_opened[fd] != 1 + g_times;
    pthread_mutex_unlock(&g_m);
    if (r) errno = EIO;
    return r;
}

#define OPEN(name)                                                       \
    int name(const char *p, int flags, ...)                              \
    {                                                                    \
        va_list ap;                                                      \
        va_start(ap, flags);                                             \
        int mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(ap, int) : 0;  \
        va_end(ap);                                                      \
        if (path_away(p)) return -1;                                     \
        int fd = ((int (*)(const char *, int, ...))real(#name))(p, flags, mode); \
        opened(fd, p);                                                   \
        return fd;                                                       \
    }
OPEN(open)
OPEN(open64)
#define FOPEN(name)                                                      \
    FILE *name(const char *p, const char *how)                           \
    {                                                                    \
        if (path_away(p)) return NULL;                                   \
        FILE *f = ((FILE * (*)(const char *, const char *))real(#name))(p, how); \
        if (f) opened(fileno(f), p);                                     \
        return f;                                                        \
    }
FOPEN(fopen)
FOPEN(fopen64)
#define STAT(name, type)                                                 \
    int name(const char *p, type *st)                                    \
    {                                                                    \
        if (path_away(p)) return -1;                                     \
        return ((int (*)(const char *, type *))real(#name))(p, st);      \
    }
STAT(stat, struct stat)
STAT(stat64, struct stat64)
STAT(lstat, struct stat)
STAT(lstat64, struct stat64)
int access(const char *p, int how) { return path_away(p) ? -1 : ((int (*)(const char *, int))real("access"))(p, how); }
int unlink(const char *p) { return path_away(p) ? -1 : ((int (*)(const char *))real("unlink"))(p); }
ssize_t write(int fd, const void *b, size_t n) { return use(fd, 1) ? -1 : ((ssize_t(*)(int, const void *, size_t))real("write"))(fd, b, n); }
ssize_t pwrite(int fd, const void *b, size_t n, off_t at) { return use(fd, 1) ? -1 : ((ssize_t(*)(int, const void *, size_t, off_t))real("pwrite"))(fd, b, n, at); }
ssize_t pwrite64(int fd, const void *b, size_t n, off64_t at) { return use(fd, 1) ? -1 : ((ssize_t(*)(int, const void *, size_t, off64_t))real("pwrite64"))(fd, b, n, at); }
static int reads(void) { return getenv("AWAY_READS") != NULL; }
ssize_t read(int fd, void *b, size_t n) { return use(fd, reads()) ? -1 : ((ssize_t(*)(int, void *, size_t))real("read"))(fd, b, n); }
ssize_t pread(int fd, void *b, size_t n, off_t at) { return use(fd, reads()) ? -1 : ((ssize_t(*)(int, void *, size_t, off_t))real("pread"))(fd, b, n, at); }
ssize_t pread64(int fd, void *b, size_t n, off64_t at) { return use(fd, reads()) ? -1 : ((ssize_t(*)(int, void *, size_t, off64_t))real("pread64"))(fd, b, n, at); }
int fsync(int fd) { return use(fd, 1) ? -1 : ((int (*)(int))real("fsync"))(fd); }
int fdatasync(int fd) { return use(fd, 1) ? -1 : ((int (*)(int))real("fdatasync"))(fd); }
int ftruncate(int fd, off_t n) { return use(fd, 1) ? -1 : ((int (*)(int, off_t))real("ftruncate"))(fd, n); }
int ftruncate64(int fd, off64_t n) { return use(fd, 1) ? -1 : ((int (*)(int, off64_t))real("ftruncate64"))(fd, n); }
