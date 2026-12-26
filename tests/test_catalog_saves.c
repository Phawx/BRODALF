/* The database's numbers and its copies on the drives: a copy is a packed
 * database of the number it is named by, one for all drives of a backup and
 * sealed on an encrypted drive; the note of which copy went where, and what
 * plugging a drive in reads, change nothing; a drive gets new lists beside
 * its copy only when what they say changed. */
#include "brodalf.h"
#include "internal.h"
#include "db_names.h"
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
    snprintf(name, sizeof(name), "catalog-r%08lld-%s.brodalf", (long long)bd_catalog_revision(cat), db_tag(cat));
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

/* ---- 1d: what a drive's copy of the database is --------------------------- */

static bd_dbheader header_of(const char *path)
{
    bd_dbheader h;
    memset(&h, 0, sizeof(h));
    CHECK(bd_dbh_read(path, &h) == BD_DBH_OK);
    return h;
}

static void test_copies(void)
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

    /* Packed, of the number in its name. */
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed && bs.catalog_revision == bd_catalog_revision(cat));
    bd_dbheader h = header_of(copy_of_revision(cat, at("d/A")));
    CHECK((h.flags & BD_DBH_PACKED) && !(h.flags & BD_DBH_ENCRYPTED) && (int64_t)h.number == bd_catalog_revision(cat));
    CHECK(bd_catalog_copy_readable(cat, copy_of_revision(cat, at("d/A"))) == BD_OK);

    /* On an encrypted drive sealed, though the database is not. */
    write_file(at("d-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, e, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed);
    CHECK(bd_catalog_file_needs_passphrase(copy_of_revision(cat, at("d/E"))));
    CHECK(!bd_catalog_file_needs_passphrase(at("d/db.brodalf")));
    CHECK(bd_catalog_copy_readable(cat, copy_of_revision(cat, at("d/E"))) == BD_OK);

    /* Two drives at once: the same copy, made once, goes to both. */
    int64_t two[2] = {a, b};
    bd_backup_stats bs2[2];
    REQUIRE_OK(bd_backup_many(cat, two, 2, 0, bs2, quiet, NULL), cat);
    CHECK(!bs2[0].catalog_copy_failed && !bs2[1].catalog_copy_failed && bs2[0].catalog_revision == bs2[1].catalog_revision);
    CHECK(same_bytes(copy_of_revision(cat, at("d/A")), copy_of_revision(cat, at("d/B"))));

    /* An encrypted database's is encrypted on every drive, and needs no
     * passphrase to be made: with it forgotten too. */
    REQUIRE_OK(bd_catalog_set_file_encrypted(cat, 1), cat);
    bd_catalog_lock_key(cat);
    write_file(at("d-src/Docs/newer.txt"), "a newer file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed);
    CHECK(bd_catalog_file_needs_passphrase(copy_of_revision(cat, at("d/A"))));
    char copy[2048];
    snprintf(copy, sizeof(copy), "%s", copy_of_revision(cat, at("d/A")));
    int64_t rev = bd_catalog_revision(cat);
    bd_catalog_close(cat);

    /* Recovered from the drive: with the passphrase alone, and as a line of
     * its own that goes on from that copy. */
    CHECK(bd_catalog_recover(copy, at("d/recovered.brodalf")) == BD_ERR_PASSPHRASE);
    CHECK(!bd_catalog_file_needs_passphrase(at("d/recovered.brodalf")));
    REQUIRE_OK(bd_catalog_recover_with(copy, at("d/recovered.brodalf"), PASS, 0), NULL);
    h = header_of(copy);
    bd_dbheader r = header_of(at("d/recovered.brodalf"));
    CHECK(memcmp(h.line_id, r.line_id, 16) != 0 && memcmp(h.catalog_id, r.catalog_id, 16) == 0);
    CHECK(r.n_ancestors == h.n_ancestors + 1 && memcmp(r.ancestor[0].line, h.line_id, 16) == 0 && (int64_t)r.ancestor[0].last == rev);
    REQUIRE_OK(bd_catalog_open_with(at("d/recovered.brodalf"), PASS, &cat), NULL);
    CHECK(bd_catalog_revision(cat) >= rev && bd_catalog_check_sound(cat) == BD_OK);
    bd_catalog_close(cat);
}

/* ---- 1e: the note of which copy went where is no change ------------------- */

static void spoil(const char *path)
{
    FILE *f = bd_fopen(path, "r+b");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, n / 2, SEEK_SET);
    for (int i = 0; i < 8; i++) fputc(0x5A ^ i, f);
    fclose(f);
}

static void test_note_no_change(void)
{
    bd_mkdirs(at("n/A"));
    bd_catalog *cat = new_database("n/db.brodalf", "n-src/Docs", 3);
    int64_t a;
    REQUIRE_OK(bd_media_init(cat, at("n/A"), "A", 0, &a), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    int64_t rev = bd_catalog_revision(cat);
    CHECK(!bs.catalog_copy_failed && bs.catalog_revision == rev);

    /* The end of the job: all that is new is the note of the copy, which is
     * no change. */
    CHECK(!bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev);
    bd_media_status ms;
    REQUIRE_OK(bd_media_status_get(cat, a, &ms), cat);
    CHECK(ms.catalog_revision == rev);

    /* Opened again: the same, and a backup to the drive goes on from it. */
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("n/db.brodalf"), &cat), NULL);
    CHECK(bd_catalog_revision(cat) == rev);
    REQUIRE_OK(bd_media_connect(cat, at("n/A"), &a, quiet, NULL), cat);
    /* Plugging the drive in is a reading: nothing to save either. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev);
    write_file(at("n-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    /* One before the first file, and one after the last. */
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed && bs.catalog_revision == rev + 2);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev + 2);

    /* Anything else is saved, the note with it. */
    bd_target t;
    bd_target_get(cat, &t);
    t.copies++;
    REQUIRE_OK(bd_target_set(cat, &t), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev + 3);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("n/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_status_get(cat, a, &ms), cat);
    CHECK(ms.catalog_revision == rev + 2 && !ms.catalog_failed_ms);

    /* The note is in the file, too. */
    REQUIRE_OK(bd_media_connect(cat, at("n/A"), &a, quiet, NULL), cat);
    write_file(at("n-src/Docs/newer.txt"), "a newer file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(!bs.catalog_copy_failed && bs.catalog_revision == rev + 5);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(bd_catalog_revision(cat) == rev + 5);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("n/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_status_get(cat, a, &ms), cat);
    CHECK(bd_catalog_revision(cat) == rev + 5);
    CHECK(ms.catalog_revision == rev + 5 && !ms.catalog_failed_ms);

    /* A copy that failed is kept: the drive's problem is not lost. */
    REQUIRE_OK(bd_media_connect(cat, at("n/A"), &a, quiet, NULL), cat);
    write_file(at("n-src/Docs/newest.txt"), "the newest file");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    bd_test_spoil_catalog_copy = spoil;
    bd_backup(cat, a, 0, &bs, quiet, NULL);
    bd_test_spoil_catalog_copy = NULL;
    CHECK(bs.catalog_copy_failed);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("n/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_status_get(cat, a, &ms), cat);
    CHECK(ms.catalog_failed_ms != 0);
    bd_catalog_close(cat);
}

/* ---- 2: a new list only when what it says changed ------------------------ */

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

/* The drive's list named prefix and revision rev (no tag). */
static char *list_of(bd_catalog *cat, const char *root, const char *prefix, int64_t rev)
{
    char name[128];
    snprintf(name, sizeof(name), "%s%08lld-%s.txt", prefix, (long long)rev, db_tag(cat));
    return in_folder(cat, root, name);
}

/* 1 when the file at path holds what was[0..len) holds. */
static int holds(const char *path, const unsigned char *was, size_t len)
{
    size_t n;
    unsigned char *now = slurp(path, &n);
    int same = now && was && n == len && memcmp(now, was, n) == 0;
    free(now);
    return same;
}

/* 1 when text is somewhere in b[0..n). */
static int has_text(const unsigned char *b, size_t n, const char *text)
{
    size_t k = strlen(text);
    for (size_t i = 0; b && i + k <= n; i++)
        if (memcmp(b + i, text, k) == 0) return 1;
    return 0;
}

static void test_lists_when_changed(void)
{
    bd_mkdirs(at("l/A"));
    bd_catalog *cat = new_database("l/db.brodalf", "l-src/Docs", 4);
    int64_t a;
    REQUIRE_OK(bd_media_init(cat, at("l/A"), "A", 0, &a), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    int64_t r1 = bs.catalog_revision;
    char sums1[2048], newest1[2048];
    snprintf(sums1, sizeof(sums1), "%s", list_of(cat, at("l/A"), "checksums-r", r1));
    snprintf(newest1, sizeof(newest1), "%s", list_of(cat, at("l/A"), "newest-copies-r", r1));
    size_t sums_len, newest_len;
    unsigned char *sums_was = slurp(sums1, &sums_len), *newest_was = slurp(newest1, &newest_len);
    CHECK(sums_was && sums_len > 0 && newest_was && newest_len > 0);
    /* READ ME.txt in the drive's BRODALF folder, for someone who has only
     * the drive; one there is never written over. */
    size_t rm_len;
    unsigned char *rm = slurp(at("l/A/BRODALF/READ ME.txt"), &rm_len);
    CHECK(rm && rm_len > 100 && has_text(rm, rm_len, "Restore tab") && has_text(rm, rm_len, ".versions"));
    free(rm);
    write_file(at("l/A/BRODALF/READ ME.txt"), "my own notes");

    /* Nothing changed at all: no other copy of the database. */
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(bs.catalog_revision == r1);
    /* A backup that put nothing new there: its copy of the database, as
     * that changed, and no new lists. The ones before it go with that copy
     * too. */
    REQUIRE_OK(bd_option_set(cat, "check_days", 41), cat);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    int64_t r2 = bs.catalog_revision;
    CHECK(r2 > r1 && !bs.catalog_copy_failed && !bs.newest_list_failed && !bd_media_list_failed(cat, a));
    CHECK(exists(copy_of_revision(cat, at("l/A"))));
    CHECK(!exists(list_of(cat, at("l/A"), "checksums-r", r2)));
    CHECK(!exists(list_of(cat, at("l/A"), "newest-copies-r", r2)));
    CHECK(holds(sums1, sums_was, sums_len) && holds(newest1, newest_was, newest_len));
    CHECK(holds(at("l/A/BRODALF/READ ME.txt"), (const unsigned char *)"my own notes", 12));

    /* Something new: both lists, new files beside the old ones. */
    write_file(at("l-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    int64_t r3 = bs.catalog_revision;
    CHECK(exists(list_of(cat, at("l/A"), "checksums-r", r3)));
    CHECK(exists(list_of(cat, at("l/A"), "newest-copies-r", r3)));
    CHECK(!same_bytes(sums1, list_of(cat, at("l/A"), "checksums-r", r3)));

    /* A check that finds a copy damaged: the checksum list leaves it out
     * now, so the next copy of the database gets a new one. */
    write_file(in_folder(cat, at("l/A"), "Docs/f00.txt"), "damaged on the drive");
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, a, &cs, quiet, NULL), cat);
    CHECK(cs.bad + cs.missing == 1);
    REQUIRE_OK(bd_catalog_copy_to_media(cat, a), cat);
    int64_t r4 = bd_catalog_revision(cat);
    CHECK(r4 > r3);
    size_t n;
    unsigned char *text = slurp(list_of(cat, at("l/A"), "checksums-r", r4), &n);
    CHECK(text && n > 0);
    if (text) {
        text[n - 1] = '\0';
        CHECK(strstr((char *)text, "Docs/f00.txt") == NULL && strstr((char *)text, "Docs/f01.txt") != NULL);
    }
    free(text);

    /* None written over. */
    CHECK(holds(sums1, sums_was, sums_len) && holds(newest1, newest_was, newest_len));
    free(sums_was);
    free(newest_was);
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

    test_copies();
    test_note_no_change();
    test_lists_when_changed();

    remove_tree(base);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all catalog save tests passed");
    return 0;
}
