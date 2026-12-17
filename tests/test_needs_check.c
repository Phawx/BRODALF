/* A drive or a volume that needs a check (bd_needs_check): a FAT or exFAT
 * drive that was not closed properly, which Windows marks so until it is
 * checked. A rename cut short there can leave two names sharing one file's
 * space on the disk, so removing, truncating or writing over the one spoils
 * the other. There BRODALF removes, truncates and writes over nothing it did
 * not make in the same run, and renames over nothing: what is left over
 * stays, counted as before. Nothing here needs Windows or FAT: the volume's
 * answer comes from bd_test_volume_needs_check, which says that every path
 * under one of the folders listed in dirty[] needs a check, and that every
 * other path does not. */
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
    static char buf[16][2048];
    static int i = 0;
    i = (i + 1) % 16;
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

/* The whole file, malloc'd; NULL if it cannot be read. */
static char *read_all(const char *path, size_t *len)
{
    FILE *f = bd_fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, n = 0, got;
    char *buf = malloc(cap + 1);
    while (buf && (got = fread(buf + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) {
            char *more = realloc(buf, cap * 2 + 1);
            if (!more) { free(buf); buf = NULL; break; }
            buf = more;
            cap *= 2;
        }
    }
    fclose(f);
    if (buf) buf[n] = '\0';
    if (len) *len = n;
    return buf;
}

static int file_is(const char *path, const char *text)
{
    char *got = read_all(path, NULL);
    int same = got && strcmp(got, text) == 0;
    free(got);
    return same;
}

/* Two files hold the same bytes. */
static int same_bytes(const char *a, const char *b)
{
    size_t la = 0, lb = 0;
    char *x = read_all(a, &la), *y = read_all(b, &lb);
    int same = x && y && la == lb && memcmp(x, y, la) == 0;
    free(x);
    free(y);
    return same;
}

static int copy_file(const char *from, const char *to)
{
    size_t n = 0;
    char *data = read_all(from, &n);
    FILE *out = data ? bd_fopen(to, "wb") : NULL;
    int ok = out && fwrite(data, 1, n, out) == n;
    if (out && fclose(out) != 0) ok = 0;
    free(data);
    return ok;
}

static int there(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

static void set_old(const char *path)
{
    FILE *f = bd_fopen(path, "r+b");
    CHECK(f && bd_set_mtime(f, (bd_now_ms() - 30LL * 24 * 3600 * 1000) * 1000000) == 0);
    if (f) fclose(f);
}

static int64_t count_rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    return n;
}

/* The test folders all sit on one disk: every drive is a disk of its own. */
static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

/* ---- The volumes that need a check ------------------------------------------ */

static char dirty[8][1200];
static int ndirty;
static int64_t asked;

static void mark_dirty(const char *folder)
{
    if (ndirty < 8) snprintf(dirty[ndirty++], sizeof(dirty[0]), "%s", folder);
}

static void mark_clean(void)
{
    ndirty = 0;
}

/* One character of a path, as compared: either slash alike, and on
 * Windows letter case aside. */
static int path_char(char c)
{
    if (c == '\\') return '/';
#ifdef _WIN32
    if (c >= 'A' && c <= 'Z') return c - 'A' + 'a';
#endif
    return (unsigned char)c;
}

static int fake_needs_check(const char *path)
{
    asked++;
    for (int i = 0; path && i < ndirty; i++) {
        size_t n = strlen(dirty[i]), k = 0;
        while (k < n && path[k] && path_char(path[k]) == path_char(dirty[i][k])) k++;
        if (k == n && (path[n] == '\0' || path[n] == '/' || path[n] == '\\')) return 1;
    }
    return 0;
}

/* Files under dir whose names end with end, counted. */
typedef struct { const char *end; int n; } ends_walk;

static int count_ending(void *ctx, const char *rel, const bd_stat_t *st)
{
    ends_walk *w = ctx;
    size_t n = strlen(rel), m = strlen(w->end);
    if (st->is_file && n >= m && strcmp(rel + n - m, w->end) == 0) w->n++;
    return 0;
}

static int files_ending(const char *dir, const char *end)
{
    ends_walk w = {end, 0};
    bd_walk(dir, count_ending, NULL, &w);
    return w.n;
}

/* A catalog with one backup root (Src, with a.txt) and a drive, in its own
 * folder under base. */
static bd_catalog *setup(const char *name, int64_t *drive)
{
    char rel[256];
    snprintf(rel, sizeof(rel), "%s/Src/a.txt", name);
    write_file(at(rel), "alpha alpha");
    snprintf(rel, sizeof(rel), "%s/drive", name);
    bd_mkdirs(at(rel));
    snprintf(rel, sizeof(rel), "%s/c.brodalf", name);
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at(rel), &cat), NULL);
    int64_t src;
    snprintf(rel, sizeof(rel), "%s/Src", name);
    REQUIRE_OK(bd_source_add(cat, at(rel), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    snprintf(rel, sizeof(rel), "%s/drive", name);
    REQUIRE_OK(bd_media_init(cat, at(rel), "Stick", 0, drive), cat);
    return cat;
}

/* ---- Half-written files left on a drive ------------------------------------- */

/* On a drive that needs a check, leftovers are counted as before and kept:
 * bd_media_remove_leftovers removes none and says why; a check still
 * counts them. Once the drive is checked, they go as before. */
static void test_leftovers(void)
{
    int64_t drive;
    bd_catalog *cat = setup("lo", &drive);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1);
    char dir[1300], left[1400];
    snprintf(dir, sizeof(dir), "%s/lo/drive/BRODALF/%s", base, bd_catalog_uuid(cat));
    snprintf(left, sizeof(left), "%s/Src/gone.txt.brodalf-tmp", dir);
    write_file(left, "half a copy");
    set_old(left);

    mark_dirty(at("lo/drive"));
    CHECK(bd_media_needs_check(cat, drive) == 1);
    CHECK(bd_path_needs_check(at("lo/drive")) == 1);
    int64_t n = -1, bytes = -1, removed = -1;
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 1 && bytes == (int64_t)strlen("half a copy"));
    CHECK(bd_media_remove_leftovers(cat, drive, &removed) == BD_ERR_INVALID);
    CHECK(removed == 0);
    CHECK(strstr(bd_catalog_error(cat), "removes nothing on it") != NULL);
    CHECK(file_is(left, "half a copy"));
    /* Still counted, by a check too, and the copy still counts. */
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 1);
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.leftovers == 1 && cs.ok == 1 && cs.missing == 0 && cs.bad == 0);
    CHECK(file_is(left, "half a copy"));

    /* Checked: removed as before. */
    mark_clean();
    CHECK(bd_media_needs_check(cat, drive) == 0);
    REQUIRE_OK(bd_media_remove_leftovers(cat, drive, &removed), cat);
    CHECK(removed == 1 && !there(left));
    bd_catalog_close(cat);
}

