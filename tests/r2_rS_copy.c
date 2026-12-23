/* A backup, a check and a restore read files ahead, write several at a time
 * and settle them in groups; none of that may show in what comes of them.
 * The same story is played one file at a time, and in groups of three sizes
 * on several threads, with everything odd in it: files changed, gone and
 * grown since the scan, temp files left on the drive, files of others in a
 * copy's place, damaged and missing copies, names that differ in letter case
 * alone, two drives at once, one of them encrypted, a restore into a folder
 * with files in the way. What the database, the drives and the folder
 * restored to hold, what was counted and what was said must be the same. */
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

static char base[1024]; /* the world being played */
static char uuid[40];   /* ... its database's ID */

static char *at(const char *rel)
{
    static char buf[8][4096];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

/* A file of size bytes that seed makes, its modified time too. */
static void put(const char *path, size_t size, unsigned seed)
{
    char *dir = bd_strdup(path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; bd_mkdirs(dir); }
    free(dir);
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    unsigned x = seed * 2654435761u + 1;
    for (size_t i = 0; i < size; i++) {
        x = x * 1103515245u + 12345u;
        fputc((int)(x >> 16) & 255, f);
    }
    bd_set_mtime(f, (1500000000LL + seed) * 1000000000LL);
    fclose(f);
}

/* ---- What came of it, as lines that are sorted and joined ---------------- */

typedef struct { char **v; size_t n, cap; } lines;

static void line(lines *l, const char *text)
{
    if (l->n == l->cap) l->v = realloc(l->v, (l->cap = l->cap ? l->cap * 2 : 256) * sizeof(char *));
    /* The world's own folder and the IDs in it are not the same. */
    char *t = bd_strdup(text), *p;
    size_t bl = strlen(base);
    while ((p = strstr(t, base)) != NULL) memmove(p, p + bl, strlen(p + bl) + 1);
    while (uuid[0] && (p = strstr(t, uuid)) != NULL) memmove(p, p + strlen(uuid), strlen(p + strlen(uuid)) + 1);
    l->v[l->n++] = t;
}

static void said(void *ctx, const char *msg)
{
    char buf[4096];
    snprintf(buf, sizeof(buf), "said: %s", msg);
    line(ctx, buf);
}

/* The same in a check, whose messages come in the order of the database,
 * however many copies are read at a time. */
static void said_in_turn(void *ctx, const char *msg)
{
    static const lines *of;
    static int n;
    char buf[4096];
    if (of != ctx) n = 0;
    of = ctx;
    snprintf(buf, sizeof(buf), "check said %d: %s", n++, msg);
    line(ctx, buf);
}

static int by_text(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void rows(lines *l, bd_catalog *cat, const char *tag, const char *sql)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) { printf("%s\n", sqlite3_errmsg(cat->db)); exit(1); }
    while (sqlite3_step(q) == SQLITE_ROW) {
        char buf[4096];
        size_t n = (size_t)snprintf(buf, sizeof(buf), "%s", tag);
        for (int i = 0; i < sqlite3_column_count(q) && n < sizeof(buf); i++)
            n += (size_t)snprintf(buf + n, sizeof(buf) - n, " | %s", sqlite3_column_text(q, i) ? (const char *)sqlite3_column_text(q, i) : "-");
        line(l, buf);
    }
    sqlite3_finalize(q);
}

typedef struct { lines *l; const char *root, *tag; int contents; } tree;

static int seen(void *ctx, const char *rel, const bd_stat_t *st)
{
    tree *t = ctx;
    const char *name = bd_rel_basename(rel);
    /* BRODALF's own files on a drive say when they were written. */
    if (!strncmp(name, "catalog-", 8) || !strncmp(name, "newest-", 7) || !strncmp(name, "checksums", 9) || !strcmp(name, "BRODALF.media")) return 0;
    char hash[BD_HASH_HEX_LEN + 1] = "", buf[4096];
    char *p = bd_path_join(t->root, rel);
    if (st->is_file && t->contents) bd_hash_file(p, NULL, hash, NULL);
    free(p);
    snprintf(buf, sizeof(buf), "%s: %s %s %lld %s", t->tag, rel, st->is_dir ? "folder" : "file",
             st->is_file ? (long long)st->size : 0LL, hash);
    line(t->l, buf);
    return 0;
}

