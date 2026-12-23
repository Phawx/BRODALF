/* The history is exact: a random run of edits, deletions, renames, moves,
 * swaps and files put back, scanned and backed up now and then, some scans
 * stopped, some with the PC's clock wrong. What was in the folders is noted
 * at every scan; then a restore to each of them must give exactly that:
 * the same files under the names they had, with their contents and dates,
 * no other, and by name those whose contents no backup ever took.
 *
 * r2_h1_history [first seed] [seeds] [steps] */
#include "brodalf.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static uint32_t seed;
static int the_seed, the_step;
static char base[1024];

#define FAIL(...)                                                              \
    do {                                                                       \
        fprintf(stderr, "seed %d, step %d: ", the_seed, the_step);             \
        fprintf(stderr, __VA_ARGS__);                                          \
        fputc('\n', stderr);                                                   \
        failures++;                                                            \
    } while (0)

#define REQUIRE_OK(expr, cat)                                                  \
    do {                                                                       \
        bd_status _s = (expr);                                                 \
        if (_s != BD_OK) {                                                     \
            fprintf(stderr, "%s:%d: seed %d: %s -> %s: %s\n", __FILE__, __LINE__, the_seed, #expr, \
                    bd_status_name(_s), (cat) ? bd_catalog_error(cat) : bd_open_error()); \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

static int pick(int n)
{
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 8) % (uint32_t)n);
}

static char *at(const char *rel)
{
    static char buf[8][4096];
    static int i = 0;
    i = (i + 1) % 8;
    snprintf(buf[i], sizeof(buf[i]), "%s/%s", base, rel);
    return buf[i];
}

/* What a folder holds: each file by its path in it. */
typedef struct { char *path; int64_t mtime; char hash[BD_HASH_HEX_LEN + 1]; } one;
typedef struct { one *v; size_t n, cap; const char *top; } state;

static int state_entry(void *ctx, const char *rel, const bd_stat_t *st)
{
    state *s = ctx;
    if (st->is_dir) return 0;
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 64;
        s->v = realloc(s->v, s->cap * sizeof(*s->v));
        if (!s->v) exit(1);
    }
    one *o = &s->v[s->n++];
    o->path = bd_strdup(rel);
    o->mtime = st->mtime_ns;
    char full[4096];
    snprintf(full, sizeof(full), "%s/%s", s->top, rel);
    if (bd_hash_file(full, NULL, o->hash, NULL) != 0) { fprintf(stderr, "cannot read %s\n", full); exit(1); }
    return 0;
}

static int cmp_one(const void *a, const void *b) { return strcmp(((const one *)a)->path, ((const one *)b)->path); }

static void state_read(state *s, const char *top)
{
    memset(s, 0, sizeof(*s));
    s->top = top;
    bd_walk(top, state_entry, NULL, s);
    if (s->n) qsort(s->v, s->n, sizeof(*s->v), cmp_one);
    s->top = NULL;
}

static void state_free(state *s)
{
    for (size_t i = 0; i < s->n; i++) free(s->v[i].path);
    free(s->v);
    memset(s, 0, sizeof(*s));
}

static const one *state_find(const state *s, const char *path)
{
    one k;
    memset(&k, 0, sizeof(k));
    k.path = (char *)path;
    return s->n ? bsearch(&k, s->v, s->n, sizeof(*s->v), cmp_one) : NULL;
}

/* ---- the changes ---------------------------------------------------------- */

static char contents[4096][24]; /* all there ever were */
static int n_contents;

static const char *some_contents(void)
{
    int k = pick(100);
    if (n_contents && k < 25) return contents[pick(n_contents)];
    if (k < 30) return "";
    if (n_contents == 4096) return contents[pick(n_contents)];
    snprintf(contents[n_contents], sizeof(contents[0]), "%.*s%d", pick(3) * 3, "abcdefghi", 100000 + pick(800000));
    return contents[n_contents++];
}

static void put(const char *path, const char *text, int64_t mtime_ns)
{
    char *dir = bd_strdup(path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; bd_mkdirs(dir); }
    free(dir);
    FILE *f = bd_fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fputs(text, f);
    fflush(f);
    bd_set_mtime(f, mtime_ns);
    fclose(f);
}

