/* Where the drives that are not plugged in with their ID file are.
 *
 * A drive is known by its ID file, BRODALF/<database id>/BRODALF.media. When
 * that is not where it was, the drive is away, or its disk is plugged in and
 * the copies are not where they belong. This file tells the two apart, for
 * all who ask (bd_media_note_wiped, bd_media_match_disk, bd_media_init,
 * bd_media_erased, the command line and the window app):
 *
 *   - its disk is looked for where the drive was last and on every other
 *     volume plugged in, by what the disk says of itself (disk_is): its serial
 *     number, its partition table's ID, its volume's serial number, its size;
 *   - on a disk that is the drive's, or may be, this database's folder is
 *     looked for under other names and in other folders (moved_look), before
 *     anything is called wiped: a person who tidies the drive moves it like
 *     any other;
 *   - then it stands as moved (its folder found: BD_STAND_MOVED, with where it
 *     is and where it belongs), as wiped (surely its disk, no folder), as
 *     likely wiped (the disk says too little to be sure), or it is away.
 *
 * None of the three counts: a copy that is not where BRODALF looks for it is
 * not known to be there. A disk that may be the drive's by its place alone,
 * and says nothing at all of itself, is only told of (BD_STAND_MAYBE_WIPED).
 * docs/DESIGN.md, "A drive that is not where it was". */
#include "disks.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* ---- Is this disk that drive's? ------------------------------------------- */

static int same_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

static int volume_tells(const char *s)
{
    return strlen(s) >= 4 && strspn(s, "0- ") < strlen(s);
}

static int one_number(bd_catalog *cat, const char *sql, int64_t id, const char *text, int64_t n, int64_t other)
{
    sqlite3_stmt *q;
    int is = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, id);
    if (sqlite3_bind_parameter_count(q) > 1) sqlite3_bind_text(q, 2, text ? text : "", -1, SQLITE_STATIC);
    if (sqlite3_bind_parameter_count(q) > 2) sqlite3_bind_int64(q, 3, n);
    if (sqlite3_bind_parameter_count(q) > 3) sqlite3_bind_int64(q, 4, other);
    if (sqlite3_step(q) == SQLITE_ROW) is = sqlite3_column_int(q, 0) != 0;
    sqlite3_finalize(q);
    return is;
}

/* The volume is the one another drive was last read on, or a backup root. Not that of
 * whose, the drive that the disk is set up as; 0 none. */
static int volume_is_anothers(bd_catalog *cat, int64_t media_id, const bd_disk_ident *me, int64_t whose)
{
    return volume_tells(me->volume) &&
           one_number(cat,
                      "SELECT EXISTS(SELECT 1 FROM media_hardware WHERE media_id NOT IN (?1,?4) AND upper(trim(volume_serial))=upper(trim(?2)) AND COALESCE(disk_bytes,0)=?3)"
                      " OR (?1<>0 AND EXISTS(SELECT 1 FROM sources s JOIN disks d ON d.id=s.disk_id WHERE s.active<>0 AND upper(trim(d.volume_serial))=upper(trim(?2))"
                      "  AND COALESCE(d.bytes,0)=?3))",
                      media_id, me->volume, me->bytes, whose);
}

/* Two sizes of one volume: another file system takes a little more or less. */
static int as_big(int64_t a, int64_t b)
{
    int64_t big = a > b ? a : b;
    return a > 0 && b > 0 && big - (a > b ? b : a) <= big / 50;
}

static int64_t total_of(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    int64_t n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(total_bytes,0) FROM media WHERE id=?", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, media_id);
    if (sqlite3_step(q) == SQLITE_ROW) n = sqlite3_column_int64(q, 0);
    sqlite3_finalize(q);
    return n;
}

/* ---- The disks that look like a drive's ----------------------------------- */

/* A disk without the drive's copies that looks like the drive's own is that drive,
 * wiped, or another disk. Everything that is done with that is this one table, by
 * how alike the two are (likeness), what the person said of the disk, and whether the
 * drive itself was plugged in since:
 *
 *   likeness        said of the disk             drive seen   the drive's copies
 *   other           -                            -            count; nothing is said
 *   may be          nothing yet                  no           do not count: "not sure", never "gone";
 *                                                             is it that drive, wiped? (ALIKE_ASK)
 *   may be          another one: a new drive,    no           do not count: plug the drive in once
 *                   some other drive wiped, or                (ALIKE_TOLD); nothing is asked again
 *                   not for backups
 *   may be, surely  whatever                     yes          count, and that disk is never taken for
 *                                                             it again (ALIKE_APART)
 *   may be, surely  that drive, wiped            no           are gone, and the disk is the drive now;
 *                                                             the others that it may be: as "another one"
 *   may be, surely  that drive, wiped            yes          it was not so: found on the disk that turned
 *                                                             up (bd_media_older_folders)
 *   surely          nothing, or another one      no           are gone (BD_STAND_WIPED)
 *
 * What was said of a disk is kept for each drive that it looks like, and goes by the
 * numbers of the disk that are not the drive's own too. It never makes copies count:
 * only the drive itself does. */
enum { ALIKE_ASK = '?', ALIKE_TOLD = 'n', ALIKE_APART = 'x' };

typedef struct {
    int state;
    bd_disk_ident is;
    char *place; /* where it was seen last without the copies */
    int64_t met; /* when it was first met; 0 not known (databases before 0.29.1) */
} alike_disk;

typedef struct { alike_disk *v; int n, cap; } alike_list;

static void alike_free(alike_list *l)
{
    for (int i = 0; i < l->n; i++) free(l->v[i].place);
    free(l->v);
    memset(l, 0, sizeof(*l));
}

static void alike_key(char key[48], int64_t media_id)
{
    snprintf(key, 48, "alike_disks:%lld", (long long)media_id);
}

static void one_line(char *s)
{
    for (; *s; s++)
        if (*s == '|' || *s == '\n') *s = ' ';
}

static alike_disk *alike_add(alike_list *l, int state, const bd_disk_ident *is, const char *place)
{
    if (l->n == l->cap) {
        alike_disk *more = realloc(l->v, (size_t)(l->cap ? l->cap * 2 : 8) * sizeof(*more));
        if (!more) return NULL;
        l->v = more;
        l->cap = l->cap ? l->cap * 2 : 8;
    }
    alike_disk *d = &l->v[l->n++];
    d->state = state;
    d->is = *is;
    one_line(d->is.model);
    one_line(d->is.serial);
    one_line(d->is.volume);
    one_line(d->is.table);
    d->place = bd_strdup(place ? place : "");
    if (d->place) one_line(d->place);
    d->met = bd_now_ms();
    return d;
}

/* The n-th field of a line, up to the next '|' or the end; the last one is all that is left. */
static void field(const char *line, size_t len, int n, char *out, size_t cap)
{
    const char *end = line + len;
    for (; n && line < end; n--) {
        const char *bar = memchr(line, '|', (size_t)(end - line));
        line = bar ? bar + 1 : end;
    }
    const char *bar = memchr(line, '|', (size_t)(end - line));
    snprintf(out, cap, "%.*s", (int)((bar ? bar : end) - line), line);
}

/* A line for each disk: "<state>|<volume>|<partition table>|<serial>|<model>|<bytes>|<place>|<first met>". */
static void alike_parse(const char *at, alike_list *l)
{
    while (at && *at) {
        size_t len = strcspn(at, "\n");
        char state[4], bytes[32], met[32], place[2048];
        bd_disk_ident is;
        memset(&is, 0, sizeof(is));
        field(at, len, 0, state, sizeof(state));
        field(at, len, 1, is.volume, sizeof(is.volume));
        field(at, len, 2, is.table, sizeof(is.table));
        field(at, len, 3, is.serial, sizeof(is.serial));
        field(at, len, 4, is.model, sizeof(is.model));
        field(at, len, 5, bytes, sizeof(bytes));
        field(at, len, 6, place, sizeof(place));
        field(at, len, 7, met, sizeof(met));
        is.bytes = strtoll(bytes, NULL, 10);
        alike_disk *d = state[0] ? alike_add(l, state[0], &is, place) : NULL;
        if (d) d->met = strtoll(met, NULL, 10);
        at += len + (at[len] != '\0');
    }
}

static void alike_load(bd_catalog *cat, int64_t media_id, alike_list *l)
{
    char key[48];
    sqlite3_stmt *q;
    memset(l, 0, sizeof(*l));
    alike_key(key, media_id);
    if (sqlite3_prepare_v2(cat->db, "SELECT value FROM settings WHERE key=?", -1, &q, NULL) != SQLITE_OK) return;
    sqlite3_bind_text(q, 1, key, -1, SQLITE_STATIC);
    if (sqlite3_step(q) == SQLITE_ROW) alike_parse((const char *)sqlite3_column_text(q, 0), l);
    sqlite3_finalize(q);
}

/* How many are kept: of those known to be other disks, the ones met last. */
enum { ALIKE_MOST = 200 };

