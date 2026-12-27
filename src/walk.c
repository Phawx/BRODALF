#ifndef _WIN32
#define _GNU_SOURCE
#else
#define WIN32_LEAN_AND_MEAN
#endif
#include "walk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#endif
#endif

/* How it works. Every folder known and not yet told is a node in one list,
 * in the order they will be told: when a folder has been read, the folders in
 * it go right after it. The caller's thread takes the first, waits until it
 * is read (or reads it), tells it, and goes on. The other threads read the
 * first folders nobody has read yet, so what is read ahead is always what is
 * told next. A folder with many entries is also shared out: once its names
 * are listed, asking the system about each is done by whoever is idle.
 * One lock guards all of it; no system call is made under it. */

enum {
    THREADS_MAX = 32,
    SHARE_FROM = 192, /* entries to ask about from which a folder is shared out */
    SHARE_TAKE = 48,  /* taken at a time */
    ALONE_FOLDERS = 3 /* folders read before a second thread is started: most walks are that small */
};
#define AHEAD_BYTES ((size_t)32 * 1024 * 1024)

/* An entry while its folder is read. */
typedef struct {
    bd_walk_entry e;
    size_t name_at; /* in names */
#ifdef _WIN32
    size_t wide_at; /* in wide, for asking the file */
    uint32_t wide_len;
    int ask;
#endif
    int err; /* POSIX: why it could not be looked at */
    int gone;
} item;

/* A volume entered through a folder it is mounted in, or the one the walk
 * began in, and the one it was entered from (Windows). */
typedef struct volume_in volume_in;

typedef enum { N_PENDING, N_READING, N_READY } node_state;

typedef struct node node;
struct node {
    node *prev, *next;   /* every folder not yet told, in order */
    node *uprev, *unext; /* of those, the ones not read yet or being read */
    node_state state;
    int dropped; /* not to be told, and being read: its reader frees it */
    char *rel;
    int mounted;   /* Windows: a volume is mounted here */
    int fresh;     /* Windows: ask what volume it is on, not its parent */
    int listing;   /* Windows: listing_kind, how */
    int how;
    uint64_t volume;
    volume_in *in;
    /* Read: */
    char *path;
    item *items; /* while reading */
    size_t n, cap;
    char *names;
    size_t names_len, names_cap;
    bd_walk_entry *e;
    bd_walk_error *errors;
    size_t n_errors, cap_errors;
    int whole;
    node **kids; /* the folders to enter, each with its place in e */
    size_t *kid_at;
    size_t n_kids;
    size_t bytes;
    /* Shared out: */
    node *jnext;
    size_t ask_next; /* the next entry nobody has taken */
    int askers;      /* threads at it, the reader not counted */
#ifdef _WIN32
    HANDLE dir;
    wchar_t *wide;
    size_t wide_n, wide_cap;
#else
    int dir;
    uint32_t *order; /* entries by inode number: the order they lie in on the disk */
#endif
};

typedef struct {
    bd_walk_opts o;
    char *base;
    size_t blen;
    size_t ahead_max;
    bd_mutex *m;
    bd_cond *work;  /* something to read or ask, or stopping */
    bd_cond *ready; /* the first folder has been read; or a shared-out one is done */
    node *head;
    node *uhead;
    node *jobs; /* folders shared out */
    size_t ahead;
    int folders_read;
    int idle, waiting;
    int started, max_started;
    bd_thread *t[THREADS_MAX];
    volatile long stop;
    int oom;
#ifdef _WIN32
    volume_in *volumes; /* all, to free them */
    volume_in *root_volume;
#endif
} walker;

static int stopping(walker *w)
{
    if (bd_flag_get(&w->stop)) return 1;
    if (w->o.stop && bd_flag_get(w->o.stop)) return 1;
    return 0;
}

static void out_of_memory(walker *w)
{
    bd_mutex_lock(w->m);
    w->oom = 1;
    bd_mutex_unlock(w->m);
    bd_flag_set(&w->stop, 1);
}

/* ---- A folder's contents ---------------------------------------------------- */

static void *grown(void *p, size_t *cap, size_t need, size_t size)
{
    if (need <= *cap) return p;
    size_t c = *cap ? *cap * 2 : 64;
    while (c < need) c *= 2;
    void *n = realloc(p, c * size);
    if (n) *cap = c;
    return n;
}

/* Room for one more entry with a name of up to len bytes and its 0. NULL:
 * out of memory. */
static item *add_item(node *d, size_t len, char **name)
{
    item *it = grown(d->items, &d->cap, d->n + 1, sizeof(item));
    if (!it) return NULL;
    d->items = it;
    char *nm = grown(d->names, &d->names_cap, d->names_len + len + 1, 1);
    if (!nm) return NULL;
    d->names = nm;
    it += d->n;
    memset(it, 0, sizeof(*it));
    it->name_at = d->names_len;
    *name = nm + d->names_len;
    d->n++;
    return it;
}

/* The name just written is len bytes long. */
static void name_done(node *d, item *it, size_t len)
{
    d->names[it->name_at + len] = '\0';
    it->e.name_len = len;
    d->names_len = it->name_at + len + 1;
}

static int add_error(node *d, const char *path, const char *name, const char *message)
{
    bd_walk_error *e = grown(d->errors, &d->cap_errors, d->n_errors + 1, sizeof(*e));
    if (!e) return -1;
    d->errors = e;
    size_t pl = strlen(path), nl = name ? strlen(name) + 1 : 0, ml = strlen(message);
    char *s = malloc(pl + nl + 1 + ml + 1);
    if (!s) return -1;
    memcpy(s, path, pl);
    if (name) {
        s[pl] = '/';
        memcpy(s + pl + 1, name, nl - 1);
    }
    s[pl + nl] = '\0';
    memcpy(s + pl + nl + 1, message, ml + 1);
    d->errors[d->n_errors].path = s;
    d->errors[d->n_errors].message = s + pl + nl + 1;
    d->n_errors++;
    d->whole = 0;
    return 0;
}

static void node_free(node *d)
{
    if (!d) return;
    for (size_t i = 0; i < d->n_errors; i++) free((char *)d->errors[i].path);
    free(d->errors);
    free(d->rel);
    free(d->path);
    free(d->items);
    free(d->names);
    free(d->e);
    free(d->kids);
    free(d->kid_at);
#ifdef _WIN32
    free(d->wide);
#else
    free(d->order);
#endif
    free(d);
}

typedef struct {
    uint64_t first; /* the name's first 8 bytes, as a number */
    const char *name;
    size_t at;
} sort_key;

static int by_name(const void *a, const void *b)
{
    const sort_key *x = a, *y = b;
    if (x->first != y->first) return x->first < y->first ? -1 : 1;
    return strcmp(x->name, y->name);
}

