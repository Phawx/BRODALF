#ifndef BD_INTERNAL_H
#define BD_INTERNAL_H

#include "brodalf.h"
#include "platform.h"
#include "sqlite3.h"

#include <stdarg.h>
#include <stdio.h>

#define BD_HASH_HEX_LEN 64
#define BD_MEDIA_DIR "BRODALF"
#define BD_MEDIA_FILE "BRODALF.media"
#define BD_VERSIONS_DIR ".versions"
#define BD_TMP_MARKER ".brodalf-tmp"

struct bd_catalog {
    sqlite3 *db;
    char *path;       /* the .brodalf file */
    char *lock_path;
    void *lock;       /* bd_catalog_lock_take's handle while this catalog holds the lock */
    char *work_path;  /* unpacked SQLite working copy (a plain catalog) */
    char *owner_path; /* work_path + ".owner": names the process the working copy belongs to */
    /* An encrypted catalog is unpacked into memory, never to the disk:
     * cat->db is then an in-memory database (sqlite3_deserialize), and
     * work_path and owner_path name files that are not there. */
    int in_memory;
    void *owner;      /* bd_work_owner_begin's handle */
    char uuid[37];
    char err[1024];
    bd_progress_fn progress;
    void *progress_ctx;
    int64_t progress_last_ms;
    const char *prog_phase;
    char prog_current[512];
    int64_t prog_files, prog_files_total, prog_bytes, prog_bytes_total;
    int64_t prog_file_bytes, prog_file_total;
    uint8_t key[32];  /* master key while unlocked */
    int have_key;
    volatile long cancel; /* bd_catalog_cancel was called */
    /* Changes since the file was last written: changes counts commits that
     * wrote to the main database (the commit hook) and calls of
     * bd_catalog_mark_changed; saved_changes is what it was at the last
     * save that worked (or at open, when opening changed nothing). */
    int64_t changes, saved_changes;
    int open_upgraded; /* opening changed the database (schema upgrade, fix-ups) */
    int order_known; /* no version is of unknown order (bd_order_from_copies) */
    int skip_defaults_added; /* lines bd_skip_list_upgrade added, not yet told */
    /* changes right after bd_media_record_catalog_copies wrote to a saved
     * database (0: not so): while nothing else changed, the database copies
     * on the drives are still of the database as it is. */
    int64_t copies_noted_at;
    /* Set by bd_catalog_copy_to_media while it puts the database on a drive
     * where nothing fits (less free than the space kept free on every drive
     * for the database's copies): bd_app_to_media then leaves BRODALF's own
     * program out, which would only take that room (critique 0.25.0, W12). */
    int app_no_room;
    /* The last bd_catalog_copy_to_media failed before it wrote anything to
     * the drive: the database on this PC could not be saved. */
    int copy_not_saved;
    /* The same for every such note and for the readings taken as a drive
     * is plugged in (bd_catalog_noted): while nothing else changed,
     * bd_catalog_save_changes has nothing it needs to save. */
    int64_t noted_at;
    int failure_noted; /* a failed copy of the database is noted, not yet saved */
    /* What the views worked out, kept while nothing changes (pass.c), and
     * how many of the connection's changes were BRODALF's own notes for a
     * view, which change no answer (bd_memo_key). */
    struct bd_memo *memo;
    struct bd_survey *survey; /* survey.c */
    int64_t memo_own, memo_rolled; /* rolled: transactions taken back */
    /* The history (history.c): how many jobs run now, the one that began
     * last (bd_job), whether it changed a file since the last commit, and
     * the job said instead for now (bd_history_as). */
    int jobs_open, job_changes;
    int64_t job_top, job_as;
    struct bd_dirty *dirty; /* files changed since the last commit (facts.c) */
    struct bd_facts *facts; /* what follows for each kind of file, as things are now (facts.c) */
    /* temp.same_now is as bd_same_contents filled it when bd_memo_key was
     * same_key - 1 (same_key 0: it did not); same_any 0: it is empty. */
    int64_t same_key;
    int same_any;
    int substitutes; /* files read from a shadow copy now (temp.substitute) */
    /* The disks of the backup roots, read once while the catalog is open
     * (scan.c, by the volume each root is on). */
    struct disk_seen *disks_seen;
    size_t n_disks_seen;
    /* With defer_bookkeeping (bd_catalog_defer_bookkeeping), a commit that
     * wrote only bookkeeping (bd_commit_bookkeeping) is no change to save
     * of its own: quiet_changes counts those, quiet_saved is what it was
     * at the last save that worked; quiet_total is what
     * sqlite3_total_changes64 must be for the commit under way to be one
     * (-1: none is). */
    int defer_bookkeeping;
    int64_t quiet_changes, quiet_saved, quiet_total;
    /* Opening: the failure under way is about the file itself (it is
     * damaged or cut short), for bd_open_damaged; and what opening did
     * that the person should be told (bd_catalog_open_note). */
    int damaged;
    const char *open_note;
    /* The file at path is one this process saved there (a save of it
     * reached its name), so a save may replace it even on a volume that
     * needs a check (bd_needs_check); and the files a save set aside there
     * (<path>.kept1 ...) have been looked for and removed, once it was
     * checked. */
    int path_ours, kept_cleared;
    /* Jobs cut short (jobcut.c): the jobs running now that leave
     * "<catalog file>.job" while they run, and those a marker left there
     * said were cut short, until bd_catalog_job_cut_seen. Under jobs_lock
     * (NULL if the system gave none: then unlocked). */
    struct bd_job_running *jobs_running;
    size_t n_jobs_running;
    /* Jobs that ended while what they did waited to be saved: still named
     * in the marker until a save of the catalog has it (critique 0.22.0,
     * 7), oldest first. */
    struct bd_job_running *jobs_ended;
    size_t n_jobs_ended;
    bd_job_cut *jobs_cut;
    size_t n_jobs_cut;
    struct bd_mutex *jobs_lock;
    char *job_path;
    int job_mark_logged; /* a marker that could not be written or removed was logged */
    /* The marker at job_path is one this process wrote: on a volume that
     * needs a check (bd_needs_check) only such a one is replaced or
     * removed. */
    int job_ours;
    int job_private; /* the catalog file is encrypted: the marker names nothing in plain text (jobcut.c) */
    /* The last failure came from a disk that is full, read-only or refused
     * the write (the errno; 0: some other failure), for
     * bd_catalog_failed_on_disk. */
    int fail_errno;
    /* Opened from a folder that cannot be written (read-only, or no
     * permission): no lock taken, and nothing is ever saved
     * (bd_catalog_read_only). The errno the lock met, else 0. */
    int read_only;
    /* The room half-written files took on a drive, as the backup preview
     * counted it (fix check 0.24.0, U08), with the drive's free room then:
     * counted again once that changed. media_id 0: none. */
    struct { int64_t media_id, free_bytes, bytes; } left_seen[4];
    int left_seen_next;
    /* How often a list could not be read to its end (bd_row), and why the
     * last time. */
    int64_t reads_failed;
    char read_err[512];
    int read_errno; /* fail_errno of it */
};

/* Commit the open transaction. When the catalog defers bookkeeping and
 * sqlite3_total_changes64 is still total (the caller's count once it wrote
 * its bookkeeping and nothing else), the commit is no change to save of its
 * own; it goes with the next save (bd_catalog_save_all). 0, or -1. */
int bd_commit_bookkeeping(bd_catalog *cat, int64_t total);

/* Step q to its next row: 1 there is one; 0 none is left, or the database
 * could not be read on (its working copy damaged, a disk that is full or
 * gives errors, out of memory). That is no end of the list: it is counted
 * in cat->reads_failed, so what went through a list with bd_row can tell
 * (bd_rows_ok), and the program at the end of anything (bd_catalog_read_failed). */
int bd_row(bd_catalog *cat, sqlite3_stmt *q);
/* s, or when it is BD_OK and a list could not be read to its end since
 * cat->reads_failed was before: BD_ERR_DB, with why as the error. */
bd_status bd_rows_ok(bd_catalog *cat, int64_t before, bd_status s);
/* For what failed: the read that did not go on since then, or else (no
 * memory, a query that cannot begin) what, as bd_fail_db says it. */
bd_status bd_rows_failed(bd_catalog *cat, int64_t before, const char *what);

/* Record an error message on the catalog and return status. */
bd_status bd_fail(bd_catalog *cat, bd_status status, const char *fmt, ...);
bd_status bd_fail_db(bd_catalog *cat, const char *what);
/* As bd_fail, with ": <why>" after the message, in plain words from the
 * errno e (a full or read-only disk, no permission), and e kept for
 * bd_catalog_failed_on_disk when it is one of those. */
bd_status bd_fail_io(bd_catalog *cat, bd_status status, int e, const char *fmt, ...);
/* Plain words for an errno met writing: "the disk is full", "the disk is
 * read-only", ... (buf for an errno with no words of its own). */
const char *bd_io_words(int e, char *buf, size_t cap);
/* 1 if e is a disk that is full or read-only, or a write refused. */
int bd_io_on_disk(int e);
/* The room BRODALF's own half-written files take on a plugged-in drive
 * whose free room is free_bytes: room a backup short of it frees first
 * (backup.c; fix check 0.24.0, U08). */
int64_t bd_leftover_room(bd_catalog *cat, int64_t media_id, int64_t free_bytes);
/* The name of the SQLite layer that writes a working copy's log in large
 * pieces (walbuf.c), or NULL for SQLite's own. */
const char *bd_walbuf_vfs(void);
void bd_logf(bd_log_fn log, void *ctx, const char *fmt, ...);
/* Says how many copies on a drive have a full path over BD_LONG_PATH
 * characters (bd_media_long_paths), if any; label names the drive when a
 * backup writes to more than one. */
void bd_log_long_paths(bd_log_fn log, void *log_ctx, int64_t n, const char *label);

char *bd_strdup(const char *s);
char *bd_sprintf(const char *fmt, ...);
/* Join with '/' (platform functions accept either separator). */
char *bd_path_join(const char *a, const char *b);
/* Directory part of a '/'-joined relative path ("" if none). */
char *bd_rel_dirname(const char *rel);
const char *bd_rel_basename(const char *rel);

/* Hash a file with BLAKE3. If copy_to is non-NULL the bytes are also written
 * there. hex_out receives 64 hex chars plus NUL. 0 on success; on failure
 * -1 for read errors, -2 for write errors, -4 when the job was cancelled
 * (checked between blocks). */
/* A text's key: 32 hex digits of its BLAKE3 hash, where the text itself is
 * not to be kept. */
void bd_text_key(const char *text, char out[33]);
int bd_hash_file(const char *path, FILE *copy_to, char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out);

/* Like bd_hash_file, but the source can be a sealed (encrypted) file when
 * src_key is set, and the copy is sealed when dst_key is set. The hash is
 * always of the plaintext. -3 means the sealed source is damaged or was
 * sealed with another key. After -2, errno says why the write failed. */
int bd_hash_copy(const char *path, const uint8_t *src_key, FILE *copy_to, const uint8_t *dst_key,
                 char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out);
/* bd_hash_copy with no copy made, of the file as the drive holds it: what
 * the system cached of it is dropped first (bd_fopen_uncached). */
int bd_hash_copy_fresh(const char *path, const uint8_t *src_key, char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out);

/* Read a plain file once and write it to n copies at the same time (one
 * writer thread each for a big file), sealing copy i when dst_keys[i] is
 * set. The hash is of the file. A copy that cannot be written gets
 * failed[i] = 1 and the others carry on; sizes[i] is what copy i got.
 * 0 when the file was read to the end (check failed[]), -1 read error,
 * -2 every copy failed, -4 cancelled. */
