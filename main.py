from lab import *
import traceback, hashlib, shutil, struct, time, os, sys
T=Path("C:/t"); T.mkdir(exist_ok=True)
def step(f):
    print("\n\n######", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    sys.stdout.flush()
def tree(p):
    r={}
    for dp,dn,fn in os.walk("\\\\?\\"+str(p)):
        for f in fn:
            q=dp+"\\"+f; st=os.stat(q); r[os.path.relpath(q,"\\\\?\\"+str(p))]=(hashlib.sha256(open(q,"rb").read()).hexdigest()[:12],st.st_size,int(st.st_mtime),st.st_file_attributes)
    return r
def cmp(a,b,what):
    A,B=tree(a),tree(b)
    print("CMP",what,"files",len(A),len(B),"missing",[k for k in A if k not in B],"extra",[k for k in B if k not in A],"DIFF",[k for k in A if k in B and A[k][:2]!=B[k][:2]],"time",[(k,B[k][2]-A[k][2]) for k in A if k in B and abs(A[k][2]-B[k][2])>2],"attr",[(k,A[k][3],B[k][3]) for k in A if k in B and A[k][3]!=B[k][3]])
def flip(p,at=None):
    st=os.stat(p); f=open(p,"r+b"); n=st.st_size//2 if at is None else at; f.seek(n); c=f.read(1); f.seek(n); f.write(bytes([c[0]^1])); f.close(); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
G={}
def names():
    s=T/"src"/"Docs"; s.mkdir(parents=True); G["s"]=s
    L="\\\\?\\"+str(s)
    def w(n,c=b"hello"):
        p=L+"\\"+n; os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"wb").write(c+n.encode("utf8","surrogatepass")); return p
    for n in ["a.txt","räksmörgås.txt","日本語 ファイル.doc","emoji 😀.txt","e\u0301 decomposed.txt","é composed.txt","a (restored).txt","100% sure & (co).txt","semi;colon.txt","name.v2.txt","name.txt",".dot","noext","sub\\deep\\x.txt","UPPER.TXT","it's.txt","tab-free, comma.csv","#hash.txt","[brackets].txt","~tilde.txt","-dash.txt"]: w(n)
    for n in ["trail dot.","trail space ","con","nul.txt","aux.c"]:
        try: w(n)
        except Exception as e: print("cannot make",repr(n),e)
    w("long\\"+"\\".join(["folder with a long name number %02d"%i for i in range(9)])+"\\"+"f"*120+".txt")
    w("x"*250+".txt")
    p=w("readonly.txt"); os.chmod(p,0o444)
    p=w("hidden.txt"); subprocess.run(["attrib","+h","+s",p[4:]])
    p=w("old1965.txt"); print(ps("(Get-Item '%s').LastWriteTime='1965-03-04 05:06:07'"%p[4:]))
    p=w("y1980.txt"); os.utime(p,(315532800+5,315532800+5)); p=w("y2099.txt"); os.utime(p,(4070908800,4070908800))
    p=w("ads.txt"); open(p+":stream","wb").write(b"alt"); w("empty"); open(L+"\\empty","wb").close()
    os.makedirs(L+"\\emptydir\\in")
    open(L+"\\big.bin","wb").write(os.urandom(40_000_000))
    G["red"]=Drive("Red","ntfs",1500); G["blue"]=Drive("Blue","exfat",1500); G["fat"]=Drive("Fat","fat32",1500)
    G["db"]=str(T/"c.brodalf"); db=G["db"]
    cli("new",db,s)
    for d,n in [("red","Red"),("blue","Blue"),("fat","Fat")]: cli("drive",db,G[d].root,n)
    cli("backup",db,"--plugged","--scan")
    for d in ["red","blue","fat"]: cli("check",db,G[d].root)
    for d in ["red","blue","fat"]:
        for e in ["red","blue","fat"]:
            if e!=d: G[e].unplug()
        cli("restore",db,T/("out-"+d)); cmp(s,T/("out-"+d),"restore from "+d)
        for e in ["red","blue","fat"]:
            if e!=d: G[e].plug()
def conflicts():
    db=G["db"]; o=T/"out-red"
    (o/"a.txt").write_text("mine"); os.chmod(o/"name.txt",0o444); (o/"noext").unlink(); (o/"noext").mkdir(); shutil.rmtree(o/"sub"); (o/"sub").write_text("x")
    h=open(o/"UPPER.TXT","r+b"); 
    cli("restore",db,o); cli("restore",db,o,"--keep-both"); h.close()
    print(sorted(os.listdir(o))); cli("restore",db,o,"--keep-both")
    cli("restore",db,T/"case","--path","DOCS/upper.txt"); cli("restore",db,T/"case","--path","Docs\\sub\\deep\\x.txt"); cli("restore",db,"C:\\nope?bad"); cli("restore",db,"Q:\\there"); cli("restore",db,str(T/"trail\\"),"--path","a.txt"); print(os.listdir(T))
