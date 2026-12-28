#ifndef _WIN32

#define _GNU_SOURCE
#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#ifdef __linux__
#include <sys/utsname.h>
#include <sys/vfs.h>
#endif
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/random.h>
#endif

/* A path as the system takes it. Here a backslash is a character like any
 * other, which a file's name may hold ("a\b.txt" is one file): taken for
 * a folder separator it read the wrong file, and wrote copies and restores
 * outside their folders (full pass 0.23.0, U165). */
static char *dup_native(const char *path)
{
    return strdup(path);
}

/* Why the last call failed, never 0. */
static int why(void)
{
    return errno ? errno : EIO;
}

static void fill_stat(const struct stat *sb, bd_stat_t *st)
{
    memset(st, 0, sizeof(*st));
    st->is_dir = S_ISDIR(sb->st_mode);
    st->is_file = S_ISREG(sb->st_mode);
    st->is_link = S_ISLNK(sb->st_mode);
    st->size = st->is_file ? (int64_t)sb->st_size : 0;
#if defined(__APPLE__)
    st->mtime_ns = bd_time_ns((int64_t)sb->st_mtimespec.tv_sec, sb->st_mtimespec.tv_nsec);
    st->btime_ns = bd_time_ns((int64_t)sb->st_birthtimespec.tv_sec, sb->st_birthtimespec.tv_nsec);
    st->ctime_ns = bd_time_ns((int64_t)sb->st_ctimespec.tv_sec, sb->st_ctimespec.tv_nsec);
#else
    st->mtime_ns = bd_time_ns((int64_t)sb->st_mtim.tv_sec, sb->st_mtim.tv_nsec);
    st->ctime_ns = bd_time_ns((int64_t)sb->st_ctim.tv_sec, sb->st_ctim.tv_nsec);
#endif
    /* Taking much less room than its size: holes (or a file system that
     * compresses; bd_file_data_bytes tells them apart). */
    st->sparse = st->is_file && st->size >= BD_HOLES_MIN && (int64_t)sb->st_blocks * 512 + BD_HOLES_MIN <= st->size;
    st->attrs = st->is_file || st->is_dir ? BD_ATTR_POSIX | (sb->st_mode & 0777) : 0;
}

int bd_set_attrs(const char *path, int64_t attrs)
{
    char *p = dup_native(path);
    struct stat sb;
    int rc = p ? lstat(p, &sb) : -1;
    if (rc == 0 && !S_ISLNK(sb.st_mode)) {
        mode_t now = sb.st_mode & 07777, want = now;
        if (attrs & BD_ATTR_POSIX) want = (now & ~(mode_t)0777) | (mode_t)(attrs & 0777);
        else if ((attrs & BD_ATTR_WINDOWS) && (attrs & BD_ATTR_READONLY) && S_ISREG(sb.st_mode)) want = now & ~(mode_t)0222;
        if (want != now) rc = chmod(p, want);
    }
    free(p);
    return rc;
}

int bd_stat_ex(const char *path, bd_stat_t *st)
{
    struct stat sb;
    char *p = dup_native(path);
    if (!p) return -1;
    int rc = lstat(p, &sb);
    int err = errno;
    free(p);
    if (rc != 0) return err == ENOENT || err == ENOTDIR ? 1 : -1;
    fill_stat(&sb, st);
    return 0;
}

char *bd_link_target(const char *path, int *hidden_system)
{
    if (hidden_system) *hidden_system = 0;
    return realpath(path, NULL);
}

int bd_path_is_full(const char *path) { return path && path[0] == '/'; }

char *bd_full_path(const char *path)
{
    if (bd_path_is_full(path)) { /* kept as typed, as 0.13.0 and older kept every path */
        size_t n = strlen(path) + 1;
        char *same = malloc(n);
        if (same) memcpy(same, path, n);
        return same;
    }
    char *cwd = NULL;
    {
        size_t cap = 256;
        for (;;) {
            char *b = realloc(cwd, cap);
            if (!b) { free(cwd); return NULL; }
            cwd = b;
            if (getcwd(cwd, cap)) break;
            if (errno != ERANGE || cap > 65536) { free(cwd); cwd = NULL; break; }
            cap *= 2;
        }
    }
    size_t cl = cwd ? strlen(cwd) : 0, pl = strlen(path);
    char *in = malloc(cl + pl + 2);
    char *out = malloc(cl + pl + 2);
    if (!in || !out) { free(cwd); free(in); free(out); return NULL; }
    if (cwd) { memcpy(in, cwd, cl); in[cl] = '/'; memcpy(in + cl + 1, path, pl + 1); }
    else memcpy(in, path, pl + 1);
    free(cwd);
    if (in[0] != '/') { free(out); return in; } /* no current folder: as typed */
    /* Names one by one: "." dropped, ".." takes the name before it off. */
    size_t n = 0;
    const char *p = in;
    while (*p) {
        while (*p == '/') p++;
        const char *e = p;
        while (*e && *e != '/') e++;
        size_t seg = (size_t)(e - p);
        if (seg == 0 || (seg == 1 && p[0] == '.')) {
        } else if (seg == 2 && p[0] == '.' && p[1] == '.') {
            while (n > 0 && out[n - 1] != '/') n--;
            if (n > 0) n--;
        } else {
            out[n++] = '/';
            memcpy(out + n, p, seg);
            n += seg;
        }
        p = e;
    }
    if (n == 0) out[n++] = '/';
    out[n] = '\0';
    free(in);
    return out;
}

char *bd_real_path(const char *path) { return path ? realpath(path, NULL) : NULL; }

static char *parent_of(const char *path);

int bd_volume_top(const char *path, char **top, int *detachable)
{
    *top = NULL;
    *detachable = 0;
    char *cur = path ? realpath(path, NULL) : NULL;
    struct stat sb;
    if (!cur || stat(cur, &sb) != 0) {
        free(cur);
        return -1;
    }
    /* Up while the folder above is on the same device. */
    while (strcmp(cur, "/") != 0) {
        char *up = parent_of(cur);
        struct stat ub;
        if (!up || stat(up, &ub) != 0 || ub.st_dev != sb.st_dev) {
            free(up);
            break;
        }
        free(cur);
        cur = up;
    }
    static const char *const places[] = {"/media/", "/run/media/", "/mnt/", "/Volumes/"};
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++)
        if (strncmp(cur, places[i], strlen(places[i])) == 0 && cur[strlen(places[i])]) *detachable = 1;
#ifdef __linux__
    struct statfs sf;
    if (!*detachable && statfs(cur, &sf) == 0) {
        static const unsigned long net[] = {
            0x6969ul,     /* NFS */
            0x517Bul,     /* SMB */
            0xFF534D42ul, /* CIFS */
            0xFE534D42ul, /* SMB2 */
            0x65735546ul, /* FUSE: sshfs, ntfs-3g on a USB disk, ... */
            0x01021997ul, /* 9P: WSL's Windows drives, shares into a VM */
            0x5346414Ful, /* AFS */
            0x00C36400ul, /* Ceph */
            0x73757245ul, /* Coda */
        };
        for (size_t i = 0; i < sizeof(net) / sizeof(net[0]); i++)
            if ((unsigned long)sf.f_type == net[i]) *detachable = 1;
    }
#endif
    *top = cur;
    return 0;
}

/* The end of the name in p that begins at from (its '/' or its end). */
static size_t name_end(const char *p, size_t from)
{
    while (p[from] && p[from] != '/') from++;
    return from;
}

