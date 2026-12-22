from util import *
S="C:\\work\\Docs"; DB="C:\\work\\my.brodalf"
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p
def op(p, share=0, access=0x80000000, flags=0): return ctypes.c_void_p(k.CreateFileW(p,access,share,None,3,flags,None))
def mk():
    for i in range(20): w(f"{S}\\f{i:02}.txt",f"file {i} "*(i+1))
    cli("new",DB,S); cli("scan",DB)
    global b; b=Drive("Beta",fs="exfat",mb=2500); cli("drive",DB,b.root,"Beta disk"); cli("backup",DB,b.root,quiet=True)
step("setup",mk)
def dirtyrm():
    l=b.letters[0]; base=next(p for p in __import__("glob").glob(b.root+"BRODALF\\*") if os.path.isdir(p))
    w(base+"\\Docs\\f00.txt.brodalf-tmp","half"*100); w(base+"\\Docs\\new.txt.brodalf-tmp","half"*100)
    for n in ("f00","new"): os.utime(base+f"\\Docs\\{n}.txt.brodalf-tmp",(time.time()-9000,)*2)
    print(ps(f"fsutil dirty set {l}:; fsutil dirty query {l}:")); cli("leftovers",DB,b.root)
    w(S+"\\new.txt","new file"); cli("scan",DB); cli("backup",DB,b.root); print(sorted(os.listdir(base+"\\Docs"))[:30])
    w(base+"\\Docs\\zz.txt.brodalf-tmp","half"*100); os.utime(base+"\\Docs\\zz.txt.brodalf-tmp",(time.time()-9000,)*2)
    cli("leftovers",DB,b.root,"--remove","--yes"); print([x for x in os.listdir(base+"\\Docs") if "tmp" in x]); print(ps(f"fsutil dirty query {l}:")); cli("drive-test",DB,b.root,"write","--yes",timeout=900); cli("drive-test",DB,b.root,"remove","--yes")
step("dirty: removal goes ahead",dirtyrm)
def dep():
    v=ctypes.WinDLL("virtdisk")
    n=int(ps(f"(Get-Partition -DriveLetter {b.letters[0]}).DiskNumber").strip())
    for acc in (0,0x80000000,0xC0000000):
        h=op(f"\\\\.\\PhysicalDrive{n}",3,acc); buf=ctypes.create_string_buffer(8192); ctypes.memmove(buf,ctypes.byref(ctypes.c_ulong(2)),4); used=ctypes.c_ulong(0)
        r=v.GetStorageDependencyInformation(h,2,8192,buf,ctypes.byref(used)); print(hex(acc),"open",h.value,"->",r,"used",used.value,"entries",int.from_bytes(buf[4:8],"little")); k.CloseHandle(h)
    cli("drives",DB); cli("sets",DB)
step("virtual disk on the same disk",dep)
def limited():
    # as an ordinary user: does opening the volume with FILE_TRAVERSE answer?
    w("C:\\lim\\p.py",f'''import ctypes
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p
for l in "C{b.letters[0]}":
  for a,n in ((0,"0"),(0x20,"FILE_TRAVERSE"),(1,"READ_DATA"),(0x80000000,"GENERIC_READ")):
    h=ctypes.c_void_p(k.CreateFileW("\\\\\\\\.\\\\"+l+":",a,7,None,3,0,None))
    if h.value==ctypes.c_void_p(-1).value: print(l,n,"open fails",ctypes.get_last_error()); continue
    f=ctypes.c_ulong(0);g=ctypes.c_ulong(0); ok=k.DeviceIoControl(h,0x90078,None,0,ctypes.byref(f),4,ctypes.byref(g),None); print(l,n,"ok",ok,"err",ctypes.get_last_error(),"flags",f.value)
''')
    print(ps(f"net user lim Passw0rd!x9 /add; icacls C:\\lim /grant 'lim:(OI)(CI)F'; schtasks /create /tn lim /tr \\\"cmd /c '{sys.executable}' C:\\lim\\p.py > C:\\lim\\o.txt 2>&1\\\" /sc once /st 23:59 /ru lim /rp Passw0rd!x9 /f; net localgroup 'Backup Operators' lim /add; schtasks /run /tn lim; Start-Sleep 8; Get-Content C:\\lim\\o.txt"))
