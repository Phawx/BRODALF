/* The .brodalf file: a 16-byte header followed by one zstd stream holding a
 * SQLite database.
 *
 *   bytes 0-7   magic "BRODALF\x1a"
 *   bytes 8-11  format version, little endian (currently 1)
 *   bytes 12-15 flags, little endian (bit 0: encrypted)
 *
 * An encrypted catalog continues with the 96-byte key block (the master key
 * wrapped by the passphrase, see crypto.c), then, when flags bit 1 is set,
 * the 96-byte block wrapping it by the recovery key, and the zstd stream is
 * sealed with the master key.
 *
 * While open, a plain catalog's database lives in a working copy in the
 * temp folder. An encrypted catalog's lives only in memory: nothing of it
 * is ever written to the disk unencrypted, not while it is open, not when
 * it is saved, and so not after a crash or a power cut either. SQLite
 * keeps its scratch data (TEMP tables, sorting, journals) in memory for
 * every catalog. A "<file>.lock" file sits next to the catalog. On Windows a named mutex
 * derived from the catalog's full path is held too, and the lock file is
 * kept open without sharing, so both are released by Windows if BRODALF
 * crashes; elsewhere the lock file holds the process id and is held with
 * flock(), and one left by a crash is taken over. */
#include "internal.h"

#include "zstd.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define BD_MAGIC "BRODALF\x1a"
#define BD_FORMAT_VERSION 1u
/* The newest schema this build reads. A catalog is written as 8, which
 * 0.8.0 still opens, until a drive in it hides names: then 9, so an older
 * BRODALF cannot back up to that drive with the names showing. */
#define BD_SCHEMA_VERSION 9
#define BD_SCHEMA_PLAIN 8
#define BD_STR2(x) #x
#define BD_STR(x) BD_STR2(x)

int bd_test_work_on_disk = 0;
int bd_test_plain_sqlite = 0;

static const char *SCHEMA_SQL =
    "CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS sources("
    "  id INTEGER PRIMARY KEY,"
    "  path TEXT NOT NULL UNIQUE,"
    "  name TEXT NOT NULL UNIQUE,"      /* folder name used on media */
    "  added_ms INTEGER NOT NULL,"
    "  last_scan_ms INTEGER,"
    "  active INTEGER NOT NULL DEFAULT 1," /* 0: no longer backed up; its files stay in the catalog */
    "  stopped_ms INTEGER,"             /* when active last became 0 (sources_stopped); NULL if not known */
    "  unlisted_ms INTEGER);"           /* when a scan could not list the folder itself; NULL: it could */
    "CREATE TABLE IF NOT EXISTS nodes("
    "  id INTEGER PRIMARY KEY,"
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  parent_id INTEGER REFERENCES nodes(id) ON DELETE CASCADE,"
    "  rel_path TEXT NOT NULL,"         /* '/'-separated, relative to the source */
    "  name TEXT NOT NULL,"
    "  is_dir INTEGER NOT NULL,"
    "  size INTEGER NOT NULL DEFAULT 0,"
    "  mtime_ns INTEGER NOT NULL DEFAULT 0,"
    "  current_version_id INTEGER,"
    "  deleted INTEGER NOT NULL DEFAULT 0,"
    "  last_seen_ms INTEGER NOT NULL,"
    "  rel_fold TEXT,"                  /* bd_path_key(rel_path): set on Windows only */
    "  deleted_ack INTEGER NOT NULL DEFAULT 0," /* the user has seen that it was deleted */
    "  left_out INTEGER NOT NULL DEFAULT 0," /* deleted: no, left out by a skip rule, still in its folder */
    "  moved_from TEXT,"                /* "<source name>/<path>" it was moved or renamed from */
    "  moved_ms INTEGER,"               /* when moved_from was set (nodes_moved); NULL if not known */
    "  btime_ns INTEGER NOT NULL DEFAULT 0," /* created; 0 if not known */
    "  attrs INTEGER NOT NULL DEFAULT 0," /* bd_stat_t.attrs: hidden, read-only, permissions; a restore sets them */
    "  gone_ms INTEGER,"                /* when a scan found it deleted (nodes_gone); NULL if not deleted or not known */
    /* It was deleted and a scan found it there again (nodes_back): first
     * found gone, last found back, and how often. */
    "  gap_from_ms INTEGER, gap_to_ms INTEGER, gap_n INTEGER NOT NULL DEFAULT 0,"
    "  gone_mark INTEGER,"              /* which deletions are newer than a mark (BD_SQL_GONE_MARK; nodes_gone_mark) */
    "  gone_held_ms INTEGER,"           /* found deleted in a mass change not yet accepted (bd_mass_change_hold) */
    /* Why its current version is not the file as it is now, if so (a file
     * whose current version changes has neither, whoever changes it):
     * unread, a bd_unread_why, a new or changed file no scan has read yet,
     * unread_size and unread_ms as and when it was found; cloud, 1 not on
     * this PC and not changed that is known, 2 the cloud has a newer
     * version than this. Of a folder, unread is that the last scan could not
     * list it (of the root itself: sources.unlisted_ms). */
    "  unread INTEGER NOT NULL DEFAULT 0, unread_size INTEGER, unread_ms INTEGER,"
    "  cloud INTEGER NOT NULL DEFAULT 0,"
    /* Its change time (POSIX st_ctime, NTFS ChangeTime) when a scan last
     * read or recorded it. A file whose change time moved is read again
     * though its size and modified time are the same: a program can put a
     * modified time back, not a change time. NULL: recorded by the next
     * scan, not read. -1: no change time is known (FAT, exFAT) and the
     * file was read within its modified-time step of when it was last
     * modified, so it is read again at the next scan. */
    "  ctime_ns INTEGER,"
    /* What the last scan found that matters when it is copied: efs 1 when
     * Windows encrypts the file itself (EFS), whose copies on a drive that
     * is not encrypted are then not encrypted; data_bytes, for a file that
     * may have holes (empty ranges that take no room, as in a virtual
     * disk), how much of it is data, measured when it was data_size bytes. */
    "  efs INTEGER NOT NULL DEFAULT 0, data_size INTEGER, data_bytes INTEGER,"
    "  kind INTEGER,"                   /* a file: which of kinds it is one of (facts.c); written by bd_commit alone */
    /* A file and a folder that had one name, one after the other, have a
     * row each: at most one of them is not deleted. */
    "  UNIQUE(source_id, rel_path, is_dir));"
    "CREATE INDEX IF NOT EXISTS nodes_parent ON nodes(source_id, parent_id);"
    /* For the foreign key on parent_id: each row dropped looks for the rows
     * in it, by this alone; without it a scan after a folder of 20,000
     * files was renamed read all rows 20,000 times. */
    "CREATE INDEX IF NOT EXISTS nodes_in ON nodes(parent_id);"
    "CREATE TABLE IF NOT EXISTS versions("
    "  id INTEGER PRIMARY KEY,"
    "  node_id INTEGER NOT NULL REFERENCES nodes(id) ON DELETE CASCADE,"
    "  version_no INTEGER NOT NULL,"
    "  hash TEXT NOT NULL,"             /* BLAKE3, hex */
    "  size INTEGER NOT NULL,"
    "  mtime_ns INTEGER NOT NULL,"
    "  first_seen_ms INTEGER NOT NULL,"
    "  current_seq INTEGER,"            /* the file's Nth change of current version (trigger versions_current) */
    "  held_ms INTEGER,"                /* found in a mass change not yet accepted (bd_mass_change_hold) */
    "  UNIQUE(node_id, hash), UNIQUE(node_id, version_no));"
    "CREATE TABLE IF NOT EXISTS media("
    "  id INTEGER PRIMARY KEY,"
    "  uuid TEXT NOT NULL UNIQUE,"      /* stored in BRODALF.media on the drive */
    "  kind TEXT NOT NULL DEFAULT 'drive',"  /* always 'drive'; 0.3.0 also wrote onedrive and dropbox */
    "  label TEXT NOT NULL,"
    "  last_root TEXT,"
    "  total_bytes INTEGER,"
    "  free_bytes INTEGER,"
    "  added_ms INTEGER NOT NULL,"
    "  last_seen_ms INTEGER,"
    "  encrypted INTEGER NOT NULL DEFAULT 0,"
    "  location TEXT,"
    "  retired_ms INTEGER,"              /* marked lost or broken: its copies no longer count */
    "  replaced_by INTEGER,"             /* 0.5.0 and 0.6.0 only (Replace drive); unused */
    "  lost_why TEXT,"                   /* "lost" or "broken" */
    "  secondary INTEGER NOT NULL DEFAULT 0," /* an extra place for starred files (Dropbox folder, share): not one of the N copies */
    "  limit_bytes INTEGER,"             /* an extra place: at most this much of starred files; NULL no limit */
    "  hide_names INTEGER NOT NULL DEFAULT 0," /* encrypted drive whose file and folder names are hidden (names.c) */
    "  write_refused INTEGER,"           /* the errno with which the last backup to it was refused (full, read-only); NULL: none */
    "  write_refused_ms INTEGER,"
    /* When its ID file was last written by setting it up again (--wiped,
     * --same): that file's created_ms. An ID file written before it is an
     * old one, on another disk or a copy, and is not taken for the drive
     * (critique 0.25.0, 3). NULL: never set up again. */
    "  setup_ms INTEGER,"
    "  through_ms INTEGER);"             /* when the last backup to it that went through began (BD_SQL_THROUGH) */
    "CREATE TABLE IF NOT EXISTS media_hardware("  /* last reading when plugged in */
    "  media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,"
    "  read_ms INTEGER NOT NULL,"
    "  vendor TEXT, model TEXT, serial TEXT, firmware TEXT, bus TEXT, disk_bytes INTEGER,"
    "  volume_name TEXT, volume_serial TEXT, filesystem TEXT,"
    "  smart INTEGER, health TEXT, temperature_c INTEGER, power_on_hours INTEGER, power_cycles INTEGER,"
    "  reallocated INTEGER, pending INTEGER, uncorrectable INTEGER, percent_used INTEGER, note TEXT,"
    /* A disk that says no serial number: the same tag for drives found on
     * one physical disk while plugged in together, another for drives
     * found on two disks that share a volume serial (as a clone does).
     * NULL when not known (BD_SQL_VOL_KEY). A disk with a partition
     * table's own ID (disk_id, bd_drive_hw) is tagged by it: "g:" and the
     * ID, the same for each of its partitions whenever it is read. */
    "  disk_tag TEXT, disk_id TEXT);"
    "CREATE TABLE IF NOT EXISTS copies("
    "  id INTEGER PRIMARY KEY,"
    "  version_id INTEGER NOT NULL REFERENCES versions(id) ON DELETE CASCADE,"
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  path_on_media TEXT NOT NULL,"    /* relative to BRODALF/<catalog uuid> */
    "  encrypted INTEGER NOT NULL DEFAULT 0,"
    "  stored_size INTEGER NOT NULL,"
    "  stored_mtime_ns INTEGER NOT NULL,"
    "  stored_rev TEXT,"                 /* unused since 0.4.0 (was a cloud provider's content hash) */
    "  written_ms INTEGER NOT NULL,"
    "  last_quick_check_ms INTEGER,"
    "  last_full_check_ms INTEGER,"
    "  state TEXT NOT NULL DEFAULT 'ok' CHECK(state IN ('ok','missing','bad')),"
    "  UNIQUE(version_id, media_id), UNIQUE(media_id, path_on_media));"
    "CREATE INDEX IF NOT EXISTS copies_version ON copies(version_id);"
    /* Damaged and missing copies: few or none among very many, and asked
     * for by most views. So are the contents found in a mass change
     * (versions_held). */
    "CREATE INDEX IF NOT EXISTS copies_bad ON copies(media_id) WHERE state<>'ok';"
    /* When a drive's copies were read back, and written while they were not. */
    "CREATE INDEX IF NOT EXISTS copies_times ON copies(media_id, last_full_check_ms, written_ms) WHERE state='ok' AND stored_size>=0;"
    "CREATE TABLE IF NOT EXISTS space_log("  /* each drive's space when plugged in and around each backup */
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  at_ms INTEGER NOT NULL,"
    "  total_bytes INTEGER NOT NULL,"
    "  free_bytes INTEGER NOT NULL,"
    "  event TEXT NOT NULL);"
    "CREATE INDEX IF NOT EXISTS space_log_media ON space_log(media_id, at_ms);"
    "CREATE TABLE IF NOT EXISTS jobs("
    "  id INTEGER PRIMARY KEY,"
    "  kind TEXT NOT NULL,"
    "  media_id INTEGER REFERENCES media(id) ON DELETE SET NULL,"
    "  started_ms INTEGER NOT NULL,"
    "  finished_ms INTEGER,"
    "  status TEXT NOT NULL,"
    "  files_done INTEGER NOT NULL DEFAULT 0,"
    "  files_failed INTEGER NOT NULL DEFAULT 0,"
    "  bytes_done INTEGER NOT NULL DEFAULT 0,"
    "  copies_made INTEGER,"             /* a backup: the copies it recorded, those it found there already too */
    "  note TEXT);"
    /* Files and folders the user starred: they also go to the extra
     * places. rel_path '' is the whole backup root; a folder covers
     * everything under it. */
    "CREATE TABLE IF NOT EXISTS stars("
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT NOT NULL,"
    "  added_ms INTEGER NOT NULL,"
    "  PRIMARY KEY(source_id, rel_path));"
    /* Files and folders whose copies are encrypted on every drive. */
    "CREATE TABLE IF NOT EXISTS encrypt_paths("
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT NOT NULL,"
    "  added_ms INTEGER NOT NULL,"
    "  PRIMARY KEY(source_id, rel_path));"
    /* Files a bit-rot scan found changed while their size and time were
     * not, until the user accepts the change or a scan finds the file
     * right again. version_id is the version on record when it was found:
     * the entry stands only while that is still the file's version.
     * Earlier versions of BRODALF do not know this table and leave it be. */
    "CREATE TABLE IF NOT EXISTS damaged_files("
    "  node_id INTEGER PRIMARY KEY REFERENCES nodes(id) ON DELETE CASCADE,"
    "  version_id INTEGER NOT NULL REFERENCES versions(id) ON DELETE CASCADE,"
    "  found_hash TEXT NOT NULL,"
    "  found_ms INTEGER NOT NULL);"
    /* The last copy of the database put on each drive: its revision and
     * when; failed_ms when the last try failed (failed_revision is the
     * revision it was to be). Earlier versions of BRODALF do not know
     * this table and leave it be. */
    "CREATE TABLE IF NOT EXISTS media_catalog("
    "  media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,"
    "  revision INTEGER,"
    "  written_ms INTEGER,"
    "  failed_ms INTEGER,"
    "  failed_revision INTEGER,"
    "  own_db_copies INTEGER, own_db_bytes INTEGER, own_db_newest INTEGER, own_db_plain INTEGER,"
    "  own_db_old_key INTEGER, own_other_bytes INTEGER, own_ms INTEGER, list_missing_rev INTEGER);"
    /* Drives whose ID turned up where it should not: on two disks at once
     * (why 1) or on a disk with another serial number (why 2), as when a
     * drive is cloned, or on one without the files copied to it last (why
     * 3). Their copies do not count until a check of every copy on the
     * drive. Why 4: found wiped, until it is set up again or turns up; was_
     * is then what it was suspect for before, which holds again when it
     * turns up. Earlier versions of BRODALF do not know this table, or
     * those columns, and leave them be. */
    "CREATE TABLE IF NOT EXISTS media_suspect("
    "  media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,"
    "  why INTEGER NOT NULL,"
    "  found_ms INTEGER NOT NULL,"
    "  root TEXT,"
    "  other_root TEXT,"
    "  was_why INTEGER, was_found_ms INTEGER, was_root TEXT, was_other_root TEXT);"
    /* This database's own saves (meta save_id), the last SAVE_HISTORY of
     * them: a copy of the database on a drive whose save id is not here
     * was saved by another copy of this database (media.c), whatever its
     * revision. Earlier versions of BRODALF do not know this table and
     * leave it be. */
    "CREATE TABLE IF NOT EXISTS save_ids("
    "  save_id TEXT PRIMARY KEY,"
    "  revision INTEGER NOT NULL,"
    "  saved_ms INTEGER NOT NULL);"
    /* The physical disk each backup root is on (bd_refresh_uncounted), as
     * the last scan that found the root read it (read_ms); a NULL serial
     * when the disk cannot be told. */
    "CREATE TABLE IF NOT EXISTS root_disks("
    "  source_id INTEGER PRIMARY KEY REFERENCES sources(id) ON DELETE CASCADE,"
    "  model TEXT, serial TEXT, disk_bytes INTEGER,"
    "  read_ms INTEGER NOT NULL, volume_serial TEXT, disk_tag TEXT);"
    /* What a line of the skip lists that the user added left out at the last
     * scan, so that it stays left out when it is renamed or moved on the
     * same disk (critique 0.26.0, 9): the file or folder by its number
     * there (ident) and when it was made (made_ns; else, mtime_ns), and
     * where it was (rel_path; path_key is a hash of it). own: the line is
     * in the root's own list. Earlier versions of BRODALF do not know this table
     * and leave it be. */
    "CREATE TABLE IF NOT EXISTS left_out_items("
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  path_key TEXT NOT NULL,"
    "  ident TEXT NOT NULL,"
    "  made_ns INTEGER NOT NULL,"
    "  mtime_ns INTEGER NOT NULL,"
    "  is_dir INTEGER NOT NULL,"
    "  own INTEGER NOT NULL,"
    "  line TEXT NOT NULL,"
    "  rel_path TEXT,"
    "  PRIMARY KEY(source_id, path_key)) WITHOUT ROWID;"
    /* Every file is one of a few kinds: those of one root, in one
     * situation, whose copies are on the same drives in the same condition
     * (facts.c says how it is written). How many files each kind has is
     * where every headline comes from; which kind a file is, nodes.kind.
     * bytes: their sizes as recorded, bytes_now as last found. */
    "CREATE TABLE IF NOT EXISTS kinds("
    "  id INTEGER PRIMARY KEY,"
    "  source_id INTEGER NOT NULL, situation INTEGER NOT NULL, held TEXT NOT NULL, older TEXT NOT NULL,"
    "  files INTEGER NOT NULL, bytes INTEGER NOT NULL, bytes_now INTEGER NOT NULL,"
    "  UNIQUE(source_id, situation, held, older));"
    "CREATE INDEX IF NOT EXISTS nodes_kind ON nodes(kind) WHERE kind IS NOT NULL;"
    /* No "is_dir=1" in the WHERE: SQLite would prepare a statement with
     * "is_dir=?" again each time it is run. */
    "CREATE INDEX IF NOT EXISTS nodes_unread ON nodes(is_dir, source_id) WHERE unread<>0;"
    "CREATE INDEX IF NOT EXISTS nodes_cloud ON nodes(source_id) WHERE cloud<>0;"
    "CREATE INDEX IF NOT EXISTS nodes_efs ON nodes(source_id) WHERE efs<>0;"
    /* Damaged or missing copies of older versions (or of deleted files),
     * which no backup writes again, that the user said to stop listing
     * (bd_media_accept_old_bad). Earlier versions of BRODALF do not know
     * this table and leave it be. */
    "CREATE TABLE IF NOT EXISTS copies_accepted("
    "  copy_id INTEGER PRIMARY KEY REFERENCES copies(id) ON DELETE CASCADE,"
    "  accepted_ms INTEGER NOT NULL);"
    /* Files whose contents changed while a backup copied them, and how
     * often, across runs: twice is a file another program keeps writing
     * (backup.c). Earlier versions of BRODALF do not know this table and
     * leave it be. */
    "CREATE TABLE IF NOT EXISTS copy_changed("
    "  path TEXT PRIMARY KEY,"
    "  times INTEGER NOT NULL);"
    /* Drive tests (drivetest.c): test data written across a drive's free
     * space, read back after the drive was unplugged. result is the last
     * test read back: a drive that failed holds less than it says, and its
     * copies do not count until it passes one. seed is set while test data
     * waits on the drive to be read back. Earlier versions of BRODALF do
     * not know this table and leave it be. */
    "CREATE TABLE IF NOT EXISTS media_test("
    "  media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,"
    "  result TEXT,"                     /* 'passed', 'failed'; NULL none read back yet */
    "  tested_ms INTEGER,"
    "  tested_bytes INTEGER,"            /* test data that test wrote */
    "  good_bytes INTEGER,"
    "  bad_bytes INTEGER,"
    "  first_bad INTEGER,"               /* offset in the test data of the first wrong block; NULL none */
    "  why TEXT,"                        /* failed: 'read' wrong or missing, 'write' refused, 'unreadable' */
    "  seed TEXT,"                       /* the test data waiting on the drive: what it is made from */
    "  file_bytes INTEGER,"              /* size of each test file but the last */
    "  written_bytes INTEGER,"
    "  written_ms INTEGER,"
    "  free_bytes INTEGER);"             /* free space before it was written */
    /* The copies of files the user stopped tracking (bd_deleted_forget):
     * they stay on the drives, and a backup that finds one where a new
     * file of the same name goes says what it is (U219). Earlier versions
     * of BRODALF do not know this table and leave it be. */
    "CREATE TABLE IF NOT EXISTS forgotten_copies("
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  path_on_media TEXT NOT NULL,"
    "  PRIMARY KEY(media_id, path_on_media));"
    /* Plain files left on a drive whose place in copies another copy of the
     * same version took: an encrypted one, when the file was moved into a
     * folder set to be encrypted. They stay readable there, so they stay
     * known (critique 0.26.0, 15). source_id and rel_path are where the
     * file was in its backup root, for when the version is forgotten.
     * Earlier versions of BRODALF do not know this table and leave it be. */
    "CREATE TABLE IF NOT EXISTS plain_left("
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  path_on_media TEXT NOT NULL,"
    "  version_id INTEGER REFERENCES versions(id) ON DELETE SET NULL,"
    "  source_id INTEGER REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT,"
    "  PRIMARY KEY(media_id, path_on_media));"
    "CREATE INDEX IF NOT EXISTS plain_left_version ON plain_left(version_id);";

