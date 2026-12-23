/* The .brodalf file: opened and used in place (pagefile.c), its header read
 * without a key (dbheader.c), which line of the database it is in lineage.c.
 *
 * A change is on the disk when its transaction ends. bd_catalog_save counts
 * what changed since the last one as a new number with an id of its own: the
 * copies of the database on the drives are told apart by these. What was
 * only noted (bd_catalog_noted: when a drive was seen, its free room) does
 * not count, so a drive's copy is not made again for it.
 *
 * Opened to read (bd_catalog_open_read, or because its folder or file cannot
 * be written), nothing is written anywhere: what a view notes stays in
 * memory and is gone at closing. Several can read at once, not beside one
 * that writes.
 *
 * One that writes also holds "<file>.lock" beside it. On Windows a named
 * mutex derived from the catalog's full path is held too, and the lock file
 * is kept open without sharing, so both are released by Windows if BRODALF
 * crashes; elsewhere the lock file holds the process id and is held with
 * flock(), and one left by a crash is taken over. */
#include "internal.h"

#include "dbheader.h"
#include "pagefile.h"

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* The tables below. A file with other ones is of another version of
 * BRODALF, and is refused. */
#define BD_SCHEMA_VERSION 100
#define BD_STR2(x) #x
#define BD_STR(x) BD_STR2(x)