def damage():
    db=G["db"]; b=Path(G["red"].root)/"BRODALF"; b=[x for x in b.iterdir() if x.is_dir()][0]/"Docs"
    time.sleep(1.5); (G["s"]/"a.txt").write_text("second version"); os.remove(G["s"]/"name.txt"); os.rename(G["s"]/"noext",G["s"]/"renamed"); 
    cli("backup",db,"--plugged","--scan")
    flip(b/"big.bin"); os.remove(b/"UPPER.TXT"); flip(b/"a.txt"); open(b/"it's.txt","wb").close()
    cli("check",db,"Red"); cli("status",db,"Red"); cli("need",db); cli("backup",db,"Red"); cli("check",db,"Red","--accept-old"); cli("check",db,"Red"); cli("backup",db,"Red"); cli("check",db,"Red")
    cli("verify",db,"Blue"); cli("restore",db,T/"after"); cmp(G["s"],T/"after","after repair"); cli("versions",db,"Docs","a.txt")
    # by hand
    root=b.parent; rm=root.parent/"READ ME.txt"; print(rm.read_text(encoding="utf-8-sig"))
    nl=sorted(root.glob("newest-copies-r*.txt"))[-1]; t=nl.read_text(encoding="utf-8-sig"); print(t)
    out=T/"hand"; subprocess.run(["robocopy",str(b),str(out),"/E","/NFL","/NDL","/NJH","/NJS"])
    sect=0
    for l in t.splitlines():
        c=l.split("\t")
        if l.startswith("Deleted from"): sect=1
        if len(c)==3:
            if sect: print("deleted",l); os.remove(out/c[0]) if (out/c[0]).exists() else None
            else: (out/c[0]).parent.mkdir(parents=True,exist_ok=True); shutil.copy2(root/c[1],out/c[0])
    cmp(G["s"],out,"by hand")
def rot_exfat():
    d=Drive("Card","exfat",400); p=Path(d.root)/"Photos"; p.mkdir(); db=str(T/"p.brodalf")
    for i in range(4): (p/f"p{i}.jpg").write_bytes(os.urandom(300000))
    cli("new",db,p); cli("option",db,"reserve_mb","8MB"); cli("drive",db,G["red"].root,"PRed"); cli("backup",db,"PRed","--scan")
    flip(p/"p2.jpg"); cli("scan",db); cli("scan",db,"--bitrot"); os.rename(p/"p2.jpg",T/"p2bad.jpg"); cli("restore",db,p,"--root","Photos","--path","p2.jpg"); cli("scan",db); cli("restore",db,p,"--root","Photos","--path","p2.jpg"); cli("scan",db); cli("scan",db,"--bitrot")
    n=T/"ntfsrot"; n.mkdir(); (n/"q.jpg").write_bytes(os.urandom(300000)); db=str(T/"q.brodalf"); cli("new",db,n);cli("option",db,"reserve_mb","8MB"); cli("drive",db,G["red"].root,"QRed"); cli("backup",db,"QRed","--scan"); flip(n/"q.jpg"); cli("scan",db); cli("scan",db,"--bitrot")
    d.delete()
def before():
    s=T/"bs"; s.mkdir(); db=str(T/"b.brodalf"); (s/"keep.txt").write_text("k"); cli("new",db,s); cli("option",db,"reserve_mb","8MB"); cli("drive",db,G["red"].root,"BRed"); cli("backup",db,"BRed","--scan")
    (s/"n.txt").write_text("one"); (s/"g.txt").write_text("gone"); cli("scan",db); time.sleep(1.5); t=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(1.5); (s/"n.txt").write_text("two!"); os.remove(s/"g.txt"); cli("backup",db,"BRed","--scan")
    cli("restore",db,T/"bo","--before",t); cli("restore-plan",db,"--before",t); print(tree(T/"bo"))
def collide():
    s=T/"co"; s.mkdir(); db=str(T/"co.brodalf"); (s/"plan").write_text("p1"); (s/"plan.v2").mkdir(); (s/"plan.v2"/"notes.txt").write_text("n1"); cli("new",db,s); cli("option",db,"reserve_mb","8MB"); cli("drive",db,G["red"].root,"CRed"); cli("backup",db,"CRed","--scan")
    time.sleep(1.2); (s/"plan.v2"/"notes.txt").write_text("n2"); cli("backup",db,"CRed","--scan"); time.sleep(1.2); (s/"plan").write_text("p2"); cli("backup",db,"CRed","--scan"); cli("backup",db,"CRed","--scan"); cli("need",db)
def dtest():
    d=Drive("Test","ntfs",700); db=G["db"]; cli("option",db,"reserve_mb","64MB"); cli("drive",db,d.root,"Test"); cli("drive-test",db,"Test","write","--yes"); cli("status",db,"Test"); cli("backup",db,"Test"); cli("drive-test",db,"Test","read"); d.unplug(); d.plug(); cli("drive-test",db,"Test","read"); cli("backup",db,"Test"); cli("check",db,"Test"); cli("drive-test",db,"Test"); print(os.listdir(Path(d.root)/"BRODALF")); d.delete()
def model():
    for seed in (101,102,103,104):
        r=subprocess.run([sys.executable,str(HERE/"modelw.py"),str(seed),"30","C:/t/m%d"%seed,"30"],capture_output=True,timeout=420); print(r.stdout.decode("utf8","replace")[-5000:],r.stderr.decode("utf8","replace")[-2000:],flush=True)
        try: shutil.copy("C:/t/m%d/log"%seed, OUT/f"model{seed}.txt")
        except Exception as e: print(e)
os.environ["PYTHONIOENCODING"]="utf8"; sys.stdout.reconfigure(encoding="utf8",errors="replace")
for f in (names,conflicts,damage,before,collide,rot_exfat,dtest,model): step(f)
