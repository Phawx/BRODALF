/* Opening a catalog after a power cut or a crash: a file that is damaged or
 * cut short is told apart from one that is only not there, locked or
 * wrong for the passphrase (bd_open_damaged); a save cut short before it
 * got its name is checked and finished (bd_catalog_open_note), or left as
 * it is when it is not whole; a job cut short is told the next time the
 * catalog opens ("<catalog file>.job", bd_catalog_job_cut). */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"
#include "zstd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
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

#define PASS "a passphrase for the tests"

static char base[1024];

static char *at(const char *rel)
{
    static char buf[16][2048];
    static int i = 0;
    i = (i + 1) % 16;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

/* As at, for a path kept through the test: never handed out again. */
static const char *held(const char *rel)
{
    static char buf[16][2048];
    static int i = 0;
    if (i == 16) { fprintf(stderr, "too many held paths\n"); exit(1); }
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i++];
}

static void write_bytes(const char *path, const void *data, size_t len)
{
    char *dir = bd_strdup(path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; bd_mkdirs(dir); }
    free(dir);
    FILE *f = bd_fopen(path, "wb");
    if (!f || (len && fwrite(data, 1, len, f) != len)) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fclose(f);
}

static void write_file(const char *path, const char *text)
{
    write_bytes(path, text, strlen(text));
}

/* The whole of a file (free it), its length in *len; NULL if it cannot be read. */
static unsigned char *slurp(const char *path, size_t *len)
{
    *len = 0;
    FILE *f = bd_fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 1 << 16, n = 0, got;
    unsigned char *buf = malloc(cap + 1);
    while (buf && (got = fread(buf + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) {
            unsigned char *more = realloc(buf, cap * 2 + 1);
            if (!more) { free(buf); buf = NULL; break; }
            buf = more;
            cap *= 2;
        }
    }
    fclose(f);
    if (buf) buf[n] = '\0';
    *len = n;
    return buf;
}

static void copy_file(const char *from, const char *to)
{
    size_t n;
    unsigned char *b = slurp(from, &n);
    if (!b) { fprintf(stderr, "cannot read %s\n", from); exit(1); }
    write_bytes(to, b, n);
    free(b);
}

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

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

/* A new database with one backup root of a few files, saved. */
static bd_catalog *new_database(const char *rel, const char *src_rel, int files)
{
    for (int i = 0; i < files; i++) {
        char name[256], text[128];
        snprintf(name, sizeof(name), "%s/f%02d.txt", src_rel, i);
        snprintf(text, sizeof(text), "%s file %d", src_rel, i);
        write_file(at(name), text);
    }
    char *dir = bd_strdup(at(rel));
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; bd_mkdirs(dir); }
    free(dir);
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at(rel), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at(src_rel), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    return cat;
}

/* Open path (with the passphrase when pass is set): the status, and the
 * catalog closed again. */
static bd_status try_open(const char *path, const char *pass)
{
    bd_catalog *cat = NULL;
    bd_status s = pass ? bd_catalog_open_with(path, pass, &cat) : bd_catalog_open(path, &cat);
    if (s == BD_OK) bd_catalog_close(cat);
    return s;
}

/* A copy of the plain catalog at from, at to, with its database damaged
 * as how says and packed again as a whole zstd stream with its checksum:
 * 1, the page after SQLite's header overwritten (the table of tables);
 * 2, SQLite's header itself (not a database); 3, a page in the middle. */
static void damaged_inside(const char *from, const char *to, int how)
{
    size_t n;
    unsigned char *in = slurp(from, &n);
    if (!in || n < 16) { fprintf(stderr, "cannot read %s\n", from); exit(1); }
    unsigned long long size = ZSTD_getFrameContentSize(in + 16, n - 16);
    if (size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR) size = 64u << 20;
    unsigned char *db = malloc((size_t)size);
    size_t got = ZSTD_decompress(db, (size_t)size, in + 16, n - 16);
    if (ZSTD_isError(got) || got < 4096) { fprintf(stderr, "cannot unpack %s\n", from); exit(1); }
    unsigned page = ((unsigned)db[16] << 8) | db[17];
    if (page == 1) page = 65536;
    if (how == 1) memset(db + 100, 0xAB, page - 100);
    else if (how == 2) memset(db, 0x5A, 100);
    else memset(db + (got / page / 2) * page, 0x5A, page);
    size_t cap = ZSTD_compressBound(got);
    unsigned char *out = malloc(cap + 16);
    memcpy(out, in, 16);
    ZSTD_CCtx *c = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(c, ZSTD_c_checksumFlag, 1);
    size_t on = ZSTD_compress2(c, out + 16, cap, db, got);
    ZSTD_freeCCtx(c);
    if (ZSTD_isError(on)) { fprintf(stderr, "cannot pack\n"); exit(1); }
    write_bytes(to, out, on + 16);
    free(in);
    free(db);
    free(out);
}

