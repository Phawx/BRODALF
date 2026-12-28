/* Thin OS layer. All paths are UTF-8; '/' and '\\' are both accepted as
 * separators on input. Implemented in platform_posix.c and platform_win32.c. */
#ifndef BD_PLATFORM_H
#define BD_PLATFORM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    int is_dir;
    int is_file;
    int is_link; /* symlink or reparse point; never followed */
    int online_only; /* Windows: a cloud file (OneDrive "online-only") whose data is not on this PC; reading it downloads it */
    int64_t size;
    int64_t mtime_ns; /* nanoseconds since the Unix epoch */
    int64_t btime_ns; /* created; 0 where the system does not say */
    /* Changed: when the file's contents or its record last changed (POSIX
     * st_ctime, NTFS ChangeTime). A program cannot set it back the way it
     * can set the modified time. Filled by bd_walk; 0 where it is not known
     * (bd_stat on Windows, FAT drives). */
    int64_t ctime_ns;
    /* Windows: the file is encrypted by Windows itself (EFS), so only the
     * Windows account whose key it is can read it. 0 elsewhere. */
    int efs;
    /* The file may have holes, ranges that read as zeros and take no room
     * (a sparse virtual disk or database): Windows' sparse mark, elsewhere
     * a file of 1 MiB or more taking at least 1 MiB less room than its
     * size. bd_file_data_bytes says how much of it is data. */
    int sparse;
    /* What a restore sets again besides the times (bd_set_attrs): on
     * Windows BD_ATTR_WINDOWS and the read-only, hidden and system marks
     * it has, or 0 when it has none; elsewhere BD_ATTR_POSIX and its
     * permission bits (0777). 0: nothing to set. */
    int64_t attrs;
} bd_stat_t;

#define BD_ATTR_WINDOWS 0x100000
#define BD_ATTR_READONLY 0x1
#define BD_ATTR_HIDDEN 0x2
#define BD_ATTR_SYSTEM 0x4
#define BD_ATTR_POSIX 0x200000

/* Give the file or folder at path what bd_stat_t.attrs says of another
 * (from this kind of system or the other: only "read-only", and there "no
 * permission to write", means the same on both). Nothing more is taken
 * away or given: marks it has already stay. 0, or -1 (errno). */
int bd_set_attrs(const char *path, int64_t attrs);

/* Holes in files (bd_stat_t.sparse) under 1 MiB in all are not counted:
 * a copy of such a file is written whole. */
#define BD_HOLES_MIN (1024 * 1024)
#define BD_HOLES_MIN_SQL "1048576" /* the same, for SQL */

/* How many bytes of the file at path are data, not holes; -1 if it cannot
 * be told (or the file cannot be opened). */
int64_t bd_file_data_bytes(const char *path);
/* Let the file being written through f have holes: on Windows the file is
 * marked sparse; elsewhere nothing needs doing. 0 if it can, -1 if not
 * (then zeros must be written as they are). */
int bd_file_allow_holes(FILE *f);
/* Move f on by n bytes without writing, also past its end: what is skipped
 * reads as zeros, and is a hole where the file can have them. 0 or -1. */
int bd_file_skip(FILE *f, int64_t n);
/* 1 if the file system holding path keeps holes in files (NTFS, ReFS,
 * ext4 and the like), 0 if not (FAT32, exFAT) or it cannot be told. */
int bd_fs_keeps_holes(const char *path);
/* The file's change time (POSIX st_ctime, NTFS ChangeTime), which a
 * program cannot set back as it can the modified time; 0 if not known. */
int64_t bd_change_time(const char *path);

/* 0 on success, -1 if the path does not exist or cannot be read. */
int bd_stat(const char *path, bd_stat_t *st);

/* Where a link (a symbolic link or a junction) leads, every link on the
 * way followed: the folder or file it reaches, as a full path. malloc'd;
 * NULL if it leads nowhere that can be reached. Also attrs gets 1 when
 * Windows marks the link itself hidden and system, as it does the old
 * "My Documents" and "Application Data" links kept for old programs
 * (NULL to leave out). */
char *bd_link_target(const char *path, int *hidden_system);

/* 1 if path is a full path: from the top of a drive or network share, not
 * from the current folder (on Windows "C:\x" and "\\server\share\x", not
 * "x", "C:x" or "\x"). */
int bd_path_is_full(const char *path);