static const char *SCHEMA_SQL =
    "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE TABLE sources("
    "  id INTEGER PRIMARY KEY,"
    "  path TEXT NOT NULL UNIQUE,"
    "  name TEXT NOT NULL UNIQUE,"      /* folder name used on media */
    "  added_ms INTEGER NOT NULL,"
    "  last_scan_ms INTEGER,"
    "  active INTEGER NOT NULL DEFAULT 1," /* 0: no longer backed up; its files stay in the catalog */
    "  stopped_ms INTEGER);"            /* when active last became 0 (sources_stopped); NULL if not known */
    "CREATE TABLE nodes("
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
    /* A file and a folder that had one name, one after the other, have a
     * row each: at most one of them is not deleted. */
    "  UNIQUE(source_id, rel_path, is_dir));"
    "CREATE INDEX nodes_parent ON nodes(source_id, parent_id);"
    /* For the foreign key on parent_id: each row dropped looks for the rows
     * in it, by this alone; without it a scan after a folder of 20,000
     * files was renamed read all rows 20,000 times. */
    "CREATE INDEX nodes_in ON nodes(parent_id);"
    /* Only rows with a key are in it, so it costs nothing where there are none. */
    "CREATE INDEX nodes_fold ON nodes(source_id, rel_fold) WHERE rel_fold IS NOT NULL;"
    "CREATE TABLE versions("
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
    "CREATE INDEX versions_held ON versions(held_ms) WHERE held_ms IS NOT NULL;"
    "CREATE TABLE media("
    "  id INTEGER PRIMARY KEY,"
    "  uuid TEXT NOT NULL UNIQUE,"      /* stored in BRODALF.media on the drive */
    "  kind TEXT NOT NULL DEFAULT 'drive',"
    "  label TEXT NOT NULL,"
    "  last_root TEXT,"
    "  total_bytes INTEGER,"
    "  free_bytes INTEGER,"
    "  added_ms INTEGER NOT NULL,"
    "  last_seen_ms INTEGER,"
    "  encrypted INTEGER NOT NULL DEFAULT 0,"
    "  location TEXT,"
    "  retired_ms INTEGER,"              /* marked lost or broken: its copies no longer count */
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
    "CREATE TABLE media_hardware("  /* last reading when plugged in */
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
    "CREATE TABLE copies("
    "  id INTEGER PRIMARY KEY,"
    "  version_id INTEGER NOT NULL REFERENCES versions(id) ON DELETE CASCADE,"
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  path_on_media TEXT NOT NULL,"    /* relative to BRODALF/<catalog uuid> */
    "  encrypted INTEGER NOT NULL DEFAULT 0,"
    "  stored_size INTEGER NOT NULL,"
    "  stored_mtime_ns INTEGER NOT NULL,"
    "  written_ms INTEGER NOT NULL,"
    "  last_quick_check_ms INTEGER,"
    "  last_full_check_ms INTEGER,"
    "  state TEXT NOT NULL DEFAULT 'ok' CHECK(state IN ('ok','missing','bad')),"
    "  UNIQUE(version_id, media_id), UNIQUE(media_id, path_on_media));"
    "CREATE INDEX copies_version ON copies(version_id);"
    /* Damaged and missing copies: few or none among very many, and asked
     * for by most views. So are the contents found in a mass change
     * (versions_held). */
    "CREATE INDEX copies_bad ON copies(media_id) WHERE state<>'ok';"
    "CREATE TABLE space_log("  /* each drive's space when plugged in and around each backup */
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  at_ms INTEGER NOT NULL,"
    "  total_bytes INTEGER NOT NULL,"
    "  free_bytes INTEGER NOT NULL,"
    "  event TEXT NOT NULL);"
    "CREATE INDEX space_log_media ON space_log(media_id, at_ms);"
    "CREATE TABLE jobs("
    "  id INTEGER PRIMARY KEY,"
    "  kind TEXT NOT NULL,"
    "  media_id INTEGER REFERENCES media(id) ON DELETE SET NULL,"
    "  started_ms INTEGER NOT NULL,"
    "  finished_ms INTEGER,"
    "  status TEXT NOT NULL,"
    "  files_done INTEGER NOT NULL DEFAULT 0,"
    "  files_failed INTEGER NOT NULL DEFAULT 0,"
    "  bytes_done INTEGER NOT NULL DEFAULT 0,"
    "  note TEXT);"
    /* Files and folders the user starred: they also go to the extra
     * places. rel_path '' is the whole backup root; a folder covers
     * everything under it. */
    "CREATE TABLE stars("
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT NOT NULL,"
    "  added_ms INTEGER NOT NULL,"
    "  PRIMARY KEY(source_id, rel_path));"
    /* Files and folders whose copies are encrypted on every drive. */
    "CREATE TABLE encrypt_paths("
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT NOT NULL,"
    "  added_ms INTEGER NOT NULL,"
    "  PRIMARY KEY(source_id, rel_path));"
    /* Each file's change time (POSIX st_ctime, NTFS ChangeTime) when a
     * scan last read or recorded it. A file whose change time moved is read
     * again though its size and modified time are the same: a program can
     * put a modified time back, not a change time. A file with no row (the
     * first scan by a BRODALF that keeps them) is recorded, not read.
     * Written only when it changed. -1: no change time is known (FAT,
     * exFAT) and the file was read within its modified-time step of when
     * it was last modified, so it is read again at the next scan. */
    "CREATE TABLE file_change_times("
    "  node_id INTEGER PRIMARY KEY REFERENCES nodes(id) ON DELETE CASCADE,"
    "  ctime_ns INTEGER NOT NULL);"
    /* What the last scan found about a file that matters when it is
     * copied, for files where it found something: efs 1 when Windows
     * encrypts the file itself (EFS), whose copies on a drive that is not
     * encrypted are then not encrypted; data_bytes, for a file that may
     * have holes (empty ranges that take no room, as in a virtual disk),
     * how much of it is data, measured when it was size bytes. */
    "CREATE TABLE file_traits("
    "  node_id INTEGER PRIMARY KEY REFERENCES nodes(id) ON DELETE CASCADE,"
    "  efs INTEGER NOT NULL DEFAULT 0,"
    "  size INTEGER NOT NULL DEFAULT 0,"
    "  data_bytes INTEGER);"
    /* Files a bit-rot scan found changed while their size and time were
     * not, until the user accepts the change or a scan finds the file
     * right again. version_id is the version on record when it was found:
     * the entry stands only while that is still the file's version. */
    "CREATE TABLE damaged_files("
    "  node_id INTEGER PRIMARY KEY REFERENCES nodes(id) ON DELETE CASCADE,"
    "  version_id INTEGER NOT NULL REFERENCES versions(id) ON DELETE CASCADE,"
    "  found_hash TEXT NOT NULL,"
    "  found_ms INTEGER NOT NULL);"
    /* The last copy of the database put on each drive: its number
     * (revision), save id and when; the start of the hash of the key as the
     * passphrase and the recovery key wrap it there (key8, recovery8; ''
     * none) and whether it is sealed; failed_ms when the last try failed
     * (failed_revision is the number it was to have). own_*: what BRODALF's
     * own files take there. */
    "CREATE TABLE media_catalog("
    "  media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,"
    "  revision INTEGER,"
    "  written_ms INTEGER,"
    "  failed_ms INTEGER,"
    "  failed_revision INTEGER,"
    "  own_db_copies INTEGER, own_db_bytes INTEGER, own_db_newest INTEGER, own_db_plain INTEGER,"
    "  own_db_old_key INTEGER, own_other_bytes INTEGER, own_ms INTEGER, list_missing_rev INTEGER,"
    "  save_id TEXT, key8 TEXT, recovery8 TEXT, sealed INTEGER, tried_revision INTEGER);"
    /* Drives whose ID turned up where it should not: on two disks at once
     * (why 1) or on a disk with another serial number (why 2), as when a
     * drive is cloned, or on one without the files copied to it last (why
     * 3). Their copies do not count until a check of every copy on the
     * drive. Why 4: found wiped, until it is set up again or turns up; was_
     * is then what it was suspect for before, which holds again when it
     * turns up. */
    "CREATE TABLE media_suspect("
    "  media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,"
    "  why INTEGER NOT NULL,"
    "  found_ms INTEGER NOT NULL,"
    "  root TEXT,"
    "  other_root TEXT,"
    "  was_why INTEGER, was_found_ms INTEGER, was_root TEXT, was_other_root TEXT);"
    /* The line of the database this is, the last row, and those it came from
     * (lineage.c): up to which number of the one before it they are one. */
    "CREATE TABLE lines("
    "  id INTEGER PRIMARY KEY,"
    "  line_id TEXT NOT NULL UNIQUE,"
    "  parent_last INTEGER,"            /* NULL: the first */
    "  began_ms INTEGER NOT NULL,"
    "  why TEXT NOT NULL);"             /* 'created', 'recovered', 'used apart' */
    /* Jobs that write or mark, while they run (jobcut.c). cut: one found
     * here when the database was opened, so it never ended. */
    "CREATE TABLE jobs_open("
    "  id INTEGER PRIMARY KEY,"
    "  job_id INTEGER NOT NULL,"        /* jobs.id, or minus the drive's for a copy of the database */
    "  kind TEXT NOT NULL,"
    "  media_id INTEGER,"
    "  detail TEXT NOT NULL,"
    "  started_ms INTEGER NOT NULL,"
    "  cut INTEGER NOT NULL DEFAULT 0);"
    /* What the last scan found, kept so that a later run knows it too
     * (each command-line command is a run of its own). Cloud files not on
     * this PC: changed 1 if the cloud has a newer version than the
     * catalog's; version_id is the file's version when the scan saw it,
     * and the entry stands only while that is still the file's version.
     * Each scan of a root replaces its entries. And the physical disk each
     * backup root is on (bd_refresh_uncounted), as the last scan that
     * found the root read it (read_ms); a NULL serial when the disk cannot
     * be told. */
    "CREATE TABLE online_only("
    "  node_id INTEGER PRIMARY KEY REFERENCES nodes(id) ON DELETE CASCADE,"
    "  changed INTEGER NOT NULL,"
    "  version_id INTEGER);"
    "CREATE TABLE root_disks("
    "  source_id INTEGER PRIMARY KEY REFERENCES sources(id) ON DELETE CASCADE,"
    "  model TEXT, serial TEXT, disk_bytes INTEGER,"
    "  read_ms INTEGER NOT NULL, volume_serial TEXT, disk_tag TEXT);"
    /* What a line of the skip lists that the user added left out at the last
     * scan, so that it stays left out when it is renamed or moved on the
     * same disk (critique 0.26.0, 9): the file or folder by its number
     * there (ident) and when it was made (made_ns; else, mtime_ns), and
     * where it was (rel_path; path_key is a hash of it). own: the line is
     * in the root's own list. */
    "CREATE TABLE left_out_items("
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
    /* What the scans could not read, until one does (critique 0.26.0, 1):
     * files found new or changed (why, bd_unread_why; size as found), and
     * folders that could not be listed (rel_path '' the root itself).
     * version_id is the file's version then, NULL for a file never read:
     * the entry stands only while that is still the file's version, and
     * until then no copy counts as the file as it is now. */
    "CREATE TABLE unread_files("
    "  node_id INTEGER PRIMARY KEY REFERENCES nodes(id) ON DELETE CASCADE,"
    "  why INTEGER NOT NULL,"
    "  size INTEGER NOT NULL,"
    "  version_id INTEGER,"
    "  found_ms INTEGER NOT NULL);"
    "CREATE TABLE unread_folders("
    "  source_id INTEGER NOT NULL REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT NOT NULL,"
    "  found_ms INTEGER NOT NULL,"
    "  PRIMARY KEY(source_id, rel_path));"
    /* Damaged or missing copies of older versions (or of deleted files),
     * which no backup writes again, that the user said to stop listing
     * (bd_media_accept_old_bad). */
    "CREATE TABLE copies_accepted("
    "  copy_id INTEGER PRIMARY KEY REFERENCES copies(id) ON DELETE CASCADE,"
    "  accepted_ms INTEGER NOT NULL);"
    /* Files whose contents changed while a backup copied them, and how
     * often, across runs: twice is a file another program keeps writing
     * (backup.c). */
    "CREATE TABLE copy_changed("
    "  path TEXT PRIMARY KEY,"
    "  times INTEGER NOT NULL);"
    /* Drive tests (drivetest.c): test data written across a drive's free
     * space, read back after the drive was unplugged. result is the last
     * test read back: a drive that failed holds less than it says, and its
     * copies do not count until it passes one. seed is set while test data
     * waits on the drive to be read back. */
    "CREATE TABLE media_test("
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
    "  free_bytes INTEGER,"              /* free space before it was written */
    "  planned_bytes INTEGER,"           /* how much the test meant to write, */
    "  planned_seed TEXT,"               /* and of which test that is */
    "  written_plug TEXT,"               /* which plugging in of the drive (bd_drive_plugged_key) */
    /* The most a test the drive failed covered, until it passes one that
     * covers as much. */
    "  failed_bytes INTEGER);"
    /* The copies of files the user stopped tracking (bd_deleted_forget):
     * they stay on the drives, and a backup that finds one where a new
     * file of the same name goes says what it is (U219). */
    "CREATE TABLE forgotten_copies("
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  path_on_media TEXT NOT NULL,"
    "  PRIMARY KEY(media_id, path_on_media));"
    /* Plain files left on a drive whose place in copies another copy of the
     * same version took: an encrypted one, when the file was moved into a
     * folder set to be encrypted. They stay readable there, so they stay
     * known (critique 0.26.0, 15). source_id and rel_path are where the
     * file was in its backup root, for when the version is forgotten. */
    "CREATE TABLE plain_left("
    "  media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,"
    "  path_on_media TEXT NOT NULL,"
    "  version_id INTEGER REFERENCES versions(id) ON DELETE SET NULL,"
    "  source_id INTEGER REFERENCES sources(id) ON DELETE CASCADE,"
    "  rel_path TEXT,"
    "  PRIMARY KEY(media_id, path_on_media));"
    "CREATE INDEX plain_left_version ON plain_left(version_id);"
    /* Every earlier name of a file that was moved, the first one and the 31
     * latest: the copies on the drives may still carry them. */
    "CREATE TABLE node_names("
    "  node_id INTEGER NOT NULL REFERENCES nodes(id) ON DELETE CASCADE,"
    "  path TEXT NOT NULL,"             /* "<source name>/<path>", as moved_from */
    "  moved_ms INTEGER,"               /* when it was moved away from that name */
    "  came_ms INTEGER,"                /* when it was moved to that name; NULL: its first */
    "  PRIMARY KEY(node_id, path));"
    "CREATE INDEX node_names_path ON node_names(path);";