int bd_hash_copy_multi(const char *path, FILE *const *copy_to, const uint8_t *const *dst_keys, int n,
                       char hex_out[BD_HASH_HEX_LEN + 1], int64_t *sizes, int *failed);
/* The same, where holes[i] set lets plain copy i have holes (bd_sink):
 * the copy reads the same, and the hash is of every byte. holes may be
 * NULL. */
int bd_hash_copy_many(const char *path, FILE *const *copy_to, const uint8_t *const *dst_keys, const int *holes, int n,
                      char hex_out[BD_HASH_HEX_LEN + 1], int64_t *sizes, int *failed);

/* bd_hash_copy to a plain copy that may have holes (bd_file_allow_holes). */
int bd_hash_copy_holes(const char *path, const uint8_t *src_key, FILE *copy_to, char hex_out[BD_HASH_HEX_LEN + 1],
                       int64_t *size_out);

/* Streaming encryption (see crypto.c for the format). */
typedef struct bd_sealer bd_sealer;
typedef struct bd_opener bd_opener;
bd_sealer *bd_seal_begin(FILE *out, const uint8_t key[32]); /* NULL, nothing written: no memory or no random nonce */
int bd_seal_write(bd_sealer *s, const void *data, size_t n); /* 0 or -2 */
int bd_seal_end(bd_sealer *s);                                /* writes the last chunk, frees */
bd_opener *bd_open_begin(FILE *in, const uint8_t key[32]);   /* NULL: not a sealed stream */
long bd_open_read(bd_opener *o, void *buf, size_t cap);       /* bytes, 0 at end, -1 I/O, -3 damaged */
void bd_open_end(bd_opener *o);

/* Write to a file, sealed or not; read likewise. A plain sink with holes
 * set leaves out runs of zeros (BD_HOLE_UNIT bytes at a multiple of it in
 * the file) rather than writing them, so where the file system keeps
 * holes they take no room; bd_sink_end then gives the file its full
 * length. pos and skip are the sink's own. */
typedef struct { FILE *file; bd_sealer *sealer; int holes; int64_t pos, skip; } bd_sink;
typedef struct { FILE *file; bd_opener *opener; } bd_source;
int bd_sink_write(bd_sink *k, const void *data, size_t n);
int bd_sink_end(bd_sink *k); /* 0 or -2 */
#define BD_HOLE_UNIT 65536
/* Tests only: a sink (sealed or not) takes no bytes past this offset in its
 * file, as on a full or failing disk; 0: no limit. */
extern int64_t bd_test_write_fail_at;
long bd_source_read(bd_source *k, void *buf, size_t cap);

/* Tests only: pretend every drive has this much free space (-1: ask it). */
extern int64_t bd_test_free_bytes;
/* Tests only: a drive test writes test files of this many bytes (0: 1 GiB). */
extern int64_t bd_test_drive_test_file_bytes;
/* Tests: folders take no room on a drive (the made-up disks of tests/hw_hook.c
 * count files alone). */
extern int bd_test_folders_free;
/* Tests only: one more folder whose folders bd_media_find_any looks in,
 * as it looks in /mnt (POSIX). */
extern const char *bd_test_mounts;
/* Tests only: every drive's allocation unit is this many bytes (0: ask
 * the file system). */
extern int64_t bd_test_cluster_bytes;
/* Tests only: a backup saves the catalog between batches this often (ms;
 * 0: every 5 minutes). */
extern int64_t bd_test_save_every_ms;
/* Tests only: how long a backup waits for a database that cannot be written
 * (its disk full) to take writes again (ms). */
extern int bd_test_db_wait_ms;
/* Tests only: an encrypted catalog is unpacked to the temp folder as 0.10.1
 * and earlier did, to write and read files the way they did. */
extern int bd_test_work_on_disk;
/* Tests and the benchmark: a working copy opened as before 0.16, with
 * SQLite's own page cache and its log written page by page (walbuf.c off). */
extern int bd_test_plain_sqlite;
/* Tests only: every drive's file system has this name, and with
 * bd_test_fat_limit > 0 a FAT drive holds files up to that many bytes
 * (instead of 4 GiB less one). */
extern const char *bd_test_fs_name;
extern int64_t bd_test_fat_limit;
/* The biggest file (as stored, sealing included) the drive can hold, or -1
 * for no known limit; root is where it is plugged in, or NULL. */
int64_t bd_drive_file_limit(bd_catalog *cat, int64_t media_id, const char *root);

/* SQL: the place a drive stands for. Each separate physical drive is a
 * place of its own (its disk, BD_SQL_DISK: two folders or partitions on one
 * disk are one place). Its "kept in" text (bd_media_set_location) is only a
 * note for you and never merges two separate drives into one place: places
 * are distinct drives (UX review 0.19.0, 3; critique 0.21.0, 15). A cloud
 * account left in a catalog by BRODALF 0.3.0 is a place of its own, so the
 * copies it holds still count the way they did. Places are never counted
 * above the copies they come from (BD_SQL_PLACES_CAP). */
#define BD_SQL_PLACE(m)                                                                                     \
    "(CASE WHEN " m ".kind<>'drive' THEN 'cloud:'||" m ".id ELSE 'disk:'||" BD_SQL_DISK(m ".id") " END)"
/* SQL: a copy counts toward the copies you want, unless its drive is
 * marked lost or broken (bd_media_mark_lost) or is an extra place for
 * starred files (a Dropbox folder, a share): those are a second line, not
 * one of the N full sets. */
#define BD_SQL_COUNTS_MEDIA(mid) \
    "NOT EXISTS(SELECT 1 FROM temp.drive_now dn WHERE dn.media_id=" mid " AND dn.off)"
/* +sd.source_id: the copy's root is looked up only for a drive on some
 * root's disk, not for every copy. */
#define BD_SQL_COUNTS(c) \
    BD_SQL_COUNTS_MEDIA(c ".media_id") \
    " AND NOT EXISTS(SELECT 1 FROM temp.same_disk sd WHERE sd.media_id=" c ".media_id AND +sd.source_id=" \
    "(SELECT sn.source_id FROM versions sv JOIN nodes sn ON sn.id=sv.node_id WHERE sv.id=" c ".version_id))"
/* Nor while it does not count by its disk (temp.uncounted, see
 * bd_refresh_uncounted): its health data says it is failing, its ID is on
 * two disks, it failed a drive test. Nor is a copy counted that is on the
 * same physical disk as its file's backup root (temp.same_disk), as one
 * disk failure would lose both; c must have version_id and media_id. */
/* SQL: the physical disk a hardware reading h (media_hardware, or
 * root_disks) names, or NULL when it says too little to tell. */
#define BD_SQL_HW_KEY(h)                                                                                  \
    "(CASE WHEN length(trim(" h ".serial))>=4 AND trim(" h ".serial,'0 ')<>''"                             \
    " THEN 'd:'||lower(trim(COALESCE(" h ".model,'')))||'|'||upper(trim(" h ".serial))||'|'||COALESCE(" h ".disk_bytes,0) END)"
/* SQL: the physical disk a drive is on, as last read: two drives that are
 * partitions of one disk share it, and count as one copy. A drive whose
 * disk cannot be told is a disk of its own. */
/* SQL: where a drive or backup root is, to tell two that one disk failure
 * would lose together: its physical disk when the disk's serial number
 * can be read; else the volume it is on, by the volume's serial number (two
 * folders on one volume, the case where the disk says nothing about itself,
 * UX review 5). Between the two, a disk that says no serial number but was
 * seen plugged in with another drive (disk_tag): one tag for one disk, two
 * for two disks that share a volume serial (critique 0.23.0, U104, U223).
 * NULL when none can be told. */
#define BD_SQL_VOL_KEY(h)                                                                                     \
    "COALESCE(" BD_SQL_HW_KEY(h) ", " h ".disk_tag, CASE WHEN length(trim(COALESCE(" h ".volume_serial,'')))>=4" \
    " AND trim(" h ".volume_serial,'0- ')<>'' THEN 'v:'||upper(trim(" h ".volume_serial)) END)"
/* SQL: copy c of node n's version is not enough on its drive: it is plain,
 * and n is in a folder that was already set to be encrypted when c was
 * written, or n was moved (or renamed) since the folder was set: moved
 * into it, whatever the age of its copy (U203; critique 0.25.0, 8). The
 * next backup to that drive writes an encrypted copy, which takes the
 * plain one's place in the catalog; the plain file stays on the drive.
 * Plain copies made before the folder was set, of files in it then, stay
 * as they are. */
#define SQL_PLAIN_NOT_ENOUGH(c, n)                                                                       \
    "(" c ".encrypted=0 AND EXISTS(SELECT 1 FROM encrypt_paths ek WHERE ek.source_id=" n ".source_id"     \
    " AND (ek.rel_path='' OR ek.rel_path=" n ".rel_path OR substr(" n ".rel_path,1,length(ek.rel_path)+1)=ek.rel_path||'/')" \
    " AND (ek.after_job<" c ".job OR EXISTS(SELECT 1 FROM past mp WHERE mp.node_id=" n ".id AND mp.rel_path IS NOT NULL AND mp.to_job>ek.after_job))))"

/* Keep knowing a plain file of a version, at path on a drive, that has no
 * record in copies (plain_left; critique 0.26.0, 15). 0, or -1. */
int bd_plain_left_add(bd_catalog *cat, int64_t version_id, int64_t media_id, const char *path);
/* Forget those of a plugged-in drive that are gone from it (deleted by
 * hand); left alone when the drive itself went meanwhile. */
struct bd_store;
void bd_plain_left_check(bd_catalog *cat, struct bd_store *store, int64_t media_id);

/* SQL: drive mid's disk, worked out once for each drive (temp.drive_now,
 * bd_drives_now_fill) and not again for every copy: with 200,000 files
 * that took most of at-risk, sets and status. */
#define BD_SQL_DISK(mid) \
    "COALESCE((SELECT dn.disk FROM temp.drive_now dn WHERE dn.media_id=" mid "),'m:'||" mid ")"
/* ... from its row in media_hardware. */
#define BD_SQL_DISK_READ(mid) \
    "COALESCE((SELECT " BD_SQL_VOL_KEY("dh") " FROM media_hardware dh WHERE dh.media_id=" mid "),'m:'||" mid ")"
/* temp.drive_now: for each drive its disk, off 1 when none of its copies
 * count (BD_SQL_COUNTS_MEDIA), gone 1 when nothing can come from it
 * (BD_SQL_USABLE). Made when the database opens; kept right by triggers on
 * media and media_hardware and by bd_refresh_uncounted. 0, or -1. */
int bd_drives_now_fill(bd_catalog *cat);
/* How many distinct disks hold the copies c (an aggregate). */
#define BD_SQL_COPIES(c) "COUNT(DISTINCT " BD_SQL_DISK(c ".media_id") ")"
/* The disk tag of a backup root's disk (root_disks.disk_tag) as hw reads
 * it, old_tag the one it had: "" when its disk tells its serial number or
 * nothing is known (media.c). */
void bd_media_root_disk_tag(bd_catalog *cat, const bd_drive_hw *hw, const char *old_tag, char *tag, size_t cap);
/* Work out again which drives do not count by their disk (temp.uncounted). */
void bd_refresh_uncounted(bd_catalog *cat);
/* For tests: stands in for bd_drive_hw_read (and bd_drive_hw_identity) when set. */
extern int (*bd_test_hw_read)(const char *root, bd_drive_hw *hw);
/* What bd_drive_hw_read reads up to the disk's size (vendor, model, serial,
 * bus, size, the volume): no health, temperature or SMART. Same return. */
int bd_drive_hw_identity(const char *root, bd_drive_hw *hw);
#ifdef __linux__
/* bd_drive_hw_read for a folder on block device maj:min, from the sysfs at
 * sys, the list of file system UUIDs at uuids and udev's database at udev
 * (by_name: a made-up list whose links are matched by the device's kernel
 * name). For tests. */