static void holds(lines *l, const char *tag, const char *root, int contents)
{
    tree t = {l, root, tag, contents};
    bd_walk(root, seen, NULL, &t);
}

static void backed(lines *l, const char *tag, bd_status s, const bd_backup_stats *b)
{
    char buf[1024];
    snprintf(buf, sizeof(buf),
             "%s: %s considered %lld copied %lld bytes %lld there %lld failed %lld again %lld alongside %lld repaired %lld room %lld"
             " changed %lld in use %lld damaged %lld",
             tag, bd_status_name(s), (long long)b->files_considered, (long long)b->files_copied, (long long)b->bytes_copied,
             (long long)b->files_already_there, (long long)b->files_failed, (long long)b->files_rehashed,
             (long long)b->copies_alongside, (long long)b->copies_repaired, (long long)b->files_no_room,
             (long long)b->files_changed_copying, (long long)b->files_in_use, (long long)b->files_damaged);
    line(l, buf);
}

#define COPIES                                                                                                    \
    "SELECT m.label, s.name||'/'||n.rel_path, v.version_no, v.hash, c.path_on_media, c.stored_size, c.stored_mtime_ns," \
    " c.state, c.encrypted, c.last_full_check_ms IS NOT NULL FROM copies c JOIN media m ON m.id=c.media_id"        \
    " JOIN versions v ON v.id=c.version_id JOIN nodes n ON n.id=v.node_id JOIN sources s ON s.id=n.source_id"

static void name_of(char *out, size_t cap, int i)
{
    if (i % 97 == 5) snprintf(out, cap, "src/Root/d%02d/\xc3\xa4 file %d with a name", i / 40, i);
    else if (i % 97 == 6) snprintf(out, cap, "src/Root/d%02d/notes %d.brodalf-tmp", i / 40, i);
    else if (i % 97 == 7) snprintf(out, cap, "src/Root/d%02d/%0200d.txt", i / 40, i);
    else snprintf(out, cap, "src/Root/d%02d/sub/f%04d.txt", i / 40, i);
}

enum { FILES = 700 };

