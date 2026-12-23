/* Tests for the smaller fixes that came out of the 0.9.0 reviews: the drive
 * status numbers, the mass-change warning, folders that cannot be read to
 * the end, stale working copies, saves during a long backup, nested backup
 * roots, FAT32 and big files, saves that change nothing, bit-rot results
 * that survive a reopen and the CSV export. Each test works in its own
 * folder under one temp folder, which is removed at the end. */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"
#include "test_spawn.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <sys/wait.h>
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

#define REQUIRE_OK(expr, cat)                                                  \
    do {                                                                       \
        bd_status _s = (expr);                                                 \
        if (_s != BD_OK) {                                                     \
            fprintf(stderr, "%s:%d: %s -> %s: %s\n", __FILE__, __LINE__, #expr, \
                    bd_status_name(_s), (cat) ? bd_catalog_error(cat) : bd_open_error()); \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static char top[1024];  /* the temp folder for the whole run */
static char base[1100]; /* the current test's folder inside it */

static char *at(const char *rel)
{
    static char buf[8][2048];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void begin(const char *name)
{
    snprintf(base, sizeof(base), "%s/%s", top, name);
    bd_mkdirs(base);
    printf("%s\n", name);
    fflush(stdout);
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

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

static int file_equals(const char *path, const char *text)
{
    FILE *f = bd_fopen(path, "rb");
    if (!f) return 0;
    char buf[256];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strcmp(buf, text) == 0;
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

/* A source folder with a few files, a catalog and a drive, in the current
 * test's folder. */
typedef struct { bd_catalog *cat; int64_t src, drive; } setup;

static setup make_setup(void)
{
    setup u;
    bd_mkdirs(at("src"));
    bd_mkdirs(at("drive"));
    REQUIRE_OK(bd_catalog_create(at("test.brodalf"), &u.cat), NULL);
    REQUIRE_OK(bd_source_add(u.cat, at("src"), &u.src), u.cat);
    REQUIRE_OK(bd_media_init(u.cat, at("drive"), "Drive", 0, &u.drive), u.cat);
    return u;
}

static void scan(bd_catalog *cat)
{
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
}

static bd_backup_stats backup(bd_catalog *cat, int64_t drive)
{
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    return bs;
}

/* Item 1: the drive's numbers put each live file in exactly one group. */
static void test_drive_status(void)
{
    begin("status");
    write_file(at("src/a.txt"), "first");
    write_file(at("src/b.txt"), "second");
    setup u = make_setup();
    scan(u.cat);
    backup(u.cat, u.drive);
    bd_media_status ms;
    REQUIRE_OK(bd_media_status_get(u.cat, u.drive, &ms), u.cat);
    CHECK(ms.files_current == 2 && ms.bytes_current == 11);
    CHECK(ms.files_behind == 0 && ms.files_not_here == 0);

    write_file(at("src/a.txt"), "first, changed");
    write_file(at("src/c.txt"), "third");
    scan(u.cat);
    REQUIRE_OK(bd_media_status_get(u.cat, u.drive, &ms), u.cat);
    CHECK(ms.files_current == 1 && ms.bytes_current == 6);
    CHECK(ms.files_behind == 1 && ms.bytes_behind == 14);
    CHECK(ms.files_not_here == 1 && ms.bytes_not_here == 5);
    bd_catalog_close(u.cat);
}

/* One drive's row, kept to compare: the full list's and the lookup's. */
typedef struct {
    int64_t want, id, copies, bytes_held, oldest_check_ms, oldest_unread_ms, total_bytes, lost_ms;
    int connected, encrypted, secondary, check_due, rows;
    char label[64], root[256], lost_why[16];
} media_snap;

static int snap_one(void *ctx, const bd_media_info *m)
{
    media_snap *s = ctx;
    s->rows++;
    if (s->want && m->media_id != s->want) return 0;
    s->id = m->media_id;
    s->copies = m->copies;
    s->bytes_held = m->bytes_held;
    s->oldest_check_ms = m->oldest_check_ms;
    s->oldest_unread_ms = m->oldest_unread_ms;
    s->total_bytes = m->total_bytes;
    s->lost_ms = m->lost_ms;
    s->connected = m->connected;
    s->encrypted = m->encrypted;
    s->secondary = m->secondary;
    s->check_due = m->check_due;
    snprintf(s->label, sizeof(s->label), "%s", m->label);
    snprintf(s->root, sizeof(s->root), "%s", m->last_root ? m->last_root : "");
    snprintf(s->lost_why, sizeof(s->lost_why), "%s", m->lost_why);
    return 0;
}

static int count_roots(void *ctx, const bd_source_info *i)
{
    (void)i;
    ++*(int64_t *)ctx;
    return 0;
}

/* One drive's row from bd_media_get is the full list's row for it; without
 * the totals only the sums over its copies are left out. The number of
 * roots is the length of the full list of roots. */
static void test_one_drive_and_root_count(void)
{
    begin("one-drive");
    write_file(at("src/a.txt"), "first");
    write_file(at("src/b.txt"), "second");
    setup u = make_setup();
    bd_mkdirs(at("other"));
    int64_t other;
    REQUIRE_OK(bd_media_init(u.cat, at("other"), "Other", 0, &other), u.cat);
    scan(u.cat);
    backup(u.cat, u.drive);
    REQUIRE_OK(bd_media_mark_lost(u.cat, other, "broken"), u.cat);

    int64_t ids[2] = {u.drive, other};
    for (int i = 0; i < 2; i++) {
        media_snap all = {.want = ids[i]}, one = {.want = ids[i]}, light = {.want = ids[i]};
        REQUIRE_OK(bd_list_media(u.cat, snap_one, &all), u.cat);
        REQUIRE_OK(bd_media_get(u.cat, ids[i], 1, snap_one, &one), u.cat);
        REQUIRE_OK(bd_media_get(u.cat, ids[i], 0, snap_one, &light), u.cat);
        CHECK(all.rows == 2 && one.rows == 1 && light.rows == 1);
        CHECK(one.id == ids[i] && light.id == ids[i]);
        CHECK(strcmp(one.label, all.label) == 0 && strcmp(light.label, all.label) == 0);
        CHECK(strcmp(one.root, all.root) == 0 && strcmp(light.root, all.root) == 0);
        CHECK(strcmp(one.lost_why, all.lost_why) == 0 && strcmp(light.lost_why, all.lost_why) == 0);
        CHECK(one.connected == all.connected && light.connected == all.connected);
        CHECK(one.encrypted == all.encrypted && light.encrypted == all.encrypted);
        CHECK(one.secondary == all.secondary && light.secondary == all.secondary);
        CHECK(one.total_bytes == all.total_bytes && light.total_bytes == all.total_bytes);
        CHECK(one.lost_ms == all.lost_ms && light.lost_ms == all.lost_ms);
        CHECK(one.copies == all.copies && one.bytes_held == all.bytes_held);
        CHECK(one.oldest_check_ms == all.oldest_check_ms && one.oldest_unread_ms == all.oldest_unread_ms);
        CHECK(one.check_due == all.check_due);
        CHECK(light.copies == 0 && light.bytes_held == 0 && light.oldest_check_ms == 0);
        CHECK(light.oldest_unread_ms == 0 && light.check_due == 0);
        media_snap every = {.want = ids[i]};
        REQUIRE_OK(bd_list_media_light(u.cat, snap_one, &every), u.cat);
        CHECK(every.rows == 2 && every.id == ids[i] && strcmp(every.label, all.label) == 0);
        CHECK(strcmp(every.root, all.root) == 0 && every.connected == all.connected && every.lost_ms == all.lost_ms);
        CHECK(every.copies == 0 && every.bytes_held == 0 && every.check_due == 0);
    }
    media_snap d = {.want = u.drive};
    REQUIRE_OK(bd_media_get(u.cat, u.drive, 1, snap_one, &d), u.cat);
    CHECK(d.copies == 2 && d.bytes_held == 11 && d.oldest_unread_ms > 0);
    media_snap lost = {.want = other}, none_yet = {0};
    REQUIRE_OK(bd_media_get(u.cat, other, 0, snap_one, &lost), u.cat);
    CHECK(lost.lost_ms > 0 && strcmp(lost.lost_why, "broken") == 0);

    /* Writing to the catalog moves the change count on; reading does not. */
    int64_t changes = bd_catalog_changes(u.cat);
    REQUIRE_OK(bd_list_media(u.cat, snap_one, &none_yet), u.cat);
    CHECK(bd_catalog_changes(u.cat) == changes);
    REQUIRE_OK(bd_media_found(u.cat, other), u.cat);
    CHECK(bd_catalog_changes(u.cat) > changes);

    media_snap none = {0};
    CHECK(bd_media_get(u.cat, other + 1000, 1, snap_one, &none) == BD_ERR_NOT_FOUND && none.rows == 0);
    CHECK(bd_media_get(u.cat, 0, 0, snap_one, &none) == BD_ERR_NOT_FOUND && none.rows == 0);

    int64_t listed = 0, counted = -1;
    REQUIRE_OK(bd_list_sources(u.cat, count_roots, &listed), u.cat);
    REQUIRE_OK(bd_count_sources(u.cat, &counted), u.cat);
    CHECK(listed == 1 && counted == 1);
    bd_mkdirs(at("src2"));
    int64_t src2;
    REQUIRE_OK(bd_source_add(u.cat, at("src2"), &src2), u.cat);
    listed = 0;
    REQUIRE_OK(bd_list_sources(u.cat, count_roots, &listed), u.cat);
    REQUIRE_OK(bd_count_sources(u.cat, &counted), u.cat);
    CHECK(listed == 2 && counted == 2);
    bd_catalog_close(u.cat);
}

static int sum_step_bytes(void *ctx, const bd_restore_step *st)
{
    *(int64_t *)ctx += st->bytes;
    return 0;
}

/* The window works out whether a restore fits from its own plan: the step
 * bytes of the plan and bd_free_space_at, which are what bd_restore_room
 * gives without planning again. */
static void test_restore_room_from_plan(void)
{
    begin("restore-room");
    write_file(at("src/a.txt"), "first");
    write_file(at("src/sub/b.txt"), "second file");
    setup u = make_setup();
    scan(u.cat);
    backup(u.cat, u.drive);
    bd_mkdirs(at("dest"));
    write_file(at("dest/a.txt"), "other"); /* in the way */
    for (int keep_both = 0; keep_both < 2; keep_both++) {
        bd_restore_opts ro;
        memset(&ro, 0, sizeof(ro));
        ro.keep_both = keep_both;
        int64_t steps = 0, need = -1, freeb = 0;
        bd_restore_counts rc;
        REQUIRE_OK(bd_restore_plan_counts(u.cat, 0, "", at("dest"), &ro, sum_step_bytes, &steps, &rc), u.cat);
        REQUIRE_OK(bd_restore_room(u.cat, 0, "", at("dest"), &ro, 0, &need, &freeb), u.cat);
        CHECK(steps == need);
        CHECK(keep_both ? need == 16 : need == 11);
        bd_test_free_bytes = 12345;
        REQUIRE_OK(bd_restore_room(u.cat, 0, "", at("dest"), &ro, 0, &need, &freeb), u.cat);
        CHECK(freeb == 12345 && bd_free_space_at(at("dest")) == 12345);
        bd_test_free_bytes = -1;
    }
    /* A folder not made yet: the free space of the nearest one above it. */
    CHECK(bd_free_space_at(at("dest/not/yet")) > 0);
    CHECK(bd_free_space_at(at("dest")) > 0);
    bd_catalog_close(u.cat);
}

static int count_changed(void *ctx, const bd_changed_info *c)
{
    int *n = ctx;
    n[0]++;
    if (c->deleted) n[1]++;
    return 0;
}

/* Item 2: the mass-change warning, for files encrypted in place and for
 * files encrypted to new names with the originals deleted. */
static void test_mass_change(void)
{
    char rel[64], text[64];
    for (int pass = 0; pass < 2; pass++) {
        begin(pass == 0 ? "mass-in-place" : "mass-rename");
        for (int i = 0; i < 60; i++) {
            snprintf(rel, sizeof(rel), "src/f%02d.txt", i);
            snprintf(text, sizeof(text), "file %d", i);
            write_file(at(rel), text);
        }
        setup u = make_setup();
        scan(u.cat);
        backup(u.cat, u.drive);
        bd_backup_preview_info pv;
        REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
        CHECK(pv.files_held == 60 && pv.held_changed == 0 && !pv.mass_change);

        /* 20 of the 60 files, a third. */
        for (int i = 0; i < 20; i++) {
            snprintf(text, sizeof(text), "encrypted %d", i);
            if (pass == 0) {
                snprintf(rel, sizeof(rel), "src/f%02d.txt", i);
                write_file(at(rel), text);
            } else {
                snprintf(rel, sizeof(rel), "src/f%02d.txt.locked", i);
                write_file(at(rel), text);
                snprintf(rel, sizeof(rel), "src/f%02d.txt", i);
                CHECK(bd_remove(at(rel)) == 0);
            }
        }
        scan(u.cat);
        REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
        CHECK(pv.files_held == 60);
        CHECK(pv.held_changed == 20);
        CHECK(pv.held_deleted == (pass == 0 ? 0 : 20)); /* renamed away: the old names are gone from the folder */
        CHECK(pv.mass_change);
        int n[2] = {0, 0};
        REQUIRE_OK(bd_list_changed_on_media(u.cat, u.drive, count_changed, n), u.cat);
        CHECK(n[0] == 20);
        CHECK(n[1] == (pass == 0 ? 0 : 20));

        if (pass == 1) {
            /* Once the user has seen the deleted files they no longer count. */
            REQUIRE_OK(bd_deleted_ack(u.cat, 0), u.cat);
            REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
            CHECK(pv.files_held == 40 && pv.held_changed == 0 && !pv.mass_change);
        }
        bd_catalog_close(u.cat);
    }
}

/* Item 3: a folder that cannot be read to the end is reported, and what it
 * did not list is not marked deleted. */
static void test_walk_error(void)
{
    begin("walk-error");
    write_file(at("src/keep/a.txt"), "a");
    write_file(at("src/keep/b.txt"), "b");
    write_file(at("src/keep/c.txt"), "c");
    write_file(at("src/other.txt"), "d");
    setup u = make_setup();
    scan(u.cat);
    backup(u.cat, u.drive);

    bd_test_walk_fail = "keep";
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    bd_test_walk_fail = NULL;
    CHECK(ss.errors >= 1);
    CHECK(ss.files_deleted == 0);
    int64_t deleted = -1;
    REQUIRE_OK(bd_list_deleted(u.cat, 0, 0, NULL, NULL, &deleted), u.cat);
    CHECK(deleted == 0);

    /* Read in full again: still nothing deleted. */
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    CHECK(ss.errors == 0 && ss.files_deleted == 0);
    bd_catalog_close(u.cat);
}

/* U212: a root at the top of a disk (D:\ or /): the walk reports the
 * folder it could not read as D:\\Photos\* or //Photos, and it is
 * still the folder Photos, so nothing under it is marked deleted. */
static void test_walk_error_disk_top(void)
{
    begin("walk-error-disk-top");
    static const char *cases[][3] = {
        {"/", "//Photos", "Photos"},
        {"/", "//Photos/2024", "Photos/2024"},
        {"/", "/", ""},
        {"D:\\", "D:\\\\Photos\\*", "Photos"},
        {"D:\\", "D:\\\\*", ""},
        {"D:\\", "D:\\\\Photos\\2024\\*", "Photos/2024"},
        {"D:\\r", "D:\\r\\sub\\*", "sub"},
        {"/r", "/r/sub", "sub"},
        {"/r/", "/r/sub", "sub"},
        {"/r", "/r", ""},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char *rel = bd_scan_failed_rel(cases[i][0], cases[i][1]);
        if (!rel || strcmp(rel, cases[i][2]) != 0) {
            fprintf(stderr, "  root %s, path %s: got \"%s\", expected \"%s\"\n", cases[i][0], cases[i][1],
                    rel ? rel : "(null)", cases[i][2]);
            CHECK(0);
        }
        free(rel);
    }
}

static int count_files(void *ctx, const char *rel, const bd_stat_t *st)
{
    (*(int *)ctx)++;
    return st->is_dir ? BD_WALK_SKIP : 0;
}

#ifdef _WIN32
/* The temp folder the catalogs see, as GetTempPath reads it. */
static wchar_t saved_tmp[2][1100];
static int had_tmp[2];

static void use_temp_folder(const char *dir)
{
    const wchar_t *names[2] = {L"TMP", L"TEMP"};
    wchar_t w[1100];
    MultiByteToWideChar(CP_UTF8, 0, dir, -1, w, 1100);
    for (wchar_t *q = w; *q; q++) if (*q == L'/') *q = L'\\';
    for (int i = 0; i < 2; i++) {
        had_tmp[i] = GetEnvironmentVariableW(names[i], saved_tmp[i], 1100) > 0;
        SetEnvironmentVariableW(names[i], w);
    }
}

static void restore_temp_folder(void)
{
    const wchar_t *names[2] = {L"TMP", L"TEMP"};
    for (int i = 0; i < 2; i++) SetEnvironmentVariableW(names[i], had_tmp[i] ? saved_tmp[i] : NULL);
}

/* A second copy of this program holding marker open as a running BRODALF
 * holds its own, until it is ended. NULL if it did not get that far. */
static HANDLE hold_marker(const char *marker, const char *ready)
{
    char *args = bd_sprintf("--hold-marker \"%s\" \"%s\"", marker, ready);
    HANDLE h = args ? spawn_self(args) : NULL;
    free(args);
    if (h && wait_ready(h, ready, 30000) != 0) {
        fprintf(stderr, "  the copy holding %s did not start\n", marker);
        end_child(h);
        h = NULL;
    }
    return h;
}

/* That copy: holds the marker the way bd_catalog_create does, and waits to
 * be ended. */
static int hold_marker_child(const char *marker, const char *ready)
{
    void *h = NULL;
    if (bd_work_owner_begin(marker, &h) != 0) return 2;
    child_ready(ready, 0);
    Sleep(120000);
    return 3; /* never ended: the parent stopped waiting */
}
#endif

/* Item 4: working copies left by a BRODALF that is gone are removed when a
 * catalog is opened; those of a running one, those without a marker (made
 * by 0.9.0) and anything not named like a working copy stay. */
static void test_stale_work_files(void)
{
    begin("stale");
    bd_mkdirs(at("tmp"));
#ifndef _WIN32
    const char *was = getenv("TMPDIR");
    char *saved = was ? bd_strdup(was) : NULL;
    setenv("TMPDIR", at("tmp"), 1);

    pid_t child = fork();
    if (child == 0) _exit(0);
    waitpid(child, NULL, 0);
    char dead[32], live[32];
    snprintf(dead, sizeof(dead), "%ld\n", (long)child);
    snprintf(live, sizeof(live), "%ld\n", (long)getpid());
#endif

    const char *gone = "tmp/brodalf-11111111-1111-4111-8111-111111111111.db";
    const char *running = "tmp/brodalf-22222222-2222-4222-8222-222222222222.db";
    const char *unknown = "tmp/brodalf-33333333-3333-4333-8333-333333333333.db";
    const char *lone = "tmp/brodalf-44444444-4444-4444-8444-444444444444.db";
    char p[256];
    const char *parts[] = {"", "-wal", "-shm", ".snapshot"};
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof(p), "%s%s", gone, parts[i]);
        write_file(at(p), "x");
        snprintf(p, sizeof(p), "%s%s", running, parts[i]);
        write_file(at(p), "x");
        snprintf(p, sizeof(p), "%s%s", unknown, parts[i]);
        write_file(at(p), "x");
    }
#ifdef _WIN32
    /* Windows tells whose a marker is by who holds it open: a running
     * BRODALF holds its own for as long as it runs, and Windows closes it
     * when that BRODALF ends, however it ends. Two copies of this program
     * stand in: one ended the way a crash ends it, one still running. */
    snprintf(p, sizeof(p), "%s.owner", gone);
    HANDLE dead_one = hold_marker(at(p), at("dead.ready"));
    CHECK(dead_one != NULL);
    end_child(dead_one);
    CHECK(exists(at(p))); /* left behind, as after a crash */
    snprintf(p, sizeof(p), "%s.owner", running);
    HANDLE live_one = hold_marker(at(p), at("live.ready"));
    CHECK(live_one != NULL);
    snprintf(p, sizeof(p), "%s.owner", lone);
    write_file(at(p), "1\n");
    use_temp_folder(at("tmp"));
#else
    snprintf(p, sizeof(p), "%s.owner", gone);
    write_file(at(p), dead);
    snprintf(p, sizeof(p), "%s.owner", running);
    write_file(at(p), live);
    snprintf(p, sizeof(p), "%s.owner", lone);
    write_file(at(p), dead);
#endif
    /* Not BRODALF's names, whatever is beside them. */
    const char *others[] = {"tmp/brodalf-11111111-1111-4111-8111-111111111111.dbx",
                            "tmp/brodalf-11111111-1111-4111-8111-111111111111.db.old",
                            "tmp/brodalf-1111111-1111-4111-8111-1111111111111.db",
                            "tmp/brodalf-AAAAAAAA-1111-4111-8111-111111111111.db",
                            "tmp/brodalf-test.db", "tmp/other.db"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) write_file(at(others[i]), "x");
    bd_mkdirs(at("tmp/brodalf-55555555-5555-4555-8555-555555555555.db-wal"));

    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("test.brodalf"), &cat), NULL);
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof(p), "%s%s", gone, parts[i]);
        CHECK(!exists(at(p)));
        snprintf(p, sizeof(p), "%s%s", running, parts[i]);
        CHECK(exists(at(p)));
        snprintf(p, sizeof(p), "%s%s", unknown, parts[i]);
        CHECK(exists(at(p)));
    }
    snprintf(p, sizeof(p), "%s.owner", gone);
    CHECK(!exists(at(p)));
    snprintf(p, sizeof(p), "%s.owner", running);
    CHECK(exists(at(p)));
    snprintf(p, sizeof(p), "%s.owner", lone);
    CHECK(!exists(at(p)));
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) CHECK(exists(at(others[i])));
    CHECK(exists(at("tmp/brodalf-55555555-5555-4555-8555-555555555555.db-wal")));

    /* This catalog's own working copy and marker are there while it is
     * open, and gone once it is closed. */
    int open_n = 0, closed_n = 0;
    bd_walk(at("tmp"), count_files, NULL, &open_n);
    bd_catalog_close(cat);
    bd_walk(at("tmp"), count_files, NULL, &closed_n);
    CHECK(open_n >= closed_n + 2);
    CHECK(closed_n == 5 + 4 + (int)(sizeof(others) / sizeof(others[0])) + 1);

