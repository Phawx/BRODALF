/* What a command that only looks learns of the drives, kept.
 *
 * Such a command opens the database to read: what it writes there stays in
 * memory. But a look at a drive reads a few copies at random, so what one
 * command finds the next may not, and a drive found to be a clone of another
 * is unplugged before the next one runs. So the rows a look writes are noted
 * here while it runs (bd_looked_begin and _end, by SQLite's update hook),
 * and once the command is done and has closed the database it is opened for
 * writing for a moment and those rows are put into it
 * (bd_catalog_close_keeping). Only when the look found something that bears
 * on what counts: where a drive was plugged in and how much is free on it is
 * read again by whoever needs it. And only when the database is still the
 * very state that was read (its save id): then a row is what the look made of
 * it. docs/DESIGN.md, "What a drive still holds". */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int table; sqlite3_int64 row; } touched;

/* copies: only what a look changes of one, as it can be of very many (one it
 * adds is a row like any other: "+copies"). state 0: it took it away. */
typedef struct { sqlite3_int64 row, quick_ms, full_ms; char state; } copy_was;

typedef struct { char *table, *cols; sqlite3_int64 row; int n; sqlite3_value **v; } row_was; /* v NULL: the row is gone */

struct bd_looked {
    int depth, found, failed;
    char *tables[24];
    int n_tables;
    touched *t;
    size_t n, cap;
    /* Taken out: */
    char save_id[64];
    int64_t revision;
    copy_was *copies;
    row_was *rows;
    size_t n_copies, n_rows;
};

static void on_row(void *ctx, int op, const char *db, const char *table, sqlite3_int64 row)
{
    struct bd_looked *l = ctx;
    if (!l->depth || strcmp(db, "main") != 0) return;
    /* A copy found that was not recorded: the whole row, not what a look
     * changes of one. */
    if (op == SQLITE_INSERT && strcmp(table, "copies") == 0) table = "+copies";
    int k = 0;
    while (k < l->n_tables && strcmp(l->tables[k], table) != 0) k++;
    if (k == l->n_tables) {
        if (k == (int)(sizeof(l->tables) / sizeof(l->tables[0])) || !(l->tables[k] = bd_strdup(table))) {
            l->failed = 1;
            return;
        }
        l->n_tables++;
    }
    if (l->n && l->t[l->n - 1].table == k && l->t[l->n - 1].row == row) return;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 64;
        touched *more = realloc(l->t, cap * sizeof(*more));
        if (!more) {
            l->failed = 1;
            return;
        }
        l->t = more;
        l->cap = cap;
    }
    l->t[l->n].table = k;
    l->t[l->n++].row = row;
}

void bd_looked_begin(bd_catalog *cat)
{
    if (!cat->reading || cat->in_memory) return;
    if (!cat->looked && !(cat->looked = calloc(1, sizeof(*cat->looked)))) return;
    if (cat->looked->depth++) return;
    cat->numbered = cat->changes; /* nothing else counts them here */
    sqlite3_update_hook(cat->db, on_row, cat->looked);
}

void bd_looked_end(bd_catalog *cat)
{
    struct bd_looked *l = cat->looked;
    if (!l || !l->depth || --l->depth) return;
    sqlite3_update_hook(cat->db, NULL, NULL);
    l->found |= cat->changes != cat->numbered;
}

void bd_looked_drop(struct bd_looked *l)
{
    if (!l) return;
    for (int i = 0; i < l->n_tables; i++) free(l->tables[i]);
    for (size_t i = 0; i < l->n_rows; i++) {
        for (int c = 0; l->rows[i].v && c < l->rows[i].n; c++) sqlite3_value_free(l->rows[i].v[c]);
        free(l->rows[i].v);
        free(l->rows[i].table);
        free(l->rows[i].cols);
    }
    free(l->rows);
    free(l->copies);
    free(l->t);
    free(l);
}

void bd_looked_free(bd_catalog *cat)
{
    if (cat->looked && cat->db) sqlite3_update_hook(cat->db, NULL, NULL);
    bd_looked_drop(cat->looked);
    cat->looked = NULL;
}

/* ---- Taken out of the one ------------------------------------------------- */

static int by_row(const void *a, const void *b)
{
    const touched *x = a, *y = b;
    return x->table != y->table ? x->table - y->table : x->row < y->row ? -1 : x->row > y->row;
}

