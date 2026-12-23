/* Opening a catalog after a power cut or a crash: a file that is damaged or
 * cut short is told apart from one that is only not there, locked or
 * wrong for the passphrase (bd_open_damaged); a job cut short is told the
 * next time the catalog opens (bd_catalog_job_cut). */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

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

    /* Another file's page in the place of one: whole in itself, and not
     * this file's. */
    unsigned char *mixed = malloc(n);
    memcpy(mixed, whole, n);
    memcpy(mixed + 4 * 4096, whole + 5 * 4096, 4096);
    write_bytes(at("a/mixed.brodalf"), mixed, n);
    CHECK(try_open(at("a/mixed.brodalf"), NULL) != BD_OK);
    CHECK(bd_open_damaged() == 1);
    free(mixed);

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

/* ---- 3: jobs cut short ----------------------------------------------------- */

/* During a job: is it noted, and (once) the database as a power cut would
 * leave it, with what is in its log. */
typedef struct {
    bd_catalog *cat;
    const char *path, *aside;
    int calls, noted, copied;
} watch_ctx;

static void keep_as_cut(const char *path, const char *aside)
{
    char *wal = bd_sprintf("%s-wal", path), *aside_wal = bd_sprintf("%s-wal", aside);
    bd_remove(aside);
    bd_remove(aside_wal);
    copy_file(path, aside);
    if (exists(wal)) copy_file(wal, aside_wal);
    free(wal);
    free(aside_wal);
}

static void watch_job(void *ctx, const bd_progress *p)
{
    (void)p;
    watch_ctx *w = ctx;
    w->calls++;
    if (!bd_jobs_running(w->cat)) return;
    w->noted = 1;
    if (w->aside && !w->copied) {
        keep_as_cut(w->path, w->aside);
        w->copied = 1;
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
    const char *path = held("c/db.brodalf"), *aside = held("c/aside.brodalf");
    bd_job_cut jc;
    CHECK(bd_catalog_job_cut(cat, &jc) == 0 && jc.count == 0 && !bd_jobs_running(cat));

    /* A job running is on the disk before it does anything, and is no change
     * that makes the drives' copies old. Ended, it is gone. */
    int64_t before = bd_now_ms(), rev = bd_catalog_revision(cat);
    int64_t j = bd_job_start(cat, "backup", d);
    CHECK(bd_jobs_running(cat) && bd_catalog_job_cut(cat, &jc) == 0);
    keep_as_cut(path, aside);
    bd_job_finish(cat, j, "done", 0, 0, 0);
    CHECK(!bd_jobs_running(cat));
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    bd_catalog_close(cat);

    /* Cut short: the next open tells it, with what a reader sees too. */
    REQUIRE_OK(bd_catalog_open_read(aside, NULL, 0, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && strcmp(jc.kind, "backup") == 0);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(aside, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1);
    CHECK(strcmp(jc.kind, "backup") == 0 && jc.count == 1);
    CHECK(strcmp(jc.media_label, "Drive D") == 0 && strcmp(jc.media_uuid, d_uuid) == 0);
    CHECK(jc.media_id == d); /* found by its ID, whatever it is called now */
    CHECK(jc.detail[0] == '\0');
    CHECK(jc.started_ms >= before && jc.started_ms <= bd_now_ms());
    CHECK(bd_catalog_revision(cat) >= rev);
    bd_catalog_close(cat);
    /* Not said to be seen: it stays. */
    REQUIRE_OK(bd_catalog_open(aside, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1);

    /* A job that starts and ends before it was seen leaves it there. */
    const char *odd = "c:\\restored\there\nand \\ there";
    int64_t r = bd_job_start_ex(cat, "restore", 0, odd);
    const char *both = held("c/both.brodalf");
    keep_as_cut(aside, both);
    bd_job_finish(cat, r, "done", 0, 0, 0);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && jc.count == 1 && strcmp(jc.kind, "backup") == 0);
    /* Seen: forgotten. */
    bd_catalog_job_cut_seen(cat);
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(aside, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 0);
    bd_catalog_close(cat);

    /* Both of those cut short: the first first, the restore's destination
     * as it was, odd characters and all. */
    REQUIRE_OK(bd_catalog_open(both, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && jc.count == 2 && strcmp(jc.kind, "backup") == 0);
    CHECK(bd_catalog_job_cut_at(cat, 1, &jc) == 1 && strcmp(jc.kind, "restore") == 0 && strcmp(jc.detail, odd) == 0);
    CHECK(jc.media_uuid[0] == '\0' && jc.media_label[0] == '\0' && jc.media_id == 0);
    bd_catalog_close(cat);

    /* A backup to two drives at once is a job for each. */
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    int64_t j1 = bd_job_start(cat, "backup", d), j2 = bd_job_start(cat, "backup", e);
    keep_as_cut(path, aside);
    bd_job_finish(cat, j1, "done", 0, 0, 0);
    CHECK(bd_jobs_running(cat));
    bd_job_finish(cat, j2, "done", 0, 0, 0);
    CHECK(!bd_jobs_running(cat));
    bd_catalog *was;
    REQUIRE_OK(bd_catalog_open(aside, &was), NULL);
    CHECK(bd_catalog_job_cut(was, &jc) == 1 && jc.count == 2 && strcmp(jc.media_label, "Drive D") == 0);
    bd_catalog_close(was);

    /* A scan leaves none; a real backup has one while it runs and none
     * after; a check and a read back too. */
    int64_t found;
    REQUIRE_OK(bd_media_connect(cat, at("c/D"), &found, quiet, NULL), cat);
    CHECK(found == d);
    watch_ctx w = {cat, path, NULL, 0, 0, 0};
    bd_catalog_set_progress(cat, watch_job, &w);
    write_file(at("c-src/Docs/new.txt"), "a new file");
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(w.calls > 0 && !w.noted);
    w.calls = 0;
    w.aside = aside;
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, d, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied > 0);
    CHECK(w.calls > 0 && w.noted && w.copied);
    CHECK(!bd_jobs_running(cat));
    w.calls = w.noted = w.copied = 0;
    w.aside = NULL;
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, d, &cs, quiet, NULL), cat);
    CHECK(w.calls > 0 && w.noted && !bd_jobs_running(cat));
    w.calls = w.noted = 0;
    REQUIRE_OK(bd_media_verify(cat, d, 0, &cs, quiet, NULL), cat);
    CHECK(w.calls > 0 && w.noted && !bd_jobs_running(cat));
    bd_catalog_set_progress(cat, NULL, NULL);
    bd_catalog_close(cat);
    /* As a power cut during the backup leaves it. */
    REQUIRE_OK(bd_catalog_open(aside, &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &jc) == 1 && strcmp(jc.kind, "backup") == 0 && strcmp(jc.media_label, "Drive D") == 0);
    bd_catalog_job_cut_seen(cat);
    bd_catalog_close(cat);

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