static void alike_keep(bd_catalog *cat, int64_t media_id, const alike_list *l)
{
    char key[48], *text = bd_strdup("");
    int skip = 0;
    alike_key(key, media_id);
    for (int i = 0; i < l->n; i++) skip += l->v[i].state == ALIKE_APART;
    skip = skip > ALIKE_MOST ? skip - ALIKE_MOST : 0;
    for (int i = 0; i < l->n && text; i++) {
        const alike_disk *d = &l->v[i];
        if (d->state == ALIKE_APART && skip-- > 0) continue;
        char *more = bd_sprintf("%s%c|%s|%s|%s|%s|%lld|%s|%lld\n", text, d->state, d->is.volume, d->is.table, d->is.serial, d->is.model, (long long)d->is.bytes,
                                d->place ? d->place : "", (long long)d->met);
        free(text);
        text = more;
    }
    if (text && *text) bd_setting_set(cat, key, text);
    else if (text) bd_setting_del(cat, key);
    free(text);
}

/* The disk me is the one in d: all it says is the same, or a number that is not the
 * drive's own too. was: the drive's last reading. */
static int alike_is(bd_catalog *cat, const alike_disk *d, const bd_disk_ident *was, const bd_disk_ident *me)
{
    if (same_nocase(d->is.volume, me->volume) && same_nocase(d->is.table, me->table) && bd_same_serial(d->is.serial, me->serial) &&
        bd_same_serial(d->is.model, me->model) && d->is.bytes == me->bytes)
        return 1;
    if (!bd_disk_sizes_fit(d->is.bytes, me->bytes)) return 0;
    /* The drive's own volume: whatever the case that it is in says. */
    if (volume_tells(me->volume) && same_nocase(was->volume, me->volume)) return 0;
    if (volume_tells(me->volume) && same_nocase(d->is.volume, me->volume)) return 1;
    if (me->table[0] && same_nocase(d->is.table, me->table) && was->table[0] && !same_nocase(was->table, me->table)) return 1;
    return bd_serial_tells(me->serial) && bd_same_serial(d->is.serial, me->serial) && bd_serial_tells(was->serial) && !bd_same_serial(was->serial, me->serial) &&
           !bd_serial_shared(cat, me);
}

static alike_disk *alike_of(bd_catalog *cat, const alike_list *l, const bd_disk_ident *was, const bd_disk_ident *me)
{
    for (int i = l->n - 1; i >= 0; i--)
        if (alike_is(cat, &l->v[i], was, me)) return &l->v[i];
    return NULL;
}

/* What is known of the disk me for the drive: one of ALIKE_..., 0 nothing. */
static int alike_state(bd_catalog *cat, int64_t media_id, const bd_disk_ident *was, const bd_disk_ident *me)
{
    alike_list l;
    alike_load(cat, media_id, &l);
    const alike_disk *d = alike_of(cat, &l, was, me);
    int state = d ? d->state : 0;
    alike_free(&l);
    return state;
}

int bd_told_apart(bd_catalog *cat, int64_t media_id, const bd_disk_ident *me)
{
    bd_disk_ident was;
    bd_disk_last(cat, media_id, &was);
    int state = alike_state(cat, media_id, &was, me);
    return state == ALIKE_TOLD || state == ALIKE_APART;
}

/* The disk me, at place, is one that looks like the drive's: what is known of it from
 * now on. A question does not take back what was said. at: when it was met, 0 now.
 * 1 when that is news. */
static int alike_note(bd_catalog *cat, int64_t media_id, const bd_disk_ident *was, const bd_disk_ident *me, const char *place, int state, int64_t at)
{
    alike_list l;
    alike_load(cat, media_id, &l);
    alike_disk *d = alike_of(cat, &l, was, me);
    int news = !d || (state != ALIKE_ASK && d->state != state && d->state != ALIKE_APART);
    int moved = d && state == ALIKE_ASK && d->state == ALIKE_ASK && d->place && strcmp(d->place, place) != 0;
    if (news || moved) {
        int keep = d ? (int)(d - l.v) : -1;
        int64_t met = d ? d->met : 0;
        if (keep >= 0) { /* what it says of itself now, as the last one */
            free(l.v[keep].place);
            memmove(&l.v[keep], &l.v[keep + 1], (size_t)(l.n - keep - 1) * sizeof(*l.v));
            l.n--;
        }
        alike_disk *now = alike_add(&l, state, me, place);
        if (now && (d || at)) now->met = d ? met : at;
        alike_keep(cat, media_id, &l);
    }
    alike_free(&l);
    return news;
}

/* d is another disk than the drive's own, me, by what the two say. */
static int alike_told(const alike_disk *d, const bd_disk_ident *me)
{
    int volumes = volume_tells(d->is.volume) && volume_tells(me->volume), one_volume = volumes && same_nocase(d->is.volume, me->volume);
    return (bd_serial_tells(d->is.serial) && bd_serial_tells(me->serial) && !bd_same_serial(d->is.serial, me->serial)) || (volumes && !one_volume) ||
           (!one_volume && d->is.table[0] && me->table[0] && !same_nocase(d->is.table, me->table));
}

/* The drive itself is there, on the disk me: all that looked like it are other disks,
 * and are known by the numbers that the drive's own does not have. Only those met
 * before that, as not known when counts as before; and with all 0 none that is known
 * for another one already. 1 when something changed. */
static int alike_settled(alike_list *l, const bd_disk_ident *me, int64_t seen, int all)
{
    int n = 0, news = 0;
    for (int i = 0; i < l->n; i++) {
        alike_disk *d = &l->v[i];
        int before = d->met < seen && (all || d->state != ALIKE_APART), told = !before || alike_told(d, me);
        if (before && d->state != ALIKE_APART) news = 1;
        if (!told) {
            news = 1;
            free(d->place);
            continue;
        }
        if (before && d->state != ALIKE_APART) {
            d->state = ALIKE_APART;
            if (d->place) d->place[0] = '\0';
        }
        l->v[n++] = *d;
    }
    l->n = n;
    return news;
}

static void alike_settle(bd_catalog *cat, int64_t media_id, const bd_disk_ident *me)
{
    alike_list l;
    alike_load(cat, media_id, &l);
    if (alike_settled(&l, me, INT64_MAX, 1)) alike_keep(cat, media_id, &l);
    alike_free(&l);
}

/* How alike the disk that hw was read of, with a volume of total bytes and none of
 * the drive's copies, is to the drive's own: 2 surely it; 1 it may be; 0 another
 * one. Surely only where two numbers that do not come from one another agree, and
 * none speaks against it: the maker's serial number, and what partitioning or
 * formatting gave the disk. The latter alone are the same on every disk that one
 * image was written to, as cheap sticks are made, and the serial number of a dock,
 * a USB case or a card reader is that of every disk in it. in_place: the drive was
 * last seen there. A volume somewhere else is held against more: a disk has
 * several partitions. whose: the drive that the disk is set up as, or 0. */
static int likeness(bd_catalog *cat, int64_t media_id, const bd_disk_ident *was, const bd_disk_ident *me, const bd_drive_hw *hw, int64_t total, int in_place, int64_t whose)
{
    if (!bd_disk_sizes_fit(was->bytes, me->bytes)) return 0;
    int vol = volume_tells(was->volume) && same_nocase(was->volume, me->volume);
    int known = was->bytes > 0 && me->bytes > 0;
    int was_tells = bd_serial_tells(was->serial), me_tells = bd_serial_tells(me->serial);
    /* A drive in a virtual disk file, whose disk is the one that holds the
     * file: another such file shows the same disk. */
    int shared = me_tells && (hw->virtual_file || bd_serial_shared(cat, me));
    int big = as_big(total_of(cat, media_id), total), several = hw->partitions > 1, one = hw->partitions == 1;
    int new_table = was->table[0] && me->table[0], same_table = 0;
    bd_disk_ident a = *was, b = *me; /* the volume is new on a formatted disk */
    a.volume[0] = b.volume[0] = '\0';
    bd_disk_same same = bd_disk_compare(&a, &b, 1);
    if (new_table) {
        a.serial[0] = b.serial[0] = '\0';
        new_table = bd_disk_compare(&a, &b, 1) == BD_DISK_OTHER;
        same_table = !new_table && !hw->virtual_file; /* of a virtual disk it is that of the disk that holds the file */
    }
    int serial = was_tells && me_tells && same == BD_DISK_SERIAL;
    if (!vol && volume_is_anothers(cat, media_id, me, whose)) return 0;
    if (serial && !shared && !new_table && (vol || (same_table && (in_place ? !several || big : one)))) return known && volume_tells(me->volume) ? 2 : 1;
    /* One of the same make and size that says no number, where the numbers
     * partitioning gave it are others: partitioned anew, or another one. */
    int alike = !was_tells && !me_tells && known && was->bytes == me->bytes && bd_same_serial(was->model, me->model);
    if (in_place) {
        if (was_tells && me_tells) return serial || same == BD_DISK_CASE;
        if (same == BD_DISK_OTHER) return alike;
        /* A disk that says a serial number where the drive's said none. */
        return !me_tells || same == BD_DISK_TABLE || vol;
    }
    if (!known || !volume_tells(me->volume)) return 0;
    if (vol) return same != BD_DISK_OTHER;
    if (same_table) return !several || big; /* it, formatted, or the partition beside it */
    if (serial) return new_table || big;
    return alike && me->model[0];
}

