/* Which of two databases came from the other.
 *
 * A database is used in one place at a time, and counts its saves: its line.
 * A new line begins when it is made, when it is recovered from a copy, and
 * when two that went on apart in one line are found out. The table lines
 * keeps which saves of other lines it holds, and the header of the file and
 * of every copy says the same without being opened (dbheader.h). So which of
 * two is the newer, or that each has something the other lacks, is told from
 * their headers alone, sealed or not, and never by a clock: times are only
 * shown, and decide between lines that went on apart.
 *
 * The open database knows more: the table saves has each save that was put on
 * a drive and is part of it, its own and those it came from or took in
 * (takein.c). A copy on a drive is held in it if its save is there, and only
 * then; numbers are not asked, which two files of one line may both have
 * given out.
 *
 * Here too: what the copies found on the drives say of themselves, which one
 * a recovery takes (bd_catalog_copies_pick), and the recovery itself. */
#include "internal.h"

#include "dbheader.h"
#include "disks.h"
#include "look.h"
#include "pagefile.h"

#include "blake3.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* ---- The lines of the open database -------------------------------------- */

static int run3(bd_catalog *cat, const char *sql, const char *a, int64_t b, const char *c)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;
    int n = sqlite3_bind_parameter_count(q);
    if (n > 0) sqlite3_bind_text(q, 1, a, -1, SQLITE_STATIC);
    if (n > 1) sqlite3_bind_int64(q, 2, b);
    if (n > 2) sqlite3_bind_text(q, 3, c, -1, SQLITE_STATIC);
    int rc = sqlite3_step(q) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(q);
    return rc;
}

int bd_line_begin(bd_catalog *cat, const bd_dbheader *h, const char *why)
{
    char text[37];
    bd_id_text(h->line_id, text);
    return run3(cat, "INSERT INTO lines(line_id, own, began_ms, why) VALUES(?1,1,?2,?3)", text, bd_now_ms(), why);
}

int bd_line_note_save(bd_catalog *cat)
{
    bd_dbheader h;
    return bd_line_now(cat, &h) == 0 ? bd_line_note_held(cat, &h) : -1;
}

int bd_line_new(bd_catalog *cat, int64_t sure, const char *why)
{
    char text[37], save[37];
    bd_dbheader h, was;
    if (bd_line_now(cat, &was) != 0) return -1;
    if (sure < 0) sure = 0;
    if (sure > (int64_t)was.number) sure = (int64_t)was.number;
    bd_id_text(was.save_id, save);
    char sql[128];
    snprintf(sql, sizeof(sql), "UPDATE lines SET own=0, sure=%lld, last=?2, last_save=?1 WHERE own<>0", (long long)sure);
    h = was;
    bd_uuid_v4(text);
    bd_id_bytes(text, h.line_id);
    /* All or nothing: a database without a line of its own does not open. */
    int own = bd_txn_begin(cat);
    int ok = own >= 0 && bd_line_note_save(cat) == 0 && run3(cat, sql, save, (int64_t)was.number, NULL) == 0 && bd_line_begin(cat, &h, why) == 0;
    if (bd_txn_end(cat, own, ok) != 0) return -1;
    bd_applog("a new line of this database begins (%s): it holds what was saved up to number %lld in the one before", why, (long long)was.number);
    return bd_line_header(cat);
}

int64_t bd_catalog_recovered_ms(bd_catalog *cat)
{
    sqlite3_stmt *q;
    int64_t ms = 0;
    if (!cat || sqlite3_prepare_v2(cat->db, "SELECT MAX(began_ms) FROM lines WHERE why='recovered'", -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW) ms = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return ms;
}

int bd_line_now(bd_catalog *cat, bd_dbheader *h)
{
    char v[64];
    sqlite3_stmt *q;
    *h = *bd_pf_header(cat->pf);
    h->number = (uint64_t)bd_catalog_revision(cat);
    h->saved_ms = bd_catalog_saved_ms(cat);
    if (bd_catalog_save_id(cat, v, sizeof(v))) bd_id_bytes(v, h->save_id);
    if (sqlite3_prepare_v2(cat->db, "SELECT line_id, own, sure, last, COALESCE(last_save,'') FROM lines ORDER BY own DESC, id DESC", -1, &q, NULL) != SQLITE_OK) return -1;
    int own = 0, rc;
    h->n_ancestors = h->ancestors_total = 0;
    memset(h->ancestor, 0, sizeof(h->ancestor));
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        const char *id = (const char *)sqlite3_column_text(q, 0);
        if (sqlite3_column_int(q, 1)) {
            bd_id_bytes(id, h->line_id);
            own = 1;
            continue;
        }
        if (h->ancestors_total++ >= BD_DBH_ANCESTORS) continue;
        bd_dbh_ancestor *a = &h->ancestor[h->n_ancestors++];
        bd_id_bytes(id, a->line);
        a->sure = (uint64_t)sqlite3_column_int64(q, 2);
        a->last = (uint64_t)sqlite3_column_int64(q, 3);
        if (sqlite3_column_bytes(q, 4)) bd_id_bytes((const char *)sqlite3_column_text(q, 4), a->save);
    }
    sqlite3_finalize(q);
    return rc == SQLITE_DONE && own ? 0 : -1;
}

