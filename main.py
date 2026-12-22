from lab import *
import random,hashlib,json,traceback,shutil,stat
W=Path("C:/work"); W.mkdir(exist_ok=True); H=W/"Home"; PIC=W/"Pictures"; DB=W/"my.brodalf"
R=random.Random(5)
def w(p,n=None):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(R.randbytes(n or R.choice([10,4000,60000,400000])))
def step(name):
    def d(f):
        print("\n=================",name); 
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return d
def lp(p): return "\\\\?\\"+os.path.abspath(p)
def hashes(d):
    r={}
    for dp,_,fs in os.walk(lp(d)):
        for f in fs:
            p=os.path.join(dp,f)
            try: r[p]=hashlib.sha256(open(p,"rb").read()).hexdigest()
            except OSError as e: r[p]="ERR "+str(e)
    return r
def truth(**dr):
    src={**hashes(H),**hashes(PIC)}
    for n,root in dr.items():
        dh=set(hashes(root+"BRODALF").values()); miss=[p[4:] for p,h in src.items() if h not in dh]
        print(f"TRUTH {n}: {len(src)-len(miss)} of {len(src)} source files are on it by sha256; missing: {miss[:6]}")
for d in ("Docs","Work/Projekt Ü","Notes"):
    for i in range(30): w(H/d/f"file {i:02}.txt")
for d in ("2024","2025"):
    for i in range(30): w(PIC/d/f"IMG_{i:04}.JPG")
w(PIC/"clip.mp4",30_000_000)
red=Drive("Red",mb=2000); stick=Drive("Stick",fs="exfat",mb=600); two=Drive("Two",mb=3000,parts=2); fat=Drive("Fat",fs="fat32",mb=900)
@step("first use")
def _():
    cli(); cli("new",DB,H,PIC); cli("roots",DB); cli("need",DB); cli("scan",DB); cli("need",DB)
    cli("drive",DB,red.root,"Red WD","--location","Shelf"); cli("drive",DB,stick.root,"USB Stick"); cli("need",DB)
    cli("preview",DB,"USB Stick"); cli("backup",DB,"USB Stick"); cli("backup",DB,"Red WD","--scan"); cli("need",DB); cli("status",DB); cli("drives",DB); cli("sets",DB)
    truth(red=red.root,stick=stick.root)
@step("two partitions of one disk")
def _():
    cli("drive",DB,two.roots[0],"Part one"); cli("drive",DB,two.roots[1],"Part two"); cli("backup",DB,"Part one","Part two"); cli("sets",DB); cli("need",DB); cli("drives",DB)
    cli("target",DB,"3"); cli("need",DB); cli("at-risk",DB); cli("target",DB,"2")
    two.unplug(); cli("need",DB); cli("sets",DB); two.plug()
@step("week 2: edits, renames, moves, case")
def _():
    for i in range(5): w(H/"Docs"/f"file {i:02}.txt")
    os.rename(H/"Notes",H/"Notizen"); os.rename(PIC/"2024"/"IMG_0001.JPG",PIC/"2024"/"img_0001.jpg"); shutil.move(H/"Docs"/"file 10.txt",PIC/"2025"/"moved.txt"); os.remove(H/"Docs"/"file 20.txt")
    w(H/"new ä €"/("n"*120)/("m"*100+".txt")); w(H/"Docs/.hidden"); os.chmod(H/"Docs"/"file 07.txt",stat.S_IREAD)
    red.unplug(); cli("scan",DB); cli("need",DB); cli("pending",DB); cli("pending",DB,"Red WD"); cli("backup",DB,"Red WD"); cli("backup",DB,red.root); cli("backup",DB,"--plugged"); cli("need",DB); cli("status",DB); truth(stick=stick.root,p1=two.roots[0],p2=two.roots[1])
    cli("deleted",DB); red.plug(); cli("changed",DB,"Red WD"); cli("backup",DB,"--plugged","--parallel"); truth(red=red.root); cli("need",DB)
