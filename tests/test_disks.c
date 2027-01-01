/* Which disk a drive is on, whether it counts, and what is said of it, for
 * every kind of pair: drives whose disks say a serial number or none, a
 * partition table's ID or none, a volume serial number or none; plugged in
 * alone or together, in either order; in a USB case that changes what the
 * disk says; cloned, put back from an image, re-partitioned, formatted; and
 * with the PC's own disk among them (src/disks.c).
 *
 * A disk is one string, as its folder reads:
 *     model|serial|bytes|volume serial|device|table ID|partitions
 * and that folder is the top of a volume of its own, while it is there; with
 * "locked" for a volume that BitLocker keeps locked.
 * Wrongly one disk loses a counted copy, wrongly two lets one failure take
 * two: each doubtful row says in a comment how it is decided. */
#include "disks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
static char base[600];
static char g_case[200];

#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            failures++; \
            fprintf(stderr, "FAIL %s:%d: [%s] %s\n", __FILE__, __LINE__, g_case, #c); \
        } \
    } while (0)
#define OK(s, cat) \
    do { \
        bd_status rs = (s); \
        if (rs != BD_OK) { \
            fprintf(stderr, "FAIL %s:%d: [%s] %s: %s\n", __FILE__, __LINE__, g_case, #s, bd_catalog_error(cat)); \
            exit(1); \
        } \
    } while (0)

static const char *at(const char *rel)
{
    static char b[8][900];
    static int i;
    i = (i + 1) % 8;
    snprintf(b[i], sizeof(b[i]), "%s/%s", base, rel);
    return b[i];
}

/* ---- Made-up disks --------------------------------------------------------- */

static struct { char folder[900]; char says[300]; } g_disk[16];
static int g_disks;

static void disk(const char *folder, const char *says)
{
    int i = 0;
    while (i < g_disks && strcmp(g_disk[i].folder, folder) != 0) i++;
    if (i == g_disks) g_disks++;
    snprintf(g_disk[i].folder, sizeof(g_disk[i].folder), "%s", folder);
    snprintf(g_disk[i].says, sizeof(g_disk[i].says), "%s", says);
}

static void field(const char **p, char *out, size_t cap)
{
    size_t n = strcspn(*p, "|");
    snprintf(out, cap, "%.*s", (int)n, *p);
    *p += n;
    if (**p == '|') (*p)++;
}

/* path is in the folder, or is it: with either slash, and in other letter
 * cases on the drive letter, as Windows gives it. */
static int in_folder(const char *path, const char *folder)
{
    size_t n = strlen(folder);
    for (size_t k = 0; k < n; k++) {
        char a = path[k], b = folder[k];
        if (!(a == b || ((a == '\\' || a == '/') && (b == '\\' || b == '/')) || (a && b && (a | 32) == (b | 32) && (a | 32) >= 'a'))) return 0;
    }
    return !path[n] || path[n] == '/' || path[n] == '\\';
}

static int reads(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    hw->disk_bytes = -1;
    char *full = bd_full_path(root);
    const char *path = full ? full : root, *says = NULL;
    size_t best = 0;
    for (int i = 0; i < g_disks; i++) {
        size_t n = strlen(g_disk[i].folder);
        if (n > best && in_folder(path, g_disk[i].folder)) {
            best = n;
            says = g_disk[i].says;
        }
    }
    free(full);
    if (!says) return -1;
    char bytes[40];
    field(&says, hw->model, sizeof(hw->model));
    field(&says, hw->serial, sizeof(hw->serial));
    field(&says, bytes, sizeof(bytes));
    field(&says, hw->volume_serial, sizeof(hw->volume_serial));
    field(&says, hw->disk_now, sizeof(hw->disk_now));
    field(&says, hw->disk_id, sizeof(hw->disk_id));
    char parts[8];
    field(&says, parts, sizeof(parts));
    hw->partitions = atoi(parts);
    if (bytes[0]) hw->disk_bytes = strtoll(bytes, NULL, 10);
    /* As the real readers: nothing but the device is no reading. */
    return hw->model[0] || hw->serial[0] || hw->volume_serial[0] || hw->disk_id[0] ? 0 : -1;
}

/* Each folder is a volume of its own here; Windows would say of all of them
 * that they are on the one the test runs on. */
static int folder_key(const char *root, char *out, size_t cap)
{
    char *full = bd_full_path(root);
    int w = snprintf(out, cap, "%s", full ? full : root);
    free(full);
    return w > 0 && (size_t)w < cap ? 0 : -1;
}

/* ... and the top of one, plugged in while it is there. */
static int volume_top(const char *path, char **top, int *detachable)
{
    char *full = bd_full_path(path);
    const char *p = full ? full : path;
    size_t best = 0;
    *top = NULL;
    for (int i = 0; i < g_disks; i++) {
        size_t n = strlen(g_disk[i].folder);
        bd_stat_t st;
        if (n <= best || !in_folder(p, g_disk[i].folder) || bd_stat(g_disk[i].folder, &st) != 0) continue;
        best = n;
        free(*top);
        *top = bd_strdup(g_disk[i].folder);
    }
    free(full);
    *detachable = 1;
    return *top ? 0 : 1;
}

static int is_locked(const char *root)
{
    for (int i = 0; i < g_disks; i++)
        if (in_folder(root, g_disk[i].folder) && in_folder(g_disk[i].folder, root)) return strstr(g_disk[i].says, "locked") != NULL;
    return 0;
}

/* ---- What is asked ----------------------------------------------------------- */

typedef struct {
    int64_t id, disk, same_id;
    int counts, uncounted, suspect, volume_only, untold, wiped, maybe_wiped;
    char same[64], maybe[64];
} says;

static int says_cb(void *ctx, const bd_media_info *m)
{
    says *s = ctx;
    s->id = m->media_id;
    s->same_id = m->same_disk_id;
    s->uncounted = m->uncounted;
    s->suspect = m->suspect;
    s->volume_only = m->same_disk_volume_only;
    s->untold = m->disk_untold;
    s->wiped = m->wiped;
    s->maybe_wiped = m->maybe_wiped;
    snprintf(s->same, sizeof(s->same), "%s", m->same_disk_as);
    snprintf(s->maybe, sizeof(s->maybe), "%s", m->maybe_same_disk_as);
    return 0;
}

static int64_t number(bd_catalog *cat, const char *sql, int64_t id)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) {
        fprintf(stderr, "%s: %s\n", sql, sqlite3_errmsg(cat->db));
        failures++;
        return n;
    }
    sqlite3_bind_int64(q, 1, id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

static says of(bd_catalog *cat, int64_t id)
{
    says s;
    memset(&s, 0, sizeof(s));
    OK(bd_media_get(cat, id, 0, says_cb, &s), cat);
    s.disk = number(cat, "SELECT disk_id FROM media WHERE id=?", id);
    s.counts = bd_drive_counts(cat, id);
    return s;
}

/* How many separate copies a file on every drive has. */
static int64_t places(bd_catalog *cat)
{
    return number(cat, "SELECT " BD_SQL_COPIES("c") " FROM copies c WHERE c.state='ok' AND " BD_SQL_COUNTS("c") " AND ?1=0", 0);
}

/* What must hold of the tables whatever happened. */
static void whole(bd_catalog *cat)
{
    CHECK(number(cat, "SELECT COUNT(*) FROM disks d WHERE NOT EXISTS(SELECT 1 FROM media WHERE disk_id=d.id)"
                      " AND NOT EXISTS(SELECT 1 FROM sources WHERE disk_id=d.id) AND ?1=0", 0) == 0);
    CHECK(number(cat, "SELECT COUNT(*) FROM disks d WHERE maybe=id OR (maybe IS NOT NULL AND maybe NOT IN (SELECT id FROM disks)) AND ?1=0",
                 0) == 0);
}

static void quiet(void *ctx, const char *msg) { (void)ctx; (void)msg; }

/* ---- Plugging in and out ------------------------------------------------------ */

static int g_run;
static char g_dir[40], g_mounts[900];

static const char *in(const char *rel)
{
    static char b[4][200];
    static int i;
    i = (i + 1) % 4;
    snprintf(b[i], sizeof(b[i]), "%s/%.150s", g_dir, rel);
    return b[i];
}

static bd_catalog *begin(const char *pc)
{
    snprintf(g_dir, sizeof(g_dir), "r%d", ++g_run);
    snprintf(g_mounts, sizeof(g_mounts), "%s", at(g_dir));
    bd_test_mounts = g_mounts;
    g_disks = 0;
    bd_mkdirs(at(in("Files")));
    FILE *f = bd_fopen(at(in("Files/a.txt")), "wb");
    if (f) {
        fputs("a file", f);
        fclose(f);
    }
    disk(at(in("Files")), pc);
    bd_catalog *cat;
    int64_t src;
    bd_scan_stats ss;
    OK(bd_catalog_create(at(in("db.brodalf")), &cat), NULL);
    OK(bd_source_add(cat, at(in("Files")), &src), cat);
    OK(bd_scan(cat, &ss, quiet, NULL), cat);
    return cat;
}

/* Set, the drive A is set up in this folder of its disk, not at the top. */
static const char *g_folder;

static const char *place(const char *name)
{
    static char b[2][200];
    static int i;
    i = !i;
    snprintf(b[i], sizeof(b[i]), "%.90s%s%.90s", name, g_folder && !strcmp(name, "A") ? "/" : "", g_folder && !strcmp(name, "A") ? g_folder : "");
    return b[i];
}

/* The drive called name is set up and gets its copy. */
static int64_t set_up(bd_catalog *cat, const char *name, const char *d)
{
    int64_t id;
    bd_backup_stats bs;
    bd_mkdirs(at(in(place(name))));
    disk(at(in(name)), d);
    OK(bd_media_init(cat, at(in(place(name))), name, BD_MEDIA_COPY_LATER, &id), cat);
    OK(bd_backup(cat, id, 0, &bs, quiet, NULL), cat);
    return id;
}

static void unplug(bd_catalog *cat, int64_t id, const char *name)
{
    bd_media_disconnect(cat, id);
    char away[900];
    /* Not among the volumes. */
    snprintf(away, sizeof(away), "%s-away", at(g_dir));
    bd_mkdirs(away);
    snprintf(away, sizeof(away), "%s-away/%s", at(g_dir), name);
    CHECK(bd_rename_noreplace(at(in(name)), away) == 0);
}

static void plug(bd_catalog *cat, const char *name, const char *d)
{
    char away[900];
    int64_t id;
    bd_stat_t st;
    snprintf(away, sizeof(away), "%s-away/%s", at(g_dir), name);
    if (bd_stat(away, &st) == 0) CHECK(bd_rename_noreplace(away, at(in(name))) == 0);
    if (d) disk(at(in(name)), d);
    OK(bd_media_connect(cat, at(in(place(name))), &id, quiet, NULL), cat);
}

/* Saved, closed and opened again, as the next command does. */
static bd_catalog *again(bd_catalog *cat)
{
    OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    OK(bd_catalog_open(at(in("db.brodalf")), &cat), NULL);
    return cat;
}

/* ---- Two drives --------------------------------------------------------------- */

#define TB "1000204886016"
#define PC "PcDisk|PC-SERIAL-1|512110190592|PCPC-0001|blk:259:0@259:1|gpt:pc/512110190592"

enum { TWO, ONE };
enum { NOTHING, SAME_DISK, SAME_VOLUME, MAYBE, UNTOLD };
static const char *const SAID[] = {"nothing", "same disk", "shares a volume number", "may be one disk", "cannot be told"};

typedef struct {
    const char *name;
    const char *a, *b;   /* what the two say; the device is of when both are plugged in */
    int alone, said;     /* never plugged in together: one disk or two? what is said? */
    int together;        /* the truth, that their devices tell */
    int alike;           /* the second one may be the first, wiped: said to be a new drive, it leaves the
                          * first one's copies uncounted until that one was plugged in once */
} pair;

/* Alone, the first is unplugged as the second is set up. In doubt they are
 * one disk, so a copy too few is counted and never one too many; said, and
 * settled by plugging both in at once. */
static const pair PAIRS[] = {
    /* Serial numbers. */
    {"two serial numbers", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-B002|" TB "|VOL-B|blk:8:16|gpt:b/" TB, TWO, NOTHING, TWO},
    {"two partitions, one serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB, "D|SER-A001|" TB "|VOL-B|blk:8:0@8:2|gpt:a/" TB, ONE,
     SAME_DISK, ONE, 1},
    {"one serial number in other letters", "D |ser-a001|" TB "|VOL-A|blk:8:0@8:1|", "d| SER-A001|" TB "|VOL-B|blk:8:0@8:2|", ONE, SAME_DISK, ONE, 1},
    /* USB cases that give every disk in them one serial number. Two disks of
     * one size, one after the other in one case, read as one disk where they
     * say no more: counted once until both are plugged in. With a partition
     * table's ID each, the second is another disk once it is set up as one. */
    {"one case number, two disks of a size", "Case|0123456789AB|" TB "|VOL-A|blk:8:0|", "Case|0123456789AB|" TB "|VOL-B|blk:8:16|", ONE, SAME_DISK,
     TWO, 1},
    {"one case number, two table IDs", "Case|0123456789AB|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Case|0123456789AB|" TB "|VOL-B|blk:8:16|gpt:b/" TB, TWO,
     NOTHING, TWO, 1},
    {"one case number, two sizes", "Case|0123456789AB|" TB "|VOL-A|blk:8:0|", "Case|0123456789AB|4000787030016|VOL-B|blk:8:16|", TWO, NOTHING, TWO},
    {"one number, two models", "CaseX|0123456789AB|" TB "|VOL-A|blk:8:0|", "CaseY|0123456789AB|" TB "|VOL-B|blk:8:16|", TWO, NOTHING, TWO, 1},
    /* Serial numbers that are none. */
    {"zeros are no serial number", "D|00000000|" TB "|VOL-A|blk:8:0|", "D|00000000|" TB "|VOL-B|blk:8:16|", TWO, UNTOLD, TWO, 1},
    {"three letters are no serial number", "D|ABC|" TB "|VOL-A|blk:8:0|", "D|ABC|" TB "|VOL-B|blk:8:16|", TWO, UNTOLD, TWO, 1},
    /* No serial number, a partition table's ID. */
    {"two partitions, one table ID", "||" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB, "||" TB "|VOL-B|blk:8:0@8:2|gpt:a/" TB, ONE, SAME_DISK, ONE, 1},
    {"two table IDs", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-B|blk:8:16|mbr:b/" TB, TWO, NOTHING, TWO},
    /* A sector copy of a partitioned disk: one until both are seen. */
    {"sector copy, table ID", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:16|gpt:a/" TB, ONE, SAME_DISK, TWO, 1},
    {"sector copy to a bigger disk", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||4000787030016|VOL-A|blk:8:16|gpt:a/4000787030016", TWO, NOTHING, TWO},
    {"one table, its size rounded by a case", "||" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB, "||1000204140544|VOL-B|blk:8:0@8:2|gpt:a/1000204140544", ONE,
     SAME_DISK, ONE, 1},
    /* The table's ID is one, the serial number is not: one disk in two USB
     * cases, or a sector copy made a drive of its own, which is counted: two,
     * and said until both are plugged in. */
    {"one table ID, two serial numbers", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "E|SER-B002|" TB "|VOL-B|blk:8:16|gpt:a/" TB, TWO, MAYBE, TWO, 1},
    {"one table ID, one says a serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB, "||" TB "|VOL-B|blk:8:0@8:2|gpt:a/" TB, ONE,
     SAME_DISK, ONE, 1},
    /* A volume's serial number alone: two folders of a volume, or a sector
     * copy: one, and said as what it is. */
    {"two folders of a volume", "||" TB "|1A2B-3C4D|blk:8:0@8:1|", "||" TB "|1A2B-3C4D|blk:8:0@8:1|", ONE, SAME_VOLUME, ONE, 1},
    {"sector copy, volume number", "||" TB "|1A2B-3C4D|blk:8:0|", "||" TB "|1A2B-3C4D|blk:8:16|", ONE, SAME_VOLUME, TWO, 1},
    {"volume number, one says a serial number", "D|SER-A001|" TB "|1A2B-3C4D|blk:8:0|", "||" TB "|1A2B-3C4D|blk:8:16|", ONE, SAME_VOLUME, TWO, 1},
    {"volume number, two sizes", "||" TB "|1A2B-3C4D|blk:8:0|", "||64000000000|1A2B-3C4D|blk:8:16|", TWO, UNTOLD, TWO},
    {"volume number, two serial numbers", "D|SER-A001|" TB "|1A2B-3C4D|blk:8:0|", "D|SER-B002|" TB "|1A2B-3C4D|blk:8:16|", TWO, NOTHING, TWO},
    /* Too little: two, and drives says that it cannot be told. */
    {"two volumes, no other number", "||" TB "|VOL-A|blk:8:0@8:1|", "||" TB "|VOL-B|blk:8:0@8:2|", TWO, UNTOLD, ONE},
    {"nothing but the device", "||||blk:8:0@8:1|", "||||blk:8:0@8:2|", TWO, UNTOLD, ONE},
    {"nothing but the device, two disks", "||||blk:8:0|", "||||blk:8:16|", TWO, UNTOLD, TWO},
    {"nothing at all", "|||||", "|||||", TWO, UNTOLD, -1},
    {"one says a serial number, one nothing", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "||||blk:8:16|", TWO, UNTOLD, TWO},
};

/* The first one looked like the second and was not plugged in since. */
static int g_told;

static void expect_pair(bd_catalog *cat, int64_t first, int64_t second, const char *first_name, int want, int said)
{
    says a = of(cat, first), b = of(cat, second);
    int one = a.disk > 0 && a.disk == b.disk;
    if (want >= 0) CHECK(one == want);
    CHECK(places(cat) == (one || g_told ? 1 : 2));
    CHECK(a.counts == !g_told && a.maybe_wiped == (g_told ? 3 : 0) && b.counts && !a.suspect && !b.suspect);
    CHECK((b.same_id == first && !strcmp(b.same, first_name)) == one);
    int got = one ? (b.volume_only ? SAME_VOLUME : SAME_DISK) : b.maybe[0] ? MAYBE : a.untold || b.untold ? UNTOLD : NOTHING;
    if (said >= 0 && got != said) {
        failures++;
        fprintf(stderr, "FAIL [%s] said: %s, not %s\n", g_case, SAID[got], SAID[said]);
    }
    if (got == MAYBE) CHECK(!strcmp(b.maybe, first_name) && !a.maybe[0]);
    whole(cat);
}

static void test_pairs(void)
{
    for (size_t i = 0; i < sizeof(PAIRS) / sizeof(PAIRS[0]); i++) {
        const pair *p = &PAIRS[i];
        for (int way = 0; way < 6; way++) {
            int swapped = way & 1, both = way & 2;
            g_folder = way >= 4 ? "Backups" : NULL;
            const char *n1 = swapped ? "B" : "A", *n2 = swapped ? "A" : "B";
            const char *d1 = swapped ? p->b : p->a, *d2 = swapped ? p->a : p->b;
            snprintf(g_case, sizeof(g_case), "%s; %s first, %s%s", p->name, n1, both ? "together" : "alone", g_folder ? ", A in a folder" : "");
            bd_catalog *cat = begin(PC);
            int64_t one = set_up(cat, n1, d1);
            if (!both) unplug(cat, one, n1);
            /* Asked before it is set up, as the window and drive do. */
            bd_mkdirs(at(in(place(n2))));
            disk(at(in(n2)), d2);
            int64_t before = bd_media_same_disk(cat, at(in(place(n2))), NULL, 0);
            int64_t two = set_up(cat, n2, d2);
            int want = both ? p->together : p->alone;
            CHECK(want < 0 || (before == one) == (want == ONE));
            /* Together a clone is known for one, and nothing is in doubt. */
            int said = !both ? p->said : want == ONE ? SAME_DISK : p->said == UNTOLD ? UNTOLD : -1;
            g_told = !both && p->alike;
            expect_pair(cat, one, two, n1, want, said);
            if (both) CHECK(!of(cat, two).maybe[0] && !of(cat, two).volume_only);
            /* The next command, each plugged in alone: as learnt. */
            cat = again(cat);
            if (both) unplug(cat, one, n1);
            plug(cat, n2, NULL);
            expect_pair(cat, one, two, n1, want, said);
            g_told = 0;
            unplug(cat, two, n2);
            plug(cat, n1, NULL);
            expect_pair(cat, one, two, n1, want, said);
            /* Both now, whatever was thought before. */
            plug(cat, n2, NULL);
            expect_pair(cat, one, two, n1, p->together, -1);
            CHECK(!of(cat, two).maybe[0]);
            /* And that lasts. */
            cat = again(cat);
            unplug(cat, one, n1);
            plug(cat, n2, NULL);
            expect_pair(cat, one, two, n1, p->together, -1);
            bd_catalog_close(cat);
        }
    }
    g_folder = NULL;
}

/* ---- One drive, read again ---------------------------------------------------- */

enum { COUNTS = 0, OTHER_DISK = 2 };

static const struct {
    const char *name, *was, *now;
    int doubt;
} TURNS_UP[] = {
    {"as it was", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, COUNTS},
    {"on another socket", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:64|gpt:a/" TB, COUNTS},
    /* Another USB case: its volume and its table are what they were, so what
     * the records say of it is true of what is plugged in. Whether files are
     * missing on it is looked at all the same (an older image, below). */
    {"in a case with another number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Case|CASE-77|" TB "|VOL-A|blk:8:16|gpt:a/" TB, COUNTS},
    {"in a case with another number, no table", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "Case|CASE-77|" TB "|VOL-A|blk:8:16|", COUNTS},
    {"in a case that says no number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:16|gpt:a/" TB, COUNTS},
    {"in a case with bigger sectors", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||1000204140544|VOL-A|blk:8:16|gpt:a/1000204140544", COUNTS},
    {"in a case with bigger sectors and a number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB,
     "Case|CASE-77|1000204140544|VOL-A|blk:8:16|gpt:a/1000204140544", COUNTS},
    {"in a case that shows no table", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:16|", COUNTS},
    {"its table's ID changed", "D|SER-A001|" TB "|VOL-A|blk:8:0|mbr:a/" TB, "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:b/" TB, COUNTS},
    {"nothing can be read now", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "|||||", COUNTS},
    {"nothing could be read before", "|||||", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, COUNTS},
    /* Its folder copied to another disk, or a sector copy to one of another
     * size: not told from it by what it holds, so a check has to. */
    {"another serial number and volume", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "D|SER-B002|" TB "|VOL-B|blk:8:16|", OTHER_DISK},
    {"another serial number and table", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-B002|" TB "|VOL-A|blk:8:16|gpt:b/" TB, OTHER_DISK},
    {"another serial number, no more said", "D|SER-A001|" TB "||blk:8:0|", "D|SER-B002|" TB "||blk:8:16|", OTHER_DISK},
    {"another serial number and size", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "D|SER-B002|2000398934016|VOL-A|blk:8:16|", OTHER_DISK},
    {"no number, another size", "||" TB "|VOL-A|blk:8:0|", "||2000398934016|VOL-A|blk:8:16|", OTHER_DISK},
    {"no number, another volume", "||" TB "|VOL-A|blk:8:0|", "||" TB "|VOL-B|blk:8:16|", OTHER_DISK},
    {"no number, another table", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:16|gpt:b/" TB, OTHER_DISK},
    {"copied to another partition of its disk", "||" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB, "||" TB "|VOL-B|blk:8:0@8:2|gpt:a/" TB, OTHER_DISK},
};

static void test_turns_up(void)
{
    for (size_t i = 0; i < sizeof(TURNS_UP) / sizeof(TURNS_UP[0]); i++) {
        snprintf(g_case, sizeof(g_case), "%s", TURNS_UP[i].name);
        bd_catalog *cat = begin(PC);
        int64_t a = set_up(cat, "A", TURNS_UP[i].was);
        unplug(cat, a, "A");
        cat = again(cat);
        plug(cat, "A", TURNS_UP[i].now);
        says s = of(cat, a);
        CHECK(s.suspect == TURNS_UP[i].doubt);
        CHECK(s.uncounted == (TURNS_UP[i].doubt ? 3 : 0));
        CHECK(places(cat) == !TURNS_UP[i].doubt);
        whole(cat);
        /* A check that reads every copy settles it, and it is that disk then. */
        bd_check_stats cs;
        OK(bd_media_check(cat, a, &cs, quiet, NULL), cat);
        CHECK(of(cat, a).counts && places(cat) == 1);
        cat = again(cat);
        plug(cat, "A", NULL);
        CHECK(of(cat, a).counts);
        bd_catalog_close(cat);
    }
}

/* ---- With the PC's own disk ------------------------------------------------------ */

static const struct {
    const char *name, *pc, *drive;
    int on_it;
} AND_THE_PC[] = {
    {"another disk", PC, "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, 0},
    {"by the serial number", PC, "PcDisk|PC-SERIAL-1|512110190592|VOL-A|blk:259:0@259:2|gpt:pc/512110190592", 1},
    {"by the table's ID", "Vm||" TB "|VOL-P|blk:259:0@259:1|gpt:p/" TB, "Vm||" TB "|VOL-A||gpt:p/" TB, 1},
    {"by the device alone", "||" TB "|VOL-P|blk:259:0@259:1|", "||" TB "|VOL-A|blk:259:0@259:2|", 1},
    {"by the device, nothing else said", "||||blk:259:0@259:1|", "||||blk:259:0@259:2|", 1},
    {"a folder of the same volume", "||" TB "|VOL-P|blk:259:0@259:1|", "||" TB "|VOL-P|blk:259:0@259:1|", 1},
    {"a sector copy of the PC's disk", "||" TB "|VOL-P|blk:259:0|gpt:p/" TB, "||" TB "|VOL-P|blk:8:0|gpt:p/" TB, 0},
    {"two disks that say nothing", "||||blk:259:0|", "||||blk:8:0|", 0},
};

static void test_and_the_pc(void)
{
    for (size_t i = 0; i < sizeof(AND_THE_PC) / sizeof(AND_THE_PC[0]); i++) {
        snprintf(g_case, sizeof(g_case), "with the PC's disk: %s", AND_THE_PC[i].name);
        bd_catalog *cat = begin(AND_THE_PC[i].pc);
        int on = AND_THE_PC[i].on_it;
        int64_t a = set_up(cat, "A", AND_THE_PC[i].drive);
        bd_scan_stats ss;
        for (int k = 0; k < 3; k++) {
            CHECK(of(cat, a).uncounted == on && places(cat) == !on);
            /* The drive as such counts: its copies of other disks' files do. */
            CHECK(of(cat, a).counts);
            whole(cat);
            if (k == 0) OK(bd_scan(cat, &ss, quiet, NULL), cat);
            else if (k == 1) {
                unplug(cat, a, "A");
                cat = again(cat);
                OK(bd_scan(cat, &ss, quiet, NULL), cat);
            }
        }
        /* A root that is stopped is no reason. */
        OK(bd_source_set_active(cat, 1, 0), cat);
        CHECK(of(cat, a).uncounted == 0);
        bd_catalog_close(cat);
    }
    /* The files move to a new disk: the drive on the old one counts. */
    snprintf(g_case, sizeof(g_case), "the PC gets a new disk");
    bd_catalog *cat = begin(PC);
    int64_t a = set_up(cat, "A", "PcDisk|PC-SERIAL-1|512110190592|VOL-A|blk:259:0@259:2|gpt:pc/512110190592");
    CHECK(places(cat) == 0);
    disk(at(in("Files")), "New|PC-SERIAL-2|" TB "|PCPC-0002|blk:259:4|gpt:new/" TB);
    cat = again(cat);
    bd_scan_stats ss;
    /* Not taken for theirs until the person says so: another disk may be
     * where they were. */
    OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.roots_other_disk == 1 && places(cat) == 0 && of(cat, a).uncounted == 1);
    OK(bd_source_relocate(cat, 1, at(in("Files"))), cat);
    OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(ss.roots_other_disk == 0 && places(cat) == 1 && of(cat, a).uncounted == 0);
    whole(cat);
    bd_catalog_close(cat);
}

/* ---- Three and more -------------------------------------------------------------- */

static void test_more(void)
{
    bd_scan_stats ss;
    /* Partitions of a disk that says nothing lasting, seen two at a time: all
     * of them are one disk, whichever pair was seen first. */
    for (int way = 0; way < 2; way++) {
        snprintf(g_case, sizeof(g_case), "three partitions, seen in pairs, %d", way);
        bd_catalog *cat = begin(PC);
        int64_t a = set_up(cat, "A", "||" TB "|VOL-A|blk:8:0@8:1|");
        int64_t b = 0;
        if (way) {
            b = set_up(cat, "B", "||" TB "|VOL-B|blk:8:0@8:2|");
            unplug(cat, a, "A");
        } else {
            unplug(cat, a, "A");
            b = set_up(cat, "B", "||" TB "|VOL-B|blk:8:0@8:2|");
        }
        int64_t c = set_up(cat, "C", "||" TB "|VOL-C|blk:8:0@8:3|");
        CHECK(of(cat, b).disk == of(cat, c).disk);
        CHECK(places(cat) == (way ? 1 : 2));
        unplug(cat, b, "B");
        plug(cat, "A", NULL);
        CHECK(of(cat, a).disk == of(cat, c).disk && of(cat, a).disk == of(cat, b).disk && places(cat) == 1);
        whole(cat);
        /* The disk tells its table's ID from now on: nothing falls apart. */
        cat = again(cat);
        plug(cat, "A", "||" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB);
        CHECK(places(cat) == 1);
        whole(cat);
        bd_catalog_close(cat);
    }

    /* Two drives never plugged in together, each seen beside the files. */
    snprintf(g_case, sizeof(g_case), "two drives, each beside the files");
    bd_catalog *cat = begin("||||blk:259:0@259:1|");
    int64_t a = set_up(cat, "A", "||||blk:259:0@259:2|");
    unplug(cat, a, "A");
    int64_t b = set_up(cat, "B", "||||blk:259:0@259:3|");
    CHECK(of(cat, a).disk == of(cat, b).disk && places(cat) == 0);
    whole(cat);
    bd_catalog_close(cat);

    /* A clone of a clone: the first two are told apart, and their number
     * tells no third one. It is not taken for either, and each of them counts
     * again once it was there. */
    snprintf(g_case, sizeof(g_case), "a third disk with a number two have");
    cat = begin(PC);
    a = set_up(cat, "A", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB);
    b = set_up(cat, "B", "||" TB "|VOL-A|blk:8:16|gpt:a/" TB);
    CHECK(places(cat) == 2);
    unplug(cat, a, "A");
    unplug(cat, b, "B");
    int64_t c = set_up(cat, "C", "||" TB "|VOL-A|blk:8:32|gpt:a/" TB);
    CHECK(of(cat, c).disk != of(cat, a).disk && of(cat, c).disk != of(cat, b).disk);
    CHECK(of(cat, a).maybe_wiped == 3 && of(cat, b).maybe_wiped == 3 && places(cat) == 1); /* said to be a drive of its own: they are to be seen */
    plug(cat, "A", NULL);
    CHECK(!of(cat, c).maybe[0] && places(cat) == 2); /* C may be B, wiped, as well: B was not there since */
    plug(cat, "B", NULL);
    CHECK(places(cat) == 3);
    whole(cat);
    bd_catalog_close(cat);

    /* Moved to another USB case, a drive stays with the other partition of
     * its disk, and that one with it when it is read in the case too. */
    snprintf(g_case, sizeof(g_case), "two partitions in another case");
    cat = begin(PC);
    a = set_up(cat, "A", "D|SER-A001|" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB);
    b = set_up(cat, "B", "D|SER-A001|" TB "|VOL-B|blk:8:0@8:2|gpt:a/" TB);
    unplug(cat, b, "B");
    plug(cat, "A", "Case|CASE-77|" TB "|VOL-A|blk:8:16@8:17|gpt:a/" TB);
    CHECK(of(cat, a).disk == of(cat, b).disk && places(cat) == 1 && !of(cat, a).suspect);
    plug(cat, "B", "Case|CASE-77|" TB "|VOL-B|blk:8:16@8:18|gpt:a/" TB);
    CHECK(of(cat, a).disk == of(cat, b).disk && places(cat) == 1);
    /* A third partition, set up in the case. */
    unplug(cat, a, "A");
    unplug(cat, b, "B");
    c = set_up(cat, "C", "Case|CASE-77|" TB "|VOL-C|blk:8:16@8:19|gpt:a/" TB);
    CHECK(of(cat, c).disk == of(cat, a).disk && places(cat) == 1);
    whole(cat);
    bd_catalog_close(cat);

    /* A drive marked lost keeps its place, and says so for its neighbour. */
    snprintf(g_case, sizeof(g_case), "lost");
    cat = begin(PC);
    a = set_up(cat, "A", "D|SER-A001|" TB "|VOL-A|blk:8:0@8:1|");
    b = set_up(cat, "B", "D|SER-A001|" TB "|VOL-B|blk:8:0@8:2|");
    OK(bd_media_mark_lost(cat, a, "broken"), cat);
    CHECK(!bd_drive_counts(cat, a) && bd_drive_counts(cat, b) && of(cat, a).disk == of(cat, b).disk && places(cat) == 1);
    OK(bd_media_mark_lost(cat, a, "lost"), cat);
    CHECK(number(cat, "SELECT drive_lost_why(standing)='lost' FROM media WHERE id=?", a) == 1);
    OK(bd_media_found(cat, a), cat);
    CHECK(bd_drive_counts(cat, a));
    OK(bd_scan(cat, &ss, quiet, NULL), cat);
    bd_catalog_close(cat);
}

/* ---- Older images, clones, wiped disks --------------------------------------------- */

typedef struct { char from[900], to[900]; } copy_tree;

static int copy_cb(void *ctx, const char *rel, const bd_stat_t *st)
{
    copy_tree *t = ctx;
    char *src = bd_path_join(t->from, rel), *dst = bd_path_join(t->to, rel);
    if (st->is_dir) bd_mkdirs(dst);
    else {
        FILE *i = bd_fopen(src, "rb"), *o = bd_fopen(dst, "wb");
        char buf[4096];
        size_t n;
        while (i && o && (n = fread(buf, 1, sizeof(buf), i)) > 0) fwrite(buf, 1, n, o);
        if (i) fclose(i);
        if (o) {
            bd_set_mtime(o, st->mtime_ns);
            fclose(o);
        }
    }
    free(src);
    free(dst);
    return 0;
}

static void clone_of(const char *name, const char *to, const char *d)
{
    copy_tree t;
    snprintf(t.from, sizeof(t.from), "%s", at(in(name)));
    snprintf(t.to, sizeof(t.to), "%s", at(in(to)));
    bd_mkdirs(t.to);
    CHECK(bd_walk(t.from, copy_cb, NULL, &t) == 0);
    disk(t.to, d);
}

static int g_said;
static void said_cb(void *ctx, const char *msg) { if (strstr(msg, ctx)) g_said++; }

static void test_clones(void)
{
    static const struct { const char *name, *red, *copy; } HOW[] = {
        {"other numbers", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "D|SER-B002|" TB "|VOL-B|blk:8:16|"},
        {"sector copy, a serial number each", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-B002|" TB "|VOL-A|blk:8:16|gpt:a/" TB},
        {"sector copy, no numbers", "||" TB "|VOL-A|blk:8:0|", "||" TB "|VOL-A|blk:8:16|"},
    };
    for (int i = 0; i < 3; i++) {
        int64_t id;
        bd_backup_stats bs;
        bd_scan_stats ss;
        bd_check_stats cs;
        /* Both at once: its copies do not count, and it is said once. */
        snprintf(g_case, sizeof(g_case), "clone, both plugged in: %s", HOW[i].name);
        bd_catalog *cat = begin(PC);
        int64_t red = set_up(cat, "Red", HOW[i].red);
        clone_of("Red", "Copy", HOW[i].copy);
        cat = again(cat);
        plug(cat, "Red", NULL);
        g_said = 0;
        OK(bd_media_connect(cat, at(in("Copy")), &id, said_cb, (void *)"at once"), cat);
        OK(bd_media_connect(cat, at(in("Red")), &id, said_cb, (void *)"at once"), cat);
        OK(bd_media_connect(cat, at(in("Copy")), &id, said_cb, (void *)"at once"), cat);
        CHECK(id == red && g_said == 1);
        CHECK(of(cat, red).suspect == 1 && places(cat) == 0);
        whole(cat);
        /* The copy as a drive of its own: two disks, two places once read. */
        int64_t two = 0, given = 0;
        OK(bd_media_split(cat, at(in("Copy")), "Second", &two, &given), cat);
        CHECK(given == 1 && of(cat, two).disk != of(cat, red).disk);
        OK(bd_media_check(cat, two, &cs, quiet, NULL), cat);
        if (of(cat, red).suspect) OK(bd_media_check(cat, red, &cs, quiet, NULL), cat);
        CHECK(places(cat) == 2 && !of(cat, two).maybe[0] && !of(cat, two).same[0]);
        whole(cat);
        cat = again(cat);
        plug(cat, "Red", NULL);
        CHECK(places(cat) == 2);
        bd_catalog_close(cat);

        /* The clone alone, before and after the next backup to the drive.
         * Before: it holds what the drive holds. A sector copy then stands
         * for the drive, and counts once. After: it lacks the new file. */
        for (int later = 0; later < 2; later++) {
            snprintf(g_case, sizeof(g_case), "clone alone, %s: %s", later ? "older" : "the same", HOW[i].name);
            cat = begin(PC);
            red = set_up(cat, "Red", HOW[i].red);
            OK(bd_catalog_copy_to_media(cat, red), cat);
            clone_of("Red", "Copy", HOW[i].copy);
            if (later) {
                bd_sleep_ms(20);
                FILE *f = bd_fopen(at(in("Files/b.txt")), "wb");
                if (f) {
                    fputs("later", f);
                    fclose(f);
                }
                OK(bd_scan(cat, &ss, quiet, NULL), cat);
                OK(bd_backup(cat, red, 0, &bs, quiet, NULL), cat);
                OK(bd_catalog_copy_to_media(cat, red), cat);
            }
            unplug(cat, red, "Red");
            cat = again(cat);
            OK(bd_media_connect(cat, at(in("Copy")), &id, quiet, NULL), cat);
            says s = of(cat, red);
            CHECK(id == red && s.suspect == (i == 0 ? 2 : later ? 3 : 0));
            CHECK(bd_drive_counts(cat, red) == !s.suspect);
            whole(cat);
            bd_catalog_close(cat);
        }
    }
}

static void test_wiped(void)
{
    static const struct { const char *name, *was, *now; int wiped, maybe; } HOW[] = {
        {"formatted, serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-N|blk:8:0|gpt:a/" TB, 1, 0},
        {"re-partitioned, serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-N|blk:8:0|gpt:n/" TB, 0, 2}, /* or another disk in one dock */
        {"formatted in another case", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Case|CASE-77|" TB "|VOL-N|blk:8:16|gpt:a/" TB, 0, 2}, /* or another one written from the same image */
        {"formatted, table's ID", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-N|blk:8:0|gpt:a/" TB, 0, 2},
        {"emptied, table's ID and volume number", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, 0, 2},
        {"emptied, serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "D|SER-A001|" TB "|VOL-A|blk:8:0|", 1, 0},
        {"one image on two disks", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-B002|" TB "|VOL-A|blk:8:16|gpt:a/" TB, 0, 2},
        /* The one number it had is gone, or another: it may be any disk. */
        {"re-partitioned, no serial number", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-N|blk:8:0|gpt:n/" TB, 0, 2},
        {"formatted, no number", "||" TB "|VOL-A|blk:8:0|", "||" TB "|VOL-N|blk:8:0|", 0, 2},
        {"it says nothing at all", "||" TB "|VOL-A|blk:8:0|", "||||blk:8:0|", 0, 1},
        /* Of its size, but it says of itself that it is another one. */
        {"another make", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Other||" TB "|VOL-N|blk:8:0|gpt:n/" TB, 0, 0},
        /* Another partition got its letter: it is not gone from its own. */
        {"several partitions", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB "|2", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB "|2", 1, 0},
        {"emptied, volume number", "||" TB "|V-AAAA|blk:8:0|", "||" TB "|V-AAAA|blk:8:0|", 0, 2},
        {"another disk", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "D|SER-B002|" TB "|VOL-B|blk:8:16|", 0, 0},
    };
    for (size_t i = 0; i < sizeof(HOW) / sizeof(HOW[0]); i++) {
        snprintf(g_case, sizeof(g_case), "wiped: %s", HOW[i].name);
        bd_catalog *cat = begin(PC);
        int64_t a = set_up(cat, "A", HOW[i].was);
        unplug(cat, a, "A");
        cat = again(cat);
        bd_mkdirs(at(in("A")));
        disk(at(in("A")), HOW[i].now);
        bd_media_note_wiped(cat);
        for (int k = 0; k < 2; k++) {
            says s = of(cat, a);
            CHECK(s.wiped == HOW[i].wiped && s.uncounted == (s.wiped ? 5 : s.maybe_wiped == 2 ? 8 : 0) && places(cat) == !s.uncounted);
            CHECK(s.maybe_wiped == HOW[i].maybe);
            cat = again(cat); /* it lasts */
        }
        if (HOW[i].wiped || HOW[i].maybe == 2) {
            /* Set up again as that drive: nothing of the old disk is held
             * against it. */
            bd_backup_stats bs;
            OK(bd_media_erased(cat, a, at(in("A"))), cat);
            CHECK(places(cat) == 0 && of(cat, a).counts);
            OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
            CHECK(places(cat) == 1 && !of(cat, a).suspect && !of(cat, a).wiped);
            /* The copies it had turn up again: an old one, not the drive. */
        }
        whole(cat);
        bd_catalog_close(cat);
    }
    /* What was in doubt before it was found wiped is so again when it is
     * back; and a wiped disk set up as a new drive is told so. */
    snprintf(g_case, sizeof(g_case), "wiped, and back");
    bd_catalog *cat = begin(PC);
    int64_t a = set_up(cat, "A", "D|SER-A001|" TB "|VOL-A|blk:8:0|");
    plug(cat, "A", "D|SER-B002|" TB "|VOL-B|blk:8:0|");
    CHECK(of(cat, a).suspect == 2);
    unplug(cat, a, "A");
    bd_mkdirs(at(in("A")));
    bd_media_note_wiped(cat);
    CHECK(of(cat, a).uncounted == 5 && of(cat, a).suspect == 0);
    bd_rmdir_empty(at(in("A")));
    plug(cat, "A", NULL);
    CHECK(of(cat, a).uncounted == 3 && of(cat, a).suspect == 2);
    bd_catalog_close(cat);
}

/* The disk of a drive that is away turns up somewhere else, without its
 * copies: surely it (2), one that may be it (1), or not said of it (0). */
static void test_elsewhere(void)
{
    static const struct { const char *name, *was, *now; int is; } HOW[] = {
        {"emptied, serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, 2},
        {"formatted, serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-N|blk:8:0|gpt:a/" TB "|1", 2},
        {"partitioned anew, serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-N|blk:8:0|gpt:n/" TB "|3", 1}, /* or another disk in that dock */
        {"emptied, no serial number", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, 1}, /* or a sector copy of it */
        {"formatted, table's ID", "||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "||" TB "|VOL-N|blk:8:0|gpt:a/" TB "|1", 1},
        {"emptied, volume number alone", "||" TB "|V-AAAA|blk:8:0|", "||" TB "|V-AAAA|blk:8:0|", 1},
        /* One of several partitions: the drive's may be the one beside it. */
        {"a partition beside it", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "|VOL-N|blk:8:0|gpt:a/" TB "|2", 1},
        {"emptied in another case, or a clone", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Case|CASE-77|" TB "|VOL-A|blk:8:0|gpt:a/" TB, 1},
        /* The same make and size, and no number: the j1 case, at another letter. */
        {"partitioned anew, no serial number", "Stick||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Stick||" TB "|VOL-N|blk:8:0|gpt:n/" TB, 1},
        {"of another make", "Stick||" TB "|VOL-A|blk:8:0|gpt:a/" TB, "Card||" TB "|VOL-N|blk:8:0|gpt:n/" TB, 0},
        {"of another size", "Stick||" TB "|VOL-A|blk:8:0|", "Stick||1000204140000|VOL-N|blk:8:0|", 0},
        {"it says no make", "||" TB "|VOL-A|blk:8:0|", "||" TB "|VOL-N|blk:8:0|", 0},
        {"it says nothing", "||" TB "|VOL-A|blk:8:0|", "||||blk:8:0|", 0},
        {"another serial number", "D|SER-A001|" TB "|VOL-A|blk:8:0|", "D|SER-B002|" TB "|VOL-B|blk:8:16|", 0},
        {"a sector copy to a disk of another number, formatted", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-B002|" TB "|VOL-N|blk:8:16|gpt:b/" TB, 0},
        {"the drive says nothing", "|||||", "D|SER-B002|" TB "|VOL-B|blk:8:16|", 0},
        {"locked", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "D|SER-A001|" TB "||blk:8:0|gpt:a/" TB "|1|locked", 0},
    };
    for (size_t i = 0; i < sizeof(HOW) / sizeof(HOW[0]); i++) {
        snprintf(g_case, sizeof(g_case), "elsewhere: %s", HOW[i].name);
        bd_catalog *cat = begin(PC);
        int64_t a = set_up(cat, "A", HOW[i].was);
        unplug(cat, a, "A");
        cat = again(cat);
        bd_mkdirs(at(in("M")));
        disk(at(in("M")), HOW[i].now);
        for (int k = 0; k < 2; k++) {
            bd_media_note_wiped(cat);
            says s = of(cat, a);
            CHECK(s.wiped == (HOW[i].is == 2) && s.maybe_wiped == (HOW[i].is == 1 ? 2 : 0));
            CHECK(places(cat) == !HOW[i].is);
            cat = again(cat);
        }
        int64_t it = 0;
        if (HOW[i].is == 2) CHECK(bd_media_match_disk(cat, at(in("M")), &it) == BD_OK && it == a);
        /* That disk goes: what was seen of the drive holds. */
        CHECK(bd_rmdir_empty(at(in("M"))) == 0);
        bd_media_note_wiped(cat);
        CHECK(places(cat) == !HOW[i].is);
        /* The drive itself is plugged in: it counts, and that disk is not it,
         * from now on, unless it says that it is. */
        plug(cat, "A", HOW[i].was);
        CHECK(places(cat) == 1 && !of(cat, a).maybe_wiped && !of(cat, a).wiped);
        unplug(cat, a, "A");
        cat = again(cat);
        bd_mkdirs(at(in("M")));
        bd_media_note_wiped(cat);
        CHECK(places(cat) == !(HOW[i].is && (strstr(HOW[i].now, "VOL-A") || strstr(HOW[i].now, "V-AAAA")) && !strstr(HOW[i].now, "CASE-77")));
        whole(cat);
        bd_catalog_close(cat);
    }

    /* Another drive, of the same make and with no number either, is plugged
     * in: it is itself, never the one that is away. */
    snprintf(g_case, sizeof(g_case), "elsewhere: two alike");
    bd_catalog *cat = begin(PC);
    int64_t a = set_up(cat, "A", "Stick||" TB "|VOL-A|blk:8:0|gpt:a/" TB), b;
    unplug(cat, a, "A");
    b = set_up(cat, "B", "Stick||" TB "|VOL-B|blk:8:16|gpt:b/" TB);
    bd_media_note_wiped(cat);
    CHECK(places(cat) == 1 && of(cat, a).maybe_wiped == 3); /* B may be A, whatever was said, until A was there */
    plug(cat, "A", NULL);
    CHECK(places(cat) == 2 && !of(cat, a).maybe_wiped);
    unplug(cat, a, "A");
    bd_media_note_wiped(cat);
    CHECK(places(cat) == 2 && !of(cat, a).maybe_wiped);
    /* Nor when it is emptied: that one is the other drive. */
    unplug(cat, b, "B");
    bd_mkdirs(at(in("M")));
    disk(at(in("M")), "Stick||" TB "|VOL-B|blk:8:16|gpt:b/" TB);
    bd_media_note_wiped(cat);
    CHECK(of(cat, b).maybe_wiped == 2 && !of(cat, a).wiped && !of(cat, a).maybe_wiped && places(cat) == 1);
    bd_catalog_close(cat);

    /* Two partitions of a disk are two drives: one is plugged in, the other
     * locked, or has no letter. */
    for (int locked = 0; locked < 2; locked++) {
        snprintf(g_case, sizeof(g_case), "elsewhere: two partitions, one %s", locked ? "locked" : "not there");
        cat = begin(PC);
        a = set_up(cat, "A", "D|SER-A001|" TB "|VOL-A|blk:8:0@8:1|gpt:a/" TB "|2");
        b = set_up(cat, "B", "D|SER-A001|" TB "|VOL-B|blk:8:0@8:2|gpt:a/" TB "|2");
        unplug(cat, a, "A");
        if (locked) {
            bd_mkdirs(at(in("A")));
            disk(at(in("A")), "D|SER-A001|" TB "||blk:8:0@8:1|gpt:a/" TB "|2|locked");
        }
        cat = again(cat);
        plug(cat, "B", NULL);
        bd_media_note_wiped(cat);
        CHECK(!of(cat, a).wiped && !of(cat, a).maybe_wiped && of(cat, a).counts);
        bd_catalog_close(cat);
    }

    /* The folder a drive was set up in is gone from its disk. */
    for (int k = 0; k < 3; k++) {
        static const char *const NOW[] = {"D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB, "E|SER-B002|" TB "|VOL-B|blk:8:16|gpt:b/" TB, "||||blk:8:0|"};
        snprintf(g_case, sizeof(g_case), "a folder of a disk, gone: %d", k);
        cat = begin(PC);
        disk(at(in("A")), NOW[0]);
        a = set_up(cat, "A/Saves", NOW[0]);
        g_disks--; /* a folder of A, no volume */
        CHECK(places(cat) == 1);
        bd_media_disconnect(cat, a);
        char away[900];
        snprintf(away, sizeof(away), "%s-away", at(g_dir));
        CHECK(bd_rename_noreplace(at(in("A/Saves")), away) == 0);
        disk(at(in("A")), NOW[k]);
        cat = again(cat);
        bd_media_note_wiped(cat);
        CHECK(of(cat, a).wiped == (k == 0) && of(cat, a).counts == (k != 0) && of(cat, a).maybe_wiped == (k == 2));
        if (k == 0) {
            /* Set up again, it is that folder. */
            OK(bd_media_erased(cat, a, at(in("A/Saves"))), cat);
            CHECK(of(cat, a).counts && !of(cat, a).wiped && places(cat) == 0);
        }
        bd_catalog_close(cat);
    }

    /* Another drive's folder was put over its own: its disk is there, and none
     * of its copies. */
    snprintf(g_case, sizeof(g_case), "under another drive's folder");
    cat = begin(PC);
    a = set_up(cat, "A", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB);
    b = set_up(cat, "B", "E|SER-B002|" TB "|VOL-B|blk:8:16|gpt:b/" TB);
    unplug(cat, b, "B");
    char from[900], to[900];
    snprintf(from, sizeof(from), "%s-away/B", at(g_dir));
    CHECK(bd_rename_noreplace(from, at(in("B"))) == 0);
    snprintf(to, sizeof(to), "%s-away/its-own", at(g_dir));
    CHECK(bd_rename_noreplace(at(in("B/BRODALF")), to) == 0);
    {
        copy_tree t;
        snprintf(t.from, sizeof(t.from), "%s", at(in("A/BRODALF")));
        snprintf(t.to, sizeof(t.to), "%s", at(in("B/BRODALF")));
        bd_mkdirs(t.to);
        CHECK(bd_walk(t.from, copy_cb, NULL, &t) == 0);
    }
    unplug(cat, a, "A");
    cat = again(cat);
    plug(cat, "B", NULL);
    CHECK(of(cat, a).suspect == 2); /* A's folder, on another disk */
    bd_media_note_wiped(cat);
    CHECK(of(cat, b).wiped && places(cat) == 0);
    bd_catalog_close(cat);
}

/* This database's folder is on the drive's disk under another name, or in
 * another folder: the drive is not wiped, and is told where it is. */
static char g_from[1024], g_to[1024];
static int moved_info_cb(void *ctx, const bd_media_info *m)
{
    (void)ctx;
    snprintf(g_from, sizeof(g_from), "%s", m->moved_from);
    snprintf(g_to, sizeof(g_to), "%s", m->moved_to);
    for (char *p = g_from; *p; p++) if (*p == '\\') *p = '/';
    for (char *p = g_to; *p; p++) if (*p == '\\') *p = '/';
    return m->uncounted;
}

static void test_moved(void)
{
    char id[40];
    static const struct { const char *name, *from, *to, *said_from, *said_to; int found; } HOW[] = {
        {"into a folder", "BRODALF", "Backups/BRODALF", "Backups/BRODALF", "BRODALF", 1},
        {"two folders down", "BRODALF", "Old things/2024/BRODALF", "Old things/2024/BRODALF", "BRODALF", 1},
        {"another name", "BRODALF", "BRODALF photos", "BRODALF photos", "BRODALF", 1},
        {"a name of their own", "BRODALF", "Safe copies", "Safe copies", "BRODALF", 1},
        {"another name, two folders down", "BRODALF", "a/b/Safe copies", "", "", 0},
        {"the database's folder, another name", "BRODALF/@", "BRODALF/@.old", "BRODALF/@.old", "BRODALF/@", 1},
        {"the database's folder, a name of its own", "BRODALF/@", "BRODALF/mine", "BRODALF/mine", "BRODALF/@", 1},
        {"the database's folder at the top", "BRODALF/@", "@", "@", "BRODALF/@", 1},
        {"deeper than is looked", "BRODALF", "a/b/c/d/BRODALF", "", "", 0},
        {"off the disk", "BRODALF", "../r-off", "", "", 0},
    };
    for (size_t i = 0; i < sizeof(HOW) / sizeof(HOW[0]); i++)
        for (int elsewhere = 0; elsewhere < 2; elsewhere++) {
            snprintf(g_case, sizeof(g_case), "moved: %s%s", HOW[i].name, elsewhere ? ", at another place" : "");
            bd_catalog *cat = begin(PC);
            int64_t a = set_up(cat, "A", "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB);
            const char *root = elsewhere ? "M" : "A";
            char path[4][900];
            const char *text[4] = {HOW[i].from, HOW[i].to, HOW[i].said_from, HOW[i].said_to};
            snprintf(id, sizeof(id), "%s", bd_catalog_uuid(cat));
            bd_media_disconnect(cat, a);
            if (elsewhere) {
                CHECK(bd_rename_noreplace(at(in("A")), at(in("M"))) == 0);
                disk(at(in("M")), "D|SER-A001|" TB "|VOL-A|blk:8:0|gpt:a/" TB);
            }
            for (int k = 0; k < 4; k++) {
                const char *star = strchr(text[k], '@');
                char rel[300];
                snprintf(rel, sizeof(rel), "%s/%.*s%s%s", root, star ? (int)(star - text[k]) : (int)strlen(text[k]), text[k], star ? id : "", star ? star + 1 : "");
                snprintf(path[k], sizeof(path[k]), "%s", text[k][0] ? at(in(rel)) : "");
            }
            char up[900];
            snprintf(up, sizeof(up), "%s", path[1]);
            *strrchr(up, '/') = '\0';
            bd_mkdirs(up);
            CHECK(bd_rename_noreplace(path[0], path[1]) == 0);
            cat = again(cat);
            for (int k = 0; k < 2; k++) {
                bd_media_note_wiped(cat);
                says s = of(cat, a);
                bd_media_get(cat, a, 0, moved_info_cb, NULL);
                CHECK(s.uncounted == (HOW[i].found ? 7 : 5) && places(cat) == 0);
                CHECK(strcmp(g_from, path[2]) == 0);
                CHECK(strcmp(g_to, path[3]) == 0);
                cat = again(cat);
            }
            if (HOW[i].found) {
                /* Not set up again, not as a new drive; put back, it counts. */
                int64_t it = 0;
                CHECK(bd_media_erased(cat, a, at(in(root))) == BD_ERR_EXISTS);
                CHECK(bd_media_init(cat, at(in(root)), "New", BD_MEDIA_COPY_LATER, &it) == BD_ERR_EXISTS);
                CHECK(bd_media_match_disk(cat, at(in(root)), &it) == BD_ERR_EXISTS && it == 0);
                CHECK(strcmp(path[3], path[0]) == 0);
                CHECK(bd_rename_noreplace(path[2], path[3]) == 0);
            } else
                CHECK(bd_rename_noreplace(path[1], path[0]) == 0);
            OK(bd_media_connect(cat, at(in(root)), &a, quiet, NULL), cat);
            CHECK(places(cat) == 1 && of(cat, a).uncounted == 0);
            whole(cat);
            bd_catalog_close(cat);
        }
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-disks-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    char *full = bd_full_path(base);
    if (full) {
        snprintf(base, sizeof(base), "%s", full);
        for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    }
    free(full);
    bd_test_hw_read = reads;
    bd_test_volume_key = folder_key;
    bd_test_volume_top = volume_top;
    bd_test_volume_locked = is_locked;
    test_pairs();
    test_turns_up();
    test_and_the_pc();
    test_more();
    test_clones();
    test_wiped();
    test_elsewhere();
    test_moved();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
