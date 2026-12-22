/* Copies counted before anything was read back from the drive, and the
 * drive test (still-missing-0.15.0 item 4). */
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

/* The test folders all sit on one disk: every drive is a disk of its own. */
static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

static void sets(bd_catalog *cat, bd_set_progress *out, int *n)
{
    memset(out, 0, sizeof(*out) * 4);
    REQUIRE_OK(bd_backup_sets(cat, out, 4, n), cat);
}

/* The entry for (set, drive) in bd_backup_set_drives, or NULL. */
static const bd_set_drive *set_drive(const bd_set_drive *v, int n, int set, int64_t media_id)
{
    for (int i = 0; i < n; i++)
        if (v[i].set == set && v[i].media_id == media_id) return &v[i];
    return NULL;
}

/* A copy written counts toward the full copies at once, as before, but as
 * written and not read back yet until a check reads it from the drive. */
static void test_counts(void)
{
    write_file(at("c/Src/a.txt"), "alpha");
    write_file(at("c/Src/b.txt"), "bravo charlie");
    bd_mkdirs(at("c/d1"));
    bd_mkdirs(at("c/d2"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c/c.brodalf"), &cat), NULL);
    bd_target tg = {2, 1};
    REQUIRE_OK(bd_target_set(cat, &tg), cat);
    int64_t src, d1, d2;
    REQUIRE_OK(bd_source_add(cat, at("c/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("c/d1"), "One", 0, &d1), cat);
    REQUIRE_OK(bd_media_init(cat, at("c/d2"), "Two", 0, &d2), cat);

    bd_set_progress sp[4];
    int n = 0;
    sets(cat, sp, &n);
    CHECK(n == 2 && sp[0].files_total == 2 && sp[0].files_done == 0 && sp[0].files_read_back == 0);

    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2);
    sets(cat, sp, &n);
    /* Written: the first full copy is done (the "done" rule is unchanged),
     * none of it read back yet. */
    CHECK(sp[0].files_done == 2 && sp[0].bytes_done == 18);
    CHECK(sp[0].files_read_back == 0 && sp[0].bytes_read_back == 0);
    CHECK(sp[1].files_done == 0 && sp[1].files_read_back == 0);
    bd_set_drive sd[8];
    int nd = 0;
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    const bd_set_drive *e = set_drive(sd, nd, 1, d1);
    CHECK(nd == 1 && e && e->files == 2 && e->files_unread == 2);

    /* Read back: the same copies, now read back. */
    bd_check_stats cs;
    REQUIRE_OK(bd_media_verify_unread(cat, d1, &cs, quiet, NULL), cat);
    CHECK(cs.ok == 2);
    sets(cat, sp, &n);
    CHECK(sp[0].files_done == 2 && sp[0].files_read_back == 2 && sp[0].bytes_read_back == 18);
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    e = set_drive(sd, nd, 1, d1);
    CHECK(nd == 1 && e && e->files == 2 && e->files_unread == 0);

    /* A second drive: its copies make the second full copy, written but
     * not read back; the drive read back stays the first. */
    REQUIRE_OK(bd_backup(cat, d2, 0, &bs, quiet, NULL), cat);
    sets(cat, sp, &n);
    CHECK(sp[0].files_done == 2 && sp[0].files_read_back == 2);
    CHECK(sp[1].files_done == 2 && sp[1].files_read_back == 0 && sp[1].bytes_read_back == 0);
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    e = set_drive(sd, nd, 1, d1);
    CHECK(e && e->files == 2 && e->files_unread == 0);
    e = set_drive(sd, nd, 2, d2);
    CHECK(e && e->files == 2 && e->files_unread == 2);

    /* Only one file read back from the second drive: half its full copy. */
    CHECK(bd_exec(cat, "UPDATE copies SET last_full_check_ms=strftime('%s','now')*1000 WHERE media_id=" "(SELECT id FROM media WHERE label='Two')"
                       " AND version_id IN (SELECT current_version_id FROM nodes WHERE name='a.txt')") == 0);
    sets(cat, sp, &n);
    CHECK(sp[1].files_done == 2 && sp[1].files_read_back == 1 && sp[1].bytes_read_back == 5);

    /* A check of every copy reads them back too. */
    REQUIRE_OK(bd_media_check(cat, d2, &cs, quiet, NULL), cat);
    sets(cat, sp, &n);
    CHECK(sp[1].files_read_back == 2 && sp[1].bytes_read_back == 18);

    /* The first drive's copies were rewritten (as after a damaged copy):
     * written again, not read back. Each drive stays the full copy it was,
     * with its own copies not read back (critique 0.26.0, 17). */
    CHECK(bd_exec(cat, "UPDATE copies SET last_full_check_ms=NULL WHERE media_id=(SELECT id FROM media WHERE label='One')") == 0);
    sets(cat, sp, &n);
    CHECK(sp[0].files_done == 2 && sp[0].files_read_back == 0);
    CHECK(sp[1].files_done == 2 && sp[1].files_read_back == 2);
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    e = set_drive(sd, nd, 1, d1);
    CHECK(e && e->files == 2 && e->files_unread == 2);
    e = set_drive(sd, nd, 2, d2);
    CHECK(e && e->files == 2 && e->files_unread == 0);

    /* A changed file has no copy of its new contents: neither shade. */
    write_file(at("c/Src/a.txt"), "ALPHA!");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    sets(cat, sp, &n);
    CHECK(sp[0].files_done == 1 && sp[0].files_read_back == 0 && sp[0].bytes_read_back == 0);
    bd_catalog_close(cat);
}

/* ---- Two partitions of one disk (critique 0.22.0, 2, 3, 4, 13) ---------- */

/* The folders named twin... stand for partitions of one disk: the same
 * model, serial number and size. Every other folder says nothing. */
static int twin_disks(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    if (!strstr(root, "twin")) return -1;
    snprintf(hw->model, sizeof(hw->model), "%s", "Test Disk");
    snprintf(hw->serial, sizeof(hw->serial), "%s", "TWIN00042");
    hw->disk_bytes = (int64_t)500 * 1000 * 1000 * 1000;
    return 0;
}

typedef struct { int64_t id, same_id; char same[64]; } same_find;

static int same_find_cb(void *ctx, const bd_media_info *m)
{
    same_find *f = ctx;
    f->id = m->media_id;
    f->same_id = m->same_disk_id;
    snprintf(f->same, sizeof(f->same), "%s", m->same_disk_as ? m->same_disk_as : "");
    return 0;
}

static void test_same_disk(void)
{
    bd_test_hw_read = twin_disks;
    write_file(at("s/Src/a.txt"), "alpha");
    write_file(at("s/Src/b.txt"), "bravo charlie");
    write_file(at("s/Src/c.txt"), "charlie delta echo");
    bd_mkdirs(at("s/one"));
    bd_mkdirs(at("s/twinA"));
    bd_mkdirs(at("s/twinB"));
    bd_mkdirs(at("s/twinC"));
    bd_mkdirs(at("s/stick"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("s/c.brodalf"), &cat), NULL);
    bd_target tg = {3, 3};
    REQUIRE_OK(bd_target_set(cat, &tg), cat);
    int64_t src, d1, ta, tb, st;
    REQUIRE_OK(bd_source_add(cat, at("s/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("s/one"), "One", 0, &d1), cat);
    REQUIRE_OK(bd_media_init(cat, at("s/twinA"), "Twin A", 0, &ta), cat);

    /* Before a third folder of that disk is set up: the drive already on it. */
    char label[64];
    CHECK(bd_media_same_disk(cat, at("s/twinB"), label, sizeof(label)) == ta && strcmp(label, "Twin A") == 0);
    CHECK(bd_media_same_disk(cat, at("s/stick"), label, sizeof(label)) == 0 && label[0] == 0);
    REQUIRE_OK(bd_media_init(cat, at("s/twinB"), "Twin B", 0, &tb), cat);
    REQUIRE_OK(bd_media_init(cat, at("s/stick"), "Stick", 0, &st), cat);
    CHECK(bd_media_same_disk(cat, at("s/twinC"), label, sizeof(label)) == ta);

    /* Each knows the other; the one set up later names the earlier one. */
    same_find f;
    memset(&f, 0, sizeof(f));
    REQUIRE_OK(bd_media_get(cat, tb, 0, same_find_cb, &f), cat);
    CHECK(f.same_id == ta && strcmp(f.same, "Twin A") == 0);
    memset(&f, 0, sizeof(f));
    REQUIRE_OK(bd_media_get(cat, ta, 0, same_find_cb, &f), cat);
    CHECK(f.same_id == tb && strcmp(f.same, "Twin B") == 0);
    memset(&f, 0, sizeof(f));
    REQUIRE_OK(bd_media_get(cat, d1, 0, same_find_cb, &f), cat);
    CHECK(f.same_id == 0 && f.same[0] == 0);

    /* Every file a copy short of three: a copy on each counts. */
    bd_backup_preview_info pv;
    bd_backup_fit_info fi;
    REQUIRE_OK(bd_backup_preview(cat, tb, 0, &pv), cat);
    REQUIRE_OK(bd_backup_fit(cat, tb, &pv, &fi), cat);
    CHECK(pv.files_to_copy == 3 && fi.files_fit == 3 && fi.files_short == 3 && fi.files_short_fit == 3);

    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, ta, 0, &bs, quiet, NULL), cat);
    /* Twin B would add nothing that counts: Twin A, on its disk, has them. */
    REQUIRE_OK(bd_backup_preview(cat, tb, 0, &pv), cat);
    REQUIRE_OK(bd_backup_fit(cat, tb, &pv, &fi), cat);
    CHECK(pv.files_to_copy == 3 && fi.files_fit == 3 && fi.files_short == 0 && fi.files_short_fit == 0);
    /* The stick would. */
    REQUIRE_OK(bd_backup_preview(cat, st, 0, &pv), cat);
    REQUIRE_OK(bd_backup_fit(cat, st, &pv, &fi), cat);
    CHECK(fi.files_short == 3 && fi.files_short_fit == 3);

    /* Twin B holds every file too, but its disk counts once: the full
     * copies name One and Twin A, never Twin B. */
    REQUIRE_OK(bd_backup(cat, tb, 0, &bs, quiet, NULL), cat);
    bd_set_progress sp[4];
    int n = 0;
    sets(cat, sp, &n);
    CHECK(n == 3 && sp[0].files_done == 3 && sp[1].files_done == 3 && sp[2].files_done == 0);
    bd_set_drive sd[8];
    int nd = 0;
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    CHECK(nd == 2 && set_drive(sd, nd, 1, d1) && set_drive(sd, nd, 2, ta));
    for (int i = 0; i < nd; i++) CHECK(sd[i].media_id != tb);

    /* The stick holds one file only: the third full copy is the stick's
     * one file, not Twin B's three. */
    bd_test_free_bytes = 10; /* room for "alpha" only, nothing kept free */
    REQUIRE_OK(bd_backup_preview(cat, st, 0, &pv), cat);
    REQUIRE_OK(bd_backup_fit(cat, st, &pv, &fi), cat);
    CHECK(pv.files_to_copy == 3 && pv.bytes_short > 0);
    CHECK(fi.files_fit == 1 && fi.bytes_fit == 5 && fi.files_short == 3 && fi.files_short_fit == 1);
    REQUIRE_OK(bd_backup(cat, st, 0, &bs, quiet, NULL), cat);
    bd_test_free_bytes = -1;
    CHECK(bs.files_copied == 1);
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    const bd_set_drive *e = set_drive(sd, nd, 3, st);
    CHECK(nd == 3 && e && e->files == 1);
    for (int i = 0; i < nd; i++) CHECK(sd[i].media_id != tb);

    /* A copy Twin B has read back stands for the disk instead of Twin A's. */
    bd_check_stats cs;
    REQUIRE_OK(bd_media_verify_unread(cat, tb, &cs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup_set_drives(cat, sd, 8, &nd), cat);
    e = set_drive(sd, nd, 2, tb);
    CHECK(e && e->files == 3 && e->files_unread == 0);
    for (int i = 0; i < nd; i++) CHECK(sd[i].media_id != ta);
    bd_catalog_close(cat);
    bd_test_hw_read = no_disk_known;
}

/* ---- The drive test ---------------------------------------------------- */

#define MB (1024 * 1024)

typedef struct {
    int saw_write, saw_read, cancel_after;
    bd_catalog *cat;
} prog;

static void on_progress(void *ctx, const bd_progress *p)
{
    prog *g = ctx;
    if (!p->phase) return;
    if (!strcmp(p->phase, "test write")) g->saw_write = 1;
    if (!strcmp(p->phase, "test read")) g->saw_read = 1;
    /* Stop once a file and a half is written; each call waits out the
     * tenth of a second between calls, so the next one comes. */
    if (g->cancel_after && !strcmp(p->phase, "test write") && !p->done) {
        if (p->bytes_done >= MB + MB / 2) bd_catalog_cancel(g->cat);
        else bd_sleep_ms(110);
    }
}

typedef struct { int64_t id; int test, uncounted; } media_find;

static int find_media(void *ctx, const bd_media_info *m)
{
    media_find *f = ctx;
    if (m->media_id == f->id) {
        f->test = m->drive_test;
        f->uncounted = m->uncounted;
    }
    return 0;
}

static media_find media_of(bd_catalog *cat, int64_t id)
{
    media_find f = {id, -1, -1};
    REQUIRE_OK(bd_list_media(cat, find_media, &f), cat);
    return f;
}

/* <drive>/BRODALF/<catalog id>-drive-test/<name> */
static char *test_path(bd_catalog *cat, const char *drive, const char *name)
{
    static char buf[4][2048];
    static int i = 0;
    i = (i + 1) % 4;
    snprintf(buf[i], sizeof(buf[i]), "%s/BRODALF/%s-drive-test%s%s", at(drive), bd_catalog_uuid(cat), name ? "/" : "",
             name ? name : "");
    return buf[i];
}

static int copy_file(const char *from, const char *to)
{
    FILE *a = bd_fopen(from, "rb"), *b = bd_fopen(to, "r+b");
    if (!a || !b) {
        if (a) fclose(a);
        if (b) fclose(b);
        return -1;
    }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), a)) > 0) fwrite(buf, 1, n, b);
    fclose(a);
    fclose(b);
    return 0;
}

static void test_drive_test(void)
{
    write_file(at("t/Src/a.txt"), "alpha");
    bd_mkdirs(at("t/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("t/c.brodalf"), &cat), NULL);
    bd_target tg = {1, 1};
    REQUIRE_OK(bd_target_set(cat, &tg), cat);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("t/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("t/drive"), "Stick", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_media_verify_unread(cat, drive, &(bd_check_stats){0}, quiet, NULL), cat);

    bd_drive_test_info ti;
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_NONE && !ti.failed && ti.files_on_drive == 0);
    CHECK(media_of(cat, drive).test == BD_DRIVE_TEST_NONE);

    /* Three test files of 1 MiB and one of 4 KiB fill the free space. */
    bd_test_free_bytes = 3 * MB + 4096 + 100;
    bd_test_drive_test_file_bytes = MB;
    prog g = {0, 0, 0, cat};
    bd_catalog_set_progress(cat, on_progress, &g);
    bd_drive_test_stats st;
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.bytes_planned == 3 * MB + 4096 && st.bytes_written == 3 * MB + 4096 && st.files == 4);
    CHECK(!st.full_early && !st.write_failed && g.saw_write);
    CHECK(exists(test_path(cat, "t/drive", "test-00001.bin")) && exists(test_path(cat, "t/drive", "test-00004.bin")));
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_WAITING && ti.bytes_written == 3 * MB + 4096 && ti.files_on_drive == 4);
    CHECK(media_of(cat, drive).test == BD_DRIVE_TEST_WAITING);
    /* Its copies still count; nothing is backed up to it while the test
     * data waits. */
    CHECK(media_of(cat, drive).uncounted == 0);
    write_file(at("t/Src/b.txt"), "bravo");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(bd_backup(cat, drive, 0, &bs, quiet, NULL) == BD_ERR_INVALID);
    CHECK(strstr(bd_catalog_error(cat), "test data") != NULL);

    /* Read back as written: passed, and the test data is gone. */
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.passed && st.bytes_good == 3 * MB + 4096 && st.bytes_bad == 0 && st.first_bad_at == -1 && g.saw_read);
    CHECK(st.files == 4 && st.files_left == 0);
    CHECK(!exists(test_path(cat, "t/drive", NULL)));
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_PASSED && !ti.failed && ti.bytes_good == 3 * MB + 4096 && ti.tested_ms > 0);
    CHECK(ti.files_on_drive == 0);
    CHECK(bd_drive_test_read(cat, drive, &st, quiet, NULL) == BD_ERR_NOT_FOUND);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1);

    /* A drive that wraps around: past its real size, what is written lands
     * on what was written first, which then reads back as later data. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    CHECK(copy_file(test_path(cat, "t/drive", "test-00003.bin"), test_path(cat, "t/drive", "test-00001.bin")) == 0);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(!st.passed && st.bytes_bad == MB && st.bytes_good == 2 * MB + 4096 && st.first_bad_at == 0);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_FAILED && ti.failed && !ti.write_failed && !ti.unreadable && ti.bytes_bad == MB);
    CHECK(!exists(test_path(cat, "t/drive", NULL)));
    /* Marked: its copies no longer count, and nothing goes to it. */
    media_find mf = media_of(cat, drive);
    CHECK(mf.test == BD_DRIVE_TEST_FAILED && mf.uncounted == 4);
    bd_set_progress sp[4];
    int n = 0;
    sets(cat, sp, &n);
    CHECK(sp[0].files_total == 2 && sp[0].files_done == 0);
    CHECK(bd_backup(cat, drive, 0, &bs, quiet, NULL) == BD_ERR_INVALID);
    CHECK(strstr(bd_catalog_error(cat), "failed the drive test") != NULL);

    /* A test after it: while its test data waits the drive still failed;
     * cut short at the end, it fails again (first wrong byte there). */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_WAITING && ti.failed);
    CHECK(media_of(cat, drive).uncounted == 4);
    FILE *f = bd_fopen(test_path(cat, "t/drive", "test-00004.bin"), "wb");
    if (f) {
        fwrite("x", 1, 1, f);
        fclose(f);
    }
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(!st.passed && st.first_bad_at == 3 * MB && st.bytes_bad == 4096);

    /* One that passes: its copies count again. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.passed);
    mf = media_of(cat, drive);
    CHECK(mf.test == BD_DRIVE_TEST_PASSED && mf.uncounted == 0);
    sets(cat, sp, &n);
    CHECK(sp[0].files_done == 2);

    /* Stopped while writing: the test files go again and the earlier
     * result stays. */
    g.cancel_after = 1;
    CHECK(bd_drive_test_write(cat, drive, &st, quiet, NULL) == BD_ERR_CANCELLED);
    CHECK(st.files >= 1 && st.files < 4);
    g.cancel_after = 0;
    CHECK(!exists(test_path(cat, "t/drive", NULL)));
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_PASSED && ti.files_on_drive == 0);

    /* Removed without reading back: forgotten. Only BRODALF's own test
     * files go; anything else in their folder stays. */
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    write_file(test_path(cat, "t/drive", "notes.txt"), "mine");
    int64_t removed = 0;
    REQUIRE_OK(bd_drive_test_remove(cat, drive, &removed), cat);
    CHECK(removed == 4);
    CHECK(exists(test_path(cat, "t/drive", "notes.txt")) && !exists(test_path(cat, "t/drive", "test-00001.bin")));
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_PASSED);
    /* A file left over from a test that was never finished (a power cut)
     * is removed by the next test. */
    write_file(test_path(cat, "t/drive", "test-00009.bin"), "old");
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    CHECK(!exists(test_path(cat, "t/drive", "test-00009.bin")));

    /* After it was plugged in again the drive could not be read at all. */
    REQUIRE_OK(bd_drive_test_unreadable(cat, drive), cat);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.state == BD_DRIVE_TEST_FAILED && ti.unreadable);
    CHECK(media_of(cat, drive).uncounted == 4);
    CHECK(bd_drive_test_unreadable(cat, drive) == BD_ERR_NOT_FOUND);
    REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
    CHECK(ti.files_on_drive == 4);
    REQUIRE_OK(bd_drive_test_remove(cat, drive, &removed), cat);
    CHECK(removed == 4);

    /* A drive that takes no test data at all, as one that is read-only:
     * nothing tested, nothing waits, an earlier result stays (critique
     * 0.23.0, U15). Here the first test file's name is taken by a folder,
     * and then the test data's folder by a file. */
    {
        char tdir[1200], first[1300];
        snprintf(tdir, sizeof(tdir), "%s/BRODALF/%s-drive-test", at("t/drive"), bd_catalog_uuid(cat));
        snprintf(first, sizeof(first), "%s/test-00001.bin", tdir);
        CHECK(bd_mkdirs(first) == 0);
        CHECK(bd_drive_test_write(cat, drive, &st, quiet, NULL) == BD_ERR_IO);
        CHECK(strstr(bd_catalog_error(cat), "read-only") != NULL && !st.write_failed);
        REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
        CHECK(ti.state == BD_DRIVE_TEST_FAILED && ti.unreadable && ti.written_ms == 0);
        CHECK(media_of(cat, drive).test == BD_DRIVE_TEST_FAILED);
        bd_rmdir_empty(first);
        char aside[1300];
        snprintf(aside, sizeof(aside), "%s.aside", tdir);
        CHECK(bd_rename_noreplace(tdir, aside) == 0); /* it holds a file of the person's from above */
        write_file(tdir, "a file where the folder goes");
        CHECK(bd_drive_test_write(cat, drive, &st, quiet, NULL) == BD_ERR_IO);
        CHECK(strstr(bd_catalog_error(cat), "read-only") != NULL);
        REQUIRE_OK(bd_drive_test_get(cat, drive, &ti), cat);
        CHECK(ti.state == BD_DRIVE_TEST_FAILED && ti.written_ms == 0);
        CHECK(bd_remove(tdir) == 0);
        CHECK(bd_rename_noreplace(aside, tdir) == 0);
    }

    /* No room to test. */
    bd_test_free_bytes = 100;
    CHECK(bd_drive_test_write(cat, drive, &st, quiet, NULL) == BD_ERR_INVALID);
    bd_test_free_bytes = 3 * MB + 4096;

    /* Only a drive that is plugged in. */
    bd_media_disconnect(cat, drive);
    CHECK(bd_drive_test_write(cat, drive, &st, quiet, NULL) == BD_ERR_NOT_FOUND);
    bd_catalog_set_progress(cat, NULL, NULL);
    bd_catalog_close(cat);
    bd_test_free_bytes = -1;
    bd_test_drive_test_file_bytes = 0;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-readback-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_counts();
    test_same_disk();
    test_drive_test();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all read-back checks passed\n");
    return 0;
}
