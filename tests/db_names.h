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
    int rc = f ? bd_pf_pack(cat->pf, NULL, 1, 0, db_put_bytes, f, NULL) : -1;
    if (f && fclose(f) != 0) rc = -1;
    bd_pf_thaw(cat->pf);
    return rc;
}

/* A database file as it is now, open or not, with what is in its log: what a
 * cut at this moment would leave. 0 when copied. */
static inline int db_copy_one(const char *from, const char *to)
{
    FILE *in = bd_fopen(from, "rb"), *out = in ? bd_fopen(to, "wb") : NULL;
    static char buf[65536];
    size_t n;
    int rc = out ? 0 : -1;
    while (rc == 0 && (n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) rc = -1;
    if (in) fclose(in);
    if (out && fclose(out) != 0) rc = -1;
    return rc;
}

static inline int db_copy_as_cut(const char *from, const char *to)
{
    char log[2100], to_log[2100];
    bd_stat_t st;
    snprintf(log, sizeof(log), "%s-wal", from);
    snprintf(to_log, sizeof(to_log), "%s-wal", to);
    if (db_copy_one(from, to) != 0) return -1;
    if (bd_stat(log, &st) == 0) return db_copy_one(log, to_log);
    if (bd_stat(to_log, &st) == 0) bd_remove(to_log);
    return 0;
}

#endif