#define BD_SQL_NOW_MS "CAST((julianday('now')-2440587.5)*86400000 AS INTEGER)"

static const char *TRIGGERS_SQL =
    /* versions.current_seq counts, per file, each time a version becomes
     * current: a file put back to earlier contents reuses that earlier
     * (lower-numbered) version, so the highest number is not the last good
     * one. */
    "CREATE TRIGGER versions_current AFTER UPDATE OF current_version_id ON nodes"
    " WHEN NEW.current_version_id IS NOT NULL AND NEW.current_version_id IS NOT OLD.current_version_id"
    " BEGIN UPDATE versions SET current_seq=(SELECT COALESCE(MAX(current_seq),0)+1 FROM versions"
    " WHERE node_id=NEW.id) WHERE id=NEW.current_version_id; END;"
    "CREATE TRIGGER versions_current_new AFTER INSERT ON nodes"
    " WHEN NEW.current_version_id IS NOT NULL"
    " BEGIN UPDATE versions SET current_seq=(SELECT COALESCE(MAX(current_seq),0)+1 FROM versions"
    " WHERE node_id=NEW.id) WHERE id=NEW.current_version_id; END;"
    "CREATE TRIGGER sources_stopped AFTER UPDATE OF active ON sources"
    " WHEN NEW.active IS NOT OLD.active BEGIN UPDATE sources SET stopped_ms=CASE WHEN NEW.active=0"
    " THEN " BD_SQL_NOW_MS " END WHERE id=NEW.id; END;"
    "CREATE TRIGGER nodes_moved AFTER UPDATE OF moved_from ON nodes"
    " WHEN NEW.moved_from IS NOT OLD.moved_from BEGIN UPDATE nodes SET moved_ms=CASE WHEN"
    " NEW.moved_from IS NOT NULL THEN " BD_SQL_NOW_MS " END WHERE id=NEW.id; END;"
    "CREATE TRIGGER nodes_gone AFTER UPDATE OF deleted ON nodes"
    " WHEN (NEW.deleted<>0) IS NOT (OLD.deleted<>0) BEGIN UPDATE nodes SET gone_ms=CASE WHEN"
    " NEW.deleted<>0 THEN " BD_SQL_NOW_MS " END WHERE id=NEW.id; END;"
    /* Later than every mark set before it, also when the PC's
     * clock was ahead then or is behind now. */
    "CREATE TRIGGER nodes_gone_mark AFTER UPDATE OF deleted ON nodes"
    " WHEN (NEW.deleted<>0) IS NOT (OLD.deleted<>0) BEGIN UPDATE nodes SET gone_mark=CASE WHEN"
    " NEW.deleted<>0 THEN MAX(" BD_SQL_NOW_MS ",1+COALESCE((SELECT MAX(through_ms) FROM media),0),"
    "1+COALESCE((SELECT CAST(value AS INTEGER) FROM settings WHERE key='deletions_accepted_ms'),0)) END"
    " WHERE id=NEW.id; END;"
    /* One a skip rule left out may have changed meanwhile:
     * counted twice, so its state then is not taken as known. */
    "CREATE TRIGGER nodes_back AFTER UPDATE OF deleted ON nodes"
    " WHEN OLD.deleted<>0 AND NEW.deleted=0 AND NEW.is_dir=0 BEGIN UPDATE nodes SET"
    " gap_from_ms=COALESCE(gap_from_ms, OLD.gone_ms, 0), gap_to_ms=" BD_SQL_NOW_MS ","
    " gap_n=gap_n+1+(OLD.left_out<>0 OR OLD.gone_ms IS NULL), gone_held_ms=NULL WHERE id=NEW.id; END;"
    "CREATE TRIGGER node_names_add AFTER UPDATE OF moved_from ON nodes"
    " WHEN NEW.moved_from IS NOT NULL AND NEW.moved_from IS NOT OLD.moved_from BEGIN"
    " INSERT OR REPLACE INTO node_names(node_id, path, moved_ms, came_ms) VALUES(NEW.id, NEW.moved_from, "
    BD_SQL_NOW_MS ", (SELECT MAX(COALESCE(moved_ms,-1)) FROM node_names WHERE node_id=NEW.id));"
    /* Back at a name it had before: that is its name now. */
    " DELETE FROM node_names WHERE node_id=NEW.id"
    "  AND path=(SELECT s.name||'/'||NEW.rel_path FROM sources s WHERE s.id=NEW.source_id);"
    " DELETE FROM node_names WHERE node_id=NEW.id"
    "  AND rowid NOT IN (SELECT rowid FROM node_names WHERE node_id=NEW.id ORDER BY rowid DESC LIMIT 31)"
    "  AND rowid<>(SELECT MIN(rowid) FROM node_names WHERE node_id=NEW.id); END;";

