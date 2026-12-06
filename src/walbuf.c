/* The catalog's working copy writes its log (the WAL) in large pieces.
 *
 * SQLite writes a transaction to the log one page at a time, in two calls
 * each: a 24-byte frame header, then the page. On Windows each call costs
 * far more than its bytes (on Windows CI about a millisecond, most of a
 * first scan's time and a good part of a backup's). This layer gathers the
 * log's writes that follow one another into one buffer and hands it to the
 * operating system in one call:
 *
 *  - at the frame that commits a transaction (its header, then its page),
 *    so a commit is in the operating system's hands when it returns, as
 *    without this layer, and an error writing it fails the commit;
 *  - before anything reads, syncs, truncates or sizes the log, and before
 *    the log's index in shared memory is written (a barrier or a lock),
 *    so nothing ever reads the log without the frames it was told about;
 *  - when a write goes elsewhere in the log, and when the buffer is full.
 *
 * Only the log of a database opened through bd_walbuf_vfs() is buffered;
 * every other file, and every other call, goes straight to SQLite's own
 * layer for the platform. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

#define WALBUF_SIZE (1024 * 1024)
#define WAL_FRAME_HEADER 24
#define WAL_WRITE_LOCK 0 /* the first of the WAL's locks in shared memory */

typedef struct wb_file wb_file;
struct wb_file {
    sqlite3_file base;
    sqlite3_file *real;   /* SQLite's own file, just after this struct */
    const char *name;     /* as SQLite opened it; valid until closed */
    int is_wal;
    unsigned char *buf;   /* the log's writes not yet handed over */
    sqlite3_int64 at;     /* where buf[0] goes in the file */
    int len;
    int commit_next;      /* the header just written commits: hand over after its page */
    int err;              /* a hand-over that failed where no error could be returned */
    wb_file *wal;         /* a database's log, while open */
    wb_file *main;        /* a log's database */
    wb_file *next;        /* open databases, for their logs to find them */
};

static sqlite3_vfs wb_vfs;
static wb_file *wb_mains;

static sqlite3_vfs *real_vfs(void) { return (sqlite3_vfs *)wb_vfs.pAppData; }

/* SQLite's layer for Unix writes at most 128 KB less a byte in one call
 * (it never needs more); Windows takes the whole buffer. */
#ifdef _WIN32
#define WB_CALL WALBUF_SIZE
#else
#define WB_CALL (64 * 1024)
#endif

static int wb_flush(wb_file *f)
{
    if (!f->len) return SQLITE_OK;
    int rc = SQLITE_OK;
    for (int done = 0; done < f->len && rc == SQLITE_OK; done += WB_CALL) {
        int n = f->len - done < WB_CALL ? f->len - done : WB_CALL;
        rc = f->real->pMethods->xWrite(f->real, f->buf + done, n, f->at + done);
    }
    /* What failed belongs to a transaction that has not committed (each
     * commit is handed over at once), which fails with this error. */
    f->len = 0;
    return rc;
}

/* A log's buffer handed over, also an error left from earlier. */
static int wb_settle(wb_file *f)
{
    int rc = wb_flush(f);
    if (rc == SQLITE_OK && f->err) {
        rc = f->err;
        f->err = SQLITE_OK;
    }
    return rc;
}

/* Before the log's index in shared memory changes: its database's log is
 * handed over. Called where no error can be returned, so it is kept. */
static void wb_settle_wal_of(wb_file *f)
{
    if (f->wal && f->wal->len) {
        int rc = wb_flush(f->wal);
        if (rc != SQLITE_OK && !f->wal->err) f->wal->err = rc;
    }
}

static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]; }

