/* Scans hold what they find against the catalog in memory: an unchanged file
 * costs no statement, and the catalog comes out the same whatever does the
 * reading, one thread or many, one at a time or in groups. */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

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
    static char buf[8][4096];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void write_n(const char *rel, const char *text, size_t times)
{
    char *path = bd_strdup(at(rel));
    char *slash = strrchr(path, '/');
    *slash = '\0';
    bd_mkdirs(path);
    *slash = '/';
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    for (size_t i = 0; i < times; i++) fputs(text, f);
    fclose(f);
    free(path);
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

static int64_t statements;
static int count_statement(unsigned type, void *ctx, void *p, void *x)
{
    (void)type; (void)ctx; (void)p;
    if (strncmp(x, "--", 2) != 0) statements++; /* not what triggers do */
    return 0;
}

static int64_t count_rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) { fprintf(stderr, "%s\n", sqlite3_errmsg(cat->db)); return -1; }
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* Everything a scan writes of the files, by path. */
static char *dump(bd_catalog *cat)
{
    size_t cap = 1 << 16, n = 0;
    char *out = malloc(cap);
    static const char *const sql[] = {
        "SELECT n.rel_path, n.is_dir, n.name, n.size, n.mtime_ns, n.deleted, n.left_out, n.since, n.btime_ns, n.attrs, n.unread,"
        " n.cloud, n.ctime_ns, n.efs, n.data_size, n.data_bytes, n.rel_fold, p.rel_path, v.version_no, v.hash, k.situation, k.held, k.older"
        " FROM nodes n LEFT JOIN nodes p ON p.id=n.parent_id LEFT JOIN versions v ON v.id=n.current_version_id"
        " LEFT JOIN kinds k ON k.id=n.kind ORDER BY 1, 2",
        "SELECT n.rel_path, v.version_no, v.hash, v.size, v.mtime_ns, v.current_seq FROM versions v JOIN nodes n ON n.id=v.node_id ORDER BY 1, 2",
        "SELECT n.rel_path, p.from_job, p.to_job, p.state, p.version_id IS NULL, p.mtime_ns, p.rel_path FROM past p JOIN nodes n ON n.id=p.node_id"
        " ORDER BY 1, 2, n.is_dir",
        "SELECT situation, held, older, files, bytes, bytes_now FROM kinds ORDER BY 1, 2, 3",
    };
    for (int s = 0; out && s < 4; s++) {
        sqlite3_stmt *q;
        if (sqlite3_prepare_v2(cat->db, sql[s], -1, &q, NULL) != SQLITE_OK) { fprintf(stderr, "%s\n", sqlite3_errmsg(cat->db)); exit(1); }
        while (sqlite3_step(q) == SQLITE_ROW)
            for (int i = 0; i < sqlite3_column_count(q); i++) {
                const char *t = (const char *)sqlite3_column_text(q, i);
                size_t l = t ? strlen(t) : 1;
                if (n + l + 3 > cap) out = realloc(out, cap = (n + l + 3) * 2);
                memcpy(out + n, t ? t : "-", l);
                n += l;
                out[n++] = i + 1 < sqlite3_column_count(q) ? '|' : '\n';
            }
        sqlite3_finalize(q);
    }
    out[n] = '\0';
    return out;
}

static bd_catalog *made(const char *name, const char *root)
{
    bd_catalog *cat;
    int64_t src;
    REQUIRE_OK(bd_catalog_create(at(name), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at(root), &src), cat);
    return cat;
}

static void audit(bd_catalog *cat)
{
    char why[512] = "";
    if (bd_audit(cat, why, sizeof(why)) != 0) {
        fprintf(stderr, "audit: %s\n", why);
        failures++;
    }
}

enum { MANY = 5000 };

