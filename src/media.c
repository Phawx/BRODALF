/* Storage targets. Each drive (or folder) used by a catalog holds
 * <root>/BRODALF/<catalog uuid>/BRODALF.media, a small text file naming the
 * media ID. BRODALF recognises drives by that ID, never by drive letter. */
#include "crew.h"
#include "hashfast.h"
#include "store.h"
#include "walk.h"

#include <ctype.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

int bd_media_file_read(const char *path, bd_media_file *mf)
{
    memset(mf, 0, sizeof(*mf));
    FILE *f = bd_fopen_own(path);
    if (!f) return -1;
    char line[512];
    int magic = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *v = eq + 1;
        if (strcmp(line, "brodalf_media") == 0) magic = 1;
        else if (strcmp(line, "media_uuid") == 0) snprintf(mf->media_uuid, sizeof(mf->media_uuid), "%s", v);
        else if (strcmp(line, "catalog_uuid") == 0) snprintf(mf->catalog_uuid, sizeof(mf->catalog_uuid), "%s", v);
        else if (strcmp(line, "label") == 0) snprintf(mf->label, sizeof(mf->label), "%s", v);
        else if (strcmp(line, "encrypted") == 0) mf->encrypted = strcmp(v, "1") == 0;
        else if (strcmp(line, "secondary") == 0) mf->secondary = strcmp(v, "1") == 0;
        else if (strcmp(line, "hide_names") == 0) mf->hide_names = strcmp(v, "1") == 0;
        else if (strcmp(line, "created_ms") == 0) mf->created_ms = strtoll(v, NULL, 10);
    }
    fclose(f);
    /* The catalog's ID is written in every one, right after the drive's:
     * without it the file was cut short (a drive that said a flush was
     * done before it was leaves the rest zeros), not another catalog's. */
    return (magic && strlen(mf->media_uuid) == 36 && strlen(mf->catalog_uuid) == 36) ? 0 : -1;
}

int bd_media_file_state(const char *path, bd_media_file *mf)
{
    memset(mf, 0, sizeof(*mf));
    bd_stat_t st;
    int r = bd_stat_ex(path, &st);
    if (r == 1) return 1;
    if (r == 0 && (st.is_dir || st.is_link)) return -3;
    if (r != 0 || !st.is_file) return -2;
    if (bd_media_file_read(path, mf) == 0) {
        /* In BRODALF/<catalog id>/: a file that names another catalog had
         * that field spoiled; it is not another catalog's drive. */
        const char *end = strrchr(path, '/'), *b = strrchr(path, '\\');
        if (b && (!end || b > end)) end = b;
        const char *start = end;
        while (start && start > path && start[-1] != '/' && start[-1] != '\\') start--;
        int differs = 0;
        for (int i = 0; start && end - start == 36 && i < 36; i++)
            if (tolower((unsigned char)start[i]) != tolower((unsigned char)mf->catalog_uuid[i])) differs = 1;
        if (differs) {
            memset(mf, 0, sizeof(*mf));
            return -1;
        }
        return 0;
    }
    /* There, but it did not read as one: torn, or it could not be read. */
    FILE *f = bd_fopen_own(path);
    if (!f) return -2;
    char buf[512];
    while (fread(buf, 1, sizeof(buf), f) == sizeof(buf)) {
    }
    int bad = ferror(f);
    fclose(f);
    memset(mf, 0, sizeof(*mf));
    return bad ? -2 : -1;
}

/* Write the ID file at path, as a new file: never over one there. It is
 * written and flushed under a temp name first, then takes its name. */
static int media_file_put(const char *path, const bd_media_file *mf)
{
    char *tmp = NULL;
    FILE *f;
    /* A temp file there is left by a write cut short: BRODALF's own. Its
     * name is removed and the file made new, never written through: cut
     * between the ID file taking its name (a link on most systems) and the
     * temp name going, it is a second name of the ID file itself, which
     * may since have been set aside as damaged and must stay as it is. On
     * a drive that needs a check even its name stays (on FAT and exFAT
     * removing it would free the ID file's own space): the next temp name
     * is taken. */
    if (bd_needs_check(path) == 1) {
        f = bd_fopen_temp(path, &tmp);
    } else {
        tmp = bd_sprintf("%s" BD_TMP_MARKER, path);
        if (!tmp) return -1;
        bd_remove(tmp);
        f = bd_fopen_new(tmp);
    }
    if (!f) { free(tmp); return -1; }
    fprintf(f,
            "brodalf_media=1\n"
            "media_uuid=%s\n"
            "catalog_uuid=%s\n"
            "label=%s\n"
            "encrypted=%d\n"
            "%s%s"
            "created_ms=%lld\n"
            "# This drive holds BRODALF backups. Do not delete this file.\n",
            mf->media_uuid, mf->catalog_uuid, mf->label, mf->encrypted, mf->secondary ? "secondary=1\n" : "",
            mf->hide_names ? "hide_names=1\n" : "", (long long)(mf->created_ms > 0 ? mf->created_ms : bd_now_ms()));
    int rc = ferror(f) ? -1 : bd_fsync(f);
    if (fclose(f) != 0) rc = -1;
    if (rc == 0) rc = bd_rename_noreplace(tmp, path);
    if (rc == -1) bd_remove(tmp);
    free(tmp);
    return rc;
}

/* Never replaces an existing ID file. 0; -1 not written; -2 it has its
 * name, but the disk did not confirm that lasts. */
int bd_media_file_write(const char *path, const bd_media_file *mf)
{
    return media_file_put(path, mf);
}

static bd_status bd_media_file_path(bd_catalog *cat, const char *root, char **out)
{
    char *dir = bd_media_catalog_dir(cat, root);
    *out = dir ? bd_path_join(dir, BD_MEDIA_FILE) : NULL;
    free(dir);
    return *out ? BD_OK : BD_ERR_NOMEM;
}

bd_status bd_media_record_connected(bd_catalog *cat, int64_t media_id, const char *root)
{
    int64_t total = 0, freeb = 0;
    int have_space = bd_disk_space(root, &total, &freeb) == 0;
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db,
                           "UPDATE media SET last_root=?, last_seen_ms=?, total_bytes=COALESCE(?,total_bytes),"
                           " free_bytes=COALESCE(?,free_bytes) WHERE id=?",
                           -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "update drive");
    /* Where it was last, as a full path: found again from any folder. */
    char *full = bd_full_path(root);
    sqlite3_bind_text(u, 1, full ? full : root, -1, SQLITE_TRANSIENT);
    free(full);
    sqlite3_bind_int64(u, 2, bd_now_ms());
    if (have_space) { sqlite3_bind_int64(u, 3, total); sqlite3_bind_int64(u, 4, freeb); }
    else { sqlite3_bind_null(u, 3); sqlite3_bind_null(u, 4); }
    sqlite3_bind_int64(u, 5, media_id);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "update drive");
    if (have_space) bd_media_note_space(cat, media_id, total, freeb, "plugged in");

    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.connected(media_id, root) VALUES(?,?)", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "record connected drive");
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_text(u, 2, root, -1, SQLITE_STATIC);
    rc = sqlite3_step(u);
    sqlite3_finalize(u);
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "record connected drive");
}

void bd_media_note_space(bd_catalog *cat, int64_t media_id, int64_t total, int64_t free_bytes, const char *event)
{
    sqlite3_stmt *u;
    int64_t now = bd_now_ms();
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET total_bytes=?, free_bytes=? WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, total);
        sqlite3_bind_int64(u, 2, free_bytes);
        sqlite3_bind_int64(u, 3, media_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO space_log(media_id, at_ms, total_bytes, free_bytes, event) VALUES(?,?,?,?,?)",
                           -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_bind_int64(u, 2, now);
        sqlite3_bind_int64(u, 3, total);
        sqlite3_bind_int64(u, 4, free_bytes);
        sqlite3_bind_text(u, 5, event, -1, SQLITE_STATIC);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
}

void bd_media_space_again(bd_catalog *cat, int64_t media_id, int64_t less)
{
    int64_t total = 0, free_bytes = 0;
    char *root = bd_connected_root(cat, media_id);
    int read = root && bd_media_present(cat, media_id) && bd_disk_space(root, &total, &free_bytes) == 0;
    free(root);
    static const char *const sql[] = {
        "UPDATE media SET total_bytes=?2, free_bytes=?3 WHERE id=?1",
        "UPDATE space_log SET total_bytes=?2, free_bytes=?3 WHERE rowid=(SELECT rowid FROM space_log WHERE media_id=?1"
        " ORDER BY at_ms DESC, rowid DESC LIMIT 1)",
    };
    for (int i = 0; read && i < 2; i++) {
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, sql[i], -1, &u, NULL) != SQLITE_OK) return;
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_bind_int64(u, 2, total);
        sqlite3_bind_int64(u, 3, free_bytes > less ? free_bytes - less : 0);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
}

/* Before the save a copy of the database is made of: the drive's free
 * space as it is once that copy and BRODALF's program are there, so the
 * saved figure is not too high by them (critique 0.26.0, 79). Only with a
 * save to come anyway. */
static void space_ahead(bd_catalog *cat, int64_t media_id)
{
    if (!bd_catalog_unsaved(cat)) return;
    char *root = bd_connected_root(cat, media_id);
    char *top = root ? bd_path_join(root, BD_MEDIA_DIR) : NULL;
    bd_stat_t st;
    int64_t own = cat->app_no_room ? 0 : bd_app_bytes_to_come(top);
    if (cat->path && bd_stat(cat->path, &st) == 0) own += st.size;
    free(top);
    free(root);
    bd_media_space_again(cat, media_id, own);
}

int64_t bd_media_id_for_uuid(bd_catalog *cat, const char *uuid)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    /* A UUID is one whatever the letter case it is written in (critique
     * 0.23.0, U157). */
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM media WHERE uuid=? COLLATE NOCASE ORDER BY uuid=? DESC", -1, &q, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_text(q, 1, uuid, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, uuid, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

int64_t bd_media_insert(bd_catalog *cat, const char *uuid, const char *kind, const char *label, int encrypted)
{
    sqlite3_stmt *ins;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO media(uuid, kind, label, added_ms, encrypted) VALUES(?, ?, ?, ?, ?)", -1, &ins, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(ins, 1, uuid, -1, SQLITE_STATIC);
    sqlite3_bind_text(ins, 2, kind, -1, SQLITE_STATIC);
    sqlite3_bind_text(ins, 3, label, -1, SQLITE_STATIC);
    sqlite3_bind_int64(ins, 4, bd_now_ms());
    sqlite3_bind_int(ins, 5, encrypted);
    int64_t id = sqlite3_step(ins) == SQLITE_DONE ? sqlite3_last_insert_rowid(cat->db) : 0;
    sqlite3_finalize(ins);
    return id;
}

static void media_set_hide_names(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET hide_names=1 WHERE id=?", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
    bd_catalog_note_schema(cat);
}

int bd_media_hides_names(bd_catalog *cat, int64_t media_id, uint8_t out[32])
{
    sqlite3_stmt *q;
    int hide = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, hide_names FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 1)) {
        hide = 1;
        if (out && cat->have_key) bd_names_key(cat->key, (const char *)sqlite3_column_text(q, 0), out);
        else if (out) memset(out, 0, 32);
    }
    sqlite3_finalize(q);
    return hide;
}

static void media_set_secondary(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET secondary=1 WHERE id=?", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

static void text_or_null(sqlite3_stmt *st, int col, const char *s)
{
    if (s && *s) sqlite3_bind_text(st, col, s, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(st, col);
}

static void num_or_null(sqlite3_stmt *st, int col, int64_t v)
{
    if (v >= 0) sqlite3_bind_int64(st, col, v);
    else sqlite3_bind_null(st, col);
}

/* A serial number that tells one disk from another (as BD_SQL_HW_KEY). */
static int serial_tells(const char *s)
{
    if (!s) return 0;
    while (*s == ' ') s++;
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') n--;
    if (n < 4) return 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] != '0' && s[i] != ' ') return 1;
    return 0;
}

static int same_serial(const char *a, const char *b)
{
    while (*a == ' ') a++;
    while (*b == ' ') b++;
    size_t na = strlen(a), nb = strlen(b);
    while (na && a[na - 1] == ' ') na--;
    while (nb && b[nb - 1] == ' ') nb--;
    if (na != nb) return 0;
    for (size_t i = 0; i < na; i++) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
    }
    return 1;
}

/* The drive's ID turned up where it should not (media_suspect): why 1 on
 * two disks at once, 2 on a disk with another serial number than last
 * time, as when it is cloned, 3 on one that lacks the files copied to
 * the drive last (note_older_disk). Its copies stop counting until a check of
 * every copy on it (bd_media_check). Why 4: its disk was found without its
 * BRODALF folder (bd_media_note_wiped); they stop counting until it is set
 * up again, or turns up with its ID file. 4 takes the place of the others,
 * which is kept (was_why) for when it turns up. 1 when anything changed. */
static int note_suspect(bd_catalog *cat, int64_t media_id, int why, const char *root, const char *other_root)
{
    sqlite3_stmt *q;
    int changed = 0;
    if (why == 4 && sqlite3_prepare_v2(cat->db,
                                       "UPDATE media_suspect SET was_why=why, was_found_ms=found_ms, was_root=root,"
                                       " was_other_root=other_root, why=4, found_ms=?2, root=?3, other_root=NULL"
                                       " WHERE media_id=?1 AND why<>4",
                                       -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int64(q, 2, bd_now_ms());
        text_or_null(q, 3, root);
        changed = sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(cat->db) > 0;
        sqlite3_finalize(q);
    }
    /* Two disks at once says more than a new serial number: it is kept. */
    if (!changed) {
        if (sqlite3_prepare_v2(cat->db,
                               /* was_why: it was on another disk before that, so which of
                                * the two it was on for long is not told by its disk. */
                               why == 1 ? "INSERT OR REPLACE INTO media_suspect(media_id, why, found_ms, root, other_root, was_why)"
                                          " VALUES(?1,?2,?3,?4,?5,(SELECT COALESCE(was_why, CASE WHEN why IN (2,3) THEN why END)"
                                          " FROM media_suspect WHERE media_id=?1))"
                                        : "INSERT OR IGNORE INTO media_suspect(media_id, why, found_ms, root, other_root) VALUES(?,?,?,?,?)",
                               -1, &q, NULL) != SQLITE_OK)
            return 0;
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int(q, 2, why);
        sqlite3_bind_int64(q, 3, bd_now_ms());
        text_or_null(q, 4, root);
        text_or_null(q, 5, other_root);
        changed = sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(cat->db) > 0;
        sqlite3_finalize(q);
    }
    if (changed) bd_refresh_uncounted(cat);
    return changed;
}

/* The drive is here with its ID file: not wiped after all. What it was
 * suspect for before that holds again. */
static void not_wiped(bd_catalog *cat, int64_t media_id)
{
    static const char *const sql[] = {
        "UPDATE media_suspect SET why=was_why, found_ms=COALESCE(was_found_ms, found_ms), root=was_root, other_root=was_other_root,"
        " was_why=NULL, was_found_ms=NULL, was_root=NULL, was_other_root=NULL WHERE media_id=?1 AND why=4 AND was_why IS NOT NULL",
        "DELETE FROM media_suspect WHERE media_id=?1 AND why=4",
    };
    int gone = 0;
    for (int i = 0; i < 2; i++) {
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, sql[i], -1, &u, NULL) != SQLITE_OK) continue;
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_step(u);
        gone |= sqlite3_changes(cat->db) > 0;
        sqlite3_finalize(u);
    }
    if (gone) bd_refresh_uncounted(cat);
}

typedef struct { int64_t revision, saved_ms; } newest_seen;

static int newest_seen_cb(void *ctx, const bd_catalog_copy_info *info)
{
    newest_seen *n = ctx;
    n->revision = info->revision; /* newest first */
    n->saved_ms = info->saved_ms;
    return 1;
}

/* The disk at root is an older copy of the drive (its disk cloned, or an
 * older image of it put back), or it lost what was written last: its newest
 * copy of the database is from before the drive's last backup, and files
 * copied to the drive since then are not on it. Its copies do not count
 * until a check (critique 0.26.0, 36). A drive with nothing amiss got its
 * copy of the database after its last files, so nothing more is looked at. */
static void note_older_disk(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    int64_t put = 0, last = 0;
    char label[256] = "";
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.label, COALESCE((SELECT mc.revision FROM media_catalog mc WHERE mc.media_id=m.id),0),"
                           " COALESCE((SELECT MAX(j.started_ms) FROM jobs j WHERE j.media_id=m.id AND j.kind='backup'),0) FROM media m"
                           " WHERE m.id=?1 AND m.secondary=0 AND NOT EXISTS(SELECT 1 FROM media_suspect s WHERE s.media_id=m.id)",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        snprintf(label, sizeof(label), "%s", (const char *)sqlite3_column_text(q, 0));
        put = sqlite3_column_int64(q, 1);
        last = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    if (!last) return;
    char *dir = bd_media_catalog_dir(cat, root);
    newest_seen there = {0, 0};
    if (dir) bd_find_catalog_revisions(dir, newest_seen_cb, &there);
    int missing = 0;
    if (dir && (there.saved_ms < last || there.revision < put) &&
        sqlite3_prepare_v2(cat->db,
                           "SELECT path_on_media, stored_size FROM (SELECT path_on_media, stored_size, written_ms, state FROM copies"
                           " WHERE media_id=?1 ORDER BY id DESC LIMIT 40) WHERE state='ok' AND written_ms>=?2",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int64(q, 2, there.saved_ms);
        while (!missing && bd_row(cat, q)) {
            char *p = bd_path_join(dir, (const char *)sqlite3_column_text(q, 0));
            bd_stat_t st;
            int rc = p ? bd_stat_ex(p, &st) : -1;
            missing = rc == 1 || (rc == 0 && (!st.is_file || st.size != sqlite3_column_int64(q, 1)));
            free(p);
        }
        sqlite3_finalize(q);
    }
    free(dir);
    if (!missing) return;
    bd_logf(log, log_ctx, "files copied to \"%s\" last are not on it, and its newest copy of the database is from before them: this is "
                          "an older copy of the drive (cloned, or put back from an image), or it lost what was written last. Its "
                          "copies do not count until a check of every copy on it", label);
    note_suspect(cat, media_id, 3, root, NULL);
}

static int copy_there(const char *dir, const char *rel, int64_t stored_size);
static int same_root(const char *a, const char *b);
static int holds_media_id(bd_catalog *cat, const char *root, const char *uuid);

/* 1 if the ID file mf was written before its drive was last set up again
 * (--wiped, --same: media.setup_ms): an old one, left on the disk the
 * drive was before, or on a copy of it. It is never taken for the drive,
 * so that disk's copies are not counted for it (critique 0.25.0, 3).
 * *setup_ms: when it was set up again. */
static int id_file_stale(bd_catalog *cat, const bd_media_file *mf, int64_t *setup_ms)
{
    sqlite3_stmt *q;
    int stale = 0;
    if (setup_ms) *setup_ms = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT setup_ms FROM media WHERE uuid=?1 COLLATE NOCASE AND setup_ms IS NOT NULL", -1, &q, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_text(q, 1, mf->media_uuid, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(q) == SQLITE_ROW) {
        int64_t at = sqlite3_column_int64(q, 0);
        stale = mf->created_ms < at;
        if (setup_ms) *setup_ms = at;
    }
    sqlite3_finalize(q);
    return stale;
}

/* The drive's ID file is written by setting it up again now: from now on
 * an ID file written before is an old one (id_file_stale). */
static void note_setup_again(bd_catalog *cat, int64_t media_id, bd_media_file *mf)
{
    mf->created_ms = bd_now_ms();
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET setup_ms=?2 WHERE id=?1", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_int64(u, 2, mf->created_ms);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

static void clear_suspect(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM media_suspect WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_step(q);
    int gone = sqlite3_changes(cat->db) > 0;
    sqlite3_finalize(q);
    if (gone) bd_refresh_uncounted(cat);
}

int bd_media_suspect(bd_catalog *cat, int64_t media_id, char **root, char **other_root)
{
    sqlite3_stmt *q;
    int why = 0;
    if (root) *root = NULL;
    if (other_root) *other_root = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT why, root, other_root FROM media_suspect WHERE media_id=? AND why<>4", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        why = sqlite3_column_int(q, 0);
        if (root && sqlite3_column_text(q, 1)) *root = bd_strdup((const char *)sqlite3_column_text(q, 1));
        if (other_root && sqlite3_column_text(q, 2)) *other_root = bd_strdup((const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    return why;
}

static int hw_reader(const char *root, bd_drive_hw *hw)
{
    return bd_test_hw_read ? bd_test_hw_read(root, hw) : bd_drive_hw_identity(root, hw);
}

static int same_text_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
    }
    return *a == *b;
}

/* hw->disk_now names the physical disk, then, after an '@', the volume on
 * it (Linux: "blk:<disk>@<volume>", both as major:minor); no '@' when the
 * volume is not told. Two readings on one disk (one volume is one disk
 * too: critique 0.25.0, 28). */
static int same_disk_now(const char *a, const char *b)
{
    size_t na = strcspn(a, "@"), nb = strcspn(b, "@");
    return na && na == nb && strncmp(a, b, na) == 0;
}

/* Every drive and backup root tagged old_tag is tagged tag from now on:
 * what was learnt of one disk while plugged in together, kept when its
 * lasting ID is read (critique 0.25.0, 4). */
static void retag(bd_catalog *cat, const char *old_tag, const char *tag)
{
    if (!old_tag || !old_tag[0] || strcmp(old_tag, tag) == 0) return;
    static const char *const sql[] = {"UPDATE media_hardware SET disk_tag=?2 WHERE disk_tag=?1",
                                       "UPDATE root_disks SET disk_tag=?2 WHERE disk_tag=?1"};
    for (int i = 0; i < 2; i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql[i], -1, &q, NULL) != SQLITE_OK) continue;
        sqlite3_bind_text(q, 1, old_tag, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 2, tag, -1, SQLITE_TRANSIENT);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
}

/* The disk tag (media_hardware.disk_tag) for a disk that says no serial
 * number. A disk with a partition table's own ID is tagged by it ("g:"),
 * so its partitions are one place also when never plugged in together
 * (critique 0.25.0, 4). Else from the drives plugged in now: the tag of a
 * drive found on the same physical disk (hw->disk_now), so two partitions
 * count as one place (critique 0.23.0, U104); or a tag of its own when a
 * drive plugged in now shares its volume serial (or disk ID) but is on
 * another disk, as a sector clone is (U223). And from the backup roots: a
 * root on the same physical disk gets the drive's tag, so the drive's
 * copies of its files do not count (critique 0.25.0, W1). The disk is read
 * also when it says nothing else about itself: no model, no serial and no
 * volume serial, as a loop or card-reader disk with no udev (fix check
 * 0.24.0, U104, U223); a volume serial that cannot be read now is taken as
 * last read. Two folders on one volume are on one disk, also when the
 * volume tells no serial (critique 0.25.0, 28). A drive counts as plugged in when its ID file reads at its
 * last place. media_id 0: a disk not set up yet (bd_media_same_disk), and
 * nothing is written. *same_id: the drive found on the same disk, else 0.
 * "" when nothing is learnt. */
