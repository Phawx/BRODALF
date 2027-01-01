/* brodalf-cli: everything the window app does, from the command line. Each
 * command runs once, when you run it; nothing starts by itself. --json
 * prints the result as one JSON value for scripts. */
#include "brodalf.h"
#ifdef _WIN32
#include "winargs.h"
#endif

#include <signal.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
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
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <sys/vfs.h>
#endif

/* ---- What goes to the terminal ------------------------------------------- */

/* The engine still calls the database "the catalog" in some of its messages,
 * and the window app matches those words as they are; the command line says
 * "database" everywhere (UX review 0.19.0, 18), so the engine's messages are
 * put in its words here. Only "catalog" at the start or after one of these
 * words is changed, so a path or a command name (encrypt-catalog) holding it
 * stays as it is. */
static const char *db_words(const char *msg)
{
    static char bufs[4][4096];
    static int next;
    static const char *const before[] = {"the ", "this ", "BRODALF ", "different ", "encrypted ", "recovered ",
                                         "upgrade ", "snapshot ", "write ", "initialise ", "create ", "no ",
                                         "change ", "new "};
    if (!msg || !strstr(msg, "catalog")) return msg;
    char *out = bufs[next];
    next = (next + 1) % 4;
    size_t o = 0, cap = sizeof(bufs[0]) - 12;
    for (const char *p = msg; *p && o < cap;) {
        int swap = 0;
        if (!strncmp(p, "catalog", 7) && !(p[7] >= 'a' && p[7] <= 'z') && p[7] != '-' && p[7] != '_' &&
            p[7] != '.' && p[7] != '/' && p[7] != '\\') {
            if (p == msg) swap = 1;
            for (size_t i = 0; !swap && i < sizeof(before) / sizeof(before[0]); i++) {
                size_t n = strlen(before[i]);
                size_t at = (size_t)(p - msg);
                if (at >= n && !strncmp(p - n, before[i], n) && (at == n || p[-(long)n - 1] == ' ' || p[-(long)n - 1] == '('))
                    swap = 1;
            }
        }
        if (swap) {
            memcpy(out + o, "database", 8);
            o += 8;
            p += 7;
            if (!strncmp(p, " id", 3) && !(p[3] >= 'a' && p[3] <= 'z')) { /* "catalog id" */
                memcpy(out + o, " ID", 3);
                o += 3;
                p += 3;
            }
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = '\0';
    return out;
}
#define bd_catalog_error(c) db_words(bd_catalog_error(c))
#define bd_open_error() db_words(bd_open_error())

/* The last error said on stderr (from its "brodalf: " on), for the JSON
 * error object of --json (UX review 0.19.0, 21). */
static char g_err_said[4096];
static size_t g_err_len;

/* While a prompt is printed: a question is not the error (U57). */
static int g_no_note;

static void err_note(const char *text)
{
    if (g_no_note || !text[0] || text[0] == '\r') return; /* the progress line */
    if (!strncmp(text, "brodalf: ", 9)) g_err_len = 0;
    size_t n = strlen(text);
    if (g_err_len + n >= sizeof(g_err_said)) n = sizeof(g_err_said) - 1 - g_err_len;
    memcpy(g_err_said + g_err_len, text, n);
    g_err_len += n;
    g_err_said[g_err_len] = '\0';
}

/* Everything said on stderr comes after what stdout was given before it, so
 * that piped together they stay in order (UX review 0.19.0, 33). */
static int cli_vfprintf(FILE *f, const char *fmt, va_list ap)
{
    if (f != stderr) return vfprintf(f, fmt, ap);
    fflush(stdout);
    char buf[4096];
    va_list again;
    va_copy(again, ap);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n >= (int)sizeof(buf)) {
        char *big = malloc((size_t)n + 1);
        if (big) {
            vsnprintf(big, (size_t)n + 1, fmt, again);
            fputs(big, stderr);
            err_note(big);
            free(big);
            va_end(again);
            return n;
        }
    }
    va_end(again);
    if (n > 0) {
        fputs(buf, stderr);
        err_note(buf);
    }
    return n;
}

static int cli_fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = cli_vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}

static int cli_fputs(const char *text, FILE *f)
{
    if (f == stderr) {
        fflush(stdout);
        err_note(text);
    }
    return fputs(text, f);
}

#define fprintf cli_fprintf
#define fputs cli_fputs

static const char g_usage_text[] =
        ("usage: brodalf-cli <command> <database.brodalf> [arguments] [--json]\n"
         "\n"
         "Options may come anywhere, also before the database. --help (or -h) after\n"
         "a command shows what that command takes.\n"
         "\n"
         "The database and its backup roots\n"
         "  new      <database> [folder]...            create a new database, with the folders to back up\n"
         "  add      <database> <folder>... [--take-in]\n"
         "                                             add backup roots (folders to back up); --take-in makes the backup\n"
         "                                             roots inside one part of it, without copying again\n"
         "  roots    <database>                        list the backup roots\n"
         "  root-stop   <database> <root>              stop backing up a root (its copies stay and still restore)\n"
         "  root-resume <database> <root>              back a stopped root up again\n"
         "  root-move   <database> <root> <folder>     the root is somewhere else now (another user name, drive letter)\n"
         "  catch-up <database> [--root ROOT] [--both] [--keep] [--before-change] [--accept-changes]\n"
         "                                             files here that are older than their last backup, or missing,\n"
         "                                             since the database was recovered, took in what another copy of it\n"
         "                                             knew, or a root was moved: bring them up to date from the drives\n"
         "                                             plugged in; --both: put the other version beside each file changed\n"
         "                                             in both places; --keep: all are right as they are. Files that a\n"
         "                                             change of many at once left so on the drives are not touched, as\n"
         "                                             ransomware does that: --before-change: take them as they were\n"
         "                                             before it; --accept-changes: it was you, bring them\n"
         "  take-in  <database> <drive>                this database was used on another PC too, or recovered from an older\n"
         "                                             drive: bring in what the copy of it on the drive knows (backups,\n"
         "                                             versions, copies, moves). No file on this PC or the drive changes.\n"
         "                                             Instead of the drive, the copy itself can be given\n"
         "  wait     <database> <root> on|off          on: the root is on a disk or share that is often not there; scans\n"
         "                                             skip it without a word while it cannot be found, and it is never\n"
         "                                             pointed at another folder by its files. It stays on, for the next\n"
         "                                             time, until wait ROOT off\n"
         "  scan     <database> [--bitrot] [--accept ROOT/PATH]... [--shadow-copy] [--gone ROOT]...\n"
         "                                             record files, sizes and checksums; --bitrot also reads unchanged\n"
         "                                             files to find ones damaged on this PC. Those stay listed after\n"
         "                                             every scan until a scan finds them right again, or --accept\n"
         "                                             records one as changed on purpose. --shadow-copy (Windows, as\n"
         "                                             administrator): files in use by another program are read from a\n"
         "                                             shadow copy of their drive instead of being skipped. A root that\n"
         "                                             is not where it was is looked for by its files (under your home\n"
         "                                             folder, on other drive letters) and scanned where one folder\n"
         "                                             holds them. A root whose folder is there but holds other files,\n"
         "                                             or none, is left as it was: say where it is, restore it, or if\n"
         "                                             its files really were deleted, --gone ROOT marks them deleted\n"
         "  deleted  <database> [--new] [--root NAME]  files deleted from their folders, and the drives holding them\n"
         "  deleted-ack    <database> <root> <path> | --all\n"
         "                                             mark deleted files as seen; they stay in the database\n"
         "  deleted-forget <database> <root> <path> | --all [--yes]\n"
         "                                             stop tracking deleted files: that file, or those in that folder\n"
         "                                             (their copies stay on the drives, but on an encrypted drive\n"
         "                                             BRODALF can no longer restore them). It asks first\n"
         "  skip     <database> [--root NAME] [--add PATTERN | --set FILE | --reset]\n"
         "                                             show or change what scans leave out (the database's list, or one\n"
         "                                             root's own list); a line in double quotes keeps the spaces at\n"
         "                                             its ends (\"/notes \"); --add can be given more than once\n"
         "\n"
         "Drives\n"
         "  A <drive> is the folder a drive is plugged in at (E:\\, /media/you/USB1), or\n"
         "  its name when it is plugged in where it was last seen.\n"
         "  drive    <database> <drive folder> <name> [--encrypt [--hide-names]] [--location TEXT] [--new]\n"
         "  drive    <database> <drive folder> --wiped NAME | --same NAME [--id ID] [--location TEXT]\n"
         "  drive    <database> <drive folder> --not-for-backups\n"
         "                                             set up a drive or folder as a backup drive; --hide-names also\n"
         "                                             hides file and folder names on an encrypted drive (a database\n"
         "                                             with such a drive needs BRODALF 0.9.0 or newer). First it lists\n"
         "                                             drives the disk may be, wiped (the same disk, or not seen for 30\n"
         "                                             days with the same name or size): --wiped NAME sets it up again\n"
         "                                             as that drive, its copies marked missing; --new sets it up as a\n"
         "                                             new drive all the same. --same NAME: the disk is that drive, its\n"
         "                                             ID file lost or damaged but its copies still on it: the ID file\n"
         "                                             is written back and its copies keep counting, each to be read\n"
         "                                             back (verify <database> <drive> --unread).\n"
         "                                             --not-for-backups: it is another disk than the drives it looks\n"
         "                                             like, and not to be a drive: it is not asked about again\n"
         "  drives   <database>                        every drive: make, model, serial, health, where it is kept\n"
         "  status   <database> [drive]                where each drive stands: what it holds, its last backup and check\n"
         "  drive-location <database> <drive> [text]   say where a drive is kept (no text clears it)\n"
         "  drive-rename   <database> <drive> <new name>\n"
         "  drive-lost     <database> <drive> lost|broken [--yes] [--id ID]\n"
         "                                             its copies stop counting; the current versions of what it held\n"
         "                                             are backed up again (it says what that leaves of older versions\n"
         "                                             and deleted files)\n"
         "  drive-found    <database> <drive>          it turned up again: its copies count again (says when they were\n"
         "                                             last checked; check it to be sure)\n"
         "  leftovers <database> <drive> [--remove [--yes]]\n"
         "                                             half-written files that copies which stopped partway (as at a\n"
         "                                             power cut) left on the drive: BRODALF's own, ending in\n"
         "                                             .brodalf-tmp. --remove removes them, and nothing else. Also the\n"
         "                                             files there that are no version of a file of yours\n"
         "  drive-test     <database> <drive> write [--yes] [--anyway]\n"
         "                                             test whether the drive holds what it says: fill its free space\n"
         "                                             (less what BRODALF keeps free) with test data, BRODALF's own\n"
         "                                             files in their own folder. Then unplug it, plug it in again and\n"
         "                                             run read. Nothing is backed up to it until then. Not on the\n"
         "                                             disk of your files or a RAM disk unless --anyway\n"
         "  drive-test     <database> <drive> read     read the test data back, then remove it. A drive that fails holds\n"
         "                                             less than it says: its copies stop counting and nothing is backed\n"
         "                                             up to it\n"
         "  drive-test     <database> <drive> remove   remove the test data without reading it back\n"
         "  drive-test     <database> <drive> [unreadable]\n"
         "                                             how its last test went; unreadable: after it was plugged in again\n"
         "                                             its test data could not be read at all (it failed)\n"
         "\n"
         "Backup\n"
         "  preview  <database> <drive>                what a backup to the drive would do, doing none of it\n"
         "                                             (a drive not plugged in: by the room it had when last seen)\n"
         "  changed  <database> [drive]                files whose contents changed since their copy on the drive (no\n"
         "                                             drive: on any drive), in ways no drive holds yet, or that are\n"
         "                                             gone from their folder\n"
         "  backup   <database> <drive>... | --plugged [--scan] [--parallel] [--shadow-copy] [--accept-changes]\n"
         "                                             copy everything the drive does not hold yet, as the last scan\n"
         "                                             found it (--scan: scan first, then back up); no file of yours on\n"
         "                                             the drive is overwritten or deleted (a copy a check found damaged\n"
         "                                             is set aside whole under .versions, and the good one put in its\n"
         "                                             place). Starred files go first, then smaller ones before bigger\n"
         "                                             ones. --plugged: every drive of this database that is plugged in,\n"
         "                                             but one where none of the files to copy fits (named, and left\n"
         "                                             out). With several drives, one after another, or all at once with\n"
         "                                             --parallel or the parallel_copies\n"
         "                                             option (each file is read once); a drive not plugged in is left\n"
         "                                             out and the others are backed up. When many of the files a drive\n"
         "                                             holds, or of one root's files, changed and no drive holds them\n"
         "                                             yet (what ransomware looks like), nothing is copied to it unless\n"
         "                                             --accept-changes is given: the other drives are backed up (exit\n"
         "                                             2), exit 5 when it is every drive. Until you accept it, the change\n"
         "                                             holds for any drive that would take the changed files, also one\n"
         "                                             that holds none of them yet. A backup root that cannot be\n"
         "                                             found, or that the last scan held back, is left out. Without the\n"
         "                                             passphrase, files in folders set to be encrypted, and encrypted\n"
         "                                             drives, wait for it; the rest is backed up. --shadow-copy: as for\n"
         "                                             scan; one shadow copy for all drives\n"
         "  pending  <database> [drive] [--all]        what the next backup copies: to that drive, or every file short\n"
         "                                             of the copies you want (first 50; --all for all)\n"
         "  check    <database> <drive>                read every copy on the drive back and check it\n"
         "  check    <database> <drive> --accept-old   stop listing its bad copies of older versions\n"
         "                                             (no backup writes those again)\n"
         "  verify   <database> <drive> [--days N]     read back only copies not read back in N days\n"
         "  verify   <database> <drive> --unread       read back only copies never read back since they were written\n"
         "  compress <database> <drive> [on|off]       Windows' own file compression for BRODALF's folder on the drive:\n"
         "                                             say whether it is on, or turn it on or off (NTFS drives only)\n"
         "  sets     <database>                        progress toward each full set of backups\n"
         "  at-risk  <database> [--root NAME] [--all]  files short of the copies you want, and which drive helps\n"
         "  need     <database>                        what needs backing up, and the drive to plug in\n"
         "  largest  <database> [N]                    the N largest files (default 20)\n"
         "  old-versions <database> [N]                the N files whose older versions take the most space on your\n"
         "                                             drives (default 20); none is ever removed\n"
         "  target   <database> [copies]               show or set how many copies of every file, each on a separate disk\n"
         "\n"
         "Starred files and extra places\n"
         "  star     <database> <root> [path]          star a file or folder (no path: the whole root)\n"
         "  unstar   <database> <root> [path]\n"
         "  stars    <database>                        the starred files and folders\n"
         "  place    <database> <folder> <description> [--limit SIZE] [--encrypt [--hide-names]]\n"
         "                                             a folder (a Dropbox or OneDrive folder, a network share) that\n"
         "                                             also gets the starred files; say what and where it is. Its copies\n"
         "                                             never count toward the copies you want\n"
         "  place-limit <database> <place> <SIZE|none> copy there only up to SIZE in all (like 2GB)\n"
         "  places   <database>                        each extra place and how its starred files stand\n"
         "  (back up to an extra place with backup, like a drive)\n"
         "\n"
         "Encrypting chosen folders\n"
         "  encrypt-folder <database> <root> [path]    encrypt that file or folder's copies on every drive\n"
         "  plain-folder   <database> <root> [path]    new copies of it are plain files again\n"
         "  encrypted-folders <database>               the folders set to be encrypted, and what it costs in time\n"
         "\n"
         "Finding and restoring files\n"
         "  tree     <database> [--drive DRIVE]...     the folder tree and what is available\n"
         "  search   <database> <words>... [--drive DRIVE]...\n"
         "                                             find files and folders by name, and the drives holding them; a\n"
         "                                             name matches when it holds every word given; * and ? in a word\n"
         "                                             are wildcards (*.pdf); accents need not be typed (resume finds\n"
         "                                             Résumé)\n"
         "  versions <database> <root> <path> [--drive DRIVE]...\n"
         "                                             every version of a file and its copies\n"
         "  restore  <database> <dest> [--root NAME] [--path PATH] [--deleted | --changed | --before-change [--not-sure] | --before WHEN] [--keep-both] [--without-left-out] [--drive DRIVE]...\n"
         "                                             restore files as they are now (or, with --deleted, the deleted\n"
         "                                             ones as last seen; with --changed, only the files a mass change\n"
         "                                             changed or deleted, as they were before it; with\n"
         "                                             --before-change, every file as it is now, but those a change of\n"
         "                                             many files hit as they were before it (--not-sure: only those\n"
         "                                             of which that cannot be told, in their newer version); with --before WHEN,\n"
         "                                             every file as it was then, like 2026-12-01 or \"2026-12-01 14:30\");\n"
         "                                             a file whose newest contents were never\n"
         "                                             backed up comes back as the newest version that was; nothing is\n"
         "                                             overwritten (--keep-both: a file in the way gets the restored one\n"
         "                                             beside it, as \"name (restored <day>).ext\"). Files a skip rule\n"
         "                                             leaves out of backups that a drive holds come back as they were\n"
         "                                             when it began to (not with --without-left-out). --path takes a file\n"
         "                                             or folder as search prints it (ROOT/PATH), or a path inside\n"
         "                                             --root. With one backup root, or --root, the files go straight\n"
         "                                             into <dest>; with several, each root's files go into a folder of\n"
         "                                             its own name there. The passphrase is asked for first if files\n"
         "                                             need it\n"
         "  restore-version <database> <root> <path> <version> <dest folder> [--keep-both] [--drive DRIVE]...\n"
         "                                             restore one version of one file\n"
         "  restore-plan <database> [--root NAME] [--path PATH] [--dest DIR] [--deleted | --changed | --before-change [--not-sure] | --before WHEN] [--keep-both] [--without-left-out] [--drive DRIVE]...\n"
         "                                             which drives a restore needs, in order\n"
         "  export   <database> <file.csv> [--replace] [--yes]\n"
         "                                             every file and the drives holding it, for a spreadsheet; a file\n"
         "                                             there is written over only with --replace\n"
         "\n"
         "A lost database, passphrases and settings\n"
         "  recover  <drive folder>... <new database> [--id ID] [--recovery-key]\n"
         "                                             start again from the newest database copy on the drives (or give\n"
         "                                             one database copy file instead of drives); when it does not open,\n"
         "                                             the next older one is tried, on any of them\n"
         "  recovery-key <database> [--sheet FILE.html] [--drive DRIVE]... [--yes] [--key-in-backups]\n"
         "                                             make a recovery key (and print the recovery sheet); one there\n"
         "                                             already is replaced only once you say so (--yes). A sheet in a\n"
         "                                             backup root, on a drive or in an extra place would put the key\n"
         "                                             where others can read it: asked, and without a terminal done only\n"
         "                                             with --key-in-backups (--yes does not answer it)\n"
         "  sheet    <database> <file.html> [--key-in-backups]\n"
         "                                             write the recovery sheet to print (--key-in-backups: as for\n"
         "                                             recovery-key)\n"
         "  passphrase <database> [--recovery-key] [--drive DRIVE]...\n"
         "                                             set or change the passphrase (forgotten: unlock with the recovery\n"
         "                                             key, then set a new one)\n"
         "  encrypt-database <database> on|off         encrypt the .brodalf file itself (encrypt-catalog, its old name,\n"
         "                                             works too)\n"
         "  option   <database> [name [value]]         show or set options (run it to see them)\n"
         "\n"
         "BRODALF starts nothing by itself: every command runs once, when you run it.\n"
         "Ctrl+C stops a long command between files; what it finished is kept (on\n"
         "Windows also Ctrl+Break, closing the window, signing out or shutting down).\n"
         "\n"
         "Before something that cannot easily be undone, a command asks you to type yes.\n"
         "Without a terminal it does nothing unless given --yes.\n"
         "\n"
         "Exit codes, for scripts and the Task Scheduler:\n"
         "  0  done, and nothing was left undone\n"
         "  1  an error: the message says what failed (a mistyped command, a wrong\n"
         "     passphrase, a name or file that is not there)\n"
         "  2  done, but with problems to look at: files that could not be read or\n"
         "     copied, did not fit on the drive while a file is short of the copies\n"
         "     you want, or wait for the passphrase (as do\n"
         "     encrypted drives, without it), backup roots left out, a drive named\n"
         "     that is not plugged in or went away while others were backed up, a\n"
         "     drive left out because many files changed (the others were backed up), or the\n"
         "     database could not be copied to the drive, or files the scan could not read\n"
         "     (backup); copies missing or\n"
         "     damaged (check, verify); files that could not be read, files damaged on\n"
         "     this PC, backup roots not found, cloud files changed on another device,\n"
         "     or links not followed (scan); files not restored, or restored only as\n"
         "     an older version (restore, restore-version); files short of the\n"
         "     copies you want (need, at-risk, pending without a drive); files or\n"
         "     folders the scan could not read, and backup roots that cannot be found\n"
         "     or never finished a scan (need, at-risk, pending, backup); files whose\n"
         "     compression could not be changed (compress); a drive that failed the drive test (drive-test)\n"
         "  3  stopped with Ctrl+C; what it finished is kept\n"
         "  4  not possible now: the drive is not plugged in (no drive of the database\n"
         "     is, with --plugged), or went away during the job (what it finished first\n"
         "     is kept), or the database is open in the window or another command. Try\n"
         "     again later; no error report\n"
         "  5  many files changed or were deleted since the last backup, so nothing was backed up to any drive: look at them\n"
         "     (preview, changed) and back up with --accept-changes if you meant it\n"
         "  130  Ctrl+C while a question waited for an answer (a yes, a passphrase):\n"
         "       nothing more was done\n"
         "\n"
         "--drive connects a drive for this command (tree, search, versions and the\n"
         "restores also find the other drives plugged in). Files are shown as available\n"
         "only when a correct copy is on a connected drive. A root is named as `roots`\n"
         "lists it. Where a command takes <root> <path>, the file as the lists print it\n"
         "(ROOT/PATH, one argument) works too.\n"
         "--json prints the result as one JSON value (messages go to stderr): a list\n"
         "(an array) for a command that lists things, like roots or drives, and an\n"
         "object for the others. When the command fails, it is an object with \"error\",\n"
         "with the exit code, what kind of failure and the message.\n"
         "Two drives may share a name from before names had to differ: drives then shows\n"
         "their IDs, and --id ID with the name says which one. While two share the name,\n"
         "a command that changes a drive (drive-lost, drive-found, drive-rename,\n"
         "drive-location, place-limit, drive --wiped or --same) changes neither until\n"
         "--id says which one is meant.\n"
         "\n"
         "When something fails, an error report is saved with instructions for posting\n"
         "it as a GitHub issue. The app log is kept in the file named by BRODALF_LOG, or\n"
         "%LOCALAPPDATA%\\BRODALF\\brodalf.log (Windows) and\n"
         "~/.local/state/brodalf/brodalf.log (elsewhere).\n"
         "\n"
         "Passphrases are asked for on the terminal, or taken from the environment\n"
         "variables BRODALF_PASSPHRASE and (when setting one) BRODALF_NEW_PASSPHRASE.\n"
         "With --recovery-key, the recovery key is asked for instead of the passphrase\n"
         "(never give it on the command line), or taken from the environment variable\n"
         "BRODALF_RECOVERY_KEY.\n");

static const char *const g_commands[] = {
    "add", "at-risk", "backup", "catch-up", "changed", "check", "compress", "deleted", "deleted-ack", "deleted-forget", "drive",
    "drive-found", "drive-location", "drive-lost", "drive-rename", "drive-test", "drives", "encrypt-catalog",
    "encrypt-database", "encrypt-folder", "encrypted-folders", "export", "largest", "leftovers", "need", "new",
    "old-versions", "option", "passphrase", "pending", "place", "place-limit", "places", "plain-folder", "preview",
    "recover", "recovery-key", "restore", "restore-plan", "restore-version", "root-move", "root-resume", "root-stop",
    "roots", "scan", "search", "sets", "sheet", "skip", "sources", "star", "stars", "status", "take-in", "target", "tree", "unstar",
    "verify", "versions", "wait"};
#define N_COMMANDS (sizeof(g_commands) / sizeof(g_commands[0]))

static int command_known(const char *cmd)
{
    for (size_t i = 0; i < N_COMMANDS; i++)
        if (strcmp(cmd, g_commands[i]) == 0) return 1;
    return 0;
}

/* Edits from a to b: a letter added, taken out or changed, or two letters
 * next to each other swapped ("stauts" is one from "status"). */
static size_t edit_distance(const char *a, const char *b)
{
    size_t n = strlen(a), m = strlen(b);
    if (n > 60 || m > 60) return 99;
    size_t d[61][61];
    for (size_t i = 0; i <= n; i++) d[i][0] = i;
    for (size_t j = 0; j <= m; j++) d[0][j] = j;
    for (size_t i = 1; i <= n; i++)
        for (size_t j = 1; j <= m; j++) {
            size_t v = d[i - 1][j - 1] + (a[i - 1] != b[j - 1]);
            if (d[i - 1][j] + 1 < v) v = d[i - 1][j] + 1;
            if (d[i][j - 1] + 1 < v) v = d[i][j - 1] + 1;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] && d[i - 2][j - 2] + 1 < v) v = d[i - 2][j - 2] + 1;
            d[i][j] = v;
        }
    return d[n][m];
}

/* The word in list nearest to a mistyped one: the only one it starts, or
 * the one fewest edits away (at most 2, or 1 for a short word). */
static const char *nearest(const char *word, const char *const *list, size_t n)
{
    const char *best = NULL, *prefix_of = NULL;
    size_t best_d = strlen(word) <= 4 ? 2 : 3, len = strlen(word);
    int prefixes = 0;
    for (size_t i = 0; i < n; i++) {
        if (len >= 3 && strncmp(list[i], word, len) == 0) {
            prefixes++;
            prefix_of = list[i];
        }
        size_t d = edit_distance(word, list[i]);
        if (d < best_d) {
            best_d = d;
            best = list[i];
        }
    }
    if (!best && prefixes == 1) return prefix_of;
    return best;
}

/* The known command nearest to a mistyped one. */
static const char *command_near(const char *cmd)
{
    return nearest(cmd, g_commands, N_COMMANDS);
}

/* The name the help lists a command under. */
static const char *help_name(const char *cmd)
{
    if (strcmp(cmd, "sources") == 0) return "roots";                     /* its old name */
    if (strcmp(cmd, "encrypt-catalog") == 0) return "encrypt-database"; /* its old name */
    return cmd;
}

/* The lines of the help that are about cmd (its line and the indented
 * ones under it), to out. 0 if the help has none. */
static const char *command_options(const char *cmd);

/* What an option is for, for the help of a command whose own lines do not
 * show it (full pass 0.23.0, U80). */
static const struct { const char *opt, *what; } g_option_words[] = {
    {"--id", "--id ID           which drive, where two have the same name (drives shows their IDs)"},
    {"--yes", "--yes             go ahead without asking first"},
    {"--source", "--source ROOT     the same as --root"},
    {"--take-in", "--take-in         a folder that holds backup roots takes them in: they become part of it, and\n"
                  "                      nothing is copied again"},
    {"--changed", "--changed         only the files a mass change changed or deleted, as they were before it"},
    {"--recovery-key", "--recovery-key    unlock the database with the recovery key instead of the passphrase"},
    {"--before-change", "--before-change   every file as it was last, but those that a change of many files at once hit as\n"
                        "                      they were before it; with --before WHEN, one that began then or later"},
    {"--not-sure", "--not-sure        with --before-change: only the files that it gives as before though it cannot be told\n"
                   "                      whether the change hit them, in their newer version"},
    {"--before", "--before WHEN     every file as it was at that time (like 2026-12-01 or \"2026-12-01 14:30\")"},
};

/* Whether text has the option as a word of its own. */
static int has_option_word(const char *text, size_t len, const char *opt_)
{
    size_t n = strlen(opt_);
    for (size_t i = 0; i + n <= len; i++)
        if (!strncmp(text + i, opt_, n) && (i + n == len || !(isalnum((unsigned char)text[i + n]) || text[i + n] == '-')))
            return 1;
    return 0;
}

static int command_help(FILE *out, const char *cmd)
{
    cmd = help_name(cmd);
    size_t n = strlen(cmd);
    int printing = 0, found = 0;
    char shown[8192];
    size_t shown_len = 0;
    for (const char *line = g_usage_text; *line;) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (len > 2 + n && strncmp(line, "  ", 2) == 0 && strncmp(line + 2, cmd, n) == 0 && line[2 + n] == ' ') printing = found = 1;
        else if (printing && !(len > 20 && strspn(line, " ") >= 20)) printing = 0;
        if (printing) {
            fprintf(out, "%.*s\n", (int)len, line);
            if (shown_len + len + 1 < sizeof(shown)) {
                memcpy(shown + shown_len, line, len);
                shown_len += len;
                shown[shown_len++] = '\n';
            }
        }
        line = end ? end + 1 : line + len;
    }
    /* Every option it takes, also those its lines leave out. */
    if (found) {
        const char *opts = command_options(cmd);
        int first = 1;
        for (size_t i = 0; i < sizeof(g_option_words) / sizeof(g_option_words[0]); i++) {
            const char *o = g_option_words[i].opt;
            size_t on = strlen(o);
            int takes = 0;
            for (const char *p = opts; (p = strstr(p, o)) != NULL; p += on)
                if ((p == opts || p[-1] == ' ') && (p[on] == ' ' || !p[on])) takes = 1;
            /* Every command that opens a database takes it (critique
             * 0.26.0, 74). */
            if (!strcmp(o, "--recovery-key") && strcmp(cmd, "new") != 0) takes = 1;
            if (!takes || has_option_word(shown, shown_len, o)) continue;
            if (first) fprintf(out, "  also:\n");
            first = 0;
            /* place-limit's --id picks a place, not a drive (critique
             * 0.25.0, 44). */
            if (!strcmp(o, "--id") && !strcmp(cmd, "place-limit"))
                fprintf(out, "    --id ID           which place, where two have the same name (drives shows their IDs)\n");
            else
                fprintf(out, "    %s\n", g_option_words[i].what);
        }
    }
    return found;
}

/* ---- Options ---------------------------------------------------------------- */

/* The options that take a value. */
static const char *const with_value[] = {"--drive", "--root", "--source", "--path", "--dest", "--location", "--days",
                                         "--add", "--set", "--accept", "--sheet", "--id", "--gone", "--limit", "--wiped",
                                         "--same", "--before"};
#define N_WITH_VALUE (sizeof(with_value) / sizeof(with_value[0]))
/* The options that take none. */
static const char *const no_value[] = {"--json", "--yes", "--all", "--bitrot", "--deleted", "--encrypt", "--hide-names",
                                       "--new", "--parallel", "--reset", "--shadow-copy", "--unread", "--plugged",
                                       "--accept-changes", "--recovery-key", "--take-in", "--keep-both", "--without-left-out", "--remove",
                                       "--scan", "--help", "--anyway", "--changed", "--replace", "--key-in-backups",
                                       "--keep"};
#define N_NO_VALUE (sizeof(no_value) / sizeof(no_value[0]))

/* Every command takes these. */
static const char g_every_command[] = "--json --recovery-key --help";

/* Each command's own options (UX review 0.19.0, 22): one it does not take is
 * refused, never quietly ignored. */
static const struct { const char *cmd, *opts; } g_command_options[] = {
    {"new", "--take-in"},
    {"add", "--take-in"},
    {"scan", "--bitrot --accept --shadow-copy --gone"},
    {"catch-up", "--root --source --both --keep --before-change --accept-changes"},
    {"take-in", "--id"},
    {"deleted", "--new --root --source"},
    {"deleted-ack", "--all"},
    {"deleted-forget", "--all --yes"},
    {"skip", "--root --source --add --set --reset"},
    {"drive", "--encrypt --hide-names --location --new --wiped --same --id --yes --not-for-backups"},
    {"status", "--id"},
    {"drive-location", "--id"},
    {"drive-rename", "--id"},
    {"drive-lost", "--yes --id"},
    {"drive-found", "--id"},
    {"leftovers", "--remove --yes --id"},
    {"drive-test", "--yes --id --anyway"},
    {"preview", "--id"},
    {"changed", "--id"},
    {"backup", "--plugged --parallel --shadow-copy --accept-changes --scan --id"},
    {"pending", "--all --id"},
    {"check", "--id --accept-old"},
    {"verify", "--days --unread --id"},
    {"compress", "--id"},
    {"at-risk", "--root --source --all"},
    {"place", "--limit --encrypt --hide-names"},
    {"place-limit", "--id"},
    {"tree", "--drive"},
    {"search", "--drive"},
    {"versions", "--drive"},
    {"restore", "--root --source --path --deleted --keep-both --without-left-out --drive --yes --changed --before-change --not-sure --before"},
    {"restore-version", "--keep-both --drive --yes"},
    {"restore-plan", "--root --source --path --dest --deleted --keep-both --without-left-out --drive --changed --before-change --not-sure --before"},
    {"recover", "--id"},
    {"recovery-key", "--sheet --drive --yes --key-in-backups"},
    {"sheet", "--key-in-backups"},
    {"export", "--replace --yes"},
    {"passphrase", "--drive"},
};

/* Whether word is one of the words in the space-separated list. */
static int in_words(const char *list, const char *word)
{
    size_t n = strlen(word);
    for (const char *p = list; (p = strstr(p, word)) != NULL; p += n)
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n])) return 1;
    return 0;
}

static const char *command_options(const char *cmd)
{
    for (size_t i = 0; i < sizeof(g_command_options) / sizeof(g_command_options[0]); i++)
        if (strcmp(cmd, g_command_options[i].cmd) == 0) return g_command_options[i].opts;
    return "";
}

static int option_takes_value(const char *arg)
{
    for (size_t k = 0; k < N_WITH_VALUE; k++)
        if (strcmp(arg, with_value[k]) == 0) return 1;
    return 0;
}

static int option_known_anywhere(const char *arg)
{
    if (option_takes_value(arg)) return 1;
    for (size_t k = 0; k < N_NO_VALUE; k++)
        if (strcmp(arg, no_value[k]) == 0) return 1;
    return 0;
}

/* Whether this argument is an option: --anything, or -h. */
static int is_option_arg(const char *arg)
{
    return strncmp(arg, "--", 2) == 0 || strcmp(arg, "-h") == 0;
}

static const char *g_cmd; /* the command being run, for usage() */

static int g_npos = -1; /* how many arguments followed the catalog, for usage() */

/* Arguments that do not fit the command: what was wrong (why, or else how
 * many it was given), then what it takes, on stderr (UX review D). */
static void usage_because(const char *why)
{
    if (g_cmd && command_known(g_cmd)) {
        if (why) fprintf(stderr, "brodalf: %s: %s. It takes:\n", g_cmd, why);
        else if (g_npos == 0)
            /* Not "given 0 things" (critique 0.25.0, 31). */
            fprintf(stderr, "brodalf: %s needs more after the database. It takes:\n", g_cmd);
        else if (g_npos > 0)
            fprintf(stderr, "brodalf: %s was given %d %s after the database, which is not what it needs. It takes:\n", g_cmd,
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

/* A word given where on or off goes: named, with the choices (fix check
 * 0.24.0, U123), as drive-test names a wrong step. after says what comes
 * before it, nothing_too that giving nothing there does something too. */
static void on_off_because(const char *word, const char *after, const char *nothing_too)
{
    char why[600], low[8] = "";
    const char *guess = NULL;
    size_t n = strlen(word);
    for (size_t i = 0; i < n && i + 1 < sizeof(low); i++) low[i] = (char)tolower((unsigned char)word[i]);
    if (n <= 3 && strncmp(low, "on", 2) == 0) guess = "on";
    else if (n <= 4 && strncmp(low, "of", 2) == 0) guess = "off";
    snprintf(why, sizeof(why), "\"%s\" is not on or off%s%s%s: after %s comes on or off%s", word, guess ? " (did you mean " : "",
             guess ? guess : "", guess ? "?)" : "", after, nothing_too ? nothing_too : "");
    usage_because(why);
}

/* ---- JSON output --------------------------------------------------------- */

/* With --json, what a command prints is kept until it ends: done, it is
 * printed as it is; failed, it comes inside the error object, so stdout is
 * always one JSON value (UX review 0.19.0, 21). */
static int g_json;
static int j_depth;
static int j_first[64] = {1};
static char j_closer[64];
static char *g_jbuf;
static size_t g_jlen, g_jcap;
static int g_jvalues; /* the values at the top, each ended by a newline */

static void jout(const char *s, size_t n)
{
    if (g_jlen + n + 1 > g_jcap) {
        size_t cap = g_jcap ? g_jcap * 2 : 65536;
        while (cap < g_jlen + n + 1) cap *= 2;
        char *more = realloc(g_jbuf, cap);
        if (!more) return;
        g_jbuf = more;
        g_jcap = cap;
    }
    memcpy(g_jbuf + g_jlen, s, n);
    g_jlen += n;
    g_jbuf[g_jlen] = '\0';
}

static void jputc(int c)
{
    char ch = (char)c;
    jout(&ch, 1);
}

static void jputs(const char *s) { jout(s, strlen(s)); }

static void jprintf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) jout(buf, (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
}

static void j_sep(void)
{
    if (!j_first[j_depth]) jputc(',');
    j_first[j_depth] = 0;
}

static unsigned half_char(const unsigned char *c);

static void j_text(const char *s)
{
    jputc('"');
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        unsigned half = half_char(p);
        if (half) {
            jprintf("\\u%04x", half);
            p += 2;
            continue;
        }
        if (*p == '"' || *p == '\\') { jputc('\\'); jputc(*p); }
        else if (*p == '\n') jputs("\\n");
        else if (*p == '\r') jputs("\\r");
        else if (*p == '\t') jputs("\\t");
        else if (*p < 0x20) jprintf("\\u%04x", *p);
        else jputc(*p);
    }
    jputc('"');
}

/* The key the next value without one goes under (backup --scan puts the
 * backup's result under "backup", beside "scan"). */
static const char *g_jkey;

static void j_key(const char *k)
{
    if (!k && g_jkey && j_depth > 0) { k = g_jkey; g_jkey = NULL; }
    j_sep();
    if (k) { j_text(k); jputc(':'); }
}

static void j_open(const char *k, int c)
{
    j_key(k);
    jputc(c);
    if (j_depth < 63) {
        j_first[++j_depth] = 1;
        j_closer[j_depth] = c == '{' ? '}' : ']';
    }
}

static void j_close(int c)
{
    jputc(c);
    if (j_depth > 0) j_depth--;
    if (j_depth == 0) { jputc('\n'); j_first[0] = 1; g_jvalues++; }
}

#define J_OBJ(k) j_open(k, '{')
#define J_END() j_close('}')
#define J_ARR(k) j_open(k, '[')
#define J_END_ARR() j_close(']')

static void j_int(const char *k, int64_t v)
{
    j_key(k);
    jprintf("%lld", (long long)v);
}

static void j_str(const char *k, const char *v)
{
    j_key(k);
    j_text(v);
}

static void j_bool(const char *k, int v)
{
    j_key(k);
    jputs(v ? "true" : "false");
}

/* What kind of failure the command ended with, for the JSON error object. */
static const char *g_err_kind;

static void fail_kind(const char *kind)
{
    if (!g_err_kind) g_err_kind = kind;
}

/* With --json, at the end: what the command printed, or when it failed
 * (exit 1, 3, 4, 5 or 130) one object with "error" and, under "output",
 * what it printed before it failed. */
static int json_finish(int rc)
{
    if (!g_json) return rc;
    while (j_depth > 0) j_close(j_closer[j_depth]);
    if (rc == 0 || rc == 2) {
        if (g_jlen) fwrite(g_jbuf, 1, g_jlen, stdout);
        fflush(stdout);
        return rc;
    }
    char *out = g_jbuf;
    size_t out_len = g_jlen;
    int values = g_jvalues;
    g_jbuf = NULL;
    g_jlen = g_jcap = 0;
    j_first[0] = 1;
    const char *kind = g_err_kind ? g_err_kind
                       : rc == 3  ? "stopped"
                       : rc == 4  ? "not_available"
                       : rc == 5  ? "many_files_changed"
                       : rc == 130 ? "cancelled"
                                   : "error";
    char msg[sizeof(g_err_said)];
    const char *m = g_err_said;
    if (!strncmp(m, "brodalf: ", 9)) m += 9;
    snprintf(msg, sizeof(msg), "%s", m);
    size_t n = strlen(msg);
    while (n && (msg[n - 1] == '\n' || msg[n - 1] == ' ')) msg[--n] = '\0';
    J_OBJ(NULL);
    J_OBJ("error");
    j_int("exit_code", rc);
    j_str("kind", kind);
    j_str("message", msg);
    J_END();
    /* What scripts of earlier versions read. */
    if (!strcmp(kind, "not_available")) { j_bool("not_available", 1); j_str("why", msg); }
    if (!strcmp(kind, "drive_gone")) j_bool("drive_gone", 1);
    if (!strcmp(kind, "stopped")) j_bool("stopped", 1);
    while (out_len && out[out_len - 1] == '\n') out_len--;
    if (out_len) {
        j_key("output");
        if (values > 1) jputc('[');
        for (size_t i = 0; i < out_len; i++) jputc(out[i] == '\n' ? ',' : out[i]);
        if (values > 1) jputc(']');
    }
    J_END();
    free(out);
    fwrite(g_jbuf, 1, g_jlen, stdout);
    fflush(stdout);
    return rc;
}

/* Messages for the person; with --json they go to stderr so stdout stays JSON. */
static FILE *msg_out(void) { return g_json ? stderr : stdout; }

/* "s" after a count other than 1. */
#define PL(n) ((n) == 1 ? "" : "s")

/* "1 file", "2 files": a count with its noun (UX review 0.19.0, 36). Kept
 * until eight more were made. */
static const char *count_of(int64_t n, const char *one, const char *many)
{
    static char buf[8][96];
    static int next;
    char *b = buf[next++ & 7];
    snprintf(b, sizeof(buf[0]), "%lld %s", (long long)n, n == 1 ? one : many);
    return b;
}

/* How many backup drives there are (lost ones too: drives says why they do
 * not count) and extra places not marked lost (bd_list_media). */
typedef struct { int64_t drives, places; } media_count;

static int media_count_cb(void *ctx, const bd_media_info *m)
{
    media_count *c = ctx;
    if (!m->secondary) c->drives++;
    else if (!m->lost_ms) c->places++;
    return 0;
}

/* The catalog as given on the command line, for the commands that hints
 * print: they can then be pasted as they are. */
static const char *g_cat_path;

/* A path or name as one word of a command to paste into a shell, as it is
 * when nothing in it needs quoting; else in double quotes, or on POSIX in
 * single quotes when it holds what a shell reads inside double quotes ($,
 * `, ", \ or !), so a hint runs as printed (full pass 0.23.0, U48, U120).
 * Kept until eight more were made. */
static const char *sh_word(const char *w)
{
    static char buf[8][2200];
    static int next;
    char *out = buf[next];
    next = (next + 1) % 8;
    if (!w) w = "";
    int plain = *w != 0, special = 0;
    for (const unsigned char *c = (const unsigned char *)w; *c; c++) {
#ifdef _WIN32
        /* A backslash needs no quotes in cmd or PowerShell, and a drive's
         * root (E:\) is then printed as it is typed (U48). */
        if (*c == '\\') continue;
#endif
        if (!(isalnum(*c) || *c >= 0x80 || strchr("_-./:@+=,%", *c))) plain = 0;
        if (strchr("$`\"\\!", *c)) special = 1;
    }
    size_t n = 0, cap = sizeof(buf[0]) - 6;
    if (plain) {
        snprintf(out, sizeof(buf[0]), "%s", w);
        return out;
    }
#ifndef _WIN32
    if (special) {
        out[n++] = '\'';
        for (const char *c = w; *c && n < cap; c++) {
            if (*c == '\'') { memcpy(out + n, "'\\''", 4); n += 4; }
            else out[n++] = *c;
        }
        out[n++] = '\'';
        out[n] = 0;
        return out;
    }
#endif
    (void)special;
    out[n++] = '"';
    for (const char *c = w; *c && n < cap; c++) out[n++] = *c;
    /* A backslash before the closing quote would make Windows read the
     * quote as part of the word ("D:\My Backups\" is broken in cmd and in
     * PowerShell): a folder's trailing backslash gets a "." after it, which
     * names the same folder (U48). */
    if (n > 1 && out[n - 1] == '\\') out[n++] = '.';
    out[n++] = '"';
    out[n] = 0;
    return out;
}

/* A drive's or root's name in a command: always in quotes. */
static const char *sh_name(const char *name)
{
    static char buf[4][2210];
    static int next;
    const char *w = sh_word(name);
    if (*w == '"' || *w == '\'') return w;
    char *out = buf[next];
    next = (next + 1) % 4;
    snprintf(out, sizeof(buf[0]), "\"%s\"", w);
    return out;
}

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
    for (const char *c = sh_word(g_cat_path); *c && n < sizeof(shown) - 3; c++) {
        if (*c == '%' && fmt) shown[n++] = '%';
        shown[n++] = *c;
    }
    shown[n] = 0;
    size_t o = 0;
    for (const char *t = text; *t && o < sizeof(buf[0]) - 1;) {
        if (!strncmp(t, "<database>", 10)) {
            for (const char *c = shown; *c && o < sizeof(buf[0]) - 1; c++) out[o++] = *c;
            t += 10;
        } else out[o++] = *t++;
    }
    out[o] = 0;
    return out;
}
#define CATF(text) cat_sub(text, 1)
#define CATT(text) cat_sub(text, 0)

/* need: the drives whose copy of the database, or its list of newest
 * copies, is behind (a failed or cut copy), as status says it (critique
 * 0.24.0, U36, U206). */
typedef struct { bd_catalog *cat; int n; } copy_behind;

static int copy_behind_cb(void *ctx, const bd_media_info *m)
{
    copy_behind *c = ctx;
    bd_media_status ws;
    if (m->lost_ms || bd_media_status_light(c->cat, m->media_id, &ws) != BD_OK) return 0;
    if (!ws.catalog_failed_ms && !ws.list_missing_rev && !ws.catalog_misses && !ws.opens_with_earlier && !ws.opens_with_old_key) return 0;
    /* Nobody is sent back to a drive that gives read errors for that. */
    if (m->read_errors && !g_json && !ws.opens_with_earlier && !ws.opens_with_old_key) return 0;
    c->n++;
    if (g_json) {
        J_OBJ(NULL);
        j_str("drive", m->label);
        j_bool("database_copy_failed", ws.catalog_failed_ms != 0);
        j_int("list_missing_revision", ws.catalog_failed_ms ? 0 : ws.list_missing_rev);
        j_int("copies_not_in_database_copy", ws.catalog_misses);
        j_bool("opens_with_earlier_passphrase", ws.opens_with_earlier);
        j_bool("newest_recovery_key_does_not_open_it", ws.opens_with_old_key);
        J_END();
        return 0;
    }
    if (ws.opens_with_earlier)
        printf(CATF("\"%s\": what is encrypted on it opens only with the earlier passphrase until its next backup: keep "
                    "both passphrases until then, and back up to it\n  brodalf-cli backup <database> \"%s\"\n"),
               m->label, m->label);
    if (ws.opens_with_old_key)
        printf(CATF("\"%s\": the newest recovery key does not open what is encrypted on it until its next backup: keep the "
                    "sheet from before until then, and back up to it\n  brodalf-cli backup <database> \"%s\"\n"),
               m->label, m->label);
    if (ws.catalog_failed_ms && ws.catalog_failed_later) {
        if (!ws.opens_with_earlier && !ws.opens_with_old_key)
            printf(CATF("\"%s\": the latest change to the database could not be copied to it: back up to it again\n"
                        "  brodalf-cli backup <database> \"%s\"\n"),
                   m->label, m->label);
    } else if (ws.catalog_failed_ms) {
        printf(CATF("\"%s\": the database could not be copied to it at its last backup, so no copy there knows what that "
                    "backup copied: back up to it again\n  brodalf-cli backup <database> \"%s\"\n"),
               m->label, m->label);
    } else if (ws.catalog_misses) {
        printf(CATF("\"%s\": its copy of the database does not know %s on it, so with this PC lost that drive alone does not "
                    "give %s back: back up to it again\n  brodalf-cli backup <database> \"%s\"\n"),
               m->label, count_of(ws.catalog_misses, "copy", "copies"), ws.catalog_misses == 1 ? "it" : "them", m->label);
    } else if (ws.list_missing_rev) {
        printf(CATF("\"%s\": its list of where each file's newest copy is misses revision %lld of the database: back up to "
                    "it again\n  brodalf-cli backup <database> \"%s\"\n"),
               m->label, (long long)ws.list_missing_rev, m->label);
    }
    return 0;
}

#ifdef _WIN32
/* A UTF-8 path as Windows takes it; free it. */
static wchar_t *wide_path(const char *path)
{
    return bd_wide_path(path);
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

/* 1 if a folder is at path (UTF-8). */
/* The folder a file to write goes in, when it is not there (set by
 * parent_missing). */
static char g_parent[1100];

static int64_t reserve_try_mb(int64_t free_bytes, int64_t reserve_bytes);

static int is_folder(const char *path);

/* 1 when the folder that path would go in is not there. */
static int parent_missing(const char *path)
{
    snprintf(g_parent, sizeof(g_parent), "%s", path);
    char *slash = strrchr(g_parent, '/');
#ifdef _WIN32
    char *back = strrchr(g_parent, '\\');
    if (back && (!slash || back > slash)) slash = back;
    if (slash && slash == g_parent + 2 && g_parent[1] == ':') { /* C:\file: the drive's top folder */
        slash[1] = '\0';
        return !is_folder(g_parent);
    }
#endif
    if (!slash || slash == g_parent) return 0;
    *slash = '\0';
    return !is_folder(g_parent);
}

static int is_folder(const char *path)
{
#ifdef _WIN32
    wchar_t *w = wide_path(path);
    DWORD a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

/* 1 when the folder at path holds nothing. */
static int folder_empty(const char *path)
{
#ifdef _WIN32
    char *pat = malloc(strlen(path) + 3);
    if (!pat) return 0;
    sprintf(pat, "%s\\*", path);
    wchar_t *w = wide_path(pat);
    free(pat);
    WIN32_FIND_DATAW fd;
    HANDLE h = w ? FindFirstFileW(w, &fd) : INVALID_HANDLE_VALUE;
    free(w);
    if (h == INVALID_HANDLE_VALUE) return 1;
    int empty = 1;
    do {
        if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) empty = 0;
    } while (empty && FindNextFileW(h, &fd));
    FindClose(h);
    return empty;
#else
    DIR *d = opendir(path);
    if (!d) return 1;
    int empty = 1;
    struct dirent *e;
    while (empty && (e = readdir(d)) != NULL)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) empty = 0;
    closedir(d);
    return empty;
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
    bd_own_file_remove(path);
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

/* How wide the progress line may be: the terminal's width less one, 79
 * when it cannot be told. */
static int progress_cols(void)
{
    static int cols;
    if (cols) return cols;
    int c = 80;
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO bi;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &bi)) c = bi.srWindow.Right - bi.srWindow.Left + 1;
#else
    struct winsize ws;
    if (ioctl(fileno(stderr), TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) c = ws.ws_col;
#endif
    if (c < 40) c = 40;
    if (c > 250) c = 250;
    return cols = c - 1;
}

static void clear_progress(void)
{
    if (!g_progress_shown) return;
    fprintf(stderr, "\r%*s\r", progress_cols(), "");
    g_progress_shown = 0;
}

/* Sizes as Explorer shows them: 1 KB is 1024 bytes; "600 bytes", "1.5 MB",
 * "12 GB": one decimal below 10, and none when it is 0 (UX review 0.19.0,
 * 38). 1024-based, as the engine and the window app say sizes, so one figure
 * reads the same in every message (critique 0.21.0, 34). */
static void human_bytes(int64_t n, char *out, size_t cap)
{
    bd_size_text(n, out, cap);
}

static void human_time(int64_t s, char *out, size_t cap)
{
    if (s < 90) snprintf(out, cap, "%lld s", (long long)s);
    else if (s < 90 * 60) snprintf(out, cap, "%lld min", (long long)(s + 30) / 60);
    else snprintf(out, cap, "%lld h %02lld min", (long long)s / 3600, (long long)(s % 3600) / 60);
}

typedef struct { int64_t start_ms, last_ms; const char *phase; bd_eta eta; } progress_state;

/* The drive a backup is copying to, to start its progress line with
 * ("\"Blue WD\"", or "3 drives" when all at once); "" none (critique
 * 0.21.0, 11). */
static char g_progress_drive[300];
/* The drive of a backup to several in turn, to name in the lines about it
 * (U125); "" otherwise. */
static char g_log_drive[256];

/* One code point from s; *len its bytes. */
static unsigned u8_next(const char *s, int *len)
{
    const unsigned char *u = (const unsigned char *)s;
    if (u[0] < 0x80) { *len = 1; return u[0]; }
    if ((u[0] & 0xE0) == 0xC0 && u[1]) { *len = 2; return ((u[0] & 0x1Fu) << 6) | (u[1] & 0x3Fu); }
    if ((u[0] & 0xF0) == 0xE0 && u[1] && u[2]) {
        *len = 3;
        return ((u[0] & 0x0Fu) << 12) | ((u[1] & 0x3Fu) << 6) | (u[2] & 0x3Fu);
    }
    if ((u[0] & 0xF8) == 0xF0 && u[1] && u[2] && u[3]) {
        *len = 4;
        return ((u[0] & 0x07u) << 18) | ((u[1] & 0x3Fu) << 12) | ((u[2] & 0x3Fu) << 6) | (u[3] & 0x3Fu);
    }
    *len = 1;
    return 0xFFFD;
}

/* Columns a code point takes at a terminal: 0 for a combining mark, 2 for
 * the wide letters of East Asian scripts and emoji, 1 for the rest
 * (full pass 0.23.0, U67). */
static int u8_cp_cols(unsigned c)
{
    if ((c >= 0x300 && c <= 0x36F) || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F)) return 0;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) || (c >= 0x3041 && c <= 0x33FF) ||
        (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xA000 && c <= 0xA4CF) ||
        (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) ||
        (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) ||
        (c >= 0x1F680 && c <= 0x1F6FF) || (c >= 0x1F900 && c <= 0x1F9FF) || (c >= 0x1FA70 && c <= 0x1FAFF) ||
        (c >= 0x20000 && c <= 0x3FFFD)) /* transport and newer emoji too (critique 0.25.0, 39) */
        return 2;
    return 1;
}

/* Columns s takes at a terminal, and s cut to at most max of them. */
static size_t u8_letters(const char *s)
{
    size_t n = 0;
    int len;
    while (*s) {
        n += (size_t)u8_cp_cols(u8_next(s, &len));
        s += len;
    }
    return n;
}

static void u8_cut(char *s, size_t max)
{
    size_t n = 0;
    int len;
    char *c = s;
    while (*c) {
        size_t w = (size_t)u8_cp_cols(u8_next(c, &len));
        if (n + w > max) { *c = '\0'; return; }
        n += w;
        c += len;
    }
}

/* One line on stderr, rewritten in place: files and bytes done, the rate,
 * an estimate of the time left, and the file being copied, with how far
 * into it it is when it is big. What does not fit goes in this order: the
 * time left, the rate, then the end of the file's name (U67). */
static void on_progress(void *ctx, const bd_progress *p)
{
    progress_state *s = ctx;
    int64_t t = now_ms();
    if (p->done) { clear_progress(); s->phase = NULL; return; }
    if (!s->phase || strcmp(s->phase, p->phase) != 0) { s->phase = p->phase; s->start_ms = t; s->last_ms = 0; bd_eta_reset(&s->eta); }
    bd_eta_add(&s->eta, t, p->files_done, p->bytes_done);
    if (t - s->last_ms < 250) return;
    s->last_ms = t;
    char line[1024], done_s[32], total_s[32], rate_s[48] = "", left_s[48] = "";
    human_bytes(p->bytes_done, done_s, sizeof(done_s));
    human_bytes(p->bytes_total, total_s, sizeof(total_s));
    double secs = (double)(t - s->start_ms) / 1000.0;
    if (secs >= 2 && p->bytes_done > 0) {
        double rate = (double)p->bytes_done / secs;
        human_bytes((int64_t)rate, rate_s, sizeof(rate_s));
        strcat(rate_s, "/s");
        /* Among many small files the bytes a second say nothing. */
        if (rate < 1024 * 1024 && (double)p->files_done / secs > 5) rate_s[0] = '\0';
        /* Not before a few seconds: the first ones are slower (opening the
         * drive, the database), and gave minutes for a job of seconds. */
        int64_t left = p->bytes_total > p->bytes_done || p->files_total > p->files_done
                           ? bd_eta_left_ms(&s->eta, p->files_total - p->files_done, p->bytes_total - p->bytes_done)
                           : -1;
        if (left >= 0) {
            char hs[24];
            human_time(left / 1000 + 1, hs, sizeof(hs));
            snprintf(left_s, sizeof(left_s), ", about %s left", hs);
        }
    }
    /* Which drive it copies to, first (critique 0.21.0, 11). */
    char phase[400];
    if (!strcmp(p->phase, "backup") && g_progress_drive[0])
        snprintf(phase, sizeof(phase), "backup to %s", g_progress_drive);
    else
        snprintf(phase, sizeof(phase), "%s", p->phase);
    char core[600];
    if (!strcmp(p->phase, "look")) /* before a backup: nothing is read */
        snprintf(core, sizeof(core), "looking for the copies on the drive: %lld of %lld file%s found", (long long)p->files_done, (long long)p->files_total,
                 PL(p->files_total));
    else if (p->files_total > 0)
        snprintf(core, sizeof(core), "%s: %lld of %lld file%s, %s of %s", phase, (long long)p->files_done,
                 (long long)p->files_total, PL(p->files_total), done_s, total_s);
    else
        snprintf(core, sizeof(core), "%s: %lld file%s, %s", phase, (long long)p->files_done, PL(p->files_done), done_s);
    size_t cols = (size_t)progress_cols();
    /* The file, by its name, and for a big one how far into it. */
    const char *name = p->current ? p->current : "";
    for (const char *c = name; *c; c++)
        if (*c == '/' || *c == '\\') name = c + 1;
    char pct[24] = "";
    if (p->file_bytes_total > 64 * 1024 * 1024 && p->file_bytes_done < p->file_bytes_total)
        snprintf(pct, sizeof(pct), " (%d%%)", (int)(p->file_bytes_done * 100 / p->file_bytes_total));
    if (*name) {
        size_t base = u8_letters(core) + 2 + u8_letters(pct);
        if (base + u8_letters(rate_s) + 2 + u8_letters(left_s) + 8 > cols) left_s[0] = '\0';
        if (base + u8_letters(rate_s) + 2 + 8 > cols) rate_s[0] = '\0';
    }
    snprintf(line, sizeof(line), "%s", core);
    if (rate_s[0]) snprintf(line + strlen(line), sizeof(line) - strlen(line), ", %s", rate_s);
    if (left_s[0]) snprintf(line + strlen(line), sizeof(line) - strlen(line), "%s", left_s);
    if (*name) {
        size_t used = u8_letters(line) + u8_letters(pct), room = cols > used + 2 ? cols - used - 2 : 0;
        if (room >= 8) {
            char shown[600];
            snprintf(shown, sizeof(shown), "%s", name);
            if (u8_letters(shown) > room) {
                u8_cut(shown, room - 3);
                strcat(shown, "...");
            }
            snprintf(line + strlen(line), sizeof(line) - strlen(line), ": %s%s", shown, pct);
        }
    }
    u8_cut(line, cols);
    size_t w = u8_letters(line);
    fprintf(stderr, "\r%s%*s", line, (int)(cols > w ? cols - w : 0), "");
    fflush(stderr);
    g_progress_shown = 1;
}

/* Whether a line ends with this. */
static int ends_with(const char *s, const char *end)
{
    size_t n = strlen(s), m = strlen(end);
    return n >= m && !strcmp(s + n - m, end);
}

/* Half an emoji alone in a Windows name (bd_wide) at c: which, else 0. */
static unsigned half_char(const unsigned char *c)
{
    return c[0] == 0xED && c[1] >= 0xA0 && c[1] <= 0xBF && (c[2] & 0xC0) == 0x80 ? 0xD000u | (c[1] & 0x3Fu) << 6 | (c[2] & 0x3Fu) : 0;
}

/* From the first full Windows path in s on, each / inside a path as \, as
 * Windows writes it: the engine joins what is in the database with / to
 * the folder it goes to. Names inside the database keep theirs. */
static void windows_slashes(char *s)
{
#ifdef _WIN32
    char *c = s;
    for (; *c; c++) {
        int start = c == s || !isalnum((unsigned char)c[-1]);
        if (start && isalpha((unsigned char)*c) && c[1] == ':' && (c[2] == '\\' || c[2] == '/')) break;
        if (start && c[0] == '\\' && c[1] == '\\' && isalnum((unsigned char)c[2])) break;
    }
    for (; *c; c++)
        if (*c == '/' && c[1] && c[1] != ' ' && c[-1] != ' ') *c = '\\';
#else
    (void)s;
#endif
}

/* A name as printed in a list: a control character (a newline in a file's
 * name) as \n, \t, \r or \xNN, so each file stays on one line (critique
 * 0.25.0, 46), and half an emoji alone as \uD83D and the like, which no
 * console shows. One of 4 buffers, in turn. */
static const char *shown_name(const char *s)
{
    static char buf[4][4200];
    static int next;
    char *out = buf[next++ & 3];
    size_t o = 0;
    for (const unsigned char *c = (const unsigned char *)s; c && *c && o + 7 < sizeof(buf[0]); c++) {
        unsigned half = half_char(c);
        if (half) {
            o += (size_t)snprintf(out + o, sizeof(buf[0]) - o, "\\u%04X", half);
            c += 2;
            continue;
        }
        if (*c >= 0x20 && *c != 0x7f) { out[o++] = (char)*c; continue; }
        o += (size_t)snprintf(out + o, sizeof(buf[0]) - o, *c == '\n' ? "\\n" : *c == '\t' ? "\\t" : *c == '\r' ? "\\r" : "\\x%02x", *c);
    }
    out[o] = '\0';
    windows_slashes(out);
    return out;
}

static int g_only_looks; /* the database is open only to look at */

static void log_line(void *ctx, const char *msg)
{
    (void)ctx;
    bd_applog("%s", msg);
    /* What the command sums up itself afterwards, with what to do, is not
     * said twice: the roots not found (each is still named as the scan
     * skips it) and the files a restore left alone (listed at the end). */
    /* A drive that went away during a backup: the command says it once at
     * the end, with how far the backup got (UX review 0.19.0, 20). */
    if (msg[0] == '"' && ends_with(msg, "\" stopped answering or was unplugged: nothing more is copied to it")) return;
    /* A drive cloned, or an older copy of itself: note_drive_suspect says
     * it, with what to do. */
    if (ends_with(msg, "so its copies do not count until a check of every copy on it") ||
        ends_with(msg, "Its copies do not count until a check of every copy on it, with the other one unplugged") ||
        ends_with(msg, "its copies do not count until a check of every copy on it") ||
        ends_with(msg, "Its copies do not count until a check of every copy on it"))
        return;
    /* The same for a check or read-back: said once, by check_gone (U78). */
    if (msg[0] == '"' && ends_with(msg, "\" stopped answering or was unplugged: nothing on it was marked missing or damaged")) return;
    /* Said once, by drive-test read, with what to do (full pass 0.23.0,
     * U123). */
    if (!strcmp(msg, "the test data is gone from the drive, so there is nothing to read back: the test is forgotten")) return;
    /* Files changed since the scan: the result says how many (critique
     * 0.22.0, 22). */
    if (!strcmp(msg, "files changed since the scan are read again and backed up as they are now")) return;
    if (ends_with(msg, " backup root(s) could not be found; nothing in them was marked deleted") ||
        ends_with(msg, " left alone because something else was already there") ||
        (!strncmp(msg, "something else is already at ", 29) && ends_with(msg, "; left alone")))
        return;
    /* A command that only looks does not know yet whether it can keep what
     * it found (close_cat): the copy does not count for what it says now. */
    char now[1200];
    static const char *const counts[][2] = {{": it no longer counts", ": it is not counted"}, {": they no longer count", ": they are not counted"}};
    for (int i = 0; i < 2 && g_only_looks; i++) {
        const char *at = strstr(msg, counts[i][0]);
        if (!at) continue;
        snprintf(now, sizeof(now), "%.*s%s%s", (int)(at - msg), msg, counts[i][1], at + strlen(counts[i][0]));
        msg = now;
    }
    /* In a backup to several drives in turn, the drive the line is about
     * is named, as with all at once (full pass 0.23.0, U125). */
    char named[1200];
    static const char nothing_line[] = "nothing fits on the drive: ";
    if (g_log_drive[0] && !strcmp(msg, "the drive has no room for some of the files")) {
        snprintf(named, sizeof(named), "\"%s\" has no room for some of the files", g_log_drive);
        msg = named;
    } else if (g_log_drive[0] && !strncmp(msg, nothing_line, sizeof(nothing_line) - 1)) {
        snprintf(named, sizeof(named), "nothing fits on \"%s\": %s", g_log_drive, msg + sizeof(nothing_line) - 1);
        msg = named;
    }
    clear_progress();
    fprintf(msg_out(), "  %s\n", shown_name(db_words(msg)));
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
static int g_first_pass; /* the first passphrase was set, for what this command is to encrypt */
static int g_read_failed; /* a list of the database could not be read to its end: whatever the command says, exit 1 */

/* The database's disk went away while the command ran (it was pulled out, the
 * share dropped). Whatever else went wrong after that comes from it, so only
 * that is said, whichever way out the command takes; a job then waits for the
 * disk and is run again (run_through). */
static int g_db_went;
static bd_catalog *g_again; /* the job's database, kept with its key to be opened again */
static const char *g_job;   /* the command, when it is one to run again; NULL not */

static int database_away(bd_catalog *cat)
{
    if (!cat || !bd_catalog_lost(cat)) return 0;
    clear_progress();
    g_db_went = 1;
    fail_kind("not_available");
    fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
    bd_applog("%s", bd_catalog_error(cat));
    if (cat == g_cat) set_cat(NULL);
    if (g_job) g_again = cat;
    else bd_catalog_close(cat);
    return 1;
}

static void close_cat(bd_catalog *cat)
{
    if (!cat || cat == g_again || database_away(cat)) return;
    /* Damage met anywhere: a list may be shorter for it, though the look-up
     * that met it found nothing to say. */
    if (!g_read_failed && bd_catalog_damaged(cat)) {
        g_read_failed = 1;
        clear_progress();
        fail_kind("damaged");
        fprintf(stderr, "brodalf: %s. What this command showed or did may not be all of it, and what it says may be wrong\n",
                bd_catalog_error(cat));
        bd_applog("%s", bd_catalog_error(cat));
    }
    const char *unread = bd_catalog_read_failed(cat);
    if (unread && !g_read_failed++) {
        fprintf(stderr, "brodalf: %s. What this command showed or did may not be all of it\n", unread);
        bd_applog("%s", unread);
    }
    if (cat == g_cat) set_cat(NULL);
    /* What the first passphrase was set for was refused: it goes too, as
     * nothing was changed. */
    if (g_first_pass && !bd_catalog_encrypts_any(cat)) bd_catalog_drop_passphrase(cat);
    char why[1200];
    bd_status s = bd_catalog_close_keeping(cat, why, sizeof(why));
    if (s == BD_OK) return;
    if (s == BD_ERR_LOCKED && !strstr(why, "another program")) snprintf(why, sizeof(why), "another BRODALF is using the database");
    if (s == BD_ERR_FORMAT) { /* damage: never exit 0 */
        g_read_failed = 1;
        fail_kind("damaged");
    }
    clear_progress();
    fflush(stdout);
    fprintf(stderr, CATF("brodalf: what this command just found on the drives could not be kept: %s.\n"
                         "The next command may count copies again that this one found bad, until the drive is checked:\n"
                         "  brodalf-cli check <database> <drive>\n"), why);
    bd_applog("what the command found on the drives could not be kept: %s", why);
}

/* Print the error, save a report file and say how to post it. */
/* why: NULL for the catalog's (or the open's) last error. */
static int die_why(bd_catalog *cat, const char *what, const char *why)
{
    clear_progress();
    if (database_away(cat)) return 4;
    if (!why) why = cat ? bd_catalog_error(cat) : bd_open_error();
    /* A disk that is full or read-only, or refused the write: said with
     * its cause, as no fault in BRODALF, so no error report (critique
     * 0.23.0, U37, U38, U207). */
    int disk = cat ? bd_catalog_failed_on_disk(cat) : bd_open_failed_on_disk();
    /* Damage met in the database: no fault in BRODALF either, and a copy on
     * a drive is the way back. */
    if (!disk && cat && bd_catalog_damaged(cat)) {
        fail_kind("damaged");
        g_read_failed = 1; /* said here */
        fprintf(stderr, "brodalf: %s\n"
                        "To start again from the newest copy, recover it to a new database file:\n"
                        "  brodalf-cli recover <drive> <new database file>\n", bd_catalog_error(cat));
        bd_applog("%s: %s", what, bd_catalog_error(cat));
        close_cat(cat);
        return 1;
    }
    if (disk) {
        fail_kind(disk == ENODEV ? "not_available" : "refused");
        fprintf(stderr, "brodalf: %s: %s\n", what, why);
        bd_applog("%s: %s", what, why);
        if (cat) close_cat(cat);
        /* The disk the database is on is not there (bd_disk_gone): as for a
         * drive not plugged in, it can be tried again later. */
        return disk == ENODEV ? 4 : 1;
    }
    fail_kind("failed");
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

/* What was changed is in the database file already (or the change itself
 * failed, and that was said): what fails here is the last step, counting it
 * for the copies on the drives and making sure of the disk. */
static int die_save(bd_catalog *cat)
{
    return die(cat, "cannot finish writing the database");
}

/* A change is made sure of before it is said to be done. */
#define SAVE_FIRST()                                              \
    do {                                                          \
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);  \
    } while (0)

/* A backup that failed. When the database could not be written, its copies
 * are on the drives all the same, and the next backup finds them there and
 * records them. */
static int die_backup(bd_catalog *cat)
{
    if (!bd_catalog_failed_on_disk(cat)) return die(cat, "backup failed");
    return die(cat, "the backup stopped, as the database could not be written. The copies it made are on the drives: once the database "
                    "can be written, back up again, and the backup finds them there and records them without copying them again. Why "
                    "it could not be written");
}

/* A mistake in how the command was typed: say so, no report. */
static int refuse(bd_catalog *cat, const char *msg)
{
    clear_progress();
    if (database_away(cat)) return 4;
    fail_kind("refused");
    fprintf(stderr, "brodalf: %s\n", msg);
    if (cat) close_cat(cat);
    return 1;
}

static int drive_gone(bd_catalog *cat);

/* What failed: a name or path that is not there, a value that is not
 * right, a wrong passphrase are mistakes to say (exit 1, no report); a
 * drive that went away is said, whatever the command (exit 4, no report);
 * the rest is a fault, with a report. */
static int fail(bd_catalog *cat, bd_status s, const char *what)
{
    if (cat && s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
    if (s == BD_ERR_NOT_FOUND || s == BD_ERR_INVALID || s == BD_ERR_EXISTS || s == BD_ERR_PASSPHRASE) {
        const char *why = cat ? bd_catalog_error(cat) : bd_open_error();
        char *msg = malloc(strlen(what) + strlen(why) + 3);
        if (msg) sprintf(msg, "%s: %s", what, why);
        if (s == BD_ERR_PASSPHRASE) fail_kind("wrong_passphrase");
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

/* The words of a space-separated list, as an array (at most cap). */
static size_t split_words(const char *list, char words[][32], const char **out, size_t cap)
{
    size_t n = 0;
    for (const char *p = list; *p && n < cap;) {
        while (*p == ' ') p++;
        size_t len = strcspn(p, " ");
        if (!len) break;
        snprintf(words[n], 32, "%.*s", (int)len, p);
        out[n] = words[n];
        n++;
        p += len;
    }
    return n;
}

/* An option the command does not take, or no option at all, is refused,
 * with the nearest one it does take (UX review 0.19.0, 22): 1 if every
 * option is fine. argv is in order: the command, the database, the rest. */
static int options_known(int argc, char **argv)
{
    /* Said by the name typed: encrypt-database, not its old one. */
    const char *cmd = argv[1], *own = command_options(cmd), *typed = g_cmd ? g_cmd : cmd;
    char all[600];
    snprintf(all, sizeof(all), "%s %s", own, g_every_command);
    for (int i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!is_option_arg(a)) continue;
        /* It answers nothing there, but a script that gives it still runs
         * (critique 0.26.0, 74). */
        if (strcmp(cmd, "sheet") == 0 && strcmp(a, "--yes") == 0) continue;
        if (in_words(all, a)) {
            if (option_takes_value(a)) {
                if (i + 1 >= argc) {
                    fprintf(stderr, "brodalf: %s needs a value after it\n", a);
                    return 0;
                }
                i++;
            }
            continue;
        }
        char words[40][32];
        const char *list[40];
        size_t n = split_words(own, words, list, 40);
        const char *guess = nearest(a, list, n);
        if (!guess) {
            static const char *const every[] = {"--json", "--recovery-key", "--help"};
            guess = nearest(a, every, 3);
        }
        if (option_known_anywhere(a))
            fprintf(stderr, "brodalf: %s does not take %s%s%s%s", typed, a, guess ? " (did you mean " : "", guess ? guess : "",
                    guess ? "?)" : "");
        else
            fprintf(stderr, "brodalf: there is no option %s%s%s%s", a, guess ? " (did you mean " : "", guess ? guess : "",
                    guess ? "?)" : "");
        if (n) {
            fprintf(stderr, "; %s takes ", typed);
            for (size_t k = 0; k < n; k++) fprintf(stderr, "%s%s", k ? (k + 1 == n ? " and " : ", ") : "", list[k]);
            fprintf(stderr, ", and --json and --recovery-key as every command (brodalf-cli help %s says what each does)\n", help_name(cmd));
        } else {
            fprintf(stderr, "; %s takes no options but --json and --recovery-key\n", typed);
        }
        return 0;
    }
    return 1;
}

/* The arguments that are not flags (or a flag's value), from index 3 on. */
static int positional(int argc, char **argv, const char **out, int cap)
{
    int n = 0;
    for (int i = 3; i < argc; i++) {
        if (option_takes_value(argv[i])) { i++; continue; }
        if (is_option_arg(argv[i])) continue;
        if (n < cap) out[n++] = argv[i];
    }
    return n;
}

/* The most arguments a command takes after the database (not counting
 * options and their values); -1 for a list of any length. A root and a
 * path count as two, also when given as one (ROOT/PATH). */
static int positional_max(const char *cmd)
{
    static const struct { const char *cmd; int max; } most[] = {
        {"new", -1}, {"add", -1}, {"backup", -1}, {"search", -1}, {"recover", -1},
        {"roots", 0}, {"sources", 0}, {"scan", 0}, {"catch-up", 0}, {"deleted", 0}, {"skip", 0}, {"drives", 0}, {"sets", 0},
        {"at-risk", 0}, {"need", 0}, {"stars", 0}, {"places", 0}, {"encrypted-folders", 0}, {"tree", 0},
        {"restore-plan", 0}, {"recovery-key", 0}, {"passphrase", 0},
        {"root-stop", 1}, {"root-resume", 1}, {"status", 1}, {"drive-found", 1}, {"leftovers", 1}, {"take-in", 1}, {"preview", 1},
        {"changed", 1}, {"pending", 1}, {"check", 1}, {"verify", 1}, {"largest", 1}, {"old-versions", 1},
        {"restore", 1}, {"export", 1}, {"sheet", 1}, {"encrypt-catalog", 1}, {"encrypt-database", 1},
        {"root-move", 2}, {"wait", 2}, {"deleted-ack", 2}, {"deleted-forget", 2}, {"drive", 2}, {"drive-location", 2},
        {"drive-rename", 2}, {"drive-lost", 2}, {"drive-test", 2}, {"compress", 2}, {"target", 2}, {"star", 2},
        {"unstar", 2}, {"encrypt-folder", 2}, {"plain-folder", 2}, {"place", 2}, {"place-limit", 2}, {"versions", 2},
        {"option", 2},
        {"restore-version", 4}};
    for (size_t i = 0; i < sizeof(most) / sizeof(most[0]); i++)
        if (strcmp(cmd, most[i].cmd) == 0) return most[i].max;
    return -1;
}

/* More arguments than the command takes: words that were never used, as
 * a name with spaces given without quotes, or a file to restore given
 * without --path. Refused, so nothing bigger or other than meant is done
 * (critique 0.22.0, 8). 1 when refused (said, with what the command takes). */
static int extra_words(const char *cmd, const char **pos, int npos)
{
    int most = positional_max(cmd);
    if (most < 0 || npos <= most) return 0;
    char words[600] = "";
    for (int i = most; i < npos; i++) {
        size_t len = strlen(words);
        if (len + 8 >= sizeof(words)) break;
        snprintf(words + len, sizeof(words) - len, "%s%s", i > most ? " " : "", pos[i]);
    }
    char why[900];
    snprintf(why, sizeof(why), "unexpected extra words: %s; nothing was done. Put names with spaces in quotes%s", words,
             strcmp(cmd, "restore") == 0 ? "; to restore one file or folder, give it with --path" : "");
    usage_because(why);
    fail_kind("usage");
    return 1;
}

#ifdef _WIN32
/* A quote mark in a path, which no path on Windows can hold: a backslash
 * before a closing quote mark was read as part of the name (winargs.h has
 * the cases that are clear). Said, not looked for on the disk. */
static int quote_in_path(int argc, char **argv)
{
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i], *q = strchr(a, '"');
        int path = i == 2 || (((a[0] >= 'A' && a[0] <= 'Z') || (a[0] >= 'a' && a[0] <= 'z')) && a[1] == ':') ||
                   (a[0] == '\\' && a[1] == '\\');
        if (!q || !path) continue;
        int len = (int)(q - a);
        fprintf(stderr, "brodalf: a path cannot have a quote mark in it: %s\n"
                        "Windows reads \\\" as a quote mark, not as the end of the quoted path. Write \"%.*s\\\\\" or %.*s; nothing was done\n",
                a, len, a, len, a);
        fail_kind("usage");
        return 1;
    }
    return 0;
}
#endif

/* A whole number, all of s ("12", "-3"): 1 and *out, or 0 for anything
 * else ("1GB", "abc", "1.5", "") so a mistake is never saved as some other
 * number (UX review D). */
/* A RAM disk (Linux tmpfs or ramfs): what is on it is gone when the
 * computer restarts (critique 0.22.0, 29). Elsewhere never. */
static int on_ram_disk(const char *folder)
{
#ifdef __linux__
    struct statfs sf;
    if (statfs(folder, &sf) != 0) return 0;
    return (unsigned long)sf.f_type == 0x01021994UL || (unsigned long)sf.f_type == 0x858458f6UL;
#else
    (void)folder;
    return 0;
#endif
}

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

static const char *g_before_text; /* --before, as typed */

/* A day, or a day and a time, in this PC's time zone: 2026-12-01,
 * "2026-12-01 14:30" or "2026-12-01 14:30:15" (a T in place of the space
 * works too). 0 if it is not one. */
static int parse_local_time(const char *text, int64_t *ms)
{
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, used = 0;
    /* Digits and separators alone: "%2d" takes a sign and spaces too. */
    for (const char *p = text; *p; p++) {
        size_t at = (size_t)(p - text);
        if (*p >= '0' && *p <= '9') continue;
        if (at && p[-1] >= '0' && p[-1] <= '9' && p[1] >= '0' && p[1] <= '9' && strchr("-:T ", *p) && (*p != '-' || at < 9)) continue;
        return 0;
    }
    if (sscanf(text, "%4d-%2d-%2d%n", &y, &mo, &d, &used) != 3) return 0;
    const char *rest = text + used;
    int sec = 0;
    if (*rest == ' ' || *rest == 'T') {
        int more = 0;
        if (sscanf(rest + 1, "%2d:%2d%n", &h, &mi, &more) != 2) return 0;
        rest += 1 + more;
        if (*rest == ':') {
            if (sscanf(rest + 1, "%2d%n", &sec, &more) != 1) return 0;
            rest += 1 + more;
        }
    }
    if (*rest || y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 59) return 0;
    /* mktime would roll a day that does not exist over: 31 February to
     * 3 March (critique 0.26.0, 66). */
    static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (d > days[mo - 1] + (mo == 2 && leap)) return 0;
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = sec;
    tm.tm_isdst = -1;
    time_t t = mktime(&tm);
    if (t == (time_t)-1) return 0;
    *ms = (int64_t)t * 1000;
    return 1;
}

static void format_day(int64_t ms, char *out, size_t cap);

/* A time as --before reads it. */
static void before_words(int64_t ms, char *out, size_t cap)
{
    time_t t = (time_t)(ms / 1000);
    struct tm *tm = localtime(&t);
    if (!tm || !strftime(out, cap, "%Y-%m-%d %H:%M:%S", tm)) snprintf(out, cap, "?");
}

/* Files of a change (bd_list_change_files) by name, in one line: the first few of what a
 * command offers; of what a restore did or left out, as many as a screen holds, and all
 * of them in the log. */
enum { CHANGE_NAMED = 5, CHANGE_NAMED_ALL = 50, FEW_NAMED = 10 }; /* FEW_NAMED: of a change of fewer files some are named with it */
typedef struct { FILE *to; int n, most, held; } change_names;
static int change_name_cb(void *ctx, const bd_changed_info *c)
{
    change_names *k = ctx;
    const char *what = c->turned ? " (looks encrypted)" : !k->held ? "" : c->held > 0 ? " (an older version is there)" : c->held ? " (on a drive marked lost)" : "";
    if (k->most == CHANGE_NAMED_ALL) bd_applog("  %s/%s%s", c->source_name, c->rel_path, what);
    if (k->n++ < k->most) fprintf(k->to, "%s%s/%s%s", k->n > 1 ? ", " : "", c->source_name, shown_name(c->rel_path), what);
    return k->n >= k->most && k->most != CHANGE_NAMED_ALL;
}

/* ": a, b and 3 more"; all: as many as a screen holds, and where the others are named. How many. */
static int64_t say_change_names(FILE *to, bd_catalog *cat, int64_t since_ms, int64_t source_id, const char *rel, bd_change_file kind, int all)
{
    change_names k = {to, 0, all ? CHANGE_NAMED_ALL : CHANGE_NAMED, kind == BD_CHANGE_NEVER};
    int64_t n = 0;
    if (all) bd_applog(kind == BD_CHANGE_OWN ? "changed since, not by the change of many files:" : kind == BD_CHANGE_GONE ? "gone from their folders since the change of many files began:"
                       : kind == BD_CHANGE_NEVER ? "no drive has them as they were before the change of many files:" : kind == BD_CHANGE_TURNED ? "they look encrypted since:"
                       : kind == BD_CHANGE_KEPT ? "in their newest version, though it cannot be told whether the change of many files left them so:" : "files of the change of many files:");
    fputs(": ", to);
    bd_list_change_files(cat, since_ms, source_id, rel, kind, change_name_cb, &k, &n);
    if (n > k.most && all) fprintf(to, " and %lld more (the log names all %lld: %s)", (long long)(n - k.most), (long long)n, bd_applog_path());
    else if (n > k.most) fprintf(to, " and %lld more", (long long)(n - k.most));
    fputc('\n', to);
    return n;
}

/* Files that were there when the change began, and went since: nothing shows who deleted them. How to have them.
 * said: the restore has named each (restore_net). */
static void say_gone_since(FILE *to, bd_catalog *cat, int64_t since_ms, int64_t source_id, const char *rel, int64_t n, int said)
{
    if (!n) return;
    fprintf(to, "%s gone from %s since that change began, and nothing shows that it took %s: deleted by you, or by what\n"
                "made that change. So %s not in it", count_of(n, "file is", "files are"), n == 1 ? "its folder" : "their folders", n == 1 ? "it" : "them", n == 1 ? "it is" : "they are");
    if (said) fprintf(to, " (each is named above, or in the log)\n");
    else say_change_names(to, cat, since_ms, source_id, rel, BD_CHANGE_GONE, 0);
    fprintf(to, "your drives hold %s: this restores every deleted file\n  brodalf-cli restore %s <folder to restore to> --deleted\n", n == 1 ? "it" : "them", CATT("<database>"));
}

/* What the drives hold of the files of a change as they were before it: by the copies there are, and of what they do not
 * hold each by name. Ends a line, but where they hold all. */
static void say_held(FILE *to, bd_catalog *cat, const bd_mass_past *p, int all)
{
    const int64_t of = p->files_held + p->files_held_older + p->files_lost + p->files_never, not = of - p->files_held;
    if (!not) {
        fprintf(to, "Your\ndrives still hold %s as before. ", of == 1 ? "it" : "them");
        return;
    }
    if (!p->files_held) fprintf(to, "No drive\nhas %s as before", of == 1 ? "it" : "any of them");
    else fprintf(to, "Your\ndrives hold %lld of them as before", (long long)p->files_held);
    if (p->files_never) fprintf(to, "%s %lld %s", p->files_held ? ";" : ":", (long long)p->files_never, p->files_never == 1 ? "was never backed up as it was" : "were never backed up as they were");
    if (p->files_held_older) fprintf(to, "; of %lld an older version is there", (long long)p->files_held_older);
    if (p->files_lost) fprintf(to, "; %lld %s only on a drive marked lost", (long long)p->files_lost, p->files_lost == 1 ? "is" : "are");
    say_change_names(to, cat, p->before_ms, 0, NULL, BD_CHANGE_NEVER, all);
    if (p->files_never)
        fprintf(to, "Look for %s now, while this PC has not written over what may be left of %s: a shadow copy, a program that\n"
                    "brings back deleted files, the camera or the phone %s came from.\n", p->files_never == 1 ? "it" : "them", p->files_never == 1 ? "it" : "them", p->files_never == 1 ? "it" : "they");
}

/* Of files listed as gone from their folders, those that went as files came that look encrypted: the
 * person need not have deleted them. */
static void say_went_with_change(FILE *to, bd_catalog *cat, int64_t source_id)
{
    int64_t n = 0;
    if (bd_gone_with_change(cat, source_id, NULL, 0, &n) != BD_OK || !n) return;
    fprintf(to, "%s gone from %s as new files came there that look encrypted, so it need not have been you who deleted\n"
                "%s. If it was not, this brings %s back, and leaves the encrypted ones out:\n  brodalf-cli restore %s <folder to restore to> --before-change\n",
            count_of(n, "file is", "files are"), n == 1 ? "its folder" : "their folders", n == 1 ? "it" : "them", n == 1 ? "it" : "them", CATT("<database>"));
}

/* When the person said that a change was theirs. */
static void answered_day(const bd_mass_past *p, char *out, size_t cap)
{
    char day[48];
    if (p->answered_ms) format_day(p->answered_ms, day, sizeof(day));
    snprintf(out, cap, p->answered_ms ? "on %s" : "%s", p->answered_ms ? day : "before");
}

static int g_way_back; /* a way back was offered (say_way_back) */
static int g_past_doubt; /* of a change that nobody said was theirs, or that encrypted (say_mass_past) */
/* The command that brings the files that a change of many hit back as they were
 * before it, and all else as it was last; and what it does with the files that
 * the change did not hit, or of which that cannot be told (all: each by name). */
static void say_way_back(FILE *to, bd_catalog *cat, int64_t source_id, const char *rel, const bd_mass_past *p, int all)
{
    char when[32];
    const int newest = bd_change_since(cat) == p->before_ms;
    int64_t taken = 0;
    before_words(p->before_ms, when, sizeof(when));
    if (newest) fprintf(to, "  brodalf-cli restore %s <folder to restore to> --before-change\n", CATT("<database>"));
    else fprintf(to, "  brodalf-cli restore %s <folder to restore to> --before-change --before \"%s\"\n", CATT("<database>"), when);
    g_way_back = 1;
    if (p->files_back_others)
        fprintf(to, "what was encrypted with it or later is undone with it: %s in all come as before\n", count_of(p->files_back, "file", "files"));
    bd_list_change_files(cat, p->before_ms, source_id, rel, BD_CHANGE_TAKEN, NULL, NULL, &taken);
    if (taken) {
        fprintf(to, "whether that change hit %s cannot be told: found with it, %s can still be read, or %s like a vault or a film. So\n"
                    "%s before it too; the restore names %s, and says how to get the newer %s", count_of(taken, "file", "files"), taken == 1 ? "it" : "they",
                taken == 1 ? "is" : "are", taken == 1 ? "it comes as" : "they come as", taken == 1 ? "it" : "each", taken == 1 ? "version" : "versions");
        say_change_names(to, cat, p->before_ms, source_id, rel, BD_CHANGE_TAKEN, all);
    }
    if (p->files_kept) {
        fprintf(to, "nor can it be told of %s that %s found around it, too few there to be of it for certain: %s in the newest version", count_of(p->files_kept, "file", "files"),
                p->files_kept == 1 ? "was" : "were", p->files_kept == 1 ? "it comes" : "they come");
        say_change_names(to, cat, p->before_ms, source_id, rel, BD_CHANGE_KEPT, all);
    }
    if (p->files_unsure > taken + p->files_kept)
        fprintf(to, p->files_unsure - taken - p->files_kept == 1 ? "%s with it and is left out, though it may be yours: the restore names it\n"
                                                                 : "%s with it and are left out, though they may be yours: the restore names each\n",
                count_of(p->files_unsure - taken - p->files_kept, "file came", "files came"));
    say_gone_since(to, cat, p->before_ms, source_id, rel, p->files_gone, 0);
    if (p->files_later) {
        fprintf(to, p->files_later == 1 ? "%s changed since then too, but found by another scan, and is as a program leaves it: your own work, in its newest version"
                                        : "%s changed since then too, but found by other scans, and are as a program leaves them: your own work, in the newest version",
                count_of(p->files_later, "file was", "files were"));
        say_change_names(to, cat, p->before_ms, source_id, rel, BD_CHANGE_OWN, all);
    }
    if (!p->few) fprintf(to, "or every file as it was at that time, with nothing newer:\n  brodalf-cli restore %s <folder to restore to> --before \"%s\"\n", CATT("<database>"), when);
    if (!p->earlier_ms) return;
    fprintf(to, "That is from before an earlier scan too, %swhich found %s changed or gone:\nransomware can begin that way.%s\n", p->by_scans ? "in the week before, " : "",
            count_of(p->files_earlier, "file", "files"), p->by_scans ? " If that was you, this leaves out only the later change:" : "");
    if (!p->by_scans) return;
    before_words(p->changed_ms, when, sizeof(when));
    fprintf(to, "  brodalf-cli restore %s <folder to restore to> --before \"%s\"\n", CATT("<database>"), when);
}

/* Of a change that the person said was theirs: which of its files look encrypted, too few to say another thing of it. */
static void say_yours_turned(bd_catalog *cat, const bd_mass_past *p)
{
    if (!p->files_turned) return;
    printf("%lld of its files %s encrypted since, the others do not", (long long)p->files_turned, p->files_turned == 1 ? "looks" : "look");
    say_change_names(stdout, cat, p->before_ms, 0, NULL, BD_CHANGE_TURNED, 0);
}

/* The changes of many files that were backed up: when, and the way back. since: after
 * a restore that undid that change (0: none), those that it left as they were, the one that
 * waits for the person's word too; else -1. How many there are;
 * *unasked, when given: 1 where nobody was ever asked about one of them, or has answered. */
#define MASS_PAST_SHOWN 3
static const bd_restore_opts *g_rs_opts; /* of the restore that is being said */
static int say_mass_past_but(bd_catalog *cat, int64_t source_id, const char *rel, int64_t since, int *unasked)
{
    bd_mass_past p[4 * MASS_PAST_SHOWN + 1];
    int n = 0, said = 0, waits = 0;
    int64_t files = 0;
    if (since >= 0 && bd_mass_past_waits(cat, source_id, rel, p, &waits) != BD_OK) return 0;
    if (bd_list_mass_past(cat, source_id, rel, p + waits, since >= 0 ? 4 * MASS_PAST_SHOWN : MASS_PAST_SHOWN, &n) != BD_OK) return 0;
    n += waits;
    /* Those that the person said were theirs last: the way back that is offered first is that of the others. */
    for (int i = 0, at = 0; i < n; i++) {
        const bd_mass_past x = p[i];
        if (x.yours) continue;
        memmove(p + at + 1, p + at, (size_t)(i - at) * sizeof(*p));
        p[at++] = x;
    }
    for (int i = 0; i < n; i++) {
        /* Files deleted, or edited: nothing in it is encrypted. Said only where nothing at all was
         * undone, as the person had said that the change was theirs. */
        const int theirs = !since && p[i].yours;
        if (since > 0 && p[i].yours && !g_json && g_rs_opts && g_rs_opts->before_change && bd_change_undoes(cat, since, p[i].before_ms) == 0) {
            char day[48], said_on[64];
            format_day(p[i].changed_ms, day, sizeof(day));
            answered_day(&p[i], said_on, sizeof(said_on));
            printf("%s changed or gone at once by the scan of %s too, and %s as that left %s: you said\n%s that this change was yours",
                   count_of(p[i].files, "file was", "files were"), day, p[i].files == 1 ? "is" : "are", p[i].files == 1 ? "it" : "them", said_on);
            if (!p[i].files_turned) printf(", and nothing in it looks encrypted");
            say_change_names(stdout, cat, p[i].before_ms, source_id, rel, BD_CHANGE_ITS, 1);
            say_yours_turned(cat, &p[i]);
            before_words(p[i].before_ms, day, sizeof(day));
            printf("should it not have been yours, this undoes it as well:\n  brodalf-cli restore %s <folder to restore to> --before-change --before \"%s\"\n", CATT("<database>"), day);
        }
        if (since >= 0 && !theirs && (p[i].by_scans || bd_change_undoes(cat, since, p[i].before_ms) != 0)) continue;
        if (unasked) *unasked |= p[i].unasked || i < waits || theirs;
        files += p[i].files_its ? p[i].files_its : p[i].files_back;
        said++;
        g_past_doubt |= !p[i].yours || p[i].files_turned;
        if (g_json) continue;
        if (since >= 0 && said == 1) printf("NOTE: a change is not undone in this:\n");
        char day[48];
        const char *it = p[i].files == 1 ? "it" : "them";
        format_day(p[i].unasked ? p[i].before_ms : p[i].changed_ms, day, sizeof(day));
        if (p[i].unasked)
            printf("%s rewritten or replaced from the scan of %s on, without a word, as each time it was too few to\n"
                   "warn about. They look encrypted since, as ransomware leaves files. ",
                   count_of(p[i].files, "file was", "files were"), day);
        else printf("%s changed or gone by the scan of %s, more than usual. ", count_of(p[i].files, "file was", "files were"), day);
        if (!p[i].unasked && !p[i].yours && !p[i].by_scans && p[i].files_readable < p[i].files) {
            const int64_t noise = p[i].files - p[i].files_readable;
            if (!p[i].files_readable) printf(noise == 1 ? "It looks encrypted since. " : "All of them look encrypted since. ");
            else printf("%lld of them %s encrypted since, the others can still be read or nothing is told of them. ", (long long)noise, noise == 1 ? "looks" : "look");
        }
        if (since < 0 && !p[i].unasked && !p[i].yours && !p[i].by_scans && p[i].files < FEW_NAMED) {
            printf("%s", p[i].files == 1 ? "It is" : "They are");
            say_change_names(stdout, cat, p[i].before_ms, source_id, rel, BD_CHANGE_ITS, 0);
        }
        say_held(stdout, cat, &p[i], since >= 0);
        if (since >= 0) {
            printf("They are");
            say_change_names(stdout, cat, p[i].before_ms, source_id, rel, BD_CHANGE_ITS, 1);
            int64_t came = 0;
            bd_list_change_files(cat, p[i].before_ms, source_id, rel, BD_CHANGE_CAME, NULL, NULL, &came);
            if (came) {
                printf("%s with it, and %s in this too", count_of(came, "new file came", "new files came"), came == 1 ? "is" : "are");
                say_change_names(stdout, cat, p[i].before_ms, source_id, rel, BD_CHANGE_CAME, 1);
            }
        }
        char said_on[64];
        answered_day(&p[i], said_on, sizeof(said_on));
        if (p[i].yours) {
            printf("You said %s that this change was yours%s: so it is\n"
                   "undone only when you ask for its date. ", said_on, p[i].files_turned ? "" : ", and nothing in it looks encrypted");
            say_yours_turned(cat, &p[i]);
            if (p[i].files_back) printf("This does that, and brings every other file as it was last:\n");
        } else {
            if (p[i].answered_ms) printf("You said %s that this change was yours. ", said_on);
            if (p[i].unasked && since < 0) printf("If you encrypted %s yourself, all is well, and this says so no more:\n  brodalf-cli catch-up %s --accept-changes\n", it, CATT("<database>"));
            if (p[i].files_back)
                printf("If you did not make that change, this brings %s as they\n"
                       "were before it, and every other file as it was last; nothing is overwritten:\n",
                       p[i].files_held < p[i].files + p[i].files_earlier && !p[i].by_scans ? "back those that are there" : "those files back");
        }
        if (p[i].files_back) say_way_back(stdout, cat, source_id, rel, &p[i], since >= 0);
    }
    if (g_json && since >= 0 && said) j_int("files_of_a_change_of_many_not_undone", files);
    return said;
}

static int say_mass_past(bd_catalog *cat, int64_t source_id, const char *rel) { return say_mass_past_but(cat, source_id, rel, -1, NULL); }

/* Files that look encrypted, too few for a change that anybody was told of, are in
 * what was restored, or will be (plan): how many, and how to get them as they were. since:
 * after a restore that undid that change (0: none), those that it left as they were;
 * else -1. How many files. */
static int64_t say_few(bd_catalog *cat, int64_t source_id, const char *rel, int plan, int64_t since)
{
    bd_mass_past p[4 * MASS_PAST_SHOWN];
    int n = 0;
    const int after = since >= 0;
    int64_t all = 0, first = 0;
    char day[48];
    if (bd_few_turned(cat, source_id, rel, p, 4 * MASS_PAST_SHOWN, &n) != BD_OK || !n) return 0;
    for (int i = 0; i < n; i++) {
        /* Those of which the drives have nothing from before are no less encrypted: they count, and are said apart (say_held). */
        const int64_t its = p[i].files_its > p[i].files ? p[i].files_its : p[i].files;
        if (after && bd_change_undoes(cat, since, p[i].before_ms) != 0) continue;
        all += its;
        if (!first || p[i].before_ms < first) first = p[i].before_ms;
        if (g_json) continue;
        format_day(p[i].before_ms, day, sizeof(day));
        printf("NOTE: %s%s encrypted since a scan of %s, and an earlier version of %s\ndoes not", after ? "a change is not undone in this: " : "", count_of(its, "file looks", "files look"), day,
               its == 1 ? "it" : "each");
        say_change_names(stdout, cat, p[i].before_ms, source_id, rel, BD_CHANGE_ITS, after);
        /* That is said of all such changes at once: only where there is no other. */
        if (n == 1 && !after) printf("If you encrypted %s yourself, all is well, and this says so no more:  brodalf-cli catch-up %s --accept-changes\n", its == 1 ? "it" : "them", CATT("<database>"));
        else printf("If you encrypted %s yourself, all is well.\n", its == 1 ? "it" : "them");
        printf("If not, it can be ransomware. ");
        say_held(stdout, cat, &p[i], after);
        if (!p[i].files_back) continue;
        printf("This brings %s back as before, and every other file as it was last:\n", p[i].files_held < p[i].files + p[i].files_earlier ? "those" : its == 1 ? "it" : "them");
        say_way_back(stdout, cat, source_id, rel, &p[i], after);
    }
    if (!g_json && n > 1 && !after) printf("If you made each of these changes yourself, this says so no more:  brodalf-cli catch-up %s --accept-changes\n", CATT("<database>"));
    if (g_json && all) {
        j_int(after ? "files_look_encrypted_of_another_change" : "files_look_encrypted", all);
        j_int("look_encrypted_since_ms", first);
    }
    return all;
}

/* n files came as they were before the change of since_ms, though it cannot be told whether that
 * hit them (n 0: not known how many): how to have the newer version of those of which a drive has it. */
static void say_newer_ones(bd_catalog *cat, int64_t source_id, const char *rel, int64_t since_ms, int64_t n)
{
    bd_restore_opts newer;
    bd_restore_counts c;
    char when[32];
    memset(&newer, 0, sizeof(newer));
    memset(&c, 0, sizeof(c));
    newer.before_change = newer.not_sure = 1;
    newer.before_ms = since_ms;
    if (since_ms <= 0 || bd_restore_plan_counts(cat, source_id, rel, NULL, &newer, NULL, NULL, &c) != BD_OK) c.files = 0;
    if (c.files) {
        before_words(since_ms, when, sizeof(when));
        if (!n) printf("Of %s it cannot be told whether that change hit %s. ", count_of(c.files, "file", "files"), c.files == 1 ? "it" : "them");
        printf(n && c.files < n ? "This brings the newer version of %lld of them, into another folder:\n" : c.files == 1 ? "This brings its newer version, into another folder:\n"
                                                                                               : "This brings the newer version of each, into another folder:\n", (long long)c.files);
        printf("  brodalf-cli restore %s <another folder> --before-change --before \"%s\" --not-sure\n", CATT("<database>"), when);
    }
    if (c.files < n) {
        char which[64];
        if (c.files) snprintf(which, sizeof(which), n - c.files == 1 ? "the other one" : "the other %lld", (long long)(n - c.files));
        else snprintf(which, sizeof(which), n == 1 ? "it" : "them");
        printf("The newer version of %s does not come with that: versions shows whether a drive has it, or only this PC\n", which);
    }
}

/* Of a restore to a date from before a change of many files: what the person
 * changed since, and that change did not, is in it as it was then too. */
static void say_own_as_then(bd_catalog *cat, int64_t source_id, const char *rel, int64_t before_ms)
{
    int64_t own = 0, unsure = 0, kept = 0;
    char when[32];
    before_words(before_ms, when, sizeof(when));
    bd_list_change_files(cat, before_ms, source_id, rel, BD_CHANGE_UNSURE, NULL, NULL, &unsure);
    bd_list_change_files(cat, before_ms, source_id, rel, BD_CHANGE_KEPT, NULL, NULL, &kept);
    if (unsure && !g_json) {
        printf("%s changed with or around a change of many files, and it cannot be told whether that hit %s: look at %s", count_of(unsure, "file was", "files were"), unsure == 1 ? "it" : "them",
               unsure == 1 ? "it" : "them");
        say_change_names(stdout, cat, before_ms, source_id, rel, BD_CHANGE_UNSURE, 1);
    }
    if (bd_list_change_files(cat, before_ms, source_id, rel, BD_CHANGE_OWN, NULL, NULL, &own) != BD_OK) own = 0;
    if (g_json) {
        if (own) j_int("files_of_yours_newer", own);
        return;
    }
    if (own) {
        printf("%s changed since then, but not by the change of many files: your own work, and older in this. Your\ndrives hold the newer %s",
               count_of(own, "file was", "files were"), own == 1 ? "version" : "versions");
        say_change_names(stdout, cat, before_ms, source_id, rel, BD_CHANGE_OWN, 1);
    }
    if (own + kept)
        printf("to have %s newest, and only what that change hit as it was before:\n  brodalf-cli restore %s <folder to restore to> --before-change --before \"%s\"\n", own + kept == 1 ? "it" : "them",
               CATT("<database>"), when);
    say_newer_ones(cat, source_id, rel, before_ms, 0);
}

/* Whether one of them was never asked about. */
static int mass_past_unasked(bd_catalog *cat, int64_t source_id, const char *rel)
{
    bd_mass_past p[MASS_PAST_SHOWN];
    int n = 0, any = 0;
    if (bd_list_mass_past(cat, source_id, rel, p, MASS_PAST_SHOWN, &n) != BD_OK) return 0;
    for (int i = 0; i < n; i++) any |= p[i].unasked;
    return any;
}

/* One that came with a copy of the database, or that nobody was asked about, and lately: each look at how the
 * backup stands says it, as nobody on this PC may know of it. */
static void say_change_brought(bd_catalog *cat)
{
    bd_mass_past all[MASS_PAST_SHOWN], p;
    bd_behind b;
    int n = 0, at = 0;
    char day[48];
    if ((bd_behind_get(cat, 0, &b) == BD_OK && b.change_ms) || bd_list_mass_past(cat, 0, NULL, all, MASS_PAST_SHOWN, &n) != BD_OK) return;
    while (at < n && (!(all[at].brought || all[at].unasked) || all[at].yours || bd_is_old(all[at].changed_ms, 90 * 86400000LL))) at++;
    if (at >= n) return;
    p = all[at];
    format_day(p.unasked ? p.before_ms : p.changed_ms, day, sizeof(day));
    char what[80];
    if (!p.files_back) snprintf(what, sizeof(what), "says more, as no drive has %s as before", p.files == 1 ? "it" : "them");
    else if (p.files_held < p.files + p.files_earlier && !p.by_scans) snprintf(what, sizeof(what), "says which of them your drives have as before, and how to get those");
    else snprintf(what, sizeof(what), "says how to get %s back as before", p.files == 1 ? "it" : "them");
    printf(p.unasked ? "%s rewritten or replaced from the scan of %s on, and look encrypted since: if that was not you, this\n"
                       "%s:  brodalf-cli changed %s\n"
                       "if you encrypted them yourself, this says so no more:  brodalf-cli catch-up %s --accept-changes\n"
                     : "%s changed or gone at once by the scan of %s: if that was not you, this\n"
           "%s:  brodalf-cli changed %s\n"
           "if you made the change yourself, this says so no more:  brodalf-cli catch-up %s --accept-changes\n",
           count_of(p.files, "file was", "files were"), day, what, CATT("<database>"), CATT("<database>"));
}

/* A change that came with a copy of the database, and that the person had said was theirs, with nothing in
 * it that looks encrypted: it is brought like any other work, and that is said, with its date. 1 when there
 * is one of root source_id (0: any). */
static int say_yours_comes(bd_catalog *cat, int64_t source_id, FILE *out)
{
    bd_mass_past p[MASS_PAST_SHOWN];
    int n = 0, any = 0;
    char day[48], when[32], said_on[64];
    if (bd_list_mass_past(cat, source_id, NULL, p, MASS_PAST_SHOWN, &n) != BD_OK) return 0;
    for (int i = 0; i < n; i++) {
        if (!p[i].yours || !p[i].brought) continue;
        any = 1;
        if (g_json) continue;
        format_day(p[i].changed_ms, day, sizeof(day));
        before_words(p[i].before_ms, when, sizeof(when));
        answered_day(&p[i], said_on, sizeof(said_on));
        fprintf(out, "%s changed or gone at once by the scan of %s, elsewhere or before the database was recovered. You said\n"
                     "%s that this change was yours, and %s in it looks encrypted: so catch-up brings the files as it left\n"
                     "them. Should it not have been yours, this restores them as they were before it, and all else as it was last:\n"
                     "  brodalf-cli restore %s <folder to restore to> --before-change --before \"%s\"\n",
                count_of(p[i].files, "file was", "files were"), day, said_on, p[i].files_turned ? "little" : "nothing", CATT("<database>"), when);
    }
    return any;
}

/* restore and restore-plan: --changed and --before (U27, U28). 0, or a
 * refusal already said. */
static int restore_choices(bd_catalog *cat, int argc, char **argv, bd_restore_opts *ro)
{
    ro->changed_only = has_flag(argc, argv, "--changed");
    ro->before_change = has_flag(argc, argv, "--before-change");
    ro->not_sure = has_flag(argc, argv, "--not-sure");
    ro->without_left_out = has_flag(argc, argv, "--without-left-out");
    const char *before = opt(argc, argv, "--before");
    if ((ro->changed_only != 0) + (before != NULL || ro->before_change) + (ro->deleted_only != 0) > 1) {
        refuse(cat, "give one of --changed, --before-change, --before and --deleted; nothing was restored");
        return 1;
    }
    if (ro->not_sure && !ro->before_change) {
        refuse(cat, "--not-sure goes with --before-change; nothing was restored");
        return 1;
    }
    g_before_text = before;
    if (before && !parse_local_time(before, &ro->before_ms)) {
        char m[600];
        snprintf(m, sizeof(m), "\"%s\" is not a time: give a day, or a day and a time, like 2026-12-01 or \"2026-12-01 14:30\"",
                 before);
        refuse(cat, m);
        return 1;
    }
    return 0;
}

/* Read a line from the terminal without echo. */
/* Ctrl+C (or the terminal closed, or a stop asked) while a question waits
 * for an answer ends the command at once: nothing more is done, nothing
 * is saved, and the catalog is let go (UX review 11). */
static void prompt_cancelled(void)
{
    fputc('\n', stderr);
    fprintf(stderr, "brodalf: cancelled\n");
    fflush(stderr);
    fail_kind("cancelled");
    json_finish(130);
    bd_catalog *c = g_cat;
    if (c) {
        set_cat(NULL);
        bd_catalog_close(c);
    }
    exit(130);
}

/* A stop asked (Ctrl+C) since the prompt was printed: it may come before
 * the read that waits for the answer has begun, which nothing would end. */
static volatile sig_atomic_t g_stop_asked;

/* A question put to the person at the terminal; prompt_read takes the answer. */
static void prompt_show(const char *text, const char *more)
{
    g_stop_asked = 0;
    g_no_note = 1;
    fprintf(stderr, "%s%s", text, more);
    g_no_note = 0;
    fflush(stderr);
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
    char *got = g_stop_asked ? NULL : fgets(buf, cap, stdin);
    int cut = prompt_wait_end();
    if (cut || g_stop_asked || (!got && console)) prompt_cancelled();
    return got;
#else
    struct sigaction sa, o_int, o_term, o_hup;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_prompt_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* no SA_RESTART: the read returns */
    /* The signals are held back but while pselect waits, so that none
     * comes between the look at g_stop_asked and the wait. */
    sigset_t hold, was;
    sigemptyset(&hold);
    sigaddset(&hold, SIGINT);
    sigaddset(&hold, SIGTERM);
    sigaddset(&hold, SIGHUP);
    sigprocmask(SIG_BLOCK, &hold, &was);
    g_prompt_cut = g_stop_asked;
    sigaction(SIGINT, &sa, &o_int);
    sigaction(SIGTERM, &sa, &o_term);
    sigaction(SIGHUP, &sa, &o_hup);
    if (!g_prompt_cut) {
        fd_set in;
        FD_ZERO(&in);
        FD_SET(STDIN_FILENO, &in);
        pselect(STDIN_FILENO + 1, &in, NULL, NULL, NULL, &was);
    }
    sigprocmask(SIG_SETMASK, &was, NULL);
    char *got = g_prompt_cut ? NULL : fgets(buf, cap, stdin);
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
    prompt_show(prompt, "");
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    int console = GetConsoleMode(in, &mode);
    if (console) {
        SetConsoleMode(in, mode & ~(DWORD)ENABLE_ECHO_INPUT);
        wchar_t wbuf[512];
        DWORD n = 0;
        prompt_wait_begin();
        BOOL ok = !g_stop_asked && ReadConsoleW(in, wbuf, 511, &n, NULL);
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
/* Before something that cannot easily be undone: the person types yes
 * (any letter case), the one word every such question takes (UX review
 * 0.19.0, 34). --yes says it ahead; without a terminal, nothing is done
 * without it. */
static int ask_typed_yes(const char *question, const char *no_terminal);

static int confirm_typed(int argc, char **argv, const char *question)
{
    if (has_flag(argc, argv, "--yes")) return 1;
    return ask_typed_yes(question, "Add --yes to do it without a terminal.");
}

/* A recovery sheet where others could read its key (in a backup root, on
 * a drive or in an extra place): --yes, which a replaced key needs, does
 * not answer it; only --key-in-backups, which names the risk, does
 * (critique 0.25.0, 2). */
static int confirm_key_place(int argc, char **argv, const char *question)
{
    if (has_flag(argc, argv, "--key-in-backups")) return 1;
    return ask_typed_yes(question, "--yes does not answer this: add --key-in-backups to save it there all the same, or give "
                                   "a file somewhere else.");
}

static int ask_typed_yes(const char *question, const char *no_terminal)
{
    if (!isatty(fileno(stdin))) {
        fprintf(stderr, "brodalf: %s\n%s\n", question, no_terminal);
        return 0;
    }
    char buf[512];
    prompt_show(question, "\nType yes to go ahead: ");
    if (!prompt_read(buf, (int)sizeof(buf))) {
#ifndef _WIN32
        if (g_prompt_cut) prompt_cancelled();
#endif
        /* The end of input (Ctrl+D): no answer is no (U57). */
        fputc('\n', stderr);
        fprintf(stderr, "brodalf: nothing was changed (no answer came)\n");
        return 0;
    }
    buf[strcspn(buf, "\r\n")] = '\0';
    char *a = buf;
    while (*a == ' ' || *a == '\t') a++;
    size_t n = strlen(a);
    while (n && (a[n - 1] == ' ' || a[n - 1] == '\t')) a[--n] = '\0';
    if (n != 3 || (a[0] | 32) != 'y' || (a[1] | 32) != 'e' || (a[2] | 32) != 's') {
        fprintf(stderr, "brodalf: nothing was changed (type yes to go ahead)\n");
        return 0;
    }
    return 1;
}

/* The disk at root was backed up to before: copies of this database are in
 * its BRODALF folder. */
static int holds_db_copies(bd_catalog *cat, const char *root)
{
    int any = 0;
    char *f = catalog_folder(cat, root);
    if (f) bd_find_catalog_copies(f, found_copy_cb, &any);
    free(f);
    return any;
}

/* Setting a disk up again as a drive (--wiped, --same) when the disk says
 * it is not that drive (bd_media_setup_again_check's 2): refused, with
 * why, whatever --yes says (critique 0.25.0, 3). */
static int refuse_not_that_drive(bd_catalog *cat, const char *why, const char *label, const char *root)
{
    char m[2400];
    snprintf(m, sizeof(m), CATF("%s, so it is not \"%s\"; nothing was changed. If it is another disk, set it up as a new\n"
                                "drive under a name of its own:  brodalf-cli drive <database> %s <name> --new"),
             why, label, sh_word(root));
    return refuse(cat, m);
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

/* The recovery key opens it too, with --recovery-key: said once, wherever
 * something waits for the passphrase and only BRODALF_RECOVERY_KEY is set
 * (critique 0.25.0, 55). */
static void say_key_env(void)
{
    static int said;
    if (said || g_recovery || env_set("BRODALF_PASSPHRASE") || !env_set("BRODALF_RECOVERY_KEY")) return;
    said = 1;
    fprintf(stderr, "BRODALF_RECOVERY_KEY is set, but the recovery key is used only with --recovery-key: add\n"
                    "--recovery-key to the command to use it instead\n");
}

static int get_passphrase(char *buf, size_t cap)
{
    if (env_secret("BRODALF_PASSPHRASE", buf, cap) == 0) return 0;
    if (read_secret("Passphrase: ", buf, cap) == 0) return 0;
    no_secret_given("passphrase", "BRODALF_PASSPHRASE");
    say_key_env();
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
    /* Three tries on a terminal, as restore and recover give (critique
     * 0.21.0, 33); from BRODALF_NEW_PASSPHRASE there is none to give. */
    for (int tries = 0; tries < 3; tries++) {
        const char *tail = tries < 2 ? "; try again" : "; nothing was changed";
        char again[512];
        if (read_secret("New passphrase (at least 8 characters): ", buf, cap) != 0) {
            memset(buf, 0, cap);
            no_secret_given("new passphrase", "BRODALF_NEW_PASSPHRASE");
            return -1;
        }
        /* Too short is said at once, not after typing it twice (UX review 0.19.0, 35a). */
        if (strlen(buf) < 8) {
            memset(buf, 0, cap);
            fprintf(stderr, "brodalf: a passphrase needs at least 8 characters%s\n", tail);
            continue;
        }
        if (read_secret("Type it again: ", again, sizeof(again)) != 0) {
            memset(buf, 0, cap);
            no_secret_given("new passphrase", "BRODALF_NEW_PASSPHRASE");
            return -1;
        }
        int same = strcmp(buf, again) == 0;
        memset(again, 0, sizeof(again));
        if (!same) {
            memset(buf, 0, cap);
            fprintf(stderr, "brodalf: the passphrases do not match%s\n", tail);
            continue;
        }
        fprintf(stderr, "Write it down somewhere safe. Without it, encrypted copies cannot be read.\n");
        return 0;
    }
    return -1;
}

static int g_setting_passphrase; /* the passphrase command: it says the rest itself */

/* The first passphrase was just set: the moment to make a recovery key, the
 * second way to unlock it if the passphrase is forgotten. */
static int g_suggest_key; /* after what set the passphrase is saved (critique 0.26.0, 73) */

static void suggest_recovery_key(bd_catalog *cat)
{
    if (bd_catalog_has_recovery_key(cat)) return;
    fprintf(msg_out(), "%s", CATT("If the passphrase is ever forgotten, a recovery key is the only other way in. Make one now and\n"
                                  "print its sheet:  brodalf-cli recovery-key <database> --sheet recovery-sheet.html\n"));
}

static void said_recovery_key(void)
{
    static int said; /* recover may unlock two copies: said once */
    if (g_setting_passphrase || said++) return;
    fprintf(msg_out(), "%s", CATT("unlocked with the recovery key; if the passphrase is forgotten, set a new one:\n"
                       "  brodalf-cli passphrase <database> --recovery-key\n"));
}

/* Unlock the catalog if it has a passphrase and is locked: with the
 * passphrase, or with --recovery-key the recovery key. 0 on success. */
/* Said after a wrong passphrase, for what that left undone. */
static const char *g_unlock_tail;

static int ensure_unlocked(bd_catalog *cat)
{
    if (!bd_catalog_has_passphrase(cat) || bd_catalog_is_unlocked(cat)) return 0;
    char secret[512];
    bd_status s = BD_OK;
    if (g_recovery && !bd_catalog_has_recovery_key(cat)) {
        fprintf(stderr, "brodalf: this database has no recovery key; unlock it with the passphrase\n");
        return -1;
    }
    /* A wrong one typed on a terminal is asked for again, three tries in
     * all, as restore and recover do (critique 0.21.0, 33); one from the
     * environment fails at once. */
    int tries = isatty(fileno(stdin)) && !env_set(g_recovery ? "BRODALF_RECOVERY_KEY" : "BRODALF_PASSPHRASE") ? 3 : 1;
    for (int t = 0; t < tries; t++) {
        if (g_recovery) {
            if (get_recovery_key(secret, sizeof(secret)) != 0) return -1;
            s = bd_catalog_unlock_recovery(cat, secret);
        } else {
            if (get_passphrase(secret, sizeof(secret)) != 0) return -1;
            s = bd_catalog_unlock(cat, secret);
        }
        memset(secret, 0, sizeof(secret));
        if (s != BD_ERR_PASSPHRASE || t + 1 == tries) break;
        fprintf(stderr, "brodalf: %s; try again\n", bd_catalog_error(cat));
    }
    if (s != BD_OK) {
        fprintf(stderr, "brodalf: %s%s\n", bd_catalog_error(cat), g_unlock_tail ? g_unlock_tail : "");
        if (s == BD_ERR_PASSPHRASE) fail_kind("wrong_passphrase");
        return -1;
    }
    if (g_recovery) said_recovery_key();
    /* What could not be told on the drives plugged in without it. */
    bd_unlisted_look_all(cat, log_line, NULL);
    return 0;
}

/* Unlocked with what was given (BRODALF_PASSPHRASE, or --recovery-key),
 * asking nothing when nothing was. 0, or -1 when it does not unlock. */
static int unlock_if_given(bd_catalog *cat)
{
    return (g_recovery || env_set("BRODALF_PASSPHRASE")) ? ensure_unlocked(cat) : 0;
}

/* ---- Looking things up ---------------------------------------------------- */

/* The name of the root the last source_id_by_name found, for what is said
 * about it when it was given by its folder. */
static char g_root_name[512];

typedef struct { const char *name; int64_t id; } find_source_ctx;

static int name_of_source_cb(void *ctx, const bd_source_info *info)
{
    find_source_ctx *f = ctx;
    if (info->source_id != f->id) return 0;
    snprintf(g_root_name, sizeof(g_root_name), "%s", info->name);
    return 1;
}

/* A root by its name, or by its folder (UX review B12). */
/* The root name nearest to a mistyped one, case aside (full pass 0.23.0,
 * U54). */
typedef struct { const char *word; char best[512]; size_t best_d; } root_near_ctx;

static void lower_copy(char *out, size_t cap, const char *in)
{
    size_t i = 0;
    for (; in[i] && i + 1 < cap; i++) out[i] = (char)tolower((unsigned char)in[i]);
    out[i] = '\0';
}

static int root_near_cb(void *ctx, const bd_source_info *info)
{
    root_near_ctx *r = ctx;
    char a[512], b[512];
    lower_copy(a, sizeof(a), r->word);
    lower_copy(b, sizeof(b), info->name);
    size_t d = edit_distance(a, b);
    if (d < r->best_d) {
        r->best_d = d;
        snprintf(r->best, sizeof(r->best), "%s", info->name);
    }
    return 0;
}

static int64_t source_id_by_name(bd_catalog *cat, const char *name)
{
    find_source_ctx f = {name, bd_source_named(cat, name, strlen(name))};
    snprintf(g_root_name, sizeof(g_root_name), "%s", name);
    if (!f.id && (strchr(name, '/') || strchr(name, '\\'))) f.id = bd_source_at(cat, name);
    if (f.id) bd_list_source_rows(cat, name_of_source_cb, &f); /* its name as it is */
    if (!f.id) {
        if (strchr(name, '/') || strchr(name, '\\'))
            fprintf(stderr, "brodalf: no backup root is named \"%s\" or has that folder (roots lists them, with their names\n"
                            "and folders; root-move takes the root's name, then its new folder)\n", name);
        else {
            root_near_ctx r = {name, "", strlen(name) <= 4 ? 3 : 4};
            bd_list_source_rows(cat, root_near_cb, &r);
            if (r.best[0])
                fprintf(stderr, "brodalf: no backup root named \"%s\" (did you mean \"%s\"? roots lists them)\n", name, r.best);
            else fprintf(stderr, "brodalf: no backup root named \"%s\" (roots lists them)\n", name);
        }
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

/* The root arg begins with, as ROOT/PATH, and where the path in it begins:
 * the longest name that is one. 0 if none. */
static int64_t root_of_name(bd_catalog *cat, const char *arg, size_t *rest)
{
    for (size_t at = strlen(arg); at > 0; at--) {
        if ((arg[at] != '/' && arg[at] != '\\') || !arg[at + 1]) continue;
        int64_t id = bd_source_named(cat, arg, at);
        if (!id) continue;
        *rest = at + 1;
        return id;
    }
    return 0;
}

/* printf into a new string; NULL when out of memory. */
static char *fmt_new(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    char *out = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (!out) return NULL;
    va_start(ap, fmt);
    vsnprintf(out, (size_t)n + 1, fmt, ap);
    va_end(ap);
    return out;
}

/* The folder above rel (or the whole root) whose star or encrypt mark
 * covers rel, as ROOT/PATH (or ROOT), malloc'd; NULL if there is none. */
static char *mark_above(bd_catalog *cat, int (*marked)(bd_catalog *, int64_t, const char *), int64_t source_id, const char *root,
                        const char *rel)
{
    char *p = fmt_new("%s", rel ? rel : "");
    for (char *slash = p ? strrchr(p, '/') : NULL; slash; slash = strrchr(p, '/')) {
        *slash = '\0';
        if (marked(cat, source_id, p) == 1) {
            char *out = fmt_new("%s/%s", root, p);
            free(p);
            return out;
        }
    }
    free(p);
    return marked(cat, source_id, "") == 1 ? fmt_new("%s", root) : NULL;
}

/* The parts of a folder starred, or set to be encrypted, on their own:
 * taking the folder's own mark off leaves them set (critique 0.26.0, 51). */
typedef struct { int64_t source_id; const char *rel; char text[1200]; int n, json; } marks_below_ctx;

static int marks_below_cb(void *ctx, const bd_mark_info *m)
{
    marks_below_ctx *b = ctx;
    size_t rl = strlen(b->rel);
    if (m->source_id != b->source_id || !m->rel_path[0] || strncmp(m->rel_path, "../", 3) == 0) return 0;
    if (rl && (strncmp(m->rel_path, b->rel, rl) != 0 || m->rel_path[rl] != '/')) return 0;
    if (b->json) {
        j_key(NULL);
        j_text(m->rel_path);
    }
    size_t len = strlen(b->text);
    if (b->n < 8) snprintf(b->text + len, sizeof(b->text) - len, "%s%s/%s", b->n ? ", " : "", m->source_name, m->rel_path);
    else if (b->n == 8) snprintf(b->text + len, sizeof(b->text) - len, ", ...");
    b->n++;
    return 0;
}

static marks_below_ctx marks_below(bd_catalog *cat, int star, int64_t source_id, const char *rel, int json)
{
    marks_below_ctx b;
    memset(&b, 0, sizeof(b));
    char *clean = fmt_new("%s", rel);
    for (char *c = clean; c && *c; c++)
        if (*c == '\\') *c = '/';
    size_t n = clean ? strlen(clean) : 0;
    while (n > 0 && clean[n - 1] == '/') clean[--n] = '\0';
    b.source_id = source_id;
    b.rel = clean ? clean + strspn(clean, "/") : "";
    b.json = json;
    if (star) bd_list_stars(cat, marks_below_cb, &b);
    else bd_list_encrypt_paths(cat, marks_below_cb, &b);
    free(clean);
    b.rel = NULL;
    return b;
}

/* ROOT/PATH as one argument, as deleted, search, check and the other lists
 * print a file, where a command takes the root and the path apart: split at
 * the end of the longest root name it starts with. pos has room for one
 * more. The full path of a file or folder in a root is split at its
 * folder. The new count, or -1 when it is in no root (said) (UX review D). */
typedef struct { int64_t id; int active; } root_active_ctx;

static int root_active_cb(void *ctx, const bd_source_info *info)
{
    root_active_ctx *r = ctx;
    if (info->source_id != r->id) return 0;
    r->active = info->active;
    return 1;
}

/* 0 if the root is stopped (root-stop). */
static int root_active(bd_catalog *cat, int64_t source_id)
{
    root_active_ctx r = {source_id, 1};
    bd_list_source_rows(cat, root_active_cb, &r);
    return r.active;
}

static int split_root_path(bd_catalog *cat, const char **pos, int npos)
{
    if (npos < 1 || (!strchr(pos[0], '/') && !strchr(pos[0], '\\'))) return npos;
    if (bd_source_named(cat, pos[0], strlen(pos[0]))) return npos; /* a root's own name */
    size_t at = 0;
    int64_t id = root_of_name(cat, pos[0], &at);
    /* Or the file's own path on this computer. */
    if (!id) id = bd_source_of_path(cat, pos[0], &at);
    if (!id) {
        /* Which root was looked for, and the one likely meant. */
        char first[512];
        snprintf(first, sizeof(first), "%.*s", (int)strcspn(pos[0], "/\\"), pos[0]);
        root_near_ctx r = {first, "", strlen(first) <= 4 ? 3 : 4};
        if (*first) bd_list_source_rows(cat, root_near_cb, &r);
        clear_progress();
        fail_kind("refused");
        if (r.best[0])
            fprintf(stderr, "brodalf: no backup root is named \"%s\": did you mean \"%s%s\"? (roots lists them)\n", first, r.best,
                    pos[0] + strlen(first));
        else
            fprintf(stderr, "brodalf: \"%s\" is in no backup root: give it as ROOT/PATH, as search prints it, or with its full\n"
                            "path on this computer (roots lists the backup roots, with their names and folders)\n", pos[0]);
        return -1;
    }
    if (!pos[0][at]) return npos; /* a root's own folder */
    find_source_ctx f = {NULL, id};
    bd_list_source_rows(cat, name_of_source_cb, &f);
    char *root = fmt_new("%s", g_root_name);
    if (!root) return npos;
    const char *rest = pos[0] + at;
    for (int i = npos; i > 1; i--) pos[i] = pos[i - 1];
    pos[0] = root; /* kept until the command ends */
    pos[1] = rest;
    return npos + 1;
}

/* A root's name and folder by its id. */
typedef struct { int64_t id; int found; char name[512]; char path[4096]; int active; } root_by_id;

static int root_by_id_cb(void *ctx, const bd_source_info *info)
{
    root_by_id *r = ctx;
    if (info->source_id != r->id) return 0;
    r->found = 1;
    snprintf(r->name, sizeof(r->name), "%s", info->name ? info->name : "");
    snprintf(r->path, sizeof(r->path), "%s", info->path ? info->path : "");
    r->active = info->active;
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

/* What add_roots says, kept until the database is saved, so nothing is
 * said added that a failed save did not keep (critique 0.23.0, U209). */
static char *g_added_said;

static void add_said(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char line[5000];
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    size_t had = g_added_said ? strlen(g_added_said) : 0;
    char *more = realloc(g_added_said, had + strlen(line) + 1);
    if (!more) return;
    memcpy(more + had, line, strlen(line) + 1);
    g_added_said = more;
}

/* Says what add_roots kept to say (once the database is saved). */
static void say_added(void)
{
    if (g_added_said) fputs(g_added_said, msg_out());
    free(g_added_said);
    g_added_said = NULL;
}

/* The roots inside a folder, as "a, b and c". */
typedef struct { char list[3000]; int n, of; } roots_named;

static int name_roots_cb(void *ctx, int64_t source_id, const char *path)
{
    (void)source_id;
    roots_named *r = ctx;
    size_t len = strlen(r->list);
    snprintf(r->list + len, sizeof(r->list) - len, "%s%s", r->n == 0 ? "" : r->n + 1 == r->of ? " and " : ", ", path);
    r->n++;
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
                add_said("%d backup root%s inside it %s part of it now; nothing is copied again\n", inside,
                        inside == 1 ? "" : "s", inside == 1 ? "is" : "are");
        } else {
            s = bd_source_add_ex(cat, folders[i], &id, &is_new);
        }
        if (s == BD_ERR_EXISTS || s == BD_ERR_NOT_FOUND || s == BD_ERR_INVALID) {
            /* Not a fault: this folder cannot be a root (it is not a
             * folder, a link, or inside a root or holding one). */
            /* A folder that holds a drive is refused with --take-in too, so
             * that is no way on (critique 0.26.0, 42). */
            if (inside && bd_root_drive_check(cat, folders[i]) != BD_OK) inside = 0;
            const char *why = bd_catalog_error(cat);
            /* Every root inside it, not only the first (full pass 0.23.0,
             * U56). */
            char hint[4096] = "";
            if (!take_in && inside > 1) {
                roots_named rn = {"", 0, inside};
                bd_roots_inside(cat, folders[i], name_roots_cb, &rn);
                snprintf(hint, sizeof(hint), ". It holds %d backup roots: %s. Add it with --take-in: they all become part"
                                             " of it, and nothing is copied again; or choose another folder", inside, rn.list);
            } else if (!take_in && inside > 0)
                snprintf(hint, sizeof(hint), ". Add it with --take-in: the backup root inside it becomes part of it, and"
                                             " nothing is copied again; or choose another folder");
            char *msg = malloc(strlen(why) + strlen(hint) + 32);
            if (msg) sprintf(msg, "cannot add the folder: %s%s", why, hint);
            int rc = refuse(cat, msg ? msg : why);
            free(msg);
            return rc;
        }
        if (s != BD_OK) return die(cat, "cannot add the folder");
        root_by_id r = {0};
        r.id = id;
        bd_list_source_rows(cat, root_by_id_cb, &r);
        if (!r.found)
            add_said("will back up %s\n", folders[i]);
        else if (is_new)
            add_said("will back up %s\n", r.path);
        else
            add_said("%s is already backed up, as the backup root %s (%s)\n", folders[i], r.name, r.path);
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
    bd_list_media_light(cat, label_cb, &l);
    if (!l.label[0]) bd_media_get(cat, id, 0, label_cb, &l); /* another disk of a drive is on no list */
    return l.label;
}

/* --id: the drive meant, by its ID (drives shows it when two drives share a
 * name, and drives --json always), for when its name is not enough. */
static int64_t g_drive_id;

typedef struct { const char *label; int64_t id; int n; int want_named; } find_media_ctx;

static int find_any_media_cb(void *ctx, const bd_media_info *info)
{
    find_media_ctx *f = ctx;
    if (!bd_same_name(info->label, f->label)) return 0; /* accents typed either way (critique 0.23.0, U51) */
    if (f->n++ == 0) f->id = info->media_id;
    if (g_drive_id && info->media_id == g_drive_id) f->want_named = 1;
    return 0;
}

static void format_day(int64_t ms, char *out, size_t cap);

/* The drive or extra place whose name is nearest to a mistyped one, as for
 * commands (letters' case aside): "" when none is near (critique 0.21.0,
 * 17). */
typedef struct { char low[64][128]; char name[64][256]; size_t n; } near_names;

static int near_names_cb(void *ctx, const bd_media_info *m)
{
    near_names *nn = ctx;
    if (nn->n >= 64) return 1;
    snprintf(nn->name[nn->n], sizeof(nn->name[0]), "%s", m->label);
    snprintf(nn->low[nn->n], sizeof(nn->low[0]), "%s", m->label);
    for (char *c = nn->low[nn->n]; *c; c++)
        if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
    nn->n++;
    return 0;
}

static const char *drive_name_near(bd_catalog *cat, const char *word, char *out, size_t cap)
{
    out[0] = '\0';
    near_names *nn = calloc(1, sizeof(*nn));
    if (!nn) return out;
    bd_list_media_light(cat, near_names_cb, nn);
    char low[128];
    snprintf(low, sizeof(low), "%s", word);
    for (char *c = low; *c; c++)
        if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
    const char *list[64];
    for (size_t i = 0; i < nn->n; i++) list[i] = nn->low[i];
    const char *hit = nearest(low, list, nn->n);
    for (size_t i = 0; hit && i < nn->n; i++)
        if (list[i] == hit) snprintf(out, cap, "%s", nn->name[i]);
    free(nn);
    return out;
}

/* One of the drives that share a name, as a line to pick it by. */
static int print_namesake(void *ctx, const bd_media_info *m)
{
    if (!bd_same_name(m->label, (const char *)ctx)) return 0;
    char seen[32];
    format_day(m->last_seen_ms, seen, sizeof(seen));
    fprintf(stderr, "  --id %lld: last plugged in %s%s%s%s%s, %s%s\n", (long long)m->media_id,
            m->last_seen_ms > 0 ? seen : "never", m->last_root && m->last_root[0] ? " at " : "", m->last_root ? m->last_root : "",
            m->location && m->location[0] ? ", kept in " : "", m->location ? m->location : "", count_of(m->copies, "copy", "copies"),
            m->lost_ms ? ", marked lost or broken" : "");
    return 0;
}

/* skip: the lines BRODALF had added itself that went with the one taken off,
 * and what is left out all the same (bd_skip_list_told). */
static int told_line(void *ctx, const bd_skip_told *w)
{
    (void)ctx;
    if (w->went)
        fprintf(msg_out(), "taken off with it: the line %s on the own list of the backup root %s. BRODALF had added it when what the line %s left out\n"
                           "was renamed or moved to %s; %s is backed up again from the next scan\n", w->line, w->source_name, w->from, w->rel_path, w->rel_path);
    else if (!w->own)
        fprintf(msg_out(), "still left out: %s/%s, by the line %s on the list for every backup root. To back it up too, take that line off\n"
                           "there (skip shows that list)\n", w->source_name, w->rel_path, w->line);
    else
        fprintf(msg_out(), "still left out: %s/%s, by the line %s on the own list of that backup root%s%s. To back it up too, take that line off\n"
                           "there (skip --root \"%s\" shows that list)\n", w->source_name, w->rel_path, w->line,
                *w->from ? ", as before by the line " : "", w->from, w->source_name);
    return 0;
}

static int told_json(void *went, const bd_skip_told *w)
{
    if (!went != !w->went) return 0;
    J_OBJ(NULL);
    j_str("root", w->source_name);
    j_str("path", w->rel_path);
    j_str("line", w->line);
    j_bool("own_list", w->own);
    if (*w->from) j_str("came_from", w->from);
    J_END();
    return 0;
}

/* 1 if line is one of the lines of list. */
static int list_has_line(const char *list, const char *line)
{
    size_t n = strlen(line);
    for (const char *p = list; *p;) {
        size_t k = strcspn(p, "\r\n");
        if (k == n && memcmp(p, line, n) == 0) return 1;
        p += k;
        p += strspn(p, "\r\n");
    }
    return 0;
}

/* ---- The other disks of a drive (bd_list_other_disks) --------------------- */

/* What the disk says of itself, to know it by. */
static const char *other_disk_words(const bd_other_disk *o, char *out, size_t cap)
{
    char size[32] = "";
    if (o->disk_bytes > 0) human_bytes(o->disk_bytes, size, sizeof(size));
    snprintf(out, cap, "%s%s%s%s%s%s%s%s%s", o->model, o->model[0] && o->serial[0] ? ", " : "", o->serial[0] ? "serial number " : "", o->serial,
             (o->model[0] || o->serial[0]) && size[0] ? ", " : "", size, o->volume_name[0] ? ", volume " : "", o->volume_name[0] ? o->volume_name : "",
             !o->model[0] && !o->serial[0] && !size[0] && !o->volume_name[0] ? "a disk that says nothing of itself" : "");
    return out;
}

typedef struct { const char *label; int64_t id; bd_other_disk o; } other_named;

static int other_named_cb(void *ctx, const bd_other_disk *o)
{
    other_named *n = ctx;
    if (!bd_same_name(o->label, n->label)) return 0;
    n->id = o->media_id;
    n->o = *o;
    return 1;
}

/* The other disk of a drive called label, or 0. */
static int64_t other_disk_named(bd_catalog *cat, const char *label, bd_other_disk *out)
{
    other_named n;
    memset(&n, 0, sizeof(n));
    n.label = label;
    bd_list_other_disks(cat, 0, other_named_cb, &n);
    if (out) *out = n.o;
    return n.id;
}

static int tell_other_cb(void *ctx, const bd_other_disk *o)
{
    (void)ctx;
    static int64_t told[64];
    static int n_told;
    if (o->only_there <= 0) return 0;
    for (int i = 0; i < n_told; i++)
        if (told[i] == o->media_id) return 0;
    if (n_told < 64) told[n_told++] = o->media_id;
    char disk[500], when[32], how[700];
    other_disk_words(o, disk, sizeof(disk));
    format_day(o->last_seen_ms, when, sizeof(when));
    if (o->connected) snprintf(how, sizeof(how), "%s; plugged in at %s", disk, o->last_root);
    else snprintf(how, sizeof(how), "%s; last plugged in %s%s%s", disk, when, o->last_root[0] ? " at " : "", o->last_root);
    if (o->maybe)
        fprintf(msg_out(), "note: \"%s\" is the disk that \"%s\" was on before the one now, if they are two and not one\n(%s).\n", o->label, o->drive, how);
    else if (o->partly) fprintf(msg_out(), "note: \"%s\" is a disk with the ID of \"%s\" too, plugged in beside it (%s).\n", o->label, o->drive, how);
    else fprintf(msg_out(), "note: \"%s\" is the disk that \"%s\" was on before (%s).\n", o->label, o->drive, how);
    fprintf(msg_out(), "%s on it and on no drive of yours: keep it, do not erase it or give it away.\n",
            count_of(o->only_there, "version of a file is", "versions of files are"));
    if (o->connected) fprintf(msg_out(), "A restore reads from it too.");
    else fprintf(msg_out(), "To get %s back, plug it in and restore again.", o->only_there == 1 ? "it" : "them");
    if (o->hide_names) fprintf(msg_out(), "\n");
    else
        fprintf(msg_out(), CATF(" To have what is on it count, make it a drive of its own:\n"
                                "  brodalf-cli drive <database> %s <another name> --new\n"), sh_word(o->connected ? o->last_root : "<its folder>"));
    return 0;
}

/* No good copy is known of n versions or files, and drives that may hold them
 * were not gone through for them: 1, and which are they. node: one deleted file. */
static int say_gone_places(bd_catalog *cat, int64_t node, int64_t n)
{
    char places[1000];
    int k = bd_gone_places(cat, node, places, sizeof(places));
    if (!k) return 0;
    fprintf(msg_out(), "%s not looked through for %s yet: plug %s in (one that is plugged in: check it), and then\n"
                       "see again. Until then keep %s listed\n",
            places, n == 1 ? "it" : "them", k == 1 ? "it" : "them", n == 1 ? "it" : "them");
    return k;
}

static int gone_unsure(bd_catalog *cat)
{
    char places[1000];
    return cat && bd_gone_places(cat, 0, places, sizeof(places)) > 0;
}

/* What only another disk with a drive's ID has: said once a command, by those
 * that are about files to get back. */
static void tell_other_disks(bd_catalog *cat)
{
    if (!g_json) bd_list_other_disks(cat, 0, tell_other_cb, NULL);
}

/* The other disk of a drive with the most that is nowhere else. */
typedef struct { int64_t n; char label[300]; } other_has;

static int other_has_cb(void *ctx, const bd_other_disk *o)
{
    other_has *h = ctx;
    if (o->only_there > h->n) {
        h->n = o->only_there;
        snprintf(h->label, sizeof(h->label), "%s", o->label);
    }
    return 0;
}

/* Of one that nothing is known to be on alone: that all is on the drives too, only
 * when that is certain; else what is not known, and what to do. */
static void other_unsure(const bd_other_disk *o, int in, const char *when)
{
    if (o->also[0]) printf("  %*skeep it: your drive \"%s\" is on the same disk\n", in, "", o->also);
    else if (o->partly)
        printf("  %*skeep it: it was only seen beside the other one, and what else is on it was not looked at. Before you erase\n"
               "  %*sit, plug it in by itself and check it\n", in, "", in, "");
    else if (!o->known && o->connected)
        printf("  %*skeep it: not all that is on it is known here (need says what to do)\n", in, "");
    else if (!o->known)
        printf("  %*skeep it: it may have been backed up to since this database knew all that is on it. Before you erase it,\n"
               "  %*splug it in here, and look at this again\n", in, "", in, "");
    else if (o->not_counted > 0)
        printf("  %*skeep it: %s on it and on no drive that counts now. Check your drives first\n", in, "",
               count_of(o->not_counted, "version of a file is", "versions of files are"));
    else if (o->copies > 0 && o->connected) printf("  %*swhat BRODALF put on it is on your drives too (it does not look at other files there)\n", in, "");
    else if (o->copies > 0) printf("  %*swhat BRODALF had put on it then (%s) is on your drives too (it does not look at other files there)\n", in, "", when);
}

static int print_other_cb(void *ctx, const bd_other_disk *o)
{
    int in = *(const int *)ctx;
    char disk[500], when[32];
    if (o->maybe && o->only_there <= 0) return 0; /* most likely the same one in another USB case */
    format_day(o->last_seen_ms, when, sizeof(when));
    printf("  other disk:%*s\"%s\": %s\n", in - 11, "", o->label, other_disk_words(o, disk, sizeof(disk)));
    printf("  %*s%s%s%s%s\n", in, "", o->connected ? "plugged in at " : "last plugged in ", o->connected ? o->last_root : when, !o->connected && o->last_root[0] ? " at " : "",
           o->connected ? "" : o->last_root);
    if (o->wiped) printf("  %*sit was wiped since: nothing can come from it any more\n", in, "");
    else if (o->lost) printf("  %*smarked lost or broken\n", in, "");
    else if (o->only_there > 0) printf("  %*s%s on it alone: keep it, do not erase it or give it away\n", in, "", count_of(o->only_there, "version of a file is", "versions of files are"));
    else other_unsure(o, in, when);
    return 0;
}

static int other_json_cb(void *ctx, const bd_other_disk *o)
{
    (void)ctx;
    J_OBJ(NULL);
    j_str("label", o->label);
    j_int("id", o->media_id);
    j_str("model", o->model);
    j_str("serial", o->serial);
    j_str("volume_serial", o->volume_serial);
    j_int("disk_bytes", o->disk_bytes);
    j_int("last_seen_ms", o->last_seen_ms);
    j_str("last_root", o->last_root);
    j_bool("connected", o->connected);
    j_bool("maybe_the_same_disk", o->maybe);
    j_bool("only_seen_beside", o->partly);
    j_bool("wiped", o->wiped);
    j_bool("lost", o->lost);
    j_int("copies", o->copies);
    j_int("versions_only_there", o->only_there);
    j_int("versions_on_no_drive_that_counts", o->only_there + o->not_counted);
    j_bool("all_known", o->known);
    j_bool("nothing_lost_with_it", bd_other_disk_can_go(o));
    J_END();
    return 0;
}

/* The drive named label (0 if none, said). With --id, the drive of that ID,
 * which must have that name. Two drives may share a name from before names
 * had to differ: a command that changes a drive (strict) is then refused
 * until --id says which; one that only shows it takes the first. */
static int64_t media_pick(bd_catalog *cat, const char *label, int strict)
{
    find_media_ctx f = {label, 0, 0, 0};
    bd_list_media_light(cat, find_any_media_cb, &f);
    if (g_drive_id) {
        if (f.want_named) return g_drive_id;
        fprintf(stderr, "brodalf: no drive called \"%s\" has ID %lld (drives shows each drive's name, and drives --json its ID)\n",
                label, (long long)g_drive_id);
        return 0;
    }
    bd_other_disk od;
    if (!f.id && (f.id = other_disk_named(cat, label, &od)) != 0) {
        if (g_cmd && (!strcmp(g_cmd, "drive-lost") || !strcmp(g_cmd, "drive-found") || !strcmp(g_cmd, "drive-rename"))) return f.id;
        fprintf(stderr, "brodalf: \"%s\" is another disk with the ID of your drive \"%s\", not a drive of its own: nothing was done.\n"
                        "To make it one, plug it in, then  brodalf-cli drive %s <its folder> <another name> --new\n", od.label, od.drive, CATT("<database>"));
        return 0;
    }
    if (!f.id && path_exists(label)) {
        /* The folder a drive is plugged in at, as the commands that use a
         * drive's files take it: that drive (UX review D). */
        int64_t id = 0;
        bd_status cs = bd_media_connect(cat, label, &id, NULL, NULL);
        if (cs == BD_OK && id > 0) return id;
        if (cs == BD_ERR_EXISTS) {
            /* An older ID file of one: said in full (critique 0.26.0, 44). */
            fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
            return 0;
        }
        fprintf(stderr, "brodalf: %s is not a backup drive of this database; give a drive's name (drives lists them)\n"
                        "or the folder one is plugged in at\n", label);
        return 0;
    }
    if (!f.id) {
        char close_name[256];
        drive_name_near(cat, label, close_name, sizeof(close_name));
        fprintf(stderr, "brodalf: no drive named \"%s\"%s%s%s (drives lists them; the folder a drive is plugged in at works too)\n",
                label, close_name[0] ? ": did you mean \"" : "", close_name, close_name[0] ? "\"?" : "");
        return 0;
    }
    if (f.n > 1 && strict) {
        fprintf(stderr, "brodalf: %d drives are called \"%s\", so nothing was changed. Say which one with --id:\n", f.n, label);
        bd_list_media(cat, print_namesake, (void *)label);
        fprintf(stderr, CATF("To tell them apart from now on, rename one: drive-rename <database> \"%s\" <new name> --id ID\n"), label);
        return 0;
    }
    if (f.n > 1)
        fprintf(stderr, CATF("brodalf: %d drives are called \"%s\": this is about the first one that drives lists. Give --id ID\n"
                        "for another one (drives shows their IDs), or rename one: drive-rename <database> \"%s\" <new name> --id ID\n"),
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
    bd_list_media_light(cat, find_any_media_cb, &f);
    return f.n;
}

static void format_when(int64_t ms, const char *how, char *out, size_t cap)
{
    time_t t = (time_t)(ms / 1000);
    struct tm *tm = localtime(&t);
    if (!tm || !strftime(out, cap, how, tm)) snprintf(out, cap, "?");
}

static void format_day(int64_t ms, char *out, size_t cap)
{
    format_when(ms, "%Y-%m-%d %H:%M", out, cap);
}

typedef struct {
    int64_t id;
    char label[256];
    int64_t last_seen_ms, total_bytes, copies;
    int encrypted, secondary, lost, found, hide, uncounted;
    char last_root[1024];
} wiped_ctx;

static int wiped_cb(void *ctx, const bd_media_info *m)
{
    wiped_ctx *w = ctx;
    if (m->media_id != w->id) return 0;
    snprintf(w->label, sizeof(w->label), "%s", m->label);
    w->last_seen_ms = m->last_seen_ms;
    w->total_bytes = m->total_bytes;
    w->copies = m->copies;
    w->encrypted = m->encrypted;
    w->hide = m->hide_names;
    w->secondary = m->secondary;
    w->lost = m->lost_ms > 0;
    w->uncounted = m->uncounted;
    snprintf(w->last_root, sizeof(w->last_root), "%s", m->last_root ? m->last_root : "");
    w->found = 1;
    return 1;
}

/* Why a drive test on the drive is no use, or puts the files' disk at risk
 * (critique 0.23.0, U14): it is on the same disk as the files (the test
 * would fill their disk), or on a RAM disk (nothing in it outlasts a
 * restart, and memory is not what the test looks for). NULL when a test
 * makes sense. */
/* This database's folder is on the disk at root under another name or in
 * another folder (bd_media_moved_folder): what to do, as a sentence that begins
 * with the disk, for a refusal. */
static void moved_words(bd_catalog *cat, const char *root, const bd_moved_folder *mv, const char *done, char *out, size_t cap)
{
    char whose[300] = "", use[1500] = "";
    if (mv->media_id) snprintf(whose, sizeof(whose), " of \"%s\"", label_of(cat, mv->media_id));
    if (mv->root[0]) snprintf(use, sizeof(use), CATF("\nOr use it where it is:  brodalf-cli check <database> %s"), sh_word(mv->root));
    snprintf(out, cap,
             "the disk at %s was not wiped: BRODALF's folder with the copies%s was %s, and is\n"
             "  %s\n"
             "now. %s it back to\n"
             "  %s\n"
             "%sand the drive is known again, with all its copies; %s%s",
             root, whose, mv->renamed ? "renamed" : "moved", mv->from, mv->renamed ? "Rename" : "Move", mv->to, mv->taken ? "(what is there now has to be moved away first) " : "",
             done, use);
}

static const char *drive_test_pointless(bd_catalog *cat, int64_t id)
{
    wiped_ctx w;
    memset(&w, 0, sizeof(w));
    w.id = id;
    bd_list_media(cat, wiped_cb, &w);
    if (w.uncounted == 1)
        return "it is on the same disk as your files: the test would fill that disk's free space, and a drive there does not "
               "count anyway";
    if (w.last_root[0] && on_ram_disk(w.last_root))
        return "it is on a RAM disk, whose memory is not what the test looks for, and nothing on it outlasts a restart";
    return NULL;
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
    fprintf(stderr, hw_id ? "The disk at %s holds none of the copies recorded on your drives. It may be one of these, reformatted or erased:\n"
                          : "The disk at %s holds none of the copies recorded on your drives. It is a new drive, or one of these, reformatted or erased:\n", root);
    for (int i = 0; i < n; i++) {
        memset(&w[i], 0, sizeof(w[i]));
        w[i].id = ids[i];
        bd_list_media(cat, wiped_cb, &w[i]);
        char seen[32], size[32] = "";
        format_day(w[i].last_seen_ms, seen, sizeof(seen));
        if (w[i].total_bytes > 0) human_bytes(w[i].total_bytes, size, sizeof(size));
        char id_s[40] = "";
        if (label_count(cat, w[i].label) > 1) snprintf(id_s, sizeof(id_s), " (ID %lld)", (long long)ids[i]);
        fprintf(stderr, "  \"%s\"%s%s%s, last plugged in %s, %s%s\n", w[i].label, id_s, size[0] ? ", " : "", size,
                w[i].last_seen_ms > 0 ? seen : "never", count_of(w[i].copies, "copy", "copies"),
                ids[i] == hw_id ? " (it is this disk, by the numbers the disk says of itself)" : "");
    }
    /* One found wiped does not count any more. */
    int counting = 0;
    for (int i = 0; i < n; i++) counting |= w[i].uncounted != 5 && w[i].uncounted != 8;
    if (hw_id)
        fprintf(stderr, counting ? "If it is, the copies recorded on it are gone but still count toward the copies you want.\n"
                                 : "If it is, the copies recorded on it are gone: they do not count any more.\n");
    else /* nothing but its make and size, or a dock's number, speaks for it */
        fprintf(stderr, "What the disk says of itself does not tell: disks of one make look alike, and a dock or USB case gives every disk in\n"
                        "it one number. If one of those is at hand, plug it in first: that settles it. As a new drive, those above\n"
                        "keep their copies. Only if it is one of them, its copies are gone.\n");
    if (!isatty(fileno(stdin))) {
        fprintf(stderr, hw_id ? "brodalf: nothing was set up. Add --wiped NAME --yes if the disk is that drive, wiped (its copies are\n"
                                "marked missing and it is backed up to again as that drive), or --new to set it up as a new drive.\n"
                                "Where two drives share the name, add --id with the ID of the one it is.\n"
                              : "brodalf: nothing was set up. Add --new to set it up as a new drive, or --wiped NAME --yes if the disk is\n"
                                "that drive, wiped (its copies are marked missing and it is backed up to again as that drive).\n"
                                "Is it another disk and not for backups, give --not-for-backups in place of the name.\n"
                                "Where two drives share the name, add --id with the ID of the one it is.\n");
        return 1;
    }
    char buf[512];
    prompt_show(hw_id ? "Type the name of the drive it is, to mark its copies missing and back up to it again as that drive,\n"
                        "or press Enter to set it up as a new drive: "
                      : "Press Enter to set it up as a new drive, or type the name of the drive it is, to mark its copies missing\n"
                        "and back up to it again as that drive: ", "");
    if (!prompt_read(buf, (int)sizeof(buf))) {
#ifndef _WIN32
        if (g_prompt_cut) prompt_cancelled();
#endif
        fputc('\n', stderr);
        fprintf(stderr, "brodalf: nothing was set up (no answer came)\n");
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

/* The drives told apart from a disk that looks like them (bd_media_info.uncounted 10). */
typedef struct { int64_t ids[32]; int n; } unsure_drives;

static int unsure_cb(void *ctx, const bd_media_info *m)
{
    unsure_drives *u = ctx;
    if (m->uncounted == 10 && !m->lost_ms && u->n < 32) u->ids[u->n++] = m->media_id;
    return 0;
}

/* Each of them, and what makes its copies count. */
static int say_told_apart(bd_catalog *cat)
{
    unsure_drives u;
    memset(&u, 0, sizeof(u));
    bd_list_media_light(cat, unsure_cb, &u);
    for (int i = 0; i < u.n; i++)
        printf("so \"%s\" is another disk: plug it in once, so that BRODALF sees it. Its copies count from then on\n", label_of(cat, u.ids[i]));
    return u.n;
}

/* When the drive's free space was last read (U68). */
static int space_ms_cb(void *ctx, const bd_media_info *m)
{
    *(int64_t *)ctx = m->space_ms;
    return 0;
}

/* Counting copies and nodes (U98). */
static int count_copy_cb(void *ctx, const bd_copy_info *info)
{
    (void)info;
    ++*(int64_t *)ctx;
    return 0;
}

static int count_node_cb(void *ctx, const bd_node_info *info)
{
    (void)info;
    ++*(int64_t *)ctx;
    return 0;
}

static void print_when(const char *what, int64_t ms)
{
    char when[32];
    format_day(ms, when, sizeof(when));
    printf("%s%s", what, when);
}

static int g_taking_in; /* the take-in command, which is what the next note tells of */
static int g_lacks_newer; /* a drive plugged in holds newer versions that the open database does not know */

/* A copy of the database on the drive knows what the open one does not: it
 * was used on another PC, or the open one is an older copy (recovered from a
 * drive that missed the last backups). Said only, and once a command for
 * each drive. */
static void note_database_at(bd_catalog *cat, int64_t id, const char *at)
{
    static int64_t told[64];
    static int n_told;
    if (g_taking_in) return;
    for (int i = 0; i < n_told; i++)
        if (told[i] == id) return;
    if (n_told < 64) told[n_told++] = id;
    bd_drive_catalog dc;
    if (bd_media_catalog_compare(cat, id, &dc) != BD_OK) return;
    char written[32];
    format_day(dc.written_ms, written, sizeof(written));
    if (dc.path && (dc.other_copy || dc.newer)) {
        bd_copy_lacks la;
        memset(&la, 0, sizeof(la));
        if (dc.reread)
            fprintf(msg_out(), "note: drive \"%s\" has whole files that a backup cut off had read again, as they were edited after the\n"
                               "scan: this database does not know them.\n", label_of(cat, id));
        else fprintf(msg_out(), dc.newer ? "note: drive \"%s\" has a newer copy of this database, written %s: it knows backups that this one does not.\n"
                                    : "note: drive \"%s\" has a copy of this database that was used apart from this one, on another PC or before\n"
                                      "this one was recovered (written %s): it knows backups that this one does not.\n",
                label_of(cat, id), written);
        if (bd_catalog_copy_lacks(cat, dc.path, &la) == BD_OK && la.new_files + la.newer_files) g_lacks_newer = 1;
        if (la.cut && la.new_files + la.newer_files)
            fprintf(msg_out(), "A backup to it was cut off: up to %s on it may be newer than what this one knows (%lld new, %lld\n"
                               "changed since). They are not counted here until they are brought in.\n", count_of(la.new_files + la.newer_files, "file", "files"),
                    (long long)la.new_files, (long long)la.newer_files);
        else if (la.new_files + la.newer_files)
            fprintf(msg_out(), "This one does not know the last backup of %s there (%lld new, %lld changed since).\n", count_of(la.new_files + la.newer_files, "file", "files"),
                    (long long)la.new_files, (long long)la.newer_files);
        fprintf(msg_out(), "Bring in what it knows; no file on this PC or the drive changes:  brodalf-cli take-in %s %s\n", CATT("<database>"), sh_word(at ? at : label_of(cat, id)));
    }
    free(dc.path);
}

/* The other disk of a drive, plugged in beside it: by its folder. */
static int note_other_database_cb(void *ctx, const bd_other_disk *o)
{
    if (o->connected) note_database_at(ctx, o->media_id, o->last_root);
    return 0;
}

static void note_drive_database(bd_catalog *cat, int64_t id)
{
    note_database_at(cat, id, NULL);
    bd_list_other_disks(cat, id, note_other_database_cb, cat);
}

/* Connect a drive by its root. Nothing on it is read but its BRODALF.media
 * file and the names of the database copies beside it. */
/* A drive whose ID turned up on another disk: is it a clone? Its copies
 * count again once a check reads every copy on it. Said once a command for
 * each drive. */
static struct { int64_t id; int twice; } g_suspect_told[32];
static int g_n_suspect_told;
/* 1 while the drives plugged in are looked for: said after, once it is
 * known which of them are there twice. */
static int g_suspect_later;

/* A drive that looks hit by ransomware: what to do now, and the command that
 * makes it a drive of yours again. Once a command for each drive. how: 0 it
 * is used as plugged in; 1 its ID file is gone, and some of its copies are
 * there; 2 none of its copies is left (at: where its disk is). */
static int64_t g_told[32];
static int g_n_told;

/* Drives whose state was said already, with what to do. */
static int told(int64_t id)
{
    for (int i = 0; i < g_n_told; i++)
        if (g_told[i] == id) return 1;
    return 0;
}

static void told_add(int64_t id)
{
    if (id && !told(id) && g_n_told < (int)(sizeof(g_told) / sizeof(g_told[0]))) g_told[g_n_told++] = id;
}

static void hit_words(bd_catalog *cat, int64_t id, const char *at, int how, char *out, size_t cap)
{
    const char *label = label_of(cat, id);
    char name[700], folder[1100];
    snprintf(name, sizeof(name), "%s", sh_word(label));
    snprintf(folder, sizeof(folder), "%s", sh_word(at && at[0] ? at : "<its folder>"));
    int len = snprintf(out, cap, how == 2 ? "drive \"%s\" looks hit by ransomware: none of its copies is left, and other files are in their\n"
                                            "place. Its copies do not count, and nothing is written to it. Unplug it now, and plug in none of\n"
                                            "your other backup drives until this PC is clean. "
                                          : "drive \"%s\" looks hit by ransomware: other files or contents are where its copies were. Its\n"
                                            "copies do not count, and nothing is written to it. Unplug it now, and plug in none of your other\n"
                                            "backup drives until this PC is clean. ",
                       label);
    if (len < 0 || (size_t)len >= cap) return;
    if (how == 2)
        snprintf(out + len, cap - (size_t)len, CATF("Then plug it in and set it up\n"
                                                    "again as that drive, wiped; the next backup copies its files to it again:\n"
                                                    "  brodalf-cli drive <database> %s --wiped %s"), folder, name);
    else if (how == 1)
        snprintf(out + len, cap - (size_t)len, CATF("Then plug it in, write its drive ID file back, and check it;\n"
                                                    "the copies that are whole count again:\n"
                                                    "  brodalf-cli drive <database> %s --same %s\n"
                                                    "  brodalf-cli check <database> %s"), folder, name, folder);
    else
        snprintf(out + len, cap - (size_t)len, CATF("Then plug it in and check it; the copies that are whole count\n"
                                                    "again, and the next backup writes the others again:\n"
                                                    "  brodalf-cli check <database> %s"), folder);
}

static void note_hit(bd_catalog *cat, int64_t id, const char *at, int how)
{
    if (told(id)) return;
    told_add(id);
    if (g_json) return;
    char words[4000];
    hit_words(cat, id, at, how, words, sizeof(words));
    fprintf(msg_out(), "note: %s\n", words);
}

static void note_drive_suspect(bd_catalog *cat, int64_t id)
{
    if (g_suspect_later) return;
    if (bd_media_hit(cat, id)) {
        char *at = bd_media_place(cat, id);
        /* The check asked for reads it: no need to say so now. */
        if (!g_cmd || strcmp(g_cmd, "check") != 0) note_hit(cat, id, at, 0);
        free(at);
        return;
    }
    /* Again only when the other disk turned up since. */
    int twice = bd_media_twice_now(cat, id, NULL), known = -1;
    for (int i = 0; i < g_n_suspect_told; i++)
        if (g_suspect_told[i].id == id) known = i;
    if (known >= 0 && (!twice || g_suspect_told[known].twice)) return;
    char *first = NULL, *second = NULL;
    int why = bd_media_suspect(cat, id, &second, &first);
    char *now = why ? bd_media_place(cat, id) : NULL;
    if (known < 0 && g_n_suspect_told < (int)(sizeof(g_suspect_told) / sizeof(g_suspect_told[0]))) known = g_n_suspect_told++;
    if (known >= 0) {
        g_suspect_told[known].id = why ? id : 0;
        g_suspect_told[known].twice = twice;
    }
    const char *label = label_of(cat, id);
    char at[1100];
    snprintf(at, sizeof(at), "%s", sh_word(now ? now : "<drive folder>"));
    if (why == 1 && twice) {
        fprintf(msg_out(), CATF("note: drive \"%s\" is plugged in at two places at once: %s, where it was seen first, and %s.\n"
                                "One of the two disks is most likely a copy of the other, made by cloning it, and BRODALF cannot tell\n"
                                "which, so its copies do not count. To keep one of them as \"%s\", unplug the other, then run\n"
                                "  brodalf-cli check <database> <the folder you keep>\n"),
                label, first ? first : "?", second ? second : "?", label);
        fprintf(msg_out(), CATF("To keep both, make the copy a drive of its own:\n"
                                "  brodalf-cli drive <database> %s <another name> --new\n"
                                "Until then a restore looks for each file on both. Erase neither before that: each may have files the other lacks.\n"),
                sh_word(second ? second : "<its folder>"));
    } else if (why == 1)
        fprintf(msg_out(), CATF("note: drive \"%s\" was plugged in at two places at once, %s and %s: one of the two disks is\n"
                                "most likely a copy of the other, made by cloning it. Its copies do not count until a check reads every\n"
                                "copy on the one you keep as \"%s\". If that is the one at %s:\n"
                                "  brodalf-cli check <database> %s\n"
                                "If this one is the copy, make it a drive of its own:\n"
                                "  brodalf-cli drive <database> %s <another name> --new\n"),
                label, first ? first : "?", second ? second : "?", label, now ? now : "?", at, at);
    else if (why == 2)
        fprintf(msg_out(), CATF("note: drive \"%s\" is on a different disk than before: is it a copy made by cloning it, or the "
                                "same disk in another case? Its copies do not count until a check reads every copy on it:\n"
                                "  brodalf-cli check <database> %s\n"
                                "If you keep the other disk too, make this one a drive of its own:\n"
                                "  brodalf-cli drive <database> %s <another name> --new\n"
                                "Do not erase the other disk before that: it may have files that this one lacks.\n"),
                label, at, at);
    else if (why == 3)
        /* Critique 0.26.0, 36. */
        fprintf(msg_out(), CATF("note: files copied to drive \"%s\" last are not on it, and its newest copy of the database is from before\n"
                           "them: is it an older copy of the drive (cloned, or put back from an image)? Its copies do not count until a check reads every copy on it: brodalf-cli check <database> %s\n"),
                label, at);
    free(now);
    free(first);
    free(second);
}

/* connect_target: the drive could not be used because BitLocker keeps it
 * locked (the error says so, and which drive it most likely is). */
static int g_target_locked;
/* ... or because its drive ID file is damaged (set it up again). */
static int g_target_damaged;

/* ... or, when no drive ID was found there, what is there instead. */
enum { TARGET_NOT_THERE = 1, TARGET_A_NAME, TARGET_OURS_NO_ID, TARGET_OTHER_CATALOG, TARGET_PLAIN, TARGET_NO_SUCH_NAME };
static int g_target_kind;
static int64_t g_target_id; /* unidentified_at: the drive the disk is, 0 not told */
static char g_target_what[6000];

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
    int64_t id;
} seen_at;

static int seen_at_cb(void *ctx, const bd_media_info *m)
{
    seen_at *a = ctx;
    if (bd_same_name(m->label, a->label) && (!g_drive_id || m->media_id == g_drive_id)) {
        a->n++;
        a->id = m->media_id;
        snprintf(a->seen, sizeof(a->seen), "%s", m->last_root ? m->last_root : "");
    }
    return 0;
}

/* The same folder, however it was written: 1 when a and b name one. */
static int same_folder(const char *a, const char *b)
{
    if (!a || !b || !*a || !*b) return 0;
#ifdef _WIN32
    char fa[4096], fb[4096];
    if (!_fullpath(fa, a, sizeof(fa)) || !_fullpath(fb, b, sizeof(fb))) return 0;
    for (char *c = fa; *c; c++) if (*c == '/') *c = '\\';
    for (char *c = fb; *c; c++) if (*c == '/') *c = '\\';
    size_t na = strlen(fa), nb = strlen(fb);
    while (na > 3 && fa[na - 1] == '\\') fa[--na] = '\0';
    while (nb > 3 && fb[nb - 1] == '\\') fb[--nb] = '\0';
    return _stricmp(fa, fb) == 0;
#else
    char *fa = realpath(a, NULL), *fb = realpath(b, NULL);
    int same = fa && fb && strcmp(fa, fb) == 0;
    free(fa);
    free(fb);
    return same;
#endif
}

/* A backup drive of this database, not plugged in, last seen at folder:
 * the disk there now may be that drive wiped, or (on Linux) not mounted,
 * leaving its empty mount point (critique 0.21.0, 16). */
typedef struct { const char *folder; char label[256]; int n; int64_t id; } seen_here;

static int seen_here_cb(void *ctx, const bd_media_info *m)
{
    seen_here *h = ctx;
    if (m->secondary || m->lost_ms || m->connected) return 0;
    /* Its disk may be there now, at another place than its own. */
    if (!same_folder(m->maybe_at && m->maybe_at[0] ? m->maybe_at : m->last_root, h->folder)) return 0;
    if (!h->n++) {
        snprintf(h->label, sizeof(h->label), "%s", m->label);
        h->id = m->media_id;
    }
    return 0;
}

/* Its BRODALF folder was moved or renamed: where it is, and where it belongs.
 * out: NOTE_CAP characters. */
#define NOTE_CAP 4200
static int moved_note_cb(void *ctx, const bd_media_info *m)
{
    char *out = ctx;
    out[0] = '\0';
    if (m->moved)
        snprintf(out, NOTE_CAP, "\"%s\" cannot be used: its BRODALF folder was moved or renamed, and is\n"
                                "  %s\n"
                                "now. Put it back to\n"
                                "  %s\n"
                                "and the drive is known again, with all its copies; until then they do not count", m->label, m->moved_from, m->moved_to);
    return 1;
}

static int tell_moved_cb(void *ctx, const bd_media_info *m)
{
    (void)ctx;
    char words[NOTE_CAP];
    moved_note_cb(words, m);
    if (words[0] && !m->lost_ms) fprintf(msg_out(), "note: drive %s\n", words);
    return 0;
}

/* folder is path, or a folder above it. */
static int leads_to(const char *folder, const char *path)
{
    size_t n = strlen(folder);
    while (n > 1 && (folder[n - 1] == '/' || folder[n - 1] == '\\')) n--;
    char *head = strlen(path) >= n ? malloc(n + 1) : NULL;
    if (head) {
        memcpy(head, path, n);
        head[n] = '\0';
    }
    int is = head && (!path[n] || path[n] == '/' || path[n] == '\\') && same_folder(head, folder);
    free(head);
    return is;
}

/* The folder named is the BRODALF folder of a drive that was moved, or is in
 * it, or holds it other than at its top. */
typedef struct { const char *folder; char words[NOTE_CAP]; } near_moved;

static int near_moved_cb(void *ctx, const bd_media_info *m)
{
    near_moved *n = ctx;
    if (!m->moved || !(leads_to(m->moved_from, n->folder) || leads_to(n->folder, m->moved_from))) return 0;
    moved_note_cb(n->words, m);
    return 1;
}

static int unidentified_at(bd_catalog *cat, const char *root, const char *name);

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
        bd_list_media_light(cat, seen_at_cb, &a);
        if (a.n > 1) {
            g_target_kind = TARGET_A_NAME;
            snprintf(g_target_what, sizeof(g_target_what),
                     "%d drives are named \"%s\": give the folder the one you mean is plugged in at, or --id ID with\n"
                     "the name (drives shows their IDs); nothing was done", a.n, target);
        } else if (a.n) {
            /* A drive's name, and it is not where it was last seen
             * (connect_target tried there): try again once it is. */
            g_target_kind = TARGET_NOT_THERE;
            snprintf(g_target_what, sizeof(g_target_what),
                     "\"%s\" is not plugged in%s%s%s: plug it in, or give the folder it is plugged in at; nothing was done",
                     target, a.seen[0] ? " where it was last seen (" : "", a.seen, a.seen[0] ? ")" : "");
        } else if (!strchr(target, '/') && !strchr(target, '\\') && !strchr(target, ':')) {
            /* No folder and no drive by that name, and it is not written
             * as a folder: most likely a name mistyped, a mistake to put
             * right, not a drive to wait for (critique 0.21.0, 17). */
            char close_name[256];
            drive_name_near(cat, target, close_name, sizeof(close_name));
            g_target_kind = TARGET_NO_SUCH_NAME;
            if (close_name[0])
                snprintf(g_target_what, sizeof(g_target_what),
                         "no drive is called \"%s\" and there is no folder %s (did you mean \"%s\"?); nothing was done",
                         target, target, close_name);
            else
                snprintf(g_target_what, sizeof(g_target_what),
                         "no drive is called \"%s\" and there is no folder %s (drives lists the drives); nothing was done",
                         target, target);
        } else {
            g_target_kind = TARGET_NOT_THERE;
            snprintf(g_target_what, sizeof(g_target_what), "%s is not there: nothing was done (is the drive plugged in?)", target);
        }
        return;
    }
    if (unidentified_at(cat, target, NULL)) return;
    /* This database's folder, renamed or moved on that disk; or that folder
     * itself, or one it is in. */
    bd_media_note_wiped(cat);
    near_moved nm = {target, ""};
    bd_list_media_light(cat, near_moved_cb, &nm);
    if (nm.words[0]) {
        g_target_kind = TARGET_OURS_NO_ID;
        snprintf(g_target_what, sizeof(g_target_what), "%s. Nothing was done", nm.words);
        return;
    }
    bd_moved_folder mv;
    seen_here first;
    memset(&first, 0, sizeof(first));
    first.folder = target;
    bd_list_media_light(cat, seen_here_cb, &first);
    char *there = first.n == 1 ? bd_media_find_any(cat, first.id, target) : NULL;
    if (bd_media_moved_folder(cat, target, 0, &mv) || (first.n == 1 && !there && bd_media_moved_folder(cat, target, first.id, &mv))) {
        free(there);
        g_target_kind = TARGET_OURS_NO_ID;
        g_target_id = mv.media_id;
        moved_words(cat, target, &mv, "nothing was done", g_target_what, sizeof(g_target_what));
        return;
    }
    free(there);
    other_copies o = {bd_catalog_uuid(cat), 0};
    bd_find_catalog_copies(target, other_copy_cb, &o);
    if (o.other) {
        g_target_kind = TARGET_OTHER_CATALOG;
        snprintf(g_target_what, sizeof(g_target_what),
                 "%s is a backup drive of another database, not of this one; nothing was done", target);
        return;
    }
    g_target_kind = TARGET_PLAIN;
    seen_here h;
    memset(&h, 0, sizeof(h));
    h.folder = target;
    bd_list_media_light(cat, seen_here_cb, &h);
    /* Plugged in elsewhere, it was not wiped (critique 0.23.0, U01). */
    char *elsewhere = h.n == 1 ? bd_media_find_any(cat, h.id, target) : NULL;
    if (elsewhere) {
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s is not a backup drive of this database; nothing was done. (Drive \"%s\", last seen there, is\n"
                      "plugged in at %s.) To make this one a drive:  brodalf-cli drive <database> %s <name>"),
                 target, h.label, elsewhere, sh_word(target));
        free(elsewhere);
        return;
    }
    if (h.n == 1) {
        /* First whether it is plugged in at all: the empty folder it is
         * mounted at stays while it is not, and is not the drive wiped
         * (critique 0.26.0, 35). */
        char differs[900];
        if (bd_media_setup_again_check(cat, h.id, target, 1, differs, sizeof(differs)) == 2) {
            snprintf(g_target_what, sizeof(g_target_what),
                     CATF("%s is not a backup drive of this database, but drive \"%s\" was last seen there; nothing was done.\n"
                          "The disk there now is not \"%s\": %s.\n"
                          "Plug \"%s\" in (or mount it there) and try again. If the disk is another one, make it a new\n"
                          "drive:  brodalf-cli drive <database> %s <name> --new"),
                     target, h.label, h.label, differs, h.label, sh_word(target));
            return;
        }
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s is not a backup drive of this database, but drive \"%s\" was last seen there; nothing was done.\n"
                      "Is \"%s\" plugged in (and mounted there)? If not, plug it in and try again. Only if the disk there is\n"
                      "\"%s\", wiped or reformatted, set it up again as that drive (its old copies are marked missing and\n"
                      "backed up again):  brodalf-cli drive <database> %s --wiped \"%s\"\n"
                      "If the disk is another one, make it a new drive:  brodalf-cli drive <database> %s <name> --new"),
                 target, h.label, h.label, h.label, sh_word(target), h.label, sh_word(target));
        return;
    }
    /* A folder that cannot be a drive is not offered as one (full pass
     * 0.23.0, U59). */
    if (bd_drive_root_check(cat, target) != BD_OK) {
        snprintf(g_target_what, sizeof(g_target_what), "%s is not a backup drive of this database, and cannot be one: %s",
                 target, bd_catalog_error(cat));
        return;
    }
    snprintf(g_target_what, sizeof(g_target_what),
             CATF("%s is not a backup drive of this database; nothing was done. To make it one:  brodalf-cli drive <database> %s <name>"),
             target, sh_word(target));
}

/* A folder in BRODALF's folder on a drive that goes by another name there. */
static int renamed_line_cb(void *ctx, int64_t media_id, const char *was, const char *is, int64_t n)
{
    (void)ctx;
    (void)media_id;
    printf("  renamed:       the folder \"%s\" is called \"%s\" there now, with %s in it:\n"
           "                 give it its old name back (or move what is in it back to the old folder, if that is\n"
           "                 there again), and %s again\n",
           was, is, count_of(n, "copy", "copies"), n == 1 ? "it counts" : "they count");
    return 0;
}

typedef struct { bd_catalog *cat; const char *label; } renamed_of;

static int renamed_say_cb(void *ctx, int64_t media_id, const char *was, const char *is, int64_t n)
{
    const renamed_of *r = ctx;
    (void)media_id;
    printf("on \"%s\" the folder \"%s\" is called \"%s\" now, with %s in it: give it its old name\n"
           "back (or move what is in it back to the old folder, if that is there again), and %s again\n",
           r->label, was, is, count_of(n, "copy", "copies"), n == 1 ? "it counts" : "they count");
    return 0;
}

static int renamed_drive_cb(void *ctx, const bd_media_info *m)
{
    renamed_of *r = ctx;
    r->label = m->label;
    if (!m->lost_ms) bd_list_renamed_inside(r->cat, m->media_id, renamed_say_cb, r);
    return 0;
}

/* What follows the error when the drive named could not be used. */
static const char *target_refused_tail(void)
{
    if (g_target_locked) return "; nothing was done";
    if (g_target_damaged)
        return CATT("; nothing was done. If it is a drive of this database with its copies still on it, set it up again"
               " with  brodalf-cli drive <database> <that folder> --same NAME");
    return ": nothing was done (is the drive plugged in?)";
}

static void tell_drive_needs_check(bd_catalog *cat, int64_t id, const char *target);
static void tell_drive_does_not_count(bd_catalog *cat, int64_t id);

/* root holds this database's BRODALF folder, but no drive ID file that
 * reads (none; damaged; a folder or link in its place; naming another
 * database): said with the command that puts it right, for the drive
 * named (name; NULL: the one last seen at root, or NAME), and refused as a
 * mistake to put right, not a drive to wait for (critique 0.23.0, U47,
 * U158, U159, U177). 1 if so (g_target_what and g_target_kind set). */
static int unidentified_at(bd_catalog *cat, const char *root, const char *name)
{
    int damaged = bd_media_id_damaged(cat, root) == 1;
    if (!damaged) {
        char *f = catalog_folder(cat, root);
        int ours = f && is_folder(f);
        free(f);
        int64_t at = 0;
        if (!ours || bd_media_at(cat, root, &at) != 0) return 0;
    }
    /* Which drive it is, and what is left of its copies there. */
    bd_unnamed_drive u;
    bd_media_unnamed(cat, root, &u);
    g_target_id = u.media_id;
    char named[300] = "NAME";
    if (u.media_id) snprintf(named, sizeof(named), "\"%s\"", label_of(cat, u.media_id));
    else if (name) snprintf(named, sizeof(named), "\"%s\"", name);
    g_target_kind = TARGET_OURS_NO_ID;
    if (u.media_id && u.hit) {
        int len = snprintf(g_target_what, sizeof(g_target_what),
                           "%s holds this database's BRODALF folder, but no drive ID file that reads; nothing was done.\n", root);
        if (len > 0 && (size_t)len + 1 < sizeof(g_target_what)) {
            hit_words(cat, u.media_id, root, u.none_left ? 2 : 1, g_target_what + len, sizeof(g_target_what) - (size_t)len);
            g_target_what[len] = 'D';
        }
        return 1;
    }
    if (u.media_id && u.none_left) {
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s holds this database's BRODALF folder, but %s drive ID file, and none of the copies of\n"
                      "%s in it; nothing was done. If the disk is that drive, set it up again as wiped (its old copies are\n"
                      "marked missing, and the next backup copies those files to it again):\n"
                      "  brodalf-cli drive <database> %s --wiped %s\n"
                      "If it is another disk, make it a new drive:  brodalf-cli drive <database> %s <name> --new"),
                 root, damaged ? "a damaged" : "no", named, sh_word(root), named, sh_word(root));
        return 1;
    }
    int backed_up = 0;
    char *f = catalog_folder(cat, root);
    if (f) bd_find_catalog_copies(f, found_copy_cb, &backed_up);
    free(f);
    if (damaged)
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s holds this database's BRODALF folder, but its drive ID file is damaged (or a folder or link has\n"
                      "its name), so it cannot be told which drive it is; nothing was done. If it is %s%s with its copies\n"
                      "still on it, what is in the way is moved aside (kept, as BRODALF.media.damaged) and the ID file written\n"
                      "back:  brodalf-cli drive <database> %s --same %s"),
                 root, strcmp(named, "NAME") ? "the drive " : "a drive of this database", strcmp(named, "NAME") ? named : "",
                 sh_word(root), named);
    else if (backed_up || strcmp(named, "NAME") != 0)
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s holds this database's BRODALF folder%s, but no drive ID file, so it cannot be told which drive\n"
                      "it is; nothing was done. Set it up again as the drive it is, its copies still on it:\n"
                      "  brodalf-cli drive <database> %s --same %s"),
                 root, backed_up ? ", with copies of the database" : "", sh_word(root), named);
    else
        snprintf(g_target_what, sizeof(g_target_what),
                 CATF("%s holds this database's BRODALF folder but no drive ID file, so it cannot be told which drive it is;\n"
                      "nothing was done. Set it up again with  brodalf-cli drive <database> %s <name>  and --same NAME if it is\n"
                      "that drive with its copies still on it, or --new to set it up as a new drive"),
                 root, sh_word(root));
    return 1;
}

/* The drive need suggests is not connected, but the folder it was last
 * seen at holds this database's BRODALF folder with no drive ID file that
 * reads: plugged in, not usable until that is put right (fix check 0.24.0,
 * U158). The words that say how, or NULL. */
static const char *plugged_unusable(bd_catalog *cat, const bd_risk_help *h)
{
    if (h->connected || !h->label) return NULL;
    seen_at a;
    memset(&a, 0, sizeof(a));
    a.label = h->label;
    bd_list_media_light(cat, seen_at_cb, &a);
    if (a.n != 1 || !a.seen[0] || !path_exists(a.seen)) return NULL;
    int kind = g_target_kind;
    int yes = unidentified_at(cat, a.seen, h->label);
    g_target_kind = kind;
    return yes ? g_target_what : NULL;
}

/* Folders holding this database's BRODALF folder, plugged in, whose drive
 * cannot be told (no ID file that reads): said, and a backup ends with 2. */
static int g_plug_unidentified;

/* A drive that is plugged in where it was, but whose drive ID file is gone
 * or damaged, so it looks unplugged: 1 gone, 2 damaged, 0 neither. */
static int drive_without_id(bd_catalog *cat, const bd_media_info *m)
{
    if (!cat || m->connected || m->lost_ms || !m->last_root || !m->last_root[0] ||
        !path_exists(m->last_root))
        return 0;
    int kind = g_target_kind, yes = unidentified_at(cat, m->last_root, m->label);
    g_target_kind = kind;
    /* The disk there now may be another drive's: the place says nothing. */
    if (yes && g_target_id != m->media_id) yes = 0;
    return !yes ? 0 : bd_media_id_damaged(cat, m->last_root) == 1 ? 2 : 1;
}

/* Connected as the drive asked for: what to say of it. */
static void connected_target(bd_catalog *cat, int64_t id, const char *root)
{
    g_target_locked = g_target_damaged = g_target_kind = 0;
    note_drive_database(cat, id);
    note_drive_suspect(cat, id);
    tell_drive_needs_check(cat, id, root);
    tell_drive_does_not_count(cat, id);
}

/* 1: the command gets files or knowledge from the drives it is given (restore,
 * take-in), so one set up again since is used with its old folder. */
static int g_from_older;

/* The name a drive's folder from before it was set up again goes by as a drive
 * of its own. */
static const char *older_label(bd_catalog *cat, int64_t was, char *label, size_t cap)
{
    char name[256];
    snprintf(name, sizeof(name), "%.200s", label_of(cat, was));
    snprintf(label, cap, "%s, older copies", name);
    for (int k = 2; k < 100 && bd_media_named(cat, label, 0); k++) snprintf(label, cap, "%s, older copies (%d)", name, k);
    return label;
}

/* Such a folder is plugged in, and its copies count for nothing: said, once a
 * command, with the way to have them count. */
static void older_note_cb(void *ctx, int64_t id, const char *root)
{
    bd_catalog *cat = ctx;
    char label[300], name[256];
    snprintf(name, sizeof(name), "%.200s", label_of(cat, id));
    fprintf(msg_out(), CATF("note: %s holds the BRODALF folder of \"%s\" from before it was set up again, so that disk was not\n"
                            "wiped: another one is \"%s\" now. The copies in it are not lost, but do not count. To have them count, make\n"
                            "it a drive of its own:\n"
                            "  brodalf-cli drive <database> %s %s --new\n"),
            root, name, name, sh_word(root), sh_word(older_label(cat, id, label, sizeof(label))));
}

static void older_note(bd_catalog *cat)
{
    static int told_once;
    if (told_once || g_json || g_from_older) return;
    told_once = 1;
    bd_media_older_folders(cat, older_note_cb, cat);
}

/* The folder at target holds the copies of a drive from before it was set up
 * again: a drive of its own from now on. */
static bd_status older_copies(bd_catalog *cat, const char *target, int64_t *id)
{
    int64_t was = 0, held = 0;
    char label[300], name[256];
    bd_media_at(cat, target, &was);
    if (!was) return BD_ERR_EXISTS;
    snprintf(name, sizeof(name), "%.200s", label_of(cat, was));
    older_label(cat, was, label, sizeof(label));
    bd_status s = bd_media_split(cat, target, label, id, &held);
    if (s == BD_OK && *id == was)
        fprintf(msg_out(), "%s is \"%s\" again, as it was before it was set up again: %s in it. The disk it was set up on since\n"
                           "is kept on record as another disk of it\n", target, name, count_of(held, "copy is", "copies are"));
    else if (s == BD_OK)
        fprintf(msg_out(), "%s holds the BRODALF folder of \"%s\" from before it was set up again: %s in it count again now, as those\n"
                           "of the drive \"%s\"\n", target, name, count_of(held, "copy", "copies"), label);
    return s;
}

static bd_status connect_target(bd_catalog *cat, const char *target, int64_t *id)
{
    /* A drive's name works wherever the folder it was last seen at is
     * there (UX review 0.19.0, 37). */
    seen_at a;
    memset(&a, 0, sizeof(a));
    if (!path_exists(target)) {
        a.label = target;
        bd_list_media_light(cat, seen_at_cb, &a);
    }
    if (a.n == 1) {
        bd_status s = BD_ERR_NOT_FOUND;
        int there = a.seen[0] && path_exists(a.seen);
        if (there) {
            s = bd_media_connect(cat, a.seen, id, log_line, NULL);
            if (s == BD_OK && *id == a.id) {
                connected_target(cat, *id, a.seen);
                return s;
            }
            /* Plugged in where it was, its ID file gone or damaged
             * (critique 0.23.0, U47). */
            if (s != BD_OK && !bd_media_locked(cat, a.seen, NULL) && unidentified_at(cat, a.seen, target)) {
                g_target_locked = g_target_damaged = 0;
                return BD_ERR_NOT_FOUND;
            }
            /* There with this database's folder renamed (fix check 0.24.0,
             * U161): said as for the folder. */
            bd_moved_folder mv;
            if (s != BD_OK && !bd_media_locked(cat, a.seen, NULL) &&
                bd_media_moved_folder(cat, a.seen, 0, &mv)) {
                g_target_locked = g_target_damaged = 0;
                target_classify(cat, a.seen);
                return BD_ERR_NOT_FOUND;
            }
            /* There with no drive ID of this database at all, and the drive
             * not plugged in anywhere else: most likely that drive wiped (or
             * not mounted), said as for the folder, with --wiped (critique
             * 0.25.0, 20). */
            char *also = s == BD_ERR_NOT_FOUND ? bd_media_find_any(cat, a.id, a.seen) : NULL;
            int64_t here_id = 0;
            if (s == BD_ERR_NOT_FOUND && !also && !bd_media_locked(cat, a.seen, NULL) && bd_media_at(cat, a.seen, &here_id) == 0) {
                g_target_locked = g_target_damaged = 0;
                target_classify(cat, a.seen);
                if (g_target_kind == TARGET_PLAIN) return BD_ERR_NOT_FOUND;
            }
            free(also);
        }
        /* Not where it was last seen: where a drive may be plugged in now,
         * as --plugged looks (critique 0.23.0, U105). */
        char *now = bd_media_find_any(cat, a.id, a.seen[0] ? a.seen : NULL);
        if (now) {
            int64_t got = 0;
            bd_status t = bd_media_connect(cat, now, &got, log_line, NULL);
            if (t == BD_OK && got == a.id) {
                *id = got;
                fprintf(msg_out(), "\"%s\" is not at %s, where it was last, but at %s: using it there\n", target,
                        a.seen[0] ? a.seen : "(unknown)", now);
                free(now);
                connected_target(cat, *id, a.seen);
                return BD_OK;
            }
            free(now);
        }
        if (!there) goto by_folder;
        g_target_locked = g_target_damaged = 0;
        g_target_kind = TARGET_NOT_THERE;
        if (s == BD_OK)
            snprintf(g_target_what, sizeof(g_target_what),
                     "\"%s\" is not plugged in where it was last seen (%s): \"%s\" is there. Plug it in, or give the\n"
                     "folder it is plugged in at; nothing was done", target, a.seen, label_of(cat, *id));
        else
        {
            /* Its own "nothing was done" once (critique 0.26.0, 44). */
            char why[1200];
            snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
            static const char tail[] = "; nothing was done";
            size_t wl = strlen(why), tl = sizeof(tail) - 1;
            if (wl > tl && strcmp(why + wl - tl, tail) == 0) why[wl - tl] = '\0';
            snprintf(g_target_what, sizeof(g_target_what),
                     "\"%s\" is not plugged in where it was last seen (%s): %s; nothing was done", target, a.seen, why);
        }
        return BD_ERR_NOT_FOUND;
    }
by_folder:;
    /* Two folders of one drive named: which is the drive's is told as ever. */
    if (!g_suspect_later) bd_media_stay(cat, 0);
    bd_status s = bd_media_connect(cat, target, id, log_line, NULL);
    /* The folder of a drive from before it was set up again, named to get
     * something back from it. */
    if (s == BD_ERR_EXISTS && g_from_older && bd_media_id_old(cat, target)) s = older_copies(cat, target, id);
    if (s == BD_OK && !g_suspect_later) bd_media_stay(cat, *id); /* named, not found */
    g_target_locked = s != BD_OK && bd_media_locked(cat, target, NULL);
    g_target_damaged = s != BD_OK && !g_target_locked && bd_media_id_damaged(cat, target) == 1;
    g_target_kind = 0;
    /* This database's folder with no ID that reads: the command that puts
     * it right, with the real folder (critique 0.23.0, U47, U159, U177). */
    if (s != BD_OK && !g_target_locked && path_exists(target) && unidentified_at(cat, target, NULL)) {
        g_target_damaged = 0;
        return BD_ERR_NOT_FOUND;
    }
    if (s == BD_ERR_NOT_FOUND && !g_target_locked && !g_target_damaged) target_classify(cat, target);
    if (s == BD_OK) note_drive_database(cat, *id);
    if (s == BD_OK) note_drive_suspect(cat, *id);
    if (s == BD_OK) tell_drive_needs_check(cat, *id, target);
    if (s == BD_OK) tell_drive_does_not_count(cat, *id);
    return s;
}

static int connect_drives_ids(bd_catalog *cat, int argc, char **argv, int64_t *ids, int cap, int *n);

static int connect_drives(bd_catalog *cat, int argc, char **argv)
{
    return connect_drives_ids(cat, argc, argv, NULL, 0, NULL);
}

/* The drives given with --drive, each id in ids (up to cap; *n of them).
 * 0, or the exit code: 4 for a drive that is not plugged in, as every
 * command gives it (critique 0.25.0, 52), 1 for a mistake. */
static int connect_drives_ids(bd_catalog *cat, int argc, char **argv, int64_t *ids, int cap, int *n)
{
    for (int i = 0; i + 1 < argc; i++) {
        if (strcmp(argv[i], "--drive") != 0) continue;
        int64_t id;
        bd_status cs = connect_target(cat, argv[i + 1], &id);
        if (cs != BD_OK) {
            int later = cs == BD_ERR_NOT_FOUND && (g_target_kind ? g_target_kind == TARGET_NOT_THERE : 1);
            fprintf(stderr, "brodalf: %s\n", g_target_kind ? g_target_what : bd_catalog_error(cat));
            if (!g_target_kind && bd_media_id_damaged(cat, argv[i + 1]) == 1) {
                later = 0;
                fprintf(stderr, holds_db_copies(cat, argv[i + 1])
                                    ? CATF("To set it up again: brodalf-cli drive <database> %s <name> --same NAME if it is that\n"
                                "drive with its copies still on it (they keep counting), or --wiped NAME if it is that drive\n"
                                "wiped (its copies are marked missing).\n")
                                    : CATF("To set it up again: brodalf-cli drive <database> %s <name> --new, --same NAME if it is that\n"
                                "drive with its copies still on it (they keep counting), or --wiped NAME if it is that drive\n"
                                "wiped (its copies are marked missing).\n"), sh_word(argv[i + 1]));
            }
            g_target_kind = 0;
            if (later) {
                fail_kind("not_available");
                return 4;
            }
            return 1;
        }
        fprintf(msg_out(), "connected %s as \"%s\"\n", argv[i + 1], label_of(cat, id));
        if (ids && n && *n < cap) ids[(*n)++] = id;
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
    if (m->connected && d->n < 64) d->ids[d->n++] = m->media_id;
    return 0;
}

static int copy_db_to_drives(bd_catalog *cat, const char *with, int *copied)
{
    drive_ids d;
    d.n = 0;
    *copied = 0;
    bd_list_media_light(cat, connected_drive_id_cb, &d);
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

/* The drives and places not plugged in now, and not marked lost or broken,
 * by name into out ("\"Red\", \"Vault\""): their copies of the database
 * keep the keys they had until their next backup (full pass 0.23.0, U109).
 * How many. */
typedef struct { char *out; size_t cap; int n; } not_plugged_ctx;

static int not_plugged_cb(void *ctx, const bd_media_info *m)
{
    not_plugged_ctx *u = ctx;
    if (m->connected || m->lost_ms) return 0;
    size_t len = strlen(u->out);
    if (u->n < 10) snprintf(u->out + len, u->cap - len, "%s\"%s\"", u->n ? ", " : "", m->label);
    else if (u->n == 10) snprintf(u->out + len, u->cap - len, " and more (drives lists them)");
    u->n++;
    return 0;
}

static int plain_drive_cb(void *ctx, const bd_media_info *m)
{
    not_plugged_ctx *u = ctx;
    if (m->encrypted || m->lost_ms) return 0;
    size_t len = strlen(u->out);
    if (u->n < 10)
        snprintf(u->out + len, u->cap - len, "%s\"%s\"%s", u->n ? ", " : "", m->label, m->secondary ? " (extra place)" : "");
    else if (u->n == 10) snprintf(u->out + len, u->cap - len, " and more (drives lists them)");
    u->n++;
    return 0;
}

/* The drives and places that are not encrypted, by name, as above. */
static int plain_drive_names(bd_catalog *cat, char *out, size_t cap)
{
    not_plugged_ctx u = {out, cap, 0};
    out[0] = '\0';
    bd_list_media_light(cat, plain_drive_cb, &u);
    return u.n;
}

/* The same as a JSON array of names, for encrypt-database off --json
 * (critique 0.25.0, 56). */
static int plain_drive_json_cb(void *ctx, const bd_media_info *m)
{
    (void)ctx;
    if (m->encrypted || m->lost_ms) return 0;
    J_OBJ(NULL);
    j_str("drive", m->label);
    j_bool("extra_place", m->secondary);
    J_END();
    return 0;
}

/* The drives and places where what is encrypted opens only with an earlier
 * passphrase (bd_media_opens_with_earlier): until their next backup that one
 * is the only way in, should this computer be lost (critique 0.26.0, 23). */
typedef struct { not_plugged_ctx u; bd_catalog *cat; int json; } earlier_pass;

static int earlier_pass_cb(void *ctx, const bd_media_info *m)
{
    earlier_pass *e = ctx;
    if (m->lost_ms || !bd_media_opens_with_earlier(e->cat, m->media_id, 0)) return 0;
    if (e->json) {
        J_OBJ(NULL);
        j_str("drive", m->label);
        j_bool("extra_place", m->secondary);
        J_END();
        return 0;
    }
    size_t len = strlen(e->u.out);
    if (e->u.n < 10) snprintf(e->u.out + len, e->u.cap - len, "%s\"%s\"", e->u.n ? ", " : "", m->label);
    else if (e->u.n == 10) snprintf(e->u.out + len, e->u.cap - len, " and more (drives lists them)");
    e->u.n++;
    return 0;
}

/* Says so, naming each; in JSON as an array. How many. */
static int say_earlier_pass(bd_catalog *cat)
{
    char names[1200] = "";
    earlier_pass e = {{names, sizeof(names), 0}, cat, g_json};
    if (g_json) J_ARR("drives_open_with_earlier_passphrase");
    bd_list_media_light(cat, earlier_pass_cb, &e);
    if (g_json) J_END_ARR();
    if (e.u.n)
        fprintf(msg_out(), "note: %s: what is encrypted there opens only with the earlier passphrase until %s next backup.\n"
                           "Keep both passphrases until then: with this computer lost, the new one does not open %s.\n",
                names, e.u.n == 1 ? "its" : "their", e.u.n == 1 ? "that drive" : "those drives");
    return e.u.n;
}

static int not_plugged_names(bd_catalog *cat, char *out, size_t cap)
{
    not_plugged_ctx u = {out, cap, 0};
    out[0] = '\0';
    bd_list_media_light(cat, not_plugged_cb, &u);
    return u.n;
}

/* star, encrypt-folder and the like given a path the database does not
 * have: a typo is likelier than a file the scan has not seen yet. */
static int refuse_no_such_path(bd_catalog *cat, const char *rel, const char *root)
{
    char m[1500];
    const char *base = strrchr(rel, '/');
    snprintf(m, sizeof(m),
             "there is no \"%s\" in %s in the database: check the spelling (search %s \"%s\" finds it by name),\n"
             "or if it is new, scan first",
             rel, root, CATT("<database>"), base ? base + 1 : rel);
    return refuse(cat, m);
}

/* Where a sheet with a recovery key on it would give the key away: inside
 * a backup root, where the next backup copies it to the drives for good,
 * or on a backup drive or extra place, where whoever has the drive reads
 * it (full pass 0.23.0, U35). 1 a root, 2 a drive, 3 an extra place, with
 * the question in q; 0 none. */
static int sheet_gives_key_away(bd_catalog *cat, const char *sheet, char *q, size_t cap)
{
    /* As the file it names: a relative path, a link or another drive
     * letter on the way, and the extra places too (critique 0.25.0, 2). */
    char *what = NULL;
    int risk = bd_key_sheet_risk(cat, sheet, &what);
    if (risk == 1)
        snprintf(q, cap, "%s is inside the backup root %s. The next backup would copy the sheet, recovery key and all, to your "
                         "drives, and a drive that is not encrypted keeps it as a plain file for good. Save it there anyway?",
                 sheet, what);
    else if (risk == 2)
        snprintf(q, cap, "%s is on the backup drive \"%s\": anyone who has the drive could read the recovery key on the sheet and "
                         "open your encrypted backups. Save it there anyway?", sheet, what);
    else if (risk == 3)
        snprintf(q, cap, "%s is in the extra place \"%s\": anyone who can open that folder could read the recovery key on the "
                         "sheet and open your encrypted backups. Save it there anyway?", sheet, what);
    free(what);
    return risk;
}

/* A recovery key just made, said: a first key has no old one to keep (UX
 * review 0.20.0, 3). */
static void say_new_recovery_key(const char *key, int first_key)
{
    if (first_key)
        printf("recovery key: %s\nKeep it somewhere safe, away from the drives and the PC.\n", key);
    else
        printf("recovery key: %s\nKeep it somewhere safe, away from the drives and the PC. New copies of the database open only "
               "with this key; copies saved on your drives before now still open with the old one, so keep the old "
               "sheet until every drive has had a backup since. Your files are encrypted with one key that does not "
               "change, and those copies hold it, so whoever has one of them and the old recovery key can read your "
               "encrypted copies, those made from now on too.\n", key);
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
    /* Files a skip rule leaves out are not deleted (critique 0.25.0, 39). */
    char held[200];
    int64_t del = li->deleted - li->left_out;
    if (li->left_out)
        snprintf(held, sizeof(held), "%lld older version%s, %lld deleted file%s and %lld file%s left out by a skip rule",
                 (long long)li->old_versions, li->old_versions == 1 ? "" : "s", (long long)del, del == 1 ? "" : "s",
                 (long long)li->left_out, li->left_out == 1 ? "" : "s");
    else
        snprintf(held, sizeof(held), "%lld older version%s and %lld deleted file%s", (long long)li->old_versions,
                 li->old_versions == 1 ? "" : "s", (long long)li->deleted, li->deleted == 1 ? "" : "s");
    snprintf(out, cap, "It also holds %s. A backup copies only the current versions\n"
                       "of files still in their folders, so these are never backed up again: without it, each has one copy\n"
                       "fewer; %lld %s then short of the %s you want, and %lld %s no copy left that counts. %s%s",
             held,
             (long long)shrt, shrt == 1 ? "is" : "are", count_of(li->copies_wanted, "copy", "copies"), (long long)none, none == 1 ? "has" : "have",
             in.n ? "What is left of them is on: " : "No other drive that counts holds any of them (drives says which do not count).",
             names);
    if (in.n && strlen(out) + 2 < cap) strcat(out, ".");
}

/* Ctrl+C, and on POSIX a stop asked (SIGTERM) or the terminal closed
 * (SIGHUP): the running job stops between files and what it finished is
 * saved. With no catalog open there is nothing to save, so the stop is
 * done the usual way. */
static void on_interrupt(int sig)
{
    g_stop_asked = 1;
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
    if (type == CTRL_C_EVENT) g_stop_asked = 1;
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
static int stopped_more(bd_catalog *cat, const char *what, const char *more)
{
    clear_progress();
    if (database_away(cat)) return 4;
    set_cat(NULL);
    if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
    forget_cut(cat);
    fail_kind("stopped");
    fprintf(msg_out(), "%s stopped; what it finished is kept%s\n", what, more);
    close_cat(cat);
    return 3;
}

static int stopped(bd_catalog *cat, const char *what)
{
    return stopped_more(cat, what, "");
}

/* A backup stopped (Ctrl+C): how far it got on each drive, before the
 * line that says it stopped (critique 0.23.0, U83). */
static void say_backup_stopped(bd_catalog *cat, const int64_t *ids, int n, const bd_backup_stats *bs,
                               const bd_backup_preview_info *pv)
{
    clear_progress();
    for (int i = 0; i < n; i++) {
        int64_t to_copy = pv[i].files_to_copy, done = bs[i].files_copied;
        if (to_copy < done) to_copy = done;
        int64_t left = to_copy - done - bs[i].files_already_there;
        if (left < 0) left = 0;
        if (n > 1)
            fprintf(msg_out(), "\"%s\": %lld of %lld file%s copied before the stop, %lld not copied yet\n", label_of(cat, ids[i]),
                    (long long)done, (long long)to_copy, to_copy == 1 ? "" : "s", (long long)left);
        else
            fprintf(msg_out(), "%lld of %lld file%s copied before the stop, %lld not copied yet\n", (long long)done, (long long)to_copy,
                    to_copy == 1 ? "" : "s", (long long)left);
    }
}

static int connect_plugged_as(bd_catalog *cat, int64_t *ids, int cap, int quiet);
/* drive ... --not-for-backups: the disk at root is none of the drives that it looks like,
 * and is not asked about again. */
static int not_for_backups(bd_catalog *cat, const char *root)
{
    int64_t id = 0, up[64];
    if (!is_folder(root)) return refuse(cat, "there is no such folder: give the one that the disk is plugged in at");
    connect_plugged_as(cat, up, 64, 1);
    if (bd_media_at(cat, root, &id) != 0) return refuse(cat, "the disk there is a drive of this database (drives lists them); nothing was changed");
    int sure = bd_media_match_disk(cat, root, &id) == BD_OK && id;
    int n = bd_media_another_disk(cat, root, 0);
    if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
    if (g_json) { J_OBJ(NULL); j_str("folder", root); j_bool("for_backups", 0); j_int("drives_told_apart", n); j_str("is_drive_wiped", sure ? label_of(cat, id) : ""); J_END(); }
    else {
        printf("the disk at %s is not for backups: it is not asked about again\n", root);
        if (sure)
            printf(CATF("but by the numbers it says of itself it is your drive \"%s\", wiped: what was on that is gone. To have the drive out\n"
                        "of the way, mark it lost:  brodalf-cli drive-lost <database> %s lost\n"), label_of(cat, id), sh_word(label_of(cat, id)));
        say_told_apart(cat);
    }
    set_cat(NULL);
    close_cat(cat);
    return 0;
}

static int last_root_cb(void *ctx, const bd_media_info *m)
{
    snprintf(ctx, 1024, "%s", m->last_root ? m->last_root : "");
    return 1;
}

static int maybe_at_cb(void *ctx, const bd_media_info *m)
{
    if (m->maybe_at[0]) snprintf(ctx, 1024, "%s", m->maybe_at);
    return 1;
}

/* A drive a job could not go on with that is not away: formatted or
 * emptied, or without its ID file. What to do, with the command; 0 when it
 * is simply not there. */
/* A disk without a drive's copies that may be it or another one: both ways on,
 * those that lose nothing first. Its folder three times, then the drive's name. */
#define MAYBE_WAYS "If it is another disk, make it a new drive, or say that it is not for backups:\n" \
                   "  brodalf-cli drive <database> %s <name> --new\n" \
                   "  brodalf-cli drive <database> %s --not-for-backups\n" \
                   "If it is that drive, wiped, set it up again:\n" \
                   "  brodalf-cli drive <database> %s --wiped %s"
static int say_held_not_in(bd_catalog *cat);
static int drive_there_line(bd_catalog *cat, int64_t id, bd_drive_now now, char *out, size_t cap)
{
    if (now != BD_DRIVE_WIPED && now != BD_DRIVE_MAYBE_WIPED && now != BD_DRIVE_NO_ID && now != BD_DRIVE_HIT && now != BD_DRIVE_MOVED) return 0;
    char at[1024] = "", folder[2200], name[700];
    bd_media_get(cat, id, 0, last_root_cb, at);
    if (now == BD_DRIVE_MOVED) {
        bd_media_get(cat, id, 0, moved_note_cb, out);
        return out[0] != 0;
    }
    if (now == BD_DRIVE_MAYBE_WIPED) bd_media_get(cat, id, 0, maybe_at_cb, at);
    snprintf(folder, sizeof(folder), "%s", sh_word(at[0] ? at : "?"));
    snprintf(name, sizeof(name), "%s", sh_word(label_of(cat, id)));
    if (now == BD_DRIVE_HIT) {
        bd_unnamed_drive u;
        bd_media_unnamed(cat, at, &u);
        told_add(id);
        hit_words(cat, id, at, u.media_id != id ? 0 : u.none_left ? 2 : 1, out, cap);
    } else if (now == BD_DRIVE_WIPED)
        snprintf(out, cap, CATF("\"%s\" looks wiped: its disk is at %s, but its copies are gone from it, so they do not\n"
                                "count. If you moved its BRODALF folder, move it back. Else set it up again as that drive, then back up to it:\n"
                                "  brodalf-cli drive <database> %s --wiped %s"), label_of(cat, id), at, folder, name);
    else if (now == BD_DRIVE_MAYBE_WIPED)
        snprintf(out, cap, CATF("the disk at %s may be \"%s\", wiped, or another disk: it holds none of its copies, and does not say\n"
                                "for sure which it is. Is \"%s\" at hand? Plug it in: that settles it.\n" MAYBE_WAYS), at, label_of(cat, id), label_of(cat, id), folder, folder, folder, name);
    else
        snprintf(out, cap, CATF("\"%s\" is at %s, but its drive ID file (BRODALF.media) is gone or damaged. Set it up again with its\n"
                                "copies still on it:\n"
                                "  brodalf-cli drive <database> %s --same %s"), label_of(cat, id), at, folder, name);
    return 1;
}

/* A drive was unplugged or stopped answering during a job: what the job
 * finished is kept and nothing on the drive was taken for missing. Not a
 * fault in BRODALF, so no error report. */
static int drive_gone(bd_catalog *cat)
{
    clear_progress();
    if (database_away(cat)) return 4;
    fail_kind("drive_gone");
    fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
    bd_applog("%s", bd_catalog_error(cat));
    set_cat(NULL);
    if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
    forget_cut(cat);
    close_cat(cat);
    return 4;
}

/* A check or read-back cut by its drive going away: one line, naming the
 * command to run again (critique 0.23.0, U78). */
static int check_gone(bd_catalog *cat, int verify, int64_t media_id, const char *extra)
{
    clear_progress();
    if (database_away(cat)) return 4;
    fail_kind("drive_gone");
    char line[4600];
    /* The command as it can be run again, with the database and the
     * drive (critique 0.25.0, 51). */
    if (!drive_there_line(cat, media_id, bd_media_look(cat, media_id), line, sizeof(line)))
        snprintf(line, sizeof(line),
             CATF("\"%s\" stopped answering or was unplugged during the %s, so nothing on it was marked missing or damaged; "
                  "plug it in again and run it again:  brodalf-cli %s <database> %s%s"),
             label_of(cat, media_id), verify ? "read-back" : "check", verify ? "verify" : "check", sh_word(label_of(cat, media_id)), extra);
    fprintf(stderr, "brodalf: %s\n", line);
    bd_applog("%s", line);
    set_cat(NULL);
    if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
    forget_cut(cat);
    close_cat(cat);
    return 4;
}

/* The one line for a drive that went away during its backup, said once
 * instead of a line for each file it could not take (UX review 0.19.0, 20). */
static void say_went_away(bd_catalog *cat, int64_t id, const bd_backup_stats *bs, int64_t to_copy, int others)
{
    const char *label = label_of(cat, id);
    clear_progress();
    if (to_copy < bs->files_copied) to_copy = bs->files_copied;
    char line[4600];
    if (!drive_there_line(cat, id, bs->went, line, sizeof(line)))
        snprintf(line, sizeof(line), "\"%s\" went away; %lld of %lld file%s copied first%s", label, (long long)bs->files_copied,
             (long long)to_copy, to_copy == 1 ? " was" : "s were",
             others                ? " (the backup went on to the other drives)"
             : bs->files_copied > 0 ? ". Plug it in again and back up again: what was copied is kept"
                                    : ". Plug it in again and back up again");
    fprintf(stderr, "brodalf: %s\n", line);
    bd_applog("%s", line);
}

/* A backup to one drive that went away: exit 4, what was copied kept. */
static int backup_gone(bd_catalog *cat, int64_t id, const bd_backup_stats *bs, int64_t to_copy)
{
    if (database_away(cat)) return 4; /* its disk, not the drive */
    fail_kind("drive_gone");
    say_went_away(cat, id, bs, to_copy, 0);
    set_cat(NULL);
    if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
    forget_cut(cat);
    close_cat(cat);
    return 4;
}

/* Not possible now, so nothing was done (a drive not plugged in, the
 * catalog open elsewhere): not a fault, so no error report. Exit 4: a
 * scheduled task can try again later. */
static int not_available(bd_catalog *cat, const char *msg)
{
    clear_progress();
    if (database_away(cat)) return 4;
    fail_kind("not_available");
    fprintf(stderr, "brodalf: %s\n", msg);
    bd_applog("%s", msg);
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
    /* BD_ERR_EXISTS: an older ID file of a drive set up again since,
     * explained in full, so no error report (critique 0.26.0, 44). */
    if (s == BD_ERR_INVALID || s == BD_ERR_EXISTS) return refuse(cat, msg);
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
             "brodalf: the drive that holds the database (%s) " NOT_CLOSED_WORDS ".", path);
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
/* Two drives on one disk are said once a command, not once for each of
 * the two (critique 0.22.0, 22). */
static char g_pair_told[32][2][128];
static int g_n_pair_told;

typedef struct { char line[900]; char label[128], other[128]; } count_info;

static int read_count_info(void *ctx, const bd_media_info *m)
{
    count_info *c = ctx;
    /* An extra place never counts toward the copies you want and is
     * normally on this PC's own disk (critique 0.21.0, 4). */
    if (m->lost_ms || m->secondary) return 0;
    if (m->uncounted == 1 && m->same_disk_all_roots)
        snprintf(c->line, sizeof(c->line), "brodalf: warning: drive \"%s\" is on the same disk as your files (%s), so one disk failure would "
                            "lose both: its copies do not count as a backup. Use a drive on another disk.", m->label, m->same_disk_roots);
    else if (m->uncounted == 1)
        /* Only the copies of the roots on its disk (critique 0.23.0, U10). */
        snprintf(c->line, sizeof(c->line), "brodalf: warning: drive \"%s\" is on the same disk as your files in %s, so one disk failure would "
                            "lose both: its copies of those files do not count as a backup; its copies of other files do.",
                 m->label, m->same_disk_roots);
    else if (m->same_disk_as && m->same_disk_as[0] && m->same_disk_volume_only) {
        /* Told by a volume serial alone: one disk, or a clone of it
         * (critique 0.23.0, U223). */
        snprintf(c->line, sizeof(c->line), "brodalf: warning: drive \"%s\" shares a volume serial number with the drive \"%s\", and "
                            "neither disk says a serial number of its own, so they are taken to be one disk: copies on the two "
                            "count as one. If they are two disks (one a copy of the other), plug both in at once and back up to "
                            "one of them, so they are told apart.", m->label, m->same_disk_as);
        snprintf(c->label, sizeof(c->label), "%s", m->label);
        snprintf(c->other, sizeof(c->other), "%s", m->same_disk_as);
    } else if (m->same_disk_as && m->same_disk_as[0]) {
        snprintf(c->line, sizeof(c->line), "brodalf: warning: drive \"%s\" is on the same disk as the drive \"%s\", so one disk failure "
                            "would lose both: copies on the two count as one.", m->label, m->same_disk_as);
        snprintf(c->label, sizeof(c->label), "%s", m->label);
        snprintf(c->other, sizeof(c->other), "%s", m->same_disk_as);
    }
    return 0;
}

/* Drives on the same disk as a drive marked lost or broken, not marked
 * themselves: their copies still count, though if that disk went they
 * went with it. Said, with the command that marks them (critique 0.25.0,
 * W2). */
static int lost_partner_cb(void *ctx, const bd_media_info *m)
{
    (void)ctx;
    if (m->lost_ms || m->secondary || !m->same_disk_lost_as || !m->same_disk_lost_as[0]) return 0;
    fprintf(msg_out(), CATF("note: drive \"%s\" is on the same disk as the drive \"%s\", which is marked as lost or broken. If that\n"
                            "disk is lost or broken, so is \"%s\", and its copies still count until it is marked too:\n"
                            "  brodalf-cli drive-lost <database> %s lost\n"),
            m->label, m->same_disk_lost_as, m->label, sh_word(m->label));
    return 0;
}

static void tell_lost_partners(bd_catalog *cat)
{
    if (!g_json) bd_list_media_light(cat, lost_partner_cb, NULL);
}

/* Drives that count, or stopped counting, for a reason to look at: a drive
 * whose disk is there without its BRODALF folder (wiped: its copies do not
 * count; or maybe wiped: they still do), and one that may share a disk with
 * another, not told until it is plugged in once (fix check 0.26.0, 4, 20).
 * tell: 1 each said, with the command that settles it. taken: wiped ones
 * whose disk is set up as a new drive since: said, but nothing is in doubt,
 * and only marking the old one lost is left to do. back: of the ones moved,
 * those whose copies count again once the folder is where it was. once: those that
 * the person told apart from a disk that looks like them, and that are to be plugged in
 * once; unseen: they, and those that are asked about: plugged in, each counts. */
typedef struct { int tell, wiped, maybe_wiped, maybe_same, taken, no_id, hit; bd_catalog *cat; int moved, back; int once, unseen; char unseen_name[256], asked_at[1024]; } doubt_ctx;

static int doubt_cb(void *ctx, const bd_media_info *m)
{
    doubt_ctx *d = ctx;
    if (m->lost_ms || m->secondary) return 0;
    const char *at = m->last_root && m->last_root[0] ? m->last_root : "?";
    int no_id = m->uncounted == 5 || m->maybe_wiped || m->moved ? 0 : drive_without_id(d->cat, m);
    if (m->hit && !m->wiped_place_of[0]) {
        d->hit++;
        if (m->wiped) d->wiped++;
        if (d->tell) note_hit(d->cat, m->media_id, m->last_root, m->wiped ? 2 : no_id ? 1 : 0);
        return 0;
    }
    if (no_id) {
        d->no_id++;
        /* backup --plugged said it as it looked for the drives. */
        if (d->tell && !g_plug_unidentified)
            fprintf(msg_out(), CATF("note: drive \"%s\" is plugged in at %s, but its drive ID file is %s, so BRODALF cannot use it.\n"
                                    "If the disk there is that drive, write the file back; its copies stay as they are:\n"
                                    "  brodalf-cli drive <database> %s --same %s\n"),
                    m->label, at, no_id == 2 ? "damaged" : "gone", sh_word(at), sh_word(m->label));
    }
    if (m->uncounted == 5 && m->wiped_set_up_new) {
        d->taken++;
        if (d->tell)
            fprintf(msg_out(), CATF("note: drive \"%s\" was wiped, and its disk is your drive \"%s\" now: its old copies are gone and do\n"
                                    "not count. To have it out of the way, mark it lost:  brodalf-cli drive-lost <database> %s lost\n"),
                    m->label, m->wiped_place_of, sh_word(m->label));
        return 0;
    }
    if (m->uncounted == 5 && m->wiped_place_of[0]) {
        /* Another drive is plugged in there now: the command would be
         * refused until its own disk is back. */
        d->wiped++;
        if (d->tell)
            fprintf(msg_out(), CATF("note: drive \"%s\" looks wiped: its disk was found at %s without its copies, so they do\n"
                                    "not count. \"%s\" is at that place now: once the disk of \"%s\" is plugged in again, set it up\n"
                                    "again as that drive:  brodalf-cli drive <database> <its folder> --wiped %s\n"
                                    "or, if it is gone for good, mark it lost:  brodalf-cli drive-lost <database> %s lost\n"),
                    m->label, at, m->wiped_place_of, m->label, sh_word(m->label), sh_word(m->label));
        return 0;
    }
    if (m->moved) {
        d->moved++;
        if (!m->same_disk_all_roots) d->back++;
        char words[NOTE_CAP];
        moved_note_cb(words, m);
        if (d->tell && !told(m->media_id)) fprintf(msg_out(), "note: drive %s\n", words);
        return 0;
    }
    if (m->uncounted == 5) {
        d->wiped++;
        if (d->tell && !told(m->media_id))
            fprintf(msg_out(), CATF("note: drive \"%s\" looks wiped: its disk was found at %s without its copies, so they do\n"
                                    "not count. If you moved its BRODALF folder, move it back. Else set it up again as that drive, and the\n"
                                    "next backup copies its files to it:\n"
                                    "  brodalf-cli drive <database> %s --wiped %s\n"),
                    m->label, at, sh_word(at), sh_word(m->label));
        return 0;
    }
    if ((m->uncounted == 10 || m->uncounted == 8) && !m->same_disk_all_roots) {
        if (!d->unseen++) snprintf(d->unseen_name, sizeof(d->unseen_name), "%.250s", m->label);
    }
    if (m->maybe_wiped == 3) {
        d->once++;
        if (d->tell && !told(m->media_id))
            fprintf(msg_out(), "note: plug \"%s\" in once, so that BRODALF sees that it is another disk than the one that looks like it:\n"
                               "its copies count from then on.\n", m->label);
    } else if (m->maybe_wiped == 2 && d->asked_at[0] && strcmp(d->asked_at, m->maybe_at) == 0 && m->maybe_there) {
        /* One disk that may be several drives is asked about once. */
        d->maybe_wiped++;
        if (d->tell)
            fprintf(msg_out(), CATF("  It may be \"%s\" as well: plugged in, that is settled too. If it is that one, wiped:\n"
                                    "  brodalf-cli drive <database> %s --wiped %s\n"), m->label, sh_word(m->maybe_at), sh_word(m->label));
    } else if (m->maybe_wiped == 2 && !m->maybe_there) {
        /* It is out of there again. */
        d->maybe_wiped++;
        if (d->tell)
            fprintf(msg_out(), CATF("note: a disk that was at %s may be drive \"%s\", wiped, or another disk: it looked like it and held none\n"
                                    "of its copies. Is \"%s\" at hand? Plug it in: that settles it. Or plug that disk in and say what it is.\n"
                                    "Until then the copies of \"%s\" do not count, which does not mean that they are gone.\n"),
                    m->maybe_at, m->label, m->label, m->label);
    } else if (m->maybe_wiped == 2) {
        d->maybe_wiped++;
        snprintf(d->asked_at, sizeof(d->asked_at), "%s", m->maybe_at);
        if (d->tell)
            fprintf(msg_out(), CATF("note: the disk at %s may be drive \"%s\", wiped, or another disk: it looks like it and holds none of its\n"
                                    "copies, but disks of one make or in one dock can look the same. Is \"%s\" at hand? Plug it in: that settles\n"
                                    "it. Until then its copies do not count, which does not mean that they are gone.\n" MAYBE_WAYS "\n"),
                    m->maybe_at, m->label, m->label, sh_word(m->maybe_at), sh_word(m->maybe_at), sh_word(m->maybe_at), sh_word(m->label));
    } else if (m->maybe_wiped) {
        d->maybe_wiped++;
        if (d->tell)
            fprintf(msg_out(), CATF("note: %s, where drive \"%s\" was last seen, is there without its copies, and the disk says\n"
                                    "too little to tell whether it is that drive. Its copies %s.\n" MAYBE_WAYS "\n"),
                    at, m->label, m->uncounted > 1 || m->same_disk_all_roots ? "do not count now (drives says why)" : "still count",
                    sh_word(at), sh_word(at), sh_word(at), sh_word(m->label));
    }
    if (m->maybe_same_disk_as && m->maybe_same_disk_as[0]) {
        d->maybe_same++;
        if (d->tell)
            fprintf(msg_out(), CATF("note: drive \"%s\" may be on the same disk as the drive \"%s\": their disks have the same ID, as one\n"
                                    "disk has in two USB cases, or a disk and its clone. Until both are plugged in at once, their copies\n"
                                    "count as two places, which may be one too many. Plug both in, then run:  brodalf-cli check <database> %s\n"),
                    m->label, m->maybe_same_disk_as, sh_word(m->label));
    }
    return 0;
}

static void say_plug_in_first(const doubt_ctx *d)
{
    if (d->unseen == 1) printf("plug \"%s\" in first: that settles whether its copies count\n", d->unseen_name);
    else printf("plug in first, one after the other, the %d drives said above: that settles whether their copies count\n", d->unseen);
}

/* Returns how many leave what counts in doubt: need and at-risk then end
 * with 2 though no file is short. A wiped drive leaves nothing in doubt: its
 * copies do not count, and the files that are short for it end with 2 by
 * themselves. A maybe wiped one is only said: on Linux the empty folder it
 * is mounted at looks the same. */
static int drive_doubts(bd_catalog *cat, int tell, doubt_ctx *out)
{
    doubt_ctx d;
    memset(&d, 0, sizeof(d));
    d.tell = tell && !g_json;
    d.cat = cat;
    bd_list_media_light(cat, doubt_cb, &d);
    if (d.tell) older_note(cat);
    if (out) *out = d;
    return d.maybe_same;
}

/* 1: the command only reads from the drives (tree, search, versions,
 * restore): whether their copies count is no news then (UX review
 * 0.19.0, 33). */
static int g_reading;

static void tell_drive_does_not_count(bd_catalog *cat, int64_t id)
{
    if (g_reading || bd_media_hit(cat, id)) return;
    for (int i = 0; i < g_n_count_told; i++)
        if (g_count_told[i] == id) return;
    count_info c;
    memset(&c, 0, sizeof(c));
    if (bd_media_get(cat, id, 0, read_count_info, &c) != BD_OK || !c.line[0]) return;
    if (g_n_count_told < (int)(sizeof(g_count_told) / sizeof(g_count_told[0]))) g_count_told[g_n_count_told++] = id;
    if (c.label[0]) {
        for (int i = 0; i < g_n_pair_told; i++)
            if (!strcmp(g_pair_told[i][0], c.other) && !strcmp(g_pair_told[i][1], c.label)) return;
        if (g_n_pair_told < (int)(sizeof(g_pair_told) / sizeof(g_pair_told[0]))) {
            snprintf(g_pair_told[g_n_pair_told][0], sizeof(g_pair_told[0][0]), "%s", c.label);
            snprintf(g_pair_told[g_n_pair_told][1], sizeof(g_pair_told[0][1]), "%s", c.other);
            g_n_pair_told++;
        }
    }
    say_line(c.line);
}

/* A job a power cut or a crash cut short, with what to run now: one line for
 * what happened, one for what to do. */
static void tell_cut_job(bd_catalog *cat, const bd_job_cut *cut, int nth);

static void tell_opened(bd_catalog *cat)
{
    char line[2400];
    bd_job_cut jc;
    const char *aside = bd_catalog_log_aside(cat);
    if (aside) {
        snprintf(line, sizeof(line),
                 "brodalf: note: the file %s-wal beside the database belonged to another database, so it was not used: it is %s%s now, "
                 "and can go once you are sure you do not need it", g_cat_path, g_cat_path, aside);
        say_line(line);
    }
    if (!bd_catalog_job_cut(cat, &jc)) return;
    g_cut_told = 1;
    /* Each job cut short, named with its own step: not "1 other job was
     * cut short too" alone (critique 0.25.0, 53). */
    int count = jc.count > 0 ? jc.count : 1, shown = count < 8 ? count : 8;
    for (int i = 0; i < shown; i++)
        if (bd_catalog_job_cut_at(cat, i, &jc)) tell_cut_job(cat, &jc, i);
    if (count > shown) {
        snprintf(line, sizeof(line), "brodalf: %d more jobs were cut short too: run each again", count - shown);
        say_line(line);
    }
}

/* One job cut short (nth: 0 the first, which says how many there were),
 * and what to run now: one line for what happened, one for what to do. */
static void tell_cut_job(bd_catalog *cat, const bd_job_cut *cut, int nth)
{
    bd_job_cut jc = *cut;
    char line[2400];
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
    else if (strcmp(k, "database copy") == 0) snprintf(what, sizeof(what), "Putting a copy of the database on %s", drive);
    else snprintf(what, sizeof(what), "A job (%s)", k);
    if (nth == 0 && jc.count > 1)
        snprintf(others, sizeof(others), " %d other job%s %s cut short too, named below.", jc.count - 1, jc.count == 2 ? "" : "s",
                 jc.count == 2 ? "was" : "were");
    if (nth > 0)
        snprintf(line, sizeof(line), "brodalf: %s, started %s, was cut short too.", what, when);
    else
        snprintf(line, sizeof(line), "brodalf: %s, started %s, was cut short, by a power cut, a crash, the disk with the database going away or BRODALF being ended.%s",
                 what, when, others);
    say_line(line);
    const char *name = jc.media_label[0] ? jc.media_label : "<drive>";
    /* The drive by its name, as it can be pasted (critique 0.22.0, 21). */
    char dn[300];
    if (jc.media_label[0]) snprintf(dn, sizeof(dn), "\"%s\"", jc.media_label);
    else snprintf(dn, sizeof(dn), "<drive>");
    /* A backup cut short before its first save recorded none of its
     * copies: verify has nothing to read, the next backup finds them
     * (critique 0.23.0, U39). */
    int64_t kept = strcmp(k, "backup") == 0 && jc.media_id ? bd_media_copies_written_since(cat, jc.media_id, jc.started_ms) : -1;
    if (strcmp(k, "backup") == 0 && kept == 0)
        snprintf(line, sizeof(line),
                 CATF("  None of what it copied was recorded. Back up to it again: the backup finds the copies already there\n"
                      "  that it finished, whole ones still named .brodalf-tmp too, and records them without copying them\n"
                      "  again; the others are copied again:  brodalf-cli backup <database> %s\n"
                      "  A drive can lose what it was sent last when the power goes: after that, read it back with  "
                      "brodalf-cli verify <database> %s --unread"), dn, dn);
    else if (strcmp(k, "backup") == 0)
        snprintf(line, sizeof(line),
                 CATF("  A drive can lose what it was sent last when the power goes: read it back with  "
                 "brodalf-cli verify <database> %s --unread"), dn);
    else if (strcmp(k, "database copy") == 0)
        snprintf(line, sizeof(line),
                 CATF("  The copy of the database there (and its list of newest copies) may be missing or behind, without\n"
                      "  what was done since the last one. Back up to it again to put one there:  brodalf-cli backup <database> %s\n"
                      "  A drive can lose what it was sent last when the power goes: after that, read it back with  "
                      "brodalf-cli verify <database> %s --unread"),
                 dn, dn);
    else if (strcmp(k, "compress") == 0 || strcmp(k, "uncompress") == 0)
        snprintf(line, sizeof(line),
                 CATF("  Run it again to finish (brodalf-cli compress <database> %s %s), then read every copy back: "
                 "brodalf-cli check <database> %s"),
                 dn, strcmp(k, "compress") == 0 ? "on" : "off", dn);
    else if (strcmp(k, "check") == 0)
        snprintf(line, sizeof(line), CATF("  Run it again: brodalf-cli check <database> %s"), dn);
    else if (strcmp(k, "read back") == 0)
        snprintf(line, sizeof(line), CATF("  Run it again: brodalf-cli verify <database> %s"), dn);
    else if (strcmp(k, "restore") == 0)
        snprintf(line, sizeof(line), "  Run the same restore again: it leaves the files already there whole as they are and restores the rest.");
    else if (strcmp(k, "drive test") == 0)
        snprintf(line, sizeof(line), CATF("  To see where its test stands and what to run next: brodalf-cli drive-test <database> \"%s\""), name);
    else
        snprintf(line, sizeof(line), "  Run it again.");
    say_line(line);
    /* The half-written files it left where it wrote: BRODALF's own,
     * removed, or named while another BRODALF holds the database (it may be
     * writing them now) (critique 0.23.0, U156). */
    if (strcmp(k, "restore") == 0 && jc.detail[0]) {
        int ro = bd_catalog_read_only(cat);
        int64_t n = 0, bytes = 0;
        if (bd_restore_leftovers(cat, jc.detail, !ro, &n, &bytes) == BD_OK && n > 0) {
            char size[32];
            human_bytes(bytes, size, sizeof(size));
            if (ro && n == 1)
                snprintf(line, sizeof(line), "  It left a half-written file (%s) in %s, ending in .brodalf-tmp: BRODALF's own, not one of your files.",
                         size, jc.detail);
            else if (ro)
                snprintf(line, sizeof(line), "  It left %lld half-written files (%s) in %s, ending in .brodalf-tmp: BRODALF's own, not your files.",
                         (long long)n, size, jc.detail);
            else if (n == 1)
                snprintf(line, sizeof(line), "  The half-written file it left in %s (%s, ending in .brodalf-tmp, BRODALF's own) was removed.",
                         jc.detail, size);
            else
                snprintf(line, sizeof(line), "  The %lld half-written files it left in %s (%s, ending in .brodalf-tmp, BRODALF's own) were removed.",
                         (long long)n, jc.detail, size);
            say_line(line);
        }
    }
}

/* The catalog would not open because the file is damaged or cut short:
 * not a fault in BRODALF, so no error report; the way back is a copy of it
 * on a backup drive. */
static int open_damaged(void)
{
    clear_progress();
    fprintf(stderr, "brodalf: %s\n"
                    "Every backup drive keeps copies of the database. To start again from the newest, recover it to a new\n"
                    "database file:  brodalf-cli recover <drive> <new database file>\n",
                    bd_open_error());
    bd_applog("%s", bd_open_error());
    return 1;
}

/* ---- Printing ------------------------------------------------------------ */

/* The roots a backup leaves out, and why: roots shows them as missing,
 * also in a session that did not scan them. */
typedef struct { int n; int64_t id[256]; bd_root_out_why why[256]; char replaced[256]; } left_roots;
static left_roots g_left;

static int collect_left(void *ctx, const bd_root_left_out *r)
{
    left_roots *l = ctx;
    if (l->n < 256) {
        l->id[l->n] = r->source_id;
        l->replaced[l->n] = r->why == BD_ROOT_HELD && bd_root_replaced(r->files_gone, r->files_new);
        l->why[l->n++] = r->why;
    }
    return 0;
}

static bd_catalog *g_by_date_cat; /* for by_date_cb */

/* Files on disks that keep no change times (exFAT, FAT32) that the last scan
 * of their backup root did not read again. */
static int by_date_cb(void *ctx, const bd_source_info *s)
{
    int64_t n = 0;
    if (s->active && bd_source_by_date(g_by_date_cat, s->source_id, &n)) *(int64_t *)ctx += n;
    return 0;
}

static void say_by_date(bd_catalog *cat, int64_t n, FILE *out)
{
    if (n < 0) {
        n = 0;
        g_by_date_cat = cat;
        bd_list_source_rows(cat, by_date_cb, &n);
    }
    if (n <= 0) return;
    fprintf(out, "%s on a disk that does not note when a file is changed (exFAT, FAT32) %s only compared by size and date: a\n"
                 "change that keeps both is found when BRODALF reads the file again. Each scan reads some of them, and every file\n"
                 "within about a month; scan --bitrot reads them all now\n",
            count_of(n, "file", "files"), n == 1 ? "was" : "were");
}

static bd_root_out_why left_why(int64_t source_id)
{
    for (int i = 0; i < g_left.n; i++)
        if (g_left.id[i] == source_id) return g_left.why[i];
    return 0;
}

/* A stopped root's files leave the counts of status, need, at-risk,
 * pending and sets: each says so, by this line (U148). */
static int stopped_root_line(void *ctx, const bd_source_info *s)
{
    (void)ctx;
    if (!s->active && s->files_total > 0)
        printf("backup root %s (%s) is stopped: its %s no longer backed up and not in the counts above;\n"
               "  brodalf-cli root-resume %s %s backs it up again\n",
               s->name, s->path, count_of(s->files_total, "file is", "files are"),
               sh_word(g_cat_path ? g_cat_path : "<database>"), sh_word(s->name));
    return 0;
}

/* Held with other files in the place of its own: what ransomware leaves. */
static int left_replaced(int64_t source_id)
{
    for (int i = 0; i < g_left.n; i++)
        if (g_left.id[i] == source_id) return g_left.replaced[i];
    return 0;
}

/* status: the roots a backup leaves out that are a problem to look at
 * (not those waiting for a disk that is unplugged): g_left (U205). */
static int status_left_out(void *ctx, const bd_source_info *s)
{
    if (!s->active) return stopped_root_line(ctx, s);
    bd_root_out_why why = s->active ? left_why(s->source_id) : 0;
    if (!why || why == BD_ROOT_WAITING || why == BD_ROOT_NOT_SCANNED) return 0;
    const char *db = sh_word(g_cat_path ? g_cat_path : "<database>");
    if (why == BD_ROOT_NOT_FOUND && s->wait_for_disk)
        printf("backup root %s (%s) cannot be found, though the disk or share it is on is there: it is left out of\n"
               "backups. If its folder, or one above it, was renamed or moved, say where it is now:\n"
               "  brodalf-cli root-move %s %s <its folder now>\n",
               s->name, s->path, db, sh_word(s->name));
    else if (why == BD_ROOT_NOT_FOUND)
        printf("backup root %s (%s) cannot be found: it is left out of backups. Plug in its drive, or say where\n"
               "it is now:  brodalf-cli root-move %s %s <its folder now>\n",
               s->name, s->path, db, sh_word(s->name));
    else if (why == BD_ROOT_OTHER_DISK)
        printf("backup root %s (%s): another disk is there now than the one it was on, and may hold an older copy of\n"
               "it, so it is left out of backups. Plug in its disk (a scan finds it under any drive letter), or if its files are\n"
               "on this disk now:  brodalf-cli root-move %s %s %s\n",
               s->name, s->path, db, sh_word(s->name), sh_word(s->path));
    else if (left_replaced(s->source_id))
        printf("backup root %s (%s) is left out of backups: its files are gone, with others in their place, as\n"
               "ransomware that renames files leaves it: if you did not do this, unplug your backup drives now (need says what\n"
               "to do then)\n", s->name, s->path);
    else
        printf("backup root %s (%s) is left out of backups: %s (roots says more)\n", s->name, s->path,
               bd_root_out_text(why));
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
        if (!s->active && s->stopped_ms) j_int("stopped_ms", s->stopped_ms);
        j_bool("missing", missing);
        if (why) j_str("left_out", bd_root_out_text(why));
        if (left_replaced(s->source_id)) j_bool("may_be_ransomware", 1);
        j_bool("wait_for_disk", s->wait_for_disk);
        if (why == BD_ROOT_NOT_FOUND && s->wait_for_disk) j_bool("disk_there", 1);
        if (why == BD_ROOT_OTHER_DISK) j_bool("other_disk", 1);
        if (there) j_str("files_found_in", there);
        j_int("last_scan_ms", s->last_scan_ms);
        if (cat && s->active && bd_source_journal(cat, s->source_id))
            j_str("change_journal", bd_source_journal(cat, s->source_id) == BD_JOURNAL_OFF ? "off" : "does not go back to the scan before");
        int64_t by_date = 0;
        if (cat && s->active && bd_source_by_date(cat, s->source_id, &by_date)) {
            j_bool("no_change_times", 1);
            j_int("files_compared_by_date", by_date);
        }
        J_END();
        free(there);
        return 0;
    }
    char size[32], when[32] = "never";
    human_bytes(s->bytes_total, size, sizeof(size));
    if (s->last_scan_ms) format_day(s->last_scan_ms, when, sizeof(when));
    const char *tag = !missing                   ? ""
                      /* Also an empty folder (critique 0.25.0, 39). */
                      : left_replaced(s->source_id)
                          ? "  [its files are gone, with others in their place: ransomware? left out of backups]"
                      : why == BD_ROOT_HELD        ? "  [its folder lacks most or all of its files: left out of backups]"
                      : why == BD_ROOT_WAITING     ? "  [waits for its disk: left out of backups]"
                      : why == BD_ROOT_NOT_SCANNED ? "  [found again: scan it before it is backed up]"
                      : why == BD_ROOT_OTHER_DISK  ? "  [another disk is there now, not the one it was on: left out of backups]"
                      : why == BD_ROOT_SKIP_AWAY   ? "  [pointed where its files are not as they were: left out of backups]"
                      /* Set to wait, but its disk is there (U205). */
                      : why == BD_ROOT_NOT_FOUND && s->wait_for_disk
                          ? "  [not found, though its disk or share is there: renamed or moved? root-move says where it is now]"
                      : why == BD_ROOT_NOT_FOUND   ? "  [not found: left out of backups]"
                      : s->files_gone > 0          ? "  [its folder lacks most or all of its files]"
                                                   : "  [not found at the last scan]";
    if (!missing && s->wait_for_disk) tag = "  [waits for its disk when it is unplugged]";
    /* Padded by the columns its letters take, so wide letters line up too
     * (full pass 0.23.0, U98). */
    size_t name_cols = u8_letters(s->name);
    /* Since when, where it is known (critique 0.23.0, U148). */
    char stopped[96] = "";
    if (!s->active && s->stopped_ms) {
        char day[32];
        format_day(s->stopped_ms, day, sizeof(day));
        snprintf(stopped, sizeof(stopped), "  [stopped: no longer backed up since %s]", day);
    } else if (!s->active) {
        snprintf(stopped, sizeof(stopped), "  [stopped: not backed up]");
    }
    printf("%s%*s %8lld file%s %-10s scanned %-16s %s%s%s\n", s->name, (int)(name_cols < 20 ? 20 - name_cols : 0), "",
           (long long)s->files_total, s->files_total == 1 ? " " : "s", size, when, s->path, stopped, tag);
    if (there)
        printf("%-20s its files are in %s (%lld of %lld checked): root-move points it there\n", "", there, (long long)found,
               (long long)checked);
    if (cat && s->active && bd_source_journal(cat, s->source_id))
        printf("%-20s files changed through memory are found only by a scan that reads every file (scan --bitrot):\n%-20s %s\n", "", "",
               bd_source_journal(cat, s->source_id) == BD_JOURNAL_OFF ? "Windows' change journal is off on its disk"
                                                                        : "Windows' change journal did not go back to the scan before");
    int64_t by_date = 0;
    if (cat && s->active && bd_source_by_date(cat, s->source_id, &by_date) && by_date > 0)
        printf("%-20s its disk (exFAT, FAT32) does not note when a file is changed: %s only compared by size and date at the last\n"
               "%-20s scan. Each scan reads some again, and every file within about a month (scan --bitrot: all now)\n", "",
               count_of(by_date, "file was", "files were"), "");
    free(there);
    return 0;
}

typedef struct { int n; int64_t bytes, sealed; } plan_steps; /* sealed: files that wait for the passphrase */

static int print_plan_step(void *ctx, const bd_restore_step *st)
{
    plan_steps *all = ctx;
    int n = ++all->n;
    all->bytes += st->bytes;
    all->sealed += st->files_sealed;
    if (g_json) {
        J_OBJ(NULL);
        j_str("drive", st->label);
        j_str("kept_in", st->location);
        j_bool("connected", st->connected);
        j_int("files", st->files);
        j_int("bytes", st->bytes);
        j_int("files_need_passphrase", st->files_sealed);
        j_bool("failed_drive_test", st->test_failed);
        j_bool("counts", !st->rank);
        if (st->lost_why && *st->lost_why) j_str("marked", st->lost_why);
        J_END();
        return 0;
    }
    char size[32], sealed[96] = "", doubt[160] = "";
    /* Why it is read after the others (bd_restore_step.rank). */
    const char *why = st->test_failed ? "failed the drive test" : st->lost_why && strcmp(st->lost_why, "broken") == 0 ? "marked broken"
                      : st->uncounted == 2 ? "its disk reports it is failing" : st->lost_why && *st->lost_why ? "marked lost"
                      : st->uncounted == 3 ? "does not count until it is checked" : st->uncounted == 7 ? "its BRODALF folder was moved: put it back first"
                      : st->uncounted == 8 ? "may be wiped, or not: plugged in, it is known" : st->uncounted == 10 ? "counts once it was plugged in" : "does not count";
    if (st->rank) snprintf(doubt, sizeof(doubt), "  [%s%s]", why, st->rank > 1 ? ": only for what no other drive holds" : "");
    human_bytes(st->bytes, size, sizeof(size));
    if (st->files_sealed)
        snprintf(sealed, sizeof(sealed), "  [%lld of them %s the passphrase]", (long long)st->files_sealed,
                 st->files_sealed == 1 ? "needs" : "need");
    printf("  %d. %s%s%s%s: %lld %s (%s)%s%s%s\n", n, st->label, st->location[0] ? " (kept in " : "", st->location,
           st->location[0] ? ")" : "", (long long)st->files, st->files == 1 ? "file" : "files", size,
           st->connected ? "  [connected]" : "", sealed,
           doubt);
    return 0;
}

/* JSON "drives": the names of the drives in an engine's list of them (search:
 * "Name (kept in)" joined by "; "; deleted: names joined by ", "), as an
 * array in the order given, told apart by the drives' own names so a name
 * holding the separator is still one name (UX review 0.19.0, 38). */
typedef struct { const char *list, *sep; int with_place; size_t at[64]; char name[64][256]; int n; } drive_names;

/* The open database, for the lists' JSON. */
static bd_catalog *g_list_cat;

/* bd_list_media once for all the rows of a list: it counts every copy on
 * every drive, and a list of thousands of files asked it for each (minutes
 * for 3,000 of 30,000). Kept until the program ends; only what the
 * lists' lines need is there: names, place, and why a drive does not count. */
static void list_media_once(bd_catalog *cat, bd_media_fn fn, void *ctx);

typedef struct { bd_catalog *cat; bd_media_info *m; int n, cap; } kept_media;

static char *kept_text(const char *s)
{
    char *d = s ? malloc(strlen(s) + 1) : NULL;
    return d ? strcpy(d, s) : NULL;
}

static int keep_media_cb(void *ctx, const bd_media_info *m)
{
    kept_media *k = ctx;
    if (k->n == k->cap) {
        int cap = k->cap ? k->cap * 2 : 16;
        bd_media_info *more = realloc(k->m, (size_t)cap * sizeof(*more));
        if (!more) return 1;
        k->m = more;
        k->cap = cap;
    }
    bd_media_info *to = &k->m[k->n++];
    memset(to, 0, sizeof(*to));
    to->label = kept_text(m->label ? m->label : "");
    to->location = kept_text(m->location);
    to->same_disk_roots = kept_text(m->same_disk_roots);
    to->same_disk_all_roots = m->same_disk_all_roots;
    to->secondary = m->secondary;
    to->lost_ms = m->lost_ms;
    to->drive_test = m->drive_test;
    to->uncounted = m->uncounted;
    if (!to->label) { k->n--; return 1; }
    return 0;
}

static void list_media_once(bd_catalog *cat, bd_media_fn fn, void *ctx)
{
    static kept_media k;
    if (k.cat != cat) {
        k.n = 0;
        k.cat = cat;
        bd_list_media_light(cat, keep_media_cb, &k);
    }
    for (int i = 0; i < k.n; i++)
        if (fn(ctx, &k.m[i]) != 0) return;
}

static int drive_names_cb(void *ctx, const bd_media_info *m)
{
    drive_names *d = ctx;
    if (d->n >= 64) return 1;
    char item[600];
    if (d->with_place && m->location && m->location[0]) snprintf(item, sizeof(item), "%s (%s)", m->label, m->location);
    else snprintf(item, sizeof(item), "%s", m->label);
    size_t len = strlen(item), sl = strlen(d->sep);
    for (const char *p = d->list; (p = strstr(p, item)) != NULL; p++) {
        int starts = p == d->list || ((size_t)(p - d->list) >= sl && !strncmp(p - sl, d->sep, sl));
        int ends = !p[len] || !strncmp(p + len, d->sep, sl);
        if (starts && ends) {
            d->at[d->n] = (size_t)(p - d->list);
            snprintf(d->name[d->n++], sizeof(d->name[0]), "%s", m->label);
            break;
        }
    }
    return 0;
}

static void j_drive_names_as(bd_catalog *cat, const char *key, const char *list, const char *sep, int with_place);
static void j_drive_names(bd_catalog *cat, const char *list, const char *sep, int with_place)
{
    j_drive_names_as(cat, "drives", list, sep, with_place);
}

static void j_drive_names_as(bd_catalog *cat, const char *key, const char *list, const char *sep, int with_place)
{
    drive_names d;
    memset(&d, 0, sizeof(d));
    d.list = list ? list : "";
    d.sep = sep;
    d.with_place = with_place;
    if (d.list[0]) list_media_once(cat, drive_names_cb, &d);
    J_ARR(key);
    for (size_t pos = 0, done = 0; done < (size_t)d.n; pos++)
        for (int i = 0; i < d.n; i++)
            if (d.at[i] == pos) {
                j_key(NULL);
                j_text(d.name[i]);
                done++;
            }
    J_END_ARR();
}

/* Drives marked lost or broken that hold what is asked for: one wording
 * everywhere, naming each drive, what it is marked, and the next step
 * (full pass 0.23.0, U29); and drives that look wiped. */
typedef struct { char names[700]; char first[200]; int n, wiped; } retired_names;

static int retired_cb(void *ctx, const char *label, const char *why)
{
    retired_names *r = ctx;
    size_t len = strlen(r->names);
    int wiped = why && strcmp(why, "wiped") == 0;
    r->wiped += wiped;
    if (r->n < 6)
        snprintf(r->names + len, sizeof(r->names) - len, "%s%s, %s%s", r->n ? "; " : "", label ? label : "",
                 wiped ? "looks " : "marked ", why ? why : "broken");
    else if (r->n == 6)
        snprintf(r->names + len, sizeof(r->names) - len, "; ...");
    if (!r->n) snprintf(r->first, sizeof(r->first), "%s", label ? label : "");
    r->n++;
    return 0;
}

static int retired_find(bd_catalog *cat, int64_t source_id, const char *rel, int64_t node_id, retired_names *r)
{
    memset(r, 0, sizeof(*r));
    if (cat) bd_list_retired_holding(cat, source_id, rel, node_id, retired_cb, r);
    return r->n;
}

/* The drive called label is one of those found: 1 marked, 2 looks wiped. */
static int retired_named(const retired_names *r, const char *label)
{
    char want[300];
    for (int i = 0; i < 2; i++) {
        snprintf(want, sizeof(want), "%s, %s ", label ? label : "", i ? "looks" : "marked");
        size_t len = strlen(want);
        for (const char *p = r->names; (p = strstr(p, want)) != NULL; p += len)
            if (p == r->names || (p >= r->names + 2 && p[-2] == ';' && p[-1] == ' ')) return 1 + i;
    }
    return 0;
}

/* "only on Red, marked broken: ..." with the step after it. */
static void retired_words(const retired_names *r, char *out, size_t cap)
{
    if (r->wiped == r->n)
        /* Nothing to plug in, and nothing to mark found. */
        snprintf(out, cap, "only on %s%s%s: nothing comes back from %s, unless you have a copy of %s BRODALF folder (--drive <folder>)",
                 r->n == 1 ? "" : "drives that look wiped (", r->n == 1 ? r->first : r->names, r->n == 1 ? ", which looks wiped" : ")",
                 r->n == 1 ? "it" : "them", r->n == 1 ? "its" : "a");
    else if (r->n == 1)
        snprintf(out, cap, "only on %s: give its folder with --drive if you have it, or mark it found:  brodalf-cli drive-found %s %s",
                 r->names, g_cat_path ? sh_word(g_cat_path) : "<database>", sh_name(r->first));
    else
        snprintf(out, cap, "only on drives %s (%s): give such a drive's folder with --drive if you have it, or "
                           "mark it found:  brodalf-cli drive-found %s <drive>",
                 r->wiped ? "marked lost or broken, or found wiped" : "marked lost or broken", r->names, g_cat_path ? sh_word(g_cat_path) : "<database>");
}

/* A list of drives ("Name (kept in)" joined by "; ") with each drive that
 * failed the drive test marked so (U113), and each whose copies of the
 * files of the root named do not count marked so too: on the same disk as
 * those files, or not counted by its disk, as export marks them (critique
 * 0.25.0, 41). */
typedef struct { char names[64][256]; const char *why[64]; int n; const char *root; } failed_test_names;

/* The root called root is in list ("a, b, c"). */
static int root_in_list(const char *list, const char *root)
{
    size_t l = strlen(root);
    for (const char *p = list; p && *p; ) {
        const char *end = strstr(p, ", ");
        size_t piece = end ? (size_t)(end - p) : strlen(p);
        if (piece == l && strncmp(p, root, l) == 0) return 1;
        p = end ? end + 2 : NULL;
    }
    return 0;
}

/* Does a copy on this drive count for the files of the root named root? NULL
 * when it does, else why not, in a few words. root NULL: for the files of any
 * root. The one answer behind every list of drives, in text and in JSON. */
static const char *why_not_counted(const bd_media_info *m, const char *root)
{
    if (m->lost_ms) return m->lost_why && strcmp(m->lost_why, "broken") == 0 ? "marked broken" : "marked lost";
    if (m->secondary) return "extra place, does not count";
    if (m->drive_test == BD_DRIVE_TEST_FAILED || m->uncounted == 4) return "failed the drive test";
    if (m->uncounted == 5) return "looks wiped";
    if (m->uncounted == 7) return "its BRODALF folder was moved";
    if (m->uncounted == 8) return "may be wiped";
    if (m->uncounted == 10) return "plug it in once";
    if (m->uncounted > 1) return "does not count";
    if (m->same_disk_roots && m->same_disk_roots[0] && (m->same_disk_all_roots || (root && root_in_list(m->same_disk_roots, root))))
        return "same disk as your files, does not count";
    return NULL;
}

static int failed_test_cb(void *ctx, const bd_media_info *m)
{
    failed_test_names *f = ctx;
    const char *why = why_not_counted(m, f->root);
    if (why && f->n < (int)(sizeof(f->names) / sizeof(f->names[0]))) {
        f->why[f->n] = why;
        snprintf(f->names[f->n++], sizeof(f->names[0]), "%s", m->label);
    }
    return 0;
}

static int other_not_counted_cb(void *ctx, const bd_other_disk *o)
{
    failed_test_names *f = ctx;
    if (f->n < (int)(sizeof(f->names) / sizeof(f->names[0]))) {
        f->why[f->n] = o->connected ? "plugged in, does not count" : "not plugged in, does not count";
        snprintf(f->names[f->n++], sizeof(f->names[0]), "%s", o->label);
    }
    return 0;
}

static void mark_drives_sep(const char *where, const char *sep, const char *root, char *out, size_t cap);
static void mark_failed_test_sep(const char *where, const char *sep, char *out, size_t cap)
{
    mark_drives_sep(where, sep, NULL, out, cap);
}

static void mark_failed_test(const char *where, char *out, size_t cap)
{
    mark_failed_test_sep(where, "; ", out, cap);
}

/* The same for a list joined by sep (", " in the deleted list), of the
 * files of the root named root (NULL: any root). */
static void mark_drives_sep(const char *where, const char *sep, const char *root, char *out, size_t cap)
{
    size_t sl = strlen(sep);
    snprintf(out, cap, "%s", where);
    if (!where[0]) return;
    failed_test_names f;
    f.n = 0;
    f.root = root;
    if (g_list_cat) list_media_once(g_list_cat, failed_test_cb, &f);
    if (g_list_cat) {
        /* Once for all the rows of a list, as list_media_once. */
        static failed_test_names others;
        static int have;
        if (!have) bd_list_other_disks(g_list_cat, 0, other_not_counted_cb, &others);
        have = 1;
        for (int i = 0; i < others.n && f.n < (int)(sizeof(f.names) / sizeof(f.names[0])); i++, f.n++) {
            f.why[f.n] = others.why[i];
            snprintf(f.names[f.n], sizeof(f.names[0]), "%s", others.names[i]);
        }
    }
    if (!f.n) return;
    size_t len = 0;
    out[0] = 0;
    for (const char *p = where; *p;) {
        const char *end = strstr(p, sep);
        size_t piece = end ? (size_t)(end - p) : strlen(p);
        const char *why = NULL;
        for (int i = 0; i < f.n && !why; i++) {
            size_t l = strlen(f.names[i]);
            if (piece >= l && strncmp(p, f.names[i], l) == 0 && (piece == l || strncmp(p + l, " (", 2) == 0)) why = f.why[i];
        }
        len += (size_t)snprintf(out + len, len < cap ? cap - len : 0, "%.*s%s%s%s%s", (int)piece, p, why ? " (" : "",
                                why ? why : "", why ? ")" : "", end ? sep : "");
        if (len >= cap) break;
        p += piece + (end ? sl : 0);
    }
}

/* The drives in where (joined by sep) whose copies of the root's files do
 * not count, as a JSON array under key (critique 0.25.0, 41). */
static void j_drives_not_counting(const char *key, const char *where, const char *sep, const char *root)
{
    failed_test_names f;
    f.n = 0;
    f.root = root;
    if (g_list_cat && where && where[0]) list_media_once(g_list_cat, failed_test_cb, &f);
    J_ARR(key);
    size_t sl = strlen(sep);
    for (int i = 0; i < f.n; i++) {
        size_t l = strlen(f.names[i]);
        for (const char *p = where; p && *p;) {
            const char *end = strstr(p, sep);
            size_t piece = end ? (size_t)(end - p) : strlen(p);
            if (piece >= l && strncmp(p, f.names[i], l) == 0 && (piece == l || strncmp(p + l, " (", 2) == 0)) {
                j_key(NULL);
                j_text(f.names[i]);
                break;
            }
            p = end ? end + sl : NULL;
        }
    }
    J_END_ARR();
}

/* Names that look the same but are written differently (a letter with its
 * accent as one character, or as two): each is marked, so you can tell
 * which is which (critique 0.25.0, 46). keys: each one's decomposed form,
 * a character 1, and the name itself (name_key). A name that is there twice,
 * as a file and as the folder that took its place, is one name. */
typedef struct { char **keys; int n, cap, sorted; } name_keys;

static char *name_key(const char *name, size_t *look)
{
    char *d = bd_nfd(name);
    if (!d) return NULL;
    *look = strlen(d) + 1;
    char *k = malloc(*look + strlen(name) + 1);
    if (k) sprintf(k, "%s\x01%s", d, name);
    free(d);
    return k;
}

static void keys_add(name_keys *k, const char *name)
{
    size_t look;
    char *d = name_key(name, &look);
    if (!d) return;
    if (k->n == k->cap) {
        int nc = k->cap ? k->cap * 2 : 64;
        char **more = realloc(k->keys, (size_t)nc * sizeof(char *));
        if (!more) { free(d); return; }
        k->keys = more;
        k->cap = nc;
    }
    k->keys[k->n++] = d;
    k->sorted = 0;
}

static int key_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void keys_free(name_keys *k)
{
    for (int i = 0; i < k->n; i++) free(k->keys[i]);
    free(k->keys);
    memset(k, 0, sizeof(*k));
}

/* "" or the mark for name, which another name of keys looks the same as. */
static const char *twin_mark(name_keys *k, const char *name)
{
    if (!k || !k->n) return "";
    size_t look;
    char *d = name_key(name, &look);
    if (!d) return "";
    if (!k->sorted) qsort(k->keys, (size_t)k->n, sizeof(char *), key_cmp);
    k->sorted = 1;
    int lo = 0, hi = k->n; /* the first that is not before it */
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (strncmp(k->keys[mid], d, look) < 0) lo = mid + 1;
        else hi = mid;
    }
    int other = 0;
    for (int i = lo; i < k->n && !other && strncmp(k->keys[i], d, look) == 0; i++) other = strcmp(k->keys[i] + look, name) != 0;
    int apart = look - 1 == strlen(name) && strncmp(d, name, look - 1) == 0;
    free(d);
    if (!other) return "";
    return apart ? "  [looks like another name here: its accents are separate characters]"
                 : "  [looks like another name here: its accented letters are single characters]";
}

static name_keys g_search_keys;

/* The names in the list being printed (at-risk, largest, pending), for
 * twin_mark; empty for JSON (what was left of critique 0.25.0, 46). */
static name_keys g_list_keys;
static int g_list_keys_max;

static void list_key(const char *root, const char *rel)
{
    char k[4200];
    snprintf(k, sizeof(k), "%s/%s", root, rel);
    keys_add(&g_list_keys, k);
}

static int risk_key_cb(void *ctx, const bd_risk_info *r)
{
    (void)ctx;
    if (g_list_keys_max && g_list_keys.n >= g_list_keys_max) return 1;
    list_key(r->source_name, r->rel_path);
    return 0;
}

static int pending_key_cb(void *ctx, const bd_pending_info *p)
{
    (void)ctx;
    list_key(p->source_name, p->rel_path);
    return 0;
}

static const char *list_twin(const char *root, const char *rel)
{
    if (!g_list_keys.n) return "";
    char k[4200];
    snprintf(k, sizeof(k), "%s/%s", root, rel);
    return twin_mark(&g_list_keys, k);
}

static int search_key_cb(void *ctx, const bd_search_info *r)
{
    (void)ctx;
    char k[4200];
    snprintf(k, sizeof(k), "%s/%s", r->source_name, r->rel_path);
    keys_add(&g_search_keys, k);
    return 0;
}

/* A file with no copy of its own contents on a drive to restore from, but
 * those contents are there as another file (copied or renamed and not
 * backed up yet under this name): not "no copy" (critique 0.26.0, 18). */
typedef struct { int yes; char path[4200], drives[1000]; } same_as;

static int same_find(bd_catalog *cat, int64_t node_id, same_as *sa)
{
    sa->yes = bd_same_contents(cat, node_id, sa->path, sizeof(sa->path), sa->drives, sizeof(sa->drives));
    if (sa->yes && g_json) {
        j_str("same_contents_as", sa->path);
        j_str("same_contents_on", sa->drives);
    }
    return sa->yes;
}

/* The plugged-in drives whose copy of a file as it is now is bad. */
typedef struct { char names[700]; int n; } bad_copies;

static int bad_copies_cb(void *ctx, const bd_copy_info *c)
{
    bad_copies *b = ctx;
    size_t len = strlen(b->names);
    if (c->is_current && c->media_id && c->connected && strcmp(c->copy_state, "ok") != 0)
        snprintf(b->names + len, sizeof(b->names) - len, "%s%s", b->n++ ? ", " : "", c->media_label);
    return 0;
}

static int copies_known_cb(void *ctx, const bd_copy_info *c)
{
    *(int *)ctx |= c->media_id != 0;
    return *(int *)ctx;
}

/* Some drive was given a copy of it once, whatever became of that. */
static int copies_known(bd_catalog *cat, int64_t node_id)
{
    int any = 0;
    if (cat) bd_list_copies(cat, node_id, copies_known_cb, &any);
    return any;
}

/* After a state, where that leaves its copies and what to do about it: the
 * same words in tree and search. on, older: the drives with its contents
 * now, and with an older version, as either lists them (joined by sep);
 * here: one of on is plugged in; rel: a folder's path. "" when the state
 * says it all. */
static const char *state_where(bd_catalog *cat, bd_node_state st, int64_t source_id, const char *root, const char *rel, int is_dir, int64_t node_id,
                               const char *on, int here, const char *older, const char *sep, const char *plug_in)
{
    static char out[8192];
    retired_names rn;
    same_as sa;
    char marked[2048];
    out[0] = '\0';
    /* Asked for only where no drive is named: a question for each file. */
    int unnamed = (st == BD_STATE_NOT_COUNTED && (!on || !*on)) || (st == BD_STATE_CHANGED && (!older || !*older));
    if (st == BD_STATE_BAD && !is_dir) {
        /* Which copy is bad, and where a good one is. */
        bad_copies b = {"", 0};
        bd_list_copies(cat, node_id, bad_copies_cb, &b);
        size_t n = (size_t)snprintf(out, sizeof(out), "%s%s", b.names[0] ? "on " : "", b.names);
        if (on && *on) {
            mark_drives_sep(on, sep, root, marked, sizeof(marked));
            snprintf(out + n, sizeof(out) - n, "%sa good one is on %s: plug it in, or give its folder with --drive", n ? "; " : "", marked);
        } else if (older && *older) {
            mark_drives_sep(older, sep, root, marked, sizeof(marked));
            snprintf(out + n, sizeof(out) - n, "%sonly an older version has a good one, on %s", n ? "; " : "", marked);
        } else
            snprintf(out + n, sizeof(out) - n, "%sno good one left", n ? "; " : "");
        return out;
    }
    if (st == BD_STATE_DELETED && !is_dir && (!on || !*on) && same_find(cat, node_id, &sa)) {
        snprintf(out, sizeof(out), "its contents are those of %s, on %s: restore --deleted gives them from there", sa.path, sa.drives);
        return out;
    }
    int retired = unnamed ? retired_find(cat, is_dir ? source_id : 0, is_dir ? rel : NULL, node_id, &rn) : 0;
    if (st == BD_STATE_SAME && same_find(cat, node_id, &sa)) {
        snprintf(out, sizeof(out), "its contents are those of %s, on %s: restore gives them from there", sa.path, sa.drives);
        if (older && *older) {
            size_t n = strlen(out);
            snprintf(out + n, sizeof(out) - n, "; an older version of its own is on %s", older);
        }
    } else if (st == BD_STATE_NOT_COUNTED && retired && (!on || !*on)) {
        retired_words(&rn, out, sizeof(out));
    } else if (st == BD_STATE_NOT_COUNTED && on && *on) {
        mark_drives_sep(on, sep, root, marked, sizeof(marked));
        snprintf(out, sizeof(out), "only on %s%s%s%s", marked, here ? ", plugged in" : plug_in ? "; to restore from it, plug in " : "",
                 here || !plug_in ? "" : plug_in, here || !plug_in ? "" : ", or give its folder with --drive");
    } else if (st == BD_STATE_CHANGED && older && *older) {
        mark_drives_sep(older, sep, root, marked, sizeof(marked));
        snprintf(out, sizeof(out), "only an older version has a copy, on %s%s%s", marked, plug_in ? "; to restore that, plug in " : "", plug_in ? plug_in : "");
    } else if (st == BD_STATE_CHANGED && retired) {
        size_t n = (size_t)snprintf(out, sizeof(out), "only an older version has a copy, ");
        retired_words(&rn, out + n, sizeof(out) - n);
    } else if (st == BD_STATE_OFFLINE && plug_in) {
        snprintf(out, sizeof(out), "plug in %s, or give its folder with --drive", plug_in);
    }
    return out;
}

static int print_search(void *ctx, const bd_search_info *r)
{
    (*(int *)ctx)++;
    const char *older = r->older_where ? r->older_where : "";
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", r->source_name);
        j_str("path", r->rel_path);
        j_bool("folder", r->is_dir);
        j_int("bytes", r->size);
        j_str("state", bd_node_state_name(r->state));
        j_drive_names(g_list_cat, r->where, "; ", 1);
        j_drives_not_counting("drives_not_counting", r->where, "; ", r->source_name);
        if (r->moved_from) j_str("moved_from", r->moved_from);
        if (r->moved_from && r->moved_ms) j_int("moved_ms", r->moved_ms);
        if (!r->is_dir) j_bool("connected", r->connected);
        if (older[0]) j_str("older_version_on", older);
        if (r->left_out) j_bool("left_out", 1);
        same_as sj;
        if (r->state == BD_STATE_SAME || (r->state == BD_STATE_DELETED && !r->is_dir && !r->where[0])) same_find((bd_catalog *)g_list_cat, r->node_id, &sj);
        J_END();
        return 0;
    }
    char marked[2048], marked_older[2048], rw[1400] = "";
    mark_drives_sep(r->where, "; ", r->source_name, marked, sizeof(marked));
    mark_drives_sep(older, "; ", r->source_name, marked_older, sizeof(marked_older));
    char key[4200];
    snprintf(key, sizeof(key), "%s/%s", r->source_name, r->rel_path);
    const char *twin = twin_mark(&g_search_keys, key);
    printf("%s/%s%s%s", shown_name(r->source_name), shown_name(r->rel_path), r->is_dir ? "/" : "", twin);
    const char *more = state_where((bd_catalog *)g_list_cat, r->state, r->source_id, r->source_name, r->rel_path, r->is_dir, r->is_dir ? 0 : r->node_id,
                                   r->where, r->connected, older, "; ", NULL);
    retired_names rn;
    if (r->state != BD_STATE_BAD && older[0] && r->where[0]) /* the newest version is on none plugged in (U73) */
        printf("  [%s]  the version restore gives is on %s; older version available on %s: restore-version", bd_node_state_name(r->state), marked, marked_older);
    else if (more[0]) printf("  [%s]  %s", bd_node_state_name(r->state), more);
    else if (older[0])
        printf("  [%s]  only an older version is on %s", bd_node_state_name(r->state), marked_older);
    else {
        if (!r->where[0] && !r->is_dir && retired_find(g_list_cat, 0, NULL, r->node_id, &rn)) retired_words(&rn, rw, sizeof(rw));
        printf("  [%s]  %s", r->left_out ? "left out by a skip rule, no longer backed up" : bd_node_state_name(r->state),
               r->where[0] ? marked : rw[0] ? rw : r->is_dir || !copies_known(g_list_cat, r->node_id) ? "(no copies)" : gone_unsure((bd_catalog *)g_list_cat) ? "(no good copy known so far)" : "(no good copy left)");
    }
    /* Found by its old name (U183). */
    if (r->moved_from) {
        char day[32] = "";
        if (r->moved_ms) format_day(r->moved_ms, day, sizeof(day));
        printf("  (moved or renamed from %s%s%s)", r->moved_from, day[0] ? " on " : "", day);
    }
    printf("\n");
    return 0;
}

/* Why no scan read a file as it is now, after its name in a list. */
static const char *unread_words(bd_unread_why why)
{
    return why == BD_UNREAD_NOT_YET  ? ", not read yet (the scan was stopped)"
           : why == BD_UNREAD_FAILED ? ", the scan could not read it"
           : why == BD_UNREAD_IN_USE ? ", in use, so the scan could not read it"
           : why == BD_UNREAD_CLOUD  ? ", a cloud file not on this PC"
           : why == BD_UNREAD_OLDER   ? ", an older version is here"
           : why == BD_UNREAD_MISSING ? ", not here"
                                     : "";
}

static const char *unread_word(bd_unread_why why)
{
    return why == BD_UNREAD_NOT_YET  ? "not_yet"
           : why == BD_UNREAD_FAILED ? "could_not_read"
           : why == BD_UNREAD_IN_USE ? "in_use"
           : why == BD_UNREAD_CLOUD  ? "cloud"
           : why == BD_UNREAD_OLDER   ? "older_here"
           : why == BD_UNREAD_MISSING ? "missing_here"
                                     : "";
}

/* The files no scan has read as they are now, by kind, and the first few
 * of each (critique 0.26.0, 1, 25). */
typedef struct {
    int64_t never, changed, not_yet, cloud;
    int kind, limit, shown;
    FILE *out;
} unread_say;

/* 0 not read yet, 1 never read, 2 changed and not read, 3 in the cloud. */
static int unread_kind(const bd_pending_info *p)
{
    return p->unread == BD_UNREAD_NOT_YET ? 0 : p->unread == BD_UNREAD_CLOUD ? 3 : p->changed_unread ? 2 : 1;
}

static int unread_count_cb(void *ctx, const bd_pending_info *p)
{
    unread_say *u = ctx;
    ++*(int64_t *[]){&u->not_yet, &u->never, &u->changed, &u->cloud}[unread_kind(p)];
    return 0;
}

static int unread_name_cb(void *ctx, const bd_pending_info *p)
{
    unread_say *u = ctx;
    if (unread_kind(p) != u->kind) return 0;
    if (u->shown >= u->limit) return 1;
    u->shown++;
    fprintf(u->out, "  %s/%s\n", p->source_name, shown_name(p->rel_path));
    return 0;
}

static void unread_names(bd_catalog *cat, int64_t root, unread_say *u, int kind, int64_t of)
{
    if (!u->limit) return;
    u->kind = kind;
    u->shown = 0;
    bd_files_unread_root(cat, root, unread_name_cb, u);
    if (of > u->shown) fprintf(u->out, "  ... and %lld more\n", (long long)(of - u->shown));
}

static int unread_folder_cb(void *ctx, const bd_folder_unread *f)
{
    unread_say *u = ctx;
    if (u->shown >= (u->limit ? u->limit : 5)) return 1;
    u->shown++;
    fprintf(u->out, "  %s/%s\n", f->source_name, shown_name(f->rel_path));
    return 0;
}

/* Said by every command that says how much is backed up (limit: how many
 * names of each kind; 0 none): the files no scan has read as they are now,
 * and the folders none could list. How many there are. */
static int64_t say_unread(bd_catalog *cat, int64_t root, int limit, FILE *out)
{
    unread_say u = {0};
    u.limit = limit;
    u.out = out;
    int64_t all = bd_files_unread_root(cat, root, unread_count_cb, &u), folders = bd_folders_unread(cat, root, NULL, NULL);
    if (all < 0) all = 0;
    if (folders < 0) folders = 0;
    if (u.not_yet) {
        fprintf(out, "%s not read yet, as a scan was stopped before %s: %s not backed up as %s now until a scan is\n"
                     "finished:  brodalf-cli scan %s\n",
                count_of(u.not_yet, "file is", "files are"), u.not_yet == 1 ? "it" : "them", u.not_yet == 1 ? "it is" : "they are",
                u.not_yet == 1 ? "it is" : "they are", CATT("<database>"));
        if (limit >= 20) unread_names(cat, root, &u, 0, u.not_yet); /* only in a list of files */
    }
    if (u.never) {
        fprintf(out, "%s never backed up: the scan could not read %s (in use, or no permission); at-risk lists %s\n",
                count_of(u.never, "file is", "files are"), u.never == 1 ? "it" : "them", u.never == 1 ? "it" : "them");
        unread_names(cat, root, &u, 1, u.never);
    }
    if (u.changed) {
        fprintf(out, "%s changed since a scan last read %s, and the scan could not read %s now (in use, or no permission), so\n"
                     "no drive holds %s as %s now: close the program that has %s open, or give permission, then scan\n",
                count_of(u.changed, "file", "files"), u.changed == 1 ? "it" : "them", u.changed == 1 ? "it" : "them",
                u.changed == 1 ? "it" : "them", u.changed == 1 ? "it is" : "they are", u.changed == 1 ? "it" : "them");
        unread_names(cat, root, &u, 2, u.changed);
    }
    if (u.cloud) {
        fprintf(out, "%s not on this PC, so never backed up: set %s to be kept on this PC, then scan\n",
                count_of(u.cloud, "cloud file is", "cloud files are"), u.cloud == 1 ? "it" : "them");
        unread_names(cat, root, &u, 3, u.cloud);
    }
    if (folders) {
        fprintf(out, "%s could not be looked into at the last scan, so what is new or changed in %s is not known, and not\n"
                     "backed up:\n", count_of(folders, "folder", "folders"), folders == 1 ? "it" : "them");
        u.shown = 0;
        bd_folders_unread(cat, root, unread_folder_cb, &u);
        if (folders > u.shown) fprintf(out, "  ... and %lld more\n", (long long)(folders - u.shown));
    }
    return all + folders;
}

static int not_scanned_names_cb(void *ctx, const bd_source_info *s)
{
    char *b = ctx;
    size_t n = strlen(b);
    if (s->active && s->last_scan_ms <= 0 && n < 400) snprintf(b + n, 512 - n, "%s%s", n ? ", " : "", s->name);
    return 0;
}

/* Backup roots that never finished a scan, by name (critique 0.26.0, 8). */
static void say_not_scanned(bd_catalog *cat, int64_t n, FILE *out)
{
    if (n <= 0) return;
    char names[512] = "";
    bd_list_source_rows(cat, not_scanned_names_cb, names);
    fprintf(out, "%s not finished a scan yet, so %s files are not all counted: scan to finish (%s)\n",
            count_of(n, "backup root has", "backup roots have"), n == 1 ? "its" : "their", names);
}

/* Backup roots a backup leaves out that are a problem to look at: all but
 * those set to wait for their disk. */
static int64_t roots_away(const bd_unseen *u)
{
    return u->roots_held + u->roots_not_found + u->roots_to_scan;
}

/* 1 when something in the folders is not known to the database: the views
 * that say how much is backed up then say it and end with exit 2. */
static int unseen_any(const bd_unseen *u)
{
    return u->files_not_yet || u->files_unreadable || u->files_cloud || u->files_older_here || u->files_missing_here || u->folders || u->roots_not_scanned || roots_away(u);
}

static int count_stopped_roots(void *ctx, const bd_source_info *s)
{
    if (!s->active && s->files_total > 0) ++*(int *)ctx;
    return 0;
}

static void unseen_json(const bd_unseen *u)
{
    /* Roots you stopped: their files are in none of the counts. */
    int stopped = 0;
    if (g_cat) bd_list_source_rows((bd_catalog *)g_cat, count_stopped_roots, &stopped);
    j_int("roots_stopped", stopped);
    j_int("files_not_read_yet", u->files_not_yet);
    j_int("files_could_not_read", u->files_unreadable);
    j_int("files_cloud_only", u->files_cloud);
    j_int("files_older_here", u->files_older_here);
    j_int("files_missing_here", u->files_missing_here);
    j_int("folders_could_not_read", u->folders);
    j_int("roots_not_found", u->roots_not_found);
    j_int("roots_to_scan", u->roots_to_scan);
}

/* Files changed on two PCs, or otherwise here than when they were last
 * backed up (bd_behind_get, bd_list_parted). */
static int parted_json(void *ctx, const bd_parted_info *f)
{
    if (f->kind != *(const bd_parted_kind *)ctx) return 0;
    J_OBJ(NULL);
    j_str("root", f->source_name);
    j_str("path", f->rel_path);
    if (f->kind == BD_PARTED_BOTH) {
        j_bool("deleted_here", f->not_here);
        j_int("other_version", f->version_no);
        j_int("version_here", f->version_here);
        j_str("drives", f->drives);
    } else if (f->kind == BD_PARTED_RENAMED) {
        j_str("last_path", f->other_name);
    }
    J_END();
    return 0;
}

static void behind_json(bd_catalog *cat, int64_t root)
{
    bd_behind b;
    if (bd_behind_get(cat, root, &b) == BD_OK && b.change_ms) {
        j_int("files_waiting_of_a_large_change", b.change_older + b.change_missing + b.change_both + b.change_deleted);
        j_int("large_change_files", b.change_files);
        j_int("large_change_ms", b.change_ms);
    }
    static const struct { bd_parted_kind kind; const char *key; } K[] = {
        {BD_PARTED_BOTH, "changed_in_both"}, {BD_PARTED_RENAMED, "earlier_name_here"}, {BD_PARTED_GONE, "deleted_elsewhere"}};
    for (int i = 0; i < 3; i++) {
        bd_parted_kind k = K[i].kind;
        J_ARR(K[i].key);
        bd_list_parted(cat, root, parted_json, &k);
        J_END_ARR();
    }
}

/* Files older here than their last backup, or not here (bd_list_behind). */
typedef struct { int shown, limit; FILE *out; char drives[300]; int more_drives; } behind_print;

static int print_behind(void *ctx, const bd_behind_info *f)
{
    behind_print *p = ctx;
    if (f->in_change == 1) return 0; /* said on their own (say_behind_change) */
    const char *unsure = f->in_change ? " (from around a change of many files; whether that left it so cannot be told)" : "";
    if (!p->drives[0]) snprintf(p->drives, sizeof(p->drives), "%s", f->drives);
    else if (strcmp(p->drives, f->drives) != 0) p->more_drives = 1;
    if (p->shown < p->limit) {
        p->shown++;
        const char *here = f->why == BD_UNREAD_OLDER ? "an older version is here" : "not here";
        if (f->last != BD_LAST_THERE && f->last != BD_LAST_OLDER && f->why == BD_UNREAD_OLDER)
            fprintf(p->out, "  %s/%s: %s, and no drive %s a later one\n", f->source_name, f->rel_path, here, f->may_be_there ? "is known to have" : "has");
        else if (f->last == BD_LAST_THERE || (f->last != BD_LAST_OLDER && f->may_be_there))
            fprintf(p->out, "  %s/%s: %s, v%d %s%s%s\n", f->source_name, f->rel_path, here, f->version_no, f->last == BD_LAST_THERE ? "is on " : "is on no drive known so far", f->drives, unsure);
        else if (f->last == BD_LAST_OLDER) {
            char when[32];
            format_day(f->mtime_ns / 1000000, when, sizeof(when));
            fprintf(p->out, "  %s/%s: %s; %s its last contents, v%d from %s is on %s\n", f->source_name, f->rel_path, here, f->may_be_there ? "no drive is known to have" : "no drive has",
                    f->version_no, when, f->drives);
        } else
            fprintf(p->out, "  %s/%s: %s, %s\n", f->source_name, f->rel_path, here,
                    f->last == BD_LAST_NEVER ? "and it was never backed up: no drive has it" : "and no drive has a good copy of it any more");
    }
    return 0;
}

typedef struct { int shown, limit; bd_parted_kind kind; FILE *out; } parted_print;

static int print_parted(void *ctx, const bd_parted_info *f)
{
    parted_print *p = ctx;
    if (f->kind != p->kind || f->in_change || p->shown >= p->limit) return 0;
    p->shown++;
    if (f->kind == BD_PARTED_BOTH)
        fprintf(p->out, "  %s/%s: v%d is from there, %s%s; %s\n", f->source_name, f->rel_path, f->version_no, f->drives[0] ? "on " : "and no drive has a good copy", f->drives,
                f->not_here ? "here it was deleted" : f->version_here ? "yours stays" : "yours was not read yet");
    else if (f->kind == BD_PARTED_RENAMED) fprintf(p->out, "  %s/%s: was called %s\n", f->source_name, f->rel_path, f->other_name);
    else fprintf(p->out, "  %s/%s\n", f->source_name, f->rel_path);
    return 0;
}

static void format_day(int64_t ms, char *out, size_t cap);

/* Of the files that say_behind is about, those that a change of many files at
 * once left otherwise on the drives: said first and on their own, never as
 * files that are out of date here. They are taken off b. */
static int say_behind_change(bd_behind *b, FILE *out)
{
    int64_t n = b->change_older + b->change_missing + b->change_both + b->change_deleted, here = n - b->change_missing;
    if (!n) return 0;
    char day[48];
    format_day(b->change_ms, day, sizeof(day));
    if (b->change_few)
        fprintf(out, "%s encrypted since the scan of %s, elsewhere or before the database was recovered, and backed\n"
                     "up like that; an earlier version of each does not. Ransomware begins that way too.\n", count_of(b->change_files, "file looks", "files look"), day);
    else
        fprintf(out, "%s changed or gone at once by the scan of %s, elsewhere or before the database was recovered,\n"
                     "and backed up like that. That is what ransomware encrypting files looks like.\n", count_of(b->change_files, "file was", "files were"), day);
    if (here) fprintf(out, "%s here as before that change, or older, and %s so for now\n", count_of(here, "file is", "files are"), here == 1 ? "stays" : "stay");
    if (b->change_missing) fprintf(out, "%s from that change, and not here\n", count_of(b->change_missing, "file is", "files are"));
    if (b->change_unsure)
        fprintf(out, "whether that change hit %s of these cannot be told from what is in %s: the command names %s\n", count_of(b->change_unsure, "file", "files"), b->change_unsure == 1 ? "it" : "them",
                b->change_unsure == 1 ? "it" : "each");
    fprintf(out, "if you did not make that change, take the files as they were before it:\n  brodalf-cli catch-up %s --before-change\n"
                 "only if you made it yourself, bring the files as it left them:\n  brodalf-cli catch-up %s --accept-changes\n", CATT("<database>"), CATT("<database>"));
    b->older -= b->change_older;
    b->missing -= b->change_missing;
    b->ready -= b->change_ready;
    b->both -= b->change_both;
    b->deleted -= b->change_deleted;
    return 1;
}

static void say_behind(bd_catalog *cat, int64_t root, int limit, FILE *out)
{
    bd_behind b;
    if (bd_behind_get(cat, root, &b) != BD_OK) return;
    say_behind_change(&b, out);
    int64_t n = b.older + b.missing;
    if (n) {
        char parts[128];
        if (b.older && b.missing)
            snprintf(parts, sizeof(parts), "%lld %s an older version, %lld %s not here", (long long)b.older, b.older == 1 ? "is" : "are",
                     (long long)b.missing, b.missing == 1 ? "is" : "are");
        else
            snprintf(parts, sizeof(parts), "%s %s", n == 1 ? "it" : "they", b.older ? n == 1 ? "is an older version" : "are older versions" : n == 1 ? "is not here" : "are not here");
        if (b.no_copy == n)
            fprintf(out, "%s not here, and no drive has %s: nothing brings %s back\n", count_of(n, "file is", "files are"), n == 1 ? "it" : "them", n == 1 ? "it" : "them");
        else fprintf(out, "%s not brought up to date yet: %s. The last version was backed up elsewhere,\n"
                     "or before the database was recovered or a backup root moved, or a restore has not brought it back yet;\n"
                     "nobody changed or deleted %s here\n",
                count_of(n, "file is", "files are"), parts, n == 1 ? "it" : "them");
        behind_print p;
        memset(&p, 0, sizeof(p));
        p.limit = limit;
        p.out = out;
        bd_list_behind(cat, root, print_behind, &p);
        if (n > p.shown) fprintf(out, p.shown ? "  ... and %lld more\n" : "  %lld in all\n", (long long)(n - p.shown));
        if (b.lost)
            fprintf(out, "no drive has a good copy of the last version of %s: the next scan takes %s as %s here\n", b.lost == n ? n == 1 ? "it" : "them" : count_of(b.lost, "of these", "of these"),
                    b.lost == 1 ? "it" : "them", b.lost == 1 ? "it is" : "they are");
        if (b.unlisted) {
            char names[600];
            int k = bd_unlisted_drives(cat, names, sizeof(names));
            const char *these = b.unlisted == n ? n == 1 ? "it" : "them" : count_of(b.unlisted, "of these", "of these");
            if (bd_unlisted_needs_key(cat))
                fprintf(out, "no drive is known to have the last version of %s. What is on %s is not all known yet: the names there are\n"
                             "hidden, so do this again with BRODALF_PASSPHRASE set\n", these, names);
            else
                fprintf(out, "no drive is known to have the last version of %s. Plug in %s: what is on %s is not all known yet\n", these, names, k == 1 ? "it" : "them");
        }
        if (b.only_older)
            fprintf(out, "%s back only as an older version, the last one on a drive%s\n", b.only_older == n ? n == 1 ? "it comes" : "they come" : count_of(b.only_older, "of these comes", "of these come"),
                    b.unlisted ? ", unless a drive that is not all known yet has a newer one" : ": the newest contents were never backed up, or no good copy is left");
        const char *it = b.no_copy == 1 ? "it" : "them", *was = b.no_copy == 1 ? "it was" : "they were";
        if (b.no_copy == n) fprintf(out, "if you have %s elsewhere, put %s where %s\n", it, it, was);
        else if (b.no_copy)
            fprintf(out, "%s on no drive: nothing brings %s back. If you have %s elsewhere, put %s where %s\n", count_of(b.no_copy, "of these is", "of these are"), it, it, it, was);
        int64_t none = b.lost + b.no_copy + (b.ready ? 0 : b.unlisted);
        if (none < n)
            fprintf(out, "bring %s up to date%s:  brodalf-cli catch-up %s\n",
                    n == 1 ? "it" : none ? "the others" : "them", b.ready == n - none ? "" : b.ready ? " (for the rest plug in the other drives)" : ", with the drive that has the newer ones plugged in",
                    CATT("<database>"));
        if (b.no_copy == n) fprintf(out, "or say that %s gone:  brodalf-cli catch-up %s --keep\n", n == 1 ? "it is" : "they are", CATT("<database>"));
        else if (b.lost < n)
            fprintf(out, "%s if %s right as %s here:  brodalf-cli catch-up %s --keep\n", none < n ? "or," : "or", n == 1 ? "it is" : "they are",
                    n == 1 ? "it is" : "they are", CATT("<database>"));
    }
    const struct { bd_parted_kind kind; int64_t n; } list[] = {{BD_PARTED_BOTH, b.both}, {BD_PARTED_RENAMED, b.renamed}, {BD_PARTED_GONE, b.deleted}};
    for (int i = 0; i < 3; i++) {
        if (!list[i].n) continue;
        int64_t k = list[i].n;
        if (i == 0) fprintf(out, "%s changed here, and elsewhere too, to a version that was never on this PC. Both are kept:\n", count_of(k, "file was", "files were"));
        else if (i == 1) fprintf(out, "%s an earlier name here than when last backed up:\n", count_of(k, "file has", "files have"));
        else fprintf(out, "%s here though deleted before the last backup. Delete %s here too if you do not want %s:\n", count_of(k, "file is still", "files are still"), k == 1 ? "it" : "them", k == 1 ? "it" : "them");
        parted_print p = {0, limit, list[i].kind, out};
        bd_list_parted(cat, root, print_parted, &p);
        if (k > p.shown) fprintf(out, p.shown ? "  ... and %lld more\n" : "  %lld in all\n", (long long)(k - p.shown));
        if (i == 0) fprintf(out, "put the other version beside %s%s:  brodalf-cli catch-up %s --both\n", k == 1 ? "it" : "each", b.both_ready == k ? "" : ", with the drive that has it plugged in", CATT("<database>"));
        if (i == 1 && !n) fprintf(out, "give %s the last name:  brodalf-cli catch-up %s\n", k == 1 ? "it" : "them", CATT("<database>"));
    }
    if (!n && b.both + b.renamed + b.deleted) fprintf(out, "if all is right as it is here:  brodalf-cli catch-up %s --keep\n", CATT("<database>"));
}

typedef struct { int shown, limit; const char *none_words; } risk_print;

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
        j_bool("backed_up_copies_gone", r->copies_gone);
        j_bool("same_place", r->same_place);
        j_bool("unknown_place", 0); /* before 0.20.0: a drive with no place set; such a drive is now a place of its own */
        j_str("unread", unread_word(r->unread));
        J_END();
        return 0;
    }
    char size[32];
    human_bytes(r->size, size, sizeof(size));
    if (r->copies == 0) printf("  %s: ", r->unread && r->older_copies ? "no copy as it is now" : p->none_words ? p->none_words : "no copy");
    else printf("  %d %s in %d %s: ", r->copies, r->copies == 1 ? "copy" : "copies", r->places, r->places == 1 ? "place" : "places");
    printf("%s/%s (%s)%s%s%s\n", r->source_name, shown_name(r->rel_path), size,
           r->copies_gone ? ", backed up, but its copies were found damaged, missing or unreadable, or are on a lost drive"
           : r->older_copies ? ", changed since its last backup" : "", unread_words(r->unread), list_twin(r->source_name, r->rel_path));
    return 0;
}

typedef struct { int shown; char root[256], path[1024]; int64_t bytes; } versions_print;

/* Older versions smaller than this together are no reason to leave a file
 * out of the backups (critique 0.25.0, 27). */
#define WORTH_LEAVING_OUT (1 << 20)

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
    if (!p->shown) {
        snprintf(p->root, sizeof(p->root), "%s", v->source_name);
        snprintf(p->path, sizeof(p->path), "/%s", v->rel_path);
        p->bytes = v->old_bytes;
    }
    if (!p->shown++)
        puts("Every change to a file adds a whole copy of it to your drives, and BRODALF never removes one.\n"
             "These files' older versions take the most space, most first (the space they use is on all\n"
             "your drives together):");
    char used[32], now[32];
    human_bytes(v->old_bytes, used, sizeof(used));
    human_bytes(v->size, now, sizeof(now));
    printf("  %s/%s: %s %s; size now %s\n", v->source_name, shown_name(v->rel_path),
           count_of(v->old_versions, "older version uses", "older versions use"), used, now);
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
    j_bool("read_only_at_last_backup", h->write_refused != 0);
    j_bool("gives_read_errors", h->read_errors);
    j_int("files_fit", h->files_fit);
    j_int("room_bytes", h->room_bytes);
    j_int("kept_free_bytes", h->reserve_bytes);
    j_int("holes_bytes", h->holes_bytes);
    J_END();
}

/* A drive that would help but was read-only at its last backup, for need
 * to name when it suggests no other (critique 0.23.0, U160). */
static int refused_help_cb(void *ctx, const bd_risk_help *h)
{
    if (!h->write_refused || h->read_errors) return 0;
    snprintf(ctx, 256, "%s", h->label ? h->label : "");
    return 1;
}

/* ... or that gives read errors: another drive is what is needed. */
static int failing_help_cb(void *ctx, const bd_risk_help *h)
{
    if (!h->read_errors) return 0;
    snprintf(ctx, 256, "%s", h->label ? h->label : "");
    return 1;
}

/* What to do about a drive that gives read errors. */
static void say_read_errors(const char *label)
{
    printf("\"%s\" gives read errors: do not rely on it, and back up to another drive. A loose cable or a bad port can cause\n"
           "them too: try others, then check it again\n", label);
}

static int read_errors_cb(void *ctx, const bd_media_info *m)
{
    const char *said = ctx; /* a drive named already */
    if (m->read_errors && !m->lost_ms && strcmp(m->label, said) != 0) say_read_errors(m->label);
    return 0;
}

/* What is kept free on a drive: the setting, and apart from it what
 * BRODALF's own files there need (critique 0.23.0, U50). */
static void kept_free_text(int64_t setting, int64_t all, char *out, size_t cap)
{
    char keep_s[32], own_s[32];
    human_bytes(setting > 0 ? setting : 0, keep_s, sizeof(keep_s));
    if (setting <= 0) {
        /* An extra place: no reserve_mb, only room for its own files. */
        human_bytes(all > 0 ? all : 0, own_s, sizeof(own_s));
        snprintf(out, cap, "%s for its own files there", own_s);
    } else if (all > setting) {
        human_bytes(all - setting, own_s, sizeof(own_s));
        snprintf(out, cap, "%s (reserve_mb), and %s for its own files there", keep_s, own_s);
    } else {
        snprintf(out, cap, "%s (reserve_mb)", keep_s);
    }
}

/* "only 2 of your drives count", for a goal of more copies than that. */
static void drives_counted_text(const bd_risk_unhelped_info *un, char *out, size_t cap)
{
    if (un->drives_that_count == 0) snprintf(out, cap, "no drive of yours counts");
    else snprintf(out, cap, "only %lld of your drives count%s", (long long)un->drives_that_count, un->drives_that_count == 1 ? "s" : "");
}

/* A drive that would help after one step: the test data on it read back,
 * or a check. Not "set up another drive" (critique 0.26.0, 28). */
typedef struct { const char *indent; int n, checks; int64_t most; } risk_held_ctx;

static int print_risk_held(void *ctx, const bd_risk_held *h)
{
    risk_held_ctx *c = ctx;
    c->n++;
    c->checks += h->needs_check;
    if (h->files > c->most) c->most = h->files;
    if (g_json) {
        J_OBJ(NULL);
        j_str("drive", h->label);
        j_bool("connected", h->connected);
        j_str("needs", h->needs_check ? "check" : "drive_test_read");
        j_int("files", h->files);
        J_END();
        return 0;
    }
    if (!c->indent) return 0; /* only counted */
    if (h->needs_check && g_cat && bd_media_twice_now((bd_catalog *)g_cat, h->media_id, NULL))
        printf("%s\"%s\" would help %s, but its copies do not count (see above)\n", c->indent, h->label,
               count_of(h->files, "file", "files"));
    else if (h->needs_check)
        printf(CATF("%s\"%s\" would help %s, but its copies do not count until every copy on it is checked:\n"
                    "%s  brodalf-cli check <database> \"%s\"%s\n"),
               c->indent, h->label, count_of(h->files, "file", "files"), c->indent, h->label,
               h->connected ? "" : "  (once it is plugged in)");
    else
        printf(CATF("%s\"%s\" would help %s, but test data waits on it: unplug it, plug it in again and read it back:\n"
                    "%s  brodalf-cli drive-test <database> \"%s\" read\n"),
               c->indent, h->label, count_of(h->files, "file", "files"), c->indent, h->label);
    return 0;
}

/* A root a backup leaves out, with its files short of the goal: no drive
 * can take them until it is back (critique 0.23.0, U11). */
static int print_root_away(void *ctx, const bd_root_left_out *r, int64_t files, int64_t bytes)
{
    (void)ctx;
    char size[32];
    human_bytes(bytes, size, sizeof(size));
    printf("%s (%s) of them in %s wait for it: %s; no drive can take them until then\n",
           count_of(files, "file", "files"), size, r->name ? r->name : "?", bd_root_out_text(r->why));
    return 0;
}

static int print_risk_help(void *ctx, const bd_risk_help *h)
{
    if (ctx) ++*(int *)ctx;
    if (g_json) { risk_help_json(NULL, h); return 0; }
    char size[32];
    human_bytes(h->bytes, size, sizeof(size));
    char free_s[32] = "unknown";
    if (h->free_bytes >= 0) human_bytes(h->free_bytes, free_s, sizeof(free_s));
    /* Not all of it fits: how much does, past what is kept free, and that
     * the rest needs another drive (critique 0.22.0, 21). */
    char part[400] = "";
    /* Not all of them fit, taken as the backup takes them (critique
     * 0.23.0, U19, U106): how many do, in how much room past what is kept
     * free. */
    if (!h->fits && h->free_bytes >= 0) {
        char room_s[32], keep_s[160];
        human_bytes(h->room_bytes > 0 ? h->room_bytes : 0, room_s, sizeof(room_s));
        kept_free_text(h->reserve_setting, h->reserve_bytes, keep_s, sizeof(keep_s));
        if (h->files_fit < h->files)
            snprintf(part, sizeof(part), ", room for only %lld of them (%s past what BRODALF keeps free: %s), so the rest needs "
                     "another or a bigger drive", (long long)h->files_fit, room_s, keep_s);
        else
            snprintf(part, sizeof(part), ", not enough room for all of it, so the rest needs another or a bigger drive");
    }
    if (h->read_errors) {
        printf("  %s%s%s%s: would help %lld %s (%s), but it gives read errors: do not rely on it, use another drive%s\n",
               h->label, h->location[0] ? " (kept in " : "", h->location, h->location[0] ? ")" : "", (long long)h->files,
               h->files == 1 ? "file" : "files", size, h->connected ? "  [connected]" : "");
        return 0;
    }
    if (h->write_refused) {
        /* Not a place with room: the last backup could write nothing there
         * (critique 0.23.0, U160). */
        char when[32] = "";
        format_day(h->write_refused_ms, when, sizeof(when));
        when[10] = '\0';
        printf("  %s%s%s%s: would help %lld %s (%s), but it was %s at its last backup (%s): make it writable, then back "
               "up to it%s\n",
               h->label, h->location[0] ? " (kept in " : "", h->location, h->location[0] ? ")" : "", (long long)h->files,
               h->files == 1 ? "file" : "files", size, h->write_refused == EROFS ? "read-only" : "not writable", when,
               h->connected ? "  [connected]" : "");
        return 0;
    }
    printf("  %s%s%s%s: would help %lld %s (%s), %s free%s%s%s\n", h->label, h->location[0] ? " (kept in " : "", h->location,
           h->location[0] ? ")" : "", (long long)h->files, h->files == 1 ? "file" : "files", size, free_s,
           h->fits ? ", room for all of it" : "", part, h->connected ? "  [connected]" : "");
    /* Why files bigger than the free space fit, as the preview says it
     * (what was left of critique 0.25.0, 32). */
    if (h->holes_bytes > 0) {
        char holes_s[32];
        human_bytes(h->holes_bytes, holes_s, sizeof(holes_s));
        printf("    of that, %s is empty space in files with holes, which takes no room on this drive\n", holes_s);
    }
    return 0;
}

/* The drives that help, printed; the first a backup can write to is the
 * one to suggest, as bd_suggest_drive gives it: working out what helps
 * takes seconds with 200,000 files, so it is done once. */
typedef struct { int n, have; bd_risk_help best; char label[256]; const char *heading; /* printed before the first */ } help_print;

static int print_help_best(void *ctx, const bd_risk_help *h)
{
    help_print *p = ctx;
    if (!p->have && !h->write_refused && !h->read_errors) {
        p->have = 1;
        p->best = *h;
        snprintf(p->label, sizeof(p->label), "%s", h->label ? h->label : "");
        p->best.label = p->label;
        p->best.location = "";
    }
    if (!p->n && p->heading) puts(p->heading);
    return print_risk_help(&p->n, h);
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
    j_str("disk_id", h->disk_id);
    J_END();
}

/* What the copies of the database and BRODALF's other own files take on
 * a drive or an extra place (critique 0.21.0, 3 and 14): they are never
 * removed, so they add up, one copy more at each backup. */
static void print_own(bd_catalog *cat, const bd_media_info *m, int w)
{
    bd_media_own o;
    if (m->uncounted == 5 && !m->lost_ms) return; /* wiped: nothing of it is there */
    if (!cat || bd_media_own_get(cat, m->media_id, &o) != BD_OK || o.measured_ms == 0 || o.db_copies == 0) return;
    char all[32], one[32], when[32] = "";
    human_bytes(o.db_bytes, all, sizeof(all));
    human_bytes(o.db_newest_bytes, one, sizeof(one));
    if (!o.live) {
        format_day(o.measured_ms, when, sizeof(when));
        when[10] = '\0';
    }
    printf("  %-*s%lld cop%s of the database (%s; the newest %s)%s%s\n", w, "database:", (long long)o.db_copies,
           o.db_copies == 1 ? "y" : "ies", all, one, o.live ? "" : ", as counted ", when);
    printf("  %-*sone more at each backup; none is ever removed, so they add up\n", w, "");
    if (o.db_plain && bd_catalog_file_encrypted(cat))
        printf("  %-*s%lld of them %s not encrypted: anyone with %s can open %s and read every file name in %s\n", w, "",
               (long long)o.db_plain, o.db_plain == 1 ? "is" : "are", m->secondary ? "this folder" : "this drive",
               o.db_plain == 1 ? "it" : "them", o.db_plain == 1 ? "it" : "them");
    if (o.db_old_key)
        printf("  %-*s%lld of them still unlock%s your encrypted copies with an earlier passphrase\n", w, "",
               (long long)o.db_old_key, o.db_old_key == 1 ? "s" : "");
    /* Files stop going to a drive once its free space is down to what is
     * kept for the database; from then on each new copy of the database
     * takes from that. Said before that, and with what it means: no file
     * fits (critique 0.22.0, 11). Nothing is removed. */
    int64_t more = 0;
    /* Test data that waits takes the room, and goes with the read back
     * (critique 0.26.0, 28, 30). */
    int room = m->secondary || m->lost_ms || m->space_ms <= 0 || m->drive_test == BD_DRIVE_TEST_WAITING
                   ? BD_ROOM_OK
                   : bd_room_for_copies(m->free_bytes, m->reserve_bytes, o.db_newest_bytes, &more);
    if (room != BD_ROOM_OK) {
        char fr[32], res[32];
        human_bytes(room == BD_ROOM_NO_FILES ? m->free_bytes : m->free_bytes - m->reserve_bytes, fr, sizeof(fr));
        human_bytes(m->reserve_bytes, res, sizeof(res));
        if (room == BD_ROOM_NEARLY_FULL)
            printf("  %-*salmost full: only %s free past the %s kept free for the database; once that is used,\n"
                   "  %-*sno more files fit on it: set up a bigger drive or free some space on it\n",
                   w, "warning:", fr, res, w, "");
        else {
            printf("  %-*sno files fit on it: %s free, less than the %s kept free for the database\n", w,
                   "warning:", fr, res);
            if (more == 0) printf("  %-*snot even the next copy of the database fits\n", w, "");
            else if (more < BD_ROOM_FEW_COPIES)
                printf("  %-*sonly about %lld more cop%s of the database fit%s\n", w, "", (long long)more, more == 1 ? "y" : "ies",
                       more == 1 ? "s" : "");
            int64_t try_mb = reserve_try_mb(m->free_bytes, m->reserve_bytes);
            if (try_mb)
                printf(CATF("  %-*suse a bigger drive, or, if your database is small, keep less free on every drive:\n"
                            "  %-*s  brodalf-cli option <database> reserve_mb %lldMB\n"),
                       w, "", w, "", (long long)try_mb);
            else printf("  %-*sset up a bigger drive or free some space on it\n", w, "");
        }
    }
}

/* Earlier copies of the database on the drives and extra places that the
 * change just made does not reach (critique 0.21.0, 3): turning on the
 * database's encryption leaves the plain copies plain, and a new
 * passphrase leaves the encrypted copies opening with the old one, since
 * nothing on a drive is ever overwritten or removed. old_key 0: count the
 * plain copies; 1: those that open with the earlier passphrase. */
typedef struct { bd_catalog *cat; int old_key; int64_t copies, drives, unknown; int list; int64_t lost; } earlier_ctx;

static int earlier_cb(void *ctx, const bd_media_info *m)
{
    earlier_ctx *e = ctx;
    /* A drive marked lost or broken too, with what was last counted: a
     * lost one is the usual reason for a new passphrase (critique 0.26.0,
     * 16). */
    const char *lost = !m->lost_ms ? "" : strcmp(m->lost_why ? m->lost_why : "", "broken") == 0 ? " (marked broken)" : " (marked lost)";
    bd_media_own o;
    if (bd_media_own_get(e->cat, m->media_id, &o) != BD_OK) return 0;
    if (o.measured_ms == 0) {
        bd_media_status st;
        if (bd_media_status_light(e->cat, m->media_id, &st) == BD_OK && st.catalog_revision > 0) {
            e->unknown++;
            if (e->list && !g_json)
                fprintf(msg_out(), "  %s%s%s: not counted yet (last backed up by an older BRODALF)%s\n", m->label,
                        m->secondary ? " (extra place)" : "", lost, m->lost_ms ? "" : "; plug it in and run status to count them");
        }
        return 0;
    }
    int64_t n = e->old_key ? o.db_old_key : o.db_plain;
    if (!n) return 0;
    e->copies += n;
    e->drives++;
    if (m->lost_ms) e->lost++;
    if (e->list && !g_json)
        fprintf(msg_out(), "  %s%s%s: %lld cop%s%s\n", m->label, m->secondary ? " (extra place)" : "", lost, (long long)n,
                n == 1 ? "y" : "ies", m->lost_ms ? ", as last counted" : "");
    return 0;
}

static void report_earlier_copies(bd_catalog *cat, int old_key)
{
    earlier_ctx e = {cat, old_key, 0, 0, 0, 0, 0};
    bd_list_media_light(cat, earlier_cb, &e);
    if (g_json) {
        j_int(old_key ? "earlier_copies_old_passphrase" : "earlier_copies_not_encrypted", e.copies);
        j_int("drives_with_earlier_copies", e.drives);
        j_int("lost_drives_with_earlier_copies", e.lost);
        j_int("drives_not_counted", e.unknown);
        return;
    }
    if (!e.copies && !e.unknown) return;
    if (old_key)
        /* The files' key does not change: through those copies the old
         * passphrase opens new encrypted copies too (critique 0.25.0, 11). */
        fprintf(msg_out(), "Earlier copies of the database on your drives and extra places still unlock your encrypted copies "
                           "with an earlier passphrase, for good: BRODALF never overwrites or removes anything on a drive. Your files are "
                           "encrypted with one key that does not change, and each of those copies holds it, so whoever has one "
                           "of them and an earlier passphrase can read your encrypted copies, those made from now on too. Each "
                           "also lists every file name in your backup roots and the drives that hold them.%s\n",
                e.copies ? " They are:" : "");
    else
        fprintf(msg_out(), "Earlier copies of the database on your drives and extra places stay as they were, not encrypted: "
                           "BRODALF never overwrites or removes anything on a drive. Anyone who has one of those drives or "
                           "folders can open them and read every file name in your backup roots and the drives that hold "
                           "them.%s\n",
                e.copies ? " They are:" : "");
    e.list = 1;
    e.copies = e.drives = e.unknown = 0;
    bd_list_media_light(cat, earlier_cb, &e);
    fprintf(msg_out(), "Removing them is up to you; BRODALF leaves them be.\n");
}

static void own_json(bd_catalog *cat, int64_t media_id)
{
    bd_media_own o;
    if (!cat || bd_media_own_get(cat, media_id, &o) != BD_OK || o.measured_ms == 0) return;
    j_int("database_copies", o.db_copies);
    j_int("database_copies_bytes", o.db_bytes);
    j_int("database_newest_bytes", o.db_newest_bytes);
    j_int("database_copies_not_encrypted", o.db_plain);
    j_int("database_copies_old_passphrase", o.db_old_key);
    j_int("brodalf_other_bytes", o.other_bytes);
    j_int("counted_ms", o.measured_ms);
}

static const char *drive_test_name(int state);
static int test_files_left(bd_catalog *cat, int64_t id, char *out, size_t cap);

/* bd_media_info.uncounted in words, for the JSON (full pass 0.23.0, U136). */
static const char *uncounted_name(int u, int suspect)
{
    return u == 1   ? "same_disk_as_files"
           : u == 2 ? "disk_failing"
           : u == 3 ? (suspect == 3 ? "older_copy_of_the_drive" : "id_on_another_disk")
           : u == 4 ? "failed_drive_test"
           : u == 5 ? "wiped"
           : u == 6 ? "looks_hit_by_ransomware"
           : u == 7 ? "folder_moved"
           : u == 8 ? "maybe_wiped"
           : u == 9 ? "other_disk_of_the_drive"
           : u == 10 ? "plug_in_once"
                    : "";
}

static int any_media_cb(void *ctx, const bd_media_info *m)
{
    (void)m;
    *(int *)ctx = 1;
    return 1;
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
        j_int("copies_damaged", m->copies_damaged); /* of copies; bytes_held leaves them out */
        j_int("copies_unreadable", m->copies_unreadable); /* so are these */
        j_int("bytes_held", m->bytes_held);
        j_int("oldest_check_ms", m->oldest_check_ms);
        j_int("copies_never_read_back", m->copies_unread);
        j_int("oldest_read_back_ms", m->oldest_read_back_ms);
        j_int("looked_through_ms", m->looked_ms);
        j_bool("check_due", m->check_due);
        j_str("lost", m->lost_ms ? m->lost_why : "");
        j_int("lost_ms", m->lost_ms);
        j_int("uncounted", m->uncounted);
        /* What uncounted means, and the drive test and a disk shared with
         * another drive, as status gives them (full pass 0.23.0, U136). */
        j_str("uncounted_why", uncounted_name(m->uncounted, m->suspect));
        j_bool("maybe_wiped", m->maybe_wiped && m->maybe_wiped != 3);
        if (m->maybe_wiped && m->maybe_wiped != 3) j_str("maybe_wiped_at", m->maybe_at);
        if (m->moved) j_str("folder_moved_from", m->moved_to);
        if (m->moved) j_str("folder_is_now", m->moved_from);
        j_bool("plugged_in_without_id_file", drive_without_id(cat, m) != 0);
        j_bool("wiped", m->wiped);
        j_bool("looks_hit_by_ransomware", m->hit);
        j_bool("gives_read_errors", m->read_errors);
        j_str("wiped_disk_is_now", m->wiped_set_up_new ? m->wiped_place_of : "");
        j_str("maybe_same_disk_as", m->maybe_same_disk_as ? m->maybe_same_disk_as : "");
        j_str("drive_test", drive_test_name(m->drive_test));
        j_str("same_disk_as", m->same_disk_as ? m->same_disk_as : "");
        own_json(cat, m->media_id);
        J_ARR("other_disks");
        if (cat) bd_list_other_disks(cat, m->media_id, other_json_cb, NULL);
        J_END_ARR();
        j_bool("opens_with_earlier_passphrase", cat && !m->lost_ms && bd_media_opens_with_earlier(cat, m->media_id, 0));
        j_bool("newest_recovery_key_does_not_open_it", cat && !m->lost_ms && bd_media_opens_with_earlier(cat, m->media_id, 1));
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
    /* An extra place's never count: said once (critique 0.26.0, 54). */
    else if (m->secondary && m->uncounted == 1) printf("  [on the same disk as your files%s%s]", m->same_disk_all_roots ? "" : " in ",
                                                       m->same_disk_all_roots ? "" : m->same_disk_roots);
    else if (m->uncounted == 3)
        printf(m->suspect == 3 ? "  [an older copy of the drive, or it lost what was copied to it last: its copies do not count until it is checked]"
               : m->suspect == 2 ? "  [on a different disk than before, as when a drive is cloned: its copies do not count until it is checked]"
                                 : "  [its ID was found on two disks, as when a drive is cloned: its copies do not count until it is checked]");
    else if (m->uncounted == 1 && m->same_disk_all_roots)
        printf("  [on the same disk as your files (%s): its copies do not count]", m->same_disk_roots);
    else if (m->uncounted == 1) printf("  [on the same disk as your files in %s: its copies of them do not count]", m->same_disk_roots);
    else if (m->uncounted == 2) printf("  [its health data says the disk is failing: its copies do not count]");
    else if (m->uncounted == 4) printf("  [failed the drive test: it holds less than it says; its copies do not count]");
    else if (m->uncounted == 5 && !m->lost_ms && m->wiped_set_up_new)
        printf("  [wiped: its disk is the drive \"%s\" now; its copies do not count: drive-lost marks it lost]", m->wiped_place_of);
    else if (m->hit && !m->lost_ms) printf("  [looks hit by ransomware: unplug it; its copies do not count, and nothing is written to it]");
    else if (m->uncounted == 5 && !m->lost_ms) printf("  [looks wiped: its copies are gone from it and do not count]");
    else if (m->uncounted == 7) printf("  [its BRODALF folder was moved to %s: its copies do not count until it is back at %s]", m->moved_from, m->moved_to);
    else if (m->uncounted == 10) printf("  [plug it in once, so that BRODALF sees that it is another disk than the one that looks like it: its copies count from then on]");
    else if (m->uncounted == 8 && !m->maybe_there)
        printf("  [a disk that was at %s may be it, wiped, or another one: its copies do not count until it is plugged in]", m->maybe_at);
    else if (m->uncounted == 8) printf("  [the disk at %s may be it, wiped, or another one: its copies do not count until it is plugged in, or that is settled]", m->maybe_at);
    if (m->read_errors && !m->lost_ms) printf("  [gives read errors: do not rely on it, back up to another drive]");
    if (m->maybe_same_disk_as && m->maybe_same_disk_as[0])
        printf("  [may be on the same disk as the drive \"%s\": plug both in at once to tell]", m->maybe_same_disk_as);
    if (m->ram_disk) printf("  [on a RAM disk: nothing on it outlasts a restart, so it is never suggested]");
    /* Why it does not count when it shares a disk with another drive, as
     * need's pointer to drives promises (full pass 0.23.0, U18). */
    if (!m->lost_ms && !m->secondary && m->same_disk_as && m->same_disk_as[0])
        printf(m->same_disk_volume_only ? "  [shares a volume serial number with the drive \"%s\": taken to be one disk, so copies on the "
                                          "two count as one]"
                                        : "  [on the same disk as the drive \"%s\": copies on the two count as one]",
               m->same_disk_as);
    /* Its disk's other drive was marked lost or broken: the link stays
     * (critique 0.25.0, W2). */
    if (!m->lost_ms && !m->secondary && m->same_disk_lost_as && m->same_disk_lost_as[0])
        printf("  [on the same disk as the drive \"%s\", which is marked as lost or broken: if that disk went, so did this drive]",
               m->same_disk_lost_as);
    int no_id = m->uncounted == 5 || m->maybe_wiped || m->moved ? 0 : drive_without_id(cat, m);
    if (no_id)
        printf("  [plugged in at %s, but its drive ID file is %s, so it cannot be used]", m->last_root, no_id == 2 ? "damaged" : "gone");
    printf("\n");
    if (no_id)
        printf(CATF("  put right: brodalf-cli drive <database> %s --same %s\n"), sh_word(m->last_root), sh_word(m->label));
    if (m->location && *m->location) printf("  kept in:   %s\n", m->location);
    printf("  last seen: at %s\n", m->last_root && m->last_root[0] ? m->last_root : "?");
    if (m->space_ms > 0) {
        char free_s[32], total_s[32], when[32], res[32];
        human_bytes(m->free_bytes, free_s, sizeof(free_s));
        human_bytes(m->total_bytes, total_s, sizeof(total_s));
        human_bytes(m->reserve_bytes, res, sizeof(res));
        format_day(m->space_ms, when, sizeof(when));
        printf("  space:     %s free of %s (read %s); %s kept free for the database\n", free_s, total_s, when, res);
    }
    if (m->copies > 0 && !m->lost_ms) {
        char when[32] = "never";
        if (m->looked_ms > 0) format_day(m->looked_ms, when, sizeof(when));
        printf("  looked:    every copy looked for by name and size: %s\n", when);
    }
    /* Only real read-backs are called read back (UX review 0.19.0, 4): a
     * copy never read back is said to be so, never dated by its writing. */
    /* One "read back:" line for a drive (critique 0.25.0, 45): copies
     * never read back and the oldest read-back share it. */
    if (m->copies_unread > 0 || m->oldest_read_back_ms > 0) {
        char unread[160] = "", read[160] = "";
        if (m->copies_unread > 0) {
            char when[32];
            format_day(m->oldest_unread_ms, when, sizeof(when));
            when[10] = '\0';
            snprintf(unread, sizeof(unread), "%lld cop%s never read back yet (the oldest written %s)",
                     (long long)m->copies_unread, m->copies_unread == 1 ? "y" : "ies", when);
        }
        if (m->oldest_read_back_ms > 0) {
            char when[32];
            format_day(m->oldest_read_back_ms, when, sizeof(when));
            when[10] = '\0';
            snprintf(read, sizeof(read), "%s read back longest ago was read back %s",
                     m->copies_unread > 0 ? "of the others, the copy" : "the copy", when);
        }
        printf("  read back: %s%s%s%s\n", unread, unread[0] && read[0] ? "; " : "", read,
               m->check_due ? "  (a check is due)" : "");
    }
    /* What its last backup could not write there (critique 0.23.0, U62,
     * U160, U206), as status says it. */
    bd_media_status ws;
    if (cat && bd_media_status_light(cat, m->media_id, &ws) == BD_OK) {
        char when[32] = "";
        format_day(ws.write_refused_ms, when, sizeof(when));
        when[10] = '\0';
        if (ws.write_refused == ENOSPC && ws.catalog_failed_ms)
            printf("  problem:   full at its last backup (%s): the database could not be copied to it; free some space on it\n",
                   when);
        else if (ws.write_refused && ws.write_refused != ENOSPC)
            printf("  problem:   %s at its last backup (%s): nothing could be written to it; make it writable\n",
                   ws.write_refused == EROFS ? "read-only" : "no permission to write", when);
        else if (ws.catalog_failed_ms && ws.catalog_failed_later)
            /* No backup's: a new passphrase, a new name, ... */
            printf("  problem:   the latest change to the database could not be copied to it: back up to it again\n");
        else if (ws.catalog_failed_ms)
            /* A copy that failed or was cut short (critique 0.24.0, U36). */
            printf("  problem:   the database could not be copied to it at its last backup: back up to it again\n");
        if (ws.catalog_misses && !ws.catalog_failed_ms)
            printf("  problem:   its copy of the database does not know %s on it: with this PC lost, it alone does not\n"
                   "             give %s back. Back up to it again\n", count_of(ws.catalog_misses, "copy", "copies"), ws.catalog_misses == 1 ? "it" : "them");
        else if (ws.list_missing_rev && !ws.catalog_failed_ms)
            printf("  problem:   its list of newest copies misses revision %lld of the database: back up to it again\n",
                   (long long)ws.list_missing_rev);
        if (ws.opens_with_earlier && !m->lost_ms)
            printf("  problem:   what is encrypted on it opens only with the earlier passphrase until its next backup:\n"
                   "             keep both passphrases until then\n");
        if (ws.opens_with_old_key && !m->lost_ms)
            printf("  problem:   the newest recovery key does not open what is encrypted on it until its next backup:\n"
                   "             keep the sheet from before until then\n");
    }
    if (m->drive_test == BD_DRIVE_TEST_WAITING && !m->lost_ms)
        printf(CATF("  test:      test data waits on it to be read back: unplug it, plug it in again and run\n"
                    "             drive-test <database> \"%s\" read (nothing is backed up to it until then)\n"), m->label);
    char left[600];
    if (cat && !m->secondary && test_files_left(cat, m->media_id, left, sizeof(left))) printf("  test:      %s\n", left);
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
        /* Nothing that lasts tells its disk: said, not left to be found
         * out (critique 0.25.0, 4). */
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
    if (m->disk_untold && !m->lost_ms)
        printf("  note:      the disk says no serial number and has no partition table ID, so a drive on another\n"
               "             partition of it cannot be told apart from one on another disk unless the two are\n"
               "             plugged in together\n");
    char held[32];
    human_bytes(m->bytes_held, held, sizeof(held));
    /* Good copies in both figures (critique 0.26.0, 68). */
    printf("  copies:    %lld (%s)", (long long)(m->copies - m->copies_damaged - m->copies_unreadable), held);
    if (m->copies_damaged)
        printf(", and %s found damaged when last read", count_of(m->copies_damaged, "copy", "copies"));
    if (m->copies_unreadable) printf(", and %s that could not be read", count_of(m->copies_unreadable, "copy", "copies"));
    putchar('\n');
    print_own(cat, m, 11);
    int in = 12;
    if (cat) bd_list_other_disks(cat, m->media_id, print_other_cb, &in);
    putchar('\n');
    return 0;
}

static const char *marker(bd_node_state s, int here)
{
    if (s == BD_STATE_NOT_COUNTED && here) return "   "; /* a restore reads it, as one that is available */
    static const char *const M[BD_STATE_COUNT] = {
        [BD_STATE_AVAILABLE] = "   ",   [BD_STATE_AVAILABLE_OLDER] = " ~ ", [BD_STATE_PARTIAL] = " + ", [BD_STATE_OFFLINE] = " . ",
        [BD_STATE_NO_COPY] = " . ",     [BD_STATE_PLACE_ONLY] = " . ",      [BD_STATE_BAD] = " ! ",     [BD_STATE_DELETED] = " x ",
        [BD_STATE_NOT_COUNTED] = " . ", [BD_STATE_CHANGED] = " ~ ",         [BD_STATE_SAME] = " . ",
    };
    return (unsigned)s < BD_STATE_COUNT ? M[s] : " ? ";
}

/* keys: the names in the folder listed, to mark those that look the same
 * (critique 0.25.0, 46). */
typedef struct { bd_catalog *cat; bd_tree *tree; int depth; name_keys *keys; const char *root; int left_out; /* in a folder that is left out, which says why */ } tree_ctx;

static void print_node(const tree_ctx *t, const bd_node_info *n);

/* What is in a folder of the tree. */
static void print_children(const tree_ctx *up, int64_t node_id, int left_out)
{
    bd_tree_list l;
    if (bd_tree_children(up->tree, node_id, &l) != BD_OK) return;
    name_keys keys;
    memset(&keys, 0, sizeof(keys));
    if (!g_json)
        for (size_t i = 0; i < l.n; i++) keys_add(&keys, l.v[i].name);
    tree_ctx t = {up->cat, up->tree, up->depth + 1, &keys, up->root, up->left_out || left_out};
    for (size_t i = 0; i < l.n; i++) print_node(&t, &l.v[i]);
    keys_free(&keys);
    bd_tree_list_free(&l);
}

/* tree: of the files counted as available, those of which only an older
 * version is there; and of all, the others no drive that counts holds as
 * they are now. */
static const char *older_words(int64_t older, int64_t files, int64_t backed_up, int64_t not_counted)
{
    static char buf[192];
    size_t n = 0;
    int64_t rest = files - backed_up - older;
    buf[0] = '\0';
    if (older > 0) n += (size_t)snprintf(buf, sizeof(buf), ", %lld only as an older version", (long long)older);
    /* Copied, but only to a drive whose copies do not count: it may be here. */
    if (not_counted > rest) not_counted = rest;
    if (not_counted > 0) n += (size_t)snprintf(buf + n, sizeof(buf) - n, ", %lld on no drive that counts", (long long)not_counted);
    else not_counted = 0;
    if (rest > not_counted) snprintf(buf + n, sizeof(buf) - n, ", %lld not backed up", (long long)(rest - not_counted));
    return buf;
}

static void print_node(const tree_ctx *t, const bd_node_info *n)
{
    if (g_json) {
        J_OBJ(NULL);
        j_str("name", n->name);
        j_bool("folder", n->is_dir);
        j_str("state", bd_node_state_name(n->state));
        if (n->is_dir) {
            j_int("files", n->files_total);
            j_int("files_available", n->files_available);
            j_int("files_older_only", n->files_older_only); /* of files_available */
            j_int("files_backed_up", n->files_backed_up);
            /* What is in it now is not known: files is as last listed. */
            if (n->unread) j_bool("could_not_be_opened", 1);
        } else {
            j_int("bytes", n->size);
            j_bool("connected", n->copies_on_plugged && *n->copies_on_plugged);
            j_int("version", n->version_no);
            j_int("versions", n->version_count);
            if (n->efs) j_bool("encrypted_by_windows", 1);
            if (n->data_bytes >= 0) j_int("data_bytes", n->data_bytes);
        }
        /* One that looks wiped is none to plug in. */
        retired_names wn;
        if (n->offline_media_label)
            j_str(retired_find(t->cat, n->is_dir ? n->source_id : 0, n->is_dir ? n->rel_path : NULL, n->is_dir ? 0 : n->node_id, &wn) &&
                          retired_named(&wn, n->offline_media_label) == 2 ? "on_wiped_drive" : "plug_in", n->offline_media_label);
        bd_left_out_why why;
        if (n->left_out) j_bool("left_out", 1);
        if (n->left_out && n->unread) j_bool("not_on_this_pc", 1);
        if (n->left_out && !t->left_out && bd_left_out_why_get(t->cat, n->source_id, n->rel_path, n->is_dir, &why)) {
            j_str("left_out_by", why.line);
            j_bool("left_out_by_own_list", why.own);
            if (*why.from) j_str("left_out_by_came_from", why.from);
            bd_left_out_why_free(&why);
        }
        same_as sj;
        if (n->state == BD_STATE_SAME) same_find(t->cat, n->node_id, &sj);
        if (n->older_on && *n->older_on) j_str("older_version_on", n->older_on);
        if (n->is_dir) {
            J_ARR("children");
            print_children(t, n->node_id, n->left_out);
            J_END_ARR();
        }
        J_END();
        return;
    }
    printf("%s%*s%s%s%s", n->left_out ? " - " : marker(n->state, n->copies_on_plugged && *n->copies_on_plugged), t->depth * 2, "", shown_name(n->name), n->is_dir ? "/" : "",
           twin_mark(t->keys, n->name));
    int never = n->left_out && n->node_id < 0; /* and nobody looked into it */
    if (never)
        ;
    else if (n->is_dir && n->unread && !n->files_total)
        printf("  (could not be opened at the last scan: nothing in it is backed up)");
    else if (n->is_dir && n->unread)
        printf("  (could not be opened at the last scan; of the %s known from before, %lld available%s)",
               count_of(n->files_total, "file", "files"), (long long)n->files_available, older_words(n->files_older_only, n->files_total, n->files_backed_up, n->files_not_counted));
    else if (n->is_dir)
        printf("  (%lld of %lld available%s)", (long long)n->files_available, (long long)n->files_total, older_words(n->files_older_only, n->files_total, n->files_backed_up, n->files_not_counted));
    if (!n->is_dir && n->version_count > 1) printf("  v%d", n->version_no);
    if (!n->is_dir && n->efs) printf("  (encrypted by Windows)");
    if (!n->is_dir && !never && n->data_bytes >= 0) {
        char data[32];
        human_bytes(n->data_bytes, data, sizeof(data));
        printf("  (%s of data, the rest empty)", data);
    }
    /* Not deleted: left out by a rule (U142). */
    if (n->left_out) {
        bd_left_out_why why;
        printf("  [left out by a skip rule, %s", never ? "not backed up" : "no longer backed up");
        if (!t->left_out && bd_left_out_why_get(t->cat, n->source_id, n->rel_path, n->is_dir, &why)) {
            printf(": %s", why.line);
            if (*why.from) printf(", its new name; the line %s left it out before", why.from);
            else if (why.own) printf(" on this root's own list");
            bd_left_out_why_free(&why);
        }
        if (n->unread) printf("; not on this PC: a restore brings it as it was then");
    }
    else if (n->state != BD_STATE_AVAILABLE && n->state != BD_STATE_PARTIAL) {
        const char *more = state_where(t->cat, n->state, n->source_id, t->root, n->rel_path, n->is_dir, n->is_dir ? 0 : n->node_id, n->copies_on,
                                       n->copies_on_plugged && *n->copies_on_plugged, n->older_on, ", ", n->offline_media_label);
        printf("  [%s%s%s", bd_node_state_name(n->state), more[0] ? ": " : "", more);
    }
    if (n->state != BD_STATE_AVAILABLE && n->state != BD_STATE_PARTIAL) printf("]");
    printf("\n");
    if (n->is_dir) print_children(t, n->node_id, n->left_out);
}

/* The drives on the same disk as a root's files, which hold copies: in
 * the tree those copies show as available, so the root says they do not
 * count (critique 0.25.0, 41). */
typedef struct { const char *root; char names[1000]; int n; } same_disk_names;

static int same_disk_names_cb(void *ctx, const bd_media_info *m)
{
    same_disk_names *d = ctx;
    if (m->secondary || m->lost_ms || m->copies <= 0 || !m->same_disk_roots || !m->same_disk_roots[0]) return 0;
    if (!m->same_disk_all_roots && !root_in_list(m->same_disk_roots, d->root)) return 0;
    size_t len = strlen(d->names);
    snprintf(d->names + len, sizeof(d->names) - len, "%s\"%s\"", d->n++ ? ", " : "", m->label);
    return 0;
}

static int print_tree_source(void *ctx, const bd_source_info *info)
{
    bd_catalog *cat = ctx;
    tree_ctx t = {cat, NULL, 0, NULL, info->name, 0};
    bd_tree_open(cat, info->source_id, &t.tree);
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", info->name);
        j_str("path", info->path);
        j_int("files", info->files_total);
        j_int("files_available", info->files_available);
        j_int("files_older_only", info->files_older_only); /* of files_available */
        j_int("files_backed_up", info->files_backed_up);
        {
            same_disk_names sd;
            memset(&sd, 0, sizeof(sd));
            sd.root = info->name;
            bd_list_media(cat, same_disk_names_cb, &sd);
            j_bool("copies_on_same_disk_drive", sd.n > 0);
            bd_unseen us;
            if (bd_unseen_get(cat, info->source_id, &us) == BD_OK) j_int("folders_not_opened", us.folders);
        }
        J_ARR("children");
        if (t.tree) print_children(&t, 0, 0);
        J_END_ARR();
        J_END();
        bd_tree_close(t.tree);
        return 0;
    }
    printf("%s  (%s)  %lld of %lld available%s", info->name, info->path, (long long)info->files_available,
           (long long)info->files_total, older_words(info->files_older_only, info->files_total, info->files_backed_up, info->files_not_counted));
    bd_unseen us;
    if (bd_unseen_get(cat, info->source_id, &us) == BD_OK && us.folders)
        printf(", and %s could not be opened: what is in %s now is not known", count_of(us.folders, "folder", "folders"),
               us.folders == 1 ? "it" : "them");
    if (info->offline_media_label && info->state == BD_STATE_OFFLINE) printf(", copies on %s", info->offline_media_label);
    printf("\n");
    same_disk_names sd;
    memset(&sd, 0, sizeof(sd));
    sd.root = info->name;
    bd_list_media(cat, same_disk_names_cb, &sd);
    if (sd.n)
        printf("  (copies on %s are on the same disk as these files, so they do not count: one disk failure would lose\n"
               "  both; a restore reads them all the same)\n", sd.names);
    if (t.tree) print_children(&t, 0, 0);
    bd_tree_close(t.tree);
    return 0;
}

/* A good copy of some version of the file is on a drive that counts, or on
 * one plugged in now. */
static int restorable_cb(void *ctx, const bd_copy_info *c)
{
    if (c->media_id && strcmp(c->copy_state, "ok") == 0 && (c->connected || !c->media_lost)) *(int *)ctx = 1;
    return 0;
}

static int restorable_now(bd_catalog *cat, int64_t node_id)
{
    int ok = 0;
    bd_list_copies(cat, node_id, restorable_cb, &ok);
    return ok;
}

/* 1 when the drive is marked broken, 0 lost (or not known). */
typedef struct { int64_t id; int broken; } why_find;

static int why_cb(void *ctx, const bd_media_info *m)
{
    why_find *w = ctx;
    if (m->media_id == w->id && m->lost_why && strcmp(m->lost_why, "broken") == 0) w->broken = 1;
    return 0;
}

static int media_lost_why(int64_t media_id)
{
    why_find w = {media_id, 0};
    if (g_list_cat) bd_list_media_light(g_list_cat, why_cb, &w);
    return w.broken;
}

/* versions: why no scan has read a file yet. */
typedef struct { int64_t node_id; bd_unread_why why; } unread_find;

static int unread_find_cb(void *ctx, const bd_pending_info *p)
{
    unread_find *u = ctx;
    if (p->node_id == u->node_id) u->why = p->unread;
    return u->why != 0;
}

/* versions: the version a restore brings back now (U40, U41). */
static int64_t g_restore_vid;
typedef struct { int64_t vid; int no, cur_no, unread; } vno_find; /* unread: cur_no, when the file changed since unread */

static int vno_cb(void *ctx, const bd_copy_info *c)
{
    vno_find *f = ctx;
    if (c->version_id == f->vid) f->no = c->version_no;
    if (c->is_current) f->cur_no = c->version_no;
    if (c->changed_unread) f->unread = c->version_no;
    return 0;
}

static int print_copy(void *ctx, const bd_copy_info *c)
{
    (void)ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_int("version", c->version_no);
        j_bool("current", c->is_current && !c->changed_unread);
        if (c->changed_unread) j_bool("changed_since_read", 1);
        j_bool("restore_gives", g_restore_vid && c->version_id == g_restore_vid);
        j_int("bytes", c->size);
        j_str("checksum", c->hash);
        j_int("modified_ms", c->mtime_ns / 1000000);
        j_int("first_seen_ms", c->first_seen_ms);
        if (c->media_id) {
            j_str("drive", c->media_label);
            j_str("path_on_drive", c->path_on_media);
            j_str("copy", c->copy_state);
            j_bool("connected", c->connected);
            j_bool("encrypted", c->encrypted);
            j_bool("drive_lost", c->media_lost);
            j_bool("read_back", c->read_back);
            j_bool("failed_drive_test", c->test_failed);
            j_bool("same_disk_as_files", c->same_disk);
            j_bool("drive_not_counted", c->uncounted != 0);
            j_bool("extra_place", c->extra_place);
            /* All of the above in one word. */
            j_bool("counts", strcmp(c->copy_state, "ok") == 0 && !c->media_lost && !c->test_failed && !c->same_disk && !c->uncounted && !c->extra_place);
            j_str("kept_in", c->media_location);
        }
        J_END();
        return 0;
    }
    printf("v%-3d %s %12lld bytes  %.16s...", c->version_no, c->is_current && !c->changed_unread ? "current" : "       ", (long long)c->size, c->hash);
    /* Which is from when: two edits of one size are told apart by it. */
    char mod[48], found[48];
    format_when(c->mtime_ns / 1000000, "%Y-%m-%d %H:%M:%S", mod, sizeof(mod));
    format_day(c->first_seen_ms, found, sizeof(found));
    printf("  modified %s, found %s", mod, found);
    if (c->media_id)
        printf("  on %s (%s%s%s%s%s%s%s%s%s) %s", c->media_label, strcmp(c->copy_state, "unreadable") == 0 ? "could not be read" : c->copy_state, c->connected ? ", connected" : ", offline",
               c->read_back || strcmp(c->copy_state, "ok") != 0 ? "" : ", not read back yet", c->encrypted ? ", encrypted" : "",
               c->media_lost ? (media_lost_why(c->media_id) ? ", drive marked broken" : ", drive marked lost") : "",
               c->test_failed ? ", drive failed the drive test: does not count" : "",
               /* As export says it (critique 0.25.0, 41). */
               c->media_lost || c->test_failed ? ""
               : c->extra_place                ? ", extra place: does not count"
               : c->same_disk                  ? ", same disk as your files: does not count"
               : c->uncounted == 5             ? ", drive looks wiped"
               : c->uncounted == 7             ? ", its BRODALF folder was moved: does not count"
               : c->uncounted == 9             ? ", the drive's other disk: does not count"
               : c->uncounted == 8             ? ", the drive may be wiped: does not count until it is plugged in"
               : c->uncounted == 10            ? ", counts once the drive was plugged in"
               : c->uncounted                  ? ", does not count (drives says why)"
                                               : "",
               c->media_location[0] ? ", kept in " : "", c->media_location,
               shown_name(c->path_on_media));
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

/* How long ago the time ms was, in the unit that says it best: hours, from
 * two days on days, then months, then years. */
static const char *age_words(int64_t ms)
{
    int64_t days = ((int64_t)time(NULL) * 1000 - ms) / 86400000;
    if (days < 2) return count_of(((int64_t)time(NULL) * 1000 - ms) / 3600000, "hour", "hours");
    if (days < 61) return count_of(days, "day", "days");
    if (days < 730) return count_of(days * 100 / 3044, "month", "months");
    return count_of(days * 100 / 36525, "year", "years");
}

/* Such a scan: how old it is, in words; 0 when it is not. */
static const char *scan_old_words(int64_t scan_ms)
{
    static char out[96];
    if (!bd_is_old(scan_ms, SCAN_OLD_HOURS * 3600000LL)) return NULL;
    int64_t hours = ((int64_t)time(NULL) * 1000 - scan_ms) / 3600000;
    if (hours >= SCAN_OLD_HOURS) snprintf(out, sizeof(out), "%s old", age_words(scan_ms));
    else snprintf(out, sizeof(out), "of a time not known (the clock of this PC was wrong then)");
    return out;
}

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
    const char *old = scan_old_words(last_scan_ms);
    if (old) printf("that scan is %s: files changed since are backed up once a scan finds them (scan first)\n", old);
}

/* What is said of the files is as the last scan found them: as of when, with
 * every count of what has its copies, unless that was just now. */
#define SCAN_NOW_MS 60000
static void say_scan_when(bd_catalog *cat)
{
    int64_t ms = bd_oldest_scan_ms(cat), hours = ((int64_t)time(NULL) * 1000 - ms) / 3600000;
    if (g_json || !bd_is_old(ms, SCAN_NOW_MS)) return;
    char when[32];
    format_day(ms, when, sizeof(when));
    if (hours >= SCAN_OLD_HOURS)
        printf("this is as of the scan of %s, %s ago: files changed since are not counted (scan first)\n", when, age_words(ms));
    else if (scan_old_words(ms))
        printf("this is as of a scan %s: files changed since are not counted (scan first)\n", scan_old_words(ms));
    else
        printf("this is as of the scan of %s: files changed since are not counted (scan first)\n", when);
}

/* The drives whose copies count, by when every copy on them was last looked
 * for (bd_media_info.looked_ms). */
typedef struct { char label[200]; int64_t ms; int old; } looked_drive;
typedef struct { looked_drive v[64]; int n, old; } looked_drives;

static int looked_cb(void *ctx, const bd_media_info *m)
{
    looked_drives *l = ctx;
    if (l->n >= 64 || m->copies <= 0 || m->lost_ms || why_not_counted(m, NULL)) return 0;
    looked_drive *d = &l->v[l->n++];
    snprintf(d->label, sizeof(d->label), "%s", m->label);
    d->ms = m->looked_ms;
    d->old = m->connected ? !m->looked_since_plugged : bd_is_old(d->ms, (int64_t)24 * 3600 * 1000);
    l->old += d->old;
    return 0;
}

static int by_looked(const void *a, const void *b)
{
    int64_t x = ((const looked_drive *)a)->ms, y = ((const looked_drive *)b)->ms;
    return x < y ? -1 : x > y;
}

/* When all copies on the drives that count were last looked for, of the drive
 * where that is longest ago (0: never). */
static int64_t looked_longest_ago(bd_catalog *cat)
{
    looked_drives *l = calloc(1, sizeof(*l));
    int64_t ms = 0;
    if (!l) return 0;
    bd_list_media(cat, looked_cb, l);
    if (l->n) qsort(l->v, (size_t)l->n, sizeof(l->v[0]), by_looked);
    if (l->n) ms = l->v[0].ms;
    free(l);
    return ms;
}

/* What is said of copies is as each drive was when it was last looked
 * through: as of when, unless this command did it, or it was today and the
 * drive is not plugged in. */
static void say_looked_when(bd_catalog *cat)
{
    enum { NAMED = 3 };
    looked_drives *l = g_json ? NULL : calloc(1, sizeof(*l));
    if (!l) return;
    bd_list_media(cat, looked_cb, l);
    if (l->old) {
        qsort(l->v, (size_t)l->n, sizeof(l->v[0]), by_looked);
        printf("copies are counted as each drive was when last looked through:");
        int named = 0;
        for (int i = 0; i < l->n; i++) {
            if (!l->v[i].old) continue;
            if (named == NAMED) {
                printf(" and %d more", l->old - NAMED);
                break;
            }
            char when[32] = "never";
            if (l->v[i].ms > 0) format_day(l->v[i].ms, when, sizeof(when));
            printf("%s \"%s\" %s", named++ ? "," : "", l->v[i].label, when);
        }
        puts("\n(a backup to a drive, or a check of it, looks for every copy on it)");
    }
    free(l);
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
        if (r->why == BD_ROOT_HELD) {
            j_int("files_gone", r->files_gone);
            j_int("files_unknown", r->files_new);
            j_bool("may_be_ransomware", bd_root_replaced(r->files_gone, r->files_new));
        }
        if (r->why == BD_ROOT_SKIP_AWAY) j_int("skip_lines_away", r->lines_away);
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

/* Right after a drive is set up: when its free space is no more than what
 * is kept free on every drive for the database, nothing will ever fit on
 * it, so say so now, not first at a backup that copies nothing (UX review
 * 2). */
/* The size of a file, or -1. */
static int64_t file_size(const char *path)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fa;
    wchar_t *w = wide_path(path);
    int ok = w && GetFileAttributesExW(w, GetFileExInfoStandard, &fa);
    free(w);
    return ok ? (int64_t)(((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : -1;
#else
    struct stat st;
    return stat(path, &st) == 0 ? (int64_t)st.st_size : -1;
#endif
}

/* The reserve_mb that would let files fit on a drive with free_bytes free
 * where reserve_bytes are kept: a quarter of the free space, when that is
 * below what is kept now and still leaves room for ten copies of the
 * database (at least 1 MB); 0 when only a bigger drive helps (critique
 * 0.22.0, 21). One answer for setup and status (full pass 0.23.0, U123). */
static int64_t reserve_try_mb(int64_t free_bytes, int64_t reserve_bytes)
{
    const int64_t mb = 1024 * 1024;
    int64_t db = g_cat_path ? file_size(g_cat_path) : -1;
    int64_t floor_mb = db > 0 ? (db * 10 + mb - 1) / mb : 1, try_mb = free_bytes / 4 / mb;
    if (floor_mb < 1) floor_mb = 1;
    return db > 0 && try_mb >= floor_mb && try_mb * mb < reserve_bytes ? try_mb : 0;
}

static void tell_nothing_fits(bd_catalog *cat, int64_t media_id)
{
    bd_backup_preview_info p;
    if (bd_backup_preview(cat, media_id, 0, &p) != BD_OK || p.free_bytes < 0 || !p.nothing_fits || p.no_file_fits) return;
    char fr[32], keep[32];
    human_bytes(p.free_bytes, fr, sizeof(fr));
    /* The setting, as drives and status say it, where that alone leaves no
     * room (critique 0.26.0, 47). */
    human_bytes(p.reserve_setting > 0 && p.free_bytes <= p.reserve_setting ? p.reserve_setting : p.reserve_bytes, keep, sizeof(keep));
    /* Keeping less free helps only with a value below what is kept now
     * that still leaves room for files and for the database's copies (ten
     * of it, at least 1 MB): a quarter of the free space, when that is so.
     * Otherwise only a bigger drive helps (critique 0.22.0, 21). */
    int64_t try_mb = reserve_try_mb(p.free_bytes, p.reserve_bytes);
    if (try_mb)
        fprintf(stderr,
                "brodalf: warning: this drive has %s free, but BRODALF keeps %s free on each drive for its database,\n"
                "so nothing will fit on it. Use a bigger drive, or, if your database is small, keep less free on every\n"
                "drive:  brodalf-cli option %s reserve_mb %lldMB\n",
                fr, keep, CATT("<database>"), (long long)try_mb);
    else
        fprintf(stderr,
                "brodalf: warning: this drive has %s free, but BRODALF keeps %s free on each drive for its database,\n"
                "so nothing will fit on it. Use a bigger drive\n",
                fr, keep);
}

/* The many-files-changed warning was said already in this command. */
static int g_mass_said;

typedef struct { int64_t n, first_ms; } burst_seen;

static int burst_seen_cb(void *ctx, const bd_changed_info *c)
{
    burst_seen *b = ctx;
    b->n++;
    if (c->changed_ms > 0 && (!b->first_ms || c->changed_ms < b->first_ms)) b->first_ms = c->changed_ms;
    return 0;
}

/* After a mass-change warning: how to put the files back as they were
 * before it, only those (U27, U111), and, when most of them were deleted,
 * how to say they were meant to go (U63). The files of an earlier, smaller
 * burst of it are named too (critique 0.25.0, 6). */
static void mass_change_hint(int64_t changed, int64_t deleted)
{
    burst_seen bs = {0, 0};
    if (g_cat) bd_list_earlier_burst((bd_catalog *)g_cat, burst_seen_cb, &bs, NULL);
    if (bs.n) {
        char when[32];
        format_day(bs.first_ms, when, sizeof(when));
        printf("%s rewritten %s, in the week before: an earlier burst, too small to warn\n"
               "about, that was backed up. changed lists %s too, and the restore below puts %s back as\n"
               "%s before it\n",
               count_of(bs.n, "more file was", "more files were"), when, bs.n == 1 ? "it" : "them", bs.n == 1 ? "it" : "them",
               bs.n == 1 ? "it was" : "they were");
    }
    printf("and put them back as they were before the change (only those files, from the drives that\n"
           "hold their earlier versions) with\n"
           "  brodalf-cli restore %s <folder to restore to> --changed\n",
           CATT("<database>"));
    if (g_cat) say_held_not_in((bd_catalog *)g_cat);
    int64_t before = 0;
    if (g_cat && bd_list_gone_before((bd_catalog *)g_cat, 0, NULL, NULL, &before) == BD_OK && before)
        printf("It also puts back %s deleted from %s earlier, before backups that went through\n"
               "since (changed lists %s)\n",
               count_of(before, "file", "files"), before == 1 ? "its folder" : "their folders", before == 1 ? "it" : "them");
    if (deleted * 2 > changed)
        printf("Most of them are gone from their folder. If you deleted them yourself, back up with\n"
               "--accept-changes, or mark them as seen with deleted-ack (brodalf-cli deleted %s lists\n"
               "them): either way no drive stops for them any more\n",
               CATT("<database>"));
}

/* A backup met the change, and no drive has any of its files as it was: there is
 * nothing to put back or to compare with. 1 when that was said. */
static int mass_met(int64_t n, const char *begin)
{
    int64_t held = 0, changed = 0;
    int mass = 0;
    if (!g_cat || !bd_mass_change_met((bd_catalog *)g_cat) || bd_mass_change((bd_catalog *)g_cat, &held, &changed, NULL, &mass) != BD_OK) return 0;
    if (n < changed) n = changed;
    printf("%s%s changed at once while a backup ran, and no drive has %s as %s before. That is what\n"
           "ransomware encrypting your files looks like: open some of them. If they are not as you know them,\n"
           "unplug your backup drives now, and plug one in only once this PC is clean. Do not back up\n",
           begin, count_of(n, "file", "files"), n == 1 ? "it" : "them", n == 1 ? "it was" : "they were");
    return 1;
}

/* Many files changed at once, as a scan finds it: the warning, naming no
 * drive (the one with the most copies may hold an earlier, smaller burst,
 * U111), and how to look and put them back. 1 when it was said. */
static int mass_warning(bd_catalog *cat)
{
    int64_t held = 0, held_changed = 0, held_deleted = 0;
    int mass = 0;
    bd_mass_change(cat, &held, &held_changed, &held_deleted, &mass);
    if (!mass) return 0;
    g_mass_said = 1;
    if (mass_met(held_changed, "WARNING: ")) return 1;
    if (held_changed > held)
        printf("WARNING: %lld files changed at once, and not all of them are on a drive as they were before. That is\n"
               "what ransomware encrypting your files looks like. If you did not do this, unplug your backup drives\n"
               "now, and plug one in only once this PC is clean. Do not back up; look at them with\n", (long long)held_changed);
    else
        printf("WARNING: %lld of the %lld files your drives hold have different contents now or are gone from\n"
               "their folder, all since their last backup. That is what ransomware encrypting your files looks\n"
               "like. If you did not do this, unplug your backup drives now, and plug one in only once this PC is\n"
               "clean. Do not back up; look at them with\n", (long long)held_changed, (long long)held);
    printf("  brodalf-cli changed %s\n", CATT("<database>"));
    mass_change_hint(held_changed, held_deleted);
    return 1;
}

/* label: the drive's name, when there are several; cat: to list the
 * roots left out (NULL: not listed). */
/* No file to copy, of n, fits on a drive: "... on it" follows. */
static const char *none_fit_words(int64_t n)
{
    static char b[80];
    if (n == 1) snprintf(b, sizeof(b), "the 1 file to copy does not fit");
    else snprintf(b, sizeof(b), "none of the %lld files to copy fit", (long long)n);
    return b;
}

/* What comes of the files that do not fit on a drive: nothing, when every
 * file has its copies already. They are called what: "it" or "they", or
 * "the files" and the like. */
static int every_file_at_goal(bd_catalog *cat);
static const char *no_room_then(bd_catalog *cat, const char *what)
{
    static char b[160];
    if (cat && every_file_at_goal(cat)) snprintf(b, sizeof(b), "every file has the copies you want on your other drives, so nothing waits");
    else snprintf(b, sizeof(b), "%s wait%s for another drive", what, strcmp(what, "it") == 0 ? "s" : "");
    return b;
}

static void print_preview(bd_catalog *cat, const char *label, const bd_backup_preview_info *p)
{
    if (g_json) {
        J_OBJ(NULL);
        if (label) j_str("drive", label);
        if (p->refused_why) j_str("refused", p->refused_why);
        j_int("files_to_copy", p->refused_why ? 0 : p->files_to_copy);
        j_int("bytes_to_copy", p->bytes_to_copy);
        j_int("bytes_empty_space", p->holes_bytes);
        j_int("files_new", p->files_new);
        j_int("files_changed", p->files_changed);
        j_int("files_again", p->files_again);
        j_int("files_to_encrypt", p->files_to_encrypt);
        j_int("free_bytes", p->free_bytes);
        j_int("leftover_bytes", p->leftover_bytes);
        j_bool("free_is_current", p->free_is_current);
        j_int("reserve_bytes", p->reserve_bytes);
        j_int("reserve_setting_bytes", p->reserve_setting);
        j_bool("nothing_fits", p->nothing_fits);
        j_bool("no_file_fits", p->no_file_fits);
        if (p->no_file_fits) j_int("room_bytes", p->room_bytes);
        j_int("bytes_short", p->bytes_short);
        j_int("files_wont_fit", p->files_wont_fit);
        j_int("bytes_wont_fit", p->bytes_wont_fit);
        j_int("last_scan_ms", p->last_scan_ms);
        j_int("roots_not_scanned", p->roots_not_scanned);
        bd_unseen us;
        if (cat && bd_unseen_get(cat, 0, &us) == BD_OK) unseen_json(&us);
        j_int("files_held", p->files_held);
        j_int("held_changed", p->held_changed);
        j_bool("mass_change", p->mass_change);
        j_bool("held_everywhere", p->held_everywhere);
        j_int("files_too_big", p->files_too_big);
        j_int("bytes_too_big", p->bytes_too_big);
        if (p->too_big_why) j_str("too_big_why", p->too_big_why);
        j_int("files_need_passphrase", p->files_need_passphrase);
        j_int("files_over_limit", p->files_over_limit);
        j_int("bytes_over_limit", p->bytes_over_limit);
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
    if (p->refused_why) {
        /* Not what a backup would copy: it copies nothing (critique 0.23.0, U114). */
        if (label) printf("%s:\n", label);
        printf("nothing is backed up to %s: it %s\n", label ? label : "this drive", p->refused_why);
        return;
    }
    human_bytes(p->bytes_to_copy, size, sizeof(size));
    if (label) printf("%s:\n", label);
    bd_unseen us;
    if (!cat || bd_unseen_get(cat, 0, &us) != BD_OK) memset(&us, 0, sizeof(us));
    print_scan_age(p->scanned_ms, p->files_to_copy == 0 && p->roots_left_out == 0 && !unseen_any(&us), p->roots_left_out);
    if (p->scanned_ms > 0) say_not_scanned(cat, us.roots_not_scanned, stdout);
    if (us.files_not_yet || us.files_unreadable || us.files_cloud || us.folders) say_unread(cat, 0, 5, stdout);
    if (cat) say_behind(cat, 0, 5, stdout);
    if (cat && p->roots_left_out) bd_list_roots_left_out(cat, 0, print_left_out, NULL, NULL);
    printf("to copy: %lld file%s (%s): %lld new to this drive, %lld changed since their copy here",
           (long long)p->files_to_copy, PL(p->files_to_copy), size, (long long)p->files_new, (long long)p->files_changed);
    if (p->files_again) printf(", %lld whose copy here was found missing, damaged or unreadable", (long long)p->files_again);
    if (p->files_to_encrypt) printf(", %lld whose copy here is not encrypted, as it is now to be", (long long)p->files_to_encrypt);
    putchar('\n');
    /* A sparse file "fits" in far less room than its size: said why
     * (critique 0.25.0, 32). */
    if (p->holes_bytes > 0 && p->holes_bytes < p->bytes_to_copy) {
        char data_s[32], holes_s[32];
        human_bytes(p->bytes_to_copy - p->holes_bytes, data_s, sizeof(data_s));
        human_bytes(p->holes_bytes, holes_s, sizeof(holes_s));
        printf("of that, %s is data; the other %s is empty space in files with holes, which takes no room on this drive\n",
               data_s, holes_s);
    }
    if (p->files_changed) puts("changed files go alongside their older copies, under .versions; nothing is overwritten");
    if (p->files_to_encrypt) puts("an encrypted copy goes beside one that is not, which stays: nothing on the drive is deleted");
    if (p->files_again)
        puts("copies found missing, damaged or unreadable are written again at their place; one that is still there is moved aside first,\n"
             "under .versions");
    if (p->free_bytes >= 0) {
        char res[128], room_s[32];
        human_bytes(p->free_bytes, free_s, sizeof(free_s));
        kept_free_text(p->reserve_setting, p->reserve_bytes, res, sizeof(res));
        if (p->no_file_fits) {
            human_bytes(p->room_bytes, room_s, sizeof(room_s));
            printf("free on the drive: %s%s, of which BRODALF keeps free %s;\n"
                   "the %s left is too little for any of the files, so nothing will fit: %s\n",
                   free_s, p->free_is_current ? "" : " (as last seen)", res, room_s, no_room_then(cat, "the files"));
        } else if (p->nothing_fits)
            printf("free on the drive: %s%s, but BRODALF keeps free %s, so nothing will fit:\n"
                   "%s\n", free_s, p->free_is_current ? "" : " (as last seen)", res, no_room_then(cat, "the files"));
        else
            printf("free on the drive: %s%s, of which BRODALF keeps free %s\n", free_s,
                   p->free_is_current ? "" : " (as last seen)", res);
        if (p->leftover_bytes > 0) {
            /* Counted as free: the backup removes them first (U08). */
            char lb[32];
            human_bytes(p->leftover_bytes, lb, sizeof(lb));
            printf("that counts %s of half-written files of copies that stopped, which the backup removes first to make room\n", lb);
        }
    }
    if (p->bytes_short > 0 && !p->nothing_fits) {
        /* As the backup says what did not fit (critique 0.23.0, U61). */
        if (p->files_wont_fit > 0) {
            human_bytes(p->bytes_wont_fit, size, sizeof(size));
            printf("%lld file%s (%s) will not fit: %s\n", (long long)p->files_wont_fit,
                   PL(p->files_wont_fit), size, no_room_then(cat, p->files_wont_fit == 1 ? "it" : "they"));
        } else {
            human_bytes(p->bytes_short, size, sizeof(size));
            printf("about %s will not fit: %s\n", size, no_room_then(cat, "those files"));
        }
    }
    if (p->files_over_limit) {
        char lim[32], go[32];
        human_bytes(p->bytes_over_limit, size, sizeof(size));
        human_bytes(p->limit_bytes, lim, sizeof(lim));
        human_bytes(p->bytes_to_copy - p->bytes_over_limit, go, sizeof(go));
        int64_t go_n = p->files_to_copy - p->files_over_limit;
        printf("of those, %lld starred file%s (%s) would go past the %s limit you set (BRODALF's own files there count too),\n",
               (long long)p->files_over_limit, p->files_over_limit == 1 ? "" : "s", size, lim);
        if (go_n > 0)
            printf("so %lld file%s (%s) go%s there and the rest wait until you raise the limit (place-limit)\n", (long long)go_n,
                   go_n == 1 ? "" : "s", go, go_n == 1 ? "es" : "");
        else
            printf("so none go there: %s until you raise the limit (place-limit)\n", p->files_over_limit == 1 ? "it waits" : "they wait");
    }
    if (p->files_too_big) {
        human_bytes(p->bytes_too_big, size, sizeof(size));
        printf("of those, %lld file%s (%s) will not fit because %s\n", (long long)p->files_too_big,
               p->files_too_big == 1 ? "" : "s", size, p->too_big_why);
    }
    if (p->files_need_passphrase) say_key_env();
    if (p->files_need_passphrase == p->files_to_copy && p->files_to_copy)
        puts("they need the passphrase: enter it to back them up (BRODALF_PASSPHRASE for scripts)");
    else if (p->files_need_passphrase)
        printf("of those, %lld file%s in folders set to be encrypted need%s the passphrase; without it the rest is backed up\n",
               (long long)p->files_need_passphrase, p->files_need_passphrase == 1 ? "" : "s",
               p->files_need_passphrase == 1 ? "s" : "");
    if (p->mass_change) {
        const char *name = label && label[0] ? label : "<drive name>";
        const int met = mass_met(p->held_changed, "WARNING: ");
        if (!met && p->held_everywhere)
            printf("WARNING: %lld of the %lld files your drives hold have different contents now or are gone from\n"
                   "their folder, and this drive holds too few of them to tell. That is what ransomware encrypting\n"
                   "your files looks like. If you did not do this, unplug your backup drives now, and plug one in\n"
                   "only once this PC is clean. Do not back up; look at them with\n"
                   "  brodalf-cli changed %s\n",
                   (long long)p->held_changed, (long long)p->files_held, CATT("<database>"));
        else if (!met)
            printf("WARNING: %lld of the %lld files this drive holds have different contents now or are gone from\n"
                   "their folder. That is what ransomware encrypting your files looks like. If you did not do this,\n"
                   "unplug your backup drives now, and plug one in only once this PC is clean. Do not back up; look\n"
                   "at them with\n"
                   "  brodalf-cli changed %s \"%s\"\n",
                   (long long)p->held_changed, (long long)p->files_held, CATT("<database>"), name);
        if (!met) mass_change_hint(p->held_changed, p->held_deleted);
    }
}

/* Test files of a drive test that was cut short (by a power cut, or BRODALF
 * being ended) on a drive plugged in: they fill it, and no test waits for
 * them (critique 0.26.0, 31). What they take and the command that removes
 * them, in out; 0 when there are none. */
static int test_files_left(bd_catalog *cat, int64_t id, char *out, size_t cap)
{
    bd_drive_test_info ti;
    if (bd_drive_test_get(cat, id, &ti) != BD_OK || !ti.files_on_drive || ti.state == BD_DRIVE_TEST_WAITING) return 0;
    char size[32], name[256];
    human_bytes(ti.bytes_on_drive, size, sizeof(size));
    snprintf(name, sizeof(name), "%s", label_of(cat, id));
    snprintf(out, cap, CATF("%s (%s) left from a drive test %s still on it: drive-test <database> \"%s\" remove takes %s off"),
             count_of(ti.files_on_drive, "test file", "test files"), size, ti.files_on_drive == 1 ? "is" : "are", name,
             ti.files_on_drive == 1 ? "it" : "them");
    return 1;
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
/* The first drive with copies not read back yet, and whether there are
 * more. */
/* A drive plugged in comes first (the one just backed up is), so the hint
 * runs as printed; one that is not is named with "once it is plugged in"
 * (critique 0.25.0, 22). */
typedef struct { char label[256]; int more, connected; } unread_drive;

/* Connected, or plugged in where it was last: a command knows only the
 * drives it was given (critique 0.26.0, 43). */
static int plugged_in_now(const bd_media_info *m)
{
    int64_t at = 0;
    return m->connected || (g_cat && m->last_root && m->last_root[0] &&
                            bd_media_at((bd_catalog *)g_cat, m->last_root, &at) == 1 && at == m->media_id);
}

static int unread_drive_cb(void *ctx, const bd_media_info *m)
{
    unread_drive *u = ctx;
    if (m->lost_ms || m->secondary || m->copies_unread <= 0) return 0; /* places hold no full copy (U64) */
    /* Nor a drive whose copies do not count: reading them back adds to no
     * full copy (critique 0.25.0, 32). */
    if ((m->uncounted && m->uncounted != 1) || m->same_disk_all_roots || m->drive_test == BD_DRIVE_TEST_FAILED) return 0;
    if (u->label[0]) u->more = 1;
    if (!u->label[0] || (!u->connected && plugged_in_now(m))) {
        snprintf(u->label, sizeof(u->label), "%s", m->label);
        u->connected = plugged_in_now(m);
    }
    return 0;
}

/* The drives of full copy k: named, or with unread those of them with
 * copies not read back yet (critique 0.26.0, 17). */
static void set_drive_names(const bd_set_drive *sd, int nsd, int set, int unread, char *out, size_t cap)
{
    out[0] = '\0';
    for (int i = 0, seen = 0; i < nsd; i++) {
        if (sd[i].set != set || (unread && !sd[i].files_unread)) continue;
        size_t len = strlen(out);
        if (seen == 8) {
            snprintf(out + len, cap - len, ", ...");
            return;
        }
        snprintf(out + len, cap - len, "%s\"%s\"", seen++ ? ", " : "", label_of((bd_catalog *)g_cat, sd[i].media_id));
    }
}

static void print_sets(const bd_set_progress *sets, int n)
{
    int unread = 0, nsd = 0;
    static bd_set_drive sd[256];
    if (g_cat && bd_backup_set_drives((bd_catalog *)g_cat, sd, 256, &nsd) != BD_OK) nsd = 0;
    for (int i = 0; i < n; i++) {
        const bd_set_progress *p = &sets[i];
        char d[32], t[32];
        human_bytes(p->bytes_done, d, sizeof(d));
        human_bytes(p->bytes_total, t, sizeof(t));
        /* By bytes, as the window app's bars are: a set short only of its
         * big files is not shown nearly full (critique 0.25.0, 32). */
        /* Not while files of a size not known are missing (critique
         * 0.26.0, 25). */
        int by_bytes = p->bytes_total > 0 && !(p->files_done < p->files_total && p->bytes_done >= p->bytes_total);
        int pct = by_bytes ? (int)(p->bytes_done * 100 / p->bytes_total)
                  : p->files_total ? (int)(p->files_done * 100 / p->files_total) : 100;
        int pct_read = by_bytes && p->bytes_read_back >= 0 ? (int)(p->bytes_read_back * 100 / p->bytes_total)
                       : p->files_total ? (int)(p->files_read_back * 100 / p->files_total) : 100;
        if (pct >= 100 && p->files_done < p->files_total) pct = 99;
        if (pct > 100) pct = 100;
        if (pct_read > pct) pct_read = pct;
        char bar[21];
        for (int k = 0; k < 20; k++) bar[k] = k < pct_read / 5 ? '#' : k < pct / 5 ? '+' : '.';
        bar[20] = '\0';
        char on[700], un[700];
        set_drive_names(sd, nsd, p->set, 0, on, sizeof(on));
        set_drive_names(sd, nsd, p->set, 1, un, sizeof(un));
        printf("backup %d: [%s] %3d%%  %lld of %lld file%s, %s of %s%s%s", p->set, bar, pct, (long long)p->files_done,
               (long long)p->files_total, PL(p->files_total), d, t, on[0] ? ", on " : "", on);
        if (p->files_done > p->files_read_back) {
            printf("; %lld written, not read back yet", (long long)(p->files_done - p->files_read_back));
            if (strcmp(on, un) != 0) printf(" (on %s)", un);
            unread = 1;
        }
        putchar('\n');
    }
    if (unread) {
        /* The drive by its name, so the command runs as printed (full pass
         * 0.23.0, U48). */
        unread_drive u = {"", 0, 0};
        if (g_cat) bd_list_media((bd_catalog *)g_cat, unread_drive_cb, &u);
        char name[300] = "<drive>";
        if (u.label[0]) snprintf(name, sizeof(name), "\"%s\"", u.label);
        printf(CATF("  # read back from the drive, + written but not read back yet: verify <database> %s --unread%s\n"
                    "    reads them back (best after the drive was unplugged and plugged in again)%s\n"),
               name, u.label[0] && !u.connected ? "  (once it is plugged in)" : "",
               u.more ? "; the same for your other drives with copies not read back" : "");
    }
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
        int none = why_not_counted(m, NULL) != NULL; /* whatever it holds */
        j_int("files_current", none ? 0 : st.files_current);
        j_int("bytes_current", none ? 0 : st.bytes_current);
        /* Held as they are now, whether or not the drive's copies count. */
        j_int("files_held", st.files_current);
        j_int("bytes_held", st.bytes_current);
        j_bool("counts", !none);
        j_int("files_behind", st.files_behind);
        j_int("bytes_behind", st.bytes_behind);
        j_int("files_not_here", st.files_not_here);
        j_int("bytes_not_here", st.bytes_not_here);
        j_int("files_stopped_roots", st.files_stopped);
        j_int("bytes_stopped_roots", st.bytes_stopped);
        j_int("deleted_kept", st.deleted_kept);
        j_int("left_out_kept", st.left_out_kept); /* of deleted_kept */
        j_int("old_versions", st.old_versions);
        j_int("old_bytes", st.old_bytes);
        j_int("copies_bad", st.copies_bad);
        j_int("copies_unreadable", st.copies_unreadable);
        j_bool("gives_read_errors", st.read_errors);
        j_int("copies_wiped", st.copies_wiped);
        j_int("copies_wiped_old", st.copies_wiped_old);
        j_int("wiped_ms", st.wiped_ms);
        j_int("copies_never_read", st.copies_never_read);
        j_int("looked_through_ms", m->looked_ms);
        j_int("last_backup_ms", st.last_backup_ms);
        j_int("last_backup_end_ms", st.last_backup_end_ms);
        j_str("last_backup_status", st.last_backup_status);
        j_int("last_backup_files", st.last_backup_files);
        j_int("last_backup_already_there", st.last_backup_adopted);
        j_int("last_check_ms", st.last_check_ms);
        j_str("last_check_kind", st.last_check_kind);
        j_str("last_check_status", st.last_check_status);
        j_int("catalog_revision", st.catalog_revision);
        j_int("catalog_written_ms", st.catalog_written_ms);
        j_int("catalog_failed_ms", st.catalog_failed_ms);
        j_int("list_missing_revision", st.list_missing_rev);
        j_int("copies_not_in_database_copy", st.catalog_misses);
        j_bool("opens_with_earlier_passphrase", st.opens_with_earlier && !m->lost_ms);
        j_bool("newest_recovery_key_does_not_open_it", st.opens_with_old_key && !m->lost_ms);
        j_str("last_write_refused", st.write_refused == ENOSPC  ? "full"
                                    : st.write_refused == EROFS ? "read_only"
                                    : st.write_refused          ? "no_permission"
                                                                : "");
        j_int("last_write_refused_ms", st.write_refused_ms);
        j_int("uncounted", m->uncounted);
        j_bool("plugged_in_without_id_file", drive_without_id(sc->cat, m) != 0);
        j_str("same_disk_as", m->same_disk_as && !m->lost_ms && !m->secondary ? m->same_disk_as : "");
        j_str("drive_test", drive_test_name(m->drive_test));
        own_json(sc->cat, m->media_id);
        J_END();
        return 0;
    }
    char a[32], b[32], c[32];
    printf("%s%s%s%s", m->label, m->location[0] ? " (kept in " : "", m->location, m->location[0] ? ")" : "");
    if (m->connected) printf(m->last_root && m->last_root[0] ? "  [plugged in at %s]" : "  [plugged in]", m->last_root);
    if (m->lost_ms) printf("  [marked %s]", m->lost_why);
    printf("\n");
    human_bytes(st.bytes_current, a, sizeof(a));
    human_bytes(st.bytes_behind, b, sizeof(b));
    human_bytes(st.bytes_not_here, c, sizeof(c));
    /* A drive whose copies do not count (marked lost, wiped, on two disks,
     * failed its test, ...) holds them at most: never "up to date". */
    int gone = m->uncounted == 5 && !m->lost_ms;
    if (!m->secondary && why_not_counted(m, NULL)) printf("  held, but not counted: %s (%s)\n", count_of(st.files_current, "file", "files"), a);
    else printf("  up to date:    %s (%s)\n", count_of(st.files_current, "file", "files"), a);
    printf("  changed since: %s (%s) %s only an older version here\n", count_of(st.files_behind, "file", "files"), b,
           st.files_behind == 1 ? "has" : "have");
    printf("  not on it:     %s (%s)\n", count_of(st.files_not_here, "file", "files"), c);
    if (st.files_stopped) {
        /* Not owed to any drive: a line of their own (critique 0.23.0, U115). */
        human_bytes(st.bytes_stopped, c, sizeof(c));
        printf("  stopped roots: %s (%s) in backup roots you stopped, not backed up any more\n",
               count_of(st.files_stopped, "file", "files"), c);
    }
    if (st.deleted_kept || st.old_versions) {
        human_bytes(st.old_bytes, a, sizeof(a));
        /* Files a skip rule leaves out are not deleted (critique 0.25.0, 39). */
        if (st.left_out_kept)
            printf("  also holds:    %s, %s, %s (%s)\n", count_of(st.deleted_kept - st.left_out_kept, "deleted file", "deleted files"),
                   count_of(st.left_out_kept, "file left out by a skip rule", "files left out by a skip rule"),
                   count_of(st.old_versions, "older version", "older versions"), a);
        else
            printf("  also holds:    %s, %s (%s)\n", count_of(st.deleted_kept, "deleted file", "deleted files"),
                   count_of(st.old_versions, "older version", "older versions"), a);
    }
    if (st.last_backup_ms) {
        print_when("  last backup:   ", st.last_backup_ms);
        if (!st.last_backup_end_ms) printf(", did not finish (BRODALF closed during it)");
        else if (strcmp(st.last_backup_status, "stopped") == 0) printf(", stopped partway");
        else if (strcmp(st.last_backup_status, "partial") == 0) printf(", some files failed");
        /* A drive that went away during the backup (critique 0.23.0, U78). */
        else if (strcmp(st.last_backup_status, "failed") == 0) printf(", the drive went away during it");
        printf(": %lld copied", (long long)st.last_backup_files);
        /* What it took in, found there already (critique 0.25.0, 32). */
        if (st.last_backup_adopted) printf(", %lld already there", (long long)st.last_backup_adopted);
        printf("\n");
    } else if (st.wiped_ms) {
        /* One from before was to the old disk's contents (critique
         * 0.25.0, 37). */
        print_when("  last backup:   none since it was set up again as wiped (", st.wiped_ms);
        puts(")");
    } else {
        puts("  last backup:   never");
    }
    if (st.last_check_ms) {
        print_when("  last check:    ", st.last_check_ms);
        /* What it read and what it found, in words (critique 0.22.0, 23):
         * "partial" is a check that found copies damaged or missing,
         * "unread" one that only found some it could not read. */
        const char *found = strcmp(st.last_check_status, "done") == 0      ? "nothing wrong found"
                            : strcmp(st.last_check_status, "partial") == 0 ? (!st.copies_unreadable ? "found damaged or missing copies"
                                                                                                     : "found damaged or missing copies, and some it could not read")
                            : strcmp(st.last_check_status, "unread") == 0 ? "found copies it could not read"
                            : strcmp(st.last_check_status, "locked") == 0
                                ? "nothing wrong in what it read, but encrypted copies were not checked (passphrase needed)"
                            : strcmp(st.last_check_status, "stopped") == 0 ? "stopped partway"
                                                                            : "did not finish";
        printf(" (%s: %s)\n", strcmp(st.last_check_kind, "read back") == 0 ? "the copies not read back lately" : "every copy",
               found);
    } else if (st.wiped_ms) {
        /* A check from before was of the old disk's contents (critique
         * 0.21.0, 31). */
        print_when("  last check:    none since it was set up again as wiped (", st.wiped_ms);
        puts(")");
    } else {
        puts("  last check:    never");
    }
    if (m->copies > 0 && !m->lost_ms && !gone) {
        if (m->looked_ms > 0) print_when("  looked at:     every copy looked for by name and size ", m->looked_ms);
        else printf("  looked at:     not yet: its copies were never all looked for");
        puts(m->connected ? "" : "; what was deleted there since is not known");
    }
    /* Of a wiped drive, what was on it tells nothing. */
    if (gone) {
    } else if (st.catalog_revision) {
        printf("  database copy: revision %lld", (long long)st.catalog_revision);
        print_when(", written ", st.catalog_written_ms);
        putchar('\n');
    } else {
        puts("  database copy: none known");
    }
    print_own(sc->cat, m, 15);
    if (st.write_refused == EROFS || st.write_refused == EACCES || st.write_refused == EPERM) {
        /* Kept with the drive until a write there works (critique 0.23.0, U160). */
        print_when(st.write_refused == EROFS ? "  problems:      it was read-only at its last backup ("
                                             : "  problems:      it gave no permission to write at its last backup (",
                   st.write_refused_ms);
        printf("): nothing could be written to it.\n"
               "                 Make it writable (a write-protect switch, or the disk's settings), then back up to it\n");
    } else if (st.catalog_failed_ms && st.catalog_failed_later) {
        print_when("  problems:      the latest change to the database could not be copied to it ", st.catalog_failed_ms);
        printf("%s: the\n                 copy there is from before that change. Its next backup puts a new one there\n",
               st.write_refused == ENOSPC ? " (it was full)" : "");
    } else if (st.write_refused == ENOSPC && st.catalog_failed_ms) {
        print_when("  problems:      it was full at its last backup (", st.write_refused_ms);
        printf("): the database could not be copied to it, so no copy there\n"
               "                 knows what that backup copied. Free some space on it, then back up to it\n");
    } else if (st.catalog_failed_ms) {
        print_when("  problems:      the database could not be copied to it ", st.catalog_failed_ms);
        printf(", so no copy there knows what that backup copied\n");
    }
    if (st.opens_with_earlier && !m->lost_ms)
        printf("  problems:      what is encrypted on it opens only with the earlier passphrase until its next backup:\n"
               "                 keep both passphrases until then. With this computer lost, the new one does not open it\n");
    if (st.opens_with_old_key && !m->lost_ms)
        printf("  problems:      the newest recovery key does not open what is encrypted on it until its next backup:\n"
               "                 keep the sheet from before until then\n");
    if (st.list_missing_rev && !st.catalog_failed_ms)
        /* Critique 0.23.0, U206: what someone with the drive alone reads. */
        printf("  problems:      the list of where each file's newest copy is was not written to it with the database's\n"
               "                 copy (revision %lld), so the list there is an older one: back up to it again to write one\n",
               (long long)st.list_missing_rev);
    int no_id = gone || m->maybe_wiped || m->moved ? 0 : drive_without_id(sc->cat, m);
    if (no_id)
        printf(CATF("  problems:      it is plugged in at %s, but its drive ID file is %s, so it cannot be used\n"
                    "                 (brodalf-cli drive <database> %s --same %s writes the file back)\n"),
               m->last_root, no_id == 2 ? "damaged" : "gone", sh_word(m->last_root), sh_word(m->label));
    if (m->uncounted == 5 && !m->lost_ms && m->wiped_set_up_new)
        printf(CATF("  problems:      it was wiped, and its disk is your drive \"%s\" now: its copies are gone and do not count\n"
                    "                 (brodalf-cli drive-lost <database> %s lost has it out of the way)\n"),
               m->wiped_place_of, sh_word(m->label));
    else if (m->uncounted == 5 && !m->lost_ms && m->wiped_place_of[0])
        printf(CATF("  problems:      it looks wiped, so its copies do not count (once its disk is plugged in again:\n"
                    "                 brodalf-cli drive <database> <its folder> --wiped %s)\n"), sh_word(m->label));
    else if (m->hit && !m->lost_ms)
        printf(CATF("  problems:      it looks hit by ransomware: other files or contents are where its copies were, so they do not\n"
                    "                 count and nothing is written to it. Unplug it. Once this PC is clean:\n"
                    "                 brodalf-cli %s <database> %s%s%s\n"),
               m->wiped ? "drive" : "check", sh_word(m->last_root && m->last_root[0] ? m->last_root : "?"), m->wiped ? " --wiped " : "",
               m->wiped ? sh_word(m->label) : "");
    else if (m->uncounted == 5 && !m->lost_ms)
        printf(CATF("  problems:      it looks wiped: its disk is there without its copies, so they do not count\n"
                    "                 (brodalf-cli drive <database> %s --wiped %s sets it up again)\n"),
               sh_word(m->last_root && m->last_root[0] ? m->last_root : "?"), sh_word(m->label));
    else if (m->moved && !m->lost_ms)
        printf("  problems:      its BRODALF folder was moved or renamed: it is %s now. Put it back to\n"
               "                 %s, and the drive is known again; its copies do not count until then\n", m->moved_from, m->moved_to);
    else if (m->maybe_wiped == 3 && !m->lost_ms)
        printf("  to do:         plug it in once, so that BRODALF sees that it is another disk than the one that looks like it:\n"
               "                 its copies count from then on\n");
    else if (m->maybe_wiped == 2 && !m->lost_ms && !m->maybe_there)
        printf("  problems:      a disk that was at %s may be it, wiped, or another disk: its copies do not count until it\n"
               "                 is plugged in, or that disk is and it is said which it is\n", m->maybe_at);
    else if (m->maybe_wiped == 2 && !m->lost_ms)
        printf(CATF("  problems:      the disk at %s may be it, wiped, or another disk: its copies do not count until it is\n"
                    "                 plugged in, or that disk is set up:\n"
                    "                 another disk:  brodalf-cli drive <database> %s <name> --new\n"
                    "                 not for backups: brodalf-cli drive <database> %s --not-for-backups\n"
                    "                 it, wiped:     brodalf-cli drive <database> %s --wiped %s\n"),
               m->maybe_at, sh_word(m->maybe_at), sh_word(m->maybe_at), sh_word(m->maybe_at), sh_word(m->label));
    if (m->maybe_same_disk_as && m->maybe_same_disk_as[0])
        printf("  problems:      it may be on the same disk as the drive \"%s\": plug both in at once to tell. Until then their\n"
               "                 copies count as two places\n", m->maybe_same_disk_as);
    if (m->uncounted == 3 && !m->lost_ms)
        printf(m->suspect == 3 ? "  problems:      it is an older copy of the drive (cloned, or put back from an image), or it lost what was\n"
                                 "                 copied to it last: its copies do not count until check reads every copy on it\n"
                               : "  problems:      its ID turned up on another disk too, as when a drive is cloned: its copies do not count\n"
                                 "                 until check reads every copy on it\n");
    /* No problem for an extra place, which never counts and is normally a
     * synced folder on this disk (critique 0.26.0, 54). */
    if (m->uncounted == 1 && !m->lost_ms && m->secondary)
        printf("  note:          it is on the same disk as your files%s%s: if that disk fails, only what is synced elsewhere is left\n",
               m->same_disk_all_roots ? "" : " in ", m->same_disk_all_roots ? "" : m->same_disk_roots);
    else if (m->uncounted == 1 && !m->lost_ms && m->same_disk_all_roots)
        printf("  problems:      it is on the same disk as your files (%s), so one disk failure would lose both: its\n"
               "                 copies do not count\n", m->same_disk_roots);
    else if (m->uncounted == 1 && !m->lost_ms)
        printf("  problems:      it is on the same disk as your files in %s, so one disk failure would lose\n"
               "                 both: its copies of them do not count\n", m->same_disk_roots);
    /* Also while neither is plugged in, as drives says it (critique
     * 0.26.0, 53). */
    if (!m->lost_ms && !m->secondary && m->same_disk_as && m->same_disk_as[0])
        printf(m->same_disk_volume_only
                   ? "  problems:      it shares a volume serial number with the drive \"%s\", so the two are taken to be one disk:\n"
                     "                 copies on the two count as one\n"
                   : "  problems:      it is on the same disk as the drive \"%s\", so one disk failure would lose both: copies\n"
                     "                 on the two count as one\n",
               m->same_disk_as);
    if (!m->lost_ms && !m->secondary && m->same_disk_lost_as && m->same_disk_lost_as[0])
        printf("  problems:      it is on the same disk as \"%s\", which is marked lost or broken: if that disk failed, this\n"
               "                 one goes with it\n", m->same_disk_lost_as);
    if (m->ram_disk && !m->lost_ms)
        printf("  problems:      it is on a RAM disk: everything on it is gone when the computer restarts, so it is\n"
               "                 never suggested to back up to\n");
    if (!m->lost_ms) bd_list_renamed_inside(sc->cat, m->media_id, renamed_line_cb, NULL);
    if (m->uncounted == 4 && !m->lost_ms)
        printf(CATF("  problems:      it failed the drive test: it holds less than it says, so its copies do not count\n"
               "                 and nothing is backed up to it (drive-lost <database> \"%s\" broken, or test it again)\n"),
               m->label);
    if (!gone && st.copies_bad > st.copies_wiped + st.copies_bad_old) {
        printf("  problems:      %s missing or damaged when last looked at\n",
               count_of(st.copies_bad - st.copies_wiped - st.copies_bad_old, "copy", "copies"));
        /* Read by a look after the last check, or with none: that did not look
         * at the others. */
        if (strcmp(st.last_check_status, "partial") != 0 && strcmp(st.last_check_status, "unread") != 0 && !m->lost_ms)
            printf(CATF("                 not found by a check, so others may be too. Check every copy: brodalf-cli check <database> %s\n"),
                   sh_word(m->label));
    }
    if (!gone && st.copies_unreadable)
        printf("  problems:      %s could not be read when last looked at%s\n", count_of(st.copies_unreadable, "copy", "copies"),
               st.copies_unreadable == 1 ? ": it does not count" : ": they do not count");
    if (!gone && st.read_errors && !m->lost_ms)
        printf(CATF("  problems:      it gives read errors: do not rely on it, and back up to another drive. A loose cable or\n"
                    "                 a bad port can cause them too: try others, then brodalf-cli check <database> %s\n"),
               sh_word(m->label));
    /* Of older versions: no backup writes them again (U30). */
    if (st.copies_bad_old) {
        other_has oh = {0, ""};
        bd_list_other_disks(sc->cat, m->media_id, other_has_cb, &oh);
        if (oh.n && !st.copies_bad_old_elsewhere)
            printf("  older:         %s of older versions (or of deleted files) missing or damaged when last looked at:\n"
                   "                 no backup writes %s again, and no other drive has a good copy, but \"%s\"\n"
                   "                 has (below)\n", count_of(st.copies_bad_old, "copy", "copies"), st.copies_bad_old == 1 ? "it" : "them", oh.label);
        else if (oh.n)
            printf("  older:         %s of older versions (or of deleted files) missing or damaged when last looked at:\n"
                   "                 no backup writes them again; %lld of them %s a good copy on another drive, and \"%s\"\n"
                   "                 has what no drive has (below)\n",
                   count_of(st.copies_bad_old, "copy", "copies"), (long long)st.copies_bad_old_elsewhere, st.copies_bad_old_elsewhere == 1 ? "has" : "have", oh.label);
        else
            printf(CATF("  older:         %s of older versions (or of deleted files) missing or damaged when last looked at:\n"
                        "                 no backup writes them again; %lld of them %s a good copy on another drive. To stop\n"
                        "                 listing them: brodalf-cli check <database> \"%s\" --accept-old\n"),
                   count_of(st.copies_bad_old, "copy", "copies"), (long long)st.copies_bad_old_elsewhere,
                   st.copies_bad_old_elsewhere == 1 ? "has" : "have", m->label);
    }
    if (st.copies_wiped > st.copies_wiped_old)
        printf("  wiped:         %s went with the wipe; the next backup copies %s to it again\n",
               count_of(st.copies_wiped - st.copies_wiped_old, "old copy", "old copies"),
               st.copies_wiped - st.copies_wiped_old == 1 ? "its file" : "their files");
    /* No backup copies these: only files as they are now (critique 0.26.0,
     * 77). */
    if (st.copies_wiped_old)
        printf("  wiped:         %s of older versions or deleted files went with the wipe: no backup copies %s again\n",
               count_of(st.copies_wiped_old, "copy", "copies"), st.copies_wiped_old == 1 ? "it" : "them");
    if (st.copies_never_read && !gone)
        printf("  not read back: %s written, not read back from the %s yet\n", count_of(st.copies_never_read, "copy", "copies"),
               m->secondary ? "extra place" : "drive"); /* U64 */
    if (m->drive_test == BD_DRIVE_TEST_WAITING)
        printf(CATF("  drive test:    test data waits on it: unplug it, plug it in again and run\n"
                    "                 drive-test <database> \"%s\" read (nothing is backed up to it until then)\n"), m->label);
    else if (m->drive_test == BD_DRIVE_TEST_PASSED)
        puts("  drive test:    passed: it holds what it says");
    char left[600];
    if (!m->secondary && test_files_left(sc->cat, m->media_id, left, sizeof(left))) printf("  test files:    %s\n", left);
    int in = 15;
    bd_list_other_disks(sc->cat, m->media_id, print_other_cb, &in);
    putchar('\n');
    return 0;
}

/* What the deleted list showed: for its footer. retired: only on drives
 * marked lost or broken (U29); bad: of no_copy, those whose copies were all
 * found damaged or missing (critique 0.26.0, 60). */
/* left_out_own: of the left-out ones, those a line of their root's own skip
 * list leaves out; own_root: that root's name, "" when they are in more
 * than one root (critique 0.25.0, 27). */
/* on_other: of with_copy, those that only another disk with a drive's ID has. */
/* unsure: of bad, those that a drive not looked through yet may hold. */
typedef struct { int starred; int64_t with_copy, no_copy, bad, unsure, left_out, retired, left_out_own, on_other; char own_root[256]; } deleted_seen;

static int retired_json_cb(void *ctx, const char *label, const char *why)
{
    (void)ctx;
    (void)why;
    j_key(NULL);
    j_text(label ? label : "");
    return 0;
}

static int print_deleted(void *ctx, const bd_deleted_info *d)
{
    deleted_seen *ds = ctx;
    /* No drive that counts holds it: one marked lost or broken may (U29). */
    retired_names rn;
    int retired = !d->left_out && !d->drives[0] && !d->older_drives[0] && retired_find(g_list_cat, 0, NULL, d->node_id, &rn);
    /* Such a drive that is plugged in: a restore reads it. */
    int lost_here = !d->left_out && !retired && d->lost_drives[0];
    if (d->same_as[0]) retired = lost_here = 0; /* a restore takes it from there */
    if (ds && !d->acknowledged) ds->starred++;
    if (ds && d->left_out) {
        ds->left_out++;
        /* Which list holds its rule, so the hint names the command that
         * shows it (critique 0.25.0, 27). */
        char *own = g_list_cat ? bd_source_skip_get(g_list_cat, d->source_id) : NULL;
        if (own && bd_skip_match(own, d->rel_path, 0)) {
            if (!ds->left_out_own++) snprintf(ds->own_root, sizeof(ds->own_root), "%s", d->source_name);
            else if (strcmp(ds->own_root, d->source_name) != 0) ds->own_root[0] = '\0';
        }
        free(own);
    } else if (ds && d->restorable && !retired) {
        ds->with_copy++;
        ds->on_other += d->other_disk_only != 0;
    } else if (ds && retired) ds->retired++;
    else if (ds) {
        ds->no_copy++;
        ds->bad += d->copies_bad;
        ds->unsure += d->copies_bad && d->maybe_on[0];
    }
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", d->source_name);
        j_str("path", d->rel_path);
        j_int("bytes", d->size);
        j_int("last_seen_ms", d->last_seen_ms);
        j_drive_names(g_list_cat, d->drives, ", ", 0);
        j_drives_not_counting("drives_not_counting", d->drives, ", ", d->source_name);
        j_drive_names_as(g_list_cat, "older_version_drives", d->older_drives, ", ", 0);
        j_bool("connected", d->connected);
        j_bool("backed_up", d->backed_up);
        j_bool("restorable", d->restorable && !retired);
        j_bool("no_good_copy_left", d->copies_bad && !d->maybe_on[0]);
        if (d->maybe_on[0]) j_str("no_good_copy_known_but_not_looked_for_on", d->maybe_on);
        j_bool("only_on_another_disk_of_a_drive", d->other_disk_only);
        if (d->same_as[0]) {
            j_str("same_contents_as", d->same_as);
            j_str("same_contents_on", d->same_drives);
        }
        if (d->last_unread) j_bool("changed_since_read", 1);
        j_bool("seen", d->acknowledged);
        j_bool("left_out", d->left_out);
        /* The drives of it that failed the drive test: their copies do not
         * count (U113). */
        failed_test_names f;
        f.n = 0;
        if (g_list_cat) list_media_once(g_list_cat, failed_test_cb, &f);
        char m1[2048], m2[2048];
        mark_failed_test_sep(d->drives, ", ", m1, sizeof(m1));
        mark_failed_test_sep(d->older_drives, ", ", m2, sizeof(m2));
        J_ARR("failed_drive_test");
        for (int i = 0; i < f.n; i++) {
            char one[300];
            snprintf(one, sizeof(one), "%s (failed the drive test)", f.names[i]);
            if (strstr(m1, one) || strstr(m2, one)) {
                j_key(NULL);
                j_text(f.names[i]);
            }
        }
        J_END_ARR();
        if (retired) {
            J_ARR("only_on_drives_marked_lost_or_broken");
            bd_list_retired_holding(g_list_cat, 0, NULL, d->node_id, retired_json_cb, NULL);
            J_END_ARR();
        } else if (lost_here)
            j_drive_names_as(g_list_cat, "only_on_drives_marked_lost_or_broken", d->lost_drives, ", ", 0);
        J_END();
        return 0;
    }
    char size[32], when[32];
    human_bytes(d->size, size, sizeof(size));
    format_day(d->last_seen_ms, when, sizeof(when));
    /* Not deleted: a skip rule leaves it out (U142). Whether it is in its
     * folder now, only the last scan knows. */
    /* A drive that failed the drive test is marked, as search marks it
     * (U113). */
    char drives[2048], older[2048];
    mark_failed_test_sep(d->drives, ", ", drives, sizeof(drives));
    mark_failed_test_sep(d->older_drives, ", ", older, sizeof(older));
    if (d->left_out) {
        printf("%s %s/%s (%s): left out by a skip rule, no longer backed up; as it was %s: %s\n",
               d->acknowledged ? " " : "*", d->source_name, shown_name(d->rel_path), size, when,
               d->drives[0] ? drives : d->older_drives[0] ? older : "on no drive");
        return 0;
    }
    /* Its last contents were never backed up, but an older version was
     * (U163): a restore brings that back, so it is not "on no drive". */
    if (d->same_as[0])
        printf("%s %s/%s (%s), last seen %s: never backed up itself, but %s has the same contents, as %s\n", d->acknowledged ? " " : "*",
               d->source_name, shown_name(d->rel_path), size, when, d->same_drives, d->same_as);
    else if (!d->drives[0] && d->older_drives[0])
        printf("%s %s/%s (%s), last seen %s: an older version is on %s (its last contents %s)\n",
               d->acknowledged ? " " : "*", d->source_name, shown_name(d->rel_path), size, when, older,
               d->last_unread ? "could not be read by a scan, so they were never backed up"
               : !d->last_bad ? "were never backed up" : d->maybe_on[0] ? "have no good copy known so far" : "have no good copy left");
    else if (retired) {
        char rw[1400];
        retired_words(&rn, rw, sizeof(rw));
        printf("%s %s/%s (%s), last seen %s: %s\n", d->acknowledged ? " " : "*", d->source_name, shown_name(d->rel_path), size, when, rw);
    } else if (lost_here)
        printf("%s %s/%s (%s), last seen %s: only on %s, marked lost or broken but plugged in\n", d->acknowledged ? " " : "*",
               d->source_name, shown_name(d->rel_path), size, when, d->lost_drives);
    else
        printf("%s %s/%s (%s), last seen %s: %s\n", d->acknowledged ? " " : "*", d->source_name, shown_name(d->rel_path), size, when,
               d->drives[0] ? drives : d->copies_bad && d->maybe_on[0] ? "no good copy known so far (each was found damaged, missing or unreadable)" : d->copies_bad ? "no good copy left (each was found damaged, missing or unreadable)"
                                                     : "on no drive (it was never backed up)");
    return 0;
}

static int count_deleted_copies(void *ctx, const bd_deleted_info *d)
{
    deleted_seen *ds = ctx;
    if (d->restorable) ds->with_copy++;
    else {
        ds->no_copy++;
        ds->bad += d->copies_bad;
        ds->unsure += d->copies_bad && d->maybe_on[0];
    }
    return 0;
}

/* Why none of n files can be brought back: never backed up, or no good copy
 * left, bad of them (critique 0.26.0, 60). */
static const char *no_copy_words(int64_t n, int64_t bad)
{
    static char b[160];
    if (bad && gone_unsure(g_list_cat))
        snprintf(b, sizeof(b), "no good copy of %s is known so far", n == 1 ? "it" : bad >= n ? "them" : count_of(bad, "of them", "of them"));
    else if (!bad) snprintf(b, sizeof(b), "%s never backed up", n == 1 ? "it was" : "they were");
    else if (bad >= n) snprintf(b, sizeof(b), "no good copy of %s is left (each was found damaged, missing or unreadable)", n == 1 ? "it" : "them");
    else
        snprintf(b, sizeof(b), "%lld %s never backed up, and of %lld no good copy is left (found damaged, missing or unreadable)",
                 (long long)(n - bad), n - bad == 1 ? "was" : "were", (long long)bad);
    return b;
}

/* The deleted files that are path (a file) or under it (a folder), in one
 * root: for deleted-forget and deleted-ack. */
typedef struct {
    char *path;
    char source[512];
    char first[2048]; /* the first one's path */
    int64_t *ids, n, cap, with_copy, unsure, bad; /* bad: no good copy left, but backed up once */
    /* Those whose copies are all encrypted or on drives that hide names:
     * forgotten, BRODALF can no longer find or restore them (critique
     * 0.25.0, 48); the first few by name. */
    int64_t sealed;
    int64_t lost; /* of the others with a copy: only on drives marked lost or broken */
    char sealed_names[700];
} deleted_under;

static int deleted_under_cb(void *ctx, const bd_deleted_info *d)
{
    deleted_under *u = ctx;
    size_t len = strlen(u->path);
    if (!u->source[0]) snprintf(u->source, sizeof(u->source), "%s", d->source_name);
    if (strcmp(d->rel_path, u->path) != 0 && !(len == 0 || (strncmp(d->rel_path, u->path, len) == 0 && d->rel_path[len] == '/')))
        return 0;
    if (u->n == u->cap) {
        int64_t cap = u->cap ? u->cap * 2 : 16, *more = realloc(u->ids, (size_t)cap * sizeof(*more));
        if (!more) return 1;
        u->ids = more;
        u->cap = cap;
    }
    if (!u->n) snprintf(u->first, sizeof(u->first), "%s", d->rel_path);
    snprintf(u->source, sizeof(u->source), "%s", d->source_name);
    u->ids[u->n++] = d->node_id;
    if (d->restorable) u->with_copy++;
    else {
        u->bad += d->copies_bad;
        u->unsure += d->copies_bad && d->maybe_on[0];
    }
    if (g_list_cat && bd_deleted_sealed_only(g_list_cat, d->node_id)) {
        size_t sl = strlen(u->sealed_names);
        if (u->sealed < 3)
            snprintf(u->sealed_names + sl, sizeof(u->sealed_names) - sl, "%s%s/%s", u->sealed ? ", " : "", d->source_name, shown_name(d->rel_path));
        else if (u->sealed == 3)
            snprintf(u->sealed_names + sl, sizeof(u->sealed_names) - sl, ", ...");
        u->sealed++;
    } else if (d->lost_drives[0] && !d->same_as[0])
        u->lost++;
    return 0;
}

/* What forgetting them leaves, added to the question: by where their
 * copies are, and no promise of a copy that is not there (critique 0.25.0,
 * 48). */
static void forget_where(const deleted_under *u, char *out, size_t cap)
{
    int64_t none = u->n - u->with_copy, plain = u->with_copy - u->sealed - u->lost;
    const char *it = u->n == 1 ? "it" : "them";
    size_t l = 0;
    if (plain > 0 || !u->sealed) l = (size_t)snprintf(out, cap, " BRODALF no longer lists or restores %s, not even as of\nan earlier date.", it);
    if (l < cap && u->unsure) {
        char places[1000];
        bd_gone_places(g_list_cat, 0, places, sizeof(places));
        snprintf(out + l, cap - l, "\nNo good copy of %s is known so far, but %s not looked through for %s:\nplug in what is away, and see deleted again, before you do this.",
                 u->unsure == 1 ? "it" : "them", places, u->unsure == 1 ? "it" : "them");
    } else if (l < cap && none == u->n)
        snprintf(out + l, cap - l, "\nNo drive holds a good copy of %s, so there is nothing to copy back.", it);
    else if (l < cap && u->lost && u->lost == u->with_copy && !none)
        snprintf(out + l, cap - l, "\n%s only on drives marked lost or broken: %s back by hand only if one turns up.",
                 u->n == 1 ? "Its copies are" : "Their copies are", u->n == 1 ? "you can copy it" : "you can copy them");
    else if (l < cap && u->n == 1)
        snprintf(out + l, cap - l, "%s", u->sealed ? " Its copies stay on the drives, but they are all encrypted, or on a drive that\n"
                                                     "hides names: BRODALF can no longer find or restore it."
                                                   : " Its copies stay on the drives,\nwhere you can still copy it back by hand.");
    else if (l < cap) {
        if (plain + u->sealed > 0)
            l += (size_t)snprintf(out + l, cap - l, none || u->lost ? "\nThe copies of the others stay on the drives" : "\nTheir copies stay on the drives");
        if (l < cap && u->sealed)
            l += (size_t)snprintf(out + l, cap - l, ", but %s (%s) %s\n"
                                  "only encrypted copies, or copies on a drive that hides names: BRODALF can no longer find or restore %s.",
                                  u->sealed == u->n ? "all of them" : count_of(u->sealed, "of them", "of them"), u->sealed_names,
                                  u->sealed == 1 ? "has" : "have", u->sealed == 1 ? "it" : "those");
        else if (l < cap && plain > 0)
            l += (size_t)snprintf(out + l, cap - l, ", where you can still copy them back by hand.");
        if (l < cap && none)
            l += (size_t)snprintf(out + l, cap - l, "\nOf %lld no drive holds a good copy.", (long long)none);
        if (l < cap && u->lost)
            snprintf(out + l, cap - l, "\n%s copies only on drives marked lost or broken.", count_of(u->lost, "of them has", "of them have"));
    }
}

static void deleted_under_free(deleted_under *u)
{
    free(u->path);
    free(u->ids);
    memset(u, 0, sizeof(*u));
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
        if (c->gone_before) j_int("deleted_earlier", 1);
        J_END();
        return 0;
    }
    if (c->deleted) {
        char gone[32] = "";
        if (c->gone_ms > 0) format_day(c->gone_ms, gone, sizeof(gone));
        printf("  %s/%s: v%lld on the drive, deleted from its folder%s%s\n", c->source_name, shown_name(c->rel_path),
               (long long)c->version_on_drive, gone[0] ? ", found gone " : "", gone);
        return 0;
    }
    char when[32];
    format_day(c->changed_ms, when, sizeof(when));
    char was[32], now[32];
    human_bytes(c->size_on_drive, was, sizeof(was));
    human_bytes(c->size_now, now, sizeof(now));
    printf("  %s/%s: v%lld on the drive, v%lld now (%s -> %s), changed %s\n", c->source_name, shown_name(c->rel_path),
           (long long)c->version_on_drive, (long long)c->version_now, was, now, when);
    return 0;
}

/* The same fields, of a file that changed and that no scan could read. */
static int unread_changed_json(void *ctx, const bd_pending_info *p)
{
    (void)ctx;
    if (!p->changed_unread) return 0;
    J_OBJ(NULL);
    j_str("root", p->source_name);
    j_str("path", p->rel_path);
    j_int("version_on_drive", 0);
    j_int("version_now", 0);
    j_int("bytes_on_drive", 0);
    j_int("bytes_now", p->size);
    j_int("changed_ms", p->unread_ms);
    j_int("deleted", 0);
    j_str("unread", unread_word(p->unread));
    J_END();
    return 0;
}

/* A file of an earlier, smaller burst of a mass change (bd_list_earlier_burst). */
static int print_burst(void *ctx, const bd_changed_info *c)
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
        j_int("deleted", 0);
        j_int("earlier_burst", 1);
        J_END();
        return 0;
    }
    char when[32], was[32], now[32];
    format_day(c->changed_ms, when, sizeof(when));
    human_bytes(c->size_on_drive, was, sizeof(was));
    human_bytes(c->size_now, now, sizeof(now));
    printf("  %s/%s: v%lld before, v%lld now (%s -> %s), rewritten %s\n", c->source_name, shown_name(c->rel_path),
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
        j_int("there_bytes", c->have_size < 0 ? 0 : c->have_size);
        j_bool("there_is_folder", c->have_size == -1);
        j_bool("there_is_link", c->have_size == -2);
        j_int("there_mtime_ns", c->have_mtime_ns);
        j_bool("there_is_damaged", c->damaged);
        J_END();
        return 0;
    }
    char want[32], have[32];
    const char *dest = shown_name(c->dest);
    format_day(c->want_mtime_ns / 1000000, want, sizeof(want));
    format_day(c->have_mtime_ns / 1000000, have, sizeof(have));
    if (c->have_size == -2) printf("  %s: a link is there (left as it is, and not followed)\n", dest);
    else if (c->have_size < 0) printf("  %s: a folder is there\n", dest);
    else if (c->have_size == c->want_size && strcmp(want, have) == 0)
        /* Compared, as the restore always does (critique 0.23.0, U182). */
        printf("  %s: the same size and time as the backup (%lld bytes from %s), but different contents\n", dest,
               (long long)c->want_size, want);
    else
        printf("  %s: the backup has %lld bytes from %s, there is %lld bytes from %s\n", dest, (long long)c->want_size,
               want, (long long)c->have_size, have);
    /* The damaged file a bit-rot scan found (critique 0.21.0, 13). */
    if (c->damaged)
        printf("    this is the damaged file the bit-rot scan found: move it aside and run the restore again\n"
               "    to put the good copy in its place\n");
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

typedef struct { bd_catalog *cat; int argc; char **argv; int shown, accepted; const char *done[16]; } damaged_ctx;

/* 1 when --accept path was taken (full pass 0.23.0, U53). */
static int accepted_arg(const damaged_ctx *dc, const char *path)
{
    for (int i = 0; i < dc->accepted && i < 16; i++)
        if (dc->done[i] == path) return 1;
    return 0;
}

static int count_damaged(void *ctx, const bd_damaged_info *d)
{
    (void)d;
    ++*(int64_t *)ctx;
    return 0;
}

/* 1 when arg is that file: ROOT/PATH, or its full path on this computer. */
static int names_file(bd_catalog *cat, const char *arg, const char *root, const char *rel)
{
    size_t at = 0;
    int64_t id = root_of_name(cat, arg, &at);
    if (!id) id = bd_source_of_path(cat, arg, &at);
    if (!id || bd_source_named(cat, root, strlen(root)) != id) return 0;
    char *as = bd_node_spelling(cat, id, arg + at);
    int same = strcmp(as ? as : arg + at, rel) == 0;
    free(as);
    return same;
}

static int print_damaged(void *ctx, const bd_damaged_info *d)
{
    damaged_ctx *dc = ctx;
    /* --accept Root/path: changed on purpose. */
    for (int i = 0; i + 1 < dc->argc; i++) {
        if (strcmp(dc->argv[i], "--accept") != 0) continue;
        char full[2048];
        snprintf(full, sizeof(full), "%s/%s", d->source_name, d->rel_path);
        if (names_file(dc->cat, dc->argv[i + 1], d->source_name, d->rel_path) && bd_damaged_accept(dc->cat, d->node_id) == BD_OK) {
            if (dc->accepted < 16) dc->done[dc->accepted] = dc->argv[i + 1];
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
    printf("  %s/%s\n", d->source_name, shown_name(d->rel_path));
    return 0;
}

/* The command that puts a damaged file's good copy back in its place
 * (critique 0.21.0, 13). */
static int print_damaged_restore(void *ctx, const bd_damaged_info *d)
{
    bd_catalog *cat = ctx;
    if (!d->copies) return 0; /* no drive has one: a restore brings nothing back (critique 0.26.0, 61) */
    root_by_id r = {0};
    r.id = d->source_id;
    bd_list_source_rows(cat, root_by_id_cb, &r);
    /* The root folder quoted as every hint quotes a path: a drive's root
     * (E:\) in double quotes would not run in cmd (U48). */
    printf(CATF("  brodalf-cli restore <database> %s --root %s --path %s\n"), r.found ? sh_word(r.path) : "<root folder>",
           sh_word(d->source_name), sh_word(shown_name(d->rel_path)));
    return 0;
}

typedef struct { int64_t with_copy, none; } damaged_count;

static int damaged_count_cb(void *ctx, const bd_damaged_info *d)
{
    damaged_count *n = ctx;
    if (d->copies) n->with_copy++;
    else n->none++;
    return 0;
}

static int print_damaged_no_copy(void *ctx, const bd_damaged_info *d)
{
    (void)ctx;
    if (!d->copies) printf("  %s/%s\n", d->source_name, shown_name(d->rel_path));
    return 0;
}

/* Where the files a scan just found deleted still are: "each has a copy on
 * a drive", or what a restore cannot bring back as it was (critique 0.26.0,
 * 19, 60). */
static void deleted_words(const bd_scan_stats *st, int unsure, char *out, size_t cap)
{
    int64_t all = st->files_deleted, never = st->deleted_no_copy - st->deleted_no_good;
    int one = all == 1;
    if (!st->deleted_no_copy && !st->deleted_older_only && !st->deleted_lost_only) {
        snprintf(out, cap, one ? "it has a copy on a drive" : "each has a copy on a drive");
        return;
    }
    if (never == all) {
        snprintf(out, cap, one ? "it was never backed up" : "none of them was ever backed up");
        return;
    }
    const struct { int64_t n; const char *one, *each, *some1, *some; } w[] = {
        {never, "", "", "was never backed up", "were never backed up"},
        {st->deleted_no_good, unsure ? "no good copy of it is known so far" : "no good copy of it is left: each was found damaged, missing or unreadable",
         unsure ? "no good copy of them is known so far" : "no good copy of them is left: each was found damaged, missing or unreadable",
         unsure ? "has no good copy known so far" : "has no good copy left", unsure ? "have no good copy known so far" : "have no good copy left"},
        {st->deleted_older_only, "only an older version of it is on a drive: its last contents were never backed up",
         "only an older version of each is on a drive: their last contents were never backed up",
         "has only an older version on a drive", "have only an older version on a drive"},
        {st->deleted_lost_only, "it is only on a drive marked lost or broken", "they are only on drives marked lost or broken",
         "is only on a drive marked lost or broken", "are only on drives marked lost or broken"},
    };
    size_t len = 0;
    out[0] = '\0';
    for (size_t i = 0; i < sizeof(w) / sizeof(w[0]) && len < cap; i++) {
        if (!w[i].n) continue;
        if (w[i].n == all) {
            snprintf(out, cap, "%s", one ? w[i].one : w[i].each);
            return;
        }
        len += (size_t)snprintf(out + len, cap - len, "%s%lld%s %s", len ? ", " : "", (long long)w[i].n, len ? "" : " of them",
                                w[i].n == 1 ? w[i].some1 : w[i].some);
    }
}

static int root_why_cb(void *ctx, const bd_root_left_out *r)
{
    *(bd_root_out_why *)ctx = r->why;
    return 1;
}

/* Why root source_id is left out of backups; 0 when it is not. */
static bd_root_out_why root_left_out_why(bd_catalog *cat, int64_t source_id)
{
    bd_root_out_why why = 0;
    bd_list_roots_left_out(cat, source_id, root_why_cb, &why, NULL);
    return why;
}

/* need and at-risk: each root the last scan held back, and the ways on
 * from there; its files, new ones too, are not backed up until then
 * (critique 0.25.0, 10). */
static int print_held_root(void *ctx, const bd_root_left_out *r)
{
    (void)ctx;
    const char *db = sh_word(g_cat_path ? g_cat_path : "<database>");
    if (r->why == BD_ROOT_SKIP_AWAY) {
        /* Its files are not gone: the root points where they are not as
         * they were, so --gone is no way on (critique 0.25.0, 1). */
        printf("backup root %s (%s) is left out of backups: it was pointed at a folder where its files are not as they\n"
               "were, so %lld of the lines in its skip list cannot follow them, and nothing in it is backed up, new files\n"
               "included. Point it at the folder that holds its files:\n"
               "  brodalf-cli root-move %s %s <its folder>\n"
               "or change its skip list to leave them out where they are now (brodalf-cli skip %s --root %s), then scan\n",
               r->name, r->path, (long long)r->lines_away, db, sh_word(r->name), db, sh_word(r->name));
        return 0;
    }
    /* One that cannot be found is the same to its files (critique 0.26.0,
     * 7); not one set to wait for its disk. */
    if (r->why == BD_ROOT_NOT_FOUND)
        printf("backup root %s (%s) cannot be found: it is left out of backups, so nothing in it is backed up, new\n"
               "files included. Plug in its drive, or say where it is now:\n"
               "  brodalf-cli root-move %s %s <its folder now>\n",
               r->name, r->path, db, sh_word(r->name));
    if (r->why == BD_ROOT_OTHER_DISK)
        printf("backup root %s (%s): another disk is there now than the one it was on. The folder on it may be an\n"
               "older copy, so it is left out of backups, and nothing in the backup root is backed up, new files included. Plug in\n"
               "its disk, under any drive letter, and scan. If its files are on this disk now (a new disk, say):\n"
               "  brodalf-cli root-move %s %s %s\n"
               "(restore puts them back from the drives)\n",
               r->name, r->path, db, sh_word(r->name), sh_word(r->path));
    if (r->why == BD_ROOT_NOT_SCANNED)
        printf("backup root %s (%s) could not be found at the last scan and is there now: it is left out of backups\n"
               "until it is scanned:  brodalf-cli scan %s\n",
               r->name, r->path, db);
    if (r->why != BD_ROOT_HELD) return 0;
    if (bd_root_replaced(r->files_gone, r->files_new)) {
        /* What ransomware that renames looks like: restoring first. */
        printf("backup root %s (%s): %lld of its files are gone from the folder there, and %lld files the\n"
               "catalog does not know are there instead. That can mean ransomware encrypted your files and renamed them.\n"
               "It is left out of backups. If you did not do this, unplug your backup drives now, and plug one in only\n"
               "once this PC is clean: what encrypted the files may still run, and encrypts every drive it finds. Then\n"
               "restore this backup root into another folder, as the files there are not to be trusted:\n"
               "  brodalf-cli restore %s <folder to restore to> --root %s\n"
               "If they really were deleted:  brodalf-cli scan %s --gone %s\n"
               "If it is somewhere else now:  brodalf-cli root-move %s %s <its folder now>\n",
               r->name, r->path, (long long)r->files_gone, (long long)r->files_new, db, sh_word(r->name), db, sh_word(r->name), db,
               sh_word(r->name));
        return 0;
    }
    printf("backup root %s (%s) is left out of backups: the last scan did not find %lld of its files in the folder\n"
           "there, so nothing in it is backed up, new files included. If they really were deleted:\n"
           "  brodalf-cli scan %s --gone %s\n"
           "If it is somewhere else now:  brodalf-cli root-move %s %s <its folder now>\n",
           r->name, r->path, (long long)r->files_gone, db, sh_word(r->name), db, sh_word(r->name));
    return 0;
}

/* "2 of them with fewer than 2 copies"; of a single one, without
 * "1 of it" (critique 0.26.0, 69). */
static const char *few_of(int64_t kept, int64_t few, int64_t copies, char *buf, size_t cap)
{
    if (kept == 1) snprintf(buf, cap, "with %s%lld %s", few ? "fewer than " : "at least ", (long long)copies, copies == 1 ? "copy" : "copies");
    else snprintf(buf, cap, "%lld of them with fewer than %lld %s", (long long)few, (long long)copies, copies == 1 ? "copy" : "copies");
    return buf;
}

/* A mass change counts, lists and undoes only files the scans saw changed
 * or deleted: a root whose files all went at once is held instead, and none
 * of them is among those (bd_root_replaced). Each is named, before and after
 * restore --changed. */
static int held_not_in_cb(void *ctx, const bd_root_left_out *r)
{
    int *n = ctx;
    if (r->why != BD_ROOT_HELD || !bd_root_replaced(r->files_gone, r->files_new)) return 0;
    ++*n;
    fprintf(msg_out(), "not among them: backup root %s (%s): all or most of its files are gone too, with other files in their\n"
                       "place, and restore --changed brings none of its %s back. Restore it on its own:\n"
                       "  brodalf-cli restore %s <folder to restore to> --root %s\n",
            r->name, r->path, count_of(r->files_gone, "file", "files"), sh_word(g_cat_path ? g_cat_path : "<database>"), sh_word(r->name));
    return 0;
}

static int say_held_not_in(bd_catalog *cat)
{
    int n = 0;
    bd_list_roots_left_out(cat, 0, held_not_in_cb, &n, NULL);
    return n;
}

/* All of it, for a view that says none of it itself. */
static void say_unseen(bd_catalog *cat, const bd_unseen *u, int limit, FILE *out)
{
    say_not_scanned(cat, u->roots_not_scanned, out);
    if (roots_away(u) && !g_json) bd_list_roots_left_out(cat, 0, print_held_root, NULL, NULL);
    else if (roots_away(u)) fprintf(out, "%s left out of backups (roots says why)\n", count_of(roots_away(u), "backup root is", "backup roots are"));
    if (u->files_not_yet || u->files_unreadable || u->files_cloud || u->folders) say_unread(cat, 0, limit, out);
    say_behind(cat, 0, limit, out);
}

/* The change many files made at once that stops the backup the user is
 * told to run: over every drive, or on the drive suggested alone, where it
 * is a large share of what that one holds (critique 0.26.0, 49). 1 when
 * there is one; on: that drive, or "" for all of them. */
static int suggested_mass(bd_catalog *cat, const bd_risk_help *h, int64_t *held, int64_t *changed, char *on, size_t cap)
{
    int64_t deleted = 0;
    int mass = 0;
    on[0] = '\0';
    bd_mass_change(cat, held, changed, &deleted, &mass);
    if (mass || !h) return mass;
    bd_backup_preview_info pv;
    if (bd_backup_preview(cat, h->media_id, 0, &pv) != BD_OK || pv.refused_why || !pv.mass_change) return 0;
    *held = pv.files_held;
    *changed = pv.held_changed;
    if (!pv.held_everywhere) snprintf(on, cap, "%s", h->label);
    return 1;
}

static void say_mass(int64_t held, int64_t changed, const char *on)
{
    if (on[0])
        printf("%lld of the %lld files \"%s\" holds changed or were deleted since its last backup, so a backup to it stops for them\n"
               "until you look: see them with\n"
               "  brodalf-cli changed %s %s\n", (long long)changed, (long long)held, on, CATT("<database>"), sh_word(on));
    else if (changed > held) /* a backup met them before a drive had each as it was */
        printf("%lld files changed at once while a backup ran, and not all of them are on a drive as they were\n"
               "before, so a backup stops for them until you look: see them with\n"
               "  brodalf-cli changed %s\n", (long long)changed, CATT("<database>"));
    else
        printf("%lld of the %lld files your drives hold changed or were deleted since their last backup, so a\n"
               "backup stops for them until you look: see them with\n"
               "  brodalf-cli changed %s\n", (long long)changed, (long long)held, CATT("<database>"));
}

/* That, and the only two ways on: as long as nobody said which it is, no drive is
 * named to be plugged in. drive: one that is plugged in, or NULL. */
static void say_mass_open(int64_t held, int64_t changed, const char *on, const char *drive)
{
    if (!mass_met(changed, "")) {
        say_mass(held, changed, on);
        printf("If you did not make the change, it can be ransomware: unplug your backup drives now; once this\n"
               "PC is clean, put them back with\n"
               "  brodalf-cli restore %s <folder to restore to> --changed\n", CATT("<database>"));
    }
    printf("If you did, the next backup needs your word for it:\n"
           "  brodalf-cli backup %s %s --accept-changes\n", CATT("<database>"), drive ? sh_word(drive) : "<drive name>");
}

/* The drives count, but have no room for these files: a bigger one is what
 * is missing, and "why a drive does not count" explains nothing (critique
 * 0.26.0, 50). */
static void say_no_room(const bd_risk_unhelped_info *un)
{
    char size[32];
    human_bytes(un->bytes_no_room, size, sizeof(size));
    printf(CATF("none of your drives has the room for %s (%s): free some space on one, or set up a bigger drive, on\n"
                "another disk than your files:  brodalf-cli drive <database> <drive folder> <name>\n"),
           count_of(un->files_no_room, "file", "files"), size);
}

static int other_help_cb(void *ctx, const bd_risk_help *h)
{
    int64_t *w = ctx; /* the drive suggested; then whether another has room */
    if (h->media_id != w[0] && !h->write_refused && !h->read_errors && (h->free_bytes < 0 || h->files_fit > 0)) w[1] = 1;
    return (int)w[1];
}

/* 1 if any file is short of the copies you want (exit 2). */
#define PUT_BACK "put the BRODALF folder back to where it was, as said above: the copies on that drive count again then"

static int print_risk_stats(bd_catalog *cat, int64_t source_id, int all, const doubt_ctx *doubt)
{
    bd_target t;
    bd_target_get(cat, &t);
    bd_risk_stats st;
    risk_print rp = {0, all ? 0 : 50};
    /* A root the last scan held back is a problem to look at, too
     * (critique 0.25.0, 10). */
    bd_safety sf;
    if (bd_safety_get(cat, source_id, &sf) != BD_OK) fprintf(stderr, "%s\n", bd_catalog_error(cat));
    st = sf.risk;
    const bd_unseen un = sf.unseen;
    int64_t held = roots_away(&un);
    int short_of = sf.problem;
    if (g_json) {
        J_OBJ(NULL);
        j_int("target_copies", t.copies);
        j_int("target_places", t.places);
        j_int("files_total", st.files_total);
        j_int("files_at_risk", st.files_at_risk);
        j_int("oldest_scan_ms", bd_oldest_scan_ms(cat));
        j_int("files_no_copy", st.files_no_copy);
        j_int("files_uncounted_only", st.files_uncounted_only);
        j_int("bytes_at_risk", st.bytes_at_risk);
        j_int("deleted_kept", st.deleted_kept);
        j_int("deleted_short", st.deleted_short);
        j_int("left_out_kept", st.left_out_kept); /* of deleted_kept */
        j_int("left_out_short", st.left_out_short); /* of deleted_short */
        j_int("old_versions_kept", st.old_versions_kept);
        j_int("old_versions_short", st.old_versions_short);
        j_int("roots_not_scanned", st.roots_not_scanned);
        j_int("roots_held", un.roots_held);
        unseen_json(&un);
        /* As need --json: a backup stops until it is accepted (critique
         * 0.25.0, 23). */
        int64_t mh = 0, mc = 0, md = 0;
        int mass = 0;
        bd_mass_change(cat, &mh, &mc, &md, &mass);
        j_bool("mass_change", mass);
        if (mass) j_int("mass_change_files", mc);
        j_int("files_need_passphrase", st.files_need_passphrase);
        J_ARR("files");
        bd_list_at_risk(cat, source_id, print_risk, &rp, NULL);
        J_END_ARR();
        J_ARR("drives_that_help");
        bd_list_risk_help_root(cat, source_id, print_risk_help, NULL);
        J_END_ARR();
        risk_held_ctx rh = {NULL, 0, 0, 0};
        J_ARR("drives_held");
        bd_list_risk_held_root(cat, source_id, print_risk_held, &rh);
        J_END_ARR();
        J_END();
        return short_of;
    }
    char size[32];
    human_bytes(st.bytes_at_risk, size, sizeof(size));
    printf("goal: %d %s in %d %s\n", t.copies, t.copies == 1 ? "copy" : "copies", t.places, t.places == 1 ? "place" : "places");
    /* "No copy at all" only of files that have none: a copy on a drive
     * that does not count is still there (UX review 5, CLI A6). */
    int64_t none = st.files_no_copy - st.files_uncounted_only;
    printf("%lld of %lld file%s %s short of it (%s)", (long long)st.files_at_risk, (long long)st.files_total,
           PL(st.files_total), st.files_at_risk == 1 ? "is" : "are", size);
    if (none) printf(", %lld with no copy at all", (long long)none);
    if (st.files_uncounted_only)
        printf(", %lld with copies only on drives that do not count (drives says why)", (long long)st.files_uncounted_only);
    putchar('\n');
    say_scan_when(cat);
    say_looked_when(cat);
    say_by_date(cat, -1, stdout);
    /* What those wait for is the passphrase, not a drive (critique 0.21.0, 12). */
    if (st.files_need_passphrase) say_key_env();
    if (st.files_need_passphrase)
        printf("%lld of them %s set to be encrypted and wait%s for the passphrase: plugging in a drive\n"
               "alone does not back %s up (a backup in a terminal asks for it; BRODALF_PASSPHRASE for scripts)\n",
               (long long)st.files_need_passphrase, st.files_need_passphrase == 1 ? "is in a folder" : "are in folders",
               st.files_need_passphrase == 1 ? "s" : "", st.files_need_passphrase == 1 ? "it" : "them");
    /* The list says the same as the line above (UX review 0.19.0, 32). */
    rp.none_words = !st.files_uncounted_only ? "no copy"
                    : !none                  ? "copies only on drives that do not count"
                                             : "no copy that counts";
    if (st.roots_not_scanned)
        printf("%s not finished a scan yet, so %s files are not all counted here: scan to finish\n",
               count_of(st.roots_not_scanned, "backup root has", "backup roots have"), st.roots_not_scanned == 1 ? "its" : "their");
    if (held) bd_list_roots_left_out(cat, source_id, print_held_root, NULL, NULL);
    /* Files a skip rule leaves out are not deleted (critique 0.25.0, 39). */
    char fewer[64];
    int64_t del_kept = st.deleted_kept - st.left_out_kept, del_short = st.deleted_short - st.left_out_short;
    if (del_kept)
        printf("%s kept on drives, %s\n", count_of(del_kept, "deleted file is", "deleted files are"),
               few_of(del_kept, del_short, t.copies, fewer, sizeof(fewer)));
    if (st.left_out_kept)
        printf("%s by a skip rule %s kept on drives, %s\n",
               count_of(st.left_out_kept, "file left out", "files left out"),
               st.left_out_kept == 1 ? "is" : "are", few_of(st.left_out_kept, st.left_out_short, t.copies, fewer, sizeof(fewer)));
    if (st.old_versions_kept)
        printf("%s kept on drives, %s\n", count_of(st.old_versions_kept, "older version is", "older versions are"),
               few_of(st.old_versions_kept, st.old_versions_short, t.copies, fewer, sizeof(fewer)));
    if (st.files_at_risk) {
        g_list_keys_max = rp.limit;
        bd_list_at_risk(cat, source_id, risk_key_cb, NULL, NULL);
        bd_list_at_risk(cat, source_id, print_risk, &rp, NULL);
        keys_free(&g_list_keys);
        if (rp.limit && st.files_at_risk > rp.shown)
            printf("  ... and %lld more (--all lists them all)\n", (long long)(st.files_at_risk - rp.shown));
        /* What no drive can take as things are: files of roots left out
         * (critique 0.26.0, 26), files no scan has read, cloud files. */
        int64_t away = 0;
        bd_risk_roots_away_root(cat, source_id, print_root_away, NULL, &away);
        bd_risk_unhelped_info uh;
        memset(&uh, 0, sizeof(uh));
        bd_risk_unhelped_root(cat, source_id, &uh);
        say_unread(cat, source_id, 0, stdout);
        say_behind(cat, source_id, 0, stdout);
        if (st.files_at_risk <= away + uh.files_unread + uh.files_cloud + uh.files_behind) {
            if (!away) puts("no drive can take them until then");
            return short_of;
        }
        /* A mass change held: a backup to any drive stops until it is accepted, as
         * need says (critique 0.25.0, 23), and none is to be plugged in. */
        int64_t m_held = 0, m_changed = 0;
        char on[256];
        if (suggested_mass(cat, NULL, &m_held, &m_changed, on, sizeof(on))) {
            say_mass_open(m_held, m_changed, on, NULL);
            return short_of;
        }
        help_print hp;
        memset(&hp, 0, sizeof(hp));
        hp.heading = "back up to these next:";
        bd_list_risk_help_root(cat, source_id, print_help_best, &hp);
        int helps = hp.n;
        if (helps && suggested_mass(cat, hp.have ? &hp.best : NULL, &m_held, &m_changed, on, sizeof(on))) {
            char drv[300] = "<drive name>";
            if (hp.have) snprintf(drv, sizeof(drv), "\"%s\"", hp.label);
            fputs("but ", stdout);
            say_mass(m_held, m_changed, on);
            printf(CATF("If you made the change, back up with --accept-changes, as in\n"
                        "  brodalf-cli backup <database> %s --accept-changes\n"), drv);
        }
        risk_held_ctx held_drives = {helps ? "  " : "", 0, 0, 0};
        /* Not where a drive above takes them all. */
        if (!hp.have || hp.best.files_fit < st.files_at_risk)
            bd_list_risk_held_root(cat, source_id, print_risk_held, &held_drives);
        if (!helps && !held_drives.n) {
            media_count mc = {0, 0};
            bd_list_media_light(cat, media_count_cb, &mc);
            if (!mc.drives)
                puts(CATT("no backup drive yet: set one up, on another disk than your files:\n"
                          "  brodalf-cli drive <database> <drive folder> <name>"));
            else if (uh.files_no_room && !uh.files_no_drive)
                say_no_room(&uh);
            else if (doubt->back)
                puts(PUT_BACK);
            else if (doubt->unseen)
                say_plug_in_first(doubt);
            else if (doubt->wiped)
                /* The wiped drive said first is the one to use again (fix
                 * check 0.26.0, 20). */
                puts("back up next to the wiped drive, once it is set up again as said above");
            else
                puts(CATT("none of your drives can take them: set up another drive, on another disk than your files:\n"
                          "  brodalf-cli drive <database> <drive folder> <name>\n"
                          "  (brodalf-cli drives <database> says why a drive does not count)"));
        }
    } else {
        say_unread(cat, source_id, 5, stdout);
    }
    return short_of;
}

static int g_shadow_tried; /* --shadow-copy was given, and one was taken or tried */

/* --shadow-copy: the files in use the step just met are copied out of a
 * shadow copy (this needs administrator rights), so the step can run again
 * and read those copies. 1 if any is ready (unstage afterwards), 0 if not. */
static int shadow_stage(bd_catalog *cat, int64_t in_use, char **dir)
{
    *dir = NULL;
    if (!in_use) return 0;
    fprintf(msg_out(), "%lld file%s in use by another program: reading %s from a shadow copy of %s drive\n",
            (long long)in_use, in_use == 1 ? " is" : "s are", in_use == 1 ? "it" : "them", in_use == 1 ? "its" : "their");
    g_shadow_tried = 1;
    int ready = bd_shadow_stage(cat, dir);
    if (ready < 0) {
        fprintf(stderr, "brodalf: no shadow copy: %s\n", bd_catalog_error(cat));
        return 0;
    }
    if (ready == 0) { bd_shadow_unstage(cat, *dir); free(*dir); *dir = NULL; return 0; }
    fprintf(msg_out(), "%d of them %s copied from the shadow copy; reading %s now\n", ready, ready == 1 ? "was" : "were",
            ready == 1 ? "that copy" : "those copies");
    /* Some drive could not have one: the files on it stay unread. */
    if (bd_catalog_error(cat)[0]) fprintf(stderr, "brodalf: %s, so files in use there are still not read\n", bd_catalog_error(cat));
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

/* The files in use a shadow copy could help with (can), or could not:
 * counted, or printed. */
typedef struct { int can, n, show; } in_use_pick;

static int print_in_use_of(void *ctx, const char *path, int64_t size)
{
    in_use_pick *p = ctx;
    if (bd_shadow_possible(path) != p->can) return 0;
    if (!p->show) {
        p->n++;
        return 0;
    }
    int shown = 0;
    return print_in_use(&shown, path, size);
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
    /* A shadow copy is named only for files on a drive that can have one,
     * and not once it was tried. */
    in_use_pick can = {1, 0}, cannot = {0, 0};
    if (!g_shadow_tried) bd_list_in_use(cat, print_in_use_of, &can);
    if (can.n) {
        printf("%d file%s in use by another program and %s skipped; close it and run this again, or run this as\n"
               "administrator with --shadow-copy to read %s from a shadow copy of %s drive:\n", can.n,
               can.n == 1 ? " is" : "s are", can.n == 1 ? "was" : "were", can.n == 1 ? "it" : "them", can.n == 1 ? "its" : "their");
        can.show = 1;
        bd_list_in_use(cat, print_in_use_of, &can);
        if (count <= can.n) return;
        count -= can.n;
        cannot.show = 1;
    }
    printf("%lld %sfile%s in use by another program and %s skipped; close it and run this again:\n", (long long)count, can.n ? "more " : "",
           count == 1 ? " is" : "s are", count == 1 ? "was" : "were");
    if (can.n) bd_list_in_use(cat, print_in_use_of, &cannot);
    else bd_list_in_use(cat, print_in_use, &n);
}

/* What the restore was of, for the drives marked lost or broken that hold
 * what it could not restore (U29). */
static int64_t g_rs_source, g_rs_node;
static const char *g_rs_rel;
/* restore and restore-plan --before: the time asked for, 0 without. */
static int64_t g_rs_before;
static int g_rs_then; /* say_then of the restore: the date is not sure, or files were forgotten since */

/* What the date of --before stood for: the scan whose files a restore
 * gives. 1 when the PC's clock was wrong around then, so that it may be
 * another one that was meant. as_then: how many files are as they were then,
 * not_then: how many are not, or did not come back. */
static int say_then(bd_catalog *cat, int64_t source_id, const char *rel, int plan, int64_t as_then, int64_t not_then)
{
    bd_then t;
    bd_forgotten lost;
    if (bd_forgotten_get(cat, source_id, rel, g_rs_before, &lost) != BD_OK) return 1;
    if (bd_then_get(cat, g_rs_before, source_id, &t) != BD_OK) return 1;
    if (g_json) {
        j_int("as_of_scan_ms", t.scan_ms);
        j_bool("as_of_not_sure", t.unsure);
        j_int("files_forgotten_since", lost.files);
        if (lost.files) j_int("last_forgotten_ms", lost.last_ms);
        return t.unsure || lost.files;
    }
    char day[48];
    format_day(t.scan_ms, day, sizeof(day));
    if (lost.files) {
        char on[48];
        const char *them = lost.files == 1 ? "it" : "them";
        format_day(lost.last_ms, on, sizeof(on));
        printf("not in it: %s there then, and %s forgotten since (%s%s): BRODALF knows no more of %s\n", count_of(lost.files, "file was", "files were"), lost.files == 1 ? "was" : "were",
               lost.files == 1 ? "" : "the last on ", on, them);
        if (lost.sealed < lost.files)
            printf("Copies of %s are still on your drives unless you deleted them there. Look in the BRODALF folder of each drive,\nunder %s%s, and copy them back by hand\n", them, lost.dir,
                   lost.more_dirs ? " and other folders" : "");
        if (lost.sealed) printf("%s only encrypted copies, or copies on a drive that hides names, which cannot be found by hand\n", count_of(lost.sealed, "of them has", "of them have"));
    }
    if (t.scan_ms && as_then > 0)
        printf(not_then || lost.files ? "every other file %s as the scan of %s found it\n" : "every file %s as the scan of %s found it\n", plan ? "comes back" : "is", day);
    if (t.unsure)
        printf("the clock of this PC was wrong around then, so the scan you mean may be the one before that or the one after:\n"
               "look at a file or two you know; another --before time gives another scan\n");
    return t.unsure || lost.files;
}

/* The files a restore did not bring back, whatever the reason: the one
 * count behind its words, its exit code and what it says of a date. Those
 * back as an older version (files_older_version) are not among them. */
static int64_t restore_left(const bd_restore_stats *rs)
{
    return rs->files_no_copy + rs->files_offline + rs->files_failed + rs->files_need_passphrase + rs->files_conflict +
           rs->files_cannot_write + rs->files_link;
}

/* The same for a plan, with every drive in it plugged in: what the restore
 * will leave. sealed: files that wait for the passphrase; full: it does not
 * fit where it goes. */
static int64_t plan_left(const bd_restore_counts *c, int64_t sealed, int keep_both, int full)
{
    return c->files_no_copy + sealed + c->files_link + (keep_both ? 0 : c->files_in_the_way) + (full != 0);
}

#define NO_COPY_SHOWN 20

static int no_copy_cb(void *ctx, const char *path)
{
    int *n = ctx;
    if (g_json) {
        j_key(NULL);
        j_text(path);
    } else if ((*n)++ < NO_COPY_SHOWN) {
        printf("  %s\n", path);
    }
    return 0;
}

static const char *g_rs_nothing; /* why the restore matched no file; NULL when it did */

/* Whole files found on a drive after a backup was cut off, taken by their
 * place, size and date. */
static void say_not_read(bd_catalog *cat, int64_t media_id, int64_t n)
{
    if (!n) return;
    const char *drive = media_id ? label_of(cat, media_id) : "";
    printf("%s not read yet, and a drive can lose what it was sent last when the power goes. To be sure, read %s back:\n  brodalf-cli verify %s %s --unread\n",
           count_of(n, "file of them was", "files of them were"), n == 1 ? "it" : "them", CATT("<database>"), *drive ? sh_word(drive) : "<drive>");
}

#define UNLISTED_SHOWN 8

typedef struct { FILE *out; int n, most; } unlisted_shown; /* most 0: all */

static int unlisted_cb(void *ctx, const char *path, int64_t size, const char *file)
{
    unlisted_shown *l = ctx;
    char bytes[32];
    if (l->most && l->n++ >= l->most) return 1;
    human_bytes(size, bytes, sizeof(bytes));
    if (*file) fprintf(l->out, "  %s (%s), in the place of %s\n", path, bytes, file);
    else fprintf(l->out, "  %s (%s)\n", path, bytes);
    return 0;
}

static int unlisted_json_cb(void *ctx, const char *path, int64_t size, const char *file)
{
    (void)ctx;
    J_OBJ(NULL);
    j_str("path", path);
    j_int("bytes", size);
    if (*file) j_str("in_the_place_of", file);
    J_END();
    return 0;
}

/* A file that no version is and that has the place of one of the files of
 * root/rel ("" of all) may be a newer version of it: by its date, or where
 * the copy of the database on the drive knows more than this one. A copy that
 * the disk damaged, of what is backed up well by now, is none. */
typedef struct { const char *in; int found; } unlisted_in;

static int unlisted_in_cb(void *ctx, const char *path, int64_t size, const char *file)
{
    unlisted_in *u = ctx;
    size_t n = strlen(u->in);
    (void)path;
    (void)size;
    u->found = *file && strncmp(file, u->in, n) == 0 && (!n || !file[n] || file[n] == '/');
    return u->found;
}

/* Whether the drive's copy of the database knows more than this one. */
static int unlisted_known(bd_catalog *cat, int64_t media_id, bd_drive_catalog *of)
{
    bd_drive_catalog dc;
    int knows = bd_media_catalog_compare(cat, media_id, &dc) == BD_OK && dc.path && (dc.other_copy || dc.newer);
    if (of) *of = dc;
    return knows;
}

static int unlisted_of(bd_catalog *cat, int64_t source_id, const char *rel)
{
    char in[4096];
    bd_unlisted u;
    root_by_id root = {0};
    root.id = source_id;
    if (source_id) bd_list_source_rows(cat, root_by_id_cb, &root);
    snprintf(in, sizeof(in), "%s%s%s", root.name, rel && *rel ? "/" : "", rel ? rel : "");
    unlisted_in is = {in, 0};
    for (int64_t at = 0; !is.found && bd_unlisted_next(cat, at, &u); at = u.media_id)
        if (unlisted_known(cat, u.media_id, NULL)) bd_list_unlisted(cat, u.media_id, unlisted_in_cb, &is);
        else is.found = bd_unlisted_newer(cat, u.media_id, source_id, rel);
    return is.found;
}

/* Files backed up after the copy this database was recovered from: they are
 * on the drive, and not in this database, so neither a restore nor a scan
 * without their folders brings them back (critique 0.26.0, 20). roots: 1 a
 * backup root's folder is gone, 0 all are here, -1 not looked at. 1 if said. */
static void say_unlisted(bd_catalog *cat)
{
    static int said;
    bd_unlisted u;
    int any = 0, in_copy = 0;
    if (said || g_json) return;
    for (int64_t at = 0; bd_unlisted_next(cat, at, &u); at = u.media_id) {
        char size[32];
        human_bytes(u.unknown_bytes, size, sizeof(size));
        /* A backup this database does not know may have put them there; what
         * tells is the copy of the database that knows it. */
        bd_drive_catalog dc;
        if (unlisted_known(cat, u.media_id, &dc)) {
            char written[32];
            format_day(dc.written_ms, written, sizeof(written));
            fprintf(msg_out(), u.unknown == 1 ? "note: %s (%s) on \"%s\" is no version of a file that this database knows, so no restore\n"
                                                "brings it back, and it may be newer than what this database knows. The copy of the database\n"
                                                "there from %s knows more. First bring that in:  brodalf-cli take-in %s %s\nIn %s\n"
                                              : "note: %s (%s) on \"%s\" are no version of a file that this database knows, so no restore\n"
                                                "brings them back, and they may be newer than what this database knows. The copy of the database\n"
                                                "there from %s knows more. First bring that in:  brodalf-cli take-in %s %s\nIn %s\n",
                    count_of(u.unknown, "file", "files"), size, label_of(cat, u.media_id), written, CATT("<database>"), sh_word(label_of(cat, u.media_id)), u.folder);
            in_copy++;
        } else
            fprintf(msg_out(), u.unknown == 1 ? "note: %s (%s) on \"%s\" is no version of a file that this database knows, so no restore\n"
                                                "brings it back: a copy the disk damaged, a file changed on the drive, a copy from a backup that this\n"
                                                "database does not know, or not BRODALF's. In\n%s\n"
                                              : "note: %s (%s) on \"%s\" are no version of a file that this database knows, so no restore\n"
                                                "brings them back: copies the disk damaged, files changed on the drive, copies from a backup that this\n"
                                                "database does not know, or not BRODALF's. In\n%s\n",
                    count_of(u.unknown, "file", "files"), size, label_of(cat, u.media_id), u.folder);
        free(dc.path);
        unlisted_shown l = {msg_out(), 0, UNLISTED_SHOWN};
        bd_list_unlisted(cat, u.media_id, unlisted_cb, &l);
        if (u.unknown > UNLISTED_SHOWN)
            fprintf(msg_out(), "  and %lld more; all of them:  brodalf-cli leftovers %s %s\n", (long long)(u.unknown - UNLISTED_SHOWN), CATT("<database>"), sh_word(label_of(cat, u.media_id)));
        any++;
        said = 1;
    }
    if (any > in_copy) fprintf(msg_out(), "look at them before you wipe the drive. Once that is dealt with:  brodalf-cli catch-up %s --keep\n", CATT("<database>"));
}

static int say_lacks(bd_catalog *cat, int roots)
{
    char folder[4096], list[128], when[32];
    int64_t saved = 0;
    say_unlisted(cat);
    if (!bd_recover_lacks(cat, &saved, folder, sizeof(folder), list, sizeof(list))) return 0;
    format_day(saved, when, sizeof(when));
    fprintf(msg_out(), "note: a copy of this database did not open, and the newest before it was saved %s: files backed up\n"
                       "after that may be on the drive although this database does not list them, and a restore does not bring\n"
                       "them back%s\n", saved > 0 ? when : "at a time not known", roots == 1 ? "; with a backup root's folder gone, a scan cannot find them again either" : "");
    if (list[0])
        fprintf(msg_out(), "to find them, look in %s:\n%s there names where the newest copy of each file is\n", folder, list);
    else
        fprintf(msg_out(), "the copy that did not open is in %s\n", folder);
    /* Said until they are known, or the person says so; not beside files that
     * the same word would leave older than they were. */
    bd_behind b;
    if (roots < 0 && bd_behind_get(cat, 0, &b) == BD_OK && !b.older && !b.missing && !bd_behind_unknown(cat, 0))
        fprintf(msg_out(), "once you have what you want of them:  brodalf-cli catch-up %s --keep\n", CATT("<database>"));
    return 1;
}

static void lacks_json(bd_catalog *cat)
{
    char folder[4096], list[128];
    bd_unlisted u;
    if (bd_unlisted_next(cat, 0, &u)) {
        J_ARR("files_matching_nothing");
        for (int64_t at = 0; bd_unlisted_next(cat, at, &u); at = u.media_id) {
            J_OBJ(NULL);
            j_str("drive", label_of(cat, u.media_id));
            j_int("files", u.unknown);
            j_int("bytes", u.unknown_bytes);
            j_str("folder", u.folder);
            j_str("example", u.example);
            J_ARR("all");
            bd_list_unlisted(cat, u.media_id, unlisted_json_cb, NULL);
            J_END_ARR();
            J_END();
        }
        J_END_ARR();
    }
    if (!bd_recover_lacks(cat, NULL, folder, sizeof(folder), list, sizeof(list))) return;
    j_str("later_files_may_be_in", folder);
    j_str("later_files_list", list);
}

static int j_path_cb(void *ctx, const char *path)
{
    (void)ctx;
    j_key(NULL);
    j_text(path);
    return 0;
}

/* Files gone in a change of many files at once (ransomware that renamed
 * them) are not in a restore of what is there now, and those of an earlier,
 * smaller burst of it come back as it left them: how to get them, first.
 * 1 when there are any. */
static void say_as_now(const bd_restore_hit *h)
{
    const char *it = h->as_now == 1 ? "it" : "them";
    printf("NOTE: %s rewritten in that change, or in a smaller one in the week before, and backed up like that. A\n"
           "restore of the folders as they are now brings %s back like that too, not as before the change; those below do.\n",
           count_of(h->as_now, "file was", "files were"), it);
}

/* Of the change that waits: the files of which the drives have nothing as they were before it. */
static void say_waits_not_held(bd_catalog *cat, int64_t source_id, const char *rel)
{
    bd_mass_past p;
    int n = 0;
    if (bd_mass_past_waits(cat, source_id, rel, &p, &n) != BD_OK || !n || p.by_scans || p.files_held == p.files + p.files_earlier) return;
    printf("Of the files that it hit:");
    say_held(stdout, cat, &p, 0);
}

static int say_restore_hit(bd_catalog *cat, int64_t source_id, const char *rel, const bd_restore_opts *ro)
{
    bd_restore_hit h;
    if (ro->changed_only || ro->with_deleted || ro->deleted_only || ro->before_ms || ro->before_change || bd_restore_hit_get(cat, source_id, rel, &h) != BD_OK || (!h.gone && !h.changed && !h.as_now)) return 0;
    if (g_json) return h.gone || h.as_now;
    if (!h.gone) {
        int64_t n = h.changed ? h.changed : h.as_now;
        printf("%s changed in a change of many files at once: that is what ransomware encrypting files looks\n"
               "like. If it was that, unplug your backup drives now, and restore only once this PC is clean. Your drives\n"
               "hold %s as before.\n", count_of(n, "file was", "files were"), n == 1 ? "it" : "them");
        if (h.as_now) say_as_now(&h);
        say_waits_not_held(cat, source_id, rel);
        printf("To get back the files of that change alone, each as it was before:\n"
               "  brodalf-cli restore %s <folder to restore to> --changed\n"
               "or every file, with those as they were before:\n"
               "  brodalf-cli restore %s <folder to restore to> --before-change\n", CATT("<database>"), CATT("<database>"));
        return h.as_now > 0;
    }
    printf(CATF("%s gone from %s since the last backup, in a change of many files at once: that is what\n"
                "ransomware encrypting files looks like. If it was that, unplug your backup drives now, and restore\n"
                "only once this PC is clean. Your drives hold %s. A restore of the folders as they are\n"
                "now leaves %s out: get %s back as %s with\n"
                "  brodalf-cli restore <database> <folder to restore to> --changed\n"
                "or, with every other file as it was last,\n"
                "  brodalf-cli restore <database> <folder to restore to> --before-change\n"),
           count_of(h.gone, "file is", "files are"), h.gone == 1 ? "its folder" : "their folders", h.gone == 1 ? "it" : "them",
           h.gone == 1 ? "it" : "them", h.gone == 1 ? "it" : "them", h.gone == 1 ? "it was" : "they were");
    if (h.as_now) say_as_now(&h);
    say_waits_not_held(cat, source_id, rel);
    if (h.came)
        printf("%s in that change; no drive holds %s\n", count_of(h.came, "file came", "files came"), h.came == 1 ? "it" : "them");
    return 1;
}

static void hit_json(bd_catalog *cat, int64_t source_id, const char *rel)
{
    bd_restore_hit h;
    if (bd_restore_hit_get(cat, source_id, rel, &h) != BD_OK) return;
    j_int("files_gone_in_change", h.gone);
    j_int("files_came_in_change", h.came);
    if (h.changed || h.as_now) {
        j_int("files_changed_in_change", h.changed);
        j_int("files_back_as_change_left_them", h.as_now);
    }
    bd_mass_past p;
    int n = 0;
    if (bd_list_mass_past(cat, source_id, rel, &p, 1, &n) != BD_OK || !n) return;
    char when[32];
    before_words(p.before_ms, when, sizeof(when));
    j_int("files_differ_since_change", p.files_back + p.files_later + p.files_gone);
    j_int("files_held_as_before", p.files_held);
    j_int("files_held_in_an_older_version", p.files_held_older);
    j_int("files_only_on_lost_drives", p.files_lost);
    j_int("files_never_backed_up_as_before", p.files_never);
    j_str("before_change", when);
}

static int not_deleted_cb(void *ctx, const bd_changed_info *c)
{
    *(int64_t *)ctx -= c->deleted != 0;
    return 0;
}

static int64_t g_rs_since; /* which change it undoes, as it was before it ran (bd_change_since) */
/* What is in a restore that no backup follows any more, and what the drives
 * hold that is not in it: neither may be missed. plan: before it runs. */
static void say_not_followed(bd_catalog *cat, int64_t source_id, const char *rel, const bd_restore_opts *ro, int plan)
{
    bd_restore_left_out lo;
    bd_restore_opts gone = {0};
    bd_restore_counts dc;
    bd_restore_hit h;
    bd_restore_went w;
    if (bd_restore_left_out_get(cat, source_id, rel, ro, &lo) != BD_OK) memset(&lo, 0, sizeof(lo));
    /* Deleted from their folders: not those of a change of many files at
     * once, which are said on their own. */
    gone.deleted_only = gone.without_left_out = 1;
    gone.picks = ro->picks;
    gone.n_picks = ro->n_picks;
    int64_t deleted = 0, went = 0, since = 0; /* went: as files came that look encrypted; since: after the change that is undone began */
    if ((!ro->before_ms || ro->before_change) && !ro->changed_only && !ro->with_deleted && !ro->deleted_only && bd_restore_plan_counts(cat, source_id, rel, NULL, &gone, NULL, NULL, &dc) == BD_OK) {
        int64_t junk = 0;
        if (bd_deleted_junk(cat, source_id, rel, &junk) != BD_OK) junk = 0;
        deleted = dc.files - dc.files_no_copy - junk;
        const int64_t change = !ro->before_change ? 0 : !plan ? g_rs_since : ro->before_ms > 0 ? ro->before_ms : bd_change_since(cat);
        if (ro->before_change) bd_list_change_files(cat, ro->before_ms, source_id, rel, BD_CHANGE_HIT, not_deleted_cb, &deleted, NULL);
        else if (bd_restore_hit_get(cat, source_id, rel, &h) == BD_OK) deleted -= h.gone;
        if (bd_gone_with_change(cat, source_id, rel, change, &went) != BD_OK) went = 0;
        /* Those gone since that change began are said on their own, with the restore's result or here. */
        if (change > 0) bd_list_change_files(cat, change, source_id, rel, BD_CHANGE_GONE, NULL, NULL, &since);
        if (since && plan && !g_json) say_gone_since(stdout, cat, change, source_id, rel, since, 0);
        deleted -= since ? since : went;
        if (deleted < 0) deleted = 0;
    }
    if (ro->changed_only || ro->before_change || bd_restore_went_get(cat, source_id, rel, ro->before_ms, &w) != BD_OK) memset(&w, 0, sizeof(w));
    char first[48], last[48], from[120], size[32], when[32];
    before_words(w.before_ms, when, sizeof(when));
    if (g_json) {
        j_int(ro->without_left_out ? "files_left_out_not_in_it" : "files_left_out", lo.files);
        if (lo.files) j_int("left_out_since_ms", lo.first_ms);
        j_int("files_deleted_not_in_it", deleted);
        j_int("files_gone_as_encrypted_came_not_in_it", went);
        if (!ro->before_ms || ro->before_change) return;
        j_int("files_gone_in_the_week_before", w.files);
        if (w.files) j_str("before_they_went", when);
        return;
    }
    if (lo.files) {
        format_day(lo.first_ms, first, sizeof(first));
        format_day(lo.last_ms, last, sizeof(last));
        human_bytes(lo.bytes, size, sizeof(size));
        if (strcmp(first, last) == 0) snprintf(from, sizeof(from), "since %s", first);
        else snprintf(from, sizeof(from), "since between %s and %s", first, last);
        int one = lo.files == 1;
        if (ro->without_left_out)
            printf("not in it: %s (%s) that a skip rule leaves out of backups %s, as you asked with\n--without-left-out; your drives hold %s as %s then\n",
                   count_of(lo.files, "file", "files"), size, from, one ? "it" : "them", one ? "it was" : "they were");
        else
            printf("among them %s (%s) that a skip rule leaves out of backups %s:\n%s back as %s then%s\n",
                   count_of(lo.files, "file", "files"), size, from, one ? "it comes" : "they come", one ? "it was" : "they were",
                   plan ? ", or not at all with --without-left-out" : "");
    }
    if (went && !since)
        printf("not in it: %s gone from %s as the new files came that look encrypted: it need not have been\n"
               "you who deleted %s. Your drives still hold %s, and %s brings %s back%s\n",
               count_of(went, "file", "files"), went == 1 ? "its folder" : "their folders", went == 1 ? "it" : "them", went == 1 ? "it" : "them",
               ro->before_change ? "--deleted" : "--before-change", went == 1 ? "it" : "them", ro->before_change ? "" : " in the place of the new ones");
    if (deleted)
        printf("not in it: %s deleted from %s before, which your drives still hold: --deleted\nrestores %s, and deleted lists %s\n",
               count_of(deleted, "file", "files"), deleted == 1 ? "its folder" : "their folders", deleted == 1 ? "it" : "them", deleted == 1 ? "it" : "them");
    if (w.files) {
        printf("not in it: %s there in the week before, and gone from %s by then: deleted, or\nrenamed and changed. Your drives still hold %s. ",
               count_of(w.files, "file that was", "files that were"), w.files == 1 ? "its folder" : "their folders", w.files == 1 ? "it" : "them");
        if (w.files_back)
            printf("If that was not you, this brings %s back too, with everything as it was then:\n  brodalf-cli restore %s <folder to restore to> --before \"%s\"\n",
                   w.files_back == w.files ? w.files == 1 ? "it" : "them" : count_of(w.files_back, "of them", "of them"), CATT("<database>"), when);
        else
            printf("\n");
        if (w.files_back < w.files) printf("--deleted restores every file that was deleted%s\n", w.files_back ? ", the others too" : "");
    }
}

/* What the restore was of: said with its result (print_restore_stats). */
static int g_rs_untold; /* files are in it, or left out, of which nobody can tell whether that change hit them */
static int g_rs_others; /* what a change that was not undone left is in it, and nobody was asked about that one */
static int g_rs_few; /* 1: look for files that look encrypted, though no change of many is known; 2: there were */

static int change_json_cb(void *ctx, const bd_changed_info *c)
{
    char path[8192];
    (void)ctx;
    snprintf(path, sizeof(path), "%s/%s", c->source_name, c->rel_path);
    j_key(NULL);
    j_text(path);
    return 0;
}

static void change_names_json(bd_catalog *cat, const char *key, bd_change_file kind, int64_t n)
{
    if (!n) return;
    J_ARR(key);
    bd_list_change_files(cat, g_rs_since, g_rs_source, g_rs_rel, kind, change_json_cb, NULL, NULL);
    J_END_ARR();
}

/* Of a restore that undid a change of many files, or gave a date: how many files
 * it gave as before, and what it did with the others that changed since. */
static void say_undone(bd_catalog *cat, const bd_restore_stats *rs)
{
    const bd_restore_opts *ro = g_rs_opts;
    if (!ro) return;
    if (g_json) {
        j_int("files_as_before_the_change", rs->files_as_before);
        j_int("files_as_before_not_sure", rs->files_unsure);
        j_int("files_as_before_wait_for_a_drive", rs->files_before_waits);
        j_int("files_as_before_never_backed_up", rs->files_before_never);
        j_int("files_under_another_name", rs->files_other_name);
        j_int("files_new_with_the_change_left_out", rs->files_came_left_out);
        j_int("files_new_with_the_change_not_sure", rs->files_came_unsure);
        j_int("files_unaccounted", rs->files_unaccounted);
    } else if (rs->files_unaccounted)
        printf("%s to come back, and BRODALF cannot say what became of %s (each is named above): that is a fault of BRODALF's.\n"
               "Take %s as not restored: the drives still hold %s (restore-version brings one)\n", count_of(rs->files_unaccounted, "file was", "files were"),
               rs->files_unaccounted == 1 ? "it" : "them", rs->files_unaccounted == 1 ? "it" : "them", rs->files_unaccounted == 1 ? "it" : "them");
    if (g_rs_before) say_own_as_then(cat, g_rs_source, g_rs_rel, g_rs_before);
    if (!ro->before_change && !ro->changed_only) return;
    if (ro->not_sure) return;
    if (!g_json && rs->files_as_before)
        printf("%s as %s before the change of many files hit %s (each is named above); what that left is kept (versions lists it)\n",
               count_of(rs->files_as_before, "file is", "files are"), rs->files_as_before == 1 ? "it was" : "they were", rs->files_as_before == 1 ? "it" : "them");
    if (!g_json && rs->files_before_waits)
        printf("%s, hit by it too: as before %s only on drives that are not plugged in, or are marked lost (each is named above)\n",
               count_of(rs->files_before_waits, "file is not here yet", "files are not here yet"), rs->files_before_waits == 1 ? "it is" : "they are");
    if (!g_json && rs->files_before_never)
        printf("%s, hit by it too: %s never backed up as before, so no drive has %s\n", count_of(rs->files_before_never, "file is not in this", "files are not in this"),
               rs->files_before_never == 1 ? "it was" : "they were", rs->files_before_never == 1 ? "it" : "them");
    if (!g_json && rs->files_other_name)
        printf("%s the contents under another name, that of a copy made as the change began (each is named above, with both)\n", count_of(rs->files_other_name, "file that it took has", "files that it took have"));
    if (!g_json && rs->files_unsure) {
        const char *it = rs->files_unsure == 1 ? "it" : "them";
        printf("%s as before it too, though it cannot be told whether it hit %s (each is named above): found with the others,\n%s can still be read, or %s like a vault or a film. Look at %s. ",
               count_of(rs->files_unsure, "file is", "files are"), it, rs->files_unsure == 1 ? "it" : "they", rs->files_unsure == 1 ? "is" : "are", it);
        say_newer_ones(cat, g_rs_source, g_rs_rel, g_rs_since, rs->files_unsure);
    }
    if (!g_json && rs->files_came_left_out)
        printf("%s new with that change, and so left out (each is named above)%s\n", count_of(rs->files_came_left_out, "file was", "files were"),
               !rs->files_came_unsure ? "" : rs->files_came_unsure == rs->files_came_left_out ? rs->files_came_left_out == 1 ? ": look whether it is yours" : ": look whether they are yours"
                                                                                                : ": look whether some are yours");
    int64_t own = 0, kept = 0;
    const int64_t gone = rs->files_gone_since;
    /* Of a change that waits, --changed brings all that raised the alarm, and what cannot be told: only what
     * was new with it, or went, can be left out. */
    const int waits = ro->changed_only && ro->before_ms <= 0;
    if (!waits) bd_list_change_files(cat, g_rs_since, g_rs_source, g_rs_rel, BD_CHANGE_OWN, NULL, NULL, &own);
    const bd_change_file untold = waits ? BD_CHANGE_UNTOLD : BD_CHANGE_KEPT;
    bd_list_change_files(cat, g_rs_since, g_rs_source, g_rs_rel, untold, NULL, NULL, &kept);
    g_rs_untold = kept || gone || rs->files_unsure || rs->files_came_unsure || (own && ro->changed_only) || rs->files_burst_unsure || rs->files_other_name;
    if (g_json) {
        j_int("files_of_yours_newest", ro->before_change ? own : 0);
        j_int("files_of_yours_left_out", ro->before_change ? 0 : own);
        j_int("files_newest_not_sure", kept);
        j_int("files_gone_since_the_change", gone);
        change_names_json(cat, "of_yours_named", BD_CHANGE_OWN, own);
        change_names_json(cat, "newest_not_sure_named", untold, kept);
        change_names_json(cat, "gone_since_the_change_named", BD_CHANGE_GONE, gone);
        return;
    }
    if (kept) {
        if (ro->before_change)
            printf("%s in the newest version, though it cannot be told whether that change left %s so", count_of(kept, "file is", "files are"), kept == 1 ? "it" : "them");
        else
            printf("not in it: %s, as it cannot be told whether that change left %s so: look at %s where %s", count_of(kept, "file", "files"), kept == 1 ? "it" : "them", kept == 1 ? "it" : "them",
                   kept == 1 ? "it is" : "they are");
        say_change_names(stdout, cat, g_rs_since, g_rs_source, g_rs_rel, untold, 1);
        char when[32];
        before_words(g_rs_since, when, sizeof(when));
        printf("look at %s; every file as it was before that change, %s too:\n  brodalf-cli restore %s <another folder> --before \"%s\"\n", kept == 1 ? "it" : "them", kept == 1 ? "it" : "they",
               CATT("<database>"), when);
    }
    say_gone_since(stdout, cat, g_rs_since, g_rs_source, g_rs_rel, gone, 1);
    if (own) {
        if (ro->before_change)
            printf(own == 1 ? "%s changed since then too, but found by another scan, and is as a program leaves it: your own work, in its newest version" : "%s changed since then too, but found by other scans, and are as a program leaves them: your own work, in the newest version",
                   count_of(own, "file was", "files were"));
        else
            printf(own == 1 ? "not in it: %s changed since then too, but not by that change: your own work, which is newer where it is" : "not in it: %s changed since then too, but not by that change: your own work, which is newer where it is",
                   count_of(own, "file that was", "files that were"));
        say_change_names(stdout, cat, g_rs_since, g_rs_source, g_rs_rel, BD_CHANGE_OWN, 1);
    }
}

/* ... and the changes that it did not undo, whose files are in it as those left them. */
static void say_not_undone(bd_catalog *cat)
{
    if (!g_rs_opts || !(g_rs_opts->before_change || g_rs_opts->changed_only) || g_rs_since < 0) return;
    if (say_few(cat, g_rs_source, g_rs_rel, 0, g_rs_since)) g_rs_others = 1;
    say_mass_past_but(cat, g_rs_source, g_rs_rel, g_rs_since, &g_rs_others);
}

/* The database was recovered from a drive, and another one was not plugged in since:
 * what was backed up to that one last is not in what is known here, so nothing
 * above says that it is missing. */
typedef struct { char names[1200]; int n; int64_t since; } not_since;

static int not_since_cb(void *ctx, const bd_media_info *m)
{
    not_since *s = ctx;
    if (m->lost_ms || m->connected || m->last_seen_ms >= s->since) return 0;
    size_t len = strlen(s->names);
    if (s->n < 8) snprintf(s->names + len, sizeof(s->names) - len, "%s\"%s\"", s->n ? ", " : "", m->label);
    else if (s->n == 8) snprintf(s->names + len, sizeof(s->names) - len, ", ...");
    s->n++;
    return 0;
}

static void say_not_since_recovered(bd_catalog *cat)
{
    not_since s;
    memset(&s, 0, sizeof(s));
    s.since = bd_catalog_recovered_ms(cat);
    if (!s.since) return;
    bd_list_media_light(cat, not_since_cb, &s);
    if (!s.n) return;
    if (g_json) {
        j_str("drives_not_seen_since_recovered", s.names);
        return;
    }
    printf(CATF("This database was recovered from a drive, and %s not plugged in since: %s. What was backed up\n"
                "there last may be newer than what came back, or missing from it. Plug it in, bring in what it knows, and\n"
                "restore again:  brodalf-cli take-in <database> <drive>\n"),
           s.n == 1 ? "another one was" : "others were", s.names);
}

static void print_restore_stats(bd_catalog *cat, const bd_restore_stats *rs)
{
    int conflicts = 0;
    if (rs->files_need_passphrase) say_key_env();
    if (g_json) {
        J_OBJ(NULL);
        j_int("files_restored", rs->files_restored);
        j_int("bytes_restored", rs->bytes_restored);
        j_int("files_already_there", rs->files_already_there);
        j_int("files_offline", rs->files_offline);
        j_int("files_no_copy", rs->files_no_copy);
        if (!g_rs_before && !(g_rs_opts && g_rs_opts->before_change)) hit_json(cat, g_rs_source, g_rs_rel);
        j_int("files_need_passphrase", rs->files_need_passphrase);
        j_int("files_failed", rs->files_failed);
        j_int("files_conflict", rs->files_conflict);
        j_int("files_older_version", rs->files_older_version);
        j_int("files_older_damaged", rs->files_older_damaged);
        j_int("files_older_retired", rs->files_older_retired);
        j_int("files_older_unread", rs->files_older_unread);
        j_int("files_beside", rs->files_beside);
        j_int("files_cannot_write", rs->files_cannot_write);
        j_int("files_not_confirmed", rs->files_not_confirmed);
        j_int("files_retired", rs->files_retired);
        j_int("files_link", rs->files_link);
        j_int("files_no_good_copy", rs->files_no_good_copy);
        j_int("files_before_burst", rs->files_before_burst);
        j_int("files_after_burst", rs->files_after_burst);
        if (g_rs_opts && g_rs_opts->changed_only) j_int("files_others", rs->files_others); /* not in it */
        if (g_rs_before) g_rs_then = say_then(cat, g_rs_source, g_rs_rel, 0, 0, 0);
        if (g_rs_nothing) j_str("nothing_to_restore", g_rs_nothing);
        j_int("files_left_out_other_there", rs->files_left_out_there);
        if (g_rs_opts) say_not_followed(cat, g_rs_source, g_rs_rel, g_rs_opts, 0);
        say_undone(cat, rs);
        if (g_rs_few && say_few(cat, g_rs_source, g_rs_rel, 0, -1)) g_rs_few = 2;
        say_not_undone(cat);
        J_ARR("conflicts");
        bd_list_restore_conflicts(cat, print_conflict, &conflicts);
        J_END_ARR();
        j_int("files_no_room", rs->files_no_room);
        J_ARR("no_room_for"); /* the first BD_NO_ROOM_NAMED of them */
        bd_list_restore_no_room(cat, j_path_cb, NULL);
        J_END_ARR();
        lacks_json(cat);
        if (!g_rs_before) say_not_since_recovered(cat);
        J_END();
        return;
    }
    char restored[32];
    human_bytes(rs->bytes_restored, restored, sizeof(restored));
    printf("restore: %lld restored (%s), %lld already there, %lld on drives that are not connected, ",
           (long long)rs->files_restored, restored, (long long)rs->files_already_there,
           (long long)(rs->files_offline - rs->files_retired));
    /* Only on drives marked lost or broken, plugged in or not: not "on
     * drives that are not connected" (U29). */
    const char *gone = bd_drives_wiped(cat) ? "drives marked lost or broken, or found wiped" : "drives marked lost or broken";
    if (rs->files_retired) printf("%lld only on %s, ", (long long)rs->files_retired, gone);
    printf(g_rs_before ? "%lld never backed up as they were then, " : "%lld never backed up, ",
           (long long)(rs->files_no_copy - rs->files_no_good_copy - rs->files_came_since));
    if (rs->files_came_since) printf("%lld that came with the change and %s never backed up, ", (long long)rs->files_came_since, rs->files_came_since == 1 ? "was" : "were");
    /* Backed up, but every copy damaged or missing: not "never backed up" (U71). */
    int unsure = rs->files_no_good_copy && gone_unsure(cat);
    if (rs->files_no_good_copy) printf(unsure ? "%lld with no good copy known so far, " : "%lld with no good copy left, ", (long long)rs->files_no_good_copy);
    printf("%lld failed\n", (long long)rs->files_failed);
    if (unsure) say_gone_places(cat, 0, rs->files_no_good_copy);
    if (rs->files_offline > rs->files_retired) bd_list_media_light(cat, tell_moved_cb, NULL);
    /* Its newest contents were backed up, but no copy of them is good:
     * not "never backed up" (U71). */
    int64_t older_never = rs->files_older_version - rs->files_older_damaged - rs->files_older_retired - rs->files_older_unread;
    if (older_never > 0)
        printf("%lld file%s back as an older version: %s newest contents were never backed up"
               " (each is named above)\n", (long long)older_never, older_never == 1 ? " came" : "s came",
               older_never == 1 ? "its" : "their");
    if (rs->files_older_damaged)
        printf("%lld file%s back as an older version: every copy of %s newest contents was found damaged, missing or unreadable"
               " (each is named above)\n", (long long)rs->files_older_damaged, rs->files_older_damaged == 1 ? " came" : "s came",
               rs->files_older_damaged == 1 ? "its" : "their");
    if (rs->files_older_retired)
        printf("%lld file%s back as an older version: %s newest contents are only on %s"
               " (each is named above; drive-found if one is back)\n", (long long)rs->files_older_retired,
               rs->files_older_retired == 1 ? " came" : "s came", rs->files_older_retired == 1 ? "its" : "their", gone);
    if (rs->files_older_unread)
        printf("%lld file%s back as an older version: %s changed since a scan last read %s, and none could read the newest\n"
               "contents (in use, no permission, or only online), so they were never backed up (each is named above)\n",
               (long long)rs->files_older_unread, rs->files_older_unread == 1 ? " came" : "s came",
               rs->files_older_unread == 1 ? "it" : "they", rs->files_older_unread == 1 ? "it" : "them");
    if (rs->files_before_burst)
        /* Not their latest backed-up contents: those came from an earlier
         * burst of the same change (U111). */
        printf("%lld file%s as %s before an earlier burst of the same change, a scan that found many of the changed\n"
               "files rewritten at once (each is named above); what that scan found is kept (versions lists it)\n",
               (long long)rs->files_before_burst, rs->files_before_burst == 1 ? " goes back" : "s go back",
               rs->files_before_burst == 1 ? "it was" : "they were");
    if (rs->files_burst_unsure > rs->files_after_burst)
        printf("that scan may have found your own work: then look for the newer %s where %s (your drives keep %s too)\n", rs->files_before_burst == 1 ? "version" : "versions",
               rs->files_before_burst == 1 ? "the file is" : "the files are", rs->files_before_burst == 1 ? "it" : "them");
    if (rs->files_after_burst)
        printf("%s as such an earlier scan found %s, just before this change (each is named above): if that was not you, look at %s, and\nget an older version (versions lists them)\n",
               count_of(rs->files_after_burst, "file comes", "files come"), rs->files_after_burst == 1 ? "it" : "them", rs->files_after_burst == 1 ? "it" : "them");
    if (g_rs_before)
        g_rs_then = say_then(cat, g_rs_source, g_rs_rel, 0, rs->files_restored + rs->files_already_there - rs->files_older_version,
                 restore_left(rs) + rs->files_older_version);
    say_undone(cat, rs);
    if (rs->files_others)
        printf(CATF("only what the change hit is in this: %s not. This brings every file:\n"
                    "  brodalf-cli restore <database> <folder to restore to> --before-change\n"),
               count_of(rs->files_others, "other file that your drives hold is", "other files that your drives hold are"));
    if (g_rs_few && say_few(cat, g_rs_source, g_rs_rel, 0, -1)) g_rs_few = 2;
    say_not_undone(cat);
    if (g_rs_opts) say_not_followed(cat, g_rs_source, g_rs_rel, g_rs_opts, 0);
    if (rs->files_left_out_there)
        printf("%s left alone: a skip rule leaves %s out of backups, and what is there now is not what your drives hold\n",
               count_of(rs->files_left_out_there, "file there was", "files there were"), rs->files_left_out_there == 1 ? "it" : "them");
    if (rs->files_beside)
        printf("%lld file%s restored beside another file already where %s, as \"name (restored <day>)\""
               " (each is named above)\n", (long long)rs->files_beside, rs->files_beside == 1 ? " was" : "s were",
               rs->files_beside == 1 ? "it goes" : "they go");
    if (rs->files_cannot_write && rs->files_not_named)
        printf("%lld files could not be written where they go: %lld of them are named above, with why, and %lld more did not\n"
               "fit either; no other drive would help\n", (long long)rs->files_cannot_write,
               (long long)(rs->files_cannot_write - rs->files_not_named), (long long)rs->files_not_named);
    else if (rs->files_cannot_write)
        printf("%lld file%s not be written where %s (each is named above, with why); no other drive"
               " would help\n", (long long)rs->files_cannot_write, rs->files_cannot_write == 1 ? " could" : "s could",
               rs->files_cannot_write == 1 ? "it goes" : "they go");
    if (rs->files_not_confirmed)
        /* Back, but not confirmed: not "could not be written" (U84). */
        printf("%lld file%s back, but the disk did not confirm that %s: restore again to make sure\n",
               (long long)rs->files_not_confirmed, rs->files_not_confirmed == 1 ? " is" : "s are",
               rs->files_not_confirmed == 1 ? "it lasts" : "they last");
    if (rs->files_link)
        printf("%lld file%s left alone: on the way to where %s, a folder is a link or junction to another folder, or a"
               " file is where a folder must go (named above); nothing is restored through it\n", (long long)rs->files_link,
               rs->files_link == 1 ? " was" : "s were", rs->files_link == 1 ? "it goes" : "they go");
    if (rs->files_need_passphrase)
        printf("%lld file%s only on encrypted copies: run the same restore again with the passphrase (from a"
               " terminal, or with BRODALF_PASSPHRASE set) to restore %s too\n", (long long)rs->files_need_passphrase,
               rs->files_need_passphrase == 1 ? " is" : "s are", rs->files_need_passphrase == 1 ? "it" : "them");
    retired_names rn;
    char rw[1400];
    if (rs->files_retired && retired_find(cat, g_rs_source, g_rs_rel, g_rs_node, &rn)) {
        retired_words(&rn, rw, sizeof(rw));
        printf("%lld file%s %s\n", (long long)rs->files_retired, rs->files_retired == 1 ? " is" : "s are", rw);
    }
    if (rs->files_offline > rs->files_retired)
        /* restore-version names the drive itself (critique 0.25.0, 13). */
        puts(g_rs_node ? "plug in the drive named above and run the same restore-version again"
                       : "run the same restore again with the other drives (restore-plan says which); what is there is kept");
    if (rs->files_conflict) {
        printf("%lld file%s left alone because another file is already where %s:\n", (long long)rs->files_conflict,
               rs->files_conflict == 1 ? " was" : "s were", rs->files_conflict == 1 ? "it would go" : "they would go");
        bd_list_restore_conflicts(cat, print_conflict, &conflicts);
        puts("nothing was overwritten; move those aside and run the restore again to get the backed-up ones, or run it"
             " with --keep-both to restore each beside the one there");
    }
    if (!g_rs_node) say_lacks(cat, -1);
    if (!g_rs_before) say_not_since_recovered(cat);
}

/* ---- Recovering a lost catalog -------------------------------------------- */

/* Every copy of the catalog on the drives given, to try newest first; more
 * than one catalog needs --id. */
typedef struct {
    char path[4096];
    int64_t revision, saved_ms;
    int head;      /* the newest copy in its folder */
    int bad;       /* did not open in this run: damaged */
    const char *drive; /* the drive folder given it was found on */
    int rev_unknown; /* a file given by hand, whose name does not say its revision (U74) */
} copy_try;
typedef struct {
    int n, catalogs;
    const char *want;
    char id[64];
    copy_try *tries;
    int ntries, cap;
    const char *drive_now;
} copies_found;

/* When a database copy was saved, read from inside it where it is plain
 * and sound; else its file's date, said as such: a copy touched or copied
 * by hand does not keep its save time as its file's (critique 0.25.0, 47).
 * "saved 2026-12-17 20:47" or "file dated 2026-12-17 20:53". */
static const char *copy_when(const char *path, int64_t file_ms, char *out, size_t cap)
{
    int64_t ms = 0;
    char day[32];
    int known = bd_catalog_copy_saved_time(path, &ms) == BD_OK;
    format_day(known ? ms : file_ms, day, sizeof(day));
    snprintf(out, cap, "%s %s", known ? "saved" : "file dated", day);
    return out;
}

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
    memset(t, 0, sizeof(*t));
    snprintf(t->path, sizeof(t->path), "%s", c->path);
    t->revision = c->revision;
    t->saved_ms = c->saved_ms;
    t->drive = f->drive_now;
}

/* The folder a copy is in, to tell copies of one drive folder apart. */
static size_t folder_len(const char *path)
{
    const char *a = strrchr(path, '/'), *b = strrchr(path, '\\');
    if (b && (!a || b > a)) a = b;
    return a ? (size_t)(a - path) : 0;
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
        int64_t ms = 0;
        int known = bd_catalog_copy_saved_time(c->path, &ms) == BD_OK;
        J_OBJ(NULL);
        j_str("catalog_id", c->catalog_id);
        j_str("path", c->path);
        j_int("revision", c->revision);
        j_int("saved_ms", known ? ms : c->saved_ms);
        j_bool("saved_ms_is_file_date", !known);
        char roots[600];
        int64_t files = 0;
        if (bd_catalog_copy_about(c->path, roots, sizeof(roots), NULL, &files) == BD_OK) {
            j_str("roots", roots);
            j_int("files", files);
        }
        J_END();
    } else {
        char when[64];
        fprintf(msg_out(), "  database %s: revision %lld, %s (%s)\n", c->catalog_id, (long long)c->revision,
                copy_when(c->path, c->saved_ms, when, sizeof(when)), c->path);
        /* Whose it is, by more than its ID (critique 0.26.0, 96). */
        char roots[600];
        int64_t files = 0;
        if (bd_catalog_copy_about(c->path, roots, sizeof(roots), NULL, &files) == BD_OK && roots[0])
            fprintf(msg_out(), "    %lld file%s in %s\n", (long long)files, PL(files), roots);
    }
    /* Its older copies too, to fall back on. */
    add_try(f, c);
    for (int i = 0; i < f->ntries; i++)
        if (strcmp(f->tries[i].path, c->path) == 0) f->tries[i].head = 1;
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

/* How a copy is named when it does not open: by its revision where its
 * name says it, and by its path. */
static const char *copy_said(const copy_try *t, char *buf, size_t cap)
{
    if (t->rev_unknown) snprintf(buf, cap, "the copy %s", t->path);
    else snprintf(buf, cap, "revision %lld (%s)", (long long)t->revision, t->path);
    return buf;
}

/* What went wrong opening the new database made from copy t, said of the
 * copy: the new file is gone by then, and its name means nothing (U74). */
static const char *open_error_of(const copy_try *t, const char *dest, const char *err, char *buf, size_t cap)
{
    size_t dl = strlen(dest), n = 0;
    buf[0] = 0;
    for (const char *p = err; *p && n + 1 < cap;) {
        if (dl && strncmp(p, dest, dl) == 0) {
            n += (size_t)snprintf(buf + n, cap - n, "%s", t->path);
            if (n >= cap) { n = cap - 1; break; }
            p += dl;
        } else {
            buf[n++] = *p++;
        }
    }
    buf[n < cap ? n : cap - 1] = 0;
    return buf;
}

/* The databases the drives hold copies of, when --id names none of them
 * (U74): each id once, with its newest revision and save day. */
typedef struct { char text[2000]; size_t len; char ids[16][64]; int n; } ids_found;

static int ids_found_cb(void *ctx, const bd_catalog_copy_info *c)
{
    ids_found *f = ctx;
    for (int i = 0; i < f->n; i++)
        if (strcmp(f->ids[i], c->catalog_id) == 0) return 0;
    if (f->n == 16 || f->len >= sizeof(f->text)) return 0;
    snprintf(f->ids[f->n++], 64, "%s", c->catalog_id);
    char when[64];
    int k = snprintf(f->text + f->len, sizeof(f->text) - f->len, "%s%s (revision %lld, %s)", f->len ? "; " : "",
                     c->catalog_id, (long long)c->revision, copy_when(c->path, c->saved_ms, when, sizeof(when)));
    if (k > 0) f->len = f->len + (size_t)k < sizeof(f->text) ? f->len + (size_t)k : sizeof(f->text);
    return 0;
}

static int newest_first(const void *a, const void *b)
{
    const copy_try *x = a, *y = b;
    if (x->revision != y->revision) return x->revision > y->revision ? -1 : 1;
    if (x->saved_ms != y->saved_ms) return x->saved_ms > y->saved_ms ? -1 : 1;
    return 0;
}

static int count_source_cb(void *ctx, const bd_source_info *s)
{
    (void)s;
    (*(int *)ctx)++;
    return 0;
}

typedef struct { bd_catalog *cat; int n, held; } missing_roots; /* held: of them, those a restore can give files back of */

static int missing_root_cb(void *ctx, const bd_source_info *s)
{
    missing_roots *m = ctx;
    if (!s->missing) return 0;
    m->n++;
    int64_t files = 0, held = 0;
    bd_source_restorable(m->cat, s->source_id, &files, &held);
    m->held += held > 0;
    fprintf(msg_out(), s->other_disk ? "  %s: another disk is at %s now than the one it was on%s\n"
                       : s->files_gone > 0 ? "  %s: the folder at %s lacks most or all of its files%s\n" : "  %s was at %s, which is not there now%s\n",
            s->name, s->path, files && !held ? " (no drive has a copy of any of them)" : "");
    return 0;
}

/* Every argument that is not an option: as many as were given. */
static const char **g_pos;

static int recover_notes(bd_catalog *cat, int64_t rev, int64_t saved_ms, const char *const *given, int ngiven, const char *dest,
                         int older, const char *from_path);

/* A copy of another line of the database (a copy of it used apart, such as
 * the database as it was before it was recovered from an older copy), at
 * path on drive: the recovery took the one saved last, and this one can be
 * taken in. */
static void say_other_line(const char *drive, const char *path, int64_t rev, int64_t ms, int64_t mine_ms)
{
    char when[32], mine[32];
    format_day(ms, when, sizeof(when));
    format_day(mine_ms, mine, sizeof(mine));
    fprintf(msg_out(), mine_ms > 0 && ms > mine_ms
                           ? "note: %s holds a copy of this database saved later than this one (revision %lld, saved %s; this\n"
                             "one %s). It was used apart from this one, and each knows backups that the other does not.\n"
                           : "note: %s holds another copy of this database (revision %lld, saved %s; this one %s): it was used\n"
                             "apart from this one, on another PC or before an earlier recovery, and may know backups that this one does not.\n",
            drive, (long long)rev, when, mine_ms > 0 ? mine : "?");
    fprintf(msg_out(), "Bring in what it knows:  brodalf-cli take-in %s %s\n", CATT("<database>"), sh_word(path));
}

/* The errno of a write the place for the recovered database refused: its
 * own doing (full, not to be written, below a file, a name it cannot
 * have), so no fault to report (critique 0.25.0, 54). */
static int recover_dest_refused(int e)
{
    return e == ENOSPC || e == EROFS || e == EACCES || e == EPERM || e == ENOTDIR || e == EEXIST || e == EISDIR ||
           e == ENAMETOOLONG || e == EINVAL || e == ENOENT;
}

/* The copies of the database on the drive that know what this one does not
 * (or the one copy given) are taken in. -1 done; else the exit code, with the
 * database closed. */
static int connect_plugged_as(bd_catalog *cat, int64_t *ids, int cap, int quiet);

static int take_in(bd_catalog *cat, const char *target)
{
    int64_t media = 0;
    size_t len = strlen(target);
    int one_copy = !is_folder(target) && path_exists(target) && len > 8 && strcmp(target + len - 8, ".brodalf") == 0, n = 0;
    bd_take_in_stats all;
    memset(&all, 0, sizeof(all));
    if (!one_copy) {
        g_taking_in = 1;
        bd_status cs = connect_target(cat, target, &media);
        if (cs != BD_OK) return drive_refused(cat, cs);
    }
    /* What copies are on is known by the drives plugged in too. */
    int64_t plugged[64];
    connect_plugged_as(cat, plugged, 64, 1);
    if (bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat) && ensure_unlocked(cat) != 0) {
        close_cat(cat);
        return 1;
    }
    char secret[512] = "";
    bd_status s = one_copy ? bd_take_in(cat, target, NULL, g_recovery, &all, log_line, NULL) : bd_take_in_drive(cat, media, NULL, g_recovery, &all, log_line, NULL);
    if (s == BD_ERR_PASSPHRASE) {
        bd_drive_catalog dc;
        memset(&dc, 0, sizeof(dc));
        if (!one_copy) bd_media_catalog_compare(cat, media, &dc);
        fprintf(stderr, "%s opens with a passphrase that this database does not have\n", dc.path ? dc.path : target);
        free(dc.path);
        if ((g_recovery ? get_recovery_key(secret, sizeof(secret)) : get_passphrase(secret, sizeof(secret))) != 0) {
            close_cat(cat);
            return 1;
        }
        s = one_copy ? bd_take_in(cat, target, secret, g_recovery, &all, log_line, NULL) : bd_take_in_drive(cat, media, secret, g_recovery, &all, log_line, NULL);
    }
    clear_progress();
    memset(secret, 0, sizeof(secret));
    if (s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE || s == BD_ERR_FORMAT || s == BD_ERR_NOT_FOUND) {
        char m[1200];
        snprintf(m, sizeof(m), all.taken ? "%s. What other copies there know was brought in" : "%s. Nothing was changed", bd_catalog_error(cat));
        return refuse(cat, m);
    }
    if (s != BD_OK) return fail(cat, s, "cannot bring in what the drive knows");
    n = one_copy ? !all.known : all.taken;
    bd_behind b;
    memset(&b, 0, sizeof(b));
    bd_behind_get(cat, 0, &b);
    if (g_json) {
        J_OBJ(NULL);
        j_int("copies_of_the_database", n);
        j_int("backups", all.jobs);
        j_int("files_new", all.files);
        j_int("versions_new", all.versions);
        j_int("copies_new", all.copies);
        j_int("drives_new", all.drives);
        j_int("roots_new", all.roots);
        j_int("never_backed_up_there", all.never_backed);
        j_int("files_older_here", b.older);
        j_int("files_missing_here", b.missing);
        j_int("copies_of_the_database_damaged", all.damaged);
        lacks_json(cat);
        behind_json(cat, 0);
        J_END();
        return -1;
    }
    if (!n) {
        puts(all.damaged ? "this database knows all that the other copies there know: nothing to bring in" : "this database knows all that the copy knows: nothing to bring in");
        say_lacks(cat, -1);
        return -1;
    }
    /* No file and no copy of one: that a disk was emptied, a drive lost or found, ... */
    if (!all.versions && !all.copies)
        printf("brought in: what it knows of the drives (%s, no new version). No file on this PC or on a drive was changed\n", count_of(all.jobs, "backup", "backups"));
    else
        printf("brought in: %s with %s and %s on the drives. No file on this PC or on a drive was changed\n", count_of(all.jobs, "backup", "backups"), count_of(all.versions, "version", "versions"),
               count_of(all.copies, "copy", "copies"));
    if (all.unlisted)
        printf(all.unlisted == 1 ? "%s on the drive was not in the list there, as after a backup that was cut off: it is among them\n"
                                 : "%s on the drive were not in the list there, as after a backup that was cut off: they are among them\n",
               count_of(all.unlisted, "whole file", "whole files"));
    say_not_read(cat, all.media_id, all.unlisted_unread);
    if (all.drives) printf("%s known now (drives lists them)\n", count_of(all.drives, "more drive is", "more drives are"));
    if (all.roots) printf("%s known now (roots lists them): a scan says which are here\n", count_of(all.roots, "more backup root is", "more backup roots are"));
    if (all.passphrase) puts("this database has the passphrase of the other one now, as that encrypted copies with it");
    if (all.never_backed)
        printf("%s changed there after the last backup, so what %s last held there is on no drive\n", count_of(all.never_backed, "file was", "files were"), all.never_backed == 1 ? "it" : "they");
    say_lacks(cat, -1);
    say_behind(cat, 0, 20, stdout);
    if (!b.change_ms) say_mass_past(cat, 0, NULL);
    return -1;
}

static int cmd_recover(int argc, char **argv)
{
    const char *from = argv[2];
    const char **pos = g_pos;
    int npos = positional(argc, argv, pos, argc);
    if (npos < 1)
        return refuse(NULL, "recover needs the drive (or the database copy) and where to keep the new database");
    const char *dest = pos[npos - 1];
    /* Every hint from here names the new database, not the drive or copy
     * it is recovered from (critique 0.21.0, 7). */
    g_cat_path = dest;
    /* The new database is a file: a folder given (or a name ending as one)
     * is refused before anything is made (critique 0.25.0, 54). */
    size_t dl = strlen(dest);
    if (!dl || dest[dl - 1] == '/' || dest[dl - 1] == '\\' || is_folder(dest)) {
        char m[4600];
        snprintf(m, sizeof(m), "%s is a folder: give the new database a file name, such as %s%scatalog.brodalf. Nothing was made",
                 dest, dest, dl && (dest[dl - 1] == '/' || dest[dl - 1] == '\\') ? "" : "/");
        return refuse(NULL, m);
    }
    /* Among a drive's database copies (or named like one), the next
     * recover takes it for the drive's newest copy (critique 0.25.0, 40). */
    if (bd_path_leads_to_drive_copy(dest)) {
        char m[4600];
        snprintf(m, sizeof(m), "%s is in a backup drive's BRODALF folder, among the database copies, or is named like one: the "
                               "next recover would take it for a copy of the database. Give the new database a place on this "
                               "computer. Nothing was made", dest);
        return refuse(NULL, m);
    }
    char top[1024];
    if (parent_missing(dest) && bd_disk_gone(dest, top, sizeof(top))) {
        char m[4600];
        snprintf(m, sizeof(m), "%s is not there now: give the new database a place on a disk that is there. If the database was on "
                               "that disk and it is not lost, plug it in instead. Nothing was made", top);
        return not_available(NULL, m);
    }
    /* A database there may be the one an earlier recover made before it
     * was stopped: its ID is then that of the copies, said below once they
     * are found (critique 0.23.0, U221). */
    char dest_id[64] = "";
    int dest_db = 0;
    if (path_exists(dest)) {
        bd_catalog *was = NULL;
        if (bd_catalog_file_needs_passphrase(dest)) dest_db = 1;
        else if (bd_catalog_open_read(dest, NULL, 0, &was) == BD_OK) {
            dest_db = 1;
            snprintf(dest_id, sizeof(dest_id), "%s", bd_catalog_uuid(was) ? bd_catalog_uuid(was) : "");
            bd_catalog_close(was);
        }
        if (!dest_db) return refuse(NULL, "there is already a file there: give a new name for the recovered database");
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
    /* Every drive folder given is there: one mistyped among several would
     * be passed over, and an older copy recovered (critique 0.25.0, 54). */
    for (int i = -1; !is_file && i < npos - 1; i++) {
        const char *drive = i < 0 ? from : pos[i];
        if (!is_folder(drive)) {
            char m[4600];
            snprintf(m, sizeof(m), path_exists(drive) ? "%s is not a folder: give the drive (or the folder the database copies "
                                                        "are in), or one database copy alone. Nothing was made"
                                                      : "%s is not there: check the path (a drive not plugged in: plug it in "
                                                        "first). Nothing was made",
                     drive);
            return refuse(NULL, m);
        }
    }
    if (g_json) J_OBJ(NULL);
    if (is_file) {
        if (npos > 1) { if (g_json) J_END(); return refuse(NULL, "give one database copy, or the drives to look on"); }
        /* Its revision and save time, from its name and modified time
         * until it is open, then from the database itself (critique
         * 0.21.0, 18). */
        int64_t rev = 0, saved = 0;
        int unknown = 0;
        if (bd_catalog_copy_file_info(from, &rev, &saved) != BD_OK || rev < 0) rev = 0, unknown = 1;
        bd_catalog_copy_info one = {"", from, rev, saved};
        add_try(&f, &one);
        if (f.ntries) f.tries[0].rev_unknown = unknown;
        f.n = 1;
    } else {
        if (g_json) J_ARR("found");
        for (int i = -1; i < npos - 1; i++) {
            const char *drive = i < 0 ? from : pos[i];
            if (!g_json) fprintf(msg_out(), "looking for database copies in %s\n", drive);
            f.drive_now = drive;
            int before = f.n;
            bd_find_catalog_copies(drive, copies_cb, &f);
            if (f.n == before) {
                /* BRODALF's folder was moved or renamed on it. */
                if (!g_json) fprintf(msg_out(), "  none in BRODALF at its top: looking in its other folders\n");
                bd_find_moved_catalog_copies(drive, copies_cb, &f);
            }
            /* One of several with nothing in it is no reason to stop, but it
             * is said (critique 0.25.0, 54). */
            if (npos > 1 && f.n == before)
                fprintf(msg_out(), "  no copy of %s there: the wrong folder, or a drive not backed up to?\n",
                        f.want ? "that database" : "a database");
        }
        if (g_json) J_END_ARR();
        if (f.n == 0) {
            if (g_json) J_END();
            free(f.tries);
            /* --id names none of the databases there: say which are (U74). */
            ids_found other;
            memset(&other, 0, sizeof(other));
            for (int i = -1; f.want && i < npos - 1; i++) bd_find_catalog_copies(i < 0 ? from : pos[i], ids_found_cb, &other);
            if (other.n) {
                char m[2400];
                snprintf(m, sizeof(m), "no copy of database %s was found there; %s copies of: %s", f.want,
                         npos > 1 ? "these drives hold" : "it holds", other.text);
                return refuse(NULL, m);
            }
            return refuse(NULL, "no database copy was found there, nor in its folders two levels down: a backup drive keeps them as "
                                "BRODALF/<database ID>/catalog-r<number>-<letters>.brodalf");
        }
        if (f.catalogs > 1) {
            if (g_json) J_END();
            free(f.tries);
            return refuse(NULL, "these drives hold copies of more than one database: say which with --id ID");
        }
    }
    if (!f.ntries) {
        if (g_json) J_END();
        return die(NULL, "cannot list the database copies");
    }
    if (dest_db) {
        if (g_json) J_END();
        free(f.tries);
        char m[1400];
        if (dest_id[0] && !is_file && !strcmp(dest_id, f.id))
            snprintf(m, sizeof(m), "%s is already there, and it is this database (the same database ID): one an earlier recover made. "
                                   "Use it as it is; a scan finishes what that recover did not:  brodalf-cli scan \"%s\"",
                     dest, dest);
        else if (!dest_id[0])
            snprintf(m, sizeof(m), "there is already a database there. If an earlier recover made it, use it as it is (a scan "
                                   "finishes what that recover did not:  brodalf-cli scan \"%s\"); else give a new name for the "
                                   "recovered database", dest);
        else
            snprintf(m, sizeof(m), "there is already a database there, another than the copies hold: give a new name for the "
                                   "recovered database");
        return refuse(NULL, m);
    }
    /* Newest first, across every drive. Which one is taken is the engine's
     * (bd_catalog_copies_pick): the newest of the line of the database saved
     * last, whatever its number (critique 0.26.0, 4). One that does not open
     * is passed over, and the choice made again. The passphrase is asked for
     * before anything is made, so Ctrl+C there leaves nothing (63). */
    qsort(f.tries, (size_t)f.ntries, sizeof(copy_try), newest_first);
    bd_copy_try *ct = calloc((size_t)f.ntries, sizeof(*ct));
    if (!ct) {
        if (g_json) J_END();
        free(f.tries);
        return die(NULL, "out of memory");
    }
    for (int i = 0; i < f.ntries; i++) {
        ct[i].path = f.tries[i].path;
        ct[i].revision = f.tries[i].revision;
        ct[i].file_ms = f.tries[i].saved_ms;
    }
    bd_catalog *cat = NULL;
    bd_copies_pick pk;
    char secret[512] = "";
    /* On a terminal a wrong passphrase is asked for again, three tries in
     * all (UX review 0.19.0, 35a). */
    int ask_again = isatty(fileno(stdin)) && !env_set(g_recovery ? "BRODALF_RECOVERY_KEY" : "BRODALF_PASSPHRASE");
    int have_secret = 0, wrong = 0, no_more_asking = 0, lost = -1;
    const char *secret_word = g_recovery ? "recovery key" : "passphrase";
#define RECOVER_ENDS() do { memset(secret, 0, sizeof(secret)); if (g_json) J_END(); free(ct); free(f.tries); } while (0)
    while (!cat) {
        bd_status s = bd_catalog_copies_pick(ct, f.ntries, have_secret ? secret : NULL, g_recovery, &pk);
        if (s != BD_OK) {
            RECOVER_ENDS();
            return die(NULL, s == BD_ERR_NOMEM ? "not enough memory to read the database copies" : "cannot read the database copies");
        }
        int64_t best_ms = pk.best < 0 ? 0 : ct[pk.best].saved_ms > 0 ? ct[pk.best].saved_ms : ct[pk.best].file_ms;
        for (int i = 0; i < f.ntries; i++) {
            if (!ct[i].bad || f.tries[i].bad) continue;
            char said[4200];
            f.tries[i].bad = 1;
            /* Every copy is looked at to find the newest: one that is only
             * an older copy costs nothing, and is said so. */
            int older = pk.best >= 0 && !bd_copy_later(&ct[i], &pk, ct[pk.best].revision, best_ms);
            fprintf(stderr, "brodalf: %s does not open: %s%s\n", copy_said(&f.tries[i], said, sizeof(said)), ct[i].why,
                    older ? " (it is an older copy: a newer one opens, so it is not needed)" : "");
        }
        int now_bad = pk.best >= 0 && bd_copies_later_bad(ct, f.ntries, &pk, ct[pk.best].revision, best_ms, NULL) >= 0;
        if (pk.best < 0 && pk.need_secret) {
            const copy_try *t = &f.tries[0];
            for (int i = 0; i < f.ntries; i++) if (!ct[i].bad) { t = &f.tries[i]; break; }
            if (g_recovery && !pk.with_secret) {
                /* None of them has one: they are from before a key was
                 * made, if one was (UX review 0.20.0, 3). */
                char m[900], day[64];
                copy_when(t->path, t->saved_ms, day, sizeof(day));
                snprintf(m, sizeof(m), "the newest copy of the database on %s (revision %lld, %s) has no recovery key: it is "
                                       "from before you made one. Recover from a drive backed up since you made the key, or use "
                                       "your passphrase (recover without --recovery-key)",
                         is_file ? "this file" : npos == 1 ? "this drive" : "these drives", (long long)t->revision, day);
                RECOVER_ENDS();
                return refuse(NULL, m);
            }
            if ((g_recovery ? get_recovery_key(secret, sizeof(secret)) : get_passphrase(secret, sizeof(secret))) != 0) {
                RECOVER_ENDS();
                return 1;
            }
            have_secret = 1;
            continue;
        }
        if (have_secret && pk.wrong_secret && !no_more_asking) {
            const copy_try *t = &f.tries[0];
            for (int i = 0; i < f.ntries; i++) if (ct[i].locked && !ct[i].bad) { t = &f.tries[i]; break; }
            char said[4200];
            fprintf(stderr, "brodalf: %s does not open with that %s\n", copy_said(t, said, sizeof(said)), secret_word);
            memset(secret, 0, sizeof(secret));
            have_secret = 0;
            if (ask_again && ++wrong < 3) continue;
            if (pk.best < 0) {
                /* Every different passphrase there was tried (critique
                 * 0.26.0, 22); a plain copy is no reason to say that this
                 * one opens an older copy (59). */
                char m[9000], more[300] = "", plain[8600] = "";
                if (pk.encrypted > 1)
                    snprintf(more, sizeof(more), ": it was tried on all %d encrypted copies there, which have %d different %s%s",
                             pk.encrypted, pk.secrets, secret_word, pk.secrets == 1 ? "" : "s");
                if (pk.plain >= 0) {
                    char day[64];
                    snprintf(plain, sizeof(plain), ". Revision %lld (%s) is not encrypted and needs no passphrase, but it may lack "
                                                   "what was done after it was saved. To recover it anyway, give that copy:  "
                                                   "brodalf-cli recover %s %s",
                             (long long)f.tries[pk.plain].revision,
                             copy_when(ct[pk.plain].path, ct[pk.plain].file_ms, day, sizeof(day)), sh_word(ct[pk.plain].path),
                             sh_word(dest));
                }
                int key_too = !g_recovery && bd_catalog_file_has_recovery_key(t->path);
                snprintf(m, sizeof(m), "the %s does not open the database copies%s. Nothing was made. A copy keeps the %s the "
                                       "database had when it was made, so an earlier one may open them%s%s",
                         secret_word, more, secret_word,
                         key_too ? "; --recovery-key unlocks with the recovery key instead" : "", plain);
                fail_kind("wrong_passphrase");
                RECOVER_ENDS();
                return refuse(NULL, m);
            }
            no_more_asking = 1; /* the newest is not encrypted: it opens without */
            continue;
        }
        if (pk.best < 0) {
            int one = f.ntries == 1;
            RECOVER_ENDS();
            return refuse(NULL, one ? "the database copy does not open: it may be damaged. Nothing was made"
                                    : "none of the database copies opens: they may all be damaged. Nothing was made");
        }
        /* An encrypted copy of a later file date, and no passphrase yet:
         * it tells whether that one was saved last (U99). */
        if (pk.unread >= 0 && !have_secret && !no_more_asking && secret_at_hand()) {
            if (isatty(fileno(stdin)) && ask_again)
                fprintf(stderr, "%s is encrypted, and its file is dated later than the newest copy that is not: the %s tells\n"
                                "whether it was saved last\n", ct[pk.unread].path, secret_word);
            if ((g_recovery ? get_recovery_key(secret, sizeof(secret)) : get_passphrase(secret, sizeof(secret))) == 0) have_secret = 1;
            else no_more_asking = 1;
            continue;
        }
        const copy_try *t = &f.tries[pk.best];
        /* A newer copy waits for a newer passphrase (or recovery key): an
         * older one that opens with this one would lack what was done since,
         * the database must have the newest (answer 45). Nothing is made;
         * that copy can still be given by name (critique 0.25.0, 18). Which
         * is newer is told by the line and the save time (0.26.0, 21). */
        if (!is_file && pk.newer_locked >= 0) {
            const bd_copy_try *w = &ct[pk.newer_locked];
            char m[14000], wday[64], uday[32];
            if (w->saved_ms > 0) {
                strcpy(wday, "saved ");
                format_day(w->saved_ms, wday + 6, sizeof(wday) - 6);
            } else {
                copy_when(w->path, w->file_ms, wday, sizeof(wday));
            }
            format_day(ct[pk.best].saved_ms > 0 ? ct[pk.best].saved_ms : t->saved_ms, uday, sizeof(uday));
            int w_key = bd_catalog_file_has_recovery_key(w->path), none = g_recovery && !w_key;
            char need[300], run[300];
            if (none)
                snprintf(need, sizeof(need), "it has no recovery key: only the passphrase opens it");
            else
                snprintf(need, sizeof(need), "it needs a newer %s than the one given: it was saved after the %s was changed",
                         secret_word, secret_word);
            snprintf(run, sizeof(run), none ? "with the passphrase (without --recovery-key)" : "with the newer %s%s", secret_word,
                     g_recovery || !w_key ? "" : " (or with --recovery-key)");
            snprintf(m, sizeof(m),
                     "revision %lld (%s) is the newest copy of the database there, and %s. Revision %lld (saved %s, %s) opens "
                     "with this one, but it lacks what was done after it was saved. Nothing was made. To recover revision %lld, "
                     "run recover again %s. To recover the older revision %lld anyway, give that copy:  brodalf-cli recover %s %s",
                     (long long)w->revision, wday, need, (long long)t->revision, uday, t->path, (long long)w->revision, run,
                     (long long)t->revision, sh_word(t->path), sh_word(dest));
            RECOVER_ENDS();
            fail_kind("newer_passphrase");
            return refuse(NULL, m);
        }
        if (now_bad && !pk.switched && !is_file && !g_json)
            fprintf(msg_out(), "trying an older copy: revision %lld (%s)\n", (long long)t->revision, t->path);
        /* The newest copy that did not open and was later than this one: of a
         * higher number, or where the numbers do not tell (another line has
         * the highest), of a later file date. */
        lost = bd_copies_later_bad(ct, f.ntries, &pk, ct[pk.best].revision, best_ms, NULL);
        s = bd_catalog_recover_from(t->path, dest, have_secret ? secret : NULL, g_recovery, lost >= 0 ? f.tries[lost].path : NULL);
        if (s == BD_ERR_IO && bd_recover_write_failed()) {
            /* The destination would not take it: an older copy fares no
             * better, and the copies are fine (critique 0.23.0, U210). */
            RECOVER_ENDS();
            int we = bd_recover_write_failed();
            if (recover_dest_refused(we)) return refuse(NULL, bd_open_error());
            return die(NULL, bd_open_error());
        }
        if (s == BD_ERR_EXISTS) {
            /* A file turned up there meanwhile: not this command's, left alone. */
            RECOVER_ENDS();
            return refuse(NULL, bd_open_error());
        }
        /* Made: what is at dest now is this command's (and only then is it
         * removed when it does not open). */
        int made = s == BD_OK;
        if (made)
            s = !bd_catalog_file_needs_passphrase(dest) ? bd_catalog_open(dest, &cat)
                : g_recovery                            ? bd_catalog_open_with_recovery(dest, secret, &cat)
                                                        : bd_catalog_open_with(dest, secret, &cat);
        char said[4200], why[4600];
        /* It opened, but may be damaged inside: SQLite's own check first. */
        if (s == BD_OK && bd_catalog_check_sound(cat) != BD_OK) {
            fprintf(stderr, "brodalf: %s is damaged: %s\n", copy_said(t, said, sizeof(said)),
                    open_error_of(t, dest, bd_catalog_error(cat), why, sizeof(why)));
            close_cat(cat);
        } else if (s == BD_OK) {
            break;
        } else {
            /* The database made would not open as the disk there would not
             * take its lock file (or the like): the destination's failure, and
             * an older copy fares no better (critique 0.23.0, U210). */
            if (bd_recover_write_failed()) {
                if (made) remove_made(dest);
                RECOVER_ENDS();
                int we = bd_recover_write_failed();
                if (recover_dest_refused(we)) return refuse(NULL, bd_open_error());
                return die(NULL, bd_open_error());
            }
            /* Said of the copy, not of the file being made from it, which is
             * not there any more. */
            fprintf(stderr, "brodalf: %s does not open: %s\n", copy_said(t, said, sizeof(said)),
                    open_error_of(t, dest, bd_open_error(), why, sizeof(why)));
        }
        cat = NULL;
        if (made) remove_made(dest);
        ct[pk.best].bad = f.tries[pk.best].bad = 1;
    }
#undef RECOVER_ENDS
    /* The key of an encrypted copy, also when the one opened is plain: the
     * others on the drives are held against it below. */
    if (have_secret && !bd_catalog_is_unlocked(cat) && bd_catalog_has_passphrase(cat)) {
        if (g_recovery) bd_catalog_unlock_recovery(cat, secret);
        else bd_catalog_unlock(cat, secret);
    }
    memset(secret, 0, sizeof(secret));
    const copy_try *used = &f.tries[pk.best];
    if (g_recovery && bd_catalog_has_passphrase(cat)) said_recovery_key();
    char from_path[4096];
    snprintf(from_path, sizeof(from_path), "%s", used->path);
    int64_t from_rev = used->revision, from_saved_ms = used->saved_ms;
    if (is_file) {
        /* What the copy says of itself: its name may have been changed. */
        if (bd_catalog_revision(cat) > 0) from_rev = f.tries[0].revision = bd_catalog_revision(cat);
        if (bd_catalog_saved_ms(cat) > 0) from_saved_ms = f.tries[0].saved_ms = bd_catalog_saved_ms(cat);
    } else if (bd_catalog_saved_ms(cat) > 0) {
        /* When it was saved, as it says, not its file's date (critique
         * 0.25.0, 47). */
        from_saved_ms = bd_catalog_saved_ms(cat);
    }
    int fell_back = lost >= 0;
    bd_unlisted more; /* found on the drive beside what the copy lists */
    bd_recover_unlisted(&more);
    char this_when[32];
    format_day(from_saved_ms, this_when, sizeof(this_when));
    bd_applog("recovered the database from %s to %s", from_path, dest);
    if (fell_back) {
        char newer_when[64];
        copy_when(f.tries[lost].path, f.tries[lost].saved_ms, newer_when, sizeof(newer_when));
        if (!g_json)
            fprintf(msg_out(), "%s, revision %lld (%s), did not open, so this is revision %lld (saved %s):\n"
                               "what changed after it was saved is not in it (drives set up, backups, checks of copies, a\n"
                               "passphrase or recovery key made or changed)\n",
                    pk.switched ? "a later copy" : "the newest copy", (long long)f.tries[lost].revision, newer_when,
                    (long long)from_rev, this_when);
    }
    /* Where the new database was put, said as new says it (critique
     * 0.25.0, 40): on a backup drive or in an extra place it goes with
     * them; in a backup root its own files are left out of the backup. */
    {
        char *in_what = NULL;
        int where = bd_key_sheet_risk(cat, dest, &in_what);
        if (where == 1)
            fprintf(stderr, "note: %s is inside the backup root %s. BRODALF leaves its own database files there out of the\n"
                            "backup (every backup puts a copy of the database on the drive instead)\n", dest, in_what);
        else if (where == 2 || where == 3)
            fprintf(stderr, "brodalf: warning: %s is on the %s \"%s\". A database kept there is lost with it, and it\n"
                            "cannot be opened while it is not there. Keep it on this computer instead: every backup puts a\n"
                            "copy of the database on the drive anyway\n", dest, where == 2 ? "backup drive" : "extra place",
                    in_what);
        free(in_what);
    }
    /* Copies that did not open are left out of later hints that a drive
     * holds a newer copy (full pass 0.23.0, U31). */
    for (int i = 0; i < f.ntries; i++)
        if (f.tries[i].bad) bd_catalog_copy_damaged(cat, f.tries[i].revision, f.tries[i].saved_ms);
    /* The newest copies of another line of the database on the drives
     * given, named: not used, as they were saved before this one (U99),
     * those in the same folder too (critique 0.26.0, 4). */
    if (!is_file) {
        int64_t mine_ms = bd_catalog_saved_ms(cat);
        if (g_json) J_ARR("other_lines");
        for (int i = 0; i < f.ntries; i++) {
            const copy_try *t = &f.tries[i];
            if (!ct[i].other_line) continue;
            int64_t r = ct[i].own_revision ? ct[i].own_revision : t->revision, ms = ct[i].saved_ms ? ct[i].saved_ms : t->saved_ms;
            if (g_json) {
                J_OBJ(NULL);
                j_str("path", t->path);
                j_int("revision", r);
                j_int("saved_ms", ms);
                j_bool("saved_later", mine_ms > 0 && ms > mine_ms);
                J_END();
            } else {
                say_other_line(t->drive ? t->drive : t->path, t->path, r, ms, mine_ms);
            }
        }
        if (g_json) J_END_ARR();
        if (pk.unread >= 0) {
            const copy_try *t = &f.tries[pk.unread];
            if (g_json) j_str("not_read", t->path);
            else
                fprintf(msg_out(), "note: %s is encrypted and was not read, and its file is dated later than this copy was saved: it\n"
                                   "may be the newer one. Give the passphrase it had then (BRODALF_PASSPHRASE) to have it looked at\n",
                        t->path);
        }
        /* Known from now on as this database's own, so that no command
         * takes the copy just recovered for another's (critique 0.26.0,
         * 34). */
        for (int i = 0; i < f.ntries; i++)
            if (ct[i].line == 1 && !ct[i].bad) bd_catalog_copy_is_own(cat, ct[i].path, ct[i].revision);
    } else {
        bd_catalog_copy_is_own(cat, from_path, from_rev);
    }
    free(ct);
    /* A catalog from a drive may hold anything: say which of its paths a
     * restore will not write. */
    int64_t unsafe = 0;
    if (bd_check_stored_paths(cat, log_line, NULL, &unsafe) != BD_OK) {
        if (g_json) J_END();
        return die(cat, "cannot look through the recovered database");
    }
    if (unsafe && !g_json)
        fprintf(msg_out(), "%s in the recovered database could lead outside %s folder; %s never"
                           " restored or backed up\n", count_of(unsafe, "path", "paths"), unsafe == 1 ? "its" : "their",
                unsafe == 1 ? "that file is" : "those files are");
    /* A scan finds which roots are where they were; a missing one is left
     * as it was, nothing in it marked deleted. */
    bd_scan_stats st;
    memset(&st, 0, sizeof(st));
    /* Ctrl+C stops the scan, not the recovery: the database made is kept
     * and named (critique 0.23.0, U221). */
    set_cat(cat);
    signal(SIGINT, on_interrupt);
#ifndef _WIN32
    signal(SIGTERM, on_interrupt);
    signal(SIGHUP, on_interrupt);
#else
    g_catalog_open = 1;
#endif
    /* The drives plugged in, first: what is whole on them and was not in that
     * copy's list, a scan has to know, or it takes older files here for the
     * last ones. */
    int64_t plugged[64];
    connect_plugged_as(cat, plugged, 64, 1);
    bd_unlisted_look_all(cat, log_line, NULL);
    if (g_stop_asked || bd_scan(cat, &st, log_line, NULL) == BD_ERR_CANCELLED) {
        free(f.tries);
        if (g_json) {
            j_str("catalog", dest);
            j_str("from", from_path);
            j_int("revision", from_rev);
            J_END();
        }
        clear_progress();
        fprintf(msg_out(), "recovered the database to %s from %s; its scan was stopped, so a scan finishes it:\n"
                           "  brodalf-cli scan \"%s\"\n",
                dest, from_path, dest);
        return stopped(cat, "the scan of the recovered database");
    }
    /* A newer copy on a drive not given, or drives not looked at. */
    const char *given[64];
    int ngiven = 0;
    if (!is_file) {
        given[ngiven++] = from;
        for (int i = 0; i < npos - 1 && ngiven < 64; i++) given[ngiven++] = pos[i];
    }
    free(f.tries);
    if (g_json) {
        j_str("catalog", dest);
        j_str("from", from_path);
        j_int("revision", from_rev);
        j_bool("older_copy", fell_back);
        j_int("files_found_not_listed", more.taken);
        j_int("files_found_newer", more.newer);
        lacks_json(cat);
        j_int("roots_missing", st.roots_missing);
        j_int("roots_found", st.roots_found);
        j_int("files_new", st.files_new);
        j_int("files_changed", st.files_changed);
        j_int("files_deleted", st.files_deleted);
        j_int("files_older_here", st.files_older_here);
        j_int("files_missing_here", st.files_missing_here);
        {
            int64_t mh = 0, mc = 0, md = 0;
            int mass = 0;
            bd_mass_change(cat, &mh, &mc, &md, &mass);
            j_bool("mass_change", mass);
        }
        j_int("unsafe_paths", unsafe);
        recover_notes(cat, from_rev, from_saved_ms, given, ngiven, dest, fell_back, from_path);
        J_END();
    } else {
        printf("recovered the database to %s from %s\n", dest, from_path);
        if (more.taken)
            printf(more.taken == 1 ? "%s on the drive was not in that copy's list, as after a backup that was cut off: it counts as backed up\n"
                                   : "%s on the drive were not in that copy's list, as after a backup that was cut off: they count as backed up\n",
                   count_of(more.taken, "whole file", "whole files"));
        if (more.newer)
            printf(more.newer == 1 ? "%s of them was edited after the scan before that backup: the drive has it newer than that copy knew\n"
                                   : "%s of them were edited after the scan before that backup: the drive has them newer than that copy knew\n",
                   count_of(more.newer, "file", "files"));
        say_not_read(cat, more.media_id, more.unread);
        if (!fell_back) say_unlisted(cat);
        /* What the scan found since that copy was saved, and many files
         * changed at once, as scan says them (U131). */
        printf("scanned %lld file%s: since that copy was saved %lld new, %lld changed, %lld moved or renamed, %lld deleted\n",
               (long long)st.files_seen, PL(st.files_seen), (long long)st.files_new, (long long)st.files_changed,
               (long long)st.files_moved, (long long)st.files_deleted);
        if (fell_back && !say_lacks(cat, st.roots_missing > 0))
            printf("the backup roots it lists are all here: the next backup records again what was backed up from them after\n"
                   "%s (a backup root added after that is not in it: add it again)\n", this_when);
        say_behind(cat, 0, 20, stdout);
        mass_warning(cat);
        recover_notes(cat, from_rev, from_saved_ms, given, ngiven, dest, fell_back, from_path);
    }
    missing_roots missing = {cat, 0, 0};
    bd_list_source_rows(cat, missing_root_cb, &missing);
    if (missing.n)
        fprintf(msg_out(), "point those at where they are now with root-move%s\n", missing.held ? ", or restore them from the drives" : "");
    bd_behind waits;
    if (!g_json && (bd_behind_get(cat, 0, &waits) != BD_OK || !waits.change_ms)) say_mass_past(cat, 0, NULL);
    if (bd_catalog_save(cat) != BD_OK) {
        if (!bd_catalog_failed_on_disk(cat)) return die_save(cat);
        /* The disk there took the copy but not what its scan found: the
         * recovered database is there, and a scan once there is room
         * finishes it (U210). No error report: the disk's. */
        char m[2400];
        snprintf(m, sizeof(m), "the recovered database is at %s, but what its scan found could not be written: %s. Once it can be "
                               "written, a scan finishes it:  brodalf-cli scan \"%s\"",
                 dest, bd_catalog_error(cat), dest);
        close_cat(cat);
        return refuse(NULL, m);
    }
    close_cat(cat);
    return 0;
}

/* ---- Starred files, extra places, encrypted folders, pending ---------------- */

/* "2GB", "500 MB", "1.5T", "123" (bytes), in the units sizes are shown in
 * (binary: 1 GB is 1024 MB, as Explorer counts them; critique 0.21.0, 34),
 * as reserve_mb counts them too: its unit is 1,048,576 bytes. -1 if not a
 * size. */
static int64_t parse_size(const char *s)
{
    char *end;
    double v = strtod(s, &end);
    if (end == s || v < 0) return -1;
    while (*end == ' ') end++;
    double k = 1024.0, mul = 1;
    switch (*end) {
    case 'k': case 'K': mul = k; end++; break;
    case 'm': case 'M': mul = k * k; end++; break;
    case 'g': case 'G': mul = k * k * k; end++; break;
    case 't': case 'T': mul = k * k * k * k; end++; break;
    default: break;
    }
    if (*end == 'b' || *end == 'B') end++;
    if (*end) return -1;
    return (int64_t)(v * mul);
}

/* The drives holding plain copies of files set to be encrypted, for
 * encrypted-folders (critique 0.25.0, 29). */
typedef struct { char text[1200]; int n; } plain_media_text;

static int plain_media_text_cb(void *ctx, const bd_plain_on *on)
{
    plain_media_text *p = ctx;
    size_t len = strlen(p->text);
    if (p->n == 8) {
        snprintf(p->text + len, sizeof(p->text) - len, ", ...");
        return 1;
    }
    snprintf(p->text + len, sizeof(p->text) - len, "%s%lld on %s\"%s\"%s%s%s", p->n++ ? ", " : "",
             (long long)on->copies, on->extra_place ? "the extra place " : "", on->label ? on->label : "",
             on->lost_why ? " (marked " : "", on->lost_why ? on->lost_why : "", on->lost_why ? ", as last known)" : "");
    return 0;
}

static int plain_media_json_cb(void *ctx, const bd_plain_on *on)
{
    (void)ctx;
    J_OBJ(NULL);
    j_str("drive", on->label ? on->label : "");
    j_bool("extra_place", on->extra_place);
    j_int("copies", on->copies);
    j_int("older", on->older);
    j_str("lost", on->lost_why ? on->lost_why : "");
    J_END();
    return 0;
}

static int count_mark_cb(void *ctx, const bd_mark_info *m)
{
    (void)m;
    ++*(int *)ctx;
    return 0;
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
    printf("  %s/%s%s  %lld file%s (%s)%s\n", m->source_name, shown_name(m->rel_path), m->is_dir && m->rel_path[0] ? "/" : "",
           (long long)m->files, m->files == 1 ? "" : "s", size, m->found ? "" : "  [no longer in the database: moved or deleted]");
    return 0;
}

typedef struct { bd_catalog *cat; int shown, lost; } places_ctx;

/* A star that matches nothing now, under each extra place (U164). */
static int print_star_lost(void *ctx, const bd_mark_info *m)
{
    (void)ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", m->source_name);
        j_str("path", m->rel_path);
        J_END();
        return 0;
    }
    printf("  not here: %s/%s is starred, but nothing is there now, so nothing of it comes here; if it was\n"
           "            renamed or moved, star it where it is now (brodalf-cli star %s %s <its path now>),\n"
           "            or else unstar it\n",
           m->source_name, shown_name(m->rel_path), sh_word(g_cat_path ? g_cat_path : "<database>"), sh_word(m->source_name));
    return 0;
}

static int print_place(void *ctx, const bd_media_info *m)
{
    places_ctx *pc = ctx;
    if (!m->secondary) return 0;
    if (m->lost_ms) {
        /* Named, so its going is not taken for having none (critique
         * 0.26.0, 54). */
        pc->lost++;
        if (!g_json)
            printf(CATF("%s  [marked %s: nothing is copied there; if it is back: brodalf-cli drive-found <database> %s]\n\n"),
                   m->label, m->lost_why && m->lost_why[0] ? m->lost_why : "lost", sh_word(m->label));
        return 0;
    }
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
        j_int("own_bytes", st.own_bytes);
        own_json(pc->cat, m->media_id);
        j_int("starred_files", st.starred_files);
        j_int("have_files", st.have_files);
        j_int("waiting_files", st.waiting_files);
        j_int("waiting_bytes", st.waiting_bytes);
        j_int("waiting_need_passphrase", st.locked_files);
        j_int("over_limit_files", st.over_limit_files);
        j_int("over_limit_bytes", st.over_limit_bytes);
        j_int("no_room_files", st.no_room_files);
        j_int("no_room_bytes", st.no_room_bytes);
        j_int("free_bytes", st.free_bytes);
        j_int("kept_free_bytes", st.keep_free_bytes);
        J_ARR("stars_lost");
        bd_list_stars_lost(pc->cat, print_star_lost, NULL, NULL);
        J_END_ARR();
        J_END();
        return 0;
    }
    char a[32], b[32];
    char over[64] = "";
    if (st.over_limit_files) snprintf(over, sizeof(over), "  [%lld over the limit]", (long long)st.over_limit_files);
    printf("%s%s%s%s\n", m->label, m->connected ? "  [connected]" : "", m->encrypted ? "  [encrypted]" : "", over);
    printf("  folder:   %s\n", m->last_root && m->last_root[0] ? m->last_root : "?");
    human_bytes(st.used_bytes, a, sizeof(a));
    if (st.limit_bytes > 0) {
        human_bytes(st.limit_bytes, b, sizeof(b));
        printf("  uses:     %s of the %s you allowed%s\n", a, b, st.used_bytes > st.limit_bytes ? " (over it)" : "");
    } else {
        printf("  uses:     %s (no limit)\n", a);
    }
    if (st.own_bytes) {
        human_bytes(st.own_bytes, a, sizeof(a));
        /* The limit is named only where there is one (critique 0.25.0, 31). */
        printf("  of that:  %s is BRODALF's own: copies of the database (each names every file in every backup root),\n"
               "            its lists and the program%s\n", a, st.limit_bytes > 0 ? "; they count against the limit too" : "");
    }
    printf("  starred:  %lld of %s there as %s now\n", (long long)st.have_files,
           count_of(st.starred_files, "starred file is", "starred files are"), st.starred_files == 1 ? "it is" : "they are");
    bd_list_stars_lost(pc->cat, print_star_lost, NULL, NULL);
    if (st.waiting_files) {
        human_bytes(st.waiting_bytes, a, sizeof(a));
        printf("  waiting:  %s (%s) %s there at its next backup", count_of(st.waiting_files, "file", "files"), a,
               st.waiting_files == 1 ? "goes" : "go");
        if (st.locked_files == st.waiting_files) printf(", once the passphrase is given");
        else if (st.locked_files) printf("; %lld of them once the passphrase is given", (long long)st.locked_files);
        putchar('\n');
    }
    if (st.no_room_files) {
        /* Not promised: its disk has no room for them (critique 0.23.0, U21). */
        char fr[32], kp[32];
        human_bytes(st.no_room_bytes, a, sizeof(a));
        human_bytes(st.free_bytes, fr, sizeof(fr));
        human_bytes(st.keep_free_bytes, kp, sizeof(kp));
        printf("  no room:  %lld starred file%s (%s) do%s not fit: its disk has %s free, and BRODALF needs %s of it\n"
               "            for its own files there; make room there, or they wait\n",
               (long long)st.no_room_files, st.no_room_files == 1 ? "" : "s", a, st.no_room_files == 1 ? "es" : "", fr, kp);
    }
    if (st.over_limit_files) {
        human_bytes(st.over_limit_bytes, a, sizeof(a));
        printf("  over the limit: %lld starred file%s (%s) would go past it, so %s not copied there; raise it with place-limit\n",
               (long long)st.over_limit_files, st.over_limit_files == 1 ? "" : "s", a,
               st.over_limit_files == 1 ? "it is" : "they are");
    }
    print_own(pc->cat, m, 10);
    putchar('\n');
    return 0;
}

/* The files of a `pending` list a backup to the drive will not copy, by
 * node id, and whether past an extra place's limit (critique 0.23.0, U61). */
typedef struct { int64_t id; int over; } wont_one;
typedef struct { wont_one *v; size_t n, cap; } wont_list;

static int wont_add(void *ctx, int64_t node_id, int over)
{
    wont_list *w = ctx;
    if (w->n == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 64;
        wont_one *grown = realloc(w->v, cap * sizeof(*grown));
        if (!grown) return 1;
        w->v = grown;
        w->cap = cap;
    }
    w->v[w->n].id = node_id;
    w->v[w->n].over = over;
    w->n++;
    return 0;
}

static int wont_cmp(const void *a, const void *b)
{
    const wont_one *x = a, *y = b;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return y->over - x->over; /* past the limit before no room, for the same file */
}

/* 0 copied; 1 will not fit; 2 past the limit. */
static int wont_why(const wont_list *w, int64_t node_id)
{
    if (!w || !w->n) return 0;
    size_t lo = 0, hi = w->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (w->v[mid].id < node_id) lo = mid + 1;
        else hi = mid;
    }
    return lo < w->n && w->v[lo].id == node_id ? (w->v[lo].over ? 2 : 1) : 0;
}

static int print_pending(void *ctx, const bd_pending_info *p)
{
    int why = wont_why(ctx, p->node_id);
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
        j_bool("wont_fit", why == 1);
        j_bool("over_limit", why == 2);
        J_END();
        return 0;
    }
    printf("  %s/%s  %s, %d cop%s in %d place%s%s%s%s%s\n", p->source_name, shown_name(p->rel_path), size, p->copies,
           p->copies == 1 ? "y" : "ies", p->places, p->places == 1 ? "" : "s", p->starred ? ", starred" : "",
           p->encrypt ? ", encrypted" : "",
           why == 2 ? ", over the limit: not copied" : why == 1 ? ", will not fit: not copied" : "",
           list_twin(p->source_name, p->rel_path));
    return 0;
}

/* The pending files, kept until all are there: the names that look the same
 * are marked (list_twin). */
typedef struct { bd_pending_info *v; size_t n, cap; } pending_rows;

static char *dup_text(const char *s)
{
    size_t n = s ? strlen(s) + 1 : 1;
    char *p = malloc(n);
    if (p) memcpy(p, s ? s : "", n);
    return p;
}

static int keep_pending(void *ctx, const bd_pending_info *p)
{
    pending_rows *r = ctx;
    if (r->n == r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 64;
        bd_pending_info *v = realloc(r->v, cap * sizeof(*v));
        if (!v) return 1;
        r->v = v;
        r->cap = cap;
    }
    bd_pending_info *k = &r->v[r->n];
    *k = *p;
    k->source_name = dup_text(p->source_name);
    k->rel_path = dup_text(p->rel_path);
    if (!k->source_name || !k->rel_path) {
        free((char *)k->source_name);
        free((char *)k->rel_path);
        return 1;
    }
    r->n++;
    pending_key_cb(NULL, p);
    return 0;
}

static void print_pending_rows(pending_rows *r, void *wont)
{
    for (size_t i = 0; i < r->n; i++) {
        print_pending(wont, &r->v[i]);
        free((char *)r->v[i].source_name);
        free((char *)r->v[i].rel_path);
    }
    free(r->v);
}

/* The oldest of the roots' last scans, which the backup copies from. */
static int64_t g_last_scan_ms;
/* 1: backup --scan scanned just now. */
static int g_scanned_now;
/* When that was is said with a drive's result already. */
static int g_scan_when_said;

/* The last line of a backup: as of when what it says of the files is. */
static void say_backup_when(void)
{
    if (g_json || g_scan_when_said || !bd_is_old(g_last_scan_ms, SCAN_NOW_MS)) return;
    char when[32];
    format_day(g_last_scan_ms, when, sizeof(when));
    printf(g_scanned_now ? "this is as of the scan of %s: what changed since then goes into the next backup\n"
                         : "this is as of the scan of %s: files changed since are not in it (backup --scan scans first)\n", when);
}

static int media_is_place(bd_catalog *cat, int64_t id);

/* What the scans could not read was said already in this command. */
static int g_unread_said;

/* The JSON fields or the lines for one drive's backup. */
/* A drive backed up to is in doubt (bd_media_suspect): its copies do not count
 * until a check, so the backup ends with 2. */
static int g_backup_doubt;

/* Drives the run still backs up to after the one whose result is printed. */
static int g_drives_to_come;

static void print_backup_result(bd_catalog *cat, const char *label, int64_t media_id, const bd_backup_stats *bs)
{
    /* Which of the disks with its ID it is, is not told yet. */
    int doubt = media_id && bd_media_suspect(cat, media_id, NULL, NULL);
    if (doubt) g_backup_doubt = 1;
    if (g_json) {
        J_OBJ(NULL);
        if (label) j_str("drive", label);
        j_int("files_copied", bs->files_copied);
        j_int("bytes_copied", bs->bytes_copied);
        j_int("files_already_there", bs->files_already_there);
        j_int("files_failed", bs->files_failed);
        j_int("files_changed_while_copied", bs->files_changed_copying);
        j_int("files_damaged_on_pc", bs->files_damaged);
        j_int("files_no_room", bs->files_no_room);
        j_int("bytes_no_room", bs->bytes_no_room);
        j_int("files_over_limit", bs->files_over_limit);
        j_int("bytes_over_limit", bs->bytes_over_limit);
        j_int("copies_alongside", bs->copies_alongside);
        j_int("copies_repaired", bs->copies_repaired);
        j_int("files_rehashed", bs->files_rehashed);
        j_bool("mass_change", bs->mass_change);
        j_int("files_held_back", bs->files_held_back);
        j_int("files_online_only", bs->files_online_only);
        j_int("files_too_big", bs->files_too_big);
        j_int("bytes_too_big", bs->bytes_too_big);
        if (bs->too_big_why) j_str("too_big_why", bs->too_big_why);
        j_int("files_bigger_than_drives", bs->files_bigger_than_drives);
        j_int("bytes_bigger_than_drives", bs->bytes_bigger_than_drives);
        j_int("files_need_passphrase", bs->files_need_passphrase);
        j_int("roots_left_out", bs->roots_left_out);
        j_int("files_unread", bs->files_unread);
        j_int("folders_could_not_read", bs->folders_unread);
        j_int("roots_not_scanned", bs->roots_not_scanned);
        j_int("catalog_revision", bs->catalog_revision);
        j_bool("catalog_copy_failed", bs->catalog_copy_failed);
        j_str("catalog_copy_why", bs->catalog_copy_errno == ENOSPC  ? "full"
                                  : bs->catalog_copy_errno == EROFS ? "read_only"
                                  : bs->catalog_copy_errno          ? "no_permission"
                                                                    : "");
        j_bool("database_not_saved", bs->database_not_saved);
        j_bool("drive_read_only", bs->drive_read_only != 0);
        j_bool("newest_list_failed", bs->newest_list_failed);
        j_bool("catalog_damaged", bs->catalog_damaged);
        j_int("long_paths", bs->long_paths);
        j_int("folders_made", bs->folders_made);
        j_int("files_encrypted_by_windows_copied_plain", bs->files_efs_plain);
        if (doubt) j_bool("drive_in_doubt", 1);
        report_in_use(cat, bs->files_in_use);
        J_END();
        return;
    }
    char size[32];
    const char *pre = label ? label : "backup";
    human_bytes(bs->bytes_copied, size, sizeof(size));
    if (!bs->files_copied && !bs->files_failed && !bs->files_no_room && !bs->files_need_passphrase && bs->files_over_limit)
        printf("%s: nothing copied: every file it is missing is over its limit (below)\n", pre);
    else if (!bs->files_copied && !bs->files_failed && !bs->files_no_room && !bs->files_need_passphrase && g_last_scan_ms > 0 &&
             !bs->files_already_there) {
        char when[32];
        format_day(g_last_scan_ms, when, sizeof(when));
        /* An extra place holds starred files only (critique 0.26.0, 54). */
        int place = media_id && media_is_place(cat, media_id);
        int64_t starred = 0;
        if (place) bd_starred_totals(cat, &starred, NULL);
        const char *every = place ? "every starred file" : "every file";
        if (place && !starred)
            printf(CATF("%s: nothing is starred, so no file goes there: brodalf-cli star <database> <root> <path>\n"), pre);
        else if (doubt)
            printf("%s: nothing new to back up: each file was found there by name and size, but nothing on it counts yet (below)\n", pre);
        else if (g_scanned_now && (bs->files_unread || bs->folders_unread))
            printf("%s: nothing new to back up that the scan could read\n", pre);
        else if (bs->files_behind)
            printf("%s: nothing new to back up\n", pre);
        /* Not "every file" when roots were left out (critique 0.25.0, 62). */
        else if (g_scanned_now && bs->roots_left_out)
            printf("%s: nothing new to back up, but %s left out (above) %s not backed up: a copy of %s of\n"
                   "the others is on record there (brodalf-cli check reads the copies)\n",
                   pre, count_of(bs->roots_left_out, "backup root", "backup roots"), bs->roots_left_out == 1 ? "is" : "are", every);
        else if (g_scanned_now) printf("%s: nothing new to back up: a copy of %s is on record there (brodalf-cli check reads the copies)\n", pre, every);
        else {
            printf(CATF("%s: nothing new since the scan of %s; to include later changes, run\n"
                        "  brodalf-cli scan <database>\n"
                        "first, or back up with --scan\n"), pre, when);
            g_scan_when_said = 1;
        }
    } else if (!bs->files_copied && !bs->files_failed && !bs->files_no_room && !bs->files_need_passphrase &&
               !bs->files_already_there)
        printf("%s: nothing to back up\n", pre);
    else
        printf("%s: %lld copied (%s), %lld already there, %lld failed\n", pre, (long long)bs->files_copied, size,
               (long long)bs->files_already_there, (long long)bs->files_failed);
    /* Not read as they are now, so not backed up so (critique 0.23.0, U25;
     * 0.26.0, 1). */
    if (!g_unread_said) {
        if (bs->files_unread || bs->folders_unread) say_unread(cat, 0, 3, stdout);
        say_behind(cat, 0, 5, stdout);
        say_not_scanned(cat, bs->roots_not_scanned, stdout);
        g_unread_said = 1; /* once, not for each drive */
    }
    if (doubt) {
        char *at = bd_media_place(cat, media_id);
        printf(CATF("%s: the copies on this drive do not count, as its ID was found on two disks or it is an older copy of itself: they\n"
                    "do once a check read every one of them:  brodalf-cli check <database> %s\n"), pre, sh_word(at ? at : label_of(cat, media_id)));
        free(at);
    }
    if (bs->copies_alongside)
        printf("%lld went alongside an older copy (under .versions), so nothing was overwritten\n",
               (long long)bs->copies_alongside);
    if (bs->copies_repaired)
        printf("%lld damaged cop%s repaired: the good cop%s back at %s place, the damaged file%s moved aside under .versions\n",
               (long long)bs->copies_repaired, bs->copies_repaired == 1 ? "y" : "ies", bs->copies_repaired == 1 ? "y is" : "ies are",
               bs->copies_repaired == 1 ? "its" : "their", bs->copies_repaired == 1 ? "" : "s");
    if (bs->files_held_back)
        printf("%s while this backup ran, together with many others, so %s not copied: see the warning below\n",
               count_of(bs->files_held_back, "file changed", "files changed"), bs->files_held_back == 1 ? "it was" : "they were");
    if (bs->files_rehashed)
        printf("%s changed since the scan, so %s read again and backed up as %s now\n",
               count_of(bs->files_rehashed, "file had", "files had"), bs->files_rehashed == 1 ? "it was" : "they were",
               bs->files_rehashed == 1 ? "it is" : "they are");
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
    if (bs->files_changed_copying)
        /* Said with the count, not in the log alone (critique 0.23.0, U70). */
        printf("of those that failed, %s while %s copied, so %s copy was not kept: scan again, then back up, to copy %s as "
               "%s now\n",
               count_of(bs->files_changed_copying, "file changed", "files changed"),
               bs->files_changed_copying == 1 ? "it was" : "they were", bs->files_changed_copying == 1 ? "its" : "their",
               bs->files_changed_copying == 1 ? "it" : "them", bs->files_changed_copying == 1 ? "it is" : "they are");
    if (bs->files_damaged) {
        /* Not "in use by another program" (critique 0.26.0, 14). */
        damaged_ctx dc;
        memset(&dc, 0, sizeof(dc));
        printf("of those that failed, %s not copied because the contents are not what the last scan read, though\n"
               "the size and dates are: damage on this PC's disk, or a program that keeps a file's dates when it changes it\n",
               count_of(bs->files_damaged, "file was", "files were"));
        bd_list_damaged(cat, print_damaged, &dc);
        if (dc.shown)
            printf("if a change is yours, scan again with --accept ROOT/PATH to back up that version;\n"
                   "if not, restore the good copy from a drive. Nothing is overwritten, so move the damaged\n"
                   "file%s aside first, then put the good cop%s back in %s place with:\n",
                   dc.shown == 1 ? "" : "s", dc.shown == 1 ? "y" : "ies", dc.shown == 1 ? "its" : "their");
        if (dc.shown) bd_list_damaged(cat, print_damaged_restore, cat);
    }
    if (bs->files_online_only)
        printf("%s (not on this PC) %s not copied, so as not to download %s\n",
               count_of(bs->files_online_only, "online-only file", "online-only files"), bs->files_online_only == 1 ? "was" : "were",
               bs->files_online_only == 1 ? "it" : "them");
    /* Every file has its copies already: nothing waits for another drive
     * (full pass 0.23.0, U123). */
    /* Too big for FAT32, whatever room there is: said below, and not here
     * too. */
    int64_t no_room = bs->files_no_room - bs->files_too_big;
    human_bytes(bs->bytes_no_room - bs->bytes_too_big, size, sizeof(size));
    if (no_room <= 0) {
        /* nothing to say here */
    } else if (every_file_at_goal(cat)) {
        printf("%s (%s) did not fit on this drive, but every file has the copies you want on your other drives,\n"
               "so nothing waits for another drive\n",
               count_of(no_room, "file", "files"), size);
    } else if (g_drives_to_come && !media_is_place(cat, media_id)) {
        /* Not "wait for another drive": the drives after it in this run may
         * take them (critique 0.26.0, 45). */
        printf("%s (%s) did not fit (%s): the drive%s after it in this backup may take %s\n",
               count_of(no_room, "file", "files"), size,
               bs->nothing_fits ? "nothing fits after the space kept free for the database" : no_room == 1 ? "no room for it on this drive" : "no room for them on this drive",
               g_drives_to_come == 1 ? "" : "s", no_room == 1 ? "it" : "them");
    } else if (bs->nothing_fits && media_is_place(cat, media_id)) {
        printf("%s (%s) did not fit: none fits on this extra place after the room BRODALF's own files take\n"
               "there, so %s for another place\n",
               count_of(no_room, "starred file", "starred files"), size, no_room == 1 ? "it waits" : "they wait");
    } else if (bs->nothing_fits) {
        printf("%lld file%s (%s) did not fit: nothing fits on this drive after the space kept free on it for the database,\n"
               "so %s for another drive\n",
               (long long)no_room, no_room == 1 ? "" : "s", size, no_room == 1 ? "it waits" : "they wait");
    } else {
        printf("%lld file%s (%s) did not fit: this drive has no room for %s, so %s for another drive\n",
               (long long)no_room, no_room == 1 ? "" : "s", size, no_room == 1 ? "it" : "them", no_room == 1 ? "it waits" : "they wait");
    }
    /* The room is taken by BRODALF's own test files: not a drive to
     * replace (critique 0.26.0, 31). */
    char left[600];
    if (bs->files_no_room && media_id && test_files_left(cat, media_id, left, sizeof(left)))
        printf("%s, and then more fits\n", left);
    if (bs->files_over_limit) {
        char lim[32];
        human_bytes(bs->bytes_over_limit, size, sizeof(size));
        human_bytes(bs->limit_bytes, lim, sizeof(lim));
        /* The command names the place and a limit that takes them, so it
         * runs as printed (full pass 0.23.0, U48). */
        int64_t want = bs->limit_bytes + bs->bytes_over_limit;
        bd_place_status ps;
        if (media_id && bd_place_status_get(cat, media_id, &ps) == BD_OK)
            want = ps.used_bytes + ps.next_db_bytes + ps.waiting_bytes + ps.over_limit_bytes;
        long long mb = (long long)((want + 1048575) / 1048576);
        char place[300] = "<place>";
        if (media_id) snprintf(place, sizeof(place), "\"%s\"", label_of(cat, media_id));
        printf(CATF("note: %lld starred file%s (%s) %s over the %s limit you set for %s, so %s not copied there\n"
               "To copy %s there too, raise the limit:  brodalf-cli place-limit <database> %s %lldMB\n"),
               (long long)bs->files_over_limit, bs->files_over_limit == 1 ? "" : "s", size,
               bs->files_over_limit == 1 ? "is" : "are", lim, label ? label : "this place",
               bs->files_over_limit == 1 ? "it was" : "they were", bs->files_over_limit == 1 ? "it" : "them", place, mb);
    }
    if (bs->files_too_big) {
        human_bytes(bs->bytes_too_big, size, sizeof(size));
        printf("%lld file%s (%s) cannot go on this drive: %s\n", (long long)bs->files_too_big,
               bs->files_too_big == 1 ? "" : "s", size, bs->too_big_why);
    }
    if (bs->files_bigger_than_drives) {
        human_bytes(bs->bytes_bigger_than_drives, size, sizeof(size));
        /* The command spelled out (critique 0.23.0, U19). */
        printf("of those, %lld file%s (%s) %s bigger than every backup drive you have: %s for a bigger drive\n"
               "(to leave %s out of backups instead: brodalf-cli skip %s --add PATTERN)\n",
               (long long)bs->files_bigger_than_drives, bs->files_bigger_than_drives == 1 ? "" : "s", size,
               bs->files_bigger_than_drives == 1 ? "is" : "are", bs->files_bigger_than_drives == 1 ? "it waits" : "they wait",
               bs->files_bigger_than_drives == 1 ? "it" : "them", CATT("<database>"));
    }
    if (bs->files_need_passphrase)
        printf("%lld file%s in folders set to be encrypted wait%s for the passphrase: back up again with it to copy %s\n",
               (long long)bs->files_need_passphrase, bs->files_need_passphrase == 1 ? "" : "s",
               bs->files_need_passphrase == 1 ? "s" : "", bs->files_need_passphrase == 1 ? "it" : "them");
    if (bs->catalog_damaged)
        printf("the database on this PC is damaged, so it was not copied to the drive: the copies already there stay as "
               "they were. Recover it from a drive: brodalf-cli recover <drive> <new database>\n");
    else if (bs->database_not_saved)
        printf("the database on this PC could not be saved at the end of the backup, so no copy of it went to %s%s%s. Nothing is "
               "wrong with the drive, and the files copied to it are there. Why: %s. Back up again once that is put right\n",
               label ? "\"" : "the drive", label ? label : "", label ? "\"" : "", bs->not_saved_why);
    else if (bs->catalog_copy_failed && bs->catalog_copy_errno == ENOSPC)
        /* The drive's doing, said as such: the database on the PC is fine
         * (critique 0.23.0, U62). */
        printf("the database could not be copied to %s%s%s: it is full. The database on this PC is fine; the copy there misses "
               "this backup until there is room: free some space on it (or set up a bigger drive), then back up to it again\n",
               label ? "\"" : "the drive", label ? label : "", label ? "\"" : "");
    else if (bs->catalog_copy_failed && bs->catalog_copy_errno)
        printf("the database could not be copied to %s%s%s: %s. The database on this PC is fine; the copy there misses this "
               "backup until it can be written: make it writable (a write-protect switch, or the disk's settings), then "
               "back up to it again\n",
               label ? "\"" : "the drive", label ? label : "", label ? "\"" : "",
               bs->catalog_copy_errno == EROFS ? "it is read-only" : "there is no permission to write there");
    else if (bs->drive_read_only)
        printf("nothing could be written to %s%s%s: %s. Make it writable (a write-protect switch, or the disk's settings), then "
               "back up to it again\n",
               label ? "\"" : "the drive", label ? label : "", label ? "\"" : "",
               bs->drive_read_only == EROFS ? "it is read-only" : "there is no permission to write there");
    else if (bs->catalog_copy_failed)
        printf("the database could not be copied to the drive, so no copy of it there knows what this backup copied: "
               "back up to it again to put one there\n");
    if (bs->newest_list_failed)
        printf("the list of where each file's newest copy is could not be written to the drive, so the list there misses "
               "this backup: back up to it again to put one there\n");
}

/* ---- Commands ------------------------------------------------------------ */

/* Every file has the copies you want (bd_list_at_risk): files that did
 * not fit on a drive then wait for nothing (critique 0.25.0, 35). */
static int every_file_at_goal(bd_catalog *cat)
{
    bd_safety sf;
    return bd_safety_get(cat, 0, &sf) == BD_OK && sf.risk.files_at_risk == 0;
}

/* Files that could not be read or copied, or wait for the passphrase: exit
 * 2. Those that did not fit are weighed once the last drive is backed up
 * (no_room_problem). */
static int backup_problems(const bd_backup_stats *bs)
{
    return bs->files_failed > 0 || bs->mass_change || bs->files_need_passphrase > 0 || bs->catalog_copy_failed || bs->newest_list_failed ||
           bs->files_unread > 0 || bs->files_behind > 0 || bs->folders_unread > 0 || bs->roots_not_scanned > 0 || bs->stars_lost > 0;
}

/* Many files changed while a backup ran, which stopped copying them: the warning, as
 * after a scan that finds them, and exit 5. Everything is closed. */
static int changed_meanwhile(bd_catalog *cat)
{
    if (!g_json) {
        printf("\n");
        mass_warning(cat);
        fprintf(stderr, "brodalf: many files changed while the backup ran, so it copied no more of them. If you expected the\n"
                        "change, run the backup again with --accept-changes to back them up\n");
    }
    fail_kind("many_files_changed");
    bd_catalog_save(cat);
    set_cat(NULL);
    close_cat(cat);
    return 5;
}

/* Files that did not fit on one of the n drives (left_out: or a drive was
 * left out as nothing fits on it) are a problem only while a file is short
 * of the copies you want at the end: a later drive may have taken them
 * (critique 0.26.0, 45). */
static int no_room_problem(bd_catalog *cat, const bd_backup_stats *bs, int n, int left_out)
{
    for (int i = 0; i < n; i++) left_out |= bs[i].files_no_room > 0;
    return left_out && !every_file_at_goal(cat);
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

static void plug_older_cb(void *ctx, int64_t media_id, const char *root)
{
    (void)media_id;
    plug_add(ctx, root);
}

/* Where each drive was last seen: a folder or a share used as a drive is
 * found there. */
static int plug_last_root(void *ctx, const bd_media_info *m)
{
    if (!m->lost_ms && m->last_root && m->last_root[0]) plug_add(ctx, m->last_root);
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
        size_t cap = strlen(dir) + strlen(e->d_name) + 2;
        char *sub = malloc(cap);
        if (!sub) continue;
        snprintf(sub, cap, "%s/%s", dir, e->d_name);
        plug_add(r, sub);
        if (depth > 1) plug_mounts(r, sub, depth - 1);
        free(sub);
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

typedef struct { int64_t id; int lost, encrypted, secondary; } lost_ctx;

static int lost_cb(void *ctx, const bd_media_info *m)
{
    lost_ctx *l = ctx;
    if (m->media_id != l->id) return 0;
    l->lost = m->lost_ms != 0;
    l->encrypted = m->encrypted;
    l->secondary = m->secondary;
    return 1;
}

static int media_encrypted(bd_catalog *cat, int64_t id)
{
    lost_ctx l = {id, 0, 0, 0};
    bd_list_media_light(cat, lost_cb, &l);
    return l.encrypted;
}

/* An extra place, not a backup drive. */
static int media_is_place(bd_catalog *cat, int64_t id)
{
    lost_ctx l = {id, 0, 0, 0};
    bd_list_media_light(cat, lost_cb, &l);
    return l.secondary;
}

/* Connect every drive of the catalog that is plugged in (not those marked
 * lost or broken): found by its BRODALF\<catalog id>\BRODALF.media file on
 * every drive letter (Windows) or mounted disk (elsewhere), and where each
 * drive was last seen. How many, into ids. */
/* Where drives may be plugged in: where each was last seen, and the
 * places removable disks go. */
#ifndef _WIN32
/* Tests only: one more folder looked in as /mnt is (src/media.c). */
extern const char *bd_test_mounts;
#endif

static void plug_gather(bd_catalog *cat, plug_roots *r)
{
    bd_list_media_light(cat, plug_last_root, r);
#ifdef _WIN32
    DWORD mask = GetLogicalDrives();
    for (int i = 2; i < 26; i++) { /* not A: and B: */
        if (!(mask & (1u << i))) continue;
        wchar_t w[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
        UINT type = GetDriveTypeW(w);
        if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN || type == DRIVE_CDROM) continue;
        char root[4] = {(char)('A' + i), ':', '\\', 0};
        plug_add(r, root);
    }
#else
    plug_mounts(r, "/media", 2);
    plug_mounts(r, "/run/media", 2);
    plug_mounts(r, "/mnt", 1);
    plug_mounts(r, "/Volumes", 1);
    if (bd_test_mounts) plug_mounts(r, bd_test_mounts, 1);
#endif
}

/* The drives of the catalog found plugged in, connected; said on standard
 * error (never mixed into the results a command prints, UX review 0.20.0,
 * 9), in one line and once a command (critique 0.22.0, 22), or not at all
 * when quiet. */
static int64_t g_plug_told[64];
static int g_n_plug_told;
/* backup --plugged: drives found wiped. A backup then ends with 2 while a
 * file is short of the copies you want. */
static int g_plug_wiped;
/* Drives found plugged in past the most a command takes (cap): named, and a
 * backup ends with 2 (full pass 0.23.0, U24). */
static int g_plug_left_out;

/* A drive's refusal in a run with other drives: "nothing was done" would
 * read as the whole run, which goes on (critique 0.25.0, 31). */
static void drop_nothing_done(const char *in, char *out, size_t cap)
{
    static const char *cut[] = {"; nothing was done", ": nothing was done", "nothing was done. ", "nothing was done"};
    size_t o = 0;
    for (const char *p = in; *p && o + 1 < cap;) {
        size_t k = 0;
        while (k < sizeof(cut) / sizeof(cut[0]) && strncmp(p, cut[k], strlen(cut[k])) != 0) k++;
        if (k < sizeof(cut) / sizeof(cut[0])) { p += strlen(cut[k]); continue; }
        out[o++] = *p++;
    }
    out[o] = '\0';
}

/* As connect_plugged_as, after the n0 drives already in ids (given with
 * --drive): those are not said again. Returns how many are in ids. */
static int connect_plugged_after(bd_catalog *cat, int64_t *ids, int n0, int cap, int quiet)
{
    int backing_up = !g_cmd || strcmp(g_cmd, "backup") == 0;
    plug_roots r;
    memset(&r, 0, sizeof(r));
    plug_gather(cat, &r);
    bd_media_older_folders(cat, plug_older_cb, &r);
    int n = n0;
    char line[4096] = "";
    size_t len = 0;
    int said = 0;
    g_suspect_later = 1;
    for (int i = 0; i < r.n; i++) {
        int64_t id;
        if (has_drive_id(cat, r.roots[i]) && connect_target(cat, r.roots[i], &id) == BD_OK) {
            lost_ctx l = {id, 0, 0};
            bd_list_media_light(cat, lost_cb, &l);
            int seen = l.lost;
            for (int k = 0; k < n; k++)
                if (ids[k] == id) seen = 1;
            if (!seen && n >= cap) {
                /* Never left out without a word (U24). */
                if (!quiet) {
                    clear_progress();
                    fprintf(stderr, "brodalf: \"%s\" at %s was left out: at most %d drives at a time; give it on its own\n",
                            label_of(cat, id), r.roots[i], cap);
                    bd_applog("\"%s\" at %s was left out: at most %d drives at a time", label_of(cat, id), r.roots[i], cap);
                }
                g_plug_left_out++;
            } else if (!seen) {
                ids[n++] = id;
                int told = 0;
                for (int k = 0; k < g_n_plug_told; k++)
                    if (g_plug_told[k] == id) told = 1;
                if (!quiet && !told && len < sizeof(line) - 1) {
                    if (g_n_plug_told < (int)(sizeof(g_plug_told) / sizeof(g_plug_told[0]))) g_plug_told[g_n_plug_told++] = id;
                    int w = snprintf(line + len, sizeof(line) - len, "%s\"%s\"%s %s", said ? ", " : "", label_of(cat, id),
                                     said ? " at" : " is plugged in at", r.roots[i]);
                    if (w > 0) len += (size_t)w < sizeof(line) - len ? (size_t)w : sizeof(line) - len - 1;
                    said++;
                }
            }
        } else if (bd_media_locked(cat, r.roots[i], &id) && id && !quiet) {
            fprintf(stderr, "note: \"%s\" is plugged in at %s but locked by BitLocker: unlock it in Explorer to %s\n",
                    label_of(cat, id), r.roots[i], backing_up ? "back up to it" : "use it");
        } else if (!quiet && unidentified_at(cat, r.roots[i], NULL)) {
            /* Plugged in, but which drive it is cannot be told: named, not
             * left out without a word (critique 0.23.0, U158). */
            clear_progress();
            char what[sizeof(g_target_what)];
            drop_nothing_done(g_target_what, what, sizeof(what));
            const char *left = backing_up ? "not backed up" : "left out";
            fprintf(stderr, "brodalf: %s: %s\n", left, what);
            bd_applog("%s: %s", left, what);
            g_target_kind = 0;
            g_plug_unidentified++;
            told_add(g_target_id);
        }
        bd_media_note_unnamed(cat, r.roots[i]);
        free(r.roots[i]);
    }
    /* Names that are hidden are told only with the passphrase: asked for by
     * the commands that need it otherwise, taken here where it was given. */
    if (bd_unlisted_needs_key(cat) && unlock_if_given(cat) == 0) bd_unlisted_look_all(cat, log_line, NULL);
    g_suspect_later = 0;
    for (int i = 0; i < n; i++) note_drive_suspect(cat, ids[i]);
    bd_media_note_wiped(cat);
    /* Now that all are there: for what no good copy is known of. */
    bd_unlisted_look_all(cat, log_line, NULL);
    if (said) {
        clear_progress();
        fprintf(stderr, "%s\n", line);
    }
    if (!quiet) older_note(cat);
    return n;
}

static int connect_plugged_as(bd_catalog *cat, int64_t *ids, int cap, int quiet)
{
    return connect_plugged_after(cat, ids, 0, cap, quiet);
}

static int connect_plugged(bd_catalog *cat, int64_t *ids, int cap)
{
    return connect_plugged_as(cat, ids, cap, 0);
}

/* After a recovery from revision rev (saved saved_ms): a newer copy of the
 * database on a drive plugged in but not given, and the drives not looked
 * at because they are not plugged in, which may hold one (UX review
 * 0.19.0, 35a). A copy of another line of the database (one used apart) is
 * named as such, and never offered in place of this one by removing it
 * (full pass 0.23.0, U99). */
typedef struct {
    bd_catalog *cat;
    int64_t mine_ms;
    int64_t new_rev, new_ms;       /* the newest of this line, or that cannot be told, past the one opened */
    char new_path[4096], new_at[4096];
    char other_path[4096];         /* in the folder looked at: another line's newest */
    int64_t other_rev, other_ms;
    int read;
    const char *at;
} newer_copy;

/* The copies in one folder, highest number first: the first, and each
 * whose file is dated about as late as the copy opened was saved or later
 * (critique 0.26.0, 4: the number does not tell). */
static int newer_rev_cb(void *ctx, const bd_catalog_copy_info *c)
{
    newer_copy *n = ctx;
    if (n->read++ && c->saved_ms < n->mine_ms - (int64_t)26 * 3600 * 1000) return 0;
    int64_t rev = 0, ms = 0;
    int line = bd_catalog_copy_line(n->cat, c->path, &rev, &ms);
    if (!rev) rev = c->revision;
    if (!ms) ms = c->saved_ms;
    if (line == 0) {
        if (ms <= n->other_ms) return 0;
        n->other_rev = rev;
        n->other_ms = ms;
        snprintf(n->other_path, sizeof(n->other_path), "%s", c->path);
    } else if (line != 1 && rev > n->new_rev && !bd_catalog_copy_is_damaged(n->cat, c->revision, c->saved_ms)) {
        n->new_rev = rev;
        n->new_ms = ms;
        snprintf(n->new_path, sizeof(n->new_path), "%s", c->path);
        snprintf(n->new_at, sizeof(n->new_at), "%s", n->at);
    }
    return 0;
}

static int newer_copy_cb(void *ctx, const bd_catalog_copy_info *c)
{
    newer_copy *n = ctx;
    if (strcmp(c->catalog_id, bd_catalog_uuid(n->cat)) != 0) return 0;
    char folder[4096];
    snprintf(folder, sizeof(folder), "%.*s", (int)folder_len(c->path), c->path);
    n->read = 0;
    n->other_path[0] = '\0';
    n->other_ms = 0;
    bd_find_catalog_revisions(folder, newer_rev_cb, n);
    if (!n->other_path[0]) return 0;
    if (g_json) {
        J_OBJ(NULL);
        j_str("path", n->other_path);
        j_int("revision", n->other_rev);
        j_int("saved_ms", n->other_ms);
        j_bool("saved_later", n->other_ms > n->mine_ms);
        J_END();
    } else {
        say_other_line(n->at, n->other_path, n->other_rev, n->other_ms, n->mine_ms);
    }
    return 0;
}

typedef struct { char names[1200], no_id[1200]; int n, n_no_id; bd_catalog *cat; const char *from_label, *dest; } unplugged_names;

static int unplugged_cb(void *ctx, const bd_media_info *m)
{
    unplugged_names *u = ctx;
    /* Its folder may be there, empty, with the drive gone (a mount folder),
     * or with another drive of this database in it: two drives that take
     * turns get one letter. Only a drive whose own ID file reads is plugged in. */
    if (m->lost_ms || m->connected || bd_media_look(u->cat, m->media_id) == BD_DRIVE_THERE) return 0;
    /* The drive recovered from, its folder renamed: plugged in, and named
     * apart (fix check 0.24.0, U226). */
    if (u->from_label && m->label && !strcmp(u->from_label, m->label)) return 0;
    /* Its folder is there and was looked at; only its drive ID file is gone. */
    if (m->last_root && bd_media_look(u->cat, m->media_id) == BD_DRIVE_NO_ID) {
        size_t at = strlen(u->no_id);
        if (u->n_no_id++ < 8)
            snprintf(u->no_id + at, sizeof(u->no_id) - at, "  brodalf-cli drive %s %s --same %s\n", sh_word(u->dest), sh_word(m->last_root),
                     sh_name(m->label));
        return 0;
    }
    size_t len = strlen(u->names);
    if (u->n < 8) snprintf(u->names + len, sizeof(u->names) - len, "%s\"%s\"", u->n ? ", " : "", m->label);
    else if (u->n == 8) snprintf(u->names + len, sizeof(u->names) - len, ", ...");
    u->n++;
    return 0;
}

/* The disk a drive was on when that copy was saved, or another with its ID: it
 * may have been used after. */
static int unplugged_other_cb(void *ctx, const bd_other_disk *o)
{
    unplugged_names *u = ctx;
    if (o->connected || o->lost || o->wiped || o->known || o->maybe) return 0;
    char disk[500];
    other_disk_words(o, disk, sizeof(disk));
    size_t len = strlen(u->names);
    if (u->n < 8) snprintf(u->names + len, sizeof(u->names) - len, "%s\"%s\" (%s)", u->n ? ", " : "", o->label, disk);
    else if (u->n == 8) snprintf(u->names + len, sizeof(u->names) - len, ", ...");
    u->n++;
    return 0;
}

/* A copy older than the newest knows nothing of the checks done after it
 * was saved: copies found damaged since count as good again. A check of
 * each drive finds them again (full pass 0.23.0, U33). Nor does the newest:
 * a check writes no copy of the database to the drive, so one done after
 * the last backup is in no copy (fix check 0.24.0, U33). */
static int check_hint_cb(void *ctx, const bd_media_info *m)
{
    const char *dest = ctx;
    if (m->lost_ms) return 0;
    fprintf(msg_out(), "  brodalf-cli check %s %s\n", sh_word(dest), sh_name(m->label));
    return 0;
}

static void say_check_hint(bd_catalog *cat, const char *dest, int newest)
{
    if (g_json) return;
    if (newest)
        fprintf(msg_out(), "A check of copies done after the last backup is in no copy of the database (a check writes none to\n"
                           "the drive): copies it found damaged count as good again. A check of each drive finds them again:\n");
    else
        fprintf(msg_out(), "Checks of copies done after it was saved are not in it either: copies found damaged since count as\n"
                           "good again. A check of each drive finds them again:\n");
    bd_list_media_light(cat, check_hint_cb, (void *)dest);
}

/* The folder the copy recovered from is in, renamed by hand from the
 * database's id ("old-backup", "<id>.old"): BRODALF finds a drive by
 * BRODALF/<id> only, so until it is named so again the drive counts as
 * not plugged in. Said, and the drive's label into label (fix check
 * 0.24.0, U226). 1 if so. */
typedef struct { const char *folder; char to[4096], label[256], words[NOTE_CAP]; } moved_copy;

static int moved_copy_cb(void *ctx, const bd_media_info *m)
{
    moved_copy *c = ctx;
    if (c->to[0] || m->lost_ms || !m->moved || !leads_to(m->moved_from, c->folder)) return 0;
    snprintf(c->to, sizeof(c->to), "%s", m->moved_to);
    snprintf(c->label, sizeof(c->label), "%s", m->label);
    moved_note_cb(c->words, m);
    return 0;
}

static int say_renamed_folder(bd_catalog *cat, const char *from_path, char *label, size_t cap)
{
    label[0] = '\0';
    char id[37];
    if (!from_path || bd_catalog_copy_folder_info(from_path, id, label, cap) != BD_OK) return 0;
    const char *uuid = bd_catalog_uuid(cat);
    size_t n = folder_len(from_path);
    if (n < 1) return 0;
    /* A drive's folder that was moved, on the drive or by its name: where it
     * belongs. */
    char at[4096];
    snprintf(at, sizeof(at), "%.*s", (int)n, from_path);
    moved_copy mc;
    memset(&mc, 0, sizeof(mc));
    mc.folder = at;
    bd_list_media_light(cat, moved_copy_cb, &mc);
    if (mc.to[0]) {
        snprintf(label, cap, "%s", mc.label);
        if (g_json) {
            J_OBJ("renamed_folder");
            j_str("folder", at);
            j_str("drive", label);
            j_str("name_it", mc.to);
            j_bool("name_taken", path_exists(mc.to));
            J_END();
        } else
            fprintf(msg_out(), "Drive %s\n", mc.words);
        return 1;
    }
    size_t start = n;
    while (start > 0 && from_path[start - 1] != '/' && from_path[start - 1] != '\\') start--;
    size_t nl = n - start;
    int same = nl == strlen(uuid);
    for (size_t k = 0; same && k < nl; k++)
        if (tolower((unsigned char)from_path[start + k]) != tolower((unsigned char)uuid[k])) same = 0;
    if (same) {
        label[0] = '\0';
        return 0;
    }
    char folder[4096], proper[4200];
    snprintf(folder, sizeof(folder), "%.*s", (int)n, from_path);
    snprintf(proper, sizeof(proper), "%.*s%s", (int)start, from_path, uuid);
    int taken = path_exists(proper);
    if (g_json) {
        J_OBJ("renamed_folder");
        j_str("folder", folder);
        j_str("drive", label);
        j_str("name_it", proper);
        j_bool("name_taken", taken);
        J_END();
    } else if (taken) {
        fprintf(msg_out(), "The copy came from a folder renamed from this database's ID:\n  %s\n"
                           "Drive \"%s\" is found by its folder named for the ID, which is there too:\n  %s\n",
                folder, label, proper);
    } else {
        fprintf(msg_out(), "The copy came from a folder renamed from this database's ID:\n  %s\n"
                           "BRODALF finds drive \"%s\" only by a folder named for the ID, so until it is named so again\n"
                           "the drive counts as not plugged in. Rename the folder to\n  %s\n",
                folder, label, proper);
    }
    return 1;
}

static int recover_notes(bd_catalog *cat, int64_t rev, int64_t saved_ms, const char *const *given, int ngiven, const char *dest,
                         int older, const char *from_path)
{
    plug_roots r;
    memset(&r, 0, sizeof(r));
    plug_gather(cat, &r);
    /* Of this line and newer (the newest is named), of another line (each
     * drive's newest is named), or older. */
    newer_copy nc;
    memset(&nc, 0, sizeof(nc));
    nc.cat = cat;
    nc.mine_ms = bd_catalog_saved_ms(cat) ? bd_catalog_saved_ms(cat) : saved_ms;
    nc.new_rev = rev;
    if (g_json) J_ARR("other_lines_not_given");
    for (int i = 0; i < r.n; i++) {
        int was_given = 0;
        for (int k = 0; k < ngiven; k++)
            if (!strcmp(r.roots[i], given[k])) was_given = 1;
        nc.at = r.roots[i];
        if (!was_given) bd_find_catalog_copies(r.roots[i], newer_copy_cb, &nc);
        free(r.roots[i]);
    }
    if (g_json) J_END_ARR();
    int64_t new_rev = nc.new_rev, new_ms = nc.new_ms;
    const char *path = nc.new_path, *at = nc.new_at;
    char when[32], then[32];
    format_day(saved_ms, then, sizeof(then));
    if (new_rev > rev) {
        format_day(new_ms, when, sizeof(when));
        if (g_json) {
            J_OBJ("newer_copy");
            j_str("path", path);
            j_int("revision", new_rev);
            j_int("saved_ms", new_ms);
            J_END();
        } else {
            fprintf(msg_out(), "A newer copy of the database is on %s, which was not given: revision %lld, saved %s.\n"
                               "This one (revision %lld, saved %s) lacks what changed after it was saved: drives set up, backups,\n"
                               "checks of copies, a passphrase or recovery key made or changed. Bring that in:\n"
                               "  brodalf-cli take-in %s %s\n",
                    at, (long long)new_rev, when, (long long)rev, then, CATT("<database>"), sh_word(at));
        }
        say_check_hint(cat, dest, 0);
        return 1;
    }
    char from_label[256];
    say_renamed_folder(cat, from_path, from_label, sizeof(from_label));
    unplugged_names u;
    memset(&u, 0, sizeof(u));
    u.cat = cat;
    u.from_label = from_label[0] ? from_label : NULL;
    u.dest = dest;
    bd_list_media_light(cat, unplugged_cb, &u);
    bd_list_other_disks(cat, 0, unplugged_other_cb, &u);
    if (u.n_no_id && !g_json)
        fprintf(msg_out(), "%s lost %s drive ID file (BRODALF.media), so %s until it has one again:\n%s",
                u.n_no_id == 1 ? "A drive looked at has" : "Drives looked at have", u.n_no_id == 1 ? "its" : "their",
                u.n_no_id == 1 ? "it counts as not plugged in" : "they count as not plugged in", u.no_id);
    if (g_json && u.n) j_str("drives_not_looked_at", u.names);
    if (u.n && !g_json)
        fprintf(msg_out(), "Not looked at, as %s not plugged in: %s. If %s backed up after %s, it holds a newer\n"
                           "copy of the database: plug it in, and bring in what that knows:  brodalf-cli take-in %s <drive>\n",
                u.n == 1 ? "it is" : "they are", u.names, u.n == 1 ? "it was" : "one was", then, CATT("<database>"));
    say_check_hint(cat, dest, !u.n && !older);
    return 0;
}


/* For a command that only reads the drives (tree, search, versions,
 * restore, restore-plan): the drives given with --drive, and every other
 * drive of the catalog found plugged in (where it was last seen, or under
 * the usual mount folders), so a drive that is plugged in is not shown as
 * offline (UX review 11), also when another was given (critique 0.21.0,
 * 37). */
static int connect_reading(bd_catalog *cat, int argc, char **argv)
{
    g_reading = 1;
    int64_t ids[64];
    int n = 0;
    int rc = connect_drives_ids(cat, argc, argv, ids, 64, &n);
    if (rc) return rc;
    connect_plugged_after(cat, ids, n, 64, 0);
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
    int64_t twice = first->files_damaged < bs->files_damaged ? first->files_damaged : bs->files_damaged;
    bs->files_failed += first->files_failed - first->files_in_use - twice;
    bs->files_damaged += first->files_damaged - twice;
    bs->files_changed_copying += first->files_changed_copying;
    bs->files_no_room = first->files_no_room;
    bs->bytes_no_room = first->bytes_no_room;
    bs->files_over_limit = first->files_over_limit;
    bs->bytes_over_limit = first->bytes_over_limit;
    bs->limit_bytes = first->limit_bytes;
    bs->files_too_big = first->files_too_big;
    bs->bytes_too_big = first->bytes_too_big;
    bs->too_big_why = first->too_big_why;
    bs->files_bigger_than_drives = first->files_bigger_than_drives;
    bs->bytes_bigger_than_drives = first->bytes_bigger_than_drives;
    bs->copies_alongside += first->copies_alongside;
    bs->copies_repaired += first->copies_repaired;
    bs->files_rehashed += first->files_rehashed;
    bs->mass_change |= first->mass_change;
    bs->files_held_back += first->files_held_back;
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
    if (s != BD_OK || !sh->wanted || sh->tried || !bs->files_in_use || bs->mass_change) return s;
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
    snprintf(m, sizeof(m), "%s.\nIf it turned up again and works:  brodalf-cli drive-found %s \"%s\"", e, CATT("<database>"), label);
    return refuse(cat, m);
}

/* backup: to the drives named, or with --plugged to every drive of the
 * catalog that is plugged in. -1 when done (the caller saves and exits 0
 * or 2 by *problems); otherwise the exit code, the catalog closed. */
/* ---- Restore: where files go and what --path means --------------------- */

typedef struct { int64_t id[64]; char name[64][256]; int n; } root_names;

static int root_names_cb(void *ctx, const bd_source_info *info)
{
    root_names *r = ctx;
    if (r->n < 64) {
        r->id[r->n] = info->source_id;
        snprintf(r->name[r->n], sizeof(r->name[0]), "%s", info->name ? info->name : "");
        r->n++;
    }
    return 0;
}

static int64_t path_matches(bd_catalog *cat, int64_t source_id, const char *rel, const bd_restore_opts *ro)
{
    int64_t matched = 0;
    if (bd_restore_plan_ex(cat, source_id, rel, NULL, ro, NULL, NULL, &matched, NULL) != BD_OK) return 0;
    return matched;
}

/* Why a restore of source_id (0 all) and rel, as ro and the time given
 * (before) say, matches no file at all (critique 0.25.0, 43). */
static const char *nothing_why(bd_catalog *cat, int64_t source_id, const char *rel, const bd_restore_opts *ro, const char *before)
{
    static char why[400];
    const char *under = rel && *rel ? " there" : "";
    bd_restore_nothing k;
    char day[48] = "";
    if (bd_restore_nothing_get(cat, source_id, rel, &k) != BD_OK) return "no file matches";
    bd_restore_left_out lo;
    if (ro->without_left_out && bd_restore_left_out_get(cat, source_id, rel, ro, &lo) == BD_OK && lo.files)
        snprintf(why, sizeof(why), "a skip rule leaves out of backups every file%s that a drive holds (they come without --without-left-out)", under);
    else if (!k.files)
        snprintf(why, sizeof(why), "%s", k.roots_not_scanned ? "no file is in the database yet: no scan has finished (scan finds the files)"
                                                            : "the scans found no file to restore");
    else if (ro->before_change)
        snprintf(why, sizeof(why), k.files == k.files_deleted ? "every file%s was deleted from its folder (--deleted restores them)"
                                                              : "no file%s was backed up before the change of many files: what is there came with it (--deleted restores what was deleted)", under);
    else if (ro->before_ms > 0 && k.first_seen_ms >= ro->before_ms) {
        format_day(k.first_seen_ms, day, sizeof(day));
        snprintf(why, sizeof(why), "no file%s was in the database yet before %s: the first was found on %s", under, before ? before : "then", day);
    } else if (ro->before_ms > 0)
        snprintf(why, sizeof(why), "no file%s was in its folder at %s, as far as the scans saw", under, before ? before : "that time");
    else if (ro->changed_only) {
        bd_mass_past p;
        int n = 0;
        if (g_json && bd_list_mass_past(cat, source_id, rel, &p, 1, &n) == BD_OK && n) {
            before_words(p.before_ms, day, sizeof(day));
            snprintf(why, sizeof(why), "no file%s is counted as part of a large change now; one was backed up: --before-change restores the files as they were before it (%s)", under, day);
        } else
            snprintf(why, sizeof(why), "no file%s is counted as part of a large change (changed lists what counts)", under);
    }
    else if (ro->deleted_only)
        snprintf(why, sizeof(why), "no file%s was deleted from its folder (deleted lists those that were)", under);
    else if (k.files == k.files_deleted)
        snprintf(why, sizeof(why), "every file%s was deleted from its folder (--deleted restores them)", under);
    else
        snprintf(why, sizeof(why), "no file%s has been backed up yet", under);
    return why;
}

/* The date of --before is from before the first scan: mistyped, most likely,
 * so that a restore of nothing is not all well. (Folders that were empty
 * then are: nothing is what they held.) */
static int before_any_scan(bd_catalog *cat, int64_t source_id, const bd_restore_opts *ro)
{
    bd_then t;
    return ro->before_ms > 0 && !ro->before_change && (bd_then_get(cat, ro->before_ms, source_id, &t) != BD_OK || !t.scan_ms);
}

/* rel if files are at it in the root, or the database's own spelling of
 * it when it was typed in another Unicode form or (Windows) letter case
 * (U218); NULL if neither. */
static const char *spelled_path(bd_catalog *cat, int64_t source_id, const char *rel, const bd_restore_opts *ro)
{
    static char kept[8][4096];
    static int next;
    if (path_matches(cat, source_id, rel, ro) > 0) return rel;
    char *sp = bd_node_spelling(cat, source_id, rel);
    const char *out = NULL;
    if (sp && strlen(sp) < sizeof(kept[0]) && path_matches(cat, source_id, sp, ro) > 0) {
        snprintf(kept[next], sizeof(kept[0]), "%s", sp);
        out = kept[next];
        next = (next + 1) % 8;
    }
    free(sp);
    return out;
}

/* A path that no file was at before the time given, but one is, or was
 * deleted, since: not "no file at that --path". 1 if so. */
static int known_later(bd_catalog *cat, int nr, const int64_t *ids, int64_t source_id, const char *rel, int64_t split_id,
                       const char *split_rest, int64_t *id, const char **as)
{
    bd_restore_opts any;
    memset(&any, 0, sizeof(any));
    any.with_deleted = 1;
    for (int i = 0; i < nr; i++) {
        if (source_id && ids[i] != source_id) continue;
        if ((*as = spelled_path(cat, ids[i], rel, &any)) != NULL) { *id = ids[i]; return 1; }
    }
    if (split_id && (!source_id || split_id == source_id) && (*as = spelled_path(cat, split_id, split_rest, &any)) != NULL) {
        *id = split_id;
        return 1;
    }
    return 0;
}

/* --path as search and the other lists print a file (ROOT/PATH), or a path
 * inside --root, or a path inside the one root that holds it. A path in
 * more than one root is not guessed at: the matches are listed and
 * nothing is restored (UX review 0.19.0, 19). 0: *source_id and *rel are
 * set; otherwise the exit code (the catalog closed). */
static int restore_path(bd_catalog *cat, int64_t *source_id, const char **rel, const bd_restore_opts *ro, const char *verb)
{
    if (!*rel || !(*rel)[0]) return 0;
    /* The full path the file or folder has on this computer. */
    if ((*rel)[0] == '/' || (*rel)[0] == '\\' || (*rel)[1] == ':') {
        size_t at = 0;
        int64_t id = bd_source_of_path(cat, *rel, &at);
        if (id && (!*source_id || *source_id == id)) {
            *source_id = id;
            *rel += at;
            if (!(*rel)[0]) {
                *rel = NULL;
                return 0;
            }
        }
    }
    /* "ROOT/" as stars prints it, "/sub", "sub/" and "." (all of it) are
     * paths too (critique 0.23.0, U181). */
    static char trimmed[4096];
    const char *from = *rel;
    while (*from == '/' || *from == '\\') from++;
    snprintf(trimmed, sizeof(trimmed), "%s", from);
    size_t tl = strlen(trimmed);
    while (tl && (trimmed[tl - 1] == '/' || trimmed[tl - 1] == '\\')) trimmed[--tl] = '\0';
    if (!tl || !strcmp(trimmed, ".")) {
        *rel = NULL;
        return 0;
    }
    *rel = trimmed;
    root_names r;
    memset(&r, 0, sizeof(r));
    bd_list_source_rows(cat, root_names_cb, &r);
    /* ROOT/PATH: the root it starts with, and the rest. */
    size_t split_at = 0;
    int64_t split_id = root_of_name(cat, *rel, &split_at);
    const char *split_rest = split_id ? *rel + split_at : NULL;
    int64_t hit_id[65];
    const char *hit_rel[65];
    int hits = 0;
    for (int i = 0; i < r.n; i++) {
        if (*source_id && r.id[i] != *source_id) continue;
        const char *as = spelled_path(cat, r.id[i], *rel, ro);
        if (as) {
            hit_id[hits] = r.id[i];
            hit_rel[hits++] = as;
        }
    }
    const char *split_as = split_id && (!*source_id || split_id == *source_id) ? spelled_path(cat, split_id, split_rest, ro) : NULL;
    if (split_as) {
        hit_id[hits] = split_id;
        hit_rel[hits++] = split_as;
    }
    /* A root's own name: all of it. */
    int64_t whole = hits ? 0 : bd_source_named(cat, *rel, strlen(*rel));
    if (whole && (!*source_id || whole == *source_id)) {
        *source_id = whole;
        *rel = NULL;
        return 0;
    }
    if (hits == 1) {
        *source_id = hit_id[0];
        *rel = hit_rel[0];
        return 0;
    }
    int64_t later_id = 0;
    const char *later_rel = NULL;
    /* Files are there, and all of them came with the change that is undone: the
     * restore names each, with why it is left out. */
    if (!hits && ro->before_change && known_later(cat, r.n, r.id, *source_id, *rel, split_id, split_rest, &later_id, &later_rel)) {
        *source_id = later_id;
        *rel = later_rel;
        return 0;
    }
    clear_progress();
    fail_kind("refused");
    /* Moved or renamed since (U183). */
    int64_t moved_ms = 0;
    char *now = !hits ? bd_moved_to(cat, *source_id, *rel, NULL, &moved_ms) : NULL;
    if (!now && !hits && split_id) now = bd_moved_to(cat, split_id, split_rest, NULL, &moved_ms);
    if (now) {
        char day[48] = "";
        if (moved_ms) {
            memcpy(day, " on ", 5);
            format_day(moved_ms, day + 4, sizeof(day) - 4);
        }
        fprintf(stderr, "brodalf: %s was moved or renamed%s: it is %s now, so nothing was %s. Give that --path\n", *rel, day,
                now, verb);
        free(now);
    } else if (!hits && ro->before_ms > 0 && known_later(cat, r.n, r.id, *source_id, *rel, split_id, split_rest, &later_id, &later_rel)) {
        fprintf(stderr, "brodalf: %s: %s, so nothing was %s\n", *rel, nothing_why(cat, later_id, later_rel, ro, g_before_text), verb);
    } else if (!hits) {
        fprintf(stderr, "brodalf: %s, so nothing was %s:\ngive it as search prints it (ROOT/PATH), or a path inside --root %s\n",
                ro->deleted_only ? "no deleted file in the database is at that --path" : "no file in the database is at that --path",
                verb, ro->deleted_only ? "(deleted lists them)" : "(add --deleted for files deleted from their folder)");
    } else {
        fprintf(stderr, "brodalf: --path %s is in %d backup roots, so nothing was %s. Say which with --root NAME,\n"
                        "or give it as search prints it:\n", *rel, hits, verb);
        for (int i = 0; i < hits; i++) {
            const char *name = "";
            for (int k = 0; k < r.n; k++)
                if (r.id[k] == hit_id[i]) name = r.name[k];
            fprintf(stderr, "  --path \"%s/%s\"\n", name, shown_name(hit_rel[i]));
        }
    }
    close_cat(cat);
    return 1;
}

/* Where a restore puts the files: straight into dest with one root (the
 * one chosen, or the only one), each root's into a folder of its name
 * there with several (UX review 0.19.0, 38). */
static void say_restore_layout(bd_catalog *cat, int64_t source_id, const char *dest)
{
    if (g_json) return;
    root_names r;
    memset(&r, 0, sizeof(r));
    bd_list_source_rows(cat, root_names_cb, &r);
    if (source_id || r.n <= 1) {
        printf("restoring into %s (the files go straight in, in their folders)\n", dest);
        return;
    }
    char sep = strchr(dest, '\\') && !strchr(dest, '/') ? '\\' : '/';
    size_t n = strlen(dest);
    int slash = n && (dest[n - 1] == '/' || dest[n - 1] == '\\');
    printf("restoring into %s: each backup root's files go into a folder of its name there (%s%s%s", dest, dest,
           slash ? "" : (sep == '/' ? "/" : "\\"), r.name[0]);
    if (r.n > 1) printf(", %s%s%s", dest, slash ? "" : (sep == '/' ? "/" : "\\"), r.name[1]);
    printf("%s); --root NAME restores one root straight into it\n", r.n > 2 ? ", ..." : "");
}

/* The empty folders a restore that restored nothing made: removed, with
 * dest itself, when dest was not there before it (UX review 0.19.0, 38).
 * Folders only, and only empty ones. */
static void remove_empty_folders(const char *path, int depth)
{
    if (depth > 64) return;
#ifdef _WIN32
    char *pattern = malloc(strlen(path) + 3);
    if (!pattern) return;
    sprintf(pattern, "%s\\*", path);
    wchar_t *wp = wide_path(pattern);
    free(pattern);
    WIN32_FIND_DATAW fd;
    HANDLE h = wp ? FindFirstFileW(wp, &fd) : INVALID_HANDLE_VALUE;
    free(wp);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            char name[1024];
            if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0) continue;
            char *child = malloc(strlen(path) + strlen(name) + 2);
            if (!child) continue;
            sprintf(child, "%s\\%s", path, name);
            remove_empty_folders(child, depth + 1);
            free(child);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    wchar_t *w = wide_path(path);
    if (w) RemoveDirectoryW(w);
    free(w);
#else
    DIR *d = opendir(path);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char *child = malloc(strlen(path) + strlen(e->d_name) + 2);
            if (!child) continue;
            sprintf(child, "%s/%s", path, e->d_name);
            struct stat st;
            if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) remove_empty_folders(child, depth + 1);
            free(child);
        }
        closedir(d);
    }
    rmdir(path);
#endif
}

/* Files of the restore that only encrypted copies on drives plugged in
 * hold: a file that a plain copy plugged in holds needs no passphrase
 * (critique 0.21.0, 12). */
typedef struct { bd_catalog *cat; int64_t files; } enc_plan;

static int enc_plan_cb(void *ctx, const bd_restore_step *step)
{
    enc_plan *e = ctx;
    if (step->connected) e->files += step->files_sealed;
    return 0;
}

/* The passphrase for a restore, asked for before it starts (UX review
 * 0.19.0, 35a), with three tries on a terminal; Enter leaves those files
 * out. 1 if it was asked. */
static int restore_ask_passphrase(bd_catalog *cat, int64_t files)
{
    if (!isatty(fileno(stdin)) || bd_catalog_is_unlocked(cat)) return 0;
    fprintf(stderr, "%lld %s only on encrypted copies.\n", (long long)files, files == 1 ? "file is" : "files are");
    for (int tries = 0; tries < 3; tries++) {
        char pass[512];
        int got = read_secret(files == 1 ? "Passphrase to restore it (Enter to leave it out): "
                                         : "Passphrase to restore them (Enter to leave them out): ",
                              pass, sizeof(pass)) == 0 && pass[0];
        if (!got) break;
        bd_status u = bd_catalog_unlock(cat, pass);
        memset(pass, 0, sizeof(pass));
        if (u == BD_OK) return 1;
        fprintf(stderr, "brodalf: %s%s\n", bd_catalog_error(cat), tries < 2 ? "; try again" : "");
    }
    fprintf(stderr, "the files that need the passphrase are left out; the rest is restored\n");
    return 1;
}

static int count_active_root_cb(void *ctx, const bd_source_info *info)
{
    if (info->active) ++*(int64_t *)ctx;
    return 0;
}

/* Counts the links that lead to a folder. */
static int link_folder_cb(void *ctx, const bd_link_info *l)
{
    if (l->is_dir) ++*(int64_t *)ctx;
    return 0;
}

static int print_same_date(void *ctx, const bd_same_date_info *f)
{
    int *n = ctx;
    if (g_json) {
        J_OBJ(NULL);
        j_str("root", f->source_name);
        j_str("path", f->rel_path);
        j_int("version_before", f->version_before);
        j_bool("before_on_drive", f->before_on_drive);
        J_END();
        return 0;
    }
    if (++*n <= 20)
        printf("  %s/%s%s\n", f->source_name, f->rel_path, f->before_on_drive ? "" : "  (no drive has its contents before)");
    return 0;
}

static int first_same_date(void *ctx, const bd_same_date_info *f)
{
    snprintf(ctx, 1400, "%s %s", sh_word(f->source_name), sh_word(f->rel_path));
    return 1;
}

/* scan: record what is in the backup roots, and say what it found. With
`backup --scan` it runs first (UX review 0.19.0, 8); json_key names its
object there. -1: done; otherwise the exit code. */
static int scan_report(bd_catalog *cat, int argc, char **argv, int *problems, const char *json_key)
{
    bd_scan_stats st;
    bd_scan_opts so = {has_flag(argc, argv, "--bitrot")};
    for (int i = 3; i + 1 < argc; i++) {
        if (strcmp(argv[i], "--gone") != 0) continue;
        int64_t id = source_id_by_name(cat, argv[i + 1]);
        if (!id) { close_cat(cat); return 1; }
        /* A root whose folder is there has nothing gone to accept: said,
         * not passed over (full pass 0.23.0, U53). */
        root_by_id r = {0};
        r.id = id;
        bd_list_source_rows(cat, root_by_id_cb, &r);
        /* A root the last scan held back (emptied and refilled, say) is
         * what --gone is for, whatever its folder holds now (critique
         * 0.25.0, 10). */
        bd_root_out_why why = root_left_out_why(cat, id);
        /* Held because it points where its files are not as they were:
         * they are not gone, and --gone would not end the hold (critique
         * 0.25.0, 1). */
        if (why == BD_ROOT_SKIP_AWAY) {
            fprintf(msg_out(), "note: %s's files are not gone: it was pointed at a folder where they are not as they were, so\n"
                               "--gone does nothing for it: nothing was marked gone. Point it at the folder that holds them\n"
                               "(root-move), or change its skip list to leave them out where they are now, then scan\n",
                    argv[i + 1]);
            continue;
        }
        if (why == BD_ROOT_OTHER_DISK) {
            fprintf(msg_out(), "note: %s is on another disk now than the one it was on, so --gone does nothing for it: nothing was\n"
                               "marked gone. Plug in its disk, or if its files are on this disk now, say so with root-move\n",
                    argv[i + 1]);
            continue;
        }
        if (r.found && is_folder(r.path) && !folder_empty(r.path) && why != BD_ROOT_HELD) {
            fprintf(msg_out(), "note: %s's folder holds its files, so --gone does nothing for it: nothing was marked gone\n",
                    argv[i + 1]);
            continue;
        }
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
    damaged_ctx dc;
    memset(&dc, 0, sizeof(dc));
    dc.cat = cat;
    dc.argc = argc;
    dc.argv = argv;
    /* Found by this bit-rot scan or an earlier one, and not right again yet. */
    int64_t listed = 0;
    bd_list_damaged(cat, count_damaged, &listed);
    /* Files Windows encrypts, whose copies on a plain drive would not be. */
    int64_t efs = 0, efs_plain = 0;
    bd_efs_files(cat, 0, &efs, &efs_plain);
    /* Many files changed at once: said now, while the user can look,
     * not only when a backup refuses. */
    int64_t held = 0, held_changed = 0, held_deleted = 0;
    int mass = 0;
    bd_mass_change(cat, &held, &held_changed, &held_deleted, &mass);
    /* The roots' own folders count too, so there is always a count (UX
     * review 0.20.0, 19); the same count in the text and the JSON (full
     * pass 0.23.0, U58). */
    int64_t dirs;
    {
        int64_t roots = 0;
        bd_list_source_rows(cat, count_active_root_cb, &roots);
        roots -= st.roots_missing;
        dirs = st.dirs_seen + (roots > 0 ? roots : 0);
    }
    if (g_json) {
        J_OBJ(json_key);
        j_int("files_seen", st.files_seen);
        j_int("folders_seen", dirs);
        j_int("files_new", st.files_new);
        j_int("files_changed", st.files_changed);
        j_int("files_moved", st.files_moved);
        j_int("files_back", st.files_back);
        j_int("files_back_older", st.files_back_older);
        j_int("files_no_longer_left_out", st.files_back_left_out);
        j_int("files_same", st.files_same);
        j_int("files_deleted", st.files_deleted);
        j_int("files_junk", st.files_junk); /* of files_deleted */
        j_bool("change_over", st.change_over);
        if (st.change_over) j_int("files_left_of_change", st.change_rest);
        j_int("files_older_here", st.files_older_here);
        j_int("files_missing_here", st.files_missing_here);
        lacks_json(cat);
        j_int("files_left_out", st.files_left_out);
        j_int("files_left_out_gone", st.files_left_out_gone); /* of files_deleted */
        j_int("deleted_no_copy", st.deleted_no_copy);
        j_int("deleted_no_good_copy", st.deleted_no_good); /* of deleted_no_copy */
        j_int("deleted_older_version_only", st.deleted_older_only);
        j_int("deleted_only_on_lost_drives", st.deleted_lost_only);
        j_int("bytes_hashed", st.bytes_hashed);
        j_int("skipped", st.skipped);
        j_int("skipped_links", st.skipped_links);
        j_int("errors", st.errors);
        j_int("files_online_only", st.files_online_only);
        j_int("files_damaged", st.files_damaged);
        j_int("files_compared_by_date", st.files_by_date);
        if (st.files_same_date) {
            J_ARR("changed_with_date_kept");
            bd_list_same_date(cat, print_same_date, NULL);
            J_END_ARR();
        }
        j_int("roots_missing", st.roots_missing);
        j_int("roots_emptied", st.roots_emptied);
        j_int("roots_found", st.roots_found);
        j_int("roots_back", st.roots_back);
        j_int("roots_waiting", st.roots_waiting);
        j_int("roots_on_other_disk", st.roots_other_disk);
        j_int("roots_stopped", st.roots_stopped);
        j_int("files_cloud_changed", st.files_cloud_changed);
        j_int("links_not_followed", st.links_not_followed);
        j_int("settings_moved", st.marks_moved);
        j_int("settings_lost", st.marks_lost);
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
            if (dirs) snprintf(folders, sizeof(folders), " in %lld folder%s", (long long)dirs, PL(dirs));
            printf("scanned %lld file%s%s: %lld new, %lld changed, %lld moved or renamed, %lld deleted, %lld skipped, "
                   "%lld error%s\n",
                   (long long)st.files_seen, PL(st.files_seen), folders, (long long)st.files_new, (long long)st.files_changed,
                   (long long)st.files_moved, (long long)st.files_deleted, (long long)(st.skipped + st.skipped_links),
                   (long long)st.errors, PL(st.errors));
        }
        /* Not new: the same checksum is no new file (critique 0.22.0, 30). */
        int64_t back_same = st.files_back - st.files_back_older - st.files_back_left_out;
        if (st.files_back_left_out)
            printf("%s no longer left out by a skip rule, as %s before\n",
                   count_of(st.files_back_left_out, "file is", "files are"), st.files_back_left_out == 1 ? "it was" : "they were");
        if (back_same)
            printf("%lld deleted file%s back as %s\n", (long long)back_same, back_same == 1 ? " is" : "s are",
                   back_same == 1 ? "it was" : "they were");
        /* Back with contents it once had, but not its last ones (U75). */
        if (st.files_back_older)
            printf("%lld deleted file%s back with the contents of an older version, not %s last ones (the log says\n"
                   "which)\n",
                   (long long)st.files_back_older, st.files_back_older == 1 ? " is" : "s are",
                   st.files_back_older == 1 ? "its" : "their");
        if (st.files_same)
            printf(st.files_same == 1 ? "%lld file is not new: it is the same as a file already backed up, and gets a copy of its own\n"
                                        "at the next backup\n"
                                      : "%lld files are not new: each is the same as a file already backed up, and they get copies\n"
                                        "of their own at the next backup\n",
                   (long long)st.files_same);
        int64_t not_found = st.roots_missing - st.roots_emptied - st.roots_waiting - st.roots_other_disk;
        if (not_found > 0)
            printf("%lld backup root%s not found and %s left as %s: plug in %s drive, or say where\n"
                   "%s now with root-move (roots shows which)\n",
                   (long long)not_found, not_found == 1 ? " was" : "s were", not_found == 1 ? "was" : "were",
                   not_found == 1 ? "it was" : "they were", not_found == 1 ? "its" : "their",
                   not_found == 1 ? "it is" : "they are");
        if (st.roots_found)
            printf("%lld backup root%s not where %s and %s found by %s disk or %s files (the log says where)\n",
                   (long long)st.roots_found, st.roots_found == 1 ? " was" : "s were", st.roots_found == 1 ? "it was" : "they were",
                   st.roots_found == 1 ? "was" : "were", st.roots_found == 1 ? "its" : "their", st.roots_found == 1 ? "its" : "their");
        if (st.roots_other_disk)
            printf("%lld backup root%s: another disk is there now than the one %s on, and may hold an older copy of %s.\n"
                   "Nothing was marked deleted or backed up. Plug in %s disk, or if the files are on this disk now, say so with\n"
                   "root-move and the same folder (roots shows which)\n",
                   (long long)st.roots_other_disk, PL(st.roots_other_disk), st.roots_other_disk == 1 ? "it was" : "they were",
                   st.roots_other_disk == 1 ? "it" : "them", st.roots_other_disk == 1 ? "its" : "their");
        if (st.roots_back)
            printf("%lld backup root%s in another folder before, and that folder is back: only one of the two is backed\n"
                   "up. With root-move, point each root at the one that is real, the old folder or where it is now (the log\n"
                   "says which)\n",
                   (long long)st.roots_back, st.roots_back == 1 ? " was" : "s were");
        if (st.roots_emptied)
            printf("%lld backup root%s a folder that does not hold %s files (emptied, or another folder with the same name)\n"
                   "and %s left as %s: say where %s with root-move, restore %s, or if %s files\n"
                   "really were deleted, scan again with --gone ROOT\n",
                   (long long)st.roots_emptied, st.roots_emptied == 1 ? " has" : "s have", st.roots_emptied == 1 ? "its" : "their",
                   st.roots_emptied == 1 ? "was" : "were", st.roots_emptied == 1 ? "it was" : "they were",
                   st.roots_emptied == 1 ? "it is" : "they are", st.roots_emptied == 1 ? "it" : "them",
                   st.roots_emptied == 1 ? "its" : "their");
        if (st.roots_waiting)
            printf("%lld backup root%s for %s disk to be plugged in\n", (long long)st.roots_waiting,
                   st.roots_waiting == 1 ? " waits" : "s wait", st.roots_waiting == 1 ? "its" : "their");
        say_behind(cat, 0, 20, stdout);
        say_lacks(cat, -1);
        /* While the file may still be in the trash: what a restore cannot
         * bring back as it was (critique 0.26.0, 19). */
        if (st.files_junk)
            printf(st.files_junk == 1 ? "%s that came with a change of many files at once and looks encrypted is gone from its folder: nothing was lost with it\n"
                                      : "%s that came with a change of many files at once and look encrypted are gone from their folders: nothing was\nlost with them\n",
                   count_of(st.files_junk, "file", "files"));
        if (st.change_over)
            printf(!st.change_rest ? "The change of many files at once is undone: no file is as it left it. The next backup goes ahead as always\n"
                                   : "The change of many files at once is undone, but for %s changed or deleted in the same days (named above): if\nthat was not you, your drives hold them as before. The next backup goes ahead as always\n",
                   count_of(st.change_rest, "file", "files"));
        st.files_deleted -= st.files_junk;
        if (st.files_deleted) {
            int one = st.files_deleted == 1;
            char drives[600];
            int unsure = st.deleted_no_good && gone_unsure(cat);
            deleted_words(&st, unsure, drives, sizeof(drives));
            /* Above a mass-change warning, no deleted-ack: they are part
             * of that change (critique 0.25.0, 14). */
            if (mass)
                printf("%lld file%s deleted from %s folder%s (%s); %s in the database and %s part of\n"
                       "the change below (deleted lists %s)\n",
                       (long long)st.files_deleted, one ? " was" : "s were", one ? "its" : "their", one ? "" : "s", drives,
                       one ? "it stays" : "they stay", one ? "is" : "are", one ? "it" : "them");
            else
                printf("%lld file%s deleted from %s folder%s (%s); %s in the database:\n"
                       "see %s with deleted, then keep %s (deleted-ack) or forget %s (deleted-forget)\n",
                       (long long)st.files_deleted, one ? " was" : "s were", one ? "its" : "their", one ? "" : "s", drives,
                       one ? "it stays" : "they stay", one ? "it" : "them", one ? "it" : "them", one ? "it" : "them");
            if (unsure) say_gone_places(cat, 0, st.deleted_no_good);
        }
        /* Still in their folders: a skip rule added since leaves them out
         * (critique 0.22.0, 26). */
        if (st.files_left_out_gone)
            printf("of those, a skip rule had left %s out of backups: what your drives hold of %s is as %s when that began\n",
                   count_of(st.files_left_out_gone, "file", "files"), st.files_left_out_gone == 1 ? "it" : "them",
                   st.files_left_out_gone == 1 ? "it was" : "they were");
        if (st.files_left_out)
            printf("%s now left out by a skip rule: still in %s folder%s, no longer backed up. The database keeps\n"
                   "%s with %s copies, and a restore brings %s back as %s now. See %s with deleted, then keep\n"
                   "%s (deleted-ack) or forget %s (deleted-forget)\n",
                   count_of(st.files_left_out, "file", "files"), st.files_left_out == 1 ? "its" : "their",
                   st.files_left_out == 1 ? "" : "s", st.files_left_out == 1 ? "it" : "them",
                   st.files_left_out == 1 ? "its" : "their", st.files_left_out == 1 ? "it" : "them",
                   st.files_left_out == 1 ? "it is" : "they are", st.files_left_out == 1 ? "it" : "them",
                   st.files_left_out == 1 ? "it" : "them", st.files_left_out == 1 ? "it" : "them");
        report_in_use(cat, st.files_in_use);
        if (mass) mass_warning(cat);
        if (st.files_online_only)
            printf("%lld file%s online-only (in the cloud, not on this PC) and %s left alone\n",
                   (long long)st.files_online_only, st.files_online_only == 1 ? " is" : "s are",
                   st.files_online_only == 1 ? "was" : "were");
        if (st.files_cloud_changed)
            printf("%lld of them changed in the cloud, so %s not backed up: set %s to\n"
                   "\"Always keep on this device\" and scan again\n", (long long)st.files_cloud_changed,
                   st.files_cloud_changed == 1 ? "its newest version is" : "their newest versions are",
                   st.files_cloud_changed == 1 ? "it" : "them");
        if (st.links_not_followed) {
            /* Only a folder can be a backup root (full pass 0.23.0, U59). */
            int64_t to_folders = 0;
            bd_list_links(cat, link_folder_cb, &to_folders);
            printf("%lld link%s outside your backup roots and %s not followed, so what %s to is not\n"
                   "backed up (the log says where each leads)%s\n", (long long)st.links_not_followed,
                   st.links_not_followed == 1 ? " leads" : "s lead", st.links_not_followed == 1 ? "was" : "were",
                   st.links_not_followed == 1 ? "it leads" : "they lead",
                   !to_folders ? ": to back up a file a link leads to, add the folder it is in as a backup root"
                   : to_folders == st.links_not_followed ? ": add it as a backup root"
                                                         : ": add a folder as a backup root, or for a file the folder it is in");
        }
        if (efs_plain)
            printf("%lld file%s encrypted by Windows, but %s copies on drives that are not encrypted would not be:\n"
                   "set %s folder%s to be encrypted with encrypt-folder\n",
                   (long long)efs_plain, efs_plain == 1 ? " is" : "s are", efs_plain == 1 ? "its" : "their",
                   efs_plain == 1 ? "its" : "their", efs_plain == 1 ? "" : "s");
        if (st.files_same_date) {
            int n = 0;
            char one[1400] = "";
            printf("%s changed, though %s size and date are as they were:\n", count_of(st.files_same_date, "file", "files"),
                   st.files_same_date == 1 ? "its" : "their");
            bd_list_same_date(cat, print_same_date, &n);
            if (n > 20) printf("  and %d more (the log names them)\n", n - 20);
            bd_list_same_date(cat, first_same_date, one);
            printf("Some programs keep a file's date when they change it (tag editors, encrypted containers). The next backup copies\n"
                   "%s as %s now, and the contents before stay as an earlier version. If you did not change %s,\n"
                   "the disk may be failing: versions lists both, and restore-version gets the earlier one back, as in\n"
                   "  brodalf-cli versions %s %s\n",
                   st.files_same_date == 1 ? "it" : "them", st.files_same_date == 1 ? "it is" : "they are",
                   st.files_same_date == 1 ? "it" : "them", sh_word(g_cat_path ? g_cat_path : "<database>"), one);
        }
        say_by_date(cat, st.files_by_date, stdout);
        if (listed) {
            printf("%lld file%s changed without %s size or modified time changing (a bit-rot scan found %s):\n"
                   "damage on this PC's disk, or a program that keeps a file's dates when it changes it?\n",
                   (long long)listed, PL(listed), listed == 1 ? "its" : "their", listed == 1 ? "it" : "them");
            bd_list_damaged(cat, print_damaged, &dc);
            if (dc.shown) {
                /* Only what a drive has comes back (critique 0.26.0, 61). */
                damaged_count n = {0, 0};
                bd_list_damaged(cat, damaged_count_cb, &n);
                puts("if a change is yours, scan again with --accept ROOT/PATH to back up that version;");
                if (n.with_copy) {
                    printf("if not, restore the good copy from a drive. Nothing is overwritten, so move the damaged\n"
                           "file%s aside first, then put the good cop%s back in %s place with:\n",
                           n.with_copy == 1 ? "" : "s", n.with_copy == 1 ? "y" : "ies", n.with_copy == 1 ? "its" : "their");
                    bd_list_damaged(cat, print_damaged_restore, cat);
                }
                if (n.none) {
                    printf("no drive has a good copy of %s: keep %s where %s:\n",
                           n.with_copy ? n.none == 1 ? "this one" : "these" : n.none == 1 ? "it" : "them",
                           n.none == 1 ? "it" : "them", n.none == 1 ? "it is" : "they are");
                    bd_list_damaged(cat, print_damaged_no_copy, NULL);
                }
            }
        }
        if (so.bitrot) {
            /* A file that cannot be read at all is the likeliest sign of a
             * failing disk, no reason to say all is well (critique
             * 0.26.0, 62). */
            damaged_count n = {0, 0};
            bd_list_bitrot_unread(cat, damaged_count_cb, &n);
            int64_t not_read = st.errors + st.files_in_use;
            if (!listed && !st.files_same_date && not_read)
                printf("no damaged files found in what could be read; %s not be read (named above)\n",
                       count_of(not_read, "file or folder could", "files or folders could"));
            else if (!listed && !st.files_same_date)
                puts("no damaged files found");
            if (n.with_copy) {
                printf("a file that could be read before and cannot now may mean that this PC's disk is failing. The drives\n"
                       "have a good copy of %s: to put %s back, move the file on this PC aside first, then run\n",
                       n.with_copy == 1 ? "this one" : "these", n.with_copy == 1 ? "it" : "each");
                bd_list_bitrot_unread(cat, print_damaged_restore, cat);
            }
            if (n.none) {
                puts("no drive has a good copy of:");
                bd_list_bitrot_unread(cat, print_damaged_no_copy, NULL);
            }
        }
    }
    /* --accept for a file that is not damaged does nothing: said (full
     * pass 0.23.0, U53). */
    for (int i = 3; i + 1 < argc; i++)
        if (strcmp(argv[i], "--accept") == 0 && !accepted_arg(&dc, argv[i + 1]))
            fprintf(msg_out(), "note: %s is not a damaged file (a bit-rot scan lists them), so --accept does nothing for "
                               "it: nothing was recorded\n", argv[i + 1]);
    /* Also 2: cloud files changed elsewhere and links not followed
     * leave files the scan could not bring in for backup. */
    if (st.errors || st.files_in_use || st.roots_missing - st.roots_waiting > 0 || st.roots_back || dc.shown || (so.bitrot && st.files_same_date) || st.files_cloud_changed ||
        st.links_not_followed || st.marks_lost)
        *problems = 1;
    return -1;
}

/* The most drives one backup takes, and the most bd_backup_many writes to
 * at once. */
#define BACKUP_DRIVES_MAX 64
#define BACKUP_AT_ONCE 16

/* The drives a backup of several leaves out, for its JSON: one value, an
 * array with an entry for every drive asked for, those left out with why
 * (critique 0.26.0, 48). A backup of one drive is that drive's result. */
static struct { char drive[256]; char why[400]; int64_t files_to_copy, held_changed, files_held; } g_left_drv[BACKUP_DRIVES_MAX * 2];
static int g_nleft_drv;

static void left_out_of_backup(const char *drive, const char *why, const bd_backup_preview_info *p)
{
    if (g_nleft_drv >= (int)(sizeof(g_left_drv) / sizeof(g_left_drv[0]))) return;
    snprintf(g_left_drv[g_nleft_drv].drive, sizeof(g_left_drv[0].drive), "%s", drive ? drive : "");
    snprintf(g_left_drv[g_nleft_drv].why, sizeof(g_left_drv[0].why), "%s", why ? why : "");
    g_left_drv[g_nleft_drv].files_to_copy = p ? p->files_to_copy : -1;
    g_left_drv[g_nleft_drv].held_changed = p && p->mass_change ? p->held_changed : -1;
    g_left_drv[g_nleft_drv].files_held = p ? p->files_held : 0;
    g_nleft_drv++;
}

static void left_out_json(void)
{
    for (int i = 0; i < g_nleft_drv; i++) {
        J_OBJ(NULL);
        j_str("drive", g_left_drv[i].drive);
        j_str("left_out", g_left_drv[i].why);
        if (g_left_drv[i].files_to_copy >= 0) j_int("files_to_copy", g_left_drv[i].files_to_copy);
        if (g_left_drv[i].held_changed >= 0) {
            j_int("files_held", g_left_drv[i].files_held);
            j_int("held_changed", g_left_drv[i].held_changed);
        }
        J_END();
    }
}

static int cmd_backup(bd_catalog *cat, int argc, char **argv, const char **pos, int npos, int *problems)
{
    int plugged = has_flag(argc, argv, "--plugged");
    bd_catalog_backup_follows(cat, 1);
    if (plugged && npos) return refuse(cat, "give the drives, or --plugged, not both");
    if (!plugged && npos < 1) { usage(); close_cat(cat); return 1; }
    /* Any number of drives, one after another (answer 86): with
     * --parallel, BACKUP_AT_ONCE at a time (full pass 0.23.0, U24). */
    if (npos > BACKUP_DRIVES_MAX) return refuse(cat, "back up to at most 64 drives in one run");
    int64_t ids[BACKUP_DRIVES_MAX];
    int n = 0;
    if (plugged) {
        n = connect_plugged(cat, ids, BACKUP_DRIVES_MAX);
        /* A drive that is there but wiped is not left out without a word
         * (fix check 0.26.0, 20). */
        doubt_ctx dc;
        drive_doubts(cat, 1, &dc);
        g_plug_wiped = dc.wiped;
        if (!n && g_plug_unidentified) {
            fail_kind("refused");
            close_cat(cat);
            return 2;
        }
        if (!n) return not_available(cat, "no backup drive of this database is plugged in, so nothing was backed up");
        if (g_plug_unidentified || g_plug_left_out) *problems = 1;
    } else {
        int missing = 0;
        for (int i = 0; i < npos; i++) {
            int64_t id;
            /* A drive named twice is backed up once and told once
             * (critique 0.25.0, 31). */
            int again = 0;
            for (int k = 0; k < i; k++)
                if (strcmp(pos[k], pos[i]) == 0) again = 1;
            if (again) continue;
            bd_status cs = connect_target(cat, pos[i], &id);
            if (cs == BD_ERR_NOT_FOUND && npos > 1 && g_target_kind != TARGET_NO_SUCH_NAME) {
                /* The others are still backed up. */
                char what[sizeof(g_target_what)];
                drop_nothing_done(g_target_what, what, sizeof(what));
                if (g_target_kind) fprintf(stderr, "brodalf: %s; left out of this backup\n", what);
                else
                    fprintf(stderr, "brodalf: %s: not backed up%s\n", bd_catalog_error(cat),
                            g_target_damaged ? " (set it up again: brodalf-cli drive ... --same NAME)" : " (is the drive plugged in?)");
                missing++;
                left_out_of_backup(pos[i], "not plugged in", NULL);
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

    /* --scan: scan first, then back up what it found (UX review 0.19.0, 8). */
    if (has_flag(argc, argv, "--scan")) {
        if (g_json) J_OBJ(NULL);
        int rs = scan_report(cat, argc, argv, problems, "scan");
        if (rs >= 0) return rs;
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        if (g_json) g_jkey = "backup";
        else fputs("\n", stdout);
        g_scanned_now = 1;
    }

    /* The passphrase: an encrypted drive needs it, and folders set to be
     * encrypted do on any drive. Without it (none at hand, or wrong), the
     * encrypted drives are left out and the rest is backed up. */
    static bd_backup_preview_info pv[BACKUP_DRIVES_MAX];
    for (int i = 0; i < n; i++)
        if (bd_backup_preview(cat, ids[i], 0, &pv[i]) != BD_OK) return die(cat, "cannot work out what the backup copies");
    /* --plugged: a drive where none of the files to copy fits is left out,
     * named, as a backup to every drive in the window leaves it out (README,
     * 0.23.0); a problem only while a file is short of the copies you want
     * (critique 0.25.0, 35). Not when it is the only drive. */
    int left_full = 0; /* drives left out so */
    if (plugged && n > 1) {
        int kept = 0, full = 0;
        for (int i = 0; i < n; i++) {
            const bd_backup_preview_info *p = &pv[i];
            if (!pv[i].refused_why && !media_is_place(cat, ids[i]) && p->files_to_copy > 0 &&
                (p->nothing_fits || p->no_file_fits || p->files_wont_fit >= p->files_to_copy)) {
                full++;
                continue;
            }
            kept++;
        }
        if (full && kept) {
            left_full = full;
            kept = 0;
            for (int i = 0; i < n; i++) {
                const bd_backup_preview_info *p = &pv[i];
                if (!pv[i].refused_why && !media_is_place(cat, ids[i]) && p->files_to_copy > 0 &&
                    (p->nothing_fits || p->no_file_fits || p->files_wont_fit >= p->files_to_copy)) {
                    if (!g_json)
                        fprintf(msg_out(), CATF("\"%s\" is left out: %s on it (brodalf-cli preview "
                                                "<database> %s says why)\n"),
                                label_of(cat, ids[i]), none_fit_words(p->files_to_copy), sh_word(label_of(cat, ids[i])));
                    left_out_of_backup(label_of(cat, ids[i]), "no file fits", p);
                    continue;
                }
                ids[kept] = ids[i];
                pv[kept++] = pv[i];
            }
            n = kept;
        }
    }
    /* A drive a backup refuses (failed drive test, test data waiting, lost
     * or broken) is left out, named, and the others are backed up: exit 2,
     * as for any drive left out (critique 0.23.0, U114). */
    {
        int kept = 0, refused = 0;
        for (int i = 0; i < n; i++) {
            /* A lost or broken one keeps its own refusal, with how to
             * say it turned up again. */
            if (pv[i].refused_why && !pv[i].refused_lost) {
                fprintf(stderr, "brodalf: \"%s\" %s, so nothing is backed up to it\n", label_of(cat, ids[i]), pv[i].refused_why);
                left_out_of_backup(label_of(cat, ids[i]), pv[i].refused_why, NULL);
                refused++;
                continue;
            }
            ids[kept] = ids[i];
            pv[kept++] = pv[i];
        }
        if (refused) {
            *problems = 1;
            if (!kept) {
                fail_kind("refused");
                set_cat(NULL);
                close_cat(cat);
                return 2;
            }
            n = kept;
        }
    }
    if (bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat)) {
        int encrypted = 0, waiting = 0;
        for (int i = 0; i < n; i++) {
            if (media_encrypted(cat, ids[i])) encrypted = 1;
            else if (pv[i].files_need_passphrase) waiting = 1;
        }
        /* One exit code for each (UX review 0.19.0, 21): a wrong passphrase
         * is a mistake, exit 1, and nothing is backed up; with none at hand
         * (a scheduled task), what needs it waits and the rest is backed
         * up: exit 2, even when that leaves nothing. */
        int at_hand = secret_at_hand();
        if (!at_hand && (encrypted || waiting)) say_key_env();
        if (at_hand && (encrypted || waiting)) {
            g_unlock_tail = ", so nothing was backed up";
            int r = ensure_unlocked(cat);
            g_unlock_tail = NULL;
            if (r != 0) {
                set_cat(NULL);
                close_cat(cat);
                return 1;
            } /* before the stale copy goes there (U99) */
            for (int i = 0; i < n; i++) bd_backup_preview(cat, ids[i], 0, &pv[i]);
        } else if (encrypted) {
            int kept = 0;
            for (int i = 0; i < n; i++) {
                if (media_encrypted(cat, ids[i])) {
                    fprintf(stderr, "brodalf: \"%s\" is encrypted and needs the passphrase, so it was not backed up\n",
                            label_of(cat, ids[i]));
                    left_out_of_backup(label_of(cat, ids[i]), "needs the passphrase", NULL);
                    continue;
                }
                ids[kept] = ids[i];
                pv[kept++] = pv[i];
            }
            *problems = 1;
            if (!kept) {
                fprintf(stderr, "brodalf: nothing was backed up: set BRODALF_PASSPHRASE (or BRODALF_RECOVERY_KEY with\n"
                                "--recovery-key) for a script or scheduled task, or run it in a terminal\n");
                if (g_json) {
                    J_OBJ(NULL);
                    j_str("left_out", "needs the passphrase");
                    J_ARR("drives");
                    for (int i = 0; i < n; i++) {
                        j_key(NULL);
                        j_text(label_of(cat, ids[i]));
                    }
                    J_END_ARR();
                    J_END();
                }
                set_cat(NULL);
                close_cat(cat);
                return 2;
            }
            n = kept;
        }
    }

    /* Many files changed at once is what ransomware looks like: nothing is
     * copied until the user says so. */
    if (has_flag(argc, argv, "--accept-changes")) {
        /* The user expected it: the change is no longer held back. Said
         * once, with the way back should it turn out unwanted (U28). */
        int mass = 0;
        for (int i = 0; i < n; i++)
            if (pv[i].mass_change && !mass++ && bd_mass_change_hold(cat) != BD_OK) return die(cat, "cannot record that the change is expected");
        for (int i = 0; i < n; i++)
            if (pv[i].mass_change && bd_mass_change_hold_drive(cat, ids[i]) != BD_OK) return die(cat, "cannot record that the change is expected");
        if (mass) {
            bd_mass_past mp;
            int np = 0;
            if (bd_mass_change_accept(cat) != BD_OK) return die(cat, "cannot record that the change is expected");
            if (!g_json && bd_list_mass_past(cat, 0, NULL, &mp, 1, &np) == BD_OK && np && mp.files_back) {
                fprintf(msg_out(), "backing up the change, as you said. Should you find you did not mean\n"
                                   "the change, this brings back the files it hit as they were before it, and all others as they\n"
                                   "were last, from the drives that hold those versions:\n");
                say_way_back(msg_out(), cat, 0, NULL, &mp, 0);
            }
        }
    } else {
        int changed = 0;
        for (int i = 0; i < n; i++) changed += pv[i].mass_change != 0;
        /* Remembered until the user accepts it (U162): the drives it did
         * not trip for, which hold none of the changed files, would take
         * them in as new files, and then they would count as backed up. */
        if (changed) {
            if (bd_mass_change_hold(cat) != BD_OK) return die(cat, "cannot remember the files changed at once");
            for (int i = 0; i < n; i++)
                if (!pv[i].mass_change && bd_backup_preview(cat, ids[i], 0, &pv[i]) != BD_OK)
                    return die(cat, "cannot work out what the backup copies");
            changed = 0;
            for (int i = 0; i < n; i++) changed += pv[i].mass_change != 0;
        }
        /* Every drive held back is "nothing was backed up" (exit 5), even
         * when an extra place would take a starred file (U107). */
        int drives = 0, drives_changed = 0;
        for (int i = 0; i < n; i++)
            if (!media_is_place(cat, ids[i])) {
                drives++;
                drives_changed += pv[i].mass_change != 0;
            }
        if (drives && drives_changed == drives) changed = n;
        /* A change large on a refused drive only is remembered too, once
         * the drives that go ahead are known (critique 0.25.0, 7): they
         * take it in this time, as said, and it still stops that drive and
         * is listed and undone (changed, restore --changed) until accepted. */
        for (int i = 0; i < n && changed; i++)
            if (pv[i].mass_change && bd_mass_change_hold_drive(cat, ids[i]) != BD_OK)
                return die(cat, "cannot remember the files changed at once");
        /* With several drives, only those it trips for are left out, each
         * said with why; the others are backed up (critique 0.21.0, 6). */
        if (changed && changed < n) {
            int warned = g_mass_said, kept = 0;
            for (int i = 0; i < n; i++) {
                if (!pv[i].mass_change) {
                    ids[kept] = ids[i];
                    pv[kept++] = pv[i];
                    continue;
                }
                left_out_of_backup(label_of(cat, ids[i]), "many files changed at once", &pv[i]);
                if (!g_json && !warned) {
                    print_preview(NULL, label_of(cat, ids[i]), &pv[i]);
                    warned = 1;
                }
                if (!g_json)
                    fprintf(stderr, "brodalf: \"%s\" was not backed up: %lld of the %lld files it holds have contents no drive\n"
                                    "holds yet or are gone from their folder. Look at them (brodalf-cli changed %s \"%s\");\n"
                                    "if you expected the change, back up to it with --accept-changes. The other drives are\n"
                                    "backed up\n",
                            label_of(cat, ids[i]), (long long)pv[i].held_changed, (long long)pv[i].files_held,
                            CATT("<database>"), label_of(cat, ids[i]));
            }
            n = kept;
            *problems = 1;
        } else if (changed) {
            if (g_json) { J_OBJ(NULL); j_str("refused", "many files changed at once"); J_ARR("drives"); }
            /* The warning once (UX review 0.20.0, 11): the scan just before
             * said it, or the first drive's preview says it. */
            int warned = g_mass_said;
            for (int i = 0; i < n; i++)
                if (pv[i].mass_change && (g_json || !warned)) {
                    print_preview(NULL, label_of(cat, ids[i]), &pv[i]);
                    warned = 1;
                }
            if (g_json) { J_END_ARR(); J_END(); }
            int64_t chg = 0, del = 0;
            for (int i = 0; i < n; i++)
                if (pv[i].mass_change && pv[i].held_changed > chg) {
                    chg = pv[i].held_changed;
                    del = pv[i].held_deleted;
                }
            /* Accepting takes in the deletions, for every drive (critique
             * 0.26.0, 11; U63). */
            if (del * 2 > chg)
                fprintf(stderr, "brodalf: many files changed or were deleted since their last backup, so nothing was backed up. Most\n"
                                "of them are gone from their folder: if you deleted them yourself, run the backup again with\n"
                                "--accept-changes, or mark them as seen with deleted-ack (deleted lists them)\n");
            else
                fprintf(stderr, "brodalf: many files changed since their last backup, so nothing was backed up. If you expected the\n"
                                "change, run the backup again with --accept-changes to back them up\n");
            fail_kind("many_files_changed");
            /* What bd_mass_change_hold remembered. */
            bd_catalog_save(cat);
            set_cat(NULL);
            close_cat(cat);
            return 5;
        }
    }
    /* The roots that were scanned: with one that never was, there is still
     * something to back up (critique 0.26.0, 8). */
    g_last_scan_ms = pv[0].scanned_ms;
    if (!g_json) {
        const char *old = scan_old_words(g_last_scan_ms);
        if (g_last_scan_ms <= 0 && !pv[0].roots_left_out)
            fprintf(msg_out(), "the folders have not been scanned yet, so there is nothing to back up: scan first\n");
        else if (old)
            fprintf(msg_out(), "the last scan is %s: this backs up what it found; files changed since are\n"
                               "backed up once a scan finds them (scan first)\n", old);
    }
    int bad_roots = 0;
    bd_list_roots_left_out(cat, 0, left_out_problem, &bad_roots, NULL);
    if (bad_roots) *problems = 1;

    static bd_backup_stats bs[BACKUP_DRIVES_MAX];
    memset(bs, 0, sizeof(bs));
    int named = n > 1 || plugged;
    shadow_state sh = {has_flag(argc, argv, "--shadow-copy"), 0, NULL};
    if (n == 1) {
        snprintf(g_progress_drive, sizeof(g_progress_drive), "\"%s\"", label_of(cat, ids[0]));
        bd_status s = backup_one(cat, ids[0], &sh, &bs[0]);
        g_progress_drive[0] = '\0';
        shadow_done(cat, &sh);
        if (s == BD_ERR_CANCELLED) {
            /* What it copied is on the drive: so is the catalog that knows it. */
            bd_catalog_copy_to_media(cat, ids[0]);
            say_backup_stopped(cat, ids, 1, bs, pv);
            return stopped(cat, "backup");
        }
        if (s == BD_ERR_DRIVE_GONE) return backup_gone(cat, ids[0], &bs[0], pv[0].files_to_copy);
        if (s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) return backup_refused(cat, ids, n);
        if (s != BD_OK) return die_backup(cat);
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        if (g_json && g_nleft_drv) J_ARR(NULL);
        print_backup_result(cat, named || g_nleft_drv ? label_of(cat, ids[0]) : NULL, ids[0], &bs[0]);
        if (g_json && g_nleft_drv) {
            left_out_json();
            J_END_ARR();
        }
        if (g_backup_doubt || backup_problems(&bs[0]) || no_room_problem(cat, bs, 1, left_full)) *problems = 1;
        return bs[0].mass_change ? changed_meanwhile(cat) : -1;
    }
    /* Several drives: all at once, or one after another. */
    if (has_flag(argc, argv, "--parallel") || bd_option_get(cat, "parallel_copies") == 1) {
        /* bd_backup_many takes BACKUP_AT_ONCE drives: more go in turns of
         * that many, each turn saved (U24). A drive gone in one turn
         * leaves the next turns to go on, as within a turn. */
        bd_status s = BD_OK;
        int any_gone = 0, started = 0;
        for (int at = 0; at < n && s == BD_OK; at += BACKUP_AT_ONCE) {
            int m = n - at < BACKUP_AT_ONCE ? n - at : BACKUP_AT_ONCE;
            started = at + m;
            snprintf(g_progress_drive, sizeof(g_progress_drive), "%d drives at once", m);
            s = bd_backup_many(cat, ids + at, m, 0, bs + at, log_line, NULL);
            g_progress_drive[0] = '\0';
            if (s == BD_OK) s = backup_many_retry(cat, ids + at, m, &sh, bs + at);
            if (s == BD_ERR_DRIVE_GONE) {
                any_gone = 1;
                s = BD_OK;
            }
            int held = 0;
            for (int i = at; i < started; i++) held |= bs[i].mass_change;
            if (held && s == BD_OK) { /* no other drive while that is open */
                for (int i = started; i < n; i++) left_out_of_backup(label_of(cat, ids[i]), "many files changed while the backup ran", NULL);
                n = started;
            }
            if (s == BD_OK && at + m < n && bd_catalog_save(cat) != BD_OK) {
                shadow_done(cat, &sh);
                return die_save(cat);
            }
        }
        if (s == BD_OK && any_gone) s = BD_ERR_DRIVE_GONE;
        shadow_done(cat, &sh);
        if (s == BD_ERR_CANCELLED) {
            for (int i = 0; i < started; i++) bd_catalog_copy_to_media(cat, ids[i]);
            say_backup_stopped(cat, ids, n, bs, pv);
            return stopped(cat, "backup");
        }
        if (s == BD_ERR_DRIVE_GONE) {
            /* The backup went on to the others: what each got, once saved.
             * Exit 2 when one of them was backed up, 4 when all went away. */
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            int stayed = 0;
            for (int i = 0; i < n; i++) stayed += bs[i].went == BD_DRIVE_THERE;
            if (g_json && stayed) J_ARR(NULL);
            for (int i = 0; i < n; i++)
                if (bs[i].went == BD_DRIVE_THERE) print_backup_result(cat, label_of(cat, ids[i]), ids[i], &bs[i]);
            for (int i = 0; i < n; i++)
                if (bs[i].went != BD_DRIVE_THERE) {
                    /* "went on" only when it went with files still to copy
                     * (critique 0.23.0, U78). */
                    say_went_away(cat, ids[i], &bs[i], pv[i].files_to_copy,
                                  stayed && bs[i].files_copied < pv[i].files_to_copy);
                    if (g_json && stayed) {
                        J_OBJ(NULL);
                        j_str("drive", label_of(cat, ids[i]));
                        j_bool("went_away", 1);
                        j_int("files_copied", bs[i].files_copied);
                        j_int("files_to_copy", pv[i].files_to_copy);
                        J_END();
                    }
                }
            if (g_json && stayed) {
                left_out_json();
                J_END_ARR();
            }
            if (stayed) {
                *problems = 1;
                return -1;
            }
            fail_kind("drive_gone");
            set_cat(NULL);
            forget_cut(cat);
            close_cat(cat);
            return 4;
        }
        if (s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) return backup_refused(cat, ids, n);
        if (s != BD_OK) return die_backup(cat);
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        if (g_json) J_ARR(NULL);
        for (int i = 0; i < n; i++) {
            print_backup_result(cat, label_of(cat, ids[i]), ids[i], &bs[i]);
            if (g_backup_doubt || backup_problems(&bs[i])) *problems = 1;
        }
        if (no_room_problem(cat, bs, n, left_full)) *problems = 1;
        if (g_json) {
            left_out_json();
            J_END_ARR();
        }
        for (int i = 0; i < n; i++) if (bs[i].mass_change) return changed_meanwhile(cat);
        return -1;
    }
    int gone = 0, held = 0;
    if (g_json) J_ARR(NULL);
    for (int i = 0; i < n; i++) {
        snprintf(g_progress_drive, sizeof(g_progress_drive), "\"%s\" (%d of %d)", label_of(cat, ids[i]), i + 1, n);
        if (n > 1) snprintf(g_log_drive, sizeof(g_log_drive), "%s", label_of(cat, ids[i]));
        bd_status s = backup_one(cat, ids[i], &sh, &bs[i]);
        g_progress_drive[0] = '\0';
        g_log_drive[0] = '\0';
        if (s == BD_ERR_CANCELLED) {
            shadow_done(cat, &sh);
            bd_catalog_copy_to_media(cat, ids[i]);
            if (g_json) J_END_ARR();
            /* The drives after it were not started. */
            for (int k = i + 1; k < n; k++) memset(&bs[k], 0, sizeof(bs[k]));
            say_backup_stopped(cat, ids, n, bs, pv);
            return stopped(cat, "backup");
        }
        if (s == BD_ERR_DRIVE_GONE) {
            /* That drive only: the next ones are still backed up. */
            say_went_away(cat, ids[i], &bs[i], pv[i].files_to_copy, i < n - 1);
            gone++;
            if (g_json) {
                J_OBJ(NULL);
                j_str("drive", label_of(cat, ids[i]));
                j_bool("went_away", 1);
                j_int("files_copied", bs[i].files_copied);
                j_int("files_to_copy", pv[i].files_to_copy);
                J_END();
            }
            continue;
        }
        if (s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) {
            /* That drive only: the next ones are still backed up. */
            clear_progress();
            fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
            bd_applog("%s", bd_catalog_error(cat));
            left_out_of_backup(label_of(cat, ids[i]), bd_catalog_error(cat), NULL);
            *problems = 1;
            continue;
        }
        if (s != BD_OK) {
            shadow_done(cat, &sh);
            if (g_json) J_END_ARR();
            return die_backup(cat);
        }
        if (bd_catalog_save(cat) != BD_OK) {
            shadow_done(cat, &sh);
            if (g_json) J_END_ARR();
            return die_save(cat);
        }
        g_drives_to_come = n - 1 - i;
        print_backup_result(cat, label_of(cat, ids[i]), ids[i], &bs[i]);
        g_drives_to_come = 0;
        if (g_backup_doubt || backup_problems(&bs[i])) *problems = 1;
        if (!bs[i].mass_change) continue;
        held = 1; /* no other drive while that is open */
        for (int k = i + 1; k < n; k++) {
            if (!g_json) printf("%s: not backed up, as many files changed while the backup ran\n", label_of(cat, ids[k]));
            left_out_of_backup(label_of(cat, ids[k]), "many files changed while the backup ran", NULL);
        }
        break;
    }
    if (no_room_problem(cat, bs, n, left_full)) *problems = 1;
    shadow_done(cat, &sh);
    if (g_json) {
        left_out_json();
        J_END_ARR();
    }
    if (gone) {
        /* A drive went away during its backup: what was copied is kept.
         * Exit 2 when another drive was backed up, 4 when none was. */
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        if (gone < n) {
            *problems = 1;
            return -1;
        }
        fail_kind("drive_gone");
        set_cat(NULL);
        forget_cut(cat);
        close_cat(cat);
        return 4;
    }
    return held ? changed_meanwhile(cat) : -1;
}

/* A command that only looks: the database is opened to read, beside others
 * that read and also where nothing can be written, and nothing it notes
 * (a drive's free space, say) is kept. */
static int only_reads(const char *cmd, int argc, char **argv, int npos)
{
    static const char *const always[] = {
        "at-risk", "changed", "deleted", "drives", "encrypted-folders", "export", "largest", "need", "old-versions", "pending", "places",
        "preview", "restore-plan", "roots", "search", "sets", "sources", "stars", "status", "tree", "versions"};
    for (size_t i = 0; i < sizeof(always) / sizeof(always[0]); i++)
        if (strcmp(cmd, always[i]) == 0) return 1;
    if (strcmp(cmd, "option") == 0 || strcmp(cmd, "compress") == 0 || strcmp(cmd, "drive-test") == 0) return npos < 2;
    if (strcmp(cmd, "target") == 0) return npos < 1;
    if (strcmp(cmd, "leftovers") == 0) return !has_flag(argc, argv, "--remove");
    if (strcmp(cmd, "skip") == 0) return !opt(argc, argv, "--add") && !opt(argc, argv, "--set") && !has_flag(argc, argv, "--reset");
    return 0;
}

/* Of those, the ones that count copies and do not look at the drives plugged
 * in on their own. */
static int looks_at_copies(const char *cmd)
{
    static const char *const those[] = {"changed", "drive-lost", "export", "largest", "old-versions", "places", "preview", "search", "stars", "tree", "versions"};
    for (size_t i = 0; i < sizeof(those) / sizeof(those[0]); i++)
        if (strcmp(cmd, those[i]) == 0) return 1;
    return 0;
}

static int run(int argc, char **argv)
{
    int rc_drv = 0; /* connect_drives, connect_reading: the exit code when a --drive cannot be used */
    g_json = has_flag(argc, argv, "--json");
    /* The command, then the database: the first two arguments that are not
     * options. Options may come anywhere, before them too, and --help or -h
     * anywhere shows the command's help (UX review 0.19.0, 22). */
    int ci = 0, di = 0, help = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (option_takes_value(a)) { i++; continue; }
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) { help = 1; continue; }
        if (is_option_arg(a) && !(i == 1 && strcmp(a, "--version") == 0)) continue;
        if (!ci) ci = i;
        else if (!di) di = i;
    }
    const char *word = ci ? argv[ci] : NULL;
    /* A mistyped option with no command: refused as with one (critique
     * 0.26.0, 74). */
    for (int i = 1; !word && i < argc; i++) {
        static const char *const alone[] = {"--version", "--help"};
        if (!is_option_arg(argv[i]) || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) continue;
        const char *guess = nearest(argv[i], alone, 2);
        if (option_known_anywhere(argv[i]))
            fprintf(stderr, "brodalf: %s goes with a command; brodalf-cli help lists them\n", argv[i]);
        else
            fprintf(stderr, "brodalf: there is no option %s%s%s%s; brodalf-cli help lists the commands\n", argv[i],
                    guess ? " (did you mean " : "", guess ? guess : "", guess ? "?)" : "");
        return 1;
    }
    if (!word) {
        if (help) {
            fputs(g_usage_text, stdout);
            return 0;
        }
        /* Nothing asked: the few commands most people need, not every one
         * (UX review 0.20.0, 12). */
        fputs("brodalf-cli: backs up folders to drives you plug in, and gets them back.\n"
              "\n"
              "  brodalf-cli new <database> <folder>...      start: a database, and the folders to back up\n"
              "  brodalf-cli drive <database> <drive folder> <name>\n"
              "                                              set up a drive to back up to\n"
              "  brodalf-cli backup <database> <drive> --scan\n"
              "                                              look for changes, then copy them to the drive\n"
              "  brodalf-cli need <database>                 which files are short of copies, and which drive helps\n"
              "  brodalf-cli search <database> <words>       find a file and where its copies are\n"
              "  brodalf-cli restore <database> <folder>     get files back from the drives\n"
              "\n"
              "brodalf-cli help lists every command; brodalf-cli help <command> explains one.\n", stdout);
        return 0;
    }
    /* Help and the version: on stdout, done (exit 0). */
    if (strcmp(word, "help") == 0) {
        /* Each command named, one after another. */
        int told = 0;
        for (int i = di; di && i < argc; i++) {
            const char *about = argv[i];
            if (is_option_arg(about)) continue;
            if (command_known(about) && command_help(stdout, about)) { told = 1; continue; }
            const char *guess = command_near(about);
            fprintf(stderr, "brodalf: there is no command \"%s\"%s%s%s; brodalf-cli help lists them\n", about,
                    guess ? " (did you mean \"" : "", guess ? guess : "", guess ? "\"?)" : "");
            return 1;
        }
        if (told) return 0;
        fputs(g_usage_text, stdout);
        return 0;
    }
    if (strcmp(word, "--version") == 0 || strcmp(word, "version") == 0) {
        if (g_json) printf("{\"version\": \"%s\"}\n", bd_version());
        else printf("brodalf-cli %s\n", bd_version());
        return 0;
    }
    /* A command that does not exist is said before anything is opened. */
    if (!command_known(word)) {
        const char *guess = command_near(word);
        fprintf(stderr, "brodalf: there is no command \"%s\"%s%s%s; brodalf-cli help lists them\n", word,
                guess ? " (did you mean \"" : "", guess ? guess : "", guess ? "\"?)" : "");
        return 1;
    }
    if (help) {
        if (!command_help(stdout, word)) fputs(g_usage_text, stdout);
        return 0;
    }
    g_cmd = word;
    if (!di) {
        fprintf(stderr, "brodalf: %s needs more than that. It takes:\n", word);
        command_help(stderr, word);
        return 1;
    }
    /* In order from here on: the command, the database, the rest as given. */
    {
        static char **ordered;
        ordered = calloc((size_t)argc + 1, sizeof(char *));
        if (!ordered) return 1;
        int n = 0;
        ordered[n++] = argv[0];
        ordered[n++] = argv[ci];
        ordered[n++] = argv[di];
        for (int i = 1; i < argc; i++)
            if (i != ci && i != di) ordered[n++] = argv[i];
        argv = ordered;
    }
    /* Refusals name the command as it was typed (full pass 0.23.0, U48). */
    g_cmd = argv[1];
    if (strcmp(argv[1], "encrypt-database") == 0) argv[1] = "encrypt-catalog"; /* the same command */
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
#ifdef _WIN32
    if (quote_in_path(argc, argv)) return 1;
#endif
    if (!options_known(argc, argv)) return 1;
#ifndef _WIN32
    /* Shadow copies are Windows' own (critique 0.22.0, 29). */
    if (has_flag(argc, argv, "--shadow-copy"))
        fprintf(msg_out(), "note: --shadow-copy works only on Windows; here it is left out, and files in use are read as they are\n");
#endif
    g_recovery = has_flag(argc, argv, "--recovery-key");
    /* Set before the database file is opened: an encrypted file is unlocked
     * there, and passphrase does not tell the user to run passphrase (U48). */
    g_setting_passphrase = strcmp(cmd, "passphrase") == 0;

    if (strcmp(cmd, "recover") == 0) return cmd_recover(argc, argv);
    /* What a command needs after the catalog is checked before the catalog
     * is opened, so a mistake is said before any passphrase is asked for
     * (UX review 0.19.0, 5). Each command checks the rest itself. */
    {
        static const struct { const char *cmd; int min; } need[] = {
            {"root-stop", 1}, {"root-resume", 1}, {"root-move", 2}, {"search", 1}, {"drive-lost", 2},
            {"drive-found", 1}, {"encrypt-catalog", 1}, {"drive-test", 1}, {"compress", 1},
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
            on_off_because(pos[0], "the database", NULL);
            return 1;
        }
        if (extra_words(cmd, pos, npos)) return 1;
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

    /* A file to write in a folder that is not there is the person's
     * mistake, said as such, not a fault with a report (full pass 0.23.0,
     * U52). */
    {
        const char *file = strcmp(cmd, "new") == 0                                ? path
                           : (strcmp(cmd, "sheet") == 0 || strcmp(cmd, "export") == 0) && npos > 0 ? pos[0]
                           : strcmp(cmd, "recovery-key") == 0                     ? opt(argc, argv, "--sheet")
                                                                                  : NULL;
        if (file && !*file) return refuse(NULL, strcmp(cmd, "new") == 0 ? "give the new database a file name; nothing was made"
                                                : strcmp(cmd, "recovery-key") == 0
                                                    ? "--sheet needs a file name; no recovery key was made, and one there still works"
                                                    : "give a file name; nothing was written");
        if (file && strcmp(cmd, "new") == 0 && bd_path_leads_to_drive_copy(file)) {
            char m[4600];
            snprintf(m, sizeof(m), "%s is in a backup drive's BRODALF folder, among the database copies, or is named like one: the "
                                   "next recover would take it for a copy. Give the new database a place on this computer. "
                                   "Nothing was made", file);
            return refuse(NULL, m);
        }
        char top[1024];
        if (file && parent_missing(file) && bd_disk_gone(file, top, sizeof(top))) {
            char m[1400];
            snprintf(m, sizeof(m), "%s is not there now: plug in the disk (or connect the share), or give a file on one that is "
                                   "there; nothing was %s", top, strcmp(cmd, "new") == 0 ? "made" : "written");
            return not_available(NULL, m);
        }
        if (file && parent_missing(file)) {
            char m[1400];
            snprintf(m, sizeof(m), "the folder %s is not there: make it first, or give a file in a folder that is there; "
                                   "nothing was %s", g_parent, strcmp(cmd, "new") == 0 ? "made" : "written");
            return refuse(NULL, m);
        }
    }

    if (strcmp(cmd, "new") == 0) {
        bd_status cs = bd_catalog_create(path, &cat);
        if (cs == BD_ERR_EXISTS && npos > 0) {
            /* A new cut short after its first save leaves a database with
             * no folder in it: said, with the step that finishes it
             * (critique 0.23.0, U222). */
            bd_catalog *was = NULL;
            int roots = -1;
            if (!bd_catalog_file_needs_passphrase(path) && bd_catalog_open_read(path, NULL, 0, &was) == BD_OK) {
                roots = 0;
                bd_list_source_rows(was, count_source_cb, &roots);
                bd_catalog_close(was);
            }
            if (roots == 0) {
                char m[1600];
                snprintf(m, sizeof(m), "%s is already there, with no folder to back up in it (a new database cut short?). "
                                       "Add the folders to it:  brodalf-cli add \"%s\" <folder>...",
                         path, path);
                return refuse(NULL, m);
            }
        }
        if (cs == BD_ERR_EXISTS) {
            /* Said, not an empty reason: opening the file to look clears the
             * error (critique 0.25.0, 36). Nothing was changed. */
            char m[1600];
            snprintf(m, sizeof(m), "%s is already there, so nothing was made or changed. To back up more folders with it:  "
                                   "brodalf-cli add %s <folder>...  or give new the name of a file that is not there yet",
                     path, sh_word(path));
            return refuse(NULL, m);
        }
        if (cs != BD_OK) return fail(NULL, cs, "cannot create database");
        tell_catalog_needs_check(path);
        int rc = add_roots(cat, pos, npos, has_flag(argc, argv, "--take-in"));
        if (rc) {
            /* The catalog was made for those folders: gone with them, so
             * the same command, put right, can make it (UX review D).
             * add_roots has let it go already. */
            if (bd_catalog_remove_empty(path) == BD_OK) fprintf(stderr, "No database was made.\n");
            return rc;
        }
        if (bd_catalog_save(cat) != BD_OK) {
            /* The folders are not in it: an empty database, gone again,
             * so the same command can make it (critique 0.23.0, U209). */
            free(g_added_said);
            g_added_said = NULL;
            char why[1200];
            snprintf(why, sizeof(why), "%s", bd_catalog_error(cat));
            int disk = bd_catalog_failed_on_disk(cat);
            close_cat(cat);
            cat = NULL;
            int gone = bd_catalog_remove_empty(path) == BD_OK;
            clear_progress();
            fail_kind(disk ? "refused" : "failed");
            fprintf(stderr, "brodalf: cannot save the database with the folders to back up: %s\n%s", why,
                    gone ? "No database was made.\n" : "");
            return 1;
        }
        say_added();
        /* On a backup drive the database is lost with the drive: said, as
         * the window app asks (critique 0.23.0, U12). */
        char *on_drive = bd_backup_drive_holding(path);
        if (on_drive)
            fprintf(stderr, "brodalf: warning: %s is a BRODALF backup drive. A database kept there is lost with the drive, and it\n"
                            "cannot be opened while the drive is not plugged in. Keep it on this computer instead: every backup\n"
                            "puts a copy of the database on the drive anyway\n", on_drive);
        free(on_drive);
        if (g_json) { J_OBJ(NULL); j_str("catalog", path); j_str("id", bd_catalog_uuid(cat)); J_END(); }
        else {
            /* The next step as a command to paste (critique 0.21.0, 35). */
            printf("created %s (database %s)\n", path, bd_catalog_uuid(cat));
            puts(npos ? CATT("scan it next:  brodalf-cli scan <database>")
                      : CATT("add folders to back up next:  brodalf-cli add <database> <folder>..."));
        }
        close_cat(cat);
        return 0;
    }

    /* A catalog's copy on a backup drive: opening it would save over it,
     * and nothing on a drive is ever changed. */
    if (bd_path_leads_to_drive_copy(path))
        return refuse(NULL, "that is a copy of a database on a backup drive, and opening it would change it. To start\n"
                            "again from it, recover it to a new database:  brodalf-cli recover <that file> <new database>");
    /* The database given after something else (a drive's name): said so,
     * with the command as it should be (critique 0.22.0, 21). */
    if (!path_exists(path) || is_folder(path)) {
        const char *db = NULL;
        for (int i = 3; i < argc && !db; i++) {
            if (option_takes_value(argv[i])) { i++; continue; }
            size_t len = strlen(argv[i]);
            if (!is_option_arg(argv[i]) && len > 8 && strcmp(argv[i] + len - 8, ".brodalf") == 0 && path_exists(argv[i]) &&
                !is_folder(argv[i]))
                db = argv[i];
        }
        if (db) {
            char fixed[2000];
            size_t o = (size_t)snprintf(fixed, sizeof(fixed), "brodalf-cli %s %s%s%s", cmd, strchr(db, ' ') ? "\"" : "", db,
                                        strchr(db, ' ') ? "\"" : "");
            for (int i = 3; i < argc && o < sizeof(fixed); i++) {
                const char *a = argv[i] == db ? path : argv[i];
                int q = strchr(a, ' ') != NULL || !*a;
                o += (size_t)snprintf(fixed + o, sizeof(fixed) - o, " %s%s%s", q ? "\"" : "", a, q ? "\"" : "");
            }
            fprintf(stderr, "brodalf: %s is not a database, but %s is: the database comes right after the command. Did you mean\n"
                            "  %s\n", path, db, fixed);
            fail_kind("usage");
            return 1;
        }
    }
    /* How a path is shown in a command to paste: in quotes when it has a
     * space. */
    if (is_folder(path)) {
        /* Not a database that cannot be read (UX review 0.19.0, 38). */
        fprintf(stderr, "brodalf: %s is a folder, not a database: a database is one file, like backups.brodalf\n"
                        "(the command takes it after its name: brodalf-cli %s <database> ...). To back this folder up,\n"
                        "make a database for it:  brodalf-cli new <name>.brodalf %s\n", path, cmd, sh_word(path));
        fail_kind("refused");
        return 1;
    }
    char top[1024];
    if (!path_exists(path) && bd_disk_gone(path, top, sizeof(top))) {
        /* Not lost: not plugged in. Recovering now would start a second
         * line of it from an older copy. */
        char m[3600];
        snprintf(m, sizeof(m), "the database %s is on %s, which is not there now: plug in the disk (or connect the share) it is\n"
                               "on, then run this again. Only if that disk is lost, recover the database from a backup drive to\n"
                               "a new place:  brodalf-cli recover <drive folder> <new database>", path, top);
        return not_available(NULL, m);
    }
    if (!path_exists(path)) {
        fprintf(stderr, "brodalf: there is no database at %s.\n"
                        "If you lost it, recover it from a backup drive:  brodalf-cli recover <drive folder> %s\n"
                        "To start a new one:  brodalf-cli new %s <folder to back up>\n", path, sh_word(path), sh_word(path));
        return 1;
    }
    /* A file there may be the sheet of the recovery key that works now (one
     * not printed yet, or one a run cut short left). It is never written
     * over: a run cut short would leave the key that works with no sheet.
     * Refused before the database is opened, which would take in the log a
     * cut left beside it. */
    const char *new_sheet = strcmp(cmd, "recovery-key") == 0 ? opt(argc, argv, "--sheet") : NULL;
    if (new_sheet && path_exists(new_sheet)) {
        char m[4600];
        snprintf(m, sizeof(m), "%s is already there, and may be the sheet of the recovery key that works now: "
                               "give --sheet a file name that is not there yet (no recovery key was made)", new_sheet);
        return refuse(NULL, m);
    }
    int reading = only_reads(cmd, argc, argv, npos);
    static const char *const jobs[] = {"backup", "catch-up", "check", "compress", "restore", "restore-version", "scan", "take-in", "verify"};
    for (size_t i = 0; i < sizeof(jobs) / sizeof(jobs[0]) && !reading; i++)
        if (!strcmp(cmd, jobs[i])) g_job = jobs[i];
    g_only_looks = reading;
    bd_status os;
    if (g_again) { /* its disk went away and is back: opened again already */
        cat = g_again;
        g_again = NULL;
        os = BD_OK;
    } else if (bd_catalog_file_needs_passphrase(path)) {
        if (g_recovery && !bd_catalog_file_has_recovery_key(path))
            return refuse(NULL, "this database has no recovery key; open it with the passphrase");
        char secret[512];
        /* Three tries on a terminal (critique 0.21.0, 33). */
        int tries = isatty(fileno(stdin)) && !env_set(g_recovery ? "BRODALF_RECOVERY_KEY" : "BRODALF_PASSPHRASE") ? 3 : 1;
        os = BD_ERR_PASSPHRASE;
        for (int t = 0; t < tries; t++) {
            if ((g_recovery ? get_recovery_key(secret, sizeof(secret)) : get_passphrase(secret, sizeof(secret))) != 0) return 1;
            os = reading      ? bd_catalog_open_read(path, secret, g_recovery, &cat)
                 : g_recovery ? bd_catalog_open_with_recovery(path, secret, &cat)
                              : bd_catalog_open_with(path, secret, &cat);
            memset(secret, 0, sizeof(secret));
            if (os != BD_ERR_PASSPHRASE || t + 1 == tries) break;
            fprintf(stderr, "brodalf: %s; try again\n", bd_open_error());
        }
        if (os == BD_OK && g_recovery) said_recovery_key();
    } else {
        os = reading ? bd_catalog_open_read(path, NULL, 0, &cat) : bd_catalog_open(path, &cat);
    }
    /* Open in the window or another command: try again later. */
    if (os == BD_ERR_LOCKED) return not_available(NULL, bd_open_error());
    /* Damaged or cut short (by a power cut, say): a copy on a drive. */
    if (os != BD_OK && bd_open_damaged()) return open_damaged();
    /* A wrong passphrase or a file that is not a catalog: not a fault. */
    /* Its JSON kind as the README gives it (critique 0.22.0, 24). */
    if (os == BD_ERR_PASSPHRASE) fail_kind("wrong_passphrase");
    if (os == BD_ERR_PASSPHRASE || os == BD_ERR_FORMAT) return refuse(NULL, bd_open_error());
    /* A database with a second name (U102). */
    if (os == BD_ERR_INVALID) return refuse(NULL, bd_open_error());
    if (os != BD_OK) return die(NULL, "cannot open database");
#ifdef _WIN32
    g_catalog_open = 1;
#endif
    tell_opened(cat);
    tell_catalog_needs_check(path);
    int save = 0; /* something was changed */
    int problems = 0; /* done, but with something to look at: exit 2 */
    set_cat(cat);
    signal(SIGINT, on_interrupt);
#ifndef _WIN32
    signal(SIGTERM, on_interrupt);
    signal(SIGHUP, on_interrupt);
#endif
    progress_state ps;
    memset(&ps, 0, sizeof(ps));
    if (!g_json && isatty(fileno(stderr))) bd_catalog_set_progress(cat, on_progress, &ps);
    /* The room and the right to write the database are looked at before a
     * long job (critique 0.23.0, U37). A restore from a database that cannot
     * be written, or whose disk is full (critique 0.26.0, 65), still runs:
     * what it notes stays in memory and is gone after it, and that is said. */
    if ((strcmp(cmd, "restore") == 0 || strcmp(cmd, "restore-version") == 0) && !bd_catalog_read_only(cat) &&
        bd_catalog_can_save(cat) != BD_OK) {
        char *why = fmt_new("%s", bd_catalog_error(cat));
        if (bd_catalog_keep_in_memory(cat) != BD_OK) { free(why); return die(cat, "cannot open database"); }
        fprintf(stderr, "note: %s: what this restore notes will not be kept in the database (the files are restored all the same)\n",
                why ? why : "the database cannot be written");
        free(why);
    }
    /* A change that cannot be kept is not begun (critique 0.23.0, U38). */
    int restores = strcmp(cmd, "restore") == 0 || strcmp(cmd, "restore-version") == 0;
    g_from_older = (restores || strcmp(cmd, "take-in") == 0) && !bd_catalog_read_only(cat);
    if (!reading && !restores) {
        int job = strcmp(cmd, "scan") == 0 || strcmp(cmd, "backup") == 0 || strcmp(cmd, "check") == 0 || strcmp(cmd, "verify") == 0;
        if ((job ? bd_catalog_can_save(cat) : bd_catalog_can_write(cat)) != BD_OK)
            return die(cat, job ? "nothing was started" : "nothing was changed");
    }
    /* What a drive plugged in tells of itself (it was wiped, it is a copy of
     * another disk, a copy on it is bad) changes what counts: each command
     * looks itself, and keeps what it found (close_cat). A copy just found
     * bad is said; what else there is to say of the drives, status and
     * drives say. */
    if (strcmp(cmd, "drive-lost") == 0 && (npos < 2 || (strcmp(pos[1], "lost") != 0 && strcmp(pos[1], "broken") != 0))) {
        usage_because("say lost or broken after the drive's name");
        close_cat(cat);
        return 1;
    }
    /* Refused before the drives are looked at: what is refused changes nothing. */
    if (strcmp(cmd, "drive-lost") == 0 && !path_exists(pos[0]) && !media_id_to_change(cat, pos[0])) { close_cat(cat); return 1; }
    if (looks_at_copies(cmd)) {
        plug_roots r;
        memset(&r, 0, sizeof(r));
        plug_gather(cat, &r);
        for (int i = 0; i < r.n; i++) {
            int64_t id;
            if (has_drive_id(cat, r.roots[i])) bd_media_connect(cat, r.roots[i], &id, log_line, NULL);
            free(r.roots[i]);
        }
        bd_media_note_wiped(cat);
    }
    if (strcmp(cmd, "deleted-ack") == 0 || strcmp(cmd, "deleted-forget") == 0 || strcmp(cmd, "versions") == 0 ||
        strcmp(cmd, "restore-version") == 0 || strcmp(cmd, "star") == 0 || strcmp(cmd, "unstar") == 0 ||
        strcmp(cmd, "encrypt-folder") == 0 || strcmp(cmd, "plain-folder") == 0)
    {
        npos = split_root_path(cat, pos, npos);
        if (npos < 0) { close_cat(cat); return 1; }
        g_npos = npos;
        /* ROOT/PATH and a word more: the word was never used. */
        if (extra_words(cmd, pos, npos)) { close_cat(cat); return 1; }
    }

    if (strcmp(cmd, "add") == 0) {
        if (!npos) { usage(); close_cat(cat); return 1; }
        int rc = add_roots(cat, pos, npos, has_flag(argc, argv, "--take-in"));
        if (rc) { free(g_added_said); g_added_said = NULL; return rc; }
        if (bd_catalog_save(cat) != BD_OK) { free(g_added_said); g_added_said = NULL; return die_save(cat); }
        say_added();
        if (g_json) { J_OBJ(NULL); j_int("added", npos); J_END(); }
        save = 1;
    } else if (strcmp(cmd, "roots") == 0 || strcmp(cmd, "sources") == 0) {
        bd_list_roots_left_out(cat, 0, collect_left, &g_left, NULL);
        if (g_json) J_ARR(NULL);
        bd_list_sources(cat, print_source, cat);
        if (g_json) J_END_ARR();
        int n_roots = 0;
        bd_list_source_rows(cat, count_sources_cb, &n_roots);
        if (!g_json && !n_roots) printf("no backup roots yet (to add one: brodalf-cli add %s <folder>)\n", sh_word(path));
    } else if (strcmp(cmd, "root-stop") == 0 || strcmp(cmd, "root-resume") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t id = root_arg(cat, &pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int active = strcmp(cmd, "root-resume") == 0;
        /* Already so: said, nothing changed (full pass 0.23.0, U54). */
        root_by_id was = {0};
        was.id = id;
        bd_list_source_rows(cat, root_by_id_cb, &was);
        if (was.found && was.active == active) {
            if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_bool("backed_up", active); j_bool("changed", 0); J_END(); }
            else if (active) printf("%s is already backed up; nothing was changed\n", pos[0]);
            else printf("%s is already stopped: it is not scanned or backed up; nothing was changed\n", pos[0]);
            close_cat(cat);
            return 0;
        }
        bd_status as = bd_source_set_active(cat, id, active);
        if (as != BD_OK) return fail(cat, as, "cannot change the root");
        SAVE_FIRST();
        if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_bool("backed_up", active); J_END(); }
        else if (active)
            printf(CATF("%s is backed up again; scan next, to find what changed in it while it was stopped:  brodalf-cli scan "
                        "<database>\n"), pos[0]);
        else printf("%s is no longer scanned or backed up; its copies stay on the drives and still restore\n", pos[0]);
        save = 1;
    } else if (strcmp(cmd, "root-move") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        int64_t id = root_arg(cat, &pos[0]);
        if (!id) { close_cat(cat); return 1; }
        bd_status ms = bd_source_relocate(cat, id, pos[1]);
        if (ms != BD_OK) return fail(cat, ms, "cannot move the root");
        /* Where it is now as kept: a link typed leads there (U220). */
        root_by_id r = {0};
        r.id = id;
        bd_list_source_rows(cat, root_by_id_cb, &r);
        const char *now = r.found ? r.path : pos[1];
        SAVE_FIRST();
        if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_str("path", now); J_END(); }
        else printf("%s is at %s now; it keeps its name, versions and copies (scan next)\n", pos[0], now);
        save = 1;
    } else if (strcmp(cmd, "wait") == 0) {
        if (npos < 2 || (strcmp(pos[1], "on") != 0 && strcmp(pos[1], "off") != 0)) {
            if (npos < 2) usage_because("say on or off after the root's name");
            else on_off_because(pos[1], "the root's name", NULL);
            close_cat(cat);
            return 1;
        }
        int64_t id = root_arg(cat, &pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int on = strcmp(pos[1], "on") == 0;
        bd_status ws = bd_source_wait_for_disk(cat, id, on);
        if (ws != BD_OK) return fail(cat, ws, "cannot change the root");
        SAVE_FIRST();
        if (g_json) { J_OBJ(NULL); j_str("root", pos[0]); j_bool("wait_for_disk", on); J_END(); }
        else if (on)
            printf(CATF("%s waits for its disk or share: while it cannot be found, scans skip it without a word and backups\n"
                   "leave it out; nothing in it is marked deleted, and only its own disk is looked for elsewhere. This stays on\n"
                   "until: brodalf-cli wait <database> %s off\n"), pos[0], sh_word(pos[0]));
        else
            printf("%s no longer waits: a scan that cannot find it says so\n", pos[0]);
        save = 1;
    } else if (strcmp(cmd, "scan") == 0) {
        int rs = scan_report(cat, argc, argv, &problems, NULL);
        if (rs >= 0) return rs;
        save = 1;
    } else if (strcmp(cmd, "catch-up") == 0) {
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        bd_behind b;
        if (bd_behind_get(cat, source_id, &b) != BD_OK) return die(cat, "cannot list the files");
        char undone_when[32] = ""; /* what --before-change undoes, by its date */
        before_words(b.change_ms, undone_when, sizeof(undone_when));
        int keep = has_flag(argc, argv, "--keep"), both = has_flag(argc, argv, "--both");
        int undo = has_flag(argc, argv, "--before-change"), take = has_flag(argc, argv, "--accept-changes");
        if (keep && both) return refuse(cat, "give --both or --keep, not both");
        if (undo + take + (keep || both) > 1) return refuse(cat, "give one of --before-change, --accept-changes, --both and --keep");
        if (!keep && (bd_behind_unknown(cat, source_id) & BD_UNKNOWN_SCAN)) {
            /* What there is to bring up to date, a scan tells. */
            bd_scan_stats ss;
            bd_status s = bd_scan(cat, &ss, log_line, NULL);
            clear_progress();
            if (s != BD_OK) bd_catalog_save(cat);
            if (s == BD_ERR_CANCELLED) return stopped(cat, "catch-up");
            if (s != BD_OK) return fail(cat, s, "cannot scan");
            SAVE_FIRST();
            if (bd_behind_get(cat, source_id, &b) != BD_OK) return die(cat, "cannot list the files");
        }
        int64_t n = b.older + b.missing, all = n + b.both + b.renamed + b.deleted;
        /* Only of a change that they said was theirs: that is not undone so. */
        if (n - b.no_copy + b.deleted + b.both > 0 && !keep && !both && !take && say_yours_comes(cat, source_id, msg_out()) && undo && !b.change_ms)
            return refuse(cat, "no other change of many files is known, so there is nothing that --before-change undoes here, and nothing was done.\n"
                               "Bring the files up to date without it, or take the command above");
        int away = bd_behind_unknown(cat, source_id) != 0, lacked = keep && !source_id && (bd_recover_lacks(cat, NULL, NULL, 0, NULL, 0) || bd_unlisted_next(cat, 0, &(bd_unlisted){0}));
        bd_catch_up_stats cs, bs;
        memset(&cs, 0, sizeof(cs));
        memset(&bs, 0, sizeof(bs));
        int64_t sealed = both ? b.both_need_passphrase : b.need_passphrase;
        if (all && !keep) {
            /* Files only on encrypted copies: the passphrase, as for restore. */
            if (sealed && unlock_if_given(cat) != 0) { close_cat(cat); return 1; }
            if (sealed) restore_ask_passphrase(cat, sealed);
            bd_status s = both ? BD_OK : bd_catch_up_ex(cat, source_id, undo ? BD_CHANGE_UNDO : take ? BD_CHANGE_TAKE : BD_CHANGE_LEAVE, &cs, log_line, NULL);
            if (both) s = bd_behind_beside(cat, source_id, &bs, log_line, NULL);
            clear_progress();
            if (s != BD_OK) bd_catalog_save(cat);
            if (s == BD_ERR_CANCELLED) return stopped(cat, "catch-up");
            if (s == BD_ERR_DRIVE_GONE) {
                fail_kind("drive_gone");
                fprintf(stderr, "brodalf: %s:\n  brodalf-cli catch-up %s%s\n", bd_catalog_error(cat), CATT("<database>"), both ? " --both" : "");
                bd_applog("%s", bd_catalog_error(cat));
                set_cat(NULL);
                forget_cut(cat);
                close_cat(cat);
                return 4;
            }
            if (s != BD_OK) return fail(cat, s, "cannot bring the files up to date");
            if (undo) {
                /* The files here are held against what they were then. */
                bd_scan_stats ss;
                SAVE_FIRST();
                s = bd_scan(cat, &ss, log_line, NULL);
                clear_progress();
                if (s == BD_ERR_CANCELLED) return stopped(cat, "catch-up");
                if (s != BD_OK) return fail(cat, s, "cannot scan");
            }
        } else if (take && !keep) {
            if (bd_mass_past_mine(cat) != BD_OK) return die(cat, "cannot remember that the change was yours");
            SAVE_FIRST();
        } else if (all || lacked) {
            if (bd_behind_keep(cat, source_id) != BD_OK) return die(cat, "cannot keep the files as they are");
        }
        if (all || lacked) SAVE_FIRST();
        if (bd_behind_get(cat, source_id, &b) != BD_OK) return die(cat, "cannot list the files");
        if (g_json) {
            J_OBJ(NULL);
            j_int("files", n);
            j_bool("kept_as_they_are", keep);
            j_int("files_brought_up_to_date", cs.files_done);
            j_int("files_older_version", cs.files_older);
            j_int("files_left_for_a_large_change", cs.files_in_change);
            j_int("files_as_before_not_sure", cs.files_unsure);
            j_int("files_no_copy", b.no_copy);
            j_int("older_kept_beside", cs.files_kept);
            j_int("files_renamed", cs.files_renamed);
            j_int("put_beside", bs.files_done);
            j_int("files_offline", cs.files_offline + bs.files_offline);
            j_int("files_need_passphrase", cs.files_need_passphrase + bs.files_need_passphrase);
            j_int("files_failed", cs.files_failed + bs.files_failed);
            behind_json(cat, source_id);
            J_END();
        } else if (!all && !lacked) {
            puts(away ? "nothing else to bring up to date: a backup root's folder is not here, or not with its files (roots says which).\nRestore it from the drives, or say where it is with root-move"
                      : g_lacks_newer ? "every file here is as this database knows it last, or changed since: the drive named above holds newer\nversions that it does not know. Bring those in first (above), then catch up again"
                      : "every file here is up to date with its last backup, or changed since");
        } else if (keep) {
            if (n)
                printf(CATF("%s kept as %s here: the next scan counts %s as changed or deleted since the last backup\n"
                            "  brodalf-cli scan <database>\n"),
                       count_of(n, "file is", "files are"), n == 1 ? "it is" : "they are", n == 1 ? "it" : "them");
            else puts("all is right as it is here: nothing is listed any more");
        } else {
            if (both) printf("the other version was put beside %s\n", count_of(bs.files_done, "file", "files"));
            else if (cs.files_done || (n && !cs.files_older && !cs.files_in_change)) printf("%s up to date now\n", count_of(cs.files_done, "file is", "files are"));
            if (cs.files_unsure)
                printf("%s as before that change, though it cannot be told whether it hit %s (each is named above): look at %s. The drives\n"
                       "keep the newer %s; this brings %s, into another folder:\n  brodalf-cli restore %s <another folder> --before-change --before \"%s\" --not-sure\n",
                       count_of(cs.files_unsure, "file is taken", "files are taken"), cs.files_unsure == 1 ? "it" : "them", cs.files_unsure == 1 ? "it" : "them",
                       cs.files_unsure == 1 ? "version" : "versions", cs.files_unsure == 1 ? "it" : "them", CATT("<database>"), undone_when);
            if (cs.files_older)
                printf("%s here now as an older version: no drive %s the newest contents (each is named above)\n", count_of(cs.files_older, "file is", "files are"), b.unlisted ? "is known to have" : "has");
            if (cs.files_renamed) printf("%s the last name again\n", count_of(cs.files_renamed, "file has", "files have"));
            if (cs.files_kept)
                printf("%s older version stays beside the new one, named .brodalf-older: the lines above say why\n", count_of(cs.files_kept, "file's", "files'"));
            int64_t failed = cs.files_failed + bs.files_failed;
            if (failed) printf("%s left as %s: the lines above say why\n", count_of(failed, "file was", "files were"), failed == 1 ? "it was" : "they were");
            sealed = cs.files_need_passphrase + bs.files_need_passphrase;
            if (sealed) {
                printf("%s for the passphrase: the only copies of %s plugged in now are encrypted (in a terminal this\n"
                       "command asks for it; BRODALF_PASSPHRASE for scripts)\n", count_of(sealed, "file waits", "files wait"), sealed == 1 ? "it" : "them");
                say_key_env();
            }
            if (b.older + b.missing + b.both + b.renamed + b.deleted) {
                if (b.older + b.missing - b.change_older - b.change_missing > b.lost + b.no_copy) puts(sealed ? "still to do:" : "still to do, once the drives named are plugged in:");
                say_behind(cat, source_id, 20, stdout);
            }
        }
        if (away || b.no_copy || cs.files_in_change || cs.files_older || cs.files_failed || cs.files_offline || cs.files_need_passphrase || bs.files_failed || bs.files_offline || bs.files_need_passphrase) problems = 1;
        save = 1;
    } else if (strcmp(cmd, "take-in") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int res = take_in(cat, pos[0]);
        if (res >= 0) return res;
        save = 1;
    } else if (strcmp(cmd, "deleted") == 0) {
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        int64_t count = 0;
        deleted_seen ds;
        memset(&ds, 0, sizeof(ds));
        /* The drives plugged in are found, so "connected" says so (full
         * pass 0.23.0, U98). */
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        if (g_json) J_ARR(NULL);
        g_list_cat = cat;
        bd_status s = bd_list_deleted(cat, source_id, has_flag(argc, argv, "--new"), print_deleted, &ds, &count);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list deleted files");
        if (!g_json) {
            int64_t all = 0;
            int new_only = has_flag(argc, argv, "--new");
            /* --new lists only the deleted files not marked as seen: the
             * ones that are stay tracked, and are said to be (critique
             * 0.21.0, 36). */
            if (!count && new_only && bd_list_deleted(cat, source_id, 0, NULL, NULL, &all) == BD_OK && all)
                printf(CATF("no newly deleted files (%s still tracked: brodalf-cli deleted <database> lists %s)\n"),
                       count_of(all, "deleted file is", "deleted files are"), all == 1 ? "it" : "them");
            else if (!count) puts("no deleted files");
            else {
                say_went_with_change(stdout, cat, source_id);
                /* The star is explained only when one is shown. */
                if (ds.starred) puts("(* not marked as seen yet)");
                /* Left out by a skip rule (U142). */
                /* The list that holds the rule: a root's own, or the one
                 * for every root (critique 0.25.0, 27). */
                if (ds.left_out) {
                    char where[700];
                    if (ds.left_out_own && ds.own_root[0])
                        snprintf(where, sizeof(where), "%s%s", CATT("brodalf-cli skip <database> --root "),
                                 sh_word(ds.own_root));
                    else if (ds.left_out_own)
                        snprintf(where, sizeof(where), "%s", CATT("brodalf-cli skip <database> --root <root>"));
                    else
                        snprintf(where, sizeof(where), "%s", CATT("brodalf-cli skip <database>"));
                    printf("%s not deleted but left out by a skip rule. A restore brings %s back as %s then; to back %s up again,\n"
                           "take the rule away (%s shows the rules%s)\n",
                           ds.left_out == 1 ? "one is" : ds.left_out == count ? "they are" : "some are",
                           ds.left_out == 1 ? "it" : "them", ds.left_out == 1 ? "it was" : "they were", ds.left_out == 1 ? "it" : "them", where,
                           ds.left_out_own && ds.left_out_own < ds.left_out ? CATT("; brodalf-cli skip <database> shows those for every root") : "");
                }
                /* Copies in a folder that goes by another name there are not
                 * lost. */
                renamed_of rn = {cat, ""};
                if (ds.bad) bd_list_media_light(cat, renamed_drive_cb, &rn);
                /* A restore only for those it can bring back (U180). */
                /* "it" for one (full pass 0.23.0, U81). */
                const char *them = count == 1 ? "it" : "them";
                /* Only on drives marked lost or broken: each line says what to
                 * do; they were backed up (U29). */
                if (ds.left_out == count || (!ds.with_copy && !ds.no_copy))
                    printf("keep %s listed with deleted-ack, or stop tracking %s with deleted-forget\n", them, them);
                else if (ds.unsure) {
                    printf("%s%s. ", ds.no_copy == count ? "" : ds.no_copy == 1 ? "one of them is on no drive that is known: " : "some of them are on no drive that is known: ",
                           no_copy_words(ds.no_copy, ds.bad));
                    say_gone_places(cat, 0, ds.unsure);
                    if (ds.with_copy) printf("restore the %lld that %s a copy with restore --deleted\n", (long long)ds.with_copy, ds.with_copy == 1 ? "has" : "have");
                } else if (!ds.no_copy && ds.on_other)
                    printf("keep %s listed with deleted-ack; restore %s with restore --deleted%s\n", them, them, ds.on_other == count ? "" : " (deleted-forget stops tracking a file: not one of those below)");
                else if (!ds.no_copy)
                    printf("keep %s listed with deleted-ack, or stop tracking %s with deleted-forget;\n"
                           "restore %s with restore --deleted\n", them, them, them);
                else if (!ds.with_copy)
                    /* Which of them, when others are listed (critique
                     * 0.26.0, 60). */
                    printf("%s%s, so BRODALF cannot bring %s back: keep %s listed with deleted-ack,\n"
                           "or stop tracking %s with deleted-forget\n",
                           ds.no_copy == count ? "" : ds.no_copy == 1 ? "one of them is on no drive: " : "some of them are on no drive: ",
                           no_copy_words(ds.no_copy, ds.bad), ds.no_copy == 1 ? "it" : "them",
                           ds.no_copy == 1 ? "it" : "them", ds.no_copy == 1 ? "it" : "them");
                else
                    printf("restore the %lld that %s a copy with restore --deleted; the %lld %s cannot be\n"
                           "brought back. Keep them listed with deleted-ack, or stop tracking them with deleted-forget\n",
                           (long long)ds.with_copy, ds.with_copy == 1 ? "has" : "have", (long long)ds.no_copy,
                           ds.bad ? "with no good copy on any drive" : "never backed up");
                tell_other_disks(cat);
            }
        }
    } else if (strcmp(cmd, "deleted-ack") == 0 || strcmp(cmd, "deleted-forget") == 0) {
        int forget = strcmp(cmd, "deleted-forget") == 0, all = has_flag(argc, argv, "--all");
        int64_t node = 0;
        g_list_cat = cat;
        /* --all with a file too would forget everything (U26). */
        if (all && npos > 0) return refuse(cat, "give --all or one file or folder, not both; nothing was changed");
        deleted_under du;
        memset(&du, 0, sizeof(du));
        if (!all) {
            if (npos < 2) { usage(); close_cat(cat); return 1; }
            int64_t sid = root_arg(cat, &pos[0]);
            if (!sid) { close_cat(cat); return 1; }
            bd_status fs = bd_find_node(cat, sid, pos[1], &node);
            if (fs != BD_OK) return fail(cat, fs, "cannot find the file");
            /* The deleted files it is, or holds: a folder that is still
             * there may hold some (U132). */
            char *spelt = bd_node_spelling(cat, sid, pos[1]);
            if (!spelt && (spelt = malloc(strlen(pos[1]) + 1)) != NULL) memcpy(spelt, pos[1], strlen(pos[1]) + 1);
            du.path = spelt;
            if (bd_list_deleted(cat, sid, 0, deleted_under_cb, &du, NULL) != BD_OK || !du.path) {
                deleted_under_free(&du);
                return die(cat, "cannot list deleted files");
            }
            if (!du.n) {
                char m[1200];
                snprintf(m, sizeof(m), "%s/%s is not deleted, and holds no deleted files; nothing was changed", du.source[0] ? du.source : pos[0],
                         du.path);
                deleted_under_free(&du);
                return refuse(cat, m);
            }
            if (forget) {
                /* Every forget is asked about, naming what goes (U26). */
                char q[4800];
                if (du.n == 1) snprintf(q, sizeof(q), "Stop tracking the deleted file %s/%s?", du.source, shown_name(du.first));
                else snprintf(q, sizeof(q), "Stop tracking the %lld deleted files in %s/%s?", (long long)du.n, du.source, du.path);
                forget_where(&du, q + strlen(q), sizeof(q) - strlen(q));
                if (!confirm_typed(argc, argv, q)) {
                    deleted_under_free(&du);
                    close_cat(cat);
                    return 1;
                }
            }
        }
        if (forget && all) {
            int64_t count = 0;
            bd_list_deleted(cat, 0, 0, NULL, NULL, &count);
            if (!count) {
                if (g_json) { J_OBJ(NULL); j_int("forgotten", 0); J_END(); }
                else puts("no deleted files are tracked; nothing to do");
                close_cat(cat);
                return 0;
            }
            deleted_under every;
            memset(&every, 0, sizeof(every));
            every.path = malloc(1);
            if (every.path) every.path[0] = '\0';
            if (every.path) bd_list_deleted(cat, 0, 0, deleted_under_cb, &every, NULL);
            char q[1400];
            snprintf(q, sizeof(q), "Stop tracking %s%s?", count == 1 ? "" : "all ",
                     count == 1 ? "the 1 deleted file" : count_of(count, "", "deleted files"));
            forget_where(&every, q + strlen(q), sizeof(q) - strlen(q));
            du.n = every.n;
            du.with_copy = every.with_copy;
            du.lost = every.lost;
            du.bad = every.bad;
            du.unsure = every.unsure;
            deleted_under_free(&every);
            if (!confirm_typed(argc, argv, q)) { close_cat(cat); return 1; }
        }
        int64_t forgotten = 0, marked = 0;
        /* Each deleted file under it, a folder moved away too (U63). */
        bd_status s = forget ? bd_deleted_forget(cat, node, &forgotten) : bd_deleted_ack_count(cat, node, &marked);
        if (!forget && all && s == BD_OK && !marked) {
            /* Nothing to mark: said, as deleted-forget does (critique
             * 0.26.0, 68). */
            int64_t tracked = 0;
            bd_list_deleted(cat, 0, 0, NULL, NULL, &tracked);
            if (g_json) { J_OBJ(NULL); j_int("marked", 0); J_END(); }
            else puts(tracked ? "every deleted file was marked as seen before; nothing to do" : "no deleted files; nothing to do");
            close_cat(cat);
            return 0;
        }
        /* A folder still there: the deleted files under it, one by one; and
         * those in a folder that has the name of the deleted file. */
        int file = 0;
        for (int64_t i = 0; du.ids && i < du.n && !file; i++) file = du.ids[i] == node; /* with --all, there is no list */
        if ((s == BD_ERR_INVALID && du.n) || (s == BD_OK && file && du.n > 1)) {
            if (s == BD_ERR_INVALID) forgotten = marked = 0;
            int done = s == BD_OK;
            s = BD_OK;
            for (int64_t i = 0; i < du.n && s == BD_OK; i++) {
                int64_t one = 0;
                if (done && du.ids[i] == node) continue;
                s = forget ? bd_deleted_forget(cat, du.ids[i], &one) : bd_deleted_ack_count(cat, du.ids[i], &one);
                if (forget) forgotten += one;
                else marked += one;
            }
        }
        if (s == BD_ERR_INVALID) {
            deleted_under_free(&du);
            return refuse(cat, "that file is not deleted");
        }
        if (s != BD_OK) {
            deleted_under_free(&du);
            return die(cat, forget ? "cannot forget the deleted files" : "cannot mark the deleted files");
        }
        SAVE_FIRST();
        if (g_json) { J_OBJ(NULL); j_int(forget ? "forgotten" : "marked", forget ? forgotten : marked); J_END(); }
        else if (forget && !du.with_copy)
            /* Never backed up: no copies to stay anywhere (U98). */
            printf("stopped tracking %lld deleted file%s; %s%s%s\n", (long long)forgotten, forgotten == 1 ? "" : "s", no_copy_words(du.n, du.bad),
                   du.unsure ? ", and not every drive was looked through for " : ", so no drive holds ", forgotten == 1 ? "it" : "them");
        else if (forget && du.lost == du.with_copy)
            printf("stopped tracking %lld deleted file%s; the only copies are on drives marked lost or broken\n", (long long)forgotten,
                   forgotten == 1 ? "" : "s");
        else if (forget)
            printf("stopped tracking %lld deleted file%s; %s on the drives (but not restorable with BRODALF from an\n"
                   "encrypted drive)\n",
                   (long long)forgotten, forgotten == 1 ? "" : "s", forgotten == 1 ? "its copies stay" : "their copies stay");
        else {
            /* Only files with a copy stay "with the drives that hold them" (U180). */
            deleted_seen ds;
            memset(&ds, 0, sizeof(ds));
            if (all) bd_list_deleted(cat, 0, 0, count_deleted_copies, &ds, NULL);
            else {
                ds.with_copy = du.with_copy;
                ds.no_copy = du.n - du.with_copy;
                ds.bad = du.bad;
                ds.unsure = du.unsure;
            }
            if (!ds.no_copy)
                printf("marked as seen; %s in the database with the drives that hold %s\n",
                       ds.with_copy == 1 ? "it stays" : "they stay", ds.with_copy == 1 ? "it" : "them");
            else if (!ds.with_copy)
                printf(ds.unsure ? "marked as seen; %s in the database, though no drive is known to hold %s (%s)\n" : "marked as seen; %s in the database, though no drive holds %s (%s)\n",
                       ds.no_copy == 1 ? "it stays" : "they stay", ds.no_copy == 1 ? "it" : "them",
                       ds.bad ? no_copy_words(ds.no_copy, ds.bad) : "never backed up");
            else
                printf("marked as seen; they stay in the database, with the drives that hold them (%lld of them\n"
                       "%s, and no drive holds those)\n", (long long)ds.no_copy,
                       ds.unsure ? "have no good copy known so far, or never had one" : ds.bad ? "have no good copy left, or never had one" : "were never backed up");
        }
        deleted_under_free(&du);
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
        int not_ours = has_flag(argc, argv, "--not-for-backups");
        if (not_ours && (same_label || wiped_label || is_new || encrypt || npos > 1)) return refuse(cat, "--not-for-backups sets nothing up: give the folder alone");
        if (not_ours) return not_for_backups(cat, pos[0]);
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
            /* --new is refused where the disk was backed up to before: not
             * offered there (critique 0.26.0, 41). */
            int used = holds_db_copies(cat, pos[0]);
            snprintf(m, sizeof(m),
                     used ? "the drive ID file on %s is damaged (cut short as it was written, or spoiled), so it cannot be told which\n"
                     "drive this is; nothing was set up. Add --same NAME if it is that drive with its copies still on it (they\n"
                     "keep counting, and are read back to be sure), or --wiped NAME if it is that drive wiped (its copies are\n"
                     "marked missing and it is backed up to again as that drive). Each first moves the damaged file aside as\n"
                     "BRODALF.media.damaged; it is kept, never deleted" :
                     "the drive ID file on %s is damaged (cut short as it was written, or spoiled), so it cannot be told which\n"
                     "drive this is; nothing was set up. Add --same NAME if it is that drive with its copies still on it (they\n"
                     "keep counting, and are read back to be sure), --wiped NAME if it is that drive wiped (its copies are\n"
                     "marked missing and it is backed up to again as that drive), or --new to set it up as a new drive. Each\n"
                     "first moves the damaged file aside as " "BRODALF.media.damaged; it is kept, never deleted",
                     pos[0]);
            return refuse(cat, m);
        }
        /* The folder already is a drive or extra place of this database:
         * nothing to set up and nothing to mark, said before any question
         * (critique 0.22.0, 5). */
        int64_t already = 0;
        int known_here = damaged ? -1 : bd_media_at(cat, pos[0], &already);
        if (known_here == 1 && already) {
            wiped_ctx a;
            memset(&a, 0, sizeof(a));
            a.id = already;
            bd_list_media(cat, wiped_cb, &a);
            const char *what = a.secondary ? "the extra place" : "the drive";
            const char *wanted = same_label ? same_label : wiped_label ? wiped_label : npos >= 2 ? pos[1] : NULL;
            char m[1400];
            /* An old ID file of a drive set up again since: not that drive
             * (critique 0.25.0, 3). */
            if (bd_media_id_old(cat, pos[0]) && is_new && npos >= 2 && !a.secondary) {
                int64_t held = 0;
                if (bd_media_split(cat, pos[0], pos[1], &id, &held) != BD_OK) return refuse(cat, bd_catalog_error(cat));
                const char *location = opt(argc, argv, "--location");
                if (location && bd_media_set_location(cat, id, location) != BD_OK) return die(cat, "cannot set location");
                if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
                if (g_json) { J_OBJ(NULL); j_int("id", id); j_str("label", label_of(cat, id)); j_str("older_copies_of", a.label); j_int("copies", held); J_END(); }
                else if (id == already) /* its names are hidden with a key of its own */
                    printf(CATF("%s is \"%s\" again, as it was before it was set up again, as its file names are hidden; the disk it was\n"
                                "set up on since is kept on record as another disk of it. Its %s count once a check read them:\n"
                                "  brodalf-cli check <database> %s\n"), pos[0], a.label, count_of(held, "copy", "copies"), sh_word(pos[0]));
                else
                    printf(CATF("set up %s as \"%s\", a drive of its own; its old drive ID file is kept as BRODALF.media.copied\n"
                                "%s from before \"%s\" was set up again count now. To be sure they are whole, read them back:\n"
                                "  brodalf-cli check <database> %s\n"),
                           pos[0], pos[1], count_of(held, "copy", "copies"), a.label, sh_word(pos[1]));
                tell_drive_does_not_count(cat, id);
                save = 1;
                goto drive_done;
            }
            if (bd_media_id_old(cat, pos[0])) {
                snprintf(m, sizeof(m), "%s holds the BRODALF folder of \"%s\" from before it was set up again: this one is not taken for\n"
                                       "it, and its copies do not count; nothing was changed. To have them count, make it a drive of its own:\n"
                                       "  brodalf-cli drive %s %s <another name> --new",
                         pos[0], a.label, CATT("<database>"), sh_word(pos[0]));
                return refuse(cat, m);
            }
            if (a.lost) {
                snprintf(m, sizeof(m), "%s already is %s \"%s\", which is marked lost or broken; nothing was changed. If it "
                                       "turned up again:  brodalf-cli drive-found %s %s",
                         pos[0], what, a.label, CATT("<database>"), sh_word(a.label));
                return refuse(cat, m);
            }
            if (bd_media_hit(cat, already) && (wiped_label || same_label) && strcmp(wanted, a.label) == 0) {
                char words[4000];
                hit_words(cat, already, pos[0], 0, words, sizeof(words));
                words[0] = 'D';
                return refuse(cat, words);
            }
            /* A copy of the drive on another disk (cloned): a drive of its
             * own only on --new. */
            char *other = a.secondary || same_label || wiped_label || npos < 2 ? NULL : bd_media_find_any(cat, already, pos[0]);
            /* Whether it is on another disk than before is told as it is plugged in. */
            if (is_new && npos >= 2 && !other && !a.secondary) bd_media_connect(cat, pos[0], NULL, log_line, NULL);
            int cloned = other || (npos >= 2 && !same_label && !wiped_label && bd_media_suspect(cat, already, NULL, NULL));
            if (cloned && is_new) {
                int64_t held = 0;
                free(other);
                bd_status cs = bd_media_split(cat, pos[0], pos[1], &id, &held);
                if (cs != BD_OK) return refuse(cat, bd_catalog_error(cat));
                const char *location = opt(argc, argv, "--location");
                if (location && bd_media_set_location(cat, id, location) != BD_OK) return die(cat, "cannot set location");
                if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
                int left = bd_media_suspect(cat, already, NULL, NULL);
                if (g_json) {
                    J_OBJ(NULL);
                    j_int("id", id);
                    j_str("label", pos[1]);
                    j_str("copy_of", a.label);
                    j_int("copies_to_check", held);
                    j_bool("copy_of_needs_check", left != 0);
                    J_END();
                } else {
                    printf("set up %s as \"%s\", a drive of its own; its old drive ID file is kept as BRODALF.media.copied\n", pos[0], pos[1]);
                    printf(CATF("It holds %s of \"%s\". They count once they were read back:\n"
                                "  brodalf-cli check <database> %s\n"),
                           count_of(held, "copy", "copies"), a.label, sh_word(pos[1]));
                    if (left)
                        printf(CATF("Check \"%s\" too: its copies do not count until then:\n"
                                    "  brodalf-cli check <database> %s\n"), a.label, sh_word(a.label));
                    else printf("The copies on \"%s\" count again.\n", a.label);
                }
                tell_drive_does_not_count(cat, id);
                save = 1;
                goto drive_done;
            }
            if (cloned && strcmp(wanted, a.label) != 0) {
                if (other)
                    snprintf(m, sizeof(m), "%s holds the drive ID of \"%s\", and so does the disk at %s: one is a copy of the other;\n"
                                           "nothing was changed.", pos[0], a.label, other);
                else
                    snprintf(m, sizeof(m), "%s holds the drive ID of \"%s\", which was found on another disk too: one is a copy of the\n"
                                           "other; nothing was changed.", pos[0], a.label);
                size_t len = strlen(m);
                snprintf(m + len, sizeof(m) - len, " To make this one a drive of its own, with the copies on it:\n"
                                                   "  brodalf-cli drive %s %s %s --new",
                         CATT("<database>"), sh_word(pos[0]), strpbrk(wanted, "\"`$") ? "<name>" : sh_word(wanted));
                free(other);
                return refuse(cat, m);
            }
            free(other);
            if (wanted && strcmp(wanted, a.label) != 0) {
                if (same_label || wiped_label)
                    snprintf(m, sizeof(m), "%s already is %s \"%s\" (its drive ID file reads), not \"%s\"; nothing was changed",
                             pos[0], what, a.label, wanted);
                /* The typed name is not put in a command for a shell as it
                 * is: one a name cannot hold gets no command at all, and the
                 * rest are quoted as every hint quotes (U120). */
                else if (strpbrk(wanted, "\"`$"))
                    snprintf(m, sizeof(m), "%s already is %s \"%s\"; nothing was changed. It cannot be renamed to what was "
                                           "given: a name cannot hold \", ` or $ (in a command, a shell reads them)",
                             pos[0], what, a.label);
                else
                    snprintf(m, sizeof(m), "%s already is %s \"%s\"; nothing was changed. To give it another name:\n"
                                           "  brodalf-cli drive-rename %s %s %s",
                             pos[0], what, a.label, CATT("<database>"), sh_word(a.label), sh_word(wanted));
                return refuse(cat, m);
            }
            /* --encrypt and --hide-names are not taken by a drive already
             * set up: said, not passed over (critique 0.23.0, U17). */
            if ((encrypt && !a.encrypted) || (hide && !a.hide)) {
                snprintf(m, sizeof(m), "%s already is %s \"%s\", which is %s; nothing was changed. A drive stays as it was set "
                                       "up: to back up encrypted, set up another drive with --encrypt%s",
                         pos[0], what, a.label, a.encrypted ? "encrypted, with names not hidden" : "not encrypted",
                         hide ? " --hide-names" : "");
                return refuse(cat, m);
            }
            if (g_json) { J_OBJ(NULL); j_int("id", already); j_str("label", a.label); j_bool("changed", 0); J_END(); }
            else printf("%s already is %s \"%s\"; nothing to do\n", pos[0], what, a.label);
            close_cat(cat);
            return 0;
        }
        if (known_here == 1) {
            /* An ID file of this database's for a drive it does not know.
             * With no copy of the database beside it, nothing was ever
             * backed up to it: a setup cut short after the ID file was
             * written (the save failed, or it was stopped). It is finished
             * here, under the name given (critique 0.23.0, U103, U157). */
            int backed_up = 0;
            char *folder = catalog_folder(cat, pos[0]);
            if (folder) bd_find_catalog_copies(folder, found_copy_cb, &backed_up);
            free(folder);
            char m[1200];
            if (backed_up || same_label || wiped_label || npos < 2) {
                snprintf(m, sizeof(m),
                         backed_up ? "%s is already set up for this database, as a drive this copy of it does not know (set up\n"
                                     "with another copy of the database, say), with copies of the database on it; nothing was\n"
                                     "changed. To take it into this copy of the database, back up to it:  brodalf-cli backup %s %s"
                                   : "%s holds a drive ID of this database for a drive it does not know, and nothing was backed up\n"
                                     "to it: a setup cut short. Nothing was changed; to finish it, give the drive's name:\n"
                                     "  brodalf-cli drive %s %s <name>",
                         pos[0], CATT("<database>"), sh_word(pos[0]));
                return refuse(cat, m);
            }
            if (bd_media_named(cat, pos[1], 0)) {
                snprintf(m, sizeof(m), "a drive is already called \"%s\": give this one another name; nothing was changed", pos[1]);
                return refuse(cat, m);
            }
            if (bd_media_connect(cat, pos[0], &id, log_line, NULL) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            wiped_ctx got;
            memset(&got, 0, sizeof(got));
            got.id = id;
            bd_list_media(cat, wiped_cb, &got);
            if (strcmp(got.label, pos[1]) != 0 && bd_media_rename(cat, id, pos[1]) != BD_OK) return die(cat, "cannot name the drive");
            tell_drive_does_not_count(cat, id);
            const char *location = opt(argc, argv, "--location");
            if (location && bd_media_set_location(cat, id, location) != BD_OK) return die(cat, "cannot set location");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            if (g_json) { J_OBJ(NULL); j_int("id", id); j_str("label", pos[1]); j_bool("finished", 1); J_END(); }
            else {
                printf("set up %s as \"%s\" (finishing a setup that was cut short)\n", pos[0], pos[1]);
                tell_nothing_fits(cat, id);
                int64_t room = 0;
                if (!drive_test_pointless(cat, id) && bd_drive_test_room(cat, id, &room) == BD_OK && room > 0)
                    printf(CATF("Some drives, mostly cheap USB sticks and memory cards, hold less than they say. To test this one\n"
                           "before its first backup: brodalf-cli drive-test <database> %s write\n"), sh_word(pos[0]));
            }
            save = 1;
            goto drive_done;
        }
        /* Not in or holding a backup root, nor in another drive's copies,
         * said before any question (critique 0.23.0, U12, U224). */
        if (bd_drive_root_check(cat, pos[0]) != BD_OK || bd_drive_nest_check(cat, pos[0]) != BD_OK)
            return refuse(cat, bd_catalog_error(cat));
        /* This database's folder on it under another name or in another
         * folder: put back, not set up again. */
        bd_moved_folder mv;
        int64_t asked = wiped_label ? bd_media_named(cat, wiped_label, 0) : 0;
        if (!damaged && (bd_media_moved_folder(cat, pos[0], 0, &mv) || (asked && bd_media_moved_folder(cat, pos[0], asked, &mv)))) {
            char m[6000];
            moved_words(cat, pos[0], &mv, "nothing was set up", m, sizeof(m));
            m[0] = 'T';
            return refuse(cat, m);
        }
        if (wiped_label && mv.partly)
            fprintf(msg_out(), "note: there are too many folders on %s to look through all of them for BRODALF's own. If you moved the\n"
                               "folder BRODALF to another folder there, move it back instead\n", pos[0]);
        char *folder = catalog_folder(cat, pos[0]);
        if (!folder) return die(cat, "out of memory");
        /* This catalog's folder, with copies of the catalog that backups
         * put there, and no ID file: a drive backed up to before, whose ID
         * file went, is not taken for a new disk unasked (its copies would
         * count twice). A folder with none, as a setup cut short leaves,
         * is set up as before. */
        if (!wiped_label && !same_label && path_exists(folder)) {
            char *idf = malloc(strlen(folder) + 16);
            int none = damaged || (idf && (sprintf(idf, "%s/BRODALF.media", folder), !path_exists(idf)));
            free(idf);
            int backed_up = 0;
            if (none) bd_find_catalog_copies(folder, found_copy_cb, &backed_up);
            /* None of its drive's copies is left: that drive wiped, or taken
             * as a new one, as a disk without the folder. */
            bd_unnamed_drive u;
            if (backed_up && bd_media_unnamed(cat, pos[0], &u) && u.media_id && u.none_left) backed_up = 0;
            /* A drive backed up to before: --new would make a second drive
             * of the one disk, whose copies would count for both (critique
             * 0.23.0, U201). Only --same NAME takes it. */
            if (backed_up && (!damaged || is_new)) {
                free(folder);
                char m[1600];
                if (is_new)
                    snprintf(m, sizeof(m),
                             "%s holds this database's BRODALF folder, with copies of the database: it is a drive of this\n"
                             "database backed up to before, so it is not set up as a new one (it would hold copies for two\n"
                             "drives); nothing was set up. Add --same NAME with the drive it is. To start it afresh, first move\n"
                             "its BRODALF folder off the disk",
                             pos[0]);
                else
                    snprintf(m, sizeof(m),
                             "%s holds this database's BRODALF folder, with copies of the database, but no drive ID file, so it\n"
                             "cannot be told which drive it is; nothing was set up. Add --same NAME with the drive it is: its\n"
                             "copies keep counting, and are read back to be sure",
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
                         w.label, CATT("<database>"), w.label);
                return refuse(cat, m);
            }
            /* One drive, one disk: with its ID file read at another place,
             * the disk here is another one (critique 0.23.0, U02). */
            char *at = bd_media_find_any(cat, same, pos[0]);
            if (at) {
                free(folder);
                char m[1600];
                snprintf(m, sizeof(m), "\"%s\" is plugged in at %s, with its drive ID file, so the disk at %s is another one;\n"
                                       "nothing was changed. Set this one up as a new drive under another name",
                         w.label, at, pos[0]);
                free(at);
                return refuse(cat, m);
            }
            /* Asked before anything is moved: without this catalog's folder
             * the disk does not hold the drive's copies. */
            int have_folder = path_exists(folder);
            free(folder);
            if (!have_folder) {
                char m[1200];
                snprintf(m, sizeof(m), "%s has no BRODALF folder for this database, so it does not hold the copies of \"%s\"; nothing "
                                       "was changed. If it is that drive, wiped, use --wiped \"%s\" instead",
                         pos[0], w.label, w.label);
                return refuse(cat, m);
            }
            /* Nor with none of its copies there as they were written. */
            int64_t looked = 0;
            if (bd_media_copies_present(cat, same, pos[0], &looked) == 0 && looked > 0) {
                char m[1600];
                snprintf(m, sizeof(m), "none of the %lld copies of \"%s\" looked for are on the disk at %s as they were written;\n"
                                       "nothing was changed. If it is that drive, set it up again as wiped: its old copies are marked\n"
                                       "missing, and the next backup copies those files to it again:\n"
                                       "  brodalf-cli drive %s %s --wiped \"%s\"",
                         (long long)looked, w.label, pos[0], CATT("<database>"), sh_word(pos[0]), w.label);
                return refuse(cat, m);
            }
            /* Not another disk, nor another drive's (critique 0.25.0, 3). */
            char differs[1600];
            int how = bd_media_setup_again_check(cat, same, pos[0], 0, differs, sizeof(differs));
            if (how == 2) return refuse_not_that_drive(cat, differs, w.label, pos[0]);
            if (how == 1) fprintf(msg_out(), "note: %s\n", differs);
            char q[1200];
            snprintf(q, sizeof(q), "Set up the disk at %s again as \"%s\", with its copies still on it? Its drive ID file is written\n"
                                   "back, and its %lld copies keep counting; each is due to be read back to be sure it is whole. %s",
                     pos[0], w.label, (long long)w.copies,
                     damaged ? "Its damaged drive ID file is moved aside, kept; nothing else on the disk is touched."
                             : "Nothing else on the disk is touched.");
            if (!confirm_typed(argc, argv, q)) { close_cat(cat); return 1; }
            char *aside_same = NULL;
            if (damaged && bd_media_id_set_aside(cat, pos[0], &aside_same) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            if (aside_same) fprintf(msg_out(), "moved the damaged drive ID file aside as %s\n", aside_same);
            free(aside_same);
            if (bd_media_id_rewrite(cat, same, pos[0]) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            const char *location = opt(argc, argv, "--location");
            if (location && bd_media_set_location(cat, same, location) != BD_OK) return die(cat, "cannot set location");
            if (bd_catalog_save(cat) != BD_OK)
                return die_save(cat);
            if (g_json) { J_OBJ(NULL); j_int("id", same); j_str("label", w.label); j_bool("same", 1); j_int("copies", w.copies); J_END(); }
            else if (bd_media_hit(cat, same)) printf("set up %s again as \"%s\"\n", pos[0], w.label);
            else printf("set up %s again as \"%s\"; its %s counting\n", pos[0], w.label, count_of(w.copies, "copy keeps", "copies keep"));
            /* What of them is right is known only once all are read. */
            if (bd_media_hit(cat, same))
                fprintf(msg_out(), CATF("It looks hit by ransomware: its copies count once every one was checked:\n  brodalf-cli check <database> %s\n"), sh_word(pos[0]));
            else
                fprintf(msg_out(), CATF("To be sure they are whole, read them back: brodalf-cli verify <database> %s --unread\n"), sh_word(pos[0]));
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
                         w.label, CATT("<database>"), w.label);
                return refuse(cat, m);
            }
            if (wiped_label) {
                /* Never while it is plugged in elsewhere (critique 0.23.0,
                 * U01), nor while its copies are on this disk: it was not
                 * wiped (U225). Said before the question. */
                char *at = bd_media_find_any(cat, wiped, pos[0]);
                if (at) {
                    char m[1600];
                    snprintf(m, sizeof(m), "\"%s\" is plugged in at %s, with its drive ID file, so the disk at %s is not that drive\n"
                                           "wiped; nothing was changed. Set this one up as a new drive under another name",
                             w.label, at, pos[0]);
                    free(at);
                    return refuse(cat, m);
                }
                int64_t looked = 0, there = bd_media_copies_present(cat, wiped, pos[0], &looked);
                if (there > 0) {
                    char m[1600];
                    snprintf(m, sizeof(m), "the disk at %s still holds copies of \"%s\" (%lld of the %lld looked for are right),\n"
                                           "so it was not wiped; nothing was changed. If it is that drive, set it up again with its\n"
                                           "copies still on it:  brodalf-cli drive %s %s --same \"%s\"",
                             pos[0], w.label, (long long)there, (long long)looked, CATT("<database>"), sh_word(pos[0]), w.label);
                    return refuse(cat, m);
                }
                /* Not another disk, nor another drive's (critique 0.25.0, 3). */
                char differs[1600];
                int how = bd_media_setup_again_check(cat, wiped, pos[0], 1, differs, sizeof(differs));
                if (how == 2) return refuse_not_that_drive(cat, differs, w.label, pos[0]);
                if (how == 1) fprintf(msg_out(), "note: %s\n", differs);
                char q[1200];
                snprintf(q, sizeof(q), "Set up the disk at %s again as \"%s\", wiped? The %lld copies recorded on it are marked missing:\n"
                                       "they stop counting, and the next backup copies the files as they are now to it again (not older\n"
                                       "versions or deleted files, which are gone from it for good). BRODALF's folder was looked for on it\n"
                                       "under other names too, and is not there. %s",
                         pos[0], w.label, (long long)w.copies,
                         damaged ? "Its damaged drive ID file is moved aside, kept; nothing else on the disk is touched."
                                 : "Nothing else on the disk is touched.");
                if (!confirm_typed(argc, argv, q)) { close_cat(cat); return 1; }
            } else {
                /* Picked when asked: not another disk either (critique 0.25.0, 3). */
                char differs[1600];
                if (bd_media_setup_again_check(cat, wiped, pos[0], 1, differs, sizeof(differs)) == 2)
                    return refuse_not_that_drive(cat, differs, w.label, pos[0]);
            }
            if (w.encrypted && ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
            if (damaged && bd_media_id_set_aside(cat, pos[0], &aside) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            if (aside) fprintf(msg_out(), "moved the damaged drive ID file aside as %s\n", aside);
            free(aside);
            if (bd_media_erased(cat, wiped, pos[0]) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            const char *location = opt(argc, argv, "--location");
            if (location && bd_media_set_location(cat, wiped, location) != BD_OK) return die(cat, "cannot set location");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            if (g_json) { J_OBJ(NULL); j_int("id", wiped); j_str("label", w.label); j_bool("wiped", 1); j_int("copies_missing", w.copies); J_END(); }
            else printf("set up %s again as \"%s\"; its %s marked missing, and the next backup copies %s to it again\n",
                        pos[0], w.label, count_of(w.copies, "old copy is", "old copies are"), w.copies == 1 ? "that file" : "those files");
            if (!g_json) say_told_apart(cat);
            save = 1;
            goto drive_done;
        }
        if (bd_media_named(cat, pos[1], 0)) {
            char m[1400];
            wiped_ctx w;
            memset(&w, 0, sizeof(w));
            w.id = bd_media_named(cat, pos[1], 0);
            bd_list_media(cat, wiped_cb, &w);
            char *at = w.found && !w.secondary && !w.lost ? bd_media_find_any(cat, w.id, pos[0]) : NULL;
            int64_t looked = 0, there = w.found ? bd_media_copies_present(cat, w.id, pos[0], &looked) : 0;
            if (at)
                /* Plugged in elsewhere: this disk is another one, never
                 * that drive wiped (critique 0.23.0, U01). */
                snprintf(m, sizeof(m), "a drive is already called \"%s\", and it is plugged in at %s: give this one another name\n"
                                       "(drives lists them)",
                         w.label, at);
            else if (w.found && !w.secondary && !w.lost && known_here == 0 && there > 0)
                snprintf(m, sizeof(m), "a drive is already called \"%s\", and the disk at %s holds its copies: if it is that drive,\n"
                                       "set it up again with its copies still on it:  brodalf-cli drive %s %s --same \"%s\"\n"
                                       "Otherwise give this one another name (drives lists them)",
                         w.label, pos[0], CATT("<database>"), sh_word(pos[0]), w.label);
            else if (w.found && !w.secondary && !w.lost && known_here == 0)
                /* The disk may be that drive, wiped (critique 0.21.0, 16):
                 * only a folder with no drive ID file can be (critique
                 * 0.22.0, 5). */
                snprintf(m, sizeof(m), "a drive is already called \"%s\": give this one another name (drives lists them). If this\n"
                                       "disk is \"%s\", wiped or reformatted, set it up again as that drive:\n"
                                       "  brodalf-cli drive %s %s --wiped \"%s\"",
                         w.label, w.label, CATT("<database>"), sh_word(pos[0]), w.label);
            else
                snprintf(m, sizeof(m), "a drive or place is already called \"%s\": give this one another name (drives lists them)",
                         label_of(cat, bd_media_named(cat, pos[1], 0)));
            free(at);
            return refuse(cat, m);
        }
        if (encrypt && !bd_catalog_has_passphrase(cat)) {
            if (!is_folder(pos[0])) {
                char m[4300];
                snprintf(m, sizeof(m), "%s is not a drive or folder; nothing was set up", pos[0]);
                return refuse(cat, m);
            }
            char pass[512];
            if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
            bd_status s = bd_catalog_set_passphrase(cat, pass);
            memset(pass, 0, sizeof(pass));
            if (s != BD_OK) return fail(cat, s, "cannot set passphrase");
            g_suggest_key = g_first_pass = 1;
        } else if (encrypt && ensure_unlocked(cat) != 0) {
            close_cat(cat);
            return 1;
        }
        if (damaged && bd_media_id_set_aside(cat, pos[0], &aside) != BD_OK) return refuse(cat, bd_catalog_error(cat));
        if (aside) fprintf(msg_out(), "moved the damaged drive ID file aside as %s\n", aside);
        free(aside);
        /* Whether it is surely one of them, wiped: noted before it is a drive of its own. */
        if (is_folder(pos[0])) bd_media_note_wiped(cat);
        bd_status ms = bd_media_init(cat, pos[0], pos[1], (encrypt ? BD_MEDIA_ENCRYPTED : 0) | (hide ? BD_MEDIA_HIDE_NAMES : 0), &id);
        if (ms != BD_OK) return fail(cat, ms, "cannot set up drive");
        tell_drive_needs_check(cat, id, pos[0]);
        tell_drive_does_not_count(cat, id);
        if (on_ram_disk(pos[0]))
            fprintf(msg_out(), "note: %s is on a RAM disk (tmpfs): everything on it is gone when the computer restarts or shuts\n"
                               "down, copies included, and they then stop counting. Back up to a real drive as well\n",
                    pos[0]);
        const char *location = opt(argc, argv, "--location");
        if (location && bd_media_set_location(cat, id, location) != BD_OK) return die(cat, "cannot set location");
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        if (g_json) { J_OBJ(NULL); j_int("id", id); j_str("label", pos[1]); j_bool("encrypted", encrypt); j_bool("hide_names", hide); J_END(); }
        else {
            printf("set up %s as \"%s\"%s\n", pos[0], pos[1], hide ? ", encrypted, with file and folder names hidden" : encrypt ? ", encrypted" : "");
            say_told_apart(cat);
            tell_nothing_fits(cat, id);
            /* Offered only where a test makes sense and has room (critique
             * 0.23.0, U14). */
            int64_t room = 0;
            if (!drive_test_pointless(cat, id) && bd_drive_test_room(cat, id, &room) == BD_OK && room > 0)
                printf(CATF("Some drives, mostly cheap USB sticks and memory cards, hold less than they say. To test this one\n"
                       "before its first backup: brodalf-cli drive-test <database> %s write\n"), sh_word(pos[0]));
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
            fprintf(stderr, CATF("brodalf: there is no option called \"%s\"; option <database> lists them\n"), pos[0]);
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
            SAVE_FIRST();
            save = 1;
        }
        static const char *const help[] = {
            "offer a check of a drive whose oldest copy was last read back this many days ago (0: never)",
            "verify reads back copies not read back in this many days (0: all)",
            "space kept free on every drive so the newest database always fits there",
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
        if ((rc_drv = connect_reading(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
        char text[1024] = "";
        for (int i = 0; i < npos; i++)
            snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%s", i ? " " : "", pos[i]);
        int found = 0;
        if (g_json) J_ARR(NULL);
        g_list_cat = cat;
        /* First the names, to mark those that look the same (critique
         * 0.25.0, 46). */
        if (!g_json) bd_search(cat, text, 0, search_key_cb, NULL);
        bd_status s = bd_search(cat, text, 0, print_search, &found);
        keys_free(&g_search_keys);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "search failed");
        if (!found && !g_json) puts("nothing matches");
        if (found) tell_other_disks(cat);
    } else if (strcmp(cmd, "target") == 0) {
        bd_target t;
        bd_target_get(cat, &t);
        if (npos >= 1) {
            long long c = 0, p = 0;
            if (!parse_whole(pos[0], &c) || (npos >= 2 && !parse_whole(pos[1], &p)) || c < 0 || p < 0 || c > INT_MAX || p > INT_MAX) {
                fprintf(stderr, "%s", CATT("brodalf: target takes the number of copies of every file (like: target <database> 2);\n"
                                "nothing was changed\n"));
                close_cat(cat);
                return 1;
            }
            /* Each copy that counts is on a separate disk, a place of its
             * own: the places are the copies, so a second number below the
             * first would ask for nothing it says (critique 0.23.0, U179). */
            if (npos >= 2 && p != c) {
                fprintf(stderr, CATF("brodalf: each copy that counts is on a separate disk, and each disk is a place of its own, so "
                                     "%lld copies are always in %lld places: give the copies alone (target <database> %lld); nothing was "
                                     "changed\n"),
                        c, c, c);
                close_cat(cat);
                return 1;
            }
            t.copies = (int)c;
            t.places = (int)c;
            if (bd_target_set(cat, &t) != BD_OK) return refuse(cat, bd_catalog_error(cat));
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            save = 1;
        }
        /* More copies than drives that count: no backup can meet it
         * (critique 0.23.0, U110). */
        bd_risk_unhelped_info un;
        if (npos >= 1 && !g_json && bd_risk_unhelped(cat, &un) == BD_OK && un.drives_more > 0)
        {
            char counted[64];
            drives_counted_text(&un, counted, sizeof(counted));
            fprintf(msg_out(), CATF("note: %s, each on a separate disk: set up %s more, on other disks, before every file can have "
                                    "%d %s (brodalf-cli drive <database> <drive folder> <name>)\n"),
                    counted, count_of(un.drives_more, "drive", "drives"), t.copies,
                    t.copies == 1 ? "copy" : "copies"); /* not "1 copies" (critique 0.25.0, 31) */
        }
        if (g_json) { J_OBJ(NULL); j_int("copies", t.copies); j_int("places", t.places); J_END(); }
        else if (t.places == 1) printf("goal: %d %s of every file, in 1 place\n", t.copies, t.copies == 1 ? "copy" : "copies");
        else printf("goal: %d %s of every file, in %d different places\n", t.copies, t.copies == 1 ? "copy" : "copies", t.places);
    } else if (strcmp(cmd, "sets") == 0) {
        bd_set_progress sets[16];
        int n = 0;
        /* Which drives are plugged in, so its read-back hint names one that
         * is (critique 0.25.0, 22). */
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        if (bd_backup_sets(cat, sets, 16, &n) != BD_OK) return die(cat, "cannot work out the backup sets");
        /* What the bars cannot count (critique 0.26.0, 1, 7, 8, 25). */
        bd_unseen us;
        if (bd_unseen_get(cat, 0, &us) != BD_OK) memset(&us, 0, sizeof(us));
        if (g_json) {
            static bd_set_drive sd[256];
            int nsd = 0;
            if (bd_backup_set_drives(cat, sd, 256, &nsd) != BD_OK) return die(cat, "cannot work out the backup sets");
            J_ARR(NULL);
            for (int i = 0; i < n && i < 16; i++) {
                const bd_set_progress *p = &sets[i];
                J_OBJ(NULL);
                j_int("set", p->set);
                j_int("files_done", p->files_done);
                j_int("files_total", p->files_total);
                j_int("bytes_done", p->bytes_done);
                j_int("bytes_total", p->bytes_total);
                j_int("roots_not_scanned", us.roots_not_scanned);
                j_int("roots_held", us.roots_held);
                unseen_json(&us);
                j_int("files_read_back", p->files_read_back);
                j_int("bytes_read_back", p->bytes_read_back);
                /* Its drives, with their own copies not read back. */
                J_ARR("drives");
                for (int d = 0; d < nsd; d++) {
                    if (sd[d].set != p->set) continue;
                    J_OBJ(NULL);
                    j_str("drive", label_of(cat, sd[d].media_id));
                    j_int("files", sd[d].files);
                    j_int("files_read_back", sd[d].files - sd[d].files_unread);
                    J_END();
                }
                J_END_ARR();
                J_END();
            }
            J_END_ARR();
        } else {
            print_sets(sets, n < 16 ? n : 16);
            say_scan_when(cat);
            say_looked_when(cat);
        }
        if (unseen_any(&us)) say_unseen(cat, &us, 5, msg_out());
        if (!g_json) bd_list_source_rows(cat, stopped_root_line, NULL);
    } else if (strcmp(cmd, "at-risk") == 0) {
        /* BRODALF_PASSPHRASE or --recovery-key unlocks first, as for
         * restore: what needs the passphrase is counted as it is then
         * (full pass 0.23.0, U124). */
        if (unlock_if_given(cat) != 0) { close_cat(cat); return 1; }
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        tell_lost_partners(cat);
        doubt_ctx doubt;
        int doubts = drive_doubts(cat, 1, &doubt);
        /* A stopped root's files are not counted: said (full pass 0.23.0,
         * U123). */
        root_by_id rs = {0};
        rs.id = source_id;
        if (source_id > 0) bd_list_source_rows(cat, root_by_id_cb, &rs);
        if (rs.found && !rs.active)
            fprintf(msg_out(), CATF("note: %s is stopped, so its files are not counted here and get no new copies; to back it "
                                    "up again:  brodalf-cli root-resume <database> %s\n"),
                    rs.name, sh_word(rs.name));
        if (print_risk_stats(cat, source_id, has_flag(argc, argv, "--all"), &doubt) || doubts) problems = 1;
        if (!g_json && !source_id) bd_list_source_rows(cat, stopped_root_line, NULL);
    } else if (strcmp(cmd, "largest") == 0) {
        long long n = 20;
        if (npos && (!parse_whole(pos[0], &n) || n <= 0 || n > 1000000)) {
            fprintf(stderr, "brodalf: largest takes how many to list, a whole number from 1 up (like 20), not \"%s\"\n", pos[0]);
            close_cat(cat);
            return 1;
        }
        int limit = (int)n;
        risk_print rp = {0, 0};
        if (g_json) J_ARR(NULL);
        g_list_keys_max = 0;
        if (!g_json) bd_list_largest(cat, limit, risk_key_cb, NULL);
        bd_status s = bd_list_largest(cat, limit, print_risk, &rp);
        keys_free(&g_list_keys);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list the largest files");
    } else if (strcmp(cmd, "old-versions") == 0) {
        long long n = 20;
        if (npos && (!parse_whole(pos[0], &n) || n <= 0 || n > 1000000)) {
            fprintf(stderr, "brodalf: old-versions takes how many to list, a whole number from 1 up (like 20), not \"%s\"\n", pos[0]);
            close_cat(cat);
            return 1;
        }
        int limit = (int)n;
        versions_print vp;
        memset(&vp, 0, sizeof(vp));
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_version_space(cat, limit, print_version_space, &vp);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list the older versions");
        if (!g_json && !vp.shown) puts("No file has an older version on your drives yet.");
        else if (!g_json && vp.bytes < WORTH_LEAVING_OUT)
            puts("None of them takes much space: there is nothing to gain by leaving one out of the backups.");
        else if (!g_json)
        {
            /* The first file listed, so the command runs as printed (full
             * pass 0.23.0, U48). */
            char rq[300], pq[1100];
            snprintf(rq, sizeof(rq), "%s", sh_word(vp.root));
            snprintf(pq, sizeof(pq), "%s", sh_word(vp.path));
            /* As a command to paste; the rule goes in the root's own list,
             * which skip --root shows (critique 0.25.0, 27). */
            printf(CATF("To stop backing one up, like the first: brodalf-cli skip <database> --root %s --add %s\n"
                        "Nothing is deleted: the copies already on your drives stay there and still restore, and\n"
                        "brodalf-cli skip <database> --root %s shows the rule.\n"), rq, pq, rq);
        }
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
            if (!confirm_typed(argc, argv, q)) { close_cat(cat); return 1; }
            if (bd_media_remove_leftovers(cat, media_id, &removed) != BD_OK) return die(cat, "cannot remove the half-written files");
        }
        /* Named like half-written ones, and spared. */
        int64_t kept_bytes = 0, kept_whole = bd_media_leftovers_kept(cat, media_id, &kept_bytes);
        if (g_json) {
            J_OBJ(NULL);
            j_str("drive", label);
            j_int("leftovers", n);
            j_int("leftover_bytes", bytes);
            j_int("removed", removed);
            j_int("may_be_whole", kept_whole);
            J_ARR("files_matching_nothing");
            bd_list_unlisted(cat, media_id, unlisted_json_cb, NULL);
            J_END_ARR();
            J_END();
        } else if (!n && !kept_whole) {
            printf("no half-written files on \"%s\"\n", label);
        } else if (!n) {
            /* Said below. */
        } else if (remove) {
            printf(removed == 1 ? "Removed %lld half-written file from the drive.\n" : "Removed %lld half-written files from the drive.\n",
                   (long long)removed);
            /* Those written to in the last minutes stay: a copy may still
             * be writing them (critique 0.23.0, U08). */
            int64_t left = 0;
            if (removed < n && bd_media_leftovers(cat, media_id, &left, NULL) == BD_OK && left > 0)
                printf(left == 1 ? "%lld more was written to in the last minutes, so it stays for now: a copy may still be writing it.\n"
                                 : "%lld more were written to in the last minutes, so they stay for now: a copy may still be writing "
                                   "them.\n",
                       (long long)left);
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
        if (!g_json && kept_whole) {
            human_bytes(kept_bytes, size, sizeof(size));
            printf(kept_whole == 1 ? "%s (%s) named like that may be a whole copy, and is never removed: "
                                   : "%s (%s) named like that may be whole copies, and are never removed: ",
                   count_of(kept_whole, "file", "files"), size);
            if (bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat)) puts("with the passphrase BRODALF can tell");
            else printf("bring in what the drive knows first:\n  brodalf-cli take-in %s %s\n", CATT("<database>"), sh_word(label));
        }
        bd_unlisted ul;
        for (int64_t at = 0; !g_json && bd_unlisted_next(cat, at, &ul); at = ul.media_id) {
            if (ul.media_id != media_id) continue;
            printf("%s on \"%s\" %s no version of a file that this database knows, in\n%s\n", count_of(ul.unknown, "file", "files"), label, ul.unknown == 1 ? "is" : "are", ul.folder);
            unlisted_shown all = {stdout, 0, 0};
            bd_list_unlisted(cat, media_id, unlisted_cb, &all);
        }
        save = 1;
    } else if (strcmp(cmd, "drives") == 0) {
        /* Which drives are plugged in, as need finds them, so connected
         * says the same in every command (full pass 0.23.0, U136). */
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        if (g_json) J_ARR(NULL);
        bd_list_media(cat, print_drive, cat);
        if (g_json) J_END_ARR();
        else {
            /* As status says it, not nothing (critique 0.26.0, 47). */
            int any = 0;
            bd_list_media_light(cat, any_media_cb, &any);
            if (!any) puts(CATT("no drives yet (drive <database> <drive folder> <name> sets one up)"));
            older_note(cat);
        }
        /* Which disk a drive is on is told by plugging it in once, and a
         * drive found wiped stays so once unplugged: what need, at-risk,
         * status and drives see of that is kept, as for tree and preview
         * (fix check 0.26.0, 4 and 20). */
    } else if (strcmp(cmd, "drive-location") == 0 || strcmp(cmd, "drive-rename") == 0) {
        int rename = strcmp(cmd, "drive-rename") == 0;
        if (npos < (rename ? 2 : 1)) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        /* Its name, also when it was given by the folder it is plugged in
         * at (UX review 0.19.0, 35). */
        char was_name[256];
        snprintf(was_name, sizeof(was_name), "%s", label_of(cat, id));
        /* An empty new name is said to be empty, and the name it has
         * already changes nothing (full pass 0.23.0, U55, U120). */
        if (rename && !*pos[1]) return refuse(cat, "the new name is empty: give the drive a name; nothing was changed");
        if (rename && strcmp(was_name, pos[1]) == 0) {
            if (g_json) { J_OBJ(NULL); j_bool("changed", 0); J_END(); }
            else printf("\"%s\" is already called that; nothing was changed\n", was_name);
            close_cat(cat);
            return 0;
        }
        /* Empty text (or only spaces) clears it, as no text does (critique
         * 0.25.0, 39). */
        int has_text = npos > 1 && pos[1][strspn(pos[1], " \t")];
        bd_status s = rename ? bd_media_rename(cat, id, pos[1]) : bd_media_set_location(cat, id, has_text ? pos[1] : NULL);
        if (s == BD_ERR_EXISTS || s == BD_ERR_INVALID) return refuse(cat, bd_catalog_error(cat));
        if (s != BD_OK) return die(cat, "cannot change the drive");
        SAVE_FIRST();
        if (g_json) { J_OBJ(NULL); j_bool("changed", 1); J_END(); }
        else if (rename) printf("renamed \"%s\" to \"%s\"\n", was_name, pos[1]);
        else if (has_text) printf("\"%s\" is kept in: %s\n", was_name, pos[1]);
        else printf("cleared where \"%s\" is kept\n", was_name);
        save = 1;
    } else if (strcmp(cmd, "drive-lost") == 0) {
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        char name[256];
        snprintf(name, sizeof(name), "%s", label_of(cat, id));
        bd_other_disk od;
        if (other_disk_named(cat, name, &od) == id) {
            char oq[1200], alone[200] = "";
            if (od.only_there) snprintf(alone, sizeof(alone), " %s on it and on no drive of yours, and cannot be\nrestored then.", count_of(od.only_there, "version of a file is", "versions of files are"));
            snprintf(oq, sizeof(oq), "Mark \"%s\", the other disk with the ID of \"%s\", as %s?%s\nNothing is deleted, and \"%s\" stays as it is; drive-found undoes this.",
                     name, od.drive, pos[1], alone, od.drive);
            if (!confirm_typed(argc, argv, oq)) { close_cat(cat); return 1; }
            if (bd_media_mark_lost(cat, id, pos[1]) != BD_OK) return die(cat, "cannot mark the disk");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            if (g_json) { J_OBJ(NULL); j_str("drive", name); j_str("lost", pos[1]); j_int("versions_only_there", od.only_there); J_END(); }
            else printf("\"%s\" is marked %s: nothing is restored from it unless it is plugged in\n", name, pos[1]);
            set_cat(NULL);
            close_cat(cat);
            return 0;
        }
        wiped_ctx lw;
        memset(&lw, 0, sizeof(lw));
        lw.id = id;
        bd_list_media(cat, wiped_cb, &lw);
        int place = lw.found && lw.secondary;
        char impact[1600], q[2400];
        bd_lost_impact li;
        memset(&li, 0, sizeof(li));
        impact[0] = '\0';
        /* An extra place's copies never count toward the copies you want:
         * losing it leaves no file a copy fewer (critique 0.22.0, 28). */
        if (!place) lost_impact_line(cat, id, &li, impact, sizeof(impact));
        /* The files as they are now, counted (critique 0.26.0, 94). */
        char now_line[500] = "";
        if (!place && li.files_short) {
            snprintf(now_line, sizeof(now_line), "\n%s then short of the copies you want and copied again",
                     count_of(li.files_short, "file is", "files are"));
            if (li.files_none)
                snprintf(now_line + strlen(now_line), sizeof(now_line) - strlen(now_line), "; %lld of them %s no copy that counts on any other drive",
                         (long long)li.files_none, li.files_none == 1 ? "has" : "have");
            strcat(now_line, ".");
        }
        /* The drives on its disk: if the disk went, so did they, and their
         * copies count until they are marked too (critique 0.25.0, W2;
         * answer 64). */
        char partners[1200] = "", partner_line[1600] = "";
        int np = place ? 0 : bd_media_disk_partners(cat, id, partners, sizeof(partners));
        if (np)
            snprintf(partner_line, sizeof(partner_line),
                     "\nIt is on the same disk as %s %s. If the whole disk is %s, %s went with it: %s copies still\n"
                     "count until %s marked too (drive-lost for %s).",
                     np == 1 ? "the drive" : "the drives", partners, pos[1], np == 1 ? "that drive" : "those drives",
                     np == 1 ? "its" : "their", np == 1 ? "it is" : "they are", np == 1 ? "it" : "each");
        if (place)
            snprintf(q, sizeof(q), "Mark the extra place \"%s\" as %s? BRODALF stops copying starred files there. Its copies\n"
                                   "never counted toward the copies you want, so no file is left with fewer copies that count,\n"
                                   "and nothing needs backing up again because of it. Nothing there is deleted; drive-found\n"
                                   "undoes this.",
                     name, pos[1]);
        else
            snprintf(q, sizeof(q), "Mark \"%s\" as %s? Its copies will stop counting, and the current versions of what it held\n"
                                   "will be backed up again to your other drives.%s%s%s%s Nothing is deleted; drive-found undoes this.",
                     name, pos[1], now_line, impact[0] ? "\n" : "", impact, partner_line);
        if (!confirm_typed(argc, argv, q)) { close_cat(cat); return 1; }
        if (bd_media_mark_lost(cat, id, pos[1]) != BD_OK) return die(cat, "cannot mark the drive");
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        if (g_json) {
            J_OBJ(NULL);
            j_str("drive", name);
            j_str("lost", pos[1]);
            j_int("files_short", li.files_short);
            j_int("files_no_copy", li.files_none);
            j_int("old_versions", li.old_versions);
            j_int("deleted", li.deleted);
            j_int("old_versions_short", li.old_versions_short);
            j_int("deleted_short", li.deleted_short);
            j_int("old_versions_none", li.old_versions_none);
            j_int("deleted_none", li.deleted_none);
            J_END();
        } else {
            if (place) printf("the extra place \"%s\" is marked %s; BRODALF no longer copies starred files there, and no file has\n"
                              "fewer copies that count\n", name, pos[1]);
            else printf("\"%s\" is marked %s; need says what to back up again, and to which drive\n", name, pos[1]);
            if (now_line[0]) printf("%s\n", now_line + 1);
            if (impact[0]) printf("%s\n", impact);
            if (np)
                printf(CATF("It is on the same disk as %s %s, whose copies still count. If the whole disk is %s, mark %s too:\n"),
                       np == 1 ? "the drive" : "the drives", partners, pos[1], np == 1 ? "it" : "each");
            if (np) {
                /* A name never holds a double quote (U120): each is the
                 * text between a pair of them. */
                char one[1200];
                snprintf(one, sizeof(one), "%s", partners);
                for (char *t = strchr(one, '"'); t;) {
                    char *e = strchr(t + 1, '"');
                    if (!e) break;
                    *e = '\0';
                    printf(CATF("  brodalf-cli drive-lost <database> %s %s\n"), sh_word(t + 1), pos[1]);
                    t = strchr(e + 1, '"');
                }
            }
        }
        save = 1;
    } else if (strcmp(cmd, "drive-found") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        wiped_ctx was;
        memset(&was, 0, sizeof(was));
        was.id = id;
        bd_media_get(cat, id, 1, wiped_cb, &was);
        if (was.lost && bd_other_disk_of(cat, id)) {
            if (bd_media_found(cat, id) != BD_OK) return die(cat, "cannot change the disk");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            if (g_json) { J_OBJ(NULL); j_str("drive", was.label); j_str("lost", ""); J_END(); }
            else printf("\"%s\" is no longer marked lost: a restore says when to plug it in\n", was.label);
            set_cat(NULL);
            close_cat(cat);
            return 0;
        }
        if (!was.lost) {
            /* Nothing to undo: said so, and nothing changed (UX review D). */
            if (g_json) { J_OBJ(NULL); j_str("drive", was.label); j_bool("changed", 0); J_END(); }
            else printf("\"%s\" is not marked lost or broken; nothing to do\n", was.label);
            close_cat(cat);
            return 0;
        }
        if (bd_media_found(cat, id) != BD_OK) return die(cat, "cannot change the drive");
        int64_t up[64];
        connect_plugged_as(cat, up, 64, 1);
        bd_media_note_wiped(cat); /* its disk may be there, formatted */
        if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
        bd_media_status ms;
        memset(&ms, 0, sizeof(ms));
        if (bd_media_status_light(cat, id, &ms) != BD_OK) ms.last_check_ms = 0;
        if (g_json) { J_OBJ(NULL); j_str("drive", was.label); j_str("lost", ""); j_int("last_check_ms", ms.last_check_ms); J_END(); }
        else {
            /* Its name, not the folder it was given by; the command to
             * check it with as it can be pasted (UX review 0.19.0, 35). */
            char when[32];
            format_day(ms.last_check_ms, when, sizeof(when));
            /* Back, but still not counted for another reason: said, with
             * what makes it count (critique 0.23.0, U13). */
            wiped_ctx now;
            memset(&now, 0, sizeof(now));
            now.id = id;
            bd_list_media(cat, wiped_cb, &now);
            char there[NOTE_CAP] = "";
            bd_drive_now is = bd_media_look(cat, id);
            if (now.uncounted == 10)
                printf("\"%s\" is no longer marked lost. Plug it in once, so that BRODALF sees that it is another disk than the one that\n"
                       "looks like it: its copies count from then on.\n", was.label);
            else if (now.uncounted > 4 && drive_there_line(cat, id, is, there, sizeof(there)))
                printf("\"%s\" is no longer marked lost, but its copies do not count:\n%s\n", was.label, there);
            else if (now.uncounted == 4) {
                printf(CATF("\"%s\" is no longer marked lost, but it failed its drive test, so its copies still do not count and\n"
                            "nothing is backed up to it. Test it again; once it passes, they count:\n"
                            "  brodalf-cli drive-test <database> \"%s\" write\n"),
                       was.label, was.label);
            } else {
                printf(CATF("\"%s\" %s, its copies as they were when it went. %s%s%s\n"
                            "To be sure they are still good, check every copy on it:\n"
                            "  brodalf-cli check <database> \"%s\"\n"),
                       was.label, now.uncounted ? "is no longer marked lost" : "counts again",
                       ms.last_check_ms > 0 ? "They were last checked " : "They were never checked",
                       ms.last_check_ms > 0 ? when : "",
                       ms.last_check_ms > 0 ? (ms.copies_never_read ? ", but some never were." : ".") : " since they were written.", was.label);
                if (now.uncounted == 1)
                    printf("Its copies still do not count: it is on the same disk as your files (drives says why).\n");
                else if (now.uncounted == 2)
                    printf("Its copies still do not count: its health data says its disk is failing (drives says why).\n");
            }
        }
        save = 1;
    } else if (strcmp(cmd, "passphrase") == 0) {
        if ((rc_drv = connect_drives(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
        g_setting_passphrase = 1;
        if (ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
        int changing = bd_catalog_has_passphrase(cat);
        char pass[512];
        if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
        bd_status s = bd_catalog_set_passphrase(cat, pass);
        memset(pass, 0, sizeof(pass));
        if (s != BD_OK)
            return fail(cat, s, changing ? "the passphrase was not changed: the earlier one still opens the database" : "no passphrase was set");
        SAVE_FIRST();
        fprintf(msg_out(), "passphrase set\n");
        if (!changing) suggest_recovery_key(cat);
        /* The drives plugged in get a copy with it now (UX review 0.20.0, 3). */
        if (changing && !opt(argc, argv, "--drive")) {
            int64_t plugged[64];
            connect_plugged(cat, plugged, 64);
        }
        int copied = 0, failed = changing ? copy_db_to_drives(cat, "the new passphrase", &copied) : 0;
        int earlier = changing && !g_json ? say_earlier_pass(cat) : 0;
        if (changing && !copied && !failed && !earlier)
            fprintf(msg_out(), "note: your drives get a copy of the database with the new passphrase at their next backup; until "
                               "then the copy on each opens with the earlier one.\n");
        if (changing && !g_json) report_earlier_copies(cat, 1);
        if (g_json) {
            J_OBJ(NULL);
            j_bool("passphrase", 1);
            j_int("drives_copied", copied);
            j_int("drives_failed", failed);
            if (changing) say_earlier_pass(cat);
            if (changing) report_earlier_copies(cat, 1);
            J_END();
        }
        if (failed) problems = 1;
        save = 1;
    } else if (strcmp(cmd, "recovery-key") == 0 || strcmp(cmd, "sheet") == 0) {
        int make = strcmp(cmd, "recovery-key") == 0;
        const char *sheet = make ? opt(argc, argv, "--sheet") : (npos ? pos[0] : NULL);
        if (!make && !sheet) { usage(); close_cat(cat); return 1; }
        char key[BD_RECOVERY_KEY_SIZE] = "";
        int copied = 0, failed = 0, kept = 0, first_key = 0, unshown = 0, unplaced = 0, never_shown = 0;
        if (make) {
            if (!bd_catalog_has_passphrase(cat)) return refuse(cat, "set a passphrase first: a recovery key is a second way to unlock it");
            /* The key there now may be written down or printed: replaced
             * only when the user says so (UX review D). One that was never
             * shown, because the run that made it was cut off just after,
             * nobody has: it is replaced without asking (full pass
             * 0.23.0, U152). */
            int had_key = bd_catalog_has_recovery_key(cat);
            unshown = had_key && bd_catalog_recovery_key_unshown(cat);
            first_key = !had_key;
            if (unshown)
                fprintf(msg_out(), "note: the recovery key made last time may never have been shown: the command that made it "
                                   "was cut off. A new one is made now, without asking.\n");
            if (had_key && !unshown &&
                !confirm_typed(argc, argv,
                               "this database has a recovery key already. A new one replaces it: new copies of the database "
                               "open only with the new key, while copies saved on your drives before now still open with the "
                               "old one. Make a new one?")) {
                fprintf(stderr, "brodalf: no recovery key was made; the one there still works\n");
                close_cat(cat);
                return 1;
            }
            if ((rc_drv = connect_drives(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
            if (ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
            /* Inside a backup root the next backup would copy the sheet, key
             * and all, to the drives, where nothing is ever deleted. Asked
             * before the key is made, so a no leaves the old key working. */
            char q[1400];
            int away = sheet ? sheet_gives_key_away(cat, sheet, q, sizeof(q)) : 0;
            if (away && !confirm_key_place(argc, argv, q)) {
                fprintf(stderr, "brodalf: no recovery key was made; give --sheet a file %s\n",
                        away == 1 ? "outside your backup roots" : away == 2 ? "that is not on a backup drive" : "outside your extra places");
                close_cat(cat);
                return 1;
            }
            /* The drives plugged in get a copy with the key below, so a
             * recovery from them takes it (UX review 0.20.0, 3). Found
             * before the sheet is written, which says which drives get the
             * key (full pass 0.23.0, U108). */
            if (!opt(argc, argv, "--drive")) {
                int64_t plugged[64];
                connect_plugged(cat, plugged, 64);
            }
            /* With --sheet the sheet is written first, and the key replaces
             * the old one only once it is on it: a sheet that cannot be
             * written changes nothing. The sheet keeps a name of its own
             * until the database has its key, so a run cut short before
             * leaves no sheet whose key opens nothing (U200). */
            char *staged = NULL;
            if (sheet && bd_catalog_new_recovery_sheet_staged(cat, sheet, key, &staged) != BD_OK)
                return die(cat, "cannot write the recovery sheet, so no recovery key was made (an earlier one still works)");
            if (!sheet && bd_catalog_make_recovery_key(cat, key) != BD_OK)
                return die(cat, "no recovery key was made (an earlier one still works)");
            /* The database has it: the sheet takes its name, and the key is
             * said before anything else is done (the copies to the drives),
             * so a run cut short after this has shown it (U152). Then that is
             * noted. */
            if (staged && bd_recovery_sheet_place(cat, staged, sheet) != BD_OK) {
                fprintf(stderr, "brodalf: %s: note the key below\n", bd_catalog_error(cat));
                problems = 1;
                unplaced = 1;
            } else if (staged) {
                bd_recovery_sheet_tidy(cat, sheet);
            }
            free(staged);
            if (!g_json) {
                say_new_recovery_key(key, first_key);
                fflush(stdout);
            }
            bd_catalog_set_recovery_key_shown(cat);
            SAVE_FIRST();
            failed = copy_db_to_drives(cat, "the new recovery key", &copied);
            if (failed) problems = 1;
            save = 1;
        } else if (sheet) {
            /* A file there may be the only sheet with the recovery key that
             * works now: never written over (full pass 0.23.0, U05). */
            if (path_exists(sheet)) {
                fprintf(stderr, "brodalf: %s is already there, and may be the sheet of the recovery key that works now: "
                                "give the sheet a file name that is not there yet (no sheet was written)\n", sheet);
                close_cat(cat);
                return 1;
            }
            /* An encrypted catalog keeps its recovery key: the sheet gets
             * the same key again, and nothing changes. */
            kept = bd_catalog_has_kept_recovery_key(cat) && bd_catalog_is_unlocked(cat) &&
                   bd_catalog_kept_recovery_key(cat, key) == BD_OK;
            /* With the key on it, asked as recovery-key --sheet asks (U35). */
            char q[1400];
            int away = kept ? sheet_gives_key_away(cat, sheet, q, sizeof(q)) : 0;
            if (away && !confirm_key_place(argc, argv, q)) {
                memset(key, 0, sizeof(key));
                fprintf(stderr, "brodalf: no sheet was written; give it a file %s\n",
                        away == 1 ? "outside your backup roots" : away == 2 ? "that is not on a backup drive" : "outside your extra places");
                close_cat(cat);
                return 1;
            }
            if (bd_write_recovery_sheet(cat, sheet, kept ? key : NULL) != BD_OK) {
                memset(key, 0, sizeof(key));
                return die(cat, "cannot write the recovery sheet");
            }
            /* A key never shown is on a sheet now (U152). */
            if (kept && bd_catalog_recovery_key_unshown(cat)) {
                bd_catalog_set_recovery_key_shown(cat);
                never_shown = 1;
                save = 1;
            }
        }
        if (g_json) {
            J_OBJ(NULL);
            if (make) {
                j_str("recovery_key", key);
                j_int("drives_copied", copied);
                j_int("drives_failed", failed);
                say_earlier_pass(cat);
            }
            if (sheet) j_str("sheet", sheet);
            if (sheet && !make) j_bool("recovery_key_on_sheet", kept);
            J_END();
        } else {
            /* The drives and places not plugged in, by name (U109). */
            if (make) {
                char names[1200];
                if (not_plugged_names(cat, names, sizeof(names)))
                    fprintf(msg_out(), "note: not plugged in now: %s. They get this key at their next backup; until then their "
                                       "copies of the database open only with %s.\n",
                            names, first_key ? "your passphrase" : "your passphrase or the old key");
                /* One not backed up to since the passphrase changed opens
                 * with neither (critique 0.26.0, 23). */
                say_earlier_pass(cat);
            }
            if (unplaced)
                fprintf(stderr, "brodalf: the recovery sheet is not in its place: the key above is the one that works now\n");
            else if (sheet && make)
                printf("wrote the recovery sheet to %s; print it and keep it somewhere safe, away from the drives and the PC, "
                       "then delete the file\n", sheet);
            else if (sheet && kept)
                printf("wrote the recovery sheet to %s, with the recovery key the encrypted database keeps (%s); print it and "
                       "keep it somewhere safe, away from the drives and the PC, then delete the file\n",
                       sheet, never_shown ? "made by a run that was cut short, and never shown before: an earlier key no longer works"
                                          : "the same key as before");
            else if (sheet) {
                /* A sheet with no key must never pass for one that has it
                 * (UX review 0.19.0, 6): a key is put on a sheet only when
                 * it is made, or when the encrypted catalog keeps it. */
                printf("wrote the recovery sheet to %s.\nThis sheet has NO recovery key on it. ", sheet);
                if (bd_catalog_recovery_key_unshown(cat))
                    printf("The database's recovery key was never shown: the command that made it was cut off. Make a new one:  "
                           "brodalf-cli recovery-key %s --sheet <new file>\n", sh_word(path));
                else if (bd_catalog_has_recovery_key(cat))
                    printf("The database's recovery key is only on the sheet printed when the key was made (or where you\n"
                           "noted it when it was shown): keep that one.\n"
                           "To get a sheet with a key on it, make a new key:  brodalf-cli recovery-key %s --sheet <new file>\n",
                           sh_word(path));
                else
                    printf("There is no recovery key yet. To make one, with a sheet:  brodalf-cli recovery-key %s --sheet <new file>\n",
                           sh_word(path));
                printf("Keep the sheet somewhere safe, away from the drives and the PC, then delete the file.\n");
            }
        }
        memset(key, 0, sizeof(key));
    } else if (strcmp(cmd, "encrypt-catalog") == 0) {
        if (npos < 1 || (strcmp(pos[0], "on") != 0 && strcmp(pos[0], "off") != 0)) {
            if (npos < 1) usage_because("say on or off");
            else on_off_because(pos[0], "the database", NULL);
            close_cat(cat);
            return 1;
        }
        int on = strcmp(pos[0], "on") == 0;
        if (!bd_catalog_file_encrypted(cat) == !on) {
            /* What turning it on said still holds, and a run cut off just
             * after never said it: said again (critique 0.23.0, U155). */
            if (g_json) {
                J_OBJ(NULL);
                j_bool("encrypted", on);
                j_bool("changed", 0);
                /* What the words say, for a script too (critique 0.25.0, 56). */
                if (on) j_bool("scripts_need_passphrase", 1);
                if (on && bd_catalog_is_unlocked(cat)) report_earlier_copies(cat, 0);
                J_END();
            } else {
                printf("%s; nothing to do\n", on ? "the database file is encrypted already" : "the database file is not encrypted");
                if (on)
                    printf("Every command needs the passphrase to open the database. A script or scheduled task, with no\n"
                           "terminal to ask on, needs BRODALF_PASSPHRASE set, or it stops and backs up nothing, also to plain\n"
                           "drives.\n");
                if (on && bd_catalog_is_unlocked(cat)) report_earlier_copies(cat, 0);
            }
            close_cat(cat);
            return 0;
        }
        if (on && !bd_catalog_has_passphrase(cat)) return refuse(cat, CATT("set a passphrase first (brodalf-cli passphrase <database>)"));
        if (on && ensure_unlocked(cat) != 0) { close_cat(cat); return 1; }
        /* Turned off, the recovery key an encrypted database keeps goes: a
         * plain file never holds it (critique 0.26.0, 71). */
        int key_kept = !on && bd_catalog_has_kept_recovery_key(cat);
        if (bd_catalog_set_file_encrypted(cat, on) != BD_OK) return die(cat, "cannot change database encryption");
        SAVE_FIRST();
        if (g_json) {
            J_OBJ(NULL);
            j_bool("encrypted", on);
            /* The warnings the words give, as fields (critique 0.25.0, 56):
             * every command now needs the passphrase, and, turned off, the
             * drives whose new copies of the database are plain. */
            if (on) j_bool("scripts_need_passphrase", 1);
            if (on) report_earlier_copies(cat, 0);
            if (!on) {
                J_ARR("plain_copies_to");
                bd_list_media_light(cat, plain_drive_json_cb, NULL);
                J_END_ARR();
                j_bool("recovery_key_no_longer_kept", key_kept);
            }
            J_END();
        } else {
            printf("the database file is %s\n",
                   on ? "encrypted from now on, and so is every copy of it put on a drive or extra place from now on"
                      : "no longer encrypted");
            /* Without the passphrase nothing opens it now, plain drives
             * or not (critique 0.22.0, 14). */
            if (on)
                printf("Every command now needs the passphrase to open the database. A script or scheduled task, with no\n"
                       "terminal to ask on, needs BRODALF_PASSPHRASE set, or it stops and backs up nothing, also to plain\n"
                       "drives.\n");
            if (on) report_earlier_copies(cat, 0);
            if (key_kept)
                printf("The database kept its recovery key, to print a sheet again: a file that is not encrypted never holds it, so\n"
                       "it is gone from the database. The key itself still works: keep the sheet, or the note, it is on. If you\n"
                       "have neither, make a new one:  brodalf-cli recovery-key %s --sheet <new file>\n", sh_word(path));
            /* Turned off: where the copies are readable from now on (full
             * pass 0.23.0, U69). */
            char names[1200];
            if (!on && plain_drive_names(cat, names, sizeof(names)))
                printf("From now on the copies of the database put on the drives and extra places that are not encrypted are\n"
                       "not encrypted either: anyone who has one can read every file name in your backup roots. They are: %s.\n",
                       names);
        }
        save = 1;
    } else if (strcmp(cmd, "drive-test") == 0) {
        const char *step = npos >= 2 ? pos[1] : "";
        if (npos < 1 || (*step && strcmp(step, "write") != 0 && strcmp(step, "read") != 0 && strcmp(step, "remove") != 0 &&
                         strcmp(step, "unreadable") != 0)) {
            /* The word that is wrong, with the one meant (full pass
             * 0.23.0, U123). */
            if (npos >= 2) {
                static const char *const steps[] = {"write", "read", "remove", "unreadable"};
                const char *guess = nearest(step, steps, 4);
                char why[300];
                snprintf(why, sizeof(why), "there is no step \"%s\"%s%s%s: after the drive comes write, read, remove or unreadable",
                         step, guess ? " (did you mean " : "", guess ? guess : "", guess ? "?)" : "");
                usage_because(why);
            } else usage();
            close_cat(cat);
            return 1;
        }
        int64_t id = 0;
        if (!*step || strcmp(step, "unreadable") == 0) {
            if (!(id = media_id_by_label(cat, pos[0]))) { close_cat(cat); return 1; }
            /* Test files left on it are seen only on a drive that is
             * connected (critique 0.26.0, 31). */
            int64_t plugged_now[64];
            if (!*step) connect_plugged_as(cat, plugged_now, 64, 1);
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
            /* Not on the files' disk or a RAM disk unless asked for in so
             * many words (critique 0.23.0, U14). */
            const char *pointless = drive_test_pointless(cat, id);
            if (pointless && !has_flag(argc, argv, "--anyway")) {
                fprintf(stderr, "brodalf: \"%s\" was not tested: %s. Add --anyway to test it all the same\n", label, pointless);
                fail_kind("refused");
                close_cat(cat);
                return 1;
            }
            /* No room to test is said before yes is asked for (critique
             * 0.21.0, 32). */
            int64_t room = 0;
            bd_status rs = bd_drive_test_room(cat, id, &room);
            if (rs == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (rs == BD_ERR_INVALID || rs == BD_ERR_NOT_FOUND) return drive_refused(cat, rs);
            if (rs != BD_OK) return die(cat, "cannot read how much free space the drive has");
            char q[1200], roomt[32];
            human_bytes(room, roomt, sizeof(roomt));
            snprintf(q, sizeof(q),
                     "Test \"%s\"? Its free space, less what BRODALF keeps free on it, is filled with %s of test data\n"
                     "(BRODALF's own files, in their own folder); then you unplug it, plug it in again and read the test\n"
                     "data back. Writing takes about as long as copying that much. If the drive holds less than it says,\n"
                     "the test data may land on what is already on it, BRODALF's copies too: that is what the test finds out.",
                     label, roomt);
            if (!confirm_typed(argc, argv, q)) { close_cat(cat); return 1; }
            bd_status s = bd_drive_test_write(cat, id, &st, log_line, NULL);
            if (s == BD_ERR_CANCELLED) {
                clear_progress();
                fprintf(msg_out(), "drive test stopped; its test data was removed again\n");
                fail_kind("stopped");
                set_cat(NULL);
                if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
                close_cat(cat);
                return 3;
            }
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s == BD_ERR_INVALID || s == BD_ERR_NOT_FOUND) return drive_refused(cat, s);
            if (s != BD_OK) return die(cat, "cannot write the test data");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            human_bytes(st.bytes_written, a, sizeof(a));
            human_bytes(st.bytes_planned, b, sizeof(b));
            if (g_json) {
                J_OBJ(NULL);
                j_str("drive", label);
                j_str("drive_test", st.write_failed ? "failed" : "waiting");
                j_int("bytes_planned", st.bytes_planned);
                j_int("bytes_written", st.bytes_written);
                j_int("files", st.files);
                j_bool("cut_short", st.full_early);
                j_bool("full_early", st.full_early);
                j_bool("write_failed", st.write_failed);
                J_END();
            } else if (st.write_failed) {
                printf(CATF("\"%s\" FAILED the drive test: it refused the test data after %s of %s. Its copies do not count and\n"
                       "nothing is backed up to it; drive-lost <database> \"%s\" broken marks it broken.\n"),
                       label, a, b, label);
            } else {
                printf("wrote %s of test data to \"%s\" in %s", a, label, count_of(st.files, "file", "files"));
                if (st.full_early)
                    printf(" (the drive was full before the %s it said it had free, so this is not a full\n"
                           "test: reading it back can show a fault, but the drive cannot pass)", b);
                printf(CATF(".\nNow unplug the drive, plug it in again and read the test data back:\n"
                            "  brodalf-cli drive-test <database> \"%s\" read\n"
                            "Nothing is backed up to it until then (drive-test <database> \"%s\" remove takes the test data off).\n"),
                       label, label);
            }
            if (st.write_failed) problems = 1;
        } else if (strcmp(step, "read") == 0) {
            if (ti.state != BD_DRIVE_TEST_WAITING) {
                char m[600];
                snprintf(m, sizeof(m), CATF("no test data waits on this drive: drive-test <database> \"%s\" write starts a test"),
                         label);
                /* That answers a test cut short before it wrote any: its
                 * notice goes (critique 0.23.0, U222). */
                forget_cut(cat);
                return refuse(cat, m);
            }
            bd_status s = bd_drive_test_read(cat, id, &st, log_line, NULL);
            if (s == BD_ERR_CANCELLED) {
                clear_progress();
                fprintf(msg_out(), "drive test stopped; the test data stays on the drive, to be read back again\n");
                fail_kind("stopped");
                set_cat(NULL);
                if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
                close_cat(cat);
                return 3;
            }
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s == BD_ERR_NOT_FOUND && st.data_gone) {
                /* Nothing to read back: the test is forgotten (and saved;
                 * saved again here if that save failed), nothing is said
                 * of the drive. */
                if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
                /* Its "cut short" notice goes with it (critique 0.23.0, U222). */
                forget_cut(cat);
                if (g_json) { J_OBJ(NULL); j_str("drive", label); j_str("drive_test", "gone"); J_END(); }
                else printf(CATF("The test data is gone from \"%s\", so there is nothing to read back; the test is forgotten.\n"
                            "Test it again: brodalf-cli drive-test <database> \"%s\" write\n"),
                            label, label);
                set_cat(NULL);
                close_cat(cat);
                return 2;
            }
            if (s == BD_ERR_INVALID || s == BD_ERR_NOT_FOUND) return drive_refused(cat, s);
            if (s != BD_OK) return die(cat, "cannot read the test data back");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            human_bytes(st.bytes_planned, a, sizeof(a));
            human_bytes(st.bytes_bad, b, sizeof(b));
            human_bytes(st.first_bad_at > 0 ? st.first_bad_at : 0, c, sizeof(c));
            if (g_json) {
                J_OBJ(NULL);
                j_str("drive", label);
                j_str("drive_test", st.passed ? "passed" : st.cut_short ? "cut_short" : "failed");
                j_int("bytes_tested", st.bytes_planned);
                j_int("bytes_meant", st.bytes_meant);
                if (st.failed_covered) j_int("failed_test_bytes", st.failed_covered);
                j_bool("not_unplugged", st.same_plug);
                j_bool("unplugged_unknown", st.plug_unknown);
                j_int("bytes_good", st.bytes_good);
                j_int("bytes_bad", st.bytes_bad);
                j_int("first_bad_at", st.first_bad_at);
                j_int("files_left", st.files_left);
                J_END();
            } else if (st.passed) {
                printf("\"%s\" passed the drive test: all %s of test data read back as written, so it holds what it says.\n"
                       "Its test data was removed.\n",
                       label, a);
            } else if (st.failed_covered) {
                human_bytes(st.failed_covered, b, sizeof(b));
                printf(CATF("\"%s\" stays FAILED: this test's %s read back as written, but the test it failed covered %s, and the\n"
                            "fault may be in what was not tested now. Its copies still do not count. To clear that, free up as much\n"
                            "room on it as then and test it again:\n"
                            "  brodalf-cli drive-test <database> \"%s\" write\n%s"),
                       label, a, b, label, st.files_left ? "" : "Its test data was removed.\n");
            } else if (st.cut_short) {
                human_bytes(st.bytes_meant, b, sizeof(b));
                printf(CATF("Not a full test of \"%s\": writing the test data was cut short after %s of %s. That much read back as\n"
                            "written, but a fault may be in the rest, so the drive did not pass%s. Test it again:\n"
                            "  brodalf-cli drive-test <database> \"%s\" write\n%s"),
                       label, a, b, ti.failed ? ", and it stays FAILED from before" : "", label,
                       st.files_left ? "" : "Its test data was removed.\n");
            } else {
                printf(CATF("\"%s\" FAILED the drive test: %s of the %s of test data read back wrong or not at all (the\n"
                       "first %s into it). The drive holds less than it says: its copies do not count and nothing is\n"
                       "backed up to it. drive-lost <database> \"%s\" broken marks it broken. Its test data was removed.\n"),
                       label, b, a, c, label);
            }
            if (!g_json && st.same_plug && st.passed)
                /* Critique 0.26.0, 46. */
                printf("note: \"%s\" was not unplugged since the test data was written, so part of it may have come from the\n"
                       "drive's own memory: test it again and unplug it before the read for a result to rely on\n", label);
            else if (!g_json && st.plug_unknown && st.passed)
                printf("note: this result counts only if \"%s\" was unplugged after the test data was written: the system does not\n"
                       "tell. If it was not, part of the data may have come from the drive's own memory: test it again and unplug\n"
                       "it before the read\n", label);
            if (!g_json && st.files_left)
                printf(CATF("%lld test file%s could not be removed: drive-test <database> \"%s\" remove tries again\n"),
                       (long long)st.files_left, PL(st.files_left), label);
            if (!st.passed || st.files_left) problems = 1;
        } else if (strcmp(step, "remove") == 0) {
            int64_t removed = 0;
            bd_status s = bd_drive_test_remove(cat, id, &removed);
            if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
            if (s == BD_ERR_INVALID || s == BD_ERR_NOT_FOUND) return drive_refused(cat, s);
            if (s != BD_OK) return die(cat, "cannot remove the test data");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            if (g_json) { J_OBJ(NULL); j_str("drive", label); j_int("removed", removed); J_END(); }
            else printf("removed %s from \"%s\"%s\n", count_of(removed, "test file", "test files"), label,
                        ti.state == BD_DRIVE_TEST_WAITING ? "; its test was not read back" : "");
        } else if (strcmp(step, "unreadable") == 0) {
            if (ti.state != BD_DRIVE_TEST_WAITING) return refuse(cat, "no test data waits on this drive");
            if (bd_drive_test_unreadable(cat, id) != BD_OK) return die(cat, "cannot record the drive test");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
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
                j_int("bytes_meant", ti.bytes_meant);
                j_int("tested_ms", ti.tested_ms);
                j_int("bytes_tested", ti.bytes_tested);
                j_int("bytes_good", ti.bytes_good);
                j_int("bytes_bad", ti.bytes_bad);
                j_int("first_bad_at", ti.first_bad_at);
                j_bool("write_failed", ti.write_failed);
                j_bool("unreadable", ti.unreadable);
                j_int("files_on_drive", ti.files_on_drive);
                j_int("bytes_on_drive", ti.bytes_on_drive);
                J_END();
            } else {
                /* A test that would be refused is not suggested (critique
                 * 0.25.0, 39). */
                int64_t room = 0;
                int no_room = 0;
                if (ti.state == BD_DRIVE_TEST_NONE) {
                    no_room = bd_drive_test_room(cat, id, &room) == BD_ERR_INVALID &&
                              strstr(bd_catalog_error(cat), "no free space to test") != NULL;
                }
                if (no_room)
                    printf("\"%s\" was never tested, and it has no free space to test now, beyond what BRODALF keeps free on it\n"
                           "(reserve_mb): a test needs free space there\n", label);
                else if (ti.state == BD_DRIVE_TEST_NONE)
                    printf(CATF("\"%s\" was never tested (drive-test <database> \"%s\" write)\n"), label, label);
                if (ti.state == BD_DRIVE_TEST_WAITING) {
                    human_bytes(ti.bytes_written, a, sizeof(a));
                    printf("\"%s\": %s of test data waits to be read back", label, a);
                    print_when(", written ", ti.written_ms);
                    if (ti.bytes_meant > ti.bytes_written) {
                        human_bytes(ti.bytes_meant, b, sizeof(b));
                        printf(CATF(".\n  It was cut short: %s were to be written. Reading it back can show a fault, but the drive cannot\n"
                                    "  pass; a full test starts anew: drive-test <database> \"%s\" write. To read what there is"), b, label);
                    }
                    printf(CATF(":\n  unplug it, plug it in again and run drive-test <database> \"%s\" read\n"), label);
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
                char left[600];
                if (test_files_left(cat, id, left, sizeof(left))) printf("%s\n", left);
            }
            if (ti.failed) problems = 1;
            /* Where the test stands is what a "cut short" notice sends
             * here for: said, it goes (critique 0.23.0, U222). */
            forget_cut(cat);
        }
        if (*step) save = 1;
    } else if (strcmp(cmd, "compress") == 0) {
        if (npos < 1 || (npos >= 2 && strcmp(pos[1], "on") != 0 && strcmp(pos[1], "off") != 0)) {
            if (npos < 1) usage();
            else on_off_because(pos[1], "the drive", " (or nothing, to see whether it is on)");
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
                printf("compression %s: %s, %lld changed, %lld could not be; %s of copies take %s on the drive\n",
                       want ? "on" : "off", count_of(cs.files, "file", "files"), (long long)cs.changed, (long long)cs.failed, before,
                       after);
                if (want) puts("copies made from now on are compressed too");
            }
            if (cs.failed) problems = 1;
        }
    } else if (strcmp(cmd, "changed") == 0) {
        /* No drive: against every drive, as a scan's warning counts them
         * (U111: no drive to pick, so none holding an earlier burst). */
        int64_t id = 0;
        if (npos >= 1 && !(id = media_id_by_label(cat, pos[0]))) { close_cat(cat); return 1; }
        int n = 0;
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_changed_on_media(cat, id, print_changed, &n);
        /* And those of an earlier, smaller burst of a mass change, backed
         * up as they are now (critique 0.25.0, 6). */
        int64_t burst = 0;
        if (s == BD_OK) s = bd_list_earlier_burst(cat, NULL, NULL, &burst);
        if (s == BD_OK && burst) {
            if (!g_json)
                printf("%s rewritten in an earlier, smaller burst in the week before and backed up so;\n"
                       "restore --changed puts %s back as %s before it:\n",
                       count_of(burst, "file was", "files were"), burst == 1 ? "it" : "them", burst == 1 ? "it was" : "they were");
            s = bd_list_earlier_burst(cat, print_burst, &n, NULL);
        }
        /* And those deleted earlier, which come back with them. */
        int64_t before = 0;
        if (s == BD_OK) s = bd_list_gone_before(cat, id, NULL, NULL, &before);
        if (s == BD_OK && before) {
            if (!g_json) {
                int64_t went = 0; /* as files came that look encrypted: said below, and not to be called deleted */
                (void)bd_gone_with_change(cat, 0, NULL, 0, &went);
                printf("%s %s from %s earlier, and backups went through since;\n", went ? count_of(before, "file is", "files are") : count_of(before, "file was", "files were"),
                       went ? "gone" : "deleted", before == 1 ? "its folder" : "their folders");
                printf(CATF("restore --changed puts %s back too (if you deleted %s yourself: deleted-ack <database>):\n"),
                       before == 1 ? "it" : "them", before == 1 ? "it" : "them");
            }
            s = bd_list_gone_before(cat, id, print_changed, &n, NULL);
        }
        /* Files that changed and that no scan could read: on no drive as
         * they are now, and what they hold is not known (critique 0.26.0, 1). */
        bd_unseen us;
        memset(&us, 0, sizeof(us));
        if (s == BD_OK) s = bd_unseen_get(cat, 0, &us);
        if (g_json) bd_files_unread(cat, unread_changed_json, NULL);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot list the changed files");
        /* Only changes no drive holds yet are listed: the empty list
         * does not call the drive current when it holds older versions
         * (critique 0.23.0, U23). With no drive (U111), every drive. */
        bd_media_status ms;
        memset(&ms, 0, sizeof(ms));
        if (!g_json && !n) {
            if (id && bd_media_status_get(cat, id, &ms) == BD_OK && ms.files_behind > 0)
                printf("no change that no drive holds yet: the newer versions are on other drives. This drive holds\n"
                       "only an older version of %s: back up to it to bring %s up to date\n",
                       count_of(ms.files_behind, "file", "files"), ms.files_behind == 1 ? "it" : "them");
            else if (unseen_any(&us))
                puts(id ? "no change found in the files this drive holds, as far as the scans could read them"
                        : "no change found in the files your drives hold, as far as the scans could read them");
            else
                puts(id ? "every file this drive holds is as it is now" : "every file your drives hold is as it is now");
        }
        say_scan_when(cat);
        if (!g_json && unseen_any(&us)) say_unseen(cat, &us, 50, stdout);
        if (!g_json && !say_mass_past(cat, 0, NULL)) say_went_with_change(stdout, cat, 0);
    } else if (strcmp(cmd, "backup") == 0 || strcmp(cmd, "check") == 0 || strcmp(cmd, "preview") == 0 ||
               strcmp(cmd, "verify") == 0) {
        int64_t media_id = 0;
        /* Damaged copies of older versions accepted: nothing is read, and
         * the drive need not be plugged in (U30). */
        if (strcmp(cmd, "check") == 0 && has_flag(argc, argv, "--accept-old")) {
            if (npos < 1) { usage(); close_cat(cat); return 1; }
            int64_t id = media_id_by_label(cat, pos[0]);
            if (!id) { close_cat(cat); return 1; }
            int64_t n = 0;
            if (bd_media_accept_old_bad(cat, id, &n) != BD_OK) return die(cat, "cannot accept them");
            if (g_json) {
                J_OBJ(NULL);
                j_int("accepted", n);
                J_END();
            } else if (n) {
                printf("%s of older versions (or of deleted files) on \"%s\" no longer listed as %s; %s stay%s as %s %s\n",
                       count_of(n, "damaged, missing or unreadable copy", "damaged, missing or unreadable copies"), pos[0], n == 1 ? "a problem" : "problems",
                       n == 1 ? "it" : "they", n == 1 ? "s" : "", n == 1 ? "it" : "they", n == 1 ? "is" : "are");
            } else {
                printf("\"%s\" has no damaged, missing or unreadable copies of older versions to accept\n", pos[0]);
            }
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            close_cat(cat);
            return 0;
        }
        int unplugged = 0;
        bd_ransom_info before, after;
        if (bd_ransom_get(cat, &before) != BD_OK) memset(&before, 0, sizeof(before));
        if (strcmp(cmd, "backup") != 0) {
            if (npos < 1) { usage(); close_cat(cat); return 1; }
            bd_other_disk od;
            int64_t other = strcmp(cmd, "preview") == 0 || path_exists(pos[0]) || label_count(cat, pos[0]) ? 0 : other_disk_named(cat, pos[0], &od);
            bd_status cs;
            if (other) {
                /* The other disk of a drive, by its name: read as a drive is. */
                int64_t plugged_now[64];
                connect_plugged_as(cat, plugged_now, 64, 1);
                if (!od.connected && (other_disk_named(cat, pos[0], &od), !od.connected)) {
                    char *m = fmt_new("\"%s\" is not plugged in beside \"%s\": plug both in and check it again, or plug it in alone and check \"%s\" by the folder it is at; "
                                      "nothing was done", pos[0], label_of(cat, bd_other_disk_of(cat, other)), label_of(cat, bd_other_disk_of(cat, other)));
                    int rc = not_available(cat, m ? m : "that disk is not plugged in; nothing was done");
                    free(m);
                    return rc;
                }
                media_id = other;
                cs = BD_OK;
            } else cs = connect_target(cat, pos[0], &media_id);
            /* A preview needs no drive plugged in: it goes by the room the
             * drive had when last seen, as DESIGN says (full pass 0.23.0,
             * U68). */
            if (cs == BD_ERR_NOT_FOUND && strcmp(cmd, "preview") == 0 && !opt(argc, argv, "--id") &&
                label_count(cat, pos[0]) == 1) {
                g_target_kind = 0;
                media_id = media_id_by_label(cat, pos[0]);
                if (media_id) { unplugged = 1; cs = BD_OK; }
            }
            if (cs != BD_OK) return drive_refused(cat, cs);
        }
        if (strcmp(cmd, "check") == 0 || strcmp(cmd, "verify") == 0) {
            /* A copy of this disk plugged in elsewhere: neither counts yet. */
            int64_t plugged_now[64];
            connect_plugged_as(cat, plugged_now, 64, 1);
            int verify = strcmp(cmd, "verify") == 0;
            int unread = verify && has_flag(argc, argv, "--unread");
            const char *d = opt(argc, argv, "--days");
            if (unread && d) return refuse(cat, "give --days or --unread, not both");
            long long dv = 0;
            /* As far as the verify_days option goes (full pass 0.23.0, U98). */
            if (d && (!parse_whole(d, &dv) || dv < 0 || dv > 3650)) {
                fprintf(stderr, "brodalf: --days takes a whole number of days from 0 (every copy) to 3650, not \"%s\"\n", d);
                close_cat(cat);
                return 1;
            }
            int days = d ? (int)dv : bd_option_get(cat, "verify_days");
            /* Encrypted copies on a plain drive are read back too when the
             * passphrase or recovery key can be had: given, or asked for on
             * a terminal (full pass 0.23.0, U100). */
            if (bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat) && bd_media_sealed_copies(cat, media_id) > 0 &&
                (g_recovery || env_set("BRODALF_PASSPHRASE") || isatty(fileno(stdin))) && ensure_unlocked(cat) != 0) {
                close_cat(cat);
                return 1;
            }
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
            if (s == BD_ERR_DRIVE_GONE) {
                char extra[64] = "";
                if (unread) snprintf(extra, sizeof(extra), " --unread");
                else if (verify && d) snprintf(extra, sizeof(extra), " --days %d", days);
                return check_gone(cat, verify, media_id, extra);
            }
            if (s != BD_OK) return fail(cat, s, "check failed");
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            /* Found damaged or missing before, and not read again now
             * (critique 0.26.0, 33). */
            bd_media_status ms;
            memset(&ms, 0, sizeof(ms));
            bd_media_status_light(cat, media_id, &ms);
            int64_t standing = ms.copies_bad - ms.copies_wiped - cs.missing - cs.bad - cs.untold;
            if (standing < 0) standing = 0;
            if (standing || (!verify && cs.twice)) problems = 1;
            if (g_json) {
                J_OBJ(NULL);
                j_int("copies", cs.copies);
                j_int("read_back", cs.rehashed);
                j_int("ok", cs.ok);
                j_int("missing", cs.missing);
                j_int("damaged", cs.bad);
                j_int("replaced_since", cs.replaced);
                j_int("newer_or_damaged", cs.untold);
                j_int("unreadable", cs.unreadable);
                j_bool("gives_read_errors", cs.read_errors);
                if (!verify) j_int("long_paths", cs.long_paths);
                if (!verify) j_int("leftovers", cs.leftovers);
                if (!verify) j_int("leftover_bytes", cs.leftover_bytes);
                j_int("not_checked", cs.skipped);
                if (!verify && cs.twice) j_bool("plugged_in_twice", 1);
                j_int("accepted_before", cs.accepted);
                if (verify) j_int("damaged_or_missing_before", standing);
                J_END();
            } else {
                /* Each copy once: read back ok, damaged, missing or not
                 * checked (critique 0.22.0, 23). */
                char unchecked[80] = "", unread_s[80] = "", since[160] = "";
                if (cs.replaced) snprintf(since, sizeof(since), ", %lld replaced since by another backup", (long long)cs.replaced);
                if (cs.untold) snprintf(since + strlen(since), sizeof(since) - strlen(since), ", %lld newer or damaged", (long long)cs.untold);
                if (cs.unreadable > 0) snprintf(unread_s, sizeof(unread_s), ", %lld could not be read", (long long)cs.unreadable);
                if (cs.skipped > 0) snprintf(unchecked, sizeof(unchecked), ", %lld not checked", (long long)cs.skipped);
                if (verify && !cs.copies) {
                    if (unread) printf("verify: nothing was read: every copy on it was read back since it was written\n");
                    else printf("verify: nothing was read: every copy on it was read back in the last %s, so none is due\n",
                                count_of(days, "day", "days"));
                } else
                printf("%s: %s: %lld read back ok, %lld damaged, %lld missing%s%s%s\n", verify ? "verify" : "check",
                       count_of(cs.copies, "copy", "copies"), (long long)cs.ok, (long long)cs.bad, (long long)cs.missing, since, unread_s, unchecked);
                if (!verify && cs.twice)
                    printf(CATF("\"%s\" is still plugged in at two places, so its copies do not count yet: unplug the other disk and\n"
                                "check it again, or make one a drive of its own (drive <database> <its folder> <another name> --new)\n"),
                           label_of(cat, media_id));
                if (cs.accepted)
                    printf("%s of older versions (or of deleted files) still damaged, missing or unreadable, as accepted before: nothing to do\n",
                           count_of(cs.accepted, "copy", "copies"));
                if (standing)
                    printf(CATF("%s found damaged or missing before still %s so (brodalf-cli check <database> %s names %s)\n"),
                           count_of(standing, "copy", "copies"), standing == 1 ? "is" : "are", sh_word(label_of(cat, media_id)),
                           standing == 1 ? "it" : "them");
                if (cs.skipped)
                    printf("%s not checked (passphrase needed): give it with BRODALF_PASSPHRASE, or run this in a "
                           "terminal\n", count_of(cs.skipped, "encrypted copy", "encrypted copies"));
                /* Read back ok, but marked lost or broken: its copies still
                 * do not count (full pass 0.23.0, U123). */
                lost_ctx lc = {media_id, 0, 0, 0};
                bd_list_media_light(cat, lost_cb, &lc);
                if (lc.lost)
                    printf(CATF("\"%s\" is marked lost or broken, so its copies still do not count. If it works after all:\n"
                                "  brodalf-cli drive-found <database> \"%s\"\n"),
                           label_of(cat, media_id), label_of(cat, media_id));
                if (cs.unreadable)
                    printf(cs.unreadable == 1 ? "the copy that could not be read does not count until a check can read it\n"
                                              : "the copies that could not be read do not count until a check can read them\n");
                if (cs.read_errors) say_read_errors(label_of(cat, media_id));
                /* Only the files as they are now are backed up: a copy of an
                 * older version is never written again (U30). */
                int64_t found = cs.missing + cs.bad, all_old = ms.copies_bad_old + cs.other_disk_old, old = all_old < found ? all_old : found, cur = found - old;
                /* Found hit by this very command: no word of the next backup. */
                int hit_now = bd_ransom_get(cat, &after) == BD_OK && after.unsaid && after.media_id == media_id &&
                              (!before.unsaid || before.media_id != media_id);
                if (hit_now)
                    puts("If you did not do this, ransomware may still run on this PC: unplug your backup drives now, and\n"
                         "plug one in only once this PC is clean. Then check this drive again and back up to it");
                else if (cur)
                    printf("%s no longer count%s; the next backup to this drive writes %s again, if there is room on it\n",
                           old ? (cur == 1 ? "1 of them, of a file as it is now," : "those of files as they are now")
                               : cur == 1 ? "that copy" : "those copies",
                           cur == 1 ? "s" : "", cur == 1 ? "it" : "them");
                if (old) {
                    int64_t all_else = ms.copies_bad_old_elsewhere + cs.other_disk_old_elsewhere, else_ = all_else < old ? all_else : old;
                    char how[600];
                    other_has oh = {0, ""};
                    bd_list_other_disks(cat, media_id, other_has_cb, &oh);
                    if (old == 1) snprintf(how, sizeof(how), else_ ? "its version has a good copy on another drive"
                                                                   : "no other drive has a good copy of its version");
                    else if (!else_ && oh.n) snprintf(how, sizeof(how), "no other drive has a good copy of their versions");
                    else snprintf(how, sizeof(how), "%lld of their versions %s a good copy on another drive", (long long)else_,
                                  else_ == 1 ? "has" : "have");
                    if (oh.n) snprintf(how + strlen(how), sizeof(how) - strlen(how), ", but \"%s\" has %s (below)", oh.label, else_ ? "others" : old == 1 ? "it" : "them");
                    int unsure = else_ < old && gone_unsure(cat);
                    if (oh.n || unsure)
                        printf("%s of older versions (or of deleted files) no longer count%s, and no backup writes %s again\n"
                               "(only the files as they are now are backed up); %s\n", count_of(old, "copy", "copies"), old == 1 ? "s" : "", old == 1 ? "it" : "them", how);
                    if (unsure) say_gone_places(cat, 0, old - else_);
                    if (oh.n || unsure) ;
                    else
                    printf(CATF("%s of older versions (or of deleted files) no longer count%s, and no backup writes %s again\n"
                           "(only the files as they are now are backed up); %s. To stop listing %s as %s:\n"
                           "  brodalf-cli check <database> \"%s\" --accept-old\n"),
                           count_of(old, "copy", "copies"), old == 1 ? "s" : "", old == 1 ? "it" : "them", how,
                           old == 1 ? "it" : "them", old == 1 ? "a problem" : "problems", label_of(cat, media_id));
                }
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
                                                   "own, nothing else): brodalf-cli leftovers <database> %s --remove\n")
                                                 : CATF("%lld half-written files (%s) from a copy that stopped are on it; to remove them\n"
                                                   "(BRODALF's own, nothing else): brodalf-cli leftovers <database> %s --remove\n"),
                               (long long)cs.leftovers, size, sh_word(pos[0]));
                }
            }
            if (cs.skipped) say_key_env();
            say_unlisted(cat);
            if (cs.missing || cs.bad) tell_other_disks(cat);
            if (cs.missing || cs.bad || cs.untold || cs.unreadable || cs.skipped || standing) problems = 1;
        } else if (strcmp(cmd, "preview") == 0) {
            /* As restore: with BRODALF_PASSPHRASE the files that need it
             * are not counted as waiting for it (U124). */
            if (unlock_if_given(cat) != 0) { close_cat(cat); return 1; }
            bd_backup_preview_info pv;
            if (bd_backup_preview(cat, media_id, 0, &pv) != BD_OK) return die(cat, "cannot preview the backup");
            if (unplugged) {
                int64_t seen = 0;
                char when[32] = "";
                bd_media_get(cat, media_id, 0, space_ms_cb, &seen);
                if (seen > 0) format_day(seen, when, sizeof(when));
                fprintf(msg_out(), when[0] ? "\"%s\" is not plugged in: this goes by the room it had when last seen (%s)\n"
                                           : "\"%s\" is not plugged in, and its room was never read%s\n",
                        label_of(cat, media_id), when);
            }
            /* Remembered as a backup it stops does, so that the restore the
             * warning names finds the files. */
            if (pv.mass_change && bd_mass_change_hold_drive(cat, media_id) != BD_OK)
                return die(cat, "cannot remember the files changed at once");
            print_preview(cat, g_json ? NULL : label_of(cat, media_id), &pv);
        } else {
            int rc = cmd_backup(cat, argc, argv, pos, npos, &problems);
            if (rc < 0 && g_plug_wiped && !every_file_at_goal(cat)) problems = 1;
            if (rc >= 0) return rc;
            /* Where the full copies stand now, as sets shows them
             * (critique 0.21.0, 11). */
            bd_set_progress sets[16];
            int nsets = 0;
            if (!g_json && bd_backup_sets(cat, sets, 16, &nsets) == BD_OK && nsets > 0) {
                puts("the full copies now:");
                print_sets(sets, nsets < 16 ? nsets : 16);
            }
            say_backup_when();
        }
        save = 1;
    } else if (strcmp(cmd, "star") == 0 || strcmp(cmd, "unstar") == 0 || strcmp(cmd, "encrypt-folder") == 0 ||
               strcmp(cmd, "plain-folder") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int star = cmd[0] == 's' || cmd[0] == 'u';
        int on = strcmp(cmd, "star") == 0 || strcmp(cmd, "encrypt-folder") == 0;
        int64_t source_id = root_arg(cat, &pos[0]);
        if (!source_id) { close_cat(cat); return 1; }
        const char *rel = npos > 1 ? pos[1] : "";
        /* As the database spells it: typed in another Unicode form, or
         * (Windows) other letter case (U218). */
        static char *spelled_rel;
        free(spelled_rel);
        spelled_rel = rel[0] ? bd_node_spelling(cat, source_id, rel) : NULL;
        if (spelled_rel) rel = spelled_rel;
        int (*marked)(bd_catalog *, int64_t, const char *) = star ? bd_starred : bd_encrypt_marked;
        /* Set already: said, not told as news again (full pass 0.23.0,
         * U126). */
        if (on && marked(cat, source_id, rel) == 1) {
            if (g_json) {
                J_OBJ(NULL);
                j_str("root", pos[0]);
                j_str("path", rel);
                j_bool(star ? "starred" : "encrypt", 1);
                j_bool("changed", 0);
                J_END();
            } else
                printf("%s%s%s is already %s (nothing was changed)\n", pos[0], rel[0] ? "/" : "", rel,
                       star ? "starred" : "set to be encrypted");
            close_cat(cat);
            return 0;
        }
        if (!on) {
            /* Only a mark on the path itself can be taken off (U22, U66, U218). */
            int was = marked(cat, source_id, rel);
            if (was == 0 && rel != pos[1] && marked(cat, source_id, pos[1]) == 1) {
                rel = pos[1];
                was = 1;
            }
            /* A path that is not there is said so, not taken for one set
             * through a folder above it (critique 0.25.0, 30). */
            if (was != 1 && rel[0]) {
                char clean[4096];
                snprintf(clean, sizeof(clean), "%s", rel);
                for (char *c = clean; *c; c++)
                    if (*c == '\\') *c = '/';
                size_t cn = strlen(clean);
                while (cn > 0 && clean[cn - 1] == '/') clean[--cn] = '\0';
                const char *cr = clean + strspn(clean, "/");
                int64_t node = 0;
                if (*cr && bd_find_node(cat, source_id, cr, &node) != BD_OK) return refuse_no_such_path(cat, rel, pos[0]);
            }
            if (was != 1) {
                char *m, *above = was == 2 ? mark_above(cat, marked, source_id, pos[0], rel) : NULL;
                /* The command for the folder above, as one to paste: the
                 * root and its path apart, and what it takes in with it
                 * (critique 0.25.0, 30). */
                size_t rl = strlen(pos[0]);
                const char *above_rel = above && strlen(above) > rl + 1 ? above + rl + 1 : "";
                char cmdline[4400] = "";
                if (above)
                    snprintf(cmdline, sizeof(cmdline), "brodalf-cli %s %s %s%s%s", star ? "unstar" : "plain-folder", CATT("<database>"),
                             sh_word(pos[0]), above_rel[0] ? " " : "", above_rel[0] ? sh_word(above_rel) : "");
                char keep[1300] = "";
                if (above) {
                    marks_below_ctx b = marks_below(cat, star, source_id, above_rel, 0);
                    if (b.n) snprintf(keep, sizeof(keep), " (not %s, set on %s own)", b.text, b.n == 1 ? "its" : "their");
                }
                if (above && star)
                    m = fmt_new("%s/%s is not starred on its own: it is starred through %s, so it still goes to the extra places, "
                                "and a part of a starred folder cannot be unstarred alone. To unstar all of %s%s:  "
                                "%s  (nothing was changed)",
                                pos[0], rel, above, above, keep, cmdline);
                else if (above)
                    m = fmt_new("%s/%s is not set on its own: it is encrypted through %s, so its new copies are still encrypted, "
                                "and a part of an encrypted folder cannot be made plain alone. To make all of %s plain%s:  "
                                "%s  (nothing was changed)",
                                pos[0], rel, above, above, keep, cmdline);
                else if (star)
                    m = fmt_new("%s/%s was not starred (nothing was changed)", pos[0], rel);
                else
                    m = fmt_new("%s/%s was not set to be encrypted (nothing was changed)", pos[0], rel);
                free(above);
                int rc = refuse(cat, m ? m : "nothing was changed");
                free(m);
                return rc;
            }
        }
        /* A path that is not there is said before a passphrase is asked
         * for: one set up for nothing is not kept (full pass 0.23.0, U133). */
        if (!star && on && !bd_catalog_has_passphrase(cat) && rel[0]) {
            char clean[4096];
            snprintf(clean, sizeof(clean), "%s", rel);
            for (char *c = clean; *c; c++)
                if (*c == '\\') *c = '/';
            size_t cn = strlen(clean);
            while (cn > 0 && clean[cn - 1] == '/') clean[--cn] = '\0';
            const char *cr = clean + strspn(clean, "/");
            int64_t node = 0;
            if (*cr && bd_find_node(cat, source_id, cr, &node) != BD_OK) return refuse_no_such_path(cat, rel, pos[0]);
        }
        if (!star && on && !bd_catalog_has_passphrase(cat)) {
            fprintf(msg_out(), "encrypted copies are locked with a passphrase: set one now\n");
            char pass[512];
            if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
            bd_status ps = bd_catalog_set_passphrase(cat, pass);
            memset(pass, 0, sizeof(pass));
            if (ps != BD_OK) return fail(cat, ps, "cannot set passphrase");
            g_suggest_key = g_first_pass = 1;
        }
        bd_status s = star ? bd_star_set(cat, source_id, rel, on) : bd_encrypt_path_set(cat, source_id, rel, on);
        if (s == BD_ERR_NOT_FOUND && rel[0]) return refuse_no_such_path(cat, rel, pos[0]);
        if (s == BD_ERR_NOT_FOUND || s == BD_ERR_INVALID || s == BD_ERR_PASSPHRASE) return refuse(cat, bd_catalog_error(cat));
        if (s != BD_OK) return die(cat, "cannot change it");
        SAVE_FIRST();
        if (g_json) {
            J_OBJ(NULL);
            j_str("root", pos[0]);
            j_str("path", rel);
            j_bool(star ? "starred" : "encrypt", on);
            if (!on) {
                J_ARR("still_set");
                marks_below(cat, star, source_id, rel, 1);
                J_END_ARR();
            }
            J_END();
        } else if (star) {
            char *above = !on && marked(cat, source_id, rel) == 2 ? mark_above(cat, marked, source_id, pos[0], rel) : NULL;
            int still = above != NULL;
            if (still)
                printf("%s/%s is no longer starred on its own, but it is still starred through %s\n", pos[0], rel, above);
            else
                printf("%s %s/%s\n", on ? "starred" : "no longer starred:", pos[0], rel);
            /* Only what is true of the extra places there are (critique
             * 0.21.0, 35). */
            media_count mc = {0, 0};
            bd_list_media_light(cat, media_count_cb, &mc);
            if (on && !root_active(cat, source_id))
                printf(CATF("%s is no longer backed up, so its files go to no extra place until it is backed up again:\n"
                            "  brodalf-cli root-resume <database> %s\n"), pos[0], sh_word(pos[0]));
            else if (still) {
                /* nothing more to say */
            } else if (on && mc.places)
                printf(CATF("it goes to your extra %s at %s next backup (brodalf-cli places <database> lists %s)\n"),
                       mc.places == 1 ? "place" : "places", mc.places == 1 ? "its" : "their", mc.places == 1 ? "it" : "them");
            else if (on)
                puts(CATT("starred files also go to extra places, and you have none yet: set one up with\n"
                          "  brodalf-cli place <database> <folder> <description>"));
            else if (mc.places) puts("copies already in your extra places stay there");
            free(above);
        } else if (on) {
            bd_encrypt_stats es;
            char note[1024];
            printf("%s/%s is encrypted on every drive from its next copy on; copies made before stay as they are\n", pos[0], rel);
            if (bd_encrypt_stats_get(cat, &es) == BD_OK) {
                bd_encrypt_cost_text(es.bytes, note, sizeof(note));
                printf("%s\n", note);
            }
        } else {
            char *above = marked(cat, source_id, rel) == 2 ? mark_above(cat, marked, source_id, pos[0], rel) : NULL;
            if (above)
                printf("%s/%s is no longer set on its own, but it is still encrypted through %s\n", pos[0], rel, above);
            else
                printf("new copies of %s/%s are plain files again; encrypted copies stay as they are\n", pos[0], rel);
            free(above);
        }
        if (!on && !g_json) {
            marks_below_ctx b = marks_below(cat, star, source_id, rel, 0);
            if (b.n)
                printf(star ? "still starred on %s own, in it: %s\n" : "still set to be encrypted on %s own, in it: %s\n",
                       b.n == 1 ? "its" : "their", b.text);
        }
        save = 1;
    } else if (strcmp(cmd, "stars") == 0 || strcmp(cmd, "encrypted-folders") == 0) {
        int star = strcmp(cmd, "stars") == 0;
        if (g_json) { J_OBJ(NULL); J_ARR(star ? "stars" : "folders"); }
        else {
            int marks = 0;
            if (star) bd_list_stars(cat, count_mark_cb, &marks);
            else bd_list_encrypt_paths(cat, count_mark_cb, &marks);
            puts(marks ? (star ? "Starred:" : "Set to be encrypted:")
                 : star ? CATT("nothing is starred (star <database> <root> <path> adds a file or folder)")
                        : CATT("no folder is set to be encrypted (encrypt-folder <database> <root> <folder> sets one)"));
        }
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
                j_int("plain_copies_older", es.plain_older);
                j_int("plain_copies_on_lost_drives", es.plain_lost);
                j_int("files_waiting", es.files_waiting);
                j_int("files_only_plain", es.files_plain_only);
                J_ARR("plain_copies_on");
                bd_encrypt_plain_media(cat, plain_media_json_cb, NULL);
                J_END_ARR();
                j_int("bytes_per_second", es.bytes_per_second);
                j_str("note", note);
            } else {
                /* "yet" only for files a backup gives an encrypted copy;
                 * plain copies made before are named by drive (critique
                 * 0.25.0, 29). */
                int64_t yet = es.files_waiting - es.files_plain_only;
                printf("%lld file%s (%s): %s", (long long)es.files, es.files == 1 ? "" : "s", size,
                       count_of(es.sealed_copies, "encrypted copy", "encrypted copies"));
                if (yet) printf("; %lld with no encrypted copy yet: the next backup to a drive without one makes it", (long long)yet);
                else if (!es.files_plain_only) printf("; 0 with no encrypted copy yet");
                printf("\n");
                if (es.files_plain_only)
                    printf(es.files_plain_only == 1
                               ? "%s only plain copies, made before %s set: %s as they are, and no encrypted copy takes their\n"
                                 "place on those drives until the file changes\n"
                               : "%s only plain copies, made before %s set: %s as they are, and no encrypted copies take their\n"
                                 "place on those drives until the files change\n",
                           count_of(es.files_plain_only, "file has", "files have"), es.files_plain_only == 1 ? "it was" : "they were",
                           "they stay");
                if (es.plain_copies) {
                    plain_media_text pm;
                    memset(&pm, 0, sizeof(pm));
                    bd_encrypt_plain_media(cat, plain_media_text_cb, &pm);
                    /* Of every version, and of deleted files: BRODALF
                     * removes none of them (critique 0.26.0, 15). */
                    printf("%s made before the files were set or moved there%s; %s as %s, readable by anyone who has the drive%s%s\n",
                           count_of(es.plain_copies, "plain copy was", "plain copies were"),
                           !es.plain_older ? "" : es.plain_older < es.plain_copies ? " (earlier versions and deleted files too)"
                           : " (of earlier versions or deleted files)",
                           es.plain_copies == 1 ? "it stays" : "they stay", es.plain_copies == 1 ? "it is" : "they are",
                           pm.text[0] ? ": " : "", pm.text);
                }
                printf("%s\n", note);
            }
        }
        if (g_json) J_END();
    } else if (strcmp(cmd, "place") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        const char *lim = opt(argc, argv, "--limit");
        int64_t limit = lim ? parse_size(lim) : 0, id;
        if (limit < 0) return refuse(cat, "--limit takes a size like 2GB or 500MB");
        /* 0 would let nothing go there; no limit is said by leaving it out
         * (critique 0.23.0, U65). */
        if (lim && limit == 0) return refuse(cat, "--limit 0 would let nothing go there: give a size like 2GB, or leave --limit out for no limit");
        int hide = has_flag(argc, argv, "--hide-names");
        int encrypt = has_flag(argc, argv, "--encrypt") || hide;
        if (encrypt && !bd_catalog_has_passphrase(cat)) {
            if (!is_folder(pos[0])) {
                char m[4300];
                snprintf(m, sizeof(m), "%s is not a folder; nothing was set up", pos[0]);
                return refuse(cat, m);
            }
            char pass[512];
            if (get_new_passphrase(pass, sizeof(pass)) != 0) { close_cat(cat); return 1; }
            bd_status ps = bd_catalog_set_passphrase(cat, pass);
            memset(pass, 0, sizeof(pass));
            if (ps != BD_OK) return fail(cat, ps, "cannot set passphrase");
            g_suggest_key = g_first_pass = 1;
        } else if (encrypt && ensure_unlocked(cat) != 0) {
            close_cat(cat);
            return 1;
        }
        bd_status s = bd_place_add(cat, pos[0], pos[1], limit, (encrypt ? BD_MEDIA_ENCRYPTED : 0) | (hide ? BD_MEDIA_HIDE_NAMES : 0), &id);
        if (s == BD_ERR_INVALID || s == BD_ERR_EXISTS) return refuse(cat, bd_catalog_error(cat));
        if (s != BD_OK) return fail(cat, s, "cannot set up the place");
        SAVE_FIRST();
        if (g_json) { J_OBJ(NULL); j_int("id", id); j_str("label", pos[1]); j_int("limit_bytes", limit); J_END(); }
        else {
            printf("set up %s as an extra place, \"%s\"%s\n", pos[0], pos[1], encrypt ? ", encrypted" : "");
            puts("it gets a second copy of your starred files (star adds them) when you back up to it;");
            puts("its copies never count toward the copies you want, since a synced folder is not a backup drive");
            printf("each backup to it also puts a copy of the database there, %s, beside a copy of BRODALF;\n"
                   "the database names every file in every backup root, not only the starred ones%s\n",
                   encrypt || bd_catalog_file_encrypted(cat) ? "encrypted" : "not encrypted",
                   limit ? ", and those copies count against the limit" : "");
            if (!encrypt && !bd_catalog_file_encrypted(cat))
                puts("in a synced folder that ends up in the cloud too: use --encrypt to keep it, and your files there, encrypted");
        }
        /* BRODALF's own files there against the limit, said at once: the
         * program goes there only while it fits under it, and a limit its
         * own files already fill takes no starred file (critique 0.25.0,
         * 25; answer to critique 0.21.0, 5). */
        bd_place_status ps;
        if (limit && !g_json && bd_place_status_get(cat, id, &ps) == BD_OK) {
            char lim[32], own[32], next[32];
            human_bytes(limit, lim, sizeof(lim));
            human_bytes(ps.own_bytes, own, sizeof(own));
            human_bytes(ps.next_db_bytes, next, sizeof(next));
            puts("BRODALF itself is copied there only while it fits under the limit beside your starred files");
            if (ps.used_bytes + ps.next_db_bytes >= limit)
                fprintf(msg_out(), "warning: BRODALF's own files there (%s, the copy of the database among them), with room for the\n"
                                   "next copy of the database (%s), already take the %s limit: no starred file fits there.\n"
                                   "Raise it:  brodalf-cli place-limit %s \"%s\" <size>\n",
                        own, next, lim, CATT("<database>"), pos[1]);
        }
        save = 1;
    } else if (strcmp(cmd, "place-limit") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        int64_t id = media_id_to_change(cat, pos[0]);
        if (!id) { close_cat(cat); return 1; }
        int64_t limit = strcmp(pos[1], "none") == 0 ? 0 : parse_size(pos[1]);
        if (limit < 0) return refuse(cat, "give a size like 2GB, or none");
        /* 0 is not "none" said another way (critique 0.23.0, U65). */
        if (limit == 0 && strcmp(pos[1], "none") != 0)
            return refuse(cat, "a limit of 0 would let nothing go there: give a size like 2GB, or none for no limit; nothing was changed");
        if (bd_place_set_limit(cat, id, limit) != BD_OK) return refuse(cat, bd_catalog_error(cat));
        bd_place_status ps;
        memset(&ps, 0, sizeof(ps));
        int under = limit > 0 && bd_place_status_get(cat, id, &ps) == BD_OK && ps.used_bytes > limit;
        SAVE_FIRST();
        if (g_json) {
            J_OBJ(NULL);
            j_str("place", pos[0]);
            j_int("limit_bytes", limit);
            j_int("used_bytes", ps.used_bytes);
            j_bool("below_used", under);
            J_END();
        } else if (limit) {
            char size[32];
            human_bytes(limit, size, sizeof(size));
            printf("\"%s\" gets starred files up to %s in all\n", pos[0], size);
        } else printf("\"%s\" has no limit now\n", pos[0]);
        if (under && !g_json) {
            /* Below what is there already: said, not taken silently. */
            char used[32], own[32];
            human_bytes(ps.used_bytes, used, sizeof(used));
            human_bytes(ps.own_bytes, own, sizeof(own));
            fprintf(msg_out(), "note: it already uses %s (%s of it BRODALF's own files), more than that: nothing more goes there,\n"
                               "and no new copy of the database, until you raise the limit or make room there\n",
                    used, own);
        }
        save = 1;
    } else if (strcmp(cmd, "places") == 0) {
        /* Found where they are, so their free space is read now
         * (critique 0.23.0, U21). */
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        places_ctx pc = {cat, 0, 0};
        if (g_json) J_ARR(NULL);
        bd_list_media(cat, print_place, &pc);
        if (g_json) J_END_ARR();
        else if (!pc.shown)
            puts(pc.lost ? "no other extra place: add one with place" : "no extra places yet: add one with place, then star files with star");
    } else if (strcmp(cmd, "pending") == 0) {
        int64_t media_id = 0, total = 0;
        if (npos >= 1) {
            media_id = media_id_by_label(cat, pos[0]);
            if (!media_id) { close_cat(cat); return 1; }
        }
        int all = has_flag(argc, argv, "--all");
        /* What will not fit is not copied: said, not listed as copied, and
         * the drive is named by its name (critique 0.23.0, U61). */
        bd_backup_preview_info pv;
        memset(&pv, 0, sizeof(pv));
        /* Plugged in or not, as preview and need find it, so all three weigh
         * the same free space (critique 0.23.0, U50); and a drive that was
         * wiped holds nothing. */
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        if (media_id && bd_backup_preview(cat, media_id, 0, &pv) != BD_OK) return die(cat, "cannot list what to back up");
        const char *dl = media_id ? label_of(cat, media_id) : "";
        bd_status s = BD_OK;
        if (media_id && pv.refused_why) {
            if (g_json) {
                J_OBJ(NULL);
                J_ARR("files");
                J_END_ARR();
                j_int("total", 0);
                j_str("refused", pv.refused_why);
                J_END();
            } else {
                printf("The next backup to \"%s\" copies nothing: it %s\n", dl, pv.refused_why);
            }
        } else if (media_id && pv.nothing_fits && pv.files_to_copy > 0) {
            if (g_json) {
                J_OBJ(NULL);
                J_ARR("files");
                J_END_ARR();
                j_int("total", 0);
                j_bool("nothing_fits", 1);
                j_int("files_wont_fit", pv.files_to_copy);
                J_END();
            } else {
                /* The preview of this drive, so it runs as printed
                 * (critique 0.25.0, 24). */
                printf("The next backup to \"%s\" copies nothing: %s on it\n"
                       "(brodalf-cli preview %s \"%s\" says why)\n",
                       dl, none_fit_words(pv.files_to_copy),
                       CATT("<database>"), dl);
            }
        } else if (media_id && pv.mass_change && !g_json) {
            /* A mass change held: the backup stops and copies nothing until
             * it is accepted, as need says (critique 0.25.0, 23). */
            printf("The next backup to \"%s\" stops and copies nothing: %lld of the %lld files %s hold%s changed or\n"
                   "were deleted since their last backup. See them with\n"
                   "  brodalf-cli changed %s%s%s\n"
                   "If you made the change, back up with\n"
                   "  brodalf-cli backup %s \"%s\" --accept-changes\n"
                   "which copies:\n",
                   dl, (long long)pv.held_changed, (long long)pv.files_held,
                   pv.held_everywhere ? "your drives" : "it", pv.held_everywhere ? "" : "s", CATT("<database>"),
                   pv.held_everywhere ? "" : " ", pv.held_everywhere ? "" : sh_word(dl), CATT("<database>"), dl);
        }
        if (!(media_id && (pv.refused_why || (pv.nothing_fits && pv.files_to_copy > 0)))) {
            if (g_json) { J_OBJ(NULL); J_ARR("files"); }
            else if (media_id && pv.mass_change) {}
            else if (media_id) printf("The next backup to \"%s\" copies:\n", dl);
            else puts("Files short of the copies you want:");
            /* Each file that will not be copied is marked (U61). */
            wont_list wont = {NULL, 0, 0};
            if (media_id && (pv.files_wont_fit > 0 || pv.files_over_limit > 0)) {
                bd_backup_wont_fit(cat, media_id, &pv, wont_add, &wont);
                if (wont.n) qsort(wont.v, wont.n, sizeof(*wont.v), wont_cmp);
            }
            pending_rows rows = {NULL, 0, 0};
            s = bd_list_pending(cat, media_id, all ? 2000000000 : 50, g_json ? print_pending : keep_pending,
                                g_json ? (void *)&wont : (void *)&rows, &total);
            print_pending_rows(&rows, &wont);
            keys_free(&g_list_keys);
            free(wont.v);
            if (g_json) {
                J_END_ARR();
                j_int("total", total);
                j_int("files_unread", pv.refused_why ? 0 : bd_files_unread(cat, NULL, NULL));
                bd_unseen us;
                if (!pv.refused_why && bd_unseen_get(cat, 0, &us) == BD_OK) {
                    unseen_json(&us);
                    j_int("roots_not_scanned", us.roots_not_scanned);
                    j_int("roots_held", us.roots_held);
                }
                if (media_id) {
                    j_int("files_wont_fit", pv.files_wont_fit);
                    j_int("files_over_limit", pv.files_over_limit);
                    j_bool("mass_change", pv.mass_change != 0);
                }
                J_END();
            }
        }
        if (s != BD_OK) return die(cat, "cannot list what to back up");
        if (!g_json && media_id && total && !pv.nothing_fits) {
            char sz[32];
            if (pv.files_wont_fit > 0) {
                human_bytes(pv.bytes_wont_fit, sz, sizeof(sz));
                printf("of those, %lld file%s (%s) will not fit and wait%s for another drive; more on that:\n"
                       "  brodalf-cli preview %s \"%s\"\n",
                       (long long)pv.files_wont_fit, PL(pv.files_wont_fit), sz, pv.files_wont_fit == 1 ? "s" : "",
                       CATT("<database>"), dl);
            }
            if (pv.files_over_limit > 0) {
                human_bytes(pv.bytes_over_limit, sz, sizeof(sz));
                printf("of those, %lld starred file%s (%s) would go past the limit you set there and wait%s (place-limit)\n",
                       (long long)pv.files_over_limit, PL(pv.files_over_limit), sz, pv.files_over_limit == 1 ? "s" : "");
            }
        }
        /* As need and at-risk say it: files short of copies (UX review
         * 0.19.0, 21). To one drive, it is only what a backup would do. */
        bd_safety sf;
        if (!media_id && (bd_safety_get(cat, 0, &sf) != BD_OK || sf.to_do)) problems = 1;
        if (!g_json) {
            if (!total && !(media_id && ((pv.nothing_fits && pv.files_to_copy > 0) || pv.refused_why))) puts("  nothing");
            else if (!all && total > 50) printf("  ... and %lld more (--all lists them all)\n", (long long)(total - 50));
            if (!pv.refused_why) say_scan_when(cat);
            bd_list_source_rows(cat, stopped_root_line, NULL);
        }
        /* Files no scan has read as they are now, in no backup to any drive
         * (critique 0.23.0, U25; 0.26.0, 1), folders and roots the database
         * knows nothing of (0.26.0, 7, 8). */
        bd_unseen us;
        if (!pv.refused_why && bd_unseen_get(cat, 0, &us) == BD_OK && unseen_any(&us)) {
            problems = 1;
            if (!g_json) say_unseen(cat, &us, 20, stdout);
        }
    } else if (strcmp(cmd, "tree") == 0) {
        if ((rc_drv = connect_reading(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
        if (g_json) J_ARR(NULL);
        g_list_cat = cat;
        bd_list_sources(cat, print_tree_source, cat);
        if (g_json) J_END_ARR();
        else puts("\n(blank) available  ~ older version only  + partly available  . greyed out  ! damaged  x deleted  - left out");
    } else if (strcmp(cmd, "versions") == 0) {
        if (npos < 2) { usage(); close_cat(cat); return 1; }
        if ((rc_drv = connect_reading(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
        int64_t source_id = root_arg(cat, &pos[0]), node_id = 0;
        if (!source_id) { close_cat(cat); return 1; }
        bd_status fs = bd_find_node(cat, source_id, pos[1], &node_id);
        if (fs == BD_ERR_NOT_FOUND) {
            /* Moved or renamed since: where it is now, and its versions there (U183). */
            int64_t moved_ms = 0;
            char *now = bd_moved_to(cat, source_id, pos[1], &node_id, &moved_ms);
            char day[48] = "";
            if (moved_ms) {
                memcpy(day, " on ", 5);
                format_day(moved_ms, day + 4, sizeof(day) - 4);
            }
            if (now && node_id) {
                fprintf(msg_out(), "%s/%s was moved or renamed%s: it is %s now, with these versions\n", pos[0], pos[1], day, now);
                fs = BD_OK;
            } else if (now) {
                char *m = fmt_new("%s/%s was moved or renamed%s: it is %s now (versions takes a file in it)", pos[0], pos[1], day,
                                  now);
                free(now);
                int rc = refuse(cat, m ? m : "it was moved or renamed");
                free(m);
                return rc;
            }
            free(now);
        }
        if (fs != BD_OK) return fail(cat, fs, "cannot find the file");
        /* A folder has no versions of its own: said, not a silent empty
         * list (full pass 0.23.0, U98). */
        int64_t copies_n = 0, children = 0;
        bd_list_copies(cat, node_id, count_copy_cb, &copies_n);
        unread_find uf = {node_id, 0};
        if (!copies_n) bd_files_unread_root(cat, source_id, unread_find_cb, &uf);
        if (!copies_n && !uf.why && bd_list_children(cat, source_id, node_id, count_node_cb, &children) == BD_OK && children) {
            char *m = fmt_new("%s/%s is a folder: versions takes a file in it; nothing was listed", pos[0], pos[1]);
            int rc = refuse(cat, m ? m : "that is a folder: versions takes a file");
            free(m);
            return rc;
        }
        static same_as sv; /* first, so that what restore gives goes by it */
        sv.yes = bd_same_contents(cat, node_id, sv.path, sizeof(sv.path), sv.drives, sizeof(sv.drives));
        g_restore_vid = bd_restore_version_of(cat, node_id);
        if (g_json) J_ARR(NULL);
        g_list_cat = cat;
        bd_list_copies(cat, node_id, print_copy, NULL);
        if (g_json) J_END_ARR();
        if (!g_json && !copies_n) {
            const char *why = uf.why == BD_UNREAD_NOT_YET ? "the scan was stopped before it" : uf.why == BD_UNREAD_CLOUD ? "a cloud file not on this PC"
                              : uf.why == BD_UNREAD_IN_USE ? "in use by another program" : "in use, or no permission";
            printf("no scan has read this file yet (%s), so it has no version and no copy\n", why);
        }
        /* Which of them restore brings back, when not the current one (U40, U41). */
        vno_find vf = {g_restore_vid, 0, 0, 0};
        if (!g_json) bd_list_copies(cat, node_id, vno_cb, &vf);
        if (!g_json && vf.unread)
            printf("the file changed since v%d, and no scan could read it then (in use, no permission, or only online), so\n"
                   "v%d is an older version of it: what it held last is on no drive\n", vf.unread, vf.unread);
        if (!g_json && vf.no && vf.cur_no && vf.no != vf.cur_no) {
            printf("what restore gives now: v%d (v%d, the current one, has no good copy to restore from)\n", vf.no, vf.cur_no);
        }
        if (!g_json && sv.yes)
            printf("the contents it has now are on %s, as %s: restore gives them from there\n", sv.drives, sv.path);
        /* Its good copies only on drives marked lost or broken: what to do (U29). */
        retired_names rn;
        char rw[1400];
        if (!g_json && retired_find(cat, 0, NULL, node_id, &rn) && !restorable_now(cat, node_id)) {
            retired_words(&rn, rw, sizeof(rw));
            printf("its copies are %s\n", rw);
        }
        tell_other_disks(cat);
    } else if (strcmp(cmd, "restore") == 0 || strcmp(cmd, "restore-version") == 0) {
        int one = strcmp(cmd, "restore-version") == 0;
        if (npos < (one ? 4 : 1)) { usage(); close_cat(cat); return 1; }
        /* BRODALF_PASSPHRASE or --recovery-key unlocks from the start; on a
         * terminal the passphrase is asked for before the restore starts,
         * when files need it (UX review 0.19.0, 35a). */
        if (unlock_if_given(cat) != 0) { close_cat(cat); return 1; }
        bd_restore_opts ro;
        memset(&ro, 0, sizeof(ro));
        ro.deleted_only = has_flag(argc, argv, "--deleted");
        ro.keep_both = has_flag(argc, argv, "--keep-both");
        if (!one && restore_choices(cat, argc, argv, &ro)) return 1;
        const char *dest = one ? pos[3] : pos[0];
        char *dest_in_root = NULL;
        const char *rel = one ? NULL : opt(argc, argv, "--path");
        int64_t source_id = 0, version_id = 0;
        if (one) {
            int64_t node_id = 0;
            source_id = root_arg(cat, &pos[0]);
            if (!source_id) { close_cat(cat); return 1; }
            bd_status fs = bd_find_node(cat, source_id, pos[1], &node_id);
            if (fs != BD_OK) return fail(cat, fs, "cannot find the file");
            g_rs_node = node_id;
            long long vn = 0;
            if (!parse_whole(pos[2][0] == 'v' ? pos[2] + 1 : pos[2], &vn) || vn <= 0 || vn > INT_MAX) {
                fprintf(stderr, CATF("brodalf: \"%s\" is not a version number; versions <database> %s \"%s\" lists them (v1, v2, ...)\n"),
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
            int64_t root_given = source_id;
            /* A mistyped --path would restore nothing and look done. */
            int rp = restore_path(cat, &source_id, &rel, &ro, "restored");
            if (rp) return rp;
            /* --path ROOT/PATH with several roots: into a folder of the
             * root's name, where a whole restore puts it, so the two never
             * make two layouts in one folder (UX review 0.20.0, 13). */
            if (!root_given && source_id) {
                root_names r;
                memset(&r, 0, sizeof(r));
                bd_list_source_rows(cat, root_names_cb, &r);
                if (r.n > 1) {
                    for (int k = 0; k < r.n; k++)
                        if (r.id[k] == source_id) {
                            size_t dl = strlen(dest);
                            int slash = dl && (dest[dl - 1] == '/' || dest[dl - 1] == '\\');
#ifdef _WIN32
                            const char *sep = slash ? "" : "\\";
#else
                            const char *sep = slash ? "" : "/";
#endif
                            dest_in_root = malloc(dl + strlen(sep) + strlen(r.name[k]) + 1);
                            if (dest_in_root) sprintf(dest_in_root, "%s%s%s", dest, sep, r.name[k]);
                        }
                    if (dest_in_root) dest = dest_in_root;
                }
            }
        }
        if (bd_restore_dest_ok(cat, dest) != BD_OK) return refuse(cat, bd_catalog_error(cat));
        /* Into a backup root, what comes back is backed up again as new
         * files; among a drive's copies it does not belong at all. */
        char *what = NULL;
        int odd = bd_restore_dest_check(cat, source_id, dest, &what);
        /* One version back into the file's own folder is what restore-version
         * is for: no warning then (critique 0.22.0, 27). */
        if (odd == 1 && one) {
            root_by_id r = {0};
            r.id = source_id;
            bd_list_source_rows(cat, root_by_id_cb, &r);
            char own[4096 + 1024];
            const char *slash = strrchr(pos[1], '/'), *back = strrchr(pos[1], '\\');
            if (back && (!slash || back > slash)) slash = back;
            if (r.found) {
                snprintf(own, sizeof(own), "%s%s%.*s", r.path, slash ? "/" : "", slash ? (int)(slash - pos[1]) : 0, pos[1]);
                if (same_folder(dest, own)) odd = 0;
            }
        }
        /* One version into the top of its root, when the file is not
         * there: a new file there like in any other folder of it (U76). */
        if (odd == 0 && one && (strchr(pos[1], '/') || strchr(pos[1], '\\'))) {
            root_by_id r = {0};
            r.id = source_id;
            bd_list_source_rows(cat, root_by_id_cb, &r);
            if (r.found && same_folder(dest, r.path)) {
                odd = 1;
                what = strdup(r.path);
            }
        }
        if (odd == 1) {
            fprintf(stderr, "warning: %s is in the backup root %s: what is restored there is backed up again as new files\n",
                    dest, what ? what : "");
            /* Into a root: its own place is restored with --root (critique
             * 0.21.0, 13), with one root too (U76). */
            if (!one) {
                root_by_id r = {0};
                r.id = source_id;
                bd_list_source_rows(cat, root_by_id_cb, &r);
                if (r.found && !same_folder(dest, r.path)) {
                    if (rel && *rel)
                        fprintf(stderr, CATF("to put it back at its own place instead:\n"
                                             "  brodalf-cli restore <database> \"%s\" --root \"%s\" --path \"%s\"\n"),
                                r.path, r.name, rel);
                    else
                        fprintf(stderr, CATF("to put it back at its own place instead:\n"
                                             "  brodalf-cli restore <database> \"%s\" --root \"%s\"\n"),
                                r.path, r.name);
                }
            }
        }
        if (odd == 2) {
            fprintf(stderr, "brodalf: %s is in a backup drive's BRODALF folder, among the copies: restore somewhere else,"
                            " or add --yes to restore there anyway\n", dest);
            if (!has_flag(argc, argv, "--yes")) { free(what); close_cat(cat); return 1; }
        }
        free(what);
        /* Once it is to be done: a mistake in how it was typed is refused
         * above, before the drives are looked at, and so changes nothing. */
        if ((rc_drv = connect_reading(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
        int64_t need = 0, freeb = -1;
        bd_status room = bd_restore_room(cat, one ? 0 : source_id, rel, dest, &ro, version_id, &need, &freeb);
        if (room == BD_ERR_CANCELLED) return stopped_more(cat, "restore", ": run the same restore again to carry on");
        if (room == BD_OK && freeb >= 0 && need > freeb) {
            char a[32], b[32];
            human_bytes(need, a, sizeof(a));
            human_bytes(freeb, b, sizeof(b));
            fprintf(stderr, one ? "warning: this restore needs %s, but only %s is free there\n"
                                : "warning: this restore needs %s, but only %s is free there: files it has no room for are left"
                                  " out, and the others restored\n", a, b);
        }
        /* Files that come from an encrypted drive plugged in: the
         * passphrase now, before anything starts. */
        int asked = 0;
        if (!one && bd_catalog_has_passphrase(cat) && !bd_catalog_is_unlocked(cat)) {
            enc_plan ep = {cat, 0};
            if (bd_restore_plan_ex(cat, source_id, rel, NULL, &ro, enc_plan_cb, &ep, NULL, NULL) == BD_OK && ep.files)
                asked = restore_ask_passphrase(cat, ep.files);
        }
        if (dest_in_root && !g_json) printf("restoring into %s, the folder a restore of every backup root puts it in\n", dest);
        else if (!one) say_restore_layout(cat, source_id, dest);
        const int plain = !one && !ro.before_ms && !ro.before_change && !ro.deleted_only && !ro.changed_only;
        int hit = !one && say_restore_hit(cat, source_id, rel, &ro);
        /* What it brings back as a change of many files left it: said before. */
        int past = !g_json && plain && !hit ? say_mass_past(cat, source_id, rel) : 0;
        fflush(stdout);
        int dest_was_there = path_exists(dest);
        bd_restore_stats rs, more;
        g_rs_source = one ? 0 : source_id;
        g_rs_rel = one ? NULL : rel;
        g_rs_before = ro.before_change ? 0 : ro.before_ms;
        g_rs_opts = one ? NULL : &ro;
        g_rs_since = ro.before_ms > 0 || one ? ro.before_ms : ro.before_change || ro.changed_only ? bd_change_since(cat) : 0;
        if (ro.changed_only) say_held_not_in(cat); /* and again at the end, with the result */
        bd_status s = one ? bd_restore_version_ex(cat, version_id, dest, &ro, &rs, log_line, NULL)
                          : bd_restore_ex(cat, source_id, rel, dest, &ro, &rs, log_line, NULL);
        /* Some files wait for the passphrase after all (one version, or
         * copies the plan did not count on): asked for once. */
        if (s == BD_OK && rs.files_need_passphrase && !bd_catalog_is_unlocked(cat) && !asked) {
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
                            : bd_restore_ex(cat, source_id, rel, dest, &ro, &more, log_line, NULL);
                    /* One report for both: what the first run restored the
                     * second found already there. */
                    more.files_already_there -= rs.files_restored;
                    if (more.files_already_there < 0) more.files_already_there = 0;
                    more.files_restored += rs.files_restored;
                    more.bytes_restored += rs.bytes_restored;
                    more.files_beside += rs.files_beside;
                    more.files_older_version += rs.files_older_version;
                    more.files_older_damaged += rs.files_older_damaged;
                    more.files_older_retired += rs.files_older_retired;
                    more.files_older_unread += rs.files_older_unread;
                    rs = more;
                }
            }
        }
        if (s == BD_ERR_CANCELLED) return stopped_more(cat, "restore", ": run the same restore again to carry on");
        if (s == BD_ERR_DRIVE_GONE) return drive_gone(cat);
        if (s == BD_ERR_IO) {
            /* Where it goes is full or cannot be written: not a fault in
             * BRODALF, so no error report. */
            print_restore_stats(cat, &rs);
            clear_progress();
            fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
            if (bd_catalog_save(cat) != BD_OK) return die_save(cat);
            set_cat(NULL);
            close_cat(cat);
            return 1;
        }
        if (s != BD_OK) return die(cat, "restore failed");
        /* Nothing restored into a folder made for it: no empty folders left. */
        if (!dest_was_there && !rs.files_restored) remove_empty_folders(dest, 0);
        /* Nothing matched at all: why, not "0 restored" alone (critique
         * 0.25.0, 43). */
        int nothing = !one && !rs.files_restored && !rs.files_already_there && !restore_left(&rs);
        if (nothing) g_rs_nothing = nothing_why(cat, source_id, rel, &ro, g_before_text);
        g_rs_few = plain && !nothing;
        print_restore_stats(cat, &rs);
        if (rs.files_offline > rs.files_retired || rs.files_older_version || rs.files_failed) tell_other_disks(cat);
        const int few = g_rs_few > 1;
        if (ro.changed_only && say_held_not_in(cat)) problems = 1; /* said before it ran too */
        if (nothing && !g_json) {
            printf("nothing to restore: %s\n", nothing_why(cat, source_id, rel, &ro, g_before_text));
        }
        /* The files may be back as a change of many of them left them. */
        if (past && !nothing && !g_past_doubt) {
            /* Theirs, as said above. */
        } else if (past && !nothing)
            printf(g_way_back ? "among them are files as a change of many at once left them, perhaps ransomware: see above for how to get\n"
                                "them as they were before it, into another folder\n"
                              : "among them may be files as a change of many at once left them, perhaps ransomware: see above\n");
        else if (!past && !g_json && !one && !ro.before_ms && !ro.before_change && !ro.deleted_only && (nothing || !ro.changed_only)) say_mass_past(cat, source_id, rel);
        if (plain && mass_past_unasked(cat, source_id, rel)) problems = 1;
        if (few || g_rs_untold || g_rs_others || rs.files_unaccounted) problems = 1;
        if (nothing && before_any_scan(cat, source_id, &ro)) problems = 1;
        /* A file that came back older than it is, or could not be written,
         * is a problem too: a script can tell (critique 0.21.0, 38). */
        if (restore_left(&rs) || rs.files_older_version) problems = 1;
        if (!one && !ro.before_ms && !ro.deleted_only && unlisted_of(cat, source_id, rel)) problems = 1;
        if (hit) problems = 1;
        if (g_rs_then) problems = 1;
        save = 1;
    } else if (strcmp(cmd, "restore-plan") == 0) {
        if ((rc_drv = connect_reading(cat, argc, argv)) != 0) { close_cat(cat); return rc_drv; }
        /* BRODALF_PASSPHRASE or --recovery-key unlocks first, as for
         * restore: what needs the passphrase is counted as it is then
         * (full pass 0.23.0, U124). */
        if (unlock_if_given(cat) != 0) { close_cat(cat); return 1; }
        int64_t source_id = root_opt(cat, argc, argv);
        if (source_id < 0) { close_cat(cat); return 1; }
        int64_t total = 0, none = 0;
        plan_steps steps = {0, 0, 0};
        int few = 0;
        bd_restore_opts ro;
        memset(&ro, 0, sizeof(ro));
        ro.deleted_only = has_flag(argc, argv, "--deleted");
        ro.keep_both = has_flag(argc, argv, "--keep-both");
        if (restore_choices(cat, argc, argv, &ro)) return 1;
        const char *rel = opt(argc, argv, "--path");
        int rp = restore_path(cat, &source_id, &rel, &ro, "planned");
        if (rp) return rp;
        if (opt(argc, argv, "--dest") && bd_restore_dest_ok(cat, opt(argc, argv, "--dest")) != BD_OK)
            return refuse(cat, bd_catalog_error(cat));
        /* The warnings restore gives for the same place (U76). */
        if (opt(argc, argv, "--dest")) {
            char *what = NULL;
            const char *pd = opt(argc, argv, "--dest");
            int odd = bd_restore_dest_check(cat, source_id, pd, &what);
            if (odd == 1)
                fprintf(stderr, "warning: %s is in the backup root %s: what is restored there is backed up again as new files\n",
                        pd, what ? what : "");
            else if (odd == 2)
                fprintf(stderr, "warning: %s is in a backup drive's BRODALF folder, among the copies: restore refuses it"
                                " without --yes; restore somewhere else\n", pd);
            free(what);
        }
        if (g_json) { J_OBJ(NULL); J_ARR("drives"); }
        if (say_restore_hit(cat, source_id, rel, &ro)) problems = 1;
        if (!g_json) puts("plug these in, in this order:");
        g_rs_before = ro.before_change ? 0 : ro.before_ms;
        bd_restore_counts counts;
        bd_status s = bd_restore_plan_counts(cat, source_id, rel, opt(argc, argv, "--dest"), &ro, print_plan_step, &steps, &counts);
        total = counts.files;
        none = counts.files_no_copy;
        int64_t need = 0, freeb = -1;
        if (s == BD_OK && opt(argc, argv, "--dest")) {
            need = steps.bytes - counts.bytes_holes;
            freeb = bd_free_space_at(opt(argc, argv, "--dest"));
        }
        const int64_t left = plan_left(&counts, steps.sealed, ro.keep_both, freeb >= 0 && need > freeb);
        const int64_t as_then = total + counts.files_checked - counts.files_older - left - counts.files_left_out_there;
        if (g_json) {
            J_END_ARR();
            j_int("files", total);
            if (!ro.before_ms && !ro.before_change) hit_json(cat, source_id, rel);
            j_int("files_no_copy", none - counts.files_retired);
            j_int("files_retired", counts.files_retired);
            j_int("files_no_good_copy", counts.files_no_good_copy);
            j_int("files_older_version", counts.files_older);
            if (s == BD_OK) say_not_followed(cat, source_id, rel, &ro, 1);
            if (s == BD_OK && total && !ro.before_ms && !ro.before_change && !ro.deleted_only && !ro.changed_only)
                few = say_few(cat, source_id, rel, 1, -1) != 0;
            if (s == BD_OK && !total && !counts.files_checked)
                j_str("nothing_to_restore", nothing_why(cat, source_id, rel, &ro, g_before_text));
            if (g_rs_before && say_then(cat, source_id, rel, 1, as_then, left + counts.files_older)) problems = 1;
            if (g_rs_before) {
                J_ARR("no_copy");
                bd_list_restore_no_copy(cat, source_id, rel, &ro, no_copy_cb, NULL);
                J_END_ARR();
            }
            if (opt(argc, argv, "--dest")) {
                j_int("files_to_compare", counts.files_to_compare);
                j_int("files_in_the_way", counts.files_in_the_way);
                j_int("files_left_out_other_there", counts.files_left_out_there);
                j_int("files_link", counts.files_link);
                j_int("files_already_there", counts.files_checked);
                j_int("bytes_needed", need);
                j_int("bytes_free", freeb);
            }
            lacks_json(cat);
            J_END();
        }
        if (s == BD_ERR_CANCELLED) {
            fail_kind("stopped");
            fprintf(msg_out(), "stopped\n");
            close_cat(cat);
            return 3;
        }
        if (s != BD_OK) return die(cat, "cannot plan the restore");
        if (!g_json) {
            if (!steps.n) puts("  (nothing to plug in)");
            /* Backed up, but every copy damaged or missing: not "no copy
             * anywhere" (U71). */
            bd_restore_hit rh = {0, 0, 0, 0}; /* said above */
            if (!ro.before_ms && !ro.before_change && !ro.changed_only) bd_restore_hit_get(cat, source_id, rel, &rh);
            int64_t no_copy = none - counts.files_retired - counts.files_no_good_copy;
            if (!rh.gone || rh.came > no_copy) rh.came = 0;
            printf(g_rs_before ? "%lld file%s to restore, %lld never backed up as they were then" : "%lld file%s to restore, %lld with no copy anywhere",
                   (long long)(total - rh.came), PL(total - rh.came), (long long)(no_copy - rh.came));
            if (rh.came) printf(", without the %lld that came in that change", (long long)rh.came);
            int unsure = counts.files_no_good_copy && gone_unsure(cat);
            if (counts.files_no_good_copy)
                printf(unsure ? ", %lld with no good copy known so far (each copy was found damaged, missing or unreadable)"
                              : ", %lld with no good copy left (each copy was found damaged, missing or unreadable)",
                       (long long)counts.files_no_good_copy);
            putchar('\n');
            if (unsure) say_gone_places(cat, 0, counts.files_no_good_copy);
            if (counts.copies_untried)
                printf("%s found damaged, missing or unreadable before %s not read again here, for want of time or of the passphrase: the restore\n"
                       "does so, and may bring back more, or newer, than this says\n", count_of(counts.copies_untried, "copy", "copies"),
                       counts.copies_untried == 1 ? "was" : "were");
            say_not_followed(cat, source_id, rel, &ro, 1);
            if (!total && !counts.files_checked)
                printf("nothing to restore: %s\n", nothing_why(cat, source_id, rel, &ro, g_before_text));
            if (!ro.before_ms && !ro.before_change && !ro.deleted_only && (!total || !ro.changed_only)) {
                say_mass_past(cat, source_id, rel);
                if (total && !ro.changed_only) few = say_few(cat, source_id, rel, 1, -1) != 0;
            }
            if (g_rs_before) say_own_as_then(cat, source_id, rel, g_rs_before);
            /* As the restore will say it (critique 0.25.0, 42). */
            if (counts.files_older)
                printf("%lld of them %s back only as an older version (%s newest contents were never backed up or read by\n"
                       "a scan, have no good copy left, or are only on drives marked lost or broken%s)\n", (long long)counts.files_older, counts.files_older == 1 ? "comes" : "come",
                       counts.files_older == 1 ? "its" : "their", bd_drives_wiped(cat) ? ", or found wiped" : "");
            if (g_rs_before && none > counts.files_retired) {
                int named = 0;
                puts("these cannot come back as they were then:");
                bd_list_restore_no_copy(cat, source_id, rel, &ro, no_copy_cb, &named);
                if (named > NO_COPY_SHOWN) printf("  and %d more (--json lists them all)\n", named - NO_COPY_SHOWN);
            }
            if (g_rs_before && say_then(cat, source_id, rel, 1, as_then, left + counts.files_older)) problems = 1;
            retired_names rn;
            char rw[1400];
            if (counts.files_retired && retired_find(cat, source_id, rel, 0, &rn)) {
                retired_words(&rn, rw, sizeof(rw));
                printf("%lld of them %s %s\n", (long long)counts.files_retired, counts.files_retired == 1 ? "is" : "are", rw);
            }
            if (counts.files_to_compare)
                printf(counts.files_to_compare == 1
                           ? "%lld of them already has a file of the same size where it goes: the restore compares the two,"
                             " and leaves it be when it is the same\n"
                           : "%lld of them already have a file of the same size where they go: the restore compares each,"
                             " and leaves it be when it is the same\n",
                       (long long)counts.files_to_compare);
            if (counts.files_in_the_way)
                printf("%lld of them %s another file (or a folder) where %s: %s\n", (long long)counts.files_in_the_way,
                       counts.files_in_the_way == 1 ? "has" : "have", counts.files_in_the_way == 1 ? "it goes" : "they go",
                       counts.files_in_the_way == 1 ? (ro.keep_both ? "it is restored beside it" : "left alone and listed, or use --keep-both")
                                                    : (ro.keep_both ? "each is restored beside it" : "left alone and listed, or use --keep-both"));
            if (counts.files_left_out_there)
                printf("%lld of them %s left alone: a skip rule leaves %s out of backups, and there is another file where %s\n", (long long)counts.files_left_out_there,
                       counts.files_left_out_there == 1 ? "is" : "are", counts.files_left_out_there == 1 ? "it" : "them",
                       counts.files_left_out_there == 1 ? "it goes" : "they go");
            /* Left alone by the restore, so by the plan too (U112, U129). */
            if (counts.files_link)
                printf("%lld of them would be left alone: on the way to where %s, a folder is a link or junction to another\n"
                       "folder, or a file is where a folder must go; nothing is restored through it\n",
                       (long long)counts.files_link, counts.files_link == 1 ? "it goes" : "they go");
            if (counts.files_checked)
                printf("%s already there: this restore compared %s before, and %s not changed since\n",
                       count_of(counts.files_checked, "file is", "files are"), counts.files_checked == 1 ? "it" : "them",
                       counts.files_checked == 1 ? "it has" : "they have");
            if (freeb >= 0 && need > freeb) {
                char a[32], b[32];
                human_bytes(need, a, sizeof(a));
                human_bytes(freeb, b, sizeof(b));
                printf("this needs %s, but only %s is free at --dest: free up space or restore somewhere else\n", a, b);
            }
            say_lacks(cat, -1);
        }
        /* The restore would end with 2 for them, as it does. */
        if (few || left || counts.files_older || (!ro.before_ms && !ro.deleted_only && unlisted_of(cat, source_id, rel)) || (!total && !counts.files_checked && before_any_scan(cat, source_id, &ro))) problems = 1;
    } else if (strcmp(cmd, "need") == 0) {
        /* BRODALF_PASSPHRASE or --recovery-key unlocks first, as for
         * restore: what needs the passphrase is counted as it is then
         * (full pass 0.23.0, U124). */
        if (unlock_if_given(cat) != 0) { close_cat(cat); return 1; }
        /* Which drives are plugged in, as backup finds them, so one that is
         * is not told to be plugged in (UX review 0.20.0, 10). */
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        tell_lost_partners(cat);
        doubt_ctx doubt;
        int doubts = drive_doubts(cat, 1, &doubt);
        bd_safety sf;
        if (bd_safety_get(cat, 0, &sf) != BD_OK) return die(cat, "cannot work out what needs backing up");
        const bd_risk_stats rs = sf.risk;
        bd_target t;
        bd_target_get(cat, &t);
        bd_risk_help h;
        /* Files of roots a backup leaves out are no drive's to help
         * (critique 0.23.0, U11); of the rest, those no drive can take
         * and the drives the goal still asks for (U110). */
        const int64_t away = sf.waiting;
        char failing[256] = ""; /* a drive named as one that gives read errors */
        int goal_said = 0; /* the goal's advice is given once (critique 0.25.0, 39) */
        bd_risk_unhelped_info un;
        memset(&un, 0, sizeof(un));
        /* Also with nothing at risk: how many drives count (critique 0.26.0, 57). */
        bd_risk_unhelped(cat, &un);
        /* Files no scan has read, and cloud files, wait for no drive
         * (critique 0.26.0, 1, 25). */
        int64_t helpable = rs.files_at_risk - away - un.files_unread - un.files_cloud - un.files_behind;
        int have = helpable > 0 && bd_suggest_drive(cat, &h) == BD_OK;
        const char *unusable = have ? plugged_unusable(cat, &h) : NULL;
        const char *plug_note = !have || h.connected ? ""
                                : unusable ? "  (it is plugged in, but cannot be used until its drive ID file is put right: see above)"
                                           : "  (once it is plugged in)";
        /* Many files changed at once: a backup stops for them, so need
         * says so before its backup command (U228). */
        int64_t m_held = 0, m_changed = 0;
        char mass_on[256];
        int mass = suggested_mass(cat, have ? &h : NULL, &m_held, &m_changed, mass_on, sizeof(mass_on));
        /* Roots the last scan held back or did not find: nothing in them is
         * backed up, new files included, until the user says what happened
         * (critique 0.25.0, 10; 0.26.0, 7). */
        const bd_unseen us = sf.unseen;
        int64_t roots_held = roots_away(&us);
        if (g_json) {
            J_OBJ(NULL);
            j_bool("mass_change", mass);
            j_int("roots_held", us.roots_held);
            unseen_json(&us);
            if (mass) j_int("mass_change_files", m_changed);
            if (mass && mass_on[0]) j_str("mass_change_drive", mass_on);
            j_int("files_total", rs.files_total);
            j_int("files_at_risk", rs.files_at_risk);
            j_int("oldest_scan_ms", bd_oldest_scan_ms(cat));
            j_int("bytes_at_risk", rs.bytes_at_risk);
            j_int("roots_not_scanned", rs.roots_not_scanned);
            j_int("files_need_passphrase", rs.files_need_passphrase);
            j_int("files_root_away", away);
            j_int("files_no_drive", un.files_no_drive);
            j_int("files_no_room", un.files_no_room);
            j_int("drives_that_count", un.drives_that_count);
            j_int("looked_through_longest_ago_ms", looked_longest_ago(cat)); /* as of when their copies are counted */
            j_int("drives_more_needed", un.drives_more);
            lacks_json(cat);
            j_int("drives_wiped", doubt.wiped);
            j_int("drives_wiped_set_up_new", doubt.taken);
            j_int("drives_maybe_wiped", doubt.maybe_wiped);
            j_int("drives_to_plug_in_once", doubt.once);
            j_int("drives_folder_moved", doubt.moved);
            j_int("drives_maybe_one_disk", doubt.maybe_same);
            j_int("drives_without_id_file", doubt.no_id);
            if (have) risk_help_json("plug_in", &h);
            risk_held_ctx rh = {NULL, 0, 0, 0};
            J_ARR("drives_held");
            if (helpable > 0) bd_list_risk_held(cat, print_risk_held, &rh);
            J_END_ARR();
            copy_behind cb = {cat, 0};
            J_ARR("drives_copy_behind");
            bd_list_media_light(cat, copy_behind_cb, &cb);
            J_END_ARR();
            if (unusable) j_str("plug_in_problem", unusable);
            J_END();
        } else {
            char size[32];
            human_bytes(rs.bytes_at_risk, size, sizeof(size));
            /* "fewer than 1 copy in 1 place" is no copy (critique 0.25.0, 31). */
            if (t.copies == 1)
                printf("%lld of %s (%s) %s no copy yet\n", (long long)rs.files_at_risk,
                       count_of(rs.files_total, "file", "files"), size, rs.files_at_risk == 1 ? "has" : "have");
            else
                printf("%lld of %s (%s) %s fewer than %s in %s\n", (long long)rs.files_at_risk,
                       count_of(rs.files_total, "file", "files"), size, rs.files_at_risk == 1 ? "has" : "have",
                       count_of(t.copies, "copy", "copies"), count_of(t.places, "place", "places"));
            say_scan_when(cat);
            say_looked_when(cat);
            say_by_date(cat, -1, stdout);
            /* g_left is empty here: only the stopped roots (U148). */
            bd_list_source_rows(cat, status_left_out, NULL);
            say_not_scanned(cat, rs.roots_not_scanned, stdout);
            say_unread(cat, 0, 5, stdout);
            say_behind(cat, 0, 5, stdout);
            say_change_brought(cat);
            if (away) bd_risk_roots_away(cat, print_root_away, NULL, NULL);
            if (roots_held) bd_list_roots_left_out(cat, 0, print_held_root, NULL, NULL);
            /* Files in folders set to be encrypted wait for the passphrase,
             * not for a drive: plugging one in alone backs none of them up
             * (critique 0.21.0, 12). */
            int64_t pw = rs.files_need_passphrase;
            if (pw) say_key_env();
            if (rs.files_at_risk && pw >= rs.files_at_risk) {
                printf("%s set to be encrypted, so plugging in a drive alone backs %s up: back up\n"
                       "with the passphrase (a backup in a terminal asks for it; BRODALF_PASSPHRASE for scripts):\n",
                       rs.files_at_risk == 1 ? "it is in a folder" : "they are in folders",
                       rs.files_at_risk == 1 ? "nothing" : "none of them");
                if (have) {
                    printf(CATF("  brodalf-cli backup <database> \"%s\"%s\n"), h.label, plug_note);
                } else
                    puts(CATT("  brodalf-cli backup <database> <drive name>"));
                puts(CATT("which files: brodalf-cli at-risk <database>"));
            } else if (helpable > 0) {
                if (pw)
                    printf("%lld of them %s set to be encrypted and wait%s for the passphrase: a backup copies %s\n"
                           "only with it (a backup in a terminal asks for it; BRODALF_PASSPHRASE for scripts)\n",
                           (long long)pw, pw == 1 ? "is in a folder" : "are in folders", pw == 1 ? "s" : "", pw == 1 ? "it" : "them");
                if (mass) say_mass_open(m_held, m_changed, mass_on, have && h.connected ? h.label : NULL);
                risk_held_ctx rh = {NULL, 0, 0, 0};
                bd_list_risk_held(cat, print_risk_held, &rh);
                /* What to do next (UX review 0.19.0, 32). */
                if (mass) {
                    /* Said above. */
                } else if (have) {
                    /* One plugged in already is not to be plugged in
                     * (critique 0.25.0, 31). */
                    printf(h.connected ? "back up to it next:\n" : "plug in next, and back up to it:\n");
                    print_risk_help(NULL, &h);
                    printf(CATF("  brodalf-cli backup <database> \"%s\"%s\n"), h.label, plug_note);
                    /* What that backup leaves short, and why (U110). */
                    int64_t left = helpable - (h.files_fit < h.files ? h.files_fit : h.files);
                    if (left > 0)
                        printf("after it, %s still short of the goal:\n", count_of(left, "file is", "files are"));
                    if (left > 0 && un.files_no_room)
                        printf("  %s no drive of yours has the room for: %s another or a bigger drive\n",
                               count_of(un.files_no_room, "file", "files"), un.files_no_room == 1 ? "it needs" : "they need");
                    rh.indent = "  ";
                    if (left > 0 && rh.n) bd_list_risk_held(cat, print_risk_held, &rh);
                    if (left > 0 && un.drives_more <= rh.checks) goal_said = 1; /* they count again after it */
                    if (left > 0 && un.files_no_drive > rh.most && doubt.wiped)
                        /* One thing to do, not two (the wiped drive again,
                         * and yet another drive). */
                        printf("  %s only the wiped drive can take: set it up again as said above, then back up to it\n",
                               count_of(un.files_no_drive, "file", "files"));
                    else if (left > 0 && un.files_no_drive > rh.most && doubt.back)
                        printf("  %s only the drive whose folder was moved can take: put it back as said above, then back up to it\n",
                               count_of(un.files_no_drive, "file", "files"));
                    else if (left > 0 && un.files_no_drive > rh.most && doubt.unseen) {
                        printf("  %s, as far as is known now: ", count_of(un.files_no_drive, "file", "files"));
                        say_plug_in_first(&doubt);
                    }
                    else if (left > 0 && un.files_no_drive > rh.most)
                        printf("  %s no drive of yours can give a copy that counts: set up another drive, on another disk\n",
                               count_of(un.files_no_drive, "file", "files"));
                    if (left > un.files_no_room + un.files_no_drive) {
                        /* Another drive is promised only when one has room
                         * for some of them (critique 0.26.0, 50). */
                        int64_t w[2] = {h.media_id, 0};
                        bd_list_risk_help(cat, other_help_cb, w);
                        if (w[1])
                            puts("  the others go to another drive afterwards: run need again after this backup");
                        else
                            printf("  %s it has no room for once it took the rest, and neither has another drive of yours:\n"
                                   "  set up another or a bigger drive, on another disk\n",
                                   count_of(left - un.files_no_room - un.files_no_drive, "file", "files"));
                    }
                } else {
                    /* With no drive at all there is nothing for drives to
                     * explain (critique 0.21.0, 35). */
                    media_count mc = {0, 0};
                    bd_list_media_light(cat, media_count_cb, &mc);
                    char ro[256] = "";
                    bd_list_risk_help(cat, refused_help_cb, ro);
                    bd_list_risk_help(cat, failing_help_cb, failing);
                    if (failing[0])
                        printf(CATF("\"%s\" would help, but it gives read errors: set up another drive, on another disk than your\n"
                                    "files, and back up to that one:\n"
                                    "  brodalf-cli drive <database> <drive folder> <name>\n"), failing);
                    else if (ro[0])
                        printf(CATF("\"%s\" would help, but it was read-only at its last backup: make it writable (a write-protect "
                                    "switch, or the disk's settings), then back up to it:\n  brodalf-cli backup <database> \"%s\"\n"),
                               ro, ro);
                    else if (rh.n) {
                        rh.indent = "";
                        bd_list_risk_held(cat, print_risk_held, &rh);
                        if (un.drives_more <= rh.checks) goal_said = 1; /* they count again after it */
                    }
                    /* They count, but are full (critique 0.26.0, 50). */
                    else if (un.files_no_room && !un.files_no_drive)
                        say_no_room(&un);
                    else if (doubt.back) {
                        puts(PUT_BACK);
                        if (un.drives_more <= doubt.back) goal_said = 1;
                    }
                    /* Plugged in, it counts, with what it holds: before any other drive is set up. */
                    else if (doubt.unseen) {
                        say_plug_in_first(&doubt);
                        if (un.drives_more <= doubt.unseen + doubt.wiped) goal_said = 1;
                    }
                    /* The wiped drive said above is the one to use again. */
                    else if (doubt.wiped) {
                        puts("set the wiped drive up again as said above, then back up to it");
                        if (un.drives_more <= doubt.wiped) goal_said = 1;
                    }
                    /* With the goal's advice in it, not again in a second
                     * paragraph (critique 0.25.0, 39). */
                    else if (un.drives_more > 0 && mc.drives) {
                        char counted[64];
                        drives_counted_text(&un, counted, sizeof(counted));
                        printf(CATF("none of your drives can help: set up another drive, on another disk than your files (your goal\n"
                                    "is %d %s of every file, each on a separate disk, but %s: %s more)\n"
                                    "  brodalf-cli drive <database> <drive folder> <name>\n"
                                    "(brodalf-cli drives <database> says why a drive does not count)\n"),
                               un.copies_wanted, un.copies_wanted == 1 ? "copy" : "copies", counted,
                               count_of(un.drives_more, "drive", "drives"));
                        goal_said = 1;
                    } else if (un.drives_more > 0) {
                        printf(CATF("you have no backup drive yet: set one up, on another disk than your files (your goal is %d %s\n"
                                    "of every file, each on a separate disk: %s in all)\n"
                                    "  brodalf-cli drive <database> <drive folder> <name>\n"),
                               un.copies_wanted, un.copies_wanted == 1 ? "copy" : "copies",
                               count_of(un.drives_more, "drive", "drives"));
                        goal_said = 1;
                    } else if (!mc.drives)
                        puts(CATT("you have no backup drive yet: set one up, on another disk than your files\n"
                                  "  brodalf-cli drive <database> <drive folder> <name>"));
                    else
                        puts(CATT("none of your drives can help: set up another drive, on another disk than your files\n"
                                  "  brodalf-cli drive <database> <drive folder> <name>\n"
                                  "(brodalf-cli drives <database> says why a drive does not count)"));
                }
                puts(CATT("which files: brodalf-cli at-risk <database>"));
            }
            /* A goal of more copies than there are drives that count can
             * never be met by any backup (U110). */
            /* A wiped drive set up again counts again, and one whose folder
             * is put back. */
            int64_t more = un.drives_more - doubt.wiped - doubt.back - doubt.unseen;
            if (helpable > 0 && more > 0 && !goal_said) {
                char counted[64];
                drives_counted_text(&un, counted, sizeof(counted));
                printf(CATF("your goal is %d %s of every file, each on a separate disk, but %s: %sset up %s more, on other disks\n"
                            "  brodalf-cli drive <database> <drive folder> <name>\n"),
                       un.copies_wanted, un.copies_wanted == 1 ? "copy" : "copies", counted,
                       (doubt.wiped != 0) + (doubt.back != 0) + (doubt.unseen != 0) > 1 ? "besides those said above, "
                       : doubt.unseen ? "once that drive was plugged in, " : doubt.wiped ? "besides the wiped one, "
                                                                    : doubt.back    ? "once that folder is back, "
                                                                                    : "",
                       count_of(more, "drive", "drives"));
            }
        }
        if (!g_json) {
            copy_behind cb = {cat, 0};
            bd_list_media_light(cat, copy_behind_cb, &cb);
            say_lacks(cat, -1);
            bd_list_media_light(cat, read_errors_cb, failing);
        }
        /* Files that only wait for their root's disk need no drive. */
        if (sf.to_do || doubts) problems = 1;
    } else if (strcmp(cmd, "status") == 0) {
        int64_t plugged[64];
        connect_plugged_as(cat, plugged, 64, 1);
        tell_lost_partners(cat);
        drive_doubts(cat, 1, NULL);
        int64_t only = 0;
        if (npos > 0 && !(only = media_id_by_label(cat, pos[0]))) { close_cat(cat); return 1; }
        status_ctx sc = {cat, only, 0, 0};
        if (g_json) J_ARR(NULL);
        bd_status s = bd_list_media(cat, print_status, &sc);
        if (g_json) J_END_ARR();
        if (s != BD_OK) return die(cat, "cannot read the drives");
        if (!sc.shown && !g_json) puts(CATT("no drives yet (drive <database> <drive folder> <name> sets one up)"));
        /* Encrypted copies with nothing but the passphrase to open them. */
        if (sc.encrypted && bd_catalog_has_passphrase(cat) && !bd_catalog_has_recovery_key(cat))
            fprintf(msg_out(), CATF("warning: %s encrypted and there is no recovery key yet: if the passphrase is forgotten, %s "
                               "copies can never be read, by you or anyone. brodalf-cli recovery-key <database> --sheet "
                               "FILE.html makes one and its sheet to print.\n"),
                    sc.encrypted == 1 ? "a drive is" : "drives are", sc.encrypted == 1 ? "its" : "their");
        bd_set_progress sets[16];
        int n = 0;
        if (!g_json && !only && sc.shown && bd_backup_sets(cat, sets, 16, &n) == BD_OK) {
            puts("Full copies");
            print_sets(sets, n < 16 ? n : 16);
        }
        if (sc.shown) say_scan_when(cat);
        if (sc.shown && !only) say_looked_when(cat);
        /* What the bars cannot count (critique 0.26.0, 1, 8). */
        bd_unseen us;
        if (!only && bd_unseen_get(cat, 0, &us) == BD_OK) {
            if (!g_json) us.roots_held = us.roots_not_found = 0; /* said below */
            say_unseen(cat, &us, 5, msg_out());
        }
        if (!g_json && !only) {
            bd_list_roots_left_out(cat, 0, collect_left, &g_left, NULL);
            bd_list_source_rows(cat, status_left_out, NULL);
        }
        if (!only) say_lacks(cat, -1);
        if (!g_json && !only) say_change_brought(cat);
        int64_t m_held = 0, m_changed = 0;
        char mass_on[256];
        if (!g_json && !only && suggested_mass(cat, NULL, &m_held, &m_changed, mass_on, sizeof(mass_on))) say_mass_open(m_held, m_changed, mass_on, NULL);
    } else if (strcmp(cmd, "export") == 0) {
        if (npos < 1) { usage(); close_cat(cat); return 1; }
        int64_t rows = 0;
        /* While encryption is in use the list, every file's name in plain
         * text, goes where others could read it only on a yes, as in the
         * window (critique 0.26.0, 67). */
        if (bd_catalog_has_passphrase(cat)) {
            char *what = NULL, q[1600];
            int risk = bd_key_sheet_risk(cat, pos[0], &what);
            if (risk)
                snprintf(q, sizeof(q),
                         risk == 1   ? "%s is inside the backup root %s, so the next backup copies the list to your drives. It names "
                                       "every file in your backup roots in plain text, encrypted folders' too. Write it there anyway?"
                         : risk == 2 ? "%s is on the backup drive \"%s\": anyone who has the drive can read the list, which names every "
                                       "file in your backup roots in plain text, encrypted folders' too. Write it there anyway?"
                                     : "%s is in the extra place \"%s\": anyone who can open that folder can read the list, which names "
                                       "every file in your backup roots in plain text, encrypted folders' too. Write it there anyway?",
                         pos[0], what ? what : "");
            free(what);
            if (risk && !confirm_typed(argc, argv, q)) {
                fail_kind("refused");
                close_cat(cat);
                return 1;
            }
        }
        /* A file there is written over only with --replace (full pass
         * 0.23.0, U04). */
        bd_status es = bd_export_csv(cat, pos[0], has_flag(argc, argv, "--replace"), &rows);
        if (es == BD_ERR_EXISTS) {
            fprintf(stderr, "brodalf: %s is already there: give another file name, or add --replace to write over it "
                            "(nothing was written)\n", pos[0]);
            close_cat(cat);
            return 1;
        }
        if (es == BD_ERR_INVALID) return refuse(cat, bd_catalog_error(cat));
        if (es != BD_OK) return die(cat, "cannot export the file list");
        if (g_json) { J_OBJ(NULL); j_str("file", pos[0]); j_int("rows", rows); J_END(); }
        else printf("wrote %lld file%s to %s\n", (long long)rows, PL(rows), pos[0]);
        say_looked_when(cat);
    } else if (strcmp(cmd, "skip") == 0) {
        int64_t root = root_opt(cat, argc, argv);
        if (root < 0) { close_cat(cat); return 1; }
        char *list = root ? bd_source_skip_get(cat, root) : bd_skip_list_get(cat);
        bd_status st = BD_OK;
        const char *add = opt(argc, argv, "--add"), *file = opt(argc, argv, "--set");
        int reset = has_flag(argc, argv, "--reset");
        /* Every --add is taken, not the first alone, and a line that leaves
         * nothing out is refused (critique 0.25.0, 34). */
        size_t add_len = 0;
        for (int i = 0; add && i + 1 < argc; i++)
            if (strcmp(argv[i], "--add") == 0) {
                const char *a = argv[++i];
                if (bd_skip_line_empty(a)) {
                    free(list);
                    char m[400];
                    snprintf(m, sizeof(m), "--add \"%s\" names no file or folder, so it would leave nothing out; give a name, a "
                                           "pattern like *.tmp or a path from the top of the root like /Old/; nothing was changed", a);
                    return refuse(cat, m);
                }
                add_len += strlen(a) + 1;
            }
        /* One change at a time: --add with --reset would add to a list it
         * also clears (critique 0.23.0, U51). */
        if ((add != NULL) + (file != NULL) + reset > 1) {
            free(list);
            return refuse(cat, "use one of --add, --set and --reset at a time; nothing was changed");
        }
        if (reset) {
            st = root ? bd_source_skip_set(cat, root, NULL) : bd_skip_list_set(cat, NULL);
        } else if (add && list) {
            char *more = malloc(strlen(list) + add_len + 3);
            if (more) {
                size_t n = strlen(list);
                sprintf(more, "%s%s", list, n && list[n - 1] != '\n' ? "\n" : "");
                for (int i = 0; i + 1 < argc; i++)
                    if (strcmp(argv[i], "--add") == 0) {
                        const char *line = argv[++i];
                        /* In the list already: not there twice (critique
                         * 0.26.0, 47). */
                        if (list_has_line(more, line)) {
                            fprintf(msg_out(), "note: \"%s\" is in the list already\n", line);
                            if (root) bd_source_skip_theirs(cat, root, line);
                            continue;
                        }
                        strcat(more, line);
                        strcat(more, "\n");
                    }
                st = root ? bd_source_skip_set(cat, root, more) : bd_skip_list_set(cat, more);
                free(more);
            }
        } else if (file) {
            /* Read whole: a list too long for the database is refused with
             * its size, never cut (critique 0.25.0, 5). Past 1 MB the rest
             * is only counted. */
            FILE *f = fopen(file, "rb");
            if (!f) { free(list); return refuse(cat, "cannot read that file"); }
            size_t cap = 1 << 20, n = 0;
            char *buf = malloc(cap + 1);
            int read_err = 0;
            long long total = 0;
            if (buf) {
                n = fread(buf, 1, cap, f);
                total = (long long)n;
                char scrap[8192];
                size_t k;
                while (n == cap && (k = fread(scrap, 1, sizeof(scrap), f)) > 0) total += (long long)k;
                read_err = ferror(f);
            }
            fclose(f);
            if (!buf) { free(list); return die(cat, "out of memory"); }
            if (read_err) { free(buf); free(list); return refuse(cat, "cannot read that file to the end; nothing was changed"); }
            buf[n] = '\0';
            char m[300];
            if (memchr(buf, '\0', n)) {
                snprintf(m, sizeof(m), "%s holds a zero byte, so it is not a text file of patterns; nothing was changed", file);
                free(buf);
                free(list);
                return refuse(cat, m);
            }
            if ((size_t)total > n) {
                snprintf(m, sizeof(m), "the skip list is %lld bytes, and one can be at most 16383 bytes (16 KB); nothing was "
                                       "changed", total);
                free(buf);
                free(list);
                return refuse(cat, m);
            }
            st = root ? bd_source_skip_set(cat, root, buf) : bd_skip_list_set(cat, buf);
            free(buf);
        }
        /* Too long (the engine says by how much): nothing was changed. */
        if (st == BD_ERR_INVALID) { free(list); return refuse(cat, bd_catalog_error(cat)); }
        if (st != BD_OK) { free(list); return die(cat, "cannot change the skip list"); }
        if (add || file || reset) {
            if (bd_catalog_save(cat) != BD_OK) { free(list); return die_save(cat); }
            free(list);
            list = root ? bd_source_skip_get(cat, root) : bd_skip_list_get(cat);
            save = 1;
            /* As the scan says it (critique 0.23.0, U51). --reset takes
             * lines away, so it says what that does (critique 0.25.0, 27). */
            if (reset && root)
                fprintf(msg_out(), "the root's own skip list is empty now: files it left out are backed up again from the next scan\n");
            else if (reset)
                fprintf(msg_out(), "the skip list is BRODALF's default again: files it no longer leaves out are backed up again from the\n"
                                   "next scan, and files the default leaves out stay in their folders but are no longer backed up\n");
            else
                fprintf(msg_out(), "files already in the database that this leaves out stay in their folders, but are no longer backed up\n"
                                   "from the next scan; the database keeps them with their copies (deleted lists them)\n");
            if (!g_json) bd_skip_list_told(cat, told_line, NULL);
        }
        if (g_json) {
            J_OBJ(NULL);
            j_str("patterns", list ? list : "");
            if (add || file || reset) {
                J_ARR("lines_that_went_too");
                bd_skip_list_told(cat, told_json, (void *)1);
                J_END_ARR();
                J_ARR("still_left_out");
                bd_skip_list_told(cat, told_json, NULL);
                J_END_ARR();
            }
            J_END();
        } else fputs(list ? list : "", stdout);
        free(list);
    } else {
        usage();
        close_cat(cat);
        return 1;
    }

    /* Lines BRODALF now leaves out by default, added to the saved list as
     * the catalog opened: said when that is saved. */
    int added = save ? bd_skip_list_new_defaults(cat) : 0;
    /* A database that cannot be written (on a read-only disk): what a
     * reading command or a restore learned is not kept, and said so
     * (critique 0.23.0, U38). */
    if (save && bd_catalog_read_only(cat) && strcmp(cmd, "restore") == 0) {
        fprintf(stderr, "note: the database's folder cannot be written (a read-only disk, or no permission), so what this "
                        "restore noted was not kept in it\n");
        save = added = 0;
    }
    if (save && bd_catalog_save(cat) != BD_OK) return die_save(cat);
    if (added > 0)
        fprintf(msg_out(),
                "the skip list has %d more line%s that BRODALF now leaves out by default (brodalf-cli skip shows it); "
                "files already in the database that %s leaves out stay in their folders, but are no longer backed up from the next scan\n",
                added, added == 1 ? "" : "s", added == 1 ? "it" : "they");
    if (save == 1) forget_cut(cat);
    if (g_suggest_key) suggest_recovery_key(cat);
    set_cat(NULL);
    close_cat(cat);
    return problems ? 2 : 0;
}

static void wait_a_bit(void)
{
#ifdef _WIN32
    Sleep(200);
#else
    struct timespec t = {0, 200 * 1000000};
    nanosleep(&t, NULL);
#endif
}

/* Wait for the disk with the database: 1 once the database is open again. */
int bd_test_db_away_ms = 10 * 60 * 1000;

static int wait_for_database(bd_catalog *cat)
{
    static int at_once; /* times it failed though its disk never was away */
    const char *t = getenv("BRODALF_TEST_DB_AWAY_MS");
    int64_t until = now_ms() + (t ? atoi(t) : bd_test_db_away_ms);
    int waited = 0;
    set_cat(cat);
    signal(SIGINT, on_interrupt);
    for (;;) {
        bd_status s = bd_catalog_reopen(cat);
        if (s == BD_OK) {
            at_once = waited ? 0 : at_once + 1;
            if (at_once > 3) {
                fprintf(stderr, "brodalf: the disk with the database fails again and again: look after that disk first\n");
                return 0;
            }
            bd_catalog_job_cut_seen(cat); /* the job goes on: not told as cut short by a power cut */
            fprintf(msg_out(), "the database is open again: %s goes on\n", g_job);
            bd_applog("the database is open again: %s goes on", g_job);
            return 1;
        }
        if (bd_catalog_failed_on_disk(cat) != ENODEV && s != BD_ERR_LOCKED) {
            fprintf(stderr, "brodalf: %s\n", bd_catalog_error(cat));
            bd_applog("%s", bd_catalog_error(cat));
            return 0;
        }
        if (!waited)
            fprintf(msg_out(), "waiting for the disk with the database: plug it in again (or connect the share), and %s goes on by itself. "
                               "Ctrl+C ends the wait\n", g_job);
        waited = 1;
        fflush(msg_out());
        for (int i = 0; i < 5 && !g_stop_asked; i++) wait_a_bit();
        if (g_stop_asked || now_ms() >= until) {
            fprintf(stderr, "brodalf: %s was cut short, as the disk with the database is not there. What it did until then is kept: run the "
                            "same command again once the disk is plugged in\n", g_job);
            return 0;
        }
    }
}

/* The command; a job that lost the disk with the database is run again once
 * that is back, and finds there what it did before. */
static int run_through(int argc, char **argv)
{
    int rc = run(argc, argv);
    while (g_again) {
        bd_catalog *cat = g_again;
        if (!wait_for_database(cat)) {
            g_again = NULL;
            set_cat(NULL);
            bd_catalog_close(cat);
            return g_stop_asked ? 3 : 4;
        }
        set_cat(NULL);
        /* As at the start. */
        while (j_depth > 0) j_close(j_closer[j_depth]);
        g_jlen = 0;
        g_jvalues = 0;
        g_jkey = NULL;
        j_first[0] = 1;
        g_err_kind = NULL;
        g_err_said[0] = 0;
        g_err_len = 0;
        g_nleft_drv = g_plug_wiped = g_plug_left_out = g_plug_unidentified = g_scanned_now = g_db_went = g_target_kind = 0;
        g_progress_drive[0] = g_log_drive[0] = 0;
        rc = run(argc, argv);
    }
    return g_db_went && (rc == 0 || rc == 2) ? 4 : rc;
}

#ifdef _WIN32
int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    int argc;
    wchar_t *line = winargs_paths(GetCommandLineW());
    wchar_t **wargv = CommandLineToArgvW(line ? line : GetCommandLineW(), &argc);
    free(line);
    char **argv = calloc((size_t)argc + 1, sizeof(char *));
    for (int i = 0; wargv && argv && i < argc; i++) {
        argv[i] = bd_utf8(wargv[i]);
        if (!argv[i]) return 1;
    }
    LocalFree(wargv);
    g_pos = calloc((size_t)argc + 1, sizeof(*g_pos));
    if (!argv || !g_pos) return 1;
    g_run_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    SetConsoleCtrlHandler(on_console_event, TRUE);
    int rc = run_through(argc, argv);
    if (g_read_failed && (rc == 0 || rc == 2)) {
        fail_kind("failed");
        rc = 1;
    }
    rc = json_finish(rc);
    if (g_run_done) SetEvent(g_run_done);
    free(g_pos);
    return rc;
}
#else
int main(int argc, char **argv)
{
    g_pos = calloc((size_t)argc + 1, sizeof(*g_pos));
    if (!g_pos) return 1;
    int rc = run_through(argc, argv);
    if (g_read_failed && (rc == 0 || rc == 2)) {
        fail_kind("failed");
        rc = 1;
    }
    rc = json_finish(rc);
    free(g_pos);
    return rc;
}
#endif