static int wb_close(sqlite3_file *file)
{
    wb_file *f = (wb_file *)file;
    int rc = f->is_wal ? wb_flush(f) : SQLITE_OK;
    sqlite3_mutex *m = sqlite3_mutex_alloc(SQLITE_MUTEX_STATIC_APP1);
    sqlite3_mutex_enter(m);
    if (f->is_wal) {
        if (f->main) f->main->wal = NULL;
    } else {
        if (f->wal) f->wal->main = NULL;
        for (wb_file **p = &wb_mains; *p; p = &(*p)->next)
            if (*p == f) {
                *p = f->next;
                break;
            }
    }
    sqlite3_mutex_leave(m);
    int rc2 = f->real->pMethods ? f->real->pMethods->xClose(f->real) : SQLITE_OK;
    free(f->buf);
    f->buf = NULL;
    return rc != SQLITE_OK ? rc : rc2;
}

static int wb_read(sqlite3_file *file, void *out, int amt, sqlite3_int64 off)
{
    wb_file *f = (wb_file *)file;
    if (f->is_wal && f->len && off < f->at + f->len && off + amt > f->at) {
        int rc = wb_flush(f);
        if (rc != SQLITE_OK) return rc;
    }
    return f->real->pMethods->xRead(f->real, out, amt, off);
}

static int wb_write(sqlite3_file *file, const void *data, int amt, sqlite3_int64 off)
{
    wb_file *f = (wb_file *)file;
    if (!f->is_wal) return f->real->pMethods->xWrite(f->real, data, amt, off);
    int rc = SQLITE_OK;
    if (f->err) {
        rc = f->err;
        f->err = SQLITE_OK;
        return rc;
    }
    /* A frame header with the database's size in pages commits: it is
     * handed over at once, and so is the page after it. A header written
     * again once its page is out (SQLite fixing checksums) is too. */
    int commit_page = f->commit_next;
    int commit_header = amt == WAL_FRAME_HEADER && be32((const unsigned char *)data + 4) != 0;
    f->commit_next = commit_header;
    if (!f->buf) f->buf = malloc(WALBUF_SIZE);
    int direct = !f->buf || amt > WALBUF_SIZE / 2;
    if (f->len && (direct || off != f->at + f->len || f->len + amt > WALBUF_SIZE) && (rc = wb_flush(f)) != SQLITE_OK) return rc;
    if (direct) return f->real->pMethods->xWrite(f->real, data, amt, off);
    if (!f->len) f->at = off;
    memcpy(f->buf + f->len, data, (size_t)amt);
    f->len += amt;
    if (commit_page || commit_header) rc = wb_flush(f);
    return rc;
}

static int wb_truncate(sqlite3_file *file, sqlite3_int64 size)
{
    wb_file *f = (wb_file *)file;
    int rc = f->is_wal ? wb_settle(f) : SQLITE_OK;
    return rc != SQLITE_OK ? rc : f->real->pMethods->xTruncate(f->real, size);
}

static int wb_sync(sqlite3_file *file, int flags)
{
    wb_file *f = (wb_file *)file;
    int rc = f->is_wal ? wb_settle(f) : SQLITE_OK;
    return rc != SQLITE_OK ? rc : f->real->pMethods->xSync(f->real, flags);
}

static int wb_file_size(sqlite3_file *file, sqlite3_int64 *size)
{
    wb_file *f = (wb_file *)file;
    int rc = f->is_wal ? wb_flush(f) : SQLITE_OK;
    return rc != SQLITE_OK ? rc : f->real->pMethods->xFileSize(f->real, size);
}

static int wb_lock(sqlite3_file *file, int level)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xLock(f->real, level);
}

static int wb_unlock(sqlite3_file *file, int level)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xUnlock(f->real, level);
}

static int wb_check_reserved(sqlite3_file *file, int *out)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xCheckReservedLock(f->real, out);
}

static int wb_file_control(sqlite3_file *file, int op, void *arg)
{
    wb_file *f = (wb_file *)file;
    if (f->is_wal) {
        int rc = wb_flush(f);
        if (rc != SQLITE_OK) return rc;
    }
    int rc = f->real->pMethods->xFileControl(f->real, op, arg);
    /* The layer's name ahead of the platform's, as SQLite asks of a shim. */
    if (op == SQLITE_FCNTL_VFSNAME && rc == SQLITE_OK) {
        char *inner = *(char **)arg;
        *(char **)arg = sqlite3_mprintf("%s/%z", wb_vfs.zName, inner);
    }
    return rc;
}

