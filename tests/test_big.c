/* A big database, made straight in SQL so no files have to be written:
 * every query that reads the whole database, or every copy on a drive, is
 * timed on it. A query that slows down four times each time the files
 * double (as the list of newest copies did in 0.15.0, about an hour at
 * 100,000 files) shows here as one that takes minutes, not a second.
 *
 * The number of files is the first argument (default 100000). Each check
 * must take no more of the processor's time than the limit below, also on a
 * slow CI runner; on a PC each takes well under a second or two. The clock
 * is shown only: how busy the computer and its disk are says nothing about
 * a query. */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#endif

static int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                                   \
        }                                                                                 \
    } while (0)

#define REQUIRE_OK(expr, cat)                                                             \
    do {                                                                                  \
        bd_status _s = (expr);                                                            \
        if (_s != BD_OK) {                                                                \
            fprintf(stderr, "%s:%d: %s -> %s: %s\n", __FILE__, __LINE__, #expr,            \
                    bd_status_name(_s), (cat) ? bd_catalog_error(cat) : bd_open_error()); \
            exit(1);                                                                      \
        }                                                                                 \
    } while (0)

/* Milliseconds one check may take. The quadratic list took 98 s at 20,000
 * files and about an hour at 100,000; every check here takes under a
 * second on a PC at 100,000. */
#define LIMIT_MS 10000

static char base[1024];

