/* Where the disk's change journal could not tell a scan what was written
 * through memory, that is kept (bd_source_journal) and said once, until a
 * scan with it, or one that reads every file, makes it good
 * (bd_test_journal stands in for the journal). POSIX only. */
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

static char base[] = "/tmp/r6_s2_journal.XXXXXX";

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

static int notes;
static void log_fn(void *ctx, const char *line)
{
    (void)ctx;
    if (strstr(line, "change journal")) notes++;
}

static bd_scan_stats scan(bd_catalog *cat, int bitrot)
{
    bd_scan_stats st;
    bd_scan_opts o;
    memset(&o, 0, sizeof(o));
    o.bitrot = bitrot;
    memset(&st, 0, sizeof(st));
    if (bd_scan_ex(cat, &o, &st, log_fn, NULL) != BD_OK) { fprintf(stderr, "scan: %s\n", bd_catalog_error(cat)); exit(2); }
    return st;
}

int main(void)
{
    if (!mkdtemp(base) || mkdir(at("docs"), 0755) != 0) return 2;
    bd_test_no_change_time = 1; /* it does not move */
    put("docs/a.dat", 'a');
    struct stat sa;
    if (stat(at("docs/a.dat"), &sa) != 0) return 2;
    bd_catalog *cat;
    int64_t src;
    if (bd_catalog_create(at("c.brodalf"), &cat) != BD_OK || bd_source_add(cat, at("docs"), &src) != BD_OK) return 2;

    /* A disk that never has a journal: nothing to say. */
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == 0 && notes == 0);

    /* One that is off: said by the first scan, kept, also after a scan that
     * reads every file, as what is written next is not seen either. */
    bd_test_journal_t j = {{(uint64_t)sa.st_dev, 7, 100}, {1, 0}, 1, 0};
    bd_test_journal = &j;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == BD_JOURNAL_OFF && notes == 1);
    scan(cat, 0);
    scan(cat, 1);
    CHECK(bd_source_journal(cat, src) == BD_JOURNAL_OFF && notes == 1);

    /* Turned on: what was written before is still not known, until a scan
     * reads every file. */
    j.off = 0;
    scan(cat, 0);
    j.now.next = 200;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == BD_JOURNAL_GAP && notes == 1);
    scan(cat, 1);
    CHECK(bd_source_journal(cat, src) == 0 && notes == 1);
    j.now.next = 300;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == 0 && notes == 1);

    /* It wrapped since: said again, once. */
    j.lost = 1;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == BD_JOURNAL_GAP && notes == 2);
    j.lost = 0;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == BD_JOURNAL_GAP && notes == 2);
    scan(cat, 1);
    CHECK(bd_source_journal(cat, src) == 0);

    /* Off for a while, but it goes back to before when it is on again. */
    j.off = 1;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == BD_JOURNAL_OFF && notes == 3);
    j.off = 0;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == 0);

    /* Another disk has a journal of its own; its files are read anyway. */
    j.now.volume++;
    j.lost = 1;
    scan(cat, 0);
    CHECK(bd_source_journal(cat, src) == 0 && notes == 3);

    bd_catalog_close(cat);
    remove_tree(base);
    rmdir(base);
    if (!failures) puts("ok");
    return failures != 0;
}
