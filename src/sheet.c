/* The recovery sheet: one self-contained HTML page to print and keep away
 * from the PC. It lists the backup drives (name, where kept, size, free
 * space, which backup roots they hold and how many files, last backup),
 * the backup roots, what to do when the catalog file is lost, and for an encrypted
 * catalog the recovery key it is given. Nothing is fetched: no scripts, no
 * images, no links. The passphrase is never written. */
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static void put_html(FILE *f, const char *s)
{
    for (; s && *s; s++) {
        switch (*s) {
        case '&': fputs("&amp;", f); break;
        case '<': fputs("&lt;", f); break;
        case '>': fputs("&gt;", f); break;
        case '"': fputs("&quot;", f); break;
        case '\'': fputs("&#39;", f); break;
        default: fputc(*s, f);
        }
    }
}

/* A piece of the sheet's words in the window app's language, when it
 * writes the sheet (full pass 0.23.0, U45). */
#define W(s) bd_words((s), NULL, 0)

#ifdef _WIN32
#define SEP_STR "\\"
#else
#define SEP_STR "/"
#endif

static void put_bytes(FILE *f, int64_t b)
{
    /* As BRODALF shows sizes everywhere else (UX review D), in the window
     * app's language when it writes the sheet (critique 0.25.0, W27). */
    char t[64];
    bd_size_words(b, t, sizeof(t));
    put_html(f, t);
}

static void put_time(FILE *f, int64_t ms)
{
    if (ms <= 0) { fputs(W("never"), f); return; }
    char t[64];
    bd_time_words(ms, t, sizeof(t));
    if (t[0]) put_html(f, t);
    else fputs(W("unknown"), f);
}

/* A count, with the thousands separator of the window app's language. */
static void put_count(FILE *f, int64_t n)
{
    char t[64];
    bd_count_words(n, t, sizeof(t));
    put_html(f, t);
}

static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

typedef struct {
    FILE *f;
    sqlite3_stmt *held, *last;
    int rows;
    bd_catalog *key_cat; /* set when the sheet holds a new recovery key */
    int key_new;         /* ... one not kept in the database yet: no drive has it */
    bd_catalog *cat;     /* the database the sheet is for */
} sheet_ctx;

static int drive_row(void *ctx, const bd_media_info *m)
{
    sheet_ctx *c = ctx;
    FILE *f = c->f;
    c->rows++;
    fputs("<tr><td><b>", f);
    put_html(f, m->label);
    fputs("</b>", f);
    if (m->encrypted) {
        fputs("<br><small>", f);
        fputs(W("encrypted"), f);
        fputs("</small>", f);
    }
    if (m->lost_ms) {
        fputs("<br><small>", f);
        if (strcmp(m->lost_why, "broken") == 0) fputs(W("marked broken"), f);
        else if (strcmp(m->lost_why, "lost") == 0) fputs(W("marked lost"), f);
        else {
            fputs("marked ", f);
            put_html(f, m->lost_why);
        }
        fputs("</small>", f);
    }
    /* Which drives' copies of the database open with the key on this sheet:
     * the others open with the key or passphrase of when they were written,
     * until their next backup. */
    int has = c->key_cat && !c->key_new ? bd_media_copy_has_key(c->key_cat, m->media_id, 1) : -1;
    /* A new key, not kept yet: the drives plugged in now get it as soon as
     * it is (bd_catalog_new_recovery_sheet's callers copy the database to
     * them), the others at their next backup. */
    const char *key_note = c->key_cat && c->key_new ? (m->connected ? "its database copy gets this key as this sheet is made"
                                                                    : "its database copy does not have this key yet: back up to it once")
                         : has == 1 ? "its database copy has this key"
                         : has == 0 ? "its database copy does not have this key yet: back up to it once"
                                    : NULL;
    if (key_note) {
        fputs("<br><small>", f);
        fputs(W(key_note), f);
        fputs("</small>", f);
    }
    /* Changed since its last backup: with only the newest passphrase kept,
     * this drive would not open. One plugged in as a new key is made gets a
     * new copy at once. */
    if (!m->lost_ms && !(c->key_cat && c->key_new && m->connected) && bd_media_opens_with_earlier(c->cat, m->media_id, 0)) {
        fputs("<br><small><b>", f);
        fputs(W("what is encrypted on it opens only with the earlier passphrase until its next backup: keep both passphrases until then"), f);
        fputs("</b></small>", f);
    }
    /* The same for the key, on a sheet that says nothing of it above. */
    if (!m->lost_ms && !key_note && bd_media_opens_with_earlier(c->cat, m->media_id, 1)) {
        fputs("<br><small><b>", f);
        fputs(W("the newest recovery key does not open what is encrypted on it until its next backup: keep the sheet from before until then"), f);
        fputs("</b></small>", f);
    }
    fputs("</td><td>", f);
    if (m->location && *m->location) put_html(f, m->location);
    else {
        fputs("<i>", f);
        fputs(W("not set"), f);
        fputs("</i>", f);
    }
    fputs("</td><td>", f);
    /* An extra place with a size limit: the limit and the room left under
     * it, not its whole disk (critique 0.25.0, W27). */
    bd_place_status ps;
    int limited = m->secondary && m->limit_bytes > 0 && c->cat &&
                  bd_place_status_get(c->cat, m->media_id, &ps) == BD_OK && ps.limit_bytes > 0;
    if (limited) {
        put_bytes(f, ps.limit_bytes);
        fputs("<br><small>", f);
        fputs(W("the size limit you set"), f);
        fputs("</small>", f);
    } else if (m->total_bytes > 0)
        put_bytes(f, m->total_bytes);
    else
        fputs(W("unknown"), f);
    fputs("</td><td>", f);
    if (limited) {
        int64_t left = ps.limit_bytes > ps.used_bytes ? ps.limit_bytes - ps.used_bytes : 0;
        if (m->space_ms > 0 && m->free_bytes < left) left = m->free_bytes;
        put_bytes(f, left);
        fputs("<br><small>", f);
        fputs(W("left under the limit"), f);
        fputs("</small>", f);
    } else if (m->space_ms > 0) {
        put_bytes(f, m->free_bytes);
        fputs("<br><small>", f);
        fputs(W("on"), f);
        fputs(" ", f);
        put_time(f, m->space_ms);
        fputs("</small>", f);
    } else {
        fputs(W("unknown"), f);
    }
    fputs("</td><td>", f);
    int any = 0;
    if (c->held) {
        sqlite3_reset(c->held);
        sqlite3_bind_int64(c->held, 1, m->media_id);
        while (bd_row(c->cat, c->held)) {
            if (any++) fputs("<br>", f);
            put_html(f, (const char *)sqlite3_column_text(c->held, 0));
            int64_t n = sqlite3_column_int64(c->held, 1);
            fputs(": ", f);
            put_count(f, n);
            fputs(" ", f);
            fputs(bd_words("file", "files", n), f);
            fputs(" (", f);
            put_bytes(f, sqlite3_column_int64(c->held, 2));
            fputs(")", f);
        }
    }
    if (!any) {
        fputs("<i>", f);
        fputs(W("nothing yet"), f);
        fputs("</i>", f);
    }
    fputs("</td><td>", f);
    int64_t last = 0;
    if (c->last) {
        sqlite3_reset(c->last);
        sqlite3_bind_int64(c->last, 1, m->media_id);
        if (sqlite3_step(c->last) == SQLITE_ROW) last = sqlite3_column_int64(c->last, 0);
    }
    put_time(f, last);
    fputs("</td></tr>\n", f);
    return 0;
}

