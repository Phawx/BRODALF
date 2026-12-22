#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
static int dirty(const wchar_t *g){ HANDLE h=CreateFileW(g,FILE_TRAVERSE,7,NULL,OPEN_EXISTING,0,NULL); if(h==INVALID_HANDLE_VALUE) return -1; ULONG f=0; DWORD got; BOOL ok=DeviceIoControl(h,FSCTL_IS_VOLUME_DIRTY,NULL,0,&f,4,&got,NULL); CloseHandle(h); return ok?(int)f:-2; }
int wmain(int c, wchar_t **v)
{
    static char buf[1<<20];
    for (int i=1;i<c;i++){
        wchar_t g[100]; GetVolumeNameForVolumeMountPointW(v[i],g,100); g[wcslen(g)-1]=0;
        printf("=== %ls start %d\n",v[i],dirty(g)); int last=dirty(g); DWORD t0=GetTickCount();
        for(int k=0;k<200;k++){
            wchar_t p[200],q[200]; swprintf(p,200,L"%lsf%d.tmp",v[i],k); swprintf(q,200,L"%lsf%d.txt",v[i],k);
            HANDLE h=CreateFileW(p,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL); DWORD w; int d1=dirty(g);
            WriteFile(h,buf,k%7?50000:sizeof buf,&w,NULL); int d2=dirty(g); if(k%3) FlushFileBuffers(h); int d3=dirty(g); CloseHandle(h); int d4=dirty(g); MoveFileExW(p,q,MOVEFILE_WRITE_THROUGH); int d5=dirty(g);
            if(d1!=last||d2!=last||d3!=last||d4!=last||d5!=last){ printf("  file %d t%lu: %d %d %d %d %d\n",k,GetTickCount()-t0,d1,d2,d3,d4,d5); last=d5; }
        }
        for(int k=0;k<100;k++){ int d=dirty(g); if(d!=last){printf("  idle %d ms: %d\n",k*100,d); last=d;} Sleep(100);}        printf("  end %d\n",dirty(g));
    }
}
