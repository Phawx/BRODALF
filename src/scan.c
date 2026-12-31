#include "disks.h"
#include "internal.h"
#include "hashfast.h"
#include "known.h"
#include "walk.h"

#include <ctype.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* 1 when the question has a row for an answer, or could not be asked. */
static int any_row(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 1;
    int any = sqlite3_step(q) != SQLITE_DONE;
    sqlite3_finalize(q);
    return any;
}

static char *sanitize_name(const char *folder)
{
    size_t len = strlen(folder);
    while (len > 0 && (folder[len - 1] == '/' || folder[len - 1] == '\\')) len--;
    size_t start = len;
    while (start > 0 && folder[start - 1] != '/' && folder[start - 1] != '\\') start--;
    char *name = malloc(len - start + 16);
    if (!name) return NULL;
    size_t j = 0;
    for (size_t i = start; i < len; i++) {
        char c = folder[i];
        name[j++] = (c == ':' || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') ? '_' : c;
    }
    name[j] = '\0';
    /* "C:\" becomes "C_"; make drive roots read better. */
    if (j == 2 && name[1] == '_') { name[1] = '\0'; strcat(name, "-drive"); }
    if (j == 0 || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) strcpy(name, "source");
    return name;
}

/* catalog-r<digits>-<letters>.brodalf: the copies of the catalog on a drive. */
static int catalog_copy_name(const char *name)
{
    static const char pre[] = "catalog-r", post[] = ".brodalf";
    size_t n = strlen(name), a = sizeof(pre) - 1, b = sizeof(post) - 1, k;
    if (n <= a + b) return 0;
    for (k = 0; k < a; k++) if ((name[k] | 0x20) != pre[k]) return 0;
    for (k = 0; k < b; k++) if ((name[n - b + k] | 0x20) != post[k]) return 0;
    for (k = a; k < n - b && name[k] >= '0' && name[k] <= '9'; k++) {}
    if (k == a) return 0;
    if (k < n - b && name[k] == '-')
        for (k++; k < n - b && ((name[k] >= '0' && name[k] <= '9') || ((name[k] | 0x20) >= 'a' && (name[k] | 0x20) <= 'z')); k++) {}
    return k == n - b;
}

/* Names next to the backup roots on a drive that are BRODALF's own. */
static int name_reserved(const char *name)
{
    if (catalog_copy_name(name) || bd_newest_list_name(name) || bd_checksum_list_name(name)) return 1;
    static const char *const own[] = {BD_VERSIONS_DIR, BD_MEDIA_FILE, "catalog-backup.brodalf"};
    size_t tl = strlen(BD_TMP_MARKER);
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        size_t n = strlen(own[i]), k = 0;
        while (k < n && name[k] && (name[k] | 0x20) == (own[i][k] | 0x20)) k++;
        if (k == n && (name[n] == '\0' || (strncmp(name + n, BD_TMP_MARKER, tl) == 0 && name[n + tl] == '\0'))) return 1;
    }
    return 0;
}

/* "_versions" for ".versions", "_BRODALF.media" for "BRODALF.media". */
static char *escape_reserved(const char *name)
{
    return name[0] == '.' ? bd_sprintf("_%s", name + 1) : bd_sprintf("_%s", name);
}

static int name_taken(bd_catalog *cat, const char *name)
{
    if (name_reserved(name)) return 1;
    sqlite3_stmt *st;
    int taken = 1;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM sources WHERE name=? COLLATE NOCASE", -1, &st, NULL) != SQLITE_OK) return 1;
    sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
    taken = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    if (taken) return 1;
    /* Past ASCII, letter case and the Unicode form do not count either:
     * on a drive, "Über" and "über" are one folder (U184). */
    int high = 0;
    for (const char *c = name; *c && !high; c++) high = (unsigned char)*c >= 0x80;
    if (!high) return 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT name FROM sources", -1, &st, NULL) != SQLITE_OK) return 1;
    while (!taken && bd_row(cat, st))
        taken = bd_same_name_nocase((const char *)sqlite3_column_text(st, 0), name);
    sqlite3_finalize(st);
    return taken;
}

/* A backup root's path as the file system compares paths: '/' between
 * names, no empty, "." or ".." names (".." taken off with the name before
 * it), no '/' at the end, and on Windows letter case folded as Windows
 * folds it (bd_fold_case; in tests too with bd_test_fold_case). "\\?\"
 * and "\\?\UNC\" prefixes are taken off; a UNC path keeps its leading
 * "//". NULL when out of memory. */
static char *root_key(const char *path)
{
    size_t len = strlen(path);
    char *s = malloc(len + 3);
    if (!s) return NULL;
    for (size_t i = 0; i <= len; i++) s[i] = path[i] == '\\' ? '/' : path[i];
    const char *p = s;
    char prefix[4] = "";
    if (strncmp(p, "//?/UNC/", 8) == 0) { p += 8; strcpy(prefix, "//"); }
    else if (strncmp(p, "//?/", 4) == 0) p += 4;
    if (!prefix[0]) {
        if (p[0] == '/' && p[1] == '/') { strcpy(prefix, "//"); p += 2; }
        else if (p[0] && p[1] == ':' && (p[2] == '/' || p[2] == '\0')) {
            prefix[0] = p[0];
            prefix[1] = ':';
            prefix[2] = '/';
            p += 2;
        } else if (p[0] == '/') { strcpy(prefix, "/"); }
    }
    char *out = malloc(len + 4);
    size_t *starts = malloc(sizeof(size_t) * (len / 2 + 2)); /* where each name kept begins */
    if (!out || !starts) { free(s); free(out); free(starts); return NULL; }
    size_t plen = strlen(prefix), n = plen, depth = 0, up = 0; /* up: ".." kept at the front (relative path) */
    memcpy(out, prefix, plen);
    while (*p) {
        while (*p == '/') p++;
        const char *e = p;
        while (*e && *e != '/') e++;
        size_t seg = (size_t)(e - p);
        if (seg == 0 || (seg == 1 && p[0] == '.')) {
            /* nothing */
        } else if (seg == 2 && p[0] == '.' && p[1] == '.' && depth > up) {
            n = starts[--depth];
            if (n > plen) n--; /* the '/' before it */
        } else if (seg == 2 && p[0] == '.' && p[1] == '.' && plen > 0) {
            /* above the top of an absolute path: stays at the top */
        } else {
            if (n > plen) out[n++] = '/';
            starts[depth++] = n;
            if (seg == 2 && p[0] == '.' && p[1] == '.') up++;
            memcpy(out + n, p, seg);
            n += seg;
        }
        p = e;
    }
    free(starts);
    out[n] = '\0';
    free(s);
#ifdef _WIN32
    int fold = 1;
#else
    int fold = bd_test_fold_case;
#endif
    if (!fold) return out;
    char *folded = bd_fold_case(out);
    free(out);
    return folded;
}

/* 1 if the folder whose key is inner is inside the one whose key is outer. */
static int key_inside(const char *inner, const char *outer)
{
    size_t lo = strlen(outer);
    if (strncmp(inner, outer, lo) != 0 || inner[lo] == '\0') return 0;
    return inner[lo] == '/' || (lo > 0 && outer[lo - 1] == '/'); /* outer is "/" or "c:/" */
}

/* A folder's key as it is written, and as the folder it names: links on
 * the way followed, a mapped network drive as its network path
 * (bd_real_path). One folder reached two ways has two written keys and one
 * real one. When the real folder cannot be told, both are the written
 * key. */
typedef struct {
    char *key, *real;
} root_keys;

static int keys_of(const char *path, root_keys *k)
{
    k->key = root_key(path);
    char *r = k->key ? bd_real_path(path) : NULL;
    k->real = root_key(r ? r : path);
    free(r);
    if (k->key && k->real) return 1;
    free(k->key);
    free(k->real);
    k->key = k->real = NULL;
    return 0;
}

static void keys_free(root_keys *k)
{
    free(k->key);
    free(k->real);
}

static int keys_same(const root_keys *a, const root_keys *b) { return !strcmp(a->key, b->key) || !strcmp(a->real, b->real); }
static int keys_inside(const root_keys *in, const root_keys *out)
{
    return key_inside(in->key, out->key) || key_inside(in->real, out->real);
}

/* Two backup roots never overlap: a folder inside a root, or holding one,
 * would have its files scanned and backed up twice, under two names. That
 * holds however the folder is reached: by another spelling, through a
 * link, or by a mapped drive letter and its network path. Roots that are
 * stopped (active 0) are not scanned and do not count with nesting 1;
 * with nesting 2 (a folder added or moved, U119) they do, as it could not
 * be resumed after; with nesting 0 (for a stopped root) only another root
 * that is this folder counts. *same
 * gets the id of a root that is this very folder (any root, stopped or
 * not), or 0. BD_OK, or BD_ERR_EXISTS with a message naming the root in
 * the way. */
bd_status bd_root_check(bd_catalog *cat, const char *path, int64_t except_id, int nesting, int64_t *same)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    *same = 0;
    root_keys k;
    if (!keys_of(path, &k)) return BD_ERR_NOMEM;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, path, active FROM sources WHERE id<>? ORDER BY id", -1, &q, NULL) != SQLITE_OK) {
        keys_free(&k);
        return bd_fail_db(cat, "source lookup");
    }
    sqlite3_bind_int64(q, 1, except_id);
    bd_status s = BD_OK;
    while (s == BD_OK && bd_row(cat, q)) {
        const char *other = (const char *)sqlite3_column_text(q, 1);
        root_keys o;
        if (!other || !keys_of(other, &o)) { s = BD_ERR_NOMEM; break; }
        int written = !strcmp(k.key, o.key) || key_inside(k.key, o.key) || key_inside(o.key, k.key);
        const char *how = written ? "" : ", though by another path (a link or a mapped drive)";
        if (keys_same(&k, &o)) {
            if (!*same) *same = sqlite3_column_int64(q, 0);
        } else if (nesting && sqlite3_column_int(q, 2) && keys_inside(&k, &o)) {
            s = bd_source_is_there(cat, sqlite3_column_int64(q, 0))
                    ? bd_fail(cat, BD_ERR_EXISTS, "%s is inside %s, which is already a backup root%s: its files are backed up with it",
                              path, other, how)
                    : bd_fail(cat, BD_ERR_EXISTS,
                              "%s is inside the path of the backup root %s, which is on another disk, not plugged in now: give one of "
                              "the two disks another drive letter or folder first",
                              path, other);
        } else if (nesting == 2 && sqlite3_column_int(q, 2) && keys_inside(&o, &k)) {
            /* Stopping that root would not help here: a stopped root
             * blocks it too (critique 0.25.0, 33). The caller says what
             * does (add --take-in). */
            s = bd_fail(cat, BD_ERR_EXISTS, "%s holds %s, which is already a backup root%s: a folder can be in only one backup root",
                        path, other, how);
        } else if (nesting && sqlite3_column_int(q, 2) && keys_inside(&o, &k)) {
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s holds %s, which is already a backup root%s: a folder can be in only one backup root."
                        " Stop backing up %s first, or choose another folder",
                        path, other, how, other);
        } else if (nesting == 2 && keys_inside(&k, &o)) {
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s is inside %s, a backup root that is stopped%s: a folder can be in only one backup root. To "
                        "back it up, back that root up again (root-resume), or choose another folder",
                        path, other, how);
        } else if (nesting == 2 && keys_inside(&o, &k)) {
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s holds %s, a backup root that is stopped%s: a folder can be in only one backup root",
                        path, other, how);
        }
        keys_free(&o);
    }
    sqlite3_finalize(q);
    keys_free(&k);
    return bd_rows_ok(cat, reads, s);
}

/* The same test without a message: 1 if path is another backup root than
 * except_id (stopped or not), is inside an active one or holds one. */
int bd_root_overlaps(bd_catalog *cat, const char *path, int64_t except_id)
{
    root_keys k;
    if (!keys_of(path, &k)) return 1;
    sqlite3_stmt *q;
    int in = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT path, active FROM sources WHERE id<>?", -1, &q, NULL) != SQLITE_OK) {
        keys_free(&k);
        return 1;
    }
    sqlite3_bind_int64(q, 1, except_id);
    while (!in && bd_row(cat, q)) {
        const char *other = (const char *)sqlite3_column_text(q, 0);
        root_keys o;
        if (!other || !keys_of(other, &o)) { in = 1; break; }
        in = keys_same(&k, &o) || (sqlite3_column_int(q, 1) && (keys_inside(&k, &o) || keys_inside(&o, &k)));
        keys_free(&o);
    }
    sqlite3_finalize(q);
    keys_free(&k);
    return in;
}

static char *folder_above(const char *p);

/* A path is where something was last, never what it is: Windows gives a
 * drive letter that got free to the next disk plugged in. So before a drive
 * or a backup root stands in the way of a folder by its path, it is asked
 * whether it is there now (bd_media_is_there, bd_source_is_there). */
int bd_media_is_there(bd_catalog *cat, int64_t media_id)
{
    char *root = NULL, uuid[64] = "";
    int connected = 0, main_drive = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COALESCE(k.root, m.last_root), k.media_id IS NOT NULL, m.uuid, m.secondary=0 FROM media m"
                           " LEFT JOIN temp.connected k ON k.media_id=m.id WHERE m.id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return 1;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        if (sqlite3_column_text(q, 0)) root = bd_strdup((const char *)sqlite3_column_text(q, 0));
        connected = sqlite3_column_int(q, 1);
        snprintf(uuid, sizeof(uuid), "%s", (const char *)sqlite3_column_text(q, 2));
        main_drive = sqlite3_column_int(q, 3);
    }
    sqlite3_finalize(q);
    bd_stat_t st;
    int there = root && root[0] && bd_stat(root, &st) == 0;
    /* Its disk with no ID file (wiped, or the file gone) is the drive still. */
    if (there && !bd_holds_media_id(cat, root, uuid))
        there = connected || bd_root_locked(root) || (main_drive && bd_media_at(cat, root, NULL) != 1 && bd_wiped_disk_is(cat, media_id, root) == 2);
    free(root);
    return there;
}

/* Does the folder at path hold anything of what the last scan found at the
 * top of the root? 1 also when it found nothing there. */
static int root_files_there(bd_catalog *cat, int64_t source_id, const char *path)
{
    sqlite3_stmt *q;
    int known = 0, there = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT rel_path FROM nodes WHERE source_id=? AND parent_id IS NULL AND deleted=0 LIMIT 50", -1, &q,
                           NULL) != SQLITE_OK)
        return 1;
    sqlite3_bind_int64(q, 1, source_id);
    while (!there && bd_row(cat, q)) {
        char *p = bd_path_join(path, (const char *)sqlite3_column_text(q, 0));
        bd_stat_t st;
        known = 1;
        there = p && bd_stat(p, &st) == 0;
        free(p);
    }
    sqlite3_finalize(q);
    return there || !known;
}

int bd_source_is_there(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *q;
    char *path = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 1;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) path = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    if (!path) return 1;
    bd_stat_t st;
    int folder = bd_stat(path, &st) == 0 && st.is_dir;
    /* The folder itself, or the nearest one above it that is there: the
     * disk there says whether it is the root's. */
    char *at = bd_strdup(path);
    while (at && bd_stat(at, &st) != 0) {
        char *up = folder_above(at);
        free(at);
        at = up;
    }
    int there = 0;
    if (at) {
        bd_root_disk is = bd_root_disk_at(cat, source_id, at);
        there = is == BD_ROOT_DISK_UNTOLD ? folder && root_files_there(cat, source_id, path) : is != BD_ROOT_DISK_OTHER;
    }
    free(at);
    free(path);
    return there;
}

bd_status bd_root_drive_check(bd_catalog *cat, const char *path)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    root_keys k;
    if (!keys_of(path, &k)) return BD_ERR_NOMEM;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.label, COALESCE(k.root, m.last_root), m.secondary, m.id FROM media m LEFT JOIN temp.connected k"
                           " ON k.media_id=m.id WHERE m.retired_ms IS NULL AND m.last_root IS NOT NULL ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK) {
        keys_free(&k);
        return bd_fail_db(cat, "drive lookup");
    }
    bd_status s = BD_OK;
    while (s == BD_OK && bd_row(cat, q)) {
        const char *label = (const char *)sqlite3_column_text(q, 0), *other = (const char *)sqlite3_column_text(q, 1);
        int place = sqlite3_column_int(q, 2);
        root_keys o;
        if (!other || !keys_of(other, &o)) continue;
        /* An extra place inside the folder stays: a scan leaves BRODALF's
         * own folder in it out. */
        if ((!keys_same(&k, &o) && !keys_inside(&k, &o) && (place || !keys_inside(&o, &k))) ||
            !bd_media_is_there(cat, sqlite3_column_int64(q, 3))) {
            keys_free(&o);
            continue;
        }
        if (keys_same(&k, &o))
            s = bd_fail(cat, BD_ERR_EXISTS,
                        place ? "%s is the extra place \"%s\", so it cannot be a backup root: its copies would be backed up as "
                                "files; nothing was changed"
                              : "%s is the backup drive \"%s\", so it cannot be a backup root: its copies would be backed up as "
                                "files; nothing was changed",
                        path, label);
        else if (keys_inside(&o, &k))
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s holds the backup drive \"%s\" (%s), so it cannot be a backup root: its copies would be backed "
                        "up as files; nothing was changed",
                        path, label, other);
        else if (keys_inside(&k, &o))
            s = bd_fail(cat, BD_ERR_EXISTS,
                        place ? "%s is inside the extra place \"%s\" (%s), so it cannot be a backup root: the files and their "
                                "copies would be on one disk; nothing was changed"
                              : "%s is inside the backup drive \"%s\" (%s), so it cannot be a backup root: the files and their "
                                "copies would be on one disk; nothing was changed",
                        path, label, other);
        keys_free(&o);
    }
    sqlite3_finalize(q);
    keys_free(&k);
    return bd_rows_ok(cat, reads, s);
}

/* 1 if dir is a folder that holds a folder named like a database's id (36
 * characters, dashes where a UUID has them): BRODALF's own folder. */
static int catalog_folder_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    if (strchr(rel, '/') || strchr(rel, '\\') || !st->is_dir) return 0;
    if (strlen(rel) >= 36 && rel[8] == '-' && rel[13] == '-' && rel[18] == '-' && rel[23] == '-') {
        *(int *)ctx = 1;
        return 1;
    }
    return 0;
}

static int holds_catalog_folder(const char *dir)
{
    int yes = 0;
    bd_walk(dir, catalog_folder_cb, NULL, &yes);
    return yes;
}

static int is_brodalf_name(const char *s, size_t n)
{
    static const char want[] = "BRODALF";
    if (n != 7) return 0;
    for (size_t i = 0; i < 7; i++)
        if (toupper((unsigned char)s[i]) != want[i]) return 0;
    return 1;
}

/* The BRODALF folder of a drive (one holding a database's folder) that the
 * full path full is, or is inside: that folder's path, or NULL. *itself gets
 * 1 when full is that folder itself, with or without a trailing separator
 * or "." (critique 0.23.0, U224 and U65: a path that ends in BRODALF). */
static char *brodalf_top(const char *full, int *itself)
{
    size_t n = strlen(full);
    for (size_t i = 0; i < n; i++) {
        if (full[i] != '/' && full[i] != '\\') continue;
        size_t e = i + 1;
        while (e < n && full[e] != '/' && full[e] != '\\') e++;
        if (is_brodalf_name(full + i + 1, e - i - 1)) {
            char *top = bd_sprintf("%.*s", (int)e, full);
            if (top && holds_catalog_folder(top)) {
                size_t r = e;
                while (r < n && (full[r] == '/' || full[r] == '\\' ||
                                 (full[r] == '.' && (r + 1 == n || full[r + 1] == '/' || full[r + 1] == '\\'))))
                    r++;
                *itself = r == n;
                return top;
            }
            free(top);
        }
        i = e - 1;
    }
    return NULL;
}

static bd_status nest_check(bd_catalog *cat, const char *folder, int place)
{
    char *full = bd_full_path(folder);
    if (!full) return BD_ERR_NOMEM;
    /* BRODALF's own folder on a drive, or inside it: in another drive's
     * copies. As typed, and with its links followed. */
    int itself = 0;
    char *top = brodalf_top(full, &itself);
    if (!top) {
        char *real = bd_real_path(full);
        if (real && strcmp(real, full) != 0) top = brodalf_top(real, &itself);
        free(real);
    }
    bd_status s = BD_OK;
    if (top && itself)
        s = bd_fail(cat, BD_ERR_EXISTS,
                    place ? "%s is BRODALF's own folder on a backup drive, so it cannot be a place: its copies would be mixed "
                            "with that drive's; nothing was set up"
                          : "%s is BRODALF's own folder on a backup drive, so it cannot be a drive: its copies would be mixed "
                            "with that drive's; nothing was set up",
                    folder);
    else if (top && place)
        s = bd_fail(cat, BD_ERR_EXISTS, "%s is inside BRODALF's own folder on a backup drive, so it cannot be a place: its "
                    "copies would be mixed with that drive's; nothing was set up", folder);
    else if (top)
        s = bd_fail(cat, BD_ERR_EXISTS, "%s is inside %s, BRODALF's own folder on a backup drive, so it cannot be a "
                    "drive: its copies would be mixed with that drive's; nothing was set up", folder, top);
    free(top);
    free(full);
    return s;
}

bd_status bd_drive_nest_check(bd_catalog *cat, const char *folder) { return nest_check(cat, folder, 0); }

bd_status bd_place_nest_check(bd_catalog *cat, const char *folder) { return nest_check(cat, folder, 1); }

int64_t bd_source_at(bd_catalog *cat, const char *folder)
{
    char *full = bd_full_path(folder);
    if (!full) return 0;
    int64_t same = 0;
    if (bd_root_check(cat, full, 0, 0, &same) != BD_OK) same = 0;
    free(full);
    return same;
}

int64_t bd_source_named(bd_catalog *cat, const char *name, size_t len)
{
    char *want = bd_sprintf("%.*s", (int)len, name), *key = want ? bd_path_key(want) : NULL;
    int64_t exact = 0, other = 0;
    sqlite3_stmt *q;
    if (want && *want && sqlite3_prepare_v2(cat->db, "SELECT id, name FROM sources ORDER BY id", -1, &q, NULL) == SQLITE_OK) {
        while (!exact && bd_row(cat, q)) {
            const char *n = (const char *)sqlite3_column_text(q, 1);
            if (!n) continue;
            if (strcmp(n, want) == 0) exact = sqlite3_column_int64(q, 0);
            char *k = key && !exact && !other ? bd_path_key(n) : NULL;
            if (k && strcmp(k, key) == 0) other = sqlite3_column_int64(q, 0);
            free(k);
        }
        sqlite3_finalize(q);
    }
    free(key);
    free(want);
    return exact ? exact : other;
}

int64_t bd_source_of_path(bd_catalog *cat, const char *path, size_t *rest)
{
    /* The folder itself first, then each one above it. */
    int64_t id = 0;
    size_t len = strlen(path);
    char *cut = bd_strdup(path);
    for (size_t at = len; cut && at > 0 && !id;) {
        cut[at] = '\0';
        if ((id = bd_source_at(cat, cut)) != 0) {
            while (path[at] == '/' || path[at] == BD_SEP) at++;
            *rest = at;
            break;
        }
        while (at > 0 && path[at - 1] != '/' && path[at - 1] != BD_SEP) at--;
        while (at > 0 && (path[at - 1] == '/' || path[at - 1] == BD_SEP)) at--;
        if (at == 2 && path[1] == ':') break; /* "C:" is a drive's current folder, not its top */
    }
    free(cut);
    return id;
}

static char *root_path(const char *folder);

bd_status bd_drive_root_check(bd_catalog *cat, const char *folder)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    char *full = root_path(folder);
    root_keys k;
    if (!full || !keys_of(full, &k)) {
        free(full);
        return BD_ERR_NOMEM;
    }
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT path, id FROM sources WHERE active<>0 ORDER BY id", -1, &q, NULL) != SQLITE_OK) {
        keys_free(&k);
        free(full);
        return bd_fail_db(cat, "source lookup");
    }
    bd_status s = BD_OK;
    while (s == BD_OK && bd_row(cat, q)) {
        const char *other = (const char *)sqlite3_column_text(q, 0);
        root_keys o;
        if (!other || !keys_of(other, &o)) { s = BD_ERR_NOMEM; break; }
        if ((!keys_same(&k, &o) && !keys_inside(&k, &o) && !keys_inside(&o, &k)) || !bd_source_is_there(cat, sqlite3_column_int64(q, 1))) {
            keys_free(&o);
            continue;
        }
        if (keys_same(&k, &o))
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s is the backup root %s itself, so it cannot be a backup drive: its copies would be lost with the "
                        "files they back up, and every scan would find them. Choose a drive or folder outside your backup "
                        "roots; nothing was set up",
                        folder, other);
        else if (keys_inside(&k, &o))
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s is inside the backup root %s, so it cannot be a backup drive: its copies would be lost with the "
                        "files they back up, and every scan would find them. Choose a drive or folder outside your backup "
                        "roots; nothing was set up",
                        folder, other);
        else if (keys_inside(&o, &k))
            s = bd_fail(cat, BD_ERR_EXISTS,
                        "%s holds the backup root %s, so it cannot be a backup drive: its copies would be lost with the files "
                        "they back up, and every scan would find them. Choose a drive or folder outside your backup roots; "
                        "nothing was set up",
                        folder, other);
        keys_free(&o);
    }
    sqlite3_finalize(q);
    keys_free(&k);
    free(full);
    return bd_rows_ok(cat, reads, s);
}

bd_status bd_source_add(bd_catalog *cat, const char *folder, int64_t *out_id)
{
    return bd_source_add_ex(cat, folder, out_id, NULL);
}

static bd_status source_add(bd_catalog *cat, const char *folder, int64_t *out_id, int *is_new, int nesting);

bd_status bd_source_add_ex(bd_catalog *cat, const char *folder, int64_t *out_id, int *is_new)
{
    return source_add(cat, folder, out_id, is_new, 2);
}

/* nesting: as bd_root_check's; 1 when the roots inside it are being taken
 * in (bd_source_add_holding has just stopped them). */
static bd_status source_add(bd_catalog *cat, const char *folder, int64_t *out_id, int *is_new, int nesting)
{
    if (is_new) *is_new = 0;
    bd_stat_t st;
    if (bd_stat(folder, &st) == 0 && st.is_link) {
        char *target = bd_link_target(folder, NULL);
        bd_status s = target ? bd_fail(cat, BD_ERR_INVALID, "%s is a link to %s. BRODALF does not follow links: add %s instead",
                                       folder, target, target)
                             : bd_fail(cat, BD_ERR_NOT_FOUND, "%s is a link that leads nowhere", folder);
        free(target);
        return s;
    }
    if (bd_stat(folder, &st) != 0 || !st.is_dir) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not a folder", folder);

    /* Kept as a full path, so a folder typed from the current folder is
     * found again from any other. */
    char *path = bd_full_path(folder);
    if (!path) return BD_ERR_NOMEM;
    size_t len = strlen(path);
    while (len > 1 && (path[len - 1] == '/' || path[len - 1] == '\\') && !(len == 3 && path[1] == ':')) path[--len] = '\0';

    /* Not a backup drive's folder, nor one holding or inside one: its
     * copies would be scanned as files (critique 0.23.0, U12). */
    bd_status on_drive = bd_root_drive_check(cat, path);
    if (on_drive != BD_OK) {
        free(path);
        return on_drive;
    }
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM sources WHERE path=?", -1, &q, NULL) != SQLITE_OK) { free(path); return bd_fail_db(cat, "source lookup"); }
    sqlite3_bind_text(q, 1, path, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        if (out_id) *out_id = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
        free(path);
        return BD_OK;
    }
    sqlite3_finalize(q);

    int64_t same = 0;
    bd_status overlap = bd_root_check(cat, path, 0, nesting, &same);
    if (overlap == BD_OK && same) {
        if (out_id) *out_id = same;
        free(path);
        return BD_OK;
    }
    if (overlap != BD_OK) { free(path); return overlap; }

    char *base = sanitize_name(path);
    if (base && name_reserved(base)) {
        char *esc = escape_reserved(base);
        free(base);
        base = esc;
    }
    char *name = base ? bd_strdup(base) : NULL;
    for (int n = 2; name && name_taken(cat, name) && n < 10000; n++) {
        free(name);
        name = bd_sprintf("%s-%d", base, n);
    }
    free(base);
    if (!name) { free(path); return BD_ERR_NOMEM; }

    sqlite3_stmt *ins;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO sources(path,name,added_ms) VALUES(?,?,?)", -1, &ins, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "add source");
    } else {
        sqlite3_bind_text(ins, 1, path, -1, SQLITE_STATIC);
        sqlite3_bind_text(ins, 2, name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(ins, 3, bd_now_ms());
        if (sqlite3_step(ins) != SQLITE_DONE) {
            s = bd_fail_db(cat, "add source");
        } else {
            if (out_id) *out_id = sqlite3_last_insert_rowid(cat->db);
            if (is_new) *is_new = 1;
        }
        sqlite3_finalize(ins);
    }
    free(name);
    free(path);
    return s;
}

/* ---- Making backup roots part of a new one -------------------------------- */

typedef struct {
    int64_t id;
    char *path;
    char *rel; /* its place in the new root: '/' between names, as its path writes them */
} inner_root;

static void inner_free(inner_root *r, int n)
{
    for (int i = 0; i < n; i++) {
        free(r[i].path);
        free(r[i].rel);
    }
    free(r);
}

/* folder as bd_source_add keeps it: a full path, no '/' at the end. */
static char *root_path(const char *folder)
{
    char *path = bd_full_path(folder);
    if (!path) return NULL;
    size_t len = strlen(path);
    while (len > 1 && (path[len - 1] == '/' || path[len - 1] == '\\') && !(len == 3 && path[1] == ':')) path[--len] = '\0';
    return path;
}

/* The last n names of path, '/' between them; NULL if it has fewer, or a
 * "." or ".." among them. */
static char *last_names(const char *path, int n)
{
    size_t len = strlen(path);
    char *out = malloc(len + 1);
    if (!out) return NULL;
    size_t end = len, used = 0;
    char *r = out + len;
    *r = '\0';
    for (int k = 0; k < n; k++) {
        while (end > 0 && (path[end - 1] == '/' || path[end - 1] == '\\')) end--;
        size_t start = end;
        while (start > 0 && path[start - 1] != '/' && path[start - 1] != '\\') start--;
        size_t seg = end - start;
        if (seg == 0 || (seg == 1 && path[start] == '.') || (seg == 2 && path[start] == '.' && path[start + 1] == '.')) {
            free(out);
            return NULL;
        }
        if (used) { *--r = '/'; used++; }
        r -= seg;
        memcpy(r, path + start, seg);
        used += seg;
        end = start;
    }
    memmove(out, r, used + 1);
    return out;
}

/* The backup roots inside path, backed up or stopped (U119), a full path
 * as root_path gives it, with each one's place in it. *by_link (may be
 * NULL) gets 1 when one is inside it only another way (a link or a mapped
 * drive): its place cannot be told. */
static bd_status roots_inside(bd_catalog *cat, const char *path, inner_root **out, int *count, int *by_link)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    *out = NULL;
    *count = 0;
    if (by_link) *by_link = 0;
    root_keys k;
    if (!keys_of(path, &k)) return BD_ERR_NOMEM;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, path FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK) {
        keys_free(&k);
        return bd_fail_db(cat, "source lookup");
    }
    bd_status s = BD_OK;
    inner_root *list = NULL;
    int n = 0;
    while (s == BD_OK && bd_row(cat, q)) {
        const char *other = (const char *)sqlite3_column_text(q, 1);
        root_keys o;
        if (!other || !keys_of(other, &o)) { s = BD_ERR_NOMEM; break; }
        if (key_inside(o.key, k.key)) {
            size_t lo = strlen(k.key);
            const char *tail = o.key + lo + (o.key[lo] == '/');
            int names = 1;
            for (const char *c = tail; *c; c++) names += *c == '/';
            inner_root *more = realloc(list, sizeof(inner_root) * (size_t)(n + 1));
            if (!more) s = BD_ERR_NOMEM;
            else {
                list = more;
                list[n].id = sqlite3_column_int64(q, 0);
                list[n].path = bd_strdup(other);
                list[n].rel = last_names(other, names);
                if (!list[n].path || !list[n].rel) {
                    s = list[n].path && !list[n].rel ? bd_fail(cat, BD_ERR_INVALID, "the path of the backup root %s cannot be read", other)
                                                     : BD_ERR_NOMEM;
                    free(list[n].path);
                    free(list[n].rel);
                } else {
                    n++;
                }
            }
        } else if (by_link && keys_inside(&o, &k)) {
            *by_link = 1;
        }
        keys_free(&o);
    }
    sqlite3_finalize(q);
    keys_free(&k);
    if (s != BD_OK) { inner_free(list, n); return s; }
    *out = list;
    *count = n;
    return bd_rows_ok(cat, reads, BD_OK);
}

int bd_roots_inside(bd_catalog *cat, const char *folder, bd_root_fn fn, void *ctx)
{
    char *path = root_path(folder);
    if (!path) return -1;
    inner_root *in;
    int n;
    bd_status s = roots_inside(cat, path, &in, &n, NULL);
    free(path);
    if (s != BD_OK) return -1;
    for (int i = 0; i < n; i++)
        if (fn && fn(ctx, in[i].id, in[i].path)) break;
    inner_free(in, n);
    return n;
}

/* A skip list line's text, from *a to *b: spaces at either end are not part
 * of it, unless the line is in double quotes ("/notes "), as Leave out
 * writes a name that ends in a space (U227). *quoted says which. */
static void skip_line_text(const char **a, const char **b, int *quoted)
{
    while (*a < *b && (**a == ' ' || **a == '\t')) (*a)++;
    while (*b > *a && ((*b)[-1] == ' ' || (*b)[-1] == '\t' || (*b)[-1] == '\r')) (*b)--;
    *quoted = *b - *a >= 2 && **a == '"' && (*b)[-1] == '"';
    if (*quoted) {
        (*a)++;
        (*b)--;
    }
}

/* A root's own skip list for the root it is now part of, at rel in it: a
 * path from the root's top gets rel in front, and a name anywhere in it
 * becomes that name anywhere under rel (the line "/rel/ ** /name", written
 * without the spaces), which matches what the name matched before and
 * nothing more. Comments stay. */
static char *skip_moved(const char *list, const char *rel)
{
    size_t cap = strlen(list) * 2 + 64, used = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    out[0] = '\0';
    for (const char *p = list; *p;) {
        const char *end = p;
        while (*end && *end != '\n') end++;
        const char *a = p, *b = end;
        int quoted;
        skip_line_text(&a, &b, &quoted);
        p = *end ? end + 1 : end;
        char *line;
        const char *q = quoted ? "\"" : "";
        if (a == b || (*a == '#' && !quoted)) {
            line = bd_sprintf("%.*s\n", (int)(b - a), a);
        } else {
            int anchored = *a == '/' || *a == '\\';
            while (a < b && (*a == '/' || *a == '\\')) a++;
            const char *body_end = b;
            if (body_end - a > 1 && (body_end[-1] == '/' || body_end[-1] == '\\')) body_end--; /* a folder only */
            int has_slash = 0;
            for (const char *c = a; c < body_end; c++) has_slash |= *c == '/' || *c == '\\';
            if (a == b) line = bd_strdup("");
            else if (anchored || has_slash) line = bd_sprintf("%s/%s/%.*s%s\n", q, rel, (int)(b - a), a, q);
            else /* the name, anywhere in that folder only (critique 0.25.0, 19) */
                line = bd_sprintf("%s/%s/**/%.*s%s\n", q, rel, (int)(b - a), a, q);
        }
        if (!line) { free(out); return NULL; }
        size_t ln = strlen(line);
        if (used + ln + 1 > cap) {
            cap = (used + ln + 1) * 2;
            char *more = realloc(out, cap);
            if (!more) { free(line); free(out); return NULL; }
            out = more;
        }
        memcpy(out + used, line, ln + 1);
        used += ln;
        free(line);
    }
    return out;
}

static int exec_ids(bd_catalog *cat, const char *sql, int64_t a, int64_t b)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, a);
    if (sqlite3_bind_parameter_count(q) >= 2) sqlite3_bind_int64(q, 2, b);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* The folder node at rel in the root (made, with the folders it is in, if
 * the root has none); 0 on a database error. */
static int64_t folder_node(bd_catalog *cat, int64_t source_id, const char *rel, int64_t seen_ms)
{
    int64_t parent = 0;
    for (const char *e = rel;; e++) {
        if (*e != '/' && *e != '\0') continue;
        char *part = bd_sprintf("%.*s", (int)(e - rel), rel);
        if (!part) return 0;
        sqlite3_stmt *q;
        int64_t id = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT id FROM nodes WHERE source_id=? AND rel_path=? AND is_dir=1", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, source_id);
            sqlite3_bind_text(q, 2, part, -1, SQLITE_STATIC);
            if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
            sqlite3_finalize(q);
        }
        if (!id && sqlite3_prepare_v2(cat->db, "INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,last_seen_ms,rel_fold,since)"
                                               " VALUES(?,?,?,?,1,?,?,bd_job())", -1, &q, NULL) == SQLITE_OK) {
            char *fold = bd_path_key(part);
            sqlite3_bind_int64(q, 1, source_id);
            if (parent) sqlite3_bind_int64(q, 2, parent);
            else sqlite3_bind_null(q, 2);
            sqlite3_bind_text(q, 3, part, -1, SQLITE_STATIC);
            sqlite3_bind_text(q, 4, bd_rel_basename(part), -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 5, seen_ms);
            if (fold) sqlite3_bind_text(q, 6, fold, -1, SQLITE_STATIC);
            else sqlite3_bind_null(q, 6);
            if (sqlite3_step(q) == SQLITE_DONE) id = sqlite3_last_insert_rowid(cat->db);
            sqlite3_finalize(q);
            free(fold);
        }
        free(part);
        if (!id) return 0;
        parent = id;
        if (*e == '\0') return id;
    }
}

void bd_node_renamed(bd_catalog *cat, int64_t node_id, int64_t source_id, const char *rel)
{
    sqlite3_stmt *q;
    int64_t parent = 0;
    const char *slash = strrchr(rel, '/');
    char *dir = slash ? bd_sprintf("%.*s", (int)(slash - rel), rel) : NULL, *fold = bd_path_key(rel);
    if (dir) parent = folder_node(cat, source_id, dir, 0);
    if ((!slash || parent) &&
        sqlite3_prepare_v2(cat->db, "UPDATE OR IGNORE nodes SET rel_path=?2, name=?3, rel_fold=?4, parent_id=NULLIF(?5,0) WHERE id=?1", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
        sqlite3_bind_text(q, 3, bd_rel_basename(rel), -1, SQLITE_STATIC);
        if (fold) sqlite3_bind_text(q, 4, fold, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 5, parent);
        sqlite3_step(q);
        int put = sqlite3_changes(cat->db) > 0;
        sqlite3_finalize(q);
        /* Another file had that name once and has its row there: the next
         * scan finds that one back, and this one is gone by no one's doing. */
        if (!put && sqlite3_prepare_v2(cat->db, "UPDATE nodes SET deleted=1, deleted_ack=1 WHERE id=?1 AND EXISTS(SELECT 1 FROM nodes o WHERE o.source_id=?2 AND o.rel_path=?3 AND o.id<>?1)", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, node_id);
            sqlite3_bind_int64(q, 2, source_id);
            sqlite3_bind_text(q, 3, rel, -1, SQLITE_STATIC);
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
    }
    free(fold);
    free(dir);
}

/* Root `in` becomes part of root `into`, in the catalog only: its files
 * and folders (with their versions and copies, which keep their place on
 * the drives), stars, encrypted folders and own skip list go to `into`
 * at in->rel, and the root itself is gone. In the caller's transaction. */
static bd_status own_put(bd_catalog *cat, int64_t source_id, const char *patterns);
static int followed_moved_into(bd_catalog *cat, int64_t from, int64_t into, const char *rel);

static bd_status take_in(bd_catalog *cat, int64_t into, const inner_root *in)
{
    int64_t top = folder_node(cat, into, in->rel, 0);
    if (!top) return bd_fail_db(cat, "make the folder part of the new backup root");
    char *fold = bd_path_key(in->rel);
    sqlite3_stmt *q;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db, "UPDATE nodes SET source_id=?1, parent_id=COALESCE(parent_id,?2), rel_path=?3||'/'||rel_path,"
                                    " rel_fold=CASE WHEN rel_fold IS NULL THEN NULL ELSE ?4||'/'||rel_fold END WHERE source_id=?5",
                           -1, &q, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "make the folder part of the new backup root");
    } else {
        sqlite3_bind_int64(q, 1, into);
        sqlite3_bind_int64(q, 2, top);
        sqlite3_bind_text(q, 3, in->rel, -1, SQLITE_STATIC);
        if (fold) sqlite3_bind_text(q, 4, fold, -1, SQLITE_STATIC);
        else sqlite3_bind_null(q, 4);
        sqlite3_bind_int64(q, 5, in->id);
        /* No file moved: where they were before is told from the new root
         * too. */
        bd_history_as(cat, -1);
        if (sqlite3_step(q) != SQLITE_DONE) s = bd_fail_db(cat, "make the folder part of the new backup root");
        bd_history_as(cat, 0);
        sqlite3_finalize(q);
    }
    free(fold);
    static const char *const marks[] = {
        "UPDATE past SET source_id=?1, rel_path=CASE WHEN rel_path='' THEN ?2 ELSE ?2||'/'||rel_path END WHERE source_id=?3 AND rel_path IS NOT NULL",
        /* Many files changed at once in it, and the user did not say yet that
         * it was them. */
        "UPDATE alarms SET source_id=?1 WHERE source_id=?3 AND ?2=?2",
        "UPDATE forgotten SET source_id=?1, dir=CASE WHEN dir='' THEN ?2 ELSE ?2||'/'||dir END WHERE source_id=?3",
        "UPDATE stars SET source_id=?1, rel_path=CASE WHEN rel_path='' THEN ?2 ELSE ?2||'/'||rel_path END WHERE source_id=?3",
        "UPDATE encrypt_paths SET source_id=?1, rel_path=CASE WHEN rel_path='' THEN ?2 ELSE ?2||'/'||rel_path END WHERE source_id=?3",
    };
    for (size_t i = 0; s == BD_OK && i < sizeof(marks) / sizeof(marks[0]); i++) {
        if (sqlite3_prepare_v2(cat->db, marks[i], -1, &q, NULL) != SQLITE_OK) { s = bd_fail_db(cat, "move the starred files"); break; }
        sqlite3_bind_int64(q, 1, into);
        sqlite3_bind_text(q, 2, in->rel, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, in->id);
        if (sqlite3_step(q) != SQLITE_DONE) s = bd_fail_db(cat, "move the starred files");
        sqlite3_finalize(q);
    }
    if (s == BD_OK) {
        char *own = bd_source_skip_get(cat, in->id), *have = bd_source_skip_get(cat, into);
        char *moved = own && *own ? skip_moved(own, in->rel) : NULL;
        if (!own || !have || (*own && !moved)) {
            s = BD_ERR_NOMEM;
        } else if (moved) {
            size_t hl = strlen(have);
            char *all = bd_sprintf("%s%s%s", have, hl && have[hl - 1] != '\n' ? "\n" : "", moved);
            s = all ? own_put(cat, into, all) : BD_ERR_NOMEM;
            if (s == BD_OK && followed_moved_into(cat, in->id, into, in->rel) != 0) s = bd_fail_db(cat, "make the folder part of the new backup root");
            free(all);
        }
        free(own);
        free(have);
        free(moved);
    }
    static const char *const keys[] = {"skip_list", "skip_followed", "wait_disk", "moved_from", "scan_stopped", "root_top", "held_root", "held_new", "journal", "journal_gap", "root_on_volume", "no_change_times"};
    for (size_t i = 0; s == BD_OK && i < sizeof(keys) / sizeof(keys[0]); i++) {
        char key[48];
        snprintf(key, sizeof(key), "%s.%lld", keys[i], (long long)in->id);
        if (bd_setting_del(cat, key) != 0) s = bd_fail_db(cat, "forget the folder's settings");
    }
    if (s == BD_OK) {
        /* What was written in it since its own last scan is not in what the
         * new root's journal is asked for (journal_look). */
        char key[48];
        snprintf(key, sizeof(key), "journal.%lld", (long long)into);
        if (bd_setting_del(cat, key) != 0) s = bd_fail_db(cat, "forget the folder's settings");
    }
    /* Files in it that are behind their last backup are so in the new root
     * (behind.c): its next scan tells which. */
    if (s == BD_OK && bd_behind_into(cat, in->id, into) != 0) s = bd_fail_db(cat, "make the folder part of the new backup root");
    /* Its scans were of the files that are the new root's now. */
    if (s == BD_OK && (exec_ids(cat, "INSERT OR IGNORE INTO root_scans(source_id, job_id, whole, changed) SELECT ?2, job_id, whole, changed"
                                     " FROM root_scans WHERE source_id=?1", in->id, into) != 0 ||
                       exec_ids(cat, "UPDATE sources SET scan_mark=MAX(COALESCE(scan_mark,0), COALESCE((SELECT scan_mark FROM sources"
                                     " WHERE id=?1),0)) WHERE id=?2", in->id, into) != 0))
        s = bd_fail_db(cat, "make the folder part of the new backup root");
    static const char *const gone[] = {
        "DELETE FROM temp.missing_sources WHERE source_id=?", "DELETE FROM temp.accept_gone WHERE source_id=?",
        "DELETE FROM temp.links WHERE source_id=?",
        "DELETE FROM sources WHERE id=?",
    };
    for (size_t i = 0; s == BD_OK && i < sizeof(gone) / sizeof(gone[0]); i++)
        if (exec_ids(cat, gone[i], in->id, 0) != 0) s = bd_fail_db(cat, "make the folder part of the new backup root");
    return s;
}

bd_status bd_source_add_holding(bd_catalog *cat, const char *folder, int64_t *out_id)
{
    char *path = root_path(folder);
    if (!path) return BD_ERR_NOMEM;
    inner_root *in;
    int n, by_link;
    bd_status s = roots_inside(cat, path, &in, &n, &by_link);
    free(path);
    if (s != BD_OK) return s;
    if (n == 0 || by_link) { /* nothing to take in, or not all of it can be: as bd_source_add */
        inner_free(in, n);
        return bd_source_add(cat, folder, out_id);
    }
    if (bd_exec(cat, "BEGIN") != 0) { inner_free(in, n); return bd_fail_db(cat, "add source"); }
    for (int i = 0; s == BD_OK && i < n; i++)
        if (exec_ids(cat, "UPDATE sources SET active=0 WHERE id=?", in[i].id, 0) != 0) s = bd_fail_db(cat, "add source");
    int64_t id = 0;
    int is_new = 0;
    bd_edit_begin(cat);
    if (s == BD_OK) s = source_add(cat, folder, &id, &is_new, 1);
    if (s == BD_OK && !is_new) s = bd_fail(cat, BD_ERR_EXISTS, "%s is already a backup root", folder);
    for (int i = 0; s == BD_OK && i < n; i++) s = take_in(cat, id, &in[i]);
    inner_free(in, n);
    if (s == BD_OK && bd_commit(cat) != 0) s = bd_fail_db(cat, "add source");
    bd_edit_end(cat);
    if (s != BD_OK) {
        bd_exec(cat, "ROLLBACK");
        return s;
    }
    if (out_id) *out_id = id;
    return BD_OK;
}

bd_status bd_sources_fix_names(bd_catalog *cat, bd_log_fn log, void *log_ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, name FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list sources");
    typedef struct { int64_t id; char *name; } bad_name;
    bad_name bad[8];
    size_t n = 0;
    while (n < sizeof(bad) / sizeof(bad[0]) && bd_row(cat, q)) {
        const char *name = (const char *)sqlite3_column_text(q, 1);
        if (!name_reserved(name)) continue;
        bad[n].id = sqlite3_column_int64(q, 0);
        bad[n].name = bd_strdup(name);
        if (bad[n].name) n++;
    }
    sqlite3_finalize(q);
    bd_status s = BD_OK;
    for (size_t i = 0; i < n; i++) {
        char *base = escape_reserved(bad[i].name);
        char *name = base ? bd_strdup(base) : NULL;
        for (int k = 2; name && name_taken(cat, name) && k < 10000; k++) {
            free(name);
            name = bd_sprintf("%s-%d", base, k);
        }
        sqlite3_stmt *u;
        if (!name) s = BD_ERR_NOMEM;
        else if (sqlite3_prepare_v2(cat->db, "UPDATE sources SET name=? WHERE id=?", -1, &u, NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "rename source");
        } else {
            sqlite3_bind_text(u, 1, name, -1, SQLITE_STATIC);
            sqlite3_bind_int64(u, 2, bad[i].id);
            if (sqlite3_step(u) != SQLITE_DONE) s = bd_fail_db(cat, "rename source");
            else bd_logf(log, log_ctx, "the folder %s has the name of BRODALF's own folder on the drives; its new copies go to %s instead",
                         bad[i].name, name);
            sqlite3_finalize(u);
        }
        free(base);
        free(name);
        free(bad[i].name);
    }
    return bd_rows_ok(cat, reads, s);
}

/* ---- Skip list ------------------------------------------------------------ */

/* The list BRODALF starts with grew over time: the lines each version of
 * it added, in order. A database keeps the version its saved list was
 * based on (the setting skip_list_defaults), so the lines added since
 * reach it when it is opened, and nothing the user took out comes back. */
#define DEFAULT_SKIP_1                                                    \
    "# Temporary and partly downloaded files\n"                           \
    "*.tmp\n"                                                             \
    "*.temp\n"                                                            \
    "*.swp\n"                                                             \
    "~$*\n"                                                               \
    ".~lock.*\n"                                                          \
    "*.crdownload\n"                                                      \
    "*.part\n"                                                            \
    "*.partial\n"                                                         \
    "# System files\n"                                                    \
    "Thumbs.db\n"                                                         \
    "desktop.ini\n"                                                       \
    ".DS_Store\n"                                                         \
    "$RECYCLE.BIN/\n"                                                     \
    "System Volume Information/\n"                                        \
    ".Trash-*/\n"                                                         \
    ".Trashes/\n"                                                         \
    "# Caches and things a program can download or build again\n"         \
    "node_modules/\n"                                                     \
    "__pycache__/\n"                                                      \
    ".cache/\n"                                                           \
    ".pytest_cache/\n"                                                    \
    ".gradle/\n"
/* 0.15.0 */
#define DEFAULT_SKIP_2                                                    \
    "# Windows: a user's settings, always in use, and the caches and\n"   \
    "# temporary files in a user's AppData folder (a folder named Cache\n" \
    "# elsewhere, like in Documents, is still backed up)\n"               \
    "NTUSER.DAT*\n"                                                       \
    "UsrClass.dat*\n"                                                     \
    "INetCache/\n"                                                        \
    "AppData/Local/Temp/\n"                                               \
    "*/AppData/Local/Temp/\n"                                             \
    "AppData/Local/CrashDumps/\n"                                         \
    "*/AppData/Local/CrashDumps/\n"                                       \
    "AppData/*/Crash Dumps/\n"                                            \
    "*/AppData/*/Crash Dumps/\n"                                          \
    "AppData/*/Cache/\n"                                                  \
    "*/AppData/*/Cache/\n"                                                \
    "AppData/*/Code Cache/\n"                                             \
    "*/AppData/*/Code Cache/\n"                                           \
    "AppData/*/GPUCache/\n"                                               \
    "*/AppData/*/GPUCache/\n"                                             \
    "AppData/*/cache2/\n"                                                 \
    "*/AppData/*/cache2/\n"

static const char DEFAULT_SKIP[] = DEFAULT_SKIP_1 DEFAULT_SKIP_2;
static const char *const DEFAULT_SKIP_ADDED[] = {DEFAULT_SKIP_1, DEFAULT_SKIP_2};
#define SKIP_DEFAULTS_VERSION ((int)(sizeof(DEFAULT_SKIP_ADDED) / sizeof(DEFAULT_SKIP_ADDED[0])))

const char *bd_skip_list_default(void)
{
    return DEFAULT_SKIP;
}

#define SKIP_MAX 16384

/* A list too long to save: refused whole, with its size, never cut (a cut
 * line can leave out a whole folder: critique 0.25.0, 5). */
static bd_status skip_too_long(bd_catalog *cat, const char *patterns)
{
    return bd_fail(cat, BD_ERR_INVALID, "the skip list is %lld bytes, and one can be at most %d bytes (16 KB); nothing was changed",
                   (long long)strlen(patterns), SKIP_MAX - 1);
}

/* Is the line (len bytes, its ends trimmed) one of list's lines? */
static int skip_has_line(const char *list, const char *line, size_t len)
{
    while (len && (*line == ' ' || *line == '\t')) { line++; len--; }
    while (len && (line[len - 1] == ' ' || line[len - 1] == '\t' || line[len - 1] == '\r')) len--;
    if (!len) return 1;
    for (const char *p = list; *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        const char *q = p;
        while (n && (*q == ' ' || *q == '\t')) { q++; n--; }
        while (n && (q[n - 1] == ' ' || q[n - 1] == '\t' || q[n - 1] == '\r')) n--;
        if (n == len && memcmp(q, line, len) == 0) return 1;
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

/* Does the list hold any pattern (a line that is not a note) of block? */
static int skip_has_any(const char *list, const char *block)
{
    for (const char *p = block; *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n && *p != '#' && skip_has_line(list, p, n)) return 1;
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

int bd_skip_list_upgrade(bd_catalog *cat)
{
    char *list = malloc(SKIP_MAX);
    if (!list) return 0;
    if (!bd_setting_get(cat, "skip_list", list, SKIP_MAX)) { free(list); return 0; } /* the default: always the newest */
    /* The version the list was based on. A list saved before that was
     * kept (0.15.0 and older) was based on 0.15.0's list if it holds any
     * line that list added, else on the first. */
    char v[16];
    int base = 1;
    if (bd_setting_get(cat, "skip_list_defaults", v, sizeof(v))) base = atoi(v);
    else
        for (int k = SKIP_DEFAULTS_VERSION; k > 1; k--)
            if (skip_has_any(list, DEFAULT_SKIP_ADDED[k - 1])) { base = k; break; }
    if (base >= SKIP_DEFAULTS_VERSION) { free(list); return 0; }
    /* A list with no pattern at all was emptied on purpose, to leave
     * nothing out: it stays so. */
    int added = 0;
    size_t len = strlen(list);
    int any = 0;
    for (const char *p = list; *p && !any;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p && *p != '#') any = 1;
        const char *e = strchr(p, '\n');
        p = e ? e + 1 : p + strlen(p);
    }
    for (int k = base + 1; any && k <= SKIP_DEFAULTS_VERSION; k++) {
        const char *block = DEFAULT_SKIP_ADDED[k - 1];
        for (const char *p = block; *p;) {
            const char *e = strchr(p, '\n');
            size_t n = e ? (size_t)(e - p) : strlen(p);
            int note = n && *p == '#';
            if (n && !skip_has_line(list, p, n) && len + n + 2 < SKIP_MAX) {
                if (len && list[len - 1] != '\n') list[len++] = '\n';
                memcpy(list + len, p, n);
                len += n;
                list[len++] = '\n';
                list[len] = '\0';
                if (!note) added++;
            }
            if (!e) break;
            p = e + 1;
        }
    }
    snprintf(v, sizeof(v), "%d", SKIP_DEFAULTS_VERSION);
    if ((added && bd_setting_set(cat, "skip_list", list) != 0) || bd_setting_set(cat, "skip_list_defaults", v) != 0) added = 0;
    free(list);
    cat->skip_defaults_added += added;
    return 1;
}

int bd_skip_list_new_defaults(bd_catalog *cat)
{
    int n = cat ? cat->skip_defaults_added : 0;
    if (cat) cat->skip_defaults_added = 0;
    return n;
}

char *bd_skip_list_get(bd_catalog *cat)
{
    char *buf = malloc(SKIP_MAX);
    if (!buf) return NULL;
    if (!bd_setting_get(cat, "skip_list", buf, SKIP_MAX)) snprintf(buf, SKIP_MAX, "%s", DEFAULT_SKIP);
    return buf;
}

char *bd_source_skip_get(bd_catalog *cat, int64_t source_id)
{
    char key[48];
    snprintf(key, sizeof(key), "skip_list.%lld", (long long)source_id);
    char *buf = malloc(SKIP_MAX);
    if (!buf) return NULL;
    if (!bd_setting_get(cat, key, buf, SKIP_MAX)) buf[0] = '\0';
    return buf;
}

/* As BRODALF itself writes it. */
static bd_status own_put(bd_catalog *cat, int64_t source_id, const char *patterns)
{
    char key[48];
    snprintf(key, sizeof(key), "skip_list.%lld", (long long)source_id);
    if (!patterns || !*patterns) {
        sqlite3_stmt *d;
        if (sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key=?", -1, &d, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "clear the folder's skip list");
        sqlite3_bind_text(d, 1, key, -1, SQLITE_STATIC);
        sqlite3_step(d);
        sqlite3_finalize(d);
        return BD_OK;
    }
    if (strlen(patterns) >= SKIP_MAX) return skip_too_long(cat, patterns);
    return bd_setting_set(cat, key, patterns) == 0 ? BD_OK : bd_fail_db(cat, "save the folder's skip list");
}

bd_status bd_leave_out(bd_catalog *cat, int64_t node_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT source_id, rel_path, is_dir FROM nodes WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "find the file to leave out");
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) != SQLITE_ROW) {
        sqlite3_finalize(q);
        return bd_fail(cat, BD_ERR_NOT_FOUND, "no such file in the catalog");
    }
    int64_t source_id = sqlite3_column_int64(q, 0);
    const char *rel = (const char *)sqlite3_column_text(q, 1);
    int is_dir = sqlite3_column_int(q, 2);
    size_t rl = rel ? strlen(rel) : 0;
    /* A name that ends in a space keeps it: the line goes in quotes (U227). */
    const char *qt = rl && (rel[rl - 1] == ' ' || rel[rl - 1] == '\t') ? "\"" : "";
    char *line = bd_sprintf("%s/%s%s%s", qt, rel ? rel : "", is_dir ? "/" : "", qt);
    char *key = bd_strdup(rel ? rel : "");
    sqlite3_finalize(q);
    char *list = bd_source_skip_get(cat, source_id);
    bd_status s = BD_OK;
    if (!line || !list || !key) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    else if (bd_skip_match(list, key, is_dir)) s = BD_OK; /* left out already */
    else {
        size_t len = strlen(list);
        char *more = bd_sprintf("%s%s%s\n", list, len && list[len - 1] != '\n' ? "\n" : "", line);
        s = more ? bd_source_skip_set(cat, source_id, more) : bd_fail(cat, BD_ERR_NOMEM, "out of memory");
        free(more);
    }
    free(line);
    free(key);
    free(list);
    return s;
}

/* The lines of list that leave rel (or a folder it is in) out, each
 * followed by '\n', added to *out (*out_len long); and, when keep is not
 * NULL, list without them. 0, or -1 when out of memory. */
static int skip_lines_for(const char *list, const char *rel, int is_dir, char **out, size_t *out_len, char **keep)
{
    size_t n = strlen(list), kl = 0;
    if (keep && !(*keep = malloc(n + 2))) return -1;
    for (const char *p = list; *p;) {
        const char *end = p;
        while (*end && *end != '\n') end++;
        size_t len = (size_t)(end - p);
        char *line = malloc(len + 1);
        if (!line) return -1;
        memcpy(line, p, len);
        line[len] = '\0';
        if (bd_skip_match(line, rel, is_dir)) {
            char *more = realloc(*out, *out_len + len + 2);
            if (!more) { free(line); return -1; }
            *out = more;
            memcpy(*out + *out_len, line, len);
            *out_len += len;
            (*out)[(*out_len)++] = '\n';
            (*out)[*out_len] = '\0';
        } else if (keep) {
            memcpy(*keep + kl, p, len);
            kl += len;
            if (*end) (*keep)[kl++] = '\n';
        }
        free(line);
        p = *end ? end + 1 : end;
    }
    if (keep) (*keep)[kl] = '\0';
    return 0;
}

static bd_status list_by_person(bd_catalog *cat, int64_t src, const char *patterns);

/* The node's root, path and kind; 0 if not found. */
static int node_place(bd_catalog *cat, int64_t node_id, int64_t *source_id, char **rel, int *is_dir)
{
    sqlite3_stmt *q;
    int found = 0;
    *rel = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT source_id, rel_path, is_dir FROM nodes WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        *source_id = sqlite3_column_int64(q, 0);
        *rel = bd_strdup((const char *)sqlite3_column_text(q, 1));
        *is_dir = sqlite3_column_int(q, 2);
        found = *rel != NULL;
    }
    sqlite3_finalize(q);
    return found;
}

char *bd_skip_rules_for(bd_catalog *cat, int64_t node_id)
{
    int64_t source_id = 0;
    int is_dir = 0;
    char *rel = NULL;
    if (!node_place(cat, node_id, &source_id, &rel, &is_dir)) return NULL;
    char *all = bd_skip_list_get(cat), *own = bd_source_skip_get(cat, source_id), *out = bd_strdup("");
    size_t len = 0;
    if (!all || !own || !out || skip_lines_for(own, rel, is_dir, &out, &len, NULL) != 0 ||
        skip_lines_for(all, rel, is_dir, &out, &len, NULL) != 0) {
        free(out);
        out = NULL;
    }
    free(all);
    free(own);
    free(rel);
    return out;
}

bd_status bd_skip_rules_remove(bd_catalog *cat, int64_t node_id)
{
    int64_t source_id = 0;
    int is_dir = 0;
    char *rel = NULL;
    if (!node_place(cat, node_id, &source_id, &rel, &is_dir)) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such file in the catalog");
    char *all = bd_skip_list_get(cat), *own = bd_source_skip_get(cat, source_id), *found = bd_strdup("");
    char *all_kept = NULL, *own_kept = NULL;
    size_t len = 0, own_len;
    bd_status s = BD_OK;
    if (!all || !own || !found || skip_lines_for(own, rel, is_dir, &found, &len, &own_kept) != 0 ||
        ((own_len = len), skip_lines_for(all, rel, is_dir, &found, &len, &all_kept) != 0))
        s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    else if (len == 0)
        s = BD_OK; /* no rule leaves it out now: the next scan backs it up */
    else {
        bd_skip_told_forget(cat);
        if (own_len) s = list_by_person(cat, source_id, own_kept);
        if (s == BD_OK && len > own_len) s = list_by_person(cat, 0, all_kept);
    }
    free(all);
    free(own);
    free(found);
    free(all_kept);
    free(own_kept);
    free(rel);
    return s;
}

bd_status bd_source_set_active(bd_catalog *cat, int64_t source_id, int active)
{
    sqlite3_stmt *u;
    if (active) {
        /* Started again, it must not overlap a root added while it was stopped. */
        char *path = NULL;
        if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=?", -1, &u, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "change the backup root");
        sqlite3_bind_int64(u, 1, source_id);
        if (sqlite3_step(u) == SQLITE_ROW) path = bd_strdup((const char *)sqlite3_column_text(u, 0));
        sqlite3_finalize(u);
        if (path) {
            int64_t same = 0;
            bd_status s = bd_root_check(cat, path, source_id, 1, &same);
            free(path);
            if (s != BD_OK) return s;
        }
    }
    if (sqlite3_prepare_v2(cat->db, "UPDATE sources SET active=? WHERE id=?", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "change the backup root");
    sqlite3_bind_int(u, 1, active ? 1 : 0);
    sqlite3_bind_int64(u, 2, source_id);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "change the backup root");
    if (sqlite3_changes(cat->db) == 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such backup root");
    return BD_OK;
}

static bd_status all_put(bd_catalog *cat, const char *patterns)
{
    cat->skip_defaults_added = 0; /* the user's own list from now on */
    if (!patterns) {
        sqlite3_stmt *d;
        if (sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key IN ('skip_list','skip_list_defaults')", -1, &d, NULL) !=
            SQLITE_OK)
            return bd_fail_db(cat, "reset the skip list");
        sqlite3_step(d);
        sqlite3_finalize(d);
        return BD_OK;
    }
    if (strlen(patterns) >= SKIP_MAX) return skip_too_long(cat, patterns);
    /* Saved from the list as it is now, with every line BRODALF adds by
     * default so far (bd_skip_list_upgrade). */
    char v[16];
    snprintf(v, sizeof(v), "%d", SKIP_DEFAULTS_VERSION);
    int txn = bd_txn_begin(cat);
    int ok = bd_setting_set(cat, "skip_list", patterns) == 0 && bd_setting_set(cat, "skip_list_defaults", v) == 0;
    bd_status s = ok ? BD_OK : bd_fail_db(cat, "save the skip list");
    if (bd_txn_end(cat, txn, ok) != 0 && ok) s = bd_fail_db(cat, "save the skip list");
    return s;
}

/* under: for a line "/Folder/ ** /name" (written without the spaces), the
 * folder (its pattern) the name rule pat is kept to, at any depth in it;
 * NULL for other lines. */
typedef struct {
    char *pat, *under;
    int dir_only, whole_path;
    /* What pat begins and ends with, in lower case; 0 where that is a
     * wildcard: tells most names apart at once. */
    char head, tail;
    const char *line; /* the line as it is in the list, line_len long (in skip_list.text) */
    size_t line_len;
} skip_rule;
typedef struct { skip_rule *rules; int n; char *text; } skip_list;

static void skip_free(skip_list *l)
{
    for (int i = 0; i < l->n; i++) {
        free(l->rules[i].pat);
        free(l->rules[i].under);
    }
    free(l->rules);
    free(l->text);
    l->rules = NULL;
    l->text = NULL;
    l->n = 0;
}

static int lower_c(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* 1 if s has a byte beyond ASCII. */
static int has_high(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s >= 0x80) return 1;
    return 0;
}

static void skip_parse(const char *text, skip_list *l)
{
    l->rules = NULL;
    l->n = 0;
    l->text = bd_strdup(text ? text : "");
    for (const char *p = l->text ? l->text : ""; *p;) {
        const char *end = p;
        while (*end && *end != '\n') end++;
        const char *a = p, *b = end;
        int quoted;
        skip_line_text(&a, &b, &quoted);
        p = *end ? end + 1 : end;
        if (a == b || (*a == '#' && !quoted)) continue;
        skip_rule r = {0};
        r.line = quoted ? a - 1 : a;
        r.line_len = (size_t)(b - a) + (quoted ? 2 : 0);
        int anchored = *a == '/' || *a == '\\'; /* a path from the top of the root */
        size_t n = (size_t)(b - a);
        r.pat = malloc(n + 1);
        if (!r.pat) continue;
        memcpy(r.pat, a, n);
        r.pat[n] = '\0';
        for (char *c = r.pat; *c; c++) if (*c == '\\') *c = '/';
        if (n > 1 && r.pat[n - 1] == '/') { r.dir_only = 1; r.pat[--n] = '\0'; }
        while (r.pat[0] == '/') memmove(r.pat, r.pat + 1, strlen(r.pat));
        r.whole_path = anchored || strchr(r.pat, '/') != NULL;
        if (!r.pat[0]) { free(r.pat); continue; }
        /* Letters beyond ASCII ignore case as the file system's names do
         * (bd_fold_case): the pattern is folded here, a name when matched. */
        if (has_high(r.pat)) {
            char *f = bd_fold_case(r.pat);
            if (f) { free(r.pat); r.pat = f; }
            /* Accents typed either way (NFC, NFD) match a name written
             * either way (critique 0.23.0, U51). */
            f = bd_nfd(r.pat);
            if (f) { free(r.pat); r.pat = f; }
        }
        /* "Folder/ ** /name" (written without the spaces): the name anywhere
         * in the folder, as add --take-in keeps a taken-in root's name rule
         * (critique 0.25.0, 19). "** /name" alone is the name anywhere in the
         * root. The name's * and ? stay inside the name. */
        if (r.whole_path) {
            char *at = strncmp(r.pat, "**/", 3) == 0 ? r.pat : NULL;
            for (char *s = strstr(r.pat, "/**/"); s; s = strstr(s + 1, "/**/")) at = s;
            const char *name = at ? (at == r.pat ? at + 3 : at + 4) : NULL;
            if (name && *name && !strchr(name, '/')) {
                r.under = at == r.pat ? bd_strdup("") : bd_sprintf("%.*s", (int)(at - r.pat), r.pat);
                char *nm = bd_strdup(name);
                if (!r.under || !nm) { free(r.under); free(nm); free(r.pat); continue; }
                free(r.pat);
                r.pat = nm;
                r.whole_path = 0;
            }
        }
        r.head = strchr("*?", r.pat[0]) ? 0 : (char)lower_c((unsigned char)r.pat[0]);
        size_t pl = strlen(r.pat);
        r.tail = strchr("*?", r.pat[pl - 1]) ? 0 : (char)lower_c((unsigned char)r.pat[pl - 1]);
        skip_rule *nr = realloc(l->rules, sizeof(skip_rule) * (size_t)(l->n + 1));
        if (!nr) { free(r.pat); continue; }
        l->rules = nr;
        l->rules[l->n++] = r;
    }
}

int bd_skip_line_empty(const char *line)
{
    skip_list l;
    skip_parse(line, &l);
    int none = l.n == 0;
    skip_free(&l);
    const char *a = line ? line : "";
    while (*a == ' ' || *a == '\t') a++;
    return none && *a != '#';
}

/* The code point s starts with if it is a combining mark or the vowel or
 * last letter of a Hangul syllable, written decomposed (bd_nfd); else 0. */
static unsigned joining_cp(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    unsigned cp;
    if (p[0] >= 0xC2 && p[0] < 0xE0 && (p[1] & 0xC0) == 0x80) cp = ((unsigned)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    else if (p[0] >= 0xE0 && p[0] < 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80)
        cp = ((unsigned)(p[0] & 0x0F) << 12) | ((unsigned)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    else return 0;
    return bd_combining_class(cp) || (cp >= 0x1160 && cp <= 0x11FF) ? cp : 0;
}

/* The character after the one s starts (UTF-8), with the combining marks
 * after it, so that ? takes an accented letter or a Hangul syllable whole
 * however it is written (bd_nfd). */
static const char *next_char(const char *s)
{
    s++;
    while ((*s & 0xC0) == 0x80) s++;
    for (unsigned cp; (cp = joining_cp(s)) != 0;) s += cp < 0x800 ? 2 : 3;
    return s;
}

/* * and ? wildcards, ignoring ASCII case (and other case where both were
 * folded); ? is one character, not one byte. */
static int glob_match(const char *p, const char *s)
{
    const char *star = NULL, *mark = NULL;
    while (*s) {
        if (*p == '*') { star = p++; mark = s; continue; }
        if (*p == '?') { p++; s = next_char(s); continue; }
        if (*p && lower_c((unsigned char)*p) == lower_c((unsigned char)*s)) { p++; s++; continue; }
        if (star) { p = star + 1; s = mark = next_char(mark); continue; }
        return 0;
    }
    while (*p == '*') p++;
    return *p == '\0';
}

/* rel as patterns are matched against it: folded when it has letters
 * beyond ASCII (*fold gets the copy to free), else rel itself. */
static const char *skip_key(const char *rel, char **fold)
{
    *fold = NULL;
    if (!has_high(rel)) return rel;
    char *f = bd_fold_case(rel);
    *fold = f ? bd_nfd(f) : NULL;
    free(f);
    return *fold ? *fold : rel;
}

static int skip_rule_for(const skip_list *l, const char *key, int is_dir);

/* key: from skip_key. */
static int skip_one_key(const skip_list *l, const char *key, int is_dir)
{
    return skip_rule_for(l, key, is_dir) >= 0;
}

/* The first rule that leaves key itself out; -1 when none does. */
static int skip_rule_for(const skip_list *l, const char *key, int is_dir)
{
    if (!l->n) return -1;
    const char *name = key, *end = key;
    for (; *end; end++)
        if (*end == '/') name = end + 1;
    char tail = end > key ? (char)lower_c((unsigned char)end[-1]) : '\0';
    char head[2] = {(char)lower_c((unsigned char)*name), (char)lower_c((unsigned char)*key)};
    for (int i = 0; i < l->n; i++) {
        const skip_rule *r = &l->rules[i];
        if (r->dir_only && !is_dir) continue;
        if ((r->tail && r->tail != tail) || (r->head && r->head != head[r->whole_path])) continue;
        if (r->under) {
            /* The name, in the folder or any folder inside it. */
            if (!glob_match(r->pat, name)) continue;
            if (!*r->under) return i;
            if (name == key) continue;
            size_t dl = (size_t)(name - 1 - key);
            char *dir = malloc(dl + 1);
            if (!dir) continue;
            memcpy(dir, key, dl);
            dir[dl] = '\0';
            int in = 0;
            for (char *slash = NULL; !in;) {
                in = glob_match(r->under, dir);
                if (in || !(slash = strrchr(dir, '/'))) break;
                *slash = '\0';
            }
            free(dir);
            if (in) return i;
            continue;
        }
        if (glob_match(r->pat, r->whole_path ? key : name)) return i;
    }
    return -1;
}

/* The item itself, or any folder it is in. */
static int skip_any(const skip_list *l, const char *rel, int is_dir)
{
    if (!l->n) return 0;
    char *fold;
    const char *key = skip_key(rel, &fold);
    if (skip_one_key(l, key, is_dir)) { free(fold); return 1; }
    char *dir = bd_strdup(key);
    free(fold);
    int hit = 0;
    for (char *slash = dir ? strrchr(dir, '/') : NULL; slash && !hit; slash = strrchr(dir, '/')) {
        *slash = '\0';
        hit = skip_one_key(l, dir, 1);
    }
    free(dir);
    return hit;
}

int bd_skip_match(const char *patterns, const char *rel_path, int is_dir)
{
    skip_list l;
    skip_parse(patterns, &l);
    char *rel = bd_strdup(rel_path ? rel_path : "");
    if (rel) for (char *c = rel; *c; c++) if (*c == '\\') *c = '/';
    int hit = rel ? skip_any(&l, rel, is_dir) : 0;
    free(rel);
    skip_free(&l);
    return hit;
}

/* The line names one path, with no wildcard: /Secret/, Docs/key.txt. */
static int names_path(const char *line)
{
    const char *p = *line == '"' ? line + 1 : line;
    const char *slash = strpbrk(p, "/\\");
    if (!slash || strpbrk(p, "*?")) return 0;
    size_t n = strlen(p);
    if (n && p[n - 1] == '"') n--;
    return p[0] == '/' || p[0] == '\\' || (size_t)(slash - p) + 1 < n; /* not a name alone, as in Private/ */
}

static int on_disk(const char *root, const char *rel, int dir_only);

/* ---- Lines BRODALF added itself ----------------------------------------------
 *
 * What a line leaves out stays left out when it is renamed: a line for its
 * new name goes on its root's own list (follow_renamed_out). That one stands
 * for the line it came from, which may be on the other list, and goes with it
 * when the person takes that off, or the folder would be left out for good by
 * a line they never wrote. The setting skip_followed.<root> has them, one on a
 * line, its parts with FOLLOWED_SEP between them: the line as it is on the
 * list; the list its origin is on ('a' every root's, 'o' the root's own, '?'
 * not known); the origin; and what that left out first, in the root. A line
 * renamed again keeps its origin. One the person writes too is theirs. */
#define FOLLOWED_SEP '\x1f'

typedef struct { char *line, *from, *place; char own; int is_dir; } followed;
typedef struct { followed *v; size_t n; int changed; } followed_list;

static void followed_key(char key[48], int64_t src)
{
    snprintf(key, 48, "skip_followed.%lld", (long long)src);
}

static void followed_clear(followed *f)
{
    free(f->line);
    free(f->from);
    free(f->place);
    memset(f, 0, sizeof(*f));
}

static void followed_free(followed_list *l)
{
    for (size_t i = 0; i < l->n; i++) followed_clear(&l->v[i]);
    free(l->v);
    memset(l, 0, sizeof(*l));
}

static void followed_drop(followed_list *l, size_t at)
{
    followed_clear(&l->v[at]);
    memmove(&l->v[at], &l->v[at + 1], (l->n - at - 1) * sizeof(*l->v));
    l->n--;
    l->changed = 1;
}

static followed *followed_of(followed_list *l, const char *line)
{
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->v[i].line, line) == 0) return &l->v[i];
    return NULL;
}

static int followed_add(followed_list *l, const char *line, char own, const char *from, const char *place, int is_dir)
{
    if (followed_of(l, line)) return 0;
    followed *v = realloc(l->v, (l->n + 1) * sizeof(*v));
    if (!v) return -1;
    l->v = v;
    followed f = {bd_strdup(line), bd_strdup(from), bd_strdup(place), own, is_dir};
    if (!f.line || !f.from || !f.place) {
        followed_clear(&f);
        return -1;
    }
    l->v[l->n++] = f;
    l->changed = 1;
    return 0;
}

static void followed_read(bd_catalog *cat, int64_t src, followed_list *l)
{
    char key[48];
    sqlite3_stmt *q;
    memset(l, 0, sizeof(*l));
    followed_key(key, src);
    if (sqlite3_prepare_v2(cat->db, "SELECT value FROM settings WHERE key=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
    char *all = sqlite3_step(q) == SQLITE_ROW ? bd_strdup((const char *)sqlite3_column_text(q, 0)) : NULL;
    sqlite3_finalize(q);
    for (char *p = all; p && *p;) {
        char *end = strchr(p, '\n'), *part[5] = {p, NULL, NULL, NULL, NULL};
        if (end) *end = '\0';
        for (int i = 1; i < 5 && (part[i] = strchr(part[i - 1], FOLLOWED_SEP)) != NULL; i++) *part[i]++ = '\0';
        if (part[4]) followed_add(l, part[0], *part[1], part[2], part[3], *part[4] == '1');
        p = end ? end + 1 : NULL;
    }
    free(all);
    l->changed = 0;
}

/* 0, or -1. */
static int followed_write(bd_catalog *cat, int64_t src, followed_list *l)
{
    char key[48];
    if (!l->changed) return 0;
    followed_key(key, src);
    l->changed = 0;
    size_t len = 1;
    for (size_t i = 0; i < l->n; i++) len += strlen(l->v[i].line) + strlen(l->v[i].from) + strlen(l->v[i].place) + 8;
    char *all = malloc(len);
    if (!all) return -1;
    size_t n = 0;
    all[0] = '\0';
    for (size_t i = 0; i < l->n; i++) {
        const followed *f = &l->v[i];
        n += (size_t)snprintf(all + n, len - n, "%s%c%c%c%s%c%s%c%d\n", f->line, FOLLOWED_SEP, f->own, FOLLOWED_SEP, f->from, FOLLOWED_SEP, f->place, FOLLOWED_SEP, f->is_dir != 0);
    }
    int rc = n ? bd_setting_set(cat, key, all) : bd_setting_del(cat, key);
    free(all);
    return rc;
}

/* The line was on the root's own list and now is another. */
static void followed_renamed(followed_list *l, const char *was, const char *now)
{
    for (size_t i = 0; i < l->n; i++) {
        followed *f = &l->v[i];
        char **part[2] = {strcmp(f->line, was) == 0 ? &f->line : NULL, f->own == 'o' && strcmp(f->from, was) == 0 ? &f->from : NULL};
        for (int k = 0; k < 2; k++) {
            char *s = part[k] ? bd_strdup(now) : NULL;
            if (!s) continue;
            free(*part[k]);
            *part[k] = s;
            l->changed = 1;
        }
    }
}

/* The path that a line which names one leaves out (malloc'd); NULL for any
 * other line. */
static char *line_path(const char *line, int *is_dir)
{
    skip_list l;
    char *path = NULL;
    if (!names_path(line)) return NULL;
    skip_parse(line, &l);
    if (l.n == 1 && l.rules[0].whole_path) { /* as it is written: a rule's pattern is folded */
        const char *a = l.rules[0].line, *b = a + l.rules[0].line_len;
        int quoted;
        skip_line_text(&a, &b, &quoted);
        while (a < b && (*a == '/' || *a == '\\')) a++;
        while (b > a && (b[-1] == '/' || b[-1] == '\\')) b--;
        path = bd_sprintf("%.*s", (int)(b - a), a);
        for (char *c = path; c && *c; c++) if (*c == '\\') *c = '/';
        *is_dir = l.rules[0].dir_only;
    }
    skip_free(&l);
    return path;
}

/* The line of list that leaves out rel, or a folder it is in (malloc'd); NULL: none. */
static char *line_leaving_out(const char *list, const char *rel, int is_dir)
{
    skip_list l;
    char *fold, *line = NULL;
    skip_parse(list, &l);
    char *key = bd_strdup(skip_key(rel, &fold));
    free(fold);
    for (int dir = is_dir; key && *key && !line; dir = 1) {
        int i = skip_rule_for(&l, key, dir);
        if (i >= 0) line = bd_sprintf("%.*s", (int)l.rules[i].line_len, l.rules[i].line);
        char *slash = strrchr(key, '/');
        if (!slash) break;
        *slash = '\0';
    }
    free(key);
    skip_free(&l);
    return line;
}

int bd_left_out_why_get(bd_catalog *cat, int64_t source_id, const char *rel_path, int is_dir, bd_left_out_why *out)
{
    char *own = bd_source_skip_get(cat, source_id), *all = bd_skip_list_get(cat);
    memset(out, 0, sizeof(*out));
    if (own && *own) out->own = (out->line = line_leaving_out(own, rel_path, is_dir)) != NULL;
    if (all && !out->line) out->line = line_leaving_out(all, rel_path, is_dir);
    if (out->own) {
        followed_list l;
        followed_read(cat, source_id, &l);
        const followed *f = followed_of(&l, out->line);
        if (f && f->own != '?') out->from = bd_strdup(f->from);
        followed_free(&l);
    }
    if (!out->from) out->from = bd_strdup("");
    free(own);
    free(all);
    if (out->line && out->from) return 1;
    bd_left_out_why_free(out);
    return 0;
}

void bd_left_out_why_free(bd_left_out_why *w)
{
    free(w->line);
    free(w->from);
    memset(w, 0, sizeof(*w));
}

/* list without the line, wherever it is on it (malloc'd). */
static char *list_without(const char *list, const char *line)
{
    char *out = malloc(strlen(list) + 1);
    size_t n = 0;
    if (!out) return NULL;
    for (const char *p = list; *p;) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) + 1 : strlen(p);
        const char *a = p, *b = p + len - (e != NULL);
        while (a < b && (*a == ' ' || *a == '\t')) a++;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t' || b[-1] == '\r')) b--;
        if ((size_t)(b - a) != strlen(line) || memcmp(a, line, (size_t)(b - a)) != 0) {
            memcpy(out + n, p, len);
            n += len;
        }
        p += len;
    }
    out[n] = '\0';
    return out;
}

static int list_times(const char *list, const char *line)
{
    int n = 0;
    for (const char *p = list; p && *p; p = strchr(p, '\n'), p += p != NULL) {
        const char *e = strchr(p, '\n');
        char *one = bd_sprintf("%.*s", (int)(e ? (size_t)(e - p) : strlen(p)), p);
        n += one && one[strspn(one, " \t\r")] && skip_has_line(one, line, strlen(line));
        free(one);
        if (!e) break;
    }
    return n;
}

/* 1 when a pattern of was is not on now any more. */
static int list_lost_one(const char *was, const char *now)
{
    skip_list l;
    int lost = 0;
    skip_parse(was, &l);
    for (int i = 0; i < l.n && !lost; i++) lost = !skip_has_line(now, l.rules[i].line, l.rules[i].line_len);
    skip_free(&l);
    return lost;
}

struct bd_skip_told_list {
    struct { int64_t src; char *root, *rel, *line, *from; int is_dir, went, own; } *v;
    int n;
};

void bd_skip_told_forget(bd_catalog *cat)
{
    struct bd_skip_told_list *t = cat->skip_told;
    if (!t) return;
    for (int i = 0; i < t->n; i++) {
        free(t->v[i].root);
        free(t->v[i].rel);
        free(t->v[i].line);
        free(t->v[i].from);
    }
    free(t->v);
    free(t);
    cat->skip_told = NULL;
}

static void told_add(bd_catalog *cat, int64_t src, const char *root, const char *rel, int is_dir, const char *line, const char *from, int went)
{
    struct bd_skip_told_list *t = cat->skip_told;
    if (!t && !(t = cat->skip_told = calloc(1, sizeof(*t)))) return;
    void *v = realloc(t->v, (size_t)(t->n + 1) * sizeof(*t->v));
    if (!v) return;
    t->v = v;
    memset(&t->v[t->n], 0, sizeof(*t->v));
    t->v[t->n].src = src;
    t->v[t->n].root = bd_strdup(root);
    t->v[t->n].rel = bd_strdup(rel);
    t->v[t->n].line = bd_strdup(line);
    t->v[t->n].from = bd_strdup(from);
    t->v[t->n].is_dir = is_dir;
    t->v[t->n].own = 1;
    t->v[t->n++].went = went;
}

int bd_skip_list_told(bd_catalog *cat, bd_skip_told_fn fn, void *ctx)
{
    const struct bd_skip_told_list *t = cat->skip_told;
    for (int i = 0; t && fn && i < t->n; i++) {
        bd_skip_told w = {t->v[i].src, t->v[i].root ? t->v[i].root : "", t->v[i].rel ? t->v[i].rel : "", t->v[i].is_dir,
                          t->v[i].line ? t->v[i].line : "", t->v[i].from ? t->v[i].from : "", t->v[i].went, t->v[i].own};
        if (fn(ctx, &w)) break;
    }
    return t ? t->n : 0;
}

/* A line that went leaves nothing out any more, but another may: what that
 * one leaves out under its new name is told of as still left out. */
static void told_other_lines(bd_catalog *cat, int64_t src, const char *path, const char *mine, const char *all)
{
    struct bd_skip_told_list *t = cat->skip_told;
    int n = 0;
    for (int i = 0; t && i < t->n; i++) {
        int own = 1, drop = 0;
        char *line = NULL;
        if (t->v[i].src == src && t->v[i].went && t->v[i].rel && !(line = line_leaving_out(mine, t->v[i].rel, t->v[i].is_dir))) {
            own = 0;
            line = line_leaving_out(all, t->v[i].rel, t->v[i].is_dir);
        }
        if (line) {
            free(t->v[i].line);
            free(t->v[i].from);
            t->v[i].line = line;
            t->v[i].from = NULL;
            t->v[i].went = 0;
            t->v[i].own = own;
            if ((drop = !on_disk(path, t->v[i].rel, t->v[i].is_dir)) != 0) {
                free(line);
                free(t->v[i].root);
                free(t->v[i].rel);
            }
        }
        if (!drop) t->v[n++] = t->v[i];
    }
    if (t) t->n = n;
}

/* The person changed a list from was to now: the one of every root, or this
 * root's (own). The lines that followed from one they took off go too, unless
 * another line leaves out what that one did; and one that stays, whatever it
 * came from, is told of (bd_skip_list_told). 0, or -1. */
static int followed_settle(bd_catalog *cat, int64_t src, const char *root, const char *path, int own, const char *was, const char *now)
{
    followed_list l;
    followed_read(cat, src, &l);
    if (!l.n) return 0;
    char *all = bd_skip_list_get(cat), *mine = bd_source_skip_get(cat, src), *written = mine ? bd_strdup(mine) : NULL;
    int lost_one = list_lost_one(was, now), changed = 0, bad = !all || !mine || !written;
    for (size_t i = 0; !bad && i < l.n; i++) { /* the lines the person has left */
        char *less = list_without(written, l.v[i].line);
        free(written);
        if (!(written = less)) bad = 1;
    }
    for (size_t i = 0; !bad && i < l.n;) {
        followed *f = &l.v[i];
        int times = list_times(mine, f->line);
        if (!times || times > 1) { /* taken off, or written by the person too */
            followed_drop(&l, i);
            continue;
        }
        const char *its = f->own == 'a' ? all : f->own == 'o' ? mine : "";
        int known = f->own != '?' && *f->from && skip_has_line(its, f->from, strlen(f->from));
        int off = !known && f->own == (own ? 'o' : 'a') && skip_has_line(was, f->from, strlen(f->from));
        if (known || (!off && (own || !lost_one))) { i++; continue; }
        int is_dir = f->is_dir, there = 0;
        char *rel = line_path(f->line, &is_dir), *from = NULL;
        char other = 'o';
        if (off && *f->place && !(from = line_leaving_out(written, f->place, f->is_dir))) {
            other = 'a';
            from = line_leaving_out(all, f->place, f->is_dir);
        }
        if (rel) there = on_disk(path, rel, is_dir);
        if (off && !from) {
            char *less = list_without(mine, f->line);
            if (!less) bad = 1;
            else {
                if (rel) told_add(cat, src, root, rel, is_dir, f->line, f->from, 1);
                free(mine);
                mine = less;
                changed = 1;
                followed_drop(&l, i);
            }
        } else {
            if (there) told_add(cat, src, root, rel, is_dir, f->line, from ? from : "", 0);
            if (from) {
                free(f->from);
                f->from = from;
                from = NULL;
                f->own = other;
                l.changed = 1;
            }
            i++;
        }
        free(from);
        free(rel);
    }
    if (!bad && changed) {
        told_other_lines(cat, src, path, mine, all);
        bad = own_put(cat, src, mine) != BD_OK;
    }
    if (!bad) bad = followed_write(cat, src, &l) != 0;
    free(all);
    free(mine);
    free(written);
    followed_free(&l);
    return bad ? -1 : 0;
}

/* The root from is part of the root into now, at rel in it (skip_moved). */
static int followed_moved_into(bd_catalog *cat, int64_t from, int64_t into, const char *rel)
{
    followed_list l, to;
    int bad = 0;
    followed_read(cat, from, &l);
    followed_read(cat, into, &to);
    for (size_t i = 0; !bad && i < l.n; i++) {
        const followed *f = &l.v[i];
        char *line = skip_moved(f->line, rel), *own = f->own == 'o' ? skip_moved(f->from, rel) : bd_strdup(f->from);
        char *place = *f->place ? bd_sprintf("%s/%s", rel, f->place) : bd_strdup("");
        if (line) line[strcspn(line, "\n")] = '\0';
        if (own) own[strcspn(own, "\n")] = '\0';
        bad = !line || !own || !place || followed_add(&to, line, f->own, own, place, f->is_dir) != 0;
        free(line);
        free(own);
        free(place);
    }
    if (!bad) bad = followed_write(cat, into, &to) != 0;
    followed_free(&l);
    followed_free(&to);
    return bad ? -1 : 0;
}

typedef struct { int64_t id; char *name, *path; } root_row;

/* The backup roots (src 0: all), stopped ones too; malloc'd. */
static root_row *root_rows(bd_catalog *cat, int64_t src, size_t *n)
{
    sqlite3_stmt *q;
    root_row *v = NULL;
    *n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, name, path FROM sources WHERE ?1=0 OR id=?1 ORDER BY name COLLATE NOCASE", -1, &q, NULL) != SQLITE_OK) return NULL;
    sqlite3_bind_int64(q, 1, src);
    while (bd_row(cat, q)) {
        root_row *more = realloc(v, (*n + 1) * sizeof(*v));
        if (!more) break;
        v = more;
        v[*n].id = sqlite3_column_int64(q, 0);
        v[*n].name = bd_strdup((const char *)sqlite3_column_text(q, 1));
        v[(*n)++].path = bd_strdup((const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    return v;
}

static void root_rows_free(root_row *v, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        free(v[i].name);
        free(v[i].path);
    }
    free(v);
}

/* A list as the person wants it: root src's own, or with 0 every root's. */
static bd_status list_by_person(bd_catalog *cat, int64_t src, const char *patterns)
{
    char *was = src ? bd_source_skip_get(cat, src) : bd_skip_list_get(cat), *now = NULL;
    int txn = bd_txn_begin(cat);
    bd_status s = !was ? bd_fail(cat, BD_ERR_NOMEM, "out of memory") : txn < 0 ? bd_fail_db(cat, "save the skip list") : src ? own_put(cat, src, patterns) : all_put(cat, patterns);
    if (s == BD_OK && !(now = src ? bd_source_skip_get(cat, src) : bd_skip_list_get(cat))) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    size_t n = 0;
    root_row *v = s == BD_OK ? root_rows(cat, src, &n) : NULL;
    for (size_t i = 0; s == BD_OK && i < n; i++)
        if (followed_settle(cat, v[i].id, v[i].name ? v[i].name : "", v[i].path ? v[i].path : "", src != 0, was, now) != 0) s = bd_fail_db(cat, "save the skip list");
    root_rows_free(v, n);
    if (txn >= 0 && bd_txn_end(cat, txn, s == BD_OK) != 0 && s == BD_OK) s = bd_fail_db(cat, "save the skip list");
    if (s != BD_OK) bd_skip_told_forget(cat);
    free(was);
    free(now);
    return s;
}

bd_status bd_source_skip_set(bd_catalog *cat, int64_t source_id, const char *patterns)
{
    bd_skip_told_forget(cat);
    return list_by_person(cat, source_id, patterns);
}

bd_status bd_skip_list_set(bd_catalog *cat, const char *patterns)
{
    bd_skip_told_forget(cat);
    return list_by_person(cat, 0, patterns);
}

void bd_source_skip_theirs(bd_catalog *cat, int64_t source_id, const char *line)
{
    followed_list l;
    followed_read(cat, source_id, &l);
    for (size_t i = 0; i < l.n; i++)
        if (skip_has_line(l.v[i].line, line, strlen(line))) {
            followed_drop(&l, i);
            break;
        }
    followed_write(cat, source_id, &l);
    followed_free(&l);
}

int bd_skip_followed_opened(bd_catalog *cat)
{
    size_t n;
    int bad = 0;
    root_row *v = root_rows(cat, 0, &n);
    for (size_t i = 0; !bad && i < n; i++) {
        char *list = bd_source_skip_get(cat, v[i].id);
        followed_list l;
        skip_list s;
        followed_read(cat, v[i].id, &l);
        skip_parse(list ? list : "", &s);
        for (int k = 0; !bad && k < s.n; k++) {
            char *line = bd_sprintf("%.*s", (int)s.rules[k].line_len, s.rules[k].line);
            const char *a = line && *line == '"' ? line + 1 : line;
            if (!line || (*a == '/' && names_path(line) && followed_add(&l, line, '?', "", "", s.rules[k].dir_only) != 0)) bad = 1;
            free(line);
        }
        if (!bad) bad = followed_write(cat, v[i].id, &l) != 0;
        skip_free(&s);
        followed_free(&l);
        free(list);
    }
    root_rows_free(v, n);
    return bad ? -1 : 0;
}

/* ---- Hashing on more than one core ---------------------------------------
 *
 * New and changed files are hashed by a few worker threads while the walk
 * goes on. Results come back in the order the walk found the files and are
 * written to the catalog by the scanning thread alone, so the catalog ends
 * up exactly as a one-file-at-a-time scan leaves it. The threads start with
 * the first file that needs hashing; a scan that finds nothing new starts
 * none.
 *
 * Files are handed over, and taken, several at a time, so that the threads
 * do not meet at the lock for each; a worker reads its small ones whole into
 * one buffer and hashes them together (bd_hashfast_many). */
#define HASH_SLOTS 1024
#define HASH_MAX_WORKERS 16
#define HASH_HAND 32    /* files handed over at a time, at most */
#define HASH_HAND_MIN 8 /* ... while a worker has nothing to do */
#define HASH_TAKE 32    /* files a worker takes at a time, at most */
#define HASH_SMALL (64 * 1024)      /* a file read whole */
#define HASH_BUF (16 * HASH_SMALL)  /* those of one taking, together */
/* How often a long scan saves what it read so far (scan_checkpoint). */
#define SAVE_EVERY_MS (5 * 60 * 1000)
/* The modified-time step of a file system that gives no change time (FAT
 * and exFAT keep modified times to 2 seconds). */
#define RACY_STEP_MS 2000
/* nodes.ctime_ns for a file read again at the next scan whatever its size
 * and times say: it was read too soon after it was last modified to be sure
 * of it (racy_after_read), or was never read as it is there. */
#define CTIME_RACY BD_CTIME_READ_AGAIN

int bd_test_scan_workers = 0;
int64_t bd_test_scan_save_every_ms = 0;
const char *bd_test_online_only = NULL;
int bd_test_no_change_time = 0;
const char *bd_test_efs = NULL;
int bd_test_efs_unreadable = 0;
const char *bd_test_in_use = NULL;
const char *bd_test_unreadable = NULL;

char *bd_test_efs_read_path(const char *path, int efs)
{
    return efs && bd_test_efs_unreadable ? bd_sprintf("%s.not-this-user", path) : NULL;
}

static int bd_rel_ends_with(const char *rel, const char *tail)
{
    size_t a = strlen(rel), b = strlen(tail);
    return a >= b && strcmp(rel + a - b, tail) == 0;
}

/* ---- Disks that keep no change time ----------------------------------------
 *
 * FAT, FAT32 and exFAT keep a file's size and modified time and nothing else
 * that would show a change: one that leaves both as they were (a tag written
 * into a photo or a song with its date kept, a container written inside) is
 * seen only by reading the file. So on such a disk each scan reads some of
 * the files again that look as they were, a share of all, those that waited
 * longest first (turns_plan), so that each has its turn within TURN_DAYS;
 * and containers and virtual disks every time (is_container). Other contents
 * are a new version like any other, and the earlier one stays: whether a
 * program did that or the disk is failing, no size and no date can tell, so
 * both are kept and the person is told which file it is (temp.same_date).
 *
 * nodes.ctime_ns says for a file with no change time when it was read last:
 * minus that time, in milliseconds (below CTIME_RACY). */
#define TURN_DAYS 30
#define TURN_MOST 4               /* no more than a quarter of all at one scan ... */
#define TURN_LEAST ((int64_t)256 << 20)  /* ... and as much as this at each: some ten seconds on a slow stick */
#define TURN_RECENT ((int64_t)64 << 20)  /* first, of what is in folders where something was changed lately */
#define TURN_OPEN ((int64_t)256 << 10)   /* what opening one file costs, in bytes read */
int64_t bd_test_turn_least = 0;

/* Read last at, for a file whose change time is not known: 0 not known. */
static int64_t read_last(int64_t ctime_ns, int had)
{
    return had && ctime_ns < CTIME_RACY ? -ctime_ns : 0;
}

/* The first bytes of files that are full of what looks like chance and are
 * no container: packed files, pictures, sound and films. */
static int packed_kind(const unsigned char *b)
{
    static const struct { int at, n; const char *s; } known[] = {
        {0, 4, "PK\x03\x04"}, {0, 3, "\x1f\x8b\x08"}, {0, 6, "7z\xbc\xaf\x27\x1c"}, {0, 4, "Rar!"}, {0, 3, "\xff\xd8\xff"}, {0, 3, "ID3"},
        {4, 4, "ftyp"}, {0, 4, "OggS"}, {0, 4, "fLaC"}, {0, 4, "RIFF"}, {0, 4, "\x89PNG"}, {0, 4, "\x1a\x45\xdf\xa3"}, {0, 3, "BZh"},
        {0, 6, "\xfd" "7zXZ\0"}, {0, 4, "\x28\xb5\x2f\xfd"}, {0, 4, "%PDF"}, {0, 4, "\0\0\x01\xba"}, {0, 4, "\0\0\x01\xb3"},
    };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
        if (memcmp(b + known[i].at, known[i].s, (size_t)known[i].n) == 0) return 1;
    return 0;
}

/* Encrypted containers and virtual disks: programs write inside them and
 * keep their size, and often their modified time too. By what is in it, as
 * its name says little: a virtual disk says what it is, and an encrypted
 * container is full of bytes of every kind from its first one, and as long
 * as whole sectors of a disk are. Few other files are both. */
#define CONTAINER_LEAST ((int64_t)128 << 10)
static int is_container(const char *root, const char *rel, int64_t size)
{
    static const char *const ends[] = {".hc", ".tc", ".vhd", ".vhdx", ".vmdk", ".vdi", ".img", ".qcow2"};
    size_t n = strlen(rel);
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
        size_t m = strlen(ends[i]), k = 0;
        if (n <= m) continue;
        for (; k < m; k++) {
            char ch = rel[n - m + k];
            if ((ch >= 'A' && ch <= 'Z' ? ch + 32 : ch) != ends[i][k]) break;
        }
        if (k == m) return 1;
    }
    if (size < CONTAINER_LEAST || size % 512) return 0;
    static const struct { int n; const char *s; } starts[] = {
        {8, "conectix"}, {8, "vhdxfile"}, {4, "KDMV"}, {4, "COWD"}, {21, "# Disk DescriptorFile"}, {4, "<<< "}, {4, "QFI\xfb"},
        {6, "LUKS\xba\xbe"}, {8, "encrcdsa"},
    };
    unsigned char b[4096];
    char *path = bd_path_join(root, rel);
    FILE *f = path ? bd_fopen(path, "rb") : NULL;
    free(path);
    int is = 0;
    if (f && fread(b, 1, sizeof(b), f) == sizeof(b)) {
        for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]) && !is; i++) is = memcmp(b, starts[i].s, (size_t)starts[i].n) == 0;
        /* A disk as it is: the mark at the end of its first sector. */
        if (!is && b[510] == 0x55 && b[511] == 0xaa) is = 1;
        if (!is && !packed_kind(b)) {
            /* Every byte as often as chance has it: 16 times here. The sum
             * is about 255 for encrypted contents, and thousands for text,
             * tables and pictures. */
            int often[256] = {0};
            int64_t sum = 0;
            for (size_t i = 0; i < sizeof(b); i++) often[b[i]]++;
            for (int i = 0; i < 256; i++) sum += (int64_t)(often[i] - 16) * (often[i] - 16);
            is = sum / 16 < 400;
        }
        /* A virtual disk of a fixed size says so at its end. */
        if (!is && bd_file_skip(f, size - 512 - (int64_t)sizeof(b)) == 0 && fread(b, 1, 8, f) == 8) is = memcmp(b, "conectix", 8) == 0;
    }
    if (f) fclose(f);
    return is;
}

typedef struct {
    /* From the walk. */
    char *path;     /* what to read (the file itself) */
    char *full;     /* the file itself */
    char *rel;
    int is_new, was_deleted; /* was_deleted 2: not deleted, a skip rule left it out */
    int bitrot;     /* unchanged by size and time: read again to find damage */
    int64_t node_id; /* 0: it has no row yet; a file new to the catalog gets it with what was read (fresh_add) */
    int64_t parent, attrs, data; /* for that row; data: data_bytes, -1 none */
    char *key;                   /* ... and rel_fold, or NULL */
    int64_t old_version, size, mtime_ns, btime_ns;
    int64_t ctime_ns, old_ctime; /* its change time now (0: not known), and as kept (had_ctime) */
    int had_ctime;
    int64_t read_ms; /* when the reading began */
    int efs; /* Windows encrypts it (EFS) */
    int test_in_use; /* bd_test_in_use: reading it fails as for a file in use */
    char expect[BD_HASH_HEX_LEN + 1]; /* with bitrot or turn: the hash on record */
    int rewritten; /* only the disk's journal says that it changed */
    int turn;       /* unchanged by size and time, on a disk that keeps no change time: read again in its turn (TURN_...) */
    bd_known_item *item; /* with turn: as had_row's */
    /* From the worker. */
    int done, rc, in_use;
    int changing; /* with bitrot or turn, its contents not those on record: it changed since the walk, or may still (still_changing) */
    int64_t hashed;
    char hash[BD_HASH_HEX_LEN + 1];
    int looks; /* BD_LOOKS_* */
} hash_job;

typedef struct {
    int workers;    /* wanted; 0 hashes on the scanning thread */
    int most;       /* as many while the scan waits for them, on a disk that reads many files at once */
    int started;    /* threads running */
    bd_thread *threads[HASH_MAX_WORKERS];
    bd_mutex *m;
    bd_cond *work, *done;
    hash_job slot[HASH_SLOTS];
    int64_t filled;    /* put in by the scan, which alone looks at it */
    int64_t submitted; /* of those, handed over */
    int64_t claimed, applied;
    int64_t ticked; /* bytes the workers read, not yet reported */
    volatile long idle; /* workers with nothing to do */
    int waiting;    /* the scan waits for a result */
    int stop;
    int low;        /* the low_priority option */
} hash_pool;

/* A file new to the catalog, read, whose row and version are still to be
 * written: many at a time (fresh_flush). */
typedef struct {
    char *rel, *key;
    int64_t id, version_id, kind;
    int64_t parent, size, mtime_ns, btime_ns, attrs, ctime_ns, data, data_size;
    int efs, had_ctime;
    char hash[BD_HASH_HEX_LEN + 1];
    int looks;
} fresh_file;
#define FRESH_MAX 2048

/* A file or folder a line of the user's left out at the last scan, found
 * under a name no line leaves out (critique 0.26.0, 9). */
typedef struct {
    char *rel, *line; /* where it is now; the line that left it out */
    char *was;        /* where it was */
    int is_dir;
    int from_own; /* the line is in this root's own list */
    int own;  /* ... and names a path */
    int again; /* something else is at the old path now: its line stays too */
    int read; /* what is in it is read all the same, for its history (drop_left_out) */
} renamed_out;

/* A file no scan could read (nodes.unread), as the scan found it. */
typedef struct {
    int64_t node_id, size, version_id; /* version_id 0: never read */
    int why;
} unread_row;

typedef struct {
    bd_catalog *cat;
    const skip_list *skip;      /* the catalog's list */
    const skip_list *own_skip;  /* this backup root's own list */
    int bitrot;
    int no_ctime; /* the root's disk keeps no change times (FAT, exFAT: one it gives says nothing sure) */
    int64_t source_id;
    const char *root;
    int64_t scan_ms; /* this scan's sources.scan_mark: no time to show */
    int64_t now_ms;  /* when it began, by the PC's clock */
    bd_scan_stats *stats;
    bd_log_fn log;
    void *log_ctx;
    sqlite3_stmt *find_node, *find_parent, *insert_node, *touch_node, *put_in, *update_file;
    sqlite3_stmt *find_version, *next_version_no, *insert_version;
    sqlite3_stmt *find_case, *rename_node, *note_new, *note_damaged, *clear_damaged, *find_hash, *find_traits;
    sqlite3_stmt *note_online, *note_link, *set_ctime, *set_traits, *clear_traits, *clear_ctime;
    sqlite3_stmt *fresh_nodes, *fresh_versions, *fresh_new;
    /* Folders now written in other letter case, in the order they were met:
     * was, is, was, is (recased_write). */
    char **recased;
    size_t n_recased, cap_recased;
    sqlite3_stmt *note_same_date;
    sqlite3_stmt *other_kind, *other_kind_fold, *note_kind;
    int have_damaged; /* damaged_files has rows: a file read again may clear one */
    /* This root's files the last scans could not read, by id (nodes.unread):
     * a file read now, or found as it was, is taken off. */
    unread_row *unread;
    size_t n_unread;
    /* Files a restore has yet to bring back here (restore_waits), and the
     * folders they are in, by id: not deleted ones. */
    int64_t *waits;
    size_t n_waits;
    sqlite3_stmt *note_unread, *clear_unread, *note_rot_unread;
    /* Left-out files and folders that were renamed or moved (left_out_items):
     * kept says what a line leaves out is kept in this scan. */
    int kept;
    int any_was; /* temp.left_out_was has rows */
    sqlite3_stmt *was_find, *kept_find, *kept_set, *kept_now;
    renamed_out *renamed;
    size_t n_renamed;
    char **failed_dirs; /* relative folders that could not be read */
    size_t failed_len, failed_cap;
    /* Paths that changed kind in this scan, a file that is a folder now or
     * a folder that is a file now (U03; note_other_kind): what the catalog
     * knew there is marked deleted, but it was not lost, so the emptied-root
     * guard does not count it. */
    char **kind_paths;
    size_t kind_len, kind_cap;
    int db_error;
    int cancelled;
    int64_t inserted_files; /* files new to the catalog in this root */
    int64_t dropped;        /* files the walk met that are left out after all (drop_left_out) */
    hash_pool *pool;
    /* What the catalog has of the root, or with only_some (the files in use
     * alone are read again) nothing: then it is asked for each file. */
    bd_known known;
    int unknown;   /* no scan went through this folder yet since it is another one (bd_behind_unknown) */
    int only_some;
    int kept_out;  /* the folder scan_item looks at is not entered */
    int64_t *seen; /* only_some: the files found as they were */
    size_t n_seen, cap_seen;
    fresh_file *fresh;
    size_t n_fresh;
    char *own_keys[16]; /* the open database and its side files, when in this root */
    int n_own_keys;
    /* only_some: the folder the last entry was in, and its node: a folder's
     * entries come together, so it is looked up once per folder.
     * Forgotten when a folder's node is added or renamed. */
    char *parent_dir;
    int64_t parent_id;
    /* Saving part way (scan_checkpoint). */
    const char *stop_key;      /* the setting a stopped scan leaves */
    int64_t seen_before;       /* stats->files_seen when this root began */
    int64_t save_every, last_save_ms;
    int64_t changes_then;      /* sqlite3_total_changes when the root's rows had been read */
    unsigned until_look;       /* entries until the clock is looked at again */
    int checkpointed;          /* saved part way: stop_key is set */
    /* The files of the root's disk whose contents were written over since
     * its last whole scan, by the disk's journal (bd_journal_rewritten). */
    uint64_t volume, (*rewritten)[2];
    size_t n_rewritten;
    int journal_was, journal_is; /* bd_source_journal, before this scan and after it */
    int said_rewritten; /* the one scan_item looks at is among them */
} scan_ctx;

/* A file back in its folder as BRODALF had it; was 2: it was never
 * deleted, a skip rule left it out (scan_job.was_deleted). */
static void count_back(scan_ctx *c, int was)
{
    c->stats->files_back++;
    if (was == 2) c->stats->files_back_left_out++;
}

static void forget_parent(scan_ctx *c)
{
    free(c->parent_dir);
    c->parent_dir = NULL;
}

static int64_t lookup_parent(scan_ctx *c, const char *rel)
{
    const char *slash = strrchr(rel, '/');
    if (!slash || slash == rel) return 0;
    size_t len = (size_t)(slash - rel);
    if (c->parent_dir && strlen(c->parent_dir) == len && memcmp(c->parent_dir, rel, len) == 0) return c->parent_id;
    char *dir = bd_rel_dirname(rel);
    int64_t id = 0;
    if (dir && *dir) {
        sqlite3_reset(c->find_parent);
        sqlite3_bind_int64(c->find_parent, 1, c->source_id);
        sqlite3_bind_text(c->find_parent, 2, dir, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(c->find_parent) == SQLITE_ROW) id = sqlite3_column_int64(c->find_parent, 0);
        sqlite3_reset(c->find_parent);
    }
    forget_parent(c);
    if (dir && strlen(dir) == len) {
        c->parent_dir = dir;
        c->parent_id = id;
    } else {
        free(dir);
    }
    return id;
}

static void bind_parent(sqlite3_stmt *st, int idx, int64_t parent)
{
    if (parent) sqlite3_bind_int64(st, idx, parent);
    else sqlite3_bind_null(st, idx);
}

#define SQL_FIND_VERSION "SELECT id, version_no FROM versions WHERE node_id=? AND hash=?"
#define SQL_NEXT_VERSION_NO "SELECT COALESCE(MAX(version_no),0)+1 FROM versions WHERE node_id=?"
#define SQL_INSERT_VERSION "INSERT INTO versions(node_id,version_no,hash,size,mtime_ns,first_seen_ms,first_job,looks) VALUES(?,?,?,?,?,?,bd_job(),NULLIF(?,0))"

/* The version id for this hash, creating the next version if new; 0 on a
 * database error. The same hash is the same version, whatever the size or
 * time say. */
static int64_t version_for(sqlite3 *db, sqlite3_stmt *find, sqlite3_stmt *next, sqlite3_stmt *ins, int64_t node_id,
                           const char *hash, int64_t size, int64_t mtime_ns, int64_t now_ms, int looks, int *created, int64_t *no_out)
{
    *created = 0;
    sqlite3_reset(find);
    sqlite3_bind_int64(find, 1, node_id);
    sqlite3_bind_text(find, 2, hash, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(find) == SQLITE_ROW) {
        if (no_out) *no_out = sqlite3_column_int64(find, 1);
        return sqlite3_column_int64(find, 0);
    }
    sqlite3_reset(next);
    sqlite3_bind_int64(next, 1, node_id);
    int64_t no = 1;
    if (sqlite3_step(next) == SQLITE_ROW) no = sqlite3_column_int64(next, 0);

    sqlite3_reset(ins);
    sqlite3_bind_int64(ins, 1, node_id);
    sqlite3_bind_int64(ins, 2, no);
    sqlite3_bind_text(ins, 3, hash, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(ins, 4, size);
    sqlite3_bind_int64(ins, 5, mtime_ns);
    sqlite3_bind_int64(ins, 6, now_ms);
    sqlite3_bind_int(ins, 7, looks);
    if (sqlite3_step(ins) != SQLITE_DONE) return 0;
    *created = 1;
    if (no_out) *no_out = no;
    return sqlite3_last_insert_rowid(db);
}

static int64_t ensure_version(scan_ctx *c, int64_t node_id, const char *hash, int64_t size, int64_t mtime_ns, int looks, int *created)
{
    return version_for(c->cat->db, c->find_version, c->next_version_no, c->insert_version, node_id, hash, size, mtime_ns,
                       c->now_ms, looks, created, NULL);
}

int bd_record_version(bd_catalog *cat, int64_t node_id, const char *hash, int64_t size, int64_t mtime_ns, int looks,
                      int64_t *version_id, int64_t *version_no)
{
    sqlite3_stmt *find = NULL, *next = NULL, *ins = NULL, *upd = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(cat->db, SQL_FIND_VERSION, -1, &find, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, SQL_NEXT_VERSION_NO, -1, &next, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, SQL_INSERT_VERSION, -1, &ins, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "UPDATE nodes SET size=?, mtime_ns=?, current_version_id=?, unread=0, cloud=0 WHERE id=?", -1, &upd, NULL) != SQLITE_OK)
        goto done;
    int created = 0;
    int64_t no = 0;
    int64_t id = version_for(cat->db, find, next, ins, node_id, hash, size, mtime_ns, bd_now_ms(), looks, &created, &no);
    if (!id) goto done;
    sqlite3_bind_int64(upd, 1, size);
    sqlite3_bind_int64(upd, 2, mtime_ns);
    sqlite3_bind_int64(upd, 3, id);
    sqlite3_bind_int64(upd, 4, node_id);
    if (sqlite3_step(upd) != SQLITE_DONE) goto done;
    if (version_id) *version_id = id;
    if (version_no) *version_no = no;
    rc = 0;
done:
    sqlite3_finalize(find);
    sqlite3_finalize(next);
    sqlite3_finalize(ins);
    sqlite3_finalize(upd);
    return rc;
}

/* The file was read and found right, or recorded as it is now: it is no
 * longer listed as damaged. 0, or -1 (db_error set) on a database error. */
static int forget_damage(scan_ctx *c, int64_t node_id)
{
    if (!c->have_damaged) return 0;
    sqlite3_reset(c->clear_damaged);
    sqlite3_bind_int64(c->clear_damaged, 1, node_id);
    if (sqlite3_step(c->clear_damaged) != SQLITE_DONE) { c->db_error = 1; return -1; }
    return 0;
}

/* Keep the change time a file has now (nodes.ctime_ns). 0, or -1
 * (db_error set) on a database error. */
static int note_ctime(scan_ctx *c, int64_t node_id, int64_t ctime_ns)
{
    sqlite3_reset(c->set_ctime);
    sqlite3_bind_int64(c->set_ctime, 1, node_id);
    sqlite3_bind_int64(c->set_ctime, 2, ctime_ns);
    if (sqlite3_step(c->set_ctime) != SQLITE_DONE) { c->db_error = 1; return -1; }
    return 0;
}

/* What was found about how a file is copied (nodes.efs, data_bytes): had,
 * whether anything was. */
typedef struct {
    int had, efs;
    int64_t size, data; /* data -1: none kept */
} traits_row;

/* As the catalog has it. */
static void read_traits(scan_ctx *c, int64_t node_id, traits_row *t)
{
    sqlite3_stmt *q = c->find_traits;
    sqlite3_reset(q);
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        t->had = sqlite3_column_int(q, 0);
        t->efs = sqlite3_column_int(q, 1);
        t->size = sqlite3_column_int64(q, 2);
        t->data = sqlite3_column_type(q, 3) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 3);
    }
    sqlite3_reset(q);
}

/* How much of a file that may have holes is data; -1: of one without. It is
 * measured when the file is new or changed, or none is kept for it at this
 * size. */
static int64_t data_of(const scan_ctx *c, const char *rel, const bd_stat_t *st, const traits_row *was, int changed)
{
    if (!st->sparse) return -1;
    if (!changed && was->had && was->size == st->size && was->data >= 0) return was->data;
    char *full = bd_path_join(c->root, rel);
    int64_t data = full ? bd_file_data_bytes(full) : -1;
    free(full);
    return data > st->size ? st->size : data;
}

/* Keep what matters when the file is copied: whether Windows
 * encrypts it, and for a file that may have holes how much of it is data
 * (data_of); of a file with no holes nothing is kept. 0, or -1 (db_error
 * set) on a database error. */
static int note_traits(scan_ctx *c, int64_t node_id, int64_t size, const traits_row *was, int64_t data, int efs)
{
    int want = efs || data >= 0;
    if (want && was->had && was->efs == efs && was->size == size && was->data == data) return 0;
    if (!want && !was->had) return 0;
    sqlite3_stmt *q = want ? c->set_traits : c->clear_traits;
    sqlite3_reset(q);
    sqlite3_bind_int64(q, 1, node_id);
    if (want) {
        sqlite3_bind_int(q, 2, efs);
        sqlite3_bind_int64(q, 3, size);
        if (data >= 0) sqlite3_bind_int64(q, 4, data);
        else sqlite3_bind_null(q, 4);
    }
    if (sqlite3_step(q) != SQLITE_DONE) { c->db_error = 1; return -1; }
    return 0;
}

/* With no change time (FAT, exFAT: modified times in steps of 2 seconds), a
 * file whose modified time is within a step of when it was read may be
 * edited again within that step, keeping its size: its size and times
 * would then say nothing changed. Such a file is read again at the next
 * scan, as git does with "racily clean" files; one read well after its
 * modified time is sure. */
static int racy_after_read(const hash_job *j)
{
    int64_t mtime_ms = j->mtime_ns / 1000000;
    return mtime_ms > j->read_ms - 2 * RACY_STEP_MS && mtime_ms < j->read_ms + 3600 * 1000;
}

/* Read where no change time is known: when that was, or the mark that has it
 * read again at the next scan (CTIME_RACY). Of one that was as it had been,
 * at the end of the scan, with the others (turns_written). 0, or -1 (db_error
 * set) on a database error. */
static int racy_mark(scan_ctx *c, const hash_job *j)
{
    if (racy_after_read(j)) return j->had_ctime && j->old_ctime == CTIME_RACY ? 0 : note_ctime(c, j->node_id, CTIME_RACY);
    if (j->item && strcmp(j->hash, j->expect) == 0) {
        j->item->flags |= BD_KNOWN_READ;
        return 0;
    }
    return note_ctime(c, j->node_id, -c->now_ms);
}

static int cmp_unread(const void *a, const void *b)
{
    int64_t x = ((const unread_row *)a)->node_id, y = ((const unread_row *)b)->node_id;
    return x < y ? -1 : x > y;
}

/* The files of this root no scan could read yet. 0, or -1 on an error. */
static int unread_load(scan_ctx *c)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT id, COALESCE(unread_size,-1), COALESCE(current_version_id,0), unread FROM nodes"
                                       " INDEXED BY nodes_unread WHERE is_dir=0 AND unread<>0 AND source_id=? ORDER BY id",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, c->source_id);
    size_t cap = 0;
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (c->n_unread == cap) {
            cap = cap ? cap * 2 : 32;
            unread_row *more = realloc(c->unread, cap * sizeof(*more));
            if (!more) { rc = SQLITE_NOMEM; break; }
            c->unread = more;
        }
        unread_row *u = &c->unread[c->n_unread++];
        u->node_id = sqlite3_column_int64(q, 0);
        u->size = sqlite3_column_int64(q, 1);
        u->version_id = sqlite3_column_int64(q, 2);
        u->why = sqlite3_column_int(q, 3);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

static unread_row *unread_find(scan_ctx *c, int64_t node_id)
{
    unread_row key = {node_id, 0, 0, 0};
    return c->n_unread ? bsearch(&key, c->unread, c->n_unread, sizeof(key), cmp_unread) : NULL;
}

/* The file was read, or is as the catalog has it: no longer unread. 0, or
 * -1 (db_error set). */
static int unread_clear(scan_ctx *c, int64_t node_id)
{
    if (!unread_find(c, node_id)) return 0;
    sqlite3_reset(c->clear_unread);
    sqlite3_bind_int64(c->clear_unread, 1, node_id);
    if (sqlite3_step(c->clear_unread) == SQLITE_DONE) return 0;
    c->db_error = 1;
    return -1;
}

/* A new or changed file that was not read, and why: kept until a scan
 * reads it (critique 0.26.0, 1). A bit-rot scan reads files that are as
 * they were; those are not marked. Written only when it says something
 * new. */
static void unread_mark(scan_ctx *c, const hash_job *j, bd_unread_why why)
{
    if (j->bitrot || j->turn) {
        if (why != BD_UNREAD_FAILED) return;
        sqlite3_reset(c->note_rot_unread);
        sqlite3_bind_int64(c->note_rot_unread, 1, j->node_id);
        sqlite3_step(c->note_rot_unread);
        return;
    }
    const unread_row *u = unread_find(c, j->node_id);
    if (u && u->why == (int)why && u->size == j->size && u->version_id == j->old_version) return;
    sqlite3_reset(c->note_unread);
    sqlite3_bind_int64(c->note_unread, 1, j->node_id);
    sqlite3_bind_int(c->note_unread, 2, (int)why);
    sqlite3_bind_int64(c->note_unread, 3, j->size);
    sqlite3_bind_int64(c->note_unread, 4, c->now_ms);
    if (sqlite3_step(c->note_unread) != SQLITE_DONE) c->db_error = 1;
}

/* The folders of this root the scan could not list are marked so (one the
 * catalog does not know, the folder it is in; the root itself: sources);
 * with whole (the scan went through all of it), those it could list now no
 * longer are. Nothing is written when nothing changed. 0, or -1. */
static int unread_folders_keep(scan_ctx *c, int whole)
{
    sqlite3_stmt *q = NULL, *w = NULL, *root = NULL;
    int rc = -1, root_failed = 0;
    int64_t *now = NULL, *old = NULL;
    size_t n_now = 0, n_old = 0, cap = 0;
    if (c->failed_len && !(now = malloc(c->failed_len * sizeof(*now)))) goto done;
    if (c->failed_len && sqlite3_prepare_v2(c->cat->db, "SELECT id FROM nodes WHERE source_id=? AND rel_path=? AND is_dir=1", -1, &q, NULL) != SQLITE_OK)
        goto done;
    for (size_t k = 0; k < c->failed_len; k++) {
        char *p = bd_strdup(c->failed_dirs[k]);
        int64_t id = 0;
        while (p && *p && !id) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, c->source_id);
            sqlite3_bind_text(q, 2, p, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
            else if (strrchr(p, '/')) *strrchr(p, '/') = '\0';
            else *p = '\0';
        }
        if (id) now[n_now++] = id;
        else root_failed = 1;
        int gone = !p;
        free(p);
        if (gone) goto done;
    }
    sqlite3_finalize(q);
    q = NULL;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT id FROM nodes INDEXED BY nodes_unread WHERE is_dir=1 AND unread<>0 AND source_id=?", -1, &q, NULL) != SQLITE_OK)
        goto done;
    sqlite3_bind_int64(q, 1, c->source_id);
    while (bd_row(c->cat, q)) {
        if (n_old == cap) {
            cap = cap ? cap * 2 : 8;
            int64_t *more = realloc(old, cap * sizeof(*more));
            if (!more) goto done;
            old = more;
        }
        old[n_old++] = sqlite3_column_int64(q, 0);
    }
    if (sqlite3_prepare_v2(c->cat->db, "UPDATE nodes SET unread=?2, unread_ms=?3 WHERE id=?1", -1, &w, NULL) != SQLITE_OK) goto done;
    for (int put = 0; put < 2; put++) {
        const int64_t *a = put ? now : old, *b = put ? old : now;
        size_t na = put ? n_now : n_old, nb = put ? n_old : n_now;
        if (!put && !whole) continue;
        for (size_t i = 0; i < na; i++) {
            int both = 0;
            for (size_t k = 0; k < nb && !both; k++) both = a[i] == b[k];
            if (both) continue;
            sqlite3_reset(w);
            sqlite3_bind_int64(w, 1, a[i]);
            sqlite3_bind_int(w, 2, put ? BD_UNREAD_FAILED : 0);
            if (put) sqlite3_bind_int64(w, 3, c->now_ms);
            else sqlite3_bind_null(w, 3);
            if (sqlite3_step(w) != SQLITE_DONE) goto done;
        }
    }
    if (root_failed || whole) {
        /* Read first: a statement that could write begins a change to save. */
        if (sqlite3_prepare_v2(c->cat->db, "SELECT unlisted_ms IS NOT NULL FROM sources WHERE id=?", -1, &root, NULL) != SQLITE_OK) goto done;
        sqlite3_bind_int64(root, 1, c->source_id);
        int was = sqlite3_step(root) == SQLITE_ROW && sqlite3_column_int(root, 0);
        sqlite3_finalize(root);
        root = NULL;
        if (was != root_failed) {
            if (sqlite3_prepare_v2(c->cat->db, "UPDATE sources SET unlisted_ms=?2 WHERE id=?1", -1, &root, NULL) != SQLITE_OK) goto done;
            sqlite3_bind_int64(root, 1, c->source_id);
            if (root_failed) sqlite3_bind_int64(root, 2, c->now_ms);
            else sqlite3_bind_null(root, 2);
            if (sqlite3_step(root) != SQLITE_DONE) goto done;
        }
    }
    rc = 0;
done:
    sqlite3_finalize(q);
    sqlite3_finalize(w);
    sqlite3_finalize(root);
    free(now);
    free(old);
    return rc;
}

/* A file whose size and times were those on record when the walk met it,
 * and whose contents are not: 1 if a program is changing it, so that this
 * is no damage. Its size or times moved since, or a program has it open to
 * write (one that writes through memory moves the time only when it closes
 * the file). */
static int still_changing(const hash_job *j)
{
    bd_stat_t st;
    if (bd_stat(j->full, &st) != 0 || !st.is_file || st.size != j->size || st.mtime_ns != j->mtime_ns) return 1;
    if (j->ctime_ns) {
        int64_t now = bd_change_time_as(st.ctime_ns ? st.ctime_ns : bd_change_time(j->full)); /* on Windows bd_stat does not give it */
        if (now && now != j->ctime_ns) return 1;
    }
    return bd_open_to_write_elsewhere(j->full) == 1;
}

/* Read the job's file, on whichever thread. */
static void read_job(hash_job *j)
{
    j->read_ms = bd_now_ms();
    j->rc = bd_hash_file(j->path, NULL, j->hash, &j->hashed);
    j->looks = bd_looks_last();
    j->in_use = j->rc != 0 && (bd_open_was_in_use() || j->test_in_use);
    j->changing = (j->bitrot || j->turn) && j->rc == 0 && strcmp(j->hash, j->expect) != 0 && still_changing(j);
}

/* ---- Files new to the catalog, written many at a time ----------------------
 *
 * Most files a scan records are new: a row in nodes and its first version
 * each, all known once the file is read. They are gathered (fresh_add) and
 * put in together (fresh_flush): one statement goes through them as the rows
 * of a table that is not in the database (bd_fresh), which takes a third of
 * the time of a statement for each. What is kept of a new file is said here
 * and nowhere else, but for files that could not be read (insert_node). */
enum { FC_ID, FC_VERSION, FC_KIND, FC_PARENT, FC_REL, FC_NAME, FC_KEY, FC_SIZE, FC_MTIME, FC_BTIME, FC_ATTRS, FC_CTIME, FC_EFS, FC_DATA_SIZE,
       FC_DATA, FC_HASH, FC_LOOKS };

typedef struct { sqlite3_vtab base; const scan_ctx *c; } fresh_table;
typedef struct { sqlite3_vtab_cursor base; size_t i; } fresh_cursor;

static int fresh_connect(sqlite3 *db, void *aux, int argc, const char *const *argv, sqlite3_vtab **out, char **err)
{
    (void)argc; (void)argv; (void)err;
    int rc = sqlite3_declare_vtab(db, "CREATE TABLE x(id INTEGER, version_id INTEGER, kind INTEGER, parent INTEGER, rel TEXT, name TEXT,"
                                      " key TEXT, size INTEGER, mtime INTEGER, btime INTEGER, attrs INTEGER, ctime INTEGER, efs INTEGER,"
                                      " data_size INTEGER, data INTEGER, hash TEXT, looks INTEGER)");
    if (rc != SQLITE_OK) return rc;
    fresh_table *t = sqlite3_malloc(sizeof(*t));
    if (!t) return SQLITE_NOMEM;
    memset(t, 0, sizeof(*t));
    t->c = aux;
    *out = &t->base;
    return SQLITE_OK;
}

static int fresh_disconnect(sqlite3_vtab *t)
{
    sqlite3_free(t);
    return SQLITE_OK;
}

static int fresh_best_index(sqlite3_vtab *t, sqlite3_index_info *info)
{
    (void)t;
    info->estimatedCost = info->estimatedRows = FRESH_MAX;
    return SQLITE_OK;
}

static int fresh_open(sqlite3_vtab *t, sqlite3_vtab_cursor **out)
{
    (void)t;
    fresh_cursor *cur = sqlite3_malloc(sizeof(*cur));
    if (!cur) return SQLITE_NOMEM;
    memset(cur, 0, sizeof(*cur));
    *out = &cur->base;
    return SQLITE_OK;
}

static int fresh_close(sqlite3_vtab_cursor *cur)
{
    sqlite3_free(cur);
    return SQLITE_OK;
}

static int fresh_filter(sqlite3_vtab_cursor *cur, int num, const char *str, int argc, sqlite3_value **argv)
{
    (void)num; (void)str; (void)argc; (void)argv;
    ((fresh_cursor *)cur)->i = 0;
    return SQLITE_OK;
}

static int fresh_next(sqlite3_vtab_cursor *cur)
{
    ((fresh_cursor *)cur)->i++;
    return SQLITE_OK;
}

static int fresh_eof(sqlite3_vtab_cursor *cur)
{
    return ((fresh_cursor *)cur)->i >= ((fresh_table *)cur->pVtab)->c->n_fresh;
}

static int fresh_rowid(sqlite3_vtab_cursor *cur, sqlite3_int64 *id)
{
    *id = (sqlite3_int64)((fresh_cursor *)cur)->i;
    return SQLITE_OK;
}

static int fresh_column(sqlite3_vtab_cursor *cur, sqlite3_context *ctx, int col)
{
    const fresh_file *f = &((fresh_table *)cur->pVtab)->c->fresh[((fresh_cursor *)cur)->i];
    int64_t v = 0;
    switch (col) {
    case FC_REL: sqlite3_result_text(ctx, f->rel, -1, SQLITE_STATIC); return SQLITE_OK;
    case FC_NAME: sqlite3_result_text(ctx, bd_rel_basename(f->rel), -1, SQLITE_STATIC); return SQLITE_OK;
    case FC_KEY: if (f->key) sqlite3_result_text(ctx, f->key, -1, SQLITE_STATIC); return SQLITE_OK;
    case FC_HASH: sqlite3_result_text(ctx, f->hash, -1, SQLITE_STATIC); return SQLITE_OK;
    /* NULL where there is none: */
    case FC_LOOKS: if (f->looks) sqlite3_result_int64(ctx, f->looks); return SQLITE_OK;
    case FC_KIND: if (f->kind) sqlite3_result_int64(ctx, f->kind); return SQLITE_OK;
    case FC_PARENT: if (f->parent) sqlite3_result_int64(ctx, f->parent); return SQLITE_OK;
    case FC_CTIME: if (f->had_ctime) sqlite3_result_int64(ctx, f->ctime_ns); return SQLITE_OK;
    case FC_DATA_SIZE: if (f->efs || f->data >= 0) sqlite3_result_int64(ctx, f->data_size); return SQLITE_OK;
    case FC_DATA: if (f->data >= 0) sqlite3_result_int64(ctx, f->data); return SQLITE_OK;
    case FC_ID: v = f->id; break;
    case FC_VERSION: v = f->version_id; break;
    case FC_SIZE: v = f->size; break;
    case FC_MTIME: v = f->mtime_ns; break;
    case FC_BTIME: v = f->btime_ns; break;
    case FC_ATTRS: v = f->attrs; break;
    case FC_EFS: v = f->efs; break;
    }
    sqlite3_result_int64(ctx, v);
    return SQLITE_OK;
}

/* No xCreate: a table that is there without being made, and that nothing is written to. */
static const sqlite3_module FRESH = {
    .xConnect = fresh_connect, .xBestIndex = fresh_best_index, .xDisconnect = fresh_disconnect, .xOpen = fresh_open,
    .xClose = fresh_close, .xFilter = fresh_filter, .xNext = fresh_next, .xEof = fresh_eof, .xColumn = fresh_column,
    .xRowid = fresh_rowid,
};

static const char SQL_FRESH_NODES[] =
    "INSERT INTO nodes(id, source_id, parent_id, rel_path, name, is_dir, size, mtime_ns, current_version_id, last_seen_ms, rel_fold,"
    " btime_ns, attrs, ctime_ns, efs, data_size, data_bytes, kind, since)"
    " SELECT id, ?1, parent, rel, name, 0, size, mtime, version_id, ?2, key, btime, attrs, ctime, efs, data_size, data, kind, bd_job() FROM bd_fresh";
static const char SQL_FRESH_VERSIONS[] =
    "INSERT INTO versions(id, node_id, version_no, hash, size, mtime_ns, first_seen_ms, first_job, current_seq, looks)"
    " SELECT version_id, id, 1, hash, size, mtime, ?2, bd_job(), 1, looks FROM bd_fresh";
/* Perhaps a file moved here: matched after the scan. */
static const char SQL_FRESH_NEW[] = "INSERT OR IGNORE INTO temp.scan_new(node_id) SELECT id FROM bd_fresh";

static void fresh_drop(scan_ctx *c)
{
    for (size_t i = 0; i < c->n_fresh; i++) {
        free(c->fresh[i].rel);
        free(c->fresh[i].key);
    }
    c->n_fresh = 0;
}

/* Write the files gathered. 0, or -1 (db_error set). */
static int fresh_flush(scan_ctx *c)
{
    if (!c->n_fresh) return 0;
    sqlite3 *db = c->cat->db;
    int64_t node = 0, version = 0;
    sqlite3_stmt *q;
    int ok = !c->db_error && sqlite3_prepare_v2(db, "SELECT COALESCE((SELECT MAX(id) FROM nodes),0), COALESCE((SELECT MAX(id) FROM versions),0)",
                                                -1, &q, NULL) == SQLITE_OK;
    if (ok) {
        ok = sqlite3_step(q) == SQLITE_ROW;
        node = sqlite3_column_int64(q, 0);
        version = sqlite3_column_int64(q, 1);
        sqlite3_finalize(q);
    }
    for (size_t i = 0; ok && i < c->n_fresh; i++) {
        fresh_file *f = &c->fresh[i];
        f->id = ++node;
        f->version_id = ++version;
        f->kind = bd_kind_fresh(c->cat, c->source_id, f->size);
        ok = f->kind >= 0;
    }
    sqlite3_stmt *const all[] = {c->fresh_nodes, c->fresh_versions, c->fresh_new};
    for (size_t i = 0; ok && i < sizeof(all) / sizeof(all[0]); i++) {
        sqlite3_reset(all[i]);
        if (i == 0) sqlite3_bind_int64(all[i], 1, c->source_id);
        if (i < 2) sqlite3_bind_int64(all[i], 2, i ? c->now_ms : c->scan_ms);
        ok = sqlite3_step(all[i]) == SQLITE_DONE;
        if (sqlite3_reset(all[i]) != SQLITE_OK) ok = 0;
    }
    fresh_drop(c);
    if (ok) return 0;
    c->db_error = 1;
    return -1;
}

/* j, a file new to the catalog, was read. 0, or -1 (db_error set). */
static int fresh_add(scan_ctx *c, hash_job *j)
{
    if (!c->fresh && !(c->fresh = malloc(FRESH_MAX * sizeof(*c->fresh)))) { c->db_error = 1; return -1; }
    fresh_file *f = &c->fresh[c->n_fresh++];
    memset(f, 0, sizeof(*f));
    f->rel = j->rel;
    f->key = j->key;
    j->rel = j->key = NULL;
    f->parent = j->parent;
    f->size = j->hashed;
    f->mtime_ns = j->mtime_ns;
    f->btime_ns = j->btime_ns;
    f->attrs = j->attrs;
    f->efs = j->efs;
    f->data = j->data;
    f->data_size = j->size;
    memcpy(f->hash, j->hash, sizeof(f->hash));
    f->looks = j->looks;
    /* Its change time is kept, so it is not read again until that moves; or
     * when it was read, or that it is to be read again (racy_mark). */
    f->had_ctime = 1;
    f->ctime_ns = j->ctime_ns ? j->ctime_ns : racy_after_read(j) ? CTIME_RACY : -c->now_ms;
    c->stats->files_new++;
    return c->n_fresh == FRESH_MAX ? fresh_flush(c) : 0;
}

/* The row of a file or folder new to the catalog, with nothing read of it.
 * Its ID, or 0 (db_error set). */
static int64_t insert_new(scan_ctx *c, const char *rel, const char *key, int64_t parent, int is_dir, int64_t btime_ns, int64_t attrs)
{
    if (c->db_error) return 0;
    sqlite3_reset(c->insert_node);
    sqlite3_bind_int64(c->insert_node, 1, c->source_id);
    bind_parent(c->insert_node, 2, parent);
    sqlite3_bind_text(c->insert_node, 3, rel, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(c->insert_node, 4, bd_rel_basename(rel), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(c->insert_node, 5, is_dir);
    sqlite3_bind_int64(c->insert_node, 6, c->scan_ms);
    if (key) sqlite3_bind_text(c->insert_node, 7, key, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(c->insert_node, 7);
    sqlite3_bind_int64(c->insert_node, 8, btime_ns);
    sqlite3_bind_int64(c->insert_node, 9, attrs);
    if (sqlite3_step(c->insert_node) != SQLITE_DONE) { c->db_error = 1; return 0; }
    int64_t id = sqlite3_last_insert_rowid(c->cat->db);
    if (is_dir) return id;
    /* Perhaps a file moved here: matched after the scan. */
    sqlite3_reset(c->note_new);
    sqlite3_bind_int64(c->note_new, 1, id);
    sqlite3_step(c->note_new);
    return id;
}

static void job_free(hash_job *j)
{
    if (j->path != j->full) free(j->path);
    free(j->full);
    free(j->rel);
    free(j->key);
    j->path = j->full = j->rel = j->key = NULL;
}

/* Record one hashed file. Frees the job's strings. */
static void apply_hash(scan_ctx *c, hash_job *j)
{
    if (c->db_error) goto done;
    if (!j->node_id && j->rc != 0) {
        const traits_row none = {0, 0, 0, -1};
        if (!(j->node_id = insert_new(c, j->rel, j->key, j->parent, 0, j->btime_ns, j->attrs)) ||
            note_traits(c, j->node_id, j->size, &none, j->data, j->efs) != 0)
            goto done;
    }
    if (j->rc == -4) { /* the scan is being stopped */
        c->cancelled = 1;
        unread_mark(c, j, BD_UNREAD_NOT_YET);
        goto done;
    }
    if (!j->node_id) {
        c->stats->bytes_hashed += j->hashed;
        fresh_add(c, j);
        goto done;
    }
    if (j->rc != 0 && j->in_use && j->turn && !c->bitrot) { /* it keeps its turn */
        c->stats->files_by_date++;
        goto done;
    }
    if (j->rc != 0) unread_mark(c, j, j->in_use ? BD_UNREAD_IN_USE : BD_UNREAD_FAILED);
    else if (unread_clear(c, j->node_id) != 0) goto done;
    /* The next scan asks the journal from this one on: the file keeps the sign. */
    if (j->rc != 0 && j->rewritten && note_ctime(c, j->node_id, CTIME_RACY) != 0) goto done;
    if (j->rc != 0 && j->in_use) {
        bd_note_in_use(c->cat, j->full, j->size);
        c->stats->files_in_use++;
        bd_logf(c->log, c->log_ctx, "in use by another program, skipped: %s", j->rel);
        goto done;
    }
    if (j->rc != 0) {
        c->stats->errors++;
        if (j->efs)
            bd_logf(c->log, c->log_ctx,
                    "cannot read %s: Windows encrypts it, so only the Windows user it is encrypted for can read it; keeping what "
                    "the catalog already knows",
                    j->rel);
        else
            bd_logf(c->log, c->log_ctx, "cannot read %s; keeping what the catalog already knows", j->rel);
        goto done;
    }
    c->stats->bytes_hashed += j->hashed;
    /* Read now: its change time is kept, so it is not read again until
     * that moves (or its size or modified time do). */
    if (j->ctime_ns && (!j->had_ctime || j->old_ctime != j->ctime_ns) && note_ctime(c, j->node_id, j->ctime_ns) != 0) goto done;
    if (!j->ctime_ns && racy_mark(c, j) != 0) goto done;

    if (j->changing && j->bitrot) {
        /* Not damaged: recorded as any changed file is, and what it held
         * before stays an earlier version. */
        bd_logf(c->log, c->log_ctx, "a program is writing to it, so its new contents count as a change, not as damage: %s", j->rel);
        j->bitrot = 0;
    }
    if (j->bitrot) {
        /* Same size and time as before, but are the contents? A file that
         * changed without its time changing is damage (or a program that
         * resets times): note it, and keep the version on record, whose
         * copies on the drives are the good ones. */
        if (strcmp(j->hash, j->expect) != 0) {
            sqlite3_reset(c->note_damaged);
            sqlite3_bind_int64(c->note_damaged, 1, j->node_id);
            sqlite3_bind_int64(c->note_damaged, 2, j->old_version);
            sqlite3_bind_text(c->note_damaged, 3, j->hash, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(c->note_damaged, 4, c->now_ms);
            if (sqlite3_step(c->note_damaged) != SQLITE_DONE) { c->db_error = 1; goto done; }
            c->have_damaged = 1;
            c->stats->files_damaged++;
            bd_logf(c->log, c->log_ctx, "contents changed but size and time did not (damage?): %s", j->rel);
        } else if (forget_damage(c, j->node_id) != 0) {
            goto done; /* right again (restored, say): no longer damaged */
        }
        /* Back where it was, as it was: no new file (answer 97). */
        if (j->was_deleted && strcmp(j->hash, j->expect) == 0) count_back(c, j->was_deleted);
        else if (j->was_deleted) c->stats->files_new++;
        goto done;
    }

    /* As it was: nothing to write but when it was read (racy_mark). */
    if (j->item && !j->was_deleted && strcmp(j->hash, j->expect) == 0) {
        forget_damage(c, j->node_id);
        goto done;
    }

    int created = 0;
    int64_t version_id = ensure_version(c, j->node_id, j->hash, j->hashed, j->mtime_ns, j->looks, &created);
    if (!version_id) { c->db_error = 1; goto done; }

    sqlite3_reset(c->update_file);
    sqlite3_bind_int64(c->update_file, 1, j->hashed);
    sqlite3_bind_int64(c->update_file, 2, j->mtime_ns);
    sqlite3_bind_int64(c->update_file, 3, version_id);
    sqlite3_bind_int64(c->update_file, 4, j->node_id);
    if (sqlite3_step(c->update_file) != SQLITE_DONE) { c->db_error = 1; goto done; }
    /* Read and recorded as it is now: right again, or a new version, and
     * either way the damage once found no longer stands. */
    if (forget_damage(c, j->node_id) != 0) goto done;

    /* Deleted, and back with contents it once had (put back from a
     * drive, say): the same checksum is no new file (answer 97). */
    if (j->was_deleted && !j->is_new && !created) {
        if (version_id == j->old_version) count_back(c, j->was_deleted);
        else {
            c->stats->files_back++;
            /* Contents it once had, but not the last ones (U75). */
            c->stats->files_back_older++;
            bd_logf(c->log, c->log_ctx, "deleted, and back with the contents of an older version: %s", j->rel);
        }
    }
    else if (j->is_new || j->was_deleted) c->stats->files_new++;
    else if (version_id != j->old_version) {
        c->stats->files_changed++;
        if (j->turn && !j->changing) {
            /* A program that keeps the date, or a disk that fails: said, not
             * judged. */
            c->stats->files_same_date++;
            sqlite3_reset(c->note_same_date);
            sqlite3_bind_int64(c->note_same_date, 1, j->node_id);
            sqlite3_bind_int64(c->note_same_date, 2, j->old_version);
            sqlite3_step(c->note_same_date);
            bd_logf(c->log, c->log_ctx, "changed, with its size and date as they were: %s. Its contents before stay as an earlier version", j->rel);
        }
    }
done:
    job_free(j);
}

/* Several jobs, one after the other in the ring from first; buf: HASH_BUF
 * and one byte more, or NULL. */
static void read_jobs(hash_pool *p, int64_t first, int n, unsigned char *buf)
{
    const void *data[HASH_TAKE];
    size_t len[HASH_TAKE];
    hash_job *of[HASH_TAKE];
    int k = 0;
    size_t used = 0;
    int64_t ticked = 0;
    for (int i = 0; i < n; i++) {
        hash_job *j = &p->slot[(first + i) % HASH_SLOTS];
        if (!buf || j->size > HASH_SMALL || used + HASH_SMALL > HASH_BUF || bd_cancel_pending()) {
            read_job(j);
            continue;
        }
        j->read_ms = bd_now_ms();
        bd_stat_t st;
        size_t got = 0;
        if (bd_read_small(j->path, 0, -1, buf + used, HASH_SMALL + 1, &st, &got) != 0) { /* told as of any other */
            read_job(j);
            continue;
        }
        j->rc = 0;
        j->hashed = (int64_t)got;
        data[k] = buf + used;
        len[k] = (size_t)got;
        of[k++] = j;
        used += (size_t)got;
        ticked += (int64_t)got;
    }
    uint8_t hash[HASH_TAKE][BLAKE3_OUT_LEN];
    if (k) bd_hashfast_many(data, len, (size_t)k, hash);
    for (int i = 0; i < k; i++) {
        static const char hex[] = "0123456789abcdef";
        for (int b = 0; b < BLAKE3_OUT_LEN; b++) {
            of[i]->hash[b * 2] = hex[hash[i][b] >> 4];
            of[i]->hash[b * 2 + 1] = hex[hash[i][b] & 15];
        }
        of[i]->hash[BD_HASH_HEX_LEN] = '\0';
        of[i]->looks = bd_looks_of(data[i], len[i]);
        of[i]->changing = (of[i]->bitrot || of[i]->turn) && strcmp(of[i]->hash, of[i]->expect) != 0 && still_changing(of[i]);
    }
    if (ticked) bd_io_tick(ticked);
}

static void pool_tick(void *ctx, int64_t bytes)
{
    hash_pool *p = ctx;
    bd_mutex_lock(p->m);
    p->ticked += bytes;
    if (p->waiting) bd_cond_signal(p->done);
    bd_mutex_unlock(p->m);
}

static void pool_worker(void *arg)
{
    hash_pool *p = arg;
    unsigned char *buf = malloc(HASH_BUF + 1);
    if (p->low) bd_thread_low_priority();
    bd_io_redirect(pool_tick, p);
    bd_mutex_lock(p->m);
    for (;;) {
        while (p->claimed == p->submitted && !p->stop) {
            bd_flag_set(&p->idle, p->idle + 1);
            bd_cond_wait(p->work, p->m);
            bd_flag_set(&p->idle, p->idle - 1);
        }
        if (p->claimed == p->submitted) break;
        /* A big one alone; of small ones a fair share of those waiting. */
        int64_t first = p->claimed, fair = (p->submitted - first + p->started - 1) / p->started;
        int n = 1, most = fair < HASH_TAKE ? (int)fair : HASH_TAKE;
        if (p->slot[first % HASH_SLOTS].size <= HASH_SMALL)
            while (n < most && p->slot[(first + n) % HASH_SLOTS].size <= HASH_SMALL) n++;
        p->claimed += n;
        bd_mutex_unlock(p->m);
        read_jobs(p, first, n, buf);
        bd_mutex_lock(p->m);
        for (int i = 0; i < n; i++) p->slot[(first + i) % HASH_SLOTS].done = 1;
        if (p->waiting) bd_cond_signal(p->done);
    }
    bd_mutex_unlock(p->m);
    bd_io_redirect(NULL, NULL);
    free(buf);
}

static void pool_stop(hash_pool *p)
{
    if (!p->started) return;
    bd_mutex_lock(p->m);
    p->stop = 1;
    bd_cond_broadcast(p->work);
    bd_mutex_unlock(p->m);
    for (int i = 0; i < p->started; i++) bd_thread_join(p->threads[i]);
    bd_cond_free(p->work);
    bd_cond_free(p->done);
    bd_mutex_free(p->m);
    p->started = 0;
}

static int pool_start(hash_pool *p)
{
    p->m = bd_mutex_new();
    p->work = bd_cond_new();
    p->done = bd_cond_new();
    if (p->m && p->work && p->done) {
        bd_mutex_lock(p->m);
        while (p->started < p->workers && (p->threads[p->started] = bd_thread_start(pool_worker, p)) != NULL) p->started++;
        bd_mutex_unlock(p->m);
    }
    if (p->started == 0) {
        bd_cond_free(p->work);
        bd_cond_free(p->done);
        bd_mutex_free(p->m);
        p->workers = 0; /* hash on the scanning thread from now on */
        return -1;
    }
    return 0;
}

/* What was put in is handed to the workers. */
static void pool_hand_over(hash_pool *p)
{
    if (!p || p->filled == p->submitted) return;
    bd_mutex_lock(p->m);
    int64_t n = p->filled - p->submitted;
    p->submitted = p->filled;
    if (n > 1) bd_cond_broadcast(p->work);
    else bd_cond_signal(p->work);
    bd_mutex_unlock(p->m);
}

/* Record finished results in order, waiting until `until` have been taken
 * (0: only what is ready). With apply 0 they are dropped (the scan is being
 * abandoned); the workers still finish what they started. */
static void pool_collect(scan_ctx *c, int64_t until, int apply)
{
    hash_pool *p = c->pool;
    if (!p || !p->started) return;
    if (until > p->submitted) pool_hand_over(p);
    bd_mutex_lock(p->m);
    for (;;) {
        int64_t ticked = p->ticked;
        p->ticked = 0;
        if (ticked) {
            bd_mutex_unlock(p->m);
            bd_io_tick(ticked);
            bd_mutex_lock(p->m);
        }
        int64_t ready = p->applied;
        while (ready < p->submitted && p->slot[ready % HASH_SLOTS].done) ready++;
        if (ready == p->applied) {
            if (p->applied >= until || p->applied == p->submitted) break;
            /* Files nobody reads yet, and a disk that has time for more. */
            if (p->claimed < p->submitted && p->started < p->most &&
                (p->threads[p->started] = bd_thread_start(pool_worker, p)) != NULL)
                p->started++;
            p->waiting = 1;
            bd_cond_wait(p->done, p->m);
            p->waiting = 0;
            continue;
        }
        bd_mutex_unlock(p->m);
        for (int64_t i = p->applied; i < ready; i++) {
            hash_job *j = &p->slot[i % HASH_SLOTS];
            if (apply) apply_hash(c, j);
            else job_free(j);
        }
        bd_mutex_lock(p->m);
        p->applied = ready;
    }
    bd_mutex_unlock(p->m);
}

/* Hand a file to the workers. -1 when there are none: hash it here. */
static int pool_submit(scan_ctx *c, const hash_job *in)
{
    hash_pool *p = c->pool;
    if (!p || p->workers <= 0) return -1;
    if (!p->started && pool_start(p) != 0) return -1;
    /* Full: room for several at once. */
    if (p->filled - p->applied == HASH_SLOTS) pool_collect(c, p->applied + HASH_SLOTS / 4, 1);
    hash_job *j = &p->slot[p->filled % HASH_SLOTS];
    *j = *in;
    j->done = 0;
    p->filled++;
    int64_t n = p->filled - p->submitted;
    if (n >= HASH_HAND || in->size > HASH_SMALL || (n >= HASH_HAND_MIN && bd_flag_get(&p->idle))) {
        pool_hand_over(p);
        pool_collect(c, 0, 1);
    }
    return 0;
}

/* BRODALF's own folder for this database inside a backup root: an extra
 * place (a Dropbox folder in the backed-up home folder, say) or a drive
 * folder there. Its copies are never scanned as files to back up again. */
static int is_own_store(const scan_ctx *c, const char *rel)
{
    const char *base = bd_rel_basename(rel);
    const char *want = "BRODALF";
    for (; *base && *want; base++, want++)
        if (tolower((unsigned char)*base) != tolower((unsigned char)*want)) return 0;
    if (*base || *want) return 0;
    char *in = bd_sprintf("%s/%s/BRODALF.media", rel, bd_catalog_uuid(c->cat));
    char *full = in ? bd_path_join(c->root, in) : NULL;
    bd_stat_t st;
    int own = full && bd_stat(full, &st) == 0 && st.is_file;
    free(in);
    free(full);
    return own;
}

/* The open database and the files kept beside it (its lock, its log and
 * the file it is written anew to): a backup root that holds them
 * never backs them up, or every backup would add the whole database again.
 * That holds when the database was opened by another way to the same
 * folder (a mapped drive letter, a link): the key is then the one the file
 * has in the root as the scan writes it. */
static char *own_key(const char *rk, const root_keys *root, const char *file)
{
    char *k = root_key(file);
    if (k && key_inside(k, rk)) return k;
    free(k);
    root_keys f;
    if (!root->real || !keys_of(file, &f)) return NULL;
    char *out = NULL;
    if (key_inside(f.real, root->real)) {
        const char *rest = f.real + strlen(root->real);
        if (*rest == '/') rest++;
        out = bd_sprintf("%s%s%s", rk, rk[0] && rk[strlen(rk) - 1] == '/' ? "" : "/", rest);
    }
    keys_free(&f);
    return out;
}

static void find_own_files(scan_ctx *c)
{
    const bd_catalog *cat = c->cat;
    char *rk = root_key(c->root);
    if (!rk) return;
    /* -wal: its log (pagefile.c); .new: written anew as its encryption changes. */
    static const char *const side[] = {"", ".lock", "-wal", ".new"};
    char *cand[16];
    int n = 0;
    for (size_t i = 0; cat->path && i < sizeof(side) / sizeof(side[0]); i++) cand[n++] = bd_sprintf("%s%s", cat->path, side[i]);
    root_keys root = {NULL, NULL};
    if (!keys_of(c->root, &root)) root.key = root.real = NULL;
    for (int i = 0; i < n; i++) {
        char *k = cand[i] ? own_key(rk, &root, cand[i]) : NULL;
        if (k && c->n_own_keys < (int)(sizeof(c->own_keys) / sizeof(c->own_keys[0])))
            c->own_keys[c->n_own_keys++] = k;
        else
            free(k);
        free(cand[i]);
    }
    keys_free(&root);
    free(rk);
}

/* The folder the window app restores a damaged file's good copy into,
 * beside it, before putting it in its place (.brodalf-good-copy, or with
 * -2 to -99): BRODALF's own, so one left behind is never backed up as
 * files of the root (critique 0.25.0, W6). */
static int is_good_copy_folder(const char *rel)
{
    static const char want[] = ".brodalf-good-copy";
    const char *base = bd_rel_basename(rel);
    size_t m = sizeof(want) - 1;
    for (size_t i = 0; i < m; i++)
        if (tolower((unsigned char)base[i]) != want[i]) return 0;
    base += m;
    if (!*base) return 1;
    if (*base++ != '-' || !*base) return 0;
    for (; *base; base++)
        if (*base < '0' || *base > '9') return 0;
    return 1;
}

/* A recovery sheet a write cut short left under its temporary name: it
 * may hold a recovery key, so it is never backed up (U208). */
static int is_sheet_leftover(scan_ctx *c, const char *rel)
{
    size_t n = strlen(rel), m = sizeof(BD_TMP_MARKER) - 1;
    if (n <= m || strcmp(rel + n - m, BD_TMP_MARKER) != 0) return 0;
    char *full = bd_path_join(c->root, rel);
    int is = full && bd_sheet_leftover(c->cat, full);
    if (is)
        bd_logf(c->log, c->log_ctx,
                "%s is a recovery sheet that a write cut short left under a temporary name: it may hold a recovery key, so "
                "it is not backed up. Making the recovery sheet again removes it when it holds the same key; else delete it "
                "once you have a sheet of the key that works now",
                full);
    free(full);
    return is;
}

/* An older file that a catch-up put aside, or one that it or a restore had
 * half written, cut short before it was done: the file itself waits to be
 * brought here still (or it is not known yet whether it does), and what brings
 * it goes on with these. They are no
 * files of their own, nor is any moved there. */
static int is_put_aside(scan_ctx *c, const char *rel)
{
    static const char *const ENDS[] = {BD_OLDER_MARKER, BD_TMP_MARKER};
    size_t n = strlen(rel);
    for (int i = 0; i < 2; i++) {
        size_t m = strlen(ENDS[i]);
        if (n <= m || strcmp(rel + n - m, ENDS[i]) != 0) continue;
        char *of = bd_sprintf("%.*s", (int)(n - m), rel);
        const bd_known_item *k = of ? bd_known_find(&c->known, of, 0) : NULL;
        const unread_row *u = k && !(k->flags & BD_KNOWN_DELETED) ? unread_find(c, k->id) : NULL;
        free(of);
        return (u && u->why >= BD_UNREAD_OLDER_NO) || (k && c->unknown);
    }
    return 0;
}

/* Can a file of this name be the one key is of? Tells nearly every file apart
 * without its whole path being made a key. */
static int name_like(const char *name, const char *key)
{
    const char *k = bd_rel_basename(key);
    if (has_high(name) || has_high(k)) return 1;
    for (; *k; k++, name++)
        if (lower_c((unsigned char)*k) != lower_c((unsigned char)*name)) return 0;
    return !*name;
}

static int is_own_file(const scan_ctx *c, const char *rel)
{
    const char *name = bd_rel_basename(rel);
    int may = 0;
    for (int i = 0; i < c->n_own_keys && !may; i++) may = name_like(name, c->own_keys[i]);
    if (!may) return 0;
    char *full = bd_path_join(c->root, rel);
    char *k = full ? root_key(full) : NULL;
    int own = 0;
    for (int i = 0; k && !own && i < c->n_own_keys; i++) own = strcmp(k, c->own_keys[i]) == 0;
    free(full);
    free(k);
    return own;
}

static char *folder_above(const char *p);

/* path with every link on the way followed, also for a file not there yet:
 * the nearest folder above it that is there resolved (a link, another
 * drive letter for a folder, a mapped drive: bd_real_path), the rest as
 * given. NULL when nothing of it resolves. */
static char *real_of(const char *path)
{
    char *r = bd_real_path(path);
    if (r) return r;
    char *up = folder_above(path);
    for (int tries = 0; up && tries < 256; tries++) {
        char *base = bd_real_path(up);
        if (base) {
            const char *rest = path + strlen(up);
            while (*rest == '/' || *rest == '\\') rest++;
            char *out = *rest ? bd_path_join(base, rest) : base;
            if (out != base) free(base);
            free(up);
            return out;
        }
        char *next = folder_above(up);
        free(up);
        up = next;
    }
    free(up);
    return NULL;
}

/* A path's written key, made full first (a relative path is taken from the
 * working folder), and its key as the file it names (real_of). */
static int file_keys_of(const char *path, root_keys *k)
{
    char *full = bd_full_path(path);
    char *r = full ? real_of(full) : NULL;
    k->key = full ? root_key(full) : NULL;
    k->real = full ? root_key(r ? r : full) : NULL;
    free(r);
    free(full);
    if (k->key && k->real) return 1;
    keys_free(k);
    k->key = k->real = NULL;
    return 0;
}

char *bd_root_holding(bd_catalog *cat, const char *path)
{
    /* Compared as the file it names, not as text: a relative path, a link
     * or another drive letter on the way would otherwise never match
     * (critique 0.25.0, 2). */
    root_keys k;
    if (!cat || !path || !file_keys_of(path, &k)) return NULL;
    sqlite3_stmt *q;
    char *found = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE active=1 ORDER BY id", -1, &q, NULL) == SQLITE_OK) {
        while (!found && bd_row(cat, q)) {
            const char *root = (const char *)sqlite3_column_text(q, 0);
            root_keys o;
            if (root && keys_of(root, &o)) {
                if (keys_inside(&k, &o)) found = bd_strdup(root);
                keys_free(&o);
            }
        }
        sqlite3_finalize(q);
    }
    keys_free(&k);
    return found;
}

int bd_folders_overlap(const char *a, const char *b)
{
    root_keys ka, kb;
    if (!a || !b || !keys_of(a, &ka)) return 0;
    if (!keys_of(b, &kb)) {
        keys_free(&ka);
        return 0;
    }
    int r = keys_same(&ka, &kb) ? 1 : keys_inside(&ka, &kb) ? 2 : keys_inside(&kb, &ka) ? 3 : 0;
    keys_free(&ka);
    keys_free(&kb);
    return r;
}

/* The folder p is in ("C:\x" for "C:\x\y", "C:\" for "C:\x", "/" for
 * "/x"), or NULL at the top (of a drive, or of a network share). */
static char *folder_above(const char *p)
{
    size_t n = strlen(p);
    while (n > 1 && (p[n - 1] == '/' || p[n - 1] == '\\')) n--;
    size_t i = n;
    while (i > 0 && p[i - 1] != '/' && p[i - 1] != '\\') i--;
    if (i == 0 || i == n) return NULL;
    size_t keep = i;
    if (keep > 1 && !(keep == 3 && p[1] == ':')) keep--; /* the '/' after it, but not a top folder's own */
    int unc = (p[0] == '/' || p[0] == '\\') && (p[1] == '/' || p[1] == '\\');
    if (unc) { /* not above \\server\share */
        int seps = 0;
        for (size_t k = 2; k < keep; k++) seps += p[k] == '/' || p[k] == '\\';
        if (seps < 1) return NULL;
    }
    return bd_sprintf("%.*s", (int)keep, p);
}

typedef struct { const char *dir; int found; } drive_look;

static int drive_look_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    drive_look *l = ctx;
    if (!st->is_dir) return 0;
    char *f = bd_sprintf("%s/%s/%s", l->dir, rel, BD_MEDIA_FILE);
    bd_media_file mf;
    if (f && bd_media_file_read(f, &mf) == 0) l->found = 1;
    free(f);
    return l->found ? 1 : BD_WALK_SKIP;
}

char *bd_backup_drive_holding(const char *path)
{
    char *d = path ? bd_full_path(path) : NULL;
    while (d) {
        char *m = bd_path_join(d, BD_MEDIA_DIR);
        bd_stat_t st;
        if (m && bd_stat(m, &st) == 0 && st.is_dir && !st.is_link) {
            drive_look l = {m, 0};
            bd_walk(m, drive_look_cb, NULL, &l);
            if (l.found) {
                free(m);
                return d;
            }
        }
        free(m);
        char *up = folder_above(d);
        free(d);
        d = up;
    }
    return NULL;
}

int bd_key_sheet_risk(bd_catalog *cat, const char *path, char **what)
{
    *what = NULL;
    if (!cat || !path || !*path) return 0;
    char *holder = bd_root_holding(cat, path);
    if (holder) {
        *what = holder;
        return 1;
    }
    root_keys k;
    if (!file_keys_of(path, &k)) return 0;
    /* A drive or extra place of this database, where it was last seen;
     * one marked lost too: the sheet would be on it all the same. */
    int found = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT label, last_root, secondary, id FROM media WHERE last_root IS NOT NULL"
                           " AND last_root<>'' ORDER BY secondary, id",
                           -1, &q, NULL) == SQLITE_OK) {
        while (!found && bd_row(cat, q)) {
            root_keys o;
            if (!keys_of((const char *)sqlite3_column_text(q, 1), &o)) continue;
            if ((keys_same(&k, &o) || keys_inside(&k, &o)) && bd_media_is_there(cat, sqlite3_column_int64(q, 3))) {
                found = sqlite3_column_int(q, 2) ? 3 : 2;
                *what = bd_strdup(sqlite3_column_text(q, 0) ? (const char *)sqlite3_column_text(q, 0) : "");
            }
            keys_free(&o);
        }
        sqlite3_finalize(q);
    }
    /* Any other BRODALF drive (another database's, or one plugged in at
     * another letter since). */
    if (!found) {
        char *full = bd_full_path(path), *r = full ? real_of(full) : NULL;
        char *top = full ? bd_backup_drive_holding(full) : NULL;
        if (!top && r) top = bd_backup_drive_holding(r);
        if (top) {
            found = 2;
            *what = top;
        }
        free(r);
        free(full);
    }
    keys_free(&k);
    return found;
}

/* 1 if path is in an active backup root. */
static int in_a_root(bd_catalog *cat, const char *path)
{
    char *key = root_key(path);
    if (!key) return 0;
    sqlite3_stmt *q;
    int in = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE active=1", -1, &q, NULL) == SQLITE_OK) {
        while (!in && bd_row(cat, q)) {
            char *okey = root_key((const char *)sqlite3_column_text(q, 0));
            in = okey && (strcmp(key, okey) == 0 || key_inside(key, okey));
            free(okey);
        }
        sqlite3_finalize(q);
    }
    free(key);
    return in;
}

/* A link the scan does not follow: listed when what it leads to is in no
 * backup root, so nothing backs it up. */
static void note_link(scan_ctx *c, const char *rel)
{
    char *full = bd_path_join(c->root, rel);
    int hidden_system = 0;
    char *target = full ? bd_link_target(full, &hidden_system) : NULL;
    free(full);
    bd_stat_t t;
    if (!target || hidden_system || bd_stat(target, &t) != 0 || (!t.is_dir && !t.is_file) || in_a_root(c->cat, target)) {
        bd_logf(c->log, c->log_ctx, "skipped link: %s", rel);
        free(target);
        return;
    }
    c->stats->links_not_followed++;
    bd_logf(c->log, c->log_ctx, "link not followed, so %s is not backed up: %s", target, rel);
    sqlite3_reset(c->note_link);
    sqlite3_bind_int64(c->note_link, 1, c->source_id);
    sqlite3_bind_text(c->note_link, 2, rel, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(c->note_link, 3, target, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(c->note_link, 4, t.is_dir);
    sqlite3_step(c->note_link);
    free(target);
}

bd_status bd_list_links(bd_catalog *cat, bd_link_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT l.source_id, s.name, l.rel_path, l.target, l.is_dir,"
                           " EXISTS(SELECT 1 FROM settings d WHERE d.key='link_declined.'||l.target) FROM temp.links l"
                           " JOIN sources s ON s.id=l.source_id WHERE s.active=1"
                           " ORDER BY s.name COLLATE NOCASE, l.rel_path COLLATE NOCASE",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list links");
    while (bd_row(cat, q)) {
        bd_link_info info;
        info.source_id = sqlite3_column_int64(q, 0);
        info.source_name = (const char *)sqlite3_column_text(q, 1);
        info.rel_path = (const char *)sqlite3_column_text(q, 2);
        info.target = (const char *)sqlite3_column_text(q, 3);
        info.is_dir = sqlite3_column_int(q, 4);
        info.declined = sqlite3_column_int(q, 5);
        if (in_a_root(cat, info.target)) continue; /* added as a root since */
        if (fn(ctx, &info) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_link_decline(bd_catalog *cat, const char *target)
{
    sqlite3_stmt *q;
    if (!target || !*target) return bd_fail(cat, BD_ERR_INVALID, "no link target given");
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO settings(key, value) VALUES('link_declined.'||?,'1')", -1, &q, NULL) !=
        SQLITE_OK)
        return bd_fail_db(cat, "remember a link");
    sqlite3_bind_text(q, 1, target, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "remember a link");
}

char *bd_path_link_target(const char *path)
{
    bd_stat_t st;
    if (bd_stat(path, &st) != 0 || !st.is_link) return NULL;
    return bd_link_target(path, NULL);
}

static int seen_written(scan_ctx *c);
static int drop_online(scan_ctx *c, int walked);

/* What a root's scan read so far may be kept (stopped, or saved part way)
 * unless none of the files the catalog knows in it turned up: a folder
 * like that may not be the root at all, and is left as the last full scan
 * saw it. */
static int partial_keepable(scan_ctx *c)
{
    int64_t known_seen = c->stats->files_seen - c->seen_before - c->inserted_files;
    sqlite3_stmt *lq;
    int64_t last_ms = 0, had_files = 0;
    if (known_seen > 0) return 1;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT COALESCE(last_scan_ms,0) FROM sources WHERE id=?1", -1, &lq, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(lq, 1, c->source_id);
        if (sqlite3_step(lq) == SQLITE_ROW) last_ms = sqlite3_column_int64(lq, 0);
        sqlite3_finalize(lq);
    }
    for (size_t i = 0; i < c->known.n && !had_files; i++) had_files = !(c->known.v[i].flags & (BD_KNOWN_DIR | BD_KNOWN_SEEN));
    return !(last_ms > 0 && had_files);
}

/* Every few minutes a long scan keeps what it read so far and saves the
 * catalog, as a stopped scan keeps it: nothing is marked deleted and the
 * root is not counted as scanned until the walk ends, and after a crash
 * the next scan goes on from there (what was read is not read again). */
static void scan_checkpoint(scan_ctx *c)
{
    c->last_save_ms = bd_now_ms();
    /* The files with the workers are recorded first. */
    pool_collect(c, c->pool->filled, 1);
    fresh_flush(c);
    if (c->db_error || c->cancelled || !partial_keepable(c)) return;
    sqlite3_stmt *open[] = {c->find_node, c->find_parent, c->find_case, c->find_version, c->next_version_no};
    for (size_t i = 0; i < sizeof(open) / sizeof(open[0]); i++) sqlite3_reset(open[i]);
    if (seen_written(c) != 0 || drop_online(c, 1) != 0 || bd_setting_set(c->cat, c->stop_key, "1") != 0 ||
        bd_commit(c->cat) != 0) {
        c->db_error = 1;
        return;
    }
    c->checkpointed = 1;
    bd_status saved = bd_catalog_save(c->cat);
    if (saved == BD_OK)
        bd_applog("scan of %s: the catalog was saved with the %lld files read so far", c->root,
                  (long long)(c->stats->files_seen - c->seen_before));
    else
        bd_applog("scan of %s: %s part way (it is saved at the end): %s", c->root, bd_save_failed_words(saved),
                  bd_catalog_error(c->cat));
    if (bd_exec(c->cat, "BEGIN") != 0) c->db_error = 1;
    c->last_save_ms = bd_now_ms();
}

static void note_kind_changed(scan_ctx *c, const char *rel);

/* ---- Left-out files that are renamed ---------------------------------------
 *
 * A line of the skip lists names a path or a kind of name, and what it
 * leaves out can be renamed or moved: it is to stay left out, again and
 * again, and never to reach a drive under its new name, as nothing on a
 * drive is ever deleted (critique 0.26.0, 9). So what each line the user
 * added leaves out is kept by its number on the disk (bd_file_ident), and a
 * file or folder new to the catalog with that number is it, once nothing
 * with that number is at its old path (else the new one is a hard link, a
 * file of its own to the user). Only a line that says the name itself is
 * followed. A name with a wildcard (*.wip, *.part), like BRODALF's own
 * default lines, is for files as they are worked on, whose new name is
 * often the real one: left out under that too, a file would never be
 * backed up while every view says all is safe. */

/* The rule says the name of what it leaves out, with no wildcard in it:
 * /Secret/, Docs/key.txt, Private/. */
static int names_one(const skip_rule *r)
{
    const char *name = strrchr(r->pat, '/');
    return !strpbrk(name ? name + 1 : r->pat, "*?");
}

/* The first rule names_one is true of that leaves key itself out, or NULL. */
static const skip_rule *skip_rule_naming(const skip_list *l, const char *key, int is_dir)
{
    for (int i = 0; i < l->n; i++) {
        skip_list one = {&l->rules[i], 1, NULL};
        if (names_one(&l->rules[i]) && skip_one_key(&one, key, is_dir)) return &l->rules[i];
    }
    return NULL;
}

/* The first rule that leaves the folder key itself out and is none of those
 * BRODALF starts with, or NULL. */
static const skip_rule *skip_rule_added(const skip_list *l, const char *key)
{
    int at = skip_rule_for(l, key, 1);
    for (int i = at < 0 ? l->n : at; i < l->n; i++) {
        skip_list one = {&l->rules[i], 1, NULL};
        if ((i == at || skip_one_key(&one, key, 1)) && !skip_has_line(DEFAULT_SKIP, l->rules[i].line, l->rules[i].line_len)) return &l->rules[i];
    }
    return NULL;
}

static int64_t left_out_mtime(const bd_stat_t *st, int64_t made)
{
    return made ? 0 : st->mtime_ns; /* only where nothing better tells one from another */
}

static int kept_begin(scan_ctx *c)
{
    sqlite3_stmt *q;
    if (bd_exec(c->cat, "DELETE FROM temp.left_out_now") != 0) return -1;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT 1 FROM temp.left_out_was LIMIT 1", -1, &q, NULL) != SQLITE_OK) return -1;
    c->any_was = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return 0;
}

/* rel is left out: kept, when a line the user added says its name, and so to
 * be followed; and a folder that another line of theirs leaves out, or whose
 * number cannot be read, to be shown (bd_tree_children), with no number. */
static void keep_left_out(scan_ctx *c, const char *rel, const bd_stat_t *st)
{
    if (!c->kept) return;
    char *fold = NULL;
    const char *key = skip_key(rel, &fold);
    int own = 1;
    const skip_rule *r = skip_rule_naming(c->own_skip, key, st->is_dir);
    if (!r && (r = skip_rule_naming(c->skip, key, st->is_dir)) != NULL) {
        own = 0;
        if (skip_has_line(DEFAULT_SKIP, r->line, r->line_len)) r = NULL;
    }
    int named = r != NULL;
    if (!r && st->is_dir) {
        own = (r = skip_rule_added(c->own_skip, key)) != NULL;
        if (!r) r = skip_rule_added(c->skip, key);
    }
    free(fold);
    if (!r) return;
    char id[40] = "", pk[33];
    int64_t made = 0;
    char *full = named ? bd_path_join(c->root, rel) : NULL;
    int known = full && bd_file_ident(full, id, &made) == 0;
    free(full);
    if (!known) {
        if (!st->is_dir) return;
        id[0] = '\0';
        made = 0;
    }
    bd_text_key(rel, pk);
    sqlite3_reset(c->kept_now);
    sqlite3_bind_text(c->kept_now, 1, pk, -1, SQLITE_TRANSIENT);
    sqlite3_step(c->kept_now);
    sqlite3_stmt *const two[] = {c->kept_find, c->kept_set};
    for (int k = 0; k < 2; k++) { /* written only when it is not there as it is */
        sqlite3_stmt *q = two[k];
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, c->source_id);
        sqlite3_bind_text(q, 2, pk, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 3, id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(q, 4, made);
        sqlite3_bind_int64(q, 5, known ? left_out_mtime(st, made) : 0);
        sqlite3_bind_int(q, 6, st->is_dir);
        sqlite3_bind_int(q, 7, own);
        sqlite3_bind_text(q, 8, r->line, (int)r->line_len, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 9, rel, -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(q);
        sqlite3_reset(q);
        if (rc == SQLITE_ROW) return;
    }
}

/* What was kept of this root and is not left out any more, or not there:
 * forgotten, once the whole root was looked through. 0, or -1. */
static int kept_end(scan_ctx *c)
{
    if (!c->kept || c->failed_len) return 0;
    static const char *const sql[] = {
        "SELECT 1 FROM left_out_items WHERE source_id=?1 AND path_key NOT IN (SELECT path_key FROM temp.left_out_now) LIMIT 1",
        "DELETE FROM left_out_items WHERE source_id=?1 AND path_key NOT IN (SELECT path_key FROM temp.left_out_now)",
    };
    for (int k = 0; k < 2; k++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(c->cat->db, sql[k], -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(q, 1, c->source_id);
        int rc = sqlite3_step(q);
        sqlite3_finalize(q);
        if (rc != SQLITE_ROW) return rc == SQLITE_DONE ? 0 : -1;
    }
    return 0;
}

/* Is what has this number still where it was left out: rel in root src? */
static int still_there(bd_catalog *cat, int64_t src, const char *rel, const char *id, int64_t made)
{
    sqlite3_stmt *q;
    char *path = NULL;
    if (!rel || sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, src);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
        path = bd_path_join((const char *)sqlite3_column_text(q, 0), rel);
    sqlite3_finalize(q);
    char now[40];
    int64_t now_made = 0;
    int there = path && bd_file_ident(path, now, &now_made) == 0 && strcmp(now, id) == 0 && now_made == made;
    free(path);
    return there;
}

/* Is anything at rel in root src? */
static int path_there(bd_catalog *cat, int64_t src, const char *rel)
{
    sqlite3_stmt *q;
    char *path = NULL;
    if (!rel || sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, src);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
        path = bd_path_join((const char *)sqlite3_column_text(q, 0), rel);
    sqlite3_finalize(q);
    bd_stat_t st;
    int there = path && bd_stat(path, &st) == 0;
    free(path);
    return there;
}

/* 1 when rel, which no line leaves out and the catalog does not know, is
 * what a line left out under another name at the last scan. It is noted
 * (follow_renamed_out), and skipped with 1; with 0 it is read all the same:
 * a path in this root's own list, whose copies' history goes with it. */
static int renamed_left_out(scan_ctx *c, const char *rel, const bd_stat_t *st)
{
    if (!c->kept) return 0;
    char id[40], pk[33] = "";
    int64_t made = 0;
    char *full = bd_path_join(c->root, rel);
    int known = full && bd_file_ident(full, id, &made) == 0;
    free(full);
    if (!known) return 0;
    char *line = NULL, *was = NULL;
    int own = 0, again = 0;
    sqlite3_reset(c->was_find);
    sqlite3_bind_text(c->was_find, 1, id, -1, SQLITE_TRANSIENT);
    while (!line && bd_row(c->cat, c->was_find)) {
        if (sqlite3_column_int(c->was_find, 2) != st->is_dir || sqlite3_column_int64(c->was_find, 0) != made ||
            sqlite3_column_int64(c->was_find, 1) != left_out_mtime(st, made))
            continue;
        /* In another backup root it was put where files are backed up: that
         * is taken as meant. */
        int64_t src = sqlite3_column_int64(c->was_find, 3);
        if (src != c->source_id) continue;
        /* Where it was: its line was taken off the list since. */
        if (!pk[0]) bd_text_key(rel, pk);
        if (strcmp((const char *)sqlite3_column_text(c->was_find, 4), pk) == 0) continue;
        /* Still there under its old name: this is another name of it. */
        if (still_there(c->cat, src, (const char *)sqlite3_column_text(c->was_find, 7), id, made)) continue;
        own = sqlite3_column_int(c->was_find, 5);
        again = path_there(c->cat, src, (const char *)sqlite3_column_text(c->was_find, 7));
        const char *l = (const char *)sqlite3_column_text(c->was_find, 6);
        char *list = own ? bd_source_skip_get(c->cat, src) : bd_skip_list_get(c->cat);
        if (list && l && *l && skip_has_line(list, l, strlen(l))) {
            line = bd_strdup(l);
            was = bd_strdup((const char *)sqlite3_column_text(c->was_find, 7));
        }
        free(list);
    }
    sqlite3_reset(c->was_find);
    if (!line) return 0;
    renamed_out *more = realloc(c->renamed, (c->n_renamed + 1) * sizeof(*more));
    char *copy = bd_strdup(rel);
    if (!more || !copy) {
        if (more) c->renamed = more;
        free(copy);
        free(line);
        free(was);
        return 1; /* not copied, at least */
    }
    c->renamed = more;
    renamed_out *r = &c->renamed[c->n_renamed++];
    r->rel = copy;
    r->line = line;
    r->was = was;
    r->is_dir = st->is_dir;
    r->from_own = own;
    r->own = own && names_path(line);
    r->again = again;
    r->read = r->own;
    return !r->read;
}

static int64_t drop_left_out(bd_catalog *cat, int64_t src, const skip_list *own, bd_log_fn log, void *log_ctx);

/* What renamed_left_out found stays left out where it is now: the line in
 * the root's own list that named it names its new path, or one is added
 * there (another list, a line for a kind of name, or one whose path is
 * taken by something else now, as when a program saves a file anew, stays
 * as it is). What
 * was read of it is taken out of the catalog again. */
static void follow_renamed_out(scan_ctx *c)
{
    followed_list lines = {0};
    if (c->n_renamed) followed_read(c->cat, c->source_id, &lines);
    for (size_t i = 0; i < c->n_renamed; i++) {
        const renamed_out *r = &c->renamed[i];
        size_t rl = strlen(r->rel);
        const char *qt = r->rel[rl - 1] == ' ' || r->rel[rl - 1] == '\t' ? "\"" : ""; /* as bd_leave_out writes it */
        char *now = bd_sprintf("%s/%s%s%s", qt, r->rel, r->is_dir ? "/" : "", qt);
        char *list = bd_source_skip_get(c->cat, c->source_id);
        char *next = now && list ? malloc(strlen(list) + strlen(now) + 3) : NULL;
        int done = 0;
        if (next) {
            size_t len = 0;
            for (const char *p = list; *p;) {
                const char *e = strchr(p, '\n');
                size_t n = e ? (size_t)(e - p) : strlen(p);
                char *one = bd_sprintf("%.*s", (int)n, p);
                if (r->own && !r->again && !done && one && strspn(one, " \t\r") < n && skip_has_line(one, r->line, strlen(r->line))) {
                    len += (size_t)sprintf(next + len, "%s", now);
                    done = 1;
                } else {
                    memcpy(next + len, p, n);
                    len += n;
                }
                free(one);
                if (!e) break;
                next[len++] = '\n';
                p = e + 1;
            }
            next[len] = '\0';
            if (!done) sprintf(next + len, "%s%s\n", len && next[len - 1] != '\n' ? "\n" : "", now);
            int instead = done;
            done = own_put(c->cat, c->source_id, next) == BD_OK;
            if (done && instead) {
                followed_renamed(&lines, r->line, now);
            } else if (done) {
                /* It stands for the line that left it out, or for the one that
                 * stood for. */
                const followed *f = r->from_own ? followed_of(&lines, r->line) : NULL;
                char own = f ? f->own : r->from_own ? 'o' : 'a';
                int is_dir = f ? f->is_dir : r->is_dir;
                char *from = bd_strdup(f ? f->from : r->line), *place = bd_strdup(f ? f->place : r->was ? r->was : "");
                if (from && place) followed_add(&lines, now, own, from, place, is_dir);
                free(from);
                free(place);
            }
            followed_write(c->cat, c->source_id, &lines);
        }
        if (now) {
            if (done) {
                c->stats->marks_moved++;
                if (r->own && !r->again) bd_logf(c->log, c->log_ctx, "left out still, where it is now: %s (was %s)", now, r->line);
                else
                    bd_logf(c->log, c->log_ctx, "left out still under its new name: %s (the line %s left it out before; once that is taken "
                                                "off its list, this one goes too)", now, r->line);
            } else {
                /* No room for the line: held back at every scan. */
                c->stats->marks_lost++;
                bd_logf(c->log, c->log_ctx, "%s was left out by the line %s under another name, so it is not backed up, but the new "
                                            "name could not be added to this backup root's own skip list, which is full: make room "
                                            "in it, or say there that it is left out", now, r->line);
            }
            skip_list own;
            skip_parse(now, &own);
            int64_t dropped = r->read ? drop_left_out(c->cat, c->source_id, &own, c->log, c->log_ctx) : 0;
            skip_free(&own);
            c->stats->files_new -= dropped;
            if (c->stats->files_new < 0) c->stats->files_new = 0;
            c->stats->skipped += dropped;
            c->dropped += dropped;
            c->inserted_files -= dropped < c->inserted_files ? dropped : c->inserted_files;
            /* Kept as it is now, for the next time it is renamed; one that
             * has no line is found again by what was kept of it. */
            char *full = bd_path_join(c->root, r->rel);
            bd_stat_t st;
            if (done && full && bd_stat(full, &st) == 0) {
                const skip_list *was = c->own_skip;
                skip_list one;
                skip_parse(now, &one);
                c->own_skip = &one;
                keep_left_out(c, r->rel, &st);
                c->own_skip = was;
                skip_free(&one);
            }
            free(full);
        }
        /* What is kept under the old name goes at the end (kept_end), but
         * for one with no line now. */
        if (!done) c->failed_len ? (void)0 : (void)bd_exec(c->cat, "INSERT OR IGNORE INTO temp.left_out_now(path_key)"
                                                                   " SELECT path_key FROM left_out_items");
        free(next);
        free(list);
        free(now);
    }
    followed_free(&lines);
}

static void note_kind_changed(scan_ctx *c, const char *rel);

/* Something new is at rel, a folder (is_dir) or a file. A file and a folder
 * of one name have a row each, so that neither takes the other's history:
 * the other one (node_id, at its path other), in the database until now, is
 * gone from the disk, and the end of the scan marks it deleted, with what
 * was in it. It was not lost from its root (U03): kind_paths. */
static void kind_changed(scan_ctx *c, int64_t node_id, const char *other, int is_dir)
{
    note_kind_changed(c, other);
    if (!is_dir) return;
    /* Said at the end, when the file is not found moved. */
    sqlite3_reset(c->note_kind);
    sqlite3_bind_int64(c->note_kind, 1, node_id);
    sqlite3_step(c->note_kind);
}

/* The same, asking the catalog. key: rel as bd_path_key gives it, or NULL. */
static void note_other_kind(scan_ctx *c, const char *rel, const char *key, int is_dir)
{
    sqlite3_stmt *q = key ? c->other_kind_fold : c->other_kind;
    sqlite3_reset(q);
    sqlite3_bind_int64(q, 1, c->source_id);
    sqlite3_bind_text(q, 2, key ? key : rel, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(q, 3, is_dir ? 0 : 1);
    if (sqlite3_step(q) == SQLITE_ROW)
        kind_changed(c, sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), is_dir);
    sqlite3_reset(q);
}

/* The folder rel has the row node_id from now on. 0, or -1 (db_error set). */
static int folder_has(scan_ctx *c, const char *rel, int64_t node_id)
{
    forget_parent(c);
    if (c->only_some || bd_known_put_folder(&c->known, rel, strlen(rel), node_id) == 0) return 0;
    c->db_error = 1;
    return -1;
}

/* The checksum of a version: 1, or 0 when there is none. */
static int hash_on_record(scan_ctx *c, int64_t version_id, char out[BD_HASH_HEX_LEN + 1])
{
    sqlite3_reset(c->find_hash);
    sqlite3_bind_int64(c->find_hash, 1, version_id);
    const char *h = sqlite3_step(c->find_hash) == SQLITE_ROW ? (const char *)sqlite3_column_text(c->find_hash, 0) : NULL;
    if (h) snprintf(out, BD_HASH_HEX_LEN + 1, "%s", h);
    sqlite3_reset(c->find_hash);
    return h != NULL;
}

static void scan_error(void *ctx, const char *path, const char *message);

/* What the catalog has of what is at a path now. */
typedef struct {
    int64_t node_id; /* 0: nothing */
    int64_t parent, version_id, size, mtime_ns, btime_ns, ctime_ns, attrs;
    uint32_t flags;      /* BD_KNOWN_* */
    bd_known_item *item; /* NULL with only_some */
} had_row;

static void had_of(had_row *h, bd_known_item *k)
{
    h->node_id = k->id;
    h->parent = k->parent_id;
    h->version_id = k->version_id;
    h->size = k->size;
    h->mtime_ns = k->mtime_ns;
    h->btime_ns = k->btime_ns;
    h->ctime_ns = k->ctime_ns;
    h->attrs = k->attrs;
    h->flags = k->flags;
    h->item = k;
}

/* The same from a row asked for: SQL_HAD's columns. */
#define SQL_HAD "SELECT id, parent_id, current_version_id, size, mtime_ns, btime_ns, ctime_ns, attrs, deleted, left_out, deleted_ack," \
                " unread, cloud, efs<>0 OR data_bytes IS NOT NULL, rel_path FROM nodes"
static void had_read(had_row *h, sqlite3_stmt *q, int is_dir)
{
    memset(h, 0, sizeof(*h));
    h->node_id = sqlite3_column_int64(q, 0);
    h->parent = sqlite3_column_int64(q, 1);
    h->version_id = sqlite3_column_int64(q, 2);
    h->size = sqlite3_column_int64(q, 3);
    h->mtime_ns = sqlite3_column_int64(q, 4);
    h->btime_ns = sqlite3_column_int64(q, 5);
    h->ctime_ns = sqlite3_column_int64(q, 6);
    h->attrs = sqlite3_column_int64(q, 7);
    int cloud = sqlite3_column_int(q, 12);
    h->flags = (is_dir ? BD_KNOWN_DIR : 0) | (sqlite3_column_int(q, 8) ? BD_KNOWN_DELETED : 0) |
               (sqlite3_column_int(q, 9) ? BD_KNOWN_LEFT_OUT : 0) | (sqlite3_column_int(q, 10) ? BD_KNOWN_ACK : 0) |
               (sqlite3_column_int(q, 11) ? BD_KNOWN_UNREAD : 0) | (cloud == 1 ? BD_KNOWN_CLOUD : cloud ? BD_KNOWN_CLOUD_CHANGED : 0) |
               (sqlite3_column_type(q, 6) != SQLITE_NULL ? BD_KNOWN_CTIME : 0) | (sqlite3_column_int(q, 13) ? BD_KNOWN_TRAITS : 0);
}

/* The folder is is the one the catalog had as was. 0, or -1 without memory. */
static int recased_add(scan_ctx *c, const char *was, const char *is)
{
    if (c->n_recased + 2 > c->cap_recased) {
        size_t cap = c->cap_recased ? c->cap_recased * 2 : 16;
        char **v = realloc(c->recased, cap * sizeof(*v));
        if (!v) return -1;
        c->recased = v;
        c->cap_recased = cap;
    }
    char *a = bd_strdup(was), *b = bd_strdup(is);
    if (!a || !b) { free(a); free(b); return -1; }
    c->recased[c->n_recased++] = a;
    c->recased[c->n_recased++] = b;
    return 0;
}

/* What is in a folder now written in other letter case and was not met there,
 * as it was deleted, say, follows: every list and --path names it alike.
 * After the walk, which knows them by the paths they had (c->known). 0, or
 * -1 (db_error set). */
static int recased_write(scan_ctx *c)
{
    sqlite3_stmt *q = NULL;
    if (!c->n_recased) return 0;
    int ok = sqlite3_prepare_v2(c->cat->db, "UPDATE OR IGNORE nodes SET rel_path=?1||substr(rel_path,length(?2)+1) WHERE source_id=?3"
                                            " AND rel_path>?2||'/' AND rel_path<?2||'0'", -1, &q, NULL) == SQLITE_OK;
    for (size_t i = 0; ok && i < c->n_recased; i += 2) {
        sqlite3_reset(q);
        sqlite3_bind_text(q, 1, c->recased[i + 1], -1, SQLITE_STATIC);
        sqlite3_bind_text(q, 2, c->recased[i], -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, c->source_id);
        ok = sqlite3_step(q) == SQLITE_DONE;
    }
    sqlite3_finalize(q);
    if (ok) return 0;
    c->db_error = 1;
    return -1;
}

/* The same name in other letter case, in the catalog and not found yet in
 * this scan: 1, with had what it was, and *was a folder's path then. key:
 * rel as bd_path_key gives it. */
static int find_in_other_case(scan_ctx *c, const char *key, int is_dir, had_row *had, char **was)
{
    sqlite3_stmt *q = c->find_case;
    int found = 0;
    sqlite3_reset(q);
    sqlite3_bind_int64(q, 1, c->source_id);
    sqlite3_bind_text(q, 2, key, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(q, 3, c->scan_ms);
    sqlite3_bind_int(q, 4, is_dir);
    while (!found && sqlite3_step(q) == SQLITE_ROW) {
        had_read(had, q, is_dir);
        int seen = 0;
        if (c->only_some) {
            for (size_t i = 0; i < c->n_seen && !seen; i++) seen = c->seen[i] == had->node_id;
        } else {
            had->item = bd_known_find(&c->known, (const char *)sqlite3_column_text(q, 14), is_dir);
            seen = had->item && (had->item->flags & BD_KNOWN_SEEN);
        }
        found = !seen;
        if (found && is_dir) *was = bd_strdup((const char *)sqlite3_column_text(q, 14));
    }
    sqlite3_reset(q);
    if (!found) memset(had, 0, sizeof(*had));
    return found;
}

/* Found where it was and as it was: nothing in its row changes. A scan that
 * finds nothing changed writes next to nothing; what it saw is kept aside,
 * for the files no longer there. 0, or -1 (db_error set). */
static int note_as_it_was(scan_ctx *c, const had_row *had)
{
    if (had->item) {
        had->item->flags |= BD_KNOWN_SEEN;
        return 0;
    }
    if (c->n_seen == c->cap_seen) {
        size_t cap = c->cap_seen ? c->cap_seen * 2 : 32;
        int64_t *more = realloc(c->seen, cap * sizeof(*more));
        if (!more) { c->db_error = 1; return -1; }
        c->seen = more;
        c->cap_seen = cap;
    }
    c->seen[c->n_seen++] = had->node_id;
    return 0;
}

/* A cloud file that is not on this PC would be downloaded by reading it. It
 * is left alone: the catalog keeps what it knew, and nothing is marked
 * deleted. */
static int scan_online(scan_ctx *c, const char *rel, int64_t node_id, const had_row *had, int changed)
{
    if (!c->stats->files_online_only++)
        bd_logf(c->log, c->log_ctx, "files that are online-only (in the cloud, not on this PC) are skipped, not downloaded");
    /* Known, but not as the catalog has it: edited on another device. */
    if (changed) {
        c->stats->files_cloud_changed++;
        bd_logf(c->log, c->log_ctx, "online-only, changed in the cloud and not backed up: %s", rel);
    } else {
        bd_logf(c->log, c->log_ctx, "online-only, skipped: %s", rel);
    }
    /* Written only when it differs from what the last scan noted: the
     * marks of the files not found online-only again go at the end. */
    if (!(had->flags & (changed ? BD_KNOWN_CLOUD_CHANGED : BD_KNOWN_CLOUD))) {
        sqlite3_reset(c->note_online);
        sqlite3_bind_int64(c->note_online, 1, node_id);
        sqlite3_bind_int(c->note_online, 2, 1 + changed);
        sqlite3_step(c->note_online);
    }
    if ((had->flags & BD_KNOWN_UNREAD) && unread_clear(c, node_id) != 0) return 1; /* the cloud's own mark says it */
    if (had->item) had->item->flags |= BD_KNOWN_ONLINE;
    return 0;
}

/* One file or folder. had: what the catalog has at rel, itself. parent: the
 * node of the folder it is in (0: the root, or none). other: the catalog has
 * a file there where this is a folder, or the other way round, not deleted:
 * its node; 0 none; -1 not known, to be asked for. */
static int scan_item(scan_ctx *c, const char *rel, const char *skey, const bd_stat_t *st, had_row *had, int64_t parent, int64_t other)
{
    if (bd_cancelled(c->cat)) { c->cancelled = 1; return 1; }
    if (c->save_every < 0 || (!(c->until_look++ & 31) && bd_now_ms() - c->last_save_ms >= c->save_every)) {
        scan_checkpoint(c);
        if (c->db_error) return 1;
    }
    if (st->is_link) {
        c->stats->skipped_links++;
        note_link(c, rel);
        return 0;
    }
    if (!st->is_dir && !st->is_file) return 0;
    /* Parent folders on the skip lists were never entered. */
    if (skip_one_key(c->skip, skey, st->is_dir) || skip_one_key(c->own_skip, skey, st->is_dir)) {
        c->stats->skipped++;
        keep_left_out(c, rel, st);
        return st->is_dir ? BD_WALK_SKIP : 0;
    }
    /* (What enter_folder kept out stays out: nothing in it is told.) */
    if (st->is_dir && (c->kept_out || is_own_store(c, rel) || is_good_copy_folder(rel))) return BD_WALK_SKIP;
    if (st->is_file && is_own_file(c, rel)) return 0;
    if (st->is_file && is_sheet_leftover(c, rel)) return 0;
    if (st->is_file && is_put_aside(c, rel)) return 0;

    /* Found where it was and as it was: nothing in its row changes. */
    int as_it_was = had->node_id && had->parent == parent && !(had->flags & (BD_KNOWN_DELETED | BD_KNOWN_ACK)) &&
                    (!st->btime_ns || st->btime_ns == had->btime_ns) && had->attrs == st->attrs;
    /* Where names ignore case (Windows), Photo.JPG that is now photo.jpg
     * was renamed: keep its node, versions and copies under the new name.
     * With nothing of the root in the catalog there is nothing to find. */
    char *key = had->node_id ? NULL : bd_path_key(rel), *was = NULL;
    int any_known = c->only_some || c->known.n;
    if (key && any_known && find_in_other_case(c, key, st->is_dir, had, &was)) {
        if (was && recased_add(c, was, rel) != 0) { free(was); free(key); c->db_error = 1; return 1; }
        free(was);
        sqlite3_reset(c->rename_node);
        sqlite3_bind_text(c->rename_node, 1, rel, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(c->rename_node, 2, bd_rel_basename(rel), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(c->rename_node, 3, had->node_id);
        if (sqlite3_step(c->rename_node) != SQLITE_DONE) { free(key); c->db_error = 1; return 1; }
        if (st->is_dir && folder_has(c, rel, had->node_id) != 0) { free(key); return 1; }
    }
    /* 2: it was never deleted, a skip rule left it out. */
    int was_deleted = !(had->flags & BD_KNOWN_DELETED) ? 0 : had->flags & BD_KNOWN_LEFT_OUT ? 2 : 1;
    /* Left out under the name it had: still left out, and not read. */
    if (c->any_was && (!had->node_id || was_deleted) && renamed_left_out(c, rel, st)) {
        free(key);
        c->stats->skipped++;
        return st->is_dir ? BD_WALK_SKIP : 0;
    }
    if ((!had->node_id || was_deleted) && any_known) {
        if (key || other < 0) note_other_kind(c, rel, key, st->is_dir);
        else if (other) kind_changed(c, other, rel, st->is_dir);
    }

    if (st->is_dir) c->stats->dirs_seen++;
    else c->stats->files_seen++;
    bd_report(c->cat, c->stats->files_seen, rel, 0);

    int64_t node_id = had->node_id;
    int online = st->online_only || (bd_test_online_only && st->is_file && bd_rel_ends_with(rel, bd_test_online_only));
    if (!node_id) {
        /* A file that will be read gets its row once it is (fresh_add). */
        if (st->is_dir || online) {
            node_id = insert_new(c, rel, key, parent, st->is_dir, st->btime_ns, st->attrs);
            if (!node_id || (st->is_dir && folder_has(c, rel, node_id) != 0)) { free(key); return 1; }
        }
        if (!st->is_dir) c->inserted_files++;
    } else if (as_it_was) {
        if (note_as_it_was(c, had) != 0) { free(key); return 1; }
    } else {
        sqlite3_reset(c->put_in);
        bind_parent(c->put_in, 1, parent);
        sqlite3_bind_int64(c->put_in, 2, node_id);
        if (sqlite3_step(c->put_in) != SQLITE_DONE) { free(key); c->db_error = 1; return 1; }
        sqlite3_reset(c->touch_node);
        sqlite3_bind_int64(c->touch_node, 2, c->scan_ms);
        sqlite3_bind_int64(c->touch_node, 3, st->btime_ns);
        sqlite3_bind_int64(c->touch_node, 4, node_id);
        sqlite3_bind_int64(c->touch_node, 5, st->attrs);
        if (sqlite3_step(c->touch_node) != SQLITE_DONE) { free(key); c->db_error = 1; return 1; }
        if (had->item) had->item->flags |= BD_KNOWN_SEEN | BD_KNOWN_WRITTEN;
    }
    if (st->is_dir) { free(key); return 0; }

    int had_ctime = (had->flags & BD_KNOWN_CTIME) != 0;
    int64_t old_ctime = had->ctime_ns;
    int is_new = !had->version_id; /* no version yet: first read now */
    int bitrot = 0, turn = 0;
    char on_record[BD_HASH_HEX_LEN + 1];
    int64_t ctime_ns = c->no_ctime ? 0 : bd_change_time_as(st->ctime_ns);
    /* Its change time is not the one it had when it was read. One not known
     * then, or not known now, says as little: that is no sign that nothing
     * changed. Not known either time (FAT, exFAT), it is read in its turn. */
    int ctime_moved = ctime_ns ? !had_ctime || old_ctime != ctime_ns : had_ctime && !read_last(old_ctime, 1);
    /* Nor does a write through a memory map move any time of it on NTFS, but
     * the disk's journal has it: as good a sign. */
    int rewritten = !ctime_moved && c->said_rewritten;
    ctime_moved |= rewritten;
    /* What matters when it is copied, kept for it; a cloud file not on
     * this PC is left as it was. */
    int efs = st->efs || (bd_test_efs && bd_rel_ends_with(rel, bd_test_efs));
    int64_t data = -1;
    if (!online && (st->sparse || efs || (had->flags & BD_KNOWN_TRAITS))) {
        traits_row traits = {0, 0, 0, -1};
        if (had->flags & BD_KNOWN_TRAITS) read_traits(c, node_id, &traits);
        data = data_of(c, rel, st, &traits,
                       is_new || had->size != st->size || had->mtime_ns != st->mtime_ns || ctime_moved);
        if (node_id && note_traits(c, node_id, st->size, &traits, data, efs) != 0) { free(key); return 1; }
    }
    if (!is_new && had->size == st->size && had->mtime_ns == st->mtime_ns) {
        /* The same size and modified time. If its change time moved, the
         * contents may have changed with the modified time put back (some
         * programs do that, VeraCrypt containers by default): read it again
         * as a changed file. The same checksum is no new version. So is one
         * with the mark that says so (CTIME_RACY), one of which an older
         * version was here, and, on a disk that keeps none, one whose turn
         * it is, or that keeps its size and date (few, but big). A cloud
         * file is never read here. */
        const unread_row *waits = had->flags & BD_KNOWN_UNREAD ? unread_find(c, node_id) : NULL;
        int read_now = !st->online_only && (ctime_moved || (waits && waits->why >= BD_UNREAD_OLDER_NO));
        if (!read_now && !ctime_ns && !st->online_only && !online) {
            turn = (c->bitrot || (had->flags & BD_KNOWN_TURN) || is_container(c->root, rel, st->size)) &&
                   hash_on_record(c, had->version_id, on_record);
            if (!turn) c->stats->files_by_date++;
            read_now = turn;
        }
        if (!read_now) {
            if ((had->flags & BD_KNOWN_UNREAD) && unread_clear(c, node_id) != 0) { free(key); return 1; }
            if (!c->bitrot || st->online_only || !hash_on_record(c, had->version_id, on_record)) {
                if (was_deleted) count_back(c, was_deleted); /* back where it once was, as it was */
                free(key);
                return 0;
            }
            bitrot = 1;
        }
    }
    if (online) {
        free(key);
        return scan_online(c, rel, node_id, had, !is_new);
    }

    hash_job j;
    memset(&j, 0, sizeof(j));
    if (bitrot || turn) memcpy(j.expect, on_record, sizeof(j.expect));
    j.turn = turn;
    j.item = turn ? had->item : NULL;
    j.key = key;
    j.full = bd_path_join(c->root, rel);
    j.rel = bd_strdup(rel);
    if (!j.full || !j.rel) {
        /* It has its row all the same, as one not read. */
        if (!node_id) insert_new(c, rel, key, parent, 0, st->btime_ns, st->attrs);
        job_free(&j);
        c->stats->errors++;
        bd_logf(c->log, c->log_ctx, "cannot read %s; keeping what the catalog already knows", rel);
        return c->db_error;
    }
    /* A file in use is read from its shadow copy, when the user had one taken. */
    j.path = bd_substitute_for(c->cat, j.full);
    if (!j.path && bd_test_in_use && bd_rel_ends_with(rel, bd_test_in_use)) {
        j.path = bd_sprintf("%s.held-open", j.full);
        j.test_in_use = 1;
    }
    if (!j.path && bd_test_unreadable && bd_rel_ends_with(rel, bd_test_unreadable))
        j.path = bd_sprintf("%s.cannot-be-read", j.full); /* not there: reading it fails */
    if (!j.path) j.path = bd_test_efs_read_path(j.full, efs);
    if (!j.path) j.path = j.full;
    j.efs = efs;
    j.is_new = is_new;
    j.was_deleted = was_deleted;
    j.node_id = node_id;
    j.parent = parent;
    j.attrs = st->attrs;
    j.data = data;
    j.old_version = had->version_id;
    j.size = st->size;
    j.mtime_ns = st->mtime_ns;
    j.btime_ns = st->btime_ns;
    j.ctime_ns = ctime_ns;
    j.old_ctime = old_ctime;
    j.had_ctime = had_ctime;
    j.bitrot = bitrot;
    j.rewritten = rewritten;
    if (pool_submit(c, &j) != 0) {
        read_job(&j);
        apply_hash(c, &j);
    }
    return c->db_error || c->cancelled ? 1 : 0;
}

/* only_some: a file or folder the catalog is asked for (as bd_walk_cb). */
static int scan_entry(void *ctx, const char *rel, const bd_stat_t *st)
{
    scan_ctx *c = ctx;
    had_row had = {0};
    if (st->is_dir || st->is_file) {
        sqlite3_reset(c->find_node);
        sqlite3_bind_int64(c->find_node, 1, c->source_id);
        sqlite3_bind_text(c->find_node, 2, rel, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(c->find_node, 3, st->is_dir ? 1 : 0);
        if (sqlite3_step(c->find_node) == SQLITE_ROW) had_read(&had, c->find_node, st->is_dir);
        sqlite3_reset(c->find_node);
    }
    char *fold = NULL;
    const char *key = c->skip->n || c->own_skip->n ? skip_key(rel, &fold) : rel;
    int r = scan_item(c, rel, key, st, &had, lookup_parent(c, rel), -1);
    free(fold);
    return r;
}

/* Is a folder to be read? Asked by the threads that read ahead: what is on
 * the skip lists, and BRODALF's own folders, are not. scan_item says so
 * again, and counts them. */
static int enter_folder(void *ctx, const char *rel, const bd_walk_entry *e)
{
    const scan_ctx *c = ctx;
    (void)e;
    char *fold = NULL;
    const char *key = c->skip->n || c->own_skip->n ? skip_key(rel, &fold) : rel;
    int out = skip_one_key(c->skip, key, 1) || skip_one_key(c->own_skip, key, 1);
    free(fold);
    return !out && !is_good_copy_folder(rel) && !is_own_store(c, rel);
}

/* A path put together: the folder's, and room for a name after it. */
typedef struct {
    char *s;
    size_t folder, cap;
} path_buf;

static int path_folder(path_buf *b, const char *folder)
{
    size_t n = strlen(folder);
    if (n + 2 > b->cap) {
        char *more = realloc(b->s, n + 512);
        if (!more) return -1;
        b->s = more;
        b->cap = n + 512;
    }
    memcpy(b->s, folder, n);
    if (n) b->s[n++] = '/';
    b->folder = n;
    return 0;
}

static const char *path_name(path_buf *b, const char *name, size_t len)
{
    if (b->folder + len + 1 > b->cap) {
        size_t cap = (b->folder + len + 1) * 2;
        char *more = realloc(b->s, cap);
        if (!more) return NULL;
        b->s = more;
        b->cap = cap;
    }
    memcpy(b->s + b->folder, name, len);
    b->s[b->folder + len] = '\0';
    return b->s;
}

/* A file as it was read last, and what reading it again costs. */
typedef struct {
    int64_t at, cost;
    bd_known_item *item;
} turn_of;

static int cmp_turn(const void *a, const void *b)
{
    const turn_of *x = a, *y = b;
    return x->at != y->at ? (x->at < y->at ? -1 : 1) : x->item < y->item ? -1 : x->item > y->item;
}

/* Marks the files that this scan reads again though they look as they were
 * (BD_KNOWN_TURN). 0, or -1 out of memory. */
static int turns_plan(scan_ctx *c)
{
    bd_known *k = &c->known;
    sqlite3_stmt *q;
    int64_t last = 0, total = 0;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT COALESCE(last_scan_ms,0) FROM sources WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, c->source_id);
        if (sqlite3_step(q) == SQLITE_ROW) last = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (bd_test_turn_least < 0) return 0;
    turn_of *v = malloc((k->n + 1) * sizeof(*v));
    int64_t *newest = calloc(k->n_f + 1, sizeof(*newest)); /* by folder: when a file in it was changed last */
    if (!v || !newest) {
        free(v);
        free(newest);
        return -1;
    }
    size_t n = 0;
    for (size_t i = 0; i < k->n; i++) {
        bd_known_item *it = &k->v[i];
        if ((it->flags & (BD_KNOWN_DIR | BD_KNOWN_DELETED | BD_KNOWN_CLOUD | BD_KNOWN_CLOUD_CHANGED)) || !it->version_id) continue;
        if (it->mtime_ns / 1000000 <= c->now_ms && it->mtime_ns > newest[it->folder]) newest[it->folder] = it->mtime_ns;
        int64_t at = read_last(it->ctime_ns, (it->flags & BD_KNOWN_CTIME) != 0);
        if (at > c->now_ms) at = 0; /* the PC's clock was ahead */
        v[n++] = (turn_of){at, it->size + TURN_OPEN, it};
        total += it->size + TURN_OPEN;
    }
    qsort(v, n, sizeof(*v), cmp_turn);
    int64_t days = TURN_DAYS * (int64_t)86400000, since = last > 0 && c->now_ms > last ? c->now_ms - last : 0;
    int64_t least = bd_test_turn_least ? bd_test_turn_least : TURN_LEAST;
    int64_t share = since >= days / TURN_MOST ? total / TURN_MOST : (int64_t)((double)total * (double)since / (double)days);
    int64_t left = share > least ? share : least, first = bd_test_turn_least ? 0 : TURN_RECENT, lately = c->now_ms - days;
    for (size_t i = 0; i < n && first > 0; i++) {
        if (newest[v[i].item->folder] / 1000000 < lately) continue;
        first -= v[i].cost;
        if (first > 0) v[i].item->flags |= BD_KNOWN_TURN;
    }
    /* The last one may be bigger than what is left: else a very big file
     * would never have its turn. */
    for (size_t i = 0; i < n && left > 0; i++) {
        if (v[i].item->flags & BD_KNOWN_TURN) continue;
        v[i].item->flags |= BD_KNOWN_TURN;
        left -= v[i].cost;
    }
    free(v);
    free(newest);
    return 0;
}

typedef struct {
    scan_ctx *c;
    path_buf rel, key; /* key: as patterns are matched against it (skip_key) */
    int nomem;
    bd_thread *loader; /* reads what the catalog has, while folders are read */
    int load_rc;       /* as bd_known_load */
} walk_state;

static void load_known(void *arg)
{
    walk_state *w = arg;
    w->load_rc = bd_known_load(w->c->cat, w->c->source_id, &w->c->known);
}

/* What the catalog has is there now. 0, or -1. */
static int known_ready(walk_state *w)
{
    if (w->loader) bd_thread_join(w->loader);
    w->loader = NULL;
    w->c->changes_then = sqlite3_total_changes64(w->c->cat->db);
    if (w->load_rc == -1) w->c->db_error = 1;
    if (w->load_rc == -2) w->nomem = 1;
    if (!w->load_rc && w->c->no_ctime && !w->c->bitrot && turns_plan(w->c) != 0) {
        w->nomem = 1;
        return -2;
    }
    return w->load_rc;
}

/* From so many files on, the catalog is read on a thread of its own. */
#define LOAD_ASIDE 2000
static int64_t files_known(scan_ctx *c)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT COALESCE(SUM(files),0) FROM kinds WHERE source_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, c->source_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

bd_test_journal_t *bd_test_journal;

static int is_rewritten(const scan_ctx *c, const bd_walk_entry *e)
{
    if (!c->n_rewritten || !e->st.is_file || e->volume != c->volume || !(e->id[0] || e->id[1])) return 0;
    size_t lo = 0, hi = c->n_rewritten;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const uint64_t *v = c->rewritten[mid];
        if (v[1] < e->id[1] || (v[1] == e->id[1] && v[0] < e->id[0])) lo = mid + 1;
        else hi = mid;
    }
    return lo < c->n_rewritten && c->rewritten[lo][0] == e->id[0] && c->rewritten[lo][1] == e->id[1];
}

int bd_source_journal(bd_catalog *cat, int64_t source_id)
{
    char key[48], v[8];
    snprintf(key, sizeof(key), "journal_gap.%lld", (long long)source_id);
    return bd_setting_get(cat, key, v, sizeof(v)) ? atoi(v) : 0;
}

/* The journal of the root's disk: where it is now, for the next scan
 * (journal_keep), into *now, 0 or -1; and what it has since the last. */
static int journal_look(scan_ctx *c, bd_journal_at *now)
{
    char key[48], v[80];
    unsigned long long volume, journal;
    long long next;
    int there = bd_test_journal ? (*now = bd_test_journal->now, bd_test_journal->off ? -2 : 0) : bd_journal_now(c->root, now);
    snprintf(key, sizeof(key), "journal.%lld", (long long)c->source_id);
    c->journal_was = bd_source_journal(c->cat, c->source_id);
    if (there != 0) {
        c->journal_is = there == -2 ? BD_JOURNAL_OFF : 0;
        return -1;
    }
    /* What was written while it was off, or before it begins, stays unseen
     * until a scan reads every file. */
    c->journal_is = c->journal_was ? BD_JOURNAL_GAP : 0;
    if (!bd_setting_get(c->cat, key, v, sizeof(v)) || sscanf(v, "%llx %llx %lld", &volume, &journal, &next) != 3) return 0;
    bd_journal_at from = {volume, journal, next};
    int lost = 0;
    if (bd_test_journal) {
        lost = bd_test_journal->lost;
        c->rewritten = calloc(1, sizeof(*c->rewritten));
        if (c->rewritten && from.next < now->next) memcpy(c->rewritten[c->n_rewritten++], bd_test_journal->id, sizeof(*c->rewritten));
    } else
        lost = bd_journal_rewritten(c->root, &from, &c->rewritten, &c->n_rewritten) != 0;
    if (volume != now->volume) c->journal_is = 0; /* on another disk: its files are read again anyway */
    else if (lost) c->journal_is = BD_JOURNAL_GAP;
    else if (c->journal_was == BD_JOURNAL_OFF) c->journal_is = 0; /* it is on again, and goes back to before */
    c->volume = volume;
    return 0;
}

static int journal_keep(scan_ctx *c, const bd_journal_at *at)
{
    char key[48], v[80];
    snprintf(key, sizeof(key), "journal.%lld", (long long)c->source_id);
    snprintf(v, sizeof(v), "%llx %llx %lld", (unsigned long long)at->volume, (unsigned long long)at->journal, (long long)at->next);
    return bd_setting_set(c->cat, key, v);
}

/* After a whole scan: whether the journal was of use, kept (bd_source_journal),
 * and said when that is new. */
static int journal_note(scan_ctx *c)
{
    char key[48], v[8];
    if (c->bitrot && c->journal_is == BD_JOURNAL_GAP) c->journal_is = 0; /* every file was read */
    if (c->journal_is == c->journal_was) return 0;
    snprintf(key, sizeof(key), "journal_gap.%lld", (long long)c->source_id);
    snprintf(v, sizeof(v), "%d", c->journal_is);
    if ((c->journal_is ? bd_setting_set(c->cat, key, v) : bd_setting_del(c->cat, key)) != 0) return -1;
    if (c->journal_is && !c->journal_was)
        bd_logf(c->log, c->log_ctx, c->journal_is == BD_JOURNAL_OFF
                    ? "note: Windows' change journal is off on the disk %s is on: files a program changes through memory (some databases and "
                      "scientific programs do) are found there only by a scan that reads every file (scan --bitrot)"
                    : "note: Windows' change journal does not go back to the last scan of %s: files a program changed through memory since "
                      "(some databases and scientific programs do) are found only by a scan that reads every file (scan --bitrot)", c->root);
    return 0;
}

/* One folder with what is in it, in the order of the names: held against
 * what the catalog has there, which is in the same order. */
static int scan_folder(void *ctx, bd_walk_folder *f)
{
    walk_state *w = ctx;
    scan_ctx *c = w->c;
    bd_known *k = &c->known;
    if (w->loader && known_ready(w) != 0) return 1;
    int folding = c->skip->n || c->own_skip->n;
    char *fold = NULL;
    size_t rl = strlen(f->rel);
    const bd_known_folder *kf = bd_known_find_folder(k, f->rel, rl);
    /* (By place: what is in the folder may make k's folders grow.) */
    int64_t parent = rl && kf ? kf->node_id : 0;
    size_t at = kf ? kf->first : 0, end = kf ? at + kf->n : 0;
    int bad = path_folder(&w->rel, f->rel) != 0 || (folding && path_folder(&w->key, skip_key(f->rel, &fold)) != 0);
    free(fold);
    for (size_t i = 0; i < f->n && !bad; i++) {
        bd_walk_entry *e = &f->e[i];
        const char *rel = path_name(&w->rel, e->name, e->name_len), *key = rel;
        if (rel && folding) {
            const char *nk = skip_key(e->name, &fold);
            key = path_name(&w->key, nk, strlen(nk));
            free(fold);
        }
        if (!rel || !key) { bad = 1; break; }
        had_row had = {0};
        int64_t other = 0;
        if (e->st.is_dir || e->st.is_file) {
            int cmp = -1;
            while (at < end && (cmp = strcmp(bd_known_name(k, &k->v[k->order[at]]), e->name)) < 0) at++;
            for (; at < end && cmp == 0; cmp = ++at < end ? strcmp(bd_known_name(k, &k->v[k->order[at]]), e->name) : 1) {
                bd_known_item *it = &k->v[k->order[at]];
                if (!(it->flags & BD_KNOWN_DIR) == !e->st.is_dir) had_of(&had, it);
                else if (!(it->flags & BD_KNOWN_DELETED)) other = it->id;
            }
        }
        c->kept_out = !e->enter;
        c->said_rewritten = is_rewritten(c, e);
        int r = scan_item(c, rel, key, &e->st, &had, parent, other);
        if (r == BD_WALK_SKIP) e->enter = 0;
        else if (r) return 1;
    }
    if (bad) {
        w->nomem = 1;
        return 1;
    }
    for (size_t i = 0; i < f->n_errors; i++) scan_error(c, f->errors[i].path, f->errors[i].message);
    /* None waits with the scan for the next folder while a worker is idle. */
    if (c->pool && bd_flag_get(&c->pool->idle)) pool_hand_over(c->pool);
    return 0;
}

/* Goes through the whole root: 0, or -1 out of memory. Stops early when the
 * scan is stopped or the database fails (c says which). */
static int walk_root(scan_ctx *c)
{
    walk_state w = {c, {NULL, 0, 0}, {NULL, 0, 0}, 0, NULL, 0};
    int ended = 0;
    if (files_known(c) >= LOAD_ASIDE) w.loader = bd_thread_start(load_known, &w);
    if (!w.loader) {
        load_known(&w);
        if (known_ready(&w) != 0) return w.nomem ? -1 : 0;
    }
    bd_walk_opts o;
    memset(&o, 0, sizeof(o));
    o.media = bd_walk_media_of(c->root);
    o.enter = enter_folder;
    o.enter_ctx = c;
    o.stop = &c->cat->cancel;
    o.ended = &ended;
    o.at_once = w.loader != NULL;
    /* More readers where many files are read at once, once the scan has to
     * wait for them; a hard disk has one head. */
    c->pool->most = o.media == BD_WALK_ON_SSD && !bd_test_scan_workers ? HASH_MAX_WORKERS : 0;
    int rc = bd_walk_folders(c->root, &o, scan_folder, &w);
    if (w.loader) known_ready(&w); /* stopped before the first folder */
    if (!ended && !rc && !w.nomem && !c->db_error) c->cancelled = 1;
    free(w.rel.s);
    free(w.key.s);
    return w.nomem ? -1 : rc;
}

/* The folder, relative to root and with '/', that the walk could not read
 * at path (a Windows walk adds a search pattern, "\\*"). Every separator
 * after the root's text is skipped: for a root at the top of a disk ("D:\\",
 * "/") the walk reports "D:\\Photos\\*" or "//Photos" (U212). Allocated;
 * NULL when out of memory. */
char *bd_scan_failed_rel(const char *root, const char *path)
{
    size_t rlen = strlen(root);
    while (rlen > 0 && (root[rlen - 1] == '/' || root[rlen - 1] == '\\')) rlen--;
    const char *rel = strlen(path) > rlen ? path + rlen : "";
    while (*rel == '/' || *rel == '\\') rel++;
    char *copy = bd_strdup(rel);
    if (!copy) return NULL;
    for (char *p = copy; *p; p++) if (*p == '\\') *p = '/';
    size_t n = strlen(copy);
    if (n >= 2 && strcmp(copy + n - 2, "/*") == 0) copy[n - 2] = '\0'; /* Windows search pattern */
    else if (n == 1 && copy[0] == '*') copy[0] = '\0';
    while ((n = strlen(copy)) > 0 && copy[n - 1] == '/') copy[n - 1] = '\0';
    return copy;
}

static void scan_error(void *ctx, const char *path, const char *message)
{
    scan_ctx *c = ctx;
    c->stats->errors++;
    bd_logf(c->log, c->log_ctx, "cannot read %s: %s", path, message);

    /* Remember the relative folder so nothing under it is marked deleted. */
    char *copy = bd_scan_failed_rel(c->root, path);
    if (!copy) return;
    if (c->failed_len == c->failed_cap) {
        size_t cap = c->failed_cap ? c->failed_cap * 2 : 8;
        char **nd = realloc(c->failed_dirs, cap * sizeof(char *));
        if (!nd) { free(copy); return; }
        c->failed_dirs = nd;
        c->failed_cap = cap;
    }
    c->failed_dirs[c->failed_len++] = copy;
}

static void note_kind_changed(scan_ctx *c, const char *rel)
{
    if (c->kind_len == c->kind_cap) {
        size_t cap = c->kind_cap ? c->kind_cap * 2 : 8;
        char **nd = realloc(c->kind_paths, cap * sizeof(char *));
        if (!nd) return;
        c->kind_paths = nd;
        c->kind_cap = cap;
    }
    char *copy = bd_strdup(rel);
    if (copy) c->kind_paths[c->kind_len++] = copy;
}

/* rel is a path that changed kind, or inside one (note_kind_changed). */
static int under_kind_changed(const scan_ctx *c, const char *rel)
{
    for (size_t i = 0; i < c->kind_len; i++) {
        size_t n = strlen(c->kind_paths[i]);
        if (strncmp(rel, c->kind_paths[i], n) == 0 && (rel[n] == '/' || rel[n] == '\0')) return 1;
    }
    return 0;
}

static int under_failed_dir(scan_ctx *c, const char *rel)
{
    for (size_t i = 0; i < c->failed_len; i++) {
        size_t n = strlen(c->failed_dirs[i]);
        if (n == 0) return 1;
        if (strncmp(rel, c->failed_dirs[i], n) == 0 && (rel[n] == '/' || rel[n] == '\0')) return 1;
    }
    return 0;
}

/* A stopped scan is kept, and the next one goes on from it: what it found
 * as it was gets its last_seen_ms after all. 0, or -1 on a database error. */
static int seen_written(scan_ctx *c)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(c->cat->db, "UPDATE nodes SET last_seen_ms=?1 WHERE id=?2", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, c->scan_ms);
    int rc = SQLITE_DONE;
    for (size_t i = 0; i < c->known.n && rc == SQLITE_DONE; i++) {
        bd_known_item *k = &c->known.v[i];
        if ((k->flags & (BD_KNOWN_SEEN | BD_KNOWN_WRITTEN)) != BD_KNOWN_SEEN) continue;
        sqlite3_bind_int64(q, 2, k->id);
        rc = sqlite3_step(q);
        sqlite3_reset(q);
        k->flags |= BD_KNOWN_WRITTEN;
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* When the files read again that were as they had been were read
 * (nodes.ctime_ns). How many rows that wrote; -1 on a database error. */
static int64_t turns_written(scan_ctx *c)
{
    sqlite3_stmt *q = NULL;
    int64_t n = 0;
    int rc = SQLITE_DONE;
    for (size_t i = 0; i < c->known.n && rc == SQLITE_DONE; i++) {
        if (!(c->known.v[i].flags & BD_KNOWN_READ)) continue;
        if (!q && sqlite3_prepare_v2(c->cat->db, "UPDATE nodes SET ctime_ns=?1 WHERE id=?2", -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(q, 1, -c->now_ms);
        sqlite3_bind_int64(q, 2, c->known.v[i].id);
        rc = sqlite3_step(q);
        sqlite3_reset(q);
        n++;
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? n : -1;
}

/* That the root's disk keeps no change times, for bd_source_by_date: written
 * only when that changed. 0, or -1. */
static int no_ctime_note(scan_ctx *c)
{
    char key[48], v[8];
    snprintf(key, sizeof(key), "no_change_times.%lld", (long long)c->source_id);
    int was = bd_setting_get(c->cat, key, v, sizeof(v));
    return was == c->no_ctime ? 0 : c->no_ctime ? bd_setting_set(c->cat, key, "1") : bd_setting_del(c->cat, key);
}

int bd_source_by_date(bd_catalog *cat, int64_t source_id, int64_t *files)
{
    char key[48], v[8];
    sqlite3_stmt *q;
    if (files) *files = 0;
    snprintf(key, sizeof(key), "no_change_times.%lld", (long long)source_id);
    if (!cat || !bd_setting_get(cat, key, v, sizeof(v))) return 0;
    if (files && sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0"
                                             " AND n.current_version_id IS NOT NULL AND n.cloud=0"
                                             " AND (n.ctime_ns IS NULL OR (n.ctime_ns<" BD_STR(BD_CTIME_READ_AGAIN) " AND -n.ctime_ns<s.last_scan_ms))",
                                    -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) *files = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    return 1;
}

bd_status bd_list_same_date(bd_catalog *cat, bd_same_date_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, s.name, n.rel_path, v.version_no,"
                                    " EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.state='ok' AND " BD_SQL_USABLE("c") ")"
                                    " FROM temp.same_date d JOIN nodes n ON n.id=d.node_id JOIN sources s ON s.id=n.source_id"
                                    " JOIN versions v ON v.id=d.version_id WHERE n.deleted=0 ORDER BY s.name, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files changed with their date kept");
    while (bd_row(cat, q)) {
        bd_same_date_info i = {sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), (const char *)sqlite3_column_text(q, 2),
                               sqlite3_column_int(q, 3), sqlite3_column_int(q, 4)};
        if (fn(ctx, &i) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* The root's files the catalog lists as online-only that this scan did
 * not find so (read now, or gone) are no longer listed; after a stopped
 * scan (walked), only those it walked. Nothing is written when there are
 * none. 0, or -1 on a database error. */
static int drop_online(scan_ctx *c, int walked)
{
    sqlite3_stmt *q = NULL;
    int rc = SQLITE_DONE;
    for (size_t i = 0; i < c->known.n && rc == SQLITE_DONE; i++) {
        bd_known_item *k = &c->known.v[i];
        if (!(k->flags & (BD_KNOWN_CLOUD | BD_KNOWN_CLOUD_CHANGED)) || (k->flags & BD_KNOWN_ONLINE)) continue;
        if (walked && !(k->flags & BD_KNOWN_SEEN)) continue;
        if (!q && sqlite3_prepare_v2(c->cat->db, "UPDATE nodes SET cloud=0 WHERE id=? AND cloud<>0", -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(q, 1, k->id);
        rc = sqlite3_step(q);
        sqlite3_reset(q);
        k->flags &= ~(uint32_t)(BD_KNOWN_CLOUD | BD_KNOWN_CLOUD_CHANGED);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* What this scan did not see, to be marked deleted (files newly on a skip
 * list included): they stay in the catalog with their versions and copies
 * until the user forgets them (bd_deleted_forget). */
typedef struct {
    int64_t *id;
    unsigned char *is_dir; /* GONE_DIR, GONE_LEFT_OUT */
    size_t n, cap;
    int64_t kept; /* files not seen that stay: their folder could not be read, or a restore has yet to bring them back */
    int64_t waits; /* ... those of a restore */
} gone_list;

/* A folder; a file a skip rule now leaves out, still in its folder
 * (critique 0.22.0, 26). */
enum { GONE_DIR = 1, GONE_LEFT_OUT = 2 };

static void gone_free(gone_list *g)
{
    free(g->id);
    free(g->is_dir);
    memset(g, 0, sizeof(*g));
}

/* Whether version ?1 has the contents of a file new in this root in this
 * scan; NULL when that cannot be asked. */
static sqlite3_stmt *contents_new(scan_ctx *c)
{
    sqlite3_stmt *fill, *match;
    if (bd_exec(c->cat, "DELETE FROM temp.scan_new_hash") != 0 ||
        sqlite3_prepare_v2(c->cat->db, "INSERT OR IGNORE INTO temp.scan_new_hash(hash, size) SELECT v.hash, v.size"
                           " FROM temp.scan_new w CROSS JOIN nodes n ON n.id=w.node_id JOIN versions v ON v.id=n.current_version_id"
                           " WHERE n.source_id=? AND n.is_dir=0 AND n.deleted=0 AND v.size>0", -1, &fill, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(fill, 1, c->source_id);
    int rc = sqlite3_step(fill);
    sqlite3_finalize(fill);
    if (rc != SQLITE_DONE ||
        sqlite3_prepare_v2(c->cat->db, "SELECT 1 FROM versions v JOIN temp.scan_new_hash h ON h.hash=v.hash AND h.size=v.size WHERE v.id=?",
                           -1, &match, NULL) != SQLITE_OK)
        return NULL;
    return match;
}

static int cmp_id(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

/* 0, or -1. */
static int waits_load(scan_ctx *c)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(c->cat->db, "WITH RECURSIVE up(id) AS (SELECT n.id FROM restore_waits w JOIN nodes n ON n.id=w.node_id WHERE n.source_id=?1"
                                       "  AND n.unread=" BD_STR(BD_UNREAD_MISSING_NO)
                                       " UNION SELECT n.parent_id FROM up JOIN nodes n ON n.id=up.id WHERE n.parent_id IS NOT NULL) SELECT id FROM up ORDER BY id",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, c->source_id);
    size_t cap = 0;
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (c->n_waits == cap) {
            cap = cap ? cap * 2 : 256;
            int64_t *more = realloc(c->waits, cap * sizeof(*more));
            if (!more) break;
            c->waits = more;
        }
        c->waits[c->n_waits++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* Finds what is to be marked deleted, among what the catalog had.
 * files gets how many files that is, and moved how many of them have
 * their contents (checksum and size) in a file new in this root in this
 * scan: moved or renamed inside it. */
static bd_status find_gone(scan_ctx *c, gone_list *g, int64_t *files, int64_t *moved)
{
    sqlite3_stmt *match = NULL, *told = NULL;
    bd_status s = BD_OK;
    *files = 0;
    *moved = 0;
    for (size_t i = 0; i < c->known.n && s == BD_OK; i++) {
        const bd_known_item *k = &c->known.v[i];
        if (k->flags & (BD_KNOWN_SEEN | BD_KNOWN_DELETED)) continue;
        int is_dir = (k->flags & BD_KNOWN_DIR) != 0;
        if (c->n_waits && bsearch(&k->id, c->waits, c->n_waits, sizeof(k->id), cmp_id)) {
            g->kept += !is_dir;
            g->waits += !is_dir;
            continue;
        }
        char *rel = bd_known_rel(&c->known, k);
        if (!rel) { s = bd_fail(c->cat, BD_ERR_NOMEM, "out of memory"); break; }
        if (under_failed_dir(c, rel)) {
            g->kept += !is_dir;
            free(rel);
            continue;
        }
        if (g->n == g->cap) {
            size_t cap = g->cap ? g->cap * 2 : 64;
            int64_t *ni = realloc(g->id, cap * sizeof(*ni));
            if (ni) g->id = ni;
            unsigned char *nd = ni ? realloc(g->is_dir, cap) : NULL;
            if (nd) g->is_dir = nd;
            if (!ni || !nd) { free(rel); s = bd_fail(c->cat, BD_ERR_NOMEM, "out of memory"); break; }
            g->cap = cap;
        }
        /* Not seen because a skip rule leaves it out now: not gone, and
         * not one of the files the root is judged by. */
        int left_out = !is_dir && (skip_any(c->skip, rel, 0) || skip_any(c->own_skip, rel, 0));
        g->id[g->n] = k->id;
        g->is_dir[g->n++] = (unsigned char)(is_dir ? GONE_DIR : left_out ? GONE_LEFT_OUT : 0);
        /* A file that is a folder now, or was in a folder that is a file
         * now (U03): marked deleted, but its path is there, so it says
         * nothing about whether this folder is the root. */
        int counts = !is_dir && !left_out && !under_kind_changed(c, rel);
        free(rel);
        /* Nor does one that was not here before, or that the person was told
         * is deleted in the other place, and may go here too (behind.c). */
        if (counts && !told && sqlite3_prepare_v2(c->cat->db, "SELECT 1 FROM nodes n WHERE n.id=?1 AND (n.unread=" BD_STR(BD_UNREAD_MISSING_NO)
                                                              " OR EXISTS(SELECT 1 FROM parted d WHERE d.node_id=n.id AND d.kind=" BD_STR(BD_PARTED_DELETED) "))", -1, &told, NULL) != SQLITE_OK) {
            s = bd_fail_db(c->cat, "list the files that are gone");
            break;
        }
        if (counts) {
            sqlite3_reset(told);
            sqlite3_bind_int64(told, 1, k->id);
            if (sqlite3_step(told) == SQLITE_ROW) counts = 0;
            sqlite3_reset(told);
        }
        if (!counts) continue;
        (*files)++;
        /* The contents of the files new here: only looked up once something is gone. */
        if (!match && !(match = contents_new(c))) { s = bd_fail_db(c->cat, "find moved files"); break; }
        sqlite3_reset(match);
        sqlite3_bind_int64(match, 1, k->version_id);
        if (sqlite3_step(match) == SQLITE_ROW) (*moved)++;
    }
    sqlite3_finalize(match);
    sqlite3_finalize(told);
    return s;
}

/* Marks deleted what find_gone found. A file a skip rule now leaves out is
 * marked so too, as before, for the user to keep or forget, but counted
 * apart: it was not deleted from its folder (critique 0.22.0, 26), and it
 * was not moved either. */
static bd_status mark_gone(scan_ctx *c, const gone_list *g)
{
    sqlite3_stmt *u, *gone;
    if (sqlite3_prepare_v2(c->cat->db, "UPDATE nodes SET deleted=1, deleted_ack=0, left_out=?2 WHERE id=?1", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(c->cat, "mark deleted files");
    if (sqlite3_prepare_v2(c->cat->db, "INSERT OR IGNORE INTO temp.scan_gone(node_id) VALUES(?)", -1, &gone, NULL) != SQLITE_OK) {
        sqlite3_finalize(u);
        return bd_fail_db(c->cat, "mark deleted files");
    }
    for (size_t i = 0; i < g->n; i++) {
        int left_out = g->is_dir[i] == GONE_LEFT_OUT;
        sqlite3_reset(u);
        sqlite3_bind_int64(u, 1, g->id[i]);
        sqlite3_bind_int(u, 2, left_out);
        sqlite3_step(u);
        if (left_out) {
            c->stats->files_left_out++;
            continue;
        }
        sqlite3_reset(gone);
        sqlite3_bind_int64(gone, 1, g->id[i]);
        sqlite3_step(gone);
        if (!g->is_dir[i]) c->stats->files_deleted++;
    }
    sqlite3_finalize(u);
    sqlite3_finalize(gone);
    return BD_OK;
}

/* That this scan went through this root (root_scans). 0, or -1. */
static int note_root_scan(scan_ctx *c, int whole, const bd_scan_stats *before)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(c->cat->db, "INSERT OR REPLACE INTO root_scans(source_id, job_id, whole, changed) VALUES(?1, ?2, ?3, ?4)", -1, &q,
                           NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, c->source_id);
    sqlite3_bind_int64(q, 2, c->cat->job_top);
    sqlite3_bind_int(q, 3, whole);
    sqlite3_bind_int64(q, 4, c->stats->files_changed - before->files_changed);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* 1 when the root's files not deleted hold the seen ones the walk met and
 * the kept ones it could not look for. */
static int all_there(scan_ctx *c, int64_t seen, int64_t kept)
{
    /* Nothing was written since the rows were read: they were counted then. */
    if (sqlite3_total_changes64(c->cat->db) == c->changes_then) return c->known.live_files >= seen + kept;
    sqlite3_stmt *q;
    int64_t have = -1;
    if (sqlite3_prepare_v2(c->cat->db, "SELECT COUNT(*) FROM nodes WHERE source_id=? AND is_dir=0 AND deleted=0", -1, &q, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, c->source_id);
    if (sqlite3_step(q) == SQLITE_ROW) have = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return have >= seen + kept;
}

/* gone: the folder is there but so many of its files were not (an
 * emptied root); 0 when the folder itself could not be found. fresh: the
 * files there that the catalog does not know. */
static void note_missing(bd_catalog *cat, int64_t source_id, int missing, int64_t gone, int64_t fresh)
{
    sqlite3_stmt *u;
    const char *sql = missing ? "INSERT OR REPLACE INTO temp.missing_sources(source_id, files_gone, files_new, other_disk) VALUES(?1,?2,?3,0)"
                              : "DELETE FROM temp.missing_sources WHERE source_id=?";
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, source_id);
    if (missing) {
        sqlite3_bind_int64(u, 2, gone);
        sqlite3_bind_int64(u, 3, fresh);
    }
    sqlite3_step(u);
    sqlite3_finalize(u);
    if (!missing || gone > 0) bd_root_held_note(cat, source_id, missing ? gone : 0, missing ? fresh : 0);
}

/* The root is left as it was, as its path is on another disk now. */
static void note_other_disk(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.missing_sources(source_id, other_disk) VALUES(?,1)", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, source_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

/* The user said the files of this root really were deleted: 1, and the
 * word is used up, so the next emptied scan asks again. */
static int take_accept_gone(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM temp.accept_gone WHERE source_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_step(q);
    sqlite3_finalize(q);
    if (sqlite3_changes(cat->db) <= 0) return 0;
    bd_behind_none(cat, source_id); /* so none of them waits to be brought back */
    return 1;
}

bd_status bd_source_accept_gone(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.accept_gone(source_id) VALUES(?)", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "note the deleted files");
    sqlite3_bind_int64(q, 1, source_id);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE && bd_waits_drop(cat, source_id) == 0 ? BD_OK : bd_fail_db(cat, "note the deleted files");
}

bd_status bd_source_wait_for_disk(bd_catalog *cat, int64_t source_id, int on)
{
    char key[48];
    snprintf(key, sizeof(key), "wait_disk.%lld", (long long)source_id);
    if (on) return bd_setting_set(cat, key, "1") == 0 ? BD_OK : bd_fail_db(cat, "remember the backup root's disk");
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "remember the backup root's disk");
    sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "remember the backup root's disk");
}

int bd_setting_del(bd_catalog *cat, const char *key)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM settings WHERE key=?", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* 1 if a backup root is on a network share: a \\server\share path, or a
 * drive letter that stands for one (bd_real_path). */
static int on_network(const char *root)
{
    char *real = bd_real_path(root);
    const char *p = real ? real : root;
    int unc = (p[0] == '\\' || p[0] == '/') && (p[1] == '\\' || p[1] == '/');
    int net = unc && p[2] && ((p[2] != '?' && p[2] != '.') || strncmp(p + 2, "?\\UNC\\", 5) == 0 || strncmp(p + 2, "?/UNC/", 5) == 0);
    free(real);
    return net;
}

static int any_entry(void *ctx, const char *rel, const bd_stat_t *st)
{
    (void)rel;
    (void)st;
    *(int *)ctx = 1;
    return 1;
}

static int holds_something(const char *dir)
{
    bd_stat_t st;
    int there = 0;
    if (bd_stat(dir, &st) == 0 && st.is_dir) bd_walk(dir, any_entry, NULL, &there);
    return there;
}

int (*bd_test_volume_top)(const char *path, char **top, int *detachable) = NULL;

/* bd_volume_top, or for tests bd_test_volume_top when it tells (0). */
static int volume_top(const char *path, char **top, int *detachable)
{
    if (bd_test_volume_top) {
        int r = bd_test_volume_top(path, top, detachable);
        if (r <= 0) return r;
    }
    return bd_volume_top(path, top, detachable);
}

/* 1 if the folder at is the top of the volume top: as written, or as the
 * folder it names (links followed). */
static int is_volume_top(const char *at, const char *top)
{
    char *a = root_key(at), *t = root_key(top), *real = bd_real_path(at);
    char *r = real ? root_key(real) : NULL;
    int same = t && ((a && strcmp(a, t) == 0) || (r && strcmp(r, t) == 0));
    free(a);
    free(t);
    free(real);
    free(r);
    return same;
}

/* A root set to wait for its disk is not there, but the disk or share it
 * is on is (U205): its folder was renamed or moved, and waiting would wait
 * for ever. The nearest folder above it that is there tells: the folder
 * that held it, holding something (an unplugged drive's letter, or its
 * empty mount point, does not); or, for a folder further up renamed, the
 * top of a disk or share that is mounted and holds something, or any
 * folder on a disk or share that can be unplugged and is there now
 * (bd_volume_top). A folder above an unplugged disk's mount point, on the
 * system's own disk, is none of these. */
int bd_root_disk_there(bd_catalog *cat, int64_t source_id, const char *root)
{
    if (!root || !root[0]) return 0;
    /* A root that was the top of its disk: the folder that held it is the
     * mount point's, on another disk, and tells nothing. */
    char key[48], val[8];
    snprintf(key, sizeof(key), "root_top.%lld", (long long)source_id);
    int was_top = cat && bd_setting_get(cat, key, val, sizeof(val));
    char *up = bd_strdup(root);
    if (!up) return 0;
    size_t n = strlen(up);
    while (n > 1 && (up[n - 1] == '/' || up[n - 1] == '\\')) up[--n] = '\0';
    int there = 0, parent = 1;
    for (;;) {
        char *sep = NULL;
        for (char *p = up; *p; p++)
            if (*p == '/' || *p == '\\') sep = p;
        if (!sep || !sep[1]) break; /* nothing above, or the top already */
        int top = sep == up || sep[-1] == ':';
        if (top) sep[1] = '\0'; /* "/" or "E:\\" */
        else *sep = '\0';
        /* \\server alone is no share. */
        if ((up[0] == '\\' || up[0] == '/') && (up[1] == '\\' || up[1] == '/') && !strpbrk(up + 2, "/\\")) break;
        bd_stat_t st;
        if (bd_stat(up, &st) == 0 && st.is_dir) {
            /* Another disk got its drive letter. */
            if (cat && bd_root_disk_differs(cat, source_id, up)) break;
            if (parent && !was_top) there = holds_something(up);
            char *vtop = NULL;
            int detachable = 0;
            if (!there && volume_top(up, &vtop, &detachable) == 0 && vtop)
                there = (detachable || is_volume_top(up, vtop)) && holds_something(vtop);
            free(vtop);
            break;
        }
        if (top) break;
        parent = 0;
    }
    free(up);
    return there;
}

/* Whether a root found now is the top of its disk (bd_root_disk_there),
 * written only when that changes. */
static void note_root_top(bd_catalog *cat, int64_t source_id, const char *root)
{
    char *vtop = NULL;
    int detachable = 0;
    if (volume_top(root, &vtop, &detachable) != 0 || !vtop) return;
    int top = is_volume_top(root, vtop);
    bd_root_note_place(cat, source_id, root, vtop);
    free(vtop);
    char key[48], val[8];
    snprintf(key, sizeof(key), "root_top.%lld", (long long)source_id);
    int was = bd_setting_get(cat, key, val, sizeof(val));
    if (top && !was) bd_setting_set(cat, key, "1");
    else if (!top && was) bd_setting_del(cat, key);
}

/* ---- Only the files in use --------------------------------------------------
 *
 * Once the files another program had open are copied out of a shadow copy
 * (bd_scan_opts.in_use), only they are read again, from those copies. Each
 * one's folder is listed, not what is under it, so each file is seen as a
 * scan sees it (change time and all) and recorded as a scan records it. */

/* The files in use under one root: rel paths, folder by folder. */
typedef struct {
    char **rel;
    size_t n;
} in_use_files;

static void in_use_files_free(in_use_files *f)
{
    for (size_t i = 0; i < f->n; i++) free(f->rel[i]);
    free(f->rel);
    f->rel = NULL;
    f->n = 0;
}

typedef struct {
    char **path;
    size_t n, cap;
    int64_t bytes;
    int nomem;
} in_use_paths;

static int in_use_path_cb(void *ctx, const char *path, int64_t size)
{
    in_use_paths *l = ctx;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        char **g = realloc(l->path, cap * sizeof(char *));
        if (!g) { l->nomem = 1; return 1; }
        l->path = g;
        l->cap = cap;
    }
    if (!(l->path[l->n] = bd_strdup(path))) { l->nomem = 1; return 1; }
    l->n++;
    l->bytes += size;
    return 0;
}

/* Sorted by folder, then name: the files of one folder side by side. */
static int by_folder(const void *a, const void *b)
{
    const char *x = *(char *const *)a, *y = *(char *const *)b;
    const char *sx = strrchr(x, '/'), *sy = strrchr(y, '/');
    size_t fx = sx ? (size_t)(sx - x) : 0, fy = sy ? (size_t)(sy - y) : 0;
    int r = memcmp(x, y, fx < fy ? fx : fy);
    if (r) return r;
    if (fx != fy) return fx < fy ? -1 : 1;
    return strcmp(sx ? sx + 1 : x, sy ? sy + 1 : y);
}

/* The paths under root (as bd_path_join(root, rel) wrote them), as rel
 * paths sorted by folder. Taken from paths, which keeps the others. */
static int in_use_under(in_use_paths *paths, const char *root, in_use_files *out)
{
    memset(out, 0, sizeof(*out));
    size_t la = strlen(root);
    while (la > 0 && (root[la - 1] == '/' || root[la - 1] == '\\')) la--;
    for (size_t i = 0; i < paths->n; i++) {
        const char *p = paths->path[i];
        if (!p || strncmp(p, root, la) != 0 || p[la] != '/' || !p[la + 1]) continue;
        char **g = realloc(out->rel, (out->n + 1) * sizeof(char *));
        char *rel = bd_strdup(p + la + 1);
        if (!g || !rel) {
            free(rel);
            if (g) out->rel = g;
            in_use_files_free(out);
            return -1;
        }
        out->rel = g;
        out->rel[out->n++] = rel;
        free(paths->path[i]);
        paths->path[i] = NULL;
    }
    if (out->n > 1) qsort(out->rel, out->n, sizeof(char *), by_folder);
    return 0;
}

typedef struct {
    scan_ctx *c;
    const char *folder; /* "" for the root itself */
    char **names;       /* the files in use in it, sorted */
    size_t n;
    int nomem;
} in_use_walk;

static int cmp_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int in_use_entry(void *ctx, const char *name, const bd_stat_t *st)
{
    in_use_walk *w = ctx;
    if (st->is_dir) return BD_WALK_SKIP; /* what is under it is not looked at */
    if (!bsearch(&name, w->names, w->n, sizeof(char *), cmp_name)) return 0;
    char *rel = w->folder[0] ? bd_sprintf("%s/%s", w->folder, name) : bd_strdup(name);
    if (!rel) { w->nomem = 1; return 1; }
    int r = scan_entry(w->c, rel, st);
    free(rel);
    return r;
}

/* A folder the walk would not have entered: on a skip list, or in
 * BRODALF's own folder inside the root. */
static int folder_left_out(scan_ctx *c, const char *folder)
{
    if (!folder[0]) return 0;
    if (skip_any(c->skip, folder, 1) || skip_any(c->own_skip, folder, 1)) return 1;
    char *up = bd_strdup(folder);
    int own = 0;
    while (up && !own) {
        own = is_own_store(c, up) || is_good_copy_folder(up);
        char *slash = strrchr(up, '/');
        if (!slash) break;
        *slash = '\0';
    }
    free(up);
    return own;
}

/* Reads the files in use under c->root again: 0, or -1 out of memory. Stops
 * early when the scan is stopped or the database fails (c says which). */
static int walk_in_use(scan_ctx *c, in_use_files *files)
{
    size_t i = 0;
    while (i < files->n && !c->cancelled && !c->db_error) {
        const char *slash = strrchr(files->rel[i], '/');
        size_t flen = slash ? (size_t)(slash - files->rel[i]) : 0;
        size_t k = i;
        /* The names of this folder's files, in place (cut at the folder). */
        while (k < files->n && (flen ? strncmp(files->rel[k], files->rel[i], flen) == 0 && files->rel[k][flen] == '/' &&
                                           !strchr(files->rel[k] + flen + 1, '/')
                                     : !strchr(files->rel[k], '/')))
            k++;
        char *folder = bd_sprintf("%.*s", (int)flen, files->rel[i]);
        char **names = malloc((k - i) * sizeof(char *));
        if (!folder || !names) { free(folder); free(names); return -1; }
        for (size_t m = i; m < k; m++) names[m - i] = files->rel[m] + (flen ? flen + 1 : 0);
        if (!folder_left_out(c, folder)) {
            char *full = flen ? bd_path_join(c->root, folder) : bd_strdup(c->root);
            in_use_walk w = {c, folder, names, k - i, 0};
            int rc = full ? bd_walk(full, in_use_entry, scan_error, &w) : -1;
            free(full);
            if (rc != 0 || w.nomem) { free(folder); free(names); return -1; }
        }
        free(folder);
        free(names);
        i = k;
    }
    return 0;
}

/* only: read just these files (bd_scan_opts.in_use), else the whole root. */
/* ---- A root pointed one folder up or down (U197) ---------------------------
 *
 * root-move (bd_source_relocate) keeps where the root was before, as long
 * as the catalog's paths are still those of that folder. The next scan
 * that finds the root works out from the paths, or else from where the
 * catalog's files are on disk now, whether the root is now the folder
 * above (its files under a folder of it) or a folder inside the one it
 * was. Before the walk, then, every setting that names a path in the root
 * follows: its own skip list (at any depth, the top of the root too, also
 * for a folder that held only left-out files, which no moved file shows),
 * its stars and its folders set to be encrypted. What is outside the root
 * after a move down is set aside, written "../name", and comes back if the
 * root is moved up again; nothing set aside matches a file. */
#define PARKED_LINE "# outside the backup root since root-move: "

static char *mark_name(bd_catalog *cat, int64_t src, const char *rel);

typedef struct { char *rel; int is_dir; int64_t size; } probe;
typedef struct { char **v; size_t n, cap; } name_list;

static void names_free(name_list *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
    memset(l, 0, sizeof(*l));
}

static void names_add(name_list *l, const char *s, size_t len)
{
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        char **nv = realloc(l->v, cap * sizeof(*nv));
        if (!nv) return;
        l->v = nv;
        l->cap = cap;
    }
    char *d = malloc(len + 1);
    if (!d) return;
    memcpy(d, s, len);
    d[len] = '\0';
    l->v[l->n++] = d;
}

/* The names of a path, split at '/' and '\\'. */
static void path_names(const char *p, name_list *out)
{
    memset(out, 0, sizeof(*out));
    while (p && *p) {
        while (*p == '/' || *p == '\\') p++;
        const char *e = p;
        while (*e && *e != '/' && *e != '\\') e++;
        if (e > p) names_add(out, p, (size_t)(e - p));
        p = e;
    }
}

/* names from..to-1 joined with '/'; "" when none. */
static char *names_join(const name_list *l, size_t from, size_t to)
{
    size_t len = 1;
    for (size_t i = from; i < to && i < l->n; i++) len += strlen(l->v[i]) + 1;
    char *out = malloc(len);
    if (!out) return NULL;
    out[0] = '\0';
    for (size_t i = from; i < to && i < l->n; i++) {
        if (i > from) strcat(out, "/");
        strcat(out, l->v[i]);
    }
    return out;
}

/* a and b name the same file or folder: letter case ignored where the
 * file system ignores it (Windows, and tests). */
static int same_name(const char *a, const char *b)
{
    if (strcmp(a, b) == 0) return 1;
#ifdef _WIN32
    int fold = 1;
#else
    int fold = bd_test_fold_case;
#endif
    if (!fold) return 0;
    char *fa = bd_fold_case(a), *fb = bd_fold_case(b);
    int same = fa && fb && strcmp(fa, fb) == 0;
    free(fa);
    free(fb);
    return same;
}

static void probes_free(probe *v, size_t n)
{
    for (size_t i = 0; i < n; i++) free(v[i].rel);
    free(v);
}

/* Up to 64 of the files the catalog knows in root src (under folder
 * `under` when given), picked by checksum so that the same ones are taken
 * each time; a root with no file with contents gives its folders and empty
 * files instead (as files_there in recover.c). */
static size_t load_probes(bd_catalog *cat, int64_t src, const char *under, probe **out)
{
    static const char *const sql[2] = {
        "SELECT n.rel_path, n.is_dir, n.size FROM nodes n JOIN versions v ON v.id=n.current_version_id"
        " WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0 AND n.size>0"
        " AND (?2 IS NULL OR (n.rel_path>?2||'/' AND n.rel_path<?2||'0')) ORDER BY v.hash, n.id LIMIT 64",
        "SELECT rel_path, is_dir, size FROM nodes WHERE source_id=?1 AND deleted=0 AND rel_path<>''"
        " AND (?2 IS NULL OR (rel_path>?2||'/' AND rel_path<?2||'0')) ORDER BY id LIMIT 64",
    };
    size_t n = 0;
    *out = calloc(64, sizeof(probe));
    if (!*out) return 0;
    for (int k = 0; k < 2 && n == 0; k++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql[k], -1, &q, NULL) != SQLITE_OK) break;
        sqlite3_bind_int64(q, 1, src);
        if (under) sqlite3_bind_text(q, 2, under, -1, SQLITE_STATIC);
        else sqlite3_bind_null(q, 2);
        while (n < 64 && bd_row(cat, q)) {
            const char *rel = (const char *)sqlite3_column_text(q, 0);
            if (!rel || !(((*out)[n].rel = bd_strdup(rel)))) continue;
            (*out)[n].is_dir = sqlite3_column_int(q, 1);
            (*out)[n].size = sqlite3_column_int64(q, 2);
            n++;
        }
        sqlite3_finalize(q);
    }
    return n;
}

/* How many of the probes are in folder base, at their path with the first
 * `skip` bytes left off, as they were (kind and size). */
static int64_t probes_there(const probe *v, size_t n, const char *base, size_t skip)
{
    int64_t there = 0;
    for (size_t i = 0; i < n; i++) {
        if (strlen(v[i].rel) <= skip) continue;
        char *p = bd_path_join(base, v[i].rel + skip);
        bd_stat_t st;
        if (p && bd_stat(p, &st) == 0 && !st.is_link && !!st.is_dir == !!v[i].is_dir &&
            (v[i].is_dir || v[i].size <= 0 || st.size == v[i].size))
            there++;
        free(p);
    }
    return there;
}

/* The folders in a folder at any depth, links aside: the first
 * SHIFT_DIRS_MAX the walk meets. */
#define SHIFT_DIRS_MAX 20000
static int subdir_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    name_list *l = ctx;
    if (!st->is_dir) return 0;
    if (st->is_link) return BD_WALK_SKIP;
    if (l->n >= SHIFT_DIRS_MAX) return 1;
    names_add(l, rel, strlen(rel));
    return 0;
}

/* The number of names in the part of inner after outer (both root_key). */
static size_t names_below(const char *inner, const char *outer)
{
    const char *r = inner + strlen(outer);
    while (*r == '/') r++;
    size_t k = *r ? 1 : 0;
    for (; *r; r++) k += *r == '/';
    return k;
}

/* 1 when root src, whose catalog paths are those of the folder old_path,
 * is at root now one or more folders up (*up 1; *pfx the folders in root
 * its files are in now) or down (*up 0; *pfx the folders of the old
 * layout that root is). 0 otherwise, with *lost 1 when its files are not
 * at root as they were either, and were not found anywhere in it. */
static int root_shift(bd_catalog *cat, int64_t src, const char *old_path, const char *root, int *up, char **pfx, int *lost)
{
    *pfx = NULL;
    *lost = 0;
    char *ok = root_key(old_path), *nk = root_key(root);
    int found = 0;
    if (ok && nk && strcmp(ok, nk) != 0 && (key_inside(ok, nk) || key_inside(nk, ok))) {
        /* One folder is in the other: the paths say how. */
        *up = key_inside(ok, nk);
        size_t k = *up ? names_below(ok, nk) : names_below(nk, ok);
        name_list l;
        path_names(*up ? old_path : root, &l);
        if (k > 0 && k <= l.n) {
            *pfx = names_join(&l, l.n - k, l.n);
            found = *pfx != NULL;
        }
        names_free(&l);
    }
    free(ok);
    free(nk);
    if (found) return 1;
    /* Elsewhere (copied, then pointed at): where the files are says. */
    probe *v = NULL;
    size_t n = load_probes(cat, src, NULL, &v);
    int64_t here = n ? probes_there(v, n, root, 0) : 0;
    if (n == 0 || here * 2 >= (int64_t)n) {
        probes_free(v, n);
        return 0;
    }
    /* Up: the folder in root, at any depth, that holds its files as they
     * were (critique 0.25.0, 1). A few of them first, as most folders hold
     * none. */
    name_list subs = {0};
    bd_walk(root, subdir_cb, NULL, &subs);
    int64_t best = 0, second = 0;
    size_t at = 0, few = n < 8 ? n : 8;
    for (size_t i = 0; i < subs.n; i++) {
        char *base = bd_path_join(root, subs.v[i]);
        int64_t c = base && probes_there(v, few, base, 0) > 0 ? probes_there(v, n, base, 0) : 0;
        free(base);
        if (c > best) { second = best; best = c; at = i; }
        else if (c > second) second = c;
    }
    if (best * 2 > (int64_t)n && best > second && best > here) {
        *up = 1;
        *pfx = bd_strdup(subs.v[at]);
        found = *pfx != NULL;
    }
    names_free(&subs);
    probes_free(v, n);
    if (found) return 1;
    /* Down: a folder at the top of the old layout whose files are at the
     * top of root now. */
    sqlite3_stmt *q;
    name_list tops = {0};
    if (sqlite3_prepare_v2(cat->db, "SELECT rel_path FROM nodes WHERE source_id=? AND is_dir=1 AND deleted=0 AND rel_path<>''"
                                    " AND instr(rel_path,'/')=0 LIMIT 1000", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, src);
        while (bd_row(cat, q)) {
            const char *t = (const char *)sqlite3_column_text(q, 0);
            if (t) names_add(&tops, t, strlen(t));
        }
        sqlite3_finalize(q);
    }
    double best_share = 0;
    int ties = 0;
    for (size_t i = 0; i < tops.n; i++) {
        probe *u = NULL;
        size_t un = load_probes(cat, src, tops.v[i], &u);
        int64_t c = un ? probes_there(u, un, root, strlen(tops.v[i]) + 1) : 0;
        probes_free(u, un);
        /* Not when more of the root's files are where they were: a folder only
         * partly back (after a loss, say) says nothing by a file or two that
         * have one name in both. */
        if (!un || c * 2 <= (int64_t)un || c <= here) continue;
        double share = (double)c / (double)un;
        if (share > best_share) { best_share = share; at = i; ties = 0; }
        else if (share == best_share) ties++;
    }
    if (best_share > 0 && !ties) {
        *up = 0;
        *pfx = bd_strdup(tops.v[at]);
        found = *pfx != NULL;
    }
    names_free(&tops);
    *lost = !found;
    return found;
}

/* rel (a mark's path, "../" for each folder above the root it is set
 * aside by) after the move; NULL when out of memory. *parked: 1 when it is
 * set aside now and was not, -1 when it is back in the root. */
static char *rebase_rel(const char *rel, int up, const name_list *pl, int *parked)
{
    size_t m = 0;
    const char *x = rel;
    while (strncmp(x, "../", 3) == 0) { m++; x += 3; }
    size_t k = pl->n;
    *parked = 0;
    if (up) {
        if (m > k) return bd_sprintf("%.*s%s", (int)((m - k) * 3), rel, x);
        char *base = names_join(pl, 0, k - m);
        if (!base) return NULL;
        char *out = !*base ? bd_strdup(x) : *x ? bd_sprintf("%s/%s", base, x) : bd_strdup(base);
        free(base);
        if (m) *parked = -1;
        return out;
    }
    if (m) return bd_sprintf("%.*s%s", (int)(k * 3), "../../../../../../../../../../../../../../../../../../../../", rel);
    if (!*x) return bd_strdup("");
    name_list xl;
    path_names(x, &xl);
    int inside = xl.n >= k;
    for (size_t i = 0; inside && i < k; i++) inside = same_name(xl.v[i], pl->v[i]);
    char *out;
    if (inside) out = names_join(&xl, k, xl.n);
    else {
        out = bd_sprintf("%.*s%s", (int)(k * 3), "../../../../../../../../../../../../../../../../../../../../", x);
        *parked = 1;
    }
    names_free(&xl);
    return out;
}

typedef struct { char *s; size_t n, cap; int failed; } text_buf;

static void text_add(text_buf *t, const char *s, size_t len)
{
    if (t->failed) return;
    if (t->n + len + 1 > t->cap) {
        size_t cap = (t->n + len + 1) * 2;
        char *ns = realloc(t->s, cap);
        if (!ns) { t->failed = 1; return; }
        t->s = ns;
        t->cap = cap;
    }
    memcpy(t->s + t->n, s, len);
    t->n += len;
    t->s[t->n] = '\0';
}

static void text_line(text_buf *t, const char *s)
{
    if (!s) { t->failed = 1; return; }
    if (t->n) text_add(t, "\n", 1);
    text_add(t, s, strlen(s));
}

/* The root's own skip list after the move; NULL when nothing changed (or
 * out of memory). *moved counts the lines changed. */
static char *rebase_skip_text(const char *list, int up, const name_list *pl, int64_t *moved, bd_log_fn log, void *log_ctx)
{
    text_buf t = {0};
    int changed = 0;
    size_t k = pl->n;
    static const char dots[] = "../../../../../../../../../../../../../../../../../../../../";
    if (k * 3 >= sizeof(dots)) return NULL;
    char *joined = names_join(pl, 0, k);
    if (!joined) return NULL;
    for (const char *p = list; *p;) {
        const char *end = p;
        while (*end && *end != '\n') end++;
        const char *line_start = p;
        p = *end ? end + 1 : end;
        const char *a = line_start, *b = end;
        int quoted;
        skip_line_text(&a, &b, &quoted);
        const char *q = quoted ? "\"" : "";
        char *out = NULL, *extra = NULL;
        size_t pll = strlen(PARKED_LINE);
        if (!quoted && b - a > (ptrdiff_t)pll && strncmp(a, PARKED_LINE, pll) == 0) {
            /* Set aside by an earlier move down. */
            const char *pa = a + pll, *pb = b;
            int pq;
            skip_line_text(&pa, &pb, &pq);
            const char *qq = pq ? "\"" : "";
            size_t m = 0;
            const char *x = pa;
            while (pb - x > 3 && strncmp(x, "../", 3) == 0) { m++; x += 3; }
            if (up && m <= k) {
                char *base = names_join(pl, 0, k - m);
                if (base) out = bd_sprintf("%s/%s%s%.*s%s", qq, base, *base ? "/" : "", (int)(pb - x), x, qq);
                free(base);
                if (out) bd_logf(log, log_ctx, "left out still, where it is now: %s (was %.*s)", out, (int)(b - a), a);
            } else {
                size_t nm = up ? m - k : m + k;
                if (nm * 3 < sizeof(dots)) out = bd_sprintf("%s%s%.*s%.*s%s", PARKED_LINE, qq, (int)(nm * 3), dots, (int)(pb - x), x, qq);
            }
        } else if (a < b && (*a != '#' || quoted)) {
            char *body = bd_sprintf("%.*s", (int)(b - a), a);
            if (body) {
                for (char *c = body; *c; c++) if (*c == '\\') *c = '/';
                int anchored = body[0] == '/';
                size_t bl = strlen(body);
                int dir_only = 0;
                if (bl > 1 && body[bl - 1] == '/') { dir_only = 1; body[--bl] = '\0'; }
                char *path = body + strspn(body, "/");
                const char *ds = dir_only ? "/" : "";
                if (*path && (anchored || strchr(path, '/'))) {
                    if (up) {
                        out = bd_sprintf("%s/%s/%s%s%s", q, joined, path, ds, q);
                    } else {
                        name_list xl;
                        path_names(path, &xl);
                        int inside = 1, wild = 0;
                        size_t star = k; /* a ** folder (any depth) before k: kept, with what follows it */
                        for (size_t i = 0; inside && i < k && i < xl.n; i++) {
                            if (strcmp(xl.v[i], "**") == 0) { star = i; break; }
                            wild |= strpbrk(xl.v[i], "*?") != NULL;
                            inside = glob_match(xl.v[i], pl->v[i]);
                        }
                        inside = inside && xl.n > (star < k ? star + 1 : k);
                        if (inside) {
                            char *rest = names_join(&xl, star, xl.n);
                            if (rest) out = bd_sprintf("%s/%s%s%s", q, rest, ds, q);
                            free(rest);
                            /* A pattern may still match deeper down. */
                            if (wild && star == k) extra = bd_sprintf("%.*s", (int)(b - a), a);
                        } else {
                            out = bd_sprintf("%s%s%.*s%s%s%s", PARKED_LINE, q, (int)(k * 3), dots, path, ds, q);
                            if (out)
                                bd_logf(log, log_ctx, "left out, but outside the backup root now: %.*s; the line is set "
                                                      "aside in its skip list, in case it comes back into the root",
                                        (int)(b - a), a);
                        }
                        names_free(&xl);
                    }
                    if (out && strncmp(out, PARKED_LINE, pll) != 0)
                        bd_logf(log, log_ctx, "left out still, where it is now: %s (was %.*s)", out, (int)(b - a), a);
                }
                free(body);
            }
        }
        if (out) {
            changed++;
            if (extra) text_line(&t, extra);
            text_line(&t, out);
        } else {
            char *same = bd_sprintf("%.*s", (int)(end - line_start), line_start);
            text_line(&t, same);
            free(same);
        }
        free(out);
        free(extra);
    }
    free(joined);
    if (!changed || t.failed) {
        free(t.s);
        return NULL;
    }
    *moved += changed;
    if (!t.s) t.s = bd_strdup("");
    return t.s;
}

/* One line of the list after the move, as rebase_skip_text has it (malloc'd). */
static char *rebase_line(const char *line, int up, const name_list *pl)
{
    int64_t n = 0;
    char *t = rebase_skip_text(line, up, pl, &n, NULL, NULL);
    if (!t) return bd_strdup(line);
    char *last = strrchr(t, '\n'); /* one that may match deeper down is there too, before it */
    char *out = bd_strdup(last ? last + 1 : t);
    free(t);
    return out;
}

static void rebase_followed(bd_catalog *cat, int64_t src, int up, const name_list *pl)
{
    followed_list l;
    followed_read(cat, src, &l);
    for (size_t i = 0; i < l.n; i++) {
        followed *f = &l.v[i];
        int parked;
        char *line = rebase_line(f->line, up, pl), *from = f->own == 'o' ? rebase_line(f->from, up, pl) : bd_strdup(f->from);
        char *place = *f->place ? rebase_rel(f->place, up, pl, &parked) : bd_strdup("");
        if (line && from && place) {
            followed now = {line, from, place, f->own, f->is_dir};
            followed_clear(f);
            *f = now;
            l.changed = 1;
        } else {
            free(line);
            free(from);
            free(place);
        }
    }
    followed_write(cat, src, &l);
    followed_free(&l);
}

/* The root's stars and folders set to be encrypted after the move. */
static int64_t rebase_marks(bd_catalog *cat, int64_t src, int up, const name_list *pl, bd_log_fn log, void *log_ctx)
{
    static const char *const tbls[] = {"stars", "encrypt_paths"};
    int64_t moved = 0;
    for (int t = 0; t < 2; t++) {
        char sql[160];
        snprintf(sql, sizeof(sql), "SELECT rel_path, added_ms, after_job FROM %s WHERE source_id=?", tbls[t]);
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) continue;
        sqlite3_bind_int64(q, 1, src);
        name_list rels = {0};
        int64_t *added = NULL;
        size_t cap = 0;
        while (bd_row(cat, q)) {
            const char *r = (const char *)sqlite3_column_text(q, 0);
            if (!r) continue;
            if (rels.n == cap) {
                cap = cap ? cap * 2 : 16;
                int64_t *na = realloc(added, 2 * cap * sizeof(*na));
                if (!na) break;
                added = na;
            }
            size_t before = rels.n;
            names_add(&rels, r, strlen(r));
            if (rels.n > before) {
                added[2 * before] = sqlite3_column_int64(q, 1);
                added[2 * before + 1] = sqlite3_column_int64(q, 2);
            }
        }
        sqlite3_finalize(q);
        char **to = rels.n ? calloc(rels.n, sizeof(char *)) : NULL;
        int *parked = rels.n ? calloc(rels.n, sizeof(int)) : NULL;
        int any = 0, ok = to && parked;
        for (size_t i = 0; ok && i < rels.n; i++) {
            to[i] = rebase_rel(rels.v[i], up, pl, &parked[i]);
            if (!to[i]) ok = 0;
            else any |= strcmp(to[i], rels.v[i]) != 0;
        }
        if (ok && any) {
            sqlite3_stmt *d, *ins;
            snprintf(sql, sizeof(sql), "DELETE FROM %s WHERE source_id=?", tbls[t]);
            if (sqlite3_prepare_v2(cat->db, sql, -1, &d, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(d, 1, src);
                sqlite3_step(d);
                sqlite3_finalize(d);
            }
            snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO %s(source_id, rel_path, added_ms, after_job) VALUES(?,?,?,?)", tbls[t]);
            if (sqlite3_prepare_v2(cat->db, sql, -1, &ins, NULL) == SQLITE_OK) {
                for (size_t i = 0; i < rels.n; i++) {
                    sqlite3_reset(ins);
                    sqlite3_bind_int64(ins, 1, src);
                    sqlite3_bind_text(ins, 2, to[i], -1, SQLITE_STATIC);
                    sqlite3_bind_int64(ins, 3, added[2 * i]);
                    sqlite3_bind_int64(ins, 4, added[2 * i + 1]);
                    sqlite3_step(ins);
                    if (strcmp(to[i], rels.v[i]) == 0) continue;
                    moved++;
                    char *a = mark_name(cat, src, rels.v[i]), *b = mark_name(cat, src, to[i]);
                    if (parked[i] == 1) {
                        if (t == 0) bd_logf(log, log_ctx, "the star on %s is outside the backup root now: set aside, in case it "
                                                          "comes back into the root", a ? a : rels.v[i]);
                        else bd_logf(log, log_ctx, "%s is set to be encrypted and is outside the backup root now: set aside, in "
                                                   "case it comes back into the root", a ? a : rels.v[i]);
                    } else if (t == 0) {
                        bd_logf(log, log_ctx, "the star on %s moved with its files to %s", a ? a : rels.v[i], b ? b : to[i]);
                    } else {
                        bd_logf(log, log_ctx, "%s moved, and is still encrypted where its files are now: %s", a ? a : rels.v[i],
                                b ? b : to[i]);
                    }
                    free(a);
                    free(b);
                }
                sqlite3_finalize(ins);
            }
        }
        for (size_t i = 0; to && i < rels.n; i++) free(to[i]);
        free(to);
        free(parked);
        free(added);
        names_free(&rels);
    }
    return moved;
}

static char *root_name(bd_catalog *cat, int64_t src);
static int on_disk(const char *root, const char *rel, int dir_only);

/* How many lines of root src's own skip list name a path that was there at
 * its last scan (skip_there) and is not in the folder root now. */
static int64_t skip_lines_away(bd_catalog *cat, int64_t src, const char *root)
{
    char there_key[48];
    snprintf(there_key, sizeof(there_key), "skip_there.%lld", (long long)src);
    char *list = bd_source_skip_get(cat, src), *was_there = malloc(SKIP_MAX);
    int64_t away = 0;
    if (list && was_there && bd_setting_get(cat, there_key, was_there, SKIP_MAX)) {
        for (const char *p = list; *p;) {
            const char *end = p;
            while (*end && *end != '\n') end++;
            const char *a = p, *b = end;
            p = *end ? end + 1 : end;
            int quoted;
            skip_line_text(&a, &b, &quoted);
            if (a == b || (*a == '#' && !quoted) || !skip_has_line(was_there, a, (size_t)(b - a))) continue;
            char *body = bd_sprintf("%.*s", (int)(b - a), a);
            if (!body) continue;
            for (char *c = body; *c; c++) if (*c == '\\') *c = '/';
            int anchored = body[0] == '/';
            size_t bl = strlen(body);
            int dir_only = bl > 1 && body[bl - 1] == '/';
            if (dir_only) body[--bl] = '\0';
            char *path = body + strspn(body, "/");
            if (*path && (anchored || strchr(path, '/')) && !strpbrk(path, "*?") && !on_disk(root, path, dir_only)) away++;
            free(body);
        }
    }
    free(list);
    free(was_there);
    return away;
}

/* Run by scan_source in its transaction, before the walk, for a root
 * moved with root-move. 1 when the root's own skip list changed; -1 when
 * the root is held: its files are neither where they were nor found in a
 * folder inside it, so the paths its skip list leaves out cannot follow
 * them, and a scan would take the left-out files in for backup under
 * their new names (critique 0.25.0, 1). It is not scanned until they can,
 * or until its skip list names nothing that is gone. */
static int follow_root_move(bd_catalog *cat, int64_t src, const char *root, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    char key[48];
    snprintf(key, sizeof(key), "root_moved.%lld", (long long)src);
    char *old = malloc(8192);
    if (!old) return 0;
    if (!bd_setting_get(cat, key, old, 8192)) {
        free(old);
        bd_root_skip_away_note(cat, src, 0); /* not held (any more) */
        return 0;
    }
    int up = 0, skip_changed = 0, lost = 0;
    char *pfx = NULL;
    int64_t away = 0;
    if (*old && !root_shift(cat, src, old, root, &up, &pfx, &lost) && lost && (away = skip_lines_away(cat, src, root)) > 0) {
        char *name = root_name(cat, src);
        bd_logf(log, log_ctx, "backup root %s was pointed at %s, but its files are not there as they were in %s, nor in a "
                              "folder inside it, so %lld of the lines in its skip list cannot follow them: it is not scanned "
                              "or backed up until they can. Point it at the folder that holds its files, or change its skip "
                              "list to leave them out where they are now",
                name ? name : "?", root, old, (long long)away);
        free(name);
        stats->marks_lost++;
        /* Kept in the catalog, so that every backup, need, at-risk and the
         * window app leave it out and say why, in any session. */
        bd_root_skip_away_note(cat, src, away);
        sqlite3_stmt *r;
        if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.root_shifts(source_id, up, pfx) VALUES(?,-1,'')", -1, &r,
                               NULL) == SQLITE_OK) {
            sqlite3_bind_int64(r, 1, src);
            sqlite3_step(r);
            sqlite3_finalize(r);
        }
        free(old);
        return -1; /* root_moved stays, for the next scan */
    }
    if (pfx) {
        name_list pl;
        path_names(pfx, &pl);
        char *at = up ? bd_path_join(root, pfx) : NULL;
        if (up)
            bd_logf(log, log_ctx, "backup root %s is now the folder above the one it was, %s: its stars, folders set to be "
                                  "encrypted and left-out files go with its files", root, at ? at : pfx);
        else
            bd_logf(log, log_ctx, "backup root %s is now a folder inside the one it was, %s: its stars, folders set to be "
                                  "encrypted and left-out files go with its files", root, old);
        free(at);
        int64_t moved = 0;
        char *list = bd_source_skip_get(cat, src);
        char *now = list && *list && pl.n ? rebase_skip_text(list, up, &pl, &moved, log, log_ctx) : NULL;
        if (now && own_put(cat, src, now) == BD_OK) {
            skip_changed = 1;
            rebase_followed(cat, src, up, &pl);
        }
        free(now);
        free(list);
        if (pl.n) moved += rebase_marks(cat, src, up, &pl, log, log_ctx);
        stats->marks_moved += moved;
        sqlite3_stmt *r;
        if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.root_shifts(source_id, up, pfx) VALUES(?,?,?)", -1, &r,
                               NULL) == SQLITE_OK) {
            sqlite3_bind_int64(r, 1, src);
            sqlite3_bind_int(r, 2, up);
            sqlite3_bind_text(r, 3, pfx, -1, SQLITE_STATIC);
            sqlite3_step(r);
            sqlite3_finalize(r);
        }
        names_free(&pl);
    }
    free(pfx);
    free(old);
    bd_setting_del(cat, key);
    bd_root_skip_away_note(cat, src, 0);
    return skip_changed;
}

static bd_status scan_source(bd_catalog *cat, const skip_list *skip, int bitrot, hash_pool *pool, int64_t source_id,
                             const char *root, int64_t scan_ms, int64_t now_ms, in_use_files *only, bd_scan_stats *stats, bd_log_fn log,
                             void *log_ctx)
{
    bd_stat_t rst;
    char wait_key[48], wait_val[8];
    snprintf(wait_key, sizeof(wait_key), "wait_disk.%lld", (long long)source_id);
    int waiting = bd_setting_get(cat, wait_key, wait_val, sizeof(wait_val));
    if (bd_stat(root, &rst) != 0 || !rst.is_dir) {
        if (only) return BD_OK; /* its files are not there to read: left as they were */
        stats->roots_missing++;
        note_missing(cat, source_id, 1, 0, 0);
        /* Its folder moved, and a link left in its place (U220). */
        char *target = bd_stat(root, &rst) == 0 && rst.is_link ? bd_link_target(root, NULL) : NULL;
        if (target) {
            bd_logf(log, log_ctx, "backup root %s is a link now, to %s, and BRODALF does not follow links: if the folder was "
                                  "moved there, point the root at it with root-move; skipped (nothing marked deleted)",
                    root, target);
            free(target);
        } else if (waiting && bd_root_disk_there(cat, source_id, root)) {
            bd_logf(log, log_ctx, "backup root %s cannot be found, though the disk or share it is on is there: if the "
                                  "folder was renamed or moved, say where it is now with root-move; skipped (nothing marked "
                                  "deleted)", root);
        } else if (waiting) {
            stats->roots_waiting++;
            if (on_network(root))
                bd_logf(log, log_ctx, "backup root %s waits until its network share can be reached; skipped (nothing marked deleted)", root);
            else
                bd_logf(log, log_ctx, "backup root %s waits for its disk to be plugged in; skipped (nothing marked deleted)", root);
        } else {
            bd_logf(log, log_ctx, "backup root %s is not reachable; skipped (nothing marked deleted)", root);
        }
        return BD_OK;
    }
    /* Found: scanned as usual. The wait stays until the user ends it, for
     * the next time the disk is unplugged. */
    int64_t held_new = 0, held_gone = bd_root_held(cat, source_id, &held_new);
    if (!only) note_missing(cat, source_id, 0, 0, 0);
    if (!only) note_root_top(cat, source_id, root);
    bd_scan_stats before = *stats;
    /* The last scan of this root was stopped part way: what it found new
     * is new to this scan too (moved files are matched against it, and it
     * says nothing about whether the folder holds the root's files). */
    char stop_key[48], stop_val[8];
    snprintf(stop_key, sizeof(stop_key), "scan_stopped.%lld", (long long)source_id);
    int resumed = !only && bd_setting_get(cat, stop_key, stop_val, sizeof(stop_val));
    char *own_text = bd_source_skip_get(cat, source_id);
    skip_list own;
    skip_parse(own_text, &own);
    free(own_text);
    scan_ctx c = {0};
    gone_list gl = {0};
    c.cat = cat;
    c.skip = skip;
    c.own_skip = &own;
    c.bitrot = bitrot;
    c.source_id = source_id;
    c.root = root;
    char fs[16];
    c.no_ctime = !bd_change_time_as(rst.ctime_ns ? rst.ctime_ns : bd_change_time(root)) ||
                 (bd_fs_name(root, fs, sizeof(fs)) == 0 && (strncmp(fs, "FAT", 3) == 0 || strcmp(fs, "exFAT") == 0));
    c.scan_ms = scan_ms;
    c.now_ms = now_ms;
    c.stats = stats;
    c.log = log;
    c.log_ctx = log_ctx;
    c.pool = pool;
    c.only_some = only != NULL;
    c.unknown = (bd_behind_unknown(cat, source_id) & BD_UNKNOWN_SCAN) != 0;
    c.stop_key = stop_key;
    c.seen_before = stats->files_seen;
    c.save_every = only ? INT64_MAX : bd_test_scan_save_every_ms ? bd_test_scan_save_every_ms : SAVE_EVERY_MS;
    c.last_save_ms = bd_now_ms();

    struct { sqlite3_stmt **st; const char *sql; } stmts[] = {
        {&c.find_node, SQL_HAD " WHERE source_id=? AND rel_path=? AND is_dir=?"},
        {&c.find_parent, "SELECT id FROM nodes WHERE source_id=? AND rel_path=? AND is_dir=1"},
        {&c.insert_node, "INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,last_seen_ms,rel_fold,btime_ns,attrs,since)"
                         " VALUES(?,?,?,?,?,?,?,?,?,bd_job())"},
        /* The same name in other letter case, not seen yet in this scan. */
        {&c.find_case, SQL_HAD " WHERE source_id=? AND rel_fold=? AND last_seen_ms<? AND is_dir=? ORDER BY deleted, id"},
        {&c.rename_node, "UPDATE nodes SET rel_path=?, name=? WHERE id=?"},
        /* Apart from touch_node: naming parent_id there, changed or not,
         * makes SQLite write the row's entry in every index of nodes again
         * (parent_id refers to nodes itself). */
        {&c.put_in, "UPDATE nodes SET parent_id=?1 WHERE id=?2 AND parent_id IS NOT ?1"},
        {&c.touch_node, "UPDATE nodes SET last_seen_ms=?2, " BD_SQL_IS_THERE ","
                        " btime_ns=CASE WHEN ?3<>0 THEN ?3 ELSE btime_ns END, attrs=?5 WHERE id=?4"},
        {&c.other_kind, "SELECT id, rel_path FROM nodes WHERE source_id=? AND rel_path=? AND is_dir=? AND deleted=0"},
        {&c.other_kind_fold, "SELECT id, rel_path FROM nodes WHERE source_id=? AND rel_fold=? AND is_dir=? AND deleted=0"},
        {&c.note_kind, "INSERT OR IGNORE INTO temp.scan_kind(node_id) VALUES(?)"},
        {&c.update_file, "UPDATE nodes SET size=?, mtime_ns=?, current_version_id=?, unread=0, cloud=0 WHERE id=?"},
        {&c.find_version, SQL_FIND_VERSION},
        {&c.next_version_no, SQL_NEXT_VERSION_NO},
        {&c.insert_version, SQL_INSERT_VERSION},
        {&c.note_new, "INSERT OR IGNORE INTO temp.scan_new(node_id) VALUES(?)"},
        {&c.fresh_nodes, SQL_FRESH_NODES},
        {&c.fresh_versions, SQL_FRESH_VERSIONS},
        {&c.fresh_new, SQL_FRESH_NEW},
        {&c.find_hash, "SELECT hash FROM versions WHERE id=?"},
        {&c.find_traits, "SELECT efs<>0 OR data_bytes IS NOT NULL, efs, data_size, data_bytes FROM nodes WHERE id=?"},
        /* Found again as it was: keep when it was first found. */
        {&c.note_damaged, "INSERT INTO damaged_files(node_id, version_id, found_hash, found_ms) VALUES(?1,?2,?3,?4)"
                          " ON CONFLICT(node_id) DO UPDATE SET"
                          " found_ms=CASE WHEN found_hash=excluded.found_hash AND version_id=excluded.version_id"
                          " THEN found_ms ELSE excluded.found_ms END,"
                          " version_id=excluded.version_id, found_hash=excluded.found_hash"},
        {&c.clear_damaged, "DELETE FROM damaged_files WHERE node_id=?"},
        {&c.note_online, "UPDATE nodes SET cloud=?2 WHERE id=?1"},
        {&c.note_link, "INSERT OR REPLACE INTO temp.links(source_id, rel_path, target, is_dir) VALUES(?,?,?,?)"},
        {&c.note_same_date, "INSERT OR IGNORE INTO temp.same_date(node_id, version_id) VALUES(?,?)"},
        {&c.set_ctime, "UPDATE nodes SET ctime_ns=?2 WHERE id=?1"},
        /* Unread before too: keep when that was first found. */
        {&c.note_unread, "UPDATE nodes SET unread_ms=CASE WHEN unread<>0 THEN unread_ms ELSE ?4 END, unread_size=?3,"
                         " unread=CASE WHEN " BD_SQL_BEHIND("nodes") " THEN unread ELSE ?2 END"
                         " WHERE id=?1"},
        {&c.was_find, "SELECT made_ns, mtime_ns, is_dir, source_id, path_key, own, line, rel_path FROM temp.left_out_was WHERE ident=?"},
        {&c.kept_find, "SELECT 1 FROM left_out_items WHERE source_id=?1 AND path_key=?2 AND ident=?3 AND made_ns=?4 AND mtime_ns=?5"
                       " AND is_dir=?6 AND own=?7 AND line=?8 AND rel_path=?9"},
        {&c.kept_set, "INSERT OR REPLACE INTO left_out_items(source_id, path_key, ident, made_ns, mtime_ns, is_dir, own, line, rel_path)"
                      " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9)"},
        {&c.kept_now, "INSERT OR IGNORE INTO temp.left_out_now(path_key) VALUES(?)"},
        {&c.note_rot_unread, "INSERT OR IGNORE INTO temp.bitrot_unread(node_id) VALUES(?)"},
        {&c.clear_unread, "UPDATE nodes SET unread=0 WHERE id=?"},
        {&c.clear_ctime, "UPDATE nodes SET ctime_ns=NULL WHERE id=?"},
        {&c.set_traits, "UPDATE nodes SET efs=?2, data_size=?3, data_bytes=?4 WHERE id=?1"},
        {&c.clear_traits, "UPDATE nodes SET efs=0, data_size=NULL, data_bytes=NULL WHERE id=?"},
    };
    bd_status s = BD_OK;
    size_t n = sizeof(stmts) / sizeof(stmts[0]);
    if (sqlite3_create_module_v2(cat->db, "bd_fresh", &FRESH, &c, NULL) != SQLITE_OK) { s = bd_fail_db(cat, "prepare scan"); goto done; }
    for (size_t i = 0; i < n; i++)
        if (sqlite3_prepare_v2(cat->db, stmts[i].sql, -1, stmts[i].st, NULL) != SQLITE_OK) { s = bd_fail_db(cat, "prepare scan"); goto done; }

    if (bd_exec(cat, "BEGIN") != 0) { s = bd_fail_db(cat, "begin scan"); goto done; }
    sqlite3_stmt *any;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM damaged_files LIMIT 1", -1, &any, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "prepare scan");
        bd_exec(cat, "ROLLBACK");
        goto done;
    }
    c.have_damaged = sqlite3_step(any) == SQLITE_ROW;
    sqlite3_finalize(any);
    c.kept = !only;
    if (bd_behind_look(cat, source_id) != 0 || unread_load(&c) != 0 || (c.kept && kept_begin(&c) != 0)) {
        s = bd_fail_db(cat, "prepare scan");
        bd_exec(cat, "ROLLBACK");
        goto done;
    }
    /* Pointed one folder up or down with root-move: its settings go with
     * its files before the walk, so a left-out file is never read (U197). */
    int shifted = only ? 0 : follow_root_move(cat, source_id, root, stats, log, log_ctx);
    if (shifted < 0) {
        /* Held: nothing of it is read, marked deleted or taken in. */
        if (bd_commit(cat) != 0) {
            s = bd_fail_db(cat, "commit scan");
            bd_exec(cat, "ROLLBACK");
        }
        goto done;
    }
    if (shifted) {
        skip_free(&own);
        own_text = bd_source_skip_get(cat, source_id);
        skip_parse(own_text, &own);
        free(own_text);
    }
    /* What the last scan of this root found is found again: the cloud
     * files not on this PC (nodes.cloud) are marked as the walk meets them,
     * and drop_online forgets the others at the end. */
    sqlite3_stmt *clear;
    if (!only && sqlite3_prepare_v2(cat->db, "DELETE FROM temp.links WHERE source_id=?1", -1, &clear, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(clear, 1, source_id);
        sqlite3_step(clear);
        sqlite3_finalize(clear);
    }
    if (resumed) {
        sqlite3_stmt *r;
        if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.scan_new(node_id, before) SELECT n.id, 1 FROM nodes n"
                                        " WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0 AND NOT EXISTS(SELECT 1 FROM versions v"
                                        " WHERE v.node_id=n.id AND v.first_job<=COALESCE((SELECT MAX(job_id) FROM root_scans"
                                        " WHERE source_id=?1 AND whole<>0),0))",
                               -1, &r, NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "prepare scan");
            bd_exec(cat, "ROLLBACK");
            goto done;
        }
        sqlite3_bind_int64(r, 1, source_id);
        int rc = sqlite3_step(r);
        sqlite3_finalize(r);
        if (rc != SQLITE_DONE) {
            s = bd_fail_db(cat, "prepare scan");
            bd_exec(cat, "ROLLBACK");
            goto done;
        }
    }
    find_own_files(&c);
    bd_journal_at journal;
    int journaled = !only && journal_look(&c, &journal) == 0;
    int walk_rc = only ? walk_in_use(&c, only) : walk_root(&c);
    /* The files still with the workers: those read to the end are kept,
     * also when the scan is being stopped. */
    pool_collect(&c, pool->filled, walk_rc == 0 && !c.db_error);
    if (walk_rc == 0) fresh_flush(&c);
    if (only) {
        /* Each file read is recorded on its own, stopped or not; nothing
         * else is worked out from a few files. */
        if (walk_rc != 0 && !c.db_error) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory while scanning %s", root);
        else if (c.db_error || bd_commit(cat) != 0) s = bd_fail_db(cat, "record scan results");
        else if (c.cancelled) s = bd_fail_cancelled(cat);
        if (s != BD_OK && s != BD_ERR_CANCELLED) {
            bd_exec(cat, "ROLLBACK");
            *stats = before;
        }
        goto done;
    }
    /* Before anything is kept, of a stopped scan too: a backup copies what
     * is in the catalog. */
    if (walk_rc == 0 && !c.db_error && recased_write(&c) == 0) follow_renamed_out(&c);
    if (c.cancelled && walk_rc == 0 && !c.db_error) {
        /* Stopped: keep the files read so far, but a half-scanned folder
         * would look like files deleted, so nothing is marked deleted and
         * the root is not counted as scanned. The next scan goes on from
         * there (its files are not read again). A folder in which none of
         * the files the catalog knows turned up may not be the root at
         * all: that one is left as the last full scan saw it. */
        int64_t seen = stats->files_seen - before.files_seen;
        if (!partial_keepable(&c)) {
            bd_exec(cat, "ROLLBACK");
            *stats = before;
        } else if (seen_written(&c) != 0 || turns_written(&c) < 0 || drop_online(&c, 1) != 0 || unread_folders_keep(&c, 0) != 0 ||
                   bd_setting_set(cat, stop_key, "1") != 0 || note_root_scan(&c, 0, &before) != 0 ||
                   bd_commit(cat) != 0) {
            bd_exec(cat, "ROLLBACK");
            *stats = before;
        } else {
            /* Said of the files it read through, which have a version: a
             * file only found, not read yet, is read by the next scan
             * (critique 0.23.0, U77). */
            int64_t read = 0;
            sqlite3_stmt *rq;
            if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes WHERE source_id=?1 AND is_dir=0 AND current_version_id IS NOT NULL"
                                            " AND last_seen_ms=?2",
                                   -1, &rq, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(rq, 1, source_id);
                sqlite3_bind_int64(rq, 2, scan_ms);
                if (sqlite3_step(rq) == SQLITE_ROW) read = sqlite3_column_int64(rq, 0);
                sqlite3_finalize(rq);
            } else {
                read = seen;
            }
            if (read > seen) read = seen;
            if (read < seen)
                bd_logf(log, log_ctx, "scan of %s stopped: the %lld files it read through are kept, and the next scan reads the "
                                      "other %lld it found; nothing was marked deleted",
                        root, (long long)read, (long long)(seen - read));
            else
                bd_logf(log, log_ctx, "scan of %s stopped: the %lld files it read are kept; nothing was marked deleted", root,
                        (long long)seen);
        }
        s = bd_fail_cancelled(cat);
        goto done;
    }
    if (c.cancelled) {
        bd_exec(cat, "ROLLBACK");
        *stats = before;
        s = bd_fail_cancelled(cat);
        goto done;
    }
    if (walk_rc != 0 && !c.db_error) {
        bd_exec(cat, "ROLLBACK");
        s = bd_fail(cat, BD_ERR_NOMEM, "out of memory while scanning %s", root);
        goto done;
    }
    if (c.db_error) { s = bd_fail_db(cat, "record scan results"); bd_exec(cat, "ROLLBACK"); goto done; }
    /* Is this folder the backup root, by its files? The root is what the
     * catalog records in it; the folder at its path may be another one: an
     * empty folder made under the same name (a fresh Windows makes empty
     * Documents, Pictures and Desktop folders), or other files that happen
     * to have the same path. The files the catalog knows here are kept
     * (where it has them and as it has them, or moved inside the root:
     * their contents are in a file new here), changed (at their path, with
     * other contents) or lost (not here at all). Files new here say nothing
     * either way. When a tenth or less are kept and more are lost than
     * changed, marking the lost ones deleted would leave a restore with
     * nothing to restore: the root is left as the last scan saw it and
     * listed like one that cannot be found, and the user says where it is,
     * restores it, or says the files really were deleted
     * (bd_source_accept_gone). A folder whose files were all edited is not
     * held: they are changed, not lost. */
    int64_t gone = 0, moved = 0;
    s = waits_load(&c) == 0 ? find_gone(&c, &gl, &gone, &moved) : bd_fail_db(cat, "list the files a restore has not brought back");
    int64_t seen = stats->files_seen - before.files_seen;
    int64_t changed = stats->files_changed - before.files_changed + stats->files_cloud_changed - before.files_cloud_changed;
    /* After a stopped scan, the files it found new count as new here too. */
    int64_t inserted = c.inserted_files;
    if (resumed && s == BD_OK) {
        sqlite3_stmt *iq;
        if (sqlite3_prepare_v2(cat->db, "SELECT n.last_seen_ms, n.rel_path FROM temp.scan_new w CROSS JOIN nodes n ON n.id=w.node_id"
                                        " WHERE n.source_id=?1 AND n.is_dir=0",
                               -1, &iq, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(iq, 1, source_id);
            inserted = 0;
            while (sqlite3_step(iq) == SQLITE_ROW) {
                const bd_known_item *k;
                inserted += sqlite3_column_int64(iq, 0) == scan_ms ||
                            ((k = bd_known_find(&c.known, (const char *)sqlite3_column_text(iq, 1), 0)) != NULL && (k->flags & BD_KNOWN_SEEN));
            }
            sqlite3_finalize(iq);
        }
    }
    int64_t known = gone + seen - inserted;
    int64_t lost = gone - moved;
    int64_t kept = known - lost - changed;
    if (s == BD_OK && lost > 0 && kept * 10 <= known && lost > changed && !take_accept_gone(cat, source_id)) {
        bd_exec(cat, "ROLLBACK");
        *stats = before;
        stats->roots_missing++;
        stats->roots_emptied++;
        note_missing(cat, source_id, 1, lost, inserted);
        /* Found so now, or more of its files than before. */
        if (bd_root_replaced(lost, inserted) && (!bd_root_replaced(held_gone, held_new) || lost > held_gone)) bd_ransom_raise(cat, 0);
        /* Not "1 of the 1 files ... are not" (critique 0.25.0, 31). */
        if (known == 1 && lost == 1)
            bd_logf(log, log_ctx, "backup root %s is there, but the one file the catalog knows in it is not: left as it was "
                                  "(nothing marked deleted). It was removed, or this is another folder with the same name",
                    root);
        else if (lost == known)
            bd_logf(log, log_ctx, "backup root %s is there, but none of the %lld files the catalog knows in it are: left as it was "
                                  "(nothing marked deleted). Its files were removed, or it is another folder with the same name",
                    root, (long long)known);
        else
            bd_logf(log, log_ctx, "backup root %s is there, but %lld of the %lld files the catalog knows in it are not: left as it was "
                                  "(nothing marked deleted). Its files were removed, or it is another folder with the same name",
                    root, (long long)lost, (long long)known);
        if (bd_root_replaced(lost, inserted))
            bd_logf(log, log_ctx, "%lld files the catalog does not know are in %s instead: that can mean ransomware encrypted the "
                                  "files and renamed them. If you did not do this, unplug your backup drives now, and plug one in "
                                  "only once this PC is clean; then restore this backup root into another folder",
                    (long long)inserted, root);
        goto done;
    }
    if (s == BD_OK) s = mark_gone(&c, &gl);
    stats->files_missing_here += gl.waits;
    /* Every file the walk met has a row of its own, or a backup would call
     * itself complete without it. */
    if (s == BD_OK && !all_there(&c, seen - c.dropped, gl.kept)) {
        bd_exec(cat, "ROLLBACK");
        *stats = before;
        s = bd_fail(cat, BD_ERR_DB, "%s holds %lld files, and the database could not take in all of them; nothing of this scan "
                                    "was kept. Please report this", root, (long long)seen);
        goto done;
    }
    if (s == BD_OK && (drop_online(&c, 0) != 0 || unread_folders_keep(&c, 1) != 0 || kept_end(&c) != 0 || bd_given_copies_told(cat) != 0)) s = bd_fail_db(cat, "record scan results");
    /* The scan changed nothing in the catalog for this root: when it was
     * scanned is bookkeeping, no change to save of its own
     * (bd_catalog_defer_bookkeeping). Not so for a root's first scan, or
     * for one that finishes a stopped scan. */
    int64_t quiet = -1, turns = 0;
    if (s == BD_OK && !resumed && !c.checkpointed && sqlite3_txn_state(cat->db, "main") != SQLITE_TXN_WRITE) {
        sqlite3_stmt *lq;
        if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(last_scan_ms,0) FROM sources WHERE id=?", -1, &lq, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(lq, 1, source_id);
            if (sqlite3_step(lq) == SQLITE_ROW && sqlite3_column_int64(lq, 0) > 0) quiet = sqlite3_total_changes64(cat->db);
            sqlite3_finalize(lq);
        }
    }
    if (s == BD_OK) {
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, "UPDATE sources SET last_scan_ms=?, scan_mark=? WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(u, 1, now_ms);
            sqlite3_bind_int64(u, 2, scan_ms);
            sqlite3_bind_int64(u, 3, source_id);
            sqlite3_step(u);
            sqlite3_finalize(u);
        }
        if (no_ctime_note(&c) != 0 || (turns = turns_written(&c)) < 0) s = bd_fail_db(cat, "record scan results");
        if (note_root_scan(&c, 1, &before) != 0 || (journaled && journal_keep(&c, &journal) != 0) || journal_note(&c) != 0) s = bd_fail_db(cat, "record scan results");
        if ((resumed || c.checkpointed) && bd_setting_del(cat, stop_key) != 0) s = bd_fail_db(cat, "record scan results");
    }
    if (quiet >= 0) quiet = sqlite3_total_changes64(cat->db) == quiet + 2 + journaled + turns ? quiet + 2 + journaled + turns : -1;
    if (s == BD_OK && (quiet >= 0 ? bd_commit_bookkeeping(cat, quiet) : bd_commit(cat)) != 0) s = bd_fail_db(cat, "commit scan");
    if (s != BD_OK) bd_exec(cat, "ROLLBACK");

done:
    for (size_t i = 0; i < n; i++) sqlite3_finalize(*stmts[i].st);
    sqlite3_create_module_v2(cat->db, "bd_fresh", NULL, NULL, NULL);
    fresh_drop(&c);
    for (size_t i = 0; i < c.n_recased; i++) free(c.recased[i]);
    free(c.recased);
    free(c.rewritten);
    free(c.fresh);
    free(c.seen);
    bd_known_free(&c.known);
    for (size_t i = 0; i < c.failed_len; i++) free(c.failed_dirs[i]);
    free(c.failed_dirs);
    free(c.unread);
    free(c.waits);
    for (size_t i = 0; i < c.n_renamed; i++) {
        free(c.renamed[i].rel);
        free(c.renamed[i].line);
        free(c.renamed[i].was);
    }
    free(c.renamed);
    for (size_t i = 0; i < c.kind_len; i++) free(c.kind_paths[i]);
    free(c.kind_paths);
    for (int i = 0; i < c.n_own_keys; i++) free(c.own_keys[i]);
    forget_parent(&c);
    gone_free(&gl);
    skip_free(&own);
    return s;
}

/* ---- Moved and renamed files ------------------------------------------------
 *
 * After every backup root is scanned: a file new to the catalog whose
 * contents (hash and size) match exactly one file that went missing, and no
 * other new file, is the same file moved or renamed. Its entry keeps its
 * versions, copies and past and gets the new place (place_take); the one the
 * scan made there goes. Nothing is copied again and nothing on a drive is
 * moved: the catalog records where each copy is. */
/* What was moved, said once a folder at a time: a folder renamed or moved
 * is one line with how many files it held, not one line a file (critique
 * 0.21.0, 30). Each move is reduced to the folders it went between: the
 * end of the path both have the same is left off ("Pics/Hiking/day1/a.jpg"
 * to "Pics/Hiking-Alps/day1/a.jpg" is "Pics/Hiking" to "Pics/Hiking-Alps").
 * A move alone in its pair of folders is said as before, file by file. */
typedef struct { char *from, *to; size_t from_len, to_len; } moved_one;
typedef struct { moved_one *v; size_t n, cap; } moved_list;

static void moved_add(moved_list *l, const char *from, const char *to)
{
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 64;
        moved_one *m = realloc(l->v, nc * sizeof(*m));
        if (!m) return;
        l->v = m;
        l->cap = nc;
    }
    moved_one *m = &l->v[l->n];
    m->from = bd_strdup(from ? from : "?");
    m->to = bd_strdup(to ? to : "?");
    if (!m->from || !m->to) {
        free(m->from);
        free(m->to);
        return;
    }
    size_t a = strlen(m->from), b = strlen(m->to);
    /* Leave off the last part of both while it is the same and each keeps
     * at least one part before it. */
    for (;;) {
        const char *sa = NULL, *sb = NULL;
        for (size_t i = a; i > 0; i--)
            if (m->from[i - 1] == '/') { sa = m->from + i - 1; break; }
        for (size_t i = b; i > 0; i--)
            if (m->to[i - 1] == '/') { sb = m->to + i - 1; break; }
        if (!sa || !sb) break;
        size_t ta = a - (size_t)(sa - m->from), tb = b - (size_t)(sb - m->to);
        if (ta != tb || memcmp(sa, sb, ta) != 0) break;
        a = (size_t)(sa - m->from);
        b = (size_t)(sb - m->to);
    }
    m->from_len = a;
    m->to_len = b;
    l->n++;
}

static int moved_cmp(const void *x, const void *y)
{
    const moved_one *a = x, *b = y;
    size_t n = a->from_len < b->from_len ? a->from_len : b->from_len;
    int c = memcmp(a->from, b->from, n);
    if (c || a->from_len != b->from_len) return c ? c : (a->from_len < b->from_len ? -1 : 1);
    n = a->to_len < b->to_len ? a->to_len : b->to_len;
    c = memcmp(a->to, b->to, n);
    if (c || a->to_len != b->to_len) return c ? c : (a->to_len < b->to_len ? -1 : 1);
    return strcmp(a->from, b->from);
}

static int moved_same(const moved_one *a, const moved_one *b)
{
    return a->from_len == b->from_len && a->to_len == b->to_len && !memcmp(a->from, b->from, a->from_len) &&
           !memcmp(a->to, b->to, a->to_len);
}

static void moved_say(moved_list *l, bd_log_fn log, void *log_ctx)
{
    if (l->n) qsort(l->v, l->n, sizeof(l->v[0]), moved_cmp);
    for (size_t i = 0; i < l->n;) {
        size_t j = i + 1;
        while (j < l->n && moved_same(&l->v[i], &l->v[j])) j++;
        if (j - i == 1)
            bd_logf(log, log_ctx, "moved or renamed, copies kept: %s -> %s", l->v[i].from, l->v[i].to);
        else
            bd_logf(log, log_ctx, "moved or renamed, copies kept: %lld files from %.*s to %.*s", (long long)(j - i),
                    (int)l->v[i].from_len, l->v[i].from, (int)l->v[i].to_len, l->v[i].to);
        i = j;
    }
    for (size_t i = 0; i < l->n; i++) {
        free(l->v[i].from);
        free(l->v[i].to);
    }
    free(l->v);
    l->v = NULL;
    l->n = l->cap = 0;
}

/* Of the files new to this scan (temp.mv_new, as merge_moves left it, the
 * moved ones now with their copies), those whose contents BRODALF already
 * has a good copy of, as another file: a copy made with Keep both, say. The
 * same checksum is no new file (answer 97): counted as files_same, not
 * files_new. */
static void count_same_contents(bd_catalog *cat, bd_scan_stats *stats)
{
    if (stats->files_new <= 0) return;
    sqlite3_stmt *q;
    /* have: the contents a good copy has, and of which files (the first and
     * the last of them, so that a file is not matched with itself). */
    if (sqlite3_prepare_v2(cat->db,
                           "WITH have AS MATERIALIZED (SELECT v.hash AS hash, v.size AS size, MIN(v.node_id) AS a, MAX(v.node_id) AS b"
                           "  FROM versions v WHERE EXISTS(SELECT 1 FROM temp.mv_new x WHERE x.hash=v.hash AND x.size=v.size)"
                           "  AND EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.state='ok') GROUP BY 1, 2)"
                           " SELECT COUNT(*) FROM have h CROSS JOIN temp.mv_new w ON w.hash=h.hash AND w.size=h.size"
                           " WHERE (h.a<>w.node_id OR h.b<>w.node_id)"
                           " AND NOT EXISTS(SELECT 1 FROM nodes n JOIN copies c2 ON c2.version_id=n.current_version_id"
                           "   WHERE n.id=w.node_id)"
                           " AND EXISTS(SELECT 1 FROM nodes n2 WHERE n2.id=w.node_id AND n2.deleted=0)",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    if (sqlite3_step(q) == SQLITE_ROW) {
        int64_t same = sqlite3_column_int64(q, 0);
        if (same > stats->files_new) same = stats->files_new;
        stats->files_same += same;
        stats->files_new -= same;
    }
    sqlite3_finalize(q);
}

/* ---- Settings that follow a moved folder -----------------------------------
 *
 * A star, a folder set to be encrypted and a line of a root's own skip list
 * name a path. When the folder at that path was renamed or moved (to
 * another root too: a root pointed one folder up or down, or a folder moved
 * to another disk and added as a root of its own), the setting goes where
 * its files went, so the files keep going encrypted, to the extra places,
 * or not at all (U154, U164, U197, U198, U202). The new place of a folder
 * is worked out from the files moved out of it in this scan: every one of
 * them must have gone to the same new folder, under the same path inside
 * it, and nothing may be left at the old place. */
typedef struct { int64_t fs, ts; char *fr, *tr; int enc; } mv_pair;
typedef struct { mv_pair *v; size_t n, cap; } mv_pairs;

static void pairs_add(mv_pairs *l, int64_t fs, const char *fr, int64_t ts, const char *tr)
{
    if (!fr || !tr) return;
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 64;
        mv_pair *nv = realloc(l->v, nc * sizeof(*nv));
        if (!nv) return;
        l->v = nv;
        l->cap = nc;
    }
    mv_pair *p = &l->v[l->n];
    p->fs = fs;
    p->ts = ts;
    p->fr = bd_strdup(fr);
    p->tr = bd_strdup(tr);
    p->enc = 0;
    if (!p->fr || !p->tr) { free(p->fr); free(p->tr); return; }
    l->n++;
}

static void pairs_free(mv_pairs *l)
{
    for (size_t i = 0; i < l->n; i++) {
        free(l->v[i].fr);
        free(l->v[i].tr);
    }
    free(l->v);
    memset(l, 0, sizeof(*l));
}

/* Where folder g of root src went: 1 with *to_src and *to (malloc'd, ""
 * for the top of a root) when every pair moved out of it went to one new
 * folder; 0 when none did, or they went to different places, or nowhere
 * new. */
static int folder_went(const mv_pairs *l, int64_t src, const char *g, int64_t *to_src, char **to)
{
    size_t gl = strlen(g);
    int found = 0;
    int64_t ts = 0;
    const char *t = NULL;
    size_t tl = 0;
    for (size_t i = 0; i < l->n; i++) {
        const mv_pair *p = &l->v[i];
        if (p->fs != src || strncmp(p->fr, g, gl) != 0 || p->fr[gl] != '/') continue;
        const char *rest = p->fr + gl + 1;
        size_t rl = strlen(rest), pl = strlen(p->tr), cl;
        if (pl == rl && strcmp(p->tr, rest) == 0) cl = 0;
        else if (pl > rl && p->tr[pl - rl - 1] == '/' && strcmp(p->tr + pl - rl, rest) == 0) cl = pl - rl - 1;
        else return 0; /* a file of it went somewhere else, or was renamed too */
        if (!found) {
            found = 1;
            ts = p->ts;
            t = p->tr;
            tl = cl;
        } else if (ts != p->ts || tl != cl || strncmp(t, p->tr, cl) != 0) {
            return 0;
        }
    }
    if (!found || (ts == src && tl == gl && strncmp(t, g, gl) == 0)) return 0;
    char *out = bd_sprintf("%.*s", (int)tl, t);
    if (!out) return 0;
    *to_src = ts;
    *to = out;
    return 1;
}

/* 1 when nothing of root src is at rel, or in it, now. */
static int nothing_at(bd_catalog *cat, int64_t src, const char *rel)
{
    sqlite3_stmt *q;
    int any = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes WHERE source_id=?1 AND deleted=0 AND (rel_path=?2"
                                    " OR (rel_path>?2||'/' AND rel_path<?2||'0')) LIMIT 1", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, src);
    sqlite3_bind_text(q, 2, rel, -1, SQLITE_STATIC);
    any = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return !any;
}

static char *root_name(bd_catalog *cat, int64_t src)
{
    sqlite3_stmt *q;
    char *name = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT name FROM sources WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, src);
        if (sqlite3_step(q) == SQLITE_ROW) name = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    return name ? name : bd_strdup("?");
}

/* "Root/path", or "Root" for the whole root. malloc'd. */
static char *mark_name(bd_catalog *cat, int64_t src, const char *rel)
{
    char *root = root_name(cat, src);
    char *out = root ? (rel && *rel ? bd_sprintf("%s/%s", root, rel) : bd_strdup(root)) : NULL;
    free(root);
    return out;
}

/* Files new in this scan whose contents are those of exactly one file
 * marked deleted under folder g of root src, at any time: a folder moved
 * away (left as a link, say) and added later as a root of its own. */
static void pairs_from_deleted(bd_catalog *cat, int64_t src, const char *g, mv_pairs *out)
{
    sqlite3_stmt *q;
    if (!any_row(cat, "SELECT 1 FROM temp.mv_new LIMIT 1")) return;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH o AS MATERIALIZED (SELECT MIN(d.id) AS id, v.hash AS hash, v.size AS size FROM nodes d"
                           "  CROSS JOIN versions v ON v.id=d.current_version_id WHERE d.source_id=?1 AND d.deleted=1 AND d.is_dir=0"
                           "  AND d.rel_path>?2||'/' AND d.rel_path<?2||'0' GROUP BY 2, 3 HAVING COUNT(*)=1)"
                           " SELECT od.rel_path, n.source_id, n.rel_path FROM o CROSS JOIN nodes od ON od.id=o.id"
                           " CROSS JOIN temp.mv_new w ON w.hash=o.hash AND w.size=o.size CROSS JOIN nodes n ON n.id=w.node_id"
                           " WHERE n.deleted=0 AND n.is_dir=0 AND (SELECT COUNT(*) FROM (SELECT 1 FROM temp.mv_new y"
                           "  WHERE y.hash=o.hash AND y.size=o.size LIMIT 2))=1",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, src);
    sqlite3_bind_text(q, 2, g, -1, SQLITE_STATIC);
    while (bd_row(cat, q))
        pairs_add(out, src, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1),
                  (const char *)sqlite3_column_text(q, 2));
    sqlite3_finalize(q);
}

static int move_mark(bd_catalog *cat, const char *tbl, int64_t src, const char *rel, int64_t to_src, const char *to)
{
    char sql[256];
    sqlite3_stmt *u;
    snprintf(sql, sizeof(sql), "INSERT OR IGNORE INTO %s(source_id, rel_path, added_ms, after_job) SELECT ?3, ?4, added_ms, after_job FROM %s"
                               " WHERE source_id=?1 AND rel_path=?2", tbl, tbl);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(u, 1, src);
    sqlite3_bind_text(u, 2, rel, -1, SQLITE_STATIC);
    sqlite3_bind_int64(u, 3, to_src);
    sqlite3_bind_text(u, 4, to, -1, SQLITE_STATIC);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return -1;
    snprintf(sql, sizeof(sql), "DELETE FROM %s WHERE source_id=?1 AND rel_path=?2", tbl);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(u, 1, src);
    sqlite3_bind_text(u, 2, rel, -1, SQLITE_STATIC);
    rc = sqlite3_step(u);
    sqlite3_finalize(u);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* Where names ignore case (Windows), a folder renamed only in its letter
 * case keeps its node (scan_entry): its marks take the new spelling. */
static char *same_but_case(bd_catalog *cat, int64_t src, const char *rel)
{
    char *key = bd_path_key(rel);
    if (!key) return NULL;
    sqlite3_stmt *q;
    char *out = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT rel_path FROM nodes WHERE source_id=? AND rel_fold=? AND deleted=0 LIMIT 1", -1, &q,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, src);
        sqlite3_bind_text(q, 2, key, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) out = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    free(key);
    return out;
}

static void follow_marks(bd_catalog *cat, const mv_pairs *pairs, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    static const char *const tbls[] = {"stars", "encrypt_paths"};
    for (int t = 0; t < 2; t++) {
        char sql[128];
        snprintf(sql, sizeof(sql), "SELECT source_id, rel_path FROM %s WHERE rel_path<>''", tbls[t]);
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) continue;
        mv_pairs marks = {NULL, 0, 0};
        while (bd_row(cat, q))
            pairs_add(&marks, sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), 0, "");
        sqlite3_finalize(q);
        for (size_t i = 0; i < marks.n; i++) {
            int64_t src = marks.v[i].fs, to_src = src;
            const char *rel = marks.v[i].fr;
            if (!nothing_at(cat, src, rel)) continue;
            char *to = same_but_case(cat, src, rel);
            int went = to != NULL;
            if (!went) went = folder_went(pairs, src, rel, &to_src, &to);
            if (!went) {
                mv_pairs old = {NULL, 0, 0};
                pairs_from_deleted(cat, src, rel, &old);
                went = folder_went(&old, src, rel, &to_src, &to);
                pairs_free(&old);
            }
            if (!went) continue;
            if (move_mark(cat, tbls[t], src, rel, to_src, to) == 0) {
                char *a = mark_name(cat, src, rel), *b = mark_name(cat, to_src, to);
                stats->marks_moved++;
                if (t == 0) bd_logf(log, log_ctx, "the star on %s moved with its files to %s", a ? a : rel, b ? b : to);
                else bd_logf(log, log_ctx, "%s moved, and is still encrypted where its files are now: %s", a ? a : rel, b ? b : to);
                free(a);
                free(b);
            }
            free(to);
        }
        pairs_free(&marks);
    }
}

/* The left-out file (deleted, left_out) whose contents the file new_id,
 * new in this scan, has, when exactly one has them and no other new file
 * does: the same file renamed or moved; 0 when none or not sure. */
static int64_t left_out_partner(bd_catalog *cat, int64_t new_id)
{
    sqlite3_stmt *q;
    int64_t o = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT o.id, (SELECT COUNT(*) FROM temp.scan_new w CROSS JOIN nodes m ON m.id=w.node_id"
                           " JOIN versions mv ON mv.id=m.current_version_id WHERE m.source_id=n.source_id AND m.is_dir=0"
                           " AND mv.hash=nv.hash AND mv.size=nv.size) FROM nodes n JOIN versions nv ON nv.id=n.current_version_id"
                           " JOIN nodes o ON o.source_id=n.source_id AND o.deleted=1 AND o.left_out=1 AND o.is_dir=0"
                           " JOIN versions ov ON ov.id=o.current_version_id AND ov.hash=nv.hash AND ov.size=nv.size"
                           " WHERE n.id=? AND nv.size>0 LIMIT 2",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, new_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        o = sqlite3_column_int64(q, 1) == 1 ? sqlite3_column_int64(q, 0) : 0;
        if (sqlite3_step(q) == SQLITE_ROW) o = 0;
    }
    sqlite3_finalize(q);
    return o;
}

/* Root name and path of node id, for a log line (malloc'd), or NULL. */
static char *node_rel(bd_catalog *cat, int64_t id)
{
    sqlite3_stmt *q;
    char *out = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.name||'/'||n.rel_path FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0)) out = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return out;
}

/* The statements that give a file its new place, kept while many are moved. */
typedef struct { sqlite3_stmt *at, *drop, *put, *temp[5]; } place_stmts;

static void place_end(place_stmts *p)
{
    sqlite3_finalize(p->at);
    sqlite3_finalize(p->drop);
    sqlite3_finalize(p->put);
    for (size_t i = 0; i < sizeof(p->temp) / sizeof(p->temp[0]); i++) sqlite3_finalize(p->temp[i]);
    memset(p, 0, sizeof(*p));
}

static int place_begin(bd_catalog *cat, place_stmts *p)
{
    /* What is so of the place, and of the file as the scan found it there. */
#define PLACE_COLUMNS                                                                                       \
    "source_id, parent_id, rel_path, name, rel_fold, size, mtime_ns, btime_ns, attrs, last_seen_ms, ctime_ns, efs, data_size, data_bytes"
    static const char *const temp[] = {
        "DELETE FROM temp.scan_gone WHERE node_id=?1",           "DELETE FROM temp.mv_gone WHERE node_id=?1",
        "UPDATE OR REPLACE temp.scan_new SET node_id=?1 WHERE node_id=?2", "UPDATE OR REPLACE temp.mv_new SET node_id=?1 WHERE node_id=?2",
        "UPDATE temp.mv_pair SET to_id=?1 WHERE from_id=?1 AND to_id=?2",
    };
    memset(p, 0, sizeof(*p));
    int ok = sqlite3_prepare_v2(cat->db, "SELECT " PLACE_COLUMNS ", since FROM nodes WHERE id=?", -1, &p->at, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "DELETE FROM nodes WHERE id=?", -1, &p->drop, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "UPDATE nodes SET (" PLACE_COLUMNS ")=(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14),"
                                         " deleted=?16, left_out=?16, deleted_ack=CASE WHEN ?16 THEN deleted_ack ELSE 0 END, unread=0, cloud=0"
                                         " WHERE id=?15", -1, &p->put, NULL) == SQLITE_OK;
    for (size_t i = 0; ok && i < sizeof(temp) / sizeof(temp[0]); i++) ok = sqlite3_prepare_v2(cat->db, temp[i], -1, &p->temp[i], NULL) == SQLITE_OK;
    return ok ? 0 : -1;
}

/* The file from was moved to where the scan found the new file to: it keeps
 * its row, with its versions, copies and past, and gets the new place; the
 * row the scan made for that goes. left_out: it stays left out there. 0, or
 * -1 (the caller takes back what was done). */
static int place_take(bd_catalog *cat, place_stmts *p, int64_t from, int64_t to, int left_out)
{
    sqlite3_reset(p->at);
    sqlite3_reset(p->put);
    sqlite3_bind_int64(p->at, 1, to);
    if (sqlite3_step(p->at) != SQLITE_ROW) return -1;
    for (int i = 0; i < 14; i++) sqlite3_bind_value(p->put, i + 1, sqlite3_column_value(p->at, i));
    sqlite3_bind_int64(p->put, 15, from);
    sqlite3_bind_int(p->put, 16, left_out);
    sqlite3_reset(p->at);
    sqlite3_reset(p->drop);
    sqlite3_bind_int64(p->drop, 1, to);
    if (sqlite3_step(p->drop) != SQLITE_DONE) return -1;
    /* Found gone by a scan that was stopped before it matched moves: it was
     * moved then, not deleted then and moved now. */
    sqlite3_stmt *q;
    int64_t since = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT since FROM nodes WHERE id=?", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, from);
    if (sqlite3_step(q) == SQLITE_ROW) since = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    bd_history_as(cat, left_out ? 0 : since);
    int rc = sqlite3_step(p->put);
    bd_history_as(cat, 0);
    if (rc != SQLITE_DONE) return -1;
    for (size_t i = 0; i < sizeof(p->temp) / sizeof(p->temp[0]); i++) {
        sqlite3_reset(p->temp[i]);
        sqlite3_bind_int64(p->temp[i], 1, from);
        if (sqlite3_bind_parameter_count(p->temp[i]) > 1) sqlite3_bind_int64(p->temp[i], 2, to);
        if (sqlite3_step(p->temp[i]) != SQLITE_DONE) return -1;
        sqlite3_reset(p->temp[i]);
    }
    return 0;
}

/* The left-out file old_id is the file new_id now, renamed or moved with
 * its skip line: it takes that place and stays left out, so that the
 * database's path is the line's and a later rename is followed too
 * (critique 0.25.0, 21). 0 when done. All or nothing, in a savepoint: -1
 * when a step failed, and then both files are as they were. */
static int merge_left_out(bd_catalog *cat, int64_t old_id, int64_t new_id)
{
    place_stmts p;
    if (bd_exec(cat, "SAVEPOINT merge_left_out") != 0) return -1;
    int ok = place_begin(cat, &p) == 0 && place_take(cat, &p, old_id, new_id, 1) == 0;
    place_end(&p);
    sqlite3_stmt *q[2] = {NULL, NULL};
    static const char *const sql[] = {"DELETE FROM temp.scan_new WHERE node_id=?", "DELETE FROM temp.mv_new WHERE node_id=?"};
    for (int i = 0; ok && i < 2; i++)
        ok = sqlite3_prepare_v2(cat->db, sql[i], -1, &q[i], NULL) == SQLITE_OK && sqlite3_bind_int64(q[i], 1, old_id) == SQLITE_OK &&
             sqlite3_step(q[i]) == SQLITE_DONE;
    sqlite3_finalize(q[0]);
    sqlite3_finalize(q[1]);
    if (!ok) bd_exec(cat, "ROLLBACK TO merge_left_out");
    bd_exec(cat, "RELEASE merge_left_out");
    return ok ? 0 : -1;
}

/* The files new in this scan of root src that its own skip list now
 * leaves out, never copied: taken out of the catalog again, as if the scan
 * had left them out; or, for a left-out file renamed or moved, kept as it
 * (merge_left_out). Then the folders it leaves out: those that hold nothing
 * are taken out, and those that hold only what is deleted or left out are
 * marked deleted. */
static int64_t drop_left_out(bd_catalog *cat, int64_t src, const skip_list *own, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q, *d;
    int64_t dropped = 0;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM nodes WHERE id=?", -1, &d, NULL) != SQLITE_OK) return 0;
    int64_t *ids = NULL;
    size_t nid = 0, cap = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.rel_path FROM temp.scan_new w CROSS JOIN nodes n ON n.id=w.node_id"
                           " WHERE n.source_id=? AND n.is_dir=0 AND n.deleted=0"
                           " AND NOT EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=n.id)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, src);
        while (bd_row(cat, q)) {
            if (!skip_any(own, (const char *)sqlite3_column_text(q, 1), 0)) continue;
            if (nid == cap) {
                size_t nc = cap ? cap * 2 : 64;
                int64_t *more = realloc(ids, nc * sizeof(*more));
                if (!more) break;
                ids = more;
                cap = nc;
            }
            ids[nid++] = sqlite3_column_int64(q, 0);
        }
        sqlite3_finalize(q);
    }
    for (size_t i = 0; i < nid; i++) {
        int64_t o = left_out_partner(cat, ids[i]);
        if (o && merge_left_out(cat, o, ids[i]) == 0) {
            dropped++;
            continue;
        }
        /* The merge failed and was undone whole: the left-out file keeps
         * its history and copies where it was; the new one, never copied,
         * is left out as any newly left-out file is. */
        if (o) {
            char *was = node_rel(cat, o), *now = node_rel(cat, ids[i]);
            bd_logf(log, log_ctx, "%s is left out, renamed or moved from %s, but the database could not move its history "
                                  "to it: its copies stay listed under the old name",
                    now ? now : "?", was ? was : "?");
            free(was);
            free(now);
        }
        sqlite3_reset(d);
        sqlite3_bind_int64(d, 1, ids[i]);
        if (sqlite3_step(d) == SQLITE_DONE) dropped++;
    }
    free(ids);
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.rel_path FROM nodes n WHERE n.source_id=?1 AND n.is_dir=1 AND n.deleted=0"
                           " ORDER BY length(n.rel_path) DESC",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_stmt *kids = NULL, *gone = NULL;
        sqlite3_prepare_v2(cat->db, "SELECT MAX(deleted=0) FROM nodes WHERE parent_id=?", -1, &kids, NULL);
        sqlite3_prepare_v2(cat->db, "UPDATE nodes SET deleted=1 WHERE id=?", -1, &gone, NULL);
        sqlite3_bind_int64(q, 1, src);
        while (kids && gone && bd_row(cat, q)) {
            if (!skip_any(own, (const char *)sqlite3_column_text(q, 1), 1)) continue;
            sqlite3_reset(kids);
            sqlite3_bind_int64(kids, 1, sqlite3_column_int64(q, 0));
            int has = sqlite3_step(kids) == SQLITE_ROW && sqlite3_column_type(kids, 0) != SQLITE_NULL;
            if (has && sqlite3_column_int(kids, 0)) continue; /* something in it is there */
            sqlite3_stmt *u = has ? gone : d;
            sqlite3_reset(u);
            sqlite3_bind_int64(u, 1, sqlite3_column_int64(q, 0));
            sqlite3_step(u);
        }
        sqlite3_finalize(kids);
        sqlite3_finalize(gone);
        sqlite3_finalize(q);
    }
    sqlite3_finalize(d);
    return dropped;
}

/* Where file rel of root src went: 1 with *to_src and *to (malloc'd) when
 * exactly one pair moved it. */
static int file_went(const mv_pairs *l, int64_t src, const char *rel, int64_t *to_src, char **to)
{
    const mv_pair *hit = NULL;
    for (size_t i = 0; i < l->n; i++) {
        const mv_pair *p = &l->v[i];
        if (p->fs != src || strcmp(p->fr, rel) != 0) continue;
        if (hit) return 0;
        hit = p;
    }
    if (!hit || !(*to = bd_strdup(hit->tr))) return 0;
    *to_src = hit->ts;
    return 1;
}

/* Files a root's own skip list left out, still in the catalog (marked
 * deleted, left_out) with their contents, found new in this scan
 * somewhere else in the same root: they were renamed or moved (U202).
 * Contents found once on each side only: found on each side first, as a join
 * of the files took a minute at the first scan of 30,000. */
static void pairs_left_out(bd_catalog *cat, mv_pairs *out)
{
    sqlite3_stmt *q;
    if (!any_row(cat, "SELECT 1 FROM temp.mv_new LIMIT 1")) return;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH o AS MATERIALIZED (SELECT MIN(d.id) AS id, d.source_id AS src, v.hash AS hash, v.size AS size"
                           "  FROM nodes d CROSS JOIN versions v ON v.id=d.current_version_id WHERE d.deleted=1 AND d.left_out=1"
                           "  AND d.is_dir=0 AND v.size>0 GROUP BY 2, 3, 4 HAVING COUNT(*)=1),"
                           " w AS MATERIALIZED (SELECT MIN(n.id) AS id, n.source_id AS src, x.hash AS hash, x.size AS size"
                           "  FROM temp.mv_new x CROSS JOIN nodes n ON n.id=x.node_id WHERE n.deleted=0 AND n.is_dir=0"
                           "  AND NOT EXISTS(SELECT 1 FROM temp.mv_pair p WHERE p.to_id=n.id)"
                           "  AND EXISTS(SELECT 1 FROM o) GROUP BY 2, 3, 4 HAVING COUNT(*)=1)"
                           " SELECT od.source_id, od.rel_path, nd.source_id, nd.rel_path FROM o"
                           " JOIN w ON w.hash=o.hash AND w.size=o.size AND w.src=o.src JOIN nodes od ON od.id=o.id"
                           " JOIN nodes nd ON nd.id=w.id",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q))
        pairs_add(out, sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), sqlite3_column_int64(q, 2),
                  (const char *)sqlite3_column_text(q, 3));
    sqlite3_finalize(q);
}

/* 1 when something is at rel in the folder root (a folder, for dir_only). */
static int on_disk(const char *root, const char *rel, int dir_only)
{
    char *p = bd_path_join(root, rel);
    bd_stat_t st;
    int there = p && bd_stat(p, &st) == 0 && (!dir_only || st.is_dir);
    free(p);
    return there;
}

/* A root's own skip lines that name a path (bd_leave_out writes them)
 * follow what they name when it was renamed or moved inside the root: the
 * folder it is in, worked out from the files moved out of it, or the
 * left-out file or folder itself, by the contents the catalog still has
 * of it (U202). A line whose path is still there on disk stays. A line
 * whose path was there at the last scan and is not now, and that could
 * not be followed, is named: what it left out may be backed up again
 * under its new name. */
static void follow_skip_lines(bd_catalog *cat, const mv_pairs *moved, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.id, s.path, EXISTS(SELECT 1 FROM temp.scan_new w CROSS JOIN nodes n ON n.id=w.node_id"
                                    " WHERE n.source_id=s.id AND n.is_dir=0 AND n.deleted=0) FROM sources s WHERE s.active=1"
                                    " AND NOT EXISTS(SELECT 1 FROM temp.missing_sources m WHERE m.source_id=s.id)"
                                    " AND NOT EXISTS(SELECT 1 FROM temp.root_shifts h WHERE h.source_id=s.id AND h.up<0)",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    int64_t ids[512];
    char *roots[512];
    int news[512];
    int nid = 0;
    while (nid < 512 && bd_row(cat, q)) {
        ids[nid] = sqlite3_column_int64(q, 0);
        roots[nid] = bd_strdup(sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : "");
        news[nid] = sqlite3_column_int(q, 2);
        if (roots[nid]) nid++;
    }
    sqlite3_finalize(q);
    /* The pairs the moved files give, and the left-out files moved. */
    mv_pairs pairs = {NULL, 0, 0};
    for (size_t i = 0; i < moved->n; i++)
        pairs_add(&pairs, moved->v[i].fs, moved->v[i].fr, moved->v[i].ts, moved->v[i].tr);
    pairs_left_out(cat, &pairs);
    for (int k = 0; k < nid; k++) {
        int64_t src = ids[k];
        const char *root = roots[k];
        char there_key[48];
        snprintf(there_key, sizeof(there_key), "skip_there.%lld", (long long)src);
        char *list = bd_source_skip_get(cat, src);
        char *was_there = malloc(SKIP_MAX);
        if (was_there && !bd_setting_get(cat, there_key, was_there, SKIP_MAX)) was_there[0] = '\0';
        if (!list || !*list || !was_there) {
            if (list && !*list && was_there && *was_there) bd_setting_del(cat, there_key);
            free(list);
            free(was_there);
            continue;
        }
        size_t cap = strlen(list) * 2 + 64, used = 0;
        char *out = malloc(cap);
        text_buf there_now = {0};
        int changed = 0;
        followed_list lines;
        if (!out) { free(list); free(was_there); continue; }
        followed_read(cat, src, &lines);
        out[0] = '\0';
        for (const char *p = list; *p;) {
            const char *end = p;
            while (*end && *end != '\n') end++;
            const char *line_start = p;
            p = *end ? end + 1 : end;
            const char *a = line_start, *b = end;
            int quoted;
            skip_line_text(&a, &b, &quoted);
            const char *q = quoted ? "\"" : "";
            char *body = NULL, *line = NULL;
            int dir_only = 0;
            if (a < b && (*a != '#' || quoted)) {
                body = bd_sprintf("%.*s", (int)(b - a), a);
                if (body) {
                    for (char *c = body; *c; c++) if (*c == '\\') *c = '/';
                    int anchored = body[0] == '/';
                    size_t bl = strlen(body);
                    if (bl > 1 && body[bl - 1] == '/') { dir_only = 1; body[--bl] = '\0'; }
                    char *path = body + strspn(body, "/");
                    if ((anchored || strchr(path, '/')) && *path && !strpbrk(path, "*?")) {
                        int there = on_disk(root, path, dir_only);
                        if (there) {
                            /* Still there: it stays, and is looked for again next time. */
                            char *was = bd_sprintf("%.*s", (int)(b - a), a);
                            text_line(&there_now, was);
                            free(was);
                        }
                        /* The file or folder itself, moved; or the deepest
                         * folder above it that is no longer there and whose
                         * files all went to one place. */
                        char *g = there ? NULL : bd_strdup(path);
                        int64_t to_src = src;
                        char *to = NULL;
                        if (g && file_went(&pairs, src, g, &to_src, &to)) {
                            if (to_src == src && *to) line = bd_sprintf("%s/%s%s%s", q, to, dir_only ? "/" : "", q);
                            free(to);
                            free(g);
                            g = NULL;
                        }
                        while (g && *g && nothing_at(cat, src, g)) {
                            to_src = src;
                            to = NULL;
                            if (folder_went(&pairs, src, g, &to_src, &to)) {
                                const char *rest = path + strlen(g); /* "" or "/..." */
                                if (to_src == src && *to)
                                    line = bd_sprintf("%s/%s%s%s%s", q, to, rest, dir_only ? "/" : "", q);
                                else if (to_src == src && *rest)
                                    line = bd_sprintf("%s/%s%s%s", q, rest + 1, dir_only ? "/" : "", q);
                                free(to);
                                break;
                            }
                            char *slash = strrchr(g, '/');
                            if (!slash) break;
                            *slash = '\0';
                        }
                        free(g);
                        if (!there && !line && news[k]) {
                            /* Gone since the last scan, and files are new: if
                             * they are it under another name, they are backed
                             * up now. Said once. */
                            char *was = bd_sprintf("%.*s", (int)(b - a), a);
                            if (was && skip_has_line(was_there, was, strlen(was))) {
                                char *name = mark_name(cat, src, path);
                                bd_logf(log, log_ctx, "%s is left out, but it is no longer there: if it was renamed or moved, "
                                                      "it is backed up again where it is now; leave it out there too",
                                        name ? name : path);
                                free(name);
                                stats->marks_lost++;
                            }
                            free(was);
                        }
                    }
                }
            }
            if (line && strcmp(line, "/") != 0 && strcmp(line, "\"/\"") != 0) {
                changed++;
                char *was = bd_sprintf("%.*s", (int)(b - a), a);
                if (was) bd_logf(log, log_ctx, "left out still, where it is now: %s (was %s)", line, was);
                free(was);
                if ((was = bd_sprintf("%s%.*s%s", q, (int)(b - a), a, q)) != NULL) followed_renamed(&lines, was, line);
                free(was);
                char *key = quoted ? bd_sprintf("%.*s", (int)strlen(line) - 2, line + 1) : bd_strdup(line);
                text_line(&there_now, key);
                free(key);
            } else {
                free(line);
                line = bd_sprintf("%.*s", (int)(end - line_start), line_start);
            }
            free(body);
            if (!line) continue;
            size_t ln = strlen(line);
            if (used + ln + 2 > cap) {
                cap = (used + ln + 2) * 2;
                char *more = realloc(out, cap);
                if (!more) { free(line); break; }
                out = more;
            }
            memcpy(out + used, line, ln);
            used += ln;
            if (*end) out[used++] = '\n';
            out[used] = '\0';
            free(line);
        }
        if (changed && own_put(cat, src, out) == BD_OK) {
            followed_write(cat, src, &lines);
            skip_list own;
            skip_parse(out, &own);
            int64_t dropped = drop_left_out(cat, src, &own, log, log_ctx);
            skip_free(&own);
            stats->files_new -= dropped;
            if (stats->files_new < 0) stats->files_new = 0;
            stats->skipped += dropped;
            stats->marks_moved += changed;
        }
        /* What its lines named that was there, for the next scan. */
        const char *now = there_now.s && !there_now.failed ? there_now.s : "";
        if (!there_now.failed && strcmp(now, was_there) != 0) {
            if (*now) bd_setting_set(cat, there_key, now);
            else bd_setting_del(cat, there_key);
        }
        free(there_now.s);
        free(out);
        free(list);
        free(was_there);
        followed_free(&lines);
    }
    pairs_free(&pairs);
    for (int k = 0; k < nid; k++) free(roots[k]);
}

/* Stars and folders set to be encrypted that match nothing now: said at
 * every scan, as new files where the folder went are not covered. */
static void say_lost_marks(bd_catalog *cat, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    static const char *const tbls[] = {"stars", "encrypt_paths"};
    for (int t = 0; t < 2; t++) {
        char sql[640];
        snprintf(sql, sizeof(sql),
                 "SELECT k.source_id, k.rel_path FROM %s k JOIN sources s ON s.id=k.source_id AND s.active=1"
                 " WHERE k.rel_path<>'' AND substr(k.rel_path,1,3)<>'../'" /* set aside outside the root (U197) */
                 " AND NOT EXISTS(SELECT 1 FROM nodes n WHERE n.source_id=k.source_id AND n.deleted=0"
                 " AND (n.rel_path=k.rel_path OR (n.rel_path>k.rel_path||'/' AND n.rel_path<k.rel_path||'0')))"
                 " AND NOT EXISTS(SELECT 1 FROM temp.missing_sources m WHERE m.source_id=k.source_id)",
                 tbls[t]);
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) continue;
        sqlite3_stmt *lk = NULL;
        sqlite3_prepare_v2(cat->db, "SELECT target FROM temp.links WHERE source_id=?1 AND (rel_path=?2"
                                    " OR substr(?2,1,length(rel_path)+1)=rel_path||'/') LIMIT 1", -1, &lk, NULL);
        while (bd_row(cat, q)) {
            char *name = mark_name(cat, sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1));
            const char *nm = name ? name : (const char *)sqlite3_column_text(q, 1);
            stats->marks_lost++;
            /* Moved away with a link left in its place (U198). */
            char *target = NULL;
            if (lk) {
                sqlite3_reset(lk);
                sqlite3_bind_int64(lk, 1, sqlite3_column_int64(q, 0));
                sqlite3_bind_text(lk, 2, (const char *)sqlite3_column_text(q, 1), -1, SQLITE_TRANSIENT);
                if (sqlite3_step(lk) == SQLITE_ROW) target = bd_strdup((const char *)sqlite3_column_text(lk, 0));
            }
            if (target) {
                if (t == 0)
                    bd_logf(log, log_ctx, "%s is starred, but it is a link now, to %s: add that folder as a backup root and "
                                          "it is starred there too", nm, target);
                else
                    bd_logf(log, log_ctx, "%s is set to be encrypted, but it is a link now, to %s: add that folder as a backup "
                                          "root and it is encrypted there too", nm, target);
                free(target);
            } else if (t == 0)
                bd_logf(log, log_ctx, "%s is starred, but nothing is there now: if it was renamed or moved, star it where it "
                                      "is now, or its files no longer go to the extra places", nm);
            else
                bd_logf(log, log_ctx, "%s is set to be encrypted, but nothing is there now: if it was renamed or moved, set it "
                                      "again where it is now, or new copies of its files are not encrypted", nm);
            free(name);
        }
        sqlite3_finalize(lk);
        sqlite3_finalize(q);
    }
}

/* A folder that went (gone_src, gone_rel) and the folder where most of
 * its files are now, the same contents at the same place inside it. */
typedef struct {
    int64_t src;
    char *rel;
} mv_place;

static int64_t files_alike(sqlite3_stmt *cnt, int64_t gs, const char *gr, int64_t ns, const char *nr)
{
    sqlite3_reset(cnt);
    sqlite3_bind_int64(cnt, 1, gs);
    sqlite3_bind_text(cnt, 2, gr, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(cnt, 3, ns);
    sqlite3_bind_text(cnt, 4, nr, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(cnt, 5, (int64_t)strlen(gr) + 1);
    int64_t n = sqlite3_step(cnt) == SQLITE_ROW ? sqlite3_column_int64(cnt, 0) : 0;
    sqlite3_reset(cnt);
    return n;
}

static void place_add(mv_place *v, int *n, int max, int64_t src, const char *rel)
{
    if (!rel || !*rel) return;
    for (int i = 0; i < *n; i++)
        if (v[i].src == src && strcmp(v[i].rel, rel) == 0) return;
    if (*n >= max) { *n = max + 1; return; }
    v[*n].src = src;
    v[*n].rel = bd_strdup(rel);
    if (v[*n].rel) (*n)++;
}

/* Where a file gone from under the folder grel (full path rel) may be
 * now, by a file nrel found new: the part of nrel before the same rest. */
static char *folder_of(const char *grel, const char *rel, const char *nrel)
{
    size_t gl = strlen(grel), rl = strlen(rel), nl = strlen(nrel);
    if (rl <= gl + 1) return NULL;
    size_t rest = rl - gl; /* "/x/y" */
    if (nl <= rest || strcmp(nrel + nl - rest, rel + gl) != 0) return NULL;
    char *f = malloc(nl - rest + 1);
    if (!f) return NULL;
    memcpy(f, nrel, nl - rest);
    f[nl - rest] = 0;
    return f;
}

/* SQL bd_reversed(path): its bytes from the last to the first, a blob. */
static void reversed_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    (void)argc;
    const unsigned char *t = sqlite3_value_text(argv[0]);
    int n = sqlite3_value_bytes(argv[0]);
    if (!t) return;
    unsigned char *r = sqlite3_malloc(n ? n : 1);
    if (!r) { sqlite3_result_error_nomem(ctx); return; }
    for (int i = 0; i < n; i++) r[i] = t[n - 1 - i];
    sqlite3_result_blob(ctx, r, n, sqlite3_free);
}

/* Matching moved files goes on for a moment after the scan was stopped, as
 * it is quick and what it finds is lost to the next scan otherwise; then it
 * stops too (moves_left). */
#define MATCH_ON_MS 2000
int bd_test_stop_matching = 0;
static int match_stopped(bd_catalog *cat, int64_t began_ms)
{
    if (bd_test_stop_matching) return 1;
    return bd_cancelled(cat) && bd_now_ms() - began_ms > MATCH_ON_MS;
}

static bd_status pair_in_folders(bd_catalog *cat, int64_t began_ms)
{
    int64_t reads = cat->reads_failed;
    sqlite3_stmt *dirs = NULL, *first = NULL, *same = NULL, *paired = NULL, *total = NULL, *cnt = NULL, *add = NULL, *left = NULL;
    bd_status s = BD_OK;
    {
        sqlite3_stmt *any;
        int some = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM temp.mv_new w WHERE w.node_id NOT IN (SELECT to_id FROM temp.mv_pair))",
                               -1, &any, NULL) == SQLITE_OK) {
            some = sqlite3_step(any) == SQLITE_ROW && sqlite3_column_int(any, 0);
            sqlite3_finalize(any);
        }
        if (!some) return BD_OK;
    }
    if (sqlite3_prepare_v2(cat->db, "SELECT n.source_id, n.rel_path FROM temp.scan_gone g CROSS JOIN nodes n ON n.id=g.node_id"
                                    " WHERE n.is_dir=1 AND n.deleted=1 AND n.rel_path<>'' ORDER BY n.source_id, n.rel_path",
                           -1, &dirs, NULL) != SQLITE_OK ||
        /* The first file gone from under the folder, and where files with
         * its contents were found new. These start from the files under the
         * folder (CROSS JOIN). */
        sqlite3_prepare_v2(cat->db, "SELECT n.rel_path, g.hash, g.size FROM nodes n CROSS JOIN temp.mv_gone g ON g.node_id=n.id"
                                    " WHERE n.source_id=?1 AND n.rel_path>?2||'/' AND n.rel_path<?2||'0' ORDER BY n.rel_path LIMIT 1",
                           -1, &first, NULL) != SQLITE_OK ||
        /* ... with the same path under its folder (U204): among many
         * files alike (empty ones), the one that moved with it is found
         * whatever order they come in, without going through the others:
         * ?3 that path from its end to its start ("txt.a/", up to "txt.a0"). */
        sqlite3_prepare_v2(cat->db, "SELECT n.source_id, n.rel_path FROM temp.mv_new w CROSS JOIN nodes n ON n.id=w.node_id"
                                    " WHERE w.hash=?1 AND w.size=?2 AND w.tail>bd_reversed(?3) AND w.tail<bd_reversed('0'||substr(?3,2))"
                                    " LIMIT 17", -1, &same, NULL) != SQLITE_OK ||
        /* A file gone from under it that is not paired yet. */
        sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes n CROSS JOIN temp.mv_gone g ON g.node_id=n.id"
                                    " WHERE n.source_id=?1 AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'"
                                    " AND n.id NOT IN (SELECT from_id FROM temp.mv_pair) LIMIT 1", -1, &left, NULL) != SQLITE_OK ||
        /* Files from under it already paired: where they went. */
        sqlite3_prepare_v2(cat->db, "SELECT n.rel_path, t.source_id, t.rel_path FROM nodes n CROSS JOIN temp.mv_pair p ON p.from_id=n.id"
                                    " CROSS JOIN nodes t ON t.id=p.to_id WHERE n.source_id=?1 AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'"
                                    " LIMIT 64", -1, &paired, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n CROSS JOIN temp.mv_gone g ON g.node_id=n.id"
                                    " WHERE n.source_id=?1 AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'", -1, &total, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n CROSS JOIN temp.mv_gone g ON g.node_id=n.id"
                                    " CROSS JOIN nodes m ON m.source_id=?3 AND m.rel_path=?4||substr(n.rel_path,?5) AND m.deleted=0"
                                    " CROSS JOIN temp.mv_new w ON w.node_id=m.id AND w.hash=g.hash AND w.size=g.size"
                                    " WHERE n.source_id=?1 AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'", -1, &cnt, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.mv_pair(from_id, to_id) SELECT n.id, m.id FROM nodes n"
                                    " CROSS JOIN temp.mv_gone g ON g.node_id=n.id"
                                    " CROSS JOIN nodes m ON m.source_id=?3 AND m.rel_path=?4||substr(n.rel_path,?5) AND m.deleted=0"
                                    " CROSS JOIN temp.mv_new w ON w.node_id=m.id AND w.hash=g.hash AND w.size=g.size"
                                    " WHERE n.source_id=?1 AND n.rel_path>?2||'/' AND n.rel_path<?2||'0'", -1, &add, NULL) != SQLITE_OK) {
        s = BD_ERR_DB;
        goto out;
    }
    while (bd_row(cat, dirs)) {
        int64_t gs = sqlite3_column_int64(dirs, 0);
        if (match_stopped(cat, began_ms)) { s = BD_ERR_CANCELLED; break; }
        /* Those of a folder that moved whole were paired with the folder
         * above it. */
        sqlite3_reset(left);
        sqlite3_bind_int64(left, 1, gs);
        sqlite3_bind_text(left, 2, (const char *)sqlite3_column_text(dirs, 1), -1, SQLITE_TRANSIENT);
        int some = sqlite3_step(left) == SQLITE_ROW;
        sqlite3_reset(left);
        if (!some) continue;
        char *gr = bd_strdup((const char *)sqlite3_column_text(dirs, 1));
        if (!gr) continue;
        mv_place cand[16];
        int nc = 0;
        sqlite3_reset(first);
        sqlite3_bind_int64(first, 1, gs);
        sqlite3_bind_text(first, 2, gr, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(first) == SQLITE_ROW) {
            char *frel = bd_strdup((const char *)sqlite3_column_text(first, 0));
            sqlite3_reset(same);
            sqlite3_bind_text(same, 1, (const char *)sqlite3_column_text(first, 1), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(same, 2, sqlite3_column_int64(first, 2));
            sqlite3_bind_text(same, 3, frel && strlen(frel) > strlen(gr) ? frel + strlen(gr) : "", -1, SQLITE_TRANSIENT);
            while (frel && bd_row(cat, same)) {
                char *f = folder_of(gr, frel, (const char *)sqlite3_column_text(same, 1));
                place_add(cand, &nc, 16, sqlite3_column_int64(same, 0), f);
                free(f);
            }
            sqlite3_reset(same);
            free(frel);
        }
        sqlite3_reset(first);
        /* Too many places alike (empty files): go by the files already
         * paired by their contents. */
        if (nc > 16) {
            for (int i = 0; i < 16; i++) free(cand[i].rel);
            nc = 0;
        }
        sqlite3_reset(paired);
        sqlite3_bind_int64(paired, 1, gs);
        sqlite3_bind_text(paired, 2, gr, -1, SQLITE_TRANSIENT);
        while (bd_row(cat, paired)) {
            char *f = folder_of(gr, (const char *)sqlite3_column_text(paired, 0), (const char *)sqlite3_column_text(paired, 2));
            int before = nc;
            place_add(cand, &nc, 16, sqlite3_column_int64(paired, 1), f);
            if (nc > 16) nc = before;
            free(f);
        }
        sqlite3_reset(paired);
        sqlite3_reset(total);
        sqlite3_bind_int64(total, 1, gs);
        sqlite3_bind_text(total, 2, gr, -1, SQLITE_TRANSIENT);
        int64_t all = sqlite3_step(total) == SQLITE_ROW ? sqlite3_column_int64(total, 0) : 0;
        sqlite3_reset(total);
        /* The one place where most of its files are, as they were. */
        int pick = -1, picks = 0;
        for (int i = 0; i < nc && all > 0; i++) {
            if (cand[i].src == gs && strcmp(cand[i].rel, gr) == 0) continue;
            if (files_alike(cnt, gs, gr, cand[i].src, cand[i].rel) * 2 > all) {
                pick = i;
                picks++;
            }
        }
        if (picks == 1) {
            sqlite3_reset(add);
            sqlite3_bind_int64(add, 1, gs);
            sqlite3_bind_text(add, 2, gr, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(add, 3, cand[pick].src);
            sqlite3_bind_text(add, 4, cand[pick].rel, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(add, 5, (int64_t)strlen(gr) + 1);
            if (sqlite3_step(add) != SQLITE_DONE) s = BD_ERR_DB;
            sqlite3_reset(add);
        }
        for (int i = 0; i < nc; i++) free(cand[i].rel);
        free(gr);
        if (s != BD_OK) break;
    }
out:
    sqlite3_finalize(dirs);
    sqlite3_finalize(first);
    sqlite3_finalize(same);
    sqlite3_finalize(paired);
    sqlite3_finalize(total);
    sqlite3_finalize(cnt);
    sqlite3_finalize(add);
    sqlite3_finalize(left);
    return bd_rows_ok(cat, reads, s);
}

/* The files of every root not deleted. -1 on an error. */
static int64_t live_files(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0", -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* Whether rel in root src was set to be encrypted before this scan: a
 * root pointed one folder up or down had its marks moved before the walk
 * (follow_root_move), so its old paths are looked up where they went. */
static int was_encrypted(bd_catalog *cat, int64_t src, const char *rel)
{
    sqlite3_stmt *q;
    char *mapped = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT up, pfx FROM temp.root_shifts WHERE source_id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, src);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 1)) {
            name_list pl;
            int parked = 0;
            path_names((const char *)sqlite3_column_text(q, 1), &pl);
            if (pl.n) mapped = rebase_rel(rel, sqlite3_column_int(q, 0), &pl, &parked);
            names_free(&pl);
        }
        sqlite3_finalize(q);
    }
    int enc = bd_encrypt_marked(cat, src, mapped ? mapped : rel) != 0;
    free(mapped);
    return enc;
}

/* BD_ERR_CANCELLED: stopped, for the caller to undo and leave to the next
 * scan. */
static bd_status merge_moves(bd_catalog *cat, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    int64_t began_ms = bd_now_ms(), reads = cat->reads_failed;
    if (sqlite3_create_function_v2(cat->db, "bd_reversed", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC, NULL, reversed_fn, NULL, NULL,
                                   NULL) != SQLITE_OK ||
        bd_exec(cat, "DELETE FROM temp.mv_gone; DELETE FROM temp.mv_new; DELETE FROM temp.mv_dirs; DELETE FROM temp.mv_pair;"
                     /* A file a bit-rot scan found damaged is known by the
                      * damaged contents it has now (U199): renamed before it
                      * was put right, it keeps its history and the warning. */
                     "INSERT INTO temp.mv_gone(node_id,hash,size) SELECT n.id, COALESCE(d.found_hash, v.hash), v.size"
                     " FROM temp.scan_gone g CROSS JOIN nodes n ON n.id=g.node_id JOIN versions v ON v.id=n.current_version_id"
                     " LEFT JOIN damaged_files d ON d.node_id=n.id AND d.version_id=n.current_version_id"
                     " WHERE n.is_dir=0 AND n.deleted=1;") != 0)
        return bd_fail_db(cat, "find moved files");
    /* The new files are looked at only where there is something to hold them
     * against: a file gone now, or before (kinds.situation 1, deleted, is
     * one left out too), or, for count_same_contents, a copy. On a first
     * scan that is nothing. */
    if (any_row(cat, "SELECT 1 FROM temp.scan_new WHERE EXISTS(SELECT 1 FROM temp.mv_gone) OR EXISTS(SELECT 1 FROM copies)"
                     " OR EXISTS(SELECT 1 FROM kinds WHERE situation&1) LIMIT 1") &&
        bd_exec(cat, /* A file new to the catalog has one version, never copied. One
                      * a stopped scan found (resumed scans count it new) may have
                      * been backed up or changed since: its versions and copies
                      * stay, so it is not taken for another file moved. */
                     "INSERT INTO temp.mv_new(node_id,hash,size,tail) SELECT n.id, v.hash, v.size, bd_reversed(n.rel_path) FROM temp.scan_new w"
                     " CROSS JOIN nodes n ON n.id=w.node_id JOIN versions v ON v.id=n.current_version_id"
                     " WHERE n.is_dir=0 AND n.deleted=0"
                     " AND NOT EXISTS(SELECT 1 FROM versions o WHERE o.node_id=n.id AND o.id<>v.id)"
                     " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id);") != 0)
        return bd_fail_db(cat, "find moved files");
    sqlite3_stmt *q = NULL, *get = NULL, *dirs = NULL, *drop = NULL, *mark[2] = {NULL, NULL};
    place_stmts place;
    memset(&place, 0, sizeof(place));
    bd_status s = BD_OK;
    /* A root pointed one folder up or down: each of its files is at the
     * path that says, also one of several with the same contents, or an
     * empty one (critique 0.26.0, 38). */
    if (any_row(cat, "SELECT 1 FROM temp.root_shifts LIMIT 1") &&
        bd_exec(cat, "INSERT OR IGNORE INTO temp.mv_pair(from_id, to_id) SELECT g.node_id, w.node_id"
                     " FROM temp.root_shifts h CROSS JOIN temp.mv_gone g JOIN nodes o ON o.id=g.node_id AND o.source_id=h.source_id"
                     " JOIN nodes n ON n.source_id=h.source_id AND n.rel_path=CASE WHEN h.up>0 THEN h.pfx||'/'||o.rel_path"
                     "  ELSE substr(o.rel_path, length(h.pfx)+2) END"
                     " JOIN temp.mv_new w ON w.node_id=n.id AND w.hash=g.hash AND w.size=g.size"
                     " WHERE h.up>=0 AND h.pfx<>'' AND (h.up>0 OR substr(o.rel_path, 1, length(h.pfx)+1)=h.pfx||'/')") != 0)
        return bd_fail_db(cat, "find moved files");
    /* Contents found once on each side are the same file moved. Empty
     * files, and files with the same contents as others, are paired by
     * where they are in a folder that moved (U204). */
    if (bd_exec(cat, "INSERT OR IGNORE INTO temp.mv_pair(from_id, to_id) SELECT g.node_id, w.node_id"
                     " FROM (SELECT MIN(node_id) AS node_id, hash, size FROM temp.mv_new WHERE size>0 GROUP BY hash, size"
                     "  HAVING COUNT(*)=1) w"
                     " CROSS JOIN temp.mv_gone g ON g.hash=w.hash AND g.size=w.size"
                     " WHERE (SELECT COUNT(*) FROM (SELECT 1 FROM temp.mv_gone x WHERE x.hash=w.hash AND x.size=w.size LIMIT 2))=1") != 0)
        return bd_fail_db(cat, "find moved files");
    s = pair_in_folders(cat, began_ms);
    if (s != BD_OK) return s == BD_ERR_CANCELLED ? s : bd_fail_db(cat, "find moved files");
    int64_t live = any_row(cat, "SELECT 1 FROM temp.mv_pair LIMIT 1") ? live_files(cat) : 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT p.to_id, p.from_id, w.before, g.before FROM temp.mv_pair p"
                                    " JOIN temp.scan_new w ON w.node_id=p.to_id JOIN temp.scan_gone g ON g.node_id=p.from_id",
                           -1, &q, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, s.name||'/'||n.rel_path, n.parent_id, n.source_id, n.rel_path FROM nodes n"
                           " JOIN sources s ON s.id=n.source_id WHERE n.id=?", -1, &get, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.mv_dirs(node_id) VALUES(?)", -1, &dirs, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "DELETE FROM nodes WHERE id=?", -1, &drop, NULL) != SQLITE_OK || place_begin(cat, &place) != 0) {
        s = bd_fail_db(cat, "find moved files");
        goto done;
    }
    /* mark: the statement for each kind of mark there is any of. */
    for (int t = 0; t < 2; t++) {
        static const char *const any[] = {"SELECT 1 FROM stars LIMIT 1", "SELECT 1 FROM encrypt_paths LIMIT 1"};
        static const char *const move[] = {
            "UPDATE OR IGNORE stars SET source_id=(SELECT source_id FROM nodes WHERE id=?1),"
            " rel_path=(SELECT rel_path FROM nodes WHERE id=?1) WHERE source_id=?2 AND rel_path=?3",
            "UPDATE OR IGNORE encrypt_paths SET source_id=(SELECT source_id FROM nodes WHERE id=?1),"
            " rel_path=(SELECT rel_path FROM nodes WHERE id=?1) WHERE source_id=?2 AND rel_path=?3",
        };
        sqlite3_stmt *a = NULL;
        int none = sqlite3_prepare_v2(cat->db, any[t], -1, &a, NULL) == SQLITE_OK && sqlite3_step(a) == SQLITE_DONE;
        sqlite3_finalize(a);
        if (!none && sqlite3_prepare_v2(cat->db, move[t], -1, &mark[t], NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "find moved files");
            goto done;
        }
    }
    typedef struct { int64_t to, from; int to_before, from_before; } pair;
    moved_list said = {NULL, 0, 0};
    mv_pairs went = {NULL, 0, 0};
    pair *pairs = NULL;
    size_t np = 0, cap = 0;
    while (bd_row(cat, q)) {
        if (np == cap) {
            size_t nc = cap ? cap * 2 : 64;
            pair *pp = realloc(pairs, nc * sizeof(pair));
            if (!pp) break;
            pairs = pp;
            cap = nc;
        }
        pairs[np].to = sqlite3_column_int64(q, 0);
        pairs[np].from = sqlite3_column_int64(q, 1);
        pairs[np].to_before = sqlite3_column_int(q, 2);
        pairs[np].from_before = sqlite3_column_int(q, 3);
        np++;
    }
    sqlite3_reset(q);
    for (size_t i = 0; i < np && s == BD_OK; i++) {
        if (match_stopped(cat, began_ms)) { s = BD_ERR_CANCELLED; break; }
        sqlite3_reset(get);
        sqlite3_bind_int64(get, 1, pairs[i].from);
        if (sqlite3_step(get) != SQLITE_ROW) continue;
        char *from_path = bd_strdup((const char *)sqlite3_column_text(get, 1));
        int64_t parent = sqlite3_column_type(get, 2) == SQLITE_NULL ? 0 : sqlite3_column_int64(get, 2);
        int64_t from_source = sqlite3_column_int64(get, 3);
        char *from_rel = bd_strdup((const char *)sqlite3_column_text(get, 4));
        sqlite3_reset(get);
        /* Where it is now, for the log: old -> new. */
        char *to_path = NULL;
        sqlite3_bind_int64(get, 1, pairs[i].to);
        if (sqlite3_step(get) == SQLITE_ROW) {
            to_path = bd_strdup((const char *)sqlite3_column_text(get, 1));
            pairs_add(&went, from_source, from_rel, sqlite3_column_int64(get, 3), (const char *)sqlite3_column_text(get, 4));
            if (went.n && from_rel && mark[1]) went.v[went.n - 1].enc = was_encrypted(cat, from_source, from_rel);
        }
        sqlite3_reset(get);
        int ok = place_take(cat, &place, pairs[i].from, pairs[i].to, 0) == 0;
        /* A star or an encrypt mark on the file itself moves with it. */
        for (int t = 0; t < 2 && ok && from_rel; t++) {
            if (!mark[t]) continue; /* there are none */
            sqlite3_reset(mark[t]);
            sqlite3_bind_int64(mark[t], 1, pairs[i].from);
            sqlite3_bind_int64(mark[t], 2, from_source);
            sqlite3_bind_text(mark[t], 3, from_rel, -1, SQLITE_TRANSIENT);
            sqlite3_step(mark[t]);
        }
        free(from_rel);
        if (ok && parent) {
            sqlite3_reset(dirs);
            sqlite3_bind_int64(dirs, 1, parent);
            sqlite3_step(dirs);
        }
        if (!ok) s = bd_fail_db(cat, "record a moved file");
        else {
            stats->files_moved++;
            if (!pairs[i].to_before) stats->files_new--;
            if (!pairs[i].from_before) stats->files_deleted--;
            moved_add(&said, from_path, to_path);
        }
        free(from_path);
        free(to_path);
    }
    free(pairs);
    /* A move gives a file its history back and takes none away: as many
     * files as before are there. Were it not so, what the scan found would
     * drop out of the database unseen, and a backup would call itself
     * complete without it. */
    if (s == BD_OK && np && (live < 0 || live_files(cat) != live)) s = BD_ERR_INVALID;
    if (s == BD_OK) moved_say(&said, log, log_ctx);
    else moved_say(&said, NULL, NULL);
    if (s == BD_OK) {
        follow_marks(cat, &went, stats, log, log_ctx);
        follow_skip_lines(cat, &went, stats, log, log_ctx);
        /* A file moved into a folder set to be encrypted, or out of one
         * (U203): its copies so far are as they were. */
        for (size_t i = 0; i < went.n && mark[1]; i++) {
            int enc = bd_encrypt_marked(cat, went.v[i].ts, went.v[i].tr) != 0;
            if (enc == went.v[i].enc) continue;
            char *name = mark_name(cat, went.v[i].ts, went.v[i].tr);
            if (enc)
                bd_logf(log, log_ctx, "moved into a folder set to be encrypted: %s; the next backup to each drive that has "
                                      "only a plain copy of it adds an encrypted one", name ? name : went.v[i].tr);
            else
                bd_logf(log, log_ctx, "moved out of a folder set to be encrypted: %s; its new copies are plain", name ? name : went.v[i].tr);
            free(name);
        }
    }
    pairs_free(&went);
    /* Folders left empty by moves were moved too: each is dropped, and then
     * the folder above it when that leaves it empty the same way. */
    if (s == BD_OK) {
        sqlite3_stmt *each = NULL, *empty = NULL;
        if (sqlite3_prepare_v2(cat->db, "SELECT node_id FROM temp.mv_dirs", -1, &each, NULL) != SQLITE_OK ||
            sqlite3_prepare_v2(cat->db, "SELECT COALESCE(n.parent_id,0) FROM nodes n WHERE n.id=? AND n.is_dir=1 AND n.deleted=1"
                                        " AND NOT EXISTS(SELECT 1 FROM nodes c WHERE c.parent_id=n.id)", -1, &empty, NULL) != SQLITE_OK)
            s = bd_fail_db(cat, "tidy moved folders");
        while (s == BD_OK && bd_row(cat, each)) {
            for (int64_t id = sqlite3_column_int64(each, 0); id;) {
                sqlite3_reset(empty);
                sqlite3_bind_int64(empty, 1, id);
                int64_t up = sqlite3_step(empty) == SQLITE_ROW ? sqlite3_column_int64(empty, 0) : -1;
                sqlite3_reset(empty);
                if (up < 0) break;
                sqlite3_reset(drop);
                sqlite3_bind_int64(drop, 1, id);
                if (sqlite3_step(drop) != SQLITE_DONE) { s = bd_fail_db(cat, "tidy moved folders"); break; }
                id = up;
            }
        }
        sqlite3_finalize(each);
        sqlite3_finalize(empty);
    }
done:
    sqlite3_finalize(q);
    sqlite3_finalize(get);
    sqlite3_finalize(dirs);
    sqlite3_finalize(drop);
    place_end(&place);
    sqlite3_finalize(mark[0]);
    sqlite3_finalize(mark[1]);
    return bd_rows_ok(cat, reads, s);
}

/* ---- Files in use --------------------------------------------------------- */

void bd_note_in_use(bd_catalog *cat, const char *path, int64_t size)
{
    sqlite3_stmt *u;
    if (!path || sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.in_use(path, size) VALUES(?,?)", -1, &u, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_text(u, 1, path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(u, 2, size);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

bd_status bd_list_in_use(bd_catalog *cat, bd_in_use_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT path, size FROM temp.in_use ORDER BY path", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list files in use");
    while (bd_row(cat, q))
        if (fn(ctx, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1)) != 0) break;
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_substitute_add(bd_catalog *cat, const char *path, const char *staged)
{
    sqlite3_stmt *u;
    if (!path || !staged) return bd_fail(cat, BD_ERR_INVALID, "no file given");
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.substitute(path, staged) VALUES(?,?)", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "use a shadow copy");
    sqlite3_bind_text(u, 1, path, -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 2, staged, -1, SQLITE_STATIC);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    cat->substitutes = 1;
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "use a shadow copy");
}

void bd_substitutes_clear(bd_catalog *cat)
{
    bd_exec(cat, "DELETE FROM temp.substitute");
    cat->substitutes = 0;
}

char *bd_substitute_for(bd_catalog *cat, const char *path)
{
    sqlite3_stmt *q;
    char *r = NULL;
    /* Asked for every file read, and nearly always there is none. */
    if (!cat->substitutes) return NULL;
    if (!path || sqlite3_prepare_v2(cat->db, "SELECT staged FROM temp.substitute WHERE path=?", -1, &q, NULL) != SQLITE_OK) return NULL;
    sqlite3_bind_text(q, 1, path, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) r = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return r;
}

bd_status bd_scan(bd_catalog *cat, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    return bd_scan_ex(cat, NULL, stats, log, log_ctx);
}

/* A file whose place a folder of the same name took, and that is found
 * nowhere else. */
static void say_kind_changed(bd_catalog *cat, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.rel_path FROM temp.scan_kind k CROSS JOIN nodes n ON n.id=k.node_id"
                                    " WHERE n.deleted=1 AND n.current_version_id IS NOT NULL ORDER BY n.source_id, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q))
        bd_logf(log, log_ctx, "a file is a folder now: %s; the file is kept as a deleted file, with its copies",
                (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
}

/* ---- Files left out, and whether they are still there ------------------------
 *
 * The walk does not meet what a skip rule leaves out, so of the files it was
 * begun for the catalog said "still in its folder" for ever. A look at each
 * name, in the roots this scan went through whole: one that is gone was
 * deleted, and what drives hold of it is all there is. It counts as seen
 * (deleted_ack): the user had put it aside, so it is no part of many files
 * deleted at once. One that is there again (restored) is left out as before.
 * What a restore has yet to bring back is neither.
 *
 * Nor was anything deleted that is not in a folder looked into for the first
 * time since the PC was lost or the root was pointed at it (behind.c): nobody
 * asks for those while the rule stands, but a restore brings them, and once it
 * does not leave them out they wait like the others (left_out_over). So they
 * are marked as not here, and those that are, as maybe older: they are not
 * read now. 0, or -1. */
typedef struct { int64_t id; int act, now; } left_out_row;
enum { LEFT_GONE, LEFT_AGAIN, LEFT_NOT_HERE, LEFT_MAYBE_OLDER };

static int look_left_out_of(bd_catalog *cat, int64_t src, const char *root, int64_t job, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    int unknown = (bd_behind_unknown(cat, src) & BD_UNKNOWN_SCAN) != 0;
    sqlite3_stmt *q, *u = NULL, *g = NULL, *m = NULL;
    left_out_row *v = NULL;
    size_t n = 0, cap = 0;
    char *dir = NULL;
    int dir_gone = 0, ok = 1;
    bd_stat_t st;
    if (bd_stat(root, &st) != 0 || !st.is_dir) return 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.rel_path, n.left_out, EXISTS(SELECT 1 FROM past p WHERE p.node_id=n.id AND p.to_job=?2 AND p.state&" BD_STR(BD_PAST_DELETED) "=0), n.unread"
                                    " FROM kinds k CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=k.id WHERE k.source_id=?1 AND k.situation&" BD_STR(BD_PAST_DELETED)
                                    " AND n.deleted<>0 AND (n.left_out<>0 OR EXISTS(SELECT 1 FROM past p WHERE p.node_id=n.id AND p.state&" BD_STR(BD_PAST_LEFT_OUT) "))"
                                    " AND NOT EXISTS(SELECT 1 FROM restore_waits w WHERE w.node_id=n.id) ORDER BY n.rel_path", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, src);
    sqlite3_bind_int64(q, 2, job);
    while (ok && bd_row(cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 1);
        char *full = rel ? bd_path_join(root, rel) : NULL, *up = rel ? bd_rel_dirname(rel) : NULL;
        if (!full || !up) {
            ok = 0;
        } else {
            /* Of a folder that is gone, each file is. */
            if (!dir || strcmp(dir, up) != 0) {
                char *at = *up ? bd_path_join(root, up) : NULL;
                dir_gone = at && bd_stat_ex(at, &st) == 1;
                free(at);
                free(dir);
                dir = up;
                up = NULL;
            }
            int rc = dir_gone ? 1 : bd_stat_ex(full, &st), out = sqlite3_column_int(q, 2) != 0;
            int gone = rc == 1 || (rc == 0 && !st.is_file), here = rc == 0 && !gone, why = sqlite3_column_int(q, 4), act = -1;
            if (!out) act = here ? LEFT_AGAIN : -1;
            else if (why == BD_UNREAD_MISSING_NO || (unknown && why < BD_UNREAD_OLDER_NO)) act = here ? LEFT_MAYBE_OLDER : gone && why != BD_UNREAD_MISSING_NO ? LEFT_NOT_HERE : -1;
            else act = gone ? LEFT_GONE : -1;
            if (act >= 0) {
                if (n == cap) {
                    size_t c = cap ? cap * 2 : 64;
                    left_out_row *more = realloc(v, c * sizeof(*v));
                    if (more) { v = more; cap = c; }
                    else ok = 0;
                }
                if (ok) {
                    v[n].id = sqlite3_column_int64(q, 0);
                    v[n].act = act;
                    v[n++].now = sqlite3_column_int(q, 3);
                }
            }
        }
        free(full);
        free(up);
    }
    free(dir);
    sqlite3_finalize(q);
    /* Not when the root's disk went while they were looked for. */
    if (ok && n && bd_stat(root, &st) == 0 && st.is_dir) {
        int64_t gone = 0, away = 0;
        ok = sqlite3_prepare_v2(cat->db, "UPDATE nodes SET left_out=?2, deleted_ack=CASE WHEN ?2 THEN deleted_ack ELSE 1 END, unread=CASE WHEN " BD_SQL_BEHIND("nodes") " THEN 0 ELSE unread END WHERE id=?1", -1, &u, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "UPDATE nodes SET unread=?2, unread_size=NULL, unread_ms=(SELECT started_ms FROM jobs WHERE id=?3) WHERE id=?1", -1, &m, NULL) == SQLITE_OK &&
             sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.scan_gone(node_id) VALUES(?)", -1, &g, NULL) == SQLITE_OK;
        for (size_t i = 0; ok && i < n; i++) {
            int mark = v[i].act == LEFT_NOT_HERE || v[i].act == LEFT_MAYBE_OLDER;
            sqlite3_stmt *w = mark ? m : u;
            sqlite3_reset(w);
            sqlite3_bind_int64(w, 1, v[i].id);
            sqlite3_bind_int(w, 2, v[i].act == LEFT_NOT_HERE ? BD_UNREAD_MISSING_NO : v[i].act == LEFT_MAYBE_OLDER ? BD_UNREAD_OLDER_NO : v[i].act == LEFT_AGAIN);
            if (mark) sqlite3_bind_int64(w, 3, job);
            ok = sqlite3_step(w) == SQLITE_DONE;
            away += v[i].act == LEFT_NOT_HERE;
            if (v[i].act != LEFT_GONE) continue;
            sqlite3_reset(g);
            sqlite3_bind_int64(g, 1, v[i].id);
            sqlite3_step(g);
            gone++;
            if (v[i].now && stats->files_left_out > 0) stats->files_left_out--; /* the rule and the deletion came between two scans */
        }
        stats->files_deleted += gone;
        stats->files_left_out_gone += gone;
        if (away)
            bd_logf(log, log_ctx, "files that a skip rule leaves out and that are not in %s now: %lld. Your drives hold them as they were when that "
                                  "began, and a restore brings them back", root, (long long)away);
    }
    sqlite3_finalize(m);
    sqlite3_finalize(u);
    sqlite3_finalize(g);
    free(v);
    return ok ? 0 : -1;
}

/* Files marked so that no rule leaves out any more: they are held against the
 * last backup by the scan that follows (behind.c), as if no rule had been, but
 * for the time it was. 0, or -1. */
static int left_out_over(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t *ids = NULL, src = 0;
    size_t n = 0, cap = 0;
    skip_list all = {0}, own = {0};
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS left_out_back(id INTEGER PRIMARY KEY); DELETE FROM temp.left_out_back") != 0 ||
        sqlite3_prepare_v2(cat->db, "SELECT n.id, n.source_id, n.rel_path FROM nodes n INDEXED BY nodes_unread WHERE n.is_dir=0 AND n.unread<>0 AND " BD_SQL_BEHIND("n")
                                    " AND n.left_out<>0 AND " BD_SQL_ACTIVE("n") " ORDER BY n.source_id", -1, &q, NULL) != SQLITE_OK)
        return -1;
    int ok = 1;
    while (ok && bd_row(cat, q)) {
        if (sqlite3_column_int64(q, 1) != src) {
            char *a = src ? NULL : bd_skip_list_get(cat), *o = bd_source_skip_get(cat, sqlite3_column_int64(q, 1));
            if (!src) skip_parse(a ? a : "", &all);
            if (src) skip_free(&own);
            skip_parse(o ? o : "", &own);
            ok = o && (src || a);
            src = sqlite3_column_int64(q, 1);
            free(a);
            free(o);
        }
        const char *rel = (const char *)sqlite3_column_text(q, 2);
        if (!ok || !rel || skip_any(&all, rel, 0) || skip_any(&own, rel, 0)) continue;
        if (n == cap) {
            size_t c = cap ? cap * 2 : 64;
            int64_t *more = realloc(ids, c * sizeof(*more));
            if (!more) { ok = 0; break; }
            ids = more;
            cap = c;
        }
        ids[n++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    skip_free(&all);
    skip_free(&own);
    if (ok && n) {
        int own_txn = bd_txn_begin(cat);
        ok = own_txn >= 0 && bd_edit_begin(cat) != 0 && sqlite3_prepare_v2(cat->db, "INSERT INTO temp.left_out_back(id) VALUES(?)", -1, &q, NULL) == SQLITE_OK;
        for (size_t i = 0; ok && i < n; i++) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, ids[i]);
            ok = sqlite3_step(q) == SQLITE_DONE;
        }
        if (own_txn >= 0) sqlite3_finalize(q);
        ok = ok && bd_exec(cat, "UPDATE nodes SET " BD_SQL_IS_THERE " WHERE id IN (SELECT id FROM temp.left_out_back);"
                                " UPDATE nodes SET " BD_SQL_IS_THERE " WHERE deleted<>0 AND id IN (WITH RECURSIVE up(id) AS (SELECT n.parent_id FROM temp.left_out_back b JOIN nodes n ON n.id=b.id"
                                "  UNION SELECT n.parent_id FROM up JOIN nodes n ON n.id=up.id WHERE n.parent_id IS NOT NULL) SELECT id FROM up)") == 0;
        bd_edit_end(cat);
        if (bd_txn_end(cat, own_txn, ok) != 0) ok = 0;
    }
    free(ids);
    return ok ? 0 : -1;
}

static int look_left_out(bd_catalog *cat, int64_t job, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    int rc = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.id, s.path FROM root_scans r JOIN sources s ON s.id=r.source_id WHERE r.job_id=?1 AND r.whole<>0", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, job);
    while (rc == 0 && bd_row(cat, q))
        if (sqlite3_column_text(q, 1)) rc = look_left_out_of(cat, sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), job, stats, log, log_ctx);
    sqlite3_finalize(q);
    return rc;
}

bd_status bd_scan_ex(bd_catalog *cat, const bd_scan_opts *opts, bd_scan_stats *stats, bd_log_fn log, void *log_ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    bd_scan_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    bd_cancel_reset(cat);
    int bitrot = opts && opts->bitrot;
    /* Only the files in use: listed before the list is emptied below (the
     * scan lists again those it still cannot read). */
    int only_in_use = opts && opts->in_use;
    if (!only_in_use) {
        /* What a restore cut short left, too. */
        bd_status ws = bd_waits_settle(cat);
        if (ws != BD_OK) return ws;
    }
    in_use_paths iu = {NULL, 0, 0, 0, 0};
    bd_status ls = only_in_use ? bd_list_in_use(cat, in_use_path_cb, &iu) : BD_OK;
    if (ls != BD_OK || iu.nomem) {
        for (size_t i = 0; i < iu.n; i++) free(iu.path[i]);
        free(iu.path);
        return ls != BD_OK ? ls : bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }

    sqlite3_stmt *q;
    /* Roots no longer backed up are left as they are: not scanned, so
     * nothing in them is marked deleted. */
    if (sqlite3_prepare_v2(cat->db, "SELECT id, path, COALESCE(scan_mark,0), active FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list backup roots");
    typedef struct { int64_t id; char *path; int held; } src; /* held: another disk is at its path */
    src *list = NULL;
    size_t len = 0;
    int64_t now_ms = bd_now_ms(), scan_ms = now_ms;
    while (bd_row(cat, q)) {
        /* last_seen_ms marks what this scan saw, so it must move forward,
         * also when the PC's clock does not. */
        int64_t prev = sqlite3_column_int64(q, 2);
        if (scan_ms <= prev) scan_ms = prev + 1;
        if (!sqlite3_column_int(q, 3)) {
            if (!only_in_use) stats->roots_stopped++;
            continue;
        }
        src *nl = realloc(list, (len + 1) * sizeof(src));
        if (!nl) break;
        list = nl;
        list[len].id = sqlite3_column_int64(q, 0);
        list[len].path = bd_strdup((const char *)sqlite3_column_text(q, 1));
        list[len].held = 0;
        len++;
    }
    sqlite3_finalize(q);

    /* The last scan's count is the best guess of how many files there are. */
    int64_t expect = only_in_use ? (int64_t)iu.n : 0, expect_bytes = only_in_use ? iu.bytes : 0;
    if (!only_in_use &&
        sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(files),0), COALESCE(SUM(bytes),0) FROM kinds n WHERE NOT situation&1 AND " BD_SQL_ACTIVE("n"),
                           -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) {
            expect = sqlite3_column_int64(q, 0);
            expect_bytes = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    bd_progress_begin(cat, bitrot ? "bit-rot scan" : "scan", expect, bitrot ? expect_bytes : 0);
    bd_exec(cat, "DELETE FROM temp.in_use; DELETE FROM temp.bitrot_unread; DELETE FROM temp.scan_new; DELETE FROM temp.scan_gone;"
                 " DELETE FROM temp.scan_kind; DELETE FROM temp.same_date; DELETE FROM temp.root_shifts; DELETE FROM temp.left_out_was;");
    /* Moved files a scan stopped before matching (moves_left): the files
     * it, or one after it, found new and gone are looked at again. */
    char left_at[32];
    int moves_left = !only_in_use && bd_setting_get(cat, "moves_left", left_at, sizeof(left_at));
    if (moves_left &&
        sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.scan_new(node_id, before) SELECT n.id, 1 FROM nodes n WHERE n.is_dir=0"
                                    " AND n.deleted=0 AND EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id)"
                                    " AND NOT EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id AND v.first_job<?1)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, strtoll(left_at, NULL, 10));
        sqlite3_step(q);
        sqlite3_finalize(q);
        if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.scan_gone(node_id, before) SELECT n.id, 1 FROM nodes n"
                                        " WHERE n.deleted=1 AND n.left_out=0 AND n.since>=?1", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, strtoll(left_at, NULL, 10));
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
    }
    if (!only_in_use)
        bd_exec(cat, "INSERT INTO temp.left_out_was(ident, made_ns, mtime_ns, is_dir, source_id, path_key, own, line, rel_path)"
                     " SELECT ident, made_ns, mtime_ns, is_dir, source_id, path_key, own, line, rel_path FROM left_out_items WHERE ident<>''");
    /* A root's folder is where it was last, on the disk it was on: the disk
     * there now is held against that first, as a drive letter goes to the
     * next disk plugged in (rootdisk.c). A root whose disk is elsewhere now
     * goes with it. One that is not there is looked for by its files, and
     * pointed at the one place holding them, unless that is on another disk
     * than its own. So is a root kept as it was typed from the current
     * folder (by 0.13.0 and older), which then gets its full path. */
    for (size_t i = 0; i < len; i++) {
        bd_stat_t rst;
        int full = list[i].path && bd_path_is_full(list[i].path);
        if (!list[i].path) continue;
        if (full && bd_stat(list[i].path, &rst) == 0 && rst.is_dir) {
            if (bd_root_disk_at(cat, list[i].id, list[i].path) != BD_ROOT_DISK_OTHER) continue;
            list[i].held = 1;
        }
        if (only_in_use) continue;
        char wkey[48], wval[8];
        snprintf(wkey, sizeof(wkey), "wait_disk.%lld", (long long)list[i].id);
        int waits = bd_setting_get(cat, wkey, wval, sizeof(wval));
        char *p = full ? bd_root_own_place(cat, list[i].id, list[i].path) : NULL;
        if (p && bd_root_follow(cat, list[i].id, p) == BD_OK) {
            bd_logf(log, log_ctx, "backup root %s is now at %s: its disk is there now", list[i].path, p);
            stats->roots_found++;
            free(list[i].path);
            list[i].path = p;
            list[i].held = 0;
            continue;
        }
        free(p);
        if (list[i].held && !bd_source_other_disk(cat, list[i].id)) {
            list[i].held = 0;
            continue;
        }
        if (list[i].held) {
            stats->roots_missing++;
            note_other_disk(cat, list[i].id);
            if (waits) {
                stats->roots_waiting++;
                bd_logf(log, log_ctx, "backup root %s waits for its disk to be plugged in (another disk is there now); skipped (nothing marked "
                                      "deleted)", list[i].path);
                continue;
            }
            stats->roots_other_disk++;
            bd_logf(log, log_ctx, "backup root %s is on another disk now than the one it was on, so the folder there may be an older copy of it: "
                                  "left as it was (nothing marked deleted, nothing backed up). Plug in the disk it was on, or if its files are "
                                  "on this disk now, point the root at %s with root-move", list[i].path, list[i].path);
            continue;
        }
        /* A root that waits for its disk is on that disk: a copy of it
         * somewhere else is not it. */
        if (full && waits && !bd_root_disk_there(cat, list[i].id, list[i].path)) continue;
        int64_t found = 0, checked = 0, sure_found = 0, sure_checked = 0;
        int places = 0;
        p = bd_source_find(cat, list[i].id, &found, &checked, &places);
        /* Nor is a copy on another disk than the root's. */
        int other = p && bd_root_disk_differs(cat, list[i].id, p);
        /* Pointed there without asking only when nearly every file is
         * there and a few hold their contents; otherwise the user is asked
         * (the root stays missing, and the window offers the folders). */
        int sure = p && !other && places == 1 && bd_source_place_sure(cat, list[i].id, p, &sure_found, &sure_checked);
        /* Where it was, to say so if that folder comes back. */
        char *was = sure && full ? bd_root_moved_text(cat, list[i].id, list[i].path) : NULL;
        if (sure && bd_source_relocate(cat, list[i].id, p) == BD_OK) {
            bd_logf(log, log_ctx, "backup root %s is now at %s: found it there by its files (%lld of %lld checked, and the "
                                  "contents of the smallest ones)",
                    list[i].path, p, (long long)sure_found, (long long)sure_checked);
            stats->roots_found++;
            bd_root_note_moved(cat, list[i].id, was);
            free(was);
            free(list[i].path);
            list[i].path = p;
            continue;
        }
        free(was);
        if (p && places > 1)
            bd_logf(log, log_ctx, "backup root %s is not where it was, and %lld folders hold its files, so none was picked: "
                                  "say where it is now. One is %s (%lld of %lld checked)",
                    list[i].path, (long long)places, p, (long long)found, (long long)checked);
        else if (other)
            bd_logf(log, log_ctx, "backup root %s is not where it was, and the disk it was on is not plugged in. %s holds its files (%lld of %lld "
                                  "checked), but on another disk, so it may be a copy of the root: plug in its disk, or if the root is there "
                                  "now, point it there",
                    list[i].path, p, (long long)found, (long long)checked);
        else if (p)
            bd_logf(log, log_ctx, "backup root %s is not where it was. %s holds %lld of the %lld of its files checked, which is "
                                  "not enough to point the root there without asking: say where it is now",
                    list[i].path, p, (long long)found, (long long)checked);
        free(p);
    }
    /* A root pointed somewhere else by its files whose old folder is back,
     * holding them: say so, as only one of the two is backed up. */
    for (size_t i = 0; i < len && !only_in_use; i++) {
        int back = 0;
        char *old = list[i].held ? NULL : bd_source_old_place(cat, list[i].id, &back);
        if (old && back) {
            stats->roots_back++;
            bd_logf(log, log_ctx, "backup root %s was in another folder before, and that is plugged in or there again: %s. Only %s "
                                  "is backed up. If %s is the real one, point the root back there",
                    list[i].path, old, list[i].path, old);
        }
        free(old);
    }
    /* The roots' disks are noted after the roots are scanned, so a root
     * held back by this scan keeps the disk it was on (critique 0.25.0, 61). */
    if (!only_in_use && left_out_over(cat) != 0) bd_applog("the database could not note which files no skip rule leaves out any more: %s", sqlite3_errmsg(cat->db));
    /* The scan's own record is bookkeeping: saved with the scan's changes,
     * when it has any (bd_catalog_defer_bookkeeping). */
    int began = bd_exec(cat, "BEGIN") == 0;
    int64_t job = bd_job_start(cat, bitrot ? "bit-rot scan" : "scan", 0);
    if (began && bd_commit_bookkeeping(cat, sqlite3_total_changes64(cat->db)) != 0) {
        bd_exec(cat, "ROLLBACK");
        job = 0;
    }
    /* One time for what this scan is said to have found. */
    if (job && sqlite3_prepare_v2(cat->db, "SELECT started_ms FROM jobs WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, job);
        if (sqlite3_step(q) == SQLITE_ROW) now_ms = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }

    bd_status s = BD_OK;
    char *patterns = bd_skip_list_get(cat);
    skip_list skip;
    skip_parse(patterns, &skip);
    free(patterns);
    /* Hashing threads: one fewer than the processors, at most four, at
     * least one. They start only when a file needs hashing. */
    hash_pool *pool = calloc(1, sizeof(*pool));
    if (!pool) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    else {
        pool->workers = bd_cpu_count() - 1;
        if (pool->workers > 4) pool->workers = 4;
        if (pool->workers < 1) pool->workers = 1;
        if (bd_test_scan_workers) pool->workers = bd_test_scan_workers < 0 ? 0 : bd_test_scan_workers;
        if (pool->workers > HASH_MAX_WORKERS) pool->workers = HASH_MAX_WORKERS;
        pool->low = bd_option_get(cat, "low_priority");
    }
    for (size_t i = 0; i < len && s == BD_OK; i++) {
        in_use_files files = {NULL, 0};
        if (only_in_use && in_use_under(&iu, list[i].path, &files) != 0) {
            s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
            break;
        }
        if (only_in_use && !files.n) continue;
        if (list[i].held) {
            in_use_files_free(&files);
            continue;
        }
        bd_logf(log, log_ctx, "scanning %s", list[i].path);
        bd_scan_stats before = *stats;
        s = scan_source(cat, &skip, bitrot, pool, list[i].id, list[i].path, scan_ms, now_ms, only_in_use ? &files : NULL, stats, log,
                        log_ctx);
        in_use_files_free(&files);
        if (s == BD_OK && stats->roots_emptied > before.roots_emptied) {
            /* The folder there holds other files: say where its own are,
             * when another folder holds them. The user decides. */
            int64_t found = 0, checked = 0;
            char *p = bd_source_find(cat, list[i].id, &found, &checked, NULL);
            if (p)
                bd_logf(log, log_ctx, "the files of backup root %s are in %s (%lld of %lld checked): if that is where it "
                                      "is now, point the root there",
                        list[i].path, p, (long long)found, (long long)checked);
            free(p);
        }
    }
    if (pool) pool_stop(pool);
    free(pool);
    skip_free(&skip);
    for (size_t i = 0; i < len && !only_in_use; i++) bd_root_note_disk(cat, list[i].id, list[i].path);
    for (size_t i = 0; i < len; i++) free(list[i].path);
    free(list);
    for (size_t i = 0; i < iu.n; i++) free(iu.path[i]);
    free(iu.path);
    /* Moves are matched across every root this scan finished, cancelled or
     * not: what it finished is recorded either way. (Files in use read
     * again were not new to it.) */
    if (!only_in_use && (s == BD_OK || s == BD_ERR_CANCELLED)) {
        if (bd_exec(cat, "BEGIN") == 0) {
            bd_scan_stats found = *stats;
            bd_status m = bd_behind_before_moves(cat) == 0 ? merge_moves(cat, stats, log, log_ctx) : bd_fail_db(cat, "find moved files");
            if (m == BD_ERR_CANCELLED || m == BD_ERR_INVALID) {
                /* Undone: every file is in the database where the scan found
                 * it, the moved ones as new, with their old places as
                 * deleted files. */
                bd_exec(cat, "ROLLBACK");
                *stats = found;
                if (m == BD_ERR_CANCELLED) {
                    char at[32];
                    snprintf(at, sizeof(at), "%lld", (long long)job);
                    if (!moves_left) bd_setting_set(cat, "moves_left", at);
                    bd_logf(log, log_ctx, "stopped while moved files were matched with where they were: the next scan does that");
                    s = bd_fail_cancelled(cat);
                } else {
                    stats->errors++;
                    bd_logf(log, log_ctx, "moved files could not be matched with where they were, so they count as new and are "
                                          "copied again; please report this");
                }
                m = bd_exec(cat, "BEGIN") == 0 ? BD_OK : BD_ERR_DB;
            } else if (m == BD_OK && moves_left && bd_setting_del(cat, "moves_left") != 0) {
                m = BD_ERR_DB;
            }
            if (m == BD_OK && look_left_out(cat, job, stats, log, log_ctx) != 0) m = bd_fail_db(cat, "look for the files left out");
            if (m == BD_OK && bd_behind_scan_end(cat, stats, log, log_ctx) != 0) m = bd_fail_db(cat, "record the files not brought up to date yet");
            if (m == BD_OK && bd_commit(cat) == 0) {
                say_kind_changed(cat, log, log_ctx);
                count_same_contents(cat, stats);
                say_lost_marks(cat, stats, log, log_ctx);
                /* Many files changed at once: remembered until the user
                 * accepts it (U162), so a backup to a drive that holds none
                 * of them does not take them in without a word. */
                if (s == BD_OK && bd_exec(cat, "BEGIN") == 0) {
                    if (bd_change_clear(cat, job, stats, log, log_ctx) != 0 || bd_commit(cat) != 0) {
                        stats->files_junk = stats->change_over = 0;
                        stats->change_rest = 0;
                        bd_exec(cat, "ROLLBACK");
                    }
                }
                if (s == BD_OK && bd_exec(cat, "BEGIN") == 0) {
                    if (bd_mass_change_hold_scan(cat, job) == BD_OK) bd_commit(cat);
                    else bd_exec(cat, "ROLLBACK");
                }
                /* Files gone from their folder that no drive holds: the user
                 * should hear about these first. */
                if (sqlite3_prepare_v2(cat->db,
                                       "WITH g AS (SELECT n.id AS id, n.current_version_id AS v, " BD_SQL_UNREAD("n") " AS stale,"
                                       "  EXISTS(SELECT 1 FROM versions v CROSS JOIN copies c ON c.version_id=v.id"
                                       "   WHERE v.node_id=n.id) AS any_copy,"
                                       "  EXISTS(SELECT 1 FROM versions v CROSS JOIN copies c ON c.version_id=v.id"
                                       "   WHERE v.node_id=n.id AND c.state='ok') AS good,"
                                       "  EXISTS(SELECT 1 FROM versions v CROSS JOIN copies c ON c.version_id=v.id"
                                       "   WHERE v.node_id=n.id AND c.state='ok' AND " BD_SQL_USABLE("c") ") AS here"
                                       "  FROM temp.scan_gone sg CROSS JOIN nodes n ON n.id=sg.node_id WHERE n.is_dir=0)"
                                       " SELECT COALESCE(SUM(NOT good),0), COALESCE(SUM(NOT good AND any_copy),0),"
                                       " COALESCE(SUM(here AND (stale OR NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=g.v"
                                       "  AND c.state='ok' AND " BD_SQL_USABLE("c") "))),0), COALESCE(SUM(good AND NOT here),0) FROM g",
                                       -1, &q, NULL) == SQLITE_OK) {
                    if (sqlite3_step(q) == SQLITE_ROW) {
                        stats->deleted_no_copy = sqlite3_column_int64(q, 0);
                        stats->deleted_no_good = sqlite3_column_int64(q, 1);
                        stats->deleted_older_only = sqlite3_column_int64(q, 2);
                        stats->deleted_lost_only = sqlite3_column_int64(q, 3);
                    }
                    sqlite3_finalize(q);
                }
            } else {
                bd_exec(cat, "ROLLBACK");
                if (s == BD_OK) s = m != BD_OK ? m : bd_fail_db(cat, "record moved files");
            }
        } else if (s == BD_OK) {
            s = bd_fail_db(cat, "record moved files");
        }
    }
    /* Not the roots that wait for their disk as asked, nor one that is there
     * but emptied: each has its own line (full pass 0.23.0, U145). */
    int64_t not_found = stats->roots_missing - stats->roots_waiting - stats->roots_emptied - stats->roots_other_disk;
    if (not_found > 0)
        bd_logf(log, log_ctx, "%lld backup root(s) could not be found; nothing in them was marked deleted", (long long)not_found);
    if (s == BD_OK && !only_in_use) bd_recover_lacks_known(cat);
    bd_report(cat, stats->files_seen, NULL, 1);
    bd_progress_end(cat);
    began = bd_exec(cat, "BEGIN") == 0;
    int64_t own = bd_own_begin(cat);
    bd_job_finish(cat, job, s == BD_ERR_CANCELLED ? "stopped" : s != BD_OK ? "failed" : stats->errors ? "partial" : "done",
                  stats->files_seen, stats->errors, stats->bytes_hashed);
    /* No view tells by when a scan ended: what was counted since it (a mass
     * change) is not counted again (bd_memo_key). */
    bd_own_end(cat, own);
    if (began && bd_commit_bookkeeping(cat, sqlite3_total_changes64(cat->db)) != 0) bd_exec(cat, "ROLLBACK");
    return bd_rows_ok(cat, reads, s);
}

/* ---- What the last scan found ---------------------------------------------- */

static bd_status list_damaged(bd_catalog *cat, const char *sql, bd_damaged_fn fn, void *ctx);

/* How many drives in use hold a good copy of the file's version. */
#define DAMAGED_COPIES                                                                                     \
    "(SELECT COUNT(*) FROM copies c WHERE c.version_id=n.current_version_id AND c.state='ok' AND " BD_SQL_USABLE("c") ")"

bd_status bd_list_damaged(bd_catalog *cat, bd_damaged_fn fn, void *ctx)
{
    /* An entry stands while the version it was found against is still the
     * file's and the file is still in its folder (another program, or an
     * earlier BRODALF, may have recorded a new version since). */
    return list_damaged(cat,
                        "SELECT n.id, n.source_id, s.name, n.rel_path, n.size, v.hash, d.found_hash, d.found_ms, n.current_version_id,"
                        " " DAMAGED_COPIES " FROM damaged_files d"
                        " JOIN nodes n ON n.id=d.node_id AND n.current_version_id=d.version_id AND n.deleted=0"
                        " JOIN sources s ON s.id=n.source_id"
                        " LEFT JOIN versions v ON v.id=n.current_version_id ORDER BY s.name, n.rel_path",
                        fn, ctx);
}

bd_status bd_list_bitrot_unread(bd_catalog *cat, bd_damaged_fn fn, void *ctx)
{
    return list_damaged(cat,
                        "SELECT n.id, n.source_id, s.name, n.rel_path, n.size, v.hash, '', 0, n.current_version_id,"
                        " " DAMAGED_COPIES " FROM temp.bitrot_unread d"
                        " JOIN nodes n ON n.id=d.node_id AND n.deleted=0 JOIN sources s ON s.id=n.source_id"
                        " LEFT JOIN versions v ON v.id=n.current_version_id ORDER BY s.name, n.rel_path",
                        fn, ctx);
}

static bd_status list_damaged(bd_catalog *cat, const char *sql, bd_damaged_fn fn, void *ctx)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list damaged files");
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        bd_damaged_info d;
        memset(&d, 0, sizeof(d));
        d.node_id = sqlite3_column_int64(q, 0);
        d.source_id = sqlite3_column_int64(q, 1);
        d.source_name = (const char *)sqlite3_column_text(q, 2);
        d.rel_path = (const char *)sqlite3_column_text(q, 3);
        d.size = sqlite3_column_int64(q, 4);
        d.hash_on_record = sqlite3_column_text(q, 5) ? (const char *)sqlite3_column_text(q, 5) : "";
        d.hash_found = (const char *)sqlite3_column_text(q, 6);
        d.found_ms = sqlite3_column_int64(q, 7);
        d.version_id = sqlite3_column_int64(q, 8);
        d.copies = sqlite3_column_int(q, 9);
        if (fn(ctx, &d) != 0) { rc = SQLITE_DONE; break; }
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "list damaged files");
    return BD_OK;
}

bd_status bd_last_bitrot_scan(bd_catalog *cat, int64_t *finished_ms, int64_t *files_read)
{
    if (finished_ms) *finished_ms = 0;
    if (files_read) *files_read = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT finished_ms, MAX(files_done-files_failed,0) FROM jobs WHERE kind='bit-rot scan'"
                           " AND finished_ms IS NOT NULL AND status IN ('done','partial') ORDER BY id DESC LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the last check for damage");
    if (sqlite3_step(q) == SQLITE_ROW) {
        if (finished_ms) *finished_ms = sqlite3_column_int64(q, 0);
        if (files_read) *files_read = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    return BD_OK;
}

bd_status bd_damaged_good_at(bd_catalog *cat, int64_t node_id, const char *path)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT v.hash FROM damaged_files d JOIN versions v ON v.id=d.version_id WHERE d.node_id=?", -1, &q,
                           NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read a damaged file's version");
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) != SQLITE_ROW) {
        sqlite3_finalize(q);
        return bd_fail(cat, BD_ERR_NOT_FOUND, "that file is not listed as damaged");
    }
    char want[BD_HASH_HEX_LEN + 1], have[BD_HASH_HEX_LEN + 1];
    snprintf(want, sizeof(want), "%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    if (bd_hash_file(path, NULL, have, NULL) != 0 || strcmp(have, want) != 0)
        return bd_fail(cat, BD_ERR_INVALID, "%s does not hold the good copy", path);
    return BD_OK;
}

bd_status bd_damaged_put_back(bd_catalog *cat, int64_t node_id, const char *path)
{
    bd_status s = bd_damaged_good_at(cat, node_id, path);
    if (s != BD_OK) return s;
    sqlite3_stmt *d;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM damaged_files WHERE node_id=?", -1, &d, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "stop listing a damaged file");
    sqlite3_bind_int64(d, 1, node_id);
    int ok = sqlite3_step(d) == SQLITE_DONE;
    sqlite3_finalize(d);
    if (!ok) return bd_fail_db(cat, "stop listing a damaged file");
    bd_catalog_mark_changed(cat);
    return BD_OK;
}

bd_status bd_damaged_accept(bd_catalog *cat, int64_t node_id)
{
    /* The user says the file as it is now is right: record it as a new
     * version, to be backed up like any change. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT d.found_hash, n.size, n.mtime_ns FROM damaged_files d"
                                    " JOIN nodes n ON n.id=d.node_id AND n.current_version_id=d.version_id AND n.deleted=0"
                                    " WHERE d.node_id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "accept a changed file");
    sqlite3_bind_int64(q, 1, node_id);
    if (sqlite3_step(q) != SQLITE_ROW) {
        sqlite3_finalize(q);
        return bd_fail(cat, BD_ERR_NOT_FOUND, "that file is not listed as damaged");
    }
    char hash[BD_HASH_HEX_LEN + 1];
    snprintf(hash, sizeof(hash), "%s", (const char *)sqlite3_column_text(q, 0));
    int64_t size = sqlite3_column_int64(q, 1), mtime = sqlite3_column_int64(q, 2);
    sqlite3_finalize(q);
    if (bd_exec(cat, "BEGIN") != 0) return bd_fail_db(cat, "accept a changed file");
    sqlite3_stmt *d = NULL;
    bd_edit_begin(cat);
    int ok = bd_record_version(cat, node_id, hash, size, mtime, BD_LOOKS_UNKNOWN, NULL, NULL) == 0 &&
             sqlite3_prepare_v2(cat->db, "DELETE FROM damaged_files WHERE node_id=?", -1, &d, NULL) == SQLITE_OK &&
             sqlite3_bind_int64(d, 1, node_id) == SQLITE_OK && sqlite3_step(d) == SQLITE_DONE;
    sqlite3_finalize(d);
    bd_status st = ok && bd_commit(cat) == 0 ? BD_OK : bd_fail_db(cat, "accept a changed file");
    if (st != BD_OK) bd_exec(cat, "ROLLBACK");
    bd_edit_end(cat);
    return st;
}