#ifdef _WIN32
    restore_temp_folder();
    end_child(live_one);
#else
    if (saved) setenv("TMPDIR", saved, 1);
    else unsetenv("TMPDIR");
    free(saved);
#endif
}

static int64_t file_mtime(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0 ? st.mtime_ns : -1;
}

/* Item 8: a save with nothing to save leaves the file and the revision
 * alone; every kind of change still gets saved. */
static void test_save_only_changes(void)
{
    begin("save");
    bd_mkdirs(at("src"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("test.brodalf"), &cat), NULL);
    int64_t rev = bd_catalog_revision(cat), t = file_mtime(at("test.brodalf"));
    CHECK(rev >= 1 && t > 0);
    CHECK(!bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev && file_mtime(at("test.brodalf")) == t);

    /* A change through the API. */
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("src"), &src), cat);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev + 1);
    rev++;

    /* Only the session's TEMP tables: nothing to save. */
    CHECK(bd_exec(cat, "INSERT INTO temp.missing_sources(source_id) VALUES(1); DELETE FROM temp.missing_sources") == 0);
    CHECK(!bd_catalog_unsaved(cat));

    /* A DELETE without WHERE on a table no foreign key involves, which
     * SQLite runs without the update hook. */
    CHECK(bd_exec(cat, "INSERT INTO settings VALUES('test_a', '1'), ('test_b', '2')") == 0);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == ++rev);
    CHECK(bd_exec(cat, "DELETE FROM settings") == 0);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == ++rev);

    /* A schema change. */
    CHECK(bd_exec(cat, "CREATE INDEX IF NOT EXISTS test_only ON space_log(event)") == 0);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == ++rev);
    CHECK(bd_exec(cat, "DROP INDEX test_only") == 0);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == ++rev);

    /* A change kept outside the database. */
    bd_catalog_mark_changed(cat);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == ++rev);

    /* A save that fails leaves the change unsaved for the next one. */
    CHECK(bd_exec(cat, "INSERT INTO settings VALUES('test_only', '1')") == 0);
    bd_mkdirs(at("test.brodalf.saving"));
    CHECK(bd_catalog_save(cat) != BD_OK);
    bd_rmdir_empty(at("test.brodalf.saving"));
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!bd_catalog_unsaved(cat));
    rev = bd_catalog_revision(cat);

    /* The file gone: written again. */
    CHECK(bd_remove(at("test.brodalf")) == 0);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(exists(at("test.brodalf")) && bd_catalog_revision(cat) == ++rev);
    bd_catalog_close(cat);

    /* Opened and saved with nothing changed: the same file. */
    t = file_mtime(at("test.brodalf"));
    REQUIRE_OK(bd_catalog_open(at("test.brodalf"), &cat), NULL);
    CHECK(!bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev && file_mtime(at("test.brodalf")) == t);
    /* The setting written before the failed save is in the file. */
    char v[8] = "";
    CHECK(bd_setting_get(cat, "test_only", v, sizeof(v)) && strcmp(v, "1") == 0);
    bd_catalog_close(cat);
}

