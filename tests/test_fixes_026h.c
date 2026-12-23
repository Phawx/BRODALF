/* Helper h of the second fix round for the 0.26.0 critique: temp.drive_now,
 * which the counts of copies go by (h4), is right after every change to a
 * drive, and working out what is at risk, the full copies and the drives'
 * totals takes no more than a few steps of the database for each file. */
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

#define FILES 4000

static char base[1024];

static char *at(const char *rel)
{
    static char buf[8][2048];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

/* Each folder a disk of its own: its last letter in the serial number. */
static int disks(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    snprintf(hw->model, sizeof(hw->model), "Disk");
    snprintf(hw->serial, sizeof(hw->serial), "SERIAL-%c", root[strlen(root) - 1]);
    hw->disk_bytes = 1000000000;
    snprintf(hw->disk_now, sizeof(hw->disk_now), "%c", root[strlen(root) - 1]);
    hw->temperature_c = -1;
    hw->power_on_hours = hw->power_cycles = -1;
    hw->reallocated_sectors = hw->pending_sectors = hw->uncorrectable_sectors = -1;
    hw->percent_used = -1;
    return 0;
}

static int64_t one(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) {
        fprintf(stderr, "%s: %s\n", sql, sqlite3_errmsg(cat->db));
        exit(1);
    }
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* Drives whose row of temp.drive_now is not what their tables say now. */
static int64_t stale_rows(bd_catalog *cat)
{
    return one(cat, "SELECT (SELECT COUNT(*) FROM media)<>(SELECT COUNT(*) FROM temp.drive_now)") +
           one(cat, "SELECT COUNT(*) FROM media m JOIN temp.drive_now d ON d.media_id=m.id WHERE d.disk IS NOT " BD_SQL_DISK_READ("m.id")
                    " OR d.off<>(m.retired_ms IS NOT NULL OR m.secondary<>0 OR EXISTS(SELECT 1 FROM temp.uncounted u WHERE u.media_id=m.id))"
                    " OR d.gone<>(m.retired_ms IS NOT NULL OR EXISTS(SELECT 1 FROM media_suspect s WHERE s.media_id=m.id AND s.why=4))");
}

static int64_t g_steps;
static int step_cb(void *ctx) { (void)ctx; g_steps++; return 0; }
static int media_cb(void *ctx, const bd_media_info *m) { *(int64_t *)ctx += m->copies; return 0; }
static int help_cb(void *ctx, const bd_risk_help *h) { *(int64_t *)ctx += h->files; return 0; }

/* The database's steps for each file, in the call. */
#define STEPS(call) (g_steps = 0, sqlite3_progress_handler(cat->db, 100, step_cb, NULL), (call), \
                     sqlite3_progress_handler(cat->db, 0, NULL, NULL), g_steps * 100 / FILES)

