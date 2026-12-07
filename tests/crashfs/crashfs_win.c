/* crashfs_win: the Windows recorder for tests/crashfs/power_cut_win.py, the
 * counterpart of crashfs.c (Linux). Built only for the Windows tests, never
 * shipped in BRODALF.
 *
 * crashfs_win_run.exe starts brodalf-cli.exe suspended, loads this DLL into
 * it (a thread of its own at LoadLibraryW) and only then lets it run. When
 * loaded it rewrites the import tables of every module in the process but
 * the system's own (ntdll, kernel32, kernelbase) and itself, and of every
 * module loaded later, so that each call below, from BRODALF itself, the
 * SQLite and zstd built into it or the C runtime (built in with MSVC,
 * msvcrt.dll with MinGW), comes here first. GetProcAddress for one of
 * them gives the one here too (BRODALF finds NtFlushBuffersFileEx so).
 * Each call is let through, and the calls that change files and folders
 * under the folders named in CRASHFS_WATCH, or flush them, are written to
 * CRASHFS_LOG in the order they took effect: a call on a watched file and
 * its record happen under one lock, so threads still give one order.
 *
 *   CRASHFS_WATCH  label=folder;label=folder...  (each folder made before)
 *   CRASHFS_LOG    the record (made new)
 *   CRASHFS_SPOOF  label=FS;...  only for trying this under wine: the volume
 *                  of that folder says it is FS (NTFS with a change journal,
 *                  FAT32 or exFAT), and NtFlushBuffersFileEx is made up when
 *                  the system has none, so that BRODALF takes the path it
 *                  takes on such a volume. Never set on real Windows.
 *
 * What it follows, on watched paths and the handles opened on them:
 * CreateFileW/A and CreateFile2 (how the file was opened: made, emptied,
 * write-through, no buffering, delete on close, append only), ReOpenFile,
 * OpenFileById, WriteFile and WriteFileEx at the offset they write (the
 * file pointer, an OVERLAPPED's offset, or the end), SetFilePointer(Ex)
 * (under the lock, so the pointer read for a write is the one used),
 * SetEndOfFile, SetFileInformationByHandle (end of file, allocation,
 * times and attributes, rename and rename ex with its flags, delete
 * disposition and its ex flags), MoveFile(Ex, WithProgress)W/A with their
 * flags, ReplaceFileW/A, CopyFile(Ex)W/A and CopyFile2 (the copy written
 * as the bytes it holds afterwards), DeleteFileW/A, CreateDirectory(Ex)W/A,
 * RemoveDirectoryW/A, CreateHardLinkW/A, SetFileTime, SetFileAttributesW/A,
 * GetTempFileNameW/A (which makes a file), FlushFileBuffers on files,
 * folders, a volume's top folder and the volume itself, NtFlushBuffersFile
 * and NtFlushBuffersFileEx with their flags, DeviceIoControl
 * (FSCTL_SET_COMPRESSION, FSCTL_SET_SPARSE; questions that change nothing
 * are let through unrecorded), DuplicateHandle and CloseHandle. A flush
 * through a handle to anything else on a watched volume (a file outside
 * the watched folders) is recorded too: on NTFS it writes out the log.
 *
 * Recorded as UNSUPPORTED, which fails the test: everything else that
 * could change a watched file or that it cannot follow, among them a rename
 * into or out of the watched folders or to another volume, a move put off
 * until the next start, writes through a handle it did not see opened (it
 * asks Windows the path of every disk file written or flushed through a
 * handle it does not know), a writable mapping of a watched file,
 * WriteFileGather, SetFileValidData, other information classes and
 * control codes, symbolic links, short names, EFS, transactions, the Nt
 * calls that write or name files when a module imports them directly,
 * raw writes to a disk or volume, and a handle given to another process.
 * A path in a watched folder that cannot be written as UTF-8 stops it.
 *
 * Names on Windows ignore letter case: paths are matched to the watched
 * folders after GetFullPathNameW, the \\?\ prefix taken off and the case
 * folded (RtlUpcaseUnicodeChar, as NTFS does); a short (8.3) name is made
 * long. The record gives each path as label/rest, the rest in the case the
 * caller wrote it, with '/' between parts; power_cut_win.py folds case.
 *
 * A record is a line of fields separated by tabs (Windows names hold no
 * tabs or newlines); a write's bytes follow its line:
 *   VOLUME idx fsname serial guid mount     each watched volume, first
 *   WATCH label idx folder                  each watched folder, first
 *   OPEN h made emptied isdir flags path    flags: WT NB DOC OVL APP or -
 *   REOPEN h newh flags | DUP h newh | CLOSE h
 *   WRITE h offset n (n bytes follow) | TRUNCATE h size
 *   TIMES h creation lastwrite | ATTR h attrs | ATTRP attrs path (FILETIME
 *   values, 0 for unchanged)
 *   RENAME flags from to (MOVEFILE_* flags) | RENAMEH h flags to (1 replace,
 *   2 POSIX) | REPLACE replaced replacement backup | LINK existing new
 *   UNLINK path | DISPOSE h flags (1 delete, 2 POSIX, 8 on close, 0x100
 *   FileDispositionInfo) | MKDIR path | RMDIR path
 *   FLUSH h | FLUSHEX h flags | VFLUSH idx what (top, volume, other)
 *   COMPRESS h format | SPARSE h | EXIT | UNSUPPORTED text
 * Synthetic handles (a copy, a temp name made) are negative. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef FILE_SUPPORTS_USN_JOURNAL
#define FILE_SUPPORTS_USN_JOURNAL 0x02000000
#endif
#ifndef FILE_FILE_COMPRESSION
#define FILE_FILE_COMPRESSION 0x00000010
#endif

#define MAX_ROOTS 16
#define MAX_VOLS 16
#define MAX_FORMS 4

/* Kinds of handles in the table. */
enum { K_FILE = 1, K_TOP, K_VOLUME, K_DEVICE, K_OTHER, K_NONE, K_UNSEEN };

typedef struct {
    char label[64];
    int vol;
    wchar_t *forms[MAX_FORMS]; /* the folder, upper case, without \\?\: as given, long, final */
    size_t form_len[MAX_FORMS];
    int nforms;
} root_t;

typedef struct {
    wchar_t mount[MAX_PATH];  /* E:\ (upper) */
    wchar_t guid[64];         /* VOLUME{...} (upper, no \\?\, no slash) */
    wchar_t ntdev[128];       /* \DEVICE\HARDDISKVOLUME5 (upper) */
    wchar_t fs[32];
    DWORD serial;
    const char *spoof;        /* NTFS, FAT32, EXFAT or NULL */
} vol_t;

typedef struct hent {
    HANDLE h;
    int kind;
    int vol;
    char *path;      /* K_FILE: label/rest */
    DWORD access, flags;
    int is_dir, emitted;
    struct hent *next;
} hent;

static CRITICAL_SECTION g_lock;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static unsigned long long g_seq;
static DWORD g_tls = TLS_OUT_OF_INDEXES;
static HMODULE g_self;
static root_t g_roots[MAX_ROOTS];
static int g_nroots;
static vol_t g_vols[MAX_VOLS];
static int g_nvols;
static long long g_synth = -1;
static int g_spoofing;
#define HBUCKETS 4096
static hent *g_htab[HBUCKETS];
static HMODULE g_kernel32, g_kernelbase, g_ntdll;
static WCHAR (NTAPI *p_upcase)(WCHAR);

/* ---- The real functions ------------------------------------------------ */

#define REAL(ret, name, args) static ret (WINAPI *real_##name) args
REAL(HANDLE, CreateFileW, (LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE));
REAL(HANDLE, CreateFileA, (LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE));
REAL(HANDLE, CreateFile2, (LPCWSTR, DWORD, DWORD, DWORD, void *));
REAL(HANDLE, CreateFileTransactedW, (LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE, HANDLE, PUSHORT, PVOID));
REAL(HANDLE, CreateFileTransactedA, (LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE, HANDLE, PUSHORT, PVOID));
REAL(HANDLE, ReOpenFile, (HANDLE, DWORD, DWORD, DWORD));
REAL(HANDLE, OpenFileById, (HANDLE, void *, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD));
REAL(BOOL, WriteFile, (HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED));
REAL(BOOL, WriteFileEx, (HANDLE, LPCVOID, DWORD, LPOVERLAPPED, LPOVERLAPPED_COMPLETION_ROUTINE));
REAL(BOOL, WriteFileGather, (HANDLE, FILE_SEGMENT_ELEMENT *, DWORD, LPDWORD, LPOVERLAPPED));
REAL(DWORD, SetFilePointer, (HANDLE, LONG, PLONG, DWORD));
REAL(BOOL, SetFilePointerEx, (HANDLE, LARGE_INTEGER, PLARGE_INTEGER, DWORD));
REAL(BOOL, SetEndOfFile, (HANDLE));
REAL(BOOL, SetFileValidData, (HANDLE, LONGLONG));
REAL(BOOL, SetFileInformationByHandle, (HANDLE, int, LPVOID, DWORD));
REAL(BOOL, MoveFileW, (LPCWSTR, LPCWSTR));
REAL(BOOL, MoveFileA, (LPCSTR, LPCSTR));
REAL(BOOL, MoveFileExW, (LPCWSTR, LPCWSTR, DWORD));
REAL(BOOL, MoveFileExA, (LPCSTR, LPCSTR, DWORD));
REAL(BOOL, MoveFileWithProgressW, (LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, DWORD));
REAL(BOOL, MoveFileWithProgressA, (LPCSTR, LPCSTR, LPPROGRESS_ROUTINE, LPVOID, DWORD));
REAL(BOOL, MoveFileTransactedW, (LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, DWORD, HANDLE));
REAL(BOOL, MoveFileTransactedA, (LPCSTR, LPCSTR, LPPROGRESS_ROUTINE, LPVOID, DWORD, HANDLE));
REAL(BOOL, ReplaceFileW, (LPCWSTR, LPCWSTR, LPCWSTR, DWORD, LPVOID, LPVOID));
REAL(BOOL, ReplaceFileA, (LPCSTR, LPCSTR, LPCSTR, DWORD, LPVOID, LPVOID));
REAL(BOOL, CopyFileW, (LPCWSTR, LPCWSTR, BOOL));
REAL(BOOL, CopyFileA, (LPCSTR, LPCSTR, BOOL));
REAL(BOOL, CopyFileExW, (LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, LPBOOL, DWORD));
REAL(BOOL, CopyFileExA, (LPCSTR, LPCSTR, LPPROGRESS_ROUTINE, LPVOID, LPBOOL, DWORD));
REAL(HRESULT, CopyFile2, (PCWSTR, PCWSTR, void *));
REAL(BOOL, CopyFileTransactedW, (LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, LPBOOL, DWORD, HANDLE));
REAL(BOOL, CopyFileTransactedA, (LPCSTR, LPCSTR, LPPROGRESS_ROUTINE, LPVOID, LPBOOL, DWORD, HANDLE));
REAL(BOOL, DeleteFileW, (LPCWSTR));
REAL(BOOL, DeleteFileA, (LPCSTR));
REAL(BOOL, DeleteFileTransactedW, (LPCWSTR, HANDLE));
REAL(BOOL, DeleteFileTransactedA, (LPCSTR, HANDLE));
REAL(BOOL, CreateDirectoryW, (LPCWSTR, LPSECURITY_ATTRIBUTES));
REAL(BOOL, CreateDirectoryA, (LPCSTR, LPSECURITY_ATTRIBUTES));
REAL(BOOL, CreateDirectoryExW, (LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES));
REAL(BOOL, CreateDirectoryExA, (LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES));
REAL(BOOL, CreateDirectoryTransactedW, (LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES, HANDLE));
REAL(BOOL, CreateDirectoryTransactedA, (LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES, HANDLE));
REAL(BOOL, RemoveDirectoryW, (LPCWSTR));
REAL(BOOL, RemoveDirectoryA, (LPCSTR));
REAL(BOOL, RemoveDirectoryTransactedW, (LPCWSTR, HANDLE));
REAL(BOOL, RemoveDirectoryTransactedA, (LPCSTR, HANDLE));
REAL(BOOL, CreateHardLinkW, (LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES));
REAL(BOOL, CreateHardLinkA, (LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES));
REAL(BOOL, CreateHardLinkTransactedW, (LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES, HANDLE));
REAL(BOOL, CreateHardLinkTransactedA, (LPCSTR, LPCSTR, LPSECURITY_ATTRIBUTES, HANDLE));
REAL(BOOLEAN, CreateSymbolicLinkW, (LPCWSTR, LPCWSTR, DWORD));
REAL(BOOLEAN, CreateSymbolicLinkA, (LPCSTR, LPCSTR, DWORD));
REAL(BOOL, SetFileShortNameW, (HANDLE, LPCWSTR));
REAL(BOOL, SetFileShortNameA, (HANDLE, LPCSTR));
REAL(BOOL, EncryptFileW, (LPCWSTR));
REAL(BOOL, EncryptFileA, (LPCSTR));
REAL(BOOL, DecryptFileW, (LPCWSTR, DWORD));
REAL(BOOL, DecryptFileA, (LPCSTR, DWORD));
REAL(BOOL, SetFileTime, (HANDLE, const FILETIME *, const FILETIME *, const FILETIME *));
REAL(BOOL, SetFileAttributesW, (LPCWSTR, DWORD));
REAL(BOOL, SetFileAttributesA, (LPCSTR, DWORD));
REAL(UINT, GetTempFileNameW, (LPCWSTR, LPCWSTR, UINT, LPWSTR));
REAL(UINT, GetTempFileNameA, (LPCSTR, LPCSTR, UINT, LPSTR));
REAL(BOOL, FlushFileBuffers, (HANDLE));
REAL(BOOL, DeviceIoControl, (HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED));
REAL(BOOL, DuplicateHandle, (HANDLE, HANDLE, HANDLE, LPHANDLE, DWORD, BOOL, DWORD));
REAL(BOOL, CloseHandle, (HANDLE));
REAL(HANDLE, CreateFileMappingW, (HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR));
REAL(HANDLE, CreateFileMappingA, (HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCSTR));
REAL(HANDLE, CreateFileMappingNumaW, (HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR, DWORD));
REAL(HANDLE, CreateFileMapping2, (HANDLE, LPSECURITY_ATTRIBUTES, ULONG, ULONG, ULONG, ULONG64, PCWSTR, void *, ULONG));
REAL(BOOL, CreateProcessW, (LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION));
REAL(BOOL, CreateProcessA, (LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION));
REAL(HMODULE, LoadLibraryW, (LPCWSTR));
REAL(HMODULE, LoadLibraryA, (LPCSTR));
REAL(HMODULE, LoadLibraryExW, (LPCWSTR, HANDLE, DWORD));
REAL(HMODULE, LoadLibraryExA, (LPCSTR, HANDLE, DWORD));
REAL(FARPROC, GetProcAddress, (HMODULE, LPCSTR));
REAL(BOOL, GetVolumeInformationW, (LPCWSTR, LPWSTR, DWORD, LPDWORD, LPDWORD, LPDWORD, LPWSTR, DWORD));
REAL(BOOL, GetVolumeInformationByHandleW, (HANDLE, LPWSTR, DWORD, LPDWORD, LPDWORD, LPDWORD, LPWSTR, DWORD));
/* ntdll */
typedef struct { union { LONG Status; PVOID Pointer; } u; ULONG_PTR Information; } cf_iosb;
REAL(LONG, NtFlushBuffersFileEx, (HANDLE, ULONG, PVOID, ULONG, cf_iosb *));
REAL(LONG, NtFlushBuffersFile, (HANDLE, cf_iosb *));
REAL(LONG, NtClose, (HANDLE));
REAL(LONG, NtWriteFile, (HANDLE, HANDLE, PVOID, PVOID, cf_iosb *, PVOID, ULONG, PLARGE_INTEGER, PULONG));
REAL(LONG, NtSetInformationFile, (HANDLE, cf_iosb *, PVOID, ULONG, ULONG));
REAL(LONG, NtCreateFile, (PHANDLE, ACCESS_MASK, PVOID, cf_iosb *, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG));
REAL(LONG, NtOpenFile, (PHANDLE, ACCESS_MASK, PVOID, cf_iosb *, ULONG, ULONG));
REAL(LONG, NtDeviceIoControlFile, (HANDLE, HANDLE, PVOID, PVOID, cf_iosb *, ULONG, PVOID, ULONG, PVOID, ULONG));
REAL(LONG, NtFsControlFile, (HANDLE, HANDLE, PVOID, PVOID, cf_iosb *, ULONG, PVOID, ULONG, PVOID, ULONG));