static void copy_file(const char *from, const char *to)
{
    FILE *in = bd_fopen(from, "rb"), *out = bd_fopen(to, "wb");
    if (!in || !out) { fprintf(stderr, "cannot copy %s\n", from); exit(1); }
    char buf[8192];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), in)) > 0;) fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
}

typedef struct { const char *part; int n; } part_count;

static int count_part(void *ctx, const char *rel, const bd_stat_t *st)
{
    part_count *c = ctx;
    if (st->is_file && strstr(rel, c->part)) c->n++;
    return 0;
}

static int files_under(const char *dir, const char *part)
{
    part_count c = {part, 0};
    bd_walk(dir, count_part, NULL, &c);
    return c.n;
}

/* Item 5: a copy put under .versions by a backup whose catalog was never
 * saved is recorded by the next backup instead of copied again. */
static void test_adopt_alongside(void)
{
    begin("adopt");
    write_file(at("src/a.txt"), "one");
    setup u = make_setup();
    scan(u.cat);
    CHECK(backup(u.cat, u.drive).files_copied == 1);
    write_file(at("src/a.txt"), "two, a bit longer");
    scan(u.cat);
    REQUIRE_OK(bd_catalog_save(u.cat), u.cat);
    copy_file(at("test.brodalf"), at("before.brodalf"));
    CHECK(backup(u.cat, u.drive).files_copied == 1);
    CHECK(files_under(at("drive"), "/.versions/") == 1);
    bd_catalog_close(u.cat);

    /* What that backup recorded is lost, as after a crash. */
    copy_file(at("before.brodalf"), at("test.brodalf"));
    REQUIRE_OK(bd_catalog_open(at("test.brodalf"), &u.cat), NULL);
    REQUIRE_OK(bd_media_connect(u.cat, at("drive"), &u.drive, quiet, NULL), u.cat);
    bd_backup_stats bs = backup(u.cat, u.drive);
    CHECK(bs.files_copied == 0 && bs.files_already_there == 1 && bs.files_failed == 0);
    CHECK(files_under(at("drive"), "/.versions/") == 1);
    bd_media_status ms;
    REQUIRE_OK(bd_media_status_get(u.cat, u.drive, &ms), u.cat);
    CHECK(ms.files_current == 1 && ms.old_versions == 1);

    /* A file there with other contents is left alone: the next version
     * goes beside it. */
    write_file(at("src/a.txt"), "three, longer again");
    scan(u.cat);
    REQUIRE_OK(bd_catalog_save(u.cat), u.cat);
    bd_catalog_close(u.cat);
    copy_file(at("test.brodalf"), at("before.brodalf"));
    REQUIRE_OK(bd_catalog_open(at("test.brodalf"), &u.cat), NULL);
    REQUIRE_OK(bd_media_connect(u.cat, at("drive"), &u.drive, quiet, NULL), u.cat);
    CHECK(backup(u.cat, u.drive).files_copied == 1);
    bd_catalog_close(u.cat);
    copy_file(at("before.brodalf"), at("test.brodalf"));
    /* Spoil the unrecorded copy: it no longer matches the version. */
    char rel[1200];
    REQUIRE_OK(bd_catalog_open(at("test.brodalf"), &u.cat), NULL);
    snprintf(rel, sizeof(rel), "drive/BRODALF/%s/.versions/src/a.v3.txt", bd_catalog_uuid(u.cat));
    if (exists(at(rel))) write_file(at(rel), "something else entirely");
    else CHECK(!"the copy of version 3 is where it was expected");
    REQUIRE_OK(bd_media_connect(u.cat, at("drive"), &u.drive, quiet, NULL), u.cat);
    bs = backup(u.cat, u.drive);
    CHECK(bs.files_copied == 1 && bs.files_already_there == 0);
    CHECK(files_under(at("drive"), "/.versions/") == 3);
    bd_catalog_close(u.cat);
}