static void disk_tag_now(bd_catalog *cat, int64_t media_id, const char *root, const bd_drive_hw *hw, char *tag, size_t cap,
                         int64_t *same_id)
{
    tag[0] = '\0';
    if (same_id) *same_id = 0;
    if (serial_tells(hw->serial)) return;
    char lasting[128] = "";
    if (hw->disk_id[0]) snprintf(lasting, sizeof(lasting), "g:%s", hw->disk_id);
    if (!hw->disk_now[0]) {
        snprintf(tag, cap, "%s", lasting);
        return;
    }
    typedef struct { int64_t id; char uuid[64], tag[128], vol[64]; char *root; } other_drive;
    other_drive *o = NULL;
    int n = 0, cap_o = 0;
    char own_uuid[64] = "", own_vol[64] = "", own_tag[128] = "";
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.uuid, m.last_root, h.disk_tag, h.volume_serial FROM media m"
                           " LEFT JOIN media_hardware h ON h.media_id=m.id"
                           " WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.last_root IS NOT NULL ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        if (sqlite3_column_int64(q, 0) == media_id) {
            snprintf(own_uuid, sizeof(own_uuid), "%s", (const char *)sqlite3_column_text(q, 1));
            if (sqlite3_column_text(q, 4)) snprintf(own_vol, sizeof(own_vol), "%s", (const char *)sqlite3_column_text(q, 4));
            if (sqlite3_column_text(q, 3)) snprintf(own_tag, sizeof(own_tag), "%s", (const char *)sqlite3_column_text(q, 3));
            continue;
        }
        if (n == cap_o) {
            other_drive *more = realloc(o, (size_t)(cap_o = cap_o ? cap_o * 2 : 8) * sizeof(*o));
            if (!more) break;
            o = more;
        }
        memset(&o[n], 0, sizeof(o[n]));
        o[n].id = sqlite3_column_int64(q, 0);
        snprintf(o[n].uuid, sizeof(o[n].uuid), "%s", (const char *)sqlite3_column_text(q, 1));
        o[n].root = bd_strdup((const char *)sqlite3_column_text(q, 2));
        if (sqlite3_column_text(q, 3)) snprintf(o[n].tag, sizeof(o[n].tag), "%s", (const char *)sqlite3_column_text(q, 3));
        if (sqlite3_column_text(q, 4)) snprintf(o[n].vol, sizeof(o[n].vol), "%s", (const char *)sqlite3_column_text(q, 4));
        n++;
    }
    sqlite3_finalize(q);
    const char *my_vol = hw->volume_serial[0] ? hw->volume_serial : own_vol;
    int64_t apart = 0;
    for (int i = 0; i < n; i++) {
        if (!o[i].root || (root && same_root(o[i].root, root)) || !holds_media_id(cat, o[i].root, o[i].uuid)) continue;
        bd_drive_hw oh;
        /* What the disk tells of itself counts, also when that is only
         * which disk it is now. */
        hw_reader(o[i].root, &oh);
        if (serial_tells(oh.serial) || !oh.disk_now[0]) continue;
        const char *their_vol = oh.volume_serial[0] ? oh.volume_serial : o[i].vol;
        if (same_disk_now(oh.disk_now, hw->disk_now)) {
            /* One volume, also when neither tells its serial: two folders
             * on one file system are on one disk (critique 0.25.0, 28). */
            char t[128];
            snprintf(t, sizeof(t), "%s", lasting[0] ? lasting : o[i].tag[0] ? o[i].tag : "");
            if (!t[0]) snprintf(t, sizeof(t), "p:%s", o[i].uuid);
            snprintf(tag, cap, "%s", t);
            if (same_id) *same_id = o[i].id;
            if (media_id) {
                retag(cat, o[i].tag, t);
                if (sqlite3_prepare_v2(cat->db, "UPDATE media_hardware SET disk_tag=?1 WHERE media_id=?2 AND disk_tag IS NOT ?1", -1,
                                       &q, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(q, 1, t, -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(q, 2, o[i].id);
                    sqlite3_step(q);
                    sqlite3_finalize(q);
                }
                if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO media_hardware(media_id, read_ms, disk_tag) VALUES(?2,?3,?1)",
                                       -1, &q, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(q, 1, t, -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(q, 2, o[i].id);
                    sqlite3_bind_int64(q, 3, bd_now_ms());
                    sqlite3_step(q);
                    sqlite3_finalize(q);
                }
            }
            apart = 0;
            break;
        }
        /* Two disks plugged in now, one volume serial or one partition
         * table ID (a clone): each gets a tag of its own. */
        int one_id = lasting[0] && oh.disk_id[0] && strcmp(oh.disk_id, hw->disk_id) == 0;
        if (!apart && (one_id || (their_vol[0] && my_vol[0] && same_text_nocase(their_vol, my_vol)))) {
            apart = o[i].id;
            if (media_id && (!o[i].tag[0] || one_id)) {
                char own[128];
                snprintf(own, sizeof(own), "p:%s", o[i].uuid);
                if (sqlite3_prepare_v2(cat->db,
                                       one_id ? "UPDATE media_hardware SET disk_tag=?1 WHERE media_id=?2"
                                              : "UPDATE media_hardware SET disk_tag=?1 WHERE media_id=?2 AND disk_tag IS NULL",
                                       -1, &q, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(q, 1, own, -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(q, 2, o[i].id);
                    sqlite3_step(q);
                    sqlite3_finalize(q);
                }
            }
        }
    }
    for (int i = 0; i < n; i++) free(o[i].root);
    free(o);
    if (!tag[0] && apart) snprintf(tag, cap, "p:%s", own_uuid[0] ? own_uuid : "new");
    if (!tag[0] && lasting[0]) snprintf(tag, cap, "%s", lasting);
    /* A backup root on this disk: they share the tag (W1). */
    if (!media_id || apart) return;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.id, s.path, r.disk_tag FROM sources s LEFT JOIN root_disks r ON r.source_id=s.id"
                                    " WHERE s.active<>0 ORDER BY s.id",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        const char *path = (const char *)sqlite3_column_text(q, 1);
        bd_drive_hw rh;
        if (!path) continue;
        hw_reader(path, &rh);
        if (serial_tells(rh.serial) || !rh.disk_now[0]) continue;
        if (!same_disk_now(rh.disk_now, hw->disk_now)) continue;
        if (!tag[0]) {
            const char *rt = (const char *)sqlite3_column_text(q, 2);
            if (rt && *rt) snprintf(tag, cap, "%s", rt);
            else if (own_tag[0]) snprintf(tag, cap, "%s", own_tag);
            else snprintf(tag, cap, "p:%s", own_uuid[0] ? own_uuid : "new");
        }
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, "UPDATE root_disks SET disk_tag=?1 WHERE source_id=?2 AND disk_tag IS NOT ?1", -1, &u, NULL) ==
            SQLITE_OK) {
            sqlite3_bind_text(u, 1, tag, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(u, 2, sqlite3_column_int64(q, 0));
            sqlite3_step(u);
            sqlite3_finalize(u);
        }
    }
    sqlite3_finalize(q);
}

/* The disk tag for a backup root's disk that says no serial number
 * (root_disks.disk_tag), as a drive's (disk_tag_now): its partition table's
 * ID; else that of a drive plugged in now on the same physical disk, so
 * the drive's copies of the root's files do not count (critique 0.25.0,
 * W1); else old_tag, as last learnt. "" when none. */
void bd_media_root_disk_tag(bd_catalog *cat, const bd_drive_hw *hw, const char *old_tag, char *tag, size_t cap)
{
    snprintf(tag, cap, "%s", old_tag ? old_tag : "");
    if (serial_tells(hw->serial)) {
        tag[0] = '\0';
        return;
    }
    if (hw->disk_id[0]) {
        snprintf(tag, cap, "g:%s", hw->disk_id);
        return;
    }
    if (!hw->disk_now[0]) return;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.id, m.uuid, k.root, h.disk_tag FROM temp.connected k JOIN media m ON m.id=k.media_id"
                                    " LEFT JOIN media_hardware h ON h.media_id=m.id"
                                    " WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0 ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        const char *at = (const char *)sqlite3_column_text(q, 2);
        bd_drive_hw dh;
        if (!at) continue;
        hw_reader(at, &dh);
        if (serial_tells(dh.serial) || !dh.disk_now[0]) continue;
        if (!same_disk_now(dh.disk_now, hw->disk_now)) continue;
        const char *dt = (const char *)sqlite3_column_text(q, 3);
        if (dt && *dt) snprintf(tag, cap, "%s", dt);
        else {
            snprintf(tag, cap, "p:%s", (const char *)sqlite3_column_text(q, 1));
            sqlite3_stmt *u;
            if (sqlite3_prepare_v2(cat->db, "UPDATE media_hardware SET disk_tag=?1 WHERE media_id=?2", -1, &u, NULL) == SQLITE_OK) {
                sqlite3_bind_text(u, 1, tag, -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(u, 2, sqlite3_column_int64(q, 0));
                sqlite3_step(u);
                sqlite3_finalize(u);
            }
        }
        break;
    }
    sqlite3_finalize(q);
}

/* A disk that says nothing about itself but which disk it is now
 * (bd_drive_hw_read gave -1): the disk tag learnt from the drives plugged
 * in with it is kept, and nothing else of the reading (fix check 0.24.0,
 * U104, U223). */
static void store_disk_tag_only(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw)
{
    if (!hw->disk_now[0]) return;
    char tag[128];
    char *here = bd_connected_root(cat, media_id);
    disk_tag_now(cat, media_id, here, hw, tag, sizeof(tag), NULL);
    free(here);
    if (!tag[0]) return;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media_hardware SET disk_tag=?1, read_ms=?3 WHERE media_id=?2", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, tag, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(q, 2, media_id);
        sqlite3_bind_int64(q, 3, bd_now_ms());
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO media_hardware(media_id, read_ms, disk_tag) VALUES(?2,?3,?1)", -1, &q,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, tag, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(q, 2, media_id);
        sqlite3_bind_int64(q, 3, bd_now_ms());
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
}

void bd_media_store_hw(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    char old_tag[128] = "";
    int other = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT h.serial, h.model, m.label, h.disk_bytes, h.volume_serial, h.disk_tag, h.disk_id"
                                    " FROM media_hardware h JOIN media m ON m.id=h.media_id WHERE h.media_id=?",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            const char *was = (const char *)sqlite3_column_text(q, 0), *label = (const char *)sqlite3_column_text(q, 2);
            const char *was_vol = (const char *)sqlite3_column_text(q, 4);
            int64_t was_bytes = sqlite3_column_type(q, 3) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 3);
            if (sqlite3_column_text(q, 5)) snprintf(old_tag, sizeof(old_tag), "%s", (const char *)sqlite3_column_text(q, 5));
            if (hw->serial[0] && was && strcmp(was, hw->serial) != 0) {
                bd_logf(log, log_ctx, "\"%s\" is on a different disk than last time (serial %s, was %s %s)", label, hw->serial,
                        sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : "", was);
                other = serial_tells(was) && serial_tells(hw->serial) && !same_serial(was, hw->serial);
            } else if (!(was && serial_tells(was) && serial_tells(hw->serial))) {
                /* A disk that says no serial number is told by its size and
                 * its volume's serial: a copy of the drive made with dd,
                 * or its BRODALF folder copied to another disk, has others
                 * (critique 0.23.0, U153). */
                int bytes = was_bytes > 0 && hw->disk_bytes > 0 && was_bytes != hw->disk_bytes;
                int vol = was_vol && *was_vol && hw->volume_serial[0] && !same_text_nocase(was_vol, hw->volume_serial);
                const char *was_id = (const char *)sqlite3_column_text(q, 6);
                int pt = was_id && *was_id && hw->disk_id[0] && strcmp(was_id, hw->disk_id) != 0;
                if (bytes || vol || pt) {
                    other = 1;
                    bd_logf(log, log_ctx, "\"%s\" is on a different disk than last time (%s), and the disk says no serial number to "
                                          "tell it by", label, bytes ? "another size" : vol ? "another volume serial" : "another disk ID");
                }
            }
            if (other)
                bd_logf(log, log_ctx, "\"%s\" may be a copy of the drive made by cloning it: its copies do not count until a "
                                      "check of every copy on it", label);
        }
        sqlite3_finalize(q);
        if (other) {
            char *root = bd_connected_root(cat, media_id);
            note_suspect(cat, media_id, 2, root, NULL);
            free(root);
        }
    }
    /* Its partition table's ID, or learnt while plugged in with another
     * drive, else kept as it was. What was learnt under the old tag goes
     * with the drive to its lasting one (critique 0.25.0, 4). */
    char tag[128];
    char *here = bd_connected_root(cat, media_id);
    disk_tag_now(cat, media_id, here, hw, tag, sizeof(tag), NULL);
    free(here);
    if (!tag[0] && !serial_tells(hw->serial)) snprintf(tag, sizeof(tag), "%s", old_tag);
    if (strncmp(tag, "g:", 2) == 0) retag(cat, old_tag, tag);
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR REPLACE INTO media_hardware(media_id, read_ms, vendor, model, serial, firmware, bus, disk_bytes,"
                           " volume_name, volume_serial, filesystem, smart, health, temperature_c, power_on_hours, power_cycles,"
                           " reallocated, pending, uncorrectable, percent_used, note, disk_tag, disk_id)"
                           " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, bd_now_ms());
    text_or_null(q, 3, hw->vendor);
    text_or_null(q, 4, hw->model);
    text_or_null(q, 5, hw->serial);
    text_or_null(q, 6, hw->firmware);
    text_or_null(q, 7, hw->bus);
    num_or_null(q, 8, hw->disk_bytes);
    text_or_null(q, 9, hw->volume_name);
    text_or_null(q, 10, hw->volume_serial);
    text_or_null(q, 11, hw->filesystem);
    sqlite3_bind_int(q, 12, hw->smart);
    text_or_null(q, 13, hw->health);
    num_or_null(q, 14, hw->temperature_c);
    num_or_null(q, 15, hw->power_on_hours);
    num_or_null(q, 16, hw->power_cycles);
    num_or_null(q, 17, hw->reallocated_sectors);
    num_or_null(q, 18, hw->pending_sectors);
    num_or_null(q, 19, hw->uncorrectable_sectors);
    num_or_null(q, 20, hw->percent_used);
    text_or_null(q, 21, hw->note);
    text_or_null(q, 22, tag);
    /* "" when it has none, NULL only for a disk last read by a BRODALF
     * older than the partition table IDs (fix check 0.26.0, 4). */
    sqlite3_bind_text(q, 23, hw->disk_id, -1, SQLITE_TRANSIENT);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

int (*bd_test_hw_read)(const char *root, bd_drive_hw *hw) = NULL;
int (*bd_test_volume_locked)(const char *root) = NULL;

int bd_root_locked(const char *root)
{
    return root && (bd_test_volume_locked ? bd_test_volume_locked(root) : bd_volume_locked(root));
}

int (*bd_test_volume_needs_check)(const char *path) = NULL;

int bd_needs_check(const char *path)
{
    if (!path || !*path) return -1;
    return bd_test_volume_needs_check ? bd_test_volume_needs_check(path) : bd_volume_needs_check(path);
}

int bd_remove_left(const char *path)
{
    if (bd_needs_check(path) == 1) return 1;
    return bd_remove(path) == 0 ? 0 : -1;
}

int bd_path_needs_check(const char *path)
{
    return bd_needs_check(path);
}

int bd_media_needs_check(bd_catalog *cat, int64_t media_id)
{
    if (!cat) return -1;
    char *root = bd_connected_root(cat, media_id);
    int r = bd_needs_check(root);
    free(root);
    return r;
}

static bd_status fail_locked(bd_catalog *cat, const char *root);
static bd_status fail_id_file(bd_catalog *cat, const char *root, int state);
void (*bd_test_spoil_catalog_copy)(const char *path) = NULL;

/* One drive's row of temp.drive_now, from media m (internal.h). */
#define DRIVE_NOW_ROWS                                                                                             \
    "INSERT OR REPLACE INTO drive_now(media_id, disk, off, gone) SELECT m.id, " BD_SQL_DISK_READ("m.id") ","       \
    " m.retired_ms IS NOT NULL OR m.secondary<>0 OR EXISTS(SELECT 1 FROM uncounted uc WHERE uc.media_id=m.id),"    \
    " m.retired_ms IS NOT NULL OR EXISTS(SELECT 1 FROM media_suspect ws WHERE ws.media_id=m.id AND ws.why=4)"      \
    " FROM media m"

/* A trigger that keeps it. Its row is deleted first: within a trigger the
 * outer statement's OR IGNORE would hold for the INSERT too. */
#define DRIVE_NOW_TRIGGER(name, when, id)                                                                          \
    "CREATE TEMP TRIGGER IF NOT EXISTS " name " AFTER " when " BEGIN DELETE FROM drive_now WHERE media_id=" id ";" \
    " " DRIVE_NOW_ROWS " WHERE m.id=" id "; END;"

int bd_drives_now_fill(bd_catalog *cat)
{
    return bd_exec(cat,
                   "CREATE TEMP TABLE IF NOT EXISTS drive_now(media_id INTEGER PRIMARY KEY, disk TEXT NOT NULL,"
                   " off INTEGER NOT NULL, gone INTEGER NOT NULL);"
                   DRIVE_NOW_TRIGGER("drive_now_new", "INSERT ON main.media", "NEW.id")
                   DRIVE_NOW_TRIGGER("drive_now_set", "UPDATE OF retired_ms, secondary ON main.media", "NEW.id")
                   DRIVE_NOW_TRIGGER("drive_now_del", "DELETE ON main.media", "OLD.id")
                   DRIVE_NOW_TRIGGER("drive_now_hw_new", "INSERT ON main.media_hardware", "NEW.media_id")
                   DRIVE_NOW_TRIGGER("drive_now_hw_set", "UPDATE ON main.media_hardware", "NEW.media_id")
                   DRIVE_NOW_TRIGGER("drive_now_hw_del", "DELETE ON main.media_hardware", "OLD.media_id")
                   "DELETE FROM temp.drive_now;" DRIVE_NOW_ROWS);
}

void bd_refresh_uncounted(bd_catalog *cat)
{
    /* A drive on a backup root's disk: only its copies of that root's
     * files do not count, and a stopped root's disk is not looked at
     * (critique 0.23.0, U10). */
    bd_exec(cat, "DELETE FROM temp.uncounted; DELETE FROM temp.same_disk;"
                 "INSERT OR IGNORE INTO temp.same_disk(media_id, source_id) SELECT m.id, rd.source_id FROM media m"
                 " JOIN root_disks rd JOIN sources s ON s.id=rd.source_id AND s.active<>0 WHERE m.kind='drive'"
                 " AND " BD_SQL_VOL_KEY("rd") "=" BD_SQL_DISK("m.id") ";"
                 "INSERT OR IGNORE INTO temp.uncounted(media_id, why) SELECT h.media_id, 2 FROM media_hardware h"
                 " WHERE h.health='failing';"
                 "INSERT OR IGNORE INTO temp.uncounted(media_id, why) SELECT media_id, CASE why WHEN 4 THEN 5 ELSE 3 END FROM media_suspect;"
                 "INSERT OR IGNORE INTO temp.uncounted(media_id, why) SELECT media_id, 4 FROM media_test"
                 " WHERE result='failed';"
                 DRIVE_NOW_ROWS);
}

static void read_hardware(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    bd_drive_hw hw;
    int rc = bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_read(root, &hw);
    if (rc == 0) {
        bd_media_store_hw(cat, media_id, &hw, log, log_ctx);
        bd_refresh_uncounted(cat);
    } else if (hw.disk_now[0]) {
        store_disk_tag_only(cat, media_id, &hw);
        bd_refresh_uncounted(cat);
    }
    if (rc != 0) {
        /* Read now, and it says no partition table ID either. */
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, "UPDATE media_hardware SET disk_id='' WHERE media_id=? AND disk_id IS NULL", -1, &u, NULL) ==
            SQLITE_OK) {
            sqlite3_bind_int64(u, 1, media_id);
            sqlite3_step(u);
            sqlite3_finalize(u);
        }
    }
    /* Set up or plugged in: said each time, to the job's log, or where
     * there is none (setting a drive up) to the app's. */
    const char *cache = "this drive does not say it can write out its cache on request; a power cut or pulling it out "
                        "right after a backup can lose its last copies";
    if (rc == 0 && hw.cache_no_flush) {
        if (log) bd_logf(log, log_ctx, "%s: %s", root, cache);
        else bd_applog("%s: %s", root, cache);
    }
}

static bd_status set_text(bd_catalog *cat, const char *sql, int64_t media_id, const char *text)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) return bd_fail_db(cat, "update drive");
    if (text && *text) sqlite3_bind_text(u, 1, text, -1, SQLITE_STATIC);
    else sqlite3_bind_null(u, 1);
    sqlite3_bind_int64(u, 2, media_id);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "update drive");
    return sqlite3_changes(cat->db) ? BD_OK : bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
}

bd_status bd_media_set_location(bd_catalog *cat, int64_t media_id, const char *location)
{
    return set_text(cat, "UPDATE media SET location=? WHERE id=?", media_id, location);
}

int64_t bd_media_named(bd_catalog *cat, const char *label, int64_t except_id)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (!label) return 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM media WHERE lower(trim(label))=lower(trim(?1)) AND id<>?2 ORDER BY id LIMIT 1", -1, &q,
                           NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(q, 1, label, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, except_id);
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    if (id) return id;
    /* The same name with its accents written the other way (NFC, NFD),
     * or in another letter case past ASCII ("Ärger", "ärger"): taken too
     * (critique 0.23.0, U51; full pass 0.23.0, U184). */
    int high = 0;
    for (const char *c = label; *c && !high; c++) high = (unsigned char)*c >= 0x80;
    if (!high || sqlite3_prepare_v2(cat->db, "SELECT id, trim(label), trim(?1) FROM media WHERE id<>?2 ORDER BY id", -1,
                                    &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(q, 1, label, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, except_id);
    while (!id && bd_row(cat, q))
        if (bd_same_name_nocase((const char *)sqlite3_column_text(q, 1), (const char *)sqlite3_column_text(q, 2)))
            id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

/* BD_ERR_EXISTS when another drive or place already has the name. */
static bd_status name_free(bd_catalog *cat, const char *label, int64_t except_id)
{
    /* Nothing to see or say it by, or a line break that splits every line
     * and command it is printed in (critique 0.26.0, 40). */
    int seen = 0;
    for (const unsigned char *p = (const unsigned char *)label; *p; p++) {
        int wide = p[0] == 0xC2 && p[1] == 0xA0 ? 2 : p[0] == 0xE3 && p[1] == 0x80 && p[2] == 0x80 ? 3 : 0; /* wide or hard spaces */
        if (*p < 0x20 || *p == 0x7F || (p[0] == 0xC2 && p[1] == 0x85) ||
            (p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0xA8 || p[2] == 0xA9)))
            return bd_fail(cat, BD_ERR_INVALID, "a drive's name cannot hold a line break, a tab or another control character: give "
                                                "it another name");
        if (wide) p += wide - 1;
        else if (*p != ' ') seen = 1;
    }
    if (!seen) return bd_fail(cat, BD_ERR_INVALID, "a drive's name cannot be empty or only spaces: give it another name");
    /* The commands BRODALF prints put a drive's name in double quotes,
     * where a shell reads these (full pass 0.23.0, U120). */
    if (strpbrk(label, "\"`$"))
        return bd_fail(cat, BD_ERR_INVALID, "a drive's name cannot hold \", ` or $ (in a command, a shell reads them): give it "
                                             "another name");
    int64_t other = bd_media_named(cat, label, except_id);
    if (!other) return BD_OK;
    sqlite3_stmt *q;
    char name[256] = "";
    int lost = 0, place = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT label, retired_ms IS NOT NULL, secondary FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, other);
        if (sqlite3_step(q) == SQLITE_ROW) {
            snprintf(name, sizeof(name), "%s", (const char *)sqlite3_column_text(q, 0));
            lost = sqlite3_column_int(q, 1);
            place = sqlite3_column_int(q, 2);
        }
        sqlite3_finalize(q);
    }
    return bd_fail(cat, BD_ERR_EXISTS, "%s is already called \"%s\"%s: give this one another name, or rename that one first",
                   place ? "an extra place" : "another drive", name, lost ? " (marked lost or broken)" : "");
}

char *bd_catalog_copy_drive_name(bd_catalog *cat, const char *copy_path)
{
    if (!copy_path) return NULL;
    char *dir = bd_strdup(copy_path);
    if (!dir) return NULL;
    char *slash = strrchr(dir, '/'), *back = strrchr(dir, '\\');
    if (back && (!slash || back > slash)) slash = back;
    if (!slash) {
        free(dir);
        return NULL;
    }
    *slash = '\0';
    char *path = bd_path_join(dir, BD_MEDIA_FILE);
    free(dir);
    bd_media_file mf;
    int ok = path && bd_media_file_read(path, &mf) == 0;
    free(path);
    if (!ok) return NULL;
    /* Renamed since it was set up: the database knows the name it has now. */
    if (cat && cat->db && strcmp(mf.catalog_uuid, cat->uuid) == 0) {
        sqlite3_stmt *q;
        char *now = NULL;
        if (sqlite3_prepare_v2(cat->db, "SELECT label FROM media WHERE uuid=? COLLATE NOCASE", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_text(q, 1, mf.media_uuid, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0) && sqlite3_column_text(q, 0)[0])
                now = bd_strdup((const char *)sqlite3_column_text(q, 0));
            sqlite3_finalize(q);
        }
        if (now) return now;
    }
    return mf.label[0] ? bd_strdup(mf.label) : NULL;
}

bd_status bd_media_rename(bd_catalog *cat, int64_t media_id, const char *label)
{
    if (!label || !*label) return bd_fail(cat, BD_ERR_INVALID, "give the drive a label");
    bd_status s = name_free(cat, label, media_id);
    if (s != BD_OK) return s;
    return set_text(cat, "UPDATE media SET label=? WHERE id=?", media_id, label);
}

/* root's BRODALF folder holds this database's folder under another name
 * (bd_media_renamed_folder): its copies are most likely in it, so the disk
 * is neither a new drive nor a wiped one (critique 0.23.0, U161). */
static bd_status fail_renamed(bd_catalog *cat, const char *root)
{
    char name[512];
    if (!bd_media_renamed_folder(cat, root, name, sizeof(name))) return BD_OK;
    return bd_fail(cat, BD_ERR_EXISTS,
                   "%s holds this database's BRODALF folder under another name, BRODALF/%s, and no folder BRODALF/%s: its "
                   "copies are most likely in it. Rename it back to BRODALF/%s and try again; nothing was done",
                   root, name, cat->uuid, cat->uuid);
}

bd_status bd_media_init(bd_catalog *cat, const char *root, const char *label, unsigned flags, int64_t *out_media_id)
{
    int encrypted = (flags & BD_MEDIA_ENCRYPTED) != 0, secondary = (flags & BD_MEDIA_SECONDARY) != 0;
    int hide_names = (flags & BD_MEDIA_HIDE_NAMES) != 0;
    if (hide_names && !encrypted) return bd_fail(cat, BD_ERR_INVALID, "names can only be hidden on an encrypted drive");
    if (encrypted && !cat->have_key)
        return bd_fail(cat, BD_ERR_PASSPHRASE, bd_catalog_has_passphrase(cat) ? "enter the passphrase to set up an encrypted drive"
                                                                               : "set a passphrase to set up an encrypted drive");
    if (bd_root_locked(root)) return fail_locked(cat, root);
    bd_stat_t st;
    if (bd_stat(root, &st) != 0 || !st.is_dir) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not a drive or folder", root);
    if (!label || !*label) return bd_fail(cat, BD_ERR_INVALID, "give the drive a label");
    bd_status taken = name_free(cat, label, 0);
    if (taken != BD_OK) return taken;

    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file mf;
    int state = bd_media_file_state(path, &mf);
    if (state == 0) {
        free(path);
        return bd_fail(cat, BD_ERR_EXISTS, "%s is already set up for this catalog as \"%s\"", root, mf.label);
    }
    /* Not in a backup root, nor holding one (critique 0.22.0, 28). */
    if (!secondary) {
        bd_status inside = bd_drive_root_check(cat, root);
        if (inside != BD_OK) {
            free(path);
            return inside;
        }
    }
    /* Nor in another drive's copies (critique 0.23.0, U224). */
    bd_status nested = bd_drive_nest_check(cat, root);
    if (nested != BD_OK) {
        free(path);
        return nested;
    }
    /* Nor a drive of this database whose folder was renamed (U161). */
    bd_status renamed = state == 1 ? fail_renamed(cat, root) : BD_OK;
    if (renamed != BD_OK) {
        free(path);
        return renamed;
    }
    if (state != 1) {
        free(path);
        return fail_id_file(cat, root, state);
    }

    /* A drive last seen here is wiped, if this is its disk: told now, as
     * once the new drive is here nothing shows it, and the old one's copies
     * would go on counting. */
    if (!secondary) bd_media_note_wiped(cat);
    char *dir = bd_media_catalog_dir(cat, root);
    if (!dir || bd_mkdirs(dir) != 0) {
        /* With its cause: a read-only or full drive is no fault in BRODALF
         * (full pass 0.23.0, U52). */
        int e = dir ? errno : ENOMEM;
        free(dir);
        free(path);
        return bd_fail_io(cat, BD_ERR_IO, e, "cannot create the BRODALF folder on %s", root);
    }
    free(dir);

    memset(&mf, 0, sizeof(mf));
    bd_uuid_v4(mf.media_uuid);
    snprintf(mf.catalog_uuid, sizeof(mf.catalog_uuid), "%s", cat->uuid);
    snprintf(mf.label, sizeof(mf.label), "%s", label);
    for (char *p = mf.label; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
    mf.encrypted = encrypted;
    mf.secondary = secondary;
    mf.hide_names = hide_names;

    int64_t id = bd_media_insert(cat, mf.media_uuid, "drive", mf.label, encrypted);
    if (!id) { free(path); return bd_fail_db(cat, "add drive"); }
    if (secondary) media_set_secondary(cat, id);
    if (hide_names) media_set_hide_names(cat, id);
    int wrote = bd_media_file_write(path, &mf);
    if (wrote != 0) {
        free(path);
        sqlite3_stmt *d;
        if (sqlite3_prepare_v2(cat->db, "DELETE FROM media WHERE id=?", -1, &d, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(d, 1, id);
            sqlite3_step(d);
            sqlite3_finalize(d);
        }
        /* Not known to the catalog until its ID file lasts: one that is
         * there but not confirmed is known again (re-registered) when the
         * drive is next connected. */
        if (wrote == -2)
            return bd_fail(cat, BD_ERR_IO,
                           "the disk at %s did not confirm that its new drive ID file lasts, so it was not set up; once it "
                           "is plugged in again it is known as \"%s\"",
                           root, mf.label);
        return bd_fail(cat, BD_ERR_IO, "cannot write the drive ID file on %s", root);
    }
    free(path);
    bd_status s = bd_media_record_connected(cat, id, root);
    if (s == BD_OK) read_hardware(cat, id, root, NULL, NULL);
    if (s == BD_OK && out_media_id) *out_media_id = id;
    /* Every drive gets the latest catalog as soon as it is added. A copy
     * that fails here is put there by the next backup. */
    if (s == BD_OK && !(flags & BD_MEDIA_COPY_LATER)) bd_catalog_copy_to_media(cat, id);
    /* The copy comes with the backup that follows; the drive is kept in
     * the database on this PC now, as a copy would have. */
    else if (s == BD_OK) bd_catalog_save(cat);
    return s;
}

int bd_media_lost(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int lost = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT retired_ms IS NOT NULL FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) lost = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return lost;
}

bd_status bd_media_mark_lost(bd_catalog *cat, int64_t media_id, const char *why)
{
    if (!why || (strcmp(why, "lost") != 0 && strcmp(why, "broken") != 0))
        return bd_fail(cat, BD_ERR_INVALID, "say whether the drive is lost or broken");
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET retired_ms=COALESCE(retired_ms, ?2), lost_why=?3 WHERE id=?1", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "mark the drive");
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_int64(u, 2, bd_now_ms());
    sqlite3_bind_text(u, 3, why, -1, SQLITE_STATIC);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "mark the drive");
    if (sqlite3_changes(cat->db) == 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    return BD_OK;
}

bd_status bd_media_found(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET retired_ms=NULL, lost_why=NULL, replaced_by=NULL WHERE id=?", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "mark the drive");
    sqlite3_bind_int64(u, 1, media_id);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "mark the drive");
    if (sqlite3_changes(cat->db) == 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    return BD_OK;
}

/* The older versions and deleted files with a good copy on the drive, and
 * what is left of them elsewhere (?1 the drive). */
#define IMPACT_CTE                                                                                                     \
    "WITH k AS (SELECT DISTINCT v.id AS vid, n.deleted AS del, n.left_out<>0 AS lo, v.id IS NOT n.current_version_id AS old,"\
    "  (SELECT " BD_SQL_COPIES("c") " FROM copies c WHERE c.version_id=v.id AND c.state='ok' AND c.media_id<>?1"       \
    "   AND " BD_SQL_COUNTS("c") ") AS cp"                                                                              \
    "  FROM copies h JOIN versions v ON v.id=h.version_id JOIN nodes n ON n.id=v.node_id"                              \
    "  WHERE h.media_id=?1 AND h.state='ok' AND n.is_dir=0 AND (v.id IS NOT n.current_version_id OR n.deleted=1))"

bd_status bd_media_lost_impact(bd_catalog *cat, int64_t media_id, bd_lost_impact *out, bd_impact_drive_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    memset(out, 0, sizeof(*out));
    bd_target t;
    bd_target_get(cat, &t);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           IMPACT_CTE " SELECT COALESCE(SUM(old),0), COALESCE(SUM(del AND NOT old),0),"
                                      " COALESCE(SUM(old AND cp<?2),0), COALESCE(SUM(del AND NOT old AND cp<?2),0),"
                                      " COALESCE(SUM(old AND cp=0),0), COALESCE(SUM(del AND NOT old AND cp=0),0),"
                                      " COALESCE(SUM(del AND lo AND NOT old),0) FROM k",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count what the drive holds");
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int(q, 2, t.copies);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->old_versions = sqlite3_column_int64(q, 0);
        out->deleted = sqlite3_column_int64(q, 1);
        out->old_versions_short = sqlite3_column_int64(q, 2);
        out->deleted_short = sqlite3_column_int64(q, 3);
        out->old_versions_none = sqlite3_column_int64(q, 4);
        out->deleted_none = sqlite3_column_int64(q, 5);
        out->left_out = sqlite3_column_int64(q, 6);
    }
    sqlite3_finalize(q);
    out->copies_wanted = t.copies;
    if (sqlite3_prepare_v2(cat->db,
                           /* None that counts: a wiped or failing drive, or one
                            * on the files' own disk, is nothing to rely on. */
                           "SELECT COUNT(*), COALESCE(SUM(cp<?2),0), COALESCE(SUM(cp=0),0) FROM (SELECT"
                           "  (SELECT " BD_SQL_COPIES("c") " FROM copies c WHERE c.version_id=h.version_id AND c.state='ok'"
                           "   AND c.media_id<>?1 AND " BD_SQL_COUNTS("c") ") AS cp"
                           "  FROM copies h JOIN versions v ON v.id=h.version_id JOIN nodes n ON n.current_version_id=v.id AND n.id=v.node_id"
                           "  WHERE h.media_id=?1 AND h.state='ok' AND n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") ")",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count what the drive holds");
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int(q, 2, t.copies);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->files = sqlite3_column_int64(q, 0);
        out->files_short = sqlite3_column_int64(q, 1);
        out->files_none = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    if (!fn || !(out->old_versions + out->deleted)) return BD_OK;
    if (sqlite3_prepare_v2(cat->db,
                           IMPACT_CTE " SELECT m.id, m.label, COUNT(DISTINCT c.version_id) FROM copies c JOIN media m ON m.id=c.media_id"
                                      " WHERE c.state='ok' AND c.media_id<>?1 AND " BD_SQL_COUNTS("c")
                                      " AND c.version_id IN (SELECT vid FROM k) GROUP BY m.id ORDER BY 3 DESC, m.label",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "find the other drives");
    sqlite3_bind_int64(q, 1, media_id);
    while (bd_row(cat, q))
        if (fn(ctx, sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1), sqlite3_column_int64(q, 2))) break;
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* SQL: a serial number known to be shared by more than one disk: recorded
 * for drives of another model or size. Two partitions of one disk share
 * model, serial and size. */
#define SERIAL_SHARED(serial, model, bytes)                                                                       \
    "(EXISTS(SELECT 1 FROM media_hardware sx WHERE upper(trim(sx.serial))=upper(trim(" serial "))"                  \
    "  AND (lower(trim(COALESCE(sx.model,'')))<>lower(trim(COALESCE(" model ",'')))"                                \
    "   OR (COALESCE(sx.disk_bytes,0)>0 AND COALESCE(" bytes ",0)>0 AND sx.disk_bytes<>" bytes ")))"                 \
    " OR EXISTS(SELECT 1 FROM media_hardware sx, media_hardware sy WHERE upper(trim(sx.serial))=upper(trim(" serial "))" \
    "  AND upper(trim(sy.serial))=upper(trim(" serial ")) AND sx.media_id<>sy.media_id"                             \
    "  AND (lower(trim(COALESCE(sx.model,'')))<>lower(trim(COALESCE(sy.model,'')))"                                 \
    "   OR (COALESCE(sx.disk_bytes,0)>0 AND COALESCE(sy.disk_bytes,0)>0 AND sx.disk_bytes<>sy.disk_bytes))))"
/* SQL: a serial number that tells one disk from another (as BD_SQL_HW_KEY). */
#define SERIAL_TELLS(serial) "(length(trim(" serial "))>=4 AND trim(" serial ",'0 ')<>'')"

int bd_media_maybe_erased(bd_catalog *cat, const char *root, const char *label, int64_t *ids, int max)
{
    if (max <= 0 || bd_root_locked(root)) return 0; /* locked, not wiped: nothing on it can be read */
    /* This database's folder renamed: not wiped (critique 0.23.0, U161). */
    char renamed[512];
    if (bd_media_renamed_folder(cat, root, renamed, sizeof(renamed))) return 0;
    int n = 0;
    int64_t hw_id = 0;
    if (bd_media_match_disk(cat, root, &hw_id) == BD_OK && hw_id) {
        char *at = bd_media_find_any(cat, hw_id, root);
        if (!at) ids[n++] = hw_id;
        free(at);
    }
    bd_drive_hw hw;
    int have_hw = (bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_read(root, &hw)) == 0;
    int64_t total = 0, freeb = 0;
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    sqlite3_stmt *q;
    /* Asked about, whatever the time away (critique 0.23.0, U09): a drive
     * last seen at this very folder, or one with this name and about this
     * size. Not seen for BD_AWAY_DAYS days, the name or the size alone. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root, (?1<>'' AND lower(trim(m.label))=lower(trim(?1))),"
                           " ((?2>0 AND m.total_bytes>0 AND abs(m.total_bytes-?2)*50<=?2) OR (?7>0 AND h.disk_bytes>0 AND h.disk_bytes=?7)),"
                           " COALESCE(m.last_seen_ms,0)<?3"
                           " FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id"
                           " WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0 AND m.id<>?6"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           /* A disk that tells itself apart is not a drive that was another disk. */
                           " AND NOT (?4<>'' AND " SERIAL_TELLS("?4") " AND h.serial IS NOT NULL AND " SERIAL_TELLS("h.serial")
                           "  AND upper(trim(h.serial))<>upper(trim(?4)) AND NOT " SERIAL_SHARED("?4", "?8", "?7") ")"
                           " ORDER BY (?1<>'' AND lower(trim(m.label))=lower(trim(?1))) DESC, COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK) {
        bd_fail_db(cat, "compare the disk");
        return n;
    }
    sqlite3_bind_text(q, 1, label ? label : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, total);
    sqlite3_bind_int64(q, 3, bd_now_ms() - (int64_t)BD_AWAY_DAYS * 24 * 3600 * 1000);
    sqlite3_bind_text(q, 4, have_hw ? hw.serial : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 6, hw_id);
    sqlite3_bind_int64(q, 7, have_hw && hw.disk_bytes > 0 ? hw.disk_bytes : 0);
    sqlite3_bind_text(q, 8, have_hw ? hw.model : "", -1, SQLITE_STATIC);
    typedef struct { int64_t id; int here; } maybe_t;
    maybe_t *maybe = NULL;
    int nm = 0, cap = 0;
    while (bd_row(cat, q)) {
        const char *last = (const char *)sqlite3_column_text(q, 1);
        int named = sqlite3_column_int(q, 2), sized = sqlite3_column_int(q, 3), away = sqlite3_column_int(q, 4);
        int here = last && *last && same_root(last, root);
        if (!(here || (named && sized) || (away && (named || sized)))) continue;
        if (nm == cap) {
            maybe_t *more = realloc(maybe, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*maybe));
            if (!more) break;
            maybe = more;
        }
        maybe[nm].id = sqlite3_column_int64(q, 0);
        maybe[nm++].here = here;
    }
    sqlite3_finalize(q);
    /* Read after the query: bd_media_find_any runs queries of its own. The
     * one last seen here first. A drive whose ID file reads anywhere else
     * is there, not wiped. */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < nm && n < max; i++) {
            if (maybe[i].here != !pass) continue;
            char *at = bd_media_find_any(cat, maybe[i].id, root);
            if (!at) ids[n++] = maybe[i].id;
            free(at);
        }
    free(maybe);
    return n;
}

