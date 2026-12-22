/* The app log and error reports. A report is a text file the user can post
 * as a GitHub issue themselves: nothing is sent anywhere. */
#include "brodalf.h"
#include "internal.h"
#include "platform.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

#ifndef BRODALF_VERSION
#define BRODALF_VERSION "0.0.0"
#endif
#ifndef BRODALF_BUILD_ID
#define BRODALF_BUILD_ID ""
#endif
#ifndef BRODALF_ISSUES_URL
#define BRODALF_ISSUES_URL "https://github.com/Phawx/BRODALF/issues"
#endif

#define LOG_LIMIT (1024 * 1024)
#define LOG_TAIL (32 * 1024)

static char *g_log_path;
static FILE *g_log;          /* the app log, kept open between lines */
static bd_mutex *g_log_lock; /* a line is written whole, by one thread at a time */

static bd_words_fn g_words_fn;
static char g_words_lang[16] = "en";

void bd_set_words(bd_words_fn fn, const char *lang)
{
    g_words_fn = fn;
    /* A language code: letters and dashes only, as it goes into the sheet's HTML. */
    size_t n = 0;
    for (; fn && lang && lang[n] && n + 1 < sizeof(g_words_lang); n++) {
        char c = lang[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-')) break;
    }
    if (fn && lang && n > 0 && !lang[n]) snprintf(g_words_lang, sizeof(g_words_lang), "%s", lang);
    else snprintf(g_words_lang, sizeof(g_words_lang), "en");
}

const char *bd_words(const char *one, const char *many, long long n)
{
    const char *w = g_words_fn ? g_words_fn(one, many, n) : NULL;
    return w ? w : many && n != 1 ? many : one;
}

const char *bd_words_lang(void)
{
    return g_words_lang;
}

static bd_size_words_fn g_size_words_fn;

void bd_set_size_words(bd_size_words_fn fn)
{
    g_size_words_fn = fn;
}

void bd_size_words(int64_t n, char *out, size_t cap)
{
    if (!cap) return;
    out[0] = 0;
    if (g_size_words_fn) g_size_words_fn(n, out, cap);
    if (!out[0]) bd_size_text(n, out, cap);
}

static bd_size_words_fn g_time_words_fn, g_count_words_fn;

void bd_set_time_words(bd_size_words_fn fn)
{
    g_time_words_fn = fn;
}

void bd_set_count_words(bd_size_words_fn fn)
{
    g_count_words_fn = fn;
}

void bd_time_words(int64_t ms, char *out, size_t cap)
{
    if (!cap) return;
    out[0] = 0;
    if (g_time_words_fn) g_time_words_fn(ms, out, cap);
    if (out[0]) return;
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
#ifdef _WIN32
    if (localtime_s(&tm, &t) != 0) return;
#else
    if (!localtime_r(&t, &tm)) return;
#endif
    if (!strftime(out, cap, "%Y-%m-%d %H:%M", &tm)) out[0] = 0;
}

void bd_count_words(int64_t n, char *out, size_t cap)
{
    if (!cap) return;
    out[0] = 0;
    if (g_count_words_fn) g_count_words_fn(n, out, cap);
    if (!out[0]) snprintf(out, cap, "%lld", (long long)n);
}

const char *bd_version(void)
{
    static char v[64];
    if (!v[0]) {
        if (BRODALF_BUILD_ID[0]) snprintf(v, sizeof(v), "%s (%.7s)", BRODALF_VERSION, BRODALF_BUILD_ID);
        else snprintf(v, sizeof(v), "%s", BRODALF_VERSION);
    }
    return v;
}

/* ---- Environment ------------------------------------------------------- */

/* getenv as UTF-8, malloc'd, NULL if unset or empty. */
static char *env(const char *name)
{
#ifdef _WIN32
    wchar_t wname[64], buf[1024];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 64);
    DWORD n = GetEnvironmentVariableW(wname, buf, 1024);
    if (n == 0 || n >= 1024) return NULL;
    char out[3072];
    if (WideCharToMultiByte(CP_UTF8, 0, buf, -1, out, sizeof(out), NULL, NULL) <= 0) return NULL;
    return bd_strdup(out);
#else
    const char *v = getenv(name);
    return v && *v ? bd_strdup(v) : NULL;
#endif
}

