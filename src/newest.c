/* The list of newest copies written beside each database copy on a drive.
 *
 * A plain drive can be read without BRODALF: each backup root has a folder
 * there. That folder holds the first copy made of each file, though. A file
 * that changed has its newer copies under .versions, a moved or renamed
 * file keeps its old name, a file in a folder set to be encrypted is a
 * sealed .bdenc, and deleted files are mixed in with the rest. So every
 * database copy gets a plain text file beside it, newest-copies-r<N>-<line>.txt,
 * naming each file whose newest copy on that drive is not in its own place,
 * and where that copy is. Like the database copies, none is ever
 * overwritten; a new one is written only when what it says changed since
 * the newest one there, which otherwise goes with the new database copy too
 * (the list to use has the highest number not above the copy's).
 *
 * Beside it goes checksums-r<N>-<line>.txt, every plain copy on the drive with
 * its BLAKE3 checksum in the form b3sum --check reads, so the copies can be
 * checked without BRODALF too; it too is written only when it changed.
 *
 * Drives that are encrypted or hide names get neither: their copies can be
 * read only with BRODALF, and on a drive that hides names a list of names
 * would undo the hiding. Every drive gets BRODALF itself instead, in its
 * BRODALF folder, named for its version (bd_app_to_media). */
#include "pagefile.h"
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef BRODALF_VERSION
#define BRODALF_VERSION "0.0.0"
#endif

#define LIST_PREFIX "newest-copies-r"
#define SUMS_PREFIX "checksums-r"
#define LIST_SUFFIX ".txt"

