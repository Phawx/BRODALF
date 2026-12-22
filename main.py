from util import *
S="C:\\work\\Docs"; DB="C:\\work\\my.brodalf"
import threading, msvcrt
def open_no_share(p, share=0, access=0x80000000):
    k=ctypes.windll.kernel32; k.CreateFileW.restype=ctypes.c_void_p
    h=k.CreateFileW(p,access,share,None,3,0,None); print("open",p,"share",share,"->",h); return ctypes.c_void_p(h)
def close(h): ctypes.windll.kernel32.CloseHandle(h)
def mk():
    for i in range(60): w(f"{S}\\f{i:02}.txt",f"file {i} "*(i+1))
    w(S+"\\mail\\outlook.pst",os.urandom(3000000)); w(S+"\\mail\\shared.db",os.urandom(1000000))
    cli("new",DB,S)
    global a,b; a=Drive("Alpha",mb=1500); b=Drive("Beta",fs="exfat",mb=2500)
    for d,n in ((a,"Alpha disk"),(b,"Beta disk")): cli("drive",DB,d.root,n)
step("setup",mk)
def locked():
    h=open_no_share(S+"\\mail\\outlook.pst"); h2=open_no_share(S+"\\mail\\shared.db",3,0xC0000000)
    cli("scan",DB); cli("backup",DB,a.root); held(a.root,S); cli("need",DB); cli("at-risk",DB); cli("status",DB); cli("in-use",DB)
    cli("scan",DB,"--shadow-copy"); cli("backup",DB,a.root); cli("need",DB); held(a.root,S+"\\f00.txt" if 0 else S)
    close(h); close(h2); held(a.root,S)
    cli("scan",DB); cli("backup",DB,a.root); cli("backup",DB,b.root); held(b.root,S); print(ps("vssadmin list shadows; Get-ChildItem $env:TEMP, $env:LOCALAPPDATA\\BRODALF -Recurse | select FullName"))
step("locked files",locked)
def letters():
    # swap the letters of a and b
    la,lb=a.letters[0],b.letters[0]
    print(diskpart([f"select volume {la}",f"remove letter={la}",f"select volume {lb}",f"remove letter={lb}",f"assign letter={la}"]))
    print(ps(f"Get-Volume | ft DriveLetter,FileSystemLabel,FileSystem,UniqueId")); 
    v=ps("(Get-Volume -FileSystemLabel Alpha).UniqueId").strip()
    print(ps(f"Get-Partition | Where-Object {{ $_.AccessPaths -contains '{v}' }} | Set-Partition -NewDriveLetter {lb}"))
    a.letters[0],b.letters[0]=lb,la
    print(os.listdir(la+":\\"),os.listdir(lb+":\\"))
    w(S+"\\after swap.txt","swap"); cli("scan",DB); cli("drives",DB); cli("status",DB)
    cli("backup",DB,"Alpha disk"); cli("backup",DB,"Beta disk"); cli("status",DB); held(la+":\\",S); held(lb+":\\",S)
step("letters swap",letters)
def subst():
    print(ps(f"subst Q: C:\\work\\Docs")); cli("add",DB,"Q:\\"); cli("new","C:\\work\\s.brodalf","Q:\\"); cli("scan","C:\\work\\s.brodalf"); cli("backup","C:\\work\\s.brodalf",a.root); cli("drive","C:\\work\\s.brodalf",a.root,"Alpha disk"); cli("backup","C:\\work\\s.brodalf",a.root)
    print(ps("subst Q: /D")); cli("scan","C:\\work\\s.brodalf"); cli("roots","C:\\work\\s.brodalf"); cli("need","C:\\work\\s.brodalf"); cli("backup","C:\\work\\s.brodalf",a.root)
    os.makedirs("C:\\fold"); print(ps("subst R: C:\\fold")); cli("drive",DB,"R:\\","Subst place"); cli("backup",DB,"R:\\"); cli("status",DB); cli("sets",DB); print(ps("subst R: /D")); cli("status",DB)
step("subst",subst)
def share():
    os.makedirs("C:\\shr\\stuff"); w("C:\\shr\\stuff\\net.txt","on the net"); w("C:\\shr\\stuff\\two.txt","net two")
    print(ps("New-SmbShare -Name shr -Path C:\\shr -FullAccess Everyone; net use N: \\\\localhost\\shr"))
    cli("add",DB,"\\\\localhost\\shr\\stuff"); cli("add",DB,"N:\\stuff"); cli("add",DB,"C:\\shr\\stuff"); cli("scan",DB); cli("roots",DB)
    os.makedirs("C:\\shr2\\bk"); print(ps("New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone"))
    cli("drive",DB,"\\\\localhost\\bk\\bk","NAS copy"); cli("backup",DB,"\\\\localhost\\bk\\bk"); cli("sets",DB); cli("status",DB)
    os.makedirs("C:\\shr2\\star"); cli("star",DB,"Docs","mail"); cli("place",DB,"\\\\localhost\\bk\\star","Star folder on NAS"); cli("backup",DB,"\\\\localhost\\bk\\star"); cli("places",DB)
    cli("backup",DB,a.root)
    print(ps("net use N: /delete /y; Remove-SmbShare -Name shr -Force")); cli("scan",DB); cli("need",DB); cli("roots",DB); cli("deleted",DB)
    print(ps("Remove-SmbShare -Name bk -Force")); cli("backup",DB,"\\\\localhost\\bk\\bk"); cli("status",DB); cli("places",DB); cli("backup",DB,"--plugged")
    print(ps("New-SmbShare -Name shr -Path C:\\shr -FullAccess Everyone; New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone")); cli("scan",DB); cli("roots",DB); cli("check",DB,"\\\\localhost\\bk\\bk")