static bd_status match_hardware(bd_catalog *cat, const char *root, int64_t *media_id);
static bd_status match_wiped(bd_catalog *cat, const char *root, int64_t *media_id);

bd_status bd_media_match_disk(bd_catalog *cat, const char *root, int64_t *media_id)
{
    *media_id = 0;
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file mf;
    int known = bd_media_file_read(path, &mf) == 0;
    free(path);
    if (known) return bd_fail(cat, BD_ERR_EXISTS, "%s is already set up for this catalog", root);
    if (bd_root_locked(root)) return fail_locked(cat, root);
    bd_status s = fail_renamed(cat, root); /* its folder renamed: not wiped */
    if (s != BD_OK) return s;
    s = match_hardware(cat, root, media_id);
    return s == BD_ERR_NOT_FOUND ? match_wiped(cat, root, media_id) : s;
}

/* The known drive, not plugged in, whose model, serial number and size the
 * disk at root has. */
static bd_status match_hardware(bd_catalog *cat, const char *root, int64_t *media_id)
{
    bd_drive_hw hw;
    int rc = bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_read(root, &hw);
    if (rc != 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s says nothing about itself", root);
    sqlite3_stmt *q;
    /* Not when the serial number is known to be shared: some USB adapters
     * give every disk in them the same one, so a new disk of the same size
     * would match. */
    if (sqlite3_prepare_v2(cat->db,
                           "WITH h(model, serial, disk_bytes) AS (SELECT ?1, ?2, ?3)"
                           " SELECT m.id FROM media m, h WHERE m.kind='drive' AND m.retired_ms IS NULL"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " AND " BD_SQL_HW_KEY("h") "=" BD_SQL_DISK("m.id") " AND NOT " SERIAL_SHARED("h.serial", "h.model", "h.disk_bytes") " ORDER BY m.id LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "compare the disk");
    sqlite3_bind_text(q, 1, hw.model, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, hw.serial, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, hw.disk_bytes > 0 ? hw.disk_bytes : 0);
    if (sqlite3_step(q) == SQLITE_ROW) *media_id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return *media_id ? BD_OK : bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s is not one of your drives", root);
}

/* The disk at root, which holds nothing of this database, against drive
 * media_id, last seen there: 2 it is that drive's disk (its serial number,
 * its partition table's ID or its volume's serial number, with its size),
 * so the drive was wiped; 1 nothing tells it from it, so it may be; 0 it
 * says it is another disk, or it is the volume of another drive. */
static int wiped_disk_is(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    hw_reader(root, &hw);
    sqlite3_stmt *q;
    int r = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT h.serial, h.disk_bytes, h.volume_serial, h.disk_id,"
                           " " SERIAL_SHARED("?2", "?3", "?4") ","
                           " EXISTS(SELECT 1 FROM media_hardware o WHERE o.media_id<>?1 AND ?5<>'' AND"
                           "  upper(trim(COALESCE(o.volume_serial,'')))=upper(trim(?5)) AND COALESCE(o.disk_bytes,0)=COALESCE(?4,0))"
                           " FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id WHERE m.id=?1",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_text(q, 2, hw.serial, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 3, hw.model, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 4, hw.disk_bytes > 0 ? hw.disk_bytes : 0);
    sqlite3_bind_text(q, 5, hw.volume_serial, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *serial = (const char *)sqlite3_column_text(q, 0), *vol = (const char *)sqlite3_column_text(q, 2);
        const char *id = (const char *)sqlite3_column_text(q, 3);
        int64_t bytes = sqlite3_column_type(q, 1) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 1);
        int shared = sqlite3_column_int(q, 4), another = sqlite3_column_int(q, 5);
        int was = serial && serial_tells(serial), now = serial_tells(hw.serial);
        int sized = bytes > 0 && hw.disk_bytes > 0;
        int vol_same = vol && strlen(vol) >= 4 && strspn(vol, "0-") != strlen(vol) && same_text_nocase(vol, hw.volume_serial);
        if (another || (sized && bytes != hw.disk_bytes)) r = 0;
        /* A drive in a virtual disk file, whose disk is the one that holds
         * the file: another such file shows the same disk. */
        else if (was && now) r = same_serial(serial, hw.serial) ? ((shared || hw.virtual_file) && !vol_same ? 1 : 2) : 0;
        else if (id && *id && hw.disk_id[0]) r = strcmp(id, hw.disk_id) == 0 ? 2 : 0;
        /* A disk that says a serial number where the drive's said none. */
        else if (now) r = 0;
        else r = vol_same && sized ? 2 : 1;
    }
    sqlite3_finalize(q);
    return r;
}

/* The known drive, not plugged in, whose disk is at root as its partition
 * table's or volume's own number says, where the disk's model and serial
 * number say too little: as bd_media_note_wiped finds it, so that a disk
 * said to be a wiped drive is never "not one of your drives" too. Only one
 * found wiped, or last seen at root: another partition of a drive's disk has
 * the same number and is no wiped drive. */
static bd_status match_wiped(bd_catalog *cat, const char *root, int64_t *media_id)
{
    int64_t ids[64];
    int n = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root, EXISTS(SELECT 1 FROM media_suspect s WHERE s.media_id=m.id AND s.why=4)"
                           " FROM media m WHERE m.kind='drive' AND m.secondary=0 AND m.retired_ms IS NULL"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " ORDER BY 3 DESC, COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "compare the disk");
    while (n < 64 && bd_row(cat, q)) {
        const char *last = (const char *)sqlite3_column_text(q, 1);
        if (sqlite3_column_int(q, 2) || (last && *last && same_root(last, root))) ids[n++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n && !*media_id; i++) {
        if (wiped_disk_is(cat, ids[i], root) != 2) continue;
        char *at = bd_media_find_any(cat, ids[i], root);
        if (!at) *media_id = ids[i];
        free(at);
    }
    return *media_id ? BD_OK : bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s is not one of your drives", root);
}

/* The drives not plugged in, in the folder each was last seen at. */
void bd_media_note_wiped(bd_catalog *cat)
{
    if (!cat || !cat->db) return;
    /* A look, as at what is plugged in: no change that needs a save of its
     * own, unless a drive is found wiped now. */
    int64_t before = cat->changes;
    int found = 0;
    if (bd_exec(cat, "DELETE FROM temp.maybe_wiped") != 0) return;
    typedef struct { int64_t id; char *root; } away_t;
    away_t *a = NULL;
    int n = 0, cap = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root FROM media m WHERE m.kind='drive' AND m.secondary=0 AND m.retired_ms IS NULL"
                           " AND m.last_root<>'' AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " AND NOT EXISTS(SELECT 1 FROM media_suspect s WHERE s.media_id=m.id AND s.why=4)"
                           /* Another drive of yours is plugged in there. */
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.root=m.last_root)"
                           " ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        if (n == cap) {
            away_t *more = realloc(a, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*a));
            if (!more) break;
            a = more;
        }
        a[n].id = sqlite3_column_int64(q, 0);
        a[n].root = bd_strdup((const char *)sqlite3_column_text(q, 1));
        if (a[n].root) n++;
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        const char *root = a[i].root;
        bd_stat_t st;
        int64_t here = 0;
        char renamed[512];
        /* Its folder with no ID file is a drive whose ID file went, not a
         * wiped one: its copies are most likely there. */
        char *dir = bd_media_catalog_dir(cat, root);
        bd_stat_t ds;
        int ours = !dir || bd_stat(dir, &ds) == 0;
        free(dir);
        if (!ours && bd_stat(root, &st) == 0 && st.is_dir && !bd_root_locked(root) && bd_media_at(cat, root, &here) == 0 &&
            !bd_media_renamed_folder(cat, root, renamed, sizeof(renamed))) {
            int is = wiped_disk_is(cat, a[i].id, root);
            char *at = is ? bd_media_find_any(cat, a[i].id, root) : NULL;
            if (is == 2 && !at) {
                found |= note_suspect(cat, a[i].id, 4, root, NULL);
            } else if (is == 1 && !at) {
                sqlite3_stmt *u;
                if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.maybe_wiped(media_id) VALUES(?)", -1, &u, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(u, 1, a[i].id);
                    sqlite3_step(u);
                    sqlite3_finalize(u);
                }
            }
            free(at);
        }
        free(a[i].root);
    }
    free(a);
    if (!found) bd_catalog_noted(cat, before);
}

static int media_there(bd_catalog *cat, int64_t media_id);

/* What is at root, where the drive was until now. */
static bd_drive_now drive_now(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *q;
    int wiped = 0, maybe = 0, main_drive = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT EXISTS(SELECT 1 FROM media_suspect s WHERE s.media_id=?1 AND s.why=4),"
                           " EXISTS(SELECT 1 FROM temp.maybe_wiped w WHERE w.media_id=?1),"
                           " EXISTS(SELECT 1 FROM media m WHERE m.id=?1 AND m.secondary=0)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            wiped = sqlite3_column_int(q, 0);
            maybe = sqlite3_column_int(q, 1);
            main_drive = sqlite3_column_int(q, 2);
        }
        sqlite3_finalize(q);
    }
    if (wiped) return BD_DRIVE_WIPED;
    if (maybe) return BD_DRIVE_MAYBE_WIPED;
    if (!main_drive || !root || bd_root_locked(root)) return BD_DRIVE_AWAY;
    char *dir = bd_media_catalog_dir(cat, root);
    bd_stat_t st;
    int folder = dir && bd_stat(dir, &st) == 0 && st.is_dir;
    free(dir);
    /* With another drive's ID file in it, it is that drive's folder. */
    return folder && bd_media_at(cat, root, NULL) != 1 ? BD_DRIVE_NO_ID : BD_DRIVE_AWAY;
}

static char *last_root_of(bd_catalog *cat, int64_t media_id)
{
    char *root = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT last_root FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return NULL;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0)) root = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return root;
}

bd_drive_now bd_media_look(bd_catalog *cat, int64_t media_id)
{
    if (!cat || !cat->db) return BD_DRIVE_AWAY;
    if (media_there(cat, media_id)) return BD_DRIVE_THERE;
    char *root = bd_connected_root(cat, media_id);
    if (root) {
        bd_media_disconnect(cat, media_id);
        bd_media_note_wiped(cat);
    } else
        root = last_root_of(cat, media_id);
    bd_drive_now now = drive_now(cat, media_id, root);
    free(root);
    return now;
}

int bd_media_look_all(bd_catalog *cat)
{
    if (!cat || !cat->db) return 0;
    int64_t *ids = NULL;
    int n = 0, cap = 0, gone = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT media_id FROM temp.connected ORDER BY media_id", -1, &q, NULL) != SQLITE_OK) return 0;
    while (bd_row(cat, q)) {
        if (n == cap) {
            int64_t *more = realloc(ids, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*ids));
            if (!more) break;
            ids = more;
        }
        ids[n++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++)
        if (!media_there(cat, ids[i])) {
            bd_media_disconnect(cat, ids[i]);
            gone++;
        }
    free(ids);
    if (gone) bd_media_note_wiped(cat);
    return gone;
}

char *bd_media_label_of(bd_catalog *cat, int64_t media_id)
{
    char *label = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT label FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0)) label = bd_strdup((const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    return label ? label : bd_strdup("?");
}

bd_status bd_fail_drive_gone(bd_catalog *cat, int64_t media_id, const char *away, bd_drive_now *now_out)
{
    char *label = bd_media_label_of(cat, media_id), *at = last_root_of(cat, media_id);
    if (!at) at = bd_strdup("");
    if (!label || !at) {
        free(label);
        free(at);
        return BD_ERR_DRIVE_GONE;
    }
    bd_drive_now now = bd_media_look(cat, media_id);
    /* There again by now: it was away as the job asked. */
    if (now == BD_DRIVE_THERE) now = BD_DRIVE_AWAY;
    if (now_out) *now_out = now;
    bd_status s;
    switch (now) {
    case BD_DRIVE_WIPED:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "\"%s\" looks wiped: its disk is there, but without its BRODALF folder, so its copies do not count. Set it up "
                    "again, then back up to it",
                    label);
        break;
    case BD_DRIVE_MAYBE_WIPED:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "the disk at %s, where \"%s\" was, is there without its BRODALF folder: if it was formatted or emptied, set it "
                    "up again, then back up to it",
                    at, label);
        break;
    case BD_DRIVE_NO_ID:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "\"%s\" is there, but its drive ID file (BRODALF.media) is gone or damaged, so nothing was done with it. Set it up "
                    "again: its copies can stay",
                    label);
        break;
    default: s = bd_fail(cat, BD_ERR_DRIVE_GONE, away, label); break;
    }
    free(at);
    free(label);
    return s;
}

typedef struct { int64_t rev[64]; int n; } revs_seen;

static int revs_cb(void *ctx, const bd_catalog_copy_info *info)
{
    revs_seen *r = ctx;
    if (r->n < 64) r->rev[r->n++] = info->revision;
    return r->n >= 64;
}

static int revs_hold(const revs_seen *r, int64_t rev)
{
    for (int i = 0; rev > 0 && i < r->n; i++)
        if (r->rev[i] == rev) return 1;
    return 0;
}

/* The name of a backup root whose folder is on the disk hw was read from
 * now, while the drive media_id was on another; 0 when there is none. */
static int root_on_disk(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, char *name, size_t cap)
{
    if (!hw->disk_now[0]) return 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT s.name, s.path FROM sources s WHERE s.active<>0 AND s.path IS NOT NULL AND NOT EXISTS("
                           "SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=?1 AND sd.source_id=s.id) ORDER BY s.id",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    int found = 0;
    while (!found && bd_row(cat, q)) {
        bd_drive_hw rh;
        hw_reader((const char *)sqlite3_column_text(q, 1), &rh);
        if (!rh.disk_now[0] || !same_disk_now(rh.disk_now, hw->disk_now)) continue;
        found = 1;
        snprintf(name, cap, "%s", (const char *)sqlite3_column_text(q, 0));
    }
    sqlite3_finalize(q);
    return found;
}

int bd_media_setup_again_check(bd_catalog *cat, int64_t media_id, const char *root, int wiped, char *why, size_t cap)
{
    if (cap) why[0] = '\0';
    sqlite3_stmt *q;
    char label[256] = "", last[4096] = "", was_model[128] = "", was_serial[128] = "", was_vol[64] = "";
    int64_t was_bytes = -1, own_rev = 0, was_total = 0;
    int disk_known = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.label, m.last_root, h.model, h.serial, h.disk_bytes, h.volume_serial,"
                           " (SELECT revision FROM media_catalog mc WHERE mc.media_id=m.id), COALESCE(m.total_bytes,0),"
                           " h.media_id IS NOT NULL FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id WHERE m.id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        snprintf(label, sizeof(label), "%s", (const char *)sqlite3_column_text(q, 0));
        if (sqlite3_column_text(q, 1)) snprintf(last, sizeof(last), "%s", (const char *)sqlite3_column_text(q, 1));
        if (sqlite3_column_text(q, 2)) snprintf(was_model, sizeof(was_model), "%s", (const char *)sqlite3_column_text(q, 2));
        if (sqlite3_column_text(q, 3)) snprintf(was_serial, sizeof(was_serial), "%s", (const char *)sqlite3_column_text(q, 3));
        if (sqlite3_column_type(q, 4) != SQLITE_NULL) was_bytes = sqlite3_column_int64(q, 4);
        if (sqlite3_column_text(q, 5)) snprintf(was_vol, sizeof(was_vol), "%s", (const char *)sqlite3_column_text(q, 5));
        own_rev = sqlite3_column_int64(q, 6);
        was_total = sqlite3_column_int64(q, 7);
        disk_known = sqlite3_column_int(q, 8);
    }
    sqlite3_finalize(q);
    bd_drive_hw hw;
    hw_reader(root, &hw);
    /* The disk itself says it is another one: its serial number, or its
     * size, is not the drive's as last read. */
    if (serial_tells(was_serial) && serial_tells(hw.serial) && !same_serial(was_serial, hw.serial)) {
        snprintf(why, cap, "the disk at %s says serial number %s, and \"%s\" was on a disk with serial number %s%s%s", root, hw.serial,
                 label, was_serial, was_model[0] ? ", " : "", was_model);
        return 2;
    }
    if (was_bytes > 0 && hw.disk_bytes > 0 && was_bytes != hw.disk_bytes) {
        char now_s[32], was_s[32];
        bd_size_text(hw.disk_bytes, now_s, sizeof(now_s));
        bd_size_text(was_bytes, was_s, sizeof(was_s));
        snprintf(why, cap, "the disk at %s holds %s (%lld bytes), and \"%s\" was on a disk of %s (%lld bytes)", root, now_s,
                 (long long)hw.disk_bytes, label, was_s, (long long)was_bytes);
        return 2;
    }
    /* A disk that says nothing to compare, as the empty folder a drive was
     * mounted at does while it is not: on the files' own disk, or a volume
     * of quite another size (critique 0.26.0, 35). Which disk the drive was
     * on is not known after a power cut in the middle of setting it up
     * again: that is no other disk. */
    int told = (serial_tells(was_serial) && serial_tells(hw.serial)) || (was_bytes > 0 && hw.disk_bytes > 0);
    char on_root[256];
    if (!told && disk_known && root_on_disk(cat, media_id, &hw, on_root, sizeof(on_root))) {
        snprintf(why, cap, "%s is on the same disk as your files in \"%s\", and \"%s\" was not: the drive itself is most likely "
                           "not mounted there now", root, on_root, label);
        return 2;
    }
    int64_t now_total = 0, now_free = 0;
    if (!told && was_total > 0 && bd_disk_space(root, &now_total, &now_free) == 0 && now_total > 0 &&
        (now_total / 2 > was_total || was_total / 2 > now_total)) {
        char now_s[32], was_s[32];
        bd_size_text(now_total, now_s, sizeof(now_s));
        bd_size_text(was_total, was_s, sizeof(was_s));
        snprintf(why, cap, "the volume at %s holds %s, and that of \"%s\" held %s: the drive itself is most likely not mounted "
                           "there now", root, now_s, label, was_s);
        return 2;
    }
    /* With its copies still on it, its volume is the one it was. */
    if (!wiped && was_vol[0] && hw.volume_serial[0] && !same_text_nocase(was_vol, hw.volume_serial)) {
        snprintf(why, cap, "the volume at %s has serial number %s, and that of \"%s\" had %s", root, hw.volume_serial, label, was_vol);
        return 2;
    }
    /* The disk of another drive of this database: its serial number and
     * volume, or (for the copies still on it) the copy of the database last
     * put on that drive and not this one's. */
    revs_seen rs;
    memset(&rs, 0, sizeof(rs));
    if (!wiped) {
        char *dir = bd_media_catalog_dir(cat, root);
        if (dir) bd_find_catalog_revisions(dir, revs_cb, &rs);
        free(dir);
    }
    int soft = 0;
    char other[300] = "";
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.label, m.last_root, m.uuid, h.model, h.serial, h.disk_bytes, h.volume_serial,"
                           " (SELECT revision FROM media_catalog mc WHERE mc.media_id=m.id)"
                           " FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id"
                           " WHERE m.kind='drive' AND m.secondary=0 AND m.retired_ms IS NULL AND m.id<>? ORDER BY m.id",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        while (bd_row(cat, q)) {
            const char *ol = (const char *)sqlite3_column_text(q, 1), *oroot = (const char *)sqlite3_column_text(q, 2);
            const char *ouuid = (const char *)sqlite3_column_text(q, 3), *oserial = (const char *)sqlite3_column_text(q, 5);
            const char *ovol = (const char *)sqlite3_column_text(q, 7);
            int64_t obytes = sqlite3_column_type(q, 6) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 6);
            /* Plugged in somewhere else now: this disk is not that one. */
            if (oroot && !same_root(oroot, root) && holds_media_id(cat, oroot, ouuid)) continue;
            int vol_same = ovol && *ovol && hw.volume_serial[0] && same_text_nocase(ovol, hw.volume_serial);
            int disk_same = serial_tells(oserial) && serial_tells(hw.serial)
                                ? same_serial(oserial, hw.serial)
                                : !serial_tells(oserial) && !serial_tells(hw.serial) && (obytes <= 0 || hw.disk_bytes <= 0 || obytes == hw.disk_bytes);
            if (vol_same && disk_same) {
                snprintf(why, cap, "the disk at %s is the one \"%s\" was last read on (the same disk and volume serial numbers)", root, ol);
                sqlite3_finalize(q);
                return 2;
            }
            int64_t orev = sqlite3_column_int64(q, 8);
            if (!wiped && revs_hold(&rs, orev) && !revs_hold(&rs, own_rev)) {
                snprintf(why, cap, "the newest copy of the database on the disk at %s is the one put on the drive \"%s\" (revision %lld), "
                                   "not the one put on \"%s\": it is most likely \"%s\"", root, ol, (long long)orev, label, ol);
                sqlite3_finalize(q);
                return 2;
            }
            if (!other[0] && oroot && same_root(oroot, root)) snprintf(other, sizeof(other), "%s", ol);
        }
        sqlite3_finalize(q);
    }
    /* Only its place: said, as it may be the drive at another letter or
     * mount folder. */
    if (last[0] && !same_root(last, root)) {
        snprintf(why, cap, "\"%s\" was last seen at %s", label, last);
        soft = 1;
    }
    if (other[0]) {
        size_t n = strlen(why);
        snprintf(why + n, cap - n, "%sthe drive \"%s\" was last seen at %s", n ? "; " : "", other, root);
        soft = 1;
    }
    return soft;
}

int64_t bd_media_same_disk(bd_catalog *cat, const char *root, char *label, size_t cap)
{
    if (label && cap) label[0] = '\0';
    bd_drive_hw hw;
    int rc = hw_reader(root, &hw);
    if (rc != 0 && !hw.disk_now[0]) return 0;
    /* A disk that says no serial number: a drive plugged in now on the same
     * disk, or none that only shares its volume serial (critique 0.23.0,
     * U104, U223). */
    char tag[128];
    int64_t same_id = 0;
    disk_tag_now(cat, 0, root, &hw, tag, sizeof(tag), &same_id);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH h(model, serial, disk_bytes, volume_serial, disk_tag) AS (SELECT ?1, ?2, ?3, ?4, ?5)"
                           " SELECT m.id, m.label FROM media m, h WHERE m.kind='drive' AND m.retired_ms IS NULL AND m.secondary=0"
                           " AND " BD_SQL_VOL_KEY("h") " IS NOT NULL AND " BD_SQL_VOL_KEY("h") "=" BD_SQL_DISK("m.id")
                           " ORDER BY m.id LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(q, 1, hw.model, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, hw.serial, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, hw.disk_bytes > 0 ? hw.disk_bytes : 0);
    sqlite3_bind_text(q, 4, hw.volume_serial, -1, SQLITE_STATIC);
    if (tag[0]) sqlite3_bind_text(q, 5, tag, -1, SQLITE_STATIC);
    else sqlite3_bind_null(q, 5);
    int64_t id = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        id = sqlite3_column_int64(q, 0);
        if (label && cap) snprintf(label, cap, "%s", sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : "");
    }
    sqlite3_finalize(q);
    /* A disk with no serial number and no partition table ID: nothing is
     * recorded of the drive on it yet, but it is plugged in now, on this
     * disk (critique 0.26.0, 76). */
    if (!id && same_id &&
        sqlite3_prepare_v2(cat->db, "SELECT label FROM media WHERE id=? AND secondary=0", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, same_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            id = same_id;
            if (label && cap) snprintf(label, cap, "%s", (const char *)sqlite3_column_text(q, 0));
        }
        sqlite3_finalize(q);
    }
    return id;
}

