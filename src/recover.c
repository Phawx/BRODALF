/* Backup roots that moved, and a database started again from a drive.
 *
 * What a backup root is, is its folder structure: the files the catalog
 * records at their paths inside it. Where the folder is (sources.path) is
 * only where it was last, so a root that is not there is looked for by its
 * files (bd_source_find) and pointed at where it is now
 * (bd_source_relocate). Only the path changes: the folder keeps its name on
 * the drives, its files keep their versions and copies, and the next scan
 * matches files by their path inside the folder as usual. Nothing ties a
 * catalog to the computer it is opened on.
 *
 * A database is started again from a drive's copy with bd_catalog_recover
 * (catalog.c). */
#include "internal.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

bd_status bd_source_relocate(bd_catalog *cat, int64_t source_id, const char *new_path)
{
    bd_stat_t st;
    /* A link to a folder: the root goes where it leads, as BRODALF does
     * not follow links (U220). */
    char *real = new_path && bd_stat(new_path, &st) == 0 && st.is_link ? bd_real_path(new_path) : NULL;
    if (real) new_path = real;
    if (!new_path || bd_stat(new_path, &st) != 0 || !st.is_dir) {
        bd_status nf = bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not a folder", new_path ? new_path : "");
        free(real);
        return nf;
    }

    char *path = bd_full_path(new_path);
    free(real);
    if (!path) return BD_ERR_NOMEM;
    size_t len = strlen(path);
    while (len > 1 && (path[len - 1] == '/' || path[len - 1] == '\\') && !(len == 3 && path[1] == ':')) path[--len] = '\0';

    bd_status s = BD_OK;
    sqlite3_stmt *q;
    int found = 0;
    int active = 0;
    char *was = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT active, path FROM sources WHERE id=?", -1, &q, NULL) != SQLITE_OK) {
        free(path);
        return bd_fail_db(cat, "source lookup");
    }
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        found = 1;
        active = sqlite3_column_int(q, 0);
        if (sqlite3_column_text(q, 1)) was = bd_strdup((const char *)sqlite3_column_text(q, 1));
    }
    sqlite3_finalize(q);
    if (!found) s = bd_fail(cat, BD_ERR_NOT_FOUND, "no such backup root");
    /* No other root may be this folder, however it is reached, and a root
     * that is backed up may not end up inside another or holding one. */
    int64_t same = 0;
    if (s == BD_OK) s = bd_root_check(cat, path, source_id, active ? 2 : 0, &same);
    if (s == BD_OK && same) s = bd_fail(cat, BD_ERR_EXISTS, "%s is already a backup root", path);
    if (s == BD_OK) s = bd_root_drive_check(cat, path);
    /* Put on another disk while its own is not plugged in: the one it was
     * on is kept in mind, so that the user is asked which of the two is the
     * real one when it turns up (bd_source_old_place). */
    char *before = NULL;
    if (s == BD_OK && was && bd_path_is_full(was) && bd_root_disk_differs(cat, source_id, path)) {
        char *own = bd_root_own_place(cat, source_id, was);
        if (!own && !(bd_stat(was, &st) == 0 && st.is_dir && !bd_root_disk_differs(cat, source_id, was)))
            before = bd_root_moved_text(cat, source_id, was);
        free(own);
    }

    /* All of it or nothing: with the new folder and not what is noted below,
     * a scan would take files for changed and deleted. */
    int txn = s == BD_OK ? bd_txn_begin(cat) : 0;
    if (s == BD_OK) {
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, "UPDATE sources SET path=? WHERE id=?", -1, &u, NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "change the folder");
        } else {
            sqlite3_bind_text(u, 1, path, -1, SQLITE_STATIC);
            sqlite3_bind_int64(u, 2, source_id);
            if (sqlite3_step(u) != SQLITE_DONE) s = bd_fail_db(cat, "change the folder");
            sqlite3_finalize(u);
        }
    }
    /* The change times stay: a folder that was moved, or whose disk has
     * another letter, keeps them, and nothing is read again. In a copy of it
     * the files have others, so the next scan reads each once, which is the
     * only way to know that it is as it was backed up. What the scan finds
     * about how they are copied it finds anew. */
    if (s == BD_OK) {
        sqlite3_stmt *d;
        if (sqlite3_prepare_v2(cat->db, "UPDATE nodes SET efs=0, data_size=NULL, data_bytes=NULL WHERE source_id=? AND is_dir=0",
                               -1, &d, NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "change the folder");
        } else {
            sqlite3_bind_int64(d, 1, source_id);
            if (sqlite3_step(d) != SQLITE_DONE) s = bd_fail_db(cat, "change the folder");
            sqlite3_finalize(d);
        }
    }
    if (s == BD_OK && bd_root_moved_forget(cat, source_id) != 0) s = bd_fail_db(cat, "change the folder");
    if (s == BD_OK) bd_root_note_moved(cat, source_id, before);
    free(before);
    /* Whichever disk is there is the root's from now on: the next scan reads
     * what it says of itself. */
    if (s == BD_OK) bd_root_disk_accept(cat, source_id);
    /* Where the folder was, which the catalog's paths are those of, for
     * the next scan: if the root is now the folder above or one inside it,
     * its stars, encrypted folders and skip lines go with its files (U197).
     * Kept from the first of several moves before a scan. */
    if (s == BD_OK && bd_behind_from_now(cat, source_id) != 0) s = bd_fail_db(cat, "change the folder");
    if (s == BD_OK && was && *was) {
        char key[48], cur[4096];
        snprintf(key, sizeof(key), "root_moved.%lld", (long long)source_id);
        if (!bd_setting_get(cat, key, cur, sizeof(cur))) {
            if (bd_setting_set(cat, key, was) != 0) s = bd_fail_db(cat, "change the folder");
        } else if (strcmp(cur, path) == 0 && bd_behind_moved_back(cat, source_id) != 0) {
            s = bd_fail_db(cat, "change the folder");
        }
    }
    if (bd_txn_end(cat, txn, s == BD_OK) != 0 && s == BD_OK) s = bd_fail_db(cat, "change the folder");
    free(was);
    free(path);
    return s;
}

