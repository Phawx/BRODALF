from util import *
S="C:\\work\\Photos"; DB="C:\\work\\my.brodalf"
def mnt():
    for i in range(5): w(f"{S}\\p{i}.jpg",f"photo {i}")
    m=Drive("Archive",mb=900)
    for i in range(30): w(m.root+f"y{i}\\old{i}.jpg",f"old photo {i}")
    l=m.letters[0]; os.makedirs(S+"\\Archive"); diskpart([f"select volume {l}",f"assign mount={S}\\Archive"]); diskpart([f"select volume {l}",f"remove letter={l}"]); print(os.listdir(S+"\\Archive")[:5])
    cli("new",DB,S); r=cli("scan",DB); a=Drive("One",mb=900); b=Drive("Two",mb=900); cli("drive",DB,a.root,"One"); cli("drive",DB,b.root,"Two"); cli("backup",DB,a.root); cli("backup",DB,b.root); cli("check",DB,a.root); cli("check",DB,b.root); cli("need",DB); cli("status",DB)
    print("files in the mounted folder:",len(tree(S+"\\Archive"))); 
    print("held one:",len([v for v in tree(a.root).values() if isinstance(v,tuple) and v[0]>0]))
    for t in (S+"\\Archive",S+"\\Archive\\"): cli("add",DB,t); cli("drive",DB,t,"X"+str(len(t)))
    app=App(DB,7); app.shot("mount-green"); app.close()
step("data disk mounted in a folder of the root",mnt)
def dep():
    v=ctypes.WinDLL("virtdisk"); b=Drive("Dep",mb=900); n=int(ps(f"(Get-Partition -DriveLetter {b.letters[0]}).DiskNumber").strip()); k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p
    for path in (f"\\\\.\\PhysicalDrive{n}",f"\\\\.\\{b.letters[0]}:"):
        for acc in (0,0x80000000):
            h=ctypes.c_void_p(k.CreateFileW(path,acc,3,None,3,0,None))
            for fl in (0,1,2,3):
                for ver in (1,2):
                    buf=(ctypes.c_ulonglong*2048)(); ctypes.cast(buf,ctypes.POINTER(ctypes.c_ulong))[0]=ver; used=ctypes.c_ulong(0)
                    r=v.GetStorageDependencyInformation(h,fl,ctypes.c_ulong(16384),ctypes.byref(buf),ctypes.byref(used)); e=ctypes.cast(buf,ctypes.POINTER(ctypes.c_ulong))[1]; print(path,hex(acc),"flags",fl,"ver",ver,"->",r,"entries",e)
            k.CloseHandle(h)
step("dep",dep)
def lim():
    w("C:\\lim\\p.py",'''import ctypes
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p
import getpass; print("user",getpass.getuser(),"admin",ctypes.windll.shell32.IsUserAnAdmin())
for l in "C%s":
  for a,n in ((0,"0"),(0x20,"FILE_TRAVERSE"),(1,"READ_DATA"),(0x80000000,"GENERIC_READ")):
    h=ctypes.c_void_p(k.CreateFileW("\\\\\\\\.\\\\"+l+":",a,7,None,3,0,None))
    if h.value==ctypes.c_void_p(-1).value: print(l,n,"open fails",ctypes.get_last_error()); continue
    f=ctypes.c_ulong(0);g=ctypes.c_ulong(0); ok=k.DeviceIoControl(h,0x90078,None,0,ctypes.byref(f),4,ctypes.byref(g),None); print(l,n,"ok",ok,"err",ctypes.get_last_error(),"flags",f.value)
''' % _l()); w("C:\\lim\\r.cmd",f'@"{sys.executable}" C:\\lim\\p.py > C:\\lim\\o.txt 2>&1\r\n')
    print(ps("net user lim Passw0rd!x9 /add; icacls C:\\lim /grant 'lim:(OI)(CI)F'; secedit /export /cfg C:\\lim\\s.inf | Out-Null; (Get-Content C:\\lim\\s.inf) -replace 'SeBatchLogonRight = ','SeBatchLogonRight = lim,' | Set-Content C:\\lim\\s.inf; secedit /configure /db C:\\lim\\s.sdb /cfg C:\\lim\\s.inf /areas USER_RIGHTS | Select -Last 2"))
    for c in (["schtasks","/create","/tn","lim","/tr","C:\\lim\\r.cmd","/sc","once","/st","23:59","/ru","lim","/rp","Passw0rd!x9","/f"],["schtasks","/run","/tn","lim"]): r=subprocess.run(c,capture_output=True,text=True); print(r.stdout,r.stderr)
    time.sleep(8); print(open("C:\\lim\\o.txt").read())
def _l():
    global fx; fx=Drive("Lim",fs="exfat",mb=900); return fx.letters[0]
step("limited",lim)