int bd_media_locked(bd_catalog *cat, const char *root, int64_t *media_id)
{
    if (media_id) *media_id = 0;
    if (!bd_root_locked(root)) return 0;
    if (!media_id) return 1;
    /* Its hardware can still be read... */
    char err[sizeof(cat->err)];
    snprintf(err, sizeof(err), "%s", cat->err);
    if (match_hardware(cat, root, media_id) != BD_OK) *media_id = 0;
    snprintf(cat->err, sizeof(cat->err), "%s", err);
    if (*media_id) return 1;
    /* ...else the drive last plugged in there. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root FROM media m WHERE m.kind='drive' AND m.retired_ms IS NULL"
                           " AND m.last_root IS NOT NULL AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " ORDER BY COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return 1;
    while (!*media_id && bd_row(cat, q))
        if (same_root((const char *)sqlite3_column_text(q, 1), root)) *media_id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return 1;
}

/* Refused: the disk at root is locked by BitLocker. */
/* An ID file for this catalog that is there but does not read
 * (bd_media_file_state's -1, -2 or -3). Nothing is changed. */
static bd_status fail_id_file(bd_catalog *cat, const char *root, int state)
{
    if (state == -3)
        return bd_fail(cat, BD_ERR_FORMAT,
                       "a folder or a link has the name of the drive ID file on %s (BRODALF/<catalog id>/" BD_MEDIA_FILE
                       "), so it cannot be told which drive this is. To set the disk up again, it is first moved aside as "
                       BD_MEDIA_FILE ".damaged (kept, never deleted), once you say so",
                       root);
    if (state == -1)
        return bd_fail(cat, BD_ERR_FORMAT,
                       "the drive ID file on %s is damaged (cut short as it was written, or spoiled), so it cannot be told "
                       "which drive this is. To set the disk up again, the damaged file is first moved aside as "
                       BD_MEDIA_FILE ".damaged (kept, never deleted), once you say so",
                       root);
    return bd_fail(cat, BD_ERR_IO,
                   "the drive ID file on %s is there but cannot be read (no access, or the disk does not answer); "
                   "nothing was changed",
                   root);
}

int bd_media_id_damaged(bd_catalog *cat, const char *root)
{
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return -1;
    bd_media_file mf;
    int state = bd_media_file_state(path, &mf);
    free(path);
    return state == -1 || state == -3 ? 1 : state == 0 ? 0 : -1;
}

int bd_media_id_old(bd_catalog *cat, const char *root)
{
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return 0;
    bd_media_file mf;
    int old = bd_media_file_state(path, &mf) == 0 && same_text_nocase(mf.catalog_uuid, cat->uuid) && id_file_stale(cat, &mf, NULL);
    free(path);
    return old;
}

int bd_media_at(bd_catalog *cat, const char *root, int64_t *media_id)
{
    if (media_id) *media_id = 0;
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return -1;
    bd_media_file mf;
    int state = bd_media_file_state(path, &mf);
    free(path);
    if (state == 1) return 0;
    if (state != 0) return -1;
    if (media_id) *media_id = bd_media_id_for_uuid(cat, mf.media_uuid);
    return 1;
}

/* The ID file at path moved to a name of its own, path.<what> or
 * path.<what>-2 and on, never over a file, by a rename that lasts (the
 * folder written out with it). The new name (free it), or NULL. */
static char *id_file_aside(const char *path, const char *what)
{
    for (int k = 1; k < 100; k++) {
        char *aside = k == 1 ? bd_sprintf("%s.%s", path, what) : bd_sprintf("%s.%s-%d", path, what, k);
        if (!aside) return NULL;
        bd_stat_t st;
        /* Moved, also when the disk did not confirm it (-2): the new ID
         * file's own rename into that folder makes it last, and if a power
         * cut undoes it the old file is simply there again. */
        if (bd_stat_ex(aside, &st) == 1 && bd_rename_noreplace(path, aside) != -1) return aside;
        int taken = bd_stat_ex(aside, &st) == 0;
        free(aside);
        if (!taken) return NULL;
    }
    return NULL;
}

bd_status bd_media_id_set_aside(bd_catalog *cat, const char *root, char **aside_out)
{
    if (aside_out) *aside_out = NULL;
    if (bd_root_locked(root)) return fail_locked(cat, root);
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file mf;
    int state = bd_media_file_state(path, &mf);
    if (state != -1 && state != -3) {
        free(path);
        if (state == 0) return bd_fail(cat, BD_ERR_INVALID, "the drive ID file on %s reads: it is left as it is", root);
        if (state == 1) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s has no drive ID file for this catalog", root);
        return fail_id_file(cat, root, state);
    }
    /* Kept, to look at or send in. */
    char *aside = id_file_aside(path, "damaged");
    if (aside) {
        free(path);
        if (aside_out) *aside_out = aside;
        else free(aside);
        return BD_OK;
    }
    free(path);
    return bd_fail(cat, BD_ERR_IO, "cannot move the damaged drive ID file on %s aside; nothing was changed", root);
}

static bd_status fail_locked(bd_catalog *cat, const char *root)
{
    int64_t id = 0;
    char label[256] = "";
    bd_media_locked(cat, root, &id);
    sqlite3_stmt *q;
    if (id && sqlite3_prepare_v2(cat->db, "SELECT label FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, id);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
            snprintf(label, sizeof(label), "%s", (const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    if (label[0])
        return bd_fail(cat, BD_ERR_NOT_FOUND, "\"%s\" (at %s) is locked by BitLocker: unlock it in Explorer, then try again", label, root);
    return bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s is locked by BitLocker: unlock it in Explorer, then try again", root);
}

int64_t bd_biggest_drive(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t big = -1;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), MIN(COALESCE(total_bytes,0)), MAX(total_bytes) FROM media"
                           " WHERE kind='drive' AND retired_ms IS NULL AND secondary=0",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int64(q, 0) > 0 && sqlite3_column_int64(q, 1) > 0)
        big = sqlite3_column_int64(q, 2);
    sqlite3_finalize(q);
    return big;
}

int64_t bd_media_copies_present(bd_catalog *cat, int64_t media_id, const char *root, int sample, int64_t *looked)
{
    if (looked) *looked = 0;
    char *dir = bd_media_catalog_dir(cat, root);
    if (!dir) return 0;
    sqlite3_stmt *q;
    int64_t found = 0, n = 0;
    /* Spread over what it holds: the oldest and the newest first. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT path_on_media FROM (SELECT path_on_media, id FROM copies WHERE media_id=?1 AND state<>'missing'"
                           " ORDER BY id LIMIT ?2) UNION SELECT path_on_media FROM (SELECT path_on_media FROM copies"
                           " WHERE media_id=?1 AND state<>'missing' ORDER BY id DESC LIMIT ?2)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int(q, 2, sample > 1 ? sample / 2 : 1);
        while (bd_row(cat, q)) {
            char *p = bd_path_join(dir, (const char *)sqlite3_column_text(q, 0));
            bd_stat_t st;
            n++;
            if (p && bd_stat(p, &st) == 0 && st.is_file) found++;
            free(p);
        }
        sqlite3_finalize(q);
    }
    free(dir);
    if (looked) *looked = n;
    return found;
}

char *bd_media_find_any(bd_catalog *cat, int64_t media_id, const char *except_root);

/* One drive, one disk: its ID file read at another place (plugged in
 * there now, as far as can be seen from this process too) says the disk at
 * root is another one; nothing is changed (critique 0.23.0, U01, U02). */
static bd_status refuse_elsewhere(bd_catalog *cat, int64_t media_id, const char *label, const char *root)
{
    char *at = bd_media_find_any(cat, media_id, root);
    if (!at) return BD_OK;
    bd_fail(cat, BD_ERR_EXISTS,
            "\"%s\" is plugged in at %s, with its drive ID file, so the disk at %s is another one; nothing was changed", label,
            at, root);
    free(at);
    return BD_ERR_EXISTS;
}

bd_status bd_media_erased(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, label, encrypted, secondary, COALESCE(hide_names,0) FROM media WHERE id=? AND kind='drive'",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive");
    sqlite3_bind_int64(q, 1, media_id);
    bd_media_file mf;
    memset(&mf, 0, sizeof(mf));
    int found = sqlite3_step(q) == SQLITE_ROW;
    if (found) {
        snprintf(mf.media_uuid, sizeof(mf.media_uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        snprintf(mf.label, sizeof(mf.label), "%s", (const char *)sqlite3_column_text(q, 1));
        mf.encrypted = sqlite3_column_int(q, 2) != 0;
        mf.secondary = sqlite3_column_int(q, 3) != 0;
        mf.hide_names = sqlite3_column_int(q, 4) != 0;
    }
    sqlite3_finalize(q);
    if (!found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    /* Locked is not wiped: what is on it cannot be read, so nothing is marked. */
    if (bd_root_locked(root)) return fail_locked(cat, root);
    snprintf(mf.catalog_uuid, sizeof(mf.catalog_uuid), "%s", cat->uuid);
    bd_stat_t st;
    if (bd_stat(root, &st) != 0 || !st.is_dir) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not a drive or folder", root);
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file old;
    int state = bd_media_file_state(path, &old);
    if (state == 0) {
        free(path);
        return bd_fail(cat, BD_ERR_EXISTS, "%s is already set up for this catalog as \"%s\"", root, old.label);
    }
    if (state != 1) {
        free(path);
        return fail_id_file(cat, root, state);
    }
    /* Not when its copies are there under a renamed folder (U161). */
    if (fail_renamed(cat, root) != BD_OK) {
        free(path);
        return BD_ERR_EXISTS;
    }
    /* Not while its ID file reads anywhere else: that disk is the drive,
     * with its copies (critique 0.23.0, U01). */
    if (refuse_elsewhere(cat, media_id, mf.label, root) != BD_OK) {
        free(path);
        return BD_ERR_EXISTS;
    }
    /* Nor while its copies are there: it was not wiped, only its ID file
     * went (critique 0.23.0, U225). */
    int64_t looked = 0, there = bd_media_copies_present(cat, media_id, root, 20, &looked);
    if (there > 0) {
        free(path);
        return bd_fail(cat, BD_ERR_EXISTS,
                       "the disk at %s still holds the copies of \"%s\" (%lld of the %lld looked for are there), so it was not "
                       "wiped; nothing was changed. Set it up again as that drive with its copies still on it instead",
                       root, mf.label, (long long)there, (long long)looked);
    }
    /* Every copy on it is marked missing, and the catalog saved so, before
     * its ID file is written back: a power cut in between leaves a disk not
     * known yet (set up again) whose copies do not count, never the drive
     * known again with copies that count but are gone. */
    sqlite3_stmt *u;
    int64_t now = bd_now_ms();
    if (sqlite3_prepare_v2(cat->db, "UPDATE copies SET state='missing', last_quick_check_ms=?2 WHERE media_id=?1 AND state<>'missing'",
                           -1, &u, NULL) != SQLITE_OK) {
        free(path);
        return bd_fail_db(cat, "mark the copies missing");
    }
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_int64(u, 2, now);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    /* When, so its status says no check since and that those copies went
     * with the wipe, not that a check found them missing (critique
     * 0.21.0, 31). */
    if (rc == SQLITE_DONE &&
        sqlite3_prepare_v2(cat->db, "INSERT INTO jobs(kind, media_id, started_ms, finished_ms, status) VALUES('wiped',?,?,?,'done')",
                           -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_bind_int64(u, 2, now);
        sqlite3_bind_int64(u, 3, now);
        rc = sqlite3_step(u);
        sqlite3_finalize(u);
    }
    if (rc != SQLITE_DONE) {
        free(path);
        return bd_fail_db(cat, "mark the copies missing");
    }
    /* Nothing recorded on it counts that a backup has not put there again,
     * nor are the copies of the database it held there now (critique
     * 0.23.0, U16), nor is the old disk's reading: the disk as it is now is
     * read below, not compared with the one it was (U153). */
    clear_suspect(cat, media_id);
    if (rc == SQLITE_DONE &&
        sqlite3_prepare_v2(cat->db, "DELETE FROM media_catalog WHERE media_id=?1", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM media_hardware WHERE media_id=?1", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    /* Test data that waited went with the wipe: the test is forgotten, as
     * when its data is found gone (full pass 0.23.0, U123). So did the
     * files with no record in copies. */
    {
        char sql[400];
        snprintf(sql, sizeof(sql),
                 "UPDATE media_test SET seed=NULL, file_bytes=NULL, written_bytes=NULL, written_ms=NULL, free_bytes=NULL"
                 " WHERE media_id=%lld; DELETE FROM media_test WHERE media_id=%lld AND result IS NULL;"
                 " DELETE FROM plain_left WHERE media_id=%lld; DELETE FROM forgotten_copies WHERE media_id=%lld;",
                 (long long)media_id, (long long)media_id, (long long)media_id, (long long)media_id);
        bd_exec(cat, sql);
    }
    /* An ID file of the drive written before now is an old one from now
     * on: on the disk it was before, never taken for it (critique 0.25.0,
     * 3). */
    note_setup_again(cat, media_id, &mf);
    bd_status s = bd_catalog_save(cat);
    if (s != BD_OK) {
        char why[sizeof(cat->err)];
        snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
        free(path);
        return bd_fail(cat, s, "%s, so the drive ID file was not written back on %s: %s", bd_save_failed_words(s), root, why);
    }
    char *dir = bd_media_catalog_dir(cat, root);
    int made = dir && bd_mkdirs(dir) == 0;
    free(dir);
    /* Never replaces a file: an ID file that is there already stops it. */
    int wrote = made ? bd_media_file_write(path, &mf) : -1;
    if (wrote != 0) {
        free(path);
        if (wrote == -2)
            return bd_fail(cat, BD_ERR_IO,
                           "the disk at %s did not confirm that its drive ID file lasts; its copies stay marked missing, and "
                           "once it is plugged in again it is known as \"%s\"",
                           root, mf.label);
        return bd_fail(cat, BD_ERR_IO, "cannot write the drive ID file on %s; its copies stay marked missing", root);
    }
    free(path);
    s = bd_media_record_connected(cat, media_id, root);
    if (s == BD_OK) read_hardware(cat, media_id, root, NULL, NULL);
    return s;
}

bd_status bd_media_id_rewrite(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, label, encrypted, secondary, COALESCE(hide_names,0) FROM media WHERE id=? AND kind='drive'",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive");
    sqlite3_bind_int64(q, 1, media_id);
    bd_media_file mf;
    memset(&mf, 0, sizeof(mf));
    int found = sqlite3_step(q) == SQLITE_ROW;
    if (found) {
        snprintf(mf.media_uuid, sizeof(mf.media_uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        snprintf(mf.label, sizeof(mf.label), "%s", (const char *)sqlite3_column_text(q, 1));
        mf.encrypted = sqlite3_column_int(q, 2) != 0;
        mf.secondary = sqlite3_column_int(q, 3) != 0;
        mf.hide_names = sqlite3_column_int(q, 4) != 0;
    }
    sqlite3_finalize(q);
    if (!found) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    if (bd_root_locked(root)) return fail_locked(cat, root);
    snprintf(mf.catalog_uuid, sizeof(mf.catalog_uuid), "%s", cat->uuid);
    bd_stat_t st;
    if (bd_stat(root, &st) != 0 || !st.is_dir) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not a drive or folder", root);
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file old;
    int state = bd_media_file_state(path, &old);
    if (state == 0) {
        free(path);
        return bd_fail(cat, BD_ERR_EXISTS, "%s is already set up for this catalog as \"%s\"", root, old.label);
    }
    if (state != 1) {
        free(path);
        return fail_id_file(cat, root, state);
    }
    /* The copies are on the disk only if this catalog's folder is: without
     * it, the disk is another one, or that drive wiped. */
    char *dir = bd_media_catalog_dir(cat, root);
    if (!dir) {
        free(path);
        return BD_ERR_NOMEM;
    }
    int have_dir = bd_stat(dir, &st) == 0 && st.is_dir;
    free(dir);
    if (!have_dir) {
        free(path);
        return bd_fail(cat, BD_ERR_NOT_FOUND,
                       "%s has no BRODALF folder for this catalog, so it does not hold the copies of \"%s\"; nothing was changed",
                       root, mf.label);
    }
    /* One drive, one disk: plugged in at another place now, with its ID
     * file there, the disk at root is another one (as bd_media_connect
     * tells two disks at once). A disk whose serial number is not the
     * drive's is told after, as when it is plugged in: its copies stop
     * counting until a check of every copy on it. */
    if (refuse_elsewhere(cat, media_id, mf.label, root) != BD_OK) {
        free(path);
        return BD_ERR_EXISTS;
    }
    /* Its copies are there: a few of them, looked for by name (critique
     * 0.23.0, U173). A drive with none recorded has nothing to look for. */
    int64_t looked = 0, there = bd_media_copies_present(cat, media_id, root, 20, &looked);
    if (looked > 0 && there == 0) {
        free(path);
        return bd_fail(cat, BD_ERR_NOT_FOUND,
                       "none of the %lld copies of \"%s\" looked for are on the disk at %s, so it is not that drive; nothing "
                       "was changed",
                       (long long)looked, mf.label, root);
    }
    /* Every copy is due for a read back, and the catalog saved so, before
     * the ID file is written back: a power cut in between leaves the disk
     * not known (as before) with copies due for a read back, never the drive
     * known again with copies counted as read back that were not since. */
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE copies SET last_full_check_ms=NULL WHERE media_id=?1 AND last_full_check_ms IS NOT NULL", -1,
                           &u, NULL) != SQLITE_OK) {
        free(path);
        return bd_fail_db(cat, "mark the copies for a read back");
    }
    sqlite3_bind_int64(u, 1, media_id);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) {
        free(path);
        return bd_fail_db(cat, "mark the copies for a read back");
    }
    note_setup_again(cat, media_id, &mf);
    bd_status s = bd_catalog_save(cat);
    if (s != BD_OK) {
        char why[sizeof(cat->err)];
        snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
        free(path);
        return bd_fail(cat, s, "%s, so the drive ID file was not written back on %s: %s", bd_save_failed_words(s), root, why);
    }
    /* Never replaces a file: an ID file that is there already stops it. */
    int wrote = bd_media_file_write(path, &mf);
    free(path);
    if (wrote == -2)
        return bd_fail(cat, BD_ERR_IO,
                       "the disk at %s did not confirm that its drive ID file lasts; once it is plugged in again it is known as "
                       "\"%s\", and its copies are due for a read back",
                       root, mf.label);
    if (wrote != 0) return bd_fail(cat, BD_ERR_IO, "cannot write the drive ID file on %s; its copies are due for a read back", root);
    s = bd_media_record_connected(cat, media_id, root);
    if (s == BD_OK) read_hardware(cat, media_id, root, NULL, NULL);
    return s;
}

/* The same folder, reached by the same full path. */
static int same_root(const char *a, const char *b)
{
    char *fa = bd_full_path(a), *fb = bd_full_path(b);
    const char *x = fa ? fa : a, *y = fb ? fb : b;
    size_t nx = strlen(x), ny = strlen(y);
    while (nx > 1 && (x[nx - 1] == '/' || x[nx - 1] == '\\')) nx--;
    while (ny > 1 && (y[ny - 1] == '/' || y[ny - 1] == '\\')) ny--;
    int same = nx == ny;
    for (size_t i = 0; same && i < nx; i++) {
        char p = x[i], q = y[i];
        if (p == '\\') p = '/';
        if (q == '\\') q = '/';
#ifdef _WIN32
        if (p >= 'A' && p <= 'Z') p = (char)(p + 32);
        if (q >= 'A' && q <= 'Z') q = (char)(q + 32);
#endif
        same = p == q;
    }
    free(fa);
    free(fb);
    /* One folder by two paths (a link, a second mount): one place, not
     * two disks (critique 0.23.0, U211). */
    if (!same) same = bd_same_folder(a, b) == 1;
    return same;
}

/* 1 if the ID file at root names the drive uuid, and is not an old one
 * (id_file_stale). */
static int holds_media_id(bd_catalog *cat, const char *root, const char *uuid)
{
    char *path = NULL;
    bd_media_file mf;
    int yes = bd_media_file_path(cat, root, &path) == BD_OK && bd_media_file_read(path, &mf) == 0 &&
              same_text_nocase(mf.catalog_uuid, cat->uuid) && same_text_nocase(mf.media_uuid, uuid) && !id_file_stale(cat, &mf, NULL);
    free(path);
    return yes;
}

/* This user's home folder, as recover.c's home_folder reads it. */
static char *home_now(void)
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

char *bd_media_find_elsewhere(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    char uuid[64] = "", label[256] = "", *last = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, label, last_root FROM media WHERE id=? AND kind='drive' AND retired_ms IS NULL", -1, &q,
                           NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 2)) {
        snprintf(uuid, sizeof(uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        snprintf(label, sizeof(label), "%s", (const char *)sqlite3_column_text(q, 1));
        last = bd_strdup((const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    if (!last || !*last) {
        free(last);
        return NULL;
    }
    char *home = home_now(), *found = NULL;
#ifdef _WIN32
    /* Network drive letters too (bd_drive_letters leaves them out). */
    DWORD all = GetLogicalDrives();
    unsigned letters = 0;
    for (int i = 2; i < 26; i++) {
        wchar_t r[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
        UINT t = (all & (1u << i)) ? GetDriveTypeW(r) : DRIVE_NO_ROOT_DIR;
        if (t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_REMOTE || t == DRIVE_RAMDISK) letters |= 1u << i;
    }
    char **cand = bd_root_candidates(last, home, letters, 1);
#else
    char **cand = bd_root_candidates(last, home, 0, 0);
#endif
    for (size_t i = 0; cand && cand[i]; i++) {
        if (!found && !same_root(cand[i], last) && holds_media_id(cat, cand[i], uuid)) found = bd_strdup(cand[i]);
        free(cand[i]);
    }
    free(cand);
    free(home);
    if (found)
        bd_logf(log, log_ctx, "\"%s\" is not at %s, where it was last, but at %s", label, last, found);
    free(last);
    return found;
}

#ifndef _WIN32
#include <dirent.h>

/* The folders under dir (and under those, depth 2): where removable disks
 * are mounted (/media/<user>/<disk>, /run/media/<user>/<disk>, /mnt/<disk>,
 * /Volumes/<disk>). */
static int mounts_add(char ***v, size_t *n, size_t *cap, const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        if (*n + 2 > *cap) {
            size_t c = *cap ? *cap * 2 : 16;
            char **g = realloc(*v, c * sizeof(*g));
            if (!g) break;
            *v = g;
            *cap = c;
        }
        char *sub = bd_sprintf("%s/%s", dir, e->d_name);
        if (!sub) break;
        (*v)[(*n)++] = sub;
        if (depth > 1) mounts_add(v, n, cap, sub, depth - 1);
    }
    closedir(d);
    return 0;
}
#endif

typedef struct { const char *uuid, *top; char name[512]; } renamed_ctx;

/* A folder in BRODALF that holds this database's copies under another name:
 * one whose name holds the database's id anywhere ("<id>.old", "old-<id>",
 * "<id> (1)"), in any case, or whose drive ID file names this database
 * (critique 0.23.0, U161; fix check 0.24.0: not only at the name's start). */
static int renamed_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    renamed_ctx *r = ctx;
    if (strchr(rel, '/') || strchr(rel, '\\') || !st->is_dir) return 0;
    size_t n = strlen(r->uuid), len = strlen(rel);
    int named = 0;
    for (size_t at = 0; !named && at + n <= len; at++) {
        size_t i = 0;
        while (i < n && tolower((unsigned char)rel[at + i]) == tolower((unsigned char)r->uuid[i])) i++;
        named = i == n;
    }
    if (!named) {
        char *id = bd_sprintf("%s/%s/" BD_MEDIA_FILE, r->top, rel);
        bd_media_file mf;
        named = id && bd_media_file_read(id, &mf) == 0 && same_text_nocase(mf.catalog_uuid, r->uuid);
        free(id);
    }
    if (!named) return BD_WALK_SKIP;
    snprintf(r->name, sizeof(r->name), "%s", rel);
    return 1;
}

int bd_media_renamed_folder(bd_catalog *cat, const char *root, char *name, size_t cap)
{
    if (cap) name[0] = '\0';
    renamed_ctx r;
    memset(&r, 0, sizeof(r));
    r.uuid = cat->uuid;
    char *top = bd_path_join(root, "BRODALF");
    if (!top) return 0;
    char *own = bd_path_join(top, cat->uuid);
    bd_stat_t st;
    int have_own = own && bd_stat(own, &st) == 0 && st.is_dir;
    free(own);
    r.top = top;
    if (!have_own) bd_walk(top, renamed_cb, NULL, &r);
    free(top);
    if (!r.name[0]) return 0;
    snprintf(name, cap, "%s", r.name);
    return 1;
}

const char *bd_test_mounts = NULL;

char *bd_media_find_any(bd_catalog *cat, int64_t media_id, const char *except_root)
{
    sqlite3_stmt *q;
    char uuid[64] = "", *last = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, last_root FROM media WHERE id=? AND kind='drive'", -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        snprintf(uuid, sizeof(uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        if (sqlite3_column_text(q, 1)) last = bd_strdup((const char *)sqlite3_column_text(q, 1));
    }
    sqlite3_finalize(q);
    if (!uuid[0]) {
        free(last);
        return NULL;
    }
    char *found = NULL;
    /* Where it was last, then where it may be now. */
    if (last && *last && !(except_root && same_root(last, except_root)) && holds_media_id(cat, last, uuid))
        found = bd_strdup(last);
    char **v = NULL;
    size_t n = 0, cap = 0;
    if (!found) {
        char *home = home_now();
#ifdef _WIN32
        DWORD all = GetLogicalDrives();
        unsigned letters = 0;
        for (int i = 2; i < 26; i++) {
            wchar_t r[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
            UINT t = (all & (1u << i)) ? GetDriveTypeW(r) : DRIVE_NO_ROOT_DIR;
            if (t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_REMOTE || t == DRIVE_RAMDISK) letters |= 1u << i;
        }
        char **cand = last ? bd_root_candidates(last, home, letters, 1) : NULL;
#else
        char **cand = last ? bd_root_candidates(last, home, 0, 0) : NULL;
#endif
        free(home);
        for (size_t i = 0; cand && cand[i]; i++) {
            if (n + 2 > cap) {
                size_t c = cap ? cap * 2 : 16;
                char **g = realloc(v, c * sizeof(*g));
                if (!g) { free(cand[i]); continue; }
                v = g;
                cap = c;
            }
            v[n++] = cand[i];
        }
        free(cand);
#ifdef _WIN32
        for (int i = 2; i < 26; i++) {
            if (!(letters & (1u << i))) continue;
            if (n + 2 > cap) {
                size_t c = cap ? cap * 2 : 16;
                char **g = realloc(v, c * sizeof(*g));
                if (!g) break;
                v = g;
                cap = c;
            }
            v[n] = bd_sprintf("%c:\\", 'A' + i);
            if (v[n]) n++;
        }
#else
        mounts_add(&v, &n, &cap, "/media", 2);
        mounts_add(&v, &n, &cap, "/run/media", 2);
        mounts_add(&v, &n, &cap, "/mnt", 1);
        mounts_add(&v, &n, &cap, "/Volumes", 1);
        if (bd_test_mounts) mounts_add(&v, &n, &cap, bd_test_mounts, 1);
#endif
    }
    for (size_t i = 0; i < n; i++) {
        if (!found && !(except_root && same_root(v[i], except_root)) && holds_media_id(cat, v[i], uuid)) found = v[i];
        else free(v[i]);
    }
    free(v);
    free(last);
    return found;
}

/* What, of a drive's rows, bears on whether its copies count: its hardware
 * as read, but not the figures that change with use, which disk it is on
 * (a drive that told it once must not need telling again: fix check
 * 0.26.0, 4), and whether it is suspect. sqlite3_free it. */
static char *counting_state(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    char *state = NULL;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COALESCE((SELECT quote(vendor)||quote(model)||quote(serial)||quote(firmware)||quote(bus)"
                           "||quote(disk_bytes)||quote(volume_name)||quote(volume_serial)||quote(filesystem)||quote(smart)"
                           "||quote(health)||quote(disk_tag)||quote(disk_id) FROM media_hardware WHERE media_id=?1),'')||'|'||"
                           "COALESCE((SELECT quote(why)||quote(root)||quote(other_root) FROM media_suspect WHERE media_id=?1),'')",
                           -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) state = sqlite3_mprintf("%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return state;
}

/* Where the drive was last, and on what disk, as known before it was
 * first plugged in in this session: kept to tell which of two folders
 * holding its ID is the original (fix check 0.24.0, U178). */
static void remember_before(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS seen_before(media_id INTEGER PRIMARY KEY, last_root TEXT, serial TEXT,"
                     " disk_bytes INTEGER, volume_serial TEXT)") != 0 ||
        sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.seen_before(media_id, last_root, serial, disk_bytes, volume_serial)"
                                    " SELECT m.id, m.last_root, h.serial, h.disk_bytes, h.volume_serial FROM media m"
                                    " LEFT JOIN media_hardware h ON h.media_id=m.id WHERE m.id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

/* 1 if the disk at root is the one the drive was on before this session:
 * its serial number, or, for a disk that says none, its size and volume
 * serial. 0 if not, -1 if that cannot be told. */
static int disk_was(const char *root, const char *serial, int64_t bytes, const char *vol)
{
    bd_drive_hw hw;
    if (hw_reader(root, &hw) != 0) return -1;
    if (serial && serial_tells(serial) && serial_tells(hw.serial)) return same_serial(serial, hw.serial);
    int b = bytes > 0 && hw.disk_bytes > 0, v = vol && *vol && hw.volume_serial[0];
    if (!b && !v) return -1;
    return (!b || bytes == hw.disk_bytes) && (!v || same_text_nocase(vol, hw.volume_serial));
}

/* Of two folders that hold the drive's ID at once, 1 if now (the one
 * plugged in later) is where the drive was before: on the disk it was on,
 * else at the folder it was last seen at. 0 keeps the first one found. */
static int now_is_original(bd_catalog *cat, int64_t media_id, const char *first, const char *now)
{
    sqlite3_stmt *q;
    int yes = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT last_root, serial, disk_bytes, volume_serial FROM temp.seen_before WHERE media_id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *last = (const char *)sqlite3_column_text(q, 0), *serial = (const char *)sqlite3_column_text(q, 1);
        const char *vol = (const char *)sqlite3_column_text(q, 3);
        int64_t bytes = sqlite3_column_type(q, 2) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 2);
        int a = disk_was(first, serial, bytes, vol), b = disk_was(now, serial, bytes, vol);
        if (a != b && a >= 0 && b >= 0) yes = b == 1;
        else if (last && *last) yes = same_root(last, now) && !same_root(last, first);
    }
    sqlite3_finalize(q);
    return yes;
}

bd_status bd_media_connect(bd_catalog *cat, const char *root, int64_t *out_media_id, bd_log_fn log, void *log_ctx)
{
    int64_t before = cat->changes;
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file mf;
    int rc = bd_media_file_state(path, &mf);
    free(path);
    if (rc != 0 && bd_root_locked(root)) return fail_locked(cat, root);
    if (rc == 1) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s has no BRODALF drive ID for this catalog", root);
    if (rc != 0) {
        fail_id_file(cat, root, rc);
        return BD_ERR_NOT_FOUND;
    }
    if (!same_text_nocase(mf.catalog_uuid, cat->uuid))
        return bd_fail(cat, BD_ERR_INVALID, "the drive ID on %s belongs to a different catalog", root);
    /* An old ID file of a drive set up again since (critique 0.25.0, 3). */
    int64_t again = 0;
    if (id_file_stale(cat, &mf, &again)) {
        char day[32] = "?";
        time_t t = (time_t)(again / 1000);
        struct tm tm;
#ifdef _WIN32
        if (localtime_s(&tm, &t) == 0) strftime(day, sizeof(day), "%Y-%m-%d", &tm);
#else
        if (localtime_r(&t, &tm)) strftime(day, sizeof(day), "%Y-%m-%d", &tm);
#endif
        return bd_fail(cat, BD_ERR_EXISTS,
                       "the disk at %s holds an older drive ID file of \"%s\", which was set up again since (%s), on another disk "
                       "or this one: it is not taken for \"%s\", and its copies do not count; nothing was done",
                       root, mf.label, day, mf.label);
    }

    int64_t id = bd_media_id_for_uuid(cat, mf.media_uuid);
    if (!id) {
        /* The drive knows this catalog but the catalog lost the drive, for
         * example after restoring an older catalog backup. Re-register it,
         * under a name no other drive has (critique 0.23.0, U157). */
        char want[256], label[300];
        snprintf(want, sizeof(want), "%s", mf.label);
        if (!want[0]) snprintf(want, sizeof(want), "Recovered drive");
        snprintf(label, sizeof(label), "%s", want);
        for (int k = 2; k < 1000 && bd_media_named(cat, label, 0); k++) snprintf(label, sizeof(label), "%s (%d)", want, k);
        id = bd_media_insert(cat, mf.media_uuid, "drive", label, mf.encrypted);
        if (!id) return bd_fail_db(cat, "re-register drive");
        if (mf.secondary) media_set_secondary(cat, id);
        if (mf.hide_names) media_set_hide_names(cat, id);
        if (strcmp(label, want) != 0)
            bd_logf(log, log_ctx, "re-registered drive \"%s\" as \"%s\", as another drive is called \"%s\"", want, label, want);
        else
            bd_logf(log, log_ctx, "re-registered drive \"%s\"", mf.label);
        before = -1;
    }
    char *state = before >= 0 ? counting_state(cat, id) : NULL;
    /* Plugged in somewhere else too, with the same ID file there: two disks
     * at once, one most likely a clone of the other. The one the drive was
     * on before stays the drive, as far as that can be told; else the one
     * found first, as when both were seen the last time. */
    char *was = bd_connected_root(cat, id);
    if (!was) remember_before(cat, id);
    if (was && !same_root(was, root) && holds_media_id(cat, was, mf.media_uuid)) {
        char *first = NULL, *second = NULL;
        int known = bd_media_suspect(cat, id, &second, &first) == 1 && first && second &&
                    ((same_root(first, was) && same_root(second, root)) || (same_root(first, root) && same_root(second, was)));
        int now_first = known ? same_root(first, root) : now_is_original(cat, id, was, root);
        free(first);
        free(second);
        if (!known) {
            bd_logf(log, log_ctx, "\"%s\" is plugged in at %s and at %s at once: one of the two disks is most likely a copy of the "
                                  "other. Its copies do not count until a check of every copy on it, with the other one unplugged",
                    mf.label, was, root);
            if (now_first) note_suspect(cat, id, 1, was, root);
            else note_suspect(cat, id, 1, root, was);
        }
        if (!now_first) {
            free(was);
            sqlite3_free(state);
            if (known) bd_catalog_noted(cat, before);
            if (out_media_id) *out_media_id = id;
            return BD_OK;
        }
    }
    free(was);
    bd_status s = bd_media_record_connected(cat, id, root);
    if (s != BD_OK) { sqlite3_free(state); return s; }
    not_wiped(cat, id);
    /* A rename in the app stays in the catalog: the ID file keeps the name
     * the drive was set up with. Writing it again would replace it, which
     * on FAT and exFAT is a delete and then a rename, and a power cut in
     * between would leave the drive with no ID file at all. */
    read_hardware(cat, id, root, log, log_ctx);
    note_older_disk(cat, id, root, log, log_ctx);
    /* Where it is, its free space and its health figures are readings, to
     * be taken again next time: no change that needs saving of its own.
     * One that changes what counts on it (a new disk, failing health, a
     * clone) is. */
    char *now = state ? counting_state(cat, id) : NULL;
    if (now && strcmp(now, state) == 0) bd_catalog_noted(cat, before);
    sqlite3_free(now);
    sqlite3_free(state);
    /* Copies deleted from it since, or lost with a folder a repair of the
     * disk dropped, do not count from now on. */
    bd_media_look_copies(cat, id, root, log, log_ctx);
    /* Its copies of the database may say which earlier version of a file
     * was current last (U40). */
    bd_order_from_copies(cat, root);
    bd_drive_test_tidy(cat, id, log, log_ctx);
    if (out_media_id) *out_media_id = id;
    return BD_OK;
}

static int media_uuid_of(bd_catalog *cat, int64_t media_id, char *out, size_t cap)
{
    sqlite3_stmt *q;
    out[0] = '\0';
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) snprintf(out, cap, "%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    return out[0] ? 0 : -1;
}

char *bd_media_place(bd_catalog *cat, int64_t media_id)
{
    return cat ? bd_connected_root(cat, media_id) : NULL;
}

int bd_media_twice_now(bd_catalog *cat, int64_t media_id, char **other_root)
{
    if (other_root) *other_root = NULL;
    char *a = NULL, *b = NULL, uuid[64], *now = bd_connected_root(cat, media_id);
    int both = 0;
    if (now && bd_media_suspect(cat, media_id, &a, &b) == 1 && media_uuid_of(cat, media_id, uuid, sizeof(uuid)) == 0) {
        char *other = b && !same_root(b, now) ? b : a && !same_root(a, now) ? a : NULL;
        both = other && holds_media_id(cat, other, uuid);
        if (both && other_root) *other_root = bd_strdup(other);
    }
    free(a);
    free(b);
    free(now);
    return both;
}

/* The records of the copies drive from has that are at dir too, by name
 * and size, given to drive to, as copies not seen there yet: a check, or
 * the next backup, counts each once it read back right. How many, or -1. */
static int64_t give_copies(bd_catalog *cat, int64_t from, int64_t to, const char *dir)
{
    sqlite3_stmt *q, *i;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, path_on_media, stored_size FROM copies WHERE media_id=? ORDER BY path_on_media", -1, &q,
                           NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR IGNORE INTO copies(version_id, media_id, path_on_media, encrypted, stored_size, stored_mtime_ns,"
                           " written_ms, state) SELECT version_id, ?2, path_on_media, encrypted, stored_size, stored_mtime_ns, written_ms,"
                           " 'missing' FROM copies WHERE id=?1",
                           -1, &i, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    sqlite3_bind_int64(q, 1, from);
    while (n >= 0 && bd_row(cat, q)) {
        if (copy_there(dir, (const char *)sqlite3_column_text(q, 1), sqlite3_column_int64(q, 2)) != 0) continue;
        sqlite3_reset(i);
        sqlite3_bind_int64(i, 1, sqlite3_column_int64(q, 0));
        sqlite3_bind_int64(i, 2, to);
        n = sqlite3_step(i) == SQLITE_DONE ? n + 1 : -1;
    }
    if (sqlite3_finalize(q) != SQLITE_OK) n = -1;
    sqlite3_finalize(i);
    return n;
}

bd_status bd_media_split(bd_catalog *cat, const char *root, const char *label, int64_t *new_id, int64_t *copies)
{
    if (new_id) *new_id = 0;
    if (copies) *copies = 0;
    if (bd_root_locked(root)) return fail_locked(cat, root);
    char *path;
    if (bd_media_file_path(cat, root, &path) != BD_OK) return BD_ERR_NOMEM;
    bd_media_file mf;
    int state = bd_media_file_state(path, &mf);
    int64_t from = state == 0 && same_text_nocase(mf.catalog_uuid, cat->uuid) && !id_file_stale(cat, &mf, NULL)
                       ? bd_media_id_for_uuid(cat, mf.media_uuid) : 0;
    if (!from) {
        free(path);
        if (state < 0) return fail_id_file(cat, root, state);
        return bd_fail(cat, BD_ERR_NOT_FOUND, "%s holds no drive of this database", root);
    }
    char *at = bd_media_find_any(cat, from, root);
    bd_status s = BD_OK;
    if (mf.secondary) s = bd_fail(cat, BD_ERR_INVALID, "\"%s\" is an extra place, not a drive", mf.label);
    else if (!at && !bd_media_suspect(cat, from, NULL, NULL))
        s = bd_fail(cat, BD_ERR_INVALID, "%s is the drive \"%s\", and no other disk holds its drive ID; nothing was changed", root, mf.label);
    else if (mf.hide_names)
        s = bd_fail(cat, BD_ERR_INVALID,
                    "\"%s\" hides file names, with a key of its own, so its copies cannot be another drive's: to use the disk at %s as a "
                    "new drive, first move its BRODALF folder off it; nothing was changed", mf.label, root);
    else if (!label || !*label) s = bd_fail(cat, BD_ERR_INVALID, "give the drive a label");
    else s = name_free(cat, label, 0);
    if (s != BD_OK) {
        free(at);
        free(path);
        return s;
    }
    /* The other disk is the one the drive was on until now, and this one is
     * not: what the other holds is known, now that this one is told from
     * it. */
    sqlite3_stmt *q;
    int original = 0;
    if (at) {
        bd_media_connect(cat, at, NULL, NULL, NULL);
        bd_media_connect(cat, root, NULL, NULL, NULL);
        if (sqlite3_prepare_v2(cat->db,
                               "SELECT b.serial, b.disk_bytes, b.volume_serial FROM temp.seen_before b JOIN media_suspect x"
                               " ON x.media_id=b.media_id WHERE b.media_id=? AND x.why=1 AND x.was_why IS NULL",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, from);
            if (sqlite3_step(q) == SQLITE_ROW) {
                const char *serial = (const char *)sqlite3_column_text(q, 0), *vol = (const char *)sqlite3_column_text(q, 2);
                int64_t bytes = sqlite3_column_type(q, 1) == SQLITE_NULL ? 0 : sqlite3_column_int64(q, 1);
                original = disk_was(at, serial, bytes, vol) == 1 && disk_was(root, serial, bytes, vol) == 0;
            }
            sqlite3_finalize(q);
        }
    }

    bd_uuid_v4(mf.media_uuid);
    snprintf(mf.label, sizeof(mf.label), "%s", label);
    for (char *p = mf.label; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
    mf.created_ms = bd_now_ms();
    int64_t id = bd_media_insert(cat, mf.media_uuid, "drive", mf.label, mf.encrypted);
    char *aside = id ? id_file_aside(path, "copied") : NULL;
    int wrote = aside ? bd_media_file_write(path, &mf) : -1;
    if (wrote != 0) {
        /* As it was. */
        if (wrote == -1 && aside) bd_rename_noreplace(aside, path);
        if (id && sqlite3_prepare_v2(cat->db, "DELETE FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, id);
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
        free(aside);
        free(at);
        free(path);
        if (!id) return bd_fail_db(cat, "add drive");
        if (wrote == -2)
            return bd_fail(cat, BD_ERR_IO,
                           "the disk at %s did not confirm that its new drive ID file lasts, so it was not set up; once it "
                           "is plugged in again it is known as \"%s\"", root, mf.label);
        return bd_fail(cat, BD_ERR_IO, "cannot write the drive ID file on %s", root);
    }
    free(aside);
    free(path);
    char *own = bd_media_catalog_dir(cat, root), *dir = own ? bd_sprintf("%s/", own) : NULL;
    free(own);
    int64_t given = dir ? give_copies(cat, from, id, dir) : -1;
    free(dir);
    if (copies && given > 0) *copies = given;
    char *was = bd_connected_root(cat, from);
    if (was && same_root(was, root)) bd_media_disconnect(cat, from);
    free(was);
    if (original) clear_suspect(cat, from);
    if (at) bd_media_connect(cat, at, NULL, NULL, NULL);
    free(at);
    s = bd_media_record_connected(cat, id, root);
    if (s == BD_OK) read_hardware(cat, id, root, NULL, NULL);
    bd_refresh_uncounted(cat);
    if (s == BD_OK && new_id) *new_id = id;
    if (s == BD_OK) bd_catalog_copy_to_media(cat, id);
    return given < 0 ? bd_fail_db(cat, "record what is on the drive") : s;
}

void bd_media_disconnect(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *d;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM temp.connected WHERE media_id=?", -1, &d, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(d, 1, media_id);
    sqlite3_step(d);
    sqlite3_finalize(d);
}

int64_t bd_test_presence_asks = 0;

int bd_media_present(bd_catalog *cat, int64_t media_id)
{
    bd_test_presence_asks++;
    return media_there(cat, media_id);
}

/* Every drive plugged in now, and still there (its ID file reads), was
 * seen now: its last_seen_ms moves on to the end of a job or a refresh,
 * not only to when it was plugged in (critique 0.22.0, 17). */
static void seen_now(bd_catalog *cat)
{
    int64_t ids[256];
    int n = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT media_id FROM temp.connected ORDER BY media_id", -1, &q, NULL) != SQLITE_OK) return;
    while (n < 256 && bd_row(cat, q)) ids[n++] = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    int64_t now = bd_now_ms();
    int began = 0;
    for (int i = 0; i < n; i++) {
        if (!media_there(cat, ids[i])) continue;
        if (!began) {
            if (bd_exec(cat, "BEGIN") != 0) return;
            began = 1;
        }
        if (sqlite3_prepare_v2(cat->db, "UPDATE media SET last_seen_ms=? WHERE id=? AND COALESCE(last_seen_ms,0)<?", -1, &q, NULL) !=
            SQLITE_OK)
            break;
        sqlite3_bind_int64(q, 1, now);
        sqlite3_bind_int64(q, 2, ids[i]);
        sqlite3_bind_int64(q, 3, now);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    if (began && bd_exec(cat, "COMMIT") != 0) bd_exec(cat, "ROLLBACK");
}

void bd_media_seen_saving(bd_catalog *cat)
{
    if (cat && cat->db) seen_now(cat);
}

void bd_media_seen(bd_catalog *cat)
{
    if (!cat || !cat->db) return;
    /* A reading, as when it was plugged in: no change that needs a save of
     * its own; the next save keeps it. */
    int64_t before = cat->changes;
    seen_now(cat);
    bd_catalog_noted(cat, before);
}

static int media_there(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id);
    char *path = NULL;
    int same = 0;
    bd_media_file mf;
    if (root && bd_media_file_path(cat, root, &path) == BD_OK && bd_media_file_read(path, &mf) == 0 &&
        same_text_nocase(mf.catalog_uuid, cat->uuid) && !id_file_stale(cat, &mf, NULL)) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM media WHERE id=? AND uuid=? COLLATE NOCASE", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, media_id);
            sqlite3_bind_text(q, 2, mf.media_uuid, -1, SQLITE_STATIC);
            same = sqlite3_step(q) == SQLITE_ROW;
            sqlite3_finalize(q);
        }
    }
    free(path);
    free(root);
    return same;
}

/* A copy was found missing on the drive, and the others were not looked for
 * since (setting "look_due:<drive>"). */
static int look_due(bd_catalog *cat, int64_t media_id)
{
    char key[48], v[8];
    snprintf(key, sizeof(key), "look_due:%lld", (long long)media_id);
    return bd_setting_get(cat, key, v, sizeof(v));
}

static void look_due_set(bd_catalog *cat, int64_t media_id, int due)
{
    char key[48];
    snprintf(key, sizeof(key), "look_due:%lld", (long long)media_id);
    if (due) bd_setting_set(cat, key, "1");
    else if (look_due(cat, media_id)) bd_setting_del(cat, key);
}

int bd_copy_marks_add(bd_copy_marks *m, int64_t copy_id, int64_t media_id, int bad, int read_back)
{
    if (m->n == m->cap) {
        size_t cap = m->cap ? m->cap * 2 : 64;
        bd_copy_mark *v = realloc(m->v, cap * sizeof(*v));
        if (!v) return -1;
        m->v = v;
        m->cap = cap;
    }
    bd_copy_mark *k = &m->v[m->n++];
    k->copy_id = copy_id;
    k->media_id = media_id;
    k->bad = bad;
    k->read_back = read_back;
    return 0;
}

int64_t bd_copy_marks_apply(bd_catalog *cat, bd_copy_marks *m)
{
    int64_t dropped = 0, now = bd_now_ms();
    int64_t seen[16];
    int there[16], nseen = 0;
    sqlite3_stmt *u = NULL, *was = NULL;
    if (m->n && sqlite3_prepare_v2(cat->db, "SELECT state<>'missing' FROM copies WHERE id=?", -1, &was, NULL) != SQLITE_OK) dropped = -1;
    if (m->n && sqlite3_prepare_v2(cat->db,
                                   "UPDATE copies SET state=CASE WHEN ?1 THEN 'bad' ELSE 'missing' END, last_quick_check_ms=?2,"
                                   " last_full_check_ms=CASE WHEN ?3 THEN ?2 ELSE last_full_check_ms END WHERE id=?4",
                                   -1, &u, NULL) != SQLITE_OK)
        dropped = -1;
    for (size_t i = 0; dropped >= 0 && i < m->n; i++) {
        const bd_copy_mark *k = &m->v[i];
        /* Each drive is looked at once, now that the job is over. */
        int j = 0;
        while (j < nseen && seen[j] != k->media_id) j++;
        int ok;
        if (j < nseen) ok = there[j];
        else {
            ok = bd_media_present(cat, k->media_id);
            if (nseen < 16) { seen[nseen] = k->media_id; there[nseen++] = ok; }
        }
        if (!ok) { dropped++; continue; }
        sqlite3_reset(was);
        sqlite3_bind_int64(was, 1, k->copy_id);
        int fresh = !k->bad && sqlite3_step(was) == SQLITE_ROW && sqlite3_column_int(was, 0);
        sqlite3_reset(u);
        sqlite3_bind_int(u, 1, k->bad);
        sqlite3_bind_int64(u, 2, now);
        sqlite3_bind_int(u, 3, k->read_back);
        sqlite3_bind_int64(u, 4, k->copy_id);
        if (sqlite3_step(u) != SQLITE_DONE) dropped = -1;
        /* One copy gone may mean a folder gone: the next look at the drive
         * is at every copy on it. */
        else if (fresh) look_due_set(cat, k->media_id, 1);
    }
    sqlite3_finalize(was);
    sqlite3_finalize(u);
    bd_copy_marks_free(m);
    return dropped;
}

void bd_copy_marks_free(bd_copy_marks *m)
{
    free(m->v);
    memset(m, 0, sizeof(*m));
}

/* ---- Are the copies still there ------------------------------------------ */

/* What the drive's folder says of one copy: 0 a file of the size it was
 * written with, 1 nothing there, 2 a file of another size, -1 it could not
 * be looked at. dir ends in a slash. */
static int copy_there(const char *dir, const char *rel, int64_t stored_size)
{
    char *p = bd_sprintf("%s%s", dir, rel);
    bd_stat_t st;
    int rc = p ? bd_stat_ex(p, &st) : -1;
    free(p);
    if (rc == 0) return !st.is_file ? 1 : st.size == stored_size ? 0 : 2;
    return rc == 1 ? 1 : -1;
}

/* How many copies the quick look goes to, and how many folders it takes them
 * from, one of each. */
enum { LOOK_COPIES = 64, LOOK_FOLDERS = 40 };

/* The quick look: one copy from each of the top folders on the drive (a
 * folder for each backup root), then from the folders in those, then some
 * anywhere, others each time. 1 when one of them is not as it was
 * written. */
static int some_copy_gone(bd_catalog *cat, int64_t media_id, const char *dir)
{
    /* ?2 (a folder with its slash, "" for the top) to ?3, the first path past
     * it: the first copy past what was looked at already, ?4. */
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT path_on_media, stored_size FROM copies WHERE media_id=?1 AND path_on_media>=?2"
                           " AND path_on_media<?3 AND state='ok' ORDER BY path_on_media LIMIT 1",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    char *folders[LOOK_FOLDERS + 1];
    int nf = 0, looked = 0, gone = 0;
    folders[nf++] = bd_strdup("");
    for (int f = 0; f < nf && !gone && looked < LOOK_FOLDERS; f++) {
        if (!folders[f]) continue;
        size_t base = strlen(folders[f]);
        char *from = bd_strdup(folders[f]);
        /* '0' follows '/': past everything in the folder. */
        char *to = base ? bd_strdup(folders[f]) : bd_strdup("\xf4\x8f\xbf\xbf");
        if (base && to) to[base - 1] = '0';
        while (from && to && !gone && looked < LOOK_FOLDERS) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, media_id);
            sqlite3_bind_text(q, 2, from, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(q, 3, to, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(q) != SQLITE_ROW) break;
            const char *path = (const char *)sqlite3_column_text(q, 0);
            const char *slash = strchr(path + base, '/');
            looked++;
            gone = copy_there(dir, path, sqlite3_column_int64(q, 1)) == 1;
            free(from);
            if (slash) {
                size_t n = (size_t)(slash - path) + 1;
                from = bd_strdup(path);
                if (from) {
                    from[n] = '\0';
                    if (nf < LOOK_FOLDERS) folders[nf++] = bd_strdup(from);
                    from[n - 1] = '0';
                }
            } else {
                /* A file in the folder itself: on to the next name. */
                from = bd_sprintf("%s\x01", path);
            }
        }
        free(from);
        free(to);
    }
    sqlite3_finalize(q);
    for (int f = 0; f < nf; f++) free(folders[f]);
    if (gone) return 1;
    int64_t lo = 0, hi = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT MIN(id), MAX(id) FROM copies", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) {
            lo = sqlite3_column_int64(q, 0);
            hi = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    if (hi < lo || sqlite3_prepare_v2(cat->db,
                                      /* The first of its own in the next 1,000, by the number alone. */
                                      "SELECT path_on_media, stored_size FROM copies WHERE id>=?2 AND id<?2+1000"
                                      " AND +media_id=?1 AND +state='ok' ORDER BY id LIMIT 1",
                                      -1, &q, NULL) != SQLITE_OK)
        return 0;
    for (int i = looked; i < LOOK_COPIES && !gone; i++) {
        uint64_t r = 0;
        if (bd_random_bytes(&r, sizeof(r)) != 0) break;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int64(q, 2, lo + (int64_t)(r % (uint64_t)(hi - lo + 1)));
        if (sqlite3_step(q) == SQLITE_ROW)
            gone = copy_there(dir, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1)) == 1;
    }
    sqlite3_finalize(q);
    return gone;
}

void bd_media_look_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    /* What a suspect drive holds is told by a check of every copy. */
    if (bd_media_suspect(cat, media_id, NULL, NULL)) return;
    char *own = bd_media_catalog_dir(cat, root), *dir = own ? bd_sprintf("%s/", own) : NULL;
    free(own);
    if (!dir || (!look_due(cat, media_id) && !some_copy_gone(cat, media_id, dir))) {
        free(dir);
        return;
    }
    sqlite3_stmt *q;
    char label[256] = "";
    if (sqlite3_prepare_v2(cat->db, "SELECT label FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            snprintf(label, sizeof(label), "%s", (const char *)sqlite3_column_text(q, 0));
        }
        sqlite3_finalize(q);
    }
    int64_t gone = 0, changed = 0;
    int stopped = 0;
    bd_copy_marks marks = {NULL, 0, 0};
    char *no_folder = NULL; /* a folder that is not there, with its slash: nothing in it is */
    if (sqlite3_prepare_v2(cat->db,
                           /* One found damaged does not count as it is: a backup may
                            * have moved it aside to write it again. */
                           "SELECT id, path_on_media, stored_size FROM copies WHERE media_id=? AND state='ok'"
                           " ORDER BY path_on_media",
                           -1, &q, NULL) != SQLITE_OK) {
        free(dir);
        return;
    }
    sqlite3_bind_int64(q, 1, media_id);
    while (!stopped && bd_row(cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 1);
        int is;
        if (no_folder && strncmp(rel, no_folder, strlen(no_folder)) == 0) {
            is = 1;
        } else {
            is = copy_there(dir, rel, sqlite3_column_int64(q, 2));
            /* The highest folder above it that is gone too. */
            const char *slash = is == 1 ? strchr(rel, '/') : NULL;
            while (slash) {
                size_t n = (size_t)(slash - rel);
                char *f = bd_sprintf("%s%.*s", dir, (int)n, rel);
                bd_stat_t st;
                int there = f ? bd_stat_ex(f, &st) : -1;
                free(f);
                if (there == 1) {
                    free(no_folder);
                    no_folder = bd_sprintf("%.*s/", (int)n, rel);
                    break;
                }
                slash = there == 0 ? strchr(slash + 1, '/') : NULL;
            }
        }
        if (is == 1) gone++;
        else if (is == 2) changed++;
        else continue;
        if (bd_copy_marks_add(&marks, sqlite3_column_int64(q, 0), media_id, is == 2, 0) != 0) stopped = 1;
    }
    if (sqlite3_finalize(q) != SQLITE_OK) stopped = 1; /* not every copy was looked for */
    free(no_folder);
    free(dir);
    int save = bd_exec(cat, "SAVEPOINT look") == 0;
    /* Nothing is marked when the drive itself went meanwhile. */
    int64_t dropped = bd_copy_marks_apply(cat, &marks);
    if (dropped == 0 && !stopped) look_due_set(cat, media_id, 0);
    if (save) bd_exec(cat, "RELEASE look");
    if (dropped != 0) return;
    if (gone == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" is gone: it no longer counts; the next backup to it copies that file again if you still "
                              "have it", label);
    else if (gone)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" are gone: they no longer count; the next backup to it copies the files you still "
                              "have again", (long long)gone, label);
    if (changed == 1)
        bd_logf(log, log_ctx, "1 copy on \"%s\" has another size than it was written with: it no longer counts; the next backup to it "
                              "copies that file again if you still have it", label);
    else if (changed)
        bd_logf(log, log_ctx, "%lld copies on \"%s\" have another size than they were written with: they no longer count; the next "
                              "backup to it copies the files you still have again", (long long)changed, label);
}

/* What a check reads back: every copy, the copies due (not read back since
 * due_before, or never, and every copy marked missing, in case it is
 * back), or only the copies never read back. */
enum { CHECK_EVERY, CHECK_DUE, CHECK_UNREAD };

static bd_status check_copies(bd_catalog *cat, int64_t media_id, int mode, int64_t due_before,
                              bd_check_stats *stats, bd_log_fn log, void *log_ctx);

typedef struct { char *path; } newest_rev;

static int newest_rev_cb(void *ctx, const bd_catalog_copy_info *c)
{
    newest_rev *n = ctx;
    n->path = bd_strdup(c->path);
    return 1;
}

#define KEPT_TMP_NAME "kept_tmp_name:"

int bd_tmp_names_keep_forgotten(bd_catalog *cat, int64_t node_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH RECURSIVE t(id) AS (SELECT id FROM nodes WHERE deleted<>0 AND (?1=0 OR id=?1)"
                           " UNION SELECT c.id FROM nodes c JOIN t ON c.parent_id=t.id)"
                           " INSERT OR IGNORE INTO settings(key, value) SELECT DISTINCT '" KEPT_TMP_NAME "'||n.name, '1'"
                           " FROM nodes n WHERE n.id IN (SELECT id FROM t) AND n.is_dir=0 AND n.name LIKE '%" BD_TMP_MARKER "'",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, node_id);
    int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(q);
    return rc;
}

int bd_tmp_names_load(bd_catalog *cat, char ***names, size_t *n)
{
    *names = NULL;
    *n = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT name FROM nodes WHERE name LIKE '%" BD_TMP_MARKER "'"
                           " UNION SELECT substr(key, length('" KEPT_TMP_NAME "')+1) FROM settings"
                           " WHERE key LIKE '" KEPT_TMP_NAME "%'",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    size_t cap = 0;
    int ok = 1, rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(q, 0);
        if (!name || !*name) continue;
        if (*n == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            char **v = realloc(*names, ncap * sizeof(*v));
            if (!v) { ok = 0; break; }
            *names = v;
            cap = ncap;
        }
        if (!((*names)[*n] = bd_strdup(name))) { ok = 0; break; }
        (*n)++;
    }
    if (ok && rc != SQLITE_DONE) ok = 0;
    sqlite3_finalize(q);
    if (!ok) {
        bd_tmp_names_free(*names, *n);
        *names = NULL;
        *n = 0;
        return -1;
    }
    return 0;
}

void bd_tmp_names_free(char **names, size_t n)
{
    for (size_t i = 0; i < n; i++) free(names[i]);
    free(names);
}

static int same_letters(const char *a, const char *b, size_t n);

char *bd_case_key(const char *s)
{
    char *k = bd_fold_case(s);
    if (k)
        for (char *p = k; *p; p++)
            if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
    return k;
}

/* As below, on names folded (bd_case_key). */
static int tmp_name_may_be_copy(const char *base, char *const *names, size_t n);

int bd_tmp_name_may_be_copy(const char *base, char *const *names, size_t n)
{
    if (tmp_name_may_be_copy(base, names, n)) return 1;
    /* Letters past ASCII whose case differs, as the platform folds them. */
    int ascii = 1;
    for (const char *p = base; *p && ascii; p++) ascii = (unsigned char)*p < 0x80;
    if (ascii || !n) return 0;
    char *fb = bd_case_key(base);
    char **fn = calloc(n, sizeof(*fn));
    int found = !fb || !fn; /* not known: taken as may be */
    for (size_t i = 0; i < n && !found; i++)
        if (!(fn[i] = bd_case_key(names[i]))) found = 1;
    if (!found) found = tmp_name_may_be_copy(fb, fn, n);
    for (size_t i = 0; fn && i < n; i++) free(fn[i]);
    free(fn);
    free(fb);
    return found;
}

static int tmp_name_may_be_copy(const char *base, char *const *names, size_t n)
{
    size_t bl = strlen(base), m = sizeof(BD_TMP_MARKER) - 1;
    for (size_t i = 0; i < n; i++) {
        const char *name = names[i];
        size_t nl = strlen(name);
        if (nl == bl && same_letters(base, name, bl)) return 1;
        if (bd_name_is_cut_of(base, name)) return 1;
        /* Kept alongside: <stem>.v<n>[-<k>].brodalf-tmp, stem the name
         * without its last extension (.brodalf-tmp). */
        const char *dot = strrchr(name, '.');
        size_t stem = dot && dot != name ? (size_t)(dot - name) : nl;
        if (bl <= stem + 2 + m || !same_letters(base, name, stem) || base[stem] != '.' || tolower((unsigned char)base[stem + 1]) != 'v')
            continue;
        size_t k = stem + 2, digits = 0;
        while (k < bl - m && base[k] >= '0' && base[k] <= '9') { k++; digits++; }
        if (digits && k < bl - m && base[k] == '-') {
            k++;
            digits = 0;
            while (k < bl - m && base[k] >= '0' && base[k] <= '9') { k++; digits++; }
        }
        if (digits && k == bl - m) return 1;
    }
    return 0;
}

char *bd_temp_short_dest(bd_catalog *cat, int64_t media_id, const char *rel)
{
    const char *base = bd_rel_basename(rel);
    size_t dl = (size_t)(base - rel);
    char *dest = NULL;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT path_on_media FROM copies WHERE media_id=?1 AND substr(CAST(path_on_media AS BLOB),1,?2)"
                           "=CAST(?3 AS BLOB)",
                           -1, &q, NULL) != SQLITE_OK)
        return NULL;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, (int64_t)dl);
    sqlite3_bind_text(q, 3, rel, (int)dl, SQLITE_STATIC);
    while (!dest && bd_row(cat, q)) {
        const char *p = (const char *)sqlite3_column_text(q, 0);
        if (!p || strchr(p + dl, '/')) continue;
        char *tmp = bd_temp_name_short(p, 0);
        if (tmp && strcmp(tmp, rel) == 0) dest = bd_strdup(p);
        free(tmp);
    }
    sqlite3_finalize(q);
    return dest;
}

/* ---- Copies by their paths, letter case aside ---------------------------- */

typedef struct {
    char *key; /* bd_case_key(path_on_media) */
    int64_t id;
} fold_entry;

/* v[0, sorted) is in key order; v[sorted, n) holds the copies recorded
 * after (follow), in the order they came, until there are enough of them
 * to sort them in. A copy whose path changed after it was read keeps its
 * old key too: it only counts more paths as taken. */
struct bd_copy_folds {
    bd_catalog *cat;
    int64_t media_id;
    int follow, loaded; /* loaded: 1 read, -1 could not be */
    int64_t read_at;    /* sqlite3_total_changes64 when last read */
    int64_t max_id;     /* the highest copy id read */
    fold_entry *v;
    size_t n, sorted, cap;
};

static int fold_cmp(const void *a, const void *b)
{
    return strcmp(((const fold_entry *)a)->key, ((const fold_entry *)b)->key);
}

static void folds_clear(bd_copy_folds *f)
{
    for (size_t i = 0; i < f->n; i++) free(f->v[i].key);
    free(f->v);
    f->v = NULL;
    f->n = f->sorted = f->cap = 0;
    f->max_id = 0;
    f->loaded = 0;
}

/* Read the drive's copies with an id above f->max_id onto the end. 0, or
 * -1 (then nothing can be told). */
static int folds_read(bd_copy_folds *f)
{
    f->read_at = sqlite3_total_changes64(f->cat->db);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(f->cat->db, "SELECT path_on_media, id FROM copies WHERE id>?2 AND media_id=?1 ORDER BY id", -1, &q,
                           NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, f->media_id);
    sqlite3_bind_int64(q, 2, f->max_id);
    int ok = 1, rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (f->n == f->cap) {
            size_t ncap = f->cap ? f->cap * 2 : 256;
            fold_entry *nv = realloc(f->v, ncap * sizeof(*nv));
            if (!nv) { ok = 0; break; }
            f->v = nv;
            f->cap = ncap;
        }
        const char *p = (const char *)sqlite3_column_text(q, 0);
        char *k = p ? bd_case_key(p) : NULL;
        if (!k) { ok = 0; break; }
        f->v[f->n].key = k;
        f->v[f->n].id = sqlite3_column_int64(q, 1);
        if (f->v[f->n].id > f->max_id) f->max_id = f->v[f->n].id;
        f->n++;
    }
    if (ok && rc != SQLITE_DONE) ok = 0;
    sqlite3_finalize(q);
    if (ok && f->n - f->sorted > 1024) {
        qsort(f->v, f->n, sizeof(*f->v), fold_cmp);
        f->sorted = f->n;
    }
    return ok ? 0 : -1;
}

bd_copy_folds *bd_copy_folds_new(bd_catalog *cat, int64_t media_id, int follow)
{
    bd_copy_folds *f = calloc(1, sizeof(*f));
    if (f) {
        f->cat = cat;
        f->media_id = media_id;
        f->follow = follow;
    }
    return f;
}

int bd_copy_folds_find(bd_copy_folds *f, const char *rel, int64_t **ids, size_t *n)
{
    if (ids) *ids = NULL;
    if (n) *n = 0;
    if (!f) return -1;
    if (!f->loaded) {
        f->loaded = folds_read(f) == 0 ? 1 : -1;
        if (f->loaded > 0 && f->sorted < f->n) {
            qsort(f->v, f->n, sizeof(*f->v), fold_cmp);
            f->sorted = f->n;
        }
    } else if (f->loaded > 0 && f->follow && f->read_at != sqlite3_total_changes64(f->cat->db)) {
        if (folds_read(f) != 0) f->loaded = -1;
    }
    if (f->loaded < 0) return -1;
    fold_entry want = {bd_case_key(rel), 0};
    if (!want.key) return -1;
    /* The first sorted entry with that key and every one after it, then
     * those not sorted yet. */
    size_t lo = 0, hi = f->sorted;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (fold_cmp(&f->v[mid], &want) < 0) lo = mid + 1;
        else hi = mid;
    }
    size_t found = 0, cap = 0;
    int64_t *got = NULL;
    int ok = 1;
    for (size_t i = lo; i < f->n && ok; i++) {
        if (i < f->sorted && strcmp(f->v[i].key, want.key) != 0) {
            i = f->sorted - 1; /* past the sorted ones that match */
            continue;
        }
        if (i >= f->sorted && strcmp(f->v[i].key, want.key) != 0) continue;
        if (ids && found == cap) {
            size_t ncap = cap ? cap * 2 : 4;
            int64_t *ng = realloc(got, ncap * sizeof(*ng));
            if (!ng) { ok = 0; break; }
            got = ng;
            cap = ncap;
        }
        if (ids) got[found] = f->v[i].id;
        found++;
    }
    free(want.key);
    if (!ok) {
        free(got);
        return -1;
    }
    if (!found) return 0;
    if (ids) *ids = got;
    if (n) *n = found;
    return 1;
}

void bd_copy_folds_free(bd_copy_folds *f)
{
    if (!f) return;
    folds_clear(f);
    free(f);
}

int bd_copy_claimed(bd_catalog *cat, int64_t media_id, sqlite3_stmt *exact, bd_copy_folds *f, const char *rel)
{
    (void)cat;
    if (!exact) return 1;
    sqlite3_reset(exact);
    sqlite3_bind_int64(exact, 1, media_id);
    sqlite3_bind_text(exact, 2, rel, -1, SQLITE_STATIC);
    int rc = sqlite3_step(exact);
    sqlite3_reset(exact);
    if (rc == SQLITE_ROW) return 1;
    if (rc != SQLITE_DONE) return 1;
    return bd_copy_folds_find(f, rel, NULL, NULL) != 0;
}

/* Half-written files: BRODALF's own, from a copy that stopped. Never a
 * copy: not a path a catalog row gives to a copy, nor one that may be the
 * copy of a user's file named like a temp file (x.brodalf-tmp, backed up
 * like any other), recorded or not, or forgotten since:
 * bd_tmp_name_may_be_copy with names, from bd_tmp_names_load. */
typedef struct {
    bd_catalog *cat;
    const char *dir;
    int64_t n, bytes, before_ns;
    int remove;
    int64_t media_id;
    sqlite3_stmt *claimed;
    bd_copy_folds *folds; /* the drive's copies, letter case aside */
    char **names;
    size_t nnames;
} leftover_walk;

static int same_letters(const char *a, const char *b, size_t n)
{
    for (size_t k = 0; k < n; k++)
        if (tolower((unsigned char)a[k]) != tolower((unsigned char)b[k])) return 0;
    return 1;
}

/* Does a catalog row give the path rel to a copy? Letter case aside: on a
 * drive that ignores it the file at rel is that copy's (bd_copy_claimed). */
static int claimed_path(const leftover_walk *w, const char *rel)
{
    return bd_copy_claimed(NULL, w->media_id, w->claimed, w->folds, rel);
}

static int maybe_copy(const leftover_walk *w, const char *rel)
{
    if (claimed_path(w, rel)) return 1;
    if (bd_tmp_name_may_be_copy(bd_rel_basename(rel), w->names, w->nnames)) return 1;
    /* The temp file of a copy the catalog counts that is not at its own
     * name: the copy's rename did not last (a check puts it in place,
     * check_copies): kept. */
    size_t n = strlen(rel), m = sizeof(BD_TMP_MARKER) - 1;
    int brief = bd_temp_name_is_short(bd_rel_basename(rel));
    char *dest = brief ? bd_temp_short_dest(w->cat, w->media_id, rel) : n > m ? bd_strdup(rel) : NULL;
    int keep = 0;
    if (dest) {
        if (!brief) dest[n - m] = '\0';
        if (claimed_path(w, dest)) {
            char *p = bd_path_join(w->dir, dest);
            bd_stat_t st;
            keep = !p || bd_stat_ex(p, &st) != 0;
            free(p);
        }
        free(dest);
    } else if (n > m && !brief) {
        keep = 1;
    }
    return keep;
}

static int leftover_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    leftover_walk *w = ctx;
    size_t n = strlen(rel), m = sizeof(BD_TMP_MARKER) - 1;
    if (!st->is_file || n <= m || strcmp(rel + n - m, BD_TMP_MARKER) != 0 || st->mtime_ns > w->before_ns) return 0;
    if (maybe_copy(w, rel)) return 0;
    if (w->remove) {
        char *p = bd_path_join(w->dir, rel);
        if (p && bd_remove_left(p) == 0) { w->n++; w->bytes += st->size; }
        free(p);
        return 0;
    }
    w->n++;
    w->bytes += st->size;
    return 0;
}

/* Which half-written files count: those last written before before_ms.
 * Holding the database's lock, no other job of it can be writing one now,
 * so the young ones are reported too, and a backup short of room clears
 * them (critique 0.23.0, U08); a removal asked for leaves those written in
 * the last minutes. Opened read-only, beside the one holding the lock,
 * only those over an hour old count. */
#define LEFT_ALL 0
#define LEFT_QUIET 1
static int64_t left_before_ms(const bd_catalog *cat, int which)
{
    if (cat->read_only) return bd_now_ms() - 3600 * 1000;
    return which == LEFT_QUIET ? bd_now_ms() - 120 * 1000 : bd_now_ms() + 1000;
}

static void leftovers(bd_catalog *cat, int64_t media_id, int remove, int64_t before_ms, int64_t *n, int64_t *bytes)
{
    *n = *bytes = 0;
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    if (dir) {
        leftover_walk w = {cat, dir, 0, 0, before_ms * 1000000, remove, media_id, NULL, NULL, NULL, 0};
        int ok = sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE media_id=? AND path_on_media=?", -1, &w.claimed,
                                    NULL) == SQLITE_OK;
        if (ok && !(w.folds = bd_copy_folds_new(cat, media_id, 0))) ok = 0;
        if (ok && bd_tmp_names_load(cat, &w.names, &w.nnames) != 0) ok = 0;
        /* Without knowing which may be copies, none is counted or removed. */
        if (ok) bd_walk(dir, leftover_cb, NULL, &w);
        *n = w.n;
        *bytes = w.bytes;
        sqlite3_finalize(w.claimed);
        bd_copy_folds_free(w.folds);
        bd_tmp_names_free(w.names, w.nnames);
    }
    free(dir);
    free(root);
}