bd_status bd_root_follow(bd_catalog *cat, int64_t source_id, const char *path)
{
    int64_t same = 0;
    sqlite3_stmt *q;
    bd_status s = bd_root_check(cat, path, source_id, 2, &same);
    if (s == BD_OK && same) s = bd_fail(cat, BD_ERR_EXISTS, "%s is already a backup root", path);
    if (s == BD_OK) s = bd_root_drive_check(cat, path);
    if (s != BD_OK) return s;
    if (sqlite3_prepare_v2(cat->db, "UPDATE sources SET path=?1 WHERE id=?2", -1, &q, NULL) != SQLITE_OK) return bd_fail_db(cat, "change the folder");
    sqlite3_bind_text(q, 1, path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, source_id);
    s = sqlite3_step(q) == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "change the folder");
    sqlite3_finalize(q);
    return s;
}

/* ---- Finding a backup root by its files -------------------------------- */

static int is_sep(char c) { return c == '/' || c == '\\'; }

static int same_char(char a, char b, int win)
{
    if (!win) return a == b;
    if (is_sep(a) && is_sep(b)) return 1;
    return tolower((unsigned char)a) == tolower((unsigned char)b);
}

/* 1 if path names folder, or something inside it. */
static int under(const char *path, const char *folder, size_t len, int win)
{
    for (size_t i = 0; i < len; i++)
        if (!path[i] || !same_char(path[i], folder[i], win)) return 0;
    return path[len] == '\0' || is_sep(path[len]);
}

static int same_path(const char *a, const char *b, int win)
{
    size_t la = strlen(a), lb = strlen(b);
    while (la > 1 && is_sep(a[la - 1])) la--;
    while (lb > 1 && is_sep(b[lb - 1])) lb--;
    if (la != lb) return 0;
    for (size_t i = 0; i < la; i++)
        if (!same_char(a[i], b[i], win)) return 0;
    return 1;
}

typedef struct { char **v; size_t n, cap; int failed; } path_list;

/* Takes p; leaves out path itself and what is listed already. */
static void list_add(path_list *l, char *p, const char *path, int win)
{
    if (!p) { l->failed = 1; return; }
    int dup = same_path(p, path, win);
    for (size_t i = 0; !dup && i < l->n; i++) dup = same_path(p, l->v[i], win);
    if (dup) { free(p); return; }
    if (l->n + 2 > l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 8;
        char **g = realloc(l->v, cap * sizeof(*g));
        if (!g) { free(p); l->failed = 1; return; }
        l->v = g;
        l->cap = cap;
    }
    l->v[l->n++] = p;
}

/* The part of path after the folder named by its first len bytes and one
 * more name, starting at a separator ("" when nothing follows); NULL when
 * no name follows. */
static const char *after_name(const char *path, size_t len)
{
    const char *p = path + len;
    if (!is_sep(*p)) return NULL;
    p++;
    if (!*p || is_sep(*p)) return NULL;
    while (*p && !is_sep(*p)) p++;
    return p;
}

char **bd_root_candidates(const char *path, const char *home, unsigned drives, int win)
{
    path_list l = {0};
    if (!path) path = "";
    /* Under another user's home folder: the same folder under this one's. */
    size_t hl = home ? strlen(home) : 0;
    while (hl > 1 && is_sep(home[hl - 1])) hl--;
    size_t pl = hl;
    while (pl > 0 && !is_sep(home[pl - 1])) pl--;
    const char *user = home ? home + pl : "";
    size_t ul = hl - pl;
    if (pl > 1) pl--; /* the separator */
    else pl = 0;
    if (home && pl > 0 && ul > 0) {
        /* On Windows the folder holding the home folders is on any drive. */
        int letters = win && pl >= 2 && home[1] == ':' && path[0] && path[1] == ':';
        size_t from = letters ? 2 : 0;
        if (under(path + from, home + from, pl - from, win)) {
            const char *rest = after_name(path, pl);
            if (rest) list_add(&l, bd_sprintf("%.*s%s", (int)hl, home, rest), path, win);
        }
    }
    /* A disk mounted for another user: mounted for this one. */
    if (!win && ul > 0) {
        static const char *const media[] = {"/media", "/run/media"};
        for (int i = 0; i < 2; i++) {
            size_t ml = strlen(media[i]);
            if (!under(path, media[i], ml, 0)) continue;
            const char *rest = after_name(path, ml);
            if (!rest || !*rest) continue;
            for (int j = 0; j < 2; j++) list_add(&l, bd_sprintf("%s/%.*s%s", media[j], (int)ul, user, rest), path, win);
        }
    }
    /* Another drive letter. */
    if (win && isalpha((unsigned char)path[0]) && path[1] == ':' && (path[2] == '\0' || is_sep(path[2]))) {
        int own = toupper((unsigned char)path[0]) - 'A';
        for (int i = 2; i < 26; i++)
            if ((drives & (1u << i)) && i != own) list_add(&l, bd_sprintf("%c:%s", 'A' + i, path[2] ? path + 2 : "\\"), path, win);
        /* Its drive is gone: a folder of the same name in this user's home
         * folder, where a restore offers to put it (U140). */
        size_t end = strlen(path), start;
        while (end > 2 && is_sep(path[end - 1])) end--;
        for (start = end; start > 2 && !is_sep(path[start - 1]); start--) {}
        if (!(drives & (1u << own)) && home && hl > 0 && end > start)
            list_add(&l, bd_sprintf("%.*s\\%.*s", (int)hl, home, (int)(end - start), path + start), path, win);
    }
    if (!l.v && !l.failed) {
        l.v = malloc(sizeof(*l.v));
        if (!l.v) l.failed = 1;
    }
    if (l.failed) {
        for (size_t i = 0; i < l.n; i++) free(l.v[i]);
        free(l.v);
        return NULL;
    }
    l.v[l.n] = NULL;
    return l.v;
}

/* This user's home folder, malloc'd; NULL if not known. */
static char *home_folder(void)
{
#ifdef _WIN32
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buf, 1024);
    if (n == 0 || n >= 1024) return NULL;
    char out[3072];
    if (WideCharToMultiByte(CP_UTF8, 0, buf, -1, out, sizeof(out), NULL, NULL) <= 0) return NULL;
    return bd_strdup(out);