/* prefix, r<digits>[-<tag>], .txt: the lists beside the database copies. */
static int list_name_as(const char *name, const char *prefix)
{
    size_t a = strlen(prefix), b = strlen(LIST_SUFFIX), n = strlen(name), tl = strlen(BD_TMP_MARKER), k;
    if (n > tl && strcmp(name + n - tl, BD_TMP_MARKER) == 0) n -= tl;
    if (n <= a + b) return 0;
    for (k = 0; k < a; k++) if ((name[k] | 0x20) != prefix[k]) return 0;
    for (k = 0; k < b; k++) if ((name[n - b + k] | 0x20) != LIST_SUFFIX[k]) return 0;
    /* r<digits>, then perhaps "-" and letters and digits, to go with a
     * database copy whose name has such a tag. */
    int digits = 0, tag = 0, dash = 0;
    for (k = a; k < n - b; k++) {
        char c = name[k];
        int alnum = (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z');
        if (!dash && c >= '0' && c <= '9') digits++;
        else if (!dash && c == '-' && digits) dash = 1;
        else if (dash && alnum) tag++;
        else return 0;
    }
    return digits > 0 && (!dash || tag > 0);
}

int bd_newest_list_name(const char *name)
{
    return list_name_as(name, LIST_PREFIX);
}

int bd_checksum_list_name(const char *name)
{
    return list_name_as(name, SUMS_PREFIX);
}

static void put_time(FILE *f, int64_t ms)
{
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
#ifdef _WIN32
    if (localtime_s(&tm, &t) != 0) { fputs("unknown", f); return; }
#else
    if (!localtime_r(&t, &tm)) { fputs("unknown", f); return; }
#endif
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    fputs(buf, f);
}

/* A '/'-separated path as the PC writes it. Tabs and line breaks, which a
 * file name can hold on some systems, are shown as spaces so each file
 * stays on its own line. */
static void put_path(FILE *f, const char *p)
{
    for (; *p; p++) {
#ifdef _WIN32
        if (*p == '/') { fputc('\\', f); continue; }
#endif
        fputc(*p == '\t' || *p == '\r' || *p == '\n' ? ' ' : *p, f);
    }
}

typedef struct {
    int64_t id;
    char *name, *path;
    int active;
    int64_t files, here; /* current files; how many have a copy on this drive */
} list_root;

static void free_roots(list_root *r, size_t n)
{
    for (size_t i = 0; i < n; i++) { free(r[i].name); free(r[i].path); }
    free(r);
}

static void root_heading(FILE *f, const list_root *r)
{
    fputs("\r\n== ", f);
    put_path(f, r->name);
    fputs(" (from ", f);
    put_path(f, r->path);
    fputs(r->active ? ")" : ", no longer backed up)", f);
    fprintf(f, ": %lld file%s, %lld with a copy on this drive ==\r\n", (long long)r->files, r->files == 1 ? "" : "s",
            (long long)r->here);
}

static void root_end(FILE *f, const list_root *r, int listed)
{
    if (!listed && r->here) fputs("Every copy is in its own place.\r\n", f);
    int64_t missing = r->files - r->here;
    if (missing > 0)
        fprintf(f, "%lld file%s ha%s no copy on this drive: look on your other drives.\r\n", (long long)missing,
                missing == 1 ? "" : "s", missing == 1 ? "s" : "ve");
}

/* Writes the list into f. */
static bd_status write_list(bd_catalog *cat, int64_t media_id, FILE *f)
{
    bd_status s = BD_OK;
    sqlite3_stmt *q = NULL;
    list_root *roots = NULL;
    size_t nroots = 0, cap = 0;

    /* Each root's files, and how many have a copy here. The copies are
     * looked up from each file's own versions (CROSS JOIN keeps SQLite to
     * that order): started from the drive's copies, the count read every
     * copy on the drive once per file, which took an hour at 100,000
     * files. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT s.id, s.name, s.path, s.active,"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0),"
                           " (SELECT COUNT(*) FROM nodes n WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0 AND EXISTS("
                           "   SELECT 1 FROM versions v CROSS JOIN copies k ON k.version_id=v.id"
                           "   WHERE v.node_id=n.id AND k.media_id=?1 AND k.state='ok'))"
                           " FROM sources s ORDER BY s.name COLLATE NOCASE, s.id",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list backup roots");
    sqlite3_bind_int64(q, 1, media_id);
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (nroots == cap) {
            size_t nc = cap ? cap * 2 : 8;
            list_root *nr = realloc(roots, nc * sizeof(*nr));
            if (!nr) { s = BD_ERR_NOMEM; break; }
            roots = nr;
            cap = nc;
        }
        list_root *r = &roots[nroots];
        r->id = sqlite3_column_int64(q, 0);
        r->name = bd_strdup((const char *)sqlite3_column_text(q, 1));
        r->path = bd_strdup((const char *)sqlite3_column_text(q, 2));
        r->active = sqlite3_column_int(q, 3);
        r->files = sqlite3_column_int64(q, 4);
        r->here = sqlite3_column_int64(q, 5);
        nroots++;
        if (!r->name || !r->path) { s = BD_ERR_NOMEM; break; }
    }
    if (s == BD_OK && rc != SQLITE_DONE) s = bd_fail_db(cat, "list backup roots");
    sqlite3_finalize(q);
    q = NULL;
    if (s != BD_OK) { free_roots(roots, nroots); return s == BD_ERR_NOMEM ? bd_fail(cat, s, "out of memory") : s; }
    if (!nroots) {
        fputs("\r\nThere are no backup roots yet.\r\n", f);
        free_roots(roots, nroots);
        return BD_OK;
    }

    /* The copy on this drive to take for each file that has one: the
     * file's own version (for a deleted file, the one it had when it was
     * deleted) when the drive holds it, or else the highest version here.
     * A file that went back to earlier contents is back on an earlier
     * version, so the highest version number is not always its newest
     * contents. With one MAX() in the query, SQLite takes the other
     * columns from that row. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.source_id, n.rel_path, CASE WHEN n.deleted=0 THEN 0 WHEN n.left_out=0 THEN 1 ELSE 2 END, n.current_version_id, " BD_SQL_LAST_SEEN("n") ","
                           " k.path_on_media, k.encrypted, v.id, v.mtime_ns,"
                           " MAX((v.id IS n.current_version_id) * 4611686018427387904 + v.version_no)"
                           " FROM copies k JOIN versions v ON v.id=k.version_id JOIN nodes n ON n.id=v.node_id"
                           " JOIN sources s ON s.id=n.source_id"
                           " WHERE k.media_id=? AND k.state='ok' AND n.is_dir=0"
                           " GROUP BY v.node_id ORDER BY s.name COLLATE NOCASE, s.id, n.deleted, n.left_out, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK) {
        free_roots(roots, nroots);
        return bd_fail_db(cat, "list newest copies");
    }
    sqlite3_bind_int64(q, 1, media_id);
    size_t at = 0;          /* the root being written */
    int started = 0;        /* its heading is out */
    int listed = 0;         /* lines under it */
    int deleted_part = 0;   /* the part begun: 1 deleted from the PC, 2 left out by a skip rule */
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        int64_t sid = sqlite3_column_int64(q, 0);
        while (at < nroots && roots[at].id != sid) {
            if (!started) root_heading(f, &roots[at]);
            root_end(f, &roots[at], listed);
            at++;
            started = listed = deleted_part = 0;
        }
        if (at == nroots) break; /* cannot happen: every root is in the list */
        const list_root *r = &roots[at];
        if (!started) { root_heading(f, r); started = 1; }
        const char *rel = (const char *)sqlite3_column_text(q, 1);
        int deleted = sqlite3_column_int(q, 2);
        int64_t cur = sqlite3_column_type(q, 3) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 3);
        int64_t seen = sqlite3_column_int64(q, 4);
        const char *copy = (const char *)sqlite3_column_text(q, 5);
        int sealed = sqlite3_column_int(q, 6) != 0;
        int64_t vid = sqlite3_column_int64(q, 7);
        int64_t mtime_ns = sqlite3_column_int64(q, 8);
        if (!rel || !copy) continue;

        size_t nl = strlen(r->name), vl = strlen(BD_VERSIONS_DIR);
        int own = strncmp(copy, r->name, nl) == 0 && copy[nl] == '/' && strcmp(copy + nl + 1, rel) == 0;
        if (sealed && !own) {
            size_t cl = strlen(copy), sl = strlen(BD_SEALED_SUFFIX);
            own = cl > sl && strcmp(copy + cl - sl, BD_SEALED_SUFFIX) == 0 && strncmp(copy, r->name, nl) == 0 &&
                  copy[nl] == '/' && strlen(rel) == cl - sl - nl - 1 && strncmp(copy + nl + 1, rel, cl - sl - nl - 1) == 0;
        }
        int in_versions = strncmp(copy, BD_VERSIONS_DIR, vl) == 0 && copy[vl] == '/';
        int older = !deleted && vid != cur;
        if (!deleted && own && !sealed && !older) continue; /* in its own place: nothing to say */

        if (deleted != deleted_part) {
            fputs(deleted == 1 ? "Deleted from the PC (their copies are still here, mixed in with the rest):\r\n"
                               : "Left out by a skip rule (still in their folders when last scanned, but no longer backed up):\r\n", f);
            deleted_part = deleted;
        }
        put_path(f, rel);
        fputc('\t', f);
        put_path(f, copy);
        fputc('\t', f);
        int parts = 0;
        if (deleted) {
            fputs(deleted == 1 ? "deleted, last seen " : "left out by a skip rule, last seen ", f);
            put_time(f, seen);
            if (cur && vid != cur)
                fputs(deleted == 1 ? "; an older version: its last version before it was deleted is not on this drive"
                                   : "; an older version: its last version before it was left out is not on this drive", f);
            parts++;
        } else if (older) {
            fputs("an older version: the file changed since, and its newest copy is not on this drive", f);
            parts++;
        } else if (in_versions) {
            fputs("a newer version", f);
            parts++;
        } else if (!own) {
            fputs("moved or renamed: the copy has the old name", f);
            parts++;
        }
        if (sealed) {
            fputs(parts ? "; sealed, only BRODALF can open it" : "sealed, only BRODALF can open it", f);
            parts++;
        }
        if (!deleted && mtime_ns > 0) {
            fputs(parts ? "; modified " : "modified ", f);
            put_time(f, mtime_ns / 1000000);
        }
        fputs("\r\n", f);
        listed++;
    }
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) s = bd_fail_db(cat, "list newest copies");
    sqlite3_finalize(q);
    for (; s == BD_OK && at < nroots; at++) {
        if (!started) root_heading(f, &roots[at]);
        root_end(f, &roots[at], listed);
        started = listed = 0;
    }
    free_roots(roots, nroots);
    return s;
}