typedef struct { bd_catalog *cat; int saves; } save_watch;

static void stop_after_save(void *ctx, const char *msg)
{
    save_watch *w = ctx;
    if (strncmp(msg, "catalog saved", 13) == 0 && ++w->saves == 1) bd_catalog_cancel(w->cat);
}

/* Item 5: a long backup saves the catalog between batches, so what it
 * copied before it was cut short is in the file. */
static void test_periodic_save(void)
{
    begin("periodic");
    char rel[64];
    for (int i = 0; i < 600; i++) {
        snprintf(rel, sizeof(rel), "src/f%03d.txt", i);
        write_file(at(rel), rel);
    }
    setup u = make_setup();
    scan(u.cat);
    REQUIRE_OK(bd_catalog_save(u.cat), u.cat);
    bd_test_save_every_ms = 1;
    bd_test_group_files = 256;
    save_watch w = {u.cat, 0};
    bd_backup_stats bs;
    CHECK(bd_backup(u.cat, u.drive, 0, &bs, stop_after_save, &w) == BD_ERR_CANCELLED);
    bd_test_save_every_ms = 0;
    CHECK(w.saves == 1);
    CHECK(bs.files_copied == 256);
    /* Closed without a save, as if BRODALF had ended there. */
    bd_catalog_close(u.cat);
    REQUIRE_OK(bd_catalog_open(at("test.brodalf"), &u.cat), NULL);
    bd_media_status ms;
    REQUIRE_OK(bd_media_status_get(u.cat, u.drive, &ms), u.cat);
    CHECK(ms.files_current == 256 && ms.files_not_here == 600 - 256);
    CHECK(strcmp(ms.last_backup_status, "stopped") == 0 && ms.last_backup_files == 256);
    /* The rest is copied by the next backup, nothing twice. */
    REQUIRE_OK(bd_media_connect(u.cat, at("drive"), &u.drive, quiet, NULL), u.cat);
    bs = backup(u.cat, u.drive);
    CHECK(bs.files_copied == 600 - 256 && bs.files_failed == 0);
    CHECK(files_under(at("drive"), "/.versions/") == 0);
    bd_catalog_close(u.cat);
    bd_test_group_files = 0;
}

