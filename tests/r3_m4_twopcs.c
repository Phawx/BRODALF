/* Two PCs with a copy of one database each, and drives they share: both edit
 * their files, scan and back up, in any order, and now and then take in what
 * a drive's copy of the database knows (bd_take_in). Whatever the order:
 *
 *  - taking in changes no file on the PC and nothing on a drive,
 *  - after it the database knows every good copy that copy knew, and that
 *    copy is no other database's any more,
 *  - the next scan finds nothing changed, deleted or new by it,
 *  - each file changed on one side only is found behind where it was not
 *    changed, one changed on both is named, and nothing is lost by
 *    bd_catch_up: what was on the PC is there still or on a drive,
 *  - how the files were before the two parted is told as before.
 *
 * Every second run renames and moves nothing; there the outcome is held
 * against a plain merge of three states.
 *
 * r3_m4_twopcs [first seed] [seeds] [rounds] */
#define main history_main
#include "r2_h1_history.c"
#undef main

#include "sqlite3.h"

enum { A, B, PCS = 2, DRIVES = 3 };
static const char *const DB[PCS] = {"a.brodalf", "b.brodalf"}, *const AWAY[PCS] = {"src-a", "src-b"}, *const DRIVE[DRIVES] = {"red", "blue", "green"};
static const char *const LABEL[DRIVES] = {"Red", "Blue", "Green"};
static int n_taken, n_behind, n_both, n_nothing, n_exact;
static int here = A, no_moves;
static int64_t right;

static void go_to(int pc)
{
    if (pc == here) return;
    if (bd_rename_noreplace(at("src"), at(AWAY[here])) != 0 || bd_rename_noreplace(at(AWAY[pc]), at("src")) != 0) { fprintf(stderr, "cannot switch\n"); exit(1); }
    here = pc;
}

static void later(void)
{
    right += 3600000 + pick(1000) * 1000;
    bd_test_clock_ms = right;
}

static void edit(int n)
{
    if (!no_moves) {
        for (; n > 0; n--) change(states, n_states);
        return;
    }
    for (; n > 0; n--) {
        state now;
        state_read(&now, at("src"));
        int k = pick(10);
        char *f = free_name(), p[256] = "", text[64];
        if (now.n) snprintf(p, sizeof(p), "src/%s", now.v[pick((int)now.n)].path);
        snprintf(text, sizeof(text), "text %d %d", ++n_contents, pick(1000000)); /* each its own: no move is guessed */
        if (k < 3 || !now.n) {
            if (f) put(at(f), text, some_time());
        } else if (k < 8) put(at(p), text, some_time());
        else bd_remove(at(p));
        state_free(&now);
    }
}

static void scan(bd_catalog *cat, bd_scan_stats *ss)
{
    REQUIRE_OK(bd_scan(cat, ss, keep, NULL), cat);
    if (ss->roots_missing) {
        sqlite3_stmt *q;
        int64_t ids[4];
        int n = 0;
        if (sqlite3_prepare_v2(cat->db, "SELECT id FROM sources", -1, &q, NULL) != SQLITE_OK) exit(1);
        while (sqlite3_step(q) == SQLITE_ROW && n < 4) ids[n++] = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
        for (int i = 0; i < n; i++) bd_source_accept_gone(cat, ids[i]);
        REQUIRE_OK(bd_scan(cat, ss, keep, NULL), cat);
    }
    bd_mass_change_accept(cat);
}

static int same_state(const state *a, const state *b)
{
    if (a->n != b->n) return 0;
    for (size_t i = 0; i < a->n; i++)
        if (strcmp(a->v[i].path, b->v[i].path) != 0 || strcmp(a->v[i].hash, b->v[i].hash) != 0 || a->v[i].mtime != b->v[i].mtime) return 0;
    return 1;
}

static int holds(const state *s, const char *hash)
{
    for (size_t i = 0; i < s->n; i++)
        if (strcmp(s->v[i].hash, hash) == 0) return 1;
    return 0;
}