static int64_t some_time(void) { return (int64_t)(1600000000 + pick(100000000)) * 1000000000; }

static char *some_name(void)
{
    static const char *const roots[] = {"Docs", "Pics"};
    static const char *const dirs[] = {"", "t/u/v/", "t/w/", "zz/", "s1/", "s1/s2/", "s3/", "k k/"};
    static const char *const names[] = {"a.txt", "b.txt", "c d.txt", "e", "x.v2.txt", "x.txt", "q (restored).txt", "%s.txt", "it's.txt", "f.jpg"};
    static char rel[8][128];
    static int i;
    i = (i + 1) % 8;
    snprintf(rel[i], sizeof(rel[i]), "src/%s/%s%s", roots[pick(2)], dirs[pick(8)], names[pick(10)]);
    return rel[i];
}

/* A place where nothing is, nor a file where a folder must go. */
static char *free_name(void)
{
    for (int t = 0; t < 50; t++) {
        char *n = some_name(), up[128];
        bd_stat_t st;
        if (bd_stat(at(n), &st) == 0) continue;
        int ok = 1;
        snprintf(up, sizeof(up), "%s", n);
        for (char *p; ok && (p = strrchr(up, '/')) != NULL;) {
            *p = '\0';
            ok = bd_stat(at(up), &st) != 0 || st.is_dir;
        }
        if (ok) return n;
    }
    return NULL;
}

static void up_made(const char *rel)
{
    char up[256];
    snprintf(up, sizeof(up), "%s", rel);
    *strrchr(up, '/') = '\0';
    bd_mkdirs(at(up));
}

static int remove_entry(void *ctx, const char *rel, const bd_stat_t *st)
{
    state *s = ctx;
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 64;
        s->v = realloc(s->v, s->cap * sizeof(*s->v));
        if (!s->v) exit(1);
    }
    s->v[s->n].path = bd_strdup(rel);
    s->v[s->n++].mtime = st->is_dir;
    return 0;
}

static void remove_all(const char *top)
{
    state s;
    memset(&s, 0, sizeof(s));
    bd_walk(top, remove_entry, NULL, &s);
    if (s.n) qsort(s.v, s.n, sizeof(*s.v), cmp_one);
    for (size_t i = s.n; i-- > 0;) {
        char p[4096];
        snprintf(p, sizeof(p), "%s/%s", top, s.v[i].path);
        if (s.v[i].mtime) bd_rmdir_empty(p);
        else bd_remove(p);
    }
    bd_rmdir_empty(top);
    state_free(&s);
}

