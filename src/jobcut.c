/* Jobs cut short: "<catalog file>.job".
 *
 * While a job that writes or marks runs on a catalog (a backup, a restore,
 * a check, a read back, compressing or uncompressing a drive, the drive
 * test; not a scan, which a later scan simply does again), a small text
 * file beside the catalog file names it. It is written as the job starts,
 * to a temp file that is flushed and then renamed into place (a rename that
 * lasts), rewritten as each of several jobs at once ends, and removed when
 * the last one ends, however it ended. Found when the catalog opens, it
 * says a job was cut short: a power cut, a crash, a forced shutdown or the
 * program being ended, as nothing else leaves it there.
 *
 * The file, UTF-8 text, lines ending in "\n":
 *
 *   BRODALF jobs running, format 1
 *   catalog<TAB><catalog id>
 *   job<TAB><started, ms since 1970><TAB><kind><TAB><drive id><TAB><drive name><TAB><detail>
 *   ...
 *
 * one job line for each job, in the order they started; kind is "backup",
 * "restore", "check", "read back", "compress", "uncompress" or "drive
 * test"; drive id and name are empty for a job without a drive (a
 * restore), detail is where a restore writes, else empty. Beside an
 * encrypted catalog file nothing readable is written: the drive's name is
 * left empty (its ID finds it once the catalog is open), and the folder is
 * "sealed:" and the text sealed with the master key (critique 0.26.0, 75).
 * In each field a
 * backslash, tab, line feed and carriage return are written \\, \t, \n and
 * \r. A reader takes the job lines it can read and leaves out other lines,
 * and fields after the sixth, so later formats can add some. A marker that
 * names another catalog (one that was at this path before) is left out.
 *
 * Jobs a marker said were cut short are kept with the catalog until
 * bd_catalog_job_cut_seen, and written with the jobs running into every
 * marker until then, so a job that starts before the person is told does
 * not wipe them out. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>

#define MARKER_HEAD "BRODALF jobs running, format "
#define MARKER_FORMAT 1
/* No marker BRODALF writes comes near this; a bigger file is not one. */
#define MARKER_MAX (1024 * 1024)

struct bd_job_running {
    int64_t id;
    bd_job_cut job;
};

static void jobs_lock(bd_catalog *cat)
{
    if (cat->jobs_lock) bd_mutex_lock(cat->jobs_lock);
}

static void jobs_unlock(bd_catalog *cat)
{
    if (cat->jobs_lock) bd_mutex_unlock(cat->jobs_lock);
}

/* ---- The text ----------------------------------------------------------- */

typedef struct {
    char *s;
    size_t n, cap;
    int failed;
} text;

static void put(text *t, const char *s, size_t n)
{
    if (t->failed) return;
    if (t->n + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap : 256;
        while (cap < t->n + n + 1) cap *= 2;
        char *more = realloc(t->s, cap);
        if (!more) { t->failed = 1; return; }
        t->s = more;
        t->cap = cap;
    }
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = '\0';
}

static void puts_t(text *t, const char *s)
{
    put(t, s, strlen(s));
}

static void put_field(text *t, const char *s)
{
    put(t, "\t", 1);
    for (; *s; s++) {
        switch (*s) {
        case '\\': put(t, "\\\\", 2); break;
        case '\t': put(t, "\\t", 2); break;
        case '\n': put(t, "\\n", 2); break;
        case '\r': put(t, "\\r", 2); break;
        default: put(t, s, 1);
        }
    }
}

#define SEALED "sealed:"

static void put_job(text *t, bd_catalog *cat, const bd_job_cut *j)
{
    char when[32];
    snprintf(when, sizeof(when), "%lld", (long long)j->started_ms);
    puts_t(t, "job");
    put_field(t, when);
    put_field(t, j->kind);
    put_field(t, j->media_uuid);
    put_field(t, cat->job_private ? "" : j->media_label);
    if (cat->job_private && strcmp(j->kind, "restore") == 0 && j->detail[0]) {
        char *b = bd_text_seal(cat, j->detail), *v = b ? bd_sprintf(SEALED "%s", b) : NULL;
        put_field(t, v ? v : "");
        free(v);
        free(b);
    } else {
        put_field(t, j->detail);
    }
    put(t, "\n", 1);
}

