/* Tests only, never shipped: built into brodalf-cli-hw (the command line,
 * cli/main.c, with this file) for tests/cli_fixes_023a.py. What each
 * folder's disk says about itself comes from the variable BRODALF_TEST_HW:
 * entries separated by ';', each
 *     <folder>=<model>|<serial>|<disk bytes>|<volume serial>|<disk now>
 * (the last, the disk as plugged in now, as a parent block device or a
 * Windows disk number). A path in or under the longest folder listed reads
 * that entry; any other path says nothing about itself, as on a system
 * with no udev. BRODALF_TEST_FREE, when set, is the free space every
 * drive test sees (bytes, all of it tested), written in files of 64 KB.
 * BRODALF_TEST_MOUNTS, when set, is a folder whose folders are looked in
 * for a drive not where it was last seen, as /mnt is.
 * brodalf-cli itself has no such hook. */
#include "internal.h"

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
    free(full);
    if (!best) return -1;
    char bytes[32];
    field(&best, hw->model, sizeof(hw->model));
    field(&best, hw->serial, sizeof(hw->serial));
    field(&best, bytes, sizeof(bytes));
    field(&best, hw->volume_serial, sizeof(hw->volume_serial));
    field(&best, hw->disk_now, sizeof(hw->disk_now));
    if (bytes[0]) hw->disk_bytes = strtoll(bytes, NULL, 10);
    return 0;
}

__attribute__((constructor)) static void set_hw_hook(void)
{
    bd_test_hw_read = listed_hw;
    const char *mounts = getenv("BRODALF_TEST_MOUNTS");
    if (mounts && *mounts) bd_test_mounts = mounts;
    const char *free_bytes = getenv("BRODALF_TEST_FREE");
    if (free_bytes && *free_bytes) {
        bd_test_free_bytes = strtoll(free_bytes, NULL, 10);
        bd_test_drive_test_file_bytes = 65536;
    }
}
