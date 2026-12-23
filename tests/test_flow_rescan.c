/* The scan findings of the 0.16 flow critique (part 2 minor 3, part 3 1c
 * and 6, part 4): rescans that find nothing changed, scans stopped by a
 * crash, files edited within a FAT time step, and the disk of each backup
 * root. */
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

static int64_t count_rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static void text_of(bd_catalog *cat, const char *sql, char *out, size_t cap)
{
    sqlite3_stmt *q;
    out[0] = '\0';
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return;
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0))
        snprintf(out, cap, "%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
}

/* A folder of n small files, each with its own contents. */
static void make_files(const char *dir, int n, const char *tag)
{
    for (int i = 0; i < n; i++) {
        char rel[256], text[128];
        snprintf(rel, sizeof(rel), "%s/f%03d.txt", dir, i);
        snprintf(text, sizeof(text), "%s file %d", tag, i);
        write_file(at(rel), text);
    }
}

/* ---- Part 3, 6c: the disk of a backup root, read once ---------------------- */

static int g_disk_reads;
static char g_disk_serial[32], g_volume[32];

static int counting_hw(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    g_disk_reads++;
    snprintf(hw->model, sizeof(hw->model), "Test Disk");
    snprintf(hw->serial, sizeof(hw->serial), "%s", g_disk_serial);
    hw->disk_bytes = 500107862016;
    return 0;
}

static int test_volume(const char *root, char *out, size_t cap)
{
    (void)root;
    snprintf(out, cap, "%s", g_volume);
    return 0;
}

static void test_root_disk_read_once(void)
{
    make_files("disk/Docs", 3, "disk");
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("disk/db.brodalf"), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("disk/Docs"), &src), cat);
    int (*was_hw)(const char *, bd_drive_hw *) = bd_test_hw_read;
    bd_test_hw_read = counting_hw;
    bd_test_volume_key = test_volume;
    g_disk_reads = 0;
    snprintf(g_disk_serial, sizeof(g_disk_serial), "WD-AAAA1111");
    snprintf(g_volume, sizeof(g_volume), "E:|volume-1");
    bd_scan_stats ss;
    char serial[64];
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 1);
    text_of(cat, "SELECT d.serial FROM sources s JOIN disks d ON d.id=s.disk_id", serial, sizeof(serial));
    CHECK(strcmp(serial, "WD-AAAA1111") == 0);

    /* Scanned again: the disk is not read again, its row not written. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    int64_t was = count_rows(cat, "SELECT disk_id FROM sources");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 1);
    CHECK(count_rows(cat, "SELECT disk_id FROM sources") == was);

    /* Another disk at the same drive letter: another volume, read. */
    snprintf(g_disk_serial, sizeof(g_disk_serial), "SG-BBBB2222");
    snprintf(g_volume, sizeof(g_volume), "E:|volume-2");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 2);
    text_of(cat, "SELECT d.serial FROM sources s JOIN disks d ON d.id=s.disk_id", serial, sizeof(serial));
    CHECK(strcmp(serial, "SG-BBBB2222") == 0);

    /* Opened again: read again, once. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("disk/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(g_disk_reads == 3);
    bd_test_volume_key = NULL;
    bd_test_hw_read = was_hw;
    bd_catalog_close(cat);
}

/* ---- Part 3, 1c: a rescan that finds nothing changed ----------------------- */

typedef struct { int64_t id, last_scan_ms; } scan_time;

static int scan_time_cb(void *ctx, const bd_source_info *s)
{
    scan_time *t = ctx;
    if (s->source_id == t->id) t->last_scan_ms = s->last_scan_ms;
    return 0;
}

static int64_t last_scan_of(bd_catalog *cat, int64_t id)
{
    scan_time t = {id, -1};
    bd_list_sources(cat, scan_time_cb, &t);
    return t.last_scan_ms;
}