step("limited user",limited)
def mnt():
    os.makedirs("C:\\mnt"); m=Drive("Mnt",mb=1500); w(m.root+"data\\in mount.txt","im"); w(m.root+"top.txt","top"); l=m.letters[0]
    diskpart([f"select volume {l}","assign mount=C:\\mnt"]); diskpart([f"select volume {l}",f"remove letter={l}"]); print(os.listdir("C:\\mnt"))
    d="C:\\work\\m.brodalf"; cli("new",d,"C:\\mnt"); cli("drive",DB,"C:\\mnt","Mounted disk")
    n=int(ps("(Get-Partition | ? { $_.AccessPaths -contains 'C:\\mnt\\' }).DiskNumber").strip()); os.makedirs(S+"\\mounted"); print(ps(f"Get-Disk {n} | Get-Partition | Add-PartitionAccessPath -AccessPath '{S}\\mounted'")); print(os.listdir(S+"\\mounted"))
    cli("scan",DB); cli("add",DB,S+"\\mounted"); cli("add",DB,"C:\\mnt"); cli("status",DB)
step("mount without letter",mnt)
def shadow():
    w(S+"\\x.pst",os.urandom(500000)); h=op(S+"\\x.pst"); cli("scan",DB); cli("backup",DB,b.root,"--scan","--shadow-copy"); held(b.root,S); k.CloseHandle(h); held(b.root,S); print(ps("vssadmin list shadows"))
    # writer keeps writing
    cli("restore",DB,"C:\\rs"); cmp(S,"C:\\rs")
step("backup --shadow-copy",shadow)
def offline():
    w(S+"\\cloud\\offline.txt","placeholder"); w(S+"\\cloud\\pinned.txt","pinned"); print(ps(f"attrib +o {S}\\cloud\\offline.txt; attrib +p {S}\\cloud\\pinned.txt; attrib {S}\\cloud\\*"))
    cli("scan",DB); cli("backup",DB,b.root); cli("need",DB); cli("status",DB)
step("offline",offline)
def many():
    M="C:\\work\\Many"; 
    for d in range(300):
        os.makedirs(f"{M}\\d{d:03}")
        for i in range(100):
            with open(f"{M}\\d{d:03}\\f{i:03}.txt","w") as f: f.write(f"{d} {i} text")
    d2="C:\\work\\many.brodalf"; v=Drive("Many",fs="exfat",mb=6000); v2=Drive("ManyN",mb=6000)
    for a in (("new",d2,M),("scan",d2),("drive",d2,v.root,"Many E"),("drive",d2,v2.root,"Many N"),("backup",d2,v.root),("backup",d2,v2.root),("check",d2,v.root),("scan",d2),("restore",d2,"C:\\rmany","--drive",v.root)):
        t=time.time(); cli(*a,timeout=1200); print(f"   {a[0]}: {time.time()-t:.1f}s")
    cmp(M,"C:\\rmany"); v.delete(); v2.delete()
step("30,000 small files",many)
def big():
    B="C:\\work\\Big"; os.makedirs(B); blk=os.urandom(1<<20)
    with open(B+"\\big.bin","wb") as f:
        for i in range(4600): f.write(i.to_bytes(8,"little")+blk[8:])
    d2="C:\\work\\big.brodalf"; v=Drive("Bigx",fs="exfat",mb=7000)
    for a in (("new",d2,B),("scan",d2),("drive",d2,v.root,"Big E"),("backup",d2,v.root),("check",d2,v.root)):
        t=time.time(); cli(*a,timeout=1200); print(f"   {a[0]}: {time.time()-t:.1f}s")
    held(v.root,B)
step("4.6 GB file",big)
