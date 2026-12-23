from lab import *
import os, time, traceback
def empty():
    P=Path("C:/Users/Public/Documents/E"); DB=Path("C:/Users/Public/e.brodalf"); P.mkdir(parents=True); (P/"thesis.txt").write_text("real work"); (P/"empty.log").write_text("")
    cli("new",DB,P); cli("scan",DB); R=Drive("Red",fs="ntfs",mb=1200); B=Drive("Blue",fs="exfat",mb=1200); cli("drive",DB,R.root,"Red"); cli("drive",DB,B.root,"Blue"); cli("backup",DB,"--plugged")
    (P/"thesis.txt").write_text(""); cli("scan",DB); (P/"thesis.txt").write_text("real work, and more"); cli("scan",DB)
    for a in (("tree",),("search","thesis"),("versions","E/thesis.txt"),("restore-plan",),("restore","C:/o1")): cli(a[0],DB,*a[1:])
    p=Path("C:/o1/thesis.txt"); print("RESTORED:", p.exists() and p.read_bytes()); R.delete(); B.delete()
def before():
    P=Path("C:/Users/Public/Documents/F"); DB=Path("C:/Users/Public/f.brodalf"); P.mkdir(parents=True)
    for n in "abc": (P/(n+".txt")).write_text("first "+n)
    cli("new",DB,P); cli("scan",DB); time.sleep(1.2); T=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(1.2)
    (P/"a.txt").write_text("later"); os.remove(P/"b.txt"); cli("scan",DB); R=Drive("Red2",fs="exfat",mb=1200); cli("drive",DB,R.root,"Red2"); cli("backup",DB,"Red2")
    cli("restore-plan",DB,"--before",T); cli("restore",DB,"C:/o2","--before",T); print([str(x) for x in Path("C:/o2").rglob("*")]); R.delete()
for f in (empty,before):
    print("\n######",f.__name__)
    try: f()
    except Exception: traceback.print_exc()