int bd_disk_gone(const char *path, char *top, size_t cap)
{
    if (cap) top[0] = '\0';
    char *full = path && *path ? bd_full_path(path) : NULL;
    if (!full) return 0;
    /* Where disks and shares are mounted; under the first two mostly in a
     * folder of the user's: /media/me/STICK. */
    static const struct { const char *dir; int users; } places[] = {
        {"/media", 1}, {"/run/media", 1}, {"/mnt", 0}, {"/Volumes", 0}};
    int gone = 0;
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        size_t n = strlen(places[i].dir);
        if (strncmp(full, places[i].dir, n) != 0 || full[n] != '/') continue;
        struct stat above, here;
        full[n] = '\0';
        int known = stat(full, &above) == 0;
        full[n] = '/';
        /* The mount point: the first folder below, or the second. The last
         * name of the path is the file's. */
        size_t end = name_end(full, n + 1);
        if (!known || !full[end]) break;
        size_t second = name_end(full, end + 1);
        if (places[i].users && full[second]) {
            full[end] = '\0';
            int there = stat(full, &here) == 0;
            full[end] = '/';
            if (there && here.st_dev != above.st_dev) break; /* mounted there */
            end = second;
        }
        full[end] = '\0';
        if (stat(full, &here) != 0) {
            gone = errno == ENOENT || errno == ENOTCONN || errno == EHOSTDOWN || errno == EIO || errno == ENXIO || errno == ENODEV;
        } else if (here.st_dev == above.st_dev) {
            /* A folder with nothing mounted on it is empty, else it is just
             * a folder. */
            DIR *d = opendir(full);
            struct dirent *e;
            gone = d != NULL;
            while (d && gone && (e = readdir(d)) != NULL) gone = strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0;
            if (d) closedir(d);
        }
        break;
    }
    if (gone) snprintf(top, cap, "%s", full);
    free(full);
    return gone;
}

int bd_stat(const char *path, bd_stat_t *st)
{
    return bd_stat_ex(path, st) == 0 ? 0 : -1;
}

int bd_mkdirs(const char *path)
{
    char *p = dup_native(path);
    if (!p) return -1;
    size_t len = strlen(p);
    while (len > 1 && p[len - 1] == '/') p[--len] = '\0';
    /* Most calls are for a folder that is there already (the next file of a
     * backup goes where the last one went): one look instead of a mkdir for
     * every folder above it. */
    struct stat there;
    if (stat(p, &there) == 0 && S_ISDIR(there.st_mode)) {
        free(p);
        return 0;
    }
    for (char *s = p + 1; *s; s++) {
        if (*s != '/') continue;
        *s = '\0';
        if (mkdir(p, 0777) != 0 && errno != EEXIST) { free(p); return -1; }
        *s = '/';
    }
    int rc = (mkdir(p, 0777) == 0 || errno == EEXIST) ? 0 : -1;
    struct stat sb;
    if (rc == 0 && (stat(p, &sb) != 0 || !S_ISDIR(sb.st_mode))) rc = -1;
    free(p);
    return rc;
}

/* The folder part of a path, in a new string ("/a/b" for "/a/b/c"). */
static char *parent_of(const char *path)
{
    const char *slash = strrchr(path, '/');
    if (!slash) return strdup(".");
    if (slash == path) return strdup("/");
    char *d = malloc((size_t)(slash - path) + 1);
    if (d) {
        memcpy(d, path, (size_t)(slash - path));
        d[slash - path] = '\0';
    }
    return d;
}

/* Folders already written out by one call (fsync_up). */
typedef struct {
    char **v;
    size_t n, cap;
} folder_set;

static int folder_set_has(const folder_set *s, const char *p)
{
    for (size_t i = 0; i < s->n; i++)
        if (strcmp(s->v[i], p) == 0) return 1;
    return 0;
}

/* Takes p (freed when it cannot be kept). */
static void folder_set_add(folder_set *s, char *p)
{
    if (s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 16;
        char **v = realloc(s->v, cap * sizeof(*v));
        if (!v) { free(p); return; }
        s->v = v;
        s->cap = cap;
    }
    s->v[s->n++] = p;
}

static void folder_set_free(folder_set *s)
{
    for (size_t i = 0; i < s->n; i++) free(s->v[i]);
    free(s->v);
    s->v = NULL;
    s->n = s->cap = 0;
}

/* fsync the folder at path: 0, or why it could not be (an errno value). */
static int fsync_folder(const char *path)
{
    errno = 0;
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return why();
    int e = fsync(fd) != 0 ? why() : 0;
    close(fd);
    return e;
}

/* Write out the names in the folder dir and in every folder above it on
 * the same file system, up to its top, skipping (and stopping at) one in
 * done. A folder's own name is in the folder above it: a file in a folder
 * that bd_mkdirs made new lasts only when that folder's name, and the name
 * of each new folder above it, lasts too. Without a log (FAT and exFAT),
 * writing out the folder a file is in does not write out those. Folders
 * that are there already cost little: nothing in them waits. A folder
 * above dir that cannot be opened to read is where this stops: nothing of
 * BRODALF's is made in one. 0, or why dir or one above it could not be
 * written out (an errno value). */
static int fsync_up(const char *dir, folder_set *done)
{
    char *cur = realpath(dir, NULL);
    if (!cur) cur = strdup(dir);
    if (!cur) return ENOMEM;
    int e = 0, first = 1;
    dev_t dev = 0;
    while (cur) {
        if (folder_set_has(done, cur)) { free(cur); break; }
        struct stat sb;
        if (stat(cur, &sb) != 0) {
            if (first) e = why();
            free(cur);
            break;
        }
        if (!first && sb.st_dev != dev) { free(cur); break; } /* the one below was the top */
        dev = sb.st_dev;
        int fe = fsync_folder(cur);
        if (fe && (first || (fe != EACCES && fe != EPERM))) e = fe;
        if (fe && !first && (fe == EACCES || fe == EPERM)) { free(cur); break; }
        char *up = strcmp(cur, "/") == 0 ? NULL : parent_of(cur);
        folder_set_add(done, cur);
        cur = up;
        first = 0;
    }
    return e;
}

/* After a rename: the new name lasts (its folder and each one above it,
 * fsync_up), and so does the old one's going (its folder). As on Windows,
 * where renames are written through. A file system that cannot write out
 * a folder at all (EINVAL, ENOTSUP) keeps what it keeps: not an error. */
static int rename_lasts(const char *a, const char *b)
{
    folder_set done = {0};
    char *db = parent_of(b), *da = parent_of(a);
    int e = db ? fsync_up(db, &done) : ENOMEM;
    if (!e && da) {
        char *ra = realpath(da, NULL);
        const char *f = ra ? ra : da;
        if (!folder_set_has(&done, f)) e = fsync_folder(f);
        free(ra);
    }
    free(db);
    free(da);
    folder_set_free(&done);
    if (e == EINVAL || e == ENOTSUP || e == EOPNOTSUPP || e == ENOSYS) e = 0;
    if (e) errno = e;
    return e ? -1 : 0;
}

/* bd_rename_noreplace without waiting on the disk (bd_settle_files writes
 * out a group's new names together). */
