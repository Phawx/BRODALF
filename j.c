#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
typedef struct { LONGLONG start; DWORD mask, onclose; ULONGLONG timeout, wait, id; WORD lo, hi; } RD;
typedef struct { ULONGLONG id; LONGLONG first, next, lowest, max; ULONGLONG size, delta; WORD a, b; char more[64]; } QD;
static double now(void) { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return (double)a.QuadPart / f.QuadPart; }
static void reading(HANDLE v, const char *what, QD *q, DWORD code, const wchar_t *file, DWORD mask)
{
    static char buf[1 << 20]; RD r = {q->first, mask, 0, 0, 0, q->id, 2, 3}; LONGLONG n = 0, zero = 0, bytes = 0, mine = 0, last = 0; DWORD got, why = 0; ULONGLONG id[2] = {0, 0}; int calls = 0;
    HANDLE f = CreateFileW(file, FILE_READ_ATTRIBUTES, 7, NULL, OPEN_EXISTING, 0, NULL); BY_HANDLE_FILE_INFORMATION i; GetFileInformationByHandle(f, &i); CloseHandle(f); id[0] = ((ULONGLONG)i.nFileIndexHigh << 32) | i.nFileIndexLow;
    double a = now(); DWORD err = 0;
    for (;;) {
        if (!DeviceIoControl(v, code, &r, sizeof r, buf, sizeof buf, &got, NULL)) { err = GetLastError(); break; }
        calls++; if (got <= 8) break; LONGLONG next = *(LONGLONG *)buf; bytes += got;
        for (char *p = buf + 8; p < buf + got; p += *(DWORD *)p) { WORD maj = *(WORD *)(p + 4); ULONGLONG fr = *(ULONGLONG *)(p + 8); n++; if (!fr) zero++;
            if (fr == id[0]) { mine++; last = *(LONGLONG *)(p + (maj == 2 ? 24 : 40)); why |= *(DWORD *)(p + (maj == 2 ? 40 : 56)); if (mine == 1) printf("    first record of the file: version %d\n", maj); } }
        if (next == r.start) break; r.start = next; if (next >= q->next) break;
    }
    printf("  %s mask %lx: %lld records (%lld without a number) %lld bytes in %d calls, %.3f s, error %lu; of the file %lld, reasons %lx, last %lld\n", what, mask, n, zero, bytes, calls, now() - a, err, mine, why, last);
}
static void all(const wchar_t *file)
{
    wchar_t vol[8] = L"\\\\.\\C:", top[4] = L"C:\\"; vol[4] = top[0] = file[0];
    struct { const wchar_t *p; DWORD acc; const char *n; } o[] = {{vol, GENERIC_READ, "volume read"}, {vol, FILE_TRAVERSE | SYNCHRONIZE, "volume traverse"}, {vol, FILE_READ_ATTRIBUTES | SYNCHRONIZE, "volume attributes"}, {top, FILE_TRAVERSE | SYNCHRONIZE, "root folder traverse"}, {top, FILE_LIST_DIRECTORY | SYNCHRONIZE, "root folder list"}, {file, FILE_READ_ATTRIBUTES | SYNCHRONIZE, "the file itself"}};
    for (int k = 0; k < 6; k++) {
        HANDLE v = CreateFileW(o[k].p, o[k].acc, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL); if (v == INVALID_HANDLE_VALUE) { printf("%s: cannot open, error %lu\n", o[k].n, GetLastError()); continue; }
        QD q; memset(&q, 0, sizeof q); DWORD got; if (!DeviceIoControl(v, 0x900f4, NULL, 0, &q, sizeof q, &got, NULL)) { printf("%s: query error %lu\n", o[k].n, GetLastError()); CloseHandle(v); continue; }
        printf("%s: journal %llx first %lld next %lld size %llu\n", o[k].n, q.id, q.first, q.next, q.size);
        reading(v, "read", &q, 0x900bb, file, 1); reading(v, "unprivileged", &q, 0x903ab, file, 1); if (k == 1) { reading(v, "unprivileged", &q, 0x903ab, file, 0xffffffff); reading(v, "unprivileged", &q, 0x903ab, file, 1); }
        CloseHandle(v); }
}
int wmain(int c, wchar_t **v)
{
    printf("== as administrator\n"); all(v[1]);
    HANDLE t, r, im; OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &t);
    if (!CreateRestrictedToken(t, 1 | 4, 0, NULL, 0, NULL, 0, NULL, &r)) printf("token %lu\n", GetLastError());
    if (!DuplicateTokenEx(r, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenImpersonation, &im)) printf("dup %lu\n", GetLastError());
    if (!SetThreadToken(NULL, im)) printf("set %lu\n", GetLastError());
    printf("== as an ordinary user\n"); all(v[1]); return 0;
}
