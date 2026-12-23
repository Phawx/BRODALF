/* A restore goes on while the window works out plans beside it, with the same
 * result; picked files come back in one restore, and only they; a plan
 * stops when told; dates past the ends of what is kept are held there; and
 * what is worth compressing is told apart from what is not. */
#include "brodalf.h"
#include "internal.h"
#include "platform.h"
#include "test_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static char base[1024];
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define REQUIRE_OK(e, cat) do { bd_status s_ = (e); if (s_ != BD_OK) { fprintf(stderr, "%s:%d: %s: %s\n", __FILE__, __LINE__, #e, (cat) ? bd_catalog_error(cat) : ""); exit(1); } } while (0)

static const char *at(const char *rel)
{
    static char ring[8][2048];
    static int n;
    char *p = ring[n++ % 8];
    snprintf(p, sizeof(ring[0]), "%s/%s", base, rel);
    return p;
}

static void put(const char *rel, const char *text)
{
    char dir[2048];
    snprintf(dir, sizeof(dir), "%s", at(rel));
    *strrchr(dir, '/') = '\0';
    bd_mkdirs(dir);
    FILE *f = bd_fopen(at(rel), "wb");
    if (!f) exit(1);
    fputs(text, f);
    fclose(f);
}

static int there(const char *rel)
{
    bd_stat_t st;
    return bd_stat(at(rel), &st) == 0;
}

static void quiet(void *ctx, const char *line)
{
    (void)ctx;
    (void)line;
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

static int no_step(void *ctx, const bd_restore_step *step)
{
    (void)ctx;
    (void)step;
    return 0;
}

enum { FILES = 600 };
static int64_t src, plans, wrong;

/* What the window does while a restore runs: plans of its own. */
static void plan_beside(void *ctx, const bd_progress *p)
{
    bd_catalog *cat = ctx;
    bd_restore_counts c;
    bd_restore_opts o;
    static int in;
    static char to[2048]; /* at() keeps eight, and the restore has one of them */
    (void)p;
    if (in) return;
    in = 1;
    snprintf(to, sizeof(to), "%s/elsewhere", base);
    memset(&o, 0, sizeof(o));
    o.changed_only = plans % 3 == 1;
    bd_status s = bd_restore_plan_counts(cat, src, plans % 3 == 2 ? "none such" : "d1", to, &o, no_step, NULL, &c);
    if (s != BD_OK || c.files != (plans % 3 ? 0 : FILES / 3)) wrong++;
    if (++plans < 60) cat->progress_last_ms = 0; /* again with the next file */
    in = 0;
}

static void test_restores(void)
{
    char rel[64];
    for (int i = 0; i < FILES; i++) {
        snprintf(rel, sizeof(rel), "Src/d%d/f%03d.txt", i % 3, i);
        put(rel, i % 5 ? rel : "the same in many");
    }
    bd_mkdirs(at("drive"));
    bd_catalog *cat;
    int64_t drive, need = 0, room = 0;
    bd_scan_stats ss;
    bd_backup_stats bs;
    bd_restore_stats rs;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    REQUIRE_OK(bd_media_init(cat, at("drive"), "Red", 0, &drive), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == FILES);

    bd_test_group_files = 50; /* its list is asked for many times */
    bd_catalog_set_progress(cat, plan_beside, cat);
    REQUIRE_OK(bd_restore(cat, src, "", at("all"), &rs, quiet, NULL), cat);
    bd_catalog_set_progress(cat, NULL, NULL);
    bd_test_group_files = 0;
    CHECK(rs.files_restored == FILES && !rs.files_failed && !rs.files_no_copy);
    CHECK(plans > 0 && !wrong);

    /* A folder and two files, one of them in the folder too. */
    const char *picks[] = {"d1", "d1/f001.txt", "d2/f002.txt"};
    bd_restore_opts o;
    bd_restore_counts c;
    memset(&o, 0, sizeof(o));
    o.picks = picks;
    o.n_picks = 3;
    REQUIRE_OK(bd_restore_plan_counts(cat, src, "", at("some"), &o, no_step, NULL, &c), cat);
    CHECK(c.files == FILES / 3 + 1);
    CHECK(bd_restore_room(cat, src, "", at("some"), &o, 0, &need, &room) == BD_OK && need > 0);
    REQUIRE_OK(bd_restore_ex(cat, src, "", at("some"), &o, &rs, quiet, NULL), cat);
    CHECK(rs.files_restored == FILES / 3 + 1 && !rs.files_failed);
    CHECK(there("some/d1/f001.txt") && there("some/d1/f004.txt") && there("some/d2/f002.txt"));
    CHECK(!there("some/d2/f005.txt") && !there("some/d0/f000.txt"));

    /* Told to stop, it stops; and the next plan is whole again. */
    volatile long stop = 1;
    memset(&o, 0, sizeof(o));
    o.stop = &stop;
    CHECK(bd_restore_plan_counts(cat, src, "", at("other"), &o, no_step, NULL, &c) == BD_ERR_CANCELLED);
    stop = 0;
    REQUIRE_OK(bd_restore_plan_counts(cat, src, "", at("other"), &o, no_step, NULL, &c), cat);
    CHECK(c.files == FILES);
    bd_catalog_close(cat);
}

static void test_times(void)
{
    const int64_t s = 1000000000LL;
    CHECK(bd_time_ns(5, 7) == 5 * s + 7);
    CHECK(bd_time_ns(-5, 100) == -5 * s + 100);
    CHECK(bd_time_ns(-11644473600LL, 0) == BD_TIME_FIRST); /* 1601 */
    CHECK(bd_time_ns(253402300799LL, 0) == BD_TIME_LAST);  /* 9999 */
    CHECK(bd_time_ns(-9223372036LL, 0) <= -9223372036LL * s && bd_time_ns(9223372036LL, 999999999) > 0);
}

static void test_packs(void)
{
    static unsigned char buf[200000];
    unsigned x = 1;
    for (size_t i = 0; i < sizeof(buf); i++) {
        x = x * 1103515245u + 12345u;
        buf[i] = (unsigned char)(x >> 16);
    }
    CHECK(!bd_data_packs(buf, sizeof(buf)) && !bd_data_packs(buf, 9000));
    FILE *f = bd_fopen(at("photo"), "wb");
    if (!f || fwrite(buf, 1, sizeof(buf), f) != sizeof(buf) || fclose(f) != 0) exit(1);
    CHECK(!bd_file_packs(at("photo"), sizeof(buf)));
    memset(buf + 60000, 'a', sizeof(buf) - 60000);
    CHECK(bd_data_packs(buf, sizeof(buf)));
    CHECK(!bd_data_packs(buf + 60000, 4096)); /* it takes one cluster either way */
    if (!(f = bd_fopen(at("text"), "wb")) || fwrite(buf, 1, sizeof(buf), f) != sizeof(buf) || fclose(f) != 0) exit(1);
    CHECK(bd_file_packs(at("text"), sizeof(buf)));
}

int main(void)
{
    char tmp[512], id[37];
    bd_test_hw_read = no_disk_known;
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-r3m5-%.8s", tmp, id);
    bd_mkdirs(base);
    test_times();
    test_packs();
    test_restores();
    remove_tree(base);
    if (failures) printf("%d checks failed\n", failures);
    else puts("ok");
    return failures != 0;
}
