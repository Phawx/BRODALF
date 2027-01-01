/* Which physical disk each drive and backup root is on, and whether a
 * drive's copies count.
 *
 * A copy is worth counting because one failure does not take it with the
 * others. So two drives on one disk are one place, and a drive on the disk
 * of the files is none. A disk is a row of the table disks; media.disk_id
 * and sources.disk_id point at it, and two of them are on one disk when
 * those are equal. bd_disk_resolve is the only place that sets them.
 *
 * What it goes by, the first that tells:
 *   1. two of them plugged in now on one device are on one disk, and on two
 *      devices on two, whatever the numbers say;
 *   2. a drive stays on the row it is on while its disk reads as before;
 *   3. the disk's serial number, with its model and size;
 *   4. its partition table's own ID, with its size;
 *   5. the serial number of the volume;
 *   6. else it is a disk not seen before.
 *
 * Wrongly taking two disks for one asks for a copy too many; wrongly taking
 * one for two lets a single failure take two copies. So in doubt it is one,
 * and it is said (disks.sure 0); only where the numbers contradict each
 * other are they two, and that is said too (disks.maybe), until both are
 * plugged in at once. */
#include "disks.h"

#include <stdlib.h>
#include <string.h>

/* ---- What a disk says ----------------------------------------------------- */

static int same_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
    }
    return *a == *b;
}

/* a and b without the spaces around them, in any case. */
static int same_trimmed(const char *a, const char *b)
{
    char x[128], y[128];
    const char *from[2] = {a, b};
    char *to[2] = {x, y};
    for (int i = 0; i < 2; i++) {
        const char *s = from[i];
        while (*s == ' ') s++;
        size_t n = strlen(s);
        while (n && s[n - 1] == ' ') n--;
        if (n > sizeof(x) - 1) n = sizeof(x) - 1;
        memcpy(to[i], s, n);
        to[i][n] = '\0';
    }
    return same_nocase(x, y);
}

int bd_serial_tells(const char *s)
{
    if (!s) return 0;
    while (*s == ' ') s++;
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') n--;
    return n >= 4 && strspn(s, "0 ") < n;
}

int bd_same_serial(const char *a, const char *b)
{
    return same_trimmed(a, b);
}

static int volume_tells(const char *s)
{
    return strlen(s) >= 4 && strspn(s, "0- ") < strlen(s);
}

/* "gpt:<guid>/<bytes>": the ID without the size after it. */
static size_t table_len(const char *t)
{
    const char *slash = strrchr(t, '/');
    return slash ? (size_t)(slash - t) : strlen(t);
}

static int same_table(const char *a, const char *b)
{
    size_t n = table_len(a);
    if (!n || n != table_len(b)) return 0;
    char x[96], y[96];
    if (n >= sizeof(x)) return 0;
    memcpy(x, a, n);
    memcpy(y, b, n);
    x[n] = y[n] = '\0';
    return same_nocase(x, y);
}

int bd_disk_sizes_fit(int64_t a, int64_t b)
{
    if (a <= 0 || b <= 0) return 1;
    int64_t big = a > b ? a : b, slack = big / 1000 < ((int64_t)64 << 20) ? big / 1000 : (int64_t)64 << 20;
    return big - (a > b ? b : a) <= slack;
}

static int64_t bytes_of(const bd_disk_ident *d)
{
    const char *slash = strrchr(d->table, '/');
    return d->bytes > 0 ? d->bytes : slash ? strtoll(slash + 1, NULL, 10) : 0;
}

void bd_disk_ident_of(const bd_drive_hw *hw, bd_disk_ident *out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->model, sizeof(out->model), "%s", hw->model);
    snprintf(out->serial, sizeof(out->serial), "%s", hw->serial);
    snprintf(out->volume, sizeof(out->volume), "%s", hw->volume_serial);
    snprintf(out->table, sizeof(out->table), "%s", hw->disk_id);
    out->bytes = hw->disk_bytes > 0 ? hw->disk_bytes : 0;
}

bd_disk_same bd_disk_compare(const bd_disk_ident *a, const bd_disk_ident *b, int one_drive)
{
    int size = bd_disk_sizes_fit(bytes_of(a), bytes_of(b));
    int table = !a->table[0] || !b->table[0] ? 0 : same_table(a->table, b->table) ? 1 : -1;
    int volume = !volume_tells(a->volume) || !volume_tells(b->volume) ? 0 : same_nocase(a->volume, b->volume) ? 1 : -1;
    if (bd_serial_tells(a->serial) && bd_serial_tells(b->serial)) {
        if (same_trimmed(a->serial, b->serial)) {
            /* Some USB cases give every disk in them one serial number:
             * then the size, or the case's name, tells. */
            if (one_drive && table < 0 && volume < 0) return BD_DISK_OTHER; /* its files on another disk in the same case */
            if (one_drive || (size && table > 0)) return BD_DISK_SERIAL;
            return size && same_trimmed(a->model, b->model) ? BD_DISK_SERIAL : BD_DISK_OTHER;
        }
        if (!size || table < 0) return BD_DISK_OTHER;
        if (one_drive) return volume >= 0 && (table > 0 || volume > 0) ? BD_DISK_CASE : BD_DISK_OTHER;
        return table > 0 ? BD_DISK_CASE : BD_DISK_OTHER;
    }
    if (!size || table < 0 || (one_drive && volume < 0)) return BD_DISK_OTHER;
    return table > 0 ? BD_DISK_TABLE : volume > 0 ? BD_DISK_VOLUME : BD_DISK_UNTOLD;
}

