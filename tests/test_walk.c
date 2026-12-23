/* src/walk.c tells what bd_walk tells, of odd trees too, in one order
 * whatever the threads do, and stops when it is told to.
 *   test_walk                   the test
 *   test_walk compare <folder>  any folder: both ways, and what differs */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "walk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static char top[600]; /* the test's own folder */

static char *at(const char *rel)
{
    static char p[8][1200];
    static int i;
    i = (i + 1) % 8;
    snprintf(p[i], sizeof(p[i]), "%s/%s", top, rel);
    return p[i];
}

static void put(const char *rel, int bytes)
{
    FILE *f = bd_fopen(at(rel), "wb");
    if (!f) { fprintf(stderr, "cannot make %s\n", rel); exit(1); }
    for (int i = 0; i < bytes; i++) fputc('x', f);
    fclose(f);
}

static void dir(const char *rel)
{
    if (bd_mkdirs(at(rel)) != 0) { fprintf(stderr, "cannot make %s\n", rel); exit(1); }
}

/* ---- What a walk told, as lines --------------------------------------------- */

typedef struct {
    char **l;
    size_t n, cap;
    size_t entries, stop_at; /* 0: never */
    const char *skip;        /* folders of this name are left out */
} lines;

static void line_add(lines *t, char *s)
{
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 256;
        t->l = realloc(t->l, t->cap * sizeof(*t->l));
        if (!t->l) exit(1);
    }
    t->l[t->n++] = s;
}

static void lines_free(lines *t)
{
    for (size_t i = 0; i < t->n; i++) free(t->l[i]);
    free(t->l);
    memset(t, 0, sizeof(*t));
}

static int note(void *ctx, const char *rel, const bd_stat_t *s)
{
    lines *t = ctx;
    size_t n = strlen(rel) + 200;
    char *l = malloc(n);
    if (!l) exit(1);
    snprintf(l, n, "%s | %s%s%s%s%s%s %lld m%lld b%lld c%lld a%llx", rel, s->is_dir ? "dir" : "", s->is_file ? "file" : "", s->is_link ? "link" : "",
             s->online_only ? " cloud" : "", s->efs ? " efs" : "", s->sparse ? " sparse" : "", (long long)s->size, (long long)s->mtime_ns,
             (long long)s->btime_ns, (long long)s->ctime_ns, (unsigned long long)s->attrs);
    line_add(t, l);
    t->entries++;
    if (t->stop_at && t->entries == t->stop_at) return 1;
    const char *slash = strrchr(rel, '/');
    if (t->skip && s->is_dir && strcmp(slash ? slash + 1 : rel, t->skip) == 0) return BD_WALK_SKIP;
    return 0;
}

static void note_error(void *ctx, const char *path, const char *message)
{
    lines *t = ctx;
    size_t n = strlen(path) + strlen(message) + 12;
    char *l = malloc(n);
    if (!l) exit(1);
    snprintf(l, n, "ERROR %s: %s", path, message);
    line_add(t, l);
}