/* The marker as it is to be now: the jobs told cut short and not seen yet,
 * then the jobs running. NULL when out of memory. Under the lock. */
static char *marker_text(bd_catalog *cat, size_t *len)
{
    text t = {NULL, 0, 0, 0};
    char head[64];
    if (cat->db) cat->job_private = bd_catalog_file_encrypted(cat);
    snprintf(head, sizeof(head), MARKER_HEAD "%d\n", MARKER_FORMAT);
    puts_t(&t, head);
    puts_t(&t, "catalog");
    put_field(&t, cat->uuid);
    put(&t, "\n", 1);
    for (size_t i = 0; i < cat->n_jobs_cut; i++) put_job(&t, cat, &cat->jobs_cut[i]);
    for (size_t i = 0; i < cat->n_jobs_ended; i++) put_job(&t, cat, &cat->jobs_ended[i].job);
    for (size_t i = 0; i < cat->n_jobs_running; i++) put_job(&t, cat, &cat->jobs_running[i].job);
    if (t.failed) {
        free(t.s);
        return NULL;
    }
    *len = t.n;
    return t.s;
}

/* One field of a line, its escapes undone, into out (cut to cap). *p moves
 * past it and the tab after it. */
static void get_field(const char **p, const char *end, char *out, size_t cap)
{
    size_t n = 0;
    const char *s = *p;
    while (s < end && *s != '\t') {
        char c = *s++;
        if (c == '\\' && s < end) {
            char e = *s++;
            c = e == 't' ? '\t' : e == 'n' ? '\n' : e == 'r' ? '\r' : e;
        }
        if (n + 1 < cap) out[n++] = c;
    }
    if (cap) out[n] = '\0';
    if (s < end) s++; /* the tab */
    *p = s;
}

/* ---- The file ----------------------------------------------------------- */

/* Logged once a catalog: a marker that cannot be written or removed never
 * stops a job. */
static void note_failure(bd_catalog *cat, int removing)
{
    if (cat->job_mark_logged) return;
    cat->job_mark_logged = 1;
    if (removing == 2)
        bd_applog("left %s, which says which jobs were running, as it is: the drive it is on needs a check, and until "
                  "then BRODALF writes over and removes nothing there it did not make itself",
                  cat->job_path);
    else if (removing)
        bd_applog("cannot remove %s, which says which jobs are running: the next time the catalog opens, BRODALF says "
                  "they were cut short",
                  cat->job_path);
    else
        bd_applog("cannot write %s, which says which jobs are running: the job goes on, but if it is cut short, the next "
                  "time the catalog opens BRODALF cannot say so",
                  cat->job_path);
}

/* A job whose results wait to be saved when it ends stays named in the
 * marker until a save has them (bd_jobs_saved): a crash, a kill or a power
 * cut between the job's end and that save leaves the marker, and the next
 * open says the job was cut short, which for what was not saved it was
 * (critique 0.22.0, 7: the marker used to go before the save). Once the
 * save is done, or for a job whose results were saved before it ended or
 * that changed nothing, the marker's removal is made to last at once
 * (made_last), or a cut could bring it back and the next open say a job
 * that finished was cut short. A catalog closed with no save after the
 * job (bd_jobs_close) lets the marker go without that: a cut soon after
 * may leave it, and the next open then says the job was cut short. */
static void remove_marker(bd_catalog *cat, int made_last)
{
    bd_stat_t st;
    /* One left by an earlier run stays on a volume that needs a check: on
     * FAT and exFAT it may share its space on the disk with its temp name. */
    if (!cat->job_ours && bd_needs_check(cat->job_path) == 1) {
        if (bd_stat_ex(cat->job_path, &st) != 1) note_failure(cat, 2);
        return;
    }
    if (bd_remove(cat->job_path) != 0 && bd_stat(cat->job_path, &st) == 0) note_failure(cat, 1);
    else {
        cat->job_ours = 0;
        if (made_last) bd_removal_lasts(cat->job_path);
    }
}