#else
    const char *v = getenv("HOME");
    return v && *v ? bd_strdup(v) : NULL;
#endif
}

/* How many of the files the catalog knows in a root are in folder, at
 * their path in the root and with their size. checked gets how many were
 * looked at: up to 64 files with contents, picked by checksum so that the
 * same ones are looked at each time; a root with none is checked by the
 * names of its folders and empty files. */
int64_t bd_root_files_there(bd_catalog *cat, int64_t source_id, const char *folder, int64_t *checked)
{
    static const char *const sql[2] = {
        "SELECT n.rel_path, n.is_dir, n.size FROM nodes n JOIN versions v ON v.id=n.current_version_id"
        " WHERE n.source_id=? AND n.is_dir=0 AND n.deleted=0 AND n.size>0 ORDER BY v.hash, n.id LIMIT 64",
        "SELECT rel_path, is_dir, size FROM nodes WHERE source_id=? AND deleted=0 AND rel_path<>'' ORDER BY id LIMIT 64",
    };
    int64_t there = 0;
    *checked = 0;
    for (int k = 0; k < 2 && *checked == 0; k++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql[k], -1, &q, NULL) != SQLITE_OK) return 0;
        sqlite3_bind_int64(q, 1, source_id);
        while (bd_row(cat, q)) {
            const char *rel = (const char *)sqlite3_column_text(q, 0);
            int is_dir = sqlite3_column_int(q, 1);
            int64_t size = sqlite3_column_int64(q, 2);
            (*checked)++;
            char *p = rel ? bd_path_join(folder, rel) : NULL;
            bd_stat_t st;
            if (p && bd_stat(p, &st) == 0 && !st.is_link && st.is_dir == is_dir && (is_dir || size <= 0 || st.size == size))
                there++;
            free(p);
        }
        sqlite3_finalize(q);
    }
    return there;
}

/* The folders that hold a root's files, by the rule bd_source_find gives. */
typedef struct {
    char *path;
    int64_t found, checked;
} place;

typedef struct {
    place *v;
    size_t n, cap;
    int failed;
} place_list;

static void places_free(place_list *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->v[i].path);
    free(l->v);
    memset(l, 0, sizeof(*l));
}

/* Every folder that holds the root's files, the one holding the most
 * first (as listed, among those holding as many). 0, or -1 when out of
 * memory. */
static int find_places(bd_catalog *cat, int64_t source_id, place_list *out)
{
    memset(out, 0, sizeof(*out));
    char *path = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
            path = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    char *home = path ? home_folder() : NULL;
#ifdef _WIN32
    const int win = 1;
    char **cand = path ? bd_root_candidates(path, home, bd_drive_letters(), 1) : NULL;
#else
    const int win = 0;
    char **cand = path ? bd_root_candidates(path, home, 0, 0) : NULL;
#endif
    /* A root kept as it was typed, from the current folder (by 0.13.0 and
     * older): from the database's folder, and from the current one. */
    char *rel[2] = {NULL, NULL};
    if (path && !bd_path_is_full(path)) {
        char *db = cat->path ? bd_full_path(cat->path) : NULL;
        size_t dl = db ? strlen(db) : 0;
        while (dl > 0 && !is_sep(db[dl - 1])) dl--;
        if (db && dl > 0) {
            db[dl] = '\0';
            char *j = bd_path_join(db, path);
            rel[0] = j ? bd_full_path(j) : NULL;
            free(j);
        }
        free(db);
        rel[1] = bd_full_path(path);
        if (rel[0] && rel[1] && same_path(rel[0], rel[1], win)) {
            free(rel[1]);
            rel[1] = NULL;
        }
    }
    size_t nc = 0;
    while (cand && cand[nc]) nc++;
    for (size_t i = 0; i < nc + 2 && !out->failed; i++) {
        const char *c = i < nc ? cand[i] : rel[i - nc];
        if (!c) continue;
        bd_stat_t st;
        if (bd_stat(c, &st) != 0 || !st.is_dir || st.is_link) continue;
        if (bd_root_overlaps(cat, c, source_id)) continue;
        int64_t ck = 0, th = bd_root_files_there(cat, source_id, c, &ck);
        if (ck == 0 || th == 0 || th * 2 < ck) continue;
        if (out->n == out->cap) {
            size_t cap = out->cap ? out->cap * 2 : 8;
            place *v = realloc(out->v, cap * sizeof(*v));
            if (!v) { out->failed = 1; break; }
            out->v = v;
            out->cap = cap;
        }
        char *dup = bd_strdup(c);
        if (!dup) { out->failed = 1; break; }
        /* Kept in order, most found first. */
        size_t at = out->n;
        while (at > 0 && out->v[at - 1].found < th) at--;
        memmove(out->v + at + 1, out->v + at, (out->n - at) * sizeof(*out->v));
        out->v[at].path = dup;
        out->v[at].found = th;
        out->v[at].checked = ck;
        out->n++;
    }
    for (size_t i = 0; i < nc; i++) free(cand[i]);
    free(cand);
    free(rel[0]);
    free(rel[1]);
    free(home);
    free(path);
    if (out->failed) {
        places_free(out);
        return -1;
    }
    return 0;
}

char *bd_source_find(bd_catalog *cat, int64_t source_id, int64_t *found, int64_t *checked, int *places)
{
    place_list l;
    char *best = NULL;
    if (find_places(cat, source_id, &l) == 0 && l.n > 0) {
        best = l.v[0].path;
        l.v[0].path = NULL;
    }
    if (found) *found = best ? l.v[0].found : 0;
    if (checked) *checked = best ? l.v[0].checked : 0;
    if (places) *places = best ? (int)l.n : 0;
    places_free(&l);
    return best;
}

int bd_source_find_all(bd_catalog *cat, int64_t source_id, bd_place_fn fn, void *ctx)
{
    place_list l;
    if (find_places(cat, source_id, &l) != 0) return -1;
    int n = 0;
    for (size_t i = 0; i < l.n; i++) {
        bd_place_info p = {l.v[i].path, l.v[i].found, l.v[i].checked};
        n++;
        if (fn && fn(ctx, &p)) break;
    }
    places_free(&l);
    return n;
}

