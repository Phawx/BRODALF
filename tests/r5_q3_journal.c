/* A file whose contents change while its size and times stay (a program that
 * writes it through a memory map, on NTFS), and the disk's journal, which
 * tells of it (bd_test_journal stands in for it).
 *
 * - without a journal a scan does not see it; with one it is a new version,
 *   also for the scan that reads every file: no damage
 * - one that could not be read then is read by the next scan, though the
 *   journal does not name it again
 * - a scan that finds nothing changes nothing, though the journal went on
 * - a journal is asked only from the last whole scan on
 * (POSIX only: the file's number is st_ino.) */
#include "brodalf.h"
#include "internal.h"
#include "test_tree.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
#define CHECK(cond) \
    do { if (!(cond)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static char base[] = "/tmp/r5_q3_journal.XXXXXX";

static const char *at(const char *rel)
{
    static char b[4][300];
    static int i;
    i = (i + 1) & 3;
    snprintf(b[i], sizeof(b[i]), "%s/%s", base, rel);
    return b[i];
}

/* Written with the size and the old date it has. */
static void put(const char *rel, char c)
{
    char data[5000];
    memset(data, c, sizeof(data));
    FILE *f = fopen(at(rel), "wb");
    if (!f || fwrite(data, 1, sizeof(data), f) != sizeof(data) || fclose(f) != 0) exit(2);
    struct timespec t[2] = {{1700000000, 0}, {1700000000, 0}};
    if (utimensat(AT_FDCWD, at(rel), t, 0) != 0) exit(2);
}

static bd_scan_stats scan(bd_catalog *cat, int bitrot)
{
    bd_scan_stats st;
    bd_scan_opts o;
    memset(&o, 0, sizeof(o));
    o.bitrot = bitrot;
    memset(&st, 0, sizeof(st));
    if (bd_scan_ex(cat, &o, &st, NULL, NULL) != BD_OK) { fprintf(stderr, "scan: %s\n", bd_catalog_error(cat)); exit(2); }
    return st;
}

int main(void)
{
    if (!mkdtemp(base) || mkdir(at("docs"), 0755) != 0) return 2;
    bd_test_no_change_time = 1; /* it does not move */
    put("docs/a.dat", 'a');
    put("docs/b.dat", 'b');
    struct stat sa, sb;
    if (stat(at("docs/a.dat"), &sa) != 0 || stat(at("docs/b.dat"), &sb) != 0) return 2;
    bd_catalog *cat;
    int64_t src;
    if (bd_catalog_create(at("c.brodalf"), &cat) != BD_OK || bd_source_add(cat, at("docs"), &src) != BD_OK) return 2;
    CHECK(scan(cat, 0).files_new == 2);

    /* No journal: not seen, but by the scan that reads it. */
    put("docs/a.dat", 'A');
    CHECK(scan(cat, 0).files_changed == 0);
    CHECK(scan(cat, 1).files_damaged == 1);
    put("docs/a.dat", 'a');
    CHECK(scan(cat, 1).files_damaged == 0);

    /* The first scan with one has no place to ask from. */
    bd_test_journal_t j = {{(uint64_t)sa.st_dev, 7, 100}, {(uint64_t)sa.st_ino, 0}};
    bd_test_journal = &j;
    CHECK(scan(cat, 0).files_changed == 0);
    put("docs/a.dat", 'A');
    CHECK(scan(cat, 0).files_changed == 0); /* it has nothing new */
    j.now.next = 200;
    CHECK(scan(cat, 0).files_changed == 1);
    CHECK(scan(cat, 0).files_changed == 0);

    /* Written over with what it had: read, no new version. */
    j.now.next = 300;
    CHECK(scan(cat, 0).files_changed == 0);

    /* The scan that reads every file: a change, not damage. */
    put("docs/a.dat", 'x');
    j.now.next = 400;
    bd_scan_stats st = scan(cat, 1);
    CHECK(st.files_changed == 1 && st.files_damaged == 0);

    /* It cannot be read when it is named. */
    put("docs/b.dat", 'B');
    j.now.next = 500;
    j.id[0] = (uint64_t)sb.st_ino;
    bd_test_unreadable = "b.dat";
    st = scan(cat, 0);
    CHECK(st.files_changed == 0 && st.errors == 1);
    CHECK(bd_files_unread(cat, NULL, NULL) == 1); /* and no copy counts as it until then */
    bd_test_unreadable = NULL;
    CHECK(scan(cat, 0).files_changed == 1);
    CHECK(scan(cat, 0).files_changed == 0);

    /* Nothing changed: no more to save than without a journal. */
    int64_t changes = bd_catalog_changes(cat);
    bd_test_journal = NULL;
    scan(cat, 0);
    int64_t without = bd_catalog_changes(cat) - changes;
    bd_test_journal = &j;
    j.now.next = 501;
    j.id[0] = 1;
    scan(cat, 0);
    CHECK(bd_catalog_changes(cat) - changes == 2 * without);

    /* The number of a file on another disk is another file. */
    put("docs/a.dat", 'y');
    j.now.volume++;
    j.id[0] = (uint64_t)sa.st_ino;
    j.now.next = 600;
    scan(cat, 0);
    j.now.next = 700;
    CHECK(scan(cat, 0).files_changed == 0);

    bd_catalog_close(cat);
    remove_tree(base);
    rmdir(base);
    if (!failures) puts("ok");
    return failures != 0;
}