/* A path typed from the current folder (on Windows also from the current
 * folder of a drive) as a full path, with "." and ".." names worked out
 * by name; no link is followed and nothing need be there. A full path
 * comes back as it was typed, as 0.13.0 and older kept every path.
 * malloc'd; NULL when out of memory. */
char *bd_full_path(const char *path);

/* The folder a path names, however it was reached: every link on the way
 * followed, and on Windows a mapped network drive letter given as the
 * network path it stands for (Z:\x as \\server\share\x, read from
 * Windows' own list without asking the network) and a subst drive letter
 * as the folder it stands for. A network path is not asked about and
 * gives NULL, as does a path that is not there. malloc'd. */
char *bd_real_path(const char *path);

/* The top of the volume that holds path, which must be there: the folder a
 * disk or share is mounted at (POSIX), or the drive letter, the folder a
 * volume is mounted at or the \\server\share (Windows). *detachable gets 1
 * when that volume can go away while the system runs: a network share, a
 * removable drive, or (POSIX) a disk mounted under /media, /run/media,
 * /mnt or /Volumes. 0 with *top malloc'd; -1 when it cannot be told. */
int bd_volume_top(const char *path, char **top, int *detachable);

/* The same, telling a path that is not there from one that could not be
 * looked at: 0 found, 1 not there (POSIX ENOENT or ENOTDIR; Windows
 * ERROR_FILE_NOT_FOUND or ERROR_PATH_NOT_FOUND), -1 could not look (a
 * drive unplugged or not ready, an I/O error, no access, ...). A drive
 * that is gone as a whole can still give 1, so before taking a copy for
 * missing, check that its drive is there (bd_media_present). */
int bd_stat_ex(const char *path, bd_stat_t *st);

/* Create a directory and any missing parents. 0 on success. */
int bd_mkdirs(const char *path);

/* Rename, replacing the target if it exists. 0 on success, and the new
 * name then lasts: POSIX fsyncs the folders of both names. Windows renames
 * written through, then on a volume of this PC flushes the file by its
 * new name, which also has the disk write out its cache (on FAT and exFAT
 * the volume is flushed whole instead, which also makes last the folders
 * made new there); a file that cannot be opened to write (read-only, held
 * by another program, its access denied) has its folder flushed instead
 * (on NTFS that writes out the log), or on FAT and exFAT the volume whole;
 * on a share that is the server's to keep. -1 (errno set): not renamed.
 * -2 (errno EIO): renamed, but the flush that makes the new name last
 * failed: the file has its new name, which the disk did not confirm. A
 * caller counts nothing on it, and does not do the rename again as if it
 * had not happened. */
int bd_rename_replace(const char *from, const char *to);

/* Rename, failing if the target exists. 0, -1 or -2, as
 * bd_rename_replace. */
int bd_rename_noreplace(const char *from, const char *to);
/* On Windows a program that has a file open keeps others from renaming,
 * replacing, deleting or writing it. A virus scanner or sync client does so
 * for a moment with every new file, so bd_rename_*, bd_remove, bd_fopen for
 * writing, bd_fopen_new, bd_fopen_own, bd_fsync_paths and bd_settle_files
 * try again for some seconds when that is why they failed (never when a
 * file is read-only or access to it is denied), and bd_rename_replace
 * replaces a file others are reading where the drive can do that. */

/* Tests only: how much the PC's clock is said to be ahead (bd_now_ms). */
extern int64_t bd_test_clock_ms;

/* Tests only: a bd_rename_replace or bd_rename_noreplace whose target's
 * path ends with this renames and then gives -2, as if the flush after it
 * failed. */
extern const char *bd_test_rename_unconfirmed;

int bd_remove(const char *path);
/* The same, also when the file is marked read-only (Windows). */
int bd_remove_read_only(const char *path);

/* Remove a directory only if it is empty. 0 on success. */
int bd_rmdir_empty(const char *path);

/* 1 when another program has the file open, as far as the system tells
 * (Linux: not on a network share, nor for a file of another user). */
int bd_open_elsewhere(const char *path);

/* A folder held open, so that what is at its path later can be told from it:
 * the disk it is on may be unplugged, and its path then leads to nothing, or
 * to the empty folder it was mounted at, on this PC's own disk. NULL: it
 * cannot be opened. On Windows it cannot be renamed while it is held. */
typedef struct bd_held_folder bd_held_folder;
bd_held_folder *bd_hold_folder(const char *path);
void bd_release_folder(bd_held_folder *h);
/* 1 when the path still leads to the folder held (on Windows: to its
 * volume, which still answers). */
