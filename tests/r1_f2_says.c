/* What the window says from the engine's figures: a job that ends early,
 * its drive pulled out, stays at the percent it got to; copies on a drive
 * that do not count (it failed the drive test, or is in doubt) are told
 * apart from those that do. */
#include "brodalf.h"
#include "disks.h"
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

typedef struct { int seen; int64_t backed_up, not_counted; } counts;

static int source_cb(void *ctx, const bd_source_info *s)
{
    counts *c = ctx;
    c->seen++;
    c->backed_up = s->files_backed_up;
    c->not_counted = s->files_not_counted;
    return 0;
}

static int node_cb(void *ctx, const bd_node_info *n)
{
    counts *c = ctx; /* [0] the folder, [1] the file */
    c += !n->is_dir;
    c->seen++;
    c->backed_up = n->files_backed_up;
    c->not_counted = n->files_not_counted;
    return 0;
}

static void expect_counts(bd_catalog *cat, int64_t src, int64_t backed_up, int64_t not_counted)
{
    counts s = {0, 0, 0}, n[2] = {{0, 0, 0}, {0, 0, 0}};
    REQUIRE_OK(bd_list_sources(cat, source_cb, &s), cat);
    REQUIRE_OK(bd_list_children(cat, src, 0, node_cb, n), cat);
    CHECK(s.seen == 1 && s.backed_up == 3 * backed_up && s.not_counted == 3 * not_counted);
    CHECK(n[0].seen == 1 && n[0].backed_up == 2 * backed_up && n[0].not_counted == 2 * not_counted);
    CHECK(n[1].seen == 1 && n[1].backed_up == backed_up && n[1].not_counted == not_counted);
}

static void percents(void)
{
    bd_progress p;
    memset(&p, 0, sizeof(p));
    p.phase = "backup";
    CHECK(bd_progress_percent(&p) == -1);
    p.files_total = 40;
    p.bytes_total = 40000000;
    p.files_done = 16;
    p.bytes_done = 16000000;
    CHECK(bd_progress_percent(&p) == 40);
    p.done = 1; /* the drive was pulled out */
    CHECK(bd_progress_percent(&p) == 40);
    p.files_done = 40;
    p.bytes_done = 39000000; /* one file shorter than it was */
    CHECK(bd_progress_percent(&p) == 100);
    /* A scan's total is what the last scan found. */
    p.bytes_total = 0;
    p.files_done = 30;
    p.done = 0;
    CHECK(bd_progress_percent(&p) == 75);
    p.files_done = 50;
    CHECK(bd_progress_percent(&p) == 100);
    p.files_done = 30;
    p.done = 1;
    CHECK(bd_progress_percent(&p) == 100);
}

int main(void)
{
    percents();
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37], sql[200];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-f2-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    write_file(at("Src/dir/a.txt"), "alpha");
    write_file(at("Src/dir/b.txt"), "bravo");
    write_file(at("Src/top.txt"), "top");
    bd_mkdirs(at("d1"));
    bd_mkdirs(at("d2"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    int64_t src, d1, d2;
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("d1"), "One", 0, &d1), cat);
    expect_counts(cat, src, 0, 0);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    expect_counts(cat, src, 1, 0);

    /* One failed its drive test: its copies are there, and do not count. */
    snprintf(sql, sizeof(sql), "UPDATE media SET standing=standing|%d WHERE id=%lld", BD_STAND_TEST_FAILED, (long long)d1);
    CHECK(bd_exec(cat, sql) == 0);
    expect_counts(cat, src, 0, 1);
    bd_risk_stats rs;
    REQUIRE_OK(bd_list_at_risk(cat, 0, NULL, NULL, &rs), cat);
    CHECK(rs.files_no_copy == 3); /* as the headline says it */

    /* Another drive has them too: they count there. */
    REQUIRE_OK(bd_media_init(cat, at("d2"), "Two", 0, &d2), cat);
    REQUIRE_OK(bd_backup(cat, d2, 0, &bs, quiet, NULL), cat);
    expect_counts(cat, src, 1, 0);
    bd_catalog_close(cat);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all checks passed");
    return 0;
}