static void play(lines *l)
{
    char name[1024], path[1200];
    for (int i = 0; i < FILES; i++) {
        name_of(name, sizeof(name), i);
        put(at(name), (size_t)(i * 37 % 9000), (unsigned)i);
    }
    put(at("src/Root/big one.bin"), 1500000, 1);
    put(at("src/Root/d03/bigger.bin"), 9000001, 2);
    put(at("src/Root/case/Makefile"), 100, 3);
    put(at("src/Root/empty"), 0, 4);
#ifndef _WIN32
    put(at("src/Root/case/makefile"), 200, 5);
#endif
    bd_mkdirs(at("src/Root/nothing in it"));
    bd_mkdirs(at("Plain"));
    bd_mkdirs(at("Sealed"));
    bd_catalog *cat;
    int64_t root, plain, sealed;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    snprintf(uuid, sizeof(uuid), "%s", bd_catalog_uuid(cat));
    REQUIRE_OK(bd_catalog_set_passphrase(cat, "correct horse"), cat);
    REQUIRE_OK(bd_source_add(cat, at("src/Root"), &root), cat);
    bd_option_set(cat, "reserve_mb", 0);
    REQUIRE_OK(bd_media_init(cat, at("Plain"), "Plain", 0, &plain), cat);
    REQUIRE_OK(bd_media_init(cat, at("Sealed"), "Sealed", 1, &sealed), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, said, l), cat);

    /* Since the scan: contents changed, of the same size and not; gone. */
    for (int i = 11; i < FILES; i += 60) {
        name_of(name, sizeof(name), i);
        put(at(name), (size_t)(i * 37 % 9000) + (i % 2), 5000u + (unsigned)i);
        name_of(name, sizeof(name), i + 1);
        bd_remove(at(name));
        /* Changed with nothing to show it but the contents. */
        name_of(name, sizeof(name), i + 2);
        bd_stat_t st;
        bd_stat(at(name), &st);
        FILE *f = bd_fopen(at(name), "r+b");
        fputc('?', f);
        fputc('!', f);
        fclose(f);
        f = bd_fopen(at(name), "r+b"); /* exFAT gives a file written to the time it is closed */
        bd_set_mtime(f, st.mtime_ns);
        fclose(f);
    }
    /* On the drive: temp files a copy cut short left, a file of another's
     * in a copy's place, and a whole copy the database does not know. */
    char *top = bd_media_catalog_dir(cat, at("Plain"));
    for (int i = 20; i < FILES; i += 90) {
        name_of(name, sizeof(name), i);
        snprintf(path, sizeof(path), "%s/%s.brodalf-tmp", top, name + 4);
        put(path, 10, 1);
        name_of(name, sizeof(name), i + 1);
        snprintf(path, sizeof(path), "%s/%s", top, name + 4);
        put(path, 33, 9999);
        name_of(name, sizeof(name), i + 2);
        snprintf(path, sizeof(path), "%s/%s", top, name + 4);
        put(path, (size_t)((i + 2) * 37 % 9000), (unsigned)(i + 2));
    }
    bd_backup_stats bs[2];
    int64_t both[2] = {plain, sealed};
    bd_status s = bd_backup_many(cat, both, 2, 0, bs, said, l);
    backed(l, "both, Plain", s, &bs[0]);
    backed(l, "both, Sealed", s, &bs[1]);
    rows(l, cat, "copy 1", COPIES);
    holds(l, "Plain 1", at("Plain"), 1);
    holds(l, "Sealed 1", at("Sealed"), 0);

    /* The next one: new versions, a copy gone, one damaged. */
    for (int i = 30; i < FILES; i += 7) {
        name_of(name, sizeof(name), i);
        put(at(name), (size_t)(i * 31 % 7000), 9000u + (unsigned)i);
    }
    for (int i = 0; i < 40; i++) {
        snprintf(name, sizeof(name), "src/Root/new/n%02d.txt", i);
        put(at(name), 500, 700u + (unsigned)i);
    }
    name_of(name, sizeof(name), 31);
    snprintf(path, sizeof(path), "%s/%s", top, name + 4);
    CHECK(bd_remove(path) == 0);
    name_of(name, sizeof(name), 32);
    snprintf(path, sizeof(path), "%s/%s", top, name + 4);
    put(path, (size_t)(32 * 37 % 9000), 4321);
    name_of(name, sizeof(name), 33);
    snprintf(path, sizeof(path), "%s/%s", top, name + 4);
    put(path, 5, 4321);
    bd_check_stats cs;
    char buf[512];
    for (int k = 0; k < 2; k++) {
        s = bd_media_check(cat, both[k], &cs, said_in_turn, l);
        snprintf(buf, sizeof(buf), "check %d: %s copies %lld ok %lld missing %lld bad %lld skipped %lld read %lld", k, bd_status_name(s),
                 (long long)cs.copies, (long long)cs.ok, (long long)cs.missing, (long long)cs.bad, (long long)cs.skipped, (long long)cs.rehashed);
        line(l, buf);
    }
    rows(l, cat, "copy 2", COPIES);
    REQUIRE_OK(bd_scan(cat, &ss, said, l), cat);
    for (int k = 0; k < 2; k++) {
        s = bd_backup(cat, both[k], 0, &bs[0], said, l);
        backed(l, k ? "next, Sealed" : "next, Plain", s, &bs[0]);
    }
    rows(l, cat, "copy 3", COPIES);
    holds(l, "Plain 3", at("Plain"), 1);

    /* Back, into a folder where some of it is, some of it other files; then
     * the same again; then from the encrypted drive alone. */
    for (int i = 40; i < FILES; i += 50) {
        name_of(name, sizeof(name), i);
        snprintf(path, sizeof(path), "back/%s", name + 9);
        put(at(path), 12, (unsigned)i);
        name_of(name, sizeof(name), i + 1);
        bd_stat_t st;
        if (bd_stat(at(name), &st) == 0 && (i + 1 - 30) % 7) {
            snprintf(path, sizeof(path), "back/%s", name + 9);
            put(at(path), (size_t)((i + 1) * 37 % 9000), (unsigned)(i + 1));
        }
    }
    for (int k = 0; k < 4; k++) {
        bd_restore_opts o;
        memset(&o, 0, sizeof(o));
        o.keep_both = k == 1;
        if (k == 3) {
            CHECK(bd_rename_noreplace(at("Plain"), at("Plain away")) == 0);
            snprintf(buf, sizeof(buf), "DELETE FROM temp.connected WHERE media_id=%lld", (long long)plain);
            CHECK(bd_exec(cat, buf) == 0);
        }
        bd_restore_stats rs;
        s = bd_restore_ex(cat, root, "", at(k == 3 ? "back 2" : "back"), &o, &rs, said, l);
        snprintf(buf, sizeof(buf), "restore %d: %s restored %lld bytes %lld there %lld conflict %lld failed %lld beside %lld offline %lld none %lld", k,
                 bd_status_name(s), (long long)rs.files_restored, (long long)rs.bytes_restored, (long long)rs.files_already_there,
                 (long long)rs.files_conflict, (long long)rs.files_failed, (long long)rs.files_beside, (long long)rs.files_offline,
                 (long long)rs.files_no_copy);
        line(l, buf);
    }
    holds(l, "back", at("back"), 1);
    holds(l, "back 2", at("back 2"), 1);
    free(top);
    bd_catalog_close(cat);
}