int bd_held_there(const bd_held_folder *h);
/* bd_mkdirs for a folder below the one held, which itself is never made, nor
 * any above it. What is made is on the disk of the folder held, or it fails;
 * a link on the way is not followed (Linux, macOS). */
int bd_held_mkdirs(const bd_held_folder *h, const char *path);

/* "rb" does not wait for a program that holds the file to itself (see
 * bd_open_was_in_use): a scan goes on to the next file. */
FILE *bd_fopen(const char *path, const char *mode);
/* The same as "rb" for one of BRODALF's own files (the database, what it
 * keeps on a drive): on Windows it waits some seconds for a program that
 * holds the file to itself. */
FILE *bd_fopen_own(const char *path);

/* Are a and b one file (two names that lead to it: on a drive that
 * ignores letter case, Makefile and makefile)? 1 yes, 0 no, -1 cannot
 * tell (one is not there, or the system did not say). */
int bd_same_file(const char *a, const char *b);

/* How many names (hard links) the file at path has: 1 for most files, 0
 * when the system does not say (a share may not), -1 when it cannot be
 * looked at. A link at path is followed. */
int bd_file_names(const char *path);

/* Are a and b one folder reached by two paths (a link, a second mount of
 * the same file system, a share of a local folder)? As bd_same_file, and
 * on Windows on the same volume as the system names it (its volume GUID
 * path), so that two disks with one volume serial number (a sector clone)
 * are two (critique 0.23.0, U211). 1 yes, 0 no, -1 cannot tell. */
int bd_same_folder(const char *a, const char *b);

/* A file made new for writing ("wb"), never one already there: NULL with
 * errno EEXIST when something has the name (on a drive that ignores
 * letter case, also a name that differs only in case). */
FILE *bd_fopen_new(const char *path);

/* Flush stdio buffers and force the data to stable storage. 0 on success. */
int bd_fsync(FILE *f);

/* Set an open file's modified time, after its last write (stdio buffers
 * are flushed first). 0 on success. */
int bd_set_mtime(FILE *f, int64_t mtime_ns);
/* A big file is being written, and has at bytes by now: have the system
 * begin to write out what is new of it, so that the drive works all along
 * and little is left for the flush at the end, and let go of what the drive
 * has, so that one file does not push everything else out of memory. Only
 * that: nothing lasts by it. 0, or -1 (errno) when the drive could not
 * write some of it: the system may tell that once, so the copy failed. */
int bd_file_write_on(FILE *f, int64_t at);
/* The same, and the created time where the system keeps one (Windows);
 * btime_ns 0 leaves it alone. */
int bd_set_times(FILE *f, int64_t mtime_ns, int64_t btime_ns);

/* While a job runs: keep the PC from sleeping, and with low set run the
 * calling thread at background priority (lower disk and processor
 * priority on Windows). Calls nest; each begin needs an end. */
void bd_job_power_begin(int low);
void bd_job_power_end(void);
/* A helper thread of a job (scan hashing) at background priority. */
void bd_thread_low_priority(void);
/* 1 while the running job is to step aside for other programs. */
int bd_job_is_low(void);

/* Force closed files' data to stable storage (each is opened again for
 * that), all on one drive, with as few device cache flushes as the OS
 * allows. On Windows, for each volume the files are on (as the file's
 * handle tells it, not its path): NTFS on a disk of this PC, each file
 * written out without one and a single full flush ends the group; FAT,
 * FAT32 and exFAT on a disk of this PC, the volume flushed whole once
 * through its top folder (every file, every folder, the allocation table,
 * then the disk's cache), or where the drive does not do that a full
 * flush of each file; anything else (ReFS, a share, a file system not
 * known), a full flush of each file. A group of one gets a full flush.
 * failed[i]: 0 synced, else why it could not be (an errno value, EIO when
 * the system gave none); returns how many could not. */
int bd_fsync_paths(char **paths, size_t n, int *failed);

/* Ask the system to forget what it still holds in memory of the closed
 * file at path, so that the next read of it comes from the drive itself,
 * not from what was cached when it was written. Best effort, and it only
 * reads: POSIX drops the file's clean cached pages (posix_fadvise
 * DONTNEED); on Windows the file is opened once without buffering, which
 * makes NTFS, FAT and exFAT write out and drop what they cache of it when
 * no other program has it open. The drive's own memory is not touched:
 * unplugging the drive empties that. */
