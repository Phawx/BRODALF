/* The other disks of a drive.
 *
 * A drive that was copied whole to another disk (cloned, put back from an
 * image, its folder copied by hand) has its ID on both, and only one of them is
 * the drive: the one it was plugged in as last. What was recorded on the other
 * stays known, in a row of media of its own with its own copies, media.secondary
 * BD_OTHER_DISK, and the drive's ID, a '~' and what tells the disk as its uuid.
 *
 *  - The drive turns up on another disk than before (note_disk, media.c), or on
 *    an older copy of itself (bd_note_older_disk): what was recorded of it goes
 *    to such a row before anything is looked for there. If that disk has a row,
 *    the two change places: the drive's row is always the disk it is on now, and
 *    keeps its number, name and settings.
 *  - The drive's ID is on two disks plugged in at once: the one that is not taken
 *    for the drive is connected as such a row, so that whatever reads from the
 *    drives reads from both. Of a disk that was never the drive only what the
 *    drive itself has no good copy of is looked for (BD_STAND_PARTLY).
 *
 * To all that asks where a copy is, such a row is a drive like any other, with
 * its name, plugged in or not. It never counts as a copy, nothing is written to
 * it, and the lists of drives leave it out (bd_list_other_disks has them). See
 * docs/DESIGN.md, "The other disks of a drive". */
#include "disks.h"
#include "look.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *bd_other_disk_name = NULL;

/* What a drive's row says of the disk it is on. The rest is the person's (name,
 * where it is kept, a limit), or the same on every disk with its ID. */
#define DISK_COLS                                                                                                  \
    "last_root,total_bytes,free_bytes,last_seen_ms,disk_id,standing,retired_ms,doubt_root,doubt_other,wiped_ms,"   \
    "write_refused,write_refused_ms,setup_ms,through_job,known,gone_looked,strays"
#define COPY_COLS                                                                                                  \
    "version_id,path_on_media,encrypted,stored_size,stored_mtime_ns,written_ms,job,last_quick_check_ms,last_full_check_ms,state"
#define HW_COLS                                                                                                    \
    "read_ms,vendor,model,serial,firmware,bus,disk_bytes,volume_name,volume_serial,filesystem,smart,health,temperature_c," \
    "power_on_hours,power_cycles,reallocated,pending,uncorrectable,percent_used,note,table_id"

/* Tables with a few rows for a drive, and what there tells them apart. */
static const struct { const char *name, *cols; } SMALL[] = {
    {"media_hardware", HW_COLS},
    {"media_catalog", NULL},
    {"space_log", "at_ms,total_bytes,free_bytes,event"},
    {"drive_tests", "seed,planned,file_bytes,began_ms,free_bytes,plug,written,result,ended_ms,good,bad,first_bad,why"},
    {"forgotten_copies", "path_on_media"},
    {"plain_left", "path_on_media,version_id,source_id,rel_path"},
    {"unlisted_files", "path_on_media,size,mtime_ns,file"},
};
#define N_SMALL ((int)(sizeof(SMALL) / sizeof(SMALL[0])))

/* Settings of one drive: "<name>:<its number>". */
static const char *const KEYS[] = {"looked", "look_due", "renamed_inside", "unlisted", "unlisted_due", "unlisted_seen", "unlisted_apart",
                                   "older_folder", "put_back", "alike_disks", "stood_lost", "stood_hit", "stood_read", "stood_doubt", "stood_moved"};
#define N_KEYS ((int)(sizeof(KEYS) / sizeof(KEYS[0])))

/* key: room for 40 characters. */
static const char *key_begin(const char *name, char *key)
{
    snprintf(key, 40, "%s:", name);
    return key;
}

/* ?1, ?2 and ?3 are numbers, ?4 a text or NULL. 0, or -1. */
static int run(bd_catalog *cat, const char *sql, int64_t a, int64_t b, int64_t c, const char *text)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &u, NULL) != SQLITE_OK) return -1;
    int n = sqlite3_bind_parameter_count(u);
    if (n > 0) sqlite3_bind_int64(u, 1, a);
    if (n > 1) sqlite3_bind_int64(u, 2, b);
    if (n > 2) sqlite3_bind_int64(u, 3, c);
    if (n > 3) sqlite3_bind_text(u, 4, text, -1, SQLITE_STATIC);
    int rc = sqlite3_step(u);
    sqlite3_finalize(u);
    return rc == SQLITE_DONE || rc == SQLITE_ROW ? 0 : -1;
}

static int64_t number(bd_catalog *cat, const char *sql, int64_t a, int64_t b)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, a);
    if (sqlite3_bind_parameter_count(q) > 1) sqlite3_bind_int64(q, 2, b);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

int64_t bd_other_disk_of(bd_catalog *cat, int64_t media_id)
{
    return number(cat, "SELECT m.id FROM media o JOIN media m ON m.uuid=substr(o.uuid,1,36) WHERE o.id=?1 AND o.secondary=" BD_STR(BD_OTHER_DISK), media_id, 0);
}

int bd_has_other_disks(bd_catalog *cat, int64_t media_id)
{
    return number(cat, "SELECT EXISTS(SELECT 1 FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1)", media_id, 0) != 0;
}

/* ---- Which disk is which -------------------------------------------------- */

static int newest_cb(void *ctx, const bd_catalog_copy_info *info)
{
    *(int64_t *)ctx = info->revision; /* newest first */
    return 1;
}

/* The newest copy of the database on the disk at root. */
static int64_t newest_there(bd_catalog *cat, const char *root)
{
    int64_t rev = 0;
    char *dir = bd_media_catalog_dir(cat, root);
    if (dir) bd_find_catalog_revisions(dir, newest_cb, &rev);
    free(dir);
    return rev;
}

/* The disk that says now of itself, with the drive's ID at root, among the other
 * disks of drive: 0 when it is none of them, or it cannot be told which. Alike
 * ones (a copy made sector by sector, with no serial number) are told by the
 * newest copy of the database on them. */
static int64_t match(bd_catalog *cat, int64_t drive, const char *root, const bd_disk_ident *now)
{
    sqlite3_stmt *q;
    int64_t best = 0, rev = -1;
    int rank = 0, alike = 0, partly = 0;
    bd_disk_ident own;
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id, COALESCE((SELECT mc.revision FROM media_catalog mc WHERE mc.media_id=o.id),0),"
                                    " (SELECT k.root FROM temp.connected k WHERE k.media_id=o.id), o.standing & " BD_STR(BD_STAND_PARTLY_NO)
                                    " FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 ORDER BY o.last_seen_ms DESC, o.id DESC", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, drive);
    while (bd_row(cat, q)) {
        int64_t id = sqlite3_column_int64(q, 0), its = sqlite3_column_int64(q, 1);
        const char *at = (const char *)sqlite3_column_text(q, 2);
        bd_disk_ident was;
        if (at && bd_same_root(at, root)) { /* connected as that already */
            sqlite3_finalize(q);
            return id;
        }
        if (at) continue; /* that one is somewhere else now */
        if (!bd_disk_last(cat, id, &was)) memset(&was, 0, sizeof(was));
        int same = (int)bd_disk_compare(&was, now, 1);
        if (same < 0) continue;
        if (rev < 0) rev = newest_there(cat, root);
        if (its > 0 && its == rev) same += 10;
        if (same == rank) alike = 1;
        if (same <= rank) continue;
        best = id;
        rank = same;
        alike = 0;
        partly = sqlite3_column_int(q, 3) != 0;
    }
    sqlite3_finalize(q);
    if (rank >= 10) return best;
    /* It says too little, or several say the same, or the drive's own last disk says it too. */
    if (rank < BD_DISK_CASE || alike) return 0;
    if (!partly && bd_disk_last(cat, drive, &own) && (int)bd_disk_compare(&own, now, 1) >= rank) return 0;
    return best;
}

