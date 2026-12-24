/* What the window does after a change of many files was backed up: lists the
 * change (bd_list_mass_past), restores only the files it hit, as they were
 * before (changed_only with before_ms), and keeps such a restore waiting.
 * Run by r5_q3_undo.py: <database> <folder to restore to> <drive>...
 * Prints "<files> <deleted> <earlier> <back>" and "restored <n>". */
#include "brodalf.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    bd_catalog *cat = NULL;
    if (argc < 4 || bd_catalog_open(argv[1], &cat) != BD_OK) return 2;
    for (int i = 3; i < argc; i++) {
        int64_t id;
        if (bd_media_connect(cat, argv[i], &id, NULL, NULL) != BD_OK) return 2;
    }
    bd_mass_past p[4];
    int n = 0;
    if (bd_list_mass_past(cat, 0, NULL, p, 4, &n) != BD_OK) return 3;
    for (int i = 0; i < n; i++)
        printf("%lld %lld %lld %lld\n", (long long)p[i].files, (long long)p[i].files_deleted, (long long)p[i].files_earlier, (long long)p[i].files_back);
    if (n) {
        bd_restore_opts ro;
        bd_restore_stats rs;
        bd_restore_counts rc;
        memset(&ro, 0, sizeof(ro));
        ro.changed_only = 1;
        ro.before_ms = p[0].before_ms;
        if (bd_restore_plan_counts(cat, 0, "", argv[2], &ro, NULL, NULL, &rc) != BD_OK) return 4;
        bd_restore_pending w;
        if (bd_restore_pending_set(cat, 0, "", argv[2], &ro, 0) != BD_OK || bd_restore_pending_get(cat, &w) != BD_OK) return 5;
        int kept = w.opts.changed_only && w.opts.before_ms == ro.before_ms;
        bd_restore_pending_free(&w);
        bd_restore_pending_clear(cat);
        if (!kept) return 6;
        if (bd_restore_ex(cat, 0, "", argv[2], &ro, &rs, NULL, NULL) != BD_OK) return 7;
        printf("planned %lld\nrestored %lld\n", (long long)rc.files, (long long)rs.files_restored);
    }
    bd_catalog_close(cat);
    return 0;
}
