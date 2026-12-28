/* Tests only, never shipped: built into brodalf-cli-hw (the command line,
 * cli/main.c, with this file) for tests/cli_fixes_023a.py. What each
 * folder's disk says about itself comes from the variable BRODALF_TEST_HW:
 * entries separated by ';', each
 *     <folder>=<model>|<serial>|<disk bytes>|<volume serial>|<disk now>[|<disk id>[|<partitions>]]
 * (disk now: the disk as plugged in now, as a parent block device or a
 * Windows disk number; disk id: what lasts about the whole disk, its
 * partition table's ID, bd_drive_hw.disk_id). A path in or under the longest folder listed reads
 * that entry; any other path says nothing about itself, as on a system
 * with no udev. BRODALF_TEST_FREE, when set, is the free space every
 * drive test sees (bytes, all of it tested), written in files of 64 KB.
 * BRODALF_TEST_MOUNTS, when set, is a folder whose folders are looked in
 * for a drive not where it was last seen, as /mnt is.
 * BRODALF_TEST_SPACE, when set, makes each folder listed a small disk of
 * its own: entries separated by ';', each <folder>=<size in bytes>; its
 * free space is that size less what the folder holds now.
 * BRODALF_TEST_SYSDEV (Linux), for a folder not in BRODALF_TEST_HW: entries
 * separated by ';', each <folder>=<major>:<minor>, the block device the
 * folder is on; what its disk says is then read by the real Linux reader
 * (bd_drive_hw_read_dev) from the made-up tree BRODALF_TEST_SYSFS, its
 * sys folder as /sys, its dev/disk/by-uuid as /dev/disk/by-uuid and its
 * run/udev/data as /run/udev/data, so a
 * folder can be a partition of a disk that says no model, no serial and no
 * volume serial (fix check 0.24.0, U104, U223).
 * BRODALF_TEST_VOLUMES, when set, makes each folder listed (entries
 * separated by ';') the top of a disk of its own that can be unplugged,
 * mounted while the folder is there: a path in or under it is on it.
 * BRODALF_TEST_CLOCK, when set: seconds the PC's clock is ahead (or, less
 * than 0, behind).
 * BRODALF_TEST_NO_CTIME, when set: the disk keeps no change times, as FAT
 * and exFAT; "still": it does, and nothing moves them, so a file changed
 * with its dates put back reads as bit rot.
 * BRODALF_TEST_COPY_UNREADABLE=.ext: copies on a drive whose path ends so
 * give a read error, as from a failing disk; "/Red/|.ext": only those with
 * /Red/ in their path.
 * BRODALF_TEST_RESTORE_FORGETS=n, BRODALF_TEST_RESTORE_PICKS_NOT=n: a restore loses its
 * nth file without a word (bd_test_restore_forgets), to see that it is said.
 * BRODALF_TEST_DISKS=<folder>[|<depth>], for a folder not in BRODALF_TEST_HW:
 * each folder in that one (depth 2: in its folders) is a disk of its own,
 * known by the folder's name, and all else a disk that is always there (the
 * computer's). So a drive whose folder is renamed is unplugged, whatever the
 * real disk under the test says: on one disk, BRODALF finds a renamed folder
 * and says that it was moved.
 * With BRODALF_TEST_HW or BRODALF_TEST_DISKS no real volume is looked at.
 * brodalf-cli itself has no such hook. */
#include "drivelist.h"
#include "internal.h"
#include "platform.h"

#include <dirent.h>
#include <stddef.h>
#include <sys/stat.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void field(const char **p, char *out, size_t cap)
{
    const char *end = strchr(*p, '|');
    size_t n = end ? (size_t)(end - *p) : strlen(*p);
    const char *semi = memchr(*p, ';', n);
    if (semi) n = (size_t)(semi - *p);
    if (cap) {
        size_t k = n < cap - 1 ? n : cap - 1;
        memcpy(out, *p, k);
        out[k] = '\0';
    }
    *p += n;
    if (**p == '|') (*p)++;
}