static int wb_sector_size(sqlite3_file *file)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xSectorSize(f->real);
}

static int wb_device(sqlite3_file *file)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xDeviceCharacteristics(f->real);
}

static int wb_shm_map(sqlite3_file *file, int page, int size, int extend, void volatile **out)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xShmMap(f->real, page, size, extend, out);
}

static int wb_shm_lock(sqlite3_file *file, int offset, int n, int flags)
{
    wb_file *f = (wb_file *)file;
    /* The end of a write transaction: its log is the operating system's. */
    if ((flags & SQLITE_SHM_UNLOCK) && offset <= WAL_WRITE_LOCK && offset + n > WAL_WRITE_LOCK) wb_settle_wal_of(f);
    return f->real->pMethods->xShmLock(f->real, offset, n, flags);
}

static void wb_shm_barrier(sqlite3_file *file)
{
    wb_file *f = (wb_file *)file;
    wb_settle_wal_of(f);
    f->real->pMethods->xShmBarrier(f->real);
}

static int wb_shm_unmap(sqlite3_file *file, int delete_flag)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xShmUnmap(f->real, delete_flag);
}

static int wb_fetch(sqlite3_file *file, sqlite3_int64 off, int amt, void **out)
{
    wb_file *f = (wb_file *)file;
    if (f->is_wal) {
        int rc = wb_flush(f);
        if (rc != SQLITE_OK) return rc;
    }
    return f->real->pMethods->xFetch(f->real, off, amt, out);
}

static int wb_unfetch(sqlite3_file *file, sqlite3_int64 off, void *p)
{
    wb_file *f = (wb_file *)file;
    return f->real->pMethods->xUnfetch(f->real, off, p);
}

static const sqlite3_io_methods wb_methods = {
    3,
    wb_close,
    wb_read,
    wb_write,
    wb_truncate,
    wb_sync,
    wb_file_size,
    wb_lock,
    wb_unlock,
    wb_check_reserved,
    wb_file_control,
    wb_sector_size,
    wb_device,
    wb_shm_map,
    wb_shm_lock,
    wb_shm_barrier,
    wb_shm_unmap,
    wb_fetch,
    wb_unfetch,
};

/* What SQLite's own file offers, with the calls it lacks left out. */
static const sqlite3_io_methods *wb_methods_for(const sqlite3_io_methods *real)
{
    static sqlite3_io_methods v1, v2;
    if (real->iVersion >= 3) return &wb_methods;
    sqlite3_io_methods *m = real->iVersion == 2 ? &v2 : &v1;
    *m = wb_methods;
    m->iVersion = real->iVersion;
    if (real->iVersion < 3) m->xFetch = NULL, m->xUnfetch = NULL;
    if (real->iVersion < 2) m->xShmMap = NULL, m->xShmLock = NULL, m->xShmBarrier = NULL, m->xShmUnmap = NULL;
    return m;
}

#define WB_HEAD ((sizeof(wb_file) + 15) & ~(size_t)15)

static int wb_open(sqlite3_vfs *vfs, sqlite3_filename name, sqlite3_file *file, int flags, int *out_flags)
{
    (void)vfs;
    wb_file *f = (wb_file *)file;
    memset(f, 0, sizeof(*f));
    f->real = (sqlite3_file *)((char *)file + WB_HEAD);
    int rc = real_vfs()->xOpen(real_vfs(), name, f->real, flags, out_flags);
    if (rc != SQLITE_OK || !f->real->pMethods) {
        /* SQLite calls xClose only when pMethods is set: left unset. */
        if (f->real->pMethods) f->real->pMethods->xClose(f->real);
        f->base.pMethods = NULL;
        return rc != SQLITE_OK ? rc : SQLITE_CANTOPEN;
    }
    f->name = name;
    f->is_wal = (flags & SQLITE_OPEN_WAL) != 0;
    sqlite3_mutex *m = sqlite3_mutex_alloc(SQLITE_MUTEX_STATIC_APP1);
    sqlite3_mutex_enter(m);
    if (flags & SQLITE_OPEN_MAIN_DB) {
        f->next = wb_mains;
        wb_mains = f;
    } else if (f->is_wal && name) {
        /* SQLite names a database's log after it. */
        size_t n = strlen(name);
        for (wb_file *d = wb_mains; d; d = d->next)
            if (d->name && !d->wal && n == strlen(d->name) + 4 && strncmp(name, d->name, n - 4) == 0 && !strcmp(name + n - 4, "-wal")) {
                d->wal = f;
                f->main = d;
                break;
            }
    }
    sqlite3_mutex_leave(m);
    f->base.pMethods = wb_methods_for(f->real->pMethods);
    return SQLITE_OK;
}