/* A sure match, for a root pointed at a folder without asking: of the
 * files checked (the same up to 64 as bd_root_files_there), at least 15 of 16 are
 * in folder at their path with their size, and the smallest few of those
 * (up to SURE_READ) hold the contents the catalog has for them. */
#define SURE_READ 4
int bd_source_place_sure(bd_catalog *cat, int64_t source_id, const char *folder, int64_t *found, int64_t *checked)
{
    sqlite3_stmt *q;
    *found = *checked = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.rel_path, n.size, v.hash FROM nodes n JOIN versions v ON v.id=n.current_version_id"
                           " WHERE n.source_id=? AND n.is_dir=0 AND n.deleted=0 AND n.size>0 ORDER BY v.hash, n.id LIMIT 64",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, source_id);
    struct { char *path; int64_t size; char hash[BD_HASH_HEX_LEN + 1]; } read[SURE_READ];
    int nread = 0;
    while (bd_row(cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 0);
        const char *hash = (const char *)sqlite3_column_text(q, 2);
        int64_t size = sqlite3_column_int64(q, 1);
        (*checked)++;
        char *p = rel ? bd_path_join(folder, rel) : NULL;
        bd_stat_t st;
        if (!p || !hash || bd_stat(p, &st) != 0 || st.is_link || !st.is_file || st.size != size) {
            free(p);
            continue;
        }
        (*found)++;
        /* Keep the smallest, to be read. */
        int at = nread;
        if (nread == SURE_READ) {
            at = 0;
            for (int i = 1; i < nread; i++)
                if (read[i].size > read[at].size) at = i;
            if (read[at].size <= size) at = -1;
            else free(read[at].path);
        } else {
            nread++;
        }
        if (at < 0) {
            free(p);
            continue;
        }
        read[at].path = p;
        read[at].size = size;
        snprintf(read[at].hash, sizeof(read[at].hash), "%s", hash);
    }
    sqlite3_finalize(q);
    int sure = *checked > 0 && *found * 16 >= *checked * 15 && nread > 0;
    for (int i = 0; i < nread; i++) {
        char hex[BD_HASH_HEX_LEN + 1];
        int64_t got = 0;
        if (sure && (bd_hash_file(read[i].path, NULL, hex, &got) != 0 || strcmp(hex, read[i].hash) != 0)) sure = 0;
        free(read[i].path);
    }
    return sure;
}

bd_status bd_source_keep_place(bd_catalog *cat, int64_t source_id)
{
    return bd_root_moved_forget(cat, source_id) == 0 ? BD_OK : bd_fail_db(cat, "keep the backup root where it is");
}

/* ---- Finding the catalog's copies on a drive ------------------------------ */

typedef struct {
    char *best;          /* path of the newest copy */
    int64_t revision;    /* its revision; -1 none yet */
    int64_t mtime_ns;
    const char *folder;
} newest_copy;

/* catalog-r<number>-<line>.brodalf, line the first eight letters of the
 * line's id (lineage.c), or without the line: the number; -1 for any other
 * name. line may be NULL. */
int64_t bd_copy_name(const char *name, char *line, size_t cap)
{
    static const char pre[] = "catalog-r", post[] = ".brodalf";
    size_t n = strlen(name), a = sizeof(pre) - 1, b = sizeof(post) - 1, k;
    if (line && cap) line[0] = '\0';
    if (n <= a + b) return -1;
    for (k = 0; k < a; k++) if ((name[k] | 0x20) != pre[k]) return -1;
    for (k = 0; k < b; k++) if ((name[n - b + k] | 0x20) != post[k]) return -1;
    int64_t r = 0;
    size_t end = n - b, dash = end;
    for (k = a; k < end; k++) {
        if (name[k] == '-' && k > a && dash == end) { dash = k; continue; }
        if (dash < end) {
            int c = name[k] | 0x20;
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) || k - dash > 16) return -1;
            continue;
        }
        if (name[k] < '0' || name[k] > '9' || r > INT64_MAX / 10 - 10) return -1;
        r = r * 10 + (name[k] - '0');
    }
    if (dash == end - 1) return -1; /* nothing after the dash */
    if (line && dash < end) snprintf(line, cap, "%.*s", (int)(end - dash - 1), name + dash + 1);
    return r;
}

static int64_t copy_revision(const char *name) { return bd_copy_name(name, NULL, 0); }

/* Only the files right in the folder: the backup roots beside them are not
 * walked into. */
static int newest_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    newest_copy *c = ctx;
    if (st->is_dir) return BD_WALK_SKIP;
    if (!st->is_file || strchr(rel, '/')) return 0;
    int64_t r = copy_revision(rel);
    /* Two copies of one revision: the one written last. */
    if (r < 0 || r < c->revision || (r == c->revision && st->mtime_ns < c->mtime_ns)) return 0;
    char *p = bd_path_join(c->folder, rel);
    if (!p) return 0;
    free(c->best);
    c->best = p;
    c->revision = r;
    c->mtime_ns = st->mtime_ns;
    return 0;
}

static void quiet_err(void *ctx, const char *path, const char *message)
{
    (void)ctx;
    (void)path;
    (void)message;
}

/* 1 if fn was called (a copy is in folder), -1 if fn asked to stop. The one
 * no other there is newer than (of several lines, the one saved last); when
 * none can be read, the one with the highest number. */
static int report_folder(const char *folder, const char *id, bd_catalog_copy_fn fn, void *ctx)
{
    newest_copy c = {NULL, -1, 0, folder};
    bd_walk(folder, newest_cb, quiet_err, &c);
    if (!c.best) return 0;
    bd_copy_head *heads = calloc(BD_COPY_HEADS, sizeof(*heads));
    int n = heads ? bd_copy_heads(folder, NULL, NULL, heads, BD_COPY_HEADS) : 0;
    bd_catalog_copy_info info = {id, c.best, c.revision, c.mtime_ns / 1000000};
    if (n) {
        info.path = heads[0].path;
        info.revision = bd_copy_name(info.path + strlen(folder) + 1, NULL, 0);
        info.saved_ms = heads[0].file_ms;
    }
    int stop = fn ? fn(ctx, &info) : 0;
    if (heads) bd_copy_heads_free(heads, n);
    free(heads);
    free(c.best);
    return stop ? -1 : 1;
}