/* The entries in the order of their names, without those gone. 0 or -1. */
static int put_in_order(node *d)
{
    sort_key *k = malloc((d->n ? d->n : 1) * sizeof(*k));
    d->e = malloc((d->n ? d->n : 1) * sizeof(*d->e));
    if (!k || !d->e) { free(k); return -1; }
    size_t n = 0;
    int sorted = 1;
    for (size_t i = 0; i < d->n; i++) {
        item *it = &d->items[i];
        if (it->gone) continue;
        const unsigned char *s = (const unsigned char *)d->names + it->name_at;
        uint64_t f = 0;
        for (size_t c = 0; c < 8; c++) f = f << 8 | (c < it->e.name_len ? s[c] : 0);
        k[n].first = f;
        k[n].name = (const char *)s;
        k[n].at = i;
        if (n && sorted && by_name(&k[n - 1], &k[n]) > 0) sorted = 0;
        n++;
    }
    if (!sorted) qsort(k, n, sizeof(*k), by_name);
    size_t kept = 0;
    int rc = 0;
#ifndef _WIN32
    for (size_t i = 0; i < n && !rc; i++) {
        const item *it = &d->items[k[i].at];
        if (it->err) rc = add_error(d, d->path, k[i].name, strerror(it->err));
    }
#endif
    for (size_t i = 0; i < n; i++) {
        const item *it = &d->items[k[i].at];
        if (it->err) continue;
        d->e[kept] = it->e;
        d->e[kept++].name = k[i].name;
    }
    free(k);
    free(d->items);
    d->items = NULL;
    d->n = kept;
    return rc;
}

/* ---- Sharing out the asking -------------------------------------------------- */

static void ask_some(walker *w, node *d, size_t from, size_t to);

/* Take entries of d until none is left. Called and left with the lock held. */
static void ask_on(walker *w, node *d)
{
    while (d->ask_next < d->n && !stopping(w)) {
        size_t from = d->ask_next, to = from + SHARE_TAKE < d->n ? from + SHARE_TAKE : d->n;
        d->ask_next = to;
        bd_mutex_unlock(w->m);
        ask_some(w, d, from, to);
        bd_mutex_lock(w->m);
    }
}

static node *job_left(walker *w)
{
    for (node *d = w->jobs; d; d = d->jnext)
        if (d->ask_next < d->n) return d;
    return NULL;
}

static void job_help(walker *w, node *d)
{
    d->askers++;
    ask_on(w, d);
    if (--d->askers == 0 && w->waiting) bd_cond_broadcast(w->ready);
}

static void reader_thread(void *arg);

/* There is work for up to n more threads. With the lock held. */
static void call_help(walker *w, size_t n)
{
    int k = w->idle;
    for (; n && k; n--, k--) bd_cond_signal(w->work);
    while (n && w->started < w->max_started) {
        w->t[w->started] = bd_thread_start(reader_thread, w);
        if (!w->t[w->started]) {
            w->max_started = w->started; /* the system gives no more */
            break;
        }
        w->started++;
        n--;
    }
}

/* Ask about every entry of d. */
static void ask_all(walker *w, node *d, size_t asks)
{
    if (asks < SHARE_FROM || w->max_started == 0) {
        for (size_t i = 0; i < d->n && !stopping(w); i += SHARE_TAKE)
            ask_some(w, d, i, i + SHARE_TAKE < d->n ? i + SHARE_TAKE : d->n);
        return;
    }
    bd_mutex_lock(w->m);
    d->ask_next = 0;
    d->jnext = w->jobs;
    w->jobs = d;
    call_help(w, (d->n - 1) / SHARE_TAKE);
    ask_on(w, d);
    node **p = &w->jobs;
    while (*p != d) p = &(*p)->jnext;
    *p = d->jnext;
    while (d->askers) {
        w->waiting++;
        bd_cond_wait(w->ready, w->m);
        w->waiting--;
    }
    bd_mutex_unlock(w->m);
}

/* ---- What the system says of a folder --------------------------------------- */

#ifndef _WIN32

static void from_stat(const struct stat *sb, bd_walk_entry *e)
{
    bd_stat_t *st = &e->st;
    st->is_dir = S_ISDIR(sb->st_mode);
    st->is_file = S_ISREG(sb->st_mode);
    st->is_link = S_ISLNK(sb->st_mode);
    st->size = st->is_file ? (int64_t)sb->st_size : 0;
#if defined(__APPLE__)
    st->mtime_ns = bd_time_ns((int64_t)sb->st_mtimespec.tv_sec, sb->st_mtimespec.tv_nsec);
    e->btime_ns = st->btime_ns = bd_time_ns((int64_t)sb->st_birthtimespec.tv_sec, sb->st_birthtimespec.tv_nsec);
    st->ctime_ns = bd_time_ns((int64_t)sb->st_ctimespec.tv_sec, sb->st_ctimespec.tv_nsec);
#else
    st->mtime_ns = bd_time_ns((int64_t)sb->st_mtim.tv_sec, sb->st_mtim.tv_nsec);
    st->ctime_ns = bd_time_ns((int64_t)sb->st_ctim.tv_sec, sb->st_ctim.tv_nsec);
#endif
    e->allocated = (int64_t)sb->st_blocks * 512;
    st->sparse = st->is_file && st->size >= BD_HOLES_MIN && e->allocated + BD_HOLES_MIN <= st->size;
    st->attrs = st->is_file || st->is_dir ? BD_ATTR_POSIX | (sb->st_mode & 0777) : 0;
    e->attrs = (uint32_t)sb->st_mode;
    e->links = (uint32_t)sb->st_nlink;
    e->volume = (uint64_t)sb->st_dev;
    e->id[0] = (uint64_t)sb->st_ino;
}

#if defined(__linux__) && defined(STATX_BASIC_STATS)
static volatile long no_statx; /* an old kernel, or a sandbox that forbids it */

/* 0, or errno. */
static int ask_statx(int dir, const char *name, bd_walk_entry *e)
{
    struct statx sx;
    /* What stat asks, and when it was made. */
    if (statx(dir, name, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT, STATX_BASIC_STATS | STATX_BTIME, &sx) != 0) return errno;
    bd_stat_t *st = &e->st;
    st->is_dir = S_ISDIR(sx.stx_mode);
    st->is_file = S_ISREG(sx.stx_mode);
    st->is_link = S_ISLNK(sx.stx_mode);
    st->size = st->is_file ? (int64_t)sx.stx_size : 0;
    st->mtime_ns = bd_time_ns((int64_t)sx.stx_mtime.tv_sec, sx.stx_mtime.tv_nsec);
    st->ctime_ns = bd_time_ns((int64_t)sx.stx_ctime.tv_sec, sx.stx_ctime.tv_nsec);
    if (sx.stx_mask & STATX_BTIME) e->btime_ns = bd_time_ns((int64_t)sx.stx_btime.tv_sec, sx.stx_btime.tv_nsec);
    e->allocated = (int64_t)sx.stx_blocks * 512;
    st->sparse = st->is_file && st->size >= BD_HOLES_MIN && e->allocated + BD_HOLES_MIN <= st->size;
    st->attrs = st->is_file || st->is_dir ? BD_ATTR_POSIX | (sx.stx_mode & 0777) : 0;
    e->attrs = sx.stx_mode;
    e->links = sx.stx_nlink;
    e->volume = (uint64_t)makedev(sx.stx_dev_major, sx.stx_dev_minor);
    e->id[0] = sx.stx_ino;
    return 0;
}
#endif

static int ask_one(int dir, const char *name, bd_walk_entry *e)
{
#if defined(__linux__) && defined(STATX_BASIC_STATS)
    if (!bd_flag_get(&no_statx)) {
        int err = ask_statx(dir, name, e);
        if (err != ENOSYS && err != EPERM) return err;
        bd_flag_set(&no_statx, 1);
    }
#endif
    struct stat sb;
    int flags = AT_SYMLINK_NOFOLLOW;
#ifdef AT_NO_AUTOMOUNT
    flags |= AT_NO_AUTOMOUNT;
#endif
    if (fstatat(dir, name, &sb, flags) != 0) return errno ? errno : EIO;
    from_stat(&sb, e);
    return 0;
}

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static void ask_some(walker *w, node *d, size_t from, size_t to)
{
    size_t dl = strlen(d->path);
    for (size_t i = from; i < to; i++) {
        item *it = &d->items[d->order ? d->order[i] : i];
        /* Nothing else can reach a path longer than the system takes, so it
         * is told as that, though it could be looked at from here. */
        it->err = dl + 1 + it->e.name_len >= PATH_MAX ? ENAMETOOLONG : ask_one(d->dir, d->names + it->name_at, &it->e);
        if (it->err == ENOENT) it->gone = 1;
    }
    (void)w;
}

