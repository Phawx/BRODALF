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

static int one_number(bd_catalog *cat, const char *sql, int64_t id, const char *text, int64_t n)
{
    sqlite3_stmt *q;
    int is = 0;
    if (sqlite3_prepare_v2(cat->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(q, 1, id);
    if (sqlite3_bind_parameter_count(q) > 1) sqlite3_bind_text(q, 2, text ? text : "", -1, SQLITE_STATIC);
    if (sqlite3_bind_parameter_count(q) > 2) sqlite3_bind_int64(q, 3, n);
    if (sqlite3_step(q) == SQLITE_ROW) is = sqlite3_column_int(q, 0) != 0;
    sqlite3_finalize(q);
    return is;
}

/* The volume is the one another drive was last read on. */
static int volume_of_drive(bd_catalog *cat, int64_t media_id, const bd_disk_ident *me)
{
    return volume_tells(me->volume) &&
           one_number(cat, "SELECT EXISTS(SELECT 1 FROM media_hardware WHERE media_id<>?1 AND upper(trim(volume_serial))=upper(trim(?2)) AND COALESCE(disk_bytes,0)=?3)",
                      media_id, me->volume, me->bytes);
}

/* ... or a backup root. */
static int volume_is_anothers(bd_catalog *cat, int64_t media_id, const bd_disk_ident *me)
{
    if (volume_of_drive(cat, media_id, me)) return 1;
    return volume_tells(me->volume) &&
           one_number(cat,
                      "SELECT ?1<>0 AND EXISTS(SELECT 1 FROM sources s JOIN disks d ON d.id=s.disk_id WHERE s.active<>0 AND upper(trim(d.volume_serial))=upper(trim(?2))"
                      "  AND COALESCE(d.bytes,0)=?3)",
                      media_id, me->volume, me->bytes);
}

/* Volumes known not to be the drive, though their disks look like its: it was
 * plugged in after one was taken for it, wiped, or the person said so. */
static int volume_is_apart(bd_catalog *cat, int64_t media_id, const char *volume)
{
    char key[48], list[1200], one[80];
    snprintf(key, sizeof(key), "not_its_disk:%lld", (long long)media_id);
    if (!volume[0] || !bd_setting_get(cat, key, list, sizeof(list))) return 0;
    snprintf(one, sizeof(one), " %s ", volume);
    return strstr(list, one) != NULL;
}

static void volume_apart_add(bd_catalog *cat, int64_t media_id, const char *volume)
{
    char key[48], list[1200] = " ", more[1300];
    if (!volume_tells(volume) || volume_is_apart(cat, media_id, volume)) return;
    snprintf(key, sizeof(key), "not_its_disk:%lld", (long long)media_id);
    if (!bd_setting_get(cat, key, list, sizeof(list)) || strlen(list) > 1000) snprintf(list, sizeof(list), " ");
    snprintf(more, sizeof(more), "%s%s ", list, volume);
    bd_setting_set(cat, key, more);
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

/* The volume hw was read on, of total bytes, which has none of the drive's
 * copies where they belong: 2 it is on that drive's disk, so they are gone
 * from it; 1 it may be; 0 it is another one. in_place: the drive was last seen
 * there. A volume somewhere else is held against more: a disk has several
 * partitions, and a sector copy the same numbers. */
static int disk_is(bd_catalog *cat, int64_t media_id, const bd_drive_hw *hw, int64_t total, int in_place)
{
    bd_disk_ident me, was;
    bd_disk_ident_of(hw, &me);
    bd_disk_last(cat, media_id, &was);
    if (!bd_disk_sizes_fit(was.bytes, me.bytes)) return 0;
    int vol = volume_tells(was.volume) && same_nocase(was.volume, me.volume);
    int known = was.bytes > 0 && me.bytes > 0;
    int was_tells = bd_serial_tells(was.serial), me_tells = bd_serial_tells(me.serial);
    /* A drive in a virtual disk file, whose disk is the one that holds the
     * file: another such file shows the same disk. */
    int shared = me_tells && (hw->virtual_file || bd_serial_shared(cat, &me));
    int big = as_big(total_of(cat, media_id), total), several = hw->partitions > 1, one = hw->partitions == 1;
    int new_table = was.table[0] && me.table[0], same_table = 0;
    bd_disk_ident a = was, b = me; /* the volume is new on a formatted disk */
    a.volume[0] = b.volume[0] = '\0';
    bd_disk_same same = bd_disk_compare(&a, &b, 1);
    if (new_table) {
        a.serial[0] = b.serial[0] = '\0';
        new_table = bd_disk_compare(&a, &b, 1) == BD_DISK_OTHER;
        same_table = !new_table && !hw->virtual_file; /* of a virtual disk it is that of the disk that holds the file */
    }
    int serial = was_tells && me_tells && same == BD_DISK_SERIAL;
    if (!vol && volume_is_anothers(cat, media_id, &me)) return 0;
    if (volume_is_apart(cat, media_id, me.volume)) return 0;
    /* One of the same make and size that says no number, where the numbers
     * partitioning gave it are others: partitioned anew, or another one. */
    int alike = !was_tells && !me_tells && known && was.bytes == me.bytes && bd_same_serial(was.model, me.model);
    if (in_place) {
        if (was_tells && me_tells) {
            if (!serial) return same == BD_DISK_CASE ? 2 : 0;
            if (vol) return 2;
            /* Only the serial number, and other ones besides: the drive
             * partitioned anew, or another disk in the same dock. */
            return bd_disk_other_numbers(&was, &me) || shared || (several && !big) ? 1 : 2;
        }
        if (same == BD_DISK_OTHER) return alike;
        if (same == BD_DISK_TABLE) return !vol && several && !big ? 1 : 2;
        /* A disk that says a serial number where the drive's said none. */
        if (me_tells) return 0;
        return vol && known ? 2 : 1;
    }
    if (!known || !volume_tells(me.volume)) return 0;
    /* Surely, by its own serial number and what is on it: a dock or a USB case
     * gives every disk in it one number, and a sector copy has all the others. */
    if (serial && !shared && (vol || (same_table && one))) return 2;
    if (vol) return same != BD_DISK_OTHER;
    if (same_table) return !several || big; /* it, formatted, or the partition beside it */
    if (serial) return new_table || big;
    return alike && me.model[0];
}

int bd_wiped_disk_is(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    int64_t total = 0, freeb = 0;
    if (bd_test_hw_read) bd_test_hw_read(root, &hw);
    else bd_drive_hw_identity(root, &hw);
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    return disk_is(cat, media_id, &hw, total, 1);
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
    char volume[64], table[96];
    int64_t bytes;
    char *itself; /* it is there, with its ID file, in the folder it was set up in on another volume */
} disk_found;

static void found_set(disk_found *f, int is, char *root, const bd_drive_hw *hw, const bd_disk_ident *was)
{
    if (is <= f->is || !root) {
        free(root);
        return;
    }
    free(f->root);
    f->is = is;
    f->root = root;
    f->nothing = is == 1 && (was->bytes <= 0 || hw->disk_bytes <= 0) && !(bd_serial_tells(was->serial) && bd_same_serial(was->serial, hw->serial));
    snprintf(f->volume, sizeof(f->volume), "%s", hw->volume_serial);
    snprintf(f->table, sizeof(f->table), "%s", hw->disk_id);
    f->bytes = hw->disk_bytes;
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
                      media_id, "", other);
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
    free(f.itself);
    free(f.root);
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

static void likely_key(char key[48], int64_t media_id)
{
    snprintf(key, 48, "likely_its_disk:%lld", (long long)media_id);
}

/* Every disk that was taken for the drive, wiped, and not told apart from it since,
 * the last one at the end: as many as were in the dock in turn. One of them is known to
 * be another disk, and the others may be the drive still. A line for each:
 * "<volume>|<partition table>|<bytes>|<place>". */
#define TAKEN_CAP 6000

static void taken_key(char key[48], int64_t media_id)
{
    snprintf(key, 48, "taken_for_it:%lld", (long long)media_id);
}

typedef struct { char volume[64], table[96]; int64_t bytes; const char *place; int place_len; } taken_disk;

/* The next line of *at; 0 at the end. */
static int taken_next(const char **at, taken_disk *t)
{
    while (**at) {
        const char *line = *at, *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        *at = line + len + (end != NULL);
        const char *a = memchr(line, '|', len), *b = a ? memchr(a + 1, '|', len - (size_t)(a + 1 - line)) : NULL;
        const char *c = b ? memchr(b + 1, '|', len - (size_t)(b + 1 - line)) : NULL;
        if (!c || (size_t)(a - line) >= sizeof(t->volume) || (size_t)(b - a - 1) >= sizeof(t->table)) continue;
        snprintf(t->volume, sizeof(t->volume), "%.*s", (int)(a - line), line);
        snprintf(t->table, sizeof(t->table), "%.*s", (int)(b - a - 1), a + 1);
        t->bytes = strtoll(b + 1, NULL, 10);
        t->place = c + 1;
        t->place_len = (int)(line + len - c - 1);
        return 1;
    }
    return 0;
}

/* The list without the disk that says volume and table of itself (formatted since, it
 * has another volume in the same partitions), and without those that are another
 * drive's by now or known not to be this one. */
static char *taken_without(bd_catalog *cat, int64_t media_id, const char *volume, const char *table)
{
    char key[48], *all = malloc(TAKEN_CAP), *out = calloc(1, TAKEN_CAP);
    const char *at = all;
    taken_disk t;
    size_t n = 0;
    taken_key(key, media_id);
    if (!all || !out || !bd_setting_get(cat, key, all, TAKEN_CAP)) {
        free(all);
        return out;
    }
    while (taken_next(&at, &t)) {
        bd_disk_ident it;
        memset(&it, 0, sizeof(it));
        snprintf(it.volume, sizeof(it.volume), "%s", t.volume);
        it.bytes = t.bytes;
        if (same_nocase(t.volume, volume) || (t.table[0] && same_nocase(t.table, table))) continue;
        if (volume_is_apart(cat, media_id, t.volume) || volume_is_anothers(cat, media_id, &it)) continue;
        n += (size_t)snprintf(out + n, TAKEN_CAP - n, "%s|%s|%lld|%.*s\n", t.volume, t.table, (long long)t.bytes, t.place_len, t.place);
    }
    free(all);
    return out;
}

static void taken_set(bd_catalog *cat, int64_t media_id, const char *list)
{
    char key[48], *was = calloc(1, TAKEN_CAP);
    taken_key(key, media_id);
    int is = was && bd_setting_get(cat, key, was, TAKEN_CAP);
    if (list && *list) {
        if (!is || strcmp(was, list) != 0) bd_setting_set(cat, key, list);
    } else if (is) bd_setting_del(cat, key);
    free(was);
}

/* The disk in f is taken for the drive, wiped: the last one from now on. */
static void taken_add(bd_catalog *cat, int64_t media_id, const disk_found *f)
{
    char key[48], *list = volume_tells(f->volume) && !strpbrk(f->volume, "|\n") && !strpbrk(f->table, "|\n") && !strchr(f->root, '\n')
                              ? taken_without(cat, media_id, f->volume, "")
                              : NULL;
    size_t n = list ? strlen(list) : 0;
    if (list && n + strlen(f->root) + 200 < TAKEN_CAP) {
        snprintf(list + n, TAKEN_CAP - n, "%s|%s|%lld|%s\n", f->volume, f->table, (long long)f->bytes, f->root);
        taken_set(cat, media_id, list);
    }
    free(list);
    likely_key(key, media_id);
    bd_setting_set(cat, key, f->volume);
}

/* The disk that was taken for the drive last is another one: 1 when one before it may
 * be the drive still, which is what is said of the drive then. */
static int taken_before(bd_catalog *cat, int64_t media_id, const char *volume, const char *table)
{
    char key[48], *list = taken_without(cat, media_id, volume, table), *place = NULL;
    const char *at = list ? list : "";
    taken_disk t;
    memset(&t, 0, sizeof(t));
    while (taken_next(&at, &t)) {
        free(place);
        place = bd_sprintf("%.*s", t.place_len, t.place);
    }
    taken_set(cat, media_id, list);
    likely_key(key, media_id);
    if (place) {
        bd_setting_set(cat, key, t.volume);
        places_set(cat, media_id, place, NULL);
    } else bd_setting_del(cat, key);
    free(place);
    free(list);
    return place != NULL;
}

/* The volume that was taken for the drive, wiped, is there, and was just looked
 * at: it is not the drive's any more. Where it was then, though the drive's
 * folder is not on it (another drive was set up at its top); at another letter
 * only when it is another drive's. That files of the PC are backed up from it by
 * now does not say that it never was the drive. With it away nothing is known. */
static int taken_is_another(bd_catalog *cat, const away_drive *a, const volumes *l, const disk_found *f)
{
    bd_stat_t st;
    char key[48], was[64] = "";
    if (!(a->standing & BD_STAND_LIKELY_WIPED)) return 1;
    likely_key(key, a->id);
    if (!bd_setting_get(cat, key, was, sizeof(was)) || !was[0]) return 0;
    for (int i = 0; i < l->n; i++) {
        volume *v = &l->v[i];
        bd_disk_ident me;
        if (!volume_ask(v) || v->locked || !same_nocase(v->hw.volume_serial, was)) continue;
        if (f->unread && on_volume(a->last, v->top)) continue;
        bd_disk_ident_of(&v->hw, &me);
        if (volume_of_drive(cat, a->id, &me)) return 1;
        if (on_volume(a->seen_at, v->top)) return volume_is_apart(cat, a->id, me.volume) || !volume_is_anothers(cat, a->id, &me);
    }
    /* On none of the volumes that are looked at: a folder kept as a drive. */
    if (!a->seen_at[0] || bd_stat(a->seen_at, &st) != 0) return 0;
    volume at;
    memset(&at, 0, sizeof(at));
    at.top = a->seen_at;
    return volume_ask(&at) && !at.locked && same_nocase(at.hw.volume_serial, was);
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

#define FOUND_BITS (BD_STAND_WIPED | BD_STAND_MOVED | BD_STAND_LIKELY_WIPED | BD_STAND_MAYBE_WIPED)

/* One drive that is not plugged in: 1 when what counts changed. */
static int drive_look(bd_catalog *cat, const away_drive *a, volumes *l)
{
    disk_found f;
    disk_look(cat, a, l, &f);
    /* Its ID file reads somewhere: it is there, and is connected by whoever
     * looks for the drives. */
    char *at = f.itself ? f.itself : f.is || (a->standing & BD_STAND_MOVED) ? bd_media_find_any(cat, a->id, NULL) : NULL;
    if (at) f.is = 0;
    /* Found moved before, and still there: whatever the disk says. */
    bd_moved_folder m;
    int still = !at && still_moved(cat, a, f.root ? f.root : a->last, &m), changed = 0;
    if (f.itself) {
        /* Not plugged in as far as this process connected it, and all there. */
        changed |= bd_drive_stand(cat, a->id, 0, FOUND_BITS);
        places_set(cat, a->id, NULL, NULL);
    } else if (a->standing & BD_STAND_WIPED) {
        /* Said before; at another letter since. */
        if (f.is == 2) last_root_set(cat, a->id, f.root);
    } else if (still) {
        places_set(cat, a->id, m.from, m.to);
    } else if (f.is) {
        /* Looked for once for each disk that may be it. */
        int unsaid = f.is == 1 && f.nothing && (a->standing & BD_STAND_LIKELY_WIPED); /* it takes nothing back of what was found */
        int before = (a->standing & (BD_STAND_LIKELY_WIPED | BD_STAND_MAYBE_WIPED)) && bd_same_root(a->seen_at, f.root);
        if (unsaid) {
        } else if (!before && moved_folder(cat, f.root, a->id, MOVED_MS, &m)) {
            changed |= bd_drive_stand(cat, a->id, BD_STAND_MOVED, BD_STAND_LIKELY_WIPED | BD_STAND_MAYBE_WIPED);
            places_set(cat, a->id, m.from, m.to);
        } else if (f.is == 2) {
            changed |= bd_drive_stand(cat, a->id, BD_STAND_WIPED, FOUND_BITS & ~BD_STAND_WIPED);
            places_set(cat, a->id, NULL, NULL);
            last_root_set(cat, a->id, f.root);
        } else {
            int bit = f.nothing ? BD_STAND_MAYBE_WIPED : BD_STAND_LIKELY_WIPED;
            changed |= bd_drive_stand(cat, a->id, bit, (BD_STAND_LIKELY_WIPED | BD_STAND_MAYBE_WIPED | BD_STAND_MOVED) & ~bit) && !f.nothing;
            places_set(cat, a->id, f.root, NULL);
            if (!f.nothing) taken_add(cat, a->id, &f);
        }
    } else if (!f.hold && (a->standing & (FOUND_BITS & ~BD_STAND_WIPED))) {
        /* What was seen where it was seen is another disk, or as it should be:
         * nothing is said any more. With that disk away it stays said. */
        int there = !a->seen_at[0] || taken_is_another(cat, a, l, &f);
        char key[48], was[64] = "";
        likely_key(key, a->id);
        if (there && !at && (a->standing & BD_STAND_LIKELY_WIPED) && bd_setting_get(cat, key, was, sizeof(was)) && taken_before(cat, a->id, was, "")) there = 0;
        int off = BD_STAND_MAYBE_WIPED | (there || at ? BD_STAND_LIKELY_WIPED : 0);
        if (at) off |= BD_STAND_MOVED;
        int left = a->standing & (FOUND_BITS & ~BD_STAND_WIPED) & ~off;
        if (bd_drive_stand(cat, a->id, 0, off)) changed |= (a->standing & off & ~BD_STAND_MAYBE_WIPED) != 0;
        if (!left) places_set(cat, a->id, NULL, NULL);
    }
    free(at);
    free(f.root);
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

/* The drive is plugged in, with its ID file, on a volume that says volume of
 * itself: nothing said of another disk holds, and that disk is not it. */
void bd_media_found_there(bd_catalog *cat, int64_t media_id, const char *volume)
{
    char key[48], other[64] = "";
    bd_drive_stand(cat, media_id, 0, FOUND_BITS);
    places_set(cat, media_id, NULL, NULL);
    likely_key(key, media_id);
    char *list = volume_tells(volume) ? taken_without(cat, media_id, volume, "") : NULL;
    const char *at = list ? list : "";
    taken_disk t;
    while (taken_next(&at, &t)) volume_apart_add(cat, media_id, t.volume);
    free(list);
    taken_set(cat, media_id, NULL);
    if (!bd_setting_get(cat, key, other, sizeof(other))) return;
    if (volume_tells(volume) && !same_nocase(volume, other)) volume_apart_add(cat, media_id, other);
    bd_setting_del(cat, key);
}

void bd_media_not_its_disk(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    char key[48];
    if (!cat || !cat->db || !root) return;
    if (bd_test_hw_read) bd_test_hw_read(root, &hw);
    else bd_drive_hw_identity(root, &hw);
    volume_apart_add(cat, media_id, hw.volume_serial);
    if (bd_drive_stands(cat, media_id, BD_STAND_LIKELY_WIPED) && taken_before(cat, media_id, hw.volume_serial, hw.disk_id)) return;
    likely_key(key, media_id);
    bd_setting_del(cat, key);
    if (bd_drive_stand(cat, media_id, 0, BD_STAND_LIKELY_WIPED | BD_STAND_MAYBE_WIPED)) places_set(cat, media_id, NULL, NULL);
}

int bd_media_disk_elsewhere(bd_catalog *cat, int64_t media_id, const char *root)
{
    bd_drive_hw hw;
    int64_t total = 0, freeb = 0;
    if (bd_test_hw_read) bd_test_hw_read(root, &hw);
    else bd_drive_hw_identity(root, &hw);
    if (bd_disk_space(root, &total, &freeb) != 0) total = 0;
    return disk_is(cat, media_id, &hw, total, 0);
}

/* A disk plugged in at the same time as a drive is not that drive, however
 * alike the two are: kept for drives whose disks say no serial number, for the
 * day only the other one is there. */
static void seen_together(bd_catalog *cat, volumes *l)
{
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(cat->db,
                           "SELECT k.media_id, k.root FROM temp.connected k JOIN media m ON m.id=k.media_id WHERE m.secondary=0 AND m.retired_ms IS NULL",
                           -1, &q, NULL) != SQLITE_OK)
        return;
    while (bd_row(cat, q)) {
        int64_t id = sqlite3_column_int64(q, 0);
        const char *root = (const char *)sqlite3_column_text(q, 1);
        bd_disk_ident was;
        bd_disk_last(cat, id, &was);
        if (!root || bd_serial_tells(was.serial) || !volume_tells(was.volume)) continue;
        if (!l->n) volumes_load(l);
        for (int i = 0; i < l->n; i++) {
            volume *v = &l->v[i];
            if (on_volume(root, v->top) || !volume_ask(v) || v->locked || !volume_tells(v->hw.volume_serial)) continue;
            if (same_nocase(v->hw.volume_serial, was.volume) || volume_is_apart(cat, id, v->hw.volume_serial)) continue;
            if (disk_is(cat, id, &v->hw, v->total, 0)) volume_apart_add(cat, id, v->hw.volume_serial);
        }
    }
    sqlite3_finalize(q);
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
    free(f.itself);
    free(f.root);
    return gone;
}

static void note_wiped(bd_catalog *cat)
{
    /* A look, as at what is plugged in: no change that needs a save of its
     * own, unless what counts is other now. */
    int64_t before = cat->changes;
    int found = 0;
    if (bd_exec(cat, "UPDATE media SET standing=standing & ~(256|2048|4096), seen_at=NULL, belongs_at=NULL WHERE (standing & (256|2048|4096))<>0"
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
    seen_together(cat, &l);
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
