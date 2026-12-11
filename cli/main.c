/* brodalf-cli: everything the window app does, from the command line. Each
 * command runs once, when you run it; nothing starts by itself. --json
 * prints the result as one JSON object for scripts. */
#include "brodalf.h"

#include <signal.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <dirent.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#endif

static const char g_usage_text[] =
        ("usage: brodalf-cli <command> <catalog.brodalf> [arguments] [--json]\n"
         "\n"
         "The catalog and its backup roots\n"
         "  new      <catalog> [folder]...             create a new catalog, with the folders to back up\n"
         "  add      <catalog> <folder>... [--take-in] add backup roots (folders to back up); --take-in makes the\n"
         "                                             backup roots inside one part of it, without copying again\n"
         "  roots    <catalog>                         list the backup roots\n"
         "  root-stop   <catalog> <root>               stop backing up a root (its copies stay and still restore)\n"
         "  root-resume <catalog> <root>               back a stopped root up again\n"
         "  root-move   <catalog> <root> <folder>      the root is somewhere else now (another user name, drive letter)\n"
         "  wait     <catalog> <root> on|off           on: the root is on a disk or share that is often not there;\n"
         "                                             scans skip it without a word while it cannot be found, and\n"
         "                                             it is never pointed at another folder by its files. It stays\n"
         "                                             on, for the next time, until wait ROOT off\n"
         "  scan     <catalog> [--bitrot] [--accept ROOT/PATH]... [--shadow-copy] [--gone ROOT]...\n"
         "                                             record files, sizes and checksums; --bitrot also reads\n"
         "                                             unchanged files to find ones damaged on this PC. Those\n"
         "                                             stay listed after every scan until a scan finds them\n"
         "                                             right again, or --accept records one as changed on purpose.\n"
         "                                             --shadow-copy (Windows, as administrator): files in use\n"
         "                                             by another program are read from a shadow copy of\n"
         "                                             their drive instead of being skipped. A root that is not\n"
         "                                             where it was is looked for by its files (under your home\n"
         "                                             folder, on other drive letters) and scanned where one\n"
         "                                             folder holds them. A root whose folder is there but holds\n"
         "                                             other files, or none, is left as it was: say where it is,\n"
         "                                             restore it, or if its files really were deleted, --gone\n"
         "                                             ROOT marks them deleted\n"
         "  deleted  <catalog> [--new] [--root NAME]   files deleted from their folders, and the drives holding them\n"
         "  deleted-ack    <catalog> <root> <path> | --all\n"
         "                                             mark deleted files as seen; they stay in the catalog\n"
         "  deleted-forget <catalog> <root> <path> | --all [--yes]\n"
         "                                             stop tracking deleted files (their copies stay on the drives,\n"
         "                                             but on an encrypted drive BRODALF can no longer restore them)\n"
         "  skip     <catalog> [--root NAME] [--add PATTERN | --set FILE | --reset]\n"
         "                                             show or change what scans leave out (the catalog's list,\n"
         "                                             or one root's own list)\n"
         "\n"
         "Drives\n"
         "  drive    <catalog> <root> <label> [--encrypt [--hide-names]] [--location TEXT] [--new]\n"
         "  drive    <catalog> <root> --wiped NAME | --same NAME [--id ID] [--location TEXT]\n"
         "                                             set up a drive or folder as a backup drive; --hide-names\n"
         "                                             also hides file and folder names on an encrypted drive\n"
         "                                             (a catalog with such a drive needs BRODALF 0.9.0 or newer).\n"
         "                                             First it lists drives the disk may be, wiped (the same disk,\n"
         "                                             or not seen for 30 days with the same name or size):\n"
         "                                             --wiped NAME sets it up again as that drive, its copies marked\n"
         "                                             missing; --new sets it up as a new drive all the same.\n"
         "                                             --same NAME: the disk is that drive, its ID file lost or\n"
         "                                             damaged but its copies still on it: the ID file is written\n"
         "                                             back and its copies keep counting, each to be read back\n"
         "                                             (verify <catalog> <root> --unread)\n"
         "  drives   <catalog>                         every drive: make, model, serial, health, where it is kept\n"
         "  status   <catalog> [label]                 where each drive stands: what it holds, its last backup and check\n"
         "  drive-location <catalog> <label> [text]    say where a drive is kept (no text clears it)\n"
         "  drive-rename   <catalog> <label> <new label>\n"
         "  drive-lost     <catalog> <label> lost|broken [--yes] [--id ID]\n"
         "                                             its copies stop counting; the current versions of what it\n"
         "                                             held are backed up again (it says what that leaves of\n"
         "                                             older versions and deleted files)\n"
         "  drive-found    <catalog> <label>           it turned up again: its copies count again (says when\n"
         "                                             they were last checked; check it to be sure)\n"
         "  leftovers <catalog> <root> [--remove [--yes]]\n"
         "                                             half-written files that copies which stopped partway (as at\n"
         "                                             a power cut) left on the drive: BRODALF's own, ending in\n"
         "                                             .brodalf-tmp. --remove removes them, and nothing else\n"
         "  drive-test     <catalog> <root> write [--yes]\n"
         "                                             test whether the drive holds what it says: fill its free\n"
         "                                             space (less what BRODALF keeps free) with test data, BRODALF's\n"
         "                                             own files in their own folder. Then unplug it, plug it in again\n"
         "                                             and run read. Nothing is backed up to it until then\n"
         "  drive-test     <catalog> <root> read       read the test data back, then remove it. A drive that fails\n"
         "                                             holds less than it says: its copies stop counting and nothing\n"
         "                                             is backed up to it\n"
         "  drive-test     <catalog> <root> remove     remove the test data without reading it back\n"
         "  drive-test     <catalog> <label> [unreadable]\n"
         "                                             how its last test went; unreadable: after it was plugged in\n"
         "                                             again its test data could not be read at all (it failed)\n"
         "\n"
         "Backup\n"
         "  preview  <catalog> <root>                  what a backup to the drive would do, doing none of it\n"
         "  changed  <catalog> <label>                 files whose contents changed since their copy on the drive\n"
         "  backup   <catalog> <root>... | --plugged [--parallel] [--shadow-copy] [--accept-changes]\n"
         "                                             copy everything the drive does not hold yet, as the last\n"
         "                                             scan found it; nothing on the drive is overwritten, moved or\n"
         "                                             deleted. Starred files go first, then smaller ones before\n"
         "                                             bigger ones. --plugged: every drive of this catalog that is\n"
         "                                             plugged in. With several drives, one after another, or all\n"
         "                                             at once with --parallel or the parallel_copies option (each\n"
         "                                             file is read once); a drive not plugged in is left out and\n"
         "                                             the others are backed up. When many files changed at once\n"
         "                                             (what ransomware looks like), nothing is copied unless\n"
         "                                             --accept-changes is given (exit 5). A backup root that\n"
         "                                             cannot be found, or that the last scan held back, is left\n"
         "                                             out. Without the passphrase, files in folders set to be\n"
         "                                             encrypted wait for it; the rest is backed up.\n"
         "                                             --shadow-copy: as for scan; one shadow copy for all drives\n"
         "  pending  <catalog> [label] [--all]         what the next backup copies: to that drive, or every file\n"
         "                                             short of the copies you want (first 50; --all for all)\n"
         "  check    <catalog> <root>                  read every copy on the drive back and check it\n"
         "  verify   <catalog> <root> [--days N]       read back only copies not read back in N days\n"
         "  verify   <catalog> <root> --unread         read back only copies never read back since they were written\n"
         "  compress <catalog> <root> [on|off]        Windows' own file compression for BRODALF's folder on the drive:\n"
         "                                             say whether it is on, or turn it on or off (NTFS drives only)\n"
         "  sets     <catalog>                         progress toward each full set of backups\n"
         "  at-risk  <catalog> [--root NAME] [--all]   files short of the copies you want, and which drive helps\n"
         "  need     <catalog>                         what needs backing up, and the drive to plug in\n"
         "  largest  <catalog> [N]                     the N largest files (default 20)\n"
         "  old-versions <catalog> [N]                 the N files whose older versions take the most space on\n"
         "                                             your drives (default 20); none is ever removed\n"
         "  target   <catalog> [copies places]         show or set how many copies, in how many places\n"
         "\n"
         "Starred files and extra places\n"
         "  star     <catalog> <root> [path]           star a file or folder (no path: the whole root)\n"
         "  unstar   <catalog> <root> [path]\n"
         "  stars    <catalog>                         the starred files and folders\n"
         "  place    <catalog> <folder> <description> [--limit SIZE] [--encrypt [--hide-names]]\n"
         "                                             a folder (a Dropbox or OneDrive folder, a network share)\n"
         "                                             that also gets the starred files; say what and where it is.\n"
         "                                             Its copies never count toward the copies you want\n"
         "  place-limit <catalog> <label> <SIZE|none>  copy there only up to SIZE in all (like 2GB)\n"
         "  places   <catalog>                         each extra place and how its starred files stand\n"
         "  (back up to an extra place with backup, like a drive)\n"
         "\n"
         "Encrypting chosen folders\n"
         "  encrypt-folder <catalog> <root> [path]     encrypt that file or folder's copies on every drive\n"
         "  plain-folder   <catalog> <root> [path]     new copies of it are plain files again\n"
         "  encrypted-folders <catalog>                the folders set to be encrypted, and what it costs in time\n"
         "\n"
         "Finding and restoring files\n"
         "  tree     <catalog> [--drive ROOT]...       the folder tree and what is available\n"
         "  search   <catalog> <words>... [--drive ROOT]...\n"
         "                                             find files and folders by name, and the drives holding them;\n"
         "                                             * and ? in a word are wildcards (*.pdf)\n"
         "  versions <catalog> <root> <path> [--drive ROOT]...\n"
         "                                             every version of a file and its copies\n"
         "  restore  <catalog> <dest> [--root NAME] [--path REL] [--deleted] [--keep-both] --drive ROOT...\n"
         "                                             restore files as they are now (or, with --deleted, the\n"
         "                                             deleted ones as last seen); a file whose newest contents\n"
         "                                             were never backed up comes back as the newest version\n"
         "                                             that was; nothing is overwritten (--keep-both: a file in\n"
         "                                             the way gets the restored one beside it, as\n"
         "                                             \"name (restored <day>).ext\"); the passphrase is asked\n"
         "                                             after the plain files are back, if files need it\n"
         "  restore-version <catalog> <root> <path> <version> <dest folder> [--keep-both] --drive ROOT...\n"
         "                                             restore one version of one file\n"
         "  restore-plan <catalog> [--root NAME] [--path REL] [--dest DIR] [--deleted] [--keep-both] [--drive ROOT]...\n"
         "                                             which drives a restore needs, in order\n"
         "  export   <catalog> <file.csv>              every file and the drives holding it, for a spreadsheet\n"
         "\n"
         "A lost database, passphrases and settings\n"
         "  recover  <drive>... <new catalog> [--id ID] [--recovery-key]\n"
         "                                             start again from the newest catalog copy on the drives\n"
         "                                             (or give one catalog copy file instead of drives); when it\n"
         "                                             does not open, the next newer one is tried, on any of them\n"
         "  recovery-key <catalog> [--sheet FILE.html] [--drive ROOT]... [--yes]\n"
         "                                             make a recovery key (and print the recovery sheet); one\n"
         "                                             there already is replaced only once you say so (--yes)\n"
         "  sheet    <catalog> <file.html>             write the recovery sheet to print\n"
         "  passphrase <catalog> [--recovery-key] [--drive ROOT]...\n"
         "                                             set or change the passphrase (forgotten: unlock with the\n"
         "                                             recovery key, then set a new one)\n"
         "  encrypt-catalog <catalog> on|off           encrypt the .brodalf file itself\n"
         "  option   <catalog> [name [value]]          show or set options (run it to see them)\n"
         "\n"
         "BRODALF starts nothing by itself: every command runs once, when you run it.\n"
         "Ctrl+C stops a long command between files; what it finished is kept (on Windows also\n"
         "Ctrl+Break, closing the window, signing out or shutting down).\n"
         "\n"
         "Exit codes, for scripts and the Task Scheduler:\n"
         "  0  done, and nothing was left undone\n"
         "  1  an error: the message says what failed (or the command was mistyped)\n"
         "  2  done, but with problems to look at: files that could not be read or\n"
         "     copied, did not fit on the drive or wait for the passphrase, backup\n"
         "     roots left out, a drive named that is not plugged in, or the database\n"
         "     could not be copied to the drive (backup); copies missing or damaged\n"
         "     (check, verify); files that could not be read, files damaged on this PC,\n"
         "     backup roots not found, cloud files changed on another device, or links\n"
         "     not followed (scan); files not restored (restore); files short of the\n"
         "     copies you want, or backup roots that never finished a scan (need,\n"
         "     at-risk); files whose compression could not be changed (compress); a\n"
         "     drive that failed the drive test (drive-test)\n"
         "  3  stopped with Ctrl+C; what it finished is kept\n"
         "  4  not possible now, so nothing was done: the drive is not plugged in\n"
         "     (no drive of the catalog is, with --plugged), or the catalog is open\n"
         "     in the window or another command. Try again later; no error report\n"
         "  5  many files changed at once, so nothing was backed up: look at them\n"
         "     (preview, changed) and back up with --accept-changes if you meant it\n"
         "\n"
         "--drive connects a drive for this command. Files are shown as available\n"
         "only when a correct copy is on a connected drive. A root is named as\n"
         "`roots` lists it. Where a command takes <root> <path>, the file as the\n"
         "lists print it (ROOT/PATH, one argument) works too. Where it takes a\n"
         "drive's <label>, the folder the drive is plugged in at works too.\n"
         "--json prints the result as JSON (messages go to stderr).\n"
         "Two drives may share a name from before names had to differ: drives then\n"
         "shows their IDs, and --id ID with the name says which one. While two\n"
         "share the name, a command that changes a drive (drive-lost, drive-found,\n"
         "drive-rename, drive-location, place-limit, drive --wiped or --same)\n"
         "changes neither until --id says which one is meant.\n"
         "\n"
         "When something fails, an error report is saved with instructions for\n"
         "posting it as a GitHub issue. The app log is kept in the file named by\n"
         "BRODALF_LOG, or %LOCALAPPDATA%\\BRODALF\\brodalf.log (Windows) and\n"
         "~/.local/state/brodalf/brodalf.log (elsewhere).\n"
         "\n"
         "Passphrases are asked for on the terminal, or taken from the environment\n"
         "variables BRODALF_PASSPHRASE and (when setting one) BRODALF_NEW_PASSPHRASE.\n"
         "With --recovery-key, the recovery key is asked for instead of the\n"
         "passphrase (never give it on the command line), or taken from the\n"
         "environment variable BRODALF_RECOVERY_KEY.\n");

static const char *const g_commands[] = {
    "add", "at-risk", "backup", "changed", "check", "compress", "deleted", "deleted-ack", "deleted-forget", "drive",
    "drive-found", "drive-location", "drive-lost", "drive-rename", "drive-test", "drives", "encrypt-catalog",
    "encrypt-folder", "encrypted-folders", "export", "largest", "leftovers", "need", "new", "old-versions", "option",
    "passphrase", "pending", "place", "place-limit", "places", "plain-folder", "preview", "recover", "recovery-key",
    "restore", "restore-plan", "restore-version", "root-move", "root-resume", "root-stop", "roots", "scan", "search",
    "sets", "sheet", "skip", "sources", "star", "stars", "status", "target", "tree", "unstar", "verify", "versions",
    "wait"};
#define N_COMMANDS (sizeof(g_commands) / sizeof(g_commands[0]))

static int command_known(const char *cmd)
{
    for (size_t i = 0; i < N_COMMANDS; i++)
        if (strcmp(cmd, g_commands[i]) == 0) return 1;
    return 0;
}

/* The known command nearest to a mistyped one (edits needed, at most 2). */
static const char *command_near(const char *cmd)
{
    const char *best = NULL;
    size_t best_d = 3, n = strlen(cmd);
    if (n > 40) return NULL;
    for (size_t c = 0; c < N_COMMANDS; c++) {
        const char *k = g_commands[c];
        size_t m = strlen(k), row[64];
        if (m > 60) continue;
        for (size_t j = 0; j <= m; j++) row[j] = j;
        for (size_t i = 1; i <= n; i++) {
            size_t diag = row[0];
            row[0] = i;
            for (size_t j = 1; j <= m; j++) {
                size_t up = row[j], v = diag + (cmd[i - 1] != k[j - 1]);
                if (up + 1 < v) v = up + 1;
                if (row[j - 1] + 1 < v) v = row[j - 1] + 1;
                diag = up;
                row[j] = v;
            }
        }
        if (row[m] < best_d) {
            best_d = row[m];
            best = k;
        }
    }
    return best;
}

/* The lines of the help that are about cmd (its line and the indented
 * ones under it), to out. 0 if the help has none. */
static int command_help(FILE *out, const char *cmd)
{
    if (strcmp(cmd, "sources") == 0) cmd = "roots"; /* its old name */
    size_t n = strlen(cmd);
    int printing = 0, found = 0;
    for (const char *line = g_usage_text; *line;) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (len > 2 + n && strncmp(line, "  ", 2) == 0 && strncmp(line + 2, cmd, n) == 0 && line[2 + n] == ' ') printing = found = 1;
        else if (printing && !(len > 20 && strspn(line, " ") >= 20)) printing = 0;
        if (printing) fprintf(out, "%.*s\n", (int)len, line);
        line = end ? end + 1 : line + len;
    }
    return found;
}

static const char *g_cmd; /* the command being run, for usage() */

static int g_npos = -1; /* how many arguments followed the catalog, for usage() */

/* Arguments that do not fit the command: what was wrong (why, or else how
 * many it was given), then what it takes, on stderr (UX review D). */
static void usage_because(const char *why)
{
    if (g_cmd && command_known(g_cmd)) {
        if (why) fprintf(stderr, "brodalf: %s: %s. It takes:\n", g_cmd, why);
        else if (g_npos >= 0)
            fprintf(stderr, "brodalf: %s was given %d %s after the catalog, which is not what it needs. It takes:\n", g_cmd,
                    g_npos, g_npos == 1 ? "thing" : "things");
        else fprintf(stderr, "brodalf: %s was not given what it needs. It takes:\n", g_cmd);
        if (!command_help(stderr, g_cmd)) fprintf(stderr, "  (brodalf-cli help lists every command)\n");
        return;
    }
    fputs(g_usage_text, stderr);
}

static void usage(void)
{
    usage_because(NULL);
}

/* ---- JSON output --------------------------------------------------------- */

static int g_json;
static int j_depth;
static int j_first[64] = {1};

static void j_sep(void)
{
    if (!j_first[j_depth]) putchar(',');
    j_first[j_depth] = 0;
}

static void j_text(const char *s)
{
    putchar('"');
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') { putchar('\\'); putchar(*p); }
        else if (*p == '\n') fputs("\\n", stdout);
        else if (*p == '\r') fputs("\\r", stdout);
        else if (*p == '\t') fputs("\\t", stdout);
        else if (*p < 0x20) printf("\\u%04x", *p);
        else putchar(*p);
    }
    putchar('"');
}

static void j_key(const char *k)
{
    j_sep();
    if (k) { j_text(k); putchar(':'); }
}

static void j_open(const char *k, int c)
{
    j_key(k);
    putchar(c);
    if (j_depth < 63) j_first[++j_depth] = 1;
}

static void j_close(int c)
{
    putchar(c);
    if (j_depth > 0) j_depth--;
    if (j_depth == 0) { putchar('\n'); j_first[0] = 1; }
}

#define J_OBJ(k) j_open(k, '{')
#define J_END() j_close('}')
#define J_ARR(k) j_open(k, '[')
#define J_END_ARR() j_close(']')

static void j_int(const char *k, int64_t v)
{
    j_key(k);
    printf("%lld", (long long)v);
}

static void j_str(const char *k, const char *v)
{
    j_key(k);
    j_text(v);
}

static void j_bool(const char *k, int v)
{
    j_key(k);
    fputs(v ? "true" : "false", stdout);
}

/* Messages for the person; with --json they go to stderr so stdout stays JSON. */
static FILE *msg_out(void) { return g_json ? stderr : stdout; }

/* "s" after a count other than 1. */
#define PL(n) ((n) == 1 ? "" : "s")

/* The catalog as given on the command line, for the commands that hints
 * print: they can then be pasted as they are. */
static const char *g_cat_path;

/* A hint with each <catalog> replaced by the catalog's path (quoted when it
 * has a space). fmt: the text is a printf format, so a % in the path is
 * doubled. Kept until eight more such hints were made. */
static const char *cat_sub(const char *text, int fmt)
{
    static char buf[8][4096];
    static int next;
    if (!g_cat_path) return text;
    char *out = buf[next];
    next = (next + 1) % 8;
    char shown[1100];
    size_t n = 0;
    int quote = strchr(g_cat_path, ' ') != NULL;
    if (quote) shown[n++] = '"';
    for (const char *c = g_cat_path; *c && n < sizeof(shown) - 3; c++) {
        if (*c == '%' && fmt) shown[n++] = '%';
        shown[n++] = *c;
    }
    if (quote) shown[n++] = '"';
    shown[n] = 0;
    size_t o = 0;
    for (const char *t = text; *t && o < sizeof(buf[0]) - 1;) {
        if (!strncmp(t, "<catalog>", 9)) {
            for (const char *c = shown; *c && o < sizeof(buf[0]) - 1; c++) out[o++] = *c;
            t += 9;
        } else out[o++] = *t++;
    }
    out[o] = 0;
    return out;
}
#define CATF(text) cat_sub(text, 1)
#define CATT(text) cat_sub(text, 0)

#ifdef _WIN32
/* A UTF-8 path as Windows takes it; free it. */
static wchar_t *wide_path(const char *path)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *w = n > 0 ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n);
    return w;
}
#endif

/* 1 if a file or folder is at path (UTF-8). */
static int path_exists(const char *path)
{
#ifdef _WIN32
    wchar_t *w = wide_path(path);
    int there = w && GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
    free(w);
    return there;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

/* root/BRODALF/<catalog ID>: this catalog's folder on a drive (free it). */
static char *catalog_folder(bd_catalog *cat, const char *root)
{
    size_t n = strlen(root);
    while (n > 1 && (root[n - 1] == '/' || root[n - 1] == '\\')) n--;
    const char *uuid = bd_catalog_uuid(cat);
    char *p = malloc(n + strlen(uuid) + 16);
    if (p) sprintf(p, "%.*s/BRODALF/%s", (int)n, root, uuid);
    return p;
}

/* bd_find_catalog_copies: one was found. */
static int found_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    (void)info;
    *(int *)ctx = 1;
    return 1;
}

/* Remove a file this command made itself. */
static void remove_made(const char *path)
{
#ifdef _WIN32
    wchar_t *w = wide_path(path);
    if (w) DeleteFileW(w);
    free(w);
#else
    remove(path);
#endif
}

/* ---- Progress on the terminal -------------------------------------------- */

static int g_progress_shown;

static int64_t now_ms(void)
{
#ifdef _WIN32
    return (int64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

static void clear_progress(void)
{
    if (!g_progress_shown) return;
    fprintf(stderr, "\r%79s\r", "");
    g_progress_shown = 0;
}

/* Sizes as Explorer shows them: 1 KB is 1024 bytes. */
static void human_bytes(int64_t n, char *out, size_t cap)
{
    const char *units[] = {"bytes", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)n;
    int u = 0;
    while (v >= 1024 && u < 5) { v /= 1024; u++; }
    if (!u && n == 1) snprintf(out, cap, "1 byte");
    else snprintf(out, cap, u ? "%.1f %s" : "%.0f %s", v, units[u]);
}

static void human_time(int64_t s, char *out, size_t cap)
{
    if (s < 90) snprintf(out, cap, "%lld s", (long long)s);
    else if (s < 90 * 60) snprintf(out, cap, "%lld min", (long long)(s + 30) / 60);
    else snprintf(out, cap, "%lld h %02lld min", (long long)s / 3600, (long long)(s % 3600) / 60);
}

typedef struct { int64_t start_ms, last_ms; const char *phase; } progress_state;

/* One line on stderr, rewritten in place: files and bytes done, the rate,
 * an estimate of the time left, and how far into a big file it is. */
static void on_progress(void *ctx, const bd_progress *p)
{
    progress_state *s = ctx;
    int64_t t = now_ms();
    if (p->done) { clear_progress(); s->phase = NULL; return; }
    if (!s->phase || strcmp(s->phase, p->phase) != 0) { s->phase = p->phase; s->start_ms = t; s->last_ms = 0; }
    if (t - s->last_ms < 250) return;
    s->last_ms = t;
    char line[256], done_s[32], total_s[32], rate_s[48] = "", left_s[48] = "";
    human_bytes(p->bytes_done, done_s, sizeof(done_s));
    human_bytes(p->bytes_total, total_s, sizeof(total_s));
    double secs = (double)(t - s->start_ms) / 1000.0;
    if (secs >= 2 && p->bytes_done > 0) {
        double rate = (double)p->bytes_done / secs;
        human_bytes((int64_t)rate, rate_s, sizeof(rate_s));
        strcat(rate_s, "/s");
        if (p->bytes_total > p->bytes_done && rate > 0) {
            char hs[24];
            human_time((int64_t)((double)(p->bytes_total - p->bytes_done) / rate) + 1, hs, sizeof(hs));
            snprintf(left_s, sizeof(left_s), ", about %s left", hs);
        }
    }
    if (p->files_total > 0)
        snprintf(line, sizeof(line), "%s: %lld of %lld files, %s of %s", p->phase, (long long)p->files_done,
                 (long long)p->files_total, done_s, total_s);
    else
        snprintf(line, sizeof(line), "%s: %lld files, %s", p->phase, (long long)p->files_done, done_s);
    if (rate_s[0]) snprintf(line + strlen(line), sizeof(line) - strlen(line), ", %s%s", rate_s, left_s);
    if (p->file_bytes_total > 64 * 1024 * 1024 && p->file_bytes_done < p->file_bytes_total)
        snprintf(line + strlen(line), sizeof(line) - strlen(line), ", this file %d%%",
                 (int)(p->file_bytes_done * 100 / p->file_bytes_total));
    line[79] = '\0';
    fprintf(stderr, "\r%-79s", line);
    fflush(stderr);
    g_progress_shown = 1;
}

/* Whether a line ends with this. */
static int ends_with(const char *s, const char *end)
{
    size_t n = strlen(s), m = strlen(end);
    return n >= m && !strcmp(s + n - m, end);
}

static void log_line(void *ctx, const char *msg)
{
    (void)ctx;
    bd_applog("%s", msg);
    /* What the command sums up itself afterwards, with what to do, is not
     * said twice: the roots not found (each is still named as the scan
     * skips it) and the files a restore left alone (listed at the end). */
    if (ends_with(msg, " backup root(s) could not be found; nothing in them was marked deleted") ||
        ends_with(msg, " left alone because something else was already there") ||
        (!strncmp(msg, "something else is already at ", 29) && ends_with(msg, "; left alone")))
        return;
    clear_progress();
    fprintf(msg_out(), "  %s\n", msg);
}

/* Ctrl+C asks the running job to stop between files: the catalog it
 * stops. On Windows Ctrl+C, Ctrl+Break and the console's other events are
 * handled on threads of their own, so it is set and read under g_cat_lock:
 * a catalog is never asked to stop while it is being closed (set_cat(NULL)
 * comes first). */
static bd_catalog *volatile g_cat;
#ifdef _WIN32
static SRWLOCK g_cat_lock = SRWLOCK_INIT;
#endif

static void set_cat(bd_catalog *cat)
{
#ifdef _WIN32
    AcquireSRWLockExclusive(&g_cat_lock);
    g_cat = cat;
    ReleaseSRWLockExclusive(&g_cat_lock);
#else
    g_cat = cat;
#endif
}

static void cancel_cat(void)
{
#ifdef _WIN32
    AcquireSRWLockShared(&g_cat_lock);
    if (g_cat) bd_catalog_cancel(g_cat);
    ReleaseSRWLockShared(&g_cat_lock);
#else
    bd_catalog *cat = g_cat;
    if (cat) bd_catalog_cancel(cat);
#endif
}

/* Close the catalog, once Ctrl+C no longer reaches it. */
static void close_cat(bd_catalog *cat)
{
    if (!cat) return;
    if (cat == g_cat) set_cat(NULL);
    bd_catalog_close(cat);
}

/* Print the error, save a report file and say how to post it. */
/* why: NULL for the catalog's (or the open's) last error. */
static int die_why(bd_catalog *cat, const char *what, const char *why)
{
    clear_progress();
    if (!why) why = cat ? bd_catalog_error(cat) : bd_open_error();
    fprintf(stderr, "brodalf: %s: %s\n", what, why);
    char *line = malloc(strlen(what) + strlen(why) + 3);
    if (line) sprintf(line, "%s: %s", what, why);
    bd_applog("ERROR: %s", line ? line : what);
    char *report = bd_report_save(line ? line : what);
    if (report)
        fprintf(stderr, "An error report was saved to %s\n"
                        "To let the developers know, post it as a new issue at %s\n"
                        "(the report starts with step-by-step instructions).\n", report, bd_issues_url());
    free(report);
    free(line);
    if (cat) close_cat(cat);
    return 1;
}

static int die(bd_catalog *cat, const char *what)
{
    return die_why(cat, what, NULL);
}

/* The last save_catalog's status. */
static bd_status g_saved = BD_OK;

/* Save the catalog. A save the disk did not confirm (the catalog file
 * holds it, but a power cut soon could undo it) is made once more. */
static bd_status save_catalog(bd_catalog *cat)
{
    g_saved = bd_catalog_save(cat);
    if (g_saved == BD_ERR_NOT_CONFIRMED) g_saved = bd_catalog_save(cat);
    return g_saved;
}

static bd_status save_catalog_changes(bd_catalog *cat)
{
    g_saved = bd_catalog_save_changes(cat);
    if (g_saved == BD_ERR_NOT_CONFIRMED) g_saved = bd_catalog_save(cat);
    return g_saved;
}

/* A save the disk did not confirm (save_catalog gave BD_ERR_NOT_CONFIRMED):
 * what the command did is in the catalog file, so not what a save that
 * failed says. now: what that leaves, said in full, or NULL. The disk's,
 * not a fault in BRODALF: no error report. */
static int die_not_confirmed(bd_catalog *cat, const char *now)
{
    clear_progress();
    char line[2400];
    snprintf(line, sizeof(line), "the disk did not confirm the catalog's save: %s.%s%s%s A scan saves the catalog again.",
             bd_catalog_error(cat), now ? " " : "", now ? now : "", now ? "." : "");
    fprintf(stderr, "brodalf: %s\n", line);
    bd_applog("ERROR: %s", line);
    close_cat(cat);
    return 1;
}

/* A save_catalog that failed: what says what that leaves undone. One the
 * disk did not confirm reached the catalog file, so that is said instead. */
static int die_save(bd_catalog *cat, const char *what)
{
    if (g_saved == BD_ERR_NOT_CONFIRMED) return die_not_confirmed(cat, NULL);
    return die(cat, what);
}

/* A change of keys whose save failed: the catalog goes back to the keys
 * the file still has (snap, taken just before the change, then freed), so
 * nothing of the change is left to be saved by mistake, and it closes
 * unsaved. Says why the save failed, not anything about putting it back. */
static int die_keys_not_saved(bd_catalog *cat, bd_keys_snapshot *snap, const char *what)
{
    char why[1024];
    snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
    bd_catalog_keys_restore(cat, snap);
    bd_catalog_keys_free(snap);
    return die_why(cat, what, why);
}

/* A change of keys whose save the disk did not confirm (save_catalog gave
 * BD_ERR_NOT_CONFIRMED): the catalog file holds the new keys, so nothing
 * is put back, and what goes with them (a sheet, a key to note) is kept.
 * now: what the catalog file has now, said in full. */
static int die_keys_not_confirmed(bd_catalog *cat, bd_keys_snapshot *snap, const char *now)
{
    bd_catalog_keys_free(snap);
    return die_not_confirmed(cat, now);
}

/* A mistake in how the command was typed: say so, no report. */
static int refuse(bd_catalog *cat, const char *msg)
{
    clear_progress();
    fprintf(stderr, "brodalf: %s\n", msg);
    if (cat) close_cat(cat);
    return 1;
}

/* What failed: a name or path that is not there, a value that is not
 * right, a wrong passphrase are mistakes to say (exit 1, no report); the
 * rest is a fault, with a report. */
static int fail(bd_catalog *cat, bd_status s, const char *what)
{
    if (s == BD_ERR_NOT_FOUND || s == BD_ERR_INVALID || s == BD_ERR_EXISTS || s == BD_ERR_PASSPHRASE) {
        const char *why = cat ? bd_catalog_error(cat) : bd_open_error();
        char *msg = malloc(strlen(what) + strlen(why) + 3);
        if (msg) sprintf(msg, "%s: %s", what, why);
        int rc = refuse(cat, msg ? msg : why);
        free(msg);
        return rc;
    }
    return die(cat, what);
}

static int has_flag(int argc, char **argv, const char *name)
{
    for (int i = 0; i < argc; i++)
        if (strcmp(argv[i], name) == 0) return 1;
    return 0;
}

static const char *opt(int argc, char **argv, const char *name)
{
    for (int i = 0; i + 1 < argc; i++)
        if (strcmp(argv[i], name) == 0) return argv[i + 1];
    return NULL;
}

/* The options that take a value. */
static const char *const with_value[] = {"--drive", "--root", "--source", "--path", "--dest", "--location", "--days",
                                         "--add", "--set", "--accept", "--sheet", "--id", "--gone", "--limit", "--wiped",
                                         "--same"};
/* The options that take none. */
static const char *const no_value[] = {"--json", "--yes", "--all", "--bitrot", "--deleted", "--encrypt", "--hide-names",
                                       "--new", "--parallel", "--reset", "--shadow-copy", "--unread", "--plugged",
                                       "--accept-changes", "--recovery-key", "--take-in", "--keep-both", "--remove"};

static int is_option(const char *arg, const char *const *list, size_t n)
{
    for (size_t k = 0; k < n; k++)
        if (strcmp(arg, list[k]) == 0) return 1;
    return 0;
}

/* A mistyped option is refused, so it never quietly does nothing: 1 if
 * every option is known. */
static int options_known(int argc, char **argv)
{
    if (argc > 2 && strncmp(argv[2], "--", 2) == 0) {
        fprintf(stderr, "brodalf: the catalog comes first: brodalf-cli %s <catalog.brodalf> [arguments]\n", argv[1]);
        return 0;
    }
    for (int i = 3; i < argc; i++) {
        if (is_option(argv[i], with_value, sizeof(with_value) / sizeof(with_value[0]))) {
            if (i + 1 >= argc) {
                fprintf(stderr, "brodalf: %s needs a value after it\n", argv[i]);
                return 0;
            }
            i++;
            continue;
        }
        if (strncmp(argv[i], "--", 2) != 0 || is_option(argv[i], no_value, sizeof(no_value) / sizeof(no_value[0]))) continue;
        fprintf(stderr, "brodalf: unknown option %s (brodalf-cli help lists them)\n", argv[i]);
        return 0;
    }
    return 1;
}

/* The arguments that are not flags (or a flag's value), from index 3 on. */
static int positional(int argc, char **argv, const char **out, int cap)
{
    int n = 0;
    for (int i = 3; i < argc; i++) {
        int takes = 0;
        for (size_t k = 0; k < sizeof(with_value) / sizeof(with_value[0]); k++)
            if (strcmp(argv[i], with_value[k]) == 0) takes = 1;
        if (takes) { i++; continue; }
        if (strncmp(argv[i], "--", 2) == 0) continue;
        if (n < cap) out[n++] = argv[i];
    }
    return n;
}

/* A whole number, all of s ("12", "-3"): 1 and *out, or 0 for anything
 * else ("1GB", "abc", "1.5", "") so a mistake is never saved as some other
 * number (UX review D). */
static int parse_whole(const char *s, long long *out)
{
    if (!s || !*s) return 0;
    char *end = NULL;
    errno = 0;
    long long v = strtoll(s, &end, 10);
    if (end == s || *end || errno == ERANGE) return 0;
    *out = v;
    return 1;
}

/* Read a line from the terminal without echo. */
/* Ctrl+C (or the terminal closed, or a stop asked) while a question waits
 * for an answer ends the command at once: nothing more is done, nothing
 * is saved, and the catalog is let go (UX review 11). */
static void prompt_cancelled(void)
{
    fprintf(stderr, "\nbrodalf: cancelled\n");
    fflush(stderr);
    bd_catalog *c = g_cat;
    if (c) {
        set_cat(NULL);
        bd_catalog_close(c);
    }
    exit(130);
}

#ifndef _WIN32
static volatile sig_atomic_t g_prompt_cut;
static void on_prompt_signal(int sig)
{
    (void)sig;
    g_prompt_cut = 1;
}
#else
/* Ctrl+C at a prompt on Windows. Typed at the console, it ends the read
 * there and then; sent to the console another way (GenerateConsoleCtrlEvent,
 * as a script or a test does), it does not, so the console event (on its own
 * thread) ends the read the main thread waits in. g_at_prompt: 0 no read
 * waiting, 1 waiting, 2 being cancelled, 3 cancelled. The main thread takes
 * it back to 0 right after the read, before any other I/O, so the cancel can
 * only ever reach the read. g_read_back says the read has returned. */
static HANDLE g_main_thread;
static volatile LONG g_at_prompt, g_read_back;

static void prompt_wait_begin(void)
{
    InterlockedExchange(&g_read_back, 0);
    InterlockedExchange(&g_at_prompt, 1);
}

/* After the read: 1 if Ctrl+C cancelled it. */
static int prompt_wait_end(void)
{
    InterlockedExchange(&g_read_back, 1);
    if (InterlockedCompareExchange(&g_at_prompt, 0, 1) == 1) return 0;
    while (g_at_prompt != 3) Sleep(1);
    InterlockedExchange(&g_at_prompt, 0);
    return 1;
}

static int read_back_within(int ms)
{
    for (int i = 0; i < ms / 10 && !g_read_back; i++) Sleep(10);
    return g_read_back != 0;
}

/* From the console event: Ctrl+C while a read waits. TRUE if it was. A
 * read from a pipe or file is cancelled; one from the console is not, on
 * every Windows, so if it is still waiting, an Enter is put in the
 * console's input for it to return with (it is then taken as cancelled,
 * not as an answer). Should even that not end it, the command ends here. */
static BOOL prompt_wait_cancel(void)
{
    if (!g_main_thread || InterlockedCompareExchange(&g_at_prompt, 2, 1) != 1) return FALSE;
    CancelSynchronousIo(g_main_thread);
    if (!read_back_within(300)) {
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode, n = 0;
        if (GetConsoleMode(in, &mode)) {
            INPUT_RECORD r[2];
            memset(r, 0, sizeof(r));
            for (int i = 0; i < 2; i++) {
                r[i].EventType = KEY_EVENT;
                r[i].Event.KeyEvent.bKeyDown = i == 0;
                r[i].Event.KeyEvent.wRepeatCount = 1;
                r[i].Event.KeyEvent.wVirtualKeyCode = VK_RETURN;
                r[i].Event.KeyEvent.wVirtualScanCode = (WORD)MapVirtualKeyW(VK_RETURN, MAPVK_VK_TO_VSC);
                r[i].Event.KeyEvent.uChar.UnicodeChar = L'\r';
            }
            WriteConsoleInputW(in, r, 2, &n);
        }
        if (!read_back_within(3000)) {
            static const char said[] = "\nbrodalf: cancelled\n";
            WriteFile(GetStdHandle(STD_ERROR_HANDLE), said, (DWORD)sizeof(said) - 1, &n, NULL);
            ExitProcess(130);
        }
    }
    InterlockedExchange(&g_at_prompt, 3);
    return TRUE;
}
#endif

/* One line from the person at the terminal; NULL at the end of input. A
 * signal while it waits does not restart the read (prompt_cancelled). */
static char *prompt_read(char *buf, int cap)
{
#ifdef _WIN32
    /* At a console, no line is Ctrl+C (or Ctrl+Z): the person stops. */
    DWORD mode;
    int console = GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode);
    prompt_wait_begin();
    char *got = fgets(buf, cap, stdin);
    int cut = prompt_wait_end();
    if (cut || (!got && console)) prompt_cancelled();
    return got;
#else
    struct sigaction sa, o_int, o_term, o_hup;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_prompt_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* no SA_RESTART: the read returns */
    g_prompt_cut = 0;
    sigaction(SIGINT, &sa, &o_int);
    sigaction(SIGTERM, &sa, &o_term);
    sigaction(SIGHUP, &sa, &o_hup);
    char *got = fgets(buf, cap, stdin);
    sigaction(SIGINT, &o_int, NULL);
    sigaction(SIGTERM, &o_term, NULL);
    sigaction(SIGHUP, &o_hup, NULL);
    return g_prompt_cut ? NULL : got;
#endif
}

/* A secret typed at a terminal, or one line piped in. With no terminal
 * the prompt is not printed (a script or scheduled task has no one to read
 * it); with nothing piped in it gives -1 and the caller says what to set
 * (UX review 0.19.0, 5). */
static int read_secret(const char *prompt, char *buf, size_t cap)
{
    buf[0] = '\0';
    if (!isatty(fileno(stdin))) {
        if (!fgets(buf, (int)cap, stdin)) { buf[0] = '\0'; return -1; }
        buf[strcspn(buf, "\r\n")] = '\0';
        return buf[0] ? 0 : -1;
    }
    fprintf(stderr, "%s", prompt);
    fflush(stderr);
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    int console = GetConsoleMode(in, &mode);
    if (console) {
        SetConsoleMode(in, mode & ~(DWORD)ENABLE_ECHO_INPUT);
        wchar_t wbuf[512];
        DWORD n = 0;
        prompt_wait_begin();
        BOOL ok = ReadConsoleW(in, wbuf, 511, &n, NULL);
        int cut = prompt_wait_end();
        SetConsoleMode(in, mode);
        fputc('\n', stderr);
        /* Ctrl+C ends the read with nothing in it (not even Enter). */
        if (cut || !ok || n == 0) {
            SecureZeroMemory(wbuf, sizeof(wbuf));
            prompt_cancelled();
        }
        while (n > 0 && (wbuf[n - 1] == L'\n' || wbuf[n - 1] == L'\r')) n--;
        wbuf[n] = 0;
        int len = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, (int)cap, NULL, NULL);
        SecureZeroMemory(wbuf, sizeof(wbuf));
        return len > 0 ? 0 : -1;
    }
#else
    struct termios old, quiet_t;
    int tty = tcgetattr(STDIN_FILENO, &old) == 0;
    if (tty) {
        quiet_t = old;
        quiet_t.c_lflag &= ~(tcflag_t)ECHO;
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet_t);
    }