/* ---- Ids as text and as the header has them ----------------------------- */

void bd_id_text(const uint8_t id[16], char out[37])
{
    static const char hex[] = "0123456789abcdef";
    size_t n = 0;
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[n++] = '-';
        out[n++] = hex[id[i] >> 4];
        out[n++] = hex[id[i] & 15];
    }
    out[n] = '\0';
}

int bd_id_bytes(const char *text, uint8_t id[16])
{
    int n = 0;
    memset(id, 0, 16);
    for (; text && *text; text++) {
        char c = *text;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (c == '-') continue;
        if (d < 0 || n >= 32) return -1;
        id[n / 2] = (uint8_t)(id[n / 2] << 4 | d);
        n++;
    }
    return n == 32 ? 0 : -1;
}

/* ---- Making and freeing it ---------------------------------------------- */

static bd_catalog *catalog_alloc(const char *path)
{
    bd_catalog *cat = calloc(1, sizeof(*cat));
    if (!cat) return NULL;
    cat->quiet_total = -1;
    /* The master key stays out of the swap file. */
    bd_secret_lock(cat->key, sizeof(cat->key));
    cat->path = bd_strdup(path);
    cat->lock_path = bd_sprintf("%s.lock", path);
    if (!cat->path || !cat->lock_path) {
        free(cat->path);
        free(cat->lock_path);
        bd_secret_unlock(cat->key, sizeof(cat->key));
        free(cat);
        return NULL;
    }
    return cat;
}

/* The database closed, the catalog kept. What was changed and not counted
 * yet gets its number first. */
static void close_db(bd_catalog *cat)
{
    bd_memo_free(cat);
    bd_survey_forget(cat);
    if (!cat->pf) return;
    bd_pf_report rep;
    if (!cat->read_only && !cat->reading && sqlite3_get_autocommit(cat->db)) bd_catalog_save(cat);
    /* A statement somebody left open would keep the file open. */
    for (sqlite3_stmt *st; (st = sqlite3_next_stmt(cat->db, NULL)) != NULL;) sqlite3_finalize(st);
    int rc = bd_pf_close(cat->pf, &rep);
    if (rc != BD_PF_OK && !cat->damaged)
        bd_applog("closing the database %s: %s. What was changed is in %s-wal beside it, and the next opening takes it from there",
                  cat->path, rep.text, cat->path);
    cat->pf = NULL;
    cat->db = NULL;
}

static void catalog_free(bd_catalog *cat, int owns_lock)
{
    if (!cat) return;
    bd_put_results_free(cat);
    bd_catalog_set_progress(cat, NULL, NULL);
    bd_cancel_forget(cat);
    bd_scan_forget_disks(cat);
    close_db(cat);
    bd_wipe(cat->key, sizeof(cat->key));
    bd_secret_unlock(cat->key, sizeof(cat->key));
    if (owns_lock && cat->lock) bd_catalog_lock_release(cat->lock, cat->lock_path);
    free(cat->path);
    free(cat->lock_path);
    free(cat);
}

static char g_open_error[1024];
static int g_open_damaged, g_open_errno;

static void open_error_clear(void)
{
    g_open_error[0] = '\0';
    g_open_damaged = g_open_errno = 0;
}

#define OTHER_VERSION                                                                                                  \
    "%s was made by another version of BRODALF, and this one cannot open it. The file was left as it is: open it with that " \
    "version, or make a new database. The copies on your drives stay as they are"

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
    cat->numbered = cat->changes; /* nothing to count */
    catalog_free(cat, owns_lock);
    return s;
}

const char *bd_open_error(void)
{
    return g_open_error;
}

void bd_open_error_say(int damaged, int e, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_open_error, sizeof(g_open_error), fmt, ap);
    va_end(ap);
    g_open_damaged = damaged;
    g_open_errno = e;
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
    if (rc != 0 && may_read_only && (e == EROFS || e == EACCES || e == EPERM)) {
        cat->read_only = e;
        cat->lock = NULL;
        return BD_OK;
    }
    if (rc != 0) return bd_fail_io(cat, BD_ERR_IO, e, "cannot create lock file %s", cat->lock_path);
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

static int64_t scalar(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t v = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return v;
}

/* What the page layer said of the file at name, as an error of the catalog. */
static bd_status fail_pf(bd_catalog *cat, int rc, const bd_pf_report *rep, const char *name)
{
    switch (rc) {
    case BD_PF_OK: return BD_OK;
    case BD_PF_NOMEM: return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    case BD_PF_NOT_FOUND: return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", name);
    case BD_PF_EXISTS: return bd_fail(cat, BD_ERR_EXISTS, "%s already exists", name);
    case BD_PF_BUSY:
        if (strncmp(rep->text, "another program", 15) == 0) {
            bd_fail(cat, BD_ERR_IO,
                    "cannot open the database at %s: another program has the file open. Close that program, or wait until it is "
                    "done, then try again",
                    name);
            cat->fail_errno = EACCES;
            return BD_ERR_IO;
        }
        return bd_fail(cat, BD_ERR_LOCKED,
                       "%s is in use by another BRODALF command or window. Wait for it to finish, or stop it, and try again.", name);
    case BD_PF_NEEDS_KEY: return bd_fail(cat, BD_ERR_PASSPHRASE, "%s is encrypted; enter its passphrase", name);
    case BD_PF_WRONG_KEY:
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: its header does not fit its passphrase", name);
    case BD_PF_LOG_MISSING:
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_FORMAT,
                       "%s lacks its newest changes: BRODALF was cut short while it was open, and they are in %s-wal, which is not "
                       "beside it. Put that file back beside it if you have it, then open it again",
                       name, name);
    case BD_PF_LOG_FOREIGN:
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_FORMAT,
                       "%s and %s-wal beside it do not belong together: one of the two was put there from somewhere else. Put the "
                       "two back as they were, then open it again",
                       name, name);
    case BD_PF_DAMAGED:
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: %s", name, rep->text);
    case BD_PF_FULL: return bd_fail_io(cat, BD_ERR_IO, ENOSPC, "cannot write %s", name);
    }
    if (say_disk_gone(cat)) return BD_ERR_IO;
    return bd_fail(cat, rc == BD_PF_IO || rc == BD_PF_NO_ACCESS ? BD_ERR_IO : BD_ERR_DB, "%s: %s", name, rep->text);
}

