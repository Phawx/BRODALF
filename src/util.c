#include "internal.h"

#include "blake3.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* The catalog whose job is running, for byte counts from the hashing loop.
 * One job runs at a time. */
static bd_catalog *g_io_cat;
/* The running job's cancel flag, for the copy loop and hashing threads. */
static volatile long *volatile g_cancel;

void bd_catalog_cancel(bd_catalog *cat)
{
    if (cat) bd_flag_set(&cat->cancel, 1);
}

void bd_cancel_reset(bd_catalog *cat)
{
    bd_flag_set(&cat->cancel, 0);
    g_cancel = &cat->cancel;
}

int bd_cancelled(bd_catalog *cat)
{
    return bd_flag_get(&cat->cancel) != 0;
}

int bd_cancel_pending(void)
{
    volatile long *f = g_cancel;
    return f && bd_flag_get(f) != 0;
}

/* The catalog is going away. */
void bd_cancel_forget(bd_catalog *cat)
{
    if (g_cancel == &cat->cancel) g_cancel = NULL;
}

bd_status bd_fail_cancelled(bd_catalog *cat)
{
    return bd_fail(cat, BD_ERR_CANCELLED, "stopped; what was done until then is kept");
}

bd_status bd_fail(bd_catalog *cat, bd_status status, const char *fmt, ...)
{
    if (cat) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(cat->err, sizeof(cat->err), fmt, ap);
        va_end(ap);
        cat->fail_errno = 0;
    }
    return status;
}

int bd_io_on_disk(int e)
{
#ifdef EDQUOT
    if (e == EDQUOT) return 1;
#endif
    return e == ENOSPC || e == EROFS || e == EACCES || e == EPERM;
}

const char *bd_io_words(int e, char *buf, size_t cap)
{
#ifdef EDQUOT
    if (e == EDQUOT) e = ENOSPC;
#endif
    switch (e) {
    case ENOSPC: return "the disk is full";
    case EROFS: return "the disk is read-only";
    case EACCES:
    case EPERM: return "no permission to write there, or the disk is write-protected";
    case EIO: return "the disk gave an error";
    case 0: return "the system did not say why";
    default: snprintf(buf, cap, "%s", strerror(e)); return buf;
    }
}

bd_status bd_fail_io(bd_catalog *cat, bd_status status, int e, const char *fmt, ...)
{
    if (cat) {
        char what[sizeof(cat->err) - 200], buf[128];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(what, sizeof(what), fmt, ap);
        va_end(ap);
        snprintf(cat->err, sizeof(cat->err), "%s: %s", what, bd_io_words(e, buf, sizeof(buf)));
        cat->fail_errno = bd_io_on_disk(e) ? e : 0;
    }
    return status;
}

int bd_own_file_remove(const char *path)
{
    return bd_remove(path);
}

int bd_own_file_rename(const char *from, const char *to)
{
    return bd_rename_noreplace(from, to) == -1 ? -1 : 0; /* -2: renamed, only not confirmed */
}

int bd_catalog_failed_on_disk(const bd_catalog *cat)
{
    return cat ? cat->fail_errno : 0;
}

/* The working copy's disk (the temp folder's), as SQLite found it full or
 * read-only: said with the temp folder named, not as the database's own
 * disk (critique 0.23.0, U207). */
static bd_status fail_work_disk(bd_catalog *cat, const char *what, int e)
{
    char tmp[1024] = "", buf[128];
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) snprintf(tmp, sizeof(tmp), "(not known)");
    if (e == ENOSPC)
        bd_fail(cat, BD_ERR_DB, "%s: the temp folder %s is full: its disk has no room for the database's working copy. "
                                "Free up room on that disk", what, tmp);
    else
        bd_fail(cat, BD_ERR_DB, "%s: the temp folder %s, which holds the database's working copy, cannot be written: %s",
                what, tmp, bd_io_words(e, buf, sizeof(buf)));
    cat->fail_errno = e;
    return BD_ERR_DB;
}

int64_t bd_test_clock_ms = 0;

