/* The database's saves and its copies on the drives (reviews/flow-critique-0.16.md,
 * part 3): a drive's copy of the database is the file the save just wrote,
 * copied as it is, when that is what it would be. */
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

#define PASS "a passphrase for the tests"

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

/* The whole of a file (free it), its length in *len; NULL if it cannot be read. */
static unsigned char *slurp(const char *path, size_t *len)
{
    *len = 0;
    FILE *f = bd_fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 1 << 16, n = 0, got;
    unsigned char *buf = malloc(cap);
    while (buf && (got = fread(buf + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) {
            unsigned char *more = realloc(buf, cap * 2);
            if (!more) { free(buf); buf = NULL; break; }
            buf = more;
            cap *= 2;
        }
    }
    fclose(f);
    *len = n;
    return buf;
}

/* 1 when the two files hold the same bytes. */
static int same_bytes(const char *a, const char *b)
{
    size_t la, lb;
    unsigned char *x = slurp(a, &la), *y = slurp(b, &lb);
    int same = x && y && la == lb && memcmp(x, y, la) == 0;
    free(x);
    free(y);
    return same;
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

/* <root>/BRODALF/<the catalog's id>/name */
static char *in_folder(bd_catalog *cat, const char *root, const char *name)
{
    static char buf[4][2048];
    static int i = 0;
    i = (i + 1) % 4;
    snprintf(buf[i], sizeof(buf[i]), "%s/BRODALF/%s/%s", root, bd_catalog_uuid(cat), name);
    return buf[i];
}

/* The drive's copy of the database of the open one's revision. */
static char *copy_of_revision(bd_catalog *cat, const char *root)
{
    char name[64];
    snprintf(name, sizeof(name), "catalog-r%08lld.brodalf", (long long)bd_catalog_revision(cat));
    return in_folder(cat, root, name);
}

/* A new database with one backup root of a few files. */
static bd_catalog *new_database(const char *rel, const char *src_rel, int files)
{
    for (int i = 0; i < files; i++) {
        char name[256], text[128];
        snprintf(name, sizeof(name), "%s/f%02d.txt", src_rel, i);
        snprintf(text, sizeof(text), "%s file %d", src_rel, i);
        write_file(at(name), text);
    }
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at(rel), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at(src_rel), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    return cat;
}

/* ---- 1d: the drive's copy is the file just saved -------------------------- */

static void test_copy_as_saved(void)
{
    bd_mkdirs(at("d/A"));
    bd_mkdirs(at("d/B"));
    bd_mkdirs(at("d/E"));
    bd_catalog *cat = new_database("d/db.brodalf", "d-src/Docs", 5);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    int64_t a, b, e;
    REQUIRE_OK(bd_media_init(cat, at("d/A"), "A", 0, &a), cat);
    REQUIRE_OK(bd_media_init(cat, at("d/B"), "B", 0, &b), cat);
    REQUIRE_OK(bd_media_init(cat, at("d/E"), "E", BD_MEDIA_ENCRYPTED, &e), cat);

    /* A plain drive and a plain database: the drive's copy is the very file
     * the save before it wrote on the PC. */
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed && bs.catalog_revision == bd_catalog_revision(cat));
    CHECK(same_bytes(at("d/db.brodalf"), copy_of_revision(cat, at("d/A"))));
    CHECK(bd_catalog_copy_readable(cat, copy_of_revision(cat, at("d/A"))) == BD_OK);

    /* An encrypted drive and a plain database: made from the database,
     * encrypted, as before. */
    write_file(at("d-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, e, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed);
    CHECK(bd_catalog_file_needs_passphrase(copy_of_revision(cat, at("d/E"))));
    CHECK(!bd_catalog_file_needs_passphrase(at("d/db.brodalf")));
    CHECK(bd_catalog_copy_readable(cat, copy_of_revision(cat, at("d/E"))) == BD_OK);

    /* Two drives at once: the first gets the saved file; the second, after
     * the note of the first one's copy was made, a copy made from the
     * database, which holds that note. */
    int64_t two[2] = {a, b};
    bd_backup_stats bs2[2];
    REQUIRE_OK(bd_backup_many(cat, two, 2, 0, bs2, quiet, NULL), cat);
    CHECK(!bs2[0].catalog_copy_failed && !bs2[1].catalog_copy_failed);
    CHECK(same_bytes(at("d/db.brodalf"), copy_of_revision(cat, at("d/A"))));
    CHECK(!same_bytes(at("d/db.brodalf"), copy_of_revision(cat, at("d/B"))));
    CHECK(bd_catalog_copy_readable(cat, copy_of_revision(cat, at("d/B"))) == BD_OK);

    /* An encrypted database: its saved file goes to the plain drive and the
     * encrypted one as it is. */
    REQUIRE_OK(bd_catalog_set_file_encrypted(cat, 1), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    write_file(at("d-src/Docs/newer.txt"), "a newer file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, e, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed);
    CHECK(same_bytes(at("d/db.brodalf"), copy_of_revision(cat, at("d/E"))));
    CHECK(bd_catalog_copy_readable(cat, copy_of_revision(cat, at("d/E"))) == BD_OK);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(same_bytes(at("d/db.brodalf"), copy_of_revision(cat, at("d/A"))));
    CHECK(bd_catalog_file_needs_passphrase(copy_of_revision(cat, at("d/A"))));
    bd_catalog_close(cat);

    /* It opens again, and so does the copy recovered from the drive. */
    REQUIRE_OK(bd_catalog_open_with(at("d/db.brodalf"), PASS, &cat), NULL);
    char copy[2048];
    snprintf(copy, sizeof(copy), "%s", copy_of_revision(cat, at("d/A")));
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_recover(copy, at("d/recovered.brodalf")), NULL);
    REQUIRE_OK(bd_catalog_open_with(at("d/recovered.brodalf"), PASS, &cat), NULL);
    bd_catalog_close(cat);
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-saves-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);

    test_copy_as_saved();

    remove_tree(base);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all catalog save tests passed");
    return 0;
}