/* ---- Dying, the lock, the depth --------------------------------------- */

#ifdef _MSC_VER
#define NORETURN __declspec(noreturn)
#else
#define NORETURN __attribute__((noreturn))
#endif

static NORETURN void die(const char *why)
{
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD put;
    const char *pre = "crashfs_win: ";
    if (err && err != INVALID_HANDLE_VALUE && real_WriteFile) {
        real_WriteFile(err, pre, (DWORD)strlen(pre), &put, NULL);
        real_WriteFile(err, why, (DWORD)strlen(why), &put, NULL);
        real_WriteFile(err, "\n", 1, &put, NULL);
    }
    TerminateProcess(GetCurrentProcess(), 97);
    for (;;) ExitProcess(97);
}

/* Calls made while one of the hooks runs (CopyFile's own opens, say) are
 * let through as they are: the outer call is what is recorded. */
static int busy(void)
{
    DWORD e = GetLastError();
    int b = g_tls != TLS_OUT_OF_INDEXES && TlsGetValue(g_tls) != NULL;
    SetLastError(e);
    return b;
}

static void enter(void)
{
    DWORD e = GetLastError();
    EnterCriticalSection(&g_lock);
    TlsSetValue(g_tls, (LPVOID)1);
    SetLastError(e);
}

static void leave(void)
{
    DWORD e = GetLastError();
    TlsSetValue(g_tls, NULL);
    LeaveCriticalSection(&g_lock);
    SetLastError(e);
}

/* ---- The record --------------------------------------------------------- */

typedef struct { char *p; size_t n, cap; } buf_t;