@step("unreadable, locked, skip, stars, place")
def _():
    f=open(H/"Docs"/"file 01.txt","r+b"); import msvcrt; msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,1)
    h=ctypes.windll.kernel32.CreateFileW(str(H/"Docs"/"file 02.txt"),0x80000000,0,None,3,0,None); w(H/"Docs"/"file 03.txt")
    print(ps(f'icacls "{H}\\Work" /deny "$env:USERNAME:(OI)(CI)(RD)"'))
    os.utime(H/"Docs"/"file 03.txt")
    cli("scan",DB,"--bitrot"); cli("need",DB); cli("at-risk",DB); cli("status",DB,"Red WD"); cli("backup",DB,"Red WD")
    cli("scan",DB,"--shadow-copy"); cli("need",DB)
    ctypes.windll.kernel32.CloseHandle(h); f.close(); print(ps(f'icacls "{H}\\Work" /remove:d "$env:USERNAME"')); cli("scan",DB); cli("need",DB)
    cli("skip",DB,"--root","Home","--add","Notizen/"); cli("scan",DB); cli("deleted",DB); cli("need",DB); cli("at-risk",DB)
    cli("skip",DB,"--root","Home","--reset"); cli("scan",DB); cli("need",DB)
    cli("star",DB,"Pictures","2024"); (W/"Dropbox").mkdir(); cli("place",DB,W/"Dropbox","Dropbox"); cli("place",DB,W/"Dropbox","Dropbox folder on laptop","--limit","9MB"); cli("backup",DB,W/"Dropbox"); cli("places",DB); cli("stars",DB); cli("pending",DB,"Dropbox folder on laptop"); cli("place-limit",DB,"Dropbox folder on laptop","none"); cli("backup",DB,"Dropbox folder on laptop"); cli("places",DB); cli("sets",DB)
@step("wiped, clone, lost")
def _():
    print(ps(f"Format-Volume -DriveLetter {stick.letters[0]} -FileSystem exFAT -NewFileSystemLabel Stick -Force -Confirm:$false"))
    cli("status",DB); cli("need",DB); cli("backup",DB,"USB Stick"); cli("backup",DB,stick.root); cli("backup",DB,"--plugged"); cli("drive",DB,stick.root,"USB Stick"); cli("drive",DB,stick.root,"--wiped","USB Stick"); cli("need",DB); cli("backup",DB,"USB Stick"); truth(stick=stick.root); cli("need",DB); cli("status",DB,"USB Stick")
    # Red dies
    red.unplug(); cli("drive-lost",DB,"Red WD","broken",inp="no\n"); cli("drive-lost",DB,"Red WD","broken","--yes"); cli("need",DB); cli("sets",DB); cli("drives",DB)
    cli("drive",DB,fat.root,"Fatty"); cli("backup",DB,"Fatty"); truth(fat=fat.root); cli("need",DB); cli("check",DB,"Fatty"); cli("sets",DB)
@step("mass change")
def _():
    for p in list((H/"Work").rglob("*.txt"))+list((PIC/"2024").rglob("*")): p.write_bytes(R.randbytes(5000))
    cli("scan",DB); cli("need",DB); cli("preview",DB,"Fatty"); cli("backup",DB,"--plugged"); cli("changed",DB); cli("restore",DB,W/"back","--changed"); cli("backup",DB,"Fatty","--accept-changes"); cli("need",DB); cli("status",DB); cli("sets",DB)
@step("full drive")
def _():
    big=Path(stick.root)/"big.bin"; n=shutil.disk_usage(stick.root).free-512*1048576-2_000_000
    print("free",shutil.disk_usage(stick.root).free)
    if n>0: big.write_bytes(b"x"*n)
    for i in range(12): w(PIC/"2026"/f"n{i}.jpg",1_000_000)
    cli("scan",DB); cli("need",DB); cli("preview",DB,"USB Stick"); cli("backup",DB,"USB Stick"); cli("need",DB); cli("pending",DB,"USB Stick"); cli("status",DB,"USB Stick"); truth(stick=stick.root)
@step("restore")
def _():
    cli("restore-plan",DB,"--dest",W/"r1"); code,_o=cli("restore",DB,W/"r1")
    a={os.path.relpath(p,lp(W/"r1")):h for p,h in hashes(W/"r1").items()}; b={**{"Home\\"+os.path.relpath(p,lp(H)):h for p,h in hashes(H).items()},**{"Pictures\\"+os.path.relpath(p,lp(PIC)):h for p,h in hashes(PIC).items()}}
    print("RESTORE TRUTH same",sum(a.get(k)==v for k,v in b.items()),"of",len(b),"diff",[k for k,v in b.items() if a.get(k)!=v][:8],"extra",[k for k in a if k not in b][:8])
    cli("backup",DB,"--plugged"); red.plug(); cli("status",DB); cli("drive-found",DB,"Red WD"); cli("need",DB); cli("backup",DB,"--plugged"); cli("need",DB); cli("versions",DB,"Home/Docs/file 01.txt")
    cli("recover",red.root,W/"rec.brodalf"); cli("status",W/"rec.brodalf")