typedef struct {
    char **names;
    size_t n, cap;
} folder_list;

static int folders_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    folder_list *l = ctx;
    if (!st->is_dir) return 0;
    if (rel[0] != '.' && !strchr(rel, '/') && l->n < 4096) {
        if (l->n == l->cap) {
            size_t cap = l->cap ? l->cap * 2 : 16;
            char **g = realloc(l->names, cap * sizeof(*g));
            if (!g) return BD_WALK_SKIP;
            l->names = g;
            l->cap = cap;
        }
        if ((l->names[l->n] = bd_strdup(rel)) != NULL) l->n++;
    }
    return BD_WALK_SKIP;
}

static int looks_like_id(const char *s)
{
    for (size_t k = 0; k < 36; k++) {
        char c = s[k];
        int dash = k == 8 || k == 13 || k == 18 || k == 23;
        if (dash ? c != '-' : !isxdigit((unsigned char)c)) return 0;
    }
    return 1;
}

/* The database id written in a folder of copies: in the drive's ID file
 * (BRODALF.media), or in its list of where the newest copies are
 * ("... database <id>, revision ..."). 1 if found, into out (37). */
static int id_inside(const char *folder, char *out)
{
    char *p = bd_path_join(folder, "BRODALF.media");
    bd_media_file mf;
    int ok = p && bd_media_file_read(p, &mf) == 0 && looks_like_id(mf.catalog_uuid);
    free(p);
    if (ok) {
        memcpy(out, mf.catalog_uuid, 36);
        out[36] = '\0';
        return 1;
    }
    newest_copy c = {NULL, -1, 0, folder};
    bd_walk(folder, newest_cb, quiet_err, &c);
    if (!c.best) return 0;
    bd_dbheader h;
    int found = bd_dbh_read(c.best, &h) == BD_DBH_OK;
    if (found) bd_id_text(h.catalog_id, out);
    free(c.best);
    return found;
}

/* The database id a folder of copies is for: its name, or the id it
 * starts with when it was copied or renamed by hand ("<id> - Copy",
 * "<id>.old"), so one database is not taken for two (U226); renamed to
 * something else ("old-backup"), the id written inside it (fix check
 * 0.24.0, U226). out holds 37. */
static const char *folder_id(const char *folder, const char *name, char *out)
{
    size_t n = strlen(name);
    if (n >= 36 && looks_like_id(name)) {
        if (n == 36) return name;
        memcpy(out, name, 36);
        out[36] = '\0';
        return out;
    }
    return folder && id_inside(folder, out) ? out : name;
}

bd_status bd_catalog_copy_folder_info(const char *copy_path, char *catalog_id, char *label, size_t label_cap)
{
    if (catalog_id) catalog_id[0] = '\0';
    if (label && label_cap) label[0] = '\0';
    if (!copy_path) return BD_ERR_NOT_FOUND;
    char *dir = bd_strdup(copy_path);
    if (!dir) return BD_ERR_NOMEM;
    size_t len = strlen(dir);
    while (len > 0 && dir[len - 1] != '/' && dir[len - 1] != '\\') len--;
    if (len > 1) len--;
    dir[len] = '\0';
    char *p = bd_path_join(dir, "BRODALF.media");
    bd_media_file mf;
    int ok = p && bd_media_file_read(p, &mf) == 0;
    free(p);
    free(dir);
    if (!ok) return BD_ERR_NOT_FOUND;
    if (catalog_id) snprintf(catalog_id, 37, "%s", mf.catalog_uuid);
    if (label && label_cap) snprintf(label, label_cap, "%s", mf.label);
    return BD_OK;
}

/* fn for each subfolder of dir that holds a copy. Found count, or -1 if fn stopped. */
static int report_subfolders(const char *dir, bd_catalog_copy_fn fn, void *ctx)
{
    folder_list l = {NULL, 0, 0};
    bd_walk(dir, folders_cb, quiet_err, &l);
    int found = 0;
    for (size_t i = 0; i < l.n; i++) {
        char *sub = found >= 0 ? bd_path_join(dir, l.names[i]) : NULL;
        char idbuf[37];
        int r = sub ? report_folder(sub, folder_id(sub, l.names[i], idbuf), fn, ctx) : 0;
        if (r < 0) found = -1;
        else if (found >= 0) found += r;
        free(sub);
        free(l.names[i]);
    }
    free(l.names);
    return found;
}

typedef struct {
    struct rev { char *path; int64_t revision, mtime_ns; } *items;
    size_t n, cap;
    const char *folder;
} rev_list;

static int revs_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    rev_list *l = ctx;
    if (st->is_dir) return BD_WALK_SKIP;
    if (!st->is_file || strchr(rel, '/') || l->n >= 100000) return 0;
    int64_t r = copy_revision(rel);
    if (r < 0) return 0;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 32;
        struct rev *g = realloc(l->items, cap * sizeof(*g));
        if (!g) return BD_WALK_SKIP;
        l->items = g;
        l->cap = cap;
    }
    char *p = bd_path_join(l->folder, rel);
    if (!p) return 0;
    l->items[l->n].path = p;
    l->items[l->n].revision = r;
    l->items[l->n].mtime_ns = st->mtime_ns;
    l->n++;
    return 0;
}

static int rev_newer_first(const void *a, const void *b)
{
    const struct rev *x = a, *y = b;
    if (x->revision != y->revision) return x->revision > y->revision ? -1 : 1;
    return x->mtime_ns > y->mtime_ns ? -1 : x->mtime_ns < y->mtime_ns ? 1 : 0;
}