int bd_drive_hw_read_dev(unsigned maj, unsigned min, const char *sys, const char *uuids, const char *udev, int by_name, bd_drive_hw *hw);
#endif
/* A text that names the volume holding root as it is now, so that another
 * volume mounted at the same place since (another disk at the same drive
 * letter) has another: 0, or -1 if it cannot be told. For tests,
 * bd_test_volume_key stands in for it when set. */
int bd_drive_volume_key(const char *root, char *out, size_t cap);
/* What tells one plugging in of the disk under root from the next: another
 * text once it was unplugged and plugged in again, or the PC was started
 * again. 0, or -1 when the system does not tell. bd_test_plugged_key: tests
 * answer. */
int bd_drive_plugged_key(const char *root, char *out, size_t cap);
extern int (*bd_test_plugged_key)(const char *root, char *out, size_t cap);
extern int (*bd_test_volume_key)(const char *root, char *out, size_t cap);
/* Forget the disks of the backup roots read while the catalog was open. */
void bd_scan_forget_disks(bd_catalog *cat);

/* The folder, relative to root, that a walk error at path names (scan.c;
 * allocated, NULL when out of memory). */
char *bd_scan_failed_rel(const char *root, const char *path);
/* Remove the test files a drive test cut short left on the drive, plugged
 * in now (drivetest.c): those no test waits to read back, a half-written
 * one included. Nothing while a job runs. */
void bd_drive_test_tidy(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx);

/* bd_volume_locked, or for tests bd_test_volume_locked when set. */
extern int (*bd_test_volume_locked)(const char *root);
int bd_root_locked(const char *root);
/* bd_volume_needs_check for the volume holding path (1 it needs a check, 0
 * not, -1 cannot be told; -1 for NULL or ""), or for tests
 * bd_test_volume_needs_check when set.
 *
 * On a volume that needs a check, a power cut or an unplugging may have left
 * two names sharing the same space on the disk (FAT and exFAT write a
 * rename as two steps): a leftover of Brodalf's and the file it was being
 * renamed to, say. Removing, truncating or writing over the one then
 * spoils the other. So there Brodalf removes, truncates and writes over
 * none of the files it finds left over from before (its own leftovers
 * included), and renames over none: only files this same run made new. */
extern int (*bd_test_volume_needs_check)(const char *path);
int bd_needs_check(const char *path);
/* A quick look, by names and sizes alone, at whether the copies recorded on
 * the plugged-in drive at root are still there: one from each top folder
 * and some others, a few dozen in all. When one of them is gone, or a copy
 * was found missing on it since every copy was last looked for, all of them
 * are looked for, and those gone (or of another size) are marked so, as a
 * check marks them. For a drive just connected, and before a backup. */
void bd_media_look_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
/* Remove a leftover of Brodalf's own found on the disk (a file an earlier
 * run left, not one this run made): 0 removed, 1 kept as its volume needs a
 * check (bd_needs_check), -1 failed (as bd_remove, also when not there). */
int bd_remove_left(const char *path);
/* Remove the half-written files of copies that stopped from a drive's
 * folder, young ones too (bd_media_remove_leftovers without its checks):
 * for a backup that finds the drive short of room, with none of its own
 * copies waiting there (critique 0.23.0, U08). */
void bd_media_leftovers_clear(bd_catalog *cat, int64_t media_id, int64_t *n, int64_t *bytes);
/* Can a file have this name (no folders in it): at most 255 bytes, or 255
 * characters as Windows counts them there. */
int bd_name_fits(const char *name);
/* The n-th temp name tried for path: path.brodalf-tmp, then
 * path.1.brodalf-tmp and on. Where that name would be too long (critique
 * 0.26.0, 5), a short one in the same folder, made from path's name
 * (bd_temp_name_short); bd_temp_name_is_short knows such a name. NULL when
 * out of memory. */
char *bd_temp_name(const char *path, int n);
char *bd_temp_name_short(const char *path, int n);
int bd_temp_name_is_short(const char *name);
/* path with tag before its extension and suffix after it ("a.txt" with
 * ".v2" and ".bdenc": "a.v2.txt.bdenc"). A name that gets too long that way
 * is cut before its extension, with a mark made from the whole name. */
char *bd_name_with(const char *path, const char *tag, const char *suffix);
/* 1 if base may be name cut that way. */
int bd_name_is_cut_of(const char *base, const char *name);
/* A temp file of Brodalf's own for path, made new: the first of
 * bd_temp_name's names not already there (what is there is left as it is). *tmp_out gets its name; NULL when none could be
 * made (errno says why). */
FILE *bd_fopen_temp(const char *path, char **tmp_out);
/* For tests: called on each catalog copy just written to a drive. */
extern void (*bd_test_spoil_catalog_copy)(const char *path);
/* SQL: a copy can still be restored from (its drive is not lost or broken),
 * extra places included. */
#define BD_SQL_USABLE(c) \
    "NOT EXISTS(SELECT 1 FROM temp.drive_now dn WHERE dn.media_id=" c ".media_id AND dn.gone)"
/* SQL: the drive with id m failed the drive test: it holds less than it
 * says, so its copies are read last (critique 0.23.0, U113). */
#define BD_SQL_TEST_FAILED(m) "EXISTS(SELECT 1 FROM media_test tf WHERE tf.media_id=" m " AND tf.result='failed')"
/* SQL: version vid can be restored from: it has a good copy on a drive not
 * marked lost or broken, or on one plugged in now. */
#define BD_SQL_RESTORABLE_OWN(vid)                                                                     \
    "EXISTS(SELECT 1 FROM copies rc WHERE rc.version_id=" vid " AND rc.state='ok' AND (" BD_SQL_USABLE("rc") \
    " OR EXISTS(SELECT 1 FROM temp.connected rk WHERE rk.media_id=rc.media_id)))"
/* ... or, for what a file holds now (or held at the date asked for),
 * during a restore or its plan (temp.same_now, same_now_fill in
 * backup.c; empty else), another file with the same contents has one: a
 * file copied or renamed and not backed up yet under its new name (critique
 * 0.26.0, 18). Never for an older version in place of a newer one: a file
 * seen empty for a moment is no copy of some other empty file. */
#define BD_SQL_RESTORABLE(vid)                                                                         \
    "(" BD_SQL_RESTORABLE_OWN(vid) " OR EXISTS(SELECT 1 FROM temp.same_now sn WHERE sn.version_id=" vid "))"
/* SQL: ORDER BY terms for versions v, the one current most recently first.
 * A file put back to earlier contents makes that earlier, lower-numbered
 * version current again, so the version number alone is not the order in
 * which the contents were current. Versions from before current_seq was
 * kept fall back to their number. */
#define BD_SQL_RECENT_FIRST(v) "COALESCE(" v ".current_seq,0) DESC, " v ".version_no DESC"
/* SQL: the version of node n a restore brings back, the latest backed-up
 * state: the current version if it can be restored from, else the other
 * version that can and was current most recently (its newest contents were
 * never backed up, as when ransomware or a bad edit changed it after the
 * last backup; a version thrown away before then is not brought back),
 * else the current version. */
#define BD_SQL_RESTORE_VERSION(n)                                                                      \
    "(CASE WHEN " BD_SQL_RESTORABLE(n ".current_version_id") " THEN " n ".current_version_id ELSE"       \
    " COALESCE((SELECT ov.id FROM versions ov WHERE ov.node_id=" n ".id AND " BD_SQL_RESTORABLE_OWN("ov.id") \
    "  ORDER BY " BD_SQL_RECENT_FIRST("ov") " LIMIT 1), " n ".current_version_id) END)"
/* SQL: version v of node n is one of two or more restorable earlier
 * versions none of which was seen current since current_seq was kept (a
 * database from before 0.23.0): which of them was current last is not
 * known, and the one taken is only the highest-numbered (critique 0.23.0,
 * U40). */
#define BD_SQL_ORDER_UNKNOWN(v, n)                                                                       \
    "(" v ".current_seq IS NULL AND EXISTS(SELECT 1 FROM versions uv WHERE uv.node_id=" n ".id AND uv.id<>" v ".id" \
    " AND uv.id IS NOT " n ".current_version_id AND uv.current_seq IS NULL AND " BD_SQL_RESTORABLE("uv.id") "))"
/* A database upgraded from 0.22.0 does not say which of a file's earlier
 * versions was current last (BD_SQL_ORDER_UNKNOWN). The copies of the
 * database on the drive at root, plugged in now, each say which version
 * was current when it was saved: the newest copy in which one of them was
 * current tells, and it is kept in versions.current_seq (critique 0.23.0,
 * U40). Copies of another line of the database, and encrypted copies
 * while the database is locked, are passed by. Nothing is written to the
 * drive. */
void bd_order_from_copies(bd_catalog *cat, const char *root);
/* SQL: the node n is starred, or is in a starred folder (tbl "stars"), or
 * set to be encrypted (tbl "encrypt_paths"). */
#define BD_SQL_MARKED(tbl, n)                                                                           \
    "EXISTS(SELECT 1 FROM " tbl " mk WHERE mk.source_id=" n ".source_id AND (mk.rel_path='' OR mk.rel_path=" n \
    ".rel_path OR substr(" n ".rel_path,1,length(mk.rel_path)+1)=mk.rel_path||'/'))"
/* SQL: the node's backup root is still backed up (bd_source_set_active). */
#define BD_SQL_ACTIVE(n) "NOT EXISTS(SELECT 1 FROM sources xs WHERE xs.id=" n ".source_id AND xs.active=0)"

/* The file has changed since its current version and the scan could not
 * read it (nodes.unread; critique 0.26.0, 1), or it changed in the cloud
 * (nodes.cloud): no copy of that version is the file as it is now. */
#define BD_SQL_UNREAD(n) "(" n ".unread BETWEEN 1 AND 4)"
#define BD_SQL_NOT_CURRENT(n) "(" n ".unread BETWEEN 1 AND 4 OR " n ".cloud=2)"
/* The file on this PC is an older version, or not there, since the database
 * was recovered or its backup root pointed at another folder (behind.c). Its
 * row says how it was backed up last, and its copies count. */
#define BD_SQL_BEHIND(n) "(" n ".unread>=" BD_STR(BD_UNREAD_OLDER_NO) ")"
#define BD_UNREAD_OLDER_NO 5 /* BD_UNREAD_OLDER and BD_UNREAD_MISSING, for SQL */
#define BD_UNREAD_MISSING_NO 6
/* A file's size as last found, also when it could not be read then. */
#define BD_SQL_SIZE_NOW(n) "(CASE WHEN " BD_SQL_UNREAD(n) " THEN COALESCE(" n ".unread_size," n ".size) ELSE " n ".size END)"
/* How many bytes of file n (its version of size bytes) are holes; 0 when
 * none are known. */
#define BD_SQL_HOLES(n, size)                                                                              \
    "(CASE WHEN " n ".data_bytes IS NOT NULL AND " n ".data_size=" size " AND " n ".data_size-" n ".data_bytes>=" BD_HOLES_MIN_SQL \
    " THEN " n ".data_size-" n ".data_bytes ELSE 0 END)"

/* 1 when so many files changed that bd_mass_change_hold has something to
 * mark (or that could not be told). */
int bd_mass_change_large(bd_catalog *cat);

/* ---- pass.c: one pass over the files, each with all its copies ---------- */

/* The same number twice means nothing was written in between, to the
 * database or to a TEMP table a view reads (which drives are plugged in),
 * and nothing taken back; -1 without a database. */
int64_t bd_memo_key(bd_catalog *cat);
void bd_memo_free(bd_catalog *cat);
/* The database's own lock, which a thread may take again: what is kept and
 * what a view notes in TEMP tables is looked at and changed under it. */
