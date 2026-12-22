/* What a scan makes of files that are not as a folder's listing says, or
 * not what they were.
 *  - A file and a folder that have one name after the other each keep their
 *    own row: nothing in the folder drops out when the file is found moved.
 *  - A file another program has open to write is changed, not damaged.
 *  - Where no change time is known, a damaged file put back right with its
 *    old date is found so by an ordinary scan.
 *  - Matching moved files can be stopped, and the next scan does it.
 * On Windows also: a listing gives an open file's own size, and that of a
 * file written through its other name; a locked part of a file is "in use";
 * names with half an emoji are backed up; a volume mounted in a folder is a
 * folder, unless the walk is in it already. */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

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

static void move_file(const char *from, const char *to)
{
    char *dir = bd_strdup(to);
    *strrchr(dir, '/') = '\0';
    bd_mkdirs(dir);
    free(dir);
    CHECK(bd_rename_noreplace(from, to) == 0);
}

typedef struct { char all[8192]; } heard;

static void hear(void *ctx, const char *msg)
{
    heard *h = ctx;
    size_t n = strlen(h->all);
    snprintf(h->all + n, sizeof(h->all) - n, "%s\n", msg);
}

static int64_t num(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) { CHECK(!"prepare"); return -1; }
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}
#define LIVE "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0"
#define ORPHANS "SELECT COUNT(*) FROM nodes c JOIN nodes p ON p.id=c.parent_id WHERE p.is_dir=0"

static bd_catalog *begin(const char *name, int64_t *src)
{
    bd_catalog *cat;
    char rel[200];
    printf("%s\n", name);
    fflush(stdout);
    snprintf(rel, sizeof(rel), "%s/s", name);
    bd_mkdirs(at(rel));
    char *root = bd_strdup(at(rel));
    snprintf(rel, sizeof(rel), "%s/c.brodalf", name);
    REQUIRE_OK(bd_catalog_create(at(rel), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, root, src), cat);
    free(root);
    return cat;
}

