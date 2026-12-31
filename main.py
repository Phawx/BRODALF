from w import *
import threading
DB=H/"my.brodalf"; roots=[DOC,PIC]
def bk(*d,**k): return cli("backup",DB,*[x.root for x in d],"--scan",**k)
def short(o,n=14): pass
@step("setup")
def _():
    global R,B,F
    mk(2,100,60); cli("new",DB,DOC,PIC); 
    R=Drive("Red",mb=1500); B=Drive("Blue",fs="exfat",mb=1500); F=Drive("Stick",fs="fat32",mb=1500)
    for d in(R,B,F): cli("drive",DB,d.root,d.label)
    bk(R,B,F); check([R,B,F],roots); cli("check",DB,B.root); cli("check",DB,F.root)
@step("DST / time zone change")
def _():
    print(ps("tzutil /g")); 
    for tz,d in (("W. Europe Standard Time",0),("Pacific Standard Time",7)):
        print(ps(f'tzutil /s "{tz}"')); 
        for x in(B,F): x.unplug(); x.plug()
        cli("check",DB,B.root); cli("check",DB,F.root); cli("need",DB); bk(B); bk(F)
@step("root on exFAT card, tz change")
def _():
    global S
    S=Drive("Card",fs="exfat",mb=600); p=Path(S.root)/"DCIM"; p.mkdir()
    for i in range(80): (p/f"C{i}.jpg").write_bytes(b"\xff\xd8\xff\xe0"+random.randbytes(30000))
    cli("add",DB,p); bk(R); S.unplug(); print(ps('tzutil /s "W. Europe Standard Time"')); S.plug(); bk(R); cli("status",DB,"Red")
    S.unplug(); bk(R); cli("need",DB); cli("restore",DB,"C:\\o1"); print({k for k,v in tree("C:\\o1").items() if "DCIM" in k}.__len__())
@step("letters swapped")
def _():
    lr,lb=R.letters[0],B.letters[0]; R.unplug(); B.unplug(); F.unplug()
    # Blue comes up at Red's letter
    B.plug(); print(ps(f"Get-Partition -DriveLetter {lb} | Set-Partition -NewDriveLetter {lr}")); time.sleep(2)
    (DOC/"Letters/new after swap.txt").write_text("hello"*100)
    cli("backup",DB,"Red","--scan"); cli("need",DB); cli("backup",DB,"--plugged","--scan"); cli("status",DB)
    print(ps(f"Get-Partition -DriveLetter {lr} | Set-Partition -NewDriveLetter {lb}")); time.sleep(1); R.plug(); time.sleep(2); check([R,B],roots)
@step("cable pulled in a backup")
def _():
    for i in range(150): 
        p=PIC/f"Big/B{i}.jpg"; p.parent.mkdir(exist_ok=True); p.write_bytes(b"\xff\xd8\xff\xe0"+random.randbytes(3000000))
    for d,dly in((R,1.2),(B,1.5)):
        t=threading.Timer(dly,lambda:d.unplug()); t.start(); bk(d); t.join(); cli("need",DB); time.sleep(1); d.plug(); time.sleep(2)
        try: m=holds(d.root,roots); print("BYTES",d.label,len(m))
        except Exception as e: print(e)
        cli("need",DB); bk(d); check([d],roots); cli("check",DB,d.root); cli("leftovers",DB,d.root)
@step("restore all")
def _():
    F.unplug() if os.path.exists(F.root) else None
    cli("restore",DB,"C:\\o2"); a=tree("C:\\o2"); b={**{"Documents/"+k:v for k,v in tree(DOC).items()},**{"Pictures/"+k:v for k,v in tree(PIC).items()}}
    print("missing",[k for k in b if k not in a][:9],"wrong",[k for k in b if k in a and a[k]!=b[k]][:9],"extra",len([k for k in a if k not in b]))
@step("new PC user")
def _():
    n=Path("C:/Users/Newname"); shutil.copytree(H/"Documents",n/"Documents",ignore=lambda d,f:[x for x in f if os.path.islink(os.path.join(d,x)) or x.startswith("My ")]); 
    DB.unlink(); R.unplug(); 
    cli("recover",B.root,"C:\\Users\\Newname\\my.brodalf"); cli("need","C:\\Users\\Newname\\my.brodalf"); cli("recover",B.root,"C:\\n2.brodalf")
