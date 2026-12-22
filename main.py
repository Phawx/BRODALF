from util import *
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p
def go(fs):
    d=Drive("R"+fs,fs=fs,mb=2000); N=3000
    for name,flag in (("written through",8),("plain",0),("written through again",8),("plain again",0)):
        b=d.root+name.replace(" ","_"); os.makedirs(b)
        t=time.time()
        for i in range(N):
            with open(f"{b}\\f{i}.txt.tmp","wb") as f: f.write(b"x"*500)
        a=time.time()-t; t=time.time()
        for i in range(N):
            if not k.MoveFileExW(f"{b}\\f{i}.txt.tmp",f"{b}\\f{i}.txt",flag): print("fail",ctypes.get_last_error()); break
        c=time.time()-t; g=ps(f"(Get-Volume -DriveLetter {d.letters[0]}).UniqueId").strip(); t=time.time()
        h=ctypes.c_void_p(k.CreateFileW(g,2,7,None,3,0x02000000,None)); ok=k.FlushFileBuffers(h); e=ctypes.get_last_error(); k.CloseHandle(h)
        print(f"### {fs} {name}: write {N} files {a:.2f}s, rename them {c:.2f}s, flush the volume {time.time()-t:.2f}s ok={ok} err={0 if ok else e}")
for fs in ("exfat","fat32","ntfs"): step(fs,lambda:go(fs))
