/* rd DIR THREADS: every file under DIR read past the cache; ms */
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { wchar_t p[260]; DWORD n; } F; static F*v; static size_t n,cap; static volatile LONG at;
static void walk(const wchar_t*d){ wchar_t q[300]; WIN32_FIND_DATAW f; swprintf(q,300,L"%ls\\*",d); HANDLE h=FindFirstFileExW(q,FindExInfoBasic,&f,0,0,2); if(h==INVALID_HANDLE_VALUE) return; do{ if(f.cFileName[0]=='.') continue; swprintf(q,260,L"%ls\\%ls",d,f.cFileName); if(f.dwFileAttributes&16) walk(q); else { if(n==cap){cap=cap?cap*2:4096; v=realloc(v,cap*sizeof*v);} wcscpy(v[n].p,q); v[n++].n=f.nFileSizeLow; } }while(FindNextFileW(h,&f)); FindClose(h); }
static unsigned __stdcall t(void*a){ char*b=VirtualAlloc(0,1<<20,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE); for(;;){ size_t i=InterlockedExchangeAdd(&at,8); if(i>=n) break; for(size_t k=i;k<i+8&&k<n;k++){ HANDLE h=CreateFileW(v[k].p,GENERIC_READ,7,0,3,FILE_FLAG_NO_BUFFERING,0); DWORD g; ReadFile(h,b,(v[k].n+4095)&~4095u,&g,0); CloseHandle(h);} } return 0; }
int wmain(int c,wchar_t**a){ walk(a[1]); int nt=_wtoi(a[2]); HANDLE h[64]; ULONGLONG s=GetTickCount64(); for(int i=0;i<nt;i++) h[i]=(HANDLE)_beginthreadex(0,0,t,0,0,0); WaitForMultipleObjects(nt,h,TRUE,INFINITE); printf("raw read %d threads: %zu files %llu ms\n",nt,n,GetTickCount64()-s); return 0; }