static int rename_noreplace_now(const char *a, const char *b)
{
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    /* One call where the file system has it; those that do not say EINVAL. */
    if (renameat2(AT_FDCWD, a, AT_FDCWD, b, RENAME_NOREPLACE) == 0) return 0;
    if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP) return -1;
#endif
    /* link() fails if the target exists, which gives no-replace semantics
     * on filesystems that support hard links; fall back to a check. */
    /* The old name already gone is fine: opening the database removes
     * BRODALF's own second name a cut left (drop_own_second_names). */
    if (link(a, b) == 0) return unlink(a) == 0 || errno == ENOENT ? 0 : -1;
    if (errno == EEXIST) return -1;
    struct stat sb;
    if (lstat(b, &sb) == 0) {
        errno = EEXIST;
        return -1;
    }
    return rename(a, b) == 0 ? 0 : -1;
}

/* rename_noreplace_now for a from that may still have \ in it. */
static int rename_noreplace_now_native(const char *from, const char *b)
{
    char *a = dup_native(from);
    int rc = a ? rename_noreplace_now(a, b) : -1;
    free(a);
    return rc;
}

const char *bd_test_rename_unconfirmed = NULL;

/* After a rename that happened: 0 when its names last, else -2 (errno
 * EIO): renamed, not confirmed. */
static int renamed_lasts(const char *a, const char *b)
{
    size_t lb = strlen(b), lt = bd_test_rename_unconfirmed ? strlen(bd_test_rename_unconfirmed) : 0;
    if (lt && lb >= lt && strcmp(b + lb - lt, bd_test_rename_unconfirmed) == 0) {
        errno = EIO;
        return -2;
    }
    if (rename_lasts(a, b) == 0) return 0;
    errno = EIO;
    return -2;
}

int bd_rename_replace(const char *from, const char *to)
{
    char *a = dup_native(from), *b = dup_native(to);
    int rc = (a && b) ? rename(a, b) : -1;
    if (rc == 0) rc = renamed_lasts(a, b);
    else rc = -1;
    free(a);
    free(b);
    return rc;
}

int bd_rename_noreplace(const char *from, const char *to)
{
    char *a = dup_native(from), *b = dup_native(to);
    int rc = (a && b) ? rename_noreplace_now(a, b) : -1;
    if (rc == 0) rc = renamed_lasts(a, b);
    else rc = -1;
    free(a);
    free(b);
    return rc;
}

int bd_remove(const char *path)
{
    char *p = dup_native(path);
    int rc = p ? remove(p) : -1;
    free(p);
    return rc == 0 ? 0 : -1;
}

int bd_remove_read_only(const char *path)
{
    return bd_remove(path);
}

int bd_rmdir_empty(const char *path)
{
    char *p = dup_native(path);
    int rc = p ? rmdir(p) : -1;
    free(p);
    return rc == 0 ? 0 : -1;
}

int bd_open_elsewhere(const char *path)
{
    int open_elsewhere = 0;
#if defined(__linux__) && defined(F_SETLEASE)
    /* A lease to write is given only when nobody else has the file open. */
    char *p = dup_native(path);
    int fd = p ? open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK) : -1;
    struct statfs fs;
    if (fd >= 0 && fstatfs(fd, &fs) == 0) {
        unsigned long type = (unsigned long)fs.f_type & 0xffffffffUL;
        int net = type == 0x6969UL || type == 0x517BUL || type == 0xFF534D42UL || type == 0xFE534D42UL; /* NFS, SMB */
        if (!net) fcntl(fd, F_SETSIG, SIGURG); /* who opens it meanwhile sends one that is ignored */
        errno = 0;
        if (!net && fcntl(fd, F_SETLEASE, F_WRLCK) == 0) fcntl(fd, F_SETLEASE, F_UNLCK);
        else if (!net && (errno == EAGAIN || errno == EBUSY)) open_elsewhere = 1;
    }
    if (fd >= 0) close(fd);
    free(p);
#else
    (void)path;
#endif
    return open_elsewhere;
}

#ifdef O_PATH
#define FOLDER_AT (O_PATH | O_DIRECTORY | O_CLOEXEC) /* also one that may not be listed */
#else
#define FOLDER_AT (O_RDONLY | O_DIRECTORY | O_CLOEXEC)
#endif

struct bd_held_folder {
    int fd;
    struct stat st;
    char *path;
};

bd_held_folder *bd_hold_folder(const char *path)
{
    bd_held_folder *h = calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->path = dup_native(path);
    h->fd = h->path ? open(h->path, FOLDER_AT) : -1;
    if (h->fd >= 0 && fstat(h->fd, &h->st) == 0) return h;
    bd_release_folder(h);
    return NULL;
}

void bd_release_folder(bd_held_folder *h)
{
    if (!h) return;
    if (h->fd >= 0) close(h->fd);
    free(h->path);
    free(h);
}

int bd_held_there(const bd_held_folder *h)
{
    struct stat now;
    return stat(h->path, &now) == 0 && now.st_dev == h->st.st_dev && now.st_ino == h->st.st_ino;
}

int bd_held_mkdirs(const bd_held_folder *h, const char *path)
{
    char *p = dup_native(path);
    if (!p) return -1;
    size_t top = strlen(h->path);
    while (top > 1 && h->path[top - 1] == '/') top--;
    if (strncmp(p, h->path, top) != 0) {
        free(p);
        errno = EINVAL;
        return -1;
    }
    int at = h->fd, rc = 0;
    char *save = NULL;
    for (char *name = strtok_r(p + top, "/", &save); name; name = strtok_r(NULL, "/", &save)) {
        int next = mkdirat(at, name, 0777) == 0 || errno == EEXIST ? openat(at, name, FOLDER_AT | O_NOFOLLOW) : -1;
        int e = errno;
        if (at != h->fd) close(at);
        at = next;
        errno = e;
        if (at < 0) { rc = -1; break; }
    }
    int e = errno;
    if (at >= 0 && at != h->fd) close(at);
    free(p);
    errno = e;
    return rc;
}

FILE *bd_fopen(const char *path, const char *mode)
{
    char *p = dup_native(path);
    FILE *f = p ? fopen(p, mode) : NULL;
    free(p);
    return f;
}

FILE *bd_fopen_own(const char *path)
{
    return bd_fopen(path, "rb");
}

int bd_file_ident(const char *path, char id[40], int64_t *made_ns)
{
    char *p = dup_native(path);
    struct stat sb;
    int rc = p && lstat(p, &sb) == 0 && sb.st_ino ? 0 : -1;
    *made_ns = 0;
    if (rc == 0) {
        snprintf(id, 40, "%llx", (unsigned long long)sb.st_ino);
#ifdef __APPLE__
        *made_ns = bd_time_ns((int64_t)sb.st_birthtimespec.tv_sec, sb.st_birthtimespec.tv_nsec);
#elif defined(STATX_BTIME)
        struct statx sx;
        if (statx(AT_FDCWD, p, AT_SYMLINK_NOFOLLOW, STATX_BTIME, &sx) == 0 && (sx.stx_mask & STATX_BTIME))
            *made_ns = bd_time_ns((int64_t)sx.stx_btime.tv_sec, sx.stx_btime.tv_nsec);
#endif
    }
    free(p);
    return rc;
}

int bd_same_file(const char *a, const char *b)
{
    char *pa = dup_native(a), *pb = dup_native(b);
    struct stat sa, sb;
    int rc = pa && pb && stat(pa, &sa) == 0 && stat(pb, &sb) == 0 ? (sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino) : -1;
    free(pa);
    free(pb);
    return rc;
}