static void b_put(buf_t *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->n + n + 1) * 2 + 256;
        char *p = realloc(b->p, cap);
        if (!p) die("out of memory");
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = '\0';
}
static void b_str(buf_t *b, const char *s) { b_put(b, s, strlen(s)); }
static void b_i64(buf_t *b, long long v)
{
    char t[32];
    int i = 31, neg = v < 0;
    unsigned long long u = neg ? 0ULL - (unsigned long long)v : (unsigned long long)v;
    t[i] = '\0';
    do { t[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (neg) t[--i] = '-';
    b_str(b, t + i);
}
static void b_u64(buf_t *b, unsigned long long u)
{
    char t[32];
    int i = 31;
    t[i] = '\0';
    do { t[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    b_str(b, t + i);
}
static void b_hex(buf_t *b, unsigned long long u)
{
    char t[32];
    int i = 31;
    t[i] = '\0';
    do { t[--i] = "0123456789abcdef"[u & 15]; u >>= 4; } while (u);
    b_str(b, "0x");
    b_str(b, t + i);
}
static void b_tab(buf_t *b) { b_put(b, "\t", 1); }
static void b_h(buf_t *b, HANDLE h) { b_i64(b, (long long)(intptr_t)h); }

static void out_all(const void *p, size_t n)
{
    const char *c = p;
    while (n) {
        DWORD chunk = n > (1u << 30) ? (1u << 30) : (DWORD)n, put = 0;
        if (!real_WriteFile(g_log, c, chunk, &put, NULL) || put == 0) die("cannot write the record");
        c += put;
        n -= put;
    }
}

/* Starts a record: its number and op. */
static void rec_begin(buf_t *b, const char *op)
{
    b->n = 0;
    b_u64(b, g_seq++);
    b_tab(b);
    b_str(b, op);
}
static void rec_end(buf_t *b)
{
    b_put(b, "\n", 1);
    out_all(b->p, b->n);
    free(b->p);
    b->p = NULL;
    b->n = b->cap = 0;
}

static void wide_utf8(buf_t *b, const wchar_t *w, size_t len)
{
    if (!len) return;
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, (int)len, NULL, 0, NULL, NULL);
    if (n <= 0) die("a name that is not valid UTF-16");
    char *s = malloc((size_t)n);
    if (!s) die("out of memory");
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, (int)len, s, n, NULL, NULL);
    for (int i = 0; i < n; i++) {
        if (s[i] == '\t' || s[i] == '\n' || s[i] == '\r') die("a name with a tab or a newline");
    }
    b_put(b, s, (size_t)n);
    free(s);
}

static void unsupported(const char *what, const char *path)
{
    buf_t b = {0};
    rec_begin(&b, "UNSUPPORTED");
    b_tab(&b);
    b_str(&b, what);
    if (path) {
        b_str(&b, ": ");
        b_str(&b, path);
    }
    rec_end(&b);
}

static void unsupported_w(const char *what, const wchar_t *path)
{
    buf_t b = {0};
    rec_begin(&b, "UNSUPPORTED");
    b_tab(&b);
    b_str(&b, what);
    if (path) {
        b_str(&b, ": ");
        int n = WideCharToMultiByte(CP_UTF8, 0, path, -1, NULL, 0, NULL, NULL);
        char *s = n > 0 ? malloc((size_t)n) : NULL;
        if (s) {
            WideCharToMultiByte(CP_UTF8, 0, path, -1, s, n, NULL, NULL);
            for (char *c = s; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
            b_str(&b, s);
            free(s);
        }
    }
    rec_end(&b);
}

/* ---- Paths -------------------------------------------------------------- */

static wchar_t up(wchar_t c)
{
    if (c < 128) return c >= L'a' && c <= L'z' ? (wchar_t)(c - 32) : c;
    return p_upcase ? p_upcase(c) : c;
}

static int ieq_n(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (up(a[i]) != up(b[i])) return 0;
        if (!a[i]) return 1;
    }
    return 1;
}

static int istarts(const wchar_t *s, const wchar_t *pre)
{
    size_t n = wcslen(pre);
    return wcslen(s) >= n && ieq_n(s, pre, n);
}

static wchar_t *wdup(const wchar_t *s, size_t n)
{
    wchar_t *d = malloc((n + 1) * sizeof(wchar_t));
    if (!d) die("out of memory");
    memcpy(d, s, n * sizeof(wchar_t));
    d[n] = 0;
    return d;
}

static void upcase_in_place(wchar_t *s)
{
    for (; *s; s++) *s = up(*s);
}

static wchar_t *from_ansi(const char *s)
{
    if (!s) return NULL;
    UINT cp = AreFileApisANSI() ? CP_ACP : CP_OEMCP;
    int n = MultiByteToWideChar(cp, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc(sizeof(wchar_t) * (size_t)n);
    if (!w) die("out of memory");
    MultiByteToWideChar(cp, 0, s, -1, w, n);
    return w;
}

/* The full path of p as Windows takes it, without \\?\ (\\?\UNC\x is
 * \\x), its trailing separators dropped. malloc'd; NULL if not told. */
static wchar_t *full_of(const wchar_t *p)
{
    if (!p || !p[0]) return NULL;
    wchar_t *s;
    if ((p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') ||
        (p[0] == L'\\' && p[1] == L'?' && p[2] == L'?' && p[3] == L'\\')) {
        const wchar_t *rest = p + 4;
        if (istarts(rest, L"UNC\\")) {
            size_t n = wcslen(rest + 3);
            s = malloc((n + 2) * sizeof(wchar_t));
            if (!s) die("out of memory");
            s[0] = L'\\';
            memcpy(s + 1, rest + 3, (n + 1) * sizeof(wchar_t));
        } else {
            s = wdup(rest, wcslen(rest));
        }
    } else if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'.' && p[3] == L'\\') {
        s = wdup(p, wcslen(p)); /* a device */
        return s;
    } else {
        DWORD need = GetFullPathNameW(p, 0, NULL, NULL);
        if (!need) return NULL;
        s = malloc((need + 1) * sizeof(wchar_t));
        if (!s) die("out of memory");
        DWORD got = GetFullPathNameW(p, need + 1, s, NULL);
        if (!got || got > need) { free(s); return NULL; }
    }
    size_t n = wcslen(s);
    while (n > 3 && s[n - 1] == L'\\') s[--n] = 0;
    return s;
}

typedef struct {
    int kind;     /* K_FILE (root, rel), K_TOP / K_VOLUME (vol), K_DEVICE, K_NONE */
    int root, vol;
    const wchar_t *rel; /* into full (K_FILE) */
    wchar_t *full;
} where_t;

static int vol_of_mount(const wchar_t *mount_upper)
{
    for (int i = 0; i < g_nvols; i++) if (wcscmp(g_vols[i].mount, mount_upper) == 0) return i;
    return -1;
}

static int vol_of_guid(const wchar_t *g, size_t n)
{
    for (int i = 0; i < g_nvols; i++) {
        size_t gl = wcslen(g_vols[i].guid);
        if (gl && gl == n && ieq_n(g_vols[i].guid, g, n)) return i;
    }
    return -1;
}

static int match_roots(where_t *w, const wchar_t *s)
{
    size_t n = wcslen(s);
    for (int r = 0; r < g_nroots; r++) {
        for (int f = 0; f < g_roots[r].nforms; f++) {
            size_t fl = g_roots[r].form_len[f];
            if (n < fl || !ieq_n(s, g_roots[r].forms[f], fl)) continue;
            if (n == fl) {
                w->kind = K_FILE;
                w->root = r;
                w->vol = g_roots[r].vol;
                w->rel = s + n;
                return 1;
            }
            if (s[fl] == L'\\') {
                w->kind = K_FILE;
                w->root = r;
                w->vol = g_roots[r].vol;
                w->rel = s + fl + 1;
                return 1;
            }
        }
    }
    return 0;
}

static void where_free(where_t *w)
{
    free(w->full);
    w->full = NULL;
}

/* What the path p names: a watched file or folder, the top folder or the
 * device of a watched volume, another device, or nothing watched. */
static void where_is(const wchar_t *p, where_t *w)
{
    memset(w, 0, sizeof(*w));
    w->kind = K_NONE;
    w->root = w->vol = -1;
    if (!p) return;
    wchar_t *s = full_of(p);
    if (!s) return;
    w->full = s;
    if (s[0] == L'\\' && s[1] == L'\\' && s[2] == L'.' && s[3] == L'\\') {
        /* \\.\E: or \\.\Volume{...}: a volume's device; \\.\PhysicalDrive0 */
        const wchar_t *d = s + 4;
        w->kind = K_DEVICE;
        if (d[0] && d[1] == L':' && !d[2]) {
            wchar_t m[4] = {up(d[0]), L':', L'\\', 0};
            int v = vol_of_mount(m);
            if (v >= 0) { w->kind = K_VOLUME; w->vol = v; }
        } else if (istarts(d, L"Volume{")) {
            int v = vol_of_guid(d, wcslen(d));
            if (v >= 0) { w->kind = K_VOLUME; w->vol = v; }
        }
        return;
    }
    if (istarts(s, L"Volume{")) {
        const wchar_t *close = wcschr(s, L'}');
        if (!close) return;
        size_t gl = (size_t)(close + 1 - s);
        int v = vol_of_guid(s, gl);
        if (v < 0) return;
        const wchar_t *rest = close + 1;
        if (!rest[0]) {
            /* \\?\Volume{...} as given (full_of dropped a slash after it, or there was none) */
            size_t plen = wcslen(p);
            if (plen && p[plen - 1] == L'\\') { w->kind = K_TOP; w->vol = v; }
            else { w->kind = K_VOLUME; w->vol = v; }
            return;
        }
        /* A path by the volume's name: as the same path from its mount. */
        size_t ml = wcslen(g_vols[v].mount), rl = wcslen(rest);
        wchar_t *t = malloc((ml + rl + 1) * sizeof(wchar_t));
        if (!t) die("out of memory");
        memcpy(t, g_vols[v].mount, ml * sizeof(wchar_t));
        memcpy(t + ml, rest + 1, rl * sizeof(wchar_t)); /* rest starts with a separator */
        t[ml + rl - 1] = 0;
        free(s);
        w->full = s = t;
        size_t n = wcslen(s);
        while (n > 3 && s[n - 1] == L'\\') s[--n] = 0;
    } else if (istarts(s, L"GLOBALROOT\\")) {
        for (int v = 0; v < g_nvols; v++) {
            size_t dl = wcslen(g_vols[v].ntdev);
            if (dl && ieq_n(s + 10, g_vols[v].ntdev, dl)) {
                const wchar_t *rest = s + 10 + dl;
                if (!rest[0] || (rest[0] == L'\\' && !rest[1])) {
                    size_t plen = wcslen(p);
                    w->kind = plen && p[plen - 1] == L'\\' ? K_TOP : K_VOLUME;
                    w->vol = v;
                } else {
                    w->kind = K_DEVICE; /* a path on it by its device: not followed */
                    w->vol = v;
                }
                return;
            }
        }
        w->kind = K_DEVICE;
        return;
    }
    if (match_roots(w, s)) return;
    /* A volume's top folder by its mount: E:\ */
    {
        size_t n = wcslen(s);
        wchar_t *m = wdup(s, n);
        if (n && m[n - 1] != L'\\') {
            wchar_t *m2 = malloc((n + 2) * sizeof(wchar_t));
            if (!m2) die("out of memory");
            memcpy(m2, m, n * sizeof(wchar_t));
            m2[n] = L'\\';
            m2[n + 1] = 0;
            free(m);
            m = m2;
        }
        upcase_in_place(m);
        int v = vol_of_mount(m);
        free(m);
        if (v >= 0) {
            w->kind = K_TOP;
            w->vol = v;
            return;
        }
    }
    /* A short (8.3) name somewhere in it: try it long. */
    if (wcschr(s, L'~')) {
        wchar_t *sl = wcsrchr(s, L'\\');
        if (sl) {
            wchar_t *parent = wdup(s, (size_t)(sl - s) + 1);
            DWORD need = GetLongPathNameW(parent, NULL, 0);
            if (need) {
                wchar_t *lng = malloc((need + wcslen(sl) + 2) * sizeof(wchar_t));
                if (!lng) die("out of memory");
                DWORD got = GetLongPathNameW(parent, lng, need);
                if (got && got < need) {
                    size_t ll = wcslen(lng);
                    while (ll && lng[ll - 1] == L'\\') lng[--ll] = 0;
                    wcscpy(lng + ll, sl);
                    if (match_roots(w, lng)) {
                        free(w->full);
                        w->full = lng;
                        /* rel points into lng now: recompute */
                        where_t again;
                        memset(&again, 0, sizeof(again));
                        match_roots(&again, lng);
                        w->rel = again.rel;
                        free(parent);
                        return;
                    }
                }
                free(lng);
            }
            free(parent);
        }
    }
}

/* label/rest for a watched path. malloc'd. */
static char *rec_path(const where_t *w)
{
    buf_t b = {0};
    b_str(&b, g_roots[w->root].label);
    if (w->rel && w->rel[0]) {
        b_put(&b, "/", 1);
        size_t start = b.n;
        wide_utf8(&b, w->rel, wcslen(w->rel));
        for (size_t i = start; i < b.n; i++) if (b.p[i] == '\\') b.p[i] = '/';
    }
    return b.p;
}

/* What the file of handle h is, asked of Windows (a handle not seen
 * opened). */
static void where_handle(HANDLE h, where_t *w)
{
    memset(w, 0, sizeof(*w));
    w->kind = K_NONE;
    w->root = w->vol = -1;
    wchar_t small[MAX_PATH + 8];
    DWORD n = GetFinalPathNameByHandleW(h, small, MAX_PATH + 8, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    wchar_t *p = NULL;
    if (n && n < MAX_PATH + 8) {
        p = wdup(small, n);
    } else if (n) {
        p = malloc((n + 1) * sizeof(wchar_t));
        if (!p) die("out of memory");
        DWORD m = GetFinalPathNameByHandleW(h, p, n + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!m || m > n) { free(p); p = NULL; }
    }
    if (!p) return;
    where_is(p, w);
    if (w->kind == K_NONE) {
        /* On a watched volume? */
        wchar_t vp[MAX_PATH + 8];
        if (w->full && GetVolumePathNameW(w->full, vp, MAX_PATH + 8)) {
            upcase_in_place(vp);
            int v = vol_of_mount(vp);
            if (v >= 0) {
                w->kind = K_OTHER;
                w->vol = v;
            }
        }
    }
    free(p);
}

/* ---- Handles ------------------------------------------------------------ */

static size_t hslot(HANDLE h) { return ((uintptr_t)h >> 2) % HBUCKETS; }

static hent *hfind(HANDLE h)
{
    for (hent *e = g_htab[hslot(h)]; e; e = e->next) if (e->h == h) return e;
    return NULL;
}

static hent *hadd(HANDLE h, int kind)
{
    hent *e = hfind(h);
    if (e) {
        free(e->path);
        e->path = NULL;
    } else {
        e = calloc(1, sizeof(*e));
        if (!e) die("out of memory");
        e->h = h;
        e->next = g_htab[hslot(h)];
        g_htab[hslot(h)] = e;
    }
    e->kind = kind;
    e->vol = -1;
    e->access = e->flags = 0;
    e->is_dir = e->emitted = 0;
    return e;
}

static void hdel(HANDLE h)
{
    for (hent **pp = &g_htab[hslot(h)]; *pp; pp = &(*pp)->next) {
        if ((*pp)->h == h) {
            hent *e = *pp;
            *pp = e->next;
            free(e->path);
            free(e);
            return;
        }
    }
}

#define CF_WT 1
#define CF_NB 2
#define CF_DOC 4
#define CF_OVL 8
#define CF_APP 16

static DWORD cf_flags(DWORD flags, DWORD access)
{
    DWORD f = 0;
    if (flags & FILE_FLAG_WRITE_THROUGH) f |= CF_WT;
    if (flags & FILE_FLAG_NO_BUFFERING) f |= CF_NB;
    if (flags & FILE_FLAG_DELETE_ON_CLOSE) f |= CF_DOC;
    if (flags & FILE_FLAG_OVERLAPPED) f |= CF_OVL;
    if ((access & FILE_APPEND_DATA) && !(access & (FILE_WRITE_DATA | GENERIC_WRITE | GENERIC_ALL))) f |= CF_APP;
    return f;
}

static void b_flags(buf_t *b, DWORD f)
{
    int any = 0;
    if (f & CF_WT) { b_str(b, "WT"); any = 1; }
    if (f & CF_NB) { if (any) b_put(b, ",", 1); b_str(b, "NB"); any = 1; }
    if (f & CF_DOC) { if (any) b_put(b, ",", 1); b_str(b, "DOC"); any = 1; }
    if (f & CF_OVL) { if (any) b_put(b, ",", 1); b_str(b, "OVL"); any = 1; }
    if (f & CF_APP) { if (any) b_put(b, ",", 1); b_str(b, "APP"); any = 1; }
    if (!any) b_put(b, "-", 1);
}

static void emit_open(hent *e, int made, int emptied)
{
    buf_t b = {0};
    rec_begin(&b, "OPEN");
    b_tab(&b); b_h(&b, e->h);
    b_tab(&b); b_i64(&b, made);
    b_tab(&b); b_i64(&b, emptied);
    b_tab(&b); b_i64(&b, e->is_dir);
    b_tab(&b); b_flags(&b, e->flags);
    b_tab(&b); b_str(&b, e->path);
    rec_end(&b);
    e->emitted = 1;
}

/* A watched handle about to be used for something recorded: its OPEN
 * written first if it was not (opened only to read). */
static void need_open(hent *e)
{
    if (e->kind == K_FILE && !e->emitted) emit_open(e, 0, 0);
}

static int writeish(DWORD access)
{
    return (access & (GENERIC_WRITE | GENERIC_ALL | MAXIMUM_ALLOWED | FILE_WRITE_DATA | FILE_APPEND_DATA |
                      FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA | DELETE | WRITE_DAC | WRITE_OWNER)) != 0;
}

/* A handle written or flushed that the table does not hold: what is it?
 * Disk files are asked for their path once; consoles and pipes are not
 * kept. NULL when it is nothing watched. Under the lock. */
static hent *look(HANDLE h, int ask)
{
    hent *e = hfind(h);
    if (e) return e;
    if (!ask || h == NULL || h == INVALID_HANDLE_VALUE) return NULL;
    DWORD e0 = GetLastError();
    if (GetFileType(h) != FILE_TYPE_DISK) {
        SetLastError(e0);
        return NULL;
    }
    where_t w;
    where_handle(h, &w);
    if (w.kind == K_FILE) {
        char *p = rec_path(&w);
        unsupported("a handle the recorder did not see opened", p);
        free(p);
        e = hadd(h, K_UNSEEN);
    } else if (w.kind == K_OTHER) {
        e = hadd(h, K_OTHER);
        e->vol = w.vol;
    } else if (w.kind == K_TOP || w.kind == K_VOLUME) {
        e = hadd(h, w.kind);
        e->vol = w.vol;
    } else {
        e = hadd(h, K_NONE);
    }
    where_free(&w);
    SetLastError(e0);
    return e;
}

/* ---- Opening ------------------------------------------------------------ */

static HANDLE open_common(const wchar_t *name, DWORD access, DWORD disp, DWORD flags,
                          HANDLE (*call)(void *), void *ctx)
{
    where_t w;
    DWORD e0 = GetLastError();
    where_is(name, &w);
    /* Spoofed volumes (wine only): their made-up top folder opens as the mount. */
    if (w.kind == K_NONE || w.kind == K_DEVICE) {
        where_free(&w);
        SetLastError(e0);
        return call(ctx);
    }
    enter();
    SetLastError(e0);
    HANDLE h = call(ctx);
    DWORD err = GetLastError();
    if (h != INVALID_HANDLE_VALUE && h != NULL) {
        if (w.kind == K_FILE) {
            int made = disp == CREATE_NEW ||
                       ((disp == CREATE_ALWAYS || disp == OPEN_ALWAYS) && err != ERROR_ALREADY_EXISTS);
            int emptied = !made && (disp == CREATE_ALWAYS || disp == TRUNCATE_EXISTING);
            BY_HANDLE_FILE_INFORMATION fi;
            hent *e = hadd(h, K_FILE);
            e->path = rec_path(&w);
            e->vol = w.vol;
            e->access = access;
            e->flags = cf_flags(flags, access);
            e->is_dir = GetFileInformationByHandle(h, &fi) && (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
            if (made || emptied || (e->flags & CF_DOC) || writeish(access)) emit_open(e, made, emptied);
        } else {
            hent *e = hadd(h, w.kind);
            e->vol = w.vol;
            e->access = access;
        }
    }
    leave();
    where_free(&w);
    SetLastError(err);
    return h;
}

struct cfw { LPCWSTR n; DWORD a, s; LPSECURITY_ATTRIBUTES sa; DWORD d, f; HANDLE t; };
static HANDLE call_cfw(void *p)
{
    struct cfw *c = p;
    return real_CreateFileW(c->n, c->a, c->s, c->sa, c->d, c->f, c->t);
}

/* Spoofing (wine only): a made-up \\?\Volume{...}\ opens the mount. */
static const wchar_t *spoof_redirect(const wchar_t *name, wchar_t *tmp)
{
    if (!g_spoofing || !name) return name;
    for (int v = 0; v < g_nvols; v++) {
        if (!g_vols[v].spoof) continue;
        wchar_t g[80] = L"\\\\?\\";
        wcscat(g, g_vols[v].guid);
        size_t gl = wcslen(g);
        if (ieq_n(name, g, gl) && (name[gl] == 0 || (name[gl] == L'\\' && !name[gl + 1]))) {
            wcscpy(tmp, g_vols[v].mount);
            return tmp;
        }
    }
    return name;
}

static HANDLE WINAPI h_CreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                   DWORD flags, HANDLE tmpl)
{
    if (busy()) return real_CreateFileW(name, access, share, sa, disp, flags, tmpl);
    wchar_t tmp[MAX_PATH];
    const wchar_t *opened = spoof_redirect(name, tmp);
    struct cfw c = {opened, access, share, sa, disp, flags, tmpl};
    if (opened != name) {
        /* the top folder of a spoofed volume */
        HANDLE h = call_cfw(&c);
        DWORD err = GetLastError();
        if (h != INVALID_HANDLE_VALUE) {
            enter();
            where_t w;
            where_is(name, &w);
            hent *e = hadd(h, K_TOP);
            e->vol = w.vol;
            where_free(&w);
            leave();
        }
        SetLastError(err);
        return h;
    }
    return open_common(name, access, disp, flags, call_cfw, &c);
}

static HANDLE WINAPI h_CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                   DWORD flags, HANDLE tmpl)
{
    if (busy()) return real_CreateFileA(name, access, share, sa, disp, flags, tmpl);
    DWORD e0 = GetLastError();
    wchar_t *w = from_ansi(name);
    if (!w) {
        SetLastError(e0);
        return real_CreateFileA(name, access, share, sa, disp, flags, tmpl);
    }
    SetLastError(e0);
    HANDLE h = h_CreateFileW(w, access, share, sa, disp, flags, tmpl);
    DWORD err = GetLastError();
    free(w);
    SetLastError(err);
    return h;
}

typedef struct {
    DWORD dwSize, dwFileAttributes, dwFileFlags, dwSecurityQosFlags;
    LPSECURITY_ATTRIBUTES lpSecurityAttributes;
    HANDLE hTemplateFile;
} cf_create2;
struct cf2 { LPCWSTR n; DWORD a, s, d; void *p; };
static HANDLE call_cf2(void *p)
{
    struct cf2 *c = p;
    return real_CreateFile2(c->n, c->a, c->s, c->d, c->p);
}
static HANDLE WINAPI h_CreateFile2(LPCWSTR name, DWORD access, DWORD share, DWORD disp, void *params)
{
    if (busy()) return real_CreateFile2(name, access, share, disp, params);
    struct cf2 c = {name, access, share, disp, params};
    cf_create2 *cp = params;
    DWORD flags = cp ? (cp->dwFileFlags | cp->dwFileAttributes) : 0;
    return open_common(name, access, disp, flags, call_cf2, &c);
}

static HANDLE WINAPI h_CreateFileTransactedW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                             DWORD flags, HANDLE tmpl, HANDLE tx, PUSHORT mv, PVOID ext)
{
    if (!busy()) {
        DWORD e0 = GetLastError();
        where_t w;
        where_is(name, &w);
        if (w.kind == K_FILE) {
            enter();
            unsupported_w("CreateFileTransacted", name);
            leave();
        }
        where_free(&w);
        SetLastError(e0);
    }
    return real_CreateFileTransactedW(name, access, share, sa, disp, flags, tmpl, tx, mv, ext);
}
static HANDLE WINAPI h_CreateFileTransactedA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                             DWORD flags, HANDLE tmpl, HANDLE tx, PUSHORT mv, PVOID ext)
{
    if (!busy()) {
        DWORD e0 = GetLastError();
        wchar_t *wn = from_ansi(name);
        where_t w;
        where_is(wn, &w);
        if (w.kind == K_FILE) {
            enter();
            unsupported_w("CreateFileTransacted", wn);
            leave();
        }
        where_free(&w);
        free(wn);
        SetLastError(e0);
    }
    return real_CreateFileTransactedA(name, access, share, sa, disp, flags, tmpl, tx, mv, ext);
}

static HANDLE WINAPI h_ReOpenFile(HANDLE old, DWORD access, DWORD share, DWORD flags)
{
    if (busy()) return real_ReOpenFile(old, access, share, flags);
    enter();
    HANDLE h = real_ReOpenFile(old, access, share, flags);
    DWORD err = GetLastError();
    hent *o = look(old, 1);
    if (h != INVALID_HANDLE_VALUE && o && o->kind != K_NONE) {
        if (o->kind == K_FILE) {
            need_open(o);
            hent *e = hadd(h, K_FILE);
            o = hfind(old);
            e->path = _strdup(o->path);
            e->vol = o->vol;
            e->is_dir = o->is_dir;
            e->access = access;
            e->flags = cf_flags(flags, access);
            e->emitted = 1;
            buf_t b = {0};
            rec_begin(&b, "REOPEN");
            b_tab(&b); b_h(&b, old);
            b_tab(&b); b_h(&b, h);
            b_tab(&b); b_flags(&b, e->flags);
            rec_end(&b);
        } else {
            hent *e = hadd(h, o->kind);
            o = hfind(old);
            e->vol = o->vol;
        }
    }
    leave();
    SetLastError(err);
    return h;
}

static HANDLE WINAPI h_OpenFileById(HANDLE vol, void *id, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD flags)
{
    if (busy()) return real_OpenFileById(vol, id, access, share, sa, flags);
    enter();
    HANDLE h = real_OpenFileById(vol, id, access, share, sa, flags);
    DWORD err = GetLastError();
    if (h != INVALID_HANDLE_VALUE) {
        where_t w;
        where_handle(h, &w);
        if (w.kind == K_FILE) {
            BY_HANDLE_FILE_INFORMATION fi;
            hent *e = hadd(h, K_FILE);
            e->path = rec_path(&w);
            e->vol = w.vol;
            e->access = access;
            e->flags = cf_flags(flags, access);
            e->is_dir = GetFileInformationByHandle(h, &fi) && (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
            if ((e->flags & CF_DOC) || writeish(access)) emit_open(e, 0, 0);
        }
        where_free(&w);
    }
    leave();
    SetLastError(err);
    return h;
}

/* ---- Writing ------------------------------------------------------------ */

static void rec_write(HANDLE h, long long off, const void *buf, DWORD n)
{
    buf_t b = {0};
    rec_begin(&b, "WRITE");
    b_tab(&b); b_h(&b, h);
    b_tab(&b); b_i64(&b, off);
    b_tab(&b); b_u64(&b, n);
    b_put(&b, "\n", 1);
    out_all(b.p, b.n);
    free(b.p);
    if (n) out_all(buf, n);
}

/* Where a write through e will go. -1 when it cannot be told. */
static long long write_offset(hent *e, LPOVERLAPPED ov)
{
    LARGE_INTEGER z, cur;
    if (ov) {
        if (ov->Offset == 0xFFFFFFFFu && ov->OffsetHigh == 0xFFFFFFFFu) goto end;
        return (long long)(((unsigned long long)ov->OffsetHigh << 32) | ov->Offset);
    }
    if (e->flags & CF_APP) goto end;
    z.QuadPart = 0;
    if (!real_SetFilePointerEx(e->h, z, &cur, FILE_CURRENT)) return -1;
    return cur.QuadPart;
end:
    if (!GetFileSizeEx(e->h, &cur)) return -1;
    return cur.QuadPart;
}

/* The watched entry for h, its open written, or NULL. Under the lock. */
static hent *watched_write(HANDLE h, const char *what)
{
    hent *e = look(h, 1);
    if (!e) return NULL;
    if (e->kind == K_FILE) {
        need_open(e);
        return e;
    }
    if (e->kind == K_VOLUME || (e->kind == K_DEVICE)) {
        unsupported(what, "a raw write to a disk or volume");
        return NULL;
    }
    return NULL;
}

static BOOL WINAPI h_WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov)
{
    if (busy()) return real_WriteFile(h, buf, n, put, ov);
    DWORD e0 = GetLastError();
    enter();
    hent *e = watched_write(h, "WriteFile");
    if (!e) {
        leave();
        SetLastError(e0);
        return real_WriteFile(h, buf, n, put, ov);
    }
    long long off = write_offset(e, ov);
    DWORD local = 0;
    SetLastError(e0);
    BOOL ok = real_WriteFile(h, buf, n, put ? put : (ov ? NULL : &local), ov);
    DWORD err = GetLastError();
    if (ok || (ov && err == ERROR_IO_PENDING)) {
        /* An overlapped write still running is taken as done as asked. */
        DWORD k = (ok && !ov) ? (put ? *put : local) : n;
        if (off < 0) unsupported("a write whose offset cannot be told", e->path);
        else if (k) rec_write(h, off, buf, k);
    }
    leave();
    SetLastError(err);
    return ok;
}

static BOOL WINAPI h_WriteFileEx(HANDLE h, LPCVOID buf, DWORD n, LPOVERLAPPED ov, LPOVERLAPPED_COMPLETION_ROUTINE cb)
{
    if (busy()) return real_WriteFileEx(h, buf, n, ov, cb);
    DWORD e0 = GetLastError();
    enter();
    hent *e = watched_write(h, "WriteFileEx");
    if (!e) {
        leave();
        SetLastError(e0);
        return real_WriteFileEx(h, buf, n, ov, cb);
    }
    long long off = write_offset(e, ov);
    SetLastError(e0);
    BOOL ok = real_WriteFileEx(h, buf, n, ov, cb);
    DWORD err = GetLastError();
    if (ok) {
        if (off < 0) unsupported("a write whose offset cannot be told", e->path);
        else if (n) rec_write(h, off, buf, n);
    }
    leave();
    SetLastError(err);
    return ok;
}

static BOOL WINAPI h_WriteFileGather(HANDLE h, FILE_SEGMENT_ELEMENT *seg, DWORD n, LPDWORD r, LPOVERLAPPED ov)
{
    if (!busy()) {
        DWORD e0 = GetLastError();
        enter();
        hent *e = watched_write(h, "WriteFileGather");
        if (e) unsupported("WriteFileGather", e->path);
        leave();
        SetLastError(e0);
    }
    return real_WriteFileGather(h, seg, n, r, ov);
}

static DWORD WINAPI h_SetFilePointer(HANDLE h, LONG lo, PLONG hi, DWORD how)
{
    if (busy()) return real_SetFilePointer(h, lo, hi, how);
    DWORD e0 = GetLastError();
    enter();
    SetLastError(e0);
    DWORD r = real_SetFilePointer(h, lo, hi, how);
    leave();
    return r;
}

static BOOL WINAPI h_SetFilePointerEx(HANDLE h, LARGE_INTEGER d, PLARGE_INTEGER to, DWORD how)
{
    if (busy()) return real_SetFilePointerEx(h, d, to, how);
    DWORD e0 = GetLastError();
    enter();
    SetLastError(e0);
    BOOL r = real_SetFilePointerEx(h, d, to, how);
    leave();
    return r;
}

static void rec_trunc(HANDLE h, long long size)
{
    buf_t b = {0};
    rec_begin(&b, "TRUNCATE");
    b_tab(&b); b_h(&b, h);
    b_tab(&b); b_i64(&b, size);
    rec_end(&b);
}

static BOOL WINAPI h_SetEndOfFile(HANDLE h)
{
    if (busy()) return real_SetEndOfFile(h);
    DWORD e0 = GetLastError();
    enter();
    hent *e = watched_write(h, "SetEndOfFile");
    LARGE_INTEGER z, cur;
    z.QuadPart = 0;
    int known = e && real_SetFilePointerEx(h, z, &cur, FILE_CURRENT);
    SetLastError(e0);
    BOOL ok = real_SetEndOfFile(h);
    DWORD err = GetLastError();
    if (ok && e) {
        if (known) rec_trunc(h, cur.QuadPart);
        else unsupported("SetEndOfFile where the pointer cannot be told", e->path);
    }
    leave();
    SetLastError(err);
    return ok;
}

static BOOL WINAPI h_SetFileValidData(HANDLE h, LONGLONG n)
{
    if (!busy()) {
        DWORD e0 = GetLastError();
        enter();
        hent *e = watched_write(h, "SetFileValidData");
        if (e) unsupported("SetFileValidData", e->path);
        leave();
        SetLastError(e0);
    }
    return real_SetFileValidData(h, n);
}

/* ---- Information by handle --------------------------------------------- */

#define CF_FileBasicInfo 0
#define CF_FileRenameInfo 3
#define CF_FileDispositionInfo 4
#define CF_FileAllocationInfo 5
#define CF_FileEndOfFileInfo 6
#define CF_FileIoPriorityHintInfo 12
#define CF_FileDispositionInfoEx 21
#define CF_FileRenameInfoEx 22

typedef struct {
    union { BOOLEAN replace; DWORD flags; } u;
    HANDLE root;
    DWORD len;
    WCHAR name[1];
} cf_rename;

static void rec_times(HANDLE h, long long ctime, long long mtime)
{
    buf_t b = {0};
    rec_begin(&b, "TIMES");
    b_tab(&b); b_h(&b, h);
    b_tab(&b); b_i64(&b, ctime);
    b_tab(&b); b_i64(&b, mtime);
    rec_end(&b);
}

/* The new name of a rename by handle, as a full path. malloc'd. */
static wchar_t *rename_target(hent *e, HANDLE h, const cf_rename *ri)
{
    size_t n = ri->len / sizeof(WCHAR);
    wchar_t *name = wdup(ri->name, n);
    if (ri->root) {
        wchar_t dir[MAX_PATH * 4];
        DWORD k = GetFinalPathNameByHandleW(ri->root, dir, MAX_PATH * 4, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!k || k >= MAX_PATH * 4) { free(name); return NULL; }
        wchar_t *t = malloc((k + n + 2) * sizeof(wchar_t));
        if (!t) die("out of memory");
        wcscpy(t, dir);
        wcscat(t, L"\\");
        wcscat(t, name);
        free(name);
        return t;
    }
    if (!wcschr(name, L'\\')) {
        /* a name alone: in the folder the file is in */
        wchar_t cur[MAX_PATH * 4];
        DWORD k = GetFinalPathNameByHandleW(h, cur, MAX_PATH * 4, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!k || k >= MAX_PATH * 4) { free(name); return NULL; }
        wchar_t *sl = wcsrchr(cur, L'\\');
        if (!sl) { free(name); return NULL; }
        sl[1] = 0;
        wchar_t *t = malloc((wcslen(cur) + n + 1) * sizeof(wchar_t));
        if (!t) die("out of memory");
        wcscpy(t, cur);
        wcscat(t, name);
        free(name);
        return t;
    }
    (void)e;
    return name;
}

static BOOL WINAPI h_SetFileInformationByHandle(HANDLE h, int cls, LPVOID info, DWORD size)
{
    if (busy()) return real_SetFileInformationByHandle(h, cls, info, size);
    DWORD e0 = GetLastError();
    enter();
    hent *e = look(h, 1);
    if (!e || e->kind != K_FILE) {
        int unseen = e && e->kind == K_UNSEEN;
        leave();
        SetLastError(e0);
        BOOL ok = real_SetFileInformationByHandle(h, cls, info, size);
        if (unseen) { DWORD er = GetLastError(); enter(); unsupported("SetFileInformationByHandle on an unseen handle", NULL); leave(); SetLastError(er); }
        return ok;
    }
    need_open(e);
    BOOL ok = FALSE;
    DWORD err = 0;
    LARGE_INTEGER before;
    switch (cls) {
    case CF_FileBasicInfo: {
        FILE_BASIC_INFO *bi = info;
        SetLastError(e0);
        ok = real_SetFileInformationByHandle(h, cls, info, size);
        err = GetLastError();
        if (ok) {
            long long c = bi->CreationTime.QuadPart > 0 ? bi->CreationTime.QuadPart : 0;
            long long m = bi->LastWriteTime.QuadPart > 0 ? bi->LastWriteTime.QuadPart : 0;
            if (c || m) rec_times(h, c, m);
            if (bi->FileAttributes) {
                buf_t b = {0};
                rec_begin(&b, "ATTR");
                b_tab(&b); b_h(&b, h);
                b_tab(&b); b_hex(&b, bi->FileAttributes);
                rec_end(&b);
            }
        }
        break;
    }
    case CF_FileRenameInfo:
    case CF_FileRenameInfoEx: {
        cf_rename *ri = info;
        DWORD fl = cls == CF_FileRenameInfo ? (ri->u.replace ? 1u : 0u) : ri->u.flags;
        wchar_t *to = rename_target(e, h, ri);
        where_t w;
        where_is(to, &w);
        SetLastError(e0);
        ok = real_SetFileInformationByHandle(h, cls, info, size);
        err = GetLastError();
        if (ok) {
            if (w.kind != K_FILE) {
                unsupported("a rename by handle out of the watched folders", e->path);
                hdel(h);
                e = NULL;
            } else if (w.vol != e->vol) {
                unsupported("a rename by handle to another volume", e->path);
            } else {
                char *np = rec_path(&w);
                buf_t b = {0};
                rec_begin(&b, "RENAMEH");
                b_tab(&b); b_h(&b, h);
                b_tab(&b); b_hex(&b, fl);
                b_tab(&b); b_str(&b, np);
                rec_end(&b);
                free(e->path);
                e->path = np;
            }
        }
        where_free(&w);
        free(to);
        break;
    }
    case CF_FileDispositionInfo:
    case CF_FileDispositionInfoEx: {
        DWORD fl = cls == CF_FileDispositionInfo ? ((*(BOOLEAN *)info) ? 0x101u : 0x100u) : *(DWORD *)info;
        SetLastError(e0);
        ok = real_SetFileInformationByHandle(h, cls, info, size);
        err = GetLastError();
        if (ok) {
            buf_t b = {0};
            rec_begin(&b, "DISPOSE");
            b_tab(&b); b_h(&b, h);
            b_tab(&b); b_hex(&b, fl);
            rec_end(&b);
        }
        break;
    }
    case CF_FileAllocationInfo:
    case CF_FileEndOfFileInfo: {
        int had = GetFileSizeEx(h, &before);
        SetLastError(e0);
        ok = real_SetFileInformationByHandle(h, cls, info, size);
        err = GetLastError();
        if (ok) {
            LARGE_INTEGER after;
            if (cls == CF_FileEndOfFileInfo) rec_trunc(h, ((FILE_END_OF_FILE_INFO *)info)->EndOfFile.QuadPart);
            else if (!had || !GetFileSizeEx(h, &after)) unsupported("an allocation change whose size cannot be told", e->path);
            else if (after.QuadPart != before.QuadPart) rec_trunc(h, after.QuadPart);
        }
        break;
    }
    case CF_FileIoPriorityHintInfo:
        SetLastError(e0);
        ok = real_SetFileInformationByHandle(h, cls, info, size);
        err = GetLastError();
        break;
    default:
        SetLastError(e0);
        ok = real_SetFileInformationByHandle(h, cls, info, size);
        err = GetLastError();
        if (ok) unsupported("SetFileInformationByHandle of another class", e->path);
        break;
    }
    leave();
    SetLastError(err);
    return ok;
}

/* ---- Names -------------------------------------------------------------- */

/* Two paths: neither watched (0, call it alone), both watched on one
 * volume (1, *pa and *pb set), or anything else (-1: UNSUPPORTED). */
static int two_paths(const wchar_t *a, const wchar_t *b, char **pa, char **pb)
{
    where_t wa, wb;
    where_is(a, &wa);
    where_is(b, &wb);
    int ra = wa.kind == K_FILE, rb = wb.kind == K_FILE;
    int rc = 0;
    *pa = *pb = NULL;
    if (ra && rb && wa.vol == wb.vol) {
        *pa = rec_path(&wa);
        *pb = rec_path(&wb);
        rc = 1;
    } else if (ra || rb) {
        rc = -1;
    }
    where_free(&wa);
    where_free(&wb);
    return rc;
}

static void rec_two(const char *op, const char *flags, const char *a, const char *b)
{
    buf_t r = {0};
    rec_begin(&r, op);
    if (flags) { b_tab(&r); b_str(&r, flags); }
    b_tab(&r); b_str(&r, a);
    b_tab(&r); b_str(&r, b);
    rec_end(&r);
}

static BOOL move_common(LPCWSTR a, LPCWSTR b, DWORD flags, BOOL (*call)(void *), void *ctx)
{
    if (busy()) return call(ctx);
    DWORD e0 = GetLastError();
    char *pa, *pb;
    int k;
    if (!b) {
        where_t w;
        where_is(a, &w);
        k = w.kind == K_FILE ? -1 : 0;
        where_free(&w);
        pa = pb = NULL;
    } else {
        k = two_paths(a, b, &pa, &pb);
    }
    if (k == 0) {
        SetLastError(e0);
        return call(ctx);
    }
    enter();
    SetLastError(e0);
    BOOL ok = call(ctx);
    DWORD err = GetLastError();
    if (ok) {
        if (k < 0) unsupported_w("a move into, out of or between the watched volumes, or a delete by moving", a);
        else if (flags & MOVEFILE_DELAY_UNTIL_REBOOT) unsupported("a move put off until the next start", pa);
        else {
            buf_t f = {0};
            b_hex(&f, flags);
            rec_two("RENAME", f.p, pa, pb);
            free(f.p);
        }
    }
    leave();
    free(pa);
    free(pb);
    SetLastError(err);
    return ok;
}

struct mv { LPCWSTR a, b; DWORD f; LPPROGRESS_ROUTINE cb; LPVOID d; int kind; };
static BOOL call_mv(void *p)
{
    struct mv *m = p;
    switch (m->kind) {
    case 0: return real_MoveFileW(m->a, m->b);
    case 1: return real_MoveFileExW(m->a, m->b, m->f);
    default: return real_MoveFileWithProgressW(m->a, m->b, m->cb, m->d, m->f);
    }
}
static BOOL WINAPI h_MoveFileW(LPCWSTR a, LPCWSTR b)
{
    struct mv m = {a, b, MOVEFILE_COPY_ALLOWED, NULL, NULL, 0};
    return move_common(a, b, m.f, call_mv, &m);
}
static BOOL WINAPI h_MoveFileExW(LPCWSTR a, LPCWSTR b, DWORD f)
{
    struct mv m = {a, b, f, NULL, NULL, 1};
    return move_common(a, b, f, call_mv, &m);
}
static BOOL WINAPI h_MoveFileWithProgressW(LPCWSTR a, LPCWSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, DWORD f)
{
    struct mv m = {a, b, f, cb, d, 2};
    return move_common(a, b, f, call_mv, &m);
}
struct mva { LPCSTR a, b; DWORD f; LPPROGRESS_ROUTINE cb; LPVOID d; int kind; };
static BOOL call_mva(void *p)
{
    struct mva *m = p;
    switch (m->kind) {
    case 0: return real_MoveFileA(m->a, m->b);
    case 1: return real_MoveFileExA(m->a, m->b, m->f);
    default: return real_MoveFileWithProgressA(m->a, m->b, m->cb, m->d, m->f);
    }
}
static BOOL move_a(struct mva *m)
{
    DWORD e0 = GetLastError();
    wchar_t *a = from_ansi(m->a), *b = from_ansi(m->b);
    SetLastError(e0);
    BOOL ok = move_common(a, b, m->f, call_mva, m);
    DWORD err = GetLastError();
    free(a);
    free(b);
    SetLastError(err);
    return ok;
}
static BOOL WINAPI h_MoveFileA(LPCSTR a, LPCSTR b) { struct mva m = {a, b, MOVEFILE_COPY_ALLOWED, NULL, NULL, 0}; return move_a(&m); }
static BOOL WINAPI h_MoveFileExA(LPCSTR a, LPCSTR b, DWORD f) { struct mva m = {a, b, f, NULL, NULL, 1}; return move_a(&m); }
static BOOL WINAPI h_MoveFileWithProgressA(LPCSTR a, LPCSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, DWORD f)
{
    struct mva m = {a, b, f, cb, d, 2};
    return move_a(&m);
}

/* A call on one path that is UNSUPPORTED when the path is watched. */
static void refuse_w(const char *what, const wchar_t *p)
{
    if (busy()) return;
    DWORD e0 = GetLastError();
    where_t w;
    where_is(p, &w);
    if (w.kind == K_FILE) {
        enter();
        unsupported_w(what, p);
        leave();
    }
    where_free(&w);
    SetLastError(e0);
}
static void refuse_a(const char *what, const char *p)
{
    if (busy()) return;
    DWORD e0 = GetLastError();
    wchar_t *w = from_ansi(p);
    refuse_w(what, w);
    free(w);
    SetLastError(e0);
}

static BOOL WINAPI h_MoveFileTransactedW(LPCWSTR a, LPCWSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, DWORD f, HANDLE tx)
{
    refuse_w("MoveFileTransacted", a);
    if (b) refuse_w("MoveFileTransacted", b);
    return real_MoveFileTransactedW(a, b, cb, d, f, tx);
}
static BOOL WINAPI h_MoveFileTransactedA(LPCSTR a, LPCSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, DWORD f, HANDLE tx)
{
    refuse_a("MoveFileTransacted", a);
    if (b) refuse_a("MoveFileTransacted", b);
    return real_MoveFileTransactedA(a, b, cb, d, f, tx);
}

static BOOL replace_common(LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, BOOL (*call)(void *), void *ctx)
{
    if (busy()) return call(ctx);
    DWORD e0 = GetLastError();
    char *pa = NULL, *pb = NULL, *pc = NULL;
    int k = two_paths(replaced, replacement, &pa, &pb);
    if (backup) {
        where_t w;
        where_is(backup, &w);
        if (w.kind == K_FILE) {
            if (k == 1) pc = rec_path(&w);
            else k = -1;
        } else if (k == 1) {
            k = -1;
        }
        where_free(&w);
    }
    if (k == 0) {
        SetLastError(e0);
        return call(ctx);
    }
    enter();
    SetLastError(e0);
    BOOL ok = call(ctx);
    DWORD err = GetLastError();
    if (ok || err == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2) {
        if (k < 0 || !ok) unsupported_w("ReplaceFile across the watched folders, or half done", replaced);
        else {
            buf_t r = {0};
            rec_begin(&r, "REPLACE");
            b_tab(&r); b_str(&r, pa);
            b_tab(&r); b_str(&r, pb);
            b_tab(&r); b_str(&r, pc ? pc : "-");
            rec_end(&r);
        }
    }
    leave();
    free(pa);
    free(pb);
    free(pc);
    SetLastError(err);
    return ok;
}
struct rp { LPCWSTR a, b, c; DWORD f; LPVOID x, y; };
static BOOL call_rp(void *p) { struct rp *r = p; return real_ReplaceFileW(r->a, r->b, r->c, r->f, r->x, r->y); }
static BOOL WINAPI h_ReplaceFileW(LPCWSTR a, LPCWSTR b, LPCWSTR c, DWORD f, LPVOID x, LPVOID y)
{
    struct rp r = {a, b, c, f, x, y};
    return replace_common(a, b, c, call_rp, &r);
}
struct rpa { LPCSTR a, b, c; DWORD f; LPVOID x, y; };
static BOOL call_rpa(void *p) { struct rpa *r = p; return real_ReplaceFileA(r->a, r->b, r->c, r->f, r->x, r->y); }
static BOOL WINAPI h_ReplaceFileA(LPCSTR a, LPCSTR b, LPCSTR c, DWORD f, LPVOID x, LPVOID y)
{
    DWORD e0 = GetLastError();
    struct rpa r = {a, b, c, f, x, y};
    wchar_t *wa = from_ansi(a), *wb = from_ansi(b), *wc = from_ansi(c);
    SetLastError(e0);
    BOOL ok = replace_common(wa, wb, wc, call_rpa, &r);
    DWORD err = GetLastError();
    free(wa);
    free(wb);
    free(wc);
    SetLastError(err);
    return ok;
}

/* A file made or filled by Windows itself (a copy, a temp name): recorded
 * as made, written whole with what it holds now, and given its time. */
static void rec_whole_file(const char *path, const wchar_t *full)
{
    HANDLE f = real_CreateFileW(full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        unsupported("a copy that cannot be read back", path);
        return;
    }
    HANDLE syn = (HANDLE)(intptr_t)g_synth--;
    buf_t b = {0};
    rec_begin(&b, "OPEN");
    b_tab(&b); b_h(&b, syn);
    b_tab(&b); b_str(&b, "1\t1\t0\t-\t");
    b_str(&b, path);
    rec_end(&b);
    static char chunk[1 << 16];
    long long off = 0;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(f, chunk, sizeof(chunk), &got, NULL)) {
            unsupported("a copy that cannot be read back", path);
            break;
        }
        if (!got) break;
        rec_write(syn, off, chunk, got);
        off += got;
    }
    FILETIME ct, mt;
    if (GetFileTime(f, &ct, NULL, &mt)) {
        long long c = (long long)(((unsigned long long)ct.dwHighDateTime << 32) | ct.dwLowDateTime);
        long long m = (long long)(((unsigned long long)mt.dwHighDateTime << 32) | mt.dwLowDateTime);
        rec_times(syn, c, m);
    }
    real_CloseHandle(f);
    rec_begin(&b, "CLOSE");
    b_tab(&b); b_h(&b, syn);
    rec_end(&b);
}

