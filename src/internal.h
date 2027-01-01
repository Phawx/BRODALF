#ifndef BD_INTERNAL_H
#define BD_INTERNAL_H

#include "brodalf.h"
#include "platform.h"
#include "dbheader.h"
#include "sqlite3.h"

#include <stdarg.h>
#include <stdio.h>

#define BD_HASH_HEX_LEN 64
#define BD_MEDIA_DIR "BRODALF"
#define BD_MEDIA_FILE "BRODALF.media"
#define BD_VERSIONS_DIR ".versions"
#define BD_TMP_MARKER ".brodalf-tmp"
#define BD_OLDER_MARKER ".brodalf-older" /* an older file bd_catch_up put aside */

struct bd_catalog {
    sqlite3 *db;
    struct bd_pf *pf; /* the file, open (pagefile.h); db is its */
    char *path;       /* the .brodalf file */
    char *lock_path;
    void *lock;       /* bd_catalog_lock_take's handle while this catalog holds the lock */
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
    int look_at_backup; /* bd_catalog_backup_follows */
    /* Changes since the last number (bd_catalog_save): changes counts commits
     * that wrote to the main database (the commit hook) and calls of
     * bd_catalog_mark_changed; numbered is what it was then, moved on by
     * notes (bd_catalog_noted). quiet_total is what sqlite3_total_changes64
     * must be for the commit under way to be only bookkeeping
     * (bd_commit_bookkeeping; -1: none is). */
    int64_t changes, numbered, quiet_total;
    struct bd_skip_told_list *skip_told; /* what bd_skip_list_told says (scan.c) */
    int skip_defaults_added; /* lines bd_skip_list_upgrade added, not yet told */
    /* Set by bd_catalog_copy_to_media while it puts the database on a drive
     * where nothing fits (less free than the space kept free on every drive
     * for the database's copies): bd_app_to_media then leaves BRODALF's own
     * program out, which would only take that room (critique 0.25.0, W12). */
    int app_no_room;
    /* The last bd_catalog_copy_to_media failed before it wrote anything to
     * the drive: the database on this PC could not be written. */
    int copy_not_saved;
    int copy_put; /* the last bd_catalog_copy_to_media wrote one: none was due, or it failed, else */
    struct bd_put_result *put; /* dbcopy.c: copies written, their lists not yet */
    int n_put;
    struct bd_first_copy *first; /* ... and those put there before the first file of the backup that runs */
    int n_first;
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
    struct bd_queue *queue; /* the files some drive has yet to get (queue.c) */
    /* temp.same_now is as bd_same_contents filled it when bd_memo_key was
     * same_key - 1 (same_key 0: it did not); same_any 0: it is empty. */
    int64_t same_key;
    int same_any;
    int same_asked; /* contents looked up for a view since then (bd_same_contents) */
    /* Who uses the TEMP tables of a restore now (restore_tables in
     * backup.c), and the restore that runs, with what it asked for. */
    int same_holds, restoring;
    int64_t restore_whos; /* temp.restore_pick.who, the last given */
    /* The files of an earlier burst (bd_list_earlier_burst), as they were
     * when changes was burst_at - 1 (0: not looked for). */
    int64_t change_jobs_at; /* so for temp.change_ver (bd_change_jobs) */
    int change_jobs;
    int64_t burst_at, *burst;
    size_t burst_n;
    bd_restore_opts restore_opts;
    int substitutes; /* files read from a shadow copy now (temp.substitute) */
    /* The disks of the backup roots, read once while the catalog is open
     * (scan.c, by the volume each root is on). */
    struct disk_seen *disks_seen;
    size_t n_disks_seen;
    /* Where each drive was before it was plugged in in this session (media.c). */
    struct drive_before *drives_before;
    size_t n_drives_before;
    int damaged;    /* the failure under way is about the file itself (bd_open_damaged) */
    int went_away;  /* its disk went while it was open, and it is not open again yet (bd_catalog_reopen) */
    int recovering; /* opened by a recovery, before it is what it will be */
    /* The last failure came from a disk that is full, read-only or refused
     * the write (the errno; 0: some other failure), for
     * bd_catalog_failed_on_disk. */
    int fail_errno;
    /* Opened to read (bd_catalog_open_read): nothing is written, and no lock
     * file made. */
    int reading;
    int64_t look_unlisted; /* then: a drive to go through for files no list names, with nothing to write when it has none (unlisted.c) */
    int64_t stays;         /* the drive whose folder the person named: found at another place too, that one is the other disk (bd_media_stay) */
    int look_light;        /* a drive is gone through for what no list names, with no doubt about what is listed (unlisted.c) */
    int64_t gone_noted;     /* 1 + changes as the versions that no good copy is known of were noted last (bd_gone_note); 0 not yet */
    int64_t strays_of, strays_n; /* the drive whose folders list more files that no list names than before, and how many (gone.c) */
    int stand_quiet;       /* what is written to media.standing now is no news of now (drivenews.c) */
    int64_t other_swaps;   /* how often a drive's record and that of one of its other disks changed places (otherdisk.c) */
    /* What bd_catalog_log_aside says; "" nothing. */
    char log_aside[32];
    /* While it is: what looks at the drives have learnt (looked.c), to be put
     * in the database once the command is done (bd_catalog_close_keeping).
     * in_memory: it is to be written nowhere (bd_catalog_keep_in_memory). */
    struct bd_looked *looked;
    int in_memory;
    /* It was to be opened for writing and its folder or file cannot be
     * written: open as for reading (bd_catalog_read_only). The errno met. */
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

/* Commit the open transaction. When sqlite3_total_changes64 is still total
 * (the caller's count once it wrote its bookkeeping and nothing else), the
 * commit is no change that makes a drive's copy of the database old. 0, or
 * -1. */
int bd_commit_bookkeeping(bd_catalog *cat, int64_t total);

/* Step q to its next row: 1 there is one; 0 none is left, or the database
 * could not be read on (its file damaged, a disk that is full or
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
char *bd_folder_of(const char *path); /* of a full path, with either slash; "" none */
const char *bd_rel_basename(const char *rel);

/* Hash a file with BLAKE3. If copy_to is non-NULL the bytes are also written
 * there. hex_out receives 64 hex chars plus NUL. 0 on success; on failure
 * -1 for read errors, -2 for write errors, -4 when the job was cancelled
 * (checked between blocks). */
/* A text's key: 32 hex digits of its BLAKE3 hash, where the text itself is
 * not to be kept. */
void bd_text_key(const char *text, char out[33]);
int bd_hash_file(const char *path, FILE *copy_to, char hex_out[BD_HASH_HEX_LEN + 1], int64_t *size_out);

/* What contents look like (looks.c), as versions.looks has it. NULL there,
 * UNKNOWN here: empty, or not looked at. Every function here that reads a file for
 * its hash leaves what it looked like in bd_looks_last, for the thread it ran on. */
#define LOOKS_TEXT 1  /* text, and nowhere noise where it was looked at */
#define LOOKS_KNOWN 2 /* a type known by its mark; whether all that follows is as it was written cannot be told */
#define LOOKS_OTHER 3 /* neither, with some structure */
#define LOOKS_NOISE 4 /* neither, and none: encrypted, or compressed with no mark of it */
#define LOOKS_WEAK 5  /* noise that begins with the two bytes of a type: one in some ten thousand encrypted files does so by chance */
#define LOOKS_WHOLE 6 /* a type known by its mark, and followed to its end */
#define LOOKS_MARK 7  /* the mark of a type, and noise where the type goes on */
#define LOOKS_PART 8  /* it begins as a type or as text does, and further on noise is where it cannot be */
#define LOOKS_ODD 10  /* a type known by its mark, of which something is not where it has to be; no noise can be told there */
#define LOOKS_MIXED 9 /* neither, with some structure at the start and noise further on */
enum { BD_LOOKS_UNKNOWN = 0, BD_LOOKS_TEXT = LOOKS_TEXT, BD_LOOKS_KNOWN = LOOKS_KNOWN, BD_LOOKS_OTHER = LOOKS_OTHER, BD_LOOKS_NOISE = LOOKS_NOISE, BD_LOOKS_WEAK = LOOKS_WEAK,
       BD_LOOKS_WHOLE = LOOKS_WHOLE, BD_LOOKS_MARK = LOOKS_MARK, BD_LOOKS_PART = LOOKS_PART, BD_LOOKS_MIXED = LOOKS_MIXED, BD_LOOKS_ODD = LOOKS_ODD };
#define BD_LOOKS_HEAD 4096
enum { BD_FOLLOW_PLACES = 8 };
/* One file, as it goes by: begun, fed all its bytes in their order, ended. */
typedef struct {
    int64_t pos;                   /* bytes that went by */
    int first, type;               /* by the first block: BD_LOOKS_*, and how it is followed */
    int told;                      /* by the first block alone */
    int walk, steps, faults;       /* how far that came; certain things found, and missing */
    int little, over, wave, pictures;
    int plain;                     /* sound or a picture that is not packed: never noise */
    struct { int64_t at; uint16_t need; uint8_t kind, scan; } place[BD_FOLLOW_PLACES]; /* to be looked at next */
    int n_places;
    uint8_t scan_for;
    int64_t done, since, untold, broken_at; /* untold: the longest stretch that nothing was told of */
    int64_t crc_at, crc_end;
    uint32_t crc;
    int64_t block_at;
    int blocks, noisy, doubts; /* doubts: of which a part is noise */
    int pieced;                /* text, with noise in short pieces of it (is_pieced); or noise where its first bytes should say what it is */
    const uint8_t *now;
    size_t n_now, n_head, n_piece, n_block, n_tail;
    uint8_t head[BD_LOOKS_HEAD], piece[BD_LOOKS_HEAD], block[BD_LOOKS_HEAD], tail[BD_LOOKS_HEAD]; /* not cleared */
} bd_follow;
void bd_follow_begin(bd_follow *l);
void bd_follow_feed(bd_follow *l, const void *data, size_t n);
int bd_follow_end(bd_follow *l); /* BD_LOOKS_* */
void bd_follow_wipe(bd_follow *l); /* what it holds of the file */
int bd_looks_of(const void *data, size_t n); /* all of it at once */
/* What became of a file that looked like was, by what it looks like now. */
#define TURN_NOISE 1  /* it was text, of a known type or had a structure, and is noise, whole or from some place on: as encryption leaves it */
#define TURN_OTHER 2  /* it was text or of a known type, and is something else that is neither */
#define TURN_NOISY 3  /* noise before and now */
#define TURN_NAMED 4  /* noise before and now, and its name has got an ending (changes.c) */
#define TURN_UNTOLD 5 /* it cannot be told whether it is as its program wrote it; 0: it is */
enum { BD_TURN_NOISE = TURN_NOISE, BD_TURN_OTHER = TURN_OTHER, BD_TURN_NOISY = TURN_NOISY, BD_TURN_UNTOLD = TURN_UNTOLD };
int bd_looks_something(int looks); /* text or a known type, as a whole or as far as it can be told */
int bd_looks_turned(int was, int64_t was_size, int now, int64_t size); /* in SQL: bd_turned(looks, size, looks, size) */
int bd_looks_register(bd_catalog *cat); /* for SQL: this, bd_usual, bd_typed */
int bd_ending_typed(const char *name); /* 1 of text or of a type with a mark, 2 of files packed; in SQL: bd_typed(name) */
int bd_ending_own(const char *name);   /* of a program with which people encrypt, in the place of the name's */
int bd_ending_person(const char *name, int looks); /* behind the whole name of another: of a program of the person's */
int bd_ending_usual(const char *name); /* of an archiver, a converter, a person's own copy; in SQL: bd_usual(name) */
void bd_looks_set(int looks);
int bd_looks_last(void);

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
 * -2 every copy failed, -4 cancelled.
 * Where holes[i] is set plain copy i may have holes (bd_sink): it reads the
 * same, and the hash is of every byte. holes may be NULL. */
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
/* A small file sealed in memory: what bd_seal_* writes for n bytes, into out
 * (bd_sealed_size(n) bytes). 0; -1 no random numbers, nothing usable in out. */
size_t bd_sealed_size(size_t n);
int bd_seal_mem(const uint8_t key[32], const void *data, size_t n, uint8_t *out);
/* ... and back: a whole sealed file of n bytes, out taking n. The bytes of
 * the file; -3 damaged. */
int64_t bd_unseal_mem(const uint8_t key[32], const uint8_t *in, size_t n, uint8_t *out);
/* A BLAKE3 hash as BRODALF writes them. */
void bd_hash_hex(const uint8_t h[32], char out[BD_HASH_HEX_LEN + 1]);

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
/* Tests only: its folders are the volumes that are plugged in, and no real one
 * is looked at (bd_volume_tops, bd_media_find_any); on Linux those of them that
 * are the top of one, as bd_test_volume_top says. */
extern const char *bd_test_mounts;
/* Tests only: every drive's allocation unit is this many bytes (0: ask
 * the file system). */
extern int64_t bd_test_cluster_bytes;
/* Tests only: how long a backup waits for a database that cannot be written
 * (its disk full) to take writes again (ms). */
extern int bd_test_db_wait_ms;
/* Tests only: every drive's file system has this name, and with
 * bd_test_fat_limit > 0 a FAT drive holds files up to that many bytes
 * (instead of 4 GiB less one). */
extern const char *bd_test_fs_name;
extern int64_t bd_test_fat_limit;
/* The biggest file (as stored, sealing included) the drive can hold, or -1
 * for no known limit; root is where it is plugged in, or NULL. */
int64_t bd_drive_file_limit(bd_catalog *cat, int64_t media_id, const char *root);

/* media.secondary: 1 an extra place, BD_OTHER_DISK another disk with the ID of a
 * drive (otherdisk.c): not one of the N copies either. SQL: o is one of drive m. */
#define BD_OTHER_DISK 2
#define BD_SQL_OTHER_DISK(o, m) "(" o ".uuid>" m ".uuid||'~' AND " o ".uuid<" m ".uuid||'~~')"
/* SQL: a copy counts toward the copies you want, unless its drive is
 * marked lost or broken (bd_media_mark_lost) or is an extra place for
 * starred files (a Dropbox folder, a share): those are a second line, not
 * one of the N full sets. */
#define BD_SQL_COUNTS_MEDIA(mid) \
    "NOT EXISTS(SELECT 1 FROM media dn WHERE dn.id=" mid " AND (dn.secondary<>0 OR NOT drive_counts(dn.standing)))"
/* Nor is a copy counted that is on the physical disk of its file's backup
 * root, as one disk failure would lose both; c must have version_id and
 * media_id. +ds.id: the copy's root is looked up only for a drive on some
 * root's disk, not for every copy. */
#define BD_SQL_COUNTS(c) \
    "NOT EXISTS(SELECT 1 FROM media dm WHERE dm.id=" c ".media_id AND (dm.secondary<>0 OR NOT drive_counts(dm.standing)" \
    " OR EXISTS(SELECT 1 FROM sources ds WHERE ds.disk_id=dm.disk_id AND ds.active<>0 AND +ds.id=" \
    "(SELECT sn.source_id FROM versions sv JOIN nodes sn ON sn.id=sv.node_id WHERE sv.id=" c ".version_id))))"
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

/* SQL: the physical disk drive mid is on (disks.c), a number; one of its own
 * for a drive whose disk was never read. */
#define BD_SQL_DISK(mid) "(SELECT COALESCE(dn.disk_id,-dn.id) FROM media dn WHERE dn.id=" mid ")"
/* Whether the copies on a drive count at all (it is no extra place, not
 * lost, broken, wiped, failing, in doubt, and passed its last test; whether
 * it is on the disk of the files is BD_SQL_COUNTS' part). The one answer to
 * that, from media.standing. */
int bd_drive_counts(bd_catalog *cat, int64_t media_id);
/* The SQL functions that say what media.standing means (drive_counts,
 * drive_gone, drive_uncounted, drive_doubt, drive_lost_why, drive_wiped,
 * drive_maybe_wiped), and the view temp.same_disk (media_id, source_id: on
 * the disk of that backup root). When the database opens. 0, or -1. */
int bd_drives_sql(bd_catalog *cat);
/* How many distinct disks hold the copies c (an aggregate). */
#define BD_SQL_COPIES(c) "COUNT(DISTINCT " BD_SQL_DISK(c ".media_id") ")"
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
void bd_drives_before_free(bd_catalog *cat);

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
/* ---- drivelook.c: what a drive really holds of the copies recorded on it */

/* What was found of a drive's copies on a disk. */
typedef bd_drive_found bd_copies_found;
/* Looked at the plugged-in drive at root: every copy on it by name and size,
 * held against what its folders list, and a few small ones read through.
 * Those that are not right are marked so, as a check marks them. When other
 * files stand where they were, or other contents, as ransomware leaves them,
 * the drive is BD_STAND_HIT. _backup: one to it begins (bd_catalog_cancel
 * stops the look, and the backup finds that out). _connected: it was just
 * plugged in. Then a sample does when its folders take more than a moment to
 * list, unless one of those is not right, or a copy was found missing since
 * every copy was last looked for; and it is told whether it is an older copy
 * of itself. */
void bd_media_look_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
void bd_media_look_backup(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
void bd_media_look_connected(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
/* When every copy on the drive was last looked for by name and size (0:
 * never); whether that was since it was plugged in now; and that a check which
 * began at when_ms did it. */
int64_t bd_looked_through(bd_catalog *cat, int64_t media_id);
int bd_looked_since_plugged(bd_catalog *cat, int64_t media_id);
void bd_looked_by_check(bd_catalog *cat, int64_t media_id, int64_t when_ms);
/* The same quick look at any disk, which changes nothing; what it comes to:
 * replaced as ransomware does; none of them left. */
void bd_media_find_copies(bd_catalog *cat, int64_t media_id, const char *root, bd_copies_found *out);
int bd_looks_replaced(const bd_copies_found *f);
/* A drive (0: a backup root's folder) was just found to hold other files, as
 * ransomware leaves it: this PC is no longer said to be clean. */
void bd_ransom_raise(bd_catalog *cat, int64_t media_id);
/* That a drive gives read errors, and what to do. */
void bd_say_read_errors(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx);
void bd_ransom_new_change(bd_catalog *cat); /* many files changed at once: nobody said since that this PC is clean */
int bd_roots_replaced(bd_catalog *cat); /* the backup roots in use that are held so */
int bd_none_left(const bd_copies_found *f);
/* Whole files on a drive that the database has no copy recorded of
 * (unlisted.c). Looked for in dir, the drive's folder of the database, for
 * the database attached as schema ("main", or one being taken in), whose
 * number for the drive is media_id, with its master key or NULL. Those that
 * are a version it knows are recorded as copies. */
bd_status bd_unlisted_find(bd_catalog *cat, const char *schema, int64_t media_id, const char *dir, const uint8_t *key, bd_unlisted *out);
/* May the drive hold such files? They are looked for once, as it is plugged
 * in (bd_unlisted_look, which does nothing when it is not due). */
int bd_unlisted_due(bd_catalog *cat, int64_t media_id);
void bd_unlisted_due_set(bd_catalog *cat, int64_t media_id, int due);
void bd_unlisted_due_all(bd_catalog *cat);
void bd_unlisted_look(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx);
/* Every copy on the drive was read: the files beside them, that no list names. */
void bd_unlisted_checked(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx);
/* What is said to be gone, or to be on other drives too, only when that is
 * certain (gone.c). bd_gone_note: which older versions and deleted files have
 * no good copy that is known of, as of now; before drives are gone through for
 * them (bd_unlisted_look, of a drive that bd_gone_due says was not since). */
void bd_gone_note(bd_catalog *cat);
int bd_gone_due(bd_catalog *cat, int64_t media_id);
void bd_gone_looked(bd_catalog *cat, int64_t media_id);
/* The drive's folders list n files that no list names; _looked: it was gone
 * through for them, and taken of them have a copy recorded now. */
void bd_strays_seen(bd_catalog *cat, int64_t media_id, int64_t n);
void bd_strays_looked(bd_catalog *cat, int64_t media_id, int64_t taken);
/* media.known. _unknown: another copy of the database may have been used with
 * any disk but those plugged in (all: with those too). _note_known: the drive is
 * plugged in, and was looked at. */
void bd_disks_unknown(bd_catalog *cat, int all);
void bd_disk_note_known(bd_catalog *cat, int64_t media_id);
/* A file on the drive named like half a copy (rel, of size bytes) may be all
 * of one: its contents are a version that has no good copy there under its own
 * name, or that cannot be told (encrypted and no key, a copy of the database
 * there that knows more). Never removed then. Opened for a run through the
 * drive's folder dir; nothing is read until a size fits. */
typedef struct bd_whole_temps bd_whole_temps;
bd_whole_temps *bd_whole_temps_open(bd_catalog *cat, int64_t media_id, const char *dir);
int bd_whole_temp(bd_whole_temps *w, const char *rel, int64_t size);
void bd_whole_temps_close(bd_whole_temps *w);
/* Leftovers are to be removed: whole copies among them get their names first. */
void bd_unlisted_before_removal(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx);
/* Files edited after the scan, read again by a backup and noted on the drive
 * (reread.c). hash: the contents copied; was: those the database had. */
typedef struct {
    char *source, *rel;
    char hash[BD_HASH_HEX_LEN + 1], was[BD_HASH_HEX_LEN + 1];
    int64_t size, mtime_ns, at_ms, job_uid;
    size_t seq;
} bd_reread;
typedef struct { bd_reread *v; size_t n, cap; int64_t locked; int lists; } bd_rereads; /* locked: lines that need the key; lists: files */
typedef struct bd_reread_list bd_reread_list;
int bd_reread_note(bd_catalog *cat, bd_reread_list **list, int64_t media_id, int64_t job, const uint8_t *key, const bd_reread *r);
void bd_reread_flush(bd_reread_list *l); /* before the copies it names get their names */
void bd_reread_close(bd_reread_list *l);
int bd_rereads_read(const char *dir, const uint8_t *key, bd_rereads *out); /* in the order of the time; -1 not all could be read */
int bd_rereads_there(const char *dir); /* any such list */
void bd_rereads_free(bd_rereads *r);
int64_t bd_rereads_unknown(bd_catalog *cat, const char *dir, const uint8_t *key, int64_t *before); /* files whose last such contents the database does not know; before: of them, how many it knows as the scan before had them */
void bd_rereads_tidy(bd_catalog *cat, int64_t media_id); /* lists that a copy of the database there knows all of go */
/* Which contents are a file's last, when a backup read it again and was cut
 * off (unlisted.c; the rule is there). When it was read: the backup's job, as
 * the database numbers it, or the last one before that where it does not know
 * the backup; and the time, to tell two such apart. */
typedef struct { int64_t job, ms; } bd_read_at;
bd_read_at bd_read_when(bd_catalog *cat, const char *schema, int64_t backup /* jobs.uid */, int64_t ms);
/* The first job since that saw the file in the database schema, so that what
 * the backup read is not its last contents; 0 none, -1 on an error. */
int64_t bd_seen_since(bd_catalog *cat, const char *schema, int64_t node, bd_read_at at);
/* 1 when a job with this note is one in which files got such contents. */
int bd_read_note(const char *note, int64_t *backup, int64_t *ms);
#define BD_SQL_REREAD_KNOWN                                                                                 \
    "SELECT 1 FROM versions v WHERE v.hash=?3 AND v.node_id IN (SELECT n.id FROM nodes n WHERE n.source_id=(SELECT id FROM sources WHERE name=?1)" \
    " AND n.rel_path=?2 AND n.is_dir=0 UNION ALL SELECT p.node_id FROM past p WHERE p.source_id=(SELECT id FROM sources WHERE name=?1) AND p.rel_path=?2)"
/* Before the first file of a backup is copied to the drives (what is to be
 * copied: temp.bk_order; before_job: the last job before the backup's own):
 * a copy of the database as it is on each that gets something, but where the
 * newest there knows all of it. out: for each drive what came of it. How
 * many were put. The copy from the end takes its place
 * (bd_catalog_copy_to_media). dbcopy.c. */
typedef struct {
    int tried;
    bd_status s;
    int why; /* what the drive's disk refused (errno), or 0 */
    int64_t bytes;
    char err[1024];
} bd_first_put;
int bd_catalog_copy_first(bd_catalog *cat, const int64_t *media_ids, int n, int64_t before_job, bd_first_put *out);
int64_t bd_first_copy_bytes(bd_catalog *cat, int64_t media_id); /* what that one takes there until then */
void bd_first_copies_free(bd_catalog *cat);
/* A backup to the drive was cut off: the copy of the database there may have
 * no list of newest copies beside it. */
void bd_media_note_cut_backup(bd_catalog *cat, int64_t media_id);
int bd_media_has_lists(bd_catalog *cat, int64_t media_id); /* neither encrypted nor with hidden names (newest.c) */
int bd_media_copy_not_held(bd_catalog *cat, int64_t media_id); /* one on the drive knows, or may know, more (dbcopy.c) */
int bd_media_copy_apart(bd_catalog *cat, int64_t media_id); /* ... or one that cannot be opened: what is there may be newer than this database (drivesays.c) */
void bd_unlisted_keep(bd_catalog *cat, int64_t media_id, const bd_unlisted *u);
int bd_unlisted_apart(bd_catalog *cat, int64_t media_id); /* files a backup read again are whole on the drive, and go in with its copy of the database */
/* rel is there, of the size it was written with; dir ends in a slash. */
int bd_copy_there(const char *dir, const char *rel, int64_t stored_size);
/* media.c's, for drivelook.c. */
/* Around each look at a drive (looked.c): what it writes to the database is
 * noted while that is open only to read. They may be nested. */
void bd_looked_begin(bd_catalog *cat);
void bd_looked_end(bd_catalog *cat);
void bd_looked_free(bd_catalog *cat);
/* The rows a look wrote, taken out of a database open to read, and put into
 * the same one open for writing: NULL when there is nothing to keep; 0, 1
 * when the database is not as it was then, or -1. Freed by bd_looked_put. */
struct bd_looked *bd_looked_take(bd_catalog *cat);
int bd_looked_put(bd_catalog *cat, struct bd_looked *l);
void bd_looked_drop(struct bd_looked *l);
int bd_look_due(bd_catalog *cat, int64_t media_id);
void bd_look_due_set(bd_catalog *cat, int64_t media_id, int due);
/* A folder in BRODALF's folder on the drive that was found under another name
 * (bd_list_renamed_inside) has its own again: 1. */
int bd_renamed_back(bd_catalog *cat, int64_t media_id, const char *root);
void bd_note_older_disk(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
/* drivefind.c. The disk at root, which has none of the drive's copies where
 * they belong and where the drive was last: 2 it is that drive's disk, so they
 * are gone from there; 1 nothing tells it from it, so it may be; 0 it says that
 * it is another disk, or it is the volume of another drive or a backup root.
 * bd_media_disk_elsewhere: the same for a disk that is somewhere else. */
int bd_wiped_disk_is(bd_catalog *cat, int64_t media_id, const char *root);
int bd_volume_of_its_own(bd_catalog *cat, int64_t media_id, const char *root);
/* The folder path, on the volume whose top is top: malloc'd, or NULL when it is a
 * volume's top itself. */
char *bd_same_place_on(const char *path, const char *top);
/* The drive was set up in a folder of its disk that is root now, and gone: the
 * disk is there, or one that may be it (wherever it is plugged in). */
int bd_wiped_disk_there(bd_catalog *cat, int64_t media_id, const char *root);
int bd_media_disk_elsewhere(bd_catalog *cat, int64_t media_id, const char *root);
/* The drive is plugged in with its ID file, on the disk that hw was read of. */
void bd_media_found_there(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw);
/* The drive was just set up at root: every disk that looks like one of the drives and was
 * seen without copies is not it either. */
void bd_media_told_begin(bd_catalog *cat, int64_t media_id, const char *root);
/* The database was recovered from copy: the drive that is on is where the copy
 * is, in whatever folder that is; or, where it cannot be used like that, it
 * stands as moved. */
void bd_media_copy_was_at(bd_catalog *cat, const char *copy);
/* Each folder of any database's that is somewhere under base, as far as it is
 * looked for there; fn not 0: stop. How many. */
typedef int (*bd_folder_fn)(void *ctx, const char *folder);
int bd_find_moved_folders(const char *base, bd_folder_fn fn, void *ctx);
/* The two are one folder, or on one of the volumes plugged in. */
int bd_one_volume(const char *a, const char *b);
/* media.c's, for drivefind.c. */
char *bd_media_last_root(bd_catalog *cat, int64_t media_id);
/* media.seen_at and belongs_at, malloc'd or NULL (BD_STAND_MOVED, _LIKELY_WIPED). */
void bd_media_seen_at(bd_catalog *cat, int64_t media_id, char **seen_at, char **belongs_at);
bd_status bd_fail_moved(bd_catalog *cat, const char *root, const bd_moved_folder *m);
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
/* Names of copies on a drive (backup.c): the plain path rel with tag before
 * its extension and suffix after it, never cut where names are hidden; and
 * where it goes under .versions, the tag "v<N>" or another. malloc'd. */
char *bd_copy_rel_with(int hide_names, const char *rel, const char *tag, const char *suffix);
char *bd_copy_versions_rel(int hide_names, const char *dest_rel, const char *tag);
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
    "NOT EXISTS(SELECT 1 FROM media dn WHERE dn.id=" c ".media_id AND drive_gone(dn.standing))"
/* SQL: the drive with id m failed the drive test: it holds less than it
 * says, so its copies are read last (critique 0.23.0, U113). */
#define BD_SQL_TEST_FAILED(m) \
    "COALESCE((SELECT tf.result='failed' FROM drive_tests tf WHERE tf.media_id=" m " AND tf.result IN ('passed','failed')" \
    " ORDER BY tf.id DESC LIMIT 1),0)"
/* SQL: test data waits on it to be read back. */
#define BD_SQL_TEST_WAITS(m) \
    "EXISTS(SELECT 1 FROM drive_tests tw WHERE tw.media_id=" m " AND tw.result IS NULL AND tw.written>0)"
/* SQL: how far from first the drive with id m is read from, by a restore and
 * in its plan: 0 its copies count, or it is an extra place; 1 they do not
 * count, but it reads as any other (found on two disks, marked lost and
 * plugged in after all); 2 the disk itself is in doubt (marked broken,
 * failing, failed the drive test). bd_pass_drive.rank. */
#define BD_SQL_READ_RANK(m)                                                                              \
    "(SELECT CASE WHEN " BD_SQL_TEST_FAILED("rm.id") " OR drive_lost_why(rm.standing)='broken'"            \
    " OR drive_uncounted(rm.standing) IN (2,4) THEN 2"                                                    \
    " WHEN rm.secondary=" BD_STR(BD_OTHER_DISK) " OR (rm.secondary=0 AND NOT drive_counts(rm.standing)) THEN 1 ELSE 0 END FROM media rm WHERE rm.id=" m ")"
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
 * which the contents were current. */
#define BD_SQL_RECENT_FIRST(v) v ".current_seq DESC, " v ".version_no DESC"
/* SQL: the version of node n a restore brings back, the latest backed-up
 * state: the current version if it can be restored from, else the other
 * version that can and was current most recently (its newest contents were
 * never backed up, as when ransomware or a bad edit changed it after the
 * last backup; a version thrown away before then is not brought back),
 * else the current version. Never what something encrypted (temp.change_ver,
 * bd_change_jobs) in place of contents from before that, unless what the file holds now is
 * later than that, and is of a change too, or may be, or no other version is on a drive: a
 * file that was taken back to what it held before never gets what the change left. */
#define BD_SQL_LEFT_BY_CHANGE(vid) "EXISTS(SELECT 1 FROM temp.change_ver lv WHERE lv.id=" vid " AND lv.how IN (1,2))"
#define BD_SQL_LATEST_VERSION(n, more)                                                                 \
    "(SELECT ov.id FROM versions ov WHERE ov.node_id=" n ".id AND " BD_SQL_RESTORABLE_OWN("ov.id") more    \
    "  ORDER BY " BD_SQL_RECENT_FIRST("ov") " LIMIT 1)"
#define BD_SQL_THAN_NOW(n) " AND ov.first_job<(SELECT nv.first_job FROM versions nv WHERE nv.id=" n ".current_version_id)"
#define BD_SQL_RESTORE_VERSION(n)                                                                      \
    "(CASE WHEN " BD_SQL_RESTORABLE(n ".current_version_id") " THEN " n ".current_version_id ELSE"       \
    " COALESCE(" BD_SQL_LATEST_VERSION(n, " AND (NOT " BD_SQL_LEFT_BY_CHANGE("ov.id") " OR " BD_SQL_LEFT_BY_CHANGE(n ".current_version_id") \
    "   OR (EXISTS(SELECT 1 FROM temp.change_ver lc WHERE lc.id=" n ".current_version_id)" BD_SQL_THAN_NOW(n) "))") ", "  \
    BD_SQL_LATEST_VERSION(n, BD_SQL_THAN_NOW(n)) ", " n ".current_version_id) END)"
/* SQL: a drive plugged in now has that version of node n, in a copy of its own
 * or, of what the file holds now, in one of another file (temp.same_now; for
 * n whose id is node, whose current version is current, and whose version to
 * restore is vid). own, alike: more that is asked of a copy bc of the drive
 * bm, and of so (temp.same_on). */
#define BD_SQL_BRINGS_FROM(vid, current, own, alike)                                                     \
    "(EXISTS(SELECT 1 FROM copies bc JOIN temp.connected bk ON bk.media_id=bc.media_id JOIN media bm ON bm.id=bc.media_id" \
    "  WHERE bc.version_id=" vid " AND bc.state='ok'" own ")"                                            \
    " OR (" vid "=" current " AND EXISTS(SELECT 1 FROM temp.same_now sn JOIN versions bv ON bv.id=sn.version_id"  \
    "  JOIN temp.same_on so ON so.hash=bv.hash AND so.size=bv.size JOIN temp.connected bk ON bk.media_id=so.media_id" \
    "  JOIN media bm ON bm.id=so.media_id WHERE sn.version_id=" vid alike ")))"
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
/* nodes.ctime_ns of a file the next scan reads whatever its size and times
 * say: what is there is not known to be the version on record. */
#define BD_CTIME_READ_AGAIN (-1)
/* parted.kind: what another copy of this database, or this one before it was
 * recovered, knew of a file otherwise than it is here. */
#define BD_PARTED_CONTENTS 1 /* changed there too: version_id */
#define BD_PARTED_NAME 2     /* renamed or moved there: rel_path */
#define BD_PARTED_DELETED 3  /* deleted there */
/* A file's size as last found, also when it could not be read then. */
#define BD_SQL_SIZE_NOW(n) "(CASE WHEN " BD_SQL_UNREAD(n) " THEN COALESCE(" n ".unread_size," n ".size) ELSE " n ".size END)"
/* How many bytes of file n (its version of size bytes) are holes; 0 when
 * none are known. */
#define BD_SQL_HOLES(n, size)                                                                              \
    "(CASE WHEN " n ".data_bytes IS NOT NULL AND " n ".data_size=" size " AND " n ".data_size-" n ".data_bytes>=" BD_HOLES_MIN_SQL \
    " THEN " n ".data_size-" n ".data_bytes ELSE 0 END)"

/* SQL: contents that looked like o look like n now as encryption leaves them
 * (bd_looks_turned). NOISY: both do, so that it cannot be told. */
#define TURNED(o, n) "(bd_turned(" o ".looks," o ".size," n ".looks," n ".size) IN (" BD_STR(TURN_NOISE) "," BD_STR(TURN_OTHER) "))"
#define NOISY(o, n) "(bd_turned(" o ".looks," o ".size," n ".looks," n ".size)=" BD_STR(TURN_NOISY) ")"
/* SQL: looks of contents that are, or may be, what encryption leaves. */
#define LOOKS_NOT_TOLD "(" BD_STR(LOOKS_OTHER) "," BD_STR(LOOKS_NOISE) "," BD_STR(LOOKS_MARK) "," BD_STR(LOOKS_PART) "," BD_STR(LOOKS_MIXED) ")"
#define BD_LOOKS_BROKEN(looks) ((looks) == BD_LOOKS_NOISE || (looks) == BD_LOOKS_MARK || (looks) == BD_LOOKS_PART)

/* An earlier burst of a mass change: a scan, in the week before the change, that
 * rewrote at least this many of the files the change counts (U111); or that many
 * other files, and at least one in BURST_SHARE of all (critique 0.25.0, 6). */
#define BURST_MIN_FILES 10
#define BURST_WINDOW_MS (7 * 86400000LL)
#define BURST_SHARE 20
/* 1 when so many files changed that bd_mass_change_hold has something to
 * mark (or that could not be told). */
int bd_mass_change_large(bd_catalog *cat);
/* At the end of the scan scan_job: an alarm where many files changed (bd_mass_change_hold),
 * or did with those that backups since the scan before it read again and copied. */
bd_status bd_mass_change_hold_scan(bd_catalog *cat, int64_t scan_job);
/* Before that: files of an attack that were cleared away count as seen, and an alarm of
 * which nothing is left as the change left it ends (changes.c). In a transaction of its own. */
int bd_change_clear(bd_catalog *cat, int64_t scan_job, bd_scan_stats *stats, bd_log_fn log, void *log_ctx);
int bd_alarms_changed(bd_catalog *cat, int64_t first); /* what waits, or no longer does, from job first on: files are weighed again */
/* What the changes of many files at once hit, file by file (changes.c), those that
 * were backed up and those that wait for the person's word, and files that look
 * encrypted and are too few for a change:
 *  temp.change_ver: versions that came with one: id, node_id, job, ev (which
 *    change; 0 the one that waits), how (CHANGE_*), told (a file that was new with it is
 *    certainly of it: <name>.<an ending of its own>), anew (the file came with it: whatever it held before that
 *    was another life of its name), turned (it looks encrypted, and did not before);
 *  temp.change_went: files that went from their folders with one: node_id, job, ev;
 *    paired: others came in their place;
 *  temp.change_still: files in whose place one put another, while a scan of that time found them under a new name: node_id, job, ev;
 *  temp.change_ev: each change: first and last, the first and the last job of it;
 *    own to core_end the scans that were asked about, scan the one that raised the alarm, core the
 *    first of them that hit files; answered, yours: event.answered and event.yours in changes.c;
 *    mine: with an ending that a person's programs give (event.mine in changes.c).
 * 1 when there are any, 0, or -1. */
#define CHANGE_HIT 1    /* it turned from text or a known type to noise */
#define CHANGE_UNSURE 2 /* whether the change left it so cannot be told: noise before too, or unknown, or found by the scan
                         * that raised the alarm, whatever it looks like. Taken with it, and named */
#define CHANGE_KEPT 3   /* the same, found by a scan that raised none: no part of it, and named */
#define CHANGE_ALL 4    /* of a change that did not encrypt, which is all that its scans found */
int bd_change_jobs(bd_catalog *cat);
/* The scans of the week before the change that waits which look like the beginning of
 * it, by how many files they found rewritten (bursts_of in backup.c): each into
 * temp.change_own, with src -1. 0, or -1. */
int bd_change_bursts(bd_catalog *cat);
/* Which of them a restore or a catch-up undoes, into temp.change_pick(ev, from_job):
 * those that go on at since_ms or later, what came with them from then on; but none
 * that gave its files an ending of a person's programs after one that did otherwise: that
 * is the person's own. 1 there are any, 0, or -1. */
int bd_change_pick(bd_catalog *cat, int64_t since_ms);
/* SQL: version v is not what its file held first. By the history too: a version that
 * came with another copy of the database keeps the number it had there. */
#define BD_SQL_NOT_FIRST(v)                                                                                 \
    "(" v ".version_no>1 OR EXISTS(SELECT 1 FROM past ep WHERE ep.node_id=" v ".node_id AND ep.to_job<=" v ".first_job AND ep.version_id<>" v ".id))"
/* SQL: the changes that nothing undoes or holds back unless the person gives their date: they
 * said that they made them, and nothing in them looks encrypted. */
#define BD_SQL_YOURS "(SELECT ev FROM temp.change_ev WHERE yours)"
/* SQL: job j is of one of those: no burst before another change, and nothing to go back behind. */
#define BD_SQL_YOURS_JOB(j) "EXISTS(SELECT 1 FROM temp.change_ev ye WHERE ye.yours AND " j ">=ye.own AND " j "<ye.core_end)"
/* SQL: version v came with a change that the person has not said was theirs; with one that is undone (temp.change_pick). Every
 * question about what a change left is asked by the second: undoing one skips what came
 * with it, and nothing that an older one left, or one that is not undone. What a file held
 * just before is what comes back, whatever it looks like: the person's own encrypted file,
 * a vault. */
#define BD_SQL_OF_CHANGE(v) "EXISTS(SELECT 1 FROM temp.change_ver hv WHERE hv.id=" v ".id AND hv.how<>" BD_STR(CHANGE_KEPT) " AND hv.ev NOT IN " BD_SQL_YOURS ")"
#define BD_SQL_HIT_ID(vid)                                                                                  \
    "EXISTS(SELECT 1 FROM temp.change_ver hv JOIN temp.change_pick hp ON hp.ev=hv.ev WHERE hv.id=" vid       \
    " AND hv.job>=hp.from_job AND hv.how<>" BD_STR(CHANGE_KEPT) ")"
#define BD_SQL_HIT(v) BD_SQL_HIT_ID(v ".id")
/* SQL: when deleted node n went from its folder: the job. */
#define BD_SQL_WENT_AT(n) "COALESCE((SELECT MAX(gp.to_job) FROM past gp WHERE gp.node_id=" n ".id AND gp.state&" BD_STR(BD_PAST_DELETED) "=0)," n ".since)"
/* SQL: node n is now as a change picked left it (temp.change_pick): it holds what
 * came with that, or went with it. */
#define BD_SQL_HIT_NOW(n)                                                                                          \
    "(CASE WHEN " n ".deleted THEN " n ".left_out=0 AND (EXISTS(SELECT 1 FROM temp.change_went cw JOIN temp.change_pick cp ON cp.ev=cw.ev WHERE cw.node_id=" n ".id" \
    "  AND cw.job>=cp.from_job AND cw.job=" BD_SQL_WENT_AT(n) ") OR " BD_SQL_HOLDS_HIT(n) ") ELSE " BD_SQL_HOLDS_HIT(n) " END)"
#define BD_SQL_HOLDS_HIT(n) BD_SQL_HIT_ID(n ".current_version_id")
/* SQL: node n went since a change in from (ev, from_job) began, was there before that or while it went on, and a drive
 * holds it. By the history alone, whatever the change is told to have done. */
#define BD_SQL_GONE_SINCE(n, from)                                                                                 \
    "EXISTS(SELECT 1 FROM " from " gp JOIN temp.change_ev ge ON ge.ev=gp.ev CROSS JOIN versions gv WHERE gv.node_id=" n ".id" \
    " AND " n ".since>=gp.from_job AND gv.first_job<ge.last AND " BD_SQL_RESTORABLE_OWN("gv.id") ")"
/* SQL: ... and it cannot be told of node n, or of a version it held in between. */
#define BD_SQL_UNSURE_IN(n)                                                                                         \
    "EXISTS(SELECT 1 FROM temp.change_ver uv JOIN temp.change_pick up ON up.ev=uv.ev WHERE uv.node_id=" n ".id AND uv.job>=up.from_job AND uv.how=" BD_STR(CHANGE_UNSURE) ")"
/* SQL: the files that a change picked may have left as they are now. */
#define BD_CHANGE_FROM                                                                                            \
    "(SELECT node_id AS id FROM temp.change_ver WHERE ev IN (SELECT ev FROM temp.change_pick) UNION SELECT node_id FROM temp.change_went WHERE ev IN (SELECT ev FROM temp.change_pick)) hf" \
    " CROSS JOIN nodes n ON n.id=hf.id"
/* SQL: ORDER BY terms for versions v, the one that its file held last before a change picked
 * hit it last: by the history, as the file may have held an older one again since
 * (a restore), and versions that came from two copies of the database are numbered
 * in no order of time. */
#define BD_SQL_LAST_HIT(v)                                                                                        \
    "(SELECT MAX(fj) FROM (SELECT fv.job AS fj FROM temp.change_ver fv JOIN temp.change_pick fp ON fp.ev=fv.ev WHERE fv.node_id=" v ".node_id AND fv.job>=fp.from_job AND fv.how<>" BD_STR(CHANGE_KEPT) \
    " UNION ALL SELECT fw.job FROM temp.change_went fw JOIN temp.change_pick fp ON fp.ev=fw.ev WHERE fw.node_id=" v ".node_id AND fw.job>=fp.from_job))"
#define BD_SQL_LAST_BEFORE_CHANGE(v)                                                                               \
    "(SELECT MAX(hp.from_job) FROM past hp WHERE hp.node_id=" v ".node_id AND hp.version_id=" v ".id AND hp.state&" BD_STR(BD_PAST_DELETED) "=0" \
    " AND hp.from_job<" BD_SQL_LAST_HIT(v) ") DESC, " BD_SQL_RECENT_FIRST(v)
/* SQL: node n came with a change picked (temp.change_ver.anew). */
#define BD_SQL_ANEW(n) "EXISTS(SELECT 1 FROM temp.change_ver na JOIN temp.change_pick np ON np.ev=na.ev WHERE na.node_id=" n ".id AND na.anew AND na.job>=np.from_job)"
/* SQL: ... and the last one of all, whether a drive has it or not. */
#define BD_SQL_JUST_BEFORE_CHANGE(n)                                                                        \
    "(SELECT lv.id FROM versions lv WHERE lv.node_id=" n ".id AND NOT " BD_SQL_HIT("lv") " AND NOT " BD_SQL_ANEW(n) " ORDER BY " BD_SQL_LAST_BEFORE_CHANGE("lv") " LIMIT 1)"
/* SQL: the version that node n held last before a change picked: rather one that
 * can be restored, else NULL when it had none before. */
#define BD_SQL_BEFORE_CHANGE(n)                                                                             \
    "(SELECT bv.id FROM versions bv WHERE bv.node_id=" n ".id AND NOT " BD_SQL_HIT("bv") " AND NOT " BD_SQL_ANEW(n) \
    " ORDER BY " BD_SQL_RESTORABLE_OWN("bv.id") " DESC, " BD_SQL_LAST_BEFORE_CHANGE("bv") " LIMIT 1)"
/* A restore of the files as they were at before_ms, before a change of many of
 * them, into the folder of root source_id itself (rel_prefix of it), of which no
 * scan has said yet how it stands: the database takes them as they were then
 * too (BD_CHANGE_UNDO), or the next scan would call them older than they were
 * backed up last. Says how many, or, with stats, which: its
 * files_came_left_out and files_came_unsure get that many more; temp.restore_undone those that come as before. */
bd_status bd_behind_before(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t before_ms, bd_restore_stats *stats, bd_log_fn log, void *log_ctx);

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
    int secondary, connected; /* secondary: an extra place */
    int other; /* another disk with a drive's ID (otherdisk.c) */
    int off;  /* none of its copies count (not bd_drive_counts) */
    int uncounted; /* bd_media_info.uncounted, but for 1 */
    int test;      /* the drive test: 1 failed, 2 its data waits to be read back */
    int64_t through_job; /* deletions found by later jobs count toward a mass change for it */
    int retired;   /* marked lost or broken */
    int gone; /* nothing can come from it (not BD_SQL_USABLE) */
    int disk; /* the same number for drives on one disk (BD_SQL_DISK) */
    int rank; /* BD_SQL_READ_RANK */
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
    int missing, unreadable, sealed; /* of those not ok: not there, could not be read (else damaged); encrypted */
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
    int cur_drive;         /* of the current version, on any drive */
    int any_copy;          /* of any version, on any drive */
    int place_only;        /* of the file as it is now, in an extra place and on no drive */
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
     * cp the copies that count, 0 unless BD_OO_KNOWN; older_only: only an older
     * version has a good copy, anywhere. */
    int oo, cp, older_only;
    int same; /* bd_held_file: its contents now have no copy of its own to restore from, but another file's copy has them */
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
/* The file as it is now, or as it was backed up last, is its current
 * version: that one's copies are copies of it. */
#define BD_OO_KNOWN(oo) ((oo) < 2 || (oo) == 5)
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
    /* Live files: available, what a restore gives is on a plugged-in drive;
     * older_only, of those, only an older version; backed_up, their contents
     * now are on a drive that counts; as: how many in each state, a damaged
     * copy taken for what the other copies are. */
    int64_t files, bytes, available, backed_up, older_only, as[BD_STATE_COUNT];
    int64_t deleted, left_out; /* left_out: of deleted */
    int words;
    uint64_t *on; /* the drives holding a current version: of live files, then of deleted ones */
} bd_folder_sum;
typedef struct bd_sums bd_sums;
typedef struct bd_facts bd_facts;
bd_sums *bd_sums_make(bd_catalog *cat, bd_facts *t, int64_t source_id, const char *under); /* NULL: all of it */
/* The sum of a whole root, without a look at its files (s->on: to free). */
int bd_root_sum(bd_facts *t, int64_t source_id, bd_folder_sum *s);
/* One made by hand: bd_sum_begin (-1: no memory; s->on: to free), then
 * bd_sum_kind for n files (bytes in all) of the kind h in the folder under,
 * or bd_sum_add for n files of which f is so. */
typedef struct bd_held bd_held;
int bd_sum_begin(const bd_facts *t, bd_folder_sum *s);
void bd_sum_kind(bd_facts *t, const bd_held *h, const char *under, int64_t n, int64_t bytes, bd_folder_sum *s);
void bd_sum_add(bd_folder_sum *s, const bd_pass_file *f, int64_t n, int64_t bytes);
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
 * that ends here: what each file is worth and every count is brought up to
 * date first. The commit hook refuses one that ends otherwise. 0, or -1
 * (nothing committed; the caller rolls back). */
int bd_commit(bd_catalog *cat);
/* Several changes that count only together, or one that may be outside a
 * transaction: bd_txn_begin begins one (1) unless one is open (0), -1 when
 * it cannot; bd_txn_end with what it gave commits it, or with ok 0 takes it
 * back. 0 when the change is made, else -1. */
int bd_txn_begin(bd_catalog *cat);
int bd_txn_end(bd_catalog *cat, int own, int ok);
/* q, one such change, done so: SQLITE_DONE, or what went wrong. */
int bd_step_change(bd_catalog *cat, sqlite3_stmt *q);
/* bd_exec's own. */
int bd_savepoint(bd_catalog *cat, const char *sql);
/* As the database opens and closes; 1 while files changed that no
 * bd_commit has seen, which the commit hook refuses. */
int bd_dirty_begin(bd_catalog *cat);
void bd_dirty_end(bd_catalog *cat);
int bd_dirty_left(const bd_catalog *cat);
/* A file is about to get its row, with its contents (size bytes) read, one
 * version and no copy, in this transaction: counted here, and the kind to
 * write in the row (nodes.kind), so that it need not be read again when the
 * transaction ends. 0: give it none (the row's trigger tells of it, as of
 * any other); -1 when that could not be worked out. */
int64_t bd_kind_fresh(bd_catalog *cat, int64_t source_id, int64_t size);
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
struct bd_held {
    int64_t kind, source_id;
    int situation;
    int active; /* its root is backed up */
    bd_pass_file f;
};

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
 * contents (then *own, filled in: same). bd_held_borrow: how many of the
 * kind are so, in the folder under (NULL or "": all of the root);
 * bd_held_same: what follows for those. */
const bd_pass_file *bd_held_file(bd_facts *t, const bd_held *h, int64_t node_id, bd_pass_file *own);
int bd_borrows(bd_facts *t, int64_t node_id); /* 1: what the file holds now only another file's copy has */
int64_t bd_held_borrow(bd_facts *t, const bd_held *h, const char *under);
const bd_pass_file *bd_held_same(const bd_held *h, bd_pass_file *own);
/* The one answer to what a file's copies are worth, for every view: f is
 * what bd_held_file gives. bd_node_state_name and the window's words for a
 * state say no more than it does. bd_state_of_folder: the same for a
 * folder, by its sum. */
bd_node_state bd_state_of(const bd_pass_file *f);
bd_node_state bd_state_of_folder(const bd_folder_sum *s);
/* What one drive has of a kind's files: of the current version a good copy,
 * or a damaged or missing one; any copy at all, a good one of another
 * version; sealed: its copy of the current one is encrypted. */
typedef struct { unsigned good : 1, bad : 1, any : 1, older : 1, sealed : 1; } bd_drive_part;
bd_drive_part bd_held_on(const bd_facts *t, const bd_held *h, int64_t media_id);
/* The version of a file that a kind's restore_version (or any version in
 * its copies) stands for (query.c). */
int64_t bd_restore_version_at(bd_catalog *cat, int64_t node_id, int64_t kind_version);

/* The kinds want says 1 for: their numbers as a JSON list, for
 * "json_each(?) j CROSS JOIN nodes n INDEXED BY nodes_kind ON n.kind=j.value"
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
#define BD_FACT_GOOD_ON 6   /* ... a good one of the current version */
#define BD_FACT_BACKED_UP 7
#define BD_FACT_RESTORABLE 8
#define BD_FACT_RESTORE_RANK 9 /* the version a restore gives: 0 the current one, else which older one with copies */
#define BD_FACT_HELD 10     /* its contents now were found in a mass change not accepted yet */
#define BD_FACT_GONE 11     /* a backup copied the current version, but no drive that is not lost has a good copy now */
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

/* ---- queue.c: what a backup to a drive copies, and what fits -------------- */

typedef struct bd_queue bd_queue;
void bd_queue_forget(bd_catalog *cat);
/* How a drive takes copies. */
typedef struct {
    int sealed, keeps_holes;
    int64_t max_file; /* the biggest file its file system holds, -1: any */
    int64_t cluster;  /* its allocation unit, at least 1 */
} bd_queue_drive;
/* What a backup to it copies, as bd_backup_preview_info has it. enc: files
 * in folders set to be encrypted; big: over max_file (none of them in the
 * last three); smallest: -1 none. */
typedef struct {
    int64_t files, bytes, changed, again, to_encrypt, held;
    int64_t enc_files, enc_bytes, big_files, big_bytes, big_enc_files, big_enc_bytes;
    int64_t holes, slack, smallest;
} bd_queue_sum;
int bd_queue_count(bd_catalog *cat, int64_t media_id, int64_t source_id, const bd_queue_drive *d, bd_queue_sum *s); /* 0, or -1 */
/* What of it fits in room (-1: not known; none: nothing does), taken in the
 * order a backup copies it, each new folder folder_unit (0: not counted).
 * Files short of the goal are counted in the root short_of only (0: in
 * all). fn: each file that does not fit. 0, or -1. */
int bd_queue_fit(bd_catalog *cat, int64_t media_id, int64_t short_of, const bd_queue_drive *d, int64_t room, int none, int64_t folder_unit,
                 bd_backup_fit_info *out, bd_wont_fit_fn fn, void *ctx);
int64_t bd_folders_all(bd_catalog *cat); /* how many folders the roots have */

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
    /* Of its copies: how many but those missing, how many of them damaged and
     * how many unreadable, and the size of the files in the good ones. */
    int64_t copies, damaged, unreadable, bytes;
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

/* What a job found of a copy. BD_COPY_NO_ACCESS: it could not be read, but
 * not for an error of the drive (no permission, or in use by a program). */
typedef enum { BD_COPY_MISSING, BD_COPY_BAD, BD_COPY_UNREADABLE, BD_COPY_NO_ACCESS, BD_COPY_NOT_ITS_PLACE } bd_copy_found;
/* BD_COPY_NOT_ITS_PLACE: other contents have the place now, or the drive was
 * emptied, and the drive's own list says so (drivesays.c): no copy to miss or
 * to repair, so its row goes. */
/* Which of the last two, of a copy at path that could just not be read. */
bd_copy_found bd_copy_why_unreadable(const char *path);
/* Tests: copies whose path ends so give a read error (an I/O error); with
 * "part|end", only those with that part in their path too. */
extern const char *bd_test_copy_unreadable;
int bd_test_copy_fails(const char *path);

/* Copies a job found missing, damaged or unreadable. They are recorded when
 * the job ends, and only on drives still there then (bd_media_present), so a
 * drive that drops out halfway gets nothing marked. */
typedef struct {
    int64_t copy_id, media_id;
    bd_copy_found found;
    int read_back; /* it was read to the end: its last read-back is now */
} bd_copy_mark;
typedef struct {
    bd_copy_mark *v;
    size_t n, cap;
    const char *unnamed; /* the copies are on the disk at this root, whose drive ID file is gone: it is there while
                          * BRODALF's folder is. NULL: on drives plugged in as usual */
    int told;            /* what is BD_COPY_BAD here was held against what the drive's own copies of the database list. If not,
                          * and the drive has one that knows more than this database, it is only not where it was: a backup
                          * then moves nothing aside for it */
} bd_copy_marks;
/* 0, or -1 when out of memory. */
int bd_copy_marks_add(bd_copy_marks *m, int64_t copy_id, int64_t media_id, bd_copy_found found, int read_back);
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
int bd_record_version(bd_catalog *cat, int64_t node_id, const char *hash, int64_t size, int64_t mtime_ns, int looks, /* BD_LOOKS_* */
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
int64_t bd_root_held(bd_catalog *cat, int64_t source_id, int64_t *files_new); /* what was noted; 0 it is not held */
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
/* Of a database that did not note which lines BRODALF added itself to a
 * root's own list: each that names a path may be one, its origin not known.
 * 0, or -1. */
int bd_skip_followed_opened(bd_catalog *cat);
void bd_skip_told_forget(bd_catalog *cat);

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
/* Tests only: new key blocks ask for the least work an opener takes (8 MiB,
 * one pass), for a test that opens a database thousands of times. */
extern int bd_test_quick_kdf;
/* The master key wrapped by the recovery key, when there is one. 0 or -1. */
int bd_catalog_recovery_block(bd_catalog *cat, uint8_t block[BD_KEY_BLOCK]);
int bd_unwrap_recovery_block(const char *recovery_key, const uint8_t block[BD_KEY_BLOCK], uint8_t key[32]); /* -1 nomem, -3 wrong */
void bd_catalog_set_key(bd_catalog *cat, const uint8_t key[32]);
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
/* 1: written before its drive was last set up again: an old one, never taken for
 * the drive (media.c). *setup_ms, unless NULL: when that was. */
int bd_media_id_stale_since(bd_catalog *cat, const bd_media_file *mf, int64_t *setup_ms);
#define bd_media_id_stale(cat, mf) bd_media_id_stale_since(cat, mf, NULL)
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
int64_t bd_media_insert(bd_catalog *cat, const char *uuid, const char *label, int encrypted);

/* The copy from a shadow copy to read in place of path, or NULL (scan.c). */
char *bd_substitute_for(bd_catalog *cat, const char *path);

/* What changed since before (cat->changes then) is only notes and readings
 * (when a drive was seen, its free space): it does not make the copies of the
 * database on the drives old. Call right after writing them. */
void bd_catalog_noted(bd_catalog *cat, int64_t before);
/* What failed, to start a sentence that goes on with ", so ...". */
const char *bd_save_failed_words(bd_status s);
/* A failure of the open database while it was in use, said with what to do:
 * its file is damaged, or its disk is not there any more. 1 if it is one of
 * these (then in cat->err), 0 if not. what: what was being done. */
int bd_db_trouble(bd_catalog *cat, const char *what);
/* 1 once the database's file could not be reached in this session (its disk
 * was pulled out): asks nothing of the disk. Every job asks it with
 * bd_cancelled, so each stops there, and nobody else is blamed. */
int bd_db_away(const bd_catalog *cat);
/* When that is so, or the disk is not there now: 1, and the error says it. */
int bd_fail_away(bd_catalog *cat);
/* The database cannot be read or written on: away, or damaged. */
int bd_db_broken(const bd_catalog *cat);
/* bd_catalog_open's last error, set by what opens or recovers. */
void bd_open_error_say(int damaged, int e, const char *fmt, ...);
/* The file a recovery just made at path (key: when it is encrypted) made a
 * line of its own (catalog.c), with what is noted of a recovered one:
 * bd_behind_begin, and with lost_copy (or NULL) bd_recover_lacks_set. As
 * bd_catalog_open says a failure. */
bd_status bd_catalog_recovered(const char *path, const uint8_t *key, const char *copy, const uint8_t *files_key, const char *lost_copy, bd_unlisted *found);
/* What opening does with the keys and with jobs that never ended. */
void bd_keys_opened(bd_catalog *cat);
void bd_jobs_opened(bd_catalog *cat);

/* An id as text (as bd_uuid_v4 writes it) and as its 16 bytes. */
void bd_id_text(const uint8_t id[16], char out[37]);
int bd_id_bytes(const char *text, uint8_t id[16]);

/* Which save the open database is, and when it was made (catalog.c). */
int bd_catalog_save_id(bd_catalog *cat, char *out, size_t cap);
int64_t bd_catalog_saved_ms(bd_catalog *cat);

/* ---- lineage.c: the line of the database, and the copies' ---------------- */

int bd_line_begin(bd_catalog *cat, const bd_dbheader *h, const char *why); /* the first; inside the transaction that makes the tables */
/* From here on a line of its own, that holds the last save of the one it
 * leaves; sure: the last number there that no other file gave out too. 0, or
 * -1. */
int bd_line_new(bd_catalog *cat, int64_t sure, const char *why);
/* The save the database is now goes on a drive, or it goes on from it. 0, or -1. */
int bd_line_note_save(bd_catalog *cat);
/* All that the copy with header h knows is in the open database. 0, or -1. */
int bd_line_note_held(bd_catalog *cat, const bd_dbheader *h);
/* 1 when all that the copy with header h knows is in the open database. */
int bd_line_holds(bd_catalog *cat, const bd_dbheader *h);
/* What the copy with header h knows was taken in; temp.took_saves(save_id,
 * line_id, number): the saves it holds, itself too. 0, or -1. */
int bd_line_took(bd_catalog *cat, const bd_dbheader *h);
int bd_line_now(bd_catalog *cat, bd_dbheader *h); /* the header the database has now; 0, or -1 */
int bd_line_header(bd_catalog *cat);              /* and given to the file, when its own differs */
void bd_line_tag(bd_catalog *cat, char out[9]);   /* the start of the line's id, as in the names of its copies */
/* A short mark of a wrapped key, to know it again by; "" of none. */
void bd_key_mark(const uint8_t block[BD_KEY_BLOCK], char out[17]);
/* catalog-r<number>[-<line>].brodalf: the number, or -1 (recover.c). */
int64_t bd_copy_name(const char *name, char *line, size_t cap);
/* The copies in a folder that no other there is newer than, the one saved
 * last first: more than one when the database went on in several lines. Only
 * the newest names of each line are looked into. out: max, zeroed; freed by
 * bd_copy_heads_free. */
typedef struct bd_copy_head {
    bd_dbheader h;
    char *path;
    char line[17];
    int64_t file_ms;
    int older; /* lineage.c's own */
} bd_copy_head;
enum { BD_COPY_HEADS = 16 };
typedef int (*bd_copy_skip_fn)(void *ctx, int64_t number, int64_t file_ms);
int bd_copy_heads(const char *folder, bd_copy_skip_fn skip, void *ctx, bd_copy_head *out, int max);
void bd_copy_heads_free(bd_copy_head *h, int n);
/* Those in dir, a drive's folder, whose save this database does not hold
 * (dbcopy.c); heads has room for BD_COPY_HEADS. *unread: not 0 when one that
 * is damaged may be such a copy too. */
int bd_drive_copies_not_held(bd_catalog *cat, const char *dir, bd_copy_head *heads, int *unread);

/* ---- dbcopy.c: copies of the database on the drives ----------------------- */

/* The copies that bd_catalog_copy_to_media is about to be asked for, made in
 * one go: packed once for all of them. What failed that call says. */
void bd_catalog_copy_ahead(bd_catalog *cat, const int64_t *media_ids, int n);
void bd_put_results_free(bd_catalog *cat);

/* The encryption key as the catalog copy at path holds it, wrapped by the
 * passphrase (or, recovery, the recovery key) of its time: 1 in block, 0
 * it holds none, -1 it cannot be read. *sealed: the copy is encrypted. Read
 * from its header. */
int bd_catalog_copy_block(const char *path, int recovery, uint8_t block[BD_KEY_BLOCK], int *sealed);
/* After a scan, or a take-in: when this database knows all the files now that
 * bd_recover_lacks_set noted as not in it, that note goes (recover.c). */
void bd_recover_lacks_known(bd_catalog *cat);

/* behind.c: as a scan begins to read a root's folder, in its transaction;
 * before moved files are matched, and after that, in one transaction; and
 * when the database is opened (or before a take-in), for a scan that was
 * killed or failed. 0, or -1. */
int bd_behind_look(bd_catalog *cat, int64_t source_id);
int bd_behind_before_moves(bd_catalog *cat);
int bd_behind_opened(bd_catalog *cat);
int bd_behind_scan_end(bd_catalog *cat, bd_scan_stats *stats, bd_log_fn log, void *log_ctx);
/* The files a restore into their own root was asked for (restore_waits), as
 * they are now: one that is there waits no more; one that is not, and that a
 * drive has, is marked as not here (nodes.unread BD_UNREAD_MISSING), not as
 * deleted. Those of a root whose folder is not there stay as they are. */
bd_status bd_waits_settle(bd_catalog *cat);
/* The person says that the files of the root (0: of all) are gone. 0, or -1. */
int bd_waits_drop(bd_catalog *cat, int64_t source_id);
/* What is no longer so of the table parted goes. In a transaction; 0, or -1. */
int bd_behind_marks_tidy(bd_catalog *cat);
/* The file has another name in its root now: its row gets that place, in the
 * job that runs. When a row has it already, the next scan tells (scan.c). */
void bd_node_renamed(bd_catalog *cat, int64_t node_id, int64_t source_id, const char *rel);
/* Root source_id was pointed at another folder. 0, or -1. */
int bd_behind_from_now(bd_catalog *cat, int64_t source_id);
/* ... and back at the one it had, with no scan in between. */
void bd_behind_none(bd_catalog *cat, int64_t source_id); /* the user says that its files are right as they are */
int bd_behind_moved_back(bd_catalog *cat, int64_t source_id);
/* Root from became part of root into. 0, or -1. */
int bd_behind_into(bd_catalog *cat, int64_t from, int64_t into);
/* Before files are brought back from drives plugged in: the copies there marked
 * missing, damaged or unreadable that would make a difference are read, and
 * those that read right count again. Nearly always there are none, and that is
 * one look in an index. A restore, its plan and bd_restore_version_ex do so
 * themselves. */
void bd_marked_retry(bd_catalog *cat, int64_t source_id, const bd_restore_opts *opts, bd_log_fn log, void *log_ctx);
/* The same for one version: 1 when it has a good copy here then. */
int bd_marked_version(bd_catalog *cat, int64_t version_id);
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
/* temp.same_now and temp.same_on (backup.c), for as long as they are held:
 * bd_same_hold 0, or -1, and bd_same_let_go either way. */
int bd_same_hold(bd_catalog *cat);
void bd_same_let_go(bd_catalog *cat);
/* What a restore found or put where it goes is forgotten. */
void bd_restore_checked_clear(bd_catalog *cat);
/* The first folder from root down to path that is a link, or NULL. */
char *bd_link_on_way(const char *root, const char *path);
/* bd_media_catalog_compare from the names and times of the copies alone:
 * other_copy is always 0 (dbcopy.c). */
bd_status bd_media_catalog_newest(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out);

/* The newest copy of the database on the plugged-in drive that is dated after
 * after_ms and whose header is damaged, so that no compare names it: 1, with
 * path (malloc'd), revision and written_ms. */
int bd_media_copy_headless(bd_catalog *cat, int64_t media_id, int64_t after_ms, bd_drive_catalog *out);

/* Encrypted copies on a drive carry this suffix. */
#define BD_SEALED_SUFFIX ".bdenc"

void bd_uuid_v4(char out[37]);

/* Copies that a drive made of another disk of one was given (bd_media_split) are
 * not good ones until they are read back. An older version, or a deleted file,
 * that no other drive has is on record there all the same, and not gone: it counts
 * for no file as it is now. Asked for wherever a file becomes that. */
int bd_given_copies_told(bd_catalog *cat);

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
/* About as big as the next copy of the database is on a drive, packed. */
int64_t bd_db_copy_size(bd_catalog *cat);
/* The room to keep on a drive or extra place for the next copy of the
 * database: newest_there (the newest copy there) or that size, whichever is
 * bigger, with an eighth more for what the backup about to run adds to it
 * (critique 0.25.0, 25). */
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
 * held back), as a list (to free): how many, or -1. */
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

/* Jobs cut short (jobcut.c): the table jobs_open names every job running that
 * writes or marks (not scans), so that one cut short is told the next time
 * the catalog opens (bd_catalog_job_cut). bd_job_start_ex and bd_job_finish
 * call add and remove. */
void bd_jobs_running_add(bd_catalog *cat, int64_t job_id, const char *kind, int64_t media_id, const char *detail,
                         int64_t started_ms);
void bd_jobs_running_remove(bd_catalog *cat, int64_t job_id);
int bd_jobs_running(bd_catalog *cat); /* 1 while one does */
/* A running job's detail, changed as it moves on. */
void bd_jobs_running_detail(bd_catalog *cat, int64_t job_id, const char *detail);
/* As the catalog opens: a copy of the database to a drive that was cut
 * short is kept with that drive (media_catalog), as a copy that failed or
 * a list of newest copies that is missing, so it is not forgotten once the
 * cut is told (critique 0.24.0, U36, U206). */
void bd_media_note_cut_copies(bd_catalog *cat);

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
/* Tests only: files in a backup's group (0: as in backup.c). */
extern int bd_test_writers, bd_test_readers; /* threads that write and read small files, 0 the usual */
extern int bd_test_group_files;
/* Tests only: a backup, a check and a restore read and write one file at a time (as
 * with BRODALF_TEST_ONE_BY_ONE set). */
extern int bd_test_one_by_one;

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

/* ---- The disk a backup root is on (rootdisk.c) ---- */
typedef enum {
    BD_ROOT_DISK_UNTOLD = 0, /* nothing known of its disk, or the one there says too little: its files tell */
    BD_ROOT_DISK_OWN,        /* the root's */
    BD_ROOT_DISK_TAKEN,      /* another, by what it says, where the root goes on all the same: its files are there as they were */
    BD_ROOT_DISK_OTHER       /* another: the root is held */
} bd_root_disk;
/* The disk that holds path, a folder that is there, against the root's. */
bd_root_disk bd_root_disk_at(bd_catalog *cat, int64_t source_id, const char *path);
/* 1 when it is another by what it says, whatever files it has. */
int bd_root_disk_differs(bd_catalog *cat, int64_t source_id, const char *path);
/* The root's folder on its own disk, at another path than path (another
 * drive letter): malloc'd, or NULL when that disk is not plugged in or does
 * not have the folder where it was. */
char *bd_root_own_place(bd_catalog *cat, int64_t source_id, const char *path);
/* After a scan of the root at path: what its disk says is kept, unless the
 * scan held the root (temp.missing_sources). */
void bd_root_note_disk(bd_catalog *cat, int64_t source_id, const char *path);
/* Where the root's folder is on its volume, whose top is top. */
void bd_root_note_place(bd_catalog *cat, int64_t source_id, const char *root, const char *top);
/* The root leaves from (its path until now) for another disk or folder with
 * no word from the person (bd_source_old_place): bd_root_moved_text, taken
 * before (malloc'd), says all there is to say of from; and that is settled. */
char *bd_root_moved_text(bd_catalog *cat, int64_t source_id, const char *from);
void bd_root_note_moved(bd_catalog *cat, int64_t source_id, const char *text);
int bd_root_moved_forget(bd_catalog *cat, int64_t source_id);
/* The root's folder has another path now, on the disk it was on: nothing else
 * of it changes (recover.c). */
bd_status bd_root_follow(bd_catalog *cat, int64_t source_id, const char *path);
/* The disk at its path is the root's from now on, whichever it is. */
void bd_root_disk_accept(bd_catalog *cat, int64_t source_id);
/* The top of every volume plugged in: a NULL-ended list, each and the list
 * malloc'd (media.c). */
char **bd_volume_tops(void);
/* How many of the files the catalog knows in a root are in folder, of
 * *checked looked at (recover.c). */
int64_t bd_root_files_there(bd_catalog *cat, int64_t source_id, const char *folder, int64_t *checked);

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
/* Tests: 1, scan as on a disk whose files have no change time (FAT); 2, as
 * on one that has them, where nothing moves them: what is written goes
 * unseen, as bit rot does. */
extern int bd_test_no_change_time;
#define bd_change_time_as(ns) (!bd_test_no_change_time ? (ns) : bd_test_no_change_time == 1 ? 0 : 1)
/* Tests: read again at each scan of such a disk, in bytes (scan.c TURN_LEAST);
 * below 0, nothing. */
extern int64_t bd_test_turn_least;
/* Stands for a disk's journal: where it is now, and the one file it has
 * since any earlier place (platform.h). */
typedef struct { bd_journal_at now; uint64_t id[2]; int off, lost; /* 1: it is off (-2 of bd_journal_now); it does not go back that far */ } bd_test_journal_t;
extern bd_test_journal_t *bd_test_journal;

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
/* Tests only: the mistakes that the net below a restore is there for. That file (from 1) of a
 * restore is passed by without a word; that file which a change hit is not picked. */
extern int64_t bd_test_restore_forgets, bd_test_restore_picks_not;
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
/* Is the folder compressed, so that what is made in it is too? And is a
 * file, or all its data, worth compressing: would Windows save any room on
 * it? From samples of it. */
int bd_folder_packs(const char *path);
int bd_data_packs(const void *data, size_t n);
int bd_file_packs(const char *path, int64_t size);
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
int bd_history_audit(bd_catalog *cat, char *differs, size_t cap);

/* past.state, temp.then_state.state */
#define BD_PAST_DELETED 1
#define BD_PAST_LEFT_OUT 2
#define BD_PAST_UNREAD 4         /* changed, and no scan could read it */
#define BD_PAST_CLOUD 8          /* in the cloud alone */
#define BD_PAST_CLOUD_CHANGED 16 /* the cloud had a newer version */
#define BD_PAST_NOT_YET 64       /* not known yet */
/* SQL: the state (BD_PAST_*) of the row r of nodes ("OLD.", "n." or ""). */
#define BD_SQL_STATE(r)                                                                                     \
    "((" r "deleted<>0)+2*(" r "left_out<>0)+4*(" r "unread BETWEEN 1 AND 4)+8*(" r "cloud=1)+16*(" r "cloud>1))"
/* SQL, for SET: the file or folder is in its folder. What was so of it while
 * it was not (left out by a skip rule, seen by the user as deleted) goes with
 * that, or it would stay for good: whoever sets deleted to 0 sets this
 * (bd_audit holds the rows to it). */
#define BD_SQL_IS_THERE "deleted=0, deleted_ack=0, left_out=0"
/* Rows of a database (schema "main" or "theirs") that say otherwise, as
 * versions before wrote them, put right: 0, or -1. Before the triggers of the
 * history are there, or of another database than the open one. */
int bd_there_repair(bd_catalog *cat, const char *schema);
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
#define BD_SQL_ACCEPTED_JOB "COALESCE((SELECT MAX(accepted_job) FROM alarms WHERE deletions<>0),0)"
/* alarms.how: raised here, and settled here or waiting; or brought in with a copy
 * of the database, by a recovery or a take-in. */
#define BD_ALARM_HERE 0
#define BD_ALARM_BROUGHT 1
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
