/* The open database, used in place: a change that is tried and taken back,
 * what is not counted, a reader's changes, its disk gone and back, damage
 * met while it is open, a first passphrase taken back, a recovered copy. */
#include "brodalf.h"
#include "db_names.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static char base[1024];

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                                   \
        }                                                                                 \
    } while (0)
#define OK(expr)                                                                          \
    do {                                                                                  \
        bd_status s_ = (expr);                                                            \
        if (s_ != BD_OK) {                                                                \
            fprintf(stderr, "%s:%d: %s -> %d (%s; %s)\n", __FILE__, __LINE__, #expr, (int)s_, \
                    cat ? bd_catalog_error(cat) : "", bd_open_error());                   \
            exit(1);                                                                      \
        }                                                                                 \
    } while (0)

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

static void quiet(void *ctx, const char *line) { (void)ctx; (void)line; }

static int64_t first_drive(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t id = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id FROM media ORDER BY id LIMIT 1", -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW) id = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return id;
}

static int64_t done_in_first_set(bd_catalog *cat)
{
    bd_set_progress s[8];
    int n = 0;
    return bd_backup_sets(cat, s, 8, &n) == BD_OK && n > 0 ? s[0].files_done : -1;
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-r2-re-%.8s", tmp, id);
    for (char *p = base; *p; p++)
        if (*p == '\\') *p = '/';
    bd_catalog *cat = NULL;
    char name[64];
    for (int i = 0; i < 20; i++) {
        snprintf(name, sizeof(name), "Docs/f%02d.txt", i);
        bd_mkdirs(at("Docs"));
        write_file(at(name), name);
    }
    bd_mkdirs(at("db"));
    bd_mkdirs(at("Red"));
    char *db = bd_strdup(at("db/c.brodalf"));
    OK(bd_catalog_create(db, &cat));
    int64_t src, red;
    OK(bd_source_add(cat, at("Docs"), &src));
    bd_scan_stats st;
    OK(bd_scan(cat, &st, quiet, NULL));
    OK(bd_media_init(cat, at("Red"), "Red", 0, &red));
    bd_backup_stats bs;
    OK(bd_backup(cat, red, 0, &bs, quiet, NULL));
    CHECK(bs.files_failed == 0);

    /* Tried and taken back: seen meanwhile, then as before, not a change. */
    int64_t rev = bd_catalog_revision(cat), had = done_in_first_set(cat);
    CHECK(!bd_catalog_unsaved(cat));
    OK(bd_catalog_try(cat));
    CHECK(bd_catalog_try(cat) != BD_OK); /* one at a time */
    OK(bd_media_mark_lost(cat, red, "lost"));
    CHECK(done_in_first_set(cat) != had || had <= 0);
    bd_lost_impact li;
    OK(bd_media_lost_impact(cat, red, &li, NULL, NULL));
    bd_catalog_try_undo(cat);
    CHECK(done_in_first_set(cat) == had);
    CHECK(!bd_catalog_unsaved(cat));
    OK(bd_media_lost_impact(cat, red, &li, NULL, NULL));
    OK(bd_catalog_save(cat));
    CHECK(bd_catalog_revision(cat) == rev);

    /* A first passphrase goes again while nothing is encrypted with it. */
    OK(bd_catalog_set_passphrase(cat, "a pass phrase"));
    CHECK(bd_catalog_has_passphrase(cat));
    OK(bd_catalog_drop_passphrase(cat));
    CHECK(!bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat));
    OK(bd_catalog_set_passphrase(cat, "a pass phrase"));
    OK(bd_catalog_set_file_encrypted(cat, 1));
    CHECK(bd_catalog_drop_passphrase(cat) == BD_ERR_INVALID);
    CHECK(bd_catalog_has_passphrase(cat));
    OK(bd_catalog_save(cat));

    /* The key forgotten in the window: what is done is kept all the same, and
     * a copy goes to the drive, sealed. */
    bd_catalog_lock_key(cat);
    OK(bd_option_set(cat, "check_days", 77));
    OK(bd_catalog_save(cat));
    OK(bd_catalog_copy_to_media(cat, red));
    CHECK(!bd_catalog_lost(cat) && !bd_catalog_damaged(cat));