/* How many of its own saves a database remembers (save_ids). */
#define SAVE_HISTORY 2048

static void put_u32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static uint32_t get_u32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The working copy is <temp>/brodalf-<uuid>.db, with SQLite's files and
 * the save's snapshot beside it (these suffixes), and the marker naming the
 * process it belongs to (OWNER_SUFFIX). */
static const char *const WORK_SUFFIXES[] = {"", "-wal", "-shm", "-journal", ".snapshot"};
#define N_WORK_SUFFIXES (sizeof(WORK_SUFFIXES) / sizeof(WORK_SUFFIXES[0]))
#define OWNER_SUFFIX ".owner"

/* 36 characters as bd_uuid_v4 writes them: lower-case hex, dashes at 8,
 * 13, 18 and 23. */
static int is_uuid(const char *s)
{
    for (int i = 0; i < 36; i++) {
        char ch = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (ch != '-') return 0;
        } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

typedef struct {
    char (*ids)[37];
    size_t n, cap;
    const char *own; /* this catalog's own working copy, never touched */
} work_ids;

static int note_work_file(void *ctx, const char *rel, const bd_stat_t *st)
{
    work_ids *w = ctx;
    if (st->is_dir) return BD_WALK_SKIP; /* only the temp folder itself */
    if (st->is_link || !st->is_file) return 0;
    if (strncmp(rel, "brodalf-", 8) != 0 || strlen(rel) < 8 + 36 + 3) return 0;
    const char *id = rel + 8, *rest = rel + 8 + 36;
    if (!is_uuid(id) || strncmp(rest, ".db", 3) != 0) return 0;
    rest += 3;
    int known = strcmp(rest, OWNER_SUFFIX) == 0;
    for (size_t i = 0; i < N_WORK_SUFFIXES && !known; i++) known = strcmp(rest, WORK_SUFFIXES[i]) == 0;
    if (!known || strncmp(id, w->own, 36) == 0) return 0;
    for (size_t i = 0; i < w->n; i++)
        if (strncmp(w->ids[i], id, 36) == 0) return 0;
    if (w->n == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 16;
        char (*nd)[37] = realloc(w->ids, cap * sizeof(*nd));
        if (!nd) return 1;
        w->ids = nd;
        w->cap = cap;
    }
    memcpy(w->ids[w->n], id, 36);
    w->ids[w->n][36] = '\0';
    w->n++;
    return 0;
}

/* Working copies a BRODALF left in the temp folder when it ended without
 * closing its catalog (a crash, a power cut, a killed process). Each can be
 * as big as the catalog unpacked, and nothing else would ever remove them.
 * Only files named exactly as catalog_alloc names them are looked at, and
 * a working copy goes only when bd_work_in_use says its owner is gone. */
static void remove_stale_work_files(const char *tmp, const char *own_id)
{
    /* Left there, as everything left over is, on a volume that needs a
     * check (bd_needs_check). */
    if (bd_needs_check(tmp) == 1) return;
    work_ids w = {0};
    w.own = own_id;
    bd_walk(tmp, note_work_file, NULL, &w);
    for (size_t i = 0; i < w.n; i++) {
        char *paths[N_WORK_SUFFIXES];
        char *marker = bd_sprintf("%s%cbrodalf-%s.db" OWNER_SUFFIX, tmp, BD_SEP, w.ids[i]);
        int ok = marker != NULL;
        for (size_t k = 0; k < N_WORK_SUFFIXES; k++) {
            paths[k] = bd_sprintf("%s%cbrodalf-%s.db%s", tmp, BD_SEP, w.ids[i], WORK_SUFFIXES[k]);
            if (!paths[k]) ok = 0;
        }
        if (ok && !bd_work_in_use(marker, paths, N_WORK_SUFFIXES)) {
            int left = 0;
            bd_stat_t st;
            for (size_t k = 0; k < N_WORK_SUFFIXES; k++)
                if (bd_remove(paths[k]) != 0 && bd_stat(paths[k], &st) == 0) left = 1;
            /* The marker goes last, and only once the rest has. */
            if (!left) bd_remove(marker);
        }
        for (size_t k = 0; k < N_WORK_SUFFIXES; k++) free(paths[k]);
        free(marker);
    }
    free(w.ids);
}

static bd_catalog *catalog_alloc(const char *path)
{
    bd_catalog *cat = calloc(1, sizeof(*cat));
    if (!cat) return NULL;
    cat->quiet_total = -1;
    /* The master key stays out of the swap file. */
    bd_secret_lock(cat->key, sizeof(cat->key));
    cat->path = bd_strdup(path);
    cat->lock_path = bd_sprintf("%s.lock", path);
    cat->job_path = bd_sprintf("%s.job", path); /* NULL: no marker of jobs running (jobcut.c) */
    cat->jobs_lock = bd_mutex_new();            /* NULL: unlocked */
    char tmp[1024], id[37];
    bd_uuid_v4(id);
    if (bd_temp_dir(tmp, sizeof(tmp)) == 0) {
        cat->work_path = bd_sprintf("%s%cbrodalf-%s.db", tmp, BD_SEP, id);
        cat->owner_path = bd_sprintf("%s%cbrodalf-%s.db" OWNER_SUFFIX, tmp, BD_SEP, id);
    }
    if (!cat->path || !cat->lock_path || !cat->work_path || !cat->owner_path) {
        free(cat->path);
        free(cat->lock_path);
        free(cat->work_path);
        free(cat->owner_path);
        bd_jobs_free(cat);
        bd_secret_unlock(cat->key, sizeof(cat->key));
        free(cat);
        return NULL;
    }
    /* The marker before the working copy, so there is never a moment when
     * the working copy is there without it. Without a marker (the temp
     * folder refused it) the working copy is simply never taken for
     * stale. */
    bd_work_owner_begin(cat->owner_path, &cat->owner);
    remove_stale_work_files(tmp, id);
    return cat;
}

static void remove_work_files(bd_catalog *cat)
{
    for (size_t i = 0; i < N_WORK_SUFFIXES; i++) {
        char *p = bd_sprintf("%s%s", cat->work_path, WORK_SUFFIXES[i]);
        if (p) { bd_remove(p); free(p); }
    }
    bd_work_owner_end(cat->owner);
    cat->owner = NULL;
    bd_remove(cat->owner_path);
}

static void catalog_free(bd_catalog *cat, int owns_lock)
{
    if (cat) bd_catalog_set_progress(cat, NULL, NULL);
    if (!cat) return;
    bd_cancel_forget(cat);
    bd_scan_forget_disks(cat);
    bd_audit_end(cat);
    if (cat->db && cat->in_memory) {
        /* Its pages, so they do not linger in freed memory. */
        sqlite3_int64 n = 0;
        unsigned char *p = sqlite3_serialize(cat->db, "main", &n, SQLITE_SERIALIZE_NOCOPY);
        if (p && n > 0) bd_wipe(p, (size_t)n);
    }
    bd_memo_free(cat);
    bd_survey_forget(cat);
    bd_queue_forget(cat);
    bd_facts_forget(cat);
    bd_dirty_end(cat);
    if (cat->db) sqlite3_close(cat->db);
    bd_wipe(cat->key, sizeof(cat->key));
    bd_secret_unlock(cat->key, sizeof(cat->key));
    remove_work_files(cat);
    /* Before the lock goes: the marker is this catalog's to change. */
    if (owns_lock) bd_jobs_close(cat);
    if (owns_lock && cat->lock) bd_catalog_lock_release(cat->lock, cat->lock_path);
    bd_jobs_free(cat);
    free(cat->path);
    free(cat->lock_path);
    free(cat->work_path);
    free(cat->owner_path);
    free(cat);
}

static char g_open_error[1024];
static int g_open_damaged, g_open_errno;

/* SQLite found the database damaged inside, or not a database at all. */
static int db_damaged(bd_catalog *cat)
{
    if (!cat->db) return 0;
    int rc = sqlite3_extended_errcode(cat->db) & 0xff;
    if (rc == SQLITE_CORRUPT || rc == SQLITE_NOTADB) return 1;
    const char *m = sqlite3_errmsg(cat->db);
    return m && strstr(m, "malformed") != NULL;
}

/* The database could not be opened or saved: when that is because the disk
 * or share it is on is not there now, that is said, with what to do, and
 * is no fault in BRODALF (fail_errno). 1 if so. */
static int say_disk_gone(bd_catalog *cat)
{
    char top[1024];
    if (!cat->path || !bd_disk_gone(cat->path, top, sizeof(top))) return 0;
    bd_fail(cat, BD_ERR_IO,
            "the database %s is on %s, which is not there now: plug in the disk (or connect the share) it is on, then try again",
            cat->path, top);
    cat->fail_errno = ENODEV;
    cat->damaged = 0;
    return 1;
}

/* Open and create free the catalog on failure, so keep its message, and
 * whether the file itself is what failed. */
static bd_status fail_open(bd_catalog *cat, bd_status s, int owns_lock)
{
    if (s == BD_ERR_NOT_FOUND || s == BD_ERR_IO) say_disk_gone(cat);
    if (cat->err[0]) snprintf(g_open_error, sizeof(g_open_error), "%s", cat->err);
    else snprintf(g_open_error, sizeof(g_open_error), "%s: %s", cat->path, bd_status_name(s));
    g_open_damaged = cat->damaged || (s == BD_ERR_DB && db_damaged(cat));
    g_open_errno = cat->fail_errno;
    catalog_free(cat, owns_lock);
    return s;
}

const char *bd_open_error(void)
{
    return g_open_error;
}

int bd_open_damaged(void)
{
    return g_open_damaged;
}

int bd_open_failed_on_disk(void)
{
    return g_open_errno;
}

int bd_catalog_read_only(const bd_catalog *cat)
{
    return cat && cat->read_only;
}

const char *bd_catalog_open_note(const bd_catalog *cat)
{
    return cat ? cat->open_note : NULL;
}

/* may_read_only: opening, where a folder that cannot be written opens
 * the catalog read-only (critique 0.23.0, U38): no lock is needed, as no
 * BRODALF can save it there either. */
static bd_status take_lock(bd_catalog *cat, int may_read_only)
{
    errno = 0;
    int rc = bd_catalog_lock_take(cat->path, cat->lock_path, &cat->lock);
    int e = errno;
#ifdef _WIN32
    if (rc == 1)
        return bd_fail(cat, BD_ERR_LOCKED,
                       "%s is already open in another BRODALF window or command. Close that window, or wait for the command "
                       "to finish, and try again.",
                       cat->path);
    if (rc == 2)
        return bd_fail(cat, BD_ERR_LOCKED,
                       "%s is already open in BRODALF on another computer, or in another window or command. Close it there, or "
                       "wait for the command to finish, and try again.",
                       cat->path);
#else
    if (rc == 1)
        return bd_fail(cat, BD_ERR_LOCKED,
                       "%s is in use by another BRODALF command or window. Wait for it to finish, or stop it, and try again.",
                       cat->path);
    if (rc == 2)
        return bd_fail(cat, BD_ERR_LOCKED,
                       "%s is in use by BRODALF on another computer. If BRODALF is not running there, delete %s and try again.",
                       cat->path, cat->lock_path);
#endif
    if (rc != 0 && may_read_only && (e == EROFS || e == EACCES || e == EPERM || e == ENOSPC)) {
        cat->read_only = e;
        cat->lock = NULL;
        return BD_OK;
    }
    if (rc != 0) return bd_fail_io(cat, BD_ERR_IO, e, "cannot create lock file %s", cat->lock_path);
    return BD_OK;
}

/* Keys for the nodes of a catalog made before schema 6 (Windows only). */
static int fill_path_keys(bd_catalog *cat)
{
    char *probe = bd_path_key("a");
    if (!probe) return 0;
    free(probe);
    sqlite3_stmt *q, *u;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, rel_path FROM nodes", -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_prepare_v2(cat->db, "UPDATE nodes SET rel_fold=? WHERE id=?", -1, &u, NULL) != SQLITE_OK) {
        sqlite3_finalize(q);
        return -1;
    }
    int rc = bd_exec(cat, "BEGIN");
    int st = SQLITE_DONE;
    while (rc == 0 && (st = sqlite3_step(q)) == SQLITE_ROW) {
        char *key = bd_path_key((const char *)sqlite3_column_text(q, 1));
        if (!key) { rc = -1; break; }
        sqlite3_reset(u);
        sqlite3_bind_text(u, 1, key, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(u, 2, sqlite3_column_int64(q, 0));
        if (sqlite3_step(u) != SQLITE_DONE) rc = -1;
        free(key);
    }
    if (st != SQLITE_DONE) rc = -1;
    sqlite3_finalize(q);
    sqlite3_finalize(u);
    if (rc == 0 && bd_exec(cat, "COMMIT") != 0) rc = -1;
    if (rc != 0) bd_exec(cat, "ROLLBACK");
    return rc;
}

/* Called as each transaction commits. A transaction that wrote to the
 * main database (the catalog's own tables, not the TEMP ones) is a change
 * to save, however it was made: rows, a DELETE without WHERE (which SQLite
 * runs without the update hook), the schema. The callback only reads the
 * connection's state, as the commit hook must. */
static int on_commit(void *ctx)
{
    bd_catalog *cat = ctx;
    if (sqlite3_txn_state(cat->db, "main") != SQLITE_TXN_WRITE) return 0;
    if (bd_dirty_left(cat)) return 1; /* not through bd_commit: refused */
    /* Only bookkeeping, and nothing written since it was counted. */
    if (cat->quiet_total >= 0 && sqlite3_total_changes64(cat->db) == cat->quiet_total) cat->quiet_changes++;
    else cat->changes++;
    return 0;
}

int bd_commit_bookkeeping(bd_catalog *cat, int64_t total)
{
    cat->quiet_total = cat->defer_bookkeeping ? total : -1;
    int rc = bd_exec(cat, "COMMIT");
    cat->quiet_total = -1;
    return rc;
}

static int schema_cookie(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int v = -1;
    if (sqlite3_prepare_v2(cat->db, "PRAGMA main.schema_version", -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return v;
}

/* An in-memory database may grow as far as memory allows (SQLite's own
 * limit is 1 GiB). */
static int lift_memory_limit(bd_catalog *cat)
{
    sqlite3_int64 limit = (sqlite3_int64)1 << 42;
    return sqlite3_file_control(cat->db, "main", SQLITE_FCNTL_SIZE_LIMIT, &limit) == SQLITE_OK ? 0 : -1;
}

/* A database written from a working copy in WAL mode says so in its header
 * (bytes 18 and 19), and an in-memory database cannot be in WAL mode: it is
 * marked as an ordinary one. The file format is the same either way. */
static void image_not_wal(unsigned char *image, sqlite3_int64 len)
{
    if (len >= 100 && memcmp(image, "SQLite format 3", 16) == 0) {
        if (image[18] == 2) image[18] = 1;
        if (image[19] == 2) image[19] = 1;
    }
}

/* What an in-memory database sets: rows deleted are overwritten with
 * zeros, so they do not linger in memory, and the free pages a save writes
 * out (it does not compact the database as VACUUM INTO does) compress to
 * almost nothing. Its journal is in memory by itself. */
#define MEMORY_PRAGMAS "PRAGMA main.secure_delete=ON;"
/* A working copy on disk: a log (WAL), never synced. Nothing of BRODALF's
 * lasts in it: it is unpacked from the .brodalf when the catalog opens,
 * what lasts is the .brodalf a save writes (and flushes), and after a
 * crash or a power cut the next BRODALF deletes the working copy left
 * behind (remove_stale_work_files) and unpacks the .brodalf again. So a
 * flush of it only waits on the disk: with synchronous=NORMAL, each time
 * the log was copied into the database (every 4 MB of it), two full
 * flushes of the system's disk. If BRODALF itself stops, what it wrote is
 * in the system's cache and the file is whole. Up to 64 MB of its pages are kept in
 * memory (SQLite keeps 2 MB on its own): a scan or backup changes many
 * pages in one transaction, and with too few kept, SQLite writes them to
 * the log before the commit, then writes them again, then reads all of
 * that back to fix the log's checksums (for 20,000 new files, three
 * times the calls). */
#define WORK_PRAGMAS "PRAGMA journal_mode=WAL; PRAGMA synchronous=OFF;"
#define WORK_CACHE " PRAGMA cache_size=-65536;"

/* Before 0.28.0 a path had one row, whatever was there: a file whose name a
 * folder took later was the parent of what is in that folder, and dropped
 * the lot when it was found moved. Now a file and a folder have a row each
 * (nodes' UNIQUE, which only a new table can have), and such a folder gets
 * its own. Called once nodes has every column of SCHEMA_SQL; its triggers
 * go with the old table, and open_db makes them after this. 0, or -1. */
static int split_file_and_folder(bd_catalog *cat)
{
    static const char head[] = "CREATE TABLE IF NOT EXISTS nodes(";
    sqlite3_stmt *q;
    char *cols = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT (SELECT group_concat(name) FROM pragma_table_info('nodes')) FROM main.sqlite_schema"
                                    " WHERE type='table' AND name='nodes' AND instr(sql, 'UNIQUE(source_id, rel_path)')>0",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_step(q) == SQLITE_ROW) cols = bd_strdup((const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
    if (!cols) return 0;
    const char *def = strstr(SCHEMA_SQL, head), *end = def ? strstr(def, ");CREATE") : NULL;
    char *make = end ? bd_sprintf("CREATE TABLE nodes_new(%.*s); INSERT INTO nodes_new(%s) SELECT %s FROM nodes;",
                                  (int)(end - def - (long)(sizeof(head) - 1)), def + sizeof(head) - 1, cols, cols)
                     : NULL;
    free(cols);
    if (!make || bd_exec(cat, "PRAGMA foreign_keys=OFF; PRAGMA legacy_alter_table=ON; BEGIN") != 0) {
        free(make);
        return -1;
    }
    int rc = bd_exec(cat, make) != 0 ||
             bd_exec(cat, "DROP TABLE nodes; ALTER TABLE nodes_new RENAME TO nodes;"
                          "CREATE INDEX nodes_parent ON nodes(source_id, parent_id); CREATE INDEX nodes_in ON nodes(parent_id);"
                          "CREATE INDEX nodes_fold ON nodes(source_id, rel_fold) WHERE rel_fold IS NOT NULL;"
                          "INSERT INTO nodes(source_id, parent_id, rel_path, name, is_dir, last_seen_ms, rel_fold)"
                          " SELECT f.source_id, f.parent_id, f.rel_path, f.name, 1, f.last_seen_ms, f.rel_fold FROM nodes f"
                          " WHERE f.is_dir=0 AND EXISTS(SELECT 1 FROM nodes c WHERE c.parent_id=f.id);"
                          "UPDATE nodes SET parent_id=(SELECT d.id FROM nodes d JOIN nodes f ON f.id=nodes.parent_id WHERE d.is_dir=1"
                          " AND d.source_id=f.source_id AND d.rel_path=f.rel_path)"
                          " WHERE parent_id IN (SELECT id FROM nodes WHERE is_dir=0); COMMIT") != 0
                 ? -1
                 : 0;
    free(make);
    if (rc != 0) bd_exec(cat, "ROLLBACK");
    if (bd_exec(cat, "PRAGMA legacy_alter_table=OFF; PRAGMA foreign_keys=ON") != 0) rc = -1;
    return rc;
}

/* Open the working database: the working copy in the temp folder, or, when
 * image is set, that unpacked database in memory (SQLite takes it over,
 * also when this fails). */
static bd_status open_db(bd_catalog *cat, unsigned char *image, sqlite3_int64 len, sqlite3_int64 cap)
{
    if (image) {
        image_not_wal(image, len);
        if (sqlite3_open_v2(":memory:", &cat->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
            bd_wipe(image, (size_t)len);
            sqlite3_free(image);
            return bd_fail_db(cat, "cannot open the database in memory");
        }
        if (sqlite3_deserialize(cat->db, "main", image, len, cap,
                                SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE) != SQLITE_OK)
            return bd_fail_db(cat, "cannot open the database in memory");
        cat->in_memory = 1;
        if (lift_memory_limit(cat) != 0) return bd_fail_db(cat, "cannot open the database in memory");
    } else if (sqlite3_open_v2(cat->work_path, &cat->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                               bd_test_plain_sqlite ? NULL : bd_walbuf_vfs()) != SQLITE_OK) {
        return bd_fail_db(cat, "cannot open working database");
    }
    sqlite3_busy_timeout(cat->db, 5000);
    sqlite3_commit_hook(cat->db, on_commit, cat);
    /* SQLite's scratch data stays in memory, for every catalog: the TEMP
     * tables below (drives plugged in, files in use, a restore's
     * conflicts), sorting and temporary indexes. Set before the first TEMP
     * table, as changing it later would drop them. */
    if (bd_exec(cat, "PRAGMA foreign_keys=ON; PRAGMA temp_store=MEMORY;") != 0 ||
        bd_exec(cat, cat->in_memory ? MEMORY_PRAGMAS : bd_test_plain_sqlite ? WORK_PRAGMAS : WORK_PRAGMAS WORK_CACHE) != 0)
        return bd_fail_db(cat, "cannot configure database");
    /* What opening changes is saved with the next save; when it changes
     * nothing (the fix-ups below find nothing to fix), the catalog counts
     * as saved once it is open. */
    int cookie = schema_cookie(cat);
    if (bd_exec(cat, SCHEMA_SQL) != 0) return bd_fail_db(cat, "cannot create catalog tables");
    /* Schema 1 catalogs have no media.encrypted column. */
    sqlite3_stmt *probe;
    if (sqlite3_prepare_v2(cat->db, "SELECT encrypted FROM media LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE media ADD COLUMN encrypted INTEGER NOT NULL DEFAULT 0") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Schema 2 catalogs have no copies.stored_rev column. */
    if (sqlite3_prepare_v2(cat->db, "SELECT stored_rev FROM copies LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE copies ADD COLUMN stored_rev TEXT") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Schema 3 catalogs have no media.location column. */
    if (sqlite3_prepare_v2(cat->db, "SELECT location FROM media LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE media ADD COLUMN location TEXT") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Schema 5 catalogs have no nodes.rel_fold column. */
    if (sqlite3_prepare_v2(cat->db, "SELECT rel_fold FROM nodes LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE nodes ADD COLUMN rel_fold TEXT") != 0 || fill_path_keys(cat) != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Only rows with a key are in it, so it costs nothing where there are none. */
    if (bd_exec(cat, "CREATE INDEX IF NOT EXISTS nodes_fold ON nodes(source_id, rel_fold) WHERE rel_fold IS NOT NULL") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Catalogs from 0.4.0 and before have no drive replacement columns.
     * Earlier versions ignore them, so the schema version stays. */
    if (sqlite3_prepare_v2(cat->db, "SELECT retired_ms FROM media LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE media ADD COLUMN retired_ms INTEGER; ALTER TABLE media ADD COLUMN replaced_by INTEGER") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Schema 6 catalogs (0.6.0 and before) lack these. */
    static const struct { const char *probe, *add; } ADD[] = {
        {"SELECT active FROM sources LIMIT 0", "ALTER TABLE sources ADD COLUMN active INTEGER NOT NULL DEFAULT 1"},
        {"SELECT deleted_ack FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN deleted_ack INTEGER NOT NULL DEFAULT 0"},
        {"SELECT moved_from FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN moved_from TEXT"},
        {"SELECT btime_ns FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN btime_ns INTEGER NOT NULL DEFAULT 0"},
        {"SELECT attrs FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN attrs INTEGER NOT NULL DEFAULT 0"},
        {"SELECT lost_why FROM media LIMIT 0", "ALTER TABLE media ADD COLUMN lost_why TEXT"},
        /* Schema 7 (0.7.0) lacks these. */
        {"SELECT secondary FROM media LIMIT 0", "ALTER TABLE media ADD COLUMN secondary INTEGER NOT NULL DEFAULT 0"},
        {"SELECT limit_bytes FROM media LIMIT 0", "ALTER TABLE media ADD COLUMN limit_bytes INTEGER"},
        /* Schema 8 (0.8.0) lacks this. */
        {"SELECT hide_names FROM media LIMIT 0", "ALTER TABLE media ADD COLUMN hide_names INTEGER NOT NULL DEFAULT 0"},
        /* Before 0.19.0 a root's disk was told only by its serial number.
         * An older BRODALF leaves the column be (it names its columns). */
        {"SELECT volume_serial FROM root_disks LIMIT 0", "ALTER TABLE root_disks ADD COLUMN volume_serial TEXT"},
        /* Before 0.24.0 two drives on one disk that says no serial number
         * were not told apart from two disks (media_hardware.disk_tag). */
        {"SELECT disk_tag FROM media_hardware LIMIT 0", "ALTER TABLE media_hardware ADD COLUMN disk_tag TEXT"},
        {"SELECT disk_tag FROM root_disks LIMIT 0", "ALTER TABLE root_disks ADD COLUMN disk_tag TEXT"},
        /* Before 0.24.0 a mass change was not remembered: a backup to a
         * drive that held none of the changed files took them in, and from
         * then on they counted as backed up (bd_mass_change_hold). */
        {"SELECT held_ms FROM versions LIMIT 0", "ALTER TABLE versions ADD COLUMN held_ms INTEGER"},
        /* Before 0.24.0 a file a skip rule left out was marked deleted with
         * no word of why (U142). */
        {"SELECT left_out FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN left_out INTEGER NOT NULL DEFAULT 0"},
        /* Before 0.22.0 what BRODALF's own files take on a drive was not
         * kept (bd_media_own_get). */
        {"SELECT own_ms FROM media_catalog LIMIT 0",
         "ALTER TABLE media_catalog ADD COLUMN own_db_copies INTEGER; ALTER TABLE media_catalog ADD COLUMN own_db_bytes INTEGER;"
         " ALTER TABLE media_catalog ADD COLUMN own_db_newest INTEGER; ALTER TABLE media_catalog ADD COLUMN own_db_plain INTEGER;"
         " ALTER TABLE media_catalog ADD COLUMN own_db_old_key INTEGER; ALTER TABLE media_catalog ADD COLUMN own_other_bytes INTEGER;"
         " ALTER TABLE media_catalog ADD COLUMN own_ms INTEGER"},
        /* Before 0.24.0 a list of newest copies that could not be written
         * was forgotten once the database closed (critique 0.23.0, U206),
         * and a drive that refused every write (read-only, full) was not
         * kept as such (U62, U160). */
        {"SELECT list_missing_rev FROM media_catalog LIMIT 0", "ALTER TABLE media_catalog ADD COLUMN list_missing_rev INTEGER"},
        {"SELECT write_refused FROM media LIMIT 0",
         "ALTER TABLE media ADD COLUMN write_refused INTEGER; ALTER TABLE media ADD COLUMN write_refused_ms INTEGER"},
        /* Before 0.24.0 when a root was stopped and when a file was moved
         * were not kept (critique 0.23.0, U148, U183). The triggers below
         * keep them whoever stops the root or finds the move, 0.23.0
         * included; a stop or move from before the upgrade has no date. */
        {"SELECT stopped_ms FROM sources LIMIT 0", "ALTER TABLE sources ADD COLUMN stopped_ms INTEGER"},
        {"SELECT moved_ms FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN moved_ms INTEGER"},
        /* Before 0.24.1 when a scan found a file deleted was not kept: a
         * restore "as it was before" a mass change left out the files
         * deleted in it (full pass 0.23.0, U28). The trigger below keeps
         * it whoever marks the file deleted; one deleted before the
         * upgrade has no date. */
        {"SELECT gone_ms FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN gone_ms INTEGER"},
        /* Before the fixes of the 0.25.0 critique two partitions of a disk that says no serial number
         * were one disk only once seen plugged in together, and an old ID
         * file of a drive set up again on another disk was taken for it
         * (critique 0.25.0, 3, 4). An older BRODALF leaves both be. */
        {"SELECT disk_id FROM media_hardware LIMIT 0", "ALTER TABLE media_hardware ADD COLUMN disk_id TEXT"},
        {"SELECT setup_ms FROM media LIMIT 0", "ALTER TABLE media ADD COLUMN setup_ms INTEGER"},
        /* Before the fixes of the 0.26.0 critique nothing kept that a file
         * was deleted and made again: a restore to a date in between
         * brought it back (critique 0.26.0, 2). gaps_since_ms: since when
         * it is kept, for a database from before. */
        {"SELECT gap_n FROM nodes LIMIT 0",
         "ALTER TABLE nodes ADD COLUMN gap_from_ms INTEGER; ALTER TABLE nodes ADD COLUMN gap_to_ms INTEGER;"
         " ALTER TABLE nodes ADD COLUMN gap_n INTEGER NOT NULL DEFAULT 0;"
         " INSERT OR IGNORE INTO settings(key, value) SELECT 'gaps_since_ms',"
         " CAST((julianday('now')-2440587.5)*86400000 AS INTEGER) WHERE EXISTS(SELECT 1 FROM nodes)"},
        /* Before the fixes of the 0.26.0 critique every deletion counted
         * toward a mass change until it was marked as seen, so ordinary
         * ones added up until backups stopped (critique 0.26.0, 11). */
        {"SELECT gone_held_ms FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN gone_held_ms INTEGER"},
        {"SELECT through_ms FROM media LIMIT 0",
         "ALTER TABLE media ADD COLUMN through_ms INTEGER;"
         " UPDATE media SET through_ms=(SELECT MAX(j.started_ms) FROM jobs j WHERE j.media_id=media.id AND j.kind='backup'"
         " AND j.status IN ('done','partial'))"},
        /* In which order deletions, backups and accepted changes came,
         * whatever the clock said (BD_SQL_GONE_MARK). */
        {"SELECT gone_mark FROM nodes LIMIT 0", "ALTER TABLE nodes ADD COLUMN gone_mark INTEGER"},
        /* Before the fixes of the 0.26.0 critique a drive test cut off partway passed: nothing said how
         * much it meant to write. planned_seed is the seed of the test
         * that planned_bytes is of: an older BRODALF leaves both be when it
         * starts a test (critique 0.26.0, 3). */
        {"SELECT planned_seed FROM media_test LIMIT 0",
         "ALTER TABLE media_test ADD COLUMN planned_bytes INTEGER; ALTER TABLE media_test ADD COLUMN planned_seed TEXT"},
        /* Which plugging in of the drive its test data was written in
         * (bd_drive_plugged_key; critique 0.26.0, 46). */
        {"SELECT written_plug FROM media_test LIMIT 0", "ALTER TABLE media_test ADD COLUMN written_plug TEXT"},
        /* What a drive found wiped was suspect for before (media.c). */
        {"SELECT was_why FROM media_suspect LIMIT 0",
         "ALTER TABLE media_suspect ADD COLUMN was_why INTEGER; ALTER TABLE media_suspect ADD COLUMN was_found_ms INTEGER;"
         " ALTER TABLE media_suspect ADD COLUMN was_root TEXT; ALTER TABLE media_suspect ADD COLUMN was_other_root TEXT"},
        /* The most a test the drive failed covered, until it passes one
         * that covers as much. */
        {"SELECT failed_bytes FROM media_test LIMIT 0", "ALTER TABLE media_test ADD COLUMN failed_bytes INTEGER"},
        {"SELECT rel_path FROM left_out_items LIMIT 0", "ALTER TABLE left_out_items ADD COLUMN rel_path TEXT"},
    };
    for (size_t i = 0; i < sizeof(ADD) / sizeof(ADD[0]); i++) {
        if (sqlite3_prepare_v2(cat->db, ADD[i].probe, -1, &probe, NULL) == SQLITE_OK) sqlite3_finalize(probe);
        else if (bd_exec(cat, ADD[i].add) != 0) return bd_fail_db(cat, "cannot upgrade catalog");
    }
    if (bd_exec(cat, "CREATE INDEX IF NOT EXISTS versions_held ON versions(held_ms) WHERE held_ms IS NOT NULL") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    if (split_file_and_folder(cat) != 0) return bd_fail_db(cat, "cannot upgrade catalog");
    /* Before 0.23.0 nothing said which version of a file was current most
     * recently: a file put back to earlier contents reuses that earlier
     * (lower-numbered) version, so "the newest version number" was not "the
     * last good one" and a restore could bring back contents already thrown
     * away. versions.current_seq counts, per file, each time a version
     * becomes current; the triggers keep it whoever changes the file, an
     * older BRODALF included. What was current at the upgrade counts as the
     * most recent so far. */
    if (sqlite3_prepare_v2(cat->db, "SELECT current_seq FROM versions LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE versions ADD COLUMN current_seq INTEGER;"
                          " UPDATE versions SET current_seq=1 WHERE id IN (SELECT current_version_id FROM nodes"
                          " WHERE current_version_id IS NOT NULL)") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    if (bd_exec(cat, "CREATE TRIGGER IF NOT EXISTS versions_current AFTER UPDATE OF current_version_id ON nodes"
                     " WHEN NEW.current_version_id IS NOT NULL AND NEW.current_version_id IS NOT OLD.current_version_id"
                     " BEGIN UPDATE versions SET current_seq=(SELECT COALESCE(MAX(current_seq),0)+1 FROM versions"
                     " WHERE node_id=NEW.id) WHERE id=NEW.current_version_id; END;"
                     "CREATE TRIGGER IF NOT EXISTS versions_current_new AFTER INSERT ON nodes"
                     " WHEN NEW.current_version_id IS NOT NULL"
                     " BEGIN UPDATE versions SET current_seq=(SELECT COALESCE(MAX(current_seq),0)+1 FROM versions"
                     " WHERE node_id=NEW.id) WHERE id=NEW.current_version_id; END;") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
#define BD_SQL_NOW_MS "CAST((julianday('now')-2440587.5)*86400000 AS INTEGER)"
    if (bd_exec(cat, "CREATE TRIGGER IF NOT EXISTS sources_stopped AFTER UPDATE OF active ON sources"
                     " WHEN NEW.active IS NOT OLD.active BEGIN UPDATE sources SET stopped_ms=CASE WHEN NEW.active=0"
                     " THEN " BD_SQL_NOW_MS " END WHERE id=NEW.id; END;"
                     "CREATE TRIGGER IF NOT EXISTS nodes_moved AFTER UPDATE OF moved_from ON nodes"
                     " WHEN NEW.moved_from IS NOT OLD.moved_from BEGIN UPDATE nodes SET moved_ms=CASE WHEN"
                     " NEW.moved_from IS NOT NULL THEN " BD_SQL_NOW_MS " END WHERE id=NEW.id; END;"
                     "CREATE TRIGGER IF NOT EXISTS nodes_gone AFTER UPDATE OF deleted ON nodes"
                     " WHEN (NEW.deleted<>0) IS NOT (OLD.deleted<>0) BEGIN UPDATE nodes SET gone_ms=CASE WHEN"
                     " NEW.deleted<>0 THEN " BD_SQL_NOW_MS " END WHERE id=NEW.id; END;"
                     /* Later than every mark set before it, also when the PC's
                      * clock was ahead then or is behind now. */
                     "CREATE TRIGGER IF NOT EXISTS nodes_gone_mark AFTER UPDATE OF deleted ON nodes"
                     " WHEN (NEW.deleted<>0) IS NOT (OLD.deleted<>0) BEGIN UPDATE nodes SET gone_mark=CASE WHEN"
                     " NEW.deleted<>0 THEN MAX(" BD_SQL_NOW_MS ",1+COALESCE((SELECT MAX(through_ms) FROM media),0),"
                     "1+COALESCE((SELECT CAST(value AS INTEGER) FROM settings WHERE key='deletions_accepted_ms'),0)) END"
                     " WHERE id=NEW.id; END;"
                     /* One a skip rule left out may have changed meanwhile:
                      * counted twice, so its state then is not taken as known. */
                     "CREATE TRIGGER IF NOT EXISTS nodes_back AFTER UPDATE OF deleted ON nodes"
                     " WHEN OLD.deleted<>0 AND NEW.deleted=0 AND NEW.is_dir=0 BEGIN UPDATE nodes SET"
                     " gap_from_ms=COALESCE(gap_from_ms, OLD.gone_ms, 0), gap_to_ms=" BD_SQL_NOW_MS ","
                     " gap_n=gap_n+1+(OLD.left_out<>0 OR OLD.gone_ms IS NULL), gone_held_ms=NULL WHERE id=NEW.id; END;") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Before 0.25.0 only the name a file had before its last move was kept
     * (nodes.moved_from): a second move lost the first name, which the
     * copies on the drives may still carry (U183). node_names keeps every
     * earlier name, the first one and the 31 latest; the trigger adds each
     * name moved_from is set to, whoever sets it, an older BRODALF
     * included. At the upgrade the names known so far are taken in. */
    if (sqlite3_prepare_v2(cat->db, "SELECT node_id FROM node_names LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "CREATE TABLE node_names("
                          "  node_id INTEGER NOT NULL REFERENCES nodes(id) ON DELETE CASCADE,"
                          "  path TEXT NOT NULL," /* "<source name>/<path>", as moved_from */
                          "  moved_ms INTEGER,"   /* when it was moved away from that name; NULL if not known */
                          "  came_ms INTEGER,"    /* when it was moved to that name; NULL: its first; -1 not known */
                          "  PRIMARY KEY(node_id, path));"
                          "CREATE INDEX node_names_path ON node_names(path);"
                          "INSERT INTO node_names(node_id, path, moved_ms, came_ms) SELECT id, moved_from, moved_ms, -1 FROM nodes"
                          " WHERE moved_from IS NOT NULL;") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Before the fixes of the 0.26.0 critique a name did not say since when
     * the file had it: moved back to its first name, that one is dropped,
     * and a restore to an earlier date took the next (critique 0.26.0, 2). */
    if (sqlite3_prepare_v2(cat->db, "SELECT came_ms FROM node_names LIMIT 0", -1, &probe, NULL) == SQLITE_OK)
        sqlite3_finalize(probe);
    else if (bd_exec(cat, "ALTER TABLE node_names ADD COLUMN came_ms INTEGER; UPDATE node_names SET came_ms=-1;"
                          " DROP TRIGGER IF EXISTS node_names_add") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    if (bd_exec(cat, "CREATE TRIGGER IF NOT EXISTS node_names_add AFTER UPDATE OF moved_from ON nodes"
                     " WHEN NEW.moved_from IS NOT NULL AND NEW.moved_from IS NOT OLD.moved_from BEGIN"
                     " INSERT OR REPLACE INTO node_names(node_id, path, moved_ms, came_ms) VALUES(NEW.id, NEW.moved_from, "
                     BD_SQL_NOW_MS ", (SELECT MAX(COALESCE(moved_ms,-1)) FROM node_names WHERE node_id=NEW.id));"
                     /* Back at a name it had before: that is its name now. */
                     " DELETE FROM node_names WHERE node_id=NEW.id"
                     "  AND path=(SELECT s.name||'/'||NEW.rel_path FROM sources s WHERE s.id=NEW.source_id);"
                     " DELETE FROM node_names WHERE node_id=NEW.id"
                     "  AND rowid NOT IN (SELECT rowid FROM node_names WHERE node_id=NEW.id ORDER BY rowid DESC LIMIT 31)"
                     "  AND rowid<>(SELECT MIN(rowid) FROM node_names WHERE node_id=NEW.id); END;") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* A drive retired to be replaced (0.5.0, 0.6.0) was taken out of use
     * for good: it is lost or broken now. */
    if (bd_exec(cat, "UPDATE media SET lost_why='broken' WHERE retired_ms IS NOT NULL AND lost_why IS NULL") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    if (sqlite3_changes(cat->db) > 0) cat->open_upgraded = 1;
    /* Before 0.8.0 only whole drives were encrypted and copies.encrypted
     * was never set: every copy on an encrypted drive is sealed. */
    if (bd_exec(cat, "UPDATE copies SET encrypted=1 WHERE encrypted=0 AND media_id IN (SELECT id FROM media WHERE encrypted<>0)") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    if (sqlite3_changes(cat->db) > 0) cat->open_upgraded = 1;
    /* A job saved while it ran (a long backup saves every few minutes) and
     * never finished was cut short: one BRODALF at a time has the catalog
     * open, so nothing is running now. */
    if (bd_exec(cat, "UPDATE jobs SET status='stopped' WHERE status='running' AND finished_ms IS NULL") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    if (sqlite3_changes(cat->db) > 0) cat->open_upgraded = 1;
    /* The save this database is: one saved by an older BRODALF, or before
     * save_ids was kept, is not in its history yet. Nothing to save for it:
     * the next open adds it again. */
    if (bd_exec(cat, "INSERT OR IGNORE INTO save_ids(save_id, revision, saved_ms)"
                     " SELECT m.value, COALESCE((SELECT CAST(r.value AS INTEGER) FROM meta r WHERE r.key='revision'),0),"
                     " COALESCE((SELECT CAST(t.value AS INTEGER) FROM meta t WHERE t.key='saved_ms'),0)"
                     " FROM meta m WHERE m.key='save_id' AND m.value<>''") != 0)
        return bd_fail_db(cat, "cannot upgrade catalog");
    /* Lines BRODALF now leaves out by default reach a saved list. */
    if (bd_skip_list_upgrade(cat)) cat->open_upgraded = 1;
    int now_cookie = schema_cookie(cat);
    if (cookie < 0 || now_cookie != cookie) cat->open_upgraded = 1;
    if (bd_exec(cat, "CREATE TEMP TABLE IF NOT EXISTS connected(media_id INTEGER PRIMARY KEY, root TEXT NOT NULL);"
                     "CREATE TEMP TABLE IF NOT EXISTS in_use(path TEXT PRIMARY KEY, size INTEGER NOT NULL);"
                     /* Copies of files in use taken from a shadow copy, read in their place. */
                     "CREATE TEMP TABLE IF NOT EXISTS substitute(path TEXT PRIMARY KEY, staged TEXT NOT NULL);"
                     /* The last scan: backup roots it could not reach. (Damaged
                      * files are kept in the catalog: damaged_files.) */
                     "CREATE TEMP TABLE IF NOT EXISTS missing_sources(source_id INTEGER PRIMARY KEY, files_gone INTEGER NOT NULL DEFAULT 0, files_new INTEGER NOT NULL DEFAULT 0);"
                     /* Roots whose files the user said really were deleted: the next scan marks them. */
                     "CREATE TEMP TABLE IF NOT EXISTS accept_gone(source_id INTEGER PRIMARY KEY);"
                     /* The drives whose copies do not count by their disk: why 1
                     * on a backup root's disk (root_disks), 2 failing, 3 its ID
                     * on another disk too, 5 found wiped. Worked out from the catalog when it
                     * opens and whenever one of those changes
                     * (bd_refresh_uncounted). (Cloud files not on this PC, the
                     * disks of the backup roots and files that changed while a
                     * backup copied them are kept in the catalog.) */
                     "CREATE TEMP TABLE IF NOT EXISTS uncounted(media_id INTEGER PRIMARY KEY, why INTEGER NOT NULL);"
                     /* Drives that may have been wiped (bd_media_note_wiped). */
                     "CREATE TEMP TABLE IF NOT EXISTS maybe_wiped(media_id INTEGER PRIMARY KEY);"
                     /* The drives on the same physical disk as a backup root
                      * that is backed up: their copies of that root's files do
                      * not count, as one disk failure would lose both; copies
                      * of other roots' files there do (critique 0.23.0, U10).
                      * Worked out with temp.uncounted. */
                     "CREATE TEMP TABLE IF NOT EXISTS same_disk(media_id INTEGER NOT NULL, source_id INTEGER NOT NULL,"
                     " PRIMARY KEY(media_id, source_id)) WITHOUT ROWID;"
                     /* The last scan: links it did not follow whose target no
                     * backup root holds. */
                     "CREATE TEMP TABLE IF NOT EXISTS links(source_id INTEGER NOT NULL, rel_path TEXT NOT NULL, target TEXT NOT NULL,"
                     " is_dir INTEGER NOT NULL, PRIMARY KEY(source_id, rel_path));"
                     /* The last bit-rot scan: files as they were that it could not read. */
                     "CREATE TEMP TABLE IF NOT EXISTS bitrot_unread(node_id INTEGER PRIMARY KEY);"
                     /* During a scan: left_out_items as it was when the scan began,
                      * and the paths of this root left out by such a line now. */
                     "CREATE TEMP TABLE IF NOT EXISTS left_out_was(ident TEXT NOT NULL, made_ns INTEGER, mtime_ns INTEGER,"
                     " is_dir INTEGER, source_id INTEGER, path_key TEXT, own INTEGER, line TEXT, rel_path TEXT);"
                     "CREATE INDEX IF NOT EXISTS temp.left_out_was_i ON left_out_was(ident);"
                     "CREATE TEMP TABLE IF NOT EXISTS left_out_now(path_key TEXT PRIMARY KEY);"
                     /* During a scan: files it added and files it marked deleted;
                      * before 1: a stopped scan before it did, so it does not
                      * count them. */
                     "CREATE TEMP TABLE IF NOT EXISTS scan_new(node_id INTEGER PRIMARY KEY, before INTEGER NOT NULL DEFAULT 0);"
                     "CREATE TEMP TABLE IF NOT EXISTS scan_gone(node_id INTEGER PRIMARY KEY, before INTEGER NOT NULL DEFAULT 0);"
                     /* ... and files where it found a folder of the same name. */
                     "CREATE TEMP TABLE IF NOT EXISTS scan_kind(node_id INTEGER PRIMARY KEY);"
                     /* Found by this scan and as it was: its row is not written. */
                     "CREATE TEMP TABLE IF NOT EXISTS scan_seen(node_id INTEGER PRIMARY KEY);"
                     /* During one root's scan: its files found online-only. */
                     "CREATE TEMP TABLE IF NOT EXISTS scan_online(node_id INTEGER PRIMARY KEY);"
                     /* During one root's scan: the contents of the files new in it. */
                     "CREATE TEMP TABLE IF NOT EXISTS scan_new_hash(hash TEXT NOT NULL, size INTEGER NOT NULL,"
                     " PRIMARY KEY(hash, size)) WITHOUT ROWID;"
                     /* Working tables for finding moved files after a scan. */
                     "CREATE TEMP TABLE IF NOT EXISTS mv_gone(node_id INTEGER PRIMARY KEY, hash TEXT NOT NULL, size INTEGER NOT NULL);"
                     /* tail: the path in its root from its end to its start
                      * (bd_reversed), so that the files with the same contents
                      * under one name, or one folder and name, are found by the
                      * index among thousands alike. */
                     "CREATE TEMP TABLE IF NOT EXISTS mv_new(node_id INTEGER PRIMARY KEY, hash TEXT NOT NULL, size INTEGER NOT NULL,"
                     " tail BLOB NOT NULL);"
                     "CREATE INDEX IF NOT EXISTS temp.mv_gone_h ON mv_gone(hash, size);"
                     "CREATE INDEX IF NOT EXISTS temp.mv_new_h ON mv_new(hash, size, tail);"
                     "CREATE TEMP TABLE IF NOT EXISTS mv_dirs(node_id INTEGER PRIMARY KEY);"
                     "CREATE TEMP TABLE IF NOT EXISTS mv_pair(from_id INTEGER PRIMARY KEY, to_id INTEGER NOT NULL UNIQUE);"
                     /* During a scan: roots pointed one folder up or down with
                      * root-move, and the folders that tells (U197). */
                     "CREATE TEMP TABLE IF NOT EXISTS root_shifts(source_id INTEGER PRIMARY KEY, up INTEGER NOT NULL,"
                     " pfx TEXT NOT NULL);"
                     /* The last restore: files it left alone because something else was there. */
                     "CREATE TEMP TABLE IF NOT EXISTS restore_conflicts(id INTEGER PRIMARY KEY, source_name TEXT NOT NULL,"
                     " rel_path TEXT NOT NULL, dest TEXT NOT NULL, want_size INTEGER NOT NULL, want_mtime_ns INTEGER NOT NULL,"
                     " have_size INTEGER NOT NULL, have_mtime_ns INTEGER NOT NULL, version_id INTEGER NOT NULL DEFAULT 0);"
                     /* ... and files its disk had no room for (the first hundred). */
                     "CREATE TEMP TABLE IF NOT EXISTS restore_no_room(id INTEGER PRIMARY KEY, dest TEXT NOT NULL);"
                     /* A restore of the files a mass change counts: the scans that were
                      * an earlier burst of it (restore_bursts_fill). */
                     "CREATE TEMP TABLE IF NOT EXISTS restore_burst(ms INTEGER PRIMARY KEY);"
                     /* A restore to a date: files whose state then takes more
                      * than their versions' first scans (bd_restore_then_fill). */
                     "CREATE TEMP TABLE IF NOT EXISTS restore_then(node_id INTEGER PRIMARY KEY, version_id INTEGER, path TEXT,"
                     " absent INTEGER NOT NULL, unsure INTEGER NOT NULL);"
                     /* A restore: the versions with a good copy by their contents, and
                      * those without one of their own whose contents have one
                      * (same_now_fill). */
                     "CREATE TEMP TABLE IF NOT EXISTS same_contents(hash TEXT, size INTEGER, version_id INTEGER);"
                     "CREATE INDEX IF NOT EXISTS temp.same_contents_h ON same_contents(hash, size);"
                     "CREATE TEMP TABLE IF NOT EXISTS same_now(version_id INTEGER PRIMARY KEY);"
                     /* The same for a view that names such a file (bd_same_contents). */
                     "CREATE TEMP TABLE IF NOT EXISTS same_shown(version_id INTEGER PRIMARY KEY);"
                     /* During a backup: the drives it writes to. */
                     "CREATE TEMP TABLE IF NOT EXISTS bk_dests(media_id INTEGER PRIMARY KEY, secondary INTEGER NOT NULL);") != 0 ||
        bd_drives_now_fill(cat) != 0)
        return bd_fail_db(cat, "cannot create session tables");
    bd_refresh_uncounted(cat);
    if (bd_dirty_begin(cat) != 0) return bd_fail_db(cat, "cannot create session tables");
    return BD_OK;
}

static int meta_get(bd_catalog *cat, const char *key, char *out, size_t out_len)
{
    sqlite3_stmt *st;
    int found = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT value FROM meta WHERE key=?", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(st) == SQLITE_ROW) {
        snprintf(out, out_len, "%s", (const char *)sqlite3_column_text(st, 0));
        found = 1;
    }
    sqlite3_finalize(st);
    return found;
}

static int meta_set(bd_catalog *cat, const char *key, const char *value)
{
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(cat->db, "INSERT OR REPLACE INTO meta(key,value) VALUES(?,?)", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, value, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(st);
    return rc;
}

/* The database unpacked into memory, in a buffer SQLite can take over. */
typedef struct {
    unsigned char *buf;
    sqlite3_int64 len, cap;
} bd_image;

static int image_reserve(bd_image *m, sqlite3_int64 need)
{
    if (need <= m->cap) return 0;
    sqlite3_int64 cap = m->cap ? m->cap : (sqlite3_int64)1 << 20;
    while (cap < need) cap *= 2;
    unsigned char *p = sqlite3_realloc64(m->buf, (sqlite3_uint64)cap);
    if (!p) return -1;
    m->buf = p;
    m->cap = cap;
    return 0;
}

static void image_free(bd_image *m)
{
    if (m->buf) bd_wipe(m->buf, (size_t)m->len);
    sqlite3_free(m->buf);
    m->buf = NULL;
    m->len = m->cap = 0;
}

static char g_temp_note[1400];

/* Opening keeps the database in memory, as the temp folder cannot take
 * its working copy: said once it is open (bd_catalog_open_note). */
static void temp_note(bd_catalog *cat)
{
    char tmp[1024] = "";
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) snprintf(tmp, sizeof(tmp), "(not known)");
    snprintf(g_temp_note, sizeof(g_temp_note),
             "The temp folder %s has no room for the database's working copy, so it is kept in memory while it is open.",
             tmp);
    if (!cat->open_note) cat->open_note = g_temp_note;
}

/* Room in the temp folder for the working copy of the catalog file being
 * read from in, and the snapshot a save makes beside it: about 8 times
 * the packed file each (as a database packs), and 64 MB to grow. 0: not
 * that much (temp_note said so); 1: room, or it cannot be told. */
static int temp_has_room(bd_catalog *cat, FILE *in)
{
    char tmp[1024];
    int64_t total = 0, free_bytes = -1;
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0 || bd_disk_space(tmp, &total, &free_bytes) != 0 || free_bytes < 0) return 1;
    long here = ftell(in);
    if (here < 0 || fseek(in, 0, SEEK_END) != 0) return 1;
    long size = ftell(in);
    if (fseek(in, here, SEEK_SET) != 0) return 1;
    int64_t need = (int64_t)(size > 0 ? size : 0) * 16 + ((int64_t)64 << 20);
    if (free_bytes >= need) return 1;
    temp_note(cat);
    return 0;
}

/* Unpack the catalog's database to the working copy at out_path, or, with
 * out_path NULL, into mem; name is the file read, for messages. What fails
 * because of what is in the file (it cannot be read, or does not unpack
 * whole) sets cat->damaged. */
static bd_status decompress_to(bd_catalog *cat, bd_source *in, const char *name, const char *out_path, bd_image *mem)
{
    FILE *out = NULL;
    if (out_path && !(out = bd_fopen(out_path, "wb")))
        return bd_fail_io(cat, BD_ERR_IO, errno, "cannot create working copy %s", out_path);
    ZSTD_DCtx *dctx = ZSTD_createDCtx();
    size_t in_cap = ZSTD_DStreamInSize(), out_cap = ZSTD_DStreamOutSize();
    void *ibuf = malloc(in_cap), *obuf = malloc(out_cap);
    bd_status status = BD_OK;
    size_t last = 1;
    int first = 1;
    if (!dctx || !ibuf || !obuf) { status = bd_fail(cat, BD_ERR_NOMEM, "out of memory"); goto done; }
    for (;;) {
        long got = bd_source_read(in, ibuf, in_cap);
        if (got == -3) { cat->damaged = 1; status = bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", name); goto done; }
        if (got < 0) { cat->damaged = 1; status = bd_fail(cat, BD_ERR_IO, "cannot read %s", name); goto done; }
        if (got == 0) break;
        size_t n = (size_t)got;
        /* A catalog saved from memory says how big it is unpacked: room
         * for all of it at once. Others grow as they unpack. */
        if (mem && first) {
            unsigned long long size = ZSTD_getFrameContentSize(ibuf, n);
            if (size != ZSTD_CONTENTSIZE_UNKNOWN && size != ZSTD_CONTENTSIZE_ERROR && size < ((unsigned long long)1 << 42))
                image_reserve(mem, (sqlite3_int64)size);
        }
        first = 0;
        ZSTD_inBuffer ib = {ibuf, n, 0};
        while (ib.pos < ib.size) {
            ZSTD_outBuffer ob = {obuf, out_cap, 0};
            if (mem) {
                if (image_reserve(mem, mem->len + (sqlite3_int64)out_cap) != 0) {
                    status = bd_fail(cat, BD_ERR_NOMEM, "not enough memory to open %s", name);
                    goto done;
                }
                ob.dst = mem->buf + mem->len; /* straight into the image */
            }
            last = ZSTD_decompressStream(dctx, &ob, &ib);
            if (ZSTD_isError(last)) {
                cat->damaged = 1;
                status = bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: %s", name, ZSTD_getErrorName(last));
                goto done;
            }
            if (mem) {
                mem->len += (sqlite3_int64)ob.pos;
            } else if (!out) {
                /* Only read through: what it unpacks to is not kept. */
            } else if (fwrite(obuf, 1, ob.pos, out) != ob.pos) {
                status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write working copy %s", out_path);
                goto done;
            }
        }
    }
    if (last != 0) {
        cat->damaged = 1;
        status = bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: it ends early, as a file cut short does", name);
    }
done:
    ZSTD_freeDCtx(dctx);
    free(ibuf);
    free(obuf);
    if (out && fclose(out) != 0 && status == BD_OK)
        status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write working copy %s", out_path);
    if (status != BD_OK && mem) image_free(mem);
    return status;
}

/* How hard a save packs the database. At 100,000 files level 1 took 0.4 s
 * of each save and level 9 1.7 s, for a file under 5% bigger (16.9 MB
 * against 16.1 MB; level 3: 0.7 s, 16.7 MB). Packing alone, of a database
 * the command line made of 100,000 files: 0.1 s against 1.0 s, 15.2 MB
 * against 14.3 MB; of 20,000 files 2.9 MB against 2.1 MB, as level 9 then
 * still reaches back from an index to its table. Levels 2 to 6 pack no
 * smaller than 1. Unpacking takes the same time at any level, and every
 * zstd reader, older BRODALFs' included, opens a file packed at any level. */
#define CATALOG_ZSTD_LEVEL 1

/* Pack the snapshot file at in_path, or, with in_path NULL, the image of
 * an in-memory database. */
static bd_status compress_to(bd_catalog *cat, const char *in_path, const unsigned char *image, sqlite3_int64 image_len,
                             bd_sink *out, const char *out_name)
{
    FILE *in = NULL;
    if (in_path && !(in = bd_fopen(in_path, "rb"))) return bd_fail(cat, BD_ERR_IO, "cannot read snapshot %s", in_path);
    ZSTD_CCtx *cctx = ZSTD_createCCtx();
    size_t in_cap = ZSTD_CStreamInSize(), out_cap = ZSTD_CStreamOutSize();
    void *ibuf = malloc(in_cap), *obuf = malloc(out_cap);
    bd_status status = BD_OK;
    sqlite3_int64 pos = 0;
    if (!cctx || !ibuf || !obuf) { status = bd_fail(cat, BD_ERR_NOMEM, "out of memory"); goto done; }
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, CATALOG_ZSTD_LEVEL);
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_checksumFlag, 1);
    /* Recorded in the frame, so opening knows how much memory it needs.
     * Every zstd reader takes it; older BRODALFs ignore it. */
    if (!in) ZSTD_CCtx_setPledgedSrcSize(cctx, (unsigned long long)image_len);
    for (;;) {
        size_t n;
        const void *from = ibuf;
        if (in) {
            n = fread(ibuf, 1, in_cap, in);
        } else {
            sqlite3_int64 left = image_len - pos;
            n = left < (sqlite3_int64)in_cap ? (size_t)left : in_cap;
            from = image + pos;
            pos += (sqlite3_int64)n;
        }
        int last = n < in_cap;
        if (last && in && ferror(in)) { status = bd_fail(cat, BD_ERR_IO, "cannot read snapshot %s", in_path); goto done; }
        ZSTD_EndDirective mode = last ? ZSTD_e_end : ZSTD_e_continue;
        ZSTD_inBuffer ib = {from, n, 0};
        int finished;
        do {
            ZSTD_outBuffer ob = {obuf, out_cap, 0};
            size_t remaining = ZSTD_compressStream2(cctx, &ob, &ib, mode);
            if (ZSTD_isError(remaining)) {
                status = bd_fail(cat, BD_ERR_IO, "compression failed: %s", ZSTD_getErrorName(remaining));
                goto done;
            }
            if (bd_sink_write(out, obuf, ob.pos) != 0) {
                status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", out_name);
                goto done;
            }
            finished = last ? (remaining == 0) : (ib.pos == ib.size);
        } while (!finished);
        if (last) break;
    }
done:
    ZSTD_freeCCtx(cctx);
    free(ibuf);
    free(obuf);
    if (in) fclose(in);
    return status;
}

/* A copy of the in-memory database as it stands, for a save. Taken holding
 * the connection's mutex, so no other thread changes it meanwhile (SQLite
 * does not lock an in-memory database for this by itself), and refused
 * while a transaction is writing to it, whose pages may be half written:
 * a save from the working copy (VACUUM INTO) refuses that too. */
static bd_status memory_snapshot(bd_catalog *cat, unsigned char **image, sqlite3_int64 *len)
{
    *image = NULL;
    *len = 0;
    sqlite3_mutex *m = sqlite3_db_mutex(cat->db);
    sqlite3_mutex_enter(m);
    int writing = sqlite3_txn_state(cat->db, "main") == SQLITE_TXN_WRITE;
    if (!writing) *image = sqlite3_serialize(cat->db, "main", len, 0);
    sqlite3_mutex_leave(m);
    if (writing) return bd_fail(cat, BD_ERR_DB, "cannot snapshot catalog: a change to it is still being made");
    if (!*image) return bd_fail(cat, BD_ERR_NOMEM, "not enough memory to save the catalog");
    return BD_OK;
}

bd_status bd_catalog_keep_in_memory(bd_catalog *cat)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    if (cat->in_memory || bd_test_work_on_disk) return BD_OK;
    /* Swapping the database under a statement another thread is running
     * would pull it from under that statement: wait for none to be running
     * (holding the connection's mutex, no new one starts meanwhile). */
    sqlite3_mutex *m = sqlite3_db_mutex(cat->db);
    bd_status s = BD_OK;
    for (int tries = 0;; tries++) {
        sqlite3_mutex_enter(m);
        int busy = sqlite3_txn_state(cat->db, "main") != SQLITE_TXN_NONE;
        for (sqlite3_stmt *st = NULL; !busy && (st = sqlite3_next_stmt(cat->db, st)) != NULL;) busy = sqlite3_stmt_busy(st);
        if (!busy) {
            sqlite3_int64 len = 0;
            unsigned char *image = sqlite3_serialize(cat->db, "main", &len, 0);
            if (!image) {
                s = bd_fail(cat, BD_ERR_NOMEM, "not enough memory to keep the database in memory");
            } else if (bd_dirty_pause(cat) != 0) {
                s = bd_fail_db(cat, "cannot move the database into memory");
                bd_wipe(image, (size_t)len);
                sqlite3_free(image);
            } else {
                image_not_wal(image, len);
                /* This closes the working copy (SQLite frees image if it fails). */
                int rc = sqlite3_deserialize(cat->db, "main", image, len, len,
                                             SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE);
                if (rc == SQLITE_OK) cat->in_memory = 1;
                if (bd_dirty_again(cat) != 0 || rc != SQLITE_OK || lift_memory_limit(cat) != 0 || bd_exec(cat, MEMORY_PRAGMAS) != 0)
                    s = bd_fail_db(cat, "cannot move the database into memory");
            }
        }
        sqlite3_mutex_leave(m);
        if (!busy) break;
        if (tries == 250) return bd_fail(cat, BD_ERR_DB, "the database is busy: try again once the running job has finished");
        bd_sleep_ms(20);
    }
    if (cat->in_memory) {
        remove_work_files(cat);
        bd_no_crash_dumps_of_memory();
    }
    return s;
}

/* A save whose rename to dest gave rc (-1 or -2): what is at dest now.
 * Renamed (-2, or .saving gone and dest there): it reached its place, the
 * disk did not confirm it (BD_ERR_NOT_CONFIRMED). Not renamed, dest there:
 * a failed save, and .saving goes. Otherwise (dest gone and .saving
 * there, as a replace on FAT and exFAT that removed the file and did not
 * rename leaves it; or it cannot be told) .saving may be the only whole
 * copy: it is kept (*keep_saving), opening the file finishes it, and the
 * save counts as reached but not confirmed. With no file at dest before
 * (had_dest 0) and .saving there, nothing is lost: a failed save. */
static bd_status rename_failed(bd_catalog *cat, const char *saving, const char *dest, int rc, int e, int had_dest,
                               int *keep_saving)
{
    bd_stat_t st;
    int sv = rc == -2 ? 1 : bd_stat_ex(saving, &st), ds = rc == -2 ? 0 : bd_stat_ex(dest, &st);
    if (sv == 1 && ds == 0)
        return bd_fail(cat, BD_ERR_NOT_CONFIRMED,
                       "%s holds this save, but the disk did not confirm that it lasts: a power cut soon could undo it",
                       dest);
    if (sv == 0 && ds == 0) {
        /* The folder took the save, the file would not be replaced: it is
         * set read-only or locked against changes (chattr +i), or held. Said
         * with its cause, as no fault in BRODALF (critique 0.23.0, U37). */
        if (e == EROFS) return bd_fail_io(cat, BD_ERR_IO, e, "cannot replace %s", dest);
        if (e == EPERM || e == EACCES) {
            bd_fail(cat, BD_ERR_IO,
                    "cannot replace %s: no permission to change it. The file is set read-only or locked against changes, or "
                    "another program holds it: allow changes to it, then try again",
                    dest);
            cat->fail_errno = e;
            return BD_ERR_IO;
        }
        return bd_fail_io(cat, BD_ERR_IO, e, "cannot replace %s", dest);
    }
    if (!had_dest && sv == 0) return bd_fail(cat, BD_ERR_IO, "cannot write %s", dest);
    *keep_saving = 1;
    if (sv == 1 && ds == 1) return bd_fail(cat, BD_ERR_IO, "%s and its save are both gone", dest);
    if (sv == 0 && ds == 1)
        return bd_fail(cat, BD_ERR_NOT_CONFIRMED,
                       "this save is in %s, as %s could not take its place: opening %s finishes it", saving, dest,
                       dest);
    return bd_fail(cat, BD_ERR_NOT_CONFIRMED,
                   "cannot tell whether %s holds this save: the disk did not answer", dest);
}

/* On a volume that needs a check (bd_needs_check), a save writes over,
 * truncates and replaces nothing it did not make itself: on FAT and exFAT a
 * rename that a power cut or an unplugging cut short can leave the catalog
 * file and its save (".saving") sharing one file's space on the disk, and
 * removing or writing over the one spoils the other. So a save of it left
 * over, and the catalog file itself unless this process saved it there,
 * are set aside under the first free name of <dest>.kept1 to
 * <dest>.kept<KEPT_MAX> (renamed: nothing on the disk is freed), and the
 * save then takes its name, never over a file. A cut between the two
 * leaves .saving alone, which opening finishes. Once the volume is
 * checked, the next save of the catalog removes them (remove_kept). */
#define KEPT_MAX 99

/* Set the file at path aside as the first free <dest>.keptN. 0, or -1. */
static int set_aside_kept(const char *dest, const char *path)
{
    for (int i = 1; i <= KEPT_MAX; i++) {
        char *k = bd_sprintf("%s.kept%d", dest, i);
        if (!k) return -1;
        bd_stat_t st;
        int there = bd_stat_ex(k, &st);
        int rc = there == 1 ? bd_rename_noreplace(path, k) : 0;
        free(k);
        if (there == 1) return rc == -1 ? -1 : 0; /* -2: renamed, not confirmed; it is not over anything */
        if (there < 0) return -1;
    }
    return -1;
}

/* The files saves set aside beside the catalog (set_aside_kept), once its
 * volume is known not to need a check: they are earlier saves of it,
 * BRODALF's own. Looked for once while the catalog is open. */
static void remove_kept(bd_catalog *cat)
{
    if (cat->kept_cleared || bd_needs_check(cat->path) != 0) return;
    cat->kept_cleared = 1;
    for (int i = 1; i <= KEPT_MAX; i++) {
        char *k = bd_sprintf("%s.kept%d", cat->path, i);
        if (!k) return;
        bd_stat_t st;
        int there = bd_stat_ex(k, &st);
        if (there == 0 && st.is_file && !st.is_link) bd_remove(k);
        free(k);
        if (there == 1) return; /* they are set aside under the first free name */
    }
}

bd_status bd_catalog_save_to(bd_catalog *cat, const char *dest, int encrypt)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    uint8_t block[BD_KEY_BLOCK], recovery[BD_KEY_BLOCK];
    if (encrypt && (!cat->have_key || bd_catalog_key_block(cat, block) != 0))
        return bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to save an encrypted catalog");
    int with_recovery = encrypt && bd_catalog_recovery_block(cat, recovery) == 0;
    /* The snapshot to save: a file beside the working copy, or, for a
     * catalog in memory, a copy in memory. */
    char *snapshot = cat->in_memory ? NULL : bd_sprintf("%s.snapshot", cat->work_path);
    char *saving = bd_sprintf("%s.saving", dest);
    unsigned char *image = NULL;
    sqlite3_int64 image_len = 0;
    bd_status status = BD_OK;
    FILE *out = NULL;
    bd_sink sink = {NULL, NULL, 0, 0, 0};
    /* .saving is never removed while it may be the only whole copy
     * (keep_saving). */
    int keep_saving = 0, had_dest = 1;
    /* On a volume that needs a check: .saving is removed on failure only
     * if this save made it (saving_ours). */
    int check = bd_needs_check(dest) == 1, saving_ours = 0;
    int dest_ours = cat->path && strcmp(dest, cat->path) == 0 && cat->path_ours;
    bd_stat_t dst;
    if ((!cat->in_memory && !snapshot) || !saving) { status = bd_fail(cat, BD_ERR_NOMEM, "out of memory"); goto done; }
    if (cat->path && strcmp(dest, cat->path) == 0 && bd_stat_ex(dest, &dst) == 1 && bd_stat_ex(saving, &dst) == 0 &&
        bd_rename_noreplace(saving, dest) == -1) {
        /* An earlier save is left in .saving alone (on FAT and exFAT a
         * replace removes the file, then renames: the rename failed). It
         * takes the catalog's name first, never over a file, so that this
         * save does not write over the only whole copy. */
        keep_saving = 1;
        status = bd_fail(cat, BD_ERR_IO, "the last save is in %s alone and cannot take its name; close the catalog and "
                                         "open it again, which finishes that save", saving);
        goto done;
    }
    /* No file at dest before: a save that does not reach it loses nothing. */
    had_dest = bd_stat_ex(dest, &dst) != 1;

    if (cat->in_memory) {
        if ((status = memory_snapshot(cat, &image, &image_len)) != BD_OK) goto done;
    } else {
        bd_remove(snapshot);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(cat->db, "VACUUM INTO ?", -1, &st, NULL) != SQLITE_OK) { status = bd_fail_db(cat, "cannot snapshot catalog"); goto done; }
        sqlite3_bind_text(st, 1, snapshot, -1, SQLITE_STATIC);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) status = bd_fail_db(cat, "cannot snapshot catalog");
        /* No room for the snapshot in the temp folder: from memory instead,
         * so what the job did is not lost (critique 0.23.0, U207). */
        if (rc != SQLITE_DONE && cat->fail_errno) {
            bd_remove(snapshot);
            if (bd_catalog_keep_in_memory(cat) == BD_OK) {
                temp_note(cat);
                free(snapshot);
                snapshot = NULL;
                status = memory_snapshot(cat, &image, &image_len);
            } else {
                status = BD_ERR_DB;
            }
        }
        if (status != BD_OK) goto done;
    }

    if (check && bd_stat_ex(saving, &dst) != 1 && set_aside_kept(dest, saving) != 0) {
        keep_saving = 1;
        status = bd_fail(cat, BD_ERR_IO,
                         "cannot set aside %s, left by an earlier save, on a drive that needs a check: check the drive "
                         "(File Explorer: right-click it, Properties, Tools, Check), then save again", saving);
        goto done;
    }
    if (cat->read_only && cat->path && strcmp(dest, cat->path) == 0) {
        status = bd_fail_io(cat, BD_ERR_IO, cat->read_only, "cannot save %s", dest);
        goto done;
    }
    out = check ? bd_fopen_new(saving) : bd_fopen(saving, "wb");
    if (!out) { status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", saving); goto done; }
    saving_ours = 1;
    unsigned char header[16];
    memcpy(header, BD_MAGIC, 8);
    put_u32(header + 8, BD_FORMAT_VERSION);
    put_u32(header + 12, (encrypt ? 1u : 0u) | (with_recovery ? 2u : 0u));
    if (fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
        (encrypt && fwrite(block, 1, sizeof(block), out) != sizeof(block)) ||
        (with_recovery && fwrite(recovery, 1, sizeof(recovery), out) != sizeof(recovery))) {
        status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", saving);
        goto done;
    }
    sink.file = out;
    if (encrypt && !(sink.sealer = bd_seal_begin(out, cat->key))) {
        status = bd_fail(cat, BD_ERR_IO, "cannot encrypt %s: out of memory, or the system gave no random numbers", dest);
        goto done;
    }
    status = compress_to(cat, snapshot, image, image_len, &sink, saving);
    if (sink.sealer) {
        if (bd_seal_end(sink.sealer) != 0 && status == BD_OK) status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", saving);
        sink.sealer = NULL;
    }
    if (status != BD_OK) goto done;
    if (bd_fsync(out) != 0) { status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot flush %s to disk", saving); goto done; }
    if (fclose(out) != 0) { out = NULL; status = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", saving); goto done; }
    out = NULL;
    int rc;
    if (!check || dest_ours) {
        rc = bd_rename_replace(saving, dest);
    } else if (had_dest && bd_stat_ex(dest, &dst) != 1 && set_aside_kept(dest, dest) != 0) {
        status = bd_fail(cat, BD_ERR_IO,
                         "cannot set aside %s on a drive that needs a check: check the drive (File Explorer: right-click "
                         "it, Properties, Tools, Check), then save again", dest);
        goto done;
    } else {
        rc = bd_rename_noreplace(saving, dest);
    }
    if (rc != 0) status = rename_failed(cat, saving, dest, rc, errno, had_dest, &keep_saving);
    /* It has its name (also when the disk did not confirm that lasts). */
    if ((rc == 0 || rc == -2) && cat->path && strcmp(dest, cat->path) == 0) cat->path_ours = 1;
    if (status == BD_OK && cat->path && strcmp(dest, cat->path) == 0) remove_kept(cat);

done:
    if (sink.sealer) bd_seal_end(sink.sealer);
    if (out) fclose(out);
    if (status != BD_OK && saving && !keep_saving && (saving_ours || !check)) bd_remove(saving);
    if (snapshot) { bd_remove(snapshot); free(snapshot); }
    if (image) { bd_wipe(image, (size_t)image_len); sqlite3_free(image); }
    free(saving);
    return status;
}

bd_status bd_catalog_can_save(bd_catalog *cat)
{
    if (!cat || !cat->db || !cat->path) return BD_ERR_INVALID;
    if (cat->read_only)
        return bd_fail_io(cat, BD_ERR_IO, cat->read_only, "cannot save the database at %s", cat->path);
    /* The file itself may refuse to be replaced (read-only, locked
     * against changes): opened for writing, and closed unchanged. */
    bd_stat_t st;
    int64_t size = 0;
    if (bd_stat(cat->path, &st) == 0) {
        size = st.size;
        FILE *f = bd_fopen(cat->path, "r+b");
        int e = errno;
        if (!f && bd_open_was_in_use()) {
            bd_fail(cat, BD_ERR_IO,
                    "cannot save the database at %s: another program has the file open. Close that program, or wait until it is "
                    "done, then try again",
                    cat->path);
            cat->fail_errno = e ? e : EACCES;
            return BD_ERR_IO;
        }
        if (!f) return bd_fail_io(cat, BD_ERR_IO, e, "cannot save the database at %s", cat->path);
        fclose(f);
    } else if (say_disk_gone(cat)) {
        return BD_ERR_IO;
    }
    /* A save writes the whole database beside the file before it takes
     * its place: room for one more, and 1 MB to grow. */
    char *dir = bd_sprintf("%s", cat->path);
    if (!dir) return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    char *slash = strrchr(dir, '/');
#ifdef _WIN32
    char *back = strrchr(dir, '\\');
    if (back && (!slash || back > slash)) slash = back;
#endif
    if (slash) slash[1] = '\0';
    else snprintf(dir, strlen(dir) + 1, ".");
    int64_t total = 0, free_bytes = -1;
    int known = bd_disk_space(dir, &total, &free_bytes) == 0 && free_bytes >= 0;
    free(dir);
    if (known && free_bytes < size + ((int64_t)1 << 20)) {
        char a[32], b[32];
        bd_size_text(size + ((int64_t)1 << 20), a, sizeof(a));
        bd_size_text(free_bytes, b, sizeof(b));
        return bd_fail_io(cat, BD_ERR_IO, ENOSPC, "cannot save the database at %s: a save needs about %s free there, and only %s is",
                          cat->path, a, b);
    }
    return BD_OK;
}

int bd_catalog_saved_as(bd_catalog *cat, int encrypt)
{
    return cat && cat->db && !bd_catalog_unsaved(cat) && bd_catalog_file_needs_passphrase(cat->path) == (encrypt != 0);
}

bd_status bd_catalog_copy_saved(bd_catalog *cat, const char *dest)
{
    FILE *in = bd_fopen_own(cat->path);
    if (!in) return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot read %s", cat->path);
    /* Over nothing on a volume that needs a check (bd_needs_check). */
    FILE *out = bd_needs_check(dest) == 1 ? bd_fopen_new(dest) : bd_fopen(dest, "wb");
    if (!out) {
        int e = errno;
        fclose(in);
        return bd_fail_io(cat, BD_ERR_IO, e, "cannot write %s", dest);
    }
    size_t cap = (size_t)1 << 20;
    unsigned char *buf = malloc(cap);
    bd_status s = buf ? BD_OK : bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    size_t n;
    while (s == BD_OK && (n = fread(buf, 1, cap, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) s = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", dest);
    if (s == BD_OK && ferror(in)) s = bd_fail(cat, BD_ERR_NOT_FOUND, "cannot read %s", cat->path);
    if (s == BD_OK && bd_fsync(out) != 0) s = bd_fail_io(cat, BD_ERR_IO, errno, "cannot flush %s to disk", dest);
    if (fclose(out) != 0 && s == BD_OK) s = bd_fail_io(cat, BD_ERR_IO, errno, "cannot write %s", dest);
    fclose(in);
    free(buf);
    if (s != BD_OK) bd_remove(dest);
    return s;
}

int64_t bd_catalog_revision(bd_catalog *cat)
{
    char v[32];
    return cat && cat->db && meta_get(cat, "revision", v, sizeof(v)) ? atoll(v) : 0;
}

int bd_catalog_revision_past(bd_catalog *cat, int64_t revision)
{
    int64_t mine = bd_catalog_revision(cat);
    if (revision <= mine) return 0;
    char v[32];
    snprintf(v, sizeof(v), "%lld", (long long)revision);
    if (meta_set(cat, "revision", v) != 0) return -1;
    /* What waits for the next save by its number, a new passphrase or
     * recovery key (note_key_change), gets that save's number still. */
    static const char *const keys[] = {"passphrase_rev", "recovery_key_rev", "passphrase_first_rev", "encrypt_catalog_rev"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (!bd_setting_get(cat, keys[i], v, sizeof(v)) || atoll(v) <= mine) continue;
        snprintf(v, sizeof(v), "%lld", (long long)(revision + 1));
        bd_setting_set(cat, keys[i], v);
    }
    bd_catalog_mark_changed(cat);
    return 0;
}

int bd_catalog_unsaved(bd_catalog *cat)
{
    if (!cat || !cat->db) return 0;
    bd_stat_t st;
    return cat->changes != cat->saved_changes || bd_stat(cat->path, &st) != 0;
}

void bd_catalog_mark_changed(bd_catalog *cat)
{
    if (cat) cat->changes++;
}

void bd_catalog_defer_bookkeeping(bd_catalog *cat, int on)
{
    if (cat) cat->defer_bookkeeping = on != 0;
}

bd_status bd_catalog_save_all(bd_catalog *cat)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    if (cat->quiet_changes != cat->quiet_saved && !bd_catalog_unsaved(cat)) bd_catalog_mark_changed(cat);
    return bd_catalog_save(cat);
}

/* Every save is a new revision, so copies of the catalog on the drives
 * can be told apart and the newest found. A save with nothing to save does
 * nothing: no new revision, no rewrite of the file. */
bd_status bd_catalog_save(bd_catalog *cat)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    /* Jobs that ended before this save leave the marker of jobs running
     * once it is done (jobcut.c). */
    size_t ended = bd_jobs_ended(cat);
    if (!bd_catalog_unsaved(cat)) {
        bd_jobs_saved(cat, ended);
        return BD_OK;
    }
    bd_media_record_catalog_copies(cat);
    bd_media_seen_saving(cat); /* the drives plugged in are seen as it is saved */
    char v[32];
    snprintf(v, sizeof(v), "%lld", (long long)(bd_catalog_revision(cat) + 1));
    if (meta_set(cat, "revision", v) != 0) return bd_fail_db(cat, "count the save");
    /* Which save this is and when: two copies of one database used
     * separately reach the same revision with different ids. Older
     * BRODALFs leave both as they are. */
    char id[37], when[32];
    bd_uuid_v4(id);
    snprintf(when, sizeof(when), "%lld", (long long)bd_now_ms());
    if (meta_set(cat, "save_id", id) != 0 || meta_set(cat, "saved_ms", when) != 0) return bd_fail_db(cat, "count the save");
    /* ... and kept among its own saves (save_ids), the oldest forgotten. */
    sqlite3_stmt *h;
    if (sqlite3_prepare_v2(cat->db, "INSERT OR IGNORE INTO save_ids(save_id, revision, saved_ms) VALUES(?,?,?)", -1, &h, NULL) !=
        SQLITE_OK)
        return bd_fail_db(cat, "count the save");
    sqlite3_bind_text(h, 1, id, -1, SQLITE_STATIC);
    sqlite3_bind_int64(h, 2, atoll(v));
    sqlite3_bind_int64(h, 3, atoll(when));
    int hrc = sqlite3_step(h);
    sqlite3_finalize(h);
    if (hrc != SQLITE_DONE ||
        bd_exec(cat, "DELETE FROM save_ids WHERE rowid <= (SELECT MAX(rowid) FROM save_ids) - " BD_STR(SAVE_HISTORY)) != 0)
        return bd_fail_db(cat, "count the save");
    /* What the snapshot will hold: a change made from here on (another
     * thread) keeps the catalog unsaved. */
    int64_t at = cat->changes, quiet_at = cat->quiet_changes;
    bd_status s = bd_catalog_save_to(cat, cat->path, bd_catalog_file_encrypted(cat));
    if (s == BD_OK) {
        cat->saved_changes = at;
        cat->failure_noted = 0;
        cat->quiet_saved = quiet_at;
        bd_jobs_saved(cat, ended);
    } else if (say_disk_gone(cat)) {
        s = BD_ERR_IO; /* not BD_ERR_NOT_CONFIRMED: nothing says the file holds it */
    }
    return s;
}

const char *bd_save_failed_words(bd_status s)
{
    return s == BD_ERR_NOT_CONFIRMED ? "the disk did not confirm the catalog's save" : "the catalog could not be saved";
}

void bd_catalog_noted(bd_catalog *cat, int64_t before)
{
    int saved = before == cat->saved_changes || (cat->noted_at && before == cat->noted_at);
    cat->noted_at = saved ? cat->changes : 0;
}

bd_status bd_catalog_save_changes(bd_catalog *cat)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    bd_media_record_catalog_copies(cat);
    bd_stat_t st;
    if (cat->noted_at && cat->changes == cat->noted_at && !cat->failure_noted && bd_stat(cat->path, &st) == 0) return BD_OK;
    return bd_catalog_save(cat);
}

bd_status bd_catalog_create(const char *path, bd_catalog **out)
{
    *out = NULL;
    bd_stat_t st;
    g_open_error[0] = '\0';
    g_open_damaged = 0;
    if (bd_stat(path, &st) == 0) {
        snprintf(g_open_error, sizeof(g_open_error), "%s already exists", path);
        return BD_ERR_EXISTS;
    }
    /* The whole last save of a database there, cut short before it got its
     * name (bd_catalog_open finishes it): a new one would save over it. */
    char *saving = bd_sprintf("%s.saving", path);
    if (!saving) return BD_ERR_NOMEM;
    int left = bd_stat(saving, &st) == 0;
    free(saving);
    if (left) {
        snprintf(g_open_error, sizeof(g_open_error),
                 "a save of a database at %s was cut short and left %s.saving: open %s to finish it, or move that "
                 "file away to make a new database there",
                 path, path, path);
        return BD_ERR_EXISTS;
    }
    bd_catalog *cat = catalog_alloc(path);
    if (!cat) return BD_ERR_NOMEM;
    bd_status s = take_lock(cat, 0);
    if (s != BD_OK) return fail_open(cat, s, 0);
    /* Looked for again with the lock held: another BRODALF may have made
     * one there since. */
    if (bd_stat(path, &st) == 0) return fail_open(cat, bd_fail(cat, BD_ERR_EXISTS, "%s already exists", path), 1);
    bd_remove(cat->work_path);
    s = open_db(cat, NULL, 0, 0);
    if (s == BD_OK) {
        char buf[32];
        bd_uuid_v4(cat->uuid);
        snprintf(buf, sizeof(buf), "%d", BD_SCHEMA_PLAIN);
        char created[32];
        snprintf(created, sizeof(created), "%lld", (long long)bd_now_ms());
        if (meta_set(cat, "catalog_uuid", cat->uuid) != 0 || meta_set(cat, "schema_version", buf) != 0 ||
            meta_set(cat, "created_ms", created) != 0 || meta_set(cat, "versions_ordered", "1") != 0)
            s = bd_fail_db(cat, "cannot initialise catalog");
    }
    if (s == BD_OK) s = bd_catalog_save(cat);
    if (s == BD_ERR_NOT_CONFIRMED) s = bd_catalog_save(cat); /* once more, to make it last */
    if (s != BD_OK) {
        bd_remove(path);
        return fail_open(cat, s, 1);
    }
    *out = cat;
    return BD_OK;
}

bd_status bd_catalog_remove_empty(const char *path)
{
    bd_catalog *cat = NULL;
    bd_status s = bd_catalog_open(path, &cat);
    if (s != BD_OK) return s;
    sqlite3_stmt *q = NULL;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT (SELECT COUNT(*) FROM sources)+(SELECT COUNT(*) FROM media)", -1, &q, NULL) ==
            SQLITE_OK &&
        sqlite3_step(q) == SQLITE_ROW)
        n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    /* Removed before the lock goes, so not one another BRODALF put
     * something in meanwhile. */
    s = n != 0 ? BD_ERR_INVALID : bd_remove(path) == 0 ? BD_OK : BD_ERR_IO;
    bd_catalog_close(cat);
    return s;
}

/* The catalog file at path to read its header, or, when it is not there,
 * the whole save of it a power cut or a crash cut short before it got its
 * name, which opening finishes. NULL if neither. */
static FILE *open_header(const char *path)
{
    FILE *in = bd_fopen_own(path);
    bd_stat_t st;
    if (in || bd_stat(path, &st) == 0) return in;
    char *saving = bd_sprintf("%s.saving", path);
    if (saving) in = bd_fopen_own(saving);
    free(saving);
    return in;
}

int bd_catalog_file_needs_passphrase(const char *path)
{
    FILE *in = open_header(path);
    if (!in) return 0;
    unsigned char header[16];
    int enc = fread(header, 1, sizeof(header), in) == sizeof(header) && memcmp(header, BD_MAGIC, 8) == 0 &&
              (get_u32(header + 12) & 1u);
    fclose(in);
    return enc;
}

int bd_catalog_file_has_recovery_key(const char *path)
{
    FILE *in = open_header(path);
    if (!in) return 0;
    unsigned char header[16];
    int has = fread(header, 1, sizeof(header), in) == sizeof(header) && memcmp(header, BD_MAGIC, 8) == 0 &&
              (get_u32(header + 12) & 3u) == 3u;
    fclose(in);
    return has;
}

bd_status bd_catalog_open(const char *path, bd_catalog **out)
{
    return bd_catalog_open_with(path, NULL, out);
}

/* secret is the passphrase, or the recovery key when recovery is set. */
/* Record the schema this catalog needs: 9 once a drive hides names,
 * else 8, so 0.8.0 can still open it. */
int bd_catalog_note_schema(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int hidden = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM media WHERE hide_names<>0 LIMIT 1", -1, &q, NULL) != SQLITE_OK) return -1;
    hidden = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return meta_set(cat, "schema_version", hidden ? BD_STR(BD_SCHEMA_VERSION) : BD_STR(BD_SCHEMA_PLAIN));
}

/* 1 if the file is named as a catalog is: it ends in .brodalf (letter
 * case ignored). */
static int named_as_catalog(const char *path)
{
    size_t n = strlen(path);
    const char *ext = ".brodalf";
    if (n < 8) return 0;
    for (size_t i = 0; i < 8; i++) {
        char c = path[n - 8 + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != ext[i]) return 0;
    }
    return 1;
}

/* Open the catalog from in, the file name: the catalog file itself, or a
 * save of it cut short, "<catalog file>.saving", to be checked through
 * before it is given the catalog's name (finish_saving). Closes in. */
static bd_status open_file(bd_catalog *cat, const char *name, FILE *in, const char *secret, int recovery)
{
    bd_status s;
    unsigned char header[16];
    size_t got = fread(header, 1, sizeof(header), in);
    if (got != sizeof(header) || memcmp(header, BD_MAGIC, 8) != 0) {
        /* Damaged rather than some other file: it could not be read, it
         * is empty, it starts as a catalog does, or it is named as one. */
        int unread = ferror(in), starts = memcmp(header, BD_MAGIC, got < 8 ? got : 8) == 0;
        fclose(in);
        if (unread) {
            cat->damaged = 1;
            return bd_fail(cat, BD_ERR_IO, "cannot read %s", name);
        }
        if (got == 0) {
            cat->damaged = 1;
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: it is empty", name);
        }
        if (starts) {
            cat->damaged = 1;
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: it ends early, as a file cut short does", name);
        }
        if (named_as_catalog(cat->path)) {
            cat->damaged = 1;
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: it does not start as a BRODALF catalog does", name);
        }
        return bd_fail(cat, BD_ERR_FORMAT, "%s is not a BRODALF catalog", name);
    }
    uint32_t version = get_u32(header + 8), flags = get_u32(header + 12);
    if (version > BD_FORMAT_VERSION || (flags & ~3u) || flags == 2u) {
        fclose(in);
        return bd_fail(cat, BD_ERR_FORMAT, "%s uses a newer format this build cannot read", name);
    }
    /* An encrypted catalog is unpacked into memory, so it has no working
     * copy for the marker to stand for: the marker goes at once, before
     * the key is worked out (which takes a moment). */
    int in_memory = (flags & 1u) && !bd_test_work_on_disk;
    if (in_memory) remove_work_files(cat);
    bd_source src = {in, NULL};
    uint8_t key[32];
    if (flags & 1u) {
        uint8_t block[BD_KEY_BLOCK], rblock[BD_KEY_BLOCK];
        if (fread(block, 1, sizeof(block), in) != sizeof(block) ||
            ((flags & 2u) && fread(rblock, 1, sizeof(rblock), in) != sizeof(rblock))) {
            fclose(in);
            cat->damaged = 1;
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", name);
        }
        if (!secret) {
            fclose(in);
            return bd_fail(cat, BD_ERR_PASSPHRASE, "%s is encrypted; enter its passphrase", cat->path);
        }
        if (recovery && !(flags & 2u)) {
            fclose(in);
            return bd_fail(cat, BD_ERR_PASSPHRASE, "%s has no recovery key", cat->path);
        }
        int rc = recovery ? bd_unwrap_recovery_block(secret, rblock, key) : bd_unwrap_key_block(secret, block, key);
        if (rc != 0) {
            fclose(in);
            if (rc == -1) return bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
            if (rc == -2) {
                cat->damaged = 1;
                return bd_fail(cat, BD_ERR_FORMAT, "%s: " BD_KEY_BLOCK_BAD, name);
            }
            return bd_fail(cat, BD_ERR_PASSPHRASE, "wrong %s for %s", recovery ? "recovery key" : "passphrase", cat->path);
        }
        src.opener = bd_open_begin(in, key);
        if (!src.opener) {
            bd_wipe(key, sizeof(key));
            fclose(in);
            cat->damaged = 1;
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", name);
        }
        bd_catalog_set_key(cat, key);
        bd_wipe(key, sizeof(key));
    }
    bd_image image = {NULL, 0, 0};
    /* A temp folder with no room for the working copy (and the snapshot a
     * save makes beside it): the database is kept in memory instead, so
     * every command still runs (critique 0.23.0, U207). */
    if (!in_memory && !bd_test_work_on_disk && !temp_has_room(cat, in)) in_memory = 1;
    if (in_memory) bd_no_crash_dumps_of_memory();
    s = decompress_to(cat, &src, name, in_memory ? NULL : cat->work_path, in_memory ? &image : NULL);
    if (s != BD_OK && !in_memory && !(flags & 1u) && cat->fail_errno && !bd_test_work_on_disk &&
        fseek(in, (long)sizeof(header), SEEK_SET) == 0) {
        /* It filled or refused the temp folder after all: in memory. */
        remove_work_files(cat);
        in_memory = 1;
        temp_note(cat);
        bd_no_crash_dumps_of_memory();
        s = decompress_to(cat, &src, name, NULL, &image);
    }
    bd_open_end(src.opener);
    fclose(in);
    if (s == BD_OK) s = open_db(cat, image.buf, image.len, image.cap);
    if (s == BD_OK && !meta_get(cat, "catalog_uuid", cat->uuid, sizeof(cat->uuid))) {
        cat->damaged = 1;
        s = bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: it has no catalog id", name);
    }
    if (s == BD_OK) {
        char v[32] = "", now[32] = "";
        if (meta_get(cat, "schema_version", v, sizeof(v)) && atoi(v) > BD_SCHEMA_VERSION)
            s = bd_fail(cat, BD_ERR_FORMAT, "%s was made by a newer BRODALF", name);
        else if (bd_catalog_note_schema(cat) != 0)
            s = bd_fail_db(cat, "cannot upgrade catalog");
        else if (!meta_get(cat, "schema_version", now, sizeof(now)) || strcmp(now, v) != 0)
            cat->open_upgraded = 1;
    }
    /* A plain file whose next save is to be encrypted: in memory from now
     * on (not made by BRODALF, which encrypts the file as it saves this). */
    if (s == BD_OK && !cat->in_memory && bd_catalog_file_encrypted(cat)) s = bd_catalog_keep_in_memory(cat);
    if (s == BD_ERR_DB && db_damaged(cat)) cat->damaged = 1;
    return s;
}

/* The catalog file is not there, its save "<path>.saving" is (opened from
 * it): on a drive where replacing a file is not one step (FAT, exFAT,
 * where Windows removes the old file and then renames the new one), a
 * power cut or a crash between the two leaves just that. The save is
 * whole if every byte of it unpacked and checked (open_file) and SQLite's
 * own check finds the database sound: then it takes path's name, never
 * over a file. Anything else and it is left as it is. */
static bd_status finish_saving(bd_catalog *cat, const char *path, const char *saving, bd_status s)
{
    if (s == BD_OK && bd_catalog_check_sound(cat) != BD_OK) s = BD_ERR_FORMAT;
    if (s == BD_OK) {
        int rc = bd_rename_noreplace(saving, path);
        if (rc == -1)
            return bd_fail(cat, BD_ERR_IO, "cannot give %s, a save of %s that a power cut or a crash cut short, its name back",
                           saving, path);
        cat->open_note = "The last save of this database was cut short by a power cut or a crash. The whole save was "
                         "there, so BRODALF checked it and finished it: nothing was lost.";
        /* It has its name, but the disk did not confirm that lasts: the
         * next save writes the file again. */
        if (rc == -2) cat->open_upgraded = 1;
        return BD_OK;
    }
    /* Not knowing the key is no reason to doubt the save; nor is a
     * passphrase that is wrong or memory that ran out. */
    if (s == BD_ERR_PASSPHRASE || s == BD_ERR_NOMEM) return s;
    char why[sizeof(cat->err)];
    snprintf(why, sizeof(why), "%s", cat->err);
    cat->damaged = 0;
    return bd_fail(cat, BD_ERR_NOT_FOUND,
                   "cannot open %s: it is not there. A save of it was cut short, by a power cut or a crash, and what that "
                   "save left, %s, is not whole (%s), so it was left as it is. Recover the database from a copy on a "
                   "backup drive.",
                   path, saving, why);
}

/* The file a link at path leads to, when path is one (malloc'd), else
 * NULL. A link that leads to the same name in the same folder (on Windows
 * a cloud file is a reparse point too) is no other name. */
static char *link_followed(const char *path)
{
    bd_stat_t st;
    if (bd_stat(path, &st) != 0 || !st.is_link) return NULL;
    char *real = bd_link_target(path, NULL);
    if (!real) return NULL;
    const char *a = strrchr(path, '/'), *b = strrchr(real, '/');
#ifdef _WIN32
    const char *a2 = strrchr(path, '\\'), *b2 = strrchr(real, '\\');
    if (a2 > a) a = a2;
    if (b2 > b) b = b2;
#endif
    const char *an = a ? a + 1 : path, *bn = b ? b + 1 : real;
    char *da = a ? bd_sprintf("%.*s", (int)(a - path), path) : bd_strdup(".");
    char *db = b ? bd_sprintf("%.*s", (int)(b - real), real) : bd_strdup(".");
#ifdef _WIN32
    int same_name = _stricmp(an, bn) == 0;
#else
    int same_name = strcmp(an, bn) == 0;
#endif
    int same = da && db && same_name && bd_same_folder(da[0] ? da : "/", db[0] ? db : "/") == 1;
    free(da);
    free(db);
    if (same) {
        free(real);
        return NULL;
    }
    return real;
}

static bd_status open_with_secret_at(const char *path, const char *secret, int recovery, bd_catalog **out);

/* On Linux and macOS a file is given its name, never over another, by a
 * second name (link) and then the first one removed: a power cut or a
 * crash between the two leaves the database with BRODALF's own save or
 * recovery file as its second name. That name, and only that, is removed
 * here; the database keeps its own. */
static void drop_own_second_names(const char *at)
{
    static const char *const ends[] = {".saving", ".recovering", ".recovering" BD_TMP_MARKER};
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]) + 9; i++) {
        char *name = i < 3 ? bd_sprintf("%s%s", at, ends[i]) : bd_sprintf("%s.recovering.%d" BD_TMP_MARKER, at, (int)(i - 2));
        if (!name) return;
        if (bd_same_file(at, name) == 1) bd_remove(name);
        free(name);
    }
}

/* A database reached by a link is opened where the link leads, so its
 * lock, its marker of jobs and its saves are the real file's: the link
 * stays a link, and a command by another name finds it in use. One with a
 * second name (a hard link) is not opened: a save writes a new file, and
 * the two names would part (full pass 0.23.0, U102). */
static bd_status open_with_secret(const char *path, const char *secret, int recovery, bd_catalog **out)
{
    *out = NULL;
    g_open_error[0] = '\0';
    g_open_damaged = 0;
    g_open_errno = 0;
    char *real = link_followed(path);
    const char *at = real ? real : path;
    if (bd_file_names(at) > 1) drop_own_second_names(at);
    if (bd_file_names(at) > 1) {
        snprintf(g_open_error, sizeof(g_open_error),
                 "%s has a second name (a hard link): a save would give each name a database of its own. Copy it to a "
                 "file of its own and open that one; nothing was changed",
                 path);
        free(real);
        return BD_ERR_INVALID;
    }
    bd_status s = open_with_secret_at(at, secret, recovery, out);
    free(real);
    return s;
}

static bd_status open_with_secret_at(const char *path, const char *secret, int recovery, bd_catalog **out)
{
    *out = NULL;
    g_open_error[0] = '\0';
    g_open_damaged = 0;
    bd_catalog *cat = catalog_alloc(path);
    if (!cat) return BD_ERR_NOMEM;
    bd_stat_t st;
    char *saving = bd_sprintf("%s.saving", path);
    if (!saving) return fail_open(cat, BD_ERR_NOMEM, 0);
    /* Nothing there, neither the file nor a save of it: no lock file is
     * left beside a name that has none. Only looked at, not opened: what is
     * read below is opened once the lock is held, or another BRODALF could
     * save between the two, and its changes would be lost with the next
     * save of this one, which read the file as it was before. */
    if (bd_stat(path, &st) != 0 && (bd_stat(saving, &st) != 0 || !st.is_file)) {
        free(saving);
        return fail_open(cat, bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path), 0);
    }
    bd_status s = take_lock(cat, 1);
    if (s != BD_OK) {
        free(saving);
        return fail_open(cat, s, 0);
    }
    FILE *in = bd_fopen_own(path);
    if (in || bd_stat(path, &st) == 0) {
        free(saving);
        saving = NULL;
    } else {
        /* Not there: the whole save of it that did not get its name. */
        in = bd_fopen_own(saving);
    }
    if (!in) {
        free(saving);
        return fail_open(cat, bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path), 1);
    }
    s = open_file(cat, saving ? saving : path, in, secret, recovery);
    if (saving) s = finish_saving(cat, path, saving, s);
    free(saving);
    if (s != BD_OK) return fail_open(cat, s, 1);
    /* The file holds what is open now, unless opening changed something. */
    if (!cat->open_upgraded) cat->saved_changes = cat->changes;
    /* With the lock held, no other BRODALF runs a job on it: a marker of
     * jobs running left beside it names jobs cut short. */
    bd_jobs_read(cat);
    bd_media_note_cut_copies(cat);
    *out = cat;
    return BD_OK;
}

bd_status bd_catalog_open_with(const char *path, const char *passphrase, bd_catalog **out)
{
    return open_with_secret(path, passphrase, 0, out);
}

bd_status bd_catalog_open_with_recovery(const char *path, const char *recovery_key, bd_catalog **out)
{
    return open_with_secret(path, recovery_key ? recovery_key : "", 1, out);
}

void bd_catalog_close(bd_catalog *cat)
{
    catalog_free(cat, 1);
}

const char *bd_catalog_error(const bd_catalog *cat)
{
    return cat ? cat->err : "no catalog";
}

const char *bd_catalog_uuid(const bd_catalog *cat)
{
    return cat->uuid;
}

/* ---- Options ------------------------------------------------------------ */

static const struct { const char *name; int def, min, max; } OPTIONS[] = {
    {"check_days", 180, 0, 3650},
    {"verify_days", 30, 0, 3650},
    {"reserve_mb", 512, 0, 1048576},
    {"low_priority", 1, 0, 1},
    {"parallel_copies", 0, 0, 1},
};

static int option_index(const char *name)
{
    for (size_t i = 0; name && i < sizeof(OPTIONS) / sizeof(OPTIONS[0]); i++)
        if (strcmp(OPTIONS[i].name, name) == 0) return (int)i;
    return -1;
}

int bd_option_get(bd_catalog *cat, const char *name)
{
    int i = option_index(name);
    if (i < 0) return -1;
    char key[64], v[32];
    snprintf(key, sizeof(key), "option.%s", name);
    if (!bd_setting_get(cat, key, v, sizeof(v))) return OPTIONS[i].def;
    int n = atoi(v);
    return n < OPTIONS[i].min || n > OPTIONS[i].max ? OPTIONS[i].def : n;
}

bd_status bd_option_set(bd_catalog *cat, const char *name, int value)
{
    int i = option_index(name);
    if (i < 0) return bd_fail(cat, BD_ERR_INVALID, "there is no option called %s", name ? name : "");
    if (value < OPTIONS[i].min || value > OPTIONS[i].max)
        return bd_fail(cat, BD_ERR_INVALID, "%s must be between %d and %d", name, OPTIONS[i].min, OPTIONS[i].max);
    char key[64], v[32];
    snprintf(key, sizeof(key), "option.%s", name);
    snprintf(v, sizeof(v), "%d", value);
    return bd_setting_set(cat, key, v) == 0 ? BD_OK : bd_fail_db(cat, "save the option");
}

/* ---- Recovering a lost catalog ---------------------------------------------- */

bd_status bd_catalog_copy_readable(bd_catalog *cat, const char *path)
{
    FILE *in = bd_fopen_own(path);
    if (!in) return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path);
    unsigned char header[16];
    if (fread(header, 1, sizeof(header), in) != sizeof(header) || memcmp(header, BD_MAGIC, 8) != 0) {
        fclose(in);
        return bd_fail(cat, BD_ERR_FORMAT, "%s is not a BRODALF catalog", path);
    }
    uint32_t version = get_u32(header + 8), flags = get_u32(header + 12);
    if (version > BD_FORMAT_VERSION || (flags & ~3u) || flags == 2u) {
        fclose(in);
        return bd_fail(cat, BD_ERR_FORMAT, "%s uses a newer format", path);
    }
    bd_source src = {in, NULL};
    if (flags & 1u) {
        uint8_t block[BD_KEY_BLOCK];
        if (!cat->have_key) {
            fclose(in);
            return bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to read the encrypted copy %s", path);
        }
        if (fread(block, 1, sizeof(block), in) != sizeof(block) || ((flags & 2u) && fread(block, 1, sizeof(block), in) != sizeof(block)) ||
            !(src.opener = bd_open_begin(in, cat->key))) {
            fclose(in);
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", path);
        }
    }
    /* Every byte is read and unpacked, which checks its checksum (and, when
     * it is encrypted, that nothing in it was changed). */
    bd_status s = decompress_to(cat, &src, path, NULL, NULL);
    bd_open_end(src.opener);
    fclose(in);
    if (s == BD_ERR_FORMAT) return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", path);
    if (s != BD_OK) return bd_fail(cat, s, "cannot read %s", path);
    return BD_OK;
}

int bd_catalog_save_id(bd_catalog *cat, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    return cat && cat->db && meta_get(cat, "save_id", out, cap);
}

int64_t bd_catalog_saved_ms(bd_catalog *cat)
{
    char v[32];
    return cat && cat->db && meta_get(cat, "saved_ms", v, sizeof(v)) ? atoll(v) : 0;
}

/* The catalog copy at path, unpacked into memory and opened there, read
 * only, apart from the open database (read with its key). */
static bd_status copy_image_open(bd_catalog *cat, const char *path, sqlite3 **dbp, bd_image *image)
{
    *dbp = NULL;
    FILE *in = bd_fopen_own(path);
    if (!in) return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path);
    unsigned char header[16];
    if (fread(header, 1, sizeof(header), in) != sizeof(header) || memcmp(header, BD_MAGIC, 8) != 0) {
        fclose(in);
        return bd_fail(cat, BD_ERR_FORMAT, "%s is not a BRODALF catalog", path);
    }
    uint32_t version = get_u32(header + 8), flags = get_u32(header + 12);
    if (version > BD_FORMAT_VERSION || (flags & ~3u) || flags == 2u) {
        fclose(in);
        return bd_fail(cat, BD_ERR_FORMAT, "%s uses a newer format", path);
    }
    bd_source src = {in, NULL};
    if (flags & 1u) {
        uint8_t block[BD_KEY_BLOCK];
        if (!cat->have_key) {
            fclose(in);
            return bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to read the encrypted copy %s", path);
        }
        if (fread(block, 1, sizeof(block), in) != sizeof(block) || ((flags & 2u) && fread(block, 1, sizeof(block), in) != sizeof(block)) ||
            !(src.opener = bd_open_begin(in, cat->key))) {
            fclose(in);
            return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", path);
        }
    }
    image->buf = NULL;
    image->len = image->cap = 0;
    bd_status s = decompress_to(cat, &src, path, NULL, image);
    bd_open_end(src.opener);
    fclose(in);
    if (s != BD_OK) return s == BD_ERR_FORMAT ? bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", path) : s;
    image_not_wal(image->buf, image->len);
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK ||
        sqlite3_deserialize(db, "main", image->buf, image->len, image->cap, SQLITE_DESERIALIZE_READONLY) != SQLITE_OK) {
        sqlite3_close(db);
        image_free(image);
        return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged", path);
    }
    *dbp = db;
    return BD_OK;
}

static int copy_meta_get(sqlite3 *db, const char *key, char *out, size_t cap)
{
    sqlite3_stmt *q = NULL;
    int found = 0;
    if (cap) out[0] = '\0';
    if (sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) {
            snprintf(out, cap, "%s", sqlite3_column_text(q, 0) ? (const char *)sqlite3_column_text(q, 0) : "");
            found = 1;
        }
    }
    sqlite3_finalize(q);
    return found;
}

bd_status bd_catalog_copy_meta(bd_catalog *cat, const char *path, const char *key, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    sqlite3 *db;
    bd_image image;
    bd_status s = copy_image_open(cat, path, &db, &image);
    if (s != BD_OK) return s;
    int found = copy_meta_get(db, key, out, cap);
    sqlite3_close(db);
    image_free(&image);
    return found ? BD_OK : BD_ERR_NOT_FOUND;
}

bd_status bd_catalog_copy_saved_time(const char *path, int64_t *saved_ms)
{
    *saved_ms = 0;
    bd_catalog *tmp = calloc(1, sizeof(*tmp)); /* no key: an encrypted copy is not read */
    if (!tmp) return BD_ERR_NOMEM;
    sqlite3 *db;
    bd_image image;
    bd_status s = copy_image_open(tmp, path, &db, &image);
    if (s == BD_OK) {
        char v[32];
        *saved_ms = copy_meta_get(db, "saved_ms", v, sizeof(v)) ? atoll(v) : 0;
        if (*saved_ms <= 0) s = BD_ERR_FORMAT;
        sqlite3_close(db);
        image_free(&image);
    }
    free(tmp);
    return s;
}

bd_status bd_catalog_copy_about(const char *path, char *roots, size_t cap, int *nroots, int64_t *files)
{
    if (cap) roots[0] = '\0';
    if (nroots) *nroots = 0;
    if (files) *files = 0;
    bd_catalog *tmp = calloc(1, sizeof(*tmp)); /* no key: an encrypted copy is not read */
    if (!tmp) return BD_ERR_NOMEM;
    sqlite3 *db;
    bd_image image;
    bd_status s = copy_image_open(tmp, path, &db, &image);
    free(tmp);
    if (s != BD_OK) return s;
    sqlite3_stmt *q = NULL;
    size_t len = 0;
    int n = 0;
    if (sqlite3_prepare_v2(db, "SELECT name FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK) s = BD_ERR_FORMAT;
    int rc = SQLITE_DONE;
    while (s == BD_OK && (rc = sqlite3_step(q)) == SQLITE_ROW) {
        const char *name = sqlite3_column_text(q, 0) ? (const char *)sqlite3_column_text(q, 0) : "";
        if (n < 4 && len < cap) {
            int k = snprintf(roots + len, cap - len, "%s%s", n ? ", " : "", name);
            if (k > 0) len += (size_t)k;
        } else if (n == 4 && len < cap) {
            snprintf(roots + len, cap - len, ", ...");
        }
        n++;
    }
    if (rc != SQLITE_DONE) s = BD_ERR_FORMAT;
    sqlite3_finalize(q);
    if (nroots) *nroots = n;
    if (s == BD_OK && files && sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) *files = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    sqlite3_close(db);
    image_free(&image);
    return s;
}

/* bd_catalog_copy_line for a copy open as db. */
static int copy_db_line(bd_catalog *cat, sqlite3 *db, int64_t *revision, int64_t *saved_ms)
{
    char theirs[64], v[32], mine[64];
    int line = -1;
    int64_t rev = copy_meta_get(db, "revision", v, sizeof(v)) ? atoll(v) : 0;
    if (revision) *revision = rev;
    if (saved_ms) *saved_ms = copy_meta_get(db, "saved_ms", v, sizeof(v)) ? atoll(v) : 0;
    if (copy_meta_get(db, "save_id", theirs, sizeof(theirs)) && theirs[0]) {
        int have_mine = bd_catalog_save_id(cat, mine, sizeof(mine)) && mine[0];
        int own = have_mine && strcmp(mine, theirs) == 0 ? 1 : bd_catalog_own_save(cat, theirs, rev);
        if (own == 1) {
            line = 1;
        } else if (have_mine) {
            /* Saved after the open one, from it: the open one's save is
             * among the copy's own (and when the copy remembers saves back
             * to the open one's revision, a save not there is another
             * line's). */
            sqlite3_stmt *q = NULL;
            if (sqlite3_prepare_v2(db, "SELECT EXISTS(SELECT 1 FROM save_ids WHERE save_id=?1), (SELECT MIN(revision) FROM save_ids)",
                                   -1, &q, NULL) == SQLITE_OK) {
                sqlite3_bind_text(q, 1, mine, -1, SQLITE_STATIC);
                if (sqlite3_step(q) == SQLITE_ROW) {
                    if (sqlite3_column_int(q, 0)) line = 2;
                    else if (own == 0) line = 0;
                    else if (sqlite3_column_type(q, 1) != SQLITE_NULL &&
                             bd_catalog_revision(cat) >= sqlite3_column_int64(q, 1))
                        line = 0;
                }
            }
            sqlite3_finalize(q);
        }
    }
    return line;
}

int bd_catalog_copy_line(bd_catalog *cat, const char *path, int64_t *revision, int64_t *saved_ms)
{
    if (revision) *revision = 0;
    if (saved_ms) *saved_ms = 0;
    if (!cat || !cat->db) return -1;
    char keep[sizeof(cat->err)];
    memcpy(keep, cat->err, sizeof(keep)); /* a copy that cannot be read is no error of the caller's */
    sqlite3 *db;
    bd_image image;
    bd_status s = copy_image_open(cat, path, &db, &image);
    memcpy(cat->err, keep, sizeof(keep));
    if (s != BD_OK) return s == BD_ERR_PASSPHRASE ? -2 : -1;
    int line = copy_db_line(cat, db, revision, saved_ms);
    sqlite3_close(db);
    image_free(&image);
    return line;
}

/* ---- Which copy to recover from ---------------------------------------- */

/* Which copy of the database a recovery takes: not the one with the
 * highest revision but the newest of the line of the database saved last.
 * A database recovered from an older copy and used on counts its saves on
 * from there, so its copies can stay below those of the line it left, in
 * the same folder of the same drive as on another (critique 0.26.0, 4).
 * The copies' names and file times say which are worth reading; what a
 * copy says inside decides. */

#define PICK_KEYS 8
/* A copy whose file is dated this much before the newest one's save is
 * taken to be saved before it: file times are off by whole hours on some
 * drives (FAT keeps the PC's local time). */
#define PICK_SLACK_MS ((int64_t)26 * 3600 * 1000)

typedef struct {
    int enc;       /* 1 encrypted, 0 plain, -1 cannot be read */
    int block;     /* which of the different wrapped keys; -1 none (no recovery key) */
    int folder;    /* its folder: the index of the first copy listed in it */
    int head;      /* the highest number in its folder, of those that open */
} pick_copy;

typedef struct {
    bd_copy_try *c;
    pick_copy *p;
    int *order;                 /* highest revision first */
    int n;
    uint8_t keys[PICK_KEYS][32]; /* the keys the secret opened */
    int nkeys;
    bd_catalog *reader;         /* holds the key a copy is read with */
    bd_catalog *base;           /* the copy the others are held against */
} pick_ctx;

static size_t path_folder_len(const char *path)
{
    size_t n = strlen(path);
    while (n > 0 && path[n - 1] != '/' && path[n - 1] != '\\') n--;
    return n;
}

/* The copy's header: encrypted or not, and the key wrapped by the
 * passphrase (or the recovery key) of its time. */
static int pick_header(const char *path, int recovery, uint8_t block[BD_KEY_BLOCK], int *has_block)
{
    *has_block = 0;
    FILE *in = bd_fopen_own(path);
    if (!in) return -1;
    unsigned char header[16];
    int enc = -1;
    if (fread(header, 1, sizeof(header), in) == sizeof(header) && memcmp(header, BD_MAGIC, 8) == 0) {
        uint32_t flags = get_u32(header + 12);
        enc = (flags & 1u) != 0;
        if (enc && fread(block, 1, BD_KEY_BLOCK, in) == BD_KEY_BLOCK) {
            if (!recovery) *has_block = 1;
            else if (flags & 2u) *has_block = fread(block, 1, BD_KEY_BLOCK, in) == BD_KEY_BLOCK;
        }
    }
    fclose(in);
    return enc;
}

/* The copy opened in memory, with whichever key opens it. */
static bd_status pick_open(pick_ctx *x, int i, sqlite3 **db, bd_image *image)
{
    bd_status s = BD_ERR_PASSPHRASE;
    *db = NULL;
    if (x->p[i].enc != 1) return copy_image_open(x->reader, x->c[i].path, db, image);
    for (int k = 0; k < x->nkeys; k++) {
        bd_catalog_set_key(x->reader, x->keys[k]);
        s = copy_image_open(x->reader, x->c[i].path, db, image);
        if (s != BD_ERR_FORMAT) break;
    }
    return s;
}

static void pick_bad(pick_ctx *x, int i)
{
    x->c[i].bad = 1;
    snprintf(x->c[i].why, sizeof(x->c[i].why), "%.*s", (int)sizeof(x->c[i].why) - 1, x->reader->err);
}

/* The newest copy in each folder that is not known to be damaged. */
static void pick_heads(pick_ctx *x)
{
    for (int i = 0; i < x->n; i++) x->p[i].head = 0;
    for (int o = 0; o < x->n; o++) {
        int i = x->order[o], first = 1;
        if (x->c[i].bad) continue;
        for (int q = 0; q < o && first; q++)
            if (x->p[x->order[q]].folder == x->p[i].folder && !x->c[x->order[q]].bad) first = 0;
        x->p[i].head = first;
    }
}

/* How copy i stands to the base: read once for each base. */
static void pick_read(pick_ctx *x, int i)
{
    bd_copy_try *c = &x->c[i];
    if (c->line != -3 || c->bad) return;
    sqlite3 *db;
    bd_image image;
    bd_status s = pick_open(x, i, &db, &image);
    if (s != BD_OK) {
        c->line = s == BD_ERR_PASSPHRASE ? -2 : -1;
        /* One the key given is for, or a plain one: damaged. */
        if (s != BD_ERR_PASSPHRASE && s != BD_ERR_NOMEM && !c->locked) pick_bad(x, i);
        return;
    }
    c->line = copy_db_line(x->base, db, &c->own_revision, &c->saved_ms);
    sqlite3_close(db);
    image_free(&image);
}

/* 1 when the base cannot have written the copy: it made no save of that
 * revision, or its save of it was made at another time than the file says
 * (a file time a little off is of no matter). Only which copies to read. */
static int pick_foreign(bd_catalog *base, const bd_copy_try *c)
{
    sqlite3_stmt *q;
    int foreign = 0;
    if (sqlite3_prepare_v2(base->db,
                           "SELECT (SELECT MIN(revision) FROM save_ids), (SELECT saved_ms FROM save_ids WHERE revision=?1),"
                           " (SELECT MIN(saved_ms) FROM save_ids WHERE revision>?1)",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, c->revision);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_type(q, 0) != SQLITE_NULL && c->revision >= sqlite3_column_int64(q, 0)) {
        if (sqlite3_column_type(q, 1) == SQLITE_NULL) foreign = 1;
        else foreign = c->file_ms + 2500 < sqlite3_column_int64(q, 1) ||
                       (sqlite3_column_type(q, 2) != SQLITE_NULL && c->file_ms > sqlite3_column_int64(q, 2) + 2500);
    }
    sqlite3_finalize(q);
    return foreign;
}

int bd_catalog_copy_foreign(bd_catalog *cat, int64_t revision, int64_t file_ms)
{
    bd_copy_try c;
    memset(&c, 0, sizeof(c));
    c.revision = revision;
    c.file_ms = file_ms;
    return pick_foreign(cat, &c);
}

int bd_catalog_copy_block(const char *path, int recovery, uint8_t block[BD_KEY_BLOCK], int *sealed)
{
    int has = 0, enc = pick_header(path, recovery, block, &has);
    if (sealed) *sealed = enc == 1;
    if (enc != 0) return enc < 0 ? -1 : has;
    bd_catalog *tmp = calloc(1, sizeof(*tmp));
    if (!tmp) return -1;
    bd_image image;
    if (copy_image_open(tmp, path, &tmp->db, &image) != BD_OK) has = -1;
    else {
        has = (recovery ? bd_catalog_recovery_block(tmp, block) : bd_catalog_key_block(tmp, block)) == 0;
        sqlite3_close(tmp->db);
        image_free(&image);
    }
    free(tmp);
    return has;
}

static pick_ctx *g_pick_sorting; /* qsort takes no context; one at a time */

static int pick_order_cmp(const void *a, const void *b)
{
    int i = *(const int *)a, k = *(const int *)b;
    const bd_copy_try *x = &g_pick_sorting->c[i], *y = &g_pick_sorting->c[k];
    if (x->revision != y->revision) return x->revision > y->revision ? -1 : 1;
    if (x->file_ms != y->file_ms) return x->file_ms > y->file_ms ? -1 : 1;
    return i < k ? -1 : 1;
}

int bd_copy_later(const bd_copy_try *c, const bd_copies_pick *pick, int64_t revision, int64_t saved_ms)
{
    if (c->revision == revision) return 0;
    if (pick->switched) return c->file_ms > saved_ms;
    return c->revision > revision || c->file_ms > saved_ms;
}

int bd_copies_later_bad(const bd_copy_try *c, int n, const bd_copies_pick *pick, int64_t revision, int64_t saved_ms, int *count)
{
    int lost = -1, k = 0;
    for (int i = 0; i < n; i++) {
        if (!c[i].bad || !bd_copy_later(&c[i], pick, revision, saved_ms)) continue;
        k++;
        if (lost < 0 || c[i].file_ms > c[lost].file_ms) lost = i;
    }
    if (count) *count = k;
    return lost;
}

bd_status bd_catalog_copies_pick(bd_copy_try *c, int n, const char *secret, int recovery, bd_copies_pick *out)
{
    memset(out, 0, sizeof(*out));
    out->best = out->newer_locked = out->unread = out->plain = -1;
    if (n <= 0) return BD_ERR_NOT_FOUND;
    pick_ctx x;
    memset(&x, 0, sizeof(x));
    x.c = c;
    x.n = n;
    x.p = calloc((size_t)n, sizeof(*x.p));
    x.order = malloc((size_t)n * sizeof(*x.order));
    x.reader = calloc(1, sizeof(*x.reader));
    x.base = calloc(1, sizeof(*x.base));
    uint8_t (*blocks)[BD_KEY_BLOCK] = malloc((size_t)n * BD_KEY_BLOCK);
    signed char *opened = calloc((size_t)n, 1);
    int nblocks = 0, any_open = 0;
    bd_status s = BD_OK;
    bd_image image = {0};
    if (!x.p || !x.order || !x.reader || !x.base || !blocks || !opened) { s = BD_ERR_NOMEM; goto done; }
    for (int i = 0; i < n; i++) {
        x.order[i] = i;
        c[i].locked = 0;
        c[i].line = -3;
        c[i].other_line = 0;
        c[i].saved_ms = c[i].own_revision = 0;
        size_t fl = path_folder_len(c[i].path);
        x.p[i].folder = i;
        for (int k = 0; k < i; k++)
            if (path_folder_len(c[k].path) == fl && strncmp(c[k].path, c[i].path, fl) == 0) { x.p[i].folder = x.p[k].folder; break; }
        uint8_t b[BD_KEY_BLOCK];
        int has = 0;
        x.p[i].block = -1;
        x.p[i].enc = c[i].bad ? -1 : pick_header(c[i].path, recovery, b, &has);
        if (x.p[i].enc != 1) continue;
        out->encrypted++;
        c[i].locked = 1;
        if (!has) continue;
        out->with_secret++;
        for (int k = 0; k < nblocks && x.p[i].block < 0; k++)
            if (memcmp(blocks[k], b, BD_KEY_BLOCK) == 0) x.p[i].block = k;
        if (x.p[i].block < 0) {
            memcpy(blocks[nblocks], b, BD_KEY_BLOCK);
            x.p[i].block = nblocks++;
        }
    }
    g_pick_sorting = &x;
    qsort(x.order, (size_t)n, sizeof(*x.order), pick_order_cmp);
    g_pick_sorting = NULL;
    out->secrets = nblocks;
    /* The secret, tried once on each different key there: a copy keeps the
     * passphrase and recovery key the database had when it was written
     * (critique 0.26.0, 21, 22). */
    for (int o = 0; secret && o < n; o++) {
        int b = x.p[x.order[o]].block;
        if (b < 0 || opened[b]) continue;
        uint8_t key[32];
        int rc = recovery ? bd_unwrap_recovery_block(secret, blocks[b], key) : bd_unwrap_key_block(secret, blocks[b], key);
        if (rc == -1) { s = BD_ERR_NOMEM; goto done; }
        opened[b] = rc == 0 ? 1 : -1;
        if (rc != 0) continue;
        any_open = 1;
        int have = 0;
        for (int k = 0; k < x.nkeys; k++) have |= memcmp(x.keys[k], key, 32) == 0;
        if (!have && x.nkeys < PICK_KEYS) memcpy(x.keys[x.nkeys++], key, 32);
        bd_wipe(key, sizeof(key));
    }
    for (int i = 0; i < n; i++)
        if (x.p[i].block >= 0 && opened[x.p[i].block] == 1) c[i].locked = 0;
    out->wrong_secret = secret && out->encrypted && !any_open;

    /* The one with the highest number that opens: what the others are held
     * against first. An encrypted one before it needs the secret first. */
    int ref = -1, high = -1;
    for (int o = 0; o < n && ref < 0; o++) {
        int i = x.order[o];
        if (c[i].bad) continue;
        if (high < 0) high = i;
        if (c[i].locked && !any_open) {
            out->need_secret = !secret;
            for (int q = o; q < n && out->plain < 0; q++)
                if (x.p[x.order[q]].enc == 0 && !c[x.order[q]].bad) out->plain = x.order[q];
            goto done;
        }
        if (c[i].locked) continue;
        if ((s = pick_open(&x, i, &x.base->db, &image)) == BD_OK) ref = i;
        else if (s == BD_ERR_NOMEM) goto done;
        else {
            /* One damaged copy ends nothing: the next may wait for the
             * secret (above), which is no failure either. */
            pick_bad(&x, i);
            s = BD_OK;
        }
    }
    for (int pass = 0; ref >= 0; pass++) {
        c[ref].line = 1;
        c[ref].saved_ms = bd_catalog_saved_ms(x.base);
        c[ref].own_revision = bd_catalog_revision(x.base);
        int64_t mine = c[ref].saved_ms;
        pick_heads(&x);
        for (int i = 0; i < n; i++)
            if (i != ref && (x.p[i].head || (mine > 0 && c[i].file_ms >= mine - PICK_SLACK_MS))) pick_read(&x, i);
        int top = ref, open = ref;
        for (int i = 0; mine > 0 && i < n; i++) {
            if (c[i].bad || (c[i].line != 0 && c[i].line != 2)) continue;
            if (c[i].saved_ms > c[top].saved_ms) top = i;
            if (!c[i].locked && c[i].saved_ms > c[open].saved_ms) open = i;
        }
        out->newer_locked = -1;
        if (c[top].locked) out->newer_locked = top;
        if (open == ref || pass == 4) break;
        /* Held against the one saved last from here on. */
        sqlite3 *db;
        bd_image im;
        if (pick_open(&x, open, &db, &im) != BD_OK) { pick_bad(&x, open); continue; }
        sqlite3_close(x.base->db);
        image_free(&image);
        x.base->db = db;
        image = im;
        ref = open;
        for (int i = 0; i < n; i++) c[i].line = -3;
    }
    if (ref < 0) goto done;
    out->best = ref;
    /* A copy of a higher revision that neither opens nor can be told. */
    for (int o = 0; o < n && out->newer_locked < 0 && x.order[o] != ref; o++) {
        int i = x.order[o];
        if (c[i].locked && any_open && !c[i].bad && x.p[i].head && c[i].line < 0) out->newer_locked = i;
    }
    /* Encrypted ones no key was given for, of a later file date. */
    for (int o = 0; o < n && out->unread < 0; o++) {
        int i = x.order[o];
        if (!c[i].bad && x.p[i].head && c[i].line == -2 && c[i].file_ms > c[ref].saved_ms) out->unread = i;
    }
    /* The other lines, the newest copy of each folder's: at its top, or
     * below it where the line opened wrote over its number. */
    for (int h = 0; h < n; h++) {
        if (x.p[h].folder != h) continue;
        int read = 0, told = 0;
        for (int o = 0; o < n && !told && read < 4; o++) {
            int i = x.order[o];
            if (x.p[i].folder != h || i == ref || c[i].bad) continue;
            if (c[i].line == -3) {
                if (!pick_foreign(x.base, &c[i])) continue;
                read++;
                pick_read(&x, i);
            }
            told = c[i].line == 0;
        }
        int last = -1;
        for (int i = 0; i < n; i++)
            if (x.p[i].folder == h && !c[i].bad && c[i].line == 0 && (last < 0 || c[i].saved_ms > c[last].saved_ms)) last = i;
        if (last >= 0) {
            c[last].other_line = 1;
            out->other_lines++;
        }
    }
    out->switched = high >= 0 && ref != high && c[high].line == 0;
done:
    if (x.base) sqlite3_close(x.base->db);
    image_free(&image);
    bd_wipe(x.keys, sizeof(x.keys));
    if (x.reader) bd_wipe(x.reader->key, sizeof(x.reader->key));
    free(x.reader);
    free(x.base);
    free(x.p);
    free(x.order);
    free(blocks);
    free(opened);
    return s;
}

/* ---- Which earlier version was current last (U40) ---------------------- */

typedef struct {
    bd_catalog *cat;
    struct order_ask { int64_t node_id, version_id; int done; } *v; /* sorted by node */
    size_t n;
    int read;   /* copies read so far */
    int left;   /* nodes not told yet */
    int64_t away_rev; /* the newest copy on a drive not plugged in: one older than it may not be the last word */
} order_ctx;

/* The copies of the database on the drives plugged in, of every line,
 * gathered to be read newest first over all of them. */
typedef struct {
    struct order_copy { char *path; int64_t revision, saved_ms; } *c;
    size_t n, cap;
} order_copies;

static int order_gather_cb(void *ctx, const bd_catalog_copy_info *info)
{
    order_copies *g = ctx;
    if (g->n == g->cap) {
        size_t nc = g->cap ? g->cap * 2 : 16;
        struct order_copy *m = realloc(g->c, nc * sizeof(*m));
        if (!m) return 1;
        g->c = m;
        g->cap = nc;
    }
    g->c[g->n].path = bd_strdup(info->path);
    if (!g->c[g->n].path) return 1;
    g->c[g->n].revision = info->revision;
    g->c[g->n].saved_ms = info->saved_ms;
    g->n++;
    return 0;
}

static int order_copy_newest_first(const void *a, const void *b)
{
    const struct order_copy *x = a, *y = b;
    if (x->revision != y->revision) return x->revision > y->revision ? -1 : 1;
    return x->saved_ms > y->saved_ms ? -1 : x->saved_ms < y->saved_ms;
}

/* The copies newest first: each tells for the files not told yet. */
static int order_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    order_ctx *o = ctx;
    if (++o->read > 50 || !o->left) return 1; /* enough: a copy is the whole database */
    /* A drive not plugged in holds a newer copy: what was current last may
     * be in it, so an older copy here is not the last word (U40). Left
     * not known until that drive is plugged in, with these or alone. */
    if (info->revision < o->away_rev) return 1;
    bd_catalog *cat = o->cat;
    char keep[sizeof(cat->err)];
    memcpy(keep, cat->err, sizeof(keep));
    sqlite3 *db;
    bd_image image;
    bd_status s = copy_image_open(cat, info->path, &db, &image);
    memcpy(cat->err, keep, sizeof(keep));
    if (s != BD_OK) return 0;
    int64_t rev, saved;
    int line = copy_db_line(cat, db, &rev, &saved);
    sqlite3_stmt *q = NULL;
    if ((line == 1 || line == 2) &&
        sqlite3_prepare_v2(db, "SELECT EXISTS(SELECT 1 FROM nodes WHERE id=?1 AND current_version_id=?2)", -1, &q, NULL) ==
            SQLITE_OK) {
        for (size_t i = 0; i < o->n; i++) {
            if (o->v[i].done) continue;
            sqlite3_reset(q);
            sqlite3_bind_int64(q, 1, o->v[i].node_id);
            sqlite3_bind_int64(q, 2, o->v[i].version_id);
            if (sqlite3_step(q) != SQLITE_ROW || !sqlite3_column_int(q, 0)) continue;
            /* This one was current then: the others of the file are told. */
            o->v[i].done = 2;
            for (size_t k = 0; k < o->n; k++)
                if (o->v[k].node_id == o->v[i].node_id && !o->v[k].done) o->v[k].done = 1;
            o->left--;
        }
    }
    sqlite3_finalize(q);
    sqlite3_close(db);
    image_free(&image);
    return !o->left;
}

void bd_order_from_copies(bd_catalog *cat, const char *root)
{
    char v[8];
    if (!cat || !cat->db || cat->order_known || !root) return;
    if (meta_get(cat, "versions_ordered", v, sizeof(v))) { /* made since: every version has its place */
        cat->order_known = 1;
        return;
    }
    sqlite3_stmt *q = NULL;
    /* Only a database upgraded from 0.22.0 has such versions, and once
     * there are none there never are again. */
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM versions v JOIN nodes n ON n.id=v.node_id WHERE v.current_seq IS NULL"
                                    " AND v.id IS NOT n.current_version_id LIMIT 1", -1, &q, NULL) != SQLITE_OK)
        return;
    int any = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    if (!any) {
        cat->order_known = 1;
        return;
    }
    order_ctx o = {cat, NULL, 0, 0, 0, 0};
    size_t cap = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT v.node_id, v.id FROM versions v JOIN nodes n ON n.id=v.node_id"
                                    " WHERE v.id IS NOT n.current_version_id AND " BD_SQL_ORDER_UNKNOWN("v", "n")
                                    " ORDER BY v.node_id, v.id", -1, &q, NULL) != SQLITE_OK)
        return;
    int64_t last = 0;
    while (bd_row(cat, q)) {
        if (o.n == cap) {
            size_t nc = cap ? cap * 2 : 16;
            struct order_ask *g = realloc(o.v, nc * sizeof(*g));
            if (!g) break;
            o.v = g;
            cap = nc;
        }
        o.v[o.n].node_id = sqlite3_column_int64(q, 0);
        o.v[o.n].version_id = sqlite3_column_int64(q, 1);
        o.v[o.n].done = 0;
        if (o.v[o.n].node_id != last) o.left++;
        last = o.v[o.n].node_id;
        o.n++;
    }
    sqlite3_finalize(q);
    /* Every drive plugged in, newest copy first over all of them, so which
     * drive was plugged in first makes no difference (U40). */
    order_copies g = {NULL, 0, 0};
    sqlite3_stmt *dq = NULL;
    if (o.n && sqlite3_prepare_v2(cat->db, "SELECT root FROM temp.connected ORDER BY media_id", -1, &dq, NULL) == SQLITE_OK) {
        while (bd_row(cat, dq)) {
            char *folder = bd_media_catalog_dir(cat, (const char *)sqlite3_column_text(dq, 0));
            if (folder) bd_find_catalog_revisions(folder, order_gather_cb, &g);
            free(folder);
        }
        sqlite3_finalize(dq);
    }
    if (o.n && sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MAX(mc.revision),0) FROM media_catalog mc JOIN media m ON m.id=mc.media_id"
                                           " WHERE m.retired_ms IS NULL"
                                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)",
                                  -1, &dq, NULL) == SQLITE_OK) {
        if (sqlite3_step(dq) == SQLITE_ROW) o.away_rev = sqlite3_column_int64(dq, 0);
        sqlite3_finalize(dq);
    }
    if (g.n) qsort(g.c, g.n, sizeof(*g.c), order_copy_newest_first);
    for (size_t i = 0; i < g.n; i++) {
        bd_catalog_copy_info info;
        memset(&info, 0, sizeof(info));
        info.path = g.c[i].path;
        info.revision = g.c[i].revision;
        info.saved_ms = g.c[i].saved_ms;
        if (order_copy_cb(&o, &info)) break;
    }
    for (size_t i = 0; i < g.n; i++) free(g.c[i].path);
    free(g.c);
    /* The one found was current after the others and before the version
     * current now: it goes below the versions already in order. */
    sqlite3_stmt *up = NULL, *set = NULL;
    if (sqlite3_prepare_v2(cat->db, "UPDATE versions SET current_seq=current_seq+1 WHERE node_id=? AND current_seq IS NOT NULL",
                           -1, &up, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(cat->db, "UPDATE versions SET current_seq=1 WHERE id=? AND current_seq IS NULL", -1, &set, NULL) ==
            SQLITE_OK) {
        int own = bd_begin(cat), ok = own >= 0;
        for (size_t i = 0; i < o.n && ok; i++) {
            if (o.v[i].done != 2) continue;
            sqlite3_reset(up);
            sqlite3_bind_int64(up, 1, o.v[i].node_id);
            ok = sqlite3_step(up) == SQLITE_DONE;
            sqlite3_reset(set);
            sqlite3_bind_int64(set, 1, o.v[i].version_id);
            ok = ok && sqlite3_step(set) == SQLITE_DONE;
        }
        sqlite3_reset(up);
        sqlite3_reset(set);
        bd_end(cat, own, ok);
    }
    sqlite3_finalize(up);
    sqlite3_finalize(set);
    free(o.v);
}

int bd_order_drive_away(bd_catalog *cat, char *label, size_t label_len)
{
    if (label_len) label[0] = '\0';
    sqlite3_stmt *q;
    int found = 0;
    if (!cat || !cat->db ||
        sqlite3_prepare_v2(cat->db, "SELECT m.label FROM media_catalog mc JOIN media m ON m.id=mc.media_id"
                                    " WHERE m.retired_ms IS NULL AND mc.revision IS NOT NULL"
                                    " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id)"
                                    " AND mc.revision>(SELECT COALESCE(MAX(c2.revision),0) FROM media_catalog c2"
                                    "  JOIN temp.connected k2 ON k2.media_id=c2.media_id)"
                                    " ORDER BY mc.revision DESC, m.label LIMIT 1", -1, &q, NULL) != SQLITE_OK)
        return 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        snprintf(label, label_len, "%s", (const char *)sqlite3_column_text(q, 0));
        found = 1;
    }
    sqlite3_finalize(q);
    return found;
}

int bd_catalog_own_save(bd_catalog *cat, const char *save_id, int64_t revision)
{
    sqlite3_stmt *q;
    int own = -1;
    if (!save_id || !*save_id ||
        sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM save_ids WHERE save_id=?1), (SELECT MIN(revision) FROM save_ids)",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(q, 1, save_id, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) {
        if (sqlite3_column_int(q, 0)) own = 1;
        /* Every save of this database from the oldest it remembers on is
         * in the list: one at or after that revision that is not was made
         * by another copy of it. Before that, it cannot tell. */
        else if (sqlite3_column_type(q, 1) != SQLITE_NULL && revision >= sqlite3_column_int64(q, 1)) own = 0;
    }
    sqlite3_finalize(q);
    return own;
}

