#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "platform.h"

#include <windows.h>
#include <winioctl.h>
#include <winnetwk.h>
#include <werapi.h>
#include <bcrypt.h>
#include "blake3.h"
#include <io.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <process.h>
#include <sys/stat.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

/* 100ns intervals between 1601-01-01 and 1970-01-01. */
#define BD_EPOCH_DIFF 116444736000000000LL

/* What Windows does to a path without the \\?\ prefix, and does not do
 * with it: a run of separators counts as one, a "." part goes, and ".."
 * takes away the part before it, never what keep covers (the "C:\" of a
 * drive path, or the "\\server\share\" of a network one). In place, on a
 * path with '\\' separators only. Without it, C:\a\b\..\c would name a
 * folder called ".." once prefixed. */
static void squeeze_dots(char *p, size_t keep)
{
    char *top = p + keep, *out = top, *in = top;
    while (*in) {
        while (*in == '\\') in++;
        if (!*in) break;
        char *e = in;
        while (*e && *e != '\\') e++;
        size_t seg = (size_t)(e - in);
        if (seg == 1 && in[0] == '.') {
            /* nothing */
        } else if (seg == 2 && in[0] == '.' && in[1] == '.') {
            while (out > top && out[-1] != '\\') out--;
            if (out > top) out--; /* the '\' before that part */
        } else {
            if (out > top) *out++ = '\\';
            memmove(out, in, seg);
            out += seg;
        }
        in = e;
    }
    *out = '\0';
}

/* ---- Names -------------------------------------------------------------------
 *
 * Windows' names are UTF-16 in which a surrogate may stand alone (half an
 * emoji, left by a program that cut a long name): NTFS keeps such a name
 * like any other. In BRODALF it is UTF-8 with that half as the three bytes
 * UTF-8's own scheme gives it (ED A0..BF 80..BF, "WTF-8"), which no valid
 * text holds, so every name goes there and back unchanged and its file is
 * backed up as any other. On Linux too a name may be no valid UTF-8, so
 * nothing else in BRODALF expects that. */

/* 1 if such a half stands at p, of n bytes. */
static int half_at(const char *p, size_t n)
{
    const unsigned char *u = (const unsigned char *)p;
    return n >= 3 && u[0] == 0xED && u[1] >= 0xA0 && u[1] <= 0xBF && (u[2] & 0xC0) == 0x80;
}

/* n bytes of UTF-8 as UTF-16 at out, which has room for n units (it never
 * takes more). Returns how many it took. */
static size_t units_of(const char *s, size_t n, wchar_t *out)
{
    size_t o = 0, i = 0;
    while (i < n) {
        size_t e = i;
        while (e < n && !half_at(s + e, n - e)) {
            const char *next = memchr(s + e + 1, 0xED, n - e - 1);
            e = next ? (size_t)(next - s) : n;
        }
        if (e > i) {
            int got = MultiByteToWideChar(CP_UTF8, 0, s + i, (int)(e - i), out + o, (int)(n - o));
            if (got > 0) o += (size_t)got;
        }
        if (e < n) {
            const unsigned char *u = (const unsigned char *)s + e;
            out[o++] = (wchar_t)(0xD000 | ((u[1] & 0x3F) << 6) | (u[2] & 0x3F));
            e += 3;
        }
        i = e;
    }
    return o;
}

/* UTF-8 text as UTF-16. NULL when out of memory. Caller frees. */
static wchar_t *wide_text(const char *s)
{
    size_t n = strlen(s);
    if (n > INT_MAX / 2) return NULL;
    wchar_t *w = malloc(sizeof(wchar_t) * (n + 1));
    if (w) w[units_of(s, n, w)] = L'\0';
    return w;
}

wchar_t *bd_wide(const char *utf8)
{
    return wide_text(utf8 ? utf8 : "");
}

/* UTF-8 -> UTF-16 with '\\' separators. Absolute paths get the long-path
 * prefix so paths longer than MAX_PATH work: \\?\ for a drive path
 * (C:\x becomes \\?\C:\x), \\?\UNC\ for a network path (\\server\share\x
 * becomes \\?\UNC\server\share\x). A path that already starts with \\?\ or
 * \\.\ is left as it is, and so is a relative one. Caller frees. */
static wchar_t *to_wide(const char *path)
{
    size_t len = strlen(path);
    char *tmp = malloc(len + 1);
    if (!tmp) return NULL;
    for (size_t i = 0; i <= len; i++) tmp[i] = path[i] == '/' ? '\\' : path[i];

    const char *from = tmp;
    const wchar_t *prefix = NULL;
    if (len >= 3 && tmp[1] == ':' && tmp[2] == '\\') {
        prefix = L"\\\\?\\";
        squeeze_dots(tmp, 3);
    } else if (len >= 3 && tmp[0] == '\\' && tmp[1] == '\\' && tmp[2] != '\\' &&
               !((tmp[2] == '?' || tmp[2] == '.') && tmp[3] == '\\')) {
        prefix = L"\\\\?\\UNC\\";
        from = tmp + 2; /* \\server\share -> \\?\UNC\server\share */
        /* "\\server\share\" stays as it is. */
        const char *share = strchr(from, '\\');
        const char *after = share ? strchr(share + 1, '\\') : NULL;
        if (after) squeeze_dots(tmp, (size_t)(after + 1 - tmp));
    }
    size_t plen = prefix ? wcslen(prefix) : 0;
    size_t n = strlen(from);
    wchar_t *w = n <= INT_MAX / 2 ? malloc(sizeof(wchar_t) * (n + 1 + plen)) : NULL;
    if (w) {
        if (prefix) wcscpy(w, prefix);
        w[plen + units_of(from, n, w + plen)] = L'\0';
    }
    free(tmp);
    return w;
}

wchar_t *bd_wide_path(const char *path)
{
    return to_wide(path);
}

/* A network path as 0.9.0 gave it, without the \\?\UNC\ prefix
 * (\\server\share\x), in place: for the volume queries, which only need
 * the share and are not documented for the prefixed form. */
static wchar_t *unprefix_unc(wchar_t *w)
{
    if (w && _wcsnicmp(w, L"\\\\?\\UNC\\", 8) == 0) {
        w[1] = L'\\';
        memmove(w + 2, w + 8, sizeof(wchar_t) * (wcslen(w + 8) + 1));
    }
    return w;
}

#ifndef WC_ERR_INVALID_CHARS
#define WC_ERR_INVALID_CHARS 0x00000080 /* winnls.h, Windows Vista and later */
#endif

/* n units of UTF-16 as UTF-8. NULL when out of memory. Caller frees. */
static char *utf8_of(const wchar_t *w, size_t n)
{
    if (n > INT_MAX / 4) return NULL;
    int len = n ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, (int)n, NULL, 0, NULL, NULL) : 0;
    char *s = malloc((len > 0 ? (size_t)len : n * 3) + 1);
    if (!s) return NULL;
    if (len > 0 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, (int)n, s, len, NULL, NULL) == len) {
        s[len] = '\0';
        return s;
    }
    if (len > 0) { /* cannot be: the same text again */
        free(s);
        return NULL;
    }
    /* A surrogate alone in it (units_of reads it back). */
    char *o = s;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = w[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t)(w[++i] - 0xDC00);
            *o++ = (char)(0xF0 | (c >> 18));
            *o++ = (char)(0x80 | ((c >> 12) & 0x3F));
            *o++ = (char)(0x80 | ((c >> 6) & 0x3F));
            *o++ = (char)(0x80 | (c & 0x3F));
        } else if (c < 0x80) {
            *o++ = (char)c;
        } else if (c < 0x800) {
            *o++ = (char)(0xC0 | (c >> 6));
            *o++ = (char)(0x80 | (c & 0x3F));
        } else {
            *o++ = (char)(0xE0 | (c >> 12));
            *o++ = (char)(0x80 | ((c >> 6) & 0x3F));
            *o++ = (char)(0x80 | (c & 0x3F));
        }
    }
    *o = '\0';
    return s;
}

static char *to_utf8(const wchar_t *w)
{
    return utf8_of(w, wcslen(w));
}

char *bd_utf8(const wchar_t *w)
{
    return to_utf8(w ? w : L"");
}

char *bd_link_target(const char *path, int *hidden_system)
{
    if (hidden_system) *hidden_system = 0;
    wchar_t *w = to_wide(path);
    if (!w) return NULL;
    DWORD attrs = GetFileAttributesW(w);
    if (hidden_system && attrs != INVALID_FILE_ATTRIBUTES)
        *hidden_system = (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    /* Opening it follows every link on the way. */
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    wchar_t got[MAX_PATH * 4];
    DWORD n = GetFinalPathNameByHandleW(h, got, MAX_PATH * 4, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (n == 0 || n >= MAX_PATH * 4) return NULL;
    wchar_t *p = got;
    if (_wcsnicmp(p, L"\\\\?\\UNC\\", 8) == 0) unprefix_unc(p);
    else if (wcsncmp(p, L"\\\\?\\", 4) == 0) p += 4;
    return to_utf8(p);
}

static int is_sep_w(char c) { return c == '/' || c == '\\'; }

int bd_path_is_full(const char *path)
{
    if (!path || !path[0]) return 0;
    if (is_sep_w(path[0]) && is_sep_w(path[1])) return 1;
    return path[1] == ':' && is_sep_w(path[2]);
}

char *bd_full_path(const char *path)
{
    /* A full path is kept as it was typed, as 0.13.0 and older kept every
     * path (its "." and ".." are dealt with wherever it is compared). */
    if (bd_path_is_full(path)) return _strdup(path);
    size_t len = strlen(path);
    char *tmp = malloc(len + 1);
    if (!tmp) return NULL;
    for (size_t i = 0; i <= len; i++) tmp[i] = path[i] == '/' ? '\\' : path[i];
    wchar_t *w = wide_text(tmp);
    free(tmp);
    if (!w) return NULL;
    DWORD need = GetFullPathNameW(w, 0, NULL, NULL);
    wchar_t *full = need ? malloc(sizeof(wchar_t) * need) : NULL;
    DWORD got = full ? GetFullPathNameW(w, need, full, NULL) : 0;
    free(w);
    char *out = got && got < need ? to_utf8(full) : NULL;
    free(full);
    return out ? out : _strdup(path);
}

char *bd_real_path(const char *path)
{
    if (!path || !path[0]) return NULL;
    if (path[1] == ':' && (is_sep_w(path[2]) || path[2] == '\0')) {
        wchar_t root[4] = {(wchar_t)path[0], L':', L'\\', 0};
        if (GetDriveTypeW(root) == DRIVE_REMOTE) {
            /* A mapped network drive: the network path Windows keeps for it,
             * also while it is not connected. */
            wchar_t dev[3] = {(wchar_t)path[0], L':', 0};
            wchar_t remote[MAX_PATH * 2];
            DWORD cap = MAX_PATH * 2;
            DWORD r = WNetGetConnectionW(dev, remote, &cap);
            if (r != NO_ERROR && r != ERROR_CONNECTION_UNAVAIL) return NULL;
            char *share = to_utf8(remote);
            if (!share) return NULL;
            size_t sl = strlen(share), rl = strlen(path + 2);
            char *out = malloc(sl + rl + 1);
            if (out) {
                memcpy(out, share, sl);
                memcpy(out + sl, path + 2, rl + 1);
            }
            free(share);
            return out;
        }
        /* A subst drive letter: the folder it stands for ("\\??\\C:\\x", or
         * "\\??\\UNC\\server\\share" for a network one). */
        wchar_t dev[3] = {(wchar_t)path[0], L':', 0}, target[MAX_PATH * 2];
        DWORD tn = QueryDosDeviceW(dev, target, MAX_PATH * 2);
        if (tn && wcsncmp(target, L"\\??\\", 4) == 0) {
            const wchar_t *t = target + 4;
            int unc = _wcsnicmp(t, L"UNC\\", 4) == 0;
            char *folder = to_utf8(unc ? t + 3 : t);
            if (!folder) return NULL;
            size_t fl = strlen(folder), rl = strlen(path + 2);
            char *joined = malloc(fl + rl + 2);
            if (joined) {
                size_t o = 0;
                if (unc) joined[o++] = '\\';
                memcpy(joined + o, folder, fl);
                memcpy(joined + o + fl, path + 2, rl + 1);
            }
            free(folder);
            if (!joined) return NULL;
            char *real = bd_real_path(joined);
            if (!real) return joined; /* a network folder, or one not there: as the subst says */
            free(joined);
            return real;
        }
    }
    if (is_sep_w(path[0]) && is_sep_w(path[1]) && !(path[2] == '?' && is_sep_w(path[3]) && path[4] && path[5] == ':'))
        return NULL; /* a network path: asking would go over the network */
    return bd_link_target(path, NULL);
}

/* t: as Windows counts, in 100 ns since 1601. */
static int64_t ns_of_100(int64_t t)
{
    t -= BD_EPOCH_DIFF;
    return t <= BD_TIME_FIRST / 100 ? BD_TIME_FIRST : t >= BD_TIME_LAST / 100 ? BD_TIME_LAST : t * 100;
}

static int64_t filetime_to_ns(FILETIME ft)
{
    return ns_of_100(((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
}

#define BD_RECALL_ON_OPEN 0x00040000u        /* FILE_ATTRIBUTE_RECALL_ON_OPEN */
#define BD_RECALL_ON_DATA_ACCESS 0x00400000u /* FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS */

/* A volume's own name, "\\?\Volume{...}", without what follows it: this
 * many characters. */
#define VOLUME_NAME_LEN 48

/* 1 if the folder w (whose reparse tag is IO_REPARSE_TAG_MOUNT_POINT) is
 * where a volume is mounted: a disk given a folder in place of a drive
 * letter, or beside one. A junction, which leads to a folder, has the same
 * tag; the two differ in what the tag's data name, a volume's top folder
 * or a folder. volume gets the volume's name. Reads the reparse point
 * alone: the disk need not be there. */
static int mounted_volume(const wchar_t *w, wchar_t volume[VOLUME_NAME_LEN + 1])
{
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    /* REPARSE_DATA_BUFFER (ntifs.h) for a mount point: the tag, two lengths,
     * where in names the name it leads to is and how long, the same for the
     * name to show, then the names. All 16 KB one may take. */
    typedef struct {
        DWORD tag;
        WORD data_len, reserved, name_at, name_len, print_at, print_len;
        wchar_t names[1];
    } mount_data;
    enum { MOUNT_DATA_MAX = 16 * 1024 };
    mount_data *d = malloc(MOUNT_DATA_MAX);
    DWORD got = 0;
    int is = 0;
    if (d && DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, NULL, 0, d, MOUNT_DATA_MAX, &got, NULL) &&
        d->tag == IO_REPARSE_TAG_MOUNT_POINT && offsetof(mount_data, names) + d->name_at + d->name_len <= got) {
        const wchar_t *n = d->names + d->name_at / sizeof(wchar_t);
        size_t len = d->name_len / sizeof(wchar_t);
        /* "\??\Volume{8-4-4-4-12}\", which the system reads as "\\?\...". */
        if ((len == VOLUME_NAME_LEN || (len == VOLUME_NAME_LEN + 1 && n[len - 1] == L'\\')) &&
            _wcsnicmp(n, L"\\??\\Volume{", 11) == 0 && n[VOLUME_NAME_LEN - 1] == L'}') {
            memcpy(volume, n, VOLUME_NAME_LEN * sizeof(wchar_t));
            volume[1] = L'\\';
            volume[VOLUME_NAME_LEN] = L'\0';
            is = 1;
        }
    }
    free(d);
    CloseHandle(h);
    return is;
}

/* The name of the volume that holds the file or folder w, every link on
 * the way followed; "" when the system does not say (a share). */
static void volume_holding(const wchar_t *w, wchar_t volume[VOLUME_NAME_LEN + 1])
{
    volume[0] = L'\0';
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    enum { CAP = 32 * 1024 }; /* no path is longer */
    wchar_t *p = malloc(CAP * sizeof(wchar_t));
    DWORD n = p ? GetFinalPathNameByHandleW(h, p, CAP, FILE_NAME_OPENED | VOLUME_NAME_GUID) : 0;
    if (n >= VOLUME_NAME_LEN && n < CAP && _wcsnicmp(p, L"\\\\?\\Volume{", 11) == 0) {
        memcpy(volume, p, VOLUME_NAME_LEN * sizeof(wchar_t));
        volume[VOLUME_NAME_LEN] = L'\0';
    }
    free(p);
    CloseHandle(h);
}

/* Only a reparse point that stands in for another path (a symbolic link or
 * a junction: a "name surrogate") is a link to leave out of a scan. Every
 * other reparse point is an ordinary file or folder with extra plumbing
 * behind it, above all OneDrive and Dropbox placeholders, which carry the
 * attribute even when the file is fully downloaded. Treating those as
 * links would leave a OneDrive folder entirely unprotected. So is a folder
 * a volume is mounted in (mounted: mounted_volume says so): what is in it
 * is nowhere else, as on Linux. */
static void fill_from_attrs(DWORD attrs, DWORD reparse_tag, int mounted, DWORD size_hi, DWORD size_lo, FILETIME mtime,
                            FILETIME btime, bd_stat_t *st)
{
    memset(st, 0, sizeof(*st));
    st->is_link = !mounted && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(reparse_tag);
    st->is_dir = !st->is_link && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    st->is_file = !st->is_link && !st->is_dir;
    st->size = st->is_file ? (int64_t)(((uint64_t)size_hi << 32) | size_lo) : 0;
    st->mtime_ns = filetime_to_ns(mtime);
    st->btime_ns = (btime.dwHighDateTime | btime.dwLowDateTime) ? filetime_to_ns(btime) : 0;
    /* Opening one of these makes OneDrive (or another cloud app) download it. */
    st->online_only = st->is_file && (attrs & (BD_RECALL_ON_DATA_ACCESS | BD_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)) != 0;
    st->efs = st->is_file && (attrs & FILE_ATTRIBUTE_ENCRYPTED) != 0;
    st->sparse = st->is_file && (attrs & FILE_ATTRIBUTE_SPARSE_FILE) != 0;
    int64_t marks = (attrs & FILE_ATTRIBUTE_READONLY ? BD_ATTR_READONLY : 0) | (attrs & FILE_ATTRIBUTE_HIDDEN ? BD_ATTR_HIDDEN : 0) |
                    (attrs & FILE_ATTRIBUTE_SYSTEM ? BD_ATTR_SYSTEM : 0);
    st->attrs = marks && !st->is_link ? BD_ATTR_WINDOWS | marks : 0;
}

static int win_errno(DWORD e);

int bd_set_attrs(const char *path, int64_t attrs)
{
    DWORD add = 0;
    if (attrs & BD_ATTR_WINDOWS)
        add = (attrs & BD_ATTR_READONLY ? FILE_ATTRIBUTE_READONLY : 0) | (attrs & BD_ATTR_HIDDEN ? FILE_ATTRIBUTE_HIDDEN : 0) |
              (attrs & BD_ATTR_SYSTEM ? FILE_ATTRIBUTE_SYSTEM : 0);
    wchar_t *w = to_wide(path);
    DWORD now = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    /* No permission to write for its owner. */
    if ((attrs & BD_ATTR_POSIX) && !(attrs & 0200) && now != INVALID_FILE_ATTRIBUTES && !(now & FILE_ATTRIBUTE_DIRECTORY))
        add = FILE_ATTRIBUTE_READONLY;
    int rc = now != INVALID_FILE_ATTRIBUTES && ((now & add) == add || SetFileAttributesW(w, (now | add) & ~(DWORD)FILE_ATTRIBUTE_NORMAL))
                 ? 0 : -1;
    if (rc) errno = win_errno(GetLastError());
    free(w);
    return rc;
}

/* The reparse tag of a reparse point. GetFileAttributesEx does not report
 * it; FindFirstFile does, without opening the file. When it cannot be read
 * the point is taken for a symbolic link, as before. */
static DWORD reparse_tag_of(const wchar_t *w)
{
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) return IO_REPARSE_TAG_SYMLINK;
    FindClose(h);
    return (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? fd.dwReserved0 : 0;
}

/* Only "no such file" and "no such folder" mean the path is not there.
 * Everything else (ERROR_NOT_READY, ERROR_DEVICE_NOT_CONNECTED, an I/O
 * error, access denied, a share that is down) means it could not be
 * looked at. */
int bd_stat_ex(const char *path, bd_stat_t *st)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    BOOL ok = GetFileAttributesExW(w, GetFileExInfoStandard, &fa);
    DWORD err = ok ? ERROR_SUCCESS : GetLastError();
    DWORD tag = (ok && (fa.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) ? reparse_tag_of(w) : 0;
    int mounted = 0;
    if (tag == IO_REPARSE_TAG_MOUNT_POINT) {
        /* The folder of the volume mounted there; the place alone, with
         * its disk not plugged in, is not that folder. */
        wchar_t volume[VOLUME_NAME_LEN + 1];
        mounted = mounted_volume(w, volume);
        if (mounted) volume_holding(w, volume);
        if (mounted && _wcsnicmp(volume, L"\\\\?\\Volume{", 11) != 0) {
            free(w);
            return -1;
        }
    }
    free(w);
    if (!ok) return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? 1 : -1;
    fill_from_attrs(fa.dwFileAttributes, tag, mounted, fa.nFileSizeHigh, fa.nFileSizeLow, fa.ftLastWriteTime, fa.ftCreationTime, st);
    return 0;
}

int bd_stat(const char *path, bd_stat_t *st)
{
    return bd_stat_ex(path, st) == 0 ? 0 : -1;
}

/* Folders made on a volume that keeps no log (FAT, exFAT): see "Folders
 * made new" below. */
static int note_new_folder(const wchar_t *w);
static void making_folders(int start);
static int name_lasts(const char *path);

/* top: a folder above that must be there, not made; "" for none. */
static int mkdirs_below(const char *top, const char *path)
{
    char *p = strdup(path);
    if (!p) return -1;
    size_t len = strlen(p);
    for (size_t i = 0; i < len; i++) if (p[i] == '/') p[i] = '\\';
    while (len > 3 && p[len - 1] == '\\') p[--len] = '\0';
    /* Most calls are for a folder that is there already (the next file of a
     * backup goes where the last one went): one look instead of a
     * CreateDirectory for every folder above it. */
    wchar_t *whole = to_wide(p);
    DWORD attr = whole ? GetFileAttributesW(whole) : INVALID_FILE_ATTRIBUTES;
    free(whole);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        free(p);
        return 0;
    }
    /* Skip the drive ("C:\") or UNC prefix ("\\server\share\"). */
    size_t start = 0;
    if (len >= 2 && p[1] == ':') start = 3;
    else if (len >= 2 && p[0] == '\\' && p[1] == '\\') {
        int seps = 0;
        for (start = 2; start < len && seps < 2; start++) if (p[start] == '\\') seps++;
    }
    size_t skip = strlen(top);
    while (skip > 0 && (top[skip - 1] == '/' || top[skip - 1] == '\\')) skip--;
    if (start < skip + 1 && skip) start = skip + 1;
    int rc = 0, why = 0;
    wchar_t *last = NULL; /* the last folder made */
    making_folders(1);
    for (size_t i = start; i <= len && rc == 0; i++) {
        if (p[i] != '\\' && p[i] != '\0') continue;
        char saved = p[i];
        p[i] = '\0';
        if (strlen(p) > 0) {
            wchar_t *w = to_wide(p);
            if (!w) {
                rc = -1;
                why = ENOMEM;
            } else if (CreateDirectoryW(w, NULL)) {
                free(last);
                last = w;
                w = NULL;
            } else {
                /* One that is there may refuse it for another reason (a
                 * folder above it nothing can be made in). */
                DWORD e = GetLastError();
                DWORD a = e == ERROR_ALREADY_EXISTS ? FILE_ATTRIBUTE_DIRECTORY : GetFileAttributesW(w);
                if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) {
                    rc = -1;
                    why = win_errno(e);
                }
            }
            free(w);
        }
        p[i] = saved;
    }
    if (rc == 0) {
        /* As on other systems: a file where the folder would go is not one. */
        whole = to_wide(p);
        attr = whole ? GetFileAttributesW(whole) : INVALID_FILE_ATTRIBUTES;
        free(whole);
        rc = attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) ? 0 : -1;
        why = ENOTDIR;
    }
    /* Each folder made here is on the volume of the last one. Noted also
     * when what was asked for could not be made: another call may find
     * the folders made and put files in them. */
    if (last && note_new_folder(last) != 0) rc = -1;
    making_folders(0);
    free(last);
    free(p);
    if (rc) errno = why ? why : EIO;
    return rc;
}

int bd_mkdirs(const char *path)
{
    return mkdirs_below("", path);
}

/* ---- Files another program holds for a moment ----------------------------
 * A virus scanner, an indexer or a sync client opens a file just after it
 * was written, and Windows then refuses to rename, delete, replace or write
 * it until that program lets go, mostly well within a second. So what
 * BRODALF does to its own files is tried again for a while when that is why
 * it failed, and only then: a file that is read-only, or a folder nobody
 * may write to, is refused at once. */
#define HELD_WAIT_MS 6000
/* For a minute after a wait ran out the next ones are short, unless one
 * succeeds, so that many files held for good do not each cost the whole
 * wait. */
#define HELD_WAIT_SHORT_MS 300
#define HELD_SHORT_FOR_MS 60000

typedef struct {
    ULONGLONG since; /* 0: not waited yet */
    DWORD most, step;
} held_wait;
static volatile LONG64 held_ran_out; /* when (GetTickCount64), 0 none */

/* Wait a little before the next try: 1 try again, 0 the time is up. */
static int held_again(held_wait *h)
{
    ULONGLONG now = GetTickCount64();
    if (!h->since) {
        h->since = now ? now : 1;
        if (!h->most) {
            ULONGLONG out = (ULONGLONG)InterlockedCompareExchange64(&held_ran_out, 0, 0);
            h->most = out && now - out < HELD_SHORT_FOR_MS ? HELD_WAIT_SHORT_MS : HELD_WAIT_MS;
        }
        h->step = 5;
    }
    if (now - h->since >= h->most) {
        InterlockedExchange64(&held_ran_out, (LONG64)now);
        return 0;
    }
    Sleep(h->step);
    if (h->step < 160) h->step *= 2;
    return 1;
}

/* It worked: after a wait, the next one may be long again. */
static void held_over(const held_wait *h)
{
    if (h->since) InterlockedExchange64(&held_ran_out, 0);
}

/* The name is of a file already deleted that a program still has open: it
 * is gone, and the name free, once that program closes it. */
static int name_going(const wchar_t *w)
{
    if (GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) return 0;
    DWORD e = GetLastError();
    return e == ERROR_ACCESS_DENIED || e == ERROR_DELETE_PENDING || e == ERROR_SHARING_VIOLATION;
}

/* Why e came when w was opened, deleted, or a file renamed to it: another
 * program holds the file (1), or something that waiting does not change. */
static int held_now(DWORD e, const wchar_t *w)
{
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_USER_MAPPED_FILE || e == ERROR_DELETE_PENDING)
        return 1;
    return e == ERROR_ACCESS_DENIED && w && name_going(w);
}