/* ... and 0 for one that is known to be another disk, or was said to be. */
static int disk_is(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, int64_t total, int in_place)
{
    bd_disk_ident me, was;
    bd_disk_ident_of(hw, &me);
    bd_disk_last(cat, media_id, &was);
    int state = alike_state(cat, media_id, &was, &me);
    return state == ALIKE_TOLD || state == ALIKE_APART ? 0 : likeness(cat, media_id, &was, &me, hw, total, in_place, 0);
}

/* What the disk at root says of itself. */
static void hw_at(const char *root, bd_drive_hw *hw)
{
    if (bd_test_hw_read) bd_test_hw_read(root, hw);
    else bd_drive_hw_identity(root, hw);
}

int bd_wiped_disk_is(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    int64_t total = 0, freeb = 0;
    hw_at(root, &hw);
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    return disk_is(cat, media_id, &hw, total, 1);
}

/* A folder of the drive's from before it was set up again is there: the disk at root
 * is the one it was set up on since, by its volume, which formatting makes anew, and
 * a folder from before does not come back on. A disk that says no volume: surely it. */
int bd_volume_of_its_own(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    bd_disk_ident me, was;
    hw_at(root, &hw);
    bd_disk_ident_of(&hw, &me);
    bd_disk_last(cat, media_id, &was);
    int is = bd_wiped_disk_is(cat, media_id, root);
    if (bd_serial_tells(was.serial) && bd_serial_tells(me.serial) && !bd_same_serial(was.serial, me.serial)) return 0;
    return volume_tells(was.volume) && volume_tells(me.volume) ? is && same_nocase(was.volume, me.volume) : is == 2;
}

/* ---- This database's folder, somewhere else ------------------------------- */

/* How long it is looked for: before a drive is called wiped, and before it is
 * set up again or a database is given up; and how many folders are listed. */
enum { MOVED_MS = 2500, MOVED_LONG_MS = 10000, MOVED_FOLDERS = 5000, MOVED_WAITING = 20000 };

#ifdef _WIN32
#define SEP "\\"
#else
#define SEP "/"
#endif

static char *path_in(const char *folder, const char *name)
{
    size_t n = strlen(folder);
    return bd_sprintf("%s%s%s", folder, n && (folder[n - 1] == '/' || folder[n - 1] == '\\') ? "" : SEP, name);
}