bd_status bd_catalog_check_sound(bd_catalog *cat)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    /* SQLite's own check of the database's structure, without matching
     * each index against its table: about a second for a million files. */
    sqlite3_stmt *q;
    char first[300] = "";
    int ok = 0, rc = SQLITE_ERROR;
    if (sqlite3_prepare_v2(cat->db, "PRAGMA main.quick_check(4)", -1, &q, NULL) == SQLITE_OK) {
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            const char *t = (const char *)sqlite3_column_text(q, 0);
            if (t && strcmp(t, "ok") == 0) ok = 1;
            else if (t && !first[0] && strncmp(t, "*** ", 4) != 0) snprintf(first, sizeof(first), "%s", t);
        }
        sqlite3_finalize(q);
    }
    if (rc != SQLITE_DONE) ok = 0;
    if (!ok && !first[0]) snprintf(first, sizeof(first), "%s", sqlite3_errmsg(cat->db));
    if (ok) return BD_OK;
    return bd_fail(cat, BD_ERR_FORMAT, "the database is damaged inside (SQLite's check found: %s)", first);
}

/* The errno of the write at the destination that failed in the last
 * bd_catalog_recover; 0 when it was not the destination's write. */
static int g_recover_write_errno;
/* That recovery's destination, until the next one. */
static char *g_recover_dest;