/* The same for a file to be replaced: Windows also says "access denied"
 * while any program has it open. A file set read-only, and one this account
 * may not delete, stay so. */
static int held_now_target(DWORD e, const wchar_t *w)
{
    if (held_now(e, w)) return 1;
    if (e != ERROR_ACCESS_DENIED || !w) return 0;
    DWORD attr = GetFileAttributesW(w);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY))) return 0;
    HANDLE h = CreateFileW(w, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(h);
    return 1;
}

/* CreateFileW for one of BRODALF's own files that is there, waiting while
 * another program holds it. */
static HANDLE open_held(const wchar_t *w, DWORD access, DWORD share, DWORD flags)
{
    held_wait wait = {0, 0, 0};
    for (;;) {
        HANDLE h = CreateFileW(w, access, share, NULL, OPEN_EXISTING, flags, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            held_over(&wait);
            return h;
        }
        DWORD e = GetLastError();
        if (!held_now(e, w) || !held_again(&wait)) {
            SetLastError(e);
            return h;
        }
    }
}

/* Rename a to b, replacing b, the way POSIX does it (NTFS, Windows 10 and
 * later): also while other programs have b open for reading; they keep
 * reading the old file. 0 when the system or the drive does not do that, or
 * it failed: MoveFileEx then says why. */
static int rename_posix(const wchar_t *a, const wchar_t *b)
{
    /* FILE_RENAME_INFO with its Flags, which older headers lack. */
    typedef struct {
        DWORD flags;
        HANDLE root;
        DWORD name_bytes;
        WCHAR name[1];
    } rename_ex;
    enum { FLAG_REPLACE = 1, FLAG_POSIX = 2, INFO_RENAME_EX = 22 };
    DWORD n = GetFullPathNameW(b, 0, NULL, NULL);
    size_t size = sizeof(rename_ex) + ((size_t)n + 1) * sizeof(wchar_t);
    rename_ex *ri = n ? calloc(1, size) : NULL;
    if (!ri) return 0;
    DWORD got = GetFullPathNameW(b, n, ri->name, NULL);
    int ok = 0;
    if (got > 0 && got < n) {
        ri->flags = FLAG_REPLACE | FLAG_POSIX;
        ri->name_bytes = (DWORD)(got * sizeof(wchar_t));
        HANDLE h = CreateFileW(a, DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            ok = SetFileInformationByHandle(h, (FILE_INFO_BY_HANDLE_CLASS)INFO_RENAME_EX, ri, (DWORD)size) != 0;
            CloseHandle(h);
        }
    }
    free(ri);
    return ok;
}

static int do_move(const char *from, const char *to, DWORD flags)
{
    wchar_t *a = to_wide(from), *b = to_wide(to);
    BOOL ok = FALSE;
    DWORD e = ERROR_NOT_ENOUGH_MEMORY;
    int replace = (flags & MOVEFILE_REPLACE_EXISTING) != 0;
    /* What is replaced is the database's file and the like: always the
     * whole wait. */
    held_wait wait = {0, replace ? HELD_WAIT_MS : 0, 0};
    while (a && b) {
        ok = (replace && rename_posix(a, b)) || MoveFileExW(a, b, flags);
        if (ok) break;
        e = GetLastError();
        if (!(replace ? held_now_target(e, b) : held_now(e, b)) || !held_again(&wait)) break;
    }
    if (ok) held_over(&wait);
    free(a);
    free(b);
    if (!ok) errno = win_errno(e);
    return ok ? 0 : -1;
}

const char *bd_test_rename_unconfirmed = NULL;

/* After a rename that happened: 0 when its new name lasts (name_lasts),
 * else -2 (errno EIO): renamed, not confirmed. */
static int renamed_lasts(const char *to)
{
    size_t lb = strlen(to), lt = bd_test_rename_unconfirmed ? strlen(bd_test_rename_unconfirmed) : 0;
    if (!(lt && lb >= lt && strcmp(to + lb - lt, bd_test_rename_unconfirmed) == 0) && name_lasts(to) == 0) return 0;
    errno = EIO;
    return -2;
}

/* Written through, and then flushed on this PC: the new name lasts when
 * the call returns, and a folder made new above it lasts too
 * (name_lasts). -2 when renamed but that was not confirmed. */
