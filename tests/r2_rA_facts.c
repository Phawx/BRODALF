/* One answer to "are my files safe": what each file's kind says (facts.c)
 * must be what its rows say, after any change, in any order; a change that
 * is not settled is refused; and the audit finds a wrong one. */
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
    static char buf[8][4096];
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

static char said[65536];

static void keep(void *ctx, const char *msg)
{
    (void)ctx;
    size_t n = strlen(said);
    snprintf(said + n, sizeof(said) - n, "%s\n", msg);
}

static int64_t rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}


static bd_catalog *cat;

/* 0 when every view goes by what is so. */
static int audit(const char *after, int step)
{
    char differs[512] = "";
    if (!bd_audit(cat, differs, sizeof(differs))) return 0;
    fprintf(stderr, "step %d, after %s: %s\n", step, after, differs);
    failures++;
    return 1;
}

static uint32_t seed = 20261223;

static int pick(int n)
{
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 8) % (uint32_t)n);
}

static char *file_at(int i)
{
    char rel[64];
    snprintf(rel, sizeof(rel), "Src/d%d/f%02d.txt", i % 4, i);
    return at(rel);
}

static void scan(void)
{
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
}

static int64_t node(int i)
{
    char sql[160];
    snprintf(sql, sizeof(sql), "SELECT id FROM nodes WHERE rel_path='d%d/f%02d.txt'", i % 4, i);
    return rows(cat, sql);
}

/* Counted the slow way: files with no copy of their contents now on a drive in use. */
static int64_t no_copy(void)
{
    return rows(cat, "SELECT COUNT(*) FROM nodes n WHERE n.is_dir=0 AND n.deleted=0 AND NOT EXISTS(SELECT 1 FROM copies c"
                     " JOIN media m ON m.id=c.media_id WHERE c.version_id=n.current_version_id AND c.state='ok' AND m.retired_ms IS NULL)");
}