/* BRODALF_TEST_SYSDEV: the real reader over a made-up sysfs. */
static int sysdev_hw(const char *path, bd_drive_hw *hw)
{
#ifdef __linux__
    const char *list = getenv("BRODALF_TEST_SYSDEV"), *tree = getenv("BRODALF_TEST_SYSFS");
    const char *best = NULL;
    size_t best_n = 0;
    while (path && tree && list && *list) {
        const char *eq = strchr(list, '=');
        const char *end = strchr(list, ';');
        if (!eq || (end && eq > end)) break;
        size_t n = (size_t)(eq - list);
        if (n && n > best_n && strncmp(path, list, n) == 0 && (!path[n] || path[n] == '/')) {
            best = eq + 1;
            best_n = n;
        }
        list = end ? end + 1 : list + strlen(list);
    }
    unsigned maj, min;
    if (!best || sscanf(best, "%u:%u", &maj, &min) != 2) return -1;
    char sys[4096], uuids[4096], udev[4096];
    snprintf(sys, sizeof(sys), "%s/sys", tree);
    snprintf(uuids, sizeof(uuids), "%s/dev/disk/by-uuid", tree);
    snprintf(udev, sizeof(udev), "%s/run/udev/data", tree);
    return bd_drive_hw_read_dev(maj, min, sys, uuids, udev, 1, hw);
#else
    (void)path;
    (void)hw;
    return -1;
#endif
}

/* BRODALF_TEST_DISKS. */
static int folder_hw(const char *path, bd_drive_hw *hw)
{
    const char *in = getenv("BRODALF_TEST_DISKS");
    if (!in || !*in || !path) return -1;
    size_t n = strcspn(in, "|");
    int depth = in[n] ? atoi(in + n + 1) : 1;
    char name[1024] = "computer";
    if (strncmp(path, in, n) == 0 && path[n] == '/') {
        const char *end = path + n;
        for (; depth && *end == '/'; depth--) end += 1 + strcspn(end + 1, "/");
        if (!depth) snprintf(name, sizeof(name), "%.*s", (int)(end - path - (ptrdiff_t)n - 1), path + n + 1);
    }
    unsigned h = 5381;
    for (const char *c = name; *c; c++) h = h * 33 + (unsigned char)*c;
    snprintf(hw->model, sizeof(hw->model), "Test disk");
    snprintf(hw->serial, sizeof(hw->serial), "TEST%08X", h);
    snprintf(hw->volume_serial, sizeof(hw->volume_serial), "V%08X", h);
    snprintf(hw->disk_now, sizeof(hw->disk_now), "test%08X", h);
    hw->disk_bytes = 2000000000000;
    hw->partitions = 1;
    return 0;
}

static int listed_hw(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    hw->disk_bytes = hw->temperature_c = -1;
    hw->power_on_hours = hw->power_cycles = hw->reallocated_sectors = -1;
    hw->pending_sectors = hw->uncorrectable_sectors = -1;
    hw->percent_used = -1;
    const char *list = getenv("BRODALF_TEST_HW");
    char *full = root ? bd_full_path(root) : NULL;
    const char *path = full ? full : root;
    const char *best = NULL;
    size_t best_n = 0;
    while (path && list && *list) {
        const char *eq = strchr(list, '=');
        const char *end = strchr(list, ';');
        if (!eq || (end && eq > end)) break;
        size_t n = (size_t)(eq - list);
        if (n && n > best_n && strncmp(path, list, n) == 0 && (!path[n] || path[n] == '/')) {
            best = eq + 1;
            best_n = n;
        }
        list = end ? end + 1 : list + strlen(list);
    }
    if (!best) {
        int rc = sysdev_hw(path, hw);
        if (rc && !hw->disk_now[0]) rc = folder_hw(path, hw);
        free(full);
        return rc;
    }
    free(full);
    char bytes[32];
    field(&best, hw->model, sizeof(hw->model));
    field(&best, hw->serial, sizeof(hw->serial));
    field(&best, bytes, sizeof(bytes));
    field(&best, hw->volume_serial, sizeof(hw->volume_serial));
    field(&best, hw->disk_now, sizeof(hw->disk_now));
    field(&best, hw->disk_id, sizeof(hw->disk_id));
    char parts[8];
    field(&best, parts, sizeof(parts));
    hw->partitions = atoi(parts);
    if (bytes[0]) hw->disk_bytes = strtoll(bytes, NULL, 10);
    return 0;
}