/* ... when the serial number is known to be of several disks. */
static bd_disk_same compare_without_serial(const bd_disk_ident *a, const bd_disk_ident *b)
{
    bd_disk_ident x = *a, y = *b;
    x.serial[0] = y.serial[0] = '\0';
    return bd_disk_compare(&x, &y, 0);
}

/* bd_drive_hw.disk_now names the physical disk, then, after an '@', the
 * volume on it (Linux: "blk:<disk>@<volume>"). 1 one device, -1 two, 0 not
 * told. */
static int same_device(const char *a, const char *b)
{
    size_t na = strcspn(a, "@"), nb = strcspn(b, "@");
    if (!na || !nb) return 0;
    return na == nb && strncmp(a, b, na) == 0 ? 1 : -1;
}

static int read_disk(const char *root, bd_drive_hw *hw)
{
    return bd_test_hw_read ? bd_test_hw_read(root, hw) : bd_drive_hw_identity(root, hw);
}

/* ---- What is known -------------------------------------------------------- */

typedef struct {
    int64_t id, maybe;
    bd_disk_ident it;
    int sure, twin;
} disk_row;

/* A reading of a drive on a row. */
typedef struct {
    int64_t row, media;
    bd_disk_ident it;
} disk_reading;

typedef struct {
    disk_row *row;
    disk_reading *seen;
    int rows, readings;
} known_disks;

void bd_disk_ident_col(sqlite3_stmt *q, int col, bd_disk_ident *out)
{
    char *to[4] = {out->model, out->serial, out->volume, out->table};
    size_t cap[4] = {sizeof(out->model), sizeof(out->serial), sizeof(out->volume), sizeof(out->table)};
    for (int i = 0; i < 4; i++) {
        const char *s = (const char *)sqlite3_column_text(q, col + i);
        snprintf(to[i], cap[i], "%s", s ? s : "");
    }
    out->bytes = sqlite3_column_int64(q, col + 4);
}

static int known_load(bd_catalog *cat, known_disks *k)
{
    memset(k, 0, sizeof(*k));
    sqlite3_stmt *q;
    int cap = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT id, COALESCE(maybe,0), sure, twin, model, serial, volume_serial, table_id, bytes FROM disks"
                                    " ORDER BY id",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    while (bd_row(cat, q)) {
        if (k->rows == cap) {
            disk_row *more = realloc(k->row, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*more));
            if (!more) break;
            k->row = more;
        }
        disk_row *r = &k->row[k->rows++];
        r->id = sqlite3_column_int64(q, 0);
        r->maybe = sqlite3_column_int64(q, 1);
        r->sure = sqlite3_column_int(q, 2);
        r->twin = sqlite3_column_int(q, 3);
        bd_disk_ident_col(q, 4, &r->it);
    }
    sqlite3_finalize(q);
    cap = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.disk_id, m.id, h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes FROM media m"
                                    " JOIN media_hardware h ON h.media_id=m.id WHERE m.disk_id IS NOT NULL ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return -1;
    while (bd_row(cat, q)) {
        if (k->readings == cap) {
            disk_reading *more = realloc(k->seen, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*more));
            if (!more) break;
            k->seen = more;
        }
        disk_reading *r = &k->seen[k->readings++];
        r->row = sqlite3_column_int64(q, 0);
        r->media = sqlite3_column_int64(q, 1);
        bd_disk_ident_col(q, 2, &r->it);
    }
    sqlite3_finalize(q);
    return 0;
}

static void known_free(known_disks *k)
{
    free(k->row);
    free(k->seen);
}

static disk_row *row_of(const known_disks *k, int64_t id)
{
    for (int i = 0; id && i < k->rows; i++)
        if (k->row[i].id == id) return &k->row[i];
    return NULL;
}

int bd_disk_last(bd_catalog *cat, int64_t media_id, bd_disk_ident *out)
{
    memset(out, 0, sizeof(*out));
    sqlite3_stmt *q;
    int got = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT model, serial, volume_serial, table_id, disk_bytes FROM media_hardware WHERE media_id=?", -1,
                           &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        got = 1;
        bd_disk_ident_col(q, 0, out);
    }
    sqlite3_finalize(q);
    return got;
}

int bd_disk_other_numbers(const bd_disk_ident *a, const bd_disk_ident *b)
{
    if (a->table[0] && b->table[0]) return !same_table(a->table, b->table);
    return volume_tells(a->volume) && volume_tells(b->volume) && !same_nocase(a->volume, b->volume);
}

int bd_disk_formatted(const bd_disk_ident *a, const bd_disk_ident *b)
{
    bd_disk_ident x = *a, y = *b;
    x.volume[0] = y.volume[0] = '\0';
    return bd_disk_compare(&x, &y, 1) >= BD_DISK_TABLE;
}

int bd_disk_read_by(sqlite3 *db, const char *schema, int64_t media_id, const bd_disk_ident *now)
{
    char sql[160];
    sqlite3_stmt *q;
    bd_disk_ident it;
    int is = 0;
    snprintf(sql, sizeof(sql), "SELECT model, serial, volume_serial, table_id, disk_bytes FROM %s.media_hardware WHERE media_id=?", schema);
    if (sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        memset(&it, 0, sizeof(it));
        bd_disk_ident_col(q, 0, &it);
        is = bd_disk_compare(&it, now, 1) >= BD_DISK_VOLUME;
    }
    sqlite3_finalize(q);
    return is;
}

