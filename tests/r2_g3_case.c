/* A folder renamed only in letter case, where names ignore it: every name
 * under it follows, those of deleted files too, so that one path finds all
 * of them in lists and restores. */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static char base[1024];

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

static void put(const char *rel, const char *text)
{
    FILE *f = fopen(at(rel), "wb");
    if (!f || fputs(text, f) < 0 || fclose(f) != 0) {
        fprintf(stderr, "cannot write %s\n", rel);
        exit(1);
    }
}

static int there(const char *rel)
{
    FILE *f = fopen(at(rel), "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int64_t rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

int main(void)
{
    char id[37], tmp[512];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/r2-g3-case-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_test_fold_case = 1;
    bd_mkdirs(at("Src/Exports/2024"));
    bd_mkdirs(at("drive"));
    put("Src/Exports/kept.txt", "kept");
    put("Src/Exports/gone.txt", "gone");
    put("Src/Exports/2024/old.txt", "old");
    put("Src/Exports2.txt", "not in it");

    bd_catalog *cat;
    int64_t src, drive;
    bd_scan_stats ss;
    bd_backup_stats bs;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("drive"), "Case", 0, &drive), cat);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    remove(at("Src/Exports/gone.txt"));
    remove(at("Src/Exports/2024/old.txt"));
    bd_rmdir_empty(at("Src/Exports/2024"));
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_deleted == 2);

    CHECK(rename(at("Src/Exports"), at("Src/eXPORTS")) == 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_new == 0 && ss.files_changed == 0 && ss.files_deleted == 0);
    CHECK(rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='Exports' OR rel_path LIKE 'Exports/%' AND substr(rel_path,1,1)='E'") == 0);
    CHECK(rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path IN ('eXPORTS','eXPORTS/kept.txt','eXPORTS/gone.txt','eXPORTS/2024',"
                    "'eXPORTS/2024/old.txt','Exports2.txt')") == 6);
    char *key = bd_path_key("eXPORTS/gone.txt"), sql[300];
    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM nodes WHERE rel_path='eXPORTS/gone.txt' AND deleted=1 AND rel_fold='%s'", key ? key : "?");
    CHECK(rows(cat, sql) == 1);
    free(key);

    bd_restore_opts ro;
    bd_restore_stats rs;
    memset(&ro, 0, sizeof(ro));
    ro.deleted_only = 1;
    REQUIRE_OK(bd_restore_ex(cat, src, "eXPORTS", at("out"), &ro, &rs, quiet, NULL), cat);
    CHECK(rs.files_restored == 2);
    CHECK(there("out/eXPORTS/gone.txt") && there("out/eXPORTS/2024/old.txt"));

    /* And back, with a file in it made again. */
    CHECK(rename(at("Src/eXPORTS"), at("Src/Exports")) == 0);
    put("Src/Exports/gone.txt", "gone");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='Exports/gone.txt' AND deleted=0") == 1);
    CHECK(rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='Exports/2024/old.txt' AND deleted=1") == 1);
    CHECK(rows(cat, "SELECT COUNT(*) FROM nodes") == 6);
    bd_catalog_close(cat);
    remove_tree(base);
    bd_test_fold_case = 0;
    if (failures) fprintf(stderr, "%d check(s) failed\n", failures);
    else puts("names in a folder renamed only in letter case follow it");
    return failures != 0;
}