/* Item 6: a backup root inside another, or holding one, is refused with a
 * message naming the root in the way. */
static void test_nested_roots(void)
{
    begin("nested");
    bd_mkdirs(at("src/A/B/C"));
    bd_mkdirs(at("src/AB"));
    bd_mkdirs(at("src/Case/sub"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("test.brodalf"), &cat), NULL);
    int64_t a = 0, id = 0;
    REQUIRE_OK(bd_source_add(cat, at("src/A"), &a), cat);

    CHECK(bd_source_add(cat, at("src/A/B"), &id) == BD_ERR_EXISTS);
    CHECK(strstr(bd_catalog_error(cat), at("src/A")) != NULL);
    CHECK(strstr(bd_catalog_error(cat), "inside") != NULL);
    CHECK(bd_source_add(cat, at("src/A/B/C/"), &id) == BD_ERR_EXISTS);
    CHECK(bd_source_add(cat, at("src"), &id) == BD_ERR_EXISTS);
    CHECK(strstr(bd_catalog_error(cat), at("src/A")) != NULL);
    CHECK(strstr(bd_catalog_error(cat), "holds") != NULL);
    CHECK(bd_source_add(cat, at("src/A/B/../../A/B"), &id) == BD_ERR_EXISTS);

    /* The same folder spelled another way is the same root. */
    id = 0;
    REQUIRE_OK(bd_source_add(cat, at("src/A/"), &id), cat);
    CHECK(id == a);
    id = 0;
    REQUIRE_OK(bd_source_add(cat, at("src//A/./B/.."), &id), cat);
    CHECK(id == a);

    /* A name that only starts the same is another folder. */
    int64_t ab = 0;
    REQUIRE_OK(bd_source_add(cat, at("src/AB"), &ab), cat);
    CHECK(ab != 0 && ab != a);

    /* Where names ignore case (Windows), so does the comparison. */
    int64_t c = 0;
    REQUIRE_OK(bd_source_add(cat, at("src/Case"), &c), cat);
    bd_test_fold_case = 1;
    CHECK(bd_source_add(cat, at("src/Case/sub"), &id) == BD_ERR_EXISTS);
    char upper[1200];
    snprintf(upper, sizeof(upper), "%s/src/CASE", base);
    bd_mkdirs(upper);
    id = 0;
    REQUIRE_OK(bd_source_add(cat, upper, &id), cat);
    CHECK(id == c);
    bd_test_fold_case = 0;

    /* A stopped root counts too (U119): a folder inside it is not added,
     * as the stopped root could not start again after. */
    REQUIRE_OK(bd_source_set_active(cat, a, 0), cat);
    int64_t b = 0;
    CHECK(bd_source_add(cat, at("src/A/B"), &b) == BD_ERR_EXISTS);
    CHECK(strstr(bd_catalog_error(cat), at("src/A")) != NULL && strstr(bd_catalog_error(cat), "stopped") != NULL);
    /* One added that way before: the stopped root cannot start again while
     * the root inside it is backed up. */
    char sql[1400];
    snprintf(sql, sizeof(sql), "INSERT INTO sources(path, name, added_ms) VALUES('%s', 'B', 0)", at("src/A/B"));
    CHECK(sqlite3_exec(cat->db, sql, NULL, NULL, NULL) == SQLITE_OK);
    b = sqlite3_last_insert_rowid(cat->db);
    CHECK(b != a);
    CHECK(bd_source_set_active(cat, a, 1) == BD_ERR_EXISTS);
    CHECK(strstr(bd_catalog_error(cat), at("src/A/B")) != NULL);
    REQUIRE_OK(bd_source_set_active(cat, b, 0), cat);
    REQUIRE_OK(bd_source_set_active(cat, a, 1), cat);
    bd_catalog_close(cat);
}

static int note_too_big(void *ctx, const bd_pending_info *p)
{
    int *n = ctx;
    n[0]++;
    if (p->too_big) n[1]++;
    return 0;
}

/* Item 7: on a FAT32 drive, files of 4 GiB or more are planned out of the
 * preview and the backup up front, with the reason. The limit is made
 * small for the test. */
static void test_fat32(void)
{
    begin("fat32");
    char big[2001];
    memset(big, 'x', 2000);
    big[2000] = '\0';
    write_file(at("src/small.txt"), "small");
    write_file(at("src/big.bin"), big);
    setup u = make_setup();
    scan(u.cat);
    bd_test_fs_name = "FAT32";
    bd_test_fat_limit = 1000;

    bd_backup_preview_info pv;
    REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
    CHECK(pv.files_to_copy == 2 && pv.files_too_big == 1 && pv.bytes_too_big == 2000);
    CHECK(pv.too_big_why && strcmp(pv.too_big_why, BD_WHY_FAT32) == 0);
    CHECK(pv.bytes_short >= 2000);
    int n[2] = {0, 0};
    REQUIRE_OK(bd_list_pending(u.cat, u.drive, 0, note_too_big, n, NULL), u.cat);
    CHECK(n[0] == 2 && n[1] == 1);

    bd_backup_stats bs = backup(u.cat, u.drive);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    CHECK(bs.files_no_room == 1 && bs.bytes_no_room == 2000);
    CHECK(bs.files_too_big == 1 && bs.bytes_too_big == 2000);
    CHECK(bs.too_big_why && strcmp(bs.too_big_why, BD_WHY_FAT32) == 0);
    REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
    CHECK(pv.files_to_copy == 1 && pv.files_too_big == 1);

    /* Unplugged: the file system as last seen. */
    bd_test_fs_name = NULL;
    char sql[160];
    snprintf(sql, sizeof(sql), "INSERT OR REPLACE INTO media_hardware(media_id, read_ms, filesystem) VALUES(%lld, 1, 'FAT32')",
             (long long)u.drive);
    CHECK(bd_exec(u.cat, sql) == 0);
    bd_media_disconnect(u.cat, u.drive);
    REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
    CHECK(pv.files_to_copy == 1 && pv.files_too_big == 1 && pv.too_big_why != NULL);

    /* exFAT holds it. */
    REQUIRE_OK(bd_media_connect(u.cat, at("drive"), &u.drive, quiet, NULL), u.cat);
    bd_test_fs_name = "exFAT";
    REQUIRE_OK(bd_backup_preview(u.cat, u.drive, 0, &pv), u.cat);
    CHECK(pv.files_to_copy == 1 && pv.files_too_big == 0 && pv.too_big_why == NULL && pv.bytes_short == 0);
    bs = backup(u.cat, u.drive);
    CHECK(bs.files_copied == 1 && bs.files_no_room == 0 && bs.files_too_big == 0 && bs.too_big_why == NULL);
    bd_test_fs_name = NULL;
    bd_test_fat_limit = 0;
    bd_catalog_close(u.cat);
}