char *bd_applog_default_path(void)
{
    char *p = env("BRODALF_LOG");
    if (p) return p;
#ifdef _WIN32
    char *base = env("LOCALAPPDATA");
    if (!base) base = env("APPDATA");
    if (!base) {
        char tmp[1024];
        if (bd_temp_dir(tmp, sizeof(tmp)) != 0) return NULL;
        base = bd_strdup(tmp);
    }
    p = bd_sprintf("%s\\BRODALF\\brodalf.log", base);
#else
    char *base = env("XDG_STATE_HOME");
    if (base) p = bd_sprintf("%s/brodalf/brodalf.log", base);
    else {
        base = env("HOME");
        p = base ? bd_sprintf("%s/.local/state/brodalf/brodalf.log", base) : bd_strdup("/tmp/brodalf.log");
    }
#endif
    free(base);
    return p;
}

/* ---- The last database ------------------------------------------------ */

static char *dir_of(const char *path);

/* A file of BRODALF's own in the state folder: BRODALF_STATE, else the app
 * log's folder, whatever BRODALF_LOG says. */
char *bd_state_file(const char *name)
{
    char *dir = env("BRODALF_STATE");
    if (dir) {
        char *p = bd_path_join(dir, name);
        free(dir);
        return p;
    }
#ifdef _WIN32
    char *base = env("LOCALAPPDATA");
    if (!base) base = env("APPDATA");
    char *p = base ? bd_sprintf("%s\\BRODALF\\%s", base, name) : NULL;
#else
    char *base = env("XDG_STATE_HOME");
    char *p = NULL;
    if (base) p = bd_sprintf("%s/brodalf/%s", base, name);
    else if ((base = env("HOME"))) p = bd_sprintf("%s/.local/state/brodalf/%s", base, name);
#endif
    free(base);
    return p;
}

static char *last_database_file(void) { return bd_state_file("last-database.txt"); }

char *bd_last_database(void)
{
    char *file = last_database_file();
    FILE *f = file ? bd_fopen(file, "rb") : NULL;
    free(file);
    if (!f) return NULL;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    buf[strcspn(buf, "\r\n")] = 0;
    return buf[0] ? bd_strdup(buf) : NULL;
}

bd_status bd_last_database_set(const char *path)
{
    char *file = last_database_file();
    if (!file) return BD_ERR_NOT_FOUND;
    char *tmp = bd_sprintf("%s.tmp", file), *dir = dir_of(file);
    bd_status s = BD_ERR_IO;
    /* On a volume that needs a check (bd_needs_check) nothing there is
     * written over or replaced: the file is written only where there is
     * none, and only through a temp file made new. */
    bd_stat_t st;
    int check = bd_needs_check(file) == 1;
    if (tmp && dir && bd_mkdirs(dir) == 0 && (!check || bd_stat_ex(file, &st) == 1)) {
        FILE *f = check ? bd_fopen_new(tmp) : bd_fopen(tmp, "wb");
        if (f) {
            int ok = fprintf(f, "%s\n", path) > 0;
            if (fclose(f) != 0) ok = 0;
            if (ok && (check ? bd_rename_noreplace(tmp, file) : bd_rename_replace(tmp, file)) == 0) s = BD_OK;
            else bd_remove(tmp);
        }
    }
    free(tmp);
    free(dir);
    free(file);
    return s;
}

static char *dir_of(const char *path)
{
    char *d = bd_strdup(path);
    if (!d) return NULL;
    char *cut = NULL;
    for (char *c = d; *c; c++)
        if (*c == '/' || *c == '\\') cut = c;
    if (cut) *cut = '\0';
    else d[0] = '\0';
    return d;
}

/* ---- App log ----------------------------------------------------------- */

/* Open the app log to add lines to it. On Windows it is shared for reading,
 * writing and deleting, so other programs can read it while it is open and
 * another BRODALF can move it to .old. */
static FILE *log_open(const char *path)
{
    FILE *f = NULL;
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *w = n > 0 ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n);
    for (wchar_t *c = w; *c; c++)
        if (*c == L'/') *c = L'\\';
    HANDLE h = CreateFileW(w, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           NULL);
    free(w);
    int fd = h == INVALID_HANDLE_VALUE ? -1 : _open_osfhandle((intptr_t)h, _O_APPEND);
    if (fd >= 0 && !(f = _fdopen(fd, "ab"))) _close(fd);
    else if (fd < 0 && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    /* A path CreateFileW does not take as it is (a long one): as before. */
    if (!f) f = bd_fopen(path, "ab");
#else
    f = bd_fopen(path, "ab");
    if (f) fcntl(fileno(f), F_SETFD, FD_CLOEXEC);
#endif
    /* Room for a whole line, so each goes to the file in one write. */
    if (f) setvbuf(f, NULL, _IOFBF, 16384);
    return f;
}

