#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static LONGLONG usn_of(HANDLE h, DWORD *err)
{
    union { USN_RECORD_V2 r; char b[1200]; } u; DWORD got = 0; *err = 0;
    if (!DeviceIoControl(h, FSCTL_READ_FILE_USN_DATA, NULL, 0, &u, sizeof u, &got, NULL)) { *err = GetLastError(); return -1; }
    if (u.r.MajorVersion == 2) return u.r.Usn;
    return ((USN_RECORD_V3 *)&u.r)->Usn;
}
static ULONGLONG lsn_of(const wchar_t *p, HANDLE h)
{
    wchar_t v[8] = L"\\\\.\\C:"; v[4] = p[0];
    HANDLE vol = CreateFileW(v, GENERIC_READ, 7, NULL, OPEN_EXISTING, 0, NULL); if (vol == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION i; GetFileInformationByHandle(h, &i);
    NTFS_FILE_RECORD_INPUT_BUFFER in; in.FileReferenceNumber.LowPart = i.nFileIndexLow; in.FileReferenceNumber.HighPart = i.nFileIndexHigh & 0xffff;
    char out[8192]; DWORD got; ULONGLONG lsn = 0;
    if (DeviceIoControl(vol, FSCTL_GET_NTFS_FILE_RECORD, &in, sizeof in, out, sizeof out, &got, NULL)) memcpy(&lsn, ((NTFS_FILE_RECORD_OUTPUT_BUFFER *)out)->FileRecordBuffer + 8, 8);
    CloseHandle(vol); return lsn;
}
static double now(void) { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return (double)a.QuadPart / f.QuadPart; }
static long n_files, n_err; static double t_list, t_open, t_usn, t_close; static int with, share_dir;
typedef LONG (NTAPI *ntopen)(HANDLE *, ACCESS_MASK, void *, void *, ULONG, ULONG);
typedef struct { USHORT l, m; wchar_t *b; } US; typedef struct { ULONG len; HANDLE root; US *name; ULONG attr; void *sd, *q; } OA;
static ntopen nto;
static void walk(const wchar_t *d)
{
    wchar_t p[1024]; static __declspec(thread) int depth; char *buf = malloc(65536); double a = now();
    HANDLE h = CreateFileW(d, FILE_LIST_DIRECTORY | SYNCHRONIZE, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    while (GetFileInformationByHandleEx(h, FileIdBothDirectoryInfo, buf, 65536)) {
        t_list += now() - a;
        for (FILE_ID_BOTH_DIR_INFO *e = (void *)buf;; e = (void *)((char *)e + e->NextEntryOffset)) {
            wchar_t nm[300]; memcpy(nm, e->FileName, e->FileNameLength); nm[e->FileNameLength / 2] = 0;
            if (wcscmp(nm, L".") && wcscmp(nm, L"..")) {
                if (e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) { swprintf(p, 1024, L"%ls\\%ls", d, nm); walk(p); }
                else { n_files++;
                    if (with) { double t0 = now(); HANDLE f = NULL; US u = {(USHORT)e->FileNameLength, (USHORT)e->FileNameLength, nm}; OA o = {sizeof o, h, &u, 0x40, 0, 0}; void *io[2];
                        LONG st = nto(&f, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &o, io, 7, 0x20 | 0x200000);
                        double t1 = now(); DWORD er = 0; if (st < 0) n_err++; else { if (with > 1) { usn_of(f, &er); if (er) n_err++; } double t2 = now(); CloseHandle(f); t_usn += t2 - t1; t_close += now() - t2; } t_open += t1 - t0; }
                } }
            if (!e->NextEntryOffset) break;
        }
        a = now();
    }
    CloseHandle(h); free(buf); (void)depth;
}
int wmain(int c, wchar_t **v)
{
    if (!wcscmp(v[1], L"show")) for (int i = 2; i < c; i++) {
        HANDLE h = CreateFileW(v[i], FILE_READ_ATTRIBUTES, 7, NULL, OPEN_EXISTING, 0, NULL); FILE_BASIC_INFO b = {0}; DWORD e;
        GetFileInformationByHandleEx(h, FileBasicInfo, &b, sizeof b); LONGLONG u = usn_of(h, &e);
        wprintf(L"%ls\t%lld\t%lld\t%lld\t%lu\t%llu\n", v[i], b.LastWriteTime.QuadPart, b.ChangeTime.QuadPart, u, e, lsn_of(v[i], h)); CloseHandle(h); }
    else if (!wcscmp(v[1], L"cost")) { nto = (ntopen)(void *)GetProcAddress(GetModuleHandleW(L"ntdll"), "NtOpenFile"); const char *w[] = {"list", "list+open", "list+open+usn"};
        for (int r = 0; r < 3; r++) for (with = 0; with < 3; with++) { n_files = n_err = 0; t_list = t_open = t_usn = t_close = 0; double a = now(); walk(v[2]); printf("%-14s %ld files %.3f s (listing %.3f open %.3f usn %.3f close %.3f) errors %ld\n", w[with], n_files, now() - a, t_list, t_open, t_usn, t_close, n_err); } }
    else if (!wcscmp(v[1], L"hold")) { /* map, write, flush, wait, write, close */
        HANDLE h = CreateFileW(v[2], GENERIC_READ | GENERIC_WRITE, 7, NULL, OPEN_EXISTING, 0, NULL); HANDLE m = CreateFileMappingW(h, NULL, PAGE_READWRITE, 0, 0, NULL); char *p = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
        p[10] ^= 1; FlushViewOfFile(p, 0); FlushFileBuffers(h); printf("first\n"); fflush(stdout); Sleep(_wtoi(v[3])); p[5000] ^= 1; UnmapViewOfFile(p); CloseHandle(m); CloseHandle(h); }
    return 0;
}
