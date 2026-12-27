/* A folder tree read by several threads, told in one order.
 *
 * It reports what bd_walk reports (platform.h: links never followed, mounted
 * disks entered, a file's own size and times and not those its folder keeps,
 * every name whatever is in it, the same errors in the same words), folder by
 * folder instead of file by file, and more of each file. Threads read ahead;
 * the callback runs on the caller's thread, one folder at a time, and always
 * in the same order: a folder, then each folder in it with all it holds,
 * names in the order of their UTF-8 bytes. Nothing in what is told depends on
 * how many threads there were or which was first. */
#ifndef BD_WALK_H
#define BD_WALK_H

#include "platform.h"

#include <stddef.h>
#include <stdint.h>

/* What a folder is on, as far as reading it by several threads goes. */
typedef enum {
    BD_WALK_ON_UNKNOWN, /* four */
    BD_WALK_ON_SSD,     /* no seeks: a thread a processor, 4 to 8 */
    BD_WALK_ON_HDD,     /* one head: two */
    BD_WALK_ON_FAT,     /* FAT, exFAT, whatever the drive: the system does one thing at a time there: two */
    BD_WALK_ON_NETWORK, /* mostly waiting for answers */
} bd_walk_media;
/* Asks the system, reads nothing of the folder: Linux queue/rotational,
 * Windows IncursSeekPenalty, both the file system's name. */
bd_walk_media bd_walk_media_of(const char *path);
/* The threads (the caller's included) a walk there takes when not told. */
int bd_walk_threads_for(bd_walk_media media);

typedef struct {
    const char *name; /* UTF-8 as BRODALF keeps names; ends with a 0 */
    size_t name_len;
    bd_stat_t st; /* just what bd_walk hands over */
    /* A folder that will be walked: 1. The callback may set it to 0: nothing
     * in that folder is told. (It may have been read ahead; a filter in
     * bd_walk_opts keeps it from being read at all.) */
    int enter;
    uint32_t attrs;       /* Windows' file attributes; elsewhere st_mode */
    uint32_t reparse_tag; /* Windows; 0: not a reparse point */
    uint32_t links;       /* names (hard links); 0: not known */
    int64_t btime_ns;     /* made; unlike st.btime_ns also on Linux; 0: not known */
    int64_t allocated;    /* bytes it takes on the disk; -1: not known */
    /* The file on its volume: volume and id together tell it from every
     * other there is now. id 0, 0: not known. */
    uint64_t volume, id[2];
} bd_walk_entry;

typedef struct {
    const char *path; /* the folder's or the entry's full path */
    const char *message;
} bd_walk_error;

/* One folder. All of it is gone when the callback returns. */
typedef struct {
    const char *rel;  /* under the root, joined with '/'; "" the root itself */
    const char *path; /* the full path, as errors give it */
    bd_walk_entry *e; /* sorted by name (strcmp) */
    size_t n;
    /* The folder could not be opened or not be read to its end, or an entry
     * could not be looked at: why, as bd_walk tells it. */
    const bd_walk_error *errors;
    size_t n_errors;
    /* 1: nothing in the folder is missing in e. 0: errors say what may be,
     * so a file not in e is not to be taken for gone. */
    int whole;
} bd_walk_folder;

/* Not 0: stop. */
typedef int (*bd_walk_folder_cb)(void *ctx, bd_walk_folder *f);

typedef struct {
    int threads; /* 0: what fits the media */
    bd_walk_media media; /* BD_WALK_ON_UNKNOWN: ask */
    /* Is this folder to be entered? Asked once for each folder met but the
     * root, on any of the threads, several at a time: it must only read what
     * does not change during the walk. One left out is still in its parent's
     * e, with enter 0. NULL: all. */
    int (*enter)(void *enter_ctx, const char *rel, const bd_walk_entry *e);
    void *enter_ctx;
    /* Sizes and times as the folders list them, without asking each file for
     * its own (Windows): a file written over and not closed since may show
     * what it was before. */
    int as_listed;
    /* Set by any thread (bd_flag_set) to stop: no folder is told after it,
     * and the walk returns as soon as the calls to the system that are under
     * way do. NULL: only the callback stops it. */
    const volatile long *stop;
    /* The callback will be busy with something else at first: the other
     * threads begin with the first folder, not only once a few were read. */
    int at_once;
    /* Gets 1 when the walk went to its end, 0 when it was stopped. NULL: do
     * not say. */
    int *ended;
    /* Folders read and not yet told may take this much memory (0: 32 MiB),
     * plus one folder a thread; then the threads wait for the callback. */
    size_t ahead_bytes;
} bd_walk_opts;

/* 0: to the end, or stopped. -1: out of memory. o may be NULL. */
int bd_walk_folders(const char *root, const bd_walk_opts *o, bd_walk_folder_cb cb, void *ctx);

/* The same with bd_walk's callbacks and meaning, BD_WALK_SKIP included, to
 * stand in for a call of it. Only the order differs. o may be NULL. */
int bd_walk_ahead(const char *root, const bd_walk_opts *o, bd_walk_cb cb, bd_walk_err_cb err_cb, void *ctx);

#endif