static int wb_delete(sqlite3_vfs *v, const char *name, int sync) { (void)v; return real_vfs()->xDelete(real_vfs(), name, sync); }
static int wb_access(sqlite3_vfs *v, const char *name, int flags, int *out) { (void)v; return real_vfs()->xAccess(real_vfs(), name, flags, out); }
static int wb_full_pathname(sqlite3_vfs *v, const char *name, int n, char *out) { (void)v; return real_vfs()->xFullPathname(real_vfs(), name, n, out); }
static void *wb_dl_open(sqlite3_vfs *v, const char *name) { (void)v; return real_vfs()->xDlOpen(real_vfs(), name); }
static void wb_dl_error(sqlite3_vfs *v, int n, char *out) { (void)v; real_vfs()->xDlError(real_vfs(), n, out); }
static void (*wb_dl_sym(sqlite3_vfs *v, void *h, const char *sym))(void) { (void)v; return real_vfs()->xDlSym(real_vfs(), h, sym); }
static void wb_dl_close(sqlite3_vfs *v, void *h) { (void)v; real_vfs()->xDlClose(real_vfs(), h); }
static int wb_randomness(sqlite3_vfs *v, int n, char *out) { (void)v; return real_vfs()->xRandomness(real_vfs(), n, out); }
static int wb_sleep(sqlite3_vfs *v, int us) { (void)v; return real_vfs()->xSleep(real_vfs(), us); }
static int wb_current_time(sqlite3_vfs *v, double *out) { (void)v; return real_vfs()->xCurrentTime(real_vfs(), out); }
static int wb_last_error(sqlite3_vfs *v, int n, char *out) { (void)v; return real_vfs()->xGetLastError(real_vfs(), n, out); }
static int wb_current_time64(sqlite3_vfs *v, sqlite3_int64 *out) { (void)v; return real_vfs()->xCurrentTimeInt64(real_vfs(), out); }

const char *bd_walbuf_vfs(void)
{
    sqlite3_mutex *m = sqlite3_mutex_alloc(SQLITE_MUTEX_STATIC_APP1);
    sqlite3_mutex_enter(m);
    if (!wb_vfs.zName) {
        sqlite3_vfs *real = sqlite3_vfs_find(NULL);
        if (real && real->iVersion >= 2) {
            sqlite3_vfs v = {0};
            v.iVersion = 2;
            v.szOsFile = (int)(WB_HEAD + (size_t)real->szOsFile);
            v.mxPathname = real->mxPathname;
            v.zName = "brodalf-walbuf";
            v.pAppData = real;
            v.xOpen = wb_open;
            v.xDelete = wb_delete;
            v.xAccess = wb_access;
            v.xFullPathname = wb_full_pathname;
            v.xDlOpen = wb_dl_open;
            v.xDlError = wb_dl_error;
            v.xDlSym = wb_dl_sym;
            v.xDlClose = wb_dl_close;
            v.xRandomness = wb_randomness;
            v.xSleep = wb_sleep;
            v.xCurrentTime = wb_current_time;
            v.xGetLastError = wb_last_error;
            v.xCurrentTimeInt64 = wb_current_time64;
            wb_vfs = v;
            if (sqlite3_vfs_register(&wb_vfs, 0) != SQLITE_OK) wb_vfs.zName = NULL;
        }
    }
    const char *name = wb_vfs.zName;
    sqlite3_mutex_leave(m);
    return name;
}