/* Write the marker as it is to be now, or remove it when it names no job.
 * Under the lock. */
static void write_marker(bd_catalog *cat, int made_last)
{
    if (!cat->job_path) return;
    if (!cat->n_jobs_running && !cat->n_jobs_cut && !cat->n_jobs_ended) {
        remove_marker(cat, made_last);
        return;
    }
    size_t len = 0;
    /* On a volume that needs a check (bd_needs_check) nothing left there by
     * an earlier run is written over or replaced, the marker included (on
     * FAT and exFAT it may share its space on the disk with its temp
     * name): with one there that this process did not write, none is
     * written, and its temp file is one made new. */
    bd_stat_t st;
    int check = bd_needs_check(cat->job_path) == 1;
    if (check && !cat->job_ours && bd_stat_ex(cat->job_path, &st) != 1) {
        note_failure(cat, 2);
        return;
    }
    char *t = marker_text(cat, &len);
    char *tmp = check ? NULL : bd_sprintf("%s" BD_TMP_MARKER, cat->job_path);
    int ok = 0, renamed = 0;
    if (t && (tmp || check)) {
        /* The temp name is BRODALF's own, beside the catalog and named
         * after it: one left by a cut is replaced. */
        FILE *f = check ? bd_fopen_temp(cat->job_path, &tmp) : bd_fopen(tmp, "wb");
        if (f) {
            ok = fwrite(t, 1, len, f) == len;
            if (ok && bd_fsync(f) != 0) ok = 0;
            if (fclose(f) != 0) ok = 0;
            int rc = !ok ? -1 : check && !cat->job_ours ? bd_rename_noreplace(tmp, cat->job_path)
                                                        : bd_rename_replace(tmp, cat->job_path);
            renamed = rc == 0 || rc == -2;
            if (rc != 0) ok = 0;
            if (!ok && !renamed) bd_remove(tmp);
        }
    }
    if (renamed) cat->job_ours = 1;
    if (!ok) note_failure(cat, 0);
    free(t);
    free(tmp);
}

/* ---- What the jobs call ------------------------------------------------- */

void bd_jobs_running_add(bd_catalog *cat, int64_t job_id, const char *kind, int64_t media_id, const char *detail,
                         int64_t started_ms)
{
    /* A scan only reads and records: cut short, the next scan does it
     * again. */
    if (!cat || !kind || strcmp(kind, "scan") == 0 || strcmp(kind, "bit-rot scan") == 0) return;
    struct bd_job_running r;
    memset(&r, 0, sizeof(r));
    r.id = job_id;
    snprintf(r.job.kind, sizeof(r.job.kind), "%s", kind);
    snprintf(r.job.detail, sizeof(r.job.detail), "%s", detail ? detail : "");
    r.job.started_ms = started_ms;
    sqlite3_stmt *q;
    if (media_id && sqlite3_prepare_v2(cat->db, "SELECT uuid, label FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            const char *uuid = (const char *)sqlite3_column_text(q, 0);
            const char *label = (const char *)sqlite3_column_text(q, 1);
            snprintf(r.job.media_uuid, sizeof(r.job.media_uuid), "%s", uuid ? uuid : "");
            snprintf(r.job.media_label, sizeof(r.job.media_label), "%s", label ? label : "");
            r.job.media_id = media_id;
        }
        sqlite3_finalize(q);
    }
    jobs_lock(cat);
    struct bd_job_running *more = realloc(cat->jobs_running, (cat->n_jobs_running + 1) * sizeof(*more));
    if (more) {
        cat->jobs_running = more;
        cat->jobs_running[cat->n_jobs_running++] = r;
        write_marker(cat, 0);
    } else {
        note_failure(cat, 0);
    }
    jobs_unlock(cat);
}