static void change(const state *past, size_t n_past)
{
    state now;
    state_read(&now, at("src"));
    int k = pick(100);
    char *n = free_name();
    if (!now.n || k < 16) {
        if (n) put(at(n), some_contents(), some_time());
        state_free(&now);
        return;
    }
    char p[256];
    snprintf(p, sizeof(p), "src/%s", now.v[pick((int)now.n)].path);
    if (k < 38) {
        put(at(p), some_contents(), some_time());
    } else if (k < 46 && n_past) { /* back to what it held at some scan */
        const one *o = state_find(&past[pick((int)n_past)], p + 4);
        for (int i = 0; o && i < n_contents; i++) {
            char h[BD_HASH_HEX_LEN + 1];
            put(at("probe"), contents[i], 1000000000);
            if (bd_hash_file(at("probe"), NULL, h, NULL) == 0 && strcmp(h, o->hash) == 0) {
                put(at(p), contents[i], pick(2) ? o->mtime : some_time());
                break;
            }
        }
    } else if (k < 58) {
        bd_remove(at(p));
    } else if (k < 64 && n_past) { /* made again where it once was */
        const state *was = &past[pick((int)n_past)];
        if (was->n) {
            char q[256];
            snprintf(q, sizeof(q), "src/%s", was->v[pick((int)was->n)].path);
            bd_stat_t st;
            char up[256];
            snprintf(up, sizeof(up), "%s", q);
            int ok = bd_stat(at(q), &st) != 0;
            for (char *e; ok && (e = strrchr(up, '/')) != NULL;) {
                *e = '\0';
                ok = bd_stat(at(up), &st) != 0 || st.is_dir;
            }
            if (ok) put(at(q), some_contents(), some_time());
        }
    } else if (k < 76) {
        if (n) { up_made(n); bd_rename_noreplace(at(p), at(n)); }
    } else if (k < 80) { /* two change names */
        char q[256];
        snprintf(q, sizeof(q), "src/%s", now.v[pick((int)now.n)].path);
        if (strcmp(p, q) != 0) {
            bd_rename_noreplace(at(p), at("swap"));
            bd_rename_noreplace(at(q), at(p));
            bd_rename_noreplace(at("swap"), at(q));
        }
    } else if (k < 86) { /* a folder gets another name */
        char d[256], e[260];
        snprintf(d, sizeof(d), "%s", p);
        *strrchr(d, '/') = '\0';
        if (strchr(d + 4, '/')) {
            snprintf(e, sizeof(e), "%s%c", d, "xy"[pick(2)]);
            bd_stat_t st;
            if (bd_stat(at(e), &st) != 0) bd_rename_noreplace(at(d), at(e));
        }
    } else if (k < 91) { /* its date alone */
        FILE *f = bd_fopen(at(p), "rb+");
        if (f) { bd_set_mtime(f, some_time()); fclose(f); }
    } else if (k < 95) { /* a copy of it */
        const one *o = state_find(&now, p + 4);
        for (int i = 0; n && o && i < n_contents; i++) {
            char h[BD_HASH_HEX_LEN + 1];
            put(at("probe"), contents[i], 1000000000);
            if (bd_hash_file(at("probe"), NULL, h, NULL) == 0 && strcmp(h, o->hash) == 0) {
                put(at(n), contents[i], o->mtime);
                break;
            }
        }
    } else if (k < 97) { /* a folder of the file's name takes its place */
        char q[280];
        bd_remove(at(p));
        snprintf(q, sizeof(q), "%s/in.txt", p);
        put(at(q), some_contents(), some_time());
    } else {
        char d[256];
        snprintf(d, sizeof(d), "%s", p);
        *strrchr(d, '/') = '\0';
        if (strchr(d + 4, '/')) remove_all(at(d));
    }
    state_free(&now);
}

/* ---- a run ---------------------------------------------------------------- */

#define STEPS 200
static state states[STEPS];
static struct { int64_t from_ms, next_ms; int clock_wrong, near_wrong; } scans[STEPS]; /* its time, and that of the next job */
static size_t n_states;
static char (*held)[BD_HASH_HEX_LEN + 1]; /* contents a backup took */
static size_t n_held, cap_held;
static char said[1 << 20];

static void keep(void *ctx, const char *msg)
{
    (void)ctx;
    size_t n = strlen(said);
    if (n + strlen(msg) + 2 < sizeof(said)) snprintf(said + n, sizeof(said) - n, "%s\n", msg);
}

static int compared; /* restores held against what was there */

static int is_held(const char *hash)
{
    for (size_t i = 0; i < n_held; i++)
        if (strcmp(held[i], hash) == 0) return 1;
    return 0;
}

typedef struct { const state *s; int n, wrong; } named;

static int no_copy_cb(void *ctx, const char *path)
{
    named *m = ctx;
    const one *o = state_find(m->s, path);
    m->n++;
    if (!o || is_held(o->hash)) {
        fprintf(stderr, "  %s named as without a copy, and it %s\n", path, o ? "has one" : "was not there");
        m->wrong++;
    }
    return 0;
}