static int is_sep(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

/* The folder above, malloc'd; NULL at a top. */
static char *above(const char *path)
{
    size_t n = strlen(path);
    while (n && is_sep(path[n - 1])) n--;
    while (n && !is_sep(path[n - 1])) n--;
    if (!n) return NULL;
    size_t with = n; /* "X:\" and "/" keep theirs */
    while (n > 1 && is_sep(path[n - 1])) n--;
    if (path[n - 1] == ':' || (n == 1 && is_sep(path[0]))) n = with;
    char *up = bd_sprintf("%.*s", (int)n, path);
    return up && strlen(up) < strlen(path) ? up : (free(up), NULL);
}

/* path is in the folder top: what is left of it, "" that folder itself; or
 * NULL. */
static const char *on_volume(const char *path, const char *top)
{
    size_t n = strlen(top);
    while (n && is_sep(top[n - 1])) n--;
    for (size_t k = 0; k < n; k++)
#ifdef _WIN32
        if (tolower((unsigned char)path[k]) != tolower((unsigned char)top[k]) && !(is_sep(path[k]) && is_sep(top[k]))) return NULL;
#else
        if (path[k] != top[k]) return NULL;
#endif
    if (path[n] && !is_sep(path[n])) return NULL;
    path += n;
    while (is_sep(*path)) path++;
    return path;
}

static const char *name_of(const char *path)
{
    const char *last = path;
    for (const char *p = path; *p; p++)
        if (is_sep(*p) && p[1]) last = p + 1;
    return last;
}

/* text has the word, in any letter case. */
static int has_word(const char *text, const char *word)
{
    size_t n = strlen(word);
    for (; strlen(text) >= n; text++) {
        size_t i = 0;
        while (i < n && tolower((unsigned char)text[i]) == tolower((unsigned char)word[i])) i++;
        if (i == n) return 1;
    }
    return 0;
}

/* name has a database id in it. */
static int has_id(const char *name)
{
    for (; strlen(name) >= 36; name++) {
        int k = 0;
        for (; k < 36; k++) {
            int dash = k == 8 || k == 13 || k == 18 || k == 23;
            if (dash ? name[k] != '-' : !isxdigit((unsigned char)name[k])) break;
        }
        if (k == 36) return 1;
    }
    return 0;
}

typedef struct { char *path; int depth, ours; } waiting;

typedef struct {
    waiting *v;
    size_t n, cap, at;
    int64_t until;
    int listed, partly;
    /* The folder listed now. */
    const char *folder;
    int depth, ours, id_file;
} moved_walk;

static void walk_add(moved_walk *w, const char *name, int depth, int ours)
{
    if (w->n - w->at >= MOVED_WAITING) {
        w->partly = 1;
        return;
    }
    if (w->n == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 64;
        waiting *more = realloc(w->v, cap * sizeof(*more));
        if (!more) {
            w->partly = 1;
            return;
        }
        w->v = more;
        w->cap = cap;
    }
    char *path = name ? path_in(w->folder, name) : bd_strdup(w->folder);
    if (!path) return;
    size_t at = w->n;
    if (ours) { /* the likely ones first */
        for (at = w->at; at < w->n && w->v[at].ours; at++) {}
        memmove(&w->v[at + 1], &w->v[at], (w->n - at) * sizeof(*w->v));
    }
    w->n++;
    w->v[at].path = path;
    w->v[at].depth = depth;
    w->v[at].ours = ours;
}

static int walk_name(void *ctx, const char *name, int is_dir)
{
    moved_walk *w = ctx;
    if (!is_dir) {
        w->id_file |= same_nocase(name, BD_MEDIA_FILE);
    } else if (name[0] != '.' && name[0] != '$' && !same_nocase(name, "System Volume Information")) {
        /* The folders of the top and those in them; one more where the name
         * is BRODALF's, and a database's own in any of them. */
        int ours = has_id(name) ? 2 : has_word(name, BD_MEDIA_DIR) ? 1 : 0, depth = w->depth + 1;
        if (depth <= 2 || (ours && depth <= 4)) walk_add(w, name, depth, ours);
    }
    if (bd_now_ms() < w->until) return 0;
    w->partly = 1;
    return 1;
}

/* fn for each folder under base that is one of a database's: it holds a drive
 * ID file, or its name has a database's id; not 0: stop. 1 when all was looked
 * at. */
typedef int (*moved_fn)(void *ctx, const char *folder, int id_file);

static int moved_look(const char *base, int64_t ms, moved_fn fn, void *ctx)
{
    moved_walk w;
    memset(&w, 0, sizeof(w));
    w.until = bd_now_ms() + ms;
    w.folder = base;
    walk_add(&w, NULL, 0, 0);
    int stop = 0;
    while (w.at < w.n && !stop) {
        waiting one = w.v[w.at++];
        if (w.listed++ >= MOVED_FOLDERS || bd_now_ms() >= w.until) w.partly = stop = 1;
        w.folder = one.path;
        w.depth = one.depth;
        w.ours = one.ours;
        w.id_file = 0;
        if (!stop) bd_list_kinds(one.path, walk_name, &w);
        if (!stop && one.depth && (w.id_file || one.ours == 2)) stop = fn(ctx, one.path, w.id_file) != 0;
        free(one.path);
    }
    while (w.at < w.n) free(w.v[w.at++].path);
    free(w.v);
    return !w.partly;
}

typedef struct {
    bd_catalog *cat;
    const char *root, *own; /* own: where the folder belongs */
    int64_t media_id;
    char *found, *weak; /* weak: named for this database, with no ID file */
    int64_t whose;
} moved_ctx;

static int moved_cb(void *ctx, const char *folder, int id_file)
{
    moved_ctx *m = ctx;
    if (bd_same_root(folder, m->own)) return 0;
    if (!id_file) {
        if (!m->weak && has_word(name_of(folder), m->cat->uuid)) m->weak = bd_strdup(folder);
        return 0;
    }
    char *path = path_in(folder, BD_MEDIA_FILE);
    bd_media_file mf;
    int64_t whose = 0;
    int is = path && bd_media_file_read(path, &mf) == 0 && same_nocase(mf.catalog_uuid, m->cat->uuid) && !mf.secondary &&
             !bd_media_id_stale(m->cat, &mf);
    free(path);
    if (!is) return 0;
    whose = bd_media_id_for_uuid(m->cat, mf.media_uuid);
    if (m->media_id ? whose != m->media_id : 0) return 0;
    if (!m->media_id) {
        /* Set up there, in a folder of that disk; or a copy of a drive's folder
         * that is on another disk. */
        char *up = above(folder), *top = up ? above(up) : NULL, *last = whose ? bd_media_last_root(m->cat, whose) : NULL;
        char *inside = path_in(m->root, BD_MEDIA_DIR);
        int there = top && last && *last && same_nocase(name_of(folder), m->cat->uuid) && strcmp(name_of(up), BD_MEDIA_DIR) == 0 && bd_same_root(top, last);
        int in_ours = up && inside && bd_same_root(up, inside);
        int not_it = !in_ours && (!whose || !bd_wiped_disk_is(m->cat, whose, m->root));
        free(up);
        free(top);
        free(last);
        free(inside);
        if (there || not_it) return 0;
    }
    m->whose = whose;
    m->found = bd_strdup(folder);
    return 1;
}

static int is_folder(const char *path)
{
    bd_stat_t st;
    return path && bd_stat(path, &st) == 0 && st.is_dir;
}

/* What to move, and to where, so that folder is this database's in root. */
static void moved_words(const char *uuid, const char *root, const char *folder, bd_moved_folder *out)
{
    char *home = path_in(root, BD_MEDIA_DIR), *own = home ? path_in(home, uuid) : NULL;
    char *up = above(folder), *top = up ? above(up) : NULL;
    int named = same_nocase(name_of(folder), uuid), in_brodalf = up && strcmp(name_of(up), BD_MEDIA_DIR) == 0;
    const char *from = folder, *to = own;
    char *side_a = above(root), *side_b = top ? above(top) : NULL;
    if (named && in_brodalf && top && !is_folder(root) && side_a && side_b && bd_same_root(side_a, side_b)) {
        from = top; /* the folder the drive was set up in has another name */
        to = root;
    } else if (named && up && !is_folder(home) && !on_volume(root, up)) {
        from = up;
        to = home;
    }
    snprintf(out->folder, sizeof(out->folder), "%s", folder);
    snprintf(out->from, sizeof(out->from), "%s", from ? from : "");
    snprintf(out->to, sizeof(out->to), "%s", to ? to : "");
    snprintf(out->root, sizeof(out->root), "%s", named && in_brodalf && top ? top : "");
#ifdef _WIN32
    char *texts[4] = {out->folder, out->from, out->to, out->root};
    for (int i = 0; i < 4; i++)
        for (char *c = texts[i]; *c; c++)
            if (*c == '/') *c = '\\';
#endif
    char *fa = above(out->from), *ta = above(out->to);
    out->renamed = fa && ta && bd_same_root(fa, ta);
    out->taken = to && is_folder(to);
    free(fa);
    free(ta);
    free(side_a);
    free(side_b);
    free(home);
    free(own);
    free(up);
    free(top);
}

/* The top of the volume plugged in that path is on, or would be; malloc'd, or
 * NULL when it is on none of them. */
static char *top_of(const char *path)
{
    char **tops = bd_volume_tops(), *best = NULL;
    for (size_t i = 0; tops && tops[i]; i++) {
        if (on_volume(path, tops[i]) && (!best || strlen(tops[i]) > strlen(best))) {
            free(best);
            best = tops[i];
        } else
            free(tops[i]);
    }
    free(tops);
    return best;
}

int bd_one_volume(const char *a, const char *b)
{
    if (bd_same_root(a, b)) return 1;
    char *ta = top_of(a), *tb = ta ? top_of(b) : NULL;
    int is = ta && tb && bd_same_root(ta, tb);
    free(ta);
    free(tb);
    return is;
}

static int moved_folder(bd_catalog *cat, const char *root, int64_t media_id, int64_t ms, bd_moved_folder *out)
{
    memset(out, 0, sizeof(*out));
    char *own = bd_media_catalog_dir(cat, root), *base = NULL;
    if (!own) return 0;
    int64_t here = 0;
    if (is_folder(own) && !(media_id && bd_media_at(cat, root, &here) == 1 && here != media_id)) {
        free(own);
        return 0;
    }
    if (media_id) base = top_of(root);
    if (!base) base = bd_strdup(root);
    while (base && !is_folder(base)) {
        char *up = above(base);
        free(base);
        base = up;
    }
    moved_ctx m = {cat, root, own, media_id, NULL, NULL, 0};
    if (base) out->partly = !moved_look(base, ms, moved_cb, &m);
    /* Named for this database, with no ID file in it: in BRODALF, as it was
     * renamed there, or on the disk that is asked about for a drive. */
    if (!m.found && m.weak) {
        char *up = above(m.weak), *home = path_in(root, BD_MEDIA_DIR);
        if (media_id || (up && home && bd_same_root(up, home))) {
            m.found = m.weak;
            m.weak = NULL;
        }
        free(up);
        free(home);
    }
    int found = m.found != NULL;
    if (found) {
        moved_words(cat->uuid, root, m.found, out);
        out->media_id = m.whose ? m.whose : media_id;
        out->partly = 0;
    }
    free(m.found);
    free(m.weak);
    free(base);
    free(own);
    return found;
}

int bd_media_moved_folder(bd_catalog *cat, const char *root, int64_t media_id, bd_moved_folder *out)
{
    memset(out, 0, sizeof(*out));
    if (!cat || !cat->db || !root || !*root || bd_root_locked(root)) return 0;
    return moved_folder(cat, root, media_id, media_id ? MOVED_LONG_MS : MOVED_MS, out);
}

typedef struct { bd_folder_fn fn; void *ctx; int n; } copies_ctx;

static int copies_cb(void *ctx, const char *folder, int id_file)
{
    copies_ctx *c = ctx;
    (void)id_file;
    c->n++;
    return c->fn(c->ctx, folder);
}

int bd_find_moved_folders(const char *base, bd_folder_fn fn, void *ctx)
{
    copies_ctx c = {fn, ctx, 0};
    if (is_folder(base)) moved_look(base, MOVED_LONG_MS, copies_cb, &c);
    return c.n;
}

/* ---- Each drive that is not plugged in ------------------------------------ */

typedef struct {
    char *top;
    bd_drive_hw hw;
    int64_t total;
    int asked, there, locked;
} volume;

typedef struct { volume *v; int n; } volumes;

static void volumes_load(volumes *l)
{
    char **tops = bd_volume_tops();
    int n = 0;
    memset(l, 0, sizeof(*l));
    while (tops && tops[n]) n++;
    if (n) l->v = calloc((size_t)n, sizeof(*l->v));
    for (int i = 0; i < n; i++) {
        if (l->v) l->v[l->n++].top = tops[i];
        else free(tops[i]);
    }
    free(tops);
}

static void volumes_free(volumes *l)
{
    for (int i = 0; i < l->n; i++) free(l->v[i].top);
    free(l->v);
}

/* A volume, asked once: 1 when it is there and can be read, or is locked. */
static int volume_ask(volume *v)
{
    if (!v->asked) {
        int64_t freeb;
        v->asked = 1;
        v->locked = bd_root_locked(v->top);
        v->there = v->locked || is_folder(v->top); /* a card reader without a card is not */
        if (v->there) {
            if (bd_test_hw_read) bd_test_hw_read(v->top, &v->hw);
            else bd_drive_hw_identity(v->top, &v->hw);
            if (v->locked || bd_disk_space(v->top, &v->total, &freeb) != 0) v->total = 0;
        }
    }
    return v->there;
}

/* Where a drive's folder was on its own volume, when that is not plugged in
 * where it was: by the places where volumes are. */
static const char *place_on_its_volume(const char *last)
{
    const char *p = bd_test_mounts ? on_volume(last, bd_test_mounts) : NULL;
    int names = 1;
#ifdef _WIN32
    if (!p) return isalpha((unsigned char)last[0]) && last[1] == ':' ? last + (last[2] ? 3 : 2) : "";
#else
    static const struct { const char *in; int names; } AT[] = {{"/media", 2}, {"/run/media", 2}, {"/mnt", 1}, {"/Volumes", 1}};
    for (size_t i = 0; !p && i < sizeof(AT) / sizeof(AT[0]); i++) {
        p = on_volume(last, AT[i].in);
        names = AT[i].names;
    }
#endif
    for (; p && names; names--) {
        while (*p && !is_sep(*p)) p++;
        while (is_sep(*p)) p++;
    }
    return p ? p : "";
}

typedef struct {
    int64_t id;
    char *last, *seen_at, *belongs_at;
    int standing, other;
} away_drive;

/* What was found of a drive. */
typedef struct {
    int is;       /* 2 its disk is there without its copies, 1 one that may be it */
    int nothing;  /* the disk said nothing that tells: only its place does */
    int hold;     /* it cannot be told now: it stays as it stands */
    int unread;   /* what is where it was last cannot be told */
    char *root;   /* where its BRODALF folder belongs */
    bd_disk_ident me; /* what that disk says of itself */
    alike_list maybe; /* each that may be it and says something of itself */
    char *itself; /* it is there, with its ID file, in the folder it was set up in on another volume */
} disk_found;

static void found_set(disk_found *f, int is, char *root, const bd_drive_hw *hw, const bd_disk_ident *was)
{
    bd_disk_ident me;
    bd_disk_ident_of(hw, &me);
    int nothing = is == 1 && (was->bytes <= 0 || hw->disk_bytes <= 0) && !(bd_serial_tells(was->serial) && bd_same_serial(was->serial, hw->serial));
    if (is == 1 && !nothing && root) alike_add(&f->maybe, ALIKE_ASK, &me, root);
    if (is <= f->is || !root) {
        free(root);
        return;
    }
    free(f->root);
    f->is = is;
    f->root = root;
    f->nothing = nothing;
    f->me = me;
}

static void found_free(disk_found *f)
{
    alike_free(&f->maybe);
    free(f->root);
    free(f->itself);
}

/* No folder of this database's is in root: 1; it is another drive's by its ID
 * file: *whose, and 1. 0 when there is one, or that cannot be told. */
static int none_of_ours(bd_catalog *cat, const char *root, int64_t *whose)
{
    char *dir = bd_media_catalog_dir(cat, root);
    bd_stat_t st;
    int is = dir ? bd_stat_ex(dir, &st) : -1;
    free(dir);
    *whose = 0;
    if (is == 1) return 1;
    return is == 0 && bd_media_at(cat, root, whose) == 1 && *whose;
}

char *bd_same_place_on(const char *path, const char *top)
{
    char *own = top_of(path);
    const char *rel = own ? on_volume(path, own) : place_on_its_volume(path);
    char *there = rel && *rel ? path_in(top, rel) : NULL;
    free(own);
    return there;
}

/* Both are on one disk, as the last reading of each decided it (disks.c; other's
 * may be another disk of it: it is plugged in twice), and nothing says that there are two with its numbers. */
static int on_one_disk(bd_catalog *cat, int64_t media_id, int64_t other)
{
    return one_number(cat, "SELECT EXISTS(SELECT 1 FROM media m JOIN media o ON o.disk_id=m.disk_id JOIN disks d ON d.id=m.disk_id AND d.twin=0"
                           " WHERE m.id=?1 AND (o.id=?3 OR EXISTS(SELECT 1 FROM media w WHERE w.id=?3 AND " BD_SQL_OTHER_DISK("o", "w") ")) AND ?2='')",
                      media_id, "", other, 0);
}

/* Another drive of yours is at root: 2 when that is this drive's disk all the
 * same, as when the other one's folder was copied over its own. */
static int under_another(bd_catalog *cat, const away_drive *a, int64_t whose, volume *v)
{
    bd_disk_ident was, me;
    bd_disk_last(cat, a->id, &was);
    bd_disk_ident_of(&v->hw, &me);
    if (whose == a->id || !volume_tells(was.volume) || !same_nocase(was.volume, me.volume) || !on_one_disk(cat, a->id, whose)) return 0;
    int is = disk_is(cat, a->id, &v->hw, v->total, 0);
    /* With no serial number it may be a sector copy, set up as that other
     * drive: not one whose folder just turned up on a disk that is not its. */
    return is == 2 || (is && bd_drive_stands(cat, whose, BD_STAND_OTHER_DISK)) ? 2 : 0;
}

/* Is the disk of drive a plugged in, with none of its copies where they
 * belong? */
static void disk_look(bd_catalog *cat, const away_drive *a, volumes *l, disk_found *f)
{
    bd_disk_ident was, me;
    bd_stat_t st;
    int64_t whose;
    memset(f, 0, sizeof(*f));
    bd_disk_last(cat, a->id, &was);
    int last = a->last[0] ? bd_stat_ex(a->last, &st) : -1, on_last = -1;
    f->unread = a->last[0] && last < 0;
    for (int i = 0; i < l->n && a->last[0]; i++)
        if (on_volume(a->last, l->v[i].top) && (on_last < 0 || strlen(l->v[i].top) > strlen(l->v[on_last].top))) on_last = i;
    /* Its disk, or a partition of it, is locked: what is on it cannot be told. */
    for (int i = 0; i < l->n; i++) {
        volume *v = &l->v[i];
        if (!volume_ask(v) || !v->locked) continue;
        bd_disk_ident_of(&v->hw, &me);
        if (i == on_last || bd_disk_compare(&was, &me, 0) >= BD_DISK_CASE) f->hold = 1;
    }
    if (last == 0 && bd_root_locked(a->last)) f->hold = 1;
    if (f->hold) return;
    /* Where it was. */
    if (last == 0 && st.is_dir && none_of_ours(cat, a->last, &whose)) {
        volume here;
        memset(&here, 0, sizeof(here));
        here.top = a->last;
        if (volume_ask(&here))
            found_set(f, whose ? under_another(cat, a, whose, &here) : disk_is(cat, a->id, &here.hw, here.total, 1), bd_strdup(a->last), &here.hw, &was);
    } else if (last == 1) {
        /* The folder it was set up in is gone, and the disk it was on is
         * there: a volume plugged in where it was, or the very volume. */
        char *up = above(a->last);
        while (up && bd_stat_ex(up, &st) == 1) {
            char *next = above(up);
            free(up);
            up = next;
        }
        volume here;
        memset(&here, 0, sizeof(here));
        here.top = up;
        if (up && volume_ask(&here)) {
            int is = disk_is(cat, a->id, &here.hw, here.total, 1);
            bd_disk_ident_of(&here.hw, &me);
            if (on_last < 0 && !(volume_tells(was.volume) && same_nocase(was.volume, me.volume))) is = 0;
            if (is && on_last >= 0 && !on_volume(up, l->v[on_last].top)) is = 0;
            found_set(f, is, bd_strdup(a->last), &here.hw, &was);
        }
        free(up);
    }
    /* Anywhere else: at another letter, mounted somewhere else. */
    const char *rel = on_last >= 0 ? on_volume(a->last, l->v[on_last].top) : place_on_its_volume(a->last);
    for (int i = 0; i < l->n && f->is < 2; i++) {
        volume *v = &l->v[i];
        if (i == on_last || !volume_ask(v)) continue;
        char *root = *rel ? path_in(v->top, rel) : bd_strdup(v->top);
        if (root && none_of_ours(cat, v->top, &whose)) {
            int is = whose ? under_another(cat, a, whose, v) : disk_is(cat, a->id, &v->hw, v->total, 0);
            int64_t in_place = 0;
            if (is && *rel && (!none_of_ours(cat, root, &in_place) || in_place == a->id)) {
                is = 0;
                if (in_place && !f->itself && !bd_media_id_old(cat, root)) f->itself = bd_strdup(root);
            }
            found_set(f, is, root, &v->hw, &was);
        } else
            free(root);
    }
}

int bd_wiped_disk_there(bd_catalog *cat, int64_t media_id, const char *root)
{
    away_drive a = {media_id, bd_media_last_root(cat, media_id), NULL, NULL, 0, 0};
    volumes l;
    disk_found f;
    if (!a.last) return 0;
    volumes_load(&l);
    disk_look(cat, &a, &l, &f);
    int is = f.is && bd_same_root(f.root, root);
    found_free(&f);
    volumes_free(&l);
    free(a.last);
    return is;
}

static void places_set(bd_catalog *cat, int64_t media_id, const char *seen_at, const char *belongs_at)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET seen_at=NULLIF(?2,''), belongs_at=NULLIF(?3,'') WHERE id=?1"
                                    " AND (seen_at IS NOT NULLIF(?2,'') OR belongs_at IS NOT NULLIF(?3,''))",
                           -1, &u, NULL) != SQLITE_OK)
        return;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_text(u, 2, seen_at ? seen_at : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(u, 3, belongs_at ? belongs_at : "", -1, SQLITE_STATIC);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

static void last_root_set(bd_catalog *cat, int64_t media_id, const char *root)
{
    sqlite3_stmt *u;
    if (sqlite3_prepare_v2(cat->db, "UPDATE media SET last_root=?2 WHERE id=?1 AND last_root IS NOT ?2", -1, &u, NULL) != SQLITE_OK) return;
    sqlite3_bind_int64(u, 1, media_id);
    sqlite3_bind_text(u, 2, root, -1, SQLITE_STATIC);
    sqlite3_step(u);
    sqlite3_finalize(u);
}

/* The drive stands as its disks that look like it say (the table at the top): 1 when
 * that changed. here: those of them that are plugged in, and asked about; one of
 * them is told of before one that is not. */
static int alike_stand(bd_catalog *cat, int64_t media_id, const alike_list *here)
{
    alike_list l;
    const alike_disk *ask = NULL;
    int told = 0, moved = bd_drive_stands(cat, media_id, BD_STAND_MOVED), over = moved || bd_drive_stands(cat, media_id, BD_STAND_WIPED);
    alike_load(cat, media_id, &l);
    for (int i = 0; i < l.n && !over; i++) {
        if (l.v[i].state == ALIKE_ASK) ask = &l.v[i];
        told |= l.v[i].state == ALIKE_TOLD;
    }
    int set = ask ? BD_STAND_LIKELY_WIPED : told ? BD_STAND_LIKELY_WIPED | BD_STAND_TOLD_APART : 0;
    int changed = bd_drive_stand(cat, media_id, set, (BD_STAND_LIKELY_WIPED | BD_STAND_TOLD_APART | (set ? BD_STAND_MAYBE_WIPED : 0)) & ~set);
    if (ask && here && here->n) places_set(cat, media_id, here->v[0].place, here->v[0].place);
    else if (ask) places_set(cat, media_id, ask->place, NULL);
    else if (!moved && !bd_drive_stands(cat, media_id, BD_STAND_MAYBE_WIPED)) places_set(cat, media_id, NULL, NULL);
    alike_free(&l);
    return changed;
}

/* The disk me is the drive itself: nothing is asked of it. */
static void alike_drop(bd_catalog *cat, int64_t media_id, const bd_disk_ident *was, const bd_disk_ident *me)
{
    alike_list l;
    alike_load(cat, media_id, &l);
    int n = 0, before = l.n;
    for (int i = 0; i < l.n; i++) {
        if (alike_is(cat, &l.v[i], was, me)) free(l.v[i].place);
        else l.v[n++] = l.v[i];
    }
    l.n = n;
    if (n != before) alike_keep(cat, media_id, &l);
    alike_free(&l);
}

/* The folder found moved before is still there, and still the drive's. */
static int still_moved(bd_catalog *cat, const away_drive *a, const char *root, bd_moved_folder *out)
{
    static const char *const in[] = {"", BD_MEDIA_DIR};
    memset(out, 0, sizeof(*out));
    if (!(a->standing & BD_STAND_MOVED) || !a->seen_at[0]) return 0;
    for (int i = 0; i < 3; i++) {
        char *up = i == 2 ? path_in(a->seen_at, in[1]) : bd_strdup(a->seen_at), *folder = up && i ? path_in(up, cat->uuid) : bd_strdup(a->seen_at);
        char *path = folder ? path_in(folder, BD_MEDIA_FILE) : NULL;
        bd_media_file mf;
        int is = path && bd_media_file_read(path, &mf) == 0 && same_nocase(mf.catalog_uuid, cat->uuid) && !bd_media_id_stale(cat, &mf) &&
                 bd_media_id_for_uuid(cat, mf.media_uuid) == a->id;
        if (is) moved_words(cat->uuid, root, folder, out);
        out->media_id = is ? a->id : 0;
        free(path);
        free(folder);
        free(up);
        if (is) return 1;
    }
    return 0;
}

#define FOUND_BITS (BD_STAND_WIPED | BD_STAND_MOVED | BD_STAND_LIKELY_WIPED | BD_STAND_TOLD_APART | BD_STAND_MAYBE_WIPED)

/* This database's folder is looked for once on each disk that is or may be the
 * drive's: found, it was moved there, and the drive is that disk. */
static int moved_on(bd_catalog *cat, const away_drive *a, const disk_found *f, bd_moved_folder *m)
{
    alike_list known;
    bd_disk_ident was;
    int found = 0, n = f->is == 2 || !f->maybe.n ? 1 : f->maybe.n;
    bd_disk_last(cat, a->id, &was);
    alike_load(cat, a->id, &known);
    for (int i = 0; i < n && !found; i++) {
        const bd_disk_ident *me = f->is == 2 || !f->maybe.n ? &f->me : &f->maybe.v[i].is;
        const char *root = f->is == 2 || !f->maybe.n ? f->root : f->maybe.v[i].place;
        const alike_disk *d = alike_of(cat, &known, &was, me);
        int before = (d && d->place && bd_same_root(d->place, root)) || ((a->standing & BD_STAND_MAYBE_WIPED) && bd_same_root(a->seen_at, root));
        if (before || !moved_folder(cat, root, a->id, MOVED_MS, m)) continue;
        alike_drop(cat, a->id, &was, me);
        found = 1;
    }
    alike_free(&known);
    return found;
}

/* One drive that is not plugged in: 1 when what counts changed. */
static int drive_look(bd_catalog *cat, const away_drive *a, volumes *l)
{
    disk_found f;
    disk_look(cat, a, l, &f);
    /* Its ID file reads somewhere: it is there, and is connected by whoever
     * looks for the drives. */
    char *at = f.itself ? f.itself : f.is || (a->standing & BD_STAND_MOVED) ? bd_media_find_any(cat, a->id, NULL) : NULL;
    f.itself = NULL;
    /* Found moved before, and still there: whatever the disk says. */
    bd_moved_folder m;
    int changed = 0;
    if (at) {
        bd_drive_hw hw;
        hw_at(at, &hw);
        int64_t had = cat->changes;
        bd_media_found_there(cat, a->id, &hw);
        changed = cat->changes != had;
    } else if (a->standing & BD_STAND_WIPED) {
        /* Said before; at another letter since. */
        if (f.is == 2) last_root_set(cat, a->id, f.root);
    } else if (still_moved(cat, a, f.root ? f.root : a->last, &m)) {
        places_set(cat, a->id, m.from, m.to);
    } else if (f.is && moved_on(cat, a, &f, &m)) {
        changed |= bd_drive_stand(cat, a->id, BD_STAND_MOVED, FOUND_BITS & ~(BD_STAND_MOVED | BD_STAND_WIPED));
        places_set(cat, a->id, m.from, m.to);
    } else if (f.is) {
        bd_disk_ident was;
        bd_disk_last(cat, a->id, &was);
        if (f.is == 2) {
            /* Kept as well, should the drive turn up after all. */
            changed |= alike_note(cat, a->id, &was, &f.me, f.root, ALIKE_ASK, 0);
            changed |= bd_drive_stand(cat, a->id, BD_STAND_WIPED, FOUND_BITS & ~BD_STAND_WIPED);
            places_set(cat, a->id, NULL, NULL);
            last_root_set(cat, a->id, f.root);
        } else {
            for (int i = 0; i < f.maybe.n; i++) changed |= alike_note(cat, a->id, &was, &f.maybe.v[i].is, f.maybe.v[i].place, ALIKE_ASK, 0);
            /* A disk that says nothing takes nothing back of what was found. */
            if (!f.maybe.n && !(a->standing & BD_STAND_LIKELY_WIPED)) {
                bd_drive_stand(cat, a->id, BD_STAND_MAYBE_WIPED, BD_STAND_MOVED);
                places_set(cat, a->id, f.root, NULL);
            } else if (f.maybe.n) changed |= bd_drive_stand(cat, a->id, 0, BD_STAND_MOVED);
        }
    } else if (!f.hold && (a->standing & BD_STAND_MAYBE_WIPED)) {
        /* What was where the drive was is another disk, or none. */
        bd_drive_stand(cat, a->id, 0, BD_STAND_MAYBE_WIPED);
    }
    changed |= alike_stand(cat, a->id, &f.maybe);
    free(at);
    found_free(&f);
    return changed;
}

void bd_media_copy_was_at(bd_catalog *cat, const char *copy)
{
    char *dir = above(copy), *id = dir ? path_in(dir, BD_MEDIA_FILE) : NULL;
    bd_media_file mf;
    int64_t media = 0;
    if (id && bd_media_file_read(id, &mf) == 0 && same_nocase(mf.catalog_uuid, cat->uuid) && !mf.secondary && !bd_media_id_stale(cat, &mf))
        media = bd_media_id_for_uuid(cat, mf.media_uuid);
    free(id);
    char *up = media ? above(dir) : NULL, *place = up ? above(up) : NULL;
    /* This may be another disk than the one the copy knows: where that one was
     * is kept until the drive is connected (note_disk). */
    char *before = media ? bd_media_last_root(cat, media) : NULL, key[48];
    snprintf(key, sizeof(key), "was_at:%lld", (long long)media);
    if (before && *before) bd_setting_set(cat, key, before);
    free(before);
    if (place && same_nocase(name_of(dir), cat->uuid) && strcmp(name_of(up), BD_MEDIA_DIR) == 0) {
        last_root_set(cat, media, place);
    } else if (media) {
        /* Renamed in BRODALF's folder, that is where the drive was set up. Moved,
         * it was at the top of the volume, or in the folder of it that this
         * copy of the database knows. */
        bd_moved_folder m;
        int in_brodalf = place && strcmp(name_of(up), BD_MEDIA_DIR) == 0;
        char *top = in_brodalf ? NULL : top_of(dir), *last = top ? bd_media_last_root(cat, media) : NULL;
        const char *rel = last ? place_on_its_volume(last) : "";
        char *in_top = top && *rel ? path_in(top, rel) : NULL;
        const char *root = in_top ? in_top : top ? top : place ? place : up;
        if (root) {
            moved_words(cat->uuid, root, dir, &m);
            last_root_set(cat, media, root);
            bd_drive_stand(cat, media, BD_STAND_MOVED, FOUND_BITS & ~BD_STAND_MOVED);
            places_set(cat, media, m.from, m.to);
        }
        free(in_top);
        free(last);
        free(top);
    }
    free(place);
    free(up);
    free(dir);
}

/* The drive itself is there, with its ID file, on the disk that hw was read of. */
void bd_media_found_there(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw)
{
    bd_disk_ident me;
    bd_disk_ident_of(hw, &me);
    if (!volume_tells(me.volume) && !me.table[0]) bd_disk_last(cat, media_id, &me); /* it does not answer now */
    if (bd_drive_stand(cat, media_id, 0, FOUND_BITS)) places_set(cat, media_id, NULL, NULL);
    alike_settle(cat, media_id, &me);
}

void bd_media_told_begin(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    sqlite3_stmt *q;
    int64_t *ids = NULL;
    int n = 0;
    alike_list all = {NULL, 0, 0};
    bd_disk_ident me;
    hw_at(root, &hw);
    bd_disk_ident_of(&hw, &me);
    if (sqlite3_prepare_v2(cat->db, "SELECT m.id FROM media m WHERE m.secondary=0 ORDER BY m.id", -1, &q, NULL) != SQLITE_OK) return;
    while (bd_row(cat, q)) {
        int64_t *more = realloc(ids, (size_t)(n + 1) * sizeof(*ids));
        if (!more) break;
        ids = more;
        ids[n++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        alike_list l;
        alike_load(cat, ids[i], &l);
        for (int k = 0; k < l.n; k++) {
            int had = 0;
            for (int j = 0; j < all.n && !had; j++)
                had = same_nocase(all.v[j].is.volume, l.v[k].is.volume) && same_nocase(all.v[j].is.table, l.v[k].is.table) &&
                      bd_same_serial(all.v[j].is.serial, l.v[k].is.serial);
            alike_disk *d = had ? NULL : alike_add(&all, ALIKE_APART, &l.v[k].is, "");
            if (d) d->met = l.v[k].met;
        }
        alike_free(&l);
    }
    free(ids);
    alike_keep(cat, media_id, &all);
    alike_free(&all);
    alike_settle(cat, media_id, &me);
}

int bd_media_another_disk(bd_catalog *cat, const char *root, int64_t except)
{
    sqlite3_stmt *q;
    bd_drive_hw hw;
    bd_disk_ident me, was;
    int64_t total = 0, freeb = 0, *ids = NULL;
    char **last = NULL;
    int n = 0, told = 0;
    if (!cat || !cat->db || !root) return 0;
    /* The folder that a drive is set up in may be made after this. */
    bd_stat_t st;
    char *up = bd_strdup(root);
    while (up && bd_stat_ex(up, &st) == 1) {
        char *next = above(up);
        free(up);
        up = next;
    }
    hw_at(up ? up : root, &hw);
    free(up);
    bd_disk_ident_of(&hw, &me);
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, COALESCE(m.last_root,''), m.uuid FROM media m WHERE m.secondary=0 AND m.retired_ms IS NULL AND m.id<>?1"
                           " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_int64(q, 1, except);
    while (bd_row(cat, q)) {
        /* Plugged in, though this command did not look: it is there to be seen, and needs no telling apart. */
        const char *at = (const char *)sqlite3_column_text(q, 1);
        if (at && *at && bd_holds_media_id(cat, at, (const char *)sqlite3_column_text(q, 2))) continue;
        int64_t *more = realloc(ids, (size_t)(n + 1) * sizeof(*ids));
        if (more) ids = more;
        char **more_last = realloc(last, (size_t)(n + 1) * sizeof(*last));
        if (more_last) last = more_last;
        if (!more || !more_last) break;
        ids[n] = sqlite3_column_int64(q, 0);
        last[n] = bd_strdup((const char *)sqlite3_column_text(q, 1));
        if (last[n]) n++;
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        bd_disk_last(cat, ids[i], &was);
        int state = alike_state(cat, ids[i], &was, &me), here = last[i][0] && bd_one_volume(last[i], root);
        int is = state == ALIKE_ASK ? 1 : state ? 0 : likeness(cat, ids[i], &was, &me, &hw, total, here, 0);
        if (is == 1 && (was.bytes > 0 || state) && !bd_drive_stands(cat, ids[i], BD_STAND_WIPED) && alike_note(cat, ids[i], &was, &me, root, ALIKE_TOLD, 0)) told++;
        /* Of one that says nothing nothing can be kept. */
        if (here && bd_drive_stands(cat, ids[i], BD_STAND_MAYBE_WIPED)) bd_drive_stand(cat, ids[i], 0, BD_STAND_MAYBE_WIPED);
        alike_stand(cat, ids[i], NULL);
        free(last[i]);
    }
    free(last);
    free(ids);
    return told;
}

/* ---- What another copy of the database knows ------------------------------ */

/* Lines without a time are from after the drive was last seen: that ends them. */
static void met_since(alike_list *l, int64_t seen)
{
    for (int i = 0; i < l->n; i++)
        if (!l->v[i].met) l->v[i].met = seen + 1;
}

static int says_more(int a, int b)
{
    static const char order[] = {ALIKE_ASK, ALIKE_TOLD, ALIKE_APART, 0};
    const char *x = strchr(order, a), *y = strchr(order, b);
    return x && (!y || x > y);
}

int bd_alike_join(bd_catalog *cat, int64_t media_id, int64_t seen, const char *theirs, const bd_disk_ident *is, int64_t seen_there, int write)
{
    alike_list l, t;
    bd_disk_ident was;
    memset(&t, 0, sizeof(t));
    bd_disk_last(cat, media_id, &was);
    alike_load(cat, media_id, &l);
    alike_parse(theirs, &t);
    met_since(&l, seen == INT64_MAX ? seen_there : seen); /* INT64_MAX: it is plugged in */
    met_since(&t, seen_there);
    /* The drive itself was there after a disk was met that looks like it: that is another one. */
    int news = alike_settled(&l, is, seen_there, 0), more = news;
    alike_settled(&t, &was, seen, 0);
    for (int i = 0; i < t.n; i++) {
        const alike_disk *o = &t.v[i];
        alike_disk *d = alike_of(cat, &l, &was, &o->is);
        if (d && !says_more(o->state, d->state)) continue;
        if (o->state != ALIKE_APART || (d && d->state != ALIKE_APART)) news = 1;
        more = 1;
        if (d) d->state = o->state;
        else if ((d = alike_add(&l, o->state, &o->is, o->place)) != NULL) d->met = o->met;
    }
    if (more && write) {
        alike_keep(cat, media_id, &l);
        alike_stand(cat, media_id, NULL);
    }
    alike_free(&t);
    alike_free(&l);
    return news;
}

typedef struct {
    int64_t id, seen, total;
} held_drive;

/* The disk me, with a volume of total bytes that is whose's, was there at, when drive x
 * was away: x was on it, or may have been. */
static int held_against(bd_catalog *cat, const held_drive *x, const bd_disk_ident *me, int64_t total, int64_t whose, int64_t at)
{
    bd_disk_ident was;
    bd_drive_hw hw;
    memset(&hw, 0, sizeof(hw));
    if (!bd_disk_last(cat, x->id, &was)) return 0;
    /* The two volumes cannot be on that disk side by side. */
    if (me->bytes > 0 && x->total > 0 && total > me->bytes - me->bytes / 50 - x->total) hw.partitions = 1;
    int state = alike_state(cat, x->id, &was, me);
    if (state == ALIKE_TOLD || state == ALIKE_APART) return 0;
    int is = likeness(cat, x->id, &was, me, &hw, total, 0, whose);
    if (!is || was.bytes <= 0) return 0;
    alike_note(cat, x->id, &was, me, "", is == 2 ? ALIKE_ASK : ALIKE_TOLD, at);
    if (is == 2) {
        char sql[120];
        bd_drive_stand(cat, x->id, BD_STAND_WIPED, FOUND_BITS & ~BD_STAND_WIPED);
        snprintf(sql, sizeof(sql), "UPDATE media SET wiped_ms=%lld WHERE id=%lld", (long long)at, (long long)x->id);
        bd_exec(cat, sql);
        bd_given_copies_told(cat);
    }
    alike_stand(cat, x->id, NULL);
    return 1;
}

int bd_drives_held(bd_catalog *cat, const char *pairs)
{
    sqlite3_stmt *q;
    int n = 0;
    char *sql = bd_sprintf("SELECT x.id, COALESCE(x.last_seen_ms,0), COALESCE(x.total_bytes,0), y.id, COALESCE(y.total_bytes,0), p.at, h.model, h.serial, h.volume_serial, h.table_id, h.disk_bytes"
                           " FROM (%s) p JOIN media x ON x.id=p.x JOIN media y ON y.id=p.y JOIN media_hardware h ON h.media_id=y.id"
                           " WHERE x.id<>y.id AND x.secondary=0 AND y.secondary=0 AND x.retired_ms IS NULL AND NOT drive_wiped(x.standing) AND COALESCE(x.last_seen_ms,0)<p.at"
                           "  AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=x.id) ORDER BY x.id, p.at", pairs);
    if (!sql || sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) {
        free(sql);
        return -1;
    }
    free(sql);
    typedef struct { held_drive x; int64_t whose, total, at; bd_disk_ident me; } held;
    held *v = NULL;
    int cap = 0;
    while (bd_row(cat, q)) {
        if (n == cap) {
            held *more = realloc(v, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*v));
            if (!more) break;
            v = more;
        }
        held *h = &v[n++];
        memset(h, 0, sizeof(*h));
        h->x.id = sqlite3_column_int64(q, 0);
        h->x.seen = sqlite3_column_int64(q, 1);
        h->x.total = sqlite3_column_int64(q, 2);
        h->whose = sqlite3_column_int64(q, 3);
        h->total = sqlite3_column_int64(q, 4);
        h->at = sqlite3_column_int64(q, 5);
        bd_disk_ident_col(q, 6, &h->me);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++)
        if (!bd_drive_stands(cat, v[i].x.id, BD_STAND_WIPED)) held_against(cat, &v[i].x, &v[i].me, v[i].total, v[i].whose, v[i].at);
    free(v);
    return 0;
}

int bd_drive_held_against_met(bd_catalog *cat, int64_t media_id)
{
    sqlite3_stmt *q;
    held_drive x = {media_id, 0, 0};
    int64_t *ids = NULL;
    int n = 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT COALESCE(last_seen_ms,0), COALESCE(total_bytes,0) FROM media WHERE id=?1 AND secondary=0 AND retired_ms IS NULL AND NOT drive_wiped(standing)"
                                    " AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=?1)", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, media_id);
    int is = sqlite3_step(q) == SQLITE_ROW;
    if (is) {
        x.seen = sqlite3_column_int64(q, 0);
        x.total = sqlite3_column_int64(q, 1);
    }
    sqlite3_finalize(q);
    if (!is) return 0;
    if (sqlite3_prepare_v2(cat->db, "SELECT m.id FROM media m JOIN settings s ON s.key='alike_disks:'||m.id WHERE m.id<>?1 ORDER BY m.id", -1, &q, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(q, 1, media_id);
    while (bd_row(cat, q)) {
        int64_t *more = realloc(ids, (size_t)(n + 1) * sizeof(*ids));
        if (!more) break;
        ids = more;
        ids[n++] = sqlite3_column_int64(q, 0);
    }
    sqlite3_finalize(q);
    for (int i = 0; i < n; i++) {
        alike_list l;
        alike_load(cat, ids[i], &l);
        for (int k = 0; k < l.n; k++)
            if (l.v[k].met > x.seen) held_against(cat, &x, &l.v[k].is, 0, 0, l.v[k].met);
        alike_free(&l);
    }
    free(ids);
    return 0;
}

int bd_media_disk_elsewhere(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    int64_t total = 0, freeb = 0;
    hw_at(root, &hw);
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    return disk_is(cat, media_id, &hw, total, 0);
}

/* A disk plugged in at the same time as a drive is not that drive, however
 * alike the two are: kept for the day only the other one is there. */
static int seen_together(bd_catalog *cat, volumes *l)
{
    sqlite3_stmt *q;
    int news = 0;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT k.media_id, k.root FROM temp.connected k JOIN media m ON m.id=k.media_id WHERE m.secondary=0 AND m.retired_ms IS NULL",
                           -1, &q, NULL) != SQLITE_OK)
        return 0;
    while (bd_row(cat, q)) {
        int64_t id = sqlite3_column_int64(q, 0);
        const char *root = (const char *)sqlite3_column_text(q, 1);
        bd_disk_ident was;
        bd_disk_last(cat, id, &was);
        if (!root || !volume_tells(was.volume)) continue;
        if (!l->n) volumes_load(l);
        for (int i = 0; i < l->n; i++) {
            volume *v = &l->v[i];
            if (on_volume(root, v->top) || !volume_ask(v) || v->locked || !volume_tells(v->hw.volume_serial)) continue;
            bd_disk_ident me;
            bd_disk_ident_of(&v->hw, &me);
            if (same_nocase(me.volume, was.volume) || !disk_is(cat, id, &v->hw, v->total, 0)) continue;
            news |= alike_note(cat, id, &was, &me, v->top, ALIKE_APART, 0);
        }
    }
    sqlite3_finalize(q);
    return news;
}