static int source_row(void *ctx, const bd_source_info *s)
{
    sheet_ctx *c = ctx;
    FILE *f = c->f;
    c->rows++;
    fputs("<tr><td><b>", f);
    put_html(f, s->name);
    fputs("</b></td><td>", f);
    put_html(f, s->path);
    fputs("</td><td>", f);
    put_count(f, s->files_total);
    fputs("</td><td>", f);
    put_bytes(f, s->bytes_total);
    fputs("</td></tr>\n", f);
    return 0;
}

static const char STYLE[] =
    "body{font-family:\"Segoe UI\",Arial,sans-serif;color:#111;background:#fff;margin:24px auto;max-width:900px;"
    "padding:0 16px;font-size:14px;line-height:1.4}"
    "h1{font-size:24px;margin:0 0 4px}h2{font-size:17px;margin:24px 0 8px;border-bottom:1px solid #999}"
    ".meta{color:#444;margin:0}table{border-collapse:collapse;width:100%}"
    "th,td{border:1px solid #999;padding:6px 8px;text-align:left;vertical-align:top}th{background:#eee}"
    "small{color:#444}.key{font-family:Consolas,\"Courier New\",monospace;font-size:22px;letter-spacing:1px;"
    "border:2px solid #111;padding:10px 14px;display:inline-block;margin:4px 0}"
    ".foot{color:#666;font-size:12px;margin-top:24px}"
    "@media print{body{margin:0;max-width:none}h2{break-after:avoid}tr{break-inside:avoid}}";

#define SHEET_TMP_MAX 100

static char *sheet_tmp_name(const char *path, int n)
{
    return bd_temp_name(path, n);
}

/* A sheet starts with these two, its language's code between them (U45). */
#define SHEET_START "<!DOCTYPE html>\n<html lang=\""
#define SHEET_HEAD "\"><head><meta charset=\"utf-8\">"

/* 1 when the file at path starts as every sheet does: one BRODALF wrote,
 * never someone's own file that happens to have such a name. */