/* Whether the open log is still the file at path (another BRODALF may have
 * moved it to .old, or it was deleted), and that file's size. */
static int log_still_there(FILE *f, const char *path, int64_t *size)
{
#ifdef _WIN32
    bd_stat_t st;
    if (bd_stat(path, &st) != 0) return 0;
    *size = st.size;
    /* The same file is the same size, whoever wrote to it last. */
    LARGE_INTEGER mine;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    return h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &mine) && mine.QuadPart == st.size;
#else
    struct stat mine, there;
    if (stat(path, &there) != 0 || fstat(fileno(f), &mine) != 0) return 0;
    *size = (int64_t)there.st_size;
    return mine.st_dev == there.st_dev && mine.st_ino == there.st_ino;
#endif
}

bd_status bd_applog_open(const char *path)
{
    if (!g_log_lock) g_log_lock = bd_mutex_new();
    if (g_log_lock) bd_mutex_lock(g_log_lock);
    if (g_log) fclose(g_log);
    g_log = NULL;
    free(g_log_path);
    g_log_path = NULL;
    bd_status s = BD_OK;
    if (path && *path) {
        char *dir = dir_of(path);
        if (dir && dir[0]) bd_mkdirs(dir);
        free(dir);
        g_log = log_open(path);
        if (!g_log) s = BD_ERR_IO;
        else if (!(g_log_path = bd_strdup(path))) s = BD_ERR_NOMEM;
        if (s != BD_OK && g_log) {
            fclose(g_log);
            g_log = NULL;
        }
    }
    if (g_log_lock) bd_mutex_unlock(g_log_lock);
    return s;
}

const char *bd_applog_path(void)
{
    return g_log_path;
}

void bd_applog(const char *fmt, ...)
{
    if (!g_log_path) return;
    if (g_log_lock) bd_mutex_lock(g_log_lock);
    /* Kept open; looked at each line, as the file may have been moved or
     * deleted meanwhile, and moved to .old here once it is big. */
    int64_t size = 0;
    if (g_log && !log_still_there(g_log, g_log_path, &size)) {
        fclose(g_log);
        g_log = NULL;
    }
    /* Not moved over the last .old on a volume that needs a check
     * (bd_needs_check): it grows on instead, as long as this process runs. */
    static int keep_growing;
    if (g_log && size > LOG_LIMIT && !keep_growing && bd_needs_check(g_log_path) == 1) keep_growing = 1;
    if (g_log && size > LOG_LIMIT && !keep_growing) {
        fclose(g_log);
        g_log = NULL;
        char *old = bd_sprintf("%s.old", g_log_path);
        if (old) bd_rename_replace(g_log_path, old);
        free(old);
    }
    if (!g_log) g_log = log_open(g_log_path);
    FILE *f = g_log;
    if (f) {
        time_t now = time(NULL);
        struct tm tm;
#ifdef _WIN32
        localtime_s(&tm, &now);
#else
        localtime_r(&now, &tm);
#endif
        char stamp[32];
        strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);
        fprintf(f, "%s  ", stamp);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
#ifdef _WIN32
        fputs("\r\n", f);
#else
        fputc('\n', f);
#endif
        fflush(f);
    }
    if (g_log_lock) bd_mutex_unlock(g_log_lock);
}