void bd_drop_cached(const char *path);
/* Open the file at path to read it as the drive holds it: bd_fopen(path,
 * "rb") with what the system cached of it dropped first, as bd_drop_cached
 * does. POSIX drops it through the handle opened, so the file is opened
 * once; Windows opens it a second time, without buffering, before the
 * handle that reads it (see platform_win32.c). */
FILE *bd_fopen_uncached(const char *path);

/* Make renames and new names in a folder durable: fsync on the folder on
 * POSIX. On Windows, where bd_rename_* and bd_settle_files make their new
 * names last before they return, only the folders bd_mkdirs made new on
 * a volume of this PC that keeps no log of them (any but NTFS on a disk)
 * may wait: their volume is flushed whole through its top folder. A
 * folder bd_mkdirs made but could not note (it could not be opened just
 * after) makes this fail from then on, in this run, on any such volume
 * but FAT and exFAT, whose flush covers every folder on them. */
int bd_fsync_dir(const char *path);
/* Make the removal of the file at path (gone now) last: POSIX fsyncs the
 * folder it was in. Windows flushes that folder (NTFS writes out its log
 * with it), or on FAT and exFAT the volume whole; a share is the server's
 * to keep. 0 done, 1 the drive does not do that, -1 it failed. */
int bd_removal_lasts(const char *path);
/* Tests: how many bd_removal_lasts calls were made. */
extern long bd_test_removals_made_last;
/* Make every folder on the volume holding path last, whoever made it: a
 * run that was stopped (a crash, the program killed) before its folders
 * were written out included, which bd_fsync_dir on Windows does not know
 * of. On Windows, a volume of this PC that keeps no log of new names (FAT,
 * FAT32, exFAT, or any other but NTFS on a disk) is flushed whole through
 * its top folder now; NTFS on a disk keeps them in its log, which a full
 * flush of a file there writes out (bd_fsync_paths does one); a share is
 * the server's to keep. Elsewhere it does nothing: bd_fsync_dir writes out
 * any folder. 0 done (or nothing to do), 1 the drive does not do that (its
 * folders are left to it, as they always were), -1 it failed (errno). */
int bd_fsync_volume(const char *path);
/* Have the system write out all it still keeps for the volume path is on,
 * whoever wrote it, but the disk's own cache, which the flush of any file
 * there (bd_fsync_paths) then writes out. For files found there, that a run
 * which was stopped wrote. 0, or -1 (errno). */
int bd_sync_volume(const char *path);

/* Tests: how often a volume was flushed whole through its top folder
 * (Windows, volumes of this PC other than NTFS on a disk: on FAT and
 * exFAT for each group's data and names, for bd_rename_*, and for the
 * folders bd_mkdirs made; elsewhere for those folders): done; not done by
 * the drive (it says it cannot: each file is then flushed on its own, and
 * the folders are left to it, as they always were); failed (then nothing
 * that waited for it was counted). Always 0 elsewhere, where a folder is
 * written out by an fsync of the folder above it. */
void bd_test_folder_flushes(long *done, long *unsupported, long *failed);

/* Give a group of closed files their own names: first
 * their data goes to the disk (as bd_fsync_paths), then each from[i] is
 * renamed to[i] (never over a file there), then the new names go to the
 * disk, with as few waits on the disk as the system allows: no name is
 * taken before the data is on the disk, and none is reported before it
 * lasts. result[i]: 0 renamed and on the disk; 1 to[i] is there already
 * (from[i] is left as it is); -1 not renamed (its data could not be
 * written out, or the rename failed; from[i] is left); -2 renamed, but
 * the disk did not confirm the name. err (NULL, or n of them): for each
 * -1, why (an errno value; ENOSPC when the disk is full). Every result is
 * set, also when memory runs out. Returns how many are not 0. Files on
 * more than one drive are flushed drive by drive.
 * On Windows, per volume: NTFS on a disk of this PC renames each through
 * its open handle and one full flush writes the volume's log out to the
 * last rename, every rename before it with it (NTFS writes its log in
 * order), and has the disk write out its cache. On FAT, FAT32 and exFAT
 * too each is renamed through its open handle, and then the volume is
 * flushed whole once, which writes out every folder, those made new
 * included (where the drive does not do such a flush, and for a group of
 * one, each is renamed written through). Anywhere else each is renamed
 * written through (MOVEFILE_WRITE_THROUGH);
 * and on other volumes of this PC (ReFS, file
 * systems not known) the last file renamed is flushed in full, for the
 * disk to write out its cache (some USB bridges ignore the writes forced
 * through it), and the folders made new there are flushed. On a share
 * the names are the server's to keep. A flush that fails gives -2 for
 * the files of its volume. */