/* A running job's detail, changed as it moves on (the marker rewritten):
 * a copy of the database whose copy is on the drive, and whose list of
 * newest copies is not yet, says "list" (critique 0.24.0, U206). */
void bd_jobs_running_detail(bd_catalog *cat, int64_t job_id, const char *detail)
{
    if (!cat) return;
    jobs_lock(cat);
    for (size_t i = 0; i < cat->n_jobs_running; i++) {
        if (cat->jobs_running[i].id != job_id) continue;
        snprintf(cat->jobs_running[i].job.detail, sizeof(cat->jobs_running[i].job.detail), "%s", detail ? detail : "");
        write_marker(cat, 0);
        break;
    }
    jobs_unlock(cat);
}

void bd_jobs_running_remove(bd_catalog *cat, int64_t job_id, int made_last)
{
    if (!cat) return;
    jobs_lock(cat);
    for (size_t i = 0; i < cat->n_jobs_running; i++) {
        if (cat->jobs_running[i].id != job_id) continue;
        struct bd_job_running ended = cat->jobs_running[i];
        memmove(&cat->jobs_running[i], &cat->jobs_running[i + 1], (cat->n_jobs_running - i - 1) * sizeof(cat->jobs_running[0]));
        cat->n_jobs_running--;
        /* What it did waits to be saved: it stays in the marker until then
         * (the marker, which names the same jobs, is left as it is). Out
         * of memory: it leaves the marker now, as before. */
        if (!made_last && cat->job_path) {
            struct bd_job_running *more = realloc(cat->jobs_ended, (cat->n_jobs_ended + 1) * sizeof(*more));
            if (more) {
                cat->jobs_ended = more;
                cat->jobs_ended[cat->n_jobs_ended++] = ended;
                break;
            }
        }
        write_marker(cat, made_last);
        break;
    }
    jobs_unlock(cat);
}

size_t bd_jobs_ended(bd_catalog *cat)
{
    if (!cat) return 0;
    jobs_lock(cat);
    size_t n = cat->n_jobs_ended;
    jobs_unlock(cat);
    return n;
}

void bd_jobs_saved(bd_catalog *cat, size_t ended)
{
    if (!cat || !ended) return;
    jobs_lock(cat);
    if (ended > cat->n_jobs_ended) ended = cat->n_jobs_ended;
    if (ended) {
        memmove(&cat->jobs_ended[0], &cat->jobs_ended[ended], (cat->n_jobs_ended - ended) * sizeof(cat->jobs_ended[0]));
        cat->n_jobs_ended -= ended;
        write_marker(cat, 1);
    }
    jobs_unlock(cat);
}

void bd_jobs_close(bd_catalog *cat)
{
    if (!cat) return;
    jobs_lock(cat);
    if (cat->n_jobs_ended) {
        cat->n_jobs_ended = 0;
        write_marker(cat, 0);
    }
    jobs_unlock(cat);
}

/* The drive's name now, for a marker that leaves it out. */
static void label_by_id(bd_catalog *cat, int64_t media_id, char *out, size_t cap)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, "SELECT label FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0)) snprintf(out, cap, "%s", (const char *)sqlite3_column_text(q, 0));
    sqlite3_finalize(q);
}