void bd_media_leftovers_clear(bd_catalog *cat, int64_t media_id, int64_t *n, int64_t *bytes)
{
    leftovers(cat, media_id, 1, left_before_ms(cat, LEFT_ALL), n, bytes);
}

bd_status bd_media_leftovers(bd_catalog *cat, int64_t media_id, int64_t *n, int64_t *bytes)
{
    int64_t cn = 0, cb = 0;
    if (!bd_media_present(cat, media_id)) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    leftovers(cat, media_id, 0, left_before_ms(cat, LEFT_ALL), &cn, &cb);
    if (n) *n = cn;
    if (bytes) *bytes = cb;
    return BD_OK;
}

bd_status bd_media_remove_leftovers(bd_catalog *cat, int64_t media_id, int64_t *removed)
{
    int64_t n = 0, bytes = 0;
    if (removed) *removed = 0;
    if (!bd_media_present(cat, media_id)) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    /* On FAT and exFAT a leftover may share its space on the disk with the
     * copy it was being renamed to: removing it would spoil that copy. */
    if (bd_media_needs_check(cat, media_id) == 1)
        return bd_fail(cat, BD_ERR_INVALID, "nothing was removed: " BD_WHY_NEEDS_CHECK);
    leftovers(cat, media_id, 1, left_before_ms(cat, LEFT_QUIET), &n, &bytes);
    if (removed) *removed = n;
    return BD_OK;
}