static BOOL copy_common(LPCWSTR from, LPCWSTR to, BOOL (*call)(void *), void *ctx)
{
    if (busy()) return call(ctx);
    DWORD e0 = GetLastError();
    where_t w;
    where_is(to, &w);
    if (w.kind != K_FILE) {
        where_free(&w);
        SetLastError(e0);
        return call(ctx);
    }
    enter();
    DWORD had = GetFileAttributesW(to);
    SetLastError(e0);
    BOOL ok = call(ctx);
    DWORD err = GetLastError();
    char *p = rec_path(&w);
    if (ok) rec_whole_file(p, w.full);
    else if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES && had == INVALID_FILE_ATTRIBUTES)
        unsupported("a copy that failed and left a file", p);
    free(p);
    leave();
    where_free(&w);
    (void)from;
    SetLastError(err);
    return ok;
}
struct cp { LPCWSTR a, b; BOOL fail; LPPROGRESS_ROUTINE cb; LPVOID d; LPBOOL cancel; DWORD f; void *params; int kind; HRESULT hr; };
static BOOL call_cp(void *p)
{
    struct cp *c = p;
    switch (c->kind) {
    case 0: return real_CopyFileW(c->a, c->b, c->fail);
    case 1: return real_CopyFileExW(c->a, c->b, c->cb, c->d, c->cancel, c->f);
    default: c->hr = real_CopyFile2(c->a, c->b, c->params); return SUCCEEDED(c->hr);
    }
}
static BOOL WINAPI h_CopyFileW(LPCWSTR a, LPCWSTR b, BOOL fail)
{
    struct cp c = {a, b, fail, NULL, NULL, NULL, 0, NULL, 0, 0};
    return copy_common(a, b, call_cp, &c);
}
static BOOL WINAPI h_CopyFileExW(LPCWSTR a, LPCWSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, LPBOOL cancel, DWORD f)
{
    struct cp c = {a, b, FALSE, cb, d, cancel, f, NULL, 1, 0};
    return copy_common(a, b, call_cp, &c);
}
static HRESULT WINAPI h_CopyFile2(PCWSTR a, PCWSTR b, void *params)
{
    struct cp c = {a, b, FALSE, NULL, NULL, NULL, 0, params, 2, 0};
    copy_common(a, b, call_cp, &c);
    return c.hr;
}
struct cpa { LPCSTR a, b; BOOL fail; LPPROGRESS_ROUTINE cb; LPVOID d; LPBOOL cancel; DWORD f; int kind; };
static BOOL call_cpa(void *p)
{
    struct cpa *c = p;
    return c->kind == 0 ? real_CopyFileA(c->a, c->b, c->fail) : real_CopyFileExA(c->a, c->b, c->cb, c->d, c->cancel, c->f);
}
static BOOL copy_a(struct cpa *c)
{
    DWORD e0 = GetLastError();
    wchar_t *a = from_ansi(c->a), *b = from_ansi(c->b);
    SetLastError(e0);
    BOOL ok = copy_common(a, b, call_cpa, c);
    DWORD err = GetLastError();
    free(a);
    free(b);
    SetLastError(err);
    return ok;
}
static BOOL WINAPI h_CopyFileA(LPCSTR a, LPCSTR b, BOOL fail) { struct cpa c = {a, b, fail, NULL, NULL, NULL, 0, 0}; return copy_a(&c); }
static BOOL WINAPI h_CopyFileExA(LPCSTR a, LPCSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, LPBOOL cancel, DWORD f)
{
    struct cpa c = {a, b, FALSE, cb, d, cancel, f, 1};
    return copy_a(&c);
}
static BOOL WINAPI h_CopyFileTransactedW(LPCWSTR a, LPCWSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, LPBOOL c, DWORD f, HANDLE tx)
{
    refuse_w("CopyFileTransacted", b);
    return real_CopyFileTransactedW(a, b, cb, d, c, f, tx);
}
static BOOL WINAPI h_CopyFileTransactedA(LPCSTR a, LPCSTR b, LPPROGRESS_ROUTINE cb, LPVOID d, LPBOOL c, DWORD f, HANDLE tx)
{
    refuse_a("CopyFileTransacted", b);
    return real_CopyFileTransactedA(a, b, cb, d, c, f, tx);
}