#endif
    char *got = prompt_read(buf, (int)cap);
#ifndef _WIN32
    if (tty) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
        fputc('\n', stderr);
    }
    if (g_prompt_cut) prompt_cancelled();
#endif
    if (!got) return -1;
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

/* Ask the person to type text back (a drive's name) before something that
 * matters. --yes skips it; without a terminal it is refused. */
static int confirm_typed(int argc, char **argv, const char *question, const char *expect)
{
    if (has_flag(argc, argv, "--yes")) return 1;
    if (!isatty(fileno(stdin))) {
        fprintf(stderr, "brodalf: %s\nAdd --yes to do it without a terminal.\n", question);
        return 0;
    }
    char buf[512];
    fprintf(stderr, "%s\nType \"%s\" to go ahead: ", question, expect);
    fflush(stderr);
    if (!prompt_read(buf, (int)sizeof(buf))) {
#ifndef _WIN32
        if (g_prompt_cut) prompt_cancelled();
#endif
        return 0;
    }
    buf[strcspn(buf, "\r\n")] = '\0';
    if (strcmp(buf, expect) != 0) { fprintf(stderr, "brodalf: nothing was changed\n"); return 0; }
    return 1;
}

/* An environment variable's value as UTF-8: 0 if it is set. On Windows it
 * is read as Unicode, so a passphrase with any letters matches the one
 * typed in the window (the narrow environment is in the ANSI code page). */
static int env_secret(const char *name, char *buf, size_t cap)
{
    buf[0] = '\0';
#ifdef _WIN32
    wchar_t wname[64];
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 64)) return -1;
    const wchar_t *w = _wgetenv(wname);
    if (!w) return -1;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)cap, NULL, NULL) <= 0) { buf[0] = '\0'; return -1; }
    return 0;
#else
    const char *v = getenv(name);
    if (!v) return -1;
    snprintf(buf, cap, "%s", v);
    return 0;
#endif
}

static int env_set(const char *name)
{
    char buf[512];
    int set = env_secret(name, buf, sizeof(buf)) == 0;
    memset(buf, 0, sizeof(buf));
    return set;
}

/* --recovery-key: unlock with the recovery key instead of the passphrase. */
static int g_recovery;

/* What to do when a secret was needed and none came: one message for
 * every command (UX review 0.19.0, 5). */
static void no_secret_given(const char *what, const char *env)
{
    if (isatty(fileno(stdin)))
        fprintf(stderr, "brodalf: no %s was given: type it when asked, or set %s\n", what, env);
    else
        fprintf(stderr, "brodalf: this needs the %s, and there is no terminal to ask for it on: set %s\n"
                        "(for a script or scheduled task), or run the command in a terminal\n", what, env);
}

static int get_passphrase(char *buf, size_t cap)
{
    if (env_secret("BRODALF_PASSPHRASE", buf, cap) == 0) return 0;
    if (read_secret("Passphrase: ", buf, cap) == 0) return 0;
    no_secret_given("passphrase", "BRODALF_PASSPHRASE");
    return -1;
}

/* The recovery key, asked for (never taken from the command line itself). */
static int get_recovery_key(char *buf, size_t cap)
{
    if (env_secret("BRODALF_RECOVERY_KEY", buf, cap) == 0) return 0;
    if (read_secret("Recovery key: ", buf, cap) == 0) return 0;
    no_secret_given("recovery key", "BRODALF_RECOVERY_KEY");
    return -1;
}

/* A passphrase or recovery key can be had: from the environment, or asked
 * for on a terminal. Without either (a scheduled task), a backup does what
 * needs neither. */
static int secret_at_hand(void)
{
    return env_set(g_recovery ? "BRODALF_RECOVERY_KEY" : "BRODALF_PASSPHRASE") || isatty(fileno(stdin));
}

static int get_new_passphrase(char *buf, size_t cap)
{
    if (env_secret("BRODALF_NEW_PASSPHRASE", buf, cap) == 0) return 0;
    if (!isatty(fileno(stdin))) {
        memset(buf, 0, cap);
        fprintf(stderr, "brodalf: this needs a new passphrase, and there is no terminal to ask for it on: set\n"
                        "BRODALF_NEW_PASSPHRASE (for a script), or run the command in a terminal\n");
        return -1;
    }
    char again[512];
    if (read_secret("New passphrase (at least 8 characters): ", buf, cap) != 0) {
        no_secret_given("new passphrase", "BRODALF_NEW_PASSPHRASE");
        return -1;
    }
    /* Too short is said at once, not after typing it twice (UX review 0.19.0, 35a). */
    if (strlen(buf) < 8) {
        memset(buf, 0, cap);
        fprintf(stderr, "brodalf: a passphrase needs at least 8 characters; nothing was changed\n");
        return -1;
    }
    if (read_secret("Type it again: ", again, sizeof(again)) != 0) {
        memset(buf, 0, cap);
        no_secret_given("new passphrase", "BRODALF_NEW_PASSPHRASE");
        return -1;
    }
    int same = strcmp(buf, again) == 0;
    memset(again, 0, sizeof(again));
    if (!same) { fprintf(stderr, "brodalf: the passphrases do not match\n"); return -1; }
    fprintf(stderr, "Write it down somewhere safe. Without it, encrypted copies cannot be read.\n");
    return 0;
}

static int g_setting_passphrase; /* the passphrase command: it says the rest itself */

/* The first passphrase was just set: the moment to make a recovery key, the
 * second way to unlock it if the passphrase is forgotten. */
static void suggest_recovery_key(bd_catalog *cat)
{
    if (bd_catalog_has_recovery_key(cat)) return;
    fprintf(msg_out(), "%s", CATT("If the passphrase is ever forgotten, a recovery key is the only other way in. Make one now and\n"
                                  "print its sheet:  brodalf-cli recovery-key <catalog> --sheet recovery-sheet.html\n"));
}

static void said_recovery_key(void)
{
    if (g_setting_passphrase) return;
    fprintf(msg_out(), "%s", CATT("unlocked with the recovery key; if the passphrase is forgotten, set a new one:\n"
                       "  brodalf-cli passphrase <catalog> --recovery-key\n"));
}

/* Unlock the catalog if it has a passphrase and is locked: with the
 * passphrase, or with --recovery-key the recovery key. 0 on success. */
static int ensure_unlocked(bd_catalog *cat)
{
    if (!bd_catalog_has_passphrase(cat) || bd_catalog_is_unlocked(cat)) return 0;
    char secret[512];
    bd_status s;
    if (g_recovery) {
        if (!bd_catalog_has_recovery_key(cat)) {
            fprintf(stderr, "brodalf: this catalog has no recovery key; unlock it with the passphrase\n");
            return -1;
        }
        if (get_recovery_key(secret, sizeof(secret)) != 0) return -1;
        s = bd_catalog_unlock_recovery(cat, secret);
    } else {
        if (get_passphrase(secret, sizeof(secret)) != 0) return -1;
        s = bd_catalog_unlock(cat, secret);
    }
    memset(secret, 0, sizeof(secret));
    if (s != BD_OK) { fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat)); return -1; }
    if (g_recovery) said_recovery_key();
    return 0;
}

/* ---- Looking things up ---------------------------------------------------- */

/* The name of the root the last source_id_by_name found, for what is said
 * about it when it was given by its folder. */
static char g_root_name[512];

typedef struct { const char *name; int64_t id; } find_source_ctx;

static int find_source_cb(void *ctx, const bd_source_info *info)
{
    find_source_ctx *f = ctx;
    if (strcmp(info->name, f->name) == 0) { f->id = info->source_id; return 1; }
    return 0;
}

static int name_of_source_cb(void *ctx, const bd_source_info *info)
{
    find_source_ctx *f = ctx;
    if (info->source_id != f->id) return 0;
    snprintf(g_root_name, sizeof(g_root_name), "%s", info->name);
    return 1;
}

/* A root by its name, or by its folder (UX review B12). */
static int64_t source_id_by_name(bd_catalog *cat, const char *name)
{
    find_source_ctx f = {name, 0};
    bd_list_sources(cat, find_source_cb, &f);
    snprintf(g_root_name, sizeof(g_root_name), "%s", name);
    if (!f.id && (strchr(name, '/') || strchr(name, '\\'))) {
        f.id = bd_source_at(cat, name);
        if (f.id) {
            find_source_ctx g = {NULL, f.id};
            bd_list_sources(cat, name_of_source_cb, &g);
        }
    }
    if (!f.id) {
        if (strchr(name, '/') || strchr(name, '\\'))
            fprintf(stderr, "brodalf: no backup root is named \"%s\" or has that folder (roots lists them, with their names\n"
                            "and folders; root-move takes the root's name, then its new folder)\n", name);
        else fprintf(stderr, "brodalf: no backup root named \"%s\" (roots lists them)\n", name);
    }
    return f.id;
}

/* source_id_by_name for a command's argument: given by its folder, the
 * argument becomes the root's name for what is said after. */
static int64_t root_arg(bd_catalog *cat, const char **arg)
{
    int64_t id = source_id_by_name(cat, *arg);
    if (id) *arg = g_root_name;
    return id;
}

typedef struct { const char *arg; size_t best; } root_prefix_ctx;

static int root_prefix_cb(void *ctx, const bd_source_info *info)
{
    root_prefix_ctx *r = ctx;
    size_t n = strlen(info->name);
    if (n && n > r->best && strncmp(r->arg, info->name, n) == 0 && (r->arg[n] == '/' || r->arg[n] == '\\') && r->arg[n + 1])
        r->best = n;
    return 0;
}

/* ROOT/PATH as one argument, as deleted, search, check and the other lists
 * print a file, where a command takes the root and the path apart: split at
 * the end of the longest root name it starts with. pos has room for one
 * more. The new count (UX review D). */
static int split_root_path(bd_catalog *cat, const char **pos, int npos)
{
    if (npos < 1) return npos;
    find_source_ctx f = {pos[0], 0};
    bd_list_sources(cat, find_source_cb, &f);
    if (f.id) return npos; /* a root's own name */
    root_prefix_ctx r = {pos[0], 0};
    bd_list_sources(cat, root_prefix_cb, &r);
    if (!r.best) return npos;
    char *root = malloc(r.best + 1);
    if (!root) return npos;
    memcpy(root, pos[0], r.best);
    root[r.best] = '\0';
    const char *rest = pos[0] + r.best + 1;
    for (int i = npos; i > 1; i--) pos[i] = pos[i - 1];
    pos[0] = root; /* kept until the command ends */
    pos[1] = rest;
    return npos + 1;
}

/* A root's name and folder by its id. */
typedef struct { int64_t id; int found; char name[512]; char path[4096]; } root_by_id;

static int root_by_id_cb(void *ctx, const bd_source_info *info)
{
    root_by_id *r = ctx;
    if (info->source_id != r->id) return 0;
    r->found = 1;
    snprintf(r->name, sizeof(r->name), "%s", info->name ? info->name : "");
    snprintf(r->path, sizeof(r->path), "%s", info->path ? info->path : "");
    return 1;
}

/* Add each folder as a backup root and say where it is kept (always as a
 * full path), or that it is a root already: the same folder, reached any
 * way. 0, or the exit code. */
static int count_root(void *ctx, int64_t source_id, const char *path)
{
    (void)source_id;
    (void)path;
    (*(int *)ctx)++;
    return 0;
}

static int add_roots(bd_catalog *cat, const char **folders, int n, int take_in)
{
    for (int i = 0; i < n; i++) {
        int64_t id;
        int is_new = 0;
        int inside = 0;
        bd_roots_inside(cat, folders[i], count_root, &inside);
        bd_status s;
        if (take_in && inside > 0) {
            /* The roots inside it become part of it, in the catalog only:
             * their copies keep their places, so nothing is copied again. */
            s = bd_source_add_holding(cat, folders[i], &id);
            is_new = s == BD_OK;
            if (s == BD_OK && !g_json)
                fprintf(msg_out(), "%d backup root%s inside it %s part of it now; nothing is copied again\n", inside,
                        inside == 1 ? "" : "s", inside == 1 ? "is" : "are");
        } else {
            s = bd_source_add_ex(cat, folders[i], &id, &is_new);
        }
        if (s == BD_ERR_EXISTS || s == BD_ERR_NOT_FOUND || s == BD_ERR_INVALID) {
            /* Not a fault: this folder cannot be a root (it is not a
             * folder, a link, or inside a root or holding one). */
            const char *why = bd_catalog_error(cat);
            const char *hint = !take_in && inside > 0
                                   ? ". Or add it with --take-in: the backup roots inside it become part of it, and"
                                     " nothing is copied again"
                                   : "";
            char *msg = malloc(strlen(why) + strlen(hint) + 32);
            if (msg) sprintf(msg, "cannot add the folder: %s%s", why, hint);
            int rc = refuse(cat, msg ? msg : why);
            free(msg);
            return rc;
        }
        if (s != BD_OK) return die(cat, "cannot add the folder");
        root_by_id r = {0};
        r.id = id;
        bd_list_sources(cat, root_by_id_cb, &r);
        if (!r.found)
            fprintf(msg_out(), "backing up %s\n", folders[i]);
        else if (is_new)
            fprintf(msg_out(), "backing up %s\n", r.path);
        else
            fprintf(msg_out(), "%s is already backed up, as the backup root %s (%s)\n", folders[i], r.name, r.path);
    }
    return 0;
}

/* --root NAME (or the older --source NAME): 0 for every root, -1 if unknown. */
static int64_t root_opt(bd_catalog *cat, int argc, char **argv)
{
    const char *name = opt(argc, argv, "--root");
    if (!name) name = opt(argc, argv, "--source");
    if (!name) return 0;
    int64_t id = source_id_by_name(cat, name);
    return id ? id : -1;
}

typedef struct { int64_t id; char label[256]; } label_ctx;

static int label_cb(void *ctx, const bd_media_info *m)
{
    label_ctx *l = ctx;
    if (m->media_id != l->id) return 0;
    snprintf(l->label, sizeof(l->label), "%s", m->label);
    return 1;
}

static const char *label_of(bd_catalog *cat, int64_t id)
{
    static label_ctx l;
    l.id = id;
    l.label[0] = '\0';
    bd_list_media(cat, label_cb, &l);
    return l.label;
}

/* --id: the drive meant, by its ID (drives shows it when two drives share a
 * name, and drives --json always), for when its name is not enough. */
static int64_t g_drive_id;

typedef struct { const char *label; int64_t id; int n; int want_named; } find_media_ctx;

static int find_any_media_cb(void *ctx, const bd_media_info *info)
{
    find_media_ctx *f = ctx;
    if (strcmp(info->label, f->label) != 0) return 0;
    if (f->n++ == 0) f->id = info->media_id;
    if (g_drive_id && info->media_id == g_drive_id) f->want_named = 1;
    return 0;
}

static void format_day(int64_t ms, char *out, size_t cap);

/* One of the drives that share a name, as a line to pick it by. */
static int print_namesake(void *ctx, const bd_media_info *m)
{
    if (strcmp(m->label, (const char *)ctx) != 0) return 0;
    char seen[32];
    format_day(m->last_seen_ms, seen, sizeof(seen));
    fprintf(stderr, "  --id %lld: last plugged in %s%s%s%s%s, %lld copies%s\n", (long long)m->media_id,
            m->last_seen_ms > 0 ? seen : "never", m->last_root && m->last_root[0] ? " at " : "", m->last_root ? m->last_root : "",
            m->location && m->location[0] ? ", kept in " : "", m->location ? m->location : "", (long long)m->copies,
            m->lost_ms ? ", marked lost or broken" : "");
    return 0;
}

/* The drive named label (0 if none, said). With --id, the drive of that ID,
 * which must have that name. Two drives may share a name from before names
 * had to differ: a command that changes a drive (strict) is then refused
 * until --id says which; one that only shows it takes the first. */
static int64_t media_pick(bd_catalog *cat, const char *label, int strict)
{
    find_media_ctx f = {label, 0, 0, 0};
    bd_list_media(cat, find_any_media_cb, &f);
    if (g_drive_id) {
        if (f.want_named) return g_drive_id;
        fprintf(stderr, "brodalf: no drive called \"%s\" has ID %lld (drives shows each drive's name, and drives --json its ID)\n",
                label, (long long)g_drive_id);
        return 0;
    }
    if (!f.id && path_exists(label)) {
        /* The folder a drive is plugged in at, as the commands that use a
         * drive's files take it: that drive (UX review D). */
        int64_t id = 0;
        if (bd_media_connect(cat, label, &id, NULL, NULL) == BD_OK && id > 0) return id;
        fprintf(stderr, "brodalf: %s is not a backup drive of this catalog; give a drive's name (drives lists them)\n"
                        "or the folder one is plugged in at\n", label);
        return 0;
    }
    if (!f.id) {
        fprintf(stderr, "brodalf: no drive named \"%s\" (drives lists them; the folder a drive is plugged in at works too)\n", label);
        return 0;
    }
    if (f.n > 1 && strict) {
        fprintf(stderr, "brodalf: %d drives are called \"%s\", so nothing was changed. Say which one with --id:\n", f.n, label);
        bd_list_media(cat, print_namesake, (void *)label);
        fprintf(stderr, CATF("To tell them apart from now on, rename one: drive-rename <catalog> \"%s\" <new name> --id ID\n"), label);
        return 0;
    }
    if (f.n > 1)
        fprintf(stderr, CATF("brodalf: %d drives are called \"%s\": this is about the first one that drives lists. Give --id ID\n"
                        "for another one (drives shows their IDs), or rename one: drive-rename <catalog> \"%s\" <new name> --id ID\n"),
                f.n, label, label);
    return f.id;
}

/* A drive by its name, for a command that only shows it. */
static int64_t media_id_by_label(bd_catalog *cat, const char *label)
{
    return media_pick(cat, label, 0);
}

/* A drive by its name, for a command that changes it. */
static int64_t media_id_to_change(bd_catalog *cat, const char *label)
{
    return media_pick(cat, label, 1);
}

/* How many drives and extra places are called label. */
static int label_count(bd_catalog *cat, const char *label)
{
    find_media_ctx f = {label, 0, 0, 0};
    bd_list_media(cat, find_any_media_cb, &f);
    return f.n;
}

static void format_day(int64_t ms, char *out, size_t cap)
{
    time_t t = (time_t)(ms / 1000);
    struct tm *tm = localtime(&t);
    if (!tm || !strftime(out, cap, "%Y-%m-%d %H:%M", tm)) snprintf(out, cap, "?");
}

typedef struct { int64_t id; char label[256]; int64_t last_seen_ms, total_bytes, copies; int encrypted, secondary, lost, found; } wiped_ctx;

static int wiped_cb(void *ctx, const bd_media_info *m)
{
    wiped_ctx *w = ctx;
    if (m->media_id != w->id) return 0;
    snprintf(w->label, sizeof(w->label), "%s", m->label);
    w->last_seen_ms = m->last_seen_ms;
    w->total_bytes = m->total_bytes;
    w->copies = m->copies;
    w->encrypted = m->encrypted;
    w->secondary = m->secondary;
    w->lost = m->lost_ms > 0;
    w->found = 1;
    return 1;
}

/* Before the disk at root is set up as a new drive: the known drives it
 * may be, wiped (bd_media_maybe_erased). With a terminal the person types
 * the one it is (that is the yes to mark its copies missing) or nothing
 * for a new drive; without one nothing is set up until --wiped or --new
 * says which. 0 to go on (*wiped the drive picked, or 0), 1 to stop. */
static int ask_maybe_erased(bd_catalog *cat, const char *root, const char *label, int64_t *wiped)
{
    *wiped = 0;
    int64_t ids[5], hw_id = 0;
    int n = bd_media_maybe_erased(cat, root, label, ids, 5);
    if (n <= 0) return 0;
    if (n > 5) n = 5;
    if (bd_media_match_disk(cat, root, &hw_id) != BD_OK) hw_id = 0;
    wiped_ctx w[5];
    fprintf(stderr, "The disk at %s has no BRODALF folder. It may be one of these drives, reformatted or erased:\n", root);
    for (int i = 0; i < n; i++) {
        memset(&w[i], 0, sizeof(w[i]));
        w[i].id = ids[i];
        bd_list_media(cat, wiped_cb, &w[i]);
        char seen[32], size[32] = "";
        format_day(w[i].last_seen_ms, seen, sizeof(seen));
        if (w[i].total_bytes > 0) human_bytes(w[i].total_bytes, size, sizeof(size));
        char id_s[40] = "";
        if (label_count(cat, w[i].label) > 1) snprintf(id_s, sizeof(id_s), " (ID %lld)", (long long)ids[i]);
        fprintf(stderr, "  \"%s\"%s%s%s, last plugged in %s, %lld copies%s\n", w[i].label, id_s, size[0] ? ", " : "", size,
                w[i].last_seen_ms > 0 ? seen : "never", (long long)w[i].copies,
                ids[i] == hw_id ? " (the same model, serial number and size as this disk)" : "");
    }
    fprintf(stderr, "If it is, the copies recorded on it are gone but still count toward the copies you want.\n");
    if (!isatty(fileno(stdin))) {
        fprintf(stderr, "brodalf: nothing was set up. Add --wiped NAME --yes if the disk is that drive, wiped (its copies are\n"
                        "marked missing and it is backed up to again as that drive), or --new to set it up as a new drive.\n"
                        "Where two drives share the name, add --id with the ID of the one it is.\n");
        return 1;
    }
    char buf[512];
    fprintf(stderr, "Type the name of the drive it is, to mark its copies missing and back up to it again as that drive,\n"
                    "or press Enter to set it up as a new drive: ");
    fflush(stderr);
    if (!prompt_read(buf, (int)sizeof(buf))) {
#ifndef _WIN32
        if (g_prompt_cut) prompt_cancelled();
#endif
        return 1;
    }
    buf[strcspn(buf, "\r\n")] = '\0';
    if (!buf[0]) return 0;
    if (label_count(cat, buf) > 1) {
        fprintf(stderr, "brodalf: more than one drive is called \"%s\"; nothing was set up. Run it again with\n"
                        "--wiped \"%s\" --id ID, with the ID of the one it is.\n", buf, buf);
        return 1;
    }
    for (int i = 0; i < n; i++)
        if (strcmp(buf, w[i].label) == 0) { *wiped = ids[i]; return 0; }
    fprintf(stderr, "brodalf: \"%s\" is not one of them; nothing was set up\n", buf);
    return 1;
}

static void print_when(const char *what, int64_t ms)
{
    char when[32];
    format_day(ms, when, sizeof(when));
    printf("%s%s", what, when);
}

/* What the drive's newest copy of the database says next to the open
 * database: a later revision (the open one may be an older copy, for
 * example recovered from a drive that missed the last backups), or two
 * copies of it used separately. Said only; nothing changes. */
static void note_drive_database(bd_catalog *cat, int64_t id, const char *target)
{
    bd_drive_catalog dc;
    if (bd_media_catalog_compare(cat, id, &dc) != BD_OK) return;
    char written[32], saved[32];
    format_day(dc.written_ms, written, sizeof(written));
    format_day(dc.open_saved_ms, saved, sizeof(saved));
    if (dc.other_copy)
        fprintf(msg_out(), "note: drive \"%s\" has a copy of this database that the open one did not save: revision %lld, "
                           "written %s; the open one is revision %lld, saved %s. Another copy of this database was used and "
                           "backed up to that drive, and backups made with it are only in the drive's copy. To use that copy "
                           "instead: brodalf-cli recover %s <new catalog>\n",
                label_of(cat, id), (long long)dc.revision, written, (long long)dc.open_revision, dc.open_saved_ms ? saved : "?",
                target);
    else if (dc.newer)
        fprintf(msg_out(), "note: drive \"%s\" has a newer copy of this database: revision %lld, written %s; the open one is "
                           "revision %lld, saved %s. If the open one is an older copy, recover from the drive instead: "
                           "brodalf-cli recover %s <new catalog>\n",
                label_of(cat, id), (long long)dc.revision, written, (long long)dc.open_revision, dc.open_saved_ms ? saved : "?",
                target);
    if (dc.separate)
        fprintf(msg_out(), "note: drive \"%s\" holds two different copies of this database at revision %lld: two copies of it "
                           "were used separately, and each holds backups the other does not know of. Both stay on the drive.\n",
                label_of(cat, id), (long long)dc.revision);
    free(dc.path);
}

/* Connect a drive by its root. Nothing on it is read but its BRODALF.media
 * file and the names of the database copies beside it. */
/* A drive whose ID turned up on another disk: is it a clone? Its copies
 * count again once a check reads every copy on it. */
static void note_drive_suspect(bd_catalog *cat, int64_t id, const char *target)
{
    char *other = NULL;
    int why = bd_media_suspect(cat, id, NULL, &other);
    if (why == 1)
        fprintf(msg_out(), CATF("note: drive \"%s\" is also plugged in at %s: one of the two disks is most likely a copy of the "
                           "other, made by cloning it. Its copies do not count until a check reads every copy on it: unplug the "
                           "one you do not keep as \"%s\", then run brodalf-cli check <catalog> %s\n"),
                label_of(cat, id), other ? other : "?", label_of(cat, id), target);
    else if (why == 2)
        fprintf(msg_out(), CATF("note: drive \"%s\" is on a different disk than before: is it a copy made by cloning it, or the "
                           "same disk in another case? Its copies do not count until a check reads every copy on it: "
                           "brodalf-cli check <catalog> %s\n"),
                label_of(cat, id), target);
    free(other);
}

/* connect_target: the drive could not be used because BitLocker keeps it
 * locked (the error says so, and which drive it most likely is). */
static int g_target_locked;
/* ... or because its drive ID file is damaged (set it up again). */
static int g_target_damaged;

/* ... or, when no drive ID was found there, what is there instead. */
enum { TARGET_NOT_THERE = 1, TARGET_A_NAME, TARGET_OURS_NO_ID, TARGET_OTHER_CATALOG, TARGET_PLAIN };
static int g_target_kind;
static char g_target_what[1600];

typedef struct {
    const char *ours;
    int other;
} other_copies;

static int other_copy_cb(void *ctx, const bd_catalog_copy_info *info)
{
    other_copies *o = ctx;
    if (strcmp(info->catalog_id, o->ours) != 0) o->other = 1;
    return 0;
}

typedef struct {
    const char *label;
    char seen[1024];
    int n;
} seen_at;

static int seen_at_cb(void *ctx, const bd_media_info *m)
{
    seen_at *a = ctx;
    if (strcmp(m->label, a->label) == 0) {
        a->n++;
        snprintf(a->seen, sizeof(a->seen), "%s", m->last_root ? m->last_root : "");
    }
    return 0;
}

/* No drive ID of this catalog at target: say what is there, so the person
 * knows what to do (UX review 11). Only a folder that is not there is for
 * trying again later; the rest are mistakes to put right. */