/* Bytes held in the files under path (as stored: blocks in use). */
static int64_t held_under(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) return (int64_t)st.st_blocks * 512;
    int64_t sum = getenv("BRODALF_TEST_FOLDER_ROOM") ? (int64_t)st.st_blocks * 512 : 0; /* the folder's own */
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        size_t n = strlen(path) + strlen(e->d_name) + 2;
        char *sub = malloc(n);
        if (!sub) continue;
        snprintf(sub, n, "%s/%s", path, e->d_name);
        sum += held_under(sub);
        free(sub);
    }
    closedir(d);
    return sum;
}

static int listed_space(const char *path, int64_t *total, int64_t *free_bytes)
{
    const char *list = getenv("BRODALF_TEST_SPACE");
    char *full = path ? bd_full_path(path) : NULL;
    const char *p = full ? full : path;
    const char *best = NULL;
    size_t best_n = 0;
    while (p && list && *list) {
        const char *eq = strchr(list, '=');
        const char *end = strchr(list, ';');
        if (!eq || (end && eq > end)) break;
        size_t n = (size_t)(eq - list);
        if (n && n > best_n && strncmp(p, list, n) == 0 && (!p[n] || p[n] == '/')) {
            best = list;
            best_n = n;
        }
        list = end ? end + 1 : list + strlen(list);
    }
    free(full);
    if (!best) return -1;
    char folder[4096];
    if (best_n >= sizeof(folder)) return -1;
    memcpy(folder, best, best_n);
    folder[best_n] = '\0';
    *total = strtoll(best + best_n + 1, NULL, 10);
    *free_bytes = *total - held_under(folder);
    if (*free_bytes < 0) *free_bytes = 0;
    return 0;
}

static int listed_volume(const char *path, char **top, int *detachable)
{
    const char *list = getenv("BRODALF_TEST_VOLUMES");
    char *full = path ? bd_full_path(path) : NULL;
    const char *p = full ? full : path;
    char *best = NULL;
    size_t best_n = 0;
    while (p && list && *list) {
        const char *end = strchr(list, ';');
        size_t n = end ? (size_t)(end - list) : strlen(list);
        struct stat st;
        if (n && n > best_n && strncmp(p, list, n) == 0 && (!p[n] || p[n] == '/')) {
            char *f = malloc(n + 1);
            if (f) {
                memcpy(f, list, n);
                f[n] = '\0';
                if (stat(f, &st) == 0 && S_ISDIR(st.st_mode)) {
                    free(best);
                    best = f;
                    best_n = n;
                } else {
                    free(f);
                }
            }
        }
        list = end ? end + 1 : list + n;
    }
    free(full);
    if (!best) return 1;
    *top = best;
    *detachable = 1;
    return 0;
}

/* BRODALF_TEST_PLUGGED=text: which plugging in this is, for every drive;
 * unset, the system does not tell. */
static int listed_plug(const char *root, char *out, size_t cap)
{
    (void)root;
    const char *key = getenv("BRODALF_TEST_PLUGGED");
    snprintf(out, cap, "%s", key ? key : "");
    return key && *key ? 0 : -1;
}

static int never_compressed(const char *path)
{
    (void)path;
    return 0;
}

static int compress_goes(const char *path, int on)
{
    static int n;
    const char *drive = getenv("BRODALF_TEST_COMPRESS_GOES");
    char gone[4096];
    (void)path;
    (void)on;
    if (++n < 3) return 0;
    snprintf(gone, sizeof(gone), "%s.gone", drive);
    rename(drive, gone);
    return -1;
}

