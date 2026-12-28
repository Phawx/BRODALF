/* The copies of the database on the drives.
 *
 * Every backup puts one on each drive before its first file, unless the one
 * there knows all that is to be copied (bd_catalog_copy_first), and one after
 * its last, when something changed since; then the first one goes again. So
 * a drive alone gives back what is whole on it, wherever a backup is cut
 * (unlisted.c). Each is catalog-r<number>-<line>.brodalf (lineage.c), packed
 * (pagefile.c), under a name of its own, so none is ever written over. It is
 * packed once and written to all drives in one go, from a state of the
 * database held still meanwhile, while SQLite's own check looks that state
 * through; under a temp name, flushed, then given its name, then read back
 * as a recovery would. media_catalog keeps what was put on which drive.
 *
 * Which copies are on a drive that this database did not put there (another
 * copy of it was used apart, or this one was put back as it once was) is
 * told by the headers and that table, with no key and without reading a
 * copy whole. */
#include "internal.h"

#include "dbheader.h"
#include "pagefile.h"
#include "store.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* How hard a copy is packed. At 100,000 files level 1 gave 15.2 MB in 0.1 s,
 * level 9 14.3 MB in 1.0 s. */
#define COPY_LEVEL 1

void (*bd_test_spoil_catalog_copy)(const char *path) = NULL;

static char *copies_dir(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    free(root);
    return dir;
}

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

typedef struct { char list[2048]; } damaged_list;

static int skip_damaged(void *ctx, int64_t number, int64_t file_ms)
{
    return copy_known_damaged(((damaged_list *)ctx)->list, number, file_ms);
}

/* The copies on the plugged-in drive that no other there is newer than, the
 * one saved last first. */
static int drive_heads(bd_catalog *cat, int64_t media_id, bd_copy_head *heads)
{
    damaged_list d = {""};
    bd_setting_get(cat, "damaged_db_copies", d.list, sizeof(d.list));
    char *dir = copies_dir(cat, media_id);
    memset(heads, 0, BD_COPY_HEADS * sizeof(*heads));
    int n = dir ? bd_copy_heads(dir, skip_damaged, &d, heads, BD_COPY_HEADS) : 0;
    free(dir);
    return n;
}

typedef struct { int64_t after_ms; bd_catalog *cat; bd_drive_catalog *out; } headless;

static int headless_cb(void *ctx, const bd_catalog_copy_info *info)
{
    headless *x = ctx;
    bd_dbheader h;
    if (info->saved_ms <= x->after_ms || (x->out->path && info->saved_ms <= x->out->written_ms) || bd_dbh_read(info->path, &h) != BD_DBH_DAMAGED ||
        bd_catalog_copy_is_damaged(x->cat, info->revision, info->saved_ms))
        return 0;
    free(x->out->path);
    x->out->path = bd_strdup(info->path);
    x->out->revision = info->revision;
    x->out->written_ms = info->saved_ms;
    return 0;
}

int bd_media_copy_headless(bd_catalog *cat, int64_t media_id, int64_t after_ms, bd_drive_catalog *out)
{
    headless x = {after_ms, cat, out};
    memset(out, 0, sizeof(*out));
    char *dir = copies_dir(cat, media_id);
    if (dir) bd_find_catalog_revisions(dir, headless_cb, &x);
    free(dir);
    return out->path != NULL;
}

/* ---- What was put on a drive ------------------------------------------- */

/* media_catalog's row of a drive; zeros and "" when there is none. */
typedef struct {
    int64_t revision, list_missing, written_ms, known_job;
    char save_id[37], key8[17], recovery8[17];
    int sealed, failed;
} put_there;

static void put_read(bd_catalog *cat, int64_t media_id, put_there *p)
{
    sqlite3_stmt *q;
    memset(p, 0, sizeof(*p));
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COALESCE(revision,0), COALESCE(list_missing_rev,0), COALESCE(save_id,''),"
                           " COALESCE(key8,''), COALESCE(recovery8,''), COALESCE(sealed,0), failed_ms IS NOT NULL, COALESCE(written_ms,0), COALESCE(known_job,0)"
                           " FROM media_catalog WHERE media_id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        p->revision = sqlite3_column_int64(q, 0);
        p->list_missing = sqlite3_column_int64(q, 1);
        snprintf(p->save_id, sizeof(p->save_id), "%s", (const char *)sqlite3_column_text(q, 2));
        snprintf(p->key8, sizeof(p->key8), "%s", (const char *)sqlite3_column_text(q, 3));
        snprintf(p->recovery8, sizeof(p->recovery8), "%s", (const char *)sqlite3_column_text(q, 4));
        p->sealed = sqlite3_column_int(q, 5);
        p->failed = sqlite3_column_int(q, 6);
        p->written_ms = sqlite3_column_int64(q, 7);
        p->known_job = sqlite3_column_int64(q, 8);
    }
    sqlite3_finalize(q);
}

/* Run sql with ?1 the drive, ?2 and ?3 numbers, ?4 a text, on its row (made
 * when it is not there): a note, no change to count. */
static void put_note(bd_catalog *cat, const char *sql, int64_t media_id, int64_t a, int64_t b, const char *text)
{
    static const char make[] = "INSERT OR IGNORE INTO media_catalog(media_id) SELECT id FROM media WHERE id=?1";
    int64_t before = cat->changes;
    for (int i = 0; i < 2; i++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, i ? sql : make, -1, &q, NULL) != SQLITE_OK) break;
        sqlite3_bind_int64(q, 1, media_id);
        if (i) {
            if (sqlite3_bind_parameter_count(q) >= 2) sqlite3_bind_int64(q, 2, a);
            if (sqlite3_bind_parameter_count(q) >= 3) sqlite3_bind_int64(q, 3, b);
            if (sqlite3_bind_parameter_count(q) >= 4) sqlite3_bind_text(q, 4, text, -1, SQLITE_STATIC);
        }
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    bd_catalog_noted(cat, before);
}

/* The copy with header h is on the drive. known: it has all that jobs up to
 * this one found of files; 0: not known of it. */