/* How many characters Windows counts in a UTF-8 path (UTF-16 units). */
static int64_t utf16_length(const char *s)
{
    int64_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if ((*p & 0xC0) != 0x80) n++;
        if (*p >= 0xF0) n++; /* outside the Basic Multilingual Plane: two units */
    }
    return n;
}

int64_t bd_media_long_paths(bd_catalog *cat, int64_t media_id, const char *root)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    char *connected = root ? NULL : bd_connected_root(cat, media_id);
    if (!root && !connected) {
        sqlite3_stmt *r;
        if (sqlite3_prepare_v2(cat->db, "SELECT last_root FROM media WHERE id=?", -1, &r, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(r, 1, media_id);
            if (sqlite3_step(r) == SQLITE_ROW && sqlite3_column_text(r, 0))
                connected = bd_strdup((const char *)sqlite3_column_text(r, 0));
            sqlite3_finalize(r);
        }
    }
    const char *at = root ? root : connected;
    char *dir = at && *at ? bd_media_catalog_dir(cat, at) : NULL;
    free(connected);
    if (!dir) return 0;
    int64_t prefix = utf16_length(dir) + 1; /* BRODALF\<id>\ under the root, and the separator after it */
    free(dir);
    sqlite3_stmt *q;
    /* A UTF-8 path has at least as many bytes as UTF-16 units: the bytes
     * pick out the copies that may be too long, then each is counted. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT path_on_media FROM copies WHERE media_id=?1 AND state='ok' AND length(CAST(path_on_media AS BLOB))>?2",
                           -1, &q, NULL) != SQLITE_OK) {
        bd_fail_db(cat, "count the long paths");
        return -1;
    }
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, BD_LONG_PATH - prefix);
    int64_t n = 0;
    while (bd_row(cat, q))
        if (prefix + utf16_length((const char *)sqlite3_column_text(q, 0)) > BD_LONG_PATH) n++;
    sqlite3_finalize(q);
    return cat->reads_failed == reads ? n : -1;
}

void bd_log_long_paths(bd_log_fn log, void *log_ctx, int64_t n, const char *label)
{
    if (n <= 0) return;
    char on[300];
    if (label) snprintf(on, sizeof(on), "\"%s\"", label);
    else snprintf(on, sizeof(on), "the drive");
    if (n == 1)
        bd_logf(log, log_ctx, "1 copy on %s has a full path there of more than 259 characters: File Explorer and some "
                              "other programs may not open or copy it by hand, but BRODALF restores it as usual",
                on);
    else
        bd_logf(log, log_ctx, "%lld copies on %s have a full path there of more than 259 characters: File Explorer and some "
                              "other programs may not open or copy them by hand, but BRODALF restores them as usual",
                (long long)n, on);
}

bd_status bd_media_check(bd_catalog *cat, int64_t media_id, bd_check_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_check_stats local;
    if (!stats) stats = &local;
    bd_cancel_reset(cat);
    bd_status s = check_copies(cat, media_id, CHECK_EVERY, 0, stats, log, log_ctx);
    if (s != BD_OK) return s;
    if (!stats->skipped) look_due_set(cat, media_id, 0);
    /* Every copy on the disk plugged in now was read: what it holds is
     * known, so a drive whose ID turned up on another disk counts again,
     * unless that other disk is still plugged in with the same ID. */
    if (bd_media_suspect(cat, media_id, NULL, NULL)) {
        char *other = NULL;
        int both = bd_media_twice_now(cat, media_id, &other);
        stats->twice = both;
        if (stats->skipped)
            bd_logf(log, log_ctx, "its copies count again once every copy on it is checked: enter the passphrase and check it again");
        else if (both)
            bd_logf(log, log_ctx, "the drive is still plugged in at %s too: unplug the one you do not keep as this drive, then check "
                                  "this one again", other);
        else {
            clear_suspect(cat, media_id);
            bd_logf(log, log_ctx, "every copy on the drive was checked, so what it holds is known: its copies count again");
        }
        free(other);
    }
    /* The newest copy of the catalog on the drive: the one Recover takes. */
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    newest_rev nr = {NULL};
    if (dir) bd_find_catalog_revisions(dir, newest_rev_cb, &nr);
    if (nr.path) {
        const char *name = nr.path + strlen(nr.path);
        while (name > nr.path && name[-1] != '/' && name[-1] != '\\') name--;
        stats->catalog_revision = 0;
        if (strncmp(name, "catalog-r", 9) == 0) stats->catalog_revision = strtoll(name + 9, NULL, 10);
        bd_status r = bd_catalog_copy_readable(cat, nr.path);
        if (r == BD_OK) {
            stats->catalog_copy = 1;
        } else if (r != BD_ERR_PASSPHRASE) {
            stats->catalog_copy = -1;
            bd_logf(log, log_ctx, "the newest copy of the catalog on the drive (revision %lld) is damaged: the next backup puts a new one there",
                    (long long)stats->catalog_revision);
            /* So that the next save is a new revision, under a new name. */
            bd_catalog_mark_changed(cat);
        }
    }
    free(nr.path);
    free(dir);
    free(root);
    leftovers(cat, media_id, 0, left_before_ms(cat, LEFT_ALL), &stats->leftovers, &stats->leftover_bytes);
    /* One is "1 half-written file" (critique 0.25.0, 31). */
    if (stats->leftovers == 1 && bd_media_needs_check(cat, media_id) == 1)
        bd_logf(log, log_ctx, "1 half-written file from a copy that stopped is on the drive (%lld bytes); it stays until the drive "
                "is checked", (long long)stats->leftover_bytes);
    else if (stats->leftovers == 1)
        bd_logf(log, log_ctx, "1 half-written file from a copy that stopped is on the drive (%lld bytes); it can be removed",
                (long long)stats->leftover_bytes);
    else if (stats->leftovers && bd_media_needs_check(cat, media_id) == 1)
        bd_logf(log, log_ctx,
                "%lld half-written files from a copy that stopped are on the drive (%lld bytes); they stay until the drive "
                "is checked",
                (long long)stats->leftovers, (long long)stats->leftover_bytes);
    else if (stats->leftovers)
        bd_logf(log, log_ctx, "%lld half-written files from a copy that stopped are on the drive (%lld bytes); they can be removed",
                (long long)stats->leftovers, (long long)stats->leftover_bytes);
    stats->long_paths = bd_media_long_paths(cat, media_id, NULL);
    bd_log_long_paths(log, log_ctx, stats->long_paths, NULL);
    return BD_OK;
}

bd_status bd_media_verify(bd_catalog *cat, int64_t media_id, int max_age_days,
                          bd_check_stats *stats, bd_log_fn log, void *log_ctx)
{
    int64_t due = max_age_days > 0 ? bd_now_ms() - (int64_t)max_age_days * 24 * 3600 * 1000 : INT64_MAX;
    bd_cancel_reset(cat);
    return check_copies(cat, media_id, CHECK_DUE, due, stats, log, log_ctx);
}

bd_status bd_media_verify_unread(bd_catalog *cat, int64_t media_id, bd_check_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_cancel_reset(cat);
    return check_copies(cat, media_id, CHECK_UNREAD, 0, stats, log, log_ctx);
}

/* The copies a check reads (?1 drive, ?2 mode, ?3 due before). */
#define CHECK_WHERE                                                                                     \
    " c.media_id=?1 AND (?2=0 OR (?2=1 AND (c.state='missing' OR COALESCE(c.last_full_check_ms,0)<?3))" \
    " OR (?2=2 AND c.last_full_check_ms IS NULL))"                                                       \
    /* Not the copies that went with a wipe (bd_media_erased) and were not  \
     * found since: they are known to be gone (critique 0.23.0, U122). */   \
    " AND NOT (c.state='missing' AND EXISTS(SELECT 1 FROM jobs jw WHERE jw.media_id=?1 AND jw.kind='wiped'" \
    " AND jw.finished_ms>=COALESCE(c.last_quick_check_ms,0) AND jw.finished_ms>=COALESCE(c.last_full_check_ms,0)))"

/* A check reads this many copies ahead at most, and one of up to
 * CHECK_SMALL whole into memory, a bigger one in blocks. */
enum { CHECK_AHEAD = 128, CHECK_THREADS = 16 };
#define CHECK_SMALL (1024 * 1024)

/* A copy a check reads back: what the catalog says, then what was found. */
typedef struct {
    bd_task task;
    struct check_reads *c;
    int asked; /* the drive was there when it was last asked for, after this was read */
    int64_t copy_id, stored_size;
    char *rel, *expected, *shown;
    int sealed, locked; /* locked: sealed, and no passphrase: not read */
    int found, got, hrc, hashed;
    bd_remote_stat st;
    char hash[BD_HASH_HEX_LEN + 1];
    char err[300];
} check_item;

typedef struct check_reads {
    bd_store *store;
    const uint8_t *key;
} check_reads;

static void check_items_free(check_item *items, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        free(items[i].rel);
        free(items[i].expected);
        free(items[i].shown);
        items[i].rel = items[i].expected = items[i].shown = NULL;
    }
}

/* Read a small copy back whole: check_read's answers. */
static void check_read_small(const check_reads *c, check_item *it, const char *path)
{
    size_t cap = (size_t)it->stored_size + 2 * BD_FRESH_ALIGN;
    uint8_t *mem = malloc(cap + BD_FRESH_ALIGN);
    if (!mem) {
        it->hashed = 1;
        it->hrc = -1;
        return;
    }
    uint8_t *buf = mem + (BD_FRESH_ALIGN - (uintptr_t)mem % BD_FRESH_ALIGN) % BD_FRESH_ALIGN;
    bd_stat_t fs;
    size_t got = 0;
    /* Read from the drive, not from what the PC kept of it when it was
     * written: a copy written just now counts as read back only if the
     * drive gives it back. */
    int rc = bd_read_small(path, 1, it->stored_size, buf, cap, &fs, &got);
    if (rc == 1 || (rc == 2 && !fs.is_file)) {
        it->found = 1;
    } else if (rc == -1) {
        it->found = -1;
        snprintf(it->err, sizeof(it->err), "cannot look at %s", path);
    } else {
        it->st.size = fs.size;
        it->st.mtime_ns = fs.mtime_ns;
        it->hashed = fs.size == it->stored_size;
        it->hrc = rc ? -1 : 0;
        if (!rc) {
            const uint8_t *data = buf;
            uint8_t *plain = NULL, h[32];
            if (it->sealed) {
                plain = malloc(got + 1);
                int64_t n = plain ? bd_unseal_mem(c->key, buf, got, plain) : -1;
                if (n < 0) it->hrc = (int)n;
                else got = (size_t)n;
                data = plain;
            }
            if (!it->hrc) {
                bd_hashfast(NULL, data, got, h);
                bd_hash_hex(h, it->hash);
            }
            if (plain) bd_wipe(plain, it->hrc ? 0 : got);
            free(plain);
        }
        if (it->hashed) bd_io_tick(it->stored_size);
    }
    free(mem);
}

/* Read one copy back (on a thread of a crew: nothing here touches the
 * catalog or the store's shared error text). */
static void check_read(bd_task *t)
{
    check_item *it = (check_item *)t;
    const check_reads *c = it->c;
    it->found = it->got = it->hrc = it->hashed = 0;
    it->hash[0] = it->err[0] = '\0';
    memset(&it->st, 0, sizeof(it->st));
    if (it->locked) return;
    if (bd_cancel_pending()) {
        /* As one stopped while it is read. */
        it->hashed = 1;
        it->hrc = -4;
        return;
    }
    char *path = c->store->ops->local_path(c->store, it->rel);
    if (!path) {
        it->found = -1;
        snprintf(it->err, sizeof(it->err), "out of memory");
        return;
    }
    if (it->stored_size >= 0 && it->stored_size <= CHECK_SMALL) {
        check_read_small(c, it, path);
        free(path);
        return;
    }
    bd_stat_t fs;
    int rc = bd_stat_ex(path, &fs);
    if (rc < 0) {
        it->found = -1;
        snprintf(it->err, sizeof(it->err), "cannot look at %s", path);
    } else if (rc != 0 || !fs.is_file) {
        it->found = 1;
    } else {
        it->st.size = fs.size;
        it->st.mtime_ns = fs.mtime_ns;
        if (fs.size == it->stored_size) {
            it->hashed = 1;
            it->hrc = bd_hash_copy_fresh(path, it->sealed ? c->key : NULL, it->hash, NULL);
        }
    }
    free(path);
}

/* How many copies are read at a time. A drive that turns is best read one
 * file after the other, in the order they lie there; one that does not
 * answers many at once as fast as one. What a drive is, it does not always
 * say (behind a USB adapter), so the depth begins at what is known and is
 * doubled as long as that reads clearly faster. */
typedef struct {
    int depth, most, settled;
    int big_alone; /* a big file is read on its own: two at once make a disk that turns seek */
    int64_t since;
    double done, best; /* work since; the best rate so far */
} read_depth;

static void depth_begin(read_depth *d, const char *root)
{
    memset(d, 0, sizeof(*d));
    d->since = bd_now_ms();
    bd_walk_media on = bd_walk_media_of(root);
    d->big_alone = on != BD_WALK_ON_SSD;
    switch (on) {
    case BD_WALK_ON_HDD: d->depth = 1; d->most = 4; break;
    case BD_WALK_ON_FAT: d->depth = 2; d->most = 8; break;
    default: d->depth = 4; d->most = CHECK_THREADS; break;
    }
}

/* bytes more were read. 1: the depth changed. */
static int depth_note(read_depth *d, int64_t bytes)
{
    if (d->settled) return 0;
    d->done += (double)bytes + 32768; /* a file costs what so many bytes do */
    int64_t ms = bd_now_ms() - d->since;
    if (ms < 400) return 0;
    double rate = d->done / (double)ms;
    int was = d->depth;
    if (rate > d->best * 1.15) {
        d->best = rate;
        if (d->depth >= d->most) d->settled = 1;
        else d->depth *= 2;
    } else {
        d->depth /= 2; /* the one before was as good */
        d->settled = 1;
    }
    d->done = 0;
    d->since = bd_now_ms();
    return d->depth != was;
}

/* A copy the catalog counts is not at its name, rel, but its temp file is
 * (bd_temp_name: rel.brodalf-tmp, or a short name, as it was written under): its rename into place
 * did not last (a power cut where a folder's new entry was not written
 * out). If that file is BRODALF's own (no copy row has its path, nor may
 * it be the copy of a file named like a temp file) and reads back as this
 * very version (expected), it takes its name now, never over a file, data
 * and name flushed (bd_settle_files). 1 if so, with *st its stat there. */
static int copy_from_temp(bd_catalog *cat, bd_store *store, int64_t media_id, const char *rel, const uint8_t *key,
                          const char *expected, bd_remote_stat *st)
{
    if (!store->ops->local_path) return 0;
    char *tmp_rel = bd_sprintf("%s" BD_TMP_MARKER, rel);
    {
        /* Or under the short name a long one is given (bd_temp_name). */
        char *full = tmp_rel ? store->ops->local_path(store, tmp_rel) : NULL;
        bd_stat_t fs;
        if (full && bd_stat(full, &fs) != 0) {
            free(tmp_rel);
            tmp_rel = bd_temp_name_short(rel, 0);
        }
        free(full);
    }
    char *dest = store->ops->local_path(store, rel);
    char *tmp = tmp_rel ? store->ops->local_path(store, tmp_rel) : NULL;
    int ours = 0, done = 0;
    bd_stat_t ts;
    if (tmp && dest && bd_stat(tmp, &ts) == 0 && ts.is_file && !ts.is_link) {
        /* Not a path a copy has, letter case aside. */
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE media_id=? AND path_on_media=?", -1, &q, NULL) == SQLITE_OK) {
            bd_copy_folds *folds = bd_copy_folds_new(cat, media_id, 0);
            ours = !bd_copy_claimed(cat, media_id, q, folds, tmp_rel);
            bd_copy_folds_free(folds);
            sqlite3_finalize(q);
        }
        char **names = NULL;
        size_t nn = 0;
        if (ours && (bd_tmp_names_load(cat, &names, &nn) != 0 || bd_tmp_name_may_be_copy(bd_rel_basename(tmp_rel), names, nn)))
            ours = 0;
        bd_tmp_names_free(names, nn);
    }
    char hash[BD_HASH_HEX_LEN + 1];
    if (ours && bd_hash_copy_fresh(tmp, key, hash, NULL) == 0 && strcmp(hash, expected) == 0) {
        int res = -1, err = 0;
        bd_settle_files(&tmp, &dest, 1, &res, &err);
        done = res == 0 && store->ops->stat(store, rel, st) == 0;
    }
    free(tmp_rel);
    free(dest);
    free(tmp);
    return done;
}

/* Did the user accept that this copy, of an older version or a deleted
 * file, is damaged or missing (bd_media_accept_old_bad)? */
static int old_accepted(bd_catalog *cat, int64_t copy_id)
{
    sqlite3_stmt *q;
    int yes = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies_accepted a JOIN copies c ON c.id=a.copy_id JOIN versions v ON v.id=c.version_id"
                                    " JOIN nodes n ON n.id=v.node_id WHERE a.copy_id=?1 AND (v.id IS NOT n.current_version_id OR n.deleted=1)",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, copy_id);
    yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