int bd_file_names(const char *path)
{
    char *p = dup_native(path);
    struct stat st;
    int rc = p && stat(p, &st) == 0 ? (st.st_nlink > 1000000 ? 1000000 : (int)st.st_nlink) : -1;
    free(p);
    return rc;
}

int bd_same_folder(const char *a, const char *b)
{
    /* st_dev tells two mounted disks apart, clones included. */
    return bd_same_file(a, b);
}

FILE *bd_fopen_new(const char *path)
{
    char *p = dup_native(path);
    if (!p) return NULL;
    int fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    free(p);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        int e = errno;
        close(fd);
        errno = e;
    }
    return f;
}

int bd_fsync(FILE *f)
{
    if (fflush(f) != 0) return -1;
    return fsync(fileno(f)) == 0 ? 0 : -1;
}

void bd_drop_cached(const char *path)
{
#ifdef POSIX_FADV_DONTNEED
    char *p = dup_native(path);
    int fd = p ? open(p, O_RDONLY | O_CLOEXEC) : -1;
    free(p);
    if (fd < 0) return;
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    close(fd);
#else
    (void)path;
#endif
}

FILE *bd_fopen_uncached(const char *path)
{
    FILE *f = bd_fopen(path, "rb");
#ifdef POSIX_FADV_DONTNEED
    /* The cache is the file's, not the handle's: dropping it through this
     * handle, before anything is read, does what bd_drop_cached does
     * without opening the file twice. */
    if (f) posix_fadvise(fileno(f), 0, 0, POSIX_FADV_DONTNEED);
#endif
    return f;
}

int bd_set_mtime(FILE *f, int64_t mtime_ns)
{
    if (fflush(f) != 0) return -1;
    struct timespec ts[2];
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT; /* leave the access time alone */
    ts[1].tv_sec = (time_t)(mtime_ns / 1000000000LL);
    ts[1].tv_nsec = (long)(mtime_ns % 1000000000LL);
    if (ts[1].tv_nsec < 0) { ts[1].tv_sec--; ts[1].tv_nsec += 1000000000L; }
    return futimens(fileno(f), ts) == 0 ? 0 : -1;
}