int bd_settle_files(char **from, char **to, size_t n, int *result, int *err);

/* ---- Many small files, with few calls each ----------------------------- */

/* Read the file at path whole into buf, at most cap bytes, with st as
 * bd_stat would give it. fresh: from the drive, not from what the system
 * keeps of it in memory (as bd_fopen_uncached; buf then aligned to
 * BD_FRESH_ALIGN, and cap that much more than the biggest file). want: only
 * if it has this many bytes (-1: any). 0 read, *got bytes; 1 nothing is
 * there; 2 it is there but is not read this way (a link, a folder, a cloud
 * file not on this PC, bigger than cap, not want bytes); -1 it cannot be
 * looked at; -3 it cannot be opened or read (bd_open_was_in_use tells). A
 * link at path is not followed. */
#define BD_FRESH_ALIGN 4096
int bd_read_small(const char *path, int fresh, int64_t want, void *buf, size_t cap, bd_stat_t *st, size_t *got);

/* A file made by bd_write_new, until its group is settled. */
typedef struct {
    intptr_t h;   /* open (Windows, with keep), or -1 */
    bd_stat_t st; /* as its handle told it after the last write */
    uint32_t volume; /* Windows: its volume's serial number, 0 not known */
} bd_new_file;

/* Make the file path new, never one already there, write data to it and set
 * its times (bd_set_times; mtime_ns BD_NO_TIME: leave them). keep: where
 * that saves work (BD_NEW_KEEP) the file stays open, for bd_settle_new; in a
 * folder set to compressed (bd_file_set_compressed), BD_NEW_WHOLE leaves its
 * data as it is, and with BD_NEW_PACK too it is compressed once written.
 * 0, or why not (an
 * errno value, EEXIST when something has the name): then nothing of it is
 * left there. */
#define BD_NO_TIME INT64_MIN
enum { BD_NEW_KEEP = 1, BD_NEW_WHOLE = 2, BD_NEW_PACK = 4 };
/* Times are kept in nanoseconds since 1970, which reach from September 1677
 * to April 2262: an earlier or later one is held at the end of that, not
 * carried over to the other (a file dated 1601, Windows' zero, was given
 * back dated 2185). Multiples of 100, as NTFS keeps them. */
#define BD_TIME_FIRST (-9223372036854775800LL)
#define BD_TIME_LAST 9223372036854775800LL
static inline int64_t bd_time_ns(int64_t s, int64_t ns)
{
    if (s <= BD_TIME_FIRST / 1000000000LL) return BD_TIME_FIRST;
    if (s >= BD_TIME_LAST / 1000000000LL) return BD_TIME_LAST;
    return s * 1000000000LL + ns;
}
int bd_write_new(const char *path, const void *data, size_t n, int64_t mtime_ns, int64_t btime_ns, int keep, bd_new_file *f);
/* Close it as it is. */
void bd_new_file_close(bd_new_file *f);

/* A drive (or the disk of a folder) that groups of new files are written
 * to: opened before the first file of a group is written, so that a write
 * that fails on the way is told by the group's flush, whenever the system
 * did it. NULL: it cannot be told (each file then goes the ordinary way). */
typedef struct bd_settler bd_settler;
bd_settler *bd_settler_open(const char *folder);
void bd_settler_close(bd_settler *s);
/* 1 where names are just what a listing of a folder shows, letter case
 * counting or folded as bd_fold_case does (ext4, XFS, btrfs; NTFS, ReFS,
 * FAT and exFAT on Windows); 0 where that is not known. */
int bd_settler_exact(const bd_settler *s);

/* bd_settle_files for files made by bd_write_new on the settler's drive
 * (file NULL, or one not open: any file there), with fewer calls. size and
 * mtime_ns: what bd_stat says of the file under its new name, where result
 * is 0 (known 0: ask). The files are closed after, whatever came of them. */