static bd_status check_copies(bd_catalog *cat, int64_t media_id, int mode, int64_t due_before,
                              bd_check_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_check_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));

    int encrypted = bd_media_encrypted(cat, media_id);
    if (encrypted && !cat->have_key)
        return bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to check an encrypted drive");
    bd_store *store = bd_store_open(cat, media_id);
    if (!store) return BD_ERR_NOT_FOUND;
    int hide = bd_media_hides_names(cat, media_id, NULL);
    /* An extra place is not called a drive in what the check says (U64). */
    int place = 0;
    {
        sqlite3_stmt *p;
        if (sqlite3_prepare_v2(cat->db, "SELECT secondary FROM media WHERE id=?", -1, &p, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(p, 1, media_id);
            if (sqlite3_step(p) == SQLITE_ROW) place = sqlite3_column_int(p, 0) != 0;
            sqlite3_finalize(p);
        }
    }

    sqlite3_stmt *q = NULL, *u = NULL;
    bd_status s = BD_OK;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT c.id, c.path_on_media, c.stored_size, c.stored_mtime_ns, v.hash, c.state, c.encrypted,"
                           " COALESCE(s.name || '/' || n.rel_path, c.path_on_media)"
                           " FROM copies c JOIN versions v ON v.id=c.version_id"
                           " LEFT JOIN nodes n ON n.id=v.node_id LEFT JOIN sources s ON s.id=n.source_id WHERE" CHECK_WHERE
                           " ORDER BY c.path_on_media",
                           -1, &q, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db,
                           "UPDATE copies SET state='ok', stored_mtime_ns=?, last_quick_check_ms=?, last_full_check_ms=? WHERE id=?",
                           -1, &u, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "prepare drive check");
        goto done;
    }
    /* Totals for the progress bar. */
    sqlite3_stmt *t;
    int64_t total_files = 0, total_bytes = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*), COALESCE(SUM(c.stored_size),0) FROM copies c WHERE" CHECK_WHERE, -1, &t,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_int64(t, 1, media_id);
        sqlite3_bind_int(t, 2, mode);
        sqlite3_bind_int64(t, 3, due_before);
        if (sqlite3_step(t) == SQLITE_ROW) {
            total_files = sqlite3_column_int64(t, 0);
            total_bytes = sqlite3_column_int64(t, 1);
        }
        sqlite3_finalize(t);
    }
    /* Nothing due: nothing is read, so no check is recorded that found
     * nothing wrong (critique 0.26.0, 33). */
    if (!total_files && mode != CHECK_EVERY) goto done;
    bd_progress_begin(cat, mode == CHECK_EVERY ? "check" : "verify", total_files, total_bytes);
    int64_t job = bd_job_start(cat, mode == CHECK_EVERY ? "check" : "read back", media_id);

    if (bd_exec(cat, "BEGIN") != 0) { s = bd_fail_db(cat, "begin drive check"); goto done; }
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int(q, 2, mode);
    sqlite3_bind_int64(q, 3, due_before);
    int64_t now = bd_now_ms();
    int cancelled = 0, gone = 0;
    /* Copies found missing or damaged are recorded at the end, and only if
     * the drive is still there then: a drive that drops out halfway leaves
     * every copy as it was. */
    bd_copy_marks marks = {NULL, 0, 0};
    /* The copies are read back several at once (check_read, on a crew:
     * small files cost the system more per file than per byte), and what was
     * found is taken in the catalog's order, one by one, as if each had just
     * been read. No more are read ahead than were looked at before, so a
     * drive that goes in the first few files is noticed after a few, as it
     * was when they were read one at a time. */
    check_item *items = calloc(CHECK_AHEAD, sizeof(*items));
    bd_crew *crew = bd_crew_new(total_files > 1 ? CHECK_THREADS : 0, bd_option_get(cat, "low_priority"));
    check_reads cr = {store, cat->key};
    read_depth depth;
    {
        char *at = store->ops->local_path ? store->ops->local_path(store, "") : NULL;
        depth_begin(&depth, at ? at : "");
        free(at);
    }
    bd_crew_use(crew, depth.depth);
    int more = items != NULL, row = 0; /* row: q stands on one not yet taken */
    size_t head = 0, tail = 0; /* items[head..tail), a ring */
    if (!items) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    while (s == BD_OK) {
        size_t ahead = (size_t)depth.depth * 8;
        if (ahead < 32) ahead = 32; /* also what one question whether the drive is there answers for */
        if (ahead > head + 1) ahead = head + 1;
        if (ahead > CHECK_AHEAD) ahead = CHECK_AHEAD;
        if (head < tail && depth.big_alone && items[head % CHECK_AHEAD].stored_size > CHECK_SMALL) ahead = 1;
        while (more && tail - head < ahead) {
            if (!row && sqlite3_step(q) != SQLITE_ROW) { more = 0; break; }
            row = 1;
            int big = depth.big_alone && sqlite3_column_int64(q, 2) > CHECK_SMALL;
            if (big && head != tail) break;
            row = 0;
            check_item *it = &items[tail % CHECK_AHEAD];
            memset(it, 0, sizeof(*it));
            it->task.fn = check_read;
            it->c = &cr;
            it->copy_id = sqlite3_column_int64(q, 0);
            it->rel = bd_strdup((const char *)sqlite3_column_text(q, 1));
            it->stored_size = sqlite3_column_int64(q, 2);
            it->expected = bd_strdup((const char *)sqlite3_column_text(q, 4));
            /* What the user knows the file as: on a drive that hides
             * names the path there means nothing to them. */
            it->shown = bd_strdup((const char *)sqlite3_column_text(q, hide ? 7 : 1));
            /* On a plain drive, copies of folders set to be encrypted
             * are sealed one by one. Without the passphrase they are
             * left as they were and counted as skipped. */
            it->sealed = encrypted || sqlite3_column_int(q, 6);
            it->locked = it->sealed && !cat->have_key;
            if (!it->rel || !it->expected || !it->shown) {
                check_items_free(it, 1);
                s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
                break;
            }
            tail++;
            bd_crew_put(crew, &it->task);
            if (big) break;
        }
        if (s != BD_OK || head == tail) break;
        if (bd_cancelled(cat)) { cancelled = 1; break; }
        /* Its result is taken in; the loop ends with a break. */
        check_item *it = &items[head % CHECK_AHEAD];
        bd_crew_wait(crew, &it->task);
        int done = 0;
        for (; !done; done = 1) {
            if (bd_cancelled(cat)) { cancelled = 1; break; }
            const char *expected = it->expected, *shown = it->shown;
            int64_t copy_id = it->copy_id, stored_size = it->stored_size;
            if (it->locked) {
                stats->copies++;
                stats->skipped++;
                if (stats->skipped == 1) bd_logf(log, log_ctx, "encrypted copies are skipped: enter the passphrase to check them too");
                continue;
            }
            stats->copies++;
            bd_report_file(cat, stats->copies, shown, stored_size);

            bd_remote_stat st = it->st;
            int found = it->found;
            int got = it->got, hrc = it->hrc, hashed = it->hashed;
            const char *hash = it->hash;
            if (hashed) {
                stats->rehashed++;
                if (hrc == -4) {
                    /* Stopped halfway through reading it: leave it as it was. */
                    stats->copies--;
                    stats->rehashed--;
                    cancelled = 1;
                    break;
                }
            }
            int good = hashed && got == 0 && hrc == 0 && strcmp(hash, expected) == 0;
            /* Whether the drive is still there is asked once those on their
             * way are read: the answer holds for all of them. */
            if (!good && !it->asked) {
                for (size_t k = head + 1; k < tail; k++) bd_crew_wait(crew, &items[k % CHECK_AHEAD].task);
                if (bd_media_present(cat, media_id))
                    for (size_t k = head; k < tail; k++) items[k % CHECK_AHEAD].asked = 1;
            }
            if (!good && !it->asked) {
                /* Not there, or not readable, because the drive itself went
                 * (or another one is there now): not this copy's fault. */
                stats->copies--;
                if (hashed) stats->rehashed--;
                gone = 1;
                break;
            }
            if (found < 0 || got < 0) {
                /* Could not look: leave the copy as it was. */
                bd_logf(log, log_ctx, "cannot check %s: %s", shown, it->err);
                stats->skipped++;
                continue;
            }
            if (good) {
                stats->ok++;
                sqlite3_reset(u);
                sqlite3_bind_int64(u, 1, st.mtime_ns);
                sqlite3_bind_int64(u, 2, now);
                sqlite3_bind_int64(u, 3, now);
                sqlite3_bind_int64(u, 4, copy_id);
                if (sqlite3_step(u) != SQLITE_DONE) { s = bd_fail_db(cat, "record drive check"); break; }
                continue;
            }
            int missing = found == 1 || got == 1;
            if (missing && copy_from_temp(cat, store, media_id, it->rel, it->sealed ? cat->key : NULL, expected, &st)) {
                stats->ok++;
                bd_logf(log, log_ctx, "the copy was on the drive under its temp name (it had not taken its own name for good); "
                                      "it has it now: %s", shown);
                sqlite3_reset(u);
                sqlite3_bind_int64(u, 1, st.mtime_ns);
                sqlite3_bind_int64(u, 2, now);
                sqlite3_bind_int64(u, 3, now);
                sqlite3_bind_int64(u, 4, copy_id);
                if (sqlite3_step(u) != SQLITE_DONE) { s = bd_fail_db(cat, "record drive check"); break; }
                continue;
            }
            if (old_accepted(cat, copy_id)) stats->accepted++;
            else if (missing) { stats->missing++; bd_logf(log, log_ctx, place ? "missing on the extra place: %s" : "missing on drive: %s", shown); }
            else { stats->bad++; bd_logf(log, log_ctx, place ? "damaged on the extra place: %s" : "damaged on drive: %s", shown); }
            if (bd_copy_marks_add(&marks, copy_id, media_id, !missing, hashed && !missing) != 0) {
                s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
                break;
            }
        }
        if (!done) break;
        if (it->hashed && depth_note(&depth, it->stored_size)) bd_crew_use(crew, depth.depth);
        check_items_free(it, 1);
        head++;
    }
    bd_crew_free(crew);
    for (; head < tail; head++) check_items_free(&items[head % CHECK_AHEAD], 1);
    free(items);
    sqlite3_reset(q);
    if (s == BD_OK && !gone) {
        int64_t dropped = bd_copy_marks_apply(cat, &marks);
        if (dropped < 0) s = bd_fail_db(cat, "record drive check");
        else if (dropped > 0) gone = 1;
        else if (!cancelled) bd_plain_left_check(cat, store, media_id);
    }
    bd_copy_marks_free(&marks);
    /* One that reads well again is accepted no longer. */
    if (s == BD_OK && !gone)
        bd_exec(cat, "DELETE FROM copies_accepted WHERE copy_id IN (SELECT a.copy_id FROM copies_accepted a JOIN copies c"
                     " ON c.id=a.copy_id WHERE c.state='ok')");
    if (s == BD_OK && gone) {
        stats->missing = stats->bad = stats->accepted = 0;
        char *label = bd_media_label_of(cat, media_id);
        if (label) bd_logf(log, log_ctx, "\"%s\" stopped answering or was unplugged: nothing on it was marked missing or damaged", label);
        free(label);
        s = BD_ERR_DRIVE_GONE;
    }
    /* Copies checked before a stop keep what was found. */
    if ((s == BD_OK || s == BD_ERR_DRIVE_GONE) && bd_exec(cat, "COMMIT") != 0) s = bd_fail_db(cat, "commit drive check");
    if (s != BD_OK && s != BD_ERR_DRIVE_GONE) bd_exec(cat, "ROLLBACK");
    if (s == BD_ERR_DRIVE_GONE)
        s = bd_fail_drive_gone(cat, media_id,
                               mode != CHECK_EVERY ? "\"%s\" stopped answering or was unplugged during the read-back, so nothing on it was marked"
                                           " missing or damaged; plug it in again and run the read-back again"
                                         : "\"%s\" stopped answering or was unplugged during the check, so nothing on it was marked"
                                           " missing or damaged; plug it in again and run the check again",
                               NULL);
    if (s == BD_OK && cancelled) s = bd_fail_cancelled(cat);
    bd_report(cat, stats->copies, NULL, 1);
    bd_progress_end(cat);
    /* "locked": nothing found wrong, but encrypted copies were left
     * unread for want of the passphrase, so not "done" (full pass 0.23.0,
     * U100). */
    /* Copies it did not read are looked for by name at least. */
    if (s == BD_OK && mode != CHECK_EVERY && stats->missing) {
        char *at = bd_connected_root(cat, media_id);
        if (at) bd_media_look_copies(cat, media_id, at, log, log_ctx);
        free(at);
    }
    bd_job_finish(cat, job,
                  s == BD_ERR_CANCELLED       ? "stopped"
                  : s != BD_OK                ? "failed"
                  : stats->bad || stats->missing ? "partial"
                  : stats->skipped           ? "locked"
                                              : "done",
                  stats->copies, stats->bad + stats->missing, 0);
done:
    sqlite3_finalize(q);
    sqlite3_finalize(u);
    bd_store_close(store);
    return s;
}

int bd_media_encrypted(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int enc = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT encrypted FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) enc = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return enc;
}

int64_t bd_media_sealed_copies(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*) FROM copies c JOIN media m ON m.id=c.media_id WHERE c.media_id=?"
                           " AND (c.encrypted=1 OR m.encrypted=1)",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* The catalog's copy on an encrypted drive is always encrypted. */
static bd_status put_catalog_copy(bd_catalog *cat, int64_t media_id, char *name_out, size_t name_cap);

/* Whether the copy rel on the drive was made by this database: 1 the same
 * save (its save id), or, saved by an older BRODALF, neither has one; 0
 * another copy of this database saved it; -1 it cannot be read to tell. */
static int copy_is_ours(bd_catalog *cat, int64_t media_id, const char *rel)
{
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    char *path = dir ? bd_path_join(dir, rel) : NULL;
    char mine[40], theirs[40];
    int have_mine = bd_catalog_save_id(cat, mine, sizeof(mine));
    bd_status s = path ? bd_catalog_copy_meta(cat, path, "save_id", theirs, sizeof(theirs)) : BD_ERR_NOMEM;
    int ours = s == BD_OK ? have_mine && strcmp(mine, theirs) == 0 : s == BD_ERR_NOT_FOUND ? !have_mine : -1;
    free(path);
    free(dir);
    free(root);
    return ours;
}

/* Copies this session put beside another copy of the same revision. */
static void note_copy_clash(bd_catalog *cat, int64_t media_id, long long rev, const char *name)
{
    sqlite3_stmt *q;
    bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS copy_clash(media_id INTEGER PRIMARY KEY, revision INTEGER NOT NULL, name TEXT NOT NULL);");
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.copy_clash(media_id, revision, name) VALUES(?,?,?)", -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, rev);
    sqlite3_bind_text(q, 3, name, -1, SQLITE_TRANSIENT);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

typedef struct {
    bd_drive_catalog *out;
    int64_t at_newest;
    const char *damaged; /* setting damaged_db_copies: copies found damaged, as " <revision>@<written ms>" */
} compare_ctx;

/* A copy of the database that did not open when it was recovered from:
 * left out of what a drive's newest copy is (catalog_compare), so no hint
 * sends the user back to it (full pass 0.23.0, U31). */
static int copy_known_damaged(const char *list, int64_t revision, int64_t written_ms)
{
    char one[64];
    snprintf(one, sizeof(one), " %lld@%lld ", (long long)revision, (long long)written_ms);
    return list && strstr(list, one) != NULL;
}

int bd_catalog_copy_is_damaged(bd_catalog *cat, int64_t revision, int64_t written_ms)
{
    char list[2048] = "";
    return bd_setting_get(cat, "damaged_db_copies", list, sizeof(list)) && copy_known_damaged(list, revision, written_ms);
}

void bd_catalog_copy_damaged(bd_catalog *cat, int64_t revision, int64_t written_ms)
{
    char list[2048] = " ", one[64];
    if (!bd_setting_get(cat, "damaged_db_copies", list, sizeof(list)) || !list[0]) snprintf(list, sizeof(list), " ");
    if (copy_known_damaged(list, revision, written_ms)) return;
    snprintf(one, sizeof(one), "%lld@%lld ", (long long)revision, (long long)written_ms);
    /* The last few are enough: the oldest are forgotten. */
    while (strlen(list) + strlen(one) >= sizeof(list)) {
        char *next = strchr(list + 1, ' ');
        if (!next) { snprintf(list, sizeof(list), " "); break; }
        memmove(list, next, strlen(next) + 1);
    }
    strncat(list, one, sizeof(list) - strlen(list) - 1);
    bd_setting_set(cat, "damaged_db_copies", list);
}

/* Newest first: the first one and how many share its revision. */
static int compare_cb(void *ctx, const bd_catalog_copy_info *info)
{
    compare_ctx *c = ctx;
    if (copy_known_damaged(c->damaged, info->revision, info->saved_ms)) return 0;
    if (!c->out->path) {
        c->out->path = bd_strdup(info->path);
        c->out->revision = info->revision;
        c->out->written_ms = info->saved_ms;
    } else if (info->revision != c->out->revision) {
        return 1;
    }
    c->at_newest++;
    return 0;
}

static int64_t recorded_copy_revision(bd_catalog *cat, int64_t media_id);

/* When the open database's own save of that revision was made, from the
 * saves it remembers (save_ids); 0 when it does not remember one. */
static int64_t own_save_ms(bd_catalog *cat, int64_t revision)
{
    sqlite3_stmt *q;
    int64_t ms = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT MIN(saved_ms) FROM save_ids WHERE revision=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, revision);
    if (sqlite3_step(q) == SQLITE_ROW) ms = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return ms;
}

/* Who saved the drive's newest copy of the database, dc: 1 the open
 * database or one it was saved from, 0 another copy of it, -1 it cannot be
 * told, -3 it is encrypted and the passphrase is not entered, and the open
 * database has no record of putting it there. What the database records
 * says first: it put a copy of that revision or a later one there (records
 * travel with the database, so its earlier saves' are there too). Past
 * that, the copy's save id is read (once a session for each copy) and
 * looked for among the database's own saves. A locked copy written to the
 * drive before the open database made its own save of that revision is
 * another copy's too: that much is told without the passphrase (full pass
 * 0.23.0, U99). */
