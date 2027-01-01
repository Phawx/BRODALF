/* BRODALF core library.
 *
 * A catalog (.brodalf file) records every file and folder in the source
 * folders you protect, every version of each file BRODALF has seen, and every
 * place a copy of each version was written. It never holds file data.
 *
 * All strings are UTF-8. Paths may use '/' or '\\'. Functions return
 * BD_OK on success; on failure bd_catalog_error() describes the problem.
 */
#ifndef BRODALF_H
#define BRODALF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bd_catalog bd_catalog;

typedef enum {
    BD_OK = 0,
    BD_ERR_IO,
    BD_ERR_DB,
    BD_ERR_FORMAT,   /* not a .brodalf file, or a newer format */
    BD_ERR_LOCKED,   /* another BRODALF has this catalog open */
    BD_ERR_EXISTS,
    BD_ERR_NOT_FOUND,
    BD_ERR_INVALID,
    BD_ERR_NOMEM,
    BD_ERR_PASSPHRASE, /* a passphrase is needed, or the one given is wrong */
    BD_ERR_CANCELLED,  /* stopped by bd_catalog_cancel; what was done until then is kept */
    BD_ERR_DRIVE_GONE, /* a drive the job was using was unplugged, stopped answering or was
                          swapped for another, or it was formatted or emptied: the job
                          stopped, what it finished is kept, and nothing on that drive was
                          marked missing or damaged (bd_media_look says which it was) */
} bd_status;

/* What there is of a drive that was plugged in. */
typedef enum {
    BD_DRIVE_THERE,       /* plugged in: its ID file reads */
    BD_DRIVE_AWAY,        /* unplugged, not answering, or another disk is there now */
    BD_DRIVE_WIPED,       /* its disk is there without its copies: formatted or emptied. They do not count
                             (bd_media_note_wiped) */
    BD_DRIVE_MAYBE_WIPED, /* a disk is there without its copies, and says too little to tell whether it is it */
    BD_DRIVE_NO_ID,       /* copies of it are there, but its drive ID file is gone or damaged */
    BD_DRIVE_MOVED,       /* its disk is there, and its BRODALF folder was moved or renamed on it (bd_media_info.moved_from) */
    BD_DRIVE_HIT          /* its files were replaced, as ransomware does (bd_media_info.hit): nothing is written to it */
} bd_drive_now;

typedef void (*bd_log_fn)(void *ctx, const char *message);

/* ---- Catalog file ---------------------------------------------------- */

/* Create a new, empty catalog file. Fails with BD_ERR_EXISTS if the file is
 * already there. The catalog stays open and locked. */
bd_status bd_catalog_create(const char *path, bd_catalog **out);

/* Remove the catalog file at path, only when it holds no backup roots and
 * no drives: one just made by a command that then could not go on.
 * BD_ERR_INVALID if it holds any. */
bd_status bd_catalog_remove_empty(const char *path);

/* Open an existing catalog, to read and to change it. The file is used in
 * place, alone: another BRODALF that has it open, for reading too, gives
 * BD_ERR_LOCKED, and "<path>.lock" is kept next to it meanwhile. A change is
 * on the disk when it is made; until the catalog is closed the newest ones
 * are in "<path>-wal" beside it, and stay there after a crash or a power cut
 * for the next opening to take in. An encrypted catalog file fails with
 * BD_ERR_PASSPHRASE; use bd_catalog_open_with. One of another version of
 * BRODALF fails with BD_ERR_FORMAT and is left as it is. */
bd_status bd_catalog_open(const char *path, bd_catalog **out);

/* Open with a passphrase. An encrypted catalog file comes back unlocked;
 * nothing of it is written to the disk unencrypted. For a plain one the
 * passphrase is ignored. */
bd_status bd_catalog_open_with(const char *path, const char *passphrase, bd_catalog **out);

/* Open only to look at: nothing is written anywhere, in a folder that
 * cannot be written too, and beside others that read (not beside one that
 * changes it: BD_ERR_LOCKED). What the views note while it is open, and any
 * change, stays in memory and is gone at closing; bd_catalog_save does
 * nothing. secret: the passphrase, or with recovery the recovery key; NULL
 * for a plain file. */
bd_status bd_catalog_open_read(const char *path, const char *secret, int recovery, bd_catalog **out);

/* From now on an open catalog is as one opened only to look at: for a job
 * that is to run though the database cannot be written (a restore while its
 * disk is full). */
bd_status bd_catalog_keep_in_memory(bd_catalog *cat);

/* 1 when the open catalog's file cannot be reached any more: its disk or
 * share is not there, or went and came back (bd_catalog_error says it). What
 * was changed before is on it: bd_catalog_reopen. A job stops there by itself,
 * and what it says of its files or drives after that means nothing. */
int bd_catalog_lost(bd_catalog *cat);
/* The file <database>-wal that lay beside the database when it was opened was
 * another database's (a recovered database was given the name of an old one,
 * say): it was kept as <database> with this at its end ("-wal-unused-1").
 * NULL: no such thing. */
const char *bd_catalog_log_aside(const bd_catalog *cat);
/* 1 when damage was met in the open catalog's file (bd_catalog_error says
 * which): it is to be closed and recovered from a copy on a drive. */
int bd_catalog_damaged(bd_catalog *cat);
/* Open the same file again, once its disk is back: with the key it was open
 * with. The drives are to be connected again (bd_media_connect). BD_ERR_IO
 * while it is not there: try again, or close the catalog. Not while a job
 * runs. */
bd_status bd_catalog_reopen(bd_catalog *cat);

/* Start again without the catalog file, from a copy of it a drive holds
 * (BRODALF\<catalog id>\catalog-r<number>-<line>.brodalf): made into a
 * catalog at dest_path, which must not exist yet, and begun as a new line of
 * the database (docs/DESIGN.md); then open dest_path as usual. secret: the
 * passphrase the copy had, or with recovery its recovery key; NULL for a
 * plain one. Every byte of the copy is checked. BD_ERR_FORMAT when it is
 * damaged or no such copy, BD_ERR_PASSPHRASE when secret does not open it;
 * bd_open_error says why. Nothing is left at dest_path when it fails.
 *
 * The file gets its name once it is whole and has in it that the files on
 * this PC may be older than it (bd_list_behind), and with lost_copy, a later
 * copy that did not open, that newer files may be on that drive
 * (bd_recover_lacks). */
bd_status bd_catalog_recover_from(const char *copy_path, const char *dest_path, const char *secret, int recovery, const char *lost_copy);
bd_status bd_catalog_recover_with(const char *copy_path, const char *dest_path, const char *secret, int recovery);
bd_status bd_catalog_recover(const char *copy_path, const char *dest_path); /* a plain one */
/* After a bd_catalog_recover that failed: the errno of the write at the
 * destination that failed (ENOSPC: no room there), or 0 when the failure
 * was not the destination's. Its bd_open_error names the destination. A
 * failed write there is no reason to try an older copy (critique 0.23.0,
 * U210). */
int bd_recover_write_failed(void);

/* After opening a recovered catalog: look for paths in it that a restore
 * will not write (empty parts, ".", "..", absolute paths, and on Windows
 * ':' or '\\'), as a catalog from a drive may hold anything. Each is
 * logged (the first 20) and counted in *unsafe. Nothing is changed; a
 * restore never writes such a file, logs it and counts it as failed, and a
 * backup does not copy it. */
bd_status bd_check_stored_paths(bd_catalog *cat, bd_log_fn log, void *log_ctx, int64_t *unsafe);

/* The catalogs a drive holds copies of, to recover from. dir may be the
 * drive, its BRODALF folder, or one catalog's folder on it. For each
 * catalog (one folder per catalog id) fn gets its newest copy: the highest
 * catalog-r<revision>.brodalf, or catalog-backup.brodalf (revision 0) on a
 * drive written by 0.6.0 or older. That is the newest unless a database
 * recovered from an older copy was used on: bd_catalog_copies_pick tells.
 * BD_ERR_NOT_FOUND if there is none. */
typedef struct {
    const char *catalog_id;  /* the folder's name: the catalog's id */
    const char *path;        /* the newest copy in it */
    int64_t revision;        /* 0: catalog-backup.brodalf */
    int64_t saved_ms;        /* the copy's modified time */
} bd_catalog_copy_info;
typedef int (*bd_catalog_copy_fn)(void *ctx, const bd_catalog_copy_info *info);
bd_status bd_find_catalog_copies(const char *dir, bd_catalog_copy_fn fn, void *ctx);
/* The same where dir, the top of a drive, has none: in the folders of it, and
 * in those, under any name, for some seconds at most: BRODALF's folder may have
 * been moved or renamed there. A drive the database is recovered from is used
 * where it is found. */
bd_status bd_find_moved_catalog_copies(const char *dir, bd_catalog_copy_fn fn, void *ctx);

/* Every copy of one catalog in a folder (one catalog's folder on a drive,
 * as bd_find_catalog_copies gives in info->path's folder), newest first:
 * to try the next older one when the newest will not open. */
bd_status bd_find_catalog_revisions(const char *folder, bd_catalog_copy_fn fn, void *ctx);

/* How the catalog copy at path stands to the open catalog cat (a copy of
 * the same database, read with its key), by the saves each remembers: 1
 * the same save, or one the open one was saved from; 2 saved later, from
 * the open one; 0 another line of the database: a copy of it used apart
 * (for example the database as it was before it was recovered from an
 * older copy); -1 it cannot be told (unreadable or too old), -2 it is
 * encrypted and cat is locked (bd_catalog_unlock first). Its
 * own revision and save time (0 when it does not say) in *revision and
 * *saved_ms. */
int bd_catalog_copy_line(bd_catalog *cat, const char *path, int64_t *revision, int64_t *saved_ms);
/* Which of the copies found (every one bd_find_catalog_revisions gives, in
 * each folder and on each drive looked at) a recovery takes: the newest of
 * the line of the database saved last. A line's number does not tell it: a
 * database recovered from an older copy and used on goes on counting from
 * there, below the numbers of the line it left (critique 0.26.0, 4).
 * secret: the passphrase, or with recovery the recovery key; NULL: none
 * given. It is tried once on each different key among the copies, and no
 * line is judged that no key opens. Nothing is written. A copy that is
 * damaged is marked bad (with why) and passed over; the caller marks one
 * bad that would not open after all, and asks again. */
typedef struct {
    const char *path;      /* in: the copy, its revision and file time, as found */
    int64_t revision, file_ms;
    int bad;               /* in and out: it does not open */
    int locked;            /* 1: encrypted, and the secret does not open it (or none was given) */
    int line;              /* how it stands to the one picked, as bd_catalog_copy_line; -3 not looked at */
    int other_line;        /* 1: the newest copy of another line in its folder, to be named */
    int64_t own_revision, saved_ms; /* as the copy itself says; 0 when not read */
    char why[400];         /* bad: why */
} bd_copy_try;
typedef struct {
    int best;          /* the copy to open; -1 none (need_secret, wrong_secret, or all are bad) */
    int encrypted;     /* how many are encrypted, and of those how many the secret could open: */
    int with_secret;   /* every one for the passphrase, those with a recovery key for that */
    int secrets;       /* how many different passphrases (or recovery keys) those have */
    int need_secret;   /* 1: the newest is encrypted and no secret was given */
    int wrong_secret;  /* 1: the secret opens none of the encrypted ones */
    int plain;         /* with best -1 for want of the secret: the newest copy that is not encrypted; -1 none */
    int newer_locked;  /* the copy saved last, when the secret does not open it and best is an older one; -1 */
    int unread;        /* an encrypted copy not read for want of the secret, its file dated after best was saved; -1 */
    int switched;      /* 1: a copy with a higher number is of a line saved before best */
    int other_lines;   /* how many have other_line */
} bd_copies_pick;
bd_status bd_catalog_copies_pick(bd_copy_try *copies, int n, const char *secret, int recovery, bd_copies_pick *out);
/* Whether c was saved later than the copy taken (its revision, and when it
 * was saved): of a higher number, or where the numbers do not tell (another
 * line has the highest, pick->switched), of a later file date. */
int bd_copy_later(const bd_copy_try *c, const bd_copies_pick *pick, int64_t revision, int64_t saved_ms);
/* The newest copy that did not open (bad) and was later than the one
 * taken: what it held is lost to the database. -1 none: a damaged older
 * copy costs nothing. *count (or NULL) gets how many there are. */
int bd_copies_later_bad(const bd_copy_try *copies, int n, const bd_copies_pick *pick, int64_t revision, int64_t saved_ms, int *count);

/* A copy of the database (revision, the copy file's modified time) found
 * damaged when recovering from it: kept in the database, so a drive's
 * newest copy is taken to be the one before it (bd_media_catalog_compare)
 * and no hint sends the user back to it. Saved with the next save. */
void bd_catalog_copy_damaged(bd_catalog *cat, int64_t revision, int64_t written_ms);
int bd_catalog_copy_is_damaged(bd_catalog *cat, int64_t revision, int64_t written_ms);

/* The copy at path, of that revision, is one the open catalog made or was
 * recovered from: recorded with the drive it is on, so that no later look
 * at the drive takes it for another database's (critique 0.26.0, 34). */
void bd_catalog_copy_is_own(bd_catalog *cat, const char *path, int64_t revision);
/* Recovered from (or on that drive only as far as) a copy saved at
 * saved_ms, because the later one at lost_copy did not open: kept until this
 * database knows the contents of all files listed with that copy, or
 * bd_behind_keep. One for each folder of copies, told of one after another.
 * bd_recover_lacks: 1 while files backed up after *saved_ms may be on that
 * copy's drive and not in the catalog, with the folder the copy is in and
 * the newest plain list there of where each file's newest copy is ("" when
 * there is none, or the drive is not plugged in). */
void bd_recover_lacks_set(bd_catalog *cat, int64_t saved_ms, const char *lost_copy);
int bd_recover_lacks(bd_catalog *cat, int64_t *saved_ms, char *folder, size_t cap, char *list, size_t list_cap);
/* The person has those files, or does not want them: it is not said again. */
bd_status bd_recover_lacks_done(bd_catalog *cat);

/* Whole files on a backup drive that the database had no copy recorded of,
 * as a backup cut off leaves them: looked for in a database being recovered
 * or taken in, and once on each drive that may have such, as it is plugged in
 * (bd_media_connect). Those that are a version the database knows are
 * recorded as copies. The others match nothing: no restore brings them back,
 * which is kept for the drive until they are gone or bd_behind_keep. */
typedef struct {
    int64_t media_id;
    int64_t taken, taken_bytes;     /* recorded as copies now */
    int64_t back;                   /* of them, those whose copy there was marked missing or damaged; back_one: one of them */
    int64_t back_moved;             /* of those, the ones found under another name than the copy had */
    char back_one[1024];
    int64_t named;                  /* of them, those that had a temp name still and got their own */
    int64_t unread;                 /* of them, those told by place, size and date alone: not read back yet. The last ones
                                       written are read, up to 128 MiB of them */
    int64_t newer;                  /* of them, last contents the database did not know: files edited after the scan, which the backup read again */
    int64_t apart;                  /* such contents that go in with what the drive's copy of the database knows (bd_take_in) */
    int64_t unknown, unknown_bytes; /* match no version the database knows */
    int64_t locked;                 /* not told: encrypted, and the passphrase was not given */
    int64_t temps;                  /* not told, as this only reads or lacks the passphrase: files with a temp name that may be whole copies */
    int whole;                      /* the drive's folder was gone through to its end, and all is told */
    char folder[1024];              /* the database's folder on the drive, which they are in */
    char example[1024];             /* one of the unknown, in that folder */
} bd_unlisted;
/* The next drive after number after (0: the first) with files on it that
 * match nothing. 1 there is one. */
int bd_unlisted_next(bd_catalog *cat, int64_t after, bd_unlisted *out);
/* Each of those files: where it is in that folder, and the file whose place
 * on the drive it has ("" none). */
typedef int (*bd_unlisted_file_fn)(void *ctx, const char *path, int64_t size, const char *file);
bd_status bd_list_unlisted(bd_catalog *cat, int64_t media_id, bd_unlisted_file_fn fn, void *ctx);
/* Whether one of them on the drive may be newer than what a restore of
 * root/rel (0, "": of all) brings of the file whose place it has: it is dated
 * later than that version, and than the last backup, if that copied it. */
int bd_unlisted_newer(bd_catalog *cat, int64_t media_id, int64_t source_id, const char *rel);
/* Look now on each drive plugged in that is due: once the passphrase is
 * there. Nothing is done for the others. */
void bd_unlisted_look_all(bd_catalog *cat, bd_log_fn log, void *log_ctx);
/* The drives, and other disks of drives, that may hold what no good copy is
 * known of: each has files that are in no list, or was not gone through for it
 * since. node_id: a deleted file; 0: for any version. How many; their names in
 * out, "\"a\", \"b\"". 0: no drive has it, and that is certain, as far as
 * anything can tell. */
int bd_gone_places(bd_catalog *cat, int64_t node_id, char *out, size_t cap);
/* The drives not gone through yet for files that the database does not list:
 * those not plugged in since it was recovered, or since a backup to them was
 * cut off. How many; their names in out, "a, b". */
int bd_unlisted_drives(bd_catalog *cat, char *out, size_t cap);
/* 1 when one of them is plugged in and waits only for the passphrase, as the
 * names of the files on it are hidden: once it is given, bd_unlisted_look_all. */
int bd_unlisted_needs_key(bd_catalog *cat);
/* What the last bd_catalog_recover_from found on the drive that the copy is
 * on; all 0 when the copy is on none. */
void bd_recover_unlisted(bd_unlisted *out);
/* Copies on the plugged-in or away drive whose contents the copy of the
 * database put there last does not know (they changed while the backup ran,
 * or it is an older one): from the drive alone they do not come back. -1 when
 * it has no copy of the database. */
int64_t bd_media_copy_misses(bd_catalog *cat, int64_t media_id);
/* The person has dealt with them: not said again. */
bd_status bd_unlisted_seen(bd_catalog *cat);

/* One copy file given by itself (recover from a copy): its revision from
 * its name as bd_find_catalog_revisions reads it (-1 when the name is not
 * a copy's), and its modified time. BD_ERR_NOT_FOUND when there is no file
 * there. */
bd_status bd_catalog_copy_file_info(const char *path, int64_t *revision, int64_t *saved_ms);
/* When the plain catalog copy at path says it was saved (its own
 * saved_ms), read from inside it, not from its file's modified time, which
 * a copy touched or moved by hand does not keep (critique 0.25.0, 47).
 * BD_ERR_PASSPHRASE for an encrypted copy (it cannot be read without the
 * key), BD_ERR_FORMAT when it is damaged or does not say. */
bd_status bd_catalog_copy_saved_time(const char *path, int64_t *saved_ms);

/* What the plain catalog copy at path is of, to tell two databases apart by
 * more than an ID: its backup roots' names (the first four, by commas; how
 * many in *nroots) and how many files it has. As bd_catalog_copy_saved_time
 * for one that is encrypted or damaged. */
bd_status bd_catalog_copy_about(const char *path, char *roots, size_t cap, int *nroots, int64_t *files);

/* The drive ID file (BRODALF.media) beside the database copy at copy_path:
 * the database id it is for (catalog_id holds 37) and the drive's label.
 * BD_ERR_NOT_FOUND when there is none (an extra place) or it cannot be
 * read. */
bd_status bd_catalog_copy_folder_info(const char *copy_path, char *catalog_id, char *label, size_t label_cap);

/* Read the whole catalog copy at path (one on a drive) through, as opening
 * it would, without keeping it: BD_OK if it reads, BD_ERR_FORMAT if it is
 * damaged or not a catalog, BD_ERR_PASSPHRASE if it is encrypted and cat
 * is locked (it was not read). An encrypted copy is read with cat's key. */
bd_status bd_catalog_copy_readable(bd_catalog *cat, const char *path);

/* SQLite's own check of the open database's structure (PRAGMA
 * quick_check), a fraction of a second for 100,000 files: BD_OK when it is
 * sound, BD_ERR_FORMAT when it is damaged inside (bd_catalog_error says
 * what the check found). A database copy is put on a drive only after it
 * passes (bd_catalog_copy_to_media); Recover checks the copy it opened and
 * goes on to the next older one when it does not pass. */
bd_status bd_catalog_check_sound(bd_catalog *cat);

/* 1 if path is a copy of a catalog on a backup drive: named like one
 * (catalog-r<number>-<line>.brodalf) or inside a BRODALF/<catalog id>
 * folder. Opening it would change it, so it is
 * recovered instead (bd_catalog_recover). */
int bd_path_is_drive_copy(const char *path);
/* The same of where path leads, through a link to a folder too (critique
 * 0.25.0, 40): a new file is not put there. */
int bd_path_leads_to_drive_copy(const char *path);

/* 1 if the file at path is an encrypted catalog (needs a passphrase).
 * Read from its header, as the next one is. */
int bd_catalog_file_needs_passphrase(const char *path);

/* Every change is in the file when it is made; this counts what changed
 * since the last call as a new number (bd_catalog_revision) and makes sure
 * that all of it is on the disk. The copies of the database on the drives
 * are told apart by these numbers, and are made again when it moved. With
 * nothing changed it does nothing. Notes and readings (when a drive was
 * seen, its free space, that a scan ran) do not count. */
bd_status bd_catalog_save(bd_catalog *cat);
/* To see what a change would mean, and take it back: between the two calls
 * nothing done to the catalog is written to its file. bd_catalog_try fails
 * while a job writes (BD_ERR_DB). One thread, and nothing that waits for
 * the person in between. */
bd_status bd_catalog_try(bd_catalog *cat);
void bd_catalog_try_undo(bd_catalog *cat);
/* 1 if something changed since the last bd_catalog_save, 0 if not. */
int bd_catalog_unsaved(bd_catalog *cat);
/* The next bd_catalog_save counts a change though nothing in the database
 * changed. */
void bd_catalog_mark_changed(bd_catalog *cat);
/* How many times the catalog has been saved: its revision. The copy put on
 * a drive carries it in its name, and copies are never overwritten, so a
 * drive keeps every revision it was given. */
int64_t bd_catalog_revision(bd_catalog *cat);
/* When the open database was last saved (ms since 1970), as it says
 * itself. */
int64_t bd_catalog_saved_ms(bd_catalog *cat);
/* When it was recovered from a copy on a drive, the last time; 0 never. */
int64_t bd_catalog_recovered_ms(bd_catalog *cat);

/* Close: the changes beside the file are taken into it, and it is one file
 * again. */
void bd_catalog_close(bd_catalog *cat);
/* The same for one opened to look at (bd_catalog_open_read). What the looks
 * at the drives found that bears on what counts (a damaged copy, a wiped or
 * cloned drive) is then put into the database, opened for writing for a
 * moment: the next look reads other copies and may not find it. It waits
 * for nobody. Not BD_OK: it could not be kept, and why; BD_ERR_LOCKED:
 * another BRODALF (or program) has the database open, or changed it since;
 * BD_ERR_FORMAT: the database is damaged. Nothing is put into one that was
 * met damaged while it was looked at (bd_catalog_damaged). */
bd_status bd_catalog_close_keeping(bd_catalog *cat, char *why, size_t cap);

/* 1 when the disk or share that path is on is not there now (a USB stick
 * unplugged, a share not connected): its name in top ("X:",
 * "\\\\server\\share", "/media/me/STICK"). Asked once something at path
 * could not be found or written, before it is taken for lost. 0 when it is
 * there, or cannot be told. A database that cannot be opened or saved for
 * that reason says so, and bd_catalog_failed_on_disk (or
 * bd_open_failed_on_disk) is then ENODEV. */
int bd_disk_gone(const char *path, char *top, size_t cap);

/* Delete a file, or rename one (never over another), that BRODALF made or
 * was asked to move. On Windows a virus scanner or sync client that has it
 * open for a moment is waited for. 0, or -1. */
int bd_own_file_remove(const char *path);
int bd_own_file_rename(const char *from, const char *to);

const char *bd_catalog_error(const bd_catalog *cat);
/* Since it was opened, a list of the catalog could not be read to its end
 * (its disk gives errors, it is damaged, no memory): why, in words. What was shown or counted may then leave
 * something out. NULL: every list was read whole. */
const char *bd_catalog_read_failed(const bd_catalog *cat);
/* The last failure came from a disk that is full or read-only, or that
 * refused the write (no permission, write-protected): the errno (ENOSPC,
 * EROFS, EACCES, ...), and bd_catalog_error names the place and the
 * cause. 0 for any other failure. Not a fault in BRODALF. */
int bd_catalog_failed_on_disk(const bd_catalog *cat);
/* The same for the last bd_catalog_create or bd_catalog_open that failed. */
int bd_open_failed_on_disk(void);
/* Opened from a folder that cannot be written (a read-only disk, or no
 * permission): it reads as usual, but no lock is taken and nothing can be
 * saved (a save fails, saying why). */
int bd_catalog_read_only(const bd_catalog *cat);
/* Before a long job: can the database be saved where it is? BD_OK, or a
 * failure (bd_catalog_failed_on_disk set) that names the cause: the
 * folder or the file cannot be written, or its disk has less room than a
 * save needs. */
bd_status bd_catalog_can_save(bd_catalog *cat);
/* The same without the room: before a small change. */
bd_status bd_catalog_can_write(bd_catalog *cat);
/* Why the last bd_catalog_create or bd_catalog_open failed. */
const char *bd_open_error(void);
/* After a bd_catalog_open, bd_catalog_open_with or bd_catalog_open_with_recovery
 * that failed: 1 when it failed because the file itself is damaged or cut
 * short (shorter than its header says, a header that is not BRODALF's, a
 * stream that does not unpack or fails its check, a database inside that
 * SQLite finds malformed or not a database, or an error reading the file),
 * so the way back is a copy of it on a drive (bd_find_catalog_copies,
 * bd_catalog_recover); 0 for any other reason (not there, open in another
 * BRODALF, a wrong passphrase, a newer format, out of memory). */
int bd_open_damaged(void);
/* ---- Jobs cut short ---------------------------------------------------
 * While a job that writes or marks runs (a backup, a restore, a check, a
 * read back, compressing a drive, the drive test) the catalog says so, from
 * before it does anything until it ends, however it ends. Found when the
 * catalog opens, it means the job was cut short by a power cut, a crash, a
 * forced shutdown or the program being ended: nothing else leaves it.
 * Scans are not in it: a scan cut short is simply run again. */
typedef struct {
    char kind[24];         /* "backup", "restore", "check", "read back", "compress", "uncompress", "drive test" */
    char media_uuid[64];   /* the drive's ID, "" for none (a restore, which can read from several drives) */
    int64_t media_id;      /* that drive in this catalog (bd_media_info.media_id), found by its ID as the marker
                              is read; 0 when there is none or it is not known here (then go by media_label) */
    char media_label[128]; /* its name when the job started */
    char detail[1024];     /* a restore: the folder it was writing to; else "" */
    int64_t started_ms;
    int count;             /* jobs cut short (a backup to several drives at once is one per drive); *out is the first */
} bd_job_cut;
/* After opening: 1 and *out filled when a job on this catalog was cut
 * short, 0 when not. The jobs stay told (in memory, and in the file, also
 * when other jobs start and end meanwhile) until bd_catalog_job_cut_seen:
 * closing the catalog without it leaves them for the next open. Safe to
 * call from any thread. */
int bd_catalog_job_cut(bd_catalog *cat, bd_job_cut *out);
/* The same for the i-th job cut short (0 is the one bd_catalog_job_cut
 * gives): 1 and *out filled, 0 when there are not that many. Each is
 * named with its own step (critique 0.25.0, 53). */
int bd_catalog_job_cut_at(bd_catalog *cat, int i, bd_job_cut *out);
/* Once the person has been told: forget it (the file is removed, or
 * rewritten when other jobs are running). Call it only where the person
 * was told, not from a program that only reads the catalog. */
void bd_catalog_job_cut_seen(bd_catalog *cat);
const char *bd_catalog_uuid(const bd_catalog *cat);
const char *bd_status_name(bd_status status);

/* ---- Encryption ------------------------------------------------------ */

/* A catalog can have a passphrase. It protects a random master key that
 * encrypts file contents on encrypted drives (names stay readable) and,
 * optionally, the .brodalf file itself. Losing the passphrase means losing
 * access to everything encrypted with it. */
int bd_catalog_has_passphrase(bd_catalog *cat);
int bd_catalog_is_unlocked(bd_catalog *cat);
/* Set the first passphrase, or change it (the catalog must be unlocked).
 * At least 8 characters. Leaves the catalog unlocked. */
bd_status bd_catalog_set_passphrase(bd_catalog *cat, const char *passphrase);
/* Take back the first passphrase, set for a step that then could not be
 * done: only while nothing is encrypted with it (BD_ERR_INVALID else). */
bd_status bd_catalog_drop_passphrase(bd_catalog *cat);
/* BD_ERR_PASSPHRASE if wrong. */
bd_status bd_catalog_unlock(bd_catalog *cat, const char *passphrase);
/* A recovery key is a second way to unlock, for when the passphrase is
 * lost: 30 characters in groups of five ("ABCDE-FGHJK-..."), printed on the
 * recovery sheet. Making one needs the catalog unlocked and replaces any
 * earlier one; BRODALF keeps only the master key wrapped by it, never the
 * key itself. Changing the passphrase keeps it working. */
#define BD_RECOVERY_KEY_SIZE 36
bd_status bd_catalog_make_recovery_key(bd_catalog *cat, char out[BD_RECOVERY_KEY_SIZE]);
/* The same in two steps, so the key can be written down before it counts:
 * a new key, held only in out, then kept in the database in place of the
 * old one (it opens the database from then on). */
bd_status bd_catalog_new_recovery_key(bd_catalog *cat, char out[BD_RECOVERY_KEY_SIZE]);
bd_status bd_catalog_keep_recovery_key(bd_catalog *cat, const char *recovery_key);
/* A new recovery key on a new recovery sheet at path, in that order: the
 * key is made, the sheet is written with it, and only then is the key kept
 * in place of the old one, so the database never holds a key that no sheet
 * has. When the sheet cannot be written nothing changes: the old key, if
 * any, still works. out gets the key, to show. Put a copy of the database
 * on the drives afterwards (bd_catalog_copy_to_media), so they get it. */
bd_status bd_catalog_new_recovery_sheet(bd_catalog *cat, const char *path, char out[BD_RECOVERY_KEY_SIZE]);
/* The same, with the sheet left under a name of its own beside path
 * (*staged, to free) until bd_recovery_sheet_place puts it at path, once
 * the database has its key: a run cut short before then leaves no sheet at
 * path whose key opens nothing. bd_recovery_sheet_drop removes a staged sheet that is not to be
 * placed. */
bd_status bd_catalog_new_recovery_sheet_staged(bd_catalog *cat, const char *path, char out[BD_RECOVERY_KEY_SIZE],
                                               char **staged);