static void compare(bd_catalog *cat, size_t i)
{
    const state *want = &states[i];
    int64_t when = scans[i].next_ms;
    bd_restore_opts ro;
    bd_restore_stats rs;
    bd_restore_counts pc;
    memset(&ro, 0, sizeof(ro));
    ro.before_ms = when;
    said[0] = '\0';
    the_step = (int)i;
    bd_then t;
    REQUIRE_OK(bd_then_get(cat, when, 0, &t), cat);
    if (t.unsure) { /* it may be the scan before or after, and that is said */
        /* At either end there are few scans to tell the right clock by. */
        if (!scans[i].near_wrong && i >= 4 && i + 4 < n_states) FAIL("not sure of the scan, though the clock was right around it");
        return;
    }
    compared++;
    REQUIRE_OK(bd_restore_plan_counts(cat, 0, "", at("out"), &ro, NULL, NULL, &pc), cat);
    REQUIRE_OK(bd_restore_ex(cat, 0, "", at("out"), &ro, &rs, keep, NULL), cat);
    state got;
    state_read(&got, at("out"));
    int64_t missing = 0, older = 0;
    for (size_t k = 0; k < want->n; k++) {
        const one *w = &want->v[k], *g = state_find(&got, w->path);
        if (!is_held(w->hash)) {
            /* Named, given back as an older version or not at all. */
            if (!strstr(said, w->path)) FAIL("%s was never backed up as it was, and nothing says so", w->path);
            if (g) older++;
            else missing++;
        } else if (!g) {
            FAIL("%s is missing", w->path);
        } else if (strcmp(g->hash, w->hash) != 0) {
            FAIL("%s has other contents", w->path);
        } else if (g->mtime / 1000000000 != w->mtime / 1000000000) {
            FAIL("%s has the date %lld, not %lld", w->path, (long long)(g->mtime / 1000000000), (long long)(w->mtime / 1000000000));
        }
    }
    for (size_t k = 0; k < got.n; k++)
        if (!state_find(want, got.v[k].path)) FAIL("%s was not there then", got.v[k].path);
    if (rs.files_no_copy != missing || rs.files_older_version != older || rs.files_offline || rs.files_failed)
        FAIL("%lld without a copy, %lld older, %lld offline, %lld failed; not %lld, %lld, 0, 0", (long long)rs.files_no_copy,
             (long long)rs.files_older_version, (long long)rs.files_offline, (long long)rs.files_failed, (long long)missing, (long long)older);
    if (pc.files != (int64_t)want->n || pc.files_no_copy != rs.files_no_copy || pc.files_older != rs.files_older_version)
        FAIL("the plan says %lld files, %lld without a copy, %lld older; the restore %lld, %lld, %lld", (long long)pc.files,
             (long long)pc.files_no_copy, (long long)pc.files_older, (long long)want->n, (long long)rs.files_no_copy,
             (long long)rs.files_older_version);
    named m = {want, 0, 0};
    REQUIRE_OK(bd_list_restore_no_copy(cat, 0, "", &ro, no_copy_cb, &m), cat);
    if (m.wrong || m.n != missing) FAIL("%d named as without a copy, not %lld", m.n, (long long)missing);
    state_free(&got);
    remove_all(at("out"));
}

static void stop_after(void *ctx, const bd_progress *p)
{
    (void)p;
    bd_catalog_cancel(ctx);
}