/* One path that changes: op recorded with it when the call works. */
static BOOL one_path(const char *op, LPCWSTR p, BOOL (*call)(void *), void *ctx)
{
    if (busy()) return call(ctx);
    DWORD e0 = GetLastError();
    where_t w;
    where_is(p, &w);
    if (w.kind != K_FILE) {
        int top = w.kind == K_TOP;
        where_free(&w);
        SetLastError(e0);
        BOOL ok = call(ctx);
        if (ok && top) { DWORD er = GetLastError(); enter(); unsupported_w(op, p); leave(); SetLastError(er); }
        return ok;
    }
    enter();
    SetLastError(e0);
    BOOL ok = call(ctx);
    DWORD err = GetLastError();
    if (ok) {
        char *rp = rec_path(&w);
        buf_t b = {0};
        rec_begin(&b, op);
        b_tab(&b); b_str(&b, rp);
        rec_end(&b);
        free(rp);
    }
    leave();
    where_free(&w);
    SetLastError(err);
    return ok;
}
static BOOL one_path_a(const char *op, LPCSTR p, BOOL (*call)(void *), void *ctx)
{
    DWORD e0 = GetLastError();
    wchar_t *w = from_ansi(p);
    SetLastError(e0);
    BOOL ok = one_path(op, w, call, ctx);
    DWORD err = GetLastError();
    free(w);
    SetLastError(err);
    return ok;
}

struct op1 { LPCWSTR w; LPCSTR a; LPCWSTR tw; LPCSTR ta; LPSECURITY_ATTRIBUTES sa; int kind; };
static BOOL call_op1(void *p)
{
    struct op1 *o = p;
    switch (o->kind) {
    case 0: return real_DeleteFileW(o->w);
    case 1: return real_DeleteFileA(o->a);
    case 2: return real_CreateDirectoryW(o->w, o->sa);
    case 3: return real_CreateDirectoryA(o->a, o->sa);
    case 4: return real_CreateDirectoryExW(o->tw, o->w, o->sa);
    case 5: return real_CreateDirectoryExA(o->ta, o->a, o->sa);
    case 6: return real_RemoveDirectoryW(o->w);
    default: return real_RemoveDirectoryA(o->a);
    }
}
static BOOL WINAPI h_DeleteFileW(LPCWSTR p) { struct op1 o = {p, NULL, NULL, NULL, NULL, 0}; return one_path("UNLINK", p, call_op1, &o); }
static BOOL WINAPI h_DeleteFileA(LPCSTR p) { struct op1 o = {NULL, p, NULL, NULL, NULL, 1}; return one_path_a("UNLINK", p, call_op1, &o); }
static BOOL WINAPI h_CreateDirectoryW(LPCWSTR p, LPSECURITY_ATTRIBUTES sa) { struct op1 o = {p, NULL, NULL, NULL, sa, 2}; return one_path("MKDIR", p, call_op1, &o); }
static BOOL WINAPI h_CreateDirectoryA(LPCSTR p, LPSECURITY_ATTRIBUTES sa) { struct op1 o = {NULL, p, NULL, NULL, sa, 3}; return one_path_a("MKDIR", p, call_op1, &o); }
static BOOL WINAPI h_CreateDirectoryExW(LPCWSTR t, LPCWSTR p, LPSECURITY_ATTRIBUTES sa) { struct op1 o = {p, NULL, t, NULL, sa, 4}; return one_path("MKDIR", p, call_op1, &o); }
static BOOL WINAPI h_CreateDirectoryExA(LPCSTR t, LPCSTR p, LPSECURITY_ATTRIBUTES sa) { struct op1 o = {NULL, p, NULL, t, sa, 5}; return one_path_a("MKDIR", p, call_op1, &o); }
static BOOL WINAPI h_RemoveDirectoryW(LPCWSTR p) { struct op1 o = {p, NULL, NULL, NULL, NULL, 6}; return one_path("RMDIR", p, call_op1, &o); }
static BOOL WINAPI h_RemoveDirectoryA(LPCSTR p) { struct op1 o = {NULL, p, NULL, NULL, NULL, 7}; return one_path_a("RMDIR", p, call_op1, &o); }

static BOOL WINAPI h_DeleteFileTransactedW(LPCWSTR p, HANDLE tx) { refuse_w("DeleteFileTransacted", p); return real_DeleteFileTransactedW(p, tx); }
static BOOL WINAPI h_DeleteFileTransactedA(LPCSTR p, HANDLE tx) { refuse_a("DeleteFileTransacted", p); return real_DeleteFileTransactedA(p, tx); }
static BOOL WINAPI h_CreateDirectoryTransactedW(LPCWSTR t, LPCWSTR p, LPSECURITY_ATTRIBUTES sa, HANDLE tx) { refuse_w("CreateDirectoryTransacted", p); return real_CreateDirectoryTransactedW(t, p, sa, tx); }
static BOOL WINAPI h_CreateDirectoryTransactedA(LPCSTR t, LPCSTR p, LPSECURITY_ATTRIBUTES sa, HANDLE tx) { refuse_a("CreateDirectoryTransacted", p); return real_CreateDirectoryTransactedA(t, p, sa, tx); }
static BOOL WINAPI h_RemoveDirectoryTransactedW(LPCWSTR p, HANDLE tx) { refuse_w("RemoveDirectoryTransacted", p); return real_RemoveDirectoryTransactedW(p, tx); }
static BOOL WINAPI h_RemoveDirectoryTransactedA(LPCSTR p, HANDLE tx) { refuse_a("RemoveDirectoryTransacted", p); return real_RemoveDirectoryTransactedA(p, tx); }
static BOOL WINAPI h_CreateHardLinkTransactedW(LPCWSTR a, LPCWSTR b, LPSECURITY_ATTRIBUTES sa, HANDLE tx) { refuse_w("CreateHardLinkTransacted", a); return real_CreateHardLinkTransactedW(a, b, sa, tx); }
static BOOL WINAPI h_CreateHardLinkTransactedA(LPCSTR a, LPCSTR b, LPSECURITY_ATTRIBUTES sa, HANDLE tx) { refuse_a("CreateHardLinkTransacted", a); return real_CreateHardLinkTransactedA(a, b, sa, tx); }
static BOOLEAN WINAPI h_CreateSymbolicLinkW(LPCWSTR a, LPCWSTR b, DWORD f) { refuse_w("CreateSymbolicLink", a); return real_CreateSymbolicLinkW(a, b, f); }
static BOOLEAN WINAPI h_CreateSymbolicLinkA(LPCSTR a, LPCSTR b, DWORD f) { refuse_a("CreateSymbolicLink", a); return real_CreateSymbolicLinkA(a, b, f); }
static BOOL WINAPI h_EncryptFileW(LPCWSTR p) { refuse_w("EncryptFile", p); return real_EncryptFileW(p); }
static BOOL WINAPI h_EncryptFileA(LPCSTR p) { refuse_a("EncryptFile", p); return real_EncryptFileA(p); }
static BOOL WINAPI h_DecryptFileW(LPCWSTR p, DWORD r) { refuse_w("DecryptFile", p); return real_DecryptFileW(p, r); }
static BOOL WINAPI h_DecryptFileA(LPCSTR p, DWORD r) { refuse_a("DecryptFile", p); return real_DecryptFileA(p, r); }