int bd_db_trouble(bd_catalog *cat, const char *what)
{
    bd_pf_report rep;
    if (!cat || !cat->pf) return 0;
    if (bd_pf_damage(cat->pf, &rep)) {
        cat->damaged = 1;
        bd_fail(cat, BD_ERR_DB,
                "%s: the database %s is damaged (%s). Close it and recover it from the newest copy on a backup drive; the files "
                "on the drives are not touched by this",
                what, cat->path, rep.text);
        return 1;
    }
    return say_disk_gone(cat);
}

/* Called as each transaction commits. A transaction that wrote to the
 * main database (the catalog's own tables, not the TEMP ones) is a change
 * to count, however it was made: rows, a DELETE without WHERE (which SQLite
 * runs without the update hook). The callback only reads the connection's
 * state, as the commit hook must. */
static int on_commit(void *ctx)
{
    bd_catalog *cat = ctx;
    if (sqlite3_txn_state(cat->db, "main") != SQLITE_TXN_WRITE) return 0;
    /* Only bookkeeping, and nothing written since it was counted. */
    if (cat->quiet_total >= 0 && sqlite3_total_changes64(cat->db) == cat->quiet_total) return 0;
    cat->changes++;
    return 0;
}

int bd_commit_bookkeeping(bd_catalog *cat, int64_t total)
{
    cat->quiet_total = total;
    int rc = bd_exec(cat, "COMMIT");
    cat->quiet_total = -1;
    return rc;
}

int bd_txn_begin(bd_catalog *cat) { return sqlite3_get_autocommit(cat->db) && bd_exec(cat, "BEGIN") == 0; }

int bd_txn_end(bd_catalog *cat, int began, int ok)
{
    if (!began) return 0;
    if (ok && bd_exec(cat, "COMMIT") == 0) return 0;
    if (!sqlite3_get_autocommit(cat->db)) bd_exec(cat, "ROLLBACK");
    return ok ? -1 : 0;
}

bd_status bd_catalog_try(bd_catalog *cat)
{
    return bd_exec(cat, "BEGIN") == 0 ? BD_OK : bd_fail_db(cat, "try a change");
}

void bd_catalog_try_undo(bd_catalog *cat)
{
    if (!sqlite3_get_autocommit(cat->db)) bd_exec(cat, "ROLLBACK");
}

static int schema_make(bd_catalog *cat)
{
    char created[32];
    snprintf(created, sizeof(created), "%lld", (long long)bd_now_ms());
    if (bd_exec(cat, "BEGIN") != 0) return -1;
    int rc = bd_exec(cat, SCHEMA_SQL) != 0 || bd_exec(cat, TRIGGERS_SQL) != 0 || meta_set(cat, "catalog_uuid", cat->uuid) != 0 ||
             meta_set(cat, "schema_version", BD_STR(BD_SCHEMA_VERSION)) != 0 || meta_set(cat, "created_ms", created) != 0 ||
             bd_line_begin(cat, bd_pf_header(cat->pf), "created") != 0;
    if (rc || bd_exec(cat, "COMMIT") != 0) {
        bd_fail_db(cat, "cannot create the database's tables");
        bd_exec(cat, "ROLLBACK");
        return -1;
    }
    return 0;
}

/* The connection of a file just opened, made ready: its tables checked (made
 * in a new file), the header set again when a cut left it behind, and the
 * TEMP tables. recovered: changes came from a log a crash left. */
static bd_status open_db(bd_catalog *cat, int recovered)
{
    char v[64] = "";
    cat->db = bd_pf_db(cat->pf);
    sqlite3_commit_hook(cat->db, on_commit, cat);
    /* SQLite's scratch data stays in memory: the TEMP tables below (drives
     * plugged in, files in use, a restore's conflicts), sorting and temporary
     * indexes. Set before the first TEMP table, as changing it later would
     * drop them. Up to 64 MB of pages are kept in memory. */
    if (bd_exec(cat, "PRAGMA foreign_keys=ON; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-65536;") != 0)
        return bd_fail_db(cat, "cannot configure database");
    const bd_dbheader *h = bd_pf_header(cat->pf);
    bd_id_text(h->catalog_id, cat->uuid);
    if (h->number == 0 && scalar(cat, "SELECT COUNT(*) FROM main.sqlite_schema") == 0 && schema_make(cat) != 0) return BD_ERR_DB;
    if (!meta_get(cat, "schema_version", v, sizeof(v)) || strcmp(v, BD_STR(BD_SCHEMA_VERSION)) != 0) {
        if (bd_pf_damage(cat->pf, NULL)) return bd_fail_db(cat, "cannot open the database");
        return bd_fail(cat, BD_ERR_FORMAT, OTHER_VERSION, cat->path);
    }
    if (!meta_get(cat, "catalog_uuid", v, sizeof(v)) || strcmp(v, cat->uuid) != 0) {
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: its header is of another database than what is in it", cat->path);
    }
    if (bd_line_header(cat) != 0) return bd_fail_db(cat, "cannot read which line of the database this is");
    if (cat->have_key || (h->flags & BD_DBH_ENCRYPTED)) bd_no_crash_dumps_of_memory();
    /* What opening notes is lost in a cut with no harm: the next opening
     * notes it again. */
    int lazy = bd_pf_lazy(cat->pf, 1);
    /* A job that never finished was cut short: one BRODALF at a time has the
     * database open for writing, so nothing is running now. (A reader keeps
     * that to itself.) */
    bd_jobs_opened(cat);
    if (scalar(cat, "SELECT EXISTS(SELECT 1 FROM jobs WHERE status='running' AND finished_ms IS NULL)") > 0 &&
        bd_exec(cat, "UPDATE jobs SET status='stopped' WHERE status='running' AND finished_ms IS NULL") != 0)
        return bd_fail_db(cat, "cannot open the database");
    if (!cat->recovering) bd_keys_opened(cat);
    int64_t before = cat->changes;
    /* Lines BRODALF now leaves out by default reach a saved list. */
    bd_skip_list_upgrade(cat);
    /* Those count; what came before does not. Nor is it known whether what a
     * crash left was counted: it is, again. */
    cat->numbered = before - (recovered != 0);
    bd_pf_lazy(cat->pf, lazy);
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
                     /* During a backup: the drives it writes to. */
                     "CREATE TEMP TABLE IF NOT EXISTS bk_dests(media_id INTEGER PRIMARY KEY, secondary INTEGER NOT NULL);") != 0 ||
        bd_drives_now_fill(cat) != 0)
        return bd_fail_db(cat, "cannot create session tables");
    bd_refresh_uncounted(cat);
    return BD_OK;
}