bd_status bd_recovery_sheet_place(bd_catalog *cat, const char *staged, const char *path);
void bd_recovery_sheet_drop(const char *staged);
/* Removes BRODALF's own temporary sheets left beside path by earlier tries
 * cut short, and those of this database left under other names that hold
 * the key on the sheet at path, or no key (U208). Only once
 * the sheet at path holds the key the database has: until then one of them
 * may be the only sheet whose key opens the database. */
void bd_recovery_sheet_tidy(bd_catalog *cat, const char *path);
/* A new recovery key counts as not shown yet until it is said here that it
 * is on the screen or on its sheet. bd_catalog_recovery_key_unshown: 1 when
 * the recovery key the database has now was never shown, as when the run
 * that made it was cut off before showing it: nobody has it. */
void bd_catalog_set_recovery_key_shown(bd_catalog *cat);
int bd_catalog_recovery_key_unshown(bd_catalog *cat);
int bd_catalog_has_recovery_key(bd_catalog *cat);
/* While the database file itself is encrypted (bd_catalog_set_file_encrypted),
 * the recovery key is kept in it too, sealed with the encryption key, so a
 * recovery sheet can be made again with the same key and nobody has to keep
 * track of it but the sheet. A plain database file never keeps it.
 * bd_catalog_has_kept_recovery_key: 1 if this one keeps it (no passphrase
 * needed to tell). bd_catalog_kept_recovery_key: the key, the catalog
 * unlocked. */
int bd_catalog_has_kept_recovery_key(bd_catalog *cat);
bd_status bd_catalog_kept_recovery_key(bd_catalog *cat, char out[BD_RECOVERY_KEY_SIZE]);
/* Case, dashes and spaces do not matter. BD_ERR_PASSPHRASE if wrong. */
bd_status bd_catalog_unlock_recovery(bd_catalog *cat, const char *recovery_key);
/* 1 if the file at path is an encrypted catalog that a recovery key opens. */
int bd_catalog_file_has_recovery_key(const char *path);
/* Like bd_catalog_open_with, with the recovery key instead. */
bd_status bd_catalog_open_with_recovery(const char *path, const char *recovery_key, bd_catalog **out);
/* Write the recovery sheet, an HTML page to print: what to do when the catalog file is lost,
 * the backup drives and what each holds, the backup roots, and the
 * recovery key when one is given (from bd_catalog_make_recovery_key). */
bd_status bd_write_recovery_sheet(bd_catalog *cat, const char *path, const char *recovery_key);
/* Forget the master key until the next unlock. */
void bd_catalog_lock_key(bd_catalog *cat);
/* Encrypt the .brodalf file, or no longer: it is written anew beside
 * itself (<file>.new) and takes the place of the old one in one step. Needs
 * an unlocked catalog to turn on; BD_ERR_DB while a job runs. */
bd_status bd_catalog_set_file_encrypted(bd_catalog *cat, int on);
int bd_catalog_file_encrypted(bd_catalog *cat);
/* 1 when the passphrase encrypts something: the database file, a drive
 * or extra place set up encrypted, a folder set to be encrypted, or a
 * copy written encrypted. 0 with no passphrase, or a passphrase that
 * encrypts nothing yet (critique 0.25.0, W3). */
int bd_catalog_encrypts_any(bd_catalog *cat);

/* Progress for long jobs (scan, backup, check, restore), called at most
 * about ten times a second from the thread running the job, and once more
 * with done set when the job ends. bytes_done counts every byte read so far
 * (hashed, copied or checked), so it gives the data rate. Totals are 0 while
 * not known; a scan's files_total is what the last scan found. */
typedef struct {
    const char *phase;     /* "scan", "look" (for the copies on a drive, before a backup to it),
                              "backup", "check", "verify", "restore", and for a drive
                              test (bd_drive_test_write, _read) "test write", "test read" */
    const char *current;   /* the file being worked on; "" between files */
    int64_t files_done;
    int64_t files_total;
    int64_t bytes_done;
    int64_t bytes_total;
    /* The file being worked on, for a bar of its own; 0 total when there
     * is no single file (a scan hashing several at once). */
    int64_t file_bytes_done;
    int64_t file_bytes_total;
    int done;
    /* 1 on a call made right after a backup recorded a group of copies in
     * the catalog. Such a call comes from the thread running the job, so
     * the callback may read the catalog in it (bd_backup_sets, to show the
     * full copies growing). Every other call has 0 and may come from a
     * thread reading files for the job: it must not touch the catalog. */
    int recorded;
} bd_progress;
typedef void (*bd_progress_fn)(void *ctx, const bd_progress *p);
void bd_catalog_set_progress(bd_catalog *cat, bd_progress_fn fn, void *ctx);

/* Ask the running job (scan, backup, check, read-back, restore, drive
 * test) to stop.
 * Safe to call from any thread, including from the progress callback. The
 * job stops between files, or between blocks of a big file, and returns
 * BD_ERR_CANCELLED. Everything it finished stays recorded: a scan keeps
 * every file it had read, in the root it was in too (nothing there is
 * marked deleted, and that root is not counted as scanned until a scan of
 * it finishes; one whose folder showed none of the files the catalog knows
 * is left as it was), a backup keeps every copy it had finished, and a copy it was writing is
 * removed, never put in place. Each job clears the request when it
 * starts. */
void bd_catalog_cancel(bd_catalog *cat);

/* ---- Backup roots and scanning ----------------------------------------
 *
 * A catalog backs up one or more backup roots (folders, called sources in
 * the code), everything inside them, kept as the folder structure they
 * have. Together they are the primary dataset. */

/* Add a backup root, or give the id of the one that is that folder already
 * (the same path, compared as the file system compares paths, or the same
 * folder reached another way: through a link, or by a mapped network
 * drive letter and its network path). A folder inside a backup root, or
 * holding one, is refused (BD_ERR_EXISTS, with a message naming that
 * root): its files would be backed up twice. Stopped roots
 * (bd_source_set_active 0) do not count. A folder given from the current
 * folder ("Documents", "../Photos") is kept as a full path. */
bd_status bd_source_add(bd_catalog *cat, const char *folder, int64_t *out_source_id);

/* The backup root whose folder this is, however it is spelled or reached
 * (a link, a mapped drive), stopped or not; 0 if none. */
int64_t bd_source_at(bd_catalog *cat, const char *folder);
/* The backup root named by the first len characters of name; where file
 * names ignore letter case (Windows), another case names it too, unless a
 * root has exactly that name. 0 if none. */
int64_t bd_source_named(bd_catalog *cat, const char *name, size_t len);
/* The backup root whose folder is or holds the file or folder at path (a
 * path on this PC, as bd_source_at takes one; it need not be there any
 * more): its id, and in *rest where the path inside the root begins in
 * path (its end for the root itself). 0 if none. */
int64_t bd_source_of_path(bd_catalog *cat, const char *path, size_t *rest);
/* A backup drive is never a backup root, inside one or holding one (as a
 * home folder that is backed up would hold it): its copies would be lost
 * with the files they back up. BD_ERR_EXISTS, with a message naming the
 * root, or BD_OK. Stopped roots do not count. bd_media_init refuses such
 * a folder for a drive; an extra place may be inside a backup root (a
 * Dropbox folder in the home folder). */
bd_status bd_drive_root_check(bd_catalog *cat, const char *folder);
/* Before a folder becomes a backup root (bd_source_add, bd_source_relocate):
 * BD_ERR_EXISTS, saying which, when it is the folder of a backup drive or
 * extra place that is there now, or is inside one, or holds a drive. It may
 * hold an extra place, set up before it or after. */
bd_status bd_root_drive_check(bd_catalog *cat, const char *path);
/* 1 when the root's folder is there, but on another disk than the root's
 * (BD_ROOT_OTHER_DISK). */
int bd_source_other_disk(bd_catalog *cat, int64_t source_id);
/* 1 when the root is not at its path (not there, or another disk is) and its
 * own disk is plugged in at another one, where a scan finds it; 2 when a
 * folder it was in before is back (bd_source_old_place); else 0. *where (may
 * be NULL): that folder, malloc'd, or NULL. */
int bd_source_come_back(bd_catalog *cat, int64_t source_id, char **where);
/* Whether the drive (or extra place) is at its last place now: its ID file
 * reads there, or the disk there is its own. And whether the disk at a
 * backup root's path is the root's own, not another that got its drive
 * letter: by the disk's numbers, else by what is at the top of the root. A
 * remembered path alone tells neither. Changes nothing. */
int bd_media_is_there(bd_catalog *cat, int64_t media_id);
int bd_source_is_there(bd_catalog *cat, int64_t source_id);
/* Before a folder becomes a drive or extra place: BD_ERR_EXISTS when it is
 * BRODALF's own folder on a drive or inside it, as typed or with its links
 * followed (critique 0.23.0, U224, U65); the place's words for a place. */
bd_status bd_drive_nest_check(bd_catalog *cat, const char *folder);
bd_status bd_place_nest_check(bd_catalog *cat, const char *folder);
/* The same; *is_new gets 1 when a new root was added, 0 when the folder
 * was a root already. */
bd_status bd_source_add_ex(bd_catalog *cat, const char *folder, int64_t *out_source_id, int *is_new);

/* The backup roots that are backed up inside folder (a folder bd_source_add
 * refuses because it holds them): fn gets each one's id and path, and
 * returns nonzero to stop. How many there are, or -1 on an error. */
typedef int (*bd_root_fn)(void *ctx, int64_t source_id, const char *path);
int bd_roots_inside(bd_catalog *cat, const char *folder, bd_root_fn fn, void *ctx);
/* Add folder as a backup root, and make every backup root inside it
 * (bd_roots_inside) part of it, in one step: their files and folders, with
 * their versions and copies, their stars, encrypted folders and own skip
 * lists, are the new root's, and those roots are no longer listed. In the
 * catalog only: nothing on a drive moves, and a copy keeps its place there,
 * so nothing is copied again. Otherwise as bd_source_add (a root inside it
 * only through a link or a mapped drive: refused as bd_source_add refuses
 * it). */
bd_status bd_source_add_holding(bd_catalog *cat, const char *folder, int64_t *out_source_id);

/* The active backup root that holds path (a file or folder), or NULL; free
 * it. A scan never backs up the open database or its side files, so a
 * database saved inside a root is not added to every backup again. */
char *bd_root_holding(bd_catalog *cat, const char *path);

/* How two folders lie, as bd_source_add compares backup roots (another
 * spelling, a link or a mapped drive on the way count as the same): 1 the
 * same folder, 2 a is inside b, 3 b is inside a, 0 neither. For the
 * folders chosen for a new database, before it exists. */
int bd_folders_overlap(const char *a, const char *b);

/* The top of the BRODALF backup drive (of any database) that path, a file
 * or folder there or to be made there, is on: the folder above it that
 * holds BRODALF/<id>/BRODALF.media; malloc'd, or NULL when it is on none.
 * A database kept there is lost with the drive. */
char *bd_backup_drive_holding(const char *path);

/* Where a recovery sheet saved at path (a file to be made) would put the
 * key that opens every encrypted copy within reach of others: 1 inside an
 * active backup root, so the next backup copies it to the drives, *what
 * the root; 2 on a backup drive, *what its name (or the drive's top
 * folder, for a drive this database does not know); 3 in an extra place,
 * *what its name; 0 none of these (*what NULL). path is compared as the
 * file it names: a relative path from the working folder, with links,
 * another drive letter for a folder and a mapped drive on the way
 * followed (critique 0.25.0, 2). Free *what. */
int bd_key_sheet_risk(bd_catalog *cat, const char *path, char **what);

/* The BRODALF name of the drive a copy of a database is on (copy_path: a
 * copy as bd_find_catalog_copies gives it, in BRODALF/<id>/ on the drive):
 * the name it has in cat when cat is that database and knows the drive (a
 * rename since is in it), else the name it was set up with, from the
 * drive's BRODALF.media beside the copy. cat may be NULL. malloc'd, or
 * NULL when there is no BRODALF.media there that reads. Reads only. */
char *bd_catalog_copy_drive_name(bd_catalog *cat, const char *copy_path);

/* Point a backup root at where it is now, e.g. under another user name
 * or on another drive letter. The root keeps its name on the drives and
 * its files keep their versions and copies; the next scan finds them by
 * their path inside the root. new_path must be an existing folder that no
 * other backup root is, reached any way, and for a root that is backed up
 * not inside another or holding one (BD_ERR_EXISTS). It is kept as a full
 * path, as bd_source_add keeps it. */
bd_status bd_source_relocate(bd_catalog *cat, int64_t source_id, const char *new_path);

/* Look for a backup root by its files: the folder the catalog has for it
 * is only where it was last. Looked at: the same folder under this user's
 * home folder when it was under another user's, the same disk mounted for
 * this user, and on Windows the same folder on every other local drive
 * letter. A folder counts when at least half the files the catalog checks
 * (up to 64, the same ones each time) are in it at their path in the root
 * with their size; nothing about the computer is used. Gives the folder
 * holding the most of them (free it), how many of how many checked are
 * there, and how many folders counted (places; 0 and NULL when none).
 * Changes nothing. A scan points a root that is not there at the folder
 * without asking only when it is the one place, at least 15 of every 16
 * files checked are there, and the smallest few of them (up to 4) hold
 * the contents the catalog has for them; never a root that waits for its
 * disk (bd_source_wait_for_disk), and never at a folder on another disk
 * than the root's own. Otherwise the caller offers the folders
 * (bd_source_find_all). */
char *bd_source_find(bd_catalog *cat, int64_t source_id, int64_t *found, int64_t *checked, int *places);

/* One folder that holds a missing backup root's files. */
typedef struct {
    const char *path;
    int64_t found;   /* of the files checked, how many are there */
    int64_t checked;
} bd_place_info;
typedef int (*bd_place_fn)(void *ctx, const bd_place_info *p);
/* Every folder bd_source_find counts, the one holding the most first; fn
 * returns nonzero to stop. How many were listed, or -1 out of memory. */
int bd_source_find_all(bd_catalog *cat, int64_t source_id, bd_place_fn fn, void *ctx);

/* Where a backup root was before a scan found its files somewhere else and
 * pointed it there (bd_scan_stats.roots_found), or went on with them on
 * another disk that took the place of its own, or the user did while its own
 * disk was not plugged in, malloc'd; NULL when that was not so, or once the
 * user chose between the two (bd_source_relocate, bd_source_keep_place). *back (may be NULL) gets 1 when that folder is
 * there again, and holds the root's files or is on the disk the root was on:
 * then what comes back is where it is now, which may be another drive
 * letter. The user should say which of the two is the real one, because only
 * one is backed up. */
char *bd_source_old_place(bd_catalog *cat, int64_t source_id, int *back);
/* The backup root stays where it is now: forget where it was before. */
bd_status bd_source_keep_place(bd_catalog *cat, int64_t source_id);

/* Stop backing up a root (active 0), or start again (1). A stopped root is
 * not scanned or backed up and does not count toward the copies you want;
 * its files, versions and copies stay in the catalog and still restore.
 * Starting a root again that is inside another root, or holds one, is
 * refused as bd_source_add refuses it (BD_ERR_EXISTS). */
bd_status bd_source_set_active(bd_catalog *cat, int64_t source_id, int active);

typedef struct {
    int64_t files_seen;
    int64_t dirs_seen;
    int64_t files_new;
    int64_t files_changed;   /* a new version was recorded (the checksum changed) */
    int64_t files_deleted;   /* in the catalog but no longer on disk */
    int64_t files_junk;      /* of these, files that came with a change of many and look encrypted: nothing was lost with them,
                              * and they count as seen (bd_deleted_ack) */
    int change_over;         /* 1: a change of many files that waited for the user's word is undone, as nothing is left of it, or
                              * only change_rest files: too few to say whose doing that is */
    int64_t change_rest;
    int64_t files_older_here, files_missing_here; /* neither changed nor deleted: not brought up to date yet (bd_list_behind) */
    int64_t files_moved;     /* moved or renamed: recognised by checksum, keeping their versions and copies */
    int64_t deleted_no_copy; /* of the files this scan found deleted, those no drive holds */
    /* The others, and those of them a drive in use has as they last were
     * are the rest (critique 0.26.0, 19): of deleted_no_copy, those whose
     * copies were all found damaged or missing; those with only an older
     * version there; those only on drives marked lost or broken. */
    int64_t deleted_no_good, deleted_older_only, deleted_lost_only;
    int64_t bytes_hashed;
    int64_t skipped_links;
    int64_t errors;
    int64_t skipped;         /* files and folders left out by the skip lists */
    int64_t files_in_use;    /* another program has them open; see bd_list_in_use */
    int64_t files_online_only; /* cloud files not on this PC (OneDrive "online-only"): left alone, not downloaded */
    int64_t files_by_date;   /* on a disk that keeps no change times (bd_source_by_date): taken to be as they were by size
                              * and date, not read again by this scan */
    int64_t files_same_date; /* of files_changed, those whose size and date are as they were (bd_list_same_date) */
    int64_t files_damaged;   /* bit-rot scan: contents changed but size and time did not; see bd_list_damaged */
    int64_t roots_missing;   /* backup roots not found (unplugged, moved): skipped, nothing marked deleted */
    int64_t roots_stopped;   /* backup roots no longer backed up: not scanned */
    /* Of roots_missing, those whose folder is there but is not the one the
     * catalog knows: a tenth or less of its files are in it as the catalog
     * has them (at their path, or moved inside it), and more are not there
     * at all than are there but changed. An empty folder made under the
     * same name, or another folder of files with the same path. Left as the
     * last scan saw them, nothing marked deleted. bd_source_info.files_gone
     * says how many files were not found. */
    int64_t roots_emptied;
    /* Of roots_missing, those waiting for their disk to be plugged in
     * (bd_source_wait_for_disk): the caller need not ask about them. */
    int64_t roots_waiting;
    /* Of roots_missing, those whose path is on another disk now than the
     * one the root was on, which may hold an older copy of it: held, neither
     * scanned nor backed up, until that disk is plugged in again, under any
     * letter, or the user says that the root is on this disk now
     * (bd_source_relocate, also to the path it has). */
    int64_t roots_other_disk;
    /* Of files_online_only, those the catalog knew whose size or time
     * changed: edited elsewhere, so the newest version is only in the
     * cloud. Counted at risk until they are on this PC and scanned. */
    int64_t files_cloud_changed;
    /* Of skipped_links, those leading to a folder or file no backup root
     * holds: what is behind them is not backed up (bd_list_links). */
    int64_t links_not_followed;
    /* Backup roots whose folder was not there and were found by their
     * files somewhere else (bd_source_find), in one place only: pointed
     * there (bd_source_relocate) and scanned there. Not in roots_missing. */
    int64_t roots_found;
    /* Backup roots found that way earlier whose old folder is there again
     * holding their files (bd_source_old_place): the user should say which
     * is the real one. */
    int64_t roots_back;
    /* Files the catalog had that a skip rule leaves out since this scan: still
     * in their folder, no longer backed up. Not in files_deleted, though they are
     * marked deleted in the catalog like files gone from their folder, for
     * the user to keep or forget (bd_list_deleted), with their versions and
     * copies. */
    int64_t files_left_out;
    /* Of files_deleted, those a skip rule had left out before: a scan looks
     * whether they are still there by their names alone. They count as
     * marked as seen (bd_deleted_ack). */
    int64_t files_left_out_gone;
    /* Files deleted from their folder that are back in it with contents
     * BRODALF has (put back from a drive, say): not in files_new, as the
     * same checksum is no new file (critique 0.22.0, 30). */
    int64_t files_back;
    /* Of files_back, those back with the contents of an older version, not
     * the ones they had when they were deleted (U75). */
    int64_t files_back_older;
    /* Of files_back, those that were never deleted: a skip rule left them
     * out, and no longer does (critique 0.26.0, 47). */
    int64_t files_back_left_out;
    /* Files new to the catalog whose contents BRODALF already has a good
     * copy of, as another file (a copy restored with Keep both, say): not
     * in files_new either. Each still gets a copy of its own under its own
     * name at the next backup. */
    int64_t files_same;
    /* Stars, folders set to be encrypted and lines of a root's own skip
     * list that went with the folder they name when it was renamed or
     * moved (U154, U164, U197, U202). */
    int64_t marks_moved;
    /* Stars and folders set to be encrypted that match no file now: the
     * scan names each (renamed or moved where it could not follow). Also
     * a line of a root's own skip list whose path was there at the last
     * scan and is not now, while files are new: it may be backed up again
     * under its new name (U202), named once. */
    int64_t marks_lost;
} bd_scan_stats;

/* The skip lists: files and folders a scan leaves out. One list for the
 * catalog, and one more for each backup root; a file either one matches
 * is left out. One pattern per line, matched against names ignoring case,
 * with * and ? as wildcards. A pattern ending in / matches folders only
 * (and everything inside them). A pattern with a / elsewhere is matched
 * against the whole path inside the backup root, like "Photos/Exports/".
 * Blank lines and lines starting with # are ignored. Files already in the
 * catalog that are now left out are marked deleted, as if gone from their
 * folder, so they show among the deleted files for the user to keep or
 * forget. */
const char *bd_skip_list_default(void);
/* The catalog's list (the default until one is set). malloc'd. */
char *bd_skip_list_get(bd_catalog *cat);
/* NULL goes back to the default; "" skips nothing. */
bd_status bd_skip_list_set(bd_catalog *cat, const char *patterns);
/* How many lines BRODALF now leaves out by default were added to the
 * catalog's saved list when it was opened (each line is told once: this
 * returns 0 after that). A list the user saved keeps every line they
 * took out; one with nothing in it stays empty. */
int bd_skip_list_new_defaults(bd_catalog *cat);
/* One backup root's own list ("" until one is set). malloc'd. */
char *bd_source_skip_get(bd_catalog *cat, int64_t source_id);
/* NULL or "" clears it. */
bd_status bd_source_skip_set(bd_catalog *cat, int64_t source_id, const char *patterns);
/* A file or folder that a line leaves out and that is renamed stays left out:
 * the scan adds a line for its new name to its root's own list. That line goes
 * again when the person takes off the one it came from (bd_skip_list_set,
 * bd_source_skip_set, bd_skip_rules_remove), unless another line leaves out
 * what that one did. What the last of these calls did, for the person to be
 * told: each such line that went; and each that stays, so that what it names
 * is still left out (from: the line that is behind it now, "" when it is not
 * known). Gives how many; fn may be NULL. */
typedef struct {
    int64_t source_id;
    const char *source_name;
    const char *rel_path; /* what the line names, in the root */
    int is_dir;
    const char *line;     /* on the root's own list, before if it went */
    const char *from;     /* the line it came from; "" for one the person wrote */
    int went;
    int own;              /* the line is on the root's own list, else on every root's */
} bd_skip_told;
typedef int (*bd_skip_told_fn)(void *ctx, const bd_skip_told *told);
int bd_skip_list_told(bd_catalog *cat, bd_skip_told_fn fn, void *ctx);
/* The person wrote this line, on the root's own list already, themselves: it
 * goes with no other. */
void bd_source_skip_theirs(bd_catalog *cat, int64_t source_id, const char *line);
/* Leave one file (or folder) out of its root's scans from now on: its path
 * is added to that root's own list, as a line starting with / (a path from
 * the top of the root, so files of the same name elsewhere are still
 * backed up). Nothing is deleted: the next scan shows it among the deleted
 * files, and the copies already made stay on the drives and still restore. */
bd_status bd_leave_out(bd_catalog *cat, int64_t node_id);
/* 1 if rel_path (inside a backup root, '/'-separated) is skipped. */
int bd_skip_match(const char *patterns, const char *rel_path, int is_dir);
/* 1 when the line names no file or folder, so it would leave nothing out
 * ("", "/", quotes with nothing between them); 0 for a rule or a comment. */
int bd_skip_line_empty(const char *line);
/* Back up again a file a skip rule leaves out (critique 0.23.0, U142):
 * bd_skip_rules_for gives the lines of its root's own list and of the
 * catalog's list that leave it (or a folder it is in) out, as written
 * there, each ending in '\n' ("" if none; NULL when out of memory or not
 * found; free it); bd_skip_rules_remove takes those lines out of the lists.
 * A line of the catalog's list leaves files out of every root. The next
 * scan backs the files up again. */
char *bd_skip_rules_for(bd_catalog *cat, int64_t node_id);
/* Why a file or folder is left out: the line that does it, or that leaves out
 * a folder it is in; whether that is on its root's own list; and, when BRODALF
 * added the line because what another one left out was renamed, that one (else
 * ""). 1, or 0 when no line does now. */
typedef struct { char *line, *from; int own; } bd_left_out_why;
int bd_left_out_why_get(bd_catalog *cat, int64_t source_id, const char *rel_path, int is_dir, bd_left_out_why *out);
void bd_left_out_why_free(bd_left_out_why *w);
bd_status bd_skip_rules_remove(bd_catalog *cat, int64_t node_id);

/* Names typed in either Unicode form: s in its decomposed form (NFD):
 * precomposed letters (Latin with Vietnamese, Greek, Cyrillic, kana and the
 * rest of the Basic Multilingual Plane, Hangul syllables) as a letter and
 * its combining marks, marks in their canonical order, so that "Clé" typed
 * either way compares equal. Free it; NULL when out of memory (critique
 * 0.23.0, U51). bd_same_name: a and b are the same name so.
 * bd_combining_class: the canonical combining class of a code point (0 for
 * a letter, more for a mark that goes with the letter before it). */
char *bd_nfd(const char *s);
#ifdef _WIN32
/* Text as Windows takes it and back, malloc'd. Use these for paths: Windows
 * allows a name with half an emoji in it (a surrogate alone), which its own
 * conversions replace by another character, and the file is not found. */
wchar_t *bd_wide(const char *utf8);
/* A path as Windows' own calls take it, however long it is. malloc'd. */
wchar_t *bd_wide_path(const char *path);
char *bd_utf8(const wchar_t *w);
#endif
int bd_combining_class(unsigned cp);
int bd_same_name(const char *a, const char *b);

typedef struct {
    /* Bit-rot scan: also read every file whose size and time are
     * unchanged and compare its checksum with the catalog's. A file whose
     * contents changed anyway is listed (bd_list_damaged), not recorded as
     * a new version: its copies on the drives are the good ones. Reads
     * everything, so it takes as long as the first scan did. */
    int bitrot;
    /* Only the files another program had open at the last scan or backup
     * (bd_list_in_use) are read again, once their shadow copies are
     * staged (bd_shadow_stage, bd_substitute_add): nothing else is looked
     * at, so nothing is marked deleted and the roots keep when they were
     * last scanned. stats count those files alone; files_in_use those
     * still not read. */
    int in_use;
} bd_scan_opts;

/* Scan every backup root. New or changed files are hashed (BLAKE3) and get
 * a new version; a file whose checksum did not change is not a new
 * version, whatever its size or time say. Unreadable entries are logged
 * and skipped. A root that cannot be found is skipped without marking
 * anything deleted, and listed (bd_source_info.missing) so the user can
 * say where it is now (bd_source_relocate) or restore it. Before that, a
 * root that is not there is looked for by its files (bd_source_find): when
 * one folder surely holds them, the root is pointed there and scanned there
 * (bd_scan_stats.roots_found). Files moved or renamed inside or between
 * roots are recognised by checksum and keep their versions and copies;
 * nothing on any drive is moved. A root whose folder is there but holds
 * other files than the catalog knows (bd_scan_stats.roots_emptied) is
 * treated like one that is not there, and the log says where its files
 * are when another folder holds them. */
bd_status bd_scan(bd_catalog *cat, bd_scan_stats *stats, bd_log_fn log, void *log_ctx);
bd_status bd_scan_ex(bd_catalog *cat, const bd_scan_opts *opts, bd_scan_stats *stats, bd_log_fn log, void *log_ctx);
/* The user says the files missing from an emptied root really were
 * deleted: the next scan of it marks them deleted as usual (they stay in
 * the catalog with their copies). Good for one scan; until this database
 * is closed. */
bd_status bd_source_accept_gone(bd_catalog *cat, int64_t source_id);
/* The backup root is on a disk that is usually unplugged, or on a network
 * share that is often out of reach (on: 1): while it cannot be found,
 * scans skip it quietly (bd_scan_stats.roots_waiting), and it is never
 * pointed at another folder by its files. A scan that finds it scans it as
 * usual; the wait stays, for the next time, until it is ended (on: 0).
 * Kept in the catalog. */
bd_status bd_source_wait_for_disk(bd_catalog *cat, int64_t source_id, int on);

/* The links (symbolic links, junctions) the last scan found in the backup
 * roots and did not follow, whose target no backup root holds; the old
 * hidden "My Documents" kind are left out. Adding the target as a backup
 * root backs up what is behind one. */
typedef struct {
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    const char *target; /* where it leads, as a full path */
    int is_dir;
    int declined; /* the person said not to back up what it leads to (bd_link_decline) */
} bd_link_info;
typedef int (*bd_link_fn)(void *ctx, const bd_link_info *info);
bd_status bd_list_links(bd_catalog *cat, bd_link_fn fn, void *ctx);
/* Remember in the catalog that the person does not want what target leads
 * to backed up, so the window app stops offering it (the link is still
 * listed, with declined set). */
bd_status bd_link_decline(bd_catalog *cat, const char *target);
/* Where the link at path leads (a full path, malloc'd), or NULL if path is
 * not a link or leads nowhere. */
char *bd_path_link_target(const char *path);

/* Files a bit-rot scan found changed without their size or time changing.
 * They are kept in the catalog, so they are still listed after it is
 * closed and opened again, until the user accepts the change
 * (bd_damaged_accept) or a later scan reads the file and finds it right
 * again (restored from a drive) or records it as a new version (it was
 * changed again, with its time). A file gone from its folder is not
 * listed. */
typedef struct {
    int64_t node_id;
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    int64_t size;
    const char *hash_on_record;
    const char *hash_found;
    int64_t found_ms;        /* when a bit-rot scan first found it like this */
    int64_t version_id;      /* the version on record, whose copies are the good contents (bd_restore_version) */
    int copies;              /* drives in use that hold a good copy of it; 0: a restore brings nothing back */
} bd_damaged_info;
typedef int (*bd_damaged_fn)(void *ctx, const bd_damaged_info *info);
bd_status bd_list_damaged(bd_catalog *cat, bd_damaged_fn fn, void *ctx);
/* The files as they were by size and time that the last bit-rot scan could
 * not read at all, the likeliest sign of a disk that is failing (critique
 * 0.26.0, 62); hash_found is "". Kept while the database is open. */
bd_status bd_list_bitrot_unread(bd_catalog *cat, bd_damaged_fn fn, void *ctx);
/* The last bit-rot scan (bd_scan_opts.bitrot) that went through every
 * backup root, with or without files it could not read: when it finished
 * and how many files it read (those it could not read left out). Both 0
 * when there was none. */
