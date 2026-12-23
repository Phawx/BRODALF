/* No view may say or let it seem that a file is backed up when no drive that
 * counts holds its contents now. Every kind of file there can be is made in
 * SQL: its contents now, and an older version, good or damaged on each sort
 * of drive (one that counts, one on the files' own disk, one marked lost, one
 * found on two disks, one that failed the drive test, one that is failing, an
 * extra place), plugged in or not; read, changed and not read, changed in the
 * cloud, never read or deleted; with or without another file of the same
 * contents. What is so is worked out here, apart from the engine, and held
 * against what the tree, the folder, the search and the files at risk say.
 *
 * With a folder as argument the database is made there and kept, for
 * tests/r2_g3_says.py to ask the command line about: a file whose contents a
 * drive that counts holds has "safe" in its name, any other "bare". */
#include "brodalf.h"
#include "disks.h"
#include "internal.h"
#include "test_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define REQUIRE_OK(expr, cat)                                                             \
    do {                                                                                  \
        bd_status _s = (expr);                                                            \
        if (_s != BD_OK) {                                                                \
            fprintf(stderr, "%s:%d: %s -> %s: %s\n", __FILE__, __LINE__, #expr,            \
                    bd_status_name(_s), (cat) ? bd_catalog_error(cat) : bd_open_error()); \
            exit(1);                                                                      \
        }                                                                                 \
    } while (0)

enum { COUNTS, OWN_DISK, LOST, CLONE, TEST_FAILED, FAILING, PLACE, SORTS };
#define DRIVES (2 * SORTS) /* each sort plugged in, then not */
static const char *const SORT[SORTS] = {"Good", "Own disk", "Lost", "Clone", "Fake", "Failing", "Cloud"};
enum { READ, UNREAD, CLOUD, NEVER, DELETED, SITUATIONS };

typedef struct {
    int now[2], now_ok[2];   /* its contents now: on these drives, or -1; good */
    int older, older_ok;     /* an older version: on this drive, or -1 */
    int situation, twin;
    int64_t id;
    char name[40];
} made;

static made *files;
static int n_files;
static char base[1024];