void bd_db_lock(bd_catalog *cat);
void bd_db_unlock(bd_catalog *cat);
/* Around writes that change no answer of a view (its own notes in a TEMP
 * table): they are not counted by bd_memo_key. Takes the lock, so no other
 * thread's writes are taken for its own; one does not go inside another. */
int64_t bd_own_begin(bd_catalog *cat);
void bd_own_end(bd_catalog *cat, int64_t began);

typedef struct {
    int64_t id;
    char *label, *location, *lost_why; /* "" when there is none */
    int secondary, connected;
    int off;  /* none of its copies count (not BD_SQL_COUNTS_MEDIA) */
    int uncounted; /* temp.uncounted.why, or 0 */
    int is_drive;  /* no cloud account of old */
    int test;      /* the drive test: 1 failed, 2 its data waits to be read back */
    int64_t through_job; /* deletions found by later jobs count toward a mass change for it */
    int retired;   /* marked lost or broken */
    int gone; /* nothing can come from it (not BD_SQL_USABLE) */
    int disk; /* the same number for drives on one disk (BD_SQL_DISK) */
    int64_t by_id; /* pass.c's own: the drives by ID */
    int slot;
} bd_pass_drive;

/* A copy, or a version with none (drive -1). The copies of one version are
 * one after another, in the order they were recorded. */
typedef struct {
    int64_t version_id, seq; /* seq: versions.current_seq, or 0 */
    int version_no;
    int drive; /* bd_pass_drive_at, or -1 */
    int ok, read_back;
    int64_t stored_size, written_ms, size; /* bd_pass_files only; size: its version's */
    int held; /* the version was found in a mass change not yet accepted (BD_SQL_HELD) */
    int missing, sealed; /* of those not ok: not there; encrypted */
} bd_pass_copy;

typedef struct {
    int64_t node_id, source_id, current; /* current: its current version, or 0 */
    const char *rel_path; /* "" for a kind (facts.c) */
    int64_t files, bytes, bytes_now; /* 1 file; of a kind, all of them */
    int64_t size, size_now; /* size_now: also when the scan could not read it */
    int deleted, left_out, deleted_ack; /* deleted_ack: bd_pass_files only */
    int unread, unread_why; /* BD_SQL_UNREAD; nodes.unread */
    int64_t unread_size;    /* its size then, or -1 */
    int behind;             /* BD_SQL_BEHIND */
    int online;             /* nodes.cloud: 1 a cloud file not on this PC, 2 changed in the cloud */
    int cur_held; /* its current version was found in a mass change not yet accepted */
    int cur_taken; /* a backup copied its current version once, whatever became of the copy */
    int64_t since; /* bd_pass_files only: nodes.since; and it was found deleted in a mass change not yet accepted */
    int gone_held;
    int n_copies;
    const bd_pass_copy *copies;
    int version_no; /* of the current one, where it is known */
    /* A good copy ... */
    int cur_available;     /* of the file as it is now, on a plugged-in drive */
    int any_available;     /* of any version, on a plugged-in drive */
    int restore_available; /* of what a restore brings back, on a plugged-in drive */
    int cur_copy;          /* of the file as it is now, on a drive that is not gone */
    int any_copy;          /* of any version, on any drive */
    int place_only;        /* only an extra place has one */
    int cur_ok, older_ok;  /* of the current version; of another; anywhere */
    int copies_counted;    /* disks holding the current version that count */
    int bad_connected;     /* a damaged or missing copy on a plugged-in drive */
    int64_t restore_version; /* BD_SQL_RESTORE_VERSION, or 0 */
    int restorable;        /* some version can be restored */
    int copies_gone;       /* BD_FACT_GONE */
    int cur_restorable;    /* ... the current one, from a copy of its own */
    int backed_up;         /* a backup to some drive took in its contents now (CURRENT_BACKED_UP in backup.c) */
    /* Toward the copies wanted: oo why no copy is the file as it is now: 1
     * a cloud file never on this PC, 2 one changed in the cloud, 3 one
     * changed here and not read, 4 any other never read, 5 one that is
     * behind here (copies of it count), 0 none of these;
     * cp the copies that count, 0 from oo 2 on; older_only: only an older
     * version has a good copy, anywhere. */
    int oo, cp, older_only;
} bd_pass_file;

typedef struct bd_pass bd_pass;
typedef int (*bd_pass_fn)(void *ctx, bd_pass *w, const bd_pass_file *f);
bd_pass *bd_pass_open(bd_catalog *cat);
void bd_pass_close(bd_pass *w);
int bd_pass_drives(const bd_pass *w);
const bd_pass_drive *bd_pass_drive_at(const bd_pass *w, int i); /* by name */
/* The files of a root, or of the folder under in it (NULL: all), in the
 * order of their paths. 0, or -1. */
int bd_pass_files(bd_pass *w, int64_t source_id, const char *under, int with_deleted, bd_pass_fn fn, void *ctx);
/* Copy c of f counts toward the copies wanted (BD_SQL_COUNTS); a drive is
 * on the disk of a root (temp.same_disk). */
int bd_pass_counts(const bd_pass *w, const bd_pass_file *f, const bd_pass_copy *c);
int bd_pass_same_disk(const bd_pass *w, int64_t media_id, int64_t source_id);
/* What follows from the n copies cs of f, whose own fields are set. */
void bd_pass_settle(const bd_pass *w, bd_pass_file *f, const bd_pass_copy *cs, int n);
int bd_pass_drive_index(const bd_pass *w, int64_t media_id); /* -1: no such drive */
/* 1 when f, a file found deleted in job since (in_mass_change: one not yet
 * accepted, BD_SQL_IN_ALARM), counts toward a mass change for a drive (its index
 * in w), or with every over all drives: see GONE_COUNTS in backup.c. */
int bd_gone_counts(const bd_pass *w, const bd_pass_file *f, int64_t since, int in_mass_change, int drive, int every);
/* What a drive (its index in w; -1: all of them, but for contents found in
 * a mass change not accepted yet) has of f: 0 no good copy of any version, 1
 * the newest it has is its contents now, or some drive has those, 2 it
 * changed or was deleted since (survey.c; HELD_CTE in backup.c). */
int bd_changed_on(const bd_pass *w, const bd_pass_file *f, int drive);
/* What is in a folder, at any depth. */
typedef struct {
    char *path;
    int64_t files, bytes, available, any_copy, backed_up, older_only, place_only; /* live files */
    int64_t deleted, left_out; /* left_out: of deleted */
    int words;
    uint64_t *on; /* the drives holding a current version: of live files, then of deleted ones */
} bd_folder_sum;
typedef struct bd_sums bd_sums;
typedef struct bd_facts bd_facts;
bd_sums *bd_sums_make(bd_catalog *cat, bd_facts *t, int64_t source_id, const char *under); /* NULL: all of it */
/* The sum of a whole root, without a look at its files (s->on: to free). */
int bd_root_sum(bd_facts *t, int64_t source_id, bd_folder_sum *s);
void bd_sums_free(bd_sums *s);
const bd_folder_sum *bd_sums_find(const bd_sums *s, const char *path); /* NULL: no file in it */
int bd_sum_holds(const bd_folder_sum *f, int drive, int with_deleted);
/* The sums of a root kept while nothing changes, or NULL; keep them (made
 * when bd_memo_key was key). Each who has them frees them. */
bd_sums *bd_sums_kept(bd_catalog *cat, int64_t source_id);
void bd_sums_keep(bd_catalog *cat, int64_t source_id, int64_t key, bd_sums *s);

/* Anything else kept while nothing changes, by a name of its own and what
 * it was asked for (id, id2: a drive, a root): the bytes kept under them (*n
 * of them, good until the next change), or NULL. bd_memo_put copies them;
 * made when bd_memo_key was key. Under the database's lock where more than
 * one thread uses it. */
const void *bd_memo_get(bd_catalog *cat, const char *name, int64_t id, int64_t id2, size_t *n);
void bd_memo_put(bd_catalog *cat, const char *name, int64_t id, int64_t id2, int64_t key, const void *p, size_t n);

/* ---- facts.c: whether files are safe ------------------------------------ */

/* Every change of a file (nodes, versions, copies) goes in a transaction
 * that ends here, or in bd_exec(cat, "COMMIT"), which is the same: what
 * each file is worth and every count is brought up to date first. 0, or -1
 * (nothing committed; the caller rolls back). */
int bd_commit(bd_catalog *cat);
/* Several small changes as one, so that a power cut leaves all of them or
 * none, and the disk is waited for once. begin: 1 when it began one, 0
 * inside another (whose end is then theirs too), which end takes back. ok 0:
 * all of it is undone, when it was begun here. 0, or -1: nothing committed. */
int bd_txn_begin(bd_catalog *cat);
int bd_txn_end(bd_catalog *cat, int began, int ok);
/* For a change outside a transaction: bd_begin begins one (1) unless one is
 * open (0), -1 when it cannot; bd_end with what it gave commits it, or with
 * ok 0 takes it back. 0 when the change is made, else -1. */
int bd_begin(bd_catalog *cat);
int bd_end(bd_catalog *cat, int own, int ok);
/* q, one such change, done so: SQLITE_DONE, or what went wrong. */
int bd_step_change(bd_catalog *cat, sqlite3_stmt *q);
/* bd_exec's own. */
int bd_savepoint(bd_catalog *cat, const char *sql);
/* As the database opens and closes; 1 while files changed that no
 * bd_commit has seen, which the commit hook refuses. */
int bd_dirty_begin(bd_catalog *cat);
/* Around sqlite3_deserialize: it throws the main schema away, and the TEMP
 * triggers on its tables would keep pointing into it. */
int bd_dirty_pause(bd_catalog *cat);
int bd_dirty_again(bd_catalog *cat);
void bd_dirty_end(bd_catalog *cat);
int bd_dirty_left(const bd_catalog *cat);
/* How many copies were recorded on a drive since bd_wrote_begin. */
void bd_wrote_begin(bd_catalog *cat, int64_t media_id);
int64_t bd_wrote(bd_catalog *cat, int64_t media_id);

/* kinds.situation */
enum {
    BD_KIND_DELETED = 1, BD_KIND_LEFT_OUT = 2, /* deleted: no, left out by a skip rule */
    BD_KIND_SEEN = 4,           /* deleted_ack */
    BD_KIND_UNREAD = 8, BD_KIND_CLOUD = 16, BD_KIND_CLOUD_CHANGED = 32, BD_KIND_NEVER_READ = 64,
    BD_KIND_HELD = 128,         /* its contents now were found in a mass change not accepted yet */
    BD_KIND_TAKEN = 256,        /* a backup copied them, and no copy of that is recorded any more */
    BD_KIND_BEHIND = 512        /* BD_SQL_BEHIND */
};
int bd_situation(const bd_pass_file *f);
/* In a kind's bd_pass_file, its current version; the older ones with copies
 * follow, the one current last first (bd_restore_version_at). */
#define BD_KIND_CURRENT 1

/* The files of one kind, and what follows for each of them as the drives
 * stand now. f: as a file of that kind has it, but for its path, size and
 * versions; files, bytes and bytes_now of all of them. */
typedef struct {
    int64_t kind, source_id;
    int situation;
    int active; /* its root is backed up */
    bd_pass_file f;
} bd_held;

/* Every kind of file there is, as of now: made again when anything changed.
 * It stays as it is until bd_facts_done. NULL when it cannot be read. */