typedef struct {
    char *from, *to;
    bd_new_file *file;
    int result, err; /* as bd_settle_files */
    int known;
    int64_t size, mtime_ns;
    int64_t ctime_ns; /* and its change time (bd_change_time), 0 not known */
} bd_settle_item;
void bd_settle_new(bd_settler *s, bd_settle_item *v, size_t n, int low);

/* Create a file that must not already exist (used for lock files).
 * 0 on success, 1 if it already exists, -1 on other errors. */
int bd_create_exclusive(const char *path);

/* What tells a file or folder from every other on its disk and stays when
 * it is renamed or moved there: its number (hex text), and when it was
 * made (ns; 0 where the system does not say). Links are not followed.
 * 0, or -1 when it cannot be told. */
int bd_file_ident(const char *path, char id[40], int64_t *made_ns);

/* Windows can keep a journal of what is written to the files of an NTFS or
 * ReFS disk (the change journal; on its own disk it does by default). It has
 * the writes a program makes through a memory map too, which move no time of
 * the file. A place in it: */
typedef struct {
    uint64_t volume, journal;
    int64_t next; /* what is written from now on comes from here on */
} bd_journal_at;
/* (It adds one for the first write since the file was opened: of a file kept
 * open, later writes are not told apart until it is closed.) */
/* Where the journal of the disk folder is on is now. 0; -2: the disk can
 * have one (NTFS or ReFS on this PC), but it is off or does not answer; -1:
 * it never has one. No administrator is needed. */
int bd_journal_now(const char *folder, bd_journal_at *at);
/* The files there whose contents were written over since from, by their
 * numbers (bd_walk_entry.id), sorted, each once; the caller frees *ids. 0,
 * or -1 when the journal does not go back that far, or is another one. */
int bd_journal_rewritten(const char *folder, const bd_journal_at *from, uint64_t (**ids)[2], size_t *n);

/* Keep a second BRODALF from opening the same catalog. On Windows a named
 * mutex (Local\BRODALF-catalog-<hash of the full path>) plus the lock file
 * held open without sharing; both go away when the process ends, crash or
 * not. Elsewhere the lock file holds the process id and is held with
 * flock(); one left by a process that has ended is taken over.
 * 0 taken (*handle set), 1 another BRODALF on this computer has it, 2 the
 * lock file is held (on Windows: open elsewhere, maybe another computer;
 * elsewhere: by a process on another computer),
 * -1 other errors. */
int bd_catalog_lock_take(const char *catalog_path, const char *lock_path, void **handle);
void bd_catalog_lock_release(void *handle, const char *lock_path);

/* Directory walk. The callback gets the path relative to the root, joined
 * with '/'. Return BD_WALK_SKIP for a folder to leave out what is inside it,
 * any other non-zero value to stop the walk. Entries that cannot be read
 * are reported through err_cb and skipped; so is a folder that cannot be
 * opened or read to the end, with the folder's path. An entry gone again
 * before it was looked at is left out without a word.
 * Links are handed over and never followed. A folder a volume is mounted
 * in is a folder, on Windows too (bd_stat says the same), except where the
 * walk is in that volume already: that one is handed over as a link.
 * On Windows a file's size and times are the file's own, not those the
 * folder keeps of it, which NTFS and ReFS bring up to date only when a
 * program closes the file (and through one of its names only, for a file
 * with several). */
#define BD_WALK_SKIP 2
typedef int (*bd_walk_cb)(void *ctx, const char *rel_path, const bd_stat_t *st);
typedef void (*bd_walk_err_cb)(void *ctx, const char *path, const char *message);
int bd_walk(const char *root, bd_walk_cb cb, bd_walk_err_cb err_cb, void *ctx);
/* The names in one folder, "." and ".." left out, in no order; fn not 0:
 * stop. 0 to the end or stopped, 1 no such folder, -1 it cannot be read. */
int bd_list_names(const char *folder, int (*fn)(void *ctx, const char *name), void *ctx);
/* The same with whether each is a folder (0 for a link to one), as the
 * folder lists it: none of them is asked for itself. */
int bd_list_kinds(const char *folder, int (*fn)(void *ctx, const char *name, int is_dir), void *ctx);
/* Tests only: reading the folder with this path relative to the root ("" the
 * root itself) fails after its first entry (EIO; on Windows
 * ERROR_IO_DEVICE). */
extern const char *bd_test_walk_fail;

/* A copy of s with letter case folded the way the file system compares
 * names: Windows' own case mapping there; elsewhere (names are case
 * sensitive, so only tests use it) ASCII letters made lower case. Caller
 * frees; NULL when out of memory. */