static void file_and_folder(void)
{
    int64_t src, m, node, old;
    bd_catalog *cat = begin("kind", &src);
    bd_scan_stats sc;
    bd_backup_stats bs;
    heard h = {""};
    write_file(at("kind/s/Garden"), "the first contents");
    write_file(at("kind/s/keep.txt"), "keep");
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    bd_mkdirs(at("kind/d"));
    REQUIRE_OK(bd_media_init(cat, at("kind/d"), "One", 0, &m), cat);
    REQUIRE_OK(bd_backup(cat, m, 0, &bs, NULL, NULL), cat);
    REQUIRE_OK(bd_find_node(cat, src, "Garden", &old), cat);

    /* Into a folder of its own name, beside new files. */
    move_file(at("kind/s/Garden"), at("kind/s/x"));
    move_file(at("kind/s/x"), at("kind/s/Garden/Garden"));
    write_file(at("kind/s/Garden/photo1.jpg"), "photo");
    write_file(at("kind/s/Garden/deep/budget.xlsx"), "budget");
    REQUIRE_OK(bd_scan(cat, &sc, hear, &h), cat);
    CHECK(sc.files_seen == 4 && sc.files_new == 2 && sc.files_moved == 1 && sc.files_deleted == 0);
    CHECK(num(cat, LIVE) == 4 && num(cat, ORPHANS) == 0);
    CHECK(!strstr(h.all, "a file is a folder now"));
    CHECK(num(cat, "SELECT COUNT(*) FROM nodes n JOIN versions v ON v.node_id=n.id JOIN copies c ON c.version_id=v.id"
                   " WHERE n.rel_path='Garden/Garden' AND n.deleted=0") == 1);
    REQUIRE_OK(bd_backup(cat, m, 0, &bs, NULL, NULL), cat);
    CHECK(bs.files_copied == 2);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_new == 0 && sc.files_changed == 0 && sc.files_deleted == 0);

    /* And out again, the folder gone. */
    move_file(at("kind/s/Garden"), at("kind/s/y"));
    move_file(at("kind/s/y/Garden"), at("kind/s/Garden"));
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_moved == 3 && sc.files_new == 0 && sc.files_deleted == 0);
    CHECK(num(cat, LIVE) == 4 && num(cat, ORPHANS) == 0);
    REQUIRE_OK(bd_find_node(cat, src, "Garden", &node), cat);
    CHECK(num(cat, "SELECT is_dir FROM nodes WHERE rel_path='Garden' AND deleted=0") == 0);

    /* Replaced, not moved: the file is kept as deleted, beside the folder. */
    CHECK(bd_remove(at("kind/s/Garden")) == 0);
    write_file(at("kind/s/Garden/new.txt"), "new");
    h.all[0] = 0;
    REQUIRE_OK(bd_scan(cat, &sc, hear, &h), cat);
    CHECK(sc.files_new == 1 && sc.files_deleted == 1);
    CHECK(strstr(h.all, "a file is a folder now: Garden; the file is kept as a deleted file") != NULL);
    CHECK(num(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='Garden'") == 2 && num(cat, ORPHANS) == 0);
    REQUIRE_OK(bd_find_node(cat, src, "Garden", &node), cat); /* the file, which has the versions */
    CHECK(num(cat, "SELECT id FROM nodes WHERE rel_path='Garden' AND is_dir=0") == node);
    int64_t gone = 0;
    REQUIRE_OK(bd_deleted_forget(cat, node, &gone), cat);
    CHECK(gone == 1 && num(cat, LIVE) == 5 - 1);
    bd_catalog_close(cat);
}

/* The same path with contents of the same size and the date it had. */
static void rewrite(const char *path, const char *text, int64_t mtime_ns)
{
    FILE *f = bd_fopen(path, "wb");
    if (!f) { CHECK(!"open"); return; }
    fputs(text, f);
    CHECK(bd_set_mtime(f, mtime_ns) == 0);
    fclose(f);
}

static void damage(void)
{
    int64_t src;
    bd_catalog *cat = begin("rot", &src);
    bd_scan_stats sc;
    bd_scan_opts deep = {0};
    deep.bitrot = 1;
    bd_stat_t st;
    int64_t day = 86400000000000LL, then = bd_now_ms() * 1000000 / day * day - day;
    bd_test_no_change_time = 1; /* as on FAT and exFAT */
    char *p = bd_strdup(at("rot/s/a.dat"));
    rewrite(p, "good contents", then);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    REQUIRE_OK(bd_scan_ex(cat, &deep, &sc, NULL, NULL), cat);
    CHECK(sc.files_damaged == 0 && sc.files_changed == 0);

    /* Changed with its date as it was, by a program that has it open. */
    rewrite(p, "open contents", then);
    FILE *held = bd_fopen(p, "r+b");
    if (!held) { CHECK(!"open"); exit(1); }
    heard h = {""};
    if (bd_open_to_write_elsewhere(p) == 1) {
        REQUIRE_OK(bd_scan_ex(cat, &deep, &sc, hear, &h), cat);
        CHECK(sc.files_damaged == 0 && sc.files_changed == 1 && sc.errors == 0);
        CHECK(strstr(h.all, "count as a change, not as damage: a.dat") != NULL);
        CHECK(num(cat, "SELECT COUNT(*) FROM damaged_files") == 0 && num(cat, "SELECT COUNT(*) FROM versions") == 2);
    } else {
        printf("  this file system does not say who has a file open to write\n");

        rewrite(p, "good contents", then);
    }
    fclose(held);
    CHECK(bd_open_to_write_elsewhere(p) != 1);
    int64_t versions = num(cat, "SELECT COUNT(*) FROM versions");
    const char *right = versions == 2 ? "open contents" : "good contents";

    /* With nobody writing to it, it is damage; an ordinary scan says so
     * again, and sees when the right contents are back. */
    rewrite(p, "goXd contents", then);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_damaged == 0);
    REQUIRE_OK(bd_scan_ex(cat, &deep, &sc, NULL, NULL), cat);
    CHECK(sc.files_damaged == 1 && sc.files_changed == 0);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_damaged == 1 && num(cat, "SELECT COUNT(*) FROM damaged_files") == 1);
    rewrite(p, right, then);
    CHECK(bd_stat(p, &st) == 0 && st.mtime_ns == then);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_damaged == 0 && sc.files_changed == 0 && num(cat, "SELECT COUNT(*) FROM damaged_files") == 0);
    CHECK(num(cat, "SELECT COUNT(*) FROM versions") == versions);
    bd_test_no_change_time = 0;
    free(p);
    bd_catalog_close(cat);
}

