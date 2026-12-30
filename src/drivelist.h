/* What the folders of a drive list, for a look at all copies on it at once
 * (drivelook.c): its folder of this database is gone through once, and each
 * file's path and size are kept as one number. So whether a copy is there, of
 * the size it was written with, is no question to the drive. */
#ifndef BD_DRIVELIST_H
#define BD_DRIVELIST_H

#include "internal.h"

typedef struct {
    uint64_t *v; /* a number for each file's path and size, in order */
    size_t n, cap;
    int64_t in_top; /* of them, BRODALF's own: in no folder of that folder */
    int64_t folders;
    int done;    /* gone through to its end: what is not in it is not there, or in a folder that could not be listed */
    int stopped; /* the person asked for it */
    int64_t took_ms;
    char *closed; /* the first folder that could not be listed, in the database's folder */
    int64_t n_closed;
} bd_drive_list;

/* Lists dir, the database's folder on a drive, for at most max_ms (0: to its
 * end). heed: bd_catalog_cancel stops it; 0 when what is asked there was for
 * a job before this. files: about how many there are, for the progress ("look"), which is
 * shown once it takes a moment. Files may be listed with a size they had
 * before they were last written to: one that does not fit is to be asked
 * itself. */
/* For tests: how long listing a drive as it is plugged in may take (0: as
 * drivelook.c has it), and a wait before each hundredth folder, ms. */
extern int64_t bd_test_look_ms, bd_test_look_wait;
void bd_drive_list_make(bd_catalog *cat, const char *dir, int64_t max_ms, int64_t files, int heed, bd_drive_list *out);
/* A file of that size is listed at rel. */
int bd_drive_list_has(const bd_drive_list *l, const char *rel, int64_t size);
void bd_drive_list_free(bd_drive_list *l);
#endif
