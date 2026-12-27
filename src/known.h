/* What the catalog has of one backup root, in memory while the root is
 * scanned: a scan holds each file it finds against it without asking the
 * database. One pass over the root's rows fills it. About 80 bytes and the
 * name for each file or folder; the folder's path is kept once.
 *
 * It says how things were when the scan of the root began. Only its marks
 * (BD_KNOWN_SEEN and those after it) and the folders' IDs are kept up to date. */
#ifndef BD_KNOWN_H
#define BD_KNOWN_H

#include "brodalf.h"

#include <stddef.h>
#include <stdint.h>

enum {
    BD_KNOWN_DIR = 1,
    BD_KNOWN_DELETED = 2,
    BD_KNOWN_LEFT_OUT = 4,
    BD_KNOWN_ACK = 8,     /* deleted_ack */
    BD_KNOWN_CTIME = 16,  /* ctime_ns is not NULL */
    BD_KNOWN_TRAITS = 32, /* nodes.efs or data_bytes says something */
    BD_KNOWN_UNREAD = 64,
    BD_KNOWN_CLOUD = 128,         /* nodes.cloud is 1 */
    BD_KNOWN_CLOUD_CHANGED = 256, /* ... or 2 */
    /* Marks of the scan: */
    BD_KNOWN_SEEN = 512,     /* found again, whatever became of it */
    BD_KNOWN_WRITTEN = 1024, /* and nodes.last_seen_ms says so */
    BD_KNOWN_ONLINE = 2048,  /* found online-only again */
    BD_KNOWN_TURN = 4096,    /* read again by this scan, on a disk that keeps no change times */
    BD_KNOWN_READ = 8192     /* ... and as it was */
};

typedef struct {
    int64_t id, parent_id, version_id; /* 0: none */
    int64_t size, mtime_ns, btime_ns, ctime_ns;
    uint32_t name_at, folder;
    uint32_t attrs;
    uint32_t flags;
} bd_known_item;

typedef struct {
    size_t path_at, path_len; /* in text; "" the root itself */
    int64_t node_id;          /* the folder's own row; 0: none (or the root) */
    uint32_t first, n;        /* what is in it: order[first] and on, by name and then files before folders */
    uint32_t next;            /* in its hash bucket, + 1 */
} bd_known_folder;

typedef struct {
    bd_known_item *v; /* as read: by folder where the database has them so */
    size_t n, cap;
    uint32_t *order;
    char *text;
    size_t text_len, text_cap;
    bd_known_folder *f;
    size_t n_f, cap_f;
    uint32_t *bucket;
    size_t n_bucket;
    int64_t live_files; /* files not deleted */
    size_t last;        /* the folder of the row before */
} bd_known;

/* Read the rows of source_id. 0; -1 the database could not be read, -2 out of
 * memory. k is to be freed whatever comes back. */
int bd_known_load(bd_catalog *cat, int64_t source_id, bd_known *k);
/* The function of SQLite's it reads them with, made as a database opens. */
int bd_known_function(bd_catalog *cat);
void bd_known_free(bd_known *k);

/* The folder at path (path_len bytes), or NULL when the catalog has none
 * there. Until the next bd_known_put_folder. */
bd_known_folder *bd_known_find_folder(bd_known *k, const char *path, size_t path_len);
/* The folder at path has the row node_id (made or renamed by the scan). 0 or
 * -2. */
int bd_known_put_folder(bd_known *k, const char *path, size_t path_len, int64_t node_id);

#define bd_known_name(k, item) ((k)->text + (item)->name_at)
/* The file or folder at rel, or NULL. */
bd_known_item *bd_known_find(bd_known *k, const char *rel, int is_dir);
/* The path of item, malloc'd. */
char *bd_known_rel(const bd_known *k, const bd_known_item *item);

#endif