typedef struct { int n; int64_t node_id, found_ms; char rel[256]; } damaged_seen;

static int note_damaged(void *ctx, const bd_damaged_info *d)
{
    damaged_seen *l = ctx;
    if (!l->n++) {
        l->node_id = d->node_id;
        l->found_ms = d->found_ms;
        snprintf(l->rel, sizeof(l->rel), "%s", d->rel_path);
    }
    return 0;
}

static damaged_seen list_damaged(bd_catalog *cat)
{
    damaged_seen l;
    memset(&l, 0, sizeof(l));
    REQUIRE_OK(bd_list_damaged(cat, note_damaged, &l), cat);
    return l;
}

/* Write a file again with the same size and modified time, as bit rot (or
 * a restore that keeps the time) would. */
static void rewrite_keeping_time(const char *path, const char *text)
{
    bd_stat_t st;
    CHECK(bd_stat(path, &st) == 0);
    FILE *f = bd_fopen(path, "r+b");
    CHECK(f != NULL);
    if (!f) return;
    fputs(text, f);
    fflush(f);
    CHECK(bd_set_mtime(f, st.mtime_ns) == 0);
    fclose(f);
    bd_stat_t after;
    CHECK(bd_stat(path, &after) == 0 && after.size == st.size && after.mtime_ns == st.mtime_ns);
}

/* Its modified time an hour back, as a file read long after it was last
 * modified: with no change time, one read within its file system's time
 * step of being modified is read again at the next scan, as changed. */
static void age_file(const char *path)
{
    FILE *f = bd_fopen(path, "r+b");
    CHECK(f && bd_set_mtime(f, (bd_now_ms() - 3600 * 1000) * 1000000) == 0);
    if (f) fclose(f);
}

static int bitrot_scan(bd_catalog *cat)
{
    bd_scan_opts so = {1};
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan_ex(cat, &so, &ss, quiet, NULL), cat);
    return (int)ss.files_damaged;
}

static bd_catalog *reopen(bd_catalog *cat)
{
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("test.brodalf"), &cat), NULL);
    return cat;
}

static int count_damaged_conflict(void *ctx, const bd_conflict_info *c)
{
    int *n = ctx;
    n[0]++;
    if (c->damaged) n[1]++;
    return 0;
}

/* Item 10: what a bit-rot scan finds is kept in the catalog until the
 * user accepts it or a scan finds the file right again. */
static void test_bitrot_kept(void)
{
    begin("bitrot");
    bd_test_no_change_time = 1; /* bit rot leaves the change time as it was */
    write_file(at("src/a.txt"), "alpha alpha");
    write_file(at("src/b.txt"), "beta beta");
    age_file(at("src/a.txt"));
    age_file(at("src/b.txt"));
    setup u = make_setup();
    scan(u.cat);
    backup(u.cat, u.drive);
    int64_t last_ms = -1, last_read = -1;
    REQUIRE_OK(bd_last_bitrot_scan(u.cat, &last_ms, &last_read), u.cat);
    CHECK(last_ms == 0 && last_read == 0); /* a plain scan is no check for damage */

    rewrite_keeping_time(at("src/a.txt"), "alpha ALPHA");
    CHECK(bitrot_scan(u.cat) == 1);
    REQUIRE_OK(bd_last_bitrot_scan(u.cat, &last_ms, &last_read), u.cat);
    CHECK(last_ms > 0 && last_read == 2);
    damaged_seen l = list_damaged(u.cat);
    CHECK(l.n == 1 && strcmp(l.rel, "a.txt") == 0 && l.found_ms > 0);
    int64_t first_found = l.found_ms;
    /* Restored in place, the damaged file is in the way, and the list of
     * files left alone says it is the damaged one (critique 0.21.0, 13). */
    {
        bd_restore_opts ro;
        memset(&ro, 0, sizeof(ro));
        bd_restore_stats rs;
        REQUIRE_OK(bd_restore_ex(u.cat, u.src, NULL, at("src"), &ro, &rs, quiet, NULL), u.cat);
        CHECK(rs.files_conflict == 1 && rs.files_restored == 0);
        int dmg[2] = {0, 0};
        REQUIRE_OK(bd_list_restore_conflicts(u.cat, count_damaged_conflict, dmg), u.cat);
        CHECK(dmg[0] == 1 && dmg[1] == 1);
    }

    /* Still listed after closing and opening again, and after a plain scan
     * (which does not read files whose size and time are unchanged). */
    u.cat = reopen(u.cat);
    l = list_damaged(u.cat);
    CHECK(l.n == 1 && strcmp(l.rel, "a.txt") == 0 && l.found_ms == first_found);
    scan(u.cat);
    CHECK(list_damaged(u.cat).n == 1);
    /* Found again as it was: still the first time it was found. */
    CHECK(bitrot_scan(u.cat) == 1);
    l = list_damaged(u.cat);
    CHECK(l.n == 1 && l.found_ms == first_found);

    /* Put right (restored with its time): the next bit-rot scan clears it. */
    rewrite_keeping_time(at("src/a.txt"), "alpha alpha");
    CHECK(bitrot_scan(u.cat) == 0);
    CHECK(list_damaged(u.cat).n == 0);
    u.cat = reopen(u.cat);
    CHECK(list_damaged(u.cat).n == 0);

    /* Accepted as changed on purpose: a new version, and no longer listed,
     * also after a reopen. */
    rewrite_keeping_time(at("src/a.txt"), "alpha OMEGA");
    CHECK(bitrot_scan(u.cat) == 1);
    l = list_damaged(u.cat);
    CHECK(l.n == 1);
    REQUIRE_OK(bd_damaged_accept(u.cat, l.node_id), u.cat);
    CHECK(list_damaged(u.cat).n == 0);
    CHECK(bd_damaged_accept(u.cat, l.node_id) == BD_ERR_NOT_FOUND);
    u.cat = reopen(u.cat);
    CHECK(list_damaged(u.cat).n == 0);
    CHECK(bitrot_scan(u.cat) == 0);

    /* Changed again in the ordinary way (a new time): the scan records it
     * as a new version, and the damage found before no longer stands. */
    rewrite_keeping_time(at("src/b.txt"), "beta BETA");
    CHECK(bitrot_scan(u.cat) == 1);
    CHECK(list_damaged(u.cat).n == 1);
    write_file(at("src/b.txt"), "beta, rewritten on purpose");
    age_file(at("src/b.txt"));
    scan(u.cat);
    CHECK(list_damaged(u.cat).n == 0);

    /* Gone from its folder: not listed (the catalog keeps the file). */
    rewrite_keeping_time(at("src/b.txt"), "BETA, rewritten on purpose");
    CHECK(bitrot_scan(u.cat) == 1);
    bd_remove(at("src/b.txt"));
    scan(u.cat);
    CHECK(list_damaged(u.cat).n == 0);
    bd_catalog_close(u.cat);
    bd_test_no_change_time = 0;
}

/* U199 (0.23.0 full pass): a file a bit-rot scan found damaged, then
 * renamed (or its folder renamed) before it was put right, is still listed
 * as damaged under its new name, keeps its history, and its damaged
 * contents are not backed up as a new good file. */
