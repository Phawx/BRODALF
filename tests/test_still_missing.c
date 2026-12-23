/* What the 0.15.0 review found still missing (reviews/still-missing-0.15.0.md):
 * the drive's copy of another copy of the database (item 2), a list of
 * newest copies that cannot be written (3), two databases on one drive (6),
 * a new recovery key before its sheet (8), BRODALF and the checksums on the
 * drive (9), and a database damaged inside (10). */
#include "brodalf.h"
#include "internal.h"
#include "db_names.h"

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

/* The whole of a small text file, or "" (free it). */
static char *slurp(const char *path)
{
    FILE *f = bd_fopen(path, "rb");
    char *buf = calloc(1, 1 << 20);
    if (f && buf) buf[fread(buf, 1, (1 << 20) - 1, f)] = '\0';
    if (f) fclose(f);
    return buf;
}

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

static int64_t size_of(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0 ? st.size : -1;
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

/* Lines the engine logged that hold ctx->want. */
typedef struct { const char *want; int n; } log_count;

static void count_log(void *ctx, const char *msg)
{
    log_count *c = ctx;
    if (strstr(msg, c->want)) c->n++;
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

/* The list to use with the database copy of revision rev: the one named
 * prefix<number>.txt with the highest number not above rev, in out; 0 if
 * there is none. */
static int list_for(bd_catalog *cat, const char *root, const char *prefix, int64_t rev, char *out, size_t cap)
{
    for (int64_t r = rev; r > 0; r--) {
        char name[128];
        snprintf(name, sizeof(name), "%s%08lld-%s.txt", prefix, (long long)r, db_tag(cat));
        snprintf(out, cap, "%s", in_folder(cat, root, name));
        if (exists(out)) return 1;
    }
    out[0] = '\0';
    return 0;
}

typedef struct { char paths[32][2048]; int n; } copies_seen;

static int revs_cb(void *ctx, const bd_catalog_copy_info *c)
{
    copies_seen *r = ctx;
    if (r->n < 32) snprintf(r->paths[r->n++], sizeof(r->paths[0]), "%s", c->path);
    return 0;
}

/* The database copies on the drive at root, newest first. */
static copies_seen copies_on(bd_catalog *cat, const char *root)
{
    copies_seen r;
    memset(&r, 0, sizeof(r));
    char dir[2048];
    snprintf(dir, sizeof(dir), "%s/BRODALF/%s", root, bd_catalog_uuid(cat));
    bd_find_catalog_revisions(dir, revs_cb, &r);
    return r;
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

/* ---- 2: the drive's newest copy was saved by another copy of the database -- */

static void test_other_copy(void)
{
    bd_mkdirs(at("i2/Old"));
    bd_mkdirs(at("i2/New"));
    bd_catalog *cat = new_database("i2/db.brodalf", "i2-src/Docs", 3);
    int64_t old_id, new_id, id;
    REQUIRE_OK(bd_media_init(cat, at("i2/Old"), "Old", 0, &old_id), cat);
    REQUIRE_OK(bd_media_init(cat, at("i2/New"), "New", 0, &new_id), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, old_id, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, new_id, 0, &bs, quiet, NULL), cat);
    /* Old misses the backups after this; New gets them. */
    bd_scan_stats ss;
    for (int i = 0; i < 3; i++) {
        char rel[64];
        snprintf(rel, sizeof(rel), "i2-src/Docs/later%d.txt", i);
        write_file(at(rel), "a later file");
        REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
        REQUIRE_OK(bd_backup(cat, new_id, 0, &bs, quiet, NULL), cat);
    }
    int64_t new_rev = bd_catalog_revision(cat);
    bd_catalog_close(cat);

    /* The PC's database is lost; it is recovered from Old, which missed the
     * last backups, and used for a while: its revision passes New's. */
    REQUIRE_OK(bd_catalog_open(at("i2/db.brodalf"), &cat), NULL);
    copies_seen old_copies = copies_on(cat, at("i2/Old"));
    bd_catalog_close(cat);
    CHECK(old_copies.n >= 1);
    REQUIRE_OK(bd_catalog_recover(old_copies.paths[0], at("i2/recovered.brodalf")), NULL);
    bd_catalog *rec;
    REQUIRE_OK(bd_catalog_open(at("i2/recovered.brodalf"), &rec), NULL);
    CHECK(bd_catalog_revision(rec) < new_rev);
    while (bd_catalog_revision(rec) <= new_rev + 1) {
        bd_catalog_mark_changed(rec);
        REQUIRE_OK(bd_catalog_save(rec), rec);
    }
    REQUIRE_OK(bd_media_connect(rec, at("i2/New"), &id, quiet, NULL), rec);
    CHECK(id == new_id);
    bd_drive_catalog dc;
    REQUIRE_OK(bd_media_catalog_compare(rec, new_id, &dc), rec);
    /* 0.15.0: newer 0 and nothing else: the backups only New's copy knows
     * of went unmentioned. */
    CHECK(dc.revision == new_rev && dc.newer == 0);
    CHECK(dc.other_copy == 1);
    free(dc.path);
    /* Asked again: the same, from what was read the first time. */
    REQUIRE_OK(bd_media_catalog_compare(rec, new_id, &dc), rec);
    CHECK(dc.other_copy == 1);
    free(dc.path);
    /* Old's copy is the one it was recovered from: its own. */
    REQUIRE_OK(bd_media_connect(rec, at("i2/Old"), &id, quiet, NULL), rec);
    REQUIRE_OK(bd_media_catalog_compare(rec, old_id, &dc), rec);
    CHECK(dc.other_copy == 0 && dc.newer == 0);
    free(dc.path);
    /* Once it puts its own copy on New, New's newest is its own; the other
     * one's copy is still told, as what it holds is nowhere else. */
    REQUIRE_OK(bd_catalog_copy_to_media(rec, new_id), rec);
    REQUIRE_OK(bd_media_catalog_newest(rec, new_id, &dc), rec);
    CHECK(dc.other_copy == 0 && dc.revision == bd_catalog_revision(rec));
    free(dc.path);
    REQUIRE_OK(bd_media_catalog_compare(rec, new_id, &dc), rec);
    CHECK(dc.other_copy == 1 && dc.revision == new_rev);
    free(dc.path);
    bd_catalog_close(rec);

    /* The database that was lost, found again: New's newest is the
     * recovered one's, of a line that went apart from its own; it knows
     * nothing that this one does not, so there is nothing to tell. */
    REQUIRE_OK(bd_catalog_open(at("i2/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("i2/New"), &id, quiet, NULL), cat);
    REQUIRE_OK(bd_media_catalog_compare(cat, new_id, &dc), cat);
    CHECK(!dc.newer && !dc.other_copy);
    free(dc.path);
    bd_catalog_close(cat);
}

/* ---- 3: a list of newest copies that cannot be written -------------------- */

/* Directories in the way of the temp names of the lists of the twelve
 * revisions after from, so none can be written; remove: take them away. */
static void block_lists(bd_catalog *cat, const char *root, int64_t from, int remove)
{
    for (int64_t r = from + 1; r <= from + 12; r++) {
        char name[128];
        snprintf(name, sizeof(name), "newest-copies-r%08lld-%s.txt" BD_TMP_MARKER, (long long)r, db_tag(cat));
        if (remove) bd_rmdir_empty(in_folder(cat, root, name));
        else bd_mkdirs(in_folder(cat, root, name));
    }
}

static void test_list_not_written(void)
{
    bd_mkdirs(at("i3/A"));
    bd_mkdirs(at("i3/E"));
    bd_catalog *cat = new_database("i3/db.brodalf", "i3-src/Docs", 3);
    int64_t a, e;
    REQUIRE_OK(bd_media_init(cat, at("i3/A"), "A", 0, &a), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.newest_list_failed && !bs.catalog_copy_failed);
    char name[128];
    snprintf(name, sizeof(name), "newest-copies-r%08lld-%s.txt", (long long)bs.catalog_revision, db_tag(cat));
    char *text = slurp(in_folder(cat, at("i3/A"), name));
    /* Which list to use: the newest one up to the newest database copy. */
    CHECK(strstr(text, "use the list with the highest number that is not above that of the newest copy") != NULL);
    free(text);

    /* The list cannot be written: the copy of the database goes on, and the
     * backup says the list did not. */
    write_file(at("i3-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    int64_t before = bd_catalog_revision(cat);
    block_lists(cat, at("i3/A"), before, 0);
    log_count lc = {"could not be written", 0};
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, count_log, &lc), cat);
    int64_t rev = bs.catalog_revision;
    CHECK(rev > before && !bs.catalog_copy_failed);
    CHECK(bs.newest_list_failed == 1 && lc.n == 1); /* 0.15.0: nothing said, the list left out */
    CHECK(bd_media_list_failed(cat, a) == 1);
    char copy[64];
    snprintf(copy, sizeof(copy), "catalog-r%08lld-%s.brodalf", (long long)rev, db_tag(cat));
    snprintf(name, sizeof(name), "newest-copies-r%08lld-%s.txt", (long long)rev, db_tag(cat));
    CHECK(exists(in_folder(cat, at("i3/A"), copy)) && !exists(in_folder(cat, at("i3/A"), name)));
    /* Copied again by hand: the same. */
    bd_catalog_mark_changed(cat);
    CHECK(bd_catalog_copy_to_media(cat, a) == BD_ERR_IO);
    CHECK(strstr(bd_catalog_error(cat), "the list of newest copies") != NULL);
    if (!strstr(bd_catalog_error(cat), "the list of newest copies")) fprintf(stderr, "  said: %s\n", bd_catalog_error(cat));
    block_lists(cat, at("i3/A"), before, 1);

    /* The next backup writes one, and the problem is gone. */
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.newest_list_failed && bd_media_list_failed(cat, a) == 0);
    snprintf(name, sizeof(name), "newest-copies-r%08lld-%s.txt", (long long)bs.catalog_revision, db_tag(cat));
    CHECK(exists(in_folder(cat, at("i3/A"), name)));

    /* Room is kept for the lists on a plain drive; an encrypted one gets
     * none, and keeps only the space set for the database's copies. */
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    REQUIRE_OK(bd_media_init(cat, at("i3/E"), "E", BD_MEDIA_ENCRYPTED, &e), cat);
    CHECK(bd_media_keep_free(cat, a) > bd_reserve_bytes(cat));
    CHECK(bd_media_keep_free(cat, e) == bd_reserve_bytes(cat));
    bd_catalog_close(cat);
}

/* ---- 6: two databases backed up to one drive ------------------------------ */

static void test_two_databases_one_drive(void)
{
    bd_mkdirs(at("i6/D"));
    bd_catalog *one = new_database("i6/one.brodalf", "i6-src/One", 3);
    bd_catalog *two = new_database("i6/two.brodalf", "i6-src/Two", 40);
    int64_t d1, d2;
    REQUIRE_OK(bd_media_init(one, at("i6/D"), "D", 0, &d1), one);
    int64_t alone = bd_media_keep_free(one, d1);
    CHECK(alone > bd_reserve_bytes(one));

    REQUIRE_OK(bd_media_init(two, at("i6/D"), "D for two", 0, &d2), two);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(two, d2, 0, &bs, quiet, NULL), two);
    copies_seen c = copies_on(two, at("i6/D"));
    CHECK(c.n >= 1);
    int64_t two_size = c.n ? size_of(c.paths[0]) : -1;
    CHECK(two_size > 0);
    /* The other database's next copy needs room too. 0.15.0: the same
     * 512 MB, whatever else is on the drive. */
    CHECK(bd_media_keep_free(one, d1) == alone + two_size);
    /* And what a backup to it would do says so. */
    bd_backup_preview_info pv;
    REQUIRE_OK(bd_backup_preview(one, d1, 0, &pv), one);
    CHECK(pv.reserve_bytes == alone + two_size);
    /* Its own copies do not count twice. */
    REQUIRE_OK(bd_backup(one, d1, 0, &bs, quiet, NULL), one);
    int64_t two_again = bd_media_keep_free(two, d2);
    copies_seen c1 = copies_on(one, at("i6/D"));
    CHECK(c1.n >= 1 && two_again >= bd_reserve_bytes(two) + size_of(c1.paths[0]));
    bd_catalog_close(one);
    bd_catalog_close(two);
}

/* ---- 8: a new recovery key is kept only once its sheet is written --------- */

static void test_key_after_sheet(void)
{
    bd_mkdirs(at("i8/A"));
    bd_mkdirs(at("i8/B"));
    bd_catalog *cat = new_database("i8/db.brodalf", "i8-src/Docs", 2);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    int64_t a, b;
    REQUIRE_OK(bd_media_init(cat, at("i8/A"), "A", 0, &a), cat);
    REQUIRE_OK(bd_media_init(cat, at("i8/B"), "B", 0, &b), cat);
    char first[BD_RECOVERY_KEY_SIZE], key[BD_RECOVERY_KEY_SIZE];
    REQUIRE_OK(bd_catalog_make_recovery_key(cat, first), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    char rev_before[32] = "";
    bd_setting_get(cat, "recovery_key_rev", rev_before, sizeof(rev_before));

    /* The sheet cannot be written: nothing changes, and the key on the
     * last sheet still works. */
    strcpy(key, "not wiped");
    CHECK(bd_catalog_new_recovery_sheet(cat, at("i8/no such folder/sheet.html"), key) == BD_ERR_IO);
    CHECK(key[0] == '\0');
    char rev_after[32] = "";
    bd_setting_get(cat, "recovery_key_rev", rev_after, sizeof(rev_after));
    CHECK(strcmp(rev_before, rev_after) == 0);
    CHECK(bd_catalog_unlock_recovery(cat, first) == BD_OK);

    /* Written: the new key is on the sheet and opens the database; the old
     * one no longer does. A is plugged in, B is not. */
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("i8/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_catalog_unlock(cat, PASS), cat);
    int64_t id;
    REQUIRE_OK(bd_media_connect(cat, at("i8/A"), &id, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_new_recovery_sheet(cat, at("i8/sheet.html"), key), cat);
    CHECK(strlen(key) == 35);
    char *sheet = slurp(at("i8/sheet.html"));
    CHECK(strstr(sheet, key) != NULL);
    CHECK(strstr(sheet, "gets this key as this sheet is made") != NULL);
    CHECK(strstr(sheet, "does not have this key yet") != NULL);
    free(sheet);
    CHECK(bd_catalog_unlock_recovery(cat, first) == BD_ERR_PASSPHRASE);
    CHECK(bd_catalog_unlock_recovery(cat, key) == BD_OK);
    /* The drive plugged in gets it with the next copy of the database. */
    CHECK(bd_media_copy_has_key(cat, a, 1) == 0);
    REQUIRE_OK(bd_catalog_copy_to_media(cat, a), cat);
    CHECK(bd_media_copy_has_key(cat, a, 1) == 1);
    bd_catalog_close(cat);
}

/* ---- 9: BRODALF and the checksums on the drive ---------------------------- */

typedef struct { char found[1024]; const char *prefix; } name_find;

static int find_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    name_find *f = ctx;
    if (st->is_dir) return BD_WALK_SKIP;
    if (strncmp(rel, f->prefix, strlen(f->prefix)) == 0 && !strstr(rel, BD_TMP_MARKER))
        snprintf(f->found, sizeof(f->found), "%s", rel);
    return 0;
}

/* The file in dir (not below it) whose name starts with prefix, or "". */
static const char *file_starting(const char *dir, const char *prefix)
{
    static name_find f;
    memset(&f, 0, sizeof(f));
    f.prefix = prefix;
    bd_walk(dir, find_cb, NULL, &f);
    return f.found;
}

static int one_catalog_cb(void *ctx, const bd_catalog_copy_info *c)
{
    (void)c;
    (*(int *)ctx)++;
    return 0;
}

/* Every line of the checksum list at path checks out against the file it
 * names, in the folder the list is in: how many, or -1 on the first that
 * does not. */
static int check_sums(const char *dir, const char *list)
{
    char *text = slurp(list);
    int n = 0;
    for (char *line = text; line && *line;) {
        char *end = strchr(line, '\n');
        if (!end) { n = -1; break; }
        *end = '\0';
        int escaped = line[0] == '\\';
        char *p = line + escaped;
        if (strlen(p) < 67 || p[64] != ' ' || p[65] != ' ') { n = -1; break; }
        char rel[2048];
        size_t k = 0;
        for (const char *s = p + 66; *s && k < sizeof(rel) - 1; s++) {
            if (escaped && s[0] == '\\' && s[1] == '\\') { rel[k++] = '\\'; s++; }
            else if (escaped && s[0] == '\\' && s[1] == 'n') { rel[k++] = '\n'; s++; }
            else rel[k++] = *s;
        }
        rel[k] = '\0';
        char path[4096], hex[65];
        snprintf(path, sizeof(path), "%s/%s", dir, rel);
        if (bd_hash_file(path, NULL, hex, NULL) != 0 || strncmp(hex, p, 64) != 0) {
            fprintf(stderr, "  checksum line does not check out: %s\n", line);
            n = -1;
            break;
        }
        n++;
        line = end + 1;
    }
    free(text);
    return n;
}

static void test_app_and_checksums(void)
{
    bd_mkdirs(at("i9/P"));
    bd_mkdirs(at("i9/E"));
    bd_mkdirs(at("i9/H"));
    /* The program's folder, as it is installed. */
#ifdef _WIN32
    write_file(at("i9/app/brodalf.exe"), "the window app");
    write_file(at("i9/app/brodalf-cli.exe"), "the command line app");
#else
    write_file(at("i9/app/brodalf"), "the window app");
    write_file(at("i9/app/brodalf-cli"), "the command line app");
#endif
    static char app_dir[2048];
    snprintf(app_dir, sizeof(app_dir), "%s", at("i9/app"));
    bd_test_app_dir = app_dir;
    bd_catalog *cat = new_database("i9/db.brodalf", "i9-src/Docs", 4);
    write_file(at("i9-src/Docs/sub/deeper.txt"), "one folder down");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    int64_t p, e, h;
    REQUIRE_OK(bd_media_init(cat, at("i9/P"), "P", 0, &p), cat);
    REQUIRE_OK(bd_media_init(cat, at("i9/E"), "E", BD_MEDIA_ENCRYPTED, &e), cat);
    REQUIRE_OK(bd_media_init(cat, at("i9/H"), "H", BD_MEDIA_ENCRYPTED | BD_MEDIA_HIDE_NAMES, &h), cat);
    /* BRODALF itself is on each drive already, from when it was set up: the
     * room kept for it is no longer needed. */
    CHECK(bd_media_keep_free(cat, e) == bd_reserve_bytes(cat));
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, p, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, e, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, h, 0, &bs, quiet, NULL), cat);

    /* A list of checksums beside the list of newest copies, on the plain
     * drive only, that b3sum --check would read and that checks out. This
     * backup put nothing new on P, so it wrote neither: the ones before it
     * still hold. */
    REQUIRE_OK(bd_backup(cat, p, 0, &bs, quiet, NULL), cat);
    char name[128], sums[2048], newest[2048];
    snprintf(name, sizeof(name), "checksums-r%08lld-%s.txt", (long long)bs.catalog_revision, db_tag(cat));
    CHECK(!exists(in_folder(cat, at("i9/P"), name)));
    snprintf(name, sizeof(name), "newest-copies-r%08lld-%s.txt", (long long)bs.catalog_revision, db_tag(cat));
    CHECK(!exists(in_folder(cat, at("i9/P"), name)));
    CHECK(list_for(cat, at("i9/P"), "checksums-r", bs.catalog_revision, sums, sizeof(sums)));
    CHECK(list_for(cat, at("i9/P"), "newest-copies-r", bs.catalog_revision, newest, sizeof(newest)));
    char dir[2048];
    snprintf(dir, sizeof(dir), "%s", in_folder(cat, at("i9/P"), ""));
    int64_t copies = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT COUNT(*) FROM copies WHERE media_id=? AND state='ok' AND encrypted=0", -1, &q, NULL) ==
        SQLITE_OK) {
        sqlite3_bind_int64(q, 1, p);
        if (sqlite3_step(q) == SQLITE_ROW) copies = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    int sums_ok = check_sums(dir, sums);
    CHECK(copies >= 5 && sums_ok == copies);
    if (sums_ok != copies) fprintf(stderr, "  %d of %lld copies in %s\n", sums_ok, (long long)copies, sums);
    /* Never written over: a backup that put something new on P writes
     * new ones beside them. */
    int64_t was = size_of(sums);
    write_file(at("i9-src/Docs/sub/another.txt"), "another file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, p, 0, &bs, quiet, NULL), cat);
    CHECK(size_of(sums) == was);
    snprintf(name, sizeof(name), "checksums-r%08lld-%s.txt", (long long)bs.catalog_revision, db_tag(cat));
    CHECK(size_of(in_folder(cat, at("i9/P"), name)) > was);
    CHECK(!file_starting(in_folder(cat, at("i9/E"), ""), "checksums-r")[0]);
    CHECK(!file_starting(in_folder(cat, at("i9/H"), ""), "checksums-r")[0]);

    /* BRODALF on every drive, named for its version. */
    const char *roots[3] = {"i9/P/BRODALF", "i9/E/BRODALF", "i9/H/BRODALF"};
    char app[1024] = "", cli[1024] = "";
    for (int i = 0; i < 3; i++) {
        snprintf(cli, sizeof(cli), "%s", file_starting(at(roots[i]), "brodalf-cli-"));
        snprintf(app, sizeof(app), "%s", file_starting(at(roots[i]), "brodalf-0"));
        CHECK(cli[0] && app[0]);
        char path[2048];
        snprintf(path, sizeof(path), "%s/%s", at(roots[i]), cli);
        char *c = slurp(path);
        CHECK(strcmp(c, "the command line app") == 0);
        free(c);
    }
    /* A newer build of the same version: what is on the drive stays. */
#ifdef _WIN32
    write_file(at("i9/app/brodalf-cli.exe"), "the command line app, built again");
#else
    write_file(at("i9/app/brodalf-cli"), "the command line app, built again");
#endif
    REQUIRE_OK(bd_catalog_copy_to_media(cat, p), cat);
    char path[2048];
    snprintf(path, sizeof(path), "%s/%s", at("i9/P/BRODALF"), cli);
    char *c = slurp(path);
    CHECK(strcmp(c, "the command line app") == 0);
    free(c);

    /* None of it is taken for a database copy, a leftover or a list. */
    int found = 0;
    bd_find_catalog_copies(at("i9/P"), one_catalog_cb, &found);
    CHECK(found == 1);
    CHECK(!bd_path_is_drive_copy(path));
    CHECK(bd_checksum_list_name("checksums-r00000012.txt") && bd_checksum_list_name("CHECKSUMS-R00000012-0a1b2c3d.TXT") &&
          bd_checksum_list_name("checksums-r00000012.txt" BD_TMP_MARKER) && !bd_checksum_list_name("checksums-r.txt") &&
          !bd_checksum_list_name("checksums-r12-.txt") && !bd_newest_list_name("checksums-r00000012.txt"));
    copies_seen cs = copies_on(cat, at("i9/P"));
    for (int i = 0; i < cs.n; i++) CHECK(strstr(cs.paths[i], "catalog-r") != NULL);

    /* A copy of BRODALF that cannot be written does not fail the backup;
     * the app's log says so. */
    char log_path[2048];
    snprintf(log_path, sizeof(log_path), "%s", at("i9/app.log"));
    REQUIRE_OK(bd_applog_open(log_path), NULL);
    bd_mkdirs(at("i9/Q"));
    int64_t qid;
    char blocked[2048];
    snprintf(blocked, sizeof(blocked), "%s/%s" BD_TMP_MARKER, at("i9/Q/BRODALF"), cli);
    char in_the_way[2100];
    snprintf(in_the_way, sizeof(in_the_way), "%s/in the way.txt", blocked);
    write_file(in_the_way, "a folder where the copy would go, with something in it");
    REQUIRE_OK(bd_media_init(cat, at("i9/Q"), "Q", 0, &qid), cat);
    REQUIRE_OK(bd_backup(cat, qid, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed && !bs.newest_list_failed && bs.files_failed == 0);
    char *logged = slurp(log_path);
    CHECK(strstr(logged, "cannot copy") != NULL);
    free(logged);
    bd_test_app_dir = NULL;
    bd_catalog_close(cat);
}

/* ---- 10: a database damaged inside ---------------------------------------- */

/* Spoil the page of table in the open database, through the layer that
 * reads and writes its file, so that SQLite's own check finds it, as a
 * fault in the PC's memory would: every page has the checksum of what is
 * in it. */
static void spoil_table(bd_catalog *cat, const char *table)
{
    sqlite3_stmt *q;
    int root = 0, page = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT rootpage FROM sqlite_schema WHERE name=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, table, -1, SQLITE_STATIC);
        if (sqlite3_step(q) == SQLITE_ROW) root = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    if (sqlite3_prepare_v2(cat->db, "PRAGMA page_size", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) page = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    /* All of it in the file, none in the log. */
    sqlite3_file *f = NULL;
    unsigned char *b = page > 0 ? malloc((size_t)page) : NULL;
    sqlite3_int64 at_ = (sqlite3_int64)(root - 1) * page;
    if (!b || root < 2 || sqlite3_wal_checkpoint_v2(cat->db, "main", SQLITE_CHECKPOINT_TRUNCATE, NULL, NULL) != SQLITE_OK ||
        sqlite3_file_control(cat->db, "main", SQLITE_FCNTL_FILE_POINTER, &f) != SQLITE_OK || !f ||
        f->pMethods->xRead(f, b, page, at_) != SQLITE_OK) {
        fprintf(stderr, "cannot spoil the database for the test\n");
        exit(1);
    }
    memset(b + 8, 0xA5, 16);
    if (f->pMethods->xWrite(f, b, page, at_) != SQLITE_OK || f->pMethods->xSync(f, SQLITE_SYNC_NORMAL) != SQLITE_OK) {
        fprintf(stderr, "cannot spoil the database for the test\n");
        exit(1);
    }
    free(b);
    sqlite3_db_release_memory(cat->db);
}

static void test_damaged_database(void)
{
    bd_mkdirs(at("i10/A"));
    bd_catalog *cat = new_database("i10/db.brodalf", "i10-src/Docs", 3);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    REQUIRE_OK(bd_catalog_set_file_encrypted(cat, 1), cat); /* held in memory */
    int64_t a;
    REQUIRE_OK(bd_media_init(cat, at("i10/A"), "A", 0, &a), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(bd_catalog_check_sound(cat) == BD_OK);
    int64_t good = bs.catalog_revision;
    copies_seen before = copies_on(cat, at("i10/A"));

    /* Damaged inside: no copy of it goes on the drive, and it says so. */
    spoil_table(cat, "versions");
    CHECK(bd_catalog_check_sound(cat) == BD_ERR_FORMAT);
    bd_catalog_mark_changed(cat);
    bd_status s = bd_catalog_copy_to_media(cat, a);
    CHECK(s == BD_ERR_FORMAT);
    CHECK(strstr(bd_catalog_error(cat), "damaged, so it was not copied to the drive") != NULL);
    CHECK(copies_on(cat, at("i10/A")).n == before.n); /* 0.15.0: the damaged one was put there too */
    /* ... and the drive's record says its copy failed. */
    sqlite3_stmt *q;
    int64_t failed_ms = 0, recorded = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(failed_ms,0), COALESCE(revision,0) FROM media_catalog WHERE media_id=?", -1, &q,
                           NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, a);
        if (sqlite3_step(q) == SQLITE_ROW) {
            failed_ms = sqlite3_column_int64(q, 0);
            recorded = sqlite3_column_int64(q, 1);
        }
        sqlite3_finalize(q);
    }
    CHECK(failed_ms > 0 && recorded == good);

    /* One that got onto a drive anyway (before this check, say): it opens,
     * but the check finds it damaged, and the next older one is sound. */
    char bad[64];
    snprintf(bad, sizeof(bad), "catalog-r%08lld-%s.brodalf", (long long)bd_catalog_revision(cat) + 5, db_tag(cat));
    bd_catalog_mark_changed(cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(db_pack_to(cat, in_folder(cat, at("i10/A"), bad)) == 0);
    copies_seen now = copies_on(cat, at("i10/A"));
    bd_catalog_close(cat);
    CHECK(now.n == before.n + 1 && strstr(now.paths[0], bad) != NULL);
    REQUIRE_OK(bd_catalog_recover_with(now.paths[0], at("i10/r1.brodalf"), PASS, 0), NULL);
    bd_catalog *r1;
    REQUIRE_OK(bd_catalog_open_with(at("i10/r1.brodalf"), PASS, &r1), NULL);
    CHECK(bd_catalog_check_sound(r1) == BD_ERR_FORMAT);
    bd_catalog_close(r1);
    REQUIRE_OK(bd_catalog_recover_with(now.paths[1], at("i10/r2.brodalf"), PASS, 0), NULL);
    REQUIRE_OK(bd_catalog_open_with(at("i10/r2.brodalf"), PASS, &r1), NULL);
    CHECK(bd_catalog_check_sound(r1) == BD_OK && bd_catalog_revision(r1) == good);
    bd_catalog_close(r1);
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-still-missing-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);
    bd_test_hw_read = no_disk_known;

    test_other_copy();
    test_list_not_written();
    test_two_databases_one_drive();
    test_key_after_sheet();
    test_app_and_checksums();
    test_damaged_database();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all still-missing checks passed\n");
    return 0;
}