/* ---- Counting what changed ------------------------------------------------ */

int64_t bd_catalog_revision(bd_catalog *cat)
{
    char v[32];
    return cat && cat->db && meta_get(cat, "revision", v, sizeof(v)) ? atoll(v) : 0;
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

int bd_catalog_unsaved(bd_catalog *cat) { return cat && cat->db && !cat->reading && cat->changes != cat->numbered; }

void bd_catalog_mark_changed(bd_catalog *cat)
{
    if (cat) cat->changes++;
}

void bd_catalog_noted(bd_catalog *cat, int64_t before)
{
    if (before == cat->numbered) cat->numbered = cat->changes;
}

bd_status bd_catalog_save(bd_catalog *cat)
{
    if (!cat || !cat->db) return BD_ERR_INVALID;
    if (cat->reading) return BD_OK;
    bd_pf_report rep;
    /* Another thread's transaction is open: its changes are counted by the
     * next save, and what was committed is on the disk. */
    if (cat->changes != cat->numbered && sqlite3_get_autocommit(cat->db)) {
        if (cat->read_only) return bd_fail_io(cat, BD_ERR_IO, cat->read_only, "cannot save %s", cat->path);
        bd_media_seen_saving(cat); /* the drives plugged in are seen as it is saved */
        char n[32], id[37], when[32];
        snprintf(n, sizeof(n), "%lld", (long long)(bd_catalog_revision(cat) + 1));
        bd_uuid_v4(id);
        snprintf(when, sizeof(when), "%lld", (long long)bd_now_ms());
        /* Not flushed on its own: after a cut, a database whose last changes
         * may have no number gets one (open_db). */
        int lazy = bd_pf_lazy(cat->pf, 1);
        int64_t counted = cat->changes;
        int rc = bd_exec(cat, "BEGIN IMMEDIATE");
        if (rc == 0) {
            counted = cat->changes;
            rc = meta_set(cat, "revision", n) != 0 || meta_set(cat, "save_id", id) != 0 || meta_set(cat, "saved_ms", when) != 0 ||
                 bd_exec(cat, "COMMIT") != 0;
            if (rc) {
                bd_fail_db(cat, "cannot save the database");
                bd_exec(cat, "ROLLBACK");
            }
        } else {
            bd_fail_db(cat, "cannot save the database");
        }
        bd_pf_lazy(cat->pf, lazy);
        if (rc) return cat->fail_errno ? BD_ERR_IO : BD_ERR_DB;
        cat->numbered = counted + 1; /* and the commit of the number */
        bd_line_header(cat);
    }
    int rc = bd_pf_flush(cat->pf, &rep);
    return rc == BD_PF_OK ? BD_OK : fail_pf(cat, rc, &rep, cat->path);
}

const char *bd_save_failed_words(bd_status s)
{
    (void)s;
    return "the catalog could not be saved";
}

/* The folder path is in, with the separator; "." for none. malloc'd. */
static char *folder_of(const char *path)
{
    char *dir = bd_strdup(path);
    if (!dir) return NULL;
    char *slash = strrchr(dir, '/');
#ifdef _WIN32
    char *back = strrchr(dir, '\\');
    if (back && (!slash || back > slash)) slash = back;
#endif
    if (slash) slash[1] = '\0';
    else snprintf(dir, strlen(dir) + 1, ".");
    return dir;
}

/* What a job may add before its changes are folded into the file. */
#define ROOM_FOR_CHANGES ((int64_t)4 << 20)

bd_status bd_catalog_can_write(bd_catalog *cat)
{
    if (!cat || !cat->db || !cat->path) return BD_ERR_INVALID;
    if (cat->read_only) return bd_fail_io(cat, BD_ERR_IO, cat->read_only, "cannot save the database at %s", cat->path);
    if (cat->reading || !cat->pf) return BD_OK;
    bd_stat_t st;
    if (bd_stat(cat->path, &st) != 0 && say_disk_gone(cat)) return BD_ERR_IO;
    int e = bd_pf_ready(cat->pf);
    return e ? bd_fail_io(cat, BD_ERR_IO, e, "cannot save the database at %s", cat->path) : BD_OK;
}

bd_status bd_catalog_can_save(bd_catalog *cat)
{
    bd_status s = bd_catalog_can_write(cat);
    if (s != BD_OK || cat->reading) return s;
    char *dir = folder_of(cat->path);
    if (!dir) return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    int64_t total = 0, free_bytes = -1;
    int known = bd_disk_space(dir, &total, &free_bytes) == 0 && free_bytes >= 0;
    free(dir);
    if (known && free_bytes < ROOM_FOR_CHANGES) {
        char a[32], b[32];
        bd_size_text(ROOM_FOR_CHANGES, a, sizeof(a));
        bd_size_text(free_bytes, b, sizeof(b));
        return bd_fail_io(cat, BD_ERR_IO, ENOSPC, "cannot save the database at %s: it needs about %s free there, and only %s is",
                          cat->path, a, b);
    }
    return BD_OK;
}

/* ---- Creating ------------------------------------------------------------- */

bd_status bd_catalog_create(const char *path, bd_catalog **out)
{
    *out = NULL;
    bd_stat_t st;
    open_error_clear();
    if (bd_stat(path, &st) == 0) {
        snprintf(g_open_error, sizeof(g_open_error), "%s already exists", path);
        return BD_ERR_EXISTS;
    }
    bd_catalog *cat = catalog_alloc(path);
    if (!cat) return BD_ERR_NOMEM;
    bd_status s = take_lock(cat, 0);
    if (s != BD_OK) return fail_open(cat, s, 0);
    bd_dbheader h;
    memset(&h, 0, sizeof(h));
    char id[37];
    bd_uuid_v4(id);
    bd_id_bytes(id, h.catalog_id);
    bd_uuid_v4(id);
    bd_id_bytes(id, h.line_id);
    bd_uuid_v4(id);
    bd_id_bytes(id, h.save_id);
    h.saved_ms = bd_now_ms();
    bd_pf_report rep;
    int rc = bd_pf_create(path, &h, NULL, &rep);
    if (rc != BD_PF_OK) {
        if (rc == BD_PF_NO_ACCESS || rc == BD_PF_IO) {
            /* In the system's words. */
            errno = 0;
            FILE *f = bd_fopen_new(path);
            int e = errno;
            if (f) {
                fclose(f);
                bd_remove(path);
            } else if (e) {
                return fail_open(cat, bd_fail_io(cat, BD_ERR_IO, e, "cannot write %s", path), 1);
            }
        }
        return fail_open(cat, fail_pf(cat, rc, &rep, path), 1);
    }
    rc = bd_pf_open(path, NULL, BD_PF_LOCK_ELSEWHERE, &cat->pf, &rep);
    s = rc == BD_PF_OK ? open_db(cat, 0) : fail_pf(cat, rc, &rep, path);
    if (s == BD_OK) {
        bd_catalog_mark_changed(cat);
        s = bd_catalog_save(cat);
    }
    if (s != BD_OK) {
        s = fail_open(cat, s, 1);
        bd_remove(path);
        return s;
    }
    *out = cat;
    return BD_OK;
}

bd_status bd_catalog_remove_empty(const char *path)
{
    bd_catalog *cat = NULL;
    bd_status s = bd_catalog_open(path, &cat);
    if (s != BD_OK) return s;
    int64_t n = scalar(cat, "SELECT (SELECT COUNT(*) FROM sources)+(SELECT COUNT(*) FROM media)");
    /* Removed before the lock goes, so not one another BRODALF put
     * something in meanwhile. */
    s = n != 0 ? BD_ERR_INVALID : BD_OK;
    close_db(cat);
    if (s == BD_OK && bd_remove(path) != 0) s = BD_ERR_IO;
    bd_catalog_close(cat);
    return s;
}

/* ---- Opening -------------------------------------------------------------- */

int bd_catalog_file_needs_passphrase(const char *path)
{
    bd_dbheader h;
    return bd_dbh_read(path, &h) == BD_DBH_OK && (h.flags & BD_DBH_ENCRYPTED);
}

int bd_catalog_file_has_recovery_key(const char *path)
{
    bd_dbheader h;
    return bd_dbh_read(path, &h) == BD_DBH_OK && (h.flags & BD_DBH_ENCRYPTED) && (h.flags & BD_DBH_HAS_RECOVERY);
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

/* The file at path gave no header of ours: what it is instead. */
static bd_status fail_header(bd_catalog *cat, const char *path, int why)
{
    uint8_t b[16];
    FILE *f = bd_fopen_own(path);
    int e = errno;
    if (!f) {
        bd_stat_t st;
        if (bd_stat(path, &st) != 0) return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path);
        return bd_fail_io(cat, BD_ERR_IO, e, "cannot open %s", path);
    }
    size_t n = fread(b, 1, sizeof(b), f);
    int unread = ferror(f);
    fclose(f);
    if (unread || why == BD_DBH_CANNOT_READ) {
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_IO, "cannot read %s", path);
    }
    int ours = memcmp(b, "BRODALF\x1a", n < 8 ? n : 8) == 0;
    if (why == BD_DBH_OTHER_FORMAT && n == sizeof(b)) return bd_fail(cat, BD_ERR_FORMAT, OTHER_VERSION, path);
    /* Damaged rather than some other file: it is empty, it starts as a
     * catalog does, or it is named as one. */
    if (n && !ours && !named_as_catalog(path)) return bd_fail(cat, BD_ERR_FORMAT, "%s is not a BRODALF database", path);
    cat->damaged = 1;
    return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: %s", path,
                   n == 0      ? "it is empty"
                   : n < 16    ? "it ends early, as a file cut short does"
                   : !ours     ? "it does not start as a BRODALF database does"
                               : "its beginning is not what BRODALF wrote");
}