static int by_text(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* 1 if both hold the same lines, in the same order; else the first few that
 * differ are printed. */
static int same_lines(const char *what, const lines *a, const lines *b)
{
    int told = 0;
    size_t i = 0, j = 0;
    while ((i < a->n || j < b->n) && told < 12) {
        int c = i == a->n ? 1 : j == b->n ? -1 : strcmp(a->l[i], b->l[j]);
        if (c == 0) { i++; j++; continue; }
        if (c < 0) fprintf(stderr, "%s: only the first: %s\n", what, a->l[i++]);
        else fprintf(stderr, "%s: only the second: %s\n", what, b->l[j++]);
        told++;
    }
    return told == 0;
}

static int same(const char *what, const char *root, const char *skip)
{
    lines old = {0}, first = {0};
    int ok = 1;
    old.skip = first.skip = skip;
#ifdef _WIN32
    /* The times a folder keeps of the folders in it come up to date when those
     * are next opened: let that be done, so that all walks see one state. */
    for (int i = 0; i < 2; i++) bd_walk_ahead(root, NULL, note, note_error, &first);
    lines_free(&first);
    first.skip = skip;
#endif
    CHECK(bd_walk(root, note, note_error, &old) == 0);
    if (old.n) qsort(old.l, old.n, sizeof(*old.l), by_text);
    static const int threads[] = {1, 2, 4, 9};
    for (int t = 0; t < 8; t++) {
        lines now = {0};
        bd_walk_opts o = {0};
        now.skip = skip;
        o.threads = threads[t % 4];
        o.ahead_bytes = t < 4 ? 0 : 1; /* hardly any reading ahead */
        CHECK(bd_walk_ahead(root, &o, note, note_error, &now) == 0);
        if (t == 0) {
            first = now;
            continue;
        }
        if (first.n != now.n || !same_lines("order", &first, &now)) {
            fprintf(stderr, "%s: with %d threads something else was told, or in another order (%zu and %zu lines)\n", what, o.threads, first.n, now.n);
            ok = 0;
        }
        lines_free(&now);
    }
    if (first.n) qsort(first.l, first.n, sizeof(*first.l), by_text);
    if (!same_lines(what, &old, &first)) ok = 0;
    if (ok) printf("%s: the same %zu lines\n", what, old.n);
    lines_free(&old);
    lines_free(&first);
    return ok;
}

/* ---- What the folder callback is given ---------------------------------------- */

typedef struct {
    char last[4096]; /* the folder before */
    size_t folders, entries, whole, errors;
    int bad;
    int hold; /* ms to wait at each folder */
} order_check;

static int in_order(void *ctx, bd_walk_folder *f)
{
    order_check *c = ctx;
    if (c->folders == 0 ? f->rel[0] != '\0' : f->rel[0] == '\0') c->bad++;
    for (size_t i = 0; i < f->n; i++) {
        const bd_walk_entry *e = &f->e[i];
        if (i && strcmp(f->e[i - 1].name, e->name) >= 0) c->bad++;
        if (strlen(e->name) != e->name_len || strchr(e->name, '/')) c->bad++;
        if (e->enter != e->st.is_dir) c->bad++;
#ifndef _WIN32
        struct stat sb;
        char p[5000];
        snprintf(p, sizeof(p), "%s/%s", f->path, e->name);
        if (lstat(p, &sb) != 0 || e->id[0] != (uint64_t)sb.st_ino || e->volume != (uint64_t)sb.st_dev || e->links != sb.st_nlink ||
            e->attrs != sb.st_mode || e->allocated != (int64_t)sb.st_blocks * 512)
            c->bad++;
#endif
    }
    c->folders++;
    c->entries += f->n;
    c->whole += (size_t)f->whole;
    c->errors += f->n_errors;
    if (f->whole != !f->n_errors) c->bad++;
    snprintf(c->last, sizeof(c->last), "%s", f->rel);
    if (c->hold) bd_sleep_ms(c->hold);
    return 0;
}

static int not_named(void *ctx, const char *rel, const bd_walk_entry *e)
{
    (void)rel;
    return strcmp(e->name, (const char *)ctx) != 0;
}

static volatile long stop_flag;
static int stop_by_flag(void *ctx, bd_walk_folder *f)
{
    (void)f;
    if (++*(int *)ctx == 5) bd_flag_set(&stop_flag, 1);
    return 0;
}

static void stop_soon(void *arg)
{
    (void)arg;
    bd_sleep_ms(3);
    bd_flag_set(&stop_flag, 1);
}

static void test_stop(const char *root)
{
    for (int threads = 1; threads < 9; threads += 3) {
        bd_walk_opts o = {0};
        o.threads = threads;
        lines t = {0};
        t.stop_at = 40;
        CHECK(bd_walk_ahead(root, &o, note, note_error, &t) == 0);
        CHECK(t.entries == 40);
        lines_free(&t);
        int told = 0;
        bd_flag_set(&stop_flag, 0);
        o.stop = &stop_flag;
        CHECK(bd_walk_folders(root, &o, stop_by_flag, &told) == 0);
        CHECK(told == 5);
        for (int i = 0; i < 20; i++) {
            bd_flag_set(&stop_flag, 0);
            order_check c = {.hold = i & 1};
            bd_thread *th = bd_thread_start(stop_soon, NULL);
            CHECK(bd_walk_folders(root, &o, in_order, &c) == 0);
            CHECK(c.bad == 0);
            bd_thread_join(th);
        }
    }
}

/* Files and folders made and removed while they are walked: nothing told
 * twice, nothing torn, no crash. */
static volatile long churning;
static void churn(void *arg)
{
    (void)arg;
    char p[900];
    for (int i = 0; bd_flag_get(&churning); i++) {
        snprintf(p, sizeof(p), "%s/many/churn%d", top, i % 7);
        if (i % 14 < 7) {
            bd_mkdirs(p);
        } else {
            bd_rmdir_empty(p);
        }
        snprintf(p, sizeof(p), "%s/wide/d%d/new", top, i % 90);
        FILE *f = bd_fopen(p, "wb");
        if (f) fclose(f);
        bd_remove(p);
    }
}

static int sorted_folders(void *ctx, bd_walk_folder *f)
{
    for (size_t i = 1; i < f->n; i++)
        if (strcmp(f->e[i - 1].name, f->e[i].name) >= 0) ++*(int *)ctx;
    return 0;
}

static void test_churn(void)
{
    bd_flag_set(&churning, 1);
    bd_thread *t = bd_thread_start(churn, NULL);
    for (int i = 0; i < 40; i++) {
        bd_walk_opts o = {0};
        o.threads = 1 + i % 6;
        int bad = 0;
        CHECK(bd_walk_folders(top, &o, sorted_folders, &bad) == 0);
        CHECK(bad == 0);
    }
    bd_flag_set(&churning, 0);
    if (t) bd_thread_join(t);
}

/* ---- A file held open and written to -------------------------------------------- */

typedef struct { int64_t size, mtime; int found; const char *name; } one_file;

static int find_one(void *ctx, const char *rel, const bd_stat_t *st)
{
    one_file *o = ctx;
    if (strcmp(rel, o->name) == 0) {
        o->found = 1;
        o->size = st->size;
        o->mtime = st->mtime_ns;
    }
    return 0;
}

static void test_open_file(void)
{
    dir("open");
    put("open/other.txt", 3);
    FILE *f = bd_fopen(at("open/log.txt"), "wb");
    if (!f) { CHECK(!"make"); return; }
    fputs("first", f);
    fflush(f);
    one_file a = {.name = "log.txt"}, b = {.name = "log.txt"};
    CHECK(bd_walk_ahead(at("open"), NULL, find_one, NULL, &a) == 0);
    CHECK(a.found && a.size == 5);
    bd_sleep_ms(30);
    fputs(" and more", f);
    fflush(f);
    CHECK(bd_walk_ahead(at("open"), NULL, find_one, NULL, &b) == 0);
    CHECK(b.found && b.size == 14 && b.mtime > a.mtime);
    fclose(f);
}

#ifdef _WIN32

/* Half an emoji: told as the three bytes BRODALF keeps it as, and its folder
 * walked. */
static void test_half_name(void)
{
    wchar_t *back = bd_wide_path("C:\\a\xED\xA0\xBD");
    int kept = back && wcschr(back, 0xD83D) != NULL;
    free(back);
    if (!kept) { /* then no such folder can be opened by its name anywhere in BRODALF */
        printf("half an emoji in a name: not tested, the platform layer does not keep it\n");
        return;
    }
    dir("half");
    wchar_t p[900];
    int n = MultiByteToWideChar(CP_UTF8, 0, at("half"), -1, p, 800) - 1;
    for (int i = 0; i < n; i++)
        if (p[i] == L'/') p[i] = L'\\';
    wcscpy(p + n, L"\\a\xD83D");
    CHECK(CreateDirectoryW(p, NULL));
    wcscat(p, L"\\\xDE00z.txt");
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE);
    DWORD wrote;
    WriteFile(h, "abc", 3, &wrote, NULL);
    CloseHandle(h);
    lines t = {0};
    CHECK(bd_walk_ahead(at("half"), NULL, note, note_error, &t) == 0);
    CHECK(t.n == 2 && strncmp(t.l[0], "a\xED\xA0\xBD | dir", 9) == 0 && strncmp(t.l[1], "a\xED\xA0\xBD/\xED\xB8\x80z.txt | file 3 ", 23) == 0);
    lines_free(&t);
    DeleteFileW(p);
    p[n + 3] = L'\0';
    RemoveDirectoryW(p);
}

