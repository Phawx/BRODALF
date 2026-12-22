/* The 0.26.0 critique, helper c, what the command line cannot make: drive
 * tests cut short as an older BRODALF left them, or by a drive full too
 * soon (3), and two volumes of a disk that says neither a serial number nor
 * a partition table ID (76). */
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

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

#define MB (1024 * 1024)

/* What each folder's disk says of itself: which disk it is now, from the
 * folder's name (one-*: one disk), and nothing else. */
static int only_which_disk(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    hw->disk_bytes = -1;
    const char *one = strstr(root, "/one-"), *name = strrchr(root, '/');
    snprintf(hw->disk_now, sizeof(hw->disk_now), "disk:%s@%s", one ? "one" : name ? name + 1 : root, name ? name + 1 : root);
    return -1;
}

static bd_drive_test_info info_of(bd_catalog *cat, int64_t drive)
{
    bd_drive_test_info ti;
    memset(&ti, 0, sizeof(ti));
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    return ti;
}

static char *first_file(bd_catalog *cat, const char *drive)
{
    static char p[2300];
    snprintf(p, sizeof(p), "%s/BRODALF/%s-drive-test/test-00001.bin", at(drive), bd_catalog_uuid(cat));
    return p;
}

static void write_test(bd_catalog *cat, int64_t drive, int64_t written, int64_t free_then)
{
    bd_drive_test_stats st;
    bd_test_free_bytes = written;
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.bytes_written == written);
    /* As if it had meant to write more: the drive went away, or was full. */
    bd_test_free_bytes = free_then;
}

static void test_cut_short(void)
{
    write_file(at("t/Src/a.txt"), "alpha");
    bd_mkdirs(at("t/drive"));
    bd_catalog *cat;
    int64_t src, drive;
    REQUIRE_OK(bd_catalog_create(at("t/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("t/Src"), &src), cat);
    REQUIRE_OK(bd_media_init(cat, at("t/drive"), "Stick", 0, &drive), cat);
    bd_test_drive_test_file_bytes = MB;
    bd_drive_test_stats st;

    /* A drive full before the planned size: no pass, nothing recorded, the
     * test files gone, and the drive can be tested again. */
    write_test(cat, drive, 3 * MB, 3 * MB);
    CHECK(bd_exec(cat, "UPDATE media_test SET planned_bytes=9*1024*1024") == 0);
    CHECK(info_of(cat, drive).bytes_meant == 9 * MB && info_of(cat, drive).bytes_written == 3 * MB);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.cut_short && !st.passed && st.bytes_meant == 9 * MB && st.bytes_good == 3 * MB && !st.files_left);
    CHECK(info_of(cat, drive).state == BD_DRIVE_TEST_NONE && !exists(first_file(cat, "t/drive")));

    /* What reads back wrong fails it all the same... */
    write_test(cat, drive, 3 * MB, 3 * MB);
    CHECK(bd_exec(cat, "UPDATE media_test SET planned_bytes=9*1024*1024") == 0);
    write_file(first_file(cat, "t/drive"), "not the test data");
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(!st.passed && !st.cut_short && st.bytes_bad == MB);
    CHECK(info_of(cat, drive).state == BD_DRIVE_TEST_FAILED);
    /* ... and a test cut short after it leaves it failed; a whole one that
     * reads back right passes. */
    write_test(cat, drive, 3 * MB, 3 * MB);
    CHECK(bd_exec(cat, "UPDATE media_test SET planned_bytes=9*1024*1024") == 0);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.cut_short && info_of(cat, drive).state == BD_DRIVE_TEST_FAILED && info_of(cat, drive).failed);
    write_test(cat, drive, 3 * MB, 3 * MB);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.passed && info_of(cat, drive).state == BD_DRIVE_TEST_PASSED && !info_of(cat, drive).failed);

    /* A test BRODALF 0.26.0 left waiting: no plan of its own, or that of a
     * test before it. What was free then tells a cut one... */
    static const char *const older[] = {"UPDATE media_test SET planned_bytes=NULL, planned_seed=NULL",
                                        "UPDATE media_test SET planned_bytes=2*1024*1024, planned_seed='00'"};
    for (int i = 0; i < 2; i++) {
        write_test(cat, drive, 3 * MB, 8 * MB);
        CHECK(bd_exec(cat, older[i]) == 0 && bd_exec(cat, "UPDATE media_test SET free_bytes=8*1024*1024") == 0);
        CHECK(info_of(cat, drive).bytes_meant == 8 * MB);
        REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
        CHECK(st.cut_short && !st.passed);
        /* ... and a last file smaller than the others a whole one, whatever
         * is kept free by now. */
        write_test(cat, drive, 3 * MB + 4096, 8 * MB);
        CHECK(bd_exec(cat, older[i]) == 0 && bd_exec(cat, "UPDATE media_test SET free_bytes=8*1024*1024") == 0);
        CHECK(info_of(cat, drive).bytes_meant == 3 * MB + 4096);
        REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
        CHECK(st.passed && !st.cut_short);
    }

    /* A database from before the columns gets them as it is opened. */
    CHECK(bd_exec(cat, "ALTER TABLE media_test DROP COLUMN planned_bytes") == 0);
    CHECK(bd_exec(cat, "ALTER TABLE media_test DROP COLUMN planned_seed") == 0);
    CHECK(bd_exec(cat, "ALTER TABLE media_test DROP COLUMN written_plug") == 0);
    bd_catalog_mark_changed(cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("t/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("t/drive"), &drive, quiet, NULL), cat);
    CHECK(info_of(cat, drive).state == BD_DRIVE_TEST_PASSED);
    write_test(cat, drive, 3 * MB, 3 * MB);
    CHECK(info_of(cat, drive).bytes_meant == 3 * MB);
    bd_catalog_close(cat);
    bd_test_free_bytes = -1;
    bd_test_drive_test_file_bytes = 0;
}

/* A second volume, or a folder, of a disk that says neither a serial number
 * nor a partition table ID: known to be on the first drive's disk while
 * that is plugged in. */
static void test_same_disk_untold(void)
{
    bd_mkdirs(at("d/one-a"));
    bd_mkdirs(at("d/one-b"));
    bd_mkdirs(at("d/other"));
    bd_catalog *cat;
    int64_t a;
    char label[128];
    REQUIRE_OK(bd_catalog_create(at("d/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_init(cat, at("d/one-a"), "First", 0, &a), cat);
    CHECK(bd_media_same_disk(cat, at("d/one-b"), label, sizeof(label)) == a && !strcmp(label, "First"));
    CHECK(bd_media_same_disk(cat, at("d/other"), label, sizeof(label)) == 0 && !label[0]);
    bd_catalog_close(cat);
}

int main(void)
{
    bd_test_hw_read = only_which_disk;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-fixes-026c-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_cut_short();
    test_same_disk_untold();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
