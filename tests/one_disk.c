/* Tests only, never shipped: linked in when BRODALF_TEST_DISK is given to
 * CMake (Linux, GCC or Clang), for a computer whose own disk says little of
 * itself, as many virtual ones do. Then what cannot be known there is not
 * tested there: that a drive's folder was renamed on a disk that is still
 * plugged in, for instance. With it every folder on a real disk reads what
 * the disk under it says, and in place of what that leaves out:
 *     <model>|<serial>|<volume serial>|<disk id, with no size>|<partitions>
 * The disk is a volume that is plugged in, as the drive a test runs on is on
 * Windows; on Linux only what is mounted in a few places is looked at.
 * bd_drive_hw_read, bd_drive_hw_identity and bd_volume_tops are taken by the linker
 * (--wrap), so all programs and tests of that build see it, and nothing in
 * src/ knows of it. What a test makes up itself (bd_test_hw_read,
 * tests/hw_hook.c) goes first, as always. */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int __real_bd_drive_hw_read(const char *root, bd_drive_hw *hw);
int __real_bd_drive_hw_identity(const char *root, bd_drive_hw *hw);
int __wrap_bd_drive_hw_read(const char *root, bd_drive_hw *hw);
int __wrap_bd_drive_hw_identity(const char *root, bd_drive_hw *hw);

char **__real_bd_volume_tops(void);
char **__wrap_bd_volume_tops(void);

static void part(int n, char *out, size_t cap)
{
    const char *p = BRODALF_TEST_DISK;
    while (n-- && p) p = strchr(p, '|') ? strchr(p, '|') + 1 : NULL;
    if (p && !out[0]) snprintf(out, cap, "%.*s", (int)strcspn(p, "|"), p);
}

static int fill(int rc, bd_drive_hw *hw)
{
    if (!hw->disk_now[0]) return rc; /* on no disk: a file system in memory */
    char partitions[16] = "";
    int had_id = hw->disk_id[0] != 0;
    part(0, hw->model, sizeof(hw->model));
    part(1, hw->serial, sizeof(hw->serial));
    part(2, hw->volume_serial, sizeof(hw->volume_serial));
    part(3, hw->disk_id, sizeof(hw->disk_id));
    part(4, partitions, sizeof(partitions));
    size_t n = strlen(hw->disk_id);
    if (!had_id && n) snprintf(hw->disk_id + n, sizeof(hw->disk_id) - n, "/%lld", (long long)hw->disk_bytes);
    if (hw->partitions <= 1 && atoi(partitions)) hw->partitions = atoi(partitions);
    return hw->model[0] || hw->serial[0] || hw->volume_serial[0] || hw->disk_id[0] ? 0 : rc;
}

int __wrap_bd_drive_hw_read(const char *root, bd_drive_hw *hw)
{
    return fill(__real_bd_drive_hw_read(root, hw), hw);
}

int __wrap_bd_drive_hw_identity(const char *root, bd_drive_hw *hw)
{
    return fill(__real_bd_drive_hw_identity(root, hw), hw);
}

char **__wrap_bd_volume_tops(void)
{
    char **v = __real_bd_volume_tops();
    size_t n = 0;
    if (bd_test_mounts) return v; /* made up, all of them */
    while (v && v[n]) n++;
    char **more = realloc(v, (n + 2) * sizeof(*more));
    if (!more) return v;
    more[n] = bd_strdup("/");
    more[n + 1] = NULL;
    return more;
}
