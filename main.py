import ctypes, os, struct, time, shutil, traceback
from ctypes import wintypes as W
from concurrent.futures import ThreadPoolExecutor
from lab import *
k=ctypes.WinDLL("kernel32",use_last_error=True); nt=ctypes.WinDLL("ntdll")
k.CreateFileW.restype=ctypes.c_void_p; k.CreateFileW.argtypes=[W.LPCWSTR,W.DWORD,W.DWORD,ctypes.c_void_p,W.DWORD,W.DWORD,ctypes.c_void_p]
k.CloseHandle.argtypes=[ctypes.c_void_p]; k.FlushFileBuffers.argtypes=[ctypes.c_void_p]
k.WriteFile.argtypes=[ctypes.c_void_p,ctypes.c_char_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
k.SetFileInformationByHandle.argtypes=[ctypes.c_void_p,ctypes.c_int,ctypes.c_void_p,W.DWORD]
k.DeviceIoControl.argtypes=[ctypes.c_void_p,W.DWORD,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
nt.NtFlushBuffersFileEx.argtypes=[ctypes.c_void_p,W.ULONG,ctypes.c_void_p,W.ULONG,ctypes.c_void_p]; nt.NtFlushBuffersFileEx.restype=ctypes.c_uint32
BAD=ctypes.c_void_p(-1).value
def op(p,acc,share,disp,fl):
    h=k.CreateFileW(p,acc,share,None,disp,fl,None)
    if h==BAD: raise ctypes.WinError(ctypes.get_last_error())
    return h
def perf(l):
    h=op("\\\\.\\"+l+":",0,3,3,0); b=ctypes.create_string_buffer(256); n=W.DWORD()
    ok=k.DeviceIoControl(h,0x70020,None,0,b,256,ctypes.byref(n),None); k.CloseHandle(h)
    if not ok: raise ctypes.WinError(ctypes.get_last_error())
    _,bw,_,wt,_=struct.unpack_from("<5q",b.raw,0); _,wc=struct.unpack_from("<2I",b.raw,40); return time.time(),wc,bw
def light(h,flags=2):
    io=(ctypes.c_ulonglong*2)(); r=nt.NtFlushBuffersFileEx(h,flags,None,0,io)
    if r: raise OSError(hex(r))
def full(h):
    if not k.FlushFileBuffers(h): raise ctypes.WinError(ctypes.get_last_error())
def rename(h,to):
    n=to.encode("utf-16-le"); b=struct.pack("<I4xQI",0,0,len(n))+n+b"\0\0"
    if not k.SetFileInformationByHandle(h,3,b,len(b)): raise ctypes.WinError(ctypes.get_last_error())
def way(root,l,name,w,n,size):
    d=root+name; os.makedirs(d); buf=os.urandom(size); hs=[]; to=[]; s=[("write",perf(l))]
    for i in range(n):
        sub=f"{d}\\d{i//100}"
        if i%100==0: os.mkdir(sub)
        p=f"{sub}\\f{i}.brodalf-tmp"; h=op(p,0xC0010000,7,1,0x80); g=W.DWORD(); k.WriteFile(h,buf,size,ctypes.byref(g),None); hs.append(h); to.append(f"{sub}\\f{i}")
    rh=op(root,4|0x80,7,3,0x02000000)
    def mark(x): s.append((x,perf(l)))
    with ThreadPoolExecutor(8) as ex:
        mark("rootflush")
        if "root" in w: full(rh)
        mark("perfile")
        if "light" in w: list(ex.map(light,hs))
        if "dataonly" in w: list(ex.map(lambda h:light(h,3),hs))
        mark("full")
        full(hs[-1])
        mark("rename")
        for h,t in zip(hs,to): rename(h,t)
        mark("full2"); full(hs[-1]); mark("rootagain"); full(rh)
        mark("end")
    for h in hs: k.CloseHandle(h)
    k.CloseHandle(rh)
    print(f"{l} {name:14} {n}x{size}",f"total {s[-2][1][0]-s[1][1][0]:.2f} s |"," | ".join(f"{a[0]} {b[1][0]-a[1][0]:.2f}s {b[1][1]-a[1][1]}w {(b[1][2]-a[1][2])/1048576:.1f}MB" for a,b in zip(s,s[1:])),flush=True)
WAYS=[["light"],["root","light"],["dataonly"],["root"],["root","dataonly"]]
def go(root,rounds,n,size,ways=WAYS):
    for r in range(rounds):
        for w in ways:
            try: way(root,root[0],"_".join(w)+str(r),w,n,size)
            except Exception: traceback.print_exc(file=sys.stdout)
d=Drive("S",fs="ntfs",mb=2500); b=os.urandom(1<<20)
with open(d.root+"fill","wb") as f:
    for i in range(2300): f.write(b)
os.remove(d.root+"fill")
go(d.root,2,4096,8192); go(d.root,1,256,8192); go(d.root,1,4096,60000,WAYS[:2])
os.makedirs("C:\\zz",exist_ok=True)
# on C: the root of the volume, files in it
go("C:\\",2,4096,8192)
print(ps("icacls C:\\"))