int bd_line_holds(bd_catalog *cat, const bd_dbheader *h)
{
    char id[37], mine[64];
    sqlite3_stmt *q;
    if (memcmp(h->catalog_id, bd_pf_header(cat->pf)->catalog_id, 16) != 0) return 0;
    bd_id_text(h->save_id, id);
    if (bd_catalog_save_id(cat, mine, sizeof(mine)) && strcmp(mine, id) == 0) return 1;
    if (sqlite3_prepare_v2(cat->db, "SELECT 1 FROM saves WHERE save_id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(q, 1, id, -1, SQLITE_STATIC);
    int yes = sqlite3_step(q) == SQLITE_ROW;
    sqlite3_finalize(q);
    return yes;
}

int bd_line_note_held(bd_catalog *cat, const bd_dbheader *h)
{
    char save[37], line[37];
    bd_id_text(h->save_id, save);
    bd_id_text(h->line_id, line);
    return run3(cat, "INSERT OR IGNORE INTO saves(save_id, number, line_id) VALUES(?1,?2,?3)", save, (int64_t)h->number, line);
}

int bd_line_took(bd_catalog *cat, const bd_dbheader *h)
{
    bd_dbheader mine;
    char line[37], save[37], sql[600];
    if (bd_line_now(cat, &mine) != 0) return -1;
    /* The last number the two had alike in the line both went on in. */
    int64_t alike = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(MAX(a.number),0) FROM saves a JOIN temp.took_saves b ON b.save_id=a.save_id WHERE a.line_id=?1", -1, &q, NULL) != SQLITE_OK) return -1;
    bd_id_text(mine.line_id, line);
    sqlite3_bind_text(q, 1, line, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) alike = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    /* It went on in this very line, from here or from an earlier state of
     * it: its numbers are, or will be, given out twice. */
    int in_mine = memcmp(h->line_id, mine.line_id, 16) == 0;
    for (uint32_t i = 0; i < h->n_ancestors; i++) in_mine |= memcmp(h->ancestor[i].line, mine.line_id, 16) == 0 && h->ancestor[i].last > mine.number;
    if (in_mine && bd_line_new(cat, alike, "used apart") != 0) return -1;
    bd_id_text(h->line_id, line);
    bd_id_text(h->save_id, save);
    /* Of one line, a later save holds the earlier ones. */
    static const char ADD[] =
        "DELETE FROM lines WHERE own=0 AND line_id='%s' AND sure=last AND last<=%lld AND %lld<=%lld;"
        " INSERT INTO lines(line_id, own, sure, last, last_save, began_ms, why) SELECT '%s',0,%lld,%lld,'%s',%lld,'taken in'"
        "  WHERE NOT EXISTS(SELECT 1 FROM lines x WHERE x.line_id='%s' AND (x.own<>0 OR x.sure>=%lld OR (x.last=%lld AND x.last_save='%s')))";
    for (int64_t i = (int64_t)h->n_ancestors; i >= 0; i--) {
        int64_t sure, last;
        if (i == 0) {
            last = (int64_t)h->number;
            sure = in_mine && memcmp(h->line_id, mine.line_id, 16) == 0 ? alike : last;
        } else {
            const bd_dbh_ancestor *a = &h->ancestor[i - 1];
            bd_id_text(a->line, line);
            bd_id_text(a->save, save);
            last = (int64_t)a->last;
            sure = (int64_t)a->sure;
        }
        if (i == 0) {
            bd_id_text(h->line_id, line);
            bd_id_text(h->save_id, save);
        }
        snprintf(sql, sizeof(sql), ADD, line, (long long)last, (long long)last, (long long)sure, line, (long long)sure, (long long)last, save, (long long)bd_now_ms(),
                 line, (long long)last, (long long)last, save);
        if (bd_exec(cat, sql) != 0) return -1;
    }
    return bd_exec(cat, "INSERT OR IGNORE INTO saves(save_id, line_id, number) SELECT save_id, line_id, number FROM temp.took_saves") != 0 ? -1 : bd_line_header(cat);
}

int bd_line_header(bd_catalog *cat)
{
    bd_dbheader h;
    const bd_dbheader *was = bd_pf_header(cat->pf);
    if (bd_line_now(cat, &h) != 0) return -1;
    if (h.number != was->number || h.saved_ms != was->saved_ms || memcmp(h.save_id, was->save_id, 16) != 0 ||
        memcmp(h.line_id, was->line_id, 16) != 0 || h.ancestors_total != was->ancestors_total ||
        memcmp(h.ancestor, was->ancestor, sizeof(h.ancestor)) != 0)
        bd_pf_set_header(cat->pf, &h);
    return 0;
}

void bd_line_tag(bd_catalog *cat, char out[9])
{
    bd_dbheader h;
    char id[37] = "00000000";
    if (bd_line_now(cat, &h) == 0) bd_id_text(h.line_id, id);
    snprintf(out, 9, "%.8s", id);
}

void bd_key_mark(const uint8_t block[BD_KEY_BLOCK], char out[17])
{
    uint8_t hash[8];
    out[0] = '\0';
    int none = 1;
    for (int i = 0; i < BD_KEY_BLOCK && none; i++) none = block[i] == 0;
    if (none) return;
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, block, BD_KEY_BLOCK);
    blake3_hasher_finalize(&h, hash, sizeof(hash));
    for (int i = 0; i < 8; i++) snprintf(out + 2 * i, 3, "%02x", hash[i]);
}

/* ---- What a copy says of itself ------------------------------------------ */

bd_status bd_catalog_copy_saved_time(const char *path, int64_t *saved_ms)
{
    bd_dbheader h;
    int d = bd_dbh_read(path, &h);
    *saved_ms = d == BD_DBH_OK ? h.saved_ms : 0;
    return d == BD_DBH_CANNOT_READ ? BD_ERR_NOT_FOUND : *saved_ms > 0 ? BD_OK : BD_ERR_FORMAT;
}

int bd_catalog_copy_block(const char *path, int recovery, uint8_t block[BD_KEY_BLOCK], int *sealed)
{
    static const uint8_t none[BD_KEY_BLOCK];
    bd_dbheader h;
    if (sealed) *sealed = 0;
    if (bd_dbh_read(path, &h) != BD_DBH_OK) return -1;
    if (sealed) *sealed = (h.flags & BD_DBH_ENCRYPTED) != 0;
    memcpy(block, recovery ? h.recovery_block : h.key_block, BD_KEY_BLOCK);
    return recovery ? (h.flags & BD_DBH_HAS_RECOVERY) != 0 : memcmp(block, none, BD_KEY_BLOCK) != 0;
}

int bd_catalog_copy_line(bd_catalog *cat, const char *path, int64_t *revision, int64_t *saved_ms)
{
    bd_dbheader h, mine;
    if (revision) *revision = 0;
    if (saved_ms) *saved_ms = 0;
    if (!cat || !cat->db || bd_dbh_read(path, &h) != BD_DBH_OK || bd_line_now(cat, &mine) != 0) return -1;
    if (revision) *revision = (int64_t)h.number;
    if (saved_ms) *saved_ms = h.saved_ms;
    if (bd_line_holds(cat, &h)) return 1;
    int o = bd_dbh_order(&h, &mine) == BD_DBH_NEWER ? BD_DBH_NEWER : BD_DBH_APART;
    /* Recovered from an earlier copy of that line, and no drive has a copy
     * of this one yet: what the other has after it is simply newer. */
    if (o == BD_DBH_APART && mine.n_ancestors && memcmp(mine.ancestor[0].line, h.line_id, 16) == 0) {
        sqlite3_stmt *q;
        int used = 1;
        if (sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM media_catalog WHERE revision>?1)", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, (int64_t)mine.ancestor[0].last);
            used = sqlite3_step(q) != SQLITE_ROW || sqlite3_column_int(q, 0);
            sqlite3_finalize(q);
        }
        if (!used) return 2;
    }
    return o == BD_DBH_NEWER ? 2 : 0;
}