bd_status bd_find_catalog_revisions(const char *folder, bd_catalog_copy_fn fn, void *ctx)
{
    rev_list l = {NULL, 0, 0, folder};
    bd_walk(folder, revs_cb, quiet_err, &l);
    if (l.n) qsort(l.items, l.n, sizeof(l.items[0]), rev_newer_first);
    char *name = bd_strdup(folder);
    const char *last = name ? name : "";
    if (name) {
        size_t len = strlen(name);
        while (len > 0 && (name[len - 1] == '/' || name[len - 1] == '\\')) name[--len] = '\0';
        for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') last = p + 1;
    }
    int stop = 0;
    for (size_t i = 0; i < l.n; i++) {
        bd_catalog_copy_info info = {last, l.items[i].path, l.items[i].revision, l.items[i].mtime_ns / 1000000};
        if (!stop && fn && fn(ctx, &info)) stop = 1;
        free(l.items[i].path);
    }
    size_t n = l.n;
    free(l.items);
    free(name);
    return n ? BD_OK : BD_ERR_NOT_FOUND;
}

bd_status bd_catalog_copy_file_info(const char *path, int64_t *revision, int64_t *saved_ms)
{
    *revision = -1;
    *saved_ms = 0;
    bd_stat_t st;
    if (!path || bd_stat(path, &st) != 0 || !st.is_file) return BD_ERR_NOT_FOUND;
    const char *name = path + strlen(path);
    while (name > path && name[-1] != '/' && name[-1] != '\\') name--;
    *revision = copy_revision(name);
    *saved_ms = st.mtime_ns / 1000000;
    return BD_OK;
}

int bd_path_is_drive_copy(const char *path)
{
    if (!path) return 0;
    const char *name = path + strlen(path);
    while (name > path && name[-1] != '/' && name[-1] != '\\') name--;
    if (copy_revision(name) >= 0) return 1;
    /* .../BRODALF/<36-character catalog id>/... */
    for (const char *p = path; *p; p++) {
        if (p != path && p[-1] != '/' && p[-1] != '\\') continue;
        static const char dir[] = "brodalf";
        size_t k = 0;
        while (k < 7 && p[k] && (p[k] | 0x20) == dir[k]) k++;
        if (k < 7 || (p[7] != '/' && p[7] != '\\')) continue;
        const char *id = p + 8;
        size_t n = 0;
        while (id[n] && id[n] != '/' && id[n] != '\\') n++;
        if (n == 36 && id[8] == '-' && id[13] == '-' && id[18] == '-' && id[23] == '-' && id[n]) return 1;
    }
    return 0;
}

int bd_path_leads_to_drive_copy(const char *path)
{
    if (bd_path_is_drive_copy(path)) return 1;
    char *full = path ? bd_full_path(path) : NULL;
    if (!full) return 0;
    int hit = bd_path_is_drive_copy(full);
    /* The nearest folder on the way that is there, by its real name. */
    char *cut = bd_strdup(full);
    size_t n = cut ? strlen(cut) : 0;
    while (!hit && n > 0) {
        char *real = bd_real_path(cut);
        if (real) {
            char *to = bd_sprintf("%s%s%s", real, full[n] && !is_sep(full[n]) ? "/" : "", full + n);
            hit = to && bd_path_is_drive_copy(to);
            free(to);
            free(real);
            break;
        }
        while (n > 0 && !is_sep(cut[n - 1])) n--;
        while (n > 0 && is_sep(cut[n - 1])) n--;
        cut[n] = '\0';
    }
    free(cut);
    free(full);
    return hit;
}

bd_status bd_find_catalog_copies(const char *dir, bd_catalog_copy_fn fn, void *ctx)
{
    bd_stat_t st;
    if (!dir || bd_stat(dir, &st) != 0 || !st.is_dir) return BD_ERR_NOT_FOUND;
    /* The catalog's own folder: named for it. */
    char *name = bd_strdup(dir);
    if (!name) return BD_ERR_NOMEM;
    size_t len = strlen(name);
    while (len > 0 && (name[len - 1] == '/' || name[len - 1] == '\\')) name[--len] = '\0';
    const char *last = name;
    for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') last = p + 1;
    char idbuf[37];
    int r = report_folder(dir, folder_id(dir, *last ? last : name, idbuf), fn, ctx);
    free(name);
    if (r) return BD_OK;
    char *sub = bd_path_join(dir, "BRODALF");
    if (!sub) return BD_ERR_NOMEM;
    r = report_subfolders(sub, fn, ctx);
    free(sub);
    if (!r) r = report_subfolders(dir, fn, ctx);
    return r ? BD_OK : BD_ERR_NOT_FOUND;
}

typedef struct { bd_catalog_copy_fn fn; void *ctx; int found; } moved_copies;

static int moved_copies_cb(void *ctx, const char *folder)
{
    moved_copies *m = ctx;
    const char *name = folder;
    char idbuf[37];
    for (const char *p = folder; *p; p++) if (*p == '/' || *p == '\\') name = p + 1;
    int r = report_folder(folder, folder_id(folder, name, idbuf), m->fn, m->ctx);
    m->found |= r != 0;
    return r < 0;
}

bd_status bd_find_moved_catalog_copies(const char *dir, bd_catalog_copy_fn fn, void *ctx)
{
    moved_copies m = {fn, ctx, 0};
    bd_stat_t st;
    if (!dir || bd_stat(dir, &st) != 0 || !st.is_dir) return BD_ERR_NOT_FOUND;
    bd_find_moved_folders(dir, moved_copies_cb, &m);
    return m.found ? BD_OK : BD_ERR_NOT_FOUND;
}

/* ---- What a recovered database lacks ------------------------------------- */

/* The setting recover_lacks holds "<saved ms>\t<copy>": the database was
 * recovered from a copy saved then, or knows of that drive only what a copy
 * saved then does (bd_take_in_drive), as the later one at that path did not
 * open. Files backed up after it are on the drive and not in this
 * database (critique 0.26.0, 20). It goes once this database knows the
 * contents of every file in the list of checksums written with that copy
 * (bd_recover_lacks_known): from a scan of the files, where they are on this
 * PC, or taken in. That the backup roots are here says nothing: they may have
 * been restored from this same database. A drive with sealed copies, or none
 * that can be read now, cannot tell, and then the person does
 * (bd_behind_keep). One line for each folder of copies, the last one first:
 * that one is told of, and when it goes, the next. */
#define LACKS_CAP 16384