static void fill(bd_catalog *cat)
{
    char sql[1400];
    snprintf(sql, sizeof(sql),
             "BEGIN;"
             "INSERT OR IGNORE INTO jobs(id, kind, started_ms, finished_ms, status) VALUES(1, 'scan', 1, 1, 'done');"
             "INSERT INTO sources(id, path, name, added_ms, last_scan_ms) VALUES(1, '%s', 'R', 1, 1);"
             "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<%d)"
             " INSERT INTO nodes(id, source_id, parent_id, rel_path, name, is_dir, size, mtime_ns, last_seen_ms, deleted, since)"
             " SELECT i, 1, NULL, 'f'||i, 'f'||i, 0, 10, 1, 1, 0, 1 FROM n;"
             "INSERT INTO versions(id, node_id, version_no, hash, size, mtime_ns, first_seen_ms, first_job) SELECT id, id, 1, 'h'||id, 10, 1, 1, 1 FROM nodes;"
             "UPDATE nodes SET current_version_id=id;",
             at("R"), FILES);
    bd_edit_begin(cat); /* files change only in a job */
    if (bd_exec(cat, sql) != 0 ||
        bd_exec(cat, "INSERT INTO copies(version_id, media_id, path_on_media, stored_size, stored_mtime_ns, written_ms, job)"
                     " SELECT v.id, m.id, 'R/f'||v.id, 10, 1, 1, 1 FROM versions v JOIN media m ON m.label IN ('A','B') AND (m.label='A' OR v.id%2=0);"
                     "COMMIT") != 0) {
        fprintf(stderr, "cannot fill the database: %s\n", sqlite3_errmsg(cat->db));
        exit(1);
    }
    bd_edit_end(cat);
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-fixes-026h-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_test_hw_read = disks;
    static const char *const folders[] = {"R", "A", "B", "C"};
    for (int i = 0; i < 4; i++) bd_mkdirs(at(folders[i]));
    bd_catalog *cat = NULL;
    REQUIRE_OK(bd_catalog_create(at("t.brodalf"), &cat), cat);
    int64_t a = 0, b = 0, c = 0;
    REQUIRE_OK(bd_media_init(cat, at("A"), "A", BD_MEDIA_COPY_LATER, &a), cat);
    REQUIRE_OK(bd_media_init(cat, at("B"), "B", BD_MEDIA_COPY_LATER, &b), cat);
    REQUIRE_OK(bd_media_init(cat, at("C"), "C", BD_MEDIA_COPY_LATER, &c), cat);
    CHECK(stale_rows(cat) == 0);
    fill(cat);

    int64_t files = 0;
    bd_risk_stats st;
    bd_set_progress sets[4];
    int n = 0;
    int64_t risk = STEPS(bd_list_at_risk(cat, 0, NULL, NULL, &st));
    int64_t full = STEPS(bd_backup_sets(cat, sets, 4, &n));
    int64_t drives = STEPS(bd_list_media(cat, media_cb, &files));
    CHECK(st.files_total == FILES && st.files_at_risk == FILES / 2 && sets[0].files_done == FILES && sets[1].files_done == FILES / 2);
    CHECK(files == FILES + FILES / 2);
    int64_t helped = 0;
    int64_t help = STEPS(bd_list_risk_help(cat, help_cb, &helped));
    CHECK(helped == FILES); /* B and C, the files on A alone */
    printf("steps for each file: at risk %lld, full copies %lld, drives %lld, what helps %lld\n", (long long)risk, (long long)full,
           (long long)drives, (long long)help);
    /* Before: 838, 462, 84 and 2994. */
    CHECK(risk <= 300);
    CHECK(full <= 430);
    CHECK(drives <= 40);
    CHECK(help <= 1000);

    /* Each change to a drive, and to its disk, is in temp.drive_now. */
    REQUIRE_OK(bd_media_mark_lost(cat, b, "lost"), cat);
    CHECK(stale_rows(cat) == 0);
    CHECK(bd_list_at_risk(cat, 0, NULL, NULL, &st) == BD_OK && st.files_at_risk == FILES);
    REQUIRE_OK(bd_media_found(cat, b), cat);
    CHECK(stale_rows(cat) == 0);
    CHECK(bd_list_at_risk(cat, 0, NULL, NULL, &st) == BD_OK && st.files_at_risk == FILES / 2);
    /* INSERT OR IGNORE fires the trigger with its own OR IGNORE. */
    CHECK(bd_exec(cat, "DELETE FROM media_hardware WHERE media_id=2") == 0 && stale_rows(cat) == 0);
    CHECK(bd_exec(cat, "INSERT OR IGNORE INTO media_hardware(media_id, read_ms, disk_tag) VALUES(2, 1, 'p:x')") == 0 && stale_rows(cat) == 0);
    CHECK(bd_exec(cat, "UPDATE media_hardware SET disk_tag='p:y' WHERE media_id=2") == 0 && stale_rows(cat) == 0);
    /* B on A's disk: one copy, not two. */
    CHECK(bd_exec(cat, "INSERT OR REPLACE INTO media_hardware(media_id, read_ms, model, serial, disk_bytes)"
                       " SELECT 2, 1, model, serial, disk_bytes FROM media_hardware WHERE media_id=1") == 0 &&
          stale_rows(cat) == 0);
    CHECK(bd_list_at_risk(cat, 0, NULL, NULL, &st) == BD_OK && st.files_at_risk == FILES);
    bd_catalog_close(cat);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