bd_status bd_last_bitrot_scan(bd_catalog *cat, int64_t *finished_ms, int64_t *files_read);
/* Some programs change a file through the PC's memory (a memory map), which
 * on NTFS moves none of its times: a scan finds that by the disk's change
 * journal. Whether the last whole scan of the root had it: 0 it did (or the
 * disk is of a kind that never has one); BD_JOURNAL_OFF it is off on that
 * disk; BD_JOURNAL_GAP it did not go back to the scan before, and no scan
 * has read every file since (bd_scan_opts.bitrot). Then only such a scan
 * finds those changes. */
enum { BD_JOURNAL_OFF = 1, BD_JOURNAL_GAP = 2 };
int bd_source_journal(bd_catalog *cat, int64_t source_id);
/* FAT, FAT32 and exFAT keep no time of change: a change that leaves a file's
 * size and date as they were is seen only by reading it. A scan there reads
 * containers and virtual disks every time and the other files in turns, each
 * within a month (at least 256 MB at each scan, no more than a quarter of
 * all); a bit-rot scan reads all. 1 when the last scan found the root on such
 * a disk; *files (may be NULL): how many of its files that scan did not read
 * again, so that such a change to them would not be known yet. */
int bd_source_by_date(bd_catalog *cat, int64_t source_id, int64_t *files);
/* The files the last scan found changed though their size and date are as
 * they were, on such a disk: by a program that keeps the date, or because
 * the disk is failing; the file does not tell which. Their contents now are
 * recorded and backed up like any change; those before stay as the version
 * with number version_before. Kept while the database is open. */
typedef struct {
    int64_t node_id;
    const char *source_name, *rel_path;
    int version_before;
    int before_on_drive; /* a drive has a good copy of it */
} bd_same_date_info;
typedef int (*bd_same_date_fn)(void *ctx, const bd_same_date_info *f);
bd_status bd_list_same_date(bd_catalog *cat, bd_same_date_fn fn, void *ctx);
/* The file as it is now is right after all (it was changed on purpose):
 * record it as a new version, to be backed up like any change, and stop
 * listing it. BD_ERR_NOT_FOUND if it is not listed. To get the good
 * contents back instead, restore the file. */
bd_status bd_damaged_accept(bd_catalog *cat, int64_t node_id);
/* The good copy was put back at path, where the file listed as damaged
 * (node_id) is: read it, and when it holds the version on record, stop
 * listing it. BD_ERR_NOT_FOUND if it is not listed, BD_ERR_INVALID if the
 * file there is not that version (critique 0.23.0, U44). */
bd_status bd_damaged_put_back(bd_catalog *cat, int64_t node_id, const char *path);
/* Only whether the file at path holds the version on record of the file
 * listed as damaged (node_id), as bd_damaged_put_back reads it; it stays
 * listed. For a good copy restored under another name, checked before it
 * takes the damaged file's place (critique 0.25.0, W6). */
bd_status bd_damaged_good_at(bd_catalog *cat, int64_t node_id, const char *path);

/* ---- Files in use ------------------------------------------------------ */

/* Files another program has open so that nobody else can read them (an
 * Outlook .pst while Outlook runs, some databases), found by the last scan
 * or backup. They are skipped and listed here; the catalog keeps what it
 * knew about them. Closing the program and scanning again picks them up. */
typedef int (*bd_in_use_fn)(void *ctx, const char *path, int64_t size);
bd_status bd_list_in_use(bd_catalog *cat, bd_in_use_fn fn, void *ctx);

/* Read path from staged instead, for scans and backups, until cleared: a
 * copy of a file in use taken from a shadow copy. path is as listed by
 * bd_list_in_use. Nothing calls this by itself: the app offers it after a
 * scan or backup that met files in use, and the user chooses. */
bd_status bd_substitute_add(bd_catalog *cat, const char *path, const char *staged);
void bd_substitutes_clear(bd_catalog *cat);

/* Windows: copy files in use out of a Volume Shadow Copy of their drive (a
 * snapshot Windows takes that no program holds open), into dest_dir as
 * 1.bin, 2.bin, ... in order. Needs administrator rights. Returns how many
 * were copied (ok[i] set for each), or -1 with a reason in err. */
int bd_shadow_copy_files(const char *const *paths, int n, const char *dest_dir, int *ok, char *err, size_t err_len);

/* The app runs an elevated copy of itself to take the shadow copy. What it
 * hands over is a list file (who asked, the backup roots, the files) whose
 * BLAKE3 hash goes on the helper's command line, so nothing can change it
 * after Windows asked for permission. user_sid is the asking user's SID
 * ("S-1-5-21-..."). Returns the list's text (malloc'd) and its hash, or
 * NULL if a string holds a line break. */
char *bd_shadow_list_format(const char *user_sid, const char *const *folders, int n_folders, const char *const *files,
                            int n_files, char hash_out[65]);

typedef struct {
    char *user_sid;
    char **folders;
    int n_folders;
    char **files;
    int n_files;
} bd_shadow_list;

/* 0, -1 not a list, -2 the text does not match expected_hash. */
int bd_shadow_list_parse(const char *text, size_t len, const char *expected_hash, bd_shadow_list *out);
void bd_shadow_list_free(bd_shadow_list *list);

/* 1 if path is a plain "X:\..." path strictly inside one of the folders,
 * compared ignoring ASCII case; "." and ".." parts, ":" streams, UNC and
 * device paths never are. */
int bd_shadow_path_allowed(const char *path, const char *const *folders, int n_folders);

/* The elevated helper (brodalf.exe --shadow-copy <out dir> <list> <hash>):
 * reads the list once and checks its hash, refuses every file outside the
 * backup roots it names, makes out_dir as a new folder that only
 * administrators can write to and the asking user can read and empty, and
 * copies the files there as 1.bin, 2.bin, ... (by their place in the list).
 * out_dir/result.txt gets one line per file ("ok", "failed" or "refused")
 * and "error: ..." if something went wrong. Returns how many were copied,
 * or -1 with the reason in err. */
int bd_shadow_helper(const char *out_dir, const char *list_path, const char *list_hash, char *err, size_t err_len);

/* In this process instead (the command-line tool's --shadow-copy, run as
 * administrator): copy every file in use that the last scan or backup met
 * (bd_list_in_use) out of a shadow copy into a new folder in the temp
 * folder, and read those copies in their place (bd_substitute_add).
 * Returns how many are ready (0: none was in use), or -1 with the reason in
 * the catalog error. Where some drives could not have one, the files on the
 * others are copied, and the catalog error says which drives (else it is
 * empty). *dir_out is the folder, for bd_shadow_unstage. */
int bd_shadow_stage(bd_catalog *cat, char **dir_out);
/* 1 when Windows can take a shadow copy of the drive path is on (NTFS, ReFS):
 * offered only for files on such a one. */
int bd_shadow_possible(const char *path);
/* Stop reading those copies, and delete them and their folder. */
void bd_shadow_unstage(bd_catalog *cat, const char *dir);

/* ---- Storage (media) ------------------------------------------------- */

/* Prepare a drive or folder as storage for this catalog. Writes
 * <root>/BRODALF/<catalog-uuid>/BRODALF.media with a new media ID.
 * BD_MEDIA_ENCRYPTED makes every copy on it encrypted (the catalog must
 * have a passphrase and be unlocked); this cannot be changed later. */
#define BD_MEDIA_ENCRYPTED 1u
/* An extra place for starred files rather than one of the N copies (see
 * bd_place_add, which sets this). */
#define BD_MEDIA_SECONDARY 2u
/* With BD_MEDIA_ENCRYPTED only: hide file and folder names on the drive
 * too. Each name there becomes 24 letters and digits made from the real
 * one with the key; the real names are only in the catalog, whose copy on
 * the drive is encrypted. How many files and folders there are, and their
 * sizes, still show. Cannot be changed later. A catalog with such a drive
 * is saved as schema 9, which BRODALF 0.8.0 and older will not open. */
#define BD_MEDIA_HIDE_NAMES 4u
/* A drive gets a copy of the catalog as soon as it is set up. With
 * BD_MEDIA_COPY_LATER it does not: the caller backs up to it straight
 * away, and that backup puts the copy there, so setting up and backing up
 * write one copy, not two (critique 0.22.0, 30); the catalog on this PC
 * is still saved. If that backup does not put one there, the caller does
 * (bd_catalog_copy_to_media). */
#define BD_MEDIA_COPY_LATER 8u
bd_status bd_media_init(bd_catalog *cat, const char *root, const char *label, unsigned flags, int64_t *out_media_id);

/* Tell BRODALF a known drive is connected at root. Identifies it by its
 * BRODALF.media file (not by drive letter) and records the mount and free
 * space, and reads the disk's health data. It checks no copies: that is
 * bd_media_check, run when the user asks. Files with a good copy on
 * connected storage stop being greyed out. */
typedef struct {
    int64_t copies;
    int64_t ok;
    int64_t missing;
    int64_t bad;        /* reads, but is not as it was written */
    int64_t unreadable; /* could not be read: a failing drive, a bad cable, or no permission */
    int read_errors;    /* 1: the drive gave errors for some of those */
    int64_t rehashed;
    int64_t skipped;   /* encrypted copies that need the passphrase to check */
    /* bd_media_check only. The newest copy of the catalog on the drive:
     * 1 it reads, -1 it is damaged (the next backup puts a new revision
     * there), 0 not read (none there, or encrypted and locked). */
    int catalog_copy;
    int64_t catalog_revision;
    /* Half-written files BRODALF left on the drive (names ending in
     * .brodalf-tmp, from a copy that stopped, as at a power cut), older
     * than an hour: bd_media_remove_leftovers removes them. */
    int64_t leftovers, leftover_bytes;
    /* bd_media_check only: good copies on the drive whose full path there
     * is over BD_LONG_PATH characters (bd_media_long_paths). */
    int64_t long_paths;
    /* bd_media_check only: another disk with the drive's ID is plugged in
     * too (bd_media_twice_now), so its copies still do not count. */
    int twice;
    /* Copies of older versions or deleted files still damaged or missing,
     * as the user accepted (bd_media_accept_old_bad): not in missing or
     * bad, as no backup writes them again and nothing is left to do. */
    int64_t accepted;
    /* Not in missing or bad: BRODALF put other contents there since, or the
     * drive was emptied, as another copy of this database on it says, or the
     * contents of another version are there. Nothing is damaged. */
    int64_t replaced;
    /* Nor those not as written, or gone, where a copy of the database on the
     * drive that may say why cannot be read: whether they are newer or
     * damaged is not known. */
    int64_t untold;
    /* Of missing: copies of older versions or deleted files that another disk
     * of the drive has (bd_list_other_disks), so they are not on this drive's
     * list any more; and those of them that another drive has as well. */
    int64_t other_disk_old, other_disk_old_elsewhere;
} bd_check_stats;

bd_status bd_media_connect(bd_catalog *cat, const char *root, int64_t *out_media_id, bd_log_fn log, void *log_ctx);
/* The person named the folder the drive was just connected at: that disk is the
 * one meant, whichever other disk with its ID is found later. */
void bd_media_stay(bd_catalog *cat, int64_t media_id);
/* A backup to the drives connected from now on (on 1) follows at once: it
 * looks for every copy on them, so connecting them does not do it too. */
void bd_catalog_backup_follows(bd_catalog *cat, int on);
/* A drive not found where it was last, such as a folder on a NAS whose
 * drive letter changed: the same folder on the other drive letters, and
 * under this user's home folder when it was under another's. The first
 * that holds the drive's ID file (connect it with bd_media_connect), or
 * NULL; says where in log. Changes nothing. */
char *bd_media_find_elsewhere(bd_catalog *cat, int64_t media_id, bd_log_fn log, void *log_ctx);
/* Where the drive's ID file reads now, other than at except_root (NULL for
 * none): at its last place, the same folder on another drive letter or
 * mounted for this user, or on any drive letter (Windows) or mounted disk
 * (/media, /run/media, /mnt, /Volumes). That disk is the drive. malloc'd;
 * NULL when nowhere (critique 0.23.0, U01, U02, U105). */
char *bd_media_find_any(bd_catalog *cat, int64_t media_id, const char *except_root);
/* This database's folder on the disk of a drive, under another name or in
 * another folder than <root>/BRODALF/<database id>: a person renamed or moved
 * it, and its copies are most likely in it, so the disk is neither a new drive
 * nor a wiped one. */
typedef struct {
    char folder[1024]; /* the folder, as it is called now */
    char from[1024];   /* what was moved or renamed: it, or one above it ... */
    char to[1024];     /* ... and where that belongs, for BRODALF to know the drive again */
    char root[1024];   /* a folder the drive could be used in just as it is; "" none */
    int64_t media_id;  /* whose it is; 0 not known */
    int renamed;       /* from and to are in one folder: only the name is another */
    int taken;         /* something is at to: that has to be moved out of the way first */
    int partly;        /* none found, and the time was up before all folders were looked at */
} bd_moved_folder;
/* Looks for it on the volume of root, two folders deep, for some seconds at
 * most: that of the drive media_id, or (0) in root alone, that of any drive the
 * disk may be. 1 and where it is, or 0. */
int bd_media_moved_folder(bd_catalog *cat, const char *root, int64_t media_id, bd_moved_folder *out);
/* The person says that the disk at root is none of the drives that are not plugged
 * in, though it may be by what it says of itself (another disk, a new drive or not
 * for backups; or it is the drive except, wiped). It is not asked about for them
 * again; the copies on each of them count once that drive itself was plugged in.
 * Of how many drives that is news. bd_media_init and bd_media_erased do it too. */
int bd_media_another_disk(bd_catalog *cat, const char *root, int64_t except);
/* What was found on a disk of the copies recorded on a drive: some by name
 * and size, a few small ones read through. */
typedef struct {
    int64_t looked;                 /* copies looked for (0: none recorded as good) */
    int64_t there;                  /* there, of the size they were written with */
    int64_t gone, longer, shorter;  /* not there; bigger or smaller than written */
    int64_t read, wrong, zeros;     /* of those there: read, then not as written, then nothing but zeros */
    int64_t unreadable;             /* of those there: could not be read, so not in read: no sign of ransomware */
    int64_t strangers;              /* files beside copies that are gone, that BRODALF did not write */
    int64_t replaced;               /* in there unless it is gone: BRODALF has other contents there by now, or the drive was emptied, as
                                     * its own copy of the database says */
    int64_t untold;                 /* not as written, and a copy of the database there that cannot be read may say why */
} bd_drive_found;
/* How many of those are as they were written: a look at whether the disk at
 * root holds the drive's copies. Changes nothing. */
int64_t bd_media_copies_present(bd_catalog *cat, int64_t media_id, const char *root, int64_t *looked);

/* The disk at root holds this database's BRODALF folder, but no drive ID
 * file that reads: which of the drives not plugged in it is, by the disk's
 * own numbers, the copies on it and the place, in that order. 0 when the
 * disk is no such (then *out is all zeros), else 1. Changes nothing. */
typedef struct {
    int64_t media_id; /* 0: it cannot be told */
    int known;        /* it is that drive: the disk itself says so, or no other drive of yours could be it */
    int several;      /* the copies on it fit more than one drive */
    int none_left;    /* none of the drive's copies is there as it was written */
    int hit;          /* other files or contents are in their place, as ransomware leaves them */
    bd_drive_found found;
} bd_unnamed_drive;
int bd_media_unnamed(bd_catalog *cat, const char *root, bd_unnamed_drive *out);
/* The same, and what it found decides what counts: with none of its copies
 * left the drive stands as wiped (bd_media_info.wiped); with some, those
 * that are not right are marked so.
 * bd_media_note_wiped does this where each drive was last seen; call it for
 * any other disk that is plugged in with BRODALF's folder and no ID file.
 * 1 when what counts changed. */
int bd_media_note_unnamed(bd_catalog *cat, const char *root);
/* Folders of copies on the drive that a person renamed or moved inside
 * BRODALF's folder, as last looked: was and is are their places there, n how
 * many copies are in one. Back in the old folder each of them is read, and
 * counts. fn not 0: stop. How many. */
typedef int (*bd_renamed_fn)(void *ctx, int64_t media_id, const char *was, const char *is, int64_t n);
int bd_list_renamed_inside(bd_catalog *cat, int64_t media_id, bd_renamed_fn fn, void *ctx);
/* The drive looks hit by ransomware (bd_media_info.hit). */
int bd_media_hit(bd_catalog *cat, int64_t media_id);
/* What looks like ransomware now, on the drives and on this PC, and whether
 * the person said since the last of it showed that this PC is clean. Until
 * then no drive should be plugged in, checked, backed up to or restored
 * from: what encrypted the files may still run. A mass change
 * (bd_mass_change) is not among it: most of those are the person's own. */
typedef struct {
    int drives;       /* drives that look hit (bd_media_hit), none marked lost */
    int roots;        /* backup roots held with other files in the place of theirs (bd_root_replaced) */
    int unsaid;       /* 1: nobody said yet that this PC is clean (bd_ransom_clean) */
    int64_t media_id; /* unsaid: the drive found hit last, though a check of it was made since; 0 none */
    int clean;        /* said, and nothing more was found since: no drive, no backup root, no mass change */
} bd_ransom_info;
bd_status bd_ransom_get(bd_catalog *cat, bd_ransom_info *out);
/* The person says this PC is clean, or that it was no ransomware: remembered
 * until another drive or backup root looks hit. Save the catalog after. */
bd_status bd_ransom_clean(bd_catalog *cat);
void bd_media_disconnect(bd_catalog *cat, int64_t media_id);

/* Where a drive is kept, or what is written on it ("Box A", "top shelf").
 * Optional; "" or NULL clears it. */
bd_status bd_media_set_location(bd_catalog *cat, int64_t media_id, const char *location);

/* Rename a drive. The new name is kept in the catalog; the drive's
 * BRODALF.media file keeps the name it was set up with (only read when the
 * catalog has lost the drive), as writing it again would replace it, a
 * delete and a rename on FAT and exFAT that a power cut between leaves with
 * no ID file. Two drives or places cannot share
 * a name (whatever the case, and the spaces around it): bd_media_init and
 * bd_media_rename give BD_ERR_EXISTS for one already taken. Drives that
 * shared a name before this was checked keep it. */
bd_status bd_media_rename(bd_catalog *cat, int64_t media_id, const char *label);
/* Every drive plugged in now (still there) was seen now: its last seen
 * time moves on, as at the end of a job or a refresh while it stays
 * plugged in. A reading: no change that needs a save of its own, and
 * every save of the catalog takes this reading too. */
void bd_media_seen(bd_catalog *cat);
/* The drive or place other than except_id already called label (compared
 * as bd_media_rename does), or 0. */
int64_t bd_media_named(bd_catalog *cat, const char *label, int64_t except_id);

/* Check every copy on a connected drive: that it is there, with the right
 * size, and that its checksum is right (every copy is read back). A copy
 * found missing or damaged stops counting until a backup writes it again,
 * or a later check finds it there again as it was. An encrypted drive
 * needs the passphrase. A drive that stops answering or is unplugged
 * during the check is not taken for missing copies: the check stops with
 * BD_ERR_DRIVE_GONE, keeps the copies it found good, and marks nothing
 * missing or damaged. */
bd_status bd_media_check(bd_catalog *cat, int64_t media_id, bd_check_stats *stats, bd_log_fn log, void *log_ctx);
/* How many copies on the drive are encrypted (sealed one by one on a
 * plain drive, or every copy on an encrypted drive): a check reads them
 * only with the passphrase. */
int64_t bd_media_sealed_copies(bd_catalog *cat, int64_t media_id);
/* Good copies on the drive whose full path at root (NULL: where it is
 * plugged in, or was last), BRODALF\<database id>\ included, has more
 * than BD_LONG_PATH characters as Windows counts them. BRODALF writes and
 * restores them, but File Explorer and programs on a PC without long paths
 * turned on may not open or copy them by hand, as on another PC. Counted
 * on every system, as the drive may be read on Windows. -1 on error. */
#define BD_LONG_PATH 259
int64_t bd_media_long_paths(bd_catalog *cat, int64_t media_id, const char *root);
/* Count the half-written files bd_media_check counts in leftovers, on a
 * connected drive, without checking its copies. */
bd_status bd_media_leftovers(bd_catalog *cat, int64_t media_id, int64_t *n, int64_t *bytes);
/* Files named like half-written ones that are none of those, and never removed:
 * all of a copy that is nowhere else on the drive, or that cannot be told (it
 * is encrypted and the passphrase was not given, or the drive has a copy of
 * the database that knows more than the open one). */
int64_t bd_media_leftovers_kept(bd_catalog *cat, int64_t media_id, int64_t *bytes);
/* Remove the half-written files bd_media_check counted in leftovers: only
 * BRODALF's own .brodalf-tmp files in its folder on the drive, never one that
 * is all of a copy (those get their names first). *removed is how many went. On a drive that needs a check
 * (bd_media_needs_check) it removes nothing and fails with BD_ERR_INVALID. */
bd_status bd_media_remove_leftovers(bd_catalog *cat, int64_t media_id, int64_t *removed);

/* Does the volume holding path need a check? A FAT or exFAT drive that was
 * not closed properly (a power cut, or pulled out while in use) stays so
 * on Windows until it is checked (File Explorer: the drive's Properties,
 * Tools, Check). There a rename cut short can have left two names sharing
 * one file's space on the disk, so removing or writing over the one spoils
 * the other. Until it is checked BRODALF removes, truncates and writes over
 * nothing it finds there, its own leftovers included, and renames over
 * nothing there: only files the same run made new. Backups still write new
 * copies there; what is left over stays, counted as before. 1 it needs a
 * check, 0 it does not, -1 it cannot be told (always, elsewhere than
 * Windows): then BRODALF does as on a drive that needs none. */
int bd_path_needs_check(const char *path);
/* The same for a drive where it is plugged in now (-1 when it is not). */
int bd_media_needs_check(bd_catalog *cat, int64_t media_id);
/* Why BRODALF did not remove or change something on such a drive, after
 * the words for what it did not do ("nothing was removed: "). */
#define BD_WHY_NEEDS_CHECK                                                                                         \
    "the drive was not closed properly (a power cut, or it was pulled out while in use) and Windows has not "      \
    "checked it since; check it in File Explorer (right-click the drive, Properties, Tools, Check): until then "  \
    "BRODALF removes nothing on it"


/* Read back and hash every copy on a connected drive that has not been
 * read back in max_age_days (0: every copy). Copies never read back since
 * they were written always count, and so do copies marked missing, in
 * case they are there again. As bd_media_check for a drive that goes. */
bd_status bd_media_verify(bd_catalog *cat, int64_t media_id, int max_age_days,
                          bd_check_stats *stats, bd_log_fn log, void *log_ctx);

/* Read back only the copies on a connected drive never read back since
 * they were written (bd_copy_info.read_back 0), such as everything the
 * last backup wrote. As bd_media_check for a drive that goes. */
bd_status bd_media_verify_unread(bd_catalog *cat, int64_t media_id, bd_check_stats *stats, bd_log_fn log, void *log_ctx);

/* ---- Compressing a backup drive ----------------------------------------- */

/* Windows' own file compression (NTFS) for BRODALF's folder on a backup
 * drive: an option the person turns on or off, never something BRODALF
 * does by itself. Copies stay ordinary files that any Windows PC reads;
 * Windows makes them smaller on the drive and whole again when read. */
typedef struct {
    int64_t files;         /* files looked at */
    int64_t changed;       /* files compressed (or made whole again) */
    int64_t failed;        /* files that could not be changed (in use, read-only drive) */
    int64_t bytes;         /* the size of every file looked at */
    int64_t bytes_on_disk; /* the room they take on the drive afterwards */
} bd_compress_stats;

/* For a plugged-in drive. *on: BRODALF's folder there is compressed, so
 * new copies are too. *why: when the drive cannot be compressed, a plain
 * sentence saying why (NULL when it can); not to be freed. Not plugged in:
 * BD_ERR_NOT_FOUND. */
bd_status bd_media_compression(bd_catalog *cat, int64_t media_id, int *can, int *on, const char **why);

/* Turn compression on or off for BRODALF's folder on a plugged-in drive
 * and every file already there. Takes about as long as reading and
 * writing every copy on the drive; can be stopped (bd_catalog_cancel), and
 * what was done until then stays. Turning it off needs room for the files
 * to grow back to their full size. */
bd_status bd_media_set_compression(bd_catalog *cat, int64_t media_id, int on, bd_compress_stats *stats, bd_log_fn log,
                                   void *log_ctx);

/* ---- Testing a drive ---------------------------------------------------- */

/* Whether a drive holds what it says: some drives, mostly cheap USB sticks
 * and memory cards, say they are bigger than they are, and quietly lose
 * or overwrite what goes past their real size. A test is offered when a
 * drive is set up, never started by itself. It has two steps:
 * bd_drive_test_write fills the drive's free space, less what a backup
 * keeps free (the reserve_mb option), with test data; the person then
 * unplugs the drive and plugs it in again, so nothing comes from what the
 * PC or the drive kept in memory; bd_drive_test_read reads it all back and
 * compares. The test data is BRODALF's own files, test-00001.bin and on,
 * in BRODALF/<catalog id>-drive-test on the drive: never a copy of a
 * file. Once read back they are removed, and so is that folder. A drive
 * that fails holds less than it says: its copies stop counting
 * (bd_media_info.uncounted 4) and nothing is backed up to it, until it
 * passes a new test that covers as much as the one it failed. Only for a drive (not an extra place), whether or
 * not it is encrypted: the test data is not encrypted and needs no
 * passphrase. Both steps can be stopped (bd_catalog_cancel); the progress
 * phase is "test write" or "test read". */
#define BD_DRIVE_TEST_NONE 0
#define BD_DRIVE_TEST_WAITING 1 /* test data written, waits to be read back */
#define BD_DRIVE_TEST_PASSED 2
#define BD_DRIVE_TEST_FAILED 3

typedef struct {
    int64_t bytes_planned;  /* write: free space less what is kept free */
    int64_t bytes_written;
    int64_t files;          /* test files written, or read */
    int64_t bytes_read;     /* read: test data read back */
    int64_t bytes_good;     /* read: as written */
    int64_t bytes_bad;      /* read: wrong or missing */
    int64_t first_bad_at;   /* read: offset in the test data of the first wrong 512-byte block; -1 none */
    int full_early;         /* write: the drive was full before bytes_planned */
    int write_failed;       /* write: the drive refused the data: the test failed */
    int passed;             /* read: every byte came back as written */
    int64_t files_left;     /* test files that could not be removed afterwards */
    int64_t bytes_meant;    /* read: what the test meant to write; more than bytes_planned (what it wrote)
                               when it was cut short */
    int same_plug;          /* read: the drive was not unplugged since the test data was written, so what it
                               kept in its own memory may have answered */
    int plug_unknown;       /* read: the system does not tell whether it was unplugged since (same_plug 0) */
    int cut_short;          /* read: all that was written read back right, but the test was cut short (the
                               drive went away or was full before its time): not a pass, nothing is
                               recorded, an earlier result stays and the drive should be tested again */
    int64_t failed_covered; /* read, with cut_short: not cut short, but smaller than the test the drive failed,
                               which covered this much, so it still counts as failed; else 0 */
    int data_gone;          /* read: the test data is gone from the drive (its folder or every file), or
                               none was recorded as written: nothing was read back, the test is
                               forgotten (BD_ERR_NOT_FOUND) and the drive can be tested again */
} bd_drive_test_stats;

typedef struct {
    int state;              /* BD_DRIVE_TEST_: WAITING while test data waits, else the last test read back */
    int failed;             /* the last test read back failed; also while a new one waits */
    int64_t written_ms;     /* the test data waiting: when it was written; 0 none */
    int64_t bytes_written;  /* how much of it there is */
    int64_t free_bytes;     /* the drive's free space before it was written */
    int64_t bytes_meant;    /* how much the test was to write: more than bytes_written when it was cut short,
                               and then reading it back can fail the drive but not pass it */
    /* The last test read back (state PASSED or FAILED, or failed): */
    int64_t tested_ms;      /* 0 never */
    int64_t bytes_tested;   /* test data it wrote */
    int64_t bytes_good, bytes_bad;
    int64_t first_bad_at;   /* offset in the test data of the first wrong 512-byte block; -1 none */
    int write_failed;       /* the drive refused the data as it was written */
    int unreadable;         /* after it was plugged in again the test data could not be read at all
                               (bd_drive_test_unreadable) */
    int64_t files_on_drive; /* BRODALF's test files on the drive now; 0 when it is not plugged in */
    int64_t bytes_on_drive; /* and the room they take */
} bd_drive_test_info;

/* Step one, on a connected drive: write the test data. Test files left
 * from an earlier test are removed first. Stopped: what it wrote is
 * removed again, and the drive is as before the test. When the drive is
 * full before the planned amount, the files written are kept (full_early)
 * and the test goes on with them; when the drive refuses the data, the
 * test failed (write_failed) and the test data is removed.
 * BD_ERR_DRIVE_GONE if the drive goes during it: what is on it stays, to
 * be read back or removed. Then the drive waits to be read back
 * (BD_DRIVE_TEST_WAITING), and nothing is backed up to it until then.
 * What it meant to write is kept with it: a test cut short, by a full
 * drive or one that went, can fail the drive but not pass it.
 * The catalog is saved before the first test file is written and once
 * they all are, so a power cut never leaves a saved catalog that reads
 * this test's data with another test's seed. */
bd_status bd_drive_test_write(bd_catalog *cat, int64_t media_id, bd_drive_test_stats *stats, bd_log_fn log, void *log_ctx);
/* Before asking whether to test a connected drive: how much test data
 * bd_drive_test_write would write (*bytes). BD_ERR_INVALID, with the same
 * words as bd_drive_test_write, when the drive has no free space to test
 * beyond what is kept free on it; nothing is written or removed. */
bd_status bd_drive_test_room(bd_catalog *cat, int64_t media_id, int64_t *bytes);
/* Step two, on a drive whose test data waits, plugged in again: read it
 * back. The result is recorded and the catalog saved, then the test data
 * is removed (files_left: what could not be). Only test data that reads
 * back wrong or short fails the drive: when its folder, or every one of
 * its files, is gone from the drive (removed by hand, or a power cut
 * during the write), or none was recorded as written, there is nothing to
 * read back: BD_ERR_NOT_FOUND with data_gone set, the test is forgotten
 * (the drive is as before it, an earlier result stays) and the person can
 * test the drive again. The same when the test was cut short and what
 * there is reads back right (cut_short, BD_OK): the part never written may
 * hold the fault; and when the drive failed an earlier test that covered
 * more (failed_covered). Stopped, or the drive goes: nothing is recorded,
 * the test data stays, to be read back again. */
bd_status bd_drive_test_read(bd_catalog *cat, int64_t media_id, bd_drive_test_stats *stats, bd_log_fn log, void *log_ctx);
/* Remove the test data from a connected drive without reading it back
 * (only BRODALF's own test files and their folder): a test that waits is
 * forgotten, and the catalog saved, before any test file goes; when that
 * save fails, every test file stays. A test that passed or failed stays
 * recorded. *removed: how many files went. */