int bd_file_write_on(FILE *f, int64_t at)
{
#if defined(__linux__)
    enum { STEP = 16 << 20 };
    int64_t to = at / STEP * STEP, from = to - STEP;
    if (from < 0 || at - to >= 4 << 20) return 0; /* once a step, in blocks of 4 MiB */
    int fd = fileno(f);
    if (fd < 0) return 0;
    errno = 0;
    int rc = sync_file_range(fd, from, STEP, SYNC_FILE_RANGE_WRITE);
    /* What was begun two steps before: waited for, so that no more than
     * some 48 MiB of the file waits in memory, and let go. */
    if (!rc && from >= 2 * STEP) {
        rc = sync_file_range(fd, from - 2 * STEP, STEP,
                        SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
        int e = errno;
        posix_fadvise(fd, from - 2 * STEP, STEP, POSIX_FADV_DONTNEED);
        errno = e;
    }
    /* A file system that does not do it says something else. */
    return rc && (errno == EIO || errno == ENOSPC || errno == EDQUOT || errno == EROFS) ? -1 : 0;
#else
    (void)f;
    (void)at;
    return 0;
#endif
}

int bd_set_times(FILE *f, int64_t mtime_ns, int64_t btime_ns)
{
    (void)btime_ns; /* no portable way to set a created time here */
    return bd_set_mtime(f, mtime_ns);
}

static volatile int job_low;
void bd_job_power_begin(int low) { job_low = low != 0; }
int bd_job_is_low(void) { return job_low; }
void bd_job_power_end(void) {}
void bd_thread_low_priority(void) {}

#if defined(__linux__)
/* Does syncfs on the file system of fd do what an fsync of each file would?
 * Only where it also has the disk write out its cache and reports a write
 * that failed: ext4, XFS and btrfs, on Linux 5.8 or later (before 5.8,
 * syncfs said nothing of errors). Not FAT, exFAT or NTFS through FUSE,
 * whose syncfs leaves the disk's cache, or the FUSE program, as they are. */
static int syncfs_trusted(int fd)
{
    static int kernel_ok = -1;
    if (kernel_ok < 0) {
        struct utsname u;
        int major = 0, minor = 0;
        kernel_ok = uname(&u) == 0 && sscanf(u.release, "%d.%d", &major, &minor) == 2 &&
                    (major > 5 || (major == 5 && minor >= 8));
    }
    if (!kernel_ok) return 0;
    struct statfs sf;
    if (fstatfs(fd, &sf) != 0) return 0;
    unsigned long t = (unsigned long)sf.f_type;
    return t == 0xEF53ul         /* EXT4_SUPER_MAGIC (ext2, ext3 and ext4) */
           || t == 0x58465342ul  /* XFS_SUPER_MAGIC */
           || t == 0x9123683Eul; /* BTRFS_SUPER_MAGIC */
}
#endif

/* Many files on one file system: one syncfs writes them all out, names
 * and folders included, and has the disk write out its cache, where an
 * fsync each would wait on the disk once per file. A file that is not
 * there fails; a syncfs that fails fails them all. -1 when it does not
 * apply (few files, more than one file system, one whose syncfs cannot be
 * trusted, or not Linux): nothing was done for the files that are there.
 * Otherwise how many failed; failed[i]: 0, or why (an errno value). */
static int one_syncfs(char **paths, size_t n, int *failed)
{
#if defined(__linux__)
    if (n <= 8) return -1;
    dev_t dev = 0;
    int have_dev = 0, same = 1, fd0 = -1;
    for (size_t i = 0; i < n; i++) {
        char *p = dup_native(paths[i]);
        struct stat sb;
        errno = 0;
        failed[i] = !p ? ENOMEM : stat(p, &sb) != 0 ? why() : !S_ISREG(sb.st_mode) ? EISDIR : 0;
        if (!failed[i]) {
            if (!have_dev) {
                dev = sb.st_dev;
                have_dev = 1;
                fd0 = open(p, O_RDONLY | O_CLOEXEC);
            } else if (sb.st_dev != dev) {
                same = 0;
            }
        }
        free(p);
    }
    int bad = 0;
    if (!have_dev) {
        for (size_t i = 0; i < n; i++) bad += failed[i] != 0;
        return bad;
    }
    if (!same || fd0 < 0 || !syncfs_trusted(fd0)) {
        if (fd0 >= 0) close(fd0);
        return -1;
    }
    errno = 0;
    int rc = syncfs(fd0);
    int e = rc != 0 ? why() : 0;
    if (close(fd0) != 0 && !e) e = why();
    for (size_t i = 0; i < n; i++) {
        if (e && !failed[i]) failed[i] = e;
        bad += failed[i] != 0;
    }
    return bad;
#else
    (void)paths;
    (void)n;
    (void)failed;
    return -1;
#endif
}

int bd_fsync_paths(char **paths, size_t n, int *failed)
{
    int bad = one_syncfs(paths, n, failed);
    if (bad >= 0) return bad;
    bad = 0;
    for (size_t i = 0; i < n; i++) {
        char *p = dup_native(paths[i]);
        errno = 0;
        int fd = p ? open(p, O_WRONLY | O_CLOEXEC) : -1;
        int e = !p ? ENOMEM : fd < 0 ? why() : 0;
        free(p);
        if (fd >= 0 && fsync(fd) != 0) e = why();
        if (fd >= 0 && close(fd) != 0 && !e) e = why();
        failed[i] = e;
        bad += e != 0;
    }
    return bad;
}

int bd_fsync_dir(const char *path)
{
    char *p = dup_native(path);
    int fd = p ? open(p, O_RDONLY | O_DIRECTORY) : -1;
    free(p);
    if (fd < 0) return -1;
    int rc = fsync(fd);
    close(fd);
    return rc == 0 ? 0 : -1;
}

long bd_test_removals_made_last = 0;

int bd_removal_lasts(const char *path)
{
    bd_test_removals_made_last++;
    char *p = dup_native(path), *dir = p ? parent_of(p) : NULL;
    int e = dir ? fsync_folder(dir) : ENOMEM;
    free(dir);
    free(p);
    if (e == EINVAL || e == ENOTSUP || e == EOPNOTSUPP || e == ENOSYS) return 1;
    if (e) errno = e;
    return e ? -1 : 0;
}

int bd_fsync_volume(const char *path)
{
    (void)path; /* bd_fsync_dir writes out any folder, whoever made it */
    return 0;
}

int bd_sync_volume(const char *path)
{
    char *p = dup_native(path);
    int fd = p ? open(p, O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1, rc = fd < 0 ? -1 : 0;
    free(p);
#if defined(__linux__)
    if (!rc) rc = syncfs(fd);
#else
    if (!rc) sync();
#endif
    if (fd >= 0) close(fd);
    return rc;
}

void bd_test_folder_flushes(long *done, long *unsupported, long *failed)
{
    *done = *unsupported = *failed = 0;
}

int bd_settle_files(char **from, char **to, size_t n, int *result, int *err)
{
    for (size_t i = 0; i < n; i++) {
        result[i] = -1;
        if (err) err[i] = ENOMEM;
    }
    if (n == 0) return 0;
    int *failed = calloc(n, sizeof(*failed));
    if (!failed) return (int)n;
    bd_fsync_paths(from, n, failed);
    size_t renamed = 0;
    for (size_t i = 0; i < n; i++) {
        if (err) err[i] = failed[i];
        char *b = dup_native(to[i]);
        struct stat sb;
        /* Its temp file gone or unreadable, and a file at its name: one
         * written there meanwhile (another backup to the same drive, say),
         * left alone (critique 0.25.0, 57). */
        if (failed[i]) {
            if (b && lstat(b, &sb) == 0) result[i] = 1;
            free(b);
            continue;
        }
        errno = 0;
        if (b && lstat(b, &sb) == 0) result[i] = 1;
        else if (b && rename_noreplace_now_native(from[i], b) == 0) { result[i] = 0; renamed++; }
        else {
            int e = why();
            if (b && lstat(b, &sb) == 0) result[i] = 1;
            else if (err) err[i] = e;
        }
        free(b);
    }
    free(failed);
    /* The new names: one syncfs for many on one file system, else an fsync
     * of each folder that got one. */
    if (renamed) {
        int ok = 0;
        int tried = 0;
        char **done = malloc(renamed * sizeof(*done));
        int *f2 = calloc(renamed, sizeof(*f2));
        if (done && f2) {
            size_t k = 0;
            for (size_t i = 0; i < n; i++) if (result[i] == 0) done[k++] = to[i];
            int bad = one_syncfs(done, k, f2);
            tried = bad >= 0;
            ok = bad == 0;
        }
        free(done);
        free(f2);
        if (!tried) {
            /* Each folder that got a new name, and the folders above it
             * (fsync_up): one of them may be new too. */
            ok = 1;
            folder_set seen = {0};
            char *last = NULL;
            for (size_t i = 0; i < n; i++) {
                if (result[i] != 0) continue;
                char *native = dup_native(to[i]);
                char *dir = native ? parent_of(native) : NULL;
                free(native);
                if (!dir) ok = 0;
                else if (last && strcmp(dir, last) == 0) free(dir);
                else {
                    if (fsync_up(dir, &seen) != 0) ok = 0;
                    free(last);
                    last = dir;
                }
            }
            free(last);
            folder_set_free(&seen);
        }
        if (!ok)
            for (size_t i = 0; i < n; i++) if (result[i] == 0) result[i] = -2;
    }
    int bad = 0;
    for (size_t i = 0; i < n; i++) bad += result[i] != 0;
    return bad;
}

int bd_read_small(const char *path, int fresh, int64_t want, void *buf, size_t cap, bd_stat_t *st, size_t *got)
{
    memset(st, 0, sizeof(*st));
    *got = 0;
    /* O_NONBLOCK: a pipe put in its place is not waited for. */
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    struct stat sb;
    if (fd < 0) {
        int e = errno;
        if (e == ENOENT || e == ENOTDIR) return 1;
        if (lstat(path, &sb) != 0) return errno == ENOENT || errno == ENOTDIR ? 1 : -1;
        fill_stat(&sb, st);
        errno = e;
        return st->is_file ? -3 : 2;
    }
    int rc = 0;
    if (fstat(fd, &sb) != 0) rc = -1;
    else {
        fill_stat(&sb, st);
        if (!st->is_file || (uint64_t)st->size >= cap || (want >= 0 && st->size != want)) rc = 2;
    }
#ifdef POSIX_FADV_DONTNEED
    if (!rc && fresh) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
    /* To its end, which may have moved since: one byte more is asked for,
     * so one read says it all for a file that stays as it is. */
    size_t n = 0;
    while (!rc) {
        ssize_t k = read(fd, (char *)buf + n, cap - n);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0) rc = -3;
        else if (k == 0) break;
        else if ((n += (size_t)k) == cap) rc = 2; /* it grew */
        else if (n == (size_t)st->size) break;
    }
    int e = errno;
    close(fd);
    errno = e;
    if (!rc) *got = n;
    return rc;
}

int bd_write_new(const char *path, const void *data, size_t n, int64_t mtime_ns, int64_t btime_ns, int keep, bd_new_file *f)
{
    (void)btime_ns; /* no portable way to set a created time here */
    (void)keep;     /* thousands of open files are more than a process may have */
    f->h = -1;
    memset(&f->st, 0, sizeof(f->st));
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) return why();
    int e = 0;
    for (size_t at = 0; at < n && !e;) {
        errno = 0;
        ssize_t k = write(fd, (const char *)data + at, n - at);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) e = errno ? errno : ENOSPC;
        else at += (size_t)k;
    }
    if (!e && mtime_ns != BD_NO_TIME) {
        struct timespec ts[2];
        ts[0].tv_sec = 0;
        ts[0].tv_nsec = UTIME_OMIT;
        ts[1].tv_sec = (time_t)(mtime_ns / 1000000000LL);
        ts[1].tv_nsec = (long)(mtime_ns % 1000000000LL);
        if (ts[1].tv_nsec < 0) { ts[1].tv_sec--; ts[1].tv_nsec += 1000000000L; }
        futimens(fd, ts); /* a file that cannot take them is still a copy */
    }
    struct stat sb;
    if (!e && fstat(fd, &sb) == 0) fill_stat(&sb, &f->st);
    errno = 0;
    if (close(fd) != 0 && !e) e = why();
    if (e) unlink(path);
    return e;
}

void bd_new_file_close(bd_new_file *f)
{
    f->h = -1;
}