static bd_status write_file(bd_catalog *cat, int64_t media_id, const char *label, const char *catalog_name, const char *path)
{
    FILE *f = bd_fopen(path, "wb");
    if (!f) return bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    fputs("\xEF\xBB\xBF", f); /* UTF-8, so Notepad shows every name right */
    fputs("BRODALF: where the newest copy of each file is on this drive\r\n\r\nDrive \"", f);
    put_path(f, label ? label : "");
    fputs("\", database ", f);
    put_path(f, cat->uuid);
    fprintf(f, ", revision %lld, written ", (long long)bd_catalog_revision(cat));
    put_time(f, bd_now_ms());
    fputs(".\r\nIt was written with the copy of the database beside it named ", f);
    put_path(f, catalog_name);
    fputs(", and goes with\r\nlater copies too until a list with a higher number is written.\r\n\r\n"
          "To get your files back without BRODALF, copy each backup root's folder off this drive as it is.\r\n"
          "Those folders hold the first copy made of each file. Every file named below has its newest copy\r\n"
          "on this drive somewhere else: take that copy instead, and give it the name in the first column.\r\n"
          "\r\n"
          "- A file that changed has its newer copies in the .versions folder, named like report.v3.docx.\r\n"
          "- A file that was moved or renamed keeps its old name here.\r\n"
          "- A copy ending in .bdenc is sealed: only BRODALF can open it, with the passphrase or the recovery key.\r\n"
          "- Files deleted from the PC are still on the drive, mixed in with the rest. They are listed after\r\n"
          "  each backup root's other files.\r\n"
          "- A backup writes a new list next to its copy of the database when what the list says changed:\r\n"
          "  use the list with the highest number that is not above that of the newest copy of the database\r\n"
          "  here (catalog-r<number>-<letters>.brodalf). A list that could not be written is a problem BRODALF shows\r\n"
          "  for the drive until a backup writes one: until then the newest list misses what was backed up.\r\n"
          "- checksums-r<number>-<letters>.txt has every copy here that is not sealed, with its checksum: use the one\r\n"
          "  with the highest number in the same way. To check the copies without BRODALF, run\r\n"
          "  b3sum --check checksums-r<number>-<letters>.txt  in this folder.\r\n"
          "\r\n"
          "Each line is the file in its backup root, a tab, its newest copy here (starting from this folder),\r\n"
          "a tab, and what it is.\r\n",
          f);
    bd_status s = write_list(cat, media_id, f);
    if (s == BD_OK && (fflush(f) != 0 || ferror(f))) s = bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    if (fclose(f) != 0 && s == BD_OK) s = bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    return s;
}

/* One line of b3sum's check format, "<checksum>  <path>". A path with a
 * backslash or a line break in it is written as b3sum writes one: the line
 * starts with a backslash, and those are written \\, \n and \r. */
static void put_sum_line(FILE *f, const char *hash, const char *path)
{
    int escaped = strpbrk(path, "\\\n\r") != NULL;
    if (escaped) fputc('\\', f);
    fputs(hash, f);
    fputs("  ", f);
    for (const char *p = path; *p; p++) {
        if (escaped && *p == '\\') fputs("\\\\", f);
        else if (escaped && *p == '\n') fputs("\\n", f);
        else if (escaped && *p == '\r') fputs("\\r", f);
        else fputc(*p, f);
    }
    fputc('\n', f);
}

