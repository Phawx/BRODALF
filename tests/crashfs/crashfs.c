/* crashfs: a recorder for tests/crashfs/power_cut.py, loaded into
 * brodalf-cli with LD_PRELOAD (Linux only, never built into BRODALF).
 *
 * It lets every call through and writes down, in the order they took
 * effect, the calls that change files and folders under the folders named
 * in CRASHFS_WATCH (separated by ':'): which files were made, written (with
 * the bytes), given a time, truncated, renamed, linked, removed, which
 * folders were made or removed, and every fsync, fdatasync, syncfs and sync.
 * power_cut.py then rebuilds what a disk could hold if the power went at
 * any point of that run, by the rules a file system keeps (and the worst it
 * may do), and checks BRODALF against each.
 *
 * stdio writes inside the C library, out of LD_PRELOAD's reach, so a FILE
 * opened for writing under a watched folder is made with fopencookie and
 * its writes come through write() here; fileno() gives its descriptor.
 *
 * CRASHFS_LOG: the file the record goes to (made new). Without it nothing
 * is recorded, and only CRASHFS_FREE_BYTES below is done.
 * CRASHFS_FSTYPE=fat: fstatfs and statfs on a watched file or folder say
 * FAT, so BRODALF takes its path for file systems whose syncfs it does not
 * trust (an fsync per file and folder) and that path is tested too.
 * CRASHFS_FREE_BYTES=N: statvfs on a watched file or folder says N bytes
 * are free, so the drive test, which fills a drive's free space, writes a
 * few megabytes and not the whole disk the folders are on.
 *
 * CRASHFS_QUICK=1: flushes are recorded and said to have worked, and not
 * passed on: nothing here rests on what the real disk keeps (a cut is made
 * from the record), and waiting for it was most of the test's time. Every
 * disk not said to be FAT then says ext4, so that the folders may lie on
 * any disk, one in memory too, with the same path taken.
 *
 * A record is a line of fields separated by tabs; a write's bytes follow
 * its line. Calls it cannot follow on a watched file (mmap for writing,
 * fallocate, copy_file_range, sendfile, dup through fcntl) are recorded as
 * UNSUPPORTED, which fails the test. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/uio.h>
#include <unistd.h>

#define MAX_FD 65536
#define MAX_WATCH 16

static pthread_mutex_t g_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static int g_log = -1;
static int g_fat = 0;
static int g_quick = 0; /* CRASHFS_QUICK */
static long long g_free = -1; /* CRASHFS_FREE_BYTES; -1: not set */
static char *g_free_watch[MAX_WATCH]; /* the watched folders, for it */
static size_t g_free_len[MAX_WATCH];
static int g_nfree = 0;
static char *g_watch[MAX_WATCH];
static size_t g_watch_len[MAX_WATCH];
static int g_nwatch = 0;
static char *g_fd_path[MAX_FD]; /* watched descriptors: the path each was opened by */
static int g_fd_append[MAX_FD];
static unsigned long long g_seq = 0;

typedef struct cookie_file {
    FILE *f;
    int fd;
    struct cookie_file *next;
} cookie_file;
static cookie_file *g_cookies = NULL;

#define REAL(ret, name, args) static ret(*real_##name) args = NULL
REAL(int, open, (const char *, int, ...));
REAL(int, open64, (const char *, int, ...));
REAL(int, openat, (int, const char *, int, ...));
REAL(int, openat64, (int, const char *, int, ...));
REAL(ssize_t, write, (int, const void *, size_t));
REAL(ssize_t, pwrite, (int, const void *, size_t, off_t));
REAL(ssize_t, pwrite64, (int, const void *, size_t, off64_t));
REAL(ssize_t, writev, (int, const struct iovec *, int));
REAL(ssize_t, pwritev, (int, const struct iovec *, int, off_t));
REAL(int, ftruncate, (int, off_t));
REAL(int, ftruncate64, (int, off64_t));
REAL(int, fsync, (int));
REAL(int, fdatasync, (int));
REAL(int, syncfs, (int));
REAL(void, sync, (void));
REAL(int, close, (int));
REAL(int, rename, (const char *, const char *));
REAL(int, renameat, (int, const char *, int, const char *));
REAL(int, renameat2, (int, const char *, int, const char *, unsigned int));
REAL(int, link, (const char *, const char *));
REAL(int, linkat, (int, const char *, int, const char *, int));
REAL(int, unlink, (const char *));
REAL(int, unlinkat, (int, const char *, int));
REAL(int, remove, (const char *));
REAL(int, mkdir, (const char *, mode_t));
REAL(int, mkdirat, (int, const char *, mode_t));
REAL(int, rmdir, (const char *));
REAL(int, futimens, (int, const struct timespec[2]));
REAL(int, utimensat, (int, const char *, const struct timespec[2], int));
REAL(FILE *, fopen, (const char *, const char *));
REAL(FILE *, fopen64, (const char *, const char *));
REAL(FILE *, fdopen, (int, const char *));
REAL(int, fileno, (FILE *));
REAL(int, dup, (int));
REAL(int, dup2, (int, int));
REAL(int, dup3, (int, int, int));
REAL(int, fstatfs, (int, struct statfs *));
REAL(int, fstatfs64, (int, struct statfs64 *));
REAL(int, statfs, (const char *, struct statfs *));
REAL(int, statfs64, (const char *, struct statfs64 *));
REAL(void *, mmap, (void *, size_t, int, int, int, off_t));
REAL(void *, mmap64, (void *, size_t, int, int, int, off64_t));
REAL(int, fallocate, (int, int, off_t, off_t));
REAL(int, posix_fallocate, (int, off_t, off_t));
REAL(ssize_t, copy_file_range, (int, loff_t *, int, loff_t *, size_t, unsigned int));
REAL(ssize_t, sendfile, (int, int, off_t *, size_t));
REAL(int, statvfs, (const char *, struct statvfs *));
REAL(int, statvfs64, (const char *, struct statvfs64 *));

