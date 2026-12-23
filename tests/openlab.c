#define WIN32_LEAN_AND_MEAN
#include "walk.h"
#include <windows.h>
#include <winternl.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static double now(void){LARGE_INTEGER f,c;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&c);return (double)c.QuadPart/(double)f.QuadPart;}
static char *rel[20000]; static size_t nr; static const char *root;
static int cb(void*c,bd_walk_folder*f){(void)c;if(f->rel[0])rel[nr++]=_strdup(f->rel);return 0;}
typedef NTSTATUS (NTAPI *ntopen)(PHANDLE,ACCESS_MASK,OBJECT_ATTRIBUTES*,IO_STATUS_BLOCK*,ULONG,ULONG);
typedef struct{int way;int id,of;double open,list1,list2,close;size_t ent;}T;
static HANDLE hroot; static ntopen nto;
static void work(void*a){T*t=a;unsigned char*b=malloc(65536);for(size_t i=t->id;i<nr;i+=t->of){char p[2000];HANDLE h=INVALID_HANDLE_VALUE;double x=now();
 if(t->way<2){snprintf(p,sizeof p,"%s\\%s",root,rel[i]);wchar_t*w=bd_wide_path(p);h=CreateFileW(w,FILE_LIST_DIRECTORY|SYNCHRONIZE,7,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|(t->way==1?FILE_FLAG_OPEN_REPARSE_POINT:0),NULL);free(w);}
 else{wchar_t w[1000];int n=MultiByteToWideChar(CP_UTF8,0,rel[i],-1,w,1000)-1;for(int k=0;k<n;k++)if(w[k]=='/')w[k]='\\';UNICODE_STRING u={(USHORT)(n*2),(USHORT)(n*2),w};OBJECT_ATTRIBUTES o={sizeof o,hroot,&u,t->way>=3?0x40:0,0,0};IO_STATUS_BLOCK io;
  nto(&h,FILE_LIST_DIRECTORY|SYNCHRONIZE,&o,&io,7,0x20|0x1|(t->way==4?0x4000:0));}
 double y=now();t->open+=y-x;
 if(h==INVALID_HANDLE_VALUE||!h){printf("open failed %lu\n",GetLastError());continue;}
 GetFileInformationByHandleEx(h,FileIdExtdDirectoryInfo,b,65536);x=now();t->list1+=x-y;
 while(GetFileInformationByHandleEx(h,FileIdExtdDirectoryInfo,b,65536))t->ent++;
 y=now();t->list2+=y-x;CloseHandle(h);t->close+=now()-y;}}
int main(int c,char**v){(void)c;setvbuf(stdout,NULL,_IONBF,0);root=v[1];
 {wchar_t*w=bd_wide_path(root);wchar_t vol[60]=L"\\\\?\\C:";w[6]=0;wcscpy(vol,L"\\\\.\\");wcsncat(vol,w+4,2);HANDLE h=CreateFileW(vol,0,7,NULL,OPEN_EXISTING,0,NULL);printf("volume %ls %p err %lu\n",vol,h,GetLastError());STORAGE_PROPERTY_QUERY q={0};unsigned char d[1024]={0};DWORD got=0;q.PropertyId=StorageDeviceSeekPenaltyProperty;BOOL ok=DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof q,d,sizeof d,&got,NULL);printf("seek penalty ok %d err %lu got %lu val %d\n",ok,ok?0:GetLastError(),got,d[8]);
  memset(d,0,sizeof d);q.PropertyId=StorageDeviceTrimProperty;ok=DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof q,d,sizeof d,&got,NULL);printf("trim ok %d err %lu got %lu val %d\n",ok,ok?0:GetLastError(),got,d[8]);
  VOLUME_DISK_EXTENTS*x=(void*)d;ok=DeviceIoControl(h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,NULL,0,d,sizeof d,&got,NULL);printf("extents ok %d err %lu n %lu disk %lu\n",ok,ok?0:GetLastError(),x->NumberOfDiskExtents,x->Extents[0].DiskNumber);
  wchar_t pd[60];swprintf(pd,60,L"\\\\.\\PhysicalDrive%lu",x->Extents[0].DiskNumber);HANDLE g=CreateFileW(pd,0,7,NULL,OPEN_EXISTING,0,NULL);memset(d,0,sizeof d);q.PropertyId=StorageDeviceSeekPenaltyProperty;ok=DeviceIoControl(g,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof q,d,sizeof d,&got,NULL);printf("disk seek penalty ok %d err %lu val %d\n",ok,ok?0:GetLastError(),d[8]);
  memset(d,0,sizeof d);q.PropertyId=StorageDeviceProperty;ok=DeviceIoControl(g,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof q,d,sizeof d,&got,NULL);STORAGE_DEVICE_DESCRIPTOR*s=(void*)d;printf("bus %d vendor %s product %s\n",ok?s->BusType:-1,s->VendorIdOffset?(char*)d+s->VendorIdOffset:"",s->ProductIdOffset?(char*)d+s->ProductIdOffset:"");}
 bd_walk_folders(root,NULL,cb,NULL);nto=(ntopen)(void*)GetProcAddress(GetModuleHandleA("ntdll.dll"),"NtOpenFile");
 wchar_t*w=bd_wide_path(root);hroot=CreateFileW(w,FILE_LIST_DIRECTORY|SYNCHRONIZE,7,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
 static const char*n[]={"CreateFileW","CreateFileW +REPARSE_POINT","NtOpenFile from the top","NtOpenFile, no case","NtOpenFile backup intent"};
 printf("%zu folders; microseconds each\n%-28s %3s %7s %7s %7s %7s %8s\n",nr,"","thr","open","list 1","list 2","close","wall ms");
 for(int th=1;th<=8;th*=2)for(int way=0;way<5;way++){double best=1e9;T keep={0};for(int r=0;r<4;r++){T t[8];bd_thread*h[8];memset(t,0,sizeof t);double x=now();for(int i=0;i<th;i++){t[i].way=way;t[i].id=i;t[i].of=th;h[i]=bd_thread_start(work,&t[i]);}T s={0};for(int i=0;i<th;i++){bd_thread_join(h[i]);s.open+=t[i].open;s.list1+=t[i].list1;s.list2+=t[i].list2;s.close+=t[i].close;}x=now()-x;if(x<best){best=x;keep=s;}}
  double k=1e6/nr;printf("%-28s %3d %7.1f %7.1f %7.1f %7.1f %8.1f\n",n[way],th,keep.open*k,keep.list1*k,keep.list2*k,keep.close*k,best*1e3);}
 return 0;}