static char *at(const char *rel)
{
    static char buf[4][2048];
    static int i = 0;
    i = (i + 1) % 4;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

static void quiet(void *ctx, const char *msg)
{
    (void)ctx;
    (void)msg;
}

/* The folders and the drives "Own disk" are on one disk; any other drive is
 * a disk of its own. */
static int disks(const char *root, bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    const char *name = strrchr(root, '/');
    name = name ? name + 1 : root;
    snprintf(hw->model, sizeof(hw->model), "Disk");
    snprintf(hw->serial, sizeof(hw->serial), "%s", strstr(name, "Own") || strcmp(name, "Src") == 0 ? "PC-DISK" : name);
    if (strstr(name, "Failing")) snprintf(hw->health, sizeof(hw->health), "failing");
    hw->disk_bytes = 1000000000000;
    return 0;
}

static int sort_of(int drive) { return drive % SORTS; }
static int here(int drive) { return drive < SORTS; }

/* A drive that counts holds its contents now. */
static int safe(const made *f)
{
    if (f->situation != READ && f->situation != DELETED) return 0;
    for (int i = 0; i < 2; i++)
        if (f->now[i] >= 0 && f->now_ok[i] && sort_of(f->now[i]) == COUNTS) return 1;
    return 0;
}

static void bad(const made *f, const char *what, bd_node_state s)
{
    if (failures++ < 20)
        fprintf(stderr, "%s: %s (state \"%s\"): now on %d %s, %d %s; older on %d %s; situation %d, twin %d\n", f->name, what, bd_node_state_name(s),
                f->now[0], f->now_ok[0] ? "good" : "bad", f->now[1], f->now_ok[1] ? "good" : "bad", f->older, f->older_ok ? "good" : "bad",
                f->situation, f->twin);
}

/* What a state says, held against what is so. */
static void judge(const made *f, const char *view, bd_node_state s)
{
    int is_safe = safe(f), says = s == BD_STATE_AVAILABLE || s == BD_STATE_OFFLINE, now_here = 0, damaged_here = f->older >= 0 && !f->older_ok && here(f->older);
    char what[100];
    for (int i = 0; i < 2; i++) {
        if (f->now[i] < 0) continue;
        if (f->now_ok[i] && here(f->now[i]) && sort_of(f->now[i]) != PLACE) now_here = 1;
        if (!f->now_ok[i] && here(f->now[i])) damaged_here = 1;
    }
    if (f->situation == DELETED) {
        snprintf(what, sizeof(what), "%s: deleted, but not said", view);
        if (s != BD_STATE_DELETED) bad(f, what, s);
        return;
    }
    snprintf(what, sizeof(what), "%s says backed up", view);
    if (says && !is_safe) bad(f, what, s);
    snprintf(what, sizeof(what), "%s does not say backed up", view);
    if (is_safe && !says && !(s == BD_STATE_BAD && damaged_here && !now_here)) bad(f, what, s);
    snprintf(what, sizeof(what), "%s: a drive plugged in has it", view);
    if (is_safe && (s == BD_STATE_AVAILABLE) != now_here && s != BD_STATE_BAD) bad(f, what, s);
}

static bd_catalog *cat;
static int64_t src, drive[DRIVES], next_version = 1;

static void run(const char *sql)
{
    if (bd_exec(cat, sql) != 0) {
        fprintf(stderr, "%s\n-> %s\n", sql, sqlite3_errmsg(cat->db));
        exit(1);
    }
}

static int64_t add_version(int64_t node, int no, const char *hash)
{
    char sql[400];
    snprintf(sql, sizeof(sql), "INSERT INTO versions(id,node_id,version_no,hash,size,mtime_ns,first_seen_ms,current_seq,first_job) VALUES(%lld,%lld,%d,'%s',100,%d,%d,%lld,bd_job())",
             (long long)next_version, (long long)node, no, hash, no, no, (long long)next_version);
    run(sql);
    return next_version++;
}

static void add_copy(int64_t version, int d, int ok)
{
    char sql[400];
    snprintf(sql, sizeof(sql), "INSERT INTO copies(version_id,media_id,path_on_media,stored_size,stored_mtime_ns,written_ms,state,job)"
                               " VALUES(%lld,%lld,'Src/v%lld',100,1,1,'%s',bd_job())", (long long)version, (long long)drive[d], (long long)version, ok ? "ok" : "bad");
    run(sql);
}

static void add_file(const made *m)
{
    made *f = &files[n_files];
    char sql[700], hash[65], old[65];
    *f = *m;
    snprintf(f->name, sizeof(f->name), "%s%05d", safe(m) ? "safe" : "bare", n_files);
    snprintf(hash, sizeof(hash), "%016d%048d", 2 * n_files, 0);
    snprintf(old, sizeof(old), "%016d%048d", 2 * n_files + 1, 0);
    snprintf(sql, sizeof(sql), "INSERT INTO nodes(source_id,rel_path,name,is_dir,last_seen_ms,since) VALUES(%lld,'d%05d','d%05d',1,1,bd_job())", (long long)src, n_files, n_files);
    run(sql);
    int64_t dir = sqlite3_last_insert_rowid(cat->db);
    snprintf(sql, sizeof(sql), "INSERT INTO nodes(source_id,parent_id,rel_path,name,is_dir,size,mtime_ns,deleted,unread,cloud,last_seen_ms,since)"
                               " VALUES(%lld,%lld,'d%05d/%s','%s',0,%d,1,%d,%d,%d,1,bd_job())",
             (long long)src, (long long)dir, n_files, f->name, f->name, m->situation == NEVER ? 0 : 100, m->situation == DELETED,
             m->situation == UNREAD ? 2 : 0, m->situation == CLOUD ? 2 : 0);
    run(sql);
    f->id = sqlite3_last_insert_rowid(cat->db);
    if (m->situation != NEVER) {
        if (m->older >= 0) add_copy(add_version(f->id, 1, old), m->older, m->older_ok);
        int64_t v = add_version(f->id, 2, hash);
        for (int i = 0; i < 2; i++)
            if (m->now[i] >= 0) add_copy(v, m->now[i], m->now_ok[i]);
        snprintf(sql, sizeof(sql), "UPDATE nodes SET current_version_id=%lld WHERE id=%lld", (long long)v, (long long)f->id);
        run(sql);
        if (m->twin) {
            snprintf(sql, sizeof(sql), "INSERT INTO nodes(source_id,rel_path,name,is_dir,size,mtime_ns,last_seen_ms,since) VALUES(%lld,'t%05d','t%05d',0,100,1,1,bd_job())",
                     (long long)src, n_files, n_files);
            run(sql);
            int64_t t = sqlite3_last_insert_rowid(cat->db);
            v = add_version(t, 1, hash);
            add_copy(v, COUNTS, 1);
            snprintf(sql, sizeof(sql), "UPDATE nodes SET current_version_id=%lld WHERE id=%lld", (long long)v, (long long)t);
            run(sql);
        }
    }
    n_files++;
}

static void make(void)
{
    char name[40];
    bd_mkdirs(at("Src"));
    REQUIRE_OK(bd_catalog_create(at("says.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("Src"), &src), cat);
    REQUIRE_OK(bd_target_set(cat, &(bd_target){1, 1}), cat);
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, quiet, NULL), cat);
    for (int d = 0; d < DRIVES; d++) {
        snprintf(name, sizeof(name), "%s %s", SORT[sort_of(d)], here(d) ? "here" : "away");
        bd_mkdirs(at(name));
        if (sort_of(d) == PLACE) REQUIRE_OK(bd_place_add(cat, at(name), name, 0, 0, &drive[d]), cat);
        else REQUIRE_OK(bd_media_init(cat, at(name), name, 0, &drive[d]), cat);
    }
    /* Before there are copies: plugging a drive in looks for some. */
    char sql[200];
    for (int d = 0; d < DRIVES; d++) {
        if (!here(d)) bd_media_disconnect(cat, drive[d]);
        if (sort_of(d) == LOST) {
            REQUIRE_OK(bd_media_mark_lost(cat, drive[d], "lost"), cat);
            snprintf(name, sizeof(name), "%s here", SORT[LOST]);
            if (here(d) && bd_media_connect(cat, at(name), &drive[d], quiet, NULL) != BD_OK) fprintf(stderr, "%s\n", bd_catalog_error(cat));
        }
        if (sort_of(d) == CLONE) {
            snprintf(sql, sizeof(sql), "UPDATE media SET standing=standing|%d WHERE id=%lld", BD_STAND_TWICE, (long long)drive[d]);
            run(sql);
        }
        if (sort_of(d) == TEST_FAILED) {
            snprintf(sql, sizeof(sql), "UPDATE media SET standing=standing|%d WHERE id=%lld", BD_STAND_TEST_FAILED, (long long)drive[d]);
            run(sql);
        }
    }
    /* Every kind: its contents now on none, one or two drives. */
    static const int OLDER[][2] = {{-1, 0}, {COUNTS, 1}, {SORTS + COUNTS, 1}, {SORTS + LOST, 1}, {PLACE, 1}, {COUNTS, 0}};
    int now[1 + 2 * DRIVES + DRIVES * DRIVES][4], n = 0;
    now[n][0] = now[n][1] = -1, now[n][2] = now[n][3] = 0, n++;
    for (int a = 0; a < DRIVES; a++) {
        for (int ok = 0; ok < 2; ok++) now[n][0] = a, now[n][1] = -1, now[n][2] = ok, now[n][3] = 0, n++;
        for (int b = 0; b < DRIVES; b++)
            if (b != a) now[n][0] = a, now[n][1] = b, now[n][2] = 1, now[n][3] = b > a, n++; /* the second damaged, or good */
    }
    files = calloc((size_t)n * (sizeof(OLDER) / sizeof(OLDER[0])) * SITUATIONS * 2, sizeof(*files));
    run("BEGIN");
    bd_edit_begin(cat); /* files change only in a job */
    for (int i = 0; i < n; i++)
        for (size_t o = 0; o < sizeof(OLDER) / sizeof(OLDER[0]); o++)
            for (int s = 0; s < SITUATIONS; s++)
                for (int twin = 0; twin < 2; twin++) {
                    made m = {{now[i][0], now[i][1]}, {now[i][2], now[i][3]}, OLDER[o][0], OLDER[o][1], s, twin, 0, ""};
                    if (s == NEVER && (i || o || twin)) continue;
                    if (s != READ && twin) continue;
                    add_file(&m);
                }
    if (bd_commit(cat) != 0) run("COMMIT");
    bd_edit_end(cat);
    bd_catalog_mark_changed(cat);
}

typedef struct { const made *f; const char *view; int64_t backed_up; bd_node_state state; int seen; } look;

static int node_cb(void *ctx, const bd_node_info *n)
{
    look *l = ctx;
    l->seen++;
    l->state = n->state;
    l->backed_up = n->files_backed_up;
    if (n->is_dir) return 0;
    judge(l->f, "the tree", n->state);
    int s = l->f->situation;
    if (s != READ && s != DELETED && ((n->copies_on && *n->copies_on) || (n->copies_on_plugged && *n->copies_on_plugged)))
        bad(l->f, "the tree names a drive for contents no scan has read", n->state);
    return 0;
}

typedef struct { bd_node_state *file, *folder; } found;

/* The number in a name: f00012, d00012 and so on; -1 for another. */
static int number_of(const char *name, const char *before)
{
    size_t n = strlen(before);
    return strncmp(name, before, n) == 0 ? atoi(name + n) : -1;
}

static int search_cb(void *ctx, const bd_search_info *r)
{
    found *x = ctx;
    int i = r->is_dir ? number_of(r->name, "d") : number_of(r->name, "safe") >= 0 ? number_of(r->name, "safe") : number_of(r->name, "bare");
    if (i < 0 || i >= n_files) return 0;
    if (r->is_dir) x->folder[i] = r->state;
    else x->file[i] = r->state;
    return 0;
}

static int risk_cb(void *ctx, const bd_risk_info *r)
{
    int i = number_of(strrchr(r->rel_path, '/') ? strrchr(r->rel_path, '/') + 1 : r->rel_path, "bare");
    if (i < 0) i = number_of(strrchr(r->rel_path, '/') ? strrchr(r->rel_path, '/') + 1 : r->rel_path, "safe");
    if (i >= 0 && i < n_files) ((unsigned char *)ctx)[i] = 1;
    return 0;
}

int main(int argc, char **argv)
{
    char tmp[512], id[37];
    bd_test_hw_read = disks;
    if (argc > 1) {
        snprintf(base, sizeof(base), "%s", argv[1]);
    } else {
        bd_temp_dir(tmp, sizeof(tmp));
        bd_uuid_v4(id);
        snprintf(base, sizeof(base), "%s/r2-g3-says-%.8s", tmp, id);
    }
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    make();

    found x = {calloc((size_t)n_files, sizeof(bd_node_state)), calloc((size_t)n_files, sizeof(bd_node_state))};
    unsigned char *risk = calloc((size_t)n_files, 1);
    REQUIRE_OK(bd_search(cat, "0", 10 * n_files, search_cb, &x), cat);
    REQUIRE_OK(bd_list_at_risk(cat, 0, risk_cb, risk, NULL), cat);
    int64_t dirs = 0, states[BD_STATE_COUNT] = {0};
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT parent_id FROM nodes WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 1;
    bd_tree *tree;
    REQUIRE_OK(bd_tree_open(cat, src, &tree), cat);
    bd_tree_list top;
    REQUIRE_OK(bd_tree_children(tree, 0, &top), cat);
    for (int i = 0; i < n_files; i++) {
        const made *f = &files[i];
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, f->id);
        if (sqlite3_step(q) != SQLITE_ROW) return 1;
        int64_t dir = sqlite3_column_int64(q, 0);
        look l = {f, "", 0, 0, 0};
        bd_tree_list in;
        REQUIRE_OK(bd_tree_children(tree, dir, &in), cat);
        for (size_t k = 0; k < in.n; k++) node_cb(&l, &in.v[k]);
        bd_tree_list_free(&in);
        if (l.seen != 1) bad(f, "the tree does not show it", 0);
        states[l.state]++;
        if (x.file[i] != l.state) bad(f, "the search says something else than the tree", x.file[i]);
        if (f->twin && l.state != BD_STATE_SAME) {
            int own = 0; /* a copy of its own that a restore can read */
            for (int k = 0; k < 2; k++) own |= f->now[k] >= 0 && f->now_ok[k] && !(sort_of(f->now[k]) == LOST && !here(f->now[k]));
            if (!own) bad(f, "another file with the same contents is not said", l.state);
        }
        if (f->situation == DELETED) continue;
        if (risk[i] == safe(f)) bad(f, risk[i] ? "listed at risk" : "not listed at risk", l.state);
        /* Its folder, which holds nothing else. */
        for (size_t k = 0; k < top.n; k++) {
            if (top.v[k].node_id != dir) continue;
            const bd_node_info *d = &top.v[k];
            dirs++;
            if ((d->files_backed_up > 0) != safe(f)) bad(f, "its folder counts it wrong", d->state);
            if ((d->state == BD_STATE_AVAILABLE || d->state == BD_STATE_OFFLINE) != safe(f)) bad(f, "its folder says it wrong", d->state);
            if (x.folder[i] != d->state) bad(f, "the search says something else of its folder than the tree", x.folder[i]);
            break;
        }
    }
    sqlite3_finalize(q);
    bd_tree_list_free(&top);
    bd_tree_close(tree);
    for (int s = 0; s < BD_STATE_COUNT; s++) {
        const char *w = bd_node_state_name((bd_node_state)s);
        printf("%6lld files \"%s\"\n", (long long)states[s], w);
        if (strcmp(w, "?") == 0 || strstr(w, "backed up")) failures++, fprintf(stderr, "a state called \"%s\"\n", w);
        if (!states[s] && s != BD_STATE_PARTIAL) failures++, fprintf(stderr, "no file is in the state \"%s\": the test does not cover it\n", w);
    }
    printf("%d files, %lld folders\n", n_files, (long long)dirs);
    REQUIRE_OK(bd_catalog_save(cat), cat);
    bd_catalog_close(cat);
    if (argc < 2) remove_tree(base);
    free(files);
    free(x.file);
    free(x.folder);
    free(risk);
    if (failures) fprintf(stderr, "%d check(s) failed\n", failures);
    return failures != 0;
}