static void stopped_matching(void)
{
    enum { N = 60 };
    int64_t src, m;
    bd_catalog *cat = begin("stop", &src);
    bd_scan_stats sc;
    bd_backup_stats bs;
    char rel[200];
    for (int i = 0; i < N; i++) { /* the same contents in each, under another name */
        snprintf(rel, sizeof(rel), "stop/s/a/f%03d/m%03d", i, i);
        write_file(at(rel), i % 2 ? "same" : "");
    }
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    bd_mkdirs(at("stop/d"));
    REQUIRE_OK(bd_media_init(cat, at("stop/d"), "One", 0, &m), cat);
    REQUIRE_OK(bd_backup(cat, m, 0, &bs, NULL, NULL), cat);
    move_file(at("stop/s/a"), at("stop/s/b"));
    write_file(at("stop/s/other.txt"), "other");
    bd_test_stop_matching = 1;
    CHECK(bd_scan(cat, &sc, NULL, NULL) == BD_ERR_CANCELLED);
    bd_test_stop_matching = 0;
    CHECK(sc.files_new == N + 1 && sc.files_deleted == N && sc.files_moved == 0);
    CHECK(num(cat, LIVE) == N + 1);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_moved == N && sc.files_new == 0 && sc.files_deleted == 0);
    CHECK(num(cat, LIVE) == N + 1 && num(cat, "SELECT COUNT(*) FROM nodes WHERE deleted<>0") == 0);
    CHECK(num(cat, "SELECT COUNT(DISTINCT n.id) FROM nodes n JOIN copies c ON c.version_id=n.current_version_id"
                   " WHERE n.deleted=0") == N);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_moved == 0 && sc.files_new == 0 && sc.files_deleted == 0);
    bd_catalog_close(cat);
}

#ifdef _WIN32
typedef struct { const char *want; int n; bd_stat_t st; } look;

static int look_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    look *l = ctx;
    if (strcmp(rel, l->want) == 0) {
        l->n++;
        l->st = *st;
    }
    return 0;
}

static look listed(const char *dir, const char *rel)
{
    look l;
    memset(&l, 0, sizeof(l));
    l.want = rel;
    CHECK(bd_walk(dir, look_cb, NULL, &l) == 0);
    CHECK(l.n == 1);
    return l;
}

static HANDLE open_shared(const char *path)
{
    wchar_t *w = bd_wide(path);
    for (wchar_t *c = w; *c; c++) if (*c == L'/') *c = L'\\';
    HANDLE h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS, 0,
                           NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) { fprintf(stderr, "cannot open %s: %lu\n", path, GetLastError()); exit(1); }
    return h;
}

/* Files kept open, in a folder of many (asked by several threads) and of
 * few. */
static void open_files(const char *dir)
{
    char p[1200], rel[64];
    HANDLE h[2];
    for (int many = 0; many < 2; many++) {
        for (int i = 0; i < (many ? 1500 : 3); i++) {
            snprintf(p, sizeof(p), "%s/%d/f%04d.txt", dir, many, i);
            write_file(p, "x");
        }
        snprintf(p, sizeof(p), "%s/%d/open.log", dir, many);
        h[many] = open_shared(p);
        DWORD got;
        CHECK(WriteFile(h[many], "0123456789", 10, &got, NULL) && got == 10);
    }
    for (int many = 0; many < 2; many++) {
        snprintf(rel, sizeof(rel), "%d/open.log", many);
        CHECK(listed(dir, rel).st.size == 10);
        snprintf(rel, sizeof(rel), "%d/f0002.txt", many);
        CHECK(listed(dir, rel).st.size == 1);
        CloseHandle(h[many]);
    }
}

static void other_name(void)
{
    write_file(at("list/n/a.txt"), "one");
    wchar_t *a = bd_wide(at("list/n/a.txt")), *b = bd_wide(at("list/n/b.txt"));
    CHECK(CreateHardLinkW(b, a, NULL));
    free(a);
    free(b);
    write_file(at("list/n/a.txt"), "and more");
    CHECK(listed(at("list/n"), "b.txt").st.size == 8);
}

static void locked_part(void)
{
    int64_t src;
    bd_catalog *cat = begin("lock", &src);
    bd_scan_stats sc;
    bd_scan_opts deep = {0};
    deep.bitrot = 1;
    write_file(at("lock/s/mail.pst"), "all the mail there is");
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    HANDLE h = open_shared(at("lock/s/mail.pst"));
    DWORD got;
    CHECK(WriteFile(h, "ALL", 3, &got, NULL));
    CHECK(LockFile(h, 5, 0, 4, 0));
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_in_use == 1 && sc.errors == 0 && sc.files_damaged == 0);
    REQUIRE_OK(bd_scan_ex(cat, &deep, &sc, NULL, NULL), cat);
    CHECK(sc.files_in_use == 1 && sc.errors == 0 && sc.files_damaged == 0);
    CloseHandle(h);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_in_use == 0 && sc.files_changed == 1);
    bd_catalog_close(cat);
}