static void recover_write_failed(const char *dest_path, int e);

int bd_recover_write_failed(void)
{
    /* The database made there would not open, as the disk would not take
     * its lock file or its first save: the destination's failure too, not
     * the copy's, and an older copy fares no better (critique 0.23.0,
     * U210: 8 KB free held the copy but not the lock file). */
    if (!g_recover_write_errno && g_recover_dest && g_open_errno && strstr(g_open_error, g_recover_dest))
        recover_write_failed(g_recover_dest, g_open_errno);
    return g_recover_write_errno;
}

/* The destination of a recovery would not take the copy: said of the
 * destination, with the system's reason, and of the copies, which are
 * fine (critique 0.23.0, U210). */
static void recover_write_failed(const char *dest_path, int e)
{
    char why[160];
    g_recover_write_errno = e ? e : EIO;
    snprintf(g_open_error, sizeof(g_open_error),
             "cannot write the recovered database at %s: %s. The database copies on the drive are not damaged: recover to "
             "a place with room that can be written",
             dest_path, bd_io_words(g_recover_write_errno, why, sizeof(why)));
}

bd_status bd_catalog_recover(const char *backup_path, const char *dest_path)
{
    g_open_error[0] = '\0';
    g_open_damaged = 0;
    g_open_errno = 0;
    g_recover_write_errno = 0;
    free(g_recover_dest);
    g_recover_dest = bd_strdup(dest_path);
    bd_stat_t st;
    if (bd_stat(dest_path, &st) == 0) {
        snprintf(g_open_error, sizeof(g_open_error), "%s already exists", dest_path);
        return BD_ERR_EXISTS;
    }
    /* The whole last save of a database there, cut short before it got its
     * name (bd_catalog_open finishes it): the first save of the recovered
     * one would write over it, and that save would be lost. */
    char *saving = bd_sprintf("%s.saving", dest_path);
    if (!saving) return BD_ERR_NOMEM;
    int left = bd_stat(saving, &st) == 0;
    free(saving);
    if (left) {
        snprintf(g_open_error, sizeof(g_open_error),
                 "a save of a database at %s was cut short and left %s.saving: open %s, which finishes that save, or "
                 "recover to another file",
                 dest_path, dest_path, dest_path);
        return BD_ERR_EXISTS;
    }
    FILE *in = bd_fopen_own(backup_path);
    if (!in) {
        snprintf(g_open_error, sizeof(g_open_error), "cannot open %s", backup_path);
        return BD_ERR_NOT_FOUND;
    }
    unsigned char header[16];
    if (fread(header, 1, sizeof(header), in) != sizeof(header) || memcmp(header, BD_MAGIC, 8) != 0 ||
        get_u32(header + 8) > BD_FORMAT_VERSION) {
        fclose(in);
        snprintf(g_open_error, sizeof(g_open_error), "%s is not a BRODALF catalog this version can read", backup_path);
        return BD_ERR_FORMAT;
    }
    /* The folder it goes in may not exist yet. */
    char *dir = bd_strdup(dest_path);
    int64_t need = -1, free_bytes = -1, total = 0;
    if (dir) {
        char *slash = strrchr(dir, '/'), *back = strrchr(dir, '\\');
        if (back && (!slash || back > slash)) slash = back;
        if (slash && slash > dir) { *slash = '\0'; bd_mkdirs(dir); *slash = slash == back ? '\\' : '/'; }
        /* Its folder, with the separator, as bd_catalog_can_save asks. */
        if (slash) slash[1] = '\0';
        else snprintf(dir, strlen(dir) + 1, ".");
        /* The copy, and its first save beside it with 1 MB to grow (as
         * bd_catalog_can_save asks): a disk without room for both is said
         * to be full before anything is written there (U210). */
        bd_stat_t bst;
        if (bd_stat(backup_path, &bst) == 0 && bd_disk_space(dir, &total, &free_bytes) == 0 && free_bytes >= 0)
            need = 2 * bst.size + ((int64_t)1 << 20);
        free(dir);
    }
    if (need >= 0 && free_bytes < need) {
        char a[32], b[32];
        fclose(in);
        bd_size_text(need, a, sizeof(a));
        bd_size_text(free_bytes, b, sizeof(b));
        g_recover_write_errno = ENOSPC;
        snprintf(g_open_error, sizeof(g_open_error),
                 "cannot write the recovered database at %s: it needs about %s free there (the copy, and room to save it), "
                 "and only %s is. The database copies on the drive are not damaged: recover to a place with room",
                 dest_path, a, b);
        return BD_ERR_IO;
    }
    /* Copy under a temporary name and rename at the end, so a half-written
     * catalog never sits at dest_path. */
    char *tmp = bd_sprintf("%s.recovering", dest_path);
    int nomem = !tmp;
    FILE *out = NULL;
    /* On a volume that needs a check (bd_needs_check), one left by a
     * recovery cut short stays as it is: the next free temp name. */
    if (tmp && bd_needs_check(dest_path) == 1) {
        out = bd_fopen_new(tmp);
        if (!out && errno == EEXIST) {
            char *base = tmp;
            out = bd_fopen_temp(base, &tmp);
            if (!out && errno == ENOMEM) nomem = 1;
            free(base);
        }
    } else if (tmp) {
        out = bd_fopen(tmp, "wb");
    }
    bd_status s = BD_OK;
    if (!out) {
        int e = errno;
        snprintf(g_open_error, sizeof(g_open_error), "cannot write %s", dest_path);
        s = nomem ? BD_ERR_NOMEM : BD_ERR_IO;
        if (!nomem) recover_write_failed(dest_path, e);
    } else {
        int write_err = 0;
        unsigned char buf[65536];
        size_t n = sizeof(header);
        memcpy(buf, header, n);
        do {
            if (fwrite(buf, 1, n, out) != n) { s = BD_ERR_IO; write_err = errno ? errno : EIO; break; }
        } while ((n = fread(buf, 1, sizeof(buf), in)) > 0);
        if (s == BD_OK && ferror(in)) s = BD_ERR_IO;
        if (s == BD_OK && bd_fsync(out) != 0) { s = BD_ERR_IO; write_err = errno ? errno : EIO; }
        if (fclose(out) != 0 && s == BD_OK) { s = BD_ERR_IO; write_err = errno ? errno : EIO; }
        int rc = s == BD_OK ? bd_rename_noreplace(tmp, dest_path) : 0;
        if (rc == -2) {
            /* It has its name, but the disk did not confirm that lasts. */
            s = BD_ERR_NOT_CONFIRMED;
            snprintf(g_open_error, sizeof(g_open_error),
                     "%s holds the recovered catalog, but the disk did not confirm that it lasts: a power cut soon could undo it",
                     dest_path);
        } else if (rc != 0) {
            s = BD_ERR_IO;
            write_err = errno ? errno : EIO;
        }
        if (s != BD_OK && s != BD_ERR_NOT_CONFIRMED) {
            bd_remove(tmp);
            if (write_err) recover_write_failed(dest_path, write_err);
            else snprintf(g_open_error, sizeof(g_open_error), "cannot copy %s to %s", backup_path, dest_path);
        }
    }
    fclose(in);
    free(tmp);
    return s;
}