struct bd_settler {
    int fd;
    dev_t dev;
    int whole; /* one syncfs does what an fsync of each file would */
};

bd_settler *bd_settler_open(const char *folder)
{
    bd_settler *s = calloc(1, sizeof(*s));
    struct stat sb;
    if (!s) return NULL;
    s->fd = open(folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (s->fd < 0 || fstat(s->fd, &sb) != 0) {
        if (s->fd >= 0) close(s->fd);
        free(s);
        return NULL;
    }
    s->dev = sb.st_dev;
#if defined(__linux__)
    s->whole = syncfs_trusted(s->fd);
#endif
    return s;
}

int bd_settler_exact(const bd_settler *s)
{
    return s && s->whole;
}

void bd_settler_close(bd_settler *s)
{
    if (!s) return;
    close(s->fd);
    free(s);
}

void bd_settle_new(bd_settler *s, bd_settle_item *v, size_t n, int low)
{
    (void)low;
    if (!n) return;
    /* On another disk than the settler's (one mounted in a folder there):
     * the ordinary way, which tells. */
    int whole = s && s->whole && n > 8;
    struct stat sb;
    char *last = NULL;
    for (size_t i = 0; i < n && whole; i++) {
        char *dir = parent_of(v[i].to);
        if (!dir || !last || strcmp(dir, last) != 0) {
            if (!dir || stat(dir, &sb) != 0 || sb.st_dev != s->dev) whole = 0;
            free(last);
            last = dir;
        } else {
            free(dir);
        }
    }
    free(last);
    if (!whole) {
        char **from = calloc(n, sizeof(*from)), **to = calloc(n, sizeof(*to));
        int *res = calloc(n, sizeof(*res)), *err = calloc(n, sizeof(*err));
        int mem = from && to && res && err;
        for (size_t i = 0; i < n && mem; i++) {
            from[i] = v[i].from;
            to[i] = v[i].to;
        }
        if (mem) bd_settle_files(from, to, n, res, err);
        for (size_t i = 0; i < n; i++) {
            v[i].result = mem ? res[i] : -1;
            v[i].err = mem ? err[i] : ENOMEM;
            v[i].known = 0;
        }
        free(from);
        free(to);
        free(res);
        free(err);
        return;
    }
#if defined(__linux__)
    /* As one_syncfs, on a descriptor opened before the first file of the
     * group was written: it tells of every write that failed since. */
    errno = 0;
    int e = syncfs(s->fd) != 0 ? why() : 0;
    int named = 0;
    for (size_t i = 0; i < n; i++) {
        bd_settle_item *t = &v[i];
        t->result = -1;
        t->err = e;
        t->known = 0;
        errno = 0;
        if (!e && rename_noreplace_now(t->from, t->to) == 0) {
            t->result = 0;
            named = 1;
            if (t->file && t->file->st.is_file) {
                t->known = 1;
                t->size = t->file->st.size;
                t->mtime_ns = t->file->st.mtime_ns;
            }
            continue;
        }
        if (!e) t->err = why();
        /* Something at its name: left alone (critique 0.25.0, 57). */
        if (lstat(t->to, &sb) == 0) t->result = 1;
    }
    if (named && syncfs(s->fd) != 0)
        for (size_t i = 0; i < n; i++)
            if (v[i].result == 0) v[i].result = -2;
#endif
}

int bd_create_exclusive(const char *path)
{
    char *p = dup_native(path);
    if (!p) return -1;
    int fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0666);
    free(p);
    if (fd < 0) return errno == EEXIST ? 1 : -1;
    close(fd);
    return 0;
}

typedef struct {
    char **items;
    size_t len, cap;
} str_stack;

static int stack_push(str_stack *s, const char *v)
{
    if (s->len == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 64;
        char **n = realloc(s->items, cap * sizeof(char *));
        if (!n) return -1;
        s->items = n;
        s->cap = cap;
    }
    s->items[s->len] = strdup(v);
    if (!s->items[s->len]) return -1;
    s->len++;
    return 0;
}

const char *bd_test_walk_fail = NULL;

int bd_walk(const char *root, bd_walk_cb cb, bd_walk_err_cb err_cb, void *ctx)
{
    char *base = dup_native(root);
    if (!base) return -1;
    size_t blen = strlen(base);
    while (blen > 1 && base[blen - 1] == '/') base[--blen] = '\0';

    str_stack stack = {0};
    int stop = 0, rc = 0;
    if (stack_push(&stack, "") != 0) { free(base); return -1; }

    while (stack.len > 0 && !stop) {
        char *rel = stack.items[--stack.len];
        size_t rlen = strlen(rel);
        char *dir_path = malloc(blen + rlen + 2);
        if (!dir_path) { free(rel); rc = -1; break; }
        sprintf(dir_path, rlen ? "%s/%s" : "%s", base, rel);

        DIR *d = opendir(dir_path);
        if (!d) {
            if (err_cb) err_cb(ctx, dir_path, strerror(errno));
            free(dir_path);
            free(rel);
            continue;
        }
        /* readdir gives NULL at the end and on an error, telling them apart
         * only by errno, which everything in the loop may change: clear it
         * just before each call. */
        struct dirent *de = NULL;
        int seen = 0, read_err = 0;
        while (!stop) {
            errno = 0;
            if (bd_test_walk_fail && seen >= 1 && strcmp(rel, bd_test_walk_fail) == 0) {
                de = NULL;
                errno = EIO;
            } else {
                de = readdir(d);
            }
            if (!de) { read_err = errno; break; }
            seen++;
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            size_t nlen = strlen(de->d_name);
            char *child_rel = malloc(rlen + nlen + 2);
            char *child_path = malloc(strlen(dir_path) + nlen + 2);
            if (!child_rel || !child_path) { free(child_rel); free(child_path); rc = -1; stop = 1; break; }
            sprintf(child_rel, rlen ? "%s/%s" : "%s%s", rel, de->d_name);
            sprintf(child_path, "%s/%s", dir_path, de->d_name);

            struct stat sb;
            if (lstat(child_path, &sb) != 0) {
                if (errno != ENOENT && err_cb) err_cb(ctx, child_path, strerror(errno));
            } else {
                bd_stat_t st;
                fill_stat(&sb, &st);
                int r = cb(ctx, child_rel, &st);
                if (r == BD_WALK_SKIP) { /* leave the folder out */ }
                else if (r != 0) stop = 1;
                else if (st.is_dir && stack_push(&stack, child_rel) != 0) { rc = -1; stop = 1; }
            }
            free(child_rel);
            free(child_path);
        }
        closedir(d);
        /* What was read is kept; the folder is reported so the scan treats
         * it as not read in full and marks nothing in it deleted. */
        if (read_err && err_cb) err_cb(ctx, dir_path, strerror(read_err));
        free(dir_path);
        free(rel);
    }
    while (stack.len > 0) free(stack.items[--stack.len]);
    free(stack.items);
    free(base);
    return rc;
}

int bd_list_names(const char *folder, int (*fn)(void *ctx, const char *name), void *ctx)
{
    DIR *d = opendir(folder);
    if (!d) return errno == ENOENT || errno == ENOTDIR ? 1 : -1;
    int rc = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno) rc = -1;
            break;
        }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (fn(ctx, e->d_name)) break;
    }
    closedir(d);
    return rc;
}