/* A packed copy at path read through: what it is called, or what is wrong
 * with it. */
bd_status bd_copy_status(bd_catalog *cat, const char *path, int rc, const bd_pf_report *rep)
{
    switch (rc) {
    case BD_PF_OK: return BD_OK;
    case BD_PF_NOMEM: return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
    case BD_PF_NOT_FOUND: return bd_fail(cat, BD_ERR_NOT_FOUND, "cannot open %s", path);
    case BD_PF_NEEDS_KEY:
    case BD_PF_WRONG_KEY: return bd_fail(cat, BD_ERR_PASSPHRASE, "enter the passphrase to read the encrypted copy %s", path);
    case BD_PF_OTHER_FORMAT: return bd_fail(cat, BD_ERR_FORMAT, "%s was made by another version of BRODALF", path);
    case BD_PF_NOT_OURS: return bd_fail(cat, BD_ERR_FORMAT, "%s is not a copy of a BRODALF database", path);
    case BD_PF_DAMAGED: return bd_fail(cat, BD_ERR_FORMAT, "%s is damaged: %s", path, rep->text);
    }
    return bd_fail(cat, BD_ERR_IO, "cannot read %s: %s", path, rep->text);
}

bd_status bd_catalog_copy_readable(bd_catalog *cat, const char *path)
{
    bd_pf_report rep;
    uint8_t key[32];
    if (cat->have_key) memcpy(key, cat->key, sizeof(key));
    int have = cat->have_key || (cat->pf && bd_pf_key(cat->pf, key));
    int rc = bd_pf_unpack(path, have ? key : NULL, NULL, &rep);
    bd_wipe(key, sizeof(key));
    return bd_copy_status(cat, path, rc, &rep);
}

int bd_look_open(const char *path, const uint8_t *key, int scratch, bd_look *l, bd_pf_report *rep)
{
    char dir[1024], id[37];
    memset(l, 0, sizeof(*l));
    memset(rep, 0, sizeof(*rep));
    if (bd_temp_dir(dir, sizeof(dir)) != 0) {
        snprintf(rep->text, sizeof(rep->text), "there is no temp folder");
        return BD_PF_IO;
    }
    bd_uuid_v4(id);
    l->tmp = bd_sprintf("%s%cbrodalf-look-%s.brodalf", dir, BD_SEP, id);
    int rc = l->tmp ? bd_pf_unpack(path, key, l->tmp, rep) : BD_PF_NOMEM;
    return rc == BD_PF_OK ? bd_pf_open(l->tmp, key, BD_PF_READ | (scratch ? BD_PF_SCRATCH : 0), &l->pf, rep) : rc;
}

