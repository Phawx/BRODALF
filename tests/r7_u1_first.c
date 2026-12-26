/* The copy of the database that goes on a drive before a backup's first file:
 * where it does not read back right, the backup goes on and says what that
 * means, and the one from the end is there; where it does, it is there while
 * files are copied, and the one from the end takes its place. */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0, spoiled = 0, seen = 0, warned = 0;
static char base[1024], first_copy[2048];

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                        \
        }                                                                      \
    } while (0)

#define REQUIRE_OK(expr, cat)                                                  \
    do {                                                                       \
        bd_status _s = (expr);                                                 \
        if (_s != BD_OK) {                                                     \
            fprintf(stderr, "%s:%d: %s -> %s: %s\n", __FILE__, __LINE__, #expr, \
                    bd_status_name(_s), (cat) ? bd_catalog_error(cat) : bd_open_error()); \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

static void note(void *ctx, const char *msg)
{
    (void)ctx;
    if (strstr(msg, "no copy of the database could be put on the drive before the first file")) warned++;
}

static void write_file(const char *rel, int n)
{
    char path[2048];
    snprintf(path, sizeof(path), "%s/%s", base, rel);
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    for (int i = 0; i < n; i++) fprintf(f, "%s line %d\n", rel, i);
    fclose(f);
}

/* The first copy put there is damaged, before it is read back. */
static void spoil_first(const char *path)
{
    if (seen++) return;
    FILE *f = bd_fopen(path, "r+b");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, n / 2, SEEK_SET);
    fputs("not what was written", f);
    fclose(f);
    spoiled++;
}

static void name_first(const char *path)
{
    if (!seen++) snprintf(first_copy, sizeof(first_copy), "%s", path);
    else {
        bd_stat_t st;
        CHECK(bd_stat(first_copy, &st) == 0); /* until the one from the end is read back */
    }
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37], path[2048], src[2048], drive[2048];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-first-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    snprintf(path, sizeof(path), "%s/db.brodalf", base);
    snprintf(src, sizeof(src), "%s/Docs", base);
    snprintf(drive, sizeof(drive), "%s/A", base);
    bd_mkdirs(src);
    bd_mkdirs(drive);
    for (int i = 0; i < 40; i++) {
        char rel[64];
        snprintf(rel, sizeof(rel), "Docs/f%d.txt", i);
        write_file(rel, i + 3);
    }
    bd_catalog *cat;
    int64_t source, a;
    bd_scan_stats ss;
    bd_backup_stats bs;
    bd_media_status ms;
    REQUIRE_OK(bd_catalog_create(path, &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, src, &source), cat);
    REQUIRE_OK(bd_scan(cat, &ss, note, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, drive, "A", 0, &a), cat); /* puts one there, that knows the 40 */
    write_file("Docs/more.txt", 5);
    REQUIRE_OK(bd_scan(cat, &ss, note, NULL), cat);

    bd_test_spoil_catalog_copy = spoil_first;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, note, NULL), cat);
    CHECK(seen == 2 && spoiled == 1 && warned == 1);
    CHECK(bs.files_copied == 41 && bs.files_failed == 0 && !bs.catalog_copy_failed);
    REQUIRE_OK(bd_media_status_get(cat, a, &ms), cat);
    CHECK(!ms.catalog_failed_ms);

    write_file("Docs/new.txt", 9);
    REQUIRE_OK(bd_scan(cat, &ss, note, NULL), cat);
    seen = 0;
    bd_test_spoil_catalog_copy = name_first;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, note, NULL), cat);
    bd_test_spoil_catalog_copy = NULL;
    bd_stat_t st;
    CHECK(seen == 2 && warned == 1 && bs.files_copied == 1 && !bs.catalog_copy_failed);
    CHECK(first_copy[0] && bd_stat(first_copy, &st) != 0);

    /* Nothing to copy: none goes there first. */
    seen = 0;
    bd_test_spoil_catalog_copy = name_first;
    bd_backup(cat, a, 0, &bs, note, NULL);
    bd_test_spoil_catalog_copy = NULL;
    CHECK(seen <= 1 && bs.files_copied == 0);

    bd_catalog_close(cat);
    remove_tree(base);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all passed");
    return 0;
}