/* What tells a disk from the others with its ID, in the uuid of its row. */
static void uuid_of(bd_catalog *cat, int64_t row, int64_t drive, const bd_disk_ident *d, char out[80])
{
    char text[700], uuid[40] = "";
    snprintf(text, sizeof(text), "%s|%s|%s|%s|%lld", d->model, d->serial, d->volume, d->table, (long long)d->bytes);
    uint32_t h = 2166136261u;
    for (const char *p = text; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, drive);
        if (sqlite3_step(q) == SQLITE_ROW) snprintf(uuid, sizeof(uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    for (int k = 0; k < 1000; k++, h++) {
        snprintf(out, 80, "%s~%08x", uuid, (unsigned)h);
        int taken = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM media WHERE uuid=?1 AND id<>?2", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_text(q, 1, out, -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 2, row);
            taken = sqlite3_step(q) == SQLITE_ROW;
            sqlite3_finalize(q);
        }
        if (!taken) return;
    }
}

static void uuid_for(bd_catalog *cat, int64_t row, int64_t drive, char out[80])
{
    bd_disk_ident d;
    if (!bd_disk_last(cat, row, &d)) memset(&d, 0, sizeof(d));
    uuid_of(cat, row, drive, &d, out);
}

/* "Red (other disk)", or with a number when that is taken. */
static void name_for(bd_catalog *cat, const char *drive, char *out, size_t cap)
{
    const char *words = bd_other_disk_name && strstr(bd_other_disk_name, "%s") ? bd_other_disk_name : "%s (other disk)";
    const char *at = strstr(words, "%s");
    snprintf(out, cap, "%.*s%s%s", (int)(at - words), words, drive, at + 2);
    for (int k = 2; k < 1000 && bd_media_named(cat, out, 0); k++) snprintf(out, cap, "%.*s%s%s %d", (int)(at - words), words, drive, at + 2, k);
}

/* ---- The rows ------------------------------------------------------------- */

void bd_other_disk_before(bd_catalog *cat, int64_t media_id)
{
    run(cat, "DELETE FROM temp.media_was WHERE id=?1", media_id, 0, 0, NULL);
    run(cat, "INSERT INTO temp.media_was SELECT * FROM main.media WHERE id=?1", media_id, 0, 0, NULL);
}

int bd_other_disk_still_there(bd_catalog *cat, int64_t media_id, const char *root, const bd_disk_ident *own)
{
    sqlite3_stmt *q;
    int is = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT last_root, uuid FROM temp.media_was WHERE id=?1 AND last_root<>'' AND secondary=0", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *was = (const char *)sqlite3_column_text(q, 0);
        is = !bd_same_root(was, root) && bd_holds_media_id(cat, was, (const char *)sqlite3_column_text(q, 1));
        if (is && own) {
            bd_drive_hw hw;
            bd_disk_ident there;
            int read = (bd_test_hw_read ? bd_test_hw_read(was, &hw) : bd_drive_hw_identity(was, &hw)) == 0;
            bd_disk_ident_of(&hw, &there);
            if (read && bd_disk_compare(own, &there, 1) == BD_DISK_OTHER) is = 0;
        }
    }
    sqlite3_finalize(q);
    return is;
}

int bd_other_disk_known(bd_catalog *cat, int64_t drive, const bd_disk_ident *now)
{
    sqlite3_stmt *q;
    int is = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, drive);
    while (!is && bd_row(cat, q)) {
        bd_disk_ident its;
        is = bd_disk_last(cat, sqlite3_column_int64(q, 0), &its) && bd_disk_compare(&its, now, 1) == BD_DISK_SERIAL;
    }
    sqlite3_finalize(q);
    return is;
}

int bd_other_disk_formatted(bd_catalog *cat, int64_t drive, const bd_disk_ident *now)
{
    sqlite3_stmt *q;
    int64_t same[64];
    int n = 0, left = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id, EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=o.id) FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1", -1, &q, NULL) != SQLITE_OK) return 1;
    sqlite3_bind_int64(q, 1, drive);
    while (bd_row(cat, q)) {
        bd_disk_ident its;
        if (n < 64 && !sqlite3_column_int(q, 1) && bd_disk_last(cat, sqlite3_column_int64(q, 0), &its) && bd_disk_formatted(&its, now)) same[n++] = sqlite3_column_int64(q, 0);
        else left++;
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) bd_other_disk_drop(cat, same[i]);
    return left;
}

/* An empty row for another disk of drive. 0 when it cannot be made. */
static int64_t row_new(bd_catalog *cat, int64_t drive)
{
    char *label = bd_media_label_of(cat, drive), name[400], uuid[80];
    name_for(cat, label ? label : "?", name, sizeof(name));
    free(label);
    uuid_for(cat, 0, drive, uuid);
    if (run(cat, "INSERT INTO media(uuid, label, added_ms, encrypted, hide_names, secondary, known) SELECT ?4, '', ?2, encrypted, hide_names, ?3, 0 FROM media WHERE id=?1", drive, bd_now_ms(),
            BD_OTHER_DISK, uuid) != 0)
        return 0;
    int64_t id = sqlite3_last_insert_rowid(cat->db);
    return id && run(cat, "UPDATE media SET label=?4 WHERE id=?1", id, 0, 0, name) == 0 ? id : 0;
}