/* it's serial number is one that several of the disks read have. */
static int shared_among(const known_disks *k, const bd_disk_ident *it)
{
    if (!bd_serial_tells(it->serial)) return 0;
    for (int i = 0; i < k->rows + k->readings; i++) {
        const bd_disk_ident *a = i < k->rows ? &k->row[i].it : &k->seen[i - k->rows].it;
        if (!bd_serial_tells(a->serial) || !same_trimmed(a->serial, it->serial)) continue;
        if (i < k->rows && k->row[i].twin) return 1;
        if (bd_disk_compare(a, it, 0) == BD_DISK_OTHER) return 1;
        for (int j = 0; j < i; j++) {
            const bd_disk_ident *b = j < k->rows ? &k->row[j].it : &k->seen[j - k->rows].it;
            if (bd_serial_tells(b->serial) && same_trimmed(b->serial, it->serial) && bd_disk_compare(a, b, 0) == BD_DISK_OTHER)
                return 1;
        }
    }
    return 0;
}

int bd_serial_shared(bd_catalog *cat, const bd_disk_ident *ident)
{
    known_disks k;
    int yes = known_load(cat, &k) == 0 && shared_among(&k, ident);
    known_free(&k);
    return yes;
}

/* ---- What else is plugged in ---------------------------------------------- */

typedef struct {
    int64_t media, source, row;
    char *root;
    char uuid[64];
    bd_disk_ident last, now;
    int has_last;
    int device; /* same_device against the disk asked about */
    int clash;  /* on another device, but its row, or its numbers, are those of the disk asked about */
} near_disk;

typedef struct { near_disk *v; int n, cap; } near_list;

static near_disk *near_add(near_list *l)
{
    if (l->n == l->cap) {
        near_disk *more = realloc(l->v, (size_t)(l->cap ? l->cap * 2 : 16) * sizeof(*more));
        if (!more) return NULL;
        l->v = more;
        l->cap = l->cap ? l->cap * 2 : 16;
    }
    memset(&l->v[l->n], 0, sizeof(l->v[0]));
    return &l->v[l->n++];
}

static void near_free(near_list *l)
{
    for (int i = 0; i < l->n; i++) free(l->v[i].root);
    free(l->v);
}

/* The other drives and the backup roots there now, each with what its disk
 * says now. Those whose serial number is another are on another disk by
 * that, and not read: this runs for each drive plugged in. A drive counts as
 * there when its ID file reads at its last place. */