static void target_classify(bd_catalog *cat, const char *target)
{
    g_target_what[0] = 0;
    if (!path_exists(target)) {
        seen_at a;
        memset(&a, 0, sizeof(a));
        a.label = target;
        bd_list_media(cat, seen_at_cb, &a);
        if (a.n) {
            g_target_kind = TARGET_A_NAME;
            snprintf(g_target_what, sizeof(g_target_what),
                     "\"%s\" is the name of a drive; give the folder it is plugged in at%s%s%s; nothing was done", target,
                     a.seen[0] ? " (it was last seen at " : "", a.seen, a.seen[0] ? ")" : "");
        } else {
            g_target_kind = TARGET_NOT_THERE;
            snprintf(g_target_what, sizeof(g_target_what), "%s is not there: nothing was done (is the drive plugged in?)", target);
        }
        return;
    }
    char *folder = catalog_folder(cat, target);
    int ours = folder && path_exists(folder);
    free(folder);
    if (ours) {
        g_target_kind = TARGET_OURS_NO_ID;
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s holds this catalog's BRODALF folder but no drive ID file, so it cannot be told which drive it is;\n"
                 "nothing was done. Set it up again with  brodalf-cli drive <catalog> %s <name>  and --same NAME if it is\n"
                 "that drive with its copies still on it, or --new to set it up as a new drive"),
                 target, target);
        return;
    }
    other_copies o = {bd_catalog_uuid(cat), 0};
    bd_find_catalog_copies(target, other_copy_cb, &o);
    if (o.other) {
        g_target_kind = TARGET_OTHER_CATALOG;
        snprintf(g_target_what, sizeof(g_target_what),
                 "%s is a backup drive of another catalog, not of this one; nothing was done", target);
        return;
    }
    g_target_kind = TARGET_PLAIN;
    snprintf(g_target_what, sizeof(g_target_what),
             CATF("%s is not a backup drive of this catalog; nothing was done. To make it one:  brodalf-cli drive <catalog> %s <name>"),
             target, target);
}

/* What follows the error when the drive named could not be used. */
static const char *target_refused_tail(void)
{
    if (g_target_locked) return "; nothing was done";
    if (g_target_damaged)
        return CATT("; nothing was done. To set it up again: brodalf-cli drive <catalog> <drive> <label> --new, --same NAME"
               " if it is that drive with its copies still on it, or --wiped NAME if it is that drive wiped");
    return ": nothing was done (is the drive plugged in?)";
}

static void tell_drive_needs_check(bd_catalog *cat, int64_t id, const char *target);
static void tell_drive_does_not_count(bd_catalog *cat, int64_t id);

static bd_status connect_target(bd_catalog *cat, const char *target, int64_t *id)
{
    bd_status s = bd_media_connect(cat, target, id, log_line, NULL);
    g_target_locked = s != BD_OK && bd_media_locked(cat, target, NULL);
    g_target_damaged = s != BD_OK && !g_target_locked && bd_media_id_damaged(cat, target) == 1;
    g_target_kind = 0;
    if (s == BD_ERR_NOT_FOUND && !g_target_locked && !g_target_damaged) target_classify(cat, target);
    if (s == BD_OK) note_drive_database(cat, *id, target);
    if (s == BD_OK) note_drive_suspect(cat, *id, target);
    if (s == BD_OK) tell_drive_needs_check(cat, *id, target);
    if (s == BD_OK) tell_drive_does_not_count(cat, *id);
    return s;
}

static int connect_drives(bd_catalog *cat, int argc, char **argv)
{
    for (int i = 0; i + 1 < argc; i++) {
        if (strcmp(argv[i], "--drive") != 0) continue;
        int64_t id;
        if (connect_target(cat, argv[i + 1], &id) != BD_OK) {
            fprintf(stderr, "brodalf: %s\n", g_target_kind ? g_target_what : bd_catalog_error(cat));
            if (bd_media_id_damaged(cat, argv[i + 1]) == 1)
                fprintf(stderr, CATF("To set it up again: brodalf-cli drive <catalog> %s <label> --new, --same NAME if it is that\n"
                                "drive with its copies still on it (they keep counting), or --wiped NAME if it is that drive\n"
                                "wiped (its copies are marked missing).\n"), argv[i + 1]);
            return -1;
        }
        fprintf(msg_out(), "connected %s as \"%s\"\n", argv[i + 1], label_of(cat, id));
    }
    return 0;
}

/* After a new passphrase or recovery key: a copy of the database with it on
 * each drive given with --drive, so a recovery from it takes the new one.
 * Returns how many could not take one. */
typedef struct { int64_t ids[64]; int n; } drive_ids;

static int connected_drive_id_cb(void *ctx, const bd_media_info *m)
{
    drive_ids *d = ctx;
    if (m->connected && strcmp(m->kind, "drive") == 0 && d->n < 64) d->ids[d->n++] = m->media_id;
    return 0;
}

static int copy_db_to_drives(bd_catalog *cat, const char *with, int *copied)
{
    drive_ids d;
    d.n = 0;
    *copied = 0;
    bd_list_media(cat, connected_drive_id_cb, &d);
    int failed = 0;
    for (int i = 0; i < d.n; i++) {
        if (bd_catalog_copy_to_media(cat, d.ids[i]) == BD_OK) {
            ++*copied;
            fprintf(msg_out(), "wrote a copy of the database with %s to \"%s\"\n", with, label_of(cat, d.ids[i]));
        } else {
            failed++;
            fprintf(stderr, "brodalf: could not write a copy of the database to \"%s\": %s\n", label_of(cat, d.ids[i]),
                    bd_catalog_error(cat));
        }
    }
    return failed;
}

/* What a drive marked lost or broken takes from the older versions and
 * deleted files it held, which no backup copies again; "" when none. */
typedef struct { char *out; size_t cap; int n; } impact_names;

static int impact_drive_cb(void *ctx, int64_t media_id, const char *label, int64_t items)
{
    (void)media_id;
    impact_names *in = ctx;
    size_t len = strlen(in->out);
    snprintf(in->out + len, in->cap - len, "%s\"%s\" (%lld)", in->n++ ? ", " : "", label, (long long)items);
    return in->n >= 8;
}

static void lost_impact_line(bd_catalog *cat, int64_t id, bd_lost_impact *li, char *out, size_t cap)
{
    char names[600] = "";
    impact_names in = {names, sizeof(names), 0};
    out[0] = '\0';
    if (bd_media_lost_impact(cat, id, li, impact_drive_cb, &in) != BD_OK || !(li->old_versions + li->deleted)) return;
    int64_t shrt = li->old_versions_short + li->deleted_short, none = li->old_versions_none + li->deleted_none;
    snprintf(out, cap, "It also holds %lld older version%s and %lld deleted file%s. A backup copies only the current versions\n"
                       "of files still in their folders, so these are never backed up again: without it, each has one copy\n"
                       "fewer; %lld %s then short of the %d copies you want, and %lld %s no copy left. %s%s",
             (long long)li->old_versions, li->old_versions == 1 ? "" : "s", (long long)li->deleted, li->deleted == 1 ? "" : "s",
             (long long)shrt, shrt == 1 ? "is" : "are", li->copies_wanted, (long long)none, none == 1 ? "has" : "have",
             in.n ? "What is left of them is on: " : "No other drive holds any of them.", names);
    if (in.n && strlen(out) + 2 < cap) strcat(out, ".");
}

/* Ctrl+C, and on POSIX a stop asked (SIGTERM) or the terminal closed
 * (SIGHUP): the running job stops between files and what it finished is
 * saved. With no catalog open there is nothing to save, so the stop is
 * done the usual way. */
static void on_interrupt(int sig)
{
#ifdef _WIN32
    /* The C library's console handler takes Ctrl+C before ours (it was set
     * later), so a read waiting at a prompt is ended from here too. */
    if (sig == SIGINT && prompt_wait_cancel()) {
        signal(sig, on_interrupt);
        return;
    }
#endif
    if (sig != SIGINT && !g_cat) {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    cancel_cat();
    signal(sig, on_interrupt);
}

#ifdef _WIN32
/* Ctrl+Break, the console window closed, logging off or shutting down: as
 * Ctrl+C, the running job is asked to stop between files and what it
 * finished is saved by the usual way out. For the last three Windows ends
 * the process as soon as this returns (or once its own wait is over), so
 * this waits for run() to be done: saved, the catalog closed. Before a
 * catalog is open, Windows does as it always did. */
static volatile LONG g_catalog_open;
static HANDLE g_run_done;

static BOOL WINAPI on_console_event(DWORD type)
{
    if (type == CTRL_C_EVENT && prompt_wait_cancel()) return TRUE; /* at a prompt: it ends the command */
    if (type == CTRL_C_EVENT || !g_catalog_open) return FALSE;      /* Ctrl+C: on_interrupt */
    cancel_cat();
    if (type != CTRL_BREAK_EVENT && g_run_done) WaitForSingleObject(g_run_done, INFINITE);
    return TRUE;
}
#endif

/* A job a power cut or a crash cut short is said as the catalog opens
 * (tell_opened), and forgotten (forget_cut) once a command that changes the
 * catalog has saved what it did: never by one that only reads, nor with
 * --json, whose reader (a program) may show the person nothing. Until then
 * every command says it again. */
static int g_cut_told;

static void forget_cut(bd_catalog *cat)
{
    if (g_cut_told && !g_json) bd_catalog_job_cut_seen(cat);
    g_cut_told = 0;
}

/* A job stopped by Ctrl+C: keep what it finished. */
static int stopped(bd_catalog *cat, const char *what)
{
    clear_progress();
    set_cat(NULL);
    if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
    forget_cut(cat);
    fprintf(msg_out(), "%s stopped; what it finished is kept\n", what);
    if (g_json) { J_OBJ(NULL); j_bool("stopped", 1); J_END(); }
    close_cat(cat);
    return 3;
}

/* A drive was unplugged or stopped answering during a job: what the job
 * finished is kept and nothing on the drive was taken for missing. Not a
 * fault in BRODALF, so no error report. */
static int drive_gone(bd_catalog *cat)
{
    clear_progress();
    fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
    bd_applog("%s", bd_catalog_error(cat));
    if (g_json) { J_OBJ(NULL); j_bool("drive_gone", 1); J_END(); }
    set_cat(NULL);
    if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
    forget_cut(cat);
    close_cat(cat);
    return 1;
}

/* Not possible now, so nothing was done (a drive not plugged in, the
 * catalog open elsewhere): not a fault, so no error report. Exit 4: a
 * scheduled task can try again later. */
static int not_available(bd_catalog *cat, const char *msg)
{
    clear_progress();
    fprintf(stderr, "brodalf: %s\n", msg);
    bd_applog("%s", msg);
    if (g_json) { J_OBJ(NULL); j_bool("not_available", 1); j_str("why", msg); J_END(); }
    set_cat(NULL);
    if (cat) close_cat(cat);
    return 4;
}

/* A drive named on the command line that cannot be used: not plugged in
 * (exit 4), or not a drive of this catalog (a mistake: exit 1). */
static int drive_refused(bd_catalog *cat, bd_status s)
{
    char msg[1200];
    snprintf(msg, sizeof(msg), "%s", bd_catalog_error(cat));
    if (s == BD_ERR_NOT_FOUND && g_target_kind) {
        int later = g_target_kind == TARGET_NOT_THERE;
        g_target_kind = 0;
        return later ? not_available(cat, g_target_what) : refuse(cat, g_target_what);
    }
    if (s == BD_ERR_NOT_FOUND) {
        snprintf(msg + strlen(msg), sizeof(msg) - strlen(msg), "%s", target_refused_tail());
        return not_available(cat, msg);
    }
    if (s == BD_ERR_INVALID) return refuse(cat, msg);
    return die(cat, "cannot use the drive");
}

/* ---- After a power cut or a crash ------------------------------------------ */

static void say_line(const char *line)
{
    clear_progress();
    fprintf(stderr, "%s\n", line);
    bd_applog("%s", line);
}

/* A drive that was not closed properly and that Windows has not checked
 * since (bd_path_needs_check): until it is, BRODALF removes nothing on it.
 * Said once a command for the catalog's drive and for each drive used, as
 * the catalog opens and as each drive is connected. */
#define NOT_CLOSED_WORDS                                                                                         \
    "was not closed properly (a power cut, or it was pulled out while in use), and Windows has not checked it " \
    "since. Check it in File Explorer: right-click the drive, Properties, Tools, Check. Until then BRODALF "   \
    "removes nothing on it"
static const char *g_check_told_catalog; /* the catalog, when its drive was said */
static int64_t g_check_told[32];
static int g_n_check_told;

static void tell_catalog_needs_check(const char *path)
{
    if (g_check_told_catalog || bd_path_needs_check(path) != 1) return;
    g_check_told_catalog = path;
    char line[2400];
    snprintf(line, sizeof(line),
             "brodalf: the drive that holds the catalog (%s) " NOT_CLOSED_WORDS
             ": the catalog files it saves over are kept beside it (as %s.kept1 and on).",
             path, path);
    say_line(line);
}

/* Is path on the drive at root (the same path, or one inside it)? */
static int path_under(const char *path, const char *root)
{
    size_t n = strlen(root);
    while (n && (root[n - 1] == '/' || root[n - 1] == '\\')) n--;
    for (size_t i = 0; i < n; i++) {
        char a = path[i], b = root[i];
        if (!a) return 0;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
#ifdef _WIN32
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
#endif
        if (a != b) return 0;
    }
    return !path[n] || path[n] == '/' || path[n] == '\\';
}

static void tell_drive_needs_check(bd_catalog *cat, int64_t id, const char *target)
{
    for (int i = 0; i < g_n_check_told; i++)
        if (g_check_told[i] == id) return;
    if (bd_media_needs_check(cat, id) != 1) return;
    if (g_n_check_told < (int)(sizeof(g_check_told) / sizeof(g_check_told[0]))) g_check_told[g_n_check_told++] = id;
    /* Said already, as the drive that holds the catalog. */
    if (g_check_told_catalog && path_under(g_check_told_catalog, target)) return;
    char line[2400];
    snprintf(line, sizeof(line), "brodalf: drive \"%s\" (%s) " NOT_CLOSED_WORDS ".", label_of(cat, id), target);
    say_line(line);
}

/* A drive whose copies do not count because it is on the same disk as the
 * files it backs up, or as another drive (bd_media_info.uncounted 1,
 * same_disk_as): said once a command, as it is set up and as it is
 * connected, since a backup to it looks like any other. */
static int64_t g_count_told[32];
static int g_n_count_told;

static int read_count_info(void *ctx, const bd_media_info *m)
{
    char *out = ctx;
    if (m->lost_ms) return 0;
    if (m->uncounted == 1)
        snprintf(out, 600, "brodalf: warning: drive \"%s\" is on the same disk as your files, so one disk failure would "
                            "lose both: its copies do not count as a backup. Use a drive on another disk.", m->label);
    else if (m->same_disk_as && m->same_disk_as[0])
        snprintf(out, 600, "brodalf: warning: drive \"%s\" is on the same disk as the drive \"%s\", so one disk failure "
                            "would lose both: copies on the two count as one.", m->label, m->same_disk_as);
    return 0;
}

static void tell_drive_does_not_count(bd_catalog *cat, int64_t id)
{
    for (int i = 0; i < g_n_count_told; i++)
        if (g_count_told[i] == id) return;
    char line[600] = "";
    if (bd_media_get(cat, id, 0, read_count_info, line) != BD_OK || !line[0]) return;
    if (g_n_count_told < (int)(sizeof(g_count_told) / sizeof(g_count_told[0]))) g_count_told[g_n_count_told++] = id;
    say_line(line);
}

/* What opening did that the person should know (a save cut short that it
 * finished), and a job a power cut or a crash cut short, with what to run
 * now: one line for what happened, one for what to do. */
static void tell_opened(bd_catalog *cat)
{
    char line[2400];
    const char *note = bd_catalog_open_note(cat);
    if (note) {
        snprintf(line, sizeof(line), "brodalf: %s", note);
        say_line(line);
    }
    bd_job_cut jc;
    if (!bd_catalog_job_cut(cat, &jc)) return;
    g_cut_told = 1;
    char when[32], drive[200], what[1400], others[80] = "";
    format_day(jc.started_ms, when, sizeof(when));
    if (jc.media_label[0]) snprintf(drive, sizeof(drive), "\"%s\"", jc.media_label);
    else snprintf(drive, sizeof(drive), "a drive");
    const char *k = jc.kind;
    if (strcmp(k, "backup") == 0) snprintf(what, sizeof(what), "A backup to %s", drive);
    else if (strcmp(k, "restore") == 0 && jc.detail[0]) snprintf(what, sizeof(what), "A restore to %s", jc.detail);
    else if (strcmp(k, "restore") == 0) snprintf(what, sizeof(what), "A restore");
    else if (strcmp(k, "check") == 0) snprintf(what, sizeof(what), "A check of %s", drive);
    else if (strcmp(k, "read back") == 0) snprintf(what, sizeof(what), "A read back (verify) of %s", drive);
    else if (strcmp(k, "compress") == 0) snprintf(what, sizeof(what), "Turning compression on for %s", drive);
    else if (strcmp(k, "uncompress") == 0) snprintf(what, sizeof(what), "Turning compression off for %s", drive);
    else if (strcmp(k, "drive test") == 0) snprintf(what, sizeof(what), "The drive test of %s", drive);
    else snprintf(what, sizeof(what), "A job (%s)", k);
    if (jc.count > 1)
        snprintf(others, sizeof(others), " %d other job%s %s cut short too.", jc.count - 1, jc.count == 2 ? "" : "s",
                 jc.count == 2 ? "was" : "were");
    snprintf(line, sizeof(line), "brodalf: %s, started %s, was cut short, by a power cut, a crash or BRODALF being ended.%s",
             what, when, others);
    say_line(line);
    const char *name = jc.media_label[0] ? jc.media_label : "<drive>";
    if (strcmp(k, "backup") == 0)
        snprintf(line, sizeof(line),
                 "%s", CATT("  A drive can lose what it was sent last when the power goes: read it back with  "
                 "brodalf-cli verify <catalog> <drive> --unread"));
    else if (strcmp(k, "compress") == 0 || strcmp(k, "uncompress") == 0)
        snprintf(line, sizeof(line),
                 CATF("  Run it again to finish (brodalf-cli compress <catalog> <drive> %s), then read every copy back: "
                 "brodalf-cli check <catalog> <drive>"),
                 strcmp(k, "compress") == 0 ? "on" : "off");
    else if (strcmp(k, "check") == 0)
        snprintf(line, sizeof(line), "%s", CATT("  Run it again: brodalf-cli check <catalog> <drive>"));
    else if (strcmp(k, "read back") == 0)
        snprintf(line, sizeof(line), "%s", CATT("  Run it again: brodalf-cli verify <catalog> <drive>"));
    else if (strcmp(k, "restore") == 0)
        snprintf(line, sizeof(line), "  Run the same restore again: it leaves the files already there whole as they are and restores the rest.");
    else if (strcmp(k, "drive test") == 0)
        snprintf(line, sizeof(line), CATF("  To see where its test stands and what to run next: brodalf-cli drive-test <catalog> \"%s\""), name);
    else
        snprintf(line, sizeof(line), "  Run it again.");
    say_line(line);
}

/* The catalog would not open because the file is damaged or cut short:
 * not a fault in BRODALF, so no error report; the way back is a copy of it
 * on a backup drive. */
static int open_damaged(void)
{
    clear_progress();
    fprintf(stderr, "brodalf: %s\n"
                    "Every backup drive keeps copies of the database. To start again from the newest, recover it to a new\n"
                    "catalog file:  brodalf-cli recover <drive> <new catalog file>\n",
                    bd_open_error());
    bd_applog("%s", bd_open_error());
    return 1;
}

/* ---- Printing ------------------------------------------------------------ */

/* The roots a backup leaves out, and why: roots shows them as missing,
 * also in a session that did not scan them. */
typedef struct { int n; int64_t id[256]; bd_root_out_why why[256]; } left_roots;
static left_roots g_left;

static int collect_left(void *ctx, const bd_root_left_out *r)
{
    left_roots *l = ctx;
    if (l->n < 256) {
        l->id[l->n] = r->source_id;
        l->why[l->n++] = r->why;
    }
    return 0;
}

static bd_root_out_why left_why(int64_t source_id)
{
    for (int i = 0; i < g_left.n; i++)
        if (g_left.id[i] == source_id) return g_left.why[i];
    return 0;
}

/* ctx: the catalog, to say where a missing root's files are. */
static int count_sources_cb(void *ctx, const bd_source_info *s)
{
    (void)s;
    (*(int *)ctx)++;
    return 0;
}

static int print_source(void *ctx, const bd_source_info *s)
{
    bd_catalog *cat = ctx;
    int64_t found = 0, checked = 0;
    bd_root_out_why why = s->active ? left_why(s->source_id) : 0;
    int missing = s->missing || why;
    char *there = cat && s->active && missing && why != BD_ROOT_WAITING ? bd_source_find(cat, s->source_id, &found, &checked, NULL)
                                                                         : NULL;
    if (g_json) {
        J_OBJ(NULL);
        j_int("id", s->source_id);
        j_str("name", s->name);
        j_str("path", s->path);
        j_int("files", s->files_total);
        j_int("bytes", s->bytes_total);
        j_bool("backed_up", s->active);
        j_bool("missing", missing);
        if (why) j_str("left_out", bd_root_out_text(why));
        j_bool("wait_for_disk", s->wait_for_disk);
        if (there) j_str("files_found_in", there);
        j_int("last_scan_ms", s->last_scan_ms);
        J_END();
        free(there);
        return 0;
    }
    char size[32], when[32] = "never";
    human_bytes(s->bytes_total, size, sizeof(size));
    if (s->last_scan_ms) format_day(s->last_scan_ms, when, sizeof(when));
    const char *tag = !missing                   ? ""
                      : why == BD_ROOT_HELD        ? "  [its folder holds other files: left out of backups]"
                      : why == BD_ROOT_WAITING     ? "  [waits for its disk: left out of backups]"
                      : why == BD_ROOT_NOT_SCANNED ? "  [found again: scan it before it is backed up]"
                      : why == BD_ROOT_NOT_FOUND   ? "  [not found: left out of backups]"
                      : s->files_gone > 0          ? "  [its folder holds other files]"
                                                   : "  [not found at the last scan]";
    if (!missing && s->wait_for_disk) tag = "  [waits for its disk when it is unplugged]";
    printf("%-20s %8lld files %-10s scanned %-16s %s%s%s\n", s->name, (long long)s->files_total, size, when, s->path,
           s->active ? "" : "  [stopped: not backed up]", tag);
    if (there)
        printf("%-20s its files are in %s (%lld of %lld checked): root-move points it there\n", "", there, (long long)found,
               (long long)checked);
    free(there);
    return 0;
}

static int print_plan_step(void *ctx, const bd_restore_step *st)
{
    int *n = ctx;
    ++*n;
    if (g_json) {
        J_OBJ(NULL);
        j_str("drive", st->label);
        j_str("kept_in", st->location);
        j_bool("connected", st->connected);
        j_int("files", st->files);
        j_int("bytes", st->bytes);
        J_END();
        return 0;
    }
    char size[32];
    human_bytes(st->bytes, size, sizeof(size));
    printf("  %d. %s%s%s%s: %lld %s (%s)%s\n", *n, st->label, st->location[0] ? " (kept in " : "", st->location,
           st->location[0] ? ")" : "", (long long)st->files, st->files == 1 ? "file" : "files", size,
           st->connected ? "  [connected]" : "");
    return 0;
}

static int print_search(void *ctx, const bd_search_info *r)
{
    (*(int *)ctx)++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", r->source_name);
        j_str("path", r->rel_path);
        j_bool("folder", r->is_dir);
        j_int("bytes", r->size);
        j_str("state", bd_node_state_name(r->state));
        j_str("drives", r->where);
        J_END();
        return 0;
    }
    printf("%s/%s%s  [%s]  %s\n", r->source_name, r->rel_path, r->is_dir ? "/" : "", bd_node_state_name(r->state),
           r->where[0] ? r->where : "(no copies)");
    return 0;
}

typedef struct { int shown, limit; } risk_print;

static int print_risk(void *ctx, const bd_risk_info *r)
{
    risk_print *p = ctx;
    if (p->limit && p->shown >= p->limit) return 1;
    p->shown++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", r->source_name);
        j_str("path", r->rel_path);
        j_int("bytes", r->size);
        j_int("copies", r->copies);
        j_int("places", r->places);
        j_bool("changed_since_backup", r->older_copies);
        j_bool("same_place", r->same_place);
        j_bool("unknown_place", 0); /* before 0.20.0: a drive with no place set; such a drive is now a place of its own */
        J_END();
        return 0;
    }
    char size[32];
    human_bytes(r->size, size, sizeof(size));
    if (r->copies == 0) printf("  no copy: ");
    else printf("  %d %s in %d %s: ", r->copies, r->copies == 1 ? "copy" : "copies", r->places, r->places == 1 ? "place" : "places");
    printf("%s/%s (%s)%s%s\n", r->source_name, r->rel_path, size, r->older_copies ? ", changed since its last backup" : "",
           r->same_place ? ", on drives set as kept in the same place" : "");
    return 0;
}

typedef struct { int shown; } versions_print;

/* old-versions: one file whose older versions take space on the drives. */
static int print_version_space(void *ctx, const bd_version_space *v)
{
    versions_print *p = ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", v->source_name);
        j_str("path", v->rel_path);
        j_int("old_versions", v->old_versions);
        j_int("old_bytes", v->old_bytes);
        j_int("bytes", v->size);
        J_END();
        p->shown++;
        return 0;
    }
    if (!p->shown++)
        puts("Every change to a file adds a whole copy of it to your drives, and BRODALF never removes one.\n"
             "These files' older versions take the most space, most first (the space they use is on all\n"
             "your drives together):");
    char used[32], now[32];
    human_bytes(v->old_bytes, used, sizeof(used));
    human_bytes(v->size, now, sizeof(now));
    printf("  %s/%s: %lld older %s use %s; size now %s\n", v->source_name, v->rel_path, (long long)v->old_versions,
           v->old_versions == 1 ? "version" : "versions", used, now);
    return 0;
}

static void risk_help_json(const char *key, const bd_risk_help *h)
{
    J_OBJ(key);
    j_str("drive", h->label);
    j_str("kept_in", h->location);
    j_bool("connected", h->connected);
    j_int("files", h->files);
    j_int("bytes", h->bytes);
    j_int("free_bytes", h->free_bytes);
    j_bool("fits", h->fits);
    J_END();
}

static int print_risk_help(void *ctx, const bd_risk_help *h)
{
    if (ctx) ++*(int *)ctx;
    if (g_json) { risk_help_json(NULL, h); return 0; }
    char size[32];
    human_bytes(h->bytes, size, sizeof(size));
    char free_s[32] = "unknown";
    if (h->free_bytes >= 0) human_bytes(h->free_bytes, free_s, sizeof(free_s));
    printf("  %s%s%s%s: would help %lld %s (%s), %s free%s%s\n", h->label, h->location[0] ? " (kept in " : "", h->location,
           h->location[0] ? ")" : "", (long long)h->files, h->files == 1 ? "file" : "files", size, free_s,
           h->fits ? ", room for all of it" : h->free_bytes >= 0 ? ", not enough room for all of it" : "",
           h->connected ? "  [connected]" : "");
    return 0;
}

static void hw_json(const bd_drive_hw *h)
{
    J_OBJ("disk");
    j_str("vendor", h->vendor);
    j_str("model", h->model);
    j_str("serial", h->serial);
    j_str("firmware", h->firmware);
    j_str("bus", h->bus);
    j_int("disk_bytes", h->disk_bytes);
    j_str("volume_name", h->volume_name);
    j_str("volume_serial", h->volume_serial);
    j_str("filesystem", h->filesystem);
    j_bool("smart", h->smart);
    j_str("health", h->health);
    j_int("temperature_c", h->temperature_c);
    j_int("power_on_hours", h->power_on_hours);
    j_int("power_cycles", h->power_cycles);
    j_int("reallocated_sectors", h->reallocated_sectors);
    j_int("pending_sectors", h->pending_sectors);
    j_int("uncorrectable_sectors", h->uncorrectable_sectors);
    j_int("percent_used", h->percent_used);
    j_str("note", h->note);
    J_END();
}

static int print_drive(void *ctx, const bd_media_info *m)
{
    bd_catalog *cat = ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_int("id", m->media_id);
        j_str("label", m->label);
        j_str("kept_in", m->location);
        j_str("last_seen_at", m->last_root);
        j_int("last_seen_ms", m->last_seen_ms);
        j_bool("connected", m->connected);
        j_bool("encrypted", m->encrypted);
        j_bool("hide_names", m->hide_names);
        j_bool("extra_place", m->secondary);
        j_int("limit_bytes", m->limit_bytes);
        j_int("total_bytes", m->total_bytes);
        j_int("free_bytes", m->free_bytes);
        j_int("space_read_ms", m->space_ms);
        j_int("reserve_bytes", m->reserve_bytes);
        j_int("copies", m->copies);
        j_int("bytes_held", m->bytes_held);
        j_int("oldest_check_ms", m->oldest_check_ms);
        j_int("copies_never_read_back", m->copies_unread);
        j_int("oldest_read_back_ms", m->oldest_read_back_ms);
        j_bool("check_due", m->check_due);
        j_str("lost", m->lost_ms ? m->lost_why : "");
        j_int("lost_ms", m->lost_ms);
        j_int("uncounted", m->uncounted);
        if (m->hw) hw_json(m->hw);
        J_END();
        return 0;
    }
    printf("%s%s%s", m->label, m->connected ? "  (connected)" : "",
           m->hide_names ? "  [encrypted, names hidden]" : m->encrypted ? "  [encrypted]" : "");
    if (cat && label_count(cat, m->label) > 1)
        printf("  [ID %lld: another drive has this name too, so give --id %lld with the name]", (long long)m->media_id,
               (long long)m->media_id);
    if (m->secondary) printf("  [extra place: starred files only; its copies do not count]");
    if (m->lost_ms) printf("  [marked %s: its copies do not count]", m->lost_why);
    else if (m->uncounted == 3) printf("  [its ID is on another disk too: its copies do not count until it is checked]");
    else if (m->uncounted == 1) printf("  [on the same disk as your files: its copies do not count]");
    else if (m->uncounted == 2) printf("  [its health data says the disk is failing: its copies do not count]");
    else if (m->uncounted == 4) printf("  [failed the drive test: it holds less than it says; its copies do not count]");
    printf("\n");
    if (m->location && *m->location) printf("  kept in:   %s\n", m->location);
    printf("  last seen: at %s\n", m->last_root && m->last_root[0] ? m->last_root : "?");
    if (m->space_ms > 0) {
        char free_s[32], total_s[32], when[32], res[32];
        human_bytes(m->free_bytes, free_s, sizeof(free_s));
        human_bytes(m->total_bytes, total_s, sizeof(total_s));
        human_bytes(m->reserve_bytes, res, sizeof(res));
        format_day(m->space_ms, when, sizeof(when));
        printf("  space:     %s free of %s (read %s); %s kept free for the catalog\n", free_s, total_s, when, res);
    }
    /* Only real read-backs are called read back (UX review 0.19.0, 4): a
     * copy never read back is said to be so, never dated by its writing. */
    if (m->copies_unread > 0) {
        char when[32];
        format_day(m->oldest_unread_ms, when, sizeof(when));
        when[10] = '\0';
        printf("  read back: %lld cop%s never read back yet (the oldest written %s)%s\n", (long long)m->copies_unread,
               m->copies_unread == 1 ? "y" : "ies", when, m->check_due ? "  (a check is due)" : "");
    }
    if (m->oldest_read_back_ms > 0) {
        char when[32];
        format_day(m->oldest_read_back_ms, when, sizeof(when));
        when[10] = '\0';
        printf("  read back: the copy read back longest ago was read back %s%s\n", when,
               m->check_due && m->copies_unread == 0 ? "  (a check is due)" : "");
    }
    const bd_drive_hw *h = m->hw;
    if (h) {
        char size[32] = "";
        if (h->disk_bytes > 0) human_bytes(h->disk_bytes, size, sizeof(size));
        char name[200];
        snprintf(name, sizeof(name), "%s%s%s", h->vendor, h->vendor[0] && h->model[0] ? " " : "", h->model);
        const char *parts[3] = {name, size, h->bus};
        char line[300] = "";
        for (int i = 0; i < 3; i++)
            if (parts[i][0]) snprintf(line + strlen(line), sizeof(line) - strlen(line), "%s%s", line[0] ? ", " : "", parts[i]);
        if (line[0]) printf("  disk:      %s\n", line);
        if (h->serial[0]) printf("  serial:    %s%s%s\n", h->serial, h->firmware[0] ? ", firmware " : "", h->firmware);
        if (h->volume_serial[0] || h->volume_name[0])
            printf("  volume:    %s %s %s\n", h->volume_name[0] ? h->volume_name : "(no name)", h->volume_serial, h->filesystem);
        if (h->smart) {
            printf("  health:    %s", h->health[0] ? h->health : "unknown");
            if (h->temperature_c >= 0) printf(", %d C", h->temperature_c);
            if (h->power_on_hours >= 0) printf(", %lld hours on", (long long)h->power_on_hours);
            if (h->power_cycles >= 0) printf(", %lld power cycles", (long long)h->power_cycles);
            if (h->reallocated_sectors >= 0) printf(", %lld reallocated", (long long)h->reallocated_sectors);
            if (h->pending_sectors >= 0) printf(", %lld pending", (long long)h->pending_sectors);
            if (h->uncorrectable_sectors >= 0) printf(", %lld uncorrectable", (long long)h->uncorrectable_sectors);
            if (h->percent_used >= 0) printf(", %d%% worn", h->percent_used);
            printf("\n");
        }
        if (h->note[0]) printf("  note:      %s\n", h->note);
    }
    char held[32];
    human_bytes(m->bytes_held, held, sizeof(held));
    printf("  copies:    %lld (%s)\n\n", (long long)m->copies, held);
    return 0;
}

static const char *marker(bd_node_state s)
{
    switch (s) {
    case BD_STATE_AVAILABLE: return "   ";
    case BD_STATE_AVAILABLE_OLDER: return " ~ ";
    case BD_STATE_PARTIAL: return " + ";
    case BD_STATE_OFFLINE: return " . ";
    case BD_STATE_NO_COPY: return " . ";
    case BD_STATE_BAD: return " ! ";
    case BD_STATE_DELETED: return " x ";
    }
    return " ? ";
}

typedef struct { bd_catalog *cat; int depth; } tree_ctx;