/* The columns of a table, in one string. sqlite3_free it. */
static char *columns_of(bd_catalog *cat, const char *table)
{
    char *sql = sqlite3_mprintf("PRAGMA main.table_info(%Q)", table), *cols = NULL;
    sqlite3_stmt *q;
    if (!sql || sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) q = NULL;
    sqlite3_free(sql);
    while (q && bd_row(cat, q)) {
        char *more = sqlite3_mprintf("%s%s\"%w\"", cols ? cols : "", cols ? "," : "", (const char *)sqlite3_column_text(q, 1));
        sqlite3_free(cols);
        cols = more;
        if (!cols) break;
    }
    sqlite3_finalize(q);
    return cols;
}

static int take_copies(bd_catalog *cat, struct bd_looked *l, size_t from, size_t to)
{
    sqlite3_stmt *q;
    if (!(l->copies = malloc((to - from) * sizeof(*l->copies)))) return -1;
    if (sqlite3_prepare_v2(cat->db, "SELECT substr(state,1,1), COALESCE(last_quick_check_ms,0), COALESCE(last_full_check_ms,0) FROM copies"
                                    " WHERE id=?", -1, &q, NULL) != SQLITE_OK)
        return -1;
    int rc = 0;
    for (size_t i = from; i < to && !rc; i++) {
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, l->t[i].row);
        int there = bd_row(cat, q);
        copy_was *c = &l->copies[l->n_copies++];
        memset(c, 0, sizeof(*c));
        c->row = l->t[i].row;
        if (!there) continue;
        c->state = *(const char *)sqlite3_column_text(q, 0);
        c->quick_ms = sqlite3_column_int64(q, 1);
        c->full_ms = sqlite3_column_int64(q, 2);
    }
    sqlite3_finalize(q);
    return rc;
}

static int take_rows(bd_catalog *cat, struct bd_looked *l, size_t from, size_t to)
{
    const char *table = l->tables[l->t[from].table];
    if (*table == '+') table++;
    row_was *more = realloc(l->rows, (l->n_rows + (to - from)) * sizeof(*more));
    if (!more) return -1;
    l->rows = more;
    char *cols = columns_of(cat, table), *sql = cols ? sqlite3_mprintf("SELECT %s FROM main.\"%w\" WHERE rowid=?", cols, table) : NULL;
    sqlite3_stmt *q = NULL;
    int rc = sql && sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) == SQLITE_OK ? 0 : -1;
    for (size_t i = from; i < to && !rc; i++) {
        row_was *r = &l->rows[l->n_rows++];
        memset(r, 0, sizeof(*r));
        r->row = l->t[i].row;
        r->table = bd_strdup(table);
        r->cols = bd_strdup(cols);
        if (!r->table || !r->cols) rc = -1;
        sqlite3_reset(q);
        sqlite3_bind_int64(q, 1, r->row);
        if (rc || !bd_row(cat, q)) continue;
        int n = sqlite3_column_count(q);
        if (!(r->v = calloc((size_t)n, sizeof(*r->v)))) rc = -1;
        for (int c = 0; c < n && !rc; c++) {
            if (!(r->v[c] = sqlite3_value_dup(sqlite3_column_value(q, c)))) rc = -1;
            r->n = c + 1;
        }
    }
    sqlite3_finalize(q);
    sqlite3_free(sql);
    sqlite3_free(cols);
    return rc;
}

struct bd_looked *bd_looked_take(bd_catalog *cat)
{
    struct bd_looked *l = cat->looked;
    cat->looked = NULL;
    if (!l) return NULL;
    sqlite3_update_hook(cat->db, NULL, NULL);
    if (!l->found || !l->n) {
        bd_looked_drop(l);
        return NULL;
    }
    int64_t reads = cat->reads_failed;
    bd_catalog_save_id(cat, l->save_id, sizeof(l->save_id));
    l->revision = bd_catalog_revision(cat);
    qsort(l->t, l->n, sizeof(*l->t), by_row);
    size_t n = 0;
    for (size_t i = 0; i < l->n; i++)
        if (!n || by_row(&l->t[n - 1], &l->t[i]) != 0) l->t[n++] = l->t[i];
    l->n = n;
    for (size_t i = 0, to; i < l->n && !l->failed; i = to) {
        for (to = i; to < l->n && l->t[to].table == l->t[i].table;) to++;
        l->failed = (strcmp(l->tables[l->t[i].table], "copies") == 0 ? take_copies : take_rows)(cat, l, i, to) != 0;
    }
    l->failed |= cat->reads_failed != reads;
    return l;
}