__attribute__((constructor)) static void set_hw_hook(void)
{
    bd_test_plugged_key = listed_plug;
    bd_test_volume_top = listed_volume;
    bd_test_disk_space = listed_space;
    /* BRODALF_TEST_FOLDER_ROOM=1: folders take room on a small disk too, as
     * on a real one. */
    bd_test_folders_free = getenv("BRODALF_TEST_SPACE") && !getenv("BRODALF_TEST_FOLDER_ROOM");
    bd_test_hw_read = listed_hw;
    const char *clock_s = getenv("BRODALF_TEST_CLOCK");
    const char *forgets = getenv("BRODALF_TEST_RESTORE_FORGETS"), *picks_not = getenv("BRODALF_TEST_RESTORE_PICKS_NOT");
    if (forgets) bd_test_restore_forgets = strtoll(forgets, NULL, 10);
    if (picks_not) bd_test_restore_picks_not = strtoll(picks_not, NULL, 10);
    if (clock_s) bd_test_clock_ms = strtoll(clock_s, NULL, 10) * 1000;
    /* BRODALF_TEST_LOOK_MS, _WAIT: a drive whose folders take long to list (drivelist.h). */
    const char *look_ms = getenv("BRODALF_TEST_LOOK_MS"), *look_wait = getenv("BRODALF_TEST_LOOK_WAIT");
    if (look_ms) bd_test_look_ms = strtoll(look_ms, NULL, 10);
    if (look_wait) bd_test_look_wait = strtoll(look_wait, NULL, 10);
    const char *mounts = getenv("BRODALF_TEST_MOUNTS");
    static char disks[4096];
    const char *each = getenv("BRODALF_TEST_DISKS");
    if (each) snprintf(disks, sizeof(disks), "%.*s", (int)strcspn(each, "|"), each);
    /* With made-up disks no real volume is plugged in. */
    if (disks[0]) bd_test_mounts = disks;
    else if (getenv("BRODALF_TEST_HW")) bd_test_mounts = "/no volumes";
    if (mounts && *mounts) bd_test_mounts = mounts;
    /* BRODALF_TEST_UNREADABLE=.ext: the scan cannot read files ending so. */
    const char *unreadable = getenv("BRODALF_TEST_UNREADABLE");
    if (unreadable && *unreadable) bd_test_unreadable = unreadable;
    const char *copy_unreadable = getenv("BRODALF_TEST_COPY_UNREADABLE");
    if (copy_unreadable && *copy_unreadable) bd_test_copy_unreadable = copy_unreadable;
    const char *no_ctime = getenv("BRODALF_TEST_NO_CTIME");
    if (no_ctime && *no_ctime) bd_test_no_change_time = strcmp(no_ctime, "still") == 0 ? 2 : 1;
    /* BRODALF_TEST_TURN=<bytes>: as many are read again at each scan there. */
    const char *turn = getenv("BRODALF_TEST_TURN");
    if (turn && *turn) bd_test_turn_least = strtoll(turn, NULL, 10);
    const char *free_bytes = getenv("BRODALF_TEST_FREE");
    if (free_bytes && *free_bytes) {
        bd_test_free_bytes = strtoll(free_bytes, NULL, 10);
        bd_test_drive_test_file_bytes = 65536;
    }
    /* BRODALF_TEST_FAT=<bytes>: every drive is FAT32, for files up to that. */
    const char *fat = getenv("BRODALF_TEST_FAT");
    if (fat && *fat) {
        bd_test_fs_name = "FAT32";
        bd_test_fat_limit = strtoll(fat, NULL, 10);
    }
    /* BRODALF_TEST_COMPRESS_GOES=<drive>: drives can be compressed, and this
     * one is unplugged (renamed to <drive>.gone) at the third file. */
    if (getenv("BRODALF_TEST_COMPRESS_GOES")) {
        bd_test_fs_compressed = never_compressed;
        bd_test_fs_set_compressed = compress_goes;
    }
}