static int print_node(void *ctx, const bd_node_info *n)
{
    tree_ctx *t = ctx;
    tree_ctx child = {t->cat, t->depth + 1};
    if (g_json) {
        J_OBJ(NULL);
        j_str("name", n->name);
        j_bool("folder", n->is_dir);
        j_str("state", bd_node_state_name(n->state));
        if (n->is_dir) {
            j_int("files", n->files_total);
            j_int("files_available", n->files_available);
        } else {
            j_int("bytes", n->size);
            j_int("version", n->version_no);
            j_int("versions", n->version_count);
            if (n->efs) j_bool("encrypted_by_windows", 1);
            if (n->data_bytes >= 0) j_int("data_bytes", n->data_bytes);
        }
        if (n->offline_media_label) j_str("plug_in", n->offline_media_label);
        if (n->is_dir) {
            J_ARR("children");
            bd_list_children(t->cat, n->source_id, n->node_id, print_node, &child);
            J_END_ARR();
        }
        J_END();
        return 0;
    }
    printf("%s%*s%s%s", marker(n->state), t->depth * 2, "", n->name, n->is_dir ? "/" : "");
    if (n->is_dir) printf("  (%lld of %lld available)", (long long)n->files_available, (long long)n->files_total);
    if (!n->is_dir && n->version_count > 1) printf("  v%d", n->version_no);
    if (!n->is_dir && n->efs) printf("  (encrypted by Windows)");
    if (!n->is_dir && n->data_bytes >= 0) {
        char data[32];
        human_bytes(n->data_bytes, data, sizeof(data));
        printf("  (%s of data, the rest empty)", data);
    }
    if (n->state != BD_STATE_AVAILABLE && n->state != BD_STATE_PARTIAL) printf("  [%s", bd_node_state_name(n->state));
    if (n->state == BD_STATE_OFFLINE && n->offline_media_label)
        printf(": plug in %s, or give its folder with --drive", n->offline_media_label);
    if (n->state != BD_STATE_AVAILABLE && n->state != BD_STATE_PARTIAL) printf("]");
    printf("\n");
    if (n->is_dir) bd_list_children(t->cat, n->source_id, n->node_id, print_node, &child);
    return 0;
}

static int print_tree_source(void *ctx, const bd_source_info *info)
{
    bd_catalog *cat = ctx;
    tree_ctx t = {cat, 1};
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", info->name);
        j_str("path", info->path);
        j_int("files", info->files_total);
        j_int("files_available", info->files_available);
        J_ARR("children");
        bd_list_children(cat, info->source_id, 0, print_node, &t);
        J_END_ARR();
        J_END();
        return 0;
    }
    printf("%s  (%s)  %lld of %lld available", info->name, info->path, (long long)info->files_available,
           (long long)info->files_total);
    if (info->offline_media_label) printf(", copies on %s", info->offline_media_label);
    printf("\n");
    bd_list_children(cat, info->source_id, 0, print_node, &t);
    return 0;
}

static int print_copy(void *ctx, const bd_copy_info *c)
{
    (void)ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_int("version", c->version_no);
        j_bool("current", c->is_current);
        j_int("bytes", c->size);
        j_str("checksum", c->hash);
        j_int("first_seen_ms", c->first_seen_ms);
        if (c->media_id) {
            j_str("drive", c->media_label);
            j_str("path_on_drive", c->path_on_media);
            j_str("copy", c->copy_state);
            j_bool("connected", c->connected);
            j_bool("encrypted", c->encrypted);
            j_bool("drive_lost", c->media_lost);
            j_bool("read_back", c->read_back);
            j_str("kept_in", c->media_location);
        }
        J_END();
        return 0;
    }
    printf("v%-3d %s %12lld bytes  %.16s...", c->version_no, c->is_current ? "current" : "       ", (long long)c->size, c->hash);
    if (c->media_id)
        printf("  on %s (%s%s%s%s%s%s%s) %s", c->media_label, c->copy_state, c->connected ? ", connected" : ", offline",
               c->read_back || strcmp(c->copy_state, "ok") != 0 ? "" : ", not read back yet", c->encrypted ? ", encrypted" : "",
               c->media_lost ? ", drive marked lost" : "", c->media_location[0] ? ", kept in " : "", c->media_location,
               c->path_on_media);
    else printf("  no copy");
    printf("\n");
    return 0;
}

typedef struct { int version_no; int64_t version_id; } find_version_ctx;

static int find_version_cb(void *ctx, const bd_copy_info *c)
{
    find_version_ctx *f = ctx;
    if (c->version_no == f->version_no) { f->version_id = c->version_id; return 1; }
    return 0;
}

/* A scan older than this many hours: what a backup copies may be out of
 * date, so scanning first is suggested (never done by itself). */
#define SCAN_OLD_HOURS 4

/* What the backup copies is what the last scan found: when that was, and
 * whether it is old. */
static void print_scan_age(int64_t last_scan_ms, int up_to_date, int64_t left_out)
{
    if (last_scan_ms <= 0) {
        if (!left_out) puts("the folders have not been scanned yet: scan first");
        return;
    }
    char when[32];
    format_day(last_scan_ms, when, sizeof(when));
    if (up_to_date) printf("up to date as of the scan of %s\n", when);
    else printf("from the folder scan of %s (scan first to include changes since)\n", when);
    int64_t hours = ((int64_t)time(NULL) * 1000 - last_scan_ms) / 3600000;
    if (hours >= SCAN_OLD_HOURS)
        printf("that scan is %lld hours old: files changed since are backed up once a scan finds them (scan first)\n",
               (long long)hours);
}

/* The backup roots a backup leaves out, and why. */
static int print_left_out(void *ctx, const bd_root_left_out *r)
{
    (void)ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", r->name);
        j_str("path", r->path);
        j_str("why", bd_root_out_text(r->why));
        if (r->why == BD_ROOT_HELD) j_int("files_gone", r->files_gone);
        J_END();
        return 0;
    }
    if (r->why == BD_ROOT_HELD)
        printf("left out: %s (%s): the last scan did not find %lld of its files in the folder there\n", r->name, r->path,
               (long long)r->files_gone);
    else
        printf("left out: %s (%s): %s\n", r->name, r->path, bd_root_out_text(r->why));
    return 0;
}

/* label: the drive's name, when there are several; cat: to list the
 * roots left out (NULL: not listed). */
static void print_preview(bd_catalog *cat, const char *label, const bd_backup_preview_info *p)
{
    if (g_json) {
        J_OBJ(NULL);
        if (label) j_str("drive", label);
        j_int("files_to_copy", p->files_to_copy);
        j_int("bytes_to_copy", p->bytes_to_copy);
        j_int("files_new", p->files_new);
        j_int("files_changed", p->files_changed);
        j_int("files_again", p->files_again);
        j_int("free_bytes", p->free_bytes);
        j_bool("free_is_current", p->free_is_current);
        j_int("reserve_bytes", p->reserve_bytes);
        j_int("bytes_short", p->bytes_short);
        j_int("last_scan_ms", p->last_scan_ms);
        j_int("files_held", p->files_held);
        j_int("held_changed", p->held_changed);
        j_bool("mass_change", p->mass_change);
        j_bool("held_everywhere", p->held_everywhere);
        j_int("files_too_big", p->files_too_big);
        j_int("bytes_too_big", p->bytes_too_big);
        if (p->too_big_why) j_str("too_big_why", p->too_big_why);
        j_int("files_need_passphrase", p->files_need_passphrase);
        if (cat) {
            J_ARR("roots_left_out");
            bd_list_roots_left_out(cat, 0, print_left_out, NULL, NULL);
            J_END_ARR();
        } else {
            j_int("roots_left_out", p->roots_left_out);
        }
        J_END();
        return;
    }
    char size[32], free_s[32];
    human_bytes(p->bytes_to_copy, size, sizeof(size));
    if (label) printf("%s:\n", label);
    print_scan_age(p->last_scan_ms, p->files_to_copy == 0 && p->roots_left_out == 0, p->roots_left_out);
    if (cat && p->roots_left_out) bd_list_roots_left_out(cat, 0, print_left_out, NULL, NULL);
    printf("to copy: %lld file%s (%s): %lld new to this drive, %lld changed since their copy here",
           (long long)p->files_to_copy, PL(p->files_to_copy), size, (long long)p->files_new, (long long)p->files_changed);
    if (p->files_again) printf(", %lld whose copy here was found missing or damaged", (long long)p->files_again);
    putchar('\n');
    if (p->files_changed) puts("changed files go alongside their older copies, under .versions; nothing is overwritten");
    if (p->files_again)
        puts("copies found missing or damaged are written again at their place; a damaged one is moved aside first, under .versions");
    if (p->free_bytes >= 0) {
        char res[32];
        human_bytes(p->free_bytes, free_s, sizeof(free_s));
        human_bytes(p->reserve_bytes, res, sizeof(res));
        printf("free on the drive: %s%s, of which %s stays free for the catalog\n", free_s,
               p->free_is_current ? "" : " (as last seen)", res);
    }
    if (p->bytes_short > 0) {
        human_bytes(p->bytes_short, size, sizeof(size));
        printf("about %s will not fit: those files wait for another drive\n", size);
    }
    if (p->files_too_big) {
        human_bytes(p->bytes_too_big, size, sizeof(size));
        printf("of those, %lld file%s (%s) will not fit because %s\n", (long long)p->files_too_big,
               p->files_too_big == 1 ? "" : "s", size, p->too_big_why);
    }
    if (p->files_need_passphrase == p->files_to_copy && p->files_to_copy)
        puts("they need the passphrase: enter it to back them up (BRODALF_PASSPHRASE for scripts)");
    else if (p->files_need_passphrase)
        printf("of those, %lld file%s in folders set to be encrypted need%s the passphrase; without it the rest is backed up\n",
               (long long)p->files_need_passphrase, p->files_need_passphrase == 1 ? "" : "s",
               p->files_need_passphrase == 1 ? "s" : "");
    if (p->mass_change) {
        const char *name = label && label[0] ? label : "<drive name>";
        if (p->held_everywhere)
            printf("WARNING: %lld of the %lld files your drives hold have different contents now or are gone from\n"
                   "their folder, and this drive holds too few of them to tell. That is what ransomware encrypting\n"
                   "your files looks like. If you did not expect it, do not back up. Look at them with\n"
                   "  brodalf-cli changed %s <name of another drive>\n"
                   "and restore them from your other drives with\n"
                   "  brodalf-cli restore %s <folder to restore to> --drive <where that drive is>\n",
                   (long long)p->held_changed, (long long)p->files_held, CATT("<catalog>"), CATT("<catalog>"));
        else
            printf("WARNING: %lld of the %lld files this drive holds have different contents now or are gone from\n"
                   "their folder. That is what ransomware encrypting your files looks like. If you did not expect\n"
                   "it, do not back up. Look at them with\n"
                   "  brodalf-cli changed %s \"%s\"\n"
                   "and restore them from this drive with\n"
                   "  brodalf-cli restore %s <folder to restore to> --drive <where this drive is>\n",
                   (long long)p->held_changed, (long long)p->files_held, CATT("<catalog>"), name, CATT("<catalog>"));
    }
}

static const char *drive_test_name(int state)
{
    return state == BD_DRIVE_TEST_WAITING  ? "waiting"
           : state == BD_DRIVE_TEST_PASSED ? "passed"
           : state == BD_DRIVE_TEST_FAILED ? "failed"
                                           : "none";
}

/* The full copies as bars: # read back from its drives, + written but not
 * read back yet, . not there yet. */
static void print_sets(const bd_set_progress *sets, int n)
{
    int unread = 0;
    for (int i = 0; i < n; i++) {
        const bd_set_progress *p = &sets[i];
        char d[32], t[32];
        human_bytes(p->bytes_done, d, sizeof(d));
        human_bytes(p->bytes_total, t, sizeof(t));
        int pct = p->files_total ? (int)(p->files_done * 100 / p->files_total) : 100;
        int pct_read = p->files_total ? (int)(p->files_read_back * 100 / p->files_total) : 100;
        char bar[21];
        for (int k = 0; k < 20; k++) bar[k] = k < pct_read / 5 ? '#' : k < pct / 5 ? '+' : '.';
        bar[20] = '\0';
        printf("backup %d: [%s] %3d%%  %lld of %lld files, %s of %s", p->set, bar, pct, (long long)p->files_done,
               (long long)p->files_total, d, t);
        if (p->files_done > p->files_read_back) {
            printf("; %lld written, not read back yet", (long long)(p->files_done - p->files_read_back));
            unread = 1;
        }
        putchar('\n');
    }
    if (unread)
        puts(CATT("  # read back from the drive, + written but not read back yet: verify <catalog> <root> --unread\n"
             "    reads them back (best after the drive was unplugged and plugged in again)"));
}

typedef struct { bd_catalog *cat; int64_t only; int shown, encrypted; } status_ctx;

static int print_status(void *ctx, const bd_media_info *m)
{
    status_ctx *sc = ctx;
    if (sc->only && m->media_id != sc->only) return 0;
    bd_media_status st;
    if (bd_media_status_get(sc->cat, m->media_id, &st) != BD_OK) return 0;
    sc->shown++;
    if (m->encrypted && !m->lost_ms) sc->encrypted++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("drive", m->label);
        j_str("kept_in", m->location);
        j_bool("connected", m->connected);
        j_str("lost", m->lost_ms ? m->lost_why : "");
        j_int("files_current", st.files_current);
        j_int("bytes_current", st.bytes_current);
        j_int("files_behind", st.files_behind);
        j_int("bytes_behind", st.bytes_behind);
        j_int("files_not_here", st.files_not_here);
        j_int("bytes_not_here", st.bytes_not_here);
        j_int("deleted_kept", st.deleted_kept);
        j_int("old_versions", st.old_versions);
        j_int("old_bytes", st.old_bytes);
        j_int("copies_bad", st.copies_bad);
        j_int("copies_never_read", st.copies_never_read);
        j_int("last_backup_ms", st.last_backup_ms);
        j_int("last_backup_end_ms", st.last_backup_end_ms);
        j_str("last_backup_status", st.last_backup_status);
        j_int("last_backup_files", st.last_backup_files);
        j_int("last_check_ms", st.last_check_ms);
        j_str("last_check_kind", st.last_check_kind);
        j_str("last_check_status", st.last_check_status);
        j_int("catalog_revision", st.catalog_revision);
        j_int("catalog_written_ms", st.catalog_written_ms);
        j_int("catalog_failed_ms", st.catalog_failed_ms);
        j_int("uncounted", m->uncounted);
        j_str("drive_test", drive_test_name(m->drive_test));
        J_END();
        return 0;
    }
    char a[32], b[32], c[32];
    printf("%s%s%s%s%s", m->label, m->location[0] ? " (kept in " : "", m->location, m->location[0] ? ")" : "",
           m->connected ? "  [connected]" : "");
    if (m->lost_ms) printf("  [marked %s]", m->lost_why);
    printf("\n");
    human_bytes(st.bytes_current, a, sizeof(a));
    human_bytes(st.bytes_behind, b, sizeof(b));
    human_bytes(st.bytes_not_here, c, sizeof(c));
    printf("  up to date:    %lld files (%s)\n", (long long)st.files_current, a);
    printf("  changed since: %lld files (%s) have only an older version here\n", (long long)st.files_behind, b);
    printf("  not on it:     %lld files (%s)\n", (long long)st.files_not_here, c);
    if (st.deleted_kept || st.old_versions) {
        human_bytes(st.old_bytes, a, sizeof(a));
        printf("  also holds:    %lld deleted files, %lld older versions (%s)\n", (long long)st.deleted_kept,
               (long long)st.old_versions, a);
    }
    if (st.last_backup_ms) {
        print_when("  last backup:   ", st.last_backup_ms);
        if (!st.last_backup_end_ms) printf(", did not finish (BRODALF closed during it)");
        else if (strcmp(st.last_backup_status, "stopped") == 0) printf(", stopped partway");
        else if (strcmp(st.last_backup_status, "partial") == 0) printf(", some files failed");
        printf(": %lld copied\n", (long long)st.last_backup_files);
    } else {
        puts("  last backup:   never");
    }
    if (st.last_check_ms) {
        print_when("  last check:    ", st.last_check_ms);
        printf(" (%s, %s)\n", st.last_check_kind, st.last_check_status);
    } else {
        puts("  last check:    never");
    }
    if (st.catalog_revision) {
        printf("  database copy: revision %lld", (long long)st.catalog_revision);
        print_when(", written ", st.catalog_written_ms);
        putchar('\n');
    } else {
        puts("  database copy: none known");
    }
    if (st.catalog_failed_ms) {
        print_when("  problems:      the database could not be copied to it ", st.catalog_failed_ms);
        printf(", so no copy there knows what that backup copied\n");
    }
    if (m->uncounted == 3 && !m->lost_ms)
        printf("  problems:      its ID turned up on another disk too, as when a drive is cloned: its copies do not count\n"
               "                 until check reads every copy on it\n");
    if (m->uncounted == 1 && !m->lost_ms)
        printf("  problems:      it is on the same disk as your files, so one disk failure would lose both: its copies\n"
               "                 do not count\n");
    if (m->uncounted == 4 && !m->lost_ms)
        printf(CATF("  problems:      it failed the drive test: it holds less than it says, so its copies do not count\n"
               "                 and nothing is backed up to it (drive-lost <catalog> \"%s\" broken, or test it again)\n"),
               m->label);
    if (st.copies_bad) printf("  problems:      %lld copies missing or damaged when last checked\n", (long long)st.copies_bad);
    if (st.copies_never_read)
        printf("  not read back: %lld copies written, not read back from the drive yet\n", (long long)st.copies_never_read);
    if (m->drive_test == BD_DRIVE_TEST_WAITING)
        printf("%s", CATT("  drive test:    test data waits on it: unplug it, plug it in again and run\n"
               "                 drive-test <catalog> <root> read (nothing is backed up to it until then)\n"));
    else if (m->drive_test == BD_DRIVE_TEST_PASSED)
        puts("  drive test:    passed: it holds what it says");
    putchar('\n');
    return 0;
}

/* The backup drive that holds the most copies, to name in a hint. */
typedef struct { char label[512]; int64_t copies; } most_copies_ctx;

static int most_copies_cb(void *ctx, const bd_media_info *m)
{
    most_copies_ctx *c = ctx;
    if (m->secondary || m->lost_ms || m->copies <= c->copies) return 0;
    c->copies = m->copies;
    snprintf(c->label, sizeof(c->label), "%s", m->label);
    return 0;
}

static int print_deleted(void *ctx, const bd_deleted_info *d)
{
    if (ctx && !d->acknowledged) (*(int *)ctx)++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", d->source_name);
        j_str("path", d->rel_path);
        j_int("bytes", d->size);
        j_int("last_seen_ms", d->last_seen_ms);
        j_str("drives", d->drives);
        j_bool("connected", d->connected);
        j_bool("backed_up", d->backed_up);
        j_bool("seen", d->acknowledged);
        J_END();
        return 0;
    }
    char size[32], when[32];
    human_bytes(d->size, size, sizeof(size));
    format_day(d->last_seen_ms, when, sizeof(when));
    printf("%s %s/%s (%s), last seen %s: %s\n", d->acknowledged ? " " : "*", d->source_name, d->rel_path, size, when,
           d->drives[0] ? d->drives : "on no drive (it was never backed up)");
    return 0;
}

static int print_changed(void *ctx, const bd_changed_info *c)
{
    (*(int *)ctx)++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", c->source_name);
        j_str("path", c->rel_path);
        j_int("version_on_drive", c->version_on_drive);
        j_int("version_now", c->version_now);
        j_int("bytes_on_drive", c->size_on_drive);
        j_int("bytes_now", c->size_now);
        j_int("changed_ms", c->changed_ms);
        j_int("deleted", c->deleted);
        J_END();
        return 0;
    }
    if (c->deleted) {
        printf("  %s/%s: v%lld on the drive, deleted from its folder\n", c->source_name, c->rel_path,
               (long long)c->version_on_drive);
        return 0;
    }
    char when[32];
    format_day(c->changed_ms, when, sizeof(when));
    char was[32], now[32];
    human_bytes(c->size_on_drive, was, sizeof(was));
    human_bytes(c->size_now, now, sizeof(now));
    printf("  %s/%s: v%lld on the drive, v%lld now (%s -> %s), changed %s\n", c->source_name, c->rel_path,
           (long long)c->version_on_drive, (long long)c->version_now, was, now, when);
    return 0;
}

static int print_conflict(void *ctx, const bd_conflict_info *c)
{
    (*(int *)ctx)++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", c->source_name);
        j_str("path", c->rel_path);
        j_str("dest", c->dest);
        j_int("backup_bytes", c->want_size);
        j_int("backup_mtime_ns", c->want_mtime_ns);
        j_int("there_bytes", c->have_size);
        j_int("there_mtime_ns", c->have_mtime_ns);
        J_END();
        return 0;
    }
    char want[32], have[32];
    format_day(c->want_mtime_ns / 1000000, want, sizeof(want));
    format_day(c->have_mtime_ns / 1000000, have, sizeof(have));
    if (c->have_size < 0) printf("  %s: a folder is there\n", c->dest);
    else
        printf("  %s: the backup has %lld bytes from %s, there is %lld bytes from %s\n", c->dest, (long long)c->want_size,
               want, (long long)c->have_size, have);
    return 0;
}

static int print_in_use(void *ctx, const char *path, int64_t size)
{
    (*(int *)ctx)++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("path", path);
        j_int("bytes", size);
        J_END();
        return 0;
    }
    printf("  %s\n", path);
    return 0;
}

typedef struct { bd_catalog *cat; int argc; char **argv; int shown, accepted; } damaged_ctx;

static int count_damaged(void *ctx, const bd_damaged_info *d)
{
    (void)d;
    ++*(int64_t *)ctx;
    return 0;
}

static int print_damaged(void *ctx, const bd_damaged_info *d)
{
    damaged_ctx *dc = ctx;
    /* --accept Root/path: changed on purpose. */
    for (int i = 0; i + 1 < dc->argc; i++) {
        if (strcmp(dc->argv[i], "--accept") != 0) continue;
        char full[2048];
        snprintf(full, sizeof(full), "%s/%s", d->source_name, d->rel_path);
        if (strcmp(full, dc->argv[i + 1]) == 0 && bd_damaged_accept(dc->cat, d->node_id) == BD_OK) {
            dc->accepted++;
            fprintf(msg_out(), "recorded %s as changed on purpose: it is a new version now\n", full);
            return 0;
        }
    }
    dc->shown++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", d->source_name);
        j_str("path", d->rel_path);
        j_int("bytes", d->size);
        j_str("checksum_on_record", d->hash_on_record);
        j_str("checksum_now", d->hash_found);
        J_END();
        return 0;
    }
    printf("  %s/%s\n", d->source_name, d->rel_path);
    return 0;
}

/* 1 if any file is short of the copies you want (exit 2). */
static int print_risk_stats(bd_catalog *cat, int64_t source_id, int all)
{
    bd_target t;
    bd_target_get(cat, &t);
    bd_risk_stats st;
    risk_print rp = {0, all ? 0 : 50};
    bd_list_at_risk(cat, source_id, NULL, NULL, &st);
    if (g_json) {
        J_OBJ(NULL);
        j_int("target_copies", t.copies);
        j_int("target_places", t.places);
        j_int("files_total", st.files_total);
        j_int("files_at_risk", st.files_at_risk);
        j_int("files_no_copy", st.files_no_copy);
        j_int("files_uncounted_only", st.files_uncounted_only);
        j_int("bytes_at_risk", st.bytes_at_risk);
        j_int("deleted_kept", st.deleted_kept);
        j_int("deleted_short", st.deleted_short);
        j_int("old_versions_kept", st.old_versions_kept);
        j_int("old_versions_short", st.old_versions_short);
        j_int("roots_not_scanned", st.roots_not_scanned);
        J_ARR("files");
        bd_list_at_risk(cat, source_id, print_risk, &rp, NULL);
        J_END_ARR();
        J_ARR("drives_that_help");
        bd_list_risk_help(cat, print_risk_help, NULL);
        J_END_ARR();
        J_END();
        return st.files_at_risk > 0 || st.roots_not_scanned > 0;
    }
    char size[32];
    human_bytes(st.bytes_at_risk, size, sizeof(size));
    printf("target: %d %s in %d %s\n", t.copies, t.copies == 1 ? "copy" : "copies", t.places, t.places == 1 ? "place" : "places");
    /* "No copy at all" only of files that have none: a copy on a drive
     * that does not count is still there (UX review 5, CLI A6). */
    int64_t none = st.files_no_copy - st.files_uncounted_only;
    printf("%lld of %lld files are short of it (%s), %lld with no copy at all", (long long)st.files_at_risk,
           (long long)st.files_total, size, (long long)none);
    if (st.files_uncounted_only)
        printf(", %lld with copies only where they do not count (drives says why)", (long long)st.files_uncounted_only);
    putchar('\n');
    if (st.roots_not_scanned)
        printf("%lld backup roots have not finished a scan yet, so their files are not all counted here: scan to finish\n",
               (long long)st.roots_not_scanned);
    if (st.deleted_kept)
        printf("%lld deleted files are kept on drives, %lld of them with fewer than %d copies\n",
               (long long)st.deleted_kept, (long long)st.deleted_short, t.copies);
    if (st.old_versions_kept)
        printf("%lld older versions are kept on drives, %lld of them with fewer than %d copies\n",
               (long long)st.old_versions_kept, (long long)st.old_versions_short, t.copies);
    if (st.files_at_risk) {
        bd_list_at_risk(cat, source_id, print_risk, &rp, NULL);
        if (rp.limit && st.files_at_risk > rp.shown)
            printf("  ... and %lld more (--all lists them all)\n", (long long)(st.files_at_risk - rp.shown));
        puts("back up to these next:");
        int helps = 0;
        bd_list_risk_help(cat, print_risk_help, &helps);
        if (!helps)
            puts(CATT("  none of your drives: set up another drive (drive <catalog> <root> <label>), on another disk than your "
                 "files; drives says why a drive does not count"));
    }
    return st.files_at_risk > 0 || st.roots_not_scanned > 0;
}

/* --shadow-copy: the files in use the step just met are copied out of a
 * shadow copy (this needs administrator rights), so the step can run again
 * and read those copies. 1 if any is ready (unstage afterwards), 0 if not. */
static int shadow_stage(bd_catalog *cat, int64_t in_use, char **dir)
{
    *dir = NULL;
    if (!in_use) return 0;
    fprintf(msg_out(), "%lld file%s in use by another program: reading %s from a shadow copy of %s drive\n",
            (long long)in_use, in_use == 1 ? " is" : "s are", in_use == 1 ? "it" : "them", in_use == 1 ? "its" : "their");
    int ready = bd_shadow_stage(cat, dir);
    if (ready < 0) {
        fprintf(stderr, "brodalf: no shadow copy: %s\n", bd_catalog_error(cat));
        return 0;
    }
    if (ready == 0) { bd_shadow_unstage(cat, *dir); free(*dir); *dir = NULL; return 0; }
    fprintf(msg_out(), "%d of them were copied from the shadow copy; reading those copies now\n", ready);
    return 1;
}

/* The scan's result with the files in use read again from their shadow
 * copies (bd_scan_opts.in_use): the scan already counted them as seen. */
static void add_read_again(bd_scan_stats *st, const bd_scan_stats *again)
{
    st->files_new += again->files_new;
    st->files_changed += again->files_changed;
    st->bytes_hashed += again->bytes_hashed;
    st->errors += again->errors;
    st->skipped += again->skipped;
    st->skipped_links += again->skipped_links;
    st->links_not_followed += again->links_not_followed;
    st->files_online_only += again->files_online_only;
    st->files_cloud_changed += again->files_cloud_changed;
    st->files_damaged += again->files_damaged;
    st->files_in_use = again->files_in_use;
}

/* After a scan or a backup: files another program kept open. */
static void report_in_use(bd_catalog *cat, int64_t count)
{
    if (!count) return;
    int n = 0;
    if (g_json) {
        J_ARR("in_use");
        bd_list_in_use(cat, print_in_use, &n);
        J_END_ARR();
        return;
    }
#ifdef _WIN32
    printf("%lld file%s in use by another program and %s skipped; close it and run this again, or run this as\n"
           "administrator with --shadow-copy to read %s from a shadow copy of %s drive:\n", (long long)count,
           count == 1 ? " is" : "s are", count == 1 ? "was" : "were", count == 1 ? "it" : "them", count == 1 ? "its" : "their");
#else
    printf("%lld file%s in use by another program and %s skipped; close it and run this again:\n", (long long)count,
           count == 1 ? " is" : "s are", count == 1 ? "was" : "were");
#endif
    bd_list_in_use(cat, print_in_use, &n);
}

static void print_restore_stats(bd_catalog *cat, const bd_restore_stats *rs)
{
    int conflicts = 0;
    if (g_json) {
        J_OBJ(NULL);
        j_int("files_restored", rs->files_restored);
        j_int("bytes_restored", rs->bytes_restored);
        j_int("files_already_there", rs->files_already_there);
        j_int("files_offline", rs->files_offline);
        j_int("files_no_copy", rs->files_no_copy);
        j_int("files_need_passphrase", rs->files_need_passphrase);
        j_int("files_failed", rs->files_failed);
        j_int("files_conflict", rs->files_conflict);
        j_int("files_older_version", rs->files_older_version);
        j_int("files_beside", rs->files_beside);
        j_int("files_cannot_write", rs->files_cannot_write);
        J_ARR("conflicts");
        bd_list_restore_conflicts(cat, print_conflict, &conflicts);
        J_END_ARR();
        J_END();
        return;
    }
    char restored[32];
    human_bytes(rs->bytes_restored, restored, sizeof(restored));
    printf("restore: %lld restored (%s), %lld already there, %lld on drives that are not connected, "
           "%lld never backed up, %lld failed\n",
           (long long)rs->files_restored, restored, (long long)rs->files_already_there,
           (long long)rs->files_offline, (long long)rs->files_no_copy, (long long)rs->files_failed);
    if (rs->files_older_version)
        printf("%lld file%s back as an older version: %s newest contents were never backed up"
               " (each is named above)\n", (long long)rs->files_older_version, rs->files_older_version == 1 ? " came" : "s came",
               rs->files_older_version == 1 ? "its" : "their");
    if (rs->files_beside)
        printf("%lld file%s restored beside another file already where %s, as \"name (restored <day>)\""
               " (each is named above)\n", (long long)rs->files_beside, rs->files_beside == 1 ? " was" : "s were",
               rs->files_beside == 1 ? "it goes" : "they go");
    if (rs->files_cannot_write)
        printf("%lld file%s not be written where %s (each is named above, with why); no other drive"
               " would help\n", (long long)rs->files_cannot_write, rs->files_cannot_write == 1 ? " could" : "s could",
               rs->files_cannot_write == 1 ? "it goes" : "they go");
    if (rs->files_need_passphrase)
        printf("%lld file%s only on encrypted copies: run the same restore again with the passphrase (from a"
               " terminal, or with BRODALF_PASSPHRASE set) to restore %s too\n", (long long)rs->files_need_passphrase,
               rs->files_need_passphrase == 1 ? " is" : "s are", rs->files_need_passphrase == 1 ? "it" : "them");
    if (rs->files_offline) puts("run the same restore again with the other drives (restore-plan says which); what is there is kept");
    if (rs->files_conflict) {
        printf("%lld file%s left alone because another file is already where %s:\n", (long long)rs->files_conflict,
               rs->files_conflict == 1 ? " was" : "s were", rs->files_conflict == 1 ? "it would go" : "they would go");
        bd_list_restore_conflicts(cat, print_conflict, &conflicts);
        puts("nothing was overwritten; move those aside and run the restore again to get the backed-up ones, or run it"
             " with --keep-both to restore each beside the one there");
    }
}

/* ---- Recovering a lost catalog -------------------------------------------- */

/* Every copy of the catalog on the drives given, to try newest first; more
 * than one catalog needs --id. */
typedef struct { char path[4096]; int64_t revision, saved_ms; } copy_try;
typedef struct {
    int n, catalogs;
    const char *want;
    char id[64];
    copy_try *tries;
    int ntries, cap;
} copies_found;

static void add_try(copies_found *f, const bd_catalog_copy_info *c)
{
    for (int i = 0; i < f->ntries; i++)
        if (strcmp(f->tries[i].path, c->path) == 0) return;
    if (f->ntries == f->cap) {
        int cap = f->cap ? f->cap * 2 : 16;
        copy_try *more = realloc(f->tries, (size_t)cap * sizeof(copy_try));
        if (!more) return;
        f->tries = more;
        f->cap = cap;
    }
    copy_try *t = &f->tries[f->ntries++];
    snprintf(t->path, sizeof(t->path), "%s", c->path);
    t->revision = c->revision;
    t->saved_ms = c->saved_ms;
}

static int revision_cb(void *ctx, const bd_catalog_copy_info *c)
{
    add_try(ctx, c);
    return 0;
}

static int copies_cb(void *ctx, const bd_catalog_copy_info *c)
{
    copies_found *f = ctx;
    if (f->want && strcmp(f->want, c->catalog_id) != 0) return 0;
    if (f->n && strcmp(f->id, c->catalog_id) != 0) f->catalogs = 2;
    else if (!f->catalogs) f->catalogs = 1;
    f->n++;
    snprintf(f->id, sizeof(f->id), "%s", c->catalog_id);
    if (g_json) {
        J_OBJ(NULL);
        j_str("catalog_id", c->catalog_id);
        j_str("path", c->path);
        j_int("revision", c->revision);
        j_int("saved_ms", c->saved_ms);
        J_END();
    } else {
        char when[32];
        format_day(c->saved_ms, when, sizeof(when));
        fprintf(msg_out(), "  catalog %s: revision %lld, saved %s (%s)\n", c->catalog_id, (long long)c->revision, when, c->path);
    }
    /* Its older copies too, to fall back on. */
    add_try(f, c);
    char folder[4096];
    snprintf(folder, sizeof(folder), "%s", c->path);
    char *cut = strrchr(folder, '/');
    char *back = strrchr(folder, '\\');
    if (back && (!cut || back > cut)) cut = back;
    if (cut) {
        *cut = '\0';
        bd_find_catalog_revisions(folder, revision_cb, f);
    }
    return 0;
}

static int newest_first(const void *a, const void *b)
{
    const copy_try *x = a, *y = b;
    if (x->revision != y->revision) return x->revision > y->revision ? -1 : 1;
    if (x->saved_ms != y->saved_ms) return x->saved_ms > y->saved_ms ? -1 : 1;
    return 0;
}

static int missing_root_cb(void *ctx, const bd_source_info *s)
{
    if (!s->missing) return 0;
    (*(int *)ctx)++;
    fprintf(msg_out(), s->files_gone > 0 ? "  %s: the folder at %s holds other files\n" : "  %s was at %s, which is not there now\n",
            s->name, s->path);
    return 0;
}

/* Every argument that is not an option: as many as were given. */
static const char **g_pos;

