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
 * FULL_DIR=<folder> with FULL_BYTES=N makes that folder a disk of N
 * bytes: a write (write, pwrite, fwrite) to a file in it that would grow
 * what the folder holds past N fails with ENOSPC, as on a disk with that
 * little room; opening and making files still works. With FULL_LATE=1 the
 * bytes are taken into the stream's buffer and refused only as it is
 * flushed (fflush, fclose), which drops them, as the C library does.
 * FAIL_RENAME=<path's
 * part> fails a rename onto a name with that part in it with FAIL_ERRNO
 * (EPERM by default), as onto a file locked against changes (chattr +i).
 * SLOW_AT_OPEN=<path's part> sleeps SLOW_MS milliseconds (300 if not
 * given) at each opening of a path with that part, as a slow disk: so a
 * job's progress line is shown as each such file goes.
 * FAIL_WRITE=<a name's end> fails every write (write, pwrite) to such a
 * file with FAIL_ERRNO; with FAIL_WRITE_AFTER=<path's part>, only once a
 * path with that part was opened for writing.
 * CLOCK_AHEAD=<seconds> moves the PC's clock that far ahead (or behind).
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
#include <dirent.h>
#include <stdio_ext.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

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
    if (!strcmp(e, "EPERM")) return EPERM;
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

/* Parts separated by '&': each is in the path. */
static int has_parts(const char *path, const char *want)
{
    for (const char *w = want; *w;) {
        const char *e = strchr(w, '&');
        size_t l = e ? (size_t)(e - w) : strlen(w);
        char part[1024];
        snprintf(part, sizeof(part), "%.*s", (int)l, w);
        if (!strstr(path, part)) return 0;
        w += l + (e ? 1 : 0);
    }
    return 1;
}

static void maybe_interrupt(const char *path)
{
    static int done;
    const char *want = getenv("INT_AT_OPEN");
    if (done || !want || !*want || !path || !has_parts(path, want)) return;
    done = 1;
    /* To this thread, which runs the handler before the open goes on: sent
     * to the process, the signal may go to a thread that is not running
     * (the scan's main thread, waiting on its readers), and on a busy
     * machine the readers then read every other small file before the
     * handler runs, so the stop came too late to stop anything. */
    raise(SIGINT);
}

static void maybe_slow(const char *path)
{
    const char *want = getenv("SLOW_AT_OPEN"), *ms = getenv("SLOW_MS");
    if (!want || !*want || !path || !strstr(path, want)) return;
    long n = ms && *ms ? atol(ms) : 300;
    if (n > 0) usleep((useconds_t)n * 1000);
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
    if (!has_parts(path, want)) return;
    done = 1;
    char to[4096];
    snprintf(to, sizeof(to), "%s-away", dir);
    rename(dir, to);
}

static int write_begun; /* a path with FAIL_WRITE_AFTER in it was opened for writing */

static void maybe_begin(const char *path)
{
    const char *want = getenv("FAIL_WRITE_AFTER");
    if (want && *want && path && strstr(path, want)) write_begun = 1;
}

static int write_refused(int fd)
{
    const char *want = getenv("FAIL_WRITE"), *after = getenv("FAIL_WRITE_AFTER");
    if (!want || !*want || (after && *after && !write_begun)) return 0;
    char link[64], at[4096];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, at, sizeof(at) - 1);
    if (n <= 0) return 0;
    at[n] = 0;
    if (!one_matches(at, want, strlen(want))) return 0;
    errno = fail_errno();
    return 1;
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
        maybe_slow(path);                                                       \
        maybe_change(path, flags);                                              \
        maybe_gone(path);                                                       \
        if (writes(flags) && refused(path)) return -1;                          \
        if (writes(flags)) maybe_begin(path);                                   \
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
        maybe_slow(path);                                                       \
        maybe_change(path, flags);                                              \
        maybe_gone(path);                                                       \
        if (writes(flags) && refused(path)) return -1;                          \
        if (writes(flags)) maybe_begin(path);                                   \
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
        maybe_slow(path);                                                       \
        maybe_gone(path);                                                       \
        if (mode && !strchr(mode, 'w') && !strchr(mode, 'a') && !strchr(mode, '+')) maybe_change(path, O_RDONLY); \
        if (mode && (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')) && refused(path)) return NULL; \
        if (mode && (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+'))) maybe_begin(path); \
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

/* ---- FULL_DIR: a small disk -------------------------------------------- */

static long long held_under(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    long long sum = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char sub[4096];
        snprintf(sub, sizeof(sub), "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(sub, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) sum += held_under(sub);
        else sum += (long long)st.st_size;
    }
    closedir(d);
    return sum;
}

/* 1 when a write to fd ending at end would need more room than the small
 * disk has left (errno set). */
static int no_room(int fd, long long end)
{
    const char *dir = getenv("FULL_DIR"), *bytes = getenv("FULL_BYTES");
    if (!dir || !*dir || !bytes || !*bytes || fd < 0) return 0;
    char link[64], at[4096];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, at, sizeof(at) - 1);
    if (n <= 0) return 0;
    at[n] = 0;
    size_t dl = strlen(dir);
    while (dl > 1 && dir[dl - 1] == '/') dl--;
    if (strncmp(at, dir, dl) != 0 || (at[dl] != '/' && at[dl] != 0)) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0 || end <= (long long)st.st_size) return 0;
    char top[4096];
    snprintf(top, sizeof(top), "%.*s", (int)dl, dir);
    if (held_under(top) + (end - (long long)st.st_size) <= atoll(bytes)) return 0;
    errno = ENOSPC;
    return 1;
}

