from util import *
import threading
S="C:\\work\\Docs"; DB="C:\\work\\my.brodalf"
def mk():
    for i in range(20): w(f"{S}\\f{i:02}.txt",f"file {i} "*(i+1))
    w(S+"\\\u00c4rger \u20ac \u0416 \u65e5\U0001F600.txt","enc"); cli("new",DB,S); cli("scan",DB)
step("setup",mk)
def con():
    from PIL import ImageGrab
    for cp in (437,1252):
        w("C:\\work\\c.cmd",f"@echo off\r\nchcp {cp}\r\n\"{CLI}\" search {DB} rger\r\n\"{CLI}\" need {DB}\r\n")
        p=subprocess.Popen(["cmd","/k","C:\\work\\c.cmd"],creationflags=0x10); time.sleep(5); ImageGrab.grab().save(OUT/f"console{cp}.png"); ps(f"taskkill /pid {p.pid} /t /f")
step("console",con)
def case():
    C="C:\\work\\Case"; os.makedirs(C); print(ps(f"fsutil file setCaseSensitiveInfo {C} enable")); 
    for n in ("Makefile","makefile","MAKEFILE","mAkefile","a.h","A.h"): w(C+"\\"+n,"content of "+n)
    d="C:\\work\\c.brodalf"; cli("new",d,C); cli("scan",d); a=Drive("Case",mb=900); cli("drive",d,a.root,"Case disk")
    for i in range(6):
        r,o=cli("backup",d,a.root); print("RUN",i+1,"exit",r); held(a.root,C)
        if r==0: break
step("case only names",case)
def clone():
    d="C:\\work\\cl.brodalf"; cli("new",d,S); cli("scan",d); a=Drive("Orig",mb=900); cli("drive",d,a.root,"Orig disk"); cli("backup",d,a.root); a.unplug()
    c=VH/"clone.vhdx"; shutil.copy(a.vhd,c); a.plug(); print(diskpart([f'select vdisk file="{c}"',"attach vdisk"])[-60:]); time.sleep(4)
    print(ps("Get-Disk | ? IsOffline | Set-Disk -IsOffline $false; Start-Sleep 2; Get-Volume | ft DriveLetter,FileSystemLabel")); L=[l for l in ps("(Get-Volume -FileSystemLabel Orig).DriveLetter").split() if l]; print(L)
    w(S+"\\later.txt","later"); cli("scan",d); cli("need",d); cli("backup",d,"Orig disk")
    a.unplug(); other=[l for l in L if l!=a.letters[0]][0]; cli("status",d); cli("check",d,other+":\\"); cli("need",d); cli("backup",d,other+":\\"); held(other+":\\",S)
    diskpart([f'select vdisk file="{c}"',"detach vdisk"]); a.plug(); cli("status",d); cli("sets",d)
step("clone, following the hints",clone)
def share():
    os.makedirs("C:\\shr2\\bk"); print(ps("New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone")); B="C:\\work\\Big"
    for i in range(10): w(f"{B}\\b{i}.bin",os.urandom(1<<20)*60)
    d="C:\\work\\n.brodalf"; cli("new",d,B); cli("scan",d); cli("drive",d,"\\\\localhost\\bk\\bk","NAS copy")
    t=threading.Thread(target=lambda:cli("backup",d,"\\\\localhost\\bk\\bk")); t.start(); time.sleep(1.5); print(ps("Remove-SmbShare -Name bk -Force")); t.join(); cli("status",d)
    print(ps("New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone")); cli("backup",d,"NAS copy"); held("C:\\shr2",B); cli("check",d,"NAS copy")
step("share vanishes mid-backup",share)
def gui():
    m=Drive("Mnt",mb=900); os.makedirs("C:\\mnt"); diskpart([f"select volume {m.letters[0]}","assign mount=C:\\mnt",f"remove letter={m.letters[0]}"])
    f=Drive("Wp",fs="exfat",mb=900); cli("drive",DB,f.root,"Protected"); n=ps(f"(Get-Partition -DriveLetter {f.letters[0]}).DiskNumber").strip(); print(ps(f"Set-Disk -Number {n} -IsReadOnly $true"))
    app=App(DB,7); app.shot("gui1"); app.button("Back up to"); time.sleep(5); app.shot("gui2"); [print(app.texts(x)) for x in app.dialogs()]; app.close()
step("window, write-protected drive",gui)
