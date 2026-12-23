#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PAGES 25600u /* 100 MB */
enum { N = 4096 };
static unsigned pg[N]; static wchar_t path[300]; static BYTE *data;
static int mode, nthreads; static LONG next;
static double now(void){LARGE_INTEGER a,f;QueryPerformanceCounter(&a);QueryPerformanceFrequency(&f);return (double)a.QuadPart/f.QuadPart;}
static HANDLE op(DWORD fl){HANDLE h=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,7,0,OPEN_ALWAYS,fl,0);if(h==INVALID_HANDLE_VALUE){printf("open %lu\n",GetLastError());exit(1);}return h;}
static void put(HANDLE h,int i){OVERLAPPED o;memset(&o,0,sizeof o);ULONGLONG at=(ULONGLONG)pg[i]*4096;o.Offset=(DWORD)at;o.OffsetHigh=(DWORD)(at>>32);DWORD n;if(!WriteFile(h,data+(size_t)i*4096,4096,&n,&o)||n!=4096){printf("write %lu\n",GetLastError());exit(1);}}
static DWORD WINAPI th(void*p){(void)p;HANDLE h=op(mode==1?FILE_FLAG_WRITE_THROUGH:FILE_FLAG_NO_BUFFERING|(mode==3?FILE_FLAG_WRITE_THROUGH:0));for(;;){LONG i=InterlockedIncrement(&next)-1;if(i>=N)break;put(h,i);}CloseHandle(h);return 0;}
int wmain(int c,wchar_t**v){
  swprintf(path,300,L"%ls\\fold.bin",c>1?v[1]:L".");
  data=VirtualAlloc(0,N*4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
  HANDLE h=op(0);BYTE*z=VirtualAlloc(0,1<<20,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);memset(z,7,1<<20);DWORD n;
  for(unsigned i=0;i<PAGES/256;i++)WriteFile(h,z,1<<20,&n,0);FlushFileBuffers(h);
  static const char*nm[]={"cached, then flush","write-through","no buffering","no buffering+write-through","cached, volume flush first"};
  int plan[][2]={{0,1},{1,4},{1,16},{1,32},{2,16},{2,32},{3,16},{0,1},{1,8},{1,16},{2,16},{0,1}};
  for(int k=0;k<(int)(sizeof plan/sizeof*plan);k++){
    for(int i=0;i<N;i++){pg[i]=(unsigned)(((ULONGLONG)i*PAGES)/N)+(rand()%6)%6;} for(size_t i=0;i<(size_t)N*4096;i+=64)data[i]=(BYTE)rand();
    mode=plan[k][0];nthreads=plan[k][1];next=0;double t=now();
    if(mode==0){for(int i=0;i<N;i++)put(h,i);}else{HANDLE t2[64];for(int i=0;i<nthreads;i++)t2[i]=CreateThread(0,0,th,0,0,0);WaitForMultipleObjects(nthreads,t2,1,INFINITE);}
    double w=now();if(!FlushFileBuffers(h))printf("flush %lu\n",GetLastError());double e=now();
    BYTE b[4096];int bad=0;for(int i=N-1;i>=0;i-=7){OVERLAPPED o;memset(&o,0,sizeof o);o.Offset=pg[i]*4096;ReadFile(h,b,4096,&n,&o);if(i==N-1||pg[i]!=pg[i+1])bad+=memcmp(b,data+(size_t)i*4096,4096)!=0;}
    printf("%-28s %2d threads: write %6.2f s, flush %6.2f s, all %6.2f s  bad %d\n",nm[mode],nthreads,w-t,e-w,e-t,bad);fflush(stdout);}
  return 0;}
