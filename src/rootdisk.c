/* The disk a backup root is on, and whether the disk at its path is that one.
 *
 * A path is where a root was last. Windows gives a drive letter that got free
 * to the next disk plugged in, and that disk may hold a folder of the same
 * name: an older copy of the root, made by hand. Its files say little about
 * it, as most of them are the same. So what the root's disk said of itself is
 * kept with the root (sources.disk_ident), and a scan and a backup hold the
 * disk at its path against that first (bd_root_disk_at):
 *
 *   own      by the disk's numbers and the volume's: it is the root's;
 *   untold   one of the two says too little (a network share, some USB cases,
 *            containers): the files decide, as they do for a root whose disk
 *            was never read;
 *   other    another disk, or an unclear one: the numbers contradict each
 *            other. A volume copied whole to a new disk has the old volume's
 *            number on another disk; a disk formatted since has another
 *            volume on the same disk; an adapter that gives every disk in it
 *            one number looks like the last. Then the root goes on only where
 *            its files are as its last scan left them (as_left), the newest
 *            ones too, which an older copy never has. So it is for the disk
 *            Windows runs from, whose letter no other disk is given: a new PC
 *            with the files put back.
 *
 * A root that is not let go on is held: not scanned, not backed up, nothing
 * of it marked deleted, until its disk is back, at any letter
 * (bd_root_own_place), or the person says that it is there now
 * (bd_source_relocate, also to the path it has). Whatever took a root to
 * another disk or folder without the person's word is remembered
 * (moved_from): when the disk it was on turns up, they are asked which of the
 * two is the root (bd_source_old_place). */
#include "disks.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* ---- What a disk says, as kept ------------------------------------------- */

#define IDENT_MAX 640

static void ident_text(const bd_disk_ident *d, char *out, size_t cap)
{
    snprintf(out, cap, "%s\t%s\t%s\t%s\t%lld", d->model, d->serial, d->volume, d->table, (long long)d->bytes);
}

static void ident_read(const char *s, bd_disk_ident *d)
{
    memset(d, 0, sizeof(*d));
    char *to[4] = {d->model, d->serial, d->volume, d->table};
    size_t cap[4] = {sizeof(d->model), sizeof(d->serial), sizeof(d->volume), sizeof(d->table)};
    for (int i = 0; i < 4 && s; i++) {
        const char *tab = strchr(s, '\t');
        if (!tab) return;
        snprintf(to[i], cap[i], "%.*s", (int)(tab - s), s);
        s = tab + 1;
    }
    if (s) d->bytes = strtoll(s, NULL, 10);
}

static int ident_tells(const bd_disk_ident *d)
{
    return bd_serial_tells(d->serial) || d->table[0] || d->volume[0];
}