static int no_disk_known(const char *root, bd_drive_hw *hw)
{
    (void)root;
    memset(hw, 0, sizeof(*hw));
    return -1;
}

int main(void)
{
    bd_test_hw_read = no_disk_known;
    char id[37], tmp[600], all[800];
    if (bd_temp_dir(tmp, sizeof(tmp)) != 0) return 1;
    bd_uuid_v4(id);
    snprintf(all, sizeof(all), "%s/brodalf-r2rS-%.8s", tmp, id);
    for (char *p = all; *p; p++)
        if (*p == '\\') *p = '/';
    static const int groups[4] = {256, 0, 40, 333};
    lines l[4];
    memset(l, 0, sizeof(l));
    for (int w = 0; w < 4; w++) {
        snprintf(base, sizeof(base), "%s/world%d", all, w);
        bd_mkdirs(base);
        bd_test_one_by_one = w == 0;
        bd_test_group_files = groups[w];
        play(&l[w]);
        qsort(l[w].v, l[w].n, sizeof(char *), by_text);
    }
    CHECK(l[0].n > 5000);
    for (int w = 1; w < 4; w++) {
        size_t i = 0, j = 0;
        int told = 0;
        while (i < l[0].n || j < l[w].n) {
            int c = i == l[0].n ? 1 : j == l[w].n ? -1 : strcmp(l[0].v[i], l[w].v[j]);
            if (!c) { i++; j++; continue; }
            failures++;
            if (told++ < 20) fprintf(stderr, "world %d %s: %s\n", w, c < 0 ? "lacks" : "has besides", c < 0 ? l[0].v[i] : l[w].v[j]);
            if (c < 0) i++;
            else j++;
        }
    }
    if (!failures) printf("ok: %zu lines the same in 4 worlds\n", l[0].n);
    return failures ? 1 : 0;
}