void bd_look_close(bd_look *l)
{
    if (l->pf) bd_pf_close(l->pf, NULL);
    if (l->tmp) bd_remove(l->tmp);
    free(l->tmp);
}

bd_status bd_catalog_copy_about(const char *path, char *roots, size_t cap, int *nroots, int64_t *files)
{
    if (cap) roots[0] = '\0';
    if (nroots) *nroots = 0;
    if (files) *files = 0;
    if (bd_catalog_file_needs_passphrase(path)) return BD_ERR_PASSPHRASE;
    bd_look l;
    bd_pf_report rep;
    int rc = bd_look_open(path, NULL, 0, &l, &rep);
    bd_pf *pf = l.pf;
    bd_status s = rc == BD_PF_OK ? BD_OK : rc == BD_PF_NOMEM ? BD_ERR_NOMEM : BD_ERR_FORMAT;
    sqlite3_stmt *q = NULL;
    size_t len = 0;
    int n = 0;
    if (s == BD_OK && sqlite3_prepare_v2(bd_pf_db(pf), "SELECT name FROM sources ORDER BY id", -1, &q, NULL) != SQLITE_OK) s = BD_ERR_FORMAT;
    int step = SQLITE_DONE;
    while (s == BD_OK && (step = sqlite3_step(q)) == SQLITE_ROW) {
        const char *name = sqlite3_column_text(q, 0) ? (const char *)sqlite3_column_text(q, 0) : "";
        if (n < 4 && len < cap) {
            int k = snprintf(roots + len, cap - len, "%s%s", n ? ", " : "", name);
            if (k > 0) len += (size_t)k;
        } else if (n == 4 && len < cap) {
            snprintf(roots + len, cap - len, ", ...");
        }
        n++;
    }
    if (step != SQLITE_DONE) s = BD_ERR_FORMAT;
    sqlite3_finalize(q);
    if (nroots) *nroots = n;
    if (s == BD_OK && files &&
        sqlite3_prepare_v2(bd_pf_db(pf), "SELECT COUNT(*) FROM nodes WHERE is_dir=0 AND deleted=0", -1, &q, NULL) == SQLITE_OK) {
        if (sqlite3_step(q) == SQLITE_ROW) *files = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    bd_look_close(&l);
    return s;
}

/* 1 when the database theirs has a job that changed a file, or recorded a
 * copy, that the open one does not know, or has news of a drive; -1 on an error. */
static int knows_more(bd_catalog *cat, sqlite3 *theirs)
{
    sqlite3_stmt *q = NULL, *add = NULL;
    int rc = SQLITE_ERROR, more = -1;
    if (sqlite3_exec(theirs, "CREATE TEMP TABLE known_jobs(uid INTEGER PRIMARY KEY)", NULL, NULL, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(cat->db, "SELECT uid FROM jobs", -1, &q, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(theirs, "INSERT OR IGNORE INTO temp.known_jobs VALUES(?)", -1, &add, NULL) == SQLITE_OK) {
        sqlite3_exec(theirs, "BEGIN", NULL, NULL, NULL);
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            sqlite3_bind_int64(add, 1, sqlite3_column_int64(q, 0));
            if (sqlite3_step(add) != SQLITE_DONE) break;
            sqlite3_reset(add);
        }
        sqlite3_finalize(add);
        add = NULL;
        sqlite3_exec(theirs, "COMMIT", NULL, NULL, NULL);
    }
    sqlite3_finalize(q);
    sqlite3_finalize(add);
    q = NULL;
    if (rc == SQLITE_DONE &&
        sqlite3_prepare_v2(theirs, "SELECT EXISTS(SELECT 1 FROM jobs j WHERE j.uid NOT IN (SELECT uid FROM temp.known_jobs)"
                                   "  AND (j.changed<>0 OR j.id IN (SELECT job FROM copies)))", -1, &q, NULL) == SQLITE_OK &&
        sqlite3_step(q) == SQLITE_ROW)
        more = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    return more ? more : bd_drives_news(cat, theirs);
}

bd_status bd_catalog_copy_lacks(bd_catalog *cat, const char *path, bd_copy_lacks *out)
{
    memset(out, 0, sizeof(*out));
    bd_look l;
    bd_pf_report rep;
    uint8_t key[32];
    if (cat->have_key) memcpy(key, cat->key, sizeof(key));
    int have = cat->have_key || (cat->pf && bd_pf_key(cat->pf, key));
    int opened = bd_look_open(path, have ? key : NULL, 0, &l, &rep);
    bd_wipe(key, sizeof(key));
    bd_status s = bd_copy_status(cat, path, opened, &rep);
    sqlite3_stmt *q = NULL, *f = NULL;
    int rc = SQLITE_ERROR;
    /* The last contents of a file with no copy recorded there: a backup puts
     * the copy of the database on the drive before the first file, so after one
     * that was cut off they may be whole there all the same (unlisted.c). */
    if (s == BD_OK &&
        sqlite3_prepare_v2(bd_pf_db(l.pf), "SELECT s.name, n.rel_path, v.hash, EXISTS(SELECT 1 FROM copies c WHERE c.version_id=v.id AND c.state='ok')"
                               " FROM nodes n JOIN sources s ON s.id=n.source_id JOIN versions v ON v.id=n.current_version_id WHERE n.is_dir=0 AND n.deleted=0",
                           -1, &q, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(cat->db, "SELECT EXISTS(SELECT 1 FROM versions v WHERE v.node_id=n.id AND v.hash=?3) FROM nodes n"
                                    " WHERE n.source_id=(SELECT id FROM sources WHERE name=?1) AND n.rel_path=?2 AND n.is_dir=0",
                           -1, &f, NULL) == SQLITE_OK)
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            int known = 0, has = 0;
            sqlite3_reset(f);
            for (int i = 0; i < 3; i++) sqlite3_bind_value(f, i + 1, sqlite3_column_value(q, i));
            while (sqlite3_step(f) == SQLITE_ROW) {
                known = 1;
                has |= sqlite3_column_int(f, 0);
            }
            if (!known) out->new_files++;
            else if (!has) out->newer_files++;
            if (!has && !sqlite3_column_int(q, 3)) out->cut = 1;
        }
    if (s == BD_OK && rc != SQLITE_DONE) s = bd_fail(cat, BD_ERR_FORMAT, "the copy of the database cannot be read");
    sqlite3_finalize(q);
    sqlite3_finalize(f);
    if (s == BD_OK && (out->anything = knows_more(cat, bd_pf_db(l.pf))) < 0) s = bd_fail(cat, BD_ERR_FORMAT, "the copy of the database cannot be read");
    bd_look_close(&l);
    /* Files edited after the scan, that the backup read again. */
    char *dir = s == BD_OK ? bd_folder_of(path) : NULL;
    int64_t before = 0, again = dir && *dir ? bd_rereads_unknown(cat, dir, cat->have_key ? cat->key : NULL, &before) : 0;
    free(dir);
    if (again) {
        out->anything = out->cut = 1;
        /* The others the copy knows as the scan had them: counted above. */
        out->newer_files += before;
        if (again > out->new_files + out->newer_files) out->newer_files = again - out->new_files;
    }
    return s;
}

/* ---- The newest in a folder ------------------------------------------------ */

typedef struct {
    struct named { char *path; int64_t number, file_ms; char line[17]; } *v;
    size_t n, cap;
} names_list;

static int names_cb(void *ctx, const bd_catalog_copy_info *info)
{
    names_list *l = ctx;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 32;
        struct named *more = realloc(l->v, cap * sizeof(*more));
        if (!more) return 1;
        l->v = more;
        l->cap = cap;
    }
    struct named *x = &l->v[l->n];
    if (!(x->path = bd_strdup(info->path))) return 1;
    const char *name = info->path + strlen(info->path);
    while (name > info->path && name[-1] != '/' && name[-1] != '\\') name--;
    x->number = info->revision;
    x->file_ms = info->saved_ms;
    bd_copy_name(name, x->line, sizeof(x->line));
    l->n++;
    return 0;
}

int bd_copy_heads(const char *folder, bd_copy_skip_fn skip, void *ctx, bd_copy_head *out, int max)
{
    names_list l = {NULL, 0, 0};
    int n = 0;
    bd_find_catalog_revisions(folder, names_cb, &l); /* highest number first */
    for (size_t i = 0; i < l.n; i++) {
        /* The first of each line that reads. */
        int have = 0;
        for (int k = 0; k < n && !have; k++) have = strcmp(out[k].line, l.v[i].line) == 0;
        if (have || n >= max || (skip && skip(ctx, l.v[i].number, l.v[i].file_ms))) continue;
        if (bd_dbh_read(l.v[i].path, &out[n].h) != BD_DBH_OK) continue;
        memcpy(out[n].line, l.v[i].line, sizeof(out[n].line));
        out[n].file_ms = l.v[i].file_ms;
        out[n].path = l.v[i].path;
        l.v[i].path = NULL;
        n++;
    }
    for (size_t i = 0; i < l.n; i++) free(l.v[i].path);
    free(l.v);
    /* Only those no other is newer than. */
    for (int i = 0; i < n; i++)
        for (int k = 0; k < n && !out[i].older; k++)
            if (k != i && !out[k].older) {
                int o = bd_dbh_order(&out[i].h, &out[k].h);
                if (o == BD_DBH_OLDER || (o == BD_DBH_SAME && k < i)) out[i].older = 1;
            }
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (out[i].older) {
            free(out[i].path);
            continue;
        }
        bd_copy_head x = out[i];
        int at = m++;
        while (at > 0 && out[at - 1].h.saved_ms < x.h.saved_ms) out[at] = out[at - 1], at--;
        out[at] = x;
    }
    return m;
}

