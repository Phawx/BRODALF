/* Which physical disk each drive and backup root is on (the table disks),
 * and how each drive stands: whether its copies count (media.standing).
 * docs/DESIGN.md, "Which disk a drive is on". */
#ifndef BD_DISKS_H
#define BD_DISKS_H

#include "internal.h"

/* What a disk says about itself, and the volume read on it. "" and 0: it
 * does not say. */
typedef struct {
    char model[128], serial[128], volume[64], table[96]; /* table: bd_drive_hw.disk_id */
    int64_t bytes;
} bd_disk_ident;

void bd_disk_ident_of(const bd_drive_hw *hw, bd_disk_ident *out);
/* From five columns of media_hardware: model, serial, volume_serial, table_id, disk_bytes. */
struct sqlite3_stmt;
void bd_disk_ident_col(struct sqlite3_stmt *q, int col, bd_disk_ident *out);
/* A serial number that tells one disk from another: 4 characters or more,
 * and not only zeros. */
int bd_serial_tells(const char *s);
int bd_same_serial(const char *a, const char *b);
/* Two sizes that can be of one disk: a USB case may keep a little of it, or
 * round it down to bigger sectors. 1 too when one is not known. */
int bd_disk_sizes_fit(int64_t a, int64_t b);

/* Two readings against each other. one_drive 1: both are of one drive, with
 * its ID file, at two times; 0: of two drives or folders. */
typedef enum {
    BD_DISK_OTHER = -1,  /* two disks (or, one_drive, not the volume it was) */
    BD_DISK_UNTOLD = 0,  /* they say too little */
    BD_DISK_CASE = 1,    /* one disk in two USB cases, or a disk and its sector copy: another serial number, but the
                            partition table's ID (or, one_drive, the volume) is the same */
    BD_DISK_VOLUME = 2,  /* one volume, or a sector copy of it: the volume's serial number */
    BD_DISK_TABLE = 3,   /* the same partition table's ID */
    BD_DISK_SERIAL = 4   /* the same serial number */
} bd_disk_same;
bd_disk_same bd_disk_compare(const bd_disk_ident *a, const bd_disk_ident *b, int one_drive);

/* Decide which disk a drive (media_id), a backup root (source_id) or a
 * folder not set up yet (both 0) at root is on, hw being what is read there
 * now. With write 1 the answer is kept: rows found to be one disk are
 * merged, those found to be two are told apart. This is the only place that
 * decides it. */
typedef struct {
    int64_t disk;     /* the row of disks; 0 a disk not known yet (write 0 only) */
    int moved;        /* a drive: it is not on the disk it was on at the last reading */
    int other_case;   /* a drive: BD_DISK_CASE against its last reading */
    int64_t beside;   /* a drive plugged in now on the same device, or 0 */
} bd_disk_where;
bd_status bd_disk_resolve(bd_catalog *cat, int64_t media_id, int64_t source_id, const char *root, const bd_drive_hw *hw, int write,
                          bd_disk_where *out);
/* The drive, just set up on a disk that shows hw, is another disk than those it shares
 * a serial number, a partition table's ID or a volume's number with, as the person
 * said: a dock gives every disk in it one, and an image every disk it is written to.
 * Not where the numbers say that they are partitions of one disk, or the other one is
 * plugged in; from then on those numbers tell none of them. */
void bd_disk_apart(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw);
/* The drive is set up again on its disk, formatted: what that disk said is forgotten,
 * and read again. That it is another disk than those that look like it is not. */
void bd_disk_read_anew(bd_catalog *cat, int64_t media_id);
/* The drives' own readings of a serial number that several disks have, as
 * some USB cases give every disk in them one: 1 if ident's is such. */
int bd_serial_shared(bd_catalog *cat, const bd_disk_ident *ident);
/* The last reading of a drive: 1, 0 when it was never read. */
int bd_disk_last(bd_catalog *cat, int64_t media_id, bd_disk_ident *out);
/* a, a drive's last reading, and b are one disk that was formatted in between:
 * another volume, and nothing says that there are two. A disk with no partition
 * table's ID and no serial number never is surely the same. */
int bd_disk_formatted(const bd_disk_ident *a, const bd_disk_ident *b);
/* The numbers that partitioning and formatting give, not the maker, are others: the
 * partition table's ID, or, where one does not say it, the volume's. With one serial
 * number the two are then a disk partitioned or formatted anew, or two disks in one
 * dock, USB case or card reader, which gives every disk in it its own. */
int bd_disk_other_numbers(const bd_disk_ident *a, const bd_disk_ident *b);
/* The database schema of db, another copy of this one, had the drive (its
 * number there) on this very disk at its last reading: 1. */
