/* BRODALF's own files while another program holds them for a moment, as a
 * virus scanner or a sync client does on Windows: renames, deletes and
 * openings wait for it, and a file that will not come free is refused
 * soon. Also: the database is changed while others read it, the disk a path
 * is on told to be gone, a root named in another letter case, and a quoted
 * path that ends in a backslash on a Windows command line. */
#include "brodalf.h"
#include "internal.h"
#include "../cli/winargs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

static int failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s:%d: check failed: %s (%s)\n", __FILE__, __LINE__, #cond, bd_open_error()); \
            failures++;                                                        \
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
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static int holds(const char *path, const char *text)
{
    char b[64] = "";
    FILE *f = bd_fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    return n == strlen(text) && memcmp(b, text, n) == 0;
}

static void args(const wchar_t *line, const wchar_t *want)
{
    wchar_t *got = winargs_paths(line);
    if (!got || wcscmp(got, want) != 0) {
        fprintf(stderr, "winargs: %ls -> %ls, not %ls\n", line, got ? got : L"(null)", want);
        failures++;
    }
    free(got);
}

static void test_args(void)
{
    /* The backslash before the closing quote is the path's own. */
    args(L"b.exe drive db \"G:\\\" \"Blue WD\"", L"b.exe drive db \"G:\\\\\" \"Blue WD\"");
    args(L"\"C:\\a b\\b.exe\" backup \"C:\\x y\\\" --json", L"\"C:\\a b\\b.exe\" backup \"C:\\x y\\\\\" --json");
    args(L"b backup db \"Z:\\\"", L"b backup db \"Z:\\\\\"");
    args(L"b backup db \"\\\\nas\\back up\\\" --json", L"b backup db \"\\\\nas\\back up\\\\\" --json");
    /* Written the way programs do, and what is no path: as it was. */
    args(L"b drive db \"G:\\\\\" \"Blue WD\"", L"b drive db \"G:\\\\\" \"Blue WD\"");
    args(L"b drive db G:\\ \"the \\\"blue\\\" one\"", L"b drive db G:\\ \"the \\\"blue\\\" one\"");
    args(L"b skip db --add \"a \\\"b\\\" c\" \"C:\\a\"", L"b skip db --add \"a \\\"b\\\" c\" \"C:\\a\"");
    args(L"b", L"b");
    args(L"", L"");
}

static void test_named(void)
{
    bd_catalog *cat = NULL;
    int64_t home = 0, other = 0;
    size_t rest = 0;
    bd_mkdirs(at("Home/sub"));
    bd_mkdirs(at("Other"));
    CHECK(bd_catalog_create(at("n.brodalf"), &cat) == BD_OK);
    if (!cat) return;
    CHECK(bd_source_add(cat, at("Home"), &home) == BD_OK && bd_source_add(cat, at("Other"), &other) == BD_OK);
    CHECK(bd_source_named(cat, "Home/x", 4) == home && bd_source_named(cat, "Hom", 3) == 0);
#ifndef _WIN32
    CHECK(bd_source_named(cat, "home", 4) == 0);
    bd_test_fold_case = 1;
#endif
    CHECK(bd_source_named(cat, "home", 4) == home && bd_source_named(cat, "OTHER", 5) == other);
#ifndef _WIN32
    bd_test_fold_case = 0;
#endif
    char *p = at("Home/sub/f.txt");
    CHECK(bd_source_of_path(cat, p, &rest) == home && strcmp(p + rest, "sub/f.txt") == 0);
    p = at("Home");
    CHECK(bd_source_of_path(cat, p, &rest) == home && !p[rest]);
    CHECK(bd_source_of_path(cat, at("elsewhere/f.txt"), &rest) == 0);
    bd_catalog_close(cat);
}

static void test_gone(void)
{
    char top[1024], path[64] = "";
    CHECK(!bd_disk_gone(at("n.brodalf"), top, sizeof(top)) && !bd_disk_gone(at("not/there"), top, sizeof(top)));
#ifdef _WIN32
    DWORD all = GetLogicalDrives();
    for (int i = 25; i > 2 && !path[0]; i--)
        if (!(all & (1u << i))) snprintf(path, sizeof(path), "%c:\\d.brodalf", 'A' + i);
    if (!path[0]) return;
    CHECK(bd_disk_gone(path, top, sizeof(top)) && strlen(top) == 2 && top[0] == path[0]);
    CHECK(bd_disk_gone("\\\\localhost\\no-such-share-e4\\d.brodalf", top, sizeof(top)) &&
          strcmp(top, "\\\\localhost\\no-such-share-e4") == 0);
#else
    bd_stat_t st;
    if (bd_stat("/media", &st) != 0) return;
    snprintf(path, sizeof(path), "/media/nobody-e4/STICK/d.brodalf");
    CHECK(bd_disk_gone(path, top, sizeof(top)) && strcmp(top, "/media/nobody-e4/STICK") == 0);
#endif
    bd_catalog *cat = NULL;
    CHECK(bd_catalog_open(path, &cat) != BD_OK && bd_open_failed_on_disk() == ENODEV && strstr(bd_open_error(), "is not there now"));
}

#ifdef _WIN32
/* Another program: opens path, sharing what share says, and lets go after
 * ms milliseconds. */
typedef struct { HANDLE h; DWORD ms; } holder;

static DWORD WINAPI let_go(LPVOID arg)
{
    holder *o = arg;
    Sleep(o->ms);
    CloseHandle(o->h);
    free(o);
    return 0;
}