/* The columns of a small table, but the drive's number. sqlite3_free it. */
static char *cols_of(bd_catalog *cat, int i)
{
    if (SMALL[i].cols) return sqlite3_mprintf("%s", SMALL[i].cols);
    char *sql = sqlite3_mprintf("SELECT group_concat('\"'||name||'\"') FROM pragma_table_info(%Q) WHERE name<>'media_id'", SMALL[i].name), *cols = NULL;
    sqlite3_stmt *q;
    if (sql && sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) cols = sqlite3_mprintf("%s", (const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    sqlite3_free(sql);
    return cols;
}

static int64_t look_partly(bd_catalog *cat, int64_t drive, int64_t other, const char *root, const bd_disk_ident *now, int fresh);

/* All that is recorded of the disk that row from is, for row to as well. */
static int rows_copy(bd_catalog *cat, int64_t from, int64_t to)
{
    int rc = run(cat, "INSERT INTO copies(media_id," COPY_COLS ") SELECT ?2," COPY_COLS " FROM copies WHERE media_id=?1 ORDER BY id", from, to, 0, NULL);
    for (int i = 0; i < N_SMALL && !rc; i++) {
        char *cols = cols_of(cat, i);
        char *sql = cols ? sqlite3_mprintf("INSERT INTO %s(media_id,%s) SELECT ?2,%s FROM %s WHERE media_id=?1", SMALL[i].name, cols, cols, SMALL[i].name) : NULL;
        rc = sql ? run(cat, sql, from, to, 0, NULL) : -1;
        sqlite3_free(sql);
        sqlite3_free(cols);
    }
    char key[40];
    for (int i = 0; i < N_KEYS && !rc; i++)
        rc = run(cat, "INSERT OR REPLACE INTO settings(key, value) SELECT ?4||?2, value FROM settings WHERE key=?4||?1", from, to, 0, key_begin(KEYS[i], key));
    return rc;
}

/* The two rows change places in what is recorded of their disks. Of the copies
 * only those that are not the same on both: a clone has nearly all of them, and
 * when each was read back last is of no use, as the drive's copies do not count
 * until all are read again. */
static int rows_swap(bd_catalog *cat, int64_t a, int64_t b)
{
#define SAME_COPY "(x.path_on_media,x.state,x.encrypted,x.stored_size,x.stored_mtime_ns,x.job,x.last_full_check_ms IS NULL)=" \
                  "(y.path_on_media,y.state,y.encrypted,y.stored_size,y.stored_mtime_ns,y.job,y.last_full_check_ms IS NULL)"
    if (bd_exec(cat, "DROP TABLE IF EXISTS temp.swap_copies; DROP TABLE IF EXISTS temp.swap_accepted") != 0) return -1;
    int rc = run(cat, "CREATE TEMP TABLE swap_copies AS SELECT x.*, NULL AS away FROM copies x WHERE 0", 0, 0, 0, NULL);
    static const char put[] = "INSERT INTO temp.swap_copies SELECT x.*, ?2 FROM copies x WHERE x.media_id=?1 AND NOT EXISTS(SELECT 1 FROM copies y WHERE y.media_id=?2"
                              " AND y.version_id=x.version_id AND " SAME_COPY ")";
    if (!rc) rc = run(cat, put, a, b, 0, NULL);
    if (!rc) rc = run(cat, put, b, a, 0, NULL);
    /* Taken out and put in again, not changed where they are: neither row may
     * have a file twice in between, and looked.c notes them whole. */
    if (!rc)
        rc = bd_exec(cat, "CREATE TEMP TABLE swap_accepted AS SELECT * FROM copies_accepted WHERE copy_id IN (SELECT id FROM temp.swap_copies);"
                          " DELETE FROM copies WHERE id IN (SELECT id FROM temp.swap_copies);"
                          " INSERT INTO copies(id,media_id," COPY_COLS ") SELECT id,away," COPY_COLS " FROM temp.swap_copies ORDER BY id;"
                          " INSERT INTO copies_accepted SELECT * FROM temp.swap_accepted;"
                          " DROP TABLE temp.swap_copies; DROP TABLE temp.swap_accepted;");
    for (int i = 0; i < N_SMALL && !rc; i++) {
        char *cols = cols_of(cat, i);
        char *sql = cols ? sqlite3_mprintf("DROP TABLE IF EXISTS temp.swap_rows; CREATE TEMP TABLE swap_rows AS SELECT CASE media_id WHEN %lld THEN %lld ELSE %lld END AS media_id,%s"
                                           " FROM main.%s WHERE media_id IN (%lld,%lld) ORDER BY rowid; DELETE FROM main.%s WHERE media_id IN (%lld,%lld);"
                                           " INSERT INTO main.%s(media_id,%s) SELECT media_id,%s FROM temp.swap_rows; DROP TABLE temp.swap_rows;",
                                           (long long)a, (long long)b, (long long)a, cols, SMALL[i].name, (long long)a, (long long)b, SMALL[i].name, (long long)a, (long long)b,
                                           SMALL[i].name, cols, cols)
                         : NULL;
        rc = sql ? bd_exec(cat, sql) : -1;
        sqlite3_free(sql);
        sqlite3_free(cols);
    }
    for (int i = 0; i < N_KEYS && !rc; i++) {
        char key[40];
        key_begin(KEYS[i], key);
        rc = run(cat, "UPDATE settings SET key='swap~' WHERE key=?4||?1", a, b, 0, key) != 0 ||
             run(cat, "UPDATE settings SET key=?4||?1 WHERE key=?4||?2", a, b, 0, key) != 0 ||
             run(cat, "UPDATE settings SET key=?4||?2 WHERE key='swap~'", a, b, 0, key) != 0
                 ? -1
                 : 0;
    }
    return rc;
#undef SAME_COPY
}

/* A disk that was only seen beside the drive is the drive now: what is known of
 * it is what was seen there, over what is recorded of the drive. */
static int partly_over(bd_catalog *cat, int64_t drive, int64_t other)
{
    return run(cat, "UPDATE copies SET state='ok', path_on_media=o.path_on_media, last_quick_check_ms=o.last_quick_check_ms, last_full_check_ms=NULL FROM copies o"
                    " WHERE copies.media_id=?1 AND copies.state<>'ok' AND o.media_id=?2 AND o.version_id=copies.version_id AND o.state='ok' AND o.path_on_media=copies.path_on_media",
               drive, other, 0, NULL) != 0 ||
                   run(cat, "DELETE FROM media WHERE id=?1", other, 0, 0, NULL) != 0
               ? -1
               : 0;
}

/* Of two rows of alike disks, the older one has nothing that the newer lacks. */
static void drop_covered(bd_catalog *cat, int64_t drive, int64_t kept)
{
    sqlite3_stmt *q;
    int64_t ids[64];
    int n = 0;
    bd_disk_ident k, o;
    if (!bd_disk_last(cat, kept, &k)) memset(&k, 0, sizeof(k));
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 AND o.id<>?2"
                                    " AND NOT EXISTS(SELECT 1 FROM temp.connected t WHERE t.media_id=o.id)", -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, drive);
    sqlite3_bind_int64(q, 2, kept);
    while (n < 64 && bd_row(cat, q)) ids[n++] = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        if (!bd_disk_last(cat, ids[i], &o)) memset(&o, 0, sizeof(o));
        int same = (int)bd_disk_compare(&k, &o, 1);
        /* Two serial numbers are two disks, whatever else is the same. */
        if (same < 0 || same == BD_DISK_CASE || number(cat, "SELECT EXISTS(SELECT 1 FROM copies x WHERE x.media_id=?1 AND x.state='ok' AND NOT EXISTS(SELECT 1 FROM copies y"
                                                          " WHERE y.media_id=?2 AND y.version_id=x.version_id AND y.state='ok'))", ids[i], kept) != 0)
            continue;
        run(cat, "DELETE FROM media WHERE id=?1", ids[i], 0, 0, NULL);
    }
}

/* What was recorded of drive until now, as the row of another disk. was: from
 * its row as it was before it was plugged in here (temp.media_was). not_so: what
 * was found of it then and does not hold (not_wiped). */