int bd_disk_read_by(sqlite3 *db, const char *schema, int64_t media_id, const bd_disk_ident *now);

/* The disk me looks like the drive's, and is known to be another one, or was said to be
 * (drivefind.c). */
int bd_told_apart(bd_catalog *cat, int64_t media_id, const bd_disk_ident *me);

/* How a drive stands. Several can hold at once. */
enum {
    BD_STAND_LOST = 1,        /* marked lost ... */
    BD_STAND_BROKEN = 2,      /* ... or broken (media.retired_ms: when) */
    BD_STAND_WIPED = 4,       /* its disk was found without its copies: no BRODALF folder, or none of them in it (wiped_ms: when) */
    BD_STAND_TWICE = 8,       /* its ID is on two disks at once (doubt_root, doubt_other) */
    BD_STAND_OTHER_DISK = 16, /* it turned up on another disk than before */
    BD_STAND_OLDER = 32,      /* files copied to it last are not on it: an older copy of it */
    BD_STAND_FAILING = 64,    /* its health data says so */
    BD_STAND_TEST_FAILED = 128, /* it holds less than it says */
    BD_STAND_MAYBE_WIPED = 256, /* as last looked: a disk is where it was, without its copies, that says nothing of
                                   itself; its copies count */
    BD_STAND_HIT = 512,       /* many of its copies were found replaced by other files or contents, as ransomware leaves
                                 them: nothing is written to it until every copy on it was checked, or it is set up again */
    BD_STAND_MOVED = 2048,     /* its BRODALF folder was found on its disk under another name or in another folder (media.seen_at, belongs_at) */
    BD_STAND_LIKELY_WIPED = 4096, /* a disk was found without its copies that looks like its own, and says too little to be sure (seen_at) */
    BD_STAND_TOLD_APART = 32768,  /* ... and the person said of each such disk that it is another one: its copies count once the
                                     drive itself was plugged in (drivefind.c) */
    BD_STAND_READ_ERRORS = 1024 /* it gave read errors, and no check read every copy on it since; its other copies count */
};
#define BD_STAND_TEST_FAILED_NO 128 /* for SQL */
#define BD_STAND_UNSURE_WIPED_NO 4352 /* BD_STAND_MAYBE_WIPED or BD_STAND_LIKELY_WIPED */

/* Of another disk of a drive (otherdisk.c) alone: */
#define BD_STAND_PARTLY_NO 8192       /* it was only seen beside the drive: its copies are those that the drive has no good one of */
#define BD_STAND_MAYBE_OTHER_NO 16384 /* the drive was found to be an older copy of itself: the disk with what it had may be the same one,
                                         that lost it */
enum { BD_STAND_PARTLY = BD_STAND_PARTLY_NO, BD_STAND_MAYBE_OTHER = BD_STAND_MAYBE_OTHER_NO };
#define BD_STAND_DOUBT (BD_STAND_TWICE | BD_STAND_OTHER_DISK | BD_STAND_OLDER)
/* Set and clear bits: 1 when that changed anything. */
int bd_drive_stand(bd_catalog *cat, int64_t media_id, int set, int clear);
/* 1 if drive has any of these. */
int bd_drive_stands(bd_catalog *cat, int64_t media_id, int bits);

/* Its ID turned up where it should not: BD_STAND_TWICE, _OTHER_DISK or
 * _OLDER, at root (and other_root). 1 when that is news. */
int bd_drive_doubt(bd_catalog *cat, int64_t media_id, int bit, const char *root, const char *other_root);
/* A check read every copy, or it was set up again: nothing is in doubt. */
void bd_drive_doubt_over(bd_catalog *cat, int64_t media_id);

/* ---- What another copy of the database knows (drivenews.c, drivefind.c) ---- */

/* When media.standing changed is kept from now on (a trigger), for the session.
 * Not while cat->stand_quiet. 0, or -1. */
int bd_drive_times_sql(bd_catalog *cat);
/* Of the drive here, and as the copy attached as "theirs" has it (there its number
 * in it), the newest news holds here from now on. 0, or -1. */
int bd_drive_news_join(bd_catalog *cat, int64_t here, int64_t there);
/* 1 if the copy of the database theirs, not attached, has news of a drive that this
 * one knows; 0 none; -1. */
int bd_drives_news(bd_catalog *cat, sqlite3 *theirs);
/* The same for the disks that look like the drive's (setting alike_disks, theirs as it
 * is there). seen, seen_there: when the drive itself was last seen in each; is: its
 * disk there. 1 when one is asked about or spoken of that was not, or the other way. */