static int newest_copy_origin(bd_catalog *cat, int64_t media_id, const bd_drive_catalog *dc, int separate, int64_t *saved_ms)
{
    *saved_ms = dc->written_ms; /* the file's time, unless the copy says */
    /* Two copies of that revision: the records cannot say which is whose. */
    int64_t rec = separate ? 0 : recorded_copy_revision(cat, media_id);
    if (rec > 0 && dc->revision <= rec) return 1;
    sqlite3_stmt *q;
    int own = -2;
    bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS copy_origin(path TEXT PRIMARY KEY, written_ms INTEGER NOT NULL,"
                 " own INTEGER NOT NULL, saved_ms INTEGER NOT NULL);");
    if (sqlite3_prepare_v2(cat->db, "SELECT own, saved_ms FROM temp.copy_origin WHERE path=? AND written_ms=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, dc->path, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 2, dc->written_ms);
        if (sqlite3_step(q) == SQLITE_ROW) {
            own = sqlite3_column_int(q, 0);
            *saved_ms = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    if (own != -2) return own;
    char theirs[40], mine[40];
    char keep[sizeof(cat->err)];
    memcpy(keep, cat->err, sizeof(keep)); /* a copy that cannot be read is no error of the caller's */
    bd_status s = bd_catalog_copy_meta(cat, dc->path, "save_id", theirs, sizeof(theirs));
    memcpy(cat->err, keep, sizeof(keep));
    if (s == BD_ERR_PASSPHRASE) {
        /* Some leeway for a drive's coarse file times (FAT keeps 2 s). */
        int64_t mine_ms = own_save_ms(cat, dc->revision);
        own = mine_ms > 0 && dc->written_ms > 0 && dc->written_ms + 5000 < mine_ms ? 0 : -3;
    } else if (s != BD_OK) own = -1; /* saved by 0.14.0 or older, or unreadable */
    else if (bd_catalog_save_id(cat, mine, sizeof(mine)) && strcmp(mine, theirs) == 0) own = 1;
    else own = bd_catalog_own_save(cat, theirs, dc->revision);
    if (own == 0 && s == BD_OK) {
        char when[32];
        if (bd_catalog_copy_meta(cat, dc->path, "saved_ms", when, sizeof(when)) == BD_OK && atoll(when) > 0) *saved_ms = atoll(when);
        memcpy(cat->err, keep, sizeof(keep));
    }
    /* Locked: the answer may change once the passphrase is entered. */
    if (own != -3 &&
        sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.copy_origin(path, written_ms, own, saved_ms) VALUES(?,?,?,?)", -1, &q, NULL) ==
            SQLITE_OK) {
        sqlite3_bind_text(q, 1, dc->path, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 2, dc->written_ms);
        sqlite3_bind_int(q, 3, own);
        sqlite3_bind_int64(q, 4, *saved_ms);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    return own;
}

/* ---- Another line's higher numbers on a drive -------------------------- */

/* A database recovered from an older copy goes on counting from there. On
 * a drive that holds the copies of the line it left, with higher numbers,
 * its own would sort below them, and whatever takes the highest number for
 * the newest (an older BRODALF, the lists' own words, a person) would take
 * the line left behind. So a backup to such a drive goes on above them
 * (critique 0.26.0, 4). Only past a copy that is another line's for sure
 * and was saved before this database's last save. The setting
 * "other_line.<media id>" keeps "<that copy's revision> <this one's then>":
 * the note that the drive holds another line's copies goes on for as many
 * saves as it would have taken to pass them. */
typedef struct { int64_t revision; char *path; int64_t written_ms; int64_t want; } high_copy;

static int high_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    high_copy *h = ctx;
    if (h->want && info->revision != h->want) return info->revision < h->want;
    h->revision = info->revision;
    h->written_ms = info->saved_ms;
    h->path = bd_strdup(info->path);
    return 1; /* newest first */
}

static high_copy drive_copy(bd_catalog *cat, int64_t media_id, int64_t want)
{
    high_copy h = {0, NULL, 0, want};
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    if (dir) bd_find_catalog_revisions(dir, high_copy_cb, &h);
    free(dir);
    free(root);
    return h;
}

/* 1 when the catalog's next save was put above another line's copies on
 * the drive. */
static int pass_other_line(bd_catalog *cat, int64_t media_id)
{
    int64_t mine = bd_catalog_revision(cat), next = mine + (bd_catalog_unsaved(cat) ? 1 : 0), rev = 0, ms = 0;
    high_copy h = drive_copy(cat, media_id, 0);
    int passed = 0;
    if (h.path && h.revision > next && bd_catalog_copy_line(cat, h.path, &rev, &ms) == 0 && ms > 0 && ms < bd_catalog_saved_ms(cat)) {
        char key[48], v[64];
        snprintf(key, sizeof(key), "other_line.%lld", (long long)media_id);
        snprintf(v, sizeof(v), "%lld %lld", (long long)h.revision, (long long)mine);
        passed = bd_setting_set(cat, key, v) == 0 && bd_catalog_revision_past(cat, h.revision) == 0;
        if (passed)
            bd_applog("the drive holds revision %lld of another line of this database: this one goes on above it, from revision %lld",
                      (long long)h.revision, (long long)mine);
    }
    free(h.path);
    return passed;
}

/* The other line's copy this database went on above (pass_other_line), for
 * as long as it is noted; h.path NULL when there is none. */
static high_copy passed_line_copy(bd_catalog *cat, int64_t media_id)
{
    high_copy none = {0, NULL, 0, 0};
    char key[48], v[64];
    long long theirs = 0, then = 0;
    snprintf(key, sizeof(key), "other_line.%lld", (long long)media_id);
    if (!bd_setting_get(cat, key, v, sizeof(v)) || sscanf(v, "%lld %lld", &theirs, &then) != 2) return none;
    if (bd_catalog_revision(cat) - theirs > theirs - then) return none;
    return drive_copy(cat, media_id, theirs);
}

void bd_catalog_copy_is_own(bd_catalog *cat, const char *path, int64_t revision)
{
    char *dir = path && revision > 0 ? bd_strdup(path) : NULL;
    size_t n = dir ? strlen(dir) : 0;
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\') n--;
    if (n > 0) dir[n] = '\0';
    char *id = n ? bd_path_join(dir, BD_MEDIA_FILE) : NULL;
    bd_media_file mf;
    bd_stat_t st;
    sqlite3_stmt *q;
    if (id && bd_media_file_read(id, &mf) == 0 && strcmp(mf.catalog_uuid, cat->uuid) == 0 && bd_stat(path, &st) == 0 &&
        sqlite3_prepare_v2(cat->db,
                           "INSERT INTO media_catalog(media_id, revision, written_ms) SELECT id, ?2, ?3 FROM media"
                           " WHERE uuid=?1 COLLATE NOCASE"
                           " ON CONFLICT(media_id) DO UPDATE SET revision=excluded.revision, written_ms=excluded.written_ms"
                           " WHERE COALESCE(media_catalog.revision,0)<excluded.revision",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, mf.media_uuid, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 2, revision);
        sqlite3_bind_int64(q, 3, st.mtime_ns / 1000000);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    free(id);
    free(dir);
}

static bd_status catalog_compare(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out, int origin)
{
    memset(out, 0, sizeof(*out));
    out->revision = -1;
    out->open_revision = bd_catalog_revision(cat);
    out->open_saved_ms = bd_catalog_saved_ms(cat);
    if (!out->open_saved_ms) {
        bd_stat_t st;
        if (bd_stat(cat->path, &st) == 0) out->open_saved_ms = st.mtime_ns / 1000000;
    }
    char *root = bd_connected_root(cat, media_id);
    if (!root) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    char *dir = bd_media_catalog_dir(cat, root);
    char damaged[2048] = "";
    bd_setting_get(cat, "damaged_db_copies", damaged, sizeof(damaged));
    compare_ctx c = {out, 0, damaged};
    if (dir) bd_find_catalog_revisions(dir, compare_cb, &c);
    free(dir);
    free(root);
    if (out->path) {
        out->newer = out->revision > out->open_revision;
        out->separate = c.at_newest > 1;
        /* Not the open database's own, whatever its number: a copy recovered
         * from an older drive passes a newer drive's revision after a few
         * saves, and its number no longer tells. */
        if (origin) {
            int64_t saved;
            int own = newest_copy_origin(cat, media_id, out, out->separate, &saved);
            /* Saved before the open one, under a higher number: another
             * line's, whoever it does not say (saved by 0.14.0 or older). */
            if (own != 1 && out->newer && saved > 0 && saved + 5000 < out->open_saved_ms) {
                if (own == -1) own = 0;
                out->newer = 0;
            }
            out->other_copy = own == 0;
            out->other_copy_locked = own == -3;
            high_copy h = {0, NULL, 0, 0};
            if (own == 1 && !out->newer) h = passed_line_copy(cat, media_id);
            if (h.path) {
                free(out->path);
                out->path = h.path;
                out->revision = h.revision;
                out->written_ms = h.written_ms;
                out->other_copy = 1;
            }
        }
    }
    return BD_OK;
}

bd_status bd_media_catalog_compare(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out)
{
    return catalog_compare(cat, media_id, out, 1);
}

bd_status bd_media_catalog_newest(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out)
{
    return catalog_compare(cat, media_id, out, 0);
}

int bd_media_copy_clash(bd_catalog *cat, int64_t media_id, int64_t *revision)
{
    sqlite3_stmt *q;
    int found = 0;
    if (revision) *revision = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT revision FROM temp.copy_clash WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        found = 1;
        if (revision) *revision = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    return found;
}

/* What became of the copies of the database put on the drives this
 * session; kept in media_catalog by bd_media_record_catalog_copies. */
#define COPY_RESULT_TABLE \
    "CREATE TEMP TABLE IF NOT EXISTS copy_result(media_id INTEGER PRIMARY KEY, revision INTEGER NOT NULL," \
    " at_ms INTEGER NOT NULL, ok INTEGER NOT NULL, own_db_copies INTEGER, own_db_bytes INTEGER, own_db_newest INTEGER," \
    " own_db_plain INTEGER, own_db_old_key INTEGER, own_other_bytes INTEGER, own_ms INTEGER);"

static void note_copy_result(bd_catalog *cat, int64_t media_id, int64_t rev, int ok)
{
    sqlite3_stmt *q;
    bd_exec(cat, COPY_RESULT_TABLE);
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.copy_result(media_id, revision, at_ms, ok) VALUES(?,?,?,?)", -1, &q,
                           NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, rev);
    sqlite3_bind_int64(q, 3, bd_now_ms());
    sqlite3_bind_int(q, 4, ok);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

void bd_media_record_catalog_copies(bd_catalog *cat)
{
    if (!cat || !cat->db || !sqlite3_get_autocommit(cat->db)) return; /* not inside another transaction */
    sqlite3_stmt *q;
    bd_exec(cat, COPY_RESULT_TABLE);
    int any = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM temp.copy_result LIMIT 1", -1, &q, NULL) == SQLITE_OK) {
        any = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    if (!any) return;
    int was_saved = cat->changes == cat->saved_changes || (cat->copies_noted_at && cat->changes == cat->copies_noted_at);
    int64_t before = cat->changes;
    /* A failed copy is saved even with nothing else to save: the drive's
     * problem must not be forgotten (bd_catalog_save_changes). */
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM temp.copy_result WHERE ok=0 LIMIT 1", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) cat->failure_noted = 1;
        sqlite3_finalize(q);
    }
    bd_exec(cat, "BEGIN;"
                 "INSERT OR IGNORE INTO media_catalog(media_id) SELECT media_id FROM temp.copy_result r"
                 " WHERE EXISTS(SELECT 1 FROM media m WHERE m.id=r.media_id);"
                 "UPDATE media_catalog SET"
                 " revision=(SELECT r.revision FROM temp.copy_result r WHERE r.media_id=media_catalog.media_id),"
                 " written_ms=(SELECT r.at_ms FROM temp.copy_result r WHERE r.media_id=media_catalog.media_id),"
                 " failed_ms=NULL, failed_revision=NULL"
                 " WHERE media_id IN (SELECT media_id FROM temp.copy_result WHERE ok<>0);"
                 "UPDATE media_catalog SET"
                 " own_db_copies=r.own_db_copies, own_db_bytes=r.own_db_bytes, own_db_newest=r.own_db_newest,"
                 " own_db_plain=r.own_db_plain, own_db_old_key=r.own_db_old_key, own_other_bytes=r.own_other_bytes, own_ms=r.own_ms"
                 " FROM temp.copy_result r WHERE r.media_id=media_catalog.media_id AND r.own_ms IS NOT NULL;"
                 "UPDATE media_catalog SET"
                 " failed_ms=(SELECT r.at_ms FROM temp.copy_result r WHERE r.media_id=media_catalog.media_id),"
                 " failed_revision=(SELECT r.revision FROM temp.copy_result r WHERE r.media_id=media_catalog.media_id)"
                 " WHERE media_id IN (SELECT media_id FROM temp.copy_result WHERE ok=0);"
                 "DELETE FROM temp.copy_result;"
                 "COMMIT;");
    if (sqlite3_get_autocommit(cat->db) == 0) bd_exec(cat, "ROLLBACK");
    cat->copies_noted_at = was_saved ? cat->changes : 0;
    bd_catalog_noted(cat, before);
}

/* This database put its copy of revision rev on the drive: this session,
 * or recorded before (a record is always of an earlier revision than the
 * database holding it, so another copy of the database has none for its
 * later revisions). Nothing on the drive needs reading to tell. */
static int wrote_revision(bd_catalog *cat, int64_t media_id, int64_t rev)
{
    sqlite3_stmt *q;
    int yes = 0;
    bd_exec(cat, COPY_RESULT_TABLE);
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT 1 FROM temp.copy_result WHERE media_id=?1 AND revision=?2 AND ok<>0"
                           " UNION ALL SELECT 1 FROM media_catalog WHERE media_id=?1 AND revision=?2",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int64(q, 2, rev);
        yes = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    return yes;
}

/* The newest revision of the database this database (or one it was saved
 * from) put on the drive: this session or recorded before. 0 when none. */
static int64_t recorded_copy_revision(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t rev = 0;
    bd_exec(cat, COPY_RESULT_TABLE);
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT MAX(r) FROM (SELECT revision AS r FROM temp.copy_result WHERE media_id=?1 AND ok<>0"
                           " UNION ALL SELECT revision FROM media_catalog WHERE media_id=?1)",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) rev = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    return rev;
}

/* The newest revision of the database known to be on the drive: put there
 * this session or recorded before, or, on a drive plugged in now, read
 * from the names of the copies there. 0 when none is known. */
static int64_t known_copy_revision(bd_catalog *cat, int64_t media_id)
{
    int64_t rev = recorded_copy_revision(cat, media_id);
    char *root = bd_connected_root(cat, media_id);
    bd_drive_catalog dc;
    if (root && bd_media_catalog_newest(cat, media_id, &dc) == BD_OK) {
        if (dc.revision > rev) rev = dc.revision;
        free(dc.path);
    }
    free(root);
    return rev;
}

/* The copy of the database written to a plugged-in drive last: by its
 * file's time, not its number, which another line of the database may have
 * driven higher (critique 0.26.0, 4). */
typedef struct { char *path; int64_t ms; const char *damaged; } last_copy;

static int last_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    last_copy *l = ctx;
    if ((l->path && info->saved_ms <= l->ms) || copy_known_damaged(l->damaged, info->revision, info->saved_ms)) return 0;
    free(l->path);
    l->path = bd_strdup(info->path);
    l->ms = info->saved_ms;
    return 0;
}

static char *last_copy_on(bd_catalog *cat, int64_t media_id)
{
    char damaged[2048] = "";
    last_copy l = {NULL, 0, damaged};
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    bd_setting_get(cat, "damaged_db_copies", damaged, sizeof(damaged));
    if (dir) bd_find_catalog_revisions(dir, last_copy_cb, &l);
    free(dir);
    free(root);
    return l.path;
}

/* The key as the open database holds it, wrapped by the passphrase or the
 * recovery key of now; 0 none. */
static int block_now(bd_catalog *cat, int recovery, uint8_t block[BD_KEY_BLOCK])
{
    return (recovery ? bd_catalog_recovery_block(cat, block) : bd_catalog_key_block(cat, block)) == 0;
}

int bd_media_copy_has_key(bd_catalog *cat, int64_t media_id, int recovery)
{
    /* The key itself tells, on a drive plugged in: the revisions of two
     * lines of the database do not compare. */
    uint8_t now[BD_KEY_BLOCK], there[BD_KEY_BLOCK];
    char *path = block_now(cat, recovery, now) ? last_copy_on(cat, media_id) : NULL;
    int has = path ? bd_catalog_copy_block(path, recovery, there, NULL) : -1;
    free(path);
    if (has >= 0) return has && memcmp(now, there, sizeof(now)) == 0;
    char v[32];
    int64_t since = bd_setting_get(cat, recovery ? "recovery_key_rev" : "passphrase_rev", v, sizeof(v)) ? atoll(v) : 0;
    int64_t rev = known_copy_revision(cat, media_id);
    if (rev <= 0) return -1;
    return rev >= since;
}

/* The drive has encrypted copies of files. */
static int has_encrypted_copies(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int any = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE media_id=? AND encrypted<>0 AND state='ok' LIMIT 1", -1, &q, NULL) ==
        SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        any = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    return any;
}

int bd_media_opens_with_earlier(bd_catalog *cat, int64_t media_id, int recovery)
{
    uint8_t now[BD_KEY_BLOCK], there[BD_KEY_BLOCK];
    if (!block_now(cat, recovery, now)) return 0;
    char *path = last_copy_on(cat, media_id);
    int known = path != NULL, sealed = known && bd_catalog_file_needs_passphrase(path);
    int has = sealed ? bd_catalog_copy_block(path, recovery, there, NULL) : -1;
    free(path);
    if (has >= 0) return !has || memcmp(now, there, sizeof(now)) != 0;
    if (sealed) return 0; /* it cannot be read */
    /* A copy in plain, or one not at hand: by its revision (a plain one
     * would have to be unpacked whole to read the key in it). */
    char v[32];
    int64_t rev = known_copy_revision(cat, media_id);
    int64_t since = bd_setting_get(cat, recovery ? "recovery_key_rev" : "passphrase_rev", v, sizeof(v)) ? atoll(v) : 0;
    if (rev <= 0 || rev >= since) return 0;
    if (bd_setting_get(cat, "passphrase_first_rev", v, sizeof(v)) && rev < atoll(v)) return 0;
    /* One in plain opens without either (from before the database file was
     * encrypted, on a drive that is not), but the key in it, locked by the
     * passphrase of its time, is what opens the encrypted copies there. */
    int plain = known || (!bd_media_encrypted(cat, media_id) &&
                          (!bd_catalog_file_encrypted(cat) ||
                           (bd_setting_get(cat, "encrypt_catalog_rev", v, sizeof(v)) && rev < atoll(v))));
    return !plain || has_encrypted_copies(cat, media_id);
}

/* Drives whose last copy of the database this session went on without
 * its list of newest copies beside it. */
#define LIST_FAILED_TABLE "CREATE TEMP TABLE IF NOT EXISTS list_failed(media_id INTEGER PRIMARY KEY);"

static void note_list_result(bd_catalog *cat, int64_t media_id, int ok)
{
    sqlite3_stmt *q;
    bd_exec(cat, LIST_FAILED_TABLE);
    if (sqlite3_prepare_v2(cat->db, ok ? "DELETE FROM temp.list_failed WHERE media_id=?" : "INSERT OR IGNORE INTO temp.list_failed(media_id) VALUES(?)",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

int bd_media_list_failed(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int failed = 0;
    bd_exec(cat, LIST_FAILED_TABLE);
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM temp.list_failed WHERE media_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    failed = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return failed;
}

int64_t bd_media_list_missing(bd_catalog *cat, int64_t media_id);

/* Kept with the drive, so it is not forgotten once the database closes
 * (critique 0.23.0, U206): the revision of the database copy put there
 * without its list of newest copies, or 0 once a list is. */
static void keep_list_missing(bd_catalog *cat, int64_t media_id, int64_t rev)
{
    sqlite3_stmt *q;
    /* Nothing written when nothing changes: a write is a change to save. */
    if (bd_media_list_missing(cat, media_id) == rev) return;
    if (!rev) {
        if (sqlite3_prepare_v2(cat->db, "UPDATE media_catalog SET list_missing_rev=NULL WHERE media_id=? AND list_missing_rev IS NOT NULL",
                               -1, &q, NULL) != SQLITE_OK)
            return;
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_step(q);
        sqlite3_finalize(q);
        return;
    }
    bd_exec(cat, "BEGIN");
    if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO media_catalog(media_id) SELECT id FROM media WHERE id=?", -1, &q, NULL) ==
        SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    if (sqlite3_prepare_v2(cat->db, "UPDATE media_catalog SET list_missing_rev=? WHERE media_id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, rev);
        sqlite3_bind_int64(q, 2, media_id);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    if (bd_exec(cat, "COMMIT") != 0) bd_exec(cat, "ROLLBACK");
}

int64_t bd_media_list_missing(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t rev = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(list_missing_rev,0) FROM media_catalog WHERE media_id=?", -1, &q, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) rev = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return rev;
}

void bd_media_note_cut_copies(bd_catalog *cat)
{
    if (!cat || !cat->db || !cat->n_jobs_cut) return;
    int64_t rev = bd_catalog_revision(cat), before = cat->changes;
    for (size_t i = 0; i < cat->n_jobs_cut; i++) {
        const bd_job_cut *j = &cat->jobs_cut[i];
        if (strcmp(j->kind, "database copy") != 0 || j->media_id <= 0 || rev <= 0) continue;
        int64_t on = 0, failed = 0;
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(revision,0), COALESCE(failed_revision,0) FROM media_catalog WHERE media_id=?",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, j->media_id);
            if (sqlite3_step(q) == SQLITE_ROW) {
                on = sqlite3_column_int64(q, 0);
                failed = sqlite3_column_int64(q, 1);
            }
            sqlite3_finalize(q);
        }
        if (strncmp(j->detail, "list", 4) == 0 && (j->detail[4] == '\0' || j->detail[4] == ' ')) {
            /* The copy got its name on the drive; its list did not. The
             * revision that copy is of ("list <revision>"; a bare "list"
             * from before it was named: the database's own). A copy put
             * there later, with its list, leaves nothing to note. */
            int64_t cut_rev = j->detail[4] == ' ' ? atoll(j->detail + 5) : rev;
            if (cut_rev <= 0 || cut_rev > rev) cut_rev = rev;
            if (on > cut_rev) continue;
            if (on < cut_rev && sqlite3_prepare_v2(cat->db,
                                               "INSERT OR IGNORE INTO media_catalog(media_id) SELECT id FROM media WHERE id=?1;", -1,
                                               &q, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(q, 1, j->media_id);
                sqlite3_step(q);
                sqlite3_finalize(q);
                if (sqlite3_prepare_v2(cat->db,
                                       "UPDATE media_catalog SET revision=?2, written_ms=?3, failed_ms=NULL, failed_revision=NULL"
                                       " WHERE media_id=?1",
                                       -1, &q, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(q, 1, j->media_id);
                    sqlite3_bind_int64(q, 2, cut_rev);
                    sqlite3_bind_int64(q, 3, j->started_ms);
                    sqlite3_step(q);
                    sqlite3_finalize(q);
                }
            }
            keep_list_missing(cat, j->media_id, cut_rev);
            continue;
        }
        /* The copy itself was cut: what the drive holds is an older one,
         * as when its copy fails. A copy of this revision there already
         * (the cut came before the save) leaves nothing behind. */
        if (on >= rev || failed == rev) continue;
        if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO media_catalog(media_id) SELECT id FROM media WHERE id=?1;", -1, &q,
                               NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, j->media_id);
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
        if (sqlite3_prepare_v2(cat->db, "UPDATE media_catalog SET failed_ms=?2, failed_revision=?3 WHERE media_id=?1", -1, &q,
                               NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, j->media_id);
            sqlite3_bind_int64(q, 2, j->started_ms > 0 ? j->started_ms : bd_now_ms());
            sqlite3_bind_int64(q, 3, rev);
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
    }
    bd_catalog_noted(cat, before);
}

/* ---- What BRODALF's own files take on a drive -------------------------- */

/* The revision at which the passphrase was last set or changed: an
 * encrypted copy of the database older than it opens with an older one. */
static int64_t passphrase_since(bd_catalog *cat)
{
    char v[32];
    return bd_setting_get(cat, "passphrase_rev", v, sizeof(v)) ? atoll(v) : 0;
}

/* The revision from which copies of the database hold the key at all; 0
 * when not known (a passphrase set before 0.24.0): every copy may. */
static int64_t passphrase_first(bd_catalog *cat)
{
    char v[32];
    return bd_setting_get(cat, "passphrase_first_rev", v, sizeof(v)) ? atoll(v) : 0;
}

/* A plain copy of the database that this one did not write: which key it
 * holds only it says itself. */
typedef struct { char *path; int64_t revision; int block; } foreign_copy;

typedef struct {
    bd_catalog *cat;
    bd_media_own *o;
    int64_t since, first;
    int has_key;
    uint8_t now[BD_KEY_BLOCK];
    foreign_copy *f; /* newest first */
    int nf, cap;
    uint8_t (*blocks)[BD_KEY_BLOCK]; /* the different ones read */
    int nblocks;
} own_ctx;

static int own_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    own_ctx *c = ctx;
    bd_stat_t st;
    if (bd_stat(info->path, &st) != 0 || !st.is_file) return 0;
    if (c->o->db_copies == 0) c->o->db_newest_bytes = st.size; /* newest first */
    c->o->db_copies++;
    c->o->db_bytes += st.size;
    FILE *in = bd_fopen_own(info->path);
    unsigned char header[16];
    uint8_t block[BD_KEY_BLOCK];
    int sealed = -1, has = 0;
    if (in) {
        if (fread(header, 1, sizeof(header), in) == sizeof(header) && memcmp(header, "BRODALF\x1a", 8) == 0)
            sealed = (header[12] | header[13] << 8 | header[14] << 16 | (uint32_t)header[15] << 24) & 1u;
        if (sealed == 1) has = fread(block, 1, sizeof(block), in) == sizeof(block);
        fclose(in);
    }
    if (sealed == 0) c->o->db_plain++;
    /* A copy from before the last change holds the key wrapped by an
     * earlier passphrase, sealed or not: one that is not encrypted gives
     * it as readily (full pass 0.23.0, U34). A sealed one's header says
     * which; a plain one of this database's own, its revision. */
    if (!c->has_key || sealed < 0) return 0;
    if (sealed) {
        if (has && memcmp(block, c->now, sizeof(block)) != 0) c->o->db_old_key++;
    } else if (!bd_catalog_copy_foreign(c->cat, info->revision, info->saved_ms)) {
        if (c->since > 0 && info->revision < c->since && info->revision >= c->first) c->o->db_old_key++;
    } else {
        if (c->nf == c->cap) {
            foreign_copy *more = realloc(c->f, sizeof(*c->f) * (size_t)(c->cap = c->cap ? c->cap * 2 : 8));
            if (!more) return 0;
            c->f = more;
        }
        c->f[c->nf].path = bd_strdup(info->path);
        c->f[c->nf].revision = info->revision;
        c->f[c->nf++].block = -2;
    }
    return 0;
}

/* Which key copy i holds: an index of c->blocks, -1 none. Read once. */
static int foreign_block(own_ctx *c, int i)
{
    foreign_copy *f = &c->f[i];
    if (f->block != -2) return f->block;
    uint8_t block[BD_KEY_BLOCK];
    f->block = -1;
    if (!f->path || bd_catalog_copy_block(f->path, 0, block, NULL) != 1) return -1;
    for (int k = 0; k < c->nblocks; k++)
        if (memcmp(c->blocks[k], block, sizeof(block)) == 0) return f->block = k;
    uint8_t (*more)[BD_KEY_BLOCK] = realloc(c->blocks, (size_t)(c->nblocks + 1) * sizeof(*c->blocks));
    if (!more) return -1;
    c->blocks = more;
    memcpy(c->blocks[c->nblocks], block, sizeof(block));
    return f->block = c->nblocks++;
}

/* Those from first to last, whose ends hold the same key, all hold it: a
 * long row of copies is not read one by one. */
static void foreign_between(own_ctx *c, int first, int last)
{
    int a = foreign_block(c, first), b = foreign_block(c, last);
    if (last - first < 2) return;
    if (a == b) {
        for (int i = first + 1; i < last; i++) c->f[i].block = a;
        return;
    }
    foreign_between(c, first, first + (last - first) / 2);
    foreign_between(c, first + (last - first) / 2, last);
}

static int own_other_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    if (st->is_dir) return BD_WALK_SKIP;
    if (!strchr(rel, '/') && !strchr(rel, '\\')) {
        size_t n = strlen(rel), pl = strlen("catalog-r"), sl = strlen(".brodalf");
        int db = n > pl + sl && strncmp(rel, "catalog-r", pl) == 0 && strcmp(rel + n - sl, ".brodalf") == 0;
        if (!db && strcmp(rel, "catalog-backup.brodalf") != 0) *(int64_t *)ctx += st->size;
    }
    return 0;
}

static void own_walk_quiet(void *ctx, const char *path, const char *message)
{
    (void)ctx;
    (void)path;
    (void)message;
}

/* Counted on the drive plugged in at root. */
static void own_count(bd_catalog *cat, const char *root, bd_media_own *o)
{
    memset(o, 0, sizeof(*o));
    char *dir = bd_media_catalog_dir(cat, root);
    char *top = bd_path_join(root, BD_MEDIA_DIR);
    own_ctx c;
    memset(&c, 0, sizeof(c));
    c.cat = cat;
    c.o = o;
    c.since = passphrase_since(cat);
    c.first = passphrase_first(cat);
    c.has_key = block_now(cat, 0, c.now);
    if (dir) {
        bd_find_catalog_revisions(dir, own_copy_cb, &c);
        if (c.nf) foreign_between(&c, 0, c.nf - 1);
        for (int i = 0; i < c.nf; i++) {
            if (c.f[i].block >= 0 && memcmp(c.blocks[c.f[i].block], c.now, sizeof(c.now)) != 0) o->db_old_key++;
            free(c.f[i].path);
        }
        free(c.f);
        free(c.blocks);
        bd_walk(dir, own_other_cb, own_walk_quiet, &o->other_bytes);
    }
    if (top) bd_walk(top, own_other_cb, own_walk_quiet, &o->other_bytes); /* the program and READ ME.txt */
    o->measured_ms = bd_now_ms();
    o->live = 1;
    free(dir);
    free(top);
}

static void note_own(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id);
    if (!root) return;
    bd_media_own o;
    own_count(cat, root, &o);
    free(root);
    sqlite3_stmt *u;
    bd_exec(cat, COPY_RESULT_TABLE);
    if (sqlite3_prepare_v2(cat->db,
                           "UPDATE temp.copy_result SET own_db_copies=?, own_db_bytes=?, own_db_newest=?, own_db_plain=?,"
                           " own_db_old_key=?, own_other_bytes=?, own_ms=? WHERE media_id=?",
                           -1, &u, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(u, 1, o.db_copies);
    sqlite3_bind_int64(u, 2, o.db_bytes);
    sqlite3_bind_int64(u, 3, o.db_newest_bytes);
    sqlite3_bind_int64(u, 4, o.db_plain);
    sqlite3_bind_int64(u, 5, o.db_old_key);
    sqlite3_bind_int64(u, 6, o.other_bytes);
    sqlite3_bind_int64(u, 7, o.measured_ms);
    sqlite3_bind_int64(u, 8, media_id);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

bd_status bd_media_own_get(bd_catalog *cat, int64_t media_id, bd_media_own *out)
{
    memset(out, 0, sizeof(*out));
    char *root = bd_connected_root(cat, media_id);
    if (root) {
        own_count(cat, root, out);
        free(root);
        return BD_OK;
    }
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT own_db_copies, own_db_bytes, own_db_newest, own_db_plain, own_db_old_key, own_other_bytes, own_ms,"
                           " revision FROM media_catalog WHERE media_id=? AND own_ms IS NOT NULL",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read what BRODALF keeps on the drive");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->db_copies = sqlite3_column_int64(q, 0);
        out->db_bytes = sqlite3_column_int64(q, 1);
        out->db_newest_bytes = sqlite3_column_int64(q, 2);
        out->db_plain = sqlite3_column_int64(q, 3);
        out->db_old_key = sqlite3_column_int64(q, 4);
        out->other_bytes = sqlite3_column_int64(q, 5);
        out->measured_ms = sqlite3_column_int64(q, 6);
        /* The passphrase changed since: every copy there holds the key
         * wrapped by an earlier one, encrypted or not (U34); those from
         * before the first passphrase are not told apart here. */
        int64_t since = passphrase_since(cat), rev = sqlite3_column_int64(q, 7);
        if (since > 0 && rev < since && rev >= passphrase_first(cat)) out->db_old_key = out->db_copies;
    }
    sqlite3_finalize(q);
    return BD_OK;
}

/* After a rename the drive's ID file still names it by its old name, which
 * is what recovery with no database open shows. Written again under a temp
 * name with only its label line changed, it then takes the old one's
 * place; every other line stays as it was. Not on a drive that needs a
 * check. 0 done or nothing to do, -1 not done (critique 0.23.0, U74). */
static int media_file_relabel(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id), *path = NULL, *label = NULL;
    if (!root) return 0;
    int rc = 0;
    bd_media_file mf;
    label = bd_media_label_of(cat, media_id);
    if (!label || !*label || bd_media_file_path(cat, root, &path) != BD_OK || bd_media_file_read(path, &mf) != 0 ||
        strcmp(mf.label, label) == 0 || bd_needs_check(path) == 1 || strpbrk(label, "\r\n")) {
        free(root);
        free(path);
        free(label);
        return 0;
    }
    char *tmp = bd_sprintf("%s" BD_TMP_MARKER, path);
    FILE *in = bd_fopen_own(path), *out = NULL;
    if (tmp && in) {
        bd_remove(tmp);
        out = bd_fopen_new(tmp);
    }
    if (!out) rc = -1;
    char line[1024];
    while (out && fgets(line, sizeof(line), in)) {
        if (strncmp(line, "label=", 6) == 0) fprintf(out, "label=%s\n", label);
        else fputs(line, out);
    }
    if (in) fclose(in);
    if (out) {
        if (ferror(out) || bd_fsync(out) != 0) rc = -1;
        if (fclose(out) != 0) rc = -1;
        if (rc == 0 && bd_rename_replace(tmp, path) == -1) rc = -1;
        if (rc == -1) bd_remove(tmp);
    }
    if (rc != 0) bd_applog("could not write the drive's new name \"%s\" into its ID file %s", label, path);
    free(tmp);
    free(root);
    free(path);
    free(label);
    return rc;
}

/* A backup drive (not an extra place, which keeps no such space) whose free
 * space is no more than what is kept free on it for the database's copies:
 * nothing fits on it, as a backup to it finds. */
static int app_no_room(bd_catalog *cat, int64_t media_id)
{
    int secondary = 1;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT secondary FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) secondary = sqlite3_column_int(q, 0) != 0;
        sqlite3_finalize(q);
    }
    if (secondary) return 0;
    char *root = bd_connected_root(cat, media_id);
    int64_t total = 0, freeb = -1;
    if (!root || bd_disk_space(root, &total, &freeb) != 0) freeb = -1;
    free(root);
    int64_t keep = freeb >= 0 ? bd_media_keep_free(cat, media_id) : 0;
    return keep > 0 && freeb <= keep; /* as a backup finds it (backup_dest.no_room) */
}

bd_status bd_catalog_copy_to_media(bd_catalog *cat, int64_t media_id)
{
    /* Named in "<catalog file>.job" from before the save until the copy
     * and its list are on the drive, so a cut meanwhile (after the save
     * has let the job's own marker go) is told at the next open: the
     * drive's copy of the database is behind (critique 0.23.0, U36,
     * U206). The id is the drive's, negative: no job row has one. */
    int64_t mark = -media_id;
    /* A drive where nothing fits gets the database's copy, which the space
     * kept free on it is for, but not BRODALF's program: told before the
     * copy takes some of that space (critique 0.25.0, W12). */
    cat->app_no_room = app_no_room(cat, media_id);
    bd_jobs_running_add(cat, mark, "database copy", media_id, NULL, bd_now_ms());
    /* What the copies put on the drives were is no change to save as a
     * new revision of its own: it goes with the next save. */
    int only_noted = cat->copies_noted_at && cat->changes == cat->copies_noted_at && cat->saved_changes != cat->changes;
    if (pass_other_line(cat, media_id)) only_noted = 0;
    if (!only_noted) space_ahead(cat, media_id);
    bd_status s = only_noted ? BD_OK : bd_catalog_save(cat);
    cat->copy_not_saved = s != BD_OK;
    /* A database damaged inside is not put on a drive: the copies there
     * stay the last good ones, to recover from. */
    int damaged = 0;
    if (s == BD_OK && bd_catalog_check_sound(cat) != BD_OK) {
        char why[sizeof(cat->err)];
        snprintf(why, sizeof(why), "%s", cat->err);
        s = bd_fail(cat, BD_ERR_FORMAT,
                    "the database on this PC is damaged, so it was not copied to the drive: the copies already there stay as "
                    "they are. Recover the database from the newest copy on a drive (%s)",
                    why);
        damaged = 1;
    }
    char name[64] = "";
    if (s == BD_OK) s = put_catalog_copy(cat, media_id, name, sizeof(name));
    if (s == BD_ERR_FORMAT && !damaged) {
        /* It did not read back right: once more, as the next revision. The
         * bad copy stays (nothing on a drive is overwritten); Recover tries
         * an older one when the newest will not open. */
        bd_catalog_mark_changed(cat);
        s = bd_catalog_save(cat);
        cat->copy_not_saved = s != BD_OK;
        if (s == BD_OK) s = put_catalog_copy(cat, media_id, name, sizeof(name));
    }
    /* The copy is there: from here on a cut leaves only its list behind
     * (critique 0.24.0, U206). */
    if (s == BD_OK) {
        /* With the revision the copy is of, so that a later open goes by
         * it and not by whatever the database's revision is by then. */
        char det[48];
        snprintf(det, sizeof(det), "list %lld", (long long)bd_catalog_revision(cat));
        bd_jobs_running_detail(cat, mark, det);
    }
    note_copy_result(cat, media_id, bd_catalog_revision(cat), s == BD_OK);
    if (s == BD_OK) {
        /* Beside it, the plain list of where each file's newest copy is on
         * the drive (newest.c). Without it the newest list there is an
         * older one, which misses what this backup copied: a problem for
         * the drive, as a failed copy is, until a backup writes one. */
        bd_status ls = bd_newest_list_to_media(cat, media_id, name[0] ? name : NULL);
        note_list_result(cat, media_id, ls == BD_OK);
        keep_list_missing(cat, media_id, ls == BD_OK ? 0 : bd_catalog_revision(cat));
        if (ls != BD_OK) {
            bd_applog("ERROR: %s", bd_catalog_error(cat));
            s = ls;
        }
        /* The checksums of the copies there, and BRODALF itself: they only
         * help, so one that cannot be written is logged and nothing more. */
        char keep[sizeof(cat->err)];
        memcpy(keep, cat->err, sizeof(keep));
        if (ls == BD_OK && bd_checksum_list_to_media(cat, media_id, name[0] ? name : NULL) != BD_OK)
            bd_applog("%s", bd_catalog_error(cat));
        if (bd_app_to_media(cat, media_id) != BD_OK) bd_applog("%s", bd_catalog_error(cat));
        cat->app_no_room = 0;
        /* Its name now, in its ID file too (U74). */
        media_file_relabel(cat, media_id);
        memcpy(cat->err, keep, sizeof(keep));
    }
    /* What BRODALF's own files now take there, kept with the record of
     * the copy, for when the drive is not plugged in. */
    note_own(cat, media_id);
    /* Read again now that they are there: a reading, no change that needs a
     * save of its own (critique 0.26.0, 79). */
    int as_saved = cat->changes == cat->saved_changes || (cat->copies_noted_at && cat->changes == cat->copies_noted_at);
    int64_t before = cat->changes;
    bd_media_space_again(cat, media_id, 0);
    if (as_saved) cat->copies_noted_at = cat->changes;
    bd_catalog_noted(cat, before);
    /* Kept now, so it is there when the database is closed with nothing
     * else to save; it is no change of its own (see only_noted above). */
    bd_media_record_catalog_copies(cat);
    /* Done, whatever came of it: a copy that failed is noted and said. */
    bd_jobs_running_remove(cat, mark, 1);
    return s;
}

static bd_status put_catalog_copy(bd_catalog *cat, int64_t media_id, char *name_out, size_t name_cap)
{
    bd_status s = BD_OK;
    int encrypt = bd_catalog_file_encrypted(cat) || bd_media_encrypted(cat, media_id);
    bd_store *store = bd_store_open(cat, media_id);
    if (!store) return BD_ERR_NOT_FOUND;
    /* A new name for every revision: older copies on the drive stay as
     * they are, never overwritten. */
    char rel[64], tmp[96];
    long long rev = (long long)bd_catalog_revision(cat);
    snprintf(rel, sizeof(rel), "catalog-r%08lld.brodalf", rev);
    bd_remote_stat st;
    int there = store->ops->stat(store, rel, &st);
    if (there == 0) {
        /* This revision is on the drive already: this database's own copy,
         * or one from another copy of this database that was used apart
         * from it and reached the same revision. That one stays; this one
         * goes beside it, under a name of its own. */
        int ours = wrote_revision(cat, media_id, rev) ? 1 : copy_is_ours(cat, media_id, rel);
        if (ours == 1) { bd_store_close(store); return BD_OK; }
        char id[40];
        if (!bd_catalog_save_id(cat, id, sizeof(id)) || strlen(id) < 8) bd_uuid_v4(id);
        snprintf(rel, sizeof(rel), "catalog-r%08lld-%.8s.brodalf", rev, id);
        if (ours == 0) note_copy_clash(cat, media_id, rev, rel);
        there = store->ops->stat(store, rel, &st);
        if (there == 0) { /* put there at an earlier clash */
            snprintf(name_out, name_cap, "%s", rel);
            bd_store_close(store);
            return BD_OK;
        }
    }
    snprintf(tmp, sizeof(tmp), "%s" BD_TMP_MARKER, rel);
    char *staged = there < 0 ? NULL : store->ops->staging_path(store, tmp);
    /* On a drive that needs a check (bd_needs_check) a temp file left there
     * (or its save, ".saving") stays as it is: the copy is written under
     * the next temp name with neither, made new. */
    int check = bd_media_needs_check(cat, media_id) == 1;
    for (int n = 1; check && staged && n < 100; n++) {
        bd_stat_t sst;
        char *sv = bd_sprintf("%s.saving", staged);
        int free_name = sv && bd_stat_ex(staged, &sst) == 1 && bd_stat_ex(sv, &sst) == 1;
        free(sv);
        if (free_name) break;
        free(staged);
        snprintf(tmp, sizeof(tmp), "%s.%d" BD_TMP_MARKER, rel, n);
        staged = store->ops->staging_path(store, tmp);
    }
    if (!staged) {
        s = bd_fail(cat, BD_ERR_IO, "cannot copy the catalog: %s", store->err);
    } else {
        /* Nothing changed since the save on the PC, and this copy is
         * encrypted or not as that file is: the copy would be that file,
         * so the file is copied as it is instead of being packed again.
         * Otherwise (the drive encrypted and the PC's file not, or a
         * change since the save), or if that file cannot be read, it is
         * made from the database. */
        s = bd_catalog_saved_as(cat, encrypt) ? bd_catalog_copy_saved(cat, staged) : BD_ERR_NOT_FOUND;
        if (s == BD_ERR_NOT_FOUND) s = bd_catalog_save_to(cat, staged, encrypt);
        if (s == BD_OK && store->ops->upload(store, staged, tmp, &st) != 0)
            s = bd_fail(cat, BD_ERR_IO, "cannot copy the catalog: %s", store->err);
        else if (s == BD_OK && store->ops->move(store, tmp, rel, 0) != 0)
            s = bd_fail(cat, BD_ERR_IO, "cannot copy the catalog: %s", store->err);
    }
    /* Not on a drive that needs a check when there was no name to write
     * under: what is at tmp then is not this copy. */
    if (s != BD_OK && (staged || !check)) store->ops->remove(store, tmp);
    if (staged && s != BD_OK) bd_remove(staged);
    free(staged);
    bd_store_close(store);
    if (s == BD_OK) {
        /* Read it back as Recover would. */
        char *root = bd_connected_root(cat, media_id);
        char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
        char *path = dir ? bd_path_join(dir, rel) : NULL;
        if (path && bd_test_spoil_catalog_copy) bd_test_spoil_catalog_copy(path);
        bd_status r = path ? bd_catalog_copy_readable(cat, path) : BD_OK;
        if (r == BD_ERR_FORMAT || r == BD_ERR_NOT_FOUND)
            s = bd_fail(cat, BD_ERR_FORMAT, "the copy of the catalog on the drive did not read back right (revision %lld)",
                        (long long)bd_catalog_revision(cat));
        free(path);
        free(dir);
        free(root);
    }
    /* With s BD_OK the copy is on the drive, as rel, and reads back right. */
    if (s == BD_OK) snprintf(name_out, name_cap, "%s", rel);
    return s;
}

bd_store *bd_store_open(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.kind, k.root FROM media m LEFT JOIN temp.connected k ON k.media_id=m.id WHERE m.id=?",
                           -1, &q, NULL) != SQLITE_OK) {
        bd_fail_db(cat, "find drive");
        return NULL;
    }
    sqlite3_bind_int64(q, 1, media_id);
    bd_store *s = NULL;
    if (sqlite3_step(q) != SQLITE_ROW) {
        bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    } else if (strcmp((const char *)sqlite3_column_text(q, 0), "drive") != 0) {
        /* A OneDrive or Dropbox account added by BRODALF 0.3.0. */
        bd_fail(cat, BD_ERR_INVALID, "cloud accounts are not supported in this version of BRODALF");
    } else if (sqlite3_column_type(q, 1) == SQLITE_NULL) {
        bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    } else {
        s = bd_store_local(cat, media_id, (const char *)sqlite3_column_text(q, 1));
        if (!s) bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    }
    sqlite3_finalize(q);
    return s;
}

int64_t bd_media_copies_written_since(bd_catalog *cat, int64_t media_id, int64_t since_ms)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM copies WHERE media_id=? AND written_ms>=?", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, since_ms);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

bd_status bd_media_note_write(bd_catalog *cat, int64_t media_id, int e)
{
    /* Changed only when it changes: an UPDATE that sets the same value
     * still counts as a change to save. */
    sqlite3_stmt *q;
    int was = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(write_refused,0) FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "read the drive's last write");
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) was = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    if (was == e && !e) return BD_OK;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET write_refused=?, write_refused_ms=? WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "note the drive's last write");
    if (e) {
        sqlite3_bind_int(q, 1, e);
        sqlite3_bind_int64(q, 2, bd_now_ms());
    }
    sqlite3_bind_int64(q, 3, media_id);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "note the drive's last write");
}
