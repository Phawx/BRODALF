/* Loaded with LD_PRELOAD into brodalf-cli (Linux), for
 * tests/cli_critique_023d.py: an opening for writing, or a folder made,
 * whose path matches FAIL_OPEN fails with the errno FAIL_ERRNO names
 * (ENOSPC, the default; EROFS; EACCES), as on a full or read-only disk.
 * FAIL_OPEN is a path's ending, or, starting with '*', a part of it;
 * several are separated by ':'. FAIL_OPEN_SKIP=N lets the first N such
 * openings happen. Reading is never refused. INT_AT_OPEN=<path's part>
 * sends SIGINT (as Ctrl+C) once, as a file whose path has that part is
 * opened in any way, to the thread opening it. GONE_AT_OPEN (parts joined
 * by '&', each in the path) with GONE_DIR moves a folder away at the first
 * open of a matching path. CHANGE_AT_OPEN=<path's part> changes the first
 * byte of such a file, once, as it is first opened for reading, and
 * keeps its size and times: as a program writing it while it is copied.
 * Everything else is as usual. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int one_matches(const char *path, const char *want, size_t lw)
{
    size_t lp = strlen(path);
    if (!lw) return 0;
    if (want[0] == '*') {
        for (size_t i = 0; i + lw - 1 <= lp; i++)
            if (strncmp(path + i, want + 1, lw - 1) == 0) return 1;
        return 0;
    }
    return lp >= lw && strncmp(path + lp - lw, want, lw) == 0;
}

static int fail_errno(void)
{
    const char *e = getenv("FAIL_ERRNO");
    if (!e || !*e || !strcmp(e, "ENOSPC")) return ENOSPC;
    if (!strcmp(e, "EROFS")) return EROFS;
    if (!strcmp(e, "EACCES")) return EACCES;
    return atoi(e);
}

static int refused(const char *path)
{
    const char *list = getenv("FAIL_OPEN");
    if (!list || !*list || !path) return 0;
    int hit = 0;
    while (*list && !hit) {
        const char *end = strchr(list, ':');
        size_t n = end ? (size_t)(end - list) : strlen(list);
        hit = one_matches(path, list, n);
        list += n + (end ? 1 : 0);
    }
    if (!hit) return 0;
    static int seen;
    const char *skip = getenv("FAIL_OPEN_SKIP");
    if (seen++ < (skip ? atoi(skip) : 0)) return 0;
    errno = fail_errno();
    return 1;
}

static void maybe_interrupt(const char *path)
{
    static int done;
    const char *want = getenv("INT_AT_OPEN");
    if (done || !want || !*want || !path || !strstr(path, want)) return;
    done = 1;
    /* To this thread, which runs the handler before the open goes on: sent
     * to the process, the signal may go to a thread that is not running
     * (the scan's main thread, waiting on its readers), and on a busy
     * machine the readers then read every other small file before the
     * handler runs, so the stop came too late to stop anything. */
    raise(SIGINT);
}

static void maybe_change(const char *path, int flags)
{
    static int done;
    const char *want = getenv("CHANGE_AT_OPEN");
    if (done || !want || !*want || !path || !strstr(path, want) || (flags & O_ACCMODE) != O_RDONLY) return;
    done = 1;
    static int (*real_open)(const char *, int, ...);
    if (!real_open) real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    struct stat st;
    if (stat(path, &st) != 0) return;
    int fd = real_open(path, O_RDWR);
    if (fd < 0) return;
    unsigned char c = 0;
    if (pread(fd, &c, 1, 0) == 1) {
        c ^= 0xff;
        if (pwrite(fd, &c, 1, 0) != 1) { /* nothing changed */ }
    }
    struct timespec t[2] = {st.st_atim, st.st_mtim};
    futimens(fd, t);
    close(fd);
}

/* GONE_AT_OPEN=<path's part> with GONE_DIR=<folder>: the first open of a
 * matching path moves the folder away (to <folder>-away), as a disk
 * unplugged part way through. */
static void maybe_gone(const char *path)
{
    static int done;
    const char *want = getenv("GONE_AT_OPEN"), *dir = getenv("GONE_DIR");
    if (done || !want || !dir) return;
    /* Parts separated by '&': each is in the path. */
    for (const char *w = want; *w;) {
        const char *e = strchr(w, '&');
        size_t l = e ? (size_t)(e - w) : strlen(w);
        char part[1024];
        snprintf(part, sizeof(part), "%.*s", (int)l, w);
        if (!strstr(path, part)) return;
        w += l + (e ? 1 : 0);
    }
    done = 1;
    char to[4096];
    snprintf(to, sizeof(to), "%s-away", dir);
    rename(dir, to);
}

static int writes(int flags)
{
    return (flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC));
}

#define OPEN_LIKE(name)                                                         \
    int name(const char *path, int flags, ...)                                  \
    {                                                                           \
        static int (*real)(const char *, int, ...);                             \
        if (!real) real = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, #name); \
        mode_t mode = 0;                                                        \
        if (flags & (O_CREAT | O_TMPFILE)) {                                    \
            va_list ap;                                                         \
            va_start(ap, flags);                                                \
            mode = (mode_t)va_arg(ap, int);                                     \
            va_end(ap);                                                         \
        }                                                                       \
        maybe_interrupt(path);                                                  \
        maybe_change(path, flags);                                              \
        maybe_gone(path);                                                       \
        if (writes(flags) && refused(path)) return -1;                          \
        return real(path, flags, mode);                                         \
    }
OPEN_LIKE(open)
OPEN_LIKE(open64)

#define OPENAT_LIKE(name)                                                       \
    int name(int dir, const char *path, int flags, ...)                         \
    {                                                                           \
        static int (*real)(int, const char *, int, ...);                        \
        if (!real) real = (int (*)(int, const char *, int, ...))dlsym(RTLD_NEXT, #name); \
        mode_t mode = 0;                                                        \
        if (flags & (O_CREAT | O_TMPFILE)) {                                    \
            va_list ap;                                                         \
            va_start(ap, flags);                                                \
            mode = (mode_t)va_arg(ap, int);                                     \
            va_end(ap);                                                         \
        }                                                                       \
        maybe_interrupt(path);                                                  \
        maybe_change(path, flags);                                              \
        maybe_gone(path);                                                       \
        if (writes(flags) && refused(path)) return -1;                          \
        return real(dir, path, flags, mode);                                    \
    }
OPENAT_LIKE(openat)
OPENAT_LIKE(openat64)

#define FOPEN_LIKE(name)                                                        \
    FILE *name(const char *path, const char *mode)                              \
    {                                                                           \
        static FILE *(*real)(const char *, const char *);                       \
        if (!real) real = (FILE * (*)(const char *, const char *)) dlsym(RTLD_NEXT, #name); \
        maybe_interrupt(path);                                                  \
        maybe_gone(path);                                                       \
        if (mode && !strchr(mode, 'w') && !strchr(mode, 'a') && !strchr(mode, '+')) maybe_change(path, O_RDONLY); \
        if (mode && (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')) && refused(path)) return NULL; \
        return real(path, mode);                                                \
    }
FOPEN_LIKE(fopen)
FOPEN_LIKE(fopen64)

int mkdir(const char *path, mode_t mode)
{
    static int (*real)(const char *, mode_t);
    if (!real) real = (int (*)(const char *, mode_t))dlsym(RTLD_NEXT, "mkdir");
    if (refused(path)) return -1;
    return real(path, mode);
}