static void near_load(bd_catalog *cat, const known_disks *k, int64_t media_id, int64_t source_id, int64_t own_row, const char *root,
                      const bd_drive_hw *hw, near_list *l)
{
    if (!same_device(hw->disk_now, hw->disk_now)) return; /* not told: nothing to compare */
    bd_disk_ident me;
    bd_disk_ident_of(hw, &me);
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, 0, COALESCE(m.disk_id,0), COALESCE((SELECT k.root FROM temp.connected k WHERE k.media_id=m.id),"
                           " m.last_root), m.uuid, h.media_id IS NOT NULL, h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes"
                           " FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id"
                           " WHERE m.retired_ms IS NULL AND m.last_root IS NOT NULL AND m.id<>?1"
                           " UNION ALL"
                           " SELECT 0, s.id, COALESCE(s.disk_id,0), s.path, '', 0, NULL, NULL, NULL, NULL, 0 FROM sources s"
                           " WHERE s.active<>0 AND s.path IS NOT NULL AND ?2=0"
                           /* A folder that lacks its files: another disk is there now, or none. */
                           "  AND NOT EXISTS(SELECT 1 FROM temp.missing_sources ms WHERE ms.source_id=s.id AND (ms.files_gone>0 OR ms.other_disk))"
                           " ORDER BY 2, 1",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    sqlite3_bind_int64(q, 2, source_id);
    while (bd_row(cat, q)) {
        near_disk *d = near_add(l);
        if (!d) break;
        d->media = sqlite3_column_int64(q, 0);
        d->source = sqlite3_column_int64(q, 1);
        d->row = sqlite3_column_int64(q, 2);
        d->root = bd_strdup((const char *)sqlite3_column_text(q, 3));
        snprintf(d->uuid, sizeof(d->uuid), "%s", (const char *)sqlite3_column_text(q, 4));
        d->has_last = sqlite3_column_int(q, 5);
        if (d->has_last) bd_disk_ident_col(q, 6, &d->last);
        else if (row_of(k, d->row)) d->last = row_of(k, d->row)->it;
    }
    sqlite3_finalize(q);
    int n = 0;
    for (int i = 0; i < l->n; i++) {
        near_disk d = l->v[i];
        bd_drive_hw other;
        bd_stat_t st;
        int far = bd_serial_tells(me.serial) && bd_serial_tells(d.last.serial) && !same_trimmed(me.serial, d.last.serial) &&
                  (!own_row || d.row != own_row) && !same_table(me.table, d.last.table);
        int there = !far && d.root && !(d.media && root && bd_same_root(d.root, root)) &&
                    (d.media ? bd_holds_media_id(cat, d.root, d.uuid) : bd_stat(d.root, &st) == 0 && st.is_dir);
        if (there) {
            read_disk(d.root, &other);
            bd_disk_ident_of(&other, &d.now);
            d.device = same_device(hw->disk_now, other.disk_now);
            /* On another disk itself since it was read: its row is not
             * this disk's. It is asked about when it is connected. */
            if (d.has_last && bd_disk_compare(&d.last, &d.now, 1) == BD_DISK_OTHER) d.device = 0;
            /* Nor is a disk that got the drive letter of a backup root the
             * root's. */
            if (d.source && bd_root_disk_differs(cat, d.source, d.root)) d.device = 0;
        }
        if (!there || !d.device) {
            free(d.root);
            continue;
        }
        l->v[n++] = d;
    }
    l->n = n;
}

/* ---- The decision --------------------------------------------------------- */

typedef struct {
    int64_t row;   /* 0: a row of its own */
    int moved, other_case;
    int beside;    /* index in the near list of one on the same device, or -1 */
    int64_t maybe; /* a new row: it may be this one all the same */
    int64_t apart; /* a row it was on, or would be taken for, and is not */
    int volume;    /* known by the volume's serial number alone */
} disk_answer;

static int is_apart(const near_list *l, int64_t row)
{
    for (int i = 0; row && i < l->n; i++)
        if (l->v[i].device < 0 && l->v[i].row == row) return 1;
    return 0;
}

static void decide(const known_disks *k, near_list *l, const bd_disk_ident *me, const bd_disk_ident *last, int64_t own_row,
                   int64_t media_id, disk_answer *a)
{
    memset(a, 0, sizeof(*a));
    a->beside = -1;
    const disk_row *own = row_of(k, own_row);
    int stay = 0;
    if (last) {
        bd_disk_same c = bd_disk_compare(last, me, 1);
        a->moved = c == BD_DISK_OTHER;
        a->other_case = c == BD_DISK_CASE;
        stay = own && !a->moved;
        /* A disk's table ID that was T1, read T2 with another drive since,
         * and is T1 again with this one: two disks in one USB case, one
         * after the other. */
        if (stay && own->it.table[0] && me->table[0] && !same_table(own->it.table, me->table) && same_table(last->table, me->table))
            for (int i = 0; i < k->readings; i++)
                if (k->seen[i].row == own_row && k->seen[i].media != media_id && same_table(k->seen[i].it.table, own->it.table)) {
                    stay = 0;
                    a->apart = own_row;
                }
    } else if (own) {
        stay = bd_disk_compare(&own->it, me, 0) != BD_DISK_OTHER;
        /* A drive that was formatted (bd_disk_read_anew): not when its volume was set up
         * on the disk of another one, which that disk's own numbers say. */
        bd_disk_same mine = compare_without_serial(&own->it, me);
        for (int i = 0; media_id && stay && i < k->rows + k->readings; i++) {
            int64_t row = i < k->rows ? k->row[i].id : k->seen[i - k->rows].row;
            bd_disk_same c = compare_without_serial(i < k->rows ? &k->row[i].it : &k->seen[i - k->rows].it, me);
            if (row != own_row && c >= BD_DISK_VOLUME && c > mine) stay = 0;
        }
    }
    for (int i = 0; i < l->n; i++) {
        near_disk *d = &l->v[i];
        if (d->device > 0 && a->beside < 0) a->beside = i;
        if (d->device < 0 && d->row && ((stay && d->row == own_row) || bd_disk_compare(&d->now, me, 0) >= BD_DISK_CASE)) {
            d->clash = 1;
            a->apart = d->row;
        }
    }
    /* On one device with another: its row, or the one this drive is on. */
    if (a->beside >= 0) {
        for (int i = 0; i < l->n && !a->row; i++)
            if (l->v[i].device > 0 && !is_apart(l, l->v[i].row)) a->row = l->v[i].row;
        if (!a->row && stay && !is_apart(l, own_row)) a->row = own_row;
        return;
    }
    if (stay && !is_apart(l, own_row)) {
        a->row = own_row;
        return;
    }
    int shared = shared_among(k, me);
    int best = 0, tied = 0;
    for (int i = 0; i < k->rows + k->readings; i++) {
        int64_t row = i < k->rows ? k->row[i].id : k->seen[i - k->rows].row;
        const bd_disk_ident *it = i < k->rows ? &k->row[i].it : &k->seen[i - k->rows].it;
        if (is_apart(l, row) || (!stay && row == own_row && a->apart == own_row)) continue;
        int c = bd_disk_compare(it, me, 0);
        if (c == BD_DISK_SERIAL && shared) {
            c = compare_without_serial(it, me);
            /* A serial number of several disks, and nothing else to go by. */
            if (c == BD_DISK_UNTOLD) c = BD_DISK_CASE;
        }
        if (c == BD_DISK_CASE) {
            if (!a->maybe) a->maybe = row;
        } else if (c > best) {
            best = c;
            tied = 0;
            a->row = row;
        } else if (c > 0 && c == best && row != a->row)
            tied = 1;
    }
    if (tied) { /* two disks have that number: which of them, or a third? */
        a->maybe = a->row;
        a->row = 0;
    }
    a->volume = best == BD_DISK_VOLUME;
    if (a->row) a->maybe = 0;
}

/* ---- Keeping it ----------------------------------------------------------- */

static void run_ids(bd_catalog *cat, const char *sql, int64_t a, int64_t b)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(q, 1, a);
    if (sqlite3_bind_parameter_count(q) > 1) sqlite3_bind_int64(q, 2, b);
    sqlite3_step(q);
    sqlite3_finalize(q);
}

static int64_t count_on(bd_catalog *cat, int64_t row)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT (SELECT COUNT(*) FROM media WHERE disk_id=?1)+(SELECT COUNT(*) FROM sources WHERE disk_id=?1)",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, row);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* A row nothing is on is dropped. */
static void drop_empty(bd_catalog *cat, int64_t row)
{
    if (!row || count_on(cat, row)) return;
    run_ids(cat, "UPDATE disks SET maybe=NULL WHERE maybe=?1", row, 0);
    run_ids(cat, "DELETE FROM disks WHERE id=?1", row, 0);
}