step("share",share)
def two():
    d2="C:\\work\\p.brodalf"; cli("new",d2,S); cli("scan",d2)
    p=Drive("Parts",mb=2000,parts=2); cli("drive",d2,p.roots[0],"Part one"); cli("drive",d2,p.roots[1],"Part two")
    for r in p.roots: cli("backup",d2,r)
    cli("sets",d2); cli("need",d2); cli("status",d2); cli("drives",d2); cli("backup",d2,"--plugged")
    # clone
    p.unplug(); c=VH/"clone.vhdx"; shutil.copy(p.vhd,c); print(diskpart([f'select vdisk file="{c}"',"attach vdisk"])); time.sleep(4)
    print(ps("Get-Volume | ft DriveLetter,FileSystemLabel; Get-Disk | ft Number,FriendlyName,SerialNumber,Guid,OperationalStatus,OfflineReason"))
    cli("drives",d2); cli("status",d2); cli("sets",d2)
    try: p.plug()
    except Exception as e: print("plug both",e)
    print(ps("Get-Disk | ft Number,SerialNumber,Guid,OperationalStatus,OfflineReason; Get-Disk | ? IsOffline | Set-Disk -IsOffline $false; Start-Sleep 3; Get-Partition | ft; Get-Volume | ft DriveLetter,FileSystemLabel"))
    cli("drives",d2); cli("status",d2); cli("backup",d2,"--plugged"); cli("sets",d2)
step("two partitions and clones",two)
def wprot():
    w(S+"\\new for wp.txt","wp"); cli("scan",DB)
    n=ps(f"(Get-Partition -DriveLetter {b.letters[0]}).DiskNumber").strip(); print(ps(f"Set-Disk -Number {n} -IsReadOnly $true; Get-Disk {n} | fl IsReadOnly"))
    cli("backup",DB,b.root); cli("check",DB,b.root); cli("status",DB); cli("drive-test",DB,b.root,"write"); cli("compress",DB,b.root,"on"); cli("leftovers",DB,b.root)
    cli("restore",DB,"C:\\r-wp","--drive",b.root,"--root","Docs"); cmp(S,"C:\\r-wp")
    print(ps(f"Set-Disk -Number {n} -IsReadOnly $false")); cli("backup",DB,b.root)
step("write protected",wprot)
def dirty():
    print(ps(f"fsutil dirty set {a.letters[0]}:; fsutil dirty query {a.letters[0]}:; fsutil dirty set {b.letters[0]}:; fsutil dirty query {b.letters[0]}:"))
    w(S+"\\new for dirty.txt","dd"); cli("scan",DB); cli("backup",DB,a.root); cli("backup",DB,b.root); cli("status",DB); cli("leftovers",DB,b.root,"--remove")
    print(ps(f"chkdsk {b.letters[0]}: /f /x")); cli("backup",DB,b.root)
step("dirty",dirty)
def comp():
    cli("compress",DB,a.root,"on"); cli("check",DB,a.root); cli("compress",DB,b.root,"on"); cli("compress",DB,a.root,"off"); cli("check",DB,a.root)
step("compress",comp)
def vanish():
    big="C:\\work\\Big"; os.makedirs(big); 
    for i in range(12): w(f"{big}\\b{i}.bin",os.urandom(1<<20)*60)
    d2="C:\\work\\v.brodalf"; cli("new",d2,big); cli("scan",d2)
    for fs in ("ntfs","exfat"):
        v=Drive("Van"+fs,fs=fs,mb=1500); cli("drive",d2,v.root,"Vanish "+fs)
        t=threading.Thread(target=lambda:cli("backup",d2,v.root)); t.start(); time.sleep(2.5 if fs=="ntfs" else 1.5)
        try: v.unplug()
        except Exception as e: print("unplug",e)
        t.join(); cli("status",d2); cli("need",d2); v.plug(); cli("backup",d2,v.root); held(v.root,big); cli("check",d2,v.root); cli("leftovers",d2,v.root); v.unplug()
step("vanish",vanish)
def mount():
    print(ps("New-Item -ItemType Directory C:\\mnt | Out-Null")); m=Drive("Mnt",mb=1500)
    print(diskpart([f"select volume {m.letters[0]}","assign mount=C:\\mnt",f"remove letter={m.letters[0]}"]))
    cli("drive",DB,"C:\\mnt","Mounted disk"); cli("backup",DB,"C:\\mnt"); held("C:\\mnt",S); cli("drives",DB); cli("sets",DB)
    try: diskpart([f'select vdisk file="{m.vhd}"',"detach vdisk"])
    except Exception as e: print(e)
    time.sleep(3); cli("backup",DB,"C:\\mnt"); cli("status",DB); print(os.path.exists("C:\\mnt"))
step("mount point",mount)