static void odd_things(void) {}
static void odd_end(void) {}

static int remove_all(const wchar_t *w)
{
    wchar_t p[2000];
    WIN32_FIND_DATAW fd;
    swprintf(p, 2000, L"%ls\\*", w);
    HANDLE h = FindFirstFileW(p, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        swprintf(p, 2000, L"%ls\\%ls", w, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_all(p);
        else DeleteFileW(p);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return RemoveDirectoryW(w) ? 0 : -1;
}

static void clean(void)
{
    wchar_t *w = bd_wide_path(top);
    CHECK(w && remove_all(w) == 0);
    free(w);
}

#else

/* Everything a POSIX name or folder can be. */
static void odd_things(void)
{
    dir("odd/empty");
    dir("odd/ space ");
    put("odd/ space /new\nline", 1);
    put("odd/back\\slash", 2);
    put("odd/not utf8 \xff\xfe\x80", 3);
    put("odd/gr\xc3\xbc\xc3\x9f \xf0\x9f\x98\x80", 4);
    put("odd/...", 5);
    CHECK(symlink("/", at("odd/link to root")) == 0);
    CHECK(symlink("nothing", at("odd/link to nothing")) == 0);
    CHECK(symlink("link to itself", at("odd/link to itself")) == 0);
    CHECK(symlink(".", at("odd/link here")) == 0);
    CHECK(mkfifo(at("odd/pipe"), 0644) == 0);
    CHECK(link(at("odd/..."), at("odd/another name")) == 0);
    FILE *f = bd_fopen(at("odd/holes"), "wb");
    CHECK(f && ftruncate(fileno(f), 5 << 20) == 0);
    if (f) fclose(f);
    /* Not to be read, and to be read but not looked into. */
    dir("odd/shut");
    put("odd/shut/unseen", 1);
    dir("odd/names only/deeper");
    put("odd/names only/a", 1);
    put("odd/names only/b", 1);
    CHECK(chmod(at("odd/shut"), 0) == 0);
    CHECK(chmod(at("odd/names only"), 0444) == 0);
    /* Deeper than a path may be long. */
    char name[201];
    memset(name, 'n', 200);
    name[200] = '\0';
    dir("odd/long");
    int d = open(at("odd/long"), O_RDONLY | O_DIRECTORY);
    for (int i = 0; i < 24 && d >= 0; i++) {
        CHECK(mkdirat(d, name, 0755) == 0);
        int f2 = openat(d, "file", O_CREAT | O_WRONLY, 0644);
        if (f2 >= 0) close(f2);
        for (int k = 0; k < 40; k += 13) { /* some just reach the limit, some do not */
            char s[64];
            memset(s, 's', sizeof(s));
            s[1 + k] = '\0';
            f2 = openat(d, s, O_CREAT | O_WRONLY, 0644);
            if (f2 >= 0) close(f2);
        }
        int n = openat(d, name, O_RDONLY | O_DIRECTORY);
        close(d);
        d = n;
    }
    if (d >= 0) close(d);
}

static void odd_end(void)
{
    chmod(at("odd/shut"), 0755);
    chmod(at("odd/names only"), 0755);
}

static void remove_in(int parent, const char *name)
{
    int fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            if (unlinkat(fd, de->d_name, 0) != 0) remove_in(fd, de->d_name);
        }
        closedir(d);
    }
    unlinkat(parent, name, AT_REMOVEDIR);
}

