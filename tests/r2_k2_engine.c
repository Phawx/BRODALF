/* Files behind their last backup when a scan was cut short or their root
 * became part of a larger one; what jobs leave in the database; a folder
 * held open. */
#include "brodalf.h"
#include "internal.h"
#include "platform.h"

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

static int holds(const char *rel, const char *text)
{
    char buf[256];
    FILE *f = bd_fopen(at(rel), "rb");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strcmp(buf, text) == 0;
}

static void quiet(void *ctx, const char *line)
{
    (void)ctx;
    (void)line;
}

static int64_t num(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t v = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) {
        fprintf(stderr, "%s: %s\n", sql, sqlite3_errmsg(cat->db));
        exit(1);
    }
    if (sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return v;
}

/* Files a, c and big changed or came after the first backup; the folder has
 * them as they were at that. */
static bd_catalog *behind(const char *name, int64_t *src)
{
    char rel[300];
#define IN(p) (snprintf(rel, sizeof(rel), "%s/All/Src/%s", name, p), rel)
    put(IN("a.txt"), "first of a");
    put(IN("b.txt"), "b");
    put(IN("sub/c.txt"), "c");
    snprintf(rel, sizeof(rel), "%s/drive", name);
    bd_mkdirs(at(rel));
    bd_catalog *cat;
    int64_t drive;
    bd_scan_stats ss;
    bd_backup_stats bs;
    char db[300], dr[300], root[300];
    snprintf(db, sizeof(db), "%s/c.brodalf", name);
    snprintf(dr, sizeof(dr), "%s/drive", name);
    snprintf(root, sizeof(root), "%s/All/Src", name);
    REQUIRE_OK(bd_catalog_create(at(db), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at(root), src), cat);
    REQUIRE_OK(bd_media_init(cat, at(dr), "Red", 0, &drive), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    put(IN("a.txt"), "second of a, the last");
    put(IN("sub/new.txt"), "made later");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    put(IN("a.txt"), "first of a");
    bd_remove(at(IN("sub/new.txt")));
    REQUIRE_OK(bd_behind_begin(cat), cat);
    return cat;
}

/* A scan that recorded them as changed and deleted and never got to its end
 * (a crash): the next one takes that back all the same. */
static void test_scan_cut(void)
{
    int64_t src;
    char rel[300], differs[512];
    const char *name = "cut";
    bd_catalog *cat = behind(name, &src);
    CHECK(num(cat, "SELECT COUNT(*) FROM settings WHERE key GLOB 'catch_up.*'") == 1);
    bd_scan_stats ss;
    CHECK(bd_exec(cat, "DELETE FROM settings WHERE key GLOB 'catch_up.*'") == 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_changed == 1 && ss.files_deleted == 1);
    char sql[200];
    snprintf(sql, sizeof(sql), "INSERT INTO settings(key, value) VALUES('catch_up.%lld','recovered'); INSERT INTO folder_looks(source_id, job_id) SELECT %lld, MAX(id) FROM jobs", (long long)src,
             (long long)src);
    CHECK(bd_exec(cat, sql) == 0);
    CHECK(bd_exec(cat, "DELETE FROM root_scans WHERE job_id=(SELECT MAX(job_id) FROM root_scans)") == 0);

    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_older_here == 1 && ss.files_missing_here == 1 && ss.files_changed == 0 && ss.files_deleted == 0);
    CHECK(num(cat, "SELECT COUNT(*) FROM settings WHERE key GLOB 'catch_up.*'") == 0);
    if (bd_audit(cat, differs, sizeof(differs))) {
        fprintf(stderr, "%s\n", differs);
        failures++;
    }
    bd_catch_up_stats cs;
    REQUIRE_OK(bd_catch_up(cat, 0, &cs, quiet, NULL), cat);
    CHECK(cs.files_done == 2 && !cs.files_failed && !cs.files_kept);
    CHECK(holds(IN("a.txt"), "second of a, the last") && holds(IN("sub/new.txt"), "made later"));
    CHECK(num(cat, "SELECT COUNT(*) FROM main.restore_checked") == 0);
    bd_catalog_close(cat);
}

/* The folder above becomes the root before the first scan. */
static void test_outer_root(void)
{
    int64_t src, all;
    char rel[300];
    const char *name = "outer";
    bd_catalog *cat = behind(name, &src);
    /* ... with many files changed at once in it: that waits for the user's
     * word still. */
    char sql[200];
    snprintf(sql, sizeof(sql), "INSERT INTO alarms(source_id, first_job, found_job) VALUES(%lld,1,1)", (long long)src);
    CHECK(bd_exec(cat, sql) == 0);
    REQUIRE_OK(bd_source_add_holding(cat, at("outer/All"), &all), cat);
    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM alarms WHERE accepted_job IS NULL AND source_id=%lld", (long long)all);
    CHECK(num(cat, sql) == 1);
    CHECK(bd_exec(cat, "DELETE FROM alarms") == 0);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_older_here == 1 && ss.files_missing_here == 1 && ss.files_changed == 0 && ss.files_deleted == 0);
    CHECK(num(cat, "SELECT COUNT(*) FROM settings WHERE key GLOB 'catch_up.*'") == 0);
    bd_catch_up_stats cs;
    REQUIRE_OK(bd_catch_up(cat, 0, &cs, quiet, NULL), cat);
    CHECK(cs.files_done == 2 && holds(IN("a.txt"), "second of a, the last") && holds(IN("sub/new.txt"), "made later"));
    bd_catalog_close(cat);
}

