/* The 0.26.0 critique, helper f: the recovery sheet the window app prints in
 * another language has that language's dates and thousands separators too
 * (103). The command line's sheet keeps its own. */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

static char *slurp(const char *path)
{
    FILE *f = bd_fopen(path, "rb");
    if (!f) return NULL;
    char *s = calloc(1, 1 << 20);
    if (s) s[fread(s, 1, (1 << 20) - 1, f)] = 0;
    fclose(f);
    return s;
}

/* As the window does it for German. */
static void german_time(int64_t ms, char *out, size_t cap)
{
    time_t t = (time_t)(ms / 1000);
    strftime(out, cap, "%d.%m.%Y %H:%M", localtime(&t));
}

static void german_count(int64_t n, char *out, size_t cap)
{
    if (n >= 1000) snprintf(out, cap, "%lld.%03lld", (long long)(n / 1000), (long long)(n % 1000));
    else snprintf(out, cap, "%lld", (long long)n);
}

/* How many dates like "2026-12-22 14:05" (iso) or "22.12.2026 14:05". */
static int dates(const char *s, int iso)
{
    int n = 0, a, b, c, h, m, len;
    for (; s && *s; s++) {
        len = 0;
        if (sscanf(s, iso ? "%4d-%2d-%2d %2d:%2d%n" : "%2d.%2d.%4d %2d:%2d%n", &a, &b, &c, &h, &m, &len) == 5 && len == 16) n++;
    }
    return n;
}

static void test_sheet(void)
{
    char name[64];
    for (int i = 0; i < 1203; i++) {
        snprintf(name, sizeof(name), "src/Docs/f%04d.txt", i);
        write_file(at(name), name);
    }
    bd_mkdirs(at("A"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("db.brodalf"), &cat), NULL);
    int64_t src, a;
    REQUIRE_OK(bd_source_add(cat, at("src/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("A"), "A", 0, &a), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);

    bd_set_time_words(german_time);
    bd_set_count_words(german_count);
    REQUIRE_OK(bd_write_recovery_sheet(cat, at("de.html"), NULL), cat);
    bd_set_time_words(NULL);
    bd_set_count_words(NULL);
    REQUIRE_OK(bd_write_recovery_sheet(cat, at("en.html"), NULL), cat);
    char *de = slurp(at("de.html")), *en = slurp(at("en.html"));
    /* When it was printed, the drive's free space and its last backup. */
    CHECK(dates(de, 0) == 3 && dates(de, 1) == 0);
    CHECK(de && strstr(de, ": 1.203 files (") && strstr(de, "<td>1.203</td>") && !strstr(de, "1203"));
    CHECK(dates(en, 1) == 3 && dates(en, 0) == 0);
    CHECK(en && strstr(en, ": 1203 files (") && strstr(en, "<td>1203</td>"));
    free(de);
    free(en);
    bd_catalog_close(cat);
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-fixes-026f-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_sheet();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