bd_status bd_drive_test_remove(bd_catalog *cat, int64_t media_id, int64_t *removed);
/* The drive whose test data waits could not be read at all after it was
 * plugged in again (it does not show up as a drive, or BRODALF cannot find
 * its ID on it), as happens with a drive that holds less than it says:
 * record that it failed. It need not be plugged in. */
bd_status bd_drive_test_unreadable(bd_catalog *cat, int64_t media_id);
/* The drive's last test; state BD_DRIVE_TEST_NONE if it was never tested. */
bd_status bd_drive_test_get(bd_catalog *cat, int64_t media_id, bd_drive_test_info *out);

/* ---- Backup and restore ---------------------------------------------- */

typedef struct {
    int64_t files_considered;
    int64_t files_copied;
    int64_t files_already_there;
    int64_t files_failed;
    int64_t bytes_copied;
    int64_t files_no_room;    /* did not fit: they wait for another drive */
    /* 1: nothing fitted because the drive's free space was no more than
     * what is kept free on it for the database's copies (reserve_mb), not
     * because the backup filled it. */
    int nothing_fits;
    int64_t bytes_no_room;
    int64_t copies_alongside; /* written under .versions because the usual place held an older version or a file BRODALF did not write */
    /* Copies a check found damaged, written again at their usual place; the
     * damaged file was moved aside, under .versions as <name>.damaged<ext>. */
    int64_t copies_repaired;
    int64_t files_rehashed;   /* changed since the scan: read again, recorded as a new version and copied */
    /* Of those, so many that it is what ransomware looks like (bd_mass_change), or as
     * many that look encrypted: 1, and then no more of them were copied. That change
     * waits for the user's word, as one found by a scan (bd_mass_change_accept), and
     * those copied before it was seen are part of it. files_held_back: not copied. */
    int mass_change;
    int64_t files_held_back;
    int64_t files_in_use;     /* another program had them open (counted in files_failed too) */
    int64_t files_online_only; /* cloud files not on this PC: not copied, so as not to download them */
    /* Of files_no_room, those too big for the drive's file system: never
     * read or written, planned out up front. too_big_why says why, in a
     * sentence the window can show (BD_WHY_FAT32); NULL when none was. */
    int64_t files_too_big;
    int64_t bytes_too_big;
    const char *too_big_why;
    /* Of files_no_room (and not too big for the file system), those bigger
     * than every backup drive you have (bd_biggest_drive): no drive can
     * take them, so they wait for a bigger drive, or for you to leave them
     * out. */
    int64_t files_bigger_than_drives;
    int64_t bytes_bigger_than_drives;
    /* Backup roots left out of this backup (bd_list_roots_left_out): their
     * folder could not be found, or the last scan held them back. The same
     * number for every drive of a bd_backup_many. */
    int64_t roots_left_out;
    /* Files of the roots backed up that no scan has read as they are now
     * (bd_files_unread): never read, or changed since; the same for every
     * drive (critique 0.23.0, U25; 0.26.0, 1). */
    int64_t files_unread;
    /* Folders the last scan could not list, and backup roots that never
     * finished a scan: what is in them is not known, so a backup takes none
     * of it; the same for every drive (critique 0.26.0, 1, 8). */
    int64_t folders_unread, roots_not_scanned;
    int64_t files_behind; /* left out: what is here is not their last version (bd_list_behind) */
    /* Files in folders set to be encrypted that were not copied because the
     * passphrase was not entered: they wait for it. Everything else was
     * backed up. */
    int64_t files_need_passphrase;
    /* The copy of the database put on the drive at the end of the backup,
     * also when it was stopped or another drive went: its revision (0 when
     * none was). catalog_copy_failed is 1 when it could not be written:
     * then no copy of the database on the drive knows what this backup
     * copied, a problem to show as a failed file is. */
    int64_t catalog_revision;
    int catalog_copy_failed;
    /* Of files_failed: files that changed while they were copied (their
     * copy did not match what was read), so their copies were not kept;
     * a scan and a backup copy them as they are then (critique 0.23.0,
     * U70). */
    int64_t files_changed_copying;
    /* Of files_failed, those whose contents are not what the last scan
     * read though their size and dates are: probably damaged on this PC's
     * disk. Not copied, and listed by bd_list_damaged (critique 0.26.0, 14). */
    int64_t files_damaged;
    /* With catalog_copy_failed: why, when it was the drive's: ENOSPC (no
     * room), EROFS (read-only), EACCES or EPERM (no permission); else 0.
     * The database on the PC is as it was (critique 0.23.0, U62). */
    int catalog_copy_errno;
    /* 1 with catalog_copy_failed when nothing was wrong with the drive: the
     * database on this PC could not be saved at the end of the backup, so
     * there was nothing to copy (catalog_copy_errno is 0); and why, in a
     * sentence that says what to do about it. */
    int database_not_saved;
    char not_saved_why[600];
    /* The drive took no file and no copy of the database: it is read-only
     * or gives no permission to write (EROFS, EACCES, EPERM); 0 else (U160). */
    int drive_read_only;
    /* Good copies on the drive, of this backup and earlier ones, whose full
     * path there is over BD_LONG_PATH characters (bd_media_long_paths). */
    int64_t long_paths;
    /* 1 when the copy of the database went on the drive (catalog_revision)
     * but the list of newest copies beside it could not be written: the
     * newest list there is an older one, which misses this backup, until
     * the next backup writes one. A problem to show as a failed file is. */
    int newest_list_failed;
    /* 1 with catalog_copy_failed when the database on the PC is damaged
     * inside (bd_catalog_check_sound), which is why it was not copied: the
     * fix is to recover it from a drive, not to back up again. */
    int catalog_damaged;
    /* Empty folders of the backup roots this backup made on the drive: a
     * copy makes the folders above it, but a folder with nothing in it
     * needs its own. Made only, never removed; not on a drive that hides
     * names (a restore makes them from the database) or an extra place
     * (it holds starred files only). */
    int64_t folders_made;
    /* Of files_copied, files Windows encrypts (EFS) whose copy here is not
     * encrypted: on a drive that is not encrypted, outside folders set to
     * be encrypted (bd_encrypt_path_set). Anyone who has the drive can read
     * them. */
    int64_t files_efs_plain;
    /* To an extra place with a size limit: starred files not copied there
     * because they would go past the limit you set (not in files_no_room:
     * the place is not full, and nothing is wrong), and that limit. */
    int64_t files_over_limit;
    int64_t bytes_over_limit;
    int64_t limit_bytes;
    /* To an extra place: stars that match nothing now (bd_list_stars_lost),
     * each named in the log; their files go to no extra place (U164). */
    int64_t stars_lost;
    /* What became of the drive during the backup: BD_DRIVE_THERE, or why
     * nothing more was copied to it. With several drives the backup went on
     * to the others. */
    bd_drive_now went;
} bd_backup_stats;

/* The size of the biggest backup drive that counts (not lost or broken,
 * not an extra place), or -1 when there is none or one of them has never
 * said how big it is. */
int64_t bd_biggest_drive(bd_catalog *cat);

/* Why files of 4 GiB or more do not fit on a FAT32 drive (the file system
 * holds files up to 4 GiB less one byte; Windows' "FAT" for FAT12 and FAT16
 * too). Sealed copies count with their few extra bytes. */
#define BD_WHY_FAT32 "this drive is FAT32 and can't hold files of 4 GB or more; reformat it as exFAT or NTFS"

/* Copy the current version of every file that has no good copy on this
 * drive. The drive must be connected and not marked lost or broken.
 * source_id 0 means every backup root (the app always backs up all of
 * them: a catalog is one set of files to keep N copies of).
 *
 * Nothing on the drive is overwritten, moved or deleted. A file goes to
 * <root name>/<path>; when something else is already there (an older
 * version, a damaged copy, a file BRODALF did not write) the copy goes
 * alongside it under .versions instead. A file BRODALF did not write that
 * is exactly this version is recorded as its copy. A file that changed
 * since the last scan is read again and backed up as it is now, as a new
 * version; when many did (mass_change), no more of those are copied, only what is as
 * the scan found it. Files that would eat into the reserve (the reserve_mb option,
 * kept for the catalog's copies) wait for another drive and are counted in
 * files_no_room; smaller files after them are still copied. So are files
 * too big for the drive's file system (FAT32: 4 GiB or more), which are
 * not read at all and are counted in files_too_big as well. At the end the
 * catalog is saved and its newest revision added to the drive (see
 * bd_catalog_copy_to_media). */
bd_status bd_backup(bd_catalog *cat, int64_t media_id, int64_t source_id,
                    bd_backup_stats *stats, bd_log_fn log, void *log_ctx);

/* Back up to several connected drives (at most 16) in one pass: each file
 * is read from its folder once and written to every drive that needs it at
 * the same time. Everything else is as bd_backup, drive by drive: stats
 * gets one entry per drive, in the order of media_ids. A drive that fails
 * to write a file does not stop the others. This reads the backup roots
 * once instead of once per drive, but writes to the drives at once, which
 * loads the PC (its USB bus, memory and processor) more while it runs, and
 * runs at the pace of the slowest drive. The app does this only when the
 * "parallel_copies" option is on; otherwise it backs up one drive after
 * another. */
bd_status bd_backup_many(bd_catalog *cat, const int64_t *media_ids, int n, int64_t source_id,
                         bd_backup_stats *stats, bd_log_fn log, void *log_ctx);

/* What a backup to this drive would do, without doing any of it: shown
 * all the time beside the Backup button. Reads only the catalog, and the
 * drive's free space when it is plugged in. */
typedef struct {
    int64_t files_to_copy;     /* no good copy of the file as it is now on this drive */
    int64_t bytes_to_copy;
    int64_t files_new;         /* of those, none of its versions is on the drive */
    int64_t files_changed;     /* of those, an older version is: the new one goes alongside it */
    int64_t files_again;       /* of those, this version's copy there was found missing or damaged: written again
                                * at its place (a damaged one is moved aside first); not counted in files_new or files_changed */
    int64_t files_to_encrypt;  /* of those, its contents now are there in a copy that is not encrypted, as it is now to be:
                                * an encrypted one goes beside it; not counted in the three above */
    int64_t free_bytes;        /* now when plugged in, else as last seen; -1 unknown */
    int free_is_current;       /* read just now */
    int64_t reserve_bytes;     /* kept free on every drive for the catalog's copies */
    int64_t bytes_short;       /* about how much would not fit, too big files included; 0: it all fits (or the space is unknown and none is too big) */
    /* 1: the free space is no more than reserve_bytes, so nothing fits on
     * the drive at all (a drive smaller than what is kept free on it). */
    int nothing_fits;
    /* 1: there is room past reserve_bytes (room_bytes), but less than any
     * file to copy takes there, so a backup copies nothing either; treat it
     * as nothing_fits, with its own words (critique 0.23.0, U07). */
    int no_file_fits;
    int64_t room_bytes;
    /* Of reserve_bytes, the reserve_mb setting; the rest is room for
     * BRODALF's own files there (critique 0.23.0, U50). */
    int64_t reserve_setting;
    /* The files that will not fit, and their full size, as the backup
     * counts what did not fit (bd_backup_fit; critique 0.23.0, U61). */
    int64_t files_wont_fit;
    int64_t bytes_wont_fit;
    /* Non-NULL: a backup to it is refused, and why ("failed the drive
     * test: ..."), so nothing on it is copied whatever the counts say
     * (critique 0.23.0, U114). */
    const char *refused_why;
    int refused_lost;          /* of those, it is marked lost or broken */
    int64_t last_scan_ms;      /* the oldest of the roots' last scans: a backup copies what that found */
    /* Of those roots, how many never finished a scan (last_scan_ms is then
     * 0), and the oldest scan of the others; 0 when all of them are
     * (critique 0.26.0, 8). */
    int64_t roots_not_scanned, scanned_ms;
    /* Files whose good copy is on this drive, and of those how many have
     * changed contents (checksum) since or are gone from their folder.
     * A changed file counts only while its contents now have no good copy
     * on any drive: one a backup to another drive took in since is not
     * counted, so a drive kept away from home does not trip it for edits
     * already backed up at home.
     * A large share at once is what ransomware encrypting the folders
     * looks like, in place or to new names with the originals deleted:
     * show the list (bd_list_changed_on_media) before backing that up. A
     * deleted file counts when a scan found it gone since the last backup
     * to the drive that went through (a refused or stopped one did not) and
     * the user has not accepted a change (bd_mass_change_accept) or
     * acknowledged it (bd_deleted_ack) since; one moved, or left out by a
     * skip rule, does not count (critique 0.26.0, 10, 11). */
    int64_t files_held;
    int64_t held_changed;
    int64_t held_deleted;      /* of held_changed, those gone from their folder (the rest changed contents) */
    int mass_change;           /* held_changed is a quarter or more of files_held (at least 50 files) */
    /* Files that a backup met as they changed, before a drive had them as they were,
     * count in both. The drive holds fewer than 50 files (a new one, say), so files_held
     * and the rest are worked out over every drive: files with a good copy
     * on any drive. bd_list_changed_on_media with media_id 0 lists them. */
    int held_everywhere;
    /* Of files_to_copy, those whose contents were found in a mass change
     * the user has not accepted yet (bd_mass_change_hold): then
     * mass_change is set for this drive too, even one that holds none of
     * the files changed, which would take them in as new files. */
    int64_t held_waiting;
    /* Of files_to_copy, those too big for the drive's file system (FAT32:
     * 4 GiB or more): they will not fit and are in bytes_short. The file
     * system is read now when the drive is plugged in, else as last seen.
     * too_big_why says why, in a sentence the window can show
     * (BD_WHY_FAT32); NULL when none is too big. */
    int64_t files_too_big;
    int64_t bytes_too_big;
    const char *too_big_why;
    /* Backup roots this backup leaves out (bd_list_roots_left_out); their
     * files are not in files_to_copy, and last_scan_ms leaves them out. */
    int64_t roots_left_out;
    /* Of files_to_copy, those that need the passphrase and it is not
     * entered: every file for an encrypted drive, else those in folders set
     * to be encrypted. A backup to a plain drive copies the others and
     * leaves these waiting (files_need_passphrase); one to an encrypted
     * drive asks for the passphrase first. */
    int64_t files_need_passphrase;
    /* An extra place with a size limit (bd_place_add): of files_to_copy,
     * the starred files that would go past the limit, BRODALF's own files
     * there counted (bd_place_status); they are not copied there. 0 for a
     * drive. */
    int64_t files_over_limit;
    int64_t bytes_over_limit;
    int64_t limit_bytes;
    /* Of free_bytes, the room BRODALF's own half-written files take there
     * (copies that stopped: an unplug, a kill), which a backup short of
     * room removes first, so it counts as free (fix check 0.24.0, U08).
     * Counted only when the drive is short of room. */
    int64_t leftover_bytes;
    /* Of bytes_to_copy, the empty space in files with holes (sparse files)
     * that their copies here leave out, as this drive keeps holes: it
     * takes no room there (critique 0.25.0, 32). */
    int64_t holes_bytes;
} bd_backup_preview_info;

bd_status bd_backup_preview(bd_catalog *cat, int64_t media_id, int64_t source_id, bd_backup_preview_info *out);

/* For choosing which drive to back up to, from what bd_backup_preview
 * found for it (every backup root, pv): of the files a backup to it would
 * copy, about how many fit in its room past the space kept free, taken in
 * the order a backup copies them (one that does not fit waits, and smaller
 * ones after it still go); and of them, the files short of the copies you
 * want (bd_target) to which a copy there adds one that counts: the drive
 * counts, and none of the file's copies that count is on its disk. With
 * the free space unknown, only files too big for its file system are taken
 * not to fit. Reads only. */
typedef struct {
    int64_t files_fit;
    int64_t bytes_fit;
    int64_t files_short;     /* of files_to_copy, short of the goal, and a copy there counts */
    int64_t files_short_fit; /* of those, the ones that fit */
    int64_t holes_short;     /* of files_short_fit, bytes of empty space in files with holes, which take no room there */
} bd_backup_fit_info;
bd_status bd_backup_fit(bd_catalog *cat, int64_t media_id, const bd_backup_preview_info *pv, bd_backup_fit_info *out);

/* Which of the files a backup to the drive copies will not be copied:
 * fn gets the node id of each that does not fit (over 1: past an extra
 * place's limit, 0: no room, or too big for its file system), as
 * bd_backup_fit and bd_place_status_get count them, so `pending` can
 * mark them (critique 0.23.0, U61). fn returning non-zero stops it. */
typedef int (*bd_wont_fit_fn)(void *ctx, int64_t node_id, int over);
bd_status bd_backup_wont_fit(bd_catalog *cat, int64_t media_id, const bd_backup_preview_info *pv, bd_wont_fit_fn fn, void *ctx);

/* The mass-change check of bd_backup_preview over every drive at once: of
 * the files the drives hold, how many changed or are gone since, and of
 * those (held_deleted) how many are gone from their folder (*mass: a quarter
 * or more, of at least 50). A scan runs it to warn before any
 * backup. */
bd_status bd_mass_change(bd_catalog *cat, int64_t *files_held, int64_t *held_changed, int64_t *held_deleted, int *mass);
/* The mass-change check counts each backup root on its own as well as all
 * of them together, so a change to most of one root is seen however many
 * files the others hold.
 * A mass change, once found, is remembered until the user accepts it: when
 * the check over every drive finds one, bd_mass_change_hold marks the new
 * contents of the changed files (of every root, or of the roots where the
 * change is large), and every backup that would copy them, to any drive or
 * extra place, has mass_change set (held_waiting) until
 * bd_mass_change_accept. A scan calls bd_mass_change_hold itself; a
 * window or command that refuses a backup for a mass change calls it too.
 * Nothing is marked when there is no mass change. */
bd_status bd_mass_change_hold(bd_catalog *cat);
/* The same, and when the change is large on one drive only (over the
 * files that drive holds, or one root of them), the changed contents that
 * drive counted are marked too: the other drives may take them in this
 * time, and the change still stops the drive it tripped for, and is still
 * listed (changed) and undone (restore --changed), until it is accepted
 * (critique 0.25.0, 7). For a backup refused for that drive. */
bd_status bd_mass_change_hold_drive(bd_catalog *cat, int64_t media_id);
/* The user expected the change: back it up (clears every mark, and the
 * deletions found so far count for no drive any more). */
bd_status bd_mass_change_accept(bd_catalog *cat);

/* Backup roots a backup leaves out, and why. A backup copies only what a
 * scan found in a root's own folder: a root whose folder cannot be found
 * now, or that the last scan held back because most of the files it knows
 * there were not (another folder with the same name, say), is left out of
 * the backup, its preview and the Next backup list until a scan finds it
 * again. Nothing of it is marked deleted and nothing is read from the
 * folder at its path. A hold is remembered in the catalog (it outlasts the
 * session); a folder not found is looked for again each time. */
typedef enum {
    BD_ROOT_NOT_FOUND = 1, /* its folder cannot be found */
    BD_ROOT_WAITING,       /* set to wait for its disk (bd_source_wait_for_disk), which is not plugged in */
    BD_ROOT_HELD,          /* the last scan found most of its files gone from the folder there: left as it was */
    BD_ROOT_NOT_SCANNED,   /* it could not be found at the last scan and is there now: scan it first */
    BD_ROOT_OTHER_DISK,    /* another disk is at its path than the one it was on, and may hold an older copy of it
                            * (bd_scan_stats.roots_other_disk) */
    BD_ROOT_SKIP_AWAY      /* pointed with root-move at a folder where its files are not as they were, so lines of its
                            * skip list cannot follow them: held until it is pointed at them or the list is changed */
} bd_root_out_why;
typedef struct {
    int64_t source_id;
    const char *name;
    const char *path;
    bd_root_out_why why;
    int64_t files_gone; /* BD_ROOT_HELD: how many of its files the scan did not find there, */
    int64_t files_new;  /* and how many files it found there that the catalog does not know (bd_root_replaced) */
    int64_t lines_away; /* BD_ROOT_SKIP_AWAY: how many lines of its skip list cannot follow its files */
} bd_root_left_out;
/* A held root whose files are gone with about as many unknown ones in their
 * place: 1. Ransomware that encrypts files under new names looks so (and so
 * does another folder with the same name that holds files): said as that
 * first, with restoring it as the way on. A mass change (bd_mass_change)
 * counts none of such a root's files, nor does a restore of only the changed
 * ones: whoever shows either names these roots too. */
int bd_root_replaced(int64_t files_gone, int64_t files_new);
typedef int (*bd_root_left_out_fn)(void *ctx, const bd_root_left_out *root);
/* source_id 0: every root still backed up. fn may be NULL; *count (may be
 * NULL) gets how many are left out. fn returning non-zero stops the list. */
bd_status bd_list_roots_left_out(bd_catalog *cat, int64_t source_id, bd_root_left_out_fn fn, void *ctx, int64_t *count);
/* Why, in a few English words ("its folder cannot be found"). */
const char *bd_root_out_text(bd_root_out_why why);

/* Why the scan did not read a new or changed file (critique 0.26.0, 1, 25). */
typedef enum {
    BD_UNREAD_NOT_YET = 1, /* the scan was stopped before it came to it: the next one reads it */
    BD_UNREAD_FAILED,      /* no permission, or the disk could not read it */
    BD_UNREAD_IN_USE,      /* another program had it open */
    BD_UNREAD_CLOUD,       /* a cloud file not on this PC */
    /* Read, but behind (bd_list_behind): what is backed up is newer than
     * what is on this PC. Not in bd_files_unread. */
    BD_UNREAD_OLDER,       /* the file here is an older version */
    BD_UNREAD_MISSING      /* no file is here */
} bd_unread_why;

/* ---- Files not brought up to date yet ------------------------------------
 *
 * After a database was recovered (bd_behind_begin), or a backup root was
 * pointed at another folder, the next scan takes a file that is an older
 * version of what was backed up last, or is not there, as not restored yet:
 * not as changed or deleted. So are the files that a restore into the backup
 * root itself was asked for and has not brought back. The database goes on saying what was backed up
 * last, a restore gives that, no backup copies the older one, and
 * bd_unseen counts them until the files are brought up to date, by
 * bd_catch_up or by hand, or are said to be right as they are. */
typedef struct {
    int64_t older, missing;
    int64_t ready;        /* of both, those that a drive plugged in brings: their last version, or where no drive has
                             that, the last one that a drive has (older_ready) */
    int64_t ready_bytes;
    int64_t need_passphrase; /* of those ready, the ones only on encrypted copies, while the passphrase was not given */
    int64_t older_ready;
    int64_t lost;         /* of older, those that no drive has in a later version: the next scan takes them as they are */
    int64_t no_copy;      /* of missing, those that no drive has in any version: they wait until the person says that they
                             are gone (bd_behind_keep), or puts them there */
    int64_t only_older;   /* of both, those whose last version no drive has, but an older one */
    int64_t unlisted;     /* of both, those whose last version no drive is known to have, and one not gone through yet may
                             (bd_unlisted_drives): in neither lost nor no_copy */
    /* bd_list_parted: they stand as they are here, and backups take them. */
    int64_t both, both_ready; /* changed here and elsewhere; those whose other version is on a drive plugged in now */
    int64_t both_need_passphrase; /* of those ready, as need_passphrase */
    int64_t renamed, deleted;
    /* Of all these, those that a change of many files at once left so elsewhere, as ransomware does (bd_mass_past, or one
     * that waits for the person's word): what is here is as it was before that, or older, and bd_catch_up leaves it. */
    int64_t change_older, change_missing, change_ready; /* of older, missing, ready */
    int64_t change_both, change_deleted;
    int64_t change_files;     /* how many files that change rewrote or took away, in all */
    int64_t change_ms;        /* when the scan began that first found any; 0 there is no such change */
    int64_t change_unsure;    /* of change_older and change_missing, those of which it cannot be told whether that change hit them */
    int change_few;           /* it is only a few files that look encrypted (bd_few_turned) */
} bd_behind;
typedef enum {
    BD_LAST_THERE = 0, /* a drive has the file's last version */
    BD_LAST_OLDER,     /* none has that, but an older one: what is brought */
    BD_LAST_NEVER,     /* none has any version of it, or a later one than is here: it was never backed up */
    BD_LAST_LOST       /* ... any more: there were copies */
} bd_behind_last;
typedef struct {
    int64_t node_id, source_id;
    const char *source_name, *rel_path;
    bd_unread_why why;    /* BD_UNREAD_OLDER or BD_UNREAD_MISSING */
    bd_behind_last last;
    int may_be_there;     /* not known to be on a drive, and one not gone through yet may have the last version */
    int64_t size, mtime_ns; /* of the version that is brought */
    int version_no;
    int ready;            /* a drive plugged in has it */
    int in_change;        /* 1: what would be brought came with a change of many files at once (bd_behind.change_*); 2: whether it did
                             cannot be told: it is brought */
    const char *drives;   /* the drives that have it, "a, b" */
} bd_behind_info;
typedef int (*bd_behind_fn)(void *ctx, const bd_behind_info *f);

/* A recovery does this before the new database gets its name. */
bd_status bd_behind_begin(bd_catalog *cat);
/* Whether it is not known how the files of the root (0: of any root still
 * backed up) stand on this PC; the functions below say nothing of them then:
 * BD_UNKNOWN_SCAN no scan went through the whole folder since the database was
 * recovered or the root pointed at another folder: a scan tells;
 * BD_UNKNOWN_AWAY its folder is not there. Of several roots, either or both. */
enum { BD_UNKNOWN_SCAN = 1, BD_UNKNOWN_AWAY = 2 };
int bd_behind_unknown(bd_catalog *cat, int64_t source_id);
/* source_id 0: every root still backed up. fn returning non-zero stops. Those
 * whose last version no drive has come first. */
bd_status bd_behind_get(bd_catalog *cat, int64_t source_id, bd_behind *out);
bd_status bd_list_behind(bd_catalog *cat, int64_t source_id, bd_behind_fn fn, void *ctx);

/* Files that are here as the person has them, and were otherwise on the PC
 * the database, or another copy of it that was taken in (bd_take_in), comes
 * from. */
typedef enum {
    BD_PARTED_BOTH = 1,   /* changed here, and there: another version than the one here is on the drives, never seen on this PC */
    BD_PARTED_RENAMED,    /* renamed or moved there: here it has its earlier name */
    BD_PARTED_GONE        /* deleted there: here it still is */
} bd_parted_kind;
typedef struct {
    int64_t node_id, source_id;
    const char *source_name, *rel_path;
    int not_here;            /* BOTH: deleted here meanwhile */
    bd_parted_kind kind;
    const char *other_name;  /* RENAMED: its name there, in the same root; "" else */
    /* BOTH: the version from there (bd_restore_version), and the one here. */
    int64_t version_id, mtime_ns, size;
    int version_no, version_here;
    int ready;
    int in_change;           /* BOTH, GONE: that change alone made it so there */
    const char *drives;
} bd_parted_info;
typedef int (*bd_parted_fn)(void *ctx, const bd_parted_info *f);
bd_status bd_list_parted(bd_catalog *cat, int64_t source_id, bd_parted_fn fn, void *ctx);

typedef struct {
    int64_t files_done;    /* they are as they were backed up last now */
    int64_t files_older;   /* no drive has their last version: they are here as the last one that a drive has (the log names each) */
    int64_t files_kept;    /* of them, those whose older version stays beside as "<name>.brodalf-older": no drive holds
                              it, or it could not be removed (the log says which) */
    int64_t files_offline; /* on drives not plugged in */
    int64_t files_need_passphrase; /* only on encrypted copies, and the passphrase was not given: left as they were */
    int64_t files_failed;  /* left as they were; the log says why */
    int64_t files_renamed; /* they had an earlier name (BD_PARTED_RENAMED), and have their last one now */
    int64_t files_in_change; /* left as they are here: what the drives have of them last came with a change of many files */
    int64_t files_unsure;    /* BD_CHANGE_UNDO: taken as before it too, though it cannot be told whether it hit them (the log names each) */
} bd_catch_up_stats;
/* Brings them up to date from the drives plugged in, each in its folder.
 * The older file is taken away only when it still is what the scan read, a
 * drive holds a good copy of it, and the newer one is in its place. Scan
 * afterwards. */
bd_status bd_catch_up(bd_catalog *cat, int64_t source_id, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx);
/* What becomes of the files that a change of many files at once left as they are
 * on the drives (bd_behind.change_*). BD_CHANGE_LEAVE, as bd_catch_up: nothing,
 * and they go on waiting. BD_CHANGE_UNDO: the database takes each as it was
 * before that change (what came with it as deleted, what went with it as there
 * again), so that good files here stay, older ones become that, and a restore,
 * a scan and a backup go by it; the drives keep all. BD_CHANGE_TAKE, only when
 * the person says that they made the change: they are brought as it left them. */
typedef enum { BD_CHANGE_LEAVE = 0, BD_CHANGE_UNDO, BD_CHANGE_TAKE } bd_change_way;
bd_status bd_catch_up_ex(bd_catalog *cat, int64_t source_id, bd_change_way change, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx);
/* Beside each file changed in both (BD_PARTED_BOTH) the version from there,
 * from the drives plugged in, as "<name> (restored <day>).<ext>"; at its own
 * name when nothing is there. Then it is not listed any more. stats:
 * files_done, files_offline, files_need_passphrase, files_failed. */
bd_status bd_behind_beside(bd_catalog *cat, int64_t source_id, bd_catch_up_stats *stats, bd_log_fn log, void *log_ctx);
/* They are right as they are here: the next scan takes them as changed and
 * deleted since the last backup, and nothing is listed by bd_list_parted. For
 * all roots (0), what bd_recover_lacks says is dealt with too. */
bd_status bd_behind_keep(bd_catalog *cat, int64_t source_id);

/* The files a backup would copy, one by one, for the Next backup tab.
 * media_id > 0: what the next backup to that drive copies. media_id 0:
 * every live file that does not yet have the copies you want. For each:
 * how many good copies of the file as it is now count toward the target
 * (set k has the file when copies >= k). At most limit rows (0: 5000), by
 * root and path; *total (may be NULL) gets how many there are in all. */
typedef struct {
    int64_t node_id;
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    int64_t size;
    int64_t mtime_ns;
    int copies;              /* good copies of the file as it is now that count */
    int places;              /* different places they are in */
    int backed_up;           /* copies and places meet the target */
    int is_new;              /* no version of it is on that drive yet (media_id > 0) */
    int starred;
    int encrypt;             /* in a folder set to be encrypted */
    int too_big;             /* media_id > 0: too big for that drive's file system, so it will not fit (BD_WHY_FAT32) */
    /* bd_files_unread only: why no scan has read it as it is now, whether it
     * was backed up before it changed (or may have: only its change time
     * moved), and since when (0: not known). */
    bd_unread_why unread;
    int changed_unread;
    int64_t unread_ms;
} bd_pending_info;
typedef int (*bd_pending_fn)(void *ctx, const bd_pending_info *info);
bd_status bd_list_pending(bd_catalog *cat, int64_t media_id, int limit, bd_pending_fn fn, void *ctx, int64_t *total);
/* Files of the roots backed up that no scan has read as they are now, with
 * why: found and never read, so never backed up (critique 0.23.0, U25), or
 * changed since they were backed up and not read then (in use, no
 * permission; critique 0.26.0, 1). No copy counts as such a file until a
 * scan reads it. Lists them to fn (size as the scan found it, 0 not known;
 * copies 0) when given; -1 on a database error. */
