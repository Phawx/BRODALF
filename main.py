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
for case in ("buffered","4KB pieces small files","writethrough","uncompressed file"):
    d=Drive("Cmp",fs="ntfs",mb=2000); f=d.root+"BR"; os.mkdir(f); print("==",case,"compress",comp(f,True),info(d.root))
    try:
        for i in range(8):
            p=f+"\\f%d"%i
            if case=="4KB pieces small files":
                os.mkdir(p); r="ok"
                for j in range(3000):
                    try: open(p+"\\%d"%j,"wb").write(rnd[j*8192:j*8192+40000])
                    except OSError as e: r=str(e); break
                sz=sum(size(p+"\\%d"%j) for j in range(100))/100
            elif case=="uncompressed file":
                open(p,"wb").close(); comp(p,False); r=write(p,300) if False else None
                h=k.CreateFileW(p,0xC0000000,7,None,3,0,None); buf=ctypes.create_string_buffer(rnd[:4*MB]); n=W.DWORD(); k.WriteFile.argtypes=[ctypes.c_void_p,ctypes.c_void_p,W.DWORD,ctypes.c_void_p,ctypes.c_void_p]
                r=[bool(k.WriteFile(h,buf,4*MB,ctypes.byref(n),None)) for _ in range(75)].count(True); k.FlushFileBuffers(h); k.CloseHandle(h); sz=size(p)
            else: r=write(p,300,0x80000000 if case=="writethrough" else 0); sz=size(p)
            print(i,r,"on disk %.1f MB"%(sz/1e6),info(d.root),flush=True)
        volflush(d.root[0]); print("volume flushed",info(d.root))
        time.sleep(10); print("10 s later",info(d.root))
        os.remove(f+"\\f0") if case!="4KB pieces small files" else None; print("one removed",info(d.root))
        print(ps(f"fsutil fsinfo ntfsinfo {d.root[0]}:"))
        d.unplug(); d.plug(); print("replugged",info(d.root))
        for i in range(8,12):
            if case!="4KB pieces small files": print(i,write(f+"\\f%d"%i,300),info(d.root))
    finally: d.delete()