/* The master key that secret (the passphrase, or the recovery key) opens. */
static bd_status unlock_header(bd_catalog *cat, const bd_dbheader *h, const char *path, const char *secret, int recovery, uint8_t key[32])
{
    if (!secret) return bd_fail(cat, BD_ERR_PASSPHRASE, "%s is encrypted; enter its passphrase", path);
    if (recovery && !(h->flags & BD_DBH_HAS_RECOVERY)) return bd_fail(cat, BD_ERR_PASSPHRASE, "%s has no recovery key", path);
    int rc = recovery ? bd_unwrap_recovery_block(secret, h->recovery_block, key) : bd_unwrap_key_block(secret, h->key_block, key);
    if (rc == 0) return BD_OK;
    if (rc == -1) return bd_fail(cat, BD_ERR_NOMEM, "not enough memory to derive the key");
    if (rc == -2) {
        cat->damaged = 1;
        return bd_fail(cat, BD_ERR_FORMAT, "%s: " BD_KEY_BLOCK_BAD, path);
    }
    return bd_fail(cat, BD_ERR_PASSPHRASE, "wrong %s for %s", recovery ? "recovery key" : "passphrase", path);
}

/* The file at cat->path; key: when it is encrypted. */
static bd_status open_pf(bd_catalog *cat, const uint8_t *key)
{
    bd_pf_report rep;
    int rc = BD_PF_NO_ACCESS;
    if (!cat->reading && !cat->read_only) {
        rc = bd_pf_open(cat->path, key, BD_PF_LOCK_ELSEWHERE, &cat->pf, &rep);
        /* The folder can be written and the file cannot. */
        if (rc == BD_PF_NO_ACCESS) cat->read_only = EACCES;
    }
    if (rc == BD_PF_NO_ACCESS) rc = bd_pf_open(cat->path, key, BD_PF_READ | BD_PF_SCRATCH, &cat->pf, &rep);
    if (rc != BD_PF_OK) return fail_pf(cat, rc, &rep, cat->path);
    return open_db(cat, rep.recovered && !cat->reading && !cat->read_only);
}

static bd_status open_with_secret_at(const char *path, const char *secret, int recovery, int reading, bd_catalog **out)
{
    bd_catalog *cat = catalog_alloc(path);
    if (!cat) return BD_ERR_NOMEM;
    cat->reading = reading;
    bd_stat_t st;
    /* Nothing there: no lock file is left beside a name that has none. */
    if (bd_stat(path, &st) != 0) return fail_open(cat, bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path), 0);
    bd_status s = reading ? BD_OK : take_lock(cat, 1);
    if (s != BD_OK) return fail_open(cat, s, 0);
    bd_dbheader h;
    int d = bd_dbh_read(path, &h);
    if (d != BD_DBH_OK) return fail_open(cat, fail_header(cat, path, d), 1);
    if (h.flags & BD_DBH_PACKED)
        return fail_open(cat, bd_fail(cat, BD_ERR_FORMAT,
                                      "%s is a copy of a database, as BRODALF puts one on each drive: recover it to a new database", path), 1);
    if (h.flags & BD_DBH_ENCRYPTED) {
        uint8_t key[32];
        s = unlock_header(cat, &h, path, secret, recovery, key);
        if (s == BD_OK) bd_catalog_set_key(cat, key);
        bd_wipe(key, sizeof(key));
    }
    if (s == BD_OK) s = open_pf(cat, cat->have_key ? cat->key : NULL);
    if (s != BD_OK) return fail_open(cat, s, 1);
    bd_media_note_cut_copies(cat);
    *out = cat;
    return BD_OK;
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