static int root_ident(bd_catalog *cat, int64_t source_id, bd_disk_ident *was)
{
    sqlite3_stmt *q;
    memset(was, 0, sizeof(*was));
    if (sqlite3_prepare_v2(cat->db, "SELECT disk_ident FROM sources WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0)) ident_read((const char *)sqlite3_column_text(q, 0), was);
    sqlite3_finalize(q);
    return ident_tells(was);
}

static void root_ident_set(bd_catalog *cat, int64_t source_id, const bd_disk_ident *is)
{
    char text[IDENT_MAX];
    sqlite3_stmt *q;
    if (is) ident_text(is, text, sizeof(text));
    if (sqlite3_prepare_v2(cat->db, "UPDATE sources SET disk_ident=?2 WHERE id=?1 AND disk_ident IS NOT ?2", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, source_id);
    if (is) sqlite3_bind_text(q, 2, text, -1, SQLITE_STATIC);
    else sqlite3_bind_null(q, 2);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

int (*bd_test_volume_key)(const char *root, char *out, size_t cap) = NULL;

/* What a disk said of itself, by the volume key. */
struct disk_seen {
    char *key;
    bd_drive_hw hw;
};

void bd_scan_forget_disks(bd_catalog *cat)
{
    for (size_t i = 0; i < cat->n_disks_seen; i++) free(cat->disks_seen[i].key);
    free(cat->disks_seen);
    cat->disks_seen = NULL;
    cat->n_disks_seen = 0;
}

/* What the disk holding path says of itself, no health. It is read once while
 * the catalog is open, for as long as the volume is as it was (another one at
 * the same drive letter is read again); with now, one that says no serial
 * number is read each time, as it goes by what is plugged in beside it. 0
 * when it told something. */
static int disk_of(bd_catalog *cat, const char *path, int now, bd_drive_hw *hw)
{
    char key[1024];
    /* Made-up disks (tests) are all on one real volume, whose key tells none
     * of them from another. */
    int keyed = bd_test_volume_key ? bd_test_volume_key(path, key, sizeof(key)) == 0
                                   : !bd_test_hw_read && bd_drive_volume_key(path, key, sizeof(key)) == 0;
    struct disk_seen *d = NULL;
    for (size_t k = 0; keyed && k < cat->n_disks_seen; k++)
        if (strcmp(cat->disks_seen[k].key, key) == 0) d = &cat->disks_seen[k];
    if (d && (!now || bd_serial_tells(d->hw.serial))) {
        *hw = d->hw;
        return 0;
    }
    memset(hw, 0, sizeof(*hw));
    int rc = bd_test_hw_read ? bd_test_hw_read(path, hw) : bd_drive_hw_identity(path, hw);
    if (rc != 0 || !keyed) return rc;
    if (!d) {
        struct disk_seen *more = realloc(cat->disks_seen, (cat->n_disks_seen + 1) * sizeof(*more));
        if (!more) return 0;
        cat->disks_seen = more;
        d = &more[cat->n_disks_seen];
        d->key = bd_strdup(key);
        if (!d->key) return 0;
        cat->n_disks_seen++;
    }
    d->hw = *hw;
    return 0;
}

/* ---- Is it the root's disk? ---------------------------------------------- */

typedef enum { AT_UNTOLD, AT_OWN, AT_OWN_DISK, AT_UNCLEAR, AT_OTHER } disk_at;

/* AT_OWN: the volume too, or it says nothing against it; AT_OWN_DISK: the
 * disk, and which volume of it is not told. */
static disk_at compare(bd_catalog *cat, const bd_disk_ident *was, const bd_disk_ident *is)
{
    if (!ident_tells(was) || !ident_tells(is)) return AT_UNTOLD;
    bd_disk_ident a = *was, b = *is;
    int volume = !a.volume[0] || !b.volume[0] ? 0 : bd_same_serial(a.volume, b.volume) ? 1 : -1;
    /* One number that several disks have tells none of them. */
    if (bd_serial_tells(a.serial) && bd_serial_tells(b.serial) && bd_same_serial(a.serial, b.serial) && bd_serial_shared(cat, &a))
        a.serial[0] = b.serial[0] = '\0';
    bd_disk_same c = bd_disk_compare(&a, &b, 0);
    if (c == BD_DISK_UNTOLD) return volume < 0 ? AT_UNCLEAR : AT_UNTOLD;
    if (c != BD_DISK_OTHER) return volume < 0 ? AT_UNCLEAR : volume > 0 ? AT_OWN : AT_OWN_DISK;
    if (volume <= 0) return AT_OTHER;
    /* The volume's number on a disk of another number: the same disk in
     * another USB case, when nothing else is said against that; else the
     * volume was copied to another disk. */
    bd_disk_ident x = a, y = b;
    x.serial[0] = y.serial[0] = '\0';
    return bd_serial_tells(a.serial) && bd_serial_tells(b.serial) && bd_disk_compare(&x, &y, 0) != BD_DISK_OTHER ? AT_OWN : AT_UNCLEAR;
}

static int on_share(const char *path)
{
#ifdef _WIN32
    char vol[3 * MAX_PATH + 1];
    return bd_volume_here(path, vol, sizeof(vol)) == 1;
#else
    (void)path;
    return 0;
#endif
}

/* path is on the disk the system runs from. */
static int on_system_disk(bd_catalog *cat, const char *path, const bd_drive_hw *hw)
{
    char sys[1024] = "/";
#ifdef _WIN32
    wchar_t win[MAX_PATH + 1];
    char here[3 * MAX_PATH + 1], a[3 * MAX_PATH + 1];
    UINT n = GetSystemWindowsDirectoryW(win, MAX_PATH);
    if (!n || n > MAX_PATH || !WideCharToMultiByte(CP_UTF8, 0, win, -1, sys, sizeof(sys), NULL, NULL)) return 0;
    /* (A test's made-up disks may all be folders of the real one.) */
    if (!bd_test_hw_read)
        return bd_volume_here(path, here, sizeof(here)) == 0 && bd_volume_here(sys, a, sizeof(a)) == 0 && strcmp(here, a) == 0;
#endif
    bd_drive_hw of;
    bd_disk_ident x, y;
    (void)path;
    if (disk_of(cat, sys, 0, &of) != 0) return 0;
    bd_disk_ident_of(&of, &x);
    bd_disk_ident_of(hw, &y);
    return compare(cat, &x, &y) == AT_OWN;
}

/* The root's files at path are as its last scan left them, or newer: of the
 * AS_LEFT files whose contents are the newest and as many others, 15 of 16
 * are there, none of them with an older time. */
#define AS_LEFT 48
static int as_left(bd_catalog *cat, int64_t source_id, const char *path)
{
    static const char *const sql[2] = {
        "SELECT n.rel_path, n.size, n.mtime_ns FROM nodes n JOIN versions v ON v.id=n.current_version_id"
        " WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0 ORDER BY v.first_job DESC, n.mtime_ns DESC, n.id DESC LIMIT ?2",
        "SELECT n.rel_path, n.size, n.mtime_ns FROM nodes n JOIN versions v ON v.id=n.current_version_id"
        " WHERE n.source_id=?1 AND n.is_dir=0 AND n.deleted=0 ORDER BY v.hash, n.id LIMIT ?2",
    };
    for (int k = 0; k < 2; k++) {
        sqlite3_stmt *q;
        int asked = 0, right = 0;
        if (sqlite3_prepare_v2(cat->db, sql[k], -1, &q, NULL) != SQLITE_OK) return 0;
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_int(q, 2, AS_LEFT);
        while (bd_row(cat, q)) {
            const char *rel = (const char *)sqlite3_column_text(q, 0);
            int64_t size = sqlite3_column_int64(q, 1), mtime = sqlite3_column_int64(q, 2);
            char *p = rel ? bd_path_join(path, rel) : NULL;
            bd_stat_t st;
            asked++;
            /* (FAT keeps times in steps of 2 seconds.) */
            if (p && bd_stat(p, &st) == 0 && st.is_file && !st.is_link) {
                int64_t later = st.mtime_ns - mtime;
                right += later > 2000000000 || (later >= -2000000000 && st.size == size);
            }
            free(p);
        }
        sqlite3_finalize(q);
        if (right * 16 < asked * 15) return 0;
    }
    return 1;
}

/* What is at path against the disk was. files: where the numbers do not
 * settle it, look at the files. */
static disk_at disk_is(bd_catalog *cat, int64_t source_id, const bd_disk_ident *was, const char *path, int files)
{
    bd_drive_hw hw;
    bd_disk_ident is;
    if (!ident_tells(was)) return AT_UNTOLD;
    if (disk_of(cat, path, bd_test_hw_read != NULL, &hw) != 0) memset(&hw, 0, sizeof(hw));
    bd_disk_ident_of(&hw, &is);
    disk_at at = compare(cat, was, &is);
    /* It was a disk of this PC, and a share has its letter now. */
    if (at != AT_OWN && at != AT_OTHER && on_share(path)) at = AT_UNCLEAR;
    if (!files || at < AT_UNCLEAR) return at;
    if (at == AT_OTHER && !on_system_disk(cat, path, &hw)) return at;
    return as_left(cat, source_id, path) ? AT_UNCLEAR : AT_OTHER;
}

bd_root_disk bd_root_disk_at(bd_catalog *cat, int64_t source_id, const char *path)
{
    bd_disk_ident was;
    if (!path || !root_ident(cat, source_id, &was)) return BD_ROOT_DISK_UNTOLD;
    disk_at at = disk_is(cat, source_id, &was, path, 1);
    return at == AT_UNTOLD ? BD_ROOT_DISK_UNTOLD : at == AT_OTHER ? BD_ROOT_DISK_OTHER : at == AT_UNCLEAR ? BD_ROOT_DISK_TAKEN : BD_ROOT_DISK_OWN;
}

int bd_root_disk_differs(bd_catalog *cat, int64_t source_id, const char *path)
{
    bd_disk_ident was;
    return path && root_ident(cat, source_id, &was) && disk_is(cat, source_id, &was, path, 0) >= AT_UNCLEAR;
}

int bd_source_other_disk(bd_catalog *cat, int64_t source_id)
{
    if (!cat) return 0;
    sqlite3_stmt *q;
    char *path = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=? AND disk_ident IS NOT NULL", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) path = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    bd_stat_t st;
    int other = path && bd_path_is_full(path) && bd_stat(path, &st) == 0 && st.is_dir && bd_root_disk_at(cat, source_id, path) == BD_ROOT_DISK_OTHER &&
                /* Recovered, or put somewhere else, and not scanned since: what is
                 * older or not there is not taken for changed or deleted then
                 * (behind.c), and a new PC has other disks. */
                !(bd_behind_unknown(cat, source_id) & BD_UNKNOWN_SCAN);
    free(path);
    return other;
}

/* ---- Where its disk is now ------------------------------------------------ */

static int is_sep(char c) { return c == '/' || c == '\\'; }

/* The root's folder on its volume ("" the top of it), as the last scan that
 * found it there noted it: malloc'd, or NULL. path tells it too where it
 * begins with a drive letter. */
static char *folder_on_volume(bd_catalog *cat, int64_t source_id, const char *path)
{
    char key[48], *v = malloc(8192);
    snprintf(key, sizeof(key), "root_on_volume.%lld", (long long)source_id);
    if (v && bd_setting_get(cat, key, v, 8192)) return v[0] == '.' && !v[1] ? (v[0] = '\0', v) : v;
    free(v);
    return path && isalpha((unsigned char)path[0]) && path[1] == ':' && is_sep(path[2]) ? bd_strdup(path + 3) : NULL;
}

void bd_root_note_place(bd_catalog *cat, int64_t source_id, const char *root, const char *top)
{
#ifdef _WIN32
    char *real = NULL; /* top is as path has it */
#else
    char *real = bd_real_path(root);
#endif
    char key[48], *had = malloc(8192);
    const char *p = real ? real : root;
    size_t n = strlen(top), k = 0;
    while (n && is_sep(top[n - 1])) n--;
    while (k < n && (is_sep(p[k]) ? is_sep(top[k]) : tolower((unsigned char)p[k]) == tolower((unsigned char)top[k]))) k++;
    snprintf(key, sizeof(key), "root_on_volume.%lld", (long long)source_id);
    if (had && k == n && (!p[n] || is_sep(p[n]))) {
        p += n;
        while (is_sep(*p)) p++;
        if (!*p) p = "."; /* the top of it */
        if (!bd_setting_get(cat, key, had, 8192) || strcmp(had, p) != 0) bd_setting_set(cat, key, p);
    }
    free(real);
    free(had);
}

/* The folder rel on each volume plugged in, but for path itself: a NULL-ended
 * list, each malloc'd; NULL when there is none. */
static char **on_each_volume(const char *rel, const char *path)
{
    char **tops = bd_volume_tops(), **out = NULL;
    size_t n = 0;
    for (size_t i = 0; tops && tops[i]; i++) {
        char *p = *rel ? bd_path_join(tops[i], rel) : bd_strdup(tops[i]);
#ifdef _WIN32
        for (char *c = p; c && *c; c++) if (*c == '/') *c = '\\'; /* as paths of the PC are kept and shown */
#endif
        char **more = p && !(path && bd_same_root(p, path)) ? realloc(out, (n + 2) * sizeof(*out)) : NULL;
        if (more) {
            out = more;
            out[n++] = p;
            out[n] = NULL;
        } else
            free(p);
        free(tops[i]);
    }
    free(tops);
    return out;
}

static void list_free(char **l)
{
    for (size_t i = 0; l && l[i]; i++) free(l[i]);
    free(l);
}

static int folder_free_for(bd_catalog *cat, int64_t source_id, const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0 && st.is_dir && !st.is_link && !bd_root_overlaps(cat, path, source_id);
}

/* Half of the files looked at are in folder, at their paths there. */
static int holds_half(bd_catalog *cat, int64_t source_id, const char *folder)
{
    int64_t checked = 0, there = bd_root_files_there(cat, source_id, folder, &checked);
    return there > 0 && there * 2 >= checked;
}

char *bd_root_own_place(bd_catalog *cat, int64_t source_id, const char *path)
{
    bd_disk_ident was;
    if (!root_ident(cat, source_id, &was)) return NULL;
    char *rel = folder_on_volume(cat, source_id, path), **l = rel ? on_each_volume(rel, path) : NULL, *found = NULL;
    for (size_t i = 0; l && l[i] && !found; i++) {
        if (!folder_free_for(cat, source_id, l[i])) continue;
        disk_at at = disk_is(cat, source_id, &was, l[i], 0);
        if (at == AT_OWN || (at == AT_OWN_DISK && holds_half(cat, source_id, l[i]))) found = bd_strdup(l[i]);
    }
    list_free(l);
    free(rel);
    return found;
}

/* ---- Where it was before -------------------------------------------------- */

/* moved_from.<root>: the path, what its disk said, and the folder's place on
 * its volume ("." the top of it), a line each. */
char *bd_root_moved_text(bd_catalog *cat, int64_t source_id, const char *from)
{
    char text[IDENT_MAX] = "";
    bd_disk_ident was;
    if (root_ident(cat, source_id, &was)) ident_text(&was, text, sizeof(text));
    char *rel = folder_on_volume(cat, source_id, from);
    char *out = bd_sprintf("%s\n%s\n%s", from, text, !rel ? "" : *rel ? rel : ".");
    free(rel);
    return out;
}

void bd_root_note_moved(bd_catalog *cat, int64_t source_id, const char *text)
{
    char key[48];
    snprintf(key, sizeof(key), "moved_from.%lld", (long long)source_id);
    if (text) bd_setting_set(cat, key, text);
}

int bd_root_moved_forget(bd_catalog *cat, int64_t source_id)
{
    char key[48], v[8];
    snprintf(key, sizeof(key), "moved_from.%lld", (long long)source_id);
    return bd_setting_get(cat, key, v, sizeof(v)) ? bd_setting_del(cat, key) : 0;
}

/* How many of up to 64 of the root's files with contents are anywhere in
 * folder, by name and size: its folders may have been renamed or sorted
 * another way since. */
typedef struct { struct { char *name; int64_t size; int found; } v[64]; int n, found; int64_t left; } by_name;

static int by_name_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    by_name *b = ctx;
    if (b->left-- <= 0 || b->found * 2 >= b->n) return 1;
    if (st->is_link) return BD_WALK_SKIP;
    if (!st->is_file) return 0;
    const char *name = bd_rel_basename(rel);
    for (int i = 0; i < b->n; i++)
        if (!b->v[i].found && b->v[i].size == st->size && strcmp(b->v[i].name, name) == 0) {
            b->v[i].found = 1;
            b->found++;
            break;
        }
    return 0;
}

static void no_words(void *ctx, const char *path, const char *message)
{
    (void)ctx;
    (void)path;
    (void)message;
}

static int holds_half_by_name(bd_catalog *cat, int64_t source_id, const char *folder)
{
    sqlite3_stmt *q;
    by_name *b = calloc(1, sizeof(*b));
    if (!b) return 0;
    b->left = 50000; /* entries looked at, at most */
    if (sqlite3_prepare_v2(cat->db, "SELECT n.name, n.size FROM nodes n JOIN versions v ON v.id=n.current_version_id"
                                    " WHERE n.source_id=? AND n.is_dir=0 AND n.deleted=0 AND n.size>0 ORDER BY v.hash, n.id LIMIT 64",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        while (bd_row(cat, q)) {
            if (!(b->v[b->n].name = bd_strdup((const char *)sqlite3_column_text(q, 0)))) break;
            b->v[b->n++].size = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    if (b->n) bd_walk(folder, by_name_cb, no_words, b);
    int half = b->found > 0 && b->found * 2 >= b->n;
    for (int i = 0; i < b->n; i++) free(b->v[i].name);
    free(b);
    return half;
}

static int first_entry(void *ctx, const char *rel, const bd_stat_t *st)
{
    (void)rel;
    (void)st;
    *(int *)ctx = 1;
    return 1;
}

char *bd_source_old_place(bd_catalog *cat, int64_t source_id, int *back)
{
    char key[48], *from = malloc(8192), *path = NULL;
    if (back) *back = 0;
    snprintf(key, sizeof(key), "moved_from.%lld", (long long)source_id);
    if (!from || !bd_setting_get(cat, key, from, 8192) || !*from) {
        free(from);
        return NULL;
    }
    char *text = strchr(from, '\n'), *rel = text ? strchr(text + 1, '\n') : NULL;
    if (text) *text++ = '\0';
    if (rel) *rel++ = '\0';
    if (!back) return from;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) path = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    bd_disk_ident was;
    ident_read(text, &was);
    int told = ident_tells(&was);
    /* On the disk the root is on now, that disk says nothing about it. */
    int beside = !told || (path && disk_is(cat, source_id, &was, path, 0) < AT_UNCLEAR);
    char **l = rel && *rel ? on_each_volume(strcmp(rel, ".") == 0 ? "" : rel, path) : NULL, *found = NULL;
    for (size_t i = 0; !found && (i == 0 || l); i++) {
        const char *at = i == 0 ? from : l[i - 1];
        if (!at) break;
        if ((path && bd_same_root(at, path)) || !folder_free_for(cat, source_id, at)) continue;
        disk_at is = told ? disk_is(cat, source_id, &was, at, 0) : AT_UNTOLD;
        if (is >= AT_UNCLEAR) continue; /* not where it was */
        if (is != AT_UNTOLD && !beside) {
            int any = 0;
            bd_walk(at, first_entry, no_words, &any);
            if (any) found = bd_strdup(at);
        } else if (holds_half(cat, source_id, at) || holds_half_by_name(cat, source_id, at))
            found = bd_strdup(at);
    }
    list_free(l);
    free(path);
    *back = found != NULL;
    if (!found) return from;
    free(from);
    return found;
}

/* ---- Kept after a scan ----------------------------------------------------- */

/* What is said now, over what was: a case may keep to itself what another
 * told. */
static void merge_ident(bd_disk_ident *was, const bd_disk_ident *is)
{
    if (bd_serial_tells(is->serial) || (!bd_serial_tells(was->serial) && is->model[0])) {
        memcpy(was->serial, is->serial, sizeof(was->serial));
        memcpy(was->model, is->model, sizeof(was->model));
    }
    if (is->table[0]) memcpy(was->table, is->table, sizeof(was->table));
    if (is->volume[0]) memcpy(was->volume, is->volume, sizeof(was->volume));
    if (is->bytes > 0) was->bytes = is->bytes;
}

void bd_root_note_disk(bd_catalog *cat, int64_t source_id, const char *path)
{
    bd_drive_hw hw;
    bd_stat_t st;
    if (!path || bd_stat(path, &st) != 0 || !st.is_dir) return;
    /* A root held back, because its folder lacks its files (emptied, or a
     * disk not mounted there) or another disk is there: the disk read there
     * now is not the root's, so the one it was on is kept (critique 0.25.0, 61). */
    sqlite3_stmt *q;
    int held = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM temp.missing_sources WHERE source_id=? AND (files_gone>0 OR other_disk)", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        held = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    if (held) return;
    int rc = disk_of(cat, path, 1, &hw);
    if (rc != 0 && !hw.disk_now[0]) return;
    bd_disk_ident was, is;
    bd_disk_ident_of(&hw, &is);
    disk_at at = root_ident(cat, source_id, &was) ? compare(cat, &was, &is) : AT_UNTOLD;
    /* It went on on another disk by its files alone (not on the disk the
     * system runs from, whose letter none is given by chance). */
    if (at >= AT_UNCLEAR && !on_system_disk(cat, path, &hw)) {
        char *text = bd_root_moved_text(cat, source_id, path);
        bd_root_note_moved(cat, source_id, text);
        free(text);
    }
    if (ident_tells(&is)) {
        if (at == AT_OWN || at == AT_OWN_DISK || (at == AT_UNTOLD && ident_tells(&was))) merge_ident(&was, &is);
        else was = is;
        root_ident_set(cat, source_id, &was);
    }
    bd_disk_resolve(cat, 0, source_id, path, &hw, 1, NULL);
}

void bd_root_disk_accept(bd_catalog *cat, int64_t source_id)
{
    root_ident_set(cat, source_id, NULL);
}

int bd_source_come_back(bd_catalog *cat, int64_t source_id, char **where)
{
    sqlite3_stmt *q;
    char *path = NULL;
    if (where) *where = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT path FROM sources WHERE id=? AND active<>0", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) path = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    if (!path) return 0;
    bd_stat_t st;
    int back = 0;
    int there = bd_stat(path, &st) == 0 && st.is_dir && bd_root_disk_at(cat, source_id, path) != BD_ROOT_DISK_OTHER;
    char *p = there ? bd_source_old_place(cat, source_id, &back) : bd_root_own_place(cat, source_id, path);
    int found = !p || (there && !back) ? 0 : there ? 2 : 1;
    if (found && where) *where = p;
    else free(p);
    free(path);
    return found;
}
