/* A drive formatted, emptied or pulled out while the catalog has it as
 * plugged in: looked at again, said by name and as what it is, and a backup
 * to several drives goes on to the others, with what became of each. */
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

/* Each folder a disk of its own: its last letter in the serial number. */
static int no_serial; /* as many USB sticks: told only by its partition table's ID */
static int disks(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    char of = root[strlen(root) - 1];
    if (of >= 'a') of = '0'; /* the files' own disk: "Src" is not on drive C's */
    snprintf(hw->model, sizeof(hw->model), "Disk");
    if (no_serial) snprintf(hw->disk_id, sizeof(hw->disk_id), "TABLE-%c", of);
    else snprintf(hw->serial, sizeof(hw->serial), "SERIAL-%c", of);
    snprintf(hw->volume_serial, sizeof(hw->volume_serial), "VOLUME-%c", of); /* one number alone would not be sure */
    hw->disk_bytes = 1000000000;
    snprintf(hw->disk_now, sizeof(hw->disk_now), "%c", of);
    hw->temperature_c = -1;
    hw->power_on_hours = hw->power_cycles = -1;
    hw->reallocated_sectors = hw->pending_sectors = hw->uncorrectable_sectors = -1;
    hw->percent_used = -1;
    return 0;
}

static void put(const char *rel, const char *text)
{
    FILE *f = bd_fopen(at(rel), "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", at(rel)); exit(1); }
    fputs(text, f);
    fclose(f);
}

static void quiet(void *ctx, const char *msg) { (void)ctx; (void)msg; }

typedef struct { int connected, wiped; } now_t;

static int now_cb(void *ctx, const bd_media_info *m)
{
    now_t *n = ctx;
    n->connected = m->connected;
    n->wiped = m->uncounted == 5;
    return 0;
}

static now_t drive(bd_catalog *cat, int64_t id)
{
    now_t n = {-1, -1};
    bd_media_get(cat, id, 0, now_cb, &n);
    return n;
}

static int64_t at_risk(bd_catalog *cat)
{
    bd_risk_stats rk;
    REQUIRE_OK(bd_list_at_risk(cat, 0, NULL, NULL, &rk), cat);
    return rk.files_at_risk;
}

/* The drive's folder moved aside: as a format does it, but undone by back. */
static void empty(bd_catalog *cat, const char *drive_at)
{
    char dir[600], aside[600];
    snprintf(dir, sizeof(dir), "%s/BRODALF", drive_at);
    snprintf(aside, sizeof(aside), "aside-%c", drive_at[strlen(drive_at) - 1]);
    (void)cat;
    CHECK(bd_rename_noreplace(at(dir), at(aside)) == 0);
}

static int says(bd_catalog *cat, const char *a, const char *b)
{
    const char *e = bd_catalog_error(cat);
    int ok = strstr(e, a) != NULL && (!b || strstr(e, b) != NULL);
    if (!ok) fprintf(stderr, "it says: %s\n", e);
    return ok;
}

typedef struct { bd_catalog *cat; int64_t want; const char *from, *to; int done; } gone_at;