static int is_sheet_file(const char *path)
{
    FILE *f = bd_fopen_own(path);
    if (!f) return 0;
    char head[sizeof(SHEET_START) + 16 + sizeof(SHEET_HEAD)];
    size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    if (n < sizeof(SHEET_START) - 1 || memcmp(head, SHEET_START, sizeof(SHEET_START) - 1) != 0) return 0;
    size_t at = sizeof(SHEET_START) - 1;
    while (at < n && at < sizeof(SHEET_START) - 1 + 16 &&
           ((head[at] >= 'a' && head[at] <= 'z') || (head[at] >= 'A' && head[at] <= 'Z') || head[at] == '-'))
        at++;
    return at > sizeof(SHEET_START) - 1 && n - at >= sizeof(SHEET_HEAD) - 1 && memcmp(head + at, SHEET_HEAD, sizeof(SHEET_HEAD) - 1) == 0;
}

/* ---- Temporary sheets under other names (U208) ----------------------------
 *
 * A write cut short leaves its temporary sheet beside the name it was for.
 * A sheet made later under another name would never see it, so the
 * temporary sheets are noted, "<database ID>\t<full path>" a line, in
 * recovery-sheets.txt in the state folder, as each is made (and as a scan
 * finds one). A sheet made with the database's key on it removes those of
 * that database holding the same key, or no key: they hold nothing the
 * new sheet does not. One holding another key is kept: an earlier key may
 * still open the database copies on the drives. */

#define SHEET_LIST_FILE "recovery-sheets.txt"
#define SHEET_LIST_MAX 64
#define SHEET_READ_MAX (1024 * 1024)

typedef struct {
    char *line[SHEET_LIST_MAX];
    int n;
} sheet_list;

static void sheet_list_load(const char *file, sheet_list *l)
{
    l->n = 0;
    FILE *f = bd_fopen_own(file);
    if (!f) return;
    char buf[4200];
    while (l->n < SHEET_LIST_MAX && fgets(buf, sizeof(buf), f)) {
        buf[strcspn(buf, "\r\n")] = 0;
        if (strchr(buf, '\t') && (l->line[l->n] = bd_strdup(buf)) != NULL) l->n++;
    }
    fclose(f);
}

/* Written through a temp file, and removed when it is empty. */
static void sheet_list_save(const char *file, sheet_list *l)
{
    if (!l->n) {
        bd_remove(file);
    } else {
        char *tmp = bd_sprintf("%s" BD_TMP_MARKER, file);
        FILE *f = tmp ? bd_fopen(tmp, "wb") : NULL;
        if (f) {
            int ok = 1;
            for (int i = 0; i < l->n; i++)
                if (fprintf(f, "%s\n", l->line[i]) < 0) ok = 0;
            if (fflush(f) != 0 || bd_fsync(f) != 0) ok = 0;
            if (fclose(f) != 0) ok = 0;
            if (!ok || bd_rename_replace(tmp, file) != 0) bd_remove(tmp);
        }
        free(tmp);
    }
    for (int i = 0; i < l->n; i++) free(l->line[i]);
    l->n = 0;
}

/* The path of a line, after its tab. */
static const char *sheet_line_path(const char *line) { return strchr(line, '\t') + 1; }

/* Notes the temporary sheet at tmp as cat's, dropping lines whose file is
 * gone for sure. */
static void sheet_list_add(const bd_catalog *cat, const char *tmp)
{
    char *file = bd_state_file(SHEET_LIST_FILE);
    char *full = file ? bd_full_path(tmp) : NULL;
    char *line = full ? bd_sprintf("%s\t%s", cat->uuid, full) : NULL;
    char *dir = file ? bd_strdup(file) : NULL;
    char *cut = dir ? strrchr(dir, '/') : NULL;
    char *back = dir ? strrchr(dir, '\\') : NULL;
    if (back && (!cut || back > cut)) cut = back;
    if (cut) *cut = 0;
    if (line && (!cut || bd_mkdirs(dir) == 0)) {
        sheet_list l;
        sheet_list_load(file, &l);
        int k = 0, have = 0, was = l.n;
        for (int i = 0; i < l.n; i++) {
            bd_stat_t st;
            if (strcmp(l.line[i], line) == 0) have = 1;
            if (strcmp(l.line[i], line) != 0 && bd_stat_ex(sheet_line_path(l.line[i]), &st) == 1) free(l.line[i]);
            else l.line[k++] = l.line[i];
        }
        l.n = k;
        /* Already listed, and nothing gone: no write (a scan that meets the
         * same leftover each time does not rewrite the list). */
        int same = have && k == was;
        if (!have && l.n == SHEET_LIST_MAX) {
            free(l.line[0]);
            memmove(l.line, l.line + 1, (size_t)(--l.n) * sizeof(l.line[0]));
        }
        if (!have) l.line[l.n++] = line, line = NULL;
        if (!same) sheet_list_save(file, &l);
        else
            for (int i = 0; i < l.n; i++) free(l.line[i]);
    }
    free(dir);
    free(line);
    free(full);
    free(file);
}

/* Drops the lines whose file is gone for sure: a sheet that took its name,
 * or a temporary one removed. The list goes when it is empty. */