bd_status bd_fail_db(bd_catalog *cat, const char *what)
{
    if (cat && cat->db && !cat->in_memory) {
        int rc = sqlite3_extended_errcode(cat->db), sys = sqlite3_system_errno(cat->db);
        if ((rc & 0xff) == SQLITE_FULL) return fail_work_disk(cat, what, ENOSPC);
        if (((rc & 0xff) == SQLITE_IOERR || (rc & 0xff) == SQLITE_READONLY || (rc & 0xff) == SQLITE_CANTOPEN) &&
            bd_io_on_disk(sys))
            return fail_work_disk(cat, what, sys);
    }
    return bd_fail(cat, BD_ERR_DB, "%s: %s", what, cat && cat->db ? sqlite3_errmsg(cat->db) : "no database");
}

void bd_logf(bd_log_fn log, void *ctx, const char *fmt, ...)
{
    if (!log) return;
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    log(ctx, buf);
}

char *bd_strdup(const char *s)
{
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

char *bd_sprintf(const char *fmt, ...)
{
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return NULL; }
    char *s = malloc((size_t)n + 1);
    if (s) vsnprintf(s, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return s;
}

char *bd_path_join(const char *a, const char *b)
{
    if (!b || !*b) return bd_strdup(a);
    size_t la = strlen(a);
    while (la > 0 && (a[la - 1] == '/' || a[la - 1] == '\\')) la--;
    while (*b == '/' || *b == '\\') b++;
    size_t lb = strlen(b);
    char *s = malloc(la + lb + 2);
    if (!s) return NULL;
    memcpy(s, a, la);
    s[la] = '/';
    memcpy(s + la + 1, b, lb + 1);
    return s;
}

char *bd_rel_dirname(const char *rel)
{
    const char *slash = strrchr(rel, '/');
    if (!slash) return bd_strdup("");
    size_t n = (size_t)(slash - rel);
    char *d = malloc(n + 1);
    if (!d) return NULL;
    memcpy(d, rel, n);
    d[n] = '\0';
    return d;
}

/* bd_nfd (below, with the table in nfd_table.h) gives a name in its
 * decomposed form, so names typed either way compare equal. */
char *bd_nfd(const char *s);

int bd_same_name(const char *a, const char *b)
{
    if (!a || !b) return 0;
    if (strcmp(a, b) == 0) return 1;
    char *x = bd_nfd(a), *y = bd_nfd(b);
    int same = x && y && strcmp(x, y) == 0;
    free(x);
    free(y);
    return same;
}

int bd_test_fold_case = 0;

#include "nfd_table.h"

/* The decomposition of code point cp, or NULL. */
static const unsigned short *nfd_of(unsigned cp)
{
    size_t lo = 0, hi = sizeof(BD_NFD_TABLE) / sizeof(BD_NFD_TABLE[0]);
    if (cp < 0xC0 || cp > 0xFFFF) return NULL;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (BD_NFD_TABLE[mid][0] == cp) return &BD_NFD_TABLE[mid][1];
        if (BD_NFD_TABLE[mid][0] < cp) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

int bd_combining_class(unsigned cp)
{
    size_t lo = 0, hi = sizeof(BD_CCC_TABLE) / sizeof(BD_CCC_TABLE[0]);
    if (cp < 0x300 || cp > 0xFFFF) return 0;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp < BD_CCC_TABLE[mid][0]) hi = mid;
        else if (cp > BD_CCC_TABLE[mid][1]) lo = mid + 1;
        else return BD_CCC_TABLE[mid][2];
    }
    return 0;
}

static size_t put_utf8(char *out, unsigned cp)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

/* The code point s starts with, in *cp, and its length in bytes; 0 for a
 * byte that does not start a character of up to three bytes (copied as
 * it is). */