static BOOL link_common(LPCWSTR made, LPCWSTR existing, BOOL (*call)(void *), void *ctx)
{
    if (busy()) return call(ctx);
    DWORD e0 = GetLastError();
    char *pa, *pb;
    int k = two_paths(existing, made, &pa, &pb);
    if (k == 0) {
        SetLastError(e0);
        return call(ctx);
    }
    enter();
    SetLastError(e0);
    BOOL ok = call(ctx);
    DWORD err = GetLastError();
    if (ok) {
        if (k < 0) unsupported_w("a hard link across the watched folders", made);
        else rec_two("LINK", NULL, pa, pb);
    }
    leave();
    free(pa);
    free(pb);
    SetLastError(err);
    return ok;
}
struct hl { LPCWSTR a, b; LPCSTR aa, ba; LPSECURITY_ATTRIBUTES sa; };
static BOOL call_hl(void *p) { struct hl *h = p; return h->a ? real_CreateHardLinkW(h->a, h->b, h->sa) : real_CreateHardLinkA(h->aa, h->ba, h->sa); }
static BOOL WINAPI h_CreateHardLinkW(LPCWSTR made, LPCWSTR existing, LPSECURITY_ATTRIBUTES sa)
{
    struct hl h = {made, existing, NULL, NULL, sa};
    return link_common(made, existing, call_hl, &h);
}
static BOOL WINAPI h_CreateHardLinkA(LPCSTR made, LPCSTR existing, LPSECURITY_ATTRIBUTES sa)
{
    DWORD e0 = GetLastError();
    struct hl h = {NULL, NULL, made, existing, sa};
    wchar_t *a = from_ansi(made), *b = from_ansi(existing);
    SetLastError(e0);
    BOOL ok = link_common(a, b, call_hl, &h);
    DWORD err = GetLastError();
    free(a);
    free(b);
    SetLastError(err);
    return ok;
}

static BOOL WINAPI h_SetFileShortNameW(HANDLE h, LPCWSTR n)
{
    if (!busy()) {
        DWORD e0 = GetLastError();
        enter();
        hent *e = look(h, 1);
        if (e && e->kind == K_FILE) unsupported("SetFileShortName", e->path);
        leave();
        SetLastError(e0);
    }
    return real_SetFileShortNameW(h, n);
}
static BOOL WINAPI h_SetFileShortNameA(HANDLE h, LPCSTR n)
{
    if (!busy()) {
        DWORD e0 = GetLastError();
        enter();
        hent *e = look(h, 1);
        if (e && e->kind == K_FILE) unsupported("SetFileShortName", e->path);
        leave();
        SetLastError(e0);
    }
    return real_SetFileShortNameA(h, n);
}

static long long ft_value(const FILETIME *t)
{
    if (!t) return 0;
    if (t->dwLowDateTime == 0xFFFFFFFFu && t->dwHighDateTime == 0xFFFFFFFFu) return 0; /* stop updating */
    return (long long)(((unsigned long long)t->dwHighDateTime << 32) | t->dwLowDateTime);
}

static BOOL WINAPI h_SetFileTime(HANDLE h, const FILETIME *c, const FILETIME *a, const FILETIME *m)
{
    if (busy()) return real_SetFileTime(h, c, a, m);
    DWORD e0 = GetLastError();
    enter();
    hent *e = look(h, 1);
    SetLastError(e0);
    BOOL ok = real_SetFileTime(h, c, a, m);
    DWORD err = GetLastError();
    if (ok && e && e->kind == K_FILE) {
        long long cv = ft_value(c), mv = ft_value(m);
        if (cv || mv) {
            need_open(e);
            rec_times(h, cv, mv);
        }
    } else if (ok && e && e->kind == K_UNSEEN) {
        unsupported("SetFileTime on an unseen handle", NULL);
    }
    leave();
    SetLastError(err);
    return ok;
}

struct sa { LPCWSTR w; LPCSTR a; DWORD attrs; };
static BOOL attrs_common(LPCWSTR p, struct sa *s)
{
    if (busy()) return s->w ? real_SetFileAttributesW(s->w, s->attrs) : real_SetFileAttributesA(s->a, s->attrs);
    DWORD e0 = GetLastError();
    where_t w;
    where_is(p, &w);
    if (w.kind != K_FILE) {
        where_free(&w);
        SetLastError(e0);
        return s->w ? real_SetFileAttributesW(s->w, s->attrs) : real_SetFileAttributesA(s->a, s->attrs);
    }
    enter();
    SetLastError(e0);
    BOOL ok = s->w ? real_SetFileAttributesW(s->w, s->attrs) : real_SetFileAttributesA(s->a, s->attrs);
    DWORD err = GetLastError();
    if (ok) {
        char *rp = rec_path(&w);
        buf_t b = {0};
        rec_begin(&b, "ATTRP");
        b_tab(&b); b_hex(&b, s->attrs);
        b_tab(&b); b_str(&b, rp);
        rec_end(&b);
        free(rp);
    }
    leave();
    where_free(&w);
    SetLastError(err);
    return ok;
}
static BOOL WINAPI h_SetFileAttributesW(LPCWSTR p, DWORD attrs) { struct sa s = {p, NULL, attrs}; return attrs_common(p, &s); }
static BOOL WINAPI h_SetFileAttributesA(LPCSTR p, DWORD attrs)
{
    DWORD e0 = GetLastError();
    struct sa s = {NULL, p, attrs};
    wchar_t *w = from_ansi(p);
    SetLastError(e0);
    BOOL ok = attrs_common(w, &s);
    DWORD err = GetLastError();
    free(w);
    SetLastError(err);
    return ok;
}

static UINT WINAPI h_GetTempFileNameW(LPCWSTR dir, LPCWSTR pre, UINT unique, LPWSTR out)
{
    if (busy() || unique) return real_GetTempFileNameW(dir, pre, unique, out);
    DWORD e0 = GetLastError();
    where_t w;
    where_is(dir, &w);
    int watched = w.kind == K_FILE;
    where_free(&w);
    if (!watched) {
        SetLastError(e0);
        return real_GetTempFileNameW(dir, pre, unique, out);
    }
    enter();
    SetLastError(e0);
    UINT r = real_GetTempFileNameW(dir, pre, unique, out);
    DWORD err = GetLastError();
    if (r) {
        where_is(out, &w);
        if (w.kind == K_FILE) {
            char *p = rec_path(&w);
            rec_whole_file(p, w.full);
            free(p);
        }
        where_free(&w);
    }
    leave();
    SetLastError(err);
    return r;
}
static UINT WINAPI h_GetTempFileNameA(LPCSTR dir, LPCSTR pre, UINT unique, LPSTR out)
{
    if (busy() || unique) return real_GetTempFileNameA(dir, pre, unique, out);
    DWORD e0 = GetLastError();
    wchar_t *wd = from_ansi(dir);
    where_t w;
    where_is(wd, &w);
    int watched = w.kind == K_FILE;
    where_free(&w);
    free(wd);
    if (!watched) {
        SetLastError(e0);
        return real_GetTempFileNameA(dir, pre, unique, out);
    }
    enter();
    SetLastError(e0);
    UINT r = real_GetTempFileNameA(dir, pre, unique, out);
    DWORD err = GetLastError();
    if (r) {
        wchar_t *wo = from_ansi(out);
        where_is(wo, &w);
        if (w.kind == K_FILE) {
            char *p = rec_path(&w);
            rec_whole_file(p, w.full);
            free(p);
        }
        where_free(&w);
        free(wo);
    }
    leave();
    SetLastError(err);
    return r;
}

/* ---- Flushing ----------------------------------------------------------- */

static void rec_vflush(int vol, const char *what)
{
    buf_t b = {0};
    rec_begin(&b, "VFLUSH");
    b_tab(&b); b_i64(&b, vol);
    b_tab(&b); b_str(&b, what);
    rec_end(&b);
}

/* After a flush of h that worked, with NtFlushBuffersFileEx's flags
 * (-1: FlushFileBuffers or NtFlushBuffersFile). Under the lock. */
static void rec_flush(HANDLE h, hent *e, long flags)
{
    if (!e) return;
    switch (e->kind) {
    case K_FILE: {
        need_open(e);
        buf_t b = {0};
        rec_begin(&b, flags < 0 ? "FLUSH" : "FLUSHEX");
        b_tab(&b); b_h(&b, h);
        if (flags >= 0) { b_tab(&b); b_hex(&b, (unsigned long)flags); }
        rec_end(&b);
        break;
    }
    case K_TOP: rec_vflush(e->vol, flags < 0 ? "top" : "top-ex"); break;
    case K_VOLUME: rec_vflush(e->vol, flags < 0 ? "volume" : "volume-ex"); break;
    case K_OTHER: rec_vflush(e->vol, flags < 0 ? "other" : "other-ex"); break;
    case K_UNSEEN: unsupported("a flush through a handle the recorder did not see opened", NULL); break;
    default: break;
    }
    if (flags >= 0 && e->kind != K_FILE && e->kind != K_NONE && e->kind != K_UNSEEN && e->kind != K_DEVICE) {
        buf_t b = {0};
        rec_begin(&b, "VFLUSHFLAGS");
        b_tab(&b); b_hex(&b, (unsigned long)flags);
        rec_end(&b);
    }
}

static BOOL WINAPI h_FlushFileBuffers(HANDLE h)
{
    if (busy()) return real_FlushFileBuffers(h);
    DWORD e0 = GetLastError();
    enter();
    hent *e = look(h, 1);
    SetLastError(e0);
    BOOL ok = real_FlushFileBuffers(h);
    DWORD err = GetLastError();
    if (ok) rec_flush(h, hfind(h), -1);
    leave();
    SetLastError(err);
    (void)e;
    return ok;
}

static LONG NTAPI h_NtFlushBuffersFileEx(HANDLE h, ULONG flags, PVOID params, ULONG psize, cf_iosb *io)
{
    if (busy()) {
        if (real_NtFlushBuffersFileEx) return real_NtFlushBuffersFileEx(h, flags, params, psize, io);
        return real_FlushFileBuffers(h) ? 0 : (LONG)0xC0000185L;
    }
    DWORD e0 = GetLastError();
    enter();
    look(h, 1);
    SetLastError(e0);
    LONG st;
    if (real_NtFlushBuffersFileEx) {
        st = real_NtFlushBuffersFileEx(h, flags, params, psize, io);
    } else {
        /* Spoofing under wine, which has none: a full flush, which does
         * more than asked. */
        st = real_FlushFileBuffers(h) ? 0 : (LONG)0xC0000185L; /* STATUS_IO_DEVICE_ERROR */
        if (io) { io->u.Status = st; io->Information = 0; }
    }
    DWORD err = GetLastError();
    if (st >= 0) rec_flush(h, hfind(h), (long)flags);
    leave();
    SetLastError(err);
    return st;
}

static LONG NTAPI h_NtFlushBuffersFile(HANDLE h, cf_iosb *io)
{
    if (busy()) return real_NtFlushBuffersFile(h, io);
    DWORD e0 = GetLastError();
    enter();
    look(h, 1);
    SetLastError(e0);
    LONG st = real_NtFlushBuffersFile(h, io);
    DWORD err = GetLastError();
    if (st >= 0) rec_flush(h, hfind(h), -1);
    leave();
    SetLastError(err);
    return st;
}

/* ---- Control codes ------------------------------------------------------ */

#ifndef FSCTL_SET_COMPRESSION
#define FSCTL_SET_COMPRESSION 0x9C040
#endif
#ifndef FSCTL_SET_SPARSE
#define FSCTL_SET_SPARSE 0x900C4
#endif

/* Codes that only ask: let through on watched files and their disks. */
static int asks_only(DWORD code)
{
    switch (code) {
    case 0x9003C:  /* FSCTL_GET_COMPRESSION */
    case 0x940CF:  /* FSCTL_QUERY_ALLOCATED_RANGES */
    case 0x900A8:  /* FSCTL_GET_REPARSE_POINT */
    case 0x90073:  /* FSCTL_GET_RETRIEVAL_POINTERS */
    case 0x9009C:  /* FSCTL_GET_OBJECT_ID */
    case 0x90064:  /* FSCTL_GET_NTFS_VOLUME_DATA */
    case 0x90068:  /* FSCTL_GET_NTFS_FILE_RECORD */
    case 0x90060:  /* FSCTL_FILESYSTEM_GET_STATISTICS */
    case 0x9006F:  /* FSCTL_GET_VOLUME_BITMAP */
    case 0x90028:  /* FSCTL_IS_VOLUME_MOUNTED */
    case 0x90078:  /* FSCTL_IS_VOLUME_DIRTY */
    case 0x9024F:  /* FSCTL_QUERY_FILE_SYSTEM_RECOGNITION */
    case 0x9027C:  /* FSCTL_GET_INTEGRITY_INFORMATION */
    case 0x900EB:  /* FSCTL_READ_FILE_USN_DATA */
    case 0x900F4:  /* FSCTL_QUERY_USN_JOURNAL */
    case 0x90230:  /* FSCTL_GET_BOOT_AREA_INFO */
    case 0x90234:  /* FSCTL_GET_RETRIEVAL_POINTER_BASE */
    case 0x9013C:  /* FSCTL_QUERY_ON_DISK_VOLUME_INFO */
    case 0x902D8:  /* FSCTL_GET_REFS_VOLUME_DATA */
    case 0x2D1400: /* IOCTL_STORAGE_QUERY_PROPERTY */
    case 0x2D1080: /* IOCTL_STORAGE_GET_DEVICE_NUMBER */
    case 0x560000: /* IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS */
    case 0x70000:  /* IOCTL_DISK_GET_DRIVE_GEOMETRY */
    case 0x700A0:  /* IOCTL_DISK_GET_DRIVE_GEOMETRY_EX */
    case 0x7405C:  /* IOCTL_DISK_GET_LENGTH_INFO */
    case 0x74004:  /* IOCTL_DISK_GET_PARTITION_INFO */
    case 0x70048:  /* IOCTL_DISK_GET_PARTITION_INFO_EX */
    case 0x70050:  /* IOCTL_DISK_GET_DRIVE_LAYOUT_EX */
    case 0x2D1100: /* IOCTL_STORAGE_PREDICT_FAILURE */
    case 0x74080:  /* SMART_GET_VERSION */
    case 0x7C088:  /* SMART_RCV_DRIVE_DATA */
    case 0x2D0C14: /* IOCTL_STORAGE_GET_HOTPLUG_INFO */
    case 0x2D4800: /* IOCTL_STORAGE_CHECK_VERIFY */
    case 0x2D0800: /* IOCTL_STORAGE_CHECK_VERIFY2 */
    case 0x2D0C10: /* IOCTL_STORAGE_GET_MEDIA_SERIAL_NUMBER */
    case 0x4D0010: /* IOCTL_SCSI_GET_ADDRESS */
        return 1;
    }
    return 0;
}

static BOOL WINAPI h_DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD inn, LPVOID out, DWORD outn, LPDWORD got,
                                     LPOVERLAPPED ov)
{
    if (busy() || asks_only(code)) return real_DeviceIoControl(h, code, in, inn, out, outn, got, ov);
    DWORD e0 = GetLastError();
    enter();
    hent *e = look(h, 1);
    if (!e || e->kind == K_NONE || e->kind == K_OTHER) {
        leave();
        SetLastError(e0);
        return real_DeviceIoControl(h, code, in, inn, out, outn, got, ov);
    }
    SetLastError(e0);
    BOOL ok = real_DeviceIoControl(h, code, in, inn, out, outn, got, ov);
    DWORD err = GetLastError();
    e = hfind(h);
    if ((ok || (ov && err == ERROR_IO_PENDING)) && e) {
        if (e->kind == K_FILE && code == FSCTL_SET_COMPRESSION && in && inn >= sizeof(USHORT)) {
            need_open(e);
            buf_t b = {0};
            rec_begin(&b, "COMPRESS");
            b_tab(&b); b_h(&b, h);
            b_tab(&b); b_u64(&b, *(USHORT *)in);
            rec_end(&b);
        } else if (e->kind == K_FILE && code == FSCTL_SET_SPARSE) {
            need_open(e);
            buf_t b = {0};
            rec_begin(&b, "SPARSE");
            b_tab(&b); b_h(&b, h);
            rec_end(&b);
        } else {
            buf_t c = {0};
            b_str(&c, "DeviceIoControl ");
            b_hex(&c, code);
            if (e->kind == K_FILE) b_str(&c, " on a watched file");
            else if (e->kind == K_DEVICE) b_str(&c, " on a disk");
            else b_str(&c, " on a watched volume");
            unsupported(c.p, e->kind == K_FILE ? e->path : NULL);
            free(c.p);
        }
    }
    leave();
    SetLastError(err);
    return ok;
}