/* Every good copy on the drive that is not sealed, with its checksum: the
 * whole file is lines b3sum --check reads (it takes no other lines), the
 * paths starting from the folder the list is in. */
static bd_status write_checksums(bd_catalog *cat, int64_t media_id, const char *label, const char *catalog_name, const char *path)
{
    (void)label;
    (void)catalog_name;
    FILE *f = bd_fopen(path, "wb");
    if (!f) return bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    bd_status s = BD_OK;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.hash, k.path_on_media FROM copies k JOIN versions v ON v.id=k.version_id"
                           " WHERE k.media_id=? AND k.state='ok' AND k.encrypted=0 ORDER BY k.path_on_media",
                           -1, &q, NULL) != SQLITE_OK)
        s = bd_fail_db(cat, "list the copies' checksums");
    else {
        sqlite3_bind_int64(q, 1, media_id);
        int rc;
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            const char *hash = (const char *)sqlite3_column_text(q, 0), *rel = (const char *)sqlite3_column_text(q, 1);
            if (hash && rel && strlen(hash) == 64) put_sum_line(f, hash, rel);
        }
        if (rc != SQLITE_DONE) s = bd_fail_db(cat, "list the copies' checksums");
        sqlite3_finalize(q);
    }
    if (s == BD_OK && (fflush(f) != 0 || ferror(f))) s = bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    if (fclose(f) != 0 && s == BD_OK) s = bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    return s;
}

typedef bd_status (*list_writer)(bd_catalog *cat, int64_t media_id, const char *label, const char *catalog_name, const char *path);

/* 1 if the drive is plain (not encrypted, names not hidden), with its
 * label in *label (free it); 0 if not; -1 on an error. */