static size_t get_utf8(const unsigned char *p, unsigned *cp)
{
    if (*p >= 0xC2 && *p < 0xE0 && (p[1] & 0xC0) == 0x80) {
        *cp = ((unsigned)(*p & 0x1F) << 6) | (p[1] & 0x3F);
        return 2;
    }
    if (*p >= 0xE0 && *p < 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        *cp = ((unsigned)(*p & 0x0F) << 12) | ((unsigned)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return *cp >= 0x800 ? 3 : 0;
    }
    return 0;
}

/* A Hangul syllable as its two or three letters (jamo), by the formula of
 * the Unicode standard (chapter 3.12); 0 for any other code point. */
static int hangul_nfd(unsigned cp, unsigned out[3])
{
    if (cp < 0xAC00 || cp > 0xD7A3) return 0;
    unsigned s = cp - 0xAC00, t = s % 28;
    out[0] = 0x1100 + s / (21 * 28);
    out[1] = 0x1161 + (s % (21 * 28)) / 28;
    if (!t) return 2;
    out[2] = 0x11A7 + t;
    return 3;
}

char *bd_nfd(const char *s)
{
    if (!s) return NULL;
    size_t n = strlen(s);
    char *out = malloc(n * BD_NFD_GROWTH + 1);
    if (!out) return NULL;
    size_t o = 0;
    size_t marks = 0; /* where the combining marks written last start, or 0 */
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned cp, d[BD_NFD_WIDTH];
        size_t len = get_utf8(p, &cp);
        int k = 0;
        if (!len) {
            out[o++] = (char)*p++;
            marks = 0;
            continue;
        }
        const unsigned short *t = nfd_of(cp);
        if (t)
            for (; k < BD_NFD_WIDTH && t[k]; k++) d[k] = t[k];
        else if (!(k = hangul_nfd(cp, d)))
            d[k++] = cp;
        p += len;
        for (int i = 0; i < k; i++) {
            int c = bd_combining_class(d[i]);
            if (!c) {
                o += put_utf8(out + o, d[i]);
                marks = 0;
                continue;
            }
            /* Marks after a letter go in the order of their classes, a
             * mark of the same class after the one typed first. */
            if (!marks) marks = o;
            size_t at = o;
            while (at > marks) {
                size_t prev = at - 1;
                while (prev > marks && ((unsigned char)out[prev] & 0xC0) == 0x80) prev--;
                unsigned pc;
                if (!get_utf8((const unsigned char *)out + prev, &pc) || bd_combining_class(pc) <= c) break;
                at = prev;
            }
            char buf[3];
            size_t bl = put_utf8(buf, d[i]);
            memmove(out + at + bl, out + at, o - at);
            memcpy(out + at, buf, bl);
            o += bl;
        }
    }
    out[o] = '\0';
    return out;
}

char *bd_path_key(const char *rel)
{
#ifdef _WIN32
    return bd_fold_case(rel);
#else
    return bd_test_fold_case ? bd_fold_case(rel) : NULL;
#endif
}

const char *bd_rel_basename(const char *rel)
{
    const char *slash = strrchr(rel, '/');
    return slash ? slash + 1 : rel;
}

int bd_hash_file(const char *path, FILE *copy_to, char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out)
{
    return bd_hash_copy(path, NULL, copy_to, NULL, hex_out, size_out);
}

void bd_uuid_v4(char out[37])
{
    unsigned char b[16];
    if (bd_random_bytes(b, sizeof(b)) != 0) {
        /* Should not happen; fall back to time so we never return garbage. */
        int64_t t = bd_now_ms();
        for (int i = 0; i < 16; i++) b[i] = (unsigned char)(t >> ((i % 8) * 8)) ^ (unsigned char)(i * 37);
    }
    b[6] = (unsigned char)((b[6] & 0x0f) | 0x40);
    b[8] = (unsigned char)((b[8] & 0x3f) | 0x80);
    snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

char *bd_media_catalog_dir(const bd_catalog *cat, const char *root)
{
    char *m = bd_path_join(root, BD_MEDIA_DIR);
    if (!m) return NULL;
    char *d = bd_path_join(m, cat->uuid);
    free(m);
    return d;
}

#define NAME_MAX_LEN 255 /* bytes on Linux, UTF-16 units on Windows */

int bd_name_fits(const char *name)
{
    size_t n = strlen(name);
    if (n <= NAME_MAX_LEN) return 1;
#ifdef _WIN32
    size_t units = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if ((*p & 0xC0) != 0x80) units++;
        if (*p >= 0xF0) units++;
    }
    return units <= NAME_MAX_LEN;
#else
    return 0;
#endif
}

/* The first bytes of BLAKE3(data), in hex. */
static void short_hash(const char *ctx, const char *data, size_t len, char *hex, size_t bytes)
{
    blake3_hasher h;
    uint8_t out[16];
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, ctx, strlen(ctx) + 1);
    blake3_hasher_update(&h, data, len);
    blake3_hasher_finalize(&h, out, bytes);
    for (size_t i = 0; i < bytes; i++) snprintf(hex + 2 * i, 3, "%02x", out[i]);
}