void bd_copy_heads_free(bd_copy_head *h, int n)
{
    for (int i = 0; i < n; i++) free(h[i].path);
}

/* ---- Which copy to recover from ------------------------------------------- */

typedef struct {
    bd_dbheader h;
    int read;  /* the header is there */
    int block; /* which of the different wrapped keys; -1 none (no recovery key) */
    int open;  /* nothing keeps it from being opened */
} pick_copy;

/* Is copy i one that no other of those that count is newer than? */
static int is_head(const pick_copy *p, const bd_copy_try *c, int n, int i, int open_only)
{
    if (!p[i].read || c[i].bad || (open_only && !p[i].open)) return 0;
    for (int k = 0; k < n; k++) {
        if (k == i || !p[k].read || c[k].bad || (open_only && !p[k].open)) continue;
        int o = bd_dbh_order(&p[i].h, &p[k].h);
        if (o == BD_DBH_OLDER || (o == BD_DBH_SAME && k < i)) return 0;
    }
    return 1;
}

/* The head saved last; -1 none. */
static int last_head(const pick_copy *p, const bd_copy_try *c, int n, int open_only)
{
    int best = -1;
    for (int i = 0; i < n; i++)
        if (is_head(p, c, n, i, open_only) && (best < 0 || p[i].h.saved_ms > p[best].h.saved_ms)) best = i;
    return best;
}