static void test_unchanged_rescan_saves_nothing(void)
{
    make_files("quiet/Docs", 5, "quiet");
    write_file(at("quiet/Docs/cloud.txt"), "kept in the cloud");
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("quiet/db.brodalf"), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("quiet/Docs"), &src), cat);
    bd_scan_stats ss;
    bd_test_online_only = "cloud.txt";
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_new == 5 && ss.files_online_only == 1);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    int64_t revision = bd_catalog_revision(cat);
    int64_t saved_scan = last_scan_of(cat, src);

    /* As a program does that keeps it open (the window app). */
    bd_catalog_defer_bookkeeping(cat, 1);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_new == 0 && ss.files_changed == 0 && ss.files_deleted == 0 && ss.files_online_only == 1);
    CHECK(!bd_catalog_unsaved(cat)); /* 0.16.0: 1, every scan was saved */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == revision);
    /* What it noted is there while the catalog is open. */
    int64_t noted = last_scan_of(cat, src);
    CHECK(noted > saved_scan);

    /* A crash now loses only that: the file says the root was last
     * scanned when it was last saved, never later than it was. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat); /* as a crash: closed without saving */
    REQUIRE_OK(bd_catalog_open(at("quiet/db.brodalf"), &cat), NULL);
    CHECK(last_scan_of(cat, src) == saved_scan);
    CHECK(bd_catalog_revision(cat) == revision);

    /* Scanned again with nothing changed, then a change: the next save
     * writes both. */
    bd_catalog_defer_bookkeeping(cat, 1);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(!bd_catalog_unsaved(cat));
    noted = last_scan_of(cat, src);
    CHECK(noted > saved_scan);
    write_file(at("quiet/Docs/new.txt"), "a new file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_new == 1);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    noted = last_scan_of(cat, src);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("quiet/db.brodalf"), &cat), NULL);
    CHECK(last_scan_of(cat, src) == noted);

    /* Nothing changed again, then closed as the window app closes: saved. */
    bd_catalog_defer_bookkeeping(cat, 1);
    revision = bd_catalog_revision(cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(!bd_catalog_unsaved(cat));
    noted = last_scan_of(cat, src);
    REQUIRE_OK(bd_catalog_save_all(cat), cat);
    CHECK(bd_catalog_revision(cat) == revision + 1);
    REQUIRE_OK(bd_catalog_save_all(cat), cat);
    CHECK(bd_catalog_revision(cat) == revision + 1); /* nothing more to save */
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("quiet/db.brodalf"), &cat), NULL);
    CHECK(last_scan_of(cat, src) == noted);

    /* A root's first scan is a change, even with no files in it. */
    bd_catalog_defer_bookkeeping(cat, 1);
    bd_mkdirs(at("quiet/Empty"));
    int64_t empty;
    REQUIRE_OK(bd_source_add(cat, at("quiet/Empty"), &empty), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(last_scan_of(cat, empty) > 0);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    /* Without bd_catalog_defer_bookkeeping (the command line), every
     * scan is saved as before. */
    bd_catalog_defer_bookkeeping(cat, 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(bd_catalog_unsaved(cat));
    bd_test_online_only = NULL;
    bd_catalog_close(cat);
}

/* ---- Part 2, minor 3: a copy made between a stopped scan and the next --- */

/* Stop the running scan once the progress names a file. */
typedef struct { bd_catalog *cat; const char *in_file; int fired; } stop_at;

static void stop_progress(void *ctx, const bd_progress *p)
{
    stop_at *c = ctx;
    c->cat->progress_last_ms = 0; /* every file */
    if (c->fired || p->done || strcmp(p->phase, "scan") != 0) return;
    if (p->current && strstr(p->current, c->in_file)) {
        c->fired = 1;
        bd_catalog_cancel(c->cat);
    }
}

static void test_copy_between_stopped_scans_kept(void)
{
    make_files("resume/Docs", 20, "resume");
    write_file(at("resume/Docs/a.txt"), "the same contents twice");
    bd_mkdirs(at("resume/drive"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("resume/db.brodalf"), &cat), NULL);
    int64_t src, drive;
    REQUIRE_OK(bd_source_add(cat, at("resume/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("resume/drive"), "Resume", 0, &drive), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 21);

    /* a.txt copied to a folder walked after the files the catalog knows;
     * the scan is stopped once it has read the copy (at the file in the
     * folder below, walked after it). */
    write_file(at("resume/Docs/later/b.txt"), "the same contents twice");
    write_file(at("resume/Docs/later/sub/c.txt"), "walked last");
    bd_test_scan_workers = -1;
    stop_at sa = {cat, "c.txt", 0};
    bd_catalog_set_progress(cat, stop_progress, &sa);
    CHECK(bd_scan(cat, &ss, quiet, NULL) == BD_ERR_CANCELLED && sa.fired);
    bd_catalog_set_progress(cat, NULL, NULL);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='later/b.txt' AND current_version_id IS NOT NULL") == 1);
    /* Backed up before the next scan: its copy is recorded. */
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1);
    const char *b_copies = "SELECT COUNT(*) FROM copies c JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id"
                           " WHERE n.rel_path='later/b.txt'";
    CHECK(count_rows(cat, b_copies) == 1);
    int64_t copies = count_rows(cat, "SELECT COUNT(*) FROM copies");

    /* The original deleted: the next scan finishes the stopped one. The
     * copy is not taken for a.txt moved, which would drop its record. */
    CHECK(remove(at("resume/Docs/a.txt")) == 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_moved == 0 && ss.files_deleted == 1 && ss.files_new == 1);
    CHECK(count_rows(cat, b_copies) == 1);                           /* 0.16.0: 0 */
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies") == copies); /* 0.16.0: one fewer */
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='a.txt' AND deleted=1") == 1);
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1); /* c.txt */
    bd_test_scan_workers = 0;
    bd_catalog_close(cat);
}

/* ---- Part 4: a scan cut short by a crash ----------------------------------- */

static int copy_file(const char *from, const char *to)
{
    FILE *in = bd_fopen(from, "rb"), *out = in ? bd_fopen(to, "wb") : NULL;
    char buf[65536];
    size_t n;
    int ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = 0;
    return ok ? 0 : -1;
}

/* What a crash leaves once the scan has read so many files: the .brodalf as
 * last saved, copied aside. */
typedef struct { bd_catalog *cat; int64_t after_files; const char *from, *to; int taken; } crash_at;

static void crash_progress(void *ctx, const bd_progress *p)
{
    crash_at *c = ctx;
    c->cat->progress_last_ms = 0; /* every file */
    if (c->taken || p->done || strcmp(p->phase, "scan") != 0 || p->files_done < c->after_files) return;
    c->taken = copy_file(c->from, c->to) == 0;
}

static void test_scan_saved_part_way(void)
{
    make_files("crash/Docs", 40, "crash");
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("crash/db.brodalf"), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("crash/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    int64_t first_scan = last_scan_of(cat, src);

    /* 30 new files in a folder walked after the ones the catalog knows, and
     * one known file deleted. A scan saving all the time is cut short (the
     * file as it was then is kept aside) once it is half way through them. */
    make_files("crash/Docs/later", 30, "later");
    CHECK(remove(at("crash/Docs/f005.txt")) == 0);
    bd_test_scan_workers = -1; /* in order, one at a time */
    bd_test_scan_save_every_ms = -1; /* before every file */
    crash_at ca = {cat, 39 + 15, at("crash/db.brodalf"), at("crash/after-crash.brodalf"), 0};
    bd_catalog_set_progress(cat, crash_progress, &ca);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    bd_catalog_set_progress(cat, NULL, NULL);
    CHECK(ca.taken);
    CHECK(ss.files_new == 30 && ss.files_deleted == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM settings WHERE key LIKE 'scan_stopped.%'") == 0);
    int64_t nodes = count_rows(cat, "SELECT COUNT(*) FROM nodes");
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    /* What the crash left: some of the new files read (0.16.0: none, the
     * scan saved nothing until it ended), nothing marked deleted, the root
     * not counted as scanned, and the next scan told to go on. */
    REQUIRE_OK(bd_catalog_open(at("crash/after-crash.brodalf"), &cat), NULL);
    const char *read_later = "SELECT COUNT(*) FROM nodes WHERE rel_path LIKE 'later/%' AND current_version_id IS NOT NULL";
    int64_t kept = count_rows(cat, read_later);
    CHECK(kept >= 10 && kept < 30);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE deleted=1") == 0);
    CHECK(last_scan_of(cat, src) == first_scan);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM settings WHERE key LIKE 'scan_stopped.%'") == 1);

    /* Opened again, the scan goes on: the files read are not read again,
     * the deleted one is marked, and no row is dropped. */
    bd_test_scan_save_every_ms = 0;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_new == 30 - kept && ss.files_deleted == 1 && ss.files_changed == 0);
    CHECK(count_rows(cat, read_later) == 30);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE deleted=1") == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE deleted=1 AND rel_path='f005.txt'") == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes") == nodes);
    CHECK(last_scan_of(cat, src) > first_scan);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM settings WHERE key LIKE 'scan_stopped.%'") == 0);
    bd_test_scan_workers = 0;
    bd_catalog_close(cat);
}

/* ---- Part 4: an edit within a FAT time step ---------------------------------- */

/* Write a file again with the same size and modified time, as an edit
 * within the 2 seconds FAT keeps modified times to leaves it. */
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

static void age_file(const char *path)
{
    FILE *f = bd_fopen(path, "r+b");
    CHECK(f && bd_set_mtime(f, (bd_now_ms() - 3600 * 1000) * 1000000) == 0);
    if (f) fclose(f);
}

static void test_edit_within_time_step(void)
{
    bd_test_no_change_time = 1; /* as on FAT and exFAT: no change time */
    write_file(at("racy/Docs/note.txt"), "first words");
    write_file(at("racy/Docs/old.txt"), "written long ago");
    age_file(at("racy/Docs/old.txt"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("racy/db.brodalf"), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("racy/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_new == 2);

    /* Edited again at once, its size kept and its modified time the same
     * (within FAT's 2 seconds): the next scan reads it again. A file read
     * long after it was modified is not read again. */
    rewrite_keeping_time(at("racy/Docs/note.txt"), "other words");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_changed == 1); /* 0.16.0: 0, and the edit never backed up */
    CHECK(ss.bytes_hashed == (int64_t)strlen("other words"));

    /* Read again while still that new, and once its time is old, no more. */
    age_file(at("racy/Docs/note.txt"));
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_changed == 0 && ss.bytes_hashed == (int64_t)strlen("other words")); /* its time moved */
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_changed == 0 && ss.bytes_hashed == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM file_change_times WHERE ctime_ns=-1") == 0);
    bd_test_no_change_time = 0;
    bd_catalog_close(cat);
}

static int no_disk(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    hw->disk_bytes = -1;
    return -1;
}

/* ---- Part 3, 6d: files in use, read again from their shadow copies --------- */

typedef struct { int n; char path[4][1024]; } in_use_seen;

static int collect_in_use(void *ctx, const char *path, int64_t size)
{
    in_use_seen *l = ctx;
    (void)size;
    if (l->n < 4) snprintf(l->path[l->n], sizeof(l->path[0]), "%s", path);
    l->n++;
    return 0;
}

static void test_in_use_read_alone(void)
{
    make_files("inuse/Docs", 30, "inuse");
    write_file(at("inuse/Docs/Mail/mail.held"), "mailbox, first");
    write_file(at("inuse/Docs/Mail/index.db"), "mail index");
    write_file(at("inuse/Docs/Other/old.held"), "held open");
    bd_mkdirs(at("inuse/drive1"));
    bd_mkdirs(at("inuse/drive2"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("inuse/db.brodalf"), &cat), NULL);
    int64_t src, d1, d2;
    REQUIRE_OK(bd_source_add(cat, at("inuse/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("inuse/drive1"), "One", 0, &d1), cat);
    REQUIRE_OK(bd_media_init(cat, at("inuse/drive2"), "Two", 0, &d2), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, d2, 0, &bs, quiet, NULL), cat);

    /* Two files edited and a new one, all held open by another program:
     * the scan cannot read them. */
    write_file(at("inuse/Docs/Mail/mail.held"), "mailbox, second, longer");
    write_file(at("inuse/Docs/Other/old.held"), "held open, changed");
    write_file(at("inuse/Docs/New/new.held"), "new and held open");
    bd_test_in_use = ".held";
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_in_use == 3 && ss.files_new == 0 && ss.files_changed == 0);
    /* Then more changes a whole scan would find. */
    write_file(at("inuse/Docs/f005.txt"), "changed since the scan");
    write_file(at("inuse/Docs/Mail/index.db"), "mail index, changed");
    CHECK(remove(at("inuse/Docs/f006.txt")) == 0);
    int64_t last_scan = count_rows(cat, "SELECT last_scan_ms FROM sources");
    int64_t versions = count_rows(cat, "SELECT COUNT(*) FROM versions");

    /* The shadow copy got two of the three. */
    write_file(at("inuse/staged/1.bin"), "mailbox, second, longer");
    write_file(at("inuse/staged/2.bin"), "new and held open");
    char *mail = bd_path_join(at("inuse/Docs"), "Mail/mail.held");
    char *fresh = bd_path_join(at("inuse/Docs"), "New/new.held");
    REQUIRE_OK(bd_substitute_add(cat, mail, at("inuse/staged/1.bin")), cat);
    REQUIRE_OK(bd_substitute_add(cat, fresh, at("inuse/staged/2.bin")), cat);
    bd_scan_opts so = {0};
    so.in_use = 1;
    REQUIRE_OK(bd_scan_ex(cat, &so, &ss, quiet, NULL), cat);
    /* Those three alone are looked at, and the two read; 0.16.0 scanned
     * the whole root again. */
    CHECK(ss.files_seen == 3 && ss.dirs_seen == 0);
    CHECK(ss.files_new == 1 && ss.files_changed == 1 && ss.files_in_use == 1);
    CHECK(ss.bytes_hashed == (int64_t)(strlen("mailbox, second, longer") + strlen("new and held open")));
    CHECK(ss.files_deleted == 0 && ss.errors == 0);
    in_use_seen l = {0};
    bd_list_in_use(cat, collect_in_use, &l);
    CHECK(l.n == 1 && strstr(l.path[0], "Other/old.held"));
    /* Nothing else: f005 and index.db not read, f006 not marked deleted,
     * the root not counted as scanned now. */
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM versions") == versions + 2);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE deleted=1") == 0);
    CHECK(count_rows(cat, "SELECT last_scan_ms FROM sources") == last_scan);

    /* Both drives get the two, read from their copies. */
    REQUIRE_OK(bd_backup(cat, d1, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2 && bs.files_failed == 0);
    REQUIRE_OK(bd_backup(cat, d2, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2 && bs.files_failed == 0);
    bd_substitutes_clear(cat);
    bd_test_in_use = NULL;

    /* The next whole scan finds the rest; the two read from their copies
     * are not read again. */
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.files_changed == 3 && ss.files_deleted == 1 && ss.files_new == 0); /* f005, index.db, old.held; f006 */
    CHECK(ss.files_in_use == 0);
    CHECK(ss.bytes_hashed == (int64_t)(strlen("changed since the scan") + strlen("mail index, changed") + strlen("held open, changed")));
    free(mail);
    free(fresh);
    bd_catalog_close(cat);
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-flow-rescan-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);
    bd_test_hw_read = no_disk;

    test_root_disk_read_once();
    test_unchanged_rescan_saves_nothing();
    test_copy_between_stopped_scans_kept();
    test_scan_saved_part_way();
    test_edit_within_time_step();
    test_in_use_read_alone();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all flow rescan checks passed\n");
    return 0;
}