static int64_t set_aside(bd_catalog *cat, int64_t drive, int maybe, int not_so)
{
    int64_t id = row_new(cat, drive);
    char uuid[80], sql[900];
    if (!id) return 0;
    int was = number(cat, "SELECT COUNT(*) FROM temp.media_was WHERE id=?1", drive, 0) != 0;
    snprintf(sql, sizeof(sql), "UPDATE media SET (" DISK_COLS ")=(SELECT " DISK_COLS " FROM %s w WHERE w.id=?1) WHERE id=?2", was ? "temp.media_was" : "main.media");
    cat->stand_quiet++;
    int bad = run(cat, sql, drive, id, 0, NULL) != 0 || rows_copy(cat, drive, id) != 0;
    cat->stand_quiet--;
    if (bad) return 0;
    bd_drive_stand(cat, id, maybe ? BD_STAND_MAYBE_OTHER : 0, BD_STAND_TWICE | BD_STAND_MOVED | BD_STAND_LIKELY_WIPED | BD_STAND_TOLD_APART | BD_STAND_MAYBE_WIPED | not_so);
    run(cat, "UPDATE media SET last_root=(SELECT value FROM settings WHERE key='was_at:'||?2) WHERE id=?1 AND EXISTS(SELECT 1 FROM settings WHERE key='was_at:'||?2)", id, drive, 0, NULL);
    uuid_for(cat, id, drive, uuid);
    if (run(cat, "UPDATE media SET uuid=?4 WHERE id=?1", id, 0, 0, uuid) != 0) return 0;
    drop_covered(cat, drive, id);
    return id;
}

/* All good copies of the drive are recorded of one of its other disks as well. */
static int kept_already(bd_catalog *cat, int64_t drive)
{
    return number(cat, "SELECT EXISTS(SELECT 1 FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 AND NOT o.standing & " BD_STR(BD_STAND_PARTLY_NO)
                       " AND NOT EXISTS(SELECT 1 FROM copies x WHERE x.media_id=?1 AND x.state='ok' AND NOT EXISTS(SELECT 1 FROM copies y WHERE y.media_id=o.id"
                       "  AND y.version_id=x.version_id AND y.state='ok')))", drive, 0) != 0;
}

int bd_other_disk_keep(bd_catalog *cat, int64_t drive, const char *root, const bd_disk_ident *now, int maybe)
{
    if (!root || number(cat, "SELECT secondary FROM media WHERE id=?1", drive, 0) != 0) return 0;
    if (maybe && kept_already(cat, drive)) return 0;
    bd_disk_ident last;
    if (!now) {
        bd_disk_last(cat, drive, &last);
        now = &last;
    }
    /* It was called wiped, as its disk was there without its copies; and here is a
     * disk that says the same with them. Of two alike it may have been either. */
    bd_disk_ident before;
    int not_so = bd_disk_last(cat, drive, &before) && bd_disk_compare(&before, now, 1) == BD_DISK_OTHER ? 0 : BD_STAND_WIPED;
    int own = bd_txn_begin(cat);
    if (own < 0) return -1;
    int64_t other = match(cat, drive, root, now);
    int rc = bd_exec(cat, "PRAGMA defer_foreign_keys=ON");
    if (other && number(cat, "SELECT standing & " BD_STR(BD_STAND_PARTLY_NO) " FROM media WHERE id=?1", other, 0)) {
        rc = !set_aside(cat, drive, maybe, not_so) || partly_over(cat, drive, other) != 0 ? -1 : 0;
    } else if (other) {
        /* The disk at root was the drive once: what was recorded of it then is
         * the drive's again, and what is the drive's now is that of the other. */
        char uuid[80];
        run(cat, "DELETE FROM temp.connected WHERE media_id=?1", other, 0, 0, NULL);
        rc = rows_swap(cat, drive, other);
        cat->other_swaps++;
        cat->stand_quiet++;
        static const char swap[] = "UPDATE media SET (" DISK_COLS ")=(SELECT " DISK_COLS " FROM temp.disk_was w WHERE w.for_id=media.id) WHERE id IN (?1,?2)";
        if (!rc)
            rc = bd_exec(cat, "DROP TABLE IF EXISTS temp.disk_was; CREATE TEMP TABLE disk_was AS SELECT 0 AS for_id," DISK_COLS " FROM main.media WHERE 0") != 0 ||
                         run(cat, number(cat, "SELECT COUNT(*) FROM temp.media_was WHERE id=?1", drive, 0)
                                      ? "INSERT INTO temp.disk_was SELECT ?2," DISK_COLS " FROM temp.media_was WHERE id=?1"
                                      : "INSERT INTO temp.disk_was SELECT ?2," DISK_COLS " FROM main.media WHERE id=?1", drive, other, 0, NULL) != 0 ||
                         /* Where it is now, and how much is free there, was read just now. */
                         run(cat, "INSERT INTO temp.disk_was SELECT ?2,m.last_root,m.total_bytes,m.free_bytes,m.last_seen_ms,o.disk_id,"
                                  "(o.standing & ~(1|2|4|8|256|2048|4096|32768|" BD_STR(BD_STAND_MAYBE_OTHER_NO) ")) | (m.standing & (1|2|8)),m.retired_ms,m.doubt_root,m.doubt_other,"
                                  "NULL,o.write_refused,o.write_refused_ms,o.setup_ms,o.through_job,0,o.gone_looked,o.strays FROM main.media m, main.media o WHERE m.id=?2 AND o.id=?1", other, drive, 0, NULL) != 0 ||
                         run(cat, swap, drive, other, 0, NULL) != 0 || bd_exec(cat, "DROP TABLE temp.disk_was") != 0
                     ? -1
                     : 0;
        cat->stand_quiet--;
        bd_drive_stand(cat, other, maybe ? BD_STAND_MAYBE_OTHER : 0, BD_STAND_TWICE | BD_STAND_MOVED | BD_STAND_LIKELY_WIPED | BD_STAND_TOLD_APART | BD_STAND_MAYBE_WIPED | not_so);
        uuid_for(cat, other, drive, uuid);
        if (!rc) rc = run(cat, "UPDATE media SET uuid=?4 WHERE id=?1", other, 0, 0, uuid);
    } else {
        rc = set_aside(cat, drive, maybe, not_so) ? 0 : -1;
        if (!rc && !maybe) look_partly(cat, drive, drive, root, now, 1);
    }
    /* A row of disks that nothing was on any more is gone. */
    if (!rc) rc = bd_exec(cat, "UPDATE media SET disk_id=NULL WHERE disk_id IS NOT NULL AND disk_id NOT IN (SELECT id FROM disks)");
    /* What it was before is kept: not a second time in this session. */
    if (!rc) bd_other_disk_before(cat, drive);
    if (bd_txn_end(cat, own, rc == 0) != 0) rc = -1;
    return rc;
}

/* ---- Plugged in beside the drive ------------------------------------------ */

/* The copies that sql gives for the drive ?1 and the other disk ?2 (number, place,
 * size) that are in dir, by name and size (there 1), or are not (0): how many.
 * Read to the end before any is changed. */
