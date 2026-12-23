/* A new PC: the files come back as an older backup had them, the database
 * as it was last. What the scan then finds older or missing is not taken as
 * changed or deleted, no backup takes it for new, and bd_catch_up brings
 * every file to its last version, but none the person worked on since.
 * Random runs of the model in r2_h1_history.c.
 *
 * r2_h1_behind [first seed] [seeds] */
#define main history_main
#include "r2_h1_history.c"
#undef main

static int64_t n_older, n_missing, n_asked;

static int has_contents(const state *s, const char *hash)
{
    for (size_t i = 0; i < s->n; i++)
        if (strcmp(s->v[i].hash, hash) == 0) return 1;
    return 0;
}

/* What the last job changed. */
static void say_changed(bd_catalog *cat)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.source_id||':'||n.rel_path, n.deleted, n.unread, v.version_no, v.first_job, n.since, p.from_job, p.state, pv.version_no,"
                                    " p.rel_path FROM nodes n LEFT JOIN versions v ON v.id=n.current_version_id LEFT JOIN past p ON p.node_id=n.id AND p.to_job=n.since"
                                    " LEFT JOIN versions pv ON pv.id=p.version_id WHERE n.is_dir=0 AND n.since=(SELECT MAX(since) FROM nodes)", -1, &q, NULL) != SQLITE_OK) return;
    while (sqlite3_step(q) == SQLITE_ROW) {
        for (int i = 0; i < sqlite3_column_count(q); i++)
            fprintf(stderr, "%s %s", i ? "," : "   ", sqlite3_column_text(q, i) ? (const char *)sqlite3_column_text(q, i) : "-");
        fputc('\n', stderr);
    }
    sqlite3_finalize(q);
}

/* A file as the last backup, the older drive, the person and it all left it. */
static void say_file(bd_catalog *cat, const char *path, const state *a, const state *b, const state *c, const state *d)
{
    const state *s[4] = {a, b, c, d};
    const one *want = state_find(a, path);
    for (int i = 0; i < 4; i++) {
        const one *o = state_find(s[i], path);
        fprintf(stderr, "    %s: %.8s\n", path, o ? o->hash : "-");
        for (size_t k = 0; k < s[i]->n; k++)
            if (want && strcmp(s[i]->v[k].hash, want->hash) == 0) fprintf(stderr, "       the same in %s\n", s[i]->v[k].path);
    }
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT n.id, n.source_id||':'||n.rel_path, n.deleted, n.unread, n.since, p.from_job, p.to_job, p.state, p.source_id||':'||p.rel_path,"
                                    " (SELECT substr(hash,1,8) FROM versions WHERE id=COALESCE(p.version_id, n.current_version_id)) FROM nodes n LEFT JOIN past p ON p.node_id=n.id"
                                    " WHERE n.is_dir=0 AND (n.rel_path=?1 OR p.rel_path=?1 OR n.current_version_id IN (SELECT id FROM versions WHERE hash=?2)) ORDER BY n.id, p.from_job", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_text(q, 1, strchr(path, '/') + 1, -1, SQLITE_STATIC);
    sqlite3_bind_text(q, 2, want ? want->hash : "", -1, SQLITE_STATIC);
    while (sqlite3_step(q) == SQLITE_ROW) {
        for (int i = 0; i < sqlite3_column_count(q); i++)
            fprintf(stderr, "%s %s", i ? "," : "   ", sqlite3_column_text(q, i) ? (const char *)sqlite3_column_text(q, i) : "-");
        fputc('\n', stderr);
    }
    sqlite3_finalize(q);
}

/* A file is where a folder above path must go. */
static int under_file(const state *s, const char *path)
{
    char part[4096];
    for (const char *p = strchr(path, '/'); p; p = strchr(p + 1, '/')) {
        snprintf(part, sizeof(part), "%.*s", (int)(p - path), path);
        if (state_find(s, part)) return 1;
    }
    return 0;
}

static int is_folder(const state *s, const char *path)
{
    size_t len = strlen(path);
    for (size_t i = 0; i < s->n; i++)
        if (strncmp(s->v[i].path, path, len) == 0 && s->v[i].path[len] == '/') return 1;
    return 0;
}

