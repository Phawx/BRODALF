/* big SRC DST MODE QD BLOCK_KB: copy of the files of SRC; MODE b buffered read+write, n not buffered both (overlapped, QD), w not buffered write, buffered read; flushed at the end */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static double now(void){ LARGE_INTEGER a,b; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&b); return 1000.0*a.QuadPart/b.QuadPart; }
int main(int c,char**a){ char p[600],q[600]; WIN32_FIND_DATAA d; sprintf(p,"%s\\*",a[1]); int m=a[3][0]; int qd=atoi(a[4]); DWORD bl=atoi(a[5])*1024; CreateDirectoryA(a[2],0); double t0=now(); long long tot=0;
 HANDLE f=FindFirstFileA(p,&d); do{ if(d.dwFileAttributes&16) continue; sprintf(p,"%s\\%s",a[1],d.cFileName); sprintf(q,"%s\\%s",a[2],d.cFileName); LONGLONG sz=((LONGLONG)d.nFileSizeHigh<<32)|d.nFileSizeLow; tot+=sz;
  DWORD rf=(m=='n')?FILE_FLAG_NO_BUFFERING|FILE_FLAG_OVERLAPPED:FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OVERLAPPED, wf=(m!='b')?FILE_FLAG_NO_BUFFERING|FILE_FLAG_OVERLAPPED:FILE_FLAG_OVERLAPPED;
  HANDLE r=CreateFileA(p,GENERIC_READ,7,0,3,rf,0),w=CreateFileA(q,GENERIC_WRITE,7,0,2,wf,0); FILE_ALLOCATION_INFO al; al.AllocationSize.QuadPart=sz; SetFileInformationByHandle(w,FileAllocationInfo,&al,sizeof al); FILE_END_OF_FILE_INFO e; e.EndOfFile.QuadPart=sz; SetFileInformationByHandle(w,FileEndOfFileInfo,&e,sizeof e);
  OVERLAPPED ov[64]; char*buf[64]; int st[64]; DWORD len[64]; LONGLONG at=0; HANDLE ev[64]; for(int i=0;i<qd;i++){ buf[i]=VirtualAlloc(0,bl,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE); memset(&ov[i],0,sizeof ov[i]); ev[i]=ov[i].hEvent=CreateEventA(0,1,1,0); st[i]=0; }
  int live=0; for(int i=0;i<qd;i++){ if(at<sz){ ov[i].Offset=(DWORD)at; ov[i].OffsetHigh=(DWORD)(at>>32); at+=bl; st[i]=1; live++; ResetEvent(ev[i]); if(!ReadFile(r,buf[i],bl,0,&ov[i])&&GetLastError()!=ERROR_IO_PENDING) printf("r %lu\n",GetLastError()); } else ResetEvent(ev[i]); }
  while(live){ DWORD k=WaitForMultipleObjects(qd,ev,FALSE,INFINITE)-WAIT_OBJECT_0,n; if(st[k]==1){ if(!GetOverlappedResult(r,&ov[k],&n,TRUE)) printf("R %lu\n",GetLastError()); if(m!='b') n=(n+4095)&~4095u; st[k]=2; ResetEvent(ev[k]); if(!WriteFile(w,buf[k],n,0,&ov[k])&&GetLastError()!=ERROR_IO_PENDING) printf("w %lu\n",GetLastError()); }
   else { if(!GetOverlappedResult(w,&ov[k],&n,TRUE)) printf("W %lu\n",GetLastError()); if(at<sz){ ov[k].Offset=(DWORD)at; ov[k].OffsetHigh=(DWORD)(at>>32); at+=bl; st[k]=1; ResetEvent(ev[k]); if(!ReadFile(r,buf[k],bl,0,&ov[k])&&GetLastError()!=ERROR_IO_PENDING) printf("r %lu\n",GetLastError()); } else { live--; ResetEvent(ev[k]); } } }
  for(int i=0;i<qd;i++){ CloseHandle(ev[i]); VirtualFree(buf[i],0,MEM_RELEASE);} CloseHandle(r); FlushFileBuffers(w); CloseHandle(w); }while(FindNextFileA(f,&d)); double e=now()-t0; printf("big %c qd=%d block=%s KB: %.0f ms %.0f MB/s\n",m,qd,a[5],e,tot/1048576.0/(e/1000)); return 0; }