static int64_t copies_there(bd_catalog *cat, const char *dir, const char *sql, int64_t drive, int64_t other, int there, int64_t **ids)
{
    sqlite3_stmt *q;
    int64_t n = 0, cap = 0;
    *ids = NULL;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, drive);
    sqlite3_bind_int64(q, 2, other);
    while (bd_row(cat, q)) {
        if (bd_copy_there(dir, (const char *)sqlite3_column_text(q, 1), sqlite3_column_int64(q, 2)) != there) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 256;
            int64_t *more = realloc(*ids, (size_t)cap * sizeof(**ids));
            if (!more) break;
            *ids = more;
        }
        (*ids)[n++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    return n;
}

/* The copies ids (freed here) are on the disk other as well. How many. */
static int64_t partly_add(bd_catalog *cat, int64_t other, int64_t *ids, int64_t n)
{
    for (int64_t i = 0; i < n; i++) {
        /* Nor is another version there, where this one is. */
        run(cat, "DELETE FROM copies WHERE media_id=?2 AND state<>'ok' AND id IN (SELECT y.id FROM copies c JOIN copies y ON y.media_id=?2"
                 " AND (y.version_id=c.version_id OR y.path_on_media=c.path_on_media) WHERE c.id=?1)", ids[i], other, 0, NULL);
        run(cat, "INSERT OR IGNORE INTO copies(media_id,version_id,path_on_media,encrypted,stored_size,stored_mtime_ns,written_ms,job)"
                 " SELECT ?2,version_id,path_on_media,encrypted,stored_size,stored_mtime_ns,written_ms,job FROM copies WHERE id=?1", ids[i], other, 0, NULL);
    }
    free(ids);
    return n;
}

/* Of a disk that was never the drive (BD_STAND_PARTLY): the copies that the drive
 * has no good one of, by what is recorded of it and of its other disks, where
 * they are on that disk, by name and size. other is the drive itself when it
 * turned up on such a disk: it may have what one of the others has. fresh 0: it
 * was looked at since, so what was found there of its own copies holds; 2: but for
 * those that were gone, and are there. How many
 * copies were found that were not on record there. */
static int64_t look_partly(bd_catalog *cat, int64_t drive, int64_t other, const char *root, const bd_disk_ident *now, int fresh)
{
    char *own = bd_media_catalog_dir(cat, root), *dir = own ? bd_sprintf("%s/", own) : NULL;
    int64_t *ids = NULL, n, found = 0;
    free(own);
    if (!dir) return 0;
    if (other != drive) { /* what went from it since */
        n = copies_there(cat, dir, "SELECT id, path_on_media, stored_size FROM copies WHERE media_id=?2", drive, other, 0, &ids);
        for (int64_t i = 0; i < n; i++) run(cat, "DELETE FROM copies WHERE id=?1", ids[i], 0, 0, NULL);
    } else if (fresh) { /* what went from the disk it was on before */
        n = copies_there(cat, dir, "SELECT id, path_on_media, stored_size FROM copies WHERE media_id=?1 AND (state='missing' OR (state<>'ok' AND ?2<>0))", drive, fresh == 1, 1, &ids);
        found += n;
        for (int64_t i = 0; i < n; i++) {
            run(cat, "UPDATE copies SET state='ok', last_quick_check_ms=?2, last_full_check_ms=NULL WHERE id=?1", ids[i], bd_now_ms(), 0, NULL);
            run(cat, "DELETE FROM copies_accepted WHERE copy_id=?1", ids[i], 0, 0, NULL);
        }
    }
    free(ids);
    n = copies_there(cat, dir, "SELECT c.id, c.path_on_media, c.stored_size FROM copies c WHERE (c.media_id=?1 AND ?1<>?2 AND c.state<>'ok' OR c.media_id IN (SELECT o.id FROM media m"
                               "  JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 AND o.id<>?2)"
                               "  AND NOT EXISTS(SELECT 1 FROM copies y WHERE y.media_id=?1 AND y.version_id=c.version_id AND y.state='ok'))"
                               " AND NOT EXISTS(SELECT 1 FROM copies o WHERE o.media_id=?2 AND o.version_id=c.version_id AND o.state='ok')"
                               /* at another place than one found missing or damaged there, and not where another version is on record */
                               " AND NOT EXISTS(SELECT 1 FROM copies b WHERE b.media_id=?2 AND b.path_on_media=c.path_on_media AND (b.version_id=c.version_id OR b.state='ok'))", drive, other, 1, &ids);
    found += partly_add(cat, other, ids, n);
    /* This disk was another drive's, and the folder of this one was copied over
     * that one's: what was backed up there is there still. */
    int64_t drives[64];
    int m = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM media WHERE id NOT IN (?1,?2) AND secondary=0", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, drive);
        sqlite3_bind_int64(q, 2, other);
        while (m < 64 && bd_row(cat, q)) {
            bd_disk_ident its;
            if (bd_disk_last(cat, sqlite3_column_int64(q, 0), &its) && (int)bd_disk_compare(&its, now, 1) >= BD_DISK_CASE) drives[m++] = sqlite3_column_int64(q, 0);
        }
        sqlite3_finalize(q);
    }
    for (int i = 0; i < m; i++) {
        n = copies_there(cat, dir, "SELECT c.id, c.path_on_media, c.stored_size FROM copies c WHERE c.media_id=?1 AND c.state='ok'"
                                   " AND NOT EXISTS(SELECT 1 FROM copies o WHERE o.media_id=?2 AND (o.version_id=c.version_id OR o.path_on_media=c.path_on_media) AND (o.state='ok' OR o.version_id=c.version_id AND o.path_on_media=c.path_on_media))", drives[i], other, 1, &ids);
        found += partly_add(cat, other, ids, n);
    }
    free(dir);
    return found;
}

void bd_other_disks_look_again(bd_catalog *cat, int64_t drive)
{
    int64_t other = number(cat, "SELECT o.id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " JOIN temp.connected k ON k.media_id=o.id"
                                " WHERE m.id=?1 AND o.standing & " BD_STR(BD_STAND_PARTLY_NO) " LIMIT 1", drive, 0);
    char *root = other ? bd_connected_root(cat, other) : NULL;
    int own = root ? bd_txn_begin(cat) : -1;
    if (own >= 0) {
        bd_disk_ident now;
        if (!bd_disk_last(cat, other, &now)) memset(&now, 0, sizeof(now));
        look_partly(cat, drive, other, root, &now, 1);
        bd_txn_end(cat, own, 1);
    }
    free(root);
}

int bd_other_disk_tells(bd_catalog *cat, int64_t drive, const char *root, const bd_disk_ident *now, int back)
{
    int own = bd_has_other_disks(cat, drive) ? bd_txn_begin(cat) : -1;
    if (own < 0) return 0;
    int64_t n = look_partly(cat, drive, drive, root, now, back ? 2 : 0);
    return bd_txn_end(cat, own, 1) == 0 && n > 0;
}

