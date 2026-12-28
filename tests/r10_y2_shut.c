/* Loaded with LD_PRELOAD into brodalf-cli (Linux), for tests/r10_y2_orders.py:
 * a file or folder whose path ends with SHUT cannot be opened to read
 * (EACCES), as one without the permission; also for root. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static int shut(const char *path)
{
    const char *end = getenv("SHUT");
    size_t n = path ? strlen(path) : 0, m = end ? strlen(end) : 0;
    if (!m || n < m || strcmp(path + n - m, end) != 0) return 0;
    errno = EACCES;
    return 1;
}

#define REAL(ret, name, ...) \
    static ret (*real)(__VA_ARGS__); \
    if (!real) real = (ret (*)(__VA_ARGS__))dlsym(RTLD_NEXT, #name)

#define OPENS(name) \
    int name(const char *path, int flags, ...) \
    { \
        REAL(int, name, const char *, int, ...); \
        va_list a; \
        va_start(a, flags); \
        mode_t mode = flags & O_CREAT ? (mode_t)va_arg(a, int) : 0; \
        va_end(a); \
        return shut(path) ? -1 : real(path, flags, mode); \
    }
OPENS(open)
OPENS(open64)

#define FOPENS(name) \
    FILE *name(const char *path, const char *mode) \
    { \
        REAL(FILE *, name, const char *, const char *); \
        return shut(path) ? NULL : real(path, mode); \
    }
/* What the C library's checked headers make of an open without a mode. */
#define OPENS_2(name) \
    int name(const char *path, int flags) \
    { \
        REAL(int, name, const char *, int); \
        return shut(path) ? -1 : real(path, flags); \
    }
int __open_2(const char *path, int flags);
int __open64_2(const char *path, int flags);
OPENS_2(__open_2)
OPENS_2(__open64_2)

int openat(int at, const char *path, int flags, ...)
{
    REAL(int, openat, int, const char *, int, ...);
    va_list a;
    va_start(a, flags);
    mode_t mode = flags & O_CREAT ? (mode_t)va_arg(a, int) : 0;
    va_end(a);
    return shut(path) ? -1 : real(at, path, flags, mode);
}

int openat64(int at, const char *path, int flags, ...)
{
    REAL(int, openat64, int, const char *, int, ...);
    va_list a;
    va_start(a, flags);
    mode_t mode = flags & O_CREAT ? (mode_t)va_arg(a, int) : 0;
    va_end(a);
    return shut(path) ? -1 : real(at, path, flags, mode);
}

FOPENS(fopen)
FOPENS(fopen64)

DIR *opendir(const char *path)
{
    REAL(DIR *, opendir, const char *);
    return shut(path) ? NULL : real(path);
}