char *bd_fold_case(const char *s);

#ifdef _WIN32
/* A path as Windows' own calls take it: UTF-16, long paths prefixed.
 * malloc'd; NULL when out of memory. */
wchar_t *bd_wide_path(const char *path);
#endif

int bd_random_bytes(void *buf, size_t n);

/* Keep secret bytes (an encryption key) out of the swap file: lock the
 * memory they are in, until bd_secret_unlock. Best effort; nothing happens
 * when the system refuses. */
void bd_secret_lock(void *p, size_t n);
void bd_secret_unlock(void *p, size_t n);

/* This process holds a database that must not reach the disk unencrypted:
 * a crash report leaves out the memory it lives in (Windows: no heap in
 * Windows Error Reporting's dumps; elsewhere: no core file). Lasts until
 * the process ends. */
void bd_no_crash_dumps_of_memory(void);

int64_t bd_now_ms(void);
/* A clock that only goes on, from no time in particular: for how long a thing took. */
int64_t bd_ticks_us(void);
void bd_sleep_ms(int ms);

/* Writes the system temp directory (no trailing separator). 0 on success. */
int bd_temp_dir(char *out, size_t out_len);
/* The full path of the running program, or NULL when it cannot be told
 * (caller frees). */
char *bd_program_path(void);

int bd_disk_space(const char *path, int64_t *total_bytes, int64_t *free_bytes);
/* 1 if path is on a RAM disk (Linux tmpfs or ramfs, a Windows RAM disk),
 * whose contents are gone when the computer restarts; 0 if not, -1 if it
 * cannot be told (NULL, or not there). */
int bd_on_ram_disk(const char *path);
/* Tests only: stands in for bd_disk_space when set and it gives 0 (a small
 * disk made up for a folder); -1 to read the real one. */
extern int (*bd_test_disk_space)(const char *path, int64_t *total_bytes, int64_t *free_bytes);
/* The allocation unit of the file system holding path: the least room a
 * file takes there (a cluster). 0 if it cannot be told. */
int64_t bd_fs_cluster_bytes(const char *path);
/* 0 when a folder takes no allocation unit of its own on the file system
 * dir is on (dir itself takes none, as on tmpfs or XFS); else 1. */
int bd_fs_folders_take_room(const char *dir);

/* Windows' own file compression (NTFS). bd_fs_can_compress: 1 if the
 * volume holding path can compress files, 0 if not (exFAT, FAT32, any
 * other system). bd_fs_compressed: 1 if the file or folder is compressed,
 * 0 if not, -1 if it cannot be read. bd_fs_set_compressed: 0 when it is
 * changed and flushed (its data, rewritten in the new form, written out to
 * the drive), -1 when it is not changed, -2 when it is changed but the
 * flush failed (the drive did not confirm the data was written). A
 * folder set to compressed makes the files later made in it compressed;
 * files already in it stay as they are until set one by one.
 * bd_fs_size_on_disk: the room a file takes, or -1. */
int bd_fs_can_compress(const char *path);
/* The name of the file system holding path, as the system gives it
 * ("NTFS", "exFAT", "FAT32", "FAT" ...), into out. 0 on success, -1 if it
 * cannot be told. Elsewhere than Windows only Linux tells, and only "FAT"
 * (which may be FAT32 or older), "exFAT" or "other". */
int bd_fs_name(const char *path, char *out, size_t cap);
/* 1 if the volume holding path is locked by BitLocker: plugged in, but
 * nothing on it can be read until it is unlocked (in Explorer, with its
 * password or recovery key). 0 if not, or if it cannot be told; always 0
 * elsewhere than Windows. */
int bd_volume_locked(const char *path);
/* Does the file system of the volume holding path say it needs a check?
 * Windows keeps a volume marked so ("dirty") from when it was in use at a
 * power cut or was pulled out while being written to, and on NTFS also
 * when it found damage, until it is checked (chkdsk, Explorer's Check).
 * On FAT and exFAT, which keep no log, a cut between the two halves of a
 * rename can leave two names using one chain of clusters: removing either
 * frees clusters the other still uses (docs/DESIGN.md). 1 it needs a
 * check, 0 it does not, -1 it cannot be told (a share of another PC, a file system that
 * does not say, an error). Asks the file system only: no administrator
 * rights, nothing changed. Always -1 elsewhere than Windows. Core code
 * asks through bd_needs_check (internal.h), which tests can stand in for. */
