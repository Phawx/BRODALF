/* A packed copy of a database unpacked among the temp files, to ask it
 * something (lineage.c). */
#ifndef BD_LOOK_H
#define BD_LOOK_H

#include "internal.h"
#include "pagefile.h"

typedef struct { char *tmp; bd_pf *pf; } bd_look;
/* A BD_PF_ code; bd_look_close in any case. key: the master key, or NULL.
 * scratch: it can be written to, and that is gone at closing. */
int bd_look_open(const char *path, const uint8_t *key, int scratch, bd_look *l, bd_pf_report *rep);
void bd_look_close(bd_look *l);
/* That code as an error about the copy at path. */
bd_status bd_copy_status(bd_catalog *cat, const char *path, int code, const bd_pf_report *rep);
#endif