static const char *path_base(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p; p++)
#ifdef _WIN32
        if (*p == '/' || *p == '\\') base = p + 1;
#else
        if (*p == '/') base = p + 1;
#endif
    return base;
}

/* A short temp name is "~", 16 hex digits made from the file's name, 8 made
 * from those 16, then the marker: no one's own file has such a name. */
#define SHORT_TMP_CTX "brodalf short temp name"
#define SHORT_TMP_LEN 25

char *bd_temp_name_short(const char *path, int n)
{
    const char *base = path_base(path);
    char h[17], check[9];
    short_hash(SHORT_TMP_CTX, base, strlen(base), h, 8);
    short_hash(SHORT_TMP_CTX, h, 16, check, 4);
    return n ? bd_sprintf("%.*s~%s%s.%d" BD_TMP_MARKER, (int)(base - path), path, h, check, n)
             : bd_sprintf("%.*s~%s%s" BD_TMP_MARKER, (int)(base - path), path, h, check);
}

int bd_temp_name_is_short(const char *name)
{
    if (name[0] != '~' || strlen(name) < SHORT_TMP_LEN + sizeof(BD_TMP_MARKER) - 1) return 0;
    char check[9];
    short_hash(SHORT_TMP_CTX, name + 1, 16, check, 4);
    if (strncmp(name + 17, check, 8) != 0) return 0;
    const char *p = name + SHORT_TMP_LEN;
    if (*p == '.' && p[1] >= '0' && p[1] <= '9')
        for (p++; *p >= '0' && *p <= '9';) p++;
    return strcmp(p, BD_TMP_MARKER) == 0;
}

char *bd_temp_name(const char *path, int n)
{
    char *tmp = n ? bd_sprintf("%s.%d" BD_TMP_MARKER, path, n) : bd_sprintf("%s" BD_TMP_MARKER, path);
    if (!tmp || bd_name_fits(path_base(tmp))) return tmp;
    free(tmp);
    return bd_temp_name_short(path, n);
}

char *bd_name_with(const char *path, const char *tag, const char *suffix)
{
    const char *base = path_base(path);
    const char *dot = tag[0] ? strrchr(base, '.') : NULL;
    if (!dot || dot == base) dot = base + strlen(base); /* ".bashrc" has no extension */
    char *r = bd_sprintf("%.*s%s%s%s", (int)(dot - path), path, tag, dot, suffix);
    if (!r || bd_name_fits(path_base(r))) return r;
    free(r);
    /* Cut the name before its extension, and add a mark made from the whole
     * name, so that two names cut alike stay apart. */
    if (!tag[0] && (dot = strrchr(base, '.')) == NULL) dot = base + strlen(base);
    if (dot == base || strlen(dot) > 64) dot = base + strlen(base);
    char h[9];
    short_hash("brodalf shortened name", base, strlen(base), h, 4);
    size_t keep = (size_t)(dot - base);
    for (;;) {
        while (keep > 0 && ((unsigned char)base[keep] & 0xC0) == 0x80) keep--; /* never inside a character */
        r = bd_sprintf("%.*s~%s%s%s%s", (int)((size_t)(base - path) + keep), path, h, tag, dot, suffix);
        if (!r || bd_name_fits(path_base(r)) || !keep) return r;
        free(r);
        keep--;
    }
}

int bd_name_is_cut_of(const char *base, const char *name)
{
    char h[10];
    h[0] = '~';
    short_hash("brodalf shortened name", name, strlen(name), h + 1, 4);
    return strstr(base, h) != NULL;
}

FILE *bd_fopen_temp(const char *path, char **tmp_out)
{
    *tmp_out = NULL;
    int brief = 0;
    for (int i = 0; i < 1000; i++) {
        char *tmp = brief ? bd_temp_name_short(path, i) : bd_temp_name(path, i);
        if (!tmp) {
            errno = ENOMEM;
            return NULL;
        }
        errno = 0;
        FILE *f = bd_fopen_new(tmp);
        if (f) {
            *tmp_out = tmp;
            return f;
        }
        int e = errno;
        free(tmp);
        if (e == ENAMETOOLONG && !brief) { /* a file system with a lower limit */
            brief = 1;
            i = -1;
            continue;
        }
        if (e != EEXIST) {
            errno = e;
            return NULL;
        }
    }
    errno = EEXIST;
    return NULL;
}