/* The setting, malloc'd; NULL when there is none. */
static char *lacks_read(bd_catalog *cat)
{
    char *v = cat && cat->db ? malloc(LACKS_CAP) : NULL;
    if (v && bd_setting_get(cat, "recover_lacks", v, LACKS_CAP) && v[0]) return v;
    free(v);
    return NULL;
}

static int lacks_write(bd_catalog *cat, const char *v)
{
    return v[0] ? bd_setting_set(cat, "recover_lacks", v) : bd_setting_del(cat, "recover_lacks");
}

/* The length of the folder part of path, its last separator too. */
static size_t folder_len(const char *path, size_t n)
{
    while (n > 0 && !is_sep(path[n - 1])) n--;
    return n;
}

void bd_recover_lacks_set(bd_catalog *cat, int64_t saved_ms, const char *lost_copy)
{
    if (!lost_copy) return;
    char *was = lacks_read(cat), *v = malloc(LACKS_CAP);
    size_t dir = folder_len(lost_copy, strlen(lost_copy));
    int n = v ? snprintf(v, LACKS_CAP, "%lld\t%s", (long long)saved_ms, lost_copy) : 0;
    /* Those of other folders stay. */
    for (const char *line = was; n > 0 && n < LACKS_CAP && line;) {
        const char *end = strchr(line, '\n'), *tab = strchr(line, '\t');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (tab && tab < line + len) {
            size_t d = folder_len(tab + 1, len - (size_t)(tab + 1 - line));
            char *a = bd_sprintf("%.*s", (int)d, tab + 1), *b = bd_sprintf("%.*s", (int)dir, lost_copy);
            int same = a && b && (strcmp(a, b) == 0 || (d && dir && bd_same_folder(a, b) == 1));
            free(a);
            free(b);
            if (!same && (size_t)n + len + 2 < LACKS_CAP)
                n += snprintf(v + n, LACKS_CAP - (size_t)n, "\n%.*s", (int)len, line);
        }
        line = end ? end + 1 : NULL;
    }
    if (n > 0 && n < LACKS_CAP) lacks_write(cat, v);
    free(was);
    free(v);
}

bd_status bd_recover_lacks_done(bd_catalog *cat)
{
    char *v = lacks_read(cat);
    if (!v) return BD_OK;
    const char *next = strchr(v, '\n');
    int rc = lacks_write(cat, next ? next + 1 : "");
    free(v);
    return rc == 0 ? BD_OK : bd_fail_db(cat, "note that the newer files are dealt with");
}

/* This database knows all contents listed with the copy (len bytes). */
static int lacks_nothing(bd_catalog *cat, const char *copy, size_t len)
{
    size_t dir = folder_len(copy, len);
    static const char was[] = "catalog-r", ends[] = ".brodalf";
    size_t n = len - dir, a = sizeof(was) - 1, b = sizeof(ends) - 1;
    if (n <= a + b || strncmp(copy + dir, was, a) != 0 || strncmp(copy + dir + n - b, ends, b) != 0) return 0;
    char *list = bd_sprintf("%.*schecksums-r%.*s.txt", (int)dir, copy, (int)(n - a - b), copy + dir + a);
    sqlite3_stmt *q = NULL;
    /* What is sealed is not in the list. */
    int sealed = 1;
    if (sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM copies WHERE encrypted<>0) OR EXISTS(SELECT 1 FROM media WHERE encrypted<>0) OR EXISTS(SELECT 1 FROM encrypt_paths)", -1, &q, NULL) == SQLITE_OK &&
        sqlite3_step(q) == SQLITE_ROW)
        sealed = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    q = NULL;
    FILE *f = list && !sealed ? bd_fopen(list, "rb") : NULL;
    free(list);
    int64_t own = bd_own_begin(cat); /* notes of its own, for no view */
    int ok = f && bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS lacks_sums(hash TEXT PRIMARY KEY) WITHOUT ROWID; DELETE FROM temp.lacks_sums") == 0 &&
             sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.lacks_sums(hash) VALUES(?)", -1, &q, NULL) == SQLITE_OK;
    char line[BD_HASH_HEX_LEN + 8];
    int64_t rows = 0;
    /* "<checksum>  <where it is>", a line each; the checksum is all that is
     * asked of it. */
    while (ok && fgets(line, sizeof(line), f)) {
        size_t len = strlen(line), hex = strspn(line, "0123456789abcdef");
        for (int c = 0; len && line[len - 1] != '\n' && (c = fgetc(f)) != EOF && c != '\n';) {}
        if (hex != BD_HASH_HEX_LEN) continue;
        sqlite3_reset(q);
        sqlite3_bind_text(q, 1, line, BD_HASH_HEX_LEN, SQLITE_TRANSIENT);
        ok = sqlite3_step(q) == SQLITE_DONE;
        rows++;
    }
    if (f) {
        ok = ok && !ferror(f);
        fclose(f);
    }
    sqlite3_finalize(q);
    int known = 0;
    if (ok && rows && sqlite3_prepare_v2(cat->db, "SELECT NOT EXISTS(SELECT hash FROM temp.lacks_sums EXCEPT SELECT hash FROM versions)", -1, &q, NULL) == SQLITE_OK) {
        known = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    if (ok) bd_exec(cat, "DELETE FROM temp.lacks_sums");
    bd_own_end(cat, own);
    return known;
}

void bd_recover_lacks_known(bd_catalog *cat)
{
    char *v = lacks_read(cat), *kept = v ? malloc(LACKS_CAP) : NULL;
    size_t n = 0;
    int drop = 0;
    for (const char *line = kept ? v : NULL; line;) {
        const char *end = strchr(line, '\n'), *tab = strchr(line, '\t');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (tab && tab < line + len && lacks_nothing(cat, tab + 1, len - (size_t)(tab + 1 - line))) drop = 1;
        else n += (size_t)snprintf(kept + n, LACKS_CAP - n, "%s%.*s", n ? "\n" : "", (int)len, line);
        line = end ? end + 1 : NULL;
    }
    if (drop) lacks_write(cat, n ? kept : "");
    free(kept);
    free(v);
}

