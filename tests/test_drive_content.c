/* What a backup puts on a drive and what the catalog keeps beside it:
 * the default list of what to leave out reaching saved lists, empty
 * folders, files with holes and files Windows encrypts (EFS). */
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

static int exists(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0;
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

static int64_t count_rows(bd_catalog *cat, const char *sql)
{
    sqlite3_stmt *q;
    int64_t n = -1;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* Is line one of the list's lines? */
static int has_line(const char *list, const char *line)
{
    size_t n = strlen(line);
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len == n && memcmp(p, line, n) == 0) return 1;
        p = e ? e + 1 : NULL;
    }
    return 0;
}

/* The patterns (lines that are not notes) of the default list. */
static int count_patterns(const char *list)
{
    int n = 0;
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, '\n');
        if (*p != '#' && *p != '\n') n++;
        p = e ? e + 1 : NULL;
    }
    return n;
}

/* ---- The default list of what to leave out reaches saved lists ----------- */

/* The list a database saved before 0.15.0 (with the user's changes) and
 * no record of the defaults it was based on, as 0.15.0 and older left it. */
static void save_old_list(const char *db, const char *list, int keep_version)
{
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_open(db, &cat), NULL);
    CHECK(bd_setting_set(cat, "skip_list", list) == 0);
    if (!keep_version) CHECK(bd_exec(cat, "DELETE FROM settings WHERE key='skip_list_defaults'") == 0);
    bd_catalog_mark_changed(cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
}

static void test_skip_defaults_reach_saved_lists(void)
{
    const char *def = bd_skip_list_default();
    const char *win = strstr(def, "# Windows:");
    CHECK(win != NULL);
    if (!win) return;
    int new_in_0150 = count_patterns(win);
    CHECK(new_in_0150 > 10);

    /* 0.14.0's list as saved by a user who took out *.tmp and added one. */
    size_t n1 = (size_t)(win - def);
    char *old = malloc(n1 + 64);
    memcpy(old, def, n1);
    old[n1] = '\0';
    char *tmp = strstr(old, "*.tmp\n");
    memmove(tmp, tmp + 6, strlen(tmp + 6) + 1);
    strcat(old, "Mine/Scratch/\n");

    bd_mkdirs(at("skip/Docs/AppData/Local/Temp"));
    write_file(at("skip/Docs/AppData/Local/Temp/x.dat"), "a temporary file");
    write_file(at("skip/Docs/keep.txt"), "kept");
    write_file(at("skip/Docs/note.tmp"), "the user backs these up");
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("skip/db.brodalf"), &cat), NULL);
    int64_t src;
    REQUIRE_OK(bd_source_add(cat, at("skip/Docs"), &src), cat);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    save_old_list(at("skip/db.brodalf"), old, 0);

    /* Opened: the lines 0.15.0 added are there, *.tmp stays out and the
     * user's own line stays in; told once. */
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    char *list = bd_skip_list_get(cat);
    CHECK(has_line(list, "NTUSER.DAT*") && has_line(list, "*/AppData/Local/Temp/") && has_line(list, "*/AppData/*/cache2/"));
    CHECK(has_line(list, "# Windows: a user's settings, always in use, and the caches and"));
    CHECK(!has_line(list, "*.tmp") && has_line(list, "*.temp") && has_line(list, "Mine/Scratch/"));
    CHECK(count_patterns(list) == count_patterns(old) + new_in_0150);
    free(list);
    CHECK(bd_skip_list_new_defaults(cat) == new_in_0150); /* 0.15.0: 0, the list as it was */
    CHECK(bd_skip_list_new_defaults(cat) == 0);
    CHECK(bd_catalog_unsaved(cat)); /* the added lines are saved with the next save */
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE name='x.dat' AND deleted=0") == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE name='note.tmp' AND deleted=0") == 1);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);

    /* Opened again: nothing more to add or say. */
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    CHECK(bd_skip_list_new_defaults(cat) == 0);
    CHECK(!bd_catalog_unsaved(cat));
    /* A line of 0.15.0's the user takes out stays out. */
    list = bd_skip_list_get(cat);
    char *cut = strstr(list, "INetCache/\n");
    if (cut) memmove(cut, cut + 11, strlen(cut + 11) + 1);
    REQUIRE_OK(bd_skip_list_set(cat, list), cat);
    free(list);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    list = bd_skip_list_get(cat);
    CHECK(!has_line(list, "INetCache/") && has_line(list, "NTUSER.DAT*"));
    free(list);
    CHECK(bd_skip_list_new_defaults(cat) == 0);
    bd_catalog_close(cat);

    /* A list saved by 0.15.0 (it holds 0.15.0's lines, without a record
     * of the defaults) is taken as based on 0.15.0's: a line of 0.15.0's
     * the user took out there does not come back. */
    char *mid = bd_strdup(def);
    cut = strstr(mid, "INetCache/\n");
    memmove(cut, cut + 11, strlen(cut + 11) + 1);
    save_old_list(at("skip/db.brodalf"), mid, 0);
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    list = bd_skip_list_get(cat);
    CHECK(strcmp(list, mid) == 0);
    free(list);
    CHECK(bd_skip_list_new_defaults(cat) == 0);
    bd_catalog_close(cat);
    free(mid);

    /* A list emptied to leave nothing out (notes may stay) stays so. */
    save_old_list(at("skip/db.brodalf"), "# nothing left out\n", 0);
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    list = bd_skip_list_get(cat);
    CHECK(strcmp(list, "# nothing left out\n") == 0);
    free(list);
    CHECK(bd_skip_list_new_defaults(cat) == 0);
    bd_catalog_close(cat);

    /* A list saved from now on records the defaults it was based on; the
     * default list, when none was saved, is always the newest. */
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_skip_list_set(cat, "*.iso\n"), cat);
    char v[16] = "";
    CHECK(bd_setting_get(cat, "skip_list_defaults", v, sizeof(v)) && atoi(v) >= 2);
    REQUIRE_OK(bd_skip_list_set(cat, NULL), cat);
    CHECK(!bd_setting_get(cat, "skip_list_defaults", v, sizeof(v)) && !bd_setting_get(cat, "skip_list", v, sizeof(v)));
    list = bd_skip_list_get(cat);
    CHECK(strcmp(list, def) == 0);
    free(list);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    REQUIRE_OK(bd_catalog_open(at("skip/db.brodalf"), &cat), NULL);
    CHECK(bd_skip_list_new_defaults(cat) == 0);
    bd_catalog_close(cat);
    free(old);
}

