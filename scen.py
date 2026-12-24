"""scenarios; uses names from env module E: cli, D, W, IS_WIN"""
import story
from story import *
def setup(E,name,drives=("Red","Blue"),enc={},mb=300):
    pc=E.W/name; world(pc/"u"); db=pc/"main.brodalf"
    E.cli("new",db,pc/"u"/"Documents",pc/"u"/"Pictures",quiet=1); E.cli("option",db,"reserve_mb","5MB",quiet=1)
    ds=[]
    for n in drives:
        d=E.D(name[:4]+n,mb); ds.append(d)
        E.cli("drive",db,d.root,n,*enc.get(n,()),quiet=1)
    return pc,db,ds
def when(t): return time.strftime("%Y-%m-%d %H:%M:%S",time.localtime(t))
class Hist:
    def __init__(s,pc): s.pc=pc; s.h=[]
    def snap(s,n): time.sleep(1.1); s.h.append((n,time.time(),tree(s.pc/"u"))); time.sleep(1.2)
    def __getitem__(s,n): return next(x for x in s.h if x[0]==n)
def restore_to(E,db,name,want,*a,lines=25):
    dst=E.W/("out-"+name); r=E.cli("restore",db,dst,*a,lines=lines); got=tree(dst) if dst.exists() else {}
    return r,diff(want,got,name),got
def ransom(E,rename):
    n="rren" if rename else "rinp"
    pc,db,(red,blue)=setup(E,n); H=Hist(pc)
    blue.unplug(); E.cli("backup",db,red.root,"--scan",quiet=1); red.unplug(); blue.plug(); E.cli("backup",db,blue.root,quiet=1); H.snap("w0")
    week(pc/"u",1); E.cli("backup",db,blue.root,"--scan",quiet=1); H.snap("clean")
    fs=[p for p in (pc/"u").rglob("*") if p.is_file()]
    # first a small burst, then the rest
    for i,burst in enumerate((fs[:15],fs[15:])):
        for p in burst:
            x=bytes(b^0x5a for b in p.read_bytes())+b"LOCKED"
            if rename: p.unlink(); put(str(p)+".locked",x)
            else: p.write_bytes(x)
        E.cli("backup",db,blue.root,"--scan",lines=50)
    print("=== a backup did run since, accepted by mistake"); E.cli("backup",db,blue.root,"--accept-changes",lines=30)
    print("=== red plugged in later, unaware"); blue.unplug(); red.plug(); E.cli("backup",db,red.root,lines=30); E.cli("need",db); E.cli("status",db,lines=50)
    blue.plug()
    E.cli("changed",db,lines=12); E.cli("restore-plan",db,"--changed")
    restore_to(E,db,n+"-changed",H["clean"][2],"--changed")
    restore_to(E,db,n+"-before",H["clean"][2],"--before",when(H["clean"][1]))
    E.cli("check",db,red.root); E.cli("check",db,blue.root)
    red.unplug();blue.unplug()
