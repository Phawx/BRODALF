/* raw SRC DST THREADS FLAGS [GROUP]: the least a copy of a folder of files can take.
 * SRC is read into memory first unless flag r (then read as it goes).
 * t temp name then rename through the handle; p size set at creation; g the group's handles kept, flushed: 
 *   v volume through its top folder; l each NO_SYNC; d each DATA_ONLY; f full flush of the last after names
 * a set times; F whole-volume flush at the end; 1: files share one folder order per thread (runs of 8 else) */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <winioctl.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
typedef struct { wchar_t *rel; DWORD size; char *data; HANDLE h; wchar_t *to; } F;
static F *v; static size_t n, cap; static const wchar_t *src, *dst; static char flags[64]; static size_t group=4096;
static wchar_t *join(const wchar_t *a,const wchar_t *b){ wchar_t *r=malloc((wcslen(a)+wcslen(b)+2)*2); wcscpy(r,a); if(*b){ wcscat(r,L"\\"); wcscat(r,b);} return r; }
static void walk(const wchar_t *rel){ wchar_t *p=join(src,rel),*q=join(p,L"*"); WIN32_FIND_DATAW d; HANDLE h=FindFirstFileExW(q,FindExInfoBasic,&d,0,0,2); free(q);
 q=join(dst,rel); CreateDirectoryW(q,0); free(q); free(p); if(h==INVALID_HANDLE_VALUE) return;
 do{ if(!wcscmp(d.cFileName,L".")||!wcscmp(d.cFileName,L"..")) continue; wchar_t *r=*rel?join(rel,d.cFileName):_wcsdup(d.cFileName);
  if(d.dwFileAttributes&16){ walk(r); free(r);} else { if(n==cap){cap=cap?cap*2:4096; v=realloc(v,cap*sizeof*v);} memset(&v[n],0,sizeof v[n]); v[n].rel=r; v[n].size=d.nFileSizeLow; v[n].h=0; n++; } }while(FindNextFileW(h,&d)); FindClose(h); }
static int has(char c){ return strchr(flags,c)!=NULL; }
typedef LONG (WINAPI *fl)(HANDLE,ULONG,PVOID,ULONG,void*); static fl flushex;
static volatile LONG next_; static size_t from_,to_;
static void rd(F*f){ wchar_t *p=join(src,f->rel); HANDLE h=CreateFileW(p,GENERIC_READ,7,0,3,FILE_FLAG_SEQUENTIAL_SCAN,0); DWORD k; f->data=malloc(f->size+1); if(h!=INVALID_HANDLE_VALUE){ ReadFile(h,f->data,f->size,&k,0); CloseHandle(h);} else printf("read %lu\n",GetLastError()); free(p); }
static void wr(F*f){
 if(!f->data) rd(f);
 wchar_t *p=join(dst,f->rel),*t=p; if(has('t')){ t=malloc((wcslen(p)+16)*2); wcscpy(t,p); if(has('s')){ wchar_t*q=wcsrchr(t,L'\\'); swprintf(q+1,14,L"%08X.TMP",(unsigned)(f-v)); } else if(has('m')){ wchar_t*q=wcsrchr(t,L'\\'); swprintf(q+1,16,L"%06X.brodalf",(unsigned)(f-v)); } else wcscat(t,L".brodalf-tmp"); }
 HANDLE h=CreateFileW(t,GENERIC_WRITE|DELETE|FILE_READ_ATTRIBUTES,7,0,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,0); DWORD k;
 if(h==INVALID_HANDLE_VALUE){ printf("create %lu\n",GetLastError()); exit(1);} 
 if(has('p')&&f->size){ FILE_ALLOCATION_INFO a; a.AllocationSize.QuadPart=f->size; SetFileInformationByHandle(h,FileAllocationInfo,&a,sizeof a); }
 if(has('e')&&f->size){ FILE_END_OF_FILE_INFO a; a.EndOfFile.QuadPart=f->size; SetFileInformationByHandle(h,FileEndOfFileInfo,&a,sizeof a); }
 if(!WriteFile(h,f->data,f->size,&k,0)) printf("write %lu\n",GetLastError());
 if(has('a')){ FILETIME m={0x12345678,0x01D00000}; SetFileTime(h,0,0,&m); }
 free(f->data); f->data=0; if(t!=p) free(t);
 if(has('g')){ f->h=h; f->to=p; } else { CloseHandle(h); free(p);} }