static void put_on(bd_catalog *cat, int64_t media_id, int64_t source_id, int64_t row)
{
    if (media_id) run_ids(cat, "UPDATE media SET disk_id=?2 WHERE id=?1 AND disk_id IS NOT ?2", media_id, row);
    if (source_id) run_ids(cat, "UPDATE sources SET disk_id=?2 WHERE id=?1 AND disk_id IS NOT ?2", source_id, row);
}

/* Everything on row gone is on row keep: they are one disk. */
static void merge(bd_catalog *cat, int64_t gone, int64_t keep)
{
    if (!gone || gone == keep) return;
    run_ids(cat, "UPDATE media SET disk_id=?2 WHERE disk_id=?1", gone, keep);
    run_ids(cat, "UPDATE sources SET disk_id=?2 WHERE disk_id=?1", gone, keep);
    run_ids(cat, "UPDATE disks SET twin=MAX(twin, (SELECT twin FROM disks WHERE id=?1)) WHERE id=?2", gone, keep);
    drop_empty(cat, gone);
}

/* What the disk says now goes into its row; what it does not say now stays.
 * A volume's serial number is one of the disk's only while one thing is on
 * it. */
static void learn(bd_catalog *cat, int64_t row, const bd_disk_ident *was, const bd_disk_ident *me)
{
    bd_disk_ident now = *was;
    if (bd_serial_tells(me->serial)) {
        memcpy(now.serial, me->serial, sizeof(now.serial));
        memcpy(now.model, me->model, sizeof(now.model));
    } else if (!bd_serial_tells(now.serial) && me->model[0])
        memcpy(now.model, me->model, sizeof(now.model));
    if (me->table[0]) memcpy(now.table, me->table, sizeof(now.table));
    if (me->bytes > 0) now.bytes = me->bytes;
    if (me->volume[0] && (!now.volume[0] || count_on(cat, row) <= 1)) memcpy(now.volume, me->volume, sizeof(now.volume));
    if (memcmp(&now, was, sizeof(now)) == 0) return;
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE disks SET model=NULLIF(?2,''), serial=NULLIF(?3,''), volume_serial=NULLIF(?4,''),"
                                    " table_id=NULLIF(?5,''), bytes=NULLIF(?6,0) WHERE id=?1",
                           -1, &u, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(u, 1, row);
    sqlite3_bind_text(u, 2, now.model, -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 3, now.serial, -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 4, now.volume, -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 5, now.table, -1, SQLITE_STATIC);
    sqlite3_bind_int64(u, 6, now.bytes);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

bd_status bd_disk_resolve(bd_catalog *cat, int64_t media_id, int64_t source_id, const char *root, const bd_drive_hw *hw, int write,
                          bd_disk_where *out)
{
    bd_disk_where none;
    if (!out) out = &none;
    memset(out, 0, sizeof(*out));
    known_disks k;
    near_list l = {NULL, 0, 0};
    bd_disk_ident me, last;
    bd_disk_ident_of(hw, &me);
    int64_t own_row = 0;
    sqlite3_stmt *q;
    if (known_load(cat, &k) != 0) {
        known_free(&k);
        return bd_fail_db(cat, "read which disks the drives are on");
    }
    if (media_id || source_id) {
        if (sqlite3_prepare_v2(cat->db, media_id ? "SELECT disk_id FROM media WHERE id=?" : "SELECT disk_id FROM sources WHERE id=?", -1, &q,
                               NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, media_id ? media_id : source_id);
            if (sqlite3_step(q) == SQLITE_ROW) own_row = sqlite3_column_int64(q, 0);
            sqlite3_finalize(q);
        }
    }
    int had = media_id && bd_disk_last(cat, media_id, &last);
    near_load(cat, &k, media_id, source_id, own_row, root, hw, &l);
    disk_answer a;
    decide(&k, &l, &me, had ? &last : NULL, own_row, media_id, &a);
    out->disk = a.row;
    out->moved = a.moved;
    out->other_case = a.other_case;
    for (int i = 0; i < l.n && !out->beside; i++)
        if (l.v[i].device > 0) out->beside = l.v[i].media;
    /* Nothing said and nothing learnt: no row for it. */
    int told = me.model[0] || me.serial[0] || me.volume[0] || me.table[0] || own_row || a.beside >= 0 || a.apart;
    if (write && told && bd_exec(cat, "SAVEPOINT disk") == 0) {
        int64_t row = a.row;
        const disk_row *r = row_of(&k, row);
        int numbers = bd_serial_tells(me.serial) || me.table[0];
        if (!row) {
            if (bd_exec(cat, "INSERT INTO disks(sure) VALUES(0)") == 0) row = sqlite3_last_insert_rowid(cat->db);
            if (a.maybe) run_ids(cat, "UPDATE disks SET maybe=?2 WHERE id=?1", row, a.maybe);
        }
        int moves = row != own_row;
        put_on(cat, media_id, source_id, row);
        int members = (int)count_on(cat, row);
        /* All on this device now are on this row, with what is on theirs. */
        for (int i = 0; i < l.n; i++) {
            if (l.v[i].device <= 0 || l.v[i].row == row) continue;
            if (l.v[i].row && !is_apart(&l, l.v[i].row)) merge(cat, l.v[i].row, row);
            else put_on(cat, l.v[i].media, l.v[i].source, row);
        }
        if (a.beside >= 0 && own_row && own_row != row && !a.moved && !is_apart(&l, own_row)) merge(cat, own_row, row);
        bd_disk_ident blank;
        memset(&blank, 0, sizeof(blank));
        learn(cat, row, r ? &r->it : &blank, &me);
        /* How well it is known: by its numbers, or by being seen beside
         * the others. A drive that joins by the volume's number alone
         * takes that away. */
        if (a.beside >= 0 || a.apart || (numbers && (!r || members <= 1)))
            run_ids(cat, "UPDATE disks SET sure=1 WHERE id=?1 AND sure=0", row, 0);
        else if (a.volume && moves)
            run_ids(cat, "UPDATE disks SET sure=0 WHERE id=?1 AND sure<>0", row, 0);
        /* Two disks with one number: from now on it tells neither. */
        for (int i = -1; i < l.n; i++) {
            int64_t other = i < 0 ? a.apart : l.v[i].clash ? l.v[i].row : 0;
            if (!other || other == row) continue;
            run_ids(cat, "UPDATE disks SET twin=1, sure=1 WHERE id IN (?1,?2) AND (twin=0 OR sure=0)", row, other);
            run_ids(cat, "UPDATE disks SET maybe=NULL WHERE (id=?1 AND maybe=?2) OR (id=?2 AND maybe=?1)", row, other);
        }
        if (own_row != row) drop_empty(cat, own_row);
        if (bd_exec(cat, "RELEASE disk") != 0) {
            bd_exec(cat, "ROLLBACK TO disk");
            bd_exec(cat, "RELEASE disk");
        }
        out->disk = row;
    }
    near_free(&l);
    known_free(&k);
    return BD_OK;
}

/* a and b, readings that were taken for one disk, cannot be of one as it is now, or
 * need not be: two partition tables, two serial numbers, or two volumes that do not
 * fit on it side by side. One serial number with one table, or with a volume, is one
 * disk. total: the size of each volume. */
static int not_side_by_side(const bd_disk_ident *a, int64_t total_a, const bd_disk_ident *b, int64_t total_b, int partitions)
{
    int serials = bd_serial_tells(a->serial) && bd_serial_tells(b->serial);
    if (serials && !bd_same_serial(a->serial, b->serial)) return 1;
    if (a->table[0] && b->table[0] && (serials || !same_table(a->table, b->table))) return !same_table(a->table, b->table);
    if (!volume_tells(a->volume) || !volume_tells(b->volume) || same_nocase(a->volume, b->volume)) return 0;
    int64_t bytes = bytes_of(a) > bytes_of(b) ? bytes_of(a) : bytes_of(b);
    return partitions == 1 || (total_a > 0 && total_b > 0 && total_a <= bytes && total_b <= bytes && total_a + total_b > bytes);
}

void bd_disk_apart(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw)
{
    bd_disk_ident me, it;
    sqlite3_stmt *q;
    int64_t row = 0, total = 0, maybe = 0;
    int apart = 0, with = 0, unsure = 0;
    bd_disk_ident_of(hw, &me);
    if (sqlite3_prepare_v2(cat->db, "SELECT o.id=?1, d.id, COALESCE(o.total_bytes,0), EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=o.id),"
                                    " h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes, COALESCE(d.maybe,0), o.disk_id IS NOT d.id,"
                                    " COALESCE(o.last_root,''), o.uuid FROM media m"
                                    " JOIN disks d ON d.id=m.disk_id JOIN media o ON o.disk_id=d.id OR o.disk_id=d.maybe"
                                    " LEFT JOIN media_hardware h ON h.media_id=o.id WHERE m.id=?1 ORDER BY o.id=?1 DESC",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(q, 1, media_id);
    while (bd_row(cat, q)) {
        row = sqlite3_column_int64(q, 1);
        if (sqlite3_column_int(q, 0)) {
            total = sqlite3_column_int64(q, 2);
            maybe = sqlite3_column_int64(q, 9);
            continue;
        }
        bd_disk_ident_col(q, 4, &it);
        /* Not on its row, it is only said that they may be one disk: in two USB
         * cases, whose serial numbers say nothing of it. */
        int only_may = sqlite3_column_int(q, 10);
        if (only_may) it.serial[0] = '\0';
        const char *last = (const char *)sqlite3_column_text(q, 11);
        int there = sqlite3_column_int(q, 3) || (*last && bd_holds_media_id(cat, last, (const char *)sqlite3_column_text(q, 12)));
        int two = !there && not_side_by_side(&it, sqlite3_column_int64(q, 2), &me, total, hw->partitions);
        if (only_may) {
            /* With one volume's number they are no two partitions: the disk that was
             * emptied and set up, or a copy of it, and the other drive's copies count
             * only once that was there (drivefind.c). */
            two |= !there && volume_tells(it.volume) && same_nocase(it.volume, me.volume);
            unsure |= !two;
            continue;
        }
        /* Known to be on it now: plugged in with it, or beside it by the numbers. */
        if (two) apart = 1;
        else with = 1;
    }
    sqlite3_finalize(q);
    if (maybe && !unsure && !with) {
        run_ids(cat, "UPDATE disks SET twin=1, sure=1 WHERE id IN (?1,?2)", row, maybe);
        run_ids(cat, "UPDATE disks SET maybe=NULL WHERE id=?1", row, 0);
    }
    if (!apart || with || bd_exec(cat, "SAVEPOINT apart") != 0) return;
    bd_disk_ident blank;
    memset(&blank, 0, sizeof(blank));
    if (bd_exec(cat, "INSERT INTO disks(sure) VALUES(1)") == 0) {
        int64_t own = sqlite3_last_insert_rowid(cat->db);
        put_on(cat, media_id, 0, own);
        learn(cat, own, &blank, &me);
        run_ids(cat, "UPDATE disks SET twin=1, sure=1 WHERE id IN (?1,?2)", row, own);
        run_ids(cat, "UPDATE disks SET maybe=NULL WHERE id=?1 OR maybe=?1", own, 0);
        /* What the row said last is the new one's: it says again what the one left on it did. */
        if (sqlite3_prepare_v2(cat->db, "SELECT h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes FROM media m JOIN media_hardware h ON h.media_id=m.id"
                                        " WHERE m.disk_id=?1 ORDER BY m.last_seen_ms DESC LIMIT 1", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(q, 1, row);
            int got = sqlite3_step(q) == SQLITE_ROW;
            if (got) bd_disk_ident_col(q, 0, &it);
            sqlite3_finalize(q);
            if (got) {
                known_disks k;
                if (known_load(cat, &k) == 0) {
                    disk_row *r = row_of(&k, row);
                    if (r) learn(cat, row, &r->it, &it);
                }
                known_free(&k);
            }
        }
    }
    if (bd_exec(cat, "RELEASE apart") != 0) {
        bd_exec(cat, "ROLLBACK TO apart");
        bd_exec(cat, "RELEASE apart");
    }
}

void bd_disk_read_anew(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t row = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT disk_id FROM media WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(q, 1, media_id);
        if (sqlite3_step(q) == SQLITE_ROW) row = sqlite3_column_int64(q, 0);
        sqlite3_finalize(q);
    }
    run_ids(cat, "DELETE FROM media_hardware WHERE media_id=?1", media_id, 0);
    /* Alone on its disk, it stays there as long as the disk does not read as another
     * one (decide): that it is not the disk of a drive that shows the same numbers was
     * seen, or said, and formatting it changes nothing of that. */
    if (count_on(cat, row) <= 1) return;
    run_ids(cat, "UPDATE media SET disk_id=NULL WHERE id=?1", media_id, 0);
}

int64_t bd_media_same_disk(bd_catalog *cat, const char *root, char *label, size_t cap)
{
    if (label && cap) label[0] = '\0';
    bd_drive_hw hw;
    int rc = read_disk(root, &hw);
    if (rc != 0 && !hw.disk_now[0]) return 0;
    bd_disk_where w;
    if (bd_disk_resolve(cat, 0, 0, root, &hw, 0, &w) != BD_OK) return 0;
    sqlite3_stmt *q;
    int64_t id = 0, total = 0, freeb = 0;
    bd_disk_ident me, it;
    bd_disk_ident_of(&hw, &me);
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.id, m.label, m.id=?2 OR EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id), COALESCE(m.total_bytes,0),"
                                    " h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes FROM media m LEFT JOIN media_hardware h ON h.media_id=m.id"
                                    " WHERE m.secondary=0 AND m.retired_ms IS NULL AND (m.disk_id=?1 OR m.id=?2) ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    if (w.disk) sqlite3_bind_int64(q, 1, w.disk);
    sqlite3_bind_int64(q, 2, w.beside);
    while (!id && bd_row(cat, q)) {
        /* Another disk in the same dock, once it is a drive (bd_disk_apart). */
        bd_disk_ident_col(q, 4, &it);
        if (!sqlite3_column_int(q, 2) && not_side_by_side(&it, sqlite3_column_int64(q, 3), &me, total, hw.partitions)) continue;
        id = sqlite3_column_int64(q, 0);
        if (label && cap) snprintf(label, cap, "%s", (const char *)sqlite3_column_text(q, 1));
    }
    sqlite3_finalize(q);
    return id;
}

/* ---- How a drive stands --------------------------------------------------- */

/* Everything below that says what media.standing means is in these. */
static int counts(int s)
{
    return !(s & ~(BD_STAND_MAYBE_WIPED | BD_STAND_READ_ERRORS));
}

/* Nothing can come from it: lost, broken or wiped. */
static int gone(int s)
{
    return (s & (BD_STAND_LOST | BD_STAND_BROKEN | BD_STAND_WIPED)) != 0;
}

/* bd_media_info.uncounted, but for 1 (its disk is a backup root's). */
static int uncounted(int s)
{
    return s & BD_STAND_FAILING       ? 2
           : s & BD_STAND_WIPED       ? 5
           : s & BD_STAND_HIT         ? 6
           : s & BD_STAND_MOVED       ? 7
           : s & BD_STAND_TOLD_APART  ? 10
           : s & BD_STAND_LIKELY_WIPED ? 8
           : s & BD_STAND_DOUBT       ? 3
           : s & BD_STAND_TEST_FAILED ? 4
                                      : 0;
}

/* bd_media_suspect: nothing while it is wiped, and what it was holds again
 * when it turns up. */
static int doubt(int s)
{
    return s & BD_STAND_WIPED ? 0 : s & BD_STAND_TWICE ? 1 : s & BD_STAND_OTHER_DISK ? 2 : s & BD_STAND_OLDER ? 3 : 0;
}

static void standing_fn(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    (void)argc;
    int s = sqlite3_value_int(argv[0]), what = (int)(intptr_t)sqlite3_user_data(ctx);
    if (what == 4) {
        if (s & BD_STAND_BROKEN) sqlite3_result_text(ctx, "broken", -1, SQLITE_STATIC);
        else if (s & BD_STAND_LOST) sqlite3_result_text(ctx, "lost", -1, SQLITE_STATIC);
        return;
    }
    sqlite3_result_int(ctx, what == 0 ? counts(s) : what == 1 ? gone(s) : what == 2 ? uncounted(s) : what == 3 ? doubt(s)
                                                                      : what == 5 ? (s & BD_STAND_WIPED) != 0
                                                                      : what == 6 ? (s & BD_STAND_TOLD_APART ? 3 : s & BD_STAND_LIKELY_WIPED ? 2 : (s & BD_STAND_MAYBE_WIPED) != 0)
                                                                      : what == 7 ? (s & BD_STAND_HIT) != 0
                                                                      : what == 9 ? (s & BD_STAND_MOVED) != 0
                                                                                  : (s & BD_STAND_READ_ERRORS) != 0);
}

int bd_drives_sql(bd_catalog *cat)
{
    static const char *const names[] = {"drive_counts", "drive_gone", "drive_uncounted", "drive_doubt", "drive_lost_why", "drive_wiped",
                                        "drive_maybe_wiped", "drive_hit", "drive_read_errors", "drive_moved"};
    for (int i = 0; i < 10; i++)
        if (sqlite3_create_function_v2(cat->db, names[i], 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC | SQLITE_INNOCUOUS, (void *)(intptr_t)i,
                                       standing_fn, NULL, NULL, NULL) != SQLITE_OK)
            return -1;
    /* Worked out as it is asked, and kept nowhere. */
    return bd_drive_times_sql(cat) != 0 ? -1 : bd_exec(cat,
                   "CREATE TEMP VIEW IF NOT EXISTS same_disk AS SELECT m.id AS media_id, s.id AS source_id FROM main.media m"
                   " JOIN main.sources s ON s.disk_id=m.disk_id WHERE s.active<>0;");
}

static int standing_of(bd_catalog *cat, int64_t media_id, int *secondary)
{
    sqlite3_stmt *q;
    int s = 0;
    if (secondary) *secondary = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT standing, secondary FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) {
        s = sqlite3_column_int(q, 0);
        if (secondary) *secondary = sqlite3_column_int(q, 1);
    }
    sqlite3_finalize(q);
    return s;
}

int bd_drive_counts(bd_catalog *cat, int64_t media_id)
{
    int extra, s = standing_of(cat, media_id, &extra);
    return !extra && counts(s);
}

int bd_drive_stands(bd_catalog *cat, int64_t media_id, int bits)
{
    return (standing_of(cat, media_id, NULL) & bits) != 0;
}

int bd_drive_stand(bd_catalog *cat, int64_t media_id, int set, int clear)
{
    sqlite3_stmt *u;
    int hit = (set & BD_STAND_HIT) && !bd_drive_stands(cat, media_id, BD_STAND_HIT);
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET standing=(standing & ~?3) | ?2, wiped_ms=CASE WHEN ((standing & ~?3) | ?2) & 4 THEN"
                                    " COALESCE(wiped_ms, ?4) END WHERE id=?1 AND standing<>((standing & ~?3) | ?2)",
                           -1, &u, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_int(u, 2, set);
    sqlite3_bind_int(u, 3, clear);
    sqlite3_bind_int64(u, 4, bd_now_ms());
    int changed = sqlite3_step(u) == SQLITE_DONE && sqlite3_changes(cat->db) > 0;
    sqlite3_finalize(u);
    if (changed && hit) bd_ransom_raise(cat, media_id);
    if (changed && (set & (BD_STAND_LOST | BD_STAND_BROKEN | BD_STAND_WIPED))) bd_given_copies_told(cat);
    return changed;
}

int bd_drive_doubt(bd_catalog *cat, int64_t media_id, int bit, const char *root, const char *other_root)
{
    /* Two disks at once says more than another serial number: it is kept. */
    if (bit != BD_STAND_TWICE && bd_drive_stands(cat, media_id, BD_STAND_DOUBT)) return 0;
    bd_drive_stand(cat, media_id, bit, 0);
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET doubt_root=NULLIF(?2,''), doubt_other=NULLIF(?3,'') WHERE id=?1", -1, &u, NULL) !=
        SQLITE_OK)
        return 0;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_text(u, 2, root ? root : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 3, other_root ? other_root : "", -1, SQLITE_STATIC);
    int ok = sqlite3_step(u) == SQLITE_DONE;
    sqlite3_finalize(u);
    return ok;
}

