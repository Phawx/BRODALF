/* The second fix round after 0.26.0, group i, what the engine tells the
 * window app: a deleted file whose only good copies are on a drive marked
 * lost or broken names that drive, plugged in or not (i4). */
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

typedef struct { const char *want; char drives[200], older[200], lost[200]; int n; } gone;

static int gone_cb(void *ctx, const bd_deleted_info *d)
{
    gone *g = ctx;
    if (strcmp(d->rel_path, g->want) != 0) return 0;
    g->n++;
    snprintf(g->drives, sizeof(g->drives), "%s", d->drives);
    snprintf(g->older, sizeof(g->older), "%s", d->older_drives);
    snprintf(g->lost, sizeof(g->lost), "%s", d->lost_drives);
    return 0;
}

static gone look(bd_catalog *cat, const char *rel)
{
    gone g;
    memset(&g, 0, sizeof(g));
    g.want = rel;
    REQUIRE_OK(bd_list_deleted(cat, 0, 0, gone_cb, &g, NULL), cat);
    CHECK(g.n == 1);
    return g;
}

int main(void)
{
    bd_catalog *cat;
    int64_t src, a, b;
    bd_scan_stats sc;
    bd_backup_stats bs;
    const char *names[] = {"onb.txt", "both.txt", "never.txt"};
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-fixes-026i-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    write_file(at("Src/keep.txt"), "keep");
    write_file(at("Src/both.txt"), "both");
    bd_mkdirs(at("A"));
    bd_mkdirs(at("B"));
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    REQUIRE_OK(bd_scan(cat, &sc, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("A"), "A", 0, &a), cat);
    REQUIRE_OK(bd_media_init(cat, at("B"), "B, blue", 0, &b), cat);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    write_file(at("Src/onb.txt"), "only on B");
    REQUIRE_OK(bd_scan(cat, &sc, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, b, 0, &bs, quiet, NULL), cat);
    write_file(at("Src/never.txt"), "on no drive");
    REQUIRE_OK(bd_scan(cat, &sc, quiet, NULL), cat);
    for (int i = 0; i < 3; i++) {
        char p[64];
        snprintf(p, sizeof(p), "Src/%s", names[i]);
        CHECK(remove(at(p)) == 0);
    }
    REQUIRE_OK(bd_scan(cat, &sc, quiet, NULL), cat);
    gone g = look(cat, "onb.txt");
    CHECK(strcmp(g.drives, "B, blue") == 0 && !g.lost[0]);

    /* Marked lost while it is plugged in, as the window app finds it. */
    REQUIRE_OK(bd_media_mark_lost(cat, b, "lost"), cat);
    g = look(cat, "onb.txt");
    CHECK(!g.drives[0] && !g.older[0] && strcmp(g.lost, "B, blue") == 0);
    g = look(cat, "both.txt"); /* another drive has it: that one is named */
    CHECK(strcmp(g.drives, "A") == 0 && !g.lost[0]);
    g = look(cat, "never.txt");
    CHECK(!g.drives[0] && !g.lost[0]);
    /* Found again, nothing is lost. */
    REQUIRE_OK(bd_media_found(cat, b), cat);
    g = look(cat, "onb.txt");
    CHECK(strcmp(g.drives, "B, blue") == 0 && !g.lost[0]);
    bd_catalog_close(cat);
    if (!failures) puts("all passed");
    return failures != 0;
}