static unsigned __stdcall wt(void*a){ for(;;){ size_t i=from_+(size_t)InterlockedExchangeAdd(&next_,8); if(i>=to_) break; for(size_t k=i;k<i+8&&k<to_;k++) wr(&v[k]); } return 0; }
static unsigned __stdcall lt(void*a){ ULONG fg=has('l')?2:1; struct{void*a;ULONG_PTR b;}io; for(;;){ size_t i=from_+(size_t)InterlockedExchangeAdd(&next_,4); if(i>=to_) break; for(size_t k=i;k<i+4&&k<to_;k++){ LONG s=flushex(v[k].h,fg,0,0,&io); if(s<0) printf("flush %lx\n",s);} } return 0; }
static unsigned __stdcall rt(void*a){ for(;;){ size_t i=from_+(size_t)InterlockedExchangeAdd(&next_,8); if(i>=to_) break; for(size_t k=i;k<i+8&&k<to_;k++) rd(&v[k]); } return 0; }
static void crew(unsigned (__stdcall*fn)(void*),int t){ HANDLE h[64]; next_=0; for(int i=0;i<t;i++) h[i]=(HANDLE)_beginthreadex(0,0,fn,0,0,0); WaitForMultipleObjects(t,h,TRUE,INFINITE); for(int i=0;i<t;i++) CloseHandle(h[i]); }
static double now(void){ LARGE_INTEGER a,b; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&b); return 1000.0*a.QuadPart/b.QuadPart; }
static HANDLE vol; static wchar_t top[8];
static void io(LONGLONG*w,LONGLONG*b){ DISK_PERFORMANCE p; DWORD k; *w=*b=0; if(DeviceIoControl(vol,IOCTL_DISK_PERFORMANCE,0,0,&p,sizeof p,&k,0)){*w=p.WriteCount;*b=p.BytesWritten.QuadPart;} }
static void flushtop(void){ HANDLE h=CreateFileW(top,FILE_ADD_SUBDIRECTORY,7,0,3,FILE_FLAG_BACKUP_SEMANTICS,0); if(!FlushFileBuffers(h)) printf("top %lu\n",GetLastError()); CloseHandle(h); }
static volatile LONG stopbg; static void flushtop(void); static unsigned __stdcall bg(void*a){ LONG was=0; while(!stopbg){ if(next_-was>=512){ was=next_; flushtop(); } else Sleep(2);} return 0; }
static void ren(F*f){ size_t l=wcslen(f->to); FILE_RENAME_INFO*r=calloc(1,sizeof*r+l*2+2); r->FileNameLength=(DWORD)l*2; wcscpy(r->FileName,f->to); if(!SetFileInformationByHandle(f->h,FileRenameInfo,r,(DWORD)(sizeof*r+l*2))) printf("ren %lu\n",GetLastError()); free(r); }
static unsigned __stdcall nt(void*a){ for(;;){ size_t i=from_+(size_t)InterlockedExchangeAdd(&next_,50); if(i>=to_) break; for(size_t k=i;k<i+50&&k<to_;k++) ren(&v[k]); } return 0; }
int wmain(int c,wchar_t**a){ src=a[1]; dst=a[2]; int t=_wtoi(a[3]); wcstombs(flags,a[4],60); if(c>5) group=_wtoi(a[5]);
 flushex=(fl)(void(*)(void))GetProcAddress(GetModuleHandleW(L"ntdll"),"NtFlushBuffersFileEx");
 double t0; wchar_t vn[8]={L'\\',L'\\',L'.',L'\\',dst[0],L':',0}; top[0]=dst[0]; top[1]=L':'; top[2]=L'\\'; top[3]=0;
 vol=CreateFileW(vn,GENERIC_READ,3,0,3,0,0); walk(L""); if(!has('r')){ from_=0;to_=n; crew(rt,8);} 
 flushtop(); LONGLONG w0,b0,w1,b1; io(&w0,&b0); t0=now(); double tw=0,tv=0,tl=0,tn=0,tf=0,x;
 if(!has('g')){ from_=0;to_=n; crew(wt,t); tw=now()-t0; }
 else for(from_=0;from_<n;from_=to_){ to_=from_+group<n?from_+group:n; x=now(); HANDLE hb=0; if(has('b')){stopbg=0; next_=0; hb=(HANDLE)_beginthreadex(0,0,bg,0,0,0);} crew(wt,t); if(hb){stopbg=1; WaitForSingleObject(hb,INFINITE); CloseHandle(hb);} tw+=now()-x; x=now(); if(has('v')) flushtop(); tv+=now()-x; x=now();
  if(has('l')||has('d')) crew(lt,8); tl+=now()-x; x=now(); if(has('f')) FlushFileBuffers(v[to_-1].h); tl+=now()-x; x=now(); if(has('N')) crew(nt,8); else if(has('n')) crew(nt,3); else if(has('t')) for(size_t i=from_;i<to_;i++) ren(&v[i]); tn+=now()-x; x=now(); if(has('f')) FlushFileBuffers(v[to_-1].h); for(size_t i=from_;i<to_;i++){CloseHandle(v[i].h); free(v[i].to);} tf+=now()-x; }
 double e=now()-t0; if(has('F')) flushtop(); double e2=now()-t0; io(&w1,&b1);
 printf("raw t=%-2d %-9s g=%-5zu %6zu files %7.0f ms (with flush %7.0f) write %6.0f vol %6.0f each %6.0f names %6.0f last %5.0f | %lld writes, %.0f MB\n",t,flags,group,n,e,e2,tw,tv,tl,tn,tf,w1-w0,(b1-b0)/1048576.0); return 0; }
