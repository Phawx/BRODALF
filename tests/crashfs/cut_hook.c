/* Tests only, never shipped: built into brodalf-cli-cut (the command line,
 * cli/main.c, with this file) for power_cut.py, which opens encrypted
 * databases thousands of times: a passphrase is made to cost little to try
 * (8 MiB and one pass, the least a key block may ask for), and a backup
 * records its copies in groups of 30 files (BRODALF_CUT_GROUP), so that even
 * a small one has several, with the notes between them that are not flushed
 * at once. All else is brodalf-cli's own. brodalf-cli itself has no such
 * hook. */
#include "internal.h"

#include <stdlib.h>

__attribute__((constructor)) static void set_cut_hook(void)
{
    const char *g = getenv("BRODALF_CUT_GROUP");
    bd_test_quick_kdf = 1;
    bd_test_group_files = g ? atoi(g) : 30;
}