static int64_t number(sqlite3 *db, const char *sql)
{
    sqlite3_stmt *q;
    int64_t v = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) { FAIL("%s: %s", sql, sqlite3_errmsg(db)); return -1; }
    if (sqlite3_step(q) == SQLITE_ROW) v = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return v;
}

static void audit(bd_catalog *cat, const char *when)
{
    char differs[512];
    if (bd_audit(cat, differs, sizeof(differs))) FAIL("%s: %s", when, differs);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "PRAGMA foreign_key_check", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) FAIL("%s: a row of %s points at none in %s", when, sqlite3_column_text(q, 0), sqlite3_column_text(q, 2));
        sqlite3_finalize(q);
    }
    if (number(cat->db, "SELECT COUNT(*) FROM nodes n WHERE n.parent_id IS NOT NULL AND n.deleted=0 AND (SELECT deleted FROM nodes p WHERE p.id=n.parent_id)<>0")) FAIL("%s: something is in a folder that is not there", when);
    if (number(cat->db, "SELECT COUNT(*) FROM nodes n JOIN nodes p ON p.id=n.parent_id WHERE n.rel_path<>p.rel_path||'/'||n.name")) FAIL("%s: a file is in another folder than its path says", when);
    if (sqlite3_prepare_v2(cat->db, "SELECT n.rel_path, n.unread FROM nodes n JOIN nodes o ON o.source_id=n.source_id AND o.rel_path=n.rel_path AND o.is_dir<>0 WHERE n.is_dir=0 AND n.deleted=0 AND o.deleted=0 AND n.unread<5"
                       /* A file that is here still, where the other PC has a folder now. */
                       " AND NOT EXISTS(SELECT 1 FROM parted d WHERE d.node_id=n.id AND d.kind IN (2,3))"
                       /* ... nor one worked on here since: what is in that folder waits. */
                       " AND EXISTS(SELECT 1 FROM nodes i WHERE i.source_id=o.source_id AND i.is_dir=0 AND i.deleted=0 AND i.unread<5 AND substr(i.rel_path,1,length(o.rel_path)+1)=o.rel_path||'/')", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) FAIL("%s: a file and a folder of one name, %s", when, sqlite3_column_text(q, 0));
        sqlite3_finalize(q);
    }
    if (number(cat->db, "SELECT COUNT(*) FROM (SELECT 1 FROM versions GROUP BY node_id, hash HAVING COUNT(*)>1)")) FAIL("%s: a file has one version twice", when);
    if (number(cat->db, "SELECT COUNT(*) FROM nodes n JOIN versions v ON v.id=n.current_version_id WHERE v.current_seq<(SELECT MAX(current_seq) FROM versions x WHERE x.node_id=n.id)")) FAIL("%s: another version is said to be the last", when);
}