bd_status bd_catalog_copies_pick(bd_copy_try *c, int n, const char *secret, int recovery, bd_copies_pick *out)
{
    memset(out, 0, sizeof(*out));
    out->best = out->newer_locked = out->unread = out->plain = -1;
    if (n <= 0) return BD_ERR_NOT_FOUND;
    pick_copy *p = calloc((size_t)n, sizeof(*p));
    uint8_t (*blocks)[BD_KEY_BLOCK] = malloc((size_t)n * BD_KEY_BLOCK);
    uint8_t (*keys)[32] = calloc((size_t)n, 32);
    signed char *opened = calloc((size_t)n, 1);
    int nblocks = 0, any_open = 0, high = -1;
    bd_status s = BD_OK;
    if (!p || !blocks || !opened || !keys) { s = BD_ERR_NOMEM; goto done; }
    for (int i = 0; i < n; i++) {
        c[i].locked = 0;
        c[i].line = -3;
        c[i].other_line = 0;
        c[i].saved_ms = c[i].own_revision = 0;
        p[i].block = -1;
        if (c[i].bad) continue;
        int d = bd_dbh_read(c[i].path, &p[i].h);
        if (d != BD_DBH_OK || !(p[i].h.flags & BD_DBH_PACKED)) {
            c[i].bad = 1;
            c[i].line = -1;
            snprintf(c[i].why, sizeof(c[i].why), "%s",
                     d == BD_DBH_OTHER_FORMAT ? "it was made by another version of BRODALF"
                     : d == BD_DBH_OK         ? "it is a database, not a copy of one"
                     : d == BD_DBH_CANNOT_READ ? "it cannot be read"
                                              : "it is damaged at its start");
            continue;
        }
        p[i].read = p[i].open = 1;
        c[i].saved_ms = p[i].h.saved_ms;
        c[i].own_revision = (int64_t)p[i].h.number;
        if (!(p[i].h.flags & BD_DBH_ENCRYPTED)) continue;
        out->encrypted++;
        p[i].open = 0;
        c[i].locked = 1;
        if (recovery && !(p[i].h.flags & BD_DBH_HAS_RECOVERY)) continue;
        out->with_secret++;
        const uint8_t *b = recovery ? p[i].h.recovery_block : p[i].h.key_block;
        for (int k = 0; k < nblocks && p[i].block < 0; k++)
            if (memcmp(blocks[k], b, BD_KEY_BLOCK) == 0) p[i].block = k;
        if (p[i].block < 0) {
            memcpy(blocks[nblocks], b, BD_KEY_BLOCK);
            p[i].block = nblocks++;
        }
    }
    out->secrets = nblocks;
    /* The secret, tried once on each different key there: a copy keeps the
     * passphrase and recovery key the database had when it was written
     * (critique 0.26.0, 21, 22). */
    for (int b = 0; secret && b < nblocks; b++) {
        int rc = recovery ? bd_unwrap_recovery_block(secret, blocks[b], keys[b]) : bd_unwrap_key_block(secret, blocks[b], keys[b]);
        if (rc == -1) { s = BD_ERR_NOMEM; goto done; }
        opened[b] = rc == 0;
        any_open |= rc == 0;
    }
    for (int i = 0; i < n; i++)
        if (p[i].block >= 0 && opened[p[i].block]) p[i].open = 1, c[i].locked = 0;
    out->wrong_secret = secret && out->encrypted && !any_open;

    int top = last_head(p, c, n, 0), best = last_head(p, c, n, 1);
    if (top < 0) goto done;
    if (!p[top].open && !any_open) {
        /* The newest waits for the secret. */
        out->need_secret = !secret;
        int plain = -1;
        for (int i = 0; i < n; i++)
            if (p[i].open && !c[i].bad && is_head(p, c, n, i, 1) && (plain < 0 || p[i].h.saved_ms > p[plain].h.saved_ms)) plain = i;
        out->plain = plain;
        goto done;
    }
    if (best < 0) goto done;
    out->best = best;
    for (int i = 0; i < n; i++) {
        if (!p[i].read || c[i].bad) continue;
        int o = i == best ? BD_DBH_SAME : bd_dbh_order(&p[i].h, &p[best].h);
        c[i].line = o == BD_DBH_NEWER ? 2 : o == BD_DBH_APART ? 0 : 1;
        if (high < 0 || p[i].h.number > p[high].h.number) high = i;
    }
    /* The one saved last does not open with what was given. */
    if (!p[top].open) out->newer_locked = top;
    /* The other lines, each by its newest. */
    for (int i = 0; i < n; i++)
        if (c[i].line == 0 && is_head(p, c, n, i, 0)) {
            c[i].other_line = 1;
            out->other_lines++;
        }
    out->switched = high >= 0 && high != best && c[high].line == 0 && p[high].h.number > p[best].h.number;
done:
    if (keys) bd_wipe(keys, (size_t)n * 32);
    free(keys);
    free(p);
    free(blocks);
    free(opened);
    return s;
}