static int cmd_recover(int argc, char **argv)
{
    const char *from = argv[2];
    const char **pos = g_pos;
    int npos = positional(argc, argv, pos, argc);
    if (npos < 1)
        return refuse(NULL, "recover needs the drive (or the catalog copy) and where to keep the new catalog");
    const char *dest = pos[npos - 1];
    if (path_exists(dest)) return refuse(NULL, "there is already a file there: give a new name for the recovered catalog");
    /* The whole last save of a catalog there, cut short before it got its
     * name: the recovered catalog's first save would write over it. */
    char cut[4200], why[9000];
    snprintf(cut, sizeof(cut), "%s.saving", dest);
    if (path_exists(cut)) {
        snprintf(why, sizeof(why),
                 "a save of a catalog at %s was cut short and left %s: open that catalog (any command does, such as "
                 "status), which finishes the save, or give another name for the recovered catalog",
                 dest, cut);
        return refuse(NULL, why);
    }
    copies_found f;
    memset(&f, 0, sizeof(f));
    f.want = opt(argc, argv, "--id");
    FILE *probe = fopen(from, "rb");
    int is_file = 0;
    if (probe) {
        /* A folder opens on some systems; only a file reads. */
        is_file = fgetc(probe) != EOF;
        fclose(probe);
    }
    if (g_json) J_OBJ(NULL);
    if (is_file) {
        if (npos > 1) { if (g_json) J_END(); return refuse(NULL, "give one catalog copy, or the drives to look on"); }
        bd_catalog_copy_info one = {"", from, 0, 0};
        add_try(&f, &one);
        f.n = 1;
    } else {
        if (g_json) J_ARR("found");
        for (int i = -1; i < npos - 1; i++) {
            const char *drive = i < 0 ? from : pos[i];
            if (!g_json) fprintf(msg_out(), "looking for catalog copies in %s\n", drive);
            bd_find_catalog_copies(drive, copies_cb, &f);
        }
        if (g_json) J_END_ARR();
        if (f.n == 0) {
            if (g_json) J_END();
            free(f.tries);
            return refuse(NULL, "no catalog copy was found there: a backup drive keeps them as "
                                "BRODALF/<catalog id>/catalog-r<revision>.brodalf");
        }
        if (f.catalogs > 1) {
            if (g_json) J_END();
            free(f.tries);
            return refuse(NULL, "these drives hold copies of more than one catalog: say which with --id ID");
        }
    }
    if (!f.ntries) {
        if (g_json) J_END();
        return die(NULL, "cannot list the catalog copies");
    }
    /* Newest first, across every drive; when one does not open, the half-made
     * catalog is removed and the next older one is tried. */
    qsort(f.tries, (size_t)f.ntries, sizeof(copy_try), newest_first);
    bd_catalog *cat = NULL;
    char secret[512] = "";
    int have_secret = 0, wrong = 0;
    const copy_try *used = NULL;
    bd_status s = BD_OK;
    for (int i = 0; i < f.ntries && !cat; i++) {
        const copy_try *t = &f.tries[i];
        if (i > 0 && !g_json)
            fprintf(msg_out(), "trying an older copy: revision %lld (%s)\n", (long long)t->revision, t->path);
        s = bd_catalog_recover(t->path, dest);
        if (s == BD_ERR_EXISTS) {
            /* A file, or a save cut short, turned up there meanwhile: not
             * this command's, left alone. */
            if (g_json) J_END();
            free(f.tries);
            return refuse(NULL, bd_open_error());
        }
        /* Made: what is at dest now is this command's (and only then is
         * it removed when it does not open). Not confirmed: it is there,
         * and is saved again below. */
        int made = s == BD_OK || s == BD_ERR_NOT_CONFIRMED, unconfirmed = s == BD_ERR_NOT_CONFIRMED;
        if (unconfirmed) s = BD_OK;
        if (s == BD_OK && bd_catalog_file_needs_passphrase(dest)) {
            if (!have_secret) {
                if (g_recovery && !bd_catalog_file_has_recovery_key(dest)) {
                    remove_made(dest);
                    if (g_json) J_END();
                    free(f.tries);
                    return refuse(NULL, "this catalog has no recovery key; recover it with the passphrase");
                }
                if ((g_recovery ? get_recovery_key(secret, sizeof(secret)) : get_passphrase(secret, sizeof(secret))) != 0) {
                    remove_made(dest);
                    if (g_json) J_END();
                    free(f.tries);
                    return 1;
                }
                have_secret = 1;
            }
            s = g_recovery ? bd_catalog_open_with_recovery(dest, secret, &cat) : bd_catalog_open_with(dest, secret, &cat);
        } else if (s == BD_OK) {
            s = bd_catalog_open(dest, &cat);
        }
        /* It opened, but may be damaged inside: SQLite's own check first. */
        if (s == BD_OK && bd_catalog_check_sound(cat) != BD_OK) {
            fprintf(stderr, "brodalf: revision %lld (%s) is damaged: %s\n", (long long)t->revision, t->path, bd_catalog_error(cat));
            close_cat(cat);
            cat = NULL;
            remove_made(dest);
            s = BD_ERR_FORMAT;
            continue;
        }
        if (s == BD_OK) {
            used = t;
            if (unconfirmed) bd_catalog_mark_changed(cat);
            break;
        }
        cat = NULL;
        fprintf(stderr, "brodalf: revision %lld (%s) does not open: %s\n", (long long)t->revision, t->path, bd_open_error());
        if (made) remove_made(dest);
        /* The same secret again and again: it is wrong, not the copies. */
        if (s == BD_ERR_PASSPHRASE && ++wrong >= 3) break;
    }
    memset(secret, 0, sizeof(secret));
    if (!cat) {
        if (g_json) J_END();
        free(f.tries);
        if (s == BD_ERR_PASSPHRASE)
            return refuse(NULL, g_recovery ? "the recovery key does not open the catalog copies"
                                           : "the passphrase does not open the catalog copies. A copy keeps the passphrase the"
                                             " database had when it was made, so it may open with an earlier one;"
                                             " --recovery-key unlocks with the recovery key instead");
        return refuse(NULL, "none of the catalog copies opens: they may all be damaged. Nothing was made");
    }
    if (g_recovery && bd_catalog_has_passphrase(cat)) said_recovery_key();
    char from_path[4096];
    snprintf(from_path, sizeof(from_path), "%s", used->path);
    int64_t from_rev = used->revision;
    int fell_back = used != &f.tries[0];
    free(f.tries);
    bd_applog("recovered the catalog from %s to %s", from_path, dest);
    if (fell_back && !g_json)
        fprintf(msg_out(), "the newer copies did not open, so this is revision %lld: files backed up after it was made are\n"
                           "not in it, and the next backup copies them again\n", (long long)from_rev);
    /* A catalog from a drive may hold anything: say which of its paths a
     * restore will not write. */
    int64_t unsafe = 0;
    if (bd_check_stored_paths(cat, log_line, NULL, &unsafe) != BD_OK) {
        if (g_json) J_END();
        return die(cat, "cannot look through the recovered catalog");
    }
    if (unsafe && !g_json)
        fprintf(msg_out(), "%lld paths in the recovered catalog could lead outside their folders; those files are never"
                           " restored or backed up\n", (long long)unsafe);
    /* A scan finds which roots are where they were; a missing one is left
     * as it was, nothing in it marked deleted. */
    bd_scan_stats st;
    memset(&st, 0, sizeof(st));
    bd_scan(cat, &st, log_line, NULL);
    if (g_json) {
        j_str("catalog", dest);
        j_str("from", from_path);
        j_int("revision", from_rev);
        j_bool("older_copy", fell_back);
        j_int("roots_missing", st.roots_missing);
        j_int("roots_found", st.roots_found);
        j_int("unsafe_paths", unsafe);
        J_END();
    } else {
        printf("recovered the catalog to %s from %s\n", dest, from_path);
    }
    int missing = 0;
    bd_list_sources(cat, missing_root_cb, &missing);
    if (missing) fprintf(msg_out(), "point those at where they are now with root-move, or restore them from the drives\n");
    if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
    close_cat(cat);
    return 0;
}

/* ---- Starred files, extra places, encrypted folders, pending ---------------- */

/* "2GB", "500 MB", "1.5T", "123" (bytes). -1 if not a size. */
static int64_t parse_size(const char *s)
{
    char *end;
    double v = strtod(s, &end);
    if (end == s || v < 0) return -1;
    while (*end == ' ') end++;
    double mul = 1;
    switch (*end) {
    case 'k': case 'K': mul = 1024.0; end++; break;
    case 'm': case 'M': mul = 1024.0 * 1024; end++; break;
    case 'g': case 'G': mul = 1024.0 * 1024 * 1024; end++; break;
    case 't': case 'T': mul = 1024.0 * 1024 * 1024 * 1024; end++; break;
    default: break;
    }
    if (*end == 'b' || *end == 'B') end++;
    if (*end) return -1;
    return (int64_t)(v * mul);
}

static int print_mark(void *ctx, const bd_mark_info *m)
{
    (void)ctx;
    char size[32];
    human_bytes(m->bytes, size, sizeof(size));
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", m->source_name);
        j_str("path", m->rel_path);
        j_bool("folder", m->is_dir);
        j_bool("found", m->found);
        j_int("files", m->files);
        j_int("bytes", m->bytes);
        J_END();
        return 0;
    }
    printf("  %s/%s%s  %lld file%s (%s)%s\n", m->source_name, m->rel_path, m->is_dir && m->rel_path[0] ? "/" : "",
           (long long)m->files, m->files == 1 ? "" : "s", size, m->found ? "" : "  [no longer in the catalog: moved or deleted]");
    return 0;
}

typedef struct { bd_catalog *cat; int shown; } places_ctx;

static int print_place(void *ctx, const bd_media_info *m)
{
    places_ctx *pc = ctx;
    if (!m->secondary || m->lost_ms) return 0;
    bd_place_status st;
    if (bd_place_status_get(pc->cat, m->media_id, &st) != BD_OK) return 0;
    pc->shown++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("place", m->label);
        j_str("folder", m->last_root);
        j_bool("connected", m->connected);
        j_bool("encrypted", m->encrypted);
        j_int("limit_bytes", st.limit_bytes);
        j_int("used_bytes", st.used_bytes);
        j_int("starred_files", st.starred_files);
        j_int("have_files", st.have_files);
        j_int("waiting_files", st.waiting_files);
        j_int("waiting_bytes", st.waiting_bytes);
        j_int("over_limit_files", st.over_limit_files);
        j_int("over_limit_bytes", st.over_limit_bytes);
        J_END();
        return 0;
    }
    char a[32], b[32];
    printf("%s%s%s\n", m->label, m->connected ? "  [connected]" : "", m->encrypted ? "  [encrypted]" : "");
    printf("  folder:   %s\n", m->last_root && m->last_root[0] ? m->last_root : "?");
    human_bytes(st.used_bytes, a, sizeof(a));
    if (st.limit_bytes > 0) {
        human_bytes(st.limit_bytes, b, sizeof(b));
        printf("  uses:     %s of the %s you allowed\n", a, b);
    } else {
        printf("  uses:     %s (no limit)\n", a);
    }
    printf("  starred:  %lld of %lld starred files are there as they are now\n", (long long)st.have_files,
           (long long)st.starred_files);
    if (st.waiting_files) {
        human_bytes(st.waiting_bytes, a, sizeof(a));
        printf("  waiting:  %lld file%s (%s) go there at its next backup\n", (long long)st.waiting_files,
               st.waiting_files == 1 ? "" : "s", a);
    }
    if (st.over_limit_files) {
        human_bytes(st.over_limit_bytes, a, sizeof(a));
        printf("  too big:  %lld starred file%s (%s) would go past the limit; raise it with place-limit\n",
               (long long)st.over_limit_files, st.over_limit_files == 1 ? "" : "s", a);
    }
    putchar('\n');
    return 0;
}

static int print_pending(void *ctx, const bd_pending_info *p)
{
    (void)ctx;
    char size[32];
    human_bytes(p->size, size, sizeof(size));
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", p->source_name);
        j_str("path", p->rel_path);
        j_int("size", p->size);
        j_int("copies", p->copies);
        j_int("places", p->places);
        j_bool("backed_up", p->backed_up);
        j_bool("new", p->is_new);
        j_bool("starred", p->starred);
        j_bool("encrypt", p->encrypt);
        J_END();
        return 0;
    }
    printf("  %s/%s  %s, %d cop%s in %d place%s%s%s\n", p->source_name, p->rel_path, size, p->copies,
           p->copies == 1 ? "y" : "ies", p->places, p->places == 1 ? "" : "s", p->starred ? ", starred" : "",
           p->encrypt ? ", encrypted" : "");
    return 0;
}

/* The oldest of the roots' last scans, which the backup copies from. */
static int64_t g_last_scan_ms;

/* The JSON fields or the lines for one drive's backup. */
static void print_backup_result(bd_catalog *cat, const char *label, const bd_backup_stats *bs)
{
    if (g_json) {
        J_OBJ(NULL);
        if (label) j_str("drive", label);
        j_int("files_copied", bs->files_copied);
        j_int("bytes_copied", bs->bytes_copied);
        j_int("files_already_there", bs->files_already_there);
        j_int("files_failed", bs->files_failed);
        j_int("files_no_room", bs->files_no_room);
        j_int("bytes_no_room", bs->bytes_no_room);
        j_int("copies_alongside", bs->copies_alongside);
        j_int("copies_repaired", bs->copies_repaired);
        j_int("files_rehashed", bs->files_rehashed);
        j_int("files_online_only", bs->files_online_only);
        j_int("files_too_big", bs->files_too_big);
        j_int("bytes_too_big", bs->bytes_too_big);
        if (bs->too_big_why) j_str("too_big_why", bs->too_big_why);
        j_int("files_bigger_than_drives", bs->files_bigger_than_drives);
        j_int("bytes_bigger_than_drives", bs->bytes_bigger_than_drives);
        j_int("files_need_passphrase", bs->files_need_passphrase);
        j_int("roots_left_out", bs->roots_left_out);
        j_int("catalog_revision", bs->catalog_revision);
        j_bool("catalog_copy_failed", bs->catalog_copy_failed);
        j_bool("newest_list_failed", bs->newest_list_failed);
        j_bool("catalog_damaged", bs->catalog_damaged);
        j_int("long_paths", bs->long_paths);
        j_int("folders_made", bs->folders_made);
        j_int("files_encrypted_by_windows_copied_plain", bs->files_efs_plain);
        report_in_use(cat, bs->files_in_use);
        J_END();
        return;
    }
    char size[32];
    const char *pre = label ? label : "backup";
    human_bytes(bs->bytes_copied, size, sizeof(size));
    if (!bs->files_copied && !bs->files_failed && !bs->files_no_room && !bs->files_need_passphrase && g_last_scan_ms > 0) {
        char when[32];
        format_day(g_last_scan_ms, when, sizeof(when));
        printf("%s: nothing to back up: up to date as of the scan of %s\n", pre, when);
    } else if (!bs->files_copied && !bs->files_failed && !bs->files_no_room && !bs->files_need_passphrase)
        printf("%s: nothing to back up: it holds every file as it was at the last scan\n", pre);
    else
        printf("%s: %lld copied (%s), %lld already there, %lld failed\n", pre, (long long)bs->files_copied, size,
               (long long)bs->files_already_there, (long long)bs->files_failed);
    if (bs->copies_alongside)
        printf("%lld went alongside an older copy (under .versions), so nothing was overwritten\n",
               (long long)bs->copies_alongside);
    if (bs->copies_repaired)
        printf("%lld damaged cop%s repaired: the good cop%s back at %s place, the damaged file%s moved aside under .versions\n",
               (long long)bs->copies_repaired, bs->copies_repaired == 1 ? "y" : "ies", bs->copies_repaired == 1 ? "y is" : "ies are",
               bs->copies_repaired == 1 ? "its" : "their", bs->copies_repaired == 1 ? "" : "s");
    if (bs->files_rehashed)
        printf("%lld had changed since the scan and were backed up as they are now\n", (long long)bs->files_rehashed);
    if (bs->folders_made)
        printf("%lld empty folder%s made on the drive, as in the backup roots\n", (long long)bs->folders_made,
               bs->folders_made == 1 ? "" : "s");
    if (bs->files_efs_plain)
        printf("%lld file%s encrypted by Windows %s copied without encryption, so anyone with this drive can read %s:\n"
               "set %s folder%s to be encrypted with encrypt-folder to encrypt the next copies\n",
               (long long)bs->files_efs_plain, bs->files_efs_plain == 1 ? "" : "s", bs->files_efs_plain == 1 ? "was" : "were",
               bs->files_efs_plain == 1 ? "it" : "them", bs->files_efs_plain == 1 ? "its" : "their",
               bs->files_efs_plain == 1 ? "" : "s");
    report_in_use(cat, bs->files_in_use);
    if (bs->files_online_only)
        printf("%lld online-only files (not on this PC) were not copied, so as not to download them\n",
               (long long)bs->files_online_only);
    if (bs->files_no_room) {
        human_bytes(bs->bytes_no_room, size, sizeof(size));
        printf("%lld file%s (%s) did not fit (the drive is full or a place reached its limit) and wait\n",
               (long long)bs->files_no_room, bs->files_no_room == 1 ? "" : "s", size);
    }
    if (bs->files_too_big) {
        human_bytes(bs->bytes_too_big, size, sizeof(size));
        printf("of those, %lld file%s (%s) did not fit because %s\n", (long long)bs->files_too_big,
               bs->files_too_big == 1 ? "" : "s", size, bs->too_big_why);
    }
    if (bs->files_bigger_than_drives) {
        human_bytes(bs->bytes_bigger_than_drives, size, sizeof(size));
        printf("of those, %lld file%s (%s) %s bigger than every backup drive you have: leave %s out (brodalf skip), or back %s up to a bigger drive\n",
               (long long)bs->files_bigger_than_drives, bs->files_bigger_than_drives == 1 ? "" : "s", size,
               bs->files_bigger_than_drives == 1 ? "is" : "are", bs->files_bigger_than_drives == 1 ? "it" : "them",
               bs->files_bigger_than_drives == 1 ? "it" : "them");
    }
    if (bs->files_need_passphrase)
        printf("%lld file%s in folders set to be encrypted wait%s for the passphrase: back up again with it to copy %s\n",
               (long long)bs->files_need_passphrase, bs->files_need_passphrase == 1 ? "" : "s",
               bs->files_need_passphrase == 1 ? "s" : "", bs->files_need_passphrase == 1 ? "it" : "them");
    if (bs->catalog_damaged)
        printf("the database on this PC is damaged, so it was not copied to the drive: the copies already there stay as "
               "they were. Recover it from a drive: brodalf-cli recover <drive> <new catalog>\n");
    else if (bs->catalog_copy_failed)
        printf("the database could not be copied to the drive, so no copy of it there knows what this backup copied: "
               "back up to it again to put one there\n");
    if (bs->newest_list_failed)
        printf("the list of where each file's newest copy is could not be written to the drive, so the list there misses "
               "this backup: back up to it again to put one there\n");
}

/* ---- Commands ------------------------------------------------------------ */

/* Files that could not be read or copied, did not fit, or wait for the
 * passphrase: exit 2. */
static int backup_problems(const bd_backup_stats *bs)
{
    return bs->files_failed > 0 || bs->files_no_room > 0 || bs->files_need_passphrase > 0 || bs->catalog_copy_failed ||
           bs->newest_list_failed;
}

/* Roots left out that are a problem to look at: not those set to wait for
 * their disk, which the user expects to be away. */
static int left_out_problem(void *ctx, const bd_root_left_out *r)
{
    if (r->why != BD_ROOT_WAITING) ++*(int *)ctx;
    return 0;
}

/* --plugged: the places to look for this catalog's drives. */
typedef struct { char *roots[300]; int n; } plug_roots;

static void plug_add(plug_roots *r, const char *root)
{
    if (r->n >= 300) return;
    for (int i = 0; i < r->n; i++)
        if (strcmp(r->roots[i], root) == 0) return;
    size_t len = strlen(root);
    char *copy = malloc(len + 1);
    if (!copy) return;
    memcpy(copy, root, len + 1);
    r->roots[r->n++] = copy;
}

/* Where each drive was last seen: a folder or a share used as a drive is
 * found there. */
static int plug_last_root(void *ctx, const bd_media_info *m)
{
    if (strcmp(m->kind, "drive") == 0 && !m->lost_ms && m->last_root && m->last_root[0]) plug_add(ctx, m->last_root);
    return 0;
}

#ifndef _WIN32
/* The folders under dir (and under those, depth 2): where removable disks
 * are mounted (/media/<user>/<disk>, /run/media/<user>/<disk>, /mnt/<disk>,
 * /Volumes/<disk>). */
static void plug_mounts(plug_roots *r, const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char sub[4096];
        snprintf(sub, sizeof(sub), "%s/%s", dir, e->d_name);
        plug_add(r, sub);
        if (depth > 1) plug_mounts(r, sub, depth - 1);
    }
    closedir(d);
}
#endif

/* The drive's ID file for this catalog is there: it is one of its drives. */
static int has_drive_id(bd_catalog *cat, const char *root)
{
    size_t n = strlen(root);
    int sep = n && (root[n - 1] == '/' || root[n - 1] == '\\');
#ifdef _WIN32
    const char *slash = "\\";
#else
    const char *slash = "/";
#endif
    char path[4400];
    snprintf(path, sizeof(path), "%s%sBRODALF%s%s%sBRODALF.media", root, sep ? "" : slash, slash, bd_catalog_uuid(cat), slash);
    return path_exists(path);
}

typedef struct { int64_t id; int lost, encrypted; } lost_ctx;

static int lost_cb(void *ctx, const bd_media_info *m)
{
    lost_ctx *l = ctx;
    if (m->media_id != l->id) return 0;
    l->lost = m->lost_ms != 0;
    l->encrypted = m->encrypted;
    return 1;
}

static int media_encrypted(bd_catalog *cat, int64_t id)
{
    lost_ctx l = {id, 0, 0};
    bd_list_media(cat, lost_cb, &l);
    return l.encrypted;
}

/* Connect every drive of the catalog that is plugged in (not those marked
 * lost or broken): found by its BRODALF\<catalog id>\BRODALF.media file on
 * every drive letter (Windows) or mounted disk (elsewhere), and where each
 * drive was last seen. How many, into ids. */
static int connect_plugged(bd_catalog *cat, int64_t *ids, int cap)
{
    plug_roots r;
    memset(&r, 0, sizeof(r));
    bd_list_media(cat, plug_last_root, &r);
#ifdef _WIN32
    DWORD mask = GetLogicalDrives();
    for (int i = 2; i < 26; i++) { /* not A: and B: */
        if (!(mask & (1u << i))) continue;
        wchar_t w[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
        UINT type = GetDriveTypeW(w);
        if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN || type == DRIVE_CDROM) continue;
        char root[4] = {(char)('A' + i), ':', '\\', 0};
        plug_add(&r, root);
    }
#else
    plug_mounts(&r, "/media", 2);
    plug_mounts(&r, "/run/media", 2);
    plug_mounts(&r, "/mnt", 1);
    plug_mounts(&r, "/Volumes", 1);
#endif
    int n = 0;
    for (int i = 0; i < r.n; i++) {
        int64_t id;
        if (n < cap && has_drive_id(cat, r.roots[i]) && connect_target(cat, r.roots[i], &id) == BD_OK) {
            lost_ctx l = {id, 0, 0};
            bd_list_media(cat, lost_cb, &l);
            int seen = l.lost;
            for (int k = 0; k < n; k++)
                if (ids[k] == id) seen = 1;
            if (!seen) {
                ids[n++] = id;
                fprintf(msg_out(), "\"%s\" is plugged in at %s\n", label_of(cat, id), r.roots[i]);
            }
        } else if (bd_media_locked(cat, r.roots[i], &id) && id) {
            fprintf(msg_out(), "note: \"%s\" is plugged in at %s but locked by BitLocker: unlock it in Explorer to back up to it\n",
                    label_of(cat, id), r.roots[i]);
        }
        free(r.roots[i]);
    }
    return n;
}

/* For a command that only reads the drives (tree, search, versions,
 * restore, restore-plan): the drives given with --drive, or without any,
 * every drive of the catalog found plugged in (where it was last seen, or
 * under the usual mount folders), so a drive that is plugged in is not
 * shown as offline (UX review 11). */
static int connect_reading(bd_catalog *cat, int argc, char **argv)
{
    if (opt(argc, argv, "--drive")) return connect_drives(cat, argc, argv);
    int64_t ids[64];
    connect_plugged(cat, ids, 64);
    return 0;
}

/* --shadow-copy for a backup: the files in use it met are copied out of
 * one shadow copy, taken once for the whole command (dir: the copies, for
 * shadow_done), and read again from there. */
typedef struct {
    int wanted, tried;
    char *dir;
} shadow_state;

static void shadow_done(bd_catalog *cat, shadow_state *sh)
{
    if (!sh->dir) return;
    bd_shadow_unstage(cat, sh->dir);
    free(sh->dir);
    sh->dir = NULL;
}

/* Only the files in use are read again, from their copies: a file never
 * read has no version yet to back up. */
static bd_status read_in_use_again(bd_catalog *cat, bd_scan_stats *st)
{
    bd_scan_opts so;
    memset(&so, 0, sizeof(so));
    so.in_use = 1;
    return bd_scan_ex(cat, &so, st, log_line, NULL);
}

/* The second run of a drive's backup, which only retried the files in use,
 * made one result with the first. */
static void retry_result(bd_backup_stats *bs, const bd_backup_stats *first)
{
    bs->files_considered = first->files_considered;
    bs->files_copied += first->files_copied;
    bs->bytes_copied += first->bytes_copied;
    bs->files_already_there += first->files_already_there;
    bs->files_failed += first->files_failed - first->files_in_use;
    bs->files_no_room = first->files_no_room;
    bs->bytes_no_room = first->bytes_no_room;
    bs->files_too_big = first->files_too_big;
    bs->bytes_too_big = first->bytes_too_big;
    bs->too_big_why = first->too_big_why;
    bs->files_bigger_than_drives = first->files_bigger_than_drives;
    bs->bytes_bigger_than_drives = first->bytes_bigger_than_drives;
    bs->copies_alongside += first->copies_alongside;
    bs->copies_repaired += first->copies_repaired;
    bs->files_rehashed += first->files_rehashed;
    bs->files_online_only = first->files_online_only;
    bs->files_need_passphrase = first->files_need_passphrase;
    bs->folders_made += first->folders_made;
    bs->files_efs_plain += first->files_efs_plain;
}

/* One drive's backup, retried with --shadow-copy for the files in use. The
 * drives after it read those files from the copies straight away. */
static bd_status backup_one(bd_catalog *cat, int64_t media_id, shadow_state *sh, bd_backup_stats *bs)
{
    bd_status s = bd_backup(cat, media_id, 0, bs, log_line, NULL);
    if (s != BD_OK || !sh->wanted || sh->tried || !bs->files_in_use) return s;
    sh->tried = 1;
    if (!shadow_stage(cat, bs->files_in_use, &sh->dir)) return s;
    bd_scan_stats sst;
    bd_backup_stats first = *bs;
    s = read_in_use_again(cat, &sst);
    if (s == BD_OK) s = bd_backup(cat, media_id, 0, bs, log_line, NULL);
    if (s == BD_OK) retry_result(bs, &first);
    else if (s != BD_ERR_CANCELLED) *bs = first;
    return s;
}

static int count_in_use(void *ctx, const char *path, int64_t size)
{
    (void)path;
    (void)size;
    ++*(int64_t *)ctx;
    return 0;
}

/* Several drives at once (--parallel): the files in use they met, from one
 * shadow copy, and every drive backed up again for them. */
static bd_status backup_many_retry(bd_catalog *cat, const int64_t *ids, int n, shadow_state *sh, bd_backup_stats *bs)
{
    int met = 0;
    for (int i = 0; i < n; i++) met |= bs[i].files_in_use > 0;
    if (!sh->wanted || sh->tried || !met) return BD_OK;
    sh->tried = 1;
    int64_t files = 0;
    bd_list_in_use(cat, count_in_use, &files);
    if (!shadow_stage(cat, files, &sh->dir)) return BD_OK;
    bd_scan_stats sst;
    bd_backup_stats again[16];
    bd_status s = read_in_use_again(cat, &sst);
    if (s == BD_OK) s = bd_backup_many(cat, ids, n, 0, again, log_line, NULL);
    if (s == BD_OK || s == BD_ERR_DRIVE_GONE)
        for (int i = 0; i < n; i++) {
            retry_result(&again[i], &bs[i]);
            bs[i] = again[i];
        }
    return s;
}

/* A backup refused: a drive marked lost or broken says how to count it
 * again, if it turned up. */
static int backup_refused(bd_catalog *cat, const int64_t *ids, int n)
{
    const char *e = bd_catalog_error(cat);
    if (!strstr(e, "marked lost or broken, so nothing is backed up")) return refuse(cat, e);
    char label[300] = "";
    if (e[0] == '"') {
        const char *end = strchr(e + 1, '"');
        if (end) snprintf(label, sizeof(label), "%.*s", (int)(end - e - 1), e + 1);
    } else if (n == 1) {
        snprintf(label, sizeof(label), "%s", label_of(cat, ids[0]));
    }
    if (!label[0]) return refuse(cat, e);
    char m[1800];
    snprintf(m, sizeof(m), "%s.\nIf it turned up again and works:  brodalf-cli drive-found %s \"%s\"", e, CATT("<catalog>"), label);
    return refuse(cat, m);
}

/* backup: to the drives named, or with --plugged to every drive of the
 * catalog that is plugged in. -1 when done (the caller saves and exits 0
 * or 2 by *problems); otherwise the exit code, the catalog closed. */
static int cmd_backup(bd_catalog *cat, int argc, char **argv, const char **pos, int npos, int *problems)
{
    int plugged = has_flag(argc, argv, "--plugged");
    if (plugged && npos) return refuse(cat, "give the drives, or --plugged, not both");
    if (!plugged && npos < 1) { usage(); close_cat(cat); return 1; }
    if (npos > 16) return refuse(cat, "back up to at most 16 drives at once");
    int64_t ids[16];
    int n = 0;
    if (plugged) {
        n = connect_plugged(cat, ids, 16);
        if (!n) return not_available(cat, "no backup drive of this catalog is plugged in, so nothing was backed up");
    } else {
        int missing = 0;
        for (int i = 0; i < npos; i++) {
            int64_t id;
            bd_status cs = connect_target(cat, pos[i], &id);
            if (cs == BD_ERR_NOT_FOUND && npos > 1) {
                /* The others are still backed up. */
                if (g_target_kind) fprintf(stderr, "brodalf: %s; not backed up\n", g_target_what);
                else
                    fprintf(stderr, "brodalf: %s: not backed up%s\n", bd_catalog_error(cat),
                            g_target_damaged ? " (set it up again: brodalf-cli drive ... --new, or --wiped NAME)" : " (is the drive plugged in?)");
                missing++;
                continue;
            }
            if (cs != BD_OK) return drive_refused(cat, cs);
            int twice = 0;
            for (int k = 0; k < n; k++)
                if (ids[k] == id) twice = 1;
            if (!twice) ids[n++] = id;
        }
        if (!n) return not_available(cat, "none of those drives is plugged in, so nothing was backed up");
        if (missing) *problems = 1;
    }

    /* The passphrase: an encrypted drive needs it, and folders set to be
     * encrypted do on any drive. Without it (none at hand, or wrong), the
     * encrypted drives are left out and the rest is backed up. */
    bd_backup_preview_info pv[16];
    for (int i = 0; i < n; i++)
        if (bd_backup_preview(cat, ids[i], 0, &pv[i]) != BD_OK) return die(cat, "cannot work out what the backup copies");
    if (bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat)) {
        int encrypted = 0, waiting = 0;
        for (int i = 0; i < n; i++) {
            if (media_encrypted(cat, ids[i])) encrypted = 1;
            else if (pv[i].files_need_passphrase) waiting = 1;
        }
        if ((encrypted || (waiting && secret_at_hand())) && ensure_unlocked(cat) == 0) {
            for (int i = 0; i < n; i++) bd_backup_preview(cat, ids[i], 0, &pv[i]);
        } else if (encrypted) {
            int kept = 0;
            for (int i = 0; i < n; i++) {
                if (media_encrypted(cat, ids[i])) {
                    fprintf(stderr, "brodalf: \"%s\" is encrypted and needs the passphrase, so it was not backed up\n",
                            label_of(cat, ids[i]));
                    continue;
                }
                ids[kept] = ids[i];
                pv[kept++] = pv[i];
            }
            if (!kept)
                return refuse(cat, "enter the passphrase to back up to an encrypted drive (for scripts: BRODALF_PASSPHRASE,"
                                   " or BRODALF_RECOVERY_KEY with --recovery-key)");
            n = kept;
            *problems = 1;
        }
    }

    /* Many files changed at once is what ransomware looks like: nothing is
     * copied until the user says so. */
    if (!has_flag(argc, argv, "--accept-changes")) {
        int changed = 0;
        for (int i = 0; i < n; i++) changed += pv[i].mass_change != 0;
        if (changed) {
            if (g_json) { J_OBJ(NULL); j_str("refused", "many files changed at once"); J_ARR("drives"); }
            for (int i = 0; i < n; i++)
                if (pv[i].mass_change) print_preview(NULL, label_of(cat, ids[i]), &pv[i]);
            if (g_json) { J_END_ARR(); J_END(); }
            const char *first = "";
            for (int i = 0; i < n && !first[0]; i++)
                if (pv[i].mass_change) first = label_of(cat, ids[i]);
            fprintf(stderr, "brodalf: many files changed at once, so nothing was backed up. Look at them first\n"
                            "(brodalf-cli changed %s \"%s\"); to back them up anyway, run the backup again with --accept-changes\n",
                    argv[2], first);
            set_cat(NULL);
            close_cat(cat);
            return 5;
        }
    }
    g_last_scan_ms = pv[0].last_scan_ms;
    if (!g_json) {
        int64_t hours = ((int64_t)time(NULL) * 1000 - g_last_scan_ms) / 3600000;
        if (g_last_scan_ms <= 0 && !pv[0].roots_left_out)
            fprintf(msg_out(), "the folders have not been scanned yet, so there is nothing to back up: scan first\n");
        else if (g_last_scan_ms > 0 && hours >= SCAN_OLD_HOURS)
            fprintf(msg_out(), "the last scan is %lld hours old: this backs up what it found; files changed since are\n"
                               "backed up once a scan finds them (scan first)\n", (long long)hours);
    }
    int bad_roots = 0;
    bd_list_roots_left_out(cat, 0, left_out_problem, &bad_roots, NULL);
    if (bad_roots) *problems = 1;

    bd_backup_stats bs[16];
    int named = n > 1 || plugged;
    shadow_state sh = {has_flag(argc, argv, "--shadow-copy"), 0, NULL};
    if (n == 1) {
        bd_status s = backup_one(cat, ids[0], &sh, &bs[0]);
        shadow_done(cat, &sh);
        if (s == BD_ERR_CANCELLED) {
            /* What it copied is on the drive: so is the catalog that knows it. */
            bd_catalog_copy_to_media(cat, ids[0]);
            return stopped(cat, "backup");
        }
        if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
        if (s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) return backup_refused(cat, ids, n);
        if (s != BD_OK) return die(cat, "backup failed");
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog after the backup");
        print_backup_result(cat, named ? label_of(cat, ids[0]) : NULL, &bs[0]);
        if (backup_problems(&bs[0])) *problems = 1;
        return -1;
    }
    /* Several drives: all at once, or one after another. */
    if (has_flag(argc, argv, "--parallel") || bd_option_get(cat, "parallel_copies") == 1) {
        bd_status s = bd_backup_many(cat, ids, n, 0, bs, log_line, NULL);
        if (s == BD_OK) s = backup_many_retry(cat, ids, n, &sh, bs);
        shadow_done(cat, &sh);
        if (s == BD_ERR_CANCELLED) {
            for (int i = 0; i < n; i++) bd_catalog_copy_to_media(cat, ids[i]);
            return stopped(cat, "backup");
        }
        if (s == BD_ERR_DRIVE_GONE) {
            /* The backup went on to the others: what each got, once saved. */
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog after the backup");
            for (int i = 0; i < n && !g_json; i++) print_backup_result(cat, label_of(cat, ids[i]), &bs[i]);
            return drive_gone(cat);
        }
        if (s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) return backup_refused(cat, ids, n);
        if (s != BD_OK) return die(cat, "backup failed");
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog after the backup");
        if (g_json) J_ARR(NULL);
        for (int i = 0; i < n; i++) {
            print_backup_result(cat, label_of(cat, ids[i]), &bs[i]);
            if (backup_problems(&bs[i])) *problems = 1;
        }
        if (g_json) J_END_ARR();
        return -1;
    }
    int gone = 0;
    if (g_json) J_ARR(NULL);
    for (int i = 0; i < n; i++) {
        bd_status s = backup_one(cat, ids[i], &sh, &bs[i]);
        if (s == BD_ERR_CANCELLED) {
            shadow_done(cat, &sh);
            bd_catalog_copy_to_media(cat, ids[i]);
            if (g_json) J_END_ARR();
            return stopped(cat, "backup");
        }
        if (s == BD_ERR_DRIVE_GONE || s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) {
            /* That drive only: the next ones are still backed up. */
            clear_progress();
            fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
            bd_applog("%s", bd_catalog_error(cat));
            if (s == BD_ERR_DRIVE_GONE) gone = 1;
            else *problems = 1;
            continue;
        }
        if (s != BD_OK) {
            shadow_done(cat, &sh);
            if (g_json) J_END_ARR();
            return die(cat, "backup failed");
        }
        if (save_catalog(cat) != BD_OK) {
            shadow_done(cat, &sh);
            if (g_json) J_END_ARR();
            return die_save(cat, "cannot save catalog after the backup");
        }
        print_backup_result(cat, label_of(cat, ids[i]), &bs[i]);
        if (backup_problems(&bs[i])) *problems = 1;
    }
    shadow_done(cat, &sh);
    if (g_json) J_END_ARR();
    if (gone) {
        /* A drive went away during its backup: what was copied is kept. */
        set_cat(NULL);
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
        forget_cut(cat);
        close_cat(cat);
        return 1;
    }
    return -1;
}