/* ---- Handles given, closed, mapped ------------------------------------- */

static BOOL WINAPI h_DuplicateHandle(HANDLE sp, HANDLE s, HANDLE tp, LPHANDLE t, DWORD access, BOOL inherit, DWORD opt)
{
    if (busy()) return real_DuplicateHandle(sp, s, tp, t, access, inherit, opt);
    DWORD e0 = GetLastError();
    DWORD me = GetCurrentProcessId();
    int from_me = sp == GetCurrentProcess() || GetProcessId(sp) == me;
    int to_me = tp == GetCurrentProcess() || (tp && GetProcessId(tp) == me);
    enter();
    hent *e = from_me ? hfind(s) : NULL;
    SetLastError(e0);
    BOOL ok = real_DuplicateHandle(sp, s, tp, t, access, inherit, opt);
    DWORD err = GetLastError();
    e = from_me ? hfind(s) : NULL;
    if (ok && e && e->kind != K_NONE) {
        if (!to_me && e->kind == K_FILE) {
            unsupported("a watched handle given to another process", e->path);
        } else if (to_me && t) {
            hent *d = hadd(*t, e->kind);
            e = hfind(s);
            d->vol = e->vol;
            d->access = (opt & DUPLICATE_SAME_ACCESS) ? e->access : access;
            d->flags = e->flags;
            d->is_dir = e->is_dir;
            if (e->kind == K_FILE) {
                d->path = _strdup(e->path);
                need_open(e);
                d->emitted = 1;
                buf_t b = {0};
                rec_begin(&b, "DUP");
                b_tab(&b); b_h(&b, s);
                b_tab(&b); b_h(&b, *t);
                rec_end(&b);
            }
        }
        if (opt & DUPLICATE_CLOSE_SOURCE) {
            e = hfind(s);
            if (e && e->kind == K_FILE && e->emitted) {
                buf_t b = {0};
                rec_begin(&b, "CLOSE");
                b_tab(&b); b_h(&b, s);
                rec_end(&b);
            }
            hdel(s);
        }
    }
    leave();
    SetLastError(err);
    return ok;
}

static void closing(HANDLE h)
{
    hent *e = hfind(h);
    if (!e) return;
    if (e->kind == K_FILE && e->emitted) {
        buf_t b = {0};
        rec_begin(&b, "CLOSE");
        b_tab(&b); b_h(&b, h);
        rec_end(&b);
    }
    hdel(h);
}

static BOOL WINAPI h_CloseHandle(HANDLE h)
{
    if (busy()) return real_CloseHandle(h);
    DWORD e0 = GetLastError();
    enter();
    SetLastError(e0);
    BOOL ok = real_CloseHandle(h);
    DWORD err = GetLastError();
    if (ok) closing(h);
    leave();
    SetLastError(err);
    return ok;
}

static LONG NTAPI h_NtClose(HANDLE h)
{
    if (busy()) return real_NtClose(h);
    DWORD e0 = GetLastError();
    enter();
    SetLastError(e0);
    LONG st = real_NtClose(h);
    DWORD err = GetLastError();
    if (st >= 0) closing(h);
    leave();
    SetLastError(err);
    return st;
}

static int writable_map(DWORD protect)
{
    protect &= 0xFF;
    return protect == PAGE_READWRITE || protect == PAGE_EXECUTE_READWRITE;
}

static void map_check(HANDLE f, DWORD protect)
{
    if (busy() || !writable_map(protect) || f == INVALID_HANDLE_VALUE) return;
    DWORD e0 = GetLastError();
    enter();
    hent *e = look(f, 1);
    if (e && e->kind == K_FILE) unsupported("a writable mapping of a watched file", e->path);
    leave();
    SetLastError(e0);
}
static HANDLE WINAPI h_CreateFileMappingW(HANDLE f, LPSECURITY_ATTRIBUTES sa, DWORD p, DWORD hi, DWORD lo, LPCWSTR n)
{
    map_check(f, p);
    return real_CreateFileMappingW(f, sa, p, hi, lo, n);
}
static HANDLE WINAPI h_CreateFileMappingA(HANDLE f, LPSECURITY_ATTRIBUTES sa, DWORD p, DWORD hi, DWORD lo, LPCSTR n)
{
    map_check(f, p);
    return real_CreateFileMappingA(f, sa, p, hi, lo, n);
}
static HANDLE WINAPI h_CreateFileMappingNumaW(HANDLE f, LPSECURITY_ATTRIBUTES sa, DWORD p, DWORD hi, DWORD lo, LPCWSTR n, DWORD node)
{
    map_check(f, p);
    return real_CreateFileMappingNumaW(f, sa, p, hi, lo, n, node);
}
static HANDLE WINAPI h_CreateFileMapping2(HANDLE f, LPSECURITY_ATTRIBUTES sa, ULONG acc, ULONG p, ULONG at, ULONG64 max,
                                          PCWSTR n, void *x, ULONG c)
{
    map_check(f, p);
    return real_CreateFileMapping2(f, sa, acc, p, at, max, n, x, c);
}

/* A child process could write the watched folders where nothing here sees
 * it: recorded as UNSUPPORTED. */
static BOOL WINAPI h_CreateProcessW(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inh,
                                    DWORD fl, LPVOID env, LPCWSTR dir, LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi)
{
    BOOL ok = real_CreateProcessW(app, cmd, pa, ta, inh, fl, env, dir, si, pi);
    if (ok && !busy()) {
        DWORD err = GetLastError();
        enter();
        unsupported_w("a child process", cmd ? cmd : app);
        leave();
        SetLastError(err);
    }
    return ok;
}
static BOOL WINAPI h_CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inh,
                                    DWORD fl, LPVOID env, LPCSTR dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    BOOL ok = real_CreateProcessA(app, cmd, pa, ta, inh, fl, env, dir, si, pi);
    if (ok && !busy()) {
        DWORD err = GetLastError();
        enter();
        unsupported("a child process", cmd ? cmd : app);
        leave();
        SetLastError(err);
    }
    return ok;
}

/* ---- Nt calls imported directly: only checked -------------------------- */

static void nt_check(HANDLE h, const char *what)
{
    if (busy()) return;
    DWORD e0 = GetLastError();
    enter();
    hent *e = look(h, 1);
    if (e && (e->kind == K_FILE || e->kind == K_VOLUME || e->kind == K_DEVICE)) unsupported(what, e->kind == K_FILE ? e->path : NULL);
    leave();
    SetLastError(e0);
}
static LONG NTAPI h_NtWriteFile(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, cf_iosb *io, PVOID buf, ULONG n, PLARGE_INTEGER off, PULONG key)
{
    nt_check(h, "NtWriteFile");
    return real_NtWriteFile(h, ev, apc, ctx, io, buf, n, off, key);
}
static LONG NTAPI h_NtSetInformationFile(HANDLE h, cf_iosb *io, PVOID info, ULONG n, ULONG cls)
{
    nt_check(h, "NtSetInformationFile");
    return real_NtSetInformationFile(h, io, info, n, cls);
}
static LONG NTAPI h_NtDeviceIoControlFile(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, cf_iosb *io, ULONG code, PVOID in, ULONG inn, PVOID out, ULONG outn)
{
    if (!asks_only(code)) nt_check(h, "NtDeviceIoControlFile");
    return real_NtDeviceIoControlFile(h, ev, apc, ctx, io, code, in, inn, out, outn);
}
static LONG NTAPI h_NtFsControlFile(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, cf_iosb *io, ULONG code, PVOID in, ULONG inn, PVOID out, ULONG outn)
{
    if (!asks_only(code)) nt_check(h, "NtFsControlFile");
    return real_NtFsControlFile(h, ev, apc, ctx, io, code, in, inn, out, outn);
}
static void nt_opened(HANDLE h, const char *what)
{
    DWORD e0 = GetLastError();
    enter();
    where_t w;
    where_handle(h, &w);
    if (w.kind == K_FILE) {
        char *p = rec_path(&w);
        unsupported(what, p);
        free(p);
        hadd(h, K_UNSEEN);
    }
    where_free(&w);
    leave();
    SetLastError(e0);
}
static LONG NTAPI h_NtCreateFile(PHANDLE h, ACCESS_MASK a, PVOID oa, cf_iosb *io, PLARGE_INTEGER sz, ULONG at, ULONG sh,
                                 ULONG d, ULONG o, PVOID ea, ULONG el)
{
    LONG st = real_NtCreateFile(h, a, oa, io, sz, at, sh, d, o, ea, el);
    if (st >= 0 && !busy() && writeish(a)) nt_opened(*h, "NtCreateFile");
    return st;
}
static LONG NTAPI h_NtOpenFile(PHANDLE h, ACCESS_MASK a, PVOID oa, cf_iosb *io, ULONG sh, ULONG o)
{
    LONG st = real_NtOpenFile(h, a, oa, io, sh, o);
    if (st >= 0 && !busy() && writeish(a)) nt_opened(*h, "NtOpenFile");
    return st;
}

/* ---- Spoofing (wine only) ----------------------------------------------- */

static int spoofed_vol_of_handle(HANDLE h)
{
    if (!g_spoofing) return -1;
    where_t w;
    where_handle(h, &w);
    int v = w.vol;
    where_free(&w);
    return v >= 0 && g_vols[v].spoof ? v : -1;
}

static void spoof_answer(int v, LPDWORD flags, LPWSTR fs, DWORD fsn)
{
    const char *s = g_vols[v].spoof;
    if (fs && fsn) {
        const wchar_t *name = strcmp(s, "NTFS") == 0 ? L"NTFS" : strcmp(s, "FAT32") == 0 ? L"FAT32" : L"exFAT";
        if (wcslen(name) < fsn) wcscpy(fs, name);
    }
    if (flags) {
        if (strcmp(s, "NTFS") == 0) *flags |= FILE_SUPPORTS_USN_JOURNAL | FILE_FILE_COMPRESSION;
        else *flags &= ~(DWORD)(FILE_SUPPORTS_USN_JOURNAL | FILE_FILE_COMPRESSION);
    }
}

static BOOL WINAPI h_GetVolumeInformationByHandleW(HANDLE h, LPWSTR name, DWORD nn, LPDWORD serial, LPDWORD maxc,
                                                   LPDWORD flags, LPWSTR fs, DWORD fsn)
{
    BOOL ok = real_GetVolumeInformationByHandleW(h, name, nn, serial, maxc, flags, fs, fsn);
    if (ok && g_spoofing && !busy()) {
        DWORD err = GetLastError();
        enter();
        int v = spoofed_vol_of_handle(h);
        if (v >= 0) spoof_answer(v, flags, fs, fsn);
        leave();
        SetLastError(err);
    }
    return ok;
}

static BOOL WINAPI h_GetVolumeInformationW(LPCWSTR root, LPWSTR name, DWORD nn, LPDWORD serial, LPDWORD maxc,
                                           LPDWORD flags, LPWSTR fs, DWORD fsn)
{
    BOOL ok = real_GetVolumeInformationW(root, name, nn, serial, maxc, flags, fs, fsn);
    if (ok && g_spoofing && root && !busy()) {
        wchar_t m[MAX_PATH + 8];
        DWORD err = GetLastError();
        if (wcslen(root) < MAX_PATH) {
            wcscpy(m, root);
            upcase_in_place(m);
            enter();
            int v = vol_of_mount(m);
            if (v >= 0 && g_vols[v].spoof) spoof_answer(v, flags, fs, fsn);
            leave();
        }
        SetLastError(err);
    }
    return ok;
}

/* ---- Import tables ------------------------------------------------------ */

static HMODULE WINAPI h_LoadLibraryW(LPCWSTR n);
static HMODULE WINAPI h_LoadLibraryA(LPCSTR n);
static HMODULE WINAPI h_LoadLibraryExW(LPCWSTR n, HANDLE f, DWORD fl);
static HMODULE WINAPI h_LoadLibraryExA(LPCSTR n, HANDLE f, DWORD fl);
static FARPROC WINAPI h_GetProcAddress(HMODULE m, LPCSTR name);

typedef struct { const char *name; void *hook; void **real; int dll; } hook_def; /* dll: 0 kernel32, 1 ntdll */

#define H(n) {#n, (void *)h_##n, (void **)&real_##n, 0}
#define HN(n) {#n, (void *)h_##n, (void **)&real_##n, 1}
static hook_def g_hooks[] = {
    H(CreateFileW), H(CreateFileA), H(CreateFile2), H(CreateFileTransactedW), H(CreateFileTransactedA), H(ReOpenFile),
    H(OpenFileById), H(WriteFile), H(WriteFileEx), H(WriteFileGather), H(SetFilePointer), H(SetFilePointerEx),
    H(SetEndOfFile), H(SetFileValidData), H(SetFileInformationByHandle), H(MoveFileW), H(MoveFileA), H(MoveFileExW),
    H(MoveFileExA), H(MoveFileWithProgressW), H(MoveFileWithProgressA), H(MoveFileTransactedW), H(MoveFileTransactedA),
    H(ReplaceFileW), H(ReplaceFileA), H(CopyFileW), H(CopyFileA), H(CopyFileExW), H(CopyFileExA), H(CopyFile2),
    H(CopyFileTransactedW), H(CopyFileTransactedA), H(DeleteFileW), H(DeleteFileA), H(DeleteFileTransactedW),
    H(DeleteFileTransactedA), H(CreateDirectoryW), H(CreateDirectoryA), H(CreateDirectoryExW), H(CreateDirectoryExA),
    H(CreateDirectoryTransactedW), H(CreateDirectoryTransactedA), H(RemoveDirectoryW), H(RemoveDirectoryA),
    H(RemoveDirectoryTransactedW), H(RemoveDirectoryTransactedA), H(CreateHardLinkW), H(CreateHardLinkA),
    H(CreateHardLinkTransactedW), H(CreateHardLinkTransactedA), H(CreateSymbolicLinkW), H(CreateSymbolicLinkA),
    H(SetFileShortNameW), H(SetFileShortNameA), H(EncryptFileW), H(EncryptFileA), H(DecryptFileW), H(DecryptFileA),
    H(SetFileTime), H(SetFileAttributesW), H(SetFileAttributesA), H(GetTempFileNameW), H(GetTempFileNameA),
    H(FlushFileBuffers), H(DeviceIoControl), H(DuplicateHandle), H(CloseHandle), H(CreateFileMappingW),
    H(CreateFileMappingA), H(CreateFileMappingNumaW), H(CreateFileMapping2), H(CreateProcessW), H(CreateProcessA),
    H(LoadLibraryW), H(LoadLibraryA), H(LoadLibraryExW), H(LoadLibraryExA), H(GetProcAddress),
    H(GetVolumeInformationW), H(GetVolumeInformationByHandleW),
    HN(NtFlushBuffersFileEx), HN(NtFlushBuffersFile), HN(NtClose), HN(NtWriteFile), HN(NtSetInformationFile),
    HN(NtCreateFile), HN(NtOpenFile), HN(NtDeviceIoControlFile), HN(NtFsControlFile),
};
#define NHOOKS (sizeof(g_hooks) / sizeof(g_hooks[0]))
static void *g_kaddr[NHOOKS][2]; /* the addresses an import table may hold for each */

static void *hook_for_name(const char *n)
{
    for (size_t i = 0; i < NHOOKS; i++) {
        if (strcmp(g_hooks[i].name, n) == 0 && *g_hooks[i].real) {
            /* GetVolumeInformation* are only taken over when spoofing */
            if (!g_spoofing && (g_hooks[i].hook == (void *)h_GetVolumeInformationW ||
                                g_hooks[i].hook == (void *)h_GetVolumeInformationByHandleW))
                return NULL;
            return g_hooks[i].hook;
        }
    }
    return NULL;
}