int64_t bd_files_unread(bd_catalog *cat, bd_pending_fn fn, void *ctx);
int64_t bd_files_unread_root(bd_catalog *cat, int64_t source_id, bd_pending_fn fn, void *ctx); /* 0: every root */

/* Folders the last scan could not list: what is new or changed in them is
 * not known. rel_path "" is the root itself. -1 on a database error. */
typedef struct {
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    int64_t since_ms;
} bd_folder_unread;
typedef int (*bd_folder_unread_fn)(void *ctx, const bd_folder_unread *folder);
int64_t bd_folders_unread(bd_catalog *cat, int64_t source_id, bd_folder_unread_fn fn, void *ctx);

/* What the database does not know of the folders now, counted: for every
 * view that says how much is backed up (critique 0.26.0, 1, 7, 8, 25).
 * source_id 0: every root. */
typedef struct {
    int64_t files_not_yet;     /* BD_UNREAD_NOT_YET */
    int64_t files_unreadable;  /* BD_UNREAD_FAILED and BD_UNREAD_IN_USE */
    int64_t files_cloud;       /* BD_UNREAD_CLOUD */
    int64_t files_older_here;  /* BD_UNREAD_OLDER */
    int64_t files_missing_here; /* BD_UNREAD_MISSING */
    int64_t folders;           /* bd_folders_unread */
    int64_t roots_not_scanned; /* never finished a scan */
    int64_t roots_not_found;   /* BD_ROOT_NOT_FOUND */
    int64_t roots_held;        /* BD_ROOT_HELD, BD_ROOT_SKIP_AWAY and BD_ROOT_OTHER_DISK */
    int64_t roots_to_scan;     /* BD_ROOT_NOT_SCANNED: not found at the last scan, there now */
} bd_unseen;
bd_status bd_unseen_get(bd_catalog *cat, int64_t source_id, bd_unseen *out);

/* The files counted in held_changed: the drive holds an older version
 * than the file's contents now and no drive holds those yet, or the file is gone from its folder and
 * counts (bd_backup_preview_info.held_changed) (deleted set; version_now and size_now are then
 * its last version, and changed_ms when a scan found it gone). */
typedef struct {
    int64_t node_id;
    const char *source_name;
    const char *rel_path;
    int64_t version_on_drive;
    int64_t version_now;
    int64_t size_on_drive;
    int64_t size_now;
    int64_t changed_ms;        /* when the scan first saw the new contents; deleted: gone_ms */
    int deleted;               /* gone from its folder (see above) */
    int64_t version_id_on_drive; /* the version the drive holds, to restore it (bd_restore_version) */
    int64_t gone_ms;           /* deleted: when a scan found it gone, 0 if not known (critique 0.25.0, 59) */
    int gone_before;           /* deleted before the change, and backups went through since (bd_list_gone_before) */
    int turned;                /* BD_CHANGE_KEPT, BD_CHANGE_UNSURE: it looks encrypted, and an earlier version does not: too few to speak of a change */
    int held;                  /* BD_CHANGE_NEVER: 1 a drive has an older version of it, from before the change; -1 only a drive marked
                                  lost has it as it was; 0 it was never backed up */
} bd_changed_info;
typedef int (*bd_changed_fn)(void *ctx, const bd_changed_info *info);
/* When the first scan began that saw one of the files counted in
 * held_changed changed or gone (media_id 0: over every drive), 0 when
 * there is none: a restore to that time (bd_restore_opts.before_ms) brings
 * them back as they were before the change, however many scans it took
 * (critique 0.26.0, 12). */
int64_t bd_mass_change_since(bd_catalog *cat, int64_t media_id);
bd_status bd_list_changed_on_media(bd_catalog *cat, int64_t media_id, bd_changed_fn fn, void *ctx); /* media_id 0: every drive */
/* 1 when many files changed at once and that list is empty: a backup met them as they
 * changed (stats.mass_change), and no drive has any of them as it was. */
int bd_mass_change_met(bd_catalog *cat);
/* While a mass change is found, or waits for the user's word: the files
 * whose contents now came from an earlier, smaller burst of it (a scan in
 * the week before that rewrote many files at once, too few to warn about)
 * and were backed up as they are now, so bd_list_changed_on_media does not
 * list them. A restore of the changed files (bd_restore_opts.changed_only)
 * brings them back as they were before the burst: version_on_drive and
 * size_on_drive are that version, changed_ms when the burst was found.
 * fn may be NULL; *count (may be NULL) gets how many (critique 0.25.0, 6). */
bd_status bd_list_earlier_burst(bd_catalog *cat, bd_changed_fn fn, void *ctx, int64_t *count);
/* A change of many files at once that the user had backed up
 * (bd_mass_change_accept): the drives hold the files as they were before it
 * too, and a restore with bd_restore_opts.before_ms brings them back. */
typedef struct {
    int64_t before_ms;     /* the date to restore to: before the change, or before earlier_ms */
    int64_t changed_ms;    /* when the scan began that first found it */
    int64_t files;         /* how many files it changed or deleted ... */
    int64_t files_deleted; /* ... and of those, deleted */
    int64_t earlier_ms;    /* a scan in the week before had found fewer files changed at once, as when
                              ransomware begins: when the first such began; 0 none did */
    int64_t files_earlier; /* how many those scans found rewritten, or gone with others in their place */
    int64_t files_back;    /* how many files changed_only with before_ms brings back, of source_id and rel_prefix */
    int64_t files_its;     /* how many of files_back this one hit itself, not only one after it */
    int64_t files_back_others; /* how many of files_back this one did not hit: a change after it did, which is undone with it */
    int64_t files_readable; /* of files, how many it did not leave like noise, or of which that cannot be told: found by the
                              scan that raised the alarm, or with many others at once. They are undone with it, and named */
    int64_t files_later;   /* and how many it leaves out, as they are the person's own: changed since then too, but found by
                              other scans, in which nothing looked encrypted, and still what they were by their contents (BD_CHANGE_OWN) */
    int64_t files_gone;    /* there when it began, gone since, and not with it as far as can be told: the drives hold them, and
                              they are not in it. Who deleted them nothing shows (BD_CHANGE_GONE) */
    int64_t files_came;    /* how many files without a known type came with it and are among those there now, of source_id: what a
                              restore of what is there now brings too, beside the files they took the place of */
    int unasked;           /* no scan raised an alarm for it, so nobody was ever asked: 10 files or more in a week that look
                              encrypted since, too few each time; or fewer (few) */
    int brought;           /* it came with a copy of the database, by a recovery or a take-in */
    int64_t files_unsure;  /* how many files there now came or changed around it and always looked like noise, or like nothing
                              known (an encrypted vault), or can still be read: whether it hit them cannot be told (BD_CHANGE_UNSURE) */
    int64_t files_kept;    /* ... of those, how many it gives in their newest version (BD_CHANGE_KEPT) */
    /* Of files and files_earlier: how many the drives hold just as they were before; and of the others (BD_CHANGE_NEVER)
     * how many they hold in an older version alone, how many only drives marked lost do, and how many were never backed up.
     * Where files_back is 0 there is nothing to undo. */
    int64_t files_held, files_held_older, files_lost, files_never;
    int64_t files_turned;  /* how many files there now it left looking encrypted (BD_CHANGE_TURNED), what came with it too */
    int few;               /* bd_few_turned */
    int by_program;        /* its files got an ending that a program of the person's gives (gpg, 7z, age): their own
                              doing, most likely */
    int64_t answered_ms;   /* when somebody last said that it was theirs; 0: nobody did, or it is not known */
    int yours;             /* somebody did, and nothing in it looks encrypted, or less than a third of it (files_turned; three
                              or more of those are a change of their own, answered too): only its own date undoes it */
    int by_scans;          /* it did not encrypt: which files are of it is not known, so all that its scans found are taken for that,
                              and all that the smaller ones before did, which may have been the person's work */
} bd_mass_past;
/* Those there were, newest first, at most cap; *n: how many. Those within a
 * week of one another are one. Only those of which files that source_id (0:
 * any) and rel_prefix ("" or NULL: all of it) had then can still be brought
 * back: not one that was undone since. */
bd_status bd_list_mass_past(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_mass_past *out, int cap, int *n);
/* The same of the one that waits for the person's word, which a restore undoes unless a date
 * after it is asked for: *n is 1 or 0. */
bd_status bd_mass_past_waits(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_mass_past *out, int *n);
/* The person says that they made those there were: bd_mass_past.unasked and
 * brought are 0 from then on. The way back stays. */
bd_status bd_mass_past_mine(bd_catalog *cat);
/* Of no change of many files: files that are there now and look encrypted, though an
 * earlier version of each does not, three or more. No warning is raised for them: the
 * person may have encrypted them. At most cap, newest first (few set, before_ms the
 * date before the first file); *n: how many. Those that one hand did within a week of one
 * another are one, or within five weeks while no scan found that it was over; files that
 * got an ending which a program gives (gpg, 7z) are never one with others. */
bd_status bd_few_turned(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_mass_past *out, int cap, int *n);
/* Of the files gone from their folders that the drives still hold, of source_id and rel_prefix: how many went as new
 * ones came in their place that look encrypted (<name>.<an ending of its own>, or under other names), which nobody
 * said was theirs: not to be called deleted by the person. But not those that a restore as before the
 * change of since_ms brings back (0: none). */
bd_status bd_gone_with_change(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t since_ms, int64_t *files);
/* The before_ms of the change that a restore undoes where it is not said which
 * (bd_restore_opts.before_change): the one that waits, else the newest that encrypted
 * (files too few for a change too), but not one that is likely the person's own
 * (by_program), or that they said was theirs (yours): only its own date undoes that. Else the newest there is. 0: none, -1
 * that fails. */
int64_t bd_change_since(bd_catalog *cat);
/* 1 when undoing the change of since_ms undoes the one of before_ms too (both
 * bd_mass_past.before_ms), 0 when it leaves that as it is, or -1. */
int bd_change_undoes(bd_catalog *cat, int64_t since_ms, int64_t before_ms);
/* The files of source_id and rel_prefix (0, "" or NULL: all) that a change of many
 * at once left so (HIT: they are encrypted, or went, or all that it changed where it
 * did not encrypt), of which that cannot be told (UNSURE; TAKEN: those of them that a
 * restore as before the change gives as before too; KEPT: those that it gives in their newest version), the person's own
 * changed since it began (OWN), and what went since, and not with it as far as can be told (GONE). since_ms: bd_mass_past.before_ms, for that change and
 * those after it, or 0, for the one that waits or the newest. By name: version_on_drive
 * is the last from before it, version_now what is there, changed_ms when the scan began
 * that found it. ITS: as HIT, but not what only those after it hit; CAME: the files there now that came with that one, new; TURNED:
 * those it left looking encrypted; NEVER: those of which no drive has just what they held before it (held); UNTOLD: of KEPT those
 * that no scan of a change found, but that hold noise since it began. fn may be NULL;
 * *count (may be NULL) gets how many. */
typedef enum { BD_CHANGE_HIT = 1, BD_CHANGE_UNSURE, BD_CHANGE_OWN, BD_CHANGE_KEPT, BD_CHANGE_ITS, BD_CHANGE_TAKEN, BD_CHANGE_GONE, BD_CHANGE_CAME, BD_CHANGE_TURNED, BD_CHANGE_NEVER, BD_CHANGE_UNTOLD } bd_change_file;
bd_status bd_list_change_files(bd_catalog *cat, int64_t since_ms, int64_t source_id, const char *rel_prefix, bd_change_file kind, bd_changed_fn fn, void *ctx, int64_t *count);
/* Files deleted from their folder earlier that a restore of the changed
 * files (bd_restore_opts.changed_only) brings back too, though they no
 * longer count toward a mass change, as backups went through since: not
 * marked as seen, nor accepted. bd_list_changed_on_media does not list
 * them. media_id: only those the drive holds (0: every drive). fn may be
 * NULL to count only. */
bd_status bd_list_gone_before(bd_catalog *cat, int64_t media_id, bd_changed_fn fn, void *ctx, int64_t *count);

/* Save the catalog and put a copy of it on the drive as
 * BRODALF/<catalog-uuid>/catalog-r<revision>.brodalf, unless that revision
 * is already there. Older revisions on the drive are never overwritten.
 * The copy is encrypted when the catalog file or the drive is. Done after
 * every backup and when a drive is set up.
 *
 * A database that fails bd_catalog_check_sound is not copied (BD_ERR_FORMAT):
 * the copies on the drive stay the last good ones. On a plain drive the
 * list of newest copies and the list of checksums go beside the copy, and
 * on every drive BRODALF itself goes into its BRODALF folder (newest.c);
 * one of those two that cannot be written is only logged. When the copy
 * went on but its list of newest copies could not be written, it fails too
 * (BD_ERR_IO), and bd_media_list_failed says so: the newest list on the
 * drive is then an older one, until a backup writes one. */
bd_status bd_catalog_copy_to_media(bd_catalog *cat, int64_t media_id);
/* 1 if the last bd_catalog_copy_to_media to the drive this session put
 * the copy of the database there but could not write the list of newest
 * copies beside it. */
int bd_media_list_failed(bd_catalog *cat, int64_t media_id);
/* The revision of the database copy last put on the drive without its
 * list of newest copies beside it (the list could not be written), kept
 * with the drive until a backup writes one; 0 when none is missing. */
int64_t bd_media_list_missing(bd_catalog *cat, int64_t media_id);
/* The copies on the drive recorded as written at or after since_ms (ms
 * since 1970): after a backup cut short, 0 says none of what it copied
 * was recorded. -1 if it cannot be told. */
int64_t bd_media_copies_written_since(bd_catalog *cat, int64_t media_id, int64_t since_ms);

/* What the last backup to a drive found when it wrote there: e is the
 * errno of a write the drive refused (ENOSPC, EROFS, EACCES, EPERM), kept
 * with the drive (bd_media_status.write_refused); 0, a write worked, clears
 * it (critique 0.23.0, U62, U160). */
bd_status bd_media_note_write(bd_catalog *cat, int64_t media_id, int e);

/* The newest copy of the database on a connected drive, next to the open
 * database. Told from the headers of the copies there, which need no
 * passphrase: each says which line of the database it is of, its number in
 * it and the lines it came from. A line begins when a database is recovered
 * from a copy, and when two copies of one database turn out to have been
 * used apart. */
typedef struct {
    int64_t revision;     /* the newest copy's revision; -1 when the drive has none */
    int64_t written_ms;   /* when that copy was written to the drive */
    char *path;           /* that copy (free it); NULL when none */
    int newer;            /* 1: later than the open database, in its own line or one that goes on from it: it holds
                             changes the open one lacks */
    int reread;           /* 1: only this: files a backup cut off had read again are whole there, and go in with that copy (other_copy is set too) */
    int other_copy;       /* 1: the copy (revision and path are its) is of another line, which went apart from the
                             open one: another copy of this database was used apart from this one (one recovered
                             from an older drive, say) and backed up to this drive. 0 once the open database put a
                             copy of its own there after it */
} bd_drive_catalog;
bd_status bd_media_catalog_compare(bd_catalog *cat, int64_t media_id, bd_drive_catalog *out);
/* What the copy of the database at path knows that the open one does not:
 * files the open one never heard of (new_files), and those whose last contents
 * there are a version the open one does not know (newer_files). */
typedef struct {
    int64_t new_files, newer_files;
    int cut;      /* up to so many: of some that copy does not know whether they are backed up, as it is from before a backup's first file */
    int anything; /* 0: that copy knows nothing at all that the open one does not, not of files nor of copies */
} bd_copy_lacks;
bd_status bd_catalog_copy_lacks(bd_catalog *cat, const char *path, bd_copy_lacks *out);

/* The open database takes in what the copy of it at path (a packed copy on a
 * drive) knows and it does not: files, versions, copies on drives, drives,
 * roots, the past, whichever of the two is the newer. One transaction in the
 * database, and nothing outside it is changed. After it, every backup made
 * with either is known, and that copy is one the open database holds
 * (bd_drive_catalog.newer and other_copy are 0 for it). A file changed only
 * there is not brought up to date yet here, and one changed in both is
 * named, both of its contents kept: bd_list_behind.
 *
 * BD_ERR_PASSPHRASE: that copy needs a passphrase the open database does not
 * open with; ask, and give it as secret (recovery 1: a recovery key).
 * BD_ERR_INVALID: it cannot be done, bd_catalog_error says why. */
typedef struct {
    int known;               /* 1: nothing was new in it */
    int passphrase;          /* 1: the open database had none, and has that copy's now */
    int64_t jobs;            /* backups it did not know */
    int64_t files, versions, copies, drives, roots; /* new in the open database: files it never heard of, versions, copies ... */
    int64_t older, missing;  /* files not brought up to date yet since: an older version is here, none is */
    int64_t both;            /* changed there and here */
    int64_t renamed, deleted; /* renamed or moved there, deleted there; here they are as they were */
    int64_t unlisted;        /* whole files found on the drive that the copy did not list, as a backup was cut off: among copies */
    int64_t unlisted_unread; /* of them, those not read back yet (bd_unlisted.unread) */
    int64_t reread;          /* of them, contents no copy of the database knew: files edited after the scan, which the backup read again */
    int64_t media_id;        /* the drive it was on; 0 none */
    int look_again;          /* some there match nothing that it knew */
    int64_t never_backed;    /* files whose last contents there were on no drive */
    int damaged;             /* the copy is damaged or cannot be read: nothing was taken in. Of a drive: how many are */
    int taken;               /* bd_take_in_drive: copies something new was in */
} bd_take_in_stats;
bd_status bd_take_in(bd_catalog *cat, const char *path, const char *secret, int recovery, bd_take_in_stats *stats, bd_log_fn log, void *log_ctx);
/* All that the copies of the database on the plugged-in drive know and the
 * open one does not (bd_media_catalog_compare), one copy after another. For
 * one that is damaged the next older one is taken, as a recovery does; it is
 * noted (bd_catalog_copy_damaged), and with it that newer files may be on the
 * drive (bd_recover_lacks). Added to *all, which the caller sets to zero
 * first: after BD_ERR_PASSPHRASE call again with the secret, and what was
 * taken in until then stays. */
bd_status bd_take_in_drive(bd_catalog *cat, int64_t media_id, const char *secret, int recovery, bd_take_in_stats *all, bd_log_fn log, void *log_ctx);
/* 1 if, this session, a copy of the database went beside another copy of
 * the same revision on that drive (two copies of this database were used apart);
 * *revision is that revision. */
int bd_media_copy_clash(bd_catalog *cat, int64_t media_id, int64_t *revision);
/* Whether the newest copy of the database known to be on the drive opens
 * with the passphrase (recovery 0) or the recovery key (1) the open
 * database has now: 1 yes, 0 no: it was written before the last change and
 * opens with the one the database had then, -1 no copy is known. A drive
 * gets a copy with the new one at its next backup, or from
 * bd_catalog_copy_to_media. */
int bd_media_copy_has_key(bd_catalog *cat, int64_t media_id, int recovery);
/* 1 when what is encrypted on the drive opens only with the passphrase (or,
 * of the two keys, the recovery key) the database had before: that copy
 * itself, or, where it is plain, the encrypted copies of files there. With
 * this PC lost, the one of now does not open them until the drive's next
 * backup (critique 0.26.0, 23). */
int bd_media_opens_with_earlier(bd_catalog *cat, int64_t media_id, int recovery);

/* What BRODALF's own files take on a drive or an extra place, beside the
 * copies of your files: every copy of the database put there (one more at
 * each backup; never overwritten or removed, so they add up), its lists
 * and the program. Counted on the drive when it is plugged in now, and
 * otherwise as counted after its last backup (measured_ms; 0: never
 * counted, as on a drive last backed up by 0.21.0 or older). */
typedef struct {
    int64_t db_copies;        /* copies of the database there */
    int64_t db_bytes;         /* what they take in all */
    int64_t db_newest_bytes;  /* the newest one */
    int64_t db_plain;         /* of those, not encrypted: anyone who finds the drive can open them, every file name in them */
    int64_t db_old_key;       /* from before the passphrase's last change, encrypted or not: each holds the encryption key,
                                 which an earlier passphrase unlocks */
    int64_t other_bytes;      /* BRODALF's other files there: the lists beside the copies, the program, READ ME.txt */
    int64_t measured_ms;      /* when it was counted; 0 never */
    int live;                 /* 1: counted just now on the plugged-in drive */
} bd_media_own;
bd_status bd_media_own_get(bd_catalog *cat, int64_t media_id, bd_media_own *out);

/* Whether a drive is filling up toward the space kept free on it for the
 * database's copies (critique 0.22.0, 11), from its free space, that space
 * (bd_media_info.reserve_bytes) and the newest database copy's size:
 * BD_ROOM_NO_FILES when the free space is already below it, so no file
 * fits any more and each new copy of the database takes from it;
 * BD_ROOM_NEARLY_FULL when what is free past it is less than a tenth of it
 * or 20 copies of the database, whichever is more, so files soon stop
 * fitting; else BD_ROOM_OK. *copies_left (may be NULL): how many more
 * copies of the database the free space holds. */
enum { BD_ROOM_OK = 0, BD_ROOM_NEARLY_FULL = 1, BD_ROOM_NO_FILES = 2 };
/* Below this many, how many more copies fit is worth saying. */
#define BD_ROOM_FEW_COPIES 100
int bd_room_for_copies(int64_t free_bytes, int64_t reserve_bytes, int64_t db_copy_bytes, int64_t *copies_left);

/* A drive copied whole to another disk has its ID on both. Only the one it was
 * plugged in as last is the drive; what was recorded on the other stays known, by
 * its own label ("Red (other disk)"), and a restore reads from it like from any
 * drive when it is plugged in. It is no copy that counts, nothing is backed up to
 * it, and bd_list_media leaves it out; bd_media_get, bd_media_rename,
 * bd_media_mark_lost and bd_media_found take its media_id. */
typedef struct {
    int64_t media_id, drive_id;
    const char *label, *drive; /* its own, and the drive's */
    char model[128], serial[128], volume_name[128], volume_serial[64]; /* as its disk said last; "" not told */
    int64_t disk_bytes;        /* 0 not told */
    int64_t last_seen_ms;
    const char *last_root;
    int connected;
    int maybe;           /* it cannot be told that there is another disk: the drive may have lost the files copied last */
    int partly;          /* it was only seen plugged in beside the drive: what else is on it was not looked at */
    int wiped, lost;     /* found wiped; marked lost or broken: nothing comes from it any more */
    int hide_names;      /* so it cannot be made a drive of its own (bd_media_split) */
    int64_t copies;      /* good copies recorded on it */
    int64_t only_there;  /* of those, contents that no drive has a good copy of, nor an extra place: with it they are gone */
    int64_t not_counted; /* of the others, those that no drive that counts has, on another disk than this one */
    const char *also;    /* a drive of yours that is on this very disk, as far as its last reading says; "" none */
    /* All that was on it was known here when it was plugged in last, and nothing says
     * that another copy of this database was used with it since. */
    int known;
} bd_other_disk;
/* Certain that nothing is lost when that disk is given away: all on it is known, and
 * each version is held whole by a drive that counts, on another disk. */
int bd_other_disk_can_go(const bd_other_disk *o);
typedef int (*bd_other_disk_fn)(void *ctx, const bd_other_disk *o);
/* Those of the drive (or the one with that media_id), or of all: drive_id 0. */
bd_status bd_list_other_disks(bd_catalog *cat, int64_t drive_id, bd_other_disk_fn fn, void *ctx);
/* The drive that media_id is another disk of; 0 when it is none. */
int64_t bd_other_disk_of(bd_catalog *cat, int64_t media_id);
/* How such a disk is named, "%s" being its drive's name; NULL: "%s (other
 * disk)". The window sets it once, in its language. */
extern const char *bd_other_disk_name;

/* Whether the drive's ID turned up where it should not, as when a drive is
 * cloned to another disk: 1 on two disks at once (*root where it is now,
 * *other_root the other; free them), 2 on another disk than last time (not
 * the same one in another USB case), 3 it is an older copy of itself (the files copied
 * last are not on it, its newest copy of the database is from before
 * them), 0 neither. Until bd_media_check reads every copy
 * on it, its copies do not count (bd_media_info.uncounted 3). */
int bd_media_suspect(bd_catalog *cat, int64_t media_id, char **root, char **other_root);
/* The folder the drive is plugged in at now, as it is used; NULL when it is
 * not (free it). */
char *bd_media_place(bd_catalog *cat, int64_t media_id);
/* 1 while the drive is plugged in at two places now, with its ID on both
 * (bd_media_suspect 1): *other_root (may be NULL; free it) is the one that
 * is not used as the drive. A check then clears nothing. */
int bd_media_twice_now(bd_catalog *cat, int64_t media_id, char **other_root);
/* On the person's yes: the disk at root, which holds the ID of a drive that
 * another disk holds too (or bd_media_suspect), is made a drive of its own
 * called label. Its ID file is moved aside as BRODALF.media.copied (kept,
 * never deleted) and a new one written; nothing else on it is touched. The
 * copies on it that the other drive's records name (*copies, may be NULL)
 * count for it once bd_media_check, or a backup to it, read them back. The
 * other drive counts again at once when its disk is the one it was on
 * before, else after a check. The same for the folder of a drive from before
 * it was set up again (bd_media_id_old): the copies in it are found by their
 * place, size and date, or their checksum, and count at once (*copies), not
 * read back yet. BD_ERR_INVALID when no other disk holds the
 * ID, for an extra place, and for a drive that hides names. */
bd_status bd_media_split(bd_catalog *cat, const char *root, const char *label, int64_t *new_id, int64_t *copies);

/* Looks at the folder each drive that is not plugged in was last seen at,
 * after the plugged-in ones were connected: a disk there with nothing of
 * this database on it, or with its folder and none of the drive's copies
 * in it (bd_media_note_unnamed), is that drive, wiped, when its serial
 * number, its partition table's ID or its volume says it is the drive's. Its copies
 * then do not count (bd_media_info.uncounted 5), kept in the catalog, until
 * it is set up again (bd_media_erased) or turns up with its ID file. When
 * the disk says too little to tell: bd_media_info.maybe_wiped, for this
 * session (fix check 0.26.0, 20). */
void bd_media_note_wiped(bd_catalog *cat);

/* Looks at a plugged-in drive again: its ID file, one small file, is read.
 * A drive formatted, emptied or pulled out since it was connected does not
 * count as plugged in after it (nothing tells BRODALF of a format), and one
 * found wiped does not count at all. For one that is not plugged in, says
 * what there is where it was last. Not while a job uses the drive. */
bd_drive_now bd_media_look(bd_catalog *cat, int64_t media_id);
/* The same for every plugged-in drive and extra place; how many are not
 * there any more. Run it before and after a job, and before what counts is
 * shown as good. */
int bd_media_look_all(bd_catalog *cat);

/* A drive that is lost or broken (why: "lost" or "broken"). Its copies no
 * longer count toward the copies you want, so the progress toward N full
 * backups drops and the current versions of the files it held are backed
 * up again to other drives; its older versions and deleted files are not
 * (bd_media_lost_impact).
 * Nothing is backed up to it. Its records stay, so it can be found again. */
bd_status bd_media_mark_lost(bd_catalog *cat, int64_t media_id, const char *why);
/* It turned up again (or was marked by mistake): its copies count again. */
bd_status bd_media_found(bd_catalog *cat, int64_t media_id);

/* What a drive marked lost or broken takes from the older versions and
 * deleted files. A backup copies only the current versions of files still
 * in their folders, so these are never backed up again: answered the same
 * before and after the drive is marked. Of those with a good copy on the
 * drive: how many, how many have fewer good copies elsewhere than the
 * copies you want, and how many have none elsewhere. fn gets each other
 * drive whose copies count and that holds some of them, with how many
 * (most first); return non-zero to stop. */
typedef struct {
    int64_t old_versions, deleted;
    int64_t old_versions_short, deleted_short;
    int64_t old_versions_none, deleted_none;
    int copies_wanted;
    /* Of deleted: files not deleted but left out by a skip rule, still in
     * their folders (critique 0.25.0, 39). */
    int64_t left_out;
    /* Files as they are now with a good copy on the drive: how many have
     * fewer copies that count elsewhere than you want, so a backup copies
     * them again, and how many have no copy that counts anywhere else (on
     * a drive that looks wiped or fails, or an extra place, is not one;
     * critique 0.26.0, 94). */
    int64_t files, files_short, files_none;
} bd_lost_impact;
typedef int (*bd_impact_drive_fn)(void *ctx, int64_t media_id, const char *label, int64_t items);
bd_status bd_media_lost_impact(bd_catalog *cat, int64_t media_id, bd_lost_impact *out, bd_impact_drive_fn fn, void *ctx);

/* Before a disk is set up again as the drive media_id (wiped 1: --wiped,
 * its copies gone; 0: --same, its copies still on it): what says it is
 * another disk (critique 0.25.0, 3). 2 it is not that drive: its serial
 * number or size is not the drive's as last read, or (--same) its volume's,
 * or it is another drive's disk (its serial and volume serial numbers, or
 * the copy of the database last put on that drive); 1 only its place
 * differs: the drive was last seen elsewhere, or another drive was last
 * seen there; 0 nothing. why says what, in words. */
int bd_media_setup_again_check(bd_catalog *cat, int64_t media_id, const char *root, int wiped, char *why, size_t cap);

/* The drives, not marked lost or broken, on the same physical disk as the
 * drive media_id (two partitions of one disk), each in quotes, ", "
 * between them, into labels: how many. Marking one lost says so (critique
 * 0.25.0, W2). */
int bd_media_disk_partners(bd_catalog *cat, int64_t media_id, char *labels, size_t cap);
/* 1 if root holds an older ID file of a drive of this database, written
 * before the drive was set up again (--wiped, --same) on another disk or
 * this one: it is never taken for that drive (critique 0.25.0, 3). */
int bd_media_id_old(bd_catalog *cat, const char *root);
/* Every folder on a volume plugged in that is such an old one, once each: of
 * drive media_id, at root. That disk was most likely never wiped, and another one
 * was taken for it. Its copies count again as a drive of its own
 * (bd_media_split). */
typedef void (*bd_older_fn)(void *ctx, int64_t media_id, const char *root);
void bd_media_older_folders(bd_catalog *cat, bd_older_fn fn, void *ctx);