/* ---- 1: a damaged file is told apart ------------------------------------- */

static void test_damaged(void)
{
    bd_catalog *cat = new_database("a/db.brodalf", "a-src/Docs", 4);
    bd_catalog_close(cat);
    const char *good = held("a/db.brodalf");
    size_t n;
    unsigned char *whole = slurp(good, &n);
    CHECK(whole && n > 200);

    /* Whole: opens, not damaged. */
    CHECK(try_open(good, NULL) == BD_OK);
    CHECK(bd_open_damaged() == 0);

    /* Cut short: half of it, and the header alone. */
    write_bytes(at("a/half.brodalf"), whole, n / 2);
    CHECK(try_open(at("a/half.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    CHECK(strstr(bd_open_error(), " is damaged") != NULL);
    write_bytes(at("a/head.brodalf"), whole, 10);
    CHECK(try_open(at("a/head.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    write_bytes(at("a/head16.brodalf"), whole, 16);
    CHECK(try_open(at("a/head16.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);

    /* A good open after a damaged one says not damaged. */
    CHECK(try_open(good, NULL) == BD_OK);
    CHECK(bd_open_damaged() == 0);

    /* Empty, and all zeros: as a disk can leave a file whose data never
     * got there. */
    write_bytes(at("a/empty.brodalf"), "", 0);
    CHECK(try_open(at("a/empty.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    unsigned char *zeros = calloc(1, n);
    write_bytes(at("a/zeros.brodalf"), zeros, n);
    CHECK(try_open(at("a/zeros.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    CHECK(strstr(bd_open_error(), " is damaged") != NULL);
    /* Not named as a catalog and not starting as one: some other file. */
    write_bytes(at("a/zeros.dat"), zeros, n);
    CHECK(try_open(at("a/zeros.dat"), NULL) == BD_ERR_FORMAT);
    CHECK(bd_open_damaged() == 0);
    write_file(at("a/notes.txt"), "a note, not a catalog");
    CHECK(try_open(at("a/notes.txt"), NULL) == BD_ERR_FORMAT);
    CHECK(bd_open_damaged() == 0);
    free(zeros);

    /* A whole zstd stream, its checksum right, around a database SQLite
     * finds malformed, or not a database at all. */
    damaged_inside(good, at("a/badsql.brodalf"), 1);
    CHECK(try_open(at("a/badsql.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    damaged_inside(good, at("a/notdb.brodalf"), 2);
    CHECK(try_open(at("a/notdb.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);

    /* A byte changed in the stream: its checksum fails. */
    unsigned char *flipped = malloc(n);
    memcpy(flipped, whole, n);
    flipped[n - 6] ^= 0x40;
    write_bytes(at("a/flipped.brodalf"), flipped, n);
    CHECK(try_open(at("a/flipped.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    /* Something after the stream. */
    memcpy(flipped, whole, n);
    unsigned char *longer = malloc(n + 64);
    memcpy(longer, whole, n);
    memset(longer + n, 0, 64);
    write_bytes(at("a/longer.brodalf"), longer, n + 64);
    CHECK(try_open(at("a/longer.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    free(longer);

    /* A newer format: not damaged. */
    memcpy(flipped, whole, n);
    flipped[8] = 99;
    write_bytes(at("a/newer.brodalf"), flipped, n);
    CHECK(try_open(at("a/newer.brodalf"), NULL) == BD_ERR_FORMAT);
    CHECK(bd_open_damaged() == 0);
    free(flipped);

    /* Not there; open in another BRODALF: not damaged. */
    CHECK(try_open(at("a/none.brodalf"), NULL) == BD_ERR_NOT_FOUND);
    CHECK(bd_open_damaged() == 0);
    REQUIRE_OK(bd_catalog_open(good, &cat), NULL);
    bd_catalog *again = NULL;
    write_bytes(at("a/half.brodalf"), whole, n / 2);
    CHECK(try_open(at("a/half.brodalf"), NULL) != BD_OK && bd_open_damaged() == 1);
    CHECK(bd_catalog_open(good, &again) == BD_ERR_LOCKED);
    CHECK(bd_open_damaged() == 0);
    bd_catalog_close(cat);

    /* Encrypted: no passphrase or a wrong one is not damage; its sealed
     * stream cut short, or its key block, is. */
    cat = new_database("a/enc.brodalf", "a-src/Enc", 3);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    REQUIRE_OK(bd_catalog_set_file_encrypted(cat, 1), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    CHECK(try_open(at("a/enc.brodalf"), PASS) == BD_OK && bd_open_damaged() == 0);
    CHECK(try_open(at("a/enc.brodalf"), NULL) == BD_ERR_PASSPHRASE && bd_open_damaged() == 0);
    CHECK(try_open(at("a/enc.brodalf"), "not the passphrase") == BD_ERR_PASSPHRASE && bd_open_damaged() == 0);
    size_t en;
    unsigned char *enc = slurp(at("a/enc.brodalf"), &en);
    write_bytes(at("a/enc-cut.brodalf"), enc, en - 40);
    CHECK(try_open(at("a/enc-cut.brodalf"), PASS) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    write_bytes(at("a/enc-key.brodalf"), enc, 16 + 50);
    CHECK(try_open(at("a/enc-key.brodalf"), PASS) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    free(enc);
    free(whole);
}

/* ---- 2: a save cut short before it got its name --------------------------- */

static void test_cut_short_save(void)
{
    bd_catalog *cat = new_database("b/db.brodalf", "b-src/Docs", 4);
    char uuid[37];
    snprintf(uuid, sizeof(uuid), "%s", bd_catalog_uuid(cat));
    int64_t revision = bd_catalog_revision(cat);
    bd_catalog_close(cat);
    const char *path = held("b/db.brodalf"), *saving = held("b/db.brodalf.saving");
    copy_file(path, at("b/kept.brodalf"));

    /* An open that finds nothing to finish says nothing. */
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_open_note(cat) == NULL);
    bd_catalog_close(cat);

    /* FAT and exFAT: the old file gone, the whole new save beside it. */
    REQUIRE_OK(bd_rename_noreplace(path, saving) == 0 ? BD_OK : BD_ERR_IO, NULL);
    CHECK(!bd_catalog_file_needs_passphrase(path));
    /* Nothing new is made over it. */
    bd_catalog *made = NULL;
    CHECK(bd_catalog_create(path, &made) == BD_ERR_EXISTS);
    CHECK(strstr(bd_open_error(), ".saving") != NULL);
    CHECK(exists(saving) && !exists(path));
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_open_note(cat) != NULL);
    CHECK(strcmp(bd_catalog_uuid(cat), uuid) == 0);
    CHECK(bd_catalog_revision(cat) == revision);
    CHECK(!bd_catalog_unsaved(cat));
    CHECK(exists(path) && !exists(saving));
    CHECK(same_bytes(path, at("b/kept.brodalf")));
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_open_note(cat) == NULL);
    bd_catalog_close(cat);

    /* Not whole: cut short, or a database inside that is damaged. Left as
     * it is, and the open fails as for a file not there, naming it. */
    size_t n;
    unsigned char *whole = slurp(path, &n);
    REQUIRE_OK(bd_remove(path) == 0 ? BD_OK : BD_ERR_IO, NULL);
    write_bytes(saving, whole, n - 30);
    copy_file(saving, at("b/cut.saving"));
    CHECK(try_open(path, NULL) == BD_ERR_NOT_FOUND);
    CHECK(bd_open_damaged() == 0);
    CHECK(strstr(bd_open_error(), "db.brodalf.saving") != NULL);
    CHECK(!exists(path) && same_bytes(saving, at("b/cut.saving")));
    damaged_inside(at("b/kept.brodalf"), saving, 3);
    copy_file(saving, at("b/bad.saving"));
    CHECK(try_open(path, NULL) == BD_ERR_NOT_FOUND);
    CHECK(!exists(path) && same_bytes(saving, at("b/bad.saving")));
    damaged_inside(at("b/kept.brodalf"), saving, 1);
    CHECK(try_open(path, NULL) == BD_ERR_NOT_FOUND);
    CHECK(!exists(path) && exists(saving));

    /* With the catalog file there, a save beside it is the one cut short
     * before it was whole: the catalog opens as it is, and the save is
     * left for the next save to write again. */
    write_bytes(path, whole, n);
    write_bytes(saving, whole, n / 3);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_open_note(cat) == NULL);
    CHECK(exists(saving));
    bd_catalog_close(cat);
    bd_remove(saving);
    free(whole);

    /* Encrypted: the passphrase is asked for (by the save), and only then
     * is the save checked and finished. */
    cat = new_database("b/enc.brodalf", "b-src/Enc", 3);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    REQUIRE_OK(bd_catalog_set_file_encrypted(cat, 1), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    const char *epath = held("b/enc.brodalf"), *esaving = held("b/enc.brodalf.saving");
    copy_file(epath, at("b/enc-kept.brodalf"));
    REQUIRE_OK(bd_rename_noreplace(epath, esaving) == 0 ? BD_OK : BD_ERR_IO, NULL);
    CHECK(bd_catalog_file_needs_passphrase(epath));
    CHECK(try_open(epath, NULL) == BD_ERR_PASSPHRASE);
    CHECK(try_open(epath, "not the passphrase") == BD_ERR_PASSPHRASE);
    CHECK(!exists(epath) && same_bytes(esaving, at("b/enc-kept.brodalf")));
    REQUIRE_OK(bd_catalog_open_with(epath, PASS, &cat), NULL);
    CHECK(bd_catalog_open_note(cat) != NULL);
    CHECK(bd_catalog_is_unlocked(cat));
    bd_catalog_close(cat);
    CHECK(exists(epath) && !exists(esaving) && same_bytes(epath, at("b/enc-kept.brodalf")));
    /* An encrypted save cut short is left as it is too. */
    size_t en;
    unsigned char *enc = slurp(epath, &en);
    bd_remove(epath);
    write_bytes(esaving, enc, en - 20);
    CHECK(try_open(epath, PASS) == BD_ERR_NOT_FOUND);
    CHECK(!exists(epath) && exists(esaving));
    free(enc);
}

/* The revision of the catalog file at path, opened apart (0 if it does not open). */
static int64_t revision_of(const char *path)
{
    bd_catalog *c;
    if (bd_catalog_open(path, &c) != BD_OK) return 0;
    int64_t r = bd_catalog_revision(c);
    bd_catalog_close(c);
    return r;
}

/* A save that reached its place but that the disk did not confirm is told
 * apart from one that failed (BD_ERR_NOT_CONFIRMED): the file holds it,
 * the catalog stays unsaved, and the next save writes it again. A save
 * left in .saving alone takes the file's name before a new save is made
 * over it; Recover leaves such a save alone. */
static void test_save_not_confirmed(void)
{
    bd_catalog *cat = new_database("n/db.brodalf", "n-src/Docs", 3);
    const char *path = held("n/db.brodalf"), *saving = held("n/db.brodalf.saving");
    int64_t r0 = bd_catalog_revision(cat);

    /* Renamed, not confirmed. */
    bd_catalog_mark_changed(cat);
    bd_test_rename_unconfirmed = "/n/db.brodalf";
    CHECK(bd_catalog_save(cat) == BD_ERR_NOT_CONFIRMED);
    bd_test_rename_unconfirmed = NULL;
    CHECK(strstr(bd_catalog_error(cat), "did not confirm") != NULL);
    CHECK(!exists(saving));
    copy_file(path, at("n/then.brodalf"));
    CHECK(revision_of(at("n/then.brodalf")) == r0 + 1);
    CHECK(bd_catalog_unsaved(cat));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!bd_catalog_unsaved(cat) && bd_catalog_revision(cat) == r0 + 2);

    /* The last save in .saving alone (a replace on FAT that removed the
     * file and did not rename): it takes the name first, then the new
     * save goes over it as usual. */
    copy_file(path, at("n/kept.brodalf"));
    REQUIRE_OK(bd_rename_noreplace(path, saving) == 0 ? BD_OK : BD_ERR_IO, NULL);
    bd_catalog_mark_changed(cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(exists(path) && !exists(saving));
    copy_file(path, at("n/now.brodalf"));
    CHECK(revision_of(at("n/now.brodalf")) == r0 + 3);
    bd_catalog_close(cat);

    /* Recover leaves a save cut short at its place alone. */
    const char *rec = held("n/rec.brodalf"), *rec_saving = held("n/rec.brodalf.saving");
    copy_file(at("n/kept.brodalf"), rec_saving);
    CHECK(bd_catalog_recover(at("n/now.brodalf"), rec) == BD_ERR_EXISTS);
    CHECK(strstr(bd_open_error(), "rec.brodalf.saving") != NULL);
    CHECK(!exists(rec) && same_bytes(rec_saving, at("n/kept.brodalf")));
    /* Opening finishes that save; then there is a file to recover over:
     * no more. */
    REQUIRE_OK(bd_catalog_open(rec, &cat), NULL);
    CHECK(bd_catalog_open_note(cat) != NULL);
    bd_catalog_close(cat);
    CHECK(exists(rec) && !exists(rec_saving));
    CHECK(bd_catalog_recover(at("n/now.brodalf"), rec) == BD_ERR_EXISTS);

    /* A recovered copy the disk did not confirm: there, and it opens. */
    const char *rec2 = held("n/rec2.brodalf");
    bd_test_rename_unconfirmed = "/n/rec2.brodalf";
    CHECK(bd_catalog_recover(at("n/now.brodalf"), rec2) == BD_ERR_NOT_CONFIRMED);
    bd_test_rename_unconfirmed = NULL;
    CHECK(strstr(bd_open_error(), "did not confirm") != NULL);
    CHECK(same_bytes(rec2, at("n/now.brodalf")));
    CHECK(revision_of(rec2) == r0 + 3);
}

/* ---- 3: jobs cut short ----------------------------------------------------- */

typedef struct {
    const char *marker;
    const char *aside;
    int calls, seen_marker, copied;
} watch_ctx;

/* During a job: the marker is there (and, when aside is set, a copy of it
 * is kept there, as a power cut would leave it). */
static void watch_marker(void *ctx, const bd_progress *p)
{
    (void)p;
    watch_ctx *w = ctx;
    w->calls++;
    if (exists(w->marker)) {
        w->seen_marker = 1;
        if (w->aside && !w->copied) {
            copy_file(w->marker, w->aside);
            w->copied = 1;
        }
    }
}

/* The uuid the catalog gives a drive. */
static char *media_uuid_of(bd_catalog *cat, int64_t media_id)
{
    static char out[64];
    out[0] = '\0';
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT uuid FROM media WHERE id=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, media_id);
        if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0))
            snprintf(out, sizeof(out), "%s", (const char *)sqlite3_column_text(st, 0));
    }
    sqlite3_finalize(st);
    return out;
}

static void test_jobs_cut(void)
{
    bd_mkdirs(at("c/D"));
    bd_mkdirs(at("c/E"));
    bd_catalog *cat = new_database("c/db.brodalf", "c-src/Docs", 5);
    int64_t d, e;
    REQUIRE_OK(bd_media_init(cat, at("c/D"), "Drive D", 0, &d), cat);
    REQUIRE_OK(bd_media_init(cat, at("c/E"), "Drive E", 0, &e), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    char d_uuid[64];
    snprintf(d_uuid, sizeof(d_uuid), "%s", media_uuid_of(cat, d));
    CHECK(d_uuid[0]);
    const char *path = held("c/db.brodalf"), *marker = held("c/db.brodalf.job"), *aside = held("c/aside.job");
    bd_job_cut jc;
    CHECK(bd_catalog_job_cut(cat, &jc) == 0 && jc.count == 0 && !exists(marker));

    /* A job running is in the marker, written before it starts. */
    int64_t before = bd_now_ms();
    int64_t j = bd_job_start(cat, "backup", d);
    CHECK(exists(marker));
    CHECK(!exists(at("c/db.brodalf.job.brodalf-tmp")));
    size_t n;
    char *text = (char *)slurp(marker, &n);
    CHECK(text && strncmp(text, "BRODALF jobs running, format 1\n", 31) == 0);
    CHECK(text && strstr(text, "\ncatalog\t") != NULL && strstr(text, bd_catalog_uuid(cat)) != NULL);
    CHECK(text && strstr(text, "\tbackup\t") != NULL && strstr(text, "\tDrive D\t") != NULL);
    free(text);
    copy_file(marker, aside);
    /* Ended, with what it did not saved yet: still named until the save
     * that has it (critique 0.22.0, 7). Saved: gone. */
    bd_job_finish(cat, j, "done", 0, 0, 0);
    CHECK(exists(marker));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!exists(marker));
    bd_catalog_close(cat);

    /* Cut short: the marker stays. The next open tells it. */
    copy_file(aside, marker);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1);
    CHECK(strcmp(jc.kind, "backup") == 0 && jc.count == 1);
    CHECK(strcmp(jc.media_label, "Drive D") == 0 && strcmp(jc.media_uuid, d_uuid) == 0);
    CHECK(jc.media_id == d); /* found by its ID, whatever it is called now */
    CHECK(jc.detail[0] == '\0');
    CHECK(jc.started_ms >= before && jc.started_ms <= bd_now_ms());
    bd_catalog_close(cat);
    /* An open that does not ask to forget it leaves it. */
    CHECK(exists(marker));
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1);

    /* A job that starts before it was seen keeps it in the marker, and it
     * stays when that job ends. */
    const char *odd = "c:\\restored\there\nand \\ there";
    int64_t r = bd_job_start_ex(cat, "restore", 0, odd);
    text = (char *)slurp(marker, &n);
    CHECK(text && strstr(text, "\tbackup\t") != NULL && strstr(text, "\trestore\t") != NULL);
    free(text);
    copy_file(marker, aside);
    bd_job_finish(cat, r, "done", 0, 0, 0);
    CHECK(exists(marker));
    text = (char *)slurp(marker, &n);
    CHECK(text && strstr(text, "\tbackup\t") != NULL && strstr(text, "\trestore\t") != NULL);
    free(text);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(exists(marker));
    text = (char *)slurp(marker, &n);
    CHECK(text && strstr(text, "\tbackup\t") != NULL && strstr(text, "\trestore\t") == NULL);
    free(text);
    /* Seen: forgotten, and the file goes. */
    bd_catalog_job_cut_seen(cat);
    CHECK(!exists(marker));
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    bd_catalog_close(cat);

    /* Both of those cut short: the first first, the restore's destination
     * as it was, odd characters and all. */
    copy_file(aside, marker);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && jc.count == 2 && strcmp(jc.kind, "backup") == 0);
    bd_catalog_job_cut_seen(cat);
    bd_catalog_close(cat);
    write_file(aside, "");
    {
        /* The restore alone. */
        REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
        r = bd_job_start_ex(cat, "restore", 0, odd);
        copy_file(marker, aside);
        bd_job_finish(cat, r, "stopped", 0, 0, 0);
        bd_catalog_close(cat);
        copy_file(aside, marker);
        REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
        CHECK(bd_catalog_job_cut(cat, &jc) == 1 && jc.count == 1);
        CHECK(strcmp(jc.kind, "restore") == 0 && strcmp(jc.detail, odd) == 0);
        CHECK(jc.media_uuid[0] == '\0' && jc.media_label[0] == '\0' && jc.media_id == 0);
        bd_catalog_job_cut_seen(cat);
    }

    /* A backup to two drives at once is a job for each. */
    int64_t j1 = bd_job_start(cat, "backup", d), j2 = bd_job_start(cat, "backup", e);
    copy_file(marker, aside);
    bd_job_finish(cat, j1, "done", 0, 0, 0);
    CHECK(exists(marker));
    bd_job_finish(cat, j2, "done", 0, 0, 0);
    CHECK(exists(marker));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!exists(marker));
    bd_catalog_close(cat);
    copy_file(aside, marker);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && jc.count == 2 && strcmp(jc.media_label, "Drive D") == 0);
    bd_catalog_job_cut_seen(cat);
    CHECK(!exists(marker));

    /* A scan leaves none; a real backup has one while it runs and none
     * after; a check and a read back too. */
    int64_t found;
    REQUIRE_OK(bd_media_connect(cat, at("c/D"), &found, quiet, NULL), cat);
    CHECK(found == d);
    watch_ctx w = {marker, NULL, 0, 0, 0};
    bd_catalog_set_progress(cat, watch_marker, &w);
    write_file(at("c-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(w.calls > 0 && !w.seen_marker);
    w.calls = 0;
    w.aside = aside;
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied > 0);
    CHECK(w.calls > 0 && w.seen_marker && w.copied);
    CHECK(!exists(marker));
    w.calls = w.seen_marker = w.copied = 0;
    w.aside = NULL;
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, d, &cs, quiet, NULL), cat);
    CHECK(w.calls > 0 && w.seen_marker);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!exists(marker));
    w.calls = w.seen_marker = 0;
    REQUIRE_OK(bd_media_verify(cat, d, 0, &cs, quiet, NULL), cat);
    CHECK(w.calls > 0 && w.seen_marker);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!exists(marker));
    bd_catalog_set_progress(cat, NULL, NULL);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    /* The backup's marker, as a power cut during it leaves it. */
    copy_file(aside, marker);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && strcmp(jc.kind, "backup") == 0 && strcmp(jc.media_label, "Drive D") == 0);
    bd_catalog_job_cut_seen(cat);
    bd_catalog_close(cat);

    /* The same marker with Windows line ends (written or edited as text
     * there) reads the same, drive and all. */
    {
        size_t an = 0;
        char *a = (char *)slurp(aside, &an);
        char *crlf = a ? malloc(an * 2 + 1) : NULL;
        CHECK(a != NULL && crlf != NULL);
        if (a && crlf) {
            size_t k = 0;
            for (size_t i = 0; i < an; i++) {
                if (a[i] == '\n') crlf[k++] = '\r';
                crlf[k++] = a[i];
            }
            crlf[k] = 0;
            write_file(marker, crlf);
            REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
            CHECK(bd_catalog_job_cut(cat, &jc) == 1 && strcmp(jc.kind, "backup") == 0 && jc.media_id == d &&
                  strcmp(jc.media_label, "Drive D") == 0);
            bd_catalog_job_cut_seen(cat);
            bd_catalog_close(cat);
            CHECK(!exists(marker));
        }
        free(crlf);
        free(a);
    }

    /* A drive ID this catalog does not know (an older copy of it, say):
     * no drive, only the name it had. */
    {
        char m[512];
        REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
        snprintf(m, sizeof(m), "BRODALF jobs running, format 1\ncatalog\t%s\njob\t1700000000000\tcheck\t%s\tDrive D\t\n",
                 bd_catalog_uuid(cat), "00000000-0000-4000-8000-0000000000aa");
        bd_catalog_close(cat);
        write_file(marker, m);
        REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
        CHECK(bd_catalog_job_cut(cat, &jc) == 1 && jc.media_id == 0 && strcmp(jc.media_label, "Drive D") == 0);
        bd_catalog_job_cut_seen(cat);
        bd_catalog_close(cat);
        CHECK(!exists(marker));
    }

    /* A marker another catalog left at this path, or one that is not a
     * marker at all, tells nothing (and is left be). */
    write_file(marker, "BRODALF jobs running, format 1\ncatalog\t00000000-0000-4000-8000-000000000000\n"
                       "job\t1700000000000\tbackup\t\tOld drive\t\n");
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    bd_catalog_close(cat);
    CHECK(exists(marker));
    write_file(marker, "not a marker\njob\t1\tbackup\t\t\t\n");
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    /* A job's own marker replaces it, and goes when the job ends. */
    j = bd_job_start(cat, "check", d);
    text = (char *)slurp(marker, &n);
    CHECK(text && strncmp(text, "BRODALF jobs running", 20) == 0 && strstr(text, "\tcheck\t") != NULL);
    free(text);
    bd_job_finish(cat, j, "done", 0, 0, 0);
    /* Closed with no save after it: it goes then, as before. */
    CHECK(exists(marker));
    bd_catalog_close(cat);
    CHECK(!exists(marker));

#ifndef _WIN32
    /* A real crash: the process ends in the middle of a job. */
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        bd_catalog *child = NULL;
        if (bd_catalog_open(path, &child) != BD_OK) _exit(2);
        bd_job_start(child, "drive test", e);
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    /* Elsewhere than Windows the lock a crash leaves is removed by hand. */
    bd_remove(at("c/db.brodalf.lock"));
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && strcmp(jc.kind, "drive test") == 0 && strcmp(jc.media_label, "Drive E") == 0);
    bd_catalog_job_cut_seen(cat);
    bd_catalog_close(cat);
    CHECK(!exists(marker));

    /* The process ends after the job ended but before the save that has
     * what it did: the marker is still there, and the next open says so
     * (critique 0.22.0, 7; it used to go before the save). */
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        bd_catalog *child = NULL;
        if (bd_catalog_open(path, &child) != BD_OK) _exit(2);
        int64_t cj = bd_job_start(child, "backup", d);
        bd_job_finish(child, cj, "done", 1, 0, 1);
        _exit(0);
    }
    status = 0;
    waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    bd_remove(at("c/db.brodalf.lock"));
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && strcmp(jc.kind, "backup") == 0 && strcmp(jc.media_label, "Drive D") == 0);
    bd_catalog_job_cut_seen(cat);
    bd_catalog_close(cat);
    CHECK(!exists(marker));
#endif
}

/* ---- 4: a recovery sheet is there whole or not at all ---------------------- */

static void test_sheet(void)
{
    bd_catalog *cat = new_database("s/db.brodalf", "s-src/Docs", 2);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, PASS), cat);
    const char *sheet = held("s/sheet.html");
    /* A sheet printed before, and a file that happens to have the temp
     * file's name: the first is replaced only once the new sheet is whole,
     * the second never touched. */
    write_file(sheet, "an older sheet");
    write_file(at("s/sheet.html.brodalf-tmp"), "someone's own file");
    char key[BD_RECOVERY_KEY_SIZE];
    REQUIRE_OK(bd_catalog_new_recovery_sheet(cat, sheet, key), cat);
    CHECK(bd_catalog_has_recovery_key(cat));
    size_t n;
    char *text = (char *)slurp(sheet, &n);
    CHECK(text && strstr(text, "BRODALF recovery sheet") != NULL && strstr(text, "</html>") != NULL);
    CHECK(text && key[0] && strstr(text, key) != NULL);
    free(text);
    text = (char *)slurp(at("s/sheet.html.brodalf-tmp"), &n);
    CHECK(text && strcmp(text, "someone's own file") == 0);
    free(text);
    CHECK(!exists(at("s/sheet.html.1.brodalf-tmp")));
    /* One that cannot be written: nothing is left, the key stays the one
     * the sheet above holds. */
    char key2[BD_RECOVERY_KEY_SIZE];
    CHECK(bd_catalog_new_recovery_sheet(cat, at("s/no such folder/sheet.html"), key2) == BD_ERR_IO);
    CHECK(key2[0] == '\0');
    CHECK(!exists(at("s/no such folder")));
    REQUIRE_OK(bd_catalog_unlock_recovery(cat, key), cat);
    /* Written again over itself: whole, and no temp file left. */
    REQUIRE_OK(bd_write_recovery_sheet(cat, sheet, NULL), cat);
    text = (char *)slurp(sheet, &n);
    CHECK(text && strstr(text, "</html>") != NULL);
    free(text);
    CHECK(!exists(at("s/sheet.html.1.brodalf-tmp")));
    bd_catalog_close(cat);
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-open-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);

    test_damaged();
    test_cut_short_save();
    test_save_not_confirmed();
    test_jobs_cut();
    test_sheet();

    remove_tree(base);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("all open recovery tests passed");
    return 0;
}