static void any_order(void)
{
    int64_t src, red, blue;
    bd_backup_stats bs;
    for (int i = 0; i < 40; i++) {
        char text[64];
        snprintf(text, sizeof(text), "file %d", i % 30); /* some the same */
        write_file(file_at(i), text);
    }
    bd_mkdirs(at("red"));
    bd_mkdirs(at("blue"));
    REQUIRE_OK(bd_catalog_create(at("any.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    bd_option_set(cat, "reserve_mb", 0);
    REQUIRE_OK(bd_media_init(cat, at("red"), "Red", 0, &red), cat);
    REQUIRE_OK(bd_media_init(cat, at("blue"), "Blue", 0, &blue), cat);
    scan();
    audit("the first scan", 0);
    for (int step = 1; step <= 160 && failures < 5; step++) {
        const char *what = "nothing";
        int i = pick(40), many = pick(6) == 0 ? 12 : 2;
        char text[64];
        switch (pick(15)) {
        case 0: case 1: case 2:
            what = "edits";
            for (int k = 0; k < many; k++) {
                snprintf(text, sizeof(text), "edit %d", pick(200));
                write_file(file_at((i + k * 7) % 40), text);
            }
            scan();
            break;
        case 3:
            what = "deletions";
            for (int k = 0; k < many; k++) remove(file_at((i + k * 7) % 40));
            scan();
            break;
        case 4: case 5:
            what = "a backup to Red";
            bd_backup(cat, red, 0, &bs, keep, NULL);
            break;
        case 6: case 7:
            what = "a backup to Blue";
            bd_backup(cat, blue, 0, &bs, keep, NULL);
            break;
        case 8:
            what = "Red lost, or found";
            if (rows(cat, "SELECT retired_ms IS NULL FROM media WHERE label='Red'") == 1) bd_media_mark_lost(cat, red, "lost");
            else bd_media_found(cat, red);
            break;
        case 9:
            what = "Blue unplugged, or plugged in";
            if (rows(cat, "SELECT COUNT(*) FROM temp.connected k JOIN media m ON m.id=k.media_id AND m.label='Blue'") == 1) bd_media_disconnect(cat, blue);
            else bd_media_connect(cat, at("blue"), NULL, keep, NULL);
            break;
        case 10:
            what = "deletions seen or forgotten";
            if (pick(2)) bd_deleted_ack(cat, 0);
            else bd_deleted_forget(cat, node(i), NULL);
            break;
        case 11:
            what = "a mass change held, or accepted";
            if (pick(2)) bd_mass_change_hold(cat);
            else bd_mass_change_accept(cat);
            break;
        case 12:
            what = "a star, a goal";
            snprintf(text, sizeof(text), "d%d", pick(4));
            bd_star_set(cat, src, text, pick(2));
            bd_target goal;
            bd_target_get(cat, &goal);
            goal.copies = 1 + pick(3);
            bd_target_set(cat, &goal);
            break;
        case 13:
            what = "a copy gone from Red";
            {
                sqlite3_stmt *q;
                char path[512] = "";
                if (sqlite3_prepare_v2(cat->db, "SELECT path_on_media FROM copies WHERE media_id=?1 AND state='ok' AND id%7=?2", -1, &q, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(q, 1, red);
                    sqlite3_bind_int(q, 2, pick(7));
                    if (sqlite3_step(q) == SQLITE_ROW) snprintf(path, sizeof(path), "red/BRODALF/%s/%s", cat->uuid, (const char *)sqlite3_column_text(q, 0));
                    sqlite3_finalize(q);
                }
                if (path[0]) remove(at(path));
                bd_media_connect(cat, at("red"), NULL, keep, NULL);
            }
            break;
        default:
            what = "a renamed folder";
            rename(at("Src/d1"), at("Src/was d1"));
            scan();
            audit(what, step);
            rename(at("Src/was d1"), at("Src/d1"));
            scan();
            break;
        }
        if (audit(what, step)) continue;
        /* Every way to ask gives the same. */
        bd_safety s;
        bd_risk_stats r;
        REQUIRE_OK(bd_safety_get(cat, 0, &s), cat);
        REQUIRE_OK(bd_list_at_risk(cat, 0, NULL, NULL, &r), cat);
        CHECK(s.risk.files_at_risk == r.files_at_risk && s.risk.files_total == r.files_total);
        CHECK(s.risk.files_total == rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0"));
        CHECK(s.risk.files_no_copy >= no_copy());
        CHECK(s.safe + s.risk.files_at_risk == s.risk.files_total);
        if (step == 80) {
            /* From here on the database is kept encrypted, in memory: its
             * triggers and the table of kinds must still work. */
            REQUIRE_OK(bd_catalog_set_passphrase(cat, "a long passphrase"), cat);
            REQUIRE_OK(bd_catalog_set_file_encrypted(cat, 1), cat);
            audit("the switch to an encrypted database", step);
        }
    }
    CHECK(rows(cat, "SELECT COUNT(*) FROM copies") > 40);
    printf("%lld kinds of %lld files\n", (long long)rows(cat, "SELECT COUNT(*) FROM kinds"), (long long)rows(cat, "SELECT SUM(files) FROM kinds"));
    REQUIRE_OK(bd_catalog_save(cat), cat);
}

/* A change that did not go through bd_commit is not saved; a step that is
 * taken back leaves nothing to settle. */
static void refused(void)
{
    int64_t id = rows(cat, "SELECT MIN(id) FROM nodes WHERE is_dir=0 AND deleted=0");
    char sql[200];
    /* Outside a job no file changes (history.c). */
    snprintf(sql, sizeof(sql), "UPDATE nodes SET deleted=1 WHERE id=%lld", (long long)id);
    CHECK(bd_exec(cat, sql) != 0);
    bd_edit_begin(cat);
    snprintf(sql, sizeof(sql), "UPDATE nodes SET deleted=1 WHERE id=%lld", (long long)id);
    CHECK(sqlite3_exec(cat->db, sql, NULL, NULL, NULL) != SQLITE_OK); /* on its own: SQLite commits it */
    CHECK(sqlite3_exec(cat->db, "BEGIN", NULL, NULL, NULL) == SQLITE_OK && sqlite3_exec(cat->db, sql, NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_exec(cat->db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK);
    if (!sqlite3_get_autocommit(cat->db)) sqlite3_exec(cat->db, "ROLLBACK", NULL, NULL, NULL);
    CHECK(rows(cat, "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=1") == rows(cat, "SELECT SUM(files) FROM kinds WHERE situation&1"));
    audit("a change taken back", 0);
    CHECK(bd_exec(cat, sql) == 0); /* the way it is done */
    audit("a change of one statement", 0);
    CHECK(bd_exec(cat, "BEGIN") == 0 && bd_exec(cat, "UPDATE nodes SET deleted=0 WHERE is_dir=0") == 0 && bd_exec(cat, "ROLLBACK") == 0);
    audit("a transaction taken back", 0);
    CHECK(bd_exec(cat, "SAVEPOINT one") == 0 && bd_exec(cat, "UPDATE nodes SET deleted=1 WHERE is_dir=0") == 0 &&
          bd_exec(cat, "ROLLBACK TO one") == 0 && bd_exec(cat, "RELEASE one") == 0);
    audit("a savepoint taken back", 0);
    bd_edit_end(cat);
}

/* A kind that is not the file's is found, whatever made it so. */
static void found(void)
{
    char differs[512];
    CHECK(rows(cat, "SELECT COUNT(DISTINCT kind) FROM nodes WHERE is_dir=0") > 1);
    CHECK(bd_exec(cat, "BEGIN") == 0);
    CHECK(sqlite3_exec(cat->db, "UPDATE nodes SET kind=(SELECT MAX(kind) FROM nodes) WHERE id=(SELECT id FROM nodes WHERE is_dir=0 AND"
                                " kind<(SELECT MAX(kind) FROM nodes) LIMIT 1)", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(bd_audit(cat, differs, sizeof(differs)) != 0);
    CHECK(bd_exec(cat, "ROLLBACK") == 0);
    audit("the wrong kind taken back", 0);
}

/* A number as argument: another order. */
int main(int argc, char **argv)
{
    char id[37], tmp[800];
#ifdef _WIN32
    _putenv("BRODALF_AUDIT=0"); /* refused() makes the mistake the audit stops at */
#else
    setenv("BRODALF_AUDIT", "0", 1);
#endif
    if (argc > 1) seed = (uint32_t)strtoul(argv[1], NULL, 10);
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-facts-%s", tmp, id);
    for (char *p = base; *p; p++)
        if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    any_order();
    refused();
    found();
    bd_catalog_close(cat);
    if (failures) printf("%d failed (%s)\n", failures, base);
    else printf("ok\n");
    return failures ? 1 : 0;
}