static char *at(const char *rel)
{
    static char buf[4][2048];
    static int i = 0;
    i = (i + 1) % 4;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

/* The processor time this process took, all its threads, in ms. */
static int64_t cpu_ms(void)
{
#ifdef _WIN32
    FILETIME a, b, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) return 0;
    return (int64_t)((((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000);
#else
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (int64_t)(r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1000 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1000;
#endif
}

static int64_t t0, cpu0;

static void start_clock(void)
{
    t0 = bd_now_ms();
    cpu0 = cpu_ms();
}

static void timed(const char *what)
{
    int64_t ms = cpu_ms() - cpu0;
    printf("%-34s %8lld ms, %8lld ms of the clock\n", what, (long long)ms, (long long)(bd_now_ms() - t0));
    fflush(stdout);
    if (ms > LIMIT_MS) {
        fprintf(stderr, "%s took %lld ms of processor time, more than %d ms: something reads the database once per file\n", what, (long long)ms,
                LIMIT_MS);
        failures++;
    }
    start_clock();
}

static void exec_or_die(bd_catalog *cat, const char *sql)
{
    char *err = NULL;
    if ((strcmp(sql, "COMMIT") == 0 ? bd_commit(cat) : sqlite3_exec(cat->db, sql, NULL, NULL, &err)) != 0) {
        fprintf(stderr, "%s\n-> %s\n", sql, err ? err : "?");
        exit(1);
    }
}

static int count_pending(void *ctx, const bd_pending_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_changed(void *ctx, const bd_changed_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_risk(void *ctx, const bd_risk_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_space(void *ctx, const bd_version_space *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_help(void *ctx, const bd_risk_help *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_deleted(void *ctx, const bd_deleted_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_node(void *ctx, const bd_node_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_search(void *ctx, const bd_search_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_media(void *ctx, const bd_media_info *i) { ++*(int64_t *)ctx; return i == NULL; }
static int count_source(void *ctx, const bd_source_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_impact(void *ctx, int64_t media_id, const char *label, int64_t items)
{
    (void)media_id;
    (void)label;
    (void)items;
    ++*(int64_t *)ctx;
    return 0;
}

int main(int argc, char **argv)
{
    bd_test_hw_read = no_disk_known;
    long n = argc > 1 ? atol(argv[1]) : 100000;
    if (n < 1000) n = 1000;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-big-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(at("src/Root"));
    bd_mkdirs(at("blue"));
    bd_mkdirs(at("red"));
    printf("%ld files in a database made in SQL, in %s\n", n, base);

    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("big.brodalf"), &cat), NULL);
    int64_t src, blue, red;
    REQUIRE_OK(bd_source_add(cat, at("src/Root"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("blue"), "Blue", 0, &blue), cat);
    REQUIRE_OK(bd_media_init(cat, at("red"), "Red", 0, &red), cat);

    /* 100 files to a folder. Every tenth file changed once (two versions),
     * every fiftieth went back to its first contents, every hundredth was
     * deleted. Blue holds every version; Red the first version of every
     * other file. */
    char sql[4096];
    t0 = bd_now_ms();
    bd_edit_begin(cat); /* files change only in a job: here all in the scan's, job 1 */
    start_clock();
    exec_or_die(cat, "BEGIN");
    snprintf(sql, sizeof(sql),
             "WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<%ld)"
             " INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,last_seen_ms,since)"
             " SELECT %lld, NULL, printf('d%%05d', i), printf('d%%05d', i), 1, 1, 1 FROM c;",
             (n - 1) / 100, (long long)src);
    exec_or_die(cat, sql);
    snprintf(sql, sizeof(sql),
             "WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<%ld)"
             " INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,size,mtime_ns,deleted,last_seen_ms,since)"
             " SELECT %lld, (SELECT id FROM nodes WHERE source_id=%lld AND rel_path=printf('d%%05d', i/100)),"
             " printf('d%%05d/f%%07d.txt', i/100, i), printf('f%%07d.txt', i), 0, 100, 1000000000, i%%100=99, 1, 1 FROM c;",
             n - 1, (long long)src, (long long)src);
    exec_or_die(cat, sql);
    snprintf(sql, sizeof(sql),
             "INSERT INTO versions(node_id,version_no,hash,size,mtime_ns,first_seen_ms,first_job)"
             " SELECT id, 1, printf('%%064x', id), 100, 1000000000, 1, 1 FROM nodes WHERE source_id=%lld AND is_dir=0;"
             "INSERT INTO versions(node_id,version_no,hash,size,mtime_ns,first_seen_ms,first_job)"
             " SELECT id, 2, printf('%%063xb', id), 120, 2000000000, 2, 1 FROM nodes"
             " WHERE source_id=%lld AND is_dir=0 AND CAST(substr(name, 2, 7) AS INTEGER) %% 10 = 0;"
             "UPDATE nodes SET current_version_id=(SELECT MAX(v.id) FROM versions v WHERE v.node_id=nodes.id)"
             " WHERE source_id=%lld AND is_dir=0;"
             "UPDATE nodes SET current_version_id=(SELECT v.id FROM versions v WHERE v.node_id=nodes.id AND v.version_no=1)"
             " WHERE source_id=%lld AND is_dir=0 AND CAST(substr(name, 2, 7) AS INTEGER) %% 50 = 0;",
             (long long)src, (long long)src, (long long)src, (long long)src);
    exec_or_die(cat, sql);
    snprintf(sql, sizeof(sql),
             "INSERT INTO copies(version_id,media_id,path_on_media,stored_size,stored_mtime_ns,written_ms,state,job)"
             " SELECT v.id, %lld, CASE v.version_no WHEN 1 THEN 'Root/' || n.rel_path"
             " ELSE '.versions/Root/' || substr(n.rel_path, 1, length(n.rel_path)-4) || '.v2.txt' END, v.size, v.mtime_ns, 1, 'ok', 1"
             " FROM versions v JOIN nodes n ON n.id=v.node_id;"
             "INSERT INTO copies(version_id,media_id,path_on_media,stored_size,stored_mtime_ns,written_ms,state,job)"
             " SELECT v.id, %lld, 'Root/' || n.rel_path, v.size, v.mtime_ns, 1, 'ok', 1"
             " FROM versions v JOIN nodes n ON n.id=v.node_id"
             " WHERE v.version_no=1 AND CAST(substr(n.name, 2, 7) AS INTEGER) %% 2 = 0;",
             (long long)blue, (long long)red);
    exec_or_die(cat, sql);
    /* As a scan leaves it: a file has the size of its version now. */
    exec_or_die(cat, "UPDATE nodes SET size=(SELECT v.size FROM versions v WHERE v.id=current_version_id) WHERE current_version_id IS NOT NULL");
    exec_or_die(cat, "COMMIT");
    bd_edit_end(cat);
    bd_catalog_mark_changed(cat);
    timed("make the database in SQL");

    REQUIRE_OK(bd_catalog_save(cat), cat);
    timed("save the database");
    /* Before every database copy to a drive, and on each copy Recover opens. */
    REQUIRE_OK(bd_catalog_check_sound(cat), cat);
    timed("check the database's structure");

    /* The list of newest copies beside the database copy (newest.c). */
    REQUIRE_OK(bd_catalog_copy_to_media(cat, blue), cat);
    timed("database copy and list, Blue");
    REQUIRE_OK(bd_catalog_copy_to_media(cat, red), cat);
    timed("database copy and list, Red");

    bd_media_status ms;
    REQUIRE_OK(bd_media_status_get(cat, blue, &ms), cat);
    timed("drive status, Blue");
    REQUIRE_OK(bd_media_status_get(cat, red, &ms), cat);
    timed("drive status, Red");

    /* The drives table and Settings need every drive with its totals; the
     * window's other places need one drive's name and state, or only how
     * many roots there are. */
    int64_t rows = 0;
    REQUIRE_OK(bd_list_media(cat, count_media, &rows), cat);
    timed("every drive, with totals");
    CHECK(rows == 2);
    rows = 0;
    REQUIRE_OK(bd_list_media_light(cat, count_media, &rows), cat);
    timed("every drive, no totals");
    CHECK(rows == 2);
    rows = 0;
    REQUIRE_OK(bd_media_get(cat, red, 1, count_media, &rows), cat);
    timed("Red alone, with totals");
    rows = 0;
    REQUIRE_OK(bd_media_get(cat, red, 0, count_media, &rows), cat);
    timed("Red alone, no totals");
    CHECK(rows == 1);
    rows = 0;
    REQUIRE_OK(bd_list_sources(cat, count_source, &rows), cat);
    timed("every root, with totals");
    int64_t roots = 0;
    REQUIRE_OK(bd_count_sources(cat, &roots), cat);
    timed("how many roots");
    CHECK(rows == 1 && roots == 1);

    CHECK(bd_media_keep_free(cat, red) > bd_reserve_bytes(cat));
    timed("room kept free on Red");

    bd_backup_preview_info pv;
    REQUIRE_OK(bd_backup_preview(cat, red, 0, &pv), cat);
    timed("what a backup to Red would do");
    CHECK(pv.files_to_copy > 0);

    bd_set_progress sets[3];
    int nsets = 0;
    REQUIRE_OK(bd_backup_sets(cat, sets, 3, &nsets), cat);
    timed("full-copy bars");
    bd_set_drive set_drives[8];
    int nset_drives = 0;
    REQUIRE_OK(bd_backup_set_drives(cat, set_drives, 8, &nset_drives), cat);
    timed("drives of each full copy");

    int64_t count = 0, total = 0;
    REQUIRE_OK(bd_list_pending(cat, red, 0, count_pending, &count, &total), cat);
    timed("files a backup to Red would copy");
    /* The Next backup tab: its 2,000 rows, then counted in all only when
     * the list is cut. */
    count = 0;
    REQUIRE_OK(bd_list_pending(cat, red, 2000, count_pending, &count, NULL), cat);
    timed("2,000 of them, not counted");
    CHECK(count == 2000);
    count = total = 0;
    REQUIRE_OK(bd_list_pending(cat, 0, 2000, count_pending, &count, &total), cat);
    timed("2,000 short of copies, counted");
    count = 0;
    REQUIRE_OK(bd_list_pending(cat, 0, 2000, count_pending, &count, NULL), cat);
    timed("2,000 short of copies, not counted");
    count = 0;
    REQUIRE_OK(bd_list_changed_on_media(cat, 0, count_changed, &count), cat);
    timed("files changed on every drive");

    bd_risk_stats rk;
    count = 0;
    REQUIRE_OK(bd_list_at_risk(cat, 0, count_risk, &count, &rk), cat);
    timed("files short of copies");
    count = 0;
    REQUIRE_OK(bd_list_largest(cat, 100, count_risk, &count), cat);
    timed("largest files");
    count = 0;
    REQUIRE_OK(bd_list_version_space(cat, 100, count_space, &count), cat);
    timed("old versions taking space");
    count = 0;
    REQUIRE_OK(bd_list_risk_help(cat, count_help, &count), cat);
    timed("which drive helps");

    bd_lost_impact li;
    count = 0;
    REQUIRE_OK(bd_media_lost_impact(cat, blue, &li, count_impact, &count), cat);
    timed("what losing Blue would cost");

    count = 0;
    REQUIRE_OK(bd_list_deleted(cat, 0, 0, count_deleted, &count, &total), cat);
    timed("deleted files");
    CHECK(count == n / 100);

    count = 0;
    REQUIRE_OK(bd_list_children(cat, src, 0, count_node, &count), cat);
    timed("the root's folders");
    count = 0;
    REQUIRE_OK(bd_search(cat, "f00012", 1000, count_search, &count), cat);
    timed("search");

    bd_encrypt_stats es;
    REQUIRE_OK(bd_encrypt_stats_get(cat, &es), cat);
    timed("encryption totals");

    REQUIRE_OK(bd_write_recovery_sheet(cat, at("sheet.html"), NULL), cat);
    timed("recovery sheet");

    bd_drive_catalog dc;
    REQUIRE_OK(bd_media_catalog_compare(cat, blue, &dc), cat);
    free(dc.path);
    timed("compare Blue's database copy");

    /* A restore with every drive away: each file waits for a drive, and
     * telling that from a file never backed up looks up its copies, not
     * every copy there is (0.16.0 did: 20 s at 20,000 files, an estimated
     * 8 minutes at 100,000). */
    bd_media_disconnect(cat, blue);
    bd_media_disconnect(cat, red);
    bd_restore_stats rs;
    REQUIRE_OK(bd_restore(cat, src, "", at("restored"), &rs, quiet, NULL), cat);
    timed("restore with every drive away");
    CHECK(rs.files_restored == 0 && rs.files_failed == 0 && rs.files_no_copy == 0);
    CHECK(rs.files_offline == n - n / 100);

    bd_catalog_close(cat);
    remove_tree(base);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("every check on the big database finished in time");
    return 0;
}
