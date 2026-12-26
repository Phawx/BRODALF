/* Loaded with LD_PRELOAD into brodalf-cli (Linux): the process is killed
 * (SIGKILL, as a power cut or a closed console) at a rename whose new name
 * ends with KILL_AT_RENAME, or has it in it when it starts with '*'. KILL_AT_RENAME_SKIP=N lets the first N such
 * renames happen; KILL_AT_RENAME_WHEN=after kills just after the rename
 * instead of just before it; KILL_AT_RENAME_NOT=<text>: names with that in
 * them do not count. KILL_AT_FLUSH=<end of a name>, with
 * KILL_AT_FLUSH_SKIP=N, kills just after the flush (fsync) of a file whose
 * name ends so, once N such flushes are done: a point where the database
 * was written. Everything else is as usual. For tests/cli_critique_023e.py. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int matches(const char *to)
{
    const char *want = getenv("KILL_AT_RENAME");
    if (!want || !*want || !to) return 0;
    size_t lt = strlen(to), lw = strlen(want);
    if (want[0] == '*' ? !strstr(to, want + 1) : lt < lw || strcmp(to + lt - lw, want) != 0) return 0;
    const char *not = getenv("KILL_AT_RENAME_NOT");
    if (not && *not && strstr(to, not)) return 0;
    static atomic_int seen; /* the names are given by several threads */
    const char *skip = getenv("KILL_AT_RENAME_SKIP");
    return atomic_fetch_add(&seen, 1) >= (skip ? atoi(skip) : 0);
}

static int after(void)
{
    const char *w = getenv("KILL_AT_RENAME_WHEN");
    return w && strcmp(w, "after") == 0;
}

static void die(void)
{
    kill(getpid(), SIGKILL);
    _exit(137);
}

int rename(const char *a, const char *b)
{
    static int (*real)(const char *, const char *);
    if (!real) real = (int (*)(const char *, const char *))dlsym(RTLD_NEXT, "rename");
    int m = matches(b);
    if (m && !after()) die();
    int rc = real(a, b);
    if (m) die();
    return rc;
}

/* A rename that must not replace (platform_posix.c). */
int renameat2(int da, const char *a, int db, const char *b, unsigned int flags)
{
    static int (*real)(int, const char *, int, const char *, unsigned int);
    if (!real) real = (int (*)(int, const char *, int, const char *, unsigned int))dlsym(RTLD_NEXT, "renameat2");
    int m = matches(b);
    if (m && !after()) die();
    int rc = real(da, a, db, b, flags);
    if (m) die();
    return rc;
}

/* The same where the file system has no such rename, a link and an unlink:
 * killed after it, the link is there and the old name too. */
int link(const char *a, const char *b)
{
    static int (*real)(const char *, const char *);
    if (!real) real = (int (*)(const char *, const char *))dlsym(RTLD_NEXT, "link");
    int m = matches(b);
    if (m && !after()) die();
    int rc = real(a, b);
    if (m && rc == 0) unlink(a);
    if (m) die();
    return rc;
}

static void flushed(int fd)
{
    const char *want = getenv("KILL_AT_FLUSH");
    if (!want || !*want) return;
    char link_[64], at[4096];
    snprintf(link_, sizeof(link_), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link_, at, sizeof(at) - 1);
    if (n <= 0) return;
    at[n] = 0;
    size_t lw = strlen(want);
    if ((size_t)n < lw || strcmp(at + n - lw, want) != 0) return;
    static atomic_int seen; /* the names are given by several threads */
    const char *skip = getenv("KILL_AT_FLUSH_SKIP");
    if (seen++ >= (skip ? atoi(skip) : 0)) die();
}

int fsync(int fd)
{
    static int (*real)(int);
    if (!real) real = (int (*)(int))dlsym(RTLD_NEXT, "fsync");
    int rc = real(fd);
    flushed(fd);
    return rc;
}

int fdatasync(int fd)
{
    static int (*real)(int);
    if (!real) real = (int (*)(int))dlsym(RTLD_NEXT, "fdatasync");
    int rc = real(fd);
    flushed(fd);
    return rc;
}
