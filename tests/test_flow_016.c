/* Core findings of the 0.16 flow review (reviews/flow-critique-0.16.md):
 * each test fails on 0.16.0 (see the notes at each one). */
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

static int64_t count_rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    return n;
}

/* Log lines, kept to look through. */
typedef struct { char text[16384]; } log_kept;

static void keep_log(void *ctx, const char *msg)
{
    log_kept *k = ctx;
    size_t len = strlen(k->text);
    snprintf(k->text + len, sizeof(k->text) - len, "%s\n", msg);
}

/* The test folders all sit on one disk: every drive is a disk of its own. */
static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

/* A check of a drive whose copies are all gone asks whether the drive is
 * there once a round, not once for each copy (0.16.0 asked 300 times
 * here, reading BRODALF.media from the drive each time). */
static void test_check_asks_once(void)
{
    enum { N = 300 };
    char name[64], text[64];
    for (int i = 0; i < N; i++) {
        snprintf(name, sizeof(name), "ask/Src/f%03d.txt", i);
        snprintf(text, sizeof(text), "file %d", i);
        write_file(at(name), text);
    }
    bd_mkdirs(at("ask/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("ask/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("ask/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("ask/drive"), "Emptied", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == N);

    /* The copies' folder is moved off the drive's BRODALF folder. */
    char from[1200], to[1200];
    snprintf(from, sizeof(from), "ask/drive/BRODALF/%s/Src", bd_catalog_uuid(cat));
    snprintf(to, sizeof(to), "ask/drive/away");
    CHECK(bd_rename_noreplace(at(from), at(to)) == 0);
    bd_check_stats cs;
    bd_test_presence_asks = 0;
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.copies == N && cs.missing == N && cs.ok == 0);
    CHECK(bd_test_presence_asks > 0 && bd_test_presence_asks <= 20);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='missing'") == N);

    /* Put back, they read back again. */
    CHECK(bd_rename_noreplace(at(to), at(from)) == 0);
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.copies == N && cs.ok == N);
    bd_catalog_close(cat);
}

/* A restore from a drive that hides names says what the user knows the
 * file as when its copy there is missing, knowing which drive hides names
 * from the store it opened instead of asking the catalog for each file. */
static void test_restore_hidden_names(void)
{
    write_file(at("hn/Src/Docs/letter.txt"), "a letter");
    write_file(at("hn/Src/Docs/note.txt"), "a note");
    bd_mkdirs(at("hn/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("hn/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, "a passphrase for the tests"), cat);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("hn/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("hn/drive"), "Hidden", BD_MEDIA_ENCRYPTED | BD_MEDIA_HIDE_NAMES, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2);

    /* The letter's copy is moved off the drive's BRODALF folder. */
    char rel[1024] = "";
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT c.path_on_media FROM copies c JOIN versions v ON v.id=c.version_id"
                           " JOIN nodes n ON n.id=v.node_id WHERE n.rel_path LIKE '%letter.txt'",
                           -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) snprintf(rel, sizeof(rel), "%s", (const char *)sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    CHECK(rel[0] && !strstr(rel, "letter"));
    char from[2048];
    snprintf(from, sizeof(from), "hn/drive/BRODALF/%s/%s", bd_catalog_uuid(cat), rel);
    CHECK(bd_rename_noreplace(at(from), at("hn/drive/away")) == 0);

    log_kept lk;
    lk.text[0] = '\0';
    bd_restore_stats rs;
    REQUIRE_OK(bd_restore(cat, src, "", at("hn/out"), &rs, keep_log, &lk), cat);
    CHECK(rs.files_restored == 1);
    CHECK(strstr(lk.text, "the copy on \"Hidden\" is missing: Docs/letter.txt") != NULL);
    const char *hidden = strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel;
    CHECK(strstr(lk.text, hidden) == NULL);
    if (!strstr(lk.text, "Docs/letter.txt")) fprintf(stderr, "  the log said:\n%s", lk.text);
    bd_catalog_close(cat);
}

static char *slurp(const char *path)
{
    FILE *f = bd_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    size_t got = buf ? fread(buf, 1, (size_t)n, f) : 0;
    fclose(f);
    if (buf) buf[got] = '\0';
    return buf;
}

static int64_t lines_in(const char *path, const char *with)
{
    char *text = slurp(path);
    int64_t n = 0;
    for (char *p = text; p && (p = strstr(p, with)) != NULL; p += strlen(with)) n++;
    free(text);
    return n;
}

static void log_lines(void *ctx, size_t i)
{
    (void)ctx;
    for (int k = 0; k < 250; k++) bd_applog("task %d line %d of the threads", (int)i, k);
}

/* The app log is kept open between lines instead of opened and closed for
 * each (0.16.0), and still: is read by others as it is written, moves to
 * .old past 1 MB, follows another BRODALF that moved it to .old or a file
 * deleted under it, and takes whole lines from several threads. */
static void test_app_log(void)
{
    bd_mkdirs(at("log"));
    const char *path = at("log/app.log");
    char old[2100];
    snprintf(old, sizeof(old), "%s.old", path);
    REQUIRE_OK(bd_applog_open(path), NULL);
    bd_applog("first line");
    CHECK(lines_in(path, "first line") == 1); /* on the disk at once */

    /* Another BRODALF moved it to .old: the next line starts a new log. */
    CHECK(bd_rename_replace(path, old) == 0);
    bd_applog("after the move");
    CHECK(lines_in(path, "after the move") == 1);
    CHECK(lines_in(old, "after the move") == 0 && lines_in(old, "first line") == 1);

    /* Deleted under it: made again. */
    CHECK(bd_remove(path) == 0);
    bd_applog("after the delete");
    CHECK(lines_in(path, "after the delete") == 1);

    /* Past 1 MB it moves to .old itself, and goes on in a new file. */
    char line[200];
    memset(line, 'x', 150);
    line[150] = '\0';
    for (int i = 0; i < 8000; i++) bd_applog("filler %s", line);
    bd_applog("after the limit");
    bd_stat_t st;
    CHECK(bd_stat(path, &st) == 0 && st.size < 1024 * 1024);
    CHECK(lines_in(path, "after the limit") == 1);
    CHECK(bd_stat(old, &st) == 0 && st.size > 1024 * 1024);
    CHECK(lines_in(path, "filler") + lines_in(old, "filler") == 8000);

    /* Whole lines from several threads at once. */
    REQUIRE_OK(bd_applog_open(at("log/threads.log")), NULL);
    bd_pool *pool = bd_pool_new(4, 0);
    bd_pool_run(pool, 8, log_lines, NULL);
    bd_pool_free(pool);
    CHECK(lines_in(at("log/threads.log"), " of the threads") == 8 * 250);
    char *text = slurp(at("log/threads.log"));
    int64_t newlines = 0;
    for (char *c = text; c && *c; c++) newlines += *c == '\n';
    CHECK(newlines == 8 * 250);
    free(text);
    REQUIRE_OK(bd_applog_open(NULL), NULL);
    bd_applog("not written anywhere");
    CHECK(lines_in(at("log/threads.log"), "not written") == 0);
}

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

static int holds(const char *path, const char *text)
{
    char *got = slurp(path);
    int same = got && strcmp(got, text) == 0;
    free(got);
    return same;
}

static void make_old(const char *path)
{
    FILE *f = bd_fopen(path, "r+b");
    if (f) {
        bd_set_mtime(f, (bd_now_ms() - 2 * 3600 * 1000) * 1000000);
        fclose(f);
    }
}

/* A user's file named like a temp file (x.brodalf-tmp) is backed up and
 * restored like any other, and neither it, its copy nor a file of that
 * name where a restore writes is ever removed. 0.16.0 removed the copy
 * on the drive when the file x came to be copied (its temp name), took a
 * copy waiting under that name for the copy of x.brodalf-tmp when the two
 * were the same, removed such a file where a restore wrote x, counted its
 * copy as a leftover to remove, and emptied a file named
 * brodalf-write-test.brodalf-tmp where a restore could not write. */
static void test_temp_named_files(void)
{
    write_file(at("tn/Src/Docs/report.txt.brodalf-tmp"), "the user's own file, named like a temp file");
    bd_mkdirs(at("tn/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("tn/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("tn/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("tn/drive"), "Drive", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    char on[2048];
    snprintf(on, sizeof(on), "tn/drive/BRODALF/%s/Src/Docs/report.txt.brodalf-tmp", bd_catalog_uuid(cat));
    CHECK(holds(at(on), "the user's own file, named like a temp file"));

    /* report.txt comes, whose temp name is that copy's name; and a pair
     * the same inside, copied in one group. */
    write_file(at("tn/Src/Docs/report.txt"), "the report");
    write_file(at("tn/Src/Docs/memo.txt"), "the same words");
    write_file(at("tn/Src/Docs/memo.txt.brodalf-tmp"), "the same words");
    write_file(at("tn/Src/Docs/plan.txt"), "the plan");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 4 && bs.files_failed == 0);
    CHECK(holds(at(on), "the user's own file, named like a temp file"));
    char memo[2048];
    snprintf(memo, sizeof(memo), "tn/drive/BRODALF/%s/Src/Docs/memo.txt.brodalf-tmp", bd_catalog_uuid(cat));
    CHECK(holds(at(memo), "the same words"));
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.copies == 5 && cs.ok == 5 && cs.missing == 0 && cs.bad == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 5);

    /* Old enough to be a leftover, the copies still are not one; a temp
     * file left by a copy that stopped is, and only it goes. So does one
     * the next backup finds at a temp name it wants. */
    make_old(at(on));
    char stale[2048], beside[2048], left[2048];
    snprintf(stale, sizeof(stale), "tn/drive/BRODALF/%s/Src/Docs/stale.txt.brodalf-tmp", bd_catalog_uuid(cat));
    snprintf(beside, sizeof(beside), "tn/drive/BRODALF/%s/.versions/Src/Docs/report.txt.v3.brodalf-tmp", bd_catalog_uuid(cat));
    snprintf(left, sizeof(left), "tn/drive/BRODALF/%s/Src/Docs/new.txt.brodalf-tmp", bd_catalog_uuid(cat));
    write_file(at(stale), "half of a file");
    write_file(at(beside), "maybe a copy kept alongside, not recorded");
    make_old(at(stale));
    make_old(at(beside));
    int64_t n = 0, bytes = 0;
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 1);
    int64_t removed = 0;
    REQUIRE_OK(bd_media_remove_leftovers(cat, drive, &removed), cat);
    CHECK(removed == 1 && !exists(at(stale)));
    CHECK(holds(at(on), "the user's own file, named like a temp file"));
    CHECK(holds(at(beside), "maybe a copy kept alongside, not recorded"));
    write_file(at(left), "half of a new file");
    write_file(at("tn/Src/Docs/new.txt"), "a new file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    left[strlen(left) - strlen(".brodalf-tmp")] = '\0';
    CHECK(holds(at(left), "a new file"));
    strcat(left, ".brodalf-tmp");
    CHECK(!exists(at(left)));

    /* Restored where nothing is, every file comes back. */
    bd_restore_stats rs;
    REQUIRE_OK(bd_restore(cat, src, "", at("tn/out1"), &rs, quiet, NULL), cat);
    CHECK(rs.files_restored == 6 && rs.files_failed == 0);
    CHECK(holds(at("tn/out1/Docs/report.txt.brodalf-tmp"), "the user's own file, named like a temp file"));
    CHECK(holds(at("tn/out1/Docs/report.txt"), "the report"));
    CHECK(holds(at("tn/out1/Docs/memo.txt"), "the same words"));
    CHECK(holds(at("tn/out1/Docs/memo.txt.brodalf-tmp"), "the same words"));

    /* Where files of that name are already: they stay as they are. */
    write_file(at("tn/out2/Docs/plan.txt.brodalf-tmp"), "a file of the user's where the restore writes");
    write_file(at("tn/out2/Docs/report.txt.brodalf-tmp"), "another of the user's");
    REQUIRE_OK(bd_restore(cat, src, "", at("tn/out2"), &rs, quiet, NULL), cat);
    CHECK(rs.files_restored == 5 && rs.files_conflict == 1 && rs.files_failed == 0);
    CHECK(holds(at("tn/out2/Docs/plan.txt.brodalf-tmp"), "a file of the user's where the restore writes"));
    CHECK(holds(at("tn/out2/Docs/report.txt.brodalf-tmp"), "another of the user's"));
    CHECK(holds(at("tn/out2/Docs/plan.txt"), "the plan"));
    CHECK(holds(at("tn/out2/Docs/report.txt"), "the report"));

    /* Where a restore cannot write (a file where its folder goes), it
     * tries a new file there: the user's of that name is left whole.
     * The files under the folder are left alone, said once (U129). */
    write_file(at("tn/out3/Docs"), "a file where the folder would go");
    write_file(at("tn/out3/brodalf-write-test.brodalf-tmp"), "the user's, again");
    bd_restore(cat, src, "", at("tn/out3"), &rs, quiet, NULL);
    CHECK(rs.files_restored == 0 && rs.files_link > 0);
    CHECK(holds(at("tn/out3/Docs"), "a file where the folder would go"));
    CHECK(holds(at("tn/out3/brodalf-write-test.brodalf-tmp"), "the user's, again"));
    CHECK(!exists(at("tn/out3/brodalf-write-test.1.brodalf-tmp")));
    bd_catalog_close(cat);
}

static int copy_file(const char *from, const char *to)
{
    FILE *in = bd_fopen(from, "rb"), *out = in ? bd_fopen(to, "wb") : NULL;
    char buf[65536];
    size_t n;
    int ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = 0;
    return ok;
}

/* Copies a backup finds on the drive after one whose catalog was never
 * saved (a crash, a power cut), and takes as they are after reading them
 * from the drive, count as read back, as after a check. 0.16.0 recorded
 * them as written and not read back yet, though they were just read. */
static void test_found_copies_read_back(void)
{
    write_file(at("fb/Src/a.txt"), "alpha");
    write_file(at("fb/Src/b.txt"), "bravo");
    bd_mkdirs(at("fb/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("fb/c.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("fb/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("fb/drive"), "Drive", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2);
    bd_catalog_close(cat);
    CHECK(copy_file(at("fb/c.brodalf"), at("fb/saved.brodalf")));

    /* a.txt changes (its new version goes alongside the old copy) and
     * c.txt comes; they are backed up, then the catalog is as it was. */
    write_file(at("fb/Src/a.txt"), "alpha, changed");
    write_file(at("fb/Src/c.txt"), "charlie");
    REQUIRE_OK(bd_catalog_open(at("fb/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("fb/drive"), &drive, quiet, NULL), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2 && bs.copies_alongside == 1);
    bd_catalog_close(cat);
    CHECK(copy_file(at("fb/saved.brodalf"), at("fb/c.brodalf")));

    REQUIRE_OK(bd_catalog_open(at("fb/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("fb/drive"), &drive, quiet, NULL), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 0 && bs.files_already_there == 2 && bs.files_failed == 0);
    /* The two found are read back; the two copies of the first backup,
     * never checked, are not. */
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 4);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                          " WHERE c.last_full_check_ms IS NOT NULL AND v.id=n.current_version_id"
                          " AND n.name IN ('a.txt','c.txt')") == 2);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE last_full_check_ms IS NULL") == 2);
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.copies == 4 && cs.ok == 4);
    bd_catalog_close(cat);
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-flow016-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_check_asks_once();
    test_restore_hidden_names();
    test_app_log();
    test_temp_named_files();
    test_found_copies_read_back();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all 0.16 flow checks passed\n");
    return 0;
}