int bd_volume_needs_check(const char *path);
#ifdef _WIN32
/* The volume of this PC that holds path, seen through what stands for a
 * folder of it: a subst drive letter, a junction or link, a folder a disk
 * is mounted at, a share of this PC (mapped to a letter or not). out:
 * "\\\\?\\Volume{...}\\" or "X:\\". 0; 1 it is on another computer; -1 it
 * cannot be told. */
int bd_volume_here(const char *path, char *out, size_t cap);
#endif
int bd_fs_compressed(const char *path);
int bd_fs_set_compressed(const char *path, int on);
int64_t bd_fs_size_on_disk(const char *path);
/* The open file f, just made in a folder set to compressed, has its data
 * written as it is (on 0, while it is empty), or what is in it is made
 * small now (on 1, all of it written; the caller flushes it). NTFS keeps
 * 64 KB more of the drive for each 64 KB written into a file that is
 * compressed as it is written, until the drive is unplugged: 1.6 GB of
 * photos took 3.2 GB of a drive. Written whole and then compressed, or left
 * as it is, a file takes what it takes. 0, or -1 when nothing changed. */
int bd_file_set_compressed(FILE *f, int on);

/* 1 if the file this thread opened last with bd_fopen could not be opened,
 * or not read (bd_note_read_error), because another program has it open and
 * does not let others read it, or part of it (Windows: a sharing or lock
 * violation). Files are opened for reading with every sharing mode, so only
 * files locked against reading fail. */
int bd_open_was_in_use(void);
/* To be called as soon as a read of a file from bd_fopen fails, on the
 * thread that opened and read it: a program that locks a part of a file (a
 * mail store, a database) lets it be opened, and reading that part fails. */
void bd_note_read_error(void);
/* What bd_open_was_in_use says on this thread from now on: for a file
 * opened here and read on another thread, which was told there. */
void bd_open_in_use_is(int in_use);
/* 1 if another program has the file at path open to write to it (so what it
 * holds may be new though its dates are not: a file written through memory
 * gets its date when it is closed), 0 if none has, -1 if the system does not
 * say (POSIX: Linux tells it to the file's owner). */
int bd_open_to_write_elsewhere(const char *path);

/* Threads, for the few places that overlap work (a big copy, hashing during
 * a scan). Objects are heap-allocated; the functions returning pointers give
 * NULL when the OS refuses, and callers then do the work on their own
 * thread instead. */
typedef struct bd_thread bd_thread;
typedef struct bd_mutex bd_mutex;
typedef struct bd_cond bd_cond;
typedef void (*bd_thread_fn)(void *arg);
bd_thread *bd_thread_start(bd_thread_fn fn, void *arg);
void bd_thread_join(bd_thread *t); /* waits, then frees */
bd_mutex *bd_mutex_new(void);
void bd_mutex_free(bd_mutex *m);
void bd_mutex_lock(bd_mutex *m);
void bd_mutex_unlock(bd_mutex *m);
bd_cond *bd_cond_new(void);
void bd_cond_free(bd_cond *c);
void bd_cond_wait(bd_cond *c, bd_mutex *m);
void bd_cond_signal(bd_cond *c);
void bd_cond_broadcast(bd_cond *c);
/* Logical processors, at least 1. */
int bd_cpu_count(void);
/* Windows: the drive letters of the local disks plugged in now (fixed,
 * removable and RAM disks, not network drives, not A: or B:), a bit per
 * letter with A: as bit 0. 0 elsewhere. */
unsigned bd_drive_letters(void);

#ifdef _MSC_VER
#define BD_THREAD_LOCAL __declspec(thread)
#else
#define BD_THREAD_LOCAL __thread
#endif

/* A flag one thread sets and others read. */
#ifdef _MSC_VER
#include <intrin.h>
#define bd_flag_get(p) _InterlockedOr((volatile long *)(p), 0)
#define bd_flag_set(p, v) _InterlockedExchange((volatile long *)(p), (long)(v))
#else
#define bd_flag_get(p) __atomic_load_n((p), __ATOMIC_SEQ_CST)
#define bd_flag_set(p, v) __atomic_store_n((p), (long)(v), __ATOMIC_SEQ_CST)
#endif

/* Native separator for building paths. */
#ifdef _WIN32
#define BD_SEP '\\'
#else
#define BD_SEP '/'
#endif

#endif