static void test_no_statement_a_file(void)
{
    char rel[128], text[64];
    for (int i = 0; i < MANY; i++) {
        snprintf(rel, sizeof(rel), "many/d%02d/s%02d/file %04d.txt", i / 1000, i / 50 % 20, i);
        snprintf(text, sizeof(text), "file %d", i);
        write_n(rel, text, 1);
    }
    bd_catalog *cat = made("many.brodalf", "many");
    bd_scan_stats s;
    sqlite3_trace_v2(cat->db, SQLITE_TRACE_STMT, count_statement, NULL);
    statements = 0;
    REQUIRE_OK(bd_scan(cat, &s, quiet, NULL), cat);
    CHECK(s.files_new == MANY && s.files_seen == MANY && s.errors == 0);
    CHECK(statements < MANY); /* a few hundred, and one for each folder */
    /* (With no change time a file just written is read again.) */
    if (count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE ctime_ns=-1") == 0) {
        int64_t first = statements;
        statements = 0;
        REQUIRE_OK(bd_scan(cat, &s, quiet, NULL), cat);
        CHECK(s.files_seen == MANY && s.files_new == 0 && s.files_changed == 0 && s.bytes_hashed == 0);
        CHECK(statements < 200);
        if (statements >= 200 || first >= MANY) fprintf(stderr, "statements: %lld, then %lld\n", (long long)first, (long long)statements);
        /* One changed file costs what one file costs, not what all do. */
        write_n("many/d02/s03/file 2150.txt", "now other than it was", 1);
        statements = 0;
        REQUIRE_OK(bd_scan(cat, &s, quiet, NULL), cat);
        CHECK(s.files_changed == 1 && s.bytes_hashed == 21);
        CHECK(statements < 250);
    }
    sqlite3_trace_v2(cat->db, 0, NULL, NULL);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0") == MANY);
    audit(cat);
    bd_catalog_close(cat);
}

static void odd_tree(void)
{
    write_n("odd/a.txt", "a", 1);
    write_n("odd/a/a.txt", "a", 1);             /* the same contents */
    write_n("odd/a-/b.txt", "b", 1);            /* "a-" is before "a/" by bytes */
    write_n("odd/a/empty", "", 1);
    write_n("odd/a/empty 2", "", 1);
    write_n("odd/just a group.bin", "0123456789abcdef", 4096);  /* 64 KiB: the last read whole */
    write_n("odd/more than that.bin", "0123456789abcdef", 4097);
    write_n("odd/big.bin", "0123456789abcdef", 200000);
    write_n("odd/\xC3\xA9t\xC3\xA9/n\xC3\xBC.txt", "accents", 1);
    write_n("odd/deep/er/and/deeper/still/x.txt", "x", 1);
    write_n("odd/left.tmp", "never read", 1);
    for (int i = 0; i < 120; i++) {
        char rel[64], text[32];
        snprintf(rel, sizeof(rel), "odd/lot/%03d", (i * 7) % 120);
        snprintf(text, sizeof(text), "%d.", i % 50);
        write_n(rel, text, (size_t)(i % 97) + 1);
    }
}

static void odd_change(void)
{
    bd_remove(at("odd/a.txt"));
    write_n("odd/a.txt/now a folder.txt", "a new one", 1);
    bd_remove(at("odd/a-/b.txt"));
    bd_rmdir_empty(at("odd/a-"));
    write_n("odd/a-", "a folder no more", 1);
    write_n("odd/deep/er/new.txt", "new", 1);
    write_n("odd/a/a.txt", "changed", 1);
    bd_rename_noreplace(at("odd/lot"), at("odd/Lot moved"));
    write_n("odd/Lot moved/001", "and one of it changed", 1);
}

/* One way of scanning: what threads read, and whether the scan saves on its
 * way after every file. */
static const struct { const char *name; int workers; int64_t save; } WAYS[] = {
    {"w0", -1, 0}, {"w1", 1, 0}, {"w3", 3, 0}, {"w16", 16, 0}, {"saved", 3, -1},
};
enum { N_WAYS = sizeof(WAYS) / sizeof(WAYS[0]) };

static void test_all_ways_alike(void)
{
    static bd_catalog *cat[N_WAYS];
    char name[64];
    odd_tree();
    for (int round = 0; round < 3; round++) {
        char *want = NULL;
        bd_scan_stats first;
        if (round == 2) odd_change();
        for (int w = 0; w < N_WAYS; w++) {
            snprintf(name, sizeof(name), "%s.brodalf", WAYS[w].name);
            if (!round) cat[w] = made(name, "odd");
            bd_test_scan_workers = WAYS[w].workers;
            bd_test_scan_save_every_ms = WAYS[w].save;
            bd_scan_stats s;
            REQUIRE_OK(bd_scan(cat[w], &s, quiet, NULL), cat[w]);
            audit(cat[w]);
            char *got = dump(cat[w]);
            if (!w) {
                want = got;
                first = s;
                CHECK(s.errors == 0 && s.files_seen == (round < 2 ? 130 : 131));
                continue;
            }
            if (strcmp(want, got) != 0 || memcmp(&first, &s, sizeof(s)) != 0) {
                size_t i = 0;
                while (want[i] && want[i] == got[i]) i++;
                while (i && want[i - 1] != '\n') i--;
                fprintf(stderr, "round %d, %s, not as %s:\n%.300s\n--- but\n%.300s\n", round, WAYS[w].name, WAYS[0].name, want + i, got + i);
                failures++;
            }
            free(got);
        }
        free(want);
    }
    bd_test_scan_workers = 0;
    bd_test_scan_save_every_ms = 0;
    CHECK(count_rows(cat[0], "SELECT COUNT(*) FROM nodes WHERE rel_path='a.txt' AND is_dir=0 AND deleted=1") == 1);
    CHECK(count_rows(cat[0], "SELECT COUNT(*) FROM nodes WHERE rel_path='a.txt' AND is_dir=1 AND deleted=0") == 1);
    CHECK(count_rows(cat[0], "SELECT COUNT(*) FROM nodes WHERE rel_path='a-' AND is_dir=0 AND deleted=0") == 1);
    CHECK(count_rows(cat[0], "SELECT COUNT(*) FROM nodes WHERE rel_path LIKE 'Lot moved/%' AND EXISTS(SELECT 1 FROM past p WHERE p.node_id=nodes.id AND p.rel_path IS NOT NULL)") > 80);
    for (int w = 0; w < N_WAYS; w++) bd_catalog_close(cat[w]);
}