int bd_list_kinds(const char *folder, int (*fn)(void *ctx, const char *name, int is_dir), void *ctx)
{
    DIR *d = opendir(folder);
    if (!d) return errno == ENOENT || errno == ENOTDIR ? 1 : -1;
    int rc = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno) rc = -1;
            break;
        }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        int is_dir = 0, told = 0;
#ifdef DT_DIR
        is_dir = e->d_type == DT_DIR;
        told = e->d_type != DT_UNKNOWN;
#endif
        if (!told) { /* the file system does not list it */
            struct stat st;
            is_dir = fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode);
        }
        if (fn(ctx, e->d_name, is_dir)) break;
    }
    closedir(d);
    return rc;
}

char *bd_fold_case(const char *s)
{
    char *r = strdup(s);
    if (!r) return NULL;
    for (char *p = r; *p; p++)
        if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
    return r;
}

void bd_secret_lock(void *p, size_t n)
{
    mlock(p, n);
}

void bd_secret_unlock(void *p, size_t n)
{
    munlock(p, n);
}

void bd_no_crash_dumps_of_memory(void)
{
    struct rlimit none = {0, 0};
    setrlimit(RLIMIT_CORE, &none);
}

int bd_random_bytes(void *buf, size_t n)
{
#if defined(__linux__)
    size_t got = 0;
    while (got < n) {
        ssize_t r = getrandom((char *)buf + got, n - got, 0);
        if (r < 0) { if (errno == EINTR) continue; break; }
        got += (size_t)r;
    }
    if (got == n) return 0;
#endif
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return -1;
    size_t r = fread(buf, 1, n, f);
    fclose(f);
    return r == n ? 0 : -1;
}

int64_t bd_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 + bd_test_clock_ms;
}

int64_t bd_ticks_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

int bd_temp_dir(char *out, size_t out_len)
{
    const char *t = getenv("TMPDIR");
    if (!t || !*t) t = "/tmp";
    size_t len = strlen(t);
    while (len > 1 && t[len - 1] == '/') len--;
    if (len + 1 > out_len) return -1;
    memcpy(out, t, len);
    out[len] = '\0';
    return 0;
}

char *bd_program_path(void)
{
#ifdef __linux__
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0 || (size_t)n >= sizeof(buf) - 1) return NULL;
    buf[n] = '\0';
    return strdup(buf);
#else
    return NULL;
#endif
}

int bd_on_ram_disk(const char *path)
{
    if (!path || !*path) return -1;
#ifdef __linux__
    struct statfs sf;
    char *p = dup_native(path);
    int rc = p ? statfs(p, &sf) : -1;
    free(p);
    if (rc != 0) return -1;
    return (unsigned long)sf.f_type == 0x01021994UL || (unsigned long)sf.f_type == 0x858458f6UL;
#else
    bd_stat_t st;
    return bd_stat(path, &st) == 0 ? 0 : -1;
#endif
}

int (*bd_test_disk_space)(const char *path, int64_t *total_bytes, int64_t *free_bytes) = NULL;

int bd_disk_space(const char *path, int64_t *total_bytes, int64_t *free_bytes)
{
    if (bd_test_disk_space && bd_test_disk_space(path, total_bytes, free_bytes) == 0) return 0;
    struct statvfs sv;
    char *p = dup_native(path);
    int rc = p ? statvfs(p, &sv) : -1;
    free(p);
    if (rc != 0) return -1;
    *total_bytes = (int64_t)sv.f_blocks * (int64_t)sv.f_frsize;
    *free_bytes = (int64_t)sv.f_bavail * (int64_t)sv.f_frsize;
    return 0;
}

int bd_fs_folders_take_room(const char *dir)
{
    struct stat st;
    char *p = dup_native(dir);
    int rc = p ? stat(p, &st) : -1;
    free(p);
    return rc != 0 || st.st_blocks > 0;
}

int64_t bd_fs_cluster_bytes(const char *path)
{
    struct statvfs sv;
    char *p = dup_native(path);
    int rc = p ? statvfs(p, &sv) : -1;
    free(p);
    if (rc != 0) return 0;
    return sv.f_frsize ? (int64_t)sv.f_frsize : (int64_t)sv.f_bsize;
}

/* The data ranges, as SEEK_DATA and SEEK_HOLE give them; where the file
 * system cannot say, the room the file takes. */
int64_t bd_file_data_bytes(const char *path)
{
    char *p = dup_native(path);
    int fd = p ? open(p, O_RDONLY | O_CLOEXEC) : -1;
    free(p);
    if (fd < 0) return -1;
    struct stat sb;
    int64_t data = -1;
    if (fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode)) {
#ifdef SEEK_DATA
        off_t at = 0, end = sb.st_size;
        data = 0;
        while (at < end) {
            off_t d = lseek(fd, at, SEEK_DATA);
            if (d < 0) {
                if (errno != ENXIO) data = -1; /* ENXIO: no data after at */
                break;
            }
            off_t h = lseek(fd, d, SEEK_HOLE);
            if (h < 0) { data = -1; break; }
            if (h > end) h = end;
            if (h > d) data += (int64_t)(h - d);
            at = h > d ? h : d + 1;
        }
#endif
        if (data < 0) {
            data = (int64_t)sb.st_blocks * 512;
            if (data > (int64_t)sb.st_size) data = (int64_t)sb.st_size;
        }
    }
    close(fd);
    return data;
}

/* A file left with a gap where nothing was written has a hole there on any
 * file system that keeps them. */
int bd_file_allow_holes(FILE *f)
{
    (void)f;
    return 0;
}

int bd_file_skip(FILE *f, int64_t n)
{
    return fseeko(f, (off_t)n, SEEK_CUR) == 0 ? 0 : -1;
}

int bd_fs_keeps_holes(const char *path)
{
#ifdef __linux__
    char fs[16];
    return bd_fs_name(path, fs, sizeof(fs)) == 0 && strcmp(fs, "other") == 0;
#else
    (void)path;
    return 0;
#endif
}

int64_t bd_change_time(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0 ? st.ctime_ns : 0;
}

/* File compression is Windows' own (NTFS): nothing to do elsewhere. */
int bd_fs_name(const char *path, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
#ifdef __linux__
    char *p = dup_native(path);
    if (!p) return -1;
    struct statfs sf;
    int rc = statfs(p, &sf);
    free(p);
    if (rc != 0) return -1;
    const char *name = "other";
    if ((unsigned long)sf.f_type == 0x4d44ul) name = "FAT";              /* MSDOS_SUPER_MAGIC: FAT12, 16 or 32 */
    else if ((unsigned long)sf.f_type == 0x2011bab0ul) name = "exFAT";   /* EXFAT_SUPER_MAGIC */
    if (strlen(name) >= cap) return -1;
    strcpy(out, name);
    return 0;
#else
    (void)path;
    return -1;
#endif
}

int bd_volume_locked(const char *path)
{
    (void)path;
    return 0;
}

/* No portable way to ask: Linux keeps a FAT volume's "not unmounted
 * cleanly" mark to itself (it only logs it as it mounts), and reading the
 * boot sector needs the raw device. Cannot tell, so Brodalf does as it
 * always did. Tests stand in for it with bd_test_volume_needs_check. */
int bd_volume_needs_check(const char *path)
{
    (void)path;
    return -1;
}

int bd_fs_can_compress(const char *path)
{
    (void)path;
    return 0;
}