void bd_other_disks_look_drive(bd_catalog *cat, int64_t drive, const char *root)
{
    bd_disk_ident now;
    if (!number(cat, "SELECT EXISTS(SELECT 1 FROM copies WHERE media_id=?1 AND state<>'ok')", drive, 0) || !bd_has_other_disks(cat, drive)) return;
    int own = bd_txn_begin(cat);
    if (own < 0) return;
    if (!bd_disk_last(cat, drive, &now)) memset(&now, 0, sizeof(now));
    look_partly(cat, drive, drive, root, &now, 0);
    bd_txn_end(cat, own, 1);
}

int64_t bd_other_disk_beside(bd_catalog *cat, int64_t drive, const char *root, bd_log_fn log, void *log_ctx)
{
    if (number(cat, "SELECT secondary FROM media WHERE id=?1", drive, 0) != 0) return 0;
    bd_drive_hw hw;
    bd_disk_ident now;
    int read = (bd_test_hw_read ? bd_test_hw_read(root, &hw) : bd_drive_hw_identity(root, &hw)) == 0;
    bd_disk_ident_of(&hw, &now);
    int own = bd_txn_begin(cat);
    if (own < 0) return 0;
    int64_t other = match(cat, drive, root, &now);
    int made = 0, was = 0, look = 0;
    if (other) was = number(cat, "SELECT EXISTS(SELECT 1 FROM temp.connected WHERE media_id=?1)", other, 0) != 0;
    else if ((other = row_new(cat, drive)) != 0) {
        made = 1;
        bd_drive_stand(cat, other, BD_STAND_PARTLY, 0);
    }
    int ok = other && bd_media_record_connected(cat, other, root) == BD_OK;
    if (ok) {
        /* Marked lost, and here it is. */
        run(cat, "UPDATE media SET retired_ms=NULL, standing=standing & ~3 WHERE id=?1 AND retired_ms IS NOT NULL", other, 0, 0, NULL);
        bd_media_found_there(cat, other, &hw);
        if (read) {
            bd_hw_keep(cat, other, &hw);
            bd_disk_resolve(cat, other, 0, root, &hw, 1, NULL);
        }
        int partly = number(cat, "SELECT standing & " BD_STR(BD_STAND_PARTLY_NO) " FROM media WHERE id=?1", other, 0) != 0;
        if (partly) {
            /* So that it is known again among disks that say the same. */
            run(cat, "INSERT INTO media_catalog(media_id, revision) VALUES(?1,?2) ON CONFLICT(media_id) DO UPDATE SET revision=excluded.revision", other, newest_there(cat, root), 0, NULL);
            look_partly(cat, drive, other, root, &now, 1);
        }
        if (made) {
            char uuid[80];
            uuid_for(cat, other, drive, uuid);
            run(cat, "UPDATE media SET uuid=?4 WHERE id=?1", other, 0, 0, uuid);
            drop_covered(cat, drive, other);
        }
        look = !partly && !was;
    }
    if (bd_txn_end(cat, own, ok) != 0) ok = 0;
    /* Not said: nothing is backed up to it, and what it lacks it may never have had. */
    if (ok && look) bd_media_look_connected(cat, other, root, NULL, NULL);
    if (ok) {
        bd_unlisted_look(cat, other, NULL, NULL);
        bd_disk_note_known(cat, other);
    }
    (void)log;
    (void)log_ctx;
    return ok ? other : 0;
}

int64_t bd_other_disk_old(bd_catalog *cat, int64_t drive, const char *root, bd_log_fn log, void *log_ctx)
{
    bd_drive_hw hw;
    bd_disk_ident now;
    if (!drive || !bd_has_other_disks(cat, drive)) return 0;
    if (bd_test_hw_read) bd_test_hw_read(root, &hw);
    else bd_drive_hw_identity(root, &hw);
    bd_disk_ident_of(&hw, &now);
    return match(cat, drive, root, &now) ? bd_other_disk_beside(cat, drive, root, log, log_ctx) : 0;
}

/* A check read every copy on the drive: what its last disk may have besides is
 * known. Where it cannot be told that there is another disk (its files copied
 * last were gone), and that one would have nothing more, there is none. What
 * only that one has was recorded of it and never of this disk: it is not a copy
 * that this one lost. */
void bd_other_disks_settle(bd_catalog *cat, int64_t drive)
{
    int own = bd_has_other_disks(cat, drive) ? bd_txn_begin(cat) : -1;
    if (own < 0) return;
    int rc = run(cat, "DELETE FROM media WHERE id IN (SELECT o.id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 AND o.standing & " BD_STR(BD_STAND_MAYBE_OTHER_NO)
             " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=o.id) AND NOT EXISTS(SELECT 1 FROM copies x WHERE x.media_id=o.id AND x.state='ok'"
             "  AND NOT EXISTS(SELECT 1 FROM copies y WHERE y.media_id=m.id AND y.version_id=x.version_id AND y.state='ok')))", drive, 0, 0, NULL);
    if (!rc)
        rc = run(cat, "DELETE FROM copies WHERE media_id=?1 AND state='missing' AND version_id IN (SELECT x.version_id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m")
                      " JOIN copies x ON x.media_id=o.id AND x.state='ok' WHERE m.id=?1)", drive, 0, 0, NULL);
    bd_txn_end(cat, own, rc == 0);
}

/* ---- A drive of its own --------------------------------------------------- */

int bd_other_disk_split(bd_catalog *cat, int64_t drive, const char *root)
{
    /* The drive's row is the disk at root, and another one was the drive before
     * it, or is plugged in beside: that one goes on as the drive. */
    char *at = bd_connected_root(cat, drive);
    int here = at && bd_same_root(at, root), rc = 0;
    free(at);
    int64_t other = here ? number(cat, "SELECT o.id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " LEFT JOIN temp.connected k ON k.media_id=o.id"
                                       " WHERE m.id=?1 AND NOT o.standing & (" BD_STR(BD_STAND_PARTLY_NO) "|4) ORDER BY k.media_id IS NOT NULL DESC, o.last_seen_ms DESC, o.id DESC LIMIT 1", drive, 0)
                              : 0;
    if (here && !other) {
        /* Only one that was seen beside it once, and is away: it may have all that
         * the drive has, as any disk that a drive turns up on. */
        other = number(cat, "SELECT o.id FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " WHERE m.id=?1 AND o.standing & " BD_STR(BD_STAND_PARTLY_NO)
                            " AND NOT o.standing & 4 AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=o.id) ORDER BY o.last_seen_ms DESC, o.id DESC LIMIT 1", drive, 0);
        if (other && (run(cat, "DELETE FROM copies WHERE media_id=?2 AND version_id IN (SELECT version_id FROM copies WHERE media_id=?1 AND state='ok')", drive, other, 0, NULL) != 0 ||
                      run(cat, "INSERT OR IGNORE INTO copies(media_id," COPY_COLS ") SELECT ?2," COPY_COLS " FROM copies WHERE media_id=?1 AND state='ok' ORDER BY id", drive, other, 0, NULL) != 0))
            return -1;
    }
    if (other) {
        char uuid[80];
        cat->stand_quiet++;
        rc = rows_swap(cat, drive, other) != 0 ||
                     bd_exec(cat, "DROP TABLE IF EXISTS temp.disk_was; CREATE TEMP TABLE disk_was AS SELECT 0 AS for_id," DISK_COLS " FROM main.media WHERE 0") != 0 ||
                     run(cat, "INSERT INTO temp.disk_was SELECT CASE id WHEN ?1 THEN ?2 ELSE ?1 END," DISK_COLS " FROM main.media WHERE id IN (?1,?2)", drive, other, 0, NULL) != 0 ||
                     run(cat, "UPDATE media SET (" DISK_COLS ")=(SELECT " DISK_COLS " FROM temp.disk_was w WHERE w.for_id=media.id) WHERE id IN (?1,?2)", drive, other, 0, NULL) != 0 ||
                     run(cat, "UPDATE temp.connected SET media_id=-1 WHERE media_id=?1", drive, 0, 0, NULL) != 0 ||
                     run(cat, "UPDATE temp.connected SET media_id=?1 WHERE media_id=?2", drive, other, 0, NULL) != 0 ||
                     run(cat, "UPDATE temp.connected SET media_id=?1 WHERE media_id=-1", other, 0, 0, NULL) != 0 || bd_exec(cat, "DROP TABLE temp.disk_was") != 0
                 ? -1
                 : 0;
        cat->stand_quiet--;
        if (rc) return -1;
        /* Until a check, as the drive when it turns up on another disk. */
        bd_drive_stand(cat, drive, BD_STAND_OTHER_DISK, BD_STAND_MAYBE_OTHER | BD_STAND_PARTLY);
        uuid_for(cat, other, drive, uuid);
        rc = run(cat, "UPDATE media SET uuid=?4 WHERE id=?1", other, 0, 0, uuid);
        bd_other_disk_before(cat, drive);
    }
    return rc;
}

