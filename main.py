from util import *
import threading
S="C:\\work\\Docs"; DB="C:\\work\\my.brodalf"
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p
def op(p, share=0, access=0x80000000, flags=0):
    h=k.CreateFileW(p,access,share,None,3,flags,None); return ctypes.c_void_p(h)
def close(h): k.CloseHandle(h)
def mk():
    for i in range(60): w(f"{S}\\f{i:02}.txt",f"file {i} "*(i+1))
    w(S+"\\mail\\outlook.pst",os.urandom(3000000)); w(S+"\\mail\\shared.db",os.urandom(1000000))
    cli("new",DB,S); cli("scan",DB)
    global a,b; a=Drive("Alpha",mb=1500); b=Drive("Beta",fs="exfat",mb=2500)
    for d,n in ((a,"Alpha disk"),(b,"Beta disk")): cli("drive",DB,d.root,n)
step("setup",mk)
def probe(l):
    for path in (f"\\\\.\\{l}:", ps(f"(Get-Volume -DriveLetter {l}).UniqueId").strip().rstrip("\\"), f"{l}:\\"):
        for acc,nm in ((0,"0"),(0x80,"FILE_READ_ATTRIBUTES"),(0x100080,"RA|SYNCHRONIZE"),(0x20000,"READ_CONTROL"),(0x20,"FILE_TRAVERSE"),(0x80000000,"GENERIC_READ"),(1,"FILE_READ_DATA")):
            h=op(path,7,acc,0x02000000)
            if h.value==ctypes.c_void_p(-1).value: print(f"  {path} {nm}: open fails {ctypes.get_last_error()}"); continue
            fl=ctypes.c_ulong(0); got=ctypes.c_ulong(0)
            ok=k.DeviceIoControl(h,0x90078,None,0,ctypes.byref(fl),4,ctypes.byref(got),None); e=ctypes.get_last_error()
            print(f"  {path} {nm}: ok={ok} err={0 if ok else e} flags={fl.value} got={got.value}"); close(h)
def dirty():
    cli("backup",DB,a.root); cli("backup",DB,b.root)
    c=Drive("Fat",fs="fat32",mb=1500); cli("drive",DB,c.root,"Fat stick"); cli("backup",DB,c.root)
    for d in (a,b,c):
        l=d.letters[0]; print(ps(f"fsutil dirty set {l}:; fsutil dirty query {l}:")); probe(l)
        for r,ds,fs in os.walk(d.root+"BRODALF"):
            if "Docs" in ds: w(r+"\\Docs\\f00.txt.brodalf-tmp","half written"*100); print("tmp in",r)
        cli("status",DB); cli("leftovers",DB,d.root); cli("leftovers",DB,d.root,"--remove"); 
        w(S+f"\\n{l}.txt","new"+l); cli("scan",DB); cli("backup",DB,d.root); print(ps(f"fsutil dirty query {l}:"))
        print(ps(f"Get-ChildItem {d.root}BRODALF -Recurse -Filter *.brodalf-tmp | select FullName"))
    app=App(DB,6); app.shot("dirty-app"); app.close()
step("dirty bit",dirty)
def yank():
    big="C:\\work\\Big"; os.makedirs(big)
    for i in range(12): w(f"{big}\\b{i}.bin",os.urandom(1<<20)*60)
    d2="C:\\work\\v.brodalf"; cli("new",d2,big); cli("scan",d2)
    for fs in ("exfat","fat32","ntfs"):
        v=Drive("Van"+fs,fs=fs,mb=1500); cli("drive",d2,v.root,"Vanish "+fs)
        t=threading.Thread(target=lambda:cli("backup",d2,v.root)); t.start(); time.sleep(1.5)
        print(ps(f"Dismount-DiskImage -ImagePath '{v.vhd}' | Out-Null")); 
        t.join(); v._wait(False); v.plug(); print("after replug:",ps(f"fsutil dirty query {v.letters[0]}:")); cli("leftovers",d2,v.root); cli("backup",d2,v.root); held(v.root,big); cli("check",d2,v.root); cli("leftovers",d2,v.root); v.delete()
step("vanish",yank)
def shadow():
    h=op(S+"\\mail\\outlook.pst"); h2=op(S+"\\mail\\shared.db",3,0xC0000000)
    w(S+"\\new1.txt","n1"); cli("scan",DB); cli("at-risk",DB)
    cli("scan",DB,"--shadow-copy"); cli("backup",DB,a.root); cli("need",DB); held(a.root,S)
    close(h); 
    with open(S+"\\mail\\outlook.pst","r+b") as f: f.write(b"CHANGED")
    h=op(S+"\\mail\\outlook.pst"); cli("scan",DB); cli("backup",DB,a.root); cli("need",DB); cli("versions",DB,"Docs","mail/outlook.pst"); cli("scan",DB,"--shadow-copy"); cli("backup",DB,a.root,"--scan"); cli("versions",DB,"Docs","mail/outlook.pst")
    close(h); close(h2); held(a.root,S)
    print(ps("vssadmin list shadows; Get-ChildItem $env:TEMP, $env:LOCALAPPDATA\\BRODALF -Recurse | select FullName"))
step("locked + shadow",shadow)
def same():
    d="C:\\work\\s.brodalf"; cli("new",d,S); cli("scan",d)
    os.makedirs("C:\\fold"); print(ps("subst R: C:\\fold")); cli("drive",d,"R:\\","Subst place"); cli("backup",d,"R:\\"); cli("sets",d); cli("need",d); cli("drives",d)
    os.makedirs("C:\\fold2"); cli("drive",d,"C:\\fold2","Plain folder"); 
    os.makedirs("C:\\shr2\\bk"); n=os.environ["COMPUTERNAME"]; print(ps("New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone; net use N: \\\\%s\\bk"%n))
    cli("drive",d,"N:\\bk","NAS copy"); cli("backup",d,"N:\\bk"); cli("sets",d); cli("need",d); cli("drives",d); cli("status",d)
    a2=S[:3]+"work\\s2.brodalf"; cli("new",a2,S); cli("scan",a2); cli("drive",a2,"\\\\localhost\\C$\\fold3x","adm"); os.makedirs("C:\\fold3"); cli("drive",a2,"\\\\localhost\\C$\\fold3","Admin share"); cli("backup",a2,"\\\\localhost\\C$\\fold3"); cli("sets",a2)
step("same disk by subst and own share",same)
def mount():
    os.makedirs("C:\\mnt"); m=Drive("Mnt",mb=1500); w(m.root+"data\\in mount.txt","im")
    print(diskpart([f"select volume {m.letters[0]}","assign mount=C:\\mnt"]))
    cli("drive",DB,"C:\\mnt","Mounted disk"); os.makedirs("C:\\mnt\\sub"); cli("drive",DB,"C:\\mnt\\sub","Mounted sub"); cli("backup",DB,"C:\\mnt\\sub"); cli("drives",DB)
    d="C:\\work\\m.brodalf"; cli("new",d,"C:\\mnt"); cli("new",d,"C:\\mnt\\data"); cli("scan",d)
    os.makedirs(S+"\\mounted"); print(diskpart([f"select volume {m.letters[0]}",f"assign mount={S}\\mounted"])); cli("scan",DB); cli("need",DB); cli("status",DB); held(a.root,S)
    app=App(DB,6); app.shot("mount-app"); app.close()
step("mount",mount)