/* ---- A backup to a drive that needs a check ---------------------------------- */

/* The copies are written, as new files, and count; nothing there before is
 * removed or written over: a temp file left at the very name a copy would
 * be written under stays as it was, still counted as left over, and the
 * copy takes the next temp name; the drive's ID file does the same with a
 * temp file left at its name. Once the drive is checked the leftover goes. */
static void test_backup_keeps(void)
{
    int64_t drive;
    bd_catalog *cat = setup("bk", &drive);
    char dir[1300], left[1400], copy[1400], other[1400];
    snprintf(dir, sizeof(dir), "%s/bk/drive/BRODALF/%s", base, bd_catalog_uuid(cat));
    snprintf(left, sizeof(left), "%s/Src/a.txt" BD_TMP_MARKER, dir);
    snprintf(copy, sizeof(copy), "%s/Src/a.txt", dir);
    snprintf(other, sizeof(other), "%s/Src/a.txt.1" BD_TMP_MARKER, dir);
    write_file(left, "left by a copy cut short");
    set_old(left);
    int64_t n = -1, bytes = -1;
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 1);

    mark_dirty(at("bk/drive"));
    asked = 0;
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(asked > 0);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    CHECK(file_is(copy, "alpha alpha"));
    CHECK(file_is(left, "left by a copy cut short"));
    CHECK(!there(other)); /* the copy's own temp name: it has its name now */
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM copies WHERE state='ok'") == 1);
    /* The only temp file on the drive is the one left (the catalog's copy
     * there took its name too), and it is still counted. */
    CHECK(files_ending(dir, BD_TMP_MARKER) == 1);
    REQUIRE_OK(bd_media_leftovers(cat, drive, &n, &bytes), cat);
    CHECK(n == 1);
    /* The copy counts: a check reads it back as good. */
    bd_check_stats cs;
    REQUIRE_OK(bd_media_check(cat, drive, &cs, quiet, NULL), cat);
    CHECK(cs.ok == 1 && cs.bad == 0 && cs.missing == 0 && cs.leftovers == 1);
    CHECK(file_is(left, "left by a copy cut short") && file_is(copy, "alpha alpha"));

    /* A drive set up there: the temp file left at the ID file's temp name
     * stays; the ID file is written under the next. */
    char iddir[1300], idfile[1400], idleft[1400];
    snprintf(iddir, sizeof(iddir), "%s/bk/drive2/BRODALF/%s", base, bd_catalog_uuid(cat));
    snprintf(idfile, sizeof(idfile), "%s/" BD_MEDIA_FILE, iddir);
    snprintf(idleft, sizeof(idleft), "%s/" BD_MEDIA_FILE BD_TMP_MARKER, iddir);
    write_file(idleft, "an ID file's temp name left by a cut");
    mark_dirty(at("bk/drive2"));
    int64_t second = 0;
    REQUIRE_OK(bd_media_init(cat, at("bk/drive2"), "Second", 0, &second), cat);
    CHECK(second > 0 && there(idfile));
    CHECK(file_is(idleft, "an ID file's temp name left by a cut"));
    snprintf(other, sizeof(other), "%s/" BD_MEDIA_FILE ".1" BD_TMP_MARKER, iddir);
    CHECK(!there(other));
    REQUIRE_OK(bd_backup(cat, second, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);

    /* Checked: the leftover goes as before. */
    mark_clean();
    int64_t removed = -1;
    REQUIRE_OK(bd_media_remove_leftovers(cat, drive, &removed), cat);
    CHECK(removed == 1 && !there(left) && file_is(copy, "alpha alpha"));
    bd_catalog_close(cat);
}