static void *next_sym(const char *name)
{
    return dlsym(RTLD_NEXT, name);
}

#define LOAD(name) real_##name = next_sym(#name)
#define INIT() do { if (!g_inited) crashfs_init(); } while (0)
static int g_inited;

static void die(const char *what)
{
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "crashfs: %s\n", what);
    if (n > 0 && real_write) real_write(2, buf, (size_t)n);
    _exit(97);
}


__attribute__((constructor)) static void crashfs_init(void)
{
    if (g_inited) return;
    g_inited = 1;
    LOAD(open); LOAD(open64); LOAD(openat); LOAD(openat64); LOAD(write); LOAD(pwrite); LOAD(pwrite64);
    LOAD(writev); LOAD(pwritev); LOAD(ftruncate); LOAD(ftruncate64); LOAD(fsync); LOAD(fdatasync); LOAD(syncfs);
    LOAD(sync); LOAD(close); LOAD(rename); LOAD(renameat); LOAD(renameat2); LOAD(link); LOAD(linkat);
    LOAD(unlink); LOAD(unlinkat); LOAD(remove); LOAD(mkdir); LOAD(mkdirat); LOAD(rmdir); LOAD(futimens);
    LOAD(utimensat); LOAD(fopen); LOAD(fopen64); LOAD(fdopen); LOAD(fileno); LOAD(dup); LOAD(dup2); LOAD(dup3);
    LOAD(fstatfs); LOAD(fstatfs64); LOAD(statfs); LOAD(statfs64); LOAD(mmap); LOAD(mmap64); LOAD(fallocate);
    LOAD(posix_fallocate); LOAD(copy_file_range); LOAD(sendfile); LOAD(statvfs); LOAD(statvfs64);
    const char *log = getenv("CRASHFS_LOG"), *watch = getenv("CRASHFS_WATCH"), *fs = getenv("CRASHFS_FSTYPE");
    const char *free_bytes = getenv("CRASHFS_FREE_BYTES");
    const char *quick = getenv("CRASHFS_QUICK");
    g_quick = quick && *quick;
    if (g_quick && !log && !free_bytes) return; /* only the flushes left out */
    if (!watch) die("CRASHFS_WATCH is needed");
    if (!log && !free_bytes) die("CRASHFS_LOG or CRASHFS_FREE_BYTES is needed");
    g_fat = fs && strcmp(fs, "fat") == 0;
    if (free_bytes) g_free = atoll(free_bytes);
    char *w = strdup(watch);
    for (char *save = NULL, *tok = strtok_r(w, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
        if (g_nfree == MAX_WATCH) die("too many watched folders");
        char *r = realpath(tok, NULL);
        if (!r) die("a watched folder is not there");
        g_free_watch[g_nfree] = r;
        g_free_len[g_nfree] = strlen(r);
        g_nfree++;
    }
    free(w);
    if (!log) return; /* nothing watched for the record: every call goes straight through */
    for (int i = 0; i < g_nfree; i++) {
        g_watch[i] = g_free_watch[i];
        g_watch_len[i] = g_free_len[i];
    }
    g_nwatch = g_nfree;
    g_log = real_open(log, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (g_log < 0) die("cannot write CRASHFS_LOG");
    /* Out of the way of the descriptors the program uses. */
    int hi = fcntl(g_log, F_DUPFD_CLOEXEC, 1000);
    if (hi >= 0) { real_close(g_log); g_log = hi; }
}

static void out_all(const void *p, size_t n)
{
    const char *c = p;
    while (n) {
        ssize_t k = real_write(g_log, c, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) die("cannot write the record");
        c += k;
        n -= (size_t)k;
    }
}

/* One record: op, then fields. Paths never hold tabs or newlines here. */
static void rec(const char *fmt, ...)
{
    char buf[3 * PATH_MAX + 256];
    int n = snprintf(buf, sizeof(buf), "%llu\t", g_seq++);
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(buf + n, sizeof(buf) - (size_t)n - 1, fmt, ap);
    va_end(ap);
    if (k < 0 || (size_t)(n + k) >= sizeof(buf) - 1) die("record too long");
    n += k;
    buf[n++] = '\n';
    out_all(buf, (size_t)n);
}

/* An absolute, clean path for path as seen from dirfd: the folder part
 * resolved (links included), the last part kept as it is. */
static int full_path(int dirfd, const char *path, char *out)
{
    char base[PATH_MAX];
    if (!path) return -1;
    if (path[0] == '/') {
        base[0] = '\0';
    } else if (dirfd == AT_FDCWD) {
        if (!getcwd(base, sizeof(base))) return -1;
    } else {
        char link[64];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", dirfd);
        ssize_t n = readlink(link, base, sizeof(base) - 1);
        if (n < 0) return -1;
        base[n] = '\0';
    }
    char joined[2 * PATH_MAX];
    if (path[0] == '/') snprintf(joined, sizeof(joined), "%s", path);
    else snprintf(joined, sizeof(joined), "%s/%s", base, path);
    /* Drop trailing slashes, then split off the last part. */
    size_t len = strlen(joined);
    while (len > 1 && joined[len - 1] == '/') joined[--len] = '\0';
    char *slash = strrchr(joined, '/');
    if (!slash) return -1;
    const char *last = slash + 1;
    char dir[2 * PATH_MAX];
    size_t dl = (size_t)(slash - joined);
    memcpy(dir, joined, dl);
    dir[dl] = '\0';
    if (dl == 0) strcpy(dir, "/");
    char rdir[PATH_MAX];
    if (!realpath(dir, rdir)) return -1;
    if (strcmp(last, ".") == 0 || last[0] == '\0') { snprintf(out, PATH_MAX, "%s", rdir); return 0; }
    if (strcmp(last, "..") == 0) {
        char up[PATH_MAX + 4];
        snprintf(up, sizeof(up), "%s/..", rdir);
        return realpath(up, out) ? 0 : -1;
    }
    if (snprintf(out, PATH_MAX, "%s%s%s", rdir, strcmp(rdir, "/") == 0 ? "" : "/", last) >= PATH_MAX) return -1;
    return 0;
}

static int watched(const char *abs)
{
    for (int i = 0; i < g_nwatch; i++) {
        size_t n = g_watch_len[i];
        if (strncmp(abs, g_watch[i], n) == 0 && (abs[n] == '\0' || abs[n] == '/')) return 1;
    }
    return 0;
}

static int fd_watched(int fd)
{
    return fd >= 0 && fd < MAX_FD && g_fd_path[fd] != NULL;
}

static void check_name(const char *p)
{
    if (strchr(p, '\t') || strchr(p, '\n')) die("a watched path holds a tab or a newline");
}

/* ---- Opening ----------------------------------------------------------- */

static int traced_open(int dirfd, const char *path, int flags, mode_t mode, int use_at)
{
    char abs[PATH_MAX];
    int watch = full_path(dirfd, path, abs) == 0 && watched(abs);
    if (!watch) {
        if (use_at) return real_openat(dirfd, path, flags, mode);
        return real_open(path, flags, mode);
    }
    pthread_mutex_lock(&g_lock);
    struct stat before;
    int existed = lstat(abs, &before) == 0;
    int fd = use_at ? real_openat(dirfd, path, flags, mode) : real_open(path, flags, mode);
    int e = errno;
    if (fd >= 0) {
        if (fd >= MAX_FD) die("descriptor too high");
        struct stat sb;
        fstat(fd, &sb);
        check_name(abs);
        int created = !existed && (flags & O_CREAT);
        int truncated = existed && (flags & O_TRUNC) && (flags & O_ACCMODE) != O_RDONLY && S_ISREG(sb.st_mode);
        rec("OPEN\t%d\t%d\t%d\t%d\t%llu\t%s", fd, created, truncated, S_ISDIR(sb.st_mode),
            (unsigned long long)sb.st_ino, abs);
        free(g_fd_path[fd]);
        g_fd_path[fd] = strdup(abs);
        g_fd_append[fd] = (flags & O_APPEND) != 0;
    }
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return fd;
}

static mode_t arg_mode(int flags, va_list ap)
{
    return (flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE ? (mode_t)va_arg(ap, int) : 0;
}

int open(const char *path, int flags, ...)
{
    INIT();
    va_list ap;
    va_start(ap, flags);
    mode_t m = arg_mode(flags, ap);
    va_end(ap);
    return traced_open(AT_FDCWD, path, flags, m, 0);
}
int open64(const char *path, int flags, ...)
{
    INIT();
    va_list ap;
    va_start(ap, flags);
    mode_t m = arg_mode(flags, ap);
    va_end(ap);
    return traced_open(AT_FDCWD, path, flags, m, 0);
}
int __open_2(const char *path, int flags) { return traced_open(AT_FDCWD, path, flags, 0, 0); }
int __open64_2(const char *path, int flags) { return traced_open(AT_FDCWD, path, flags, 0, 0); }
int openat(int dirfd, const char *path, int flags, ...)
{
    INIT();
    va_list ap;
    va_start(ap, flags);
    mode_t m = arg_mode(flags, ap);
    va_end(ap);
    return traced_open(dirfd, path, flags, m, 1);
}
int openat64(int dirfd, const char *path, int flags, ...)
{
    INIT();
    va_list ap;
    va_start(ap, flags);
    mode_t m = arg_mode(flags, ap);
    va_end(ap);
    return traced_open(dirfd, path, flags, m, 1);
}
int __openat_2(int dirfd, const char *path, int flags) { return traced_open(dirfd, path, flags, 0, 1); }
int __openat64_2(int dirfd, const char *path, int flags) { return traced_open(dirfd, path, flags, 0, 1); }
int creat(const char *path, mode_t mode) { return traced_open(AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC, mode, 0); }
int creat64(const char *path, mode_t mode) { return creat(path, mode); }

int close(int fd)
{
    INIT();
    if (!fd_watched(fd)) return real_close(fd);
    pthread_mutex_lock(&g_lock);
    /* Not watched any more before it is closed: another thread may get its
     * number at once, for a file that is not watched. */
    rec("CLOSE\t%d", fd);
    free(g_fd_path[fd]);
    g_fd_path[fd] = NULL;
    int rc = real_close(fd);
    int e = errno;
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}

static void note_dup(int from, int to)
{
    if (to < 0 || !fd_watched(from)) return;
    if (to >= MAX_FD) die("descriptor too high");
    rec("DUP\t%d\t%d", from, to);
    free(g_fd_path[to]);
    g_fd_path[to] = strdup(g_fd_path[from]);
    g_fd_append[to] = g_fd_append[from];
}
int dup(int fd)
{
    INIT();
    pthread_mutex_lock(&g_lock);
    int r = real_dup(fd), e = errno;
    note_dup(fd, r);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return r;
}
int dup2(int fd, int to)
{
    INIT();
    pthread_mutex_lock(&g_lock);
    if (fd_watched(to) && fd != to) rec("CLOSE\t%d", to), free(g_fd_path[to]), g_fd_path[to] = NULL;
    int r = real_dup2(fd, to), e = errno;
    if (fd != to) note_dup(fd, r);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return r;
}
int dup3(int fd, int to, int flags)
{
    INIT();
    pthread_mutex_lock(&g_lock);
    if (fd_watched(to) && fd != to) rec("CLOSE\t%d", to), free(g_fd_path[to]), g_fd_path[to] = NULL;
    int r = real_dup3(fd, to, flags), e = errno;
    note_dup(fd, r);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return r;
}

/* ---- Writing ----------------------------------------------------------- */

static void rec_write(int fd, off_t at, const void *buf, size_t n)
{
    rec("WRITE\t%d\t%lld\t%zu", fd, (long long)at, n);
    out_all(buf, n);
}

ssize_t write(int fd, const void *buf, size_t n)
{
    INIT();
    if (!fd_watched(fd)) return real_write(fd, buf, n);
    pthread_mutex_lock(&g_lock);
    off_t at;
    if (g_fd_append[fd]) {
        struct stat sb;
        at = fstat(fd, &sb) == 0 ? sb.st_size : -1;
    } else {
        at = lseek(fd, 0, SEEK_CUR);
    }
    ssize_t k = real_write(fd, buf, n);
    int e = errno;
    if (k > 0) {
        if (at < 0) die("cannot tell where a write went");
        rec_write(fd, at, buf, (size_t)k);
    }
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return k;
}

ssize_t pwrite(int fd, const void *buf, size_t n, off_t at)
{
    INIT();
    if (!fd_watched(fd)) return real_pwrite(fd, buf, n, at);
    pthread_mutex_lock(&g_lock);
    ssize_t k = real_pwrite(fd, buf, n, at);
    int e = errno;
    if (k > 0) rec_write(fd, at, buf, (size_t)k);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return k;
}
ssize_t pwrite64(int fd, const void *buf, size_t n, off64_t at) { return pwrite(fd, buf, n, (off_t)at); }

static ssize_t gathered(int fd, const struct iovec *iov, int cnt, off_t at, int positioned)
{
    size_t total = 0;
    for (int i = 0; i < cnt; i++) total += iov[i].iov_len;
    char *buf = malloc(total ? total : 1);
    if (!buf) die("out of memory");
    size_t o = 0;
    for (int i = 0; i < cnt; i++) { memcpy(buf + o, iov[i].iov_base, iov[i].iov_len); o += iov[i].iov_len; }
    ssize_t k = positioned ? pwrite(fd, buf, total, at) : write(fd, buf, total);
    int e = errno;
    free(buf);
    errno = e;
    return k;
}
ssize_t writev(int fd, const struct iovec *iov, int cnt)
{
    INIT();
    if (!fd_watched(fd)) return real_writev(fd, iov, cnt);
    return gathered(fd, iov, cnt, 0, 0);
}
ssize_t pwritev(int fd, const struct iovec *iov, int cnt, off_t at)
{
    INIT();
    if (!fd_watched(fd)) return real_pwritev(fd, iov, cnt, at);
    return gathered(fd, iov, cnt, at, 1);
}

int ftruncate(int fd, off_t len)
{
    INIT();
    if (!fd_watched(fd)) return real_ftruncate(fd, len);
    pthread_mutex_lock(&g_lock);
    int rc = real_ftruncate(fd, len), e = errno;
    if (rc == 0) rec("TRUNCATE\t%d\t%lld", fd, (long long)len);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}
int ftruncate64(int fd, off64_t len) { return ftruncate(fd, (off_t)len); }

int futimens(int fd, const struct timespec ts[2])
{
    INIT();
    if (!fd_watched(fd)) return real_futimens(fd, ts);
    pthread_mutex_lock(&g_lock);
    int rc = real_futimens(fd, ts), e = errno;
    if (rc == 0) {
        struct stat sb;
        fstat(fd, &sb);
        rec("MTIME\t%d\t%lld", fd, (long long)sb.st_mtim.tv_sec * 1000000000LL + sb.st_mtim.tv_nsec);
    }
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}

int utimensat(int dirfd, const char *path, const struct timespec ts[2], int flags)
{
    INIT();
    char abs[PATH_MAX];
    const char *volatile given = path; /* NULL means dirfd itself (Linux) */
    if (!given) return futimens(dirfd, ts);
    if (full_path(dirfd, path, abs) != 0 || !watched(abs)) return real_utimensat(dirfd, path, ts, flags);
    pthread_mutex_lock(&g_lock);
    int rc = real_utimensat(dirfd, path, ts, flags), e = errno;
    if (rc == 0) {
        struct stat sb;
        lstat(abs, &sb);
        rec("MTIME_PATH\t%lld\t%s", (long long)sb.st_mtim.tv_sec * 1000000000LL + sb.st_mtim.tv_nsec, abs);
    }
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}

/* ---- Flushing ---------------------------------------------------------- */

/* A flush not passed on: 0, or -1 (EBADF) when fd is not open. */
static int open_fd(int fd) { return fcntl(fd, F_GETFD) < 0 ? -1 : 0; }

int fsync(int fd)
{
    INIT();
    if (!fd_watched(fd)) return g_quick ? open_fd(fd) : real_fsync(fd);
    pthread_mutex_lock(&g_lock);
    int rc = g_quick ? open_fd(fd) : real_fsync(fd), e = errno;
    if (rc == 0) rec("FSYNC\t%d", fd);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}
int fdatasync(int fd)
{
    INIT();
    if (!fd_watched(fd)) return g_quick ? open_fd(fd) : real_fdatasync(fd);
    pthread_mutex_lock(&g_lock);
    int rc = g_quick ? open_fd(fd) : real_fdatasync(fd), e = errno;
    if (rc == 0) rec("FDATASYNC\t%d", fd);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}
int syncfs(int fd)
{
    INIT();
    if (!fd_watched(fd)) return g_quick ? open_fd(fd) : real_syncfs(fd);
    pthread_mutex_lock(&g_lock);
    int rc = g_quick ? open_fd(fd) : real_syncfs(fd), e = errno;
    if (rc == 0) rec("SYNCFS\t%d", fd);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}
void sync(void)
{
    INIT();
    pthread_mutex_lock(&g_lock);
    if (!g_quick) real_sync();
    if (g_log >= 0) rec("SYNC");
    pthread_mutex_unlock(&g_lock);
}

/* ---- Names ------------------------------------------------------------- */

static int two_paths(const char *op, int da, const char *a, int db, const char *b, unsigned flags,
                     int (*call)(void *), void *ctx)
{
    char pa[PATH_MAX], pb[PATH_MAX];
    int wa = full_path(da, a, pa) == 0 && watched(pa);
    int wb = full_path(db, b, pb) == 0 && watched(pb);
    if (!wa && !wb) return call(ctx);
    pthread_mutex_lock(&g_lock);
    int rc = call(ctx), e = errno;
    if (rc == 0) {
        if (wa != wb) {
            /* Into or out of the watched folders: as a file made or removed. */
            rec("UNSUPPORTED\t%s across the watched folders: %s -> %s", op, pa, pb);
        } else {
            check_name(pa);
            check_name(pb);
            rec("%s\t%u\t%s\t%s", op, flags, pa, pb);
        }
    }
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}

struct ren { int da; const char *a; int db; const char *b; unsigned flags; int kind; };
static int do_ren(void *p)
{
    struct ren *r = p;
    switch (r->kind) {
    case 0: return real_rename(r->a, r->b);
    case 1: return real_renameat(r->da, r->a, r->db, r->b);
    case 2: return real_renameat2(r->da, r->a, r->db, r->b, r->flags);
    case 3: return real_link(r->a, r->b);
    default: return real_linkat(r->da, r->a, r->db, r->b, (int)r->flags);
    }
}
int rename(const char *a, const char *b)
{
    INIT();
    struct ren r = {AT_FDCWD, a, AT_FDCWD, b, 0, 0};
    return two_paths("RENAME", AT_FDCWD, a, AT_FDCWD, b, 0, do_ren, &r);
}
int renameat(int da, const char *a, int db, const char *b)
{
    INIT();
    struct ren r = {da, a, db, b, 0, 1};
    return two_paths("RENAME", da, a, db, b, 0, do_ren, &r);
}
int renameat2(int da, const char *a, int db, const char *b, unsigned int flags)
{
    INIT();
    struct ren r = {da, a, db, b, flags, 2};
    return two_paths(flags & 2u /* RENAME_EXCHANGE */ ? "EXCHANGE" : "RENAME", da, a, db, b, flags, do_ren, &r);
}
int link(const char *a, const char *b)
{
    INIT();
    struct ren r = {AT_FDCWD, a, AT_FDCWD, b, 0, 3};
    return two_paths("LINK", AT_FDCWD, a, AT_FDCWD, b, 0, do_ren, &r);
}
int linkat(int da, const char *a, int db, const char *b, int flags)
{
    INIT();
    struct ren r = {da, a, db, b, (unsigned)flags, 4};
    return two_paths("LINK", da, a, db, b, (unsigned)flags, do_ren, &r);
}

static int one_path(const char *op, int dirfd, const char *path, int (*call)(void *), void *ctx)
{
    char abs[PATH_MAX];
    if (full_path(dirfd, path, abs) != 0 || !watched(abs)) return call(ctx);
    pthread_mutex_lock(&g_lock);
    struct stat sb;
    int was_dir = lstat(abs, &sb) == 0 && S_ISDIR(sb.st_mode);
    int rc = call(ctx), e = errno;
    if (rc == 0) {
        check_name(abs);
        if (strcmp(op, "REMOVE") == 0) op = was_dir ? "RMDIR" : "UNLINK";
        rec("%s\t%s", op, abs);
    }
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return rc;
}

struct one { int dirfd; const char *path; int flags; mode_t mode; int kind; };
static int do_one(void *p)
{
    struct one *o = p;
    switch (o->kind) {
    case 0: return real_unlink(o->path);
    case 1: return real_unlinkat(o->dirfd, o->path, o->flags);
    case 2: return real_remove(o->path);
    case 3: return real_mkdir(o->path, o->mode);
    case 4: return real_mkdirat(o->dirfd, o->path, o->mode);
    default: return real_rmdir(o->path);
    }
}
int unlink(const char *p)
{
    INIT();
    struct one o = {AT_FDCWD, p, 0, 0, 0};
    return one_path("UNLINK", AT_FDCWD, p, do_one, &o);
}
int unlinkat(int d, const char *p, int flags)
{
    INIT();
    struct one o = {d, p, flags, 0, 1};
    return one_path(flags & AT_REMOVEDIR ? "RMDIR" : "UNLINK", d, p, do_one, &o);
}
int remove(const char *p)
{
    INIT();
    struct one o = {AT_FDCWD, p, 0, 0, 2};
    return one_path("REMOVE", AT_FDCWD, p, do_one, &o);
}
int mkdir(const char *p, mode_t m)
{
    INIT();
    struct one o = {AT_FDCWD, p, 0, m, 3};
    return one_path("MKDIR", AT_FDCWD, p, do_one, &o);
}
int mkdirat(int d, const char *p, mode_t m)
{
    INIT();
    struct one o = {d, p, 0, m, 4};
    return one_path("MKDIR", d, p, do_one, &o);
}
int rmdir(const char *p)
{
    INIT();
    struct one o = {AT_FDCWD, p, 0, 0, 5};
    return one_path("RMDIR", AT_FDCWD, p, do_one, &o);
}

/* ---- stdio ------------------------------------------------------------- */

static ssize_t ck_read(void *c, char *buf, size_t n) { return read(((cookie_file *)c)->fd, buf, n); }
static ssize_t ck_write(void *c, const char *buf, size_t n)
{
    ssize_t k = write(((cookie_file *)c)->fd, buf, n);
    return k < 0 ? 0 : k; /* stdio takes 0 as an error */
}
static int ck_seek(void *c, off64_t *at, int whence)
{
    off_t r = lseek(((cookie_file *)c)->fd, (off_t)*at, whence);
    if (r < 0) return -1;
    *at = r;
    return 0;
}
static int ck_close(void *c)
{
    cookie_file *ck = c;
    pthread_mutex_lock(&g_lock);
    for (cookie_file **pp = &g_cookies; *pp; pp = &(*pp)->next) {
        if (*pp == ck) { *pp = ck->next; break; }
    }
    pthread_mutex_unlock(&g_lock);
    int rc = close(ck->fd);
    free(ck);
    return rc;
}

static FILE *wrap_fd(int fd, const char *mode)
{
    cookie_file *ck = calloc(1, sizeof(*ck));
    if (!ck) die("out of memory");
    ck->fd = fd;
    cookie_io_functions_t io = {ck_read, ck_write, ck_seek, ck_close};
    FILE *f = fopencookie(ck, mode, io);
    if (!f) { free(ck); return NULL; }
    ck->f = f;
    pthread_mutex_lock(&g_lock);
    ck->next = g_cookies;
    g_cookies = ck;
    pthread_mutex_unlock(&g_lock);
    return f;
}

static int mode_flags(const char *mode, int *flags)
{
    int f = 0;
    switch (mode[0]) {
    case 'r': f = O_RDONLY; break;
    case 'w': f = O_WRONLY | O_CREAT | O_TRUNC; break;
    case 'a': f = O_WRONLY | O_CREAT | O_APPEND; break;
    default: return -1;
    }
    for (const char *m = mode + 1; *m; m++) {
        if (*m == '+') f = (f & ~O_ACCMODE) | O_RDWR;
        else if (*m == 'x') f |= O_EXCL;
        else if (*m == 'e') f |= O_CLOEXEC;
    }
    *flags = f;
    return 0;
}

static FILE *traced_fopen(const char *path, const char *mode, int is64)
{
    char abs[PATH_MAX];
    int flags;
    if (full_path(AT_FDCWD, path, abs) != 0 || !watched(abs) || mode_flags(mode, &flags) != 0 ||
        (flags & O_ACCMODE) == O_RDONLY)
        return is64 ? real_fopen64(path, mode) : real_fopen(path, mode);
    int fd = traced_open(AT_FDCWD, path, flags, 0666, 0);
    if (fd < 0) return NULL;
    FILE *f = wrap_fd(fd, mode);
    if (!f) { int e = errno; close(fd); errno = e; }
    return f;
}
FILE *fopen(const char *path, const char *mode)
{
    INIT();
    return traced_fopen(path, mode, 0);
}
FILE *fopen64(const char *path, const char *mode) { return traced_fopen(path, mode, 1); }

FILE *fdopen(int fd, const char *mode)
{
    INIT();
    int flags;
    if (!fd_watched(fd) || mode_flags(mode, &flags) != 0 || (flags & O_ACCMODE) == O_RDONLY)
        return real_fdopen(fd, mode);
    return wrap_fd(fd, mode);
}

static int cookie_fd(FILE *f)
{
    int fd = -1;
    pthread_mutex_lock(&g_lock);
    for (cookie_file *c = g_cookies; c; c = c->next) {
        if (c->f == f) { fd = c->fd; break; }
    }
    pthread_mutex_unlock(&g_lock);
    return fd;
}
int fileno(FILE *f)
{
    INIT();
    int fd = cookie_fd(f);
    return fd >= 0 ? fd : real_fileno(f);
}
int fileno_unlocked(FILE *f) { return fileno(f); }

/* ---- What the file system says it is ----------------------------------- */

#define MSDOS_MAGIC 0x4d44
#define EXT4_MAGIC 0xEF53
int fstatfs(int fd, struct statfs *b)
{
    INIT();
    int rc = real_fstatfs(fd, b);
    if (rc == 0 && g_fat && fd_watched(fd)) b->f_type = MSDOS_MAGIC;
    else if (rc == 0 && g_quick) b->f_type = EXT4_MAGIC;
    return rc;
}
int fstatfs64(int fd, struct statfs64 *b)
{
    INIT();
    int rc = real_fstatfs64(fd, b);
    if (rc == 0 && g_fat && fd_watched(fd)) b->f_type = MSDOS_MAGIC;
    else if (rc == 0 && g_quick) b->f_type = EXT4_MAGIC;
    return rc;
}
int statfs(const char *p, struct statfs *b)
{
    INIT();
    char abs[PATH_MAX];
    int rc = real_statfs(p, b);
    if (rc == 0 && g_fat && full_path(AT_FDCWD, p, abs) == 0 && watched(abs)) b->f_type = MSDOS_MAGIC;
    else if (rc == 0 && g_quick) b->f_type = EXT4_MAGIC;
    return rc;
}
int statfs64(const char *p, struct statfs64 *b)
{
    INIT();
    char abs[PATH_MAX];
    int rc = real_statfs64(p, b);
    if (rc == 0 && g_fat && full_path(AT_FDCWD, p, abs) == 0 && watched(abs)) b->f_type = MSDOS_MAGIC;
    else if (rc == 0 && g_quick) b->f_type = EXT4_MAGIC;
    return rc;
}

static void fake_free(const char *p, unsigned long frsize, fsblkcnt_t *bfree, fsblkcnt_t *bavail)
{
    char abs[PATH_MAX];
    if (g_free < 0 || !frsize || full_path(AT_FDCWD, p, abs) != 0) return;
    for (int i = 0; i < g_nfree; i++) {
        size_t n = g_free_len[i];
        if (strncmp(abs, g_free_watch[i], n) == 0 && (abs[n] == '\0' || abs[n] == '/')) {
            *bfree = *bavail = (fsblkcnt_t)(g_free / (long long)frsize);
            return;
        }
    }
}
int statvfs(const char *p, struct statvfs *b)
{
    INIT();
    int rc = real_statvfs(p, b);
    if (rc == 0) fake_free(p, b->f_frsize, &b->f_bfree, &b->f_bavail);
    return rc;
}
int statvfs64(const char *p, struct statvfs64 *b)
{
    INIT();
    int rc = real_statvfs64(p, b);
    if (rc == 0) {
        fsblkcnt_t f = (fsblkcnt_t)b->f_bfree, a = (fsblkcnt_t)b->f_bavail;
        fake_free(p, b->f_frsize, &f, &a);
        b->f_bfree = f;
        b->f_bavail = a;
    }
    return rc;
}

/* ---- Calls it cannot follow ------------------------------------------- */

static void unsupported(const char *what, int fd)
{
    pthread_mutex_lock(&g_lock);
    rec("UNSUPPORTED\t%s on %s", what, g_fd_path[fd]);
    pthread_mutex_unlock(&g_lock);
}
void *mmap(void *a, size_t n, int prot, int flags, int fd, off_t off)
{
    INIT();
    if (fd_watched(fd) && (prot & PROT_WRITE) && (flags & MAP_SHARED)) unsupported("mmap for writing", fd);
    return real_mmap(a, n, prot, flags, fd, off);
}
void *mmap64(void *a, size_t n, int prot, int flags, int fd, off64_t off)
{
    INIT();
    if (fd_watched(fd) && (prot & PROT_WRITE) && (flags & MAP_SHARED)) unsupported("mmap for writing", fd);
    return real_mmap64(a, n, prot, flags, fd, off);
}
int fallocate(int fd, int mode, off_t off, off_t len)
{
    INIT();
    if (fd_watched(fd)) unsupported("fallocate", fd);
    return real_fallocate(fd, mode, off, len);
}
int posix_fallocate(int fd, off_t off, off_t len)
{
    INIT();
    if (fd_watched(fd)) unsupported("posix_fallocate", fd);
    return real_posix_fallocate(fd, off, len);
}
ssize_t copy_file_range(int a, loff_t *oa, int b, loff_t *ob, size_t n, unsigned int flags)
{
    INIT();
    if (fd_watched(b)) unsupported("copy_file_range", b);
    return real_copy_file_range(a, oa, b, ob, n, flags);
}
ssize_t sendfile(int out, int in, off_t *off, size_t n)
{
    INIT();
    if (fd_watched(out)) unsupported("sendfile", out);
    return real_sendfile(out, in, off, n);
}