static void test_left_behind(void)
{
    put("grow/One/a.txt", "a");
    put("grow/Two/b.txt", "b");
    bd_mkdirs(at("grow/drive"));
    bd_catalog *cat;
    int64_t one, two, drive;
    bd_scan_stats ss;
    bd_backup_stats bs;
    bd_restore_stats rs;
    bd_restore_counts rc;
    REQUIRE_OK(bd_catalog_create(at("grow/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("grow/One"), &one), cat);
    REQUIRE_OK(bd_source_add(cat, at("grow/Two"), &two), cat);
    REQUIRE_OK(bd_media_init(cat, at("grow/drive"), "Red", 0, &drive), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);

    /* A finished restore: known until the program ends, not in the database. */
    REQUIRE_OK(bd_restore(cat, one, "", at("grow/out"), &rs, quiet, NULL), cat);
    CHECK(rs.files_restored == 1);
    CHECK(num(cat, "SELECT COUNT(*) FROM main.restore_checked") == 0);
    REQUIRE_OK(bd_restore_plan_counts(cat, one, "", at("grow/out"), NULL, NULL, NULL, &rc), cat);
    CHECK(rc.files == 0 && rc.files_checked == 1);
    /* One with something left to do is kept in it, and what was known goes on. */
    put("grow/One/more.txt", "more");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    put("grow/out/more.txt", "in the way");
    REQUIRE_OK(bd_restore(cat, one, "", at("grow/out"), &rs, quiet, NULL), cat);
    CHECK(rs.files_conflict == 1 && rs.files_already_there == 1);
    CHECK(num(cat, "SELECT COUNT(*) FROM main.restore_checked") == 1);
    /* ... until nobody went on with it for a month. */
    bd_test_clock_ms += 31 * 86400000LL;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(num(cat, "SELECT COUNT(*) FROM main.restore_checked") == 0);
    bd_test_clock_ms = 0;

    for (int i = 0; i < 150; i++) bd_media_note_space(cat, drive, 1000, 500 + i, "plugged in");
    CHECK(num(cat, "SELECT COUNT(*) FROM space_log") == 100);
    CHECK(num(cat, "SELECT MAX(free_bytes) FROM space_log") == 649);

    /* 2,000 jobs later the last whole scan of a root not scanned since is
     * known still. */
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    int64_t last = num(cat, "SELECT MAX(job_id) FROM root_scans WHERE whole<>0");
    CHECK(num(cat, "SELECT changed FROM jobs WHERE id=(SELECT MAX(job_id) FROM root_scans WHERE whole<>0)") == 0);
    CHECK(bd_exec(cat, "UPDATE sources SET active=0 WHERE name='Two'") == 0);
    for (int i = 0; i < 3; i++) {
        char sql[128];
        snprintf(sql, sizeof(sql), "INSERT INTO jobs(id, kind, started_ms, status) VALUES(%lld,'x',1,'done')", (long long)(last + 2500 * (i + 1)));
        CHECK(bd_exec(cat, sql) == 0);
        REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    }
    char kept[128];
    snprintf(kept, sizeof(kept), "SELECT COUNT(*) FROM root_scans r JOIN jobs j ON j.id=r.job_id WHERE r.source_id=%lld AND r.job_id=%lld", (long long)two, (long long)last);
    CHECK(num(cat, kept) == 1);
    bd_catalog_close(cat);
}

static void test_held(void)
{
    bd_mkdirs(at("held/disk/out"));
    bd_held_folder *h = bd_hold_folder(at("held/disk/out"));
    CHECK(h && bd_held_there(h));
    if (!h) return;
    CHECK(bd_held_mkdirs(h, at("held/disk/out/x/y")) == 0);
    bd_stat_t st;
    CHECK(bd_stat(at("held/disk/out/x/y"), &st) == 0 && st.is_dir);
#ifndef _WIN32
    /* Its disk is gone, and another folder is at its path. */
    CHECK(bd_rename_noreplace(at("held/disk"), at("held/away")) == 0);
    CHECK(!bd_held_there(h));
    CHECK(bd_held_mkdirs(h, at("held/disk/out/z")) == 0 && bd_stat(at("held/disk"), &st) != 0 && bd_stat(at("held/away/out/z"), &st) == 0);
    bd_mkdirs(at("held/disk/out"));
    CHECK(!bd_held_there(h));
#else
    CHECK(bd_rename_noreplace(at("held/disk/out"), at("held/disk/other")) != 0);
    CHECK(bd_held_there(h));
#endif
    bd_release_folder(h);

    put("held/file.txt", "x");
    CHECK(!bd_open_elsewhere(at("held/file.txt")));
#if defined(__linux__) || defined(_WIN32)
    FILE *f = bd_fopen(at("held/file.txt"), "rb");
    CHECK(f && bd_open_elsewhere(at("held/file.txt")));
    if (f) fclose(f);
#endif
    CHECK(!bd_open_elsewhere(at("held/file.txt")));
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-k2-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    test_scan_cut();
    test_outer_root();
    test_left_behind();
    test_held();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\nworking in %s\n", failures, base);
        return 1;
    }
    printf("ok\n");
    return 0;
}