static void *hook_for_address(void *a)
{
    for (size_t i = 0; i < NHOOKS; i++) {
        if (!a || !*g_hooks[i].real) continue;
        if (a == g_kaddr[i][0] || a == g_kaddr[i][1]) return hook_for_name(g_hooks[i].name);
    }
    return NULL;
}

static int dll_of_interest(const char *n)
{
    return _stricmp(n, "kernel32.dll") == 0 || _stricmp(n, "kernelbase.dll") == 0 || _stricmp(n, "ntdll.dll") == 0 ||
           _strnicmp(n, "api-ms-win-", 11) == 0;
}

static void put_slot(ULONG_PTR *slot, void *v)
{
    DWORD old;
    if (*slot == (ULONG_PTR)v) return;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) die("cannot write an import table");
    *slot = (ULONG_PTR)v;
    VirtualProtect(slot, sizeof(*slot), old, &old);
}

static void patch_thunks(BYTE *base, ULONG_PTR *iat, ULONG_PTR *names)
{
    for (size_t i = 0; iat[i]; i++) {
        void *target = NULL;
        if (names && names[i] && !IMAGE_SNAP_BY_ORDINAL(names[i])) {
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names[i]);
            target = hook_for_name((const char *)ibn->Name);
        }
        if (!target) target = hook_for_address((void *)iat[i]);
        if (target) put_slot(&iat[i], target);
    }
}

static void patch_module(HMODULE m)
{
    BYTE *base = (BYTE *)m;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir->VirtualAddress && dir->Size) {
        for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); d->Name; d++) {
            if (!dll_of_interest((const char *)(base + d->Name))) continue;
            ULONG_PTR *iat = (ULONG_PTR *)(base + d->FirstThunk);
            ULONG_PTR *names = d->OriginalFirstThunk ? (ULONG_PTR *)(base + d->OriginalFirstThunk) : NULL;
            patch_thunks(base, iat, names);
        }
    }
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
    if (dd->VirtualAddress && dd->Size) {
        for (IMAGE_DELAYLOAD_DESCRIPTOR *d = (IMAGE_DELAYLOAD_DESCRIPTOR *)(base + dd->VirtualAddress); d->DllNameRVA; d++) {
            if (!d->Attributes.RvaBased) continue;
            if (!dll_of_interest((const char *)(base + d->DllNameRVA))) continue;
            /* Bound already: point at the hooks; not yet: GetProcAddress gives them. */
            patch_thunks(base, (ULONG_PTR *)(base + d->ImportAddressTableRVA), (ULONG_PTR *)(base + d->ImportNameTableRVA));
        }
    }
}

static CRITICAL_SECTION g_patch_lock;
#define MAX_PATCHED 512
static HMODULE g_patched[MAX_PATCHED];
static int g_npatched;

typedef BOOL (WINAPI *enum_fn)(HANDLE, HMODULE *, DWORD, LPDWORD);
static enum_fn p_enum;

static void patch_all(void)
{
    HMODULE mods[1024];
    DWORD need = 0;
    if (!p_enum || !p_enum(GetCurrentProcess(), mods, sizeof(mods), &need)) die("cannot list the modules");
    DWORD n = need / sizeof(HMODULE);
    if (n > 1024) n = 1024;
    EnterCriticalSection(&g_patch_lock);
    for (DWORD i = 0; i < n; i++) {
        HMODULE m = mods[i];
        if (m == g_self || m == g_kernel32 || m == g_kernelbase || m == g_ntdll) continue;
        int seen = 0;
        for (int j = 0; j < g_npatched; j++) if (g_patched[j] == m) { seen = 1; break; }
        if (seen) continue;
        patch_module(m);
        if (g_npatched < MAX_PATCHED) g_patched[g_npatched++] = m;
    }
    LeaveCriticalSection(&g_patch_lock);
}

static HMODULE WINAPI h_LoadLibraryW(LPCWSTR n)
{
    HMODULE m = real_LoadLibraryW(n);
    if (m) { DWORD e = GetLastError(); patch_all(); SetLastError(e); }
    return m;
}
static HMODULE WINAPI h_LoadLibraryA(LPCSTR n)
{
    HMODULE m = real_LoadLibraryA(n);
    if (m) { DWORD e = GetLastError(); patch_all(); SetLastError(e); }
    return m;
}
static HMODULE WINAPI h_LoadLibraryExW(LPCWSTR n, HANDLE f, DWORD fl)
{
    HMODULE m = real_LoadLibraryExW(n, f, fl);
    if (m && !(fl & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE))) {
        DWORD e = GetLastError();
        patch_all();
        SetLastError(e);
    }
    return m;
}
static HMODULE WINAPI h_LoadLibraryExA(LPCSTR n, HANDLE f, DWORD fl)
{
    HMODULE m = real_LoadLibraryExA(n, f, fl);
    if (m && !(fl & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE))) {
        DWORD e = GetLastError();
        patch_all();
        SetLastError(e);
    }
    return m;
}

static FARPROC WINAPI h_GetProcAddress(HMODULE m, LPCSTR name)
{
    FARPROC p = real_GetProcAddress(m, name);
    if (((ULONG_PTR)name >> 16) == 0) return p; /* by ordinal */
    if (m != g_kernel32 && m != g_kernelbase && m != g_ntdll) return p;
    void *h = hook_for_name(name);
    if (h) return (FARPROC)h;
    /* Spoofing under wine: a made-up NtFlushBuffersFileEx */
    if (!p && g_spoofing && m == g_ntdll && strcmp(name, "NtFlushBuffersFileEx") == 0)
        return (FARPROC)(void *)h_NtFlushBuffersFileEx;
    return p;
}

/* ---- Starting ----------------------------------------------------------- */

static wchar_t *env_w(const wchar_t *n)
{
    DWORD need = GetEnvironmentVariableW(n, NULL, 0);
    if (!need) return NULL;
    wchar_t *v = malloc(need * sizeof(wchar_t));
    if (!v) die("out of memory");
    if (GetEnvironmentVariableW(n, v, need) >= need) die("an environment variable changed");
    return v;
}

static void add_form(root_t *r, const wchar_t *f)
{
    if (!f || !f[0] || r->nforms == MAX_FORMS) return;
    wchar_t *u = full_of(f);
    if (!u) return;
    upcase_in_place(u);
    for (int i = 0; i < r->nforms; i++) if (wcscmp(r->forms[i], u) == 0) { free(u); return; }
    r->forms[r->nforms] = u;
    r->form_len[r->nforms] = wcslen(u);
    r->nforms++;
}

static int add_volume(const wchar_t *full)
{
    wchar_t mount[MAX_PATH + 8], guid[80], fs[40];
    if (!GetVolumePathNameW(full, mount, MAX_PATH + 8)) die("a watched folder's volume cannot be told");
    upcase_in_place(mount);
    int v = vol_of_mount(mount);
    if (v >= 0) return v;
    if (g_nvols == MAX_VOLS) die("too many volumes");
    v = g_nvols++;
    vol_t *vo = &g_vols[v];
    wcscpy(vo->mount, mount);
    DWORD serial = 0, flags = 0;
    fs[0] = 0;
    if (real_GetVolumeInformationW) real_GetVolumeInformationW(mount, NULL, 0, &serial, NULL, &flags, fs, 40);
    else GetVolumeInformationW(mount, NULL, 0, &serial, NULL, &flags, fs, 40);
    vo->serial = serial;
    wcscpy(vo->fs, fs);
    if (GetVolumeNameForVolumeMountPointW(mount, guid, 80) && wcsncmp(guid, L"\\\\?\\", 4) == 0) {
        wchar_t *g = guid + 4;
        size_t gl = wcslen(g);
        while (gl && g[gl - 1] == L'\\') g[--gl] = 0;
        upcase_in_place(g);
        wcscpy(vo->guid, g);
    }
    HANDLE h = real_CreateFileW(mount, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        wchar_t nt[MAX_PATH + 8];
        DWORD n = GetFinalPathNameByHandleW(h, nt, MAX_PATH + 8, FILE_NAME_OPENED | VOLUME_NAME_NT);
        if (n && n < MAX_PATH + 8 && wcsncmp(nt, L"\\Device\\", 8) == 0) {
            wchar_t *end = wcschr(nt + 8, L'\\');
            if (end) *end = 0;
            if (wcslen(nt) < 128) {
                upcase_in_place(nt);
                wcscpy(vo->ntdev, nt);
            }
        }
        real_CloseHandle(h);
    }
    return v;
}

/* The next non-empty part of a list separated by ';' (wcstok differs
 * between the C runtimes). */
static wchar_t *next_part(wchar_t **rest)
{
    wchar_t *p = *rest;
    while (p && *p == L';') p++;
    if (!p || !*p) return NULL;
    wchar_t *e = wcschr(p, L';');
    if (e) { *e = 0; *rest = e + 1; } else *rest = NULL;
    return p;
}

static void read_watch(void)
{
    wchar_t *watch = env_w(L"CRASHFS_WATCH");
    if (!watch) die("CRASHFS_WATCH is needed");
    wchar_t *rest = watch;
    for (wchar_t *tok; (tok = next_part(&rest)) != NULL;) {
        wchar_t *eq = wcschr(tok, L'=');
        if (!eq) die("CRASHFS_WATCH: label=folder;...");
        *eq = 0;
        if (g_nroots == MAX_ROOTS) die("too many watched folders");
        root_t *r = &g_roots[g_nroots];
        if (WideCharToMultiByte(CP_UTF8, 0, tok, -1, r->label, sizeof(r->label), NULL, NULL) <= 0) die("a label too long");
        if (strchr(r->label, '/') || strchr(r->label, '\t')) die("a label with / or a tab");
        const wchar_t *folder = eq + 1;
        wchar_t *full = full_of(folder);
        if (!full) die("a watched folder's path cannot be told");
        DWORD at = GetFileAttributesW(full);
        if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) die("a watched folder is not there");
        add_form(r, full);
        DWORD need = GetLongPathNameW(full, NULL, 0);
        if (need) {
            wchar_t *lng = malloc(need * sizeof(wchar_t));
            if (!lng) die("out of memory");
            if (GetLongPathNameW(full, lng, need) && lng[0]) add_form(r, lng);
            free(lng);
        }
        HANDLE h = real_CreateFileW(full, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            wchar_t fin[MAX_PATH * 4];
            DWORD n = GetFinalPathNameByHandleW(h, fin, MAX_PATH * 4, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            if (n && n < MAX_PATH * 4) add_form(r, fin);
            real_CloseHandle(h);
        }
        r->vol = add_volume(full);
        free(full);
        g_nroots++;
    }
    free(watch);
    if (!g_nroots) die("CRASHFS_WATCH names no folder");
}

static void read_spoof(void)
{
    wchar_t *sp = env_w(L"CRASHFS_SPOOF");
    if (!sp) return;
    wchar_t *rest = sp;
    for (wchar_t *tok; (tok = next_part(&rest)) != NULL;) {
        wchar_t *eq = wcschr(tok, L'=');
        if (!eq) die("CRASHFS_SPOOF: label=NTFS|FAT32|EXFAT;...");
        *eq = 0;
        char label[64];
        WideCharToMultiByte(CP_UTF8, 0, tok, -1, label, sizeof(label), NULL, NULL);
        const char *fs = _wcsicmp(eq + 1, L"NTFS") == 0 ? "NTFS" : _wcsicmp(eq + 1, L"FAT32") == 0 ? "FAT32"
                         : _wcsicmp(eq + 1, L"EXFAT") == 0 ? "EXFAT" : NULL;
        if (!fs) die("CRASHFS_SPOOF: NTFS, FAT32 or EXFAT");
        int found = 0;
        for (int r = 0; r < g_nroots; r++) {
            if (strcmp(g_roots[r].label, label) != 0) continue;
            vol_t *v = &g_vols[g_roots[r].vol];
            v->spoof = fs;
            wcscpy(v->fs, strcmp(fs, "NTFS") == 0 ? L"NTFS" : strcmp(fs, "FAT32") == 0 ? L"FAT32" : L"exFAT");
            found = 1;
        }
        if (!found) die("CRASHFS_SPOOF names a label not watched");
        g_spoofing = 1;
    }
    free(sp);
}

static void header(void)
{
    for (int v = 0; v < g_nvols; v++) {
        buf_t b = {0};
        rec_begin(&b, "VOLUME");
        b_tab(&b); b_i64(&b, v);
        b_tab(&b); wide_utf8(&b, g_vols[v].fs, wcslen(g_vols[v].fs));
        if (!g_vols[v].fs[0]) b_str(&b, "?");
        b_tab(&b); b_hex(&b, g_vols[v].serial);
        b_tab(&b); if (g_vols[v].guid[0]) wide_utf8(&b, g_vols[v].guid, wcslen(g_vols[v].guid)); else b_str(&b, "-");
        b_tab(&b); wide_utf8(&b, g_vols[v].mount, wcslen(g_vols[v].mount));
        rec_end(&b);
    }
    for (int r = 0; r < g_nroots; r++) {
        buf_t b = {0};
        rec_begin(&b, "WATCH");
        b_tab(&b); b_str(&b, g_roots[r].label);
        b_tab(&b); b_i64(&b, g_roots[r].vol);
        b_tab(&b); wide_utf8(&b, g_roots[r].forms[0], wcslen(g_roots[r].forms[0]));
        rec_end(&b);
    }
}

static void resolve_reals(void)
{
    for (size_t i = 0; i < NHOOKS; i++) {
        HMODULE from = g_hooks[i].dll ? g_ntdll : g_kernel32;
        FARPROC p = GetProcAddress(from, g_hooks[i].name);
        *g_hooks[i].real = (void *)p;
        g_kaddr[i][0] = (void *)p;
        g_kaddr[i][1] = g_kernelbase && !g_hooks[i].dll ? (void *)GetProcAddress(g_kernelbase, g_hooks[i].name) : NULL;
    }
    if (!real_CreateFileW || !real_WriteFile || !real_CloseHandle || !real_SetFilePointerEx || !real_GetProcAddress)
        die("the system has not the calls this needs");
}

static void start(HMODULE self)
{
    g_self = self;
    g_kernel32 = GetModuleHandleW(L"kernel32.dll");
    g_kernelbase = GetModuleHandleW(L"kernelbase.dll");
    g_ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!g_kernel32 || !g_ntdll) die("no kernel32 or ntdll");
    p_upcase = (WCHAR (NTAPI *)(WCHAR))(void *)GetProcAddress(g_ntdll, "RtlUpcaseUnicodeChar");
    p_enum = (enum_fn)(void *)GetProcAddress(g_kernel32, "K32EnumProcessModules");
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_patch_lock);
    g_tls = TlsAlloc();
    if (g_tls == TLS_OUT_OF_INDEXES) die("no thread-local slot");
    resolve_reals();
    read_watch();
    read_spoof();
    wchar_t *log = env_w(L"CRASHFS_LOG");
    if (!log) die("CRASHFS_LOG is needed");
    where_t w;
    where_is(log, &w);
    if (w.kind == K_FILE) die("CRASHFS_LOG is in a watched folder");
    where_free(&w);
    g_log = real_CreateFileW(log, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    free(log);
    if (g_log == INVALID_HANDLE_VALUE) die("cannot write CRASHFS_LOG");
    header();
    patch_all();
    /* Tells crashfs_win_run.exe it is in place. */
    wchar_t name[64] = L"Local\\crashfs-ready-";
    wchar_t num[16];
    DWORD pid = GetCurrentProcessId(), k = 0;
    do { num[k++] = (wchar_t)(L'0' + pid % 10); pid /= 10; } while (pid);
    size_t nl = wcslen(name);
    while (k) name[nl++] = num[--k];
    name[nl] = 0;
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (ev) {
        SetEvent(ev);
        real_CloseHandle(ev);
    }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD why, LPVOID reserved)
{
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        start(inst);
    } else if (why == DLL_PROCESS_DETACH && g_log != INVALID_HANDLE_VALUE) {
        /* The process ends: what Windows closes now (and deletes on close)
         * the record names here. Not under the lock: other threads are gone
         * or stopped. */
        buf_t b = {0};
        rec_begin(&b, "EXIT");
        rec_end(&b);
        real_FlushFileBuffers(g_log);
    }
    (void)reserved;
    return TRUE;
}