static void put_done(bd_catalog *cat, int64_t media_id, const bd_dbheader *h, int64_t ms, int64_t known)
{
    static const uint8_t none[BD_KEY_BLOCK];
    char id[37], key8[17], rec8[17], marks[80];
    bd_id_text(h->save_id, id);
    bd_key_mark(h->key_block, key8);
    bd_key_mark(h->flags & BD_DBH_HAS_RECOVERY ? h->recovery_block : none, rec8);
    snprintf(marks, sizeof(marks), "%-36s%-16s%-16s%d", id, key8, rec8, (h->flags & BD_DBH_ENCRYPTED) != 0);
    put_note(cat,
             "UPDATE media_catalog SET revision=?2, written_ms=?3, failed_ms=NULL, failed_revision=NULL, save_id=substr(?4,1,36),"
             " key8=trim(substr(?4,37,16)), recovery8=trim(substr(?4,53,16)), sealed=CAST(substr(?4,69) AS INTEGER) WHERE media_id=?1",
             media_id, (int64_t)h->number, ms, marks);
    if (known > 0) put_note(cat, "UPDATE media_catalog SET known_job=?2 WHERE media_id=?1", media_id, known, 0, NULL);
}

void bd_catalog_copy_is_own(bd_catalog *cat, const char *path, int64_t revision)
{
    (void)revision;
    char *dir = path ? bd_strdup(path) : NULL;
    size_t n = dir ? strlen(dir) : 0;
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\') n--;
    if (n > 0) dir[n] = '\0';
    char *id = n ? bd_path_join(dir, BD_MEDIA_FILE) : NULL;
    bd_media_file mf;
    bd_stat_t st;
    bd_dbheader h;
    if (id && bd_media_file_read(id, &mf) == 0 && strcmp(mf.catalog_uuid, cat->uuid) == 0 && bd_stat(path, &st) == 0 &&
        bd_dbh_read(path, &h) == BD_DBH_OK) {
        int64_t media = bd_media_id_for_uuid(cat, mf.media_uuid);
        put_there p;
        if (media) put_read(cat, media, &p);
        if (media && p.revision < (int64_t)h.number) put_done(cat, media, &h, st.mtime_ns / 1000000, (int64_t)h.number == bd_catalog_revision(cat) ? bd_last_job(cat) : 0);
    }
    free(id);
    free(dir);
}

static bd_status catalog_compare(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out, int origin)
{
    memset(out, 0, sizeof(*out));
    out->revision = -1;
    char *root = bd_connected_root(cat, media_id);
    if (!root) return bd_fail(cat, BD_ERR_NOT_FOUND, "that drive is not connected");
    free(root);
    bd_copy_head heads[BD_COPY_HEADS];
    bd_dbheader mine;
    int n = drive_heads(cat, media_id, heads), use = 0, foreign = 0, look = 0;
    if (n && bd_line_now(cat, &mine) == 0) {
        /* One whose save this database does not hold is what there is to
         * tell, also once this one has a copy of its own there: what the
         * other knows is nowhere else. */
        for (int i = 0; i < n && !foreign; i++) {
            if (bd_line_holds(cat, &heads[i].h) || (!origin && i)) continue;
            /* It may be another's and yet know nothing that is not here. */
            bd_copy_lacks lacks;
            bd_status r = origin ? bd_catalog_copy_lacks(cat, heads[i].path, &lacks) : BD_OK;
            if (origin && r == BD_OK && !lacks.anything) {
                int64_t before = cat->changes;
                /* It may be from before a backup that was cut off, and the
                 * drive have files of that which are not listed here. */
                if (!cat->reading && !cat->read_only && bd_line_note_held(cat, &heads[i].h) == 0) {
                    bd_catalog_noted(cat, before);
                    bd_unlisted_due_set(cat, media_id, 1);
                    look = 1;
                }
                continue;
            }
            foreign = 1;
            use = i;
            out->newer = bd_dbh_order(&heads[i].h, &mine) == BD_DBH_NEWER;
            out->other_copy = origin && !out->newer;
        }
    }
    if (look && !foreign) bd_unlisted_look(cat, media_id, NULL, NULL);
    /* All of it is held, and beside it on the drive are files that a backup
     * read again: how they stand to the files here is told by taking it in. */
    if (n && origin && !foreign && bd_unlisted_apart(cat, media_id)) foreign = out->other_copy = out->reread = 1;
    if (n) {
        out->path = heads[use].path;
        heads[use].path = NULL;
        out->revision = (int64_t)heads[use].h.number;
        out->written_ms = heads[use].file_ms;
    }
    bd_copy_heads_free(heads, n);
    return BD_OK;
}

typedef struct { bd_catalog *cat; int64_t after_ms; sqlite3_stmt *held; int found; } unread_copies;

/* A copy that does not read, newer than the last one put there from here, and
 * none of those that this database holds: by its name, all it has left. */
static int unread_cb(void *ctx, const bd_catalog_copy_info *info)
{
    unread_copies *u = ctx;
    bd_dbheader h;
    char line[17];
    if (u->found || info->saved_ms <= u->after_ms) return u->found;
    if (!bd_catalog_copy_is_damaged(u->cat, info->revision, info->saved_ms)) {
        int d = bd_dbh_read(info->path, &h);
        if (d != BD_DBH_DAMAGED && d != BD_DBH_NOT_OURS) return 0;
    }
    const char *name = info->path + strlen(info->path);
    while (name > info->path && name[-1] != '/' && name[-1] != '\\') name--;
    int64_t number = bd_copy_name(name, line, sizeof(line));
    sqlite3_reset(u->held);
    sqlite3_bind_int64(u->held, 1, number);
    sqlite3_bind_text(u->held, 2, line, -1, SQLITE_STATIC);
    u->found = sqlite3_step(u->held) != SQLITE_ROW;
    return u->found;
}

int bd_drive_copies_not_held(bd_catalog *cat, const char *dir, bd_copy_head *heads, int *unread)
{
    damaged_list d = {""};
    bd_setting_get(cat, "damaged_db_copies", d.list, sizeof(d.list));
    memset(heads, 0, BD_COPY_HEADS * sizeof(*heads));
    int n = bd_copy_heads(dir, skip_damaged, &d, heads, BD_COPY_HEADS), m = 0;
    unread_copies u = {cat, 0, NULL, 0};
    for (int i = 0; i < n; i++) {
        /* What was saved after an unread one knows of it, most likely. */
        if (heads[i].file_ms > u.after_ms) u.after_ms = heads[i].file_ms;
        if (bd_line_holds(cat, &heads[i].h)) {
            free(heads[i].path);
            continue;
        }
        heads[m++] = heads[i];
    }
    for (int i = m; i < n; i++) heads[i].path = NULL;
    *unread = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM saves WHERE number=?1 AND substr(line_id,1,length(?2))=?2", -1, &u.held, NULL) == SQLITE_OK) {
        bd_find_catalog_revisions(dir, unread_cb, &u);
        sqlite3_finalize(u.held);
        if (u.found) *unread = 2; /* BD_SAYS_DAMAGED */
    }
    return m;
}

