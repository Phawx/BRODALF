/* Backup to and restore from connected drives.
 *
 * On a drive, files live under BRODALF/<catalog uuid>/<root name>/<path>,
 * plain files in their folders, readable without BRODALF. Nothing on a
 * drive is ever overwritten, moved or deleted: a new version of a file
 * whose older version is already at that path goes alongside it, under
 * .versions/<root name>/<folder>/<name>.v<N><ext>. The one exception: a
 * copy a check found damaged is moved aside (renamed, never changed) to
 * .versions/.../<name>.damaged<ext>, so the good copy written again goes
 * back to its usual place, where anyone copying the drive by hand finds
 * it. Every copy is written
 * to a temp name, checked against the catalog hash, synced, and only then
 * given its name, so a failed write never leaves a file that looks good.
 *
 * On an encrypted drive each copy is sealed with the catalog's master key
 * and named <name>.bdenc; names stay readable. */
#include "disks.h"
#include "pagefile.h"
#include "crew.h"
#include "hashfast.h"
#include "store.h"
#include "walk.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Files a restore lists at a time, and copies found on a drive that wait
 * for one flush. */
#define BATCH 256
/* Copies are flushed to the drive, named and recorded in groups: of up to
 * so many files, about so much data, or what was copied in so long,
 * whichever comes first. A cut costs no more than one group's work, and
 * the next backup takes in what of it reached the drive. */
#define GROUP_FILES 4096
int bd_test_group_files = 0;
int bd_test_writers = 0, bd_test_readers = 0;
int bd_test_one_by_one = 0;
static int group_files(void)
{
    return bd_test_group_files > 0 ? bd_test_group_files : GROUP_FILES;
}
#define SYNC_BYTES (64 * 1024 * 1024)
#define GROUP_MS 5000
/* A file up to this size is read whole into memory ahead of its turn, and
 * its copy written from there, several at a time; a bigger one is copied on
 * its own, in blocks. */
#define SMALL_FILE (1024 * 1024)
/* What files read ahead, and copies not yet written, take at most. */
#define AHEAD_BYTES (48 * 1024 * 1024)

int64_t bd_test_free_bytes = -1;
int64_t bd_test_cluster_bytes = 0;
int bd_test_folders_free = 0;

const char *bd_test_fs_name = NULL;
int64_t bd_test_fat_limit = 0;

/* FAT32 holds files up to 4 GiB less one byte, as does the FAT before it
 * (Windows calls FAT12 and FAT16 "FAT"); exFAT has no such limit. */
#define FAT_MAX_FILE 4294967295LL

static int fs_is_fat(const char *fs)
{
    char up[8];
    size_t i = 0;
    for (; fs[i] && i < sizeof(up) - 1; i++) up[i] = (char)(fs[i] >= 'a' && fs[i] <= 'z' ? fs[i] - 'a' + 'A' : fs[i]);
    up[i] = '\0';
    return strncmp(up, "FAT", 3) == 0 || strcmp(up, "VFAT") == 0 || strcmp(up, "MSDOS") == 0;
}

/* The file system is read now when the drive is plugged in, else taken as
 * last seen (media_hardware, which Windows fills when it is plugged in). */
int64_t bd_drive_file_limit(bd_catalog *cat, int64_t media_id, const char *root)
{
    char fs[64] = "";
    if (bd_test_fs_name) {
        snprintf(fs, sizeof(fs), "%s", bd_test_fs_name);
    } else if (!root || bd_fs_name(root, fs, sizeof(fs)) != 0) {
        fs[0] = '\0';
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT filesystem FROM media_hardware WHERE media_id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, media_id);
            if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
                snprintf(fs, sizeof(fs), "%s", (const char *)sqlite3_column_text(q, 0));
            sqlite3_finalize(q);
        }
    }
    if (!fs_is_fat(fs)) return -1;
    return bd_test_fat_limit > 0 ? bd_test_fat_limit : FAT_MAX_FILE;
}

/* Whether copies on the drive at root can have holes: not on FAT32 or
 * exFAT, which have none, nor where that cannot be told. */
int bd_drive_keeps_holes(const char *root)
{
    if (bd_test_fs_name) {
        char up[16];
        size_t i = 0;
        for (; bd_test_fs_name[i] && i < sizeof(up) - 1; i++)
            up[i] = (char)(bd_test_fs_name[i] >= 'a' && bd_test_fs_name[i] <= 'z' ? bd_test_fs_name[i] - 'a' + 'A' : bd_test_fs_name[i]);
        up[i] = '\0';
        return !fs_is_fat(up) && strcmp(up, "EXFAT") != 0 && (!root || bd_fs_keeps_holes(root));
    }
    return root && bd_fs_keeps_holes(root);
}

typedef struct backup_item {
    int64_t node_id, node_size, node_mtime;
    int64_t parent_id;
    int64_t version_id, version_no, version_size;
    char *rel, *source_path, *source_name, *hash, *orig;
    char *read_from; /* a copy from a shadow copy to read instead of orig, or NULL */
    int starred, encrypt;
    int efs;            /* Windows encrypts it (EFS) */
    int64_t data_bytes; /* it has holes: the bytes that are data; -1 none */
    int held;           /* a drive of this backup has, or had, a copy of some version of it */
    /* Read ahead (read_ahead): */
    struct read_run *run; /* the run it is read in; NULL: not read ahead */
    void *data;           /* what was read */
    size_t got, mem;      /* its bytes; what it takes */
    int read_rc;          /* bd_read_small */
    bd_stat_t st;
    char read_hash[BD_HASH_HEX_LEN + 1];
    int uses;             /* copies being written from data */
    unsigned asked;       /* the drives it was wanted on (bits) */
} backup_item;

/* The folders a backup makes on a drive: each new one takes an allocation
 * unit of its own there, which many small files in many folders add up to
 * (critique 0.25.0, 26). known holds the ids of the folders that are there,
 * or made by now. */
typedef struct {
    int64_t media_id, unit; /* unit 0: not counted */
    int64_t *known;         /* open addressing, 0 empty */
    size_t n, cap;
    sqlite3_stmt *up, *there;
} drive_folders;

static size_t folder_slot(const drive_folders *f, int64_t id)
{
    size_t i = (size_t)(((uint64_t)id * 0x9E3779B97F4A7C15ull) >> 20) & (f->cap - 1);
    while (f->known[i] && f->known[i] != id) i = (i + 1) & (f->cap - 1);
    return i;
}

static int folder_known(const drive_folders *f, int64_t id)
{
    return f->cap && f->known[folder_slot(f, id)] == id;
}

static void folder_add(drive_folders *f, int64_t id)
{
    if (f->n * 2 >= f->cap) {
        drive_folders g = *f;
        g.cap = f->cap ? f->cap * 2 : 1024;
        if (!(g.known = calloc(g.cap, sizeof(*g.known)))) return;
        for (size_t i = 0; i < f->cap; i++)
            if (f->known[i]) g.known[folder_slot(&g, f->known[i])] = f->known[i];
        free(f->known);
        *f = g;
    }
    size_t i = folder_slot(f, id);
    if (!f->known[i]) {
        f->known[i] = id;
        f->n++;
    }
}

/* unit: the drive's allocation unit. Where names are hidden, copies go to
 * folders of their own, few and soon all there: not counted. */
static void folders_begin(bd_catalog *cat, drive_folders *f, int64_t media_id, int64_t unit)
{
    memset(f, 0, sizeof(*f));
    f->media_id = media_id;
    if (unit <= 1 || bd_test_folders_free || bd_media_hides_names(cat, media_id, NULL)) return;
    char *root = bd_connected_root(cat, media_id);
    char *dir = root ? bd_media_catalog_dir(cat, root) : NULL;
    int none = dir && !bd_fs_folders_take_room(dir);
    free(dir);
    free(root);
    if (none) return;
    /* there: in the written order (CROSS JOIN), the files in the folder and
     * their copies; else the planner walks every copy on the drive for each
     * new folder. */
    if (sqlite3_prepare_v2(cat->db, "SELECT p.id, p.parent_id FROM nodes n JOIN nodes p ON p.id=n.parent_id WHERE n.id=?1", -1, &f->up,
                           NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db,
                           "SELECT 1 FROM nodes p CROSS JOIN nodes n ON n.source_id=p.source_id AND n.parent_id=p.id"
                           " CROSS JOIN versions v ON v.node_id=n.id CROSS JOIN copies c ON c.version_id=v.id"
                           " WHERE p.id=?1 AND c.media_id=?2 AND c.state='ok' LIMIT 1",
                           -1, &f->there, NULL) != SQLITE_OK)
        return;
    f->unit = unit;
}

static void folders_end(drive_folders *f)
{
    sqlite3_finalize(f->up);
    sqlite3_finalize(f->there);
    free(f->known);
    memset(f, 0, sizeof(*f));
}

/* The room the new folders above a file's copy take on the drive; make:
 * they are there from now on. parent_id: the folder it is in, 0 not told. */
static int64_t folders_room(drive_folders *f, int64_t node_id, int64_t parent_id, int make)
{
    if (!f->unit || (parent_id && folder_known(f, parent_id))) return 0;
    int64_t room = 0, id = node_id;
    for (int depth = 0; id && depth < 4096; depth++) {
        sqlite3_reset(f->up);
        sqlite3_bind_int64(f->up, 1, id);
        if (sqlite3_step(f->up) != SQLITE_ROW) break;
        int64_t folder = sqlite3_column_int64(f->up, 0);
        sqlite3_reset(f->up);
        /* One that is there has those above it there too. */
        if (folder_known(f, folder)) break;
        sqlite3_reset(f->there);
        sqlite3_bind_int64(f->there, 1, folder);
        sqlite3_bind_int64(f->there, 2, f->media_id);
        int there = sqlite3_step(f->there) == SQLITE_ROW;
        sqlite3_reset(f->there);
        if (there || make) folder_add(f, folder);
        if (there) break;
        room += f->unit;
        id = folder;
    }
    return room;
}

/* "206 MB", as BRODALF says sizes everywhere (bd_size_text). */
static void room_text(int64_t n, char *out, size_t cap)
{
    bd_size_text(n, out, cap);
}

static void item_free(backup_item *it)
{
    if (!it) return;
    free(it->orig);
    free(it->read_from);
    free(it->rel);
    free(it->source_path);
    free(it->source_name);
    free(it->hash);
    free(it->data);
    free(it);
}

/* The plain path rel with tag before its extension and suffix after it. On a
 * drive with hidden names the name on the drive is made from it, so it is
 * never cut; else it is when it gets too long (bd_name_with). */
char *bd_copy_rel_with(int hide_names, const char *rel, const char *tag, const char *suffix)
{
    if (!hide_names) return bd_name_with(rel, tag, suffix);
    const char *base = bd_rel_basename(rel), *dot = tag[0] ? strrchr(base, '.') : NULL;
    if (!dot || dot == base) dot = base + strlen(base); /* ".bashrc" has no extension */
    return bd_sprintf("%.*s%s%s%s", (int)(dot - rel), rel, tag, dot, suffix);
}

/* The usual place of a copy of it on the drive (its plain path). */
static char *main_rel_path(const bd_store *store, const backup_item *it, int sealed)
{
    char *rel = bd_sprintf("%s/%s", it->source_name, it->rel);
    char *r = rel && sealed ? bd_copy_rel_with(store->hide_names, rel, "", BD_SEALED_SUFFIX) : NULL;
    if (!sealed) return rel;
    free(rel);
    return r;
}

/* "<dir>/<stem>.v<N><ext>" under .versions, or with a tag instead of vN.
 * A .bdenc suffix stays last: "a.txt.bdenc" becomes "a.v1.txt.bdenc". */
char *bd_copy_versions_rel(int hide_names, const char *dest_rel, const char *tag)
{
    size_t len = strlen(dest_rel), slen = strlen(BD_SEALED_SUFFIX);
    int sealed = len > slen && strcmp(dest_rel + len - slen, BD_SEALED_SUFFIX) == 0;
    char *plain = bd_sprintf(BD_VERSIONS_DIR "/%.*s", (int)(sealed ? len - slen : len), dest_rel);
    char *dotted = bd_sprintf(".%s", tag);
    char *r = plain && dotted ? bd_copy_rel_with(hide_names, plain, dotted, sealed ? BD_SEALED_SUFFIX : "") : NULL;
    free(plain);
    free(dotted);
    return r;
}

static int ensure_parent_dir(const char *path)
{
    char *p = bd_strdup(path);
    if (!p) return -1;
    char *slash = strrchr(p, '/');
    char *bslash = strrchr(p, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    int rc = 0;
    if (slash) { *slash = '\0'; rc = bd_mkdirs(p); }
    free(p);
    return rc;
}

/* The statements a backup runs for each file on each drive, prepared once
 * for the run instead of once for each use: preparing them was over a
 * third of a backup's work on many small files. sql_get gives one ready to
 * bind (prepared the first time; NULL if it cannot be), sql_done resets it
 * once used, so none is left running between uses, and sql_end finalizes
 * them when the backup ends. What they do, and the transactions they run
 * in, are as before. */
enum { SQL_CLAIMED, SQL_RECORD, SQL_BY_CASE, SQL_HELD, SQL_MISSING, SQL_AT_PATH, SQL_LEFT, SQL_OWN_BAD, SQL_COUNT };

static const char *const SQL_TEXT[SQL_COUNT] = {
    /* SQL_CLAIMED: path_claimed */
    "SELECT 1 FROM copies WHERE media_id=? AND path_on_media=?",
    /* SQL_RECORD: record_copy */
    "INSERT INTO copies(version_id, media_id, path_on_media, stored_size, stored_mtime_ns,"
    " written_ms, last_quick_check_ms, state, encrypted, last_full_check_ms, job) VALUES(?,?,?,?,?,?,?,'ok',?,?,bd_job())"
    " ON CONFLICT(version_id, media_id) DO UPDATE SET path_on_media=excluded.path_on_media,"
    " stored_size=excluded.stored_size, stored_mtime_ns=excluded.stored_mtime_ns,"
    " written_ms=excluded.written_ms, last_full_check_ms=excluded.last_full_check_ms,"
    " last_quick_check_ms=excluded.last_quick_check_ms, state='ok', encrypted=excluded.encrypted",
    /* SQL_BY_CASE: tracked_by_case */
    "SELECT c.path_on_media FROM copies c JOIN versions v ON v.id=c.version_id"
    " WHERE v.node_id=? AND c.media_id=?",
    /* SQL_HELD: adopt_alongside */
    "SELECT 1 FROM copies c JOIN versions v ON v.id=c.version_id"
    " WHERE v.node_id=? AND c.media_id=? AND c.version_id<>? LIMIT 1",
    /* SQL_MISSING: missing_copy_back */
    "SELECT id, path_on_media, stored_size, encrypted FROM copies"
    " WHERE version_id=? AND media_id=? AND state IN ('missing','unreadable')",
    /* SQL_AT_PATH: dest_prepare */
    "SELECT c.id, c.version_id, c.state='missing', c.stored_size, c.encrypted, v.hash, (c.state='bad')+2*(c.state='unreadable') FROM copies c"
    " JOIN versions v ON v.id=c.version_id WHERE c.media_id=? AND c.path_on_media=?",
    /* SQL_LEFT: record_copy, the plain file whose record it is about to take */
    "INSERT OR REPLACE INTO plain_left(media_id, path_on_media, version_id, source_id, rel_path)"
    " SELECT c.media_id, c.path_on_media, v.id, n.source_id, n.rel_path FROM copies c JOIN versions v ON v.id=c.version_id"
    " JOIN nodes n ON n.id=v.node_id JOIN media m ON m.id=c.media_id AND m.encrypted=0"
    " WHERE c.version_id=? AND c.media_id=? AND c.path_on_media<>? AND c.encrypted=0 AND c.state<>'missing'",
    /* SQL_OWN_BAD: damaged_alongside */
    "SELECT path_on_media, 1+(state='unreadable') FROM copies WHERE version_id=? AND media_id=? AND state IN ('bad','unreadable') AND encrypted=? AND path_on_media<>?",
};

typedef struct {
    bd_catalog *cat;
    sqlite3_stmt *st[SQL_COUNT];
    int tmp_named;     /* names of files named like temp files: 1 read, -1 cannot be, 0 not read yet */
    char **tmp_names;  /* ... those names (bd_tmp_names_load) */
    size_t ntmp_names;
    /* Each drive's copies by their paths, letter case aside (path_claimed),
     * read when first needed. */
    struct {
        int64_t media_id;
        bd_copy_folds *f;
    } *folds;
    size_t nfolds;
    /* Copies marked missing found there again: said once, with a count
     * (critique 0.23.0, U225). The first one's name, for when it is one. */
    int64_t revived;
    char *revived_one;
    int revived_unreadable; /* some of them could not be read before, rather than being gone */
    char db_err[1024]; /* why the database could not be read or written, when it could not, */
    int db_errno;      /* ... and the errno (bd_catalog.fail_errno) */
    int full;          /* the disk of the database was full while a copy of this batch was recorded */
    bd_whole_temps *whole; /* files named like half a copy on drive whole_media that are all of one */
    int64_t whole_media;
} backup_sql;

/* Keep why the database just failed, before another call to it says
 * something else. */
static void note_db_error(backup_sql *sq)
{
    if ((sqlite3_errcode(sq->cat->db) & 0xff) == SQLITE_FULL) sq->full = 1;
    bd_fail_db(sq->cat, "record the copies");
    snprintf(sq->db_err, sizeof(sq->db_err), "%s", sq->cat->err);
    sq->db_errno = sq->cat->fail_errno;
}

static sqlite3_stmt *sql_get(backup_sql *sq, int which)
{
    if (!sq->st[which] && sqlite3_prepare_v2(sq->cat->db, SQL_TEXT[which], -1, &sq->st[which], NULL) != SQLITE_OK)
        sq->st[which] = NULL;
    return sq->st[which];
}

static void sql_done(sqlite3_stmt *s)
{
    if (!s) return;
    sqlite3_reset(s);
    sqlite3_clear_bindings(s);
}

static void sql_end(backup_sql *sq)
{
    for (int i = 0; i < SQL_COUNT; i++) {
        sqlite3_finalize(sq->st[i]);
        sq->st[i] = NULL;
    }
    bd_tmp_names_free(sq->tmp_names, sq->ntmp_names);
    sq->tmp_names = NULL;
    sq->ntmp_names = 0;
    sq->tmp_named = 0;
    for (size_t i = 0; i < sq->nfolds; i++) bd_copy_folds_free(sq->folds[i].f);
    free(sq->folds);
    sq->folds = NULL;
    sq->nfolds = 0;
    free(sq->revived_one);
    sq->revived_one = NULL;
    bd_whole_temps_close(sq->whole);
    sq->whole = NULL;
}

/* Is this path on the drive one a catalog row already gives to a copy?
 * Letter case aside: on a drive that ignores it, the file there is that
 * copy's (bd_copy_claimed). 1 also when it cannot be told. */
static int path_claimed(backup_sql *sq, int64_t media_id, const char *rel)
{
    sqlite3_stmt *q = sql_get(sq, SQL_CLAIMED);
    if (!q) return 1;
    bd_copy_folds *f = NULL;
    for (size_t i = 0; i < sq->nfolds && !f; i++)
        if (sq->folds[i].media_id == media_id) f = sq->folds[i].f;
    if (!f) {
        void *nv = realloc(sq->folds, (sq->nfolds + 1) * sizeof(*sq->folds));
        if (nv) {
            sq->folds = nv;
            /* Copies are recorded as the backup goes: read again then. */
            if ((f = bd_copy_folds_new(sq->cat, media_id, 1)) != NULL) {
                sq->folds[sq->nfolds].media_id = media_id;
                sq->folds[sq->nfolds].f = f;
                sq->nfolds++;
            }
        }
    }
    int taken = bd_copy_claimed(sq->cat, media_id, q, f, rel);
    sql_done(q);
    return taken;
}

/* Is the file at rel on the drive, named like a temp file, a temp file
 * left by a copy that stopped (as at a power cut or an unplugged drive)?
 * Not if a catalog row gives the path to a copy, nor if it may be the copy
 * of a user's file named x.brodalf-tmp, backed up like any other (recorded
 * or not, forgotten since or not: bd_tmp_name_may_be_copy, which also
 * knows the names of such copies kept alongside), nor if it is all of a
 * copy that is nowhere else on the drive (bd_whole_temp). 1 if it is
 * BRODALF's own and may go. */
static int leftover_ours(backup_sql *sq, bd_store *store, const char *rel)
{
    int64_t media_id = store->media_id;
    if (path_claimed(sq, media_id, rel)) return 0;
    /* Read once a backup: almost always there are none. */
    if (!sq->tmp_named) sq->tmp_named = bd_tmp_names_load(sq->cat, &sq->tmp_names, &sq->ntmp_names) == 0 ? 1 : -1;
    if (sq->tmp_named < 0) return 0;
    if (bd_tmp_name_may_be_copy(bd_rel_basename(rel), sq->tmp_names, sq->ntmp_names)) return 0;
    /* The temp file of a copy a row names whose file is not at its name:
     * its rename may not have lasted, and a check puts it in place. */
    size_t n = strlen(rel), m = sizeof(BD_TMP_MARKER) - 1;
    int brief = bd_temp_name_is_short(bd_rel_basename(rel));
    char *dest = brief ? bd_temp_short_dest(sq->cat, media_id, rel) : n > m ? bd_strdup(rel) : NULL;
    int ours = dest || brief;
    if (dest && !brief) dest[n - m] = '\0';
    if (dest && path_claimed(sq, media_id, dest)) {
        bd_remote_stat st;
        ours = store->ops->stat(store, dest, &st) == 0;
    }
    free(dest);
    /* Or all of a copy, whose backup was cut off before it had its name. */
    bd_remote_stat is;
    if (ours && store->ops->stat(store, rel, &is) == 0) {
        if (!sq->whole || sq->whole_media != media_id) {
            char *dir = store->ops->local_path ? store->ops->local_path(store, "") : NULL;
            bd_whole_temps_close(sq->whole);
            sq->whole = bd_whole_temps_open(sq->cat, media_id, dir ? dir : "");
            sq->whole_media = media_id;
            free(dir);
        }
        ours = !bd_whole_temp(sq->whole, rel, is.size);
    }
    return ours;
}

/* The path a copy has on the drive: as it is, or with the names hidden
 * (names.c) on a drive set up that way. NULL when out of memory. */
static char *on_drive(const bd_store *store, const char *plain)
{
    return store->hide_names ? bd_hide_rel(store->names_key, plain) : bd_strdup(plain);
}

/* What is at rel on the drive: 0 a file (*st), 1 nothing, 2 something else
 * (a folder), -1 it cannot be told. A store's stat takes a folder for
 * nothing, which would make its name look free for a copy. */
static int at_place(bd_store *store, const char *rel, bd_remote_stat *st)
{
    if (store->ops->nothing_at && store->ops->nothing_at(store, rel)) return 1;
    int r = store->ops->stat(store, rel, st);
    char *local = r == 1 && store->ops->local_path ? store->ops->local_path(store, rel) : NULL;
    bd_stat_t fs;
    if (local && bd_stat(local, &fs) == 0) r = 2;
    free(local);
    return r;
}

/* bd_copy_versions_rel as on the drive, where every folder above it can be
 * made: a folder's name that a file has there (the copy "plan.v2" of the
 * file "plan", when the backup root has a folder "plan.v2" too) gets "-2"
 * after it, or "-3" and so on. NULL when out of memory or the drive cannot
 * be read. */
static char *versions_place(bd_store *store, const char *dest_rel, const char *tag)
{
    char *plain = bd_copy_versions_rel(store->hide_names, dest_rel, tag);
    char *rel = plain ? on_drive(store, plain) : NULL;
    bd_remote_stat st;
    if (rel && store->ops->folder_ready && store->ops->folder_ready(store, rel)) {
        free(plain);
        return rel;
    }
    char *up = rel ? bd_rel_dirname(rel) : NULL;
    int there = up ? at_place(store, up, &st) : 1;
    free(up);
    if (there == 2 || !rel) {
        free(plain);
        return rel;
    }
    for (size_t i = strlen(BD_VERSIONS_DIR) + 1; plain && plain[i]; i++) {
        if (plain[i] != '/') continue;
        int r = 0;
        for (int k = 1; k < 1000; k++) {
            char *head = k == 1 ? bd_sprintf("%.*s", (int)i, plain) : bd_sprintf("%.*s-%d", (int)i, plain, k);
            char *disk = head ? on_drive(store, head) : NULL;
            r = disk ? at_place(store, disk, &st) : -1;
            free(disk);
            if (r > 0 && k > 1) {
                char *whole = bd_sprintf("%s%s", head, plain + i);
                i = strlen(head);
                free(plain);
                plain = whole;
            }
            free(head);
            if (r != 0) break;
        }
        if (r < 0) {
            free(plain);
            plain = NULL;
        }
        if (r != 2) break; /* not there: nor is anything in it */
    }
    free(rel);
    rel = plain ? on_drive(store, plain) : NULL;
    free(plain);
    return rel;
}

/* Where a copy goes when its usual place on the drive holds something
 * else (an older version, or a file BRODALF does not know): next to it
 * under .versions, as <dir>/<stem>.v<N><ext>, or .v<N>-2 and so on when
 * that name is taken too, by a file or a folder. Nothing on a drive is
 * ever overwritten, moved or deleted. dest_rel is the plain path; what comes back is as on the
 * drive. NULL when the drive cannot be read. */
static char *alongside_path(backup_sql *sq, bd_store *store, const char *dest_rel, int64_t version_no)
{
    for (int k = 1; k < 1000; k++) {
        char tag[48];
        if (k == 1) snprintf(tag, sizeof(tag), "v%lld", (long long)version_no);
        else snprintf(tag, sizeof(tag), "v%lld-%d", (long long)version_no, k);
        char *rel = versions_place(store, dest_rel, tag);
        if (!rel) return NULL;
        bd_remote_stat st;
        int r = at_place(store, rel, &st);
        if (r == 1 && !path_claimed(sq, store->media_id, rel)) return rel;
        free(rel);
        if (r < 0) return NULL;
    }
    return NULL;
}

/* A free name under .versions for the file at dest_rel (its plain path)
 * with a tag instead of vN: <stem>.<tag><ext>, or <tag>-2 and so on when
 * that name is taken. What comes back is as on the drive; NULL when the
 * drive cannot be read. */
static char *tagged_free_path(backup_sql *sq, bd_store *store, const char *dest_rel, const char *tag)
{
    for (int k = 1; k < 1000; k++) {
        char t[48];
        if (k == 1) snprintf(t, sizeof(t), "%s", tag);
        else snprintf(t, sizeof(t), "%s-%d", tag, k);
        char *rel = versions_place(store, dest_rel, t);
        if (!rel) return NULL;
        bd_remote_stat st;
        int r = at_place(store, rel, &st);
        if (r == 1 && !path_claimed(sq, store->media_id, rel)) return rel;
        free(rel);
        if (r < 0) return NULL;
    }
    return NULL;
}

/* Record the copy at rel. read_back: it was just read from the drive
 * itself, as a check reads it, and gave the version's hash. held: the
 * version may have a row for a copy there already. */
static int record_copy(backup_sql *sq, int64_t version_id, int64_t media_id, const char *rel, const bd_remote_stat *st,
                       int sealed, int read_back, int held)
{
    /* The plain file it had there stays on the drive: it stays known
     * (critique 0.26.0, 15). held 0: it had none. */
    if (held) {
        sqlite3_stmt *l = sql_get(sq, SQL_LEFT);
        if (!l) return -1;
        sqlite3_bind_int64(l, 1, version_id);
        sqlite3_bind_int64(l, 2, media_id);
        sqlite3_bind_text(l, 3, rel, -1, SQLITE_STATIC);
        int lrc = sqlite3_step(l);
        sql_done(l);
        if (lrc != SQLITE_DONE) return -1;
    }
    sqlite3_stmt *u = sql_get(sq, SQL_RECORD);
    if (!u) return -1;
    int64_t now = bd_now_ms();
    sqlite3_bind_int64(u, 1, version_id);
    sqlite3_bind_int64(u, 2, media_id);
    sqlite3_bind_text(u, 3, rel, -1, SQLITE_STATIC);
    sqlite3_bind_int64(u, 4, st->size);
    sqlite3_bind_int64(u, 5, st->mtime_ns);
    sqlite3_bind_int64(u, 6, now);
    sqlite3_bind_int64(u, 7, now);
    sqlite3_bind_int(u, 8, sealed ? 1 : 0);
    if (read_back) sqlite3_bind_int64(u, 9, now);
    else sqlite3_bind_null(u, 9);
    int rc = sqlite3_step(u) == SQLITE_DONE ? 0 : -1;
    sql_done(u);
    return rc;
}

int64_t bd_test_dest_room = -1;
int64_t bd_test_restore_forgets, bd_test_restore_picks_not;
int bd_test_dest_read_only = 0;

/* The temp files of this run that wait, written, for their group's flush:
 * is_waiting(ctx, path) is 1 when the file at path is one of them (or it
 * cannot tell), else 0. */
typedef struct {
    int (*is_waiting)(const void *ctx, const char *path);
    const void *ctx;
} temp_waiting;

/* Remove a temp file left on a drive by a copy that stopped (dest_prepare
 * tells it is one). 1: it is gone. On a drive that needs a check it stays
 * (bd_remove_left), still counted as a leftover, and the copy takes the
 * next temp name. */
static int clear_leftover(const char *path)
{
    bd_stat_t st;
    if (bd_stat(path, &st) != 0 || !st.is_file || st.is_link) return 0;
    return bd_remove_left(path) == 0;
}

/* Is the file at path named like a temp file (x.brodalf-tmp, in any
 * letter case)? A user's file can be: its name may then be the very temp
 * name another file's copy waits under. */
static int temp_named(const char *path)
{
    size_t n = strlen(path), m = sizeof(BD_TMP_MARKER) - 1;
    if (n <= m) return 0;
    for (size_t k = 0; k < m; k++)
        if (tolower((unsigned char)path[n - m + k]) != BD_TMP_MARKER[k]) return 0;
    return 1;
}

/* A temp file of BRODALF's own beside dest where a restore writes, made
 * new: never one already there, and nothing there is removed or written
 * over: the next name is taken. A file with a temp file's name there may
 * be one of this run's files waiting for its group's flush (where names
 * ignore letter case, as on Windows, exFAT and macOS, Makefile and
 * makefile would share one), a temp file left by a restore that stopped
 * (as at a power cut), or a file of the user's named x.brodalf-tmp.
 * *tmp_out: its path; NULL with errno ENOMEM when out of memory. */
static FILE *new_temp(const char *dest, char **tmp_out)
{
    return bd_fopen_temp(dest, tmp_out);
}

static char *parent_folder(const char *path);

/* The folder dest goes in, made if it is not there. */
static int dest_folder(const bd_held_folder *held, const char *dest)
{
    if (!held) return ensure_parent_dir(dest);
    char *dir = parent_folder(dest);
    bd_stat_t st;
    int rc = !dir ? -1 : bd_stat(dir, &st) == 0 && st.is_dir ? 0 : bd_held_mkdirs(held, dir);
    int e = errno;
    free(dir);
    errno = e;
    return rc;
}

/* Copy src (size bytes) to a temp file next to dest while hashing; keep
 * the temp file only if the hash matches. src_key decrypts the source,
 * dst_key encrypts the copy. sync: flushed to the disk before it is
 * closed; otherwise the caller flushes it (restore_settle). holes: empty
 * ranges take no room in the copy. held: the folder all go in (NULL: not
 * held), whose disk alone may get the file; dest's folder is there then.
 * Returns 0 and sets *tmp_out on success, 1 on
 * hash mismatch or a damaged encrypted source, -1 when the source cannot
 * be read, -2 when dest's folder cannot be written (*werr: the errno that
 * says why, 0 when the system did not say), -4 if the job was stopped
 * (the temp file is removed in every case but success). */
static int copy_verified(const char *src, const uint8_t *src_key, const char *dest, const uint8_t *dst_key,
                         const char *expected, int64_t size, int64_t mtime_ns, int64_t btime_ns, int sync, int holes,
                         const bd_held_folder *held, char **tmp_out, int64_t *bytes, int *werr)
{
    *tmp_out = NULL;
    *werr = 0;
    errno = 0;
    if (bd_test_dest_read_only || dest_folder(held, dest) != 0) {
        *werr = bd_test_dest_read_only ? EROFS : errno;
        return -2;
    }
    char *tmp = NULL;
    errno = 0;
    FILE *out = new_temp(dest, &tmp);
    if (!out) {
        if (errno == ENOMEM) return -1;
        *werr = errno;
        return -2;
    }
    /* Made just now on another disk than the one it is for. */
    if (held && !bd_held_there(held)) {
        fclose(out);
        bd_remove(tmp);
        free(tmp);
        *werr = ENODEV;
        return -2;
    }
    char hash[BD_HASH_HEX_LEN + 1];
    int rc;
    if (bd_test_dest_room >= 0 && size > bd_test_dest_room) {
        bd_test_dest_room = 0;
        rc = -2;
        errno = ENOSPC;
    } else {
        if (bd_test_dest_room >= 0) bd_test_dest_room -= size;
        rc = holes && !dst_key && bd_file_allow_holes(out) == 0 ? bd_hash_copy_holes(src, src_key, out, hash, bytes)
                                                                : bd_hash_copy(src, src_key, out, dst_key, hash, bytes);
    }
    if (rc == -2) *werr = errno;
    if (rc == -3) rc = 1;
    /* The last bytes wait in the buffer: written here, where a full disk is
     * seen. Setting the times would write them and lose the error. */
    errno = 0;
    if (rc == 0 && fflush(out) != 0) { rc = -2; *werr = errno; }
    /* The original's modified and created times; a file that cannot take
     * them is still restored. */
    /* A time on or before 1970-01-01 (0 or less) is a time too (critique
     * 0.23.0, U185). */
    if (rc == 0) bd_set_times(out, mtime_ns, btime_ns);
    errno = 0;
    if (rc == 0 && sync && bd_fsync(out) != 0) { rc = -2; *werr = errno; }
    errno = 0;
    if (fclose(out) != 0 && rc == 0) { rc = -2; *werr = errno; }
    if (rc == 0 && strcmp(hash, expected) != 0) rc = 1;
    if (rc != 0) { bd_remove(tmp); free(tmp); return rc; }
    *tmp_out = tmp;
    return 0;
}

/* A running job's counts so far, for when it is cut short. */
static void note_job_progress(bd_catalog *cat, int64_t job, const bd_backup_stats *st)
{
    sqlite3_stmt *u;
    if (!job || sqlite3_prepare_v2(cat->db, "UPDATE jobs SET files_done=?, files_failed=?, bytes_done=? WHERE id=? AND finished_ms IS NULL",
                                   -1, &u, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(u, 1, st->files_copied);
    sqlite3_bind_int64(u, 2, st->files_failed);
    sqlite3_bind_int64(u, 3, st->bytes_copied);
    sqlite3_bind_int64(u, 4, job);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

int64_t bd_job_start(bd_catalog *cat, const char *kind, int64_t media_id)
{
    return bd_job_start_ex(cat, kind, media_id, NULL);
}

/* How long what a restore found or wrote is kept for going on with it. */
#define CHECKED_KEPT_MS (30 * 86400000LL)

int64_t bd_job_start_ex(bd_catalog *cat, const char *kind, int64_t media_id, const char *detail)
{
    /* That a job ran is no change that makes a drive's copy of the database
     * old: what it does is. */
    int64_t now = bd_now_ms(), id = 0, before = cat->changes;
    sqlite3_stmt *ins;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO jobs(kind, media_id, started_ms, status) VALUES(?,?,?,'running')", -1, &ins, NULL) == SQLITE_OK) {
        sqlite3_bind_text(ins, 1, kind, -1, SQLITE_STATIC);
        if (media_id) sqlite3_bind_int64(ins, 2, media_id);
        else sqlite3_bind_null(ins, 2);
        sqlite3_bind_int64(ins, 3, now);
        id = sqlite3_step(ins) == SQLITE_DONE ? sqlite3_last_insert_rowid(cat->db) : 0;
        sqlite3_finalize(ins);
    }
    /* "<catalog file>.job" names it until it ends, so a power cut or a
     * crash meanwhile is told when the catalog next opens (jobcut.c). Also
     * without a row: the job runs all the same. */
    bd_job_began(cat, id);
    if (strcmp(kind, "backup") == 0) bd_wrote_begin(cat, media_id);
    bd_jobs_running_add(cat, id, kind, media_id, detail, now);
    bd_job_power_begin(bd_option_get(cat, "low_priority"));
    /* A restore nobody went on with. */
    char left[32];
    if (strcmp(kind, "restore") != 0 && bd_setting_get(cat, "restore_checked_ms", left, sizeof(left)) &&
        bd_is_old(strtoll(left, NULL, 10), CHECKED_KEPT_MS))
        bd_restore_checked_clear(cat);
    /* Only each drive's last backup and check are shown, and the last whole
     * scan of each root, and what a job changed is said by its number
     * (history.c): older rows are dropped, but for those. */
    if (id > 2000) {
        char sql[288];
        snprintf(sql, sizeof(sql),
                 "DELETE FROM jobs WHERE id<=%lld AND changed=0 AND id NOT IN (SELECT MAX(id) FROM jobs GROUP BY media_id, kind)"
                 " AND id NOT IN (SELECT MAX(job_id) FROM root_scans WHERE whole<>0 GROUP BY source_id)",
                 (long long)(id - 2000));
        bd_exec(cat, sql);
    }
    bd_catalog_noted(cat, before);
    return id;
}

void bd_job_finish(bd_catalog *cat, int64_t job_id, const char *status, int64_t done, int64_t failed, int64_t bytes)
{
    bd_job_power_end();
    bd_job_ended(cat);
    int64_t before = cat->changes;
    sqlite3_stmt *u;
    int txn = bd_txn_begin(cat);
    if (job_id && sqlite3_prepare_v2(cat->db, "UPDATE jobs SET finished_ms=?, status=?, files_done=?, files_failed=?, bytes_done=? WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, bd_now_ms());
        sqlite3_bind_text(u, 2, status, -1, SQLITE_STATIC);
        sqlite3_bind_int64(u, 3, done);
        sqlite3_bind_int64(u, 4, failed);
        sqlite3_bind_int64(u, 5, bytes);
        sqlite3_bind_int64(u, 6, job_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    /* What it recorded on its drive, those it found there already too. */
    int64_t media_id = 0;
    if (job_id && sqlite3_prepare_v2(cat->db, "SELECT media_id FROM jobs WHERE id=? AND kind='backup'", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, job_id);
        if (sqlite3_step(u) == SQLITE_ROW) media_id = sqlite3_column_int64(u, 0);
        sqlite3_finalize(u);
    }
    if (media_id && sqlite3_prepare_v2(cat->db, "UPDATE jobs SET copies_made=? WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, bd_wrote(cat, media_id));
        sqlite3_bind_int64(u, 2, job_id);
        sqlite3_step(u);
        sqlite3_finalize(u);
    }
    bd_txn_end(cat, txn, 1);
    bd_jobs_running_remove(cat, job_id);
    bd_catalog_noted(cat, before);
}

/* A copy written and checked, waiting for its data to be synced before it
 * is renamed into place and recorded. */
typedef struct {
    backup_item *it;
    char *dest_rel, *tmp_rel, *local_tmp;
    const char *orig;
    FILE *out;  /* open while the copy is written */
    bd_new_file file; /* written from memory (write_run): kept for its group's flush */
    const uint8_t *key; /* ... sealed with this */
    int packs;        /* the drive's copies are to be compressed (bd_store.packs) */
    int dropped;      /* it did not come to be: nothing of it is left, and it is counted */
    int werr;         /* why it could not be written (errno), 0 it was */
    int64_t room, budget; /* what was taken off the drive's room and limit for it */
    int failed, alongside, sealed;
    int repaired; /* goes back to its usual place, where a copy found damaged was moved aside */
    int64_t bytes;
} pending_copy;

static void pending_free(pending_copy *p)
{
    if (p->out) fclose(p->out);
    if (p->file.h > 0) bd_new_file_close(&p->file);
    free(p->dest_rel);
    free(p->tmp_rel);
    free(p->local_tmp);
    memset(p, 0, sizeof(*p));
}

/* Where names ignore case (Windows), the file at dest_rel may be a copy of
 * this file under a name that differs only in case: it was renamed that
 * way. 1 if one of this file's copies on the drive has that name. */
static int tracked_by_case(backup_sql *sq, int64_t media_id, const backup_item *it, const char *dest_rel)
{
    char *want = bd_path_key(dest_rel);
    sqlite3_stmt *q;
    int found = 0;
    if (!want) return 0;
    if ((q = sql_get(sq, SQL_BY_CASE)) != NULL) {
        sqlite3_bind_int64(q, 1, it->node_id);
        sqlite3_bind_int64(q, 2, media_id);
        while (!found && bd_row(sq->cat, q)) {
            char *key = bd_path_key((const char *)sqlite3_column_text(q, 0));
            found = key && strcmp(key, want) == 0;
            free(key);
        }
        sql_done(q);
    }
    free(want);
    return found;
}

/* A file that changed after the scan: read it now and record what it is
 * as a new version (as a scan would), so that version is what gets
 * copied. 0 ok, 1 it is already on this drive after all, -1 failed. */
static int rehash_changed(bd_catalog *cat, int64_t media_id, backup_item *it, const char *src, const bd_stat_t *sst,
                          bd_backup_stats *stats, bd_log_fn log, void *log_ctx)
{
    char hash[BD_HASH_HEX_LEN + 1];
    int64_t got = 0;
    if (bd_hash_file(src, NULL, hash, &got) != 0) {
        if (bd_open_was_in_use()) {
            stats->files_in_use++;
            bd_note_in_use(cat, src, sst->size);
            bd_logf(log, log_ctx, "in use by another program, skipped: %s", src);
        } else if (it->efs) {
            bd_logf(log, log_ctx, BD_WHY_EFS_UNREADABLE, src);
        } else {
            bd_logf(log, log_ctx, "cannot read %s", src);
        }
        return -1;
    }
    int64_t vid = 0, vno = 0;
    if (bd_record_version(cat, it->node_id, hash, got, sst->mtime_ns, bd_looks_last(), &vid, &vno) != 0) {
        bd_logf(log, log_ctx, "cannot record the new version of %s: %s", src, sqlite3_errmsg(cat->db));
        return -1;
    }
    /* Said once a run, by the caller, which counts them (critique 0.22.0,
     * 22): stats here is a scratch one for each file. */
    stats->files_rehashed++;
    char *h = bd_strdup(hash);
    if (!h) return -1;
    free(it->hash);
    it->hash = h;
    it->version_id = vid;
    it->version_no = vno;
    it->version_size = it->node_size = got;
    it->node_mtime = sst->mtime_ns;
    /* Its holes as it is now. */
    it->data_bytes = -1;
    if (sst->sparse) {
        int64_t data = bd_file_data_bytes(it->orig);
        if (data >= 0 && got - data >= BD_HOLES_MIN) it->data_bytes = data;
    }
    sqlite3_stmt *q;
    int there = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE version_id=? AND media_id=? AND state='ok'", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, vid);
        sqlite3_bind_int64(q, 2, media_id);
        there = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    return there ? 1 : 0;
}

/* What happened to the file itself, before any drive. */
enum { PREP_OK, PREP_MISSING, PREP_ONLINE, PREP_FAILED, PREP_IN_USE };

/* Look at the file in its folder; read it again if it changed since the
 * scan (it->version_* then describe it as it is now). */
/* Backup roots whose folder was found gone during the backup (its disk
 * unplugged): said once, not one line for each of its files (critique
 * 0.23.0, U121). */
typedef struct { char *paths[16]; int n; } roots_gone;

/* bd_walk: anything at all in the folder. */
static int any_entry_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    (void)rel;
    (void)st;
    *(int *)ctx = 1;
    return 1;
}

static int root_gone(roots_gone *rg, const backup_item *it, bd_log_fn log, void *log_ctx)
{
    for (int i = 0; i < rg->n; i++)
        if (strcmp(rg->paths[i], it->source_path) == 0) return 1;
    bd_stat_t st;
    int there = bd_stat(it->source_path, &st) == 0 && st.is_dir, empty = 0;
    /* A root that is a disk's mount point stays as an empty folder once
     * the disk is unplugged (/media/USER/STICK): with a file of it missing,
     * an empty folder is its disk gone too, as the scan takes it (fix check
     * 0.24.0, U121). */
    if (there) {
        int any = 0;
        bd_walk(it->source_path, any_entry_cb, NULL, &any);
        if (any) return 0;
        empty = 1;
    }
    if (rg->n < 16) rg->paths[rg->n++] = bd_strdup(it->source_path);
    if (empty)
        bd_logf(log, log_ctx, "the folder of backup root \"%s\", %s, is empty now (its disk unplugged?), so the files in it were "
                              "not backed up: plug its disk in, then back up again",
                it->source_name ? it->source_name : "", it->source_path);
    else
        bd_logf(log, log_ctx, "the folder of backup root \"%s\", %s, is not there now (its disk unplugged?), so the files in it were "
                              "not backed up: plug its disk in, then back up again",
                it->source_name ? it->source_name : "", it->source_path);
    return 1;
}

static void roots_gone_free(roots_gone *rg)
{
    for (int i = 0; i < rg->n; i++) free(rg->paths[i]);
    rg->n = 0;
}

static int item_prepare(bd_catalog *cat, backup_item *it, int *rehashed, roots_gone *rg, bd_log_fn log, void *log_ctx)
{
    *rehashed = 0;
    free(it->orig);
    it->orig = bd_path_join(it->source_path, it->rel);
    if (!it->orig) return PREP_FAILED;
    bd_stat_t sst;
    if (bd_stat(it->orig, &sst) != 0 || !sst.is_file) {
        if (!root_gone(rg, it, log, log_ctx)) bd_logf(log, log_ctx, "source file missing, scan again: %s", it->orig);
        return PREP_MISSING;
    }
    /* Reading a cloud file that is not on this PC would download it. */
    if (sst.online_only) {
        bd_logf(log, log_ctx, "online-only (not on this PC), not copied: %s", it->orig);
        return PREP_ONLINE;
    }
    if (sst.efs) it->efs = 1;
    /* A file in use is read from its shadow copy, when the user had one taken. */
    free(it->read_from);
    it->read_from = bd_substitute_for(cat, it->orig);
    if (!it->read_from) it->read_from = bd_test_efs_read_path(it->orig, it->efs);
    if (sst.size != it->node_size || sst.mtime_ns != it->node_mtime) {
        bd_backup_stats scratch;
        memset(&scratch, 0, sizeof(scratch));
        int r = rehash_changed(cat, 0, it, it->read_from ? it->read_from : it->orig, &sst, &scratch, log, log_ctx);
        if (r < 0) return scratch.files_in_use ? PREP_IN_USE : PREP_FAILED;
        *rehashed = 1;
    }
    return PREP_OK;
}

int bd_test_found_flush_errno = 0;

/* ---- Copies found on the drive ------------------------------------------
 *
 * A file found on the drive that is a version's copy, read and matching:
 * one a run cut short left there unrecorded (at its usual place, or kept
 * alongside), or a copy marked missing that is there again. It may never
 * have reached the disk: the run that wrote it may have been stopped (a
 * crash, a power cut, the program killed) before its group's flush, and
 * what the system still held of it would be lost at the next power cut.
 * So it is recorded only once its data, its name and the folders above it
 * are on the disk, as a group's copies are (found_settle), in groups of
 * up to BATCH. */
typedef struct {
    int64_t version_id;
    int64_t copy_id;    /* a copy marked missing that is back; 0: a new row */
    char *rel, *shown;  /* on the drive; what the log says */
    bd_remote_stat st;
    int sealed, read_back;
    int counts;         /* it is the copy the file is backed up to here: counted */
} found_copy;

typedef struct {
    found_copy v[BATCH];
    size_t n;
} found_list;

static void found_free(found_list *f)
{
    for (size_t i = 0; i < f->n; i++) {
        free(f->v[i].rel);
        free(f->v[i].shown);
    }
    f->n = 0;
}

/* Keep a found copy until its group is flushed. -1: out of memory, nothing
 * kept (the caller counts it failed). The caller sees that f has room. */
static int found_add(found_list *f, int64_t version_id, int64_t copy_id, const char *rel, const bd_remote_stat *st,
                     int sealed, int read_back, int counts, const char *shown)
{
    if (f->n >= BATCH) return -1;
    found_copy *c = &f->v[f->n];
    c->rel = bd_strdup(rel);
    c->shown = bd_strdup(shown ? shown : rel);
    if (!c->rel || !c->shown) {
        free(c->rel);
        free(c->shown);
        return -1;
    }
    c->version_id = version_id;
    c->copy_id = copy_id;
    c->st = *st;
    c->sealed = sealed;
    c->read_back = read_back;
    c->counts = counts;
    f->n++;
    return 0;
}

/* Folders already written out by one flush (folders_up_last). */
typedef struct {
    char **v;
    size_t n, cap;
} folder_list;

static int folder_list_has(const folder_list *l, const char *p)
{
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->v[i], p) == 0) return 1;
    return 0;
}

static void folder_list_free(folder_list *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
    memset(l, 0, sizeof(*l));
}

/* The folder above path ("" when there is none). NULL when out of memory. */
static char *parent_folder(const char *path)
{
    const char *slash = strrchr(path, '/'), *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (!slash) return bd_strdup("");
    size_t n = (size_t)(slash - path);
    if (n == 0) n = 1; /* "/" */
#ifdef _WIN32
    if (n == 2 && path[1] == ':') n = 3; /* "C:\" */
#endif
    char *d = malloc(n + 1);
    if (!d) return NULL;
    memcpy(d, path, n);
    d[n] = '\0';
    return d;
}

/* Write out the folder dir and each folder above it, up to top (itself
 * included; "" or NULL: as far up as a folder can be written out), with
 * bd_fsync_dir: a file in a folder made new lasts only once that folder's
 * own name, in the folder above, lasts too, and without a log (FAT, exFAT)
 * nothing writes that out with the file (bd_settle_files does the same for
 * a group's new names; on Windows bd_fsync_dir settles the folders made new
 * on the volume). done: folders already written out (by this call or one
 * before it for the same group), not written out again. A file
 * system that cannot write out a folder at all (EINVAL, ENOTSUP) keeps what
 * it keeps. 0, or -1 when dir, or a folder up to top, could not be. */
static int folders_up_last(const char *dir, const char *top, folder_list *done)
{
    size_t top_len = top ? strlen(top) : 0;
    while (top_len > 1 && (top[top_len - 1] == '/' || top[top_len - 1] == '\\')) top_len--;
    char *cur = bd_strdup(dir);
    if (!cur) return -1;
    int first = 1, rc = 0;
    while (cur) {
        if (!*cur) {
            free(cur);
            break;
        }
        size_t len = strlen(cur);
        int ok = 1, had = folder_list_has(done, cur);
        errno = 0;
        if (!had && bd_fsync_dir(cur) != 0) {
            int e = errno;
            int unable = e == EINVAL || e == ENOTSUP || e == ENOSYS
#ifdef EOPNOTSUPP
                         || e == EOPNOTSUPP
#endif
                ;
            if (!unable) {
                ok = 0;
                if (first || top_len) rc = -1;
                if (!top_len) {
                    /* No top: where a folder cannot be written out is
                     * where it stops (one not BRODALF's to read). */
                    free(cur);
                    break;
                }
            }
        }
        char *up = (top_len && len <= top_len) ? NULL : parent_folder(cur);
        if (had) {
            free(cur);
        } else if (ok) {
            if (done->n == done->cap) {
                size_t cap = done->cap ? done->cap * 2 : 16;
                char **v = realloc(done->v, cap * sizeof(*v));
                if (!v) {
                    free(cur);
                    free(up);
                    return -1;
                }
                done->v = v;
                done->cap = cap;
            }
            done->v[done->n++] = cur;
        } else {
            free(cur);
        }
        if (top_len && len <= top_len) break;
        if (!up) return -1;
        if (!*up || strlen(up) >= len) {
            free(up);
            break;
        }
        cur = up;
        first = 0;
    }
    return rc;
}

/* The hash of the file at rel on the drive (drive_file_hash; 0, or -1 when
 * it cannot be read), or whether it is this version (drive_file_is: its
 * hash is expected). *read_back: it was read from the drive itself, what the system cached of
 * it dropped first, as a check reads a copy (one written by a run that
 * stopped before its catalog was saved may still be in memory); a store
 * that fetches it to a file here first cannot tell, and says 0. */
static int drive_file_hash(bd_store *store, const char *rel, const uint8_t *key, char hash[BD_HASH_HEX_LEN + 1],
                           int *read_back)
{
    char *local = NULL;
    int is_temp = 0, rc = -1;
    *read_back = 0;
    if (bd_store_fetch(store, rel, &local, &is_temp) == 0) {
        rc = is_temp ? bd_hash_copy(local, key, NULL, NULL, hash, NULL) : bd_hash_copy_fresh(local, key, hash, NULL);
        *read_back = rc == 0 && !is_temp;
    }
    bd_store_release(local, is_temp);
    return rc == 0 ? 0 : -1;
}

static int drive_file_is(bd_store *store, const char *rel, const uint8_t *key, const char *expected, int *read_back)
{
    char hash[BD_HASH_HEX_LEN + 1];
    int same = drive_file_hash(store, rel, key, hash, read_back) == 0 && strcmp(hash, expected) == 0;
    if (!same) *read_back = 0;
    return same;
}

/* A copy of this version that an earlier backup put alongside under
 * .versions (alongside_path's names for it, in order) but never recorded,
 * because the catalog was not saved after it (a crash, a power cut, the
 * drive pulled). If one is there, not claimed by any copy the catalog
 * knows and with exactly this version's checksum, it is recorded instead
 * of copied again, as dest_prepare does for the usual place. Only looked
 * for when the drive holds some version of the file, as only then does a
 * copy go alongside. It is kept in found, recorded once flushed
 * (found_settle). 1 if adopted (or keeping it failed: counted), 0 to copy
 * as usual. Nothing on the drive is touched. */
static int adopt_alongside(backup_sql *sq, bd_store *store, const uint8_t *key, const backup_item *it,
                           found_list *found, bd_backup_stats *stats)
{
    int64_t media_id = store->media_id;
    sqlite3_stmt *q = sql_get(sq, SQL_HELD);
    int held = 0;
    if (q) {
        sqlite3_bind_int64(q, 1, it->node_id);
        sqlite3_bind_int64(q, 2, media_id);
        sqlite3_bind_int64(q, 3, it->version_id);
        held = sqlite3_step(q) == SQLITE_ROW;
        sql_done(q);
    }
    if (!held) return 0;
    char *main_rel = main_rel_path(store, it, key != NULL);
    if (!main_rel) return 0;
    int adopted = 0;
    for (int k = 1; k < 1000 && !adopted; k++) {
        char tag[48];
        if (k == 1) snprintf(tag, sizeof(tag), "v%lld", (long long)it->version_no);
        else snprintf(tag, sizeof(tag), "v%lld-%d", (long long)it->version_no, k);
        char *rel = versions_place(store, main_rel, tag);
        if (!rel) break;
        bd_remote_stat st;
        int r = at_place(store, rel, &st);
        if (r == 1 || r < 0) { free(rel); break; } /* the first free name: nothing was put beyond it */
        if (r == 0 && !path_claimed(sq, media_id, rel)) {
            int read_back = 0;
            if (drive_file_is(store, rel, key, it->hash, &read_back)) {
                const char *shown = store->hide_names ? it->orig : rel;
                if (found_add(found, it->version_id, 0, rel, &st, key != NULL, read_back, 1, shown) != 0) stats->files_failed++;
                adopted = 1;
            }
        }
        free(rel);
    }
    free(main_rel);
    return adopted;
}

/* A drive with no room for a file may already hold a whole copy of it at
 * its usual place that the catalog does not know: written by a backup
 * whose catalog was never saved after it (a crash, a power cut). Taken in
 * as dest_prepare would take it in, so it counts and its room is not
 * wanted again, instead of staying on the drive unknown to every command
 * (critique 0.22.0, 7). Only exactly this version, at a place no copy the
 * catalog knows has, is taken; it is kept in found, recorded once flushed.
 * 1 if adopted (or keeping it failed: counted), 0 if not. Nothing on the
 * drive is touched. */
static int adopt_unknown_at_place(backup_sql *sq, bd_store *store, const uint8_t *key, const backup_item *it,
                                  found_list *found, bd_backup_stats *stats)
{
    char *main_rel = main_rel_path(store, it, key != NULL);
    char *main_disk = main_rel ? on_drive(store, main_rel) : NULL;
    int adopted = 0;
    bd_remote_stat st;
    if (main_disk && store->ops->stat(store, main_disk, &st) == 0 && !path_claimed(sq, store->media_id, main_disk)) {
        int read_back = 0;
        if (drive_file_is(store, main_disk, key, it->hash, &read_back)) {
            const char *shown = store->hide_names ? it->orig : main_rel;
            if (found_add(found, it->version_id, 0, main_disk, &st, key != NULL, read_back, 1, shown) != 0) stats->files_failed++;
            adopted = 1;
        }
    }
    free(main_rel);
    free(main_disk);
    return adopted;
}

/* An extra place with a limit: the limit, when the next copy of the
 * database (as big as the catalog now) would go past it with what is
 * there, BRODALF's own files included; else 0. */
static int64_t place_db_copy_over(bd_catalog *cat, int64_t media_id)
{
    /* Not the one from before the first file, which goes once this is there. */
    int64_t first = bd_first_copy_bytes(cat, media_id);
    sqlite3_stmt *q;
    int64_t limit = 0, used = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT CASE WHEN secondary<>0 THEN COALESCE(limit_bytes,0) ELSE 0 END,"
                           " (SELECT COALESCE(SUM(stored_size),0) FROM copies WHERE media_id=media.id AND state='ok')"
                           " FROM media WHERE id=?",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        limit = sqlite3_column_int64(q, 0);
        used = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    if (limit <= 0) return 0;
    bd_media_own own;
    int64_t next = 0;
    if (bd_media_own_get(cat, media_id, &own) == BD_OK) {
        used += own.db_bytes - first + own.other_bytes;
        next = own.db_newest_bytes;
    }
    if (bd_db_copy_size(cat) > next) next = bd_db_copy_size(cat);
    return used + next > limit ? limit : 0;
}

static int has_good_copy(bd_catalog *cat, int64_t version_id, int64_t media_id)
{
    sqlite3_stmt *q;
    int there = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE version_id=? AND media_id=? AND state='ok'", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, version_id);
        sqlite3_bind_int64(q, 2, media_id);
        there = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    return there;
}

/* A copy marked missing is at rel again with its recorded size: if it
 * reads back as the version it holds (expected), it is kept in found, to
 * count again once flushed (found_settle). counts: it is the copy the file
 * is backed up to here. 1 if so; -1 if it is but could not be kept (out of
 * memory); 0 if not. */
static int revive_copy(bd_catalog *cat, bd_store *store, int64_t copy_id, int64_t version_id, const char *rel,
                       int64_t size, int sealed, const char *expected, const char *shown, int counts, found_list *found)
{
    if (sealed && !cat->have_key) return 0;
    bd_remote_stat st;
    if (store->ops->stat(store, rel, &st) != 0 || st.size != size) return 0;
    int read_back = 0;
    if (!drive_file_is(store, rel, sealed ? cat->key : NULL, expected, &read_back)) return 0;
    return found_add(found, version_id, copy_id, rel, &st, sealed, read_back, counts, shown) == 0 ? 1 : -1;
}

/* A copy marked missing that is there again (found) counts again. 1 done. */
static int revive_row(backup_sql *sq, const found_copy *c)
{
    bd_catalog *cat = sq->cat;
    sqlite3_stmt *u;
    int64_t now = bd_now_ms();
    int done = 0, back = 0, unreadable = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT state='unreadable' FROM copies WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, c->copy_id);
        unreadable = sqlite3_step(u) == SQLITE_ROW && sqlite3_column_int(u, 0);
        sqlite3_finalize(u);
    }
    if (sqlite3_prepare_v2(cat->db,
                           "UPDATE copies SET state='ok', stored_mtime_ns=?, last_quick_check_ms=?,"
                           " last_full_check_ms=COALESCE(?, last_full_check_ms) WHERE id=? AND state IN ('missing','unreadable')",
                           -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, c->st.mtime_ns);
        sqlite3_bind_int64(u, 2, now);
        if (c->read_back) sqlite3_bind_int64(u, 3, now);
        else sqlite3_bind_null(u, 3);
        sqlite3_bind_int64(u, 4, c->copy_id);
        int own = bd_txn_begin(cat);
        done = sqlite3_step(u) == SQLITE_DONE;
        back = done && sqlite3_changes(cat->db) > 0;
        sqlite3_finalize(u);
        if (bd_txn_end(cat, own, done) != 0) done = back = 0;
    }
    if (back && !sq->revived++) sq->revived_one = bd_strdup(c->shown);
    if (back && unreadable) sq->revived_unreadable = 1;
    return done;
}

/* An earlier version of the file than it (with this hash) that has no
 * copy on the drive: its id, or 0. */
/* Is the file at path on the drive the copy of a file the user stopped
 * tracking (bd_deleted_forget, U219)? */
static int forgotten_copy_at(bd_catalog *cat, int64_t media_id, const char *path)
{
    sqlite3_stmt *q;
    int yes = 0;
    if (!path || sqlite3_prepare_v2(cat->db, "SELECT 1 FROM forgotten_copies WHERE media_id=? AND path_on_media=?", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_text(q, 2, path, -1, SQLITE_STATIC);
    yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

static int64_t older_version_with(bd_catalog *cat, const backup_item *it, int64_t media_id, const char *hash)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.id FROM versions v WHERE v.node_id=?1 AND v.id<>?2 AND v.hash=?3"
                           " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=?4)",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, it->node_id);
    sqlite3_bind_int64(q, 2, it->version_id);
    sqlite3_bind_text(q, 3, hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 4, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

/* Record the copies kept in found once their data, their names and the
 * folders above them (up to the catalog's own folder on the drive) are on
 * the disk: all at once, as a group's copies are. Each was read back
 * already. One the drive does not confirm is not recorded (a backup after
 * finds it again), and if it is the file's copy here, it is not counted as
 * backed up. found is emptied. */
static void found_settle(backup_sql *sq, bd_store *store, found_list *found, bd_backup_stats *stats, bd_log_fn log,
                         void *log_ctx)
{
    size_t n = found->n;
    if (!n) return;
    char *paths[BATCH], *have[BATCH];
    int failed[BATCH], got[BATCH];
    size_t at[BATCH], k = 0;
    for (size_t i = 0; i < n; i++) {
        paths[i] = store->ops->local_path ? store->ops->local_path(store, found->v[i].rel) : NULL;
        failed[i] = paths[i] ? 0 : ENOMEM;
        if (paths[i]) {
            have[k] = paths[i];
            at[k++] = i;
        }
    }
    if (k) {
        bd_fsync_paths(have, k, got);
        for (size_t j = 0; j < k; j++) failed[at[j]] = bd_test_found_flush_errno ? bd_test_found_flush_errno : got[j];
    }
    char *top = store->ops->local_path ? store->ops->local_path(store, "") : NULL;
    /* The folders above them may be ones a run that was stopped made
     * (that is how a copy is left unrecorded), or ones put back moments
     * ago: on Windows bd_fsync_dir knows only the folders this run made,
     * so a volume that keeps no log of new names (FAT, exFAT) is flushed
     * whole now (bd_fsync_volume). Elsewhere folders_up_last does it. */
    if (k && top && bd_fsync_volume(top) < 0)
        for (size_t i = 0; i < n; i++)
            if (!failed[i]) failed[i] = EIO;
    folder_list done;
    memset(&done, 0, sizeof(done));
    for (size_t i = 0; i < n; i++) {
        if (failed[i]) continue;
        char *dir = parent_folder(paths[i]);
        if (!dir || !top || folders_up_last(dir, top, &done) != 0) failed[i] = EIO;
        free(dir);
    }
    folder_list_free(&done);
    free(top);
    for (size_t i = 0; i < n; i++) {
        const found_copy *c = &found->v[i];
        if (failed[i]) {
            if (c->counts) stats->files_failed++;
            bd_logf(log, log_ctx, "the drive did not confirm that %s was written; it is not counted as backed up", c->shown);
        } else {
            int ok = c->copy_id ? revive_row(sq, c)
                                : record_copy(sq, c->version_id, store->media_id, c->rel, &c->st, c->sealed, c->read_back, 1) == 0;
            if (c->counts) {
                if (ok) stats->files_already_there++;
                else stats->files_failed++;
            }
        }
        free(paths[i]);
    }
    found_free(found);
}

/* This version's copy on this drive was marked missing. If it is there
 * again as it was (the drive was unplugged, a folder was put back), it
 * counts again once flushed (kept in found) and no second copy is
 * written. As revive_copy. */
static int missing_copy_back(backup_sql *sq, bd_store *store, const backup_item *it, found_list *found)
{
    sqlite3_stmt *q = sql_get(sq, SQL_MISSING);
    int back = 0;
    if (!q) return 0;
    sqlite3_bind_int64(q, 1, it->version_id);
    sqlite3_bind_int64(q, 2, store->media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        const char *rel = (const char *)sqlite3_column_text(q, 1);
        back = rel ? revive_copy(sq->cat, store, sqlite3_column_int64(q, 0), it->version_id, rel,
                                 sqlite3_column_int64(q, 2), sqlite3_column_int(q, 3), it->hash,
                                 store->hide_names ? it->orig : rel, 1, found)
                   : 0;
    }
    sql_done(q);
    return back;
}

/* Does the drive ignore letter case in names (Windows, FAT, exFAT)? Asked
 * once: its BRODALF folder is there under another case too, or not. */
static int ignores_case(bd_store *store)
{
    if (!store->case_known) {
        char *dir = store->ops->local_path ? store->ops->local_path(store, "") : NULL, *other = bd_strdup(dir ? dir : "");
        for (char *p = other; p && *p; p++)
            *p = (char)(islower((unsigned char)*p) ? toupper((unsigned char)*p) : tolower((unsigned char)*p));
        /* From the end up, the longest part that names no more than
         * BRODALF's own folders: the folders above may be on another disk. */
        size_t keep = 0;
        if (dir && other) {
            int slashes = 0;
            for (keep = strlen(dir); keep > 0; keep--)
                if ((dir[keep - 1] == '/' || dir[keep - 1] == '\\') && keep < strlen(dir) && ++slashes == 2) break;
            memcpy(other, dir, keep);
        }
        store->case_known = dir && other && keep && bd_same_file(dir, other) == 1 ? 1 : 2;
        free(dir);
        free(other);
    }
    return store->case_known == 1;
}

/* Work out where the copy goes on this drive. 1 if *p says so; 0 if
 * the file is done with on this drive (failed, or already there: then kept
 * in found, counted once flushed). A copy found gone from the drive is
 * added to marks, to be recorded as missing once the backup ends with the
 * drive still there. found has room for one more. */
static int disk_full(int e);
static const char *dest_error_text(int e, char *buf, size_t cap);

/* Why a copy could not be written to the drive, for its line: what the
 * drive said, or the system's error e; a drive that has no room left is
 * full, whatever the write said (critique 0.21.0, 39: each line had no
 * reason when the drive filled up during a backup). "" when nothing says. */
static const char *copy_fail_why(bd_store *store, int e, char *buf, size_t cap)
{
    if (disk_full(e)) store->disk_full = 1;
    if (store->err[0]) return store->err;
    if (!e && store->disk_full) return dest_error_text(ENOSPC, buf, cap);
    int64_t total = 0, free_bytes = -1;
    if (disk_full(e) || (store->ops->space && store->ops->space(store, &total, &free_bytes) == 0 && free_bytes >= 0 &&
                         free_bytes < 1024 * 1024)) {
        store->disk_full = 1;
        return dest_error_text(ENOSPC, buf, cap);
    }
    return e ? dest_error_text(e, buf, cap) : "";
}

/* 1 when the usual place of a copy cannot take a file: a folder is there,
 * or a folder it is in is a file on the drive. The file or folder was the
 * other kind when its earlier copies were made (U03): what is on the drive
 * stays as it is, and the copy goes alongside, under .versions. */
static int kind_blocked(bd_store *store, const char *rel)
{
    char *local = store->ops->local_path ? store->ops->local_path(store, rel) : NULL;
    char *top = store->ops->local_path ? store->ops->local_path(store, "") : NULL;
    int blocked = 0;
    if (local && top) {
        bd_stat_t st;
        if (bd_stat(local, &st) == 0 && st.is_dir) blocked = 1;
        size_t tl = strlen(top);
        for (char *e = local + strlen(local); !blocked && e > local + tl;) {
            while (e > local + tl && *e != '/' && *e != '\\') e--;
            if (e <= local + tl) break;
            char keep = *e;
            *e = '\0';
            if (bd_stat(local, &st) == 0 && st.is_file && !st.is_link) blocked = 1;
            *e = keep;
            e--;
        }
    }
    free(local);
    free(top);
    return blocked;
}

/* This version's copy at from was found damaged by a check (bad 1), or could
 * not be read (2): moved aside,
 * whole, to .versions as <name>.damaged<ext>, so that the good copy goes
 * back to its place. Written alongside, it would leave the damaged file
 * where anyone copying the drive by hand (or following the recovery sheet)
 * takes it. Nothing is deleted or changed. 1 when from is free; 0 when the
 * move cannot be done: the good copy goes alongside. A cut after the move
 * leaves the place empty and the copy recorded there (damaged), and it is
 * written again there next time. */
static int damaged_aside(backup_sql *sq, bd_store *store, const backup_item *it, const char *main_rel, const char *from, int bad, int sealed,
                         const char *shown, bd_log_fn log, void *log_ctx)
{
    char *aside = tagged_free_path(sq, store, main_rel, "damaged");
    int mv = aside ? store->ops->move(store, from, aside, 0) : -1;
    if (mv == 0) {
        if (!sealed) bd_plain_left_add(sq->cat, it->version_id, store->media_id, aside);
        bd_logf(log, log_ctx, bad == 2 ? "the copy that could not be read was moved aside, under .versions, to make room for a good one: %s"
                                       : "the copy found damaged was moved aside, under .versions, to make room for a good one: %s", shown);
    } else if (mv == -2) {
        bd_logf(log, log_ctx, bad == 2 ? "the drive did not confirm that the unreadable copy of %s was moved aside; the good copy goes alongside it"
                                       : "the drive did not confirm that the damaged copy of %s was moved aside; the good copy goes alongside it",
                shown);
    } else {
        bd_logf(log, log_ctx, bad == 2 ? "cannot move the unreadable copy of %s aside%s%s; the good copy goes alongside it"
                                       : "cannot move the damaged copy of %s aside%s%s; the good copy goes alongside it", shown,
                aside ? ": " : "", aside ? store->err : "");
    }
    free(aside);
    return mv == 0;
}

/* The place under .versions where this version's own copy was found damaged,
 * free now for the good one; NULL when there is none, or it is not free. */
static char *damaged_alongside(backup_sql *sq, bd_store *store, const backup_item *it, const char *main_rel, const char *main_disk, int sealed,
                               bd_log_fn log, void *log_ctx)
{
    char *at = NULL;
    sqlite3_stmt *q = sql_get(sq, SQL_OWN_BAD);
    if (!q) return NULL;
    sqlite3_bind_int64(q, 1, it->version_id);
    sqlite3_bind_int64(q, 2, store->media_id);
    sqlite3_bind_int(q, 3, sealed ? 1 : 0);
    sqlite3_bind_text(q, 4, main_disk, -1, SQLITE_STATIC);
    int bad = 1;
    if (sqlite3_step(q) == SQLITE_ROW) {
        at = bd_strdup((const char *)sqlite3_column_text(q, 0));
        bad = sqlite3_column_int(q, 1);
    }
    sql_done(q);
    if (!at) return NULL;
    bd_remote_stat st;
    int there = store->ops->stat(store, at, &st);
    if (there == 1 || (there == 0 && damaged_aside(sq, store, it, main_rel, at, bad, sealed, store->hide_names ? it->orig : at, log, log_ctx))) return at;
    free(at);
    return NULL;
}

static int dest_place(backup_sql *sq, bd_store *store, const uint8_t *key, backup_item *it, pending_copy *p,
                      bd_copy_marks *marks, found_list *found, bd_backup_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_catalog *cat = sq->cat;
    int64_t media_id = store->media_id;
    memset(p, 0, sizeof(*p));
    p->it = it;
    p->orig = it->orig;
    p->file.h = -1;
    p->key = key;
    p->packs = store->packs;
    p->sealed = key != NULL;
    const char *src = it->orig;
    store->err[0] = '\0'; /* not what it said of an earlier file */
    int back = it->held ? missing_copy_back(sq, store, it, found) : 0;
    if (back) {
        if (back < 0) stats->files_failed++;
        return 0;
    }
    char *main_rel = main_rel_path(store, it, key != NULL);
    char *main_disk = main_rel ? on_drive(store, main_rel) : NULL; /* the same, as on the drive */
    if (!main_disk) { free(main_rel); stats->files_failed++; goto drop; }

    /* What is at the usual place now, and what the catalog says is there. */
    bd_remote_stat dst_st;
    int nothing = store->ops->nothing_at && store->ops->nothing_at(store, main_disk);
    int there = nothing ? 1 : store->ops->stat(store, main_disk, &dst_st);
    if (there < 0) {
        stats->files_failed++;
        bd_logf(log, log_ctx, "cannot look at %s: %s", main_rel, store->err);
        free(main_rel);
        free(main_disk);
        goto drop;
    }
    int64_t row_copy = 0, row_version = 0, row_size = 0;
    int row_missing = 0, row_sealed = 0, row_bad = 0;
    char row_hash[BD_HASH_HEX_LEN + 1] = "";
    sqlite3_stmt *q = sql_get(sq, SQL_AT_PATH);
    if (q) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_text(q, 2, main_disk, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) {
            row_copy = sqlite3_column_int64(q, 0);
            row_version = sqlite3_column_int64(q, 1);
            row_missing = sqlite3_column_int(q, 2);
            row_size = sqlite3_column_int64(q, 3);
            row_sealed = sqlite3_column_int(q, 4);
            snprintf(row_hash, sizeof(row_hash), "%s", (const char *)sqlite3_column_text(q, 5));
            row_bad = sqlite3_column_int(q, 6);
        }
        sql_done(q);
    }
    /* An older version's copy marked missing is back at its place: it
     * counts again (this version still goes alongside it). */
    if (there == 0 && row_copy && row_missing && row_version != it->version_id)
        revive_copy(cat, store, row_copy, row_version, main_disk, row_size, row_sealed, row_hash, main_rel, 0, found);

    int use_main = 0;
    int blocked = !row_copy && !nothing && kind_blocked(store, main_disk);
    if (there == 1 && row_copy && row_version != it->version_id && row_missing) {
        /* The usual place is empty and the older version's copy recorded
         * there is known to be gone (the drive was wiped and set up again,
         * say): the place is free, so the file's contents now go there,
         * where anyone copying the drive by hand finds them, not under
         * .versions (critique 0.21.0, 8). The older version's record,
         * still missing, moves to the name it would have alongside;
         * nothing on the drive is overwritten, moved or deleted. */
        char *aside = alongside_path(sq, store, main_rel, row_version);
        sqlite3_stmt *u = NULL;
        if (aside && sqlite3_prepare_v2(cat->db, "UPDATE copies SET path_on_media=?1 WHERE id=?2 AND state='missing'", -1, &u,
                                        NULL) == SQLITE_OK) {
            sqlite3_bind_text(u, 1, aside, -1, SQLITE_STATIC);
            sqlite3_bind_int64(u, 2, row_copy);
            int own = bd_txn_begin(cat), moved = sqlite3_step(u) == SQLITE_DONE && sqlite3_changes(cat->db) == 1;
            sqlite3_reset(u);
            if (bd_txn_end(cat, own, moved) == 0) {
                use_main = 1;
                row_copy = 0;
            }
        }
        sqlite3_finalize(u);
        free(aside);
    }
    if (use_main) {
        /* As above. */
    } else if (there == 1) {
        if (row_copy && row_version != it->version_id) {
            /* The catalog says another version's copy is here, but it is
             * gone from the drive. Keep the record, to be marked missing if
             * the drive is still there when the backup ends; the new copy
             * goes alongside. */
            if (!row_missing) {
                if (bd_copy_marks_add(marks, row_copy, media_id, 0, 0) != 0) {
                    stats->files_failed++;
                    free(main_rel);
                    free(main_disk);
                    goto drop;
                }
                bd_logf(log, log_ctx, "an older copy is gone from the drive: %s", main_rel);
            }
        } else {
            use_main = 1;
            /* Its damaged copy was moved aside by a backup that then
             * could not write the good one. */
            if (row_copy && row_bad) p->repaired = 1;
        }
    } else if (row_copy && row_bad && row_version == it->version_id) {
        /* This version's own copy is here, and a check found it damaged. */
        if (damaged_aside(sq, store, it, main_rel, main_disk, row_bad, row_sealed, store->hide_names ? it->orig : main_rel, log, log_ctx)) {
            use_main = 1;
            p->repaired = 1;
        }
    } else if (!row_copy && !blocked && !tracked_by_case(sq, media_id, it, main_disk) &&
               !(ignores_case(store) && path_claimed(sq, media_id, main_disk))) {
        /* (Not the copy of another file of the backup root whose name
         * differs only in letter case, on a drive that ignores it: that
         * one stays, and this one goes alongside.) */
        /* A file the catalog does not know, probably written by a backup
         * whose catalog was never saved. If it is exactly this version, it
         * is adopted instead of copying; if it is an earlier version of
         * the file that has no copy here (the file changed since), it is
         * adopted as that version's copy, and this one goes alongside.
         * Either is recorded once flushed (found). */
        char hash[BD_HASH_HEX_LEN + 1];
        int read_back = 0, kept = 0;
        const char *shown = store->hide_names ? it->orig : main_rel;
        if (drive_file_hash(store, main_disk, key, hash, &read_back) == 0) {
            if (strcmp(hash, it->hash) == 0) {
                if (found_add(found, it->version_id, 0, main_disk, &dst_st, key != NULL, read_back, 1, shown) != 0)
                    stats->files_failed++;
                free(main_rel);
                free(main_disk);
                goto drop;
            }
            int64_t older = older_version_with(cat, it, media_id, hash);
            if (older > 0 && found_add(found, older, 0, main_disk, &dst_st, key != NULL, read_back, 0, shown) == 0) {
                kept = 1;
                bd_logf(log, log_ctx, "an earlier version's copy, left by a backup cut short, is at %s; it is kept as that version's",
                        main_rel);
            }
        }
        if (!kept && forgotten_copy_at(cat, media_id, main_disk))
            bd_logf(log, log_ctx, "the copy of a file you stopped tracking is at %s; it is left alone, and the new file goes"
                                  " alongside", main_rel);
        else if (!kept)
            bd_logf(log, log_ctx, "a file this catalog does not know is at %s (left by a backup cut short, or not BRODALF's);"
                                  " it is left alone", main_rel);
    }
    if (blocked) use_main = 0; /* alongside, as for an older version's copy there */
    if (use_main) {
        p->dest_rel = main_disk;
        free(main_rel);
    } else {
        p->dest_rel = damaged_alongside(sq, store, it, main_rel, main_disk, key != NULL, log, log_ctx);
        if (p->dest_rel) p->repaired = 1;
        else p->dest_rel = alongside_path(sq, store, main_rel, it->version_no);
        p->alongside = !p->repaired;
        free(main_rel);
        free(main_disk);
        if (!p->dest_rel) {
            stats->files_failed++;
            bd_logf(log, log_ctx, "cannot find a free name on the drive for %s: %s", src, store->err);
            goto drop;
        }
    }
    return 1;

drop:
    pending_free(p);
    return 0;
}

/* Open the temp file (<dest>.brodalf-tmp) of a copy dest_place found a
 * place for. 1 if *p is ready to be written; 0 if it cannot be (said and
 * counted). */
static int dest_open(backup_sql *sq, bd_store *store, pending_copy *p, const temp_waiting *waiting, bd_backup_stats *stats,
                     bd_log_fn log, void *log_ctx)
{
    const char *src = p->orig;
    /* Made new, never one already there (see new_temp). One there is
     * removed only if it is a temp file left by a copy that stopped before,
     * as it was always written over: not one of this run's copies waiting
     * under a name that differs only in letter case, and not one the
     * catalog may know as a copy (leftover_ours). */
    int cleared = 0, open_err = 0, brief = 0;
    for (int i = 0; i < 1000 && !p->out; i++) {
        free(p->tmp_rel);
        free(p->local_tmp);
        p->local_tmp = NULL;
        p->tmp_rel = brief ? bd_temp_name_short(p->dest_rel, i) : bd_temp_name(p->dest_rel, i);
        errno = 0;
        if (!p->tmp_rel || !(p->local_tmp = store->ops->staging_path(store, p->tmp_rel))) {
            open_err = errno;
            break;
        }
        errno = 0;
        p->out = bd_fopen_new(p->local_tmp);
        /* Kept apart: the look at whether the file there is a leftover
         * reads the drive and the catalog, which set errno, and a temp
         * file kept (one a check may yet put in place) must lead to the
         * next name, not end the copy. */
        int err = errno;
        if (!p->out && err == EEXIST && !cleared && !waiting->is_waiting(waiting->ctx, p->local_tmp) &&
            leftover_ours(sq, store, p->tmp_rel) && clear_leftover(p->local_tmp)) {
            cleared = 1;
            errno = 0;
            p->out = bd_fopen_new(p->local_tmp);
            err = errno;
        }
        open_err = p->out ? 0 : err;
        if (!p->out && err == ENAMETOOLONG && !brief) { /* a drive with a lower limit */
            brief = 1;
            i = -1;
            continue;
        }
        if (!p->out && err != EEXIST) break;
    }
    if (!p->out) {
        stats->files_failed++;
        char wb[64];
        const char *why = copy_fail_why(store, open_err == EEXIST ? 0 : open_err, wb, sizeof(wb));
        /* A drive that went away is said gone once (critique 0.23.0, U78). */
        if (bd_media_present(sq->cat, store->media_id))
            bd_logf(log, log_ctx, "cannot copy %s to the drive%s%s", src, why[0] ? ": " : "", why);
        /* Kept for the drive, unless something is written there after all
         * (critique 0.23.0, U160). */
        if (open_err == EROFS || open_err == EACCES || open_err == EPERM) stats->drive_read_only = open_err;
        pending_free(p);
        return 0;
    }
    if (p->packs) bd_file_set_compressed(p->out, 0); /* until all of it is written (dest_written) */
    return 1;
}

/* A file changed while it was being copied: how many times now, in this
 * backup and earlier ones (kept in the catalog, so a backup from the
 * command line, a run of its own, knows it too). */
static int note_copy_changed(bd_catalog *cat, const char *path)
{
    sqlite3_stmt *q;
    int times = 1;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT INTO copy_changed(path, times) VALUES(?1,1)"
                           " ON CONFLICT(path) DO UPDATE SET times=times+1 RETURNING times",
                           -1, &q, NULL) != SQLITE_OK)
        return times;
    sqlite3_bind_text(q, 1, path, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) times = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return times;
}

/* Whether any file changed while it was copied, in a backup before. */
static int any_copy_changed(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int any = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM copy_changed)", -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW) any = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return any;
}

/* The file was copied as it was read: a change during an earlier copy of
 * it no longer counts toward "another program keeps writing it". */
static void forget_copy_changed(bd_catalog *cat, const char *path)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM copy_changed WHERE path=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_text(q, 1, path, -1, SQLITE_STATIC);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

/* What was read of the file (hash) is not the version on record. Is it
 * damaged where it is: its size, modified and change time as the last scan
 * found them, and the same wrong contents when read again? Then it is
 * listed with the files a damage scan finds. Else it changed (critique
 * 0.26.0, 14). */
static int damaged_on_pc(bd_catalog *cat, const backup_item *it, const char *path, const char *hash)
{
    bd_stat_t st;
    if (it->read_from || bd_stat(path, &st) != 0 || !st.is_file || st.size != it->node_size || st.mtime_ns != it->node_mtime)
        return 0;
    sqlite3_stmt *q;
    int64_t kept = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT ctime_ns FROM nodes WHERE id=? AND ctime_ns IS NOT NULL", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, it->node_id);
    if (sqlite3_step(q) == SQLITE_ROW) kept = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    /* On Windows bd_stat does not give it. */
    int64_t now = bd_change_time_as(st.ctime_ns ? st.ctime_ns : bd_change_time(path));
    if (kept < 0 || (kept && now && kept != now)) return 0;
    /* A program that has it open to write may have changed it with the date
     * to follow. */
    if (bd_open_to_write_elsewhere(path) == 1) return 0;
    char again[BD_HASH_HEX_LEN + 1];
    if (bd_hash_file(path, NULL, again, NULL) != 0 || strcmp(again, hash) != 0) return 0;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO damaged_files(node_id, version_id, found_hash, found_ms) VALUES(?1,?2,?3,?4)"
                                    " ON CONFLICT(node_id) DO UPDATE SET version_id=excluded.version_id,"
                                    " found_hash=excluded.found_hash, found_ms=excluded.found_ms",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, it->node_id);
    sqlite3_bind_int64(q, 2, it->version_id);
    sqlite3_bind_text(q, 3, hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 4, bd_now_ms());
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    return rc == SQLITE_DONE;
}

/* The copy is written (rc and failed from bd_hash_copy_multi): give it the
 * file's modified time and close it, and keep it only if what was read
 * is the version being backed up. 1 if it waits to be synced, 0 dropped,
 * 2 dropped because the job was stopped. */
static int dest_written(bd_store *store, pending_copy *p, int rc, int failed, int64_t bytes, const char *hash,
                        bd_backup_stats *stats, int *in_use_noted, roots_gone *rg, bd_catalog *cat, bd_log_fn log,
                        void *log_ctx)
{
    const backup_item *it = p->it;
    /* After the last write. The copy's own time on the drive is recorded
     * after the rename (record_copy), so the quick check compares like with
     * like whether this worked or not. */
    /* The last bytes wait in the buffer: written here, where a full drive
     * is seen. Setting the time would write them and lose the error. */
    int close_err = 0, closed = 1;
    if (rc == 0 && !failed) {
        errno = 0;
        if (fflush(p->out) != 0) { closed = 0; close_err = errno; }
        else {
            if (p->packs && !p->sealed && bd_file_packs(it->read_from ? it->read_from : it->orig, it->node_size)) bd_file_set_compressed(p->out, 1);
            bd_set_mtime(p->out, it->node_mtime);
        }
    }
    errno = 0;
    if (fclose(p->out) != 0 && closed) { closed = 0; close_err = errno; }
    p->out = NULL;
    int keep = 0;
    if (rc == -4) {
        /* Stopped halfway: the partial copy is removed below. */
    } else if (rc == -1) {
        stats->files_failed++;
        if (bd_open_was_in_use()) {
            stats->files_in_use++;
            if (!*in_use_noted) {
                bd_note_in_use(cat, p->orig, it->node_size);
                bd_logf(log, log_ctx, "in use by another program, skipped: %s", p->orig);
                *in_use_noted = 1;
            }
        } else if (it->efs) {
            bd_logf(log, log_ctx, BD_WHY_EFS_UNREADABLE, p->orig);
        } else if (!root_gone(rg, it, log, log_ctx)) {
            bd_logf(log, log_ctx, "cannot read %s", p->orig);
        }
    } else if (failed || !closed) {
        stats->files_failed++;
        char wb[64];
        const char *why = copy_fail_why(store, close_err, wb, sizeof(wb));
        /* A drive that went away is said gone once, by the caller, not as a
         * file it could not take (critique 0.23.0, U78). */
        if (bd_media_present(cat, store->media_id))
            bd_logf(log, log_ctx, "cannot copy %s to the drive%s%s", p->orig, why[0] ? ": " : "", why);
    } else if (strcmp(hash, it->hash) != 0) {
        stats->files_failed++;
        /* Once is a file saved during the backup. Again and again is a file
         * another program keeps writing (a virtual machine's disk, a mail
         * store): like a file in use, a shadow copy can back it up. */
        if (!*in_use_noted && damaged_on_pc(cat, it, p->orig, hash)) {
            forget_copy_changed(cat, p->orig);
            bd_logf(log, log_ctx, "damaged on this PC, or changed with its dates kept: not copied (its size and dates are as the last scan found them, "
                                  "its contents are not): %s", p->orig);
            *in_use_noted = 4;
        }
        if (!*in_use_noted) {
            if (note_copy_changed(cat, p->orig) >= 2) {
                bd_note_in_use(cat, p->orig, it->node_size);
                bd_logf(log, log_ctx, "changed while copying again, so another program keeps writing it: %s", p->orig);
                *in_use_noted = 3;
            } else {
                bd_logf(log, log_ctx, "changed while copying, scan again: %s", p->orig);
                *in_use_noted = 2;
            }
        }
        if (*in_use_noted == 4) stats->files_damaged++;
        else if (*in_use_noted == 3) stats->files_in_use++;
        else stats->files_changed_copying++;
    } else {
        keep = 1;
    }
    if (!keep) {
        bd_remove(p->local_tmp);
        store->ops->remove(store, p->tmp_rel); /* only its own half-written temp file */
        pending_free(p);
        return rc == -4 ? 2 : 0;
    }
    p->bytes = bytes;
    return 1;
}

/* The copy's data is on the drive: give it its name and record it. */
/* A copy that has its own name on the drive: record it. known: its size
 * and time there, when its flush told them. */
static void backup_record(backup_sql *sq, bd_store *store, pending_copy *p, const bd_remote_stat *known, bd_backup_stats *stats,
                          bd_log_fn log, void *log_ctx)
{
    const backup_item *it = p->it;
    const char *shown = store->hide_names ? p->orig : p->dest_rel;
    bd_remote_stat new_st;
    if (known) new_st = *known;
    if ((!known && store->ops->stat(store, p->dest_rel, &new_st) != 0) ||
        record_copy(sq, it->version_id, store->media_id, p->dest_rel, &new_st, p->sealed, 0, it->held) != 0) {
        stats->files_failed++;
        note_db_error(sq);
        /* A database that went away takes none of them: the job stops, and
         * that is said once. */
        if (!bd_db_broken(sq->cat)) bd_logf(log, log_ctx, "copied %s but could not record it: %s", shown, sqlite3_errmsg(sq->cat->db));
        return;
    }
    stats->files_copied++;
    stats->bytes_copied += p->bytes;
    if (it->efs && !p->sealed) stats->files_efs_plain++;
    if (p->alongside) stats->copies_alongside++;
    if (p->repaired) {
        stats->copies_repaired++;
        bd_logf(log, log_ctx, "repaired: a good copy is back in the place of the damaged one: %s", shown);
    }
}

/* A copy in a group that could not be written. When the drive itself is
 * gone, every copy in the group fails: dest_flush then says so once, so no
 * line is said for each (UX review 0.19.0, 20); the copies are counted as
 * failed all the same. Whether it is there is asked at the 1st, 2nd, 4th,
 * 8th... failure in the group. 1: say the failure. */
typedef struct { int failures; int gone; } group_fails;

static int say_failure(backup_sql *sq, bd_store *store, group_fails *gf)
{
    if (!gf) return 1;
    gf->failures++;
    if (!gf->gone && (gf->failures & (gf->failures - 1)) == 0 && !bd_media_present(sq->cat, store->media_id)) gf->gone = 1;
    return !gf->gone;
}

/* Something is at the copy's name on the drive by now: a name of its own
 * alongside, under .versions. 0, or -1 when there is none. */
static int dest_alongside(backup_sql *sq, bd_store *store, pending_copy *p)
{
    char *main_rel = main_rel_path(store, p->it, p->sealed);
    char *other = main_rel ? alongside_path(sq, store, main_rel, p->it->version_no) : NULL;
    free(main_rel);
    if (!other) return -1;
    free(p->dest_rel);
    p->dest_rel = other;
    p->alongside = 1;
    return 0;
}

static void backup_finish(backup_sql *sq, bd_store *store, pending_copy *p, bd_backup_stats *stats, bd_log_fn log,
                          void *log_ctx, group_fails *gf)
{
    const char *tmp_rel = p->tmp_rel;
    bd_remote_stat new_st;
    if (p->failed) {
        stats->files_failed++;
        if (say_failure(sq, store, gf)) {
            char wb[64];
            const char *why = copy_fail_why(store, 0, wb, sizeof(wb));
            bd_logf(log, log_ctx, "cannot write the copy of %s to the drive%s%s", p->orig, why[0] ? ": " : "", why);
        }
        store->ops->remove(store, tmp_rel);
        return;
    }
    if (store->ops->upload(store, p->local_tmp, tmp_rel, &new_st) != 0) {
        stats->files_failed++;
        if (say_failure(sq, store, gf)) bd_logf(log, log_ctx, "cannot copy %s to the drive: %s", p->orig, store->err);
        store->ops->remove(store, tmp_rel);
        return;
    }
    /* Never over anything: if something is at that name by now, the copy
     * goes alongside. */
    int mv = store->ops->move(store, tmp_rel, p->dest_rel, 0);
    for (int round = 0; mv == 1 && round < 200 && dest_alongside(sq, store, p) == 0; round++)
        mv = store->ops->move(store, tmp_rel, p->dest_rel, 0);
    const char *shown = store->hide_names ? p->orig : p->dest_rel; /* hidden names mean nothing to the user */
    if (mv != 0) {
        stats->files_failed++;
        if (mv != 1 && !say_failure(sq, store, gf)) {
            /* the drive is gone: said once */
        } else if (mv == 1) bd_logf(log, log_ctx, "something else is at %s on the drive, and no free name was found beside it; it is left alone", shown);
        else if (mv == -2)
            bd_logf(log, log_ctx, "the drive did not confirm that %s was written; it is not counted as backed up", shown);
        else bd_logf(log, log_ctx, "cannot finish writing %s: %s", shown, store->err);
        /* Renamed but not confirmed: the copy is there, for the next
         * backup to adopt; its temp name is gone. */
        if (mv != -2) store->ops->remove(store, tmp_rel);
        return;
    }
    backup_record(sq, store, p, NULL, stats, log, log_ctx);
}

/* Sync a group of written copies, then rename each into place and record
 * it, then sync the folders that got new names. Syncing many small files
 * together instead of one by one is much faster, and no copy is renamed
 * into place or recorded before its data is on the drive. */
void (*bd_test_before_settle)(void *ctx) = NULL;
void *bd_test_before_settle_ctx = NULL;

/* The settled copy's size and time, when known. */
static const bd_remote_stat *settled_stat(const bd_settle_item *v, bd_remote_stat *st)
{
    if (!v->known) return NULL;
    st->size = v->size;
    st->mtime_ns = v->mtime_ns;
    return st;
}

/* Flush the group's data, name each and flush the names, all at once (the
 * store's settle): what the group's results are read from after. This part
 * touches nothing but the drive and the group, so several drives do it at a
 * time, each on a thread. v: n zeroed items, NULL when out of memory; -1:
 * nothing was done. */
static int group_settle(bd_store *store, pending_copy *group, bd_settle_item *v, size_t n)
{
    if (!v || !store->ops->settle) return -1;
    for (size_t i = 0; i < n; i++) {
        v[i].from = group[i].tmp_rel;
        v[i].to = group[i].dest_rel;
        v[i].file = &group[i].file;
    }
    return store->ops->settle(store, v, n);
}

/* What came of the group's flush: record each copy that has its name.
 * settled: group_settle's answer (not 0: one by one, now). */
static void sync_group(backup_sql *sq, bd_store *store, pending_copy *group, bd_settle_item *v, int settled, size_t n,
                       bd_backup_stats *stats, bd_log_fn log, void *log_ctx)
{
    if (n == 0) return;
    group_fails gf = {0, 0};
    if (settled == 0) {
        enum { RECORDED = 9 };
        bd_remote_stat st;
        /* Something is at the name of one by now: a copy of this group or
         * the one before whose name differs only in letter case, on a drive
         * that ignores it, or a file put there meanwhile. The first keeps
         * the name, and the others go alongside, in the same backup: once
         * the names given are recorded, those left are given one of their
         * own, as often as it takes. */
        for (int round = 0; round < 200; round++) {
            size_t k = 0;
            for (size_t i = 0; i < n; i++) {
                if (v[i].result == 1) k++;
                else if (v[i].result == 0) {
                    backup_record(sq, store, &group[i], settled_stat(&v[i], &st), stats, log, log_ctx);
                    v[i].result = RECORDED;
                }
            }
            bd_settle_item *w = k ? calloc(k, sizeof(*w)) : NULL;
            size_t *at = k ? calloc(k, sizeof(*at)) : NULL, m = 0;
            for (size_t i = 0; i < n && w && at; i++) {
                if (v[i].result != 1 || dest_alongside(sq, store, &group[i]) != 0) continue;
                w[m].from = group[i].tmp_rel;
                w[m].to = group[i].dest_rel;
                at[m++] = i;
            }
            int done = m && store->ops->settle(store, w, m) == 0;
            for (size_t j = 0; j < m && done; j++) v[at[j]] = w[j];
            free(w);
            free(at);
            if (!done) break;
        }
        for (size_t i = 0; i < n; i++) {
            pending_copy *p = &group[i];
            const char *shown = store->hide_names ? p->orig : p->dest_rel;
            int res = v[i].result, why = v[i].err;
            if (res == 0) {
                backup_record(sq, store, p, settled_stat(&v[i], &st), stats, log, log_ctx);
            } else if (res != RECORDED) {
                stats->files_failed++;
                if (res != 1 && !say_failure(sq, store, &gf)) {
                    /* the drive is gone: said once */
                } else if (res == 1)
                    bd_logf(log, log_ctx, "something else is at %s on the drive, and no free name was found beside it; it is left alone", shown);
                else if (res == -2)
                    bd_logf(log, log_ctx, "the drive did not confirm that %s was written; it is not counted as backed up", shown);
                else {
                    /* With the reason (critique 0.25.0, 57). */
                    char wb[200];
                    const char *w = why ? dest_error_text(why, wb, sizeof(wb)) : "";
                    /* Its temp file gone from a drive that is there: taken
                     * by another backup to the drive at the same time. */
                    if (why == ENOENT && bd_media_present(sq->cat, store->media_id))
                        bd_logf(log, log_ctx, "the copy of %s was gone from the drive before it got its name, perhaps taken by "
                                "another backup to it at the same time; back up again", p->orig);
                    else
                        bd_logf(log, log_ctx, "cannot write the copy of %s to the drive%s%s", p->orig, w[0] ? ": " : "", w);
                }
                if (res != -2) store->ops->remove(store, p->tmp_rel);
            }
            pending_free(p);
        }
        return;
    }
    /* No memory for the group, or a store that does not do it: one by one. */
    for (size_t i = 0; i < n; i++) {
        bd_new_file_close(&group[i].file);
        bd_fsync_paths(&group[i].local_tmp, 1, &group[i].failed);
    }
    char *last_dir = NULL;
    for (size_t i = 0; i < n; i++) {
        backup_finish(sq, store, &group[i], stats, log, log_ctx, &gf);
        char *local = group[i].failed ? NULL : store->ops->local_path(store, group[i].dest_rel);
        char *dir = local ? bd_rel_dirname(local) : NULL;
        if (dir && (!last_dir || strcmp(dir, last_dir) != 0)) {
            bd_fsync_dir(dir);
            free(last_dir);
            last_dir = dir;
        } else {
            free(dir);
        }
        free(local);
        pending_free(&group[i]);
    }
    free(last_dir);
}

/* ---- Backup roots a backup leaves out ------------------------------------ */

/* A backup copies only what a scan found in a root's own folder. Roots the
 * last scan held back (most of the files it knows there were not: another
 * folder with the same name), or whose folder cannot be found now, are left
 * out: reading the folder at their path would record its other files as
 * new versions of the root's. The roots a backup leaves out go in
 * temp.bk_out, those a preview or the Next backup list leaves out in
 * temp.pv_out (so a preview while a backup runs changes nothing for it).
 * temp.bk_order holds what a backup copies, in the order it copies it. */
static int backup_temp_tables(bd_catalog *cat)
{
    return bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS bk_out(source_id INTEGER PRIMARY KEY);"
                        "CREATE TEMP TABLE IF NOT EXISTS pv_out(source_id INTEGER PRIMARY KEY);"
                        "CREATE TEMP TABLE IF NOT EXISTS bk_order(seq INTEGER PRIMARY KEY, node_id INTEGER NOT NULL UNIQUE);");
}

/* Settings key prefix.<id> holds n while n > 0, and is taken away at 0;
 * the catalog is not touched when it already says so. */
static void root_out_note(bd_catalog *cat, const char *prefix, int64_t source_id, int64_t n)
{
    char key[48], now[24], want[24];
    snprintf(key, sizeof(key), "%s.%lld", prefix, (long long)source_id);
    int had = bd_setting_get(cat, key, now, sizeof(now));
    if (n > 0) {
        snprintf(want, sizeof(want), "%lld", (long long)n);
        if (!had || strcmp(now, want) != 0) bd_setting_set(cat, key, want);
        return;
    }
    if (!had) return;
    bd_setting_del(cat, key);
}

static int64_t root_out_noted(bd_catalog *cat, const char *what, int64_t source_id)
{
    char key[48], v[32];
    snprintf(key, sizeof(key), "%s.%lld", what, (long long)source_id);
    return bd_setting_get(cat, key, v, sizeof(v)) ? strtoll(v, NULL, 10) : 0;
}

int64_t bd_root_held(bd_catalog *cat, int64_t source_id, int64_t *files_new)
{
    *files_new = root_out_noted(cat, "held_new", source_id);
    return root_out_noted(cat, "held_root", source_id);
}

int bd_roots_replaced(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM sources WHERE active<>0", -1, &q, NULL) != SQLITE_OK) return 0;
    while (bd_row(cat, q)) {
        int64_t id = sqlite3_column_int64(q, 0);
        n += bd_root_replaced(root_out_noted(cat, "held_root", id), root_out_noted(cat, "held_new", id));
    }
    sqlite3_finalize(q);
    return n;
}

void bd_root_held_note(bd_catalog *cat, int64_t source_id, int64_t files_gone, int64_t files_new)
{
    root_out_note(cat, "held_root", source_id, files_gone);
    root_out_note(cat, "held_new", source_id, files_new);
}

int bd_root_replaced(int64_t files_gone, int64_t files_new) { return files_new >= 5 && files_new * 2 >= files_gone && files_gone > 0; }

void bd_root_skip_away_note(bd_catalog *cat, int64_t source_id, int64_t lines_away)
{
    root_out_note(cat, "held_move", source_id, lines_away);
}

const char *bd_root_out_text(bd_root_out_why why)
{
    switch (why) {
    case BD_ROOT_NOT_FOUND: return "its folder cannot be found";
    case BD_ROOT_WAITING: return "it waits for its disk to be plugged in";
    case BD_ROOT_HELD: return "the last scan did not find most or all of its files in the folder there"; /* 0.25.0, 31 */
    case BD_ROOT_NOT_SCANNED: return "it was not scanned yet where it is now; scan it first";
    case BD_ROOT_OTHER_DISK: return "another disk is there now than the one it was on, and may hold an older copy of it";
    case BD_ROOT_SKIP_AWAY:
        return "it was pointed at a folder where its files are not as they were, so its skip list cannot follow them";
    }
    return "";
}

/* The roots left out, into temp table `table` when given (emptied first),
 * each to fn and, with log, one line each saying why. Returns how many, or
 * -1 when the catalog cannot be read. */
static int64_t roots_left_out(bd_catalog *cat, int64_t source_id, const char *table, bd_root_left_out_fn fn, void *ctx,
                              bd_log_fn log, void *log_ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q, *ins = NULL;
    if (table) {
        /* A note for the view that asked: it changes no answer (bd_memo_key). */
        int64_t own = bd_own_begin(cat);
        char *sql = bd_sprintf("DELETE FROM temp.%s", table);
        int bad = !sql || backup_temp_tables(cat) != 0 || bd_exec(cat, sql) != 0;
        free(sql);
        sql = bad ? NULL : bd_sprintf("INSERT OR IGNORE INTO temp.%s(source_id) VALUES(?)", table);
        if (!sql || sqlite3_prepare_v2(cat->db, sql, -1, &ins, NULL) != SQLITE_OK) bad = 1;
        free(sql);
        bd_own_end(cat, own);
        if (bad) { sqlite3_finalize(ins); return -1; }
    }
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT s.id, s.name, s.path, ms.source_id IS NOT NULL, COALESCE(ms.files_gone,0),"
                           " EXISTS(SELECT 1 FROM settings w WHERE w.key='wait_disk.'||s.id),"
                           " COALESCE((SELECT CAST(h.value AS INTEGER) FROM settings h WHERE h.key='held_root.'||s.id),0),"
                           " COALESCE((SELECT CAST(h.value AS INTEGER) FROM settings h WHERE h.key='held_move.'||s.id),0),"
                           " COALESCE((SELECT CAST(h.value AS INTEGER) FROM settings h WHERE h.key='held_new.'||s.id),0),"
                           " EXISTS(SELECT 1 FROM settings cu WHERE cu.key='catch_up.'||s.id)"
                           " FROM sources s LEFT JOIN temp.missing_sources ms ON ms.source_id=s.id"
                           " WHERE s.active<>0 AND (?1=0 OR s.id=?1) ORDER BY s.name COLLATE NOCASE, s.id",
                           -1, &q, NULL) != SQLITE_OK) {
        sqlite3_finalize(ins);
        return -1;
    }
    sqlite3_bind_int64(q, 1, source_id);
    int64_t count = 0;
    int stop = 0;
    while (bd_row(cat, q)) {
        bd_root_left_out r;
        memset(&r, 0, sizeof(r));
        r.source_id = sqlite3_column_int64(q, 0);
        r.name = (const char *)sqlite3_column_text(q, 1);
        r.path = (const char *)sqlite3_column_text(q, 2);
        int in_session = sqlite3_column_int(q, 3), waits = sqlite3_column_int(q, 5);
        int64_t gone_now = sqlite3_column_int64(q, 4), gone_kept = sqlite3_column_int64(q, 6);
        int64_t lines_away = sqlite3_column_int64(q, 7);
        bd_stat_t st;
        int there = r.path && bd_stat(r.path, &st) == 0 && st.is_dir;
        /* Its disk is there but not its folder: it does not wait (U205). */
        if (waits && !there && bd_root_disk_there(cat, r.source_id, r.path)) waits = 0;
        if (there && bd_source_other_disk(cat, r.source_id)) r.why = waits ? BD_ROOT_WAITING : BD_ROOT_OTHER_DISK;
        else if (in_session && gone_now > 0) { r.why = BD_ROOT_HELD; r.files_gone = gone_now; }
        else if (in_session) r.why = there ? BD_ROOT_NOT_SCANNED : waits ? BD_ROOT_WAITING : BD_ROOT_NOT_FOUND;
        /* Pointed with root-move where its files are not as they were: held
         * by the scan until its skip list can follow them (critique 0.25.0,
         * 1), in every session. */
        else if (lines_away > 0 && there) { r.why = BD_ROOT_SKIP_AWAY; r.lines_away = lines_away; }
        else if (gone_kept > 0) { r.why = BD_ROOT_HELD; r.files_gone = gone_kept; }
        else if (!there) r.why = waits ? BD_ROOT_WAITING : BD_ROOT_NOT_FOUND;
        /* What is there now may be behind the last backup: a scan tells
         * (behind.c). */
        else if (sqlite3_column_int(q, 9)) r.why = BD_ROOT_NOT_SCANNED;
        else continue;
        if (r.why == BD_ROOT_HELD) r.files_new = sqlite3_column_int64(q, 8);
        count++;
        if (ins) {
            int64_t own = bd_own_begin(cat);
            sqlite3_reset(ins);
            sqlite3_bind_int64(ins, 1, r.source_id);
            sqlite3_step(ins);
            bd_own_end(cat, own);
        }
        if (log) {
            if (r.why == BD_ROOT_HELD)
                bd_logf(log, log_ctx, "backup root %s is left out of this backup: the last scan did not find %lld of its files "
                                      "in the folder there. Say where it is now, or scan again",
                        r.path ? r.path : "", (long long)r.files_gone);
            else if (r.why == BD_ROOT_SKIP_AWAY)
                bd_logf(log, log_ctx, "backup root %s is left out of this backup: it was pointed at a folder where its files are "
                                      "not as they were, so %lld of the lines in its skip list cannot follow them. Point it at "
                                      "the folder that holds its files, or change its skip list to leave them out where they are "
                                      "now, then scan",
                        r.path ? r.path : "", (long long)r.lines_away);
            else
                bd_logf(log, log_ctx, "backup root %s is left out of this backup: %s", r.path ? r.path : "", bd_root_out_text(r.why));
        }
        if (fn && !stop && fn(ctx, &r) != 0) stop = 1;
        if (stop && !ins) break;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(ins);
    return cat->reads_failed == reads ? count : -1;
}

typedef struct { int64_t *v; size_t n, cap; int failed; } id_list;

static int id_list_add(void *ctx, const bd_root_left_out *r)
{
    id_list *l = ctx;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 8;
        int64_t *p = realloc(l->v, cap * sizeof(*p));
        if (!p) { l->failed = 1; return 1; }
        l->v = p;
        l->cap = cap;
    }
    l->v[l->n++] = r->source_id;
    return 0;
}

int64_t bd_roots_left_out_ids(bd_catalog *cat, int64_t source_id, int64_t **ids)
{
    id_list l = {NULL, 0, 0, 0};
    *ids = NULL;
    if (roots_left_out(cat, source_id, NULL, id_list_add, &l, NULL, NULL) < 0 || l.failed) {
        free(l.v);
        return -1;
    }
    *ids = l.v;
    return (int64_t)l.n;
}

bd_status bd_list_roots_left_out(bd_catalog *cat, int64_t source_id, bd_root_left_out_fn fn, void *ctx, int64_t *count)
{
    int64_t n = roots_left_out(cat, source_id, NULL, fn, ctx, NULL, NULL);
    if (count) *count = n > 0 ? n : 0;
    return n < 0 ? bd_fail_db(cat, "list the backup roots left out") : BD_OK;
}

/* SQL_PLAIN_NOT_ENOUGH: in internal.h (encrypted-folders counts by it too,
 * critique 0.25.0, 29). */

/* The files a backup to one drive copies: no good copy of their current
 * version on it, and for an extra place only starred files. Roots no longer
 * backed up, and roots left out, are left out. Which that are follows from
 * their kinds (todo_kinds, bound to ?20); TODO_WHERE is what only the file
 * itself tells (nodes n; ?1 the drive). */
#define TODO_FROM " FROM json_each(?20) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value"
#define TODO_WHERE                                                                                      \
    " (" BD_SQL_FACT_ON("n", BD_FACT_GOOD_ON, "?1") "=0 OR EXISTS(SELECT 1 FROM copies c WHERE c.version_id=n.current_version_id" \
    "  AND c.media_id=?1 AND " SQL_PLAIN_NOT_ENOUGH("c", "n") "))"                                       \
    " AND NOT " BD_SQL_BEHIND("n")                                                                      \
    " AND (NOT EXISTS(SELECT 1 FROM media sm WHERE sm.id=?1 AND sm.secondary<>0) OR " BD_SQL_MARKED("stars", "n") ")"

typedef struct {
    int64_t source_id;    /* 0: all */
    const int64_t *media; /* the drives: what at least one of them needs */
    int n_media;
    int any_drive;        /* no drive: files with fewer than this many copies that count */
    int64_t *out;         /* roots left out */
    size_t n_out;
    int sealed;           /* some folder is set to be encrypted */
    int places;           /* one of the drives is an extra place */
} todo_ctx;

static int todo_want(void *ctx, const bd_facts *t, const bd_held *h)
{
    const todo_ctx *c = ctx;
    /* What is on this PC is not their last version: not copied until it is. */
    if (!h->active || h->f.deleted || !h->f.current || h->f.behind || (c->source_id && h->source_id != c->source_id)) return 0;
    /* Files no scan has read as they are now: bd_files_unread lists them. */
    if (c->any_drive) return !h->f.unread && h->f.copies_counted < c->any_drive;
    for (size_t i = 0; i < c->n_out; i++)
        if (c->out[i] == h->source_id) return 0;
    for (int i = 0; i < c->n_media; i++) {
        bd_drive_part p = bd_held_on(t, h, c->media[i]);
        if (!p.good || (c->sealed && !p.sealed)) return 1;
    }
    return 0;
}

static int one_row(bd_catalog *cat, const char *sql, int64_t id);

/* Those kinds, as a JSON list (to free), or NULL; *files how many files they
 * are, or -1 when it takes a look at each (TODO_WHERE). For drives, the
 * roots a backup leaves out are left out. */
static char *todo_kinds(bd_catalog *cat, const int64_t *media, int n, int64_t source_id, int any_drive, int64_t *files)
{
    todo_ctx c;
    memset(&c, 0, sizeof(c));
    c.source_id = source_id;
    c.media = media;
    c.n_media = n;
    c.any_drive = any_drive;
    if (!any_drive) {
        int64_t k = bd_roots_left_out_ids(cat, source_id, &c.out);
        if (k < 0) return NULL;
        c.n_out = (size_t)k;
        c.sealed = one_row(cat, "SELECT 1 FROM encrypt_paths WHERE ?1 LIMIT 1", 1);
        for (int i = 0; i < n; i++)
            if (one_row(cat, "SELECT 1 FROM media WHERE id=?1 AND secondary<>0", media[i])) c.places = 1;
    }
    bd_facts *t = bd_facts_get(cat);
    char *json = t ? bd_kinds_json(t, todo_want, &c) : NULL;
    if (json && files) *files = c.sealed || c.places ? -1 : bd_kinds_files(t, todo_want, &c, NULL);
    bd_facts_done(cat, t);
    free(c.out);
    return json;
}

/* The same for the drives in temp.bk_dests: what at least one of them
 * needs, the roots in temp.bk_out left out. ?1 backup root. */
#define TODO_MANY_COND                                                                                  \
    " n.is_dir=0 AND n.deleted=0 AND (?1=0 OR n.source_id=?1) AND " BD_SQL_ACTIVE("n")                  \
    " AND NOT EXISTS(SELECT 1 FROM temp.bk_out lo WHERE lo.source_id=n.source_id)"                       \
    " AND EXISTS(SELECT 1 FROM temp.bk_dests d WHERE (d.secondary=0 OR " BD_SQL_MARKED("stars", "n") ")" \
    "  AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=d.media_id AND c.state='ok'" \
    "   AND NOT " SQL_PLAIN_NOT_ENOUGH("c", "n") "))"

int64_t bd_reserve_bytes(bd_catalog *cat)
{
    return (int64_t)bd_option_get(cat, "reserve_mb") * 1024 * 1024;
}

int bd_room_for_copies(int64_t free_bytes, int64_t reserve_bytes, int64_t db_copy_bytes, int64_t *copies_left)
{
    if (copies_left) *copies_left = db_copy_bytes > 0 && free_bytes > 0 ? free_bytes / db_copy_bytes : 0;
    if (free_bytes < 0 || reserve_bytes <= 0 || db_copy_bytes <= 0) return BD_ROOM_OK;
    if (free_bytes < reserve_bytes) return BD_ROOM_NO_FILES;
    int64_t margin = reserve_bytes / 10;
    if (db_copy_bytes <= INT64_MAX / 20 && 20 * db_copy_bytes > margin) margin = 20 * db_copy_bytes;
    return free_bytes - reserve_bytes < margin ? BD_ROOM_NEARLY_FULL : BD_ROOM_OK;
}

enum { MAX_DESTS = 16 };

/* One drive a backup writes to. */
typedef struct {
    int64_t media_id;
    bd_store *store;
    int encrypted, secondary;
    char label[128];
    int64_t space_free, reserve; /* free space -1: unknown, no limit */
    int64_t budget;              /* an extra place's limit left; -1: none */
    bd_backup_stats *stats;
    pending_copy *group;  /* group_files() of them */
    size_t ng;
    int64_t group_bytes;
    struct small_files *files;
    const pending_copy *opening; /* the one of the group a temp file is made for now */
    struct write_run *run;                /* copies to write, to be handed to the writers */
    struct write_run *writing, *writing_last; /* handed over, in order */
    size_t nwriting;
    bd_crew *writers;
    bd_settle_item *settling;
    int settled;
    int64_t flush_failed; /* files that had failed when its flush began */
    size_t flush_had;     /* copies in it */
    int64_t job;
    bd_copy_marks marks; /* copies found gone from it, recorded at the end */
    found_list found;    /* copies found on it, recorded once flushed */
    bd_reread_list *reread; /* files read again, noted there (reread.c); NULL none yet */
    int gone;            /* it was unplugged or stopped answering: nothing more goes to it */
    int left_out;        /* ... and it is out of the list of drives still to copy to */
    int64_t max_file;            /* the biggest copy its file system holds; -1: no limit */
    int holes;                   /* its file system keeps holes in files (not FAT32 or exFAT) */
    int too_big_said;
    int64_t cluster;     /* its allocation unit: each copy takes a whole number of them */
    drive_folders folders; /* the folders there, and made by now */
    int full_said;       /* that it has no room for some files was said */
    int no_room;         /* at the start its free space was no more than what is kept free on it: nothing fits */
    int left_cleared;    /* its half-written files from copies that stopped were looked for, as room ran short (U08) */
} backup_dest;

/* Why the database could not be copied to a drive (not when the PC's own
 * file could not be saved, copy_not_saved), when it was the
 * drive's doing: the errno the write met (ENOSPC, EROFS, EACCES, EPERM),
 * or ENOSPC when the drive has less room left than the copy takes; 0 when
 * it was not the drive (critique 0.23.0, U62). */
static int catalog_copy_why(bd_catalog *cat, backup_dest *d)
{
    int e = bd_catalog_failed_on_disk(cat);
    if (e == ENOSPC || e == EROFS || e == EACCES || e == EPERM) return e;
#ifdef EDQUOT
    if (e == EDQUOT) return ENOSPC;
#endif
    /* The drive's store is closed by now: its folder, if it is plugged in. */
    int64_t total = 0, free_bytes = -1;
    bd_stat_t st;
    char *root = bd_connected_root(cat, d->media_id);
    if (root && bd_disk_space(root, &total, &free_bytes) == 0 && free_bytes >= 0 && bd_stat(cat->path, &st) == 0 &&
        free_bytes < st.size + 1024 * 1024)
        e = ENOSPC;
    else
        e = 0;
    free(root);
    return e;
}

/* A backup as it was before a batch, for a batch that could not be
 * recorded. */
typedef struct {
    bd_backup_stats stats[MAX_DESTS];
    int64_t budget[MAX_DESTS];
    int64_t last_id;
    int64_t lost_at; /* last_id of the batch gone through again already */
    int64_t files_read, prog_bytes, ahead_files, ahead_bytes;
} batch_before;

/* Wait for the database to take writes again (the disk it is
 * on was full), up to half a minute: 1 once it does, 0 not, or the job was
 * stopped. */
int bd_test_db_wait_ms = 30000;

static int db_takes_writes(bd_catalog *cat)
{
    for (int64_t until = bd_now_ms() + bd_test_db_wait_ms;;) {
        /* As much as a batch writes, and taken back. */
        int ok = bd_exec(cat, "CREATE TABLE IF NOT EXISTS room_probe(x)") == 0 &&
                 bd_exec(cat, "INSERT INTO room_probe VALUES(zeroblob(1000000))") == 0;
        ok = bd_exec(cat, "DROP TABLE IF EXISTS room_probe") == 0 && ok;
        if (ok) return 1;
        if (bd_db_broken(cat) || bd_catalog_lost(cat)) return 0; /* no room will help it */
        if (bd_cancelled(cat) || bd_now_ms() >= until) return 0;
        bd_sleep_ms(200);
    }
}

/* The last name of a path as the system takes it. */
static const char *last_name(const char *path)
{
    const char *name = bd_rel_basename(path);
#ifdef _WIN32
    const char *b = strrchr(name, '\\');
    if (b) name = b + 1;
#endif
    return name;
}

/* temp_waiting for a drive: the copies in its group not yet flushed. */
static int dest_temp_waiting(const void *ctx, const char *path)
{
    const backup_dest *d = ctx;
    /* By the last name first: thousands may wait. (Two folder names can
     * lead to one folder, so the rest of the path tells nothing.) */
    const char *name = last_name(path);
    int found = 0;
    for (size_t i = 0; i < d->ng && !found; i++) {
        const char *t = d->group[i].local_tmp;
        if (!t || &d->group[i] == d->opening) continue;
        const char *a = name, *b = last_name(t);
        while (*a && *b && (unsigned char)(*a | *b) < 0x80 && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
        if ((unsigned char)(*a | *b) < 0x80 && *a != *b) continue;
        int same = bd_same_file(path, t);
        /* One its writer has not made yet is not the file at path. */
        bd_stat_t st;
        if (same < 0) same = bd_stat_ex(t, &st) == 1 ? 0 : bd_same_file(path, t);
        found = same != 0;
    }
    return found;
}

/* The empty folders of the backup roots (?1: one root, 0 all) backed up
 * now: folders the last scan found with nothing in them that is backed
 * up. A copy makes the folders above it, so only these need making. */
#define EMPTY_FOLDERS_SQL                                                                               \
    "SELECT s.name, n.rel_path FROM nodes n JOIN sources s ON s.id=n.source_id"                         \
    " WHERE n.is_dir=1 AND n.deleted=0 AND (?1=0 OR n.source_id=?1) AND " BD_SQL_ACTIVE("n")            \
    " AND NOT EXISTS(SELECT 1 FROM temp.bk_out lo WHERE lo.source_id=n.source_id)"                       \
    " AND NOT EXISTS(SELECT 1 FROM nodes c WHERE c.source_id=n.source_id AND c.parent_id=n.id AND c.deleted=0)" \
    " ORDER BY n.id"

/* Make the empty folders on a drive whose names can be read, as they are
 * in the backup roots, so what is copied back off the drive by hand has
 * them too. Only what is not there yet is made: nothing on the drive is
 * removed or replaced, and a file where a folder would go is left alone.
 * A drive that hides names is left out (its folder names cannot be read,
 * and a restore makes them from the database), and so is an extra place,
 * which holds starred files only. */
static void make_empty_folders(bd_catalog *cat, bd_store *store, int64_t source_id, bd_backup_stats *stats, bd_log_fn log,
                               void *log_ctx)
{
    if (store->hide_names || !store->ops->local_path) return;
    /* Only while the database's own folder is still on the drive. */
    char *top = store->ops->local_path(store, "");
    bd_stat_t st;
    int there = top && bd_stat(top, &st) == 0 && st.is_dir;
    free(top);
    if (!there) return;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, EMPTY_FOLDERS_SQL, -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, source_id);
    int failed = 0;
    while (bd_row(cat, q) && !bd_cancelled(cat)) {
        const char *name = (const char *)sqlite3_column_text(q, 0), *rel = (const char *)sqlite3_column_text(q, 1);
        if (!name || !rel || !bd_stored_path_safe(rel) || !bd_stored_name_safe(name)) continue;
        char *plain = bd_sprintf("%s/%s", name, rel);
        char *path = plain ? store->ops->local_path(store, plain) : NULL;
        int rc = path ? bd_stat_ex(path, &st) : -1;
        if (rc == 1) {
            if (bd_mkdirs(path) == 0) stats->folders_made++;
            else if (failed++ < 20) bd_logf(log, log_ctx, "cannot make the empty folder %s on the drive", plain);
        }
        free(path);
        free(plain);
    }
    sqlite3_finalize(q);
}

static void say_gone(backup_dest *d, bd_log_fn log, void *log_ctx)
{
    if (d->gone) return;
    d->gone = 1;
    bd_logf(log, log_ctx, "\"%s\" stopped answering or was unplugged: nothing more is copied to it", d->label);
}

/* The drives still there: one that went is left out of what is still to
 * copy, and the backup goes on to the others. */
static int dests_left(bd_catalog *cat, backup_dest *dests, int n)
{
    int left = 0;
    for (int k = 0; k < n; k++) {
        backup_dest *d = &dests[k];
        if (!d->gone) {
            left++;
            continue;
        }
        if (d->left_out) continue;
        d->left_out = 1;
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "DELETE FROM temp.bk_dests WHERE media_id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, d->media_id);
            sqlite3_step(q);
            sqlite3_finalize(q);
        }
    }
    return left;
}

/* The room a copy of bytes takes on the drive: whole allocation units. */
static int64_t room_taken(const backup_dest *d, int64_t bytes)
{
    int64_t c = d->cluster > 1 ? d->cluster : 1;
    return bytes <= 0 ? 0 : (bytes + c - 1) / c * c;
}

/* How big the item's copy is: sealed copies are a little bigger than the
 * file. */
static int64_t copy_need(const backup_item *it, int sealed)
{
    return it->version_size + (sealed ? it->version_size / 1024 + 4096 : 0);
}

/* Whether the item's copy on the drive keeps its holes: a plain copy of a
 * file with holes, on a file system that keeps them. */
static int copy_holes(const backup_dest *d, const backup_item *it, int sealed)
{
    return !sealed && d->holes && it->data_bytes >= 0;
}

/* The room the copy takes on the drive (before allocation units): its
 * data alone when it keeps its holes. */
static int64_t copy_room(const backup_dest *d, const backup_item *it, int sealed)
{
    return copy_holes(d, it, sealed) ? it->data_bytes : copy_need(it, sealed);
}

/* With that of the folders made for it. */
static int64_t item_room(backup_dest *d, const backup_item *it, int sealed)
{
    return room_taken(d, copy_room(d, it, sealed)) + (d->space_free >= 0 ? folders_room(&d->folders, it->node_id, it->parent_id, 0) : 0);
}

enum { FITS, TOO_BIG_FOR_FS, DRIVE_FULL, OVER_LIMIT };

/* The room the copies of a version found damaged or missing on a drive
 * took there (0 none). */
static int64_t bad_copy_bytes(bd_catalog *cat, int64_t version_id, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MAX(stored_size),0) FROM copies WHERE version_id=? AND media_id=? AND state IN ('bad','unreadable')", -1,
                           &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, version_id);
    sqlite3_bind_int64(q, 2, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* Whether a copy of need bytes taking room bytes on the drive fits there
 * now, and if not, why not. The room it takes there is whole allocation
 * units. */
static int dest_fit(const backup_dest *d, int64_t need, int64_t room)
{
    if (d->max_file >= 0 && need > d->max_file) return TOO_BIG_FOR_FS;
    if (d->space_free >= 0 && room_taken(d, room) > d->space_free - d->reserve) return DRIVE_FULL;
    /* Nothing past what is kept free: not even an empty file, as the
     * preview and need say (critique 0.25.0, 9). */
    if (d->space_free >= 0 && d->reserve > 0 && d->space_free <= d->reserve) return DRIVE_FULL;
    if (d->budget >= 0 && need > d->budget) return OVER_LIMIT;
    return FITS;
}

/* dest_fit for a file: a repair may take the room of the copy found
 * damaged there, which no longer counts against an extra place's limit
 * (critique 0.23.0, U43). *was: that room, when it is needed. */
static int dest_fit_item(bd_catalog *cat, const backup_dest *d, const backup_item *it, int64_t need, int64_t room, int64_t *was)
{
    if (was) *was = 0;
    int fit = dest_fit(d, need, room);
    if (fit != OVER_LIMIT) return fit;
    int64_t bad = bad_copy_bytes(cat, it->version_id, d->media_id);
    if (bad <= 0 || need > d->budget + bad) return fit;
    if (was) *was = bad;
    return FITS;
}

/* Something failed on this drive (files_failed went up from before): if
 * the drive itself is gone, the backup stops there. 1 if it is gone. */
static int dest_gone(bd_catalog *cat, backup_dest *d, int64_t failed_before, bd_log_fn log, void *log_ctx)
{
    if (!d->gone && d->stats->files_failed != failed_before && !bd_media_present(cat, d->media_id))
        say_gone(d, log, log_ctx);
    return d->gone;
}

/* ---- Small files: read ahead, and written side by side -------------------
 *
 * Most of what a small file costs is spent waiting: for the disk to find
 * it, for the system (and a virus scanner) to open and close it. So the
 * files whose turn comes next are read, whole, and hashed on a few threads
 * (readers), and their copies written on others (writers, each drive its
 * own), while the thread of the job decides, file by file and in order,
 * what goes where, and says and counts what became of it. Whatever is not
 * as the scan left it (gone, changed, in use, a cloud file, unreadable) is
 * not taken from what was read ahead: the file then goes the ordinary way,
 * alone, which looks at it anew and says what it finds. */
enum { RUN_FILES = 8 }; /* handed to a thread together: a hand-over costs about what a file does */
#define RUN_BYTES (1024 * 1024)

typedef struct read_run {
    bd_task task;
    backup_item *it[RUN_FILES];
    int n, left; /* left: not let go of yet */
} read_run;

typedef struct write_run {
    bd_task task;
    pending_copy *p[RUN_FILES];
    int n;
    size_t bytes;
    struct write_run *next;
} write_run;

/* The files of a backup still to come, in order, and the threads. */
typedef struct small_files {
    bd_catalog *cat;
    bd_crew *readers;
    bd_pool *settlers;     /* several drives flush at a time */
    backup_item **v;       /* v[start..n): listed, not yet recorded */
    size_t start, n, cap, next; /* next: the first not yet asked to be read */
    int64_t last_id;       /* the last listed */
    int end;               /* nothing is left to list */
    int alone;             /* one_by_one */
    int drives;            /* how many the backup goes to */
    size_t read_bytes;     /* read ahead and waiting for their turn */
    size_t write_bytes;    /* being written */
    char *root;            /* the folder last read from, and the threads it bears */
} small_files;


/* Reads a run of files (on a reader). */
static void read_run_do(bd_task *t)
{
    read_run *r = (read_run *)t;
    const void *data[RUN_FILES] = {0};
    size_t len[RUN_FILES] = {0}, k = 0;
    uint8_t out[RUN_FILES][BLAKE3_OUT_LEN];
    int at[RUN_FILES];
    for (int i = 0; i < r->n; i++) {
        backup_item *it = r->it[i];
        it->read_rc = -1;
        if (bd_cancel_pending() || !(it->data = malloc((size_t)it->node_size + 1))) continue;
        it->read_rc = bd_read_small(it->orig, 0, it->node_size, it->data, (size_t)it->node_size + 1, &it->st, &it->got);
        if (it->read_rc) continue;
        data[k] = it->data;
        len[k] = it->got;
        at[k++] = i;
    }
    bd_hashfast_many(data, len, k, out);
    for (size_t j = 0; j < k; j++) bd_hash_hex(out[j], r->it[at[j]]->read_hash);
}

/* Tests: files go one by one, none read ahead, so that what is open when a
 * drive goes or the program is killed is known. */
static int one_by_one(void)
{
    return bd_test_one_by_one || getenv("BRODALF_TEST_ONE_BY_ONE") != NULL;
}

/* Can the file be read ahead and copied from memory? */
static int reads_ahead(const small_files *sf, const backup_item *it)
{
    return it->rel && it->source_path && it->source_name && it->hash && it->node_size <= SMALL_FILE && !it->efs &&
           it->version_size == it->node_size && !sf->cat->substitutes && bd_stored_path_safe(it->rel) &&
           bd_stored_name_safe(it->source_name) && !temp_named(it->rel);
}

/* How many files to read from the folder at a time: one after the other in
 * the order they lie on a disk that turns, many on one that does not. */
static int readers_for(const char *root)
{
    if (bd_test_readers > 0) return bd_test_readers;
    switch (bd_walk_media_of(root)) {
    case BD_WALK_ON_HDD: return 2;
    case BD_WALK_ON_FAT: return 4;
    default: return 8;
    }
}

/* List more files, when few are left from v[at] on: 0, or -1 when the
 * database could not be read. */
static int list_more(small_files *sf, sqlite3_stmt *q, int64_t source_id, size_t at)
{
    if (sf->end || sf->n - at >= (size_t)group_files()) return 0;
    if (sf->start && at == sf->start) {
        memmove(sf->v, sf->v + sf->start, (sf->n - sf->start) * sizeof(*sf->v));
        sf->n -= sf->start;
        sf->next = sf->next > sf->start ? sf->next - sf->start : 0;
        sf->start = 0;
    }
    int rc;
    sqlite3_reset(q);
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_int64(q, 2, sf->last_id);
    sqlite3_bind_int(q, 3, group_files());
    int got = 0;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (sf->n == sf->cap) {
            size_t cap = sf->cap ? sf->cap * 2 : (size_t)group_files() * 2;
            backup_item **v = realloc(sf->v, cap * sizeof(*v));
            if (!v) break;
            sf->v = v;
            sf->cap = cap;
        }
        backup_item *it = calloc(1, sizeof(*it));
        if (!it) break;
        sf->v[sf->n++] = it;
        got++;
        it->node_id = sf->last_id = sqlite3_column_int64(q, 0);
        it->rel = bd_strdup((const char *)sqlite3_column_text(q, 1));
        it->node_size = sqlite3_column_int64(q, 2);
        it->node_mtime = sqlite3_column_int64(q, 3);
        it->source_path = bd_strdup((const char *)sqlite3_column_text(q, 4));
        it->source_name = bd_strdup((const char *)sqlite3_column_text(q, 5));
        it->version_id = sqlite3_column_int64(q, 6);
        it->hash = bd_strdup((const char *)sqlite3_column_text(q, 7));
        it->version_no = sqlite3_column_int64(q, 8);
        it->version_size = sqlite3_column_int64(q, 9);
        it->starred = sqlite3_column_int(q, 10);
        it->encrypt = sqlite3_column_int(q, 11);
        it->efs = sqlite3_column_int(q, 12);
        it->data_bytes = sqlite3_column_int64(q, 13);
        it->parent_id = sqlite3_column_int64(q, 14);
        it->held = sqlite3_column_int(q, 15);
    }
    /* Out of memory for more: what there is goes first. */
    if (rc == SQLITE_DONE && got < group_files()) sf->end = 1;
    else if (rc != SQLITE_DONE && rc != SQLITE_ROW) return -1; /* not the end of what to copy */
    else if (rc == SQLITE_ROW && !got && sf->n == sf->start) return -1;
    sqlite3_reset(q);
    return 0;
}

/* Hand files to the readers until enough is read or on its way. */
static void read_ahead(small_files *sf)
{
    if (sf->read_bytes > AHEAD_BYTES / 4 && sf->next - sf->start > 256) return; /* in larger steps */
    while (!sf->alone && sf->next < sf->n && sf->read_bytes < AHEAD_BYTES / 2) {
        read_run *r = calloc(1, sizeof(*r));
        if (!r) return;
        r->task.fn = read_run_do;
        size_t bytes = 0;
        while (sf->next < sf->n && r->n < RUN_FILES && bytes < RUN_BYTES) {
            backup_item *it = sf->v[sf->next];
            if (reads_ahead(sf, it) && (it->orig || (it->orig = bd_path_join(it->source_path, it->rel)))) {
                if (!sf->root || strcmp(sf->root, it->source_path) != 0) {
                    free(sf->root);
                    sf->root = bd_strdup(it->source_path);
                    bd_crew_use(sf->readers, readers_for(it->source_path));
                }
                it->run = r;
                r->it[r->n++] = it;
                it->mem = (size_t)it->node_size + 256;
                bytes += it->mem;
            }
            sf->next++;
        }
        if (!r->n) {
            free(r);
            continue;
        }
        r->left = r->n;
        sf->read_bytes += bytes;
        bd_crew_put(sf->readers, &r->task);
    }
}

static void item_done(small_files *sf, backup_item *it);

/* Forget the files listed; the next are listed from after last_id. */
static void list_again(small_files *sf, int64_t last_id)
{
    bd_crew_clear(sf->readers);
    for (size_t i = sf->start; i < sf->n; i++) item_done(sf, sf->v[i]);
    sf->start = sf->n = sf->next = 0;
    sf->last_id = last_id;
    sf->end = 0;
}

static void small_files_free(small_files *sf)
{
    list_again(sf, 0);
    bd_crew_free(sf->readers);
    bd_pool_free(sf->settlers);
    free(sf->v);
    free(sf->root);
    memset(sf, 0, sizeof(*sf));
}

/* Let go of a file: of its run too with its last one. */
static void item_done(small_files *sf, backup_item *it)
{
    if (it->run) {
        bd_crew_wait(sf->readers, &it->run->task);
        sf->read_bytes -= it->mem;
        if (!--it->run->left) free(it->run);
    }
    item_free(it);
}

/* The file's turn has come: 1 when what was read of it ahead is the file as
 * the scan left it, and its copies can be written from that; 0 to go the
 * ordinary way. */
static int item_taken(small_files *sf, backup_item *it)
{
    if (!it->run) return 0;
    read_run *r = it->run;
    bd_crew_wait(sf->readers, &r->task);
    it->run = NULL;
    sf->read_bytes -= it->mem;
    if (!--r->left) free(r);
    int good = it->read_rc == 0 && it->st.is_file && !it->st.online_only && !it->st.efs && it->st.size == it->node_size &&
               it->st.mtime_ns == it->node_mtime && it->got == (size_t)it->node_size && strcmp(it->read_hash, it->hash) == 0;
    if (!good) {
        free(it->data);
        it->data = NULL;
        free(it->orig);
        it->orig = NULL;
    }
    return good;
}

/* A copy written, or not, with what was read of the file. */
static void item_unused(small_files *sf, backup_item *it)
{
    if (--it->uses > 0) return;
    sf->write_bytes -= it->mem;
    free(it->data);
    it->data = NULL;
}

/* A write failed and nothing said why (tests). */
#define WERR_UNSAID (-1)

/* The bytes of the item's copy: the file's, or sealed (*made, to free). */
static const void *copy_bytes(const pending_copy *p, size_t *n, uint8_t **made)
{
    *made = NULL;
    *n = p->it->got;
    if (!p->key) return p->it->data;
    *n = bd_sealed_size(p->it->got);
    uint8_t *out = malloc(*n);
    if (out && bd_seal_mem(p->key, p->it->data, p->it->got, out) != 0) {
        free(out);
        out = NULL;
    }
    return *made = out;
}

/* Writes a run of copies under their temp names (on a writer). */
static void write_run_do(bd_task *t)
{
    write_run *r = (write_run *)t;
    for (int i = 0; i < r->n; i++) {
        pending_copy *p = r->p[i];
        size_t n;
        uint8_t *made;
        const void *data = copy_bytes(p, &n, &made);
        if (!data && n) p->werr = ENOMEM;
        else if (bd_test_write_fail_at > 0 && (int64_t)n > bd_test_write_fail_at) p->werr = WERR_UNSAID;
        else {
            int how = !p->packs ? 0 : p->key || !bd_data_packs(data, n) ? BD_NEW_WHOLE : BD_NEW_WHOLE | BD_NEW_PACK;
            p->werr = bd_write_new(p->local_tmp, data, n, p->it->node_mtime, 0, BD_NEW_KEEP | how, &p->file);
        }
        free(made);
    }
}

/* A copy written from memory did not come to be, for the reason e: said and
 * counted, as for one written in blocks. */
static void small_failed(backup_dest *d, pending_copy *p, int e, bd_log_fn log, void *log_ctx)
{
    bd_catalog *cat = d->files->cat;
    d->stats->files_failed++;
    d->store->err[0] = '\0';
    char wb[64];
    const char *why = copy_fail_why(d->store, e == WERR_UNSAID ? 0 : e, wb, sizeof(wb));
    /* A drive that went away is said gone once (critique 0.23.0, U78). */
    if (bd_media_present(cat, d->media_id))
        bd_logf(log, log_ctx, "cannot copy %s to the drive%s%s", p->orig, why[0] ? ": " : "", why);
    if (e == EROFS || e == EACCES || e == EPERM) d->stats->drive_read_only = e;
}

/* Hand the copies gathered to the drive's writers. */
static void writes_put(backup_dest *d)
{
    write_run *r = d->run;
    if (!r) return;
    d->run = NULL;
    if (d->writing_last) d->writing_last->next = r;
    else d->writing = r;
    d->writing_last = r;
    d->nwriting++;
    bd_crew_put(d->writers, &r->task);
}

/* A copy placed on the drive (the last of its group), to be written. 1 if
 * it was written here and now (write_over is due), 0 if it will be. */
static int write_later(backup_dest *d, pending_copy *p)
{
    if (!d->run && !(d->run = calloc(1, sizeof(*d->run)))) {
        /* No memory for a run. */
        write_run one;
        memset(&one, 0, sizeof(one));
        one.p[0] = p;
        one.n = 1;
        write_run_do(&one.task);
        return 1;
    }
    d->run->task.fn = write_run_do;
    d->run->p[d->run->n++] = p;
    d->run->bytes += p->it->mem;
    if (d->run->n == RUN_FILES || d->run->bytes >= RUN_BYTES) writes_put(d);
    return 0;
}

/* So many runs may wait for the writers of a drive before the first is
 * waited for. */
#define WRITES_BEHIND 64

/* How many files are written to a drive at a time. On Linux a file system
 * makes new files one after the other whoever asks, so more than two help
 * only with the sealing of encrypted ones; NTFS makes them side by side,
 * and each takes a while in the filters that Windows puts before it. */
static int small_writers(int sealed)
{
    if (bd_test_writers > 0) return bd_test_writers;
#ifdef _WIN32
    enum { WRITERS = 8 };
#else
    enum { WRITERS = 2 };
#endif
    int n = sealed ? bd_pool_size_for_files() : WRITERS;
    return n < WRITERS ? WRITERS : n;
}

static void say_no_room(const backup_dest *d, int n, bd_log_fn log, void *log_ctx)
{
    if (n > 1) bd_logf(log, log_ctx, "\"%s\" has no room for some of the files", d->label);
    else bd_logf(log, log_ctx, "the drive has no room for some of the files");
}

/* What became of a copy written from memory. */
static void write_over(backup_sql *sq, backup_dest *d, pending_copy *p, bd_log_fn log, void *log_ctx)
{
    bd_catalog *cat = sq->cat;
    int64_t failed_before = d->stats->files_failed, room = p->room, budget = p->budget;
    backup_item *it = p->it; /* p is emptied when the copy cannot be made after all */
    if (p->werr && !d->gone) {
        int e = p->werr, kept = 0;
        if (e == EEXIST || e == ENOENT || e == ENAMETOOLONG) {
            /* Something has the temp name (a copy cut short left it, or one
             * of this group whose name differs in letter case), the folder
             * went, or the name is too long there: the ordinary way, which
             * knows what to do. */
            temp_waiting waiting = {dest_temp_waiting, d};
            if (d->store->ops->forget) d->store->ops->forget(d->store);
            d->store->err[0] = '\0';
            free(p->local_tmp);
            p->local_tmp = NULL;
            d->opening = p;
            int opened = dest_open(sq, d->store, p, &waiting, d->stats, log, log_ctx);
            d->opening = NULL;
            if (opened) {
                size_t n;
                uint8_t *made;
                const void *data = copy_bytes(p, &n, &made);
                errno = 0;
                int ok = (data || !n) && fwrite(data, 1, n, p->out) == n && fflush(p->out) == 0;
                e = ok ? 0 : errno ? errno : EIO;
                if (ok) bd_set_mtime(p->out, p->it->node_mtime);
                errno = 0;
                if (fclose(p->out) != 0 && ok) e = errno ? errno : EIO;
                p->out = NULL;
                free(made);
                if (e) {
                    small_failed(d, p, e, log, log_ctx);
                    bd_remove(p->local_tmp);
                }
                kept = !e;
            }
        } else if (disk_full(e) && d->store->disk_full) {
            /* A copy before it found the drive full: this one, on its way
             * then, does not fit either, as those after it, which are not
             * begun (critique 0.23.0, U79). */
            d->stats->files_no_room++;
            d->stats->bytes_no_room += it->version_size;
            if (!d->full_said++) say_no_room(d, d->files->drives, log, log_ctx);
        } else {
            small_failed(d, p, e, log, log_ctx);
        }
        if (!kept) {
            p->dropped = 1;
            if (d->space_free >= 0) d->space_free += room;
            if (d->budget >= 0) d->budget += budget;
            dest_gone(cat, d, failed_before, log, log_ctx);
        }
    }
    item_unused(d->files, it);
}

/* Wait for the copies handed to the drive's writers, but for the last keep
 * runs, and take in what became of each, in order. */
static void writes_drain(backup_sql *sq, backup_dest *d, size_t keep, bd_log_fn log, void *log_ctx)
{
    if (!keep) writes_put(d);
    while (d->nwriting > keep) {
        write_run *r = d->writing;
        bd_crew_wait(d->writers, &r->task);
        if (!(d->writing = r->next)) d->writing_last = NULL;
        d->nwriting--;
        for (int i = 0; i < r->n; i++) write_over(sq, d, r->p[i], log, log_ctx);
        free(r);
    }
}

/* Before a group's flush: every copy of it is written, and those that did
 * not come to be are out of it. 1 if there is something to flush. */
static int dest_flush_begin(backup_sql *sq, backup_dest *d, bd_log_fn log, void *log_ctx)
{
    bd_catalog *cat = sq->cat;
    writes_drain(sq, d, 0, log, log_ctx);
    size_t k = 0;
    for (size_t i = 0; i < d->ng; i++) {
        pending_copy *p = &d->group[i];
        if (p->dropped) {
            pending_free(p);
            continue;
        }
        if (k != i) {
            d->group[k] = *p;
            memset(p, 0, sizeof(*p));
        }
        k++;
    }
    d->ng = k;
    if ((d->ng || d->found.n) && !d->gone && !bd_media_present(cat, d->media_id)) say_gone(d, log, log_ctx);
    if (d->gone) {
        /* Nothing more is named, recorded or removed on a drive that is
         * gone (another drive may be in its place). A temp file left on it
         * is written again by the next backup, a copy found there is found
         * again. */
        for (size_t i = 0; i < d->ng; i++) {
            d->stats->files_failed++;
            pending_free(&d->group[i]);
        }
        for (size_t i = 0; i < d->found.n; i++)
            if (d->found.v[i].counts) d->stats->files_failed++;
        found_free(&d->found);
        d->ng = 0;
        d->group_bytes = 0;
        return 0;
    }
    d->flush_failed = d->stats->files_failed;
    d->flush_had = d->ng + d->found.n;
    bd_reread_flush(d->reread);
    found_settle(sq, d->store, &d->found, d->stats, log, log_ctx);
    if (d->ng && bd_test_before_settle) bd_test_before_settle(bd_test_before_settle_ctx);
    d->settling = d->ng ? calloc(d->ng, sizeof(*d->settling)) : NULL;
    return 1;
}

static void dest_settle(backup_dest *d)
{
    if (d->ng) d->settled = group_settle(d->store, d->group, d->settling, d->ng);
}

static void dest_settle_one(void *ctx, size_t i)
{
    dest_settle(((backup_dest **)ctx)[i]);
}

static void dest_flush_end(backup_sql *sq, backup_dest *d, bd_log_fn log, void *log_ctx)
{
    sync_group(sq, d->store, d->group, d->settling, d->settled, d->ng, d->stats, log, log_ctx);
    free(d->settling);
    d->settling = NULL;
    dest_gone(sq->cat, d, d->flush_failed, log, log_ctx);
    /* The copies are in the catalog now (in this group's transaction):
     * the window can show the full copies growing. */
    if (d->flush_had) bd_report_recorded(sq->cat);
    d->ng = 0;
    d->group_bytes = 0;
}

static void dest_flush(backup_sql *sq, backup_dest *d, int n, bd_log_fn log, void *log_ctx)
{
    (void)n;
    if (!dest_flush_begin(sq, d, log, log_ctx)) return;
    dest_settle(d);
    dest_flush_end(sq, d, log, log_ctx);
}

/* Every drive's group, the drives at the same time. */
static void dests_flush(backup_sql *sq, backup_dest *dests, int n, bd_log_fn log, void *log_ctx)
{
    backup_dest *go[MAX_DESTS];
    size_t k = 0;
    for (int i = 0; i < n; i++)
        if (dest_flush_begin(sq, &dests[i], log, log_ctx)) go[k++] = &dests[i];
    bd_pool_run(dests[0].files->settlers, k, dest_settle_one, go);
    for (size_t i = 0; i < k; i++) dest_flush_end(sq, go[i], log, log_ctx);
}

/* The drive is short of room: half-written files of copies that stopped
 * there before (an unplug, a kill) may hold it. Once a backup, with none
 * of this backup's copies waiting there, they are removed and the room
 * read again (critique 0.23.0, U08). Only BRODALF's own temp files, as
 * leftovers removes them (owner's answer 67). 1 if room was made. */
static int room_from_leftovers(backup_sql *sq, backup_dest *d, int n, bd_log_fn log, void *log_ctx)
{
    bd_catalog *cat = sq->cat;
    if (d->left_cleared || d->gone) return 0;
    d->left_cleared = 1;
    if (bd_media_needs_check(cat, d->media_id) == 1) return 0;
    if (d->ng || d->found.n) dest_flush(sq, d, n, log, log_ctx);
    if (d->gone) return 0;
    int64_t nrem = 0, bytes = 0;
    bd_media_leftovers_clear(cat, d->media_id, &nrem, &bytes);
    if (nrem <= 0) return 0;
    char sz[32];
    bd_size_text(bytes, sz, sizeof(sz));
    if (n > 1 && nrem == 1)
        bd_logf(log, log_ctx, "removed a half-written file of a copy that stopped from \"%s\" (%s), to make room", d->label, sz);
    else if (n > 1)
        bd_logf(log, log_ctx, "removed %lld half-written files of copies that stopped from \"%s\" (%s), to make room",
                (long long)nrem, d->label, sz);
    else if (nrem == 1)
        bd_logf(log, log_ctx, "removed a half-written file of a copy that stopped from the drive (%s), to make room", sz);
    else
        bd_logf(log, log_ctx, "removed %lld half-written files of copies that stopped from the drive (%s), to make room",
                (long long)nrem, sz);
    int64_t total = 0, freeb = 0;
    if (bd_test_free_bytes >= 0) d->space_free += bytes;
    else if (d->store->ops->space(d->store, &total, &freeb) == 0) d->space_free = freeb;
    if (d->space_free > d->reserve) d->no_room = 0;
    return 1;
}

static void dest_close(backup_dest *d)
{
    bd_crew_free(d->writers);
    d->writers = NULL;
    writes_put(d);
    for (write_run *r = d->writing, *next; r; r = next) {
        next = r->next;
        free(r);
    }
    d->writing = d->writing_last = NULL;
    for (size_t i = 0; i < d->ng; i++) pending_free(&d->group[i]);
    free(d->group);
    d->group = NULL;
    found_free(&d->found);
    bd_copy_marks_free(&d->marks);
    folders_end(&d->folders);
    bd_reread_close(d->reread);
    d->reread = NULL;
    bd_store_close(d->store);
}

typedef struct {
    bd_log_fn log;
    void *log_ctx;
} star_lost_log;

static int say_star_lost(void *ctx, const bd_mark_info *m)
{
    star_lost_log *l = ctx;
    bd_logf(l->log, l->log_ctx, "%s/%s is starred, but nothing is there now: if it was renamed or moved, star it where it "
                                "is now, or its files no longer go to the extra places",
            m->source_name ? m->source_name : "", m->rel_path);
    return 0;
}

bd_status bd_backup(bd_catalog *cat, int64_t media_id, int64_t source_id,
                    bd_backup_stats *stats, bd_log_fn log, void *log_ctx)
{
    return bd_backup_many(cat, &media_id, 1, source_id, stats, log, log_ctx);
}

/* What no scan could read, for each drive's result. */
static void note_unread(bd_catalog *cat, bd_backup_stats *stats, int n)
{
    bd_unseen un;
    if (bd_unseen_get(cat, 0, &un) != BD_OK) memset(&un, 0, sizeof(un));
    for (int i = 0; i < n; i++) {
        stats[i].files_unread = un.files_not_yet + un.files_unreadable + un.files_cloud;
        stats[i].files_behind = un.files_older_here + un.files_missing_here;
        stats[i].folders_unread = un.folders;
        stats[i].roots_not_scanned = un.roots_not_scanned;
    }
}

/* The look at the drives before anything is copied. hit: it found one hit by
 * ransomware, and nothing was done then. seen: those looked at. */
typedef struct { int hit, n; int64_t seen[MAX_DESTS]; } first_look;

static bd_status backup_to(bd_catalog *cat, const int64_t *media_ids, int n, int64_t source_id, bd_backup_stats *stats,
                           first_look *looks, bd_log_fn log, void *log_ctx);

/* BD_ERR_DRIVE_GONE for a backup that lost drives (stats[].went): each is
 * looked at again, as one that is there but was formatted or emptied is said
 * so, and all are named. */
static bd_status fail_dests_gone(bd_catalog *cat, const int64_t *media_ids, bd_backup_stats *stats, int n)
{
    int gone = 0, other = 0;
    char names[1200] = "";
    for (int i = 0; i < n; i++) {
        if (stats[i].went == BD_DRIVE_THERE) continue;
        gone++;
        bd_drive_now now = bd_media_hit(cat, media_ids[i]) ? BD_DRIVE_HIT : bd_media_look(cat, media_ids[i]);
        stats[i].went = now == BD_DRIVE_THERE ? BD_DRIVE_AWAY : now;
        if (stats[i].went != BD_DRIVE_AWAY) other = i + 1;
        char *label = bd_media_label_of(cat, media_ids[i]);
        size_t len = strlen(names);
        snprintf(names + len, sizeof(names) - len, "%s%s", len ? ", " : "", label ? label : "?");
        free(label);
    }
    if (gone == 1 || other) {
        int i = other ? other - 1 : 0;
        while (!other && stats[i].went == BD_DRIVE_THERE) i++;
        return bd_fail_drive_gone(cat, media_ids[i],
                                  n > gone ? "\"%s\" stopped answering or was unplugged during the backup, which went on to the other"
                                             " drives. The copies finished on it before are kept and nothing on it was marked"
                                             " missing; plug it in again and back up again"
                                           : "\"%s\" stopped answering or was unplugged during the backup. The copies finished"
                                             " before are kept and nothing on it was marked missing; plug it in again and back up"
                                             " again",
                                  NULL);
    }
    return bd_fail(cat, BD_ERR_DRIVE_GONE,
                   "%d drives stopped answering or were unplugged during the backup: %s. The copies finished on them before are kept"
                   " and nothing on them was marked missing; plug them in again and back up again",
                   gone, names);
}

/* A drive that went away before its backup began, or that looks hit by
 * ransomware, is left out, and the backup goes on to the others, as when it
 * goes during it. */
bd_status bd_backup_many(bd_catalog *cat, const int64_t *media_ids, int n, int64_t source_id,
                         bd_backup_stats *stats, bd_log_fn log, void *log_ctx)
{
    int gone[MAX_DESTS] = {0};
    first_look before = {0, 0, {0}};
    bd_unlisted_look_all(cat, log, log_ctx);
    if (n <= 1 || n > MAX_DESTS || !stats) return backup_to(cat, media_ids, n, source_id, stats, NULL, log, log_ctx);
    for (int i = 0; i < n; i++) {
        memset(&stats[i], 0, sizeof(stats[i]));
        char *root = bd_connected_root(cat, media_ids[i]);
        int away = root && !bd_media_present(cat, media_ids[i]);
        free(root);
        if (away) {
            char *label = bd_media_label_of(cat, media_ids[i]);
            if (label) bd_logf(log, log_ctx, "\"%s\" stopped answering or was unplugged: nothing more is copied to it", label);
            free(label);
        }
        gone[i] = away || bd_media_hit(cat, media_ids[i]);
    }
    /* Once more without those that the look at the drives, before anything
     * is copied, finds hit. */
    for (;;) {
        int64_t ids[MAX_DESTS];
        int m = 0;
        for (int i = 0; i < n; i++)
            if (!gone[i]) ids[m++] = media_ids[i];
        bd_backup_stats *st = m ? calloc((size_t)m, sizeof(*st)) : NULL;
        if (m && !st) return BD_ERR_NOMEM;
        before.hit = 0;
        bd_status s = m ? backup_to(cat, ids, m, source_id, st, &before, log, log_ctx) : BD_OK;
        if (before.hit) {
            for (int i = 0; i < n; i++) gone[i] |= bd_media_hit(cat, media_ids[i]);
            free(st);
            continue;
        }
        int left_out = 0;
        for (int i = 0, k = 0; i < n; i++) {
            if (!gone[i]) stats[i] = st[k++];
            else stats[i].went = bd_media_hit(cat, media_ids[i]) ? BD_DRIVE_HIT : BD_DRIVE_AWAY;
            left_out |= gone[i];
        }
        free(st);
        return (s == BD_OK && left_out) || s == BD_ERR_DRIVE_GONE ? fail_dests_gone(cat, media_ids, stats, n) : s;
    }
}

/* Would every file of every root, and the folders for them, fit on each of
 * the drives, whatever is there already? */
static int everything_fits(bd_catalog *cat, const backup_dest *dests, int n)
{
    sqlite3_stmt *q;
    int64_t files = 0, bytes = 0, folders = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(SUM(is_dir=0),0), COALESCE(SUM(CASE WHEN is_dir=0 THEN size END),0),"
                                    " COALESCE(SUM(is_dir),0) FROM nodes WHERE deleted=0",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        files = sqlite3_column_int64(q, 0);
        bytes = sqlite3_column_int64(q, 1);
        folders = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        const backup_dest *d = &dests[i];
        int64_t unit = d->cluster > 0 ? d->cluster : 4096;
        /* Files may have grown since the scan; sealed copies are bigger. */
        int64_t most = bytes + bytes / 8 + (files + folders) * 2 * unit;
        if (d->space_free < 0 || d->budget >= 0 || d->max_file >= 0 || most > d->space_free - d->reserve) return 0;
    }
    return 1;
}

/* A copy of the database on each drive that gets something, before its first
 * file: the names, checksums and versions of all that is copied, so that the
 * drive alone gives back what is whole on it, wherever the backup is cut
 * (unlisted.c). It takes of the room kept free there, not of the files'. */
static void first_copies(bd_catalog *cat, backup_dest *dests, int n, bd_log_fn log, void *log_ctx)
{
    int64_t ids[MAX_DESTS], first = dests[0].job;
    int at[MAX_DESTS], m = 0;
    bd_first_put put[MAX_DESTS];
    for (int k = 0; k < n; k++) {
        if (dests[k].job && dests[k].job < first) first = dests[k].job;
        /* Where nothing fits, nothing is copied. */
        if (dests[k].no_room || dests[k].budget == 0 || (dests[k].secondary && place_db_copy_over(cat, dests[k].media_id) > 0)) continue;
        at[m] = k;
        ids[m++] = dests[k].media_id;
    }
    if (!m) return;
    bd_catalog_copy_first(cat, ids, m, first - 1, put);
    for (int i = 0; i < m; i++) {
        backup_dest *d = &dests[at[i]];
        int64_t total = 0, freeb = -1;
        if (!put[i].tried) continue;
        if (put[i].s == BD_OK) {
            /* What is kept free is for these copies: less of it is left to
             * keep, but for the room the one from the end needs. */
            int64_t next = bd_next_db_copy_room(cat, put[i].bytes), over = d->reserve - next;
            if (d->space_free >= 0 && bd_test_free_bytes < 0 && d->store->ops->space(d->store, &total, &freeb) == 0) {
                int64_t took = d->space_free > freeb ? d->space_free - freeb : 0;
                if (took > put[i].bytes + (1 << 20)) took = put[i].bytes + (1 << 20); /* others write there too */
                if (over > 0) d->reserve -= took < over ? took : over;
                d->space_free = freeb;
            }
        } else if (bd_media_present(cat, d->media_id)) {
            if (n > 1)
                bd_logf(log, log_ctx, "no copy of the database could be put on \"%s\" before the first file: %s. The backup goes on. Should it be cut off, "
                                      "and this PC be lost before the next one, \"%s\" alone does not give back what it copied until then",
                        d->label, put[i].err, d->label);
            else
                bd_logf(log, log_ctx, "no copy of the database could be put on the drive before the first file: %s. The backup goes on. Should it be cut off, "
                                      "and this PC be lost before the next one, the drive alone does not give back what it copied until then",
                        put[i].err);
        }
    }
}

/* The files that a backup reads again because they changed since the scan, counted
 * against the same limits as those that a scan finds (mass_count): the attack may
 * begin while it runs, and then it would take in what no scan has seen. */
typedef struct { int64_t source_id, held, waits, again, files, turned; } watched_root; /* waits: changed by the scan and not backed up yet; files, turned: -1 not counted yet */
typedef struct {
    watched_root *root; /* 0: over them all */
    int n;
    int64_t first_job, found_job; /* of this backup */
    int raised;                   /* the alarm is there: first_job, or before it where files that the scan had found count too */
} mass_watch;
static int watch_begin(bd_catalog *cat, mass_watch *w);
static void watch_read_again(bd_catalog *cat, mass_watch *w, const backup_item *it, int64_t was_id, bd_log_fn log, void *log_ctx);
static int version_held(bd_catalog *cat, int64_t version_id);

/* looks: NULL for one drive. */
static bd_status backup_to(bd_catalog *cat, const int64_t *media_ids, int n, int64_t source_id, bd_backup_stats *stats,
                           first_look *looks, bd_log_fn log, void *log_ctx)
{
    bd_backup_stats local;
    if (n < 1 || n > MAX_DESTS) return bd_fail(cat, BD_ERR_INVALID, "back up to 1 to %d drives at once", MAX_DESTS);
    if (!stats) {
        if (n != 1) return bd_fail(cat, BD_ERR_INVALID, "give room for each drive's results");
        stats = &local;
    }
    for (int i = 0; i < n; i++) memset(&stats[i], 0, sizeof(stats[i]));
    for (int i = 0; i < n; i++)
        for (int k = 0; k < i; k++)
            if (media_ids[i] == media_ids[k]) return bd_fail(cat, BD_ERR_INVALID, "the same drive is listed twice");
    bd_cancel_reset(cat);

    backup_dest *dests = calloc((size_t)n, sizeof(*dests));
    if (!dests) return BD_ERR_NOMEM;
    bd_status s = BD_OK;
    int need_key = 0;
    for (int i = 0; i < n && s == BD_OK; i++) {
        backup_dest *d = &dests[i];
        d->media_id = media_ids[i];
        d->stats = &stats[i];
        d->space_free = -1;
        d->budget = -1;
        sqlite3_stmt *q;
        int known = 0;
        if (sqlite3_prepare_v2(cat->db,
                               "SELECT label, encrypted, secondary, COALESCE(limit_bytes,0), retired_ms IS NOT NULL,"
                               " (SELECT COALESCE(SUM(stored_size),0) FROM copies WHERE media_id=media.id AND state='ok'),"
                               " CASE WHEN " BD_SQL_TEST_FAILED("media.id") " THEN 'failed' WHEN " BD_SQL_TEST_WAITS("media.id")
                               " THEN 'written' END"
                               " FROM media WHERE id=?",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, d->media_id);
            if (sqlite3_step(q) == SQLITE_ROW) {
                known = 1;
                snprintf(d->label, sizeof(d->label), "%s", (const char *)sqlite3_column_text(q, 0));
                d->encrypted = sqlite3_column_int(q, 1);
                d->secondary = sqlite3_column_int(q, 2);
                int64_t limit = sqlite3_column_int64(q, 3);
                if (sqlite3_column_int(q, 4)) known = -1;
                /* A drive test (drivetest.c): a drive that failed holds less
                 * than it says, and test data that waits to be read back
                 * fills the drive. A test cut short before its first file
                 * was recorded as written holds nothing to wait for
                 * (critique 0.23.0, U15). */
                const char *test = (const char *)sqlite3_column_text(q, 6);
                if (known > 0 && test && !strcmp(test, "failed")) known = -2;
                if (known > 0 && test && !strcmp(test, "written")) known = -3;
                if (d->secondary && limit > 0) {
                    /* BRODALF's own files there count against the limit too,
                     * with room for the copy of the database this backup
                     * puts there. */
                    bd_media_own own;
                    int64_t ownb = 0;
                    if (bd_media_own_get(cat, d->media_id, &own) == BD_OK)
                        ownb = own.db_bytes + own.other_bytes + bd_next_db_copy_room(cat, own.db_newest_bytes);
                    d->stats->limit_bytes = limit;
                    d->budget = limit - sqlite3_column_int64(q, 5) - ownb;
                    if (d->budget < 0) d->budget = 0;
                }
            }
            sqlite3_finalize(q);
        }
        if (known > 0 && bd_media_hit(cat, d->media_id)) known = -4;
        if (known == 0) s = bd_fail(cat, BD_ERR_NOT_FOUND, "no such drive");
        else if (known == -4)
            s = bd_fail_drive_gone(cat, d->media_id, "\"%s\" is not answering or was unplugged; plug it in again", &stats[i].went);
        else if (known == -1)
            s = bd_fail(cat, BD_ERR_INVALID, "\"%s\" is marked lost or broken, so nothing is backed up to it", d->label);
        else if (known == -2)
            /* Named, also alone (critique 0.23.0, U114). */
            s = bd_fail(cat, BD_ERR_INVALID, "\"%s\" failed the drive test: it holds less than it says, so nothing is backed up to it",
                        d->label);
        else if (known == -3)
            s = bd_fail(cat, BD_ERR_INVALID,
                        "the test data on \"%s\" waits to be read back: read it back or remove it before backing up to it", d->label);
        else if (d->encrypted) need_key = 1;
    }
    if (s == BD_OK && need_key && !cat->have_key)
        s = bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to back up to an encrypted drive");
    if (s != BD_OK) { free(dests); return s; }

    /* Every copy on them by name and size: what was deleted from a drive, or
     * written over, is copied again now; a drive that looks hit by ransomware
     * is left alone. */
    int hit = 0;
    for (int i = 0; i < n; i++) {
        int seen = 0;
        for (int k = 0; looks && k < looks->n; k++) seen |= looks->seen[k] == dests[i].media_id;
        char *root = seen ? NULL : bd_connected_root(cat, dests[i].media_id);
        if (root) bd_media_look_backup(cat, dests[i].media_id, root, log, log_ctx);
        free(root);
        if (bd_cancelled(cat)) {
            free(dests);
            return bd_fail_cancelled(cat);
        }
        if (looks && !seen) looks->seen[looks->n++] = dests[i].media_id;
        if (!bd_media_hit(cat, dests[i].media_id)) continue;
        hit = 1;
        if (!looks) s = bd_fail_drive_gone(cat, dests[i].media_id, "\"%s\" is not answering or was unplugged; plug it in again", &stats[i].went);
    }
    if (hit) {
        if (looks) looks->hit = 1;
        free(dests);
        return s;
    }

    /* The drives this job writes to, for the query of what to copy. */
    sqlite3_stmt *ins;
    if (bd_exec(cat, "DELETE FROM temp.bk_dests") != 0 ||
        sqlite3_prepare_v2(cat->db, "INSERT INTO temp.bk_dests(media_id, secondary) VALUES(?,?)", -1, &ins, NULL) != SQLITE_OK) {
        free(dests);
        return bd_fail_db(cat, "list the drives to back up to");
    }
    for (int i = 0; i < n; i++) {
        sqlite3_reset(ins);
        sqlite3_bind_int64(ins, 1, dests[i].media_id);
        sqlite3_bind_int(ins, 2, dests[i].secondary);
        sqlite3_step(ins);
    }
    sqlite3_finalize(ins);

    /* Roots the last scan held back or that cannot be found are left out,
     * one line each. */
    int64_t left_out = roots_left_out(cat, source_id, "bk_out", NULL, NULL, log, log_ctx);
    if (left_out < 0) {
        free(dests);
        return bd_fail_db(cat, "list the backup roots left out");
    }
    for (int i = 0; i < n; i++) stats[i].roots_left_out = left_out;
    /* To an extra place: a star that matches nothing now sends nothing
     * there, and is said (U164). */
    int any_place = 0;
    for (int i = 0; i < n; i++) any_place |= dests[i].secondary;
    if (any_place) {
        int64_t lost = 0;
        bd_list_stars_lost(cat, say_star_lost, &(star_lost_log){log, log_ctx}, &lost);
        for (int i = 0; i < n; i++)
            if (dests[i].secondary) stats[i].stars_lost = lost;
    }
    note_unread(cat, stats, n);

    /* Folders set to be encrypted need the key even on a plain drive.
     * Without it, their files wait for it and everything else is backed
     * up. */
    if (!cat->have_key) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db,
                               "SELECT d.media_id, COUNT(*) FROM temp.bk_dests d, nodes n JOIN versions v ON v.id=n.current_version_id"
                               " WHERE n.is_dir=0 AND n.deleted=0 AND (?1=0 OR n.source_id=?1) AND " BD_SQL_ACTIVE("n")
                               " AND NOT EXISTS(SELECT 1 FROM temp.bk_out lo WHERE lo.source_id=n.source_id)"
                               " AND (d.secondary=0 OR " BD_SQL_MARKED("stars", "n") ")"
                               " AND NOT EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.media_id=d.media_id AND c.state='ok'"
                               " AND NOT " SQL_PLAIN_NOT_ENOUGH("c", "n") ")"
                               " AND " BD_SQL_MARKED("encrypt_paths", "n") " GROUP BY d.media_id",
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, source_id);
            while (bd_row(cat, q))
                for (int i = 0; i < n; i++)
                    if (dests[i].media_id == sqlite3_column_int64(q, 0)) stats[i].files_need_passphrase = sqlite3_column_int64(q, 1);
            sqlite3_finalize(q);
        }
        if (sqlite3_prepare_v2(cat->db,
                               "SELECT COUNT(*) FROM nodes n JOIN versions v ON v.id=n.current_version_id WHERE" TODO_MANY_COND
                               " AND " BD_SQL_MARKED("encrypt_paths", "n"),
                               -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, source_id);
            int64_t waiting = sqlite3_step(q) == SQLITE_ROW ? sqlite3_column_int64(q, 0) : 0;
            sqlite3_finalize(q);
            if (waiting == 1)
                bd_logf(log, log_ctx, "1 file in a folder set to be encrypted is not backed up: it waits for the passphrase");
            else if (waiting)
                bd_logf(log, log_ctx, "%lld files in folders set to be encrypted are not backed up: they wait for the passphrase",
                        (long long)waiting);
        }
    }

    /* A root called .versions would land in the versions tree. */
    bd_status fs = bd_sources_fix_names(cat, log, log_ctx);
    if (fs != BD_OK) { free(dests); return fs; }
    for (int i = 0; i < n; i++) {
        backup_dest *d = &dests[i];
        if (!(d->store = bd_store_open(cat, d->media_id))) {
            if (n > 1) bd_fail(cat, BD_ERR_NOT_FOUND, "\"%s\" is not plugged in", d->label);
            for (int k = 0; k < i; k++) dest_close(&dests[k]);
            free(dests);
            return BD_ERR_NOT_FOUND;
        }
        if (!bd_media_present(cat, d->media_id)) {
            bd_fail_drive_gone(cat, d->media_id, "\"%s\" is not answering or was unplugged; plug it in again", &stats[i].went);
            for (int k = 0; k <= i; k++) dest_close(&dests[k]);
            free(dests);
            return BD_ERR_DRIVE_GONE;
        }
        d->store->hide_names = bd_media_hides_names(cat, d->media_id, d->store->names_key);
        if (!(d->group = calloc((size_t)group_files(), sizeof(*d->group)))) {
            for (int k = 0; k <= i; k++) dest_close(&dests[k]);
            free(dests);
            return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
        }
        if (d->store->ops->writing) d->store->ops->writing(d->store);
        char *top = d->store->ops->local_path ? d->store->ops->local_path(d->store, "") : NULL;
        d->store->packs = top && bd_folder_packs(top);
        free(top);
        char *root = bd_connected_root(cat, d->media_id);
        d->max_file = bd_drive_file_limit(cat, d->media_id, root);
        d->holes = bd_drive_keeps_holes(root);
        d->cluster = bd_test_cluster_bytes > 0 ? bd_test_cluster_bytes
                     : bd_test_free_bytes >= 0 || !root ? 0 : bd_fs_cluster_bytes(root);
        free(root);
        folders_begin(cat, &d->folders, d->media_id, d->cluster);
        /* How much fits, leaving the reserve free for the catalog's copies
         * and what goes beside them (bd_media_keep_free). Unknown space
         * means no limit. */
        int64_t space_total = 0;
        if (bd_test_free_bytes >= 0) d->space_free = bd_test_free_bytes;
        else if (d->store->ops->space(d->store, &space_total, &d->space_free) != 0) d->space_free = -1;
        else {
            d->reserve = bd_media_keep_free(cat, d->media_id);
            bd_media_note_space(cat, d->media_id, space_total, d->space_free, "before backup");
            d->no_room = d->reserve > 0 && d->space_free <= d->reserve;
        }
    }
    if (n > 1) bd_logf(log, log_ctx, "backing up to %d drives at once: each file is read once and written to all of them", n);

    mass_watch watch;
    if (watch_begin(cat, &watch) != 0) {
        for (int k = 0; k < n; k++) dest_close(&dests[k]);
        free(dests);
        return bd_fail_db(cat, "work out how many files changed");
    }
    for (int i = 0; i < n; i++) dests[i].job = bd_job_start(cat, "backup", dests[i].media_id);
    watch.found_job = dests[0].job;
    watch.first_job = dests[n - 1].job; /* what is read again is recorded with the last that began */
    /* What to copy, in the order it is copied: starred files first, so on a
     * drive too small for everything the files marked as mattering most get
     * there; then files short of the copies you want before those that
     * have them all, so a drive with room for what is short gets it, not
     * more copies of what has enough (critique 0.23.0, U106); among them,
     * files with no copy that counts anywhere yet, so a drive
     * that takes over where a full one stopped gets what the other lacks;
     * then smaller files before bigger ones, so the most files fit and one
     * big file does not hold up the rest. The order is fixed here,
     * so a file read again because it changed since the scan (a new
     * version) keeps its place. Without the passphrase, files in folders set
     * to be encrypted are left out (above). The loop below goes through it
     * by node id: each batch starts after the last node it got. */
    const char *plain_only = cat->have_key ? "" : " AND NOT " BD_SQL_MARKED("encrypt_paths", "n");
    bd_target goal;
    bd_target_get(cat, &goal);
    /* Where all of it fits in any case, small files go in the order they lie
     * in their folders, not by their size: a disk finds them, and the drive
     * keeps them, folder by folder. */
    int by_folder = everything_fits(cat, dests, n);
    int64_t *to = malloc((size_t)n * sizeof(*to)), known = -1;
    for (int i = 0; to && i < n; i++) to[i] = dests[i].media_id;
    char *kinds = to ? todo_kinds(cat, to, n, source_id, 0, &known) : NULL;
    free(to);
    char *order_sql = !kinds ? NULL
                             : bd_sprintf("INSERT INTO temp.bk_order(node_id) SELECT n.id FROM json_each(?20) tk"
                                          " CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value"
                                          " JOIN versions v ON v.id=n.current_version_id WHERE%s%s"
                                          " ORDER BY " BD_SQL_MARKED("stars", "n") " DESC,"
                                          " " BD_SQL_FACT("n", BD_FACT_COPIES) ">=%d, " BD_SQL_FACT("n", BD_FACT_COPIES) ">0,"
                                          " CASE WHEN %d AND v.size<=%d THEN 0 ELSE v.size END, n.id",
                                          known < 0 ? TODO_MANY_COND : " 1", plain_only, goal.copies, by_folder, SMALL_FILE);
    char *item_sql = bd_sprintf("SELECT n.id, n.rel_path, n.size, n.mtime_ns, s.path, s.name, v.id, v.hash, v.version_no, v.size,"
                                " " BD_SQL_MARKED("stars", "n") ", " BD_SQL_MARKED("encrypt_paths", "n") ","
                                " n.efs, CASE WHEN " BD_SQL_HOLES("n", "v.size") ">0 THEN n.data_bytes ELSE -1 END, n.parent_id,"
                                " EXISTS(SELECT 1 FROM versions hv JOIN copies hc ON hc.version_id=hv.id WHERE hv.node_id=n.id"
                                "  AND hc.media_id IN (SELECT hd.media_id FROM temp.bk_dests hd))"
                                " FROM temp.bk_order o JOIN nodes n ON n.id=o.node_id JOIN sources s ON s.id=n.source_id"
                                " JOIN versions v ON v.id=n.current_version_id"
                                " WHERE o.seq>COALESCE((SELECT x.seq FROM temp.bk_order x WHERE x.node_id=?2),0) AND" TODO_MANY_COND
                                "%s ORDER BY o.seq LIMIT ?3",
                                plain_only);
    sqlite3_stmt *q = NULL, *have = NULL, *fill = NULL;
    int ordered = order_sql && item_sql && bd_exec(cat, "DELETE FROM temp.bk_order") == 0 &&
                  sqlite3_prepare_v2(cat->db, order_sql, -1, &fill, NULL) == SQLITE_OK;
    if (ordered) {
        if (known < 0) sqlite3_bind_int64(fill, 1, source_id);
        sqlite3_bind_text(fill, 20, kinds, -1, SQLITE_STATIC);
        ordered = sqlite3_step(fill) == SQLITE_DONE;
    }
    sqlite3_finalize(fill);
    free(order_sql);
    free(kinds);
    if (!ordered || sqlite3_prepare_v2(cat->db, item_sql, -1, &q, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "SELECT 1 FROM copies WHERE version_id=? AND media_id=? AND state='ok'", -1, &have, NULL) != SQLITE_OK) {
        free(item_sql);
        bd_status r = bd_fail_db(cat, "list files to back up");
        for (int i = 0; i < n; i++) { bd_job_finish(cat, dests[i].job, "failed", 0, 0, 0); dest_close(&dests[i]); }
        sqlite3_finalize(q);
        sqlite3_finalize(have);
        bd_exec(cat, "DELETE FROM temp.bk_order");
        free(watch.root);
        free(dests);
        return r;
    }
    free(item_sql);
    backup_sql sql = {cat, {0}, 0, NULL, 0, NULL, 0, 0, NULL, 0, "", 0, 0, NULL, 0};

    /* Totals for the progress bar: each file is read once, whatever the
     * number of drives. */
    sqlite3_stmt *t;
    int64_t todo_files = 0, todo_bytes = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(v.size),0) FROM temp.bk_order o JOIN nodes n ON n.id=o.node_id"
                           " JOIN versions v ON v.id=n.current_version_id",
                           -1, &t, NULL) == SQLITE_OK) {
        if (sqlite3_step(t) == SQLITE_ROW) {
            todo_files = sqlite3_column_int64(t, 0);
            todo_bytes = sqlite3_column_int64(t, 1);
        }
        sqlite3_finalize(t);
    }
    /* Files known now not to fit the drive (no room, too big for its file
     * system), as the preview counts them for it, taken in the same order:
     * not part of what the bar waits for from the start, so the percent
     * does not count them (fix check 0.24.0, U83). With several drives a
     * file is read once for all of them: those are taken out as they come. */
    int64_t ahead_files = 0, ahead_bytes = 0;
    const backup_dest *d0 = &dests[0];
    int64_t unit = d0->cluster > 0 ? d0->cluster : 4096;
    if (n == 1 && todo_files > 0 &&
        (d0->max_file >= 0 || d0->budget >= 0 ||
         (d0->space_free >= 0 && todo_bytes + todo_files * unit > d0->space_free - d0->reserve))) {
        bd_backup_preview_info fpv;
        char err[sizeof(cat->err)];
        int fe = cat->fail_errno;
        memcpy(err, cat->err, sizeof(err));
        bd_status ps = bd_backup_preview(cat, dests[0].media_id, source_id, &fpv);
        if (ps == BD_OK && fpv.files_wont_fit > 0 && (cat->have_key || fpv.files_need_passphrase == 0)) {
            ahead_files = fpv.files_wont_fit < todo_files ? fpv.files_wont_fit : todo_files;
            ahead_bytes = fpv.bytes_wont_fit < todo_bytes ? fpv.bytes_wont_fit : todo_bytes;
        }
        memcpy(cat->err, err, sizeof(err)); /* the preview leaves the last error as it was */
        cat->fail_errno = fe;
    }
    bd_first_copies_free(cat);
    if (todo_files > 0 && !bd_cancelled(cat)) first_copies(cat, dests, n, log, log_ctx);
    bd_progress_begin(cat, "backup", todo_files - ahead_files, todo_bytes - ahead_bytes);

    int64_t files_read = 0, rehashed_total = 0;
    int cancelled = 0, gone = 0, left = n;
    roots_gone gone_roots = {{0}, 0};
    int limit_said[MAX_DESTS] = {0};
    int64_t biggest = bd_biggest_drive(cat); /* a file over it fits no drive you have */
    int low = bd_option_get(cat, "low_priority");
    small_files sf;
    memset(&sf, 0, sizeof(sf));
    sf.cat = cat;
    sf.alone = one_by_one();
    sf.drives = n;
    sf.readers = bd_crew_new(todo_files > 1 ? 8 : 0, low);
    if (n > 1) sf.settlers = bd_pool_new(n, low);
    for (int k = 0; k < n; k++) {
        dests[k].files = &sf;
        dests[k].writers = bd_crew_new(todo_files > 1 ? small_writers(dests[k].encrypted) : 0, low);
    }
    /* A drive that goes is left out; the others get everything. */
    int64_t last_id = 0; /* the last file gone through */
    batch_before before = {{{0}}, {0}, 0, -1, 0, 0, 0, 0};
    int unrecorded = 0;    /* the database could not be read or written: the backup stops */
    while (!cancelled && !unrecorded && left > 0) {
        if (list_more(&sf, q, source_id, sf.start) != 0) {
            note_db_error(&sql);
            unrecorded = 1;
            break;
        }
        if (sf.start == sf.n) break;
        size_t from = sf.start, at = from;
        int64_t batch_ms = bd_now_ms(), batch_bytes = 0;
        /* As it was before the batch, for one that could not be recorded. */
        for (int k = 0; k < n; k++) {
            before.stats[k] = stats[k];
            before.budget[k] = dests[k].budget;
        }
        sql.full = 0;
        before.last_id = last_id;
        before.files_read = files_read;
        before.prog_bytes = cat->prog_bytes;
        before.ahead_files = ahead_files;
        before.ahead_bytes = ahead_bytes;
        /* One group, one catalog transaction: its copies are flushed, named
         * and recorded together, at the end of it (or before, for a file
         * that must stand alone). */
        int in_txn = bd_exec(cat, "BEGIN") == 0;
        int changed_before = any_copy_changed(cat);
        for (; at < sf.n && at - from < (size_t)group_files() && batch_bytes < SYNC_BYTES; at++) {
            /* Stopping: what is written so far is still finished below. */
            if (bd_cancelled(cat)) { cancelled = 1; break; }
            if (((at - from) & 15) == 15 && bd_now_ms() - batch_ms >= GROUP_MS) break;
            /* The transaction ended by itself (record_copy failed, the disk
             * full): dealt with below. */
            if (in_txn && sqlite3_get_autocommit(cat->db)) break;
            read_ahead(&sf);
            backup_item *it = sf.v[at];
            last_id = it->node_id;
            if (!it->rel || !it->source_path || !it->source_name || !it->hash) {
                for (int k = 0; k < n; k++) stats[k].files_failed++;
                continue;
            }
            /* Paths from a recovered catalog may hold anything: nothing is
             * read or written outside the root and its folder on the drive. */
            if (!bd_stored_path_safe(it->rel) || !bd_stored_name_safe(it->source_name)) {
                for (int k = 0; k < n; k++) stats[k].files_failed++;
                bd_logf(log, log_ctx, "not backed up: the path stored for \"%s/%s\" could lead outside its folder", it->source_name,
                        it->rel);
                continue;
            }
            int tmp_named = temp_named(it->rel);
            /* Which drives still need it. */
            int want[MAX_DESTS], nw = 0;
            for (int k = 0; k < n; k++) {
                /* A drive a copy found full takes no more: the rest do not
                 * fit, said once, not a failed copy each (critique 0.23.0,
                 * U79). */
                if (dests[k].store && dests[k].store->disk_full && dests[k].space_free != 0) {
                    dests[k].space_free = 0;
                    dests[k].no_room = 0;
                }
                want[k] = (!dests[k].secondary || it->starred) && !dests[k].gone;
                if (want[k] && n > 1) {
                    sqlite3_reset(have);
                    sqlite3_bind_int64(have, 1, it->version_id);
                    sqlite3_bind_int64(have, 2, dests[k].media_id);
                    if (sqlite3_step(have) == SQLITE_ROW) want[k] = 0;
                    sqlite3_reset(have);
                }
                if (want[k]) {
                    nw++;
                    stats[k].files_considered++;
                    it->asked |= 1u << k;
                }
            }
            if (!nw) {
                bd_progress_skip(cat, it->version_size);
                continue;
            }
            /* Where it cannot fit anywhere it is wanted (the drive full, the
             * file too big for it), it is not even read. */
            int fits_one = 0;
            for (int k = 0; k < n && !fits_one; k++) {
                int sealed = dests[k].encrypted || it->encrypt;
                if (!want[k]) continue;
                int fit = dest_fit_item(cat, &dests[k], it, copy_need(it, sealed), item_room(&dests[k], it, sealed), NULL);
                if (fit == DRIVE_FULL && !dests[k].store->disk_full && room_from_leftovers(&sql, &dests[k], n, log, log_ctx))
                    fit = dest_fit_item(cat, &dests[k], it, copy_need(it, sealed), item_room(&dests[k], it, sealed), NULL);
                if (dests[k].gone) gone = 1;
                fits_one = fit == FITS;
            }
            /* Not read at all: not part of what the bar waits for (U83). */
            if (!fits_one) {
                if (ahead_files > 0) {
                    /* One of those counted out at the start. */
                    ahead_files--;
                    ahead_bytes -= it->version_size;
                } else {
                    bd_progress_skip(cat, it->version_size);
                }
            }
            int prep = PREP_OK, rehashed = 0;
            const int64_t was_id = it->version_id;
            char was[BD_HASH_HEX_LEN + 1] = "";
            /* Read already, and as the scan left it: its copies are written
             * from memory, beside others. Else on its own, as every file
             * whose copies changed while they were made before. */
            int ready = fits_one && !changed_before && item_taken(&sf, it);
            batch_bytes += it->version_size;
            if (fits_one && !ready) {
                for (int k = 0; k < n; k++) writes_drain(&sql, &dests[k], 0, log, log_ctx);
                snprintf(was, sizeof(was), "%s", it->hash);
                prep = item_prepare(cat, it, &rehashed, &gone_roots, log, log_ctx);
            }
            if (prep != PREP_OK) {
                bd_progress_skip(cat, it->version_size);
                for (int k = 0; k < n; k++) {
                    if (!want[k]) continue;
                    if (prep == PREP_ONLINE) stats[k].files_online_only++;
                    else stats[k].files_failed++;
                    if (prep == PREP_IN_USE) stats[k].files_in_use++;
                }
                continue;
            }
            if (rehashed) {
                if (++rehashed_total == 1)
                    bd_logf(log, log_ctx, "files changed since the scan are read again and backed up as they are now");
                if (it->version_id != was_id) watch_read_again(cat, &watch, it, was_id, log, log_ctx);
                if (!watch.raised || !version_held(cat, it->version_id))
                for (int k = 0; k < n; k++) {
                    if (!want[k]) continue;
                    stats[k].files_rehashed++;
                    /* Only the database here knows what it is now. */
                    if (strcmp(was, it->hash) != 0) {
                        bd_reread r = {it->source_name, it->rel, "", "", it->version_size, it->node_mtime, bd_now_ms(), 0, 0};
                        snprintf(r.hash, sizeof(r.hash), "%s", it->hash);
                        snprintf(r.was, sizeof(r.was), "%s", was);
                        bd_reread_note(cat, &dests[k].reread, dests[k].media_id, dests[k].job, dests[k].encrypted || it->encrypt ? cat->key : NULL, &r);
                    }
                    /* As it is now, it may be on this drive already. */
                    if (has_good_copy(cat, it->version_id, dests[k].media_id)) {
                        stats[k].files_already_there++;
                        want[k] = 0;
                    }
                }
            }
            /* Of a change that is held back, no more is copied. */
            if (watch.raised && version_held(cat, it->version_id)) {
                bd_progress_skip(cat, it->version_size);
                if (ready && !it->uses) {
                    free(it->data);
                    it->data = NULL;
                }
                for (int k = 0; k < n; k++) stats[k].files_held_back += want[k] != 0;
                continue;
            }
            /* The count the bar shows is of the files read to be copied,
             * as its total is: not those passed over (U83). */
            if (fits_one) bd_report_file(cat, files_read++, it->rel, it->version_size);

            /* Room on each drive, then where the copy goes there. */
            FILE *outs[MAX_DESTS];
            const uint8_t *keys[MAX_DESTS];
            pending_copy *ps[MAX_DESTS];
            int which[MAX_DESTS], holes[MAX_DESTS], nr = 0;
            for (int k = 0; k < n; k++) {
                if (!want[k]) continue;
                backup_dest *d = &dests[k];
                const uint8_t *key = (d->encrypted || it->encrypt) ? cat->key : NULL;
                int64_t need = copy_need(it, key != NULL), room = item_room(d, it, key != NULL);
                int64_t was = 0;
                int fit = dest_fit_item(cat, d, it, need, room, &was);
                if (fit == FITS && was) d->budget += was;
                /* A file named like a temp file may have the name that a copy
                 * waiting in the group took as its temp, and its copy, once
                 * there, the name the next one would take: the group is
                 * flushed before it, and it is flushed on its own. */
                if (tmp_named && d->ng) {
                    dest_flush(&sql, d, n, log, log_ctx);
                    if (d->gone) {
                        gone = 1;
                        continue;
                    }
                }
                /* A copy found on the drive waits in found for its flush:
                 * found is flushed when full, before the next. */
                if (d->found.n >= BATCH) {
                    dest_flush(&sql, d, n, log, log_ctx);
                    if (d->gone) {
                        gone = 1;
                        continue;
                    }
                }
                /* A copy taken in counts against a place's limit as one
                 * written would (critique 0.23.0, U20). */
                if (adopt_alongside(&sql, d->store, key, it, &d->found, &stats[k])) {
                    if (d->budget >= 0) d->budget = d->budget > copy_need(it, key != NULL) ? d->budget - copy_need(it, key != NULL) : 0;
                    continue;
                }
                /* No room, but maybe there already, unknown (critique 0.22.0, 7). */
                if ((fit == DRIVE_FULL || fit == OVER_LIMIT) && adopt_unknown_at_place(&sql, d->store, key, it, &d->found, &stats[k])) {
                    if (d->budget >= 0) d->budget = d->budget > copy_need(it, key != NULL) ? d->budget - copy_need(it, key != NULL) : 0;
                    continue;
                }
                if (fit == TOO_BIG_FOR_FS) {
                    /* Planned out: never read, never half written. */
                    if (!d->too_big_said++) {
                        if (n > 1) bd_logf(log, log_ctx, "\"%s\": " BD_WHY_FAT32 ". Such files wait for another drive", d->label);
                        else bd_logf(log, log_ctx, BD_WHY_FAT32 ". Such files wait for another drive");
                    }
                    stats[k].files_no_room++;
                    stats[k].bytes_no_room += it->version_size;
                    stats[k].files_too_big++;
                    stats[k].bytes_too_big += it->version_size;
                    stats[k].too_big_why = BD_WHY_FAT32;
                    continue;
                }
                if (fit == DRIVE_FULL) {
                    /* Weighed at the least it takes on any drive: its data
                     * alone, holes left out, for a plain copy of a file with
                     * holes (critique 0.23.0, U19). */
                    int64_t least = !it->encrypt && it->data_bytes >= 0 && it->data_bytes < room ? it->data_bytes : room;
                    if (biggest > 0 && least > biggest) {
                        /* No drive you have could take it. */
                        if (stats[k].files_bigger_than_drives < 20)
                            bd_logf(log, log_ctx, "%s is bigger than every backup drive you have: leave it out, or back it up to a bigger drive", it->rel);
                        stats[k].files_bigger_than_drives++;
                        stats[k].bytes_bigger_than_drives += it->version_size;
                    } else if (!d->full_said++) {
                        if (d->no_room) {
                            /* Not full: smaller than what is kept free on
                             * it for the database's copies (UX review 2). */
                            char fr[32], kp[32];
                            room_text(d->space_free, fr, sizeof(fr));
                            /* The setting, as drives and status say it, where
                             * that alone leaves no room (critique 0.26.0, 47). */
                            int64_t kept = d->reserve, set = d->secondary ? 0 : bd_reserve_bytes(cat);
                            room_text(set > 0 && set < kept && d->space_free <= set ? set : kept, kp, sizeof(kp));
                            stats[k].nothing_fits = 1;
                            /* An extra place keeps no drive's reserve, only
                             * room for BRODALF's own next files there (fix
                             * check 0.24.0, U176). */
                            if (d->secondary && n > 1)
                                bd_logf(log, log_ctx, "no starred file fits on \"%s\": it has %s free, and BRODALF's own files "
                                        "there (the next copy of the database) take %s", d->label, fr, kp);
                            else if (d->secondary)
                                bd_logf(log, log_ctx, "no starred file fits on the place: it has %s free, and BRODALF's own files "
                                        "there (the next copy of the database) take %s", fr, kp);
                            else if (n > 1)
                                bd_logf(log, log_ctx, "nothing fits on \"%s\": it has %s free, and BRODALF keeps %s free on each drive "
                                        "for its database copies", d->label, fr, kp);
                            else
                                bd_logf(log, log_ctx, "nothing fits on the drive: it has %s free, and BRODALF keeps %s free on each "
                                        "drive for its database copies", fr, kp);
                        } else say_no_room(d, n, log, log_ctx);
                    }
                    stats[k].files_no_room++;
                    stats[k].bytes_no_room += it->version_size;
                    continue;
                }
                if (fit == OVER_LIMIT) {
                    if (!limit_said[k]++)
                        bd_logf(log, log_ctx, "\"%s\" has reached the size you set for it; starred files over it are not copied there",
                                d->label);
                    stats[k].files_over_limit++;
                    stats[k].bytes_over_limit += it->version_size;
                    continue;
                }
                if (d->ng >= (size_t)group_files()) dest_flush(&sql, d, n, log, log_ctx);
                if (d->gone) {
                    gone = 1;
                    continue;
                }
                pending_copy *p = &d->group[d->ng];
                int64_t failed_before = stats[k].files_failed;
                temp_waiting waiting = {dest_temp_waiting, d};
                int placed = dest_place(&sql, d->store, key, it, p, &d->marks, &d->found, &stats[k], log, log_ctx);
                if (placed && ready) {
                    p->tmp_rel = bd_temp_name(p->dest_rel, 0);
                    p->local_tmp = p->tmp_rel ? d->store->ops->staging_path(d->store, p->tmp_rel) : NULL;
                    if (p->local_tmp) {
                        p->bytes = it->node_size;
                        p->room = room_taken(d, need) + folders_room(&d->folders, it->node_id, it->parent_id, 1);
                        if (d->space_free >= 0) d->space_free -= p->room;
                        p->budget = p->bytes + (p->sealed ? p->bytes / 1024 + 4096 : 0);
                        if (p->budget > d->budget) p->budget = d->budget > 0 ? d->budget : 0;
                        if (d->budget >= 0) d->budget -= p->budget;
                        d->group_bytes += p->bytes;
                        d->ng++;
                        if (!it->uses++) sf.write_bytes += it->mem;
                        if (write_later(d, p)) write_over(&sql, d, p, log, log_ctx);
                        if (d->gone) gone = 1;
                        continue;
                    }
                    /* Its folder cannot be made: the ordinary way says why. */
                    free(p->tmp_rel);
                    p->tmp_rel = NULL;
                }
                if (!placed || !dest_open(&sql, d->store, p, &waiting, &stats[k], log, log_ctx)) {
                    if (dest_gone(cat, d, failed_before, log, log_ctx)) gone = 1;
                    continue;
                }
                outs[nr] = p->out;
                keys[nr] = key;
                ps[nr] = p;
                which[nr] = k;
                /* Its holes are left out of the copy where the drive keeps them. */
                holes[nr] = copy_holes(d, it, key != NULL) && bd_file_allow_holes(p->out) == 0;
                nr++;
            }
            if (ready) {
                bd_io_tick(it->node_size);
                /* The writers keep some behind: more would only take memory. */
                for (int k = 0; k < n; k++)
                    if (dests[k].nwriting > WRITES_BEHIND || sf.write_bytes > AHEAD_BYTES / 2) {
                        writes_drain(&sql, &dests[k], sf.write_bytes > AHEAD_BYTES / 2 ? 2 : WRITES_BEHIND / 2, log, log_ctx);
                        if (dests[k].gone) gone = 1;
                    }
                if (!it->uses) {
                    free(it->data);
                    it->data = NULL;
                }
            }
            if (gone) left = dests_left(cat, dests, n);
            if (!left) {
                at++;
                break;
            }
            if (!nr) continue;
            char hash[BD_HASH_HEX_LEN + 1] = "";
            int64_t sizes[MAX_DESTS];
            int failed[MAX_DESTS];
            int rc = bd_hash_copy_many(it->read_from ? it->read_from : it->orig, outs, keys, holes, nr, hash, sizes, failed);
            if (rc == -2) rc = 0; /* every copy failed: failed[] says so */
            int in_use_noted = 0;
            for (int j = 0; j < nr; j++) {
                backup_dest *d = &dests[which[j]];
                int64_t failed_before = d->stats->files_failed;
                int r = dest_written(d->store, ps[j], rc, failed[j], sizes[j], hash, d->stats, &in_use_noted, &gone_roots, cat,
                                         log, log_ctx);
                if (r == 2) cancelled = 1;
                if (r == 0 && dest_gone(cat, d, failed_before, log, log_ctx)) gone = 1;
                if (r != 1) continue;
                if (changed_before && !in_use_noted) {
                    forget_copy_changed(cat, ps[j]->orig);
                    changed_before = any_copy_changed(cat);
                }
                pending_copy *p = ps[j];
                if (d->space_free >= 0)
                    d->space_free -= room_taken(d, holes[j] ? it->data_bytes : p->bytes) + folders_room(&d->folders, it->node_id, it->parent_id, 1);
                if (d->budget >= 0) {
                    d->budget -= p->bytes + (p->sealed ? p->bytes / 1024 + 4096 : 0);
                    if (d->budget < 0) d->budget = 0; /* -1 is no limit */
                }
                d->group_bytes += p->bytes;
                d->ng++;
                if (d->group_bytes >= SYNC_BYTES || d->ng == (size_t)group_files() || tmp_named) {
                    dest_flush(&sql, d, n, log, log_ctx);
                    if (d->gone) gone = 1;
                }
            }
            if (gone) left = dests_left(cat, dests, n);
            if (cancelled || !left) {
                at++;
                break;
            }
        }
        /* A stop during the group's last copy is still a stop. */
        if (!cancelled && bd_cancelled(cat)) cancelled = 1;
        /* The files after this group are read while it is flushed. */
        if (!cancelled && left) {
            if (!sqlite3_get_autocommit(cat->db)) list_more(&sf, q, source_id, at);
            read_ahead(&sf);
        }
        dests_flush(&sql, dests, n, log, log_ctx);
        for (int k = 0; k < n; k++)
            if (dests[k].gone) gone = 1;
        if (gone) left = dests_left(cat, dests, n);
        /* SQLite takes a failed COMMIT back whole. A disk that was full
         * before it ends the transaction, or just the one change: then the
         * batch is taken back here. */
        int lost = in_txn && sqlite3_get_autocommit(cat->db);
        if (in_txn && !lost && sql.full) {
            bd_exec(cat, "ROLLBACK");
            lost = 1;
        }
        if (in_txn && !lost && bd_commit(cat) != 0) {
            note_db_error(&sql);
            if (!sqlite3_get_autocommit(cat->db)) bd_exec(cat, "ROLLBACK");
            lost = 1;
        }
        if (lost) {
            /* The batch is not recorded, so not one of its files counts,
             * but those recorded after the transaction ended. The copies
             * are on the drives. When the database can be written again (the
             * disk that was full has room), the batch is gone through once
             * more, and finds them there; else the backup stops. */
            for (int k = 0; k < n; k++) {
                stats[k] = before.stats[k];
                dests[k].budget = before.budget[k];
                for (size_t i = from; i < at; i++) {
                    const backup_item *it = sf.v[i];
                    if (!(it->asked & (1u << k)) || !has_good_copy(cat, it->version_id, dests[k].media_id)) continue;
                    stats[k].files_considered++;
                    stats[k].files_copied++;
                    stats[k].bytes_copied += it->version_size;
                }
            }
            if (before.lost_at == before.last_id || !db_takes_writes(cat)) {
                unrecorded = 1;
            } else {
                before.lost_at = before.last_id;
                last_id = before.last_id;
                files_read = before.files_read;
                cat->prog_bytes = before.prog_bytes;
                ahead_files = before.ahead_files;
                ahead_bytes = before.ahead_bytes;
            }
        }
        for (size_t i = from; i < at; i++) item_done(&sf, sf.v[i]);
        sf.start = at;
        if (sf.next < at) sf.next = at;
        if (lost) list_again(&sf, last_id);
        if (lost) watch.raised = 0; /* with the rest of the batch: counted, and raised again by the next of them */
        /* The room left, read again: the file system's own count, which
         * knows what each copy really took. */
        for (int k = 0; k < n; k++) {
            backup_dest *d = &dests[k];
            int64_t total = 0, freeb = -1;
            if (!d->gone && d->space_free >= 0 && bd_test_free_bytes < 0 && d->store->ops->space(d->store, &total, &freeb) == 0)
                d->space_free = freeb;
        }
        /* What was copied is recorded, on the disk, group by group: a backup
         * cut short keeps it. Its job says how far it came. */
        if (!cancelled && !unrecorded) {
            int64_t before = cat->changes;
            int lazy = bd_pf_lazy(cat->pf, 1); /* on the disk with the next group */
            for (int k = 0; k < n; k++) note_job_progress(cat, dests[k].job, &stats[k]);
            bd_pf_lazy(cat->pf, lazy);
            bd_catalog_noted(cat, before);
        }
    }
    if (unrecorded && !bd_db_away(cat)) {
        bd_logf(log, log_ctx, "%s", sql.db_err);
        bd_logf(log, log_ctx, "the backup stops, as the database cannot be read or written. Once that is put right, back up again: "
                              "what is on the drive already is found there and not copied again");
    }
    small_files_free(&sf);
    sqlite3_finalize(q);
    sqlite3_finalize(have);
    if (sql.revived == 1)
        bd_logf(log, log_ctx, "the copy is there again as it was, so it counts again: %s", sql.revived_one ? sql.revived_one : "");
    else if (sql.revived > 1)
        bd_logf(log, log_ctx, sql.revived_unreadable ? "%lld copies marked missing or unreadable are there again as they were, so they count again"
                                                       : "%lld copies marked missing are there again as they were, so they count again",
                (long long)sql.revived);
    sql_end(&sql);

    for (int k = 0; k < n && !cancelled; k++)
        /* Nor on a drive where nothing fits: "1 empty folder made" after a
         * backup that copied nothing (critique 0.25.0, 31). */
        if (!dests[k].gone && !dests[k].secondary && !(stats[k].nothing_fits && !stats[k].files_copied)) make_empty_folders(cat, dests[k].store, source_id, &stats[k], log, log_ctx);

    /* Older copies found gone, on the drives still there. */
    for (int k = 0; k < n; k++) {
        backup_dest *d = &dests[k];
        if (d->gone || !d->marks.n) continue;
        int txn = bd_txn_begin(cat);
        int64_t dropped = bd_copy_marks_apply(cat, &d->marks);
        if (dropped < 0) bd_logf(log, log_ctx, "cannot record the copies found gone: %s", sqlite3_errmsg(cat->db));
        bd_txn_end(cat, txn, dropped >= 0);
        if (dropped > 0) {
            say_gone(d, log, log_ctx);
            gone = 1;
        }
    }

    for (int k = 0; k < n; k++) {
        backup_dest *d = &dests[k];
        int64_t total_bytes = 0, free_bytes = 0;
        if (!d->gone && d->store->ops->space(d->store, &total_bytes, &free_bytes) == 0)
            bd_media_note_space(cat, d->media_id, total_bytes, free_bytes, "after backup");
        dest_close(d);
    }
    for (int k = 0; k < n; k++) stats[k].mass_change = watch.raised;
    free(watch.root);
    bd_report(cat, n == 1 ? stats[0].files_copied : files_read, NULL, 1);
    bd_progress_end(cat);
    for (int k = 0; k < n; k++)
        bd_job_finish(cat, dests[k].job,
                      dests[k].gone || unrecorded ? "failed" : cancelled ? "stopped" : stats[k].files_failed || stats[k].mass_change ? "partial" : "done",
                      stats[k].files_copied, stats[k].files_failed, stats[k].bytes_copied);
    /* It may have read what the scans could not: counted as it is now. */
    if (stats[0].files_unread) note_unread(cat, stats, n);
    /* The drives it went through to: the deletions found before it no
     * longer count toward a mass change there (bd_gone_counts). */
    for (int k = 0; k < n && !source_id && !cancelled && !unrecorded; k++) {
        sqlite3_stmt *u;
        int64_t before_note = cat->changes;
        if (dests[k].gone || stats[k].mass_change || (stats[k].files_failed && !stats[k].files_copied)) continue;
        if (sqlite3_prepare_v2(cat->db, "UPDATE media SET through_job=?2 WHERE id=?1", -1, &u, NULL) != SQLITE_OK) continue;
        sqlite3_bind_int64(u, 1, dests[k].media_id);
        sqlite3_bind_int64(u, 2, dests[k].job);
        sqlite3_step(u);
        sqlite3_finalize(u);
        bd_catalog_noted(cat, before_note);
    }
    bd_exec(cat, "DELETE FROM temp.bk_dests; DELETE FROM temp.bk_order");
    /* Cut off for a drive: what it copied last may be whole there and not be
     * recorded. */
    for (int k = 0; k < n; k++) {
        if (!dests[k].gone && !unrecorded) continue;
        bd_unlisted_due_set(cat, dests[k].media_id, 1);
        if (dests[k].gone) bd_media_note_cut_backup(cat, dests[k].media_id);
    }
    if (bd_db_away(cat)) {
        roots_gone_free(&gone_roots);
        free(dests);
        bd_fail_away(cat);
        return BD_ERR_DB;
    }
    /* Each drive still there gets the catalog as it is now, under a new
     * name, also when the backup was stopped or another drive went: what
     * it holds can be found from the drive alone. It is packed once for all
     * of them, and not made again where the one there is as new. */
    {
        int64_t ids[MAX_DESTS];
        int m = 0;
        for (int k = 0; k < n && k < MAX_DESTS; k++)
            if (!dests[k].gone && !(dests[k].secondary && stats[k].files_no_room > 0 && stats[k].files_copied == 0 && stats[k].files_failed == 0) &&
                place_db_copy_over(cat, dests[k].media_id) <= 0)
                ids[m++] = dests[k].media_id;
        if (m > 1) bd_catalog_copy_ahead(cat, ids, m);
    }
    for (int k = 0; k < n; k++) {
        backup_dest *d = &dests[k];
        if (d->gone) continue;
        /* An extra place's limit counts BRODALF's own files too: a copy
         * of the database that would go past it is not written (critique
         * 0.23.0, U20; owner's answer to 0.21.0 #5). */
        /* No starred file could go to an extra place: a copy of the
         * database alone would only take its room (fix check 0.24.0, U176). */
        if (d->secondary && stats[k].files_no_room > 0 && stats[k].files_copied == 0 && stats[k].files_failed == 0) {
            if (n > 1)
                bd_logf(log, log_ctx, "the database was not copied to \"%s\": no starred file fits there", d->label);
            else
                bd_logf(log, log_ctx, "the database was not copied to the place: no starred file fits there");
            stats[k].long_paths = bd_media_long_paths(cat, d->media_id, NULL);
            continue;
        }
        int64_t over = place_db_copy_over(cat, d->media_id);
        if (over > 0) {
            char lim[32];
            room_text(over, lim, sizeof(lim));
            if (n > 1)
                bd_logf(log, log_ctx, "the database was not copied to \"%s\": the copy would go past the %s limit you set there", d->label, lim);
            else
                bd_logf(log, log_ctx, "the database was not copied to the place: the copy would go past the %s limit you set there", lim);
            stats[k].long_paths = bd_media_long_paths(cat, d->media_id, NULL);
            continue;
        }
        if (bd_catalog_copy_to_media(cat, d->media_id) == BD_OK) {
            stats[k].catalog_revision = bd_catalog_revision(cat);
        } else if (!bd_media_present(cat, d->media_id)) {
            /* It went away after its last copy, or had nothing to copy: it
             * is said gone like a drive that went mid-copy, not as a
             * database copy that failed (critique 0.23.0, U78). */
            say_gone(d, log, log_ctx);
            gone = 1;
            sqlite3_stmt *u;
            if (d->job && sqlite3_prepare_v2(cat->db, "UPDATE jobs SET status='failed' WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(u, 1, d->job);
                sqlite3_step(u);
                sqlite3_finalize(u);
            }
            continue;
        } else if (bd_media_list_failed(cat, d->media_id)) {
            /* The copy is there, its list of newest copies is not. */
            stats[k].catalog_revision = bd_catalog_revision(cat);
            stats[k].newest_list_failed = 1;
            if (n > 1)
                bd_logf(log, log_ctx, "the list of where each file's newest copy is could not be written to \"%s\", so the "
                                      "newest list there misses this backup: %s",
                        d->label, bd_catalog_error(cat));
            else
                bd_logf(log, log_ctx, "the list of where each file's newest copy is could not be written to the drive, so the "
                                      "newest list there misses this backup: %s",
                        bd_catalog_error(cat));
        } else {
            stats[k].catalog_copy_failed = 1;
            stats[k].database_not_saved = cat->copy_not_saved;
            if (cat->copy_not_saved) snprintf(stats[k].not_saved_why, sizeof(stats[k].not_saved_why), "%s", bd_catalog_error(cat));
            stats[k].catalog_copy_errno = cat->copy_not_saved ? 0 : catalog_copy_why(cat, d);
            if (cat->copy_not_saved)
                /* The PC's own file, not the drive. */
                bd_logf(log, log_ctx, "the database on this PC could not be saved, so no copy of it went to %s%s%s: %s",
                        n > 1 ? "\"" : "the drive", n > 1 ? d->label : "", n > 1 ? "\"" : "", bd_catalog_error(cat));
            else if (n > 1)
                bd_logf(log, log_ctx, "the catalog could not be copied to \"%s\", so no copy of it there knows what this backup copied: %s",
                        d->label, bd_catalog_error(cat));
            else
                bd_logf(log, log_ctx, "the catalog could not be copied to the drive, so no copy of it there knows what this backup copied: %s",
                        bd_catalog_error(cat));
            /* Damaged inside: backing up again does not help, recovering does. */
            if (bd_catalog_check_sound(cat) != BD_OK) stats[k].catalog_damaged = 1;
        }
        /* What the drive refused, kept with it for status, drives and need,
         * or cleared once a write there worked (critique 0.23.0, U62, U160).
         * With no new copy of the database due, nothing was written there
         * that would show the files it refused to be another trouble. */
        if (stats[k].files_copied > 0 || (!stats[k].catalog_copy_failed && (cat->copy_put || !stats[k].files_failed)))
            stats[k].drive_read_only = 0;
        else if (!stats[k].catalog_copy_failed) {
            /* As the copying found it. */
        } else if (stats[k].catalog_copy_errno == EROFS || stats[k].catalog_copy_errno == EACCES ||
                 stats[k].catalog_copy_errno == EPERM)
            stats[k].drive_read_only = stats[k].catalog_copy_errno;
        if (!stats[k].database_not_saved || stats[k].files_copied > 0)
            bd_media_note_write(cat, d->media_id,
                                stats[k].drive_read_only ? stats[k].drive_read_only
                                : stats[k].catalog_copy_failed ? stats[k].catalog_copy_errno
                                                               : 0);
        stats[k].long_paths = bd_media_long_paths(cat, d->media_id, NULL);
        bd_log_long_paths(log, log_ctx, stats[k].long_paths, n > 1 ? d->label : NULL);
        int64_t rev = 0;
        if (bd_media_copy_clash(cat, d->media_id, &rev))
            bd_logf(log, log_ctx, "\"%s\" already had a different copy of this database at revision %lld: two copies of this database "
                                  "were used separately. Both stay on the drive, this one beside it under a name of its own",
                    d->label, (long long)rev);
    }
    if (gone) {
        for (int k = 0; k < n; k++)
            if (dests[k].gone) stats[k].went = BD_DRIVE_AWAY; /* fail_dests_gone looks which it was */
        bd_status r = fail_dests_gone(cat, media_ids, stats, n);
        roots_gone_free(&gone_roots);
        free(dests);
        return r;
    }
    roots_gone_free(&gone_roots);
    free(dests);
    if (unrecorded) {
        bd_fail(cat, BD_ERR_DB, "%s", sql.db_err);
        cat->fail_errno = sql.db_errno; /* a full disk is no fault in BRODALF */
        return BD_ERR_DB;
    }
    if (cancelled) return bd_fail_cancelled(cat);
    return BD_OK;
}

/* ---- Before a backup: what it would do ---------------------------------- */

#define MASS_CHANGE_MIN_FILES 50
/* Of fewer files, from this many on, it counts when nearly all of them changed
 * and look encrypted (small_hit). */
#define MASS_SMALL_MIN_FILES 10

/* Files this drive holds (a good copy of some version of it), and whether
 * the newest version it holds is still the file's contents: the checksum is
 * the test, not size or time. A held file that is gone from its folder
 * counts as changed too (GONE_COUNTS): encrypting files to new names and
 * deleting the originals leaves the drive's files deleted, not changed.
 * One a skip rule leaves out is still in its folder and does not count
 * (critique 0.26.0, 10). A moved file keeps its
 * copies (the new node takes the old one's versions), so moves do not
 * count. */
/* Over every drive (?1 0), a copy of contents found in a mass change the
 * user has not accepted yet (BD_SQL_HELD) is not counted: a drive
 * that took them in while the change stopped another drive does not make
 * the change look taken in, nor take it out of the scan's warning, the
 * changed list or restore --changed (critique 0.25.0, 7). That drive on
 * its own holds the contents there are now. */
#define HELD_NO(n)                                                                                      \
    "(SELECT MAX(v.version_no) FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=" n ".id" \
    " AND (?1=0 OR c.media_id=?1) AND c.state='ok' AND (?1<>0 OR NOT " BD_SQL_HELD("v", n) "))"
/* SQL: a backup to some drive took in the contents node n has now, whatever
 * became of the copy since: its drive died or was set up anew, or a check
 * found it damaged. Such a change is not counted toward a mass change
 * (critique 0.21.0, 6): a drive kept away from home comes back to many
 * ordinary edits, all of them already on the drives at home. Only a change
 * no backup has taken in yet, as since the last backup (or found by the
 * last scan), is what ransomware would look like. A version found in a mass
 * change that the user has not accepted yet (BD_SQL_HELD) never counts as
 * taken in: a copy made of it without the user's word, by a backup to a
 * drive that held none of the changed files, does not make the change look
 * backed up. */
#define CURRENT_BACKED_UP(n) "(" BD_SQL_FACT(n, BD_FACT_BACKED_UP) "<>0)"

/* SQL: node n was found deleted in a mass change that waits for the user's
 * word, and they marked it as seen (deleted_ack): it is still part of that
 * change, listed (changed) and brought back (restore --changed) until it is
 * accepted. Marking a deletion as seen keeps track of where the file still
 * is; it is no way out of the way back (critique 0.25.0, 14). */
#define DELETED_IN_HELD_CHANGE(n)                                                                       \
    "(" n ".deleted<>0 AND " n ".left_out=0 AND " n ".deleted_ack=1 AND " BD_SQL_IN_ALARM(n, n ".since") ")"

/* SQL: node n is gone from its folder, not marked as seen, and counts
 * toward a mass change for drive m (0: over every drive; bd_gone_counts).
 * It counts when it was found after the last backup to the drive that went
 * through (media.through_job) and after the user last accepted a change
 * (bd_mass_change_accept), so those of ordinary weeks do not add up until
 * backups stop (critique 0.26.0, 11); a refused backup did not go through,
 * so those of an attack that spans several scans do. Over every drive:
 * found since the last one that went through to any drive that holds the
 * file; but one found in a mass change as long as such a drive is left to
 * which none did, as the drive that refused it. */
#define GONE_COUNTS(n, m)                                                                               \
    "(" n ".deleted<>0 AND bd_gone(" n ".kind," n ".since," BD_SQL_IN_ALARM(n, n ".since") "," m ")<>0)"

/* SQL: node n is gone from its folder, not marked as seen, and the user has
 * not accepted a change since: undoing a mass change (restore --changed)
 * brings it back, also when backups went through since and it no longer
 * counts toward the warning (GONE_COUNTS): what deleted a few files first,
 * under the warning, is part of what deleted the rest. */
#define GONE_COMES_BACK(n)                                                                              \
    "(" n ".deleted<>0 AND " n ".left_out=0 AND " n ".deleted_ack=0 AND " n ".since>" BD_SQL_ACCEPTED_JOB ")"

typedef struct {
    int64_t held, changed, deleted;
    int mass; /* a quarter or more (of at least 50), or nearly all of fewer (small_hit), over every root or over one on its own */
} mass_count;

static int mass_trips(int64_t held, int64_t changed)
{
    return held >= MASS_CHANGE_MIN_FILES && changed * 4 >= held;
}

/* A small collection, or a root of one: nearly every file that a drive holds
 * changed or is gone, and as many look encrypted now, in place or as new files.
 * Someone who edits, retags or deletes all of a dozen files is not asked. */
static int small_hit(bd_catalog *cat, int64_t source_id, int64_t held, int64_t changed)
{
    if (held < MASS_SMALL_MIN_FILES || held >= MASS_CHANGE_MIN_FILES || changed * 10 < held * 9) return 0;
    sqlite3_stmt *q;
    int64_t hit = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "WITH f AS MATERIALIZED (SELECT n.deleted AS gone, cv.id AS cv, cv.looks AS looks, cv.size AS size,"
                           "  (SELECT ov.id FROM versions ov WHERE ov.node_id=n.id AND ov.id<>cv.id AND EXISTS(SELECT 1 FROM copies oc WHERE oc.version_id=ov.id AND oc.state='ok')"
                           "   ORDER BY " BD_SQL_RECENT_FIRST("ov") " LIMIT 1) AS ov"
                           "  FROM nodes n JOIN versions cv ON cv.id=n.current_version_id WHERE n.is_dir=0 AND n.left_out=0 AND " BD_SQL_ACTIVE("n")
                           "  AND (?1=0 OR n.source_id=?1) AND CASE WHEN n.deleted THEN n.deleted_ack=0 ELSE NOT " CURRENT_BACKED_UP("n") " END)"
                           " SELECT COALESCE(SUM(NOT gone AND EXISTS(SELECT 1 FROM versions o WHERE o.id=f.ov AND (" TURNED("o", "f") " OR " NOISY("o", "f") "))),0)"
                           "  +MIN(COALESCE(SUM(gone AND looks<>" BD_STR(LOOKS_OTHER) "),0), COALESCE(SUM(NOT gone AND ov IS NULL AND looks IN " LOOKS_NOT_TOLD "),0)) FROM f",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) hit = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return hit * 10 >= changed * 9;
}

/* The count is over every root together and over each root on its own:
 * a change to most of one root is not hidden by the files of the others
 * (U117), as when half of an attack was put right and the rest waits. */
static int mass_count_get(bd_catalog *cat, int64_t media_id, int64_t source_id, mass_count *mc)
{
    int64_t id, held, changed, gone, small[32][3];
    int root_trips = 0, n_small = 0;
    memset(mc, 0, sizeof(*mc));
    bd_db_lock(cat);
    const bd_survey *all = bd_survey_get(cat);
    for (int i = 0; all && bd_survey_mass(all, i, media_id, &id, &held, &changed, &gone); i++) {
        if (source_id && id != source_id) continue;
        mc->held += held;
        mc->changed += changed;
        mc->deleted += gone;
        if (mass_trips(held, changed)) root_trips = 1;
        else if (held >= MASS_SMALL_MIN_FILES && held < MASS_CHANGE_MIN_FILES && n_small < 32) {
            small[n_small][0] = id;
            small[n_small][1] = held;
            small[n_small++][2] = changed;
        }
    }
    mc->mass = root_trips || mass_trips(mc->held, mc->changed);
    bd_db_unlock(cat);
    /* Asked for last: it goes through the files. */
    if (!mc->mass) mc->mass = small_hit(cat, source_id, mc->held, mc->changed);
    for (int i = 0; i < n_small && !mc->mass; i++) mc->mass = small_hit(cat, small[i][0], small[i][1], small[i][2]);
    return all ? 0 : -1;
}

/* The files that changed or were deleted since their newest copy on a drive
 * (0: any) was made, or may count as such: all but those gone whose copies
 * and times say they do not (GONE_COUNTS). */
typedef struct {
    int64_t media_id;
    int gone;      /* 0 changed ones only, 1 deleted ones only, 2 both */
    int seen;      /* deleted ones marked as seen too (DELETED_IN_HELD_CHANGE) */
    const int64_t *roots; /* of these only, when set */
    size_t n_roots;
} changed_ctx;

static int changed_want(void *ctx, const bd_facts *t, const bd_held *h)
{
    const changed_ctx *c = ctx;
    const bd_pass *w = bd_facts_drives(t);
    if (!h->active || (h->f.deleted ? !c->gone || h->f.left_out || (h->f.deleted_ack && !c->seen) : c->gone == 1)) return 0;
    if (c->roots) {
        size_t i = 0;
        while (i < c->n_roots && c->roots[i] != h->source_id) i++;
        if (i == c->n_roots) return 0;
    }
    int d = c->media_id ? bd_pass_drive_index(w, c->media_id) : -1;
    return (!c->media_id || d >= 0) && bd_changed_on(w, &h->f, d) == 2;
}

static char *changed_kinds(bd_catalog *cat, const changed_ctx *c)
{
    bd_facts *t = bd_facts_get(cat);
    char *json = t ? bd_kinds_json(t, changed_want, (void *)c) : NULL;
    bd_facts_done(cat, t);
    return json;
}

int bd_mass_change_large(bd_catalog *cat)
{
    mass_count mc;
    return mass_count_get(cat, 0, 0, &mc) != 0 || mc.mass;
}

static int held_kind(void *ctx, const bd_facts *t, const bd_held *h)
{
    (void)t;
    return h->active && !h->f.deleted && h->f.cur_held && (!*(int64_t *)ctx || h->source_id == *(int64_t *)ctx);
}

/* Files whose contents now were found in a mass change the user has not
 * accepted yet (bd_mass_change_hold), in the roots still backed up. */
static int64_t mass_held_now(bd_catalog *cat, int64_t source_id)
{
    bd_facts *t = bd_facts_get(cat);
    int64_t n = t ? bd_kinds_files(t, held_kind, &source_id, NULL) : 0;
    bd_facts_done(cat, t);
    return n;
}

/* The same check over every drive at once, for a scan to warn while the
 * user can still look, before any backup. A change found before and not
 * accepted yet (bd_mass_change_hold) still counts. */
bd_status bd_mass_change(bd_catalog *cat, int64_t *files_held, int64_t *held_changed, int64_t *held_deleted, int *mass)
{
    *files_held = *held_changed = 0;
    if (held_deleted) *held_deleted = 0;
    *mass = 0;
    mass_count mc;
    if (mass_count_get(cat, 0, 0, &mc) != 0) return bd_fail_db(cat, "work out how many files changed");
    *files_held = mc.held;
    *held_changed = mc.changed;
    if (held_deleted) *held_deleted = mc.deleted;
    /* Of a change that a first backup met, no drive has most as they were. */
    const int64_t held = mass_held_now(cat, 0);
    if (held > *held_changed) *held_changed = held;
    *mass = mc.mass || held > 0;
    return BD_OK;
}

/* The first job that found any of the changes that count for a drive (0:
 * over all of them), in root source_id (0: any): a file's first contents
 * since that no backup took in, or the job that found it gone; 0 when there
 * are none, -1 when it fails. */
static int64_t mass_first_job(bd_catalog *cat, int64_t media_id, int64_t source_id)
{
    sqlite3_stmt *q;
    int64_t first = -1;
    changed_ctx cc = {media_id, 2, 1, source_id ? &source_id : NULL, source_id ? 1 : 0};
    char *kinds = changed_kinds(cat, &cc);
    if (kinds && sqlite3_prepare_v2(cat->db,
                           "WITH h AS MATERIALIZED (SELECT n.id AS nid, " HELD_NO("n") " AS vno"
                           "  FROM json_each(?20) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value)"
                           " SELECT COALESCE(MIN(CASE WHEN n.deleted<>0 THEN n.since ELSE COALESCE((SELECT MIN(v.first_job) FROM versions v"
                           /* Since it held last what the drive has: what an attack left that was undone since is no part of this. */
                           "  WHERE v.node_id=n.id AND v.version_no>h.vno AND v.first_job>=COALESCE((SELECT MAX(p.to_job) FROM past p WHERE p.node_id=n.id AND p.version_id=hv.id),0) AND (" BD_SQL_TAKEN("v") " IS NULL OR " BD_SQL_HELD("v", "n") ")),"
                           "  n.since) END),0)"
                           " FROM h JOIN nodes n ON n.id=h.nid JOIN versions hv ON hv.node_id=h.nid AND hv.version_no=h.vno"
                           " WHERE n.is_dir=0 AND ((n.deleted=0 AND hv.id IS NOT n.current_version_id AND NOT " CURRENT_BACKED_UP("n") ")"
                           "  OR " GONE_COUNTS("n", "?1") " OR " DELETED_IN_HELD_CHANGE("n") ") AND " BD_SQL_ACTIVE("n"),
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        sqlite3_bind_text(q, 20, kinds, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) first = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    free(kinds);
    return first;
}

/* What each file is worth depends on the alarms (BD_SQL_HELD): those with
 * contents found from job first on are worked out again. */
int bd_alarms_changed(bd_catalog *cat, int64_t first)
{
    sqlite3_stmt *q;
    int rc;
    if (sqlite3_prepare_v2(cat->db, "SELECT bd_dirty(node_id) FROM versions WHERE version_no>1 AND first_job>=?", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, first);
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {}
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* An alarm over root source_id (0: every root) from job first on; one there
 * is goes back that far. */
static int alarm_raise(bd_catalog *cat, int64_t source_id, int64_t first, int64_t found)
{
    sqlite3_stmt *q;
    int64_t id = 0, have = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, first_job FROM alarms WHERE accepted_job IS NULL AND source_id IS NULLIF(?1,0)", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        id = sqlite3_column_int64(q, 0);
        have = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    if (id && have <= first) return 0;
    if (sqlite3_prepare_v2(cat->db, id ? "UPDATE alarms SET first_job=?2 WHERE id=?4 AND ?1=?1 AND ?3=?3"
                                       : "INSERT INTO alarms(source_id, first_job, found_job) SELECT NULLIF(?1,0), ?2, ?3 WHERE ?4=?4", -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_int64(q, 2, first);
    /* What the jobs before found_job copied was taken in before it was seen. */
    sqlite3_bind_int64(q, 3, found);
    sqlite3_bind_int64(q, 4, id);
    int rc = sqlite3_step(q);
    sqlite3_finalize(q);
    if (!id) bd_ransom_new_change(cat);
    return rc == SQLITE_DONE ? bd_alarms_changed(cat, first) : -1;
}

/* When what changed and was deleted of the files drive media_id holds (0:
 * any drive) is large over them all or over one root: an alarm, which
 * stands until the user accepts the change. */
static bd_status hold_counted(bd_catalog *cat, int64_t media_id)
{
    mass_count mc;
    if (mass_count_get(cat, media_id, 0, &mc) != 0) return bd_fail_db(cat, "remember the files changed at once");
    if (!mc.mass) return BD_OK;
    /* Over every root when the change is large there, else over those where
     * it is. */
    int64_t *roots = calloc(1, sizeof(*roots));
    size_t n = 0;
    int bad = !roots;
    if (!bad && (mass_trips(mc.held, mc.changed) || small_hit(cat, 0, mc.held, mc.changed))) {
        n = 1;
    } else if (!bad) {
        int64_t id, held, changed, gone;
        bd_db_lock(cat);
        const bd_survey *all = bd_survey_get(cat);
        for (int i = 0; all && !bad && bd_survey_mass(all, i, media_id, &id, &held, &changed, &gone); i++) {
            if (!mass_trips(held, changed) && !small_hit(cat, id, held, changed)) continue;
            int64_t *p = realloc(roots, (n + 1) * sizeof(*p));
            if (!p) { bad = 1; break; }
            roots = p;
            roots[n++] = id;
        }
        if (!all) bad = 1;
        bd_db_unlock(cat);
    }
    int own = bad ? 0 : bd_txn_begin(cat);
    for (size_t i = 0; i < n && !bad; i++) {
        int64_t first = mass_first_job(cat, media_id, roots[i]);
        bad = first < 0 || (first && alarm_raise(cat, roots[i], first, cat->jobs_open ? cat->job_top : bd_last_job(cat) + 1) != 0);
    }
    if (bd_txn_end(cat, own, !bad) != 0) bad = 1;
    free(roots);
    return bad ? bd_fail_db(cat, "remember the files changed at once") : BD_OK;
}

bd_status bd_mass_change_hold(bd_catalog *cat)
{
    return hold_counted(cat, 0);
}

/* ---- Files that changed while a backup ran ---------------------------------- */

static int watch_begin(bd_catalog *cat, mass_watch *w)
{
    int64_t id, held, changed, gone;
    int n = 0, over = 0;
    memset(w, 0, sizeof(*w));
    bd_db_lock(cat);
    const bd_survey *all = bd_survey_get(cat);
    while (all && bd_survey_mass(all, n, 0, &id, &held, &changed, &gone)) n++;
    if (all && (w->root = calloc((size_t)n + 1, sizeof(*w->root))) != NULL) {
        watched_root *total = &w->root[w->n++];
        for (int i = 0; bd_survey_mass(all, i, 0, &id, &held, &changed, &gone); i++) {
            watched_root *r = &w->root[w->n++];
            *r = (watched_root){id, held, changed, 0, -1, 0};
            total->held += held;
            total->waits += changed;
        }
        total->files = -1;
        /* So many already that the user was asked, and said yes. */
        for (int i = 0; i < w->n; i++) over |= mass_trips(w->root[i].held, w->root[i].waits);
        for (int i = 0; i < w->n && over; i++) w->root[i].waits = 0;
    }
    bd_db_unlock(cat);
    return w->root ? 0 : -1;
}

/* Those there are, in one root or in all: only once files look encrypted. */
static int64_t files_there(bd_catalog *cat, int64_t source_id)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM nodes n WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND (?1=0 OR n.source_id=?1)", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* As a scan would say of them (mass_trips, small_hit); or, as this backup may be the
 * first there is, so that no drive holds what they were: as many of all files that
 * look encrypted now. */
static int watch_trips(bd_catalog *cat, watched_root *r)
{
    const int64_t changed = r->waits + r->again;
    if (mass_trips(r->held, changed)) return 1;
    if (r->held >= MASS_SMALL_MIN_FILES && r->held < MASS_CHANGE_MIN_FILES && changed * 10 >= r->held * 9 && r->turned * 10 >= changed * 9) return 1;
    if (r->turned < MASS_SMALL_MIN_FILES) return 0;
    if (r->files < 0) r->files = files_there(cat, r->source_id);
    return r->files >= MASS_CHANGE_MIN_FILES ? r->turned * 4 >= r->files : r->turned * 10 >= r->files * 9;
}

/* it was read again, and is something else than its version was_id, which the scan
 * had found: counted, and when that makes many, the alarm that a scan would raise. */
static void watch_read_again(bd_catalog *cat, mass_watch *w, const backup_item *it, int64_t was_id, bd_log_fn log, void *log_ctx)
{
    sqlite3_stmt *q;
    int64_t source_id = 0;
    int held = 0, waited = 0, back = 0, turned = 0, known = 0;
    if (w->raised || sqlite3_prepare_v2(cat->db,
                           "SELECT n.source_id, EXISTS(SELECT 1 FROM versions h JOIN copies c ON c.version_id=h.id WHERE h.node_id=n.id AND c.state='ok'),"
                           " " BD_SQL_TAKEN("o") " IS NULL, " BD_SQL_TAKEN("v") " IS NOT NULL, " TURNED("o", "v") " OR " NOISY("o", "v")
                           " FROM versions v JOIN nodes n ON n.id=v.node_id JOIN versions o ON o.id=?2 WHERE v.id=?1", -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, it->version_id);
    sqlite3_bind_int64(q, 2, was_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        known = 1;
        source_id = sqlite3_column_int64(q, 0);
        held = sqlite3_column_int(q, 1);
        waited = held && sqlite3_column_int(q, 2);
        back = sqlite3_column_int(q, 3);
        turned = sqlite3_column_int(q, 4);
    }
    sqlite3_finalize(q);
    if (!known || back) return; /* put back to what some drive has */
    int at = -1;
    for (int i = 0; i < w->n; i++) {
        watched_root *r = &w->root[i];
        if (i && r->source_id != source_id) continue;
        if (held && (!waited || !r->waits)) r->again++;
        r->turned += turned;
        if (at < 0 && watch_trips(cat, r)) at = i;
    }
    if (at < 0) return;
    /* From the scan on that found the others that count, where there are any, which this
     * backup may have copied by now. */
    int64_t first = w->first_job;
    if (w->root[at].waits && sqlite3_prepare_v2(cat->db, "SELECT MIN(v.first_job) FROM nodes n JOIN versions v ON v.id=n.current_version_id WHERE n.is_dir=0 AND n.deleted=0"
                                                         " AND (?1=0 OR n.source_id=?1) AND " BD_SQL_ACTIVE("n") " AND v.version_no>1 AND COALESCE(" BD_SQL_TAKEN("v") ",?2)>=?2", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, w->root[at].source_id);
        sqlite3_bind_int64(q, 2, w->found_job);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int64(q, 0) > 0 && sqlite3_column_int64(q, 0) < first) first = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (alarm_raise(cat, w->root[at].source_id, first, w->found_job) != 0) return;
    w->raised = 1;
    bd_logf(log, log_ctx, "many files changed while the backup ran, which is what ransomware looks like: no more changed files are copied, only those that are as the scan found them");
}

/* That version came with a change that waits for the user's word. */
static int version_held(bd_catalog *cat, int64_t version_id)
{
    sqlite3_stmt *q;
    int holds = 1;
    if (sqlite3_prepare_v2(cat->db, "SELECT " BD_SQL_HELD("v", "n") " FROM versions v JOIN nodes n ON n.id=v.node_id WHERE v.id=?", -1, &q, NULL) != SQLITE_OK) return holds;
    sqlite3_bind_int64(q, 1, version_id);
    if (sqlite3_step(q) == SQLITE_ROW) holds = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return holds;
}

bd_status bd_mass_change_hold_scan(bd_catalog *cat, int64_t scan_job)
{
    static const char what[] = "count the files that the last backup read again";
    sqlite3_stmt *q;
    int64_t since = 0, first = 0, found = 0;
    if (bd_mass_change_large(cat)) return bd_mass_change_hold(cat);
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MAX(id),0) FROM jobs WHERE kind IN ('scan','bit-rot scan') AND id<?", -1, &q, NULL) != SQLITE_OK) return bd_fail_db(cat, what);
    sqlite3_bind_int64(q, 1, scan_job);
    if (sqlite3_step(q) == SQLITE_ROW) since = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    mass_watch w;
    memset(&w, 0, sizeof(w));
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT n.source_id, COUNT(*), MIN(v.first_job), MIN(" BD_SQL_TAKEN("v") "),"
                           " SUM(EXISTS(SELECT 1 FROM versions o WHERE o.node_id=n.id AND o.version_no=v.version_no-1 AND (" TURNED("o", "v") " OR " NOISY("o", "v") ")))"
                           " FROM jobs j CROSS JOIN versions v ON v.first_job=j.id JOIN nodes n ON n.current_version_id=v.id AND n.id=v.node_id"
                           " WHERE j.kind='backup' AND j.id>?1 AND j.id<?2 AND v.version_no>1 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND " BD_SQL_TAKEN("v") " IS NOT NULL"
                           " AND EXISTS(SELECT 1 FROM versions h JOIN copies c ON c.version_id=h.id WHERE h.node_id=n.id AND h.id<>v.id AND c.state='ok')"
                           " AND NOT EXISTS(SELECT 1 FROM alarms a WHERE a.accepted_job IS NOT NULL AND a.accepted_job>v.first_job) GROUP BY 1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, what);
    sqlite3_bind_int64(q, 1, since);
    sqlite3_bind_int64(q, 2, scan_job);
    int rc, bad = 0;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW && !bad) {
        if (!w.root && watch_begin(cat, &w) != 0) bad = 1;
        for (int i = 0; i < w.n; i++) {
            if (i && w.root[i].source_id != sqlite3_column_int64(q, 0)) continue;
            w.root[i].again += sqlite3_column_int64(q, 1);
            w.root[i].turned += sqlite3_column_int64(q, 4);
        }
        if (!first || sqlite3_column_int64(q, 2) < first) first = sqlite3_column_int64(q, 2);
        if (!found || sqlite3_column_int64(q, 3) < found) found = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) bad = 1;
    int over_all = 0;
    for (int i = 0; i < w.n && !bad && !over_all; i++) {
        if (!w.root[i].again || !watch_trips(cat, &w.root[i])) continue;
        int64_t others = w.root[i].waits ? mass_first_job(cat, 0, w.root[i].source_id) : 0;
        bad = others < 0 || alarm_raise(cat, w.root[i].source_id, others && others < first ? others : first, found) != 0;
        over_all = !i;
    }
    free(w.root);
    return bad ? bd_fail_db(cat, what) : BD_OK;
}

bd_status bd_mass_change_hold_drive(bd_catalog *cat, int64_t media_id)
{
    bd_status s = hold_counted(cat, 0);
    if (s != BD_OK || media_id <= 0) return s;
    /* A drive that holds too few to tell is counted over every drive
     * (bd_backup_preview): that is the hold above. */
    mass_count mc;
    if (mass_count_get(cat, media_id, 0, &mc) != 0) return bd_fail_db(cat, "remember the files changed at once");
    if (mc.held < MASS_CHANGE_MIN_FILES && !mc.mass) return BD_OK;
    return hold_counted(cat, media_id);
}

bd_status bd_mass_change_accept(bd_catalog *cat)
{
    /* What is accepted is on record as a change of many files, so that it can
     * be undone later (bd_list_mass_past), also when nothing had looked for
     * it yet. */
    bd_status found = hold_counted(cat, 0);
    if (found != BD_OK) return found;
    /* The deletions known now are part of it, for every drive (critique
     * 0.26.0, 11): they were found by jobs before this one. */
    int64_t first = 0;
    char sql[256];
    sqlite3_stmt *q;
    int own = bd_txn_begin(cat), ok = 0;
    int64_t job = bd_edit_begin(cat);
    if (own >= 0 && job && sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MIN(first_job),0) FROM alarms WHERE accepted_job IS NULL", -1, &q, NULL) == SQLITE_OK) {
        ok = sqlite3_step(q) == SQLITE_ROW;
        first = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
        if (first) snprintf(sql, sizeof(sql), "UPDATE alarms SET accepted_job=%lld, answered_ms=%lld WHERE accepted_job IS NULL", (long long)job, (long long)bd_now_ms());
        else snprintf(sql, sizeof(sql), "INSERT INTO alarms(first_job, found_job, accepted_job, answered_ms) VALUES(%lld,%lld,%lld,%lld)", (long long)job, (long long)job, (long long)job, (long long)bd_now_ms());
        ok = ok && bd_exec(cat, sql) == 0 && (!first || bd_alarms_changed(cat, first) == 0);
    }
    bd_edit_end(cat);
    return bd_txn_end(cat, own, ok) == 0 ? BD_OK : bd_fail_db(cat, "accept the files changed at once");
}

int64_t bd_media_free_now(bd_catalog *cat, int64_t media_id, int *current)
{
    int64_t total = 0, free_bytes = -1;
    sqlite3_stmt *q;
    if (current) *current = 0;
    char *root = bd_connected_root(cat, media_id);
    bd_store *store = root ? bd_store_open(cat, media_id) : NULL;
    free(root);
    if (bd_test_free_bytes >= 0 && store) {
        free_bytes = bd_test_free_bytes;
        if (current) *current = 1;
    } else if (store && store->ops->space(store, &total, &free_bytes) == 0) {
        if (current) *current = 1;
    } else {
        free_bytes = -1;
        if (sqlite3_prepare_v2(cat->db, "SELECT total_bytes, free_bytes FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, media_id);
            if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_type(q, 1) != SQLITE_NULL) free_bytes = sqlite3_column_int64(q, 1);
            sqlite3_finalize(q);
        }
    }
    bd_store_close(store);
    return free_bytes;
}

/* The room BRODALF's own half-written files take on a plugged-in drive
 * (what bd_media_leftovers counts; 0 on a drive that needs a check, where
 * a backup leaves them). Counted again only when the drive's free room
 * changed, as reading a drive's folders takes a while. */
int64_t bd_leftover_room(bd_catalog *cat, int64_t media_id, int64_t free_bytes)
{
    for (int i = 0; i < (int)(sizeof(cat->left_seen) / sizeof(cat->left_seen[0])); i++)
        if (cat->left_seen[i].media_id == media_id && cat->left_seen[i].free_bytes == free_bytes) return cat->left_seen[i].bytes;
    int64_t n = 0, bytes = 0;
    if (bd_media_needs_check(cat, media_id) != 1) {
        char err[sizeof(cat->err)];
        int fe = cat->fail_errno;
        memcpy(err, cat->err, sizeof(err));
        if (bd_media_leftovers(cat, media_id, &n, &bytes) != BD_OK) bytes = 0;
        memcpy(cat->err, err, sizeof(err)); /* a preview leaves the last error as it was */
        cat->fail_errno = fe;
    }
    int k = cat->left_seen_next++ % (int)(sizeof(cat->left_seen) / sizeof(cat->left_seen[0]));
    cat->left_seen[k].media_id = media_id;
    cat->left_seen[k].free_bytes = free_bytes;
    cat->left_seen[k].bytes = bytes;
    return bytes;
}

bd_status bd_backup_preview(bd_catalog *cat, int64_t media_id, int64_t source_id, bd_backup_preview_info *out)
{
    memset(out, 0, sizeof(*out));
    out->free_bytes = -1;
    sqlite3_stmt *q;
    int64_t left_out = roots_left_out(cat, source_id, "pv_out", NULL, NULL, NULL, NULL);
    if (left_out < 0) return bd_fail_db(cat, "list the backup roots left out");
    out->roots_left_out = left_out;
    int place = 0;
    /* What the backup refuses it for, as bd_backup does (critique 0.23.0,
     * U114). */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT retired_ms IS NOT NULL,"
                           " CASE WHEN " BD_SQL_TEST_FAILED("media.id") " THEN 1 WHEN " BD_SQL_TEST_WAITS("media.id") " THEN 2 ELSE 0 END,"
                           " secondary<>0, drive_wiped(standing), drive_hit(standing), drive_moved(standing)"
                           " FROM media WHERE id=?",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            int test = sqlite3_column_int(q, 1);
            place = sqlite3_column_int(q, 2);
            if (sqlite3_column_int(q, 0)) {
                out->refused_why = "is marked lost or broken";
                out->refused_lost = 1;
            }
            else if (sqlite3_column_int(q, 4)) out->refused_why = "looks hit by ransomware: nothing is written to it until every copy on it was checked";
            /* Not "up to date": what it held is gone. */
            else if (sqlite3_column_int(q, 3)) out->refused_why = "looks wiped (once it is set up again, a backup copies its files to it)";
            else if (sqlite3_column_int(q, 5)) out->refused_why = "has its BRODALF folder in another place (once that is back, it can be backed up to)";
            else if (test == 1) out->refused_why = "failed the drive test: it holds less than it says";
            else if (test == 2) out->refused_why = "holds test data that waits to be read back (drive-test)";
        }
        sqlite3_finalize(q);
    }
    char *root = bd_connected_root(cat, media_id);
    int64_t max_file = bd_drive_file_limit(cat, media_id, root);
    int drive_sealed = bd_media_encrypted(cat, media_id);
    /* Each copy takes whole allocation units there, as the backup counts
     * them (?6, ?7): the room past their bytes is weighed too (critique
     * 0.25.0, 26). */
    int keeps_holes = bd_drive_keeps_holes(root);
    int64_t cluster = bd_test_cluster_bytes > 0 ? bd_test_cluster_bytes
                      : bd_test_free_bytes >= 0 || !root ? 0 : bd_fs_cluster_bytes(root);
    if (cluster < 1) cluster = 1;
    bd_queue_drive takes = {drive_sealed, keeps_holes, max_file, cluster};
    bd_queue_sum sum;
    if (bd_queue_count(cat, media_id, source_id, &takes, &sum) != 0) {
        free(root);
        return bd_fail_db(cat, "work out what the backup would copy");
    }
    out->files_to_copy = sum.files;
    out->bytes_to_copy = sum.bytes;
    out->files_changed = sum.changed;
    out->files_again = sum.again;
    out->files_to_encrypt = sum.to_encrypt;
    out->files_new = sum.files - sum.changed - sum.again - sum.to_encrypt;
    out->files_too_big = sum.big_files;
    out->bytes_too_big = sum.big_bytes;
    out->held_waiting = sum.held;
    int64_t sealed_files = sum.enc_files, sealed_bytes = sum.enc_bytes, big_sealed_files = sum.big_enc_files, big_sealed_bytes = sum.big_enc_bytes;
    int64_t holes = drive_sealed ? 0 : sum.holes, slack = sum.slack, smallest = sum.smallest; /* the least room a file to copy takes there */
    if (smallest > 0) smallest = (smallest + cluster - 1) / cluster * cluster;
    out->holes_bytes = holes;
    if (out->files_too_big) out->too_big_why = BD_WHY_FAT32;
    if (!cat->have_key) out->files_need_passphrase = drive_sealed ? out->files_to_copy : sealed_files;

    /* How much of the drive held, and how much of that changed since. A
     * large share at once is what ransomware encrypting the folders looks
     * like: the user should see the list before backing that up. */
    /* A new or nearly empty drive holds too few to tell: then the same is
     * worked out over every drive, so a first backup to a new drive does
     * not copy encrypted files without a word. */
    mass_count mc, every;
    int have = mass_count_get(cat, media_id, source_id, &mc) == 0, have_every = 0;
    if (have && media_id && mc.held < MASS_CHANGE_MIN_FILES) {
        have_every = mass_count_get(cat, 0, source_id, &every) == 0;
        if (have_every && (every.held >= MASS_CHANGE_MIN_FILES || (every.mass && !mc.mass))) {
            mc = every;
            out->held_everywhere = 1;
        }
    }
    if (have) {
        out->files_held = mc.held;
        out->held_changed = mc.changed;
        out->held_deleted = mc.deleted;
        out->mass_change = mc.mass;
    }
    /* A change found before and not accepted yet holds for every drive,
     * also one that holds none of the files it changed (U162): their new
     * contents would go to it as new files, and then count as backed up.
     * When this drive holds none of them, the counts are over every drive. */
    if (out->held_waiting > 0 && !out->mass_change) {
        out->mass_change = 1;
        if (out->held_changed == 0 && media_id &&
            (have_every || (have_every = mass_count_get(cat, 0, source_id, &every) == 0))) {
            out->files_held = every.held;
            out->held_changed = every.changed;
            out->held_deleted = every.deleted;
            out->held_everywhere = 1;
        }
    }

    if (out->mass_change) { /* met by a backup before a drive had them as they were */
        if (out->held_changed < out->held_waiting) out->held_changed = out->held_waiting;
        if (out->files_held < out->held_changed) out->files_held = out->held_changed;
    }

    if (sqlite3_prepare_v2(cat->db, "SELECT MIN(COALESCE(last_scan_ms,0)), SUM(COALESCE(last_scan_ms,0)=0),"
                                " MIN(NULLIF(last_scan_ms,0)) FROM sources WHERE (?1=0 OR id=?1) AND active<>0"
                                " AND id NOT IN (SELECT source_id FROM temp.pv_out)", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            out->last_scan_ms = sqlite3_column_int64(q, 0);
            out->roots_not_scanned = sqlite3_column_int64(q, 1);
            out->scanned_ms = sqlite3_column_int64(q, 2);
        }
        sqlite3_finalize(q);
    }

    /* Room: read now when plugged in, else what was last seen. */
    int64_t free_bytes = bd_media_free_now(cat, media_id, &out->free_is_current);
    free(root);
    out->free_bytes = free_bytes;
    out->reserve_bytes = bd_test_free_bytes >= 0 ? 0 : bd_media_keep_free(cat, media_id);
    out->reserve_setting = bd_test_free_bytes >= 0 || place ? 0 : bd_reserve_bytes(cat);
    if (out->reserve_setting > out->reserve_bytes) out->reserve_setting = out->reserve_bytes;
    /* Files too big for the file system never fit, whatever the room; the
     * rest is weighed against the room. */
    out->bytes_short = out->bytes_too_big;
    if (free_bytes >= 0) {
        int64_t need = out->bytes_to_copy - out->bytes_too_big;
        /* Sealed copies are a little bigger than the file. */
        if (drive_sealed) need += need / 1024 + (out->files_to_copy - out->files_too_big) * 4096;
        else need += (sealed_bytes - big_sealed_bytes) / 1024 + (sealed_files - big_sealed_files) * 4096;
        need -= holes;
        need += slack;
        /* Half-written files of copies that stopped there (an unplug, a
         * kill) hold room that a backup short of it frees first
         * (room_from_leftovers): counted as free, so the preview, the Back
         * up menu and the drive's card say what the backup will do (fix
         * check 0.24.0, U08). */
        if (need > free_bytes - out->reserve_bytes && out->free_is_current && media_id) {
            int64_t left = bd_leftover_room(cat, media_id, free_bytes);
            if (left > 0) {
                out->leftover_bytes = left;
                free_bytes += left;
                out->free_bytes = free_bytes;
            }
        }
        int64_t room = free_bytes - out->reserve_bytes;
        /* Never more than there is to copy (UX review 2): with no room at
         * all, all of it does not fit. */
        if (room <= 0) {
            out->nothing_fits = out->reserve_bytes > 0;
            room = 0;
        } else if (smallest > room) {
            /* Room past what is kept free, but less than any file takes:
             * a backup copies nothing, as when there is no room at all
             * (critique 0.23.0, U07). */
            out->no_file_fits = 1;
            out->nothing_fits = 1;
            out->room_bytes = room;
        }
        out->bytes_short += need > room ? need - room : 0;
        /* The files alone fit, but with the folders made for them maybe
         * not: weighed file by file (critique 0.25.0, 26). */
        if (need <= room && !out->nothing_fits && out->files_to_copy > out->files_too_big && cluster > 1 &&
            need > room - bd_folders_all(cat) * cluster) {
            bd_backup_fit_info fi;
            if (bd_backup_fit(cat, media_id, out, &fi) == BD_OK && fi.files_fit < out->files_to_copy - out->files_too_big)
                out->bytes_short = out->bytes_to_copy - fi.bytes_fit;
        }
        if (out->bytes_short > out->bytes_to_copy) out->bytes_short = out->bytes_to_copy;
    }
    /* An extra place's limit, as the backup applies it (critique 0.21.0, 1). */
    bd_place_status ps;
    if (sqlite3_prepare_v2(cat->db, "SELECT secondary<>0 AND COALESCE(limit_bytes,0)>0 FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0) && bd_place_status_get(cat, media_id, &ps) == BD_OK) {
            out->limit_bytes = ps.limit_bytes;
            out->files_over_limit = ps.over_limit_files < out->files_to_copy ? ps.over_limit_files : out->files_to_copy;
            out->bytes_over_limit = ps.over_limit_bytes < out->bytes_to_copy ? ps.over_limit_bytes : out->bytes_to_copy;
        }
        sqlite3_finalize(q);
    }
    /* What will not fit, counted file by file as the backup goes, so the
     * preview and the backup give the same numbers (critique 0.23.0, U61). */
    if (out->bytes_short > 0) {
        bd_backup_fit_info fi;
        if (out->nothing_fits) {
            out->files_wont_fit = out->files_to_copy;
            out->bytes_wont_fit = out->bytes_to_copy;
        } else if (bd_backup_fit(cat, media_id, out, &fi) == BD_OK) {
            out->files_wont_fit = out->files_to_copy - fi.files_fit;
            out->bytes_wont_fit = out->bytes_to_copy - fi.bytes_fit;
        }
    }
    return BD_OK;
}

static bd_status fit_walk(bd_catalog *cat, int64_t media_id, int64_t short_of, const bd_backup_preview_info *pv,
                          bd_backup_fit_info *out, bd_wont_fit_fn fn, void *ctx);

bd_status bd_backup_fit(bd_catalog *cat, int64_t media_id, const bd_backup_preview_info *pv, bd_backup_fit_info *out)
{
    return fit_walk(cat, media_id, 0, pv, out, NULL, NULL);
}

bd_status bd_backup_fit_root(bd_catalog *cat, int64_t media_id, int64_t source_id, const bd_backup_preview_info *pv,
                             bd_backup_fit_info *out)
{
    return fit_walk(cat, media_id, source_id, pv, out, NULL, NULL);
}

bd_status bd_backup_wont_fit(bd_catalog *cat, int64_t media_id, const bd_backup_preview_info *pv, bd_wont_fit_fn fn, void *ctx)
{
    if (!pv || pv->files_to_copy <= 0) return BD_OK;
    /* Past an extra place's limit first, as the backup weighs it. */
    if (pv->files_over_limit > 0) {
        bd_place_status ps;
        bd_status s = bd_place_status_each(cat, media_id, &ps, fn, ctx);
        if (s != BD_OK) return s;
    }
    if (pv->bytes_short <= 0) return BD_OK;
    bd_backup_fit_info fi;
    return fit_walk(cat, media_id, 0, pv, &fi, fn, ctx);
}

/* short_of: files short of the goal are counted in this root only (0: in
 * all), though the backup takes every root's files. */
static bd_status fit_walk(bd_catalog *cat, int64_t media_id, int64_t short_of, const bd_backup_preview_info *pv,
                          bd_backup_fit_info *out, bd_wont_fit_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    memset(out, 0, sizeof(*out));
    if (!pv || pv->files_to_copy <= 0) return BD_OK;
    char *root = bd_connected_root(cat, media_id);
    int64_t max_file = bd_drive_file_limit(cat, media_id, root);
    int drive_sealed = bd_media_encrypted(cat, media_id), holes_kept = bd_drive_keeps_holes(root);
    /* Each copy takes whole allocation units there, as the backup counts
     * them (room_taken): weighed by size alone, many small files seem to
     * fit that do not (critique 0.25.0, 26). */
    int64_t cluster = bd_test_cluster_bytes > 0 ? bd_test_cluster_bytes
                      : bd_test_free_bytes >= 0 || !root ? 0 : bd_fs_cluster_bytes(root);
    free(root);
    /* The room past what is kept free; -1 unknown (then only files too
     * big for the file system are left out). */
    int64_t room = pv->free_bytes < 0 ? -1 : pv->free_bytes - pv->reserve_bytes;
    /* No room past what is kept free: the backup copies nothing there, not
     * even an empty file, so none counts as fitting (critique 0.25.0, 9). */
    int none = pv->nothing_fits || (pv->free_bytes >= 0 && room < 0);
    if (room < 0 && pv->free_bytes >= 0) room = 0;
    drive_folders folders;
    folders_begin(cat, &folders, media_id, cluster);
    bd_queue_drive takes = {drive_sealed, holes_kept, max_file, cluster > 0 ? cluster : 1};
    int rc = bd_queue_fit(cat, media_id, short_of, &takes, room, none, folders.unit, out, fn, ctx);
    folders_end(&folders);
    return rc == 0 ? bd_rows_ok(cat, reads, BD_OK) : bd_rows_failed(cat, reads, "work out what fits on the drive");
}

bd_status bd_list_changed_on_media(bd_catalog *cat, int64_t media_id, bd_changed_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    changed_ctx cc = {media_id, 2, 1, NULL, 0};
    char *kinds = changed_kinds(cat, &cc);
    if (!kinds || sqlite3_prepare_v2(cat->db,
                           /* Of the files that can be in the list
                            * alone: those deleted, or changed with no backup
                            * since. */
                           "WITH h AS MATERIALIZED (SELECT n.id AS nid, " HELD_NO("n") " AS vno"
                           "  FROM json_each(?20) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value)"
                           " SELECT n.id, s.name, n.rel_path, hv.version_no, COALESCE(cv.version_no, hv.version_no),"
                           " hv.size, COALESCE(cv.size, hv.size), COALESCE(cv.first_seen_ms, 0), n.deleted<>0, hv.id, CASE WHEN n.deleted<>0 THEN COALESCE(" BD_SQL_JOB_MS("n.since") ",0) ELSE 0 END"
                           " FROM h JOIN nodes n ON n.id=h.nid JOIN sources s ON s.id=n.source_id"
                           " JOIN versions hv ON hv.node_id=h.nid AND hv.version_no=h.vno"
                           " LEFT JOIN versions cv ON cv.id=n.current_version_id"
                           " WHERE n.is_dir=0 AND ((n.deleted=0 AND hv.id IS NOT cv.id AND NOT " CURRENT_BACKED_UP("n") ")"
                           "  OR " GONE_COUNTS("n", "?1") " OR " DELETED_IN_HELD_CHANGE("n") ")"
                           " AND " BD_SQL_ACTIVE("n")
                           " ORDER BY s.name, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK) {
        free(kinds);
        return bd_fail_db(cat, "list changed files");
    }
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_text(q, 20, kinds, -1, SQLITE_STATIC);
    while (bd_row(cat, q)) {
        bd_changed_info c;
        memset(&c, 0, sizeof(c));
        c.node_id = sqlite3_column_int64(q, 0);
        c.source_name = (const char *)sqlite3_column_text(q, 1);
        c.rel_path = (const char *)sqlite3_column_text(q, 2);
        c.version_on_drive = sqlite3_column_int64(q, 3);
        c.version_now = sqlite3_column_int64(q, 4);
        c.size_on_drive = sqlite3_column_int64(q, 5);
        c.size_now = sqlite3_column_int64(q, 6);
        c.changed_ms = sqlite3_column_int64(q, 7);
        c.deleted = sqlite3_column_int(q, 8);
        c.version_id_on_drive = sqlite3_column_int64(q, 9);
        c.gone_ms = c.deleted ? sqlite3_column_int64(q, 10) : 0;
        /* Deleted when a scan found it gone, not when its last version was
         * first seen (critique 0.26.0, 85). */
        if (c.deleted) c.changed_ms = c.gone_ms;
        if (fn(ctx, &c) != 0) break;
    }
    sqlite3_finalize(q);
    free(kinds);
    return bd_rows_ok(cat, reads, BD_OK);
}

static int one_is_enough(void *ctx, const bd_changed_info *c)
{
    (void)c;
    *(int *)ctx = 1;
    return 1;
}

int bd_mass_change_met(bd_catalog *cat)
{
    int64_t held = 0, changed = 0;
    int mass = 0, any = 0;
    return bd_mass_change(cat, &held, &changed, NULL, &mass) == BD_OK && mass && bd_list_changed_on_media(cat, 0, one_is_enough, &any) == BD_OK && !any;
}

int64_t bd_mass_change_since(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t first = mass_first_job(cat, media_id, 0), ms = 0;
    if (first <= 0 || sqlite3_prepare_v2(cat->db, "SELECT " BD_SQL_JOB_MS("?1"), -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, first);
    if (sqlite3_step(q) == SQLITE_ROW) ms = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return ms;
}

/* ---- The Next backup list ------------------------------------------------ */

#define PENDING_SELECT                                                                                  \
    "SELECT n.id AS id, n.source_id AS sid, s.name AS sname, n.rel_path AS rel, n.size AS size, n.mtime_ns AS mt," \
    " " BD_SQL_FACT("n", BD_FACT_COPIES) " AS cp, NOT " BD_SQL_FACT_ON("n", BD_FACT_ANY_ON, "?1") " AS is_new," \
    " " BD_SQL_MARKED("stars", "n") " AS st, " BD_SQL_MARKED("encrypt_paths", "n") " AS en"             \
    TODO_FROM " JOIN sources s ON s.id=n.source_id"

/* The files no scan read as they are now, in the roots backed up: never
 * read, or changed since (nodes.unread). A never-read file with no reason
 * was found by a scan stopped before it, or by an earlier BRODALF. */
int64_t bd_files_unread(bd_catalog *cat, bd_pending_fn fn, void *ctx)
{
    return bd_files_unread_root(cat, 0, fn, ctx);
}

static int unread_want(void *ctx, const bd_facts *t, const bd_held *h)
{
    int64_t source_id = *(const int64_t *)ctx;
    (void)t;
    return h->active && !h->f.deleted && (!h->f.current || h->f.unread || h->f.online == 2) && (!source_id || h->source_id == source_id);
}

int64_t bd_files_unread_root(bd_catalog *cat, int64_t source_id, bd_pending_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    bd_facts *t = bd_facts_get(cat);
    int64_t known = t ? bd_kinds_files(t, unread_want, &source_id, NULL) : -1;
    char *kinds = known > 0 ? bd_kinds_json(t, unread_want, &source_id) : NULL;
    bd_facts_done(cat, t);
    if (known <= 0) return known; /* nearly always none */
    if (!kinds || sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, n.source_id, s.name, n.rel_path, CASE WHEN n.unread<>0 THEN COALESCE(n.unread_size,0) ELSE 0 END,"
                           " n.current_version_id IS NOT NULL, CASE WHEN n.cloud<>0 THEN ?2 WHEN n.unread<>0 THEN n.unread ELSE ?3 END,"
                           " CASE WHEN n.unread<>0 THEN COALESCE(n.unread_ms,0) ELSE 0 END"
                           " FROM json_each(?1) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value JOIN sources s ON s.id=n.source_id"
                           " ORDER BY s.name, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK) {
        free(kinds);
        return -1;
    }
    sqlite3_bind_text(q, 1, kinds, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 2, BD_UNREAD_CLOUD);
    sqlite3_bind_int(q, 3, BD_UNREAD_NOT_YET);
    int64_t count = 0;
    int stop = 0;
    while (bd_row(cat, q)) {
        count++;
        if (!fn || stop) continue;
        bd_pending_info info;
        memset(&info, 0, sizeof(info));
        info.node_id = sqlite3_column_int64(q, 0);
        info.source_id = sqlite3_column_int64(q, 1);
        info.source_name = (const char *)sqlite3_column_text(q, 2);
        info.rel_path = (const char *)sqlite3_column_text(q, 3);
        info.size = sqlite3_column_int64(q, 4);
        info.changed_unread = sqlite3_column_int(q, 5);
        info.unread = (bd_unread_why)sqlite3_column_int(q, 6);
        info.unread_ms = sqlite3_column_int64(q, 7);
        if (fn(ctx, &info)) stop = 1;
    }
    int done = sqlite3_finalize(q) == SQLITE_OK && cat->reads_failed == reads;
    free(kinds);
    return done ? count : -1;
}

int64_t bd_folders_unread(bd_catalog *cat, int64_t source_id, bd_folder_unread_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT f.source_id, s.name, f.rel_path, f.found_ms FROM (SELECT source_id, rel_path, unread_ms AS found_ms FROM nodes"
                           "  INDEXED BY nodes_unread WHERE is_dir=1 AND unread<>0 AND deleted=0"
                           "  UNION ALL SELECT id, '', unlisted_ms FROM sources WHERE unlisted_ms IS NOT NULL) f JOIN sources s ON s.id=f.source_id"
                           " WHERE s.active<>0 AND (?1=0 OR f.source_id=?1) ORDER BY s.name, f.rel_path",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(q, 1, source_id);
    int64_t count = 0;
    int stop = 0;
    while (bd_row(cat, q)) {
        count++;
        if (!fn || stop) continue;
        bd_folder_unread f = {sqlite3_column_int64(q, 0), (const char *)sqlite3_column_text(q, 1),
                              (const char *)sqlite3_column_text(q, 2), sqlite3_column_int64(q, 3)};
        if (fn(ctx, &f)) stop = 1;
    }
    sqlite3_finalize(q);
    return cat->reads_failed == reads ? count : -1;
}

static int unseen_file(void *ctx, const bd_pending_info *p)
{
    bd_unseen *u = ctx;
    if (p->unread == BD_UNREAD_NOT_YET) u->files_not_yet++;
    else if (p->unread == BD_UNREAD_CLOUD) u->files_cloud++;
    else u->files_unreadable++;
    return 0;
}

static int unseen_root(void *ctx, const bd_root_left_out *r)
{
    bd_unseen *u = ctx;
    if (r->why == BD_ROOT_NOT_FOUND) u->roots_not_found++;
    else if (r->why == BD_ROOT_HELD || r->why == BD_ROOT_SKIP_AWAY || r->why == BD_ROOT_OTHER_DISK) u->roots_held++;
    else if (r->why == BD_ROOT_NOT_SCANNED) u->roots_to_scan++;
    return 0;
}

bd_status bd_unseen_get(bd_catalog *cat, int64_t source_id, bd_unseen *out)
{
    memset(out, 0, sizeof(*out));
    int64_t files = bd_files_unread_root(cat, source_id, unseen_file, out), folders = bd_folders_unread(cat, source_id, NULL, NULL);
    bd_behind behind;
    if (files < 0 || folders < 0 || bd_behind_get(cat, source_id, &behind) != BD_OK)
        return bd_fail_db(cat, "list what the scans could not read");
    out->files_older_here = behind.older;
    out->files_missing_here = behind.missing;
    out->folders = folders;
    bd_status s = bd_list_roots_left_out(cat, source_id, unseen_root, out, NULL);
    if (s != BD_OK) return s;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM sources WHERE active<>0 AND COALESCE(last_scan_ms,0)=0 AND (?1=0 OR id=?1)", -1,
                           &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "count backup roots not scanned yet");
    sqlite3_bind_int64(q, 1, source_id);
    if (sqlite3_step(q) == SQLITE_ROW) out->roots_not_scanned = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return BD_OK;
}

bd_status bd_list_pending(bd_catalog *cat, int64_t media_id, int limit, bd_pending_fn fn, void *ctx, int64_t *total)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    if (limit <= 0) limit = 5000;
    bd_target target;
    if (bd_target_get(cat, &target) != BD_OK) return BD_ERR_DB;
    int64_t max_file = -1;
    int drive_sealed = 0;
    if (media_id > 0) {
        char *root = bd_connected_root(cat, media_id);
        max_file = bd_drive_file_limit(cat, media_id, root);
        free(root);
        drive_sealed = bd_media_encrypted(cat, media_id);
    }
    /* Without a drive, only the files short of the copies wanted can be.
     * What the kinds say is so while the first step reads all of it, under
     * the database's lock. */
    int64_t known = -1, rows = 0;
    /* The rows first: when they are all there are, they are the count. */
    for (int pass = 1; pass >= 0; pass--) {
        if (pass == 0 && !total) continue;
        if (pass == 1 && !fn) continue;
        if (pass == 0 && fn && (known >= 0 || (rows >= 0 && rows < limit && cat->reads_failed == reads))) {
            *total = known >= 0 ? known : rows;
            continue;
        }
        sqlite3_stmt *q = NULL;
        bd_db_lock(cat);
        char *kinds = todo_kinds(cat, &media_id, media_id > 0, 0, media_id > 0 ? 0 : target.copies, &known);
        if (kinds && pass == 0 && known >= 0) {
            *total = known;
            bd_db_unlock(cat);
            free(kinds);
            continue;
        }
        char *sql = pass == 0 ? bd_sprintf("SELECT COUNT(*)" TODO_FROM " WHERE" TODO_WHERE)
                              : bd_sprintf(PENDING_SELECT " WHERE%s ORDER BY sname COLLATE NOCASE, rel COLLATE NOCASE LIMIT ?6",
                                           known < 0 ? TODO_WHERE : " ?1=?1");
        int rc = !kinds || !sql ? SQLITE_ERROR : sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL);
        free(sql);
        if (rc != SQLITE_OK) {
            bd_db_unlock(cat);
            free(kinds);
            return bd_rows_failed(cat, reads, "list the files the next backup copies");
        }
        sqlite3_bind_text(q, 20, kinds, -1, SQLITE_TRANSIENT);
        free(kinds);
        sqlite3_bind_int64(q, 1, media_id > 0 ? media_id : 0);
        if (pass) sqlite3_bind_int(q, 6, limit);
        int more = bd_row(cat, q);
        bd_db_unlock(cat);
        if (pass == 0) {
            *total = more ? sqlite3_column_int64(q, 0) : 0;
            sqlite3_finalize(q);
            continue;
        }
        for (; more; more = bd_row(cat, q)) {
            bd_pending_info p;
            memset(&p, 0, sizeof(p));
            p.node_id = sqlite3_column_int64(q, 0);
            p.source_id = sqlite3_column_int64(q, 1);
            p.source_name = (const char *)sqlite3_column_text(q, 2);
            p.rel_path = (const char *)sqlite3_column_text(q, 3);
            p.size = sqlite3_column_int64(q, 4);
            p.mtime_ns = sqlite3_column_int64(q, 5);
            p.copies = p.places = sqlite3_column_int(q, 6); /* each disk is a place */
            p.is_new = media_id > 0 ? sqlite3_column_int(q, 7) : 0;
            p.starred = sqlite3_column_int(q, 8);
            p.encrypt = sqlite3_column_int(q, 9);
            p.backed_up = p.copies >= target.copies && p.places >= target.places;
            p.too_big = max_file >= 0 && p.size + (drive_sealed || p.encrypt ? p.size / 1024 + 4096 : 0) > max_file;
            if (fn(ctx, &p)) { rows = -1; break; }
            rows++;
        }
        sqlite3_finalize(q);
    }
    return bd_rows_ok(cat, reads, BD_OK);
}

bd_status bd_restore(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                     bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    return bd_restore_ex(cat, source_id, rel_prefix, dest_root, NULL, stats, log, log_ctx);
}

/* SQL: the drives with a good copy of the contents of version ?1, its own
 * copies and those of files alike. One row a drive for the files alike
 * (temp.same_on): with a look at each of them, 6,000 empty files took a
 * restore 36 s before its first file, and twice as many four times that. */
#define DRIVES_WITH_SQL                                                                                 \
    "SELECT c.media_id AS media_id, c.encrypted AS sealed FROM copies c WHERE c.version_id=?1 AND c.state='ok'"       \
    " UNION ALL SELECT so.media_id, so.sealed FROM versions me JOIN temp.same_on so ON so.hash=me.hash AND so.size=me.size" \
    " WHERE me.id=?1"

/* temp.same_contents: the versions with a good copy whose contents another
 * version has too, by their contents;
 * temp.same_on: the drives those copies are on, once for each contents;
 * temp.same_now: the versions without one to restore from whose contents
 * have one (BD_SQL_RESTORABLE). For one restore or plan: same_now_clear
 * when it ends, as what it says holds only for the copies and the drives
 * plugged in then. 0, or -1 when it cannot be made. */
typedef struct { uint64_t key; int64_t id; } same_key;

static int cmp_same_key(const void *a, const void *b)
{
    const same_key *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->id < y->id ? -1 : x->id > y->id;
}

/* The versions whose contents another version may have too: only those are
 * of use here, and on most PCs they are few among very many. By the first
 * 16 digits of the checksum; what is not the same after all does no harm. */
static int same_twice(bd_catalog *cat, int64_t **ids, size_t *n, size_t *all)
{
    sqlite3_stmt *q;
    same_key *v = NULL;
    size_t have = 0, cap = 0, out = 0;
    *ids = NULL;
    *n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, hash, size FROM versions", -1, &q, NULL) != SQLITE_OK) return -1;
    while (bd_row(cat, q)) {
        const unsigned char *h = sqlite3_column_text(q, 1);
        if (!h) continue;
        if (have == cap) {
            size_t c = cap ? cap * 2 : 1024;
            same_key *p = realloc(v, c * sizeof(*p));
            if (!p) { sqlite3_finalize(q); free(v); return -1; }
            v = p;
            cap = c;
        }
        uint64_t k = (uint64_t)sqlite3_column_int64(q, 2) * 1099511628211u;
        for (int i = 0; i < 16 && h[i]; i++) k = (k ^ k >> 32 ^ h[i]) * 1099511628211u;
        v[have].key = k;
        v[have++].id = sqlite3_column_int64(q, 0);
    }
    if (sqlite3_finalize(q) != SQLITE_OK) { free(v); return -1; }
    if (have) qsort(v, have, sizeof(*v), cmp_same_key);
    int64_t *r = malloc((have ? have : 1) * sizeof(*r));
    if (!r) { free(v); return -1; }
    for (size_t i = 0; i < have; i++)
        if ((i && v[i - 1].key == v[i].key) || (i + 1 < have && v[i + 1].key == v[i].key)) r[out++] = v[i].id;
    free(v);
    *ids = r;
    *n = out;
    *all = have;
    return 0;
}

static int same_now_fill(bd_catalog *cat)
{
    if (bd_exec(cat, "DELETE FROM temp.same_now; DELETE FROM temp.same_contents; DELETE FROM temp.same_on") != 0) return -1;
    /* Of one version, or, where many are of use, of all at once. */
    static const char *const fill[] = {
        "INSERT INTO temp.same_contents SELECT v.hash, v.size, v.id FROM versions v"
        " WHERE EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.state='ok')",
        "INSERT INTO temp.same_now SELECT v.id FROM versions v WHERE NOT " BD_SQL_RESTORABLE_OWN("v.id")
        " AND EXISTS(SELECT 1 FROM temp.same_on so WHERE so.hash=v.hash AND so.size=v.size AND (" BD_SQL_USABLE("so")
        " OR EXISTS(SELECT 1 FROM temp.connected rk WHERE rk.media_id=so.media_id)))"};
    int64_t *ids;
    size_t n, all;
    if (same_twice(cat, &ids, &n, &all) != 0) return -1;
    int rc = 0, whole = n > all / 4;
    if (whole) n = 1;
    for (int k = 0; k < 2 && rc == 0; k++) {
        sqlite3_stmt *q = NULL;
        char *sql = bd_sprintf("%s%s", fill[k], whole ? "" : " AND v.id=?1");
        if (!sql || sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) rc = -1;
        free(sql);
        for (size_t i = 0; i < n && rc == 0; i++) {
            sqlite3_bind_int64(q, 1, ids[i]);
            if (sqlite3_step(q) != SQLITE_DONE) rc = -1;
            sqlite3_reset(q);
        }
        sqlite3_finalize(q);
        if (k == 0 && rc == 0)
            rc = bd_exec(cat, "INSERT INTO temp.same_on SELECT sc.hash, sc.size, c.media_id, MIN(c.encrypted) FROM temp.same_contents sc"
                              " JOIN copies c ON c.version_id=sc.version_id AND c.state='ok' GROUP BY sc.hash, sc.size, c.media_id");
    }
    free(ids);
    return rc;
}

/* What RESTORE_WHERE and the like are asked of: ts, how the file was at the
 * date asked for (?7), NULL when it is as it was then. */
#define RESTORE_FROM "nodes n LEFT JOIN temp.then_state ts ON ?7>0 AND ts.node_id=n.id"
/* ... of the files and folders picked alone (restore_pick, ?9; those after
 * ?3), found through an index: a restore of one file out of 200,000 does not
 * go through the others. ?2 is then ''. */
#define RESTORE_FROM_PICK                                                                                   \
    "(SELECT node_id FROM temp.restore_pick WHERE who=?9 AND node_id>?3) rp CROSS JOIN nodes n ON n.id=rp.node_id" \
    " LEFT JOIN temp.then_state ts ON 0"

/* What a restore and its plan go by in TEMP tables: same_now_fill's, and
 * how the files were (restore_burst, restore_back, then_state), which depend on what is
 * asked for. The window plans one restore, or shows a file or a list, while
 * another runs on a thread of its own: the contents alike are made for the
 * first of them and go with the last, and one that needs the other two
 * otherwise than the restore that runs has the database for itself until it
 * puts them back. Each on its own used to empty them under the one running,
 * whose files then had no copy anywhere, or came back as another version. */
typedef struct { int held, alike, runs, lent; int64_t who; /* temp.restore_pick, 0: of everything, or by ?2 */ } restore_tables;

static void same_now_clear(bd_catalog *cat);

static int restore_bursts_fill(bd_catalog *cat, const bd_restore_opts *opts);
static int restore_back_fill(bd_catalog *cat, const bd_restore_opts *opts);
static int then_fill(bd_catalog *cat, const bd_restore_opts *opts);
static int restore_mode(const bd_restore_opts *opts);
static int restore_asks(const bd_restore_opts *opts);
static int64_t restore_before(const bd_restore_opts *opts);

int bd_same_hold(bd_catalog *cat)
{
    bd_db_lock(cat);
    int rc = cat->same_holds ? 0 : same_now_fill(cat);
    cat->same_holds++;
    bd_db_unlock(cat);
    return rc;
}

void bd_same_let_go(bd_catalog *cat)
{
    bd_db_lock(cat);
    if (!--cat->same_holds) same_now_clear(cat);
    bd_db_unlock(cat);
}

/* How the files are to be looked at depends on more than the files as they
 * are now. */
static int restore_special(const bd_restore_opts *opts) { return restore_mode(opts) == 3 || restore_mode(opts) >= 5 || restore_before(opts) > 0; }

static int special_fill(bd_catalog *cat, const bd_restore_opts *opts)
{
    return restore_back_fill(cat, opts) != 0 || restore_bursts_fill(cat, opts) != 0 || then_fill(cat, opts) != 0 ? -1 : 0;
}

/* runs: the restore itself (1), its plan or a list (0), or a list that asks
 * for the contents alike only once it has something to list (-1,
 * restore_tables_alike). 0, or -1; let go of by restore_tables_end either
 * way, on the same thread. */
static int restore_tables_begin(bd_catalog *cat, restore_tables *t, const bd_restore_opts *opts, int runs)
{
    static const bd_restore_opts plain;
    memset(t, 0, sizeof(*t));
    if (!opts) opts = &plain;
    int rc = runs < 0 ? 0 : bd_same_hold(cat);
    t->held = 1;
    t->alike = runs >= 0;
    runs = runs > 0;
    bd_db_lock(cat);
    int other = !runs && cat->restoring && (restore_special(opts) || restore_special(&cat->restore_opts));
    if (runs && !cat->restoring) {
        cat->restoring = t->runs = 1;
        cat->restore_opts = *opts;
    }
    if (rc == 0 && (runs || other || !cat->restoring) && special_fill(cat, opts) != 0) rc = -1;
    if (other) t->lent = 1; /* the lock is kept */
    else bd_db_unlock(cat);
    return rc;
}

static int restore_tables_alike(bd_catalog *cat, restore_tables *t)
{
    t->alike = 1;
    return bd_same_hold(cat);
}

/* What is restored is not everything, but prefix, or what opts picks: noted
 * in temp.restore_pick. The prefix to go by in RESTORE_WHERE then: '' with
 * them noted. NULL when it fails. */
static const char *restore_tables_pick(bd_catalog *cat, restore_tables *t, int64_t source_id, const char *prefix, const bd_restore_opts *opts)
{
    if (restore_before(opts)) return prefix; /* by the names of then */
    int n = opts && opts->picks ? opts->n_picks : *prefix ? 1 : 0, ok = 1;
    if (!n) return prefix;
    for (int i = 0; opts && opts->picks && i < n; i++)
        if (!opts->picks[i][0]) return ""; /* the whole root */
    static const char *const add[] = {
        "INSERT OR IGNORE INTO temp.restore_pick SELECT ?3, id FROM nodes WHERE source_id IN (SELECT id FROM sources WHERE ?1=0 OR id=?1) AND rel_path=?2",
        "INSERT OR IGNORE INTO temp.restore_pick SELECT ?3, id FROM nodes WHERE source_id IN (SELECT id FROM sources WHERE ?1=0 OR id=?1)"
        " AND rel_path>?2||'/' AND rel_path<?2||'0'"};
    bd_db_lock(cat);
    t->who = ++cat->restore_whos;
    bd_db_unlock(cat);
    for (int k = 0; k < 2 && ok; k++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, add[k], -1, &q, NULL) != SQLITE_OK) return NULL;
        for (int i = 0; i < n && ok; i++) {
            char *p = bd_strdup(opts && opts->picks ? opts->picks[i] : prefix);
            for (char *c = p; c && *c; c++) if (*c == '\\') *c = '/';
            for (size_t len = p ? strlen(p) : 0; len > 0 && p[len - 1] == '/'; len--) p[len - 1] = '\0';
            sqlite3_bind_int64(q, 1, source_id);
            sqlite3_bind_text(q, 2, p, -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 3, t->who);
            ok = p && sqlite3_step(q) == SQLITE_DONE;
            sqlite3_reset(q);
            free(p);
        }
        sqlite3_finalize(q);
    }
    return ok ? "" : NULL;
}

/* select ... FROM the files of the restore ... rest: made over all of them or
 * those picked, whose number is bound (?9). 0, or -1. */
static int restore_prepare(bd_catalog *cat, const restore_tables *t, const char *select, const char *rest, sqlite3_stmt **q)
{
    char *sql = bd_sprintf("%s%s%s", select, t->who ? RESTORE_FROM_PICK : RESTORE_FROM, rest);
    int rc = sql && sqlite3_prepare_v2(cat->db, sql, -1, q, NULL) == SQLITE_OK ? 0 : -1;
    free(sql);
    if (rc == 0 && t->who) sqlite3_bind_int64(*q, 9, t->who);
    return rc;
}

static void restore_tables_end(bd_catalog *cat, restore_tables *t)
{
    if (!t->held) return;
    if (t->lent) {
        special_fill(cat, &cat->restore_opts);
        bd_db_unlock(cat);
    }
    if (t->runs) cat->restoring = 0;
    if (t->who) {
        char del[80];
        snprintf(del, sizeof(del), "DELETE FROM temp.restore_pick WHERE who=%lld", (long long)t->who);
        bd_exec(cat, del);
    }
    if (t->alike) bd_same_let_go(cat);
    memset(t, 0, sizeof(*t));
}

static void same_now_clear(bd_catalog *cat)
{
    cat->same_key = 0;
    bd_exec(cat, "DELETE FROM temp.same_now; DELETE FROM temp.same_contents; DELETE FROM temp.same_on");
}

/* 1 when ?1 gives a row for id. */
static int one_row(bd_catalog *cat, const char *sql, int64_t id)
{
    sqlite3_stmt *q;
    int yes = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, id);
    yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

/* temp.same_shown: what same_now_fill says, for the views, kept until
 * something changes. 1 when it holds any, 0 when none, -1 when it fails.
 * It is beside temp.same_now, as left there it would change what every view
 * asked for next takes as the version to restore. */
static int same_shown(bd_catalog *cat)
{
    int64_t key = bd_memo_key(cat);
    if (key >= 0 && cat->same_key == key + 1) return cat->same_any;
    bd_db_lock(cat);
    int64_t began = bd_own_begin(cat);
    int filled = cat->same_holds ? 0 : same_now_fill(cat); /* a restore has them made */
    if (bd_exec(cat, "DELETE FROM temp.same_shown; DELETE FROM temp.same_told; INSERT INTO temp.same_shown SELECT version_id FROM temp.same_now") != 0 ||
        (!cat->same_holds && bd_exec(cat, "DELETE FROM temp.same_now") != 0)) filled = -1;
    int any = cat->same_any = one_row(cat, "SELECT 1 FROM temp.same_shown WHERE ?1 LIMIT 1", 1);
    bd_own_end(cat, began);
    if (filled == 0) cat->same_key = bd_memo_key(cat) + 1;
    cat->same_asked = 0;
    bd_db_unlock(cat);
    return filled ? -1 : any;
}

/* Asked about more files than this since something changed: a list. */
enum { SAME_ASKED_MANY = 20 };

int64_t bd_restore_version_of(bd_catalog *cat, int64_t node_id)
{
    sqlite3_stmt *q;
    int64_t vid = 0;
    /* As the restore takes it: from another file's copy too, where the
     * version it has now has none of its own. */
    int borrow = !one_row(cat, "SELECT 1 FROM nodes n WHERE n.id=?1 AND " BD_SQL_RESTORABLE_OWN("n.current_version_id"), node_id) &&
                 same_shown(cat) > 0;
    bd_db_lock(cat);
    if (cat->same_holds) borrow = 0; /* they are in there */
    int64_t began = borrow ? bd_own_begin(cat) : 0;
    if (borrow && sqlite3_prepare_v2(cat->db, "INSERT INTO temp.same_now SELECT v.id FROM versions v JOIN temp.same_shown sn ON sn.version_id=v.id"
                                              " WHERE v.node_id=?1", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        sqlite3_step(q);
        sqlite3_finalize(q);
    }
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.id FROM nodes n JOIN versions v ON v.id=" BD_SQL_RESTORE_VERSION("n") " WHERE n.id=? AND " BD_SQL_RESTORABLE("v.id"),
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        if (sqlite3_step(q) == SQLITE_ROW) vid = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    if (borrow) {
        bd_exec(cat, "DELETE FROM temp.same_now");
        bd_own_end(cat, began);
    }
    bd_db_unlock(cat);
    return vid;
}

/* The first file with the contents of each file of temp.same_shown (or of
 * version ?1 alone) that drives hold, and those drives, into temp.same_told:
 * found once for all files alike. */
static void same_tell(bd_catalog *cat, int64_t version_id)
{
    char *sql = bd_sprintf(
        "INSERT OR IGNORE INTO temp.same_told(hash, size, path, drives)"
        " WITH want AS MATERIALIZED (SELECT DISTINCT me.hash, me.size FROM %s),"
        /* A bare column goes with the least node: the first such file. */
        "  first AS MATERIALIZED (SELECT w.hash, w.size, MIN(v.node_id) AS node_id, v.id AS version_id FROM want w JOIN temp.same_contents sc"
        "   ON sc.hash=w.hash AND sc.size=w.size JOIN versions v ON v.id=sc.version_id WHERE " BD_SQL_RESTORABLE_OWN("v.id") " GROUP BY w.hash, w.size)"
        " SELECT f.hash, f.size, s.name||'/'||o.rel_path, (SELECT group_concat(label, ', ') FROM (SELECT m.label AS label FROM copies c"
        "   JOIN media m ON m.id=c.media_id WHERE c.version_id=f.version_id AND c.state='ok' AND (" BD_SQL_USABLE("c")
        "   OR EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)) ORDER BY m.label))"
        " FROM first f JOIN nodes o ON o.id=f.node_id JOIN sources s ON s.id=o.source_id",
        version_id ? "versions me WHERE me.id=?1" : "temp.same_shown sn CROSS JOIN versions me ON me.id=sn.version_id");
    sqlite3_stmt *q;
    if (sql && sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK) {
        int64_t began = bd_own_begin(cat);
        if (version_id) sqlite3_bind_int64(q, 1, version_id);
        sqlite3_step(q);
        sqlite3_finalize(q);
        bd_own_end(cat, began);
    }
    free(sql);
}

int bd_same_contents(bd_catalog *cat, int64_t node_id, char *path, size_t path_len, char *drives, size_t drives_len)
{
    path[0] = drives[0] = '\0';
    sqlite3_stmt *q;
    int found = 0;
    int64_t key = bd_memo_key(cat);
    if (key < 0 || cat->same_key != key + 1) {
        /* One that has a copy of its own needs no other's; and is there one? */
        bd_facts *t = bd_facts_get(cat);
        int borrows = t && bd_borrows(t, node_id);
        bd_facts_done(cat, t);
        if (!borrows) return 0;
    }
    bd_db_lock(cat);
    if (same_shown(cat) > 0 &&
        sqlite3_prepare_v2(cat->db, "SELECT sn.version_id, st.path, st.drives FROM nodes n JOIN temp.same_shown sn ON sn.version_id=n.current_version_id"
                                    " JOIN versions me ON me.id=sn.version_id LEFT JOIN temp.same_told st ON st.hash=me.hash AND st.size=me.size WHERE n.id=?1",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, node_id);
        for (int i = 0; i < 2 && !found && bd_row(cat, q); i++) {
            const char *p = (const char *)sqlite3_column_text(q, 1), *d = (const char *)sqlite3_column_text(q, 2);
            if (p) {
                snprintf(path, path_len, "%s", p);
                snprintf(drives, drives_len, "%s", d ? d : "");
                found = 1;
            } else if (!i) {
                int64_t version = sqlite3_column_int64(q, 0);
                sqlite3_reset(q);
                /* Asked of a few, one by one; of a list, all at once. */
                same_tell(cat, ++cat->same_asked < SAME_ASKED_MANY ? version : 0);
            }
        }
        sqlite3_finalize(q);
    }
    bd_db_unlock(cat);
    return found;
}

/* SQL, over RESTORE_FROM: a skip rule leaves node n out, or with ?7
 * (before_ms) did then. BRODALF keeps it with its copies, as it was when the
 * rule began; it was not deleted from its folder. */
#define LEFT_OUT_OF_BACKUPS "(CASE WHEN ?7<=0 OR ts.node_id IS NULL THEN n.left_out ELSE ts.state&" BD_STR(BD_PAST_LEFT_OUT) " END)<>0"

/* The files a restore brings back (?4, restore_asks): 0 the latest
 * backed-up state of every file of the folders, those a skip rule leaves out
 * now included; 1 only the files not backed up there any more, deleted or
 * left out, each as it was when last seen; 2 both. +RESTORE_NO_LEFT_OUT:
 * without those left out. */
/* A deleted file is one of them also when no drive holds a good copy of it:
 * it may come back from another file's copy with the same contents, and one
 * that cannot come back is counted and named, as the lists of deleted files
 * have it. Not one a skip rule leaves out (nobody waits for a copy of it), nor
 * a folder. */
/* 2 (with_deleted): but for what an attack left and somebody cleared away, unless it is asked for by its own name.
 * 3 (changed_only): only the files a mass change counts, changed (their
 * contents now never backed up) or deleted and not yet seen, those deleted
 * before it too (GONE_COMES_BACK). ?7 (before_ms > 0): every file and
 * folder there after the job of that date (then_fill), one never backed up
 * included; ?4 is looked at only when it is 3. 4 (behind_only): files that are behind
 * here, when a drive plugged in has the version that a restore brings: the
 * last one, or where no drive has that, the last one that a drive has. 5
 * (before_change): as 0, but the files that a change of many hit as they were
 * before it, those that went with it too, and none that came with it; 6
 * (changed_only and before_ms): of these, only the files that it hit. Which they
 * are is in temp.restore_back. 7 (not_sure): of the files that 5 gives as before though it cannot be
 * told whether the change hit them, the newest version that came with it. */
#define CLEARED_JUNK(n) "(" n ".deleted<>0 AND " n ".deleted_ack=2 AND " n ".rel_path<>?2)"
#define RESTORE_WHERE                                                                                       \
    " (CASE WHEN ?7>0 THEN " THEN_THERE                                                                    \
    "  WHEN ?4=3 THEN n.is_dir=0 AND (" GONE_COMES_BACK("n") " OR " DELETED_IN_HELD_CHANGE("n") \
    "  OR n.id IN (SELECT node_id FROM temp.restore_back WHERE take)"                                         \
    "  OR (n.deleted=0 AND NOT "                                                                        \
    CURRENT_BACKED_UP("n") " AND EXISTS(SELECT 1 FROM versions ov JOIN copies oc ON oc.version_id=ov.id"     \
    "   WHERE ov.node_id=n.id AND ov.id IS NOT n.current_version_id AND oc.state='ok')"                       \
    "   AND NOT EXISTS(SELECT 1 FROM temp.change_ver av WHERE av.id=n.current_version_id AND av.anew))"        \
    "  OR (n.deleted=0 AND " FROM_EARLIER_BURST("n") "))"                                                  \
    "  WHEN ?4=4 THEN n.is_dir=0 AND n.deleted=0 AND " BD_SQL_BEHIND("n") " AND n.id NOT IN (SELECT node_id FROM temp.behind_leave) AND " \
    BD_SQL_BRINGS_FROM(BD_SQL_RESTORE_VERSION("n"), "n.current_version_id", "", "")                          \
    "  WHEN ?4&7 IN (6,7) THEN n.id IN (SELECT node_id FROM temp.restore_back WHERE take)"                   \
    "  WHEN ?4&7=5 THEN COALESCE((SELECT b.take FROM temp.restore_back b WHERE b.node_id=n.id), n.deleted=0 OR n.left_out<>0)" \
    "  WHEN ?4&2 THEN NOT " CLEARED_JUNK("n") " WHEN ?4&1 THEN n.deleted<>0 ELSE n.deleted=0 OR n.left_out<>0 END)"                   \
    " AND ((?7<=0 AND n.deleted=0) OR (NOT " LEFT_OUT_OF_BACKUPS " AND (?7>0 OR n.is_dir=0))"               \
    "  OR (?4<" BD_STR(RESTORE_NO_LEFT_OUT) " AND EXISTS(SELECT 1 FROM versions av JOIN copies ac ON ac.version_id=av.id" \
    "   WHERE av.node_id=n.id AND ac.state='ok')))"                                                         \
    " AND (((?1=0 OR n.source_id=?1) AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/')" \
    "   AND (?7<=0 OR ?2<>'' OR ts.node_id IS NULL))"                                                       \
    "  OR (?7>0 AND (?1=0 OR ts.source_id=?1)"                                                              \
    "   AND (?2='' OR ts.rel_path=?2 OR substr(ts.rel_path,1,length(?2)+1)=?2||'/')))"

/* SQL: the contents node n has now came from an earlier burst of the
 * change (temp.restore_burst, restore_bursts_fill: empty but for a restore
 * of the files a mass change counts), and a version from before it can be
 * restored: such a file is brought back as it was before, though its
 * contents now were backed up (critique 0.25.0, 6). */
#define FROM_EARLIER_BURST(n)                                                                           \
    "EXISTS(SELECT 1 FROM versions cb JOIN temp.restore_burst rb ON rb.job=cb.first_job WHERE cb.id=" n ".current_version_id" \
    " AND NOT " BD_SQL_HELD("cb", n) ") AND EXISTS(SELECT 1 FROM versions ob WHERE ob.node_id=" n ".id AND NOT " BD_SQL_HELD("ob", n) \
    " AND NOT " IN_EARLIER_BURST("ob", n) " AND " BD_SQL_RESTORABLE("ob.id") ")"

/* A scan in that week that rewrote none of them but at least
 * BURST_MIN_FILES other files, and at least one in this many of the files
 * in the folders, is an earlier burst too (critique 0.25.0, 6): ransomware
 * that rewrote 18 of 80 files, under the warning, then 22 others. */

/* For a restore of only the files a mass change counts (mode 3): the scans
 * that look like an earlier, smaller burst of the same change, into
 * temp.restore_burst. Ransomware that rewrites a few files first stays under
 * the warning, and those contents are backed up without a word; when it
 * rewrites more, the first burst's contents are no way back. Such a scan
 * rewrote (a version other than the file's first) at least BURST_MIN_FILES
 * of the changed or deleted files, in the week before the change was found
 * (or at a time not known, the PC's clock being wrong then); or, while a
 * mass change is found or waits for the user's word, rewrote other files
 * (BURST_SHARE). Empty for any other restore. */
/* The files that changed or were deleted since a backup took them in, and some more. */
static int burst_kind(void *ctx, const bd_facts *t, const bd_held *h)
{
    (void)ctx;
    (void)t;
    return h->active && (h->f.deleted || !h->f.backed_up);
}

static int bursts_of(bd_catalog *cat, const char *kinds, int of_change)
{
    /* The files the change counts, and the job that found it: the first
     * that found contents they have now, or the last that found any gone.
     * Then the scans that may be such a burst: few or none, so the versions
     * are looked at only where there is one. */
    static const char *const make[] = {
        "CREATE TEMP TABLE IF NOT EXISTS burst_file(id INTEGER PRIMARY KEY, cv INTEGER, del INTEGER NOT NULL, since INTEGER NOT NULL)",
        "CREATE TEMP TABLE IF NOT EXISTS burst_scan(job INTEGER PRIMARY KEY, at INTEGER NOT NULL)",
        "DELETE FROM temp.burst_file",
        "DELETE FROM temp.burst_scan",
        "INSERT INTO temp.burst_file SELECT n.id, n.current_version_id, n.deleted<>0, n.since"
        "  FROM json_each(?20) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value"
        "  WHERE n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND (" GONE_COUNTS("n", "0") " OR " DELETED_IN_HELD_CHANGE("n")
        "  OR (n.deleted=0 AND NOT " CURRENT_BACKED_UP("n") "))",
        "INSERT INTO temp.burst_scan SELECT j.id, a.at FROM (SELECT COALESCE((SELECT MIN(v.first_job) FROM temp.burst_file ch"
        "  JOIN versions v ON v.id=ch.cv WHERE NOT ch.del), (SELECT MAX(since) FROM temp.burst_file)) AS at) a JOIN jobs f ON f.id=a.at"
        "  JOIN jobs j ON j.id<a.at AND (j.started_ms>=f.started_ms-?2 OR j.started_ms>?1)"
        "  WHERE (SELECT SUM(r.changed) FROM root_scans r WHERE r.job_id=j.id)>=?3 AND NOT " BD_SQL_YOURS_JOB("j.id"),
    };
    sqlite3_stmt *q;
    int rc = SQLITE_DONE;
    for (size_t i = 0; i < sizeof(make) / sizeof(make[0]) && rc == SQLITE_DONE; i++) {
        if (sqlite3_prepare_v2(cat->db, make[i], -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int64(q, 1, bd_now_ms());
        sqlite3_bind_int64(q, 2, BURST_WINDOW_MS);
        sqlite3_bind_int(q, 3, BURST_MIN_FILES);
        sqlite3_bind_text(q, 20, kinds, -1, SQLITE_STATIC);
        rc = sqlite3_step(q);
        sqlite3_finalize(q);
    }
    if (rc != SQLITE_DONE) return -1;
    if (!one_row(cat, "SELECT 1 FROM temp.burst_scan WHERE ?1 LIMIT 1", 1)) return 0;
    /* An earlier burst that hit other files than the change: only while
     * there is a mass change, so a restore of a few changed files does not
     * take back a week's ordinary edits. */
    mass_count mc;
    if (mass_count_get(cat, 0, 0, &mc) != 0) return -1;
    /* of_change: into temp.change_own, for bd_change_jobs. */
#define BURSTS_INTO(table, cols)                                                                               \
        {"INSERT OR IGNORE INTO " table " SELECT " cols " FROM (SELECT ov.first_job AS job FROM temp.burst_file ch JOIN versions ov ON ov.node_id=ch.id JOIN nodes n ON n.id=ch.id" \
        " WHERE (ch.del OR ov.id IS NOT ch.cv) AND NOT " BD_SQL_HELD("ov", "n")                                 \
        " AND ov.first_job IN (SELECT job FROM temp.burst_scan)"                                                 \
        " AND EXISTS(SELECT 1 FROM versions px WHERE px.node_id=ov.node_id AND px.first_job<ov.first_job)"       \
        " GROUP BY ov.first_job HAVING COUNT(*)>=?1 AND ?2=?2)",                                                  \
        "INSERT OR IGNORE INTO " table " SELECT " cols " FROM (SELECT ov.first_job AS job FROM versions ov JOIN nodes n ON n.id=ov.node_id" \
        " WHERE n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND ov.first_job IN (SELECT job FROM temp.burst_scan) AND NOT " BD_SQL_HELD("ov", "n") \
        " AND EXISTS(SELECT 1 FROM versions px WHERE px.node_id=ov.node_id AND px.first_job<ov.first_job)"       \
        " GROUP BY ov.first_job HAVING COUNT(*)>=?1 AND COUNT(*)*?2>=MAX(MIN((SELECT COUNT(*) FROM nodes n WHERE n.is_dir=0" \
        "  AND n.deleted=0 AND " BD_SQL_ACTIVE("n") ")),1))"}
    static const char *const bursts[2][2] = {BURSTS_INTO("temp.restore_burst(job)", "job"), BURSTS_INTO("temp.change_own(first, last, src)", "job, job+1, -1")};
#undef BURSTS_INTO
    int n = mc.mass || mass_held_now(cat, 0) > 0 ? 2 : 1;
    for (int i = 0; i < n; i++) {
        if (sqlite3_prepare_v2(cat->db, bursts[of_change != 0][i], -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_int(q, 1, BURST_MIN_FILES);
        sqlite3_bind_int(q, 2, BURST_SHARE);
        rc = sqlite3_step(q);
        sqlite3_finalize(q);
        if (rc != SQLITE_DONE) return -1;
    }
    return 0;
}

static int bursts_find(bd_catalog *cat, int of_change)
{
    bd_facts *t = bd_facts_get(cat);
    char *kinds = t ? bd_kinds_json(t, burst_kind, NULL) : NULL;
    bd_facts_done(cat, t);
    int rc = kinds ? bursts_of(cat, kinds, of_change) : -1;
    free(kinds);
    return rc;
}

int bd_change_bursts(bd_catalog *cat) { return bursts_find(cat, 1); }

static int restore_bursts_fill(bd_catalog *cat, const bd_restore_opts *opts)
{
    if (bd_exec(cat, "DELETE FROM temp.restore_burst; DELETE FROM temp.restore_late") != 0) return -1;
    if (restore_mode(opts) != 3) return 0;
    /* Of a change that is told file by file, only what still is as the burst left it goes back to
     * before that. What the change hit comes as it was just before the change, though the burst had
     * changed it too: that may have been the person, and is said. */
    return bursts_find(cat, 0) != 0 || bd_exec(cat, "INSERT INTO temp.restore_late SELECT job FROM temp.restore_burst WHERE (SELECT encrypts FROM temp.change_ev WHERE ev=0)") != 0 ? -1 : 0;
}

static int restore_mode(const bd_restore_opts *opts)
{
    return !opts ? 0 : opts->behind_only ? 4 : opts->before_change ? opts->not_sure ? 7 : 5 : opts->changed_only && opts->before_ms > 0 ? 6 : opts->changed_only ? 3 : opts->deleted_only ? 1 : opts->with_deleted ? 2 : 0;
}

/* ?4: that, and whether what a skip rule leaves out comes too. */
#define RESTORE_NO_LEFT_OUT 8
static int restore_asks(const bd_restore_opts *opts)
{
    int mode = restore_mode(opts);
    return opts && opts->without_left_out && (mode < 3 || mode == 5) ? mode + RESTORE_NO_LEFT_OUT : mode;
}

/* The date of a restore of the files as they were then; 0: it is another. */
static int64_t restore_before(const bd_restore_opts *opts)
{
    return opts && opts->before_ms > 0 && restore_mode(opts) < 3 ? opts->before_ms : 0;
}

/* For a restore of the files as they were before_ms: how they were then,
 * into temp.then_state. */
static int then_fill(bd_catalog *cat, const bd_restore_opts *opts)
{
    bd_then t;
    if (!restore_before(opts)) return 0;
    return bd_then_get(cat, restore_before(opts), 0, &t) != BD_OK || bd_state_at(cat, t.job) != 0 ? -1 : 0;
}

/* SQL: version ov of node n is from an earlier burst of the change, or
 * from after one: a version of n first found by or before the job that
 * found it (ov itself included) was found in such a burst
 * (temp.restore_burst, restore_bursts_fill). */
#define IN_EARLIER_BURST(ov, n)                                                                         \
    "EXISTS(SELECT 1 FROM versions bx JOIN temp.restore_burst rb ON rb.job=bx.first_job"                  \
    " WHERE bx.node_id=" ov ".node_id AND NOT " BD_SQL_HELD("bx", n) " AND bx.first_job<=" ov ".first_job)"

/* SQL, over RESTORE_FROM with ?7 (before_ms): node n was in its folder
 * then, left out by a skip rule or not; its state (BD_PAST_*) and version then. */
#define THEN_THERE                                                                                      \
    "(CASE WHEN ts.node_id IS NULL THEN n.deleted=0 OR n.left_out<>0"                                      \
    "  ELSE ts.state&(" BD_STR(BD_PAST_DELETED) "|" BD_STR(BD_PAST_NOT_YET) ")=0 OR ts.state&" BD_STR(BD_PAST_LEFT_OUT) "<>0 END)"
#define THEN_VERSION "(CASE WHEN ts.node_id IS NULL THEN n.current_version_id ELSE ts.version_id END)"
#define THEN_NOT_READ                                                                                   \
    "(CASE WHEN ts.node_id IS NULL THEN " BD_SQL_NOT_CURRENT("n") " ELSE ts.state&(" BD_STR(BD_PAST_UNREAD) "|" \
    BD_STR(BD_PAST_CLOUD_CHANGED) ")<>0 END)"

/* SQL, over RESTORE_FROM: with ?7 (before_ms), the name node n had then,
 * "<root name>/<path>", if it was another; else NULL. A restore to a date
 * puts it there (critique 0.25.0, 15). A root that is no more says no name:
 * then the file goes where it is now. */
#define THEN_PATH                                                                                       \
    "CASE WHEN ts.source_id IS NOT n.source_id OR ts.rel_path IS NOT n.rel_path THEN"                      \
    " (SELECT tn.name||'/'||ts.rel_path FROM sources tn WHERE tn.id=ts.source_id) END"

/* A THEN_PATH (NULL: none) in place of the root name and path, each a
 * string of its own to free. */
static void then_path_take(const char *then, char **root_name, char **rel)
{
    const char *slash = then ? strchr(then, '/') : NULL;
    if (!slash || slash == then || !slash[1]) return;
    char *r = bd_sprintf("%.*s", (int)(slash - then), then), *p = bd_strdup(slash + 1);
    if (!r || !p) {
        free(r);
        free(p);
        return;
    }
    free(*root_name);
    free(*rel);
    *root_name = r;
    *rel = p;
}

/* SQL, over RESTORE_FROM: the version of node n a restore brings back
 * (BD_SQL_RESTORE_VERSION, which search shows the drives of too). With ?7
 * (before_ms), the one it had then (THEN_VERSION), or without a copy to
 * restore it from the last one it had before that with one; with ?4=3
 * (changed_only), a changed file's latest backed-up version other than its
 * contents now (a deleted one's latest), never one found in a mass change
 * (U27, U28, U111), nor one from an earlier, smaller burst of it or after it
 * (U111: ransomware that rewrote a few files first, and those were backed up
 * without a word, then more): the version from before that, while one can be
 * restored from. What a change hit file by file: temp.restore_back. */
#define LAST_GOOD_BEFORE(more)                                                                          \
    "(SELECT ov.id FROM versions ov WHERE ov.node_id=n.id AND ov.id IS NOT n.current_version_id"           \
    " AND NOT " BD_SQL_HELD("ov", "n") " AND " BD_SQL_RESTORABLE_OWN("ov.id") " " more                      \
    " ORDER BY " BD_SQL_RECENT_FIRST("ov") " LIMIT 1)"
#define BURSTS_UNDONE "NOT EXISTS(SELECT 1 FROM temp.restore_late)"
#define RESTORE_VERSION                                                                                 \
    "(CASE WHEN ?7>0 THEN CASE WHEN " BD_SQL_RESTORABLE(THEN_VERSION) " THEN " THEN_VERSION                 \
    "  ELSE COALESCE((SELECT pp.version_id FROM past pp WHERE pp.node_id=n.id AND pp.to_job<=(SELECT job FROM temp.then_job)" \
    "   AND " BD_SQL_RESTORABLE_OWN("pp.version_id") " ORDER BY pp.to_job DESC LIMIT 1), " THEN_VERSION ") END" \
    " WHEN ?4&7 IN (3,5,6,7) AND EXISTS(SELECT 1 FROM temp.restore_back b WHERE b.node_id=n.id AND b.version_id IS NOT NULL)" \
    "  THEN (SELECT b.version_id FROM temp.restore_back b WHERE b.node_id=n.id)"                                \
    " WHEN ?4=3 AND n.deleted=0 AND NOT (" BURSTS_UNDONE ") AND NOT (" FROM_EARLIER_BURST("n") ") THEN COALESCE(" LAST_GOOD_BEFORE("") ", n.current_version_id)" \
    " WHEN ?4=3 AND n.deleted=0 THEN COALESCE(" LAST_GOOD_BEFORE("AND NOT " IN_EARLIER_BURST("ov", "n")) "," \
    "  " LAST_GOOD_BEFORE("") ", n.current_version_id)"                                                       \
    " WHEN ?4=3 AND " BURSTS_UNDONE " AND EXISTS(SELECT 1 FROM temp.restore_burst) THEN COALESCE((SELECT ov.id FROM versions ov"   \
    "  WHERE ov.node_id=n.id AND NOT " BD_SQL_HELD("ov", "n") " AND " BD_SQL_RESTORABLE("ov.id") " AND NOT "  \
    IN_EARLIER_BURST("ov", "n") " ORDER BY " BD_SQL_RECENT_FIRST("ov") " LIMIT 1), " BD_SQL_RESTORE_VERSION("n") ")" \
    " ELSE " BD_SQL_RESTORE_VERSION("n") " END)"

/* For a restore that undoes a change of many files, file by file (changes.c):
 * into temp.restore_back the files that it hit, with the version from before it
 * (none that is NULL comes: take 0); at_ms: when the scan began that found it so,
 * to be named; older: that version is not the last one from before it, as no drive
 * has that (2: there were copies). Mode 3: of the change that waits, those of which it cannot
 * be told too (CHANGE_KEPT), and of files that no backup took in as they are, none is given as
 * another change left it; beside them comes every file that raised the alarm (RESTORE_WHERE),
 * whatever it looks like. temp.restore_held: what each of those held last before the change: it
 * comes older than that where no backup had it. came: with
 * take 0, the file was new with the change: 1 surely so, 2 it may be the person's, 3 as 2, and gone since; 0 it was there before, which
 * is never to be (restore_net). */
#define BACK_COLS                                                                                           \
    "id, v, how, v IS NOT NULL AND v IS NOT last, at_ms, "
#define BACK_LAST BD_SQL_JUST_BEFORE_CHANGE("n")
static int restore_back_fill(bd_catalog *cat, const bd_restore_opts *opts)
{
    /* What a file of CHANGE_KEPT held just before: the last one a drive has. */
#define BEFORE_KEPT                                                                                         \
    "COALESCE((SELECT kv.id FROM versions kv WHERE kv.id=" JUST_BEFORE " AND " BD_SQL_RESTORABLE_OWN("kv.id") "),"  \
    " (SELECT kv.id FROM versions kv WHERE kv.node_id=n.id AND kv.first_job<ch.job AND NOT " BD_SQL_HIT("kv") " AND " BD_SQL_RESTORABLE_OWN("kv.id") \
    "  ORDER BY " BD_SQL_RECENT_FIRST("kv") " LIMIT 1))"
#define JUST_BEFORE "(SELECT kp.version_id FROM past kp WHERE kp.node_id=n.id AND kp.to_job=ch.job)"
#define IS_KEPT "(n.deleted=0 AND ch.how=" BD_STR(CHANGE_KEPT) ")"
    /* Hit now, and before that found with files that the same change turned: from before that too. */
#define KEPT_ONCE "(SELECT MIN(ko.job) FROM temp.change_ver ko JOIN versions kw ON kw.id=ko.id WHERE ko.node_id=n.id AND ko.ev=0 AND ko.how=" BD_STR(CHANGE_KEPT) " AND ko.id IS NOT n.current_version_id AND " BD_SQL_NOT_FIRST("kw") \
    " AND EXISTS(SELECT 1 FROM temp.change_ver kh WHERE kh.job=ko.job AND kh.ev=0 AND kh.how=" BD_STR(CHANGE_HIT) "))"
#define BEFORE_ALL                                                                                          \
    "COALESCE((SELECT bv.id FROM versions bv WHERE bv.node_id=n.id AND NOT " BD_SQL_HIT("bv") " AND bv.first_job<" KEPT_ONCE " AND " BD_SQL_RESTORABLE_OWN("bv.id") \
    " ORDER BY " BD_SQL_LAST_BEFORE_CHANGE("bv") " LIMIT 1)," BD_SQL_BEFORE_CHANGE("n") ")"
    /* One that waits and did not encrypt is not told file by file here: its bursts are (restore_bursts_fill). */
#define BY_FILE(ch) "(" ch ".ev<>0 OR (SELECT encrypts FROM temp.change_ev WHERE ev=0))"
    static const char WAITS[] =
        "INSERT INTO temp.restore_back(node_id, version_id, how, older, at_ms, take) SELECT " BACK_COLS "(deleted=0 AND ev IS 0 OR went) AND v IS NOT NULL FROM ("
        "SELECT n.id AS id, n.deleted AS deleted, ch.ev AS ev, w.node_id IS NOT NULL AS went, CASE WHEN " IS_KEPT " OR " KEPT_ONCE " OR " BD_SQL_UNSURE_IN("n") " THEN " BD_STR(CHANGE_UNSURE) " ELSE " BD_STR(CHANGE_HIT) " END AS how, CASE WHEN " IS_KEPT " THEN " BEFORE_KEPT " WHEN ch.id IS NULL AND w.node_id IS NULL THEN " LAST_GOOD_BEFORE("AND NOT " BD_SQL_HIT("ov")) " ELSE " BEFORE_ALL " END AS v,"
        "  CASE WHEN " IS_KEPT " THEN " JUST_BEFORE " WHEN " KEPT_ONCE " THEN (SELECT lv.id FROM versions lv WHERE lv.node_id=n.id AND NOT " BD_SQL_HIT("lv") " AND lv.first_job<" KEPT_ONCE " ORDER BY " BD_SQL_LAST_BEFORE_CHANGE("lv") " LIMIT 1) ELSE " BACK_LAST " END AS last, CASE WHEN " KEPT_ONCE " AND (ch.ev=0 OR w.node_id IS NOT NULL) THEN " BD_SQL_JOB_MS(KEPT_ONCE) " WHEN ch.ev=0 AND n.deleted=0 AND (ch.job<e.core OR " IS_KEPT " OR " BD_SQL_UNSURE_IN("n") ") THEN " BD_SQL_JOB_MS("ch.job") " WHEN n.deleted AND ch.how<>" BD_STR(CHANGE_KEPT) " THEN " BD_SQL_JOB_MS("ch.job") " WHEN w.job<e.core THEN " BD_SQL_JOB_MS("w.job") " END AS at_ms"
        " FROM (SELECT node_id FROM temp.change_ver WHERE how IN (" BD_STR(CHANGE_HIT) "," BD_STR(CHANGE_UNSURE) ") AND " BY_FILE("temp.change_ver")
        "   UNION SELECT kv.node_id FROM temp.change_ver kv JOIN versions v ON v.id=kv.id WHERE kv.how=" BD_STR(CHANGE_KEPT) " AND kv.ev=0 AND " BD_SQL_NOT_FIRST("v")
        "   UNION SELECT node_id FROM temp.change_went WHERE ev=0 AND paired AND (SELECT encrypts FROM temp.change_ev WHERE ev=0)) c CROSS JOIN nodes n ON n.id=c.node_id"
        /* Gone, and <name>.<more> or the like in its place, whatever the person said of files deleted then. */
        "  LEFT JOIN temp.change_went w ON w.node_id=n.id AND w.ev=0 AND w.paired AND (SELECT encrypts FROM temp.change_ev WHERE ev=0) AND n.deleted AND n.left_out=0 AND w.job=" BD_SQL_WENT_AT("n")
        "  LEFT JOIN temp.change_ver ch ON ch.id=n.current_version_id AND ch.how IN (" BD_STR(CHANGE_HIT) "," BD_STR(CHANGE_UNSURE) "," BD_STR(CHANGE_KEPT) ") AND " BY_FILE("ch") " LEFT JOIN temp.change_ev e ON e.ev=0"
        "  WHERE n.is_dir=0)";
    static const char HELD[] =
        "INSERT INTO temp.restore_held SELECT n.id, CASE WHEN e.encrypts OR cv.first_job<e.scan THEN cv.id ELSE"
        "  (SELECT p.version_id FROM past p WHERE p.node_id=n.id AND p.from_job<e.scan AND p.to_job>=e.scan AND p.state&" BD_STR(BD_PAST_DELETED) "=0) END"
        " FROM temp.change_ev e CROSS JOIN versions cv ON cv.first_job>=e.own AND " BD_SQL_NOT_FIRST("cv") " JOIN nodes n ON n.current_version_id=cv.id AND n.id=cv.node_id"
        " WHERE e.ev=0 AND n.is_dir=0 AND n.deleted=0 AND n.id NOT IN (SELECT node_id FROM temp.restore_back WHERE take)";
    static const char UNDO[] =
        "INSERT INTO temp.restore_back(node_id, version_id, how, older, at_ms, take) SELECT " BACK_COLS "v IS NOT NULL FROM ("
        "SELECT n.id AS id, CASE WHEN " BD_SQL_UNSURE_IN("n") " THEN " BD_STR(CHANGE_UNSURE) " ELSE " BD_STR(CHANGE_HIT) " END AS how, " BD_SQL_BEFORE_CHANGE("n") " AS v, " BACK_LAST " AS last, " BD_SQL_JOB_MS("CASE WHEN n.deleted AND NOT " BD_SQL_HOLDS_HIT("n") " THEN n.since ELSE COALESCE(ch.job, n.since) END") " AS at_ms"
        " FROM " BD_CHANGE_FROM " LEFT JOIN temp.change_ver ch ON ch.id=n.current_version_id WHERE n.is_dir=0 AND " BD_SQL_HIT_NOW("n") ")";
    static const char NOT_SURE[] =
        "INSERT INTO temp.restore_back(node_id, version_id, how, older, at_ms, take) SELECT id, v, 0, 0, NULL, 1 FROM (SELECT n.id AS id, (SELECT v.id FROM temp.change_ver uv JOIN temp.change_pick up ON up.ev=uv.ev"
        "   JOIN versions v ON v.id=uv.id WHERE uv.node_id=n.id AND uv.job>=up.from_job AND (uv.how=" BD_STR(CHANGE_UNSURE) " OR (uv.how=" BD_STR(CHANGE_KEPT) " AND uv.ev=0 AND " BD_SQL_NOT_FIRST("v") ")) AND " BD_SQL_RESTORABLE_OWN("v.id")
        "   ORDER BY " BD_SQL_RECENT_FIRST("v") " LIMIT 1) AS v FROM " BD_CHANGE_FROM " WHERE n.is_dir=0 AND n.left_out=0 AND (n.deleted=0 OR EXISTS(SELECT 1 FROM temp.change_went nw JOIN temp.change_pick np ON np.ev=nw.ev WHERE nw.node_id=n.id AND nw.job>=np.from_job)) AND " BD_SQL_BEFORE_CHANGE("n") " IS NOT NULL) WHERE v IS NOT NULL";
    int mode = restore_mode(opts), rc = 0;
    if (bd_exec(cat, "DELETE FROM temp.restore_back; DELETE FROM temp.restore_held; DELETE FROM temp.restore_gone; DELETE FROM temp.restore_renamed") != 0) return -1;
    if (mode != 3 && mode < 5) return bd_change_jobs(cat) < 0 ? -1 : 0; /* BD_SQL_RESTORE_VERSION */
    if (mode == 3) {
        if ((rc = bd_change_jobs(cat)) <= 0) return rc;
        rc = bd_exec(cat, "DELETE FROM temp.change_pick; INSERT INTO temp.change_pick(ev, from_job) SELECT ev, 0 FROM temp.change_ev WHERE ev=0 AND encrypts") != 0 || bd_exec(cat, WAITS) != 0 || bd_exec(cat, HELD) != 0;
    } else {
        int64_t since = opts->before_ms > 0 ? opts->before_ms : bd_change_since(cat);
        rc = since < 0 || (since && ((rc = bd_change_pick(cat, since)) < 0 || (rc && bd_exec(cat, mode == 7 ? NOT_SURE : UNDO) != 0)));
        if (mode == 7) return rc ? -1 : 0;
    }
    if (!rc) rc = bd_exec(cat, "UPDATE temp.restore_back SET older=2 WHERE older AND EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=restore_back.node_id"
                               " AND v.version_no>(SELECT b.version_no FROM versions b WHERE b.id=restore_back.version_id) AND NOT " BD_SQL_HIT("v") ")") != 0;
    /* By the history alone, whatever the tables above say: a file that comes older than it
     * was when the change began is said to; one that was there then and does not come is no
     * file that came with the change. */
#define BACK_FROM "(SELECT MIN(from_job) FROM temp.change_pick)"
#define BACK_HELD                                                                                          \
    "COALESCE((SELECT hp.version_id FROM past hp WHERE hp.node_id=restore_back.node_id AND hp.from_job<" BACK_FROM " AND hp.to_job>=" BACK_FROM "), 0)"
    if (!rc && mode >= 5)
        rc = bd_exec(cat, "UPDATE temp.restore_back SET older=1 WHERE take AND NOT older AND version_id<>" BACK_HELD
                          " AND (SELECT v.first_job FROM versions v WHERE v.id=restore_back.version_id)<(SELECT h.first_job FROM versions h WHERE h.id=" BACK_HELD ");"
                          " UPDATE temp.restore_back SET came=CASE WHEN EXISTS(SELECT 1 FROM versions v WHERE v.node_id=restore_back.node_id AND v.first_job<" BACK_FROM ")"
                          "   AND NOT EXISTS(SELECT 1 FROM temp.change_ver av WHERE av.node_id=restore_back.node_id AND av.anew) THEN 0"
                          "  WHEN EXISTS(SELECT 1 FROM temp.change_ver cv WHERE cv.node_id=restore_back.node_id AND cv.told) THEN 1 ELSE 2 END WHERE NOT take;"
                          " UPDATE temp.restore_back SET came=3 WHERE NOT take AND came=2 AND (SELECT n.deleted FROM nodes n WHERE n.id=restore_back.node_id)") != 0;
    if (!rc && mode == 3) rc = bd_exec(cat, "UPDATE temp.restore_back SET came=1 WHERE NOT take") != 0;
    /* Of the one that waits, from its first scan on. restore_net names those that do not come. */
#define UNDONE "(SELECT ev, own AS from_job FROM temp.change_ev WHERE ev=0 AND ?1=3 UNION ALL SELECT ev, from_job FROM temp.change_pick WHERE ?1<>3)"
    sqlite3_stmt *q;
    if (!rc && sqlite3_prepare_v2(cat->db, "INSERT INTO temp.restore_gone SELECT n.id FROM nodes n WHERE n.is_dir=0 AND n.deleted<>0 AND n.left_out=0"
                                           " AND " BD_SQL_GONE_SINCE("n", UNDONE) " AND NOT " BD_SQL_HOLDS_HIT("n"), -1, &q, NULL) != SQLITE_OK) rc = 1;
    if (!rc) {
        sqlite3_bind_int(q, 1, mode);
        rc = sqlite3_step(q) != SQLITE_DONE;
        sqlite3_finalize(q);
    }
#undef UNDONE
    if (!rc)
        rc = bd_exec(cat, "INSERT OR IGNORE INTO temp.restore_renamed SELECT cs.node_id, (SELECT p.rel_path FROM past p WHERE p.node_id=cs.node_id AND p.to_job=cs.job)"
                          " FROM temp.change_still cs JOIN temp.change_pick sp ON sp.ev=cs.ev WHERE cs.job>=sp.from_job") != 0;
    if (!rc && bd_test_restore_picks_not) {
        char sql[200];
        snprintf(sql, sizeof(sql), "UPDATE temp.restore_back SET take=0, came=0 WHERE node_id=(SELECT node_id FROM temp.restore_back ORDER BY node_id LIMIT 1 OFFSET %lld)", (long long)bd_test_restore_picks_not - 1);
        rc = bd_exec(cat, sql) != 0;
    }
#undef BACK_HELD
#undef BACK_FROM
#undef BEFORE_KEPT
#undef JUST_BEFORE
#undef IS_KEPT
#undef KEPT_ONCE
#undef BY_FILE
#undef BEFORE_ALL
    return rc ? -1 : 0;
}

/* SQL: what is brought back of node n, version v, is not what it held last:
 * it changed since a scan last read it, and none could read it then
 * (BD_SQL_NOT_CURRENT), nor before it was deleted. With ?7 (before_ms):
 * so it was then, and v is what was known of it then. */
#define NEWEST_UNREAD(v)                                                                                \
    "(CASE WHEN ?7>0 THEN " v ".id IS " THEN_VERSION " AND " THEN_NOT_READ                                  \
    "  WHEN ?4=3 AND n.deleted=0 THEN 0 ELSE " BD_SQL_NOT_CURRENT("n") " END)"

/* SQL: node n is given as it was before a change (temp.restore_back). */
#define GIVEN_BACK "(?4&7 IN (5,6) AND n.id IN (SELECT node_id FROM temp.restore_back WHERE take))"

/* SQL: 1 when version v of node n is an older one than the user would look
 * for: than it had then with ?7 (before_ms), else than the current one. 0 or
 * 1, never NULL. */
#define RESTORE_OLDER                                                                                   \
    "(CASE WHEN " GIVEN_BACK " THEN (SELECT b.older<>0 FROM temp.restore_back b WHERE b.node_id=n.id)"         \
    "  WHEN ?4&7=7 THEN 0 WHEN ?4=3 AND n.id IN (SELECT node_id FROM temp.restore_back WHERE take AND older) THEN 1" \
    "  WHEN ?4=3 AND n.id IN (SELECT h.node_id FROM temp.restore_held h WHERE h.version_id<>v.id) THEN 1"     \
    "  WHEN " NEWEST_UNREAD("v") " THEN 1 WHEN ?7>0 THEN v.id IS NOT " THEN_VERSION                   \
    "  WHEN v.id<>n.current_version_id AND ?4<>3 THEN 1 ELSE 0 END)"

/* The kinds of the files still there (or deleted, ctx given) that a copy of
 * another version than theirs now (or of any) is of. */
static int older_kind(void *ctx, const bd_facts *t, const bd_held *h)
{
    (void)t;
    return ctx ? h->f.deleted && (h->f.cur_ok || h->f.older_ok) : !h->f.deleted && h->f.older_ok;
}

static char *older_kinds(bd_catalog *cat, int deleted)
{
    bd_facts *t = bd_facts_get(cat);
    char *kinds = t ? bd_kinds_json(t, older_kind, deleted ? &deleted : NULL) : NULL;
    bd_facts_done(cat, t);
    return kinds;
}

bd_status bd_list_earlier_burst(bd_catalog *cat, bd_changed_fn fn, void *ctx, int64_t *count)
{
    if (count) *count = 0;
    restore_tables t;
    bd_restore_opts changed;
    memset(&changed, 0, sizeof(changed));
    changed.changed_only = 1;
    if (restore_tables_begin(cat, &t, &changed, -1) != 0) {
        restore_tables_end(cat, &t);
        return bd_fail_db(cat, "list the files of an earlier burst");
    }
    sqlite3_stmt *q;
    if (!one_row(cat, "SELECT 1 FROM temp.restore_burst WHERE ?1 UNION ALL SELECT 1 FROM temp.restore_back WHERE take LIMIT 1", 1)) { /* there was none */
        restore_tables_end(cat, &t);
        return BD_OK;
    }
    char *kinds = restore_tables_alike(cat, &t) == 0 ? older_kinds(cat, 0) : NULL;
    if (!kinds || sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, s.name, n.rel_path, v.version_no, cv.version_no, v.size, cv.size, cv.first_seen_ms, v.id"
                           " FROM json_each(?20) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value JOIN sources s ON s.id=n.source_id JOIN versions cv ON cv.id=n.current_version_id"
                           " LEFT JOIN temp.then_state ts ON 0 JOIN versions v ON v.id=" RESTORE_VERSION
                           " WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND " CURRENT_BACKED_UP("n")
                           " AND (" FROM_EARLIER_BURST("n") " OR n.id IN (SELECT node_id FROM temp.restore_back WHERE take)) AND v.id<>cv.id ORDER BY s.name, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK) {
        free(kinds);
        bd_exec(cat, "DELETE FROM temp.restore_burst; DELETE FROM temp.restore_late; DELETE FROM temp.restore_back; DELETE FROM temp.restore_held; DELETE FROM temp.restore_gone; DELETE FROM temp.restore_renamed");
        restore_tables_end(cat, &t);
        return bd_fail_db(cat, "list the files of an earlier burst");
    }
    sqlite3_bind_text(q, 20, kinds, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 4, 3);
    sqlite3_bind_int64(q, 7, 0);
    int rc, stop = 0;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (count) (*count)++;
        if (!fn || stop) continue;
        bd_changed_info c;
        memset(&c, 0, sizeof(c));
        c.node_id = sqlite3_column_int64(q, 0);
        c.source_name = (const char *)sqlite3_column_text(q, 1);
        c.rel_path = (const char *)sqlite3_column_text(q, 2);
        c.version_on_drive = sqlite3_column_int64(q, 3);
        c.version_now = sqlite3_column_int64(q, 4);
        c.size_on_drive = sqlite3_column_int64(q, 5);
        c.size_now = sqlite3_column_int64(q, 6);
        c.changed_ms = sqlite3_column_int64(q, 7);
        c.version_id_on_drive = sqlite3_column_int64(q, 8);
        if (fn(ctx, &c) != 0) stop = 1;
    }
    sqlite3_finalize(q);
    free(kinds);
    bd_exec(cat, "DELETE FROM temp.restore_burst; DELETE FROM temp.restore_late; DELETE FROM temp.restore_back; DELETE FROM temp.restore_held; DELETE FROM temp.restore_gone; DELETE FROM temp.restore_renamed");
    restore_tables_end(cat, &t);
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "list the files of an earlier burst");
}

bd_status bd_list_gone_before(bd_catalog *cat, int64_t media_id, bd_changed_fn fn, void *ctx, int64_t *count)
{
    if (count) *count = 0;
    sqlite3_stmt *q;
    char *kinds = older_kinds(cat, 1);
    if (!kinds || sqlite3_prepare_v2(cat->db,
                           "SELECT n.id, s.name, n.rel_path, COALESCE(v.version_no,0), COALESCE(v.size, n.size), COALESCE(" BD_SQL_JOB_MS("n.since") ",0),"
                           " COALESCE(v.id,0) FROM json_each(?20) tk CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=tk.value JOIN sources s ON s.id=n.source_id"
                           " LEFT JOIN versions v ON v.id=n.current_version_id"
                           " WHERE n.deleted<>0 AND n.is_dir=0 AND " BD_SQL_ACTIVE("n") " AND " GONE_COMES_BACK("n")
                           " AND NOT " GONE_COUNTS("n", "?1") " AND NOT " DELETED_IN_HELD_CHANGE("n")
                           " AND EXISTS(SELECT 1 FROM versions av JOIN copies ac ON ac.version_id=av.id WHERE av.node_id=n.id"
                           "  AND ac.state='ok' AND (?1=0 OR ac.media_id=?1))"
                           " ORDER BY s.name, n.rel_path",
                           -1, &q, NULL) != SQLITE_OK) {
        free(kinds);
        return bd_fail_db(cat, "list the files deleted before the change");
    }
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_text(q, 20, kinds, -1, SQLITE_STATIC);
    int rc, stop = 0;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        if (count) (*count)++;
        if (!fn || stop) continue;
        bd_changed_info c;
        memset(&c, 0, sizeof(c));
        c.node_id = sqlite3_column_int64(q, 0);
        c.source_name = (const char *)sqlite3_column_text(q, 1);
        c.rel_path = (const char *)sqlite3_column_text(q, 2);
        c.version_on_drive = c.version_now = sqlite3_column_int64(q, 3);
        c.size_on_drive = c.size_now = sqlite3_column_int64(q, 4);
        c.changed_ms = c.gone_ms = sqlite3_column_int64(q, 5);
        c.version_id_on_drive = sqlite3_column_int64(q, 6);
        c.deleted = 1;
        c.gone_before = 1;
        if (fn(ctx, &c) != 0) stop = 1;
    }
    sqlite3_finalize(q);
    free(kinds);
    return rc == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "list the files deleted before the change");
}

/* Is there a good copy of the version (?1), or of any version of the file
 * (?2), anywhere: then it is on drives not plugged in. Two lookups, each
 * through an index: one query with OR across the two tables read every
 * copy for each file that has none, so a restore with its drives away
 * took four times as long each time the files doubled. */
/* The value: one of those copies is on a drive not marked lost or broken
 * (0: only on such drives, U29), the version's own copies included, also
 * when only the version counts (?2 0, restore-version: critique 0.25.0,
 * 13). */
#define ANY_COPY_SQL                                                                                    \
    "SELECT EXISTS(SELECT 1 FROM temp.same_now WHERE version_id=?1) OR EXISTS(SELECT 1 FROM copies c WHERE c.version_id=?1 AND c.state='ok' AND " BD_SQL_USABLE("c") ")" \
    " OR EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=?2 AND c.state='ok'"   \
    " AND " BD_SQL_USABLE("c") ")"                                                                     \
    " WHERE EXISTS(SELECT 1 FROM temp.same_now WHERE version_id=?1)"                                    \
    " OR EXISTS(SELECT 1 FROM copies c WHERE c.version_id=?1 AND c.state='ok')"                        \
    " OR EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=?2 AND c.state='ok')"

/* ... or only whether it has a row: asked for every file that is there
 * already, so what is so for nearly all of them comes first. */
#define HAS_COPY_SQL                                                                                    \
    "SELECT 1 WHERE EXISTS(SELECT 1 FROM copies c WHERE c.version_id=?1 AND c.state='ok')"              \
    " OR EXISTS(SELECT 1 FROM temp.same_now WHERE version_id=?1)"                                       \
    " OR EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.node_id=?2 AND c.state='ok')"

static int has_copy(sqlite3_stmt *has, int64_t version_id, int64_t node_id)
{
    sqlite3_reset(has);
    sqlite3_bind_int64(has, 1, version_id);
    sqlite3_bind_int64(has, 2, node_id);
    int some = sqlite3_step(has) == SQLITE_ROW;
    sqlite3_reset(has);
    return some;
}

/* The drives not plugged in, and not marked lost or broken, that hold a
 * good copy of the version (?1): a file whose copies here cannot be read
 * back right waits for one of them. */
#define ELSEWHERE_SQL                                                                                   \
    "SELECT DISTINCT m.label FROM (" DRIVES_WITH_SQL ") c JOIN media m ON m.id=c.media_id WHERE " BD_SQL_USABLE("c") \
    " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=c.media_id) ORDER BY m.label LIMIT 3"

/* Kept in the catalog, in tables of their own that older versions leave
 * be: the files a restore found already where they go (compared by
 * checksum, or written and read back), with the size, modified time and
 * change time each had then, for one place (the settings key
 * restore_checked_for: whether files go straight into the folder, and the
 * folder); and the restore that waits for more drives or the passphrase.
 * A change made with the modified time put back still moves the change
 * time, so such a file is compared again. ctime_ns is 0 where the file
 * system keeps no change time (then size and modified time are all there
 * is), and NULL in a row an older BRODALF wrote: that file is compared
 * again too. Both go when the restore has nothing left to do, or was left
 * for CHECKED_KEPT_MS. */
#define RESTORE_TABLES                                                                                  \
    "CREATE TABLE IF NOT EXISTS restore_checked(node_id INTEGER PRIMARY KEY, version_id INTEGER NOT NULL," \
    " size INTEGER NOT NULL, mtime_ns INTEGER NOT NULL, ctime_ns INTEGER);"                             \
    "CREATE TABLE IF NOT EXISTS restore_pending(id INTEGER PRIMARY KEY CHECK(id=1), source_id INTEGER NOT NULL," \
    " rel_path TEXT NOT NULL, dest TEXT NOT NULL, opts INTEGER NOT NULL, offer_root INTEGER NOT NULL,"  \
    " saved_ms INTEGER NOT NULL, before_ms INTEGER NOT NULL)"
#define CHECKED_FOR_SQL "SELECT 1 FROM settings WHERE key='restore_checked_for' AND value=?"
#define CHECKED_SQL                                                                                     \
    "SELECT 1 FROM restore_checked WHERE node_id=?1 AND version_id=?2 AND size=?3 AND mtime_ns=?4 AND ctime_ns=?5"

/* The change time of the file at path (st from bd_stat), 0 if not known. */
static int64_t checked_ctime(const char *path, const bd_stat_t *st)
{
    return st->ctime_ns ? st->ctime_ns : bd_change_time(path);
}

/* One backup root (chosen, or the only one): its files go straight into
 * the folder chosen. Several: each into a folder named after its root. */
static int restore_flat(bd_catalog *cat, int64_t source_id)
{
    if (source_id) return 1;
    sqlite3_stmt *q;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM sources", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    return n <= 1;
}

static char *restore_dest(const char *dest_root, int flat, const char *source_name, const char *rel)
{
    if (flat) return bd_path_join(dest_root, rel);
    char *rel_out = bd_sprintf("%s/%s", source_name, rel);
    char *dest = rel_out ? bd_path_join(dest_root, rel_out) : NULL;
    free(rel_out);
    return dest;
}

static void note_conflict(bd_catalog *cat, int64_t version_id, const char *source_name, const char *rel, const char *dest,
                          int64_t want_size, int64_t want_mtime, const bd_stat_t *have)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT INTO temp.restore_conflicts(source_name, rel_path, dest, want_size, want_mtime_ns, have_size, have_mtime_ns,"
                           " version_id) VALUES(?,?,?,?,?,?,?,?)", -1, &u, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(u, 8, version_id);
    sqlite3_bind_text(u, 1, source_name ? source_name : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 2, rel ? rel : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 3, dest, -1, SQLITE_STATIC);
    sqlite3_bind_int64(u, 4, want_size);
    sqlite3_bind_int64(u, 5, want_mtime);
    /* -1: a folder is there, where the file must go (U129); -2: a link
     * (critique 0.25.0, 49). */
    sqlite3_bind_int64(u, 6, have && have->is_link ? -2 : have && !have->is_dir ? have->size : -1);
    sqlite3_bind_int64(u, 7, have ? have->mtime_ns : 0);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

/* How much of a file is data, the rest holes, when a scan found it so and
 * it has the size (?2) of the version restored: its file is node ?1, or the
 * one version ?3 is of. */
#define TRAITS_SQL                                                                                      \
    "SELECT n.data_bytes FROM nodes n WHERE n.id=COALESCE(NULLIF(?1,0),(SELECT node_id FROM versions WHERE id=?3))" \
    " AND " BD_SQL_HOLES("n", "?2") ">0"

/* "1|<dest_root>": the place restore_checked's rows are for. */
static char *checked_place(int flat, const char *dest_root)
{
    return bd_sprintf("%d|%s", flat, dest_root ? dest_root : "");
}

static int path_up(char *p);
static int checked_table_ctime(bd_catalog *cat);

typedef struct restore_file_item {
    int64_t version_id, size, mtime, btime;
    const char *hash, *source_name, *rel;
    int64_t node_id;
    int version_alone; /* only this version counts in telling offline from never backed up, no other of the file */
    /* An older version stands in for the newest (bd_restore_ex), whose
     * copies: 0 none, 1 all damaged or missing, 2 good ones, only on drives
     * marked lost or broken. */
    int older, newer_had_copies;
    const char *when;            /* when that older version was seen, or NULL */
    int64_t version_no;          /* restore-version: the version asked for (named when none has a copy), else 0 */
    int64_t attrs;               /* its marks or permissions (bd_stat_t.attrs), set once it has its name */
    int left_out;                /* a skip rule leaves it out of backups */
    const bd_stat_t *there;      /* a file with these contents is there already, read just now, when it was so; or NULL */
} restore_file_item;

/* A file written and checked under its temp name, waiting for the flush
 * of its group before it takes its name (restore_settle). */
typedef struct {
    bd_new_file file;          /* written from memory (restore_write_do) */
    char *tmp, *target, *dest; /* target: dest, or the name beside it */
    char *hash, *source_name, *rel, *when, *label;
    int64_t version_id, node_id, size, mtime, bytes;
    int beside, older, newer_had_copies;
    int64_t attrs;
} restore_pending;

typedef struct {
    int64_t node_id, version_id, size, mtime_ns, ctime_ns;
} restore_checked_row;

/* A file found already where it goes, with the right contents, waiting
 * for the flush of its group before it counts (there_settle). */
typedef struct {
    char *path;
    int64_t node_id, version_id;
    int note; /* noted as checked once flushed (not one beside another) */
} restore_there;

/* What one restore job keeps between files. */
typedef struct {
    bd_store *store;           /* the drive read last */
    sqlite3_stmt *find, *any;  /* FIND_COPY_SQL; is there a good copy anywhere (ANY_COPY_SQL) */
    sqlite3_stmt *has;         /* HAS_COPY_SQL */
    sqlite3_stmt *same;        /* FIND_SAME_SQL, made when first needed */
    int same_failed;           /* it could not be made */
    sqlite3_stmt *elsewhere;   /* ELSEWHERE_SQL */
    sqlite3_stmt *checked;     /* CHECKED_SQL; NULL: not looked at (one version, or the table cannot be made) */
    int checked_any;           /* there is some from before */
    restore_checked_row *rows; /* found there or written, to note in restore_checked */
    size_t nrows, caprows;
    bd_copy_marks marks;       /* copies found missing or damaged, recorded at the end */
    int64_t gone_id;           /* the drive that went, if one did */
    int64_t began_ms;          /* marked copies read since then are not tried again (marked_next) */
    sqlite3_stmt *marked[2];   /* its statements, made when first needed */
    int64_t read_errors[4];    /* the drives that gave read errors, which is news: said once each */
    char *dest_root;           /* where the files go */
    int keep_both;             /* bd_restore_opts.keep_both */
    int wiped;                 /* a drive looks wiped (bd_drives_wiped) */
    int name_offline;          /* one version: a file on drives not plugged in says which (restore-version) */
    char day[16];              /* the day the restore started, for a name beside another file */
    int64_t max_file;          /* the biggest file the file system there holds, or -1 */
    int stop_errno;            /* the restore stopped, nothing can be written there: why */
    int holes;                 /* the file system there keeps holes in files */
    sqlite3_stmt *traits;      /* TRAITS_SQL */
    int64_t no_room;           /* files that did not fit there: the rest is restored (critique 0.26.0, 32) */
    int grouped;               /* files are flushed in groups (restore_settle), not one by one */
    restore_pending *pending;  /* written, waiting for their group's flush */
    size_t npending, cappending;
    int64_t pending_bytes;
    int64_t group_ms;          /* when the group's first file was written */
    /* Small files, read ahead and written side by side (restore_small): */
    bd_crew *readers, *writers;
    bd_store *place;           /* what is known of the folders there */
    bd_settler *settler;
    struct restore_run_of *run, *writing, *writing_last;
    size_t nwriting, read_bytes, write_bytes;
    int64_t nqueued;           /* files with the writers (restore_small_put) */
    int over;                  /* what restore_file gave for one tried again, not 0 */
    int64_t *placed;           /* the files (nodes) of the group that are in their places now (restore_placed); NULL: not noted */
    size_t nplaced, capplaced;
    char *link_free;           /* a folder with no link on the way to it, the last looked at */
    restore_there *there;      /* found already there, waiting for their group's flush */
    size_t nthere, capthere;
    char *link_said;           /* the last link named by restore_link_in_way */
    bd_held_folder *held;      /* dest_root, held open: the disk the files go to (NULL: could not be) */
    char dest_volume[1024];    /* its volume (bd_drive_volume_key), "" not known */
    int dest_gone;             /* the disk they go to went away: the restore stopped */
    int then;                  /* the files as they were at a date (before_ms) */
    int64_t no_copy;           /* files no drive holds a good copy of, the first NO_COPY_NAMED of them named */
    int dest_made;             /* its folder was made by this restore */
    char **made;               /* the folders made, for their marks at the end (restore_folder_attrs) */
    size_t nmade, capmade;
} restore_run;

/* Has the disk the files go to gone away (unplugged; another is in its
 * place)? Then nothing more is written: every file after would fail for no
 * reason the system gives, or land on the disk under its mount point. */
static int restore_dest_gone(restore_run *r)
{
    char now[sizeof(r->dest_volume)];
    bd_stat_t st;
    if (r->dest_gone || !r->dest_root[0]) return r->dest_gone;
    int there = bd_stat(r->dest_root, &st) == 0 && st.is_dir;
    if (!there || (r->held && !bd_held_there(r->held))) r->dest_gone = 1;
    else if (r->dest_volume[0] && bd_drive_volume_key(r->dest_root, now, sizeof(now)) == 0 && strcmp(now, r->dest_volume) != 0)
        r->dest_gone = 1;
    return r->dest_gone;
}

/* bd_mkdirs for a folder where the files go, the folders it makes kept in
 * r->made. Never the folder they all go in, which is there from the start:
 * gone with its disk, it would be made again on the disk under its mount
 * point. */
static int restore_mkdirs(restore_run *r, const char *dir)
{
    bd_stat_t st;
    size_t from = r->nmade;
    if (bd_stat(dir, &st) == 0 && st.is_dir) return 0;
    if (restore_dest_gone(r)) return -1;
    /* Those that are not there, from it up. */
    char *p = bd_strdup(dir);
    while (p && *p && strlen(p) > strlen(r->dest_root) && bd_stat(p, &st) != 0) {
        if (r->nmade == r->capmade) {
            size_t cap = r->capmade ? r->capmade * 2 : 64;
            char **v = realloc(r->made, cap * sizeof(*v));
            if (!v) break;
            r->made = v;
            r->capmade = cap;
        }
        if (!(r->made[r->nmade] = bd_strdup(p))) break;
        r->nmade++;
        if (!path_up(p)) break;
    }
    free(p);
    errno = 0;
    int rc = r->held ? bd_held_mkdirs(r->held, dir) : bd_mkdirs(dir), e = errno;
    if (rc != 0) restore_dest_gone(r);
    while (rc != 0 && r->nmade > from) free(r->made[--r->nmade]);
    errno = e;
    return rc;
}

static int cmp_text(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The first folder on the way from root to path (below root, not path
 * itself) that is a link or a junction to somewhere else, in a new string;
 * NULL if none. A restore writes nothing through one, so nothing lands
 * outside the folder chosen, or in a backup root (critique 0.23.0,
 * U112). */
static char *link_on_way(const char *root, const char *path, int *is_file);

char *bd_link_on_way(const char *root, const char *path)
{
    int is_file = 0;
    char *link = link_on_way(root, path, &is_file);
    if (!is_file) return link;
    free(link);
    return NULL;
}

static char *link_on_way(const char *root, const char *path, int *is_file)
{
    if (is_file) *is_file = 0;
    size_t rl = root ? strlen(root) : 0;
    if (!rl || strncmp(root, path, rl) != 0) return NULL;
    char *p = bd_strdup(path);
    if (!p) return NULL;
    for (size_t i = rl + 1; p[i]; i++) {
        if (p[i] != '/' && p[i] != '\\') continue;
        char c = p[i];
        p[i] = '\0';
        bd_stat_t st;
        int there = bd_stat_ex(p, &st) == 0;
        if (there && st.is_link) return p;
        /* A file where a folder must go (critique 0.23.0, U129). */
        if (there && is_file && !st.is_dir) {
            *is_file = 1;
            return p;
        }
        p[i] = c;
    }
    free(p);
    return NULL;
}

/* A file not restored for a link on its way (link_on_way): counted, and
 * each link named once. 1 if there is one. */
static int restore_link_in_way(restore_run *r, const char *dest, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    int is_file = 0;
    char *link = link_on_way(r->dest_root, dest, &is_file);
    if (!link) return 0;
    stats->files_link++;
    if (!r->link_said || strcmp(r->link_said, link) != 0) {
        if (is_file)
            bd_logf(log, log_ctx, "%s is a file where a folder must go: nothing is restored into it, so what goes in it is left "
                    "alone. Move the file aside and restore again", link);
        else
            bd_logf(log, log_ctx, "%s is a link (or junction) to another folder: nothing is restored through it, so what goes in it is "
                    "left alone. Restore into another folder, or take the link away first", link);
        free(r->link_said);
        r->link_said = link;
    } else
        free(link);
    return 1;
}

/* Is the file at dest (st) known to be the version restored: an earlier
 * run of this restore compared it by checksum or wrote it, and its size,
 * modified time and change time are the same since. */
static int checked_has(restore_run *r, const restore_file_item *it, const char *dest, const bd_stat_t *st)
{
    if (!r->checked || !r->checked_any || !it->node_id) return 0;
    sqlite3_reset(r->checked);
    sqlite3_bind_int64(r->checked, 1, it->node_id);
    sqlite3_bind_int64(r->checked, 2, it->version_id);
    sqlite3_bind_int64(r->checked, 3, st->size);
    sqlite3_bind_int64(r->checked, 4, st->mtime_ns);
    sqlite3_bind_int64(r->checked, 5, checked_ctime(dest, st));
    int has = sqlite3_step(r->checked) == SQLITE_ROW;
    sqlite3_reset(r->checked);
    return has;
}

/* Note that dest holds the version now, with the size, modified time and
 * change time it has; written by checked_flush. */
static void note_checked(restore_run *r, const restore_file_item *it, const char *dest, const bd_settle_item *known)
{
    bd_stat_t st;
    if (!r->checked || !it->node_id) return;
    if (known && known->known && known->ctime_ns) {
        memset(&st, 0, sizeof(st));
        st.size = known->size;
        st.mtime_ns = known->mtime_ns;
        st.ctime_ns = known->ctime_ns;
    } else if (bd_stat(dest, &st) != 0 || !st.is_file) {
        return;
    }
    if (r->nrows == r->caprows) {
        size_t n = r->caprows ? r->caprows * 2 : 256;
        restore_checked_row *v = realloc(r->rows, n * sizeof(*v));
        if (!v) return; /* only not noted: compared again next time */
        r->rows = v;
        r->caprows = n;
    }
    restore_checked_row *w = &r->rows[r->nrows++];
    w->node_id = it->node_id;
    w->version_id = it->version_id;
    w->size = st.size;
    w->mtime_ns = st.mtime_ns;
    w->ctime_ns = checked_ctime(dest, &st);
}

static void checked_flush(bd_catalog *cat, restore_run *r)
{
    if (!r->nrows) return;
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR REPLACE INTO restore_checked(node_id, version_id, size, mtime_ns, ctime_ns) VALUES(?,?,?,?,?)",
                           -1, &u, NULL) == SQLITE_OK) {
        int txn = sqlite3_get_autocommit(cat->db) && bd_exec(cat, "BEGIN") == 0;
        for (size_t i = 0; i < r->nrows; i++) {
            sqlite3_bind_int64(u, 1, r->rows[i].node_id);
            sqlite3_bind_int64(u, 2, r->rows[i].version_id);
            sqlite3_bind_int64(u, 3, r->rows[i].size);
            sqlite3_bind_int64(u, 4, r->rows[i].mtime_ns);
            sqlite3_bind_int64(u, 5, r->rows[i].ctime_ns);
            sqlite3_step(u);
            sqlite3_reset(u);
        }
        bd_txn_end(cat, txn, 1);
        sqlite3_finalize(u);
    }
    r->nrows = 0;
}

int bd_restored_there(bd_catalog *cat, int64_t node_id, int64_t version_id, const char *path)
{
    sqlite3_stmt *q;
    bd_stat_t st;
    if (bd_stat(path, &st) != 0 || !st.is_file || sqlite3_prepare_v2(cat->db, CHECKED_SQL, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, node_id);
    sqlite3_bind_int64(q, 2, version_id);
    sqlite3_bind_int64(q, 3, st.size);
    sqlite3_bind_int64(q, 4, st.mtime_ns);
    sqlite3_bind_int64(q, 5, checked_ctime(path, &st));
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

/* A restore with nothing left to do: what is known of its files is kept while
 * the program runs, in a table of the same name that SQLite finds first, and
 * the database holds it no more. */
static void checked_finished(bd_catalog *cat)
{
    int began = bd_txn_begin(cat);
    int ok = bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS restore_checked(node_id INTEGER PRIMARY KEY, version_id INTEGER NOT NULL,"
                          " size INTEGER NOT NULL, mtime_ns INTEGER NOT NULL, ctime_ns INTEGER)") == 0 &&
             bd_exec(cat, "INSERT OR REPLACE INTO temp.restore_checked SELECT node_id, version_id, size, mtime_ns, ctime_ns FROM main.restore_checked") == 0 &&
             bd_exec(cat, "DELETE FROM main.restore_checked") == 0 && bd_exec(cat, "DELETE FROM settings WHERE key='restore_checked_ms'") == 0;
    bd_txn_end(cat, began, ok);
}

/* A restore begins: in the database again, for going on with it. */
static int checked_begin(bd_catalog *cat)
{
    if (bd_exec(cat, RESTORE_TABLES) != 0 || checked_table_ctime(cat) != 0) return -1;
    if (!one_row(cat, "SELECT 1 FROM temp.sqlite_master WHERE name='restore_checked' AND ?1", 1)) return 0;
    int began = bd_txn_begin(cat);
    int ok = bd_exec(cat, "INSERT OR REPLACE INTO main.restore_checked(node_id, version_id, size, mtime_ns, ctime_ns)"
                          " SELECT node_id, version_id, size, mtime_ns, ctime_ns FROM temp.restore_checked") == 0 &&
             bd_exec(cat, "DROP TABLE temp.restore_checked") == 0;
    return bd_txn_end(cat, began, ok);
}

void bd_restore_checked_clear(bd_catalog *cat)
{
    /* A table never made has nothing to forget. */
    bd_exec(cat, "DROP TABLE IF EXISTS temp.restore_checked");
    bd_exec(cat, "DELETE FROM main.restore_checked; DELETE FROM settings WHERE key IN ('restore_checked_for','restore_checked_ms')");
}

static int read_back_of(bd_catalog *cat, int64_t node_id, const char *hash, int64_t size, struct bd_store **store)
{
    sqlite3_stmt *q;
    int right = 0;
    if (sqlite3_prepare_v2(cat->db, node_id ?
                           "SELECT c.path_on_media, c.media_id, (c.encrypted<>0 OR m.encrypted<>0) AS sealed FROM versions v JOIN copies c ON c.version_id=v.id"
                           " JOIN temp.connected k ON k.media_id=c.media_id JOIN media m ON m.id=c.media_id"
                           " WHERE v.node_id=?3 AND v.hash=?1 AND v.size=?2 AND c.state='ok' ORDER BY sealed, c.media_id" :
                           "SELECT c.path_on_media, c.media_id, (c.encrypted<>0 OR m.encrypted<>0) AS sealed FROM versions v JOIN copies c ON c.version_id=v.id"
                           " JOIN temp.connected k ON k.media_id=c.media_id JOIN media m ON m.id=c.media_id"
                           " WHERE v.hash=?1 AND v.size=?2 AND c.state='ok' ORDER BY sealed, c.media_id", -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(q, 1, hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, size);
    if (node_id) sqlite3_bind_int64(q, 3, node_id);
    while (!right && bd_row(cat, q)) {
        const char *rel = (const char *)sqlite3_column_text(q, 0);
        int64_t media = sqlite3_column_int64(q, 1);
        int sealed = sqlite3_column_int(q, 2), temp = 0;
        char *path = NULL, have[BD_HASH_HEX_LEN + 1];
        if (!rel || !bd_stored_path_safe(rel) || (sealed && !cat->have_key)) continue;
        if (!*store || (*store)->media_id != media) {
            bd_store_close(*store);
            *store = bd_store_open(cat, media);
        }
        if (*store && bd_store_fetch(*store, rel, &path, &temp) == 0) {
            right = bd_hash_copy_fresh(path, sealed ? cat->key : NULL, have, NULL) == 0 && strcmp(have, hash) == 0;
            bd_store_release(path, temp);
        }
    }
    sqlite3_finalize(q);
    return right;
}

int bd_read_back_somewhere(bd_catalog *cat, int64_t node_id, const char *hash, int64_t size, struct bd_store **store)
{
    return (node_id && read_back_of(cat, node_id, hash, size, store)) || read_back_of(cat, 0, hash, size, store);
}

/* Cut the last name off the path p, in place ("C:\a\b" to "C:\a", "/a"
 * to "/"). 0 when p is the top already. */
static int path_up(char *p)
{
    size_t n = strlen(p);
    while (n > 1 && (p[n - 1] == '/' || p[n - 1] == '\\') && !(n == 3 && p[1] == ':')) p[--n] = '\0';
    char *x = strrchr(p, '/'), *y = strrchr(p, '\\');
    char *cut = !x ? y : !y ? x : x > y ? x : y;
    if (!cut || cut[1] == '\0') return 0;
    if (cut == p || (cut == p + 2 && p[1] == ':')) cut[1] = '\0'; /* keep "/" or "C:\\" */
    else *cut = '\0';
    return 1;
}

/* path, or the nearest folder above it that is there; NULL if none is. */
static char *nearest_folder(const char *path)
{
    /* As a full path: a name alone ("out") is in the current folder. */
    char *p = path && *path ? bd_full_path(path) : NULL;
    for (int tries = 0; p && tries < 256; tries++) {
        bd_stat_t st;
        if (bd_stat(p, &st) == 0 && st.is_dir) return p;
        if (!path_up(p)) break;
    }
    free(p);
    return NULL;
}

const char *bd_test_dest_fs_name = NULL;

/* The biggest file the file system where a restore writes holds, or -1
 * for no known limit (FAT32 holds files up to 4 GiB less one byte). */
static int64_t dest_file_limit(const char *dest_root)
{
    char fs[64] = "";
    if (bd_test_dest_fs_name) {
        snprintf(fs, sizeof(fs), "%s", bd_test_dest_fs_name);
    } else {
        char *dir = nearest_folder(dest_root);
        if (!dir || bd_fs_name(dir, fs, sizeof(fs)) != 0) fs[0] = '\0';
        free(dir);
    }
    if (!fs[0] || !fs_is_fat(fs)) return -1;
    return bd_test_fat_limit > 0 ? bd_test_fat_limit : FAT_MAX_FILE;
}

/* Whether files restored to dest_root can have holes. */
static int dest_keeps_holes(const char *dest_root)
{
    char *dir = nearest_folder(dest_root);
    int keeps = dir && bd_drive_keeps_holes(dir);
    free(dir);
    return keeps;
}

/* After a file could not be written where a restore writes: can a new file
 * be made there at all (in dest_root, or the nearest folder above it)? It
 * tells a folder or file that refuses it from a disk that refuses
 * everything. *werr gets why not. */
static int dest_writable(const char *dest_root, int *werr)
{
    *werr = 0;
    if (bd_test_dest_read_only) {
        *werr = EROFS;
        return 0;
    }
    char *dir = nearest_folder(dest_root);
    char *base = dir ? bd_path_join(dir, "brodalf-write-test") : NULL;
    free(dir);
    if (!base) return 1; /* cannot tell */
    /* Made new (never a file already there, which may be the user's), and
     * only the file made here is removed. */
    char *probe = NULL;
    errno = 0;
    FILE *f = new_temp(base, &probe);
    free(base);
    if (!f && errno == ENOMEM) return 1; /* cannot tell */
    int ok = f != NULL;
    if (!f) *werr = errno;
    if (f && fclose(f) != 0) {
        ok = 0;
        *werr = errno;
    }
    if (f) bd_remove(probe);
    free(probe);
    return ok;
}

static int disk_full(int e)
{
#ifdef EDQUOT
    if (e == EDQUOT) return 1;
#endif
    return e == ENOSPC;
}

/* Why a file could not be written where it goes, in plain words. */
static const char *dest_error_text(int e, char *buf, size_t cap)
{
    if (disk_full(e)) return "the disk is full";
    switch (e) {
    case EROFS: return "the disk is read-only";
    case EACCES:
    case EPERM: return "no permission to write there, or the disk is write-protected";
    case EINVAL: return "the system does not take that name";
    case ENOTDIR:
    case EEXIST: return "a file is where a folder must go";
    case EFBIG: return "the file is too big for that disk's file system";
    case ENAMETOOLONG: return "the path there is too long";
    case EIO: return "the disk gave an error";
    /* A drive unplugged as it was written to (full pass 0.23.0, U52). */
    case ENOENT:
    case ENODEV:
    case ENXIO: return "the folder it goes in is not there: the drive may have been unplugged";
    case 0: return "the system did not say why";
    default: snprintf(buf, cap, "the system gave error %d", e); return buf;
    }
}

/* dest's name with " (restored <day>)" before its extension, and from the
 * second on a number after the day: "a.txt" as "a (restored 2026-11-27).txt",
 * then "a (restored 2026-11-27 2).txt". */
static char *beside_path(const char *dest, const char *day, int n)
{
    char tag[64];
    if (n > 1) snprintf(tag, sizeof(tag), " (restored %s %d)", day, n);
    else snprintf(tag, sizeof(tag), " (restored %s)", day);
    return bd_name_with(dest, tag, "");
}

/* Today, as such a name gives it. */
static void beside_day(char *day, size_t cap)
{
    time_t now = (time_t)(bd_now_ms() / 1000);
    struct tm tm;
#ifdef _WIN32
    int have_tm = localtime_s(&tm, &now) == 0;
#else
    int have_tm = localtime_r(&now, &tm) != NULL;
#endif
    if (!have_tm || strftime(day, cap, "%Y-%m-%d", &tm) == 0) snprintf(day, cap, "today");
}

/* With keep_both, where a file goes beside another already at dest: the
 * first free name beside_path gives. *there is set instead when one of
 * them holds this very file already (an earlier run put it there), and
 * that one's name comes back. NULL: none is free, or out of memory. */
static char *find_beside(const char *day, const char *hash, int64_t size, const char *dest, int *there)
{
    *there = 0;
    for (int n = 1; n <= 99; n++) {
        char *b = beside_path(dest, day, n);
        if (!b) return NULL;
        bd_stat_t st;
        if (bd_stat(b, &st) != 0) return b;
        char have[BD_HASH_HEX_LEN + 1];
        if (hash && st.is_file && st.size == size && bd_hash_file(b, NULL, have, NULL) == 0 && strcmp(have, hash) == 0) {
            *there = 1;
            return b;
        }
        free(b);
    }
    return NULL;
}

bd_status bd_restore_nothing_get(bd_catalog *cat, int64_t source_id, const char *rel, bd_restore_nothing *out)
{
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(n.deleted<>0 AND n.left_out=0),0),"
                           " COALESCE(MIN((SELECT MIN(v.first_seen_ms) FROM versions v WHERE v.node_id=n.id)),0),"
                           " (SELECT COUNT(*) FROM sources s WHERE s.active<>0 AND s.last_scan_ms IS NULL AND (?1=0 OR s.id=?1))"
                           " FROM nodes n WHERE n.is_dir=0 AND (?1=0 OR n.source_id=?1)"
                           " AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/')",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "look for files to restore");
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, rel ? rel : "", -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        out->files = sqlite3_column_int64(q, 0);
        out->files_deleted = sqlite3_column_int64(q, 1);
        out->first_seen_ms = sqlite3_column_int64(q, 2);
        out->roots_not_scanned = sqlite3_column_int64(q, 3);
    }
    sqlite3_finalize(q);
    return BD_OK;
}

char *bd_restore_beside_name(bd_catalog *cat, int64_t version_id, const char *dest)
{
    char day[32], *hash = NULL, *b;
    int64_t size = 0;
    int there = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT hash, size FROM versions WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, version_id);
        if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0)) {
            hash = bd_strdup((const char *)sqlite3_column_text(q, 0));
            size = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    beside_day(day, sizeof(day));
    b = find_beside(day, hash, size, dest, &there);
    free(hash);
    return b;
}

static void note_no_room(bd_catalog *cat, const char *target);

/* A file that comes back as an older version (restored now, or found
 * already there by a run before): counted and said, every run (critique
 * 0.25.0, 16). */
static void restore_say_older(int wiped, int older, int newer_had_copies, const char *dest, const char *when, bd_restore_stats *stats,
                              bd_log_fn log, void *log_ctx)
{
    if (!older) return;
    stats->files_older_version++;
    if (newer_had_copies == 1) stats->files_older_damaged++;
    if (newer_had_copies == 2) stats->files_older_retired++; /* critique 0.26.0, 6 */
    if (newer_had_copies == 3) stats->files_older_unread++;
    bd_logf(log, log_ctx, "%s: restored the version from %s; the newer one %s", dest, when ? when : "before",
            newer_had_copies == 3   ? "could not be read by any scan, so it was never backed up"
            : newer_had_copies == 2 ? wiped ? "is only on drives marked lost or broken, or found wiped"
                                            : "is only on drives marked lost or broken"
            : newer_had_copies    ? "has no good copy to restore from"
                                  : "was never backed up");
}

/* The file is where it goes, and on the disk: what is said of it goes by this alone. */
static void restore_placed(restore_run *r, int64_t node_id)
{
    if (r->nplaced < r->capplaced) r->placed[r->nplaced++] = node_id;
}

static int by_int64(const void *a, const void *b)
{
    const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

/* Count a file restored: it has its own name now, on the disk. */
static void restore_count(restore_run *r, const restore_pending *p, const bd_settle_item *known, bd_restore_stats *stats,
                          bd_log_fn log, void *log_ctx)
{
    stats->files_restored++;
    restore_placed(r, p->node_id);
    stats->bytes_restored += p->bytes;
    /* Read-only, hidden, executable as the file was: last, as a read-only
     * file cannot be flushed by its name. */
    if (p->attrs && !(p->file.st.is_file && p->file.st.attrs == p->attrs)) bd_set_attrs(p->target, p->attrs);
    if (p->beside) {
        stats->files_beside++;
        bd_logf(log, log_ctx, "another file is already at %s, so it was restored beside it as %s", p->dest, p->target);
    } else {
        restore_file_item it;
        memset(&it, 0, sizeof(it));
        it.version_id = p->version_id;
        it.node_id = p->node_id;
        note_checked(r, &it, p->target, known);
    }
    if (p->label) bd_logf(log, log_ctx, "restored %s from the copy on \"%s\"", p->target, p->label);
    restore_say_older(r->wiped, p->older, p->newer_had_copies, p->dest, p->when, stats, log, log_ctx);
}

/* Something else turned up at the file's name while it was written: the
 * temp file goes, the other is left alone and listed. 2. */
static int restore_beaten(bd_catalog *cat, const restore_pending *p, bd_restore_stats *stats)
{
    bd_remove(p->tmp);
    bd_stat_t now;
    if (bd_stat(p->target, &now) != 0) return -2;
    stats->files_conflict++;
    note_conflict(cat, p->version_id, p->source_name, p->rel, p->target, p->size, p->mtime, &now);
    return 2;
}

/* Give a file written, checked and flushed under its temp name its own
 * name, and count it. 0 done; 2 something else appeared there meanwhile
 * (left alone and listed), or it has its name but the disk did not
 * confirm it (counted as failed, said); -2 it cannot be written there
 * (*werr: why). The temp file is gone after, in every case. */
static int restore_take_name(bd_catalog *cat, restore_run *r, const restore_pending *p, bd_restore_stats *stats,
                             bd_log_fn log, void *log_ctx, int *werr)
{
    errno = 0;
    int rc = bd_rename_noreplace(p->tmp, p->target);
    if (rc == -2) {
        /* It has its name, but the disk did not confirm it: not counted
         * (failed, said), and the next run of the same restore finds it
         * there and compares it. Nothing more to do here. */
        stats->files_failed++;
        stats->files_not_confirmed++;
        bd_logf(log, log_ctx, "%s is back, but the disk did not confirm that it lasts: a power cut soon could undo it; restore again to make sure", p->target);
        return 2;
    }
    if (rc != 0) {
        *werr = errno;
        return restore_beaten(cat, p, stats);
    }
    restore_count(r, p, NULL, stats, log, log_ctx);
    return 0;
}

static void restore_pending_free(restore_pending *p)
{
    if (p->file.h > 0) bd_new_file_close(&p->file);
    free(p->tmp);
    free(p->target);
    free(p->dest);
    free(p->hash);
    free(p->source_name);
    free(p->rel);
    free(p->when);
    free(p->label);
    memset(p, 0, sizeof(*p));
}

static char *dup_or_null(const char *s, int *nomem)
{
    char *d = s ? bd_strdup(s) : NULL;
    if (s && !d) *nomem = 1;
    return d;
}

/* Keep a copy of p (whose strings belong to the caller) until its group is
 * flushed. -1: out of memory, nothing kept. */
static int pending_push(restore_run *r, const restore_pending *p)
{
    if (r->npending == r->cappending) {
        size_t n = r->cappending ? r->cappending * 2 : 64;
        restore_pending *v = realloc(r->pending, n * sizeof(*v));
        if (!v) return -1;
        r->pending = v;
        r->cappending = n;
    }
    int nomem = 0;
    restore_pending q = *p;
    q.tmp = dup_or_null(p->tmp, &nomem);
    q.target = dup_or_null(p->target, &nomem);
    q.dest = dup_or_null(p->dest, &nomem);
    q.hash = dup_or_null(p->hash, &nomem);
    q.source_name = dup_or_null(p->source_name, &nomem);
    q.rel = dup_or_null(p->rel, &nomem);
    q.when = dup_or_null(p->when, &nomem);
    q.label = dup_or_null(p->label, &nomem);
    if (nomem) {
        restore_pending_free(&q);
        return -1;
    }
    if (!r->npending) r->group_ms = bd_now_ms();
    r->pending[r->npending++] = q;
    r->pending_bytes += p->size;
    return 0;
}

/* Is the group of files waiting for their flush big enough to flush? */
static int pending_full(const restore_run *r)
{
    return r->npending >= (size_t)group_files() || r->pending_bytes >= SYNC_BYTES || r->nthere >= BATCH ||
           (r->npending && (r->npending & 15) == 0 && bd_now_ms() - r->group_ms >= GROUP_MS);
}

/* Keep a file found already there until its group is flushed. -1: out of
 * memory, nothing kept. */
static int there_push(restore_run *r, const restore_file_item *it, const char *path, int note)
{
    if (r->nthere == r->capthere) {
        size_t n = r->capthere ? r->capthere * 2 : 64;
        restore_there *v = realloc(r->there, n * sizeof(*v));
        if (!v) return -1;
        r->there = v;
        r->capthere = n;
    }
    char *p = bd_strdup(path);
    if (!p) return -1;
    restore_there *t = &r->there[r->nthere++];
    t->path = p;
    t->node_id = it->node_id;
    t->version_id = it->version_id;
    t->note = note;
    return 0;
}

/* Count the files found already there, once their data, their names and
 * the folders above them (up to where the files go) are on the disk: one
 * may not be (a restore cut short before its flush, a file copied there
 * moments before), and would be lost at a power cut. One that cannot be
 * opened to write (read-only, or on a disk that is, or in use) was not
 * written moments before by anyone who could: it counts as it is. One the
 * disk does not confirm is not counted: the next run of the same restore
 * compares it again. */
static void there_settle(restore_run *r, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    size_t n = r->nthere;
    if (!n) return;
    char **paths = malloc(n * sizeof(*paths));
    int *failed = calloc(n, sizeof(*failed));
    if (paths && failed) {
        for (size_t i = 0; i < n; i++) paths[i] = r->there[i].path;
        bd_fsync_paths(paths, n, failed);
    } else if (failed) {
        for (size_t i = 0; i < n; i++) bd_fsync_paths(&r->there[i].path, 1, &failed[i]);
    }
    if (failed && bd_test_found_flush_errno)
        for (size_t i = 0; i < n; i++) failed[i] = bd_test_found_flush_errno;
    /* The folders above them may be ones a restore that was stopped made:
     * as found_settle, the volume flushed whole where it keeps no log. */
    if (failed && r->dest_root[0] && bd_fsync_volume(r->dest_root) < 0)
        for (size_t i = 0; i < n; i++)
            if (!failed[i]) failed[i] = EIO;
    folder_list done;
    memset(&done, 0, sizeof(done));
    for (size_t i = 0; i < n; i++) {
        restore_there *t = &r->there[i];
        int e = failed ? failed[i] : ENOMEM;
        int as_is = e == EACCES || e == EPERM || e == EROFS;
        if (!e) {
            char *dir = parent_folder(t->path);
            if (!dir || folders_up_last(dir, r->dest_root, &done) != 0) e = EIO;
            free(dir);
        }
        if (!e || as_is) {
            stats->files_already_there++;
            restore_placed(r, t->node_id);
            if (t->note) {
                restore_file_item it;
                memset(&it, 0, sizeof(it));
                it.node_id = t->node_id;
                it.version_id = t->version_id;
                note_checked(r, &it, t->path, NULL);
            }
        } else {
            stats->files_failed++;
            stats->files_not_confirmed++;
            bd_logf(log, log_ctx, "%s is already there, but the disk did not confirm that it lasts: a power cut soon could undo it; "
                    "restore again to make sure", t->path);
        }
        free(t->path);
        t->path = NULL;
    }
    folder_list_free(&done);
    free(paths);
    free(failed);
    r->nthere = 0;
}

/* A file found already there now (compared by checksum): kept until its
 * group is flushed, or with files flushed one by one, flushed now. */
static void restore_found_there(restore_run *r, const restore_file_item *it, const char *path, int note,
                                bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    if (there_push(r, it, path, note) != 0) {
        stats->files_failed++;
        bd_logf(log, log_ctx, "%s is already there, but there is not enough memory to make sure it is on the disk; restore again",
                path);
        return;
    }
    if (!r->grouped) there_settle(r, stats, log, log_ctx);
}

/* What became of the files so far: each is one of these, or waits (restore_waiting). */
static int64_t restore_outcomes(const bd_restore_stats *s)
{
    return s->files_restored + s->files_already_there + s->files_conflict + s->files_failed + s->files_no_copy + s->files_need_passphrase + s->files_offline + s->files_link +
           s->files_left_out_there;
}

/* The files on their way: written, or found there, and not flushed yet. */
static int64_t restore_waiting(const restore_run *r) { return (int64_t)(r->npending + r->nthere) + r->nqueued; }

/* A file of which nothing above says what became of it: BRODALF's own mistake, which is
 * never to pass for a restore that brought everything. */
static void restore_unaccounted(const char *name, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    stats->files_unaccounted++;
    bd_logf(log, log_ctx, "%s was to come back, and BRODALF cannot say what became of it: take it as not restored", name);
}

/* Flush the files written and checked since the last flush, all at once,
 * then give each its own name, in the order they were written. Flushing
 * many small files together instead of one by one is much faster, and no
 * file takes its name before its data is on the disk: until then it is
 * only a temp file, which the next run of the same restore writes again.
 * 0 go on; 3 nothing can be written where the files go (r->stop_errno
 * says why): the restore stops. */
static int restore_writes_over(bd_catalog *cat, restore_run *r, size_t keep, bd_restore_stats *stats, bd_log_fn log, void *log_ctx);
static void restore_small_end(restore_run *r);

static int restore_settle(bd_catalog *cat, restore_run *r, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    int over = restore_writes_over(cat, r, 0, stats, log, log_ctx);
    if (over) r->over = over; /* the job stopped, or a drive went: told by the loop once this group is settled */
    if ((r->nthere || r->npending) && restore_dest_gone(r)) return 3; /* restore_run_end lets go of them */
    there_settle(r, stats, log, log_ctx);
    size_t n = r->npending;
    if (!n) return 0;
    bd_settle_item *v = calloc(n, sizeof(*v));
    for (size_t i = 0; i < n && v; i++) {
        v[i].from = r->pending[i].tmp;
        v[i].to = r->pending[i].target;
        v[i].file = &r->pending[i].file;
    }
    if (v) bd_settle_new(r->settler, v, n, bd_option_get(cat, "low_priority"));
    int result = 0;
    for (size_t i = 0; i < n; i++) {
        restore_pending *p = &r->pending[i];
        int got = v ? v[i].result : 9;
        int w = v ? v[i].err : 0, rc;
        const int64_t told = restore_outcomes(stats);
        if (!v) {
            /* No memory for the group: one by one. */
            bd_new_file_close(&p->file);
            bd_fsync_paths(&p->tmp, 1, &w);
            if (w) got = -1;
        }
        if (got == 9) {
            rc = restore_take_name(cat, r, p, stats, log, log_ctx, &w);
        } else if (got == 0) {
            restore_count(r, p, &v[i], stats, log, log_ctx);
            rc = 0;
        } else if (got == 1) {
            rc = restore_beaten(cat, p, stats);
        } else if (got == -2) {
            /* It has its name, but the disk did not say the name lasts. It
             * stays, and is not counted: the next run of the same restore
             * compares it. */
            stats->files_failed++;
            stats->files_not_confirmed++;
            bd_logf(log, log_ctx, "%s is back, but the disk did not confirm that it lasts: a power cut soon could undo it; restore again to make sure", p->target);
            w = EIO;
            rc = 3;
        } else {
            /* Its data may not be on the disk: the temp file goes. */
            bd_remove(p->tmp);
            rc = -2;
        }
        if (!w) w = EIO;
        if (rc == 3) {
            int w2 = 0;
            if (!result && !dest_writable(r->dest_root, &w2)) {
                r->stop_errno = w2 ? w2 : w;
                result = 3;
            }
        } else if (rc == -2 && restore_dest_gone(r)) {
            result = 3; /* said once, for all that is left */
        } else if (rc == -2) {
            stats->files_failed++;
            stats->files_cannot_write++;
            char buf[96];
            bd_logf(log, log_ctx, "cannot write %s: %s. It was not restored", p->target, dest_error_text(w, buf, sizeof(buf)));
            int w2 = 0;
            if (r->grouped && disk_full(w)) {
                r->no_room++; /* those that do fit go on */
                note_no_room(cat, p->target);
            } else if (!result && (disk_full(w) || w == EROFS)) {
                r->stop_errno = w;
                result = 3;
            } else if (!result && !dest_writable(r->dest_root, &w2)) {
                r->stop_errno = w2 ? w2 : w;
                result = 3;
            }
        }
        if (!result && restore_outcomes(stats) != told + 1) restore_unaccounted(p->target, stats, log, log_ctx);
        restore_pending_free(p);
    }
    free(v);
    r->npending = 0;
    r->pending_bytes = 0;
    return result;
}

typedef struct {
    char *rel, *label;
    int64_t copy_id, media_id;
    int sealed;
    int rank; /* in temp.same_copies; -1: a copy of the file's own */
} restore_copy;

/* Restore one version to dest. Its good copies on the connected drives and
 * extra places are tried in the order of FIND_COPY_SQL until one reads back
 * with the right checksum; one found damaged or missing on the way is
 * marked so (when the job ends, if its drive is still there) and the next
 * is tried. When none here reads back right, it waits for another drive
 * that holds a good copy (offline, the log names it) or for the
 * passphrase. Never writes over anything: a file already there with the
 * right contents is left as it is (already there), any other file there
 * is left alone and listed (bd_list_restore_conflicts), or with keep_both
 * this one is written beside it. A file that cannot be written where it
 * goes is the destination's fault, not the copy's: no other copy is tried.
 * 0 go on, 1 the job was stopped, 2 a drive went (unplugged or not
 * answering; it is r->gone_id), 3 nothing can be written where the
 * files go (the disk is full or read-only, r->stop_errno says why): the
 * restore stops. */
static sqlite3_stmt *same_contents_stmt(bd_catalog *cat, restore_run *r);

/* A file no drive holds a good copy of: named, the first NO_COPY_NAMED, and the others in the log file. */
#define NO_COPY_NAMED 20
/* SQL: node n, there now, was first found in a mass change not accepted yet. */
#define CAME_IN_CHANGE(n) BD_SQL_IN_ALARM(n, "(SELECT MIN(fv.first_job) FROM versions fv WHERE fv.node_id=" n ".id)")

/* SQL: node n is of root ?1 (0: any), and is ?2 or in it ('': all). */
#define IN_SCOPE(n) "(?1=0 OR " n ".source_id=?1) AND (?2='' OR " n ".rel_path=?2 OR substr(" n ".rel_path,1,length(?2)+1)=?2||'/')"

static int burst_keep_cb(void *ctx, const bd_changed_info *f)
{
    bd_catalog *cat = ctx;
    if (cat->burst_n % 1024 == 0) {
        int64_t *v = realloc(cat->burst, (cat->burst_n + 1024) * sizeof(*v));
        if (!v) return 1;
        cat->burst = v;
    }
    cat->burst[cat->burst_n++] = f->node_id;
    return 0;
}

/* cat->burst: the window asks about each folder selected, and looking for
 * them goes through every file. */
static bd_status burst_keep(bd_catalog *cat)
{
    if (cat->burst_at == cat->changes + 1) return BD_OK;
    int64_t count = 0;
    cat->burst_at = 0;
    cat->burst_n = 0;
    bd_status s = bd_list_earlier_burst(cat, burst_keep_cb, cat, &count);
    if (s == BD_OK && (int64_t)cat->burst_n != count) return BD_ERR_NOMEM;
    if (s == BD_OK) cat->burst_at = cat->changes + 1;
    return s;
}

bd_status bd_restore_hit_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_restore_hit *out)
{
    memset(out, 0, sizeof(*out));
    if (!one_row(cat, "SELECT 1 FROM alarms WHERE accepted_job IS NULL AND ?1 LIMIT 1", 1)) return BD_OK;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';
    sqlite3_stmt *q;
    /* The files changed in place, without or with a copy as they are now
     * (made of them by a backup to a drive that held none of them). */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COUNT(*), COALESCE(SUM(EXISTS(SELECT 1 FROM copies c WHERE c.version_id=n.current_version_id AND c.state='ok')),0)"
                           " FROM nodes n JOIN versions cv ON cv.id=n.current_version_id WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n")
                           " AND " IN_SCOPE("n") " AND " BD_SQL_IN_ALARM("n", "cv.first_job") " AND NOT " CURRENT_BACKED_UP("n")
                           " AND EXISTS(SELECT 1 FROM versions ov WHERE ov.node_id=n.id AND ov.id<>cv.id AND " BD_SQL_RESTORABLE_OWN("ov.id") ")", -1, &q, NULL) != SQLITE_OK) {
        free(prefix);
        return bd_fail_db(cat, "count the files of the change");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
    if (bd_row(cat, q)) {
        out->changed = sqlite3_column_int64(q, 0);
        out->as_now = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    bd_db_lock(cat);
    bd_status s = burst_keep(cat);
    if (s == BD_OK && sqlite3_prepare_v2(cat->db, "SELECT 1 FROM nodes n WHERE n.id=?3 AND " IN_SCOPE("n"), -1, &q, NULL) != SQLITE_OK)
        s = bd_fail_db(cat, "count the files of the change");
    if (s == BD_OK) {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
        for (size_t i = 0; i < cat->burst_n; i++) {
            sqlite3_bind_int64(q, 3, cat->burst[i]);
            if (sqlite3_step(q) == SQLITE_ROW) out->as_now++;
            sqlite3_reset(q);
        }
        sqlite3_finalize(q);
    }
    bd_db_unlock(cat);
    if (s != BD_OK) {
        free(prefix);
        return s;
    }
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT COALESCE(SUM(gone),0), COALESCE(SUM(NOT gone),0) FROM (SELECT n.deleted<>0 AS gone FROM nodes n WHERE n.is_dir=0"
                           " AND n.left_out=0 AND " BD_SQL_ACTIVE("n") " AND " IN_SCOPE("n")
                           " AND CASE WHEN n.deleted THEN n.since>" BD_SQL_ACCEPTED_JOB " AND " BD_SQL_IN_ALARM("n", "n.since")
                           "  AND EXISTS(SELECT 1 FROM versions av WHERE av.node_id=n.id AND " BD_SQL_RESTORABLE_OWN("av.id") ")"
                           "  ELSE " CAME_IN_CHANGE("n") " AND NOT EXISTS(SELECT 1 FROM versions av JOIN copies ac ON ac.version_id=av.id"
                           "   WHERE av.node_id=n.id) END)", -1, &q, NULL) != SQLITE_OK) {
        free(prefix);
        return bd_fail_db(cat, "count the files of the change");
    }
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
    if (bd_row(cat, q)) {
        out->gone = sqlite3_column_int64(q, 0);
        out->came = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    free(prefix);
    return BD_OK;
}

static int came_in_change(bd_catalog *cat, int64_t node_id)
{
    return one_row(cat, "SELECT 1 FROM nodes n WHERE n.id=?1 AND n.deleted=0 AND " CAME_IN_CHANGE("n"), node_id);
}

/* ---- Copies marked missing, damaged or unreadable, tried again --------------
 *
 * A mark says what a copy was when it was last looked at. The drive may have
 * been on a bad cable then, or a folder on it renamed and put back since. So
 * before a restore, its plan or a catch-up says that no good copy is left,
 * gives an older version, or asks for another drive, the marked copies on
 * the drives plugged in that would make a difference are read, each against
 * its checksum as any other. One that reads right counts again from then on. */

/* SQL: copy c went with a wipe (bd_media_erased) and was not found since: it
 * is known to be gone. */
#define WENT_WITH_WIPE(c)                                                                               \
    "(" c ".state='missing' AND EXISTS(SELECT 1 FROM jobs jw WHERE jw.media_id=" c ".media_id AND jw.kind='wiped'" \
    " AND jw.finished_ms>=COALESCE(" c ".last_quick_check_ms,0) AND jw.finished_ms>=COALESCE(" c ".last_full_check_ms,0)))"
/* SQL: version vid has a good copy on a drive plugged in. */
#define GOOD_HERE(vid)                                                                                  \
    "EXISTS(SELECT 1 FROM copies gc JOIN temp.connected gk ON gk.media_id=gc.media_id WHERE gc.version_id=" vid " AND gc.state='ok')"

/* What is read of one of them: temp.marked mk is its row. */
#define MARKED_COLS                                                                                     \
    "SELECT c.id, c.media_id, c.path_on_media, c.stored_size, (c.encrypted<>0 OR m.encrypted<>0), v.hash, k.root, c.state, m.label" \
    " FROM copies c JOIN temp.connected k ON k.media_id=c.media_id JOIN media m ON m.id=c.media_id JOIN versions v ON v.id=c.version_id WHERE c.id=?1"

/* The plan of a restore reads them for this long at most (ms), then says how
 * many are left for the restore to try; and one it read and found damaged is
 * not read again for a later plan until it changes, its drive is plugged in
 * again or this much time passed. */
#define MARKED_PLAN_MS 15000
#define MARKED_AGAIN_MS (10 * 60000)
#define MARKED_LARGE ((int64_t)4 << 20)

enum { MARKED_GOOD = 100, MARKED_LOCKED, MARKED_STOPPED, MARKED_GONE };

/* The copy at path (its size as stored_size): MARKED_GOOD, _LOCKED (it is
 * there, but needs the passphrase), _STOPPED, or a bd_copy_found. */
static int marked_read(bd_catalog *cat, const char *path, int64_t stored_size, int sealed, const char *expected, bd_stat_t *st)
{
    char hash[BD_HASH_HEX_LEN + 1];
    int rc = bd_stat_ex(path, st);
    if (rc < 0) return (int)bd_copy_why_unreadable(path);
    if (rc != 0 || !st->is_file) return BD_COPY_MISSING;
    if (st->size != stored_size) return BD_COPY_BAD;
    if (sealed && !cat->have_key) return MARKED_LOCKED;
    rc = bd_hash_copy_fresh(path, sealed ? cat->key : NULL, hash, NULL);
    if (rc == -4) return MARKED_STOPPED;
    if (rc == -1) return (int)bd_copy_why_unreadable(path);
    return rc == 0 && strcmp(hash, expected) == 0 ? MARKED_GOOD : BD_COPY_BAD;
}

/* A marked copy reads right: it counts again. 0, or -1. */
static int marked_good(bd_catalog *cat, int64_t copy_id, int64_t mtime_ns)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE copies SET state='ok', stored_mtime_ns=?2, last_quick_check_ms=?3, last_full_check_ms=?3 WHERE id=?1",
                           -1, &u, NULL) != SQLITE_OK)
        return -1;
    int own = bd_txn_begin(cat);
    sqlite3_bind_int64(u, 1, copy_id);
    sqlite3_bind_int64(u, 2, mtime_ns);
    sqlite3_bind_int64(u, 3, bd_now_ms());
    int ok = sqlite3_step(u) == SQLITE_DONE;
    sqlite3_finalize(u);
    /* One that reads well again is accepted no longer. */
    if (ok && sqlite3_prepare_v2(cat->db, "DELETE FROM copies_accepted WHERE copy_id=?1", -1, &u, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(u, 1, copy_id);
        ok = sqlite3_step(u) == SQLITE_DONE;
        sqlite3_finalize(u);
    }
    return bd_txn_end(cat, own, ok) == 0 && ok ? 0 : -1;
}

/* Read a marked copy, and note what it is now. As marked_read, or
 * MARKED_GONE when its drive went, which says nothing of the copy. since:
 * one read since then (bd_now_ms) and found damaged is not read again.
 * *bytes: what was read. */
static int marked_try(bd_catalog *cat, int64_t copy_id, int64_t since, int64_t *bytes)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, MARKED_COLS, -1, &q, NULL) != SQLITE_OK) return MARKED_GONE;
    sqlite3_bind_int64(q, 1, copy_id);
    if (!bd_row(cat, q)) {
        sqlite3_finalize(q);
        return MARKED_GONE;
    }
    int64_t media_id = sqlite3_column_int64(q, 1), size = sqlite3_column_int64(q, 3);
    const char *rel = (const char *)sqlite3_column_text(q, 2), *hash = (const char *)sqlite3_column_text(q, 5);
    const char *was = (const char *)sqlite3_column_text(q, 7);
    char *own = rel && hash && bd_stored_path_safe(rel) ? bd_media_catalog_dir(cat, (const char *)sqlite3_column_text(q, 6)) : NULL;
    char *path = own ? bd_sprintf("%s/%s", own, rel) : NULL;
    free(own);
    bd_stat_t st;
    memset(&st, 0, sizeof(st));
    int found = BD_COPY_MISSING, before = 0;
    if (path) {
        sqlite3_stmt *t;
        if (since > 0 && bd_stat(path, &st) == 0 &&
            sqlite3_prepare_v2(cat->db, "SELECT 1 FROM temp.marked_read WHERE copy_id=?1 AND size=?2 AND mtime_ns=?3 AND at_ms>=?4", -1, &t, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(t, 1, copy_id);
            sqlite3_bind_int64(t, 2, st.size);
            sqlite3_bind_int64(t, 3, st.mtime_ns);
            sqlite3_bind_int64(t, 4, since);
            before = sqlite3_step(t) == SQLITE_ROW;
            sqlite3_finalize(t);
        }
        found = before ? BD_COPY_BAD : marked_read(cat, path, size, sqlite3_column_int(q, 4), hash, &st);
        if (!before && (found == MARKED_GOOD || found == BD_COPY_BAD)) *bytes += st.size;
    }
    free(path);
    if (before || found == MARKED_STOPPED || found == MARKED_LOCKED) {
        /* Nothing new. */
    } else if (found == MARKED_GOOD) {
        if (marked_good(cat, copy_id, st.mtime_ns) != 0) found = BD_COPY_BAD;
    } else if (!bd_media_present(cat, media_id)) {
        found = MARKED_GONE;
    } else {
        static const char *const names[] = {"missing", "bad", "unreadable", "unreadable"};
        if (!was || strcmp(names[found], was) != 0) {
            bd_copy_marks m = {NULL, 0, 0, NULL, 0};
            if (bd_copy_marks_add(&m, copy_id, media_id, (bd_copy_found)found, found == BD_COPY_BAD) == 0) bd_copy_marks_apply(cat, &m);
            bd_copy_marks_free(&m);
        }
        sqlite3_stmt *t;
        int64_t began = bd_own_begin(cat);
        if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.marked_read(copy_id, media_id, size, mtime_ns, at_ms) VALUES(?1,?2,?3,?4,?5)", -1, &t, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(t, 1, copy_id);
            sqlite3_bind_int64(t, 2, media_id);
            /* Only one that read, and was damaged, is not read again. */
            sqlite3_bind_int64(t, 3, found == BD_COPY_BAD ? st.size : -1);
            sqlite3_bind_int64(t, 4, st.mtime_ns);
            sqlite3_bind_int64(t, 5, bd_now_ms());
            sqlite3_step(t);
            sqlite3_finalize(t);
        }
        bd_own_end(cat, began);
    }
    sqlite3_finalize(q);
    return found;
}

/* The files of a restore (as RESTORE_WHERE, but for whether a good copy of
 * them is there), over nodes n and temp.then_state ts. */
#define MARKED_SCOPE                                                                                    \
    " n.is_dir=0 AND (?9=0 OR EXISTS(SELECT 1 FROM temp.restore_pick rp WHERE rp.who=?9 AND rp.node_id=n.id))" \
    " AND (?1=0 OR n.source_id=?1 OR (?7>0 AND ts.source_id=?1))"                                         \
    " AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/' OR (?7>0 AND (ts.rel_path=?2 OR substr(ts.rel_path,1,length(?2)+1)=?2||'/')))" \
    " AND (?7>0 OR (n.left_out=0 OR ?4<" BD_STR(RESTORE_NO_LEFT_OUT) ") AND CASE ?4&7 WHEN 1 THEN n.deleted<>0 WHEN 2 THEN 1 WHEN 3 THEN 1 WHEN 4 THEN n.deleted=0 AND " BD_SQL_BEHIND("n") \
    "  WHEN 6 THEN n.id IN (SELECT node_id FROM temp.restore_back) WHEN 7 THEN n.id IN (SELECT node_id FROM temp.restore_back) WHEN 5 THEN n.deleted=0 OR n.left_out<>0 OR n.id IN (SELECT node_id FROM temp.restore_back)" \
    "  ELSE n.deleted=0 OR n.left_out<>0 END)"

static int marked_scope(bd_catalog *cat, const char *sql, int64_t source_id, const char *in, int64_t who, const bd_restore_opts *opts)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 4, restore_asks(opts));
    sqlite3_bind_int64(q, 7, restore_before(opts));
    sqlite3_bind_int64(q, 9, who);
    int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(q);
    return rc;
}

/* Any marked copy on a drive plugged in? */
static int marked_here(bd_catalog *cat)
{
    return one_row(cat, "SELECT 1 FROM temp.connected k CROSS JOIN copies c INDEXED BY copies_bad ON c.media_id=k.media_id WHERE c.state<>'ok' AND ?1 LIMIT 1", 1);
}

/* Before a restore (its plan: plan): the marked copies on drives plugged in
 * that would give a file of it a newer version, or one from a drive that is
 * here, are tried. Where there are none, which is nearly always, that is one
 * look in an index. *untried: how many the plan left for the restore. */
static void marked_retry(bd_catalog *cat, int64_t source_id, const char *prefix, const bd_restore_opts *opts, int plan, int64_t *untried,
                         bd_log_fn log, void *log_ctx)
{
    if (untried) *untried = 0;
    if (!marked_here(cat)) return;
    bd_db_lock(cat);
    int busy = cat->restoring; /* a restore that runs tried them */
    bd_db_unlock(cat);
    if (busy) return;
    typedef struct { int64_t id, version_id, node_id, bytes; int current, twin; } one;
    one *v = NULL;
    size_t n = 0, cap = 0;
    sqlite3_stmt *q = NULL, *need = NULL;
    restore_tables t;
    int held = 0, ok;
    /* Of versions with no good copy here. */
    int64_t began = bd_own_begin(cat);
    ok = bd_exec(cat, "DELETE FROM temp.marked; INSERT INTO temp.marked(copy_id, version_id, node_id, hash, size, scope)"
                      " SELECT c.id, v.id, v.node_id, v.hash, v.size, 0 FROM temp.connected k CROSS JOIN copies c INDEXED BY copies_bad ON c.media_id=k.media_id"
                      " JOIN versions v ON v.id=c.version_id WHERE c.state<>'ok' AND v.hash IS NOT NULL AND NOT " WENT_WITH_WIPE("c") " AND NOT " GOOD_HERE("c.version_id")) == 0;
    bd_own_end(cat, began);
    if (!ok || !one_row(cat, "SELECT 1 FROM temp.marked WHERE ?1 LIMIT 1", 1)) return;
    const char *in = "";
    held = 1;
    if (restore_tables_begin(cat, &t, opts, 0) != 0 || !(in = restore_tables_pick(cat, &t, source_id, prefix, opts))) goto done;
    began = bd_own_begin(cat);
    ok = marked_scope(cat, "UPDATE temp.marked SET scope=1 WHERE EXISTS(SELECT 1 FROM nodes n JOIN versions v ON v.id=marked.version_id"
                           " LEFT JOIN temp.then_state ts ON ?7>0 AND ts.node_id=n.id WHERE n.id=marked.node_id"
                           " AND (?7<=0 OR v.first_job<=(SELECT job FROM temp.then_job)) AND" MARKED_SCOPE ")", source_id, in, t.who, opts) == 0;
    /* Of another file with the same contents: that would do as well. */
    if (ok && one_row(cat, "SELECT 1 FROM temp.marked WHERE scope=0 AND ?1 LIMIT 1", 1))
        ok = marked_scope(cat, "UPDATE temp.marked SET scope=2 WHERE scope=0 AND (hash, size) IN (SELECT v.hash, v.size FROM nodes n"
                               " LEFT JOIN temp.then_state ts ON ?7>0 AND ts.node_id=n.id JOIN versions v ON v.id=CASE WHEN ts.node_id IS NULL THEN n.current_version_id ELSE ts.version_id END"
                               " WHERE" MARKED_SCOPE " AND NOT " GOOD_HERE("v.id") ")", source_id, in, t.who, opts) == 0;
    bd_own_end(cat, began);
    /* The newest version of each file first; of its copies, one missing
     * before (a look tells), and one whose time changed since it was written
     * last. */
    if (!ok || sqlite3_prepare_v2(cat->db,
                                  "SELECT mk.copy_id, mk.version_id, mk.node_id, c.stored_size, n.current_version_id IS v.id, mk.scope=2 FROM temp.marked mk"
                                  " JOIN copies c ON c.id=mk.copy_id JOIN versions v ON v.id=mk.version_id JOIN nodes n ON n.id=mk.node_id WHERE mk.scope<>0"
                                  " ORDER BY mk.node_id, n.current_version_id IS v.id DESC, " BD_SQL_RECENT_FIRST("v") ", c.state<>'missing', c.id", -1, &q, NULL) != SQLITE_OK)
        goto done;
    int64_t total = 0;
    while (bd_row(cat, q)) {
        if (n == cap) {
            size_t c = cap ? cap * 2 : 64;
            one *p = realloc(v, c * sizeof(*p));
            if (!p) break;
            v = p;
            cap = c;
        }
        v[n].id = sqlite3_column_int64(q, 0);
        v[n].version_id = sqlite3_column_int64(q, 1);
        v[n].node_id = sqlite3_column_int64(q, 2);
        total += v[n].bytes = sqlite3_column_int64(q, 3);
        v[n].current = sqlite3_column_int(q, 4);
        v[n++].twin = sqlite3_column_int(q, 5);
    }
    /* Still wanted? Not once another copy of the version is good here, nor
     * where a restore takes a newer version, wherever that is. */
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT 1 WHERE NOT " GOOD_HERE("?1") " AND (?3 OR NOT EXISTS(SELECT 1 FROM versions o JOIN versions me ON me.id=?1 WHERE o.node_id=?2"
                           " AND o.id<>me.id AND (o.id=(SELECT current_version_id FROM nodes WHERE id=?2) OR o.current_seq>me.current_seq"
                           "  OR (o.current_seq=me.current_seq AND o.version_no>me.version_no)) AND " BD_SQL_RESTORABLE_OWN("o.id") "))", -1, &need, NULL) != SQLITE_OK)
        goto done;
    int64_t began_ms = bd_now_ms(), until = plan ? began_ms + MARKED_PLAN_MS : INT64_MAX, back = 0, read = 0, left = 0;
    int any_version = restore_special(opts), stopped = 0;
    if (!plan && total > ((int64_t)64 << 20)) bd_progress_begin(cat, "verify", (int64_t)n, total);
    else total = 0;
    bd_looked_begin(cat);
    /* What is found is recorded in groups, half a second long at most and
     * never while a large file is read: a commit for each of many small
     * files takes longer than reading them. */
    int group = -1;
    int64_t group_ms = 0, group_back = 0;
    for (size_t i = 0; i <= n; i++) {
        if (group == 1 && (i == n || stopped || v[i].bytes > MARKED_LARGE || bd_now_ms() - group_ms > 500)) {
            if (bd_txn_end(cat, group, 1) != 0) back -= group_back; /* each file that needs one is tried again (restore_marked_copy) */
            group = -1;
        }
        if (i == n || stopped) break;
        if (bd_cancelled(cat) || (opts && opts->stop && *opts->stop)) {
            stopped = 1;
            continue;
        }
        sqlite3_reset(need);
        sqlite3_bind_int64(need, 1, v[i].version_id);
        sqlite3_bind_int64(need, 2, v[i].node_id);
        sqlite3_bind_int(need, 3, any_version || v[i].twin || v[i].current);
        int wanted = sqlite3_step(need) == SQLITE_ROW;
        sqlite3_reset(need);
        if (!wanted) continue;
        if (bd_now_ms() >= until && v[i].bytes > 0) {
            left++;
            continue;
        }
        if (group == -1 && v[i].bytes <= MARKED_LARGE) {
            group = bd_txn_begin(cat);
            group_ms = bd_now_ms();
            group_back = 0;
        }
        int found = marked_try(cat, v[i].id, plan ? began_ms - MARKED_AGAIN_MS : 0, &read);
        back += found == MARKED_GOOD;
        group_back += found == MARKED_GOOD;
        left += found == MARKED_LOCKED;
        stopped = found == MARKED_STOPPED || found == MARKED_GONE;
        if (total) bd_report(cat, (int64_t)i + 1, NULL, 0);
    }
    bd_looked_end(cat);
    if (total) bd_progress_end(cat);
    if (untried) *untried = left;
    if (back)
        bd_logf(log, log_ctx, back == 1 ? "%lld copy found missing, damaged or unreadable before is there now and reads right: it counts again"
                                        : "%lld copies found missing, damaged or unreadable before are there now and read right: they count again", (long long)back);
done:
    sqlite3_finalize(q);
    sqlite3_finalize(need);
    free(v);
    if (held) restore_tables_end(cat, &t);
}

void bd_marked_retry(bd_catalog *cat, int64_t source_id, const bd_restore_opts *opts, bd_log_fn log, void *log_ctx)
{
    marked_retry(cat, source_id, "", opts, 0, NULL, log, log_ctx);
}

/* In the middle of a restore: none of the copies of the version, or of other
 * files with its contents, that count is here or read back right. The next
 * marked one that does, not tried since the restore began (since): its id, 0
 * none; *locked: one is there, but needs the passphrase. keep: its two
 * statements, kept from file to file by a restore (NULL: made for this one). */
static int64_t marked_next(bd_catalog *cat, sqlite3_stmt **keep, int64_t version_id, const char *hash, int64_t size, int64_t since, int *locked)
{
    static const char *const from[] = {
        "SELECT c.id FROM copies c JOIN temp.connected k ON k.media_id=c.media_id WHERE c.version_id=?1 AND c.state<>'ok' AND NOT " WENT_WITH_WIPE("c")
        " AND NOT EXISTS(SELECT 1 FROM temp.marked_read r WHERE r.copy_id=c.id AND r.at_ms>=?2) AND c.id>?3 AND ?4=?4 AND ?5=?5 ORDER BY c.id LIMIT 1",
        "SELECT c.id FROM temp.marked mk JOIN copies c ON c.id=mk.copy_id JOIN temp.connected k ON k.media_id=c.media_id WHERE mk.hash=?4 AND mk.size=?5"
        " AND c.version_id<>?1 AND c.state<>'ok' AND NOT EXISTS(SELECT 1 FROM temp.marked_read r WHERE r.copy_id=c.id AND r.at_ms>=?2) AND c.id>?3 ORDER BY c.id LIMIT 1"};
    int64_t good = 0, bytes = 0;
    for (int i = 0; i < 2 && !good; i++) {
        sqlite3_stmt *q = keep ? keep[i] : NULL;
        if (!q && sqlite3_prepare_v2(cat->db, from[i], -1, &q, NULL) != SQLITE_OK) return 0;
        if (keep) keep[i] = q;
        for (int64_t last = 0; !good && !bd_cancelled(cat);) {
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, version_id);
            sqlite3_bind_int64(q, 2, since);
            sqlite3_bind_int64(q, 3, last);
            sqlite3_bind_text(q, 4, hash, -1, SQLITE_STATIC);
            sqlite3_bind_int64(q, 5, size);
            if (!bd_row(cat, q)) break;
            last = sqlite3_column_int64(q, 0);
            sqlite3_reset(q);
            int found = marked_try(cat, last, 0, &bytes);
            if (found == MARKED_GOOD) good = last;
            if (found == MARKED_LOCKED && locked) *locked = 1;
            if (found == MARKED_STOPPED || found == MARKED_GONE) break;
        }
        sqlite3_reset(q);
        sqlite3_clear_bindings(q); /* hash is the caller's */
        if (!keep) sqlite3_finalize(q);
    }
    return good;
}

/* The marked copies of one version, and of other files with its contents,
 * tried when it has no good copy here. Those read since are not. */
static void marked_version(bd_catalog *cat, int64_t version_id, int64_t since)
{
    sqlite3_stmt *q;
    if (!marked_here(cat) || sqlite3_prepare_v2(cat->db, "SELECT hash, size FROM versions WHERE id=?1", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, version_id);
    char *hash = bd_row(cat, q) ? bd_strdup((const char *)sqlite3_column_text(q, 0)) : NULL;
    int64_t size = hash ? sqlite3_column_int64(q, 1) : 0;
    sqlite3_finalize(q);
    if (!hash) return;
    /* Of other files with these contents too. */
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO temp.marked(copy_id, version_id, node_id, hash, size, scope) SELECT c.id, v.id, v.node_id, v.hash, v.size, 2"
                                    " FROM temp.connected k CROSS JOIN copies c INDEXED BY copies_bad ON c.media_id=k.media_id JOIN versions v ON v.id=c.version_id"
                                    " WHERE c.state<>'ok' AND v.hash=?1 AND v.size=?2 AND NOT " WENT_WITH_WIPE("c"), -1, &q, NULL) == SQLITE_OK) {
        int64_t began = bd_own_begin(cat);
        sqlite3_bind_text(q, 1, hash, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 2, size);
        sqlite3_step(q);
        sqlite3_finalize(q);
        bd_own_end(cat, began);
    }
    marked_next(cat, NULL, version_id, hash, size, since, NULL);
    free(hash);
}

int bd_marked_version(bd_catalog *cat, int64_t version_id)
{
    marked_version(cat, version_id, bd_now_ms());
    return one_row(cat, "SELECT 1 WHERE " GOOD_HERE("?1"), version_id);
}

static void restore_say_no_copy(restore_run *r, const char *target, int was, bd_log_fn log, void *log_ctx)
{
    if (++r->no_copy > NO_COPY_NAMED) { /* counted at the end */
        bd_applog("not restored, as no drive has a good copy: %s", target);
        return;
    }
    bd_logf(log, log_ctx, was && r->then ? "%s: every copy of what it held then was found damaged, missing or unreadable, so it was not restored"
                          : was      ? "%s: every copy of it was found damaged, missing or unreadable, so it was not restored"
                          : r->then  ? "%s was not backed up while it was as it was then, so it was not restored"
                                     : "%s was never backed up, so it was not restored", target);
}

/* No drive holds a good copy of the file's version, plugged in or not (nor
 * of any version of it, for a file restored as a whole): counted as never
 * backed up, or backed up once with no good copy left (U71), and 1. Looked
 * at before a file in the way is named: moving it aside or --keep-both
 * would not help (critique 0.25.0, 17). 0: a copy is somewhere. */
static int restore_none_anywhere(bd_catalog *cat, restore_run *r, const restore_file_item *it, const char *target,
                                 bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    if (has_copy(r->has, it->version_id, it->version_alone ? 0 : it->node_id)) return 0;
    stats->files_no_copy++;
    /* Backed up once, but no copy is good now (U71). */
    int was = 0;
    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT 1 WHERE EXISTS(SELECT 1 FROM temp.connected k JOIN settings s ON s.key='unlisted_due:'||k.media_id)" /* not all known yet */
                           " UNION ALL SELECT 1 FROM copies c WHERE c.version_id=?1"
                           " OR c.version_id IN (SELECT v.id FROM versions v WHERE v.node_id=?2) LIMIT 1",
                           -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, it->version_id);
        sqlite3_bind_int64(q, 2, it->version_alone ? 0 : it->node_id);
        was = sqlite3_step(q) == SQLITE_ROW;
    }
    sqlite3_finalize(q);
    if (was) stats->files_no_good_copy++;
    /* One version asked for by its number: said by that number. */
    if (it->version_no > 0)
        bd_logf(log, log_ctx, was ? "%s: no good copy of v%lld is known so far, so it cannot be restored"
                                  : "%s: v%lld was never backed up to any drive, so it cannot be restored",
                target, (long long)it->version_no);
    else if (!was && !r->then && !it->version_alone && came_in_change(cat, it->node_id)) {
        if (++stats->files_came_since <= NO_COPY_NAMED) bd_logf(log, log_ctx, "%s came with the change of many files at once and was never backed up, so it was not restored", target);
        else bd_applog("not restored, as it came with the change of many files at once and was never backed up: %s", target);
    } else
        restore_say_no_copy(r, target, was, log, log_ctx);
    return 1;
}

/* Free space at path, or at the nearest folder above it that is there. */
static int64_t free_at(const char *path)
{
    if (bd_test_free_bytes >= 0) return bd_test_free_bytes;
    char *p = nearest_folder(path);
    int64_t total = 0, freeb = -1;
    if (!p || bd_disk_space(p, &total, &freeb) != 0) freeb = -1;
    free(p);
    return freeb;
}

static void note_no_room(bd_catalog *cat, const char *target)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "INSERT INTO temp.restore_no_room(dest) SELECT ?1 WHERE (SELECT COUNT(*) FROM"
                                    " temp.restore_no_room)<?2", -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_text(q, 1, target, -1, SQLITE_STATIC);
    sqlite3_bind_int(q, 2, BD_NO_ROOM_NAMED);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

bd_status bd_list_restore_no_room(bd_catalog *cat, int (*fn)(void *ctx, const char *path), void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT dest FROM temp.restore_no_room ORDER BY id", -1, &q, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "list the files that did not fit");
    while (bd_row(cat, q) && fn(ctx, (const char *)sqlite3_column_text(q, 0)) == 0) {}
    sqlite3_finalize(q);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* A file the disk where the files go has no room for: named (the first
 * hundred), counted as one that could not be written, and gone past. */
static void restore_no_room(bd_catalog *cat, restore_run *r, const char *target, bd_restore_stats *stats, bd_log_fn log,
                            void *log_ctx)
{
    stats->files_failed++;
    stats->files_cannot_write++;
    if (++r->no_room > BD_NO_ROOM_NAMED) {
        stats->files_not_named++;
        return;
    }
    bd_logf(log, log_ctx, "cannot write %s: %s. It was not restored", target, "the disk is full");
    note_no_room(cat, target);
}

/* The next few copies on the drives plugged in of other versions with the
 * contents of it, after the last tried (*rank, *after), added to those there
 * are; *from: where the first was backed up from. Encrypted ones that
 * cannot be opened are given once for each kind of drive, to be said. */
static void restore_same_copies(bd_catalog *cat, restore_run *r, const restore_file_item *it, restore_copy **copies, size_t *n,
                                size_t *cap, int *nomem, char **from, int *rank, int64_t *after)
{
    sqlite3_stmt *same = it->hash ? same_contents_stmt(cat, r) : NULL;
    if (!same) return;
    sqlite3_reset(same);
    sqlite3_bind_text(same, 1, it->hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(same, 2, it->size);
    sqlite3_bind_int64(same, 3, it->version_id);
    sqlite3_bind_int(same, 4, *rank);
    sqlite3_bind_int64(same, 5, *after);
    while (bd_row(cat, same)) {
        if (*n == *cap) {
            size_t ncap = *cap ? *cap * 2 : 4;
            restore_copy *v = realloc(*copies, ncap * sizeof(*v));
            if (!v) { *nomem = 1; break; }
            *copies = v;
            *cap = ncap;
        }
        restore_copy *c = &(*copies)[(*n)++];
        c->rel = bd_strdup((const char *)sqlite3_column_text(same, 0));
        c->media_id = sqlite3_column_int64(same, 1);
        c->sealed = sqlite3_column_int(same, 2);
        c->label = bd_strdup((const char *)sqlite3_column_text(same, 3));
        c->copy_id = *after = sqlite3_column_int64(same, 4);
        c->rank = *rank = sqlite3_column_int(same, 6);
        if (!c->rel || !c->label) *nomem = 1;
        if (!*from && sqlite3_column_text(same, 5)) *from = bd_strdup((const char *)sqlite3_column_text(same, 5));
        if (c->sealed && !cat->have_key) {
            *after = INT64_MAX;
            break;
        }
    }
    sqlite3_reset(same);
}

static void same_copy_drop(bd_catalog *cat, restore_run *r, const restore_file_item *it, const restore_copy *c);

/* None of those that count is left: a marked copy here that reads right after
 * all, added to them. */
static void restore_marked_copy(bd_catalog *cat, restore_run *r, const restore_file_item *it, restore_copy **copies, size_t *n, size_t *cap,
                                int *nomem, int *locked)
{
    int64_t id = it->hash ? marked_next(cat, r->marked, it->version_id, it->hash, it->size, r->began_ms, locked) : 0;
    sqlite3_stmt *q;
    if (!id || sqlite3_prepare_v2(cat->db, MARKED_COLS, -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, id);
    if (bd_row(cat, q)) {
        restore_copy *v = *n == *cap ? realloc(*copies, (*cap + 4) * sizeof(*v)) : *copies;
        if (!v) *nomem = 1;
        else {
            if (*n == *cap) *cap += 4;
            *copies = v;
            restore_copy *c = &v[(*n)++];
            memset(c, 0, sizeof(*c));
            c->rel = bd_strdup((const char *)sqlite3_column_text(q, 2));
            c->media_id = sqlite3_column_int64(q, 1);
            c->sealed = sqlite3_column_int(q, 4);
            c->label = bd_strdup((const char *)sqlite3_column_text(q, 8));
            c->copy_id = id;
            c->rank = -1;
            if (!c->rel || !c->label) *nomem = 1;
        }
    }
    sqlite3_finalize(q);
}

static int restore_file(bd_catalog *cat, restore_run *r, const restore_file_item *it, const char *dest,
                        bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    char *beside = NULL;
    const char *target = dest;
    bd_stat_t dst;
    if (r->dest_root && restore_link_in_way(r, dest, stats, log, log_ctx)) return 0;
    if (bd_stat(dest, &dst) == 0) {
        if (dst.is_file && dst.size == it->size) {
            /* Compared by an earlier run of this restore, or written by
             * it: on the disk already (noted only once flushed). */
            if (checked_has(r, it, dest, &dst)) {
                stats->files_already_there++;
                restore_placed(r, it->node_id);
                restore_say_older(r->wiped, it->older, it->newer_had_copies, dest, it->when, stats, log, log_ctx);
                return 0;
            }
            char have[BD_HASH_HEX_LEN + 1];
            if ((it->there && it->there->size == dst.size && it->there->mtime_ns == dst.mtime_ns && it->there->ctime_ns == dst.ctime_ns) ||
                (bd_hash_file(dest, NULL, have, NULL) == 0 && strcmp(have, it->hash) == 0)) {
                /* Never backed up: the file there is left as it is, and
                 * counted so, not as restored already (U139). */
                if (!has_copy(r->has, it->version_id, it->version_alone ? 0 : it->node_id)) {
                    stats->files_no_copy++;
                    bd_logf(log, log_ctx, "%s was never backed up: the file there is left as it is", dest);
                    return 0;
                }
                restore_say_older(r->wiped, it->older, it->newer_had_copies, dest, it->when, stats, log, log_ctx);
                restore_found_there(r, it, dest, 1, stats, log, log_ctx);
                return 0;
            }
        }
        if (restore_none_anywhere(cat, r, it, dest, stats, log, log_ctx)) return 0;
        if (r->keep_both) {
            int there = 0;
            beside = find_beside(r->day, it->hash, it->size, dest, &there);
            if (there) {
                restore_say_older(r->wiped, it->older, it->newer_had_copies, dest, it->when, stats, log, log_ctx);
                restore_found_there(r, it, beside, 0, stats, log, log_ctx);
                free(beside);
                return 0;
            }
        }
        if (!beside && it->left_out) {
            /* No backup followed it since, so another one there is no surprise. */
            stats->files_left_out_there++;
            return 0;
        }
        if (!beside) {
            stats->files_conflict++;
            note_conflict(cat, it->version_id, it->source_name, it->rel, dest, it->size, it->mtime, &dst);
            if (dst.is_dir)
                bd_logf(log, log_ctx, "a folder is already at %s, where the file must go; left alone", dest);
            else
                bd_logf(log, log_ctx, "something else is already at %s; left alone", dest);
            return 0;
        }
        target = beside;
    }
    if (r->max_file >= 0 && it->size > r->max_file) {
        stats->files_failed++;
        stats->files_cannot_write++;
        bd_logf(log, log_ctx,
                "%s was not restored: it is too big for where it goes, a disk formatted as FAT32, which holds files up to"
                " 4 GB. Restore it to a disk formatted as NTFS or exFAT",
                target);
        free(beside);
        return 0;
    }
    /* A file with holes gets them back, and needs room for its data alone. */
    int64_t data = -1;
    if (r->holes && it->size >= BD_HOLES_MIN && r->traits) {
        sqlite3_reset(r->traits);
        sqlite3_bind_int64(r->traits, 1, it->node_id);
        sqlite3_bind_int64(r->traits, 2, it->size);
        sqlite3_bind_int64(r->traits, 3, it->version_id);
        if (sqlite3_step(r->traits) == SQLITE_ROW) data = sqlite3_column_int64(r->traits, 0);
        sqlite3_reset(r->traits);
    }
    /* The disk there was full once: a file with no room is told before it is
     * written; smaller ones after it are still restored. */
    if (r->no_room) {
        int64_t room = free_at(r->dest_root);
        if (room >= 0 && (data >= 0 ? data : it->size) > room) {
            restore_no_room(cat, r, target, stats, log, log_ctx);
            free(beside);
            return 0;
        }
    }
    restore_copy *copies = NULL;
    size_t nc = 0, cap = 0;
    int nomem = 0;
    sqlite3_reset(r->find);
    sqlite3_bind_int64(r->find, 1, it->version_id);
    while (bd_row(cat, r->find)) {
        if (nc == cap) {
            size_t ncap = cap ? cap * 2 : 4;
            restore_copy *v = realloc(copies, ncap * sizeof(*v));
            if (!v) { nomem = 1; break; }
            copies = v;
            cap = ncap;
        }
        restore_copy *c = &copies[nc++];
        c->rel = bd_strdup((const char *)sqlite3_column_text(r->find, 0));
        c->media_id = sqlite3_column_int64(r->find, 1);
        c->sealed = sqlite3_column_int(r->find, 2);
        c->label = bd_strdup((const char *)sqlite3_column_text(r->find, 3));
        c->copy_id = sqlite3_column_int64(r->find, 4);
        c->rank = -1;
        if (!c->rel || !c->label) nomem = 1;
    }
    sqlite3_reset(r->find);
    /* No copy of its own plugged in: the same contents backed up from
     * another file (U71). When it has some and none reads back right, they
     * are looked for then. */
    char *from = NULL;
    int same_tried = nc == 0, same_rank = -1, marked_locked = 0;
    int64_t same_after = 0;
    if (same_tried && !nomem) restore_same_copies(cat, r, it, &copies, &nc, &cap, &nomem, &from, &same_rank, &same_after);
    if (nc == 0 && !nomem) restore_marked_copy(cat, r, it, &copies, &nc, &cap, &nomem, &marked_locked);
    if (nc && from)
        bd_logf(log, log_ctx, "%s has no copy of its own on the drives plugged in: it is restored from the copy of %s,"
                " which has the same contents", target, from);
    if (nc == 0 && !nomem) {
        if (marked_locked && !has_copy(r->has, it->version_id, it->version_alone ? 0 : it->node_id)) {
            /* Its only copy here was marked, and cannot be tried again
             * without the passphrase. */
            stats->files_need_passphrase++;
        } else if (!restore_none_anywhere(cat, r, it, target, stats, log, log_ctx)) {
            sqlite3_reset(r->any);
            sqlite3_bind_int64(r->any, 1, it->version_id);
            sqlite3_bind_int64(r->any, 2, it->version_alone ? 0 : it->node_id);
            stats->files_offline++;
            /* Only on drives marked lost or broken (U29). */
            if (sqlite3_step(r->any) == SQLITE_ROW && !sqlite3_column_int(r->any, 0)) {
                stats->files_retired++;
            } else if (r->name_offline) {
                /* One version asked for: the drives that hold it, by name
                 * (critique 0.25.0, 13). */
                char where[400] = "";
                size_t nw = 0;
                sqlite3_reset(r->elsewhere);
                sqlite3_bind_int64(r->elsewhere, 1, it->version_id);
                while (bd_row(cat, r->elsewhere) && nw < sizeof(where) - 1) {
                    const char *label = (const char *)sqlite3_column_text(r->elsewhere, 0);
                    int k = snprintf(where + nw, sizeof(where) - nw, "%s\"%s\"", nw ? " or " : "", label ? label : "");
                    if (k < 0) break;
                    nw = (size_t)k < sizeof(where) - nw ? nw + (size_t)k : sizeof(where) - 1;
                }
                sqlite3_reset(r->elsewhere);
                if (nw) bd_logf(log, log_ctx, "%s is on a drive that is not connected: plug in %s to restore it", target, where);
            }
            sqlite3_reset(r->any);
        }
        free(copies);
        free(from);
        free(beside);
        return 0;
    }
    int result = 0, done = 0, tried = 0, locked = 0, write_failed = 0, werr = 0;
    for (size_t i = 0; !done && !nomem; i++) {
        if (i == nc) {
            /* None of its own copies read back right (or needs no
             * passphrase): the same contents under another name, in this
             * run, not the next. */
            int first = !same_tried;
            same_tried = 1;
            restore_same_copies(cat, r, it, &copies, &nc, &cap, &nomem, &from, &same_rank, &same_after);
            if (i == nc && !nomem) {
                first = 0; /* its own again, or one of a file alike */
                restore_marked_copy(cat, r, it, &copies, &nc, &cap, &nomem, &marked_locked);
            }
            if (nomem || i == nc) break;
            if (first && from)
                bd_logf(log, log_ctx, "no copy of its own of %s could be read back right: it is restored from the copy of %s,"
                        " which has the same contents", target, from);
        }
        restore_copy *c = &copies[i];
        if (c->sealed && !cat->have_key) { locked++; continue; }
        tried++;
        if (!bd_stored_path_safe(c->rel)) {
            bd_logf(log, log_ctx, "the copy on \"%s\" is recorded at a path that could lead outside its folder, so it is not read: %s",
                    c->label, it->rel);
            continue;
        }
        if (!r->store || r->store->media_id != c->media_id) {
            bd_store_close(r->store);
            r->store = bd_store_open(cat, c->media_id);
            if (r->store) r->store->hide_names = bd_media_hides_names(cat, c->media_id, NULL);
        }
        /* On a drive that hides names the path there means nothing to the user. */
        const char *shown = r->store && r->store->hide_names ? it->rel : c->rel;
        char *src = NULL, *tmp = NULL;
        int src_temp = 0, rc = -1, w = 0;
        int64_t bytes = 0;
        int got = r->store ? bd_store_fetch(r->store, c->rel, &src, &src_temp) : -1;
        if (got == 0) {
            /* Its folder, made here so it is known as one made. */
            char *dir = parent_folder(target);
            if (dir && *dir && !bd_test_dest_read_only) restore_mkdirs(r, dir);
            free(dir);
            if (r->dest_gone) {
                bd_store_release(src, src_temp);
                write_failed = done = 1;
                break;
            }
            /* The copy has holes too when the drive keeps them. */
            bd_stat_t cs;
            int holes = data >= 0 || (r->holes && it->size >= BD_HOLES_MIN && !c->sealed && bd_stat(src, &cs) == 0 && cs.sparse);
            rc = copy_verified(src, c->sealed ? cat->key : NULL, target, NULL, it->hash, it->size, it->mtime, it->btime,
                               !r->grouped, holes, r->held, &tmp, &bytes, &w);
            if (rc == 0) {
                restore_pending p = {{-1, {0}, 0}, tmp, (char *)target, (char *)dest, (char *)it->hash, (char *)it->source_name,
                                     (char *)it->rel, (char *)it->when, tried > 1 ? c->label : NULL, it->version_id,
                                     it->node_id, it->size, it->mtime, bytes, beside != NULL, it->older,
                                     it->newer_had_copies, it->attrs};
                if (r->grouped && pending_push(r, &p) == 0) {
                    rc = 5; /* named and counted when its group is flushed */
                } else {
                    /* Not grouped, or no memory to wait: flushed now. */
                    int failed = 0;
                    if (r->grouped) bd_fsync_paths(&tmp, 1, &failed);
                    if (failed) {
                        bd_remove(tmp);
                        w = failed;
                        rc = -2;
                    } else {
                        rc = restore_take_name(cat, r, &p, stats, log, log_ctx, &w);
                    }
                }
            }
        }
        /* Not read is not damaged, and why is asked while it can be. */
        bd_copy_found why = got == 0 && rc == -1 && src && !src_temp ? bd_copy_why_unreadable(src) : BD_COPY_BAD;
        bd_store_release(src, src_temp);
        free(tmp);
        if (rc == 0 || rc == 5) {
            done = 1;
        } else if (rc == -4) {
            result = 1; /* stopped; the half-written temp file is gone */
            done = 1;
        } else if (rc == 2) {
            done = 1; /* something appeared at dest meanwhile: left alone */
        } else if (rc == -2) {
            /* Where it goes cannot take it: another copy would not help. */
            write_failed = 1;
            werr = w;
            done = 1;
        } else if (!bd_media_present(cat, c->media_id)) {
            /* Not readable because the drive itself went (or another one
             * is there now): nothing is said about the copy. */
            r->gone_id = c->media_id;
            result = 2;
            done = 1;
        } else if (got == 1 || rc == 1) {
            int missing = got == 1;
            bd_logf(log, log_ctx, "the copy on \"%s\" is %s: %s%s", c->label, missing ? "missing" : "damaged", shown,
                    i + 1 < nc ? "; trying the next copy" : "");
            same_copy_drop(cat, r, it, c);
            /* Out of memory only means it is not marked this time. */
            bd_copy_marks_add(&r->marks, c->copy_id, c->media_id, missing ? BD_COPY_MISSING : BD_COPY_BAD, !missing);
        } else if (why != BD_COPY_BAD) {
            bd_logf(log, log_ctx, why == BD_COPY_NO_ACCESS ? "the copy on \"%s\" could not be opened (no permission, or another program has it open): %s%s"
                                                           : "the copy on \"%s\" could not be read: %s%s", c->label, shown,
                    i + 1 < nc ? "; trying the next copy" : "");
            same_copy_drop(cat, r, it, c);
            bd_copy_marks_add(&r->marks, c->copy_id, c->media_id, why, 0);
            for (size_t k = 0; why == BD_COPY_UNREADABLE && k < sizeof(r->read_errors) / sizeof(r->read_errors[0]); k++) {
                if (r->read_errors[k] == c->media_id || bd_drive_stands(cat, c->media_id, BD_STAND_READ_ERRORS)) break;
                if (r->read_errors[k]) continue;
                r->read_errors[k] = c->media_id;
                break;
            }
        } else {
            bd_logf(log, log_ctx, "cannot restore %s from the copy on \"%s\"%s%s%s", target, c->label,
                    r->store && r->store->err[0] ? ": " : "", r->store ? r->store->err : "",
                    i + 1 < nc ? "; trying the next copy" : "");
            same_copy_drop(cat, r, it, c);
        }
    }
    if (nomem) {
        stats->files_failed++;
        bd_logf(log, log_ctx, "out of memory: cannot restore %s", target);
    } else if (write_failed && restore_dest_gone(r)) {
        result = 3; /* said once, for all that is left */
    } else if (write_failed && disk_full(werr) && r->grouped) {
        /* The files that do fit are still restored (critique 0.26.0, 32). */
        restore_no_room(cat, r, target, stats, log, log_ctx);
    } else if (write_failed) {
        stats->files_failed++;
        stats->files_cannot_write++;
        char buf[96];
        bd_logf(log, log_ctx, "cannot write %s: %s. It was not restored", target, dest_error_text(werr, buf, sizeof(buf)));
        int w2 = 0;
        if (disk_full(werr) || werr == EROFS) {
            r->stop_errno = werr;
            result = 3;
        } else if (!dest_writable(r->dest_root, &w2)) {
            r->stop_errno = w2 ? w2 : werr;
            result = 3;
        }
    } else if (!done) {
        /* A drive not plugged in may hold a good copy: then it waits for
         * that drive, named, rather than failing. */
        char where[400] = "";
        size_t nw = 0;
        if (!locked) {
            sqlite3_reset(r->elsewhere);
            sqlite3_bind_int64(r->elsewhere, 1, it->version_id);
            while (bd_row(cat, r->elsewhere) && nw < sizeof(where) - 1) {
                const char *label = (const char *)sqlite3_column_text(r->elsewhere, 0);
                int k = snprintf(where + nw, sizeof(where) - nw, "%s\"%s\"", nw ? " or " : "", label ? label : "");
                if (k < 0) break;
                nw = (size_t)k < sizeof(where) - nw ? nw + (size_t)k : sizeof(where) - 1;
            }
            sqlite3_reset(r->elsewhere);
        }
        if (locked) {
            stats->files_need_passphrase++;
            if (tried)
                bd_logf(log, log_ctx, "no plain copy of %s could be read back right; it waits for the passphrase, to be"
                        " restored from an encrypted copy", target);
        } else if (nw) {
            stats->files_offline++;
            bd_logf(log, log_ctx, "no copy of %s on the drives plugged in could be read back right; plug in %s to restore it",
                    target, where);
        } else if (tried) {
            stats->files_failed++;
            bd_logf(log, log_ctx, "no copy of %s could be read back right, so it was not restored", target);
            /* The copies found damaged are marked at the end of this run:
             * the next restore gives the version before (U72). */
            if (it->node_id) {
                sqlite3_stmt *ov = NULL;
                if (sqlite3_prepare_v2(cat->db,
                                       "SELECT v.version_no FROM versions v WHERE v.node_id=?1 AND v.id<>?2 AND "
                                       BD_SQL_RESTORABLE("v.id") " ORDER BY " BD_SQL_RECENT_FIRST("v") " LIMIT 1",
                                       -1, &ov, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(ov, 1, it->node_id);
                    sqlite3_bind_int64(ov, 2, it->version_id);
                    if (sqlite3_step(ov) == SQLITE_ROW)
                        bd_logf(log, log_ctx, "an older version of %s (version %lld) has a good copy: run the same restore"
                                " again to get it", target, (long long)sqlite3_column_int64(ov, 0));
                }
                sqlite3_finalize(ov);
            }
        }
    }
    for (size_t i = 0; i < nc; i++) {
        free(copies[i].rel);
        free(copies[i].label);
    }
    free(copies);
    free(from);
    free(beside);
    return result;
}

/* A copy on a drive that counts first, and one whose disk is in doubt last
 * (BD_SQL_READ_RANK); a plain copy before an encrypted one (it needs no
 * passphrase), and one on a drive before one in an extra place; after
 * those, the copy written first. */
#define FIND_COPY_SQL                                                                                   \
    "SELECT c.path_on_media, c.media_id, (c.encrypted<>0 OR m.encrypted<>0) AS sealed, m.label, c.id, " \
    BD_SQL_READ_RANK("m.id") ", m.secondary"                                                            \
    " FROM copies c JOIN temp.connected k ON k.media_id=c.media_id"                                     \
    " JOIN media m ON m.id=c.media_id WHERE c.version_id=?1 AND c.state='ok'"                           \
    /* A disk plugged in beside the drive that was never the drive: each copy   \
     * is looked for there too (otherdisk.c). On no list: a number below 0. */  \
    " UNION ALL SELECT c.path_on_media, o.id, (c.encrypted<>0 OR o.encrypted<>0), o.label, -c.id, 9, 9" \
    " FROM temp.connected k JOIN media o ON o.id=k.media_id AND o.standing & " BD_STR(BD_STAND_PARTLY_NO) \
    " CROSS JOIN copies c ON c.version_id=?1 AND c.media_id<>o.id CROSS JOIN media m ON m.id=c.media_id" \
    " AND substr(m.uuid,1,36)=substr(o.uuid,1,36)"                                                      \
    " WHERE NOT EXISTS(SELECT 1 FROM copies x WHERE x.media_id=o.id AND x.version_id=?1 AND x.state='ok')" \
    " ORDER BY 6, 3, 7, 5"

/* Good copies on a plugged-in drive of other versions with the same
 * contents (?1 hash, ?2 size, not version ?3), in the order of
 * FIND_COPY_SQL, a few at a time (those after ?4, ?5), with where those
 * contents were backed up from: a file copied or renamed and not yet backed
 * up under its new name restores from them (critique 0.23.0, U71). From a
 * table made the first time a restore needs one: a copy that cannot be read
 * back right goes from it, so that it is not read again for each file
 * alike. */
#define SAME_COPIES_FILL                                                                                \
    "CREATE TEMP TABLE IF NOT EXISTS same_copies(hash TEXT, size INTEGER, rank INTEGER, copy_id INTEGER, version_id INTEGER," \
    " PRIMARY KEY(hash, size, rank, copy_id)) WITHOUT ROWID;"                                            \
    "DELETE FROM temp.same_copies;"                                                                     \
    "INSERT INTO temp.same_copies SELECT sc.hash, sc.size, k.rank + 2*(c.encrypted<>0 OR k.sealed), c.id, c.version_id" \
    " FROM temp.same_contents sc JOIN copies c ON c.version_id=sc.version_id JOIN (SELECT k.media_id AS media_id," \
    "  m.encrypted<>0 AS sealed, 4*" BD_SQL_READ_RANK("m.id") "+(m.secondary<>0) AS rank FROM temp.connected k JOIN media m ON m.id=k.media_id) k" \
    " ON k.media_id=c.media_id WHERE c.state='ok'"
#define FIND_SAME_SQL                                                                                   \
    "SELECT c.path_on_media, c.media_id, sc.rank/2%2 AS sealed, m.label, c.id,"                         \
    " (SELECT s.name||'/'||n.rel_path FROM versions v JOIN nodes n ON n.id=v.node_id"                    \
    "  JOIN sources s ON s.id=n.source_id WHERE v.id=c.version_id), sc.rank"                              \
    " FROM temp.same_copies sc JOIN copies c ON c.id=sc.copy_id JOIN media m ON m.id=c.media_id"          \
    " WHERE sc.hash=?1 AND sc.size=?2 AND (sc.rank>?4 OR (sc.rank=?4 AND sc.copy_id>?5)) AND sc.version_id<>?3" \
    " ORDER BY sc.rank, sc.copy_id LIMIT 4"

static sqlite3_stmt *same_contents_stmt(bd_catalog *cat, restore_run *r)
{
    if (r->same || r->same_failed) return r->same;
    if (bd_exec(cat, SAME_COPIES_FILL) != 0 || sqlite3_prepare_v2(cat->db, FIND_SAME_SQL, -1, &r->same, NULL) != SQLITE_OK) {
        r->same = NULL;
        r->same_failed = 1;
    }
    return r->same;
}

/* The copy at rank could not be read back right, or opened: not tried again
 * for the next file alike. */
static void same_copy_drop(bd_catalog *cat, restore_run *r, const restore_file_item *it, const restore_copy *c)
{
    sqlite3_stmt *q;
    if (!r->same || c->rank < 0) return;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM temp.same_copies WHERE hash=?1 AND size=?2 AND rank=?3 AND copy_id=?4", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_text(q, 1, it->hash, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 2, it->size);
    sqlite3_bind_int(q, 3, c->rank);
    sqlite3_bind_int64(q, 4, c->copy_id);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

/* restore_checked made by BRODALF 0.15.0 has no ctime_ns: add it (its
 * rows get NULL, so each file there is compared again once). 0 or -1. */
static int checked_table_ctime(bd_catalog *cat)
{
    sqlite3_stmt *probe;
    if (sqlite3_prepare_v2(cat->db, "SELECT ctime_ns FROM main.restore_checked LIMIT 0", -1, &probe, NULL) == SQLITE_OK) {
        sqlite3_finalize(probe);
        return 0;
    }
    return bd_exec(cat, "ALTER TABLE main.restore_checked ADD COLUMN ctime_ns INTEGER");
}

bd_status bd_restore_dest_ok(bd_catalog *cat, const char *dest)
{
    size_t n = dest ? strlen(dest) : 0, k = 0;
    while (k < n && (dest[k] == ' ' || dest[k] == '\t')) k++;
    if (k == n) return bd_fail(cat, BD_ERR_INVALID, "no folder to restore to was given (its name is empty); nothing was restored");
    char top[1024];
    char *p = bd_disk_gone(dest, top, sizeof(top)) ? NULL : nearest_folder(dest);
    if (!p) return bd_fail(cat, BD_ERR_INVALID, "%s is on a drive or share that is not there; nothing was restored", dest);
    free(p);
    p = bd_strdup(dest);
    if (!p) return BD_ERR_NOMEM;
    bd_status s = BD_OK;
    for (;;) {
        bd_stat_t st;
        if (bd_stat(p, &st) == 0) {
            if (st.is_file && strcmp(p, dest) == 0)
                s = bd_fail(cat, BD_ERR_INVALID, "%s is a file, not a folder to restore to; nothing was restored", p);
            else if (st.is_file)
                s = bd_fail(cat, BD_ERR_INVALID, "%s cannot be a folder: %s is a file; nothing was restored", dest, p);
            break;
        }
        n = strlen(p);
        while (n > 0 && (p[n - 1] == '/' || p[n - 1] == '\\')) n--;
        while (n > 0 && p[n - 1] != '/' && p[n - 1] != '\\') n--;
        while (n > 1 && (p[n - 1] == '/' || p[n - 1] == '\\') && p[n - 2] != ':') n--;
        if (!n || strlen(p) == n) break;
        p[n] = '\0';
    }
    free(p);
    return s;
}

/* ---- Small files: read ahead, and written side by side -------------------
 *
 * As a backup's (above): the first copy of each file whose turn comes next
 * is read from the drive, opened if it is sealed, and hashed on a few
 * threads; files whose place is free are written on others. Whatever does
 * not go as it should (no copy, a damaged one, a file there already, a link
 * on the way, a full disk) is left to restore_file, which begins anew with
 * that file and says and counts what it finds. Where a file is there already,
 * that one is read, not the copy: with the right contents it stays. */
typedef struct restore_small {
    struct restore_run_of *run;
    char *at;                 /* where it goes, when something may be there; or NULL */
    bd_stat_t there;          /* what is there ... */
    int same;                 /* ... and 1: it has these contents */
    char *src, *tmp, *dest;
    const uint8_t *key;
    char hash[BD_HASH_HEX_LEN + 1];
    void *data;
    size_t got, mem;
    int rc;                   /* what reading it gave: 0 it is the version */
    int werr;                 /* writing it: 0, or why not (errno) */
    bd_new_file file;
    restore_file_item it;     /* its strings belong to the list of files */
} restore_small;

typedef struct restore_run_of {
    bd_task task;
    restore_small *v[RUN_FILES];
    int n, left;
    size_t bytes;
    struct restore_run_of *next;
} restore_run_of;

static void restore_read_do(bd_task *t)
{
    restore_run_of *r = (restore_run_of *)t;
    for (int i = 0; i < r->n; i++) {
        restore_small *f = r->v[i];
        f->rc = -1;
        size_t cap = (f->key ? bd_sealed_size((size_t)f->it.size) : (size_t)f->it.size) + 1;
        bd_stat_t st;
        if (bd_cancel_pending() || !(f->data = malloc(cap))) continue;
        if (f->at && bd_stat(f->at, &f->there) == 0) {
            uint8_t have[BLAKE3_OUT_LEN];
            if (!f->there.is_file || f->there.is_link || f->there.online_only || f->there.size != f->it.size ||
                bd_read_small(f->at, 0, f->it.size, f->data, cap, &st, &f->got) != 0 || f->got != (size_t)f->it.size)
                continue;
            bd_hashfast(NULL, f->data, f->got, have);
            bd_hash_hex(have, f->hash);
            f->same = strcmp(f->hash, f->it.hash) == 0;
            continue;
        }
        if (bd_test_copy_fails(f->src) || bd_read_small(f->src, 0, (int64_t)cap - 1, f->data, cap, &st, &f->got) != 0) continue;
        if (f->key) {
            uint8_t *plain = malloc((size_t)f->it.size + 1);
            int64_t n = plain ? bd_unseal_mem(f->key, f->data, f->got, plain) : -1;
            free(f->data);
            f->data = plain;
            f->got = n < 0 ? 0 : (size_t)n;
            if (n < 0) continue;
        }
        if (f->got != (size_t)f->it.size) continue;
        uint8_t out[BLAKE3_OUT_LEN];
        bd_hashfast(NULL, f->data, f->got, out);
        bd_hash_hex(out, f->hash);
        f->rc = strcmp(f->hash, f->it.hash) == 0 ? 0 : 1;
    }
}

static void restore_write_do(bd_task *t)
{
    restore_run_of *r = (restore_run_of *)t;
    for (int i = 0; i < r->n; i++) {
        restore_small *f = r->v[i];
        f->werr = bd_test_write_fail_at > 0 && (int64_t)f->got > bd_test_write_fail_at
                      ? EIO
                      : bd_write_new(f->tmp, f->data, f->got, f->it.mtime, f->it.btime, BD_NEW_KEEP, &f->file);
    }
}

static void restore_small_free(restore_small *f)
{
    if (!f) return;
    free(f->at);
    free(f->src);
    free(f->tmp);
    free(f->dest);
    free(f->data);
    free(f);
}

static void restore_small_begin(bd_catalog *cat, restore_run *r)
{
    int low = bd_option_get(cat, "low_priority");
    if (bd_test_dest_read_only || bd_test_dest_room >= 0 || one_by_one()) return;
    r->settler = bd_settler_open(r->dest_root);
    r->place = bd_store_folder(cat, r->dest_root);
    if (r->place) r->place->ops->writing(r->place);
    r->readers = bd_crew_new(8, low);
    r->writers = bd_crew_new(small_writers(0), low);
}

/* Let go of a file read ahead. */
static void restore_small_drop(restore_run *r, restore_small *f)
{
    if (!f) return;
    if (f->run) {
        bd_crew_wait(r->readers, &f->run->task);
        r->read_bytes -= f->mem;
        if (!--f->run->left) free(f->run);
    }
    restore_small_free(f);
}

/* The file's first copy, as restore_file would take it, when it can be read
 * ahead and nothing about it is unusual; else NULL. */
static restore_small *restore_small_of(bd_catalog *cat, restore_run *r, const restore_file_item *it)
{
    if (!r->place || !r->readers || !it->hash || it->size > SMALL_FILE || it->size < 0 || temp_named(it->rel)) return NULL;
    restore_small *f = NULL;
    sqlite3_reset(r->find);
    sqlite3_bind_int64(r->find, 1, it->version_id);
    if (bd_row(cat, r->find)) {
        const char *rel = (const char *)sqlite3_column_text(r->find, 0);
        int64_t media_id = sqlite3_column_int64(r->find, 1);
        int sealed = sqlite3_column_int(r->find, 2);
        if (rel && bd_stored_path_safe(rel) && !(sealed && !cat->have_key)) {
            if (!r->store || r->store->media_id != media_id) {
                bd_store_close(r->store);
                r->store = bd_store_open(cat, media_id);
                if (r->store) {
                    r->store->hide_names = bd_media_hides_names(cat, media_id, NULL);
                    char *at = r->store->ops->local_path ? r->store->ops->local_path(r->store, "") : NULL;
                    if (at) bd_crew_use(r->readers, readers_for(at));
                    free(at);
                }
            }
            if (r->store && r->store->ops->local_path && (f = calloc(1, sizeof(*f))) != NULL) {
                f->src = r->store->ops->local_path(r->store, rel);
                f->key = sealed ? cat->key : NULL;
                f->it = *it;
                f->file.h = -1;
                f->mem = (size_t)it->size + 512;
                if (!f->src) {
                    free(f);
                    f = NULL;
                }
            }
        }
    }
    sqlite3_reset(r->find);
    return f;
}

/* What restore_file does for a file whose place there is free, done from
 * what was read ahead: 1 if it is on its way (restore_small_over tells what
 * became of it), 0 to go the ordinary way. rel: its path under where the
 * files go. */
static int restore_small_put(restore_run *r, restore_small *f, const char *rel, const char *dest)
{
    bd_crew_wait(r->readers, &f->run->task);
    r->read_bytes -= f->mem;
    if (!--f->run->left) free(f->run);
    f->run = NULL;
    if (f->rc != 0 || r->no_room || (r->max_file >= 0 && f->it.size > r->max_file)) return 0;
    if (!r->place->ops->nothing_at(r->place, rel) || !r->place->ops->folder_ready(r->place, rel)) return 0;
    char *dir = parent_folder(dest);
    if (dir && (!r->link_free || strcmp(dir, r->link_free) != 0)) {
        char *link = link_on_way(r->dest_root, dest, NULL);
        if (link) {
            free(link);
            free(dir);
            return 0;
        }
        free(r->link_free);
        r->link_free = dir;
        dir = NULL;
    }
    free(dir);
    if (!r->link_free || !(f->dest = bd_strdup(dest)) || !(f->tmp = bd_temp_name(dest, 0))) return 0;
    if (!r->run && !(r->run = calloc(1, sizeof(*r->run)))) return 0;
    r->run->task.fn = restore_write_do;
    r->run->v[r->run->n++] = f;
    r->run->bytes += f->mem;
    r->write_bytes += f->mem;
    r->nqueued++;
    return 1;
}

static void restore_writes_put(restore_run *r)
{
    restore_run_of *w = r->run;
    if (!w) return;
    r->run = NULL;
    if (r->writing_last) r->writing_last->next = w;
    else r->writing = w;
    r->writing_last = w;
    r->nwriting++;
    bd_crew_put(r->writers, &w->task);
}

/* Wait for all but the last keep runs handed to the writers. A file written
 * waits for its group's flush; one that could not be goes the ordinary way
 * now. As restore_file; the first answer that is not 0 is kept. */
static int restore_writes_over(bd_catalog *cat, restore_run *r, size_t keep, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    int result = 0;
    if (!keep || (r->run && (r->run->n == RUN_FILES || r->run->bytes >= RUN_BYTES))) restore_writes_put(r);
    while (r->nwriting > keep) {
        restore_run_of *w = r->writing;
        bd_crew_wait(r->writers, &w->task);
        if (!(r->writing = w->next)) r->writing_last = NULL;
        r->nwriting--;
        for (int i = 0; i < w->n; i++) {
            restore_small *f = w->v[i];
            const restore_file_item *it = &f->it;
            r->write_bytes -= f->mem;
            r->nqueued--;
            restore_pending p = {f->file, f->tmp, f->dest, f->dest, (char *)it->hash, (char *)it->source_name, (char *)it->rel,
                                 (char *)it->when, NULL, it->version_id, it->node_id, it->size, it->mtime, (int64_t)f->got, 0,
                                 it->older, it->newer_had_copies, it->attrs};
            if (!f->werr && pending_push(r, &p) != 0) {
                bd_new_file_close(&f->file);
                bd_remove(f->tmp);
                f->werr = ENOMEM;
            }
            if (f->werr && !result) {
                if (r->place->ops->forget) r->place->ops->forget(r->place);
                cat->prog_bytes -= it->size; /* read again, and counted then */
                result = restore_file(cat, r, it, f->dest, stats, log, log_ctx);
            }
            restore_small_free(f);
        }
        free(w);
    }
    return result;
}

/* Nothing more is read or written: what is on its way is dropped. */
static void restore_small_end(restore_run *r)
{
    bd_crew_free(r->writers);
    restore_run_of *w = r->run;
    if (w) {
        w->next = r->writing;
        r->writing = w;
    }
    while ((w = r->writing) != NULL) {
        r->writing = w->next;
        for (int i = 0; i < w->n; i++) {
            restore_small *f = w->v[i];
            if (w->task.state == 3 && !f->werr) {
                bd_new_file_close(&f->file);
                if (!r->dest_gone) bd_remove(f->tmp);
            }
            restore_small_free(f);
        }
        free(w);
    }
    bd_crew_free(r->readers);
    bd_store_close(r->place);
    bd_settler_close(r->settler);
    free(r->link_free);
    r->writers = r->readers = NULL;
    r->run = r->writing = r->writing_last = NULL;
    r->nwriting = 0;
    r->nqueued = 0;
    r->place = NULL;
    r->settler = NULL;
    r->link_free = NULL;
}

/* place: checked_place, to use and note what is known to be there; NULL
 * for neither. */
static bd_status restore_run_begin(bd_catalog *cat, restore_run *r, const char *dest_root, const bd_restore_opts *opts,
                                   const char *place)
{
    memset(r, 0, sizeof(*r));
    r->max_file = -1;
    r->began_ms = bd_now_ms();
    bd_status ds = bd_restore_dest_ok(cat, dest_root);
    if (ds != BD_OK) return ds;
    r->keep_both = opts ? opts->keep_both : 0;
    r->wiped = bd_drives_wiped(cat);
    if (sqlite3_prepare_v2(cat->db, FIND_COPY_SQL, -1, &r->find, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, ANY_COPY_SQL, -1, &r->any, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, HAS_COPY_SQL, -1, &r->has, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, ELSEWHERE_SQL, -1, &r->elsewhere, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "prepare restore");
    r->dest_root = bd_strdup(dest_root ? dest_root : "");
    if (!r->dest_root) return BD_ERR_NOMEM;
    r->max_file = dest_file_limit(dest_root);
    r->holes = dest_keeps_holes(dest_root);
    if (r->holes && sqlite3_prepare_v2(cat->db, TRAITS_SQL, -1, &r->traits, NULL) != SQLITE_OK) r->traits = NULL;
    /* Made at once, so a drive that is not there, a name the system does not
     * allow or a folder that cannot be written to is said once, with why,
     * and not for every file. */
    bd_stat_t dst;
    if (bd_stat(dest_root, &dst) != 0) {
        errno = 0;
        if (opts && opts->behind_only)
            return bd_fail(cat, BD_ERR_IO, "%s is not there: its disk may have been unplugged. Nothing was changed", dest_root);
        if (bd_mkdirs(dest_root) != 0) {
            char buf[96];
            int e = errno;
            return bd_fail(cat, BD_ERR_IO, "the folder to restore to, %s, cannot be made: %s. Nothing was restored", dest_root,
                           dest_error_text(e, buf, sizeof(buf)));
        }
        r->dest_made = 1;
    }
    r->held = bd_hold_folder(dest_root);
    if (bd_drive_volume_key(dest_root, r->dest_volume, sizeof(r->dest_volume)) != 0) r->dest_volume[0] = '\0';
    beside_day(r->day, sizeof(r->day));
    /* What was found there counts for one place: a restore to another
     * forgets it first. Without the table it is only not used. */
    if (place && checked_begin(cat) == 0) {
        sqlite3_stmt *q;
        int same = 0;
        if (sqlite3_prepare_v2(cat->db, CHECKED_FOR_SQL, -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_text(q, 1, place, -1, SQLITE_STATIC);
            same = sqlite3_step(q) == SQLITE_ROW;
            sqlite3_finalize(q);
        }
        if (same || (bd_exec(cat, "DELETE FROM restore_checked") == 0 && bd_setting_set(cat, "restore_checked_for", place) == 0)) {
            char now[32];
            snprintf(now, sizeof(now), "%lld", (long long)bd_now_ms());
            bd_setting_set(cat, "restore_checked_ms", now);
            if (sqlite3_prepare_v2(cat->db, CHECKED_SQL, -1, &r->checked, NULL) != SQLITE_OK) r->checked = NULL;
            r->checked_any = one_row(cat, "SELECT 1 FROM restore_checked WHERE ?1 LIMIT 1", 1);
        }
    }
    return BD_OK;
}

/* Record the copies found missing or damaged, on the drives still there,
 * and let go of the rest. */
static void restore_run_end(bd_catalog *cat, restore_run *r, bd_log_fn log, void *log_ctx)
{
    if (r->marks.n) {
        int txn = bd_txn_begin(cat);
        int64_t dropped = bd_copy_marks_apply(cat, &r->marks);
        if (dropped < 0) bd_logf(log, log_ctx, "cannot record the copies found damaged or missing: %s", sqlite3_errmsg(cat->db));
        bd_txn_end(cat, txn, dropped >= 0);
    }
    for (size_t k = 0; k < sizeof(r->read_errors) / sizeof(r->read_errors[0]); k++) {
        if (r->read_errors[k]) bd_say_read_errors(cat, r->read_errors[k], log, log_ctx);
        r->read_errors[k] = 0;
    }
    bd_copy_marks_free(&r->marks);
    restore_small_end(r);
    /* Files written but never flushed (the restore failed on the way):
     * only temp files, removed. */
    for (size_t i = 0; i < r->npending; i++) {
        bd_new_file_close(&r->pending[i].file);
        if (!r->dest_gone) bd_remove(r->pending[i].tmp);
        restore_pending_free(&r->pending[i]);
    }
    free(r->pending);
    r->pending = NULL;
    r->npending = r->cappending = 0;
    r->pending_bytes = 0;
    /* Files found there but never flushed: not counted. */
    for (size_t i = 0; i < r->nthere; i++) free(r->there[i].path);
    free(r->there);
    r->there = NULL;
    r->nthere = r->capthere = 0;
    checked_flush(cat, r);
    sqlite3_finalize(r->find);
    sqlite3_finalize(r->any);
    sqlite3_finalize(r->has);
    sqlite3_finalize(r->same);
    sqlite3_finalize(r->elsewhere);
    sqlite3_finalize(r->checked);
    for (int i = 0; i < 2; i++) {
        sqlite3_finalize(r->marked[i]);
        r->marked[i] = NULL;
    }
    bd_store_close(r->store);
    free(r->rows);
    for (size_t i = 0; i < r->nmade; i++) free(r->made[i]);
    free(r->made);
    r->made = NULL;
    r->nmade = r->capmade = 0;
    bd_release_folder(r->held);
    r->held = NULL;
    if (r->dest_root && r->dest_made && !r->dest_gone) bd_rmdir_empty(r->dest_root); /* nothing went into it */
    free(r->dest_root);
    free(r->link_said);
    r->link_said = NULL;
    sqlite3_finalize(r->traits);
    r->find = r->any = r->has = r->same = r->elsewhere = r->checked = r->traits = NULL;
    r->rows = NULL;
    r->nrows = r->caprows = 0;
    r->dest_root = NULL;
    r->store = NULL;
}

static bd_status restore_gone(bd_catalog *cat, const restore_run *r)
{
    return bd_fail_drive_gone(cat, r->gone_id,
                              "\"%s\" stopped answering or was unplugged during the restore. What was restored is kept, and nothing on"
                              " the drive was marked missing or damaged; plug it in again and run the same restore again",
                              NULL);
}

/* The restore stopped: nothing can be written to where, for the reason e. */
static bd_status restore_cannot_write(bd_catalog *cat, const restore_run *r, const char *where, int e)
{
    char buf[96];
    if (r->dest_gone)
        return bd_fail(cat, BD_ERR_IO,
                       "the disk being restored to (%s) stopped answering or was unplugged, so the restore stopped. What was"
                       " restored is kept; plug it in again and run the same restore again: it carries on with the rest",
                       where);
    if (disk_full(e))
        return bd_fail(cat, BD_ERR_IO,
                       "%s is full, so the restore stopped. What was restored is kept; make room there, or choose another"
                       " folder, and run the same restore again",
                       where);
    return bd_fail(cat, BD_ERR_IO, "%s cannot be written to (%s), so the restore stopped. What was restored is kept", where,
                   dest_error_text(e, buf, sizeof(buf)));
}

/* The half-written files a restore cut short (a power cut, a kill) left in
 * the folder it wrote to: named as the restore names them,
 * <file>.brodalf-tmp or <file>.<n>.brodalf-tmp, where <file> is the name of
 * a file this database knows (or, for a name too long for that, a short temp
 * name: bd_temp_name_is_short) and the temp name itself is not one
 * (critique 0.23.0, U156). Only BRODALF's own temp files (owner's answer
 * 67). */
typedef struct {
    char **rel, **base;
    size_t n, cap;
} restore_left;

/* The name of the file that name, bl long, is beside when it is one of
 * beside_path's ("a (restored 2026-11-27 2).txt": "a.txt"), or NULL. */
static char *beside_original(const char *name, size_t bl)
{
    static const char mark[] = " (restored ";
    for (size_t i = 0; i + sizeof(mark) - 1 + 11 <= bl; i++) {
        if (strncmp(name + i, mark, sizeof(mark) - 1) != 0) continue;
        size_t k = i + sizeof(mark) - 1;
        while (k < bl && ((name[k] >= '0' && name[k] <= '9') || name[k] == '-' || name[k] == ' ')) k++;
        if (k < bl && name[k] == ')') return bd_sprintf("%.*s%.*s", (int)i, name, (int)(bl - k - 1), name + k + 1);
    }
    return NULL;
}

static int restore_left_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    restore_left *l = ctx;
    size_t n = strlen(rel), m = sizeof(BD_TMP_MARKER) - 1;
    if (st->is_dir || !st->is_file || st->is_link || n <= m || strcmp(rel + n - m, BD_TMP_MARKER) != 0) return 0;
    const char *name = bd_rel_basename(rel);
    size_t bl = strlen(name) - m;
    /* <file>.<n>: the n-th name tried. */
    size_t k = bl;
    while (k > 0 && name[k - 1] >= '0' && name[k - 1] <= '9') k--;
    if (k < bl && k > 1 && name[k - 1] == '.') bl = k - 1;
    if (!bl) return 0;
    int brief = bd_temp_name_is_short(name); /* BRODALF's by its name alone */
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        char **r = realloc(l->rel, cap * sizeof(*r)), **b = r ? realloc(l->base, cap * sizeof(*b)) : NULL;
        if (r) l->rel = r;
        if (!b) return 1;
        l->base = b;
        l->cap = cap;
    }
    l->rel[l->n] = bd_strdup(rel);
    /* A file restored beside another was written under its longer name. */
    char *before = NULL;
    if (!brief) before = beside_original(name, bl);
    l->base[l->n] = brief ? bd_strdup("") : before ? before : bd_sprintf("%.*s", (int)bl, name);
    if (!l->rel[l->n] || !l->base[l->n]) {
        free(l->rel[l->n]);
        free(l->base[l->n]);
        return 1;
    }
    l->n++;
    return 0;
}

bd_status bd_restore_leftovers(bd_catalog *cat, const char *folder, int remove, int64_t *n, int64_t *bytes)
{
    if (n) *n = 0;
    if (bytes) *bytes = 0;
    bd_stat_t st;
    if (!folder || !folder[0]) return BD_OK;
    if (bd_stat(folder, &st) != 0 || !st.is_dir) {
        /* On a disk not plugged in now: once a restore to it is done. */
        if (remove) bd_setting_set(cat, "restore_left_in", folder);
        return BD_OK;
    }
    restore_left l = {0};
    bd_walk(folder, restore_left_cb, NULL, &l);
    bd_status s = BD_OK;
    if (l.n) {
        sqlite3_stmt *ins = NULL, *q = NULL;
        if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS restore_left(name TEXT PRIMARY KEY, known INTEGER NOT NULL DEFAULT 0);"
                         "DELETE FROM temp.restore_left") != 0 ||
            sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO temp.restore_left(name) VALUES (?)", -1, &ins, NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "look for half-written files");
        } else {
            for (size_t i = 0; i < l.n; i++) {
                sqlite3_bind_text(ins, 1, l.base[i], -1, SQLITE_STATIC);
                sqlite3_step(ins);
                sqlite3_reset(ins);
                sqlite3_bind_text(ins, 1, bd_rel_basename(l.rel[i]), -1, SQLITE_STATIC);
                sqlite3_step(ins);
                sqlite3_reset(ins);
            }
            if (bd_exec(cat, "UPDATE temp.restore_left SET known=1 WHERE name IN (SELECT n.name FROM nodes n"
                             " JOIN temp.restore_left r ON r.name=n.name)") != 0 ||
                sqlite3_prepare_v2(cat->db, "SELECT known FROM temp.restore_left WHERE name=?", -1, &q, NULL) != SQLITE_OK) {
                s = bd_fail_db(cat, "look for half-written files");
            } else {
                for (size_t i = 0; i < l.n; i++) {
                    int known_base = !l.base[i][0], known_self = 0;
                    sqlite3_bind_text(q, 1, l.base[i], -1, SQLITE_STATIC);
                    if (!known_base && sqlite3_step(q) == SQLITE_ROW) known_base = sqlite3_column_int(q, 0);
                    sqlite3_reset(q);
                    sqlite3_bind_text(q, 1, bd_rel_basename(l.rel[i]), -1, SQLITE_STATIC);
                    if (sqlite3_step(q) == SQLITE_ROW) known_self = sqlite3_column_int(q, 0);
                    sqlite3_reset(q);
                    if (!known_base || known_self) continue;
                    char *p = bd_path_join(folder, l.rel[i]);
                    bd_stat_t fs;
                    if (p && bd_stat(p, &fs) == 0 && (!remove || bd_remove_left(p) == 0)) {
                        if (n) (*n)++;
                        if (bytes) *bytes += fs.size;
                    }
                    free(p);
                }
            }
        }
        sqlite3_finalize(ins);
        sqlite3_finalize(q);
        bd_exec(cat, "DELETE FROM temp.restore_left");
    }
    for (size_t i = 0; i < l.n; i++) {
        free(l.rel[i]);
        free(l.base[i]);
    }
    free(l.rel);
    free(l.base);
    return s;
}

/* The folders made by the restore get the marks or permissions they had
 * (nodes.attrs), once everything is in them, those inside others first:
 * nothing could be put into a read-only one. Folders that were there are
 * left as they are. */
static void restore_folder_attrs(bd_catalog *cat, restore_run *r, int flat)
{
    sqlite3_stmt *q;
    if (!r->nmade || r->dest_gone) return;
    if (sqlite3_prepare_v2(cat->db, "SELECT s.name, n.rel_path, n.attrs FROM nodes n JOIN sources s ON s.id=n.source_id"
                                    " WHERE n.is_dir=1 AND n.attrs<>0 ORDER BY length(n.rel_path) DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    qsort(r->made, r->nmade, sizeof(*r->made), cmp_text);
    while (bd_row(cat, q)) {
        const char *name = (const char *)sqlite3_column_text(q, 0), *rel = (const char *)sqlite3_column_text(q, 1);
        char *dest = name && rel && *rel ? restore_dest(r->dest_root, flat, name, rel) : NULL;
        if (dest && bsearch(&dest, r->made, r->nmade, sizeof(*r->made), cmp_text)) bd_set_attrs(dest, sqlite3_column_int64(q, 2));
        free(dest);
    }
    sqlite3_finalize(q);
}

/* The folder whose disk went away while a restore wrote to it (or was not
 * there when its half-written files were to be removed): they are removed
 * once a restore to it is done. */
#define RESTORE_LEFT_IN "restore_left_in"

static void restore_left_clear(bd_catalog *cat, const char *dest_root, bd_log_fn log, void *log_ctx)
{
    char *full = bd_full_path(dest_root);
    sqlite3_stmt *q;
    int left = 0;
    if (full && sqlite3_prepare_v2(cat->db, "SELECT 1 FROM settings WHERE key='" RESTORE_LEFT_IN "' AND value=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, full, -1, SQLITE_STATIC);
        left = sqlite3_step(q) == SQLITE_ROW;
        sqlite3_finalize(q);
    }
    int64_t n = 0;
    if (left && bd_restore_leftovers(cat, full, 1, &n, NULL) == BD_OK) {
        bd_setting_del(cat, RESTORE_LEFT_IN);
        if (n) bd_logf(log, log_ctx, n == 1 ? "removed %lld half-written file the restore cut short before left there"
                                            : "removed %lld half-written files the restore cut short before left there", (long long)n);
    }
    free(full);
}

/* Files that go back into the backup root they are from are noted before the
 * first is written, and saved (restore_waits): whatever ends the restore, a
 * power cut too, those not back yet are not taken for deleted ones by the next
 * scan (bd_waits_settle). in: restore_tables_pick. The number of roots
 * restored to their place, or -1. */
static int restore_waits_note(bd_catalog *cat, const restore_tables *t, int64_t source_id, const char *in, int flat, const char *dest_root,
                              const bd_restore_opts *opts)
{
    typedef struct { int64_t id; char *name; } root_name;
    root_name *v = NULL;
    size_t n = 0;
    int here = 0, ok = 1;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, name FROM sources WHERE ?1=0 OR id=?1", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, source_id);
    while (ok && bd_row(cat, q)) {
        root_name *more = realloc(v, (n + 1) * sizeof(*v));
        if (!more) { ok = 0; break; }
        v = more;
        v[n].id = sqlite3_column_int64(q, 0);
        v[n++].name = bd_strdup(sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : "");
    }
    sqlite3_finalize(q);
    int own = -1;
    for (size_t i = 0; ok && i < n; i++) {
        char *to = flat ? bd_strdup(dest_root) : v[i].name ? bd_path_join(dest_root, v[i].name) : NULL;
        int is = to && bd_source_at(cat, to) == v[i].id;
        free(to);
        if (!is) continue;
        if (!here++ && (own = bd_txn_begin(cat)) < 0) { ok = 0; break; }
        /* The person puts it there: so that is its disk, a new one too. */
        bd_root_disk_accept(cat, v[i].id);
        /* At a date before, only what has the same place now. */
        if (restore_prepare(cat, t, "INSERT OR IGNORE INTO restore_waits(node_id) SELECT n.id FROM ",
                            " WHERE n.is_dir=0 AND (n.deleted=0 OR n.left_out<>0) AND n.source_id=?10 AND n.current_version_id IS NOT NULL AND " THEN_PATH " IS NULL AND" RESTORE_WHERE " AND ?3=?3", &q) != 0) {
            ok = 0;
            break;
        }
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, 0);
        sqlite3_bind_int(q, 4, restore_asks(opts));
        sqlite3_bind_int64(q, 7, restore_before(opts));
        sqlite3_bind_int64(q, 10, v[i].id);
        ok = sqlite3_step(q) == SQLITE_DONE;
        sqlite3_finalize(q);
    }
    if (own >= 0 && bd_txn_end(cat, own, ok) != 0) ok = 0;
    for (size_t i = 0; i < n; i++) free(v[i].name);
    free(v);
    if (ok && here && bd_catalog_save(cat) != BD_OK) ok = 0;
    return ok ? here : -1;
}

/* The net below every restore of more than one version: each file that was there in the
 * state asked for, by the database alone and not by what picks the files (RESTORE_WHERE),
 * is one of those that the restore went through, or is named here with why it is not. The
 * only reasons there are: it came with the change that is undone; or it was there when that
 * began, a drive holds it, and it went since, of which nothing here knows more, however the
 * change was told (files_gone_since). A file that is left out
 * otherwise is BRODALF's own mistake; it counts in files_unaccounted, and the
 * restore is no success. 0, or -1. */
static int restore_net(bd_catalog *cat, const restore_tables *t, int64_t source_id, const char *in, const bd_restore_opts *opts, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    static const char THERE[] =
        "SELECT COALESCE(" THEN_PATH ", s.name||'/'||n.rel_path), COALESCE((SELECT b.came FROM temp.restore_back b WHERE b.node_id=n.id AND NOT b.take), ?4&7=2 AND " CLEARED_JUNK("n") ", 0),"
        " EXISTS(SELECT 1 FROM copies c WHERE c.version_id=n.current_version_id AND c.state='ok'), n.id IN (SELECT node_id FROM temp.restore_gone) FROM ";
    static const char rest[] =
        " JOIN sources s ON s.id=n.source_id WHERE n.is_dir=0"
        " AND CASE WHEN ?7>0 THEN " THEN_THERE " WHEN n.id IN (SELECT node_id FROM temp.restore_gone) THEN 1"
        "  WHEN ?4&7 IN (3,6,7) THEN n.id IN (SELECT node_id FROM temp.restore_back WHERE NOT take AND came=0)" /* none there before that */
        "  WHEN ?4&7=1 THEN n.deleted<>0 WHEN ?4&7=2 THEN 1 ELSE n.deleted=0 OR n.left_out<>0 OR n.id IN (SELECT node_id FROM temp.restore_back WHERE NOT take AND came=3) END"
        /* What a skip rule leaves out is there as far as a drive has it. */
        " AND (NOT " LEFT_OUT_OF_BACKUPS " OR (?4<" BD_STR(RESTORE_NO_LEFT_OUT) " AND EXISTS(SELECT 1 FROM versions av JOIN copies ac ON ac.version_id=av.id WHERE av.node_id=n.id AND ac.state='ok')))"
        " AND (?1=0 OR n.source_id=?1 OR (?7>0 AND ts.source_id=?1)) AND (?2='' OR COALESCE(CASE WHEN ?7>0 THEN ts.rel_path END, n.rel_path)=?2"
        "  OR substr(COALESCE(CASE WHEN ?7>0 THEN ts.rel_path END, n.rel_path),1,length(?2)+1)=?2||'/')"
        " AND NOT COALESCE((" RESTORE_WHERE "),0) AND ?3=?3 ORDER BY n.id";
    sqlite3_stmt *q;
    if (restore_mode(opts) == 4) return 0; /* bd_catch_up says what is left */
    if (restore_prepare(cat, t, THERE, rest, &q) != 0) return -1;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, 0);
    sqlite3_bind_int(q, 4, restore_asks(opts));
    sqlite3_bind_int64(q, 7, restore_before(opts));
    int rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        const char *file = (const char *)sqlite3_column_text(q, 0);
        const int came = sqlite3_column_int(q, 1);
        if (sqlite3_column_int(q, 3)) {
            if (++stats->files_gone_since > NO_COPY_NAMED) bd_applog("there before the change of many files, gone since, and not in this restore: %s", file ? file : "?");
            else bd_logf(log, log_ctx, "%s: it was there before the change of many files and is gone from its folder since, and nothing shows that the change took it: it is not in this restore; the drives hold it (deleted lists it)", file ? file : "?");
            continue;
        }
        if (!came) {
            stats->files_unaccounted++;
            bd_logf(log, log_ctx, "%s is in the database as there, and was left out of this restore, for no reason that BRODALF can say: take it as not restored", file ? file : "?");
            continue;
        }
        stats->files_came_left_out++;
        if (came >= 2) stats->files_came_unsure++;
        bd_logf(log, log_ctx, !sqlite3_column_int(q, 2) ? "%s: came with the change of many files, so it is left out; no drive has it"
                              : came == 1 ? "%s: came with the change of many files, so it is left out; the drives keep it (versions lists it)"
                                          : "%s: was new with the change of many files, so it is left out; if it is yours, get it with restore-version (versions lists it)", file ? file : "?");
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) return -1;
    /* Only what a change hit: how many others there are. */
    if (restore_mode(opts) == 3 || restore_mode(opts) == 6) {
        if (restore_prepare(cat, t, "SELECT COUNT(*) FROM ", " WHERE n.is_dir=0 AND n.deleted=0 AND " BD_SQL_ACTIVE("n") " AND (?1=0 OR n.source_id=?1) AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/')"
                            " AND NOT COALESCE((" RESTORE_WHERE "),0) AND n.id NOT IN (SELECT node_id FROM temp.restore_back WHERE NOT take)"
                            " AND EXISTS(SELECT 1 FROM versions av JOIN copies ac ON ac.version_id=av.id WHERE av.node_id=n.id AND ac.state='ok') AND ?3=?3", &q) != 0) return -1;
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, 0);
        sqlite3_bind_int(q, 4, restore_asks(opts));
        sqlite3_bind_int64(q, 7, restore_before(opts));
        rc = sqlite3_step(q);
        if (rc == SQLITE_ROW) stats->files_others = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
        if (rc != SQLITE_ROW) return -1;
    }
    if (stats->files_gone_since > NO_COPY_NAMED)
        bd_logf(log, log_ctx, "%lld more that were there before the change of many files are gone since and not in this restore: only the first %d are named here, the others in the log file",
                (long long)(stats->files_gone_since - NO_COPY_NAMED), NO_COPY_NAMED);
    if (restore_prepare(cat, t, "SELECT s.name, r.was, n.rel_path, COALESCE((" RESTORE_WHERE "),0) FROM ", " JOIN sources s ON s.id=n.source_id JOIN temp.restore_renamed r ON r.node_id=n.id"
                        " WHERE (?1=0 OR n.source_id=?1) AND (?2='' OR n.rel_path=?2 OR substr(n.rel_path,1,length(?2)+1)=?2||'/') AND ?3=?3 ORDER BY n.id", &q) != 0) return -1;
    sqlite3_bind_int64(q, 1, source_id);
    sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
    sqlite3_bind_int64(q, 3, 0);
    sqlite3_bind_int(q, 4, restore_asks(opts));
    sqlite3_bind_int64(q, 7, restore_before(opts));
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        stats->files_other_name++;
        bd_logf(log, log_ctx, sqlite3_column_int(q, 3) ? "%s/%s: the scan that found an encrypted file in its place found its contents under another name too, and took that for its new one: it is in this restore as %s"
                                                       : "%s/%s: the scan that found an encrypted file in its place found its contents under another name too, and took that for its new one, which is not in this restore: %s",
                (const char *)sqlite3_column_text(q, 0), (const char *)sqlite3_column_text(q, 1), (const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* As they were before a change of many files, and into the root itself on a PC
 * that a scan said nothing of yet: the database takes them so too, or the next
 * scan would hold the good files against what the change left (bd_behind_before). */
static bd_status restore_before_here(bd_catalog *cat, int64_t source_id, const char *prefix, int flat, const char *dest_root, int64_t before_ms, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_status s = BD_OK;
    int64_t last = 0;
    while (s == BD_OK) {
        sqlite3_stmt *q;
        char *to = NULL;
        if (sqlite3_prepare_v2(cat->db, "SELECT id, name FROM sources WHERE (?1=0 OR id=?1) AND id>?2 ORDER BY id LIMIT 1", -1, &q, NULL) != SQLITE_OK) return bd_fail_db(cat, "prepare restore");
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_int64(q, 2, last);
        int more = sqlite3_step(q) == SQLITE_ROW;
        if (more) {
            last = sqlite3_column_int64(q, 0);
            to = flat ? bd_strdup(dest_root) : bd_path_join(dest_root, (const char *)sqlite3_column_text(q, 1));
        }
        sqlite3_finalize(q);
        if (!more) break;
        if (to && bd_source_at(cat, to) == last) s = bd_behind_before(cat, last, prefix, before_ms, stats, log, log_ctx);
        free(to);
    }
    return s;
}

/* What a restore says of a file that it was to bring as it was before a change of many files, and how it counts: by
 * whether the file is in its place now (placed), never by what was to come. */
typedef struct { const char *root, *rel, *at; int hit, taken, early, late, older, waits, never, placed; } restore_before_file;
static void restore_say_before(const restore_before_file *f, int mode, int told_by_file, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    const int undone = (f->hit && mode != 3) || f->taken, unsure = f->taken ? f->taken == CHANGE_UNSURE : f->hit == CHANGE_UNSURE;
    if (!f->placed) {
        if (!undone && !f->early && !f->at && !(mode == 3 && f->waits)) return; /* 3: every file it goes about is of the change */
        stats->files_before_waits += f->waits;
        stats->files_before_never += f->never;
        if (f->waits)
            bd_logf(log, log_ctx, "%s/%s: not here yet: a change of many files hit it, and as it was before that it is only on a drive that is not plugged in, or is marked lost", f->root, f->rel);
        return;
    }
    if (undone && unsure) stats->files_unsure++;
    else if (undone && !f->older) stats->files_as_before++;
    else if (!undone && f->early) stats->files_unsure++;
    if (f->taken) return; /* named as the database took it so */
    if (f->hit == CHANGE_UNSURE) {
        bd_logf(log, log_ctx, "%s/%s: whether the change of many files hit it cannot be told from its contents: brought back as it was before %s; what it held "
                "after that is kept (versions lists it)", f->root, f->rel, f->at);
    } else if (undone) {
        bd_logf(log, log_ctx, "%s/%s: brought back as it was before %s, when a scan found it encrypted or gone with the change of many files; "
                "what that left is kept (versions lists it)", f->root, f->rel, f->at);
    } else if (f->at) {
        /* Not the latest backed-up contents: those are from an
         * earlier burst of the change (U111). */
        stats->files_before_burst++;
        if (told_by_file) stats->files_burst_unsure++;
        bd_logf(log, log_ctx, "%s/%s: brought back as it was before %s, when a scan found it and many of the "
                "other changed files rewritten at once; what it found then is kept (versions lists it)", f->root, f->rel, f->at);
    }
    if (f->late) {
        stats->files_burst_unsure++;
        stats->files_after_burst++;
        bd_logf(log, log_ctx, "%s/%s: it had changed with many others in a scan of the week before too, and was backed up like that: it comes as that scan found it; "
                "if that was not you, versions lists the ones before", f->root, f->rel);
    }
}

bd_status bd_restore_ex(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                        const bd_restore_opts *opts, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    int mode = restore_mode(opts);
    bd_restore_opts since;
    bd_restore_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    bd_cancel_reset(cat);
    bd_unlisted_look_all(cat, log, log_ctx);
    bd_exec(cat, "DELETE FROM temp.restore_conflicts; DELETE FROM temp.restore_no_room; DELETE FROM temp.restore_undone");
    if (!rel_prefix) rel_prefix = "";
    char *prefix = bd_strdup(rel_prefix);
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';
    int flat = restore_flat(cat, source_id);

    sqlite3_stmt *q = NULL;
    restore_run run;
    restore_tables tables = {0, 0, 0, 0, 0};
    const char *in = "";
    memset(&run, 0, sizeof(run));
    char *place = checked_place(flat, dest_root);
    bd_status s = place ? restore_run_begin(cat, &run, dest_root, opts, place) : BD_ERR_NOMEM;
    free(place);
    if (s != BD_OK) goto done;
    run.grouped = 1;
    run.then = restore_before(opts) > 0;
    if (mode >= 5) {
        /* Which change it undoes, said once: into the root itself, the database
         * then takes the files as they were before that. */
        since = *opts;
        if (since.before_ms <= 0 && (since.before_ms = bd_change_since(cat)) < 0) {
            s = bd_fail_db(cat, "look for a change of many files at once");
            goto done;
        }
        opts = &since;
    }
    if ((run.then || (mode == 5 && opts->before_ms > 0)) && !cat->read_only && (s = restore_before_here(cat, source_id, prefix, flat, dest_root, opts->before_ms, mode == 5 ? stats : NULL, log, log_ctx)) != BD_OK) goto done;
    marked_retry(cat, source_id, prefix, opts, 0, NULL, log, log_ctx);
    if (restore_tables_begin(cat, &tables, opts, 1) != 0 || !(in = restore_tables_pick(cat, &tables, source_id, prefix, opts))) {
        s = bd_fail_db(cat, "prepare restore");
        goto done;
    }
    static const char cols[] =
                                "SELECT n.id, n.rel_path, n.is_dir, s.name, v.id, v.hash, v.size,"
                                /* The date it had when it last held that. */
                                " CASE WHEN ?7>0 AND ts.node_id IS NOT NULL AND v.id IS ts.version_id THEN ts.mtime_ns"
                                "  WHEN v.id IS n.current_version_id AND (?7<=0 OR ts.node_id IS NULL) THEN n.mtime_ns ELSE"
                                "  COALESCE((SELECT pp.mtime_ns FROM past pp WHERE pp.node_id=n.id AND pp.version_id=v.id"
                                "   AND (?7<=0 OR pp.to_job<=(SELECT job FROM temp.then_job)) ORDER BY pp.to_job DESC LIMIT 1), v.mtime_ns) END,"
                                " CASE WHEN ?7>0 AND ts.node_id IS NOT NULL THEN COALESCE(ts.btime_ns, n.btime_ns) ELSE n.btime_ns END,"
                                /* With ?7 (before_ms), older than the version it had then
                                 * (critique 0.25.0, 12), else than the current one. */
                                " " RESTORE_OLDER ","
                                /* Said of those alone. */
                                " CASE WHEN NOT " RESTORE_OLDER " THEN 0 WHEN " GIVEN_BACK " THEN (SELECT b.older=2 FROM temp.restore_back b WHERE b.node_id=n.id) WHEN " NEWEST_UNREAD("v") " THEN 3 WHEN EXISTS(SELECT 1 FROM copies xc WHERE xc.version_id=CASE WHEN ?7>0 THEN " THEN_VERSION
                                "  ELSE n.current_version_id END AND xc.state='ok') THEN 2"
                                " ELSE EXISTS(SELECT 1 FROM copies xc WHERE xc.version_id=CASE WHEN ?7>0 THEN " THEN_VERSION
                                "  ELSE n.current_version_id END) END,"
                                " CASE WHEN " RESTORE_OLDER " THEN strftime('%Y-%m-%d %H:%M', CASE WHEN v.mtime_ns>0 THEN v.mtime_ns/1000000000"
                                "  ELSE v.first_seen_ms/1000 END, 'unixepoch', 'localtime') END,"
                                /* The version given is from before an earlier burst of the change: when that was. */
                                " (SELECT strftime('%Y-%m-%d %H:%M', bj.started_ms/1000, 'unixepoch', 'localtime') FROM jobs bj WHERE bj.id=(SELECT MIN(bx.first_job)"
                                "  FROM versions bx JOIN temp.restore_burst rb ON rb.job=bx.first_job WHERE bx.node_id=n.id"
                                "  AND NOT " BD_SQL_HELD("bx", "n") " AND bx.first_job>v.first_job)),"
                                " " THEN_PATH ", n.attrs, " LEFT_OUT_OF_BACKUPS ","
                                /* ... or from before a change that hit it, or may have. */
                                " (SELECT b.how FROM temp.restore_back b WHERE b.node_id=n.id AND b.take AND b.at_ms IS NOT NULL),"
                                " (SELECT strftime('%Y-%m-%d %H:%M', b.at_ms/1000, 'unixepoch', 'localtime') FROM temp.restore_back b WHERE b.node_id=n.id AND b.take),"
                                /* It comes as an earlier burst left it. */
                                " (SELECT " BD_SQL_JOB_MS("rl.job") " FROM temp.restore_late rl WHERE ?4=3 AND rl.job=v.first_job),"
                                /* Of the change that waits: of which it cannot be told, from a scan before its warning, so that a drive may have the newer. */
                                " ?4=3 AND EXISTS(SELECT 1 FROM temp.restore_back b JOIN temp.change_ev e ON e.ev=0 WHERE b.node_id=n.id AND b.take AND b.how=" BD_STR(CHANGE_UNSURE) " AND b.at_ms<e.core_ms),"
                                " COALESCE((SELECT u.how FROM temp.restore_undone u WHERE u.node_id=n.id),0) FROM ";
    static const char where[] =
                                " JOIN sources s ON s.id=n.source_id LEFT JOIN versions v ON v.id=" RESTORE_VERSION
                                " WHERE" RESTORE_WHERE " AND n.id>?3 ORDER BY n.id LIMIT ?8";
    if (restore_prepare(cat, &tables, cols, where, &q) != 0) {
        s = bd_fail_db(cat, "prepare restore");
        goto done;
    }

    const int told_by_file = mode == 3 && one_row(cat, "SELECT 1 FROM temp.restore_late WHERE ?1 LIMIT 1", 1);
    /* Totals for the progress bar. */
    sqlite3_stmt *t;
    int64_t total_files = 0, total_bytes = 0;
    if (restore_prepare(cat, &tables, "SELECT COUNT(*), COALESCE(SUM(v.size),0) FROM ",
                        " LEFT JOIN versions v ON v.id=" RESTORE_VERSION " WHERE n.is_dir=0 AND" RESTORE_WHERE " AND ?3=?3", &t) == 0) {
        sqlite3_bind_int64(t, 1, source_id);
        sqlite3_bind_text(t, 2, in, -1, SQLITE_STATIC);
        sqlite3_bind_int64(t, 3, 0);
        sqlite3_bind_int(t, 4, restore_asks(opts));
        sqlite3_bind_int64(t, 7, restore_before(opts));
        if (sqlite3_step(t) == SQLITE_ROW) {
            total_files = sqlite3_column_int64(t, 0);
            total_bytes = sqlite3_column_int64(t, 1);
        }
        sqlite3_finalize(t);
    }
    bd_progress_begin(cat, "restore", total_files, total_bytes);
    int64_t files_seen = 0, reads_before = cat->reads_failed;
    int64_t job = bd_job_start_ex(cat, "restore", 0, dest_root);
    int here = mode == 4 || cat->read_only ? 0 : restore_waits_note(cat, &tables, source_id, in, flat, dest_root, opts);
    if (here < 0)
        bd_logf(log, log_ctx, "the database could not be written before the restore: if the restore does not finish, run it again "
                              "before the next scan, or the scan counts what is not back yet as deleted");

    typedef struct {
        int64_t id, version_id, size, mtime, btime, attrs;
        int is_dir, older, newer_had_copies, left_out, hit, late, early;
        int taken; /* a change that hit it is undone in the database already (bd_behind_before): as hit */
        int asked, waits, never; /* it was gone about; it is on no drive that is here; no drive has that version */
        char *rel, *source_name, *hash, *when, *burst;
        restore_small *small; /* read ahead */
    } item;
    item *items = calloc((size_t)group_files(), sizeof(*items));
    run.placed = malloc((size_t)group_files() * sizeof(*run.placed));
    run.capplaced = run.placed ? (size_t)group_files() : 0;
    if (!run.placed) {
        free(items);
        items = NULL;
    }
    if (items) restore_small_begin(cat, &run);
    size_t top = strlen(run.dest_root);
    while (top > 0 && (run.dest_root[top - 1] == '/' || run.dest_root[top - 1] == '\\')) top--;
    int64_t last_id = 0;
    int cancelled = 0, gone = 0, full = 0, unread = 0;
    if (!items) s = bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    while (items && !cancelled && !gone && !full && !unread) {
        size_t n = 0, ahead = 0;
        run.nplaced = 0;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, last_id);
        sqlite3_bind_int(q, 4, restore_asks(opts));
        sqlite3_bind_int64(q, 7, restore_before(opts));
        sqlite3_bind_int(q, 8, group_files());
        int64_t reads = cat->reads_failed;
        while (n < (size_t)group_files() && bd_row(cat, q)) {
            item *it = &items[n++];
            it->id = last_id = sqlite3_column_int64(q, 0);
            it->rel = bd_strdup((const char *)sqlite3_column_text(q, 1));
            it->is_dir = sqlite3_column_int(q, 2);
            it->source_name = bd_strdup((const char *)sqlite3_column_text(q, 3));
            it->version_id = sqlite3_column_int64(q, 4);
            it->hash = sqlite3_column_type(q, 5) == SQLITE_NULL ? NULL : bd_strdup((const char *)sqlite3_column_text(q, 5));
            it->size = sqlite3_column_int64(q, 6);
            it->mtime = sqlite3_column_int64(q, 7);
            it->btime = sqlite3_column_int64(q, 8);
            it->older = sqlite3_column_int(q, 9);
            it->newer_had_copies = sqlite3_column_int(q, 10);
            it->when = sqlite3_column_type(q, 11) == SQLITE_NULL ? NULL : bd_strdup((const char *)sqlite3_column_text(q, 11));
            it->burst = sqlite3_column_type(q, 12) == SQLITE_NULL ? NULL : bd_strdup((const char *)sqlite3_column_text(q, 12));
            then_path_take((const char *)sqlite3_column_text(q, 13), &it->source_name, &it->rel);
            it->attrs = sqlite3_column_int64(q, 14);
            it->left_out = sqlite3_column_int(q, 15);
            it->hit = sqlite3_column_int(q, 16);
            it->late = sqlite3_column_type(q, 18) != SQLITE_NULL;
            it->early = sqlite3_column_int(q, 19);
            it->taken = sqlite3_column_int(q, 20);
            it->asked = it->waits = it->never = 0;
            if (it->hit && !it->burst) it->burst = sqlite3_column_type(q, 17) == SQLITE_NULL ? bd_strdup("?") : bd_strdup((const char *)sqlite3_column_text(q, 17));
            it->small = NULL;
        }
        sqlite3_reset(q);
        /* Not the end of the files: what it has is restored, and then it
         * stops. */
        if (cat->reads_failed != reads) unread = 1;
        if (n == 0) break;

        for (size_t i = 0; i < n && !cancelled && !gone && !full; i++) {
            item *it = &items[i];
            if (bd_cancelled(cat)) { cancelled = 1; break; }
            /* The copies of the files that come next are read already. */
            if (ahead < i) ahead = i;
            while (run.readers && ahead < n && run.read_bytes < AHEAD_BYTES / 4) {
                restore_run_of *w = calloc(1, sizeof(*w));
                if (!w) break;
                w->task.fn = restore_read_do;
                for (; ahead < n && w->n < RUN_FILES && w->bytes < RUN_BYTES; ahead++) {
                    item *a = &items[ahead];
                    if (a->is_dir || !a->rel || !a->version_id || !a->hash) continue;
                    restore_file_item rf = {a->version_id, a->size, a->mtime, a->btime, a->hash, a->source_name, a->rel,
                                            a->id, run.then || a->hit || a->taken, a->older, a->newer_had_copies, a->when, 0, a->attrs, a->left_out, NULL};
                    if (!(a->small = restore_small_of(cat, &run, &rf))) continue;
                    if (a->source_name && bd_stored_path_safe(a->rel) && (flat || bd_stored_name_safe(a->source_name))) {
                        char *at = restore_dest(dest_root, flat, a->source_name, a->rel);
                        if (at && strlen(at) > top && !run.place->ops->nothing_at(run.place, at + top + 1)) a->small->at = at;
                        else free(at);
                    }
                    a->small->run = w;
                    w->v[w->n++] = a->small;
                    w->bytes += a->small->mem;
                }
                w->left = w->n;
                run.read_bytes += w->bytes;
                if (w->n) bd_crew_put(run.readers, &w->task);
                else free(w);
            }
            /* A catalog recovered from a drive may hold anything: nothing
             * is written outside the folder chosen. */
            if (it->rel && it->source_name && (!bd_stored_path_safe(it->rel) || (!flat && !bd_stored_name_safe(it->source_name)))) {
                if (!it->is_dir) {
                    stats->files_failed++;
                    bd_report_file(cat, files_seen++, it->rel, it->size);
                }
                bd_logf(log, log_ctx, "not restored: the path stored for \"%s/%s\" could lead outside the folder you chose",
                        it->source_name, it->rel);
                continue;
            }
            char *dest = it->rel ? restore_dest(dest_root, flat, it->source_name, it->rel) : NULL;
            if (!dest) { stats->files_failed++; continue; }
            if (it->is_dir) {
                char *link = link_on_way(dest_root, dest, NULL);
                char *in = run.place && strlen(dest) > top ? bd_sprintf("%s/x", dest + top + 1) : NULL;
                if (in) run.place->ops->nothing_at(run.place, in); /* whether it is there before it is made */
                if (!link && !restore_dest_gone(&run) && restore_mkdirs(&run, dest) == 0 && in) run.place->ops->folder_made(run.place, in);
                free(in);
                if (run.dest_gone) full = 1;
                free(link);
                free(dest);
                continue;
            }
            bd_report_file(cat, files_seen++, it->rel, it->size);
            if (!it->version_id || !it->hash) {
                stats->files_no_copy++;
                restore_say_no_copy(&run, dest, 0, log, log_ctx);
                free(dest);
                continue;
            }
            restore_file_item rf = {it->version_id, it->size, it->mtime, it->btime, it->hash, it->source_name, it->rel,
                                    it->id, run.then || it->hit || it->taken, it->older, it->newer_had_copies, it->when, 0, it->attrs, it->left_out, NULL};
            /* A file named like a temp file may have the name that a file
             * waiting in the group took as its temp: the group is flushed
             * before it, and it is flushed on its own. */
            int tmp_named = temp_named(dest);
            if (tmp_named && restore_settle(cat, &run, stats, log, log_ctx) == 3) {
                full = 1;
                free(dest);
                break;
            }
            int r;
            const int64_t told = restore_outcomes(stats) + restore_waiting(&run), waits = stats->files_offline, never = stats->files_no_copy;
            if (bd_test_restore_forgets && files_seen == bd_test_restore_forgets) {
                r = 0;
            } else if (it->small && strlen(dest) > top && restore_small_put(&run, it->small, dest + top + 1, dest)) {
                it->small = NULL;
                bd_io_tick(it->size);
                r = restore_writes_over(cat, &run, run.write_bytes > AHEAD_BYTES / 2 ? 2 : WRITES_BEHIND, stats, log, log_ctx);
            } else {
                if (it->small && !it->small->run && it->small->same) rf.there = &it->small->there;
                r = restore_file(cat, &run, &rf, dest, stats, log, log_ctx);
            }
            if (r == 1) cancelled = 1;
            else if (r == 2) gone = 1;
            else if (r == 3) full = 1;
            else if (restore_outcomes(stats) + restore_waiting(&run) != told + 1) restore_unaccounted(dest, stats, log, log_ctx);
            it->asked = 1;
            it->waits = stats->files_offline > waits;
            it->never = stats->files_no_copy > never;
            free(dest);
            if (!full && (pending_full(&run) || tmp_named) && restore_settle(cat, &run, stats, log, log_ctx) == 3) full = 1;
            if (run.over == 1) cancelled = 1;
            else if (run.over == 2) gone = 1;
            else if (run.over == 3) full = 1;
        }
        /* What was written is flushed and named, also when the restore
         * stops here. */
        if (restore_settle(cat, &run, stats, log, log_ctx) == 3) full = 1;
        if (run.over == 1) cancelled = 1;
        else if (run.over == 2) gone = 1;
        else if (run.over == 3) full = 1;
        /* As it was before a change: said now that it is known what became of each file. */
        qsort(run.placed, run.nplaced, sizeof(*run.placed), by_int64);
        for (size_t i = 0; i < n; i++) {
            const item *it = &items[i];
            if (!it->asked || it->is_dir || !(it->hit || it->taken || it->early || it->burst || it->late || (mode == 3 && it->waits))) continue;
            restore_say_before(&(restore_before_file){it->source_name ? it->source_name : "", it->rel, it->burst, it->hit, it->taken, it->early, it->late, it->older, it->waits, it->never,
                                                     bsearch(&it->id, run.placed, run.nplaced, sizeof(*run.placed), by_int64) != NULL},
                               mode, told_by_file, stats, log, log_ctx);
        }
        for (size_t i = 0; i < n; i++) {
            restore_small_drop(&run, items[i].small);
            free(items[i].rel);
            free(items[i].source_name);
            free(items[i].hash);
            free(items[i].when);
            free(items[i].burst);
        }
        checked_flush(cat, &run);
    }
    free(items);
    free(run.placed);
    run.placed = NULL;
    run.capplaced = 0;
    if (stats->files_conflict)
        bd_logf(log, log_ctx, "%lld %s left alone because something else was already there",
                (long long)stats->files_conflict, stats->files_conflict == 1 ? "file was" : "files were");
    bd_report(cat, files_seen, NULL, 1);
    bd_progress_end(cat);
    if (run.no_copy > NO_COPY_NAMED)
        bd_logf(log, log_ctx, "%lld more were not restored for the same reason: only the first %d are named here, the others in the log file",
                (long long)(run.no_copy - NO_COPY_NAMED), NO_COPY_NAMED);
    if (stats->files_came_since > NO_COPY_NAMED)
        bd_logf(log, log_ctx, "%lld files were not restored: they came with the change of many files at once, so they were never backed up; only the first %d are named here, the others in the log file",
                (long long)stats->files_came_since, NO_COPY_NAMED);
    else if (stats->files_came_since)
        bd_logf(log, log_ctx, stats->files_came_since == 1 ? "%lld file was not restored: it came with the change of many files at once, so it was never backed up"
                                                           : "%lld files were not restored: they came with the change of many files at once, so they were never backed up",
                (long long)stats->files_came_since);
    if (!cancelled && !gone && !full && !unread && restore_net(cat, &tables, source_id, in, opts, stats, log, log_ctx) != 0 && cat->reads_failed == reads_before) {
        s = bd_fail_db(cat, "look whether the restore left out a file");
        goto done;
    }
    restore_folder_attrs(cat, &run, flat);
    if (run.dest_gone) {
        char *left = bd_full_path(dest_root);
        if (left) bd_setting_set(cat, RESTORE_LEFT_IN, left);
        free(left);
    } else if (!cancelled && !gone) {
        restore_left_clear(cat, dest_root, log, log_ctx);
    }
    int stop_errno = run.stop_errno;
    int64_t no_room = run.no_room;
    stats->files_no_room = no_room;
    if (stats->files_not_named)
        bd_logf(log, log_ctx, stats->files_not_named == 1 ? "%lld more file did not fit there: only the first %d are named here"
                                                          : "%lld more files did not fit there: only the first %d are named here",
                (long long)stats->files_not_named, BD_NO_ROOM_NAMED);
    restore_run_end(cat, &run, log, log_ctx);
    bd_job_finish(cat, job,
                  gone || full || unread ? "failed" : cancelled ? "stopped"
                  : stats->files_failed || stats->files_offline || stats->files_need_passphrase ? "partial" : "done",
                  stats->files_restored, stats->files_failed, stats->bytes_restored);
    if (mode == 6 && !cat->read_only && restore_before_here(cat, source_id, prefix, flat, dest_root, opts->before_ms, NULL, log, log_ctx) != BD_OK)
        bd_logf(log, log_ctx, "%s", bd_catalog_error(cat));
    if (here) bd_waits_settle(cat); /* fails: the next scan does it */
    /* Nothing is left to do there: what was found need not be known again. */
    if (mode != 4 && !gone && !full && !unread && !cancelled && !stats->files_failed && !stats->files_offline && !stats->files_need_passphrase &&
        !stats->files_conflict && !stats->files_link)
        checked_finished(cat);
    if (gone) {
        stats->drive_gone = run.gone_id;
        s = restore_gone(cat, &run);
    }
    else if (full) s = restore_cannot_write(cat, &run, dest_root, stop_errno);
    else if (no_room && !cancelled)
        s = bd_fail(cat, BD_ERR_IO, "%s has no room for %lld of the files. The others were restored, and are kept; make room"
                    " there, or choose another folder, and run the same restore again", dest_root, (long long)no_room);
    else if (cancelled) s = bd_fail_cancelled(cat);
    if (s == BD_OK && cat->reads_failed != reads_before) {
        bd_logf(log, log_ctx, "the restore stops, as the database cannot be read, so files may be missing from what it restored: "
                              "run it again once that is put right");
        s = bd_rows_ok(cat, reads_before, s);
    }
done:
    sqlite3_finalize(q);
    restore_run_end(cat, &run, log, log_ctx);
    restore_tables_end(cat, &tables);
    free(prefix);
    return s;
}

bd_status bd_restore_behind(bd_catalog *cat, int64_t source_id, const char *root, bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_restore_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.behind_only = 1;
    return bd_restore_ex(cat, source_id, "", root, &opts, stats, log, log_ctx);
}

bd_status bd_restore_version(bd_catalog *cat, int64_t version_id, const char *dest_folder, bd_restore_stats *stats,
                             bd_log_fn log, void *log_ctx)
{
    return bd_restore_version_ex(cat, version_id, dest_folder, NULL, stats, log, log_ctx);
}

bd_status bd_restore_version_ex(bd_catalog *cat, int64_t version_id, const char *dest_folder, const bd_restore_opts *opts,
                                bd_restore_stats *stats, bd_log_fn log, void *log_ctx)
{
    bd_restore_stats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    bd_cancel_reset(cat);
    bd_unlisted_look_all(cat, log, log_ctx);
    bd_exec(cat, "DELETE FROM temp.restore_conflicts; DELETE FROM temp.restore_no_room");
    sqlite3_stmt *q = NULL;
    restore_run run;
    bd_status s = restore_run_begin(cat, &run, dest_folder, opts, NULL);
    int held = s == BD_OK;
    /* What is said of it, and of a file in its way, goes by whether a good
     * copy of it is here. */
    if (held && !one_row(cat, "SELECT 1 WHERE " GOOD_HERE("?1"), version_id)) marked_version(cat, version_id, run.began_ms);
    if (held && bd_same_hold(cat) != 0) s = bd_fail_db(cat, "prepare restore");
    if (s != BD_OK) goto done;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT v.hash, v.size, CASE WHEN v.id=n.current_version_id AND n.deleted=0 THEN n.mtime_ns ELSE v.mtime_ns END,"
                           " n.btime_ns, n.rel_path, s.name, v.version_no, n.attrs FROM versions v JOIN nodes n ON n.id=v.node_id"
                           " JOIN sources s ON s.id=n.source_id WHERE v.id=?", -1, &q, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "prepare restore");
        goto done;
    }
    sqlite3_bind_int64(q, 1, version_id);
    if (sqlite3_step(q) != SQLITE_ROW) { s = bd_fail(cat, BD_ERR_NOT_FOUND, "no such version"); goto done; }
    restore_file_item rf;
    memset(&rf, 0, sizeof(rf)); /* nothing is known of a file that is there already */
    rf.version_id = version_id;
    rf.hash = (const char *)sqlite3_column_text(q, 0);
    rf.size = sqlite3_column_int64(q, 1);
    rf.mtime = sqlite3_column_int64(q, 2);
    rf.btime = sqlite3_column_int64(q, 3);
    rf.rel = (const char *)sqlite3_column_text(q, 4);
    rf.source_name = (const char *)sqlite3_column_text(q, 5);
    rf.node_id = 0;
    rf.version_alone = 1;
    rf.older = rf.newer_had_copies = 0;
    rf.when = NULL;
    rf.version_no = sqlite3_column_int64(q, 6);
    rf.attrs = sqlite3_column_int64(q, 7);
    run.name_offline = 1;
    run.wiped = bd_drives_wiped(cat);
    if (!rf.rel || !bd_stored_path_safe(rf.rel)) {
        stats->files_failed++;
        bd_logf(log, log_ctx, "not restored: the path stored for \"%s\" could lead outside the folder you chose",
                rf.rel ? rf.rel : "");
        goto done;
    }
    char *dest = bd_path_join(dest_folder, bd_rel_basename(rf.rel));
    if (!dest) { s = BD_ERR_NOMEM; goto done; }
    bd_progress_begin(cat, "restore", 1, rf.size);
    bd_report_file(cat, 0, rf.rel, rf.size);
    int64_t job = bd_job_start_ex(cat, "restore", 0, dest_folder);
    int r = restore_file(cat, &run, &rf, dest, stats, log, log_ctx);
    bd_report(cat, 1, NULL, 1);
    bd_progress_end(cat);
    int stop_errno = run.stop_errno;
    restore_run_end(cat, &run, log, log_ctx);
    bd_job_finish(cat, job,
                  r == 2 || r == 3 ? "failed" : r == 1 ? "stopped"
                  : stats->files_restored || stats->files_already_there ? "done" : "partial",
                  stats->files_restored, stats->files_failed, stats->bytes_restored);
    if (r == 2) {
        stats->drive_gone = run.gone_id;
        s = restore_gone(cat, &run);
    }
    else if (r == 3) s = restore_cannot_write(cat, &run, dest_folder, stop_errno);
    else if (r == 1) s = bd_fail_cancelled(cat);
    free(dest);
done:
    if (held) bd_same_let_go(cat);
    sqlite3_finalize(q);
    restore_run_end(cat, &run, log, log_ctx);
    return s;
}

bd_status bd_list_restore_conflicts(bd_catalog *cat, bd_conflict_fn fn, void *ctx)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT source_name, rel_path, dest, want_size, want_mtime_ns, have_size, have_mtime_ns, version_id"
                           " FROM temp.restore_conflicts ORDER BY dest, id", -1, &q, NULL) != SQLITE_OK) /* by path (U182) */
        return bd_fail_db(cat, "list restore conflicts");
    sqlite3_stmt *dq = NULL;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT d.found_hash FROM damaged_files d JOIN versions v ON v.node_id=d.node_id WHERE v.id=?1",
                           -1, &dq, NULL) != SQLITE_OK)
        dq = NULL;
    while (bd_row(cat, q)) {
        bd_conflict_info c;
        c.source_name = (const char *)sqlite3_column_text(q, 0);
        c.rel_path = (const char *)sqlite3_column_text(q, 1);
        c.dest = (const char *)sqlite3_column_text(q, 2);
        c.want_size = sqlite3_column_int64(q, 3);
        c.want_mtime_ns = sqlite3_column_int64(q, 4);
        c.have_size = sqlite3_column_int64(q, 5);
        c.have_mtime_ns = sqlite3_column_int64(q, 6);
        c.version_id = sqlite3_column_int64(q, 7);
        /* The file there is the one a bit-rot scan found damaged: the
         * checksum the scan read (critique 0.21.0, 13). */
        c.damaged = 0;
        if (dq && c.have_size >= 0 && c.dest) {
            sqlite3_reset(dq);
            sqlite3_bind_int64(dq, 1, c.version_id);
            if (sqlite3_step(dq) == SQLITE_ROW) {
                char found[BD_HASH_HEX_LEN + 1], now[BD_HASH_HEX_LEN + 1];
                snprintf(found, sizeof(found), "%s", (const char *)sqlite3_column_text(dq, 0));
                int64_t size = 0;
                c.damaged = bd_hash_file(c.dest, NULL, now, &size) == 0 && strcmp(now, found) == 0;
            }
            sqlite3_reset(dq);
        }
        if (fn(ctx, &c) != 0) break;
    }
    sqlite3_finalize(q);
    sqlite3_finalize(dq);
    return bd_rows_ok(cat, reads, BD_OK);
}

/* ---- Restore plan ------------------------------------------------------ */

typedef struct {
    int64_t id;
    char *label, *location;
    int connected;
    int used;        /* picked: every copy on it is in the plan */
    int used_plain;  /* picked for its copies that need no passphrase */
    int order;       /* when it was first picked, from 1 */
    int64_t files, bytes, files_sealed;
    int test_failed;
    int rank;        /* BD_SQL_READ_RANK: 2 picked only for what no other holds (U113) */
    int uncounted;
    char *lost_why;
} plan_media;

/* The order a plan picks drives in: those plugged in, then those that are
 * not, each by rank; last those whose disk is in doubt. */
#define PLAN_TIERS 6
static int plan_tier(int rank, int connected)
{
    return rank >= 2 ? (connected ? 4 : 5) : (connected ? 0 : 2) + rank;
}

static int add_step_bytes(void *ctx, const bd_restore_step *st)
{
    *(int64_t *)ctx += st->bytes;
    return 0;
}

bd_status bd_restore_room(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                          const bd_restore_opts *opts, int64_t version_id, int64_t *bytes_needed, int64_t *bytes_free)
{
    int64_t need = 0;
    bd_status s = BD_OK;
    if (version_id > 0) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, "SELECT size FROM versions WHERE id=?", -1, &q, NULL) != SQLITE_OK)
            return bd_fail_db(cat, "find the version to restore");
        sqlite3_bind_int64(q, 1, version_id);
        if (sqlite3_step(q) == SQLITE_ROW) need = sqlite3_column_int64(q, 0);
        else s = bd_fail(cat, BD_ERR_NOT_FOUND, "no such version");
        sqlite3_finalize(q);
        if (need >= BD_HOLES_MIN && dest_root && dest_keeps_holes(dest_root) &&
            sqlite3_prepare_v2(cat->db, TRAITS_SQL, -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 2, need);
            sqlite3_bind_int64(q, 3, version_id);
            if (sqlite3_step(q) == SQLITE_ROW) need = sqlite3_column_int64(q, 0);
            sqlite3_finalize(q);
        }
    } else {
        bd_restore_counts counts;
        s = bd_restore_plan_counts(cat, source_id, rel_prefix, dest_root, opts, add_step_bytes, &need, &counts);
        need -= counts.bytes_holes;
    }
    if (bytes_needed) *bytes_needed = need;
    if (bytes_free) *bytes_free = free_at(dest_root);
    return s;
}

bd_status bd_restore_plan(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                          bd_restore_step_fn fn, void *ctx, int64_t *files_total, int64_t *files_no_copy)
{
    return bd_restore_plan_ex(cat, source_id, rel_prefix, dest_root, NULL, fn, ctx, files_total, files_no_copy);
}

bd_status bd_restore_plan_ex(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                             const bd_restore_opts *opts, bd_restore_step_fn fn, void *ctx, int64_t *files_total,
                             int64_t *files_no_copy)
{
    bd_restore_counts counts;
    bd_status s = bd_restore_plan_counts(cat, source_id, rel_prefix, dest_root, opts, fn, ctx, &counts);
    if (files_total) *files_total = counts.files;
    if (files_no_copy) *files_no_copy = counts.files_no_copy;
    return s;
}

bd_status bd_list_restore_no_copy(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const bd_restore_opts *opts,
                                  int (*fn)(void *ctx, const char *path), void *ctx)
{
    int64_t reads = cat->reads_failed;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';
    sqlite3_stmt *q = NULL;
    bd_status s = BD_OK;
    restore_tables tables;
    const char *in = "";
    if (restore_tables_begin(cat, &tables, opts, 0) != 0 || !(in = restore_tables_pick(cat, &tables, source_id, prefix, opts)) ||
        restore_prepare(cat, &tables, "SELECT COALESCE(" THEN_PATH ", s.name||'/'||n.rel_path) AS path FROM ",
                           " JOIN sources s ON s.id=n.source_id LEFT JOIN versions v ON v.id=" RESTORE_VERSION
                           " WHERE n.is_dir=0 AND" RESTORE_WHERE " AND ?3=?3 AND (v.id IS NULL OR NOT (EXISTS(SELECT 1 FROM copies c"
                           "  WHERE c.version_id=v.id AND c.state='ok') OR EXISTS(SELECT 1 FROM temp.same_now sn WHERE sn.version_id=v.id)))"
                           " ORDER BY path", &q) != 0) {
        s = bd_fail_db(cat, "list the files no drive holds");
    } else {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, 0);
        sqlite3_bind_int(q, 4, restore_asks(opts));
        sqlite3_bind_int64(q, 7, restore_before(opts));
        while (bd_row(cat, q) && fn(ctx, (const char *)sqlite3_column_text(q, 0)) == 0) {}
        s = bd_rows_ok(cat, reads, BD_OK);
    }
    sqlite3_finalize(q);
    restore_tables_end(cat, &tables);
    free(prefix);
    return s;
}

#define LEFT_OUT_ROWS " LEFT JOIN versions v ON v.id=" RESTORE_VERSION " WHERE n.is_dir=0 AND " LEFT_OUT_OF_BACKUPS " AND" RESTORE_WHERE " AND ?3=?3"

bd_status bd_restore_left_out_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const bd_restore_opts *opts, bd_restore_left_out *out)
{
    bd_restore_opts all;
    memset(out, 0, sizeof(*out));
    memset(&all, 0, sizeof(all));
    if (opts) all = *opts;
    all.without_left_out = 0;
    int mode = restore_mode(&all), then = restore_before(&all) > 0;
    if ((mode > 2 && mode != 5) || !one_row(cat, then ? "SELECT 1 WHERE ?1 AND (EXISTS(SELECT 1 FROM kinds WHERE situation&" BD_STR(BD_PAST_LEFT_OUT) ") OR EXISTS(SELECT 1 FROM past WHERE state&" BD_STR(BD_PAST_LEFT_OUT) "))"
                                       : "SELECT 1 WHERE ?1 AND EXISTS(SELECT 1 FROM kinds WHERE situation&" BD_STR(BD_PAST_LEFT_OUT) ")", 1))
        return BD_OK;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    for (size_t len = strlen(prefix); len > 0 && prefix[len - 1] == '/'; len--) prefix[len - 1] = '\0';
    sqlite3_stmt *q = NULL;
    restore_tables t;
    const char *in = "";
    int64_t reads = cat->reads_failed;
    bd_status s = BD_OK;
    /* Left out since: the job that ended the last time it was backed up. */
    if (restore_tables_begin(cat, &t, &all, -1) != 0 || !(in = restore_tables_pick(cat, &t, source_id, prefix, &all)) ||
        restore_prepare(cat, &t, "SELECT COUNT(*), SUM(size), MIN(ms), MAX(ms) FROM (SELECT v.size AS size, (SELECT j.started_ms FROM jobs j"
                                 " WHERE j.id=COALESCE((SELECT MAX(p.to_job) FROM past p WHERE p.node_id=n.id AND p.state&" BD_STR(BD_PAST_DELETED) "=0"
                                 "  AND (?7<=0 OR p.to_job<=(SELECT job FROM temp.then_job))), n.since)) AS ms FROM ",
                        then ? LEFT_OUT_ROWS ")" : LEFT_OUT_ROWS " AND n.kind IN (SELECT id FROM kinds WHERE situation&" BD_STR(BD_PAST_LEFT_OUT) "))", &q) != 0) {
        s = bd_fail_db(cat, "count the files left out of backups");
    } else {
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, in, -1, SQLITE_STATIC);
        sqlite3_bind_int64(q, 3, 0);
        sqlite3_bind_int(q, 4, restore_asks(&all));
        sqlite3_bind_int64(q, 7, restore_before(&all));
        if (bd_row(cat, q)) {
            out->files = sqlite3_column_int64(q, 0);
            out->bytes = sqlite3_column_int64(q, 1);
            out->first_ms = sqlite3_column_int64(q, 2);
            out->last_ms = sqlite3_column_int64(q, 3);
        }
        s = bd_rows_ok(cat, reads, BD_OK);
    }
    sqlite3_finalize(q);
    restore_tables_end(cat, &t);
    free(prefix);
    return s;
}

/* The plan where one drive gives every file, which is most of them: from
 * the kinds of the files (facts.c), without a look at each. 1 when that is
 * so, 0 when they are to be looked at one by one (more drives than one, a
 * file no drive has or only another file's copy, copies that wait for the
 * passphrase), -1 when it fails. */
static int plan_one_drive(bd_catalog *cat, int64_t source_id, const char *prefix, const bd_restore_opts *opts, bd_restore_step *step, bd_restore_counts *counts)
{
    int mode = restore_mode(opts), no_left_out = restore_asks(opts) >= RESTORE_NO_LEFT_OUT;
    int64_t *files = NULL, *bytes = NULL, all = 0, all_bytes = 0, *gain = NULL;
    sqlite3_stmt *q = NULL;
    int rc = -1, best = -1;
    memset(counts, 0, sizeof(*counts));
    bd_facts *t = bd_facts_get(cat);
    if (!t) return -1;
    const bd_pass *w = bd_facts_drives(t);
    size_t n = bd_facts_count(t);
    files = calloc(2 * n + 1, sizeof(*files));
    gain = calloc((size_t)bd_pass_drives(w) + 1, sizeof(*gain));
    if (!files || !gain) goto done;
    bytes = files + n;
    for (size_t i = 0; i < n && !*prefix; i++) {
        files[i] = bd_facts_at(t, i)->f.files;
        bytes[i] = bd_facts_at(t, i)->f.bytes;
    }
    if (*prefix) {
        if (sqlite3_prepare_v2(cat->db, "SELECT kind, COUNT(*), SUM(size) FROM (SELECT kind, size FROM nodes WHERE rel_path=?2 AND is_dir=0"
                                        " AND source_id IN (SELECT id FROM sources WHERE ?1=0 OR id=?1) UNION ALL SELECT kind, size FROM nodes"
                                        " WHERE rel_path>?2||'/' AND rel_path<?2||'0' AND is_dir=0"
                                        " AND source_id IN (SELECT id FROM sources WHERE ?1=0 OR id=?1)) GROUP BY kind",
                               -1, &q, NULL) != SQLITE_OK)
            goto done;
        sqlite3_bind_int64(q, 1, source_id);
        sqlite3_bind_text(q, 2, prefix, -1, SQLITE_STATIC);
        while (bd_row(cat, q)) {
            const bd_held *h = bd_held_get(t, sqlite3_column_int64(q, 0));
            if (!h) goto done;
            files[h - bd_facts_at(t, 0)] = sqlite3_column_int64(q, 1);
            bytes[h - bd_facts_at(t, 0)] = sqlite3_column_int64(q, 2);
        }
        sqlite3_finalize(q);
        q = NULL;
    }
    rc = 0;
    for (size_t i = 0; i < n; i++) {
        const bd_held *h = bd_facts_at(t, i);
        const bd_pass_file *f = &h->f;
        /* As RESTORE_WHERE. */
        if (!files[i] || (source_id && h->source_id != source_id) ||
            (!f->deleted ? mode == 1 : f->left_out ? no_left_out || (!f->cur_ok && !f->older_ok) : !mode))
            continue;
        if (!f->restore_version) { /* never read, so no version of it was ever backed up */
            counts->files += files[i];
            counts->files_no_copy += files[i];
            continue;
        }
        if (bd_held_borrow(t, h, prefix)) goto done;
        all += files[i];
        if (f->unread || f->online == 2 || f->restore_version != f->current) counts->files_older += files[i];
        if (f->restore_version != f->current) {
            /* How big the version is that comes back is in none of its counts. */
            if (*prefix || sqlite3_prepare_v2(cat->db, "SELECT SUM((SELECT v.size FROM versions v WHERE v.node_id=n.id AND v.id IS NOT n.current_version_id"
                                                       " AND EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id) ORDER BY "
                                                       BD_SQL_RECENT_FIRST("v") " LIMIT 1 OFFSET ?2)) FROM nodes n INDEXED BY nodes_kind"
                                                       " WHERE n.kind=?1", -1, &q, NULL) != SQLITE_OK)
                goto done;
            sqlite3_bind_int64(q, 1, h->kind);
            sqlite3_bind_int64(q, 2, f->restore_version - BD_KIND_CURRENT - 1);
            bytes[i] = bd_row(cat, q) ? sqlite3_column_int64(q, 0) : 0;
            sqlite3_finalize(q);
            q = NULL;
        }
        all_bytes += bytes[i];
        for (int k = 0; k < f->n_copies; k++) {
            const bd_pass_copy *c = &f->copies[k];
            if (!c->ok || c->drive < 0 || c->version_id != f->restore_version) continue;
            const bd_pass_drive *d = bd_pass_drive_at(w, c->drive);
            if (d->gone && !d->connected) continue;
            if (c->sealed && !cat->have_key) goto done;
            gain[c->drive] += files[i];
        }
    }
    /* As the greedy choice in plan_each; the oldest of those that give as
     * much. */
    for (int tier = 0; tier < PLAN_TIERS && best < 0; tier++)
        for (int i = 0; i < bd_pass_drives(w); i++) {
            const bd_pass_drive *d = bd_pass_drive_at(w, i);
            if (!gain[i] || plan_tier(d->rank, d->connected) != tier) continue;
            if (best < 0 || gain[i] > gain[best] || (gain[i] == gain[best] && d->id < bd_pass_drive_at(w, best)->id)) best = i;
        }
    if (best < 0 || gain[best] != all) goto done;
    const bd_pass_drive *d = bd_pass_drive_at(w, best);
    memset(step, 0, sizeof(*step));
    step->media_id = d->id;
    step->label = bd_strdup(d->label);
    step->location = bd_strdup(d->location);
    step->connected = d->connected;
    step->files = all;
    step->bytes = all_bytes;
    step->test_failed = d->test == 1;
    step->rank = d->rank;
    step->uncounted = d->uncounted;
    step->lost_why = bd_strdup(d->retired ? d->lost_why[0] ? d->lost_why : "broken" : "");
    counts->files += all;
    rc = 1;
done:
    sqlite3_finalize(q);
    free(files);
    free(gain);
    bd_facts_done(cat, t);
    return rc;
}

static bd_status plan_each(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                           const bd_restore_opts *opts, bd_restore_step_fn fn, void *ctx, bd_restore_counts *counts, int *twins);

typedef struct { int n; int64_t media_id, files, bytes; } plan_seen;

static int plan_see(void *ctx, const bd_restore_step *st)
{
    plan_seen *p = ctx;
    if (!p->n++) {
        p->media_id = st->media_id;
        p->files = st->files;
        p->bytes = st->bytes;
    }
    return 0;
}

bd_status bd_restore_plan_counts(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                                 const bd_restore_opts *opts, bd_restore_step_fn fn, void *ctx, bd_restore_counts *counts)
{
    bd_restore_counts own;
    bd_restore_step step;
    if (!counts) counts = &own;
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) return BD_ERR_NOMEM;
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';
    int64_t untried = 0;
    marked_retry(cat, source_id, prefix, opts, 1, &untried, NULL, NULL);
    /* By the kinds alone, which know of no change, it is not told where that decides which
     * version comes (BD_SQL_RESTORE_VERSION). */
    int by_change = bd_change_jobs(cat) > 0 && one_row(cat, "SELECT 1 FROM temp.change_ver lv JOIN nodes n ON n.id=lv.node_id WHERE lv.how IN (1,2) AND n.current_version_id IS NOT lv.id"
                                                            " AND NOT " BD_SQL_RESTORABLE_OWN("n.current_version_id") " AND ?1 LIMIT 1", 1);
    if ((dest_root && *dest_root) || restore_special(opts) || (opts && opts->picks) || by_change) {
        free(prefix);
        bd_status ps = plan_each(cat, source_id, rel_prefix, dest_root, opts, fn, ctx, counts, NULL);
        counts->copies_untried = untried;
        return ps;
    }
    int one = plan_one_drive(cat, source_id, prefix, opts, &step, counts);
    free(prefix);
    if (one <= 0) {
        bd_status ps = plan_each(cat, source_id, rel_prefix, dest_root, opts, fn, ctx, counts, NULL);
        counts->copies_untried = untried;
        return ps;
    }
    if (bd_audit_on()) {
        /* The same as file by file? Where files have the same contents as
         * others, another drive may give as much. */
        plan_seen p = {0, 0, 0, 0};
        bd_restore_counts c;
        int twins = 0;
        if (plan_each(cat, source_id, rel_prefix, dest_root, opts, plan_see, &p, &c, &twins) == BD_OK && !twins &&
            (p.n != 1 || p.media_id != step.media_id || p.files != step.files || p.bytes != step.bytes || memcmp(&c, counts, sizeof(c)) != 0)) {
            fprintf(stderr, "BRODALF_AUDIT: the plan of a restore: drive %lld, %lld files, %lld bytes; file by file: %d drives, %lld, %lld files, %lld bytes\n",
                    (long long)step.media_id, (long long)step.files, (long long)step.bytes, p.n, (long long)p.media_id, (long long)p.files, (long long)p.bytes);
            abort();
        }
    }
    counts->copies_untried = untried;
    if (fn) fn(ctx, &step);
    free((char *)step.label);
    free((char *)step.location);
    free((char *)step.lost_why);
    return BD_OK;
}

/* twins, when set: 1 when some file has the contents of another. */
static bd_status plan_each(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                           const bd_restore_opts *opts, bd_restore_step_fn fn, void *ctx, bd_restore_counts *counts, int *twins)
{
    int64_t reads = cat ? cat->reads_failed : 0;
    int mode = restore_mode(opts), keep_both = opts ? opts->keep_both : 0;
    int flat = restore_flat(cat, source_id);
    int then = restore_before(opts) > 0;
    int was = bd_cancelled(cat); /* asked of a job before this */
    restore_tables tables;
    const char *in = "";
    if (restore_tables_begin(cat, &tables, opts, 0) != 0) {
        restore_tables_end(cat, &tables);
        return bd_fail_db(cat, "plan the restore");
    }
    if (twins) *twins = one_row(cat, "SELECT 1 FROM temp.same_contents WHERE ?1 LIMIT 1", 1);
    memset(counts, 0, sizeof(*counts));
    char *prefix = bd_strdup(rel_prefix ? rel_prefix : "");
    if (!prefix) {
        restore_tables_end(cat, &tables);
        return BD_ERR_NOMEM;
    }
    for (char *p = prefix; *p; p++) if (*p == '\\') *p = '/';
    size_t plen = strlen(prefix);
    while (plen > 0 && prefix[plen - 1] == '/') prefix[--plen] = '\0';

    bd_status s = BD_OK;
    sqlite3_stmt *mq = NULL, *fq = NULL, *cq = NULL, *kq = NULL, *aq = NULL, *wq = NULL, *xq = NULL;
    plan_media *media = NULL;
    size_t nm = 0;
    int64_t *fsize = NULL;
    unsigned char *covered = NULL;
    size_t nf = 0, capf = 0;
    /* (file, medium) pairs: a good copy of the file's current version. */
    size_t *pf = NULL, *pm = NULL, np = 0, capp = 0;
    unsigned char *psealed = NULL; /* that copy needs the passphrase, which is not entered */

    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, m.label, COALESCE(trim(m.location),''),"
                           " EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) AS on_now, " BD_SQL_TEST_FAILED("m.id")
                           ", " BD_SQL_READ_RANK("m.id") ", drive_uncounted(m.standing), COALESCE(drive_lost_why(m.standing),'') FROM media m"
                           " WHERE NOT drive_gone(m.standing) OR on_now ORDER BY m.id",
                           -1, &mq, NULL) != SQLITE_OK ||
        !(in = restore_tables_pick(cat, &tables, source_id, prefix, opts)) ||
        restore_prepare(cat, &tables,
                           "SELECT n.id, n.rel_path, s.name, v.size, v.id, " THEN_PATH ","
                           /* Comes back as an older version, as the restore
                            * counts it (critique 0.25.0, 42). */
                           " " RESTORE_OLDER ", " LEFT_OUT_OF_BACKUPS ", " GIVEN_BACK " FROM ",
                           " JOIN sources s ON s.id=n.source_id"
                           " LEFT JOIN versions v ON v.id=" RESTORE_VERSION
                           " WHERE n.is_dir=0 AND (?7>0 OR v.id IS NOT NULL) AND" RESTORE_WHERE " AND ?3=?3 ORDER BY n.id",
                           &fq) != 0 ||
        /* A copy of the same contents backed up from another file counts
         * too: restore_file reads it when the file has none of its own
         * plugged in (U71). */
        sqlite3_prepare_v2(cat->db, "SELECT media_id, MIN(sealed) FROM (" DRIVES_WITH_SQL ") GROUP BY media_id", -1, &cq, NULL) != SQLITE_OK) {
        s = bd_fail_db(cat, "plan the restore");
        goto done;
    }
    while (bd_row(cat, mq)) {
        plan_media *nl = realloc(media, (nm + 1) * sizeof(plan_media));
        if (!nl) { s = BD_ERR_NOMEM; goto done; }
        media = nl;
        plan_media *m = &media[nm++];
        m->id = sqlite3_column_int64(mq, 0);
        m->label = bd_strdup((const char *)sqlite3_column_text(mq, 1));
        m->location = bd_strdup((const char *)sqlite3_column_text(mq, 2));
        m->connected = sqlite3_column_int(mq, 3);
        m->test_failed = sqlite3_column_int(mq, 4);
        m->rank = sqlite3_column_int(mq, 5);
        m->uncounted = sqlite3_column_int(mq, 6);
        m->lost_why = bd_strdup((const char *)sqlite3_column_text(mq, 7));
        m->used = m->used_plain = m->order = 0;
        m->files = m->bytes = m->files_sealed = 0;
    }

    /* What an earlier run of this restore found there, when it was to the
     * same place (bd_restore_ex). */
    if (dest_root && *dest_root) {
        char *place = checked_place(flat, dest_root);
        sqlite3_stmt *pq;
        int same = 0;
        if (place && sqlite3_prepare_v2(cat->db, CHECKED_FOR_SQL, -1, &pq, NULL) == SQLITE_OK) {
            sqlite3_bind_text(pq, 1, place, -1, SQLITE_STATIC);
            same = sqlite3_step(pq) == SQLITE_ROW;
            sqlite3_finalize(pq);
        }
        free(place);
        if (same && (!one_row(cat, "SELECT 1 FROM restore_checked WHERE ?1 LIMIT 1", 1) || sqlite3_prepare_v2(cat->db, CHECKED_SQL, -1, &kq, NULL) != SQLITE_OK))
            kq = NULL;
        if (sqlite3_prepare_v2(cat->db, HAS_COPY_SQL, -1, &aq, NULL) != SQLITE_OK) aq = NULL;
    }
    if (sqlite3_prepare_v2(cat->db, "SELECT c.state='ok' FROM copies c WHERE c.version_id=?1"
                                    " OR c.version_id IN (SELECT v.id FROM versions v WHERE v.node_id=?2) ORDER BY 1 DESC LIMIT 1",
                           -1, &wq, NULL) != SQLITE_OK)
        wq = NULL;
    if (dest_root && *dest_root && dest_keeps_holes(dest_root) && sqlite3_prepare_v2(cat->db, TRAITS_SQL, -1, &xq, NULL) != SQLITE_OK)
        xq = NULL;
    sqlite3_bind_int64(fq, 1, source_id);
    sqlite3_bind_text(fq, 2, in, -1, SQLITE_STATIC);
    sqlite3_bind_int64(fq, 3, 0);
    sqlite3_bind_int(fq, 4, restore_asks(opts));
    sqlite3_bind_int64(fq, 7, restore_before(opts));
    while (bd_row(cat, fq)) {
        if ((!was && bd_cancelled(cat)) || (opts && opts->stop && *opts->stop)) {
            s = bd_fail_cancelled(cat);
            goto done;
        }
        int64_t size = sqlite3_column_int64(fq, 3);
        if (dest_root && *dest_root) {
            /* Something already where it goes: known to be this file, or
             * for the restore to compare (or leave be and list); it needs
             * a drive only to be written beside it. */
            char *tname = bd_strdup((const char *)sqlite3_column_text(fq, 2)), *trel = bd_strdup((const char *)sqlite3_column_text(fq, 1));
            then_path_take((const char *)sqlite3_column_text(fq, 5), &tname, &trel);
            char *dest = tname && trel ? restore_dest(dest_root, flat, tname, trel) : NULL;
            free(tname);
            free(trel);
            /* A link (or a file) where a folder on its way must go: the
             * restore leaves it alone, so does the plan (U112, U129). */
            int is_file = 0;
            char *link = dest ? link_on_way(dest_root, dest, &is_file) : NULL;
            if (link) {
                free(link);
                free(dest);
                counts->files++;
                counts->files_link++;
                continue;
            }
            bd_stat_t st;
            int there = dest && bd_stat(dest, &st) == 0;
            int64_t ctime = there && kq && st.is_file && st.size == size ? checked_ctime(dest, &st) : 0;
            free(dest);
            if (there) {
                int same_size = st.is_file && st.size == size;
                if (same_size && kq) {
                    sqlite3_reset(kq);
                    sqlite3_bind_int64(kq, 1, sqlite3_column_int64(fq, 0));
                    sqlite3_bind_int64(kq, 2, sqlite3_column_int64(fq, 4));
                    sqlite3_bind_int64(kq, 3, st.size);
                    sqlite3_bind_int64(kq, 4, st.mtime_ns);
                    sqlite3_bind_int64(kq, 5, ctime);
                    int known = sqlite3_step(kq) == SQLITE_ROW;
                    sqlite3_reset(kq);
                    if (known) {
                        counts->files_checked++;
                        continue;
                    }
                }
                /* No copy anywhere: never backed up, whatever is there (U139). */
                if (same_size && aq && !has_copy(aq, sqlite3_column_int64(fq, 4), then || sqlite3_column_int(fq, 8) ? 0 : sqlite3_column_int64(fq, 0))) {
                    counts->files++;
                    counts->files_no_copy++;
                    continue;
                }
                if (same_size) counts->files_to_compare++;
                else if (!keep_both && sqlite3_column_int(fq, 7)) counts->files_left_out_there++;
                else counts->files_in_the_way++;
                if (!keep_both) {
                    counts->files++;
                    continue;
                }
            }
        }
        counts->files++;
        if (sqlite3_column_int(fq, 6)) counts->files_older++;
        if (nf == capf) {
            size_t nc = capf ? capf * 2 : 256;
            int64_t *ns = realloc(fsize, nc * sizeof(int64_t));
            if (ns) fsize = ns;
            unsigned char *ncv = realloc(covered, nc);
            if (ncv) covered = ncv;
            if (!ns || !ncv) { s = BD_ERR_NOMEM; goto done; }
            capf = nc;
        }
        fsize[nf] = size;
        covered[nf] = 0;
        sqlite3_reset(cq);
        sqlite3_bind_int64(cq, 1, sqlite3_column_int64(fq, 4));
        int any = 0, retired = 0;
        while (bd_row(cat, cq)) {
            int64_t mid = sqlite3_column_int64(cq, 0);
            size_t mi = 0;
            while (mi < nm && media[mi].id != mid) mi++;
            if (mi == nm) {
                retired = 1; /* a drive marked lost or broken, not plugged in */
                continue;
            }
            if (np == capp) {
                size_t nc = capp ? capp * 2 : 256;
                size_t *a = realloc(pf, nc * sizeof(size_t));
                if (a) pf = a;
                size_t *b = realloc(pm, nc * sizeof(size_t));
                if (b) pm = b;
                unsigned char *c = realloc(psealed, nc);
                if (c) psealed = c;
                if (!a || !b || !c) { s = BD_ERR_NOMEM; goto done; }
                capp = nc;
            }
            pf[np] = nf;
            pm[np] = mi;
            psealed[np] = sqlite3_column_int(cq, 1) != 0 && !cat->have_key;
            np++;
            any = 1;
        }
        if (any && xq) { /* its holes take no room there */
            sqlite3_reset(xq);
            sqlite3_bind_int64(xq, 1, sqlite3_column_int64(fq, 0));
            sqlite3_bind_int64(xq, 2, size);
            sqlite3_bind_int64(xq, 3, sqlite3_column_int64(fq, 4));
            if (sqlite3_step(xq) == SQLITE_ROW) counts->bytes_holes += size - sqlite3_column_int64(xq, 0);
        }
        if (!any) counts->files_no_copy++;
        if (!any && retired) counts->files_retired++;
        else if (!any && wq) {
            /* Backed up once, but no copy is good now (U71); one that is
             * would be on a drive that is lost, broken or wiped. */
            sqlite3_reset(wq);
            sqlite3_bind_int64(wq, 1, sqlite3_column_int64(fq, 4));
            sqlite3_bind_int64(wq, 2, then || sqlite3_column_int(fq, 8) ? 0 : sqlite3_column_int64(fq, 0));
            if (sqlite3_step(wq) == SQLITE_ROW) {
                if (sqlite3_column_int(wq, 0)) counts->files_retired++;
                else counts->files_no_good_copy++;
            }
            sqlite3_reset(wq);
        }
        nf++;
    }

    /* Files no scan could read yet: no version, so no copy anywhere. */
    if (mode != 3 && mode != 6 && mode != 7 && !restore_before(opts)) {
        sqlite3_stmt *nq;
        if (sqlite3_prepare_v2(cat->db, tables.who ? "SELECT COUNT(*) FROM temp.restore_pick rp CROSS JOIN nodes n ON n.id=rp.node_id"
                                                     " WHERE rp.who=?2 AND n.is_dir=0 AND n.current_version_id IS NULL"
                                                     " AND CASE WHEN n.deleted=0 THEN ?3<>1 ELSE ?3 IN (1,2) AND n.left_out=0 END"
                                                   : "SELECT COUNT(*) FROM nodes n WHERE n.is_dir=0 AND n.current_version_id IS NULL"
                                                     " AND CASE WHEN n.deleted=0 THEN ?3<>1 ELSE ?3 IN (1,2) AND n.left_out=0 END"
                                                     " AND (?1=0 OR n.source_id=?1)",
                               -1, &nq, NULL) != SQLITE_OK) {
            s = bd_fail_db(cat, "plan the restore");
            goto done;
        }
        if (tables.who) sqlite3_bind_int64(nq, 2, tables.who);
        else sqlite3_bind_int64(nq, 1, source_id);
        sqlite3_bind_int(nq, 3, mode);
        int64_t never = bd_row(cat, nq) ? sqlite3_column_int64(nq, 0) : 0;
        sqlite3_finalize(nq);
        counts->files += never;
        counts->files_no_copy += never;
    }

    /* Greedy: plugged-in drives first, then whichever drive supplies the
     * most of what is still missing. While the passphrase is not entered,
     * copies that need none come first, at each of the two steps: a file
     * on a plain drive that is plugged in is planned from there, not from
     * an encrypted one (critique 0.21.0, 12). A drive picked for its plain
     * copies and later for its sealed ones is one step in the plan. */
    int64_t *gain = calloc(nm ? nm : 1, sizeof(int64_t)), *gain_bytes = calloc(nm ? nm : 1, sizeof(int64_t));
    if (!gain || !gain_bytes) { free(gain); free(gain_bytes); s = BD_ERR_NOMEM; goto done; }
    int locked = !cat->have_key, picked = 0;
    for (int pass = 0; pass < 2 * PLAN_TIERS; pass++) {
        int plain_only = !(pass & 1);
        if (plain_only && !locked) continue; /* every copy can be read */
        for (;;) {
            memset(gain, 0, nm * sizeof(int64_t));
            memset(gain_bytes, 0, nm * sizeof(int64_t));
            for (size_t i = 0; i < np; i++)
                if (!covered[pf[i]] && !media[pm[i]].used && !(plain_only && psealed[i])) {
                    gain[pm[i]]++;
                    gain_bytes[pm[i]] += fsize[pf[i]];
                }
            size_t best = nm;
            for (size_t m = 0; m < nm; m++) {
                if (media[m].used || (plain_only && media[m].used_plain) || !gain[m] ||
                    plan_tier(media[m].rank, media[m].connected) > pass / 2)
                    continue;
                if (best == nm || gain[m] > gain[best]) best = m;
            }
            if (best == nm) break;
            plan_media *b = &media[best];
            if (plain_only) b->used_plain = 1;
            else b->used = 1;
            if (!b->order) b->order = ++picked;
            for (size_t i = 0; i < np; i++)
                if (pm[i] == best && !covered[pf[i]] && !(plain_only && psealed[i])) {
                    covered[pf[i]] = 1;
                    if (psealed[i]) b->files_sealed++;
                }
            b->files += gain[best];
            b->bytes += gain_bytes[best];
        }
    }
    for (int k = 1; k <= picked; k++) {
        size_t m = 0;
        while (m < nm && media[m].order != k) m++;
        if (m == nm) continue;
        bd_restore_step step;
        memset(&step, 0, sizeof(step));
        step.media_id = media[m].id;
        step.label = media[m].label ? media[m].label : "";
        step.location = media[m].location ? media[m].location : "";
        step.connected = media[m].connected;
        step.files = media[m].files;
        step.bytes = media[m].bytes;
        step.files_sealed = media[m].files_sealed;
        step.test_failed = media[m].test_failed;
        step.rank = media[m].rank;
        step.uncounted = media[m].uncounted;
        step.lost_why = media[m].lost_why ? media[m].lost_why : "";
        if (fn && fn(ctx, &step) != 0) break;
    }
    free(gain);
    free(gain_bytes);

done:
    sqlite3_finalize(mq);
    sqlite3_finalize(fq);
    sqlite3_finalize(cq);
    sqlite3_finalize(kq);
    sqlite3_finalize(aq);
    sqlite3_finalize(wq);
    sqlite3_finalize(xq);
    for (size_t i = 0; i < nm; i++) {
        free(media[i].label);
        free(media[i].location);
        free(media[i].lost_why);
    }
    free(media);
    free(fsize);
    free(covered);
    free(pf);
    free(pm);
    free(psealed);
    free(prefix);
    restore_tables_end(cat, &tables);
    return bd_rows_ok(cat, reads, s);
}

/* ---- The restore that waits -------------------------------------------- */

#define PENDING_DELETED_ONLY 1
#define PENDING_WITH_DELETED 2
#define PENDING_KEEP_BOTH 4
#define PENDING_CHANGED_ONLY 8
#define PENDING_NO_LEFT_OUT 16
#define PENDING_BEFORE_CHANGE 32
#define PENDING_NOT_SURE 64

bd_status bd_restore_pending_set(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest,
                                 const bd_restore_opts *opts, int64_t offer_root)
{
    if (!dest || !*dest) return bd_fail(cat, BD_ERR_INVALID, "no folder to restore to");
    if (bd_exec(cat, RESTORE_TABLES) != 0) return bd_fail_db(cat, "keep the restore that waits");
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db,
                           "INSERT OR REPLACE INTO restore_pending(id, source_id, rel_path, dest, opts, offer_root, saved_ms, before_ms)"
                           " VALUES(1,?,?,?,?,?,?,?)", -1, &u, NULL) != SQLITE_OK)
        return bd_fail_db(cat, "keep the restore that waits");
    int bits = !opts ? 0
                     : (opts->deleted_only ? PENDING_DELETED_ONLY : 0) | (opts->with_deleted ? PENDING_WITH_DELETED : 0) |
                           (opts->keep_both ? PENDING_KEEP_BOTH : 0) | (opts->changed_only ? PENDING_CHANGED_ONLY : 0) |
                           (opts->without_left_out ? PENDING_NO_LEFT_OUT : 0) | (opts->before_change ? PENDING_BEFORE_CHANGE : 0) | (opts->not_sure ? PENDING_NOT_SURE : 0);
    sqlite3_bind_int64(u, 1, source_id);
    sqlite3_bind_text(u, 2, rel_prefix ? rel_prefix : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 3, dest, -1, SQLITE_STATIC);
    sqlite3_bind_int(u, 4, bits);
    sqlite3_bind_int64(u, 5, offer_root);
    sqlite3_bind_int64(u, 6, bd_now_ms());
    sqlite3_bind_int64(u, 7, opts ? opts->before_ms : 0);
    bd_status s = sqlite3_step(u) == SQLITE_DONE ? BD_OK : bd_fail_db(cat, "keep the restore that waits");
    sqlite3_finalize(u);
    return s;
}

bd_status bd_restore_pending_get(bd_catalog *cat, bd_restore_pending *out)
{
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    /* No table: no restore ever waited in this database. */
    if (sqlite3_prepare_v2(cat->db, "SELECT source_id, rel_path, dest, opts, offer_root, saved_ms, before_ms FROM restore_pending WHERE id=1",
                           -1, &q, NULL) != SQLITE_OK)
        return bd_fail(cat, BD_ERR_NOT_FOUND, "no restore waits");
    bd_status s = bd_fail(cat, BD_ERR_NOT_FOUND, "no restore waits");
    if (sqlite3_step(q) == SQLITE_ROW) {
        int bits = sqlite3_column_int(q, 3);
        out->source_id = sqlite3_column_int64(q, 0);
        out->rel_prefix = bd_strdup(sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : "");
        out->dest = bd_strdup(sqlite3_column_text(q, 2) ? (const char *)sqlite3_column_text(q, 2) : "");
        out->opts.deleted_only = (bits & PENDING_DELETED_ONLY) != 0;
        out->opts.with_deleted = (bits & PENDING_WITH_DELETED) != 0;
        out->opts.keep_both = (bits & PENDING_KEEP_BOTH) != 0;
        out->opts.changed_only = (bits & PENDING_CHANGED_ONLY) != 0;
        out->opts.without_left_out = (bits & PENDING_NO_LEFT_OUT) != 0;
        out->opts.before_change = (bits & PENDING_BEFORE_CHANGE) != 0;
        out->opts.not_sure = (bits & PENDING_NOT_SURE) != 0;
        out->opts.before_ms = sqlite3_column_int64(q, 6);
        out->offer_root = sqlite3_column_int64(q, 4);
        out->saved_ms = sqlite3_column_int64(q, 5);
        s = BD_OK;
        if (!out->rel_prefix || !out->dest) {
            bd_restore_pending_free(out);
            s = BD_ERR_NOMEM;
        }
    }
    sqlite3_finalize(q);
    return s;
}

void bd_restore_pending_free(bd_restore_pending *p)
{
    if (!p) return;
    free(p->rel_prefix);
    free(p->dest);
    memset(p, 0, sizeof(*p));
}

bd_status bd_restore_pending_clear(bd_catalog *cat)
{
    /* Tables never made have nothing to forget. */
    bd_exec(cat, "DELETE FROM restore_pending");
    bd_restore_checked_clear(cat);
    return BD_OK;
}

/* ---- Where a restore goes ---------------------------------------------- */

static int name_is(const char *path, const char *name)
{
    const char *base = path;
    for (const char *p = path; *p; p++)
        if ((*p == '/' || *p == '\\') && p[1]) base = p + 1;
    size_t n = strlen(name);
    for (size_t i = 0; i < n; i++) {
        char a = base[i], b = name[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return base[n] == '\0' || ((base[n] == '/' || base[n] == '\\') && base[n + 1] == '\0');
}

static int is_file_at(const char *dir, const char *rel)
{
    char *p = bd_path_join(dir, rel);
    bd_stat_t st;
    int is = p && bd_stat(p, &st) == 0 && st.is_file;
    free(p);
    return is;
}

static int dest_check(bd_catalog *cat, int64_t source_id, const char *dest, char **what);
static char *dest_real(const char *path);

int bd_restore_dest_check(bd_catalog *cat, int64_t source_id, const char *dest, char **what)
{
    if (what) *what = NULL;
    if (!dest || !*dest) return 0;
    /* A relative dest is compared as the folder it names: the roots are
     * kept as full paths (critique 0.21.0, 13). */
    char *full = bd_full_path(dest);
    int r = dest_check(cat, source_id, full ? full : dest, what);
    /* Where it is with every link on the way followed: a link into a
     * backup root (or a drive) is the root (fix check 0.24.0, U112). */
    char *real = r == 0 ? dest_real(full ? full : dest) : NULL;
    if (real && strcmp(real, full ? full : dest) != 0) r = dest_check(cat, source_id, real, what);
    free(real);
    free(full);
    return r;
}

/* path with every link on the way followed: the part of it that is there
 * resolved, the rest as given. NULL when nothing of it is there. */
static char *dest_real(const char *path)
{
    char *real = bd_real_path(path);
    if (real) return real;
    /* The nearest folder above it that is there, through a link too. */
    char *there = bd_strdup(path), *base = NULL;
    for (int tries = 0; there && !base && tries < 256; tries++)
        if (!path_up(there) || (base = bd_real_path(there)) != NULL) break;
    char *out = NULL;
    if (base) {
        const char *rest = path + strlen(there);
        while (*rest == '/' || *rest == '\\') rest++;
        out = *rest ? bd_path_join(base, rest) : bd_strdup(base);
    }
    free(base);
    free(there);
    return out;
}

static int dest_check(bd_catalog *cat, int64_t source_id, const char *dest, char **what)
{
    /* A backup root itself: fine when the files go back to their own
     * place in it. */
    int flat = restore_flat(cat, source_id);
    int64_t same = 0;
    if (bd_root_check(cat, dest, 0, 0, &same) == BD_OK && same) {
        sqlite3_stmt *q;
        int active = 0;
        char *path = NULL;
        if (sqlite3_prepare_v2(cat->db, "SELECT active, path FROM sources WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, same);
            if (sqlite3_step(q) == SQLITE_ROW) {
                active = sqlite3_column_int(q, 0);
                path = bd_strdup(sqlite3_column_text(q, 1) ? (const char *)sqlite3_column_text(q, 1) : dest);
            }
            sqlite3_finalize(q);
        }
        if (active && !(flat && (source_id == 0 || source_id == same))) {
            if (what) *what = path;
            else free(path);
            return 1;
        }
        free(path);
        if (active) return 0;
    }
    char *holder = bd_root_holding(cat, dest);
    if (holder) {
        if (what) *what = holder;
        else free(holder);
        return 1;
    }
    /* A drive's BRODALF folder, or a database's folder in it
     * (BRODALF\<id>\BRODALF.media), on any drive. */
    char *p = bd_strdup(dest);
    int found = 0;
    for (int tries = 0; p && !found && tries < 256; tries++) {
        char *mine = name_is(p, BD_MEDIA_DIR) ? bd_path_join(p, cat->uuid) : NULL;
        found = is_file_at(p, BD_MEDIA_FILE) || (mine && is_file_at(mine, BD_MEDIA_FILE));
        free(mine);
        if (!found && !path_up(p)) break;
    }
    if (found && what) *what = p;
    else free(p);
    return found ? 2 : 0;
}