typedef struct { uint64_t ino; uint32_t at; } ino_key;

static int by_ino(const void *a, const void *b)
{
    const ino_key *x = a, *y = b;
    return x->ino < y->ino ? -1 : x->ino > y->ino;
}

static int add_name(node *d, const char *name, uint64_t ino)
{
    if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) return 0;
    size_t len = strlen(name);
    char *to;
    item *it = add_item(d, len, &to);
    if (!it) return -1;
    memcpy(to, name, len);
    name_done(d, it, len);
    it->e.id[0] = ino;
    return 0;
}

/* The names in the folder: 0, an errno the reading stopped with, or -1 out of
 * memory. */
static int list_names(walker *w, node *d)
{
    int fails = bd_test_walk_fail && strcmp(d->rel, bd_test_walk_fail) == 0;
#ifdef __linux__
    typedef struct {
        uint64_t ino;
        int64_t off;
        unsigned short len;
        unsigned char type;
        char name[1];
    } kernel_entry; /* struct linux_dirent64 */
    enum { BATCH = 64 * 1024 };
    char *buf = malloc(BATCH);
    if (!buf) return -1;
    int rc = 0;
    while (!stopping(w)) {
        long got = syscall(SYS_getdents64, d->dir, buf, (size_t)BATCH);
        if (got < 0) { rc = errno ? errno : EIO; break; }
        if (got == 0) break;
        for (long at = 0; at < got && !rc;) {
            const kernel_entry *k = (const kernel_entry *)(buf + at);
            at += k->len;
            rc = add_name(d, k->name, k->ino);
            if (fails && !rc) rc = EIO;
        }
        if (rc) break;
    }
    free(buf);
    return rc;
#else
    int copy = dup(d->dir);
    DIR *dir = copy >= 0 ? fdopendir(copy) : NULL;
    if (!dir) {
        int e = errno;
        if (copy >= 0) close(copy);
        return e ? e : EIO;
    }
    int rc = 0;
    while (!rc && !stopping(w)) {
        errno = 0;
        struct dirent *de = readdir(dir);
        if (!de) { rc = errno; break; }
        rc = add_name(d, de->d_name, (uint64_t)de->d_ino);
        if (fails && !rc) rc = EIO;
    }
    closedir(dir);
    return rc;
#endif
}

/* 0, or -1 out of memory. */
static int read_folder(walker *w, node *d)
{
    d->path = malloc(w->blen + strlen(d->rel) + 2);
    if (!d->path) return -1;
    sprintf(d->path, d->rel[0] ? "%s/%s" : "%s", w->base, d->rel);
    /* A folder replaced by a link since it was listed is not followed. */
    d->dir = open(d->path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK | (d->rel[0] ? O_NOFOLLOW : 0));
    if (d->dir < 0) return add_error(d, d->path, NULL, strerror(errno));
    int stopped_with = list_names(w, d);
    if (stopped_with < 0) { close(d->dir); return -1; }
    if (d->n > 1) {
        /* In the order the file system made them they lie together, so a disk
         * not in memory is read forwards. */
        ino_key *k = malloc(d->n * sizeof(*k));
        d->order = malloc(d->n * sizeof(*d->order));
        if (k && d->order) {
            int sorted = 1;
            for (size_t i = 0; i < d->n; i++) {
                k[i].ino = d->items[i].e.id[0];
                k[i].at = (uint32_t)i;
                if (i && k[i].ino < k[i - 1].ino) sorted = 0;
            }
            if (!sorted) qsort(k, d->n, sizeof(*k), by_ino);
            for (size_t i = 0; i < d->n; i++) d->order[i] = k[i].at;
        } else {
            free(d->order);
            d->order = NULL;
        }
        free(k);
    }
    ask_all(w, d, d->n);
    close(d->dir);
    if (stopping(w)) return 0;
    int rc = put_in_order(d);
    if (!rc && stopped_with) rc = add_error(d, d->path, NULL, strerror(stopped_with));
    return rc;
}

static int volumes_init(walker *w)
{
    (void)w;
    return 0;
}
static void volumes_free(walker *w)
{
    (void)w;
}

#else /* _WIN32 */

#define EPOCH_DIFF 116444736000000000LL /* 1601 to 1970, in 100 ns */
#define RECALL_ON_OPEN 0x00040000u        /* FILE_ATTRIBUTE_RECALL_ON_OPEN */
#define RECALL_ON_DATA_ACCESS 0x00400000u /* FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS */

static int64_t unix_ns(LARGE_INTEGER t)
{
    int64_t n = t.QuadPart - EPOCH_DIFF; /* as bd_time_ns: the first or last time there is for one before or after */
    return n <= BD_TIME_FIRST / 100 ? BD_TIME_FIRST : n >= BD_TIME_LAST / 100 ? BD_TIME_LAST : n * 100;
}

/* UTF-16 as UTF-8 at out, which has room for 3 bytes a unit. A surrogate
 * alone becomes the three bytes UTF-8's scheme gives it, as everywhere in
 * BRODALF. Returns the length. */
static size_t to_utf8(const wchar_t *w, size_t n, char *out)
{
    char *o = out;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = w[i];
        if (c < 0x80) {
            *o++ = (char)c;
        } else if (c < 0x800) {
            *o++ = (char)(0xC0 | (c >> 6));
            *o++ = (char)(0x80 | (c & 0x3F));
        } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t)(w[++i] - 0xDC00);
            *o++ = (char)(0xF0 | (c >> 18));
            *o++ = (char)(0x80 | ((c >> 12) & 0x3F));
            *o++ = (char)(0x80 | ((c >> 6) & 0x3F));
            *o++ = (char)(0x80 | (c & 0x3F));
        } else {
            *o++ = (char)(0xE0 | (c >> 12));
            *o++ = (char)(0x80 | ((c >> 6) & 0x3F));
            *o++ = (char)(0x80 | (c & 0x3F));
        }
    }
    return (size_t)(o - out);
}

/* ---- Volumes mounted in folders ---- */

#define VOLUME_NAME_LEN 48 /* "\\?\Volume{...}" */

struct volume_in {
    wchar_t name[VOLUME_NAME_LEN + 1];
    volume_in *from;
    volume_in *all;
};

/* 1 if the folder w, whose reparse tag is IO_REPARSE_TAG_MOUNT_POINT, is
 * where a volume is mounted (name gets which), 0 if it is a junction. Reads
 * the reparse point alone: the disk need not be there. */