static void run(int s, int steps)
{
    char tmp[512], id[37];
    the_seed = s;
    seed = (uint32_t)s * 7919u + 1;
    n_states = n_held = 0;
    n_contents = 0;
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-history-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(at("src/Docs"));
    bd_mkdirs(at("src/Pics"));
    bd_mkdirs(at("red"));
    bd_mkdirs(at("blue"));
    int64_t right = -200 * 86400000LL, a, b, drive[2];
    bd_test_clock_ms = right;
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("src/Docs"), &a), cat);
    REQUIRE_OK(bd_source_add(cat, at("src/Pics"), &b), cat);
    REQUIRE_OK(bd_media_init(cat, at("red"), "Red", 0, &drive[0]), cat);
    REQUIRE_OK(bd_media_init(cat, at("blue"), "Blue", 0, &drive[1]), cat);
    for (int i = 0; i < 25; i++) {
        char *n = free_name();
        if (n) put(at(n), some_contents(), some_time());
    }
    int wrong_before = 0;
    for (int step = 0; step < steps && n_states < STEPS; step++) {
        the_step = (int)n_states;
        for (int i = pick(8); i > 0; i--) change(states, n_states);
        right += (int64_t)(1 + pick(60)) * 3600000;
        /* The clock a year ahead, or as after an empty battery. */
        int wrong = pick(14) == 0 ? 1 : pick(20) == 0 ? 2 : 0;
        bd_test_clock_ms = wrong == 1 ? right + 365 * 86400000LL : wrong == 2 ? right - 3000 * 86400000LL : right;
        bd_scan_stats ss;
        if (pick(10) == 0) { /* stopped: the next one goes on */
            bd_catalog_set_progress(cat, stop_after, cat);
            bd_scan(cat, &ss, keep, NULL);
            bd_catalog_set_progress(cat, NULL, NULL);
            right += 1000;
            bd_test_clock_ms += 1000;
        }
        REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
        if (ss.roots_missing) { /* held back, as nearly every file went */
            bd_source_accept_gone(cat, a);
            bd_source_accept_gone(cat, b);
            REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
        }
        state_read(&states[n_states], at("src"));
        scans[n_states].clock_wrong = wrong;
        scans[n_states].near_wrong = wrong || wrong_before;
        if (wrong && n_states) scans[n_states - 1].near_wrong = 1;
        wrong_before = wrong;
        const state *st = &states[n_states++];
        if (pick(2)) {
            bd_backup_stats bs;
            right += 60000;
            bd_test_clock_ms += 60000;
            REQUIRE_OK(bd_backup(cat, drive[pick(2)], 0, &bs, keep, NULL), cat);
            for (size_t i = 0; i < st->n; i++) {
                if (is_held(st->v[i].hash)) continue;
                if (n_held == cap_held) {
                    cap_held = cap_held ? cap_held * 2 : 256;
                    held = realloc(held, cap_held * sizeof(*held));
                    if (!held) exit(1);
                }
                memcpy(held[n_held++], st->v[i].hash, sizeof(*held));
            }
        }
        if (pick(12) == 0) { /* closed and opened again */
            REQUIRE_OK(bd_catalog_save(cat), cat);
            bd_catalog_close(cat);
            REQUIRE_OK(bd_catalog_open(at("c.brodalf"), &cat), NULL);
            REQUIRE_OK(bd_media_connect(cat, at("red"), &drive[0], keep, NULL), cat);
            REQUIRE_OK(bd_media_connect(cat, at("blue"), &drive[1], keep, NULL), cat);
        }
        scans[n_states - 1].next_ms = bd_now_ms() + 30 * 60000;
    }
    bd_test_clock_ms = right + 3600000;
    char differs[512];
    if (bd_audit(cat, differs, sizeof(differs))) FAIL("%s", differs);
    int before = failures;
    for (size_t i = 0; i < n_states; i++)
        if (!scans[i].clock_wrong) compare(cat, i);
    if (failures > before) {
        sqlite3_stmt *q;
        for (size_t i = 0; i < n_states; i++) fprintf(stderr, "restore to scan %d: before %lld%s\n", (int)i, (long long)scans[i].next_ms, scans[i].clock_wrong ? ", clock wrong" : "");
        if (sqlite3_prepare_v2(cat->db, "SELECT id, kind, started_ms, changed FROM jobs WHERE kind<>'restore'", -1, &q, NULL) == SQLITE_OK) {
            while (sqlite3_step(q) == SQLITE_ROW)
                fprintf(stderr, "job %d %s %lld%s\n", sqlite3_column_int(q, 0), sqlite3_column_text(q, 1), (long long)sqlite3_column_int64(q, 2),
                        sqlite3_column_int(q, 3) ? " changed" : "");
            sqlite3_finalize(q);
        }
    }
    bd_catalog_close(cat);
    for (size_t i = 0; i < n_states; i++) state_free(&states[i]);
    bd_test_clock_ms = 0;
    if (!failures) remove_all(base);
    else fprintf(stderr, "seed %d: its files are in %s\n", s, base);
}

int main(int argc, char **argv)
{
    int first = argc > 1 ? atoi(argv[1]) : 1, n = argc > 2 ? atoi(argv[2]) : 6, steps = argc > 3 ? atoi(argv[3]) : 25;
    for (int s = first; s < first + n && failures < 40; s++) run(s, steps);
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("ok: %d runs of %d steps, %d restores compared\n", n, steps, compared);
    return 0;
}