/* A disk at root that is not set up for this catalog, but is the disk of a
 * known drive that is not plugged in now and not marked lost or broken:
 * most likely that drive, wiped or reformatted. Told by its model, serial
 * number and size, or, where those say too little, by the number of its
 * partition table or volume, as a drive found wiped is. *media_id is that
 * drive. BD_ERR_NOT_FOUND if none matches or the disk says nothing about
 * itself, BD_ERR_EXISTS if it is set up for this catalog or holds its
 * folder under another name. Nothing is changed. */
bd_status bd_media_match_disk(bd_catalog *cat, const char *root, int64_t *media_id);
/* Before a disk at root is set up as a new drive: a drive already set up
 * (not marked lost or broken, not an extra place) on the same physical
 * disk, as bd_disk_resolve tells it (two partitions or folders of one disk).
 * Copies on the two would count as one. Its id, with its label in label;
 * 0 when there is none or the disk cannot be told. Reads only. */
int64_t bd_media_same_disk(bd_catalog *cat, const char *root, char *label, size_t cap);
/* Before a disk at root is set up as a new drive called label: the known
 * drives it may be, wiped or reformatted, most likely first (up to max in
 * ids; returns how many). First the one bd_media_match_disk gives, then,
 * as a disk's hardware often says too little (many USB adapters and card
 * readers report no serial number), drives not plugged in and not marked
 * lost or broken: one last seen at this very folder, or with the same name
 * and about the same size, whatever the time away; and one not seen for
 * BD_AWAY_DAYS days with the same name or about the same size. Left out: a
 * drive whose serial number tells it apart from this disk, and one whose ID
 * file reads at another place (bd_media_find_any: it is plugged in there).
 * Changes nothing: bd_media_erased is the yes. */
#define BD_AWAY_DAYS 30
int bd_media_maybe_erased(bd_catalog *cat, const char *root, const char *label, int64_t *ids, int max);
/* The user said the disk at root is that drive, erased. Every copy
 * recorded on it is marked missing, so the files are backed up again and
 * those copies stop counting, and the catalog is saved so; only then is its
 * ID file written back on the disk (a new file: BD_ERR_EXISTS if one is
 * there), so it keeps its name and place; and it is recorded as plugged in
 * at root. */
bd_status bd_media_erased(bd_catalog *cat, int64_t media_id, const char *root);
/* A disk whose drive ID file for this catalog is there but does not read
 * (torn or garbled: cut short as it was written, or spoiled) cannot be told
 * apart: bd_media_connect gives BD_ERR_NOT_FOUND, and bd_media_init and
 * bd_media_erased BD_ERR_FORMAT, each saying it is damaged (and
 * BD_ERR_IO, nothing changed, when it cannot be read at all). 1 if the ID
 * file at root is damaged so, 0 if it reads, -1 if there is none or it
 * cannot be told. Changes nothing. */
int bd_media_id_damaged(bd_catalog *cat, const char *root);
/* Whether the folder root already is a drive or extra place of this
 * catalog: 1 when its drive ID file for this catalog reads, with *media_id
 * (may be NULL) the drive it names (0 when the catalog does not know that
 * drive, as with an older copy of the catalog); 0 when it has none; -1
 * when one is there but does not read (bd_media_id_damaged) or it cannot
 * be told. Changes nothing. */
int bd_media_at(bd_catalog *cat, const char *root, int64_t *media_id);
/* On the person's yes only (set the disk up again: as a new drive,
 * bd_media_init, or as the drive it was, wiped, bd_media_erased): the
 * damaged ID file at root is moved aside, as BRODALF.media.damaged (or
 * .damaged-2 and on: never over a file), never deleted, the rename made to
 * last; the setup then goes on as for a disk with none.
 * *aside_out (may be NULL; free it) is where it went. BD_ERR_NOT_FOUND if
 * there is no ID file, BD_ERR_INVALID if it reads, and nothing is moved. */
bd_status bd_media_id_set_aside(bd_catalog *cat, const char *root, char **aside_out);
/* On the person's yes only: the disk at root is that drive (media_id),
 * whose ID file is missing or was set aside as damaged, and whose folder
 * for this catalog is still on it. Its ID file is written back (a new file:
 * BD_ERR_EXISTS if one is there), its copies keep counting but every one is
 * due for a read back (as if never read back since written), the catalog is
 * saved so, and it is recorded as plugged in at root. BD_ERR_NOT_FOUND
 * (nothing changed) when this catalog's folder is not on the disk. */
bd_status bd_media_id_rewrite(bd_catalog *cat, int64_t media_id, const char *root);
/* A disk locked by BitLocker (Windows) is plugged in, but nothing on it can
 * be read until it is unlocked in Explorer, so it cannot be told whether it
 * is one of the drives, let alone whether it was wiped: bd_media_connect,
 * bd_media_init, bd_media_match_disk and bd_media_erased refuse it
 * (BD_ERR_NOT_FOUND, saying it is locked) and bd_media_maybe_erased finds
 * nothing. 1 if the disk at root is locked, with *media_id (may be NULL)
 * the known drive it most likely is (its model, serial number and size
 * match, or it was last plugged in at root) or 0 if that cannot be told;
 * 0 if it is not locked, and always elsewhere than Windows. Changes
 * nothing. */
int bd_media_locked(bd_catalog *cat, const char *root, int64_t *media_id);

/* The version of a file a restore brings back now (its id; 0 none or on
 * error): the current one if it can be restored from, be it from another
 * file's copy (bd_same_contents), else the one current most recently that
 * can. */
int64_t bd_restore_version_of(bd_catalog *cat, int64_t node_id);

/* The drives nothing can be restored from, not plugged in now, that held a
 * good copy of a file: of node node_id, or (node_id 0) of any file under
 * rel_prefix ("" or NULL: all) in source_id (0: every root). fn gets each
 * drive's name and why: "lost" or "broken" as it was marked, or "wiped"
 * (bd_media_info.wiped). What a restore counts in files_retired waits on
 * these (full pass 0.23.0, U29). */
typedef int (*bd_retired_fn)(void *ctx, const char *label, const char *why);
bd_status bd_list_retired_holding(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t node_id, bd_retired_fn fn,
                                  void *ctx);
/* How many drives, not marked lost or broken, look wiped now: what
 * files_retired and files_older_retired count may be only on one of them. */
int bd_drives_wiped(bd_catalog *cat);

typedef struct {
    int64_t files_restored;
    int64_t files_offline;    /* copies exist but no drive holding one is connected */
    int64_t files_no_copy;
    int64_t files_failed;
    int64_t files_need_passphrase; /* only on an encrypted drive, and the catalog is locked */
    int64_t bytes_restored;
    int64_t files_already_there;   /* the destination already holds this exact version */
    int64_t files_conflict;   /* another file was already at the destination: left alone, see bd_list_restore_conflicts */
    int64_t files_older_version; /* restored as an older version: the newest was never backed up (or has no good
                                    copy left), so the latest backed-up state came back; the log names each one */
    int64_t files_beside;     /* of files_restored: written beside another file already where it goes, as
                                 "name (restored 2026-11-27).ext" (bd_restore_opts.keep_both); the log names each one */
    int64_t files_cannot_write; /* of files_failed: could not be written where they go (no permission there, too big
                                   for that disk's file system...); the log says why. No other drive is tried for them */
    int64_t files_retired;    /* of files_offline: good copies only on drives marked lost or broken (and not plugged
                                 in); bd_list_retired_holding names them */
    int64_t files_link;       /* left alone: a folder on the way to where they go, inside the folder restored into, is
                                 a link or junction to somewhere else, or a file is where that folder must go;
                                 nothing is written through it. The log names each one */
    int64_t files_no_good_copy; /* of files_no_copy: backed up, but every copy is damaged or missing; the rest
                                   were never backed up (U71) */
    int64_t files_not_confirmed; /* of files_failed: back where they go, but the disk did not confirm that they
                                    last; the next run of the same restore compares them (U84) */
    int64_t files_older_damaged; /* of files_older_version: the newest was backed up, but no copy of it is good
                                    (U71) */
    int64_t files_older_retired; /* of files_older_version: good copies of the newest are only on drives marked lost or
                                    broken (critique 0.26.0, 6) */
    int64_t files_older_unread; /* of files_older_version: they changed since a scan last read them, and none could
                                   read the newest contents (in use, no permission, or online only) */
    int64_t files_before_burst; /* bd_restore_opts.changed_only: given as they were before an earlier burst of the
                                   change, whose contents are on a drive too (U111); the log names each one */
    int64_t files_after_burst;  /* the same restore: given as an earlier burst left them, before the change hit them too; the log names each */
    int64_t files_burst_unsure; /* of both, those of which it cannot be told whether that burst was the person's own work: all, but where
                                   the change encrypted nothing */
    int64_t files_as_before;  /* bd_restore_opts.before_change, or changed_only with before_ms: given as they were before the
                                 change that hit them; the log names each one */
    int64_t files_unsure;     /* ... of which it cannot be told whether it did (BD_CHANGE_UNSURE), given as before too; of a change that waits only those
                                 that a scan before its warning found, of which a drive may have the newer version */
    /* Of the files that were to come as before the change: not there, as the drives that hold them so are not plugged in or
     * marked lost; and as no drive ever had them so. files_as_before counts what is in place alone, and not in an older version. */
    int64_t files_before_waits, files_before_never;
    int64_t files_gone_since; /* restores that undo a change: files there when it began that are not in this restore, as they went
                                 since and nothing shows that the change took them. The drives hold them (BD_CHANGE_GONE), the log names
                                 each; no such restore is a plain success */
    int64_t files_other_name; /* ... and files that come under another name than they had when it began, while the change put another
                                 file in their place: a copy made in the time of the same scan was taken for the file. The log names each */
    int64_t files_others;     /* bd_restore_opts.changed_only: files there now, which drives hold, that are not in this restore: the
                                 change did not hit them */
    int64_t files_came_left_out; /* bd_restore_opts.before_change: not in it, as they were new with that change; the log names each */
    int64_t files_came_unsure; /* ... of which some may be the person's own: no program that encrypts gave them such a name for certain */
    int64_t files_unaccounted; /* files that were to come back of which nothing else here says what became of them: a fault of BRODALF's,
                                  and no such restore is a success. The log names each */
    int64_t files_came_since; /* of files_no_copy: they came with a change of many files at once (bd_restore_hit) */
    int64_t files_no_room;    /* of files_cannot_write: their disk had no room for them (bd_list_restore_no_room) */
    int64_t files_not_named;  /* of files_no_room: past BD_NO_ROOM_NAMED, so not named in the log */
    int64_t files_left_out_there; /* files a skip rule leaves out of backups, where another file is already: left alone, and
                                     no conflict, as no backup followed them (with keep_both they go beside it) */
    int64_t drive_gone;       /* with BD_ERR_DRIVE_GONE: the drive the restore read from when it went; else 0 */
} bd_restore_stats;

/* Restore the latest backed-up state of every file in a backup root (0:
 * every root; optionally only under rel_prefix) into dest_root, from
 * connected drives: its current version, or when that was never backed up
 * (it changed after the last backup, say by ransomware), the newest version
 * that was (counted in files_older_version, and logged). With one root (chosen, or the catalog's only one) its files go
 * straight into dest_root as dest_root/<path>; with several, each root's
 * into dest_root/<root name>/<path>. Folder structure is kept as it is.
 * Every restored file is checked against its checksum and gets its
 * original modified (and, on Windows, created) time. Nothing is ever
 * overwritten: a file already at its destination with the right contents
 * is left as it is, so the same restore can be run again as each drive
 * holding the rest arrives; any other file there is left alone and listed
 * (bd_list_restore_conflicts). A file already there is compared by its
 * checksum; once this restore has compared it (or written it), a later
 * run of the same restore takes it as there while its size and modified
 * time stay the same, so each drive's pass does not read everything
 * already back again.
 * A file whose good copies on the drives plugged in cannot be read back
 * right, while another drive holds a good one, waits for that drive
 * (files_offline; the log names it). One whose only copies here are
 * encrypted waits for the passphrase (files_need_passphrase) and the
 * rest are restored. What cannot be written where it goes is the
 * destination's fault, not the copy's: it is logged with the reason and
 * no other drive is tried for it. When the disk there has no room for a
 * file, those after it that do fit are still restored, and the restore
 * ends with BD_ERR_IO; when nothing can be written there it stops
 * (BD_ERR_IO, the message says so). Either way what it restored is kept.
 * Holes (empty ranges) of a file are kept where the file system can. */
bd_status bd_restore(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                     bd_restore_stats *stats, bd_log_fn log, void *log_ctx);

typedef struct {
    /* Only files deleted from their folder, each as it was when last seen.
     * See bd_list_deleted. One no drive has a good copy of is counted and
     * named as in any restore (files_no_copy, files_no_good_copy). */
    int deleted_only;
    /* With the files there now, also those deleted from their folder,
     * each as it was when last seen. */
    int with_deleted;
    /* Without the files a skip rule leaves out of backups (or did at
     * before_ms). They were not deleted, and drives hold them as they were
     * when the rule began: a restore of anything they are in brings them
     * back like that, unless this is set (bd_restore_left_out_get says how
     * many). Not looked at with changed_only. */
    int without_left_out;
    /* When another file is already where one goes, write this one beside
     * it as "name (restored 2026-11-27).ext" (the day of the restore; a
     * number after the day if that is taken too) instead of leaving it
     * out. Nothing is ever overwritten. */
    int keep_both;
    /* Only the files a mass change counts (bd_list_changed_on_media with
     * every drive): each changed one as its latest backed-up version other
     * than its contents now (never contents found in a mass change not yet
     * accepted), each deleted one not yet seen as when last seen, those
     * deleted earlier too (bd_list_gone_before), whatever each looks like. In
     * files_older_version only one that a scan had found in a newer version before the
     * change, which no backup copied. With before_ms: only the files that a change of many hit which was backed
     * up (bd_list_mass_past, with its before_ms), and what went on after it, each
     * as it was before. */
    int changed_only;
    /* Every file as it was backed up last, but those that a change of many hit
     * as they were before it, those that went with it too, and without what came
     * with it (bd_list_change_files; files_as_before, files_unsure). before_ms:
     * which change, as bd_mass_past.before_ms (0: the one bd_list_change_files
     * takes for 0). */
    int before_change;
    /* With before_change: only the files that it gives as before though it cannot be told
     * whether the change hit them (BD_CHANGE_TAKEN), in the newest version of those that it
     * takes for the change's, where a drive has that. */
    int not_sure;
    /* For bd_catch_up. */
    int behind_only;
    /* > 0: every file and folder as it was at this time (ms since 1970):
     * as the last scan or backup that began before then left it
     * (bd_then_get), each under the name it had, with its contents and
     * modified time then, files deleted since included, those found since
     * left out. source_id and rel_prefix are then of the places they had; a
     * file or folder under rel_prefix now comes too. Contents of then that
     * have no copy: the ones the file had last before with one (counted in
     * files_older_version), else it is one never backed up
     * (files_no_copy). Of the other choices above only keep_both is looked
     * at. With before_change, or changed_only: see there. */
    int64_t before_ms;
    /* A plan stops, with BD_ERR_CANCELLED, once *stop is not 0 (NULL: only
     * when the catalog's jobs are, bd_catalog_cancel); a restore does not
     * look at it. */
    const volatile long *stop;
    /* Only these files and folders of source_id (rel_prefix is then not
     * looked at): one restore, or plan, of all of them takes far less than
     * one for each. Not with before_ms. */
    const char *const *picks;
    int n_picks;
} bd_restore_opts;

/* 1 when what was at the time ms is at least age_ms ago, or when that is not
 * known: a time later than now was taken from a PC clock that was wrong. 0
 * too when ms is 0 (never). For whether a scan is old or a check due. */
int bd_is_old(int64_t ms, int64_t age_ms);

/* While many files changed at once and the user has not accepted that
 * (bd_mass_change_hold), as after ransomware renamed the files it encrypted:
 * how many files of the root (0: any) and folder are gone from it in that
 * change that drives hold, which a restore of what is there now leaves out
 * and one with changed_only brings back; and how many came in it that no
 * drive holds. changed: how many it changed in place, of which drives hold
 * older contents. as_now: how many files a restore of what is there now
 * brings back as such a change left them, as drives hold them so: those of
 * an earlier, smaller burst (bd_list_earlier_burst), and of changed those a
 * backup copied all the same. All 0 when there is no such change. */
typedef struct { int64_t gone, came, changed, as_now; } bd_restore_hit;
bd_status bd_restore_hit_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, bd_restore_hit *out);

/* What a date (before_ms, as in bd_restore_opts) stands for. */
typedef struct {
    int64_t job;     /* the last job that began before it, in the order of the jobs; 0: none had */
    int64_t scan_ms; /* when the last scan by then (of root source_id; 0: of any) began; 0: there was none */
    int unsure;      /* the PC's clock was wrong around then: a scan or backup next to that one, which found changes, may
                        have been before the date too, or this one after it */
} bd_then;
bd_status bd_then_get(bd_catalog *cat, int64_t before_ms, int64_t source_id, bd_then *out);

/* Can a restore go to dest: not when it is empty (that would be the top of
 * the disk), nor when it is, or is under, a file. BD_ERR_INVALID says
 * which; every restore asks first (critique 0.26.0, 64). */
bd_status bd_restore_dest_ok(bd_catalog *cat, const char *dest);
bd_status bd_restore_ex(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                        const bd_restore_opts *opts, bd_restore_stats *stats, bd_log_fn log, void *log_ctx);
/* What the database knows under a root (0: all) and path ("" or NULL: all of
 * it), to say why a restore matched no file there (0.25.0 critique, 43). */
typedef struct {
    int64_t files, files_deleted; /* files known there, deleted ones included; and of those, deleted from their folder (not those a skip rule leaves out) */
    int64_t first_seen_ms;        /* when the first contents of any of them were found; 0 none */
    int64_t roots_not_scanned;    /* active roots with no finished scan */
} bd_restore_nothing;
bd_status bd_restore_nothing_get(bd_catalog *cat, int64_t source_id, const char *rel, bd_restore_nothing *out);
/* The path a restore of the version with keep_both would write to, with
 * another file at dest: beside it, "a (restored 2026-11-27).txt", with a
 * number after the day while that is taken too; the one that holds this
 * very version already, if one does. Freed by the caller; NULL when none
 * is free (0.25.0 critique, W18). */
char *bd_restore_beside_name(bd_catalog *cat, int64_t version_id, const char *dest);
/* The half-written files a restore cut short left in folder (the folder
 * of a cut restore, bd_job_cut.detail): BRODALF's own temp files, named
 * <file>.brodalf-tmp after a file this database knows. Counted, or removed
 * with remove; *n and *bytes: how many and their size. A folder that is
 * not there: none. */
bd_status bd_restore_leftovers(bd_catalog *cat, const char *folder, int remove, int64_t *n, int64_t *bytes);


/* Restore one version of a file (from the file's details) into
 * dest_folder, under the file's own name. Never overwrites, as above. */
bd_status bd_restore_version(bd_catalog *cat, int64_t version_id, const char *dest_folder, bd_restore_stats *stats,
                             bd_log_fn log, void *log_ctx);
/* The same with options (keep_both: beside a file already there, as
 * bd_restore_opts says; the others do not apply to one version). */
bd_status bd_restore_version_ex(bd_catalog *cat, int64_t version_id, const char *dest_folder, const bd_restore_opts *opts,
                                bd_restore_stats *stats, bd_log_fn log, void *log_ctx);

/* The files the last restore left alone because another file was there,
 * to compare: what the backup has against what is there. */
typedef struct {
    const char *source_name;
    const char *rel_path;
    const char *dest;
    int64_t want_size;
    int64_t want_mtime_ns;
    int64_t have_size;      /* -1: a folder is there; -2: a link (critique 0.25.0, 49) */
    int64_t have_mtime_ns;
    int64_t version_id;     /* the version it was going to put there, to restore it elsewhere (bd_restore_version) */
    int damaged;            /* 1: the file there is the one a bit-rot scan found damaged (its checksum is
                             * the one the scan read): moving it aside and restoring again repairs it */
} bd_conflict_info;
typedef int (*bd_conflict_fn)(void *ctx, const bd_conflict_info *info);
bd_status bd_list_restore_conflicts(bd_catalog *cat, bd_conflict_fn fn, void *ctx);
/* The files the last restore's disk had no room for, by where they go: the
 * first BD_NO_ROOM_NAMED (bd_restore_stats.files_no_room says how many). */
#define BD_NO_ROOM_NAMED 100
bd_status bd_list_restore_no_room(bd_catalog *cat, int (*fn)(void *ctx, const char *path), void *ctx);

/* Which drives a restore needs, in the order to plug them in: drives that
 * are already plugged in first, then each drive that holds the most of
 * what is still missing; while the passphrase is not entered, copies that
 * need none come before encrypted ones at each of those two steps. Drives marked lost
 * or broken are left out, unless plugged in; see rank for when they are used. With
 * dest_root given, a file counts as already there only when an earlier
 * run of this restore compared it by checksum (and its size and modified
 * time have not changed since); any other file already where one goes is
 * counted in files_total, for the restore to compare (or to leave alone
 * and list), but needs no drive. files_no_copy is set to the files no
 * drive holds. */
typedef struct {
    int64_t media_id;
    const char *label;
    const char *location;  /* "" if not set */
    int connected;
    int64_t files;         /* files this drive supplies in the plan */
    int64_t bytes;
    int64_t files_sealed;  /* of files, those that need the passphrase, which is not
                            * entered: no copy that needs none is planned for them */
    int test_failed;       /* it failed the drive test */
    /* 0 its copies count, or it is an extra place; 1 they do not, but it
     * reads as any other: planned after those plugged in that count; 2 its
     * disk is in doubt (marked broken, failing, failed the drive test):
     * planned only for what no other drive holds. A restore reads from the
     * drives in the same order. */
    int rank;
    int uncounted;         /* bd_media_info.uncounted */
    const char *lost_why;  /* "lost" or "broken" when it is marked so and plugged in, else "" */
} bd_restore_step;

typedef int (*bd_restore_step_fn)(void *ctx, const bd_restore_step *step);

bd_status bd_restore_plan(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                          bd_restore_step_fn fn, void *ctx, int64_t *files_total, int64_t *files_no_copy);
bd_status bd_restore_plan_ex(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                             const bd_restore_opts *opts, bd_restore_step_fn fn, void *ctx, int64_t *files_total,
                             int64_t *files_no_copy);

/* The same plan, with what is already at dest_root told apart. */
typedef struct {
    int64_t files;            /* files the restore has something to do with: all of them but files_checked */
    int64_t files_no_copy;    /* of those, files no drive holds */
    int64_t files_to_compare; /* of those, a file of the same size is already where it goes: the restore compares
                                 it by checksum, and leaves it be when it is the same */
    int64_t files_in_the_way; /* of those, another file (or a folder) is already where it goes: left alone and
                                 listed, or with keep_both restored beside it */
    int64_t files_checked;    /* already there: this restore compared it by checksum before, and its size and
                                 modified time are the same since */
    int64_t files_retired;    /* of files_no_copy: good copies only on drives marked lost or broken (and not plugged
                                 in); bd_list_retired_holding names them */
    int64_t files_no_good_copy; /* of files_no_copy: backed up, but every copy is damaged or missing; the rest (but
                                   files_retired) were never backed up (U71) */
    int64_t files_link;       /* of files, left alone: on the way to where they go a folder is a link or junction, or
                                 a file is where a folder must go (bd_restore_stats.files_link) (U112, U129) */
    int64_t files_older;      /* of files, those a restore brings back only as an older version: the newest (or, with
                                 before_ms, the one current then) was never backed up or has no good copy (critique
                                 0.25.0, 42) */
    int64_t files_left_out_there; /* of files, left alone: files a skip rule leaves out of backups, where another file
                                 is already (bd_restore_stats.files_left_out_there) */
    int64_t copies_untried;   /* copies found missing, damaged or unreadable before that the plan did not read again, for want of
                                 time or of the passphrase: the restore does, so it may bring back more, or newer, than this says */
    int64_t bytes_holes;      /* with dest_root: of the steps' bytes, holes that take no room there (critique 0.26.0, 32) */
} bd_restore_counts;
bd_status bd_restore_plan_counts(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                                 const bd_restore_opts *opts, bd_restore_step_fn fn, void *ctx, bd_restore_counts *counts);

/* The files a restore cannot give back, as no drive has a good copy of what
 * it would give: each by "<root name>/<path>", the place it would go. */
bd_status bd_list_restore_no_copy(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const bd_restore_opts *opts,
                                  int (*fn)(void *ctx, const char *path), void *ctx);

/* Of the files a restore brings back, or would without
 * opts->without_left_out: those a skip rule leaves out of backups, so that
 * they come back as they were when it began to. */
typedef struct {
    int64_t files, bytes;
    int64_t first_ms, last_ms; /* when the scans began since which they are left out: the first, and the last */
} bd_restore_left_out;
bd_status bd_restore_left_out_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const bd_restore_opts *opts,
                                  bd_restore_left_out *out);

/* For a restore of the files as they were before_ms, near a change of many
 * files at once (within a week of it): the files there in the week before
 * that date that were gone from their folders by then (deleted, or renamed
 * with other contents, not moved), so that they are not in what it gives,
 * while drives hold them. All 0 when there are none, or no such change. */
typedef struct {
    int64_t files;
    int64_t before_ms;  /* a restore of the files as they were before this gives files_back of them */
    int64_t files_back; /* the others came after it, and were gone again; one with deleted_only gives them */
} bd_restore_went;
bd_status bd_restore_went_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t before_ms, bd_restore_went *out);

/* A file whose contents now have no copy of their own to restore from, while
 * another file with the same contents has one (it was copied or renamed and
 * not backed up yet under its new name): 1, with that file's
 * "<root name>/<path>" and the drives its copy is on. A restore brings the
 * file back from there (critique 0.26.0, 18). For a listing: what is
 * plugged in and copied must not change between calls. */
int bd_same_contents(bd_catalog *cat, int64_t node_id, char *path, size_t path_len, char *drives, size_t drives_len);

/* A restore that waits for more drives (or the passphrase), kept in the
 * database so it is still there the next time it is opened, on this PC
 * or another. One at a time: setting one replaces the last. offer_root:
 * a whole backup root that could not be found was restored somewhere
 * else, so once it is all back the window offers to back up that folder
 * as the root from now on (bd_source_relocate). get gives BD_ERR_NOT_FOUND
 * when none waits; free what it filled with bd_restore_pending_free.
 * clear also forgets which files that restore found already there. */
typedef struct {
    int64_t source_id;  /* 0: every backup root */
    char *rel_prefix;   /* "" for all of it */
    char *dest;
    bd_restore_opts opts;
    int64_t offer_root; /* a backup root's id, or 0 */
    int64_t saved_ms;
} bd_restore_pending;
bd_status bd_restore_pending_set(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest,
                                 const bd_restore_opts *opts, int64_t offer_root);
bd_status bd_restore_pending_get(bd_catalog *cat, bd_restore_pending *out);
void bd_restore_pending_free(bd_restore_pending *p);
bd_status bd_restore_pending_clear(bd_catalog *cat);

/* Before a restore into dest: 1 when dest is inside an active backup root
 * (or is one), so what is restored there would be backed up again as new
 * files, unless it is the root of the files restored put back at their
 * own place (source_id that root, flat: its files go straight into dest);
 * 2 when dest is inside a drive's BRODALF folder, among the copies. *what
 * gets that root's or that folder's path (free it), or NULL. 0: neither. */
int bd_restore_dest_check(bd_catalog *cat, int64_t source_id, const char *dest, char **what);

/* Whether a restore fits where it goes, asked before it starts: what the
 * files it would restore take (bytes_needed: those with a copy on a drive
 * and nothing where they go, or with keep_both anything but what is known
 * to be there; version_id > 0 for one version, as bd_restore_version) and
 * the free space at dest_root, or at the nearest folder above it that is
 * there (bytes_free; -1 if it cannot be read). A restore that does not
 * fit stops once the disk is full, with an error that says so; nothing
 * there is overwritten either way. */
bd_status bd_restore_room(bd_catalog *cat, int64_t source_id, const char *rel_prefix, const char *dest_root,
                          const bd_restore_opts *opts, int64_t version_id, int64_t *bytes_needed, int64_t *bytes_free);
/* The free space bd_restore_room gives as bytes_free for path, without
 * planning the restore: for a caller that has the bytes needed from its
 * own plan (the step bytes of bd_restore_plan_counts with the same
 * arguments add up to bytes_needed). */
int64_t bd_free_space_at(const char *path);

/* ---- Ghost tree queries ---------------------------------------------- */

/* What a file's copies are worth. Only the first and BD_STATE_OFFLINE say
 * that its contents now are backed up: a drive that counts holds them. */
typedef enum {
    BD_STATE_AVAILABLE = 0,    /* backed up, and a drive plugged in has it */
    BD_STATE_AVAILABLE_OLDER,  /* changed since: only an older version can be restored, from a drive plugged in */
    BD_STATE_OFFLINE,          /* backed up, on drives not plugged in (folders: some file in it is) */
    BD_STATE_NO_COPY,          /* no version of it has a good copy */
    BD_STATE_BAD,              /* the copy on connected storage is missing, damaged or could not be read */
    BD_STATE_DELETED,          /* gone from the source folder, copies still tracked */
    BD_STATE_PARTIAL,          /* folders only: some files inside are available */
    /* No drive holds a copy of the current version (nor, with no copy of
     * it, of any version); an extra place does. Copies there never count
     * (critique 0.23.0, U42). Folders: no file inside is on a drive. */
    BD_STATE_PLACE_ONLY,
    /* Its contents now are on drives, but on none that counts: marked lost
     * or broken, wiped, failing, not checked yet, or on the files' own disk. */
    BD_STATE_NOT_COUNTED,
    /* Changed since its backup: only an older version has a copy, on a
     * drive not plugged in or in an extra place. */
    BD_STATE_CHANGED,
    /* Files: no copy of its own can be read, but another file with the same
     * contents has one, which a restore takes (bd_same_contents). */
    BD_STATE_SAME,
    BD_STATE_COUNT
} bd_node_state;

const char *bd_node_state_name(bd_node_state state);