int64_t bd_other_disk_at(bd_catalog *cat, int64_t drive, const char *root)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id, k.root FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " JOIN temp.connected k ON k.media_id=o.id WHERE m.id=?1", -1, &q, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, drive);
    while (!id && bd_row(cat, q))
        if (bd_same_root((const char *)sqlite3_column_text(q, 1), root)) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

int64_t bd_other_disk_of_folder(bd_catalog *cat, int64_t drive, const char *dir)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT k.media_id, k.root FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " JOIN temp.connected k ON k.media_id=o.id WHERE m.id=?1", -1, &q, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, drive);
    while (!id && bd_row(cat, q)) {
        char *own = bd_media_catalog_dir(cat, (const char *)sqlite3_column_text(q, 1));
        if (own && bd_same_root(own, dir)) id = sqlite3_column_int64(q, 0);
        free(own);
    }
    sqlite3_finalize(q);
    return id;
}

void bd_other_disk_drop(bd_catalog *cat, int64_t other)
{
    int own = other ? bd_txn_begin(cat) : -1;
    if (own < 0) return;
    int rc = run(cat, "DELETE FROM temp.connected WHERE media_id=?1", other, 0, 0, NULL);
    if (!rc) rc = run(cat, "DELETE FROM media WHERE id=?1 AND secondary=" BD_STR(BD_OTHER_DISK), other, 0, 0, NULL);
    bd_txn_end(cat, own, rc == 0);
}

/* ---- Another copy of the database ----------------------------------------- */

typedef struct { int64_t id, to; bd_disk_ident it; char uuid[80]; int other; } side_row;
enum { SIDE_MAX = 64 };

static int side_load(bd_catalog *cat, const char *schema, const char *uuid, side_row *v)
{
    char sql[500];
    sqlite3_stmt *q;
    int n = 0;
    snprintf(sql, sizeof(sql), "SELECT m.id, m.secondary=" BD_STR(BD_OTHER_DISK) ", h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes, m.uuid FROM %s.media m"
                               " LEFT JOIN %s.media_hardware h ON h.media_id=m.id WHERE substr(m.uuid,1,36)=?1 COLLATE NOCASE AND m.secondary<>1 ORDER BY m.secondary, m.id", schema, schema);
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(q, 1, uuid, -1, SQLITE_STATIC);
    while (n < SIDE_MAX && sqlite3_step(q) == SQLITE_ROW) {
        memset(&v[n], 0, sizeof(v[n]));
        v[n].id = sqlite3_column_int64(q, 0);
        v[n].other = sqlite3_column_int(q, 1);
        snprintf(v[n].uuid, sizeof(v[n].uuid), "%s", (const char *)sqlite3_column_text(q, 7));
        bd_disk_ident_col(q, 2, &v[n++].it);
    }
    return sqlite3_finalize(q) == SQLITE_OK ? n : -1;
}

static int join_drive(bd_catalog *cat, const char *uuid, int64_t here)
{
    side_row *t = malloc(2 * SIDE_MAX * sizeof(*t)), *m = t ? t + SIDE_MAX : NULL;
    int nt = t ? side_load(cat, "theirs", uuid, t) : -1, nm = t ? side_load(cat, "main", uuid, m) : -1, rc = nt < 0 || nm < 0 ? -1 : 0;
    /* What the copy has of the drive is of the disk it is on. */
    for (int j = 0; j < nm && nt > 0 && !t[0].other; j++)
        if (here && m[j].id == here) {
            t[0].to = here;
            m[j].to = t[0].id;
        }
    /* The surest first, and of alike ones the drive with the drive. */
    for (int rank = BD_DISK_SERIAL; rank >= BD_DISK_UNTOLD; rank--)
        for (int cross = 0; cross < 2; cross++)
            for (int i = 0; i < nt; i++)
                for (int j = 0; j < nm && !t[i].to; j++) {
                    /* Two that say nothing of themselves: one that came from there before. */
                    int same = rank == BD_DISK_UNTOLD && t[i].other && m[j].other && !strcmp(t[i].uuid + 36, m[j].uuid + 36);
                    if (m[j].to || (t[i].other != m[j].other) != cross || (rank == BD_DISK_UNTOLD && !same && (cross || t[i].other))) continue;
                    if ((int)bd_disk_compare(&m[j].it, &t[i].it, 1) != rank) continue;
                    t[i].to = m[j].id;
                    m[j].to = t[i].id;
                }
    for (int i = 0; i < nt && !rc; i++) {
        rc = run(cat, "DELETE FROM temp.take_media WHERE t=?1", t[i].id, 0, 0, NULL);
        if (!rc && t[i].to) rc = run(cat, "INSERT INTO temp.take_media VALUES(?1,?2,0)", t[i].id, t[i].to, 0, NULL);
    }
    free(t);
    return rc;
}

int bd_other_disks_join(bd_catalog *cat, int64_t here)
{
    sqlite3_stmt *q;
    char (*uuid)[40] = NULL;
    int n = 0, rc = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.uuid FROM main.media m JOIN theirs.media x ON x.uuid=m.uuid COLLATE NOCASE WHERE m.secondary=0 AND x.secondary=0", -1, &q, NULL) != SQLITE_OK) return -1;
    while (!rc && sqlite3_step(q) == SQLITE_ROW) {
        void *more = realloc(uuid, (size_t)(n + 1) * sizeof(*uuid));
        if (!more) rc = -1;
        else {
            uuid = more;
            snprintf(uuid[n++], sizeof(*uuid), "%s", (const char *)sqlite3_column_text(q, 0));
        }
    }
    if (sqlite3_finalize(q) != SQLITE_OK) rc = -1;
    for (int i = 0; i < n && !rc; i++) rc = join_drive(cat, uuid[i], here);
    free(uuid);
    return rc;
}