static int plain_drive(bd_catalog *cat, int64_t media_id, char **label)
{
    sqlite3_stmt *q;
    int plain = 0;
    *label = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT encrypted, hide_names, label FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) {
        bd_fail_db(cat, "find drive");
        return -1;
    }
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        plain = sqlite3_column_int(q, 0) == 0 && sqlite3_column_int(q, 1) == 0;
        *label = bd_strdup((const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    return plain;
}

int bd_media_has_lists(bd_catalog *cat, int64_t media_id)
{
    char *label;
    int yes = plain_drive(cat, media_id, &label) == 1;
    free(label);
    return yes;
}

/* A file's bytes copied to to, flushed to the disk; to made new when
 * fresh (never written over). 0 or -1. */
static int copy_flushed(const char *from, const char *to, int fresh)
{
    FILE *in = bd_fopen_own(from), *out = !in ? NULL : fresh ? bd_fopen_new(to) : bd_fopen(to, "wb");
    int bad = !in || !out;
    char buf[65536];
    size_t n;
    while (!bad && (n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) bad = 1;
    if (in && ferror(in)) bad = 1;
    if (out) {
        if (fflush(out) != 0 || ferror(out) || bd_fsync(out) != 0) bad = 1;
        if (fclose(out) != 0) bad = 1;
    }
    if (in) fclose(in);
    return bad ? -1 : 0;
}

/* 1 when the two files hold the same bytes after the first skip lines of
 * each. */
static int same_after(const char *a, const char *b, int skip)
{
    FILE *x = bd_fopen_own(a), *y = x ? bd_fopen_own(b) : NULL;
    char *p = x && y ? malloc(2 * 65536) : NULL;
    int same = p != NULL;
    for (int i = 0; same && i < skip; i++) {
        int c, d;
        while ((c = fgetc(x)) != EOF && c != '\n') {}
        while ((d = fgetc(y)) != EOF && d != '\n') {}
        if (c == EOF || d == EOF) same = 0;
    }
    while (same) {
        size_t n = fread(p, 1, 65536, x), m = fread(p + 65536, 1, 65536, y);
        if (n != m || memcmp(p, p + 65536, n) != 0) same = 0;
        else if (n == 0) break;
    }
    if (same && (ferror(x) || ferror(y))) same = 0;
    free(p);
    if (y) fclose(y);
    if (x) fclose(x);
    return same;
}

/* The list of this line of the database (prefix<number>-<tag>.txt) with the
 * highest number below the one looked for. */
typedef struct { const char *prefix; char end[32]; int64_t below, best; char *name; } list_before;

static int list_before_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    list_before *l = ctx;
    if (st->is_dir) return BD_WALK_SKIP;
    size_t pl = strlen(l->prefix), sl = strlen(l->end), n = strlen(rel);
    if (!st->is_file || n <= pl + sl || n - pl - sl > 18 || strncmp(rel, l->prefix, pl) != 0 ||
        strcmp(rel + n - sl, l->end) != 0)
        return 0;
    int64_t num = 0;
    for (size_t k = pl; k < n - sl; k++) {
        if (rel[k] < '0' || rel[k] > '9') return 0;
        num = num * 10 + (rel[k] - '0');
    }
    if (num < l->below && num > l->best) {
        char *keep = bd_strdup(rel);
        if (keep) { free(l->name); l->name = keep; l->best = num; }
    }
    return 0;
}

static void walk_quiet(void *ctx, const char *path, const char *message);

/* 1 when the list made (a file on this PC) says what the newest list on the
 * drive from before revision rev says, its first skip lines aside (which
 * revision, written when, beside which copy of the database). */
static int as_list_before(bd_catalog *cat, bd_store *store, int64_t media_id, const char *prefix, int64_t rev, int skip,
                          const char *made)
{
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    list_before l = {prefix, "", rev, 0, NULL};
    char tag[9];
    bd_line_tag(cat, tag);
    snprintf(l.end, sizeof(l.end), "-%s" LIST_SUFFIX, tag);
    if (dir) bd_walk(dir, list_before_cb, walk_quiet, &l);
    int same = 0;
    char *path = NULL;
    int is_temp = 0;
    if (l.name && bd_store_fetch(store, l.name, &path, &is_temp) == 0) {
        same = same_after(made, path, skip);
        bd_store_release(path, is_temp);
    }
    free(l.name);
    free(dir);
    free(root);
    return same;
}

/* Writes a list named prefix, the revision (and tag) of its database copy,
 * and .txt beside that copy, unless it is there already, or it would say
 * what the newest list there before it says (its first skip lines aside):
 * that one goes with this copy of the database too. Nothing on the drive is
 * written over. */
static bd_status put_list(bd_catalog *cat, int64_t media_id, const char *prefix, const char *what, list_writer write,
                          int skip, const char *catalog_name)
{
    char *label = NULL;
    int plain = plain_drive(cat, media_id, &label);
    if (plain <= 0) { free(label); return plain < 0 ? BD_ERR_DB : BD_OK; }

    bd_store *store = bd_store_open(cat, media_id);
    if (!store) { free(label); return BD_ERR_NOT_FOUND; }
    bd_status s = BD_OK;
    /* Named as its copy of the database is, catalog-r<number>-<line>
     * .brodalf: one of another line gets a list of its own beside it. */
    char rel[96], tmp[128], own_name[64], tag[9];
    int64_t rev = bd_catalog_revision(cat);
    bd_line_tag(cat, tag);
    snprintf(own_name, sizeof(own_name), "catalog-r%08lld-%s.brodalf", (long long)rev, tag);
    const char *cn = catalog_name && *catalog_name ? catalog_name : own_name;
    size_t cl = strlen(cn), pl = strlen("catalog-r"), sl = strlen(".brodalf");
    snprintf(rel, sizeof(rel), "%s%.*s" LIST_SUFFIX, prefix, (int)(cl - pl - sl), cn + pl);
    snprintf(tmp, sizeof(tmp), "%s" BD_TMP_MARKER, rel);
    bd_remote_stat st;
    int there = store->ops->stat(store, rel, &st);
    /* Already there: this revision's list was written before (the same
     * database, so the same list). Never written over. */
    if (there < 0) s = bd_fail(cat, BD_ERR_IO, "cannot write %s: %s", what, store->err);
    /* Made on this PC first, to be held against the list before it. */
    char *made = there == 1 ? bd_temp_file("list") : NULL;
    if (there == 1 && !made) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    /* Where it goes on the drive, under a temp name. On a drive that needs
     * a check (bd_needs_check) a temp file left there stays as it is: the
     * next free temp name is taken. */
    char *staged = NULL;
    int fresh = 0, direct = 0;
#define STAGE_ON_DRIVE()                                                         \
    do {                                                                         \
        staged = store->ops->staging_path(store, tmp);                           \
        fresh = staged && bd_needs_check(staged) == 1;                           \
        for (int n = 1; fresh && staged && n < 100; n++) {                       \
            bd_stat_t sst;                                                       \
            if (bd_stat_ex(staged, &sst) == 1) break;                            \
            free(staged);                                                        \
            snprintf(tmp, sizeof(tmp), "%s.%d" BD_TMP_MARKER, rel, n);           \
            staged = store->ops->staging_path(store, tmp);                       \
        }                                                                        \
    } while (0)
    if (made) {
        s = write(cat, media_id, label, cn, made);
        if (s != BD_OK) {
            /* The temp folder on this PC may have no room (critique
             * 0.23.0, U207): the list is made on the drive instead, where
             * it goes, so a full temp folder is not taken for a problem of
             * the drive. Only the drive's own failure is said. */
            bd_remove(made);
            STAGE_ON_DRIVE();
            if (staged && (s = write(cat, media_id, label, cn, staged)) == BD_OK) {
                FILE *f = bd_fopen(staged, "r+b");
                if (!f || bd_fsync(f) != 0) s = bd_fail(cat, BD_ERR_IO, "cannot write %s", staged);
                if (f) fclose(f);
            } else if (!staged) {
                s = bd_fail(cat, BD_ERR_IO, "cannot write %s: %s", what, store->err);
            }
            if (s == BD_OK) {
                free(made);
                made = bd_strdup(staged);
                direct = 1;
                if (!made) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
            }
            if (s != BD_OK) {
                char why[sizeof(cat->err)];
                snprintf(why, sizeof(why), "%s", cat->err);
                s = bd_fail(cat, s, "cannot write %s (%s)", what, why);
                if (staged) bd_remove(staged);
                free(staged);
                staged = NULL;
            }
        }
    }
    /* Nothing it says changed since the newest list there: that one still
     * holds, and the lists are read as going with every database copy up to
     * the next list. */
    int same = s == BD_OK && made && as_list_before(cat, store, media_id, prefix, rev, skip, made);
    if (same && direct) {
        free(staged);
        staged = NULL;
    }
    if (s == BD_OK && made && !same && !direct) STAGE_ON_DRIVE();
#undef STAGE_ON_DRIVE
    if (s == BD_OK && made && !same && !staged) s = bd_fail(cat, BD_ERR_IO, "cannot write %s: %s", what, store->err);
    if (staged) {
        if (!direct && copy_flushed(made, staged, fresh) != 0)
            s = bd_fail(cat, BD_ERR_IO, "cannot write %s: cannot write %s", what, staged);
        if (s == BD_OK && store->ops->upload(store, staged, tmp, &st) != 0)
            s = bd_fail(cat, BD_ERR_IO, "cannot write %s: %s", what, store->err);
        /* Not replacing: a list that turned up meanwhile stays. */
        if (s == BD_OK && store->ops->move(store, tmp, rel, 0) < 0)
            s = bd_fail(cat, BD_ERR_IO, "cannot write %s: %s", what, store->err);
        store->ops->remove(store, tmp);
        if (s != BD_OK) bd_remove(staged);
        free(staged);
    }
    if (made) bd_remove(made);
    free(made);
    bd_store_close(store);
    free(label);
    return s;
}

bd_status bd_newest_list_to_media(bd_catalog *cat, int64_t media_id, const char *catalog_name)
{
    /* Its first lines say which revision it is, when it was written and
     * beside which copy of the database: no change of what it says. */
    return put_list(cat, media_id, LIST_PREFIX, "the list of newest copies", write_file, 5, catalog_name);
}

bd_status bd_checksum_list_to_media(bd_catalog *cat, int64_t media_id, const char *catalog_name)
{
    return put_list(cat, media_id, SUMS_PREFIX, "the list of checksums", write_checksums, 0, catalog_name);
}

/* ---- BRODALF itself on the drive ---------------------------------------- */

const char *bd_test_app_dir = NULL;

#ifdef _WIN32
#define EXE_SUFFIX ".exe"
#else
#define EXE_SUFFIX ""
#endif

/* BRODALF's two programs, as they are named where it is installed. */
static const char *const APP_NAMES[] = {"brodalf", "brodalf-cli"};
#define N_APP_NAMES (sizeof(APP_NAMES) / sizeof(APP_NAMES[0]))

/* The folder the running program is in, when it is one of BRODALF's own;
 * NULL for any other program (a test, say), which has nothing to copy. */
static char *app_dir(void)
{
    if (bd_test_app_dir) return bd_strdup(bd_test_app_dir);
    char *exe = bd_program_path();
    if (!exe) return NULL;
    char *name = exe + strlen(exe);
    while (name > exe && name[-1] != '/' && name[-1] != '\\') name--;
    int ours = 0;
    for (size_t i = 0; i < N_APP_NAMES && !ours && name > exe; i++) {
        char want[64];
        snprintf(want, sizeof(want), "%s" EXE_SUFFIX, APP_NAMES[i]);
        size_t k = 0;
        while (want[k] && name[k] && (name[k] | 0x20) == want[k]) k++;
        ours = !want[k] && !name[k];
    }
    if (!ours) { free(exe); return NULL; }
    name[-1] = '\0';
    return exe;
}

/* What the copy of program i is named on the drive: brodalf-<version>.exe. */
static char *app_name_on_drive(size_t i)
{
    return bd_sprintf("%s-%s" EXE_SUFFIX, APP_NAMES[i], BRODALF_VERSION);
}

/* Copy from to the new file to, through a temp name: never over a file. */
static int copy_new_file(const char *from, const char *to)
{
    char *tmp = NULL;
    FILE *out = NULL;
    if (bd_needs_check(to) == 1) {
        /* One left there stays as it is, on a drive that needs a check
         * (bd_needs_check): a temp file made new. */
        out = bd_fopen_temp(to, &tmp);
        if (!out) return -1;
    } else {
        tmp = bd_sprintf("%s" BD_TMP_MARKER, to);
        if (!tmp) return -1;
        bd_remove(tmp); /* half-written by an earlier copy that stopped: BRODALF's own */
    }
    FILE *in = bd_fopen_own(from);
    if (in && !out) out = bd_fopen(tmp, "wb");
    int bad = !in || !out;
    char buf[65536];
    size_t n;
    while (!bad && (n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) bad = 1;
    if (in && ferror(in)) bad = 1;
    if (out) {
        if (fflush(out) != 0 || ferror(out) || bd_fsync(out) != 0) bad = 1;
        if (fclose(out) != 0) bad = 1;
    }
    if (in) fclose(in);
    if (!bad && bd_rename_noreplace(tmp, to) != 0) bad = 1;
    if (bad) bd_remove(tmp);
    free(tmp);
    return bad ? -1 : 0;
}

/* What READ ME.txt in a drive's BRODALF folder says: for someone who has
 * only the drive, perhaps without BRODALF. In paragraphs, each put in the
 * window app's language when it writes it (bd_words, full pass 0.23.0,
 * U45); a line break is written as the system's, and a backslash in a path
 * as its separator. */
static const char *const READ_ME[] = {
    "This drive holds backups made by BRODALF.\n",
    "Leave this folder where it is, under the name BRODALF, and the folders in it too: BRODALF looks for\n"
    "your files here. If it was moved or renamed, move it back or give it its name again.\n",
    "To get files back with BRODALF: start the brodalf program in this folder (or a newer one),\n"
    "open your database and use the Restore tab. If the database itself is lost, choose\n"
    "File > Recover the database from a backup drive... and pick this drive\n"
    "(on the command line: brodalf-cli recover <this drive> <new database file>).\n"
    "BRODALF in German names them the Wiederherstellung tab and Datei > Datenbank von einem\n"
    "Sicherungslaufwerk zur\xC3\xBC" "ckholen...; in Spanish, the Restaurar tab and Archivo > Recuperar la\n"
    "base de datos de una unidad de copia de seguridad...\n",
    "Without BRODALF: your files are in <database id>\\<backup root> in this folder, with their\n"
    "own names and folders, unless the backup was encrypted (files ending in .bdenc) or hides names.\n"
    "Each folder holds the first copy made of each file; newer versions are in .versions folders.\n"
    "Beside the database copies in <database id>, the newest-copies-r<number>-<letters>.txt with the highest\n"
    "number lists each file whose newest copy is somewhere else on this drive, and where.\n",
};

static int read_me_put(FILE *out, const char *s)
{
    for (; *s; s++) {
#ifdef _WIN32
        if (*s == '\n' && fputc('\r', out) == EOF) return -1;
#else
        if (*s == '\\') {
            if (fputc('/', out) == EOF) return -1;
            continue;
        }
#endif
        if (fputc(*s, out) == EOF) return -1;
    }
    return 0;
}

/* READ ME.txt in top, when there is none: never written over. */
static int read_me_to(const char *top)
{
    char *to = bd_path_join(top, "READ ME.txt");
    bd_stat_t st;
    int bad = 0;
    if (to && bd_stat(to, &st) != 0) {
        char *tmp = bd_sprintf("%s" BD_TMP_MARKER, to);
        FILE *out = tmp ? bd_fopen(tmp, "wb") : NULL;
        bad = !out;
        if (out) {
            for (size_t i = 0; i < sizeof(READ_ME) / sizeof(READ_ME[0]) && !bad; i++)
                if ((i && read_me_put(out, "\n") != 0) || read_me_put(out, bd_words(READ_ME[i], NULL, 0)) != 0) bad = 1;
            if (fflush(out) != 0 || ferror(out) || bd_fsync(out) != 0) bad = 1;
            if (fclose(out) != 0) bad = 1;
        }
        if (!bad && bd_rename_noreplace(tmp, to) != 0) bad = 1;
        if (bad && tmp) bd_remove(tmp);
        free(tmp);
    }
    free(to);
    return bad ? -1 : 0;
}

/* About as big as the next copy of the database is, packed: as the newest one
 * on any drive, or, before there is one, by the database's size. */
int64_t bd_db_copy_size(bd_catalog *cat)
{
    int64_t size = 0;
    sqlite3_stmt *q;
    if (!cat || !cat->pf) return 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MAX(own_db_newest),0) FROM media_catalog", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) size = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    int64_t guess = (int64_t)bd_pf_header(cat->pf)->n_pages * 600;
    return size > guess / 2 ? size : guess;
}

int64_t bd_next_db_copy_room(bd_catalog *cat, int64_t newest_there)
{
    int64_t next = newest_there > 0 ? newest_there : 0, size = bd_db_copy_size(cat);
    if (size > next) next = size;
    return next ? next + next / 8 + 8192 : 0;
}

bd_status bd_app_to_media(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id);
    char *top = root ? bd_path_join(root, BD_MEDIA_DIR) : NULL;
    bd_status s = top ? BD_OK : bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not plugged in");
    int read_me_bad = top && read_me_to(top) != 0;
    char *dir = app_dir();
    /* An extra place's limit: the program only while it fits under it. */
    int64_t room = -1;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT secondary<>0 AND COALESCE(limit_bytes,0)>0 FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        int limited = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
        bd_place_status ps;
        if (limited && bd_place_status_get(cat, media_id, &ps) == BD_OK) {
            /* After the starred files that wait to go there: the limit is
             * for them; with none starred yet, it waits too (critique
             * 0.26.0, 92). */
            room = ps.limit_bytes - ps.used_bytes - ps.next_db_bytes - ps.waiting_bytes - ps.over_limit_bytes - ps.no_room_bytes;
            if (room < 0 || !ps.starred_files) room = 0;
        }
    }
    int skipped = 0;
    if (dir && cat->app_no_room) bd_applog("BRODALF's own program was not copied to the drive: nothing fits on it past the space kept free there");
    for (size_t i = 0; dir && s == BD_OK && !cat->app_no_room && i < N_APP_NAMES; i++) {
        char *exe = bd_sprintf("%s" EXE_SUFFIX, APP_NAMES[i]);
        char *from = exe ? bd_path_join(dir, exe) : NULL;
        char *name = app_name_on_drive(i);
        char *to = name ? bd_path_join(top, name) : NULL;
        bd_stat_t st, there;
        /* Copied only when that version is not there yet: never written over. */
        if (from && to && bd_stat(from, &st) == 0 && st.is_file && bd_stat(to, &there) != 0) {
            if (room >= 0 && st.size > room) skipped = 1;
            else if (copy_new_file(from, to) != 0) s = bd_fail(cat, BD_ERR_IO, "cannot copy %s to %s", from, to);
            else if (room >= 0) room -= st.size;
        }
        free(exe);
        free(from);
        free(name);
        free(to);
    }
    if (s == BD_OK && read_me_bad) s = bd_fail(cat, BD_ERR_IO, "cannot write READ ME.txt in %s", top);
    if (skipped) bd_applog("BRODALF itself was not copied to %s: its size limit is kept for your starred files", top);
    free(top);
    free(root);
    free(dir);
    return s;
}