static void sheet_list_prune(void)
{
    char *file = bd_state_file(SHEET_LIST_FILE);
    bd_stat_t st;
    if (!file || bd_stat_ex(file, &st) != 0) {
        free(file);
        return;
    }
    sheet_list l;
    sheet_list_load(file, &l);
    int k = 0, n = l.n;
    for (int i = 0; i < l.n; i++) {
        if (bd_stat_ex(sheet_line_path(l.line[i]), &st) == 1) free(l.line[i]);
        else l.line[k++] = l.line[i];
    }
    l.n = k;
    if (k != n) sheet_list_save(file, &l);
    else
        for (int i = 0; i < k; i++) free(l.line[i]);
    free(file);
}

/* The key on the sheet at path: -1 not a sheet of cat's database, 0 one
 * with no key on it, 1 one with a key on it (put in key, size bytes with
 * its end). */
static int sheet_read_key(const bd_catalog *cat, const char *path, char *key, size_t size)
{
    FILE *f = bd_fopen_own(path);
    if (!f) return -1;
    char *text = malloc(SHEET_READ_MAX + 1);
    size_t n = text ? fread(text, 1, SHEET_READ_MAX, f) : 0;
    fclose(f);
    if (!text) return -1;
    text[n] = 0;
    int r = -1;
    if (n > sizeof(SHEET_START) && memcmp(text, SHEET_START, sizeof(SHEET_START) - 1) == 0 && strstr(text, cat->uuid)) {
        const char *k = strstr(text, "<p class=\"key\">");
        r = 0;
        if (k) {
            k += strlen("<p class=\"key\">");
            size_t len = strcspn(k, "<");
            /* The key's own letters, digits and dashes; else the words
             * that say there is no key. */
            int is_key = len >= 16 && len < size;
            for (size_t i = 0; i < len && is_key; i++)
                is_key = (k[i] >= 'A' && k[i] <= 'Z') || (k[i] >= 'a' && k[i] <= 'z') || (k[i] >= '0' && k[i] <= '9') || k[i] == '-';
            if (is_key) {
                memcpy(key, k, len);
                key[len] = 0;
                r = 1;
            }
        }
    }
    bd_wipe(text, n);
    free(text);
    return r;
}

/* What the sheet at path holds: -1 not a sheet of cat's database, 0 one
 * with no key on it, 1 one with key on it, 2 one with another key. */
static int sheet_holds(const bd_catalog *cat, const char *path, const char *key)
{
    char got[128];
    int r = sheet_read_key(cat, path, got, sizeof(got));
    if (r == 1 && !(key && strcmp(got, key) == 0)) r = 2;
    bd_wipe(got, sizeof(got));
    return r;
}

/* Removes cat's noted temporary sheets that hold key, or no key: a sheet
 * with key on it is at its name now. */
static void remove_noted_leftovers(const bd_catalog *cat, const char *key)
{
    char *file = bd_state_file(SHEET_LIST_FILE);
    if (!file) return;
    sheet_list l;
    sheet_list_load(file, &l);
    size_t ul = strlen(cat->uuid);
    int k = 0;
    for (int i = 0; i < l.n; i++) {
        const char *p = sheet_line_path(l.line[i]);
        bd_stat_t st;
        int gone = bd_stat_ex(p, &st) == 1;
        if (!gone && strncmp(l.line[i], cat->uuid, ul) == 0 && l.line[i][ul] == '\t') {
            size_t pl = strlen(p), ml = sizeof(BD_TMP_MARKER) - 1;
            int h = pl > ml && strcmp(p + pl - ml, BD_TMP_MARKER) == 0 ? sheet_holds(cat, p, key) : -1;
            if ((h == 0 || h == 1) && bd_remove(p) == 0) gone = 1;
            else if (h < 0) gone = 1; /* no longer a sheet of this database's: not BRODALF's to touch */
        }
        if (gone) free(l.line[i]);
        else l.line[k++] = l.line[i];
    }
    l.n = k;
    sheet_list_save(file, &l);
    free(file);
}

int bd_sheet_leftover(bd_catalog *cat, const char *path)
{
    size_t n = path ? strlen(path) : 0, m = sizeof(BD_TMP_MARKER) - 1;
    if (n <= m || strcmp(path + n - m, BD_TMP_MARKER) != 0 || !is_sheet_file(path)) return 0;
    if (cat && sheet_holds(cat, path, NULL) >= 0) sheet_list_add(cat, path);
    return 1;
}

/* BRODALF's own temporary sheets beside path, left by a write cut short (a
 * power cut, a closed console): each may hold a recovery key, and inside a
 * backup root a scan would take it for a file to back up (full pass
 * 0.23.0, U208). They go only once a sheet holding the database's key is
 * at path: a new key's sheet left under its temporary name by a cut after
 * the database was saved with that key is the only sheet that opens it,
 * so it must outlast the next try until that try's own key is saved. */
static void remove_sheet_leftovers(const char *path)
{
    for (int n = 0; n < SHEET_TMP_MAX; n++) {
        char *tmp = sheet_tmp_name(path, n);
        if (!tmp) return;
        if (is_sheet_file(tmp)) bd_remove(tmp);
        free(tmp);
    }
}