/* ---- The catalog's saves ------------------------------------------------------- */

static int64_t sources_in(const char *path)
{
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_open(path, &cat), NULL);
    int64_t n = count_rows(cat, "SELECT COUNT(*) FROM sources");
    bd_catalog_close(cat);
    return n;
}

/* On a volume that needs a check the catalog still saves, every time: a
 * save left over (".saving", which a cut rename may have left sharing its
 * space with the catalog file) is never truncated, and the catalog file
 * this process did not save is never replaced: both are set aside as
 * .kept1, .kept2 (renamed, nothing freed), and the save takes the name. A
 * file this process saved is replaced as usual. Once the volume is
 * checked, the next save removes the kept files. */
static void test_catalog_saves(void)
{
    bd_mkdirs(at("cs"));
    char p[1300], saving[1400], k1[1400], k2[1400], k3[1400], k4[1400], before[1300];
    snprintf(p, sizeof(p), "%s", at("cs/c.brodalf"));
    snprintf(saving, sizeof(saving), "%s.saving", p);
    snprintf(k1, sizeof(k1), "%s.kept1", p);
    snprintf(k2, sizeof(k2), "%s.kept2", p);
    snprintf(k3, sizeof(k3), "%s.kept3", p);
    snprintf(k4, sizeof(k4), "%s.kept4", p);
    snprintf(before, sizeof(before), "%s", at("cs-before.brodalf"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(p, &cat), NULL);
    bd_catalog_close(cat);
    int64_t src;
    bd_mkdirs(at("cs-src/one"));
    bd_mkdirs(at("cs-src/two"));
    bd_mkdirs(at("cs-src/three"));
    bd_mkdirs(at("cs-src/four"));

    /* A save cut short between its two names, as FAT and exFAT leave it:
     * the catalog file and .saving both there. */
    CHECK(copy_file(p, saving));
    CHECK(copy_file(p, before));
    mark_dirty(at("cs"));
    REQUIRE_OK(bd_catalog_open(p, &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("cs-src/one"), &src), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!there(saving));
    CHECK(same_bytes(k1, before)); /* the .saving left over */
    CHECK(same_bytes(k2, before)); /* the catalog file it did not save */
    CHECK(!there(k3));
    /* Saved again by the same process: its own file, replaced as usual. */
    REQUIRE_OK(bd_source_add(cat, at("cs-src/two"), &src), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!there(k3) && !there(saving));
    bd_catalog_close(cat);
    CHECK(sources_in(p) == 2);

    /* Another run: the file there is not its own, so it is set aside. */
    REQUIRE_OK(bd_catalog_open(p, &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("cs-src/three"), &src), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(there(k3) && !there(k4) && same_bytes(k1, before) && same_bytes(k2, before));
    bd_catalog_close(cat);
    CHECK(sources_in(p) == 3);
    bd_catalog *kept;
    REQUIRE_OK(bd_catalog_open(k3, &kept), NULL); /* the save before, whole */
    CHECK(count_rows(kept, "SELECT COUNT(*) FROM sources") == 2);
    bd_catalog_close(kept);

    /* A new catalog there saves too (nothing at its name to set aside). */
    REQUIRE_OK(bd_catalog_create(at("cs/new.brodalf"), &cat), NULL);
    CHECK(there(at("cs/new.brodalf")) && !there(at("cs/new.brodalf.kept1")));
    bd_catalog_close(cat);

    /* Checked: the next save removes the kept files, and only them. */
    mark_clean();
    CHECK(copy_file(before, at("cs/c.brodalf.kept")));     /* not a name it sets aside under */
    CHECK(copy_file(before, at("cs/c.brodalf.kept2x")));
    REQUIRE_OK(bd_catalog_open(p, &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("cs-src/four"), &src), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    CHECK(!there(k1) && !there(k2) && !there(k3));
    CHECK(there(at("cs/c.brodalf.kept")) && there(at("cs/c.brodalf.kept2x")));
    bd_catalog_close(cat);
    CHECK(sources_in(p) == 4);
}

/* ---- The marker of jobs running ---------------------------------------------- */

/* A job's marker beside the catalog on a volume that needs a check: one
 * this run writes it removes when the job ends; a temp file left at its
 * name stays; a marker left by an earlier run stays as it is (and still
 * says what was cut short) until the volume is checked. */
static void test_job_marker(void)
{
    int64_t drive;
    bd_catalog *cat = setup("jm", &drive);
    char job[1300], jobleft[1400], job1[1400], marker[1300];
    snprintf(job, sizeof(job), "%s", at("jm/c.brodalf.job"));
    snprintf(jobleft, sizeof(jobleft), "%s" BD_TMP_MARKER, job);
    snprintf(job1, sizeof(job1), "%s.1" BD_TMP_MARKER, job);
    snprintf(marker, sizeof(marker), "%s", at("jm-marker"));
    /* A marker as a job cut short leaves it. */
    bd_jobs_running_add(cat, 1, "backup", drive, "", bd_now_ms());
    CHECK(there(job) && copy_file(job, marker));
    bd_jobs_running_remove(cat, 1, 1);
    CHECK(!there(job));
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    write_file(jobleft, "a marker's temp name left by a cut");
    mark_dirty(at("jm"));
    REQUIRE_OK(bd_catalog_open(at("jm/c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_media_connect(cat, at("jm/drive"), &drive, quiet, NULL), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1);
    CHECK(!there(job) && !there(job1));
    CHECK(file_is(jobleft, "a marker's temp name left by a cut"));
    bd_catalog_close(cat);

    /* An earlier run's marker. */
    CHECK(copy_file(marker, job));
    REQUIRE_OK(bd_catalog_open(at("jm/c.brodalf"), &cat), NULL);
    bd_job_cut cut;
    CHECK(bd_catalog_job_cut(cat, &cut) == 1);
    REQUIRE_OK(bd_media_connect(cat, at("jm/drive"), &drive, quiet, NULL), cat);
    REQUIRE_OK(bd_media_check(cat, drive, &(bd_check_stats){0}, quiet, NULL), cat);
    CHECK(same_bytes(job, marker));
    bd_catalog_job_cut_seen(cat);
    CHECK(same_bytes(job, marker));
    CHECK(file_is(jobleft, "a marker's temp name left by a cut") && !there(job1));
    bd_catalog_close(cat);

    /* Checked: once seen, it goes. */
    mark_clean();
    REQUIRE_OK(bd_catalog_open(at("jm/c.brodalf"), &cat), NULL);
    CHECK(bd_catalog_job_cut(cat, &cut) == 1);
    bd_catalog_job_cut_seen(cat);
    CHECK(!there(job));
    bd_catalog_close(cat);
}

/* ---- Other jobs that would remove or write over ------------------------------ */

static char fake_on[64][1300];
static int nfake_on, fake_calls;

static int fake_compressed(const char *path)
{
    for (int i = 0; i < nfake_on; i++)
        if (strcmp(fake_on[i], path) == 0) return 1;
    return 0;
}

static int fake_set_compressed(const char *path, int on)
{
    fake_calls++;
    for (int i = 0; i < nfake_on; i++)
        if (strcmp(fake_on[i], path) == 0) {
            if (!on) snprintf(fake_on[i], sizeof(fake_on[i]), "%s", fake_on[--nfake_on]);
            return 0;
        }
    if (on && nfake_on < 64) snprintf(fake_on[nfake_on++], sizeof(fake_on[0]), "%s", path);
    return 0;
}

/* A drive test, compressing a drive, a list of the files and a recovery
 * sheet written over a file: refused on a drive that needs a check, with
 * nothing changed; done as before once it is checked. */
static void test_refused(void)
{
    int64_t drive;
    bd_catalog *cat = setup("rf", &drive);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, drive, 0, &bs, quiet, NULL), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    char test_dir[1300];
    snprintf(test_dir, sizeof(test_dir), "%s/rf/drive/BRODALF/%s-drive-test", base, bd_catalog_uuid(cat));

    /* The drive test: written while clean, then the drive needs a check. */
    bd_test_free_bytes = 3 * 1024 * 1024 + 4096;
    bd_test_drive_test_file_bytes = 1024 * 1024;
    bd_drive_test_stats st;
    REQUIRE_OK(bd_drive_test_write(cat, drive, &st, quiet, NULL), cat);
    int files = files_ending(test_dir, "");
    CHECK(files > 0);
    mark_dirty(at("rf/drive"));
    CHECK(bd_drive_test_write(cat, drive, &st, quiet, NULL) == BD_ERR_INVALID);
    CHECK(strstr(bd_catalog_error(cat), "the drive was not tested") != NULL);
    REQUIRE_OK(bd_drive_test_read(cat, drive, &st, quiet, NULL), cat);
    CHECK(st.passed && st.files_left == files && files_ending(test_dir, "") == files);
    int64_t removed = -1;
    CHECK(bd_drive_test_remove(cat, drive, &removed) == BD_ERR_INVALID);
    CHECK(strstr(bd_catalog_error(cat), "no test data was removed") != NULL);
    CHECK(files_ending(test_dir, "") == files);

    /* Compressing the drive. */
    bd_test_fs_compressed = fake_compressed;
    bd_test_fs_set_compressed = fake_set_compressed;
    bd_compress_stats cps;
    fake_calls = 0;
    CHECK(bd_media_set_compression(cat, drive, 1, &cps, quiet, NULL) == BD_ERR_INVALID);
    CHECK(strstr(bd_catalog_error(cat), "nothing was compressed") != NULL && fake_calls == 0);

    /* The list of files and the recovery sheet, over a file there. */
    mark_dirty(at("rf/out"));
    write_file(at("rf/out/list.csv"), "the user's own list");
    write_file(at("rf/out/sheet.html"), "the user's own page");
    int64_t rows = -1;
    CHECK(bd_export_csv(cat, at("rf/out/list.csv"), 1, &rows) == BD_ERR_IO);
    CHECK(strstr(bd_catalog_error(cat), "does not write over it") != NULL);
    CHECK(file_is(at("rf/out/list.csv"), "the user's own list"));
    CHECK(bd_write_recovery_sheet(cat, at("rf/out/sheet.html"), NULL) == BD_ERR_IO);
    CHECK(strstr(bd_catalog_error(cat), "does not write over it") != NULL);
    CHECK(file_is(at("rf/out/sheet.html"), "the user's own page"));
    CHECK(files_ending(at("rf/out"), BD_TMP_MARKER) == 0);
    /* Under a new name they are written. */
    REQUIRE_OK(bd_export_csv(cat, at("rf/out/list2.csv"), 1, &rows), cat);
    CHECK(rows == 1);
    REQUIRE_OK(bd_write_recovery_sheet(cat, at("rf/out/sheet2.html"), NULL), cat);
    CHECK(there(at("rf/out/sheet2.html")));

    /* Checked: all as before. */
    mark_clean();
    REQUIRE_OK(bd_media_set_compression(cat, drive, 1, &cps, quiet, NULL), cat);
    CHECK(fake_calls > 0);
    REQUIRE_OK(bd_drive_test_remove(cat, drive, &removed), cat);
    CHECK(removed == files && !there(test_dir));
    REQUIRE_OK(bd_export_csv(cat, at("rf/out/list.csv"), 1, &rows), cat);
    CHECK(!file_is(at("rf/out/list.csv"), "the user's own list"));
    bd_test_fs_compressed = NULL;
    bd_test_fs_set_compressed = NULL;
    bd_test_free_bytes = -1;
    bd_test_drive_test_file_bytes = 0;
    bd_catalog_close(cat);
}

/* ---- Files set aside, in a backup root ----------------------------------------- */

/* A catalog kept inside a folder it backs up: the files its saves set aside
 * (.kept1 and on) are its own, never backed up, as its other side files. */
static void test_kept_not_backed_up(void)
{
    write_file(at("kr/Src/a.txt"), "alpha");
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("kr/Src/c.brodalf"), &cat), NULL);
    write_file(at("kr/Src/c.brodalf.kept1"), "set aside");
    write_file(at("kr/Src/c.brodalf.kept12"), "set aside");
    write_file(at("kr/Src/c.brodalf.kept"), "the user's");
    write_file(at("kr/Src/c.brodalf.kept1b"), "the user's");
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("kr/Src"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='a.txt'") == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path LIKE 'c.brodalf.kept1%'") == 1); /* kept1b */
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path='c.brodalf.kept'") == 1);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE rel_path IN ('c.brodalf.kept1','c.brodalf.kept12')") == 0);
    bd_catalog_close(cat);
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    bd_test_volume_needs_check = fake_needs_check;
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-needscheck-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_leftovers();
    mark_clean();
    test_backup_keeps();
    mark_clean();
    test_catalog_saves();
    mark_clean();
    test_job_marker();
    mark_clean();
    test_refused();
    mark_clean();
    test_kept_not_backed_up();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all needs-check checks passed\n");
    return 0;
}