static int mounted_volume(const wchar_t *w, wchar_t name[VOLUME_NAME_LEN + 1])
{
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    typedef struct {
        DWORD tag;
        WORD data_len, reserved, name_at, name_len, print_at, print_len;
        wchar_t names[1];
    } mount_data; /* REPARSE_DATA_BUFFER for a mount point */
    enum { MOUNT_DATA_MAX = 16 * 1024 };
    mount_data *d = malloc(MOUNT_DATA_MAX);
    DWORD got = 0;
    int is = 0;
    if (d && DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, NULL, 0, d, MOUNT_DATA_MAX, &got, NULL) &&
        d->tag == IO_REPARSE_TAG_MOUNT_POINT && offsetof(mount_data, names) + d->name_at + d->name_len <= got) {
        const wchar_t *n = d->names + d->name_at / sizeof(wchar_t);
        size_t len = d->name_len / sizeof(wchar_t);
        if ((len == VOLUME_NAME_LEN || (len == VOLUME_NAME_LEN + 1 && n[len - 1] == L'\\')) &&
            _wcsnicmp(n, L"\\??\\Volume{", 11) == 0 && n[VOLUME_NAME_LEN - 1] == L'}') {
            memcpy(name, n, VOLUME_NAME_LEN * sizeof(wchar_t));
            name[1] = L'\\';
            name[VOLUME_NAME_LEN] = L'\0';
            is = 1;
        }
    }
    free(d);
    CloseHandle(h);
    return is;
}

/* The volume that holds w, every link on the way followed; "" where the
 * system does not say (a share). */
static void volume_holding(const wchar_t *w, wchar_t name[VOLUME_NAME_LEN + 1])
{
    name[0] = L'\0';
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    enum { CAP = 32 * 1024 };
    wchar_t *p = malloc(CAP * sizeof(wchar_t));
    DWORD n = p ? GetFinalPathNameByHandleW(h, p, CAP, FILE_NAME_OPENED | VOLUME_NAME_GUID) : 0;
    if (n >= VOLUME_NAME_LEN && n < CAP && _wcsnicmp(p, L"\\\\?\\Volume{", 11) == 0) {
        memcpy(name, p, VOLUME_NAME_LEN * sizeof(wchar_t));
        name[VOLUME_NAME_LEN] = L'\0';
    }
    free(p);
    CloseHandle(h);
}

/* Note a volume entered from another (NULL: the one the walk began in).
 * With the lock held; the walker frees them all. */
static volume_in *volume_add(walker *w, const wchar_t *name, volume_in *from)
{
    volume_in *v = malloc(sizeof(*v));
    if (!v) return NULL;
    wcscpy(v->name, name);
    v->from = from;
    v->all = w->volumes;
    w->volumes = v;
    return v;
}

static int volumes_init(walker *w)
{
    (void)w;
    return 0;
}

static void volumes_free(walker *w)
{
    while (w->volumes) {
        volume_in *v = w->volumes;
        w->volumes = v->all;
        free(v);
    }
}

/* The folder name in d has the mount point tag. 1 if a volume is mounted
 * there and is to be entered (*in gets it), 0 if it is a link: a junction, or
 * a volume the walk is in already where it stands, mounted somewhere inside
 * itself, which would never end. -1 out of memory. */
static int mount_to_enter(walker *w, node *d, const char *name, volume_in **in)
{
    char *full = malloc(strlen(d->path) + strlen(name) + 2);
    if (!full) return -1;
    sprintf(full, "%s\\%s", d->path, name);
    wchar_t *p = bd_wide_path(full), volume[VOLUME_NAME_LEN + 1];
    free(full);
    if (!p) return -1;
    int is = mounted_volume(p, volume);
    free(p);
    if (!is) return 0;
    bd_mutex_lock(w->m);
    volume_in *root = w->root_volume;
    bd_mutex_unlock(w->m);
    if (!root) { /* only now it matters where the walk began */
        wchar_t first[VOLUME_NAME_LEN + 1];
        wchar_t *top = bd_wide_path(w->base);
        if (!top) return -1;
        volume_holding(top, first);
        free(top);
        bd_mutex_lock(w->m);
        if (!w->root_volume) w->root_volume = volume_add(w, first, NULL);
        root = w->root_volume;
        bd_mutex_unlock(w->m);
        if (!root) return -1;
    }
    for (const volume_in *v = d->in; v; v = v->from)
        if (_wcsicmp(v->name, volume) == 0) return 0;
    if (_wcsicmp(root->name, volume) == 0) return 0;
    bd_mutex_lock(w->m);
    *in = volume_add(w, volume, d->in);
    bd_mutex_unlock(w->m);
    return *in ? 1 : -1;
}

/* ---- A file's own size and times ----
 *
 * NTFS, ReFS, FAT and exFAT bring the size and times a folder keeps of a file
 * up to date only when a program closes or flushes it, NTFS and ReFS only
 * under the name it was written through. Nothing in the listing says which
 * file that is, so each is asked for its own, by name, without opening it
 * (docs/DESIGN.md, "What a folder's listing says"). NtQueryInformationByName
 * takes 5 microseconds a file on NTFS and 9 on ReFS, NtQueryFullAttributesFile
 * 9 and 4. */

typedef struct {
    LONG status;
    ULONG_PTR information;
} nt_io;
typedef struct {
    USHORT length, capacity; /* bytes */
    const wchar_t *text;
} nt_name; /* UNICODE_STRING */
typedef struct {
    ULONG length;
    HANDLE folder;
    const nt_name *name;
    ULONG flags;
    void *security, *quality;
} nt_object; /* OBJECT_ATTRIBUTES */
typedef struct {
    LARGE_INTEGER file_id, created, accessed, written, changed, allocated, size;
    ULONG attrs, reparse_tag, links;
    ACCESS_MASK access;
} nt_stat; /* FILE_STAT_INFORMATION */
#define NT_FILE_STAT_INFORMATION 68
typedef struct {
    LARGE_INTEGER created, accessed, written, changed, allocated, size;
    ULONG attrs;
} nt_attrs; /* FILE_NETWORK_OPEN_INFORMATION */
typedef LONG (WINAPI *by_name_fn)(const nt_object *, nt_io *, void *, ULONG, int);
typedef LONG (WINAPI *full_attrs_fn)(const nt_object *, nt_attrs *);

/* Looked up before the threads start. */
static by_name_fn nt_by_name;
static full_attrs_fn nt_full_attrs;
static volatile LONG nt_looked;

static void nt_look(void)
{
    if (bd_flag_get(&nt_looked)) return;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (nt) {
        nt_by_name = (by_name_fn)(void (*)(void))GetProcAddress(nt, "NtQueryInformationByName");
        nt_full_attrs = (full_attrs_fn)(void (*)(void))GetProcAddress(nt, "NtQueryFullAttributesFile");
    }
    bd_flag_set(&nt_looked, 1);
}

typedef enum {
    LISTING_TRUE,  /* taken at its word: a NAS makes its listings from the files */
    LISTING_NTFS,  /* lags; the files are asked by name */
    LISTING_REFS,  /* lags; there the older call is the faster (it opens the file either way) */
    LISTING_FAT,   /* FAT, exFAT: lags; no change times */
    LISTING_SHARE, /* a Windows PC's share of such a volume: lags */
} listing_kind;
typedef enum { HOW_ID_EXTD, HOW_FULL, HOW_FIND } listing_how;