int bd_copy_later(const bd_copy_try *c, const bd_copies_pick *pick, int64_t revision, int64_t saved_ms)
{
    if (c->revision == revision) return 0;
    if (pick->switched) return c->file_ms > saved_ms;
    return c->revision > revision || c->file_ms > saved_ms;
}

int bd_copies_later_bad(const bd_copy_try *c, int n, const bd_copies_pick *pick, int64_t revision, int64_t saved_ms, int *count)
{
    int lost = -1, k = 0;
    for (int i = 0; i < n; i++) {
        if (!c[i].bad || !bd_copy_later(&c[i], pick, revision, saved_ms)) continue;
        k++;
        if (lost < 0 || c[i].file_ms > c[lost].file_ms) lost = i;
    }
    if (count) *count = k;
    return lost;
}

/* ---- Recovering ------------------------------------------------------------ */

/* The errno of the write at the destination that failed in the last
 * recovery; 0 when it was not the destination's write. */
static int g_recover_write_errno;

int bd_recover_write_failed(void) { return g_recover_write_errno; }

static bd_unlisted g_recover_unlisted;

void bd_recover_unlisted(bd_unlisted *out) { *out = g_recover_unlisted; }

/* The destination of a recovery would not take the copy: said of the
 * destination, with the system's reason, and of the copies, which are
 * fine (critique 0.23.0, U210). */
static bd_status recover_write_failed(const char *dest_path, int e)
{
    char why[160];
    g_recover_write_errno = e ? e : EIO;
    bd_open_error_say(0, g_recover_write_errno,
                      "cannot write the recovered database at %s: %s. The database copies on the drive are not damaged: recover to "
                      "a place with room that can be written",
                      dest_path, bd_io_words(g_recover_write_errno, why, sizeof(why)));
    return BD_ERR_IO;
}

/* Why nothing can be written at path; 0 when something can. */
static int write_errno(const char *path)
{
    errno = 0;
    FILE *f = bd_fopen_new(path);
    int e = errno;
    if (!f) return e ? e : EIO;
    fclose(f);
    bd_remove(path);
    return 0;
}

/* The database made at work gets its name, over nothing. */
static bd_status recover_name(const char *work, const char *dest_path)
{
    bd_stat_t st;
    int r = bd_rename_noreplace(work, dest_path), e = errno;
    if (r == 0) return BD_OK;
    if (r == -1 && bd_stat_ex(dest_path, &st) == 0) {
        bd_open_error_say(0, 0, "%s already exists", dest_path);
        return BD_ERR_EXISTS;
    }
    if (r != -1) bd_remove(dest_path); /* named, and the disk did not confirm that */
    return recover_write_failed(dest_path, e);
}

/* What a recovery that was stopped left under its working name. */
static void recover_drop_work(const char *work)
{
    static const char *const ENDS[] = {"-wal", ".lock", ".new", ""};
    for (size_t i = 0; i < sizeof(ENDS) / sizeof(ENDS[0]); i++) {
        char *p = bd_sprintf("%s%s", work, ENDS[i]);
        bd_stat_t st;
        if (p && bd_stat_ex(p, &st) == 0) bd_remove(p);
        free(p);
    }
}