/* ---- Room kept free on a drive ------------------------------------------- */

typedef struct { char **names; size_t n, cap; } dir_names;

static int db_dirs_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    dir_names *d = ctx;
    if (!st->is_dir) return 0;
    if (rel[0] != '.' && !strchr(rel, '/') && d->n < 256) {
        if (d->n == d->cap) {
            size_t cap = d->cap ? d->cap * 2 : 8;
            char **g = realloc(d->names, cap * sizeof(*g));
            if (!g) return BD_WALK_SKIP;
            d->names = g;
            d->cap = cap;
        }
        if ((d->names[d->n] = bd_strdup(rel)) != NULL) d->n++;
    }
    return BD_WALK_SKIP;
}

static int newest_size_cb(void *ctx, const bd_catalog_copy_info *info)
{
    bd_stat_t st;
    if (bd_stat(info->path, &st) == 0 && st.is_file) *(int64_t *)ctx = st.size;
    return 1; /* the newest is enough */
}

static void walk_quiet(void *ctx, const char *path, const char *message)
{
    (void)ctx;
    (void)path;
    (void)message;
}

int64_t bd_app_bytes_to_come(const char *top)
{
    int64_t bytes = 0;
    char *dir = app_dir();
    for (size_t i = 0; dir && i < N_APP_NAMES; i++) {
        char *exe = bd_sprintf("%s" EXE_SUFFIX, APP_NAMES[i]);
        char *from = exe ? bd_path_join(dir, exe) : NULL;
        char *name = app_name_on_drive(i);
        char *to = name && top ? bd_path_join(top, name) : NULL;
        bd_stat_t st, there;
        if (from && bd_stat(from, &st) == 0 && st.is_file && !(to && bd_stat(to, &there) == 0)) bytes += st.size;
        free(exe);
        free(from);
        free(name);
        free(to);
    }
    free(dir);
    return bytes;
}