/* Where names ignore case, a folder and what is in it renamed in case alone
 * keep their rows, though the folder is looked for under the new name. */
static void test_case_alone(void)
{
#ifndef _WIN32
    bd_test_fold_case = 1;
#endif
    write_n("case/Photos/Summer/One.jpg", "1", 1);
    write_n("case/Photos/two.jpg", "2", 1);
    bd_catalog *cat = made("case.brodalf", "case");
    bd_scan_stats s;
    REQUIRE_OK(bd_scan(cat, &s, quiet, NULL), cat);
    int64_t ids = count_rows(cat, "SELECT SUM(id) FROM nodes");
    CHECK(bd_rename_replace(at("case/Photos"), at("case/x")) == 0 && bd_rename_replace(at("case/x"), at("case/PHOTOS")) == 0);
    CHECK(bd_rename_replace(at("case/PHOTOS/Summer/One.jpg"), at("case/PHOTOS/Summer/y")) == 0 &&
          bd_rename_replace(at("case/PHOTOS/Summer/y"), at("case/PHOTOS/Summer/one.jpg")) == 0);
    REQUIRE_OK(bd_scan(cat, &s, quiet, NULL), cat);
    CHECK(s.files_new == 0 && s.files_deleted == 0 && s.files_moved == 0);
    CHECK(count_rows(cat, "SELECT SUM(id) FROM nodes") == ids && count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE deleted=0") == 4);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes n JOIN nodes p ON p.id=n.parent_id WHERE n.rel_path='PHOTOS/Summer/one.jpg'"
                          " AND p.rel_path='PHOTOS/Summer'") == 1);
    audit(cat);
    bd_catalog_close(cat);
    bd_test_fold_case = 0;
}

static bd_catalog *stopping;
static void stop_at_first(void *ctx, const bd_progress *p)
{
    (void)ctx;
    if (p->files_done >= 100) bd_catalog_cancel(stopping);
    stopping->progress_last_ms = 0;
}

/* Stopped part way: what was read is kept, nothing counts as deleted, and
 * the next scan reads the rest. */
static void test_stopped(void)
{
    bd_catalog *cat = made("stopped.brodalf", "many");
    bd_scan_stats s;
    stopping = cat;
    bd_catalog_set_progress(cat, stop_at_first, NULL);
    CHECK(bd_scan(cat, &s, quiet, NULL) == BD_ERR_CANCELLED);
    bd_catalog_set_progress(cat, NULL, NULL);
    int64_t had = count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND current_version_id IS NOT NULL");
    int64_t met = count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0");
    CHECK(met >= 100 && met < MANY && had <= met);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND current_version_id IS NULL AND unread=0") == 0);
    audit(cat);
    REQUIRE_OK(bd_scan(cat, &s, quiet, NULL), cat);
    CHECK(s.files_seen == MANY && s.files_deleted == 0 && s.files_new == MANY - had);
    /* Stopped again, with the catalog knowing them all. */
    bd_catalog_set_progress(cat, stop_at_first, NULL);
    CHECK(bd_scan(cat, &s, quiet, NULL) == BD_ERR_CANCELLED);
    bd_catalog_set_progress(cat, NULL, NULL);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0") == MANY);
    audit(cat);
    bd_catalog_close(cat);
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-r2-sW-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    test_no_statement_a_file();
    test_all_ways_alike();
    test_case_alone();
    test_stopped();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\nworking in %s\n", failures, base);
        return 1;
    }
    remove_tree(base);
    printf("ok\n");
    return 0;
}