/* A command that only reads saves only what is more than readings: a
 * drive given with --drive leaves its free space and health figures to be
 * read again next time, not saved as a new revision (bd_catalog_save_changes). */
#define SAVE_CHANGES 2

static int run(int argc, char **argv)
{
    g_json = has_flag(argc, argv, "--json");
    if (argc < 2) {
        fputs(g_usage_text, stdout);
        return 1;
    }
    /* Help and the version: on stdout, done (exit 0). */
    if (strcmp(argv[1], "help") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        if (argc >= 3 && argv[2][0] != '-') {
            if (command_known(argv[2]) && command_help(stdout, argv[2])) return 0;
            const char *guess = command_near(argv[2]);
            fprintf(stderr, "brodalf: there is no command \"%s\"%s%s%s; brodalf-cli help lists them\n", argv[2],
                    guess ? " (did you mean \"" : "", guess ? guess : "", guess ? "\"?)" : "");
            return 1;
        }
        fputs(g_usage_text, stdout);
        return 0;
    }
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "version") == 0) {
        if (g_json) printf("{\"version\": \"%s\"}\n", bd_version());
        else printf("brodalf-cli %s\n", bd_version());
        return 0;
    }
    /* A command that does not exist is said before anything is opened. */
    if (!command_known(argv[1])) {
        const char *guess = command_near(argv[1]);
        fprintf(stderr, "brodalf: there is no command \"%s\"%s%s%s; brodalf-cli help lists them\n", argv[1],
                guess ? " (did you mean \"" : "", guess ? guess : "", guess ? "\"?)" : "");
        return 1;
    }
    g_cmd = argv[1];
    if (argc < 3) {
        fprintf(stderr, "brodalf: %s needs more than that. It takes:\n", argv[1]);
        command_help(stderr, argv[1]);
        return 1;
    }
    const char *cmd = argv[1], *path = argv[2];
    g_cat_path = path;
    bd_catalog *cat = NULL;
    char *log_path = bd_applog_default_path();
    bd_applog_open(log_path);
    free(log_path);
    bd_applog("brodalf-cli %s: %s %s", bd_version(), cmd, path);
    const char **pos = g_pos;
    int npos = positional(argc, argv, pos, argc);
    g_npos = npos;
    if (!options_known(argc, argv)) return 1;
    g_recovery = has_flag(argc, argv, "--recovery-key");

    if (strcmp(cmd, "recover") == 0) return cmd_recover(argc, argv);
    /* What a command needs after the catalog is checked before the catalog
     * is opened, so a mistake is said before any passphrase is asked for
     * (UX review 0.19.0, 5). Each command checks the rest itself. */
    {
        static const struct { const char *cmd; int min; } need[] = {
            {"root-stop", 1}, {"root-resume", 1}, {"root-move", 2}, {"search", 1}, {"drive-lost", 2},
            {"drive-found", 1}, {"encrypt-catalog", 1}, {"drive-test", 1}, {"compress", 1}, {"changed", 1},
            {"verify", 1}, {"star", 1}, {"unstar", 1}, {"encrypt-folder", 1}, {"plain-folder", 1},
            {"place", 2}, {"place-limit", 2}, {"versions", 1}, {"export", 1}, {"drive", 1},
            {"drive-location", 1}, {"drive-rename", 2}, {"restore-version", 1}};
        for (size_t i = 0; i < sizeof(need) / sizeof(need[0]); i++) {
            if (strcmp(cmd, need[i].cmd) != 0) continue;
            if (npos < need[i].min) {
                usage_because(NULL);
                return 1;
            }
        }
        if (strcmp(cmd, "encrypt-catalog") == 0 && strcmp(pos[0], "on") != 0 && strcmp(pos[0], "off") != 0) {
            usage_because("say on or off");
            return 1;
        }
    }
    const char *drive_id = opt(argc, argv, "--id");
    if (drive_id) {
        char *end = NULL;
        long long v = strtoll(drive_id, &end, 10);
        if (end == drive_id || *end || v <= 0) {
            fprintf(stderr, "brodalf: --id takes a drive's ID, a number (drives shows it when two drives share a name)\n");
            return 1;
        }
        g_drive_id = v;
    }

    if (strcmp(cmd, "new") == 0) {
        bd_status cs = bd_catalog_create(path, &cat);
        if (cs != BD_OK) return fail(NULL, cs, "cannot create catalog");
        tell_catalog_needs_check(path);
        int rc = add_roots(cat, pos, npos, has_flag(argc, argv, "--take-in"));
        if (rc) {
            /* The catalog was made for those folders: gone with them, so
             * the same command, put right, can make it (UX review D).
             * add_roots has let it go already. */
            if (bd_catalog_remove_empty(path) == BD_OK) fprintf(stderr, "No catalog was made.\n");
            return rc;
        }
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
        if (g_json) { J_OBJ(NULL); j_str("catalog", path); j_str("id", bd_catalog_uuid(cat)); J_END(); }
        else printf("created %s (catalog %s); %s\n", path, bd_catalog_uuid(cat), npos ? "scan it next" : "add folders to back up next");
        close_cat(cat);
        return 0;
    }

    /* A catalog's copy on a backup drive: opening it would save over it,
     * and nothing on a drive is ever changed. */
    if (bd_path_is_drive_copy(path))
        return refuse(NULL, "that is a copy of a catalog on a backup drive, and opening it would change it. To start\n"
                            "again from it, recover it to a new catalog:  brodalf-cli recover <that file> <new catalog>");
    /* Not there, but its last save is, cut short before it got its name:
     * opening finishes it, if it is whole. */
    char *saving = malloc(strlen(path) + 8);
    if (saving) sprintf(saving, "%s.saving", path);
    int cut_save = !path_exists(path) && saving && path_exists(saving);
    free(saving);
    if (!path_exists(path) && !cut_save) {
        fprintf(stderr, "brodalf: there is no catalog at %s.\n"
                        "If you lost it, recover it from a backup drive:  brodalf-cli recover <drive folder> %s\n"
                        "To start a new one:  brodalf-cli new %s <folder to back up>\n", path, path, path);
        return 1;
    }
    bd_status os;
    if (bd_catalog_file_needs_passphrase(path)) {
        if (g_recovery && !bd_catalog_file_has_recovery_key(path))
            return refuse(NULL, "this catalog has no recovery key; open it with the passphrase");
        char secret[512];
        if ((g_recovery ? get_recovery_key(secret, sizeof(secret)) : get_passphrase(secret, sizeof(secret))) != 0) return 1;
        os = g_recovery ? bd_catalog_open_with_recovery(path, secret, &cat) : bd_catalog_open_with(path, secret, &cat);
        memset(secret, 0, sizeof(secret));
        if (os == BD_OK && g_recovery) said_recovery_key();
    } else {
        os = bd_catalog_open(path, &cat);
    }
    /* Open in the window or another command: try again later. */
    if (os == BD_ERR_LOCKED) return not_available(NULL, bd_open_error());
    /* Damaged or cut short (by a power cut, say): a copy on a drive. */
    if (os != BD_OK && bd_open_damaged()) return open_damaged();
    /* A wrong passphrase or a file that is not a catalog: not a fault. */
    if (os == BD_ERR_PASSPHRASE || os == BD_ERR_FORMAT) return refuse(NULL, bd_open_error());
    /* A save cut short that is not whole: left as it is, said why. */
    if (os == BD_ERR_NOT_FOUND && cut_save) {
        clear_progress();
        fprintf(stderr, "brodalf: %s\nTo start again from the newest copy on a drive:  brodalf-cli recover <drive> <new catalog file>\n",
                bd_open_error());
        return 1;
    }
    if (os != BD_OK) return die(NULL, "cannot open catalog");
#ifdef _WIN32
    g_catalog_open = 1;
#endif
    tell_opened(cat);
    tell_catalog_needs_check(path);
    int save = 0; /* 1: save; SAVE_CHANGES: save only more than readings */
    int problems = 0; /* done, but with something to look at: exit 2 */
    set_cat(cat);
    signal(SIGINT, on_interrupt);
#ifndef _WIN32
    signal(SIGTERM, on_interrupt);
    signal(SIGHUP, on_interrupt);