/* A sum over every file or copy, which each drive's room asks for: added up
 * once while nothing changes. Under the database's lock. */
static int64_t list_bytes(bd_catalog *cat, const char *name, int64_t media_id, const char *sql)
{
    size_t n;
    const int64_t *kept = bd_memo_get(cat, name, media_id, 0, &n);
    if (kept) return *kept;
    int64_t key = bd_memo_key(cat), size = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) size = sqlite3_column_int64(q, 0);
    if (sqlite3_finalize(q) == SQLITE_OK) bd_memo_put(cat, name, media_id, 0, key, &size, sizeof(size));
    return size;
}

int64_t bd_media_keep_free(bd_catalog *cat, int64_t media_id)
{
    int64_t keep = bd_reserve_bytes(cat);
    sqlite3_stmt *q;
    /* An extra place keeps no reserve for many database copies: only room
     * for the next one, beside the lists and the program below (critique
     * 0.23.0, U176; owner's answer 9: starred files go to any folder small
     * enough). */
    if (sqlite3_prepare_v2(cat->db, "SELECT secondary<>0 FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        int place = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
        if (place) {
            bd_media_own own;
            keep = bd_media_own_get(cat, media_id, &own) == BD_OK ? own.db_newest_bytes : 0;
            if (keep <= 0) keep = bd_db_copy_size(cat);
        }
    }
    char *label = NULL;
    /* The two lists the next database copy gets on a plain drive, about as
     * big as they can be: every file in the newest list (two paths and what
     * it is), every plain copy here and every file not copied yet in the
     * checksum list. */
    bd_db_lock(cat);
    if (plain_drive(cat, media_id, &label) == 1)
        keep += list_bytes(cat, "every path", 0, "SELECT SUM(3*octet_length(rel_path)+200) FROM nodes WHERE is_dir=0 AND ?1=0") +
                list_bytes(cat, "plain copies", media_id,
                           "SELECT SUM(octet_length(path_on_media)+68) FROM copies WHERE +media_id=?1 AND state='ok' AND encrypted=0");
    bd_db_unlock(cat);
    free(label);
    char *root = bd_connected_root(cat, media_id);
    char *top = root ? bd_path_join(root, BD_MEDIA_DIR) : NULL;
    /* BRODALF itself, when this version is not on the drive yet. */
    keep += bd_app_bytes_to_come(top);
    /* Other databases backed up to the same drive: each puts a new copy of
     * itself there at its next backup, about as big as its newest one. */
    if (top) {
        dir_names d = {NULL, 0, 0};
        bd_walk(top, db_dirs_cb, walk_quiet, &d);
        for (size_t i = 0; i < d.n; i++) {
            if (strcmp(d.names[i], cat->uuid) != 0) {
                char *sub = bd_path_join(top, d.names[i]);
                int64_t size = 0;
                if (sub) bd_find_catalog_revisions(sub, newest_size_cb, &size);
                keep += size;
                free(sub);
            }
            free(d.names[i]);
        }
        free(d.names);
    }
    free(top);
    free(root);
    return keep;
}
