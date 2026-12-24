from lab import *
import winenv as E, scen, traceback, time
from scen import *
def olddrive(E):
    pc,db,(red,blue)=setup(E,"oldd"); H=Hist(pc)
    blue.unplug(); E.cli("backup",db,red.root,"--scan",quiet=1); H.snap("w0"); week(pc/"u",1); E.cli("backup",db,red.root,"--scan",quiet=1); red.unplug(); H.snap("w1")
    blue.plug(); week(pc/"u",2); E.cli("backup",db,blue.root,"--scan"); H.snap("w2"); blue.unplug(); E.cli("need",db); E.cli("status",db)
    shutil.move(str(pc),str(E.W/"gone")); red.plug(); new=E.W/"n"; new.mkdir(); d=new/"m.brodalf"
    print([p.name for p in (red.root/"BRODALF").iterdir()])
    E.cli("recover",red.root,d); restore_to(E,d,"old",H["w1"][2]); o=E.W/"out-old"
    E.cli("root-move",d,"Documents",o/"Documents"); E.cli("root-move",d,"Pictures",o/"Pictures"); E.cli("scan",d); put(o/"Documents"/"made on new pc.txt"); 
    x=sorted((o/"Documents").rglob("letter*.docx"))[5]; put(x); mine=sha(x); E.cli("backup",d,red.root,"--scan"); red.unplug()
    blue.plug(); E.cli("status",d); E.cli("backup",d,blue.root,"--scan"); E.cli("take-in",d,blue.root); E.cli("scan",d); E.cli("catch-up",d,"--both"); E.cli("catch-up",d); E.cli("scan",d); E.cli("need",d)
    diff(H["w2"][2],tree(o),"after take-in vs w2"); print("edit kept",sha(x)==mine)
    restore_to(E,d,"old-w2",H["w2"][2],"--before",when(H["w2"][1])); red.plug(); restore_to(E,d,"old-w1",H["w1"][2],"--before",when(H["w1"][1])); restore_to(E,d,"old-w0",H["w0"][2],"--before",when(H["w0"][1]))
    E.cli("backup",d,red.root,blue.root,"--scan"); E.cli("check",d,red.root); E.cli("check",d,blue.root)
    print("### by hand, from Blue: use the plain list only")
    base=next(blue.root.glob("BRODALF/*/BRODALF.media")).parent; want=tree(o); got={}
    for r in ("Documents","Pictures"):
        for k,v in tree(base/r).items(): got[r+"/"+k]=v
    L=sorted(base.glob("newest-copies*.txt"),key=lambda p:int(re.search(r"r(\d+)",p.name).group(1)))[-1]; root=None
    print(L.name); T=L.read_text(encoding="utf-8-sig"); print(T[1800:4200])
    for l in T.splitlines():
        f=l.split("\t")
        if len(f)>=2:
            p=base/f[1]
            if p.is_file():
                for r in ("Documents","Pictures"):
                    if f[1].startswith((r+"\\",r+"/",".versions\\"+r+"\\",".versions/"+r+"/")): got[r+"/"+f[0].replace("\\","/")]=sha(p); got.setdefault("_n",0)
    got.pop("_n",None); diff(want,got,"by hand")
def fulldisk(E):
    pc,db,(red,)=setup(E,"full",("Red",)); E.cli("backup",db,red.root,"--scan",quiet=1); H=Hist(pc); H.snap("w")
    small=E.D("smalldb",fs="ntfs"); sdb=small.root/"m.brodalf"; shutil.copy2(db,sdb)
    import shutil as S
    fr=S.disk_usage(small.root).free
    with open(small.root/"fill.bin","wb") as f:
        try:
            while True: f.write(bytes(1<<20)); f.flush()
        except OSError as e: print("full:",e)
    try:
        with open(small.root/"fill2.bin","wb") as f:
            while True: f.write(bytes(4096)); f.flush()
    except OSError as e: pass
    print("free",S.disk_usage(small.root).free); week(pc/"u",1)
    E.cli("scan",sdb); E.cli("backup",sdb,red.root,"--scan"); E.cli("status",sdb,lines=20); restore_to(E,sdb,"full",H["w"][2])
    for f in ("fill.bin","fill2.bin"): (small.root/f).unlink(missing_ok=True)
    E.cli("scan",sdb); E.cli("backup",sdb,red.root); E.cli("check",sdb,red.root); restore_to(E,sdb,"full2",tree(pc/"u"))
    E.cli("restore",sdb,small.root/"back"); 
for f in (olddrive,scen.lostpc,scen.damaged,fulldisk,scen.crypt,scen.twopcs,lambda E:scen.ransom(E,False),lambda E:scen.ransom(E,True),scen.dying):
    print("\n\n#################",getattr(f,"__name__","ransom"),time.strftime("%H:%M:%S"),flush=True)
    try: f(E)
    except Exception: traceback.print_exc(file=sys.stdout)
    for d in list(E.D.__dict__.get("all",[])): pass