/* Every good copy theirs knows is known in cat, by drive and contents. */
static void copies_known(bd_catalog *cat, const char *path)
{
    bd_catalog *t;
    remove(at("probe.brodalf"));
    REQUIRE_OK(bd_catalog_recover(path, at("probe.brodalf")), NULL);
    REQUIRE_OK(bd_catalog_open(at("probe.brodalf"), &t), NULL);
    sqlite3_stmt *q, *f;
    if (sqlite3_prepare_v2(t->db, "SELECT m.uuid, v.hash, c.path_on_media FROM copies c JOIN media m ON m.id=c.media_id JOIN versions v ON v.id=c.version_id WHERE c.state='ok'", -1, &q, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM copies c JOIN media m ON m.id=c.media_id JOIN versions v ON v.id=c.version_id WHERE m.uuid=?1 AND v.hash=?2 AND c.state='ok')", -1, &f, NULL) != SQLITE_OK) exit(1);
    while (sqlite3_step(q) == SQLITE_ROW) {
        sqlite3_reset(f);
        sqlite3_bind_value(f, 1, sqlite3_column_value(q, 0));
        sqlite3_bind_value(f, 2, sqlite3_column_value(q, 1));
        if (sqlite3_step(f) != SQLITE_ROW || !sqlite3_column_int(f, 0)) FAIL("a copy at %s, known there, is not known here", sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    sqlite3_finalize(f);
    bd_catalog_close(t);
    remove(at("probe.brodalf"));
}

/* The files as the database has them now, gone ones left out. */
static void state_of_db(bd_catalog *cat, state *s)
{
    sqlite3_stmt *q;
    memset(s, 0, sizeof(*s));
    if (sqlite3_prepare_v2(cat->db, "SELECT s.name||'/'||n.rel_path, v.mtime_ns, v.hash FROM nodes n JOIN sources s ON s.id=n.source_id JOIN versions v ON v.id=n.current_version_id WHERE n.is_dir=0 AND n.deleted=0", -1, &q, NULL) != SQLITE_OK) exit(1);
    while (sqlite3_step(q) == SQLITE_ROW) {
        if (s->n == s->cap) s->v = realloc(s->v, (s->cap = s->cap ? s->cap * 2 : 64) * sizeof(*s->v));
        s->v[s->n].path = bd_strdup((const char *)sqlite3_column_text(q, 0));
        s->v[s->n].mtime = sqlite3_column_int64(q, 1);
        snprintf(s->v[s->n++].hash, sizeof(s->v[0].hash), "%s", (const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    if (s->n) qsort(s->v, s->n, sizeof(*s->v), cmp_one);
}

static int parted_cb(void *ctx, const bd_parted_info *f)
{
    state *s = ctx;
    if (f->kind != BD_PARTED_BOTH) return 0;
    if (s->n == s->cap) s->v = realloc(s->v, (s->cap = s->cap ? s->cap * 2 : 16) * sizeof(*s->v));
    s->v[s->n].path = bd_sprintf("%s/%s", f->source_name, f->rel_path);
    s->v[s->n].mtime = f->ready;
    s->v[s->n++].hash[0] = '\0';
    return 0;
}

static int older_cb(void *ctx, const bd_behind_info *f)
{
    state *s = ctx;
    if (f->why != BD_UNREAD_OLDER) return 0;
    if (s->n == s->cap) s->v = realloc(s->v, (s->cap = s->cap ? s->cap * 2 : 16) * sizeof(*s->v));
    s->v[s->n].path = bd_sprintf("%s/%s", f->source_name, f->rel_path);
    s->v[s->n].mtime = 0;
    s->v[s->n++].hash[0] = '\0';
    return 0;
}

static int say_parted_cb(void *ctx, const bd_parted_info *f)
{
    char *t = ctx;
    size_t n = strlen(t);
    snprintf(t + n, 4000 - n, "    %d %s/%s%s %s v%d, here v%d\n", (int)f->kind, f->source_name, f->rel_path, f->not_here ? " (deleted)" : "", f->other_name, f->version_no, f->version_here);
    return 0;
}

static const char *hash_in(const state *s, const char *path)
{
    const one *o = state_find(s, path);
    return o ? o->hash : "";
}

/* path is a folder in s, or in what is a file there. */
static int in_the_way(const state *s, const char *path)
{
    size_t len = strlen(path);
    for (size_t i = 0; i < s->n; i++) {
        size_t n = strlen(s->v[i].path);
        if ((n > len && strncmp(s->v[i].path, path, len) == 0 && s->v[i].path[len] == '/') || (len > n && strncmp(path, s->v[i].path, n) == 0 && path[n] == '/')) return 1;
    }
    return 0;
}

/* As it is here after all was brought up to date, against the merge of what
 * the two had alike, what was here and what was there. */
static void exact(bd_catalog *cat, const state *alike, const state *mine, const state *theirs, const state *now, const state *both)
{
    const state *all[3] = {alike, mine, theirs};
    n_exact++;
    for (int k = 0; k < 3; k++)
        for (size_t i = 0; i < all[k]->n; i++) {
            const char *p = all[k]->v[i].path, *a = hash_in(alike, p), *m = hash_in(mine, p), *t = hash_in(theirs, p), *n = hash_in(now, p);
            int named = 0;
            for (size_t j = 0; j < both->n; j++) named |= strcmp(both->v[j].path, p) == 0;
            const char *want = strcmp(m, a) == 0 && *t ? t : m; /* what was deleted there stays */
            if (in_the_way(mine, p) || in_the_way(theirs, p)) continue;
            if (strcmp(n, want) != 0) FAIL("%s: %.6s when alike, %.6s here, %.6s there, and now %.6s", p, a, m, t, n);
            int two = strcmp(m, a) != 0 && strcmp(t, a) != 0 && strcmp(m, t) != 0 && *t;
            if (two != named) FAIL("%s: %.6s when alike, %.6s here, %.6s there: %s", p, a, m, t, two ? "not named as changed in both" : "named as changed in both");
        }
    (void)cat;
}

static void copy_file(const char *from, const char *to, int64_t mtime)
{
    char buf[8192];
    FILE *f = bd_fopen(from, "rb"), *t;
    char *dir = bd_strdup(to);
    *strrchr(dir, '/') = '\0';
    bd_mkdirs(dir);
    free(dir);
    t = bd_fopen(to, "wb");
    if (!f || !t) { fprintf(stderr, "cannot copy %s\n", from); exit(1); }
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) fwrite(buf, 1, n, t);
    fflush(t);
    if (mtime) bd_set_mtime(t, mtime);
    fclose(f);
    fclose(t);
}

static void everything(state *s) /* what is on the drives */
{
    memset(s, 0, sizeof(*s));
    for (int d = 0; d < DRIVES; d++) {
        state one_;
        state_read(&one_, at(DRIVE[d]));
        for (size_t i = 0; i < one_.n; i++) {
            if (s->n == s->cap) s->v = realloc(s->v, (s->cap = s->cap ? s->cap * 2 : 256) * sizeof(*s->v));
            s->v[s->n] = one_.v[i];
            s->v[s->n++].path = bd_sprintf("%s/%s", DRIVE[d], one_.v[i].path);
        }
        state_free(&one_);
    }
    if (s->n) qsort(s->v, s->n, sizeof(*s->v), cmp_one);
}

/* As the restore to a time gives it. */
static void as_then(bd_catalog *cat, int64_t ms, state *s)
{
    bd_restore_opts ro;
    bd_restore_stats rs;
    memset(&ro, 0, sizeof(ro));
    ro.before_ms = ms;
    remove_all(at("then"));
    bd_mkdirs(at("then"));
    REQUIRE_OK(bd_restore_ex(cat, 0, "", at("then"), &ro, &rs, keep, NULL), cat);
    state_read(s, at("then"));
}

static void two_pcs(int s, int rounds)
{
    char tmp[900], id[64];
    the_seed = s;
    the_step = 0;
    seed = (uint32_t)s * 7919u + 23u;
    no_moves = s % 2;
    n_contents = 0;
    n_states = 0;
    here = A;
    bd_temp_dir(tmp, sizeof(tmp));
    bd_uuid_v4(id);
    snprintf(base, sizeof(base), "%s/brodalf-two-%.8s", tmp, id);
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
    bd_mkdirs(at("src/Docs"));
    bd_mkdirs(at("src/Pics"));
    for (int d = 0; d < DRIVES; d++) bd_mkdirs(at(DRIVE[d]));
    right = -200 * 86400000LL;
    bd_test_clock_ms = right;
    bd_catalog *cat;
    int64_t root, media[DRIVES];
    bd_scan_stats ss;
    bd_backup_stats bs[DRIVES];
    REQUIRE_OK(bd_catalog_create(at(DB[A]), &cat), NULL);
    REQUIRE_OK(bd_source_add(cat, at("src/Docs"), &root), cat);
    REQUIRE_OK(bd_source_add(cat, at("src/Pics"), &root), cat);
    int known = 2 + pick(2); /* the third may be set up later, by either */
    for (int d = 0; d < known; d++) REQUIRE_OK(bd_media_init(cat, at(DRIVE[d]), LABEL[d], 0, &media[d]), cat);
    for (int i = 0; i < 25; i++) {
        char *n = free_name(), text[32];
        snprintf(text, sizeof(text), "first %d %d", s, i);
        if (n) put(at(n), text, some_time());
    }
    state old[8];
    int64_t old_ms[8];
    int n_old = 0;
    for (int i = 0; i < 2 + pick(3); i++) {
        later();
        if (i) edit(2 + pick(6));
        scan(cat, &ss);
        REQUIRE_OK(bd_backup_many(cat, media, pick(3) ? known : 1, 0, bs, keep, NULL), cat);
        if (bs[0].files_failed) FAIL("a backup failed");
        state_read(&old[n_old], at("src"));
        old_ms[n_old++] = bd_now_ms() + 60000;
        if (!no_moves && n_states < STEPS) state_read(&states[n_states++], at("src"));
    }
    REQUIRE_OK(bd_backup_many(cat, media, known, 0, bs, keep, NULL), cat);
    bd_drive_catalog dc;
    REQUIRE_OK(bd_media_catalog_compare(cat, media[0], &dc), cat);
    char *from = dc.path;
    bd_catalog_close(cat);
    /* The other PC: the database recovered from a drive, or its file copied;
     * the files as they are here. */
    if (pick(2)) {
        REQUIRE_OK(bd_catalog_recover(from, at(DB[B])), NULL);
        /* A recovered database knows nothing of the files here until a scan
         * (r5_q1_newpc.py goes through that); here they are what it says. */
        REQUIRE_OK(bd_catalog_open(at(DB[B]), &cat), NULL);
        sqlite3_exec(cat->db, "DELETE FROM settings WHERE key LIKE 'catch_up.%'", NULL, NULL, NULL);
        bd_catalog_close(cat);
    }
    else copy_file(at(DB[A]), at(DB[B]), 0);
    free(from);
    state alike;
    state_read(&alike, at("src"));
    for (size_t i = 0; i < alike.n; i++) copy_file(at(bd_sprintf("src/%s", alike.v[i].path)), at(bd_sprintf("src-b/%s", alike.v[i].path)), alike.v[i].mtime);
    bd_mkdirs(at("src-b/Docs"));
    bd_mkdirs(at("src-b/Pics"));
    int first_time = 1;

    for (int r = 1; r <= rounds && !failures; r++) {
        the_step = r;
        later();
        go_to(r == 1 ? pick(2) : r == 2 ? !here : pick(2));
        REQUIRE_OK(bd_catalog_open(at(DB[here]), &cat), NULL);
        int plugged[DRIVES], np = 0;
        for (int d = 0; d < DRIVES; d++) {
            plugged[d] = pick(3) != 0 || (d == 0 && r <= 3);
            if (!plugged[d]) continue;
            if (d >= known) {
                plugged[d] = 0;
                if (r > 2 && pick(2)) {
                    REQUIRE_OK(bd_media_init(cat, at(DRIVE[d]), LABEL[d], 0, &media[d]), cat);
                    known++;
                    plugged[d] = 1;
                }
            } else {
                bd_status c = bd_media_connect(cat, at(DRIVE[d]), &media[d], keep, NULL);
                if (c == BD_ERR_NOT_FOUND) plugged[d] = 0; /* set up by the other, and not known here yet */
                else REQUIRE_OK(c, cat);
            }
            np += plugged[d];
        }
        for (int d = 0; d < DRIVES; d++) {
            for (int again = 0; plugged[d] && pick(4) && again < 6; again++) {
                REQUIRE_OK(bd_media_catalog_compare(cat, media[d], &dc), cat);
                if (!dc.newer && !dc.other_copy) {
                    free(dc.path);
                    break;
                }
                if (again == 5) FAIL("the drive is asked about for ever");
                state mine, theirs, now, drives, drives_now, both, was[8];
                bd_catalog *t;
                state_read(&mine, at("src"));
                everything(&drives);
                for (int i = 0; i < n_old && r % 3 == 0; i++) as_then(cat, old_ms[i], &was[i]);
                remove(at("probe.brodalf"));
                REQUIRE_OK(bd_catalog_recover(dc.path, at("probe.brodalf")), NULL);
                REQUIRE_OK(bd_catalog_open(at("probe.brodalf"), &t), NULL);
                state_of_db(t, &theirs);
                char *fresh = calloc(theirs.n + 1, 1); /* contents this one never knew, and a drive has */
                for (size_t i = 0; i < theirs.n; i++) {
                    char sql[200], held[200];
                    snprintf(sql, sizeof(sql), "SELECT NOT EXISTS(SELECT 1 FROM versions WHERE hash='%s')", theirs.v[i].hash);
                    snprintf(held, sizeof(held), "SELECT EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.hash='%s' AND c.state='ok')", theirs.v[i].hash);
                    fresh[i] = (char)(number(cat->db, sql) == 1 && number(t->db, held) == 1);
                }
                bd_catalog_close(t);
                bd_take_in_stats ts;
                later();
                /* Many files changed at once, and no answer yet. */
                int alarm = pick(3) == 0;
                if (alarm) sqlite3_exec(cat->db, "INSERT INTO alarms(first_job, found_job) SELECT MAX(1,MAX(id)-6), MAX(id)-2 FROM jobs", NULL, NULL, NULL);
                int64_t alarm_uid = number(cat->db, "SELECT uid FROM jobs WHERE id=(SELECT MAX(id)-2 FROM jobs)");
                REQUIRE_OK(bd_take_in(cat, dc.path, NULL, 0, &ts, keep, NULL), cat);
                n_taken++;
                /* It stays; or the very same one was answered there. */
                if (alarm && number(cat->db, "SELECT COUNT(*) FROM alarms WHERE accepted_job IS NULL AND first_job<=found_job") < 1) {
                    char sql[300];
                    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM alarms a JOIN jobs j ON j.id=a.found_job WHERE a.accepted_job IS NOT NULL AND j.uid=%lld", (long long)alarm_uid);
                    REQUIRE_OK(bd_catalog_open(at("probe.brodalf"), &t), NULL);
                    int answered = number(t->db, sql) > 0;
                    bd_catalog_close(t);
                    if (!answered) FAIL("a warning is gone");
                }
                if (alarm) bd_mass_change_accept(cat);
                state_read(&now, at("src"));
                if (!same_state(&mine, &now)) FAIL("taking in changed a file on the PC");
                state_free(&now);
                everything(&drives_now);
                if (!same_state(&drives, &drives_now)) FAIL("taking in changed a file on a drive");
                state_free(&drives);
                state_free(&drives_now);
                audit(cat, "taken in");
                copies_known(cat, dc.path);
                bd_catalog_close(cat); /* it is all on the disk */
                REQUIRE_OK(bd_catalog_open(at(DB[here]), &cat), NULL);
                for (int k = 0; k < DRIVES; k++)
                    if (plugged[k]) REQUIRE_OK(bd_media_connect(cat, at(DRIVE[k]), &media[k], keep, NULL), cat);
                bd_behind b;
                REQUIRE_OK(bd_behind_get(cat, 0, &b), cat);
                char names[4000] = "", names2[4000] = "";
                bd_list_parted(cat, 0, say_parted_cb, names);
                state was_older = {0};
                bd_list_behind(cat, 0, older_cb, &was_older);
                REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
                if (ss.roots_missing) scan(cat, &ss);
                else if (ss.files_changed + ss.files_deleted + ss.files_moved > b.lost || ss.files_new)
                    FAIL("the scan after it: %lld changed, %lld new, %lld deleted, %lld moved", (long long)ss.files_changed, (long long)ss.files_new, (long long)ss.files_deleted, (long long)ss.files_moved);
                bd_behind b2;
                REQUIRE_OK(bd_behind_get(cat, 0, &b2), cat);
                bd_list_parted(cat, 0, say_parted_cb, names2);
                if (strcmp(names, names2) != 0 && getenv("R3_STOP")) exit(3);
                if (strcmp(names, names2) != 0) fprintf(stderr, "named before the scan:\n%s  after it:\n%s", names, names2);
                /* Older than what this one knew, it may be just what the other
                 * went back to: that the scan sees. */
                if (b2.older < b.older) {
                    int back = 0;
                    state_read(&now, at("src"));
                    for (size_t i = 0; i < was_older.n; i++) {
                        char sql[1200];
                        sqlite3_snprintf(sizeof(sql), sql, "SELECT n.unread=0 AND v.hash=%Q FROM nodes n JOIN sources s ON s.id=n.source_id JOIN versions v ON v.id=n.current_version_id"
                                                           " WHERE s.name||'/'||n.rel_path=%Q AND n.is_dir=0 AND n.deleted=0", hash_in(&now, was_older.v[i].path), was_older.v[i].path);
                        back += number(cat->db, sql) == 1;
                    }
                    state_free(&now);
                    if (b.older - b2.older == back) b.older = b2.older;
                }
                state_free(&was_older);
                /* What no drive has any more is not waited for. */
                if (b.lost && b2.older <= b.older && b2.missing <= b.missing && b.older + b.missing - b2.older - b2.missing <= b.lost) b.older = b2.older, b.missing = b2.missing;
                if (b2.older != b.older || b2.missing != b.missing || b2.both != b.both || b2.renamed != b.renamed || b2.deleted != b.deleted)
                    FAIL("behind: %lld %lld, parted %lld %lld %lld; after a scan %lld %lld, %lld %lld %lld", (long long)b.older, (long long)b.missing, (long long)b.both, (long long)b.renamed, (long long)b.deleted,
                         (long long)b2.older, (long long)b2.missing, (long long)b2.both, (long long)b2.renamed, (long long)b2.deleted);
                audit(cat, "scanned after it");
                for (int i = 0; i < n_old && r % 3 == 0; i++) {
                    state again_;
                    as_then(cat, old_ms[i], &again_);
                    /* More may be restored, where it learned of copies. */
                    for (size_t j = 0; j < was[i].n; j++)
                        if (strcmp(hash_in(&again_, was[i].v[j].path), was[i].v[j].hash) != 0) FAIL("%s of long ago (%d) is told otherwise", was[i].v[j].path, i);
                    for (size_t j = 0; j < again_.n; j++)
                        if (strcmp(hash_in(&old[i], again_.v[j].path), again_.v[j].hash) != 0) FAIL("%s was not so long ago (%d)", again_.v[j].path, i);
                    state_free(&again_);
                    state_free(&was[i]);
                }
                n_behind += (int)(b.older + b.missing);
                n_both += (int)b.both;
                n_nothing += !(b.older + b.missing + b.both + b.renamed + b.deleted);
                memset(&both, 0, sizeof(both));
                bd_list_parted(cat, 0, parted_cb, &both);
                if (pick(4) || first_time) { /* brought up to date, from every drive it needs */
                    bd_catch_up_stats cs;
                    for (int k = 0; k < known; k++) bd_media_connect(cat, at(DRIVE[k]), &media[k], keep, NULL);
                    REQUIRE_OK(bd_catch_up_ex(cat, 0, BD_CHANGE_TAKE, &cs, keep, NULL), cat);
                    if (cs.files_offline) FAIL("%lld files wait for a drive, and all are plugged in", (long long)cs.files_offline);
                    if (cs.files_kept) FAIL("%lld older files were kept beside", (long long)cs.files_kept);
                    state_read(&now, at("src"));
                    for (size_t i = 0; i < mine.n; i++) {
                        char sql[220];
                        snprintf(sql, sizeof(sql), "SELECT EXISTS(SELECT 1 FROM versions v JOIN copies c ON c.version_id=v.id WHERE v.hash='%s' AND c.state='ok')", mine.v[i].hash);
                        if (!holds(&now, mine.v[i].hash) && number(cat->db, sql) != 1) FAIL("the contents of %s are gone", mine.v[i].path);
                    }
                    for (size_t i = 0; i < theirs.n; i++) {
                        char sql[400];
                        snprintf(sql, sizeof(sql), "SELECT EXISTS(SELECT 1 FROM parted p JOIN versions v ON v.id=p.version_id WHERE v.hash='%s') OR EXISTS(SELECT 1 FROM nodes n JOIN versions v ON v.id=n.current_version_id WHERE v.hash='%s' AND n.unread>=5)",
                                 theirs.v[i].hash, theirs.v[i].hash);
                        if (fresh[i] && !holds(&now, theirs.v[i].hash) && number(cat->db, sql) != 1) FAIL("%s of the other PC is neither here nor named", theirs.v[i].path);
                    }
                    if (no_moves && first_time) exact(cat, &alike, &mine, &theirs, &now, &both);
                    first_time = 0;
                    state_free(&now);
                    REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat);
                    if (!ss.roots_missing && (ss.files_changed || ss.files_deleted)) FAIL("the scan after catching up: %lld changed, %lld deleted", (long long)ss.files_changed, (long long)ss.files_deleted);
                    audit(cat, "caught up");
                    if (pick(2) && b.both) {
                        REQUIRE_OK(bd_behind_beside(cat, 0, &cs, keep, NULL), cat);
                        REQUIRE_OK(bd_behind_get(cat, 0, &b2), cat);
                        if (b2.both || cs.files_failed) FAIL("%lld of %lld not put beside", (long long)b2.both, (long long)b.both);
                        REQUIRE_OK(bd_scan(cat, &ss, keep, NULL), cat); /* they are new files here */
                    }
                    for (int k = 0; k < known; k++)
                        if (!plugged[k]) plugged[k] = 1, np++;
                }
                first_time = 0;
                free(fresh);
                free(dc.path);
                state_free(&mine);
                state_free(&theirs);
                state_free(&both);
            }
        }
        edit(pick(4) ? pick(7) : 15);
        scan(cat, &ss);
        if (!no_moves && n_states < STEPS) state_read(&states[n_states++], at("src"));
        int64_t to[DRIVES];
        int n = 0;
        for (int d = 0; d < DRIVES; d++)
            if (plugged[d] && (pick(3) || !n)) to[n++] = media[d];
        if (n) {
            later();
            REQUIRE_OK(bd_backup_many(cat, to, n, 0, bs, keep, NULL), cat);
            for (int i = 0; i < n; i++)
                if (bs[i].files_failed) FAIL("%lld files failed in a backup", (long long)bs[i].files_failed);
            bd_check_stats cs;
            if (pick(5) == 0) {
                REQUIRE_OK(bd_media_check(cat, to[0], &cs, keep, NULL), cat);
                if (cs.bad || cs.missing) FAIL("%lld copies damaged and %lld missing on a drive", (long long)cs.bad, (long long)cs.missing);
            }
        }
        audit(cat, "backed up");
        bd_catalog_close(cat);
    }
    for (int i = 0; i < n_old; i++) state_free(&old[i]);
    for (size_t i = 0; i < n_states; i++) state_free(&states[i]);
    state_free(&alike);
    bd_test_clock_ms = 0;
    if (!failures) remove_all(base);
    else fprintf(stderr, "seed %d: its files are in %s\n%.3000s\n", s, base, strlen(said) > 3000 ? said + strlen(said) - 3000 : said);
    said[0] = '\0';
}

int main(int argc, char **argv)
{
    int first = argc > 1 ? atoi(argv[1]) : 1, n = argc > 2 ? atoi(argv[2]) : 20, rounds = argc > 3 ? atoi(argv[3]) : 12;
    (void)run;
    (void)history_main;
    for (int s = first; s < first + n && !failures; s++) two_pcs(s, rounds);
    if (failures) return 1;
    printf("ok: %d stories, %d times taken in (%d with nothing to do): %d files behind, %d changed in both, %d outcomes held against a plain merge\n", n, n_taken, n_nothing, n_behind, n_both, n_exact);
    return n_taken && n_behind && n_both && n_exact ? 0 : 1;
}