/* Put a sheet written whole under tmp at path: over a file there, unless
 * path is on a drive that needs a check. 0, -2 when it has its name but
 * the disk did not confirm it, or -1. */
static int place_sheet(const char *tmp, const char *path)
{
    return bd_needs_check(path) == 1 ? bd_rename_noreplace(tmp, path) : bd_rename_replace(tmp, path);
}

/* The sheet is written whole to a file of its own beside path,
 * "<path>.brodalf-tmp" (or "<path>.1.brodalf-tmp" and on when a file has
 * that name: never one already there), flushed to the disk, and only then
 * renamed over path. A power cut or a crash part way leaves path as it was
 * (a sheet printed before, or nothing), never half a sheet, and a sheet
 * that could not be written whole is never there. With staged, it is not
 * renamed: *staged gets its name (bd_recovery_sheet_place). */
static bd_status write_sheet(bd_catalog *cat, const char *path, const char *recovery_key, int key_new, char **staged)
{
    /* On a drive that needs a check (bd_needs_check) nothing there is
     * replaced: on FAT and exFAT the file at path may share its space on
     * the disk with another name, which replacing it would spoil. */
    bd_stat_t pst;
    int check = bd_needs_check(path) == 1;
    if (check && bd_stat_ex(path, &pst) != 1)
        return bd_fail(cat, BD_ERR_IO,
                       "%s is on a drive that needs a check, so BRODALF does not write over it: choose another name or "
                       "place, or check the drive first (File Explorer: right-click it, Properties, Tools, Check)",
                       path);
    char *tmp = NULL;
    FILE *f = NULL;
    for (int n = 0; n < SHEET_TMP_MAX && !f; n++) {
        free(tmp);
        tmp = sheet_tmp_name(path, n);
        if (!tmp) return bd_fail(cat, BD_ERR_NOMEM, "out of memory");
        errno = 0;
        f = bd_fopen_new(tmp);
        if (!f && errno != EEXIST) break;
    }
    if (!f) {
        free(tmp);
        return bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    }
    /* Noted before anything is in it: a write cut short leaves it where a
     * sheet made under another name finds it (U208). */
    sheet_list_add(cat, tmp);
    sheet_ctx c = {f, NULL, NULL, 0, recovery_key && *recovery_key && bd_catalog_has_passphrase(cat) ? cat : NULL, key_new, cat};
    sqlite3_prepare_v2(cat->db,
                       "SELECT s.name, COUNT(*), COALESCE(SUM(v.size),0) FROM copies k"
                       " JOIN versions v ON v.id=k.version_id JOIN nodes n ON n.id=v.node_id JOIN sources s ON s.id=n.source_id"
                       " WHERE k.media_id=? AND k.state='ok' AND n.deleted=0 AND n.current_version_id=v.id"
                       " GROUP BY s.id ORDER BY s.name COLLATE NOCASE",
                       -1, &c.held, NULL);
    sqlite3_prepare_v2(cat->db, "SELECT finished_ms FROM jobs WHERE media_id=? AND kind='backup' AND finished_ms IS NOT NULL ORDER BY id DESC LIMIT 1",
                       -1, &c.last, NULL);

    fputs(SHEET_START, f);
    fputs(bd_words_lang(), f);
    fputs(SHEET_HEAD "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><title>", f);
    fputs(W("BRODALF recovery sheet"), f);
    fputs("</title><style>", f);
    fputs(STYLE, f);
    fputs("</style></head><body>\n<h1>", f);
    fputs(W("BRODALF recovery sheet"), f);
    fputs("</h1>\n<p class=\"meta\">", f);
    fputs(W("Database"), f);
    fputs(" <b>", f);
    put_html(f, base_name(cat->path));
    fputs("</b>, ", f);
    fputs(W("kept at"), f);
    fputs(" ", f);
    /* The whole path: the one given on a command line may be relative,
     * which says nothing on paper (UX review D). */
    char *full = bd_full_path(cat->path);
    put_html(f, full ? full : cat->path);
    free(full);
    fputs("<br>", f);
    fputs(W("Database ID"), f);
    fputs(" ", f);
    put_html(f, cat->uuid);
    fputs(". ", f);
    fputs(W("Printed"), f);
    fputs(" ", f);
    put_time(f, bd_now_ms());
    fputs(".</p>\n", f);

    int encrypted = bd_catalog_has_passphrase(cat);
    fputs("<h2>", f);
    fputs(W("If the database file is lost"), f);
    fputs("</h2>\n<ol><li>", f);
    fputs(W("Install BRODALF on any computer: BRODALF"), f);
    fputs(" ", f);
    put_html(f, bd_version());
    fputs(" ", f);
    fputs(W("or newer, from"), f);
    fputs(" https://github.com/Phawx/BRODALF/releases</li><li>", f);
    fputs(W("Plug in one of the drives below. The one backed up to most recently is best."), f);
    fputs("</li><li>", f);
    fputs(W("On Windows, start BRODALF and choose <b>File &gt; Recover the database from a backup drive...</b> (in German "
          "<b>Datei &gt; Datenbank von einem Sicherungslaufwerk zur&uuml;ckholen...</b>, in Spanish <b>Archivo &gt; Recuperar "
          "la base de datos de una unidad de copia de seguridad...</b>). It copies the "
          "database from the drive, then finds your files on every drive you plug in. On any computer, the command "
          "line does the same: <b>brodalf-cli recover &lt;the drive's folder&gt; &lt;new database file&gt;</b>, then "
          "<b>brodalf-cli restore &lt;new database file&gt; &lt;folder to restore to&gt; --drive &lt;the drive's folder&gt;</b>."),
          f);
    fputs("</li>", f);
    if (encrypted) {
        fputs("<li>", f);
        int has_key = bd_catalog_has_recovery_key(cat) && !bd_catalog_recovery_key_unshown(cat);
        fputs(W(recovery_key && *recovery_key
                    ? "When it asks for the passphrase, type it, or choose <b>Use the recovery key</b> and type the key below."
                : has_key ? "When it asks for the passphrase, type it, or choose <b>Use the recovery key</b> and type the key from the "
                            "sheet printed when the key was made. This sheet does not have it."
                          : "When it asks for the passphrase, type it. There is no recovery key that opens it instead."),
              f);
        fputs("</li>", f);
    }
    fputs("<li>", f);
    fputs(W("BRODALF looks for each backup root by its files. One it does not find you can restore with <b>Restore</b>, or "
            "point at where it is now with <b>Change where a backup root is...</b>"),
          f);
    fputs("</li></ol>\n<p>", f);
    fputs(W("Without BRODALF: a drive that is not encrypted holds your files as plain files and folders, in"), f);
    fputs(" <b>BRODALF" SEP_STR, f);
    put_html(f, cat->uuid);
    fputs("</b> ", f);
    fputs(W("on the drive, one folder per backup root. Those folders hold the first copy made of each file:"), f);
    fputs("</p>\n<ul><li>", f);
    fputs(W("Newer versions of a file that changed are in the <b>.versions</b> folder there, named like report.v3.docx."), f);
    fputs("</li><li>", f);
    fputs(W("A file that was moved or renamed keeps its old name on the drive."), f);
    fputs("</li><li>", f);
    fputs(W("Files deleted from this PC are still there, mixed in with the rest."), f);
    fputs("</li><li>", f);
    fputs(W("A copy ending in <b>.bdenc</b> is sealed: only BRODALF can open it, with the passphrase or the recovery key."), f);
    fputs("</li></ul>\n<p>", f);
    fputs(W("So copy the folders off as they are, then open the list next to them with the highest number that is "
            "not above that of the newest copy of the database there: <b>newest-copies-r&lt;number&gt;.txt</b> beside "
            "<b>catalog-r&lt;number&gt;.brodalf</b> (a backup writes a new list only when what it says changed). It "
            "names every file whose newest copy on that drive is somewhere else, and where that copy is: take that copy "
            "instead. <b>checksums-r&lt;number&gt;.txt</b>, the one with the highest number in the same way, has the "
            "checksum of every copy that is not sealed: <b>b3sum --check checksums-r&lt;number&gt;.txt</b>, run in that "
            "folder, checks them."),
          f);
    fputs("</p>\n<p>", f);
#ifdef _WIN32
    fputs(W("An encrypted drive, or one that hides names, can be read only with BRODALF. Every drive keeps a copy of "
            "BRODALF itself in its <b>BRODALF</b> folder, named for its version: <b>brodalf-&lt;version&gt;.exe</b> and "
            "<b>brodalf-cli-&lt;version&gt;.exe</b>. Run one of them from the drive, or copy it to any Windows PC, to "
            "recover the database and restore without installing anything."),
          f);
#else
    /* Not the window app's: in English. */
    fputs("An encrypted drive, or one that hides names, can be read only with BRODALF. Every drive keeps a copy of "
          "BRODALF itself in its <b>BRODALF</b> folder, named for its version: <b>brodalf-cli-&lt;version&gt;</b>, as "
          "built for the computer that printed this sheet. Run it from the drive, or copy it to a computer like that "
          "one, to recover the database and restore without installing anything; on another kind of computer, install "
          "BRODALF as in step 1.",
          f);
#endif
    fputs("</p>\n", f);

    if (encrypted) {
        fputs("<h2>", f);
        fputs(W("Recovery key"), f);
        fputs("</h2>\n", f);
        if (recovery_key && *recovery_key) {
            fputs("<p class=\"key\">", f);
            put_html(f, recovery_key);
            fputs("</p>\n<p>", f);
            fputs(W("This key opens the database and every encrypted drive, like the passphrase. Anyone who has it can "
                    "read your encrypted backups, so keep this sheet somewhere safe, away from the drives and the PC."),
                  f);
            if (!bd_catalog_encrypts_any(cat)) {
                fputs(" ", f);
                fputs(W("This database has a passphrase, but nothing is encrypted yet: no drive, extra place or folder is "
                        "set to be encrypted, and neither is the database file."),
                      f);
            }
            fputs(" ", f);
            fputs(W((key_new ? bd_catalog_file_encrypted(cat) : bd_catalog_has_kept_recovery_key(cat))
                        ? "The encrypted database keeps this key too, so this sheet can be printed again with the same key. "
                          "Making a new recovery key replaces it."
                        : "Making a new recovery key replaces this key."),
                  f);
            fputs("</p>\n<p>", f);
            fputs(W("To recover with this key, use a drive whose database copy has it: the list of drives below says "
                    "which. Each drive gets one at its next backup. A copy written before this key opens with the "
                    "passphrase or key the database had then."),
                  f);
            fputs("</p>\n", f);
        } else {
            fputs("<p class=\"key\">", f);
            fputs(W("This sheet has NO recovery key on it."), f);
            fputs("</p>\n<p>", f);
            /* What it says by what is encrypted, not by the passphrase
             * alone (critique 0.25.0, W3). */
            fputs(W(bd_catalog_encrypts_any(cat)
                        ? "This database is encrypted. Without the passphrase or a recovery key the encrypted copies cannot "
                          "be read."
                        : "This database has a passphrase, but nothing is encrypted yet: no drive, extra place or folder is "
                          "set to be encrypted, and neither is the database file."),
                  f);
            fputs(" ", f);
            fputs(W(bd_catalog_recovery_key_unshown(cat)
                        ? "Its recovery key was never shown: the command that made it was cut off. Make a new recovery key "
                          "(Encryption tab: Make a new recovery key..., or <b>brodalf-cli recovery-key</b> with <b>--sheet</b>)."
                    : bd_catalog_has_recovery_key(cat)
                        ? "Its recovery key is only on the sheet printed when the key was made: keep that sheet. To print a "
                          "sheet with a key on it, make a new recovery key (Encryption tab: Make a new recovery key..., or "
                          "<b>brodalf-cli recovery-key</b> with <b>--sheet</b>)."
                        : "It has no recovery key yet: make one (Encryption tab: Make a new recovery key..., or "
                          "<b>brodalf-cli recovery-key</b> with <b>--sheet</b>), so that a forgotten passphrase is not the end of "
                          "your backups."),
                  f);
            fputs("</p>\n", f);
        }
    }

    static const char *const drive_cols[] = {"Drive", "Where it is kept", "Size", "Free", "What is on it", "Last backup"};
    static const char *const root_cols[] = {"Name on the drives", "Folder on this PC", "Files", "Size"};
    fputs("<h2>", f);
    fputs(W("Backup drives"), f);
    fputs("</h2>\n<table><tr>", f);
    for (size_t i = 0; i < sizeof(drive_cols) / sizeof(drive_cols[0]); i++) {
        fputs("<th>", f);
        fputs(W(drive_cols[i]), f);
        fputs("</th>", f);
    }
    fputs("</tr>\n", f);
    c.rows = 0;
    bd_status s = bd_list_media(cat, drive_row, &c);
    if (s == BD_OK && !c.rows) {
        fputs("<tr><td colspan=\"6\"><i>", f);
        fputs(W("No backup drives yet."), f);
        fputs("</i></td></tr>\n", f);
    }
    fputs("</table>\n<h2>", f);
    fputs(W("Backup roots"), f);
    fputs("</h2>\n<table><tr>", f);
    for (size_t i = 0; i < sizeof(root_cols) / sizeof(root_cols[0]); i++) {
        fputs("<th>", f);
        fputs(W(root_cols[i]), f);
        fputs("</th>", f);
    }
    fputs("</tr>\n", f);
    c.rows = 0;
    if (s == BD_OK) s = bd_list_sources(cat, source_row, &c);
    if (s == BD_OK && !c.rows) {
        fputs("<tr><td colspan=\"4\"><i>", f);
        fputs(W("No backup roots yet."), f);
        fputs("</i></td></tr>\n", f);
    }
    fputs("</table>\n<p class=\"foot\">", f);
    fputs(W("Made by BRODALF"), f);
    fputs(" ", f);
    put_html(f, bd_version());
    fputs(".</p>\n</body></html>\n", f);

    sqlite3_finalize(c.held);
    sqlite3_finalize(c.last);
    int bad = ferror(f);
    if (!bad && bd_fsync(f) != 0) bad = 1;
    if (fclose(f) != 0) bad = 1;
    if (s == BD_OK && bad) s = bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    if (s == BD_OK && staged) {
        /* Its name made to last too, before the catalog is saved with its
         * key: a power cut must not leave the new key on no sheet at all,
         * under any name. */
        char *dir = bd_full_path(tmp);
        char *cut = dir ? strrchr(dir, '/') : NULL;
        char *back = dir ? strrchr(dir, '\\') : NULL;
        if (back && (!cut || back > cut)) cut = back;
        if (cut) cut[cut == dir || cut[-1] == ':' ? 1 : 0] = '\0';
        int dir_bad = cut && bd_fsync_dir(dir) != 0;
        free(dir);
        if (dir_bad) {
            bd_remove(tmp);
            free(tmp);
            sheet_list_prune();
            return bd_fail(cat, BD_ERR_IO, "the disk did not confirm that %s was written", path);
        }
        *staged = tmp;
        return BD_OK;
    }
    int rc = s != BD_OK ? -1 : check ? bd_rename_noreplace(tmp, path) : bd_rename_replace(tmp, path);
    if (s == BD_OK && rc == -2) {
        /* It has its name, but the disk did not confirm it: a key kept on
         * it could be left with no sheet by a power cut. A new key's sheet,
         * made new just now, goes again (its key opens nothing). */
        if (key_new) bd_remove(path);
        s = bd_fail(cat, BD_ERR_IO, "the disk did not confirm that %s was written%s", path, key_new ? ", so it was removed" : "");
    } else if (s == BD_OK && rc != 0) {
        s = bd_fail(cat, BD_ERR_IO, "cannot write %s", path);
    }
    /* The sheet of the key the database has is at path: the leftovers
     * hold no key that only they have. A new key's sheet waits for the
     * database's save (bd_recovery_sheet_tidy). */
    if (s == BD_OK && rc == 0 && !key_new) {
        remove_sheet_leftovers(path);
        /* And those left under other names with this key, or none (U208). */
        if (recovery_key && *recovery_key) remove_noted_leftovers(cat, recovery_key);
    }
    if (s != BD_OK && rc != -2) bd_remove(tmp); /* only BRODALF's own file: path is as it was */
    free(tmp);
    sheet_list_prune();
    return s;
}