bd_status bd_catalog_recover_from(const char *copy, const char *dest_path, const char *secret, int recovery, const char *lost_copy)
{
    g_recover_write_errno = 0;
    memset(&g_recover_unlisted, 0, sizeof(g_recover_unlisted));
    bd_open_error_say(0, 0, "%s", "");
    bd_stat_t st;
    if (bd_stat(dest_path, &st) == 0) {
        bd_open_error_say(0, 0, "%s already exists", dest_path);
        return BD_ERR_EXISTS;
    }
    bd_dbheader h;
    int d = bd_dbh_read(copy, &h);
    if (d != BD_DBH_OK || !(h.flags & BD_DBH_PACKED)) {
        bd_open_error_say(d != BD_DBH_CANNOT_READ && d != BD_DBH_OK && d != BD_DBH_OTHER_FORMAT, 0,
                          d == BD_DBH_CANNOT_READ    ? "cannot open %s"
                          : d == BD_DBH_OTHER_FORMAT ? "%s was made by another version of BRODALF"
                          : d == BD_DBH_OK           ? "%s is a database, not a copy of one: open it"
                                                     : "%s is damaged",
                          copy);
        return d == BD_DBH_CANNOT_READ ? BD_ERR_NOT_FOUND : BD_ERR_FORMAT;
    }
    uint8_t key[32];
    int sealed = (h.flags & BD_DBH_ENCRYPTED) != 0;
    if (sealed) {
        int rc = !secret ? -3 : recovery ? bd_unwrap_recovery_block(secret, h.recovery_block, key) : bd_unwrap_key_block(secret, h.key_block, key);
        if (rc != 0) {
            bd_open_error_say(rc == -2, 0, rc == -1 ? "not enough memory to derive the key" : rc == -2 ? "%s: " BD_KEY_BLOCK_BAD : "the copy %s does not open with that", copy);
            return rc == -1 ? BD_ERR_NOMEM : rc == -2 ? BD_ERR_FORMAT : BD_ERR_PASSPHRASE;
        }
    }
    /* A copy in plain may be of a database with encrypted copies of files. */
    int have = sealed;
    if (!sealed && secret) have = (recovery ? bd_unwrap_recovery_block(secret, h.recovery_block, key) : bd_unwrap_key_block(secret, h.key_block, key)) == 0;
    bd_status s = BD_OK;
    /* The folder it goes in may not exist yet. */
    char *dir = bd_strdup(dest_path);
    int64_t free_bytes = -1, total = 0, need = ((int64_t)h.n_pages + h.n_pages / 100 + 16) * 4096 + ((int64_t)1 << 20);
    if (dir) {
        char *slash = strrchr(dir, '/'), *back = strrchr(dir, '\\');
        if (back && (!slash || back > slash)) slash = back;
        if (slash && slash > dir) { char was = *slash; *slash = '\0'; bd_mkdirs(dir); *slash = was; }
        if (slash) slash[1] = '\0';
        else snprintf(dir, strlen(dir) + 1, ".");
        /* A disk without room for it is said to be full before anything is
         * written there (U210). */
        if (bd_disk_space(dir, &total, &free_bytes) != 0) free_bytes = -1;
        free(dir);
    }
    if (free_bytes >= 0 && free_bytes < need) {
        char a[32], b[32];
        bd_size_text(need, a, sizeof(a));
        bd_size_text(free_bytes, b, sizeof(b));
        g_recover_write_errno = ENOSPC;
        bd_open_error_say(0, ENOSPC,
                          "cannot write the recovered database at %s: it needs about %s free there, and only %s is. The database "
                          "copies on the drive are not damaged: recover to a place with room",
                          dest_path, a, b);
        s = BD_ERR_IO;
    }
    bd_pf_report rep;
    /* It is made whole under another name, and says there that it goes on as
     * a line of its own and that the files here may be older than it. With
     * its name it has all that: a stop, or a power cut, leaves nothing that
     * takes old files for the newest ones. */
    char *work = bd_sprintf("%s.new", dest_path);
    if (!work) s = BD_ERR_NOMEM;
    if (s == BD_OK) {
        recover_drop_work(work);
        int rc = bd_pf_unpack(copy, sealed ? key : NULL, work, &rep);
        int of_copy = strncmp(rep.text, "the copy", 8) == 0;
        if (rc == BD_PF_EXISTS) {
            bd_open_error_say(0, 0, "%s already exists", dest_path);
            s = BD_ERR_EXISTS;
        } else if (rc == BD_PF_FULL) {
            s = recover_write_failed(dest_path, ENOSPC);
        } else if ((rc == BD_PF_IO || rc == BD_PF_NO_ACCESS) && !of_copy) {
            s = recover_write_failed(dest_path, write_errno(dest_path));
        } else if (rc != BD_PF_OK) {
            bd_open_error_say(rc == BD_PF_DAMAGED, 0, rc == BD_PF_DAMAGED ? "%s is damaged: %s" : "cannot read %s: %s", copy, rep.text);
            s = rc == BD_PF_NOMEM ? BD_ERR_NOMEM : rc == BD_PF_DAMAGED ? BD_ERR_FORMAT : BD_ERR_IO;
        }
    }
    if (s == BD_OK) {
        s = bd_catalog_recovered(work, sealed ? key : NULL, copy, have ? key : NULL, lost_copy, &g_recover_unlisted);
        if (s != BD_OK) {
            int e = bd_open_failed_on_disk();
            if (e) s = recover_write_failed(dest_path, e);
        } else s = recover_name(work, dest_path);
        if (s != BD_OK) recover_drop_work(work);
    }
    free(work);
    bd_wipe(key, sizeof(key));
    return s;
}

bd_status bd_catalog_recover_with(const char *copy, const char *dest_path, const char *secret, int recovery)
{
    return bd_catalog_recover_from(copy, dest_path, secret, recovery, NULL);
}

bd_status bd_catalog_recover(const char *copy, const char *dest_path) { return bd_catalog_recover_with(copy, dest_path, NULL, 0); }