/* The last LOG_TAIL bytes of the log, starting at a whole line. */
static char *log_tail(void)
{
    if (!g_log_path) return NULL;
    FILE *f = bd_fopen(g_log_path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long start = size > LOG_TAIL ? size - LOG_TAIL : 0;
    fseek(f, start, SEEK_SET);
    char *buf = malloc((size_t)(size - start) + 1);
    size_t n = buf ? fread(buf, 1, (size_t)(size - start), f) : 0;
    fclose(f);
    if (!buf) return NULL;
    buf[n] = '\0';
    char *from = buf;
    if (start > 0) {
        char *nl = strchr(buf, '\n');
        from = nl ? nl + 1 : buf + n;
    }
    /* Drop carriage returns so the report reads the same everywhere. */
    char *w = buf;
    for (char *r = from; *r; r++)
        if (*r != '\r') *w++ = *r;
    *w = '\0';
    return buf;
}

/* ---- Redaction --------------------------------------------------------- */

typedef struct { char *s; size_t len, cap; } sbuf;

static void sb_add(sbuf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 256;
        while (cap < b->len + n + 1) cap *= 2;
        char *p = realloc(b->s, cap);
        if (!p) return;
        b->s = p;
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

static void sb_str(sbuf *b, const char *s)
{
    sb_add(b, s, strlen(s));
}

static int ci_prefix(const char *s, const char *word, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!s[i] || tolower((unsigned char)s[i]) != tolower((unsigned char)word[i])) return 0;
    return 1;
}

/* Replace every case-insensitive occurrence of word. Short words are left
 * alone: replacing "al" everywhere would wreck the report. */
static char *replace_word(char *text, const char *word, const char *with)
{
    if (!text || !word) return text;
    size_t n = strlen(word);
    if (n < 3) return text;
    sbuf b = {0};
    for (const char *p = text; *p;) {
        if (ci_prefix(p, word, n)) { sb_str(&b, with); p += n; }
        else sb_add(&b, p++, 1);
    }
    if (!b.s) b.s = bd_strdup("");
    free(text);
    return b.s;
}

static int email_char(char c)
{
    return isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' || c == '+' || c == '%';
}

static int token_char(char c)
{
    return isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' || c == '~' || c == '+' || c == '/' || c == '=';
}

/* user@example.com becomes <email>; "Bearer xyz" and "token=xyz" lose xyz. */
static char *replace_secrets(char *text)
{
    sbuf b = {0};
    size_t n = strlen(text);
    for (size_t i = 0; i < n;) {
        if (text[i] == '@' && i > 0 && email_char(text[i - 1]) && i + 1 < n && email_char(text[i + 1])) {
            size_t start = i;
            while (start > 0 && email_char(text[start - 1])) start--;
            size_t end = i + 1;
            int dot = 0;
            while (end < n && email_char(text[end])) { if (text[end] == '.') dot = 1; end++; }
            if (dot && b.len >= i - start) {
                b.len -= i - start;
                if (b.s) b.s[b.len] = '\0';
                sb_str(&b, "<email>");
                i = end;
                continue;
            }
        }
        static const char *keys[] = {"bearer ", "token=", "token\":\"", "code=", "code_verifier="};
        int hit = 0;
        for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
            size_t kn = strlen(keys[k]);
            if (ci_prefix(text + i, keys[k], kn)) {
                sb_add(&b, text + i, kn);
                i += kn;
                if (i < n && token_char(text[i])) {
                    while (i < n && token_char(text[i])) i++;
                    sb_str(&b, "<hidden>");
                }
                hit = 1;
                break;
            }
        }
        if (hit) continue;
        sb_add(&b, text + i, 1);
        i++;
    }
    if (!b.s) b.s = bd_strdup("");
    free(text);
    return b.s;
}

char *bd_redact(const char *text)
{
    char *s = bd_strdup(text ? text : "");
    if (!s) return NULL;
    s = replace_secrets(s);
#ifdef _WIN32
    const char *user_vars[] = {"USERNAME"}, *host_vars[] = {"COMPUTERNAME", "USERDOMAIN"};
#else
    const char *user_vars[] = {"USER"}, *host_vars[] = {"HOSTNAME"};
#endif
    for (size_t i = 0; i < sizeof(user_vars) / sizeof(user_vars[0]); i++) {
        char *v = env(user_vars[i]);
        /* "root" and "user" are not personal and appear in ordinary words. */
        if (v && strcmp(v, "root") != 0 && strcmp(v, "user") != 0) s = replace_word(s, v, "<user>");
        free(v);
    }
    for (size_t i = 0; i < sizeof(host_vars) / sizeof(host_vars[0]); i++) {
        char *v = env(host_vars[i]);
        if (v) s = replace_word(s, v, "<computer>");
        free(v);
    }
#ifndef _WIN32
    char host[256];
    if (gethostname(host, sizeof(host)) == 0) {
        host[sizeof(host) - 1] = '\0';
        if (strcmp(host, "localhost") != 0) s = replace_word(s, host, "<computer>");
    }
#endif
    return s;
}

/* ---- Report ------------------------------------------------------------ */