bd_facts *bd_facts_get(bd_catalog *cat);
void bd_facts_done(bd_catalog *cat, bd_facts *f);
void bd_facts_forget(bd_catalog *cat);
bd_pass *bd_facts_drives(const bd_facts *f);
size_t bd_facts_count(const bd_facts *f);
const bd_held *bd_facts_at(const bd_facts *f, size_t i);
const bd_held *bd_held_get(const bd_facts *f, int64_t kind); /* by nodes.kind; NULL: no such kind */
/* What follows for one file of the kind h: the same for all of them, but
 * for one that a restore gives from the copy of another file with the same
 * contents (then *own, filled in). bd_held_borrow: how many of the kind are
 * so, in the folder under (NULL or "": all of the root). */
const bd_pass_file *bd_held_file(bd_facts *t, const bd_held *h, int64_t node_id, bd_pass_file *own);
int bd_borrows(bd_facts *t, int64_t node_id); /* 1: what the file holds now only another file's copy has */
int64_t bd_held_borrow(bd_facts *t, const bd_held *h, const char *under);
/* What one drive has of a kind's files: of the current version a good copy,
 * or a damaged or missing one; any copy at all, a good one of another
 * version; sealed: its copy of the current one is encrypted. */
typedef struct { unsigned good : 1, bad : 1, any : 1, older : 1, sealed : 1; } bd_drive_part;
bd_drive_part bd_held_on(const bd_facts *t, const bd_held *h, int64_t media_id);
/* The version of a file that a kind's restore_version (or any version in
 * its copies) stands for (query.c). */
int64_t bd_restore_version_at(bd_catalog *cat, int64_t node_id, int64_t kind_version);

/* The kinds want says 1 for: their numbers as a JSON list, for
 * "bd_ids(?) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value"
 * (to free); and how many files they are. */
typedef int (*bd_kind_fn)(void *ctx, const bd_facts *t, const bd_held *h);
char *bd_kinds_json(const bd_facts *f, bd_kind_fn want, void *ctx);
int64_t bd_kinds_files(const bd_facts *f, bd_kind_fn want, void *ctx, int64_t *bytes);

/* SQL: one of these of the kind of file n (as bd_facts_get gave them last:
 * call it first), arg: a drive. */
#define BD_FACT_CP 1        /* the copies that count toward those wanted (cp) */
#define BD_FACT_COPIES 2    /* the same, also for one changed since */
#define BD_FACT_OLDER 3     /* only an older version has a copy */
#define BD_FACT_OO 4
#define BD_FACT_ANY_ON 5    /* drive arg has a copy of some version, good or not */
#define BD_FACT_AGAIN_ON 6  /* ... a damaged or missing one of the current version */
#define BD_FACT_BACKED_UP 7
#define BD_FACT_RESTORABLE 8
#define BD_FACT_RESTORE_RANK 9 /* the version a restore gives: 0 the current one, else which older one with copies */
#define BD_FACT_DISK 10     /* a copy that counts is on the disk of drive arg */
#define BD_FACT_GOOD_ON 11  /* drive arg has a good copy of the current version */
#define BD_FACT_GONE 13     /* a backup copied the current version, but no drive that is not lost has a good copy now */
#define BD_FACT_HELD 12     /* its contents now were found in a mass change not accepted yet */
#define BD_TEXT(x) BD_TEXT_(x)
#define BD_TEXT_(x) #x
#define BD_SQL_FACT(n, what) "bd_fact(" n ".kind," BD_TEXT(what) ")"
#define BD_SQL_FACT_ON(n, what, arg) "bd_fact(" n ".kind," BD_TEXT(what) "," arg ")"
int bd_facts_functions(bd_catalog *cat);

/* Everything facts.c keeps worked out again from the tables, and compared:
 * 0 when it is the same, else why says the first difference. With
 * BRODALF_AUDIT=1 in the environment, as in the tests, every catalog is
 * audited as it closes, and a difference ends the program. */
int bd_audit(bd_catalog *cat, char *differs, size_t cap);
int bd_audit_on(void);
void bd_audit_end(bd_catalog *cat);
int bd_survey_audit(bd_catalog *cat, char *differs, size_t cap); /* survey.c's part */

/* ---- survey.c: what all files together come to ----------------------------- */

typedef struct {
    int64_t source_id;
    int active;
    int64_t *mass; /* bd_survey_mass */
    bd_risk_stats risk; /* what a pass can count; 0 for a stopped root but for what is kept of deleted files and old versions */
} bd_survey_root;

/* As bd_media_status has them. */
typedef struct {
    int64_t media_id;
    int64_t files_current, bytes_current, files_behind, bytes_behind, files_not_here, bytes_not_here, files_stopped, bytes_stopped;
    int64_t deleted_kept, left_out_kept, old_versions, old_bytes, never_read;
    /* Of its copies: how many but those missing, how many of them damaged,
     * and the size of the files in the good ones. */
    int64_t copies, damaged, bytes;
    int64_t extra_files[2], extra_bytes[2]; /* survey.c's own: files it holds that are not starred */
} bd_survey_drive;

/* Part of a full copy, on one drive. */
typedef struct {
    int set; /* from 1 */
    int64_t media_id;
    int place; /* survey.c's own */
    int64_t files, bytes, files_read_back, bytes_read_back;
} bd_survey_set;

typedef struct bd_survey bd_survey;
/* Made now, or as it was while nothing changed; good until the next call
 * that changes anything, so use it under the database's lock. NULL when it
 * fails. */
const bd_survey *bd_survey_get(bd_catalog *cat);
void bd_survey_forget(bd_catalog *cat);
/* Of the files a drive holds (media_id 0: any), in one root: how many, how
 * many changed, how many of those are gone from their folder, as the mass
 * change check counts them (HELD_CTE in backup.c). i: the root's
 * number, from 0; 0 when there is none. A stopped root counts nothing. */
int bd_survey_mass(const bd_survey *s, int i, int64_t media_id, int64_t *source_id, int64_t *held, int64_t *changed, int64_t *deleted);
/* The files short of copies copies, in one root (0: all). 0, or -1. */
int bd_survey_risk(bd_catalog *cat, int copies, int64_t source_id, bd_risk_stats *out);
const bd_survey_drive *bd_survey_drive_of(const bd_survey *s, int64_t media_id);
/* By full copy, then the drive that holds most first; files, bytes: all
 * live files. */
const bd_survey_set *bd_survey_sets(const bd_survey *s, int *n, int64_t *files, int64_t *bytes);

/* bd_backup_fit, its files short of the goal counted in one root only
 * (0: all); whether the drive at root keeps holes in files. */
bd_status bd_backup_fit_root(bd_catalog *cat, int64_t media_id, int64_t source_id, const bd_backup_preview_info *pv,
                             bd_backup_fit_info *out);
int bd_drive_keeps_holes(const char *root);

/* 1 if the drive is marked lost or broken. */
int bd_media_lost(bd_catalog *cat, int64_t media_id);

/* A drive holding a copy never read back since it was written is due for
 * a check this many days after that copy was written (check_days, when
 * smaller). */
#define BD_UNREAD_CHECK_DAYS 7

/* 1 if the drive is still plugged in where it was connected and is the
 * same drive: its BRODALF.media is there and names this catalog and this
 * drive. 0 if it was unplugged, stopped answering or another drive took
 * its place: then what cannot be found on it is not missing. */
int bd_media_present(bd_catalog *cat, int64_t media_id);
/* A drive's or extra place's name, malloc'd; "?" when it is not known. */
char *bd_media_label_of(bd_catalog *cat, int64_t media_id);
/* BD_ERR_DRIVE_GONE for a drive a job could not go on with. away: the
 * message (a format with one %s, its name) when it was unplugged or stopped
 * answering; one that is there but was formatted or emptied, or lost its ID
 * file, is said so instead, with what to do (bd_media_look, whose answer
 * goes in *now). Not inside a transaction. */
bd_status bd_fail_drive_gone(bd_catalog *cat, int64_t media_id, const char *away, bd_drive_now *now);
/* Tests only: called just before a backup group's copies are flushed and
 * named on the drive, as when a drive is pulled out right then. */
extern void (*bd_test_before_settle)(void *ctx);
extern void *bd_test_before_settle_ctx;
/* Tests only: how many times bd_media_present has been asked. */
extern int64_t bd_test_presence_asks;

/* Copies a job found missing or damaged. They are recorded when the job
 * ends, and only on drives still there then (bd_media_present), so a drive
 * that drops out halfway gets nothing marked. */
typedef struct {
    int64_t copy_id, media_id;
    int bad;       /* damaged; else missing */
    int read_back; /* it was read to the end: its last read-back is now */
} bd_copy_mark;
typedef struct {
    bd_copy_mark *v;
    size_t n, cap;
} bd_copy_marks;
/* 0, or -1 when out of memory. */
int bd_copy_marks_add(bd_copy_marks *m, int64_t copy_id, int64_t media_id, int bad, int read_back);
/* Record them and empty the list. How many were left out because their
 * drive is gone, or -1 on a database error. */
int64_t bd_copy_marks_apply(bd_catalog *cat, bd_copy_marks *m);
void bd_copy_marks_free(bd_copy_marks *m);

/* 1 if a path the catalog stores (a file's path in its backup root, or a
 * copy's on its drive; parts split by '/') stays inside the folder it is
 * put under: not empty, not absolute, no part empty, "." or "..", and with
 * the Windows rules also no ':' (a drive, or a stream) or '\\' in a part
 * and no part of only dots and spaces. A catalog recovered from a drive
 * may hold anything. bd_stored_path_safe uses the rules of the system it
 * runs on (on POSIX ':' and '\\' are ordinary characters in a name);
 * _as picks them, for tests. bd_stored_name_safe: one part, such as a
 * backup root's name. (recover.c) */
int bd_stored_path_safe(const char *rel);
int bd_stored_path_safe_as(const char *rel, int windows);
int bd_stored_name_safe(const char *name);

/* Record that a file now has these contents, as a scan does: the version
 * with this hash (a new one if none has it) becomes the file's current
 * version. 0 with *version_id and *version_no set, -1 on a database error. */
int bd_record_version(bd_catalog *cat, int64_t node_id, const char *hash, int64_t size, int64_t mtime_ns,
                      int64_t *version_id, int64_t *version_no);

/* Bytes a backup leaves free on every drive (the reserve_mb option): room
 * for the copies of the catalog that go there. */
int64_t bd_reserve_bytes(bd_catalog *cat);
/* A drive's or place's free space: read now when plugged in (*current 1),
 * else as last seen; -1 unknown. */
int64_t bd_media_free_now(bd_catalog *cat, int64_t media_id, int *current);

/* What a scan found of a backup root's folder, for bd_list_roots_left_out:
 * files_gone > 0, the scan held the root back (most of its files were not
 * there; settings key held_root.<id>); 0, the scan finished it. files_new:
 * the files it found there that the catalog does not know (held_new.<id>).
 * Kept in the catalog so a backup in a later session leaves the root out
 * too. */
void bd_root_held_note(bd_catalog *cat, int64_t source_id, int64_t files_gone, int64_t files_new);
/* The scan held a root pointed with root-move where its files are not as
 * they were: lines_away > 0, that many lines of its skip list cannot
 * follow them (settings key held_move.<id>); 0, the hold ended (critique
 * 0.25.0, 1). Kept in the catalog, so every backup leaves it out. */
void bd_root_skip_away_note(bd_catalog *cat, int64_t source_id, int64_t lines_away);

/* Catalog settings (the settings table). get: 1 if found. set: 0 on success. */
int bd_setting_get(bd_catalog *cat, const char *key, char *out, size_t cap);
int bd_setting_set(bd_catalog *cat, const char *key, const char *value);
/* Adds to a saved list of what to leave out in every backup root the
 * lines BRODALF's own list gained since the list was saved, except those
 * the user took out (scan.c). 1 when it wrote to the database. */
int bd_skip_list_upgrade(bd_catalog *cat);

/* The passphrase-wrapped master key, as stored in settings and in the
 * header of an encrypted .brodalf file. */
