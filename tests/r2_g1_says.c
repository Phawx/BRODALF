/* What the window is told before it says that files can be restored, or that
 * they are encrypted: which of a backup root's files any drive can give
 * back, and which drives still hold plain copies of what was set to be
 * encrypted later. */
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

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

/* The test folders all sit on one disk: every drive is a disk of its own. */
static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

typedef struct { int n; char names[200]; int64_t copies, older, ids[4]; } plain;

static int plain_cb(void *ctx, const bd_plain_on *on)
{
    plain *p = ctx;
    size_t len = strlen(p->names);
    snprintf(p->names + len, sizeof(p->names) - len, "%s%s", p->n ? "," : "", on->label);
    if (p->n < 4) p->ids[p->n] = on->media_id;
    p->n++;
    p->copies += on->copies;
    p->older += on->older;
    return 0;
}

static plain plain_in(bd_catalog *cat, int64_t src, const char *rel, int is_dir)
{
    plain p;
    memset(&p, 0, sizeof(p));
    REQUIRE_OK(bd_encrypt_plain_media_in(cat, src, rel, is_dir, plain_cb, &p), cat);
    return p;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-g1-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    write_file(at("Src/dir/a.txt"), "alpha");
    write_file(at("Src/dir/b.txt"), "bravo");
    write_file(at("Src/dir2/c.txt"), "charlie");
    write_file(at("Src/top.txt"), "top");
    bd_mkdirs(at("d1"));
    bd_mkdirs(at("d2"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    int64_t src, d1, d2, files = 0, held = 0;
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    bd_scan_stats ss;
    bd_backup_stats bs;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);

    /* Never backed up: nothing can be restored, whatever is offered. */
    REQUIRE_OK(bd_source_restorable(cat, src, &files, &held), cat);
    CHECK(files == 4 && held == 0);
    REQUIRE_OK(bd_media_init(cat, at("d1"), "One", 0, &d1), cat);
    REQUIRE_OK(bd_media_init(cat, at("d2"), "Two", 0, &d2), cat);
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, d2, 0, &bs, quiet, NULL), cat);
    write_file(at("Src/new.txt"), "new");
    write_file(at("Src/dir/a.txt"), "alpha, longer");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    /* The changed file comes back as its older version, the new one not. */
    REQUIRE_OK(bd_source_restorable(cat, src, &files, &held), cat);
    CHECK(files == 5 && held == 4);

    /* Encrypted from now on: what was copied before stays readable. */
    CHECK(plain_in(cat, src, "dir", 1).n == 0); /* not set to be encrypted */
    REQUIRE_OK(bd_catalog_set_passphrase(cat, "four unrelated words"), cat);
    REQUIRE_OK(bd_encrypt_path_set(cat, src, "dir", 1), cat);
    plain p = plain_in(cat, src, "dir", 1);
    CHECK(p.n == 2 && !strcmp(p.names, "One,Two") && p.copies == 4 && p.older == 2 && p.ids[0] == d1 && p.ids[1] == d2);
    p = plain_in(cat, src, "dir/b.txt", 0);
    CHECK(p.n == 2 && p.copies == 2 && p.older == 0);
    p = plain_in(cat, src, "", 1); /* the root holds it, and what is not encrypted is not counted */
    CHECK(p.n == 2 && p.copies == 4);
    CHECK(plain_in(cat, src, "dir2", 1).n == 0);
    CHECK(plain_in(cat, src, "top.txt", 0).n == 0);

    /* The changed file goes to One encrypted: its old plain copy stays. */
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    p = plain_in(cat, src, "dir/a.txt", 0);
    CHECK(p.n == 2 && p.copies == 2 && p.older == 2);

    /* Copies on a drive marked lost are none to restore from. */
    REQUIRE_OK(bd_media_mark_lost(cat, d1, "lost"), cat);
    REQUIRE_OK(bd_media_mark_lost(cat, d2, "lost"), cat);
    REQUIRE_OK(bd_source_restorable(cat, src, &files, &held), cat);
    CHECK(files == 5 && held == 0);
    bd_catalog_close(cat);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all checks passed");
    return 0;
}
