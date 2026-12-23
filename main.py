import sys,time,traceback,os,shutil,hashlib
from lab import *
import lab, fuzz
print(cli("--version",quiet=True)[1][:200])
class WD:
    def __init__(s,W,label,space=None):
        s.d=Drive(label,fs={"Red":"ntfs","Blue":"exfat","Green":"ntfs","Vault":"ntfs","Tiny":"ntfs","White":"exfat","Black":"fat32"}[label],mb=(40 if label=="Tiny" else 600)); s.root=s.d.root; s.plugged=True; s.space=None; s.label=label
    def unplug(s): s.d.unplug(); s.plugged=False
    def plug(s): s.d.plug(); s.plugged=True
    def where(s): return s.root
T0=time.time()
def story():
    W=r"C:\st"; os.makedirs(W+r"\pc\Dokumente\Steuer 2024"); os.makedirs(W+r"\pc\Bilder"); P=W+r"\pc"; db=W+r"\family.brodalf"
    import random; r=random.Random(5)
    def w(p,n): 
        with open(P+"\\"+p,"wb") as f: f.write(r.randbytes(n))
    def tree(b): return {os.path.relpath(os.path.join(d,f),b):hashlib.sha256(open(os.path.join(d,f),"rb").read()).hexdigest() for d,_,fs in os.walk(b) for f in fs}
    for i in range(40): w(rf"Dokumente\Steuer 2024\brief {i}.docx",3000+i); w(rf"Bilder\IMG_{i:04}.jpg",400000+i)
    a=Drive("Schrank",fs="ntfs",mb=1200); b=Drive("Buero",fs="exfat",mb=1200); v=Drive("Tresor",fs="ntfs",mb=1200); t=Drive("Stick",fs="fat32",mb=560)
    cli("new",db,P+r"\Dokumente",P+r"\Bilder"); cli("scan",db); cli("drive",db,a.root,"Schrank"); cli("backup",db,a.root); cli("need",db)
    cli("drive",db,b.root,"Buero"); cli("backup",db,"--plugged"); cli("at-risk",db); a.unplug(); cli("status",db)
    w(r"Dokumente\Steuer 2024\brief 1.docx",9000); os.rename(P+r"\Bilder\IMG_0003.jpg",P+r"\Bilder\Oma.jpg"); os.remove(P+r"\Bilder\IMG_0004.jpg"); w(r"Bilder\neu.jpg",800000); os.rename(P+r"\Bilder\IMG_0005.jpg",P+r"\Bilder\img_0005.JPG")
    before=tree(P); cli("backup",db,"--plugged","--scan"); cli("need",db); cli("at-risk",db)
    cli("drive",db,t.root,"Stick"); cli("preview",db,t.root); cli("backup",db,"Stick"); cli("status",db,"Stick")
    big=P+r"\Bilder\film.mp4"; w(r"Bilder\film.mp4",120_000_000); cli("scan",db); cli("preview",db,t.root); cli("backup",db,t.root); cli("need",db); cli("backup",db,"Buero"); cli("need",db)
    os.environ["BRODALF_PASSPHRASE"]=os.environ["BRODALF_NEW_PASSPHRASE"]="lange passphrase 77"
    cli("drive",db,v.root,"Tresor","--encrypt","--hide-names"); cli("backup",db,"Tresor"); 
    # dead drive
    cli("drive-lost",db,"Schrank","broken","--yes"); cli("need",db); cli("at-risk",db)
    q=[os.path.join(d,f) for d,_,fs in os.walk(b.root+"BRODALF") for f in fs if f=="IMG_0010.jpg"][0]; st=os.stat(q)
    with open(q,"r+b") as f: f.seek(1000); f.write(b"XXXX")
    os.utime(q,ns=(st.st_atime_ns,st.st_mtime_ns)); cli("status",db,"Buero"); cli("check",db,"Buero"); cli("need",db); cli("backup",db,"Buero"); cli("check",db,"Buero")
    now=tree(P)
    def cmp(n,rc,out,want):
        g=tree(out) if os.path.exists(out) else {}; miss=[k for k in want if g.get(k)!=want[k]]; print("##CMP",n,"rc",rc,"want",len(want),"got",len(g),"wrong/missing",miss[:6],"extra",[k for k in g if k not in want][:6])
    rc,_=cli("restore",db,r"C:\r1"); cmp("all",rc,r"C:\r1",now)
    rc,_=cli("restore",db,r"C:\r2","--drive",v.root); cmp("vault",rc,r"C:\r2",now)
    rc,_=cli("restore",db,r"C:\r3","--deleted"); print(list(tree(r"C:\r3")))
    for f in os.listdir(W):
        if f.startswith("family"): os.rename(W+"\\"+f,W+"\\gone-"+f)
    b.unplug(); t.unplug()
    rc,_=cli("recover",v.root,W+r"\neu.brodalf"); cli("status",W+r"\neu.brodalf"); rc,_=cli("restore",W+r"\neu.brodalf",r"C:\r4"); cmp("recovered vault",rc,r"C:\r4",now)
    b.plug(); cli("need",W+r"\neu.brodalf"); cli("backup",W+r"\neu.brodalf","--plugged"); cli("need",W+r"\neu.brodalf")
    rc,_=cli("restore",W+r"\neu.brodalf",r"C:\r5","--drive",b.root); cmp("recovered buero",rc,r"C:\r5",now); print("pc unchanged",tree(P)==now)
    for d in (a,b,v,t): d.delete()
try: story()
except Exception: traceback.print_exc()
for k in ("BRODALF_PASSPHRASE","BRODALF_NEW_PASSPHRASE"): os.environ.pop(k,None)
for seed in (101,102,103,104):
    if time.time()-T0>540: break
    W=rf"C:\fz{seed}"; os.makedirs(W); lab._given.clear()
    f=fuzz.F(W,lab.CLI,seed,WD,open(OUT/f"wlog{seed}.txt","w",encoding="utf-8")); f.tmax=time.time()+170
    try: f.go(150)
    except Exception: traceback.print_exc()
    for d in list(f.drv.values()):
        try: d.d.delete()
        except Exception as e: print("del",e)