static void steps_of(bd_catalog *cat, int n, int64_t *right, const int64_t *drives, int n_drives)
{
    for (int step = 0; step < n; step++) {
        for (int i = 2 + pick(8); i > 0; i--) change(states, n_states);
        *right += 3600000;
        bd_test_clock_ms = *right;
        bd_scan_stats ss;
        bd_backup_stats bs[2];
        REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
        if (ss.roots_missing) {
            sqlite3_stmt *q;
            if (sqlite3_prepare_v2(cat->db, "SELECT id FROM sources", -1, &q, NULL) != SQLITE_OK) exit(1);
            while (sqlite3_step(q) == SQLITE_ROW) bd_source_accept_gone(cat, sqlite3_column_int64(q, 0));
            sqlite3_finalize(q);
            REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
        }
        bd_mass_change_accept(cat);
        REQUIRE_OK(bd_backup_many(cat, drives, n_drives, 0, bs, keep, NULL), cat);
        state_read(&states[n_states++], at("src"));
    }
}

static void new_pc(int s)
{
    char tmp[1024], id[64];
    the_seed = s;
    the_step = 0;
    seed = (uint32_t)s * 7919u + 17u;
    n_states = 0;
    n_contents = 0;
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-behind-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(at("src/Docs"));
    bd_mkdirs(at("src/Pics"));
    bd_mkdirs(at("red"));
    bd_mkdirs(at("blue"));
    int64_t right = -100 * 86400000LL, a, b, drive[2];
    bd_test_clock_ms = right;
    bd_catalog *cat;
    REQUIRE_OK(bd_catalog_create(at("c.brodalf"), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("src/Docs"), &a), cat);
    REQUIRE_OK(bd_source_add(cat, at("src/Pics"), &b), cat);
    REQUIRE_OK(bd_media_init(cat, at("red"), "Red", 0, &drive[0]), cat);
    REQUIRE_OK(bd_media_init(cat, at("blue"), "Blue", 0, &drive[1]), cat);
    for (int i = 0; i < 30; i++) {
        char *n = free_name();
        if (n) put(at(n), some_contents(), some_time());
    }
    steps_of(cat, 3, &right, drive, 2);
    int64_t then = bd_now_ms() + 30 * 60000;
    steps_of(cat, 1 + pick(4), &right, drive + 1, 1);
    const state *last = &states[n_states - 1];

    /* The PC is gone; the older drive's files are put back. */
    remove_all(at("src"));
    bd_mkdirs(at("src/Docs"));
    bd_mkdirs(at("src/Pics"));
    bd_restore_opts ro;
    bd_restore_stats rs;
    memset(&ro, 0, sizeof(ro));
    ro.before_ms = then;
    REQUIRE_OK(bd_restore_ex(cat, 0, "", at("src"), &ro, &rs, keep, NULL), cat);
    REQUIRE_OK(bd_behind_begin(cat), cat);
    state back, now;
    state_read(&back, at("src"));
    /* Work on some of them, before BRODALF looks. */
    for (int i = pick(4); i > 0 && back.n; i--) {
        char text[64];
        snprintf(text, sizeof(text), "work on the new PC %d %d", s, i);
        put(at(pick(3) ? bd_sprintf("src/%s", back.v[pick((int)back.n)].path) : free_name()), text, some_time());
    }
    state work;
    state_read(&work, at("src"));

    the_step = 1;
    bd_test_clock_ms = right + 3600000;
    bd_scan_stats ss;
    REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
    if (ss.roots_missing) { /* too little of it is there to be sure: the user is asked, and says that they are gone */
        bd_source_accept_gone(cat, a);
        bd_source_accept_gone(cat, b);
        REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
        if (ss.files_missing_here && !ss.files_deleted) FAIL("files said to be gone are waited for");
        n_asked++;
        bd_catalog_close(cat);
        for (size_t i = 0; i < n_states; i++) state_free(&states[i]);
        state_free(&back);
        state_free(&work);
        bd_test_clock_ms = 0;
        remove_all(base);
        return;
    }
    if (ss.files_deleted) FAIL("%lld files are taken as deleted", (long long)ss.files_deleted);
    int64_t own = 0;
    for (size_t i = 0; i < work.n; i++) {
        const one *w = state_find(&back, work.v[i].path);
        own += !w || strcmp(w->hash, work.v[i].hash) != 0;
    }
    if (ss.files_changed > own || ss.files_deleted) say_changed(cat);
    if (ss.files_changed > own) FAIL("%lld files are taken as changed, %lld were", (long long)ss.files_changed, (long long)own);
    n_older += ss.files_older_here;
    n_missing += ss.files_missing_here;
    bd_behind was, bh;
    REQUIRE_OK(bd_behind_get(cat, 0, &was), cat);
    if (was.older != ss.files_older_here || was.missing != ss.files_missing_here) FAIL("the scan counts others than the list");
    bd_safety sf;
    REQUIRE_OK(bd_safety_get(cat, 0, &sf), cat);
    if (was.older + was.missing > 0 && !sf.problem) FAIL("called safe");
    if (pick(2)) { /* scanned again, backed up: the same */
        bd_backup_stats bs;
        REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
        bd_mass_change_accept(cat);
        REQUIRE_OK(bd_backup(cat, drive[0], 0, &bs, keep, NULL), cat);
        if (bs.files_failed) FAIL("%lld files failed in a backup", (long long)bs.files_failed);
        REQUIRE_OK(bd_behind_get(cat, 0, &bh), cat);
        if (bh.older != was.older || bh.missing != was.missing)
            FAIL("then %lld older and %lld missing, not %lld and %lld", (long long)bh.older, (long long)bh.missing, (long long)was.older, (long long)was.missing);
    }
    char differs[512];
    if (bd_audit(cat, differs, sizeof(differs))) FAIL("%s", differs);

    the_step = 2;
    bd_catch_up_stats cs;
    REQUIRE_OK(bd_catch_up(cat, 0, &cs, keep, NULL), cat);
    /* A folder where the file goes now is left as it is, and so is a file
     * renamed since, which has its earlier name where the folder goes. */
    int64_t blocked = 0;
    state_read(&now, at("src"));
    for (size_t i = 0; i < last->n; i++) blocked += is_folder(&work, last->v[i].path) || under_file(&now, last->v[i].path);
    state_free(&now);
    if (cs.files_done + cs.files_failed != was.older + was.missing || cs.files_failed > blocked || cs.files_offline || cs.files_kept)
        FAIL("%lld of %lld brought up to date, %lld failed, %lld offline, %lld kept", (long long)cs.files_done, (long long)(was.older + was.missing),
             (long long)cs.files_failed, (long long)cs.files_offline, (long long)cs.files_kept);
    REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
    /* A file the older drive gave back where a folder is now goes. */
    int64_t was_file = 0;
    for (size_t i = 0; i < work.n; i++) was_file += is_folder(last, work.v[i].path);
    if (ss.files_deleted > was_file || ss.files_changed || ss.files_older_here || ss.files_missing_here != cs.files_failed)
        FAIL("after it: %lld deleted, %lld changed, %lld older, %lld missing", (long long)ss.files_deleted, (long long)ss.files_changed,
             (long long)ss.files_older_here, (long long)ss.files_missing_here);
    if (bd_audit(cat, differs, sizeof(differs))) FAIL("%s", differs);
    state_read(&now, at("src"));
    for (size_t i = 0; i < work.n; i++) { /* the person's own work */
        const one *w = state_find(&back, work.v[i].path), *n = state_find(&now, work.v[i].path);
        if (w && strcmp(w->hash, work.v[i].hash) == 0) continue;
        if (!n || strcmp(n->hash, work.v[i].hash) != 0) FAIL("%s, worked on here, is gone or another", work.v[i].path);
    }
    for (size_t i = 0; i < last->n; i++) { /* and all else as it was last; one moved since may be where it was */
        const one *w = state_find(&work, last->v[i].path), *o = state_find(&back, last->v[i].path), *n = state_find(&now, last->v[i].path);
        if ((w && (!o || strcmp(o->hash, w->hash) != 0)) || is_folder(&work, last->v[i].path) || under_file(&now, last->v[i].path)) continue;
        if ((!n || strcmp(n->hash, last->v[i].hash) != 0) && !has_contents(&now, last->v[i].hash))
        {
            say_file(cat, last->v[i].path, last, &back, &work, &now);
            FAIL("%s is %s", last->v[i].path, n ? "not its last version" : "not there");
        }
    }
    bd_catalog_close(cat);
    for (size_t i = 0; i < n_states; i++) state_free(&states[i]);
    state_free(&back);
    state_free(&work);
    state_free(&now);
    bd_test_clock_ms = 0;
    if (!failures) remove_all(base);
    else fprintf(stderr, "seed %d: its files are in %s\n", s, base);
}

int main(int argc, char **argv)
{
    int first = argc > 1 ? atoi(argv[1]) : 1, n = argc > 2 ? atoi(argv[2]) : 25;
    (void)run;
    (void)history_main;
    for (int s = first; s < first + n && failures < 20; s++) new_pc(s);
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("ok: %d new PCs, %lld files older, %lld missing; %lld held back by the scan\n", n, (long long)n_older, (long long)n_missing, (long long)n_asked);
    return n_older && n_missing ? 0 : 1;
}