/* ---- Empty folders ---------------------------------------------------------- */

static int is_dir_at(const char *path)
{
    bd_stat_t st;
    return bd_stat(path, &st) == 0 && st.is_dir;
}

/* The path of rel on a drive at root (in this test folder). */
static char *on(bd_catalog *cat, const char *root, const char *rel)
{
    static char buf[4][2048];
    static int i = 0;
    i = (i + 1) % 4;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s/BRODALF/%s/%s", base, root, bd_catalog_uuid(cat), rel);
    return buf[i];
}

static void test_empty_folders(void)
{
    write_file(at("ef/Docs/a.txt"), "a file");
    bd_mkdirs(at("ef/Docs/Empty"));
    bd_mkdirs(at("ef/Docs/Deep/Er/Est"));
    write_file(at("ef/Docs/OnlyTmp/x.tmp"), "left out by the default list");
    bd_mkdirs(at("ef/Docs/Blocked"));
    bd_mkdirs(at("ef/Docs/Gone"));
    bd_mkdirs(at("ef/A"));
    bd_mkdirs(at("ef/Hidden"));
    bd_mkdirs(at("ef/Sealed"));
    bd_mkdirs(at("ef/Place"));
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("ef/db.brodalf"), &cat), NULL);
    int64_t src, a, hidden, sealed, place;
    REQUIRE_OK(bd_source_add(cat, at("ef/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    /* A folder gone from the PC since a scan is not made. */
    CHECK(bd_rmdir_empty(at("ef/Docs/Gone")) == 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_media_init(cat, at("ef/A"), "A", 0, &a), cat);
    /* Something else where a folder would go is left alone. */
    write_file(on(cat, "ef/A", "Docs/Blocked"), "not BRODALF's");

    bd_backup_stats bs;
    log_count lc = {"cannot make the empty folder", 0};
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, count_log, &lc), cat);
    CHECK(bs.files_copied == 1 && bs.files_failed == 0);
    CHECK(is_dir_at(on(cat, "ef/A", "Docs/Empty"))); /* 0.15.0: not made */
    CHECK(is_dir_at(on(cat, "ef/A", "Docs/Deep/Er/Est")));
    CHECK(is_dir_at(on(cat, "ef/A", "Docs/OnlyTmp")) && !exists(on(cat, "ef/A", "Docs/OnlyTmp/x.tmp")));
    CHECK(!is_dir_at(on(cat, "ef/A", "Docs/Blocked")) && exists(on(cat, "ef/A", "Docs/Blocked")));
    CHECK(!exists(on(cat, "ef/A", "Docs/Gone")));
    CHECK(bs.folders_made == 3);
    CHECK(lc.n == 0); /* the one with a file in its place is left alone */

    /* Made once; a folder gone from the PC stays on the drive. */
    CHECK(bd_rmdir_empty(at("ef/Docs/Empty")) == 0);
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(bs.folders_made == 0);
    CHECK(is_dir_at(on(cat, "ef/A", "Docs/Empty")));

    /* A drive that hides names, and an extra place: none. An encrypted
     * drive keeps names as they are, so it gets them. */
    REQUIRE_OK(bd_catalog_set_passphrase(cat, "drive content passphrase"), cat);
    REQUIRE_OK(bd_media_init(cat, at("ef/Hidden"), "Hidden", BD_MEDIA_ENCRYPTED | BD_MEDIA_HIDE_NAMES, &hidden), cat);
    REQUIRE_OK(bd_media_init(cat, at("ef/Sealed"), "Sealed", BD_MEDIA_ENCRYPTED, &sealed), cat);
    REQUIRE_OK(bd_place_add(cat, at("ef/Place"), "Shared folder for starred files", 0, 0, &place), cat);
    REQUIRE_OK(bd_backup(cat, hidden, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.folders_made == 0);
    REQUIRE_OK(bd_backup(cat, sealed, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.folders_made == 3); /* Deep/Er/Est, OnlyTmp, Blocked */
    CHECK(is_dir_at(on(cat, "ef/Sealed", "Docs/Deep/Er/Est")) && is_dir_at(on(cat, "ef/Sealed", "Docs/OnlyTmp")));
    REQUIRE_OK(bd_backup(cat, place, 0, &bs, quiet, NULL), cat);
    CHECK(bs.folders_made == 0 && !exists(on(cat, "ef/Place", "Docs")));
    bd_catalog_close(cat);
}

/* ---- Files with holes --------------------------------------------------------- */

#define MIB (1024 * 1024)

/* A file of size bytes that is data only in a few places: what is never
 * written is a hole where the file system keeps them. */
static void write_holey(const char *path, int64_t size)
{
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    char block[100000];
    memset(block, 'A', sizeof(block));
    fwrite(block, 1, sizeof(block), f);
    bd_file_skip(f, 16 * MIB - (int64_t)sizeof(block));
    memset(block, 'B', sizeof(block));
    fwrite(block, 1, sizeof(block), f);
    /* Zeros to the end, the last one written. */
    bd_file_skip(f, size - 16 * MIB - (int64_t)sizeof(block) - 1);
    fputc(0, f);
    fclose(f);
}

static void hash_of(const char *path, char out[BD_HASH_HEX_LEN + 1])
{
    int64_t n = 0;
    if (bd_hash_file(path, NULL, out, &n) != 0) out[0] = '\0';
}

typedef struct { int64_t data; int efs; int found; const char *name; } node_find;

static int find_cb(void *ctx, const bd_node_info *n)
{
    node_find *f = ctx;
    if (strcmp(n->name, f->name) == 0) {
        f->found = 1;
        f->data = n->data_bytes;
        f->efs = n->efs;
    }
    return 0;
}

static node_find find_file(bd_catalog *cat, int64_t src, const char *name)
{
    node_find f = {0, 0, 0, name};
    bd_list_children(cat, src, 0, find_cb, &f);
    return f;
}

static void test_holes(void)
{
    bd_mkdirs(at("ho/Disk"));
    write_holey(at("ho/Disk/disk.img"), 32 * MIB);
    /* Zeros written as zeros: no holes, so the copy has none either. */
    char *zeros = calloc(1, 2 * MIB);
    FILE *f = bd_fopen(at("ho/Disk/zeros.bin"), "wb");
    fwrite(zeros, 1, 2 * MIB, f);
    fclose(f);
    free(zeros);
    int64_t src_data = bd_file_data_bytes(at("ho/Disk/disk.img"));
    if (src_data < 0 || src_data > 4 * MIB) {
        printf("this file system keeps no holes: the hole checks are skipped\n");
        return;
    }
    for (const char *d = "ABCDE"; *d; d++) {
        char rel[32];
        snprintf(rel, sizeof(rel), "ho/%c", *d);
        bd_mkdirs(at(rel));
    }
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("ho/db.brodalf"), &cat), NULL);
    int64_t src, a, b, c, d2, e;
    REQUIRE_OK(bd_source_add(cat, at("ho/Disk"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    /* The scan keeps how much of it is data. */
    node_find nf = find_file(cat, src, "disk.img");
    CHECK(nf.found && nf.data >= 200000 && nf.data <= 4 * MIB); /* 0.15.0: no such fact */
    CHECK(find_file(cat, src, "zeros.bin").data == -1);
    char want[BD_HASH_HEX_LEN + 1], got[BD_HASH_HEX_LEN + 1];
    hash_of(at("ho/Disk/disk.img"), want);

    /* Copied with its holes: the same contents, little room. */
    REQUIRE_OK(bd_media_init(cat, at("ho/A"), "A", 0, &a), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, a, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2 && bs.files_failed == 0);
    const char *copy = on(cat, "ho/A", "Disk/disk.img");
    bd_stat_t st;
    CHECK(bd_stat(copy, &st) == 0 && st.size == 32 * MIB);
    hash_of(copy, got);
    CHECK(strcmp(got, want) == 0);
    int64_t copy_data = bd_file_data_bytes(copy);
    CHECK(copy_data >= 0 && copy_data <= 4 * MIB); /* 0.15.0: 32 MiB */
    CHECK(bd_file_data_bytes(on(cat, "ho/A", "Disk/zeros.bin")) >= 2 * MIB - 65536);

    /* Whether it fits is weighed by the room it takes: 8 MiB free is room
     * enough for it on a drive that keeps holes. */
    REQUIRE_OK(bd_media_init(cat, at("ho/B"), "B", 0, &b), cat);
    bd_test_free_bytes = 8 * MIB;
    bd_backup_preview_info pv;
    REQUIRE_OK(bd_backup_preview(cat, b, 0, &pv), cat);
    CHECK(pv.bytes_short == 0); /* 0.15.0: about 26 MiB short */
    REQUIRE_OK(bd_backup(cat, b, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 2 && bs.files_no_room == 0 && bs.files_bigger_than_drives == 0); /* 0.15.0: did not fit */
    int64_t on_b = bd_file_data_bytes(on(cat, "ho/B", "Disk/disk.img"));
    CHECK(on_b >= 0 && on_b <= 4 * MIB);

    /* exFAT (and FAT32) keep no holes: there it takes its full size, so it
     * does not fit in 8 MiB. */
    REQUIRE_OK(bd_media_init(cat, at("ho/C"), "C", 0, &c), cat);
    bd_test_fs_name = "exFAT";
    REQUIRE_OK(bd_backup_preview(cat, c, 0, &pv), cat);
    CHECK(pv.bytes_short > 20 * MIB);
    REQUIRE_OK(bd_backup(cat, c, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 1 && bs.files_no_room == 1);
    CHECK(!exists(on(cat, "ho/C", "Disk/disk.img")));
    bd_test_fs_name = NULL;
    bd_test_free_bytes = -1;

    /* Read once, written to two drives at once: both keep the holes. */
    REQUIRE_OK(bd_media_init(cat, at("ho/D"), "D", 0, &d2), cat);
    REQUIRE_OK(bd_media_init(cat, at("ho/E"), "E", 0, &e), cat);
    int64_t both[2] = {d2, e};
    bd_backup_stats two[2];
    REQUIRE_OK(bd_backup_many(cat, both, 2, 0, two, quiet, NULL), cat);
    CHECK(two[0].files_copied == 2 && two[1].files_copied == 2);
    for (int k = 0; k < 2; k++) {
        const char *cp = on(cat, k ? "ho/E" : "ho/D", "Disk/disk.img");
        hash_of(cp, got);
        CHECK(strcmp(got, want) == 0);
        int64_t data = bd_file_data_bytes(cp);
        CHECK(data >= 0 && data <= 4 * MIB);
    }

    /* Restored from a copy with holes: every byte as it was. */
    bd_restore_stats rs;
    REQUIRE_OK(bd_restore(cat, src, "", at("ho/out"), &rs, quiet, NULL), cat);
    hash_of(at("ho/out/disk.img"), got);
    CHECK(rs.files_restored == 2 && strcmp(got, want) == 0);
    bd_catalog_close(cat);
}

/* ---- Files Windows encrypts (EFS) --------------------------------------------- */

static void test_efs(void)
{
    write_file(at("efs/Docs/secret.doc"), "encrypted by Windows");
    write_file(at("efs/Docs/plain.txt"), "not encrypted");
    write_file(at("efs/Docs/Locked/vault.doc"), "encrypted by Windows, in a folder BRODALF encrypts");
    bd_mkdirs(at("efs/Plain"));
    bd_mkdirs(at("efs/Sealed"));
    bd_test_efs = ".doc";
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("efs/db.brodalf"), &cat), NULL);
    int64_t src, plain, sealed;
    REQUIRE_OK(bd_source_add(cat, at("efs/Docs"), &src), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    /* The scan notes it, and says how many there are. */
    int64_t files = -1, not_sealed = -1;
    REQUIRE_OK(bd_efs_files(cat, 0, &files, &not_sealed), cat);
    CHECK(files == 2 && not_sealed == 2);
    node_find nf = find_file(cat, src, "secret.doc");
    CHECK(nf.found && nf.efs == 1);
    CHECK(find_file(cat, src, "plain.txt").efs == 0);
    REQUIRE_OK(bd_catalog_set_passphrase(cat, "drive content passphrase"), cat);
    REQUIRE_OK(bd_encrypt_path_set(cat, src, "Locked", 1), cat);
    REQUIRE_OK(bd_efs_files(cat, src, &files, &not_sealed), cat);
    CHECK(files == 2 && not_sealed == 1);

    /* A plain copy of one is counted; a sealed one is not. */
    REQUIRE_OK(bd_media_init(cat, at("efs/Plain"), "Plain", 0, &plain), cat);
    REQUIRE_OK(bd_media_init(cat, at("efs/Sealed"), "Sealed", BD_MEDIA_ENCRYPTED, &sealed), cat);
    bd_backup_stats bs;
    REQUIRE_OK(bd_backup(cat, plain, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 3 && bs.files_efs_plain == 1);
    REQUIRE_OK(bd_backup(cat, sealed, 0, &bs, quiet, NULL), cat);
    CHECK(bs.files_copied == 3 && bs.files_efs_plain == 0);

    /* Read by a Windows user it is not encrypted for: why it cannot be
     * read is said, by the scan and by the backup. */
    bd_test_efs_unreadable = 1;
    bd_sleep_ms(40);
    write_file(at("efs/Docs/secret.doc"), "encrypted by Windows, changed");
    write_file(at("efs/Docs/new.doc"), "a new one");
    log_count why = {"Windows encrypts it, so only the Windows user it is encrypted for can read it", 0};
    REQUIRE_OK(bd_scan(cat, &ss, count_log, &why), cat);
    CHECK(why.n == 2 && ss.errors == 2); /* 0.15.0: "cannot read" and nothing more */
    why.n = 0;
    int64_t other;
    bd_mkdirs(at("efs/Other"));
    REQUIRE_OK(bd_media_init(cat, at("efs/Other"), "Other", 0, &other), cat);
    REQUIRE_OK(bd_backup(cat, other, 0, &bs, count_log, &why), cat);
    /* secret.doc changed since the scan, so it is read again first;
     * vault.doc is read as it is copied. */
    CHECK(bs.files_failed == 2 && bs.files_copied == 1 && why.n == 2);
    bd_test_efs_unreadable = 0;

    /* No longer encrypted by Windows: no longer counted. */
    bd_test_efs = NULL;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    REQUIRE_OK(bd_efs_files(cat, 0, &files, &not_sealed), cat);
    CHECK(files == 0 && not_sealed == 0);
    CHECK(count_rows(cat, "SELECT COUNT(*) FROM nodes WHERE efs<>0 OR data_bytes IS NOT NULL") == 0);
    bd_catalog_close(cat);
}

int main(void)
{
    char tmp[512], id[37];
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-drive-content-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(base);
    printf("working in %s\n", base);

    test_skip_defaults_reach_saved_lists();
    test_empty_folders();
    test_holes();
    test_efs();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all drive content checks passed\n");
    return 0;
}