static void clean(void)
{
    remove_in(AT_FDCWD, top);
    CHECK(access(top, F_OK) != 0);
}

#endif

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "compare") == 0) return same(argv[2], argv[2], NULL) ? 0 : 1;
    char temp[400];
    if (bd_temp_dir(temp, sizeof(temp)) != 0) return 1;
#ifdef _WIN32
    unsigned id = GetCurrentProcessId();
#else
    unsigned id = (unsigned)getpid();
    /* As root nothing is shut. */
    if (geteuid() == 0 && seteuid(65534) != 0) fprintf(stderr, "still root: folders shut to others are not tested\n");
#endif
    snprintf(top, sizeof(top), "%s%cbrodalf-walk-%u", temp, BD_SEP, id);

    dir("none");
    dir("one/two/three");
    put("one/two/three/x", 7);
    dir("deep");
    char p[1100];
    strcpy(p, "deep");
    for (int i = 0; i < 60; i++) {
        snprintf(p + strlen(p), sizeof(p) - strlen(p), "/level %d", i);
        if (strlen(top) + strlen(p) > 900) break;
        dir(p);
    }
    dir("many");
    for (int i = 0; i < 3000; i++) {
        snprintf(p, sizeof(p), "many/File %d%s", i * 7919 % 3000, i % 3 ? ".txt" : "");
        put(p, i % 5);
    }
    for (int i = 0; i < 90; i++) {
        snprintf(p, sizeof(p), "wide/d%d/%s", i, i % 4 ? "sub" : "skip");
        dir(p);
        for (int k = 0; k < i % 9; k++) {
            snprintf(p, sizeof(p), "wide/d%d/%s/f%d", i, i % 4 ? "sub" : "skip", k);
            put(p, k);
        }
    }
    odd_things();

    CHECK(same("everything", top, NULL));
    CHECK(same("folders left out", top, "skip"));
    CHECK(same("an empty folder", at("none"), NULL));
    CHECK(same("not there", at("nothing here"), NULL));
    CHECK(same("a file", at("one/two/three/x"), NULL));
    snprintf(p, sizeof(p), "%s//", at("one"));
    CHECK(same("a slash at the end", p, NULL));
    bd_test_walk_fail = "";
    CHECK(same("the top fails", at("wide"), NULL));
    bd_test_walk_fail = "d7";
    CHECK(same("a folder fails", at("wide"), NULL));
    bd_test_walk_fail = NULL;

    order_check c = {0};
    CHECK(bd_walk_folders(top, NULL, in_order, &c) == 0);
    CHECK(c.bad == 0 && c.folders > 200);
#ifndef _WIN32
    CHECK(c.errors >= (geteuid() ? 5 : 2)); /* shut, deeper than a path, looked at in vain */
#endif
    /* Left out by the filter: not opened, still told of as an entry. */
    bd_walk_opts o = {0};
    o.enter = not_named;
    o.enter_ctx = (void *)(size_t)"d13";
    o.threads = 4;
    order_check a = {0}, b = {0};
    CHECK(bd_walk_folders(at("wide"), NULL, in_order, &a) == 0);
    CHECK(bd_walk_folders(at("wide"), &o, in_order, &b) == 0);
    CHECK(a.folders == b.folders + 2 && a.bad == 0 && b.bad == 1); /* d13 is a folder with enter 0 */

    test_stop(at("wide"));
    test_open_file();
    test_churn();
#ifdef _WIN32
    test_half_name();
#endif
    CHECK((unsigned)bd_walk_media_of(top) <= BD_WALK_ON_NETWORK);
    CHECK(bd_walk_media_of(at("nothing here")) == BD_WALK_ON_UNKNOWN);
    odd_end();
    clean();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("walk ok\n");
    return 0;
}