int bd_fs_compressed(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0 ? 0 : -1;
}

int bd_fs_set_compressed(const char *path, int on)
{
    (void)path;
    (void)on;
    return -1;
}

int bd_file_set_compressed(FILE *f, int on)
{
    (void)f;
    (void)on;
    return -1;
}

int64_t bd_fs_size_on_disk(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (int64_t)st.st_blocks * 512;
}

void bd_sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

int bd_open_was_in_use(void)
{
    return 0;
}

void bd_open_in_use_is(int in_use) { (void)in_use; }

void bd_note_read_error(void)
{
}

int bd_open_to_write_elsewhere(const char *path)
{
#if defined(__linux__) && defined(F_SETLEASE)
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) return -1;
    /* A read lease is only given while nobody has the file open to write.
     * Should a program open it so before the lease is let go, the signal
     * for that is one that does nothing here. */
    int r = -1;
    if (fcntl(fd, F_SETSIG, SIGURG) == 0) {
        if (fcntl(fd, F_SETLEASE, F_RDLCK) == 0) {
            fcntl(fd, F_SETLEASE, F_UNLCK);
            r = 0;
        } else if (errno == EAGAIN) {
            r = 1;
        }
    }
    close(fd);
    return r;
#else
    (void)path;
    return -1;
#endif
}

/* ---- Threads ------------------------------------------------------------ */

struct bd_thread { pthread_t t; bd_thread_fn fn; void *arg; };
struct bd_mutex { pthread_mutex_t m; };
struct bd_cond { pthread_cond_t c; };

static void *thread_main(void *p)
{
    bd_thread *t = p;
    t->fn(t->arg);
    return NULL;
}

bd_thread *bd_thread_start(bd_thread_fn fn, void *arg)
{
    bd_thread *t = malloc(sizeof(*t));
    if (!t) return NULL;
    t->fn = fn;
    t->arg = arg;
    if (pthread_create(&t->t, NULL, thread_main, t) != 0) { free(t); return NULL; }
    return t;
}

void bd_thread_join(bd_thread *t)
{
    if (!t) return;
    pthread_join(t->t, NULL);
    free(t);
}

bd_mutex *bd_mutex_new(void)
{
    bd_mutex *m = malloc(sizeof(*m));
    if (m && pthread_mutex_init(&m->m, NULL) != 0) { free(m); m = NULL; }
    return m;
}

void bd_mutex_free(bd_mutex *m)
{
    if (!m) return;
    pthread_mutex_destroy(&m->m);
    free(m);
}

void bd_mutex_lock(bd_mutex *m) { pthread_mutex_lock(&m->m); }
void bd_mutex_unlock(bd_mutex *m) { pthread_mutex_unlock(&m->m); }

bd_cond *bd_cond_new(void)
{
    bd_cond *c = malloc(sizeof(*c));
    if (c && pthread_cond_init(&c->c, NULL) != 0) { free(c); c = NULL; }
    return c;
}

void bd_cond_free(bd_cond *c)
{
    if (!c) return;
    pthread_cond_destroy(&c->c);
    free(c);
}

void bd_cond_wait(bd_cond *c, bd_mutex *m) { pthread_cond_wait(&c->c, &m->m); }
void bd_cond_signal(bd_cond *c) { pthread_cond_signal(&c->c); }
void bd_cond_broadcast(bd_cond *c) { pthread_cond_broadcast(&c->c); }

int bd_cpu_count(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

unsigned bd_drive_letters(void) { return 0; }

/* The lock file holds "<process id> <computer name>" and is held with
 * flock() while the catalog is open; the kernel lets go of that when the
 * process ends, crash or not, so a lock file left behind is taken over.
 * On a disk with no room for that line it stays empty: a restore must run
 * there too.
 * Where flock() is not there (some network folders) the process id is
 * checked instead: a lock whose process no longer runs on this computer is
 * taken over too. A lock from another computer is never taken over. */
typedef struct {
    int fd;
} posix_lock;

static void lock_host(char *out, size_t cap)
{
    if (gethostname(out, cap) != 0) out[0] = 0;
    out[cap - 1] = 0;
    for (char *c = out; *c; c++)
        if (*c == ' ' || *c == '\n') *c = '_';
}

int bd_catalog_lock_take(const char *catalog_path, const char *lock_path, void **handle)
{
    (void)catalog_path;
    *handle = NULL;
    char *p = dup_native(lock_path);
    if (!p) return -1;
    char me[256];
    lock_host(me, sizeof(me));
    for (int attempt = 0; attempt < 5; attempt++) {
        int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
        if (fd < 0) {
            free(p);
            return -1;
        }
        int flocked = 1;
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            if (errno == EWOULDBLOCK || errno == EINTR) {
                close(fd);
                free(p);
                return 1;
            }
            flocked = 0; /* not supported here: go by the process id */
        }
        /* Another process may have removed the file (released it) and a
         * third made a new one between our open and our lock. */
        struct stat a, b;
        if (fstat(fd, &a) != 0 || stat(p, &b) != 0 || a.st_ino != b.st_ino || a.st_dev != b.st_dev) {
            close(fd);
            continue;
        }
        char buf[300];
        ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
        buf[n > 0 ? n : 0] = 0;
        long pid = 0;
        char host[256] = "";
        if (n > 0 && sscanf(buf, "%ld %255s", &pid, host) >= 1 && pid > 0 && pid != (long)getpid()) {
            if (host[0] && strcmp(host, me) != 0) {
                /* Another computer's: its process cannot be looked at. */
                close(fd);
                free(p);
                return 2;
            }
            if (kill((pid_t)pid, 0) == 0 || errno == EPERM) {
                if (!flocked) {
                    close(fd);
                    free(p);
                    return 1;
                }
                /* Held by flock() by nobody, yet the process runs: an
                 * older BRODALF that did not flock(), or a new process
                 * that reused the number. The flock() is what counts. */
            }
        }
        char line[300];
        int len = snprintf(line, sizeof(line), "%ld %s\n", (long)getpid(), me);
        errno = 0;
        if (ftruncate(fd, 0) != 0 || pwrite(fd, line, (size_t)len, 0) != (ssize_t)len) {
            int e = errno ? errno : ENOSPC;
            if (flocked && (e == ENOSPC || e == EDQUOT) && ftruncate(fd, 0) == 0) goto held; /* empty, it is held all the same */
            /* The lock file is held by nobody, and is not left behind
             * (critique 0.23.0, U210). */
            unlink(p);
            close(fd);
            free(p);
            errno = e;
            return -1;
        }
held:;
        posix_lock *h = malloc(sizeof(*h));
        if (!h) {
            close(fd);
            free(p);
            return -1;
        }
        h->fd = fd;
        *handle = h;
        free(p);
        return 0;
    }
    free(p);
    return 1;
}

void bd_catalog_lock_release(void *handle, const char *lock_path)
{
    if (!handle) return;
    posix_lock *h = handle;
    /* Removed while still held, so nobody takes a file about to go. */
    bd_remove(lock_path);
    close(h->fd);
    free(h);
}

int bd_journal_now(const char *folder, bd_journal_at *at)
{
    (void)folder;
    (void)at;
    return -1;
}

int bd_journal_rewritten(const char *folder, const bd_journal_at *from, uint64_t (**ids)[2], size_t *n)
{
    (void)folder;
    (void)from;
    *ids = NULL;
    *n = 0;
    return -1;
}

#endif
