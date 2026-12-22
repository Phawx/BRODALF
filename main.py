from util import *
S="C:\\work\\Docs"; DB="C:\\work\\my.brodalf"
def mk():
    for i in range(20): w(f"{S}\\f{i:02}.txt",f"file {i} "*(i+1))
    w(S+"\\\u00c4rger \u20ac \u0416 \u65e5\U0001F600.txt","enc")
    cli("new",DB,S); cli("scan",DB)
step("setup",mk)
def con():
    for cp in (437,1252):
        w("C:\\work\\c.cmd",f"@echo off\r\nchcp {cp}\r\n\"{CLI}\" search {DB} rger\r\n\"{CLI}\" need {DB}\r\n\"{CLI}\" help\r\n")
        p=subprocess.Popen(["cmd","/k","C:\\work\\c.cmd"],creationflags=0x10); time.sleep(5)
        from PIL import ImageGrab; ImageGrab.grab().save(OUT/f"console{cp}.png"); print(ps(f"taskkill /pid {p.pid} /t /f"))
step("console",con)
def gsub():
    os.makedirs("C:\\fold"); print(ps("subst R: C:\\fold")); os.makedirs("C:\\shr2\\bk"); print(ps("New-SmbShare -Name bk -Path C:\\shr2 -FullAccess Everyone; net use N: \\\\%s\\bk"%os.environ["COMPUTERNAME"]))
    cli("drive",DB,"R:\\","Red disk"); cli("drive",DB,"N:\\bk","Net disk"); cli("backup",DB,"R:\\"); cli("backup",DB,"N:\\bk"); cli("at-risk",DB)
    app=App(DB,7); app.shot("subst-app"); 
    app.keys("^3"); time.sleep(1); app.shot("subst-local"); app.close()
    print(ps("subst R: /D; net use N: /delete /y"))
step("subst in the window",gsub)
def swap():
    d="C:\\work\\sw.brodalf"; cli("new",d,S); cli("scan",d); a=Drive("Alpha",mb=1500); b=Drive("Beta",mb=1500)
    cli("drive",d,a.root,"Alpha disk"); cli("drive",d,b.root,"Beta disk"); cli("backup",d,a.root); la,lb=a.letters[0],b.letters[0]
    va=ps(f"(Get-Volume -DriveLetter {la}).UniqueId").strip(); print(diskpart([f"select volume {la}",f"remove letter={la}",f"select volume {lb}",f"remove letter={lb}",f"assign letter={la}"])[-60:])
    print(ps(f"Get-Partition | ? {{ $_.AccessPaths -contains '{va}' }} | Set-Partition -NewDriveLetter {lb}; Get-Volume | ft DriveLetter,FileSystemLabel"))
    w(S+"\\after.txt","after swap"); cli("scan",d)
    cli("backup",d,la+":\\"); print("Beta now at",la); held(la+":\\",S); held(lb+":\\",S); cli("backup",d,"Alpha disk"); held(lb+":\\",S); cli("check",d,la+":\\"); cli("check",d,lb+":\\"); cli("need",d)
    # another disk entirely takes the letter
    diskpart([f"select volume {lb}",f"remove letter={lb}"]); 
    c=Drive("Other",mb=900); diskpart([f"select volume {c.letters[0]}",f"remove letter={c.letters[0]}",f"assign letter={lb}"]); w(lb+":\\mine.txt","not a backup drive")
    cli("backup",d,lb+":\\"); cli("backup",d,"Alpha disk"); cli("check",d,"Alpha disk"); cli("status",d); print(os.listdir(lb+":\\"))
step("letters",swap)
def fatroot():
    f=Drive("Card",fs="fat32",mb=900); r=f.root+"DCIM"; 
    for i in range(80): w(f"{r}\\img{i:03}.jpg",os.urandom(3000))
    d="C:\\work\\f.brodalf"; cli("new",d,r); cli("scan",d); g=Drive("Gold",mb=900); cli("drive",d,g.root,"Gold disk"); cli("backup",d,g.root)
    cli("restore",d,"C:\\rf1"); cmp(r,"C:\\rf1")
    print(ps("tzutil /s 'Tokyo Standard Time'")); cli("scan",d); cli("backup",d,g.root); cli("check",d,g.root); print(ps("tzutil /s 'UTC'")); cli("scan",d); cli("backup",d,g.root)
    # root's drive comes back under another letter
    l=f.letters[0]; diskpart([f"select volume {l}",f"remove letter={l}","assign letter=H"]); cli("scan",d); cli("roots",d); cli("backup",d,g.root); f.letters[0]="H"; cli("root-move",d,"DCIM","H:\\DCIM"); cli("scan",d); cli("need",d)
    f.unplug(); cli("scan",d); cli("need",d); cli("deleted",d)
step("fat32 root and time zone",fatroot)