int bd_rename_replace(const char *from, const char *to)
{
    int rc = do_move(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    return rc == 0 ? renamed_lasts(to) : -1;
}

int bd_rename_noreplace(const char *from, const char *to)
{
    int rc = do_move(from, to, MOVEFILE_WRITE_THROUGH);
    return rc == 0 ? renamed_lasts(to) : -1;
}

int bd_remove(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    held_wait wait = {0, 0, 0};
    BOOL ok;
    DWORD e = 0;
    for (;;) {
        ok = DeleteFileW(w);
        if (ok) break;
        e = GetLastError();
        /* Deleted already, and going once the last program closes it. */
        if (e != ERROR_SHARING_VIOLATION || !held_again(&wait)) break;
    }
    if (ok) held_over(&wait);
    free(w);
    if (!ok) errno = win_errno(e);
    return ok ? 0 : -1;
}

int bd_remove_read_only(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    DWORD attrs = GetFileAttributesW(w);
    int ro = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
    if (ro) SetFileAttributesW(w, attrs & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    int rc = bd_remove(path), e = errno;
    if (rc && ro) SetFileAttributesW(w, attrs);
    free(w);
    errno = e;
    return rc;
}

int bd_rmdir_empty(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    BOOL ok = RemoveDirectoryW(w); /* fails when anything is left inside */
    free(w);
    return ok ? 0 : -1;
}

int bd_open_elsewhere(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return 0;
    HANDLE h = CreateFileW(w, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    int elsewhere = h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    free(w);
    return elsewhere;
}

struct bd_held_folder {
    HANDLE h;
    DWORD serial;
    char *path;
};

/* The serial number of the volume it is on. 0; -1 when it does not answer. */
static int volume_of(HANDLE h, DWORD *serial)
{
    BY_HANDLE_FILE_INFORMATION i;
    if (!GetFileInformationByHandle(h, &i)) return -1;
    *serial = i.dwVolumeSerialNumber;
    return i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 0 : -1;
}

static HANDLE open_folder(const char *path, DWORD access, DWORD share)
{
    wchar_t *w = to_wide(path);
    HANDLE h = w ? CreateFileW(w, access, share, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL) : INVALID_HANDLE_VALUE;
    free(w);
    return h;
}

bd_held_folder *bd_hold_folder(const char *path)
{
    bd_held_folder *f = calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->path = strdup(path);
    f->h = f->path ? open_folder(path, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE) : INVALID_HANDLE_VALUE;
    if (f->h != INVALID_HANDLE_VALUE && volume_of(f->h, &f->serial) == 0) return f;
    bd_release_folder(f);
    return NULL;
}

void bd_release_folder(bd_held_folder *f)
{
    if (!f) return;
    if (f->h != INVALID_HANDLE_VALUE) CloseHandle(f->h);
    free(f->path);
    free(f);
}

int bd_held_there(const bd_held_folder *f)
{
    DWORD held, now;
    HANDLE h = open_folder(f->path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    int same = h != INVALID_HANDLE_VALUE && volume_of(h, &now) == 0 && volume_of(f->h, &held) == 0 && now == f->serial && held == now;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return same;
}

int bd_held_mkdirs(const bd_held_folder *f, const char *path)
{
    return mkdirs_below(f->path, path);
}

#ifdef _MSC_VER
static __declspec(thread) int t_in_use;
#else
static __thread int t_in_use;
#endif

int bd_open_was_in_use(void)
{
    return t_in_use;
}

void bd_open_in_use_is(int in_use)
{
    t_in_use = in_use;
}

void bd_note_read_error(void)
{
    DWORD now = GetLastError();
    if (_doserrno == ERROR_LOCK_VIOLATION || now == ERROR_LOCK_VIOLATION) t_in_use = 1;
}

int bd_open_to_write_elsewhere(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    /* Opened letting nobody write: Windows refuses that while a program
     * that may write has the file open, or mapped into its memory. */
    HANDLE h = CreateFileW(w, FILE_READ_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD e = GetLastError();
    free(w);
    if (h == INVALID_HANDLE_VALUE) return e == ERROR_SHARING_VIOLATION ? 1 : -1;
    CloseHandle(h);
    return 0;
}

FILE *bd_fopen(const char *path, const char *mode)
{
    t_in_use = 0;
    wchar_t *w = to_wide(path);
    if (!w) return NULL;
    if (strcmp(mode, "rb") == 0) {
        /* Share everything, so a file another program is writing (a log, a
         * database) can still be read. */
        HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        DWORD err = GetLastError();
        free(w);
        if (h == INVALID_HANDLE_VALUE) {
            t_in_use = err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION;
            errno = win_errno(err);
            return NULL;
        }
        int fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
        if (fd < 0) { CloseHandle(h); return NULL; }
        FILE *f = _fdopen(fd, "rb");
        if (!f) _close(fd);
        return f;
    }
    wchar_t wmode[8];
    size_t i = 0;
    for (; mode[i] && i < 7; i++) wmode[i] = (wchar_t)mode[i];
    wmode[i] = 0;
    /* Written: one of BRODALF's own files, the database's among them:
     * always the whole wait. */
    held_wait wait = {0, HELD_WAIT_MS, 0};
    FILE *f;
    int why = 0;
    for (;;) {
        SetLastError(0);
        f = _wfopen(w, wmode);
        if (f) break;
        why = errno;
        DWORD e = GetLastError();
        t_in_use = e == ERROR_SHARING_VIOLATION;
        /* The log goes on without a line rather than hold everything up. */
        if (mode[0] == 'a' || !held_now(e, w) || !held_again(&wait)) break;
        t_in_use = 0;
    }
    if (f) held_over(&wait);
    free(w);
    if (!f) errno = why;
    return f;
}

FILE *bd_fopen_own(const char *path)
{
    held_wait wait = {0, 0, 0};
    for (;;) {
        FILE *f = bd_fopen(path, "rb");
        if (f) held_over(&wait);
        if (f || !t_in_use || !held_again(&wait)) return f;
    }
}

/* A file's identity: its volume and its ID there (128 bits where the
 * system has them, as on ReFS). 0 when unknown. */
static int file_identity(const char *path, ULONGLONG *vol, BYTE id[16])
{
    wchar_t *w = to_wide(path);
    if (!w) return 0;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return 0;
    FILE_ID_INFO fi;
    int ok = 0;
    memset(id, 0, 16);
    if (GetFileInformationByHandleEx(h, FileIdInfo, &fi, sizeof(fi))) {
        *vol = fi.VolumeSerialNumber;
        memcpy(id, &fi.FileId, 16);
        ok = 1;
    } else {
        BY_HANDLE_FILE_INFORMATION bi;
        if (GetFileInformationByHandle(h, &bi)) {
            *vol = bi.dwVolumeSerialNumber;
            memcpy(id, &bi.nFileIndexLow, 4);
            memcpy(id + 4, &bi.nFileIndexHigh, 4);
            ok = 1;
        }
    }
    CloseHandle(h);
    return ok;
}

int bd_file_ident(const char *path, char id[40], int64_t *made_ns)
{
    ULONGLONG vol;
    BYTE b[16];
    *made_ns = 0;
    if (!file_identity(path, &vol, b)) return -1;
    int any = 0;
    for (int i = 0; i < 16; i++) {
        any |= b[i];
        snprintf(id + 2 * i, 3, "%02x", b[i]);
    }
    wchar_t *w = to_wide(path);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (w && GetFileAttributesExW(w, GetFileExInfoStandard, &fa) &&
        (fa.ftCreationTime.dwLowDateTime | fa.ftCreationTime.dwHighDateTime))
        *made_ns = filetime_to_ns(fa.ftCreationTime);
    free(w);
    return any ? 0 : -1;
}

int bd_file_names(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    BY_HANDLE_FILE_INFORMATION bi;
    int n = GetFileInformationByHandle(h, &bi) ? (bi.nNumberOfLinks > 1000000 ? 1000000 : (int)bi.nNumberOfLinks) : 0;
    CloseHandle(h);
    return n;
}

int bd_same_file(const char *a, const char *b)
{
    ULONGLONG va, vb;
    BYTE ia[16], ib[16];
    if (!file_identity(a, &va, ia) || !file_identity(b, &vb, ib)) return -1;
    return va == vb && memcmp(ia, ib, 16) == 0;
}

/* The volume GUID path of the volume path is on ("\\?\Volume{...}\"), or
 * "" when the system does not say (a share). */
static void volume_guid_of(const char *path, wchar_t *out, DWORD cap)
{
    out[0] = 0;
    wchar_t *w = to_wide(path);
    if (!w) return;
    wchar_t mount[MAX_PATH + 1];
    if (GetVolumePathNameW(w, mount, MAX_PATH + 1) && !GetVolumeNameForVolumeMountPointW(mount, out, cap)) out[0] = 0;
    free(w);
}

int bd_same_folder(const char *a, const char *b)
{
    int same = bd_same_file(a, b);
    if (same != 1) return same;
    wchar_t ga[64], gb[64];
    volume_guid_of(a, ga, 64);
    volume_guid_of(b, gb, 64);
    /* A share or a drive the system names no volume for: as the file ID
     * says, which tells a share of a local folder by its server's volume. */
    if (!ga[0] || !gb[0]) return 1;
    return _wcsicmp(ga, gb) == 0;
}

FILE *bd_fopen_new(const char *path)
{
    t_in_use = 0;
    wchar_t *w = to_wide(path);
    if (!w) return NULL;
    /* The C library sets errno (EEXIST when the name is taken). */
    held_wait wait = {0, 0, 0};
    int fd, why = 0;
    for (;;) {
        SetLastError(0);
        fd = _wopen(w, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
        if (fd >= 0) break;
        why = errno;
        DWORD e = GetLastError();
        t_in_use = e == ERROR_SHARING_VIOLATION;
        /* Only a name about to be free (name_going) is waited for. */
        if (why == EEXIST || !held_now(e, w) || !held_again(&wait)) break;
        t_in_use = 0;
    }
    if (fd >= 0) held_over(&wait);
    free(w);
    if (fd < 0) {
        errno = why;
        return NULL;
    }
    FILE *f = _fdopen(fd, "wb");
    if (!f) {
        int e = errno;
        _close(fd);
        errno = e;
    }
    return f;
}

int bd_fsync(FILE *f)
{
    if (fflush(f) != 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) return -1;
    return FlushFileBuffers(h) ? 0 : -1;
}

void bd_drop_cached(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return;
    /* Opened for reading only, and closed at once: a file system that
     * finds only uncached handles on the file flushes and purges its cache. */
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_NO_BUFFERING, NULL);
    free(w);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

FILE *bd_fopen_uncached(const char *path)
{
    /* Two opens, as before: the cache is dropped only while no handle that
     * uses it has the file open, so the handle without buffering comes
     * first and is closed before the one that reads. Reading through it
     * instead would need whole sectors read into memory aligned to them,
     * which the hashing and the sealed-copy reader do not do. */
    bd_drop_cached(path);
    return bd_fopen_own(path);
}

int bd_set_mtime(FILE *f, int64_t mtime_ns)
{
    if (fflush(f) != 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) return -1;
    int64_t t = mtime_ns / 100 + BD_EPOCH_DIFF;
    if (t < 0) return -1; /* before 1601: cannot be set */
    FILETIME ft;
    ft.dwLowDateTime = (DWORD)((uint64_t)t & 0xffffffffu);
    ft.dwHighDateTime = (DWORD)((uint64_t)t >> 32);
    /* Only the last-write time; creation and access times stay. */
    return SetFileTime(h, NULL, NULL, &ft) ? 0 : -1;
}

int bd_file_write_on(FILE *f, int64_t at)
{
    (void)f;
    (void)at; /* Windows' lazy writer begins by itself, and slows the writer down when much waits */
    return 0;
}

static int ns_to_filetime(int64_t ns, FILETIME *ft)
{
    int64_t t = ns / 100 + BD_EPOCH_DIFF;
    if (t < 0) return -1;
    ft->dwLowDateTime = (DWORD)((uint64_t)t & 0xffffffffu);
    ft->dwHighDateTime = (DWORD)((uint64_t)t >> 32);
    return 0;
}

int bd_set_times(FILE *f, int64_t mtime_ns, int64_t btime_ns)
{
    if (fflush(f) != 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) return -1;
    FILETIME mt, bt;
    if (ns_to_filetime(mtime_ns, &mt) != 0) return -1;
    int have_b = btime_ns > 0 && ns_to_filetime(btime_ns, &bt) == 0;
    return SetFileTime(h, have_b ? &bt : NULL, NULL, &mt) ? 0 : -1;
}

/* Jobs keep the PC awake and, with low_priority, step aside for other
 * programs. Counted, since a scan's helper threads and nested jobs share
 * the one process-wide setting. */
static volatile LONG power_depth = 0;
static volatile LONG job_low = 0; /* the running job steps aside: so do its helper threads */

/* The processor goes to other programs first. Not Windows' background mode
 * (THREAD_MODE_BACKGROUND_BEGIN), whose reads and writes also wait until
 * the disk has nothing else to do, each on its own: on a disk that takes
 * some 500 a second a restore of small files took 56 s in place of 17, and
 * the reads of other programs waited longer meanwhile, not shorter. */
void bd_thread_low_priority(void)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
}

void bd_job_power_begin(int low)
{
    InterlockedExchange(&job_low, low ? 1 : 0);
    if (InterlockedIncrement(&power_depth) == 1)
        SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    if (low) bd_thread_low_priority();
    else SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
}

int bd_job_is_low(void)
{
    return job_low != 0;
}

void bd_job_power_end(void)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    if (InterlockedDecrement(&power_depth) <= 0) {
        power_depth = 0;
        SetThreadExecutionState(ES_CONTINUOUS);
    }
}

/* NtFlushBuffersFileEx (Windows 8 and later) can write a file's data and
 * metadata to the drive without making the drive flush its own cache
 * (FLUSH_FLAGS_NO_SYNC). NTFS documents that flag; other file systems may
 * not know it, so it is used on NTFS alone (light_flush). */
typedef struct { void *status; ULONG_PTR information; } bd_io_status;
typedef LONG (WINAPI *flush_ex_fn)(HANDLE, ULONG, PVOID, ULONG, bd_io_status *);
#define BD_FLUSH_FLAGS_NO_SYNC 0x00000002
#ifndef FILE_SUPPORTS_USN_JOURNAL
#define FILE_SUPPORTS_USN_JOURNAL 0x02000000
#endif

static HANDLE open_for_flush(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return INVALID_HANDLE_VALUE;
    /* FlushFileBuffers needs write access; it flushes everything cached for
     * the file, whichever handle wrote it. */
    HANDLE h = open_held(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_ATTRIBUTE_NORMAL);
    DWORD e = GetLastError();
    free(w);
    SetLastError(e);
    return h;
}

static flush_ex_fn get_flush_ex(void)
{
    static flush_ex_fn flush_ex;
    static volatile LONG looked;
    if (!looked) {
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        flush_ex = nt ? (flush_ex_fn)(void (*)(void))GetProcAddress(nt, "NtFlushBuffersFileEx") : NULL;
        InterlockedExchange(&looked, 1);
    }
    return flush_ex;
}

/* An errno value for a Windows error, never 0. */
static int win_errno(DWORD e)
{
    switch (e) {
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return ENOSPC;
    case ERROR_WRITE_PROTECT: return EROFS;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return EACCES;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_BAD_NETPATH:
    case ERROR_BAD_NET_NAME: return ENOENT;
    /* The drive or share went away, or has nothing in it. */
    case ERROR_NOT_READY:
    case ERROR_INVALID_DRIVE:
    case ERROR_DEV_NOT_EXIST:
    case ERROR_NETNAME_DELETED:
    case ERROR_NO_SUCH_DEVICE:
    case ERROR_FILE_INVALID: /* "the volume for a file has been externally altered" */
    case ERROR_DEVICE_NOT_CONNECTED:
    case ERROR_DEVICE_REMOVED:
    case ERROR_NO_MEDIA_IN_DRIVE: return ENODEV;
    case ERROR_INVALID_NAME:
    case ERROR_BAD_PATHNAME:
    case ERROR_DIRECTORY: return EINVAL;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS: return EEXIST;
    case ERROR_FILENAME_EXCED_RANGE: return ENAMETOOLONG;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY: return ENOMEM;
    default: return EIO;
    }
}

/* The name Windows gives the file of h, with its volume as how says
 * (VOLUME_NAME_NT: \Device\HarddiskVolume5\a\b; VOLUME_NAME_GUID:
 * \\?\Volume{...}\a\b). malloc'd; NULL when it does not say. */
static wchar_t *final_name(HANDLE h, DWORD how)
{
    wchar_t small[MAX_PATH + 1];
    DWORD n = GetFinalPathNameByHandleW(h, small, MAX_PATH + 1, FILE_NAME_OPENED | how);
    if (n == 0) return NULL;
    wchar_t *w = malloc(sizeof(wchar_t) * (n < MAX_PATH + 1 ? n + 1 : n));
    if (!w) return NULL;
    if (n < MAX_PATH + 1) {
        memcpy(w, small, sizeof(wchar_t) * (n + 1));
        return w;
    }
    DWORD m = GetFinalPathNameByHandleW(h, w, n, FILE_NAME_OPENED | how);
    if (m == 0 || m >= n) {
        free(w);
        return NULL;
    }
    return w;
}

/* How much of an NT path names the device: \Device\HarddiskVolume5 of
 * \Device\HarddiskVolume5\a\b; for the network (\Device\Mup, or a
 * redirector of its own) also the server and the share, past any part a
 * redirector puts in front of them (";LanmanRedirector", ";Z:000..."). 0
 * when it is no device path. *remote: it is on the network. */
static size_t device_part(const wchar_t *nt, int *remote)
{
    *remote = 0;
    if (_wcsnicmp(nt, L"\\Device\\", 8) != 0) return 0;
    const wchar_t *name = nt + 8, *end = wcschr(name, L'\\');
    size_t len = end ? (size_t)(end - name) : wcslen(name);
    if (!len) return 0;
    *remote = (len == 3 && _wcsnicmp(name, L"Mup", 3) == 0) ||
              (len >= 10 && _wcsnicmp(name + len - 10, L"Redirector", 10) == 0);
    const wchar_t *at = name + len;
    for (int want = *remote ? 2 : 0; want > 0 && *at == L'\\';) {
        const wchar_t *part = at + 1, *stop = wcschr(part, L'\\');
        if (!stop) stop = part + wcslen(part);
        if (stop == part) break;
        if (*part != L';') want--;
        at = stop;
    }
    return (size_t)(at - nt);
}

/* How data and names are made to last on a volume, told from a handle to
 * a file on it, never from the path's text (a drive letter may lead to a
 * share through a link). See "Layout on a drive" in docs/DESIGN.md.
 * - VOL_LOGGED: NTFS on a disk of this PC (\Device\HarddiskVolume<n>,
 *   saying it can keep an update sequence journal, as Windows' own NTFS
 *   does). Its log holds every change to names, written out in order: a
 *   full flush writes it out to the last change, every rename before it
 *   with it, and has the disk write out its cache. Data: each file written
 *   out without the disk's cache flush (FLUSH_FLAGS_NO_SYNC, which NTFS
 *   documents), then one full flush.
 * - VOL_FAT: FAT, FAT32 or exFAT on a disk of this PC: no log. The volume
 *   is flushed whole through its top folder (flush_volume_top), which
 *   writes out every file, every folder and the allocation table, then
 *   the disk's cache: once for a group's data, once for its names, which
 *   are renamed written through.
 * - VOL_OTHER: any other file system on this PC, or one whose device is
 *   not a disk volume or is not told: ReFS (that one flush makes every
 *   rename before it last is not tested there), UDF, file systems of other
 *   makers, a program that calls itself NTFS. Each file flushed in full,
 *   renamed written through, then one full flush has the disk write out
 *   its cache.
 * - VOL_SHARE: on the network. Each file flushed in full and renamed
 *   written through; what lasts after that is the server's to keep. */
enum { VOL_LOGGED, VOL_FAT, VOL_OTHER, VOL_SHARE };

static int fs_kind(HANDLE h, int disk)
{
    wchar_t fs[MAX_PATH + 1];
    DWORD flags = 0;
    if (!disk || !GetVolumeInformationByHandleW(h, NULL, 0, NULL, NULL, &flags, fs, MAX_PATH + 1)) return VOL_OTHER;
    if (_wcsicmp(fs, L"NTFS") == 0) return flags & FILE_SUPPORTS_USN_JOURNAL ? VOL_LOGGED : VOL_OTHER;
    if (_wcsicmp(fs, L"FAT") == 0 || _wcsicmp(fs, L"FAT32") == 0 || _wcsicmp(fs, L"exFAT") == 0) return VOL_FAT;
    return VOL_OTHER;
}

/* The volume a file is on, for flushing a group volume by volume (one full
 * flush has only its own volume's disk write out its cache) and for the
 * folders made new on it: its serial number in the low 32 bits and, above
 * them, a hash of the device it is on as Windows names it (device_part),
 * since a volume cloned from another has the other's serial number too. A
 * hash of 0: the device was not told, the serial number alone. 0 when
 * unknown (that file then is flushed on its own). *kind (NULL to leave
 * out): what kind of volume it is (VOL_OTHER when that cannot be told). */
static uint64_t volume_of_ex(HANDLE h, int *kind)
{
    BY_HANDLE_FILE_INFORMATION fi;
    int known = GetFileInformationByHandle(h, &fi) && fi.dwVolumeSerialNumber;
    uint32_t dev = 0;
    wchar_t *nt = final_name(h, VOLUME_NAME_NT);
    int net = 0;
    size_t n = nt ? device_part(nt, &net) : 0;
    if (n) {
        dev = 2166136261u; /* FNV-1a, letter case ignored */
        for (size_t i = 0; i < n; i++) {
            dev ^= (uint32_t)towupper(nt[i]);
            dev *= 16777619u;
        }
        if (!dev) dev = 1;
    }
    /* A volume the volume manager made on a disk: \Device\HarddiskVolume5. */
    int disk = !net && n > 22 && _wcsnicmp(nt, L"\\Device\\HarddiskVolume", 22) == 0;
    free(nt);
    if (kind) *kind = net ? VOL_SHARE : fs_kind(h, disk);
    return known ? ((uint64_t)dev << 32) | fi.dwVolumeSerialNumber : 0;
}

/* The Windows error for an NTSTATUS, as the system maps it (a disk full,
 * write-protected or gone says so, as FlushFileBuffers would); an I/O
 * error where it has none. */
typedef ULONG (WINAPI *status_error_fn)(LONG);
static DWORD error_of_status(LONG st)
{
    static status_error_fn to_error;
    static volatile LONG looked;
    if (!looked) {
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        to_error = nt ? (status_error_fn)(void (*)(void))GetProcAddress(nt, "RtlNtStatusToDosError") : NULL;
        InterlockedExchange(&looked, 1);
    }
    DWORD e = to_error ? to_error(st) : ERROR_MR_MID_NOT_FOUND;
    return e && e != ERROR_MR_MID_NOT_FOUND ? e : ERROR_IO_DEVICE;
}

/* The data of the file of h written out without the disk's cache flush
 * (only on VOL_LOGGED): 1 done; 0 the system does not do that (Windows 7,
 * or a driver that does not know the flag: a full flush must do it); -1
 * it failed (*e: why). A failure is never followed by a full flush: if a
 * write failed, what was cached of the file may be gone, and a full flush
 * would find nothing to write and succeed. */
static int light_flush(HANDLE h, flush_ex_fn flush_ex, DWORD *e)
{
    if (!flush_ex) return 0;
    bd_io_status io;
    memset(&io, 0, sizeof(io));
    LONG st = flush_ex(h, BD_FLUSH_FLAGS_NO_SYNC, NULL, 0, &io);
    if (st >= 0) return 1;
    switch ((ULONG)st) {
    case 0xC000000DUL: /* STATUS_INVALID_PARAMETER */
    case 0xC00000BBUL: /* STATUS_NOT_SUPPORTED */
    case 0xC0000010UL: /* STATUS_INVALID_DEVICE_REQUEST */
    case 0xC0000002UL: /* STATUS_NOT_IMPLEMENTED */
        return 0;
    }
    *e = error_of_status(st);
    return -1;
}

/* ---- Folders made new ----------------------------------------------------
 *
 * A file renamed written through, or flushed, has its own name written out
 * in its folder. On NTFS a folder made new is in the volume's log, written
 * out in order with that. FAT and exFAT keep no log, and a flush of a
 * folder other than the top one does nothing there: the name of a folder
 * made new, in the folder above it, is written out only when the system
 * gets to it. A copy in that folder would count before it lasts. On those
 * drives (any volume of this PC that is not VOL_LOGGED) bd_mkdirs notes
 * the volume; before anything in a new folder counts the volume is flushed
 * whole through a handle to its top folder, which on FAT has the driver
 * write out every folder, the allocation table and the files, and the
 * disk its cache, with no administrator rights (a handle to the volume
 * itself would need them). On FAT and exFAT that is the flush each group's
 * renames get anyway (names_last), which so serves for the folders too;
 * elsewhere it is one of its own (settle_new_folders, after the group's
 * flush). A network share is the server's to keep. */
typedef struct new_folders {
    struct new_folders *next;
    uint64_t volume;  /* volume_of_ex */
    wchar_t *top;     /* its top folder: \\?\Volume{...}\ */
    LONG64 made;      /* folders made on it, counted */
    LONG64 flushed;   /* made as it was when the last flush that worked began */
    int busy;         /* a flush of it runs */
} new_folders;

static SRWLOCK nf_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE nf_changed = CONDITION_VARIABLE_INIT;
static new_folders *nf_list;            /* never freed: one per volume */
static volatile LONG nf_waiting;        /* volumes with folders made and not flushed */
static volatile LONG nf_making;         /* bd_mkdirs making folders, not yet noted */
static volatile LONG nf_lost;           /* folders made whose volume could not be noted */
typedef struct lost_folder {
    struct lost_folder *next;
    wchar_t *path;
} lost_folder;
static lost_folder *nf_lost_list;       /* those of nf_lost to look at again; the rest stay */
static SRWLOCK nf_retry = SRWLOCK_INIT; /* one look again at a time */
static volatile LONG nf_count[3];       /* flushes done, not supported, failed */

void bd_test_folder_flushes(long *done, long *unsupported, long *failed)
{
    *done = InterlockedCompareExchange(&nf_count[0], 0, 0);
    *unsupported = InterlockedCompareExchange(&nf_count[1], 0, 0);
    *failed = InterlockedCompareExchange(&nf_count[2], 0, 0);
}

/* The same volume: the same serial number and device, or the same serial
 * number where the device of one was not told. */
static int same_volume(uint64_t a, uint64_t b)
{
    return (uint32_t)a == (uint32_t)b && ((a >> 32) == (b >> 32) || !(a >> 32) || !(b >> 32));
}

/* Is any folder made new not flushed yet? Costs nothing when none is. */
static int folders_waiting(void)
{
    return InterlockedCompareExchange(&nf_waiting, 0, 0) != 0 || InterlockedCompareExchange(&nf_making, 0, 0) != 0 ||
           InterlockedCompareExchange(&nf_lost, 0, 0) != 0;
}

/* bd_mkdirs starts (1) or ends (0) making folders. Until it has noted
 * them, a call that would flush them waits: another thread may already
 * have found one there and written a file in it. */
static void making_folders(int start)
{
    if (start) {
        InterlockedIncrement(&nf_making);
        return;
    }
    AcquireSRWLockExclusive(&nf_lock);
    InterlockedDecrement(&nf_making);
    WakeAllConditionVariable(&nf_changed);
    ReleaseSRWLockExclusive(&nf_lock);
}

/* The top folder of the volume h is on, to open: \\?\Volume{...}\, or
 * the device's own path (\\?\GLOBALROOT\Device\HarddiskVolume5\) where the
 * volume has no such name. malloc'd; NULL if neither is told. */
static wchar_t *top_folder_of(HANDLE h)
{
    wchar_t *g = final_name(h, VOLUME_NAME_GUID);
    if (g && wcsncmp(g, L"\\\\?\\", 4) == 0) {
        wchar_t *end = wcschr(g + 4, L'\\');
        if (end) {
            end[1] = L'\0';
            return g;
        }
    }
    free(g);
    wchar_t *nt = final_name(h, VOLUME_NAME_NT);
    int net = 0;
    size_t n = nt ? device_part(nt, &net) : 0;
    wchar_t *top = n && !net ? malloc(sizeof(wchar_t) * (n + 16)) : NULL;
    if (top) {
        wcscpy(top, L"\\\\?\\GLOBALROOT");
        wcsncat(top, nt, n);
        wcscat(top, L"\\");
    }
    free(nt);
    return top;
}

/* Note the volume of w, a folder made new, unless that keeps its own log
 * of new names (VOL_LOGGED) or is on the network: 0 noted, or nothing to
 * note; 1 it is not there, nor any folder above it (the drive is gone:
 * nothing in it can count); -1 it cannot be looked at (errno set). A
 * folder gone already, as when another thread removed it, empty, after a
 * move (drop_empty_parents), may have had folders made with it above it
 * that are still there, on the same volume: the nearest one there is
 * looked at instead. */
static int note_folder(const wchar_t *w)
{
    if (_wcsnicmp(w, L"\\\\?\\UNC\\", 8) == 0) return 0;
    if (_wcsnicmp(w, L"\\\\?\\", 4) == 0 && w[4] && w[5] == L':') {
        wchar_t root[4] = {w[4], L':', L'\\', 0};
        if (GetDriveTypeW(root) == DRIVE_REMOTE) return 0;
    }
    wchar_t *at = _wcsdup(w);
    if (!at) {
        errno = ENOMEM;
        return -1;
    }
    size_t keep = _wcsnicmp(at, L"\\\\?\\", 4) == 0 && at[4] && at[5] == L':' && at[6] == L'\\' ? 7 : 0;
    HANDLE h;
    DWORD first_err = 0;
    for (;;) {
        h = CreateFileW(at, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        DWORD e = GetLastError();
        /* A folder that cannot be looked at (too deep a path, no access):
         * the nearest folder above it that can is on the same volume, and
         * flushing that volume makes it last too, so that volume is noted.
         * Not one lost folder holding up every later write on every
         * volume (critique 0.23.0, U84). */
        if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND && e != ERROR_INVALID_DRIVE && !first_err) first_err = e;
        /* One folder up: within the drive's top folder, or the current
         * folder last for a relative path. */
        wchar_t *cut;
        if (keep) {
            if (wcslen(at) <= keep) break;
            cut = wcsrchr(at + keep, L'\\');
            if (cut) *cut = L'\0';
            else at[keep] = L'\0';
        } else if ((cut = wcsrchr(at, L'\\')) != NULL && cut != at) {
            *cut = L'\0';
        } else if (wcscmp(at, L".") != 0) {
            wcscpy(at, L".");
        } else {
            break;
        }
    }
    free(at);
    if (h == INVALID_HANDLE_VALUE && first_err) {
        errno = win_errno(first_err);
        return -1;
    }
    if (h == INVALID_HANDLE_VALUE) return 1;
    int kind;
    uint64_t vol = volume_of_ex(h, &kind);
    if (kind == VOL_LOGGED || kind == VOL_SHARE) {
        CloseHandle(h);
        return 0;
    }
    AcquireSRWLockShared(&nf_lock);
    new_folders *v = nf_list;
    while (v && v->volume != vol) v = v->next;
    ReleaseSRWLockShared(&nf_lock);
    wchar_t *top = v ? NULL : top_folder_of(h);
    CloseHandle(h);
    /* A volume whose top folder is not told cannot be flushed whole: its
     * new folders are left to it, as on a drive that does not flush
     * (flush_volume_top's 1), not held as lost for good (U84). */
    if (!v && !top) {
        InterlockedIncrement(&nf_count[1]);
        return 0;
    }
    AcquireSRWLockExclusive(&nf_lock);
    for (v = nf_list; v && v->volume != vol;) v = v->next;
    if (!v && (v = calloc(1, sizeof(*v))) != NULL) {
        v->volume = vol;
        v->top = top;
        top = NULL;
        v->next = nf_list;
        nf_list = v;
    }
    if (v) {
        if (v->made == v->flushed) InterlockedIncrement(&nf_waiting);
        v->made++;
    }
    ReleaseSRWLockExclusive(&nf_lock);
    free(top);
    if (!v) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

/* bd_mkdirs made folders, the last of them at w: note its volume
 * (note_folder). 0, or -1 when the folder cannot be looked at (errno
 * set): it then does not count as made. But it is there, and bd_mkdirs in
 * another thread, or the next call for it, finds it and puts files in it
 * with nothing noted: so it is counted as lost (nf_lost), and until it is
 * looked at again and noted, or found gone (settle_new_folders, each
 * time), nothing counts on a volume whose new folders are flushed apart
 * from its names, since that folder may be on it. A volume flushed whole
 * after its names (FAT, exFAT) still counts: that flush makes every folder
 * on it last, noted or not. Lost with no memory to keep its path, it stays
 * lost for good. */
static int note_new_folder(const wchar_t *w)
{
    if (note_folder(w) >= 0) return 0;
    int saved = errno;
    lost_folder *f = malloc(sizeof(*f));
    wchar_t *copy = f ? _wcsdup(w) : NULL;
    AcquireSRWLockExclusive(&nf_lock);
    InterlockedIncrement(&nf_lost);
    if (copy) {
        f->path = copy;
        f->next = nf_lost_list;
        nf_lost_list = f;
        f = NULL;
    }
    ReleaseSRWLockExclusive(&nf_lock);
    free(f);
    errno = saved;
    return -1;
}

/* The folders lost (nf_lost) looked at again: each one noted now, or gone
 * with every folder above it, no longer stops anything. 1 if any is still
 * lost. */
static int lost_folders_left(void)
{
    if (InterlockedCompareExchange(&nf_lost, 0, 0) == 0) return 0;
    AcquireSRWLockExclusive(&nf_retry);
    AcquireSRWLockExclusive(&nf_lock);
    lost_folder *look = nf_lost_list, *keep = NULL;
    nf_lost_list = NULL;
    ReleaseSRWLockExclusive(&nf_lock);
    while (look) {
        lost_folder *f = look;
        look = f->next;
        if (note_folder(f->path) < 0) {
            f->next = keep;
            keep = f;
            continue;
        }
        InterlockedDecrement(&nf_lost);
        free(f->path);
        free(f);
    }
    AcquireSRWLockExclusive(&nf_lock);
    while (keep) {
        lost_folder *f = keep;
        keep = f->next;
        f->next = nf_lost_list;
        nf_lost_list = f;
    }
    ReleaseSRWLockExclusive(&nf_lock);
    ReleaseSRWLockExclusive(&nf_retry);
    return InterlockedCompareExchange(&nf_lost, 0, 0) != 0;
}

/* Flush the volume whole through its top folder: 0 done; 1 the drive does
 * not do that (it says so, or its top folder cannot be opened to write),
 * so its new folders are left to it, as before; -1 it failed (an I/O
 * error, the drive gone). */
static int flush_volume_top(const wchar_t *top)
{
    HANDLE h = CreateFileW(top, FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD e = 0;
    int opened = h != INVALID_HANDLE_VALUE;
    if (!opened) e = GetLastError();
    else if (!FlushFileBuffers(h)) e = GetLastError();
    if (opened) CloseHandle(h);
    int rc = !e ? 0
             : e == ERROR_INVALID_FUNCTION || e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_PARAMETER ||
                       (!opened && e == ERROR_ACCESS_DENIED)
                 ? 1
                 : -1;
    InterlockedIncrement(&nf_count[rc == 0 ? 0 : rc == 1 ? 1 : 2]);
    return rc;
}

/* A FAT or exFAT volume (VOL_FAT), the one h is on, flushed whole now,
 * as flush_volume_top: what that gives, 1 also when its top folder is not
 * told. A flush that worked has also made last every folder made on the
 * volume before it began: they no longer wait. */
static int flush_fat_volume(HANDLE h, uint64_t volume)
{
    wchar_t *top = top_folder_of(h);
    if (!top) return 1;
    AcquireSRWLockShared(&nf_lock);
    new_folders *v = nf_list;
    while (v && !same_volume(v->volume, volume)) v = v->next;
    LONG64 upto = v ? v->made : 0;
    ReleaseSRWLockShared(&nf_lock);
    int rc = flush_volume_top(top);
    free(top);
    if (rc == 0 && v) {
        AcquireSRWLockExclusive(&nf_lock);
        if (upto > v->flushed) {
            if (v->flushed < v->made && upto >= v->made) InterlockedDecrement(&nf_waiting);
            v->flushed = upto;
        }
        WakeAllConditionVariable(&nf_changed);
        ReleaseSRWLockExclusive(&nf_lock);
    }
    return rc;
}

/* Every folder made on the volume (0: on any volume) before this call
 * lasts: the volume is flushed once, unless a flush that began after they
 * were made has done it (another thread's, waited for). 0 nothing waits
 * now; 1 a drive does not do it (as before); -1 a flush failed, or a
 * folder made could not be noted (nf_lost) and, looked at again, still
 * cannot be, so may be on the volume. */
static int settle_new_folders(uint64_t volume)
{
    if (!folders_waiting()) return 0;
    if (lost_folders_left()) return -1;
    int result = 0;
    AcquireSRWLockExclusive(&nf_lock);
    while (InterlockedCompareExchange(&nf_making, 0, 0) != 0) SleepConditionVariableSRW(&nf_changed, &nf_lock, INFINITE, 0);
    /* Lost by a bd_mkdirs waited for just now: another thread may have
     * put a file in it already. Looked at again next time. */
    if (InterlockedCompareExchange(&nf_lost, 0, 0) != 0) {
        ReleaseSRWLockExclusive(&nf_lock);
        return -1;
    }
    for (new_folders *v = nf_list; v; v = v->next) {
        if (volume && !same_volume(v->volume, volume)) continue;
        LONG64 want = v->made;
        while (v->flushed < want) {
            if (v->busy) {
                SleepConditionVariableSRW(&nf_changed, &nf_lock, INFINITE, 0);
                continue;
            }
            LONG64 upto = v->made;
            v->busy = 1;
            ReleaseSRWLockExclusive(&nf_lock);
            int rc = flush_volume_top(v->top);
            AcquireSRWLockExclusive(&nf_lock);
            v->busy = 0;
            if (rc >= 0 && upto > v->flushed) {
                int was_waiting = v->flushed < v->made;
                v->flushed = upto;
                if (was_waiting && v->flushed >= v->made) InterlockedDecrement(&nf_waiting);
            }
            WakeAllConditionVariable(&nf_changed);
            if (rc < 0) {
                result = -1;
                break;
            }
            if (rc > 0 && !result) result = 1;
        }
    }
    ReleaseSRWLockExclusive(&nf_lock);
    return result;
}

/* Names given written through on a volume of this kind last, h a file or
 * folder there: the disk writes out its cache, which a full flush of h
 * has it do (with flush, h opened to write), and every folder made new on
 * the volume lasts. On FAT and exFAT one flush of the volume whole does
 * both, and is done also without flush when folders wait. Not on a share:
 * the server keeps it. 0, or -1 when a flush failed. */
static int names_last(HANDLE h, int flush, uint64_t volume, int kind)
{
    if (kind == VOL_SHARE) return 0;
    if (kind == VOL_FAT && (flush || folders_waiting())) {
        int whole = flush_fat_volume(h, volume);
        if (whole <= 0) return whole;
    }
    if (flush && !FlushFileBuffers(h)) return -1;
    return kind == VOL_LOGGED || settle_new_folders(volume) >= 0 ? 0 : -1;
}

/* Flush the folder that holds path, opened to add files (no write access
 * to the file itself is needed): NTFS writes out its log with it, every
 * change to names before it included, and has the disk write out its
 * cache; elsewhere the folder's own entries. 0, or -1. */
static int flush_parent_folder(const wchar_t *w)
{
    size_t len = wcslen(w);
    while (len > 0 && w[len - 1] != L'\\' && w[len - 1] != L'/') len--;
    if (len == 0) return -1;
    wchar_t *dir = malloc(sizeof(wchar_t) * (len + 1));
    if (!dir) return -1;
    memcpy(dir, w, sizeof(wchar_t) * len);
    dir[len] = L'\0';
    /* "\\?\X:\" keeps its last backslash: the top folder. */
    if (len > 1 && !(len >= 3 && dir[len - 2] == L':')) dir[len - 1] = L'\0';
    HANDLE h = CreateFileW(dir, FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(dir);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    return ok ? 0 : -1;
}

long bd_test_removals_made_last = 0;

int bd_removal_lasts(const char *path)
{
    InterlockedIncrement(&bd_test_removals_made_last);
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    /* The folder it was in, to learn its volume. */
    size_t len = wcslen(w);
    while (len > 0 && w[len - 1] != L'\\' && w[len - 1] != L'/') len--;
    wchar_t *dir = len ? malloc(sizeof(wchar_t) * (len + 1)) : NULL;
    if (dir) {
        memcpy(dir, w, sizeof(wchar_t) * len);
        dir[len] = L'\0';
        /* "\\?\X:\" keeps its last backslash: the top folder. */
        if (len > 1 && !(len >= 3 && dir[len - 2] == L':')) dir[len - 1] = L'\0';
    }
    HANDLE h = dir ? CreateFileW(dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                   : INVALID_HANDLE_VALUE;
    free(dir);
    int rc = -1;
    if (h != INVALID_HANDLE_VALUE) {
        int kind;
        uint64_t vol = volume_of_ex(h, &kind);
        if (kind == VOL_SHARE) rc = 0;
        else if (kind == VOL_FAT) rc = flush_fat_volume(h, vol);
        else rc = flush_parent_folder(w);
        CloseHandle(h);
    }
    free(w);
    if (rc < 0) errno = EIO;
    return rc;
}

/* After a rename written through to path (bd_rename_replace,
 * bd_rename_noreplace): names_last, through a handle to the file (or
 * folder) by its new name. One that cannot be opened to write (read-only,
 * held by an antivirus program, its access denied) is made to last
 * without it: on FAT and exFAT the volume flushed whole (which needs only
 * a handle to read its name; a drive that cannot be flushed so does not
 * confirm it), elsewhere a flush of the folder it is in (on NTFS that
 * writes out the log), then the folders made new there as usual. 0, or
 * -1 (errno EIO): the rename is not confirmed. */
static int name_lasts(const char *path)
{
    wchar_t *w = to_wide(path);
    DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE h = w ? CreateFileW(w, GENERIC_WRITE, share, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                 : INVALID_HANDLE_VALUE;
    int writable = h != INVALID_HANDLE_VALUE;
    if (!writable && w) h = CreateFileW(w, FILE_READ_ATTRIBUTES, share, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    int rc = -1;
    if (h != INVALID_HANDLE_VALUE) {
        int kind;
        uint64_t vol = volume_of_ex(h, &kind);
        if (writable || kind == VOL_SHARE) {
            rc = names_last(h, writable, vol, kind);
        } else {
            /* On FAT and exFAT a flush of a folder other than the top
             * one does nothing: the volume whole, or nothing confirms it. */
            if (kind == VOL_FAT) rc = flush_fat_volume(h, vol) == 0 ? 0 : -1;
            else if (flush_parent_folder(w) == 0) rc = kind == VOL_LOGGED || settle_new_folders(vol) >= 0 ? 0 : -1;
        }
        CloseHandle(h);
    }
    free(w);
    if (rc == 0) return 0;
    errno = EIO;
    return -1;
}

/* Rename the open file h to path, never over a file there, without
 * waiting on the disk. 0 done, 1 something is at path, -1 other error
 * (*e: why). */
static int rename_open_file(HANDLE h, const char *path, DWORD *e)
{
    *e = ERROR_NOT_ENOUGH_MEMORY;
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    size_t len = wcslen(w);
    size_t size = sizeof(FILE_RENAME_INFO) + len * sizeof(wchar_t);
    FILE_RENAME_INFO *ri = calloc(1, size); /* ReplaceIfExists FALSE, no RootDirectory */
    if (!ri) {
        free(w);
        return -1;
    }
    ri->FileNameLength = (DWORD)(len * sizeof(wchar_t));
    memcpy(ri->FileName, w, (len + 1) * sizeof(wchar_t));
    BOOL ok = SetFileInformationByHandle(h, FileRenameInfo, ri, (DWORD)size);
    *e = ok ? 0 : GetLastError();
    free(ri);
    free(w);
    if (ok) return 0;
    return *e == ERROR_ALREADY_EXISTS || *e == ERROR_FILE_EXISTS ? 1 : -1;
}

/* The old way: renamed written through, the call returning when the new
 * name is on the disk, or in its cache (names_last after). 0, 1 something
 * is at to, -1 (*e: why). */
static int rename_written_through(const char *from, const char *to, int *e)
{
    bd_stat_t st;
    *e = 0;
    if (bd_stat(to, &st) == 0) return 1;
    if (do_move(from, to, MOVEFILE_WRITE_THROUGH) == 0) return 0;
    int why = errno;
    if (bd_stat(to, &st) == 0) return 1;
    *e = why;
    return -1;
}

/* The data of a group of files written out (bd_fsync_paths, and step 1 of
 * bd_settle_files): each opened (h[i], kept open) and flushed as its
 * volume allows (the kinds above), each volume's own flush at the end. A
 * group of one, or a file whose volume is not known, gets a full flush of
 * its own. Each write-out waits on the disk, so a few threads share them:
 * the disk takes several at once. */
enum { SETTLE_THREADS = 8 };
enum { WAIT_NONE, WAIT_FULL, WAIT_WHOLE }; /* what a file's data waits for */
typedef struct {
    char **paths;
    size_t n;
    DWORD access;          /* each file is opened for this */
    flush_ex_fn flush_ex;
    HANDLE *h;             /* INVALID_HANDLE_VALUE when it failed: err[i] says why */
    uint64_t *vol;         /* volume_of_ex, 0 not known */
    int *kind;             /* VOL_... */
    int *err;              /* 0, or an errno value */
    unsigned char *wait;   /* WAIT_FULL: one full flush of the volume (after a light one); WAIT_WHOLE: the volume whole */
    unsigned char *whole;  /* its data was written out by a flush of the volume whole (FAT, exFAT) that worked */
    volatile LONG next;
} settle_open;

static void settle_open_free(settle_open *s)
{
    free(s->h);
    free(s->vol);
    free(s->kind);
    free(s->err);
    free(s->wait);
    free(s->whole);
}

/* 0, or -1 when memory runs out. */
static int settle_open_init(settle_open *s, char **paths, size_t n, DWORD access)
{
    memset(s, 0, sizeof(*s));
    s->paths = paths;
    s->n = n;
    s->access = access;
    s->flush_ex = get_flush_ex();
    s->h = malloc(n * sizeof(*s->h));
    s->vol = calloc(n, sizeof(*s->vol));
    s->kind = calloc(n, sizeof(*s->kind));
    s->err = calloc(n, sizeof(*s->err));
    s->wait = calloc(n, sizeof(*s->wait));
    s->whole = calloc(n, sizeof(*s->whole));
    if (s->h && s->vol && s->kind && s->err && s->wait && s->whole) return 0;
    settle_open_free(s);
    return -1;
}

static void settle_open_one(settle_open *s, size_t i)
{
    wchar_t *w = to_wide(s->paths[i]);
    HANDLE h = w ? open_held(w, s->access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_ATTRIBUTE_NORMAL)
                 : INVALID_HANDLE_VALUE;
    DWORD e = w ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY;
    free(w);
    s->h[i] = INVALID_HANDLE_VALUE;
    if (h == INVALID_HANDLE_VALUE) {
        s->err[i] = win_errno(e);
        return;
    }
    int kind;
    uint64_t vol = volume_of_ex(h, &kind);
    int wait = WAIT_NONE, lit = 0;
    if (s->n > 1 && vol && kind == VOL_FAT) wait = WAIT_WHOLE;
    if (s->n > 1 && vol && kind == VOL_LOGGED) {
        lit = light_flush(h, s->flush_ex, &e);
        if (lit > 0) wait = WAIT_FULL;
    }
    if (lit >= 0 && !wait && !FlushFileBuffers(h)) {
        e = GetLastError();
        lit = -1;
    }
    if (lit < 0) {
        s->err[i] = win_errno(e);
        CloseHandle(h);
        return;
    }
    s->h[i] = h;
    s->vol[i] = vol;
    s->kind[i] = kind;
    s->wait[i] = (unsigned char)wait;
}

static DWORD WINAPI settle_open_worker(LPVOID arg)
{
    settle_open *s = arg;
    for (;;) {
        LONG i = InterlockedIncrement(&s->next) - 1;
        if (i < 0 || (size_t)i >= s->n) break;
        settle_open_one(s, (size_t)i);
    }
    return 0;
}

static DWORD WINAPI settle_open_thread(LPVOID arg)
{
    if (job_low) bd_thread_low_priority();
    return settle_open_worker(arg);
}

static void settle_data(settle_open *s)
{
    HANDLE workers[SETTLE_THREADS];
    int nw = 0;
    for (size_t want = s->n / 16; nw < SETTLE_THREADS && (size_t)nw < want; nw++) {
        workers[nw] = CreateThread(NULL, 0, settle_open_thread, s, 0, NULL);
        if (!workers[nw]) break;
    }
    settle_open_worker(s);
    if (nw) WaitForMultipleObjects((DWORD)nw, workers, TRUE, INFINITE);
    for (int t = 0; t < nw; t++) CloseHandle(workers[t]);
    /* One flush for each volume whose files wait: a full flush of its last
     * file (NTFS), or the volume whole (FAT, exFAT); where the drive does
     * not do that, a full flush of each file instead. If it fails, none
     * of them counts as written out. */
    for (size_t i = 0; i < s->n; i++) {
        if (!s->wait[i]) continue;
        int wait = s->wait[i];
        uint64_t vol = s->vol[i];
        size_t last = i;
        for (size_t j = i + 1; j < s->n; j++)
            if (s->wait[j] == wait && s->vol[j] == vol) last = j;
        int rc; /* 0 done, 1 each file on its own, -1 failed */
        DWORD e = ERROR_IO_DEVICE;
        if (wait == WAIT_FULL) {
            rc = FlushFileBuffers(s->h[last]) ? 0 : -1;
            if (rc) e = GetLastError();
        } else {
            rc = flush_fat_volume(s->h[last], vol);
        }
        for (size_t j = i; j <= last; j++) {
            if (s->wait[j] != wait || s->vol[j] != vol) continue;
            s->wait[j] = WAIT_NONE;
            s->whole[j] = wait == WAIT_WHOLE && rc == 0;
            if (rc == 0 || (rc == 1 && FlushFileBuffers(s->h[j]))) continue;
            s->err[j] = win_errno(rc == 1 ? GetLastError() : e);
            CloseHandle(s->h[j]);
            s->h[j] = INVALID_HANDLE_VALUE;
        }
    }
}

int bd_fsync_paths(char **paths, size_t n, int *failed)
{
    if (n == 0) return 0;
    settle_open s;
    if (settle_open_init(&s, paths, n, GENERIC_WRITE) == 0) {
        settle_data(&s);
        for (size_t i = 0; i < n; i++) {
            failed[i] = s.err[i];
            if (s.h[i] != INVALID_HANDLE_VALUE && !CloseHandle(s.h[i]) && !failed[i]) failed[i] = win_errno(GetLastError());
        }
        settle_open_free(&s);
    } else {
        /* No memory to keep the files open: a full flush of each. */
        for (size_t i = 0; i < n; i++) {
            HANDLE h = open_for_flush(paths[i]);
            BOOL ok = h != INVALID_HANDLE_VALUE && FlushFileBuffers(h);
            DWORD e = ok ? 0 : GetLastError();
            if (h != INVALID_HANDLE_VALUE && !CloseHandle(h) && ok) {
                ok = FALSE;
                e = GetLastError();
            }
            failed[i] = ok ? 0 : win_errno(e);
        }
    }
    int bad = 0;
    for (size_t i = 0; i < n; i++) bad += failed[i] != 0;
    return bad;
}

enum { NAMED_OPEN = 1, NAMED_THROUGH = 2 }; /* how a file of bd_settle_files was renamed, waiting for the flush after */

int bd_settle_files(char **from, char **to, size_t n, int *result, int *err)
{
    for (size_t i = 0; i < n; i++) {
        result[i] = -1;
        if (err) err[i] = ENOMEM;
    }
    if (n == 0) return 0;
    settle_open s;
    if (settle_open_init(&s, from, n, GENERIC_WRITE | DELETE) != 0) {
        /* No memory to keep the files open: one at a time, as before. */
        int bad = 0;
        for (size_t i = 0; i < n; i++) {
            int failed = 0, e = 0;
            bd_fsync_paths(&from[i], 1, &failed);
            result[i] = failed ? -1 : rename_written_through(from[i], to[i], &e);
            if (result[i] == 0 && name_lasts(to[i]) != 0) result[i] = -2;
            if (err) err[i] = failed ? failed : e;
            bad += result[i] != 0;
        }
        return bad;
    }
    /* 1. The data of each, then each volume's flush (settle_data). The
     * files stay open for their renames. */
    settle_data(&s);
    /* 2. The names. On NTFS on a disk of this PC (VOL_LOGGED), and on a FAT
     * or exFAT volume just flushed whole, they are renamed through their
     * open handles without waiting on the disk (written through, each took
     * 4 to 8 ms on FAT32 and exFAT); a file renamed so stays open
     * (NAMED_OPEN). Everywhere else, or where that fails, written through
     * (NAMED_THROUGH, except on a share). */
    for (size_t i = 0; i < n; i++) {
        if (s.h[i] == INVALID_HANDLE_VALUE) {
            if (err) err[i] = s.err[i];
            /* A file at its name meanwhile: left alone (critique 0.25.0, 57). */
            bd_stat_t there;
            if (bd_stat(to[i], &there) == 0) result[i] = 1;
            continue;
        }
        DWORD re = 0;
        int rc = s.vol[i] && (s.kind[i] == VOL_LOGGED || s.whole[i]) ? rename_open_file(s.h[i], to[i], &re) : -1;
        if (rc == 0) {
            result[i] = 0;
            if (err) err[i] = 0;
            s.wait[i] = NAMED_OPEN;
            continue;
        }
        CloseHandle(s.h[i]);
        s.h[i] = INVALID_HANDLE_VALUE;
        int e = 0;
        result[i] = rc == 1 ? 1 : rename_written_through(from[i], to[i], &e);
        if (err) err[i] = e;
        if (result[i] == 0 && s.kind[i] != VOL_SHARE) s.wait[i] = NAMED_THROUGH;
    }
    /* 3. The new names last: one flush for each volume, after its last
     * rename. On NTFS a full flush of a file renamed there writes its log
     * out to the last rename and has the disk write out its cache. On FAT
     * and exFAT the volume flushed whole writes out every folder; a drive
     * that did it for the data and does not now confirms none. Elsewhere,
     * where they were written through, a flush has the disk write out its cache
     * too, and the folders made new last (names_last: on FAT and exFAT
     * the volume flushed whole does both). If it fails, the names it was
     * to keep are not confirmed. A file whose volume is not known is
     * flushed on its own. */
    for (size_t i = 0; i < n; i++) {
        if (!s.wait[i]) continue;
        uint64_t vol = s.vol[i];
        size_t last = i, open = n;
        for (size_t j = i; j < n && (vol || j == i); j++) {
            if (!s.wait[j] || s.vol[j] != vol) continue;
            last = j;
            if (s.wait[j] == NAMED_OPEN) open = j;
        }
        int ok;
        if (open < n) {
            ok = s.kind[open] == VOL_FAT ? flush_fat_volume(s.h[open], vol) == 0 : FlushFileBuffers(s.h[open]) != 0;
        } else {
            HANDLE h = open_for_flush(to[last]);
            ok = h != INVALID_HANDLE_VALUE && names_last(h, 1, vol, s.kind[i]) == 0;
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        }
        for (size_t j = i; j <= last; j++) {
            if (!s.wait[j] || s.vol[j] != vol) continue;
            s.wait[j] = 0;
            if (s.h[j] != INVALID_HANDLE_VALUE) CloseHandle(s.h[j]);
            s.h[j] = INVALID_HANDLE_VALUE;
            if (!ok) result[j] = -2;
        }
    }
    int bad = 0;
    for (size_t i = 0; i < n; i++) bad += result[i] != 0;
    settle_open_free(&s);
    return bad;
}

/* ---- Many small files, with few calls each ------------------------------ */

int bd_read_small(const char *path, int fresh, int64_t want, void *buf, size_t cap, bd_stat_t *st, size_t *got)
{
    memset(st, 0, sizeof(*st));
    *got = 0;
    t_in_use = 0;
    /* Asked before it is opened: opening a cloud file can bring it here. */
    int there = bd_stat_ex(path, st);
    if (there) return there;
    if (!st->is_file || st->online_only || (uint64_t)st->size >= cap || (want >= 0 && st->size != want)) return 2;
    wchar_t *w = to_wide(path);
    if (!w) return -3;
    /* Without buffering what is read comes from the drive, and what the
     * system kept of the file is dropped with that open (bd_drop_cached):
     * whole sectors, into memory aligned to them. */
    size_t whole = ((size_t)st->size + BD_FRESH_ALIGN) / BD_FRESH_ALIGN * BD_FRESH_ALIGN;
    int raw = fresh && ((uintptr_t)buf % BD_FRESH_ALIGN) == 0 && whole <= cap;
    int rc = -3;
    held_wait wait = {0, 0, 0};
    for (;;) {
        if (fresh && !raw) bd_drop_cached(path);
        HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                               raw ? FILE_FLAG_NO_BUFFERING : FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        DWORD e = GetLastError(), k = 0;
        if (h == INVALID_HANDLE_VALUE) {
            t_in_use = e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION;
            /* One of BRODALF's own (fresh) is waited for, as bd_fopen_own does. */
            if (fresh && t_in_use && held_again(&wait)) continue;
            break;
        }
        held_over(&wait);
        t_in_use = 0;
        size_t n = 0;
        rc = 0;
        for (;;) {
            size_t ask = raw ? whole - n : cap - n;
            if (ask > (1u << 30)) ask = 1u << 30;
            if (!ask) {
                rc = 2; /* it grew */
                break;
            }
            if (!ReadFile(h, (char *)buf + n, (DWORD)ask, &k, NULL)) {
                e = GetLastError();
                if (e == ERROR_HANDLE_EOF) break;
                rc = -3;
                break;
            }
            n += k;
            if (!k || (raw && k % BD_FRESH_ALIGN) || (!raw && n == (size_t)st->size)) break;
        }
        CloseHandle(h);
        if (rc == -3 && raw && e == ERROR_INVALID_PARAMETER) {
            raw = 0; /* bigger sectors than that: through the system, dropped before */
            continue;
        }
        if (rc == -3) t_in_use = e == ERROR_LOCK_VIOLATION;
        if (!rc) *got = n;
        break;
    }
    free(w);
    return rc;
}

static int set_compressed(HANDLE h, int on)
{
    USHORT format = on ? COMPRESSION_FORMAT_DEFAULT : COMPRESSION_FORMAT_NONE;
    DWORD got = 0;
    return DeviceIoControl(h, FSCTL_SET_COMPRESSION, &format, sizeof(format), NULL, 0, &got, NULL) ? 0 : -1;
}

int bd_write_new(const char *path, const void *data, size_t n, int64_t mtime_ns, int64_t btime_ns, int keep, bd_new_file *f)
{
    f->h = -1;
    f->volume = 0;
    memset(&f->st, 0, sizeof(f->st));
    wchar_t *w = to_wide(path);
    if (!w) return ENOMEM;
    HANDLE h;
    DWORD e = 0;
    held_wait wait = {0, 0, 0};
    for (;;) {
        h = CreateFileW(w, GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES | (keep & BD_NEW_WHOLE ? FILE_READ_DATA : 0), FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        e = GetLastError();
        /* Only a name about to be free (name_going) is waited for. */
        if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS || !held_now(e, w) || !held_again(&wait)) break;
    }
    if (h == INVALID_HANDLE_VALUE) {
        free(w);
        return win_errno(e);
    }
    held_over(&wait);
    e = 0;
    if (keep & BD_NEW_WHOLE) set_compressed(h, 0);
    for (size_t at = 0; at < n && !e;) {
        DWORD take = n - at > (1u << 30) ? 1u << 30 : (DWORD)(n - at), k = 0;
        if (!WriteFile(h, (const char *)data + at, take, &k, NULL)) e = GetLastError();
        else if (!k) e = ERROR_DISK_FULL;
        at += k;
    }
    if (!e && (keep & BD_NEW_PACK)) set_compressed(h, 1); /* or not: it is written */
    if (!e && mtime_ns != BD_NO_TIME) {
        /* A file that cannot take them is still a copy. */
        FILETIME mt, bt;
        int have_b = btime_ns > 0 && ns_to_filetime(btime_ns, &bt) == 0;
        if (ns_to_filetime(mtime_ns, &mt) == 0) SetFileTime(h, have_b ? &bt : NULL, NULL, &mt);
    }
    BY_HANDLE_FILE_INFORMATION fi;
    if (!e && GetFileInformationByHandle(h, &fi)) {
        fill_from_attrs(fi.dwFileAttributes, 0, 0, fi.nFileSizeHigh, fi.nFileSizeLow, fi.ftLastWriteTime, fi.ftCreationTime, &f->st);
        f->volume = fi.dwVolumeSerialNumber;
    }
    if (!e && (keep & BD_NEW_KEEP)) f->h = (intptr_t)h;
    else if (!CloseHandle(h) && !e) e = GetLastError();
    if (e) DeleteFileW(w);
    free(w);
    return e ? win_errno(e) : 0;
}

void bd_new_file_close(bd_new_file *f)
{
    if (f->h > 0) CloseHandle((HANDLE)f->h);
    f->h = -1;
}

struct bd_settler {
    uint64_t vol; /* volume_of_ex */
    int kind;
};

bd_settler *bd_settler_open(const char *folder)
{
    wchar_t *w = to_wide(folder);
    HANDLE h = w ? CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                 : INVALID_HANDLE_VALUE;
    free(w);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    bd_settler *s = calloc(1, sizeof(*s));
    if (s) s->vol = volume_of_ex(h, &s->kind);
    CloseHandle(h); /* one kept open would keep the drive from being ejected */
    return s;
}

int bd_settler_exact(const bd_settler *s)
{
    return s != NULL;
}

void bd_settler_close(bd_settler *s)
{
    free(s);
}

/* The light flushes of a group, shared by a few threads: each waits on the
 * disk, which takes several at once. */
typedef struct {
    bd_settle_item *v;
    size_t n;
    unsigned char *how; /* the item's flush: FL_... */
    flush_ex_fn flush_ex;
    volatile LONG next;
    int low;
} light_run;
enum { FL_ORDINARY, FL_WAITS, FL_LIT, FL_FAILED };
enum { AHEAD_FROM = 32 }; /* files a flush of the volume whole pays for */

static DWORD WINAPI light_worker(LPVOID arg)
{
    light_run *r = arg;
    for (;;) {
        /* A few at a time: many find nothing to write out. */
        LONG at = InterlockedExchangeAdd(&r->next, 4);
        if (at < 0 || (size_t)at >= r->n) break;
        for (size_t i = (size_t)at; i < (size_t)at + 4 && i < r->n; i++) {
            if (r->how[i] != FL_WAITS) continue;
            HANDLE h = (HANDLE)r->v[i].file->h;
            DWORD e = 0;
            int lit = light_flush(h, r->flush_ex, &e);
            if (lit == 0 && !FlushFileBuffers(h)) {
                e = GetLastError();
                lit = -1;
            }
            r->how[i] = lit < 0 ? FL_FAILED : FL_LIT;
            if (lit < 0) r->v[i].err = win_errno(e);
        }
    }
    return 0;
}

static DWORD WINAPI light_thread(LPVOID arg)
{
    if (((light_run *)arg)->low) bd_thread_low_priority();
    return light_worker(arg);
}

/* The files of v whose handle is not kept, or whose volume is not the
 * settler's or not of a kind settled through handles: bd_settle_files. */
static void settle_ordinary(bd_settle_item *v, size_t n, const unsigned char *how)
{
    char **from = calloc(n, sizeof(*from)), **to = calloc(n, sizeof(*to));
    int *res = calloc(n, sizeof(*res)), *err = calloc(n, sizeof(*err));
    size_t k = 0;
    int mem = from && to && res && err;
    for (size_t i = 0; i < n; i++) {
        if (how && how[i] != FL_ORDINARY) continue;
        if (v[i].file) bd_new_file_close(v[i].file);
        if (!mem) {
            v[i].result = -1;
            v[i].err = ENOMEM;
            continue;
        }
        from[k] = v[i].from;
        to[k++] = v[i].to;
    }
    if (mem && k) {
        bd_settle_files(from, to, k, res, err);
        for (size_t i = 0, j = 0; i < n; i++) {
            if (how && how[i] != FL_ORDINARY) continue;
            v[i].result = res[j];
            v[i].err = err[j++];
        }
    }
    free(from);
    free(to);
    free(res);
    free(err);
}

/* Everything written to the volume h is on, written out through its top
 * folder: many small files in a few big writes, where each file flushed on
 * its own costs the disk two. NTFS does that but nowhere promises it, so it
 * only goes before the flush of each file, which then finds little left.
 * 0, or why a write failed; a volume that does not take it is no failure. */
static DWORD volume_ahead(HANDLE h)
{
    wchar_t *top = top_folder_of(h);
    if (!top) return 0;
    /* This right alone: the PC's own disk gives everyone it, not the one to add files. */
    HANDLE t = CreateFileW(top, FILE_ADD_SUBDIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(top);
    if (t == INVALID_HANDLE_VALUE) return 0;
    DWORD e = FlushFileBuffers(t) ? 0 : GetLastError();
    CloseHandle(t);
    return e == ERROR_INVALID_FUNCTION || e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_PARAMETER ||
                   e == ERROR_ACCESS_DENIED
               ? 0
               : e;
}

void bd_settle_new(bd_settler *s, bd_settle_item *v, size_t n, int low)
{
    if (!n) return;
    for (size_t i = 0; i < n; i++) {
        v[i].result = -1;
        v[i].err = 0;
        v[i].known = 0;
    }
    int fat = s && s->kind == VOL_FAT;
    unsigned char *how = calloc(n, 1);
    size_t k = 0;
    if (how && s && s->vol && (fat || s->kind == VOL_LOGGED))
        for (size_t i = 0; i < n; i++) {
            const bd_new_file *f = v[i].file;
            if (!f || f->h <= 0 || !f->volume || f->volume != (uint32_t)s->vol) continue;
            how[i] = FL_WAITS;
            k++;
        }
    /* The rest first: with other files of the group flushed or not, a name
     * is given only to a file whose own data is on the disk. */
    if (k < n) settle_ordinary(v, n, how);
    if (!k) {
        free(how);
        return;
    }
    /* 1. The data, as settle_data: on NTFS each file's written out, then one
     * full flush, which has the disk write out its cache; on FAT and exFAT
     * the volume flushed whole. */
    size_t last = n;
    DWORD e = 0;
    if (!fat) {
        if (k >= AHEAD_FROM) {
            size_t i = 0;
            while (how[i] != FL_WAITS) i++;
            e = volume_ahead((HANDLE)v[i].file->h);
        }
        light_run r = {v, n, how, get_flush_ex(), 0, low};
        HANDLE t[SETTLE_THREADS];
        int nt = 0;
        for (size_t want = k / 16; nt < SETTLE_THREADS - 1 && (size_t)nt < want; nt++)
            if (!(t[nt] = CreateThread(NULL, 0, light_thread, &r, 0, NULL))) break;
        light_worker(&r);
        if (nt) WaitForMultipleObjects((DWORD)nt, t, TRUE, INFINITE);
        for (int i = 0; i < nt; i++) CloseHandle(t[i]);
        for (size_t i = 0; i < n; i++)
            if (how[i] == FL_LIT) last = i;
        if (last < n && !FlushFileBuffers((HANDLE)v[last].file->h) && !e) e = GetLastError();
    } else {
        for (size_t i = 0; i < n; i++)
            if (how[i] == FL_WAITS) last = i;
        int rc = flush_fat_volume((HANDLE)v[last].file->h, s->vol);
        for (size_t i = 0; i < n; i++) {
            if (how[i] != FL_WAITS) continue;
            how[i] = FL_LIT;
            /* Where the drive does not do that, each on its own. */
            if (rc < 0 || (rc == 1 && !FlushFileBuffers((HANDLE)v[i].file->h))) {
                v[i].err = rc < 0 ? EIO : win_errno(GetLastError());
                how[i] = FL_FAILED;
            }
        }
        if (rc) fat = 2; /* names written through instead */
    }
    if (e)
        for (size_t i = 0; i < n; i++)
            if (how[i] == FL_LIT) {
                how[i] = FL_FAILED;
                v[i].err = win_errno(e);
            }
    /* 2. The names, through the open handles, on this thread: NTFS takes
     * them one after the other whoever asks. */
    size_t named = n;
    int through = 0;
    for (size_t i = 0; i < n; i++) {
        if (how[i] == FL_LIT) {
            DWORD re = 0;
            int rc = fat == 2 ? -1 : rename_open_file((HANDLE)v[i].file->h, v[i].to, &re), why = 0;
            if (rc == 0) {
                named = i;
            } else {
                bd_new_file_close(v[i].file);
                if (rc != 1) rc = rename_written_through(v[i].from, v[i].to, &why);
                if (rc == 0) through = 1;
            }
            v[i].result = rc;
            v[i].err = why;
        } else if (how[i] == FL_FAILED) {
            /* A file at its name meanwhile: left alone (critique 0.25.0, 57). */
            bd_stat_t there;
            if (bd_stat(v[i].to, &there) == 0) v[i].result = 1;
        }
    }
    /* 3. The names last: one flush after the last of them. */
    int ok = 1;
    if (named < n) {
        HANDLE h = (HANDLE)v[named].file->h;
        ok = fat ? flush_fat_volume(h, s->vol) == 0 : FlushFileBuffers(h) != 0;
    }
    if (through && (named == n || !ok || fat)) {
        size_t i = n;
        while (i > 0 && !(how[i - 1] == FL_LIT && v[i - 1].result == 0 && v[i - 1].file->h <= 0)) i--;
        HANDLE h = i ? open_for_flush(v[i - 1].to) : INVALID_HANDLE_VALUE;
        ok = ok && h != INVALID_HANDLE_VALUE && names_last(h, 1, s->vol, s->kind) == 0;
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    for (size_t i = 0; i < n; i++) {
        if (how[i] == FL_ORDINARY) continue;
        FILE_BASIC_INFO bi;
        v[i].ctime_ns = 0;
        if (v[i].result == 0 && !fat && v[i].file->h > 0 &&
            GetFileInformationByHandleEx((HANDLE)v[i].file->h, FileBasicInfo, &bi, sizeof(bi)) && bi.ChangeTime.QuadPart > 0)
            v[i].ctime_ns = ns_of_100(bi.ChangeTime.QuadPart);
        bd_new_file_close(v[i].file);
        if (v[i].result != 0) continue;
        if (!ok) v[i].result = -2;
        else if (!fat && v[i].file->st.is_file) {
            /* NTFS keeps what the handle told (FAT and exFAT round times). */
            v[i].known = 1;
            v[i].size = v[i].file->st.size;
            v[i].mtime_ns = v[i].file->st.mtime_ns;
        }
    }
    free(how);
}

int bd_list_names(const char *folder, int (*fn)(void *ctx, const char *name), void *ctx)
{
    char *pat = malloc(strlen(folder) + 3);
    if (!pat) return -1;
    strcpy(pat, folder);
    strcat(pat, "/*");
    wchar_t *w = to_wide(pat);
    free(pat);
    if (!w) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    DWORD e = GetLastError();
    free(w);
    if (h == INVALID_HANDLE_VALUE) {
        if (e == ERROR_FILE_NOT_FOUND) return 0; /* the top of a drive with nothing in it */
        return e == ERROR_PATH_NOT_FOUND ? 1 : -1;
    }
    int rc = 0;
    for (;;) {
        if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
            char *name = to_utf8(fd.cFileName);
            int stop = !name || fn(ctx, name);
            if (!name) rc = -1;
            free(name);
            if (stop) break;
        }
        if (!FindNextFileW(h, &fd)) {
            if (GetLastError() != ERROR_NO_MORE_FILES) rc = -1;
            break;
        }
    }
    FindClose(h);
    return rc;
}

int bd_list_kinds(const char *folder, int (*fn)(void *ctx, const char *name, int is_dir), void *ctx)
{
    char *pat = malloc(strlen(folder) + 3);
    if (!pat) return -1;
    strcpy(pat, folder);
    strcat(pat, "/*");
    wchar_t *w = to_wide(pat);
    free(pat);
    if (!w) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    DWORD e = GetLastError();
    free(w);
    if (h == INVALID_HANDLE_VALUE) {
        if (e == ERROR_FILE_NOT_FOUND) return 0; /* the top of a drive with nothing in it */
        return e == ERROR_PATH_NOT_FOUND ? 1 : -1;
    }
    int rc = 0;
    for (;;) {
        if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
            char *name = to_utf8(fd.cFileName);
            int is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                         !((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(fd.dwReserved0));
            int stop = !name || fn(ctx, name, is_dir);
            if (!name) rc = -1;
            free(name);
            if (stop) break;
        }
        if (!FindNextFileW(h, &fd)) {
            if (GetLastError() != ERROR_NO_MORE_FILES) rc = -1;
            break;
        }
    }
    FindClose(h);
    return rc;
}

/* MoveFileEx is called with MOVEFILE_WRITE_THROUGH, and bd_rename_* and
 * bd_settle_files flush after it: a new name in a folder lasts already.
 * What may wait is a folder made new on a volume that keeps no log, and
 * the folders above it. */
int bd_fsync_dir(const char *path)
{
    if (!folders_waiting()) return 0;
    wchar_t *w = to_wide(path);
    HANDLE h = w ? CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                 : INVALID_HANDLE_VALUE;
    free(w);
    int rc;
    if (h != INVALID_HANDLE_VALUE) {
        int kind;
        uint64_t vol = volume_of_ex(h, &kind);
        rc = names_last(h, 0, vol, kind);
        CloseHandle(h);
    } else {
        rc = settle_new_folders(0) >= 0 ? 0 : -1; /* the volume not known: every volume */
    }
    if (rc == 0) return 0;
    errno = EIO;
    return -1;
}

/* Folders an earlier run made and never wrote out are not in nf_list:
 * only the volume flushed whole now makes them last. */
int bd_fsync_volume(const char *path)
{
    wchar_t *w = to_wide(path);
    HANDLE h = w ? CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                 : INVALID_HANDLE_VALUE;
    DWORD e = w ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY;
    free(w);
    if (h == INVALID_HANDLE_VALUE) {
        errno = win_errno(e);
        return -1;
    }
    int kind, rc = 0;
    uint64_t vol = volume_of_ex(h, &kind);
    if (kind == VOL_FAT) {
        rc = flush_fat_volume(h, vol);
    } else if (kind == VOL_OTHER) {
        wchar_t *top = top_folder_of(h);
        rc = top ? flush_volume_top(top) : 1;
        free(top);
    }
    CloseHandle(h);
    if (rc < 0) errno = EIO;
    return rc;
}

int bd_sync_volume(const char *path)
{
    /* NTFS writes out its log, names in it, with the full flush of any file. */
    return bd_fsync_volume(path) < 0 ? -1 : 0;
}

int bd_create_exclusive(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD err = GetLastError();
    free(w);
    if (h == INVALID_HANDLE_VALUE) return (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) ? 1 : -1;
    CloseHandle(h);
    return 0;
}

typedef struct {
    char **items;
    size_t len, cap;
} str_stack;

static int stack_push(str_stack *s, const char *v)
{
    if (s->len == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 64;
        char **n = realloc(s->items, cap * sizeof(char *));
        if (!n) return -1;
        s->items = n;
        s->cap = cap;
    }
    s->items[s->len] = strdup(v);
    if (!s->items[s->len]) return -1;
    s->len++;
    return 0;
}

/* One entry of a folder, as bd_walk reads it. */
typedef struct {
    const wchar_t *name; /* name_len units, not ended by a 0 */
    size_t name_len;
    DWORD attrs, reparse_tag, size_hi, size_lo;
    FILETIME mtime, btime;
    int64_t ctime_ns; /* 0: not known */
} dir_entry;

/* ---- A file's own size and times --------------------------------------------
 *
 * A folder keeps a size and times of each file in it, and a listing gives
 * those. NTFS, ReFS, FAT and exFAT bring them up to date when a program
 * closes the file, or flushes it: a log, a virtual disk or a mail store that
 * stays open all day looks in the listing as it was when it was opened. And
 * for a file with several names (hard links), NTFS and ReFS keep up only
 * the name it was written through. So each file of a listing is asked for
 * its own.
 *
 * NtQueryInformationByName with FileStatInformation (Windows 10 1709) does
 * that on NTFS and ReFS with no handle: 5 microseconds a file, 0.25 seconds
 * for 50,000. NtQueryFullAttributesFile, which GetFileAttributesEx calls,
 * does it on every file system: 7 to 10 microseconds. Neither reads
 * anything of the file, breaks another program's lock or downloads a cloud
 * file. A share is asked over the network, a few files at a time. */
typedef struct {
    USHORT length, capacity; /* bytes */
    const wchar_t *text;
} nt_name; /* UNICODE_STRING */
typedef struct {
    ULONG length;
    HANDLE folder;
    const nt_name *name;
    ULONG flags;
    void *security, *quality;
} nt_object; /* OBJECT_ATTRIBUTES */
typedef struct {
    LARGE_INTEGER file_id, created, accessed, written, changed, allocated, size;
    ULONG attrs, reparse_tag, links;
    ACCESS_MASK access;
} nt_stat; /* FILE_STAT_INFORMATION */
#define NT_FILE_STAT_INFORMATION 68
typedef struct {
    LARGE_INTEGER created, accessed, written, changed, allocated, size;
    ULONG attrs;
} nt_attrs; /* FILE_NETWORK_OPEN_INFORMATION */
typedef LONG (WINAPI *by_name_fn)(const nt_object *, bd_io_status *, void *, ULONG, int);
typedef LONG (WINAPI *full_attrs_fn)(const nt_object *, nt_attrs *);

static struct {
    by_name_fn by_name;
    full_attrs_fn full_attrs;
    volatile LONG looked;
} nt_calls;

static void nt_calls_get(void)
{
    if (nt_calls.looked) return;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    nt_calls.by_name = nt ? (by_name_fn)(void (*)(void))GetProcAddress(nt, "NtQueryInformationByName") : NULL;
    nt_calls.full_attrs = nt ? (full_attrs_fn)(void (*)(void))GetProcAddress(nt, "NtQueryFullAttributesFile") : NULL;
    InterlockedExchange(&nt_calls.looked, 1);
}

/* What a folder's listing is worth, by the volume it is on. */
typedef enum {
    LISTING_TRUE,  /* as good as the files say, or not known: taken at its word */
    LISTING_NTFS,  /* NTFS, ReFS: lags; the files are asked by name */
    LISTING_FAT,   /* FAT, exFAT: lags; no change times */
    LISTING_SHARE, /* a Windows PC's share of such a volume: lags */
} listing_kind;

/* A file system not known (one a program makes up, over a network) is taken
 * at its word: asking may take it long. So is a NAS's share, which calls
 * itself NTFS too: its listings are made from the files. What tells it from
 * a Windows PC's is that it does not claim hard links. */
static listing_kind listing_of(HANDLE dir)
{
    wchar_t fs[MAX_PATH + 1];
    DWORD flags = 0;
    if (!GetVolumeInformationByHandleW(dir, NULL, 0, NULL, NULL, &flags, fs, MAX_PATH + 1)) return LISTING_TRUE;
    FILE_REMOTE_PROTOCOL_INFO ri;
    int remote = GetFileInformationByHandleEx(dir, FileRemoteProtocolInfo, &ri, sizeof(ri)) != 0;
    if (_wcsicmp(fs, L"NTFS") == 0 || _wcsicmp(fs, L"ReFS") == 0 || _wcsicmp(fs, L"CSVFS") == 0)
        return !remote ? LISTING_NTFS : (flags & FILE_SUPPORTS_HARD_LINKS) ? LISTING_SHARE : LISTING_TRUE;
    if (!remote && (_wcsicmp(fs, L"FAT") == 0 || _wcsicmp(fs, L"FAT32") == 0 || _wcsicmp(fs, L"exFAT") == 0)) return LISTING_FAT;
    return LISTING_TRUE;
}

/* Entries of a listing whose files are asked, several at a time by a few
 * threads (own_run): the disk may have to read each file's record, and a
 * share is asked over the network. */
#define DIR_BATCH (64 * 1024)
enum { OWN_THREADS = 3, OWN_THREADS_SHARE = 7, OWN_TAKE = 8, OWN_ALONE = 32, OWN_MAX = DIR_BATCH / sizeof(FILE_FULL_DIR_INFO) + 1 };
typedef struct {
    HANDLE dir;
    listing_kind kind;
    FILE_FULL_DIR_INFO *e[OWN_MAX];
    LONG n;
    volatile LONG next;
    /* The threads, started with the first big folder. */
    bd_mutex *m;
    bd_cond *work, *idle;
    bd_thread *t[OWN_THREADS_SHARE];
    int threads, tried, busy, round, stop;
} own_run;

/* Fill in e, an entry of the folder dir, from the file itself. One that
 * cannot be asked (gone since, or its access denied) keeps what the folder
 * says of it. */
static void own_ask(own_run *r, FILE_FULL_DIR_INFO *e)
{
    nt_name name = {(USHORT)e->FileNameLength, (USHORT)e->FileNameLength, e->FileName};
    nt_object o = {sizeof(o), r->dir, &name, 0, NULL, NULL};
    if (r->kind == LISTING_NTFS && nt_calls.by_name && !(e->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        bd_io_status io;
        nt_stat st;
        if (nt_calls.by_name(&o, &io, &st, sizeof(st), NT_FILE_STAT_INFORMATION) >= 0) {
            if (st.attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return; /* another one since */
            e->EndOfFile = st.size;
            e->LastWriteTime = st.written;
            e->CreationTime = st.created;
            e->ChangeTime = st.changed;
            e->FileAttributes = st.attrs;
            return;
        }
    }
    nt_attrs a;
    if (!nt_calls.full_attrs || nt_calls.full_attrs(&o, &a) < 0 || (a.attrs & FILE_ATTRIBUTE_DIRECTORY) ||
        ((a.attrs ^ e->FileAttributes) & FILE_ATTRIBUTE_REPARSE_POINT))
        return;
    e->EndOfFile = a.size;
    e->LastWriteTime = a.written;
    e->CreationTime = a.created;
    if (r->kind != LISTING_FAT) e->ChangeTime = a.changed; /* FAT and exFAT keep none, and make one up here */
    e->FileAttributes = a.attrs;
}

static void own_take(own_run *r)
{
    for (;;) {
        LONG i = InterlockedExchangeAdd(&r->next, OWN_TAKE);
        if (i >= r->n) return;
        for (LONG k = i; k < i + OWN_TAKE && k < r->n; k++) own_ask(r, r->e[k]);
    }
}

static void own_thread(void *arg)
{
    own_run *r = arg;
    int done = 0; /* the rounds this thread took part in */
    bd_mutex_lock(r->m);
    for (;;) {
        while (r->round == done && !r->stop) bd_cond_wait(r->work, r->m);
        if (r->stop) break;
        done = r->round;
        bd_mutex_unlock(r->m);
        own_take(r);
        bd_mutex_lock(r->m);
        if (--r->busy == 0) bd_cond_signal(r->idle);
    }
    bd_mutex_unlock(r->m);
}

static void own_end(own_run *r)
{
    if (r->threads) {
        bd_mutex_lock(r->m);
        r->stop = 1;
        bd_cond_broadcast(r->work);
        bd_mutex_unlock(r->m);
        for (int i = 0; i < r->threads; i++) bd_thread_join(r->t[i]);
    }
    bd_cond_free(r->work);
    bd_cond_free(r->idle);
    bd_mutex_free(r->m);
    free(r);
}

/* The files among the entries in batch, of the folder dir, on a volume of
 * r->kind. */
static void own_batch(own_run *r, HANDLE dir, unsigned char *batch)
{
    r->n = 0;
    for (size_t at = 0;;) {
        FILE_FULL_DIR_INFO *e = (FILE_FULL_DIR_INFO *)(batch + at);
        DWORD a = e->FileAttributes;
        int cloud = (a & (BD_RECALL_ON_DATA_ACCESS | BD_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)) != 0;
        int link = (a & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(e->EaSize);
        if (!(a & FILE_ATTRIBUTE_DIRECTORY) && !cloud && !link && r->n < OWN_MAX) r->e[r->n++] = e;
        if (!e->NextEntryOffset || at + e->NextEntryOffset + sizeof(FILE_FULL_DIR_INFO) > DIR_BATCH) break;
        at += e->NextEntryOffset;
    }
    if (!r->n) return;
    r->dir = dir;
    r->next = 0;
    /* FAT and exFAT do one thing at a time: threads would only make it
     * slower. */
    int help = r->n > OWN_ALONE && r->kind != LISTING_FAT;
    if (help && !r->tried) {
        int want = r->kind == LISTING_SHARE ? OWN_THREADS_SHARE : OWN_THREADS;
        r->tried = 1;
        r->m = bd_mutex_new();
        r->work = bd_cond_new();
        r->idle = bd_cond_new();
        while (r->m && r->work && r->idle && r->threads < want && (r->t[r->threads] = bd_thread_start(own_thread, r)) != NULL)
            r->threads++;
    }
    help = help && r->threads;
    if (help) {
        bd_mutex_lock(r->m);
        r->busy = r->threads;
        r->round++;
        bd_cond_broadcast(r->work);
        bd_mutex_unlock(r->m);
    }
    own_take(r);
    if (help) {
        bd_mutex_lock(r->m);
        while (r->busy) bd_cond_wait(r->idle, r->m);
        bd_mutex_unlock(r->m);
    }
}

/* Reading one folder. GetFileInformationByHandleEx with FileFullDirectoryInfo
 * gives what FindFirstFileEx gives (it is what FindFirstFileEx with
 * FindExInfoBasic asks the file system for: the attributes, the reparse
 * tag of a reparse point, the size and the times, many entries a call, no
 * file opened) and each entry's ChangeTime too, which a program cannot set
 * back; then each file is asked for its own (own_batch). Where the file
 * system does not answer it (some network and other file systems), the
 * folder is read with FindFirstFileEx, without change times. */
#define DIR_USED_UP ((size_t)-1)
typedef struct {
    HANDLE dir;  /* the folder opened for listing, or INVALID_HANDLE_VALUE */
    HANDLE find; /* FindFirstFileEx's handle, or INVALID_HANDLE_VALUE */
    WIN32_FIND_DATAW fd;
    int find_first; /* fd holds the first entry, not handed out yet */
    int ended;
    own_run *own; /* its files are asked for their own size and times; NULL: not needed here */
    unsigned char *batch;
    size_t at; /* the next entry in batch, or DIR_USED_UP */
} dir_reader;

static void dir_close(dir_reader *r)
{
    if (r->dir != INVALID_HANDLE_VALUE) CloseHandle(r->dir);
    if (r->find != INVALID_HANDLE_VALUE) FindClose(r->find);
    free(r->batch);
    r->dir = r->find = INVALID_HANDLE_VALUE;
    r->batch = NULL;
}

/* 0, or the Windows error that kept the folder from being opened. folder is
 * the folder, pattern the same with "\*" added. */
static DWORD dir_open(dir_reader *r, own_run *own, const char *folder, const char *pattern)
{
    memset(r, 0, sizeof(*r));
    r->dir = r->find = INVALID_HANDLE_VALUE;
    r->at = DIR_USED_UP;
    r->batch = malloc(DIR_BATCH);
    wchar_t *w = r->batch ? to_wide(folder) : NULL;
    if (w)
        r->dir = CreateFileW(w, FILE_LIST_DIRECTORY | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (r->dir != INVALID_HANDLE_VALUE) {
        if (GetFileInformationByHandleEx(r->dir, FileFullDirectoryInfo, r->batch, DIR_BATCH)) {
            own->kind = listing_of(r->dir);
            r->own = own->kind != LISTING_TRUE ? own : NULL;
            if (r->own) own_batch(r->own, r->dir, r->batch);
            r->at = 0;
            return 0;
        }
        DWORD e = GetLastError();
        if (e == ERROR_NO_MORE_FILES || e == ERROR_FILE_NOT_FOUND) { /* nothing in it, not even "." */
            r->ended = 1;
            return 0;
        }
        CloseHandle(r->dir);
        r->dir = INVALID_HANDLE_VALUE;
    }
    wchar_t *wpat = to_wide(pattern);
    r->find = wpat ? FindFirstFileExW(wpat, FindExInfoBasic, &r->fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH)
                   : INVALID_HANDLE_VALUE;
    DWORD err = wpat ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY;
    free(wpat);
    if (r->find == INVALID_HANDLE_VALUE) {
        dir_close(r);
        return err ? err : ERROR_PATH_NOT_FOUND;
    }
    r->find_first = 1;
    return 0;
}

/* The next entry: 1 with *e filled, 0 at the end of the folder, -1 when it
 * could not be read on (*err gets why). */
static int dir_next(dir_reader *r, dir_entry *e, DWORD *err)
{
    memset(e, 0, sizeof(*e));
    if (r->find != INVALID_HANDLE_VALUE) {
        if (r->find_first) r->find_first = 0;
        else if (!FindNextFileW(r->find, &r->fd)) {
            DWORD x = GetLastError();
            if (x == ERROR_NO_MORE_FILES) return 0;
            *err = x;
            return -1;
        }
        e->name = r->fd.cFileName;
        e->name_len = wcslen(r->fd.cFileName);
        e->attrs = r->fd.dwFileAttributes;
        e->reparse_tag = r->fd.dwReserved0;
        e->size_hi = r->fd.nFileSizeHigh;
        e->size_lo = r->fd.nFileSizeLow;
        e->mtime = r->fd.ftLastWriteTime;
        e->btime = r->fd.ftCreationTime;
        return 1;
    }
    if (r->dir == INVALID_HANDLE_VALUE || r->ended) return 0;
    if (r->at == DIR_USED_UP) {
        if (!GetFileInformationByHandleEx(r->dir, FileFullDirectoryInfo, r->batch, DIR_BATCH)) {
            DWORD x = GetLastError();
            if (x == ERROR_NO_MORE_FILES) {
                r->ended = 1;
                return 0;
            }
            *err = x;
            return -1;
        }
        if (r->own) own_batch(r->own, r->dir, r->batch);
        r->at = 0;
    }
    const FILE_FULL_DIR_INFO *fi = (const FILE_FULL_DIR_INFO *)(r->batch + r->at);
    size_t next = fi->NextEntryOffset;
    r->at = next && r->at + next + sizeof(FILE_FULL_DIR_INFO) <= DIR_BATCH ? r->at + next : DIR_USED_UP;
    e->name = fi->FileName;
    e->name_len = fi->FileNameLength / sizeof(WCHAR);
    e->attrs = fi->FileAttributes;
    /* For a reparse point the EaSize field holds its reparse tag
     * ([MS-FSCC] 2.4.17), where FindFirstFile puts dwReserved0. */
    e->reparse_tag = (fi->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? fi->EaSize : 0;
    e->size_hi = (DWORD)fi->EndOfFile.HighPart;
    e->size_lo = fi->EndOfFile.LowPart;
    e->mtime.dwLowDateTime = fi->LastWriteTime.LowPart;
    e->mtime.dwHighDateTime = (DWORD)fi->LastWriteTime.HighPart;
    e->btime.dwLowDateTime = fi->CreationTime.LowPart;
    e->btime.dwHighDateTime = (DWORD)fi->CreationTime.HighPart;
    if (fi->ChangeTime.QuadPart > 0) {
        FILETIME ct;
        ct.dwLowDateTime = fi->ChangeTime.LowPart;
        ct.dwHighDateTime = (DWORD)fi->ChangeTime.HighPart;
        e->ctime_ns = filetime_to_ns(ct);
    }
    return 1;
}

/* The volumes a walk is in: the one that holds its top folder (at ""), and
 * each it entered through a folder a volume is mounted in (at). */
typedef struct {
    struct { char *at; wchar_t volume[VOLUME_NAME_LEN + 1]; } *v;
    size_t n;
} walk_volumes;

static int volumes_add(walk_volumes *l, const char *at, const wchar_t *volume)
{
    void *more = realloc(l->v, (l->n + 1) * sizeof(*l->v));
    char *copy = more ? strdup(at) : NULL;
    if (more) l->v = more;
    if (!copy) return -1;
    l->v[l->n].at = copy;
    memcpy(l->v[l->n].volume, volume, sizeof(l->v[l->n].volume));
    l->n++;
    return 0;
}

/* 1 if the walk is in that volume where it stands (at rel): the volume is
 * mounted somewhere inside itself, and going in would never end. */
static int volumes_in(const walk_volumes *l, const char *rel, const wchar_t *volume)
{
    for (size_t i = 0; i < l->n; i++) {
        size_t n = strlen(l->v[i].at);
        if (n && !(strncmp(rel, l->v[i].at, n) == 0 && rel[n] == '/')) continue;
        if (_wcsicmp(l->v[i].volume, volume) == 0) return 1;
    }
    return 0;
}

static void volumes_free(walk_volumes *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->v[i].at);
    free(l->v);
}

/* A folder with the mount point tag, at child_rel under base: 1 if a volume
 * is mounted there and is to be walked as a folder (noted in l), 0 if it is
 * a link (a junction, or a volume the walk is in already), -1 out of
 * memory. */
static int walk_mounted(walk_volumes *l, const char *base, const char *child_rel)
{
    char *full = malloc(strlen(base) + strlen(child_rel) + 2);
    if (!full) return -1;
    sprintf(full, "%s\\%s", base, child_rel);
    wchar_t *w = to_wide(full), volume[VOLUME_NAME_LEN + 1];
    free(full);
    if (!w) return -1;
    int r = mounted_volume(w, volume);
    free(w);
    if (!r) return 0;
    if (l->n == 0) { /* the first: now it matters where the walk began */
        wchar_t *top = to_wide(base), first[VOLUME_NAME_LEN + 1];
        if (!top) return -1;
        volume_holding(top, first);
        free(top);
        if (volumes_add(l, "", first) != 0) return -1;
    }
    if (volumes_in(l, child_rel, volume)) return 0;
    return volumes_add(l, child_rel, volume) == 0 ? 1 : -1;
}

/* Tests only (platform.h): the folder at bd_test_walk_fail stops being read
 * after its first entry, as on a failing disk. */
const char *bd_test_walk_fail = NULL;

static int walk_test_fails(const char *rel, DWORD *werr)
{
    if (!bd_test_walk_fail || strcmp(rel, bd_test_walk_fail) != 0) return 0;
    *werr = ERROR_IO_DEVICE;
    return 1;
}

int bd_walk(const char *root, bd_walk_cb cb, bd_walk_err_cb err_cb, void *ctx)
{
    char *base = strdup(root);
    if (!base) return -1;
    size_t blen = strlen(base);
    while (blen > 3 && (base[blen - 1] == '\\' || base[blen - 1] == '/')) base[--blen] = '\0';

    str_stack stack = {0};
    walk_volumes volumes = {0};
    int stop = 0, rc = 0;
    nt_calls_get();
    own_run *own = calloc(1, sizeof(*own));
    if (!own || stack_push(&stack, "") != 0) { free(own); free(base); return -1; }

    while (stack.len > 0 && !stop) {
        char *rel = stack.items[--stack.len];
        size_t rlen = strlen(rel);
        char *pattern = malloc(blen + rlen + 4);
        if (!pattern) { free(rel); rc = -1; break; }
        sprintf(pattern, rlen ? "%s\\%s\\*" : "%s\\*", base, rel);
        /* The folder itself: the pattern without its "\*". What goes wrong
         * is reported against it, as a person knows it (critique 0.26.0,
         * 100). */
        char *folder = strdup(pattern);
        if (!folder) { free(pattern); free(rel); rc = -1; break; }
        folder[strlen(folder) - 2] = '\0';
        if (!folder[0] || (folder[1] == ':' && !folder[2])) strcat(folder, "\\"); /* "C:" is the drive's current folder */
        dir_reader r;
        DWORD open_err = dir_open(&r, own, folder, pattern);
        free(pattern);
        if (open_err) {
            int disk = 0;
            for (size_t i = 0; i < volumes.n && !disk; i++) disk = rlen && strcmp(volumes.v[i].at, rel) == 0;
            if (err_cb && disk) err_cb(ctx, folder, "the disk mounted in this folder is not plugged in, or cannot be read");
            else if (err_cb) err_cb(ctx, folder, "cannot open folder");
            free(folder);
            free(rel);
            continue;
        }
        /* The error the listing stopped with, read before any other call
         * can change it: the folder was not read to the end. */
        DWORD werr = ERROR_SUCCESS;
        int failed = 0, seen = 0;
        dir_entry e;
        while (!stop) {
            /* A test can make the listing fail after its first entry. */
            if (seen++ && walk_test_fails(rel, &werr)) { failed = 1; break; }
            int got = dir_next(&r, &e, &werr);
            if (got < 0) { failed = 1; break; }
            if (got == 0) break;
            if ((e.name_len == 1 && e.name[0] == L'.') || (e.name_len == 2 && e.name[0] == L'.' && e.name[1] == L'.')) continue;
            char *name = utf8_of(e.name, e.name_len);
            char *child_rel = name ? malloc(rlen + strlen(name) + 2) : NULL;
            if (!child_rel) { free(name); rc = -1; stop = 1; break; }
            sprintf(child_rel, rlen ? "%s/%s" : "%s%s", rel, name);
            int mounted = e.reparse_tag == IO_REPARSE_TAG_MOUNT_POINT ? walk_mounted(&volumes, base, child_rel) : 0;
            if (mounted < 0) { free(child_rel); free(name); rc = -1; stop = 1; break; }
            bd_stat_t st;
            fill_from_attrs(e.attrs, e.reparse_tag, mounted, e.size_hi, e.size_lo, e.mtime, e.btime, &st);
            st.ctime_ns = e.ctime_ns;
            int cr = cb(ctx, child_rel, &st);
            if (cr == BD_WALK_SKIP) { /* leave the folder out */ }
            else if (cr != 0) stop = 1;
            else if (st.is_dir && stack_push(&stack, child_rel) != 0) { rc = -1; stop = 1; }
            free(child_rel);
            free(name);
        }
        dir_close(&r);
        if (!stop && failed && err_cb) {
            char msg[80];
            snprintf(msg, sizeof(msg), "the folder could not be read to the end (error %lu)", (unsigned long)werr);
            err_cb(ctx, folder, msg);
        }
        free(folder);
        free(rel);
    }
    while (stack.len > 0) free(stack.items[--stack.len]);
    free(stack.items);
    volumes_free(&volumes);
    own_end(own);
    free(base);
    return rc;
}

char *bd_fold_case(const char *s)
{
    wchar_t *w = wide_text(s);
    if (!w) return NULL;
    int wn = (int)wcslen(w) + 1;
    wchar_t *up = malloc((size_t)wn * sizeof(wchar_t));
    if (!up) { free(w); return NULL; }
    /* Without LCMAP_LINGUISTIC_CASING this is the file system's mapping,
     * one UTF-16 unit for one, so the length stays the same. */
    if (LCMapStringW(LOCALE_INVARIANT, LCMAP_UPPERCASE, w, wn, up, wn) == 0) { free(w); free(up); return NULL; }
    char *r = to_utf8(up);
    free(w);
    free(up);
    return r;
}

int bd_random_bytes(void *buf, size_t n)
{
    return BCRYPT_SUCCESS(BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) ? 0 : -1;
}

void bd_secret_lock(void *p, size_t n)
{
    VirtualLock(p, n);
}

void bd_secret_unlock(void *p, size_t n)
{
    VirtualUnlock(p, n);
}

void bd_no_crash_dumps_of_memory(void)
{
    WerSetFlags(WER_FAULT_REPORTING_FLAG_NOHEAP);
}

int64_t bd_now_ms(void)
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return filetime_to_ns(ft) / 1000000 + bd_test_clock_ms;
}

int64_t bd_ticks_us(void)
{
    LARGE_INTEGER n, a_second;
    QueryPerformanceFrequency(&a_second);
    QueryPerformanceCounter(&n);
    return n.QuadPart / a_second.QuadPart * 1000000 + n.QuadPart % a_second.QuadPart * 1000000 / a_second.QuadPart;
}

int bd_temp_dir(char *out, size_t out_len)
{
    wchar_t w[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, w);
    if (n == 0 || n > MAX_PATH) return -1;
    while (n > 3 && w[n - 1] == L'\\') w[--n] = 0;
    char *s = to_utf8(w);
    if (!s) return -1;
    if (strlen(s) + 1 > out_len) { free(s); return -1; }
    strcpy(out, s);
    free(s);
    return 0;
}

char *bd_program_path(void)
{
    DWORD cap = 32768;
    wchar_t *w = malloc(cap * sizeof(wchar_t));
    if (!w) return NULL;
    DWORD n = GetModuleFileNameW(NULL, w, cap);
    char *s = n > 0 && n < cap ? to_utf8(w) : NULL;
    free(w);
    return s;
}

int bd_volume_top(const char *path, char **top, int *detachable)
{
    *top = NULL;
    *detachable = 0;
    if (!path || !*path) return -1;
    wchar_t *w = unprefix_unc(to_wide(path));
    if (!w) return -1;
    wchar_t vol[MAX_PATH + 8];
    BOOL ok = GetVolumePathNameW(w, vol, MAX_PATH + 8);
    free(w);
    if (!ok) return -1;
    UINT type = GetDriveTypeW(vol);
    const wchar_t *v = vol;
    if (wcsncmp(v, L"\\\\?\\", 4) == 0 && _wcsnicmp(v, L"\\\\?\\Volume{", 11) != 0) v += 4;
    *detachable = type == DRIVE_REMOTE || type == DRIVE_REMOVABLE || type == DRIVE_CDROM ||
                  (v[0] == L'\\' && v[1] == L'\\');
    *top = to_utf8(v);
    return *top ? 0 : -1;
}

static int volume_here(const char *path, wchar_t *out, DWORD cap);

/* The top of the volume holding path, as "X:\\", a mount folder or
 * "\\\\server\\share\\"; through a subst drive letter, which
 * GetVolumePathNameW does not take, "\\\\?\\Volume{...}\\". vol holds
 * MAX_PATH + 8. 0, or -1. */
static int volume_path(const char *path, wchar_t *vol)
{
    wchar_t *w = path && *path ? unprefix_unc(to_wide(path)) : NULL;
    if (!w) return -1;
    BOOL ok = GetVolumePathNameW(w, vol, MAX_PATH + 8);
    free(w);
    return ok || volume_here(path, vol, MAX_PATH + 8) == 0 ? 0 : -1;
}

/* What GetLastError gives for a volume BitLocker keeps locked
 * (FVE_E_LOCKED_VOLUME, "This drive is locked by BitLocker Drive
 * Encryption"): its file system cannot be read, not even its name. */
#define BD_FVE_E_LOCKED_VOLUME 0x80310000UL

int bd_disk_gone(const char *path, char *top, size_t cap)
{
    if (cap) top[0] = '\0';
    char *full = path && *path ? bd_full_path(path) : NULL;
    if (!full) return 0;
    for (char *c = full; *c; c++)
        if (*c == '/') *c = '\\';
    size_t n = 0; /* how much of full names the drive or share */
    if (full[0] && full[1] == ':') {
        n = 2;
    } else if (full[0] == '\\' && full[1] == '\\' && full[2] != '?' && full[2] != '.') {
        int seps = 0;
        for (n = 2; full[n] && !(full[n] == '\\' && ++seps == 2);) n++;
        if (seps == 0) n = 0; /* no share named */
    }
    int gone = 0;
    if (n) {
        full[n] = '\0';
        wchar_t *w = unprefix_unc(to_wide(full)), root[MAX_PATH + 8];
        if (w && wcslen(w) < MAX_PATH) {
            wcscpy(root, w);
            wcscat(root, L"\\");
            /* No "insert a disk" question from Windows. */
            DWORD mode = 0;
            BOOL quiet = SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &mode);
            if (GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES) {
                DWORD e = GetLastError();
                /* There, but not to be read by this account, or locked by
                 * BitLocker: not gone. */
                gone = e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != (DWORD)BD_FVE_E_LOCKED_VOLUME;
            }
            if (quiet) SetThreadErrorMode(mode, NULL);
        }
        free(w);
        if (gone) snprintf(top, cap, "%s", full);
    }
    free(full);
    return gone;
}

int bd_on_ram_disk(const char *path)
{
    wchar_t vol[MAX_PATH + 8];
    if (volume_path(path, vol) != 0) return -1;
    return GetDriveTypeW(vol) == DRIVE_RAMDISK;
}

int (*bd_test_disk_space)(const char *path, int64_t *total_bytes, int64_t *free_bytes) = NULL;

int bd_disk_space(const char *path, int64_t *total_bytes, int64_t *free_bytes)
{
    if (bd_test_disk_space && bd_test_disk_space(path, total_bytes, free_bytes) == 0) return 0;
    wchar_t *w = unprefix_unc(to_wide(path));
    if (!w) return -1;
    ULARGE_INTEGER avail, total, freeb;
    BOOL ok = GetDiskFreeSpaceExW(w, &avail, &total, &freeb);
    free(w);
    if (!ok) return -1;
    *total_bytes = (int64_t)total.QuadPart;
    *free_bytes = (int64_t)avail.QuadPart;
    return 0;
}

int bd_fs_folders_take_room(const char *dir)
{
    (void)dir;
    return 1;
}

int64_t bd_fs_cluster_bytes(const char *path)
{
    wchar_t vol[MAX_PATH + 8];
    DWORD per_cluster = 0, sector = 0, free_clusters = 0, clusters = 0;
    if (volume_path(path, vol) != 0 || !GetDiskFreeSpaceW(vol, &per_cluster, &sector, &free_clusters, &clusters)) return 0;
    return (int64_t)per_cluster * (int64_t)sector;
}

/* ---- Sparse files -------------------------------------------------------- */

/* The ranges the file system has room for, as FSCTL_QUERY_ALLOCATED_RANGES
 * gives them (a file that is not sparse is one range). */
int64_t bd_file_data_bytes(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER size;
    int64_t data = -1;
    if (GetFileSizeEx(h, &size)) {
        FILE_ALLOCATED_RANGE_BUFFER in, out[64];
        LONGLONG end = size.QuadPart;
        in.FileOffset.QuadPart = 0;
        in.Length.QuadPart = end;
        data = 0;
        while (in.Length.QuadPart > 0) {
            DWORD got = 0;
            BOOL ok = DeviceIoControl(h, FSCTL_QUERY_ALLOCATED_RANGES, &in, sizeof(in), out, sizeof(out), &got, NULL);
            if (!ok && GetLastError() != ERROR_MORE_DATA) { data = -1; break; }
            DWORD n = got / sizeof(out[0]);
            for (DWORD i = 0; i < n; i++) data += out[i].Length.QuadPart;
            if (ok || n == 0) break;
            LONGLONG next = out[n - 1].FileOffset.QuadPart + out[n - 1].Length.QuadPart;
            in.FileOffset.QuadPart = next;
            in.Length.QuadPart = end - next;
        }
        if (data > end) data = end;
    }
    CloseHandle(h);
    return data;
}

int bd_file_allow_holes(FILE *f)
{
    if (fflush(f) != 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) return -1;
    FILE_SET_SPARSE_BUFFER sb;
    sb.SetSparse = TRUE;
    DWORD got = 0;
    return DeviceIoControl(h, FSCTL_SET_SPARSE, &sb, sizeof(sb), NULL, 0, &got, NULL) ? 0 : -1;
}

int bd_file_skip(FILE *f, int64_t n)
{
    return _fseeki64(f, n, SEEK_CUR) == 0 ? 0 : -1;
}

int bd_fs_keeps_holes(const char *path)
{
    wchar_t vol[MAX_PATH + 8];
    DWORD flags = 0;
    if (volume_path(path, vol) != 0 || !GetVolumeInformationW(vol, NULL, 0, NULL, NULL, &flags, NULL, 0)) return 0;
    return (flags & FILE_SUPPORTS_SPARSE_FILES) != 0;
}

int64_t bd_change_time(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return 0;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return 0;
    FILE_BASIC_INFO bi;
    int64_t t = 0;
    if (GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof(bi)) && bi.ChangeTime.QuadPart > 0) {
        FILETIME ft;
        ft.dwLowDateTime = bi.ChangeTime.LowPart;
        ft.dwHighDateTime = (DWORD)bi.ChangeTime.HighPart;
        t = filetime_to_ns(ft);
    }
    CloseHandle(h);
    return t;
}

/* ---- Compression -------------------------------------------------------- */

int bd_fs_can_compress(const char *path)
{
    wchar_t vol[MAX_PATH + 8];
    DWORD flags = 0;
    if (volume_path(path, vol) != 0 || !GetVolumeInformationW(vol, NULL, 0, NULL, NULL, &flags, NULL, 0)) return 0;
    return (flags & FILE_FILE_COMPRESSION) != 0;
}

int bd_fs_name(const char *path, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    wchar_t vol[MAX_PATH + 8], fs[MAX_PATH + 1];
    if (volume_path(path, vol) != 0 || !GetVolumeInformationW(vol, NULL, 0, NULL, NULL, NULL, fs, MAX_PATH + 1)) return -1;
    char *u = to_utf8(fs);
    if (!u) return -1;
    int rc = strlen(u) < cap ? 0 : -1;
    if (rc == 0) strcpy(out, u);
    free(u);
    return rc;
}

int bd_volume_locked(const char *path)
{
    wchar_t *w = unprefix_unc(to_wide(path)), vol[MAX_PATH + 8];
    if (!w) return 0;
    BOOL ok = GetVolumePathNameW(w, vol, MAX_PATH + 8);
    free(w);
    if (!ok && path[0] && path[1] == ':') { /* a drive letter: its root */
        vol[0] = (wchar_t)(unsigned char)path[0];
        vol[1] = L':';
        vol[2] = L'\\';
        vol[3] = 0;
        ok = TRUE;
    }
    if (!ok) return 0;
    DWORD serial = 0;
    if (GetVolumeInformationW(vol, NULL, 0, &serial, NULL, NULL, NULL, 0)) return 0;
    return GetLastError() == (DWORD)BD_FVE_E_LOCKED_VOLUME;
}

#ifndef FSCTL_IS_VOLUME_DIRTY
#define FSCTL_IS_VOLUME_DIRTY CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 30, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
#ifndef VOLUME_IS_DIRTY
#define VOLUME_IS_DIRTY 0x00000001
#endif

/* 1 when server, the name in a network path, is this PC: localhost, a
 * 127.x address, or one of the names this PC has. */
static int server_is_here(const wchar_t *server, size_t len)
{
    wchar_t name[300];
    if (!len || len >= 300) return 0;
    memcpy(name, server, len * sizeof(wchar_t));
    name[len] = 0;
    if (_wcsicmp(name, L"localhost") == 0 || wcsncmp(name, L"127.", 4) == 0 || _wcsicmp(name, L"--1.ipv6-literal.net") == 0) return 1;
    static const COMPUTER_NAME_FORMAT kinds[] = {ComputerNameNetBIOS, ComputerNameDnsHostname, ComputerNameDnsFullyQualified,
                                                 ComputerNamePhysicalNetBIOS, ComputerNamePhysicalDnsHostname,
                                                 ComputerNamePhysicalDnsFullyQualified};
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        wchar_t own[300];
        DWORD cap = 300;
        if (GetComputerNameExW(kinds[i], own, &cap) && _wcsicmp(own, name) == 0) return 1;
    }
    return 0;
}

/* The volume of this PC that the folder open as h, reached through the
 * network path unc ("server\\share\\..."), is on: a share of this PC's own
 * folder, whatever the server is called there (its name, an address, an
 * alias). A volume with the share's serial number is it when this PC is the
 * server named, or when the folder is found on it by its file ID with the
 * same creation time while both say the same free space (two PCs set up
 * from one disk image share serial numbers, IDs and times, but not that).
 * vol gets "\\?\Volume{...}\". 0, or -1 when it is no folder of this PC. */
static int share_volume(HANDLE h, const wchar_t *unc, wchar_t *vol, DWORD cap)
{
    DWORD serial = 0;
    BY_HANDLE_FILE_INFORMATION there;
    if (!GetVolumeInformationByHandleW(h, NULL, 0, &serial, NULL, NULL, NULL, 0) || !serial) return -1;
    int by_id = GetFileInformationByHandle(h, &there) && (there.nFileIndexHigh || there.nFileIndexLow);
    int here = server_is_here(unc, wcscspn(unc, L"\\")), found = 0, same_serial = 0;
    wchar_t v[MAX_PATH + 1];
    DWORD old = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old); /* no "insert a disk" for an empty card reader */
    HANDLE f = FindFirstVolumeW(v, MAX_PATH + 1);
    BOOL more = f != INVALID_HANDLE_VALUE;
    for (; more && !found; more = !found && FindNextVolumeW(f, v, MAX_PATH + 1)) {
        DWORD s = 0;
        if (!GetVolumeInformationW(v, NULL, 0, &s, NULL, NULL, NULL, 0) || s != serial || wcslen(v) >= cap) continue;
        if (by_id) {
            HANDLE top = CreateFileW(v, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS, NULL);
            FILE_ID_DESCRIPTOR id;
            memset(&id, 0, sizeof(id));
            id.dwSize = sizeof(id);
            id.Type = FileIdType;
            id.FileId.LowPart = there.nFileIndexLow;
            id.FileId.HighPart = (LONG)there.nFileIndexHigh;
            HANDLE o = top == INVALID_HANDLE_VALUE ? top
                                                   : OpenFileById(top, &id, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                                                  NULL, FILE_FLAG_BACKUP_SEMANTICS);
            BY_HANDLE_FILE_INFORMATION mine;
            if (o != INVALID_HANDLE_VALUE && GetFileInformationByHandle(o, &mine) &&
                CompareFileTime(&mine.ftCreationTime, &there.ftCreationTime) == 0) {
                found = here;
                wchar_t *net = malloc((wcslen(unc) + 4) * sizeof(wchar_t));
                if (net) {
                    swprintf(net, wcslen(unc) + 4, L"\\\\%ls\\", unc);
                    for (int i = 0; !found && i < 5; i++) {
                        ULARGE_INTEGER a, b;
                        if (!GetDiskFreeSpaceExW(net, NULL, NULL, &a) || !GetDiskFreeSpaceExW(v, NULL, NULL, &b)) break;
                        found = a.QuadPart == b.QuadPart;
                    }
                    free(net);
                }
            }
            if (o != INVALID_HANDLE_VALUE) CloseHandle(o);
            if (top != INVALID_HANDLE_VALUE) CloseHandle(top);
        }
        if (found || (here && !same_serial++)) swprintf(vol, cap, L"%ls", v);
    }
    if (f != INVALID_HANDLE_VALUE) FindVolumeClose(f);
    SetThreadErrorMode(old, NULL);
    /* FAT and exFAT open nothing by an ID: the one volume with the serial. */
    return found || same_serial == 1 ? 0 : -1;
}

/* The volume of this PC that holds path, seen through what stands for a
 * folder of it: a subst drive letter, a junction or link, a folder a disk
 * is mounted at, and a share of this PC, mapped to a letter or not. out
 * (cap wide characters, at least MAX_PATH + 1) gets "\\?\Volume{...}\", or
 * "X:\" for a drive the system has no such name for. 0; 1 it is on
 * another computer; -1 it cannot be told. */
static int volume_here(const char *path, wchar_t *out, DWORD cap)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    int rc = -1;
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                           NULL);
    if (h != INVALID_HANDLE_VALUE) {
        static const DWORD kinds[2] = {VOLUME_NAME_GUID, VOLUME_NAME_DOS};
        for (int k = 0; k < 2 && rc < 0; k++) {
            DWORD need = GetFinalPathNameByHandleW(h, NULL, 0, FILE_NAME_OPENED | kinds[k]);
            wchar_t *full = need ? malloc(((size_t)need + 1) * sizeof(wchar_t)) : NULL;
            DWORD got = full ? GetFinalPathNameByHandleW(h, full, need + 1, FILE_NAME_OPENED | kinds[k]) : 0;
            if (got && got <= need) {
                wchar_t *end = wcsstr(full, L"}\\");
                if (k == 0 && wcsncmp(full, L"\\\\?\\Volume{", 11) == 0 && end && (DWORD)(end - full) + 3 <= cap) {
                    end[2] = 0;
                    swprintf(out, cap, L"%ls", full);
                    rc = 0;
                } else if (k == 1 && _wcsnicmp(full, L"\\\\?\\UNC\\", 8) == 0) {
                    rc = share_volume(h, full + 8, out, cap) == 0 ? 0 : 1;
                } else if (k == 1 && wcsncmp(full, L"\\\\?\\", 4) == 0 && full[4] && full[5] == L':') {
                    swprintf(out, cap, L"%lc:\\", full[4]);
                    rc = 0;
                }
            }
            free(full);
        }
        CloseHandle(h);
    }
    if (rc < 0) {
        /* Not there now, or it does not open: by its letter alone. */
        wchar_t vol[MAX_PATH + 8];
        unprefix_unc(w);
        if (GetVolumePathNameW(w, vol, MAX_PATH + 8)) {
            if (GetDriveTypeW(vol) == DRIVE_REMOTE) rc = 1;
            else if (GetVolumeNameForVolumeMountPointW(vol, out, cap)) rc = 0;
            else if (vol[0] && vol[1] == L':' && vol[2] == L'\\' && !vol[3]) {
                swprintf(out, cap, L"%ls", vol);
                rc = 0;
            }
        }
    }
    free(w);
    return rc;
}

int bd_volume_here(const char *path, char *out, size_t cap)
{
    wchar_t vol[MAX_PATH + 1];
    if (cap) out[0] = '\0';
    if (!path || !path[0]) return -1;
    int rc = volume_here(path, vol, MAX_PATH + 1);
    if (rc == 0 && !WideCharToMultiByte(CP_UTF8, 0, vol, -1, out, (int)cap, NULL, NULL)) return -1;
    return rc;
}

/* The volume holding path (bd_volume_here), opened with the right to pass
 * through its folders and no other: that opens its file system, which
 * answers FSCTL_IS_VOLUME_DIRTY, and an ordinary user has it on the
 * system's drive too (the right to read is refused there; with no access
 * at all only the device is opened, which does not know). It keeps nobody
 * from using the volume, Check included. By its name without the backslash
 * at its end, which would open its top folder instead. A share of another
 * computer: cannot tell. */
int bd_volume_needs_check(const char *path)
{
    if (!path || !path[0]) return -1;
    wchar_t vol[MAX_PATH + 1], dev[MAX_PATH + 8];
    if (volume_here(path, vol, MAX_PATH + 1) != 0) return -1;
    size_t n = wcslen(vol);
    if (n && vol[n - 1] == L'\\') vol[n - 1] = 0;
    swprintf(dev, MAX_PATH + 8, vol[1] == L':' ? L"\\\\.\\%ls" : L"%ls", vol);
    HANDLE h = CreateFileW(dev, FILE_TRAVERSE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    ULONG flags = 0;
    DWORD got = 0;
    BOOL asked = DeviceIoControl(h, FSCTL_IS_VOLUME_DIRTY, NULL, 0, &flags, sizeof(flags), &got, NULL);
    CloseHandle(h);
    if (!asked || got < sizeof(flags)) return -1;
    return (flags & VOLUME_IS_DIRTY) ? 1 : 0;
}

int bd_fs_compressed(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    DWORD attrs = GetFileAttributesW(w);
    free(w);
    if (attrs == INVALID_FILE_ATTRIBUTES) return -1;
    return (attrs & FILE_ATTRIBUTE_COMPRESSED) != 0;
}

int bd_fs_set_compressed(const char *path, int on)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    /* A read-only file cannot be opened for writing: lift the flag while
     * its compression changes, then put it back. */
    DWORD attrs = GetFileAttributesW(w);
    int ro = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
    if (ro) SetFileAttributesW(w, attrs & ~FILE_ATTRIBUTE_READONLY);
    HANDLE h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    int rc = -1;
    if (h != INVALID_HANDLE_VALUE) {
        if (set_compressed(h, on) == 0) {
            /* The data rewritten in its new form is written out through
             * this handle, the one that has write access (a read-only file
             * cannot be opened so again once the flag is back). A folder
             * holds no data: where the drive does not flush a folder, its
             * setting is left to it. */
            rc = 0;
            if (!FlushFileBuffers(h)) {
                DWORD e = GetLastError();
                int folder = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
                if (!(folder && (e == ERROR_INVALID_FUNCTION || e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_PARAMETER))) rc = -2;
            }
        }
        if (!CloseHandle(h) && rc == 0) rc = -2;
    }
    if (ro) SetFileAttributesW(w, attrs);
    free(w);
    return rc;
}

int bd_file_set_compressed(FILE *f, int on)
{
    if (fflush(f) != 0) return -1;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) return -1;
    /* It takes the right to read, which a file made to write does not have. */
    HANDLE both = ReOpenFile(h, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0);
    if (both == INVALID_HANDLE_VALUE) return -1;
    int rc = set_compressed(both, on);
    CloseHandle(both);
    return rc;
}

int64_t bd_fs_size_on_disk(const char *path)
{
    wchar_t *w = to_wide(path);
    if (!w) return -1;
    DWORD hi = 0, lo = GetCompressedFileSizeW(w, &hi);
    DWORD err = lo == INVALID_FILE_SIZE ? GetLastError() : NO_ERROR;
    free(w);
    if (err != NO_ERROR) return -1;
    return (int64_t)(((uint64_t)hi << 32) | lo);
}

void bd_sleep_ms(int ms)
{
    Sleep((DWORD)ms);
}

/* ---- Threads ------------------------------------------------------------ */

struct bd_thread { HANDLE h; bd_thread_fn fn; void *arg; };
struct bd_mutex { CRITICAL_SECTION cs; };
struct bd_cond { CONDITION_VARIABLE cv; };

static unsigned __stdcall thread_main(void *p)
{
    bd_thread *t = p;
    t->fn(t->arg);
    return 0;
}

bd_thread *bd_thread_start(bd_thread_fn fn, void *arg)
{
    bd_thread *t = malloc(sizeof(*t));
    if (!t) return NULL;
    t->fn = fn;
    t->arg = arg;
    /* _beginthreadex, not CreateThread, so the C runtime sets the thread up. */
    uintptr_t h = _beginthreadex(NULL, 0, thread_main, t, 0, NULL);
    if (!h) { free(t); return NULL; }
    t->h = (HANDLE)h;
    return t;
}

void bd_thread_join(bd_thread *t)
{
    if (!t) return;
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    free(t);
}

bd_mutex *bd_mutex_new(void)
{
    bd_mutex *m = malloc(sizeof(*m));
    if (m) InitializeCriticalSection(&m->cs);
    return m;
}

void bd_mutex_free(bd_mutex *m)
{
    if (!m) return;
    DeleteCriticalSection(&m->cs);
    free(m);
}

void bd_mutex_lock(bd_mutex *m) { EnterCriticalSection(&m->cs); }
void bd_mutex_unlock(bd_mutex *m) { LeaveCriticalSection(&m->cs); }

bd_cond *bd_cond_new(void)
{
    bd_cond *c = malloc(sizeof(*c));
    if (c) InitializeConditionVariable(&c->cv);
    return c;
}

void bd_cond_free(bd_cond *c)
{
    free(c); /* condition variables need no cleanup */
}

void bd_cond_wait(bd_cond *c, bd_mutex *m) { SleepConditionVariableCS(&c->cv, &m->cs, INFINITE); }
void bd_cond_signal(bd_cond *c) { WakeConditionVariable(&c->cv); }
void bd_cond_broadcast(bd_cond *c) { WakeAllConditionVariable(&c->cv); }

unsigned bd_drive_letters(void)
{
    DWORD all = GetLogicalDrives();
    unsigned out = 0;
    for (int i = 2; i < 26; i++) {
        if (!(all & (1u << i))) continue;
        wchar_t r[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
        UINT t = GetDriveTypeW(r);
        if (t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_RAMDISK) out |= 1u << i;
    }
    return out;
}

int bd_cpu_count(void)
{
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (n == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        n = si.dwNumberOfProcessors;
    }
    return n > 0 ? (int)n : 1;
}

/* The catalog's mutex name: a hash of its full path, made the same however
 * the path was written (relative or not, short 8.3 names, case, / or \). */
static int catalog_mutex_name(const char *catalog_path, wchar_t *name, size_t cap)
{
    /* to_wide gives drive paths the \\?\ prefix and network paths the
     * \\?\UNC\ prefix, and leaves relative paths alone; GetFullPathNameW
     * keeps a prefix it is given. */
    wchar_t *w = to_wide(catalog_path);
    if (!w) return -1;
    DWORD n = GetFullPathNameW(w, 0, NULL, NULL);
    wchar_t *full = n ? malloc(sizeof(wchar_t) * n) : NULL;
    DWORD got = full ? GetFullPathNameW(w, n, full, NULL) : 0;
    free(w);
    if (!got || got >= n) { free(full); return -1; }
    DWORD ln = GetLongPathNameW(full, NULL, 0); /* only works when the file is there */
    wchar_t *lng = ln ? malloc(sizeof(wchar_t) * ln) : NULL;
    if (lng && (got = GetLongPathNameW(full, lng, ln)) > 0 && got < ln) { free(full); full = lng; }
    else free(lng);
    /* The name is of the path without its prefix, as 0.9.0 made it (it
     * gave network paths none), so that both keep each other out of the
     * same catalog: \\?\C:\x is C:\x, \\?\UNC\server\x is \\server\x. */
    wchar_t *p = full;
    if (_wcsnicmp(full, L"\\\\?\\UNC\\", 8) == 0) {
        p = full + 6;
        p[0] = L'\\';
    } else if (wcsncmp(full, L"\\\\?\\", 4) == 0) {
        p = full + 4;
    }
    CharUpperBuffW(p, (DWORD)wcslen(p));
    char *u = to_utf8(p);
    free(full);
    if (!u) return -1;
    uint8_t hash[16];
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, u, strlen(u));
    blake3_hasher_finalize(&h, hash, sizeof(hash));
    free(u);
    wchar_t hex[33];
    for (int i = 0; i < 16; i++) swprintf(hex + i * 2, 3, L"%02x", hash[i]);
    swprintf(name, cap, L"Local\\BRODALF-catalog-%ls", hex);
    return 0;
}

typedef struct { HANDLE mutex, file; } win_lock;

int bd_catalog_lock_take(const char *catalog_path, const char *lock_path, void **handle)
{
    *handle = NULL;
    wchar_t name[96];
    if (catalog_mutex_name(catalog_path, name, 96) != 0) return -1;
    /* Whoever holds a handle to the mutex has the catalog open: nobody else
     * opens it. Windows closes the handle when a process ends, so a crash
     * leaves nothing behind. Ownership is not used, so any thread may close. */
    HANDLE m = CreateMutexW(NULL, FALSE, name);
    DWORD err = GetLastError();
    if (!m) return err == ERROR_ACCESS_DENIED ? 1 : -1;
    if (err == ERROR_ALREADY_EXISTS) { CloseHandle(m); return 1; }
    /* The lock file, held open without sharing and deleted on close, keeps
     * out a BRODALF on another computer when the catalog is on a share. */
    wchar_t *wl = to_wide(lock_path);
    if (!wl) { CloseHandle(m); return -1; }
    /* Held for a moment by a virus scanner or sync client, or going (the
     * last BRODALF let it go while such a program had it open): tried again
     * for two seconds. Held longer, it is another BRODALF's. */
    held_wait wait = {0, 2000, 0};
    HANDLE f;
    for (;;) {
        f = CreateFileW(wl, GENERIC_WRITE | DELETE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, NULL);
        err = GetLastError();
        if (f != INVALID_HANDLE_VALUE || !held_now(err, wl)) break;
        if (err != ERROR_LOCK_VIOLATION) err = ERROR_SHARING_VIOLATION;
        if (!held_again(&wait)) break;
    }
    free(wl);
    if (f == INVALID_HANDLE_VALUE) {
        CloseHandle(m);
        /* Why, for the catalog: a read-only disk or folder opens the
         * database read-only (critique 0.23.0, U38). */
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) errno = win_errno(err);
        return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION ? 2 : -1;
    }
    win_lock *l = malloc(sizeof(*l));
    if (!l) { CloseHandle(f); CloseHandle(m); return -1; }
    l->mutex = m;
    l->file = f;
    *handle = l;
    return 0;
}

void bd_catalog_lock_release(void *handle, const char *lock_path)
{
    (void)lock_path; /* deleted when its handle closes */
    win_lock *l = handle;
    if (!l) return;
    CloseHandle(l->file);
    CloseHandle(l->mutex);
    free(l);
}

/* ---- The change journal --------------------------------------------------- */

/* As in winioctl.h, which leaves some of it out for older Windows. */
#define ASK_JOURNAL 0x000900f4               /* FSCTL_QUERY_USN_JOURNAL */
#define READ_JOURNAL_UNPRIVILEGED 0x000903ab /* FSCTL_READ_UNPRIVILEGED_USN_JOURNAL */
#define REASON_DATA_OVERWRITE 0x00000001
typedef struct {
    ULONGLONG id;
    LONGLONG first, next, lowest_valid, max;
    ULONGLONG size, step;
    WORD oldest_kind, newest_kind;
    ULONG more[5];
} journal_info; /* USN_JOURNAL_DATA_V2 */
typedef struct {
    LONGLONG start;
    DWORD reasons, only_on_close;
    ULONGLONG timeout, wait_for, id;
    WORD oldest_kind, newest_kind;
} journal_from; /* READ_USN_JOURNAL_DATA_V1 */

static HANDLE journal_open(const char *folder, uint64_t *volume, journal_info *info)
{
    wchar_t *w = to_wide(folder);
    if (!w) return INVALID_HANDLE_VALUE;
    HANDLE h = CreateFileW(w, FILE_LIST_DIRECTORY | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return h;
    FILE_ID_INFO id;
    DWORD got = 0;
    memset(info, 0, sizeof(*info));
    if (GetFileInformationByHandleEx(h, FileIdInfo, &id, sizeof(id)) &&
        DeviceIoControl(h, ASK_JOURNAL, NULL, 0, info, sizeof(*info), &got, NULL) && got >= offsetof(journal_info, oldest_kind)) {
        *volume = id.VolumeSerialNumber;
        return h;
    }
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
}

int bd_journal_now(const char *folder, bd_journal_at *at)
{
    journal_info info;
    HANDLE h = journal_open(folder, &at->volume, &info);
    if (h == INVALID_HANDLE_VALUE) {
        wchar_t vol[MAX_PATH + 8];
        DWORD flags = 0;
        return volume_path(folder, vol) == 0 && GetDriveTypeW(vol) != DRIVE_REMOTE && GetVolumeInformationW(vol, NULL, 0, NULL, NULL, &flags, NULL, 0) &&
               flags & FILE_SUPPORTS_USN_JOURNAL ? -2 : -1;
    }
    CloseHandle(h);
    at->journal = info.id;
    at->next = info.next;
    return 0;
}

static int cmp_number(const void *a, const void *b)
{
    const uint64_t *x = a, *y = b;
    if (x[1] != y[1]) return x[1] < y[1] ? -1 : 1;
    return x[0] < y[0] ? -1 : x[0] > y[0];
}

int bd_journal_rewritten(const char *folder, const bd_journal_at *from, uint64_t (**ids)[2], size_t *n)
{
    enum { BATCH = 256 * 1024 };
    journal_info info;
    uint64_t volume = 0, (*v)[2] = NULL;
    size_t have = 0, cap = 0;
    *ids = NULL;
    *n = 0;
    HANDLE h = journal_open(folder, &volume, &info);
    if (h == INVALID_HANDLE_VALUE) return -1;
    unsigned char *batch = malloc(BATCH);
    int rc = batch && volume == from->volume && info.id == from->journal && from->next >= info.first && from->next <= info.next ? 0 : -1;
    journal_from ask;
    memset(&ask, 0, sizeof(ask));
    ask.start = from->next;
    ask.reasons = REASON_DATA_OVERWRITE;
    ask.id = info.id;
    ask.oldest_kind = 2;
    ask.newest_kind = 3;
    /* What is written while this reads is for the next time. */
    while (rc == 0 && ask.start < info.next) {
        DWORD got = 0;
        if (!DeviceIoControl(h, READ_JOURNAL_UNPRIVILEGED, &ask, sizeof(ask), batch, BATCH, &got, NULL) || got < 8) { rc = -1; break; }
        LONGLONG next;
        memcpy(&next, batch, 8);
        for (DWORD at = 8; at + 16 <= got;) {
            DWORD len;
            WORD kind;
            uint64_t id[2] = {0, 0};
            memcpy(&len, batch + at, 4);
            memcpy(&kind, batch + at + 4, 2);
            if (len < 16 || len > got - at) break;
            if (kind == 2) memcpy(id, batch + at + 8, 8);
            else if (kind == 3 && len >= 24) memcpy(id, batch + at + 8, 16);
            if ((id[0] || id[1]) && !(have && v[have - 1][0] == id[0] && v[have - 1][1] == id[1])) {
                if (have == cap) {
                    size_t c = cap ? cap * 2 : 1024;
                    void *p = realloc(v, c * sizeof(*v));
                    if (!p) { rc = -1; break; }
                    v = p;
                    cap = c;
                }
                memcpy(v[have++], id, sizeof(id));
            }
            at += len;
        }
        if (next <= ask.start) break;
        ask.start = next;
    }
    free(batch);
    CloseHandle(h);
    if (rc != 0) {
        free(v);
        return -1;
    }
    if (have) qsort(v, have, sizeof(*v), cmp_number);
    size_t kept = 0;
    for (size_t i = 0; i < have; i++)
        if (!kept || cmp_number(v[kept - 1], v[i]) != 0) memmove(v[kept++], v[i], sizeof(*v));
    *ids = v;
    *n = kept;
    return 0;
}

#endif
