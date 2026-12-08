/* Tests only, never shipped: built into brodalf-cli-needs-check (the
 * command line, cli/main.c, with this file) for tests/cli_needs_check.cmake.
 * Which folders are on a drive that needs a check comes from the variable
 * BRODALF_TEST_NEEDS_CHECK (folders, separated by ';'): every path in or
 * under one needs a check, every other path does not. brodalf-cli itself
 * has no such hook: a release build is steered by no variable here. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

static int listed_needs_check(const char *path)
{
    const char *list = getenv("BRODALF_TEST_NEEDS_CHECK");
    if (!path || !list) return 0;
    while (*list) {
        const char *end = strchr(list, ';');
        size_t n = end ? (size_t)(end - list) : strlen(list);
        if (n && strncmp(path, list, n) == 0 && (!path[n] || path[n] == '/' || path[n] == '\\')) return 1;
        list += n;
        if (*list == ';') list++;
    }
    return 0;
}

__attribute__((constructor)) static void set_needs_check_hook(void)
{
    bd_test_volume_needs_check = listed_needs_check;
}