#endif
    progress_state ps = {0, 0, NULL};
    if (!g_json && isatty(fileno(stderr))) bd_catalog_set_progress(cat, on_progress, &ps);
    if (strcmp(cmd, "deleted-ack") == 0 || strcmp(cmd, "deleted-forget") == 0 || strcmp(cmd, "versions") == 0 ||
        strcmp(cmd, "restore-version") == 0 || strcmp(cmd, "star") == 0 || strcmp(cmd, "unstar") == 0 ||
        strcmp(cmd, "encrypt-folder") == 0 || strcmp(cmd, "plain-folder") == 0)
        npos = g_npos = split_root_path(cat, pos, npos);

    if (strcmp(cmd, "add") == 0) {
        if (!npos) { usage(); close_cat(cat); return 1; }
        int rc = add_roots(cat, pos, npos, has_flag(argc, argv, "--take-in"));
        if (rc) return rc;
        if (g_json) { J_OBJ(NULL); j_int("added", npos); J_END(); }
        save = 1;
    } else if (strcmp(cmd, "roots") == 0 || strcmp(cmd, "sources") == 0) {
        bd_list_roots_left_out(cat, 0, collect_left, &g_left, NULL);
        if (g_json) J_ARR(NULL);
        bd_list_sources(cat, print_source, cat);
        if (g_json) J_END_ARR();
        int n_roots = 0;
        bd_list_sources(cat, count_sources_cb, &n_roots);
        if (!g_json && !n_roots) printf("no backup roots yet (to add one: brodalf-cli add %s <folder>)\n", path);
    } else if (strcmp(cmd, "root-stop") == 0 || strcmp(cmd, "root-resume") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t id = root_arg(cat, &pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int active = strcmp(cmd, "root-resume") == 0;
        bd_status as = bd_source_set_active(cat, id, active);
        if (as != BD_OK) return fail(cat, as, "cannot change the root");
        if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_bool("backed_up", active); J_END(); }
        else if (active) printf("%s is backed up again\n", pos[0]);
        else printf("%s is no longer scanned or backed up; its copies stay on the drives and still restore\n", pos[0]);
        save = 1;
    } else if (strcmp(cmd, "root-move") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        int64_t id = root_arg(cat, &pos[0]);
        if (!id) { close_cat(cat); return 1; }
        bd_status ms = bd_source_relocate(cat, id, pos[1]);
        if (ms != BD_OK) return fail(cat, ms, "cannot move the root");
        if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_str("path", pos[1]); J_END(); }
        else printf("%s is at %s now; it keeps its name, versions and copies (scan next)\n", pos[0], pos[1]);
        save = 1;
    } else if (strcmp(cmd, "wait") == 0) {
        if (npos < 2 || (strcmp(pos[1], "on") != 0 && strcmp(pos[1], "off") != 0)) {
            usage_because(npos < 2 ? "say on or off after the root's name" : "say on or off");
            close_cat(cat);
            return 1;
        }
        int64_t id = root_arg(cat, &pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int on = strcmp(pos[1], "on") == 0;
        bd_status ws = bd_source_wait_for_disk(cat, id, on);
        if (ws != BD_OK) return fail(cat, ws, "cannot change the root");
        if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_bool("wait_for_disk", on); J_END(); }
        else if (on)
            printf(CATF("%s waits for its disk or share: while it cannot be found, scans skip it without a word and backups\n"
                   "leave it out; nothing in it is marked deleted, and it is not looked for anywhere else. This stays on\n"
                   "until: brodalf-cli wait <catalog> %s off\n"), pos[0], pos[0]);
        else
            printf("%s no longer waits: a scan that cannot find it says so\n", pos[0]);
        save = 1;
    } else if (strcmp(cmd, "scan") == 0) {
        bd_scan_stats st;
        bd_scan_opts so = {has_flag(argc, argv, "--bitrot")};
        for (int i = 3; i + 1 < argc; i++) {
            if (strcmp(argv[i], "--gone") != 0) continue;
            int64_t id = source_id_by_name(cat, argv[i + 1]);
            if (!id) { close_cat(cat); return 1; }
            bd_source_accept_gone(cat, id);
        }
        bd_status s = bd_scan_ex(cat, &so, &st, log_line, NULL);
        char *shadow_dir = NULL;
        if (s == BD_OK && has_flag(argc, argv, "--shadow-copy") && shadow_stage(cat, st.files_in_use, &shadow_dir)) {
            /* Only those files are read again, from their copies. */
            bd_scan_stats again;
            so.in_use = 1;
            s = bd_scan_ex(cat, &so, &again, log_line, NULL);
            bd_shadow_unstage(cat, shadow_dir);
            free(shadow_dir);
            add_read_again(&st, &again);
        }
        if (s == BD_ERR_CANCELLED) return stopped(cat, "scan");
        if (s != BD_OK) return die(cat, "scan failed");
        damaged_ctx dc = {cat, argc, argv, 0, 0};
        /* Found by this bit-rot scan or an earlier one, and not right again yet. */
        int64_t listed = 0;
        bd_list_damaged(cat, count_damaged, &listed);
        /* Files Windows encrypts, whose copies on a plain drive would not be. */
        int64_t efs = 0, efs_plain = 0;
        bd_efs_files(cat, 0, &efs, &efs_plain);
        /* Many files changed at once: said now, while the user can look,
         * not only when a backup refuses. */
        int64_t held = 0, held_changed = 0;
        int mass = 0;
        bd_mass_change(cat, &held, &held_changed, &mass);
        if (g_json) {
            J_OBJ(NULL);
            j_int("files_seen", st.files_seen);
            j_int("folders_seen", st.dirs_seen);
            j_int("files_new", st.files_new);
            j_int("files_changed", st.files_changed);
            j_int("files_moved", st.files_moved);
            j_int("files_deleted", st.files_deleted);
            j_int("deleted_no_copy", st.deleted_no_copy);
            j_int("bytes_hashed", st.bytes_hashed);
            j_int("skipped", st.skipped);
            j_int("skipped_links", st.skipped_links);
            j_int("errors", st.errors);
            j_int("files_online_only", st.files_online_only);
            j_int("files_damaged", st.files_damaged);
            j_int("roots_missing", st.roots_missing);
            j_int("roots_emptied", st.roots_emptied);
            j_int("roots_found", st.roots_found);
            j_int("roots_back", st.roots_back);
            j_int("roots_waiting", st.roots_waiting);
            j_int("roots_stopped", st.roots_stopped);
            j_int("files_cloud_changed", st.files_cloud_changed);
            j_int("links_not_followed", st.links_not_followed);
            j_int("files_encrypted_by_windows", efs);
            j_int("files_encrypted_by_windows_not_by_brodalf", efs_plain);
            j_bool("mass_change", mass);
            if (listed) {
                J_ARR("damaged");
                bd_list_damaged(cat, print_damaged, &dc);
                J_END_ARR();
            }
            report_in_use(cat, st.files_in_use);
            J_END();
        } else {
            {
                char folders[64] = "";
                if (st.dirs_seen) snprintf(folders, sizeof(folders), " in %lld folder%s", (long long)st.dirs_seen, PL(st.dirs_seen));
                printf("scanned %lld file%s%s: %lld new, %lld changed, %lld moved or renamed, %lld deleted, %lld skipped, "
                       "%lld error%s\n",
                       (long long)st.files_seen, PL(st.files_seen), folders, (long long)st.files_new, (long long)st.files_changed,
                       (long long)st.files_moved, (long long)st.files_deleted, (long long)st.skipped, (long long)st.errors,
                       PL(st.errors));
            }
            int64_t not_found = st.roots_missing - st.roots_emptied - st.roots_waiting;
            if (not_found > 0)
                printf("%lld backup root%s not found and %s left as %s: plug in %s drive, or say where\n"
                       "%s now with root-move (roots shows which)\n",
                       (long long)not_found, not_found == 1 ? " was" : "s were", not_found == 1 ? "was" : "were",
                       not_found == 1 ? "it was" : "they were", not_found == 1 ? "its" : "their",
                       not_found == 1 ? "it is" : "they are");
            if (st.roots_found)
                printf("%lld backup root%s not where %s and %s found by %s files (the log says where)\n",
                       (long long)st.roots_found, st.roots_found == 1 ? " was" : "s were", st.roots_found == 1 ? "it was" : "they were",
                       st.roots_found == 1 ? "was" : "were", st.roots_found == 1 ? "its" : "their");
            if (st.roots_back)
                printf("%lld backup root%s found that way before %s %s old folder back, holding %s files: only one\n"
                       "is backed up. With root-move, point each root at the one that is real, the old folder or where it\n"
                       "is now (the log says which)\n",
                       (long long)st.roots_back, PL(st.roots_back), st.roots_back == 1 ? "has" : "have",
                       st.roots_back == 1 ? "its" : "their", st.roots_back == 1 ? "its" : "their");
            if (st.roots_emptied)
                printf("%lld backup root%s a folder that does not hold %s files (another folder with the same name?)\n"
                       "and %s left as %s: say where %s with root-move, restore %s, or if %s files\n"
                       "really were deleted, scan again with --gone ROOT\n",
                       (long long)st.roots_emptied, st.roots_emptied == 1 ? " has" : "s have", st.roots_emptied == 1 ? "its" : "their",
                       st.roots_emptied == 1 ? "was" : "were", st.roots_emptied == 1 ? "it was" : "they were",
                       st.roots_emptied == 1 ? "it is" : "they are", st.roots_emptied == 1 ? "it" : "them",
                       st.roots_emptied == 1 ? "its" : "their");
            if (st.roots_waiting)
                printf("%lld backup root%s for %s disk to be plugged in\n", (long long)st.roots_waiting,
                       st.roots_waiting == 1 ? " waits" : "s wait", st.roots_waiting == 1 ? "its" : "their");
            if (st.files_deleted) {
                int one = st.files_deleted == 1;
                char drives[120];
                if (!st.deleted_no_copy)
                    snprintf(drives, sizeof(drives), one ? "it has a copy on a drive" : "each has a copy on a drive");
                else if (st.deleted_no_copy == st.files_deleted)
                    snprintf(drives, sizeof(drives), one ? "it was never backed up" : "none of them was ever backed up");
                else
                    snprintf(drives, sizeof(drives), "%lld of them %s never backed up", (long long)st.deleted_no_copy,
                             st.deleted_no_copy == 1 ? "was" : "were");
                printf("%lld file%s deleted from %s folder%s (%s); %s in the catalog:\n"
                       "see %s with deleted, then keep %s (deleted-ack) or forget %s (deleted-forget)\n",
                       (long long)st.files_deleted, one ? " was" : "s were", one ? "its" : "their", one ? "" : "s", drives,
                       one ? "it stays" : "they stay", one ? "it" : "them", one ? "it" : "them", one ? "it" : "them");
            }
            report_in_use(cat, st.files_in_use);
            if (mass) {
                most_copies_ctx mc;
                memset(&mc, 0, sizeof(mc));
                bd_list_media(cat, most_copies_cb, &mc);
                char name[600] = "<drive name>";
                if (mc.label[0]) snprintf(name, sizeof(name), "\"%s\"", mc.label);
                printf("WARNING: %lld of the %lld files your drives hold have different contents now or are gone from\n"
                       "their folder. That is what ransomware encrypting your files looks like. If you did not expect\n"
                       "it, do not back up: look at them with\n"
                       "  brodalf-cli changed %s %s\n"
                       "and restore them from a drive with\n"
                       "  brodalf-cli restore %s <folder to restore to> --drive <where the drive is>\n",
                       (long long)held_changed, (long long)held, CATT("<catalog>"), name, CATT("<catalog>"));
            }
            if (st.files_online_only)
                printf("%lld file%s online-only (in the cloud, not on this PC) and %s left alone\n",
                       (long long)st.files_online_only, st.files_online_only == 1 ? " is" : "s are",
                       st.files_online_only == 1 ? "was" : "were");
            if (st.files_cloud_changed)
                printf("%lld of them changed in the cloud, so %s not backed up: set %s to\n"
                       "\"Always keep on this device\" and scan again\n", (long long)st.files_cloud_changed,
                       st.files_cloud_changed == 1 ? "its newest version is" : "their newest versions are",
                       st.files_cloud_changed == 1 ? "it" : "them");
            if (st.links_not_followed)
                printf("%lld link%s outside your backup roots and %s not followed, so what %s to is not\n"
                       "backed up (the log says where each leads): add it as a backup root\n", (long long)st.links_not_followed,
                       st.links_not_followed == 1 ? " leads" : "s lead", st.links_not_followed == 1 ? "was" : "were",
                       st.links_not_followed == 1 ? "it leads" : "they lead");
            if (efs_plain)
                printf("%lld file%s encrypted by Windows, but %s copies on drives that are not encrypted would not be:\n"
                       "set %s folder%s to be encrypted with encrypt-folder\n",
                       (long long)efs_plain, efs_plain == 1 ? " is" : "s are", efs_plain == 1 ? "its" : "their",
                       efs_plain == 1 ? "its" : "their", efs_plain == 1 ? "" : "s");
            if (listed) {
                printf("%lld file%s changed without %s size or modified time changing (a bit-rot scan found %s):\n"
                       "damage on this PC's disk, or a program that keeps a file's dates when it changes it?\n",
                       (long long)listed, PL(listed), listed == 1 ? "its" : "their", listed == 1 ? "it" : "them");
                bd_list_damaged(cat, print_damaged, &dc);
                if (dc.shown)
                    puts("if a change is yours, scan again with --accept ROOT/PATH to back up that version;\n"
                         "if not, restore the good copy from a drive");
            } else if (so.bitrot) {
                puts("no damaged files found");
            }
        }
        /* Also 2: cloud files changed elsewhere and links not followed
         * leave files the scan could not bring in for backup. */
        if (st.errors || st.files_in_use || st.roots_missing - st.roots_waiting > 0 || dc.shown || st.files_cloud_changed ||
            st.links_not_followed)
            problems = 1;
        save = 1;
    } else if (strcmp(cmd, "deleted") == 0) {
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        int64_t count = 0;
        int starred = 0;
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_deleted(cat, source_id, has_flag(argc, argv, "--new"), print_deleted, &starred, &count);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list deleted files");
        if (!g_json) {
            if (!count) puts("no deleted files");
            else {
                /* The star is explained only when one is shown. */
                if (starred) puts("(* not marked as seen yet)");
                puts("keep them listed with deleted-ack, or stop tracking them with deleted-forget;\n"
                     "restore them with restore --deleted");
            }
        }
    } else if (strcmp(cmd, "deleted-ack") == 0 || strcmp(cmd, "deleted-forget") == 0) {
        int forget = strcmp(cmd, "deleted-forget") == 0, all = has_flag(argc, argv, "--all");
        int64_t node = 0;
        if (!all) {
            if (npos < 2) { usage(); close_cat(cat); return 1; }
            int64_t sid = root_arg(cat, &pos[0]);
            if (!sid) { close_cat(cat); return 1; }
            bd_status fs = bd_find_node(cat, sid, pos[1], &node);
            if (fs != BD_OK) return fail(cat, fs, "cannot find the file");
        }
        if (forget && all) {
            int64_t count = 0;
            bd_list_deleted(cat, 0, 0, NULL, NULL, &count);
            char q[400];
            snprintf(q, sizeof(q),
                     "Stop tracking all %lld deleted file%s? %s on the drives, but on an encrypted drive, or one that\n"
                     "hides names, BRODALF can no longer find or restore %s.",
                     (long long)count, count == 1 ? "" : "s", count == 1 ? "Its copies stay" : "Their copies stay",
                     count == 1 ? "it" : "them");
            if (!confirm_typed(argc, argv, q, "forget")) { close_cat(cat); return 1; }
        }
        int64_t forgotten = 0;
        bd_status s = forget ? bd_deleted_forget(cat, node, &forgotten) : bd_deleted_ack(cat, node);
        if (s == BD_ERR_INVALID) return refuse(cat, "that file is not deleted");
        if (s != BD_OK) return die(cat, forget ? "cannot forget the deleted files" : "cannot mark the deleted files");
        if (g_json) { J_OBJ(NULL); j_int(forget ? "forgotten" : "marked", forget ? forgotten : 1); J_END(); }
        else if (forget)
            printf("stopped tracking %lld deleted file%s; %s on the drives (but not restorable with BRODALF from an\n"
                   "encrypted drive)\n",
                   (long long)forgotten, forgotten == 1 ? "" : "s", forgotten == 1 ? "its copies stay" : "their copies stay");
        else printf("marked as seen; they stay in the catalog with the drives that hold them\n");
        save = 1;
    } else if (strcmp(cmd, "drive") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t id;
        /* Locked is not wiped, nor a new disk: nothing on it can be read. */
        if (bd_media_locked(cat, pos[0], &id)) {
            char m[1200];
            if (id) snprintf(m, sizeof(m), "\"%s\" (at %s) is locked by BitLocker: unlock it in Explorer, then run this again; nothing was set up",
                             label_of(cat, id), pos[0]);
            else snprintf(m, sizeof(m), "the disk at %s is locked by BitLocker: unlock it in Explorer, then run this again; nothing was set up", pos[0]);
            return not_available(cat, m);
        }
        int hide = has_flag(argc, argv, "--hide-names");
        int encrypt = has_flag(argc, argv, "--encrypt") || hide;
        const char *wiped_label = opt(argc, argv, "--wiped");
        const char *same_label = opt(argc, argv, "--same");
        int is_new = has_flag(argc, argv, "--new");
        if (same_label && (wiped_label || is_new)) return refuse(cat, "give one of --same, --wiped and --new");
        if (wiped_label && is_new) return refuse(cat, "give --wiped or --new, not both");
        /* --wiped and --same keep the drive's own name: no new one is needed. */
        if (npos < 2 && !same_label && !wiped_label) {
            usage_because("give the drive a name");
            close_cat(cat);
            return 1;
        }
        if (npos >= 2 && (same_label || wiped_label) && strcmp(pos[1], same_label ? same_label : wiped_label) != 0)
            fprintf(msg_out(), "note: the drive keeps its own name, \"%s\"; \"%s\" is not used (to rename it: drive-rename)\n",
                    same_label ? same_label : wiped_label, pos[1]);
        if ((wiped_label || same_label) && encrypt) {
            char m[200];
            snprintf(m, sizeof(m), "a drive set up again with %s keeps its own encryption: leave out --encrypt and --hide-names",
                     same_label ? "--same" : "--wiped");
            return refuse(cat, m);
        }
        /* A damaged ID file is set aside (kept, never deleted) only on
         * --same, --wiped or --new, the yes to set the disk up again. */
        int damaged = bd_media_id_damaged(cat, pos[0]) == 1;
        if (damaged && !wiped_label && !same_label && !is_new) {
            char m[1600];
            snprintf(m, sizeof(m),
                     "the drive ID file on %s is damaged (cut short as it was written, or spoiled), so it cannot be told which\n"
                     "drive this is; nothing was set up. Add --same NAME if it is that drive with its copies still on it (they\n"
                     "keep counting, and are read back to be sure), --wiped NAME if it is that drive wiped (its copies are\n"
                     "marked missing and it is backed up to again as that drive), or --new to set it up as a new drive. Each\n"
                     "first moves the damaged file aside as " "BRODALF.media.damaged; it is kept, never deleted",
                     pos[0]);
            return refuse(cat, m);
        }
        char *folder = catalog_folder(cat, pos[0]);
        if (!folder) return die(cat, "out of memory");
        /* This catalog's folder, with copies of the catalog that backups
         * put there, and no ID file: a drive backed up to before, whose ID
         * file went, is not taken for a new disk unasked (its copies would
         * count twice). A folder with none, as a setup cut short leaves,
         * is set up as before. */
        if (!damaged && !wiped_label && !same_label && !is_new && path_exists(folder)) {
            char *idf = malloc(strlen(folder) + 16);
            int none = idf && (sprintf(idf, "%s/BRODALF.media", folder), !path_exists(idf));
            free(idf);
            int backed_up = 0;
            if (none) bd_find_catalog_copies(folder, found_copy_cb, &backed_up);
            if (backed_up) {
                free(folder);
                char m[1600];
                snprintf(m, sizeof(m),
                         "%s holds this catalog's BRODALF folder, with copies of the catalog, but no drive ID file, so it\n"
                         "cannot be told which drive it is; nothing was set up. Add --same NAME if it is that drive with its\n"
                         "copies still on it (they keep counting, and are read back to be sure), or --new to set it up as a\n"
                         "new drive",
                         pos[0]);
                return refuse(cat, m);
            }
        }
        if (same_label) {
            int64_t same = media_id_to_change(cat, same_label);
            if (!same) { free(folder); close_cat(cat); return 1; }
            wiped_ctx w;
            memset(&w, 0, sizeof(w));
            w.id = same;
            bd_list_media(cat, wiped_cb, &w);
            if (!w.found || w.secondary) { free(folder); return refuse(cat, "--same takes the name of a backup drive (drives lists them)"); }
            if (w.lost) {
                free(folder);
                char m[700];
                snprintf(m, sizeof(m), "\"%s\" is marked lost or broken: first, if it turned up again,  brodalf-cli drive-found %s \"%s\"",
                         w.label, CATT("<catalog>"), w.label);
                return refuse(cat, m);
            }
            /* Asked before anything is moved: without this catalog's folder
             * the disk does not hold the drive's copies. */
            int have_folder = path_exists(folder);
            free(folder);
            if (!have_folder) {
                char m[1200];
                snprintf(m, sizeof(m), "%s has no BRODALF folder for this catalog, so it does not hold the copies of \"%s\"; nothing "
                                       "was changed. If it is that drive, wiped, use --wiped \"%s\" instead",
                         pos[0], w.label, w.label);
                return refuse(cat, m);
            }
            char q[1200];
            snprintf(q, sizeof(q), "Set up the disk at %s again as \"%s\", with its copies still on it? Its drive ID file is written\n"
                                   "back, and its %lld copies keep counting; each is due to be read back to be sure it is whole. %s",
                     pos[0], w.label, (long long)w.copies,
                     damaged ? "Its damaged drive ID file is moved aside, kept; nothing else on the disk is touched."
                             : "Nothing else on the disk is touched.");
            if (!confirm_typed(argc, argv, q, w.label)) { close_cat(cat); return 1; }
            char *aside_same = NULL;
            if (damaged && bd_media_id_set_aside(cat, pos[0], &aside_same) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            if (aside_same) fprintf(msg_out(), "moved the damaged drive ID file aside as %s\n", aside_same);
            free(aside_same);
            if (bd_media_id_rewrite(cat, same, pos[0]) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            const char *location = opt(argc, argv, "--location");
            if (location && bd_media_set_location(cat, same, location) != BD_OK) return die(cat, "cannot set location");
            if (save_catalog(cat) != BD_OK)
                return die_save(cat, "cannot save catalog (the drive ID file is written back, so the drive is known again)");
            if (g_json) { J_OBJ(NULL); j_int("id", same); j_str("label", w.label); j_bool("same", 1); j_int("copies", w.copies); J_END(); }
            else printf("set up %s again as \"%s\"; its %lld copies keep counting\n", pos[0], w.label, (long long)w.copies);
            fprintf(msg_out(), CATF("To be sure they are whole, read them back: brodalf-cli verify <catalog> %s --unread\n"), pos[0]);
            save = 1;
            goto drive_done;
        }
        free(folder);
        char *aside = NULL;
        int64_t wiped = 0;
        if (wiped_label) {
            if (!(wiped = media_id_to_change(cat, wiped_label))) { close_cat(cat); return 1; }
        } else if (!has_flag(argc, argv, "--new")) {
            int r = ask_maybe_erased(cat, pos[0], pos[1], &wiped);
            if (r != 0) { close_cat(cat); return 1; }
        }
        if (wiped) {
            wiped_ctx w;
            memset(&w, 0, sizeof(w));
            w.id = wiped;
            bd_list_media(cat, wiped_cb, &w);
            if (!w.found || w.secondary) return refuse(cat, "--wiped takes the name of a backup drive (drives lists them)");
            if (w.lost) {
                char m[700];
                snprintf(m, sizeof(m), "\"%s\" is marked lost or broken: first, if it turned up again,  brodalf-cli drive-found %s \"%s\"",
                         w.label, CATT("<catalog>"), w.label);
                return refuse(cat, m);
            }
            if (wiped_label) {
                char q[1200];
                snprintf(q, sizeof(q), "Set up the disk at %s again as \"%s\", wiped? The %lld copies recorded on it are marked missing:\n"
                                       "they stop counting, and the next backup copies those files to it again. %s",
                         pos[0], w.label, (long long)w.copies,
                         damaged ? "Its damaged drive ID file is moved aside, kept; nothing else on the disk is touched."
                                 : "Nothing else on the disk is touched.");
                if (!confirm_typed(argc, argv, q, w.label)) { close_cat(cat); return 1; }
            }
            if (w.encrypted && ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
            if (damaged && bd_media_id_set_aside(cat, pos[0], &aside) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            if (aside) fprintf(msg_out(), "moved the damaged drive ID file aside as %s\n", aside);
            free(aside);
            if (bd_media_erased(cat, wiped, pos[0]) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            const char *location = opt(argc, argv, "--location");
            if (location && bd_media_set_location(cat, wiped, location) != BD_OK) return die(cat, "cannot set location");
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the drive was not set up again");
            if (g_json) { J_OBJ(NULL); j_int("id", wiped); j_str("label", w.label); j_bool("wiped", 1); j_int("copies_missing", w.copies); J_END(); }
            else printf("set up %s again as \"%s\"; its %lld old copies are marked missing, and the next backup copies those files to it again\n",
                        pos[0], w.label, (long long)w.copies);
            save = 1;
            goto drive_done;
        }
        if (bd_media_named(cat, pos[1], 0)) {
            char m[700];
            snprintf(m, sizeof(m), "a drive or place is already called \"%s\": give this one another name (drives lists them)",
                     label_of(cat, bd_media_named(cat, pos[1], 0)));
            return refuse(cat, m);
        }
        if (encrypt && !bd_catalog_has_passphrase(cat)) {
            char pass[512];
            if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
            bd_status s = bd_catalog_set_passphrase(cat, pass);
            memset(pass, 0, sizeof(pass));
            if (s != BD_OK) return fail(cat, s, "cannot set passphrase");
            suggest_recovery_key(cat);
        } else if (encrypt && ensure_unlocked(cat) != 0) {
            close_cat(cat);
            return 1;
        }
        if (damaged && bd_media_id_set_aside(cat, pos[0], &aside) != BD_OK) return refuse(cat, bd_catalog_error(cat));
        if (aside) fprintf(msg_out(), "moved the damaged drive ID file aside as %s\n", aside);
        free(aside);
        bd_status ms = bd_media_init(cat, pos[0], pos[1], (encrypt ? BD_MEDIA_ENCRYPTED : 0) | (hide ? BD_MEDIA_HIDE_NAMES : 0), &id);
        if (ms != BD_OK) return fail(cat, ms, "cannot set up drive");
        tell_drive_needs_check(cat, id, pos[0]);
        tell_drive_does_not_count(cat, id);
        const char *location = opt(argc, argv, "--location");
        if (location && bd_media_set_location(cat, id, location) != BD_OK) return die(cat, "cannot set location");
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the drive was not set up");
        if (g_json) { J_OBJ(NULL); j_int("id", id); j_str("label", pos[1]); j_bool("encrypted", encrypt); j_bool("hide_names", hide); J_END(); }
        else {
            printf("set up %s as \"%s\"%s\n", pos[0], pos[1], hide ? ", encrypted, with file and folder names hidden" : encrypt ? ", encrypted" : "");
            printf(CATF("Some drives, mostly cheap USB sticks and memory cards, hold less than they say. To test this one\n"
                   "before its first backup: brodalf-cli drive-test <catalog> %s write\n"), pos[0]);
        }
        save = 1;
    drive_done:;
    } else if (strcmp(cmd, "option") == 0) {
        static const char *const names[] = {"check_days", "verify_days", "reserve_mb", "low_priority", "parallel_copies"};
        static const char *const takes[] = {"a whole number of days", "a whole number of days",
                                            "a size, like 512MB or 2GB (a number alone is megabytes)", "0 or 1", "0 or 1"};
        int only = -1;
        for (int i = 0; npos >= 1 && i < 5; i++)
            if (strcmp(pos[0], names[i]) == 0) only = i;
        if (npos >= 1 && only < 0) {
            fprintf(stderr, CATF("brodalf: there is no option called \"%s\"; option <catalog> lists them\n"), pos[0]);
            close_cat(cat);
            return 1;
        }
        if (npos >= 2) {
            long long v = 0;
            int ok = parse_whole(pos[1], &v);
            if (!ok && only == 2) {
                /* reserve_mb also takes a size: "1GB" is 1024, not 1. */
                int64_t bytes = parse_size(pos[1]);
                if (bytes >= 0) {
                    v = (bytes + 512 * 1024) / (1024 * 1024);
                    ok = 1;
                }
            }
            if (!ok || v < INT_MIN || v > INT_MAX) {
                fprintf(stderr, "brodalf: %s takes %s, not \"%s\"; nothing was changed\n", names[only], takes[only], pos[1]);
                close_cat(cat);
                return 1;
            }
            if (bd_option_set(cat, pos[0], (int)v) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            save = 1;
        }
        static const char *const help[] = {
            "offer a check of a drive whose oldest copy was last read back this many days ago (0: never)",
            "verify reads back copies not read back in this many days (0: all)",
            "space kept free on every drive so the newest catalog always fits there",
            "1: run jobs in the background so the PC stays usable; 0: full speed",
            "1: a backup to several drives writes to all at once (each file is read once, but the PC's\n"
            "                       USB, memory and processor work harder and it goes at the slowest drive's pace);\n"
            "                       0: one drive after another"};
        if (g_json) J_OBJ(NULL);
        for (int i = 0; i < 5; i++) {
            if (only >= 0 && i != only) continue; /* option <catalog> NAME: that one */
            if (g_json) j_int(names[i], bd_option_get(cat, names[i]));
            else printf("%-15s %-4d %s\n", names[i], bd_option_get(cat, names[i]), help[i]);
        }
        if (g_json) J_END();
    } else if (strcmp(cmd, "search") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        if (connect_reading(cat, argc, argv) != 0) { close_cat(cat); return 1; }
        char text[1024] = "";
        for (int i = 0; i < npos; i++)
            snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%s", i ? " " : "", pos[i]);
        int found = 0;
        if (g_json) J_ARR(NULL);
        bd_status s = bd_search(cat, text, 0, print_search, &found);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "search failed");
        if (!found && !g_json) puts("nothing matches");
        save = SAVE_CHANGES;
    } else if (strcmp(cmd, "target") == 0) {
        bd_target t;
        bd_target_get(cat, &t);
        if (npos >= 2) {
            long long c = 0, p = 0;
            if (!parse_whole(pos[0], &c) || !parse_whole(pos[1], &p) || c < 0 || p < 0 || c > INT_MAX || p > INT_MAX) {
                fprintf(stderr, "%s", CATT("brodalf: target takes two whole numbers, the copies and the places (like: target <catalog> 2 2);\n"
                                "nothing was changed\n"));
                close_cat(cat);
                return 1;
            }
            t.copies = (int)c;
            t.places = (int)p;
            if (bd_target_set(cat, &t) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the target was not changed");
            save = 1;
        } else if (npos == 1) { usage_because("give two numbers, the copies and the places, or none to show them"); close_cat(cat); return 1; }
        if (g_json) { J_OBJ(NULL); j_int("copies", t.copies); j_int("places", t.places); J_END(); }
        else printf("target: %d %s of every file, in %d different %s\n", t.copies, t.copies == 1 ? "copy" : "copies",
                    t.places, t.places == 1 ? "place" : "places");
    } else if (strcmp(cmd, "sets") == 0) {
        bd_set_progress sets[16];
        int n = 0;
        if (bd_backup_sets(cat, sets, 16, &n) != BD_OK) return die(cat, "cannot work out the backup sets");
        if (g_json) {
            J_ARR(NULL);
            for (int i = 0; i < n && i < 16; i++) {
                const bd_set_progress *p = &sets[i];
                J_OBJ(NULL);
                j_int("set", p->set);
                j_int("files_done", p->files_done);
                j_int("files_total", p->files_total);
                j_int("bytes_done", p->bytes_done);
                j_int("bytes_total", p->bytes_total);
                j_int("files_read_back", p->files_read_back);
                j_int("bytes_read_back", p->bytes_read_back);
                J_END();
            }
            J_END_ARR();
        } else {
            print_sets(sets, n < 16 ? n : 16);
        }
    } else if (strcmp(cmd, "at-risk") == 0) {
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        if (print_risk_stats(cat, source_id, has_flag(argc, argv, "--all"))) problems = 1;
    } else if (strcmp(cmd, "largest") == 0) {
        long long n = 20;
        if (npos && (!parse_whole(pos[0], &n) || n <= 0 || n > 1000000)) {
            fprintf(stderr, "brodalf: largest takes how many to list, a whole number (like 20), not \"%s\"\n", pos[0]);
            close_cat(cat);
            return 1;
        }
        int limit = (int)n;
        risk_print rp = {0, 0};
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_largest(cat, limit, print_risk, &rp);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list the largest files");
    } else if (strcmp(cmd, "old-versions") == 0) {
        long long n = 20;
        if (npos && (!parse_whole(pos[0], &n) || n <= 0 || n > 1000000)) {
            fprintf(stderr, "brodalf: old-versions takes how many to list, a whole number (like 20), not \"%s\"\n", pos[0]);
            close_cat(cat);
            return 1;
        }
        int limit = (int)n;
        versions_print vp = {0};
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_version_space(cat, limit, print_version_space, &vp);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list the older versions");
        if (!g_json && !vp.shown) puts("No file has an older version on your drives yet.");
        else if (!g_json)
            puts(CATT("To stop backing one up: skip <catalog> --root ROOT --add \"/PATH\". Nothing is deleted: the copies\n"
                 "already on your drives stay there and still restore."));
    } else if (strcmp(cmd, "leftovers") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t media_id = 0, n = 0, bytes = 0;
        bd_status cs = connect_target(cat, pos[0], &media_id);
        if (cs != BD_OK) return drive_refused(cat, cs);
        if (bd_media_leftovers(cat, media_id, &n, &bytes) != BD_OK) return die(cat, "cannot look for half-written files");
        int remove = has_flag(argc, argv, "--remove");
        char size[32];
        human_bytes(bytes, size, sizeof(size));
        const char *label = label_of(cat, media_id);
        int64_t removed = 0;
        /* Said as the drive was connected (tell_drive_needs_check). */
        if (n && remove && bd_media_needs_check(cat, media_id) == 1)
            return refuse(cat, "nothing was removed: " BD_WHY_NEEDS_CHECK);
        if (n && remove) {
            char q[1200];
            snprintf(q, sizeof(q),
                     n == 1 ? "Remove the half-written file BRODALF left on \"%s\"? A copy to it stopped partway, for example\n"
                              "at a power cut, and left %lld file ending in .brodalf-tmp (%s). It is BRODALF's own, not one of\n"
                              "your files or copies, and nothing else is removed."
                            : "Remove the half-written files BRODALF left on \"%s\"? Copies to it stopped partway, for example\n"
                              "at a power cut, and left %lld files ending in .brodalf-tmp (%s). They are BRODALF's own, not\n"
                              "your files or copies, and nothing else is removed.",
                     label, (long long)n, size);
            if (!confirm_typed(argc, argv, q, "remove")) { close_cat(cat); return 1; }
            if (bd_media_remove_leftovers(cat, media_id, &removed) != BD_OK) return die(cat, "cannot remove the half-written files");
        }
        if (g_json) {
            J_OBJ(NULL);
            j_str("drive", label);
            j_int("leftovers", n);
            j_int("leftover_bytes", bytes);
            j_int("removed", removed);
            J_END();
        } else if (!n) {
            printf("no half-written files on \"%s\"\n", label);
        } else if (remove) {
            printf(removed == 1 ? "Removed %lld half-written file from the drive.\n" : "Removed %lld half-written files from the drive.\n",
                   (long long)removed);
        } else {
            /* On a drive that needs a check (said as it was connected),
             * they stay until it is checked. */
            int kept = bd_media_needs_check(cat, media_id) == 1;
            printf(n == 1 ? "%lld half-written file (%s) from a copy that stopped is on \"%s\": a file ending in .brodalf-tmp, BRODALF's\n"
                            "own, not one of your files or copies. %s"
                          : "%lld half-written files (%s) from a copy that stopped are on \"%s\": files ending in .brodalf-tmp,\n"
                            "BRODALF's own, not your files or copies. %s",
                   (long long)n, size, label,
                   kept ? (n == 1 ? "It stays until the drive is checked; then, to remove it (and nothing else): add --remove\n"
                                  : "They stay until the drive is checked; then, to remove them (and nothing else): add --remove\n")
                        : (n == 1 ? "To remove it (and nothing else): add --remove\n"
                                  : "To remove them (and nothing else): add --remove\n"));
        }
        save = 1;
    } else if (strcmp(cmd, "drives") == 0) {
        if (g_json) J_ARR(NULL);
        bd_list_media(cat, print_drive, cat);
        if (g_json) J_END_ARR();
    } else if (strcmp(cmd, "drive-location") == 0 || strcmp(cmd, "drive-rename") == 0) {
        int rename = strcmp(cmd, "drive-rename") == 0;
        if (npos < (rename ? 2 : 1)) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        bd_status s = rename ? bd_media_rename(cat, id, pos[1]) : bd_media_set_location(cat, id, npos > 1 ? pos[1] : NULL);
        if (s == BD_ERR_EXISTS || s == BD_ERR_INVALID) return refuse(cat, bd_catalog_error(cat));
        if (s != BD_OK) return die(cat, "cannot change the drive");
        if (g_json) { J_OBJ(NULL); j_bool("changed", 1); J_END(); }
        else if (rename) printf("renamed \"%s\" to \"%s\"\n", pos[0], pos[1]);
        else if (npos > 1) printf("\"%s\" is kept in: %s\n", pos[0], pos[1]);
        else printf("cleared where \"%s\" is kept\n", pos[0]);
        save = 1;
    } else if (strcmp(cmd, "drive-lost") == 0) {
        if (npos < 2 || (strcmp(pos[1], "lost") != 0 && strcmp(pos[1], "broken") != 0)) {
            usage_because("say lost or broken after the drive's name");
            close_cat(cat);
            return 1;
        }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        char impact[1600], q[2400];
        bd_lost_impact li;
        lost_impact_line(cat, id, &li, impact, sizeof(impact));
        snprintf(q, sizeof(q), "Mark \"%s\" as %s? Its copies will stop counting, and the current versions of what it held\n"
                               "will be backed up again to your other drives.%s%s Nothing is deleted; drive-found undoes this.",
                 pos[0], pos[1], impact[0] ? "\n" : "", impact);
        if (!confirm_typed(argc, argv, q, pos[0])) { close_cat(cat); return 1; }
        if (bd_media_mark_lost(cat, id, pos[1]) != BD_OK) return die(cat, "cannot mark the drive");
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the drive was not marked");
        if (g_json) {
            J_OBJ(NULL);
            j_str("drive", pos[0]);
            j_str("lost", pos[1]);
            j_int("old_versions", li.old_versions);
            j_int("deleted", li.deleted);
            j_int("old_versions_short", li.old_versions_short);
            j_int("deleted_short", li.deleted_short);
            j_int("old_versions_none", li.old_versions_none);
            j_int("deleted_none", li.deleted_none);
            J_END();
        } else {
            printf("\"%s\" is marked %s; sets shows what needs backing up again\n", pos[0], pos[1]);
            if (impact[0]) printf("%s\n", impact);
        }
        save = 1;
    } else if (strcmp(cmd, "drive-found") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        wiped_ctx was;
        memset(&was, 0, sizeof(was));
        was.id = id;
        bd_list_media(cat, wiped_cb, &was);
        if (!was.lost) {
            /* Nothing to undo: said so, and nothing changed (UX review D). */
            if (g_json) { J_OBJ(NULL); j_str("drive", was.label); j_bool("changed", 0); J_END(); }
            else printf("\"%s\" is not marked lost or broken; nothing to do\n", was.label);
            close_cat(cat);
            return 0;
        }
        if (bd_media_found(cat, id) != BD_OK) return die(cat, "cannot change the drive");
        if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the drive does not count again yet");
        bd_media_status ms;
        memset(&ms, 0, sizeof(ms));
        if (bd_media_status_get(cat, id, &ms) != BD_OK) ms.last_check_ms = 0;
        if (g_json) { J_OBJ(NULL); j_str("drive", pos[0]); j_str("lost", ""); j_int("last_check_ms", ms.last_check_ms); J_END(); }
        else {
            char when[32];
            format_day(ms.last_check_ms, when, sizeof(when));
            printf("\"%s\" counts again, its copies as they were when it went. %s%s%s\n"
                   "To be sure they are still good, check every copy on it: brodalf-cli check \"%s\" <where it is plugged in>\n",
                   pos[0], ms.last_check_ms > 0 ? "They were last checked " : "They were never checked", ms.last_check_ms > 0 ? when : "",
                   ms.last_check_ms > 0 ? "." : " since they were written.", path);
        }
        save = 1;
    } else if (strcmp(cmd, "passphrase") == 0) {
        if (connect_drives(cat, argc, argv) != 0) { close_cat(cat); return 1; }
        g_setting_passphrase = 1;
        if (ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
        int changing = bd_catalog_has_passphrase(cat);
        char pass[512];
        if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
        /* All or nothing: saved, or taken back whole. */
        bd_keys_snapshot *snap = bd_catalog_keys_snapshot(cat);
        if (!snap) {
            memset(pass, 0, sizeof(pass));
            return die(cat, "cannot read the catalog's keys, so nothing was changed");
        }
        bd_status s = bd_catalog_set_passphrase(cat, pass);
        memset(pass, 0, sizeof(pass));
        if (s != BD_OK) {
            bd_catalog_keys_free(snap);
            return fail(cat, s, "cannot set passphrase");
        }
        if (save_catalog(cat) == BD_ERR_NOT_CONFIRMED)
            return die_keys_not_confirmed(cat, snap,
                                          changing ? "The catalog file has the new passphrase, but until a save is confirmed the "
                                                     "earlier one may come back: keep both"
                                                   : "The catalog file has the new passphrase: keep it");
        if (g_saved != BD_OK)
            return die_keys_not_saved(cat, snap,
                                      changing ? "cannot save catalog, so the passphrase was not changed: the earlier one still opens it"
                                               : "cannot save catalog, so no passphrase was set");
        bd_catalog_keys_free(snap);
        fprintf(msg_out(), "passphrase set\n");
        if (!changing) suggest_recovery_key(cat);
        int copied = 0, failed = changing ? copy_db_to_drives(cat, "the new passphrase", &copied) : 0;
        if (changing && !copied && !failed)
            fprintf(msg_out(), "note: each drive gets a copy of the database with the new passphrase at its next backup; until "
                               "then the copy on it opens with the earlier one. --drive ROOT writes one now.\n");
        if (g_json) { J_OBJ(NULL); j_bool("passphrase", 1); j_int("drives_copied", copied); j_int("drives_failed", failed); J_END(); }
        if (failed) problems = 1;
        save = 1;
    } else if (strcmp(cmd, "recovery-key") == 0 || strcmp(cmd, "sheet") == 0) {
        int make = strcmp(cmd, "recovery-key") == 0;
        const char *sheet = make ? opt(argc, argv, "--sheet") : (npos ? pos[0] : NULL);
        if (!make && !sheet) { usage(); close_cat(cat); return 1; }
        char key[BD_RECOVERY_KEY_SIZE] = "";
        int copied = 0, failed = 0, kept = 0;
        if (make) {
            if (!bd_catalog_has_passphrase(cat)) return refuse(cat, "set a passphrase first: a recovery key is a second way to unlock it");
            /* A file there may be the sheet of the key that works now (one
             * not printed yet, or one a run cut short left). The new sheet
             * goes in place before the catalog keeping its key is saved, so
             * written over it, a run cut short or a save that fails would
             * leave the key that works with no sheet, and a sheet whose key
             * opens nothing. */
            if (sheet && path_exists(sheet)) {
                fprintf(stderr, "brodalf: %s is already there, and may be the sheet of the recovery key that works now: "
                                "give --sheet a file name that is not there yet (no recovery key was made)\n", sheet);
                close_cat(cat);
                return 1;
            }
            /* The key there now may be written down or printed: replaced
             * only when the user says so (UX review D). */
            if (bd_catalog_has_recovery_key(cat) &&
                !confirm_typed(argc, argv,
                               "this catalog has a recovery key already. A new one replaces it: new copies of the catalog "
                               "open only with the new key, while copies saved on your drives before now still open with the "
                               "old one. Make a new one?",
                               "yes")) {
                fprintf(stderr, "brodalf: no recovery key was made; the one there still works\n");
                close_cat(cat);
                return 1;
            }
            if (connect_drives(cat, argc, argv) != 0) { close_cat(cat); return 1; }
            if (ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
            /* Inside a backup root the next backup would copy the sheet, key
             * and all, to the drives, where nothing is ever deleted. Asked
             * before the key is made, so a no leaves the old key working. */
            char *holder = sheet ? bd_root_holding(cat, sheet) : NULL;
            if (holder) {
                char q[1400];
                snprintf(q, sizeof(q), "%s is inside the backup root %s. The next backup would copy the sheet, recovery key and "
                                       "all, to your drives, and a drive that is not encrypted keeps it as a plain file for good. "
                                       "Save it there anyway?", sheet, holder);
                free(holder);
                if (!confirm_typed(argc, argv, q, "yes")) {
                    fprintf(stderr, "brodalf: no recovery key was made; give --sheet a file outside your backup roots\n");
                    close_cat(cat);
                    return 1;
                }
            }
            /* With --sheet the sheet is written first, and the key replaces
             * the old one only once it is on it: a sheet that cannot be
             * written changes nothing. */
            bd_keys_snapshot *snap = bd_catalog_keys_snapshot(cat);
            if (!snap) return die(cat, "cannot read the catalog's keys, so no recovery key was made (an earlier one still works)");
            if (sheet && bd_catalog_new_recovery_sheet(cat, sheet, key) != BD_OK) {
                bd_catalog_keys_free(snap);
                return die(cat, "cannot write the recovery sheet, so no recovery key was made (an earlier one still works)");
            }
            if (!sheet && bd_catalog_make_recovery_key(cat, key) != BD_OK) {
                bd_catalog_keys_free(snap);
                return die(cat, "cannot make a recovery key");
            }
            /* The key is said only once the catalog keeping it is saved: a
             * key said and then not kept would open nothing. */
            if (save_catalog(cat) == BD_ERR_NOT_CONFIRMED) {
                /* The catalog file holds the new key: it is said, and its
                 * sheet stays. */
                if (g_json) {
                    J_OBJ(NULL);
                    j_str("recovery_key", key);
                    j_bool("saved", 0);
                    if (sheet) j_str("sheet", sheet);
                    J_END();
                } else {
                    printf("recovery key: %s\n", key);
                }
                memset(key, 0, sizeof(key));
                return die_keys_not_confirmed(cat, snap,
                                              sheet ? "The catalog file has the new recovery key, but until a save is confirmed "
                                                      "the earlier one may come back: keep the new sheet, and the earlier key "
                                                      "and its sheet"
                                                    : "The catalog file has the new recovery key, but until a save is confirmed "
                                                      "the earlier one may come back: note the new key, and keep the earlier "
                                                      "one");
            }
            if (g_saved != BD_OK) {
                memset(key, 0, sizeof(key));
                /* The sheet just written holds that key: it opens nothing. */
                if (sheet) remove_made(sheet);
                return die_keys_not_saved(cat, snap,
                                          sheet ? "cannot save catalog, so no recovery key was made and nothing changed (an earlier "
                                                  "one still works); the sheet just written, whose key opens nothing, was removed"
                                                : "cannot save catalog, so no recovery key was made and nothing changed (an earlier "
                                                  "one still works)");
            }
            bd_catalog_keys_free(snap);
            failed = copy_db_to_drives(cat, "the new recovery key", &copied);
            if (failed) problems = 1;
            save = 1;
        } else if (sheet) {
            /* An encrypted catalog keeps its recovery key: the sheet gets
             * the same key again, and nothing changes. */
            kept = bd_catalog_has_kept_recovery_key(cat) && bd_catalog_is_unlocked(cat) &&
                   bd_catalog_kept_recovery_key(cat, key) == BD_OK;
            if (bd_write_recovery_sheet(cat, sheet, kept ? key : NULL) != BD_OK) {
                memset(key, 0, sizeof(key));
                return die(cat, "cannot write the recovery sheet");
            }
        }
        if (g_json) {
            J_OBJ(NULL);
            if (make) {
                j_str("recovery_key", key);
                j_int("drives_copied", copied);
                j_int("drives_failed", failed);
            }
            if (sheet) j_str("sheet", sheet);
            if (sheet && !make) j_bool("recovery_key_on_sheet", kept);
            J_END();
        } else {
            if (make) printf("recovery key: %s\nKeep it somewhere safe, away from the drives and the PC. New copies of the catalog open only "
                             "with this key; copies saved on your drives before now still open with the old one, so keep the old "
                             "sheet until every drive has had a backup since.\n", key);
            if (make && !copied && !failed)
                fprintf(msg_out(), "note: each drive gets a copy of the database with this key at its next backup; until then "
                                   "the copy on it does not open with it. --drive ROOT writes one now.\n");
            if (sheet && make)
                printf("wrote the recovery sheet to %s; print it and keep it somewhere safe, away from the drives and the PC, "
                       "then delete the file\n", sheet);
            else if (sheet && kept)
                printf("wrote the recovery sheet to %s, with the recovery key the encrypted catalog keeps (the same key as "
                       "before); print it and keep it somewhere safe, away from the drives and the PC, then delete the file\n",
                       sheet);
            else if (sheet) {
                /* A sheet with no key must never pass for one that has it
                 * (UX review 0.19.0, 6): a key is put on a sheet only when
                 * it is made, or when the encrypted catalog keeps it. */
                printf("wrote the recovery sheet to %s.\nThis sheet has NO recovery key on it. ", sheet);
                if (bd_catalog_has_recovery_key(cat))
                    printf("The catalog's recovery key is only on the sheet printed when the key was made: keep that one.\n"
                           "To get a sheet with a key on it, make a new key:  brodalf-cli recovery-key %s --sheet <new file>\n",
                           path);
                else
                    printf("There is no recovery key yet. To make one, with a sheet:  brodalf-cli recovery-key %s --sheet <new file>\n",
                           path);
                printf("Keep the sheet somewhere safe, away from the drives and the PC, then delete the file.\n");
            }
        }
        memset(key, 0, sizeof(key));
    } else if (strcmp(cmd, "encrypt-catalog") == 0) {
        if (npos < 1 || (strcmp(pos[0], "on") != 0 && strcmp(pos[0], "off") != 0)) {
            usage_because("say on or off");
            close_cat(cat);
            return 1;
        }
        int on = strcmp(pos[0], "on") == 0;
        if (!bd_catalog_file_encrypted(cat) == !on) {
            if (g_json) { J_OBJ(NULL); j_bool("encrypted", on); j_bool("changed", 0); J_END(); }
            else printf("%s; nothing to do\n", on ? "the catalog file is encrypted already" : "the catalog file is not encrypted");
            close_cat(cat);
            return 0;
        }
        if (on && !bd_catalog_has_passphrase(cat)) return refuse(cat, CATT("set a passphrase first (brodalf-cli passphrase <catalog>)"));
        if (on && ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
        bd_keys_snapshot *snap = bd_catalog_keys_snapshot(cat);
        if (!snap) return die(cat, "cannot read the catalog's keys, so the catalog file is as it was");
        if (bd_catalog_set_file_encrypted(cat, on) != BD_OK) {
            bd_catalog_keys_free(snap);
            return die(cat, "cannot change catalog encryption");
        }
        if (save_catalog(cat) == BD_ERR_NOT_CONFIRMED)
            return die_keys_not_confirmed(cat, snap,
                                          on ? "The catalog file is encrypted now, but until a save is confirmed it may come "
                                               "back unencrypted"
                                             : "The catalog file is no longer encrypted, but until a save is confirmed it may "
                                               "come back encrypted");
        if (g_saved != BD_OK) return die_keys_not_saved(cat, snap, "cannot save catalog, so the catalog file is as it was");
        bd_catalog_keys_free(snap);
        if (g_json) { J_OBJ(NULL); j_bool("encrypted", on); J_END(); }
        else printf("the catalog file is %s\n", on ? "encrypted from now on" : "no longer encrypted");
        save = 1;
    } else if (strcmp(cmd, "drive-test") == 0) {
        const char *step = npos >= 2 ? pos[1] : "";
        if (npos < 1 || (*step && strcmp(step, "write") != 0 && strcmp(step, "read") != 0 && strcmp(step, "remove") != 0 &&
                         strcmp(step, "unreadable") != 0)) {
            usage();
            close_cat(cat);
            return 1;
        }
        int64_t id = 0;
        if (!*step || strcmp(step, "unreadable") == 0) {
            if (!(id = media_id_by_label(cat, pos[0]))) { close_cat(cat); return 1; }
        } else {
            bd_status cs = connect_target(cat, pos[0], &id);
            if (cs != BD_OK) return drive_refused(cat, cs);
        }
        char label[256];
        snprintf(label, sizeof(label), "%s", label_of(cat, id));
        bd_drive_test_info ti;
        if (bd_drive_test_get(cat, id, &ti) != BD_OK) return die(cat, "cannot read the drive test");
        bd_drive_test_stats st;
        char a[32], b[32], c[32];
        if ((strcmp(step, "write") == 0 || strcmp(step, "remove") == 0) && bd_media_needs_check(cat, id) == 1)
            return refuse(cat, strcmp(step, "write") == 0 ? "the drive was not tested: " BD_WHY_NEEDS_CHECK
                                                         : "no test data was removed: " BD_WHY_NEEDS_CHECK);
        if (strcmp(step, "write") == 0) {
            char q[1200];
            snprintf(q, sizeof(q),
                     "Test \"%s\"? Its free space is filled with test data (BRODALF's own files, in their own folder),\n"
                     "less what BRODALF keeps free on it; then you unplug it, plug it in again and read the test data back.\n"
                     "Writing takes about as long as copying that much. If the drive holds less than it says, the\n"
                     "test data may land on what is already on it, BRODALF's copies too: that is what the test finds out.",
                     label);
            if (!confirm_typed(argc, argv, q, label)) { close_cat(cat); return 1; }
            bd_status s = bd_drive_test_write(cat, id, &st, log_line, NULL);
            if (s == BD_ERR_CANCELLED) {
                clear_progress();
                fprintf(msg_out(), "drive test stopped; its test data was removed again\n");
                if (g_json) { J_OBJ(NULL); j_bool("stopped", 1); J_END(); }
                set_cat(NULL);
                if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
                close_cat(cat);
                return 3;
            }
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s == BD_ERR_INVALID || s == BD_ERR_NOT_FOUND) return drive_refused(cat, s);
            if (s != BD_OK) return die(cat, "cannot write the test data");
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
            human_bytes(st.bytes_written, a, sizeof(a));
            human_bytes(st.bytes_planned, b, sizeof(b));
            if (g_json) {
                J_OBJ(NULL);
                j_str("drive", label);
                j_str("drive_test", st.write_failed ? "failed" : "waiting");
                j_int("bytes_planned", st.bytes_planned);
                j_int("bytes_written", st.bytes_written);
                j_int("files", st.files);
                j_bool("full_early", st.full_early);
                j_bool("write_failed", st.write_failed);
                J_END();
            } else if (st.write_failed) {
                printf(CATF("\"%s\" FAILED the drive test: it refused the test data after %s of %s. Its copies do not count and\n"
                       "nothing is backed up to it; drive-lost <catalog> \"%s\" broken marks it broken.\n"),
                       label, a, b, label);
            } else {
                printf("wrote %s of test data to \"%s\" in %lld files", a, label, (long long)st.files);
                if (st.full_early) printf(" (the drive was full before the %s it said it had free)", b);
                printf("%s", CATT(".\nNow unplug the drive, plug it in again and read the test data back:\n"
                       "  brodalf-cli drive-test <catalog> <root> read\n"
                       "Nothing is backed up to it until then (drive-test <catalog> <root> remove takes the test data off).\n"));
            }
            if (st.write_failed) problems = 1;
        } else if (strcmp(step, "read") == 0) {
            if (ti.state != BD_DRIVE_TEST_WAITING)
                return refuse(cat, CATT("no test data waits on this drive: drive-test <catalog> <root> write starts a test"));
            bd_status s = bd_drive_test_read(cat, id, &st, log_line, NULL);
            if (s == BD_ERR_CANCELLED) {
                clear_progress();
                fprintf(msg_out(), "drive test stopped; the test data stays on the drive, to be read back again\n");
                if (g_json) { J_OBJ(NULL); j_bool("stopped", 1); J_END(); }
                set_cat(NULL);
                if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
                close_cat(cat);
                return 3;
            }
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s == BD_ERR_NOT_FOUND && st.data_gone) {
                /* Nothing to read back: the test is forgotten (and saved;
                 * saved again here if that save failed), nothing is said
                 * of the drive. */
                if (save_catalog_changes(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the test is not forgotten yet");
                if (g_json) { J_OBJ(NULL); j_str("drive", label); j_str("drive_test", "gone"); J_END(); }
                else printf(CATF("The test data is gone from \"%s\", so there is nothing to read back; the test is forgotten.\n"
                            "Test it again: brodalf-cli drive-test <catalog> <root> write\n"),
                            label);
                set_cat(NULL);
                close_cat(cat);
                return 2;
            }
            if (s == BD_ERR_INVALID || s == BD_ERR_NOT_FOUND) return drive_refused(cat, s);
            if (s != BD_OK) return die(cat, "cannot read the test data back");
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the test's result was not kept");
            human_bytes(st.bytes_planned, a, sizeof(a));
            human_bytes(st.bytes_bad, b, sizeof(b));
            human_bytes(st.first_bad_at > 0 ? st.first_bad_at : 0, c, sizeof(c));
            if (g_json) {
                J_OBJ(NULL);
                j_str("drive", label);
                j_str("drive_test", st.passed ? "passed" : "failed");
                j_int("bytes_tested", st.bytes_planned);
                j_int("bytes_good", st.bytes_good);
                j_int("bytes_bad", st.bytes_bad);
                j_int("first_bad_at", st.first_bad_at);
                j_int("files_left", st.files_left);
                J_END();
            } else if (st.passed) {
                printf("\"%s\" passed the drive test: all %s of test data read back as written, so it holds what it says.\n"
                       "Its test data was removed.\n",
                       label, a);
            } else {
                printf(CATF("\"%s\" FAILED the drive test: %s of the %s of test data read back wrong or not at all (the\n"
                       "first %s into it). The drive holds less than it says: its copies do not count and nothing is\n"
                       "backed up to it. drive-lost <catalog> \"%s\" broken marks it broken. Its test data was removed.\n"),
                       label, b, a, c, label);
            }
            if (!g_json && st.files_left)
                printf(CATF("%lld test files could not be removed: drive-test <catalog> <root> remove tries again\n"),
                       (long long)st.files_left);
            if (!st.passed || st.files_left) problems = 1;
        } else if (strcmp(step, "remove") == 0) {
            int64_t removed = 0;
            bd_status s = bd_drive_test_remove(cat, id, &removed);
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s == BD_ERR_INVALID || s == BD_ERR_NOT_FOUND) return drive_refused(cat, s);
            if (s != BD_OK) return die(cat, "cannot remove the test data");
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
            if (g_json) { J_OBJ(NULL); j_str("drive", label); j_int("removed", removed); J_END(); }
            else printf("removed %lld test files from \"%s\"%s\n", (long long)removed, label,
                        ti.state == BD_DRIVE_TEST_WAITING ? "; its test was not read back" : "");
        } else if (strcmp(step, "unreadable") == 0) {
            if (ti.state != BD_DRIVE_TEST_WAITING) return refuse(cat, "no test data waits on this drive");
            if (bd_drive_test_unreadable(cat, id) != BD_OK) return die(cat, "cannot record the drive test");
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so the test's result was not kept");
            if (g_json) { J_OBJ(NULL); j_str("drive", label); j_str("drive_test", "failed"); J_END(); }
            else printf("\"%s\" is recorded as failing the drive test: its copies do not count and nothing is backed up to it\n",
                        label);
        } else {
            if (g_json) {
                J_OBJ(NULL);
                j_str("drive", label);
                j_str("drive_test", drive_test_name(ti.state));
                j_bool("failed", ti.failed);
                j_int("written_ms", ti.written_ms);
                j_int("bytes_written", ti.bytes_written);
                j_int("tested_ms", ti.tested_ms);
                j_int("bytes_tested", ti.bytes_tested);
                j_int("bytes_good", ti.bytes_good);
                j_int("bytes_bad", ti.bytes_bad);
                j_int("first_bad_at", ti.first_bad_at);
                j_bool("write_failed", ti.write_failed);
                j_bool("unreadable", ti.unreadable);
                j_int("files_on_drive", ti.files_on_drive);
                J_END();
            } else {
                if (ti.state == BD_DRIVE_TEST_NONE) printf(CATF("\"%s\" was never tested (drive-test <catalog> <root> write)\n"), label);
                if (ti.state == BD_DRIVE_TEST_WAITING) {
                    human_bytes(ti.bytes_written, a, sizeof(a));
                    printf("\"%s\": %s of test data waits to be read back", label, a);
                    print_when(", written ", ti.written_ms);
                    printf("%s", CATT(":\n  unplug it, plug it in again and run drive-test <catalog> <root> read\n"));
                }
                if (ti.tested_ms) {
                    human_bytes(ti.bytes_tested, a, sizeof(a));
                    human_bytes(ti.bytes_bad, b, sizeof(b));
                    printf("\"%s\" %s the drive test", label, ti.failed ? "FAILED" : "passed");
                    print_when(" ", ti.tested_ms);
                    if (!ti.failed) printf(": all %s of test data read back as written\n", a);
                    else if (ti.unreadable) printf(": after it was plugged in again its test data could not be read\n");
                    else if (ti.write_failed) printf(": it refused the test data\n");
                    else printf(": %s of the %s of test data read back wrong or not at all\n", b, a);
                    if (ti.failed) puts("  it holds less than it says: its copies do not count and nothing is backed up to it");
                }
                if (ti.files_on_drive && ti.state != BD_DRIVE_TEST_WAITING)
                    printf(CATF("%lld test files are still on it: drive-test <catalog> <root> remove takes them off\n"),
                           (long long)ti.files_on_drive);
            }
            if (ti.failed) problems = 1;
        }
        if (*step) save = 1;
    } else if (strcmp(cmd, "compress") == 0) {
        if (npos < 1 || (npos >= 2 && strcmp(pos[1], "on") != 0 && strcmp(pos[1], "off") != 0)) {
            usage();
            close_cat(cat);
            return 1;
        }
        int64_t media_id;
        bd_status cs = connect_target(cat, pos[0], &media_id);
        if (cs != BD_OK) return drive_refused(cat, cs);
        int can = 0, on = 0;
        const char *why = NULL;
        if (bd_media_compression(cat, media_id, &can, &on, &why) != BD_OK) return die(cat, "cannot look at the drive");
        if (npos < 2) {
            if (g_json) {
                J_OBJ(NULL);
                j_bool("can_compress", can);
                j_bool("compressed", on);
                if (why) j_str("why_not", why);
                J_END();
            } else {
                printf("compression is %s for BRODALF's folder on this drive\n", on ? "on" : "off");
                if (why) puts(why);
            }
        } else if (bd_media_needs_check(cat, media_id) == 1) {
            return refuse(cat, strcmp(pos[1], "on") == 0 ? "nothing was compressed: " BD_WHY_NEEDS_CHECK
                                                         : "nothing was made whole again: " BD_WHY_NEEDS_CHECK);
        } else {
            bd_compress_stats cs;
            int want = strcmp(pos[1], "on") == 0;
            bd_status s = bd_media_set_compression(cat, media_id, want, &cs, log_line, NULL);
            if (s == BD_ERR_CANCELLED) return stopped(cat, "compression");
            if (s != BD_OK) return fail(cat, s, want ? "cannot compress the drive" : "cannot uncompress the drive");
            char before[32], after[32];
            human_bytes(cs.bytes, before, sizeof(before));
            human_bytes(cs.bytes_on_disk, after, sizeof(after));
            if (g_json) {
                J_OBJ(NULL);
                j_bool("compressed", want);
                j_int("files", cs.files);
                j_int("changed", cs.changed);
                j_int("failed", cs.failed);
                j_int("bytes", cs.bytes);
                j_int("bytes_on_disk", cs.bytes_on_disk);
                J_END();
            } else {
                printf("compression %s: %lld files, %lld changed, %lld could not be; %s of copies take %s on the drive\n",
                       want ? "on" : "off", (long long)cs.files, (long long)cs.changed, (long long)cs.failed, before, after);
                if (want) puts("copies made from now on are compressed too");
            }
            if (cs.failed) problems = 1;
        }
    } else if (strcmp(cmd, "changed") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_by_label(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int n = 0;
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_changed_on_media(cat, id, print_changed, &n);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list the changed files");
        if (!g_json && !n) puts("every file this drive holds is as it is now");
    } else if (strcmp(cmd, "backup") == 0 || strcmp(cmd, "check") == 0 || strcmp(cmd, "preview") == 0 ||
               strcmp(cmd, "verify") == 0) {
        int64_t media_id = 0;
        if (strcmp(cmd, "backup") != 0) {
            if (npos < 1) { usage(); close_cat(cat); return 1; }
            bd_status cs = connect_target(cat, pos[0], &media_id);
            if (cs != BD_OK) return drive_refused(cat, cs);
        }
        if (strcmp(cmd, "check") == 0 || strcmp(cmd, "verify") == 0) {
            int verify = strcmp(cmd, "verify") == 0;
            int unread = verify && has_flag(argc, argv, "--unread");
            const char *d = opt(argc, argv, "--days");
            if (unread && d) return refuse(cat, "give --days or --unread, not both");
            long long dv = 0;
            if (d && (!parse_whole(d, &dv) || dv < 0 || dv > 36500)) {
                fprintf(stderr, "brodalf: --days takes a whole number of days (0: every copy), not \"%s\"\n", d);
                close_cat(cat);
                return 1;
            }
            int days = d ? (int)dv : bd_option_get(cat, "verify_days");
            bd_check_stats cs;
            bd_status s = unread   ? bd_media_verify_unread(cat, media_id, &cs, log_line, NULL)
                          : verify ? bd_media_verify(cat, media_id, days, &cs, log_line, NULL)
                                   : bd_media_check(cat, media_id, &cs, log_line, NULL);
            if (s == BD_ERR_PASSPHRASE) {
                /* No passphrase, or a wrong one: said once, not a fault. */
                if (ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
                s = unread   ? bd_media_verify_unread(cat, media_id, &cs, log_line, NULL)
                    : verify ? bd_media_verify(cat, media_id, days, &cs, log_line, NULL)
                             : bd_media_check(cat, media_id, &cs, log_line, NULL);
            }
            if (s == BD_ERR_CANCELLED) return stopped(cat, verify ? "read-back" : "check");
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s != BD_OK) return fail(cat, s, "check failed");
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog, so what the check found was not kept");
            if (g_json) {
                J_OBJ(NULL);
                j_int("copies", cs.copies);
                j_int("read_back", cs.rehashed);
                j_int("ok", cs.ok);
                j_int("missing", cs.missing);
                j_int("damaged", cs.bad);
                if (!verify) j_int("long_paths", cs.long_paths);
                if (!verify) j_int("leftovers", cs.leftovers);
                if (!verify) j_int("leftover_bytes", cs.leftover_bytes);
                J_END();
            } else {
                printf("%s: read back %lld of %lld copies: %lld ok, %lld missing, %lld damaged\n", verify ? "verify" : "check",
                       (long long)cs.rehashed, (long long)cs.copies, (long long)cs.ok, (long long)cs.missing, (long long)cs.bad);
                if (cs.missing || cs.bad) puts("those copies no longer count; the next backup to this drive writes them again");
                if (!verify && cs.leftovers) {
                    char size[32];
                    human_bytes(cs.leftover_bytes, size, sizeof(size));
                    if (bd_media_needs_check(cat, media_id) == 1)
                        printf(cs.leftovers == 1 ? "%lld half-written file (%s) from a copy that stopped is on it; it stays until the\n"
                                                   "drive is checked\n"
                                                 : "%lld half-written files (%s) from a copy that stopped are on it; they stay until\n"
                                                   "the drive is checked\n",
                               (long long)cs.leftovers, size);
                    else
                        printf(cs.leftovers == 1 ? CATF("%lld half-written file (%s) from a copy that stopped is on it; to remove it (BRODALF's\n"
                                                   "own, nothing else): brodalf-cli leftovers <catalog> %s --remove\n")
                                                 : CATF("%lld half-written files (%s) from a copy that stopped are on it; to remove them\n"
                                                   "(BRODALF's own, nothing else): brodalf-cli leftovers <catalog> %s --remove\n"),
                               (long long)cs.leftovers, size, pos[0]);
                }
            }
            if (cs.missing || cs.bad) problems = 1;
        } else if (strcmp(cmd, "preview") == 0) {
            bd_backup_preview_info pv;
            if (bd_backup_preview(cat, media_id, 0, &pv) != BD_OK) return die(cat, "cannot preview the backup");
            print_preview(cat, g_json ? NULL : label_of(cat, media_id), &pv);
        } else {
            int rc = cmd_backup(cat, argc, argv, pos, npos, &problems);
            if (rc >= 0) return rc;
        }
        save = strcmp(cmd, "preview") == 0 ? SAVE_CHANGES : 1;
    } else if (strcmp(cmd, "star") == 0 || strcmp(cmd, "unstar") == 0 || strcmp(cmd, "encrypt-folder") == 0 ||
               strcmp(cmd, "plain-folder") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int star = cmd[0] == 's' || cmd[0] == 'u';
        int on = strcmp(cmd, "star") == 0 || strcmp(cmd, "encrypt-folder") == 0;
        int64_t source_id = root_arg(cat, &pos[0]);
        if (!source_id) { close_cat(cat); return 1; }
        const char *rel = npos > 1 ? pos[1] : "";
        if (!star && on && !bd_catalog_has_passphrase(cat)) {
            fprintf(msg_out(), "encrypted copies are locked with a passphrase: set one now\n");
            char pass[512];
            if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
            bd_status ps = bd_catalog_set_passphrase(cat, pass);
            memset(pass, 0, sizeof(pass));
            if (ps != BD_OK) return fail(cat, ps, "cannot set passphrase");
            suggest_recovery_key(cat);
        }
        bd_status s = star ? bd_star_set(cat, source_id, rel, on) : bd_encrypt_path_set(cat, source_id, rel, on);
        if (s == BD_ERR_NOT_FOUND && rel[0]) {
            /* A typo is likelier than a file the scan has not seen yet. */
            char m[1500];
            const char *base = strrchr(rel, '/');
            snprintf(m, sizeof(m),
                     "there is no \"%s\" in %s in the catalog: check the spelling (search %s \"%s\" finds it by name),\n"
                     "or if it is new, scan first",
                     rel, pos[0], CATT("<catalog>"), base ? base + 1 : rel);
            return refuse(cat, m);
        }
        if (s == BD_ERR_NOT_FOUND || s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) return refuse(cat, bd_catalog_error(cat));
        if (s != BD_OK) return die(cat, "cannot change it");
        if (g_json) {
            J_OBJ(NULL);
            j_str("root", pos[0]);
            j_str("path", rel);
            j_bool(star ? "starred" : "encrypt", on);
            J_END();
        } else if (star) {
            printf("%s %s/%s\n", on ? "starred" : "no longer starred:", pos[0], rel);
            if (on) puts("it goes to your extra places at their next backup (places lists them)");
            else puts("copies already in your extra places stay there");
        } else if (on) {
            bd_encrypt_stats es;
            char note[1024];
            printf("%s/%s is encrypted on every drive from its next copy on; copies made before stay as they are\n", pos[0], rel);
            if (bd_encrypt_stats_get(cat, &es) == BD_OK) {
                bd_encrypt_cost_text(es.bytes, note, sizeof(note));
                printf("%s\n", note);
            }
        } else {
            printf("new copies of %s/%s are plain files again; encrypted copies stay as they are\n", pos[0], rel);
        }
        save = 1;
    } else if (strcmp(cmd, "stars") == 0 || strcmp(cmd, "encrypted-folders") == 0) {
        int star = strcmp(cmd, "stars") == 0;
        if (g_json) { J_OBJ(NULL); J_ARR(star ? "stars" : "folders"); }
        else puts(star ? "Starred:" : "Set to be encrypted:");
        bd_status s = star ? bd_list_stars(cat, print_mark, NULL) : bd_list_encrypt_paths(cat, print_mark, NULL);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list them");
        if (star) {
            int64_t files = 0, bytes = 0;
            bd_starred_totals(cat, &files, &bytes);
            char size[32];
            human_bytes(bytes, size, sizeof(size));
            if (g_json) { j_int("files", files); j_int("bytes", bytes); }
            else printf("%lld starred file%s in all (%s)\n", (long long)files, files == 1 ? "" : "s", size);
        } else {
            bd_encrypt_stats es;
            if (bd_encrypt_stats_get(cat, &es) != BD_OK) return die(cat, "cannot count them");
            char note[1024], size[32];
            bd_encrypt_cost_text(es.bytes, note, sizeof(note));
            human_bytes(es.bytes, size, sizeof(size));
            if (g_json) {
                j_int("files", es.files);
                j_int("bytes", es.bytes);
                j_int("encrypted_copies", es.sealed_copies);
                j_int("plain_copies", es.plain_copies);
                j_int("files_waiting", es.files_waiting);
                j_int("bytes_per_second", es.bytes_per_second);
                j_str("note", note);
            } else {
                printf("%lld file%s (%s): %lld encrypted copies; %lld with no encrypted copy yet\n", (long long)es.files,
                       es.files == 1 ? "" : "s", size, (long long)es.sealed_copies, (long long)es.files_waiting);
                if (es.plain_copies)
                    printf("%lld plain copies were made before they were set; they stay as they are\n", (long long)es.plain_copies);
                printf("%s\n", note);
            }
        }
        if (g_json) J_END();
    } else if (strcmp(cmd, "place") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        const char *lim = opt(argc, argv, "--limit");
        int64_t limit = lim ? parse_size(lim) : 0, id;
        if (limit < 0) return refuse(cat, "--limit takes a size like 2GB or 500MB");
        int hide = has_flag(argc, argv, "--hide-names");
        int encrypt = has_flag(argc, argv, "--encrypt") || hide;
        if (encrypt && !bd_catalog_has_passphrase(cat)) {
            char pass[512];
            if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
            bd_status ps = bd_catalog_set_passphrase(cat, pass);
            memset(pass, 0, sizeof(pass));
            if (ps != BD_OK) return fail(cat, ps, "cannot set passphrase");
            suggest_recovery_key(cat);
        } else if (encrypt && ensure_unlocked(cat) != 0) {
            close_cat(cat);
            return 1;
        }
        bd_status s = bd_place_add(cat, pos[0], pos[1], limit, (encrypt ? BD_MEDIA_ENCRYPTED : 0) | (hide ? BD_MEDIA_HIDE_NAMES : 0), &id);
        if (s == BD_ERR_INVALID || s == BD_ERR_EXISTS) return refuse(cat, bd_catalog_error(cat));
        if (s != BD_OK) return die(cat, "cannot set up the place");
        if (g_json) { J_OBJ(NULL); j_int("id", id); j_str("label", pos[1]); j_int("limit_bytes", limit); J_END(); }
        else {
            printf("set up %s as an extra place, \"%s\"%s\n", pos[0], pos[1], encrypt ? ", encrypted" : "");
            puts("it gets a second copy of your starred files (star adds them) when you back up to it;");
            puts("its copies never count toward the copies you want, since a synced folder is not a backup drive");
        }
        save = 1;
    } else if (strcmp(cmd, "place-limit") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int64_t limit = strcmp(pos[1], "none") == 0 ? 0 : parse_size(pos[1]);
        if (limit < 0) return refuse(cat, "give a size like 2GB, or none");
        if (bd_place_set_limit(cat, id, limit) != BD_OK) return refuse(cat, bd_catalog_error(cat));
        if (g_json) { J_OBJ(NULL); j_str("place", pos[0]); j_int("limit_bytes", limit); J_END(); }
        else if (limit) {
            char size[32];
            human_bytes(limit, size, sizeof(size));
            printf("\"%s\" gets starred files up to %s in all\n", pos[0], size);
        } else printf("\"%s\" has no limit now\n", pos[0]);
        save = 1;
    } else if (strcmp(cmd, "places") == 0) {
        places_ctx pc = {cat, 0};
        if (g_json) J_ARR(NULL);
        bd_list_media(cat, print_place, &pc);
        if (g_json) J_END_ARR();
        else if (!pc.shown) puts("no extra places yet: add one with place, then star files with star");
    } else if (strcmp(cmd, "pending") == 0) {
        int64_t media_id = 0, total = 0;
        if (npos >= 1) {
            media_id = media_id_by_label(cat, pos[0]);
            if (!media_id) { close_cat(cat); return 1; }
        }
        int all = has_flag(argc, argv, "--all");
        if (g_json) { J_OBJ(NULL); J_ARR("files"); }
        else if (media_id) printf("The next backup to \"%s\" copies:\n", pos[0]);
        else puts("Files short of the copies you want:");
        bd_status s = bd_list_pending(cat, media_id, all ? 2000000000 : 50, print_pending, NULL, &total);
        if (g_json) { J_END_ARR(); j_int("total", total); J_END(); }
        if (s != BD_OK) return die(cat, "cannot list what to back up");
        if (!g_json) {
            if (!total) puts("  nothing");
            else if (!all && total > 50) printf("  ... and %lld more (--all lists them all)\n", (long long)(total - 50));
        }
    } else if (strcmp(cmd, "tree") == 0) {
        if (connect_reading(cat, argc, argv) != 0) { close_cat(cat); return 1; }
        if (g_json) J_ARR(NULL);
        bd_list_sources(cat, print_tree_source, cat);
        if (g_json) J_END_ARR();
        else puts("\n(blank) available  ~ older version only  + partly available  . greyed out  ! damaged  x deleted");
        save = SAVE_CHANGES;
    } else if (strcmp(cmd, "versions") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        if (connect_reading(cat, argc, argv) != 0) { close_cat(cat); return 1; }
        int64_t source_id = root_arg(cat, &pos[0]), node_id = 0;
        if (!source_id) { close_cat(cat); return 1; }
        bd_status fs = bd_find_node(cat, source_id, pos[1], &node_id);
        if (fs != BD_OK) return fail(cat, fs, "cannot find the file");
        if (g_json) J_ARR(NULL);
        bd_list_copies(cat, node_id, print_copy, NULL);
        if (g_json) J_END_ARR();
        save = SAVE_CHANGES;
    } else if (strcmp(cmd, "restore") == 0 || strcmp(cmd, "restore-version") == 0) {
        int one = strcmp(cmd, "restore-version") == 0;
        if (npos < (one ? 4 : 1)) { usage(); close_cat(cat); return 1; }
        if (connect_reading(cat, argc, argv) != 0) { close_cat(cat); return 1; }
        /* The passphrase is asked only when files need it, after the
         * plain ones are back; BRODALF_PASSPHRASE or --recovery-key unlocks
         * from the start. */
        if ((g_recovery || env_set("BRODALF_PASSPHRASE")) && ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
        bd_restore_opts ro;
        memset(&ro, 0, sizeof(ro));
        ro.deleted_only = has_flag(argc, argv, "--deleted");
        ro.keep_both = has_flag(argc, argv, "--keep-both");
        const char *dest = one ? pos[3] : pos[0];
        int64_t source_id = 0, version_id = 0;
        if (one) {
            int64_t node_id = 0;
            source_id = root_arg(cat, &pos[0]);
            if (!source_id) { close_cat(cat); return 1; }
            bd_status fs = bd_find_node(cat, source_id, pos[1], &node_id);
            if (fs != BD_OK) return fail(cat, fs, "cannot find the file");
            long long vn = 0;
            if (!parse_whole(pos[2][0] == 'v' ? pos[2] + 1 : pos[2], &vn) || vn <= 0 || vn > INT_MAX) {
                fprintf(stderr, CATF("brodalf: \"%s\" is not a version number; versions <catalog> %s \"%s\" lists them (v1, v2, ...)\n"),
                        pos[2], pos[0], pos[1]);
                close_cat(cat);
                return 1;
            }
            find_version_ctx fv = {(int)vn, 0};
            bd_list_copies(cat, node_id, find_version_cb, &fv);
            if (!fv.version_id) return refuse(cat, "the file has no such version (versions lists them)");
            version_id = fv.version_id;
        } else {
            source_id = root_opt(cat, argc, argv);
            if (source_id < 0) { close_cat(cat); return 1; }
            /* A mistyped --path would restore nothing and look done. */
            const char *rel = opt(argc, argv, "--path");
            int64_t matched = 0;
            if (rel && rel[0] && bd_restore_plan_ex(cat, source_id, rel, NULL, &ro, NULL, NULL, &matched, NULL) == BD_OK && !matched)
                return refuse(cat, ro.deleted_only ? "no deleted file in the catalog is at that --path (deleted lists them)"
                                                   : "no file in the catalog is at that --path: give it as search shows it, under"
                                                     " its root (add --deleted for files deleted from their folder)");
        }
        /* Into a backup root, what comes back is backed up again as new
         * files; among a drive's copies it does not belong at all. */
        char *what = NULL;
        int odd = bd_restore_dest_check(cat, source_id, dest, &what);
        if (odd == 1)
            fprintf(stderr, "warning: %s is in the backup root %s: what is restored there is backed up again as new files\n",
                    dest, what ? what : "");
        if (odd == 2) {
            fprintf(stderr, "brodalf: %s is in a backup drive's BRODALF folder, among the copies: restore somewhere else,"
                            " or add --yes to restore there anyway\n", dest);
            if (!has_flag(argc, argv, "--yes")) { free(what); close_cat(cat); return 1; }
        }
        free(what);
        int64_t need = 0, freeb = -1;
        if (bd_restore_room(cat, one ? 0 : source_id, opt(argc, argv, "--path"), dest, &ro, version_id, &need, &freeb) == BD_OK &&
            freeb >= 0 && need > freeb) {
            char a[32], b[32];
            human_bytes(need, a, sizeof(a));
            human_bytes(freeb, b, sizeof(b));
            fprintf(stderr, "warning: this restore needs %s, but only %s is free there: it stops once the disk is full,"
                            " and keeps what it restored\n", a, b);
        }
        bd_restore_stats rs, more;
        bd_status s = one ? bd_restore_version_ex(cat, version_id, dest, &ro, &rs, log_line, NULL)
                          : bd_restore_ex(cat, source_id, opt(argc, argv, "--path"), dest, &ro, &rs, log_line, NULL);
        /* The plain files are back; the rest waits for the passphrase. */
        if (s == BD_OK && rs.files_need_passphrase && !bd_catalog_is_unlocked(cat)) {
            if (isatty(fileno(stdin))) {
                char pass[512];
                fprintf(stderr, "%lld %s only on encrypted copies.\n", (long long)rs.files_need_passphrase,
                        rs.files_need_passphrase == 1 ? "file is" : "files are");
                int got = read_secret("Passphrase to restore them (Enter to leave them out): ", pass, sizeof(pass)) == 0 && pass[0];
                bd_status u = got ? bd_catalog_unlock(cat, pass) : BD_ERR_PASSPHRASE;
                memset(pass, 0, sizeof(pass));
                if (got && u != BD_OK) fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
                if (u == BD_OK) {
                    s = one ? bd_restore_version_ex(cat, version_id, dest, &ro, &more, log_line, NULL)
                            : bd_restore_ex(cat, source_id, opt(argc, argv, "--path"), dest, &ro, &more, log_line, NULL);
                    /* One report for both: what the first run restored the
                     * second found already there. */
                    more.files_already_there -= rs.files_restored;
                    if (more.files_already_there < 0) more.files_already_there = 0;
                    more.files_restored += rs.files_restored;
                    more.bytes_restored += rs.bytes_restored;
                    more.files_beside += rs.files_beside;
                    more.files_older_version += rs.files_older_version;
                    rs = more;
                }
            }
        }
        if (s == BD_ERR_CANCELLED) return stopped(cat, "restore (run the same restore again to carry on)");
        if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
        if (s == BD_ERR_IO) {
            /* Where it goes is full or cannot be written: not a fault in
             * BRODALF, so no error report. */
            print_restore_stats(cat, &rs);
            clear_progress();
            fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
            if (save_catalog(cat) != BD_OK) return die_save(cat, "cannot save catalog");
            set_cat(NULL);
            close_cat(cat);
            return 1;
        }
        if (s != BD_OK) return die(cat, "restore failed");
        print_restore_stats(cat, &rs);
        if (rs.files_failed || rs.files_no_copy || rs.files_offline || rs.files_need_passphrase || rs.files_conflict)
            problems = 1;
        save = 1;
    } else if (strcmp(cmd, "restore-plan") == 0) {
        if (connect_reading(cat, argc, argv) != 0) { close_cat(cat); return 1; }
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        int64_t total = 0, none = 0;
        int steps = 0;
        bd_restore_opts ro;
        memset(&ro, 0, sizeof(ro));
        ro.deleted_only = has_flag(argc, argv, "--deleted");
        ro.keep_both = has_flag(argc, argv, "--keep-both");
        if (g_json) { J_OBJ(NULL); J_ARR("drives"); }
        else puts("plug these in, in this order:");
        bd_restore_counts counts;
        bd_status s = bd_restore_plan_counts(cat, source_id, opt(argc, argv, "--path"), opt(argc, argv, "--dest"), &ro,
                                             print_plan_step, &steps, &counts);
        total = counts.files;
        none = counts.files_no_copy;
        int64_t need = 0, freeb = -1;
        if (s == BD_OK && opt(argc, argv, "--dest"))
            s = bd_restore_room(cat, source_id, opt(argc, argv, "--path"), opt(argc, argv, "--dest"), &ro, 0, &need, &freeb);
        if (g_json) {
            J_END_ARR();
            j_int("files", total);
            j_int("files_no_copy", none);
            if (opt(argc, argv, "--dest")) {
                j_int("files_to_compare", counts.files_to_compare);
                j_int("files_in_the_way", counts.files_in_the_way);
                j_int("files_already_there", counts.files_checked);
                j_int("bytes_needed", need);
                j_int("bytes_free", freeb);
            }
            J_END();
        }
        if (s != BD_OK) return die(cat, "cannot plan the restore");
        if (!g_json) {
            if (!steps) puts("  (nothing to plug in)");
            printf("%lld file%s to restore, %lld with no copy anywhere\n", (long long)total, PL(total), (long long)none);
            if (counts.files_to_compare)
                printf("%lld of them already have a file of the same size where they go: the restore compares each,"
                       " and leaves it be when it is the same\n", (long long)counts.files_to_compare);
            if (counts.files_in_the_way)
                printf("%lld of them have another file (or a folder) where they go: %s\n", (long long)counts.files_in_the_way,
                       ro.keep_both ? "each is restored beside it" : "left alone and listed, or use --keep-both");
            if (counts.files_checked)
                printf("%lld files are already there: this restore compared them before, and they have not changed since\n",
                       (long long)counts.files_checked);
            if (freeb >= 0 && need > freeb) {
                char a[32], b[32];
                human_bytes(need, a, sizeof(a));
                human_bytes(freeb, b, sizeof(b));
                printf("this needs %s, but only %s is free at --dest: free up space or restore somewhere else\n", a, b);
            }
        }
        save = SAVE_CHANGES;
    } else if (strcmp(cmd, "need") == 0) {
        bd_risk_stats rs;
        if (bd_list_at_risk(cat, 0, NULL, NULL, &rs) != BD_OK) return die(cat, "cannot work out what needs backing up");
        bd_target t;
        bd_target_get(cat, &t);
        bd_risk_help h;
        int have = rs.files_at_risk && bd_suggest_drive(cat, &h) == BD_OK;
        if (g_json) {
            J_OBJ(NULL);
            j_int("files_total", rs.files_total);
            j_int("files_at_risk", rs.files_at_risk);
            j_int("bytes_at_risk", rs.bytes_at_risk);
            j_int("roots_not_scanned", rs.roots_not_scanned);
            if (have) risk_help_json("plug_in", &h);
            J_END();
        } else {
            char size[32];
            human_bytes(rs.bytes_at_risk, size, sizeof(size));
            printf("%lld of %lld files (%s) have fewer than %d copies in %d places\n", (long long)rs.files_at_risk,
                   (long long)rs.files_total, size, t.copies, t.places);
            if (rs.roots_not_scanned)
                printf("%lld backup roots have not finished a scan yet, so their files are not all counted: scan to finish\n",
                       (long long)rs.roots_not_scanned);
            if (have) {
                printf("plug in next:\n");
                print_risk_help(NULL, &h);
            }
        }
        /* A root that never finished a scan has files no one has counted. */
        if (rs.files_at_risk || rs.roots_not_scanned) problems = 1;
    } else if (strcmp(cmd, "status") == 0) {
        int64_t only = 0;
        if (npos > 0 && !(only = media_id_by_label(cat, pos[0]))) { close_cat(cat); return 1; }
        status_ctx sc = {cat, only, 0, 0};
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_media(cat, print_status, &sc);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot read the drives");
        if (!sc.shown && !g_json) puts(CATT("no drives yet (drive <catalog> <root> <label> sets one up)"));
        /* Encrypted copies with nothing but the passphrase to open them. */
        if (sc.encrypted && bd_catalog_has_passphrase(cat) && !bd_catalog_has_recovery_key(cat))
            fprintf(msg_out(), CATF("warning: %s encrypted and there is no recovery key yet: if the passphrase is forgotten, %s "
                               "copies can never be read, by you or anyone. brodalf-cli recovery-key <catalog> --sheet "
                               "FILE.html makes one and its sheet to print.\n"),
                    sc.encrypted == 1 ? "a drive is" : "drives are", sc.encrypted == 1 ? "its" : "their");
        bd_set_progress sets[16];
        int n = 0;
        if (!g_json && !only && sc.shown && bd_backup_sets(cat, sets, 16, &n) == BD_OK) {
            puts("Full copies");
            print_sets(sets, n < 16 ? n : 16);
        }
    } else if (strcmp(cmd, "export") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t rows = 0;
        if (bd_export_csv(cat, pos[0], &rows) != BD_OK) return die(cat, "cannot export the file list");
        if (g_json) { J_OBJ(NULL); j_str("file", pos[0]); j_int("rows", rows); J_END(); }
        else printf("wrote %lld file%s to %s\n", (long long)rows, PL(rows), pos[0]);
    } else if (strcmp(cmd, "skip") == 0) {
        int64_t root = root_opt(cat, argc, argv);
        if (root < 0) { close_cat(cat); return 1; }
        char *list = root ? bd_source_skip_get(cat, root) : bd_skip_list_get(cat);
        bd_status st = BD_OK;
        const char *add = opt(argc, argv, "--add"), *file = opt(argc, argv, "--set");
        int reset = has_flag(argc, argv, "--reset");
        if (reset) {
            st = root ? bd_source_skip_set(cat, root, NULL) : bd_skip_list_set(cat, NULL);
        } else if (add && list) {
            char *more = malloc(strlen(list) + strlen(add) + 3);
            if (more) {
                size_t n = strlen(list);
                sprintf(more, "%s%s%s\n", list, n && list[n - 1] != '\n' ? "\n" : "", add);
                st = root ? bd_source_skip_set(cat, root, more) : bd_skip_list_set(cat, more);
                free(more);
            }
        } else if (file) {
            FILE *f = fopen(file, "rb");
            char buf[16384];
            size_t n = f ? fread(buf, 1, sizeof(buf) - 1, f) : 0;
            if (f) fclose(f);
            if (!f) { free(list); return refuse(cat, "cannot read that file"); }
            buf[n] = '\0';
            st = root ? bd_source_skip_set(cat, root, buf) : bd_skip_list_set(cat, buf);
        }
        if (st != BD_OK) { free(list); return die(cat, "cannot change the skip list"); }
        if (add || file || reset) {
            free(list);
            list = root ? bd_source_skip_get(cat, root) : bd_skip_list_get(cat);
            save = 1;
            fprintf(msg_out(), "files already in the catalog that this leaves out are marked deleted at the next scan\n");
        }
        if (g_json) { J_OBJ(NULL); j_str("patterns", list ? list : ""); J_END(); }
        else fputs(list ? list : "", stdout);
        free(list);
    } else {
        usage();
        close_cat(cat);
        return 1;
    }

    /* Lines BRODALF now leaves out by default, added to the saved list as
     * the catalog opened: said when that is saved. */
    int added = save ? bd_skip_list_new_defaults(cat) : 0;
    if (save && (save == SAVE_CHANGES ? save_catalog_changes(cat) : save_catalog(cat)) != BD_OK)
        return die_save(cat, "cannot save catalog");
    if (added > 0)
        fprintf(msg_out(),
                "the skip list has %d more line%s that BRODALF now leaves out by default (brodalf-cli skip shows it); "
                "files already in the catalog that %s leaves out are marked deleted at the next scan\n",
                added, added == 1 ? "" : "s", added == 1 ? "it" : "they");
    if (save == 1) forget_cut(cat);
    set_cat(NULL);
    close_cat(cat);
    return problems ? 2 : 0;
}

#ifdef _WIN32
int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    int argc;
    wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char **argv = calloc((size_t)argc + 1, sizeof(char *));
    for (int i = 0; wargv && argv && i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        argv[i] = malloc((size_t)n);
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], n, NULL, NULL);
    }
    LocalFree(wargv);
    g_pos = calloc((size_t)argc + 1, sizeof(*g_pos));
    if (!argv || !g_pos) return 1;
    g_run_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    SetConsoleCtrlHandler(on_console_event, TRUE);
    int rc = run(argc, argv);
    if (g_run_done) SetEvent(g_run_done);
    free(g_pos);
    return rc;
}
#else
int main(int argc, char **argv)
{
    g_pos = calloc((size_t)argc + 1, sizeof(*g_pos));
    if (!g_pos) return 1;
    int rc = run(argc, argv);
    free(g_pos);
    return rc;
}
#endif