static void leave(void *ctx, const bd_progress *p)
{
    gone_at *g = ctx;
    if (g->done || strcmp(p->phase, "backup") != 0 || p->files_done < 3) return;
    g->done = 1;
    CHECK(bd_rename_noreplace(at(g->from), at(g->to)) == 0);
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-r1-e5-%.8s", tmp, id);
    for (char *p = base; *p; p++)
        if (*p == '\\') *p = '/';
    bd_mkdirs(at("Src"));
    bd_mkdirs(at("drive-A"));
    bd_mkdirs(at("drive-B"));
    bd_mkdirs(at("drive-C"));
    bd_test_hw_read = disks;
    char name[64], text[64];
    for (int i = 0; i < 12; i++) {
        snprintf(name, sizeof(name), "Src/f%02d.txt", i);
        snprintf(text, sizeof(text), "file %d", i);
        put(name, text);
    }
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    int64_t src, ids[3];
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("drive-A"), "Alpha", 0, &ids[0]), cat);
    REQUIRE_OK(bd_media_init(cat, at("drive-B"), "Beta", 0, &ids[1]), cat);
    bd_backup_stats bs[3];
    for (int i = 0; i < 2; i++) REQUIRE_OK(bd_backup(cat, ids[i], 0, &bs[i], quiet, NULL), cat);
    CHECK(at_risk(cat) == 0);
    CHECK(bs[0].went == BD_DRIVE_THERE);

    /* Nothing changed: nothing is dropped, and nothing to save. */
    REQUIRE_OK(bd_catalog_save(cat), cat);
    int64_t changes = bd_catalog_changes(cat);
    CHECK(bd_media_look_all(cat) == 0);
    CHECK(bd_catalog_changes(cat) == changes);
    CHECK(bd_media_look(cat, ids[0]) == BD_DRIVE_THERE && drive(cat, ids[0]).connected == 1);

    /* Formatted while the catalog has it as plugged in: a scan sees nothing
     * of it, the look does, and its copies stop counting. */
    empty(cat, "drive-A");
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(at_risk(cat) == 0);
    CHECK(bd_media_look_all(cat) == 1);
    CHECK(drive(cat, ids[0]).connected == 0 && drive(cat, ids[0]).wiped == 1);
    CHECK(drive(cat, ids[1]).connected == 1 && drive(cat, ids[1]).wiped == 0);
    CHECK(at_risk(cat) == 12);
    CHECK(bd_media_look(cat, ids[0]) == BD_DRIVE_WIPED);

    /* A backup finds it first: said as wiped and by name, not as unplugged. */
    empty(cat, "drive-B");
    CHECK(bd_backup(cat, ids[1], 0, &bs[1], quiet, NULL) == BD_ERR_DRIVE_GONE);
    CHECK(says(cat, "\"Beta\" looks wiped", "et it up again") && !strstr(bd_catalog_error(cat), "unplugged"));
    CHECK(bs[1].went == BD_DRIVE_WIPED && drive(cat, ids[1]).wiped == 1);

    /* Back with their folders: they count again. */
    CHECK(bd_rename_noreplace(at("aside-A"), at("drive-A/BRODALF")) == 0);
    CHECK(bd_rename_noreplace(at("aside-B"), at("drive-B/BRODALF")) == 0);
    REQUIRE_OK(bd_media_connect(cat, at("drive-A"), NULL, quiet, NULL), cat);
    REQUIRE_OK(bd_media_connect(cat, at("drive-B"), NULL, quiet, NULL), cat);
    CHECK(at_risk(cat) == 0);

    /* So do a check and a restore. */
    empty(cat, "drive-A");
    bd_check_stats cs;
    CHECK(bd_media_check(cat, ids[0], &cs, quiet, NULL) == BD_ERR_DRIVE_GONE);
    CHECK(says(cat, "\"Alpha\" looks wiped", NULL) && cs.missing == 0);
    CHECK(bd_rename_noreplace(at("aside-A"), at("drive-A/BRODALF")) == 0);
    REQUIRE_OK(bd_media_connect(cat, at("drive-A"), NULL, quiet, NULL), cat);

    /* Only its ID file gone: its copies are most likely there, so it is not
     * called wiped, nor unplugged. */
    char id_file[600];
    snprintf(id_file, sizeof(id_file), "drive-A/BRODALF/%s/BRODALF.media", bd_catalog_uuid(cat));
    CHECK(bd_rename_noreplace(at(id_file), at("id-aside")) == 0);
    CHECK(bd_backup(cat, ids[0], 0, &bs[0], quiet, NULL) == BD_ERR_DRIVE_GONE);
    CHECK(says(cat, "\"Alpha\" is there, but its drive ID file", NULL) && bs[0].went == BD_DRIVE_NO_ID);
    CHECK(drive(cat, ids[0]).wiped == 0);
    CHECK(bd_rename_noreplace(at("id-aside"), at(id_file)) == 0);
    REQUIRE_OK(bd_media_connect(cat, at("drive-A"), NULL, quiet, NULL), cat);

    /* A never used drive that is formatted is seen as well. */
    REQUIRE_OK(bd_media_init(cat, at("drive-C"), "Gamma", 0, &ids[2]), cat);
    empty(cat, "drive-C");
    CHECK(bd_media_look_all(cat) == 1 && bd_media_look(cat, ids[2]) == BD_DRIVE_WIPED);
    CHECK(bd_rename_noreplace(at("aside-C"), at("drive-C/BRODALF")) == 0);
    REQUIRE_OK(bd_media_connect(cat, at("drive-C"), NULL, quiet, NULL), cat);

    /* Several at once, one pulled out before it begins: the others are
     * backed up, and each result says what became of its drive. */
    for (int i = 0; i < 12; i++) {
        snprintf(name, sizeof(name), "Src/f%02d.txt", i);
        snprintf(text, sizeof(text), "file %d, again", i);
        put(name, text);
    }
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(bd_rename_noreplace(at("drive-B"), at("away-B")) == 0);
    CHECK(bd_backup_many(cat, ids, 3, 0, bs, quiet, NULL) == BD_ERR_DRIVE_GONE);
    CHECK(says(cat, "\"Beta\" stopped answering or was unplugged", "went on to the other drives"));
    CHECK(bs[0].went == BD_DRIVE_THERE && bs[1].went == BD_DRIVE_AWAY && bs[2].went == BD_DRIVE_THERE);
    CHECK(bs[0].files_copied == 12 && bs[1].files_copied == 0 && bs[2].files_copied == 12);
    CHECK(drive(cat, ids[1]).connected == 0);
    CHECK(bd_rename_noreplace(at("away-B"), at("drive-B")) == 0);
    REQUIRE_OK(bd_media_connect(cat, at("drive-B"), NULL, quiet, NULL), cat);

    /* Two pulled out during it: both named. */
    for (int i = 0; i < 12; i++) {
        snprintf(name, sizeof(name), "Src/f%02d.txt", i);
        snprintf(text, sizeof(text), "file %d, a third time", i);
        put(name, text);
    }
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(bd_rename_noreplace(at("drive-B"), at("away-B")) == 0);
    gone_at g = {cat, 0, "drive-C", "away-C", 0};
    bd_catalog_set_progress(cat, leave, &g);
    CHECK(bd_backup_many(cat, ids, 3, 0, bs, quiet, NULL) == BD_ERR_DRIVE_GONE);
    bd_catalog_set_progress(cat, NULL, NULL);
    CHECK(g.done && bs[0].went == BD_DRIVE_THERE && bs[1].went == BD_DRIVE_AWAY && bs[2].went == BD_DRIVE_AWAY);
    CHECK(bs[0].files_copied == 12);
    CHECK(says(cat, "2 drives stopped answering or were unplugged", "Beta, Gamma"));

    /* A disk that says no serial number, wiped: its table's ID and its volume are
     * those of any disk that the same image was written to, so it may be the drive,
     * and that is asked. With its folder renamed, it is not wiped. */
    no_serial = 1;
    int64_t delta, is = 0;
    bd_mkdirs(at("drive-D"));
    bd_mkdirs(at("drive-E"));
    REQUIRE_OK(bd_media_init(cat, at("drive-D"), "Delta", 0, &delta), cat);
    empty(cat, "drive-D");
    CHECK(bd_media_look_all(cat) == 1 && drive(cat, delta).wiped == 0 && bd_media_look(cat, delta) == BD_DRIVE_MAYBE_WIPED);
    CHECK(bd_media_match_disk(cat, at("drive-D"), &is) == BD_ERR_NOT_FOUND && is == 0);
    CHECK(bd_media_maybe_erased(cat, at("drive-D"), NULL, &is, 1) == 1 && is == delta);
    is = 0;
    CHECK(bd_media_match_disk(cat, at("drive-E"), &is) == BD_ERR_NOT_FOUND && is == 0);
    CHECK(bd_rename_noreplace(at("aside-D"), at("drive-D/BRODALF")) == 0);
    snprintf(id_file, sizeof(id_file), "drive-D/BRODALF/%s", bd_catalog_uuid(cat));
    /* As every backup leaves: a folder known by the copy of the catalog in it. */
    REQUIRE_OK(bd_media_connect(cat, at("drive-D"), NULL, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, delta, 0, &bs[0], quiet, NULL), cat);
    CHECK(bd_rename_noreplace(at(id_file), at("drive-D/BRODALF/old name")) == 0);
    bd_media_disconnect(cat, delta);
    CHECK(bd_media_match_disk(cat, at("drive-D"), &is) == BD_ERR_EXISTS && is == 0);

    /* Every file of a root gone with others in their place, and too few or
     * none in their place. */
    CHECK(bd_root_replaced(120, 120) == 1 && bd_root_replaced(120, 60) == 1 && bd_root_replaced(10, 5) == 1);
    CHECK(bd_root_replaced(120, 59) == 0 && bd_root_replaced(6, 4) == 0 && bd_root_replaced(0, 100) == 0);
    CHECK(bd_oldest_scan_ms(cat) > 0 && bd_oldest_scan_ms(cat) <= bd_now_ms());

    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    if (failures) fprintf(stderr, "%d check(s) failed\n", failures);
    return failures != 0;
}
