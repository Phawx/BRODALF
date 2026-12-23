/* The .brodalf file as a database used in place.
 *
 * The file is two headers (dbheader.h) and then an ordinary SQLite database,
 * read and written through a layer of our own under SQLite (a VFS over the
 * system's default one):
 *
 *  - Every page, and every frame of the log beside the file (<file>-wal),
 *    carries a check bound to its place and to this file: BLAKE3, or in an
 *    encrypted file XChaCha20-Poly1305 with a new random nonce each time it
 *    is written. Pages of guards hold the check each page has now, up to the
 *    header; so an older page put back, or a write the disk lost, shows too.
 *  - Encrypted, nothing of the database is ever on a disk in clear: not in
 *    the file, not in the log, not in SQLite's temporary files.
 *  - A commit is on the disk when it returns. A cut at any moment leaves the
 *    state after some whole commit, never one before the last that returned.
 *  - One process has the file open for writing, alone; or several read it.
 *
 * What it cannot show: a whole file (and its log) put back as it once was is
 * a good file. Its header's number and save id then are older than those of
 * the copies on the drives (bd_dbh_order). And a log left by a crash (at any
 * other time there is none) looks the same whether the power went before its
 * end was written or its end was damaged or cut off afterwards: the state
 * after the last commit that is whole is given (report.log_tail counts what
 * follows it). Damage before that is always seen.
 *
 * A path that is a link: the file it leads to is used, and the log lies
 * beside that. The folder must take new files, or the first commit fails with
 * SQLITE_CANTOPEN. */
#ifndef BD_PAGEFILE_H
#define BD_PAGEFILE_H

#include "dbheader.h"

#include "sqlite3.h"

#include <stddef.h>
#include <stdint.h>

typedef struct bd_pf bd_pf;

enum {
    BD_PF_OK = 0,
    BD_PF_NOMEM,
    BD_PF_NOT_FOUND,
    BD_PF_EXISTS,
    BD_PF_BUSY,         /* another BRODALF has it open, or a program holds it */
    BD_PF_NO_ACCESS,    /* write-protected, or not this account's: try BD_PF_READ */
    BD_PF_NOT_OURS,     /* not a BRODALF file */
    BD_PF_OTHER_FORMAT, /* of another version of BRODALF */
    BD_PF_PACKED,       /* a packed copy: bd_pf_unpack */
    BD_PF_NEEDS_KEY,
    BD_PF_WRONG_KEY,
    BD_PF_DAMAGED,
    BD_PF_LOG_MISSING,  /* the newest changes were in <file>-wal, which is gone */
    BD_PF_LOG_FOREIGN,  /* <file>-wal belongs to another state of the file (one of another file altogether is set
                         * aside, when the file needs none) */
    BD_PF_FULL,         /* no room */
    BD_PF_IO,
    BD_PF_DB            /* SQLite says something else is wrong */
};

typedef struct {
    int code;
    char text[256];     /* plain words, no path in them */
    uint32_t page;      /* damaged: the page; 0 none in particular */
    int log_tail;       /* frames after the last whole commit in a log a crash left */
    int recovered;      /* changes were taken from a log a crash left */
    int log_aside;      /* a log of another database lay beside the file: it has the name <file>-wal-unused-N now, N this */
    int log_needed;     /* LOG_FOREIGN: the file says that its newest changes are in a log of its own */
} bd_pf_report;         /* every function takes NULL for one */

/* ---- The database in place ------------------------------------------------ */

/* A new, empty database (WAL, 4 KB pages) at path, which must not be there.
 * Of h, what describes the save is taken (flags ENCRYPTED and HAS_RECOVERY,
 * ids, number, ancestry, key blocks); key: the master key when ENCRYPTED. */
int bd_pf_create(const char *path, const bd_dbheader *h, const uint8_t *key, bd_pf_report *rep);

enum {
    BD_PF_READ = 1,        /* nothing is written anywhere, also not a log or a lock file */
    BD_PF_WITHOUT_LOG = 2, /* after LOG_MISSING or LOG_FOREIGN: the state without it, when that is whole.
                            * A log that belongs elsewhere is set aside under another name, not removed. */
    BD_PF_SALVAGE = 4,     /* with READ: take pages that are whole in themselves though the guards do not vouch for them */
    BD_PF_SCRATCH = 16,    /* with READ: the connection can be written to; that stays in memory and is gone at closing */
    BD_PF_LOCK_ELSEWHERE = 8 /* go on where the file system has no locks: the caller sees to it that one has it */
};
/* key may be NULL to find out (NEEDS_KEY). A plain file ignores it: see
 * bd_pf_header()->flags. */
int bd_pf_open(const char *path, const uint8_t *key, int flags, bd_pf **out, bd_pf_report *rep);
/* The connection: ready to use, synchronous=FULL. It is bd_pf's: closed by
 * bd_pf_close. After an SQLITE_IOERR, SQLITE_CORRUPT or SQLITE_NOTADB ask
 * bd_pf_damage. PRAGMA journal_mode, locking_mode and synchronous are fixed. */
sqlite3 *bd_pf_db(bd_pf *pf);
/* The database of of, open for reading, for the connection db to ask too, as
 * "as.table". Outside a transaction; db's DETACH before of is closed. An
 * SQLite code. */
