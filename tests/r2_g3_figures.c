/* The figures the window shows after each job, and what need says, on a
 * database of many files and many drives, made in SQL. They must not take
 * files times drives: with twelve drives plugged in they may take little
 * more than with one. Usage: r2_g3_figures [files] [drives]; prints what
 * each step took of the processor's time. With a folder and a state (0 to 3) after them it makes
 * only that database there, and leaves it. */
#include "brodalf.h"
#include "cpu_ms.h"
#include "internal.h"
#include "test_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static char base[1024];
static const char *keep; /* the folder to leave the database in */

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

/* Each folder a disk of its own, by its name. */
static int disk_by_name(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    const char *name = strrchr(root, '/');
    snprintf(hw->model, sizeof(hw->model), "Disk");
    snprintf(hw->serial, sizeof(hw->serial), "SER-%s", name ? name + 1 : root);
    hw->disk_bytes = 1000000000000;
    return 0;
}

static int64_t t0;
static int64_t all_ms;
static int say = 1;

static void timed(const char *what)
{
    int64_t ms = cpu_ms() - t0;
    if (say) printf("  %-40s %8lld ms\n", what, (long long)ms);
    fflush(stdout);
    all_ms += ms;
    t0 = cpu_ms();
}

static void run(bd_catalog *cat, const char *sql)
{
    char *err = NULL;
    if ((strcmp(sql, "COMMIT") == 0 ? bd_commit(cat) : sqlite3_exec(cat->db, sql, NULL, NULL, &err)) != 0) {
        fprintf(stderr, "%s\n-> %s\n", sql, err ? err : "?");
        exit(1);
    }
}

