/* probe DIR BIGFILE: until a file DIR\stop is there: every 20 ms a read of 64 KB at random from BIGFILE past the cache, and every 5th time a file of 16 KB made, written through and deleted. Latencies. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static double now(void){ LARGE_INTEGER a,b; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&b); return 1000.0*a.QuadPart/b.QuadPart; }
static int cmp(const void*a,const void*b){ double x=*(double*)a,y=*(double*)b; return x<y?-1:x>y; }
static void say(const char*w,double*v,int n){ if(!n) return; qsort(v,n,8,cmp); double s=0; for(int i=0;i<n;i++) s+=v[i]; printf("%s n=%d avg %.1f median %.1f p95 %.1f max %.0f ms; ",w,n,s/n,v[n/2],v[n*95/100],v[n-1]); }
int main(int c,char**a){ static double r[200000],w[200000],s[200000]; int nr=0,nw=0,ns=0; char p[300],st[300]; sprintf(p,"%s\\probe.tmp",a[1]); sprintf(st,"%s\\stop",a[1]); void*b=VirtualAlloc(0,65536,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 HANDLE h=CreateFileA(a[2],GENERIC_READ,7,0,3,FILE_FLAG_NO_BUFFERING,0); LARGE_INTEGER z; GetFileSizeEx(h,&z); DWORD k; unsigned x=12345; double t0=now();
 while(GetFileAttributesA(st)==INVALID_FILE_ATTRIBUTES && now()-t0<180000){ x=x*1103515245u+12345u; LARGE_INTEGER at; at.QuadPart=(LONGLONG)((x>>4)%(unsigned)(z.QuadPart/65536))*65536; double t=now(); SetFilePointerEx(h,at,0,0); ReadFile(h,b,65536,&k,0); r[nr++]=now()-t;
  if(nr%5==0){ t=now(); HANDLE f=CreateFileA(p,GENERIC_WRITE,7,0,2,FILE_FLAG_WRITE_THROUGH,0); WriteFile(f,b,16384,&k,0); CloseHandle(f); DeleteFileA(p); w[nw++]=now()-t; }
  t=now(); volatile unsigned q=0; for(int i=0;i<3000000;i++) q+=i; s[ns++]=now()-t; Sleep(20); }
 say("read",r,nr); say("write",w,nw); say("cpu work",s,ns); puts(""); DeleteFileA(st); return 0; }
