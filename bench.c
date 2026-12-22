#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { LARGE_INTEGER FileId, Cr, La, Lw, Ch, Alloc, Eof; ULONG Attr, Tag, Links; ACCESS_MASK Acc; } STATI;
typedef NTSTATUS (NTAPI *QBN)(POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PVOID, ULONG, int);
typedef NTSTATUS (NTAPI *OPN)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
typedef NTSTATUS (NTAPI *CLS)(HANDLE);
typedef struct { LARGE_INTEGER Cr,La,Lw,Ch,Alloc,Eof; ULONG Attr; } NETI;
typedef NTSTATUS (NTAPI *QFA)(POBJECT_ATTRIBUTES, NETI*);
static QFA qfa;
typedef NTSTATUS (NTAPI *QIF)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, int);
static QBN qbn; static OPN opn; static CLS cls; static QIF qif;
static double now(void){LARGE_INTEGER a,f;QueryPerformanceCounter(&a);QueryPerformanceFrequency(&f);return (double)a.QuadPart/f.QuadPart;}
static int show;
static long nfiles, bad; static NTSTATUS lastbad;
static wchar_t folders[20000][300]; static int nfold;
static void one(HANDLE d, FILE_FULL_DIR_INFO *fi, int mode)
{
    UNICODE_STRING u; u.Buffer = fi->FileName; u.Length = u.MaximumLength = (USHORT)fi->FileNameLength;
    OBJECT_ATTRIBUTES oa; InitializeObjectAttributes(&oa, &u, 0, d, NULL);
    IO_STATUS_BLOCK io; STATI s; memset(&s,0,sizeof s); NTSTATUS r;
    if (mode == 1) r = qbn(&oa, &io, &s, sizeof s, 68);
    else if (mode == 3) { NETI n; memset(&n,0,sizeof n); r = qfa(&oa, &n); s.Eof = n.Eof; s.Lw = n.Lw; s.Ch = n.Ch; s.Attr = n.Attr; }
    else { HANDLE h; r = opn(&h, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &oa, &io, 7, 0x00200000|0x20|0x4000);
        if (r >= 0) { r = qif(h, &io, &s, sizeof s, 68);
            if (r < 0) { FILE_BASIC_INFO b; FILE_STANDARD_INFO st; if (GetFileInformationByHandleEx(h, FileBasicInfo, &b, sizeof b) && GetFileInformationByHandleEx(h, FileStandardInfo, &st, sizeof st)) { s.Eof = st.EndOfFile; s.Lw = b.LastWriteTime; s.Ch = b.ChangeTime; r = 0; } }
            cls(h); } }
    if (r < 0) { bad++; lastbad = r; }
    if (show) printf("   mode %d %.*ls: st %08lx listing size %lld mtime %lld | file size %lld mtime %lld ctime %lld links %lu tag %lx\n", mode, (int)(fi->FileNameLength/2), fi->FileName, (unsigned long)r, fi->EndOfFile.QuadPart, fi->LastWriteTime.QuadPart, s.Eof.QuadPart, s.Lw.QuadPart, s.Ch.QuadPart, s.Links, s.Tag);
}
static void dir(const wchar_t *p, int mode)
{
    HANDLE d = CreateFileW(p, FILE_LIST_DIRECTORY|SYNCHRONIZE, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (d == INVALID_HANDLE_VALUE) { printf("no %ls\n", p); return; }
    static __thread char *buf; if (!buf) buf = malloc(65536);
    while (GetFileInformationByHandleEx(d, FileFullDirectoryInfo, buf, 65536)) {
        char *q = buf;
        for (;;) { FILE_FULL_DIR_INFO *fi = (void*)q;
            if (!(fi->FileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { InterlockedIncrement(&nfiles); if (mode) one(d, fi, mode); }
            if (!fi->NextEntryOffset) break; q += fi->NextEntryOffset; }
    }
    CloseHandle(d);
}
static LONG nexti; static int tmode;
static DWORD WINAPI th(void *x){ for(;;){ LONG i = InterlockedIncrement(&nexti)-1; if (i>=nfold) return 0; dir(folders[i], tmode);} }
int wmain(int c, wchar_t **v)
{
    HMODULE n = GetModuleHandleW(L"ntdll");
    qbn = (QBN)GetProcAddress(n, "NtQueryInformationByName"); opn = (OPN)GetProcAddress(n, "NtOpenFile"); cls = (CLS)GetProcAddress(n, "NtClose"); qif=(QIF)GetProcAddress(n,"NtQueryInformationFile"); qfa=(QFA)GetProcAddress(n,"NtQueryFullAttributesFile");
    { HANDLE d=CreateFileW(v[1],FILE_LIST_DIRECTORY,7,0,3,FILE_FLAG_BACKUP_SEMANTICS,0); DWORD fl=0; wchar_t fs[64]=L""; GetVolumeInformationByHandleW(d,0,0,0,0,&fl,fs,64); printf("fs %ls flags %08lx remote %d\n",fs,(unsigned long)fl,(int)GetFileInformationByHandleEx(d,13,(char[4096]){0},116)); CloseHandle(d);}
    if (c > 2) { show = 1; dir(v[1], 1); dir(v[1], 2); dir(v[1], 3); return 0; }
    wchar_t pat[400]; WIN32_FIND_DATAW fd; swprintf(pat, 400, L"%ls\\*", v[1]);
    HANDLE h = FindFirstFileW(pat, &fd); do { if (fd.cFileName[0] != '.' && (fd.dwFileAttributes & 16)) swprintf(folders[nfold++], 300, L"%ls\\%ls", v[1], fd.cFileName); } while (FindNextFileW(h, &fd));
    for (int round = 0; round < 2; round++) for (int m = 0; m < 4; m++) for (int t = 1; t <= 8; t = t == 1 ? 4 : t + 4) {
        nfiles = bad = 0; nexti = 0; tmode = m; double a = now(); HANDLE hs[8];
        for (int i=0;i<t;i++) hs[i]=CreateThread(0,0,th,0,0,0); WaitForMultipleObjects(t,hs,TRUE,INFINITE);
        printf("round %d %s, %d thread(s): %ld files %.3f s bad %ld (%08lx)\n", round, m==0?"listing only":m==1?"by name":m==2?"by handle":"full attrs", t, nfiles, now()-a, bad, (unsigned long)lastbad);
    }
}
