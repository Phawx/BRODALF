/* What every copy of the database on a drive has in its list of the drive
 * (drivesays.c): what stands at a place is held against all of them before it
 * is called missing, damaged or replaced. */
#ifndef BD_DRIVESAYS_H
#define BD_DRIVESAYS_H

#include "internal.h"
#include "look.h"

typedef struct bd_drive_says bd_drive_says;

typedef enum {
    BD_SAYS_NOTHING, /* no list explains it: it is missing, damaged or replaced */
    BD_SAYS_OTHER,   /* other contents that BRODALF backed up are there */
    BD_SAYS_GONE,    /* nothing is there, and it is known why: the drive was emptied since */
    BD_SAYS_UNTOLD,  /* an encrypted copy of BRODALF's is there; which one cannot be told */
    BD_SAYS_PERHAPS, /* a list on the drive that may tell cannot be opened */
    BD_SAYS_MORE     /* drivesays.c's own */
} bd_says_what;

/* Files that may still be read to tell what they are. strange: one was
 * nothing any list knows, so no size alone is believed any more. */
#define BD_SAYS_READ_SIZE ((int64_t)16 << 20)
typedef struct { int left, strange; int64_t bytes, until_ms; } bd_says_reads;

/* dir: the drive's folder of this database. The open database's own list is
 * the first, those of the copies on the drive that know what it does not are
 * after it. NULL: out of memory, or no such drive. */
bd_drive_says *bd_drive_says_open(bd_catalog *cat, int64_t media_id, const char *dir);
void bd_drive_says_close(bd_drive_says *d);
int bd_drive_says_lists(const bd_drive_says *d);
/* Copies there that cannot be opened: */
enum { BD_SAYS_LOCKED = 1, BD_SAYS_DAMAGED = 2, BD_SAYS_NOT_NOW = 4 /* no room among the temp files, say: what they explain is left as it is */ };
int bd_drive_says_unread(const bd_drive_says *d);
/* A list to ask, with the drive's number in it. */
sqlite3 *bd_drive_says_db(const bd_drive_says *d, int list, int64_t *media_id, int *encrypted);
int64_t bd_drive_says_emptied(const bd_drive_says *d, int list); /* when it was set up again as wiped; 0 never */
/* One of the lists on the drive has something at the place rel. */
int bd_drive_says_listed(bd_drive_says *d, const char *rel);
/* The contents hash, of size bytes, are known: of a version of the file whose
 * place rel is, or, when they are not empty, of any. BD_SAYS_OTHER or
 * _NOTHING. */
bd_says_what bd_drive_says_holds(bd_drive_says *d, const char *rel, const char *hash, int64_t size);
/* list has a copy with the contents hash at rel (path), written then and found
 * so last at news, and it is not there as written. st: the file that is, or
 * NULL. b: what may be read for it. */
bd_says_what bd_drive_says_why(bd_drive_says *d, int list, const char *path, const char *rel, const char *hash, int64_t written_ms, int64_t news, int sealed,
                               const bd_stat_t *st, bd_says_reads *b);

#endif