char *bd_connected_root(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *st;
    char *root = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT root FROM temp.connected WHERE media_id=?", -1, &st, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(st, 1, media_id);
    if (sqlite3_step(st) == SQLITE_ROW) root = bd_strdup((const char *)sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    return root;
}

int bd_exec(bd_catalog *cat, const char *sql)
{
    /* A transaction ends as bd_commit ends it, also one of a single change
     * of files begun here. */
    size_t len = strlen(sql);
    while (len && (sql[len - 1] == ';' || sql[len - 1] == ' ')) len--;
    if (len >= 6 && strncmp(sql + len - 6, "COMMIT", 6) == 0) {
        char *before = len > 6 ? bd_sprintf("%.*s", (int)(len - 6), sql) : NULL;
        int rc = len > 6 && (!before || sqlite3_exec(cat->db, before, NULL, NULL, NULL) != SQLITE_OK) ? -1 : bd_commit(cat);
        free(before);
        return rc;
    }
    if (strncmp(sql, "SAVEPOINT ", 10) == 0 || strncmp(sql, "RELEASE ", 8) == 0 || strncmp(sql, "ROLLBACK TO ", 12) == 0)
        return bd_savepoint(cat, sql);
    if ((strncmp(sql, "WITH ", 5) == 0 || strncmp(sql, "UPDATE ", 7) == 0 || strncmp(sql, "DELETE ", 7) == 0 || strncmp(sql, "INSERT ", 7) == 0) && sqlite3_get_autocommit(cat->db)) {
        if (sqlite3_exec(cat->db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK) return -1;
        if (sqlite3_exec(cat->db, sql, NULL, NULL, NULL) == SQLITE_OK && bd_commit(cat) == 0) return 0;
        if (!sqlite3_get_autocommit(cat->db)) sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
        return -1;
    }
    return sqlite3_exec(cat->db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

int bd_txn_begin(bd_catalog *cat)
{
    return sqlite3_get_autocommit(cat->db) && bd_exec(cat, "BEGIN") == 0;
}

int bd_txn_end(bd_catalog *cat, int began, int ok)
{
    if (!began) return ok ? 0 : -1;
    if (ok && bd_exec(cat, "COMMIT") == 0) return 0;
    if (!sqlite3_get_autocommit(cat->db)) bd_exec(cat, "ROLLBACK");
    return -1;
}

void bd_catalog_set_progress(bd_catalog *cat, bd_progress_fn fn, void *ctx)
{
    cat->progress = fn;
    cat->progress_ctx = ctx;
    if (!fn && g_io_cat == cat) g_io_cat = NULL;
}


static void emit_as(bd_catalog *cat, int done, int recorded)
{
    bd_progress p;
    p.phase = cat->prog_phase ? cat->prog_phase : "";
    p.current = cat->prog_current;
    p.files_done = cat->prog_files;
    p.files_total = cat->prog_files_total;
    p.bytes_done = cat->prog_bytes;
    p.bytes_total = cat->prog_bytes_total;
    /* A total known ahead is an estimate (U83): never less than what is done. */
    if (p.files_total > 0 && p.files_total < p.files_done) p.files_total = p.files_done;
    if (p.bytes_total > 0 && p.bytes_total < p.bytes_done) p.bytes_total = p.bytes_done;
    p.file_bytes_done = cat->prog_file_bytes;
    p.file_bytes_total = cat->prog_file_total;
    p.done = done;
    p.recorded = recorded;
    cat->progress(cat->progress_ctx, &p);
}

static void emit(bd_catalog *cat, int done)
{
    emit_as(cat, done, 0);
}

void bd_report_recorded(bd_catalog *cat)
{
    if (!cat->progress) return;
    cat->progress_last_ms = bd_now_ms();
    emit_as(cat, 0, 1);
}

void bd_progress_begin(bd_catalog *cat, const char *phase, int64_t files_total, int64_t bytes_total)
{
    cat->prog_phase = phase;
    cat->prog_current[0] = '\0';
    cat->prog_files = cat->prog_bytes = 0;
    cat->prog_files_total = files_total;
    cat->prog_bytes_total = bytes_total;
    cat->prog_file_bytes = cat->prog_file_total = 0;
    cat->progress_last_ms = 0;
    g_io_cat = cat->progress ? cat : NULL;
    if (cat->progress) emit(cat, 0);
}

void bd_progress_skip(bd_catalog *cat, int64_t bytes)
{
    cat->prog_bytes_total -= bytes > 0 ? bytes : 0;
    if (cat->prog_bytes_total < cat->prog_bytes) cat->prog_bytes_total = cat->prog_bytes;
    /* Nor is it a file the count waits for (fix check 0.24.0, U83). */
    if (cat->prog_files_total > cat->prog_files) cat->prog_files_total--;
}

void bd_report(bd_catalog *cat, int64_t files_done, const char *current, int force)
{
    cat->prog_files = files_done;
    snprintf(cat->prog_current, sizeof(cat->prog_current), "%s", current ? current : "");
    if (!cat->progress) return;
    int64_t now = bd_now_ms();
    if (!force && now - cat->progress_last_ms < 100) return;
    cat->progress_last_ms = now;
    emit(cat, 0);
}

void bd_report_file(bd_catalog *cat, int64_t files_done, const char *current, int64_t size)
{
    cat->prog_file_bytes = 0;
    cat->prog_file_total = size;
    bd_report(cat, files_done, current, 0);
}

void bd_progress_end(bd_catalog *cat)
{
    cat->prog_current[0] = '\0';
    if (cat->progress) emit(cat, 1);
    if (g_io_cat == cat) g_io_cat = NULL;
}

static BD_THREAD_LOCAL void (*t_tick_fn)(void *ctx, int64_t bytes);
static BD_THREAD_LOCAL void *t_tick_ctx;

void bd_io_redirect(void (*fn)(void *ctx, int64_t bytes), void *ctx)
{
    t_tick_fn = fn;
    t_tick_ctx = ctx;
}

void bd_io_tick(int64_t bytes)
{
    if (t_tick_fn) { t_tick_fn(t_tick_ctx, bytes); return; }
    bd_catalog *cat = g_io_cat;
    if (!cat) return;
    cat->prog_bytes += bytes;
    cat->prog_file_bytes += bytes;
    int64_t now = bd_now_ms();
    if (now - cat->progress_last_ms < 100) return;
    cat->progress_last_ms = now;
    emit(cat, 0);
}

const char *bd_status_name(bd_status s)
{
    switch (s) {
    case BD_OK: return "ok";
    case BD_ERR_IO: return "I/O error";
    case BD_ERR_DB: return "database error";
    case BD_ERR_FORMAT: return "not a BRODALF catalog";
    case BD_ERR_LOCKED: return "catalog is locked";
    case BD_ERR_EXISTS: return "already exists";
    case BD_ERR_NOT_FOUND: return "not found";
    case BD_ERR_INVALID: return "invalid argument";
    case BD_ERR_NOMEM: return "out of memory";
    case BD_ERR_PASSPHRASE: return "passphrase needed or wrong";
    case BD_ERR_CANCELLED: return "stopped";
    case BD_ERR_DRIVE_GONE: return "drive unplugged or not answering";
    case BD_ERR_NOT_CONFIRMED: return "saved, but the disk did not confirm it lasts";
    }
    return "unknown error";
}

const char *bd_node_state_name(bd_node_state s)
{
    switch (s) {
    case BD_STATE_AVAILABLE: return "available";
    case BD_STATE_AVAILABLE_OLDER: return "older version available";
    case BD_STATE_OFFLINE: return "offline";
    case BD_STATE_NO_COPY: return "no copy";
    case BD_STATE_BAD: return "copy missing or damaged";
    case BD_STATE_DELETED: return "deleted from source";
    case BD_STATE_PARTIAL: return "partly available";
    case BD_STATE_PLACE_ONLY: return "only in an extra place, no drive has it";
    }
    return "unknown";
}

/* ---- A few threads for files read or written one by one ---------------- */

struct bd_pool {
    bd_mutex *m;
    bd_cond *work, *done;
    bd_thread *threads[BD_POOL_MAX];
    int helpers, low, stop;
    /* The round being run: fn(ctx, i) for each i < n. */
    void (*fn)(void *ctx, size_t i);
    void *ctx;
    size_t n, next, finished;
    int64_t ticked;      /* bytes the helpers read since the caller last passed them on */
};

/* Bytes read on a helper: passed on by the caller when the round ends (a
 * round is small, so the progress shown does not lag). Waking the caller
 * for each file cost more than the files did. */
static void pool_tick_in(void *ctx, int64_t bytes)
{
    bd_pool *p = ctx;
    bd_mutex_lock(p->m);
    p->ticked += bytes;
    bd_mutex_unlock(p->m);
}

static void pool_helper(void *arg)
{
    bd_pool *p = arg;
    if (p->low) bd_thread_low_priority();
    bd_io_redirect(pool_tick_in, p);
    bd_mutex_lock(p->m);
    for (;;) {
        while (!p->stop && p->next >= p->n) bd_cond_wait(p->work, p->m);
        if (p->stop) break;
        size_t i = p->next++;
        bd_mutex_unlock(p->m);
        p->fn(p->ctx, i);
        bd_mutex_lock(p->m);
        if (++p->finished == p->n) bd_cond_signal(p->done);
    }
    bd_mutex_unlock(p->m);
    bd_io_redirect(NULL, NULL);
}

bd_pool *bd_pool_new(int threads, int low)
{
    bd_pool *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    int helpers = threads - 1;
    if (helpers > BD_POOL_MAX) helpers = BD_POOL_MAX;
    p->low = low;
    if (helpers > 0) {
        p->m = bd_mutex_new();
        p->work = bd_cond_new();
        p->done = bd_cond_new();
        if (p->m && p->work && p->done)
            while (p->helpers < helpers && (p->threads[p->helpers] = bd_thread_start(pool_helper, p)) != NULL) p->helpers++;
    }
    if (!p->helpers) {
        /* None could start: everything runs on the caller's thread. */
        if (p->work) bd_cond_free(p->work);
        if (p->done) bd_cond_free(p->done);
        if (p->m) bd_mutex_free(p->m);
        p->m = NULL;
        p->work = p->done = NULL;
    }
    return p;
}

int bd_pool_threads(const bd_pool *p)
{
    return p ? p->helpers + 1 : 1;
}

void bd_pool_run(bd_pool *p, size_t n, void (*fn)(void *ctx, size_t i), void *ctx)
{
    if (!p || !p->helpers || n < 2) {
        for (size_t i = 0; i < n; i++) fn(ctx, i);
        return;
    }
    bd_mutex_lock(p->m);
    p->fn = fn;
    p->ctx = ctx;
    p->next = p->finished = 0;
    p->n = n;
    bd_cond_broadcast(p->work);
    for (;;) {
        /* The caller takes its share too, and passes the helpers' bytes on
         * to the progress shown (bd_io_tick from its own thread). */
        if (p->next < p->n) {
            size_t i = p->next++;
            bd_mutex_unlock(p->m);
            fn(ctx, i);
            bd_mutex_lock(p->m);
            p->finished++;
            continue;
        }
        if (p->finished == p->n) break;
        bd_cond_wait(p->done, p->m);
    }
    /* No helper takes anything more from this round. */
    p->n = p->next = p->finished = 0;
    int64_t ticked = p->ticked;
    p->ticked = 0;
    bd_mutex_unlock(p->m);
    if (ticked) bd_io_tick(ticked);
}

void bd_pool_free(bd_pool *p)
{
    if (!p) return;
    if (p->helpers) {
        bd_mutex_lock(p->m);
        p->stop = 1;
        bd_cond_broadcast(p->work);
        bd_mutex_unlock(p->m);
        for (int i = 0; i < p->helpers; i++) bd_thread_join(p->threads[i]);
        bd_cond_free(p->work);
        bd_cond_free(p->done);
        bd_mutex_free(p->m);
    }
    free(p);
}

int bd_pool_size_for_files(void)
{
    int cpus = bd_cpu_count();
    int t = cpus < 1 ? 1 : cpus;
    return t > 4 ? 4 : t;
}

void bd_size_text(int64_t n, char *out, size_t cap)
{
    static const char *const units[] = {"bytes", "KB", "MB", "GB", "TB", "PB"};
    if (n < 0) n = 0;
    double v = (double)n;
    int u = 0;
    /* Never "1000 KB": from 999.5 on it is the next unit. */
    while (v >= 999.5 && u < 5) { v /= 1024.0; u++; }
    if (!u) {
        snprintf(out, cap, n == 1 ? "1 byte" : "%lld bytes", (long long)n);
        return;
    }
    double tenths = (double)(int64_t)(v * 10 + 0.5) / 10;
    if (tenths >= 10) snprintf(out, cap, "%.0f %s", v, units[u]);
    else if (tenths == (double)(int64_t)tenths) snprintf(out, cap, "%.0f %s", tenths, units[u]);
    else snprintf(out, cap, "%.1f %s", tenths, units[u]);
}

/* ---- How far a job is and how long it still takes ------------------------ */

void bd_eta_reset(bd_eta *e) { memset(e, 0, sizeof(*e)); }

/* Before a job has shown what a file and a megabyte cost it, they are
 * taken to cost this: as on a USB hard drive. */
#define ETA_FILE_S 0.005
#define ETA_MB_S (1.0 / 80.0)
/* That counts as much as having seen this many files and megabytes. */
#define ETA_FILES 20.0
#define ETA_MBS 20.0

void bd_eta_add(bd_eta *e, int64_t now_ms, int64_t files_done, int64_t bytes_done)
{
    if (!e->started || files_done < e->files || bytes_done < e->bytes || now_ms < e->last_ms) {
        bd_eta_reset(e);
        e->started = 1;
        e->start_ms = e->last_ms = now_ms;
        e->files = files_done;
        e->bytes = bytes_done;
        return;
    }
    if (now_ms - e->last_ms < 200) return; /* too short to measure: with the next */
    double t = (double)(now_ms - e->last_ms) / 1000.0, f = (double)(files_done - e->files);
    double b = (double)(bytes_done - e->bytes) / (1024.0 * 1024.0);
    /* What ran long ago counts less: a drive slows down as it fills. */
    double keep = t >= 120 ? 0 : 1.0 - t / 120.0;
    e->ff = e->ff * keep + f * f;
    e->fb = e->fb * keep + f * b;
    e->bb = e->bb * keep + b * b;
    e->ft = e->ft * keep + f * t;
    e->bt = e->bt * keep + b * t;
    e->last_ms = now_ms;
    e->files = files_done;
    e->bytes = bytes_done;
}

int64_t bd_eta_left_ms(const bd_eta *e, int64_t files_left, int64_t bytes_left)
{
    if (!e->started || e->last_ms - e->start_ms < 5000) return -1;
    if (files_left < 0) files_left = 0;
    if (bytes_left < 0) bytes_left = 0;
    if (!files_left && !bytes_left) return 0;
    /* The two costs that fit what was measured best (least squares). */
    double ff = e->ff + ETA_FILES * ETA_FILES, bb = e->bb + ETA_MBS * ETA_MBS, fb = e->fb;
    double ft = e->ft + ETA_FILES * ETA_FILES * ETA_FILE_S, bt = e->bt + ETA_MBS * ETA_MBS * ETA_MB_S;
    double det = ff * bb - fb * fb;
    double per_file = det > 0 ? (ft * bb - bt * fb) / det : 0, per_mb = det > 0 ? (bt * ff - ft * fb) / det : 0;
    /* Neither is ever less than nothing: then the other is all of it. */
    if (per_file < 0) {
        per_file = 0;
        per_mb = bt / bb;
    } else if (per_mb < 0) {
        per_mb = 0;
        per_file = ft / ff;
    }
    double s = per_file * (double)files_left + per_mb * ((double)bytes_left / (1024.0 * 1024.0));
    return s > 1e12 ? -1 : (int64_t)(s * 1000.0);
}

int bd_eta_percent(int64_t files_done, int64_t files_total, int64_t bytes_done, int64_t bytes_total)
{
    double all = (double)bytes_total + (double)files_total * BD_ETA_FILE_BYTES;
    if (all <= 0) return 0;
    double p = ((double)bytes_done + (double)files_done * BD_ETA_FILE_BYTES) * 100.0 / all;
    return p < 0 ? 0 : p > 100 ? 100 : (int)p;
}