#define BD_KEY_BLOCK 96
int bd_catalog_key_block(bd_catalog *cat, uint8_t block[BD_KEY_BLOCK]);
/* -1 nomem, -2 the block's Argon2 settings are out of range, -3 wrong */
int bd_make_key_block(const char *pass, const uint8_t key[32], uint8_t block[BD_KEY_BLOCK]); /* 0, -1 nomem, -4 no random numbers */
int bd_unwrap_key_block(const char *pass, const uint8_t block[BD_KEY_BLOCK], uint8_t key[32]);
#define BD_KEY_BLOCK_BAD "the passphrase settings in this catalog are not ones BRODALF writes; the file may be damaged"
/* Tests only: random bytes for keys, salts and nonces fail. */
extern int bd_test_random_fail;
/* The master key wrapped by the recovery key, when there is one. 0 or -1. */
int bd_catalog_recovery_block(bd_catalog *cat, uint8_t block[BD_KEY_BLOCK]);
/* A short text sealed with the master key, in hex (malloc'd), and back
 * (crypto.c). */
char *bd_text_seal(bd_catalog *cat, const char *text);
int bd_text_unseal(bd_catalog *cat, const char *sealed, char *out, size_t cap);
int bd_unwrap_recovery_block(const char *recovery_key, const uint8_t block[BD_KEY_BLOCK], uint8_t key[32]); /* -1 nomem, -3 wrong */
void bd_catalog_set_key(bd_catalog *cat, const uint8_t key[32]);
/* Move an open catalog's database from its working copy in the temp folder
 * into memory, and remove the working copy (when the catalog file is to be
 * encrypted from now on). BD_OK if it is in memory already. */
bd_status bd_catalog_keep_in_memory(bd_catalog *cat);
void bd_wipe(void *p, size_t n);

int bd_media_encrypted(bd_catalog *cat, int64_t media_id);

/* Save a hardware reading for a drive. Logs when the drive ID turns up on a
 * different disk than last time (a copied or moved BRODALF folder). */
/* SMART parsing, exposed for tests (src/drive_hw.c). */
int bd_drive_hw_parse_ata(bd_drive_hw *hw, const unsigned char data[512], int predicted_failure);
int bd_drive_hw_parse_nvme(bd_drive_hw *hw, const unsigned char log[512]);
/* 1 for the Windows bus types (STORAGE_BUS_TYPE) whose failure-prediction
 * answer holds an ATA SMART attribute table: ATA and SATA only. */
int bd_drive_hw_bus_is_ata(int bus_type);
void bd_media_store_hw(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, bd_log_fn log, void *log_ctx);

/* The BRODALF.media file that identifies a drive. */
typedef struct {
    char media_uuid[37];
    char catalog_uuid[37];
    char label[256];
    int encrypted;
    int secondary; /* an extra place for starred files */
    int hide_names; /* file and folder names are hidden (names.c) */
    /* When the file was written (its created_ms line; 0 if it has none).
     * Written as given, or the time now when 0. */
    int64_t created_ms;
} bd_media_file;
int bd_media_file_read(const char *path, bd_media_file *mf);
/* The ID file at path: 0 read (into mf), 1 not there, -1 there but not an
 * ID file that reads (torn or garbled: cut short as it was written, or
 * spoiled; or naming another catalog than the folder it is in, one field
 * spoiled: critique 0.23.0, U159), -2 cannot be told (it cannot be opened
 * or read: no access, an I/O error, the drive gone), -3 a folder or a link
 * has its name (critique 0.23.0, U177). -1 and -3 are moved aside on a yes
 * (bd_media_id_set_aside). */
int bd_media_file_state(const char *path, bd_media_file *mf);
int bd_media_file_write(const char *path, const bd_media_file *mf);

/* Files named like temp files (x.brodalf-tmp) are backed up like any
 * other, so a file with such a name on a drive may be a copy. The names
 * that may be: those of the files the catalog knows (deleted ones too) and
 * of those forgotten (bd_tmp_names_keep_forgotten), whose copies stayed on
 * the drives. bd_tmp_names_load gives them (*names NULL and *n 0 when
 * there are none): 0, or -1 when they cannot be read, and then no file
 * named like a temp file is BRODALF's to remove. */
int bd_tmp_names_load(bd_catalog *cat, char ***names, size_t *n);
void bd_tmp_names_free(char **names, size_t n);
/* 1 if a file on a drive whose name is base may be the copy of a file with
 * one of names: the same name (letter case aside, as bd_case_key folds
 * it), or that of a copy of it kept alongside (x.v2.brodalf-tmp,
 * x.v2-3.brodalf-tmp). */
int bd_tmp_name_may_be_copy(const char *base, char *const *names, size_t n);
/* The copy on the drive (its path_on_media) that the temp file at rel, with
 * a short temp name, was written for, when the catalog has one in that
 * folder; else NULL. */
char *bd_temp_short_dest(bd_catalog *cat, int64_t media_id, const char *rel);

/* A name of a backup root or a drive as such names are compared: in either
 * Unicode form (bd_nfd), and letter case folded past ASCII too, as Windows,
 * NTFS and exFAT fold the European scripts, on every system: "Über" and
 * "über" are one folder on such a drive (full pass 0.23.0, U184).
 * malloc'd; NULL when out of memory. bd_same_name_nocase: a and b are the
 * same name so. */
char *bd_name_key(const char *s);
int bd_same_name_nocase(const char *a, const char *b);

/* A path the way names are compared where letter case does not count:
 * bd_fold_case (the platform's own folding: Windows' file system mapping,
 * ASCII elsewhere), then ASCII to upper case. Two paths with the same key
 * may name one file on a drive that ignores case (Windows, and FAT and
 * exFAT anywhere). NULL when out of memory. Caller frees. */
char *bd_case_key(const char *s);

/* A drive's copies by their paths with letter case folded (bd_case_key):
 * which copies a file on the drive may be, when its name differs from
 * theirs only in case. Read from the catalog the first time it is asked;
 * with follow set, read again when the catalog changed since (copies
 * recorded meanwhile). */
typedef struct bd_copy_folds bd_copy_folds;
bd_copy_folds *bd_copy_folds_new(bd_catalog *cat, int64_t media_id, int follow);
/* The copies whose path is rel, letter case aside: 1 with their ids in
 * *ids (n of them; caller frees; NULL ids to only ask), 0 none, -1 cannot
 * tell (out of memory, the catalog not read): taken as some. */
int bd_copy_folds_find(bd_copy_folds *f, const char *rel, int64_t **ids, size_t *n);
void bd_copy_folds_free(bd_copy_folds *f);
/* Does a catalog row give rel, or a path that differs from it only in
 * letter case, to a copy on the drive (exact first, then by f)? 1 yes, or
 * when it cannot be told; 0 no. */
int bd_copy_claimed(bd_catalog *cat, int64_t media_id, sqlite3_stmt *exact, bd_copy_folds *f, const char *rel);
/* Before the deleted files (node_id, or all with 0) are forgotten: the
 * names of those named like temp files are kept (settings, as
 * kept_tmp_name:<name>), so their copies, which stay on the drives, are
 * never taken for temp files. 0, or -1 (nothing should be forgotten). */
int bd_tmp_names_keep_forgotten(bd_catalog *cat, int64_t node_id);
bd_status bd_media_record_connected(bd_catalog *cat, int64_t media_id, const char *root);
/* As a save begins (bd_catalog_save): every drive plugged in and still
 * there is seen now, so the save keeps it (critique 0.22.0, 17). */
void bd_media_seen_saving(bd_catalog *cat);
int64_t bd_media_id_for_uuid(bd_catalog *cat, const char *uuid);
int64_t bd_media_insert(bd_catalog *cat, const char *uuid, const char *kind, const char *label, int encrypted);

/* Set meta schema_version to what the catalog needs (catalog.c). 0 or -1. */
int bd_catalog_note_schema(bd_catalog *cat);

/* The copy from a shadow copy to read in place of path, or NULL (scan.c). */
char *bd_substitute_for(bd_catalog *cat, const char *path);

/* Save a copy of the catalog to dest, encrypted or not. */
bd_status bd_catalog_save_to(bd_catalog *cat, const char *dest, int encrypt);
/* Copy the catalog's file as the last save left it to dest, flushed: what
 * bd_catalog_save_to would write when nothing changed since that save and
 * encrypt is as that file is (bd_catalog_saved_as). BD_ERR_NOT_FOUND when
 * the file cannot be read, BD_ERR_IO when dest cannot be written (dest is
 * then removed). */
bd_status bd_catalog_copy_saved(bd_catalog *cat, const char *dest);
/* The next save gets a number past revision (media.c, pass_other_line). 0,
 * or -1. */
int bd_catalog_revision_past(bd_catalog *cat, int64_t revision);
/* 1 when nothing changed since the last save and the file it wrote is
 * encrypted or not as encrypt says, so bd_catalog_copy_saved gives what
 * bd_catalog_save_to(cat, dest, encrypt) would. */
int bd_catalog_saved_as(bd_catalog *cat, int encrypt);
/* What changed since before (cat->changes then) is only notes and readings
 * (bd_catalog_save_changes): call right after writing them. */
void bd_catalog_noted(bd_catalog *cat, int64_t before);
/* What a save that gave s did, to start a sentence that goes on with
 * ", so ...": "the catalog could not be saved", or for
 * BD_ERR_NOT_CONFIRMED "the disk did not confirm the catalog's save". */
const char *bd_save_failed_words(bd_status s);

/* Which save the open database is, and when it was made (catalog.c): set
 * by every save, so two copies of one database used separately differ at
 * the same revision. 0 / "" for a database last saved by an older BRODALF. */
int bd_catalog_save_id(bd_catalog *cat, char *out, size_t cap);
int64_t bd_catalog_saved_ms(bd_catalog *cat);
/* Whether the save save_id (a copy's meta save_id) of that revision was
 * made by this database or one it was saved from (its save_ids): 1 yes, 0
 * no: another copy of this database made it, -1 it cannot tell (the
 * revision is older than the saves it remembers). */
int bd_catalog_own_save(bd_catalog *cat, const char *save_id, int64_t revision);

/* Keep in media_catalog what became of the copies of the database put on
 * the drives (bd_catalog_copy_to_media) since the last call (media.c). A
 * change to the database: called once after copying to several drives,
 * and by every save. */
void bd_media_record_catalog_copies(bd_catalog *cat);

/* A meta value (save_id, saved_ms, revision) of the catalog copy at path,
 * read with the open database's key. BD_ERR_NOT_FOUND when the copy has
 * no such value. */
bd_status bd_catalog_copy_meta(bd_catalog *cat, const char *path, const char *key, char *out, size_t cap);
/* The encryption key as the catalog copy at path holds it, wrapped by the
 * passphrase (or, recovery, the recovery key) of its time: 1 in block, 0
 * it holds none, -1 it cannot be read. *sealed: the copy is encrypted: its
 * header has it; a plain one is read whole. */
int bd_catalog_copy_block(const char *path, int recovery, uint8_t block[BD_KEY_BLOCK], int *sealed);
/* 1 when cat cannot have written the copy of revision with that file time:
 * the numbers of its own saves say nothing about it. Nothing is read. */
int bd_catalog_copy_foreign(bd_catalog *cat, int64_t revision, int64_t file_ms);
/* A scan found every backup root: what bd_recover_lacks_set noted is made
 * up for (recover.c). */
void bd_recover_lacks_scanned(bd_catalog *cat);

/* behind.c: before a scan looks at the files, and in the transaction that
 * matches moved files, after that. 0, or -1. */
