from lab import *
import ctypes, random, struct, shutil
from ctypes import wintypes as W
k=ctypes.WinDLL("kernel32",use_last_error=True)
k.CreateFileW.restype=ctypes.c_void_p; k.CreateFileW.argtypes=[W.LPCWSTR,W.DWORD,W.DWORD,ctypes.c_void_p,W.DWORD,W.DWORD,ctypes.c_void_p]
k.DeviceIoControl.argtypes=[ctypes.c_void_p,W.DWORD,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
k.CloseHandle.argtypes=[ctypes.c_void_p]; k.FlushFileBuffers.argtypes=[ctypes.c_void_p]
def op(p,acc=0x80,fl=0x02000000): return k.CreateFileW(p,acc,7,None,3,fl,None)
def info(root):
    f=shutil.disk_usage(root).free
    h=op(root); b=ctypes.create_string_buffer(256); n=W.DWORD()
    ok=k.DeviceIoControl(h,0x00090064,None,0,b,256,ctypes.byref(n),None); k.CloseHandle(h)
    if not ok: return f"free {f/1e6:.0f} MB (volume data: error {ctypes.get_last_error()})"
    ser,sect,tot,fr,res,bs,bc=struct.unpack_from("<qqqqqII",b.raw,0)
    return f"free {f/1e6:.0f} MB | FreeClusters {fr*bc/1e6:.0f} MB, TotalReserved {res*bc/1e6:.0f} MB"
def comp(p,on):
    h=op(p,0xC0000000); v=W.USHORT(1 if on else 0); n=W.DWORD(); ok=k.DeviceIoControl(h,0x9C040,ctypes.byref(v),2,None,0,ctypes.byref(n),None); e=ctypes.get_last_error(); k.CloseHandle(h); return ok or e
def size(p):
    hi=W.DWORD(); lo=k.GetCompressedFileSizeW(p,ctypes.byref(hi)); return (hi.value<<32)+(lo&0xffffffff)
MB=1<<20; rnd=random.randbytes(64*MB)
def write(p,mb,flags=0,flush=True):
    h=k.CreateFileW(p,0xC0000000,7,None,2,flags,None); 
    if h in (None,ctypes.c_void_p(-1).value): return "create %d"%ctypes.get_last_error()
    buf=ctypes.create_string_buffer(rnd[:4*MB]+b"0"); n=W.DWORD(); k.WriteFile.argtypes=[ctypes.c_void_p,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
    r="ok"
    for i in range(mb//4):
        if not k.WriteFile(h,ctypes.cast(buf,ctypes.c_void_p),4*MB,ctypes.byref(n),None): r="write at %d MB: %d"%(i*4,ctypes.get_last_error()); break
    if flush and not k.FlushFileBuffers(h): r+=" flush %d"%ctypes.get_last_error()
    k.CloseHandle(h); return r
def volflush(l):
    h=op("\\\\.\\"+l+":",0xC0000000,0); r=k.FlushFileBuffers(h); k.CloseHandle(h); return r

INV=ctypes.c_void_p(-1).value
def drop(p):
    h=k.CreateFileW(p,0x80000000,7,None,3,0x20000000,None); k.CloseHandle(h) if h!=INV else print("drop",ctypes.get_last_error())
for case in ("drop after","small, drop after","compress after","compress after, drop","nobuffering"):
    d=Drive("Cmp",fs="ntfs",mb=2000); f=d.root+"BR"; os.mkdir(f); print("==",case,"compress",comp(f,True),info(d.root))
    try:
        for i in range(7):
            p=f+"\\f%d"%i; r=""
            if case.startswith("small"):
                os.mkdir(p)
                try:
                    for j in range(3000): open(p+"\\%d"%j,"wb").write(rnd[j*8192:j*8192+40000])
                except OSError as e: r=str(e)
                a=info(d.root); t=time.time()
                for j in os.listdir(p): drop(p+"\\"+j)
                print("   dropping took %.2f s; before %s"%(time.time()-t,a)); sz=0
            elif case.startswith("compress after"):
                open(p,"wb").close(); comp(p,False); h=k.CreateFileW(p,0xC0000000,7,None,3,0,None); buf=ctypes.create_string_buffer(rnd[:2*MB]+bytes(2*MB)); n=W.DWORD(); k.WriteFile.argtypes=[ctypes.c_void_p,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
                r=[bool(k.WriteFile(h,buf,4*MB,ctypes.byref(n),None)) for _ in range(75)].count(True); k.FlushFileBuffers(h); k.CloseHandle(h); a=info(d.root); t=time.time(); c=comp(p,True); print("   compressing took %.2f s: %s; before: %s"%(time.time()-t,c,a))
                if "drop" in case: print("   ",info(d.root)); drop(p)
                sz=size(p)
            elif case=="nobuffering":
                h=k.CreateFileW(p,0xC0000000,7,None,2,0x20000000,None); base=ctypes.create_string_buffer(4*MB+4096); ad=(ctypes.addressof(base)+4095)&~4095; ctypes.memmove(ad,rnd[:4*MB],4*MB); n=W.DWORD(); k.WriteFile.argtypes=[ctypes.c_void_p,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
                r=[bool(k.WriteFile(h,ctypes.c_void_p(ad),4*MB,ctypes.byref(n),None)) for _ in range(75)].count(True); k.CloseHandle(h); sz=size(p)
            else:
                t=time.time(); r=write(p,300); a=info(d.root); drop(p); print("   before drop",a,"%.1f s"%(time.time()-t)); sz=size(p)
            print(i,r,"on disk %.1f MB"%(sz/1e6),info(d.root),flush=True)
    finally: d.delete()