static void os_name(char *out, size_t cap)
{
#ifdef _WIN32
    typedef LONG(WINAPI * rtl_get_version_fn)(OSVERSIONINFOW *);
    OSVERSIONINFOW v;
    memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    rtl_get_version_fn fn = (rtl_get_version_fn)(void (*)(void))GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (fn && fn(&v) == 0)
        snprintf(out, cap, "Windows %lu.%lu build %lu", (unsigned long)v.dwMajorVersion, (unsigned long)v.dwMinorVersion, (unsigned long)v.dwBuildNumber);
    else
        snprintf(out, cap, "Windows");
    /* Wine says it is Windows; say so, since problems there are not real ones. */
    if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) {
        size_t n = strlen(out);
        snprintf(out + n, cap - n, " (Wine)");
    }
#else
    struct utsname u;
    if (uname(&u) == 0) snprintf(out, cap, "%s %s %s", u.sysname, u.release, u.machine);
    else snprintf(out, cap, "unknown");
#endif
}

/* The report with at most keep_log bytes of log (from the end). */
static char *build_body(const char *what, const char *log, size_t keep_log)
{
    char os[128];
    os_name(os, sizeof(os));
    sbuf b = {0};
    sb_str(&b, "**What went wrong**\n\n");
    sb_str(&b, what && *what ? what : "(BRODALF did not record an error message.)");
    sb_str(&b, "\n\n**What were you doing when it happened?**\n\n\n\n**Version:** BRODALF ");
    sb_str(&b, bd_version());
    sb_str(&b, " on ");
    sb_str(&b, os);
    sb_str(&b, "\n");
    size_t len = log ? strlen(log) : 0;
    if (len && keep_log) {
        const char *from = log;
        if (len > keep_log) {
            from = log + len - keep_log;
            const char *nl = strchr(from, '\n');
            from = nl ? nl + 1 : log + len;
        }
        if (*from) {
            sb_str(&b, "\n<details><summary>Recent log</summary>\n\n```\n");
            sb_str(&b, from);
            if (b.len && b.s[b.len - 1] != '\n') sb_str(&b, "\n");
            sb_str(&b, "```\n</details>\n");
        }
    }
    if (!b.s) return NULL;
    char *out = bd_redact(b.s);
    free(b.s);
    return out;
}

char *bd_report_body(const char *what_happened)
{
    char *log = log_tail();
    char *body = build_body(what_happened, log, LOG_TAIL);
    free(log);
    return body;
}

const char *bd_issues_url(void)
{
    return BRODALF_ISSUES_URL;
}

char *bd_report_save(const char *what_happened)
{
    char *body = bd_report_body(what_happened);
    if (!body) return NULL;
    char *dir = NULL;
    if (g_log_path) {
        char *logdir = dir_of(g_log_path);
        dir = logdir && logdir[0] ? bd_sprintf("%s%creports", logdir, BD_SEP) : NULL;
        free(logdir);
    }
    if (!dir) {
        char tmp[1024];
        if (bd_temp_dir(tmp, sizeof(tmp)) == 0) dir = bd_strdup(tmp);
    }
    if (!dir) { free(body); return NULL; }
    bd_mkdirs(dir);

    time_t now = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
    char *path = bd_sprintf("%s%cbrodalf-error-%s.txt", dir, BD_SEP, stamp);
    free(dir);
    /* Over nothing on a volume that needs a check (bd_needs_check). */
    FILE *f = !path ? NULL : bd_needs_check(path) == 1 ? bd_fopen_new(path) : bd_fopen(path, "wb");
    if (!f) { free(path); free(body); return NULL; }
    fprintf(f,
            "BRODALF error report\n"
            "====================\n"
            "\n"
            "To report this problem to the BRODALF developers:\n"
            "\n"
            "  1. Go to %s and click \"New issue\".\n"
            "     You need a free GitHub account.\n"
            "  2. Give it a short title, like \"Backup failed\".\n"
            "  3. Copy everything below the dashed line into the description,\n"
            "     or drag this file onto it.\n"
            "  4. Say what you were doing when it happened, then click \"Create\".\n"
            "\n"
            "Your user name, computer name, email addresses and sign-in tokens have\n"
            "been replaced below. File and folder names are still there, so read it\n"
            "over before you post it.\n"
            "\n"
            "--------------------------------------------------------------------------\n"
            "\n%s",
            BRODALF_ISSUES_URL, body);
    int bad = ferror(f);
    if (fclose(f) != 0) bad = 1;
    free(body);
    if (bad) { bd_remove(path); free(path); return NULL; }
    return path;
}
