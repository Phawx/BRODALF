#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { LARGE_INTEGER a[6]; ULONG Attr; } NETI;
typedef NTSTATUS (NTAPI *QFA)(POBJECT_ATTRIBUTES, NETI*);
static QFA qfa;
static double now(void){LARGE_INTEGER a,f;QueryPerformanceCounter(&a);QueryPerformanceFrequency(&f);return (double)a.QuadPart/f.QuadPart;}
static wchar_t dirp[400], names[200000][24]; static int nn; static LONG nexti, bad; static int mode; static HANDLE shared;
static HANDLE od(void){return CreateFileW(dirp, FILE_LIST_DIRECTORY|SYNCHRONIZE, 7, NULL, 3, FILE_FLAG_BACKUP_SEMANTICS, NULL);}
static DWORD WINAPI th(void *x){ HANDLE d = mode==0?shared:mode==1?od():NULL; wchar_t full[600];
  for(;;){ LONG i=InterlockedExchangeAdd(&nexti,8); if(i>=nn) break; for(LONG k=i;k<i+8&&k<nn;k++){ UNICODE_STRING u; const wchar_t *s=names[k];
    if(mode==2){ swprintf(full,600,L"\\??\\UNC\\%ls\\%ls",dirp+2,s); s=full; }
    RtlInitUnicodeString(&u,s); OBJECT_ATTRIBUTES oa; InitializeObjectAttributes(&oa,&u,0,d,NULL); NETI n; if(qfa(&oa,&n)<0) InterlockedIncrement(&bad);} }
  if(mode==1) CloseHandle(d); return 0; }
int wmain(int c, wchar_t **v){ qfa=(QFA)GetProcAddress(GetModuleHandleW(L"ntdll"),"NtQueryFullAttributesFile"); wcscpy(dirp,v[1]); nn=_wtoi(v[2]);
  for(int i=0;i<nn;i++) swprintf(names[i],24,L"file%05d.txt",i);
  shared=od(); if(shared==INVALID_HANDLE_VALUE){puts("no dir");return 1;}
  for(int r=0;r<2;r++) for(mode=0;mode<3;mode++) for(int t=1;t<=16;t*=2){ nexti=bad=0; HANDLE h[16]; double a=now(); for(int i=0;i<t;i++) h[i]=CreateThread(0,0,th,0,0,0); WaitForMultipleObjects(t,h,TRUE,INFINITE);
    printf("round %d %s %2d thread(s): %d files %.3f s bad %ld\n",r,mode==0?"shared handle":mode==1?"own handle   ":"full path    ",t,nn,now()-a,bad);} }