/* ---- Put into the other --------------------------------------------------- */

static int put_copies(bd_catalog *cat, const struct bd_looked *l)
{
    sqlite3_stmt *u, *d;
    if (!l->n_copies) return 0;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM copies WHERE id=?1", -1, &d, NULL) != SQLITE_OK) return -1;
    if (sqlite3_prepare_v2(cat->db, "UPDATE copies SET state=CASE ?2 WHEN 'o' THEN 'ok' WHEN 'b' THEN 'bad' WHEN 'u' THEN 'unreadable' ELSE 'missing' END,"
                                    " last_quick_check_ms=NULLIF(?3,0), last_full_check_ms=NULLIF(?4,0) WHERE id=?1", -1, &u, NULL) != SQLITE_OK) {
        sqlite3_finalize(d);
        return -1;
    }
    int rc = 0;
    for (size_t i = 0; i < l->n_copies && !rc; i++) {
        const copy_was *c = &l->copies[i];
        if (!c->state) {
            sqlite3_reset(d);
            sqlite3_bind_int64(d, 1, c->row);
            rc = sqlite3_step(d) == SQLITE_DONE ? 0 : -1;
            continue;
        }
        sqlite3_reset(u);
        sqlite3_bind_int64(u, 1, c->row);
        sqlite3_bind_text(u, 2, &c->state, 1, SQLITE_STATIC);
        sqlite3_bind_int64(u, 3, c->quick_ms);
        sqlite3_bind_int64(u, 4, c->full_ms);
        rc = sqlite3_step(u) == SQLITE_DONE ? 0 : -1;
    }
    sqlite3_finalize(u);
    sqlite3_finalize(d);
    return rc;
}

/* No other table's rows hang on those of this one: they can go and be put in
 * again. (A drive's row would take its copies along.) */
static int is_leaf(const char *table)
{
    static const char *const held[] = {"media", "disks", "nodes", "versions", "sources", "jobs"};
    for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++)
        if (strcmp(held[i], table) == 0) return 0;
    return 1;
}

/* The statements for the rows of one table, kept from row to row: preparing
 * them for each of thousands takes longer than all the rest. */
typedef struct {
    const row_was *was;       /* a row they were made for */
    sqlite3_stmt *set, *add;
} row_stmts;

static void stmts_free(row_stmts *p)
{
    sqlite3_finalize(p->set);
    sqlite3_finalize(p->add);
    memset(p, 0, sizeof(*p));
}

/* One statement with a row's values. *changed: how many rows it changed. */
static int row_step(bd_catalog *cat, sqlite3_stmt *u, const row_was *r, int *changed)
{
    sqlite3_bind_int64(u, 1, r->row);
    for (int c = 0; c < r->n; c++) sqlite3_bind_value(u, c + 2, r->v[c]);
    int rc = sqlite3_step(u) == SQLITE_DONE ? 0 : -1;
    *changed = sqlite3_changes(cat->db);
    sqlite3_reset(u);
    return rc;
}

/* One row as it was read: changed where it is, or added; or taken away. */
static int put_row(bd_catalog *cat, const row_was *r, row_stmts *p)
{
    int n;
    if (!r->v) {
        char *sql = sqlite3_mprintf("DELETE FROM main.\"%w\" WHERE rowid=%lld", r->table, r->row);
        int rc = sql ? sqlite3_exec(cat->db, sql, NULL, NULL, NULL) : SQLITE_NOMEM;
        sqlite3_free(sql);
        return rc == SQLITE_OK ? 0 : -1;
    }
    if (!p->was || p->was->n != r->n || strcmp(p->was->table, r->table) != 0) {
        stmts_free(p);
        sqlite3_str *s = sqlite3_str_new(cat->db);
        sqlite3_str_appendf(s, "?2");
        for (int c = 1; c < r->n; c++) sqlite3_str_appendf(s, ",?%d", c + 2);
        char *values = sqlite3_str_finish(s);
        char *set = values ? sqlite3_mprintf("UPDATE main.\"%w\" SET (%s)=(%s) WHERE rowid=?1", r->table, r->cols, values) : NULL;
        /* OR REPLACE: a row that such a statement of the look replaced went without
         * the hook telling of it. */
        char *add = values ? sqlite3_mprintf("INSERT %sINTO main.\"%w\"(rowid,%s) VALUES(?1,%s)", is_leaf(r->table) ? "OR REPLACE " : "", r->table, r->cols, values) : NULL;
        if (!set || !add || sqlite3_prepare_v2(cat->db, set, -1, &p->set, NULL) != SQLITE_OK || sqlite3_prepare_v2(cat->db, add, -1, &p->add, NULL) != SQLITE_OK) stmts_free(p);
        sqlite3_free(values);
        sqlite3_free(set);
        sqlite3_free(add);
        if (!p->add) return -1;
        p->was = r;
    }
    /* A leaf's rows are all gone by now (rows_go). */
    if (!is_leaf(r->table) && (row_step(cat, p->set, r, &n) != 0 || n > 0)) return n > 0 ? 0 : -1;
    return row_step(cat, p->add, r, &n);
}