bd_status bd_write_recovery_sheet(bd_catalog *cat, const char *path, const char *recovery_key)
{
    if (!path || !*path) return bd_fail(cat, BD_ERR_INVALID, "give the recovery sheet a file name");
    return write_sheet(cat, path, recovery_key, 0, NULL);
}

bd_status bd_catalog_new_recovery_sheet(bd_catalog *cat, const char *path, char out[BD_RECOVERY_KEY_SIZE])
{
    if (!path || !*path) return bd_fail(cat, BD_ERR_INVALID, "give the recovery sheet a file name");
    /* Written down first, and the sheet in its place on the disk
     * (write_sheet): a key kept before its sheet is there would replace the
     * old one with a key that no sheet holds, when the sheet then cannot be
     * written. The key is kept in the catalog only now; the catalog's next
     * save is what makes it last. */
    bd_status s = bd_catalog_new_recovery_key(cat, out);
    if (s == BD_OK) s = write_sheet(cat, path, out, 1, NULL);
    if (s == BD_OK && (s = bd_catalog_keep_recovery_key(cat, out)) != BD_OK) bd_remove(path); /* its key opens nothing */
    if (s != BD_OK) memset(out, 0, BD_RECOVERY_KEY_SIZE);
    return s;
}

bd_status bd_catalog_new_recovery_sheet_staged(bd_catalog *cat, const char *path, char out[BD_RECOVERY_KEY_SIZE],
                                               char **staged)
{
    if (!path || !*path) return bd_fail(cat, BD_ERR_INVALID, "give the recovery sheet a file name");
    *staged = NULL;
    bd_status s = bd_catalog_new_recovery_key(cat, out);
    if (s == BD_OK) s = write_sheet(cat, path, out, 1, staged);
    if (s == BD_OK && (s = bd_catalog_keep_recovery_key(cat, out)) != BD_OK) {
        bd_recovery_sheet_drop(*staged); /* its key opens nothing */
        *staged = NULL;
    }
    if (s != BD_OK) memset(out, 0, BD_RECOVERY_KEY_SIZE);
    return s;
}

bd_status bd_recovery_sheet_place(bd_catalog *cat, const char *staged, const char *path)
{
    int rc = place_sheet(staged, path);
    if (rc == 0) sheet_list_prune();
    /* Its key is kept now: the sheet stays, under one name or the other. */
    if (rc == -2) return bd_fail(cat, BD_ERR_IO, "the disk did not confirm that %s was written", path);
    if (rc != 0) return bd_fail(cat, BD_ERR_IO, "cannot put the recovery sheet at %s; it is at %s", path, staged);
    return BD_OK;
}

void bd_recovery_sheet_drop(const char *staged)
{
    if (staged) bd_remove(staged);
    sheet_list_prune();
}

void bd_recovery_sheet_tidy(bd_catalog *cat, const char *path)
{
    if (!path) return;
    remove_sheet_leftovers(path);
    /* Those left under other names with the key on the sheet at path, or
     * none (U208). */
    char key[128];
    if (cat && sheet_read_key(cat, path, key, sizeof(key)) == 1) remove_noted_leftovers(cat, key);
    bd_wipe(key, sizeof(key));
}