static HANDLE hold(const char *path, DWORD share, DWORD ms)
{
    wchar_t w[2048];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 2048);
    holder *o = malloc(sizeof(*o));
    if (!o) exit(1);
    o->ms = ms;
    o->h = CreateFileW(w, GENERIC_READ, share, NULL, OPEN_EXISTING, 0, NULL);
    if (o->h == INVALID_HANDLE_VALUE) { fprintf(stderr, "cannot hold %s: %lu\n", path, GetLastError()); exit(1); }
    HANDLE t = CreateThread(NULL, 0, let_go, o, 0, NULL);
    if (!t) exit(1);
    return t;
}

static void done(HANDLE t)
{
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
}

#define ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

static void test_held(void)
{
    HANDLE t;
    FILE *f;
    ULONGLONG from;
    /* Replaced while others read it, whatever they share. */
    for (int k = 0; k < 2; k++) {
        write_file(at("new"), "new");
        write_file(at("old"), "old");
        t = hold(at("old"), k ? FILE_SHARE_READ : ALL, 700);
        CHECK(bd_rename_replace(at("new"), at("old")) == 0 && holds(at("old"), "new"));
        done(t);
        write_file(at("new"), "newer");
        t = hold(at("new"), FILE_SHARE_READ, 700); /* the file just written */
        CHECK(bd_rename_replace(at("new"), at("old")) == 0 && holds(at("old"), "newer"));
        done(t);
        bd_remove(at("old"));
    }
    write_file(at("a"), "a");
    t = hold(at("a"), FILE_SHARE_READ, 700);
    CHECK(bd_rename_noreplace(at("a"), at("b")) == 0 && holds(at("b"), "a"));
    done(t);
    t = hold(at("b"), FILE_SHARE_READ, 700);
    CHECK(bd_remove(at("b")) == 0);
    done(t);
    /* Deleted, and still there by name until the last program lets go. */
    write_file(at("c"), "c");
    t = hold(at("c"), ALL, 700);
    CHECK(bd_remove(at("c")) == 0);
    CHECK((f = bd_fopen_new(at("c"))) != NULL);
    if (f) fclose(f);
    done(t);
    t = hold(at("c"), 0, 700);
    CHECK((f = bd_fopen(at("c"), "wb")) != NULL);
    if (f) fclose(f);
    done(t);
    t = hold(at("c"), 0, 700);
    CHECK((f = bd_fopen_own(at("c"))) != NULL);
    if (f) fclose(f);
    done(t);
    /* A backup's copies: flushed and named as a group. */
    char *g[2] = {at("t1"), at("t2")}, *to[2] = {at("n1"), at("n2")};
    int res[2], err[2];
    write_file(g[0], "1");
    write_file(g[1], "2");
    t = hold(g[1], FILE_SHARE_READ, 700);
    CHECK(bd_settle_files(g, to, 2, res, err) == 0 && holds(to[1], "2"));
    done(t);
    /* Refused for good: said soon, not after the whole wait each time. */
    write_file(at("ro"), "ro");
    write_file(at("x"), "x");
    wchar_t w[2048];
    MultiByteToWideChar(CP_UTF8, 0, at("ro"), -1, w, 2048);
    SetFileAttributesW(w, FILE_ATTRIBUTE_READONLY);
    from = GetTickCount64();
    CHECK(bd_rename_replace(at("x"), at("ro")) == -1 && errno == EACCES && holds(at("ro"), "ro"));
    CHECK(bd_fopen(at("ro"), "wb") == NULL);
    CHECK(GetTickCount64() - from < 1500);
    SetFileAttributesW(w, FILE_ATTRIBUTE_NORMAL);
    from = GetTickCount64();
    t = hold(at("x"), FILE_SHARE_READ, 12000);
    CHECK(bd_remove(at("x")) == -1 && errno == EACCES); /* the whole wait */
    ULONGLONG one = GetTickCount64() - from;
    CHECK(one > 3000 && one < 9000);
    from = GetTickCount64();
    CHECK(bd_remove(at("x")) == -1 && GetTickCount64() - from < 1500); /* then a short one */
    done(t);
    CHECK(bd_remove(at("x")) == 0);

    /* The database: opened while another program reads it and lets nobody
     * write it, changed while one that shares it reads it, opened while its
     * lock file is looked at. */
    bd_catalog *cat = NULL;
    t = hold(at("n.brodalf"), FILE_SHARE_READ, 700);
    CHECK(bd_catalog_open(at("n.brodalf"), &cat) == BD_OK && !bd_catalog_read_only(cat));
    done(t);
    if (cat) {
        t = hold(at("n.brodalf"), ALL, 700);
        CHECK(bd_setting_set(cat, "held", "1") == 0);
        CHECK(bd_catalog_can_save(cat) == BD_OK && bd_catalog_save(cat) == BD_OK);
        bd_catalog_close(cat);
        done(t);
        char v[8] = "";
        CHECK(bd_catalog_open_read(at("n.brodalf"), NULL, 0, &cat) == BD_OK && bd_setting_get(cat, "held", v, sizeof(v)) && strcmp(v, "1") == 0);
        bd_catalog_close(cat);
    }
    write_file(at("n.brodalf.lock"), "");
    t = hold(at("n.brodalf.lock"), FILE_SHARE_READ, 700);
    cat = NULL;
    CHECK(bd_catalog_open(at("n.brodalf"), &cat) == BD_OK && !bd_catalog_read_only(cat));
    bd_catalog_close(cat);
    done(t);
}
#endif

int main(void)
{
    char tmp[600], id[37];
    bd_uuid_v4(id);
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    snprintf(base, sizeof(base), "%s/brodalf-e4-%s", tmp, id);
    if (bd_mkdirs(base) != 0) return 1;
    test_args();
    test_named();
    test_gone();
#ifdef _WIN32
    test_held();
#endif
    if (!failures) puts("all passed");
    return failures != 0;
}