int bd_pf_attach(bd_pf *of, sqlite3 *db, const char *as);
/* Folds the log into the file and removes it. Changes that could not be
 * folded stay in the log, safe, and the next opening takes them from there:
 * then the result is not OK, but the file is closed. BD_PF_BUSY: a statement
 * is not finalized; nothing is closed. */
int bd_pf_close(bd_pf *pf, bd_pf_report *rep);
/* 1 and the first damage met since the file was opened; else 0. */
int bd_pf_damage(bd_pf *pf, bd_pf_report *rep);
/* Folds the log, then reads every page and guard. tick may be NULL; non-zero from it stops (IO). */
int bd_pf_verify(bd_pf *pf, int (*tick)(void *ctx, int64_t done, int64_t total), void *ctx, bd_pf_report *rep);
/* While on, a commit returns before it is on the disk: a cut may lose it, and
 * those after it, never one that was flushed. For notes that are read again
 * anyway. Off again, the next commit flushes all; bd_pf_flush does so at once.
 * Gives what it was. bd_pf_flush also gives, once, the error of a commit that
 * failed since it was last called: something may not have been written, also
 * where nobody looked. */
int bd_pf_lazy(bd_pf *pf, int on);
int bd_pf_flush(bd_pf *pf, bd_pf_report *rep);
/* The master key the file is encrypted with: 1, or 0 when it is not. */
int bd_pf_key(bd_pf *pf, uint8_t key[32]);
/* Can a change be written? Opens the log, which the first change would make:
 * 0, or the system's error (EIO when it gave none). */
int bd_pf_ready(bd_pf *pf);
/* 0 when the file cannot be read any more: its disk went away. */
int bd_pf_there(bd_pf *pf);
/* 1 once a read, a write or a flush failed as they do when the disk is
 * pulled out (not: full, write-protected, in use): the file is to be closed
 * and opened again, also when the disk is back. Asks the disk nothing. */
int bd_pf_away(bd_pf *pf);
/* The log into the file now (after a big job, before a copy is made). */
int bd_pf_fold(bd_pf *pf, bd_pf_report *rep);

/* ---- The header ------------------------------------------------------------ */

const bd_dbheader *bd_pf_header(bd_pf *pf);
/* Ids, number, time, ancestry and key blocks for the next header. It goes to
 * the disk with the next folding, at the latest at closing: with no flush of
 * its own when anything else changed. After a crash the header can thus be
 * older than the database: keep number and save id in a table too, written in
 * the same transaction, and set the header again when they differ. */
void bd_pf_set_header(bd_pf *pf, const bd_dbheader *h);
/* New key blocks around the same master key (in a file that is not encrypted:
 * the key its encrypted drives have): no page is written again. On the disk in both headers when it returns, so the old passphrase opens nothing. */
int bd_pf_set_key_blocks(bd_pf *pf, const uint8_t key_block[BD_DBH_KEY_BLOCK], const uint8_t *recovery_block, bd_pf_report *rep);
/* Encryption turned on or off, or a new master key: every page is written
 * into a new file beside it, which then takes its place; the database stays
 * open, its connection and TEMP tables too. new_h: flags and key blocks for
 * it (the rest is kept). A cut leaves the old file or the new one. The old
 * file's bytes stay on the disk until something is written over them, which
 * a program cannot make sure of. BD_PF_BUSY inside a transaction or a query.
 * When it fails the database goes on as it was; whether the file is
 * encrypted then bd_pf_header says (its new name may only not have been
 * confirmed). */
int bd_pf_recrypt(bd_pf *pf, const bd_dbheader *new_h, const uint8_t *new_key, bd_pf_report *rep);
/* For bd_dbh_read: 1 when this process has the file open. */
int bd_pf_header_if_open(const char *path, bd_dbheader *out);

/* ---- Packed copies ---------------------------------------------------------- */

/* freeze folds the log and from then on leaves the file's pages alone, so
 * that they stay the state of this moment, while the database goes on being
 * used and changed (changes gather in the log). pack may run in another
 * thread between freeze and thaw. A file opened for reading needs neither. */
int bd_pf_freeze(bd_pf *pf, bd_pf_report *rep);
void bd_pf_thaw(bd_pf *pf);
/* The header, then all pages, zstd at level (1 is good), sealed when the
 * database is, handed to write in order. What was deleted from the database
 * is left out. write gives 0, or anything else to stop (IO). threads: how
 * many pack beside each other; 0: as the PC has. */
typedef int (*bd_pf_write_fn)(void *ctx, const void *data, size_t n);
/* key: NULL, or what to seal it with although the database itself is not
 * encrypted: the key its key block holds. */
int bd_pf_pack(bd_pf *pf, const uint8_t *key, int level, int threads, bd_pf_write_fn write, void *ctx, bd_pf_report *rep);
/* A packed copy as a database at to, which must not be there. to NULL: read
 * it through and say whether it is whole. */
int bd_pf_unpack(const char *from, const uint8_t *key, const char *to, bd_pf_report *rep);

/* Tests, before anything is opened: fewer entries in a guard page, so that a
 * small database has all levels (0: as always); the block no page may use
 * (locks lie there) nearer to the start (0: as always). */
extern uint32_t bd_test_pf_fan, bd_test_pf_lock_block;

#endif