static void test_bitrot_renamed(void)
{
    begin("bitrot-renamed");
    bd_test_no_change_time = 1;
    write_file(at("src/docs/thesis.txt"), "a good thesis, written with care");
    write_file(at("src/docs/notes.txt"), "notes to go with it");
    age_file(at("src/docs/thesis.txt"));
    age_file(at("src/docs/notes.txt"));
    setup u = make_setup();
    scan(u.cat);
    backup(u.cat, u.drive);
    rewrite_keeping_time(at("src/docs/thesis.txt"), "a g00d thesis");
    CHECK(bitrot_scan(u.cat) == 1);
    CHECK(list_damaged(u.cat).n == 1);
    /* The file renamed. */
    CHECK(rename(at("src/docs/thesis.txt"), at("src/docs/thesis-final.txt")) == 0);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    CHECK(ss.files_moved == 1 && ss.files_new == 0 && ss.files_deleted == 0);
    damaged_seen l = list_damaged(u.cat);
    CHECK(l.n == 1 && strcmp(l.rel, "docs/thesis-final.txt") == 0);
    CHECK(bitrot_scan(u.cat) == 1);
    CHECK(list_damaged(u.cat).n == 1);
    /* Its folder renamed. */
    CHECK(rename(at("src/docs"), at("src/docs-2026")) == 0);
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    CHECK(ss.files_moved == 2 && ss.files_new == 0);
    l = list_damaged(u.cat);
    CHECK(l.n == 1 && strcmp(l.rel, "docs-2026/thesis-final.txt") == 0);
    /* Nothing to copy: the version on record is the good one, on the drive. */
    bd_backup_stats bs = backup(u.cat, u.drive);
    CHECK(bs.files_copied == 0);
    bd_catalog_close(u.cat);
    bd_test_no_change_time = 0;
}

/* U227: Leave out on a name that ends in a space leaves out that file,
 * not the one without the space, and a second time changes nothing. */
static void test_leave_out_space(void)
{
#ifndef _WIN32
    begin("leave-out-space");
    write_file(at("src/a"), "without");
    write_file(at("src/a "), "with a space");
    write_file(at("src/b /c "), "in a folder with a space");
    setup u = make_setup();
    scan(u.cat);
    int64_t node = 0, dir = 0;
    REQUIRE_OK(bd_find_node(u.cat, u.src, "a ", &node), u.cat);
    REQUIRE_OK(bd_leave_out(u.cat, node), u.cat);
    char *list = bd_source_skip_get(u.cat, u.src);
    CHECK(list && bd_skip_match(list, "a ", 0) && !bd_skip_match(list, "a", 0));
    REQUIRE_OK(bd_leave_out(u.cat, node), u.cat);
    char *again = bd_source_skip_get(u.cat, u.src);
    CHECK(list && again && strcmp(list, again) == 0);
    free(list);
    free(again);
    REQUIRE_OK(bd_find_node(u.cat, u.src, "b ", &dir), u.cat);
    REQUIRE_OK(bd_leave_out(u.cat, dir), u.cat);
    list = bd_source_skip_get(u.cat, u.src);
    CHECK(list && bd_skip_match(list, "b /c ", 0) && !bd_skip_match(list, "b/c", 0));
    free(list);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    CHECK(ss.files_left_out == 2 && ss.files_deleted == 0);
    bd_catalog_close(u.cat);
#endif
}