/* On Linux and macOS a file is given its name, never over another, by a
 * second name (link) and then the first one removed: a power cut or a
 * crash between the two leaves the database with the name it was made under
 * as its second one. That name, and only that, is removed here (a reader
 * leaves it, and reads). 1 when the file has no other second name. */
static int own_second_name(const char *at, int drop)
{
    char *name = bd_sprintf("%s.new", at);
    int own = name && bd_same_file(at, name) == 1;
    if (own && drop) bd_remove(name);
    free(name);
    return own && (drop ? bd_file_names(at) == 1 : bd_file_names(at) == 2);
}

/* A database reached by a link is opened where the link leads, so its
 * lock and its log are the real file's, and a command by another name finds
 * it in use. One with a second name (a hard link) is not opened: turning
 * encryption on writes a new file, and the two names would part (full pass
 * 0.23.0, U102). */
static bd_status open_with_secret(const char *path, const char *secret, int recovery, int reading, bd_catalog **out)
{
    *out = NULL;
    open_error_clear();
    char *real = link_followed(path);
    const char *at = real ? real : path;
    int own = bd_file_names(at) > 1 && own_second_name(at, !reading);
    if (!own && bd_file_names(at) > 1) {
        snprintf(g_open_error, sizeof(g_open_error),
                 "%s has a second name (a hard link): a change of its encryption would give each name a database of its own. "
                 "Copy it to a file of its own and open that one; nothing was changed",
                 path);
        free(real);
        return BD_ERR_INVALID;
    }
    bd_status s = open_with_secret_at(at, secret, recovery, reading, out);
    free(real);
    return s;
}

bd_status bd_catalog_open(const char *path, bd_catalog **out) { return open_with_secret(path, NULL, 0, 0, out); }

bd_status bd_catalog_open_with(const char *path, const char *passphrase, bd_catalog **out)
{
    return open_with_secret(path, passphrase, 0, 0, out);
}

bd_status bd_catalog_open_with_recovery(const char *path, const char *recovery_key, bd_catalog **out)
{
    return open_with_secret(path, recovery_key ? recovery_key : "", 1, 0, out);
}

bd_status bd_catalog_open_read(const char *path, const char *secret, int recovery, bd_catalog **out)
{
    return open_with_secret(path, secret, recovery, 1, out);
}

int bd_catalog_lost(bd_catalog *cat)
{
    char top[1024];
    return cat && cat->pf && !cat->reading && (bd_disk_gone(cat->path, top, sizeof(top)) || !bd_pf_there(cat->pf));
}

int bd_catalog_damaged(bd_catalog *cat)
{
    return cat && cat->pf && bd_pf_damage(cat->pf, NULL) && bd_db_trouble(cat, "BRODALF cannot go on");
}

bd_status bd_catalog_recovered(const char *path, const uint8_t *key)
{
    bd_catalog *cat = catalog_alloc(path);
    if (!cat) return BD_ERR_NOMEM;
    cat->recovering = 1;
    if (key) bd_catalog_set_key(cat, key);
    bd_status s = take_lock(cat, 0);
    if (s != BD_OK) return fail_open(cat, s, 0);
    if ((s = open_pf(cat, key)) != BD_OK) return fail_open(cat, s, 1);
    char v[8];
    /* A copy on an encrypted drive is sealed also when the database it is of
     * was not: that is as the person had it. */
    if (key && bd_setting_get(cat, "encrypt_catalog", v, sizeof(v)) && strcmp(v, "0") == 0) s = bd_catalog_set_file_encrypted(cat, 0);
    /* The jobs that ran as the copy was made, the making of it too, were not
     * cut short. */
    if (s == BD_OK && bd_exec(cat, "DELETE FROM jobs_open") != 0) s = bd_fail_db(cat, "forget the jobs that ran");
    /* No number of its own yet: it is the save it was copied from. */
    if (s == BD_OK && bd_line_new(cat, bd_catalog_revision(cat), "recovered") != 0) s = bd_fail_db(cat, "begin a new line of the database");
    cat->numbered = cat->changes;
    if (s != BD_OK) return fail_open(cat, s, 1);
    catalog_free(cat, 1);
    return BD_OK;
}

bd_status bd_catalog_reopen(bd_catalog *cat)
{
    if (!cat || !cat->path) return BD_ERR_INVALID;
    /* Looked at first: while its disk is away the catalog stays as it is. */
    bd_stat_t st;
    if (bd_stat(cat->path, &st) != 0) {
        if (say_disk_gone(cat)) return BD_ERR_IO;
        return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", cat->path);
    }
    /* With the key the file had, also when the passphrase is forgotten since
     * (bd_catalog_lock_key). */
    uint8_t key[32];
    int sealed = cat->pf && bd_pf_key(cat->pf, key);
    if (cat->pf) {
        cat->numbered = cat->changes; /* nothing is written to what was gone */
        close_db(cat);
        if (cat->lock) bd_catalog_lock_release(cat->lock, cat->lock_path);
        cat->lock = NULL;
    }
    cat->damaged = cat->fail_errno = 0;
    char was[sizeof(cat->uuid)];
    snprintf(was, sizeof(was), "%s", cat->uuid);
    bd_status s = take_lock(cat, 0);
    if (s == BD_OK) {
        s = open_pf(cat, sealed ? key : NULL);
        if (s == BD_OK && strcmp(was, cat->uuid) != 0)
            s = bd_fail(cat, BD_ERR_NOT_FOUND, "%s is another database now than the one that was open", cat->path);
        if (s != BD_OK && cat->pf) close_db(cat);
        if (s != BD_OK) {
            bd_catalog_lock_release(cat->lock, cat->lock_path);
            cat->lock = NULL;
        }
    }
    bd_wipe(key, sizeof(key));
    if (s == BD_OK) bd_media_note_cut_copies(cat);
    return s;
}

bd_status bd_catalog_keep_in_memory(bd_catalog *cat)
{
    if (!cat || !cat->pf) return BD_ERR_INVALID;
    if (cat->reading) return BD_OK;
    uint8_t key[32];
    int sealed = bd_pf_key(cat->pf, key);
    close_db(cat); /* what cannot be folded into the file stays in the log, and is read from there */
    cat->reading = 1;
    bd_status s = open_pf(cat, sealed ? key : NULL);
    bd_wipe(key, sizeof(key));
    return s;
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