void bd_jobs_read(bd_catalog *cat)
{
    if (!cat || !cat->job_path) return;
    FILE *f = bd_fopen(cat->job_path, "rb");
    if (!f) return;
    char *buf = malloc(MARKER_MAX + 1);
    size_t n = buf ? fread(buf, 1, MARKER_MAX + 1, f) : 0;
    fclose(f);
    if (!buf || n > MARKER_MAX) {
        free(buf);
        return;
    }
    buf[n] = '\0';
    const char *p = buf, *end = buf + n;
    bd_job_cut *found = NULL;
    size_t nfound = 0;
    int ours = strncmp(buf, MARKER_HEAD, strlen(MARKER_HEAD)) == 0;
    while (ours && p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        if (!nl) break; /* a line cut short is not read */
        /* A line ended "\r\n" (the file written or edited as text on
         * Windows) reads the same: a field's own \r is written "\\r". */
        const char *eol = nl > p && nl[-1] == '\r' ? nl - 1 : nl;
        const char *q = p;
        char tag[16];
        get_field(&q, eol, tag, sizeof(tag));
        if (strcmp(tag, "catalog") == 0) {
            char id[64];
            get_field(&q, eol, id, sizeof(id));
            if (strcmp(id, cat->uuid) != 0) ours = 0; /* another catalog's, once at this path */
        } else if (strcmp(tag, "job") == 0) {
            bd_job_cut j;
            char when[32];
            memset(&j, 0, sizeof(j));
            get_field(&q, eol, when, sizeof(when));
            get_field(&q, eol, j.kind, sizeof(j.kind));
            get_field(&q, eol, j.media_uuid, sizeof(j.media_uuid));
            get_field(&q, eol, j.media_label, sizeof(j.media_label));
            char wide[2 * sizeof(j.detail) + 128];
            get_field(&q, eol, wide, sizeof(wide));
            if (strncmp(wide, SEALED, strlen(SEALED)) == 0) bd_text_unseal(cat, wide + strlen(SEALED), j.detail, sizeof(j.detail));
            else snprintf(j.detail, sizeof(j.detail), "%.*s", (int)sizeof(j.detail) - 1, wide);
            j.started_ms = strtoll(when, NULL, 10);
            /* The drive by its ID, which a name shared or changed since
             * does not mislead. */
            if (j.media_uuid[0]) j.media_id = bd_media_id_for_uuid(cat, j.media_uuid);
            if (j.media_id && !j.media_label[0]) label_by_id(cat, j.media_id, j.media_label, sizeof(j.media_label));
            bd_job_cut *more = j.kind[0] ? realloc(found, (nfound + 1) * sizeof(*more)) : NULL;
            if (more) {
                found = more;
                found[nfound++] = j;
            }
        }
        p = nl + 1;
    }
    free(buf);
    if (!ours) nfound = 0;
    jobs_lock(cat);
    free(cat->jobs_cut);
    cat->jobs_cut = nfound ? found : NULL;
    cat->n_jobs_cut = nfound;
    if (!nfound) free(found);
    jobs_unlock(cat);
}

void bd_jobs_free(bd_catalog *cat)
{
    free(cat->jobs_running);
    free(cat->jobs_ended);
    free(cat->jobs_cut);
    cat->jobs_running = NULL;
    cat->jobs_ended = NULL;
    cat->jobs_cut = NULL;
    cat->n_jobs_running = cat->n_jobs_cut = cat->n_jobs_ended = 0;
    if (cat->jobs_lock) bd_mutex_free(cat->jobs_lock);
    cat->jobs_lock = NULL;
    free(cat->job_path);
    cat->job_path = NULL;
}

/* ---- Public ------------------------------------------------------------- */

int bd_catalog_job_cut(bd_catalog *cat, bd_job_cut *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!cat) return 0;
    jobs_lock(cat);
    int found = cat->n_jobs_cut > 0;
    if (found && out) {
        *out = cat->jobs_cut[0];
        out->count = (int)cat->n_jobs_cut;
    }
    jobs_unlock(cat);
    return found;
}

int bd_catalog_job_cut_at(bd_catalog *cat, int i, bd_job_cut *out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!cat || i < 0) return 0;
    jobs_lock(cat);
    int found = (size_t)i < cat->n_jobs_cut;
    if (found && out) {
        *out = cat->jobs_cut[i];
        out->count = (int)cat->n_jobs_cut;
    }
    jobs_unlock(cat);
    return found;
}

void bd_catalog_job_cut_seen(bd_catalog *cat)
{
    if (!cat) return;
    jobs_lock(cat);
    free(cat->jobs_cut);
    cat->jobs_cut = NULL;
    cat->n_jobs_cut = 0;
    write_marker(cat, 0);
    jobs_unlock(cat);
}