int bd_behind_scan_begin(bd_catalog *cat);
int bd_behind_scan_end(bd_catalog *cat, bd_scan_stats *stats);
/* Root source_id was pointed at another folder. 0, or -1. */
int bd_behind_from_now(bd_catalog *cat, int64_t source_id);
/* ... and back at the one it had, with no scan in between. */
void bd_behind_none(bd_catalog *cat, int64_t source_id); /* the user says that its files are right as they are */
int bd_behind_moved_back(bd_catalog *cat, int64_t source_id);
/* Root from became part of root into. 0, or -1. */
int bd_behind_into(bd_catalog *cat, int64_t from, int64_t into);
/* The restore of bd_catch_up: files that are behind, from drives plugged in,
 * to where they belong. */
bd_status bd_restore_behind(bd_catalog *cat, int64_t source_id, const char *root, bd_restore_stats *stats, bd_log_fn log, void *log_ctx);
/* The restore just done put version_id of node_id at path, or found it there,
 * and it is on the disk, unchanged since. */
int bd_restored_there(bd_catalog *cat, int64_t node_id, int64_t version_id, const char *path);
/* A copy of these contents, of file node_id or of another, on a drive plugged in now was
 * read whole just now and is right. *store: the drive read last, kept for the
 * next call; the caller closes it. */
int bd_read_back_somewhere(bd_catalog *cat, int64_t node_id, const char *hash, int64_t size, struct bd_store **store);
/* What a restore found or put where it goes is forgotten. */
void bd_restore_checked_clear(bd_catalog *cat);
/* The first folder from root down to path that is a link, or NULL. */
char *bd_link_on_way(const char *root, const char *path);
/* bd_media_catalog_compare from the names and times of the copies alone:
 * other_copy is always 0 (media.c). */
bd_status bd_media_catalog_newest(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out);

/* Encrypted copies on a drive carry this suffix. */
#define BD_SEALED_SUFFIX ".bdenc"

void bd_uuid_v4(char out[37]);

/* Hidden names (names.c): the key for one drive, and a path on it as it
 * is written there. NULL when out of memory. */
void bd_names_key(const uint8_t master[32], const char *media_uuid, uint8_t out[32]);
char *bd_hide_rel(const uint8_t names_key[32], const char *plain_rel);
/* 1 if the drive hides names; the key for it in out when so. */
int bd_media_hides_names(bd_catalog *cat, int64_t media_id, uint8_t out[32]);
/* newest.c: newest-copies-r<revision>.txt beside a drive's database copy,
 * naming each file whose newest copy there is not in its own place. Plain
 * drives only; nothing on the drive is overwritten. catalog_name is the
 * name of that copy (catalog-r<revision>[-<tag>].brodalf), or NULL for the
 * plain one; the list is named the same way. A plain one that would say
 * what the newest list before it there says (its first lines aside) is not
 * written: that one goes with this copy too. */
bd_status bd_newest_list_to_media(bd_catalog *cat, int64_t media_id, const char *catalog_name);
/* 1 for such a list's name (or its temp name). */
int bd_newest_list_name(const char *name);
/* checksums-r<revision>[-<tag>].txt beside it: every plain good copy on the
 * drive with its BLAKE3 checksum, as b3sum --check reads it. The same
 * drives and names as the list, and not written when the same as the one
 * before it in the same way; never overwritten. */
bd_status bd_checksum_list_to_media(bd_catalog *cat, int64_t media_id, const char *catalog_name);
int bd_checksum_list_name(const char *name);
/* BRODALF itself (brodalf.exe and brodalf-cli.exe from the running
 * program's folder) in the drive's BRODALF folder as brodalf-<version>.exe
 * and brodalf-cli-<version>.exe, when that version is not there yet, so the
 * drive can be recovered and restored from without installing anything.
 * Only when the running program is one of them; never overwritten. */
bd_status bd_app_to_media(bd_catalog *cat, int64_t media_id);
/* On an extra place with a size limit the program is copied only while it
 * fits under the limit, with room kept for the next copy of the database
 * (critique 0.25.0, 25; answer to critique 0.21.0, 5: everything BRODALF
 * writes there counts against the limit). */
/* The room to keep on a drive or extra place for the next copy of the
 * database: newest_there (the newest copy there) or the database file on
 * this PC, whichever is bigger, with an eighth more for what the backup
 * about to run adds to it (critique 0.25.0, 25). */
int64_t bd_next_db_copy_room(bd_catalog *cat, int64_t newest_there);
/* Tests only: the folder taken for the running program's (NULL: its own). */
extern const char *bd_test_app_dir;
/* What a backup leaves free on the drive: the space kept for the database's
 * copies (bd_reserve_bytes), the next lists on a plain drive, BRODALF
 * itself when this version is not there yet, and the newest copy of every
 * other database backed up to the same drive, which puts a new one there at
 * its next backup. */
int64_t bd_media_keep_free(bd_catalog *cat, int64_t media_id);
/* The backup roots a backup leaves out (waiting for their disk, not found,
 * held back), into temp.pv_out: how many, or -1. */
int64_t bd_roots_left_out_fill(bd_catalog *cat);
/* The same as a list (to free): how many, or -1. */
int64_t bd_roots_left_out_ids(bd_catalog *cat, int64_t source_id, int64_t **ids);

/* Media root directory for this catalog: <root>/BRODALF/<uuid>. */
char *bd_media_catalog_dir(const bd_catalog *cat, const char *root);
/* Root of a connected media, or NULL (caller frees). */
char *bd_connected_root(bd_catalog *cat, int64_t media_id);

int bd_exec(bd_catalog *cat, const char *sql);

/* Record a drive's space (media.total_bytes/free_bytes) and log it in
 * space_log with what was happening ("plugged in", "before backup"...). */
void bd_media_note_space(bd_catalog *cat, int64_t media_id, int64_t total, int64_t free_bytes, const char *event);
/* Read the space of a connected drive again and put it in place of what
 * was last recorded: after BRODALF wrote or removed files of its own there,
 * so that an unplugged drive is not weighed by an old figure (critique
 * 0.26.0, 30, 79). less: what is about to be written there, taken off. */
void bd_media_space_again(bd_catalog *cat, int64_t media_id, int64_t less);
/* The size of BRODALF's programs that are not in the drive's BRODALF folder
 * (top) yet, which the next copy of the database takes along. */
int64_t bd_app_bytes_to_come(const char *top);

/* The jobs table, which drive status reads: a row when a job starts,
 * filled in when it ends ("done", "partial", "stopped", "failed"). While a
 * job runs the PC is kept from sleeping, and with the low_priority option
 * the thread runs at background priority (bd_job_power). */
int64_t bd_job_start(bd_catalog *cat, const char *kind, int64_t media_id);
/* The same, with what the job works on beyond its drive, for the marker
 * of jobs running (a restore: where it writes); NULL for nothing. */
int64_t bd_job_start_ex(bd_catalog *cat, const char *kind, int64_t media_id, const char *detail);
void bd_job_finish(bd_catalog *cat, int64_t job_id, const char *status, int64_t done, int64_t failed, int64_t bytes);

/* Jobs cut short (jobcut.c): "<catalog file>.job" names every job running
 * on the catalog that writes or marks (not scans), so that one cut short by
 * a power cut, a crash or the program being ended is told the next time
 * the catalog opens (bd_catalog_job_cut). bd_job_start_ex and bd_job_finish
 * call add and remove: the marker is written (to a temp file, flushed,
 * renamed into place) as each starts, and rewritten or removed as each
 * ends. A marker that cannot be written or removed never fails the job: it
 * is logged, once. bd_jobs_read is called as the catalog opens, once its
 * lock is held; bd_jobs_free as it is freed (the marker stays). */
void bd_jobs_running_add(bd_catalog *cat, int64_t job_id, const char *kind, int64_t media_id, const char *detail,
                         int64_t started_ms);
/* made_last: nothing of what the job did waits to be saved, so the job
 * leaves the marker at once (a marker removed is made to last,
 * bd_removal_lasts); otherwise it stays named there until the catalog is
 * saved (bd_jobs_saved), so a crash or a power cut between the job's end
 * and that save is told when the catalog next opens (jobcut.c). */
void bd_jobs_running_remove(bd_catalog *cat, int64_t job_id, int made_last);
/* A running job's detail, changed as it moves on (the marker rewritten). */
void bd_jobs_running_detail(bd_catalog *cat, int64_t job_id, const char *detail);
/* A save of the catalog: how many ended jobs wait for one as it starts
 * (bd_jobs_ended), and once it succeeded, those leave the marker
 * (bd_jobs_saved). */
size_t bd_jobs_ended(bd_catalog *cat);
void bd_jobs_saved(bd_catalog *cat, size_t ended);
/* The catalog closes without a save after them: the ended jobs leave the
 * marker as before (their removal not made to last). */
void bd_jobs_close(bd_catalog *cat);
void bd_jobs_read(bd_catalog *cat);
/* After bd_jobs_read: a copy of the database to a drive that was cut
 * short is kept with that drive (media_catalog), as a copy that failed or
 * a list of newest copies that is missing, so it is not forgotten once the
 * cut is told and a later command saves (critique 0.24.0, U36, U206). No
 * change to save of its own: it goes with the next save. */
void bd_media_note_cut_copies(bd_catalog *cat);
void bd_jobs_free(bd_catalog *cat);

/* Files in use (scan.c): remember a file that could not be read because
 * another program has it open. */
void bd_note_in_use(bd_catalog *cat, const char *path, int64_t size);

/* Progress: begin a job's phase with its totals (0 if unknown), report the
 * files done and the file being worked on (throttled unless force), and end
 * it. Bytes are counted as they are read (bd_io_tick, from the hashing
 * loop), so they move during a big file too. */
void bd_progress_begin(bd_catalog *cat, const char *phase, int64_t files_total, int64_t bytes_total);
void bd_report(bd_catalog *cat, int64_t files_done, const char *current, int force);
/* bd_report for a file of this size that is about to be read: its own bar. */
void bd_report_file(bd_catalog *cat, int64_t files_done, const char *current, int64_t size);
void bd_progress_end(bd_catalog *cat);
/* A file the job will not read after all (it does not fit, say): out of
 * the bytes to do, so the bar ends full (critique 0.23.0, U83). */
void bd_progress_skip(bd_catalog *cat, int64_t bytes);
/* A piece of READ ME.txt or the recovery sheet in the language bd_set_words
 * set: one, or with many, the form for the count n. bd_words_lang: its
 * code, "en" when none was set. */
const char *bd_words(const char *one, const char *many, long long n);
const char *bd_words_lang(void);
/* A size as the window app writes it in its language (bd_set_size_words),
 * else as bd_size_text. */
void bd_size_words(int64_t n, char *out, size_t cap);
/* A time and a count so (bd_set_time_words, bd_set_count_words), else
 * "2026-12-22 14:05" (out empty when it cannot be told) and "1561". */
void bd_time_words(int64_t ms, char *out, size_t cap);
void bd_count_words(int64_t n, char *out, size_t cap);
/* A file of BRODALF's own in the state folder (report.c): the last
 * database, the temporary sheets written (sheet.c). To free. */
char *bd_state_file(const char *name);
/* A recovery sheet's temporary file, left by a write cut short (its name
 * ends in .brodalf-tmp and it reads as a sheet): it may hold a recovery
 * key, so a scan never backs it up. With cat, one that holds that
 * database's ID is noted, so the next sheet made with the key on it
 * removes it, under any name (U208). 1 if it is one. */
int bd_sheet_leftover(bd_catalog *cat, const char *path);
/* From the thread running the job, right after copies were recorded: a
 * progress call with recorded set (see bd_progress). */
void bd_report_recorded(bd_catalog *cat);
void bd_io_tick(int64_t bytes);
/* Send this thread's bd_io_tick calls to fn instead (a hashing worker hands
 * its byte counts to the thread running the job). NULL undoes it. */
void bd_io_redirect(void (*fn)(void *ctx, int64_t bytes), void *ctx);

