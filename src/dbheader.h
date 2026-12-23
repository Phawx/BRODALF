/* The header of a .brodalf file: 4 KB that can be read without a key and
 * without opening the database, so that which of two files is the newer, and
 * whether a passphrase opens one, is known from the headers alone.
 *
 * The database on the PC begins with two such headers, written in turn (a
 * cut while one is written leaves the other whole; pagefile.c decides which
 * counts). A packed copy on a drive begins with one.
 *
 * It holds no name of a file or folder and no count of files. In an encrypted
 * file it stays readable: who has the file sees how many saves it had, when
 * the last one was, and how big it is. */
#ifndef BD_DBHEADER_H
#define BD_DBHEADER_H

#include <stdint.h>

#define BD_DBH_SIZE 4096
#define BD_DBH_FORMAT 3
#define BD_DBH_ANCESTORS 32
#define BD_DBH_KEY_BLOCK 96
#define BD_DBH_ROOTS 64

enum {
    BD_DBH_ENCRYPTED = 1,    /* key_block opens with the passphrase */
    BD_DBH_PACKED = 2,       /* a packed copy: zstd, not a database in place */
    BD_DBH_HAS_RECOVERY = 4, /* recovery_block is set */
    /* The next two are pagefile.c's own. */
    BD_DBH_LOG_NEEDED = 8,   /* the newest changes are in the log beside the file */
    BD_DBH_TWIN = 16         /* the same as the other header, which was on the disk before this was written */
};

/* A save of another line that this file holds, with all it came from. Of
 * that line it so holds the numbers up to sure, and the save last itself;
 * those between are in doubt, when two files went on in one line (last ==
 * sure: they are not). A line can be there more than once. */
typedef struct {
    uint8_t line[16];
    uint64_t sure, last;
    uint8_t save[16]; /* zeros: not known */
} bd_dbh_ancestor;

typedef struct {
    uint32_t flags;
    uint8_t catalog_id[16];
    uint8_t save_id[16];
    uint8_t line_id[16];
    uint64_t number;   /* saves in this line; only grows */
    int64_t saved_ms;  /* for showing, never for deciding which is newer */
    uint32_t n_ancestors;     /* those given here, the newest first */
    uint32_t ancestors_total; /* and how many there are in all */
    bd_dbh_ancestor ancestor[BD_DBH_ANCESTORS];
    uint8_t key_block[BD_DBH_KEY_BLOCK];
    uint8_t recovery_block[BD_DBH_KEY_BLOCK];

    /* What follows is pagefile.c's: callers leave it alone. */
    uint8_t file_id[16];      /* this file, made new whenever a file is written anew */
    uint8_t prev_file_id[16]; /* the file it took the place of */
    uint64_t seq;             /* the higher of the two headers was written last */
    uint32_t page_size, fan, n_pages;
    uint64_t log_gen;         /* the log last folded into the file, */
    uint8_t log_id[16];
    uint32_t log_frames;      /* and how many of its frames are in it */
    uint8_t root[BD_DBH_ROOTS][16]; /* what the topmost guard pages must be */
} bd_dbheader;

/* key: the database's master key for an encrypted file (flags), else NULL. */
void bd_dbh_encode(const bd_dbheader *h, const uint8_t *key, uint8_t out[BD_DBH_SIZE]);

enum {
    BD_DBH_OK = 0,
    BD_DBH_NOT_OURS = -1, /* does not begin like a BRODALF file */
    BD_DBH_OTHER_FORMAT = -2, /* of another version of BRODALF */
    BD_DBH_DAMAGED = -3,
    BD_DBH_CANNOT_READ = -4,
    BD_DBH_KEY_WRONG = -5
};
/* The checksum alone: good without the key, but no proof against somebody
 * who changed the file on purpose; bd_dbh_check_key is. */
int bd_dbh_decode(const uint8_t in[BD_DBH_SIZE], bd_dbheader *out);
int bd_dbh_check_key(const uint8_t in[BD_DBH_SIZE], const uint8_t key[32]);

/* The header of the file at path that was written last, for looking only: a
 * file that was in use at a power cut is judged by bd_pf_open. Of a file this
 * process has open it gives what is in memory, without touching the file. */
int bd_dbh_read(const char *path, bd_dbheader *out);

/* a against b, by lines and numbers, never by a clock. */
enum { BD_DBH_SAME, BD_DBH_OLDER, BD_DBH_NEWER, BD_DBH_APART };
int bd_dbh_order(const bd_dbheader *a, const bd_dbheader *b);

#endif