typedef struct {
    int64_t source_id;
    const char *name;
    const char *path;
    bd_node_state state;     /* as for folders */
    int64_t files_total;     /* live files in the source */
    int64_t files_available;
    int64_t files_older_only; /* of files_available, those only an older version of is on a plugged-in drive (W8) */
    const char *offline_media_label; /* a drive to plug in: OFFLINE, or NOT_COUNTED with none plugged in */
    int64_t bytes_total;     /* size of the current version of every live file */
    int active;              /* 0: no longer backed up (bd_source_set_active) */
    int missing;             /* the last scan could not find it: ask where it is now, or offer to restore it */
    int64_t last_scan_ms;
    /* Where its files' copies are: the drives and extra places holding a
     * good copy of the current version of any live file in it, names
     * sorted, ", " between them ("" if none; a drive marked lost or broken
     * is named only while it is plugged in), and those of them plugged in
     * now. */
    const char *copies_on;
    const char *copies_on_plugged;
    int64_t files_backed_up; /* live files with a good copy of the current version on a drive that counts */
    int64_t files_not_counted; /* live files whose contents now are on drives, but on none that counts (BD_STATE_NOT_COUNTED) */
    /* missing, but the folder is there: so many of its files were not
     * (bd_scan_stats.roots_emptied). 0 when the folder could not be found. */
    int64_t files_gone;
    int64_t files_new_there; /* ... and so many files there are not known (bd_root_replaced) */
    int other_disk;          /* missing, but the folder is there, on another disk than the root's (BD_ROOT_OTHER_DISK) */
    /* The user said it is on a disk that is usually unplugged: while it
     * cannot be found, scans skip it without asking (bd_source_wait_for_disk). */
    int wait_for_disk;
    /* wait_for_disk and missing, but the disk or share it is on is there:
     * its folder was renamed or moved, so it does not wait and the user is
     * asked where it is now (U205). */
    int disk_there;
    /* Not active: when it was stopped; 0 if that is not known (stopped
     * before 0.24.0) (critique 0.23.0, U148). */
    int64_t stopped_ms;
} bd_source_info;

typedef struct {
    int64_t node_id;
    int64_t source_id;
    int is_dir;
    const char *name;
    const char *rel_path;
    int64_t size;
    bd_node_state state;     /* folders: AVAILABLE (every file inside is), PARTIAL (some are); else, for some file
                                inside: AVAILABLE_OLDER, OFFLINE, NOT_COUNTED, CHANGED, PLACE_ONLY, the first
                                of these that fits; or NO_COPY */
    int version_no;          /* 1-based number of the current version */
    int version_count;
    int64_t files_total;     /* folders only: live files inside, at any depth */
    int64_t files_available; /* folders only */
    int64_t files_older_only; /* folders only: of files_available, those only an older version of is on a plugged-in drive
                                 (critique 0.25.0, W8) */
    const char *offline_media_label; /* a drive to plug in: OFFLINE and CHANGED, or NOT_COUNTED with none plugged in */
    int64_t mtime_ns;        /* files: the current version's time; folders: as last scanned; 0 if not known */
    /* Where its copies are, so a database opened on a PC without the files
     * still says where each one is: the drives and extra places holding a
     * good copy of the current version (folders: of any file inside, or of
     * any file at all in a deleted folder), names sorted, ", " between
     * them, "" if none. A drive marked lost or broken is named only while
     * it is plugged in. */
    const char *copies_on;
    const char *copies_on_plugged; /* those of them plugged in now, the same way */
    const char *older_on;    /* files with no good copy of the current version: where the older one is that a restore
                                gives; "" if none */
    int64_t files_backed_up; /* files inside (a file: itself, 0 or 1) with a good copy of the current version on a drive that counts */
    int64_t files_not_counted; /* ... whose contents now are on drives, but on none that counts */
    int64_t subfolders;      /* folders: how many folders are directly in it, deleted ones too */
    /* Files: no scan has read it as it is now, and why (bd_files_unread);
     * folders: BD_UNREAD_FAILED when the last scan could not list it. One
     * left out: BD_UNREAD_MISSING when it never came to this PC, else 0. */
    bd_unread_why unread;
    /* Files the last scan found online-only (a cloud file not on this PC):
     * 1 never read, 2 changed in the cloud since its last backup, so the
     * newest version is not backed up (bd_risk_info.online_only). */
    int online_only;
    /* Files: the last scan found Windows encrypts it (EFS), so its copies
     * on a drive that is not encrypted are not encrypted, unless it is in
     * a folder set to be encrypted. */
    int efs;
    /* Files with holes (empty ranges that take no room, as in a virtual
     * disk): how much of it is data, as the last scan found it; -1 when it
     * has none. Its copies leave the holes out where the drive keeps them
     * (not on FAT32 or exFAT). */
    int64_t data_bytes;
    /* BD_STATE_DELETED, but left out by a skip rule and still in its
     * folder (a folder: every deleted file in it is, or the last scan found it
     * left out): on this PC, not backed up (fix check 0.24.0, U142). One that
     * was never backed up has a node_id below 0, no children, no copies and
     * no files_total: nobody looked into it. bd_left_out_why_get says why. */
    int left_out;
} bd_node_info;

typedef struct {
    int64_t version_id;      /* for bd_restore_version */
    int version_no;
    int is_current;
    const char *hash;
    int64_t size;
    int64_t mtime_ns;
    int64_t first_seen_ms;
    int64_t media_id;        /* 0 if this version has no copy */
    const char *media_label;
    const char *path_on_media;
    const char *copy_state;  /* "ok", "missing", "bad" (it reads, but not as written), "unreadable" */
    int connected;
    int64_t last_check_ms;
    int encrypted;           /* the copy is encrypted: its drive is, or its folder is set to be */
    const char *media_location; /* where that drive is kept; "" if not set */
    int media_lost;          /* that drive was marked lost or broken: the copy no longer counts */
    int read_back;           /* the copy has been read back from the drive and its checksum found right
                                since it was written; 0: not yet (bd_media_verify_unread reads those) */
    int test_failed;         /* that drive failed the drive test: its copies do not count, and are read last */
    int same_disk;           /* that drive is on the same disk as the file's backup root: the copy does not count
                                (critique 0.25.0, 41) */
    int uncounted;           /* that drive does not count by its disk (bd_media_info.uncounted), 0 when it does */
    int changed_unread;      /* is_current: the last version a scan read, but the file changed since and none could
                                read it (in use, no permission, or online only), so it is an older one */
    int extra_place;         /* in an extra place: the copy does not count */
} bd_copy_info;

/* What a drive says about itself, read whenever it is plugged in. Strings
 * are "" and numbers -1 when unknown. SMART data needs a drive and
 * connection that pass it through: many USB enclosures do not, and some
 * drives only answer when BRODALF runs as administrator (note says why). */
typedef struct {
    char vendor[64];
    char model[128];
    char serial[128];
    char firmware[32];
    char bus[32];            /* "USB", "SATA", "NVMe", ... */
    int64_t disk_bytes;      /* the whole disk, not just this volume */
    char volume_name[64];
    char volume_serial[40];  /* "1A2B-3C4D" (Windows), the file system UUID (Linux) */
    char filesystem[32];
    int smart;               /* 1 when health data was read */
    char health[16];         /* "good", "warning", "failing", or "" */
    int temperature_c;
    int64_t power_on_hours;
    int64_t power_cycles;
    int64_t reallocated_sectors;
    int64_t pending_sectors;
    int64_t uncorrectable_sectors;
    int percent_used;        /* SSD wear, 0-100+ */
    char note[160];
    /* Windows: the disk says its own write cache is on and that it cannot
     * be told to write it out, so a flush may leave the last writes in it.
     * Not kept in the database: warned of when the drive is set up or
     * plugged in. */
    int cache_no_flush;
    /* The physical disk as it is plugged in now (Windows: its disk number
     * and size; Linux: its parent block device, the one under LVM, LUKS or
     * RAID too, then '@' and the volume's own), to tell two volumes of one
     * disk that says no serial number from two disks while both are
     * plugged in. Changes when it is plugged in again; not kept. "" unknown.
     * Read also when the disk says nothing else about itself (the reading
     * then returns -1). */
    char disk_now[96];
    /* What lasts about the whole disk when it says no serial number: its
     * partition table's own ID (Windows: the MBR disk signature or the GPT
     * disk GUID; Linux: udev's ID_PART_TABLE_UUID), with the disk's size,
     * as "mbr:1A2B3C4D/<bytes>" or "gpt:<guid>/<bytes>". The same for every
     * partition of one disk, plugged in together or not (critique 0.25.0,
     * 4). "" when the disk has no partition table or it cannot be read. */
    char disk_id[96];
    /* The drive is in a virtual disk file (Windows: a VHD or VHDX; Linux: a
     * file mounted through a loop device): the disk named is the one that
     * holds the file. Not kept. */
    int virtual_file;
    /* How many partitions that can hold files the disk has: 0 not known. Not
     * kept. A volume with another number on a drive's disk is that drive,
     * formatted, when it is the only one there. */
    int partitions;
} bd_drive_hw;

typedef struct {
    int64_t media_id;
    const char *label;
    const char *last_root;   /* where it was last seen, e.g. "E:\" */
    int connected;
    int64_t total_bytes;     /* 0 if unknown */
    int64_t free_bytes;      /* as last read: when plugged in, and before and after each backup */
    int64_t space_ms;        /* when the space was last read; 0 if never */
    int64_t last_seen_ms;
    int64_t copies;          /* copies BRODALF has recorded on it, not those known missing */
    int64_t copies_damaged;  /* of those, found damaged when last checked (bytes_held leaves them out) */
    int64_t copies_unreadable; /* of those, could not be read when last checked (nor in bytes_held) */
    int encrypted;
    const char *location;    /* where it is kept, e.g. "Box A"; "" if not set */
    const bd_drive_hw *hw;   /* last hardware reading, NULL if none */
    int64_t hw_read_ms;
    int64_t added_ms;
    /* The oldest good copy on it by when it was last fully checked (or
     * written, if never checked); 0 if it holds no copies. */
    int64_t oldest_check_ms;
    /* The oldest good copy on it never read back since it was written, by
     * when it was written; 0 if every good copy was read back. */
    int64_t oldest_unread_ms;
    int check_due;           /* older than the check_days option, or it holds a good copy never
                                read back that was written 7 days ago (check_days if less) */
    int64_t lost_ms;         /* when it was marked lost or broken; 0 if not (bd_media_mark_lost) */
    const char *lost_why;    /* "lost" or "broken"; "" if not */
    int64_t bytes_held;      /* size of the good copies on it */
    int64_t reserve_bytes;   /* kept free on it for the catalog's copies (reserve_mb) */
    int secondary;           /* an extra place for starred files (bd_place_add) */
    int64_t limit_bytes;     /* an extra place: most it takes of starred files; 0 no limit */
    int hide_names;          /* file and folder names on it are hidden (BD_MEDIA_HIDE_NAMES) */
    /* Its copies do not count toward the copies you want: 1 it is on the
     * same physical disk as a backup root (a partition of the PC's own
     * disk), so one disk failure would lose both: its copies of that
     * root's files do not count, those of other roots do (same_disk_roots);
     * 2 its health data says
     * the disk is failing; 3 its ID turned up on another disk too, as when
     * it is cloned, or it is an older copy of itself (bd_media_suspect),
     * until a check of every copy on it;
     * 4 it failed a drive test: it holds less than it says (bd_drive_test_read);
     * 5 its disk was found without its copies: no BRODALF folder, or none
     * of them in it (bd_media_note_wiped), until it is set up again;
     * 6 its files were replaced, as ransomware does (hit), until a check of
     * every copy on it: nothing is written to it.
     * 7 its disk was found, and its BRODALF folder was moved or renamed on
     * it (moved_from), until that is back;
     * 8 a disk was found without its copies that looks like its own and says
     * too little to be sure (maybe_wiped 2), until the drive turns up.
     * 0 they count. As last read: a drive's disk when it was last plugged
     * in, a root's disk at the last scan that found the root (kept in the
     * catalog, so a later run knows it without scanning). */
    int uncounted;
    /* Why uncounted 3 (bd_media_suspect): 1 on two disks at once, 2 on
     * another disk than before, 3 an older copy of itself; 0 no such. */
    int suspect;
    /* Another drive on the same physical disk (two partitions of one disk):
     * its label, "" if none, and its id, 0 if none; the one set up first
     * when there are more. Copies on both count as one. A drive whose
     * same_disk_id is less than its own was set up after that one, so a
     * backup to it adds no copy that counts for files that one holds. */
    const char *same_disk_as;
    int64_t same_disk_id;
    /* 1 when that is told only by a volume serial number the two share
     * (no disk serial number, and never seen plugged in together): one
     * disk, or a disk and a sector-by-sector copy of it. */
    int same_disk_volume_only;
    /* A drive marked lost or broken on the same physical disk as this one,
     * which is not marked: if that disk went, so did this drive, whose
     * copies still count until it is marked too (critique 0.25.0, W2). By
     * name; "" none. */
    const char *same_disk_lost_as;
    /* A drive set up before this one that it may share a physical disk with:
     * their disks have the same partition table ID but not the same serial
     * number, as one disk has in two USB cases, or a disk and its clone.
     * Their copies count as two places until both are plugged in at once,
     * which tells. By name; "" none. */
    const char *maybe_same_disk_as;
    /* 1: the folder it was last seen at is there without its copies,
     * and the disk there says nothing that tells whether it is this drive,
     * wiped, or another one, or none (a folder a disk is mounted at). Its
     * copies still count. As bd_media_note_wiped last looked.
     * 2: a disk that may well be it is (maybe_there 1), or was, at maybe_at
     * without its copies, and says too little to be sure: they do not count
     * (uncounted 8).
     * 3: the person said of each such disk that it is another one: they count
     * once the drive itself was plugged in (uncounted 10). */
    int maybe_wiped, maybe_there;
    const char *maybe_at; /* "" when maybe_wiped is 0 or 3 */
    /* 1: its BRODALF folder was found on its disk as moved_from (uncounted
     * 7): moved back to moved_to, the drive is known again, and its copies
     * count. */
    int moved;
    const char *moved_from, *moved_to; /* "" when moved is 0 */
    /* 1: found wiped (uncounted 5, or 2 or 4 when that is said first), until
     * it is set up again or turns up. wiped_place_of: another drive of
     * yours at the folder it was found wiped at, there since ("" none), so
     * it cannot be set up again there; wiped_set_up_new 1: that is its own
     * disk, set up as a new drive, so this one is gone for good: mark it
     * lost. */
    int wiped;
    /* 1: many of its copies were found gone with other files beside them,
     * bigger, or with other contents, as ransomware leaves them (uncounted
     * 6, or 5 when none of them is left and its ID file is gone too).
     * Nothing is written to the drive until bd_media_check read every copy
     * on it, or it was set up again. */
    int hit;
    /* 1: it gave read errors, and no check read every copy on it since. Its
     * other copies count, but it is not to be relied on: bd_suggest_drive
     * passes over it. */
    int read_errors;
    const char *wiped_place_of;
    int wiped_set_up_new;
    /* With uncounted 1: the backup roots (backed up, not stopped) on its
     * disk, by name, ", " between them; its copies of their files do not
     * count. same_disk_all_roots is 1 when that is every root, so none of
     * its copies count. "" and 0 otherwise. */
    const char *same_disk_roots;
    int same_disk_all_roots;
    /* Its disk, as last read, says no serial number and has no partition
     * table ID (bd_drive_hw.disk_id): a drive on another partition of it
     * cannot be told from one on another disk unless the two are plugged
     * in together (critique 0.25.0, 4). */
    int disk_untold;
    /* On a RAM disk (Linux tmpfs, a Windows RAM disk), as its folder is
     * now: nothing on it outlasts a restart, so it is never suggested to
     * back up to. */
    int ram_disk;
    /* Its last drive test (bd_drive_test_get): BD_DRIVE_TEST_NONE,
     * _WAITING (test data on it waits to be read back), _PASSED, _FAILED. */
    int drive_test;
    /* Good copies on it never read back since they were written (0 when
     * totals were skipped), and the oldest real read-back of a good copy
     * (last_full_check_ms only, never a write time; 0 if none was read
     * back). oldest_check_ms above falls back to the write time. */
    int64_t copies_unread;
    int64_t oldest_read_back_ms;
    /* When every copy on it was last looked for by name and size: at each
     * backup to it, at each check of every copy, and as it is plugged in when
     * its folders take no time to list. What was deleted there by hand since
     * still counts. 0: never. looked_since_plugged: that was since it was
     * plugged in now, or since this database was opened with it. */
    int64_t looked_ms;
    int looked_since_plugged;
} bd_media_info;

/* Read make, model, serial and SMART data for the disk holding root. 0 on
 * success (even if only some fields could be read), -1 if nothing is known
 * (not Windows, a network share, or the disk refused every query). */
int bd_drive_hw_read(const char *root, bd_drive_hw *out);

typedef int (*bd_media_fn)(void *ctx, const bd_media_info *info);
bd_status bd_list_media(bd_catalog *cat, bd_media_fn fn, void *ctx);

/* One drive's row, as bd_list_media gives it; BD_ERR_NOT_FOUND if the
 * catalog has no such drive. totals 0 skips the sums over its copies, which
 * on a big catalog take most of the time: copies, bytes_held,
 * oldest_check_ms and oldest_unread_ms are then 0 and check_due 0. */
bd_status bd_media_get(bd_catalog *cat, int64_t media_id, int totals, bd_media_fn fn, void *ctx);

/* Every drive's row as bd_list_media gives it, without those sums (as
 * bd_media_get with totals 0), for a caller that needs only their names
 * and states. */
bd_status bd_list_media_light(bd_catalog *cat, bd_media_fn fn, void *ctx);

typedef int (*bd_source_fn)(void *ctx, const bd_source_info *info);
typedef int (*bd_node_fn)(void *ctx, const bd_node_info *info);
typedef int (*bd_copy_fn)(void *ctx, const bd_copy_info *info);

bd_status bd_list_sources(bd_catalog *cat, bd_source_fn fn, void *ctx);
/* When the backup root scanned longest ago was scanned, of those backed up
 * and there at their last scan: what is known of the files, what a backup
 * copies and how many copies each has, is as of then. 0 when none was. */
int64_t bd_oldest_scan_ms(bd_catalog *cat);

/* The backup roots by name, place and state, without what bd_list_sources
 * works out from every file in them: files_available, files_older_only,
 * files_backed_up and bytes_total are 0, state BD_STATE_NO_COPY, and
 * copies_on and copies_on_plugged ""; files_total is there only for a root
 * that is stopped or missing, and 0 for any other. For a caller that looks
 * a root up. */
bd_status bd_list_source_rows(bd_catalog *cat, bd_source_fn fn, void *ctx);

/* How many backup roots the catalog has, without the totals that
 * bd_list_sources works out for each. */
bd_status bd_count_sources(bd_catalog *cat, int64_t *count);
/* A root's live files, and of those the ones a restore can give back:
 * those with a good copy of any version on a drive or extra place not
 * marked lost or broken, plugged in or not. */
bd_status bd_source_restorable(bd_catalog *cat, int64_t source_id, int64_t *files, int64_t *restorable);

/* A number that grows with every change written to the catalog (as
 * bd_catalog_unsaved counts them); the same number twice means nothing was
 * written in between. Which drives are plugged in is not a change. */
int64_t bd_catalog_changes(bd_catalog *cat);

/* Children of a folder; parent_node_id 0 lists the top of the source.
 * Folders come first, then files, each sorted by name. */
bd_status bd_list_children(bd_catalog *cat, int64_t source_id, int64_t parent_node_id, bd_node_fn fn, void *ctx);

/* The same for many folders of a root, one after another, as when the
 * whole tree is shown: what is in each folder is worked out once for all of
 * them. bd_tree_children gives the same entries as bd_list_children (but
 * subfolders, 0 here); they and their texts are good until
 * bd_tree_list_free, and the tree has to be open until then. The database
 * must not change while a tree is open. */
typedef struct bd_tree bd_tree;
typedef struct { bd_node_info *v; size_t n; } bd_tree_list;
bd_status bd_tree_open(bd_catalog *cat, int64_t source_id, bd_tree **out);
bd_status bd_tree_children(bd_tree *t, int64_t parent_node_id, bd_tree_list *out);
void bd_tree_list_free(bd_tree_list *l);
void bd_tree_close(bd_tree *t);

/* Found also when typed in other letter case where names ignore it
 * (Windows), or in another Unicode form (Café typed, Cafe + U+0301 kept),
 * when one file or folder fits. Of a file and a folder that had the name
 * one after the other, the file. */
bd_status bd_find_node(bd_catalog *cat, int64_t source_id, const char *rel_path, int64_t *out_node_id);
/* rel_path as the catalog spells it (bd_find_node's matching); NULL if no
 * one file or folder fits. malloc'd. */
char *bd_node_spelling(bd_catalog *cat, int64_t source_id, const char *rel_path);
/* Where a file or folder that is not at rel_path any more went, when a scan
 * found it moved or renamed from there (U183): as "<root name>/<path>",
 * malloc'd, with *node_id (may be NULL) the file now there, or 0 for a
 * folder; NULL if nothing moved from there. source_id 0
 * takes rel_path as "<root name>/<path>". Only the place a file was last
 * moved from is known. *moved_ms (may be NULL): when the scan found it
 * moved, 0 if not known (found before 0.24.0). */
char *bd_moved_to(bd_catalog *cat, int64_t source_id, const char *rel_path, int64_t *node_id, int64_t *moved_ms);

/* Files deleted from their folder since BRODALF last saw them, backed up or
 * not, most recently seen first. Nothing leaves the catalog by itself: the
 * user either acknowledges them (they stay listed, with the drives still
 * holding them) or asks to forget them. Restore them with bd_restore_ex and
 * deleted_only set. source_id 0 means every root; new_only lists only the
 * ones not acknowledged yet. */
typedef struct {
    int64_t node_id;
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    int64_t size;
    int64_t last_seen_ms;    /* the last scan that still found it */
    const char *drives;      /* names of the drives holding a good copy, ", " between them; "" if none.
                                Drives marked lost or broken are left out: nothing comes back from them */
    int connected;           /* one of them is plugged in */
    const char *drives_plugged; /* those of them plugged in now, the same way; "" if none */
    int backed_up;           /* its last version has a good copy on a drive that counts */
    int acknowledged;        /* the user has seen it (bd_deleted_ack) */
    /* When no drive holds its last version (drives ""): the drives holding
     * a good copy of an older version, which a restore brings back, ", "
     * between them; "" if none, or when drives is not "". */
    const char *older_drives;
    /* 1: not deleted from its folder, but left out by a skip rule (it is
     * still there and no longer backed up), U142. */
    int left_out;
    /* No drive holds a good copy of any version, but copies of it were
     * found damaged or missing: backed up once (critique 0.26.0, 60). */
    int copies_bad;
    /* The same of its last version alone, while an older one has a good copy. */
    int last_bad;
    /* With either: the drives that were not gone through for it yet, and may
     * hold it (bd_gone_places); "" when it is certain that none does. */
    const char *maybe_on;
    /* It changed after a scan last read it, and none could read it before it
     * was gone: what the drives hold is an older version (older_drives). */
    int last_unread;
    /* When drives and older_drives are both "": the drives marked lost or
     * broken that hold a good copy of any version, ", " between them; "" if
     * none. bd_media_found brings those copies back. */
    const char *lost_drives;
    /* When drives is "": another file whose copy holds the same contents,
     * and the drives it is on (bd_same_contents): a restore takes them from
     * there. Both "" if none. */
    const char *same_as, *same_drives;
    /* A restore can bring it back, now or once a drive is plugged in (or
     * found): one of drives, older_drives, same_drives and lost_drives is
     * not "". */
    int restorable;
    /* 1: what drives (or older_drives) names is another disk with a drive's ID
     * (bd_list_other_disks), and no drive has it: that disk is to be kept, and
     * the file not to be forgotten. */
    int other_disk_only;
} bd_deleted_info;
typedef int (*bd_deleted_fn)(void *ctx, const bd_deleted_info *info);
/* fn may be NULL to only count; *count may be NULL. */
bd_status bd_list_deleted(bd_catalog *cat, int64_t source_id, int new_only, bd_deleted_fn fn, void *ctx, int64_t *count);
/* Mark a deleted file as seen, or every deleted file under a folder (the
 * folder deleted too, or still there); node_id 0 marks every deleted file.
 * They stay in the catalog. A file that comes back stops being deleted. */
bd_status bd_deleted_ack(bd_catalog *cat, int64_t node_id);
/* The same; *marked gets how many files were not marked before. */
bd_status bd_deleted_ack_count(bd_catalog *cat, int64_t node_id, int64_t *marked);
/* Forget a deleted file (or a deleted folder and everything in it): the
 * catalog stops tracking it and its copies. The copies stay on the drives;
 * BRODALF never deletes anything there. node_id 0 forgets every deleted
 * file. BD_ERR_INVALID if the file is not deleted. *forgotten may be NULL. */
/* How many of the deleted files of source_id (0: any) and rel_prefix that a drive has came encrypted with a change of many files,
 * and were cleared away since (bd_scan_stats.files_junk): no restore but one of the deleted files has them, and none
 * asks about them. */
bd_status bd_deleted_junk(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t *files);
bd_status bd_deleted_forget(bd_catalog *cat, int64_t node_id, int64_t *forgotten);
/* How many files forgotten since, that a drive had, were in source_id (0: any) and rel_prefix at before_ms (as
 * in bd_restore_opts): a restore to that date does not have them. */
typedef struct {
    int64_t files, sealed; /* sealed: of files, those with encrypted copies alone, which nobody finds by hand */
    int64_t last_ms;       /* when the last of them was forgotten */
    char dir[600];         /* "<root name>/<path>": the folder most of them were in, */
    int more_dirs;         /* and whether others were too */
} bd_forgotten;
bd_status bd_forgotten_get(bd_catalog *cat, int64_t source_id, const char *rel_prefix, int64_t before_ms, bd_forgotten *out);
/* 1 if the deleted file node_id has good copies, and every one of them
 * (of any version, on a drive not marked lost or broken) is encrypted or on
 * a drive that hides names: once forgotten, nothing names it there, so
 * BRODALF can no longer find or restore it (critique 0.25.0, 48). 0 if
 * not, or it has no copy. */
int bd_deleted_sealed_only(bd_catalog *cat, int64_t node_id);

/* Every version of a file and every copy of each version. */
bd_status bd_list_copies(bd_catalog *cat, int64_t node_id, bd_copy_fn fn, void *ctx);

/* ---- Starred files and extra places ------------------------------------ */

/* Star a file or folder (rel_path "" stars a whole backup root). Starred
 * files go to the drives like every file, and also to the extra places
 * (bd_place_add): a Dropbox or OneDrive folder on this PC, a network
 * share, any folder. A starred folder covers everything in it, now and
 * later. BRODALF talks to no cloud service: the folder's own app syncs it. */
bd_status bd_star_set(bd_catalog *cat, int64_t source_id, const char *rel_path, int on);
/* 1 if rel_path is starred itself, 2 if a folder above it is, 0 if not. */
int bd_starred(bd_catalog *cat, int64_t source_id, const char *rel_path);

/* A starred file or folder, or one set to be encrypted. */
typedef struct {
    int64_t source_id;
    const char *source_name;
    const char *rel_path;    /* "" the whole backup root */
    int is_dir;
    int found;               /* still in the catalog (a renamed folder is not) */
    int64_t files;           /* live files it covers */
    int64_t bytes;
    int64_t added_ms;
} bd_mark_info;
typedef int (*bd_mark_fn)(void *ctx, const bd_mark_info *info);
bd_status bd_list_stars(bd_catalog *cat, bd_mark_fn fn, void *ctx);
/* The stars that match nothing now (U164): a starred file or folder that
 * is no longer in the catalog, in a backup root still backed up and found
 * at the last scan; renamed or moved where the star could not follow it,
 * or deleted. Its files go to no extra place. found is 0, files and bytes
 * are 0; *count (may be NULL) gets how many there are. */
bd_status bd_list_stars_lost(bd_catalog *cat, bd_mark_fn fn, void *ctx, int64_t *count);
/* Live starred files in all. */
bd_status bd_starred_totals(bd_catalog *cat, int64_t *files, int64_t *bytes);

/* Add a folder as an extra place for starred files. Like a drive it gets
 * BRODALF/<catalog id>/ with plain copies in their folders (and the
 * catalog's own copy), but its copies never count toward the copies you
 * want: it is a second line, for the files that matter most. label must
 * say what and where it is, in at least two words and 10 characters
 * ("Dropbox folder on the laptop"). limit_bytes > 0: copy starred files
 * there only up to that much in all, so a small free account does not
 * fill up; 0: no limit. flags may be BD_MEDIA_ENCRYPTED to encrypt every
 * copy there (a passphrase must be set and entered). */
bd_status bd_place_add(bd_catalog *cat, const char *folder, const char *label, int64_t limit_bytes, unsigned flags,
                       int64_t *out_media_id);
bd_status bd_place_set_limit(bd_catalog *cat, int64_t media_id, int64_t limit_bytes);

/* How an extra place stands for the starred files, from the catalog. */
typedef struct {
    int64_t starred_files, starred_bytes;   /* every live starred file */
    int64_t have_files, have_bytes;         /* of those, the file as it is now is there */
    int64_t used_bytes;                     /* every good copy there, older versions included, and own_bytes */
    int64_t own_bytes;                      /* of that, BRODALF's own files: the copies of the database (each names
                                               every file in every backup root), its lists and the program */
    int64_t next_db_bytes;                  /* room the next backup there keeps for one more copy of the database */
    int64_t limit_bytes;                    /* 0: no limit */
    int64_t waiting_files, waiting_bytes;   /* the next backup to it would copy these */
    int64_t over_limit_files;               /* starred files that would not fit under the limit (not in waiting_*) */
    int64_t over_limit_bytes;
    /* Starred files under the limit that its disk has no room for, past
     * what is kept free there (not in waiting_*; critique 0.23.0, U21). */
    int64_t no_room_files, no_room_bytes;
    int64_t free_bytes;                     /* now when plugged in, else as last seen; -1 unknown */
    int64_t keep_free_bytes;                /* kept free there for BRODALF's own next files */
    int64_t locked_files;                   /* of waiting_files, those that need the passphrase, which is not entered:
                                               they wait for it too (critique 0.26.0, 54) */
} bd_place_status;
bd_status bd_place_status_get(bd_catalog *cat, int64_t media_id, bd_place_status *out);
/* The same, and fn gets the node id of each starred file past the limit
 * (over 1; bd_backup_wont_fit). */
bd_status bd_place_status_each(bd_catalog *cat, int64_t media_id, bd_place_status *out, bd_wont_fit_fn fn, void *ctx);

/* ---- Encrypting chosen folders ------------------------------------------ */

/* Set a file or folder (rel_path "" a whole backup root) to be encrypted
 * on every drive and extra place it is copied to, also the ones that are
 * not encrypted drives. Needs a passphrase (bd_catalog_set_passphrase);
 * backups then need it entered. Names stay readable: a copy is
 * <name>.bdenc. Copies written before stay as they are, since nothing on
 * a drive is overwritten or deleted; new copies and new versions are
 * encrypted. Turning it off makes the next new copies plain. */
bd_status bd_encrypt_path_set(bd_catalog *cat, int64_t source_id, const char *rel_path, int on);
/* 1 set itself, 2 a folder above it is, 0 not. */
int bd_encrypt_marked(bd_catalog *cat, int64_t source_id, const char *rel_path);
bd_status bd_list_encrypt_paths(bd_catalog *cat, bd_mark_fn fn, void *ctx);