/* A few threads that read or write files one by one (a check's reads, a
 * backup's or a restore's copies of small files): the time each file costs
 * the system (opening, closing, a virus scanner looking at it) is spent on
 * several at once. bd_pool_run(p, n, fn, ctx) calls fn(ctx, i) once for
 * each i < n, on the calling thread and the pool's helpers, and returns
 * when every call has returned; the order the calls run in is not fixed,
 * so fn touches only item i (never the catalog: the caller records the
 * results, in order, after). Bytes the helpers read (bd_io_tick) are
 * counted by the calling thread. threads: the calling thread and its
 * helpers (1: none, everything runs on the caller); low: the helpers run
 * at background priority. bd_pool_new gives NULL only out of memory, and
 * bd_pool_run with a NULL pool runs everything on the caller. */
enum { BD_POOL_MAX = 15 };
typedef struct bd_pool bd_pool;
bd_pool *bd_pool_new(int threads, int low);
void bd_pool_run(bd_pool *p, size_t n, void (*fn)(void *ctx, size_t i), void *ctx);
int bd_pool_threads(const bd_pool *p);
void bd_pool_free(bd_pool *p);
/* How many threads to read or write files with: up to 4, as the processors allow. */
int bd_pool_size_for_files(void);

/* Cancelling (bd_catalog_cancel). A job calls bd_cancel_reset when it starts
 * and bd_cancelled between files; bd_hash_copy checks between blocks. */
void bd_cancel_reset(bd_catalog *cat);
int bd_cancelled(bd_catalog *cat);
int bd_cancel_pending(void); /* the running job's request, from any thread */
void bd_cancel_forget(bd_catalog *cat);
bd_status bd_fail_cancelled(bd_catalog *cat);

/* The key that says two paths name the same file: on Windows, the path
 * with letter case folded (names there ignore case); NULL elsewhere, where
 * the path itself is the key, and when out of memory. Caller frees. */
char *bd_path_key(const char *rel);
/* s in its decomposed Unicode form (NFD, as brodalf.h says), so a name
 * typed in one Unicode form matches the same name kept in another (Café
 * typed, Cafe + U+0301 on disk). malloc'd. */
char *bd_nfd(const char *s);
/* Tests only: fold case as on Windows. */
extern int bd_test_fold_case;

/* 1 if path is another backup root than except_id (stopped or not), is
 * inside an active one or holds one. */
int bd_root_overlaps(bd_catalog *cat, const char *path, int64_t except_id);
/* The same with a message (BD_ERR_EXISTS naming the root in the way), as
 * bd_source_add, bd_source_relocate and bd_source_set_active check; with
 * nesting 0 (a stopped root) only another root that is this folder counts.
 * *same gets the id of a root that is this very folder, reached any way,
 * or 0. */
bd_status bd_root_check(bd_catalog *cat, const char *path, int64_t except_id, int nesting, int64_t *same);

/* The places a backup root at path may be now, besides path itself: the
 * same folder under the home folder home ("C:\Users\Sam", "/home/sam")
 * when path is under another user's home folder next to it, the same disk
 * mounted for this user (/media/<user>/<disk>, /run/media/<user>/<disk>),
 * and with win, the same folder on each other drive letter in drives (a
 * bit per letter, A: as bit 0). win compares as Windows does, letter case
 * ignored and either slash a separator. A NULL-ended list, each entry and
 * the list malloc'd; NULL when out of memory. */
char **bd_root_candidates(const char *path, const char *home, unsigned drives, int win);

/* 1 if folder surely holds the backup root's files, as bd_source_find
 * says a root is pointed at one without asking (recover.c); found and
 * checked get how many of the files checked are there. Reads a few files. */
int bd_root_disk_there(bd_catalog *cat, int64_t source_id, const char *root);
/* Tests only: stands in for bd_volume_top (bd_root_disk_there) when it
 * returns 0 or -1; 1 asks bd_volume_top. */
extern int (*bd_test_volume_top)(const char *path, char **top, int *detachable);
int bd_source_place_sure(bd_catalog *cat, int64_t source_id, const char *folder, int64_t *found, int64_t *checked);

/* Remove a catalog setting (scan.c). 0 on success, also when it was not set. */
int bd_setting_del(bd_catalog *cat, const char *key);
/* Tests: scan as on a drive whose files have no change time (FAT), so a
 * change made with the modified time put back goes unseen, as bit rot does. */
extern int bd_test_no_change_time;

/* Give a source whose name on the drives is one of BRODALF's own (the
 * .versions tree, BRODALF.media, the catalog copy) a name of its own; its
 * new copies go under that name. */
bd_status bd_sources_fix_names(bd_catalog *cat, bd_log_fn log, void *log_ctx);

/* Tests only: hashing threads for a scan (0: the default, -1: hash on the
 * scanning thread itself). */
extern int bd_test_scan_workers;
/* Matching moved files after a scan acts as if stopped with Ctrl+C. */
extern int bd_test_stop_matching;
/* For tests: how often a scan saves part way (scan.c) instead of every few
 * minutes, in milliseconds; below 0, before every file. */
extern int64_t bd_test_scan_save_every_ms;
/* Tests: files whose path ends with this are taken for online-only cloud files. */
extern const char *bd_test_online_only;
/* Tests: a scan cannot read files whose path ends with this, as when
 * another program holds them open, unless a copy stands in for them
 * (bd_substitute_add). */
extern const char *bd_test_in_use;
/* Tests: files whose path ends so cannot be read by the scan. */
extern const char *bd_test_unreadable;
/* Tests: files whose path ends with this are taken for files Windows
 * encrypts (EFS); with bd_test_efs_unreadable set, reading such a file
 * (a scan's or a backup's) fails, as it does for a Windows user other than
 * the one it is encrypted for. */
extern const char *bd_test_efs;
/* What a backup logs when it cannot read a file Windows encrypts (%s: the file). */
#define BD_WHY_EFS_UNREADABLE                                                                              \
    "cannot read %s: Windows encrypts it, so only the Windows user it is encrypted for can read it; back up while " \
    "signed in as that user"
extern int bd_test_efs_unreadable;
/* A path to read in place of the file at path for these tests: one that
 * is not there, when it is taken for an EFS file it cannot read; NULL
 * otherwise. */
char *bd_test_efs_read_path(const char *path, int efs);
/* Tests only: what a restore writes where it restores to fails as on a
 * disk that is full once this many more bytes are written (-1: off), or
 * as on a read-only disk (bd_test_dest_read_only). */
extern int64_t bd_test_dest_room;
extern int bd_test_dest_read_only;
/* Tests only: the file system where a restore writes has this name (FAT
 * ones hold files up to bd_test_fat_limit when that is set). */
extern const char *bd_test_dest_fs_name;
/* Tests only: when not 0, flushing a file a backup found on a drive (a
 * copy it adopts or that is back) or a restore found already there fails
 * with this errno. */
extern int bd_test_found_flush_errno;
/* Tests only (compress.c): stand in for bd_fs_compressed and
 * bd_fs_set_compressed when set, and a drive then can compress files
 * (also elsewhere than Windows); a file changed is then not confirmed
 * written (bd_fs_set_compressed's -2) when bd_test_compress_flush_errno is
 * not 0. */
extern int (*bd_test_fs_compressed)(const char *path);
extern int (*bd_test_fs_set_compressed)(const char *path, int on);
extern int bd_test_compress_flush_errno;


/* ---- history.c: how every file was after any job ------------------------- */

#define BD_STR2(x) #x
#define BD_STR(x) BD_STR2(x)

/* A job begins (its row's number, 0: none could be made) and ends: what
 * changes between is said to be its doing (bd_job() in SQL). */
void bd_job_began(bd_catalog *cat, int64_t id);
void bd_job_ended(bd_catalog *cat);
/* Around a change of files that is no scan or backup (the user accepts a
 * damaged file as it is): a job of its own, over at once. */
int64_t bd_edit_begin(bd_catalog *cat);
void bd_edit_end(bd_catalog *cat);
int64_t bd_last_job(bd_catalog *cat); /* its number, 0 none */
/* What changes from here on was so since the end of that job already (0: is
 * the running job's doing again). -1: it is no change of the files, only of
 * what their paths are relative to; nothing goes into past. */
void bd_history_as(bd_catalog *cat, int64_t job);
/* Before a commit: the running job is noted as one that changed files. */
int bd_history_commit(bd_catalog *cat);
int bd_history_begin(bd_catalog *cat); /* as the catalog opens */
int bd_history_again(bd_catalog *cat); /* its triggers again (bd_dirty_again) */
int bd_history_audit(bd_catalog *cat, char *differs, size_t cap);

/* past.state, temp.then_state.state */
#define BD_PAST_DELETED 1
#define BD_PAST_LEFT_OUT 2
#define BD_PAST_UNREAD 4         /* changed, and no scan could read it */
#define BD_PAST_CLOUD 8          /* in the cloud alone */
#define BD_PAST_CLOUD_CHANGED 16 /* the cloud had a newer version */
#define BD_PAST_NOT_YET 64       /* not known yet */
/* How everything was after a job: temp.then_job gets its number (0: before
 * the first) and temp.then_state a row for each file and folder that is not
 * so any more; one without a row is as nodes says. rel_path is the place it
 * had. 0, or -1. */
int bd_state_at(bd_catalog *cat, int64_t job);
/* The job a date stands for: see bd_then in brodalf.h. */

/* SQL: when a job began, by the PC's clock: to show. */
#define BD_SQL_JOB_MS(job) "(SELECT jt.started_ms FROM jobs jt WHERE jt.id=" job ")"
/* SQL: when a scan last saw deleted node n: the last whole one of its root
 * before the one that found it gone. */
#define BD_SQL_LAST_SEEN(n)                                                                                \
    "COALESCE((SELECT ls.started_ms FROM jobs ls WHERE ls.id=(SELECT MAX(lr.job_id) FROM root_scans lr"      \
    "  WHERE lr.source_id=" n ".source_id AND lr.whole<>0 AND lr.job_id<" n ".since)),"                                       \
    " (SELECT MIN(lv.first_seen_ms) FROM versions lv WHERE lv.node_id=" n ".id), 0)"
/* SQL: the job at which the user last accepted that many files changed at
 * once: a deletion found by then is no part of a mass change. */
#define BD_SQL_ACCEPTED_JOB "COALESCE((SELECT MAX(accepted_job) FROM alarms),0)"
/* SQL: job j, which changed node n, is of a mass change of its root that
 * the user has not accepted yet. */
#define BD_SQL_IN_ALARM(n, j)                                                                              \
    "EXISTS(SELECT 1 FROM alarms al WHERE al.accepted_job IS NULL AND al.first_job<=" j                      \
    " AND (al.source_id IS NULL OR al.source_id=" n ".source_id))"
/* SQL: the first job that copied version v to a drive, or NULL. */
#define BD_SQL_TAKEN(v)                                                                                    \
    "NULLIF(MIN(COALESCE(" v ".taken_job, 9223372036854775807), COALESCE((SELECT MIN(tc.job) FROM copies tc WHERE tc.version_id=" v ".id)," \
    " 9223372036854775807)), 9223372036854775807)"
/* SQL: version v of node n, not its first contents, was found in a mass
 * change the user has not accepted yet, and no backup had copied it when
 * that was seen. */
#define BD_SQL_HELD(v, n)                                                                                  \
    "(" v ".version_no>1 AND EXISTS(SELECT 1 FROM alarms al WHERE al.accepted_job IS NULL AND al.first_job<=" v ".first_job" \
    " AND (al.source_id IS NULL OR al.source_id=" n ".source_id)"                                           \
    " AND al.found_job<=COALESCE(" BD_SQL_TAKEN(v) ",al.found_job)))"

#endif