ssize_t write(int fd, const void *buf, size_t len)
{
    static ssize_t (*real)(int, const void *, size_t);
    if (!real) real = (ssize_t (*)(int, const void *, size_t))dlsym(RTLD_NEXT, "write");
    if (getenv("FULL_DIR") && len) {
        int fl = fcntl(fd, F_GETFL);
        off_t at = fl >= 0 && (fl & O_APPEND) ? lseek(fd, 0, SEEK_END) : lseek(fd, 0, SEEK_CUR);
        if (at >= 0 && no_room(fd, (long long)at + (long long)len)) return -1;
    }
    if (len && write_refused(fd)) return -1;
    return real(fd, buf, len);
}

ssize_t pwrite(int fd, const void *buf, size_t len, off_t off)
{
    static ssize_t (*real)(int, const void *, size_t, off_t);
    if (!real) real = (ssize_t (*)(int, const void *, size_t, off_t))dlsym(RTLD_NEXT, "pwrite");
    if (len && (write_refused(fd) || no_room(fd, (long long)off + (long long)len))) return -1;
    return real(fd, buf, len, off);
}

ssize_t pwrite64(int fd, const void *buf, size_t len, off_t off)
{
    static ssize_t (*real)(int, const void *, size_t, off_t);
    if (!real) real = (ssize_t (*)(int, const void *, size_t, off_t))dlsym(RTLD_NEXT, "pwrite64");
    if (len && (write_refused(fd) || no_room(fd, (long long)off + (long long)len))) return -1;
    return real(fd, buf, len, off);
}

/* What a stream holds in its buffer counts too: its position is past it. */
size_t fwrite(const void *buf, size_t size, size_t count, FILE *f)
{
    static size_t (*real)(const void *, size_t, size_t, FILE *);
    if (!real) real = (size_t (*)(const void *, size_t, size_t, FILE *))dlsym(RTLD_NEXT, "fwrite");
    if (getenv("FULL_DIR") && !getenv("FULL_LATE") && size && count) {
        off_t at = ftello(f);
        if (at >= 0 && no_room(fileno(f), (long long)at + (long long)(size * count))) return 0;
    }
    return real(buf, size, count, f);
}

static int late_full(FILE *f)
{
    if (!f || !getenv("FULL_DIR") || !getenv("FULL_LATE") || !__fpending(f)) return 0;
    off_t at = ftello(f);
    if (at < 0 || !no_room(fileno(f), (long long)at)) return 0;
    __fpurge(f);
    return 1;
}

int fflush(FILE *f)
{
    static int (*real)(FILE *);
    if (!real) real = (int (*)(FILE *))dlsym(RTLD_NEXT, "fflush");
    if (late_full(f)) { errno = ENOSPC; return EOF; }
    return real(f);
}

int fclose(FILE *f)
{
    static int (*real)(FILE *);
    if (!real) real = (int (*)(FILE *))dlsym(RTLD_NEXT, "fclose");
    int late = late_full(f), rc = real(f);
    if (late) { errno = ENOSPC; return EOF; }
    return rc;
}

/* ---- CLOCK_AHEAD: the PC's clock is wrong -------------------------------- */

static long ahead(void)
{
    const char *s = getenv("CLOCK_AHEAD");
    return s ? atol(s) : 0;
}

int clock_gettime(clockid_t c, struct timespec *t)
{
    static int (*real)(clockid_t, struct timespec *);
    if (!real) real = (int (*)(clockid_t, struct timespec *))dlsym(RTLD_NEXT, "clock_gettime");
    int rc = real(c, t);
    if (rc == 0 && c == CLOCK_REALTIME) t->tv_sec += ahead();
    return rc;
}

int gettimeofday(struct timeval *restrict t, void *restrict z)
{
    static int (*real)(struct timeval *, void *);
    if (!real) real = (int (*)(struct timeval *, void *))dlsym(RTLD_NEXT, "gettimeofday");
    int rc = real(t, z);
    if (rc == 0) t->tv_sec += ahead();
    return rc;
}

time_t time(time_t *out)
{
    static time_t (*real)(time_t *);
    if (!real) real = (time_t (*)(time_t *))dlsym(RTLD_NEXT, "time");
    time_t t = real(NULL) + ahead();
    if (out) *out = t;
    return t;
}

/* ---- FAIL_RENAME: a file that will not be replaced ----------------------- */

int rename(const char *a, const char *b)
{
    static int (*real)(const char *, const char *);
    if (!real) real = (int (*)(const char *, const char *))dlsym(RTLD_NEXT, "rename");
    const char *want = getenv("FAIL_RENAME");
    if (want && *want && b && strstr(b, want)) {
        const char *e = getenv("FAIL_ERRNO");
        errno = e && *e ? fail_errno() : EPERM;
        return -1;
    }
    return real(a, b);
}