def damaged(E):
    pc,db,(red,blue)=setup(E,"dama"); H=Hist(pc)
    blue.unplug(); E.cli("backup",db,red.root,"--scan",quiet=1); red.unplug(); H.snap("w0"); week(pc/"u",1); blue.plug(); E.cli("backup",db,blue.root,"--scan",quiet=1); H.snap("w1")
    good=db.read_bytes(); print("db size",len(good))
    def bad(name,data):
        for x in pc.glob("main.brodalf*"): x.unlink()
        if data is not None: db.write_bytes(data)
        print(f"=== database {name}"); E.cli("status",db,lines=14); E.cli("need",db,lines=14); E.cli("backup",db,blue.root,"--scan",lines=16); E.cli("restore",db,E.W/("out-d-"+name),lines=10)
    bad("deleted",None)
    bad("empty",b""); bad("cut",good[:len(good)//2]); bad("zeros-start",bytes(4096)+good[4096:]); g=bytearray(good); 
    for off in range(4096*6,len(g)-4096,4096*5): g[off:off+4096]=story.R.randbytes(4096)
    bad("pages",bytes(g))
    print("=== recover as told"); rec=pc/"recovered.brodalf"; E.cli("recover",blue.root,db,lines=12); E.cli("recover",blue.root,rec); E.cli("need",rec,lines=30)
    E.cli("backup",rec,blue.root,"--scan",lines=20); restore_to(E,rec,"damaged-rec",H["w1"][2]); restore_to(E,rec,"damaged-rec-w0",H["w0"][2],"--before",when(H["w0"][1]))
    restore_to(E,rec,"damaged-rec-w0b",H["w0"][2],"--before",when(H["w0"][1]),"--drive",red.root) if 0 else None
    red.plug(); restore_to(E,rec,"damaged-rec-w0c",H["w0"][2],"--before",when(H["w0"][1]))
    red.unplug(); blue.unplug()
def dying(E):
    pc,db,(red,blue)=setup(E,"dyin"); H=Hist(pc)
    E.cli("backup",db,red.root,"--scan",quiet=1); H.snap("w0"); week(pc/"u",1); E.cli("backup",db,red.root,"--scan",quiet=1); H.snap("w1"); E.cli("backup",db,blue.root,quiet=1)
    base=next((red.root if isinstance(red.root,Path) else Path(red.root)).glob("BRODALF/*/BRODALF.media")).parent
    # silent damage, truncated, deleted folder, renamed folder, edited, database copies damaged
    T=sorted(p for p in (base/"Pictures"/"Trip 1").iterdir() if p.is_file()); 
    b=bytearray(T[0].read_bytes()); b[500:600]=bytes(100); T[0].write_bytes(b)
    T[1].write_bytes(T[1].read_bytes()[:-1000]); T[2].unlink(); T[3].write_bytes(b"edited on other pc")
    (base/"Documents"/"Year 2020").rename(base/"Documents"/"My 2020"); shutil.rmtree(base/"Pictures"/"Trip 3"); put(base/"Documents"/"own note.txt",b"hello")
    cats=sorted(base.glob("catalog-*.brodalf")); print([c.name for c in cats]); x=bytearray(cats[-1].read_bytes()); x[len(x)//2:len(x)//2+3000]=bytes(3000); cats[-1].write_bytes(x)
    print("### PC and blue are gone; only damaged red left. What red really holds of w1:")
    blue.unplug(); held=allhash(red.root); want=H["w1"][2]; can={k:v for k,v in want.items() if v in held}; print("red holds bytes of",len(can),"of",len(want))
    new=E.W/"dyin-new"; new.mkdir(); db2=new/"m.brodalf"; E.cli("recover",red.root,db2); E.cli("restore-plan",db2)
    r,_,got=restore_to(E,db2,"dying",want,lines=60); diff(can,got,"dying: of those red really holds")
    E.cli("check",db2,red.root,lines=60); E.cli("need",db2,lines=40); E.cli("status",db2,lines=60)
    restore_to(E,db2,"dying2",can)
    print("### with the PC alive: check + backup repairs red"); E.cli("check",db,red.root,lines=12); E.cli("backup",db,red.root,"--scan",lines=40); E.cli("check",db,red.root,lines=12)
    d3=allhash(red.root); print("all of w1 on red by my own sha:",set(want.values())<=d3)
    print("### media file lost"); (base/"BRODALF.media").unlink(); E.cli("status",db,lines=30); E.cli("backup",db,red.root); E.cli("recover",red.root,new/"m3.brodalf",lines=12)
    E.cli("restore",db,E.W/"out-nomedia",lines=15)
    print("own sha w/o app"); 
    print("### whole catalog folder's databases gone"); 
    for c in base.glob("catalog-*"): c.unlink()
    E.cli("recover",red.root,new/"m4.brodalf",lines=15); print(open(base.parent/"READ ME.txt",encoding="utf8").read()[-600:])
    red.unplug()
def lostpc(E):
    """PC gone; only Red left; its newest database copy damaged; a folder on it renamed by hand elsewhere"""
    pc,db,(red,)=setup(E,"lost",("Red",)); H=Hist(pc)
    E.cli("backup",db,red.root,"--scan",quiet=1); H.snap("w0"); week(pc/"u",1); E.cli("backup",db,red.root,"--scan",quiet=1); H.snap("w1")
    base=next(Path(red.root).glob("BRODALF/*/BRODALF.media")).parent
    cats=sorted(base.glob("catalog-*.brodalf")); x=bytearray(cats[-1].read_bytes()); x[len(x)//2:len(x)//2+3000]=bytes(3000); cats[-1].write_bytes(x)
    (base/"Documents"/"Year 2020").rename(base/"Documents"/"My 2020")
    shutil.move(str(pc),str(E.W/"gone-pc")); want=H["w1"][2]; held=allhash(red.root); print("red holds",len([1 for v in want.values() if v in held]),"of",len(want))
    new=E.W/"lost-new"; new.mkdir(); db2=new/"m.brodalf"; E.cli("recover",red.root,db2); E.cli("restore-plan",db2)
    restore_to(E,db2,"lost",want); E.cli("status",db2,lines=60); E.cli("need",db2)
    E.cli("root-move",db2,"Documents",E.W/"out-lost"/"Documents");E.cli("root-move",db2,"Pictures",E.W/"out-lost"/"Pictures"); E.cli("scan",db2); E.cli("need",db2); E.cli("backup",db2,red.root); E.cli("need",db2);
    print("newest-copies:"); L=sorted(base.glob("newest-copies*")); print(L[-1].name); print("\n".join(L[-1].read_text(encoding="utf8").splitlines()[:25]))
    red.unplug()
KEYRE=re.compile(r"[A-Z0-9]{4,8}(-[A-Z0-9]{4,8}){4,}")
def crypt(E):
    P={"BRODALF_PASSPHRASE":"correct horse 1","BRODALF_NEW_PASSPHRASE":"correct horse 1"}
    pc=E.W/"cryp"; world(pc/"u"); db=pc/"main.brodalf"; H=Hist(pc)
    E.cli("new",db,pc/"u"/"Documents",pc/"u"/"Pictures",quiet=1); E.cli("option",db,"reserve_mb","5MB",quiet=1)
    E.cli("passphrase",db,env=P); a=E.D("crypA"); b=E.D("crypB")
    E.cli("drive",db,a.root,"SafeA","--encrypt","--hide-names",env=P); E.cli("drive",db,b.root,"SafeB","--encrypt",env=P)
    E.cli("encrypt-database",db,"on",env=P)
    r,o=E.cli("recovery-key",db,"--sheet",E.W/"sheet.html","--yes",env=P,hide=1); m=KEYRE.search(o); html=(E.W/"sheet.html").read_text(encoding="utf8"); txt=re.sub(r"<[^>]+>"," ",re.sub(r"(?s)<style.*?</style>","",html)); m2=KEYRE.search(txt); key=(m or m2).group(0) if (m or m2) else None
    print("key found",bool(key)); print(KEYRE.sub("[recovery key redacted]",re.sub(r"\n\s*\n+","\n",txt))[:5000])
    E.cli("backup",db,a.root,"--scan",env=P); b.unplug(); H.snap("w0"); week(pc/"u",1); E.cli("backup",db,a.root,"--scan",env=P,quiet=1); a.unplug(); b.plug(); E.cli("backup",db,b.root,env=P); b.unplug(); H.snap("w1")
    P2={"BRODALF_PASSPHRASE":"correct horse 1","BRODALF_NEW_PASSPHRASE":"second pass 22"}
    E.cli("passphrase",db,env=P2); PN={"BRODALF_PASSPHRASE":"second pass 22"}; b.plug(); week(pc/"u",2); E.cli("backup",db,b.root,"--scan",env=PN); b.unplug(); H.snap("w2"); E.cli("need",db,env=PN); E.cli("status",db,env=PN)
    shutil.move(str(pc),str(E.W/"gone-crypc")); new=E.W/"cryp-new"; new.mkdir()
    print("### new PC: A (old passphrase on it), then B"); a.plug(); d=new/"m.brodalf"
    E.cli("recover",a.root,d,env=PN); E.cli("recover",a.root,d,env={"BRODALF_PASSPHRASE":"wrong"}); E.cli("recover",a.root,d,env=P)
    E.cli("restore",d,E.W/"out-nopass",lines=12); restore_to2(E,d,"cryptA",H["w1"][2],P)
    a.unplug(); b.plug(); E.cli("status",d,env=P); E.cli("take-in",d,b.root,env=P);E.cli("take-in",d,b.root,env=PN); restore_to2(E,d,"cryptAB",H["w2"][2],PN); restore_to2(E,d,"cryptAB1",H["w2"][2],P); restore_to2(E,d,"cryptABw1",H["w1"][2],PN,"--before",when(H["w1"][1]))
    print("### recovery key only, B"); K={"BRODALF_RECOVERY_KEY":key or ""}
    d2=new/"k.brodalf"; E.cli("recover",b.root,d2,"--recovery-key",env=K); E.cli("passphrase",d2,"--recovery-key",env=dict(K,BRODALF_NEW_PASSPHRASE="third pass 333")); restore_to2(E,d2,"cryptK",H["w2"][2],{"BRODALF_PASSPHRASE":"third pass 333"})
    a.plug(); restore_to2(E,d2,"cryptK0",H["w0"][2],{"BRODALF_PASSPHRASE":"third pass 333"},"--before",when(H["w0"][1]))
    d3=new/"k3.brodalf"; b.unplug(); E.cli("recover",a.root,d3,"--recovery-key",env=K); 
    a.unplug()
def restore_to2(E,db,name,want,env,*a):
    dst=E.W/("out-"+name); r=E.cli("restore",db,dst,*a,lines=14,env=env); got=tree(dst) if dst.exists() else {}
    return diff(want,got,name)
def twopcs(E):
    pc,db,(a,b)=setup(E,"twop"); H=Hist(pc); E.cli("backup",db,a.root,"--scan",quiet=1); E.cli("backup",db,b.root,quiet=1); b.unplug()
    lap=E.W/"laptop"; lap.mkdir(); ldb=lap/"lap.brodalf"; 
    print("### laptop: copy the db and files"); shutil.copy2(db,ldb); shutil.copytree(pc/"u",lap/"u"); E.cli("root-move",ldb,"Documents",lap/"u"/"Documents"); E.cli("root-move",ldb,"Pictures",lap/"u"/"Pictures")
    L=sorted((lap/"u"/"Documents").rglob("letter*.docx")); D=sorted((pc/"u"/"Documents").rglob("letter*.docx"))
    for p in L[:8]: put(p)
    put(lap/"u"/"Documents"/"laptop only.txt"); L[20].unlink()
    for p in D[5:12]: put(p)
    put(pc/"u"/"Documents"/"desktop only.txt"); D[30].unlink()
    E.cli("backup",ldb,a.root,"--scan"); a.unplug(); b.plug(); E.cli("backup",db,b.root,"--scan"); b.unplug(); TL=tree(lap/"u"); TD=tree(pc/"u")
    a.plug(); print("### desktop meets A"); E.cli("backup",db,a.root,"--scan"); E.cli("take-in",db,a.root); E.cli("scan",db); E.cli("catch-up",db); E.cli("catch-up",db,"--both"); E.cli("scan",db); E.cli("backup",db,a.root)
    E.cli("need",db); now=tree(pc/"u"); allb=set(now.values()); print("laptop contents not on desktop now:",[k for k,v in TL.items() if v not in allb][:10]); print("desktop's own lost:",[k for k,v in TD.items() if now.get(k)!=v])
    a.unplug(); b.plug(); print("### laptop meets B"); E.cli("status",ldb,lines=12); E.cli("take-in",ldb,b.root); E.cli("scan",ldb); E.cli("catch-up",ldb,"--both"); E.cli("backup",ldb,b.root,"--scan"); a.plug(); E.cli("backup",db,a.root,b.root,"--scan"); E.cli("need",db)
    A,B=allhash(a.root),allhash(b.root); 
    for n,t in (("laptop",TL),("desktop",TD)): print(n,"state bytes missing on A:",[k for k,v in t.items() if v not in A],"on B:",[k for k,v in t.items() if v not in B])
    E.cli("check",db,a.root); E.cli("check",db,b.root); E.cli("check",ldb,a.root); E.cli("check",ldb,b.root); print("laptop lost own?",[k for k,v in TL.items() if tree(lap/"u").get(k)!=v])
    restore_to(E,db,"two-now",tree(pc/"u")); a.unplug(); b.unplug()
