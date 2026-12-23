/* For the tests in Python: SQL in a database file.
 *   dbsql <file.brodalf> <sql> [<passphrase>]
 * Rows are printed one a line, their columns with a tab between them. */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <string.h>

static int row(void *ctx, int n, char **v, char **names)
{
    (void)ctx;
    (void)names;
    for (int i = 0; i < n; i++) printf("%s%s", i ? "\t" : "", v[i] ? v[i] : "");
    putchar('\n');
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    bd_catalog *cat;
    const char *pass = argc > 3 ? argv[3] : NULL;
    int reads = strncmp(argv[2], "SELECT", 6) == 0;
    bd_status s = reads  ? bd_catalog_open_read(argv[1], pass, 0, &cat)
                  : pass ? bd_catalog_open_with(argv[1], pass, &cat)
                         : bd_catalog_open(argv[1], &cat);
    if (s != BD_OK) {
        fprintf(stderr, "%s\n", bd_open_error());
        return 1;
    }
    char *err = NULL;
    int rc = sqlite3_exec(cat->db, argv[2], row, NULL, &err);
    if (rc != SQLITE_OK) fprintf(stderr, "%s\n", err ? err : "?");
    sqlite3_free(err);
    bd_catalog_close(cat);
    return rc != SQLITE_OK;
}
