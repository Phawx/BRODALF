/* What the window restores after a change of many files was backed up: the
 * files that changed again after it are left out, and named. Run by
 * r6_s2_restore.py: <database> <folder to restore to> <drive>...
 * Prints "back <n> later <n>", a line "later <root>/<path>" (or "gone ...") for each left
 * out, and "restored <n>". */
#include "brodalf.h"

#include <stdio.h>
#include <string.h>

static int later(void *ctx, const bd_changed_info *c)
{
    (void)ctx;
    printf("%s %s/%s\n", c->deleted ? "gone" : "later", c->source_name, c->rel_path);
    return 0;
}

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
    int64_t count = 0;
    if (bd_list_mass_past(cat, 0, NULL, p, 4, &n) != BD_OK || !n) return 3;
    printf("back %lld later %lld\n", (long long)p[n - 1].files_back, (long long)p[n - 1].files_later);
    if (bd_list_change_files(cat, p[n - 1].before_ms, 0, NULL, BD_CHANGE_OWN, later, NULL, &count) != BD_OK || count != p[n - 1].files_later) return 4;
    if (bd_list_change_files(cat, p[n - 1].before_ms, 0, NULL, BD_CHANGE_GONE, later, NULL, &count) != BD_OK || count != p[n - 1].files_gone) return 4;
    bd_restore_opts ro;
    bd_restore_stats rs;
    bd_restore_counts rc;
    memset(&ro, 0, sizeof(ro));
    ro.changed_only = 1;
    ro.before_ms = p[n - 1].before_ms;
    if (bd_restore_plan_counts(cat, 0, "", argv[2], &ro, NULL, NULL, &rc) != BD_OK || rc.files != p[n - 1].files_back) return 5;
    if (bd_restore_ex(cat, 0, "", argv[2], &ro, &rs, NULL, NULL) != BD_OK) return 6;
    printf("restored %lld\n", (long long)rs.files_restored);
    bd_catalog_close(cat);
    return 0;
}
