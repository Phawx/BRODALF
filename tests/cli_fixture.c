/* For the command-line tests: what the command line cannot make itself.
 *   cli_fixture same-name <catalog> <label> <other label>
 *     gives the drive called <other label> the name <label> too, as two
 *     drives could share a name before names had to differ
 *   cli_fixture sql <catalog> <statements> [<passphrase>]
 *     runs SQL in it and saves it (a SELECT only reads); the rows of a query, a line each, their
 *     values separated by tabs (a trigger that makes a step fail, say)
 *   cli_fixture old-file <path>
 *     writes a small file there, last changed two hours ago (as a
 *     half-written copy left by a backup that stopped) */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <string.h>

static int same_name(const char *catalog, const char *label, const char *other)
{
    bd_catalog *cat;
    if (bd_catalog_open(catalog, &cat) != BD_OK) {
        fprintf(stderr, "cannot open %s: %s\n", catalog, bd_open_error());
        return 1;
    }
    sqlite3_stmt *q;
    int ok = sqlite3_prepare_v2(cat->db, "UPDATE media SET label=?1 WHERE label=?2", -1, &q, NULL) == SQLITE_OK;
    if (ok) {
        sqlite3_bind_text(q, 1, label, -1, SQLITE_STATIC);
        sqlite3_bind_text(q, 2, other, -1, SQLITE_STATIC);
        ok = sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(cat->db) == 1;
        sqlite3_finalize(q);
    }
    if (ok && bd_catalog_save(cat) != BD_OK) ok = 0;
    if (!ok) fprintf(stderr, "cannot rename \"%s\": %s\n", other, bd_catalog_error(cat));
    bd_catalog_close(cat);
    return ok ? 0 : 1;
}

static int print_row(void *ctx, int n, char **v, char **names)
{
    (void)ctx;
    (void)names;
    for (int i = 0; i < n; i++) printf("%s%s", i ? "\t" : "", v[i] ? v[i] : "");
    putchar('\n');
    return 0;
}

static int run_sql(const char *catalog, const char *sql, const char *pass)
{
    bd_catalog *cat;
    int reads = strncmp(sql, "SELECT", 6) == 0;
    if ((reads ? bd_catalog_open_read(catalog, pass, 0, &cat) : bd_catalog_open_with(catalog, pass, &cat)) != BD_OK) {
        fprintf(stderr, "cannot open %s: %s\n", catalog, bd_open_error());
        return 1;
    }
    char *err = NULL;
    /* A change of files ends as every one does (facts.c). */
    int own = bd_txn_begin(cat);
    int ok = sqlite3_exec(cat->db, sql, print_row, NULL, &err) == SQLITE_OK;
    if (bd_txn_end(cat, own, ok) != 0) ok = 0;
    if (!ok) fprintf(stderr, "%s\n", err ? err : "failed");
    sqlite3_free(err);
    if (!reads) bd_catalog_mark_changed(cat);
    if (ok && bd_catalog_save(cat) != BD_OK) {
        fprintf(stderr, "cannot save it: %s\n", bd_catalog_error(cat));
        ok = 0;
    }
    bd_catalog_close(cat);
    return ok ? 0 : 1;
}

static int old_file(const char *path)
{
    FILE *f = bd_fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    fputs("half a copy", f);
    int ok = bd_set_mtime(f, (bd_now_ms() - 2 * 3600 * 1000) * 1000000) == 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok) fprintf(stderr, "cannot date %s\n", path);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 5 && strcmp(argv[1], "same-name") == 0) return same_name(argv[2], argv[3], argv[4]);
    if (argc == 3 && strcmp(argv[1], "old-file") == 0) return old_file(argv[2]);
    if ((argc == 4 || argc == 5) && strcmp(argv[1], "sql") == 0) return run_sql(argv[2], argv[3], argc == 5 ? argv[4] : NULL);
    fprintf(stderr, "usage: cli_fixture same-name <catalog> <label> <other label>\n"
                    "       cli_fixture old-file <path>\n"
                    "       cli_fixture sql <catalog> <statements> [<passphrase>]\n");
    return 1;
}