/* A disk that a drive was on before (otherdisk.c) was formatted or emptied since:
 * only where the disk is surely that one. It is connected with its drive, so one
 * that is there with the drive's ID file is just not connected yet. */
static int other_disk_look(bd_catalog *cat, const away_drive *a, volumes *l)
{
    disk_found f;
    bd_moved_folder m;
    int64_t whose = 0;
    if (a->standing & BD_STAND_WIPED) return 0;
    /* A disk that says what the drive's own does: one found without the copies
     * may be that one, or a copy of either made sector by sector. */
    bd_disk_ident its, own;
    if (!bd_disk_last(cat, a->id, &its) || (bd_disk_last(cat, bd_other_disk_of(cat, a->id), &own) && bd_disk_compare(&its, &own, 1) != BD_DISK_OTHER)) return 0;
    disk_look(cat, a, l, &f);
    int gone = f.is == 2 && !f.hold && !(bd_media_at(cat, f.root, &whose) == 1 && whose == bd_other_disk_of(cat, a->id)) && !bd_media_id_old(cat, f.root) &&
               !moved_folder(cat, f.root, 0, MOVED_MS, &m);
    if (gone) gone = bd_drive_stand(cat, a->id, BD_STAND_WIPED, 0);
    found_free(&f);
    return gone;
}

