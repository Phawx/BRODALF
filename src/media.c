/* Storage targets. Each drive (or folder) used by a catalog holds
 * <root>/BRODALF/<catalog uuid>/BRODALF.media, a small text file naming the
 * media ID. BRODALF recognises drives by that ID, never by drive letter. */
#include "disks.h"
#include "drivesays.h"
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
    char *was_at = bd_connected_root(cat, media_id);
    int was_connected = was_at != NULL;
    free(was_at);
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
    /* Plugged in again, perhaps with another cable: what did not read right
     * before may now (marked_try in backup.c). */
    if (!was_connected && sqlite3_prepare_v2(cat->db, "DELETE FROM temp.marked_read WHERE media_id=?", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "record connected drive");
}

/* Rows of space_log kept for each drive. */
#define SPACE_LOG_KEPT 100

void bd_media_note_space(bd_catalog *cat, int64_t media_id, int64_t total, int64_t free_bytes, const char *event)
{
    sqlite3_stmt *u;
    int64_t now = bd_now_ms(), before = cat->changes; /* a reading: no change to count */
    int txn = bd_txn_begin(cat);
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
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM space_log WHERE rowid IN (SELECT rowid FROM space_log WHERE media_id=? ORDER BY at_ms DESC, rowid DESC"
                                    " LIMIT -1 OFFSET " BD_STR(SPACE_LOG_KEPT) ")", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    bd_txn_end(cat, txn, 1);
    bd_catalog_noted(cat, before);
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
    if (!read) return;
    int began = bd_txn_begin(cat);
    for (int i = 0; i < 2; i++) {
        sqlite3_stmt *u;
        if (sqlite3_prepare_v2(cat->db, sql[i], -1, &u, NULL) != SQLITE_OK) break;
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_bind_int64(u, 2, total);
        sqlite3_bind_int64(u, 3, free_bytes > less ? free_bytes - less : 0);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    bd_txn_end(cat, began, 1);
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

int64_t bd_media_insert(bd_catalog *cat, const char *uuid, const char *label, int encrypted)
{
    sqlite3_stmt *ins;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO media(uuid, label, added_ms, encrypted) VALUES(?, ?, ?, ?)", -1, &ins, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(ins, 1, uuid, -1, SQLITE_STATIC);
    sqlite3_bind_text(ins, 2, label, -1, SQLITE_STATIC);
    sqlite3_bind_int64(ins, 3, bd_now_ms());
    sqlite3_bind_int(ins, 4, encrypted);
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
}

int bd_media_hides_names(bd_catalog *cat, int64_t media_id, uint8_t out[32])
{
    sqlite3_stmt *q;
    int hide = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT substr(uuid,1,36), hide_names FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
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

typedef struct { int64_t revision, saved_ms; } newest_seen;

static int newest_seen_cb(void *ctx, const bd_catalog_copy_info *info)
{
    newest_seen *n = ctx;
    n->revision = info->revision; /* newest first */
    n->saved_ms = info->saved_ms;
    return 1;
}

/* The disk at root is an older copy of the drive (its disk cloned, or an
 * older image of it put back), or it lost what was written last: the copy of
 * the database put on the drive last is not on it, or the last backup could
 * put none there, and files copied to it since the newest one there are not
 * on it. Its copies do not count until a check (critique 0.26.0, 36). When
 * that copy is there, the disk is the drive as it was last, whatever its
 * date says there (FAT rounds it, and shifts it with the time zone): what is
 * not on it was deleted from it, and the look finds each. */
void bd_note_older_disk(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    int64_t put = 0, put_ms = 0, last = 0;
    char label[256] = "";
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.label, COALESCE(mc.revision,0), COALESCE(mc.written_ms,0),"
                           " COALESCE((SELECT MAX(j.started_ms) FROM jobs j WHERE j.media_id=m.id AND j.kind='backup'),0) FROM media m"
                           " LEFT JOIN media_catalog mc ON mc.media_id=m.id"
                           " WHERE m.id=?1 AND m.secondary=0 AND drive_doubt(m.standing)=0 AND NOT drive_wiped(m.standing)",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        snprintf(label, sizeof(label), "%s", (const char *)sqlite3_column_text(q, 0));
        put = sqlite3_column_int64(q, 1);
        put_ms = sqlite3_column_int64(q, 2);
        last = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    if (!last) return;
    char *dir = bd_media_catalog_dir(cat, root);
    newest_seen there = {0, 0};
    if (dir) bd_find_catalog_revisions(dir, newest_seen_cb, &there);
    int missing = 0;
    if (dir && (there.revision < put || (put_ms < last && there.saved_ms < last)) &&
        sqlite3_prepare_v2(cat->db,
                           "SELECT path_on_media, stored_size FROM (SELECT path_on_media, stored_size, written_ms, state FROM copies"
                           " WHERE media_id=?1 ORDER BY id DESC LIMIT 40) WHERE state='ok' AND written_ms>=?2",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_int64(q, 2, put && there.revision == put ? put_ms : there.saved_ms);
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
    if (!missing || !bd_media_present(cat, media_id)) return;
    /* What the newer one held is kept: this may be another disk. */
    bd_disk_ident now;
    memset(&now, 0, sizeof(now));
    bd_disk_last(cat, media_id, &now);
    bd_other_disk_keep(cat, media_id, root, &now, 1);
    bd_logf(log, log_ctx, "files copied to \"%s\" last are not on it, and its newest copy of the database is from before them: this is "
                          "an older copy of the drive (cloned, or put back from an image), or it lost what was written last. Its "
                          "copies do not count until a check of every copy on it", label);
    bd_drive_doubt(cat, media_id, BD_STAND_OLDER, root, NULL);
}

/* 1 if the ID file mf was written before its drive was last set up again
 * (--wiped, --same: media.setup_ms): an old one, left on the disk the
 * drive was before, or on a copy of it. It is never taken for the drive,
 * so that disk's copies are not counted for it (critique 0.25.0, 3).
 * *setup_ms: when it was set up again. */
int bd_media_id_stale_since(bd_catalog *cat, const bd_media_file *mf, int64_t *setup_ms)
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

/* The same against one row: a drive's, or that of another disk of one, whose ID
 * file is the one it had when that disk was the drive. */
static int id_stale_for(bd_catalog *cat, int64_t media_id, const bd_media_file *mf)
{
    sqlite3_stmt *q;
    int stale = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT setup_ms>?2 FROM media WHERE id=?1 AND setup_ms IS NOT NULL", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, mf->created_ms);
    if (sqlite3_step(q) == SQLITE_ROW) stale = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return stale;
}

/* The drive's ID file is written by setting it up again now: from now on
 * an ID file written before is an old one (bd_media_id_stale). */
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

/* Another copy of this database used the drive on this disk: its own copy on it
 * knows the disk. That says that the drive is there, and nothing of the disk it
 * was on here, which may be another one with files of its own: only of one and
 * the same disk (bd_disk_formatted) does it say that it was formatted and set up
 * again. */
static int disk_known_there(bd_catalog *cat, int64_t media_id, const char *root, const bd_disk_ident *now)
{
    char *dir = bd_media_catalog_dir(cat, root);
    bd_drive_says *says = dir ? bd_drive_says_open(cat, media_id, dir) : NULL;
    int is = 0;
    for (int i = 1; i < bd_drive_says_lists(says) && !is; i++) {
        int64_t media;
        int sealed;
        sqlite3 *db = bd_drive_says_db(says, i, &media, &sealed);
        is = bd_disk_read_by(db, "main", media, now);
    }
    bd_drive_says_close(says);
    free(dir);
    return is;
}

/* Which disk the drive at root is on now (disks.c), told to the log when it
 * is another one than at its last reading. */
static void note_disk(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, bd_log_fn log, void *log_ctx)
{
    bd_disk_ident was, now;
    bd_disk_where w;
    bd_disk_ident_of(hw, &now);
    int known = bd_disk_last(cat, media_id, &was);
    char *root = bd_connected_root(cat, media_id);
    bd_disk_same same = known ? bd_disk_compare(&was, &now, 1) : BD_DISK_UNTOLD;
    /* Another serial number, and all else the same: a case, unless that is
     * the number of another of its disks. */
    int moved = same == BD_DISK_OTHER || (same == BD_DISK_CASE && bd_other_disk_known(cat, media_id, &now));
    if (moved && root && bd_disk_formatted(&was, &now) && disk_known_there(cat, media_id, root, &now)) moved = known = 0;
    /* What is recorded of the drive is of the disk it was on: that is kept
     * apart before this one is taken for it. */
    int two = moved || (known && root && bd_other_disk_still_there(cat, media_id, root, same == BD_DISK_SERIAL ? &now : NULL));
    if (two || (known && same == BD_DISK_CASE)) bd_other_disk_keep(cat, media_id, root, &now, !two);
    if (!two && known && same != BD_DISK_SERIAL && root && bd_other_disk_tells(cat, media_id, root, &now, same == BD_DISK_CASE)) moved = 1;
    if (bd_disk_resolve(cat, media_id, 0, root, hw, 1, &w) == BD_OK && known && (moved || w.other_case)) {
        char *label = bd_media_label_of(cat, media_id);
        const char *name = label ? label : "?";
        if (!moved)
            bd_logf(log, log_ctx, "\"%s\" is in another USB case than last time, or this is a copy of its whole disk: its copies count "
                                  "as long as what was copied to it last is on it", name);
        else if (bd_serial_tells(was.serial) && bd_serial_tells(now.serial) && !bd_same_serial(was.serial, now.serial))
            bd_logf(log, log_ctx, "\"%s\" is on a different disk than last time (serial %s, was %s %s)", name, now.serial, was.model,
                    was.serial);
        else
            bd_logf(log, log_ctx, "\"%s\" is on a different disk than last time (%s), and the disk says no serial number to "
                                  "tell it by", name,
                    was.bytes > 0 && now.bytes > 0 && was.bytes != now.bytes ? "another size"
                    : was.volume[0] && now.volume[0] && !same_text_nocase(was.volume, now.volume) ? "another volume serial"
                                                                                                  : "another disk ID");
        if (moved) {
            bd_logf(log, log_ctx, "\"%s\" may be a copy of the drive made by cloning it: its copies do not count until a "
                                  "check of every copy on it", name);
            bd_drive_doubt(cat, media_id, BD_STAND_OTHER_DISK, root, NULL);
        }
        free(label);
    }
    char key[48], v[8];
    snprintf(key, sizeof(key), "was_at:%lld", (long long)media_id); /* bd_media_copy_was_at */
    if (bd_setting_get(cat, key, v, sizeof(v))) bd_setting_del(cat, key);
    free(root);
}

void bd_media_store_hw(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, bd_log_fn log, void *log_ctx)
{
    note_disk(cat, media_id, hw, log, log_ctx);
    bd_hw_keep(cat, media_id, hw);
}

void bd_hw_keep(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw)
{
    sqlite3_stmt *q;
    int failing = strcmp(hw->health, "failing") == 0;
    bd_drive_stand(cat, media_id, failing ? BD_STAND_FAILING : 0, failing ? 0 : BD_STAND_FAILING);
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR REPLACE INTO media_hardware(media_id, read_ms, vendor, model, serial, firmware, bus, disk_bytes,"
                           " volume_name, volume_serial, filesystem, smart, health, temperature_c, power_on_hours, power_cycles,"
                           " reallocated, pending, uncorrectable, percent_used, note, table_id)"
                           " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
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
    text_or_null(q, 22, hw->disk_id);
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
static bd_status fail_moved(bd_catalog *cat, const char *root, int64_t media_id);
static bd_status fail_id_file(bd_catalog *cat, const char *root, int state);

/* What the disk a drive is on says of itself, kept with the drive. */
static void keep_hardware(bd_catalog *cat, int64_t media_id, const char *root, int read, const bd_drive_hw *hw, bd_log_fn log, void *log_ctx)
{
    if (read) bd_media_store_hw(cat, media_id, hw, log, log_ctx);
    /* A disk that says nothing but which one it is now. */
    else if (hw->disk_now[0]) {
        char *at = bd_connected_root(cat, media_id);
        bd_disk_resolve(cat, media_id, 0, at, hw, 1, NULL);
        free(at);
    }
    /* Set up or plugged in: said each time, to the job's log, or where
     * there is none (setting a drive up) to the app's. */
    const char *cache = "this drive does not say it can write out its cache on request; a power cut or pulling it out "
                        "right after a backup can lose its last copies";
    if (read && hw->cache_no_flush) {
        if (log) bd_logf(log, log_ctx, "%s: %s", root, cache);
        else bd_applog("%s: %s", root, cache);
    }
}

/* The drive is plugged in at root now, with its ID file there (so not
 * wiped after all: what was in doubt of it before that is again), and what
 * its disk says of itself. */
static bd_status plugged_in(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx)
{
    /* Asked first: a disk can take seconds to answer, and nothing else is to
     * wait for the database meanwhile. */
    bd_drive_hw hw;
    int read = (bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_read(root, &hw)) == 0;
    int txn = bd_txn_begin(cat);
    bd_other_disk_before(cat, media_id);
    bd_status s = bd_media_record_connected(cat, media_id, root);
    if (s == BD_OK) {
        bd_media_found_there(cat, media_id, &hw);
        keep_hardware(cat, media_id, root, read, &hw, log, log_ctx);
    }
    if (bd_txn_end(cat, txn, s == BD_OK) != 0 && s == BD_OK) s = bd_fail_db(cat, "record connected drive");
    return s;
}

/* A drive of its own from now on, as the person said: not on the disk of
 * another one that only shows the same serial number. */
static void disk_of_its_own(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    if (bd_test_hw_read) bd_test_hw_read(root, &hw);
    else bd_drive_hw_identity(root, &hw);
    bd_disk_apart(cat, media_id, &hw);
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

/* This database's folder is on the disk at root under another name or in
 * another folder (bd_media_moved_folder), that of drive media_id or, 0, of any:
 * its copies are most likely in it, so the disk is neither a new drive nor a
 * wiped one. */
static bd_status fail_moved(bd_catalog *cat, const char *root, int64_t media_id)
{
    bd_moved_folder m;
    if (!bd_media_moved_folder(cat, root, media_id, &m)) return BD_OK;
    return bd_fail_moved(cat, root, &m);
}

bd_status bd_fail_moved(bd_catalog *cat, const char *root, const bd_moved_folder *m)
{
    char *label = m->media_id ? bd_media_label_of(cat, m->media_id) : NULL;
    if (m->taken)
        bd_fail(cat, BD_ERR_EXISTS,
                "the disk at %s was not wiped: BRODALF's folder with the copies was moved or renamed, and is %s now. It belongs at %s, where "
                "something else is: move that away, then put it back; nothing was done", root, m->from, m->to);
    else if (label)
        bd_fail(cat, BD_ERR_EXISTS,
                "the disk at %s was not wiped: BRODALF's folder with the copies of \"%s\" was moved or renamed, and is %s now. Put it back to "
                "%s, and the drive is known again; nothing was done", root, label, m->from, m->to);
    else
        bd_fail(cat, BD_ERR_EXISTS,
                "the disk at %s was not wiped: BRODALF's folder with the copies was moved or renamed, and is %s now. Put it back to %s, and "
                "the drive is known again; nothing was done", root, m->from, m->to);
    free(label);
    return BD_ERR_EXISTS;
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
    /* Nor a drive of this database whose folder was renamed or moved. */
    bd_status moved = state == 1 && !secondary ? fail_moved(cat, root, 0) : BD_OK;
    if (moved != BD_OK) {
        free(path);
        return moved;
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

    /* In the database, with what is known of it, once its ID file lasts,
     * never before: cut in between, the disk is known by that file when it
     * is next connected; the other way round it would be taken for the
     * drive, wiped. */
    int txn = bd_txn_begin(cat);
    int64_t id = bd_media_insert(cat, mf.media_uuid, mf.label, encrypted);
    if (!id) {
        bd_status f = bd_fail_db(cat, "add drive");
        bd_txn_end(cat, txn, 0);
        free(path);
        return f;
    }
    if (secondary) media_set_secondary(cat, id);
    if (hide_names) media_set_hide_names(cat, id);
    int wrote = bd_media_file_write(path, &mf);
    free(path);
    if (wrote != 0) {
        bd_txn_end(cat, txn, 0);
        if (wrote == -2)
            return bd_fail(cat, BD_ERR_IO,
                           "the disk at %s did not confirm that its new drive ID file lasts, so it was not set up; once it "
                           "is plugged in again it is known as \"%s\"",
                           root, mf.label);
        return bd_fail(cat, BD_ERR_IO, "cannot write the drive ID file on %s", root);
    }
    /* A drive of its own: it is none of those that it looks like. */
    if (!secondary) bd_media_another_disk(cat, root, id);
    bd_status s = plugged_in(cat, id, root, NULL, NULL);
    if (s == BD_OK && !secondary) {
        bd_media_told_begin(cat, id, root);
        disk_of_its_own(cat, id, root);
    }
    if (bd_txn_end(cat, txn, s == BD_OK) != 0 && s == BD_OK) s = bd_fail_db(cat, "add drive");
    if (s == BD_OK && !secondary) bd_media_note_wiped(cat);
    if (s == BD_OK && out_media_id) *out_media_id = id;
    /* Every drive gets the latest catalog as soon as it is added. A copy
     * that fails here is put there by the next backup. */
    if (s == BD_OK && !(flags & BD_MEDIA_COPY_LATER)) bd_catalog_copy_to_media(cat, id);
    /* The copy comes with the backup that follows; the drive is kept in
     * the database on this PC now, as a copy would have. */
    else if (s == BD_OK) bd_catalog_save(cat);
    return s;
}

bd_status bd_media_mark_lost(bd_catalog *cat, int64_t media_id, const char *why)
{
    if (!why || (strcmp(why, "lost") != 0 && strcmp(why, "broken") != 0))
        return bd_fail(cat, BD_ERR_INVALID, "say whether the drive is lost or broken");
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET retired_ms=COALESCE(retired_ms, ?2), standing=(standing & ~3) | ?3 WHERE id=?1", -1,
                           &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "mark the drive");
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_int64(u, 2, bd_now_ms());
    sqlite3_bind_int(u, 3, strcmp(why, "broken") == 0 ? BD_STAND_BROKEN : BD_STAND_LOST);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    if (rc != SQLITE_DONE) return bd_fail_db(cat, "mark the drive");
    if (sqlite3_changes(cat->db) == 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    return bd_given_copies_told(cat) == 0 ? BD_OK : bd_fail_db(cat, "mark the drive");
}

bd_status bd_media_found(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET retired_ms=NULL, standing=standing & ~3 WHERE id=?", -1, &u, NULL) != SQLITE_OK)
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

int bd_media_maybe_erased(bd_catalog *cat, const char *root, const char *label, int64_t *ids, int max)
{
    if (max <= 0 || bd_root_locked(root)) return 0; /* locked, not wiped: nothing on it can be read */
    /* This database's folder renamed: not wiped (critique 0.23.0, U161). */
    bd_moved_folder moved;
    if (bd_media_moved_folder(cat, root, 0, &moved)) return 0;
    int n = 0;
    int64_t hw_id = 0;
    if (bd_media_match_disk(cat, root, &hw_id) == BD_OK && hw_id) {
        char *at = bd_media_find_any(cat, hw_id, root);
        if (!at) ids[n++] = hw_id;
        free(at);
    }
    bd_drive_hw hw;
    int have_hw = (bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_read(root, &hw)) == 0;
    bd_disk_ident me;
    memset(&me, 0, sizeof(me));
    if (have_hw) bd_disk_ident_of(&hw, &me);
    int tells = bd_serial_tells(me.serial) && !bd_serial_shared(cat, &me);
    int64_t total = 0, freeb = 0;
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    sqlite3_stmt *q;
    /* Asked about, whatever the time away (critique 0.23.0, U09): a drive
     * last seen at this very folder, or one with this name and about this
     * size. Not seen for BD_AWAY_DAYS days, the name or the size alone. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root, (?1<>'' AND lower(trim(m.label))=lower(trim(?1))),"
                           " ((?2>0 AND m.total_bytes>0 AND abs(m.total_bytes-?2)*50<=?2) OR (?7>0 AND h.disk_bytes>0 AND h.disk_bytes=?7)),"
                           " COALESCE(m.last_seen_ms,0)<?3, h.serial, CASE WHEN drive_maybe_wiped(m.standing) THEN m.seen_at END, COALESCE(h.disk_bytes,0)"
                           " FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id"
                           " WHERE m.retired_ms IS NULL AND m.secondary=0 AND m.id<>?6"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " ORDER BY (?1<>'' AND lower(trim(m.label))=lower(trim(?1))) DESC, COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK) {
        bd_fail_db(cat, "compare the disk");
        return n;
    }
    sqlite3_bind_text(q, 1, label ? label : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, total);
    sqlite3_bind_int64(q, 3, bd_now_ms() - (int64_t)BD_AWAY_DAYS * 24 * 3600 * 1000);
    sqlite3_bind_int64(q, 6, hw_id);
    sqlite3_bind_int64(q, 7, have_hw && hw.disk_bytes > 0 ? hw.disk_bytes : 0);
    typedef struct { int64_t id; int here; } maybe_t;
    maybe_t *maybe = NULL;
    int nm = 0, cap = 0;
    while (bd_row(cat, q)) {
        const char *last = (const char *)sqlite3_column_text(q, 1);
        int named = sqlite3_column_int(q, 2), sized = sqlite3_column_int(q, 3), away = sqlite3_column_int(q, 4);
        int here = last && *last && bd_same_root(last, root);
        /* A disk that tells itself apart is not a drive that was another disk. */
        const char *serial = (const char *)sqlite3_column_text(q, 5);
        if (tells && serial && bd_serial_tells(serial) && !bd_same_serial(serial, me.serial)) continue;
        if (!bd_disk_sizes_fit(sqlite3_column_int64(q, 7), me.bytes)) continue;
        /* Said to be another disk before, or known to be: not asked again. */
        if (bd_told_apart(cat, sqlite3_column_int64(q, 0), &me)) continue;
        const char *seen = (const char *)sqlite3_column_text(q, 6); /* found there as one that may be it (BD_STAND_LIKELY_WIPED) */
        int looks = seen && *seen && bd_one_volume(seen, root); /* or in a folder of it */
        if (!(here || looks || (named && sized) || (away && (named || sized)))) continue;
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

/* The disk at root has other numbers from partitioning and formatting than the
 * drive's last had. */
static int other_numbers(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    bd_disk_ident me, was;
    hw_reader(root, &hw);
    bd_disk_ident_of(&hw, &me);
    return bd_disk_last(cat, media_id, &was) && bd_disk_other_numbers(&was, &me);
}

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
    bd_status s = fail_moved(cat, root, 0); /* its folder renamed or moved: not wiped */
    if (s != BD_OK) return s;
    /* Its serial number alone does not say so: a dock gives every disk one. */
    s = match_hardware(cat, root, media_id);
    if (s == BD_OK && other_numbers(cat, *media_id, root)) {
        *media_id = 0;
        s = BD_ERR_NOT_FOUND;
    }
    return s == BD_ERR_NOT_FOUND ? match_wiped(cat, root, media_id) : s;
}

/* The known drive, not plugged in, whose model, serial number and size the
 * disk at root has. */
static bd_status match_hardware(bd_catalog *cat, const char *root, int64_t *media_id)
{
    bd_drive_hw hw;
    int rc = bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_read(root, &hw);
    if (rc != 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s says nothing about itself", root);
    /* Not when the serial number is known to be shared: some USB adapters
     * give every disk in them the same one, so a new disk of the same size
     * would match. */
    bd_disk_ident me, was;
    bd_disk_ident_of(&hw, &me);
    sqlite3_stmt *q;
    if (bd_serial_tells(me.serial) && !bd_serial_shared(cat, &me)) {
        if (sqlite3_prepare_v2(cat->db, "SELECT m.id FROM media m WHERE m.retired_ms IS NULL AND m.secondary<>" BD_STR(BD_OTHER_DISK)
                                        " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) ORDER BY m.id",
                               -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "compare the disk");
        while (!*media_id && bd_row(cat, q))
            if (bd_disk_last(cat, sqlite3_column_int64(q, 0), &was) && bd_disk_compare(&was, &me, 0) == BD_DISK_SERIAL)
                *media_id = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    return *media_id ? BD_OK : bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s is not one of your drives", root);
}

/* The known drive, not plugged in, whose disk is at root as bd_media_note_wiped
 * finds it, so that a disk said to be a wiped drive is never "not one of your
 * drives" too: one found wiped or last seen at root by the rule for its place,
 * any other by the stricter one for a disk that is somewhere else. */
static bd_status match_wiped(bd_catalog *cat, const char *root, int64_t *media_id)
{
    struct { int64_t id; int here; } v[64];
    int n = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.last_root, drive_wiped(m.standing)"
                           " FROM media m WHERE m.secondary=0 AND m.retired_ms IS NULL"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " ORDER BY 3 DESC, COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "compare the disk");
    while (n < 64 && bd_row(cat, q)) {
        const char *last = (const char *)sqlite3_column_text(q, 1);
        v[n].here = sqlite3_column_int(q, 2) || (last && *last && bd_same_root(last, root));
        v[n++].id = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n && !*media_id; i++) {
            if (v[i].here != !pass || (pass ? bd_media_disk_elsewhere(cat, v[i].id, root) : bd_wiped_disk_is(cat, v[i].id, root)) != 2) continue;
            char *at = bd_media_find_any(cat, v[i].id, root);
            if (!at) *media_id = v[i].id;
            free(at);
        }
    return *media_id ? BD_OK : bd_fail(cat, BD_ERR_NOT_FOUND, "the disk at %s is not one of your drives", root);
}

static int media_there(bd_catalog *cat, int64_t media_id);

/* What is at root, where the drive was until now. */
static bd_drive_now drive_now(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *q;
    int wiped = 0, maybe = 0, main_drive = 0, hit = 0, moved = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT drive_wiped(standing), drive_maybe_wiped(standing), secondary=0, drive_hit(standing), drive_moved(standing) FROM media WHERE id=?1",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            wiped = sqlite3_column_int(q, 0);
            maybe = sqlite3_column_int(q, 1);
            main_drive = sqlite3_column_int(q, 2);
            hit = sqlite3_column_int(q, 3);
            moved = sqlite3_column_int(q, 4);
        }
        sqlite3_finalize(q);
    }
    bd_stat_t st;
    if (hit && root && bd_stat(root, &st) == 0) return BD_DRIVE_HIT;
    if (wiped) return BD_DRIVE_WIPED;
    if (moved) return BD_DRIVE_MOVED;
    if (maybe) return BD_DRIVE_MAYBE_WIPED;
    if (!main_drive || !root || bd_root_locked(root)) return BD_DRIVE_AWAY;
    char *dir = bd_media_catalog_dir(cat, root);
    int folder = dir && bd_stat(dir, &st) == 0 && st.is_dir;
    free(dir);
    /* With another drive's ID file in it, it is that drive's folder. */
    return folder && bd_media_at(cat, root, NULL) != 1 ? BD_DRIVE_NO_ID : BD_DRIVE_AWAY;
}

char *bd_media_last_root(bd_catalog *cat, int64_t media_id)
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
        root = bd_media_last_root(cat, media_id);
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

void bd_media_seen_at(bd_catalog *cat, int64_t media_id, char **seen_at, char **belongs_at)
{
    sqlite3_stmt *q;
    *seen_at = *belongs_at = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT seen_at, belongs_at FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        if (sqlite3_column_text(q, 0)) *seen_at = bd_strdup((const char *)sqlite3_column_text(q, 0));
        if (sqlite3_column_text(q, 1)) *belongs_at = bd_strdup((const char *)sqlite3_column_text(q, 1));
    }
    sqlite3_finalize(q);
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
    if (bd_fail_away(cat)) return BD_ERR_DB;
    char *label = bd_media_label_of(cat, media_id), *at = bd_media_last_root(cat, media_id);
    char *seen = NULL, *belongs = NULL;
    if (!at) at = bd_strdup("");
    if (!label || !at) {
        free(label);
        free(at);
        return BD_ERR_DRIVE_GONE;
    }
    bd_drive_now now = bd_media_look(cat, media_id);
    /* There again by now: it was away as the job asked; or left alone. */
    if (now == BD_DRIVE_THERE) now = bd_media_hit(cat, media_id) ? BD_DRIVE_HIT : BD_DRIVE_AWAY;
    if (now_out) *now_out = now;
    bd_status s;
    if (now == BD_DRIVE_MOVED || now == BD_DRIVE_MAYBE_WIPED) bd_media_seen_at(cat, media_id, &seen, &belongs);
    switch (now) {
    case BD_DRIVE_MOVED:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "\"%s\" is there, but its BRODALF folder was moved or renamed: it is %s now. Put it back to %s, and the drive is known "
                    "again; until then its copies do not count",
                    label, seen ? seen : "?", belongs ? belongs : "?");
        break;
    case BD_DRIVE_WIPED:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "\"%s\" looks wiped: its disk is there, but its copies are gone from it, so they do not count. Set it up again, "
                    "then back up to it",
                    label);
        break;
    case BD_DRIVE_MAYBE_WIPED:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "the disk at %s, where \"%s\" was, has none of its copies: it is another disk, or that drive, wiped. Set it up "
                    "and say which, then back up to it",
                    seen ? seen : at, label);
        break;
    case BD_DRIVE_HIT:
        s = bd_fail(cat, BD_ERR_DRIVE_GONE,
                    "\"%s\" looks hit by ransomware: other files or contents are where its copies were. Unplug it now. Its copies do "
                    "not count, and nothing is written to it until every copy on it was checked",
                    label);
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
    free(seen);
    free(belongs);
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
        size_t at = strcspn(rh.disk_now, "@");
        if (!at || at != strcspn(hw->disk_now, "@") || strncmp(rh.disk_now, hw->disk_now, at) != 0) continue;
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
    bd_disk_ident me, was;
    bd_disk_ident_of(&hw, &me);
    bd_disk_last(cat, media_id, &was);
    /* Another serial number, but its own partition table: the same disk in
     * another USB case. */
    int other_case = bd_disk_compare(&was, &me, 1) == BD_DISK_CASE;
    /* Formatted there, its volume is new too: as unsure as it is said to be. */
    if (wiped && !other_case) other_case = bd_wiped_disk_is(cat, media_id, root) || bd_media_disk_elsewhere(cat, media_id, root);
    if (!other_case && bd_serial_tells(was_serial) && bd_serial_tells(hw.serial) && !bd_same_serial(was_serial, hw.serial)) {
        snprintf(why, cap, "the disk at %s says serial number %s, and \"%s\" was on a disk with serial number %s%s%s", root, hw.serial,
                 label, was_serial, was_model[0] ? ", " : "", was_model);
        return 2;
    }
    if (!bd_disk_sizes_fit(was_bytes, hw.disk_bytes)) {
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
    int told = (bd_serial_tells(was_serial) && bd_serial_tells(hw.serial)) || (was_bytes > 0 && hw.disk_bytes > 0);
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
                           " WHERE m.secondary=0 AND m.retired_ms IS NULL AND m.id<>? ORDER BY m.id",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        while (bd_row(cat, q)) {
            const char *ol = (const char *)sqlite3_column_text(q, 1), *oroot = (const char *)sqlite3_column_text(q, 2);
            const char *ouuid = (const char *)sqlite3_column_text(q, 3), *oserial = (const char *)sqlite3_column_text(q, 5);
            const char *ovol = (const char *)sqlite3_column_text(q, 7);
            int64_t obytes = sqlite3_column_type(q, 6) == SQLITE_NULL ? -1 : sqlite3_column_int64(q, 6);
            /* Plugged in somewhere else now: this disk is not that one. */
            if (oroot && !bd_same_root(oroot, root) && bd_holds_media_id(cat, oroot, ouuid)) continue;
            int vol_same = ovol && *ovol && hw.volume_serial[0] && same_text_nocase(ovol, hw.volume_serial);
            int disk_same = bd_serial_tells(oserial) && bd_serial_tells(hw.serial)
                                ? bd_same_serial(oserial, hw.serial)
                                : !bd_serial_tells(oserial) && !bd_serial_tells(hw.serial) && (obytes <= 0 || hw.disk_bytes <= 0 || obytes == hw.disk_bytes);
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
            if (!other[0] && oroot && bd_same_root(oroot, root)) snprintf(other, sizeof(other), "%s", ol);
        }
        sqlite3_finalize(q);
    }
    /* Only its place: said, as it may be the drive at another letter or
     * mount folder. */
    if (last[0] && !bd_same_root(last, root)) {
        snprintf(why, cap, "\"%s\" was last seen at %s", label, last);
        soft = 1;
    }
    /* Its make and size, or a serial number that every disk in a dock has, and no
     * more: another disk, as well. */
    if (wiped && told && (bd_serial_tells(was.serial) && bd_same_serial(was.serial, me.serial)
                              ? bd_disk_other_numbers(&was, &me)
                              : bd_wiped_disk_is(cat, media_id, root) != 2 && bd_media_disk_elsewhere(cat, media_id, root) != 2)) {
        snprintf(why, cap, "the disk at %s may as well be another one: what it says of itself does not tell it from \"%s\"", root, label);
        return 1;
    }
    if (other[0]) {
        size_t n = strlen(why);
        snprintf(why + n, cap - n, "%sthe drive \"%s\" was last seen at %s", n ? "; " : "", other, root);
        soft = 1;
    }
    return soft;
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
                           "SELECT m.id, m.last_root FROM media m WHERE m.retired_ms IS NULL AND m.secondary<>" BD_STR(BD_OTHER_DISK)
                           " AND m.last_root IS NOT NULL AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                           " ORDER BY COALESCE(m.last_seen_ms,0) DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return 1;
    while (!*media_id && bd_row(cat, q))
        if (bd_same_root((const char *)sqlite3_column_text(q, 1), root)) *media_id = sqlite3_column_int64(q, 0);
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
    int old = bd_media_file_state(path, &mf) == 0 && same_text_nocase(mf.catalog_uuid, cat->uuid) && bd_media_id_stale(cat, &mf);
    free(path);
    return old;
}

/* fn for root when it holds a drive's folder from before that was set up again,
 * whose copies count for nothing: not when the drive is marked lost. */
typedef struct { bd_catalog *cat; bd_older_fn fn; void *ctx; char **told; int n; } older_look;

static void older_at(older_look *o, const char *root)
{
    int64_t id = 0;
    for (int i = 0; i < o->n; i++)
        if (bd_same_root(o->told[i], root)) return;
    if (bd_root_locked(root) || !bd_media_id_old(o->cat, root) || bd_media_at(o->cat, root, &id) != 1 || !id) return;
    if (bd_drive_stands(o->cat, id, BD_STAND_LOST | BD_STAND_BROKEN)) return;
    char **more = realloc(o->told, (size_t)(o->n + 1) * sizeof(*more));
    if (!more) return;
    o->told = more;
    if ((o->told[o->n] = bd_strdup(root)) != NULL) o->n++;
    o->fn(o->ctx, id, root);
}

void bd_media_older_folders(bd_catalog *cat, bd_older_fn fn, void *ctx)
{
    older_look o = {cat, fn, ctx, NULL, 0};
    sqlite3_stmt *q;
    if (!cat || !cat->db) return;
    /* Where each drive that was set up again is now, and the same folder on every
     * volume plugged in. */
    char **last = NULL, **tops = NULL;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT last_root FROM media WHERE setup_ms IS NOT NULL AND secondary=0 AND last_root<>''"
                                    " UNION SELECT s.value FROM media m JOIN settings s ON s.key='place_before:'||m.id WHERE m.setup_ms IS NOT NULL AND m.secondary=0",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        char **more = realloc(last, (size_t)(n + 1) * sizeof(*more));
        if (!more) break;
        last = more;
        if ((last[n] = bd_strdup((const char *)sqlite3_column_text(q, 0))) != NULL) n++;
    }
    sqlite3_finalize(q);
    if (n) tops = bd_volume_tops();
    for (int i = 0; i < n; i++) older_at(&o, last[i]);
    for (size_t t = 0; tops && tops[t]; t++) {
        older_at(&o, tops[t]);
        for (int i = 0; i < n; i++) {
            char *there = bd_same_place_on(last[i], tops[t]);
            if (there) older_at(&o, there);
            free(there);
        }
        free(tops[t]);
    }
    free(tops);
    for (int i = 0; i < n; i++) free(last[i]);
    free(last);
    for (int i = 0; i < o.n; i++) free(o.told[i]);
    free(o.told);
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
                           " WHERE retired_ms IS NULL AND secondary=0",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int64(q, 0) > 0 && sqlite3_column_int64(q, 1) > 0)
        big = sqlite3_column_int64(q, 2);
    sqlite3_finalize(q);
    return big;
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
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, label, encrypted, secondary, COALESCE(hide_names,0) FROM media WHERE id=?",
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
    /* The folder it was set up in went with its copies: it is made again. */
    int its_own = bd_stat_ex(root, &st) == 1 && bd_wiped_disk_there(cat, media_id, root);
    if (!its_own && (bd_stat(root, &st) != 0 || !st.is_dir)) return bd_fail(cat, BD_ERR_NOT_FOUND, "%s is not a drive or folder", root);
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
    /* Not when its folder is on that disk under another name or in another
     * folder: its copies are there. */
    if (fail_moved(cat, root, media_id) != BD_OK || fail_moved(cat, root, 0) != BD_OK) {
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
    int64_t looked = 0, there = bd_media_copies_present(cat, media_id, root, &looked);
    if (there > 0) {
        free(path);
        return bd_fail(cat, BD_ERR_EXISTS,
                       "the disk at %s still holds copies of \"%s\" (%lld of the %lld looked for are right), so it was not "
                       "wiped; nothing was changed. Set it up again as that drive with its copies still on it instead",
                       root, mf.label, (long long)there, (long long)looked);
    }
    /* Every copy on it is marked missing, and the catalog saved so, before
     * its ID file is written back: a power cut in between leaves a disk not
     * known yet (set up again) whose copies do not count, never the drive
     * known again with copies that count but are gone. */
    sqlite3_stmt *u;
    int64_t now = bd_now_ms();
    int txn = bd_txn_begin(cat);
    if (sqlite3_prepare_v2(cat->db, "UPDATE copies SET state='missing', last_quick_check_ms=?2 WHERE media_id=?1 AND state<>'missing'",
                           -1, &u, NULL) != SQLITE_OK) {
        free(path);
        bd_status f = bd_fail_db(cat, "mark the copies missing");
        bd_txn_end(cat, txn, 0);
        return f;
    }
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_int64(u, 2, now);
    int rc = bd_step_change(cat, u);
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
        bd_status f = bd_fail_db(cat, "mark the copies missing");
        bd_txn_end(cat, txn, 0);
        return f;
    }
    /* Nothing recorded on it counts that a backup has not put there again,
     * nor are the copies of the database it held there now (critique
     * 0.23.0, U16), nor is the old disk's reading: the disk as it is now is
     * read below, not compared with the one it was (U153). Which of the disks
     * that look alike it is stays known (bd_disk_read_anew). */
    bd_media_another_disk(cat, root, media_id); /* and it is none of the others that it looks like */
    bd_drive_doubt_over(cat, media_id);
    if (rc == SQLITE_DONE &&
        sqlite3_prepare_v2(cat->db, "DELETE FROM media_catalog WHERE media_id=?1", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, media_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    bd_disk_read_anew(cat, media_id);
    /* Test data that waited went with the wipe: the test is forgotten, as
     * when its data is found gone (full pass 0.23.0, U123). So did the
     * files with no record in copies. */
    {
        char sql[400];
        snprintf(sql, sizeof(sql),
                 "UPDATE drive_tests SET result='dropped', ended_ms=%lld WHERE media_id=%lld AND result IS NULL;"
                 " DELETE FROM plain_left WHERE media_id=%lld; DELETE FROM forgotten_copies WHERE media_id=%lld;",
                 (long long)now, (long long)media_id, (long long)media_id, (long long)media_id);
        bd_exec(cat, sql);
    }
    /* Where it was until now: if it was another disk after all, its folder is
     * looked for there too (bd_media_older_folders). */
    char *before = bd_media_last_root(cat, media_id), place_key[48];
    snprintf(place_key, sizeof(place_key), "place_before:%lld", (long long)media_id);
    if (before && *before) bd_setting_set(cat, place_key, before);
    free(before);
    /* An ID file of the drive written before now is an old one from now
     * on: on the disk it was before, never taken for it (critique 0.25.0,
     * 3). */
    note_setup_again(cat, media_id, &mf);
    bd_status s = bd_txn_end(cat, txn, 1) == 0 ? bd_catalog_save(cat) : bd_fail_db(cat, "mark the copies missing");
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
    s = plugged_in(cat, media_id, root, NULL, NULL);
    if (s == BD_OK) bd_media_told_begin(cat, media_id, root);
    return s;
}

bd_status bd_media_id_rewrite(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, label, encrypted, secondary, COALESCE(hide_names,0) FROM media WHERE id=?",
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
    int64_t looked = 0, there = bd_media_copies_present(cat, media_id, root, &looked);
    if (looked > 0 && there == 0) {
        free(path);
        return bd_fail(cat, BD_ERR_NOT_FOUND,
                       "none of the %lld copies of \"%s\" looked for are on the disk at %s as they were written: if it is that "
                       "drive, set it up again as wiped; nothing was changed",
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
    int rc = bd_step_change(cat, u);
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
    s = plugged_in(cat, media_id, root, NULL, NULL);
    if (s != BD_OK) return s;
    /* Those of its copies that are not right do not count. */
    bd_media_look_copies(cat, media_id, root, NULL, NULL);
    return BD_OK;
}

/* The same folder, reached by the same full path. */
int bd_same_root(const char *a, const char *b)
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
 * (bd_media_id_stale). */
int bd_holds_media_id(bd_catalog *cat, const char *root, const char *uuid)
{
    char *path = NULL;
    bd_media_file mf;
    int yes = bd_media_file_path(cat, root, &path) == BD_OK && bd_media_file_read(path, &mf) == 0 &&
              same_text_nocase(mf.catalog_uuid, cat->uuid) && same_text_nocase(mf.media_uuid, uuid) && !bd_media_id_stale(cat, &mf);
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
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, label, last_root FROM media WHERE id=? AND retired_ms IS NULL AND secondary<>" BD_STR(BD_OTHER_DISK), -1, &q,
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
        if (!found && !bd_same_root(cand[i], last) && bd_holds_media_id(cat, cand[i], uuid)) found = bd_strdup(cand[i]);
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

const char *bd_test_mounts = NULL;

#ifndef _WIN32
/* Where removable disks are mounted; for tests in bd_test_mounts alone. */
static void places_add(char ***v, size_t *n, size_t *cap)
{
    if (bd_test_mounts) {
        mounts_add(v, n, cap, bd_test_mounts, 1);
        return;
    }
    mounts_add(v, n, cap, "/media", 2);
    mounts_add(v, n, cap, "/run/media", 2);
    mounts_add(v, n, cap, "/mnt", 1);
    mounts_add(v, n, cap, "/Volumes", 1);
}
#else
typedef struct { char **v; size_t n; } made_up_tops;

static int made_up_top(void *ctx, const char *name, int is_dir)
{
    made_up_tops *t = ctx;
    char **more = is_dir ? realloc(t->v, (t->n + 2) * sizeof(*more)) : NULL;
    if (!more) return 0;
    t->v = more;
    if ((t->v[t->n] = bd_sprintf("%s/%s", bd_test_mounts, name)) != NULL) t->n++;
    t->v[t->n] = NULL;
    return 0;
}
#endif

char **bd_volume_tops(void)
{
    char **v = NULL;
    size_t n = 0;
#ifdef _WIN32
    if (bd_test_mounts) { /* tests alone: its folders are the volumes there are */
        made_up_tops t = {NULL, 0};
        bd_list_kinds(bd_test_mounts, made_up_top, &t);
        return t.v;
    }
    unsigned letters = bd_drive_letters();
    v = calloc(27, sizeof(*v));
    for (int i = 2; v && i < 26; i++)
        if ((letters & (1u << i)) && (v[n] = bd_sprintf("%c:\\", 'A' + i)) != NULL) n++;
#else
    size_t cap = 0, all;
    places_add(&v, &n, &cap);
    all = n;
    n = 0;
    for (size_t i = 0; i < all; i++) {
        char *top = NULL;
        int detachable, r = bd_test_volume_top ? bd_test_volume_top(v[i], &top, &detachable) : 1;
        if (r > 0) r = bd_volume_top(v[i], &top, &detachable);
        int is = r == 0 && top && bd_same_root(top, v[i]);
        free(top);
        if (is) v[n++] = v[i];
        else free(v[i]);
    }
    if (v) v[n] = NULL; /* mounts_add leaves room */
#endif
    return v;
}

char *bd_media_find_any(bd_catalog *cat, int64_t media_id, const char *except_root)
{
    sqlite3_stmt *q;
    char uuid[64] = "", *last = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid, last_root FROM media WHERE id=? AND secondary<>" BD_STR(BD_OTHER_DISK), -1, &q, NULL) != SQLITE_OK)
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
    if (last && *last && !(except_root && bd_same_root(last, except_root)) && bd_holds_media_id(cat, last, uuid))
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
        char **made_up = bd_test_mounts ? bd_volume_tops() : NULL;
        for (int i = 2; i < 26; i++) {
            if (!(letters & (1u << i)) || bd_test_mounts) continue;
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
        for (size_t i = 0; made_up && made_up[i]; i++) {
            if (!found && !(except_root && bd_same_root(made_up[i], except_root)) && bd_holds_media_id(cat, made_up[i], uuid)) found = made_up[i];
            else free(made_up[i]);
        }
        free(made_up);
#else
        places_add(&v, &n, &cap);
#endif
    }
    for (size_t i = 0; i < n; i++) {
        if (!found && !(except_root && bd_same_root(v[i], except_root)) && bd_holds_media_id(cat, v[i], uuid)) found = v[i];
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
                           "||quote(health)||quote(table_id) FROM media_hardware WHERE media_id=?1),'')||'|'||"
                           "COALESCE((SELECT quote(standing)||quote(doubt_root)||quote(doubt_other)||quote(disk_id)||"
                           "COALESCE((SELECT quote(sure)||quote(twin)||quote(maybe) FROM disks WHERE id=disk_id),'')"
                           " FROM media WHERE id=?1),'')||"
                           "COALESCE((SELECT value FROM settings WHERE key='alike_disks:'||?1),'')", /* told from others for good (drivefind.c) */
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
struct drive_before {
    int64_t media_id;
    char *last_root;
    bd_disk_ident disk;
};

static struct drive_before *before_of(bd_catalog *cat, int64_t media_id)
{
    for (size_t i = 0; i < cat->n_drives_before; i++)
        if (cat->drives_before[i].media_id == media_id) return &cat->drives_before[i];
    return NULL;
}

static void remember_before(bd_catalog *cat, int64_t media_id)
{
    struct drive_before *b = before_of(cat, media_id);
    if (!b) {
        struct drive_before *more = realloc(cat->drives_before, (cat->n_drives_before + 1) * sizeof(*more));
        if (!more) return;
        cat->drives_before = more;
        b = &more[cat->n_drives_before++];
        memset(b, 0, sizeof(*b));
        b->media_id = media_id;
    }
    free(b->last_root);
    b->last_root = bd_media_last_root(cat, media_id);
    bd_disk_last(cat, media_id, &b->disk);
}

void bd_drives_before_free(bd_catalog *cat)
{
    for (size_t i = 0; i < cat->n_drives_before; i++) free(cat->drives_before[i].last_root);
    free(cat->drives_before);
    cat->drives_before = NULL;
    cat->n_drives_before = 0;
}

/* 1 if the disk at root is the one the drive was on before this session, 0
 * if not, -1 if that cannot be told. */
static int disk_was(const char *root, const bd_disk_ident *was)
{
    bd_drive_hw hw;
    if (hw_reader(root, &hw) != 0) return -1;
    bd_disk_ident now;
    bd_disk_ident_of(&hw, &now);
    bd_disk_same same = bd_disk_compare(was, &now, 1);
    if (same == BD_DISK_OTHER || same == BD_DISK_CASE) return 0;
    if (same != BD_DISK_UNTOLD) return 1;
    return was->bytes > 0 && now.bytes > 0 ? 1 : -1;
}

/* Of two folders that hold the drive's ID at once, 1 if now (the one
 * plugged in later) is where the drive was before: on the disk it was on,
 * else at the folder it was last seen at. 0 keeps the first one found. */
static int now_is_original(bd_catalog *cat, int64_t media_id, const char *first, const char *now)
{
    const struct drive_before *w = before_of(cat, media_id);
    if (!w) return 0;
    int a = disk_was(first, &w->disk), b = disk_was(now, &w->disk);
    if (a != b && a >= 0 && b >= 0) return b == 1;
    return w->last_root && *w->last_root && bd_same_root(w->last_root, now) && !bd_same_root(w->last_root, first);
}

/* The drive's free space as last noted, when this database is not the only
 * one of its kind there was (recovered from a copy, or one that took in
 * another), and has put no copy of its own on the drive: the other one may
 * go on there with a backup that was cut off, and put no new copy of the
 * database there first (own_copy_there). Else -1. */
static int64_t apart_free(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT CASE WHEN (SELECT COUNT(*) FROM lines)>1 AND NOT EXISTS(SELECT 1 FROM media_catalog p JOIN saves s ON s.save_id=p.save_id"
                                    " JOIN lines l ON l.line_id=s.line_id AND l.own<>0 WHERE p.media_id=media.id) THEN free_bytes END FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_type(q, 0) != SQLITE_NULL) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static int64_t good_copies(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM copies WHERE media_id=? AND state='ok'", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static void older_key(char key[48], int64_t media_id)
{
    snprintf(key, 48, "older_folder:%lld", (long long)media_id);
}

/* A drive was set up again as wiped, and its BRODALF folder from before is
 * back at the drive's place, on its disk, while the one set up since is
 * nowhere: it was not wiped after all. Then the drive is that folder again.
 * Nothing recorded of the other one holds here, so all that is recorded of the
 * drive's copies is taken off, and what is here is told as on a drive of
 * another PC (unlisted.c): by its place, size and date, and by its checksum
 * where those leave a doubt; each is read back later. The same the other way
 * round, should that other folder come back. Nothing on the disk changes. */
static int other_folder_back(bd_catalog *cat, const char *root, const bd_media_file *mf, bd_log_fn log, void *log_ctx)
{
    char key[48], v[8], sql[900];
    int64_t id = bd_media_id_for_uuid(cat, mf->media_uuid), setup = 0;
    if (!id || mf->secondary) return 0;
    older_key(key, id);
    int older = bd_media_id_stale_since(cat, mf, &setup);
    if (!older && !(setup && mf->created_ms > setup && bd_setting_get(cat, key, v, sizeof(v)))) return 0;
    if (bd_drive_stands(cat, id, BD_STAND_LOST | BD_STAND_BROKEN | BD_STAND_HIT)) return 0;
    if (older && !bd_volume_of_its_own(cat, id, root)) return 0;
    char *at = older ? bd_media_find_any(cat, id, root) : NULL, *now = bd_connected_root(cat, id);
    int there = at != NULL || (now && !bd_same_root(now, root) && media_there(cat, id));
    free(at);
    free(now);
    if (there) return 0;
    int own = bd_txn_begin(cat);
    snprintf(sql, sizeof(sql),
             "DELETE FROM copies WHERE media_id=%lld; DELETE FROM plain_left WHERE media_id=%lld; DELETE FROM forgotten_copies WHERE media_id=%lld;"
             " DELETE FROM media_catalog WHERE media_id=%lld; DELETE FROM jobs WHERE kind='wiped' AND media_id=%lld;"
             " UPDATE media SET setup_ms=%lld WHERE id=%lld;",
             (long long)id, (long long)id, (long long)id, (long long)id, (long long)id, (long long)mf->created_ms, (long long)id);
    int bad = own < 0 || bd_exec(cat, sql) != 0;
    if (!bad) bd_setting_set(cat, key, "1");
    if (!bad) bd_unlisted_due_set(cat, id, 1);
    if (own >= 0 && bd_txn_end(cat, own, !bad) != 0) bad = 1;
    if (bad) return 0;
    char *label = bd_media_label_of(cat, id);
    bd_logf(log, log_ctx,
            older ? "the BRODALF folder of \"%s\" from before it was set up again is back at %s, so the drive was not wiped; what was copied to it since is "
                    "not in that folder"
                  : "the BRODALF folder of \"%s\" at %s is the one it was set up again with", label ? label : "?", root);
    free(label);
    return 1;
}

#define WENT_WITH_THE_WIPE                                                                                       \
    "media_id=?1 AND state='missing' AND EXISTS(SELECT 1 FROM jobs jw WHERE jw.media_id=?1 AND jw.kind='wiped' AND jw.started_ms>=copies.written_ms)"

/* The drive was set up again as wiped, and copies that went with the wipe are
 * where they were: a person put its folder from before together with the one
 * made since. Looked for as on a drive of another PC (bd_unlisted_look). A
 * few of them are asked for, each time the drive is plugged in. */
static int look_for_those_back(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *q;
    char *own = bd_media_catalog_dir(cat, root), *dir = own ? bd_sprintf("%s/", own) : NULL;
    int back = 0;
    free(own);
    if (dir && sqlite3_prepare_v2(cat->db,
                                  "SELECT path_on_media, stored_size FROM (SELECT path_on_media, stored_size FROM copies WHERE " WENT_WITH_THE_WIPE " ORDER BY id LIMIT 20)"
                                  " UNION SELECT path_on_media, stored_size FROM (SELECT path_on_media, stored_size FROM copies WHERE " WENT_WITH_THE_WIPE
                                  " ORDER BY id DESC LIMIT 20)",
                                  -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        while (!back && bd_row(cat, q)) back = bd_copy_there(dir, (const char *)sqlite3_column_text(q, 0), sqlite3_column_int64(q, 1));
        sqlite3_finalize(q);
    }
    free(dir);
    if (!back || sqlite3_prepare_v2(cat->db, "DELETE FROM copies WHERE " WENT_WITH_THE_WIPE, -1, &q, NULL) != SQLITE_OK) return 0;
    int own_txn = bd_txn_begin(cat);
    sqlite3_bind_int64(q, 1, media_id);
    int ok = sqlite3_step(q) == SQLITE_DONE;
    sqlite3_finalize(q);
    if (ok) bd_unlisted_due_set(cat, media_id, 1);
    if (own_txn >= 0 && bd_txn_end(cat, own_txn, ok) != 0) ok = 0;
    return ok;
}

void bd_media_stay(bd_catalog *cat, int64_t media_id)
{
    cat->stays = media_id;
}

static bd_status connect_at(bd_catalog *cat, const char *root, int64_t *out_media_id, bd_log_fn log, void *log_ctx)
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
    int adopted = other_folder_back(cat, root, &mf, log, log_ctx); /* the drive is that folder from now on */
    if (!adopted && bd_media_id_stale_since(cat, &mf, &again)) {
        /* One the drive was on once is read from all the same. */
        if (!mf.secondary) bd_other_disk_old(cat, bd_media_id_for_uuid(cat, mf.media_uuid), root, log, log_ctx);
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
                       "or this one: it is not taken for \"%s\", and its copies do not count. To have those copies "
                       "count, set the folder up as a drive of its own (drive ... <another name> --new); nothing was done",
                       root, mf.label, day, mf.label);
    }

    int64_t id = bd_media_id_for_uuid(cat, mf.media_uuid), set_up = 0;
    if (!id) {
        /* The drive knows this catalog but the catalog lost the drive, for
         * example after restoring an older catalog backup. Re-register it,
         * under a name no other drive has (critique 0.23.0, U157). */
        char want[256], label[300];
        snprintf(want, sizeof(want), "%s", mf.label);
        if (!want[0]) snprintf(want, sizeof(want), "Recovered drive");
        snprintf(label, sizeof(label), "%s", want);
        for (int k = 2; k < 1000 && bd_media_named(cat, label, 0); k++) snprintf(label, sizeof(label), "%s (%d)", want, k);
        id = bd_media_insert(cat, mf.media_uuid, label, mf.encrypted);
        if (!id) return bd_fail_db(cat, "re-register drive");
        if (mf.secondary) media_set_secondary(cat, id);
        if (mf.hide_names) media_set_hide_names(cat, id);
        if (strcmp(label, want) != 0)
            bd_logf(log, log_ctx, "re-registered drive \"%s\" as \"%s\", as another drive is called \"%s\"", want, label, want);
        else
            bd_logf(log, log_ctx, "re-registered drive \"%s\"", mf.label);
        bd_unlisted_due_set(cat, id, 1);
        before = -1;
        set_up = mf.created_ms > 0 && mf.created_ms < bd_now_ms() ? mf.created_ms : 0;
    }
    char *state = before >= 0 ? counting_state(cat, id) : NULL;
    /* Plugged in somewhere else too, with the same ID file there: two disks
     * at once, one most likely a clone of the other. The one the drive was
     * on before stays the drive, as far as that can be told; else the one
     * found first, as when both were seen the last time. */
    char *was = bd_connected_root(cat, id);
    if (!was) remember_before(cat, id);
    if (was && !bd_same_root(was, root) && bd_holds_media_id(cat, was, mf.media_uuid)) {
        char *first = NULL, *second = NULL;
        int known = bd_media_suspect(cat, id, &second, &first) == 1 && first && second &&
                    ((bd_same_root(first, was) && bd_same_root(second, root)) || (bd_same_root(first, root) && bd_same_root(second, was)));
        int now_first = cat->stays == id ? 0 : known ? bd_same_root(first, root) : now_is_original(cat, id, was, root);
        free(first);
        free(second);
        if (!known) {
            bd_logf(log, log_ctx, "\"%s\" is plugged in at %s and at %s at once: one of the two disks is most likely a copy of the "
                                  "other. Its copies do not count until a check of every copy on it, with the other one unplugged",
                    mf.label, was, root);
            if (now_first) bd_drive_doubt(cat, id, BD_STAND_TWICE, was, root);
            else bd_drive_doubt(cat, id, BD_STAND_TWICE, root, was);
        }
        if (!now_first) {
            bd_other_disk_beside(cat, id, root, log, log_ctx);
            free(was);
            sqlite3_free(state);
            if (known) bd_catalog_noted(cat, before);
            if (out_media_id) *out_media_id = id;
            return BD_OK;
        }
    }
    int64_t free_was = apart_free(cat, id);
    int first = !was, was_connected = was && bd_same_root(was, root);
    char *other = was && !was_connected && bd_holds_media_id(cat, was, mf.media_uuid) ? was : NULL;
    bd_status s = plugged_in(cat, id, root, log, log_ctx);
    if (s != BD_OK) { free(was); sqlite3_free(state); return s; }
    if (other) bd_other_disk_beside(cat, id, other, log, log_ctx);
    free(was);
    if (set_up) {
        /* It was set up by another copy of this database, which may not have known a
         * drive that was on that disk before. */
        char sql[200];
        snprintf(sql, sizeof(sql), "UPDATE media SET added_ms=%lld WHERE id=%lld", (long long)set_up, (long long)id);
        bd_exec(cat, sql);
        snprintf(sql, sizeof(sql), "SELECT id AS x, %lld AS y, %lld AS at FROM media", (long long)id, (long long)set_up);
        bd_drives_held(cat, sql);
    }
    /* Written to since it was here last: another copy of this database may
     * have backed up to it, and been cut off. */
    if (first && free_was > 0 && apart_free(cat, id) < free_was) {
        if (cat->reading) cat->look_unlisted = id;
        else bd_unlisted_due_set(cat, id, 1);
    }
    /* A rename in the app stays in the catalog: the ID file keeps the name
     * the drive was set up with. Writing it again would replace it, which
     * on FAT and exFAT is a delete and then a rename, and a power cut in
     * between would leave the drive with no ID file at all. */
    /* Where it is, its free space and its health figures are readings, to
     * be taken again next time: no change that needs saving of its own.
     * One that changes what counts on it (a new disk, failing health, a
     * clone) is. */
    char *now = state ? counting_state(cat, id) : NULL;
    if (now && strcmp(now, state) == 0) bd_catalog_noted(cat, before);
    sqlite3_free(now);
    sqlite3_free(state);
    /* Copies deleted from it since, lost with a folder a repair of the disk
     * dropped, or written over, do not count from now on. */
    bd_media_look_connected(cat, id, root, log, log_ctx);
    /* Its copies of the database may say which earlier version of a file
     * was current last (U40). */
    bd_drive_test_tidy(cat, id, log, log_ctx);
    int renamed = bd_renamed_back(cat, id, root);
    if (renamed) bd_unlisted_due_set(cat, id, 1);
    int back = adopted || renamed || (!was_connected && look_for_those_back(cat, id, root));
    /* A command that only reads leaves the reading of them to a later one,
     * which says the same. */
    char put_back[48], was_back[8];
    snprintf(put_back, sizeof(put_back), "put_back:%lld", (long long)id);
    back |= bd_unlisted_due(cat, id) && bd_setting_get(cat, put_back, was_back, sizeof(was_back));
    if (back) {
        /* What a drive that was not wiped after all has, or a folder in it that
         * has its own name again: said in those words. */
        int64_t had = good_copies(cat, id);
        bd_unlisted_look(cat, id, NULL, NULL);
        int64_t more = good_copies(cat, id) - had;
        if (more > 0)
            bd_logf(log, log_ctx, more == 1 ? "%lld copy on \"%s\" counts again: read it back to be sure it is whole (check)"
                                            : "%lld copies on \"%s\" count again: read them back to be sure they are whole (check)",
                    (long long)more, mf.label);
        if (bd_unlisted_due(cat, id)) bd_setting_set(cat, put_back, "1");
        else bd_setting_del(cat, put_back);
    } else
        bd_unlisted_look(cat, id, log, log_ctx);
    bd_disk_note_known(cat, id);
    if (out_media_id) *out_media_id = id;
    return BD_OK;
}

bd_status bd_media_connect(bd_catalog *cat, const char *root, int64_t *out_media_id, bd_log_fn log, void *log_ctx)
{
    bd_looked_begin(cat);
    bd_status s = connect_at(cat, root, out_media_id, log, log_ctx);
    bd_looked_end(cat);
    return s;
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
        char *other = b && !bd_same_root(b, now) ? b : a && !bd_same_root(a, now) ? a : NULL;
        both = other && bd_holds_media_id(cat, other, uuid);
        if (both && other_root) *other_root = bd_strdup(other);
    }
    free(a);
    free(b);
    free(now);
    return both;
}

int bd_given_copies_told(bd_catalog *cat)
{
#define GIVEN "copies.state='missing' AND copies.last_quick_check_ms IS NULL AND copies.last_full_check_ms IS NULL" \
              " AND NOT EXISTS(SELECT 1 FROM nodes n WHERE n.current_version_id=copies.version_id AND n.deleted=0)" \
              " AND NOT EXISTS(SELECT 1 FROM copies y JOIN media m ON m.id=y.media_id WHERE y.version_id=copies.version_id AND y.state='ok'" \
              "  AND m.secondary=0 AND NOT drive_gone(m.standing))"
    sqlite3_stmt *q;
    int any = 0;
    /* Asked for first: a scan that changes nothing writes nothing. */
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM media d JOIN copies ON copies.media_id=d.id AND copies.state<>'ok' WHERE " GIVEN " LIMIT 1", -1, &q, NULL) != SQLITE_OK) return -1;
    any = bd_row(cat, q);
    sqlite3_finalize(q);
    return any ? bd_exec(cat, "UPDATE copies SET state='ok' WHERE id IN (SELECT copies.id FROM media d JOIN copies ON copies.media_id=d.id AND copies.state<>'ok' WHERE " GIVEN ")") : 0;
#undef GIVEN
}

/* The records of the copies drive from has that are at dir too, by name
 * and size, given to drive to, as copies not seen there yet: a check, or
 * the next backup, counts each once it read back right (bd_given_copies_told).
 * How many, or -1. */
static int64_t give_copies(bd_catalog *cat, int64_t from, int64_t to, const char *dir)
{
    sqlite3_stmt *q, *i;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, path_on_media, stored_size FROM copies WHERE media_id=? ORDER BY path_on_media", -1, &q,
                           NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR IGNORE INTO copies(version_id, media_id, path_on_media, encrypted, stored_size, stored_mtime_ns,"
                           " written_ms, job, state, last_quick_check_ms) SELECT version_id, ?2, path_on_media, encrypted, stored_size, stored_mtime_ns, written_ms,"
                           " job, 'missing', CASE WHEN state<>'ok' THEN COALESCE(last_quick_check_ms, last_full_check_ms, written_ms, 1) END FROM copies WHERE id=?1",
                           -1, &i, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    sqlite3_bind_int64(q, 1, from);
    int own = bd_txn_begin(cat);
    while (n >= 0 && bd_row(cat, q)) {
        if (!bd_copy_there(dir, (const char *)sqlite3_column_text(q, 1), sqlite3_column_int64(q, 2))) continue;
        sqlite3_reset(i);
        sqlite3_bind_int64(i, 1, sqlite3_column_int64(q, 0));
        sqlite3_bind_int64(i, 2, to);
        n = sqlite3_step(i) == SQLITE_DONE ? n + (sqlite3_changes(cat->db) > 0) : -1;
    }
    if (sqlite3_finalize(q) != SQLITE_OK) n = -1;
    sqlite3_finalize(i);
    if (n > 0 && bd_given_copies_told(cat) != 0) n = -1;
    return bd_txn_end(cat, own, n >= 0) == 0 ? n : -1;
}

/* The folder at root is the drive's from before it was set up again, and its names
 * are hidden with a key made of the drive's own ID, so it can be no other drive:
 * the drive is on two disks, that one and the one it was set up on again, and is
 * known on each as one that turned up on another disk is (otherdisk.c). */
static bd_status hidden_older_back(bd_catalog *cat, int64_t media_id, const char *root, int64_t created_ms, int64_t *copies)
{
    char sql[300];
    int own = bd_txn_begin(cat);
    snprintf(sql, sizeof(sql), "UPDATE media SET setup_ms=%lld WHERE id=%lld; DELETE FROM jobs WHERE kind='wiped' AND media_id=%lld;", (long long)created_ms,
             (long long)media_id, (long long)media_id);
    int bad = own < 0 || bd_exec(cat, sql) != 0;
    if (own >= 0 && bd_txn_end(cat, own, !bad) != 0) bad = 1;
    if (bad) return bd_fail_db(cat, "take the older folder for the drive");
    int64_t id = 0;
    bd_status s = bd_media_connect(cat, root, &id, NULL, NULL);
    if (s != BD_OK) return s;
    bd_unlisted_due_set(cat, id, 1);
    bd_unlisted_look(cat, id, NULL, NULL);
    if (copies) *copies = good_copies(cat, id);
    return BD_OK;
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
    int64_t from = state == 0 && same_text_nocase(mf.catalog_uuid, cat->uuid) ? bd_media_id_for_uuid(cat, mf.media_uuid) : 0;
    /* The folder of a drive from before it was set up again: its copies are on
     * no list any more. */
    int older = from && bd_media_id_stale(cat, &mf);
    if (!from) {
        free(path);
        if (state < 0) return fail_id_file(cat, root, state);
        return bd_fail(cat, BD_ERR_NOT_FOUND, "%s holds no drive of this database", root);
    }
    char *at = older ? NULL : bd_media_find_any(cat, from, root);
    bd_status s = BD_OK;
    if (!older && !at) bd_media_connect(cat, root, NULL, NULL, NULL); /* which of the disks it is */
    if (mf.secondary) s = bd_fail(cat, BD_ERR_INVALID, "\"%s\" is an extra place, not a drive", mf.label);
    else if (!older && !at && !bd_media_suspect(cat, from, NULL, NULL))
        s = bd_fail(cat, BD_ERR_INVALID, "%s is the drive \"%s\", and no other disk holds its drive ID; nothing was changed", root, mf.label);
    else if (older && mf.hide_names) {
        free(at);
        free(path);
        if (new_id) *new_id = from;
        return hidden_older_back(cat, from, root, mf.created_ms, copies);
    } else if (mf.hide_names)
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
    int original = 0;
    if (at) {
        bd_media_connect(cat, at, NULL, NULL, NULL);
        bd_media_connect(cat, root, NULL, NULL, NULL);
        /* Not when it was on another disk before that, too: then its disk
         * does not say which of the two it was on for long. */
        const struct drive_before *w = before_of(cat, from);
        original = w && bd_drive_stands(cat, from, BD_STAND_TWICE) && !bd_drive_stands(cat, from, BD_STAND_OTHER_DISK | BD_STAND_OLDER) &&
                   disk_was(at, &w->disk) == 1 && disk_was(root, &w->disk) == 0;
    }

    bd_uuid_v4(mf.media_uuid);
    snprintf(mf.label, sizeof(mf.label), "%s", label);
    for (char *p = mf.label; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
    mf.created_ms = bd_now_ms();
    int txn = bd_txn_begin(cat);
    /* What is recorded of the disk at root goes to the new drive, and what of the
     * one that the drive goes on as stays with it. */
    if (!older) bd_other_disk_split(cat, from, root);
    int64_t other = bd_other_disk_at(cat, from, root);
    int64_t id = bd_media_insert(cat, mf.media_uuid, mf.label, mf.encrypted);
    char *aside = id ? id_file_aside(path, "copied") : NULL;
    int wrote = aside ? bd_media_file_write(path, &mf) : -1;
    if (wrote != 0) {
        /* As it was. */
        if (wrote == -1 && aside) bd_rename_noreplace(aside, path);
        bd_status f = id ? BD_OK : bd_fail_db(cat, "add drive");
        bd_txn_end(cat, txn, 0);
        free(aside);
        free(at);
        free(path);
        if (f != BD_OK) return f;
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
    int64_t given = !dir ? -1 : other ? give_copies(cat, other, id, dir) : 0;
    if (given >= 0 && !older) {
        int64_t more = give_copies(cat, from, id, dir);
        given = more < 0 ? -1 : given + more;
    }
    bd_other_disk_drop(cat, other);
    if (older) bd_unlisted_due_set(cat, id, 1);
    if (bd_txn_end(cat, txn, 1) != 0) {
        free(dir);
        free(at);
        return bd_fail_db(cat, "add drive");
    }
    free(dir);
    if (copies && given > 0) *copies = given;
    char *was = bd_connected_root(cat, from);
    if (was && bd_same_root(was, root)) bd_media_disconnect(cat, from);
    free(was);
    if (original) bd_drive_doubt_over(cat, from);
    if (at) bd_media_connect(cat, at, NULL, NULL, NULL);
    free(at);
    s = plugged_in(cat, id, root, NULL, NULL);
    if (s == BD_OK && older) {
        bd_media_told_begin(cat, id, root);
        disk_of_its_own(cat, id, root);
        bd_unlisted_look(cat, id, NULL, NULL);
        if (copies) *copies = good_copies(cat, id);
    }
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
    int txn = 0;
    for (int i = 0; i < n; i++) {
        if (!media_there(cat, ids[i])) continue;
        if (!txn && (txn = bd_txn_begin(cat)) < 0) return;
        if (sqlite3_prepare_v2(cat->db, "UPDATE media SET last_seen_ms=? WHERE id=? AND COALESCE(last_seen_ms,0)<?", -1, &q, NULL) !=
            SQLITE_OK)
            break;
        sqlite3_bind_int64(q, 1, now);
        sqlite3_bind_int64(q, 2, ids[i]);
        sqlite3_bind_int64(q, 3, now);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    bd_txn_end(cat, txn, 1);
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
        same_text_nocase(mf.catalog_uuid, cat->uuid) && !id_stale_for(cat, media_id, &mf)) {
        /* A database that cannot be read (its disk went) is not the drive's
         * going: the ID file is there. */
        sqlite3_stmt *q;
        same = 1;
        if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM media WHERE id=? AND substr(uuid,1,36)=? COLLATE NOCASE", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, media_id);
            sqlite3_bind_text(q, 2, mf.media_uuid, -1, SQLITE_STATIC);
            same = sqlite3_step(q) != SQLITE_DONE;
            sqlite3_finalize(q);
        }
    }
    /* What was looked up above may be missing because the database cannot be
     * read: that tells nothing of the drive, whose folder is there. */
    if (!same && root && bd_db_broken(cat)) {
        bd_stat_t st;
        same = bd_stat(root, &st) == 0;
    }
    free(path);
    free(root);
    return same;
}

/* A copy was found missing on the drive, and the others were not looked for
 * since (setting "look_due:<drive>"). */
int bd_look_due(bd_catalog *cat, int64_t media_id)
{
    char key[48], v[8];
    snprintf(key, sizeof(key), "look_due:%lld", (long long)media_id);
    return bd_setting_get(cat, key, v, sizeof(v));
}

void bd_look_due_set(bd_catalog *cat, int64_t media_id, int due)
{
    char key[48];
    snprintf(key, sizeof(key), "look_due:%lld", (long long)media_id);
    if (due) bd_setting_set(cat, key, "1");
    else if (bd_look_due(cat, media_id)) bd_setting_del(cat, key);
}

int bd_copy_marks_add(bd_copy_marks *m, int64_t copy_id, int64_t media_id, bd_copy_found found, int read_back)
{
    if (copy_id <= 0) return 0; /* one that is on no list, tried all the same (FIND_COPY_SQL) */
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
    k->found = found;
    k->read_back = read_back;
    return 0;
}

const char *bd_test_copy_unreadable = NULL;

int bd_test_copy_fails(const char *path)
{
    const char *in = bd_test_copy_unreadable, *end = in ? strchr(in, '|') : NULL;
    if (!in || !*in) return 0;
    char part[256];
    snprintf(part, sizeof(part), "%.*s", end ? (int)(end - in) : 0, in);
    end = end ? end + 1 : in;
    size_t n = strlen(path), t = strlen(end);
    if (n < t || strcmp(path + n - t, end) != 0 || !strstr(path, "BRODALF") || !strstr(path, part)) return 0;
    errno = EIO;
    return 1;
}

bd_copy_found bd_copy_why_unreadable(const char *path)
{
    if (bd_test_copy_fails(path)) return BD_COPY_UNREADABLE;
    errno = 0;
    FILE *f = bd_fopen(path, "rb");
    int e = errno;
    if (f) {
        fclose(f);
        return BD_COPY_UNREADABLE; /* it opens: reading it failed */
    }
    return bd_open_was_in_use() || e == EACCES || e == EPERM ? BD_COPY_NO_ACCESS : BD_COPY_UNREADABLE;
}

/* BRODALF's folder for this database is at root, with no ID file that reads. */
static int folder_without_id(bd_catalog *cat, const char *root)
{
    char *dir = bd_media_catalog_dir(cat, root);
    bd_stat_t st;
    int there = dir && bd_stat(dir, &st) == 0 && st.is_dir;
    free(dir);
    return there && bd_media_at(cat, root, NULL) != 1;
}

int64_t bd_copy_marks_apply(bd_catalog *cat, bd_copy_marks *m)
{
    int64_t dropped = 0, now = bd_now_ms();
    int64_t seen[16];
    int there[16], apart[16], nseen = 0;
    sqlite3_stmt *u = NULL, *was = NULL, *del = NULL;
    if (m->n && sqlite3_prepare_v2(cat->db, "SELECT state<>'missing' FROM copies WHERE id=?", -1, &was, NULL) != SQLITE_OK) dropped = -1;
    if (m->n && sqlite3_prepare_v2(cat->db,
                                   "UPDATE copies SET state=CASE ?1 WHEN 0 THEN 'missing' WHEN 1 THEN 'bad' ELSE 'unreadable' END, last_quick_check_ms=?2,"
                                   " last_full_check_ms=CASE WHEN ?3 THEN ?2 ELSE last_full_check_ms END WHERE id=?4 AND media_id=?5",
                                   -1, &u, NULL) != SQLITE_OK)
        dropped = -1;
    if (m->n && sqlite3_prepare_v2(cat->db, "DELETE FROM copies WHERE id=? AND media_id=?", -1, &del, NULL) != SQLITE_OK) dropped = -1;
    int own = m->n ? bd_txn_begin(cat) : 0;
    for (size_t i = 0; dropped >= 0 && i < m->n; i++) {
        const bd_copy_mark *k = &m->v[i];
        /* Each drive is looked at once, now that the job is over. */
        int j = 0;
        while (j < nseen && seen[j] != k->media_id) j++;
        int ok;
        if (j < nseen) ok = there[j];
        else {
            ok = m->unnamed ? folder_without_id(cat, m->unnamed) : bd_media_present(cat, k->media_id);
            if (nseen < 16) { seen[nseen] = k->media_id; apart[nseen] = -1; there[nseen++] = ok; }
        }
        if (!ok) { dropped++; continue; }
        if (k->found == BD_COPY_NOT_ITS_PLACE) {
            sqlite3_reset(del);
            sqlite3_bind_int64(del, 1, k->copy_id);
            sqlite3_bind_int64(del, 2, k->media_id);
            if (sqlite3_step(del) != SQLITE_DONE) dropped = -1;
            /* What is there now may be a version that this database knows, or
             * will, once it takes in what the drive's own list has. */
            else bd_unlisted_due_set(cat, k->media_id, 1);
            continue;
        }
        bd_copy_found found = k->found;
        if (found == BD_COPY_BAD && !m->told && !m->unnamed) {
            if (j < 16 && apart[j] < 0) apart[j] = bd_media_copy_apart(cat, k->media_id);
            if (j < 16 ? apart[j] : bd_media_copy_apart(cat, k->media_id)) found = BD_COPY_MISSING;
        }
        sqlite3_reset(was);
        sqlite3_bind_int64(was, 1, k->copy_id);
        int fresh = found == BD_COPY_MISSING && sqlite3_step(was) == SQLITE_ROW && sqlite3_column_int(was, 0);
        sqlite3_reset(u);
        sqlite3_bind_int(u, 1, (int)found);
        sqlite3_bind_int64(u, 2, now);
        sqlite3_bind_int(u, 3, k->read_back);
        sqlite3_bind_int64(u, 4, k->copy_id);
        sqlite3_bind_int64(u, 5, k->media_id);
        if (sqlite3_step(u) != SQLITE_DONE) dropped = -1;
        /* One copy gone may mean a folder gone: the next look at the drive
         * is at every copy on it. */
        else if (fresh) bd_look_due_set(cat, k->media_id, 1);
        else if (found == BD_COPY_UNREADABLE) bd_drive_stand(cat, k->media_id, BD_STAND_READ_ERRORS, 0);
    }
    sqlite3_finalize(was);
    sqlite3_finalize(u);
    sqlite3_finalize(del);
    bd_copy_marks_free(m);
    for (int i = 0; dropped >= 0 && i < nseen; i++)
        if (there[i]) bd_other_disks_look_again(cat, seen[i]);
    if (nseen && dropped >= 0) bd_given_copies_told(cat);
    return bd_txn_end(cat, own, dropped >= 0) == 0 ? dropped : -1;
}

void bd_copy_marks_free(bd_copy_marks *m)
{
    free(m->v);
    memset(m, 0, sizeof(*m));
}

/* What a check reads back: every copy, the copies due (not read back since
 * due_before, or never, and every copy marked missing or unreadable, in case
 * it is back), or only the copies never read back. */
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
    /* The last of any drive's: other drives' are not gone through each time either. */
    int64_t last = 0;
    if (sqlite3_prepare_v2(f->cat->db, "SELECT MAX(id) FROM copies", -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) last = sqlite3_column_int64(q, 0);
    if (sqlite3_finalize(q) != SQLITE_OK) return -1;
    /* By id, not through the drive's index (+): after the first time only a
     * few are new, and this is asked again for every copy put aside. */
    if (sqlite3_prepare_v2(f->cat->db, "SELECT path_on_media, id FROM copies WHERE id>?2 AND +media_id=?1 ORDER BY id", -1, &q,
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
    if (ok && last > f->max_id) f->max_id = last;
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
 * bd_tmp_name_may_be_copy with names, from bd_tmp_names_load; nor one that is
 * all of a copy (bd_whole_temp). */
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
    bd_whole_temps *whole;
    int64_t kept, kept_bytes; /* all of a copy that is nowhere else there, or that cannot be told */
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
    if (bd_whole_temp(w->whole, rel, st->size)) {
        w->kept++;
        w->kept_bytes += st->size;
        return 0;
    }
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

static void leftovers(bd_catalog *cat, int64_t media_id, int remove, int64_t before_ms, int64_t *n, int64_t *bytes, int64_t *kept, int64_t *kept_bytes)
{
    *n = *bytes = 0;
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    if (dir) {
        leftover_walk w = {cat, dir, 0, 0, before_ms * 1000000, remove, media_id, NULL, NULL, NULL, 0, bd_whole_temps_open(cat, media_id, dir), 0, 0};
        int ok = sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE media_id=? AND path_on_media=?", -1, &w.claimed,
                                    NULL) == SQLITE_OK;
        if (ok && !(w.folds = bd_copy_folds_new(cat, media_id, 0))) ok = 0;
        if (ok && bd_tmp_names_load(cat, &w.names, &w.nnames) != 0) ok = 0;
        /* Without knowing which may be copies, none is counted or removed. */
        if (ok) bd_walk(dir, leftover_cb, NULL, &w);
        *n = w.n;
        *bytes = w.bytes;
        if (kept) *kept = w.kept;
        if (kept_bytes) *kept_bytes = w.kept_bytes;
        bd_whole_temps_close(w.whole);
        sqlite3_finalize(w.claimed);
        bd_copy_folds_free(w.folds);
        bd_tmp_names_free(w.names, w.nnames);
    }
    free(dir);
    free(root);
}

void bd_media_leftovers_clear(bd_catalog *cat, int64_t media_id, int64_t *n, int64_t *bytes)
{
    leftovers(cat, media_id, 1, left_before_ms(cat, LEFT_ALL), n, bytes, NULL, NULL);
}

int64_t bd_media_leftovers_kept(bd_catalog *cat, int64_t media_id, int64_t *bytes)
{
    int64_t n, b, kept = 0, kb = 0;
    leftovers(cat, media_id, 0, left_before_ms(cat, LEFT_ALL), &n, &b, &kept, &kb);
    if (bytes) *bytes = kb;
    return kept;
}

bd_status bd_media_leftovers(bd_catalog *cat, int64_t media_id, int64_t *n, int64_t *bytes)
{
    int64_t cn = 0, cb = 0;
    if (!bd_media_present(cat, media_id)) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    leftovers(cat, media_id, 0, left_before_ms(cat, LEFT_ALL), &cn, &cb, NULL, NULL);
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
    if (bd_media_leftovers_kept(cat, media_id, NULL)) bd_unlisted_before_removal(cat, media_id, NULL, NULL);
    leftovers(cat, media_id, 1, left_before_ms(cat, LEFT_QUIET), &n, &bytes, NULL, NULL);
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

void bd_say_read_errors(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx)
{
    char *label = bd_media_label_of(cat, media_id);
    bd_logf(log, log_ctx, "\"%s\" gives read errors: do not rely on it, and back up to another drive. A loose cable or a bad port can cause them too",
            label ? label : "?");
    free(label);
}

/* The drive's files were replaced since it was plugged in, as ransomware on
 * this PC does while it is: seen before a check marks each of them. */
static int replaced_since(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_media_hit(cat, media_id) ? NULL : bd_connected_root(cat, media_id);
    bd_copies_found f;
    memset(&f, 0, sizeof(f));
    if (root) bd_media_find_copies(cat, media_id, root, &f);
    free(root);
    return bd_looks_replaced(&f);
}

static void say_replaced(bd_catalog *cat, int64_t media_id, const bd_check_stats *st, bd_log_fn log, void *log_ctx)
{
    char *label = bd_media_label_of(cat, media_id);
    bd_ransom_raise(cat, media_id);
    bd_logf(log, log_ctx, "\"%s\" looks hit by ransomware: at least %lld of its %lld copies are gone, cut short, encrypted or replaced by other files. A disk that is failing can look like that too",
            label ? label : "?", (long long)(st->missing + st->bad), (long long)st->copies);
    free(label);
}

typedef struct { bd_log_fn log; void *ctx; } log_to;

/* In the same breath: the disk it was on before is not to be given away for it. */
static int say_only_there(void *ctx, const bd_other_disk *o)
{
    const log_to *l = ctx;
    if (o->only_there > 0) bd_logf(l->log, l->ctx, "\"%s\" has what no drive of yours has: keep that disk", o->label);
    return 0;
}

bd_status bd_media_check(bd_catalog *cat, int64_t media_id, bd_check_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_check_stats local;
    if (!stats) stats = &local;
    bd_cancel_reset(cat);
    int64_t began = bd_now_ms();
    bd_unlisted_look(cat, media_id, log, log_ctx);
    int replaced = replaced_since(cat, media_id);
    bd_status s = check_copies(cat, media_id, CHECK_EVERY, 0, stats, log, log_ctx);
    if (s != BD_OK) return s;
    if (replaced) say_replaced(cat, media_id, stats, log, log_ctx);
    if (!stats->skipped) {
        bd_look_due_set(cat, media_id, 0);
        bd_looked_by_check(cat, media_id, began);
    }
    /* Every copy on the disk plugged in now was read: what it holds is
     * known, so a drive whose ID turned up on another disk counts again,
     * unless that other disk is still plugged in with the same ID. */
    int hit = bd_media_hit(cat, media_id);
    if (hit || bd_media_suspect(cat, media_id, NULL, NULL)) {
        char *other = NULL;
        int both = bd_media_twice_now(cat, media_id, &other);
        stats->twice = both;
        if (stats->skipped)
            bd_logf(log, log_ctx, "its copies count again once every copy on it is checked: enter the passphrase and check it again");
        else if (both)
            bd_logf(log, log_ctx, "the drive is still plugged in at %s too: unplug the one you do not keep as this drive, then check "
                                  "this one again", other);
        else {
            bd_drive_doubt_over(cat, media_id);
            bd_media_status old, now;
            int others = bd_has_other_disks(cat, media_id) && bd_media_status_light(cat, media_id, &old) == BD_OK;
            bd_other_disks_settle(cat, media_id);
            if (others && bd_media_status_light(cat, media_id, &now) == BD_OK) {
                stats->other_disk_old = old.copies_bad_old - now.copies_bad_old;
                stats->other_disk_old_elsewhere = old.copies_bad_old_elsewhere - now.copies_bad_old_elsewhere;
            }
            if (!hit || stats->ok)
                bd_logf(log, log_ctx, hit ? "every copy on the drive was checked: those that read back right count again"
                                          : "every copy on the drive was checked, so what it holds is known: its copies count again");
            if (others) {
                log_to l = {log, log_ctx};
                bd_list_other_disks(cat, media_id, say_only_there, &l);
            }
        }
        free(other);
    }
    if (!stats->skipped) bd_unlisted_checked(cat, media_id, log, log_ctx);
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
            char hash[BD_HASH_HEX_LEN + 1];
            int unread = bd_hash_copy(nr.path, NULL, NULL, NULL, hash, NULL) == -1;
            stats->catalog_copy = -1;
            if (unread && bd_copy_why_unreadable(nr.path) == BD_COPY_UNREADABLE) {
                stats->read_errors = 1;
                bd_drive_stand(cat, media_id, BD_STAND_READ_ERRORS, 0);
            }
            bd_logf(log, log_ctx, unread ? "the newest copy of the catalog on the drive (revision %lld) could not be read: the next backup puts a new one there"
                                         : "the newest copy of the catalog on the drive (revision %lld) is damaged: the next backup puts a new one there",
                    (long long)stats->catalog_revision);
            /* So that the next save is a new revision, under a new name. */
            bd_catalog_mark_changed(cat);
        }
    }
    free(nr.path);
    free(dir);
    free(root);
    if (!stats->skipped && !stats->read_errors && bd_drive_stand(cat, media_id, 0, BD_STAND_READ_ERRORS)) {
        char *label = bd_media_label_of(cat, media_id);
        bd_logf(log, log_ctx, "\"%s\" gave read errors before; now every copy on it could be read", label ? label : "?");
        free(label);
    }
    leftovers(cat, media_id, 0, left_before_ms(cat, LEFT_ALL), &stats->leftovers, &stats->leftover_bytes, NULL, NULL);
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
    bd_check_stats local;
    if (!stats) stats = &local;
    bd_cancel_reset(cat);
    int replaced = replaced_since(cat, media_id);
    bd_status s = check_copies(cat, media_id, CHECK_DUE, due, stats, log, log_ctx);
    if (s == BD_OK && replaced) say_replaced(cat, media_id, stats, log, log_ctx);
    return s;
}

bd_status bd_media_verify_unread(bd_catalog *cat, int64_t media_id, bd_check_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_check_stats local;
    if (!stats) stats = &local;
    bd_cancel_reset(cat);
    int replaced = replaced_since(cat, media_id);
    bd_status s = check_copies(cat, media_id, CHECK_UNREAD, 0, stats, log, log_ctx);
    if (s == BD_OK && replaced) say_replaced(cat, media_id, stats, log, log_ctx);
    return s;
}

/* The copies a check reads (?1 drive, ?2 mode, ?3 due before; ?4 now: one
 * read back later than that was so while the PC's clock was wrong, and when
 * is not known). */
#define CHECK_WHERE                                                                                     \
    " c.media_id=?1 AND (?2=0 OR (?2=1 AND (c.state='missing' OR c.state='unreadable' OR COALESCE(c.last_full_check_ms,0)<?3 OR c.last_full_check_ms>?4))" \
    " OR (?2=2 AND c.last_full_check_ms IS NULL))"                                                       \
    /* Not the copies that went with a wipe (bd_media_erased) and were not  \
     * found since: they are known to be gone (critique 0.23.0, U122). */   \
    " AND NOT (c.state='missing' AND EXISTS(SELECT 1 FROM jobs jw WHERE jw.media_id=?1 AND jw.kind='wiped'" \
    " AND jw.finished_ms>=COALESCE(c.last_quick_check_ms,0) AND jw.finished_ms>=COALESCE(c.last_full_check_ms,0)))"

/* A check reads this many copies ahead at most, and one of up to
 * CHECK_SMALL whole into memory, a bigger one in blocks. Of those up to
 * CHECK_TINY, a thread is given up to CHECK_RUN at once: waking a thread, and
 * being woken by it, costs more than such a file takes to read when the
 * system has it in memory. When it shows that they take no longer than
 * CHECK_QUICK_US each, they are not handed over at all. */
enum { CHECK_AHEAD = 128, CHECK_THREADS = 16, CHECK_RUN = 8, CHECK_QUICK_US = 20 };
#define CHECK_SMALL (1024 * 1024)
#define CHECK_TINY (64 * 1024)

/* A copy a check reads back: what the catalog says, then what was found. */
typedef struct check_item {
    bd_task task;          /* of the first of a run: reads run copies, from this one on */
    struct check_item *by; /* the first of its run, until that was waited for */
    size_t run;
    bd_crew *crew;         /* who reads it; NULL: the thread of the check, when it comes to it */
    int64_t us;            /* how long a file of the run took */
    struct check_reads *c;
    int asked; /* the drive was there when it was last asked for, after this was read */
    int64_t copy_id, stored_size, written_ms;
    char *rel, *expected, *shown;
    int sealed, locked; /* locked: sealed, and no passphrase: not read */
    /* found: 0 there, 1 not, -1 it could not be looked at (err), -2 the
     * drive would not say. hrc, of one hashed: as bd_hash_copy's, -5 out of
     * memory. */
    int found, hrc, hashed;
    bd_remote_stat st;
    char hash[BD_HASH_HEX_LEN + 1];
    char err[300];
} check_item;

typedef struct check_reads {
    bd_store *store;
    const uint8_t *key;
    check_item *items; /* the ring they are in */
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

/* What a small copy holds, between reading and hashing it. */
typedef struct {
    check_item *it;     /* NULL: nothing to hash */
    const uint8_t *data;
    uint8_t *plain;     /* data, when it was sealed */
    size_t n;
} check_bytes;

static size_t small_room(const check_item *it) { return (size_t)it->stored_size + 3 * BD_FRESH_ALIGN; }

/* Read a small copy back whole, into buf (small_room of it, at a multiple of
 * BD_FRESH_ALIGN). What it holds is in *got, still to be hashed. */
static void check_read_small(const check_reads *c, check_item *it, const char *path, uint8_t *buf, check_bytes *got)
{
    bd_stat_t fs;
    size_t n = 0;
    memset(&fs, 0, sizeof(fs));
    /* Read from the drive, not from what the PC kept of it when it was
     * written: a copy written just now counts as read back only if the
     * drive gives it back. */
    int rc = bd_test_copy_fails(path) ? -3 : bd_read_small(path, 1, it->stored_size, buf, (size_t)it->stored_size + 2 * BD_FRESH_ALIGN, &fs, &n);
    if (rc == 1 || (rc == 2 && !fs.is_file)) {
        it->found = 1;
        return;
    }
    if (rc == -1) {
        it->found = -2;
        return;
    }
    if (rc == -3 && (!fs.is_file || fs.size == it->stored_size)) {
        it->hashed = 1;
        it->hrc = -1;
        return;
    }
    it->st.size = fs.size;
    it->st.mtime_ns = fs.mtime_ns;
    it->hashed = fs.size == it->stored_size;
    it->hrc = rc ? -3 : 0;
    if (rc) return;
    got->data = buf;
    got->n = n;
    if (it->sealed) {
        got->plain = malloc(n + 1);
        int64_t k = got->plain ? bd_unseal_mem(c->key, buf, n, got->plain) : -5;
        if (k < 0) {
            it->hrc = (int)k;
            return;
        }
        got->data = got->plain;
        got->n = (size_t)k;
    }
    got->it = it;
}

/* A copy that is not read whole into memory: looked at, and hashed in blocks. */
static void check_read_big(const check_reads *c, check_item *it, const char *path)
{
    bd_stat_t fs;
    int rc = bd_stat_ex(path, &fs);
    if (rc < 0) {
        it->found = -2;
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
}

/* Read a run of copies back (on a thread of a crew: nothing here touches the
 * catalog or the store's shared error text). */
static void check_read(bd_task *t)
{
    check_item *first = (check_item *)t;
    const check_reads *c = first->c;
    size_t at = (size_t)(first - c->items), room = 0;
    int64_t began = bd_ticks_us();
    check_item *run[CHECK_RUN];
    check_bytes got[CHECK_RUN];
    memset(got, 0, sizeof(got));
    for (size_t i = 0; i < first->run; i++) {
        check_item *it = run[i] = &c->items[(at + i) % CHECK_AHEAD];
        it->found = it->hrc = it->hashed = 0;
        it->hash[0] = it->err[0] = '\0';
        memset(&it->st, 0, sizeof(it->st));
        if (!it->locked && it->stored_size >= 0 && it->stored_size <= CHECK_SMALL) room += small_room(it);
    }
    uint8_t *mem = room ? malloc(room + BD_FRESH_ALIGN) : NULL;
    uint8_t *buf = mem ? mem + (BD_FRESH_ALIGN - (uintptr_t)mem % BD_FRESH_ALIGN) % BD_FRESH_ALIGN : NULL;
    int64_t read = 0;
    for (size_t i = 0; i < first->run; i++) {
        check_item *it = run[i];
        if (it->locked) continue;
        if (bd_cancel_pending()) {
            /* As one stopped while it is read. */
            it->hashed = 1;
            it->hrc = -4;
            continue;
        }
        char *path = c->store->ops->local_path(c->store, it->rel);
        if (!path) {
            it->found = -1;
            snprintf(it->err, sizeof(it->err), "out of memory");
        } else if (it->stored_size < 0 || it->stored_size > CHECK_SMALL) {
            check_read_big(c, it, path);
        } else if (!mem) {
            it->hashed = 1;
            it->hrc = -5;
        } else {
            check_read_small(c, it, path, buf, &got[i]);
            buf += small_room(it) / BD_FRESH_ALIGN * BD_FRESH_ALIGN;
            if (it->hashed) read += it->stored_size;
        }
        free(path);
    }
    /* Hashed together: files smaller than what BLAKE3 takes at once then
     * take much less than one after the other. */
    const void *data[CHECK_RUN];
    size_t size[CHECK_RUN], n = 0;
    check_item *of[CHECK_RUN];
    uint8_t h[CHECK_RUN][32];
    for (size_t i = 0; i < first->run; i++) {
        if (!got[i].it) continue;
        data[n] = got[i].data;
        size[n] = got[i].n;
        of[n++] = got[i].it;
    }
    if (n == 1) bd_hashfast(NULL, data[0], size[0], h[0]);
    else if (n) bd_hashfast_many(data, size, n, h);
    for (size_t i = 0; i < n; i++) bd_hash_hex(h[i], of[i]->hash);
    for (size_t i = 0; i < first->run; i++) {
        if (got[i].plain) bd_wipe(got[i].plain, got[i].it ? got[i].n : 0);
        free(got[i].plain);
    }
    free(mem);
    first->us = (bd_ticks_us() - began) / (int64_t)first->run;
    if (read) bd_io_tick(read);
}

/* Until a copy was read. The whole run then was, and is not waited for
 * again: its first may be out of the ring before its last. *quick: how many
 * runs in a row were read quickly. */
static void check_wait(check_item *items, check_item *it, int *quick)
{
    check_item *first = it->by;
    if (!first) return;
    bd_crew_wait(first->crew, &first->task);
    *quick = first->us <= CHECK_QUICK_US ? *quick + 1 : 0;
    size_t at = (size_t)(first - items), n = first->run;
    for (size_t i = 0; i < n; i++) items[(at + i) % CHECK_AHEAD].by = NULL;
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

/* What is at the place of a copy that is not right, by every list there is of
 * the drive, once all of it was read. */
static bd_says_what check_why(bd_catalog *cat, bd_drive_says *says, const char *dir, const check_item *it, int missing)
{
    char *path = bd_path_join(dir, it->rel), hash[BD_HASH_HEX_LEN + 1] = "";
    bd_says_what why = BD_SAYS_NOTHING;
    bd_stat_t st;
    int rc = !path ? -1 : missing ? 0 : bd_stat_ex(path, &st);
    if (!missing && !rc && st.is_file) {
        if (it->hashed && it->hrc == 0) snprintf(hash, sizeof(hash), "%s", it->hash);
        else if (it->hashed || bd_hash_copy_fresh(path, it->sealed ? cat->key : NULL, hash, NULL) != 0) hash[0] = '\0';
        if (hash[0]) why = bd_drive_says_holds(says, it->rel, hash, st.size);
        /* Encrypted with this database's key, so BRODALF's; or perhaps so. */
        if (why == BD_SAYS_NOTHING && bd_drive_says_unread(says) && (hash[0] || !it->sealed)) why = BD_SAYS_UNTOLD;
    } else if (missing && path) {
        why = bd_drive_says_why(says, 0, path, it->rel, it->expected, it->written_ms, it->written_ms, it->sealed, NULL, NULL);
    }
    free(path);
    return why;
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
                           " COALESCE(s.name || '/' || n.rel_path, c.path_on_media), c.written_ms"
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
        sqlite3_bind_int64(t, 4, bd_now_ms() + 120000);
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

    if (bd_exec(cat, "BEGIN") != 0) {
        s = bd_fail_db(cat, "begin drive check");
        bd_job_finish(cat, job, "failed", 0, 0, 0);
        bd_progress_end(cat);
        goto done;
    }
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int(q, 2, mode);
    sqlite3_bind_int64(q, 3, due_before);
    sqlite3_bind_int64(q, 4, bd_now_ms() + 120000);
    int64_t now = bd_now_ms();
    int cancelled = 0, gone = 0;
    /* Copies found missing or damaged are recorded at the end, and only if
     * the drive is still there then: a drive that drops out halfway leaves
     * every copy as it was. */
    bd_copy_marks marks = {NULL, 0, 0, NULL, 1};
    /* What copies of the database on the drive have there: asked when the
     * first copy is not right (drivesays.c). */
    bd_drive_says *says = NULL;
    int asked_says = 0;
    /* The copies are read back several at once (check_read, on a crew:
     * small files cost the system more per file than per byte), and what was
     * found is taken in the catalog's order, one by one, as if each had just
     * been read. No more are read ahead than were looked at before, so a
     * drive that goes in the first few files is noticed after a few, as it
     * was when they were read one at a time. */
    check_item *items = calloc(CHECK_AHEAD, sizeof(*items));
    bd_crew *crew = bd_crew_new(total_files > 1 && !bd_test_one_by_one ? CHECK_THREADS : 0, bd_option_get(cat, "low_priority"));
    check_reads cr = {store, cat->key, items};
    read_depth depth;
    {
        char *at = store->ops->local_path ? store->ops->local_path(store, "") : NULL;
        depth_begin(&depth, at ? at : "");
        free(at);
    }
    bd_crew_use(crew, depth.depth);
    int quick = 0;
    int more = items != NULL, row = 0; /* row: q stands on one not yet taken */
    size_t head = 0, tail = 0; /* items[head..tail), a ring */
    if (!items) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    while (s == BD_OK) {
        size_t ahead = (size_t)depth.depth * 8;
        if (ahead < 32) ahead = 32; /* also what one question whether the drive is there answers for */
        if (ahead > head + 1) ahead = head + 1;
        if (ahead > CHECK_AHEAD) ahead = CHECK_AHEAD;
        if (bd_test_one_by_one) ahead = 1;
        if (head < tail && depth.big_alone && items[head % CHECK_AHEAD].stored_size > CHECK_SMALL) ahead = 1;
        /* Not for the one place that the copy just taken in left, or every
         * run would be of one. */
        size_t few = ahead / 4 < CHECK_RUN ? ahead / 4 : CHECK_RUN;
        check_item *run = NULL; /* of small copies, not handed over yet */
        if (head != tail && tail - head + few > ahead) ahead = 0;
        while (more && tail - head < ahead) {
            if (!row && sqlite3_step(q) != SQLITE_ROW) { more = 0; break; }
            row = 1;
            int big = depth.big_alone && sqlite3_column_int64(q, 2) > CHECK_SMALL;
            if (big && head != tail) break;
            row = 0;
            check_item *it = &items[tail % CHECK_AHEAD];
            memset(it, 0, sizeof(*it));
            it->task.fn = check_read;
            it->by = it;
            it->run = 1;
            it->crew = quick >= 4 && it->stored_size <= CHECK_TINY ? NULL : crew;
            it->c = &cr;
            it->copy_id = sqlite3_column_int64(q, 0);
            it->rel = bd_strdup((const char *)sqlite3_column_text(q, 1));
            it->stored_size = sqlite3_column_int64(q, 2);
            it->written_ms = sqlite3_column_int64(q, 8);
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
            int tiny = it->stored_size >= 0 && it->stored_size <= CHECK_TINY;
            if (run && tiny) {
                it->by = run;
                run->run++;
            } else {
                if (run) bd_crew_put(run->crew, &run->task);
                run = it;
            }
            if (!tiny || run->run == CHECK_RUN) {
                bd_crew_put(run->crew, &run->task);
                run = NULL;
            }
            if (big) break;
        }
        if (run) bd_crew_put(run->crew, &run->task);
        if (s != BD_OK || head == tail) break;
        if (bd_cancelled(cat)) { cancelled = 1; break; }
        /* Its result is taken in; the loop ends with a break. */
        check_item *it = &items[head % CHECK_AHEAD];
        check_wait(items, it, &quick);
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
            int hrc = it->hrc, hashed = it->hashed;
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
            int good = hashed && hrc == 0 && strcmp(hash, expected) == 0;
            /* Whether the drive is still there is asked once those on their
             * way are read: the answer holds for all of them. */
            if (!good && !it->asked) {
                for (size_t k = head + 1; k < tail; k++) check_wait(items, &items[k % CHECK_AHEAD], &quick);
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
            if (found == -1 || (hashed && hrc == -5)) {
                /* Could not look: leave the copy as it was. */
                bd_logf(log, log_ctx, "cannot check %s: %s", shown, found == -1 ? it->err : "out of memory");
                if (hashed) stats->rehashed--;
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
            int missing = found == 1;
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
            /* Not read is not damaged: what it holds is not known, and it is
             * the drive that has to be looked at. */
            bd_copy_found what = missing ? BD_COPY_MISSING : BD_COPY_BAD;
            if (found == -2 || (hashed && hrc == -1)) {
                char *at = store->ops->local_path ? store->ops->local_path(store, it->rel) : NULL;
                what = at ? bd_copy_why_unreadable(at) : BD_COPY_UNREADABLE;
                free(at);
                if (hashed) stats->rehashed--;
                if (what == BD_COPY_UNREADABLE) stats->read_errors = 1;
            }
            bd_says_what why = BD_SAYS_NOTHING;
            int left = 0; /* as it was */
            if (what < BD_COPY_UNREADABLE) {
                char *root = bd_connected_root(cat, media_id), *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
                if (dir && !asked_says++) says = bd_drive_says_open(cat, media_id, dir);
                if (dir) why = check_why(cat, says, dir, it, missing);
                free(dir);
                free(root);
            }
            if (why == BD_SAYS_OTHER || why == BD_SAYS_GONE) {
                stats->replaced++;
                what = BD_COPY_NOT_ITS_PLACE;
                if (why == BD_SAYS_OTHER) bd_logf(log, log_ctx, "not damaged, BRODALF has backed up other contents there since: %s", shown);
            } else if (why != BD_SAYS_NOTHING) {
                left = (bd_drive_says_unread(says) & BD_SAYS_NOT_NOW) != 0;
                stats->untold++;
                what = BD_COPY_MISSING;
                bd_logf(log, log_ctx, "not as this database knows it, so newer or damaged: %s", shown);
            } else if (old_accepted(cat, copy_id)) stats->accepted++;
            else if (what >= BD_COPY_UNREADABLE) {
                stats->unreadable++;
                bd_logf(log, log_ctx, what == BD_COPY_NO_ACCESS ? place ? "no permission to read it on the extra place, or another program has it open: %s"
                                                                        : "no permission to read it on the drive, or another program has it open: %s"
                                      : place ? "could not be read from the extra place: %s" : "could not be read from the drive: %s", shown);
            } else if (missing) { stats->missing++; bd_logf(log, log_ctx, place ? "missing on the extra place: %s" : "missing on drive: %s", shown); }
            else { stats->bad++; bd_logf(log, log_ctx, place ? "damaged on the extra place: %s" : "damaged on drive: %s", shown); }
            if (!left && bd_copy_marks_add(&marks, copy_id, media_id, what, hashed && what == BD_COPY_BAD) != 0) {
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
    int unread = bd_drive_says_unread(says);
    bd_drive_says_close(says);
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
        stats->missing = stats->bad = stats->unreadable = stats->read_errors = stats->accepted = stats->replaced = stats->untold = 0;
        char *label = bd_media_label_of(cat, media_id);
        if (label) bd_logf(log, log_ctx, "\"%s\" stopped answering or was unplugged: nothing on it was marked missing or damaged", label);
        free(label);
        s = BD_ERR_DRIVE_GONE;
    }
    /* Copies checked before a stop keep what was found. */
    if ((s == BD_OK || s == BD_ERR_DRIVE_GONE) && bd_commit(cat) != 0) s = bd_fail_db(cat, "commit drive check");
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
    if (s == BD_OK && stats->untold)
        bd_logf(log, log_ctx, unread & BD_SAYS_LOCKED ? "which of them are newer, a copy of the database there tells once its passphrase is given"
                              : unread & BD_SAYS_NOT_NOW ? "which of them are newer could not be told now: a copy of the database there could not be unpacked. Is there room for temporary files on this PC?"
                                                      : "which of them are newer cannot be told: a copy of the database there, which knew, cannot be read");
    /* The other contents may be a version whose copy no list had. */
    if (s == BD_OK && stats->replaced) bd_unlisted_look(cat, media_id, log, log_ctx);
    /* Copies it did not read are looked for by name at least. */
    if (s == BD_OK && mode != CHECK_EVERY && stats->missing) {
        char *at = bd_connected_root(cat, media_id);
        if (at) bd_media_look_copies(cat, media_id, at, log, log_ctx);
        free(at);
    }
    bd_job_finish(cat, job,
                  s == BD_ERR_CANCELLED       ? "stopped"
                  : s != BD_OK                ? "failed"
                  : stats->bad || stats->missing || stats->untold ? "partial"
                  : stats->unreadable        ? "unread" /* nothing found damaged, but not every copy could be read */
                  : stats->skipped           ? "locked"
                                              : "done",
                  stats->copies, stats->bad + stats->missing + stats->unreadable + stats->untold, 0);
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

bd_store *bd_store_open(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT k.root FROM media m LEFT JOIN temp.connected k ON k.media_id=m.id WHERE m.id=?",
                           -1, &q, NULL) != SQLITE_OK) {
        bd_fail_db(cat, "find drive");
        return NULL;
    }
    sqlite3_bind_int64(q, 1, media_id);
    bd_store *s = NULL;
    if (sqlite3_step(q) != SQLITE_ROW) {
        bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
    } else if (sqlite3_column_type(q, 0) == SQLITE_NULL) {
        bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    } else {
        s = bd_store_local(cat, media_id, (const char *)sqlite3_column_text(q, 0));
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