void bd_drive_doubt_over(bd_catalog *cat, int64_t media_id)
{
    if (bd_drive_stand(cat, media_id, 0, BD_STAND_DOUBT | BD_STAND_WIPED | BD_STAND_MAYBE_WIPED | BD_STAND_MOVED | BD_STAND_LIKELY_WIPED | BD_STAND_TOLD_APART | BD_STAND_HIT))
        run_ids(cat, "UPDATE media SET doubt_root=NULL, doubt_other=NULL, seen_at=NULL, belongs_at=NULL WHERE id=?1", media_id, 0);
}

int bd_media_suspect(bd_catalog *cat, int64_t media_id, char **root, char **other_root)
{
    sqlite3_stmt *q;
    int why = 0;
    if (root) *root = NULL;
    if (other_root) *other_root = NULL;
    if (sqlite3_prepare_v2(cat->db, "SELECT standing, doubt_root, doubt_other FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW && (why = doubt(sqlite3_column_int(q, 0))) != 0) {
        if (root && sqlite3_column_text(q, 1)) *root = bd_strdup((const char *)sqlite3_column_text(q, 1));
        if (other_root && sqlite3_column_text(q, 2)) *other_root = bd_strdup((const char *)sqlite3_column_text(q, 2));
    }
    sqlite3_finalize(q);
    return why;
}