/* The newest list written with that copy or before it, in the line of its
 * letters when there is one: the lists of later backups are of a database
 * that does not know what the copy knew. */
typedef struct { int64_t rev, upto; char tag[32], name[128]; int own; } list_newest;

static int list_newest_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    list_newest *l = ctx;
    if (st->is_dir) return BD_WALK_SKIP;
    if (!st->is_file || strlen(rel) >= sizeof(l->name) || !bd_newest_list_name(rel)) return 0;
    const char *d = rel + strcspn(rel, "0123456789");
    int64_t r = strtoll(d, NULL, 10);
    d += strspn(d, "0123456789");
    int own = l->tag[0] && strncmp(d, l->tag, strlen(l->tag)) == 0;
    if ((l->upto >= 0 && r > l->upto) || own < l->own || (own == l->own && r <= l->rev)) return 0;
    l->rev = r;
    l->own = own;
    snprintf(l->name, sizeof(l->name), "%s", rel);
    return 0;
}

int bd_recover_lacks(bd_catalog *cat, int64_t *saved_ms, char *folder, size_t cap, char *list, size_t list_cap)
{
    if (saved_ms) *saved_ms = 0;
    if (cap) folder[0] = '\0';
    if (list_cap) list[0] = '\0';
    char *v = lacks_read(cat), *copy = v ? strchr(v, '\t') : NULL;
    if (!copy) {
        free(v);
        return 0;
    }
    *copy++ = '\0';
    copy[strcspn(copy, "\n")] = '\0';
    list_newest l = {-1, -1, "", "", 0};
    if (saved_ms) *saved_ms = atoll(v);
    size_t n = strlen(copy);
    while (n > 0 && !is_sep(copy[n - 1])) n--;
    if (strncmp(copy + n, "catalog-r", 9) == 0) {
        const char *d = copy + n + 9;
        size_t digits = strspn(d, "0123456789");
        if (digits) l.upto = strtoll(d, NULL, 10);
        snprintf(l.tag, sizeof(l.tag), "%.*s", (int)strcspn(d + digits, "."), d + digits); /* "-1a2b3c4d" */
    }
    if (n > 1) n--;
    copy[n] = '\0';
    snprintf(folder, cap, "%s", copy);
#ifdef _WIN32
    for (char *p = folder; cap && *p; p++) /* said to a person, as Windows writes it */
        if (*p == '/') *p = '\\';
#endif
    /* The plain list beside the copies names where each newest copy is; a
     * drive that is encrypted or hides names has none. */
    bd_stat_t st;
    if (n && bd_stat(copy, &st) == 0 && st.is_dir) bd_walk(copy, list_newest_cb, quiet_err, &l);
    if (list_cap) snprintf(list, list_cap, "%s", l.name);
    free(v);
    return 1;
}

/* ---- Paths a catalog stores ------------------------------------------- */

int bd_stored_path_safe_as(const char *rel, int windows)
{
    if (!rel || !*rel || rel[0] == '/') return 0; /* empty, or absolute */
    const char *part = rel;
    /* A backslash ends a part too, on every system: a database made
     * elsewhere, or damaged, may hold "..\x", which Windows, and any copy
     * restored there, reads as a step out (U165). On Windows it is refused
     * outright, below. */
    for (const char *p = rel;; p++) {
        if (*p == '/' || *p == '\0' || (!windows && *p == '\\')) {
            size_t n = (size_t)(p - part);
            if (n == 0) return 0; /* an empty part: "a//b", or a slash at the end */
            if ((n == 1 && part[0] == '.') || (n == 2 && part[0] == '.' && part[1] == '.')) return 0;
            if (windows) {
                /* Windows reads a part of only dots and spaces as "." or "..". */
                size_t k = 0;
                while (k < n && (part[k] == '.' || part[k] == ' ')) k++;
                if (k == n) return 0;
            }
            if (!*p) return 1;
            part = p + 1;
        } else if (windows && (*p == ':' || *p == '\\')) {
            return 0; /* a drive ("C:"), a stream ("a:b"), or a second kind of separator */
        }
    }
}

int bd_stored_path_safe(const char *rel)
{
#ifdef _WIN32
    return bd_stored_path_safe_as(rel, 1);
#else
    return bd_stored_path_safe_as(rel, 0);
#endif
}

int bd_stored_name_safe(const char *name)
{
    return name && !strchr(name, '/') && bd_stored_path_safe(name);
}

bd_status bd_check_stored_paths(bd_catalog *cat, bd_log_fn log, void *log_ctx, int64_t *unsafe)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (unsafe) *unsafe = 0;
    sqlite3_stmt *q;
    /* 0: a backup root's name, 1: a file's or folder's path in its root,
     * 2: where a copy is on its drive. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT 0, name, name FROM sources"
                           " UNION ALL SELECT 1, n.rel_path, s.name || '/' || n.rel_path FROM nodes n JOIN sources s ON s.id=n.source_id"
                           " UNION ALL SELECT 2, c.path_on_media, m.label FROM copies c JOIN media m ON m.id=c.media_id",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "look through the stored paths");
    int64_t n = 0;
    while (bd_row(cat, q)) {
        int kind = sqlite3_column_int(q, 0);
        const char *path = (const char *)sqlite3_column_text(q, 1);
        const char *shown = (const char *)sqlite3_column_text(q, 2);
        if (kind == 0 ? bd_stored_name_safe(path) : bd_stored_path_safe(path)) continue;
        if (++n <= 20) {
            if (kind == 0) bd_logf(log, log_ctx, "the backup root name \"%s\" is not a safe folder name: its files will not be restored", path ? path : "");
            else if (kind == 1) bd_logf(log, log_ctx, "the stored path \"%s\" could lead outside a restore folder: it will not be restored", shown ? shown : "");
            else bd_logf(log, log_ctx, "a copy on \"%s\" is recorded at \"%s\", which could lead outside its folder: it will not be read", shown ? shown : "", path ? path : "");
        }
    }
    sqlite3_finalize(q);
    if (n > 20) bd_logf(log, log_ctx, "and %lld more paths like those", (long long)(n - 20));
    if (unsafe) *unsafe = n;
    return bd_rows_ok(cat, reads, BD_OK);
}