static int delete_rows(bd_catalog *cat, const struct bd_looked *l, const char *table, size_t from, size_t to)
{
    char *sql = sqlite3_mprintf("DELETE FROM main.\"%w\" WHERE rowid=?1", table);
    sqlite3_stmt *d = NULL;
    int rc = sql && sqlite3_prepare_v2(cat->db, sql, -1, &d, NULL) == SQLITE_OK ? 0 : -1;
    for (size_t i = from; i < to && !rc; i++) {
        sqlite3_reset(d);
        sqlite3_bind_int64(d, 1, l->rows[i].row);
        rc = sqlite3_step(d) == SQLITE_DONE ? 0 : -1;
    }
    sqlite3_finalize(d);
    sqlite3_free(sql);
    return rc;
}

/* What the look took away or put under another number goes before any row is put
 * in: a file has one copy on a drive, a setting one row, and a number that got
 * free is given again. Of the drives' rows, their IDs alone, as two that changed
 * places have each other's (otherdisk.c). */
static int rows_go(bd_catalog *cat, const struct bd_looked *l)
{
    sqlite3_stmt *d;
    if (sqlite3_prepare_v2(cat->db, "DELETE FROM copies WHERE id=?1", -1, &d, NULL) != SQLITE_OK) return -1;
    int rc = 0;
    for (size_t i = 0; i < l->n_copies && !rc; i++) {
        if (l->copies[i].state != 0) continue;
        sqlite3_reset(d);
        sqlite3_bind_int64(d, 1, l->copies[i].row);
        rc = sqlite3_step(d) == SQLITE_DONE ? 0 : -1;
    }
    sqlite3_finalize(d);
    for (size_t i = 0, to; i < l->n_rows && !rc; i = to) {
        for (to = i; to < l->n_rows && strcmp(l->rows[to].table, l->rows[i].table) == 0;) to++;
        if (is_leaf(l->rows[i].table)) rc = delete_rows(cat, l, l->rows[i].table, i, to);
        for (size_t k = i; k < to && !rc && strcmp(l->rows[i].table, "media") == 0; k++) {
            char *sql = sqlite3_mprintf("UPDATE main.media SET uuid='~'||id WHERE id=%lld", l->rows[k].row);
            rc = sql && sqlite3_exec(cat->db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
            sqlite3_free(sql);
        }
    }
    return rc;
}

int bd_looked_put(bd_catalog *cat, struct bd_looked *l)
{
    char id[sizeof(l->save_id)];
    bd_catalog_save_id(cat, id, sizeof(id));
    if (strcmp(id, l->save_id) != 0 || bd_catalog_revision(cat) != l->revision) {
        bd_looked_drop(l);
        return 1;
    }
    int rc = l->failed ? -1 : 0;
    int own = rc ? 0 : bd_txn_begin(cat);
    if (own < 0) rc = -1;
    if (!rc) {
        if (sqlite3_exec(cat->db, "PRAGMA defer_foreign_keys=ON", NULL, NULL, NULL) != SQLITE_OK) rc = -1;
        row_stmts p;
        memset(&p, 0, sizeof(p));
        if (!rc) rc = rows_go(cat, l);
        for (size_t i = 0; i < l->n_rows && !rc; i++) rc = put_row(cat, &l->rows[i], &p);
        stmts_free(&p);
        if (!rc) rc = put_copies(cat, l);
        rc = bd_txn_end(cat, own, rc == 0) != 0 || rc ? -1 : 0;
    }
    bd_looked_drop(l);
    return rc;
}