static listing_kind listing_of(HANDLE dir, uint64_t *volume)
{
    wchar_t fs[MAX_PATH + 1];
    DWORD flags = 0, serial = 0;
    *volume = 0;
    if (!GetVolumeInformationByHandleW(dir, NULL, 0, &serial, NULL, &flags, fs, MAX_PATH + 1)) return LISTING_TRUE;
    FILE_ID_INFO id;
    *volume = GetFileInformationByHandleEx(dir, FileIdInfo, &id, sizeof(id)) ? (uint64_t)id.VolumeSerialNumber : serial;
    FILE_REMOTE_PROTOCOL_INFO ri;
    int remote = GetFileInformationByHandleEx(dir, FileRemoteProtocolInfo, &ri, sizeof(ri)) != 0;
    int refs = _wcsicmp(fs, L"ReFS") == 0;
    if (refs || _wcsicmp(fs, L"NTFS") == 0 || _wcsicmp(fs, L"CSVFS") == 0)
        return !remote ? (refs ? LISTING_REFS : LISTING_NTFS) : (flags & FILE_SUPPORTS_HARD_LINKS) ? LISTING_SHARE : LISTING_TRUE;
    if (!remote && (_wcsicmp(fs, L"FAT") == 0 || _wcsicmp(fs, L"FAT32") == 0 || _wcsicmp(fs, L"exFAT") == 0)) return LISTING_FAT;
    return LISTING_TRUE;
}

/* The marks a restore sets again (bd_stat_t.attrs). */
static void put_marks(bd_walk_entry *e)
{
    DWORD a = e->attrs;
    int64_t marks = (a & FILE_ATTRIBUTE_READONLY ? BD_ATTR_READONLY : 0) | (a & FILE_ATTRIBUTE_HIDDEN ? BD_ATTR_HIDDEN : 0) |
                    (a & FILE_ATTRIBUTE_SYSTEM ? BD_ATTR_SYSTEM : 0);
    e->st.attrs = marks && !e->st.is_link ? BD_ATTR_WINDOWS | marks : 0;
}

/* What a listing says of an entry, or the file itself. */
static void put_times(bd_walk_entry *e, DWORD attrs, LARGE_INTEGER size, LARGE_INTEGER mtime, LARGE_INTEGER btime)
{
    bd_stat_t *st = &e->st;
    e->attrs = attrs;
    st->is_link = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(e->reparse_tag);
    st->is_dir = !st->is_link && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    st->is_file = !st->is_link && !st->is_dir;
    st->size = st->is_file ? size.QuadPart : 0;
    st->mtime_ns = unix_ns(mtime);
    e->btime_ns = st->btime_ns = btime.QuadPart ? unix_ns(btime) : 0;
    st->online_only = st->is_file && (attrs & (RECALL_ON_DATA_ACCESS | RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)) != 0;
    st->efs = st->is_file && (attrs & FILE_ATTRIBUTE_ENCRYPTED) != 0;
    st->sparse = st->is_file && (attrs & FILE_ATTRIBUTE_SPARSE_FILE) != 0;
    put_marks(e);
}

/* One that cannot be asked (gone since, or its access denied) keeps what the
 * folder says of it. */