int bd_alike_join(bd_catalog *cat, int64_t media_id, int64_t seen, const char *theirs, const bd_disk_ident *is, int64_t seen_there, int write);
/* pairs: a query for rows (x, y, at). Drive y was set up at that time on the disk it
 * is on, and x, not seen since, was not known where that was done: if that disk is x's,
 * x is wiped; if it may be, its copies count once it was plugged in. 0, or -1. */
int bd_drives_held(bd_catalog *cat, const char *pairs);
/* The same for a drive just known, against the disks met since it was last seen. */
int bd_drive_held_against_met(bd_catalog *cat, int64_t media_id);

/* ---- The other disks of a drive (otherdisk.c) ----------------------------- */

/* Before a drive is noted as plugged in: how its row is now. */
void bd_other_disk_before(bd_catalog *cat, int64_t media_id);
/* The drive is plugged in at root, on a disk that says now of itself, (NULL: as it was read last), and it is
 * not the one it was on: what is recorded of that one is kept as another disk's,
 * and what was once recorded of the one at root is the drive's again. maybe: only
 * its files say so (BD_STAND_OLDER). 0, or -1. */
int bd_other_disk_keep(bd_catalog *cat, int64_t media_id, const char *root, const bd_disk_ident *now, int maybe);
/* The drive is plugged in at root, and is where it was before as well: two disks,
 * whatever they say of themselves (a copy made sector by sector). own: the disk at
 * root, when its serial number says that it is the drive's own: what is where that
 * was is another disk then, unless it has the same number. */
int bd_other_disk_still_there(bd_catalog *cat, int64_t media_id, const char *root, const bd_disk_ident *own);
/* now is one of the drive's other disks, by its serial number. */
int bd_other_disk_known(bd_catalog *cat, int64_t drive, const bd_disk_ident *now);
/* The other disks of the drive that are now, before it was formatted: taken off.
 * How many others are left. */
int bd_other_disk_formatted(bd_catalog *cat, int64_t drive, const bd_disk_ident *now);
/* The drive is at root, and no serial number says on which disk: it has copies there that
 * only another of its disks is on record for, or, back 1, that were gone from it when
 * it was looked at last. So it is another disk than the last one. They are on its
 * record now, for a check to read. */
int bd_other_disk_tells(bd_catalog *cat, int64_t drive, const char *root, const bd_disk_ident *now, int back);
/* The drive is plugged in, and its ID is at root too: that disk is connected as
 * the other one. Its row, or 0. */
int64_t bd_other_disk_beside(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
/* The same for a disk at root whose ID file is from before the drive was set up
 * again: only one that is known for a disk the drive was on before. */
int64_t bd_other_disk_old(bd_catalog *cat, int64_t media_id, const char *root, bd_log_fn log, void *log_ctx);
/* Copies of the drive were found not to be good: whether the disk plugged in
 * beside it, that was never the drive, has them. */
void bd_other_disks_look_again(bd_catalog *cat, int64_t media_id);
/* The drive at root, in doubt, was looked at and lacks copies: what its other
 * disks have at another place is looked for there. */
void bd_other_disks_look_drive(bd_catalog *cat, int64_t media_id, const char *root);
/* Every copy on the drive was checked. */
void bd_other_disks_settle(bd_catalog *cat, int64_t media_id);
/* The disk at root is to be a drive of its own: if the drive's row is that disk,
 * the drive goes on as the one it was on before. 0, or -1. */
int bd_other_disk_split(bd_catalog *cat, int64_t media_id, const char *root);
/* The row of the drive's other disk that is connected at root, or 0; and that
 * row, no longer another disk of the drive. */
int64_t bd_other_disk_at(bd_catalog *cat, int64_t media_id, const char *root);
/* The same by the database's folder on it (bd_media_catalog_dir). */
int64_t bd_other_disk_of_folder(bd_catalog *cat, int64_t media_id, const char *dir);
void bd_other_disk_drop(bd_catalog *cat, int64_t other);
/* Taking in what another copy of the database knows ("theirs", takein.c): which
 * of its rows of a drive and its other disks are which here, by the disk, in
 * temp.take_media(t, m, added). here: the row here of the disk the copy is on, or
 * 0. Those that no row here is for are left out, for bd_other_disk_as: the uuid
 * and the name of a row for the disk that row t there is, if the drive is known
 * here; 1 if so, 0 if it is not. */
int bd_other_disks_join(bd_catalog *cat, int64_t here);
int bd_other_disk_as(bd_catalog *cat, int64_t t, char uuid[80], char *name, size_t cap);
int bd_has_other_disks(bd_catalog *cat, int64_t media_id);
/* What the disk says of itself is kept with the row. */
void bd_hw_keep(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw);

/* media.c's, for disks.c. */
int bd_same_root(const char *a, const char *b);
int bd_holds_media_id(bd_catalog *cat, const char *root, const char *uuid);
#endif