static int count_help(void *ctx, const bd_risk_help *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_held(void *ctx, const bd_risk_held *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_pending(void *ctx, const bd_pending_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_media(void *ctx, const bd_media_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }
static int count_source(void *ctx, const bd_source_info *i) { (void)i; ++*(int64_t *)ctx; return 0; }

/* What read_figures (gui/main.c) and need (cli/main.c) ask for. */
static int64_t figures(bd_catalog *cat, const int64_t *drives, int n)
{
    int64_t count = 0;
    all_ms = 0;
    t0 = cpu_ms();
    REQUIRE_OK(bd_list_media(cat, count_media, &count), cat);
    timed("the drives, with their totals");
    CHECK(count == n);
    bd_backup_preview_info *pv = calloc((size_t)n, sizeof(*pv));
    for (int i = 0; i < n; i++) REQUIRE_OK(bd_backup_preview(cat, drives[i], 0, &pv[i]), cat);
    timed("what a backup to each would do");
    bd_media_status ms;
    for (int i = 0; i < n; i++) REQUIRE_OK(bd_media_status_get(cat, drives[i], &ms), cat);
    timed("the status of each");
    bd_safety s;
    REQUIRE_OK(bd_safety_get(cat, 0, &s), cat);
    timed("files at risk");
    count = 0;
    REQUIRE_OK(bd_list_risk_help(cat, count_help, &count), cat);
    timed("which drive helps");
    REQUIRE_OK(bd_list_risk_held(cat, count_held, &count), cat);
    int64_t away = 0;
    REQUIRE_OK(bd_risk_roots_away(cat, NULL, NULL, &away), cat);
    timed("roots away");
    bd_risk_unhelped_info un;
    REQUIRE_OK(bd_risk_unhelped(cat, &un), cat);
    timed("what no drive can take");
    bd_backup_fit_info fi;
    for (int i = 0; i < n; i++) REQUIRE_OK(bd_backup_fit(cat, drives[i], &pv[i], &fi), cat);
    timed("what fits on each");
    bd_set_progress sets[3];
    int nsets = 0;
    REQUIRE_OK(bd_backup_sets(cat, sets, 3, &nsets), cat);
    timed("the full copies");
    REQUIRE_OK(bd_list_sources(cat, count_source, &count), cat);
    timed("the roots");
    int64_t total = 0;
    REQUIRE_OK(bd_list_pending(cat, drives[0], 2000, count_pending, &count, &total), cat);
    timed("2,000 files of the next backup, counted");
    free(pv);
    return all_ms;
}

/* state: 0 no file on any drive; 1 all on the first; 2 each on one of the
 * drives in turn; 3 every file at its goal of two. */
static int64_t one(long n, int drives, int state)
{
    static const char *const NAMES[] = {"nothing backed up", "all on one drive", "each on one of the drives", "each on two of them"};
    char id[37], tmp[512], sql[4096];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    if (keep) snprintf(base, sizeof(base), "%s", keep);
    else snprintf(base, sizeof(base), "%s/r2-g3-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(at("src/Root"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("many.brodalf"), &cat), NULL);
    int64_t src, *d = calloc((size_t)drives, sizeof(*d));
    REQUIRE_OK(bd_source_add(cat, at("src/Root"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    for (int i = 0; i < drives; i++) {
        char name[32], rel[40];
        snprintf(name, sizeof(name), "Drive %d", i + 1);
        snprintf(rel, sizeof(rel), "drive%d", i + 1);
        bd_mkdirs(at(rel));
        REQUIRE_OK(bd_media_init(cat, at(rel), name, 0, &d[i]), cat);
    }
    run(cat, "BEGIN");
    bd_edit_begin(cat); /* files change only in a job */
    snprintf(sql, sizeof(sql),
             "WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<%ld)"
             " INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,last_seen_ms,since)"
             " SELECT %lld, NULL, printf('d%%05d', i), printf('d%%05d', i), 1, 1, bd_job() FROM c;",
             (n - 1) / 100, (long long)src);
    run(cat, sql);
    snprintf(sql, sizeof(sql),
             "WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<%ld)"
             " INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,size,mtime_ns,last_seen_ms,since)"
             " SELECT %lld, (SELECT id FROM nodes WHERE source_id=%lld AND rel_path=printf('d%%05d', i/100)),"
             " printf('d%%05d/f%%07d.txt', i/100, i), printf('f%%07d.txt', i), 0, 100+(i*7919)%%5000, 1000000000, 1, bd_job() FROM c;",
             n - 1, (long long)src, (long long)src);
    run(cat, sql);
    run(cat, "INSERT INTO versions(node_id,version_no,hash,size,mtime_ns,first_seen_ms,first_job)"
             " SELECT id, 1, printf('%064x', id), size, 1000000000, 1, bd_job() FROM nodes WHERE is_dir=0;"
             "UPDATE nodes SET current_version_id=(SELECT v.id FROM versions v WHERE v.node_id=nodes.id) WHERE is_dir=0");
    for (int k = 0; k < (state == 3 ? 2 : state ? 1 : 0); k++) {
        snprintf(sql, sizeof(sql),
                 "INSERT INTO copies(version_id,media_id,path_on_media,stored_size,stored_mtime_ns,written_ms,state,job)"
                 " SELECT v.id, %lld+(n.id+%d)%%%d, 'Root/' || n.rel_path, v.size, v.mtime_ns, 1, 'ok', bd_job()"
                 " FROM versions v JOIN nodes n ON n.id=v.node_id",
                 (long long)d[0], k, state == 1 ? 1 : drives);
        run(cat, sql);
    }
    run(cat, "COMMIT");
    bd_edit_end(cat);
    bd_catalog_mark_changed(cat);
    if (say) printf("%ld files, %d drives plugged in, %s\n", n, drives, NAMES[state]);
    int64_t ms = figures(cat, d, drives);
    if (say) printf("  all of it: %lld ms\n", (long long)ms);
    if (keep) REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    if (!keep) remove_tree(base);
    free(d);
    return ms;
}

int main(int argc, char **argv)
{
    bd_test_hw_read = disk_by_name;
    long n = argc > 1 ? atol(argv[1]) : 20000;
    int drives = argc > 2 ? atoi(argv[2]) : 12;
    if (argc > 4) {
        keep = argv[3];
        one(n, drives, atoi(argv[4]));
        return 0;
    }
    for (int state = 0; state < 4; state++) {
        int64_t few = one(n, 2, state), many = one(n, drives, state);
        /* Files times drives would be six times as long. */
        if (many > few * 3 + 400) {
            fprintf(stderr, "with %d drives %lld ms, with 2 drives %lld ms\n", drives, (long long)many, (long long)few);
            failures++;
        }
    }
    if (failures) fprintf(stderr, "%d check(s) failed\n", failures);
    else puts("the figures do not grow with files times drives");
    return failures != 0;
}
