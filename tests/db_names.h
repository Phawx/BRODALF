/* For tests that look at a database's copies on a drive: the tag in their
 * names (catalog-r<number>-<tag>.brodalf, and the lists beside them), which
 * is the line of the database, and a copy packed as the drives' are. */
#ifndef DB_NAMES_H
#define DB_NAMES_H

#include "internal.h"
#include "pagefile.h"

#include <stdio.h>

static inline const char *db_tag(bd_catalog *cat)
{
    static char tag[9];
    bd_line_tag(cat, tag);
    return tag;
}

static inline int db_put_bytes(void *ctx, const void *data, size_t n) { return fwrite(data, 1, n, (FILE *)ctx) == n ? 0 : 1; }

/* 0 when made; else another thread is in a transaction, or it cannot be. */
static inline int db_pack_to(bd_catalog *cat, const char *path)
{
    if (bd_pf_freeze(cat->pf, NULL) != BD_PF_OK) return -1;
    FILE *f = bd_fopen(path, "wb");
    int rc = f ? bd_pf_pack(cat->pf, 1, 0, db_put_bytes, f, NULL) : -1;
    if (f && fclose(f) != 0) rc = -1;
    bd_pf_thaw(cat->pf);
    return rc;
}

#endif