#define FOUND_NO 39168 /* FOUND_BITS but BD_STAND_WIPED */

static void note_wiped(bd_catalog *cat)
{
    /* A look, as at what is plugged in: no change that needs a save of its
     * own, unless what counts is other now. */
    int64_t before = cat->changes;
    int found = 0;
    if (bd_exec(cat, "UPDATE media SET standing=standing & ~" BD_STR(FOUND_NO) ", seen_at=NULL, belongs_at=NULL WHERE (standing & " BD_STR(FOUND_NO) ")<>0"
                     " AND (retired_ms IS NOT NULL OR EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=media.id))") != 0)
        return;
    away_drive *a = NULL;
    int n = 0, cap = 0;
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT m.id, COALESCE(m.last_root,''), m.standing, COALESCE(m.seen_at,''), COALESCE(m.belongs_at,''), m.secondary FROM media m"
                           " WHERE m.secondary<>1 AND m.retired_ms IS NULL AND NOT EXISTS(SELECT 1 FROM temp.connected k WHERE k.media_id=m.id) ORDER BY m.id",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        if (n == cap) {
            away_drive *more = realloc(a, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(*a));
            if (!more) break;
            a = more;
        }
        a[n].id = sqlite3_column_int64(q, 0);
        a[n].last = bd_strdup((const char *)sqlite3_column_text(q, 1));
        a[n].standing = sqlite3_column_int(q, 2);
        a[n].seen_at = bd_strdup((const char *)sqlite3_column_text(q, 3));
        a[n].belongs_at = bd_strdup((const char *)sqlite3_column_text(q, 4));
        a[n].other = sqlite3_column_int(q, 5) == BD_OTHER_DISK;
        if (a[n].last && a[n].seen_at && a[n].belongs_at) n++;
    }
    sqlite3_finalize(q);
    volumes l = {NULL, 0};
    if (n) volumes_load(&l);
    found |= seen_together(cat, &l);
    for (int i = 0; i < n; i++) {
        if (a[i].other) {
            found |= other_disk_look(cat, &a[i], &l);
            continue;
        }
        /* Its folder with no ID file: what is in it tells (once for all the
         * drives last seen here). */
        char *dir = a[i].last[0] ? bd_media_catalog_dir(cat, a[i].last) : NULL;
        bd_stat_t st;
        int ours = dir && bd_stat(dir, &st) == 0 && bd_media_at(cat, a[i].last, NULL) != 1;
        free(dir);
        if (ours) {
            int again = 0;
            for (int k = 0; k < i && !again; k++) again = bd_same_root(a[k].last, a[i].last);
            if (!again && !(a[i].standing & BD_STAND_WIPED)) found |= bd_media_note_unnamed(cat, a[i].last);
            continue;
        }
        found |= drive_look(cat, &a[i], &l);
    }
    volumes_free(&l);
    for (int i = 0; i < n; i++) {
        free(a[i].last);
        free(a[i].seen_at);
        free(a[i].belongs_at);
    }
    free(a);
    if (!found) bd_catalog_noted(cat, before);
}

void bd_media_note_wiped(bd_catalog *cat)
{
    if (!cat || !cat->db) return;
    bd_looked_begin(cat);
    note_wiped(cat);
    bd_looked_end(cat);
}