int bd_other_disk_as(bd_catalog *cat, int64_t t, char uuid[80], char *name, size_t cap)
{
    sqlite3_stmt *q;
    bd_disk_ident it;
    int64_t drive = 0;
    char *label = NULL;
    memset(&it, 0, sizeof(it));
    if (sqlite3_prepare_v2(cat->db, "SELECT m.id, m.label, h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes FROM theirs.media x JOIN main.media m ON m.uuid=substr(x.uuid,1,36) COLLATE NOCASE"
                                    " LEFT JOIN theirs.media_hardware h ON h.media_id=x.id WHERE x.id=?1 AND x.secondary<>1 AND m.secondary=0", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, t);
    if (sqlite3_step(q) == SQLITE_ROW) {
        drive = sqlite3_column_int64(q, 0);
        label = bd_strdup((const char *)sqlite3_column_text(q, 1));
        bd_disk_ident_col(q, 2, &it);
    }
    sqlite3_finalize(q);
    if (drive) {
        uuid_of(cat, 0, drive, &it, uuid);
        name_for(cat, label ? label : "?", name, cap);
    }
    free(label);
    return drive != 0;
}

/* ---- For the lists -------------------------------------------------------- */

static void col(sqlite3_stmt *q, int i, char *out, size_t cap)
{
    const char *s = (const char *)sqlite3_column_text(q, i);
    snprintf(out, cap, "%s", s ? s : "");
}

int bd_other_disk_can_go(const bd_other_disk *o)
{
    return o->known && !o->partly && !o->only_there && !o->not_counted && !o->wiped && !(o->lost && !o->connected) && !o->also[0];
}

bd_status bd_list_other_disks(bd_catalog *cat, int64_t drive_id, bd_other_disk_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (!cat || !cat->db) return BD_ERR_INVALID;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT o.id, m.id, o.label, m.label, COALESCE(h.model,''), COALESCE(h.serial,''), COALESCE(h.volume_name,''), COALESCE(h.volume_serial,''),"
                           " COALESCE(h.disk_bytes,0), COALESCE(o.last_seen_ms,0), COALESCE(k.root, o.last_root, ''), k.media_id IS NOT NULL, o.standing, drive_wiped(o.standing),"
                           " o.retired_ms IS NOT NULL, m.hide_names,"
                           " (SELECT COUNT(*) FROM copies x WHERE x.media_id=o.id AND x.state='ok'),"
                           /* What nothing else has that a restore can take. */
                           " (SELECT COUNT(*) FROM copies x WHERE x.media_id=o.id AND x.state='ok' AND NOT EXISTS(SELECT 1 FROM copies y JOIN media ym ON ym.id=y.media_id"
                           "   WHERE y.version_id=x.version_id AND y.state='ok' AND ym.secondary<>" BD_STR(BD_OTHER_DISK) " AND NOT drive_gone(ym.standing)"
                           /* Not said to be elsewhere on the word of a drive that may be wiped. */
                           "   AND NOT ym.standing & " BD_STR(BD_STAND_UNSURE_WIPED_NO) ")),"
                           /* ... and what is only where it does not count, or goes with this disk. */
                           " (SELECT COUNT(*) FROM copies x WHERE x.media_id=o.id AND x.state='ok' AND NOT EXISTS(SELECT 1 FROM copies y JOIN media ym ON ym.id=y.media_id"
                           "   WHERE y.version_id=x.version_id AND y.state='ok' AND ym.secondary<>" BD_STR(BD_OTHER_DISK) " AND drive_counts(ym.standing)"
                           "   AND NOT ym.standing & " BD_STR(BD_STAND_UNSURE_WIPED_NO) " AND (ym.id=m.id OR ym.disk_id IS NULL OR o.disk_id IS NULL OR ym.disk_id<>o.disk_id))), o.known,"
                           " (SELECT d.label FROM media d LEFT JOIN media_hardware dh ON dh.media_id=d.id WHERE (d.disk_id=o.disk_id OR (length(dh.serial)>3 AND dh.serial=h.serial AND dh.model IS h.model AND dh.disk_bytes IS h.disk_bytes)) AND d.id<>m.id AND d.secondary<>" BD_STR(BD_OTHER_DISK) " AND NOT drive_gone(d.standing) ORDER BY d.id LIMIT 1)"
                           " FROM media m JOIN media o ON " BD_SQL_OTHER_DISK("o", "m") " LEFT JOIN media_hardware h ON h.media_id=o.id LEFT JOIN temp.connected k ON k.media_id=o.id"
                           " WHERE ?1=0 OR m.id=?1 OR o.id=?1 ORDER BY m.label COLLATE NOCASE, o.last_seen_ms DESC, o.id", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the other disks of the drives");
    sqlite3_bind_int64(q, 1, drive_id);
    while (bd_row(cat, q)) {
        bd_other_disk o;
        memset(&o, 0, sizeof(o));
        o.media_id = sqlite3_column_int64(q, 0);
        o.drive_id = sqlite3_column_int64(q, 1);
        o.label = (const char *)sqlite3_column_text(q, 2);
        o.drive = (const char *)sqlite3_column_text(q, 3);
        col(q, 4, o.model, sizeof(o.model));
        col(q, 5, o.serial, sizeof(o.serial));
        col(q, 6, o.volume_name, sizeof(o.volume_name));
        col(q, 7, o.volume_serial, sizeof(o.volume_serial));
        o.disk_bytes = sqlite3_column_int64(q, 8);
        o.last_seen_ms = sqlite3_column_int64(q, 9);
        o.last_root = (const char *)sqlite3_column_text(q, 10);
        o.connected = sqlite3_column_int(q, 11);
        int standing = sqlite3_column_int(q, 12);
        o.maybe = (standing & BD_STAND_MAYBE_OTHER) != 0;
        o.partly = (standing & BD_STAND_PARTLY) != 0;
        o.wiped = sqlite3_column_int(q, 13);
        o.lost = sqlite3_column_int(q, 14);
        o.hide_names = sqlite3_column_int(q, 15);
        o.copies = sqlite3_column_int64(q, 16);
        o.only_there = o.wiped || (o.lost && !o.connected) ? 0 : sqlite3_column_int64(q, 17);
        o.not_counted = o.wiped || (o.lost && !o.connected) ? 0 : sqlite3_column_int64(q, 18) - sqlite3_column_int64(q, 17);
        if (o.not_counted < 0) o.not_counted = 0;
        o.known = sqlite3_column_int(q, 19);
        o.also = sqlite3_column_text(q, 20) ? (const char *)sqlite3_column_text(q, 20) : "";
        if (fn(ctx, &o) != 0) break;
    }
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}
