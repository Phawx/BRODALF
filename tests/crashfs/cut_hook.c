/* Tests only, never shipped: built into brodalf-cli-cut (the command line,
 * cli/main.c, with this file) for power_cut.py, which opens encrypted
 * databases thousands of times: a passphrase is made to cost little to try
 * (8 MiB and one pass, the least a key block may ask for). All else is
 * brodalf-cli's own. brodalf-cli itself has no such hook. */
#include "internal.h"

__attribute__((constructor)) static void set_cut_hook(void) { bd_test_quick_kdf = 1; }