#ifndef _WIN32
    /* Its folder goes, as a disk pulled out, and comes back: nothing done
     * before is lost, and no passphrase is asked for. (On Windows an open
     * file's folder cannot be renamed; the window is tried there with a
     * disk.) */
    char *away = bd_strdup(at("db-away"));
    char *home = bd_strdup(at("db"));
    CHECK(rename(home, away) == 0);
    CHECK(bd_catalog_reopen(cat) != BD_OK);
    CHECK(rename(away, home) == 0);
    OK(bd_catalog_reopen(cat));
    CHECK(bd_option_get(cat, "check_days") == 77);
    CHECK(bd_catalog_file_encrypted(cat));
    /* Another database at its place is not taken for it. */
    CHECK(rename(home, away) == 0);
    bd_mkdirs(at("db-new"));
    bd_catalog *other = NULL;
    CHECK(bd_catalog_create(at("db-new/c.brodalf"), &other) == BD_OK);
    if (other) bd_catalog_close(other);
    CHECK(rename(at("db-new"), home) == 0);
    CHECK(bd_catalog_reopen(cat) != BD_OK);
    bd_catalog_close(cat);
    cat = NULL;
    char *aside = bd_strdup(at("db-other"));
    CHECK(rename(home, aside) == 0);
    CHECK(rename(away, home) == 0);
    free(aside);
    free(away);
    free(home);
#else
    bd_catalog_close(cat);
    cat = NULL;
#endif

    /* A reader's changes are its own. */
    OK(bd_catalog_open_read(db, "a pass phrase", 0, &cat));
    rev = bd_catalog_revision(cat);
    OK(bd_option_set(cat, "check_days", 11));
    CHECK(bd_option_get(cat, "check_days") == 11);
    OK(bd_catalog_save(cat));
    CHECK(bd_catalog_revision(cat) == rev);
    bd_catalog *second = NULL;
    CHECK(bd_catalog_open_with(db, "a pass phrase", &second) == BD_ERR_LOCKED);
    bd_catalog_close(cat);

    /* Recovered from the copy on the drive: with its key, nothing in it
     * says that a job was cut short, and it goes on as a line of its own. */
    OK(bd_catalog_open_with(db, "a pass phrase", &cat));
    CHECK(bd_option_get(cat, "check_days") == 77);
    char mine[9], theirs[9];
    snprintf(mine, sizeof(mine), "%s", db_tag(cat));
    OK(bd_media_connect(cat, at("Red"), &red, quiet, NULL));
    bd_drive_catalog dc;
    OK(bd_media_catalog_newest(cat, red, &dc));
    char *copy = dc.path;
    bd_catalog_close(cat);
    cat = NULL;
    CHECK(copy != NULL);
    CHECK(bd_catalog_recover_with(copy, at("rec.brodalf"), "wrong phrase", 0) == BD_ERR_PASSPHRASE);
    bd_stat_t bst;
    CHECK(bd_stat(at("rec.brodalf"), &bst) != 0);
    OK(bd_catalog_recover_with(copy, at("rec.brodalf"), "a pass phrase", 0));
    OK(bd_catalog_open_with(at("rec.brodalf"), "a pass phrase", &cat));
    bd_job_cut jc;
    CHECK(!bd_catalog_job_cut(cat, &jc));
    snprintf(theirs, sizeof(theirs), "%s", db_tag(cat));
    CHECK(strcmp(mine, theirs) != 0);
    CHECK(bd_option_get(cat, "check_days") == 77);
    CHECK(first_drive(cat) == red);
    bd_catalog_close(cat);
    cat = NULL;

    /* A page damaged on the disk, met while the database is open: said, and
     * the file is not taken for a whole one. */
    FILE *f = bd_fopen(at("rec.brodalf"), "rb+");
    CHECK(f != NULL);
    if (f) {
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        for (long p = 4096 * 6; p < size; p += 4096) {
            fseek(f, p + 1000, SEEK_SET);
            int c = fgetc(f);
            fseek(f, p + 1000, SEEK_SET);
            fputc(c ^ 1, f);
        }
        fclose(f);
    }
    bd_status s = bd_catalog_open_with(at("rec.brodalf"), "a pass phrase", &cat);
    if (s == BD_OK) {
        CHECK(bd_catalog_check_sound(cat) != BD_OK);
        CHECK(bd_catalog_damaged(cat));
        CHECK(strstr(bd_catalog_error(cat), "is damaged") != NULL);
        /* What a lookup missed is not decided on: nothing more is written. */
        CHECK(bd_option_set(cat, "check_days", 12) != BD_OK || bd_catalog_save(cat) != BD_OK);
        bd_catalog_close(cat);
    } else
        CHECK(bd_open_damaged());
    free(copy);
    free(db);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
