/* Helper l4 of the fixes for the 0.25.0 critique: the counts the window
 * app's words are made from (W7, W8). A file changed since its backup has
 * no copy of its current version, but an older version of it is on a
 * drive: the counts say how many such files there are, so the window does
 * not call them files with "no copy yet" (W7), and a folder's "N of M on a
 * plugged-in drive" can say how many of those N are only older versions
 * (W8). */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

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

static char base[1024];

static char *at(const char *rel)
{
    static char buf[8][2048];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void write_file(const char *path, const char *text)
{
    char *dir = bd_strdup(path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; bd_mkdirs(dir); }
    free(dir);
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

/* The test folders all sit on one disk: every drive is a disk of its own. */
static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

typedef struct { int found; int64_t total, available, older; } folder_find;

static int folder_cb(void *ctx, const bd_node_info *n)
{
    folder_find *f = ctx;
    if (n->is_dir && strcmp(n->name, "dir") == 0) {
        f->found = 1;
        f->total = n->files_total;
        f->available = n->files_available;
        f->older = n->files_older_only;
    }
    return 0;
}

static int source_cb(void *ctx, const bd_source_info *s)
{
    folder_find *f = ctx;
    f->found = 1;
    f->total = s->files_total;
    f->available = s->files_available;
    f->older = s->files_older_only;
    return 0;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-l4-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    write_file(at("Src/dir/a.txt"), "alpha");
    write_file(at("Src/dir/b.txt"), "bravo");
    write_file(at("Src/top.txt"), "top");
    bd_mkdirs(at("d1"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    bd_target tg = {1, 1};
    REQUIRE_OK(bd_target_set(cat, &tg), cat);
    int64_t src, d1;
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("d1"), "One", 0, &d1), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 3);

    /* W7: a.txt changed (an older version is on One), c.txt is new (no
     * copy of any version). */
    write_file(at("Src/dir/a.txt"), "ALPHA, changed");
    write_file(at("Src/dir/c.txt"), "charlie");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    bd_risk_stats rs;
    REQUIRE_OK(bd_list_at_risk(cat, 0, NULL, NULL, &rs), cat);
    CHECK(rs.files_at_risk == 2);
    CHECK(rs.files_no_copy == 2);
    CHECK(rs.files_older_only == 1);
    if (rs.files_older_only != 1)
        fprintf(stderr, "W7: files_no_copy %lld, files_older_only %lld\n", (long long)rs.files_no_copy, (long long)rs.files_older_only);

    /* W8: the folder holds 3 files: a.txt only as an older version, b.txt
     * as it is, c.txt not at all. */
    folder_find f = {0, 0, 0, 0};
    REQUIRE_OK(bd_list_children(cat, src, 0, folder_cb, &f), cat);
    CHECK(f.found && f.total == 3 && f.available == 2 && f.older == 1);
    if (f.older != 1)
        fprintf(stderr, "W8: folder %lld of %lld, %lld only older\n", (long long)f.available, (long long)f.total, (long long)f.older);
    memset(&f, 0, sizeof(f));
    REQUIRE_OK(bd_list_sources(cat, source_cb, &f), cat);
    CHECK(f.found && f.total == 4 && f.available == 3 && f.older == 1);
    if (f.older != 1)
        fprintf(stderr, "W8: root %lld of %lld, %lld only older\n", (long long)f.available, (long long)f.total, (long long)f.older);

    /* Backed up again: nothing is only an older version any more. */
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_list_at_risk(cat, 0, NULL, NULL, &rs), cat);
    CHECK(rs.files_at_risk == 0 && rs.files_older_only == 0);
    memset(&f, 0, sizeof(f));
    REQUIRE_OK(bd_list_children(cat, src, 0, folder_cb, &f), cat);
    CHECK(f.found && f.available == 3 && f.older == 0);
    bd_catalog_close(cat);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all l4 count checks passed\n");
    return 0;
}