typedef struct {
    int64_t files, bytes;        /* live files set to be encrypted */
    int64_t sealed_copies;       /* good copies of them as they are now that are encrypted (drives marked lost or
                                    broken left out) */
    int64_t plain_copies;        /* plain files of theirs still on drives and extra places, written before they were set
                                    or moved there: of every version, of deleted files, and on drives marked lost or
                                    broken too, as last known (critique 0.26.0, 15, 16) */
    int64_t files_waiting;       /* with no encrypted copy anywhere yet (drives marked lost or broken left out) */
    int64_t bytes_per_second;    /* how fast this PC encrypts (bd_crypto_speed) */
    int64_t files_plain_only;    /* of files_waiting, those whose copies are plain copies made before they were set:
                                    those stay, and no encrypted copy takes their place on that drive until the
                                    file changes; the rest get one at the next backup (critique 0.25.0, 29) */
    int64_t plain_older;         /* of plain_copies, those of earlier versions and of deleted files */
    int64_t plain_lost;          /* of plain_copies, those on drives marked lost or broken */
} bd_encrypt_stats;
bd_status bd_encrypt_stats_get(bd_catalog *cat, bd_encrypt_stats *out);
/* The drives and extra places that hold those plain copies, readable by
 * anyone who has the drive: each once, by name, with how many (critique
 * 0.25.0, 29); together plain_copies. Those marked lost or broken come
 * last. Nonzero from fn stops. */
typedef struct {
    const char *label;
    int extra_place;
    int64_t copies;
    int64_t older;               /* of copies, those of earlier versions and of deleted files */
    const char *lost_why;        /* "lost" or "broken"; NULL while it is in use */
    int64_t media_id;
} bd_plain_on;
typedef int (*bd_plain_copies_fn)(void *ctx, const bd_plain_on *on);
bd_status bd_encrypt_plain_media(bd_catalog *cat, bd_plain_copies_fn fn, void *ctx);
/* The same for one file, or for all in one folder (is_dir; rel_path "" the
 * whole backup root). Copies of files no longer tracked are not among them. */
bd_status bd_encrypt_plain_media_in(bd_catalog *cat, int64_t source_id, const char *rel_path, int is_dir, bd_plain_copies_fn fn,
                                    void *ctx);

/* Files Windows itself encrypts (EFS), as the last scans found them: live
 * files of the backup roots still backed up (source_id 0: all of them).
 * not_sealed: of those, the ones outside folders set to be encrypted
 * (bd_encrypt_path_set), whose copies on a drive that is not encrypted
 * are not encrypted, so anyone who has the drive can read them. */
bd_status bd_efs_files(bd_catalog *cat, int64_t source_id, int64_t *files, int64_t *not_sealed);

/* How many bytes a second this PC encrypts, measured once (about a
 * quarter of a second) and then remembered. Encrypting runs beside the
 * writes to the drive, so it costs at most this; reading back to check
 * and restoring decrypt at about the same speed. 0 if unknown. */
int64_t bd_crypto_speed(void);
/* What encrypting bytes worth of files means for time and space on this
 * PC, as a few sentences for the app to show beside the choice. */
void bd_encrypt_cost_text(int64_t bytes, char *out, size_t cap);

/* ---- Drive status ---------------------------------------------------- */

/* Where a drive stands, from the catalog alone (the drive need not be
 * plugged in). Sizes are of the file as it is now. */
typedef struct {
    int64_t files_current;      /* the file as it is now is on this drive */
    int64_t bytes_current;
    int64_t files_behind;       /* changed since: only an older version is on it */
    int64_t bytes_behind;
    int64_t files_not_here;     /* no version of the file is on it */
    int64_t bytes_not_here;
    /* Files of stopped backup roots, in none of the three above: they are
     * not backed up any more, so not owed to any drive (critique 0.23.0,
     * U115). */
    int64_t files_stopped;
    int64_t bytes_stopped;
    int64_t deleted_kept;       /* files deleted from their folder whose last version is on it */
    int64_t old_versions;       /* copies on it of versions that are no longer the file as it is now */
    int64_t old_bytes;
    int64_t copies_bad;         /* missing or damaged when last checked */
    int64_t copies_unreadable;  /* could not be read when last checked; not in copies_bad, and like them no good copies */
    int64_t copies_unreadable_old; /* of those, of older versions or deleted files: no backup writes them again */
    int read_errors;            /* bd_media_info.read_errors */
    int64_t copies_never_read;  /* good copies never read back since they were written */
    int64_t last_backup_ms;     /* when the last backup to it started; 0: never */
    int64_t last_backup_end_ms; /* 0: it never finished (BRODALF closed during it) */
    char last_backup_status[16];/* "done", "partial", "stopped", "failed", "running"; "" never */
    int64_t last_backup_files;  /* files it copied */
    int64_t last_backup_failed;
    int64_t last_check_ms;      /* when the last check of its copies finished; 0: never */
    char last_check_kind[16];   /* "check" or "read back" */
    char last_check_status[16]; /* as last_backup_status, and "locked": nothing found wrong, but encrypted
                                   copies were not read for want of the passphrase; "unread": nothing found
                                   damaged or missing, but some copies could not be read */
    /* The newest copy of the database put on it: its revision and when
     * (0: none known; a drive plugged in now is looked at). When the last
     * try to put one there failed: when, and the revision it was to be. */
    int64_t catalog_revision;
    int64_t catalog_written_ms;
    int64_t catalog_failed_ms;
    int64_t catalog_failed_revision;
    /* 1 with catalog_failed_ms when the copy there was written after the
     * last backup ended, so it knows all that backup copied: what failed
     * was a later one, of a change such as a new passphrase. */
    int catalog_failed_later;
    /* 1 when what is encrypted on it opens only with an earlier passphrase
     * until its next backup (bd_media_opens_with_earlier): with this PC
     * lost, the passphrase of now does not open this drive. */
    int opens_with_earlier;
    /* 1 when the newest recovery key does not open it until its next
     * backup: the sheet from before is needed until then. */
    int opens_with_old_key;
    /* The revision since which the list of newest copies on it is missing
     * or behind (its write failed, or was cut short); 0 when the list there
     * is the newest (critique 0.23.0, U206). */
    int64_t list_missing_rev;
    /* Copies on it that its copy of the database does not know
     * (bd_media_copy_misses): with this PC lost, the drive alone does not
     * give them back. */
    int64_t catalog_misses;
    /* Why the last backup to it could write nothing, or not the database's
     * copy: ENOSPC (full), EROFS (read-only), EACCES or EPERM (no
     * permission); 0 when a write there worked since. And when (U62, U160). */
    int write_refused;
    int64_t write_refused_ms;
    /* Of copies_bad: the copies marked missing when the drive was set up
     * again as wiped (bd_media_erased), and not checked since; the next
     * backup puts those files on it again, but for copies_wiped_old of
     * them: older versions and deleted files, which no backup writes again
     * (critique 0.26.0, 77). */
    int64_t copies_wiped;
    int64_t copies_wiped_old;
    int64_t wiped_ms;           /* when it was last set up again as wiped; 0 never. last_check_ms
                                   counts only checks since then */
    /* Of copies_bad, not of copies_wiped: copies of older versions or of
     * deleted files, which no backup writes again (only the files as they
     * are now are backed up), and of those, the ones whose version has a
     * good copy on another drive that counts. Copies the user accepted
     * (bd_media_accept_old_bad) are in neither, nor in copies_bad. */
    int64_t copies_bad_old;
    int64_t copies_bad_old_elsewhere;
    /* Copies its last backup found already there, written by an earlier
     * run that could not record them, and took in (it copied none of them):
     * new rows of the drive's copies recorded while it ran, less those it
     * copied (critique 0.25.0, 32). */
    int64_t last_backup_adopted;
    /* Of deleted_kept: files not deleted but left out by a skip rule, still
     * in their folders (critique 0.25.0, 39). */
    int64_t left_out_kept;
} bd_media_status;

/* The damaged or missing copies of older versions (or of deleted files) on
 * the drive, which no backup writes again: no longer listed as a problem
 * (bd_media_status.copies_bad). The copies stay as they are on the drive
 * and in the database. *accepted: how many (may be NULL). */
bd_status bd_media_accept_old_bad(bd_catalog *cat, int64_t media_id, int64_t *accepted);

bd_status bd_media_status_get(bd_catalog *cat, int64_t media_id, bd_media_status *out);

/* The same without what takes reading every file: files_*, bytes_*,
 * deleted_kept, left_out_kept, old_versions, old_bytes, copies_never_read
 * and last_backup_adopted are 0. For a caller that asks for its last backup
 * and check, its database copy or its damaged copies. */
bd_status bd_media_status_light(bd_catalog *cat, int64_t media_id, bd_media_status *out);

/* Export every file in the catalog as a CSV file to open in a spreadsheet: its
 * folder, path, size, modified time (UTC), whether it was deleted from its
 * folder, how many versions BRODALF has seen, and which drives hold it as
 * it is now. UTF-8 with a byte order mark. *rows may be NULL. A file at
 * path is written over only with replace (else BD_ERR_EXISTS), and then
 * only once the new list is written whole; the database's own files, and
 * any name ending in .brodalf, are refused (BD_ERR_INVALID). */
bd_status bd_export_csv(bd_catalog *cat, const char *path, int replace, int64_t *rows);

/* "2026-11-25 14:03:00" in UTC; "" for 0. */
void bd_format_utc(int64_t ms, char *out, size_t cap);

/* A size as BRODALF says it everywhere: 1024-based, as Windows Explorer
 * counts them, so the 512 MB kept free reads "512 MB" (critique 0.21.0,
 * 34). "1 byte", "999 bytes", "2.6 MB", "512 MB": one decimal below 10,
 * none from 10 on, and none when it is .0. */
void bd_size_text(int64_t n, char *out, size_t cap);

/* How far a job is and how long it still takes. Every file costs some time
 * whatever its size (it is opened, written, flushed and recorded), and
 * every byte some more, so thousands of tiny files first and a few big
 * ones last, or the other way round, take a time that neither the files
 * nor the bytes alone tell. bd_eta_add takes where the job is (now_ms: any
 * clock that only goes forward) and learns both costs from it;
 * bd_eta_left_ms says what is left, or -1 while too little of the job has
 * run to tell. bd_eta_percent counts each file as its bytes and
 * BD_ETA_FILE_BYTES more, so that it moves with either. */
#define BD_ETA_FILE_BYTES (1024 * 1024)
typedef struct bd_eta {
    int64_t start_ms, last_ms, files, bytes; /* the job's start, and where it was last */
    double ff, fb, bb, ft, bt;               /* sums over what ran: files, MB and seconds */
    int started;
} bd_eta;
void bd_eta_reset(bd_eta *e);
void bd_eta_add(bd_eta *e, int64_t now_ms, int64_t files_done, int64_t bytes_done);
int64_t bd_eta_left_ms(const bd_eta *e, int64_t files_left, int64_t bytes_left);
int bd_eta_percent(int64_t files_done, int64_t files_total, int64_t bytes_done, int64_t bytes_total);
/* The percent a bar shows for p; -1 when it is not known. At the end (done)
 * a job whose total was only a guess (a scan's) is at 100, and one that
 * ended early, as when its drive was unplugged, stays where it got to. */
int bd_progress_percent(const bd_progress *p);

/* ---- Options ------------------------------------------------------------ */

/* Settings kept in the catalog. BRODALF starts nothing by itself; these
 * only shape what the user's own jobs do and what the app shows.
 *   "check_days"   a drive whose oldest copy was last read back this many
 *                  days ago shows as due for a check when it is plugged in
 *                  (default 180; 0: never). A copy never read back since
 *                  it was written makes it due 7 days after it was written
 *                  (or check_days, if less). The app only offers a check
 *                  the user can dismiss.
 *   "verify_days"  "read back copies not checked lately" reads the copies
 *                  not read back in this many days (default 30; 0: all).
 *   "reserve_mb"   space kept free on every drive so the newest catalog can
 *                  always be written there (default 512).
 *   "low_priority" 1: jobs run in the background so the PC stays usable,
 *                  0: full speed (default 1).
 *   "parallel_copies" 1: "Back up to every plugged-in drive" writes each
 *                  file to all of them at once (bd_backup_many); 0: one
 *                  drive after another (default 0).
 * bd_option_get returns the default for an unset option and -1 for an
 * unknown name. */
int bd_option_get(bd_catalog *cat, const char *name);
bd_status bd_option_set(bd_catalog *cat, const char *name, int value);

/* ---- Search -------------------------------------------------------------- */

typedef struct {
    int64_t node_id;
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    const char *name;
    int is_dir;
    int64_t size;            /* files only */
    bd_node_state state;     /* as in the ghost tree */
    /* Drives holding a good copy of the current version (for a folder: of
     * any file inside), as "Label (kept in)" joined by "; ". "" if none.
     * Drives marked lost or broken are left out, unless plugged in. */
    const char *where;
    int64_t mtime_ns;        /* modified, as last seen */
    /* Found by the name it had before a scan found it moved or renamed
     * ("<root name>/<path>"), or NULL (U183); moved_ms: when the scan
     * found it moved, 0 if not known. */
    const char *moved_from;
    int64_t moved_ms;
    int connected;           /* files: one of the drives in where is plugged in */
    /* Files: when no drive holds the current version, those holding the
     * older one a restore gives, as where is written; when one does and is
     * not plugged in, those plugged in holding any older one, which
     * bd_restore_version restores; "" if none (U73). */
    const char *older_where;
    /* BD_STATE_DELETED files: left out by a skip rule, still in its folder
     * (bd_node_info.left_out). */
    int left_out;
} bd_search_info;

typedef int (*bd_search_fn)(void *ctx, const bd_search_info *info);

/* Files and folders whose path (within their source) contains every word
 * of text, ignoring letter case the way Windows compares names (also for
 * letters such as "Ü" and "ü"). A word with "*" or "?" is a pattern for
 * the whole name ("*.pdf"; "?" is one letter), or with a "/" in it for
 * the end of the path ("Taxes/2024/report*.pdf"). Names that match come
 * first. Deleted files are included. At most limit results (0: 500). It
 * can run while a job (a scan) runs on another thread: it sees the
 * database as it stands, and that job waits for it between its own steps. */
bd_status bd_search(bd_catalog *cat, const char *text, int limit, bd_search_fn fn, void *ctx);

/* ---- Backup sets and files at risk --------------------------------------- */

/* How many backups every file needs. A copy counts when BRODALF last
 * saw it good; each drive counts once. A place is what a drive's "kept in"
 * says (compared ignoring case and outer spaces); drives with nothing set
 * count together as one unknown place. */
typedef struct {
    int copies;  /* good copies of each file's current version (default 2) */
    int places;  /* how many different places they must be in (default 2; 1 turns this off) */
} bd_target;

bd_status bd_target_get(bd_catalog *cat, bd_target *out);
/* copies 1..16, places 1..copies. */
bd_status bd_target_set(bd_catalog *cat, const bd_target *target);

/* Progress toward each full set of backups: set k is done when every live
 * file in the backup roots, as the last scan found it, has at least k good
 * copies on drives that count. A new or changed file lowers every set until
 * it is backed up again. out gets one entry per set, up to cap; *sets gets
 * the target's copies.
 * Full copy k is on the drives bd_backup_set_drives names for it, and
 * files_read_back are those of its files whose copy there was read back
 * from the drive since it was written (a check read it and found its
 * checksum right: bd_copy_info.read_back); the rest were written, and
 * their checksum was right as they were written, but nothing has read them
 * back from the drive yet. */
typedef struct {
    int set;               /* 1, 2, ... */
    int64_t files_done;
    int64_t files_total;
    int64_t bytes_done;
    int64_t bytes_total;
    int64_t files_read_back; /* of files_done */
    int64_t bytes_read_back;
} bd_set_progress;
bd_status bd_backup_sets(bd_catalog *cat, bd_set_progress *out, int cap, int *sets);

/* Which drives make up each full copy. A file's good copies on drives that
 * count are taken in one order of the drives, the same for all files: the
 * drive that holds most files first, then the oldest. Full copy k is on the
 * drives that hold some file's k-th copy in that order, so a drive that
 * holds every file is a full copy of its own, and a check does not move it
 * to another. Copies count by disk: of a file's copies on two drives on one
 * physical disk (two partitions) only one is taken (the one read back, else
 * the oldest drive's), so a drive is never named for a copy its disk
 * already gave. The files of a set's drives add up to its files_done, and
 * those read back to its files_read_back (bd_backup_sets). out gets one
 * entry for each set and drive, ordered by set and then as above, up to
 * cap; *n how many. */
typedef struct {
    int set;          /* 1, 2, ... */
    int64_t media_id;
    int64_t files;    /* files whose k-th copy is on it */
    int64_t files_unread; /* of them, those whose copy there was not read back yet */
} bd_set_drive;
bd_status bd_backup_set_drives(bd_catalog *cat, bd_set_drive *out, int cap, int *n);

typedef struct {
    int64_t node_id;
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    int64_t size;
    int copies;         /* good copies of the current version */
    int places;         /* different places they are in */
    int same_place;     /* it has all the copies it needs, but too few places.
                           Since 0.22.0 always 0: each separate physical drive is a
                           place of its own and a "kept in" text no longer merges
                           drives (critique 0.21.0, 15); kept for scripts */
    int copies_gone;    /* a backup did copy the file as it is now, but each copy was found damaged or missing since, or
                           is on a drive marked lost: it did not change since its last backup */
    int older_copies;   /* the current version has no good copy anywhere, but an
                           older version has: the file changed since its last backup */
    /* A cloud file that is online-only on this PC (OneDrive, Dropbox): 1
     * never on this PC, so never read; 2 changed in the cloud since its
     * last backup. Set it to "Always keep on this device" and scan again to
     * back it up. 0 for any other file. */
    int online_only;
    /* No scan has read it as it is now, and why; 0 for any other file
     * (bd_files_unread). Its copies then do not count: older_copies says
     * whether it was backed up before it changed. */
    bd_unread_why unread;
} bd_risk_info;

typedef struct {
    int64_t files_total;    /* live files in the catalog (or the source) */
    int64_t files_at_risk;  /* short of the target */
    int64_t files_no_copy;  /* no good copy of the current version that counts (files_uncounted_only of them have one
                               that does not) */
    int64_t bytes_at_risk;
    /* Files deleted from their folder, and older versions of files, whose
     * copies BRODALF still tracks: those with a good copy, and of them those
     * with fewer good copies than the target. */
    int64_t deleted_kept;
    int64_t deleted_short;
    int64_t old_versions_kept;
    int64_t old_versions_short;
    /* Backup roots that are backed up but have never finished a scan
     * (bd_source_info.last_scan_ms 0): the files they hold are not all in
     * the catalog yet, so the counts above say nothing of them. */
    int64_t roots_not_scanned;
    /* Of files_no_copy, those with a good copy of the current version only
     * on a drive that does not count (bd_media_info.uncounted: on the same
     * disk as a backup root, failing, cloned, failing its drive test), not
     * lost (UX review 5: "no copy at all" was not true of them). */
    int64_t files_uncounted_only;
    /* Of files_at_risk, those in folders set to be encrypted while the
     * passphrase is not entered: a backup to any drive leaves them waiting
     * for it, so what they need first is the passphrase, not a drive
     * (critique 0.21.0, 12). 0 when it is entered or there is none. */
    int64_t files_need_passphrase;
    /* Of deleted_kept and deleted_short: files not deleted but left out by
     * a skip rule, still in their folders (critique 0.25.0, 39). */
    int64_t left_out_kept, left_out_short;
    /* Of files_at_risk, those no scan has read as they are now
     * (bd_risk_info.unread) and cloud files (online_only): no drive can
     * help them until then. */
    int64_t files_unread, files_cloud;
    /* Of files_at_risk, those not brought up to date on this PC yet
     * (bd_list_behind): no backup copies them until then. */
    int64_t files_behind;
    /* Of files_no_copy, those changed since their last backup: no good copy
     * of the current version, but an older version has one, so they are not
     * files with "no copy" at all (critique 0.25.0, W7). */
    int64_t files_older_only;
} bd_risk_stats;

typedef int (*bd_risk_fn)(void *ctx, const bd_risk_info *info);

/* Live files whose current version falls short of the target, fewest copies
 * first. source_id 0 means every source. fn may be NULL to only count;
 * stats may be NULL. */
bd_status bd_list_at_risk(bd_catalog *cat, int64_t source_id, bd_risk_fn fn, void *ctx, bd_risk_stats *stats);

/* Are the files safe, in one root or (0) all of them: what is known of
 * their copies and what is not known of the folders, from one moment.
 * problem 1 when some file is short of the copies you want, or something
 * is not known: what every view and exit code goes by that says whether
 * all is well. (Whether a drive itself is in doubt the views say apart.)
 * to_do 0 with a problem: all that is short waits for the disk of its
 * root, as you set it, and there is nothing to do until it is back. */
typedef struct {
    bd_risk_stats risk;
    bd_unseen unseen;
    int64_t safe;    /* files with the copies you want */
    int64_t waiting; /* of the files at risk, those of roots a backup leaves out now */
    int problem, to_do;
} bd_safety;
bd_status bd_safety_get(bd_catalog *cat, int64_t source_id, bd_safety *out);

/* The counts of bd_list_at_risk for every source, as if the target were t,
 * without saving t: nothing changes, so there is nothing to save. Like
 * bd_search it is one step of the database, so it can run on another
 * thread while the window waits; a thread that uses the database meanwhile
 * waits for it. */
bd_status bd_count_at_risk(bd_catalog *cat, const bd_target *t, bd_risk_stats *stats);

/* The largest live files in the backup roots, largest first, so the user can
 * see where the space goes. At most limit (0: 100). The copies and places
 * fields of each entry are filled as for bd_list_at_risk. */
bd_status bd_list_largest(bd_catalog *cat, int limit, bd_risk_fn fn, void *ctx);

typedef struct {
    int64_t node_id;
    int64_t source_id;
    const char *source_name;
    const char *rel_path;
    int64_t size;          /* the current version */
    int64_t old_versions;  /* older versions with a copy on a drive or extra place */
    int64_t old_bytes;     /* what their copies take there, all drives together */
} bd_version_space;

typedef int (*bd_version_space_fn)(void *ctx, const bd_version_space *info);

/* Live files whose older versions take the most space on your drives (every
 * change adds a whole copy, and none is ever removed), most first. At most
 * limit (0: 100); files with no older version on a drive are left out. */
bd_status bd_list_version_space(bd_catalog *cat, int limit, bd_version_space_fn fn, void *ctx);

typedef struct {
    int64_t media_id;
    const char *label;
    const char *location;  /* "" if not set */
    int connected;
    int64_t files;         /* at-risk files a backup here would bring closer to the target */
    int64_t bytes;
    int64_t free_bytes;    /* now when plugged in, else as last read; -1 if never */
    int64_t space_ms;      /* when */
    /* All of the files fit, past what is kept free, taken in the order a
     * backup to it copies them and each as stored there (bd_backup_fit):
     * the backup it is named for leaves none of them short for want of
     * room. */
    int fits;
    int64_t files_fit;       /* of files, how many a backup there copies (all of them when free_bytes is -1) */
    int64_t reserve_bytes;   /* kept free on it as the backup keeps it: the setting and BRODALF's own files there */
    int64_t reserve_setting; /* of that, the reserve_mb setting */
    int64_t room_bytes;      /* free_bytes past reserve_bytes (0 if none); -1 unknown */
    int ram_disk;            /* on a RAM disk: never listed */
    /* The last backup to it found it read-only, or with no permission to
     * write (EROFS, EACCES, EPERM), and when; 0 when a write worked since.
     * bd_suggest_drive passes over it (critique 0.23.0, U160). */
    int write_refused;
    int64_t write_refused_ms;
    /* It gives read errors (bd_media_info.read_errors): listed after the
     * others, and bd_suggest_drive passes over it. */
    int read_errors;
    int64_t holes_bytes;     /* of bytes, empty space in files with holes, which takes no room there */
} bd_risk_help;

typedef int (*bd_risk_help_fn)(void *ctx, const bd_risk_help *info);

/* Which drive to plug in next: for every drive, how many at-risk files a
 * backup to it would help (it has no copy yet and adds a copy the file needs
 * or a place it is missing). Most helpful first; drives that would not help
 * are left out, and so are drives with room for none of those files, drives
 * on a RAM disk and the files of roots a backup leaves out
 * (bd_risk_roots_away). */
bd_status bd_list_risk_help(bd_catalog *cat, bd_risk_help_fn fn, void *ctx);
/* The same for the files of one root alone (0: all). */
bd_status bd_list_risk_help_root(bd_catalog *cat, int64_t source_id, bd_risk_help_fn fn, void *ctx);

/* The drives that would help files short of the goal but for one step the
 * person can take: read back the test data that waits on it (no backup goes
 * to it until then), or, with needs_check, check it (its ID turned up on
 * another disk too, so its copies do not count until then). files: how many
 * of them it would help, room not weighed. Most helpful first (critique
 * 0.26.0, 28). */
typedef struct {
    int64_t media_id;
    const char *label;
    int connected;
    int needs_check; /* 0: its test data waits to be read back */
    int64_t files;
} bd_risk_held;
typedef int (*bd_risk_held_fn)(void *ctx, const bd_risk_held *info);
bd_status bd_list_risk_held(bd_catalog *cat, bd_risk_held_fn fn, void *ctx);
/* The same for the files of one root alone (0: all). */
bd_status bd_list_risk_held_root(bd_catalog *cat, int64_t source_id, bd_risk_held_fn fn, void *ctx);

/* The files short of the goal that drives cannot help as things are, for
 * need (critique 0.23.0, U110): files_no_drive no drive of yours could give
 * a copy that counts (each already has its copy on every drive that would
 * count), files_no_room one could, but none has the room for the file
 * (bytes_no_room their size); drives_that_count the drives, one for each
 * physical disk, whose copies count for every root, and drives_more how
 * many more such drives the goal (copies_wanted) asks for. Files of roots a
 * backup leaves out are not counted (bd_risk_roots_away). */
typedef struct {
    int64_t files_no_drive;
    int64_t files_no_room;
    int64_t bytes_no_room;
    int64_t drives_that_count;
    int copies_wanted;
    int64_t drives_more;
    /* Files short of the goal that wait for a scan to read them
     * (bd_risk_info.unread), or for the cloud (online_only): in none of
     * the counts above, as no drive can take them until then. */
    int64_t files_unread, files_cloud;
    int64_t files_behind; /* not brought up to date on this PC yet (bd_list_behind) */
} bd_risk_unhelped_info;
bd_status bd_risk_unhelped(bd_catalog *cat, bd_risk_unhelped_info *out);
bd_status bd_risk_unhelped_root(bd_catalog *cat, int64_t source_id, bd_risk_unhelped_info *out); /* one root's files; 0: all */

/* The backup roots a backup leaves out (bd_list_roots_left_out) that hold
 * files short of the goal: each with how many and their size. No drive can
 * help those until the root is back (critique 0.23.0, U11). *files, when
 * given, gets them all together. */
typedef int (*bd_risk_away_fn)(void *ctx, const bd_root_left_out *root, int64_t files, int64_t bytes);
bd_status bd_risk_roots_away(bd_catalog *cat, bd_risk_away_fn fn, void *ctx, int64_t *files);
bd_status bd_risk_roots_away_root(bd_catalog *cat, int64_t source_id, bd_risk_away_fn fn, void *ctx, int64_t *files); /* 0: all */

/* The one drive to suggest for what is short of the target, using the free
 * space each drive had when last seen: the most helpful drive with room for
 * all it would take, or failing that the one that can take the most.
 * BD_ERR_NOT_FOUND when nothing is short or no drive would help. The strings
 * in out stay valid until the next call. */
bd_status bd_suggest_drive(bd_catalog *cat, bd_risk_help *out);

/* ---- App log and error reports -------------------------------------- */

/* "0.2.0" or "0.2.0 (abc1234)" when the build knows its commit. */
const char *bd_version(void);

/* The words of the READ ME.txt put on each drive and of the recovery sheet,
 * in another language than English (full pass 0.23.0, U45): fn is given
 * each piece of their English, one alone or one and many with the count n,
 * and returns it in that language as UTF-8, kept while the program runs,
 * or NULL to keep the English. lang: the sheet's language code ("de").
 * Set once, before any job; a NULL fn (the default, and the command line)
 * keeps both in English. */
typedef const char *(*bd_words_fn)(const char *one, const char *many, long long n);
void bd_set_words(bd_words_fn fn, const char *lang);
/* The sizes on the recovery sheet as that language writes them ("205
 * Bytes", "1,9 GB"; critique 0.25.0, W27): fn writes n bytes, as UTF-8,
 * into out. Set with bd_set_words; NULL (the default, and the command
 * line) keeps bd_size_text. */
typedef void (*bd_size_words_fn)(int64_t n, char *out, size_t cap);
void bd_set_size_words(bd_size_words_fn fn);
/* The dates and the counts on the recovery sheet as that language writes
 * them ("22.12.2026 14:05", "1.561"; critique 0.26.0, 103): like
 * bd_size_words_fn, of a time in ms since 1970 and of a count. NULL (the
 * default, and the command line) keeps "2026-12-22 14:05" and "1561". */
void bd_set_time_words(bd_size_words_fn fn);
void bd_set_count_words(bd_size_words_fn fn);

/* Where the app log goes by default: %LOCALAPPDATA%\BRODALF\brodalf.log on
 * Windows, $XDG_STATE_HOME/brodalf/brodalf.log (or ~/.local/state/...)
 * elsewhere. The environment variable BRODALF_LOG overrides it. malloc'd. */
char *bd_applog_default_path(void);

/* The database last opened in the window app, remembered for this user in
 * a small file next to the app log (%LOCALAPPDATA%\BRODALF\last-database.txt
 * on Windows), so the next start can offer it. Nothing else is kept there.
 * bd_last_database: the path, or NULL when none is remembered; it may no
 * longer be there. malloc'd. BRODALF_STATE overrides the folder. */
char *bd_last_database(void);
bd_status bd_last_database_set(const char *path);

/* Start writing the app log to path (its folder is created). Each line gets
 * a timestamp. When the file passes about 1 MB it is moved to path.old and a
 * new one is started. Call these from one thread only. */
bd_status bd_applog_open(const char *path);
void bd_applog(const char *fmt, ...);
const char *bd_applog_path(void);

/* The text of a problem report: what happened, the BRODALF version and
 * operating system, and the end of the app log. The user's name, computer
 * name, email addresses and sign-in tokens are replaced before it is
 * returned. malloc'd. */
char *bd_report_body(const char *what_happened);

/* Save an error report to a new text file in a "reports" folder next to
 * the app log (or the temp folder). The file starts with instructions for
 * posting it as a GitHub issue by hand, followed by bd_report_body. Nothing
 * is sent anywhere. Returns the file's path (malloc'd) or NULL. */
char *bd_report_save(const char *what_happened);

/* The BRODALF issues page on GitHub. */
const char *bd_issues_url(void);

/* Replace the user's name, computer name, email addresses and tokens in text.
 * malloc'd. */
char *bd_redact(const char *text);

#ifdef __cplusplus
}
#endif

#endif
