/* Loaded with LD_PRELOAD into brodalf-cli (Linux): a flush of the folder
 * named by NO_DIR_FLUSH fails with EIO, as a disk that does not confirm a
 * rename in it. Everything else is as usual. For tests/cli_not_confirmed.cmake. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int refused(int fd)
{
    const char *want = getenv("NO_DIR_FLUSH");
    struct stat st;
    if (!want || !*want || fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
    char link[64], path[PATH_MAX], real_want[PATH_MAX];
    snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, path, sizeof(path) - 1);
    if (n < 0) return 0;
    path[n] = '\0';
    if (!realpath(want, real_want)) return 0;
    return strcmp(path, real_want) == 0;
}

int fsync(int fd)
{
    static int (*real)(int);
    if (!real) real = (int (*)(int))dlsym(RTLD_NEXT, "fsync");
    if (refused(fd)) {
        errno = EIO;
        return -1;
    }
    return real(fd);
}

int fdatasync(int fd)
{
    static int (*real)(int);
    if (!real) real = (int (*)(int))dlsym(RTLD_NEXT, "fdatasync");
    if (refused(fd)) {
        errno = EIO;
        return -1;
    }
    return real(fd);
}