static void half_names(void)
{
    static const char half[] = "lone \xED\xA0\xBD x.txt"; /* U+D83D alone */
    int64_t src, m;
    bd_catalog *cat = begin("half", &src);
    bd_scan_stats sc;
    bd_backup_stats bs;
    bd_restore_stats rs;
    wchar_t *w = bd_wide(half);
    CHECK(w && wcslen(w) == 12 && w[5] == 0xD83D);
    char *back = bd_utf8(w);
    CHECK(back && strcmp(back, half) == 0);
    free(back);
    free(w);
    char *p = bd_sprintf("%s/%s", at("half/s"), half);
    write_file(p, "half");
    CHECK(listed(at("half/s"), half).st.size == 4);
    REQUIRE_OK(bd_scan(cat, &sc, NULL, NULL), cat);
    CHECK(sc.files_new == 1 && sc.errors == 0);
    bd_mkdirs(at("half/d"));
    REQUIRE_OK(bd_media_init(cat, at("half/d"), "One", 0, &m), cat);
    REQUIRE_OK(bd_backup(cat, m, 0, &bs, NULL, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    REQUIRE_OK(bd_restore(cat, src, NULL, at("half/r"), &rs, NULL, NULL), cat);
    CHECK(listed(at("half/r"), half).st.size == 4);
    free(p);
    bd_catalog_close(cat);
}

/* 1 if the volume at root ("C:\") now is mounted in the folder dir too. */
static int mount(const char *root, const char *dir)
{
    wchar_t name[64], *r = bd_wide(root);
    char *d = bd_sprintf("%s\\", dir);
    for (char *c = d; *c; c++) if (*c == '/') *c = '\\';
    wchar_t *w = bd_wide(d);
    bd_mkdirs(dir);
    int ok = GetVolumeNameForVolumeMountPointW(r, name, 64) && SetVolumeMountPointW(w, name);
    if (!ok) printf("  cannot mount %s in %s: error %lu\n", root, dir, GetLastError());
    free(r);
    free(w);
    free(d);
    return ok;
}

static void unmount(const char *dir)
{
    char *d = bd_sprintf("%s\\", dir);
    for (char *c = d; *c; c++) if (*c == '/') *c = '\\';
    wchar_t *w = bd_wide(d);
    CHECK(DeleteVolumeMountPointW(w));
    free(w);
    free(d);
}

static void mounted(void)
{
    /* The volume the test is on, inside itself: a link, never walked. */
    char own[4] = {base[0], ':', '\\', 0};
    printf("mounted\n");
    write_file(at("mnt/in.txt"), "in");
    if (base[1] == ':' && mount(own, at("mnt/self"))) {
        bd_stat_t st;
        CHECK(bd_stat(at("mnt/self"), &st) == 0 && st.is_dir && !st.is_link);
        look l = listed(at("mnt"), "self");
        CHECK(l.st.is_link && !l.st.is_dir);
        unmount(at("mnt/self"));
    } else if (getenv("CI")) {
        CHECK(!"mounting a volume needs an administrator");
    }
    /* Another one: walked, scanned, and a root of its own. */
    const char *v = getenv("BRODALF_TEST_EXFAT");
    if (!v || !*v) return;
    char *f = bd_sprintf("%c:/brodalf-test-r1e1/photo.jpg", v[0]), root[4] = {v[0], ':', '\\', 0};
    write_file(f, "photo");
    if (mount(root, at("mnt/disk"))) {
        look l = listed(at("mnt"), "disk/brodalf-test-r1e1/photo.jpg");
        CHECK(l.st.is_file && l.st.size == 5);
        bd_catalog *cat;
        int64_t src;
        REQUIRE_OK(bd_catalog_create(at("mnt.brodalf"), &cat), NULL);
        REQUIRE_OK(bd_source_add(cat, at("mnt/disk"), &src), cat);
        bd_catalog_close(cat);
        open_files(at("mnt/disk/brodalf-test-r1e1/open"));
        unmount(at("mnt/disk"));
    }
    free(f);
}
#endif

int main(void)
{
    char tmp[512], id[37];
    bd_uuid_v4(id);
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    snprintf(base, sizeof(base), "%s/brodalf-r1e1-%s", tmp, id);
    bd_mkdirs(base);
    file_and_folder();
    damage();
    stopped_matching();
#ifdef _WIN32
    printf("open files\n");
    open_files(at("list"));
    other_name();
    locked_part();
    half_names();
    mounted();
#endif
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("ok");
    return 0;
}