int bd_media_copy_apart(bd_catalog *cat, int64_t media_id)
{
    bd_copy_head heads[BD_COPY_HEADS];
    char *dir = copies_dir(cat, media_id);
    int unread = 0, n = dir ? bd_drive_copies_not_held(cat, dir, heads, &unread) : 0;
    free(dir);
    bd_copy_heads_free(heads, n);
    return n || unread;
}

int bd_media_copy_not_held(bd_catalog *cat, int64_t media_id)
{
    bd_copy_head heads[BD_COPY_HEADS];
    int n = drive_heads(cat, media_id, heads), other = 0;
    for (int i = 0; i < n && !other; i++) other = !bd_line_holds(cat, &heads[i].h);
    bd_copy_heads_free(heads, n);
    return other;
}

bd_status bd_media_catalog_compare(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out)
{
    return catalog_compare(cat, media_id, out, 1);
}

bd_status bd_media_catalog_newest(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out)
{
    return catalog_compare(cat, media_id, out, 0);
}

/* Before a copy is put on the drive: when one of this line is there that this
 * database does not hold, two files go on in it, and this one goes on as a
 * line of its own. */
static void part_from(bd_catalog *cat, int64_t media_id)
{
    bd_copy_head heads[BD_COPY_HEADS];
    bd_dbheader mine;
    put_there p;
    if (bd_line_now(cat, &mine) != 0) return;
    put_read(cat, media_id, &p);
    int n = drive_heads(cat, media_id, heads);
    int64_t theirs = 0;
    for (int i = 0; i < n; i++)
        if (memcmp(heads[i].h.line_id, mine.line_id, 16) == 0 && !bd_line_holds(cat, &heads[i].h)) theirs = (int64_t)heads[i].h.number;
    bd_copy_heads_free(heads, n);
    /* The name that this one's copy would get, on a drive with copies of so
     * many lines that not all were looked into. */
    char tag[9], name[64], *dir = copies_dir(cat, media_id);
    bd_line_tag(cat, tag);
    snprintf(name, sizeof(name), "catalog-r%08lld-%s.brodalf", (long long)mine.number, tag);
    char *path = dir ? bd_path_join(dir, name) : NULL;
    bd_dbheader is;
    if (path && bd_dbh_read(path, &is) == BD_DBH_OK && !bd_line_holds(cat, &is)) theirs = (int64_t)mine.number;
    free(path);
    free(dir);
    if (!theirs) return;
    /* What the two are sure to share ends before the first number there that
     * is not from here. */
    int64_t shared = theirs > (int64_t)mine.number ? (int64_t)mine.number : theirs - 1;
    if (shared > p.revision && p.revision > 0) shared = p.revision;
    int64_t before = cat->changes;
    if (bd_line_new(cat, shared, "used apart") != 0) return;
    bd_catalog_noted(cat, before);
    sqlite3_stmt *q;
    bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS copy_clash(media_id INTEGER PRIMARY KEY, revision INTEGER NOT NULL);");
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.copy_clash(media_id, revision) VALUES(?,?)", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, theirs);
    sqlite3_step(q);
    sqlite3_finalize(q);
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

/* ---- Which passphrase and recovery key open a drive's copy -------------- */

/* The key as the open database holds it, wrapped by the passphrase or the
 * recovery key of now; 0 none. */
static int block_now(bd_catalog *cat, int recovery, uint8_t block[BD_KEY_BLOCK])
{
    return (recovery ? bd_catalog_recovery_block(cat, block) : bd_catalog_key_block(cat, block)) == 0;
}

/* The copy put on the drive last: 1 with whether it is sealed and the mark of
 * its key ("" none), from the drive when it is plugged in, else as recorded;
 * 0 none is known. */
static int last_copy(bd_catalog *cat, int64_t media_id, int recovery, char mark[17], int *sealed)
{
    static const uint8_t none[BD_KEY_BLOCK];
    bd_copy_head heads[BD_COPY_HEADS];
    int n = drive_heads(cat, media_id, heads);
    if (n) {
        const bd_dbheader *h = &heads[0].h;
        *sealed = (h->flags & BD_DBH_ENCRYPTED) != 0;
        bd_key_mark(!recovery ? h->key_block : h->flags & BD_DBH_HAS_RECOVERY ? h->recovery_block : none, mark);
        bd_copy_heads_free(heads, n);
        return 1;
    }
    put_there p;
    put_read(cat, media_id, &p);
    snprintf(mark, 17, "%s", recovery ? p.recovery8 : p.key8);
    *sealed = p.sealed;
    return p.revision > 0;
}

int bd_media_copy_has_key(bd_catalog *cat, int64_t media_id, int recovery)
{
    uint8_t now[BD_KEY_BLOCK];
    char mark[17], mine[17];
    int sealed;
    if (!last_copy(cat, media_id, recovery, mark, &sealed)) return -1;
    if (!block_now(cat, recovery, now)) return 1;
    bd_key_mark(now, mine);
    return strcmp(mark, mine) == 0;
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
    uint8_t now[BD_KEY_BLOCK];
    char mark[17], mine[17];
    int sealed;
    if (!block_now(cat, recovery, now) || !last_copy(cat, media_id, recovery, mark, &sealed)) return 0;
    bd_key_mark(now, mine);
    if (strcmp(mark, mine) == 0) return 0;
    if (sealed) return 1;
    /* One in plain opens without either, but the key in it, locked by the
     * passphrase of its time, is what opens the encrypted copies there. */
    return mark[0] && has_encrypted_copies(cat, media_id);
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
    if (bd_commit(cat) != 0) bd_exec(cat, "ROLLBACK");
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

void bd_media_note_cut_backup(bd_catalog *cat, int64_t media_id)
{
    put_there p;
    put_read(cat, media_id, &p);
    if (p.revision > 0 && bd_media_has_lists(cat, media_id)) keep_list_missing(cat, media_id, p.revision);
}

void bd_media_note_cut_copies(bd_catalog *cat)
{
    bd_job_cut j;
    int64_t rev = bd_catalog_revision(cat);
    for (int i = 0; cat && cat->db && bd_catalog_job_cut_at(cat, i, &j); i++) {
        /* The copy put there before its first file has no list beside it. */
        if (strcmp(j.kind, "backup") == 0 && j.media_id > 0) bd_media_note_cut_backup(cat, j.media_id);
        if (strcmp(j.kind, "database copy") != 0 || j.media_id <= 0 || rev <= 0) continue;
        put_there p;
        put_read(cat, j.media_id, &p);
        if (strncmp(j.detail, "list ", 5) == 0) {
            /* The copy got its name on the drive; its list did not. A copy put
             * there later, with its list, leaves nothing to note. */
            int64_t cut_rev = atoll(j.detail + 5);
            if (cut_rev <= 0 || cut_rev > rev || p.revision > cut_rev) continue;
            keep_list_missing(cat, j.media_id, cut_rev);
            continue;
        }
        /* The copy itself was cut: what the drive holds is an older one, as
         * when its copy fails. */
        if (p.revision >= rev || p.failed) continue;
        put_note(cat, "UPDATE media_catalog SET failed_revision=?2, failed_ms=?3 WHERE media_id=?1", j.media_id, rev,
                 j.started_ms > 0 ? j.started_ms : bd_now_ms(), NULL);
    }
}

/* ---- What BRODALF's own files take on a drive -------------------------- */

typedef struct {
    bd_media_own *o;
    char now[17]; /* the mark of the key as it is wrapped now; "" none */
} own_ctx;

static int own_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    own_ctx *c = ctx;
    bd_stat_t st;
    if (bd_stat(info->path, &st) != 0 || !st.is_file) return 0;
    if (c->o->db_copies == 0) c->o->db_newest_bytes = st.size; /* newest first */
    c->o->db_copies++;
    c->o->db_bytes += st.size;
    uint8_t block[BD_KEY_BLOCK];
    int sealed = 0, has = bd_catalog_copy_block(info->path, 0, block, &sealed);
    if (has < 0) return 0;
    if (!sealed) c->o->db_plain++;
    /* A copy from before the last change holds the key wrapped by an
     * earlier passphrase, sealed or not: one that is not encrypted gives
     * it as readily (full pass 0.23.0, U34). */
    char mark[17];
    bd_key_mark(block, mark);
    if (c->now[0] && mark[0] && strcmp(mark, c->now) != 0) c->o->db_old_key++;
    return 0;
}

static int own_other_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    if (st->is_dir) return BD_WALK_SKIP;
    if (!strchr(rel, '/') && !strchr(rel, '\\')) {
        if (bd_copy_name(rel, NULL, 0) < 0) *(int64_t *)ctx += st->size;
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
    own_ctx c = {o, ""};
    uint8_t now[BD_KEY_BLOCK];
    if (block_now(cat, 0, now)) bd_key_mark(now, c.now);
    if (dir) {
        bd_find_catalog_revisions(dir, own_copy_cb, &c);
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
    int64_t before = cat->changes;
    if (sqlite3_prepare_v2(cat->db,
                           "UPDATE media_catalog SET own_db_copies=?, own_db_bytes=?, own_db_newest=?, own_db_plain=?,"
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
    bd_catalog_noted(cat, before);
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
                           "SELECT own_db_copies, own_db_bytes, own_db_newest, own_db_plain, own_db_old_key, own_other_bytes, own_ms"
                           " FROM media_catalog WHERE media_id=? AND own_ms IS NOT NULL",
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
        /* The passphrase changed since the last copy went there: every one
         * that holds the key has it wrapped by an earlier one (U34). */
        put_there p;
        uint8_t now[BD_KEY_BLOCK];
        char mine[17];
        put_read(cat, media_id, &p);
        if (p.key8[0] && block_now(cat, 0, now)) {
            bd_key_mark(now, mine);
            if (strcmp(mine, p.key8) != 0) out->db_old_key = out->db_copies;
        }
    }
    sqlite3_finalize(q);
    return BD_OK;
}

static char *id_file(bd_catalog *cat, const char *root)
{
    char *dir = bd_media_catalog_dir(cat, root), *p = dir ? bd_path_join(dir, BD_MEDIA_FILE) : NULL;
    free(dir);
    return p;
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
    if (!label || !*label || !(path = id_file(cat, root)) || bd_media_file_read(path, &mf) != 0 ||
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

/* ---- Putting a copy on the drives ---------------------------------------- */

enum { AT_ONCE = 32 };

/* One drive's copy while it is made. */
typedef struct {
    int64_t media_id;
    bd_store *store;
    int sealed, done; /* done: with it, well or not */
    int found; /* it was there: an earlier run put it there */
    char rel[64], tmp[96];
    char *staged;
    FILE *f;
    bd_status s;
    int why; /* what the drive's disk refused: ENOSPC, EROFS, ...; 0 something else */
    char err[sizeof(((bd_catalog *)0)->err)];
} putting;

static void put_fails(bd_catalog *cat, putting *p, bd_status s)
{
    p->s = s;
    p->why = cat->fail_errno;
    p->done = 1;
    snprintf(p->err, sizeof(p->err), "%s", cat->err);
    if (p->f) fclose(p->f);
    p->f = NULL;
}

/* The same, of what the drive's store said, with errno as it left it. */
static void put_fails_store(bd_catalog *cat, putting *p, int e)
{
    put_fails(cat, p, bd_fail(cat, BD_ERR_IO, "cannot copy the database: %s", p->store->err));
    p->why = bd_io_on_disk(e) ? e : 0;
}

/* The name on the drive, and a temp name beside it to write to. */
static void put_begin(bd_catalog *cat, putting *p, const bd_dbheader *h)
{
    char tag[37];
    p->store = bd_store_open(cat, p->media_id);
    if (!p->store) {
        put_fails(cat, p, BD_ERR_NOT_FOUND);
        return;
    }
    bd_id_text(h->line_id, tag);
    snprintf(p->rel, sizeof(p->rel), "catalog-r%08lld-%.8s.brodalf", (long long)h->number, tag);
    bd_remote_stat st;
    int there = p->store->ops->stat(p->store, p->rel, &st);
    if (there == 0) {
        /* This very save is there already (a cut before it was noted). One
         * that does not read, or is another save under that number, is left,
         * and the caller tries a new number. */
        char *dir = copies_dir(cat, p->media_id), *path = dir ? bd_path_join(dir, p->rel) : NULL;
        bd_dbheader is;
        if (path && bd_dbh_read(path, &is) == BD_DBH_OK && memcmp(is.save_id, h->save_id, 16) == 0 && bd_catalog_copy_readable(cat, path) == BD_OK) p->done = p->found = 1;
        else put_fails(cat, p, bd_fail(cat, BD_ERR_FORMAT, "the copy of the database on the drive did not read back right (number %lld)", (long long)h->number));
        free(path);
        free(dir);
        return;
    }
    snprintf(p->tmp, sizeof(p->tmp), "%s" BD_TMP_MARKER, p->rel);
    errno = 0;
    p->staged = there < 0 ? NULL : p->store->ops->staging_path(p->store, p->tmp);
    int refused = p->staged ? 0 : errno;
    /* On a drive that needs a check (bd_needs_check) a temp file left there
     * stays as it is: the copy is written under the next free temp name. */
    int check = bd_media_needs_check(cat, p->media_id) == 1;
    for (int n = 1; check && p->staged && n < 100; n++) {
        bd_stat_t sst;
        if (bd_stat_ex(p->staged, &sst) == 1) break;
        free(p->staged);
        snprintf(p->tmp, sizeof(p->tmp), "%s.%d" BD_TMP_MARKER, p->rel, n);
        p->staged = p->store->ops->staging_path(p->store, p->tmp);
    }
    if (!p->staged) {
        put_fails_store(cat, p, refused);
        return;
    }
    p->f = check ? bd_fopen_new(p->staged) : bd_fopen(p->staged, "wb");
    if (!p->f) {
        int e = errno;
        put_fails(cat, p, bd_fail_io(cat, BD_ERR_IO, e, "cannot write %s", p->staged));
        free(p->staged); /* not this copy's */
        p->staged = NULL;
    }
}

typedef struct {
    bd_catalog *cat;
    putting *p;
    int n, sealed;
} pack_to;

/* A drive that does not take it is left out; the others go on. */
static int pack_write(void *ctx, const void *data, size_t len)
{
    pack_to *t = ctx;
    int left = 0;
    for (int i = 0; i < t->n; i++) {
        putting *p = &t->p[i];
        if (p->done || p->sealed != t->sealed) continue;
        if (fwrite(data, 1, len, p->f) == len) left = 1;
        else {
            int e = errno;
            put_fails(t->cat, p, bd_fail_io(t->cat, BD_ERR_IO, e, "cannot write %s", p->staged));
        }
    }
    return !left;
}

static void put_end(bd_catalog *cat, putting *p)
{
    bd_remote_stat st;
    if (p->f) {
        int e = bd_fsync(p->f) != 0 ? (errno ? errno : EIO) : 0;
        if (fclose(p->f) != 0 && !e) e = errno ? errno : EIO;
        p->f = NULL;
        if (e) put_fails(cat, p, bd_fail_io(cat, BD_ERR_IO, e, "cannot flush %s to disk", p->staged));
    }
    errno = 0;
    if (!p->done && p->store->ops->upload(p->store, p->staged, p->tmp, &st) != 0) put_fails_store(cat, p, errno);
    errno = 0;
    if (!p->done && p->store->ops->move(p->store, p->tmp, p->rel, 0) != 0) put_fails_store(cat, p, errno);
    if (p->done && p->s != BD_OK && p->staged) {
        p->store->ops->remove(p->store, p->tmp);
        bd_remove(p->staged);
    }
    if (p->done) return;
    /* Read it back as Recover would. */
    char *dir = copies_dir(cat, p->media_id), *path = dir ? bd_path_join(dir, p->rel) : NULL;
    if (path && bd_test_spoil_catalog_copy) bd_test_spoil_catalog_copy(path);
    bd_status r = path ? bd_catalog_copy_readable(cat, path) : BD_ERR_NOT_FOUND;
    if (r == BD_ERR_FORMAT || r == BD_ERR_NOT_FOUND || r == BD_ERR_IO)
        put_fails(cat, p, bd_fail(cat, BD_ERR_FORMAT, "the copy of the database on the drive did not read back right (%s)", p->rel));
    free(path);
    free(dir);
    p->done = 1;
}

typedef struct { bd_catalog *cat; bd_status s; char why[400]; } sound_ctx;
static void sound_run(void *ctx)
{
    sound_ctx *c = ctx;
    c->s = bd_catalog_check_sound(c->cat);
    if (c->s != BD_OK) snprintf(c->why, sizeof(c->why), "%.399s", c->cat->err);
}

/* The drive's free space as it is once its copy and BRODALF's program are
 * there, so that the figure in the copy is not too high by them (critique
 * 0.26.0, 79). A packed copy is about a quarter of the database. */
static void space_ahead(bd_catalog *cat, int64_t media_id)
{
    char *root = bd_connected_root(cat, media_id);
    char *top = root ? bd_path_join(root, BD_MEDIA_DIR) : NULL;
    int64_t own = cat->app_no_room ? 0 : bd_app_bytes_to_come(top), before = cat->changes;
    own += (int64_t)bd_pf_header(cat->pf)->n_pages * 1024;
    free(top);
    free(root);
    bd_media_space_again(cat, media_id, own);
    bd_catalog_noted(cat, before);
}

/* The database as it is, counted, into p[0..n): packed once (twice when some
 * of the drives are encrypted and the database file is not). */
static void put_all(bd_catalog *cat, putting *p, int n)
{
    bd_pf_report rep;
    bd_status s = bd_catalog_save(cat);
    cat->copy_not_saved = s != BD_OK;
    for (int i = 0; i < n && s == BD_OK; i++) {
        part_from(cat, p[i].media_id);
        space_ahead(cat, p[i].media_id);
    }
    /* Known before one is written, so that it is known as this database's
     * own whatever is cut from here on; the freeze puts it on the disk. */
    if (s == BD_OK) {
        int64_t before = cat->changes;
        if (bd_line_note_save(cat) != 0) s = bd_fail_db(cat, "note the copy of the database");
        bd_catalog_noted(cat, before);
    }
    if (s == BD_OK && bd_pf_freeze(cat->pf, &rep) != BD_PF_OK) {
        s = bd_db_trouble(cat, "read the database") ? BD_ERR_DB : bd_fail(cat, BD_ERR_IO, "the database cannot be written: %s", rep.text);
        cat->copy_not_saved = 1;
    }
    if (s != BD_OK) {
        for (int i = 0; i < n; i++) put_fails(cat, &p[i], s);
        return;
    }
    const bd_dbheader *h = bd_pf_header(cat->pf);
    int file_sealed = (h->flags & BD_DBH_ENCRYPTED) != 0, any = 0;
    for (int i = 0; i < n; i++) {
        p[i].sealed = file_sealed || bd_media_encrypted(cat, p[i].media_id);
        if (p[i].sealed && !file_sealed && !cat->have_key)
            put_fails(cat, &p[i], bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to put a copy of the database on an encrypted drive"));
        else put_begin(cat, &p[i], h);
        any |= !p[i].done;
    }
    if (any) {
        /* A database damaged inside is not put on a drive: the copies there
         * stay the last good ones, to recover from. */
        sound_ctx sound = {cat, BD_OK, ""};
        bd_thread *t = bd_thread_start(sound_run, &sound);
        int rc = BD_PF_OK;
        for (int sealed = 0; sealed < 2 && rc == BD_PF_OK; sealed++) {
            pack_to to = {cat, p, n, sealed};
            int some = 0;
            for (int i = 0; i < n; i++) some |= !p[i].done && p[i].sealed == sealed;
            if (!some) continue;
            rc = bd_pf_pack(cat->pf, sealed && !file_sealed ? cat->key : NULL, COPY_LEVEL, 0, pack_write, &to, &rep);
            some = 0;
            for (int i = 0; i < n; i++) some |= !p[i].done && p[i].sealed == sealed;
            if (rc == BD_PF_IO && !some) rc = BD_PF_OK; /* no drive took it: each said why */
        }
        if (t) bd_thread_join(t);
        else sound_run(&sound);
        if (bd_fail_away(cat)) { /* its disk went: no word on the database itself */
            s = BD_ERR_DB;
            for (int i = 0; i < n; i++)
                if (!p[i].done) put_fails(cat, &p[i], s);
        } else if (rc != BD_PF_OK && rc != BD_PF_DAMAGED && sound.s == BD_OK) {
            s = bd_fail(cat, rc == BD_PF_NOMEM ? BD_ERR_NOMEM : BD_ERR_IO, "the copy of the database could not be made: %s", rep.text);
            for (int i = 0; i < n; i++)
                if (!p[i].done) put_fails(cat, &p[i], s);
        } else if (rc != BD_PF_OK || sound.s != BD_OK) {
            char why[sizeof(cat->err)];
            snprintf(why, sizeof(why), "%s", sound.s != BD_OK ? sound.why : rep.text);
            s = bd_fail(cat, BD_ERR_FORMAT,
                        "the database on this PC is damaged, so it was not copied to the drive: the copies already there stay as "
                        "they are. Recover the database from the newest copy on a drive (%s)",
                        why);
            for (int i = 0; i < n; i++)
                if (!p[i].done) put_fails(cat, &p[i], s);
        }
    }
    bd_pf_thaw(cat->pf);
    for (int i = 0; i < n; i++)
        if (p[i].store) put_end(cat, &p[i]);
}

/* What became of the last copies, for bd_catalog_copy_to_media, which does
 * the rest for each drive: for the save they are of. */
struct bd_put_result {
    int64_t media_id;
    char save_id[37], name[64];
    bd_status s;
    int why;
    char err[sizeof(((bd_catalog *)0)->err)];
};

static struct bd_put_result *result_of(bd_catalog *cat, int64_t media_id)
{
    char id[37];
    bd_catalog_save_id(cat, id, sizeof(id));
    for (int i = 0; i < cat->n_put; i++)
        if (cat->put[i].media_id == media_id && strcmp(cat->put[i].save_id, id) == 0) return &cat->put[i];
    return NULL;
}

/* ---- Before the first file ------------------------------------------------ */

/* A copy put on a drive before the first file of the backup that runs. */
struct bd_first_copy {
    int64_t media_id, bytes;
    char save_id[37], name[64];
};

/* Once the copy from the end is there, flushed and read back, the one from
 * the start tells nothing more: it is this run's own scratch, and goes, or
 * each backup would leave two. Only the very file this run put there. */
static void first_drop(bd_catalog *cat, int64_t media_id)
{
    for (int i = 0; i < cat->n_first; i++) {
        struct bd_first_copy *c = &cat->first[i];
        if (c->media_id != media_id) continue;
        char *dir = copies_dir(cat, media_id), *path = dir ? bd_path_join(dir, c->name) : NULL, id[37];
        bd_dbheader h;
        if (path && bd_dbh_read(path, &h) == BD_DBH_OK) {
            bd_id_text(h.save_id, id);
            if (strcmp(id, c->save_id) == 0) bd_remove_left(path);
        }
        free(path);
        free(dir);
        c->media_id = 0;
    }
}

int64_t bd_first_copy_bytes(bd_catalog *cat, int64_t media_id)
{
    int64_t n = 0;
    for (int i = 0; i < cat->n_first; i++)
        if (cat->first[i].media_id == media_id) n += cat->first[i].bytes;
    return n;
}

void bd_first_copies_free(bd_catalog *cat)
{
    free(cat->first);
    cat->first = NULL;
    cat->n_first = 0;
}

/* Of the files to be copied (temp.bk_order), is there one for the drive, and
 * one that the copy there, which knows what jobs up to known found, does
 * not know? -1 an error. */
static int to_copy(bd_catalog *cat, int64_t media_id, int64_t known)
{
    sqlite3_stmt *q;
    int any = -1;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT EXISTS(SELECT 1 FROM temp.bk_order o CROSS JOIN nodes n ON n.id=o.node_id CROSS JOIN versions v ON v.id=n.current_version_id"
                           " WHERE (n.since>?2 OR v.first_job>?2) AND ((SELECT secondary FROM media WHERE id=?1)=0 OR " BD_SQL_MARKED("stars", "n") ")"
                           " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=?1 AND c.state='ok'))",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, known);
    if (sqlite3_step(q) == SQLITE_ROW) any = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return any;
}

/* The copy this line of the database put on the drive last is there, sealed
 * as one would be now. Not where the database was used apart, or may have
 * been: the other one tells by a new copy there that it was backed up to. */
static int own_copy_there(bd_catalog *cat, int64_t media_id, const put_there *p)
{
    uint8_t now[BD_KEY_BLOCK];
    char mine[17] = "", rec[17] = "";
    if (p->revision <= 0 || p->failed || p->sealed != (bd_catalog_file_encrypted(cat) || bd_media_encrypted(cat, media_id))) return 0;
    if (block_now(cat, 0, now)) bd_key_mark(now, mine);
    if (block_now(cat, 1, now)) bd_key_mark(now, rec);
    if (strcmp(mine, p->key8) != 0 || strcmp(rec, p->recovery8) != 0) return 0;
    sqlite3_stmt *q;
    int alone = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*)=1 FROM lines", -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW) alone = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    if (!alone) return 0;
    bd_copy_head heads[BD_COPY_HEADS];
    bd_dbheader line;
    int n = bd_line_now(cat, &line) == 0 ? drive_heads(cat, media_id, heads) : 0, there = 0, others = 0;
    for (int i = 0; i < n; i++) {
        char id[37];
        bd_id_text(heads[i].h.save_id, id);
        others |= memcmp(heads[i].h.line_id, line.line_id, 16) != 0;
        there |= strcmp(id, p->save_id) == 0;
    }
    if (n) bd_copy_heads_free(heads, n);
    return there && !others;
}

int bd_catalog_copy_first(bd_catalog *cat, const int64_t *media_ids, int n, int64_t before_job, bd_first_put *out)
{
    putting *p = calloc(n > 0 ? (size_t)n : 1, sizeof(*p));
    int m = 0, at[AT_ONCE], put = 0;
    for (int i = 0; i < n; i++) memset(&out[i], 0, sizeof(out[i]));
    if (!p) return 0;
    for (int i = 0; i < n && m < AT_ONCE; i++) {
        put_there is;
        put_read(cat, media_ids[i], &is);
        if (to_copy(cat, media_ids[i], 0) == 0) continue;
        /* (Beside it may be a list of what a backup cut off read again: that a
         * scan saw those files since, and found nothing new to copy, is to be
         * known there, or that list has the last word (unlisted.c).) */
        char *dir = copies_dir(cat, media_ids[i]);
        int listed = dir && bd_rereads_there(dir);
        free(dir);
        if (is.known_job > 0 && !listed && own_copy_there(cat, media_ids[i], &is) && to_copy(cat, media_ids[i], is.known_job) == 0) continue;
        at[m] = i;
        p[m++].media_id = media_ids[i];
    }
    if (m) {
        for (int i = 0; i < m; i++) bd_jobs_running_add(cat, -p[i].media_id, "database copy", p[i].media_id, NULL, bd_now_ms());
        put_all(cat, p, m);
        cat->first = calloc((size_t)m, sizeof(*cat->first));
        for (int i = 0; i < m; i++) {
            bd_first_put *o = &out[at[i]];
            char *dir = copies_dir(cat, p[i].media_id), *path = dir ? bd_path_join(dir, p[i].rel) : NULL;
            bd_dbheader h;
            bd_stat_t st;
            o->tried = 1;
            o->s = p[i].s;
            o->why = p[i].why;
            snprintf(o->err, sizeof(o->err), "%s", p[i].err);
            if (p[i].s == BD_OK && path && bd_dbh_read(path, &h) == BD_DBH_OK && bd_stat(path, &st) == 0) {
                /* What the backup itself finds changed from here on it does
                 * not know. */
                put_done(cat, p[i].media_id, &h, bd_now_ms(), before_job);
                o->bytes = st.size;
                if (cat->first && !p[i].found) {
                    struct bd_first_copy *c = &cat->first[cat->n_first++];
                    c->media_id = p[i].media_id;
                    c->bytes = st.size;
                    bd_id_text(h.save_id, c->save_id);
                    snprintf(c->name, sizeof(c->name), "%s", p[i].rel);
                }
                put++;
            } else if (!cat->copy_not_saved) {
                put_note(cat, "UPDATE media_catalog SET failed_revision=?2, failed_ms=?3 WHERE media_id=?1", p[i].media_id, bd_catalog_revision(cat), bd_now_ms(), NULL);
            }
            bd_jobs_running_remove(cat, -p[i].media_id);
            free(path);
            free(dir);
            free(p[i].staged);
            if (p[i].store) bd_store_close(p[i].store);
        }
    }
    free(p);
    return put;
}

int64_t bd_media_copy_misses(bd_catalog *cat, int64_t media_id)
{
    put_there p;
    put_read(cat, media_id, &p);
    if (p.revision <= 0) return -1;
    sqlite3_stmt *q;
    int64_t n = 0;
    if (p.known_job <= 0 ||
        sqlite3_prepare_v2(cat->db,
                           "SELECT CASE WHEN ?2>=COALESCE((SELECT MAX(id) FROM jobs WHERE changed<>0),0) THEN 0 ELSE (SELECT COUNT(*) FROM copies c CROSS JOIN versions v ON v.id=c.version_id"
                           " WHERE c.media_id=?1 AND c.state='ok' AND c.job>=?2 AND v.first_job>?2) END",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, p.known_job);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

void bd_put_results_free(bd_catalog *cat)
{
    free(cat->put);
    cat->put = NULL;
    cat->n_put = 0;
}

/* The copy put there last is of this very save, and is there. */
static int up_to_date(bd_catalog *cat, int64_t media_id)
{
    put_there p;
    char id[37];
    put_read(cat, media_id, &p);
    if (bd_catalog_unsaved(cat) || !bd_catalog_save_id(cat, id, sizeof(id)) || strcmp(id, p.save_id) != 0 || p.failed || p.list_missing)
        return 0;
    if (p.sealed != (bd_catalog_file_encrypted(cat) || bd_media_encrypted(cat, media_id))) return 0;
    uint8_t now[BD_KEY_BLOCK];
    char mine[17] = "", rec[17] = "";
    if (block_now(cat, 0, now)) bd_key_mark(now, mine);
    if (block_now(cat, 1, now)) bd_key_mark(now, rec);
    if (strcmp(mine, p.key8) != 0 || strcmp(rec, p.recovery8) != 0) return 0;
    bd_copy_head heads[BD_COPY_HEADS];
    int n = drive_heads(cat, media_id, heads), there = 0;
    for (int i = 0; i < n; i++) {
        char theirs[37];
        bd_id_text(heads[i].h.save_id, theirs);
        there |= strcmp(theirs, id) == 0;
    }
    bd_copy_heads_free(heads, n);
    return there;
}

void bd_catalog_copy_ahead(bd_catalog *cat, const int64_t *media_ids, int n)
{
    bd_put_results_free(cat);
    putting *p = calloc(n > 0 ? (size_t)n : 1, sizeof(*p));
    if (!p) return;
    int m = 0;
    bd_catalog_save(cat);
    for (int i = 0; i < n && m < AT_ONCE; i++)
        if (!bd_media_hit(cat, media_ids[i]) && !up_to_date(cat, media_ids[i])) p[m++].media_id = media_ids[i];
    if (m) {
        /* A new save, so that the copies hold what was noted since the last
         * one too, and never two copies of one save. */
        for (int i = 0; i < m; i++) bd_jobs_running_add(cat, -p[i].media_id, "database copy", p[i].media_id, NULL, bd_now_ms());
        put_all(cat, p, m);
        cat->put = calloc((size_t)m, sizeof(*cat->put));
        for (int i = 0; i < m; i++) {
            if (cat->put) {
                struct bd_put_result *r = &cat->put[cat->n_put++];
                r->media_id = p[i].media_id;
                r->s = p[i].s;
                r->why = p[i].why;
                bd_catalog_save_id(cat, r->save_id, sizeof(r->save_id));
                snprintf(r->name, sizeof(r->name), "%s", p[i].rel);
                snprintf(r->err, sizeof(r->err), "%s", p[i].err);
            }
            free(p[i].staged);
            if (p[i].store) bd_store_close(p[i].store);
        }
    }
    free(p);
}

bd_status bd_catalog_copy_to_media(bd_catalog *cat, int64_t media_id)
{
    if (bd_media_hit(cat, media_id)) {
        char *label = bd_media_label_of(cat, media_id);
        bd_status hs = bd_fail(cat, BD_ERR_INVALID, "\"%s\" looks hit by ransomware, so the database was not copied to it", label ? label : "?");
        free(label);
        return hs;
    }
    /* A drive where nothing fits gets the database's copy, which the space
     * kept free on it is for, but not BRODALF's program: told before the
     * copy takes some of that space (critique 0.25.0, W12). */
    cat->app_no_room = app_no_room(cat, media_id);
    cat->copy_put = 0;
    struct bd_put_result *r = result_of(cat, media_id);
    if (!r) {
        bd_status sv = bd_catalog_save(cat);
        cat->copy_not_saved = sv != BD_OK;
        if (sv != BD_OK) return sv;
        /* Nothing changed since the copy there. */
        if (up_to_date(cat, media_id)) return BD_OK;
        bd_catalog_copy_ahead(cat, &media_id, 1);
        r = result_of(cat, media_id);
    }
    if (r && r->s == BD_ERR_FORMAT && bd_catalog_check_sound(cat) == BD_OK) {
        /* It did not read back right: once more, under the next number. The
         * bad copy stays (nothing on a drive is overwritten); Recover tries
         * an older one when the newest will not open. */
        bd_catalog_mark_changed(cat);
        if (bd_catalog_save(cat) == BD_OK) {
            bd_catalog_copy_ahead(cat, &media_id, 1);
            r = result_of(cat, media_id);
        }
    }
    bd_status s = r ? r->s : bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    char name[64] = "";
    if (r) {
        snprintf(name, sizeof(name), "%s", r->name);
        if (s != BD_OK) {
            bd_fail(cat, s, "%s", r->err);
            cat->fail_errno = r->why;
        }
        r->media_id = 0; /* taken */
    }
    int64_t mark = -media_id;
    cat->copy_put = s == BD_OK;
    if (s == BD_OK) {
        /* From here on a cut leaves only its list behind (critique 0.24.0,
         * U206). */
        char det[48];
        bd_dbheader h;
        snprintf(det, sizeof(det), "list %lld", (long long)bd_catalog_revision(cat));
        bd_jobs_running_detail(cat, mark, det);
        char *dir = copies_dir(cat, media_id), *path = dir ? bd_path_join(dir, name) : NULL;
        if (path && bd_dbh_read(path, &h) == BD_DBH_OK) put_done(cat, media_id, &h, bd_now_ms(), bd_last_job(cat));
        free(path);
        free(dir);
        /* Beside it, the plain list of where each file's newest copy is on
         * the drive (newest.c). Without it the newest list there is an
         * older one, which misses what this backup copied: a problem for
         * the drive, as a failed copy is, until a backup writes one. */
        bd_status ls = bd_newest_list_to_media(cat, media_id, name);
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
        if (ls == BD_OK && bd_checksum_list_to_media(cat, media_id, name) != BD_OK) bd_applog("%s", bd_catalog_error(cat));
        if (bd_app_to_media(cat, media_id) != BD_OK) bd_applog("%s", bd_catalog_error(cat));
        cat->app_no_room = 0;
        /* Its name now, in its ID file too (U74). */
        media_file_relabel(cat, media_id);
        memcpy(cat->err, keep, sizeof(keep));
        first_drop(cat, media_id);
        bd_rereads_tidy(cat, media_id);
    } else if (!cat->copy_not_saved) {
        put_note(cat, "UPDATE media_catalog SET failed_revision=?2, failed_ms=?3 WHERE media_id=?1", media_id, bd_catalog_revision(cat),
                 bd_now_ms(), NULL);
    }
    /* What BRODALF's own files now take there, kept with the record of
     * the copy, for when the drive is not plugged in. */
    note_own(cat, media_id);
    int64_t before = cat->changes;
    bd_media_space_again(cat, media_id, 0);
    bd_catalog_noted(cat, before);
    /* Done, whatever came of it: a copy that failed is noted and said. */
    bd_jobs_running_remove(cat, mark);
    return s;
}