static void ask_some(walker *w, node *d, size_t from, size_t to)
{
    (void)w;
    for (size_t i = from; i < to; i++) {
        item *it = &d->items[i];
        if (!it->ask) continue;
        bd_walk_entry *e = &it->e;
        nt_name name = {(USHORT)(it->wide_len * sizeof(wchar_t)), (USHORT)(it->wide_len * sizeof(wchar_t)), d->wide + it->wide_at};
        nt_object o = {sizeof(o), d->dir, &name, 0, NULL, NULL};
        if (d->listing == LISTING_NTFS && nt_by_name && !(e->attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
            nt_io io;
            nt_stat s;
            if (nt_by_name(&o, &io, &s, sizeof(s), NT_FILE_STAT_INFORMATION) >= 0) {
                if (s.attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue; /* another one since */
                put_times(e, s.attrs, s.size, s.written, s.created);
                e->st.ctime_ns = s.changed.QuadPart > 0 ? unix_ns(s.changed) : 0;
                e->allocated = s.allocated.QuadPart;
                e->links = s.links;
                continue;
            }
        }
        nt_attrs a;
        if (!nt_full_attrs || nt_full_attrs(&o, &a) < 0 || (a.attrs & FILE_ATTRIBUTE_DIRECTORY) ||
            ((a.attrs ^ e->attrs) & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        put_times(e, a.attrs, a.size, a.written, a.created);
        if (d->listing != LISTING_FAT) e->st.ctime_ns = a.changed.QuadPart > 0 ? unix_ns(a.changed) : 0;
        e->allocated = a.allocated.QuadPart;
    }
}

/* One listed entry: NULL with *oom set, or NULL for "." and "..". */
static item *add_wide(node *d, const wchar_t *name, size_t len, int *oom)
{
    if ((len == 1 && name[0] == L'.') || (len == 2 && name[0] == L'.' && name[1] == L'.')) return NULL;
    char *to;
    item *it = add_item(d, len * 3, &to);
    if (!it) { *oom = 1; return NULL; }
    name_done(d, it, to_utf8(name, len, to));
    it->e.allocated = -1;
    it->e.volume = d->volume;
    return it;
}

/* Remember the name as the system has it, to ask the file. */
static int to_be_asked(node *d, item *it, const wchar_t *name, size_t len, size_t *asks)
{
    DWORD a = it->e.attrs;
    if ((a & FILE_ATTRIBUTE_DIRECTORY) || it->e.st.is_link || (a & (RECALL_ON_DATA_ACCESS | RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)))
        return 0;
    wchar_t *more = grown(d->wide, &d->wide_cap, d->wide_n + len, sizeof(wchar_t));
    if (!more) return -1;
    d->wide = more;
    memcpy(more + d->wide_n, name, len * sizeof(wchar_t));
    it->wide_at = d->wide_n;
    it->wide_len = (uint32_t)len;
    it->ask = 1;
    d->wide_n += len;
    (*asks)++;
    return 0;
}

enum { DIR_BATCH = 64 * 1024 }; /* more than that a share's server may refuse */

/* Take in one batch of a listing. 0 or -1. The two kinds of record begin
 * alike, up to EaSize. asks NULL: no file is asked. */
static int take_batch(node *d, const unsigned char *batch, size_t *asks, int fails)
{
    for (size_t at = 0;;) {
        const FILE_FULL_DIR_INFO *f = (const FILE_FULL_DIR_INFO *)(batch + at);
        const FILE_ID_EXTD_DIR_INFO *x = d->how == HOW_ID_EXTD ? (const FILE_ID_EXTD_DIR_INFO *)f : NULL;
        const wchar_t *name = x ? x->FileName : f->FileName;
        size_t len = f->FileNameLength / sizeof(wchar_t);
        int oom = 0;
        item *it = add_wide(d, name, len, &oom);
        if (oom) return -1;
        if (it) {
            /* A reparse point's tag is in the EaSize field where the record
             * has no field for it ([MS-FSCC] 2.4.17). */
            if (f->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                it->e.reparse_tag = x && x->ReparsePointTag ? x->ReparsePointTag : f->EaSize;
            put_times(&it->e, f->FileAttributes, f->EndOfFile, f->LastWriteTime, f->CreationTime);
            /* (FAT and exFAT keep none, and make one up.) */
            it->e.st.ctime_ns = f->ChangeTime.QuadPart > 0 && d->listing != LISTING_FAT ? unix_ns(f->ChangeTime) : 0;
            it->e.allocated = f->AllocationSize.QuadPart;
            if (x) memcpy(it->e.id, &x->FileId, sizeof(it->e.id));
            if (asks && d->listing != LISTING_TRUE && to_be_asked(d, it, name, len, asks) != 0) return -1;
        }
        if (fails || !f->NextEntryOffset || at + f->NextEntryOffset + sizeof(FILE_FULL_DIR_INFO) > DIR_BATCH) return 0;
        at += f->NextEntryOffset;
    }
}

/* Read the folder by its open handle. 0 done, *werr set when it stopped before
 * the end; 1 the file system does not answer this way; -1 out of memory. */
static int list_by_handle(walker *w, node *d, size_t *asks, DWORD *werr, int fails)
{
    unsigned char *batch = malloc(DIR_BATCH);
    if (!batch) return -1;
    int rc = 0, first = 1;
    while (!rc && !stopping(w)) {
        BOOL ok = GetFileInformationByHandleEx(d->dir, d->how == HOW_ID_EXTD ? FileIdExtdDirectoryInfo : FileFullDirectoryInfo, batch,
                                               DIR_BATCH);
        DWORD e = ok ? 0 : GetLastError();
        if (!ok && (e == ERROR_NO_MORE_FILES || (first && e == ERROR_FILE_NOT_FOUND))) break;
        if (!ok && first && d->how == HOW_ID_EXTD) {
            d->how = HOW_FULL; /* ids are not given here: the older record */
            continue;
        }
        if (!ok) {
            if (first) rc = 1;
            else *werr = e;
            break;
        }
        if (first && d->fresh) d->listing = listing_of(d->dir, &d->volume);
        rc = take_batch(d, batch, w->o.as_listed ? NULL : asks, fails);
        if (fails) { *werr = ERROR_IO_DEVICE; break; }
        first = 0;
    }
    free(batch);
    return rc;
}

/* Read the folder with FindFirstFileEx: no change times, sizes as the folder
 * has them. As list_by_handle; 1: it cannot be opened. */
static int list_by_find(walker *w, node *d, DWORD *werr, int fails)
{
    char *pattern = malloc(strlen(d->path) + 3);
    if (!pattern) return -1;
    sprintf(pattern, "%s\\*", d->path);
    wchar_t *p = bd_wide_path(pattern);
    free(pattern);
    if (!p) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(p, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    free(p);
    if (h == INVALID_HANDLE_VALUE) return 1;
    int oom = 0;
    while (!stopping(w)) {
        item *it = add_wide(d, fd.cFileName, wcslen(fd.cFileName), &oom);
        if (oom) break;
        if (it) {
            LARGE_INTEGER size, m, b;
            size.HighPart = (LONG)fd.nFileSizeHigh;
            size.LowPart = fd.nFileSizeLow;
            m.HighPart = (LONG)fd.ftLastWriteTime.dwHighDateTime;
            m.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            b.HighPart = (LONG)fd.ftCreationTime.dwHighDateTime;
            b.LowPart = fd.ftCreationTime.dwLowDateTime;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) it->e.reparse_tag = fd.dwReserved0;
            put_times(&it->e, fd.dwFileAttributes, size, m, b);
        }
        if (fails) { *werr = ERROR_IO_DEVICE; break; }
        if (!FindNextFileW(h, &fd)) {
            DWORD e = GetLastError();
            if (e != ERROR_NO_MORE_FILES) *werr = e;
            break;
        }
    }
    FindClose(h);
    return oom ? -1 : 0;
}

/* 0, or -1 out of memory. */
static int read_folder(walker *w, node *d)
{
    size_t rl = strlen(d->rel);
    d->path = malloc(w->blen + rl + 3);
    if (!d->path) return -1;
    sprintf(d->path, rl ? "%s\\%s" : "%s", w->base, d->rel);
    if (!d->path[0] || (d->path[1] == ':' && !d->path[2])) strcat(d->path, "\\"); /* "C:" is the drive's current folder */
    int fails = bd_test_walk_fail && strcmp(d->rel, bd_test_walk_fail) == 0;
    wchar_t *p = bd_wide_path(d->path);
    if (!p) return -1;
    size_t asks = 0;
    DWORD werr = 0;
    int rc = 1;
    d->dir = CreateFileW(p, FILE_LIST_DIRECTORY | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(p);
    if (d->dir != INVALID_HANDLE_VALUE) {
        rc = list_by_handle(w, d, &asks, &werr, fails);
        /* FAT and exFAT do one thing at a time: help would make it slower. */
        if (rc == 0 && asks) ask_all(w, d, d->listing == LISTING_FAT ? 0 : asks);
        CloseHandle(d->dir);
    }
    if (rc == 1) {
        rc = list_by_find(w, d, &werr, fails);
        if (rc == 1)
            return add_error(d, d->path, NULL,
                             d->mounted ? "the disk mounted in this folder is not plugged in, or cannot be read" : "cannot open folder");
    }
    if (rc < 0) return -1;
    if (stopping(w)) return 0;
    if (put_in_order(d) != 0) return -1;
    if (werr) {
        char msg[80];
        snprintf(msg, sizeof(msg), "the folder could not be read to the end (error %lu)", (unsigned long)werr);
        return add_error(d, d->path, NULL, msg);
    }
    return 0;
}

#endif /* _WIN32 */

/* ---- The folders in a folder ------------------------------------------------- */

static node *node_new(const node *parent, const char *name, size_t len)
{
    node *k = calloc(1, sizeof(*k));
    size_t pl = parent ? strlen(parent->rel) : 0;
    if (k) k->rel = malloc(pl + len + 2);
    if (!k || !k->rel) { free(k); return NULL; }
    if (pl) {
        memcpy(k->rel, parent->rel, pl);
        k->rel[pl++] = '/';
    }
    memcpy(k->rel + pl, name, len);
    k->rel[pl + len] = '\0';
    k->whole = 1;
    if (parent) {
        k->listing = parent->listing;
        k->how = parent->how;
        k->volume = parent->volume;
        k->in = parent->in;
    } else {
        k->fresh = 1;
    }
    return k;
}

/* Which of d's entries are folders to enter. 0 or -1. */
static int find_kids(walker *w, node *d)
{
    size_t cap_k = 0, cap_a = 0;
    for (size_t i = 0; i < d->n; i++) {
        bd_walk_entry *e = &d->e[i];
#ifdef _WIN32
        volume_in *in = NULL;
        if (e->reparse_tag == IO_REPARSE_TAG_MOUNT_POINT && (e->attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
            int r = mount_to_enter(w, d, e->name, &in);
            if (r < 0) return -1;
            if (r) {
                e->st.is_link = 0;
                e->st.is_dir = (e->attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
                e->st.is_file = !e->st.is_dir;
                put_marks(e);
            }
        }
#endif
        if (!e->st.is_dir) continue;
        node *k = node_new(d, e->name, e->name_len);
        if (!k) return -1;
#ifdef _WIN32
        if (in) {
            k->mounted = 1;
            k->in = in;
        }
        /* What is behind a reparse point may be on another volume. */
        if (e->attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            k->fresh = 1;
            k->how = HOW_ID_EXTD;
            k->listing = LISTING_TRUE;
        }
#endif
        if (w->o.enter && !w->o.enter(w->o.enter_ctx, k->rel, e)) {
            node_free(k);
            continue;
        }
        node **nk = grown(d->kids, &cap_k, d->n_kids + 1, sizeof(*nk));
        if (nk) d->kids = nk;
        size_t *na = nk ? grown(d->kid_at, &cap_a, d->n_kids + 1, sizeof(*na)) : NULL;
        if (!na) { node_free(k); return -1; }
        d->kid_at = na;
        d->kids[d->n_kids] = k;
        d->kid_at[d->n_kids++] = i;
        e->enter = 1;
    }
    return 0;
}

/* ---- The lists --------------------------------------------------------------- */

static void u_remove(walker *w, node *d)
{
    if (d->uprev) d->uprev->unext = d->unext;
    else w->uhead = d->unext;
    if (d->unext) d->unext->uprev = d->uprev;
    d->uprev = d->unext = NULL;
}

/* The first folder nobody has read. At most as many before it as there are
 * threads. */
static node *first_pending(walker *w)
{
    node *d = w->uhead;
    while (d && d->state != N_PENDING) d = d->unext;
    return d;
}

/* Take d out of the folders to be told. */
static void o_remove(walker *w, node *d)
{
    if (d->prev) d->prev->next = d->next;
    else if (w->head == d) w->head = d->next;
    else return; /* it is out */
    if (d->next) d->next->prev = d->prev;
    d->prev = d->next = NULL;
}

/* d and all in it is not to be told. */
static void drop_folder(walker *w, node *d)
{
    if (d->state == N_READING) {
        d->dropped = 1; /* its reader frees it */
        return;
    }
    d->jnext = NULL;
    while (d) {
        node *rest = d->jnext;
        if (d->state == N_PENDING) u_remove(w, d);
        else w->ahead -= d->bytes;
        for (size_t i = 0; i < d->n_kids; i++) {
            /* One being read may be shared out, linked by its jnext: the mark
             * is all it needs. */
            if (d->kids[i]->state == N_READING) {
                d->kids[i]->dropped = 1;
                continue;
            }
            d->kids[i]->jnext = rest;
            rest = d->kids[i];
        }
        o_remove(w, d);
        node_free(d);
        d = rest;
    }
}

/* Read d, taken by this thread, and put its folders after it. Called and left
 * with the lock held; d may be gone then. here: this is the caller's thread,
 * which has other things to do next than to read on. */
static void take_folder(walker *w, node *d, int here)
{
    d->state = N_READING;
    bd_mutex_unlock(w->m);
    int rc = stopping(w) ? 0 : read_folder(w, d);
    if (rc == 0 && !stopping(w)) rc = find_kids(w, d);
    if (rc != 0) out_of_memory(w);
#ifdef _WIN32
    free(d->wide);
    d->wide = NULL;
#else
    free(d->order);
    d->order = NULL;
#endif
    d->bytes = sizeof(*d) + d->n * sizeof(*d->e) + d->names_cap;
    bd_mutex_lock(w->m);
    w->folders_read++;
    if (d->dropped || stopping(w)) {
        for (size_t i = 0; i < d->n_kids; i++) node_free(d->kids[i]);
        d->n_kids = 0;
    }
    /* Its folders take its place among those to be read, and follow it among
     * those to be told. */
    node *after = d, *uafter = d;
    for (size_t i = 0; i < d->n_kids; i++) {
        node *k = d->kids[i];
        k->prev = after;
        k->next = after->next;
        if (k->next) k->next->prev = k;
        after->next = k;
        after = k;
        k->uprev = uafter;
        k->unext = uafter->unext;
        if (k->unext) k->unext->uprev = k;
        uafter->unext = k;
        uafter = k;
    }
    u_remove(w, d);
    size_t kids = d->n_kids;
    if (d->dropped) {
        o_remove(w, d);
        node_free(d);
    } else {
        d->state = N_READY;
        w->ahead += d->bytes;
    }
    if (w->waiting) bd_cond_broadcast(w->ready);
    if (stopping(w)) bd_cond_broadcast(w->work);
    else if (w->ahead < w->ahead_max && w->folders_read >= ALONE_FOLDERS)
        call_help(w, w->folders_read == ALONE_FOLDERS ? THREADS_MAX : here || !kids ? kids : kids - 1);
}

static void reader_thread(void *arg)
{
    walker *w = arg;
    bd_mutex_lock(w->m);
    while (!stopping(w)) {
        node *d = job_left(w);
        if (d) {
            job_help(w, d);
            continue;
        }
        d = w->ahead < w->ahead_max ? first_pending(w) : NULL;
        if (d) {
            take_folder(w, d, 0);
            continue;
        }
        w->idle++;
        bd_cond_wait(w->work, w->m);
        w->idle--;
    }
    bd_mutex_unlock(w->m);
}

int bd_walk_threads_for(bd_walk_media media)
{
    int cpus = bd_cpu_count();
    if (media == BD_WALK_ON_NETWORK) return 8;
    if (media == BD_WALK_ON_HDD || media == BD_WALK_ON_FAT) return 2;
    if (media == BD_WALK_ON_UNKNOWN) return 4;
    return cpus < 4 ? 4 : cpus > 8 ? 8 : cpus; /* a drive answers several at once, whatever the processors */
}

int bd_walk_folders(const char *root, const bd_walk_opts *o, bd_walk_folder_cb cb, void *ctx)
{
    walker *w = calloc(1, sizeof(*w));
    if (!w) return -1;
    int rc = -1;
    if (o) w->o = *o;
    w->ahead_max = w->o.ahead_bytes ? w->o.ahead_bytes : AHEAD_BYTES;
    w->base = strdup(root);
    w->m = bd_mutex_new();
    w->work = bd_cond_new();
    w->ready = bd_cond_new();
    w->head = node_new(NULL, "", 0);
    if (!w->base || !w->m || !w->work || !w->ready || !w->head || volumes_init(w) != 0) goto out;
    w->blen = strlen(w->base);
#ifdef _WIN32
    nt_look();
    while (w->blen > 3 && (w->base[w->blen - 1] == '\\' || w->base[w->blen - 1] == '/')) w->base[--w->blen] = '\0';
#else
    while (w->blen > 1 && w->base[w->blen - 1] == '/') w->base[--w->blen] = '\0';
#endif
    int threads = w->o.threads;
    if (threads <= 0) threads = bd_walk_threads_for(w->o.media ? w->o.media : bd_walk_media_of(root));
    if (threads > THREADS_MAX) threads = THREADS_MAX;
    w->max_started = threads - 1;
    if (w->o.at_once) w->folders_read = ALONE_FOLDERS - 1;
    w->uhead = w->head;

    bd_mutex_lock(w->m);
    while (w->head && !stopping(w)) {
        node *d = w->head;
        if (d->dropped) { /* being read: its reader frees it */
            o_remove(w, d);
            continue;
        }
        if (d->state == N_PENDING) {
            take_folder(w, d, 1);
            continue;
        }
        if (d->state == N_READING) {
            /* Meanwhile, what the other threads do. */
            node *j = job_left(w), *more = j || w->ahead >= w->ahead_max ? NULL : first_pending(w);
            if (j) {
                job_help(w, j);
            } else if (more) {
                take_folder(w, more, 1);
            } else {
                w->waiting++;
                bd_cond_wait(w->ready, w->m);
                w->waiting--;
            }
            continue;
        }
        bd_mutex_unlock(w->m);
        bd_walk_folder f = {d->rel, d->path, d->e, d->n, d->errors, d->n_errors, d->whole};
        int stop = cb(ctx, &f);
        bd_mutex_lock(w->m);
        if (stop) {
            bd_flag_set(&w->stop, 1);
            break;
        }
        for (size_t i = 0; i < d->n_kids; i++)
            if (!d->e[d->kid_at[i]].enter) drop_folder(w, d->kids[i]);
        o_remove(w, d);
        int was_full = w->ahead >= w->ahead_max;
        w->ahead -= d->bytes;
        node_free(d);
        if (was_full && w->ahead < w->ahead_max) call_help(w, (size_t)threads);
    }
    if (w->o.ended) *w->o.ended = !w->head && !w->oom;
    bd_flag_set(&w->stop, 1);
    bd_cond_broadcast(w->work);
    bd_mutex_unlock(w->m);
    for (int i = 0; i < w->started; i++) bd_thread_join(w->t[i]);
    rc = w->oom ? -1 : 0;
out:
    while (w->head) {
        node *d = w->head;
        w->head = d->next;
        node_free(d);
    }
    volumes_free(w);
    if (w->work) bd_cond_free(w->work);
    if (w->ready) bd_cond_free(w->ready);
    if (w->m) bd_mutex_free(w->m);
    free(w->base);
    free(w);
    return rc;
}

/* ---- As bd_walk ---------------------------------------------------------------- */

typedef struct {
    bd_walk_cb cb;
    bd_walk_err_cb err_cb;
    void *ctx;
    char *rel;
    size_t cap;
    int oom;
} one_by_one;

static int folder_one_by_one(void *ctx, bd_walk_folder *f)
{
    one_by_one *o = ctx;
    size_t rl = strlen(f->rel);
    for (size_t i = 0; i < f->n; i++) {
        bd_walk_entry *e = &f->e[i];
        char *r = grown(o->rel, &o->cap, rl + e->name_len + 2, 1);
        if (!r) { o->oom = 1; return 1; }
        o->rel = r;
        size_t at = 0;
        if (rl) {
            memcpy(r, f->rel, rl);
            r[rl] = '/';
            at = rl + 1;
        }
        memcpy(r + at, e->name, e->name_len + 1);
        int c = o->cb(o->ctx, r, &e->st);
        if (c == BD_WALK_SKIP) e->enter = 0;
        else if (c != 0) return 1;
    }
    for (size_t i = 0; o->err_cb && i < f->n_errors; i++) o->err_cb(o->ctx, f->errors[i].path, f->errors[i].message);
    return 0;
}

int bd_walk_ahead(const char *root, const bd_walk_opts *opts, bd_walk_cb cb, bd_walk_err_cb err_cb, void *ctx)
{
    one_by_one o = {cb, err_cb, ctx, NULL, 0, 0};
    int rc = bd_walk_folders(root, opts, folder_one_by_one, &o);
    free(o.rel);
    return o.oom ? -1 : rc;
}

/* ---- What a folder is on --------------------------------------------------------- */

#ifdef _WIN32

bd_walk_media bd_walk_media_of(const char *path)
{
    wchar_t *w = bd_wide_path(path);
    if (!w) return BD_WALK_ON_UNKNOWN;
    /* Where links on the way lead: the volume by its own name. */
    bd_walk_media media = BD_WALK_ON_UNKNOWN;
    wchar_t volume[VOLUME_NAME_LEN + 1];
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        FILE_REMOTE_PROTOCOL_INFO ri;
        uint64_t volume_no;
        if (GetFileInformationByHandleEx(h, FileRemoteProtocolInfo, &ri, sizeof(ri))) media = BD_WALK_ON_NETWORK;
        else if (listing_of(h, &volume_no) == LISTING_FAT) media = BD_WALK_ON_FAT;
        CloseHandle(h);
    }
    if (media == BD_WALK_ON_UNKNOWN) {
        volume_holding(w, volume);
        /* Asking what it is needs no right to read the volume. */
        h = volume[0] ? CreateFileW(volume, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
        if (h != INVALID_HANDLE_VALUE) {
            STORAGE_PROPERTY_QUERY q = {0};
            DEVICE_SEEK_PENALTY_DESCRIPTOR s = {0};
            DWORD got = 0;
            q.PropertyId = StorageDeviceSeekPenaltyProperty;
            q.QueryType = PropertyStandardQuery;
            if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &s, sizeof(s), &got, NULL) && got >= sizeof(s))
                media = s.IncursSeekPenalty ? BD_WALK_ON_HDD : BD_WALK_ON_SSD;
            else if (GetLastError() != ERROR_ACCESS_DENIED) {
                /* Virtual disks and some USB bridges do not say; what takes
                 * TRIM is no hard disk with one head. */
                DEVICE_TRIM_DESCRIPTOR trim = {0};
                q.PropertyId = StorageDeviceTrimProperty;
                if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &trim, sizeof(trim), &got, NULL) &&
                    got >= sizeof(trim) && trim.TrimEnabled)
                    media = BD_WALK_ON_SSD;
            }
            CloseHandle(h);
        }
    }
    free(w);
    return media;
}

#elif defined(__linux__)

/* 1 or 0 as the kernel says of the block device, -1 not known. */
static int rotational(unsigned major_no, unsigned minor_no)
{
    static const char *const at[] = {"/sys/dev/block/%u:%u/queue/rotational", "/sys/dev/block/%u:%u/../queue/rotational"}; /* a partition's is its disk's */
    for (int i = 0; i < 2; i++) {
        char path[96];
        snprintf(path, sizeof(path), at[i], major_no, minor_no);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        int c = fgetc(f);
        fclose(f);
        if (c == '0' || c == '1') return c - '0';
    }
    return -1;
}

/* Btrfs, ZFS and the like give their files a device number of no block
 * device: the device the mount table names for it. */
static int mounted_from(dev_t dev)
{
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return -1;
    char *line = NULL;
    size_t cap = 0;
    int r = -1;
    while (r < 0 && getline(&line, &cap, f) > 0) {
        unsigned a, b;
        char source[256];
        if (sscanf(line, "%*s %*s %u:%u", &a, &b) != 2 || a != major(dev) || b != minor(dev)) continue;
        const char *dash = strstr(line, " - ");
        struct stat sb;
        if (dash && sscanf(dash, " - %*s %255s", source) == 1 && source[0] == '/' && stat(source, &sb) == 0 && S_ISBLK(sb.st_mode))
            r = rotational(major(sb.st_rdev), minor(sb.st_rdev));
    }
    free(line);
    fclose(f);
    return r;
}

bd_walk_media bd_walk_media_of(const char *path)
{
    static const unsigned long net[] = {0x6969ul /* NFS */, 0x517Bul /* SMB */, 0xFF534D42ul /* CIFS */, 0xFE534D42ul /* SMB2 */,
                                        0x01021997ul /* 9P */, 0x5346414Ful /* AFS */, 0x00C36400ul /* Ceph */, 0x65735546ul /* FUSE: sshfs and the like */};
    struct statfs sf;
    struct stat sb;
    int r = -1;
    if (stat(path, &sb) != 0) return BD_WALK_ON_UNKNOWN;
    if (statfs(path, &sf) == 0 && ((unsigned long)sf.f_type == 0x4d44ul || (unsigned long)sf.f_type == 0x2011bab0ul)) return BD_WALK_ON_FAT;
    r = rotational(major(sb.st_dev), minor(sb.st_dev));
    if (r < 0 && statfs(path, &sf) == 0) {
        for (size_t i = 0; i < sizeof(net) / sizeof(net[0]); i++)
            if ((unsigned long)sf.f_type == net[i] || ((unsigned long)sf.f_type & 0xFFFFFFFFul) == net[i]) return BD_WALK_ON_NETWORK;
        if ((unsigned long)sf.f_type == 0x01021994ul || (unsigned long)sf.f_type == 0x858458f6ul) return BD_WALK_ON_SSD; /* in memory */
        r = mounted_from(sb.st_dev);
    }
    return r < 0 ? BD_WALK_ON_UNKNOWN : r ? BD_WALK_ON_HDD : BD_WALK_ON_SSD;
}

#else

bd_walk_media bd_walk_media_of(const char *path)
{
    (void)path;
    return BD_WALK_ON_UNKNOWN;
}

#endif