static char *read_all(const char *path)
{
    FILE *f = bd_fopen(path, "rb");
    if (!f) return NULL;
    static char buf[16384];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

/* Item 11: the CSV export writes Windows' separators in its path columns
 * only; a drive's label and location keep their slashes. */
static void test_csv_paths(void)
{
    begin("csv");
    write_file(at("src/sub/x.txt"), "x");
    setup u = make_setup();
    scan(u.cat);
    backup(u.cat, u.drive);
    REQUIRE_OK(bd_media_rename(u.cat, u.drive, "Disk 1/2"), u.cat);
    REQUIRE_OK(bd_media_set_location(u.cat, u.drive, "shelf 2/3"), u.cat);
    int64_t rows = 0;
    REQUIRE_OK(bd_export_csv(u.cat, at("files.csv"), 0, &rows), u.cat);
    CHECK(rows == 1);
    const char *csv = read_all(at("files.csv"));
    CHECK(csv != NULL);
    if (csv) {
        /* Here the drive is on the files' disk, so its copy is listed as
         * one that does not count (critique 0.23.0, U32). */
        CHECK(strstr(csv, "\"Disk 1/2 (shelf 2/3)") != NULL);
#ifdef _WIN32
        CHECK(strstr(csv, "\"sub\\x.txt\"") != NULL);
#else
        CHECK(strstr(csv, "\"sub/x.txt\"") != NULL);
#endif
    }
    bd_catalog_close(u.cat);
}

/* Folders made in one go, and a file in the way; files flushed together,
 * and one that is not there. */
static void test_mkdirs_and_flush(void)
{
    begin("mkdirs");
    CHECK(bd_mkdirs(at("a/b/c/d")) == 0);
    CHECK(bd_mkdirs(at("a/b/c/d")) == 0);
    CHECK(bd_mkdirs(at("a/b/c/d/")) == 0);
    write_file(at("a/file"), "x");
    CHECK(bd_mkdirs(at("a/file")) != 0);
    CHECK(bd_mkdirs(at("a/file/under")) != 0);
    char *paths[12];
    int failed[12];
    for (int i = 0; i < 12; i++) {
        char rel[32];
        snprintf(rel, sizeof(rel), "a/b/f%02d", i);
        paths[i] = bd_strdup(at(rel));
        if (i != 5) write_file(paths[i], "data");
    }
    int bad = bd_fsync_paths(paths, 12, failed);
    CHECK(bad == 1);
    for (int i = 0; i < 12; i++) CHECK(i == 5 ? failed[i] == ENOENT : failed[i] == 0);
    CHECK(bd_fsync_paths(paths, 3, failed) == 0);
    for (int i = 0; i < 12; i++) free(paths[i]);

    /* A group given its names at once: one whose name is taken keeps its
     * temp name, one that is not there is not renamed, the rest are,
     * with their contents. */
    char *from[12], *to[12];
    int result[12];
    for (int i = 0; i < 12; i++) {
        char rel[48];
        snprintf(rel, sizeof(rel), "a/s/%s/f%02d.tmp", i % 2 ? "odd" : "even", i);
        from[i] = bd_strdup(at(rel));
        snprintf(rel, sizeof(rel), "a/s/%s/f%02d.txt", i % 2 ? "odd" : "even", i);
        to[i] = bd_strdup(at(rel));
        char text[32];
        snprintf(text, sizeof(text), "settled %d", i);
        if (i != 7) write_file(from[i], text);
    }
    write_file(to[3], "already here");
    int why[12];
    CHECK(bd_settle_files(from, to, 12, result, why) == 2);
    for (int i = 0; i < 12; i++) {
        char text[32];
        snprintf(text, sizeof(text), "settled %d", i);
        if (i == 3) {
            CHECK(result[i] == 1 && file_equals(to[i], "already here") && file_equals(from[i], text));
        } else if (i == 7) {
            CHECK(result[i] == -1 && why[i] == ENOENT && !exists(to[i]));
        } else {
            CHECK(result[i] == 0 && file_equals(to[i], text) && !exists(from[i]));
        }
    }
    /* One alone, too. */
    write_file(from[7], "settled 7");
    CHECK(bd_settle_files(&from[7], &to[7], 1, &result[7], NULL) == 0 && result[7] == 0 && file_equals(to[7], "settled 7"));
    for (int i = 0; i < 12; i++) {
        free(from[i]);
        free(to[i]);
    }
}

/* The warning about the space kept free for the database's copies: before
 * files stop fitting, and "no files fit" once they do (critique 0.22.0,
 * 11). */
static void test_room_for_copies(void)
{
    const int64_t mb = 1024 * 1024;
    int64_t left = -1;
    CHECK(bd_room_for_copies(10000 * mb, 512 * mb, 30 * mb, &left) == BD_ROOM_OK && left == 333);
    CHECK(bd_room_for_copies(-1, 512 * mb, 30 * mb, &left) == BD_ROOM_OK && left == 0);
    CHECK(bd_room_for_copies(1000 * mb, 0, 30 * mb, NULL) == BD_ROOM_OK);
    CHECK(bd_room_for_copies(1000 * mb, 512 * mb, 0, NULL) == BD_ROOM_OK);
    /* A tenth of 512 MB past it, or 20 copies, whichever is more. */
    CHECK(bd_room_for_copies(560 * mb, 512 * mb, 40 * 1024, NULL) == BD_ROOM_NEARLY_FULL);
    CHECK(bd_room_for_copies(570 * mb, 512 * mb, 40 * 1024, NULL) == BD_ROOM_OK);
    CHECK(bd_room_for_copies(1000 * mb, 512 * mb, 30 * mb, NULL) == BD_ROOM_NEARLY_FULL);
    CHECK(bd_room_for_copies(1200 * mb, 512 * mb, 30 * mb, NULL) == BD_ROOM_OK);
    /* Below it: no files fit; the copies of the database still do. */
    CHECK(bd_room_for_copies(330 * mb, 512 * mb, 40 * 1024, &left) == BD_ROOM_NO_FILES && left == 8448);
    CHECK(bd_room_for_copies(10 * mb, 512 * mb, 30 * mb, &left) == BD_ROOM_NO_FILES && left == 0);
}

/* U142: a file left out by a rule is backed up again by taking its rules
 * away: the root's own line and a line of the catalog's list, named. */
static int count_left_out(void *ctx, const bd_deleted_info *d)
{
    if (d->left_out) ++*(int *)ctx;
    return 0;
}

static void test_back_up_again(void)
{
    begin("back-up-again");
    write_file(at("src/a.txt"), "a");
    write_file(at("src/keep.log"), "log");
    write_file(at("src/other.log"), "other log");
    setup u = make_setup();
    scan(u.cat);
    int64_t a = 0, logf = 0;
    REQUIRE_OK(bd_find_node(u.cat, u.src, "a.txt", &a), u.cat);
    REQUIRE_OK(bd_find_node(u.cat, u.src, "keep.log", &logf), u.cat);
    REQUIRE_OK(bd_leave_out(u.cat, a), u.cat);
    char *all = bd_skip_list_get(u.cat);
    char *more = bd_sprintf("%s\n# my rules\n*.log\n", all ? all : "");
    REQUIRE_OK(bd_skip_list_set(u.cat, more), u.cat);
    free(all);
    free(more);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    CHECK(ss.files_left_out == 3);
    char *r = bd_skip_rules_for(u.cat, a);
    CHECK(r && strcmp(r, "/a.txt\n") == 0);
    free(r);
    r = bd_skip_rules_for(u.cat, logf);
    CHECK(r && strcmp(r, "*.log\n") == 0);
    free(r);
    REQUIRE_OK(bd_skip_rules_remove(u.cat, a), u.cat);
    REQUIRE_OK(bd_skip_rules_remove(u.cat, logf), u.cat);
    r = bd_skip_rules_for(u.cat, a);
    CHECK(r && !r[0]);
    free(r);
    all = bd_skip_list_get(u.cat);
    CHECK(all && strstr(all, "# my rules") && !strstr(all, "*.log"));
    free(all);
    REQUIRE_OK(bd_scan(u.cat, &ss, quiet, NULL), u.cat);
    int left = 0;
    bd_list_deleted(u.cat, 0, 0, count_left_out, &left, NULL);
    CHECK(left == 0);
    bd_catalog_close(u.cat);
}

/* Names typed in either Unicode form compare equal beyond the Latin letters:
 * Vietnamese stacked marks, Greek, Cyrillic, kana, Hangul, and marks typed
 * in another order (critique 0.23.0, U51). */
static void test_nfd_scripts(void)
{
    static const char *const same[][2] = {
        {"Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t", "Tie\xCC\x82\xCC\x81ng Vie\xCC\xA3\xCC\x82t"}, /* Tiếng Việt */
        {"Vi\xE1\xBB\x87t", "Vie\xCC\x82\xCC\xA3t"},       /* the marks of ệ typed the other way round */
        {"\xCE\x86\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1", "\xCE\x91\xCC\x81\xCE\xB8\xCE\xB7\xCC\x81\xCE\xBD\xCE\xB1"}, /* Αθήνα */
        {"\xE1\xBC\x84", "\xCE\xB1\xCC\x93\xCC\x81"},       /* ἄ */
        {"\xD0\x99\xD1\x91\xD0\xB6", "\xD0\x98\xCC\x86\xD0\xB5\xCC\x88\xD0\xB6"}, /* Йёж */
        {"\xE3\x81\x8C\xE3\x83\x91", "\xE3\x81\x8B\xE3\x82\x99\xE3\x83\x8F\xE3\x82\x9A"}, /* がパ */
        {"\xED\x95\x9C\xEA\xB8\x80", "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB\xE1\x84\x80\xE1\x85\xB3\xE1\x86\xAF"}, /* 한글 */
        {"\xEA\xB0\x80", "\xE1\x84\x80\xE1\x85\xA1"},      /* 가, no last letter */
    };
    begin("nfd_scripts");
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) {
        if (!bd_same_name(same[i][0], same[i][1])) {
            fprintf(stderr, "  not the same name: case %d\n", (int)i);
            failures++;
        }
    }
    CHECK(!bd_same_name("\xEA\xB0\x80", "\xEA\xB0\x81")); /* 가 and 각 differ */
    CHECK(!bd_same_name("Viet", "Vi\xE1\xBB\x87t"));
    /* Bytes that are not UTF-8 are kept as they are. */
    char *k = bd_nfd("a\xFF\xC3" "b\xF0\x9F\x98\x80");
    CHECK(k && strcmp(k, "a\xFF\xC3" "b\xF0\x9F\x98\x80") == 0);
    free(k);
    CHECK(bd_combining_class(0x0301) == 230 && bd_combining_class(0x0323) == 220 && bd_combining_class('a') == 0);
    /* A skip rule typed one way leaves out a name written the other way;
     * ? takes a whole syllable or accented letter. */
    CHECK(bd_skip_match("\xED\x95\x9C\xEA\xB8\x80*", "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB\xE1\x84\x80\xE1\x85\xB3\xE1\x86\xAF.txt", 0));
    CHECK(bd_skip_match("??.txt", "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB\xE1\x84\x80\xE1\x85\xB3\xE1\x86\xAF.txt", 0));
    CHECK(bd_skip_match("Vi?t*", "Vie\xCC\x82\xCC\xA3t Nam", 0));
    CHECK(bd_skip_match("\xD0\x99*", "\xD0\x98\xCC\x86\xD0\xBE\xD0\xB3\xD0\xB0", 0));
    CHECK(!bd_skip_match("?.txt", "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB\xE1\x84\x80\xE1\x85\xB3\xE1\x86\xAF.txt", 0));
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    if (argc == 4 && strcmp(argv[1], "--hold-marker") == 0) return hold_marker_child(argv[2], argv[3]);
#else
    (void)argc;
    (void)argv;
#endif
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(top, sizeof(top), "%s/brodalf-misc-%.8s", tmp, id);
    for (char *p = top; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(top);
    printf("working in %s\n", top);

    test_mkdirs_and_flush();
    test_room_for_copies();
    test_drive_status();
    test_one_drive_and_root_count();
    test_restore_room_from_plan();
    test_mass_change();
    test_save_only_changes();
    test_adopt_alongside();
    test_periodic_save();
    test_nested_roots();
    test_fat32();
    test_bitrot_kept();
    test_bitrot_renamed();
    test_leave_out_space();
    test_csv_paths();
    test_walk_error();
    test_walk_error_disk_top();
    test_stale_work_files();
    test_nfd_scripts();
    test_back_up_again();

    remove_tree(top);
    CHECK(!exists(top));
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all misc checks passed");
    return 0;
}
