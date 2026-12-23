#define WIN32_LEAN_AND_MEAN
#include "walk.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static double now(void){LARGE_INTEGER f,c;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&c);return (double)c.QuadPart/(double)f.QuadPart;}
typedef struct{USHORT l,m;const wchar_t*t;}US; typedef struct{ULONG l;HANDLE r;const US*n;ULONG a;void*s,*q;}OA; typedef struct{ULONG_PTR s,i;}IO;
typedef LONG(WINAPI*BN)(const OA*,IO*,void*,ULONG,int); typedef LONG(WINAPI*FA)(const OA*,void*); typedef LONG(WINAPI*OF)(HANDLE*,ACCESS_MASK,const OA*,IO*,ULONG,ULONG);typedef LONG(WINAPI*QI)(HANDLE,IO*,void*,ULONG,int);typedef LONG(WINAPI*CL)(HANDLE);
static BN bn;static FA fa;static OF of;static QI qi;static CL cl;
typedef struct{wchar_t*dir;size_t n;wchar_t**f;unsigned short*len;unsigned long long*id;}D; static D*ds;static size_t nd,nf;static const char*root;
static wchar_t*wd(const char*s){int n=MultiByteToWideChar(CP_UTF8,0,s,-1,0,0);wchar_t*w=malloc(n*2);MultiByteToWideChar(CP_UTF8,0,s,-1,w,n);return w;}
static int cb(void*c,bd_walk_folder*f){(void)c;ds=realloc(ds,(nd+1)*sizeof*ds);D*d=&ds[nd++];memset(d,0,sizeof*d);d->dir=bd_wide_path(f->path);d->f=malloc(f->n*sizeof*d->f+1);d->len=malloc(f->n*2+2);d->id=malloc(f->n*8+8);
 for(size_t i=0;i<f->n;i++)if(f->e[i].st.is_file){d->f[d->n]=wd(f->e[i].name);d->id[d->n]=f->e[i].id[0];d->len[d->n]=(unsigned short)(wcslen(d->f[d->n])*2);d->n++;nf++;}return 0;}
typedef struct{int way,id,of;size_t bad;LONG err;}T;
static void work(void*a){T*t=a;for(size_t i=t->id;i<nd;i+=t->of){D*d=&ds[i];if(!d->n)continue;HANDLE h=CreateFileW(d->dir,FILE_LIST_DIRECTORY|SYNCHRONIZE,7,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
 for(size_t k=0;k<d->n;k++){US u={d->len[k],d->len[k],d->f[k]};OA o={sizeof o,h,&u,0,0,0};IO io;unsigned char b[512];LONG r=-1;
  switch(t->way){case 0:r=bn(&o,&io,b,sizeof(LARGE_INTEGER)*7+16,68);break;case 1:r=fa(&o,b);break;case 2:r=bn(&o,&io,b,sizeof b,77);break;
   case 3:o.a=0x40;r=bn(&o,&io,b,sizeof(LARGE_INTEGER)*7+16,68);break;
   case 4:{HANDLE f;r=of(&f,FILE_READ_ATTRIBUTES,&o,&io,7,0x200000);if(r>=0){r=qi(f,&io,b,56,34);cl(f);}break;}
   case 5:{HANDLE f;US v={8,8,(wchar_t*)&d->id[k]};o.n=&v;r=of(&f,FILE_READ_ATTRIBUTES,&o,&io,7,0x200000|0x2000);if(r>=0){r=qi(f,&io,b,56,34);cl(f);}break;}
   case 6:{US v={8,8,(wchar_t*)&d->id[k]};o.n=&v;r=bn(&o,&io,b,sizeof(LARGE_INTEGER)*7+16,68);break;}
   case 7:{wchar_t p[1200];swprintf(p,1200,L"%ls\\%ls",d->dir,d->f[k]);WIN32_FILE_ATTRIBUTE_DATA x;r=GetFileAttributesExW(p,GetFileExInfoStandard,&x)?0:-1;break;}}
  if(r<0){t->bad++;t->err=r;}}
 CloseHandle(h);}}
int main(int c,char**v){(void)c;setvbuf(stdout,NULL,_IONBF,0);root=v[1];bd_walk_folders(root,NULL,cb,NULL);HMODULE m=GetModuleHandleA("ntdll.dll");
 bn=(BN)(void*)GetProcAddress(m,"NtQueryInformationByName");fa=(FA)(void*)GetProcAddress(m,"NtQueryFullAttributesFile");of=(OF)(void*)GetProcAddress(m,"NtOpenFile");qi=(QI)(void*)GetProcAddress(m,"NtQueryInformationFile");cl=(CL)(void*)GetProcAddress(m,"NtClose");
 static const char*n[]={"by name, FileStat (used)","NtQueryFullAttributesFile","by name, FileStatBasic","by name, any case","open, ask, close","open by ID, ask, close","by name with an ID","GetFileAttributesEx"};
 printf("%zu files, microseconds of wall time each\n%-28s",nf,"threads");for(int th=1;th<=8;th*=2)printf("%8d",th);printf("  refused\n");
 for(int way=0;way<8;way++){printf("%-28s",n[way]);size_t bad=0;LONG err=0;for(int th=1;th<=8;th*=2){double best=1e9;for(int r=0;r<3;r++){T t[8];bd_thread*h[8];memset(t,0,sizeof t);double x=now();for(int i=0;i<th;i++){t[i].way=way;t[i].id=i;t[i].of=th;h[i]=bd_thread_start(work,&t[i]);}bad=0;for(int i=0;i<th;i++){bd_thread_join(h[i]);bad+=t[i].bad;if(t[i].bad)err=t[i].err;}x=now()-x;if(x<best)best=x;}printf("%8.2f",best*1e6/nf);}printf("  %zu %lx\n",bad,err);}
 return 0;}
